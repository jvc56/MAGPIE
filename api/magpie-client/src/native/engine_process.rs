//! The engine process's side (D24): a thin relay between stdin/stdout and the
//! C dispatcher, which does all the work.

use magpie_types::wire::{EngineHandshake, ENGINE_PROCESS_ARGUMENT};
use magpie_types::PROTOCOL_VERSION;
use std::ffi::{CStr, CString};
use std::io::{BufRead, Write};
use std::sync::mpsc::{self, RecvTimeoutError};
use std::time::Duration;

/// How often the relay polls the dispatcher for events, as the web worker
/// does (§5.3): at most this long after the last poll, and first this soon
/// after a request or an event, doubling from there. An analysis that takes
/// milliseconds, as MAGPIE's decision to challenge a play does, is then
/// reported in about as many.
const POLL_INTERVAL: Duration = Duration::from_millis(100);
const FIRST_POLL_INTERVAL: Duration = Duration::from_millis(5);
/// Engine work recurses deeply (PEG, the endgame, BAI): the relay's thread
/// gets the stack a command line's main thread has (§7.1).
const ENGINE_STACK_BYTES: usize = 8 * 1024 * 1024;

/// When this executable was started as the engine process (an exact first
/// argument, then a handshake on stdin), runs the engine and exits; returns
/// at once otherwise. Call it first thing in `main`, before any window
/// exists.
pub fn run_engine_if_requested() {
    let mut arguments = std::env::args_os().skip(1);
    let is_engine = arguments
        .next()
        .is_some_and(|first| first == ENGINE_PROCESS_ARGUMENT)
        && arguments.next().is_none();
    if !is_engine {
        return;
    }
    let mut first_line = String::new();
    if std::io::stdin().lock().read_line(&mut first_line).is_err() {
        std::process::exit(2);
    }
    let handshake: EngineHandshake = match serde_json::from_str(&first_line) {
        Ok(handshake) => handshake,
        Err(_) => std::process::exit(2),
    };
    if handshake.magpie_engine != PROTOCOL_VERSION {
        eprintln!(
            "the app speaks protocol {}, this engine {PROTOCOL_VERSION}",
            handshake.magpie_engine
        );
        std::process::exit(2);
    }
    super::power::opt_out_of_background_throttling();
    let engine_thread = std::thread::Builder::new()
        .name("magpie-engine".into())
        .stack_size(ENGINE_STACK_BYTES)
        .spawn(move || relay(&handshake.data_paths))
        .expect("the engine thread starts");
    let code = if engine_thread.join().is_ok() { 0 } else { 1 };
    std::process::exit(code);
}

struct Dispatcher(*mut magpie_sys::MagpieEngine);

impl Dispatcher {
    fn call(&self, request: &str) -> String {
        let Ok(request) = CString::new(request) else {
            return r#"{"error":"The request holds a NUL byte."}"#.into();
        };
        unsafe { take_string(magpie_sys::magpie_engine_request(self.0, request.as_ptr())) }
    }

    fn poll(&self) -> String {
        unsafe { take_string(magpie_sys::magpie_engine_poll(self.0)) }
    }
}

impl Drop for Dispatcher {
    fn drop(&mut self) {
        unsafe { magpie_sys::magpie_engine_destroy(self.0) };
    }
}

unsafe fn take_string(text: *mut std::os::raw::c_char) -> String {
    let owned = CStr::from_ptr(text).to_string_lossy().into_owned();
    magpie_sys::magpie_free_string(text);
    owned
}

fn relay(data_paths: &str) {
    unsafe { magpie_sys::magpie_engine_process_setup() };
    let paths = CString::new(data_paths).unwrap_or_default();
    let dispatcher = Dispatcher(unsafe { magpie_sys::magpie_engine_create(paths.as_ptr()) });
    let (sender, requests) = mpsc::channel::<String>();
    std::thread::Builder::new()
        .name("magpie-engine-stdin".into())
        .spawn(move || {
            for line in std::io::stdin().lock().lines().map_while(Result::ok) {
                if sender.send(line).is_err() {
                    break;
                }
            }
        })
        .expect("the stdin thread starts");
    let stdout = std::io::stdout();
    let mut interval = POLL_INTERVAL;
    loop {
        let mut out = stdout.lock();
        match requests.recv_timeout(interval) {
            Ok(line) => {
                interval = FIRST_POLL_INTERVAL;
                if !line.trim().is_empty() {
                    let reply = dispatcher.call(&line);
                    if writeln!(out, "{reply}").is_err() {
                        return;
                    }
                }
            }
            Err(RecvTimeoutError::Timeout) => interval = (interval * 2).min(POLL_INTERVAL),
            // The app closed stdin: the engine stops.
            Err(RecvTimeoutError::Disconnected) => return,
        }
        let events = dispatcher.poll();
        if events != "[]" {
            interval = FIRST_POLL_INTERVAL;
            if let Ok(serde_json::Value::Array(events)) = serde_json::from_str(&events) {
                for event in events {
                    if writeln!(out, "{event}").is_err() {
                        return;
                    }
                }
            }
        }
        if out.flush().is_err() {
            return;
        }
    }
}
