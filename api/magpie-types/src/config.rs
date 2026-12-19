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

/// How a leave is valued for the tiles unseen now (MAGPIE's `-poolshift`,
/// src/ent/pool_shift.h): a leave's value is an average over the pools of
/// the games it was trained on, which the pool shift corrects for the pool
/// the play really draws from.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum PoolShift {
    /// The exact leave values: a leave is worth the mean value of the full
    /// racks it becomes over every draw from the unseen tiles, read from the
    /// leaves' rack value table (`<leaves>.rvt`). Movegen and a sim's
    /// candidates use them; a sim builds the exact leaves of its pool once
    /// and its rollouts shift those linearly. Leaves without a table that
    /// fits them get `Linear` instead.
    Exact,
    /// The first-order correction at weight 1.2.
    Linear,
    /// None: MAGPIE's default.
    #[default]
    Off,
}

impl PoolShift {
    /// The value of `-poolshift`, as the configure request carries it.
    pub fn wire_value(self) -> &'static str {
        match self {
            PoolShift::Exact => "exact",
            PoolShift::Linear => "1.2",
            PoolShift::Off => "0",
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
    /// The pool shift of analyses and of static move generation; off, as
    /// in MAGPIE, unless the client sets it (MAGPIEdx: exact).
    #[serde(default)]
    pub pool_shift: PoolShift,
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
