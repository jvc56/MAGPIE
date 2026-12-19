use serde::{Deserialize, Serialize};

/// Whether a table loads.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum TablePolicy {
    /// When it's on disk and memory allows.
    Auto,
    Off,
    /// Whenever it's on disk, whatever the memory; none is built for it
    /// (the desktop's word maps, which the GUI builds).
    On,
}

impl TablePolicy {
    pub fn wire_value(self) -> &'static str {
        match self {
            TablePolicy::Auto => "auto",
            TablePolicy::Off => "false",
            TablePolicy::On => "true",
        }
    }
}

/// How much of the machine the engine uses (§5.1: budgets are engine
/// config). `magpie-client` picks the defaults for its target.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct EngineBudget {
    pub threads: u32,
    pub wordmap: TablePolicy,
    pub rack_info_table: TablePolicy,
    /// Census rollouts (D41).
    pub census: bool,
    /// Sims at a game turn infer the opponent's leave (D34).
    pub inference: bool,
    /// A sim at a game's first move shows the opening book's results, when
    /// there is a book for the lexicon (D20, desktop).
    #[serde(default)]
    pub opening_book: bool,
    /// Searches with 4 tiles or fewer in the bag keep the word map. A
    /// phone sets it aside for the endgame's memory (D3).
    #[serde(default = "keeps_word_map")]
    pub late_game_wordmap: bool,
}

fn keeps_word_map() -> bool {
    true
}

/// How to start an engine.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct EngineConfig {
    pub budget: EngineBudget,
    /// The engine's data folders, searched in order; the first is written
    /// to. Desktop only.
    pub data_paths: Vec<String>,
    /// The executable to start as the engine process, instead of the app's
    /// own (for tests). Desktop only.
    #[serde(default)]
    pub engine_executable: Option<String>,
    /// The URL under which the web build's `engine/` and `data/`
    /// directories are served, ending in `/`; the page's own directory when
    /// unset. Web only.
    #[serde(default)]
    pub web_root: Option<String>,
}
