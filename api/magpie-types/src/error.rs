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
            EngineError::Engine(message) => write!(formatter, "{}", user_message(message)),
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

/// An engine message without the engine's `(error N) ` codes, which mean
/// nothing to a player.
pub fn user_message(message: &str) -> String {
    message
        .lines()
        .map(|line| {
            let line = line.trim();
            match line
                .strip_prefix("(error ")
                .and_then(|rest| rest.split_once(") "))
            {
                Some((code, text)) if code.chars().all(|c| c.is_ascii_digit()) => text,
                _ => line,
            }
        })
        .filter(|line| !line.is_empty())
        .collect::<Vec<_>>()
        .join("\n")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn hides_error_codes() {
        let error = EngineError::Engine("(error 21) Enter a rack to analyze.\n".into());
        assert_eq!(error.to_string(), "Enter a rack to analyze.");
    }
}
