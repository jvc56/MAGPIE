//! What every backend shares: request ids, replies waiting for their
//! request, and the event streams of analyses. A backend only moves lines.

use futures::channel::oneshot;
use magpie_types::wire::{Incoming, Request};
use magpie_types::{AnalysisEvent, EngineError};
use serde_json::Value;
use std::collections::HashMap;
use std::sync::{Arc, Mutex};

/// Sends one request line to the engine. Returns false when the engine is
/// gone.
pub(crate) trait Transport: Send + Sync {
    fn send_line(&self, line: String) -> bool;
}

#[derive(Default)]
struct State {
    next_id: u64,
    replies: HashMap<u64, oneshot::Sender<Result<Value, EngineError>>>,
    analyses: HashMap<u64, async_channel::Sender<AnalysisEvent>>,
    /// The analysis the engine runs or will run next.
    current_analysis: Option<u64>,
}

#[derive(Clone, Default)]
pub(crate) struct Connection {
    state: Arc<Mutex<State>>,
}

impl Connection {
    fn next_id(state: &mut State) -> u64 {
        state.next_id += 1;
        state.next_id
    }

    /// Sends a request and returns a future for its reply.
    pub(crate) fn request(
        &self,
        transport: &dyn Transport,
        request: &Request,
    ) -> oneshot::Receiver<Result<Value, EngineError>> {
        let (sender, receiver) = oneshot::channel();
        let id = {
            let mut state = self.state.lock().unwrap();
            let id = Self::next_id(&mut state);
            state.replies.insert(id, sender);
            id
        };
        if !transport.send_line(request.to_line(id)) {
            self.fail_reply(id);
        }
        receiver
    }

    /// Starts an analysis: its reply and events both arrive on the returned
    /// stream, an error reply as `Failed`.
    pub(crate) fn analyze(
        &self,
        transport: &dyn Transport,
        request: &Request,
    ) -> (u64, async_channel::Receiver<AnalysisEvent>) {
        let (sender, receiver) = async_channel::unbounded();
        let id = {
            let mut state = self.state.lock().unwrap();
            let id = Self::next_id(&mut state);
            state.analyses.insert(id, sender);
            state.current_analysis = Some(id);
            id
        };
        if !transport.send_line(request.to_line(id)) {
            self.finish_analysis(
                id,
                AnalysisEvent::Failed(EngineError::Disconnected.to_string()),
            );
        }
        (id, receiver)
    }

    pub(crate) fn is_current_analysis(&self, id: u64) -> bool {
        self.state.lock().unwrap().current_analysis == Some(id)
    }

    fn fail_reply(&self, id: u64) {
        let sender = self.state.lock().unwrap().replies.remove(&id);
        if let Some(sender) = sender {
            let _ = sender.send(Err(EngineError::Disconnected));
        }
    }

    fn finish_analysis(&self, id: u64, event: AnalysisEvent) {
        let sender = {
            let mut state = self.state.lock().unwrap();
            if state.current_analysis == Some(id) {
                state.current_analysis = None;
            }
            state.analyses.remove(&id)
        };
        if let Some(sender) = sender {
            let _ = sender.try_send(event);
        }
    }

    /// Routes one line from the engine.
    pub(crate) fn handle_line(&self, line: &str) {
        let line = line.trim();
        if line.is_empty() {
            return;
        }
        match Incoming::parse(line) {
            Ok(Incoming::Reply { id, body }) => {
                let reply = self.state.lock().unwrap().replies.remove(&id);
                if let Some(sender) = reply {
                    let _ = sender.send(magpie_types::wire::reply_result(body));
                    return;
                }
                // An analysis's reply: only an error matters, as its end.
                if let Err(error) = magpie_types::wire::reply_result(body) {
                    self.finish_analysis(id, AnalysisEvent::Failed(error.to_string()));
                }
            }
            Ok(Incoming::Event { id, event }) => {
                let event = event.into_analysis_event();
                if event.is_final() {
                    self.finish_analysis(id, event);
                } else {
                    let sender = self.state.lock().unwrap().analyses.get(&id).cloned();
                    if let Some(sender) = sender {
                        let _ = sender.try_send(event);
                    }
                }
            }
            Err(_) => {}
        }
    }

    /// The engine is gone: every waiting request fails.
    #[cfg_attr(not(any(feature = "native", feature = "web")), allow(dead_code))]
    pub(crate) fn disconnect(&self) {
        let (replies, analyses) = {
            let mut state = self.state.lock().unwrap();
            state.current_analysis = None;
            (
                std::mem::take(&mut state.replies),
                std::mem::take(&mut state.analyses),
            )
        };
        for (_, sender) in replies {
            let _ = sender.send(Err(EngineError::Disconnected));
        }
        for (_, sender) in analyses {
            let _ = sender.try_send(AnalysisEvent::Failed(EngineError::Disconnected.to_string()));
        }
    }
}
