//! The desktop backend (§7.1, D24): the C engine runs in a child process,
//! a copy of the app's own executable started with
//! [`ENGINE_PROCESS_ARGUMENT`], and the protocol runs over its stdin and
//! stdout, one JSON message per line.

mod engine_process;
mod power;

pub use engine_process::run_engine_if_requested;

use crate::connection::{Connection, Transport};
use magpie_types::wire::{EngineHandshake, ENGINE_PROCESS_ARGUMENT};
use magpie_types::{EngineConfig, PROTOCOL_VERSION};
use std::collections::VecDeque;
use std::io::{BufRead, BufReader, Write};
use std::path::PathBuf;
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::{Arc, Mutex};

/// The data paths separator the engine reads.
#[cfg(windows)]
const PATH_SEPARATOR: &str = ";";
#[cfg(not(windows))]
const PATH_SEPARATOR: &str = ":";

/// How many lines of the engine's diagnostics to keep (D50).
const DIAGNOSTIC_LINES: usize = 400;

struct Process {
    child: Child,
    stdin: ChildStdin,
}

pub(crate) struct NativeTransport {
    executable: PathBuf,
    handshake: String,
    connection: Connection,
    process: Mutex<Option<Process>>,
    diagnostics: Arc<Mutex<VecDeque<String>>>,
    /// Lines sent after every (re)start, before anything else: the settings.
    startup_lines: Mutex<Vec<String>>,
}

impl NativeTransport {
    pub(crate) fn new(config: &EngineConfig, connection: Connection) -> NativeTransport {
        let executable = config
            .engine_executable
            .as_ref()
            .map(PathBuf::from)
            .unwrap_or_else(|| std::env::current_exe().expect("the app knows its executable"));
        let handshake = serde_json::to_string(&EngineHandshake {
            magpie_engine: PROTOCOL_VERSION,
            data_paths: config.data_paths.join(PATH_SEPARATOR),
        })
        .expect("the handshake serializes");
        NativeTransport {
            executable,
            handshake,
            connection,
            process: Mutex::new(None),
            diagnostics: Arc::new(Mutex::new(VecDeque::new())),
            startup_lines: Mutex::new(Vec::new()),
        }
    }

    pub(crate) fn set_startup_lines(&self, lines: Vec<String>) {
        *self.startup_lines.lock().unwrap() = lines;
    }

    /// The running engine process's id, if one is running.
    pub(crate) fn process_id(&self) -> Option<u32> {
        let mut process = self.process.lock().unwrap();
        let running = process.as_mut()?;
        matches!(running.child.try_wait(), Ok(None)).then(|| running.child.id())
    }

    pub(crate) fn diagnostics(&self) -> Vec<String> {
        self.diagnostics.lock().unwrap().iter().cloned().collect()
    }

    fn spawn(&self) -> std::io::Result<Process> {
        let mut command = Command::new(&self.executable);
        command
            .arg(ENGINE_PROCESS_ARGUMENT)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped());
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            const CREATE_NO_WINDOW: u32 = 0x0800_0000;
            command.creation_flags(CREATE_NO_WINDOW);
        }
        let mut child = command.spawn()?;
        let mut stdin = child.stdin.take().expect("stdin is piped");
        let stdout = child.stdout.take().expect("stdout is piped");
        let stderr = child.stderr.take().expect("stderr is piped");
        writeln!(stdin, "{}", self.handshake)?;
        for line in self.startup_lines.lock().unwrap().iter() {
            writeln!(stdin, "{line}")?;
        }
        stdin.flush()?;
        let connection = self.connection.clone();
        std::thread::Builder::new()
            .name("magpie-engine-reader".into())
            .spawn(move || {
                for line in BufReader::new(stdout).lines() {
                    match line {
                        Ok(line) => connection.handle_line(&line),
                        Err(_) => break,
                    }
                }
                connection.disconnect();
            })?;
        let diagnostics = Arc::clone(&self.diagnostics);
        std::thread::Builder::new()
            .name("magpie-engine-stderr".into())
            .spawn(move || {
                for line in BufReader::new(stderr).lines().map_while(Result::ok) {
                    let mut lines = diagnostics.lock().unwrap();
                    if lines.len() == DIAGNOSTIC_LINES {
                        lines.pop_front();
                    }
                    lines.push_back(line);
                }
            })?;
        Ok(Process { child, stdin })
    }
}

impl Transport for NativeTransport {
    fn send_line(&self, line: String) -> bool {
        let mut process = self.process.lock().unwrap();
        // A process that has exited is restarted (D24); the requests that
        // were waiting on it have already failed.
        let exited = match process.as_mut() {
            Some(running) => !matches!(running.child.try_wait(), Ok(None)),
            None => true,
        };
        if exited {
            *process = self.spawn_noting_failure();
        }
        let Some(running) = process.as_mut() else {
            return false;
        };
        if write_line(running, &line) {
            return true;
        }
        // The write failed, so the process is gone or going: one that
        // crashed closes its pipes a moment before it can be waited for,
        // when it still looked alive above. It is reaped, and a new one
        // takes the line.
        let _ = running.child.kill();
        let _ = running.child.wait();
        *process = self.spawn_noting_failure();
        process
            .as_mut()
            .is_some_and(|running| write_line(running, &line))
    }
}

impl NativeTransport {
    /// A new engine process, or none, with why in the diagnostics.
    fn spawn_noting_failure(&self) -> Option<Process> {
        match self.spawn() {
            Ok(spawned) => Some(spawned),
            Err(error) => {
                self.diagnostics
                    .lock()
                    .unwrap()
                    .push_back(format!("the engine could not start: {error}"));
                None
            }
        }
    }
}

/// Sends one line to the engine process: whether it went.
fn write_line(running: &mut Process, line: &str) -> bool {
    writeln!(running.stdin, "{line}").is_ok() && running.stdin.flush().is_ok()
}

impl Drop for NativeTransport {
    fn drop(&mut self) {
        if let Some(mut process) = self.process.lock().unwrap().take() {
            // Closing stdin ends the engine process's loop.
            drop(process.stdin);
            let _ = process.child.wait();
        }
    }
}
