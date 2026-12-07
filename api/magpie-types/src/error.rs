use std::fmt;

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum EngineError {
    /// The engine refused or failed the request, with its message.
    Engine(String),
    /// The engine stopped (crashed or was closed) before answering.
    Disconnected,
    /// The engine speaks another protocol version.
    VersionMismatch { engine: u32, client: u32 },
    /// The engine's answer didn't parse.
    Protocol(String),
    /// A game names a lexicon this engine can't play, with one it can
    /// suggest instead (D52).
    UnsupportedLexicon {
        name: String,
        suggestion: Option<String>,
    },
}

impl fmt::Display for EngineError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            EngineError::Engine(message) => write!(formatter, "{}", message.trim()),
            EngineError::Disconnected => write!(formatter, "The engine stopped."),
            EngineError::VersionMismatch { engine, client } => write!(
                formatter,
                "The engine speaks protocol {engine}, but this app needs {client}."
            ),
            EngineError::Protocol(message) => {
                write!(formatter, "The engine sent an unreadable answer: {message}")
            }
            EngineError::UnsupportedLexicon { name, suggestion } => match suggestion {
                Some(suggestion) => write!(
                    formatter,
                    "{name} isn't available here. Open the game as {suggestion}?"
                ),
                None => write!(formatter, "{name} isn't available here."),
            },
        }
    }
}

impl std::error::Error for EngineError {}
