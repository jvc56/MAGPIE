//! The web backend (§7.2): the C engine, built with Emscripten, in a module
//! Web Worker (api/web-worker/engine-worker.js). The worker relays the same
//! lines the desktop's engine process does, as strings in messages.
//!
//! Like the desktop's process, a worker that dies (an engine abort, which
//! wasm can't recover from) is replaced at the next request, which first
//! gets the startup lines again.
//!
//! Nothing is posted to a worker until it says `{"ready":1}`: Chrome can
//! drop the messages a module worker is sent while its script still loads.

use crate::connection::{Connection, Transport};
use crate::{web_budget, WebDevice};
use magpie_types::{EngineConfig, EngineError, PROTOCOL_VERSION};
use std::cell::RefCell;
use std::rc::Rc;
use wasm_bindgen::closure::Closure;
use wasm_bindgen::{JsCast, JsValue};
use web_sys::{ErrorEvent, Event, MessageEvent, Worker, WorkerOptions, WorkerType};

/// The worker script, under the web root.
const WORKER_PATH: &str = "engine/engine-worker.js";
/// The data directory, under the web root.
const DATA_PATH: &str = "data/";

/// The line a worker posts once it listens for messages.
const READY_LINE: &str = "{\"ready\":1}";

/// The worker's other transport-level line, `{"fatal": reason}`: the engine
/// is gone.
fn fatal_reason(line: &str) -> Option<String> {
    if !line.starts_with("{\"fatal\"") {
        return None;
    }
    let value: serde_json::Value = serde_json::from_str(line).ok()?;
    Some(value.get("fatal")?.as_str()?.to_string())
}

struct Running {
    worker: Worker,
    _on_message: Closure<dyn FnMut(MessageEvent)>,
    _on_error: Closure<dyn FnMut(Event)>,
}

impl Drop for Running {
    fn drop(&mut self) {
        self.worker.set_onmessage(None);
        self.worker.set_onerror(None);
        self.worker.terminate();
    }
}

struct Shared {
    running: Option<Running>,
    /// What waits to be posted until the running worker is ready; `None`
    /// once it is.
    pending: Option<Vec<JsValue>>,
    /// Why the last worker died, for diagnostics.
    last_failure: Option<String>,
}

pub(crate) struct WebTransport {
    connection: Connection,
    worker_url: String,
    handshake: String,
    startup_lines: RefCell<Vec<String>>,
    shared: Rc<RefCell<Shared>>,
}

// SAFETY: the page's wasm has one thread (it is built without atomics), so
// nothing here is ever reached from another thread; `Send` and `Sync` only
// satisfy the bounds the desktop backend's threads need.
unsafe impl Send for WebTransport {}
unsafe impl Sync for WebTransport {}

/// The budget for this browser's device.
pub(crate) fn browser_budget() -> magpie_types::EngineBudget {
    web_budget(browser_device())
}

/// What this browser says about its device.
pub(crate) fn browser_device() -> WebDevice {
    let Some(window) = web_sys::window() else {
        return WebDevice::default();
    };
    let navigator = window.navigator();
    let user_agent = navigator.user_agent().unwrap_or_default();
    let mobile = ["Android", "iPhone", "iPad", "iPod"]
        .iter()
        .any(|name| user_agent.contains(name))
        // iPadOS can say it is a Mac.
        || (navigator.platform().unwrap_or_default().contains("Mac")
            && navigator.max_touch_points() > 1);
    let memory_gb = js_sys::Reflect::get(&navigator, &JsValue::from_str("deviceMemory"))
        .ok()
        .and_then(|memory| memory.as_f64());
    WebDevice {
        cores: navigator.hardware_concurrency() as u32,
        mobile,
        memory_gb,
    }
}

/// The most memory the engine may grow to, in MB: a phone's browser stops a
/// page that takes more than about 1 GB, and says nothing.
fn memory_limit_mb(device: &WebDevice) -> u32 {
    if device.mobile {
        1024
    } else {
        2048
    }
}

/// An absolute URL for a path under the web root, which is itself resolved
/// against the page.
fn resolve(root: &str, path: &str) -> Result<String, EngineError> {
    let base = web_sys::window()
        .and_then(|window| window.document())
        .and_then(|document| document.base_uri().ok().flatten())
        .ok_or_else(|| EngineError::Engine("The page has no address.".into()))?;
    let root = web_sys::Url::new_with_base(root, &base)
        .map_err(|_| EngineError::Engine(format!("Bad web root {root}.")))?;
    let url = web_sys::Url::new_with_base(path, &root.href())
        .map_err(|_| EngineError::Engine(format!("Bad engine path {path}.")))?;
    Ok(url.href())
}

impl WebTransport {
    pub(crate) fn new(
        config: &EngineConfig,
        connection: Connection,
        startup_lines: Vec<String>,
    ) -> Result<WebTransport, EngineError> {
        let root = config.web_root.as_deref().unwrap_or("./");
        let handshake = serde_json::json!({
            "magpieEngine": PROTOCOL_VERSION,
            "dataBase": resolve(root, DATA_PATH)?,
            "threads": config.budget.threads.max(1),
            "memoryMB": memory_limit_mb(&browser_device()),
        });
        let transport = WebTransport {
            connection,
            worker_url: resolve(root, WORKER_PATH)?,
            handshake: handshake.to_string(),
            startup_lines: RefCell::new(startup_lines),
            shared: Rc::new(RefCell::new(Shared {
                running: None,
                pending: None,
                last_failure: None,
            })),
        };
        transport.start()?;
        Ok(transport)
    }

    /// The lines each worker it starts from now on gets first.
    pub(crate) fn set_startup_lines(&self, lines: Vec<String>) {
        *self.startup_lines.borrow_mut() = lines;
    }

    fn start(&self) -> Result<(), EngineError> {
        let options = WorkerOptions::new();
        options.set_type(WorkerType::Module);
        let worker = Worker::new_with_options(&self.worker_url, &options).map_err(|error| {
            EngineError::Engine(format!(
                "The engine worker could not start: {}",
                js_text(&error)
            ))
        })?;
        let connection = self.connection.clone();
        let shared = Rc::clone(&self.shared);
        let on_message = Closure::<dyn FnMut(MessageEvent)>::new(move |event: MessageEvent| {
            let Some(line) = event.data().as_string() else {
                return;
            };
            if line == READY_LINE {
                flush_pending(&shared);
            } else if let Some(reason) = fatal_reason(&line) {
                fail(&shared, &connection, reason);
            } else {
                connection.handle_line(&line);
            }
        });
        let connection = self.connection.clone();
        let shared = Rc::clone(&self.shared);
        // An ErrorEvent for an exception in the worker, a plain Event when
        // its script fails to load.
        let on_error = Closure::<dyn FnMut(Event)>::new(move |event: Event| {
            let message = event
                .dyn_ref::<ErrorEvent>()
                .map(|event| event.message())
                .filter(|message| !message.is_empty())
                .unwrap_or_else(|| "The engine worker failed to load.".into());
            fail(&shared, &connection, message);
        });
        worker.set_onmessage(Some(on_message.as_ref().unchecked_ref()));
        worker.set_onerror(Some(on_error.as_ref().unchecked_ref()));
        let handshake = js_sys::JSON::parse(&self.handshake)
            .map_err(|_| EngineError::Engine("Bad engine handshake.".into()))?;
        let mut pending = vec![handshake];
        pending.extend(
            self.startup_lines
                .borrow()
                .iter()
                .map(|line| JsValue::from_str(line)),
        );
        let mut shared = self.shared.borrow_mut();
        shared.pending = Some(pending);
        shared.running = Some(Running {
            worker,
            _on_message: on_message,
            _on_error: on_error,
        });
        Ok(())
    }

    /// Why the engine last stopped, if it has.
    pub(crate) fn diagnostics(&self) -> Vec<String> {
        self.shared.borrow().last_failure.iter().cloned().collect()
    }
}

/// The worker is ready: post what waited for it, in order.
fn flush_pending(shared: &Rc<RefCell<Shared>>) {
    let mut shared = shared.borrow_mut();
    let Some(pending) = shared.pending.take() else {
        return;
    };
    if let Some(running) = shared.running.as_ref() {
        for message in pending {
            // A failed post leaves the request to time out, as before.
            let _ = running.worker.post_message(&message);
        }
    }
}

/// The worker is gone: drop it (after this event, since its handler is
/// running) and fail everything waiting on it.
fn fail(shared: &Rc<RefCell<Shared>>, connection: &Connection, reason: String) {
    let running = {
        let mut shared = shared.borrow_mut();
        shared.last_failure = Some(reason);
        shared.pending = None;
        shared.running.take()
    };
    if let Some(running) = running {
        // Dropping the closures inside their own call would free them while
        // they run.
        drop_later(running);
    }
    connection.disconnect();
}

/// Terminates a worker now and frees its handlers on a later turn of the
/// event loop.
fn drop_later(running: Running) {
    running.worker.terminate();
    let holder = Rc::new(RefCell::new(Some(running)));
    let cleanup = Closure::once_into_js(move || {
        holder.borrow_mut().take();
    });
    if let Some(window) = web_sys::window() {
        let _ = window.set_timeout_with_callback(cleanup.unchecked_ref());
    }
}

fn js_text(value: &JsValue) -> String {
    value
        .as_string()
        .or_else(|| {
            value
                .dyn_ref::<js_sys::Error>()
                .map(|error| String::from(error.message()))
        })
        .unwrap_or_else(|| "unknown error".into())
}

impl Transport for WebTransport {
    fn send_line(&self, line: String) -> bool {
        if self.shared.borrow().running.is_none() && self.start().is_err() {
            return false;
        }
        let mut shared = self.shared.borrow_mut();
        let message = JsValue::from_str(&line);
        if let Some(pending) = shared.pending.as_mut() {
            pending.push(message);
            return true;
        }
        shared
            .running
            .as_ref()
            .is_some_and(|running| running.worker.post_message(&message).is_ok())
    }
}
