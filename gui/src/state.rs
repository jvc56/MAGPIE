//! App state (§6.2): signals the components read, and the actions that
//! change them through the engine.
//!
//! Actions spawn their tasks on the root scope (`spawn_forever`): one
//! started from a dialog would otherwise be cancelled when the dialog
//! closes.

use crate::entry::{DraftTile, HeldTile, PendingBlank, TypingCursor};
use crate::game_analysis::{PickedMethod, SimMethod, SimPlan};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    display_letter, join_letters, move_key, split_letters, typed_placement_tiles, AnalysisEvent,
    AnalysisRequest, AnalysisSnapshot, ChallengeRule, Distribution, EndgameLine, EndgameMove,
    EndgameParams, EngineError, EngineOptions, GameAction, GameRecord, GameUpdate, GenOpts,
    InferParams, Inference, LexiconInfo, Move, MoveKey, MoveKind, PegParams, PlyStat, Position,
    SimAdjustment, SimParams,
};
use magpie_client::{AnalysisHandle, Engine};
use serde::{Deserialize, Serialize};
use std::rc::Rc;

/// The most endgame lines a solve lists: the engine's limit
/// (endgame.h's `MAX_ENDGAME_DISPLAY_PVS`).
pub const ENDGAME_MAX_LINES: u32 = 100;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Tab {
    History,
    /// The engine's tabs (Moves, Sim, Infer, Solve) at the turn shown, with
    /// the settings under them.
    Engine,
}

#[derive(Clone, Debug, PartialEq)]
pub enum Dialog {
    NewGame,
    OpenGcg,
    /// A game from cross-tables, woogles.io or a GCG's link, as the command
    /// line's `load` takes one.
    About,
    /// Help ▸ Using MAGPIEdx: the user guide (components/guide.rs).
    Guide,
    Share,
    /// The letter for a blank being put down.
    BlankPicker,
    /// A letter for the typing square, for keyboards without it.
    LetterPicker,
    /// The keyboard shortcuts (shortcuts.rs).
    Shortcuts,
    /// Anagram Search: a word checked, and the words letters spell
    /// (words.rs).
    Words,
    /// Every setting, a section at a time (components/settings.rs).
    Settings(SettingsSection),
    /// Find an annotated game on cross-tables (find_games.rs).
    FindGames,
    /// Follow a woogles.io game as it is played (live.rs).
    FollowWoogles,
    /// Contribute to birdtest (contribute.rs).
    Contribute,
    /// The positions a file or paste of several CGPs holds, to open one.
    Positions(Vec<String>),
    /// A play forming a phony, being listed in Moves or committed: was it
    /// challenged off, or did it stay? Asked once for each play and turn.
    Phony(Box<PhonyCommit>),
    /// Closing a game tab with changes not saved: its id and name.
    CloseTab(crate::game_tabs::TabId, String),
    /// A folder picked to analyze: whose moves (folder_run.rs).
    AnalyzeFolder(crate::folder_run::FolderChoice),
    /// Marking a lost turn (double challenge) on the play at event `index`,
    /// which takes off the `cuts` events after it: go on?
    LostTurnCuts {
        index: usize,
        cuts: usize,
    },
    /// The points each player loses for going over time (overtime.rs).
    Overtime,
    /// Stopping a game against MAGPIE, to analyze or edit it: go on?
    StopPlaying,
    /// No longer following the contribution, by the Live chip or by closing
    /// its tab (the tab given): go on contributing?
    StopFollowing(Option<crate::game_tabs::TabId>),
}

/// A pre-endgame draw's line on the board: the play (`ucgi`), the line's
/// moves after it as the solver writes them, which draw it is, and how
/// many of the moves are shown.
#[derive(Clone, Debug, PartialEq)]
pub struct PegLinePreview {
    pub ucgi: String,
    pub moves: Vec<String>,
    pub draw: String,
    pub through: usize,
}

/// A play forming a phony, being listed in Moves or committed
/// (Dialog::Phony).
#[derive(Clone, Debug, PartialEq)]
pub struct PhonyCommit {
    /// The play in the engine's notation, and as shown.
    pub ucgi: String,
    pub text: String,
    /// The words it forms that the lexicon lacks.
    pub words: Vec<String>,
    /// Where Moves lists it, when it is being listed; `None` when it is
    /// being committed.
    pub listing: Option<PhonyListing>,
}

/// The engine's warnings on a move committed, but for its lines saying
/// which phonies the move forms.
fn without_phony_warnings(warning: &str) -> String {
    warning
        .lines()
        .filter(|line| !line.trim_start().starts_with("Invalid words formed by "))
        .collect::<Vec<_>>()
        .join("\n")
        .trim()
        .to_string()
}

/// Where a phony goes in the Moves tab's list: at `rank` when it stays,
/// and when it is challenged off, at `off_rank`, below the pass it acts
/// as, with the pass's equity and leave.
#[derive(Clone, Debug, PartialEq)]
pub struct PhonyListing {
    pub mv: Move,
    pub rank: usize,
    pub off_rank: usize,
    pub pass: Option<Move>,
    /// The move as typed, to select it by once listed.
    pub typed: String,
}

impl Dialog {
    /// The dialog's name, as a screen reader announces it.
    pub fn label(&self) -> &'static str {
        match self {
            Dialog::NewGame => tr!("New game"),
            Dialog::OpenGcg => tr!("Open GCG"),
            Dialog::About => tr!("About MAGPIE"),
            Dialog::Guide => tr!("Using MAGPIEdx"),
            Dialog::Share => tr!("Share"),
            Dialog::BlankPicker => tr!("Choose the blank's letter"),
            Dialog::LetterPicker => tr!("Choose a letter"),
            Dialog::Shortcuts => tr!("Keyboard shortcuts"),
            Dialog::Words => tr!("Anagram Search"),
            Dialog::FindGames => tr!("Find a cross-tables game"),
            Dialog::Settings(_) => tr!("Settings"),
            Dialog::FollowWoogles => tr!("Follow a Woogles game"),
            Dialog::Contribute => tr!("Contribute to birdtest"),
            Dialog::Positions(_) => tr!("Choose a position"),
            Dialog::Phony(_) => tr!("A word not in the lexicon"),
            Dialog::CloseTab(..) => tr!("Close the tab"),
            Dialog::AnalyzeFolder(_) => tr!("Analyze games"),
            Dialog::LostTurnCuts { .. } => tr!("Mark the lost turn"),
            Dialog::Overtime => tr!("Overtime penalties"),
            Dialog::StopPlaying => tr!("Stop playing MAGPIE"),
            Dialog::StopFollowing(_) => tr!("Stop following"),
        }
    }
}

/// What Settings ▸ Reset puts back as it came (game_tabs.rs).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ResetChoice {
    /// Every setting to its default: the layout, colors and shortcuts too.
    pub settings: bool,
    /// The games open and their tabs: one new game is left.
    pub games: bool,
    /// The analyses kept for turns, and the reports of games not saved to
    /// a file.
    pub analyses: bool,
    /// Downloaded lexica and the tables built for them.
    pub downloads: bool,
}

/// The Settings window's sections, as gui/SETTINGS.md has them: the GUI's
/// own appearance, then MAGPIE's settings by its own sections.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum SettingsSection {
    #[default]
    Appearance,
    History,
    Zen,
    Game,
    Lexicons,
    BoardLayouts,
    LookupTables,
    MoveGeneration,
    Simulation,
    Rlamc,
    Inference,
    /// The Endgame and PEG tabs, and what their solvers share.
    EndgamePeg,
    Analyze,
    Annotation,
    Session,
    /// Which of the app's data to put back as it came.
    Reset,
}

impl SettingsSection {
    pub const ALL: [SettingsSection; 16] = [
        SettingsSection::Appearance,
        SettingsSection::History,
        SettingsSection::Zen,
        SettingsSection::Game,
        SettingsSection::Lexicons,
        SettingsSection::BoardLayouts,
        SettingsSection::LookupTables,
        SettingsSection::MoveGeneration,
        SettingsSection::Simulation,
        SettingsSection::Rlamc,
        SettingsSection::Inference,
        SettingsSection::EndgamePeg,
        SettingsSection::Analyze,
        SettingsSection::Annotation,
        SettingsSection::Session,
        SettingsSection::Reset,
    ];

    pub fn name(self) -> &'static str {
        match self {
            SettingsSection::Appearance => tr!("Appearance"),
            SettingsSection::History => trc!("settings section", "History"),
            SettingsSection::Zen => tr!("Zen mode"),
            SettingsSection::Game => trc!("settings section", "Game"),
            SettingsSection::Lexicons => tr!("Lexicons"),
            SettingsSection::BoardLayouts => tr!("Board layouts"),
            SettingsSection::LookupTables => tr!("Lookup tables"),
            SettingsSection::MoveGeneration => tr!("Move generation"),
            SettingsSection::Simulation => tr!("Simulation"),
            // i18n: Recursive LAMC, a kind of search a sim makes; a settings section.
            SettingsSection::Rlamc => tr!("RLAMC"),
            SettingsSection::Inference => tr!("Inference"),
            SettingsSection::EndgamePeg => tr!("Endgame and PEG"),
            SettingsSection::Analyze => tr!("Analysis"),
            SettingsSection::Annotation => trc!("settings section", "Streaming"),
            SettingsSection::Session => trc!("settings section", "Session"),
            SettingsSection::Reset => trc!("settings section", "Reset"),
        }
    }

    /// Whether some of its settings show only with Show Advanced: those most
    /// people never need to change (components/settings.rs, where each
    /// section's settings ask `advanced`).
    pub fn has_advanced(self) -> bool {
        !matches!(
            self,
            SettingsSection::Appearance
                | SettingsSection::History
                | SettingsSection::Zen
                | SettingsSection::Lexicons
                | SettingsSection::BoardLayouts
                | SettingsSection::MoveGeneration
                | SettingsSection::Annotation
                | SettingsSection::Reset
        )
    }

    /// A line on what the section's settings are for.
    pub fn about(self) -> &'static str {
        match self {
            SettingsSection::Appearance | SettingsSection::Zen => "",
            SettingsSection::History => {
                tr!("What the game's history shows of each move, and the text's size.")
            }
            SettingsSection::Game => tr!("What a new game starts with."),
            SettingsSection::Lexicons => {
                tr!("The word lists games are played with, and their definitions and tables.")
            }
            SettingsSection::BoardLayouts => {
                tr!("The boards a game can be played on: MAGPIE's, and those you make.")
            }
            SettingsSection::LookupTables => {
                tr!("Tables that make analysis faster, for disk and memory.")
            }
            SettingsSection::MoveGeneration => {
                tr!("How many plays Moves lists, and a sim starts from.")
            }
            SettingsSection::Simulation => {
                tr!("The Sim tab's sims: how deep, how long, and when to stop.")
            }
            SettingsSection::Rlamc => {
                tr!("Recursive LAMC: the plays in a sim's rollouts chosen by small searches of their own, a level of search inside another.")
            }
            SettingsSection::Inference => {
                tr!("The Infer tab, and the inference a sim makes first.")
            }
            SettingsSection::EndgamePeg => {
                tr!("The Endgame tab, with the bag empty, the PEG tab, with 1 to 7 tiles in the bag, and what their solvers share.")
            }
            SettingsSection::Analyze => {
                tr!("Going through a game's turns; Analyze game: whose moves, how much time per turn, and how it grades them; and how MAGPIE searches its moves when you play it.")
            }
            SettingsSection::Annotation => {
                tr!("Streaming mode: write the game's scores, unseen tiles, a picture of the board and the engine's analysis to files for a stream, as the game is entered.")
            }
            SettingsSection::Session => {
                tr!("The app itself, and how much of the computer the engine uses.")
            }
            SettingsSection::Reset => tr!("Puts MAGPIEdx back as it came, in whole or in part."),
        }
    }
}

/// A ranked candidate: static, with its sim statistics, or the first move
/// of an endgame line.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Choice {
    pub mv: Move,
    /// Its place in the ranking, from 1; `None` for a played move shown
    /// below the ranking it isn't part of (an endgame's best lines).
    pub rank: Option<usize>,
    pub win_pct: Option<f64>,
    pub sim_equity: Option<f64>,
    /// The standard errors of a sim's `win_pct` and `sim_equity`.
    #[serde(default)]
    pub win_error: Option<f64>,
    #[serde(default)]
    pub equity_error: Option<f64>,
    /// A sim's blended utility (win % blended with spread), which it ranks
    /// its plays by, on win %'s scale, and its standard error.
    #[serde(default)]
    pub utility: Option<f64>,
    #[serde(default)]
    pub utility_error: Option<f64>,
    pub rollouts: u64,
    /// The `ucgi` of the play that made this one not worth simming, being
    /// worth at least as much whatever happens (`SimPlay::dominated_by`).
    #[serde(default)]
    pub dominated_by: Option<String>,
    /// A finished analysis's gap from the best play by plain static equity
    /// (no PAT or dynamic leaves), in points, which marks a play that sims
    /// or solves best though it looked worse.
    #[serde(default)]
    pub plain_gap: Option<f64>,
    /// A sim's statistics for each ply after the play: the mean score and
    /// bingo chance of whoever moves then.
    #[serde(default)]
    pub plies: Vec<PlyStat>,
    pub endgame: Option<EndgameChoice>,
    pub peg: Option<PegChoice>,
}

impl Choice {
    /// `mv` at `rank`, with nothing yet but its static evaluation.
    pub fn unsimmed(mv: Move, rank: usize) -> Choice {
        Choice {
            mv,
            rank: Some(rank),
            win_pct: None,
            sim_equity: None,
            win_error: None,
            utility: None,
            utility_error: None,
            equity_error: None,
            rollouts: 0,
            dominated_by: None,
            plain_gap: None,
            plies: Vec::new(),
            endgame: None,
            peg: None,
        }
    }
}

/// What a pre-endgame solve says of a move.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct PegChoice {
    /// Mean spread over the draw orders, when known: not from a solve that
    /// looks only for wins, which proves each draw's result and not its
    /// spread.
    pub spread: Option<f64>,
    /// Wins, ties and losses over the draw orders, as "5–1–2"; empty when
    /// the move was cut short.
    pub record: String,
    /// The endgame depth it was solved to; 0 for the quick first ranking.
    pub depth: i32,
    /// Cut short once it could not catch the best: its win chance is the
    /// most it could reach.
    pub cut: bool,
    /// Wins, ties and losses over the draw orders, for its bar; `None`
    /// when cut short (or saved before these were kept).
    #[serde(default)]
    pub outcomes: Option<(i64, i64, i64)>,
}

/// What an endgame line adds to its first move.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct EndgameChoice {
    /// The spread the player to move gains.
    pub value: i32,
    /// The whole line, to preview move by move, and how many of its moves
    /// the exact search found.
    #[serde(default)]
    pub line: Vec<EndgameMove>,
    #[serde(default)]
    pub exact: usize,
    /// The depth of the search that valued it.
    #[serde(default)]
    pub depth: i32,
    /// While the search may still change it.
    #[serde(default)]
    pub provisional: bool,
}

impl EndgameChoice {
    fn from_line(line: &EndgameLine) -> EndgameChoice {
        EndgameChoice {
            value: line.value,
            line: line.moves.clone(),
            exact: line.exact,
            depth: line.depth,
            provisional: line.provisional,
        }
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub enum AnalysisKind {
    #[default]
    Sim,
    Endgame,
    /// The pre-endgame solver, with 1 to 4 tiles in the bag.
    Peg,
    /// What the player who just moved most likely kept.
    Infer,
}

impl AnalysisKind {
    pub fn name(self) -> &'static str {
        match self {
            AnalysisKind::Sim => tr!("Simulation"),
            AnalysisKind::Endgame => tr!("Endgame"),
            // i18n: The pre-endgame solver.
            AnalysisKind::Peg => tr!("PEG"),
            AnalysisKind::Infer => tr!("Inference"),
        }
    }

    /// Its name in English, as `SimStatus::ended` keeps it.
    fn english(self) -> &'static str {
        match self {
            AnalysisKind::Sim => "Simulation",
            AnalysisKind::Endgame => "Endgame",
            AnalysisKind::Peg => "PEG",
            AnalysisKind::Infer => "Inference",
        }
    }
}

/// How a sim was left when its game's tab was left, as
/// `SimStatus::ended` keeps it.
pub const PAUSED_ELSEWHERE: &str = n!("Paused when you went to another game");

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct SimStatus {
    pub kind: AnalysisKind,
    pub running: bool,
    pub iterations: u64,
    pub seconds: f64,
    /// An endgame's depth searched, and whether it searched to the end.
    pub depth: i32,
    pub searched_out: bool,
    /// How long an endgame analysis has run: `seconds` is its search's
    /// time, which stops when it has searched to the end, while the lines
    /// after the best are solved.
    pub elapsed: f64,
    /// A pre-endgame solve's stage, and how many of its plays it solved.
    pub stage: i32,
    pub completed: u32,
    pub total: u32,
    /// What a pre-endgame solve is working on: the play or plays being
    /// solved, and their draws (the PEG tab's In progress table).
    #[serde(skip)]
    pub peg_working: Option<magpie_client::types::PegWorking>,
    /// Paused in place; the engine keeps its results.
    pub paused: bool,
    /// Whether the engine has said every worker stopped: until then a pause
    /// shows as pausing (a sim's LAMC search or table build runs to its end).
    pub pause_settled: bool,
    /// How the last sim ended, when it has, in English, as it is kept:
    /// "Simulation finished"; `ended_text` says it in the language spoken.
    pub ended: Option<String>,
    /// A sim's time limit when it counts its inference, and how long the
    /// inference took (D47).
    pub limit_seconds: u64,
    pub inference_seconds: Option<f64>,
    /// Whether the sim's time limit starts after its inference, so the
    /// status strip's time fills from there.
    #[serde(default)]
    pub limit_after_inference: bool,
    /// Whether the sim infers the opponent's rack first: until it has
    /// iterations, that is what it is doing.
    pub infers: bool,
    /// A sim at the first move answered from the opening book (D20).
    pub from_book: bool,
    /// The challenge bonuses and challenged-off phonies a sim's plays were
    /// simmed with: when the Moves tab's marks differ, the sim is stale.
    pub adjustments: Vec<SimAdjustment>,
    /// The plays a sim was of, when it was of some chosen alone, and those
    /// typed that were added to it, in the engine's notation: what a sim
    /// started again to add another play has too.
    pub named: Vec<String>,
    pub added: Vec<String>,
    /// The plays taken out of its list while it ran, which the engine goes
    /// on simming.
    pub removed: Vec<String>,
    /// The key these results are kept under, or will be (review.rs): what
    /// tells whether the engine holds a pre-endgame solve's draws.
    #[serde(skip)]
    pub kept_key: Option<String>,
    /// A sim stopped by leaving its game tab, which Continue carries on.
    #[serde(skip)]
    pub left_paused: bool,
    /// The limits the status strip fills toward: the analysis's time limit
    /// and a sim's iteration limit, 0 for none.
    #[serde(default)]
    pub meter_seconds: u64,
    #[serde(default)]
    pub meter_iterations: u64,
}

impl SimStatus {
    /// How the last sim ended, when it has, as it is shown.
    pub fn ended_text(&self) -> Option<String> {
        let ended = self.ended.as_deref()?;
        if ended == PAUSED_ELSEWHERE {
            return Some(crate::i18n::text(PAUSED_ELSEWHERE).to_string());
        }
        let Some(outcome) = ended.strip_prefix(self.kind.english()).map(str::trim_start) else {
            // Kept by Analyze game, the outcome alone.
            return Some(
                match ended {
                    "finished" => trc!("analysis", "finished"),
                    "stopped" => trc!("analysis", "stopped"),
                    other => other,
                }
                .to_string(),
            );
        };
        let text = match (self.kind, outcome) {
            (AnalysisKind::Sim, "finished") => tr!("Simulation finished"),
            (AnalysisKind::Sim, "stopped") => tr!("Simulation stopped"),
            (AnalysisKind::Sim, "stopped before it had results") => {
                tr!("Simulation stopped before it had results")
            }
            (AnalysisKind::Sim, "failed") => tr!("Simulation failed"),
            (AnalysisKind::Endgame, "finished") => tr!("Endgame finished"),
            (AnalysisKind::Endgame, "stopped") => tr!("Endgame stopped"),
            (AnalysisKind::Endgame, "stopped before it had results") => {
                tr!("Endgame stopped before it had results")
            }
            (AnalysisKind::Endgame, "failed") => tr!("Endgame failed"),
            // i18n: PEG is the pre-endgame solver.
            (AnalysisKind::Peg, "finished") => tr!("PEG finished"),
            (AnalysisKind::Peg, "stopped") => tr!("PEG stopped"),
            (AnalysisKind::Peg, "stopped before it had results") => {
                tr!("PEG stopped before it had results")
            }
            (AnalysisKind::Peg, "failed") => tr!("PEG failed"),
            (AnalysisKind::Infer, "finished") => tr!("Inference finished"),
            (AnalysisKind::Infer, "stopped") => tr!("Inference stopped"),
            (AnalysisKind::Infer, "stopped before it had results") => {
                tr!("Inference stopped before it had results")
            }
            (AnalysisKind::Infer, "failed") => tr!("Inference failed"),
            _ => ended,
        };
        Some(text.to_string())
    }
}

/// How often a running analysis's results are redrawn at first, at most,
/// in milliseconds, and the range Settings ▸ Session offers.
pub const DEFAULT_ANALYSIS_REDRAW_MS: u32 = 500;
pub const ANALYSIS_REDRAW_MS: [u32; 7] = [200, 300, 500, 750, 1000, 1500, 2000];

/// The time limit and the iteration limit an analysis runs to, 0 for none,
/// for its status strip to fill toward.
pub fn meter_limits(request: &AnalysisRequest) -> (u64, u64) {
    match request {
        AnalysisRequest::Sim(params) => (params.seconds, params.iterations),
        AnalysisRequest::Endgame(params) => (params.seconds, 0),
        AnalysisRequest::Peg(params) => (params.seconds, 0),
        AnalysisRequest::Infer(_) => (0, 0),
        AnalysisRequest::Choose(params) => (params.seconds, 0),
        AnalysisRequest::Challenge(params) => (params.seconds, 0),
    }
}

/// The color theme (D39).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Theme {
    #[default]
    Dark,
    Light,
    /// Follows the system's light or dark setting.
    System,
}

impl Theme {
    /// The `data-theme` value assets/main.css keys off.
    pub fn attribute(self) -> &'static str {
        match self {
            Theme::Dark => "dark",
            Theme::Light => "light",
            Theme::System => "system",
        }
    }
}

/// What the Sim tab orders its plays by at first (Settings ▸ Simulation):
/// the blended utility the sim ranks them by (its own order), their win %,
/// or their equity. A column's heading orders them by it too.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum SimSort {
    #[default]
    Utility,
    Win,
    Equity,
}

/// How a played tile shows who played it (Settings ▸ Appearance).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum TileOwner {
    #[default]
    None,
    /// A strip along the tile's foot, with the value above it.
    Strip,
    /// A strip along the tile's top.
    Top,
    /// A triangle in the tile's top-left corner.
    Corner,
    /// Each player's tiles in their own face color.
    Tint,
    /// A ring round the tile.
    Ring,
}

impl TileOwner {
    pub const ALL: [TileOwner; 6] = [
        TileOwner::None,
        TileOwner::Strip,
        TileOwner::Top,
        TileOwner::Corner,
        TileOwner::Tint,
        TileOwner::Ring,
    ];

    /// The board's class suffix, `owners-…`, that assets/main.css keys off,
    /// and the setting's value.
    pub fn attribute(self) -> &'static str {
        match self {
            TileOwner::None => "none",
            TileOwner::Strip => "strip",
            TileOwner::Top => "top",
            TileOwner::Corner => "corner",
            TileOwner::Tint => "tint",
            TileOwner::Ring => "ring",
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            // i18n: How the board shows whose tile a tile is.
            TileOwner::None => tr!("Not shown"),
            TileOwner::Strip => tr!("Strip along the foot"),
            TileOwner::Top => tr!("Strip along the top"),
            TileOwner::Corner => tr!("Corner tab"),
            TileOwner::Tint => tr!("Tile color"),
            TileOwner::Ring => tr!("Ring"),
        }
    }
}

/// Which plays the history marks with their grades.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum HistoryGrades {
    /// Every play graded, by Analyze game or by its own analysis.
    All,
    /// The plays of the players Analyze game last analyzed in the game
    /// (this session, else in the report kept for it).
    #[default]
    Analyzed,
    /// None.
    Off,
}

/// Which columns a list of plays shows, the Moves list's or the Sim list's
/// (play_columns.rs): the rank (#), score (Sc), leave (Lv), leave value
/// (Val), PAT, raw equity (Raw: the score and the leave's own value, without
/// pool shift or PAT) and equity (Eq: with both, before any sim); and of a
/// sim, its equity (SEq), win % (W%), blended utility (BU), iterations
/// (It), and each ply's mean score (PnS) and bingo chance (PnB), for as many plies as Plies shown says. The play itself
/// always shows.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct PlayColumns {
    pub rank: bool,
    pub score: bool,
    pub leave: bool,
    pub leave_value: bool,
    pub pat: bool,
    pub raw_equity: bool,
    pub equity: bool,
    pub sim_equity: bool,
    pub win: bool,
    pub utility: bool,
    pub iterations: bool,
    pub ply_scores: bool,
    pub ply_bingos: bool,
}

impl Default for PlayColumns {
    fn default() -> Self {
        PlayColumns {
            rank: true,
            score: true,
            leave: true,
            leave_value: true,
            pat: true,
            raw_equity: false,
            equity: true,
            sim_equity: true,
            win: true,
            utility: false,
            iterations: true,
            ply_scores: true,
            ply_bingos: true,
        }
    }
}

impl PlayColumns {
    /// The Sim list's at first: without the static equity or its parts,
    /// which leave its results the room.
    pub fn sim_default() -> Self {
        PlayColumns {
            equity: false,
            ..PlayColumns::default().without_parts()
        }
    }

    /// These columns without the parts of the static equity: Val, PAT and
    /// Raw.
    fn without_parts(self) -> Self {
        PlayColumns {
            leave_value: false,
            pat: false,
            raw_equity: false,
            ..self
        }
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct Settings {
    /// The settings' version, for bringing older ones up to date; settings
    /// saved before there was one are version 0.
    #[serde(default)]
    pub version: u32,
    pub theme: Theme,
    /// The language the app speaks, by its code ("fr"); unset, the
    /// system's (i18n.rs).
    pub language: Option<String>,
    pub lexicon: String,
    /// The board layout new games are on; empty for the standard one.
    pub board_layout: String,
    pub plies: u32,
    /// The one count of plays before they went by the bag's stage, kept to
    /// bring older settings up to date.
    pub num_plays: u32,
    /// How many plays Moves lists and a sim simulates, by how full the bag
    /// is (`play_stages`, `plays_for`).
    pub play_stages: Vec<PlayStage>,
    /// How many of the opponent's plays the Threats tab lists.
    pub threat_count: u32,
    /// 0: until stopped.
    pub sim_seconds: u64,
    /// Whether to pause analysis while the tab is hidden (web, D28); unset
    /// follows the device: on for phones, off for desktop browsers.
    pub pause_when_hidden: Option<bool>,
    /// New games: whether against MAGPIE, who moves first, and the
    /// challenge rule.
    pub against_magpie: bool,
    pub seat: crate::play::Seat,
    /// Whether, in a game against MAGPIE, nothing says a play of the
    /// user's is a phony before MAGPIE has had its say: MAGPIE challenges
    /// one off only when that is worth more to it than letting it stand.
    /// Off, MAGPIE challenges every phony. Not under the void rule, which
    /// refuses phonies.
    pub magpie_hidden_phonies: bool,
    /// Whether a game against MAGPIE is played on clocks: each player has
    /// `magpie_clock_minutes` (half a minute at the least), and `magpie_increment`
    /// seconds more after each of their moves; then loses
    /// `magpie_overtime_penalty` points for each minute (or, with
    /// `magpie_penalty_per_second`, second), or part of one, over, and
    /// loses the game `magpie_max_overtime` minutes over (at 0:00 with 0).
    pub magpie_clock: bool,
    pub magpie_clock_minutes: f64,
    /// Whether MAGPIE starts with a time of its own,
    /// `magpie_own_clock_minutes`, rather than the human's
    /// `magpie_clock_minutes`. Each is set apart from the other: MAGPIE's
    /// is the human's when first ticked (none until then), and neither
    /// follows the other after.
    pub magpie_clock_differs: bool,
    pub magpie_own_clock_minutes: Option<f64>,
    pub magpie_increment: u32,
    pub magpie_overtime_penalty: u32,
    pub magpie_penalty_per_second: bool,
    pub magpie_max_overtime: u32,
    /// Whether, in a game against MAGPIE, the Moves tab leaves out the
    /// plays' scores.
    pub magpie_hide_scores: bool,
    /// The challenge rule, when one was picked; until then each lexicon's
    /// own (`default_challenge_rule`).
    pub challenge_rule: ChallengeRule,
    pub challenge_rule_chosen: bool,
    /// Whether MAGPIE, playing a game, searches its moves with settings of
    /// its own (`magpie_search`), rather than Analyze game's (Settings ▸
    /// Analysis): how long it takes, and when its late sims, which are
    /// longer, begin. The rest is up to MAGPIE.
    pub magpie_own_search: bool,
    pub magpie_search: TurnSearch,
    /// How MAGPIE searches its moves, where it isn't left to MAGPIE: RLAMC
    /// in its sims, inferring the human's rack, the belief networks for
    /// that, and the opening book.
    pub magpie_rlamc: AutoSwitch,
    pub magpie_infer: AutoSwitch,
    pub magpie_belief: AutoSwitch,
    pub magpie_book: AutoSwitch,
    /// The pre-endgame solver's time limit; 0 solves completely, which can
    /// take many minutes with more than one tile in the bag.
    pub peg_seconds: u64,
    /// Whether the pre-endgame solves asked for ignore spread, ranking the
    /// plays by win % alone (on at first); off, they rank by mean spread,
    /// for a game too far gone for win % to tell the plays apart. Analyze
    /// game always ranks by win %.
    pub peg_ignore_spread: bool,
    /// Review (D18): hide the moves after the turn shown, analyze a turn on
    /// going to it, and Analyze game's time per sim.
    pub hide_spoilers: bool,
    /// Whether a play written in a note by its number, `$3`, has its score.
    pub note_play_scores: bool,
    pub auto_analyze: crate::review::AutoAnalyze,
    pub review_seconds: u64,
    /// Analyze game's other settings (Settings ▸ Analysis): whose moves
    /// (`None`: both players'), its time for a sim with RLAMC, a
    /// pre-endgame and an endgame,
    /// up to how many tiles in the bag it solves a pre-endgame exactly
    /// rather than simulating it (the engine's -apegmaxbag), whether it
    /// grades endgames on spread lost or only on the result (-aegspread),
    /// when its sims use RLAMC (-arlamcbag), and whether it sizes mistakes
    /// small, medium and large (-mistakes).
    pub analysis_player: Option<usize>,
    /// The time for a sim with RLAMC, which `review_seconds` is too short
    /// for.
    pub analysis_rlamc_seconds: u64,
    pub analysis_peg_seconds: u64,
    pub analysis_endgame_seconds: u64,
    pub analysis_peg_max_bag: u32,
    pub analysis_endgame_spread: bool,
    #[serde(alias = "analysisRlamc")]
    pub analysis_method: SimPlan,
    pub analysis_rlamc_bag: u32,
    pub analysis_sized: bool,
    /// Whether Analyze game takes a turn's own sim, pre-endgame solve and
    /// endgame solve, one run at the turn rather than by Analyze game, in
    /// place of searching the turn again: each on at first. Off, it
    /// searches that kind of turn itself, and its analysis replaces the
    /// turn's.
    pub analysis_reuse_sim: bool,
    pub analysis_reuse_peg: bool,
    pub analysis_reuse_endgame: bool,
    /// Whether the table of each player's mistakes and losses shows under
    /// the history of a game analyzed; hidden, its heading's Show shows it.
    pub summary_history: bool,
    /// Whether Settings always shows its advanced settings, rather than
    /// only with a section's Show Advanced.
    pub always_advanced: bool,
    /// Whether the win % graph shows under the history's analysis summary,
    /// and under a game's turns in a report (win_graph.rs); hidden, its
    /// heading's Show shows it.
    pub win_graph_history: bool,
    pub win_graph_report: bool,
    /// Whether Analyze game goes to each turn as it reaches it, showing its
    /// analysis in the Engine panel, while you haven't gone elsewhere.
    pub analysis_follow: bool,
    /// How many game tabs, the ones shown last, keep their analyses in
    /// memory; the others' are read from disk as their turns are shown.
    pub tabs_in_memory: u32,
    pub players: [String; 2],
    /// Whether empty premium squares say TW, DW, TL and DL, or show only
    /// their color.
    pub premium_labels: bool,
    /// Whether empty premium squares are filled with their bonuses' colors,
    /// or plain, as the other squares, always or while the heat map shows.
    pub premium_style: crate::appearance::PremiumStyle,
    /// Whether the board's rows are labeled with letters and its columns
    /// with numbers, rather than the rows with numbers and the columns with
    /// letters. Only the labels: moves keep their standard coordinates.
    /// French coordinates label them so whatever this says.
    pub letter_rows: bool,
    /// How coordinates are written where the app shows a square or a move
    /// and read where one is typed (notation.rs): standard (8D), French
    /// (H4), or as the game's word list goes.
    pub coordinates: crate::notation::CoordinateStyle,
    /// Whether a play put down or picked shows its score in a bubble on
    /// the board.
    pub score_badges: bool,
    /// Whether the tiles, on the board and the rack, show their letters'
    /// scores beside them.
    pub tile_values: bool,
    /// Whether the unseen tiles are hidden, their totals left: to track
    /// them yourself. The panel's Show shows them for a while.
    pub hide_unseen: bool,
    /// Zen mode (components/zen.rs): the board, the rack and the scores
    /// alone, without the menus and the other panels.
    pub zen: bool,
    /// What zen mode shows besides the board and the rack: the scores
    /// (with the clocks of a game on clocks, unless `zen_clocks` is off),
    /// the tiles in the bag, the last move's tiles lit, the board's row
    /// and column labels, and the unseen tiles.
    pub zen_scores: bool,
    pub zen_clocks: bool,
    pub zen_bag: bool,
    pub zen_last_move: bool,
    pub zen_coordinates: bool,
    pub zen_unseen: bool,
    /// Whether a game against MAGPIE starts in zen mode.
    pub zen_against_magpie: bool,
    /// Following woogles.io, once the game followed ends, follow the game
    /// being played then whose players' ratings add up to the most.
    pub follow_top_woogles: bool,
    /// The lexicon the top game followed is in; empty for any.
    pub follow_top_lexicon: String,
    /// The least time a turn takes, in seconds, when the board follows what
    /// MAGPIE works on for birdtest.
    pub contribute_turn_seconds: f64,
    /// How many threads contribute to birdtest; 0 for as many as the
    /// engine uses here (`threads`).
    pub contribute_threads: u32,
    /// How a played tile shows who played it.
    pub tile_owner: TileOwner,
    /// Whether a sim at a game's first move shows the opening book's
    /// results, when the lexicon has a book (D20, desktop).
    #[serde(default)]
    pub opening_book: bool,
    /// How leaves are valued for the tiles unseen now (-poolshift,
    /// Settings ▸ Game): exact at first, for Moves, a sim's
    /// candidates and its root, with the rollouts shifting those linearly.
    /// Saved settings without it get exact too.
    pub pool_shift: magpie_client::types::PoolShift,
    /// Whether the desktop engine uses a lexicon's word map whenever it is
    /// built (on by default), rather than never.
    pub wordmaps: bool,
    /// Whether the browser builds, keeps and uses word maps (D3, web): on
    /// by default but on a phone or tablet, and turned off after a build
    /// that stopped the page.
    pub web_wordmaps: bool,
    /// Whether a game started, opened or shown in a lexicon whose word map
    /// isn't built (or is out of date) builds it, while word maps are used
    /// (lexicons.rs): on by default but on a phone or tablet.
    pub build_wordmaps: bool,
    /// Whether the desktop app looks for a newer release at startup (D37).
    pub check_updates: bool,
    /// How many threads the engine uses; 0 for the device's budget (every
    /// core but one on desktop).
    pub threads: u32,
    /// How often a running analysis's plays and status are redrawn, at
    /// most, in milliseconds: the engine reports every 200 ms, and redrawing
    /// that often can make the window lag on a slower computer.
    pub analysis_redraw_ms: u32,
    /// Linux: the window drawn the compatible way, through XWayland and
    /// without GPU buffers, as before; slower, for a window that stays
    /// blank otherwise. Read at start (platform/desktop.rs).
    pub compatible_graphics: bool,
    /// Where the panels are, and their sizes (layout.rs).
    #[serde(deserialize_with = "crate::layout::lenient")]
    pub layout: crate::layout::Layout,
    /// The room between the columns of the Moves, Sim, Infer and PEG
    /// tables, in pixels.
    pub column_spacing: u32,
    /// How wide a report (a Summary tab, a player's report) is, in
    /// pixels: wider only where a table needs more to show all it holds.
    pub report_width: u32,
    /// Which columns the Moves list shows, and which the Sim list does.
    pub moves_columns: PlayColumns,
    pub sim_columns: PlayColumns,
    /// The columns both lists showed before each had its own, and the
    /// switches for Raw, BU and It then: read to bring older settings up to
    /// date.
    #[serde(skip_serializing)]
    pub play_columns: Option<PlayColumns>,
    #[serde(skip_serializing)]
    pub raw_equity_column: Option<bool>,
    #[serde(skip_serializing)]
    pub show_utility: Option<bool>,
    #[serde(skip_serializing)]
    pub show_iterations: Option<bool>,
    /// Those lists' columns in the user's order, one for both
    /// (play_columns.rs, whose `play_column_order()` has every column).
    pub play_column_order: Vec<crate::play_columns::PlayColumn>,
    /// Whether the history shows each play's rack under it.
    pub history_racks: bool,
    /// Whether, in a game against MAGPIE, the history shows MAGPIE's
    /// racks: off, as across a board, its plays show none.
    pub magpie_racks: bool,
    /// Whether the history shows each play's score and the running total.
    pub history_scores: bool,
    /// Which plays the history marks with their grades: mistakes,
    /// brilliancies and the rest. Only the analyzed players' at first.
    pub grade_marks: HistoryGrades,
    /// The size of the History tab's text, in percent.
    pub history_text_size: u32,
    /// The size of the Engine tab's text, in percent.
    pub engine_text_size: u32,
    /// The size of the unseen tiles' head (how many are unseen and in the
    /// bag, and their vowels and consonants), in percent of its first. The
    /// tiles themselves fit their panel.
    pub unseen_text_size: u32,
    /// The size of the note's text, in percent.
    pub notes_text_size: u32,
    /// The size of the score boxes' names and scores, in percent of the
    /// size they take from their room.
    pub scores_text_size: u32,
    /// The size of Anagram Search's words and box, in percent (words.rs).
    pub anagram_text_size: u32,
    /// Annotation mode's (annotation.rs).
    pub annotation: AnnotationSettings,
    /// Colors of your own, by part (`ColorSlot::key`), as `#rrggbb`.
    pub colors: std::collections::BTreeMap<String, String>,
    /// Keys of your own for the shortcuts, by action (shortcuts.rs), as
    /// "Ctrl+N"; empty for none. An action not here has its default.
    pub shortcuts: std::collections::BTreeMap<String, String>,
    pub tile_style: crate::appearance::TileStyle,
    /// The typeface of the tiles' letters and values.
    pub tile_font: crate::appearance::TileFont,
    /// The size of the tiles' letters, in percent of their first.
    pub tile_text_size: u32,
    /// The size of the rack's tiles and buttons, in percent of their first.
    pub rack_size: u32,
    /// The order a new rack's tiles show in, and Ctrl+K sorts them into.
    pub rack_sort: RackSort,
    /// Whether blanks go before the other tiles, not after them.
    pub rack_blanks_first: bool,
    /// Whether a blank on the board shows its letter in lower case, and
    /// how it is marked beyond its color.
    pub blank_lowercase: bool,
    pub blank_mark: crate::appearance::BlankMark,
    /// The thickness of a blank's inset square or thin circle, in percent
    /// of its first.
    pub blank_mark_width: u32,
    /// The unseen tiles' typeface, and whether they are bold.
    pub unseen_font: crate::appearance::UnseenFont,
    pub unseen_bold: bool,
    /// How the unseen tiles show.
    pub unseen_view: crate::appearance::UnseenView,
    /// Whether the unseen tiles list the blanks first, rather than last.
    pub unseen_blanks_first: bool,
    /// The least and the most size, in pixels, the unseen tiles' letters
    /// take as they fit their panel (assets/dock.js).
    pub unseen_min_px: u32,
    pub unseen_max_px: u32,
    /// The points the +bonus button beside Commit gives a play challenged
    /// off unsuccessfully (MAGPIE's -cb).
    pub challenge_bonus: u32,
    /// Whether committing a move draws a random rack for the next player
    /// (as Random rack does) when the record has none for them.
    pub random_rack_after_commit: bool,
    /// When clicking a played tile shows the definitions of the words
    /// through it, for a lexicon with definitions (definitions.rs).
    pub show_definitions: crate::definitions::ShowDefinitions,
    /// The lexica whose MAGPIE-DATA definitions came by themselves
    /// (definitions.rs): deleting them doesn't bring them back, and the
    /// Lexicons window offers them, or a file of one's own.
    pub definitions_fetched: Vec<String>,
    /// The sim's other settings (SETTINGS.md): its iteration limit (0: none),
    /// the confidence it stops at (-scondition), each play's least
    /// iterations (-minplayiterations), whether it infers first (-sinfer),
    /// plays out the game (-sfinish), and when plays count as equal (-cutoff).
    pub sim_iterations: u64,
    pub sim_confidence: f64,
    pub sim_min_iterations: u32,
    /// Whether a sim's samples each play every rotation of a shuffled bag
    /// (-sbagcycle).
    pub sim_bag_cycle: bool,
    pub sim_infer: bool,
    /// Whether going to the Sim, PEG and Endgame tabs starts their analysis
    /// of the turn shown at once, when it has none.
    pub auto_sim: bool,
    pub auto_peg: bool,
    /// Whether the PEG tab's In progress table is open, or folded shut.
    pub peg_progress_open: bool,
    pub auto_endgame: bool,
    /// Whether going to the Infer tab infers at once, when it has nothing.
    pub auto_infer: bool,
    /// Whether a sim's time limit counts the inference before it
    /// (-tliminfer); off, the sim gets its whole limit after inferring.
    pub sim_time_includes_inference: bool,
    pub sim_finish: bool,
    pub sim_cutoff: f64,
    /// The blended utility a sim ranks its plays by and stops on: win %
    /// and the rollouts' spread (through a logistic curve of
    /// `utility_spread_scale` points) weighted together (-uwin, -uspread,
    /// -uspreadscale). A spread weight of 0 ranks by win % alone.
    pub utility_win_weight: f64,
    pub utility_spread_weight: f64,
    pub utility_spread_scale: f64,
    /// What the Sim tab orders its plays by at first.
    pub sim_sort: SimSort,
    /// Whether a sim keeps its plays' heat maps (-useheatmap), which cost
    /// it about 2% of its speed; and whether the board shows the selected
    /// play's (heat_map.rs).
    pub sim_heat_map: bool,
    pub show_heat_map: bool,
    /// The ply after the play the board's heat map is of: 1, the reply.
    pub heat_ply: u32,
    /// Whether the board's heat map counts only bingos.
    pub heat_bingos: bool,
    /// Whether each of its squares shows its share as a percentage.
    pub heat_percents: bool,
    /// The confidence of the margins of error a sim's win %, equity and
    /// plies show beside them, in percent; 0 shows none.
    pub margin_confidence: f64,
    /// Whether a sim's results show those margins at all.
    pub show_margins: bool,
    /// Whether an endgame's table has the Line column, each line's moves
    /// in columns; off, clicking a play shows its line under it.
    pub show_endgame_line: bool,
    /// How many of a sim's plies the plays' table shows, two columns each:
    /// the mean score and bingo chance of whoever moves then (0: none).
    /// Saved settings from when this was on or off read as 2 or 0.
    #[serde(deserialize_with = "plies_shown")]
    pub show_plies: u32,
    /// Whether a sim's plies show under the play shown, on clicking it,
    /// rather than in columns of their own.
    pub plies_on_click: bool,
    /// The iterations each play picked in a sim is simmed to (the bar
    /// above a sim's status).
    pub sim_to_iterations: u64,
    /// RLAMC (-rlamc): its plays in the sim's rollouts chosen by searches of
    /// their own, `rlamc_depth` levels deep (-rlamcdepth), each level with
    /// its own settings; the first level's reply by the pre-endgame rule
    /// (-rlamcpeg); and each play's least iterations with it on, RLAMC's
    /// own default (-minplayiterations).
    /// Whether this sim picks its plays by LAMC (-lamc) and uses RLAMC: not
    /// saved, but set for each sim (`use_method`) from `sim_method` and the
    /// bag (`for_sim`), or by Analyze game. Settings saved when each was a
    /// switch of its own read them, to bring them up to date.
    #[serde(skip_serializing)]
    pub sim_lamc: bool,
    #[serde(skip_serializing)]
    pub sim_rlamc: bool,
    /// The methods of the user's own sims: the default, and the one with
    /// `sim_rlamc_bag` tiles in the bag or fewer.
    #[serde(alias = "simRlamcWhen")]
    pub sim_method: SimPlan,
    pub sim_rlamc_bag: u32,
    /// The method picked under the Sim tab in their place, until they give
    /// another (`sim_method_at`).
    #[serde(skip)]
    pub sim_method_picked: Option<PickedMethod>,
    pub rlamc_depth: u32,
    pub rlamc_levels: [RlamcLevel; RLAMC_LEVELS],
    pub rlamc_peg: bool,
    pub rlamc_min_iterations: u32,
    /// Inference (-imargin, -icarry, -isteer, -isteerracks,
    /// -isteerrollouts, -isteerbag), for Infer and a sim's inference.
    pub infer_margin: f64,
    pub infer_carry: bool,
    pub infer_steer: bool,
    pub steer_racks: u32,
    pub steer_rollouts: u32,
    pub steer_bag: u32,
    /// Whether Infer and a sim's inference use Zeroberry's belief network
    /// (-ibelief) in place of MAGPIE's own inference, in a lexicon it has
    /// weights for (`crate::lexicons::has_belief_network`): on at first, as
    /// the engine's own "auto".
    pub infer_belief: bool,
    /// The endgame solver (-eplies, -etopk, -etlim; 0: no limit).
    pub endgame_plies: u32,
    /// From 1 to ENDGAME_MAX_LINES.
    pub endgame_lines: u32,
    pub endgame_seconds: u64,
    /// The pre-endgame solver: its endgame depth (-pegplies; 0: to the
    /// end), and its opponent model and lookahead (-pegpess, -pegnested).
    pub peg_plies: u32,
    pub peg_pessimistic: bool,
    pub peg_nested: bool,
    /// The share of memory the solvers' transposition table takes
    /// (-ttfraction).
    pub tt_fraction: f64,
}

/// Show plies as saved: a count, or on or off from before it was one.
fn plies_shown<'de, D: serde::Deserializer<'de>>(deserializer: D) -> Result<u32, D::Error> {
    Ok(match serde_json::Value::deserialize(deserializer)? {
        serde_json::Value::Bool(true) => 2,
        serde_json::Value::Number(count) => count.as_u64().map_or(2, |count| count.min(10) as u32),
        _ => 0,
    })
}

/// RLAMC's most levels of search (RLAMC_MAX_DEPTH).
pub const RLAMC_LEVELS: usize = 4;

/// One level of RLAMC's search (src/ent/rlamc_args.h): the last rollout ply
/// it searches (-rlamcplies; 0 is the reply), whether it caches its
/// decisions (-rlamccache), its rollouts per play a round (-rlamcsamples),
/// the static plies after its play (-rlamchorizon), whether its rollouts play
/// the game out (-rlamcfinish), its LAMC search's plays and rounds
/// (-rlamcpool, -rlamcrounds), or a top-k search instead (-rlamcsearch topk)
/// of the best `k` plays within `margin` points (-rlamck, -rlamcmargin).
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct RlamcLevel {
    pub plies: u32,
    pub cache: bool,
    pub samples: u32,
    pub horizon: u32,
    pub finish: bool,
    pub pool: u32,
    pub rounds: u32,
    pub top_k: bool,
    pub k: u32,
    pub margin: u32,
}

impl Default for RlamcLevel {
    fn default() -> Self {
        RlamcLevel {
            plies: 1,
            cache: true,
            samples: 4,
            horizon: 5,
            finish: true,
            pool: 8,
            rounds: 3,
            top_k: false,
            k: 6,
            margin: 30,
        }
    }
}

/// How a turn is searched, by Analyze game or by MAGPIE for its move: a
/// sim's method (`method`, whose late game has `rlamc_bag` tiles in the bag
/// at most) and time, RLAMC's its own and longer; up to how many tiles in the
/// bag the pre-endgame is solved rather than simulated, and the
/// pre-endgame's and the endgame's time (0: no limit).
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct TurnSearch {
    pub sim_seconds: u64,
    #[serde(alias = "rlamc")]
    pub method: SimPlan,
    pub rlamc_bag: u32,
    pub rlamc_seconds: u64,
    pub peg_max_bag: u32,
    pub peg_seconds: u64,
    pub endgame_seconds: u64,
}

impl Default for TurnSearch {
    /// MAGPIE's own settings at first: quick moves, as it played before
    /// it took Analyze game's.
    fn default() -> Self {
        TurnSearch {
            sim_seconds: 10,
            method: SimPlan::MC,
            rlamc_bag: 11,
            rlamc_seconds: 60,
            peg_max_bag: 2,
            peg_seconds: 30,
            endgame_seconds: 30,
        }
    }
}

impl TurnSearch {
    /// Whether a turn with `bag` tiles in the bag is an endgame, a
    /// pre-endgame solved, or a sim.
    pub fn kind(&self, bag: u32) -> AnalysisKind {
        match bag {
            0 => AnalysisKind::Endgame,
            bag if bag <= self.peg_max_bag.min(crate::game_analysis::PEG_MAX_BAG) => {
                AnalysisKind::Peg
            }
            _ => AnalysisKind::Sim,
        }
    }

    /// Has MAGPIE's late sims take longer, or not: all its search takes
    /// from the method, as it chooses between MC and LAMC itself.
    pub fn set_late(&mut self, late: bool) {
        self.method = if late {
            SimPlan::MC_THEN_RLAMC
        } else {
            SimPlan::MC
        };
    }

    /// The method of a sim with `bag` tiles in the bag.
    pub fn method_at(&self, bag: u32) -> SimMethod {
        self.method.at(bag, self.rlamc_bag)
    }

    /// The time limit of a search of `kind` with `bag` tiles in the bag, in
    /// seconds; 0 for none (an endgame's can be).
    pub fn seconds(&self, kind: AnalysisKind, bag: u32) -> u64 {
        match kind {
            AnalysisKind::Endgame => self.endgame_seconds,
            AnalysisKind::Peg => self.peg_seconds.max(1),
            _ if self.method_at(bag) == SimMethod::Rlamc => self.rlamc_seconds.max(1),
            _ => self.sim_seconds.max(1),
        }
    }
}

/// A choice that is MAGPIE's own unless it is set on or off.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum AutoSwitch {
    #[default]
    Auto,
    On,
    Off,
}

impl AutoSwitch {
    pub const ALL: [AutoSwitch; 3] = [AutoSwitch::Auto, AutoSwitch::On, AutoSwitch::Off];

    /// Its name in Settings, in the app's language.
    pub fn name(self) -> &'static str {
        match self {
            AutoSwitch::Auto => trc!("setting", "Automatic"),
            AutoSwitch::On => trc!("setting", "On"),
            AutoSwitch::Off => trc!("setting", "Off"),
        }
    }

    /// The engine's value of it.
    pub fn option(self) -> &'static str {
        match self {
            AutoSwitch::Auto => "auto",
            AutoSwitch::On => "true",
            AutoSwitch::Off => "false",
        }
    }
}

/// The settings' version now (Settings::upgraded).
pub const SETTINGS_VERSION: u32 = 28;

/// The unseen tiles' least and most letter size, in pixels, by default, and
/// the range Settings ▸ Appearance offers for either.
pub const DEFAULT_UNSEEN_MIN_PX: u32 = 12;
pub const DEFAULT_UNSEEN_MAX_PX: u32 = 28;
pub const UNSEEN_PX_RANGE: (u32, u32) = (8, 64);

impl Settings {
    /// The confidence of the margins a sim's results show, when they show
    /// any: none with Show the ± margins off, or a confidence of 0.
    pub fn shown_margin_confidence(&self) -> f64 {
        if self.show_margins {
            self.margin_confidence
        } else {
            0.0
        }
    }

    /// Settings saved by an older version, brought up to date: version 1
    /// sims 300 plays, as MAGPIE does, where the old default was 15;
    /// version 2 gives the pre-endgame solver no time limit, where the old
    /// default was 60 seconds; version 3 solves endgames 8 moves deep,
    /// where the old default was 25, and drops the score box's own color,
    /// now its player's; version 4 draws tiles flat, where the old default
    /// was raised.
    pub fn upgraded(mut self) -> Settings {
        if self.version < 1 && self.num_plays == 15 {
            self.num_plays = 300;
        }
        if self.version < 2 && self.peg_seconds == 60 {
            self.peg_seconds = 0;
        }
        if self.version < 3 {
            if self.endgame_plies == 25 {
                self.endgame_plies = 8;
            }
            self.colors.remove("scoreOutline");
        }
        if self.version < 4 && self.tile_style == crate::appearance::TileStyle::Raised {
            self.tile_style = crate::appearance::TileStyle::Flat;
        }
        // Blanks' default mark went from color only to a thin circle.
        if self.version < 6 && self.blank_mark == crate::appearance::BlankMark::ColorOnly {
            self.blank_mark = crate::appearance::BlankMark::ThinCircle;
        }
        // Column spacing's default went from 12 px to 8.
        if self.version < 5 && self.column_spacing == 12 {
            self.column_spacing = DEFAULT_COLUMN_SPACING;
        }
        // Analyze game's pre-endgame and endgame times went from 60 and 30
        // seconds to 10 and 5 minutes.
        if self.version < 7 {
            if self.analysis_peg_seconds == 60 {
                self.analysis_peg_seconds = 600;
            }
            if self.analysis_endgame_seconds == 30 {
                self.analysis_endgame_seconds = 300;
            }
        }
        // Analyze game solves pre-endgames with 2 tiles in the bag, where it
        // simmed them.
        if self.version < 8 && self.analysis_peg_max_bag == 1 {
            self.analysis_peg_max_bag = 2;
        }
        // Analyze game's RLAMC sims went from 5 minutes to 2.
        if self.version < 9 && self.analysis_rlamc_seconds == 300 {
            self.analysis_rlamc_seconds = 120;
        }
        // A sim uses the lexicon's opening book whenever one is downloaded.
        if self.version < 9 {
            self.opening_book = true;
        }
        // Plays went by the bag's stage: a count of one's own stays, for
        // every stage.
        if self.version < 9 && self.num_plays != 300 {
            self.play_stages = vec![PlayStage {
                bag: 0,
                plays: self.num_plays,
            }];
        }
        // Blanks' default mark went from a thin circle to an inset square.
        if self.version < 10 && self.blank_mark == crate::appearance::BlankMark::ThinCircle {
            self.blank_mark = crate::appearance::BlankMark::InsetSquare;
        }
        // The play stages went from 300 plays over 100 to 100 over 300, and
        // Sim to's step from 1000 iterations to 10,000.
        if self.version < 11 {
            if self.play_stages == old_play_stages() {
                self.play_stages = default_play_stages();
            }
            if self.sim_to_iterations == 1000 {
                self.sim_to_iterations = DEFAULT_SIM_TO;
            }
        }
        // Stages left the wrong way round (300 plays from 50 tiles, then
        // 100), or half put right (100 at both), take the default.
        if self.version < 12 && backwards_play_stages().contains(&self.play_stages) {
            self.play_stages = default_play_stages();
        }
        // Analyze game's RLAMC sims went from 2 minutes to 3.
        if self.version < 13 && self.analysis_rlamc_seconds == 120 {
            self.analysis_rlamc_seconds = 180;
        }
        // The unseen tiles and the note under them split their column
        // halfway down the window: a size dragged before, when the tiles'
        // box followed their count, goes.
        if self.version < 14 {
            self.layout.reset_unseen_split();
        }
        // Sims went from 2 plies to 5, as the engine's own default; a
        // sim's plies show under the play clicked rather than in columns;
        // the unseen tiles are lettered as the tiles are; and annotation
        // publishes the game as saved, not each move committed.
        if self.version < 15 {
            if self.plies == 2 {
                self.plies = 5;
            }
            self.plies_on_click = true;
            if self.unseen_font == crate::appearance::UnseenFont::Mono {
                self.unseen_font = crate::appearance::UnseenFont::Tile;
            }
            if self.annotation.publish == Publish::Commit {
                self.annotation.publish = Publish::Save;
            }
            // RLAMC on for sims was a switch: on, it is on always.
            if self.sim_rlamc {
                self.sim_method = SimPlan::RLAMC;
            }
        }
        // The heat map shows by default, Analyze game's sims' too, and
        // keeps its heat maps.
        if self.version < 16 {
            self.show_heat_map = true;
            self.sim_heat_map = true;
        }
        // The history shows each play's score and the running totals by
        // default.
        if self.version < 17 {
            self.history_scores = true;
        }
        // Analyze game grades endgames on spread lost by default.
        if self.version < 18 {
            self.analysis_endgame_spread = true;
        }
        // Annotation publishes on any of commit, save and setting a rack,
        // each a switch, where Publish on chose commit or save; Analyze
        // game's sims take 15 seconds, and RLAMC with 11 tiles or fewer in
        // the bag.
        if self.version < 19 {
            self.annotation.publish_commit = self.annotation.publish == Publish::Commit;
            self.annotation.publish_save = self.annotation.publish == Publish::Save;
            if self.review_seconds == 10 {
                self.review_seconds = 15;
            }
            if self.analysis_rlamc_bag == 14 {
                self.analysis_method = SimPlan::MC_THEN_RLAMC;
                self.analysis_rlamc_bag = 11;
            }
        }
        // The browser uses word maps by default but on a phone or tablet,
        // where they were off by default.
        if self.version < 20 {
            self.web_wordmaps = crate::platform::WEB && !crate::platform::mobile_device();
        }
        // The History and Engine tabs share a box by default, where the
        // window's size picked where each went.
        if self.version < 21 {
            self.layout.replace_old_default();
            // A sim's plays went from at least 500 iterations each to 1, and
            // with RLAMC from 50, as the engine's own defaults did; and the
            // belief network infers where the lexicon has one.
            if self.sim_min_iterations == 500 {
                self.sim_min_iterations = 1;
            }
            if self.rlamc_min_iterations == 50 {
                self.rlamc_min_iterations = 1;
            }
            self.infer_belief = true;
        }
        // A sim's method is one choice, where LAMC was a switch of every
        // sim's beside when each used RLAMC.
        if self.version < 22 {
            if self.sim_lamc {
                self.sim_method = self.sim_method.with_lamc();
                self.analysis_method = self.analysis_method.with_lamc();
                self.magpie_search.method = self.magpie_search.method.with_lamc();
            }
            self.use_method(SimMethod::Mc);
        }
        // MAGPIE's own search lost its choice of a sim method: RLAMC in
        // every sim is a switch now.
        if self.version < 23 && self.magpie_search.method == SimPlan::RLAMC {
            self.magpie_search.set_late(true);
            if self.magpie_own_search {
                self.magpie_rlamc = AutoSwitch::On;
            }
        }
        // The Moves and Sim lists shared their columns: each has its own
        // now, the Moves list's with Raw, which was hidden at first, and the
        // Sim list's without Val, PAT and Raw. A sim's plies show in columns,
        // and its margins of error don't show.
        if self.version < 24 {
            let shared = self.play_columns.take().unwrap_or_default();
            let shared = PlayColumns {
                raw_equity: true,
                utility: self.show_utility.take().unwrap_or(shared.utility),
                iterations: self.show_iterations.take().unwrap_or(shared.iterations),
                ..shared
            };
            self.raw_equity_column = None;
            self.moves_columns = shared;
            self.sim_columns = shared.without_parts();
            self.plies_on_click = false;
            self.show_margins = false;
        }
        // The unseen tiles are in sans serif by default, where they were
        // lettered as the tiles are.
        if self.version < 25 && self.unseen_font == crate::appearance::UnseenFont::Tile {
            self.unseen_font = crate::appearance::UnseenFont::Sans;
        }
        // The method for few tiles in the bag, and MAGPIE's longer sims,
        // begin at 11 tiles in the bag by default, as Analyze game's do,
        // where they began at 14.
        if self.version < 26 {
            for bag in [&mut self.sim_rlamc_bag, &mut self.magpie_search.rlamc_bag] {
                if *bag == 14 {
                    *bag = 11;
                }
            }
        }
        // The blank letters' color was the mark's too, until the mark had
        // one of its own, and the letters didn't take it with an inset
        // square or a tinted tile: blanks look as they did.
        if self.version < 27 {
            let mark = self.blank_mark;
            crate::appearance::split_blank_colors(&mut self.colors, mark);
            let look = &mut self.annotation.image_look;
            crate::appearance::split_blank_colors(&mut look.colors, look.blank_mark);
        }
        // Eq was the sim's equity in the Sim list, which has its own column
        // now, SEq; and Raw is hidden in the Moves list at first, as it is
        // where the columns were never changed.
        if self.version < 28 {
            self.sim_columns.sim_equity = self.sim_columns.equity;
            self.sim_columns.equity = false;
            let shown_at_first = PlayColumns {
                raw_equity: true,
                ..PlayColumns::default()
            };
            if self.moves_columns == shown_at_first {
                self.moves_columns.raw_equity = false;
            }
        }
        self.version = SETTINGS_VERSION;
        self
    }
}

/// Which game annotation mode writes.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum Publish {
    /// The game in the app, each time a move is committed.
    Commit,
    /// The game as last saved to its file.
    #[default]
    Save,
}

/// How much of a sim's plies the results image shows under each play.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum PlyInfo {
    #[default]
    None,
    /// Each ply's mean score.
    Scores,
    /// Each ply's mean score and bingo chance.
    ScoresAndBingos,
}

impl PlyInfo {
    pub const ALL: [PlyInfo; 3] = [PlyInfo::None, PlyInfo::Scores, PlyInfo::ScoresAndBingos];

    pub fn key(self) -> &'static str {
        match self {
            PlyInfo::None => "none",
            PlyInfo::Scores => "scores",
            PlyInfo::ScoresAndBingos => "bingos",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            // i18n: What a sim's results show of each ply after a play.
            PlyInfo::None => trc!("ply info", "None"),
            PlyInfo::Scores => tr!("Mean scores"),
            PlyInfo::ScoresAndBingos => tr!("Mean scores and bingo %"),
        }
    }
}

/// Annotation mode (desktop): the files it writes each time the game
/// changes, as WatchGCG writes them, the engine's analysis, and a picture
/// of the board. An output's path is in `folder` unless it is absolute; an
/// empty path writes nothing.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct AnnotationSettings {
    /// Whether annotation mode is on: it writes the game open in the app
    /// each time it changes.
    pub on: bool,
    /// Where the outputs go. Annotation mode turns on only with one
    /// named.
    pub folder: String,
    /// Two score files, each player's score in a file of its own, as
    /// WatchGCG's Australian layout writes them; one file when false.
    pub australian: bool,
    pub score: String,
    /// The Australian layout's files: `p1_` and `p2_` before the score's
    /// name when empty.
    pub p1_score: String,
    pub p2_score: String,
    pub unseen: String,
    pub count: String,
    pub last_play: String,
    pub blank1: String,
    pub blank2: String,
    pub stats1: String,
    pub stats2: String,
    /// What the engine is working on in the app, its sim, pre-endgame or
    /// endgame, written every `analysis_seconds`.
    pub analysis: String,
    pub analysis_seconds: u64,
    /// What Publish on was before its choices became switches (settings
    /// version 19): read only to bring older settings up to date.
    #[serde(skip_serializing)]
    pub publish: Publish,
    /// Publish when a move is committed: the game in the app.
    pub publish_commit: bool,
    /// Publish when the game is saved: the game as saved.
    pub publish_save: bool,
    /// Publish when the rack of the turn to play is set (once the rack's
    /// box is left): the game in the app with the rack after it as a
    /// `#rack` line, so the unseen tiles leave it out. The outputs show the
    /// game as of the last of the three.
    pub publish_rack: bool,
    /// The board image's file, a PNG or (named `.jpg`) a JPEG; none when
    /// empty. Its width in pixels.
    pub image: String,
    pub image_size: u32,
    /// Whether the image has a look of its own (`image_look`), or the
    /// board's in the app.
    pub image_own_look: bool,
    pub image_look: crate::appearance::BoardLook,
    /// The results image's file, a PNG or (named `.jpg`) a JPEG, of the
    /// Engine tab shown: Moves, Sim or Solve; none when empty. Its width in
    /// pixels, how many plays it lists, how much of a sim's plies it
    /// shows, and whether it has the endgame's lines or the pre-endgame's
    /// draws (platform/results_image.rs).
    pub results_image: String,
    pub results_width: u32,
    pub results_plays: u32,
    pub results_plies: PlyInfo,
    pub results_lines: bool,
    /// The format each file is written in, by `OutputFile::key`, where it
    /// isn't the default (output_format.rs).
    pub formats: std::collections::BTreeMap<String, String>,
    /// The analysis file's heading and columns for each kind of analysis,
    /// by `sim.rank` and so on, where they aren't the default; empty leaves
    /// one out (output_format.rs's AnalysisOutput).
    pub analysis_columns: std::collections::BTreeMap<String, String>,
}

impl Default for AnnotationSettings {
    fn default() -> Self {
        AnnotationSettings {
            on: false,
            folder: String::new(),
            australian: false,
            score: "score.txt".into(),
            p1_score: String::new(),
            p2_score: String::new(),
            unseen: "unseentiles.txt".into(),
            count: "unseencount.txt".into(),
            last_play: "lastplay.txt".into(),
            blank1: "blank1.txt".into(),
            blank2: "blank2.txt".into(),
            stats1: "stats1.txt".into(),
            stats2: "stats2.txt".into(),
            analysis: "analysis.txt".into(),
            analysis_seconds: 2,
            publish: Publish::Save,
            publish_commit: false,
            publish_save: true,
            publish_rack: false,
            image: "board.png".into(),
            image_size: 1000,
            image_own_look: false,
            image_look: crate::appearance::BoardLook::default(),
            results_image: "results.png".into(),
            results_width: 1000,
            results_plays: 5,
            results_plies: PlyInfo::None,
            results_lines: true,
            formats: std::collections::BTreeMap::new(),
            analysis_columns: std::collections::BTreeMap::new(),
        }
    }
}

impl Default for Settings {
    fn default() -> Self {
        Settings {
            version: SETTINGS_VERSION,
            theme: Theme::Dark,
            language: None,
            lexicon: "CSW24".into(),
            board_layout: String::new(),
            plies: 5,
            num_plays: 300,
            play_stages: default_play_stages(),
            threat_count: 30,
            sim_seconds: 0,
            peg_seconds: 0,
            peg_ignore_spread: true,
            pause_when_hidden: None,
            against_magpie: false,
            magpie_hidden_phonies: true,
            magpie_clock: false,
            magpie_clock_minutes: 25.0,
            magpie_clock_differs: false,
            magpie_own_clock_minutes: None,
            magpie_increment: 0,
            magpie_overtime_penalty: 10,
            magpie_penalty_per_second: false,
            magpie_max_overtime: 10,
            magpie_hide_scores: false,
            seat: crate::play::Seat::First,
            challenge_rule: ChallengeRule::Single,
            challenge_rule_chosen: false,
            magpie_own_search: false,
            magpie_search: TurnSearch::default(),
            magpie_rlamc: AutoSwitch::Auto,
            magpie_infer: AutoSwitch::Auto,
            magpie_belief: AutoSwitch::Auto,
            magpie_book: AutoSwitch::Auto,
            hide_spoilers: false,
            note_play_scores: false,
            auto_analyze: crate::review::AutoAnalyze::Off,
            review_seconds: 15,
            analysis_player: None,
            analysis_rlamc_seconds: 180,
            analysis_peg_seconds: 600,
            analysis_endgame_seconds: 300,
            analysis_peg_max_bag: 2,
            analysis_endgame_spread: true,
            analysis_method: SimPlan::MC_THEN_RLAMC,
            analysis_rlamc_bag: 11,
            analysis_sized: true,
            analysis_reuse_sim: true,
            analysis_reuse_peg: true,
            analysis_reuse_endgame: true,
            summary_history: true,
            always_advanced: false,
            win_graph_history: true,
            win_graph_report: true,
            analysis_follow: true,
            tabs_in_memory: 3,
            players: ["Player 1".into(), "Player 2".into()],
            premium_labels: true,
            premium_style: crate::appearance::PremiumStyle::default(),
            letter_rows: false,
            coordinates: crate::notation::CoordinateStyle::Automatic,
            score_badges: true,
            tile_values: true,
            hide_unseen: false,
            zen: false,
            zen_scores: true,
            zen_clocks: true,
            zen_bag: true,
            zen_last_move: true,
            zen_coordinates: false,
            zen_unseen: false,
            zen_against_magpie: false,
            follow_top_woogles: false,
            follow_top_lexicon: String::new(),
            contribute_turn_seconds: 1.0,
            contribute_threads: 0,
            tile_owner: TileOwner::None,
            opening_book: true,
            pool_shift: magpie_client::types::PoolShift::Exact,
            wordmaps: true,
            web_wordmaps: crate::platform::WEB && !crate::platform::mobile_device(),
            build_wordmaps: !crate::platform::mobile_device(),
            check_updates: true,
            threads: 0,
            analysis_redraw_ms: DEFAULT_ANALYSIS_REDRAW_MS,
            compatible_graphics: false,
            layout: crate::layout::Layout::default(),
            column_spacing: DEFAULT_COLUMN_SPACING,
            report_width: DEFAULT_REPORT_WIDTH,
            moves_columns: PlayColumns::default(),
            sim_columns: PlayColumns::sim_default(),
            play_columns: None,
            raw_equity_column: None,
            show_utility: None,
            show_iterations: None,
            play_column_order: crate::play_columns::PlayColumn::ALL.to_vec(),
            history_racks: false,
            magpie_racks: false,
            history_scores: true,
            grade_marks: HistoryGrades::Analyzed,
            history_text_size: 100,
            engine_text_size: 100,
            unseen_text_size: 100,
            notes_text_size: 100,
            scores_text_size: 100,
            anagram_text_size: 100,
            annotation: AnnotationSettings::default(),
            colors: std::collections::BTreeMap::new(),
            tile_style: crate::appearance::TileStyle::default(),
            tile_font: crate::appearance::TileFont::default(),
            shortcuts: std::collections::BTreeMap::new(),
            tile_text_size: 100,
            rack_size: 100,
            rack_sort: RackSort::default(),
            rack_blanks_first: false,
            blank_lowercase: true,
            blank_mark: crate::appearance::BlankMark::default(),
            blank_mark_width: 100,
            unseen_font: crate::appearance::UnseenFont::default(),
            unseen_bold: false,
            unseen_view: crate::appearance::UnseenView::default(),
            unseen_blanks_first: false,
            unseen_min_px: DEFAULT_UNSEEN_MIN_PX,
            unseen_max_px: DEFAULT_UNSEEN_MAX_PX,
            challenge_bonus: 5,
            random_rack_after_commit: false,
            show_definitions: crate::definitions::ShowDefinitions::GameOver,
            definitions_fetched: Vec::new(),
            sim_iterations: 0,
            sim_confidence: 99.0,
            sim_min_iterations: 1,
            sim_bag_cycle: true,
            sim_infer: true,
            peg_progress_open: true,
            auto_sim: true,
            auto_peg: true,
            auto_endgame: true,
            auto_infer: true,
            sim_time_includes_inference: false,
            sim_heat_map: true,
            show_heat_map: true,
            heat_ply: 1,
            heat_bingos: false,
            heat_percents: false,
            sim_finish: true,
            sim_lamc: false,
            sim_cutoff: 0.005,
            utility_win_weight: 1.0,
            utility_spread_weight: 0.5,
            utility_spread_scale: 100.0,
            sim_sort: SimSort::Utility,
            margin_confidence: 95.0,
            show_margins: false,
            show_endgame_line: false,
            show_plies: 2,
            plies_on_click: false,
            sim_to_iterations: DEFAULT_SIM_TO,
            sim_rlamc: false,
            sim_method: SimPlan::MC,
            sim_rlamc_bag: 11,
            sim_method_picked: None,
            rlamc_depth: 1,
            rlamc_levels: [RlamcLevel::default(); RLAMC_LEVELS],
            rlamc_peg: true,
            rlamc_min_iterations: 1,
            infer_margin: 5.0,
            infer_carry: true,
            infer_steer: true,
            steer_racks: 500,
            steer_rollouts: 60,
            steer_bag: 20,
            infer_belief: true,
            endgame_plies: 8,
            endgame_lines: 5,
            endgame_seconds: 0,
            peg_plies: 3,
            peg_pessimistic: true,
            peg_nested: true,
            tt_fraction: if crate::platform::WEB { 0.125 } else { 0.25 },
        }
    }
}

/// The choices an analysis's snapshot ranks: a sim's plays, a pre-endgame
/// solve's, or an endgame's lines (with the played move's below them when
/// it isn't one).
pub fn snapshot_choices(snapshot: &AnalysisSnapshot) -> Vec<Choice> {
    let mut choices: Vec<Choice> = snapshot
        .plays
        .iter()
        .enumerate()
        .map(|(index, play)| Choice {
            mv: play.mv.clone(),
            rank: Some(index + 1),
            win_pct: Some(play.win_pct),
            sim_equity: Some(play.sim_equity),
            win_error: Some(play.win_pct_error),
            equity_error: Some(play.sim_equity_error),
            utility: play.utility,
            utility_error: play.utility_error,
            rollouts: play.rollouts,
            dominated_by: play.dominated_by.clone(),
            plain_gap: play.plain_static_gap,
            plies: play.plies.clone(),
            endgame: None,
            peg: None,
        })
        .collect();
    if let Some(peg) = &snapshot.peg {
        choices.extend(peg.plays.iter().enumerate().map(|(index, play)| Choice {
            mv: play.mv.clone(),
            rank: Some(index + 1),
            win_pct: play.win_pct,
            sim_equity: None,
            win_error: None,
            utility: None,
            utility_error: None,
            equity_error: None,
            rollouts: 0,
            dominated_by: None,
            plain_gap: play.plain_static_gap,
            plies: Vec::new(),
            endgame: None,
            peg: Some(PegChoice {
                spread: play.spread,
                record: match (play.wins, play.ties, play.losses) {
                    (Some(wins), Some(ties), Some(losses)) => {
                        format!("{wins}–{ties}–{losses}")
                    }
                    _ => String::new(),
                },
                depth: play.depth,
                cut: play.cut,
                outcomes: match (play.wins, play.ties, play.losses) {
                    (Some(wins), Some(ties), Some(losses)) => Some((wins, ties, losses)),
                    _ => None,
                },
            }),
        }));
    }
    if let Some(endgame) = &snapshot.endgame {
        choices.extend(
            endgame
                .lines
                .iter()
                .enumerate()
                .filter_map(|(index, line)| {
                    Some(Choice {
                        mv: line.moves.first()?.mv.clone(),
                        rank: Some(index + 1),
                        win_pct: None,
                        sim_equity: None,
                        win_error: None,
                        utility: None,
                        utility_error: None,
                        equity_error: None,
                        rollouts: 0,
                        dominated_by: None,
                        plain_gap: line.plain_static_gap,
                        plies: Vec::new(),
                        endgame: Some(EndgameChoice::from_line(line)),
                        peg: None,
                    })
                }),
        );
        // The played move, below the best lines when it isn't one.
        if let Some(line) = &endgame.played {
            if let Some(first) = line.moves.first() {
                let key = first.mv.key();
                if !choices.iter().any(|choice| choice.mv.key() == key) {
                    choices.push(Choice {
                        mv: first.mv.clone(),
                        rank: None,
                        win_pct: None,
                        sim_equity: None,
                        win_error: None,
                        utility: None,
                        utility_error: None,
                        equity_error: None,
                        rollouts: 0,
                        dominated_by: None,
                        plain_gap: line.plain_static_gap,
                        plies: Vec::new(),
                        endgame: Some(EndgameChoice::from_line(line)),
                        peg: None,
                    });
                }
            }
        }
    }
    choices
}

/// How many tiles a play written as the engine reads it (`8D RE.AINS`,
/// `8D RE(T)AINS`) puts down: `None` for an exchange or a pass.
fn placed_tile_count(text: &str) -> Option<u32> {
    let mut words = text.split_whitespace();
    let position = words.next()?;
    let word = words.next()?;
    if !position.chars().any(|c| c.is_ascii_digit()) {
        return None;
    }
    let mut through = false;
    let mut count = 0;
    for tile in word.chars() {
        match tile {
            '(' => through = true,
            ')' => through = false,
            '.' => {}
            _ if !through => count += 1,
            _ => {}
        }
    }
    Some(count)
}

/// "game.gcg - Ann vs. Bo", with `*` after while unsaved; just the players
/// for a game with no file.
pub fn window_title(file: Option<&str>, players: &[String; 2], unsaved: bool) -> String {
    let mark = if unsaved { "*" } else { "" };
    // i18n: The window's title: the two players' names.
    let players = tr!(
        "{player} vs. {opponent}",
        player = players[0],
        opponent = players[1]
    );
    match file {
        Some(file) if !file.is_empty() => format!("{file} - {players}{mark}"),
        _ => format!("{players}{mark}"),
    }
}

/// How many plays Moves lists and a sim simulates while the bag holds at
/// least `bag` tiles (Settings::play_stages).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PlayStage {
    pub bag: u32,
    pub plays: u32,
}

/// The tiles in the bag from which a stage starts by default.
pub const LATE_BAG: u32 = 50;

/// 100 plays while the bag holds 50 tiles or more, then 300.
pub fn default_play_stages() -> Vec<PlayStage> {
    vec![
        PlayStage {
            bag: LATE_BAG,
            plays: 100,
        },
        PlayStage { bag: 0, plays: 300 },
    ]
}

/// The stages before version 11: 300 plays from 43 tiles, then 100.
fn old_play_stages() -> Vec<PlayStage> {
    vec![
        PlayStage {
            bag: 43,
            plays: 300,
        },
        PlayStage { bag: 0, plays: 100 },
    ]
}

/// Stages saved the wrong way round from 50 tiles, which version 12 puts
/// right.
fn backwards_play_stages() -> [Vec<PlayStage>; 2] {
    let stages = |early, late| {
        vec![
            PlayStage {
                bag: LATE_BAG,
                plays: early,
            },
            PlayStage {
                bag: 0,
                plays: late,
            },
        ]
    };
    [stages(300, 100), stages(100, 100)]
}

/// Sim to's step at first: the iterations a play Sim to sims selected
/// plays to.
pub const DEFAULT_SIM_TO: u64 = 10_000;

/// The room between the analysis tables' columns at first, and the choices
/// of it, in pixels.
pub const DEFAULT_COLUMN_SPACING: u32 = 8;
pub const COLUMN_SPACINGS: [u32; 7] = [4, 8, 12, 16, 24, 32, 48];
/// A report's widths (Settings ▸ Appearance ▸ Report width), in pixels.
pub const DEFAULT_REPORT_WIDTH: u32 = 960;
pub const REPORT_WIDTHS: [u32; 7] = [720, 840, 960, 1080, 1200, 1440, 1680];

/// The least and most text sizes of the History, Engine and Analysis tabs,
/// in percent.
pub const PANEL_TEXT_SIZES: (u32, u32) = (70, 250);

/// The sizes the unseen tiles' head can take, in percent (the tiles fit
/// their panel).
pub const UNSEEN_TEXT_SIZES: [u32; 12] = [70, 80, 90, 100, 120, 140, 160, 180, 200, 240, 280, 320];
/// The thicknesses a blank's inset square or circle can have, in percent.
pub const BLANK_MARK_WIDTHS: [u32; 7] = [25, 50, 75, 100, 125, 150, 200];
/// The sizes the tiles' letters can be, in percent.
pub const TILE_TEXT_SIZES: [u32; 13] =
    [70, 80, 90, 100, 110, 120, 130, 140, 150, 160, 170, 180, 200];
/// The sizes the rack can be, in percent.
pub const RACK_SIZES: [u32; 10] = [50, 60, 70, 80, 90, 100, 120, 140, 170, 200];

impl Settings {
    /// Which of a play's heat maps the board shows.
    pub fn heat_view(&self) -> crate::heat_map::HeatView {
        crate::heat_map::HeatView {
            ply: self.heat_ply.saturating_sub(1) as usize,
            bingo: self.heat_bingos,
        }
    }

    /// Sets the text size of the History, Engine, Notes or Scores panel,
    /// kept within `PANEL_TEXT_SIZES`; the others have settings of their
    /// own.
    pub fn set_panel_text_size(&mut self, panel: crate::layout::PanelId, size: u32) {
        use crate::layout::PanelId;
        let (least, most) = PANEL_TEXT_SIZES;
        let size = size.clamp(least, most);
        match panel {
            PanelId::History => self.history_text_size = size,
            PanelId::Engine => self.engine_text_size = size,
            PanelId::Notes => self.notes_text_size = size,
            PanelId::Scores => self.scores_text_size = size,
            PanelId::Unseen | PanelId::Board | PanelId::Rack => {}
        }
    }

    /// The play stages, fullest bag first, each bag once, the last from an
    /// empty bag.
    pub fn play_stages(&self) -> Vec<PlayStage> {
        let mut stages = self.play_stages.clone();
        stages.sort_by_key(|stage| std::cmp::Reverse(stage.bag));
        stages.dedup_by_key(|stage| stage.bag);
        match stages.last_mut() {
            Some(last) => last.bag = 0,
            None => stages = default_play_stages(),
        }
        stages
    }

    /// The stage, of `play_stages`, for a bag of `bag` tiles; the fullest
    /// stage when the bag isn't known.
    pub fn play_stage_index(&self, bag: Option<u32>) -> usize {
        let stages = self.play_stages();
        let bag = bag.unwrap_or(u32::MAX);
        stages
            .iter()
            .position(|stage| bag >= stage.bag)
            .unwrap_or(stages.len() - 1)
    }

    /// How many plays Moves lists and a sim simulates with `bag` tiles in
    /// the bag.
    pub fn plays_for(&self, bag: Option<u32>) -> u32 {
        self.play_stages()[self.play_stage_index(bag)]
            .plays
            .clamp(1, 1000)
    }

    /// The text size of `panel`, in percent: the board's and the rack's
    /// are the tiles' letters'.
    pub fn panel_text_size(&self, panel: crate::layout::PanelId) -> u32 {
        use crate::layout::PanelId;
        match panel {
            PanelId::History => self.history_text_size,
            PanelId::Engine => self.engine_text_size,
            PanelId::Notes => self.notes_text_size,
            PanelId::Scores => self.scores_text_size,
            PanelId::Unseen => self.unseen_text_size,
            PanelId::Board => self.tile_text_size,
            PanelId::Rack => self.rack_size,
        }
    }

    /// The text of `panel` a step larger or smaller (10%, or to the next
    /// size its setting offers), or back to 100% with a step of 0.
    pub fn step_panel_text(&mut self, panel: crate::layout::PanelId, step: i32) {
        use crate::layout::PanelId;
        let now = self.panel_text_size(panel);
        let stepped = |sizes: &[u32]| -> u32 {
            match step.signum() {
                0 => Some(100),
                1 => sizes.iter().copied().find(|&size| size > now),
                _ => sizes.iter().rev().copied().find(|&size| size < now),
            }
            .unwrap_or(now)
        };
        let even = if step == 0 {
            100
        } else {
            (now as i32 + step.signum() * 10).max(0) as u32
        };
        match panel {
            PanelId::History | PanelId::Engine | PanelId::Notes | PanelId::Scores => {
                self.set_panel_text_size(panel, even)
            }
            PanelId::Unseen => self.unseen_text_size = stepped(&UNSEEN_TEXT_SIZES),
            PanelId::Board => self.tile_text_size = stepped(&TILE_TEXT_SIZES),
            // The rack, its field and its buttons together.
            PanelId::Rack => self.rack_size = stepped(&RACK_SIZES),
        }
    }
}

/// The challenge rule a lexicon's games are played under when none was
/// picked: double challenge for North American lists (NWL, TWL), single
/// with a bonus for the rest.
pub fn default_challenge_rule(lexicon: &str) -> ChallengeRule {
    let upper = lexicon.to_ascii_uppercase();
    if upper.starts_with("NWL") || upper.starts_with("TWL") {
        ChallengeRule::Double
    } else {
        ChallengeRule::Single
    }
}

impl Settings {
    /// The challenge rule for games in `lexicon`: the one picked, else the
    /// lexicon's own. A rule no longer offered (an earlier version's points
    /// per play or word) counts as none picked.
    pub fn rule_for(&self, lexicon: &str) -> ChallengeRule {
        let offered = matches!(
            self.challenge_rule,
            ChallengeRule::Void | ChallengeRule::Single | ChallengeRule::Double
        );
        if self.challenge_rule_chosen && offered {
            self.challenge_rule
        } else {
            default_challenge_rule(lexicon)
        }
    }

    /// The inference settings, which a sim's inference uses too.
    fn infer_options(&self) -> EngineOptions {
        EngineOptions::from([
            ("imargin".into(), number(self.infer_margin)),
            ("icarry".into(), self.infer_carry.to_string()),
            ("isteer".into(), self.infer_steer.to_string()),
            ("isteerracks".into(), self.steer_racks.max(1).to_string()),
            (
                "isteerrollouts".into(),
                self.steer_rollouts.max(1).to_string(),
            ),
            ("isteerbag".into(), self.steer_bag.to_string()),
            // On is auto: in a lexicon without a belief network the engine
            // infers with MAGPIE's own, and says nothing of it.
            (
                "ibelief".into(),
                if self.infer_belief { "auto" } else { "false" }.into(),
            ),
        ])
    }

    /// The MAGPIE settings an analysis of `kind` sends besides its
    /// parameters (SETTINGS.md).
    pub fn engine_options(&self, kind: AnalysisKind) -> EngineOptions {
        let mut options = EngineOptions::new();
        match kind {
            AnalysisKind::Sim => {
                options.extend(self.infer_options());
                let confidence = if self.sim_confidence > 0.0 && self.sim_confidence < 100.0 {
                    number(self.sim_confidence)
                } else {
                    "none".into()
                };
                // Both weights 0 is no blend at all: win % alone.
                let (win_weight, spread_weight) = match (
                    self.utility_win_weight.max(0.0),
                    self.utility_spread_weight.max(0.0),
                ) {
                    (win, spread) if win + spread > 0.0 => (win, spread),
                    _ => (1.0, 0.0),
                };
                let min_iterations = if self.sim_rlamc {
                    self.rlamc_min_iterations
                } else {
                    self.sim_min_iterations
                };
                options.extend([
                    // Top-two sampling, MAGPIE's own; a sim to a number of
                    // iterations a play sends round robin instead.
                    ("sr".into(), "tt".into()),
                    ("scondition".into(), confidence),
                    (
                        "minplayiterations".into(),
                        min_iterations.max(1).to_string(),
                    ),
                    ("sbagcycle".into(), self.sim_bag_cycle.to_string()),
                    ("sfinish".into(), self.sim_finish.to_string()),
                    ("lamc".into(), self.sim_lamc.to_string()),
                    ("cutoff".into(), number(self.sim_cutoff.max(0.0))),
                    ("uwin".into(), number(win_weight)),
                    ("uspread".into(), number(spread_weight)),
                    (
                        "uspreadscale".into(),
                        number(self.utility_spread_scale.max(1.0)),
                    ),
                    ("rlamc".into(), self.sim_rlamc.to_string()),
                    // A game's first move shows the opening book's results,
                    // when one is loaded; simulate_without_book sims it.
                    ("sbook".into(), "true".into()),
                ]);
                if self.sim_rlamc {
                    options.extend(self.rlamc_options());
                }
            }
            AnalysisKind::Infer => options.extend(self.infer_options()),
            AnalysisKind::Endgame => {
                options.insert("ttfraction".into(), number(self.tt_fraction_clamped()));
            }
            AnalysisKind::Peg => {
                let plies = if self.peg_plies == 0 {
                    "end".to_string()
                } else {
                    self.peg_plies.to_string()
                };
                options.extend([
                    ("ttfraction".into(), number(self.tt_fraction_clamped())),
                    ("pegplies".into(), plies),
                    ("pegpess".into(), self.peg_pessimistic.to_string()),
                    ("pegnested".into(), self.peg_nested.to_string()),
                ]);
            }
        }
        options
    }

    /// Analyze game's search of a turn (Settings ▸ Analysis).
    pub fn analysis_search(&self) -> TurnSearch {
        TurnSearch {
            sim_seconds: self.review_seconds,
            method: self.analysis_method,
            rlamc_bag: self.analysis_rlamc_bag,
            rlamc_seconds: self.analysis_rlamc_seconds,
            peg_max_bag: self.analysis_peg_max_bag,
            peg_seconds: self.analysis_peg_seconds,
            endgame_seconds: self.analysis_endgame_seconds,
        }
    }

    /// Gives MAGPIE a start time of its own, or not: it starts as the
    /// human's, and from then on is its own.
    pub fn set_clock_differs(&mut self, differs: bool) {
        self.magpie_clock_differs = differs;
        if differs && self.magpie_own_clock_minutes.is_none() {
            self.magpie_own_clock_minutes = Some(self.human_start_minutes());
        }
    }

    /// The human's time on a new game's clock, in minutes.
    pub fn human_start_minutes(&self) -> f64 {
        self.magpie_clock_minutes
            .max(crate::play::MIN_CLOCK_MINUTES)
    }

    /// MAGPIE's time on a new game's clock, in minutes: its own when it
    /// starts with a different time, else the human's.
    pub fn magpie_start_minutes(&self) -> f64 {
        match (self.magpie_clock_differs, self.magpie_own_clock_minutes) {
            (true, Some(minutes)) => minutes.max(crate::play::MIN_CLOCK_MINUTES),
            _ => self.human_start_minutes(),
        }
    }

    /// MAGPIE's search of its move: Analyze game's, or its own, with RLAMC
    /// in every sim, each as long as a late one, when that is on.
    pub fn magpie_turn_search(&self) -> TurnSearch {
        let mut search = if self.magpie_own_search {
            self.magpie_search.clone()
        } else {
            self.analysis_search()
        };
        if self.magpie_rlamc == AutoSwitch::On {
            search.method = SimPlan::RLAMC;
        }
        search
    }

    /// The settings the engine chooses MAGPIE's move by, with `bag` tiles in
    /// the bag: the win % and spread blend, the inference margin, and its
    /// play chooser's own (-pc...). Automatic leaves a choice to the play
    /// chooser, but that an untimed sim uses RLAMC where the search
    /// settings do: on a clock there is never the time for it.
    pub fn magpie_options(&self, bag: u32, on_clock: bool) -> EngineOptions {
        let mut options = self.engine_options(AnalysisKind::Sim);
        options.retain(|name, _| {
            ["uwin", "uspread", "uspreadscale", "imargin"].contains(&name.as_str())
        });
        let rlamc = match self.magpie_rlamc {
            AutoSwitch::Auto
                if !on_clock && self.magpie_turn_search().method_at(bag) == SimMethod::Rlamc =>
            {
                AutoSwitch::On
            }
            switch => switch,
        };
        options.extend([
            ("pcrlamc".into(), rlamc.option().into()),
            ("pcinfer".into(), self.magpie_infer.option().into()),
            ("pcbelief".into(), self.magpie_belief.option().into()),
            ("pcbook".into(), self.magpie_book.option().into()),
        ]);
        options
    }

    /// The method Settings ▸ Simulation gives a sim of the user's own with
    /// `bag` tiles in the bag (unknown: a full bag's worth).
    fn sim_method_given(&self, bag: Option<u32>) -> SimMethod {
        self.sim_method
            .at(bag.unwrap_or(u32::MAX), self.sim_rlamc_bag)
    }

    /// The method of a sim of the user's own with `bag` tiles in the bag:
    /// the one picked, while the settings give the one it was picked over,
    /// else the one they give.
    pub fn sim_method_at(&self, bag: Option<u32>) -> SimMethod {
        let given = self.sim_method_given(bag);
        match self.sim_method_picked {
            Some(picked) if picked.over == given => picked.method,
            _ => given,
        }
    }

    /// Picks the method of the user's own sims, with `bag` tiles in the bag.
    pub fn pick_sim_method(&mut self, bag: Option<u32>, method: SimMethod) {
        let over = self.sim_method_given(bag);
        self.sim_method_picked = (method != over).then_some(PickedMethod { method, over });
    }

    /// Whether the settings give another method, with `bag` tiles in the
    /// bag, than the one the method picked took the place of: it is over.
    pub fn sim_method_pick_over(&self, bag: Option<u32>) -> bool {
        self.sim_method_picked
            .is_some_and(|picked| picked.over != self.sim_method_given(bag))
    }

    /// These settings for a sim of the user's own with `bag` tiles in the
    /// bag, by its method.
    pub fn for_sim(&self, bag: Option<u32>) -> Settings {
        let mut settings = self.clone();
        settings.use_method(self.sim_method_at(bag));
        settings
    }

    /// Has a sim with these settings use `method`: RLAMC is LAMC's choice
    /// of the plays to sim, with rollouts that choose theirs alike.
    pub fn use_method(&mut self, method: SimMethod) {
        self.sim_lamc = method != SimMethod::Mc;
        self.sim_rlamc = method == SimMethod::Rlamc;
    }

    /// A sim's options for simming plays named, as a continuation or Sim
    /// to does: never the opening book, which would replace them, nor
    /// LAMC's search for others.
    pub fn sim_plays_options(&self) -> EngineOptions {
        let mut options = self.engine_options(AnalysisKind::Sim);
        options.insert("sbook".into(), "false".into());
        options.insert("lamc".into(), "false".into());
        options
    }

    /// RLAMC's settings as MAGPIE takes them: a value per level of search,
    /// comma-separated, for as many levels as it searches.
    fn rlamc_options(&self) -> EngineOptions {
        let depth = (self.rlamc_depth as usize).clamp(1, RLAMC_LEVELS);
        let levels = &self.rlamc_levels[..depth];
        let per_level = |value: &dyn Fn(&RlamcLevel) -> String| {
            levels.iter().map(value).collect::<Vec<_>>().join(",")
        };
        EngineOptions::from([
            ("rlamcdepth".into(), depth.to_string()),
            ("rlamcpeg".into(), self.rlamc_peg.to_string()),
            (
                "rlamcplies".into(),
                per_level(&|level| level.plies.to_string()),
            ),
            (
                "rlamccache".into(),
                per_level(&|level| level.cache.to_string()),
            ),
            (
                "rlamcsamples".into(),
                per_level(&|level| level.samples.max(1).to_string()),
            ),
            (
                "rlamchorizon".into(),
                per_level(&|level| level.horizon.to_string()),
            ),
            (
                "rlamcfinish".into(),
                per_level(&|level| level.finish.to_string()),
            ),
            (
                "rlamcpool".into(),
                per_level(&|level| level.pool.max(2).to_string()),
            ),
            (
                "rlamcrounds".into(),
                per_level(&|level| level.rounds.max(1).to_string()),
            ),
            (
                "rlamcsearch".into(),
                per_level(&|level| if level.top_k { "topk" } else { "lamc" }.to_string()),
            ),
            (
                "rlamck".into(),
                per_level(&|level| level.k.max(1).to_string()),
            ),
            (
                "rlamcmargin".into(),
                per_level(&|level| level.margin.to_string()),
            ),
        ])
    }

    /// The transposition table's share of memory, within what is safe: at
    /// most half (AGENTS.md).
    fn tt_fraction_clamped(&self) -> f64 {
        self.tt_fraction.clamp(0.01, 0.5)
    }
}

/// A number as MAGPIE reads it: no exponent, no trailing zeros.
fn number(value: f64) -> String {
    let text = format!("{value:.6}");
    text.trim_end_matches('0').trim_end_matches('.').to_string()
}

#[derive(Clone, Copy)]
pub struct AppState {
    pub engine: Signal<Option<Engine>>,
    pub engine_error: Signal<Option<String>>,
    /// Errors, warnings and notes, each shown in a message box in turn
    /// (toasts.rs).
    pub toasts: Signal<Vec<crate::toasts::Toast>>,
    /// A newer release with this platform's package (D37, desktop).
    pub update: Signal<Option<crate::update::Update>>,
    pub busy: Signal<bool>,
    pub lexica: Signal<Vec<LexiconInfo>>,
    /// The board layouts, the standard one first (board_layouts.rs).
    pub board_layouts: Signal<Vec<magpie_client::types::LayoutInfo>>,
    /// The one being edited, kept while its window is closed.
    pub layout_draft: Signal<Option<crate::board_layouts::LayoutDraft>>,
    /// The lexicon download running, if any (desktop).
    pub download: Signal<Option<crate::lexicons::Download>>,
    /// The word map build running, if any (desktop).
    pub wordmap_build: Signal<Option<magpie_client::types::WordmapStatus>>,
    /// The lexicon of a game started while another table was building,
    /// whose word map is built once that build ends (lexicons.rs).
    pub wordmap_pending: Signal<Option<String>>,
    pub distribution: Signal<Option<Distribution>>,
    /// The lexicon `distribution` belongs to.
    pub distribution_lexicon: Signal<String>,
    /// Other lexica's distributions, for Analyze game on a game not shown
    /// or shown before its lexicon's distribution loads.
    pub distributions: Signal<std::collections::HashMap<String, Distribution>>,
    pub record: Signal<Option<GameRecord>>,
    /// The position shown: before event `cursor`.
    pub cursor: Signal<usize>,
    /// The rack of the player on turn at the cursor, as typed or recorded.
    pub rack: Signal<String>,
    pub move_text: Signal<String>,
    /// The note on the move to be made next, at the end of the game, which
    /// is recorded with it (notes.rs).
    pub next_note: Signal<String>,
    /// The list of plays on screen, whose plays a note takes by number
    /// (notes.rs); nothing is drawn again when it changes.
    pub listed_plays: CopyValue<crate::notes::ListedPlays>,
    /// The note being typed on a move made, and its event, until the box
    /// goes: a commit from the box takes it before it is saved.
    pub note_draft: Signal<Option<(usize, String)>>,
    /// The plays in Moves and Sim marked to be committed with challenge
    /// bonuses (their chip, bonus.rs), in the engine's notation, and how
    /// many bonuses each.
    pub commit_bonus: Signal<Vec<(String, u32)>>,
    /// Whether the rack is being typed (in the rack's place, RackBar).
    pub rack_typing: Signal<bool>,
    /// The tab and turn an analysis last started by itself for (tabs.rs),
    /// so it starts once for each.
    pub auto_started: Signal<Option<String>>,
    /// The play of the player on turn's that the board shows in the Threats
    /// tab, which its threats come after, and what the threats listed are
    /// of (threats.rs).
    pub threats_play: Signal<Option<Move>>,
    pub threats_listed: Signal<crate::threats::ThreatsListed>,
    pub choices: Signal<Vec<Choice>>,
    /// The game against MAGPIE, if one is on, and whether MAGPIE is
    /// choosing its move.
    pub play: Signal<Option<crate::play::PlaySession>>,
    /// The scratch pad of a game against MAGPIE, which the Notes panel
    /// holds in its place (notes.rs).
    pub scratch: Signal<String>,
    pub thinking: Signal<bool>,
    /// What MAGPIE's search for its move is doing, while it runs.
    pub magpie_thinking: Signal<Option<crate::play::Thinking>>,
    /// How MAGPIE chose its last move, by the engine's account.
    pub magpie_report: Signal<Option<magpie_client::types::ChooseReport>>,
    /// MAGPIE's search for its move, while it runs: Play now stops it, and
    /// MAGPIE plays the best play it has found.
    pub magpie_search: Signal<Option<Rc<AnalysisHandle>>>,
    /// What the game against MAGPIE is waiting for, which another game or
    /// the end of this one ends.
    pub live_work: Signal<crate::play::LiveWork>,
    /// Whether this looks like a phone (the page says, D28).
    pub phone: Signal<bool>,
    /// Whether the running analysis was paused because the tab was hidden.
    pub paused_for_hidden: Signal<bool>,
    /// The last inference at this turn.
    pub inference: Signal<Option<Inference>>,
    /// The play shown on the board, of those picked.
    pub selected: Signal<Option<usize>>,
    /// The plays picked, by engine notation (selection.rs).
    pub picked: Signal<Vec<String>>,
    /// The analysis tab shown, the other tabs' results, and the tab the
    /// running analysis writes to (tabs.rs).
    pub analysis_tab: Signal<crate::tabs::EngineTab>,
    pub stored_tabs:
        Signal<std::collections::HashMap<crate::tabs::EngineTab, crate::tabs::TabResults>>,
    pub running_tab: Signal<Option<crate::tabs::EngineTab>>,
    pub analysis: Signal<Option<Rc<AnalysisHandle>>>,
    /// Where the running analysis's results are kept (review.rs).
    pub analysis_key: Signal<Option<String>>,
    /// The sim a continuation pools its run with (continuation.rs).
    pub sim_base: Signal<Option<crate::continuation::SimBase>>,
    /// A sim of the plays picked to a number of iterations each, run by
    /// rounds (continuation.rs): what is left of it after the running one.
    pub sim_target: Signal<Option<crate::continuation::SimTarget>>,
    /// The key of the pre-endgame solve the engine holds, running or its
    /// last, the PEG tab's or Analyze game's: the one whose draws it has,
    /// and which it can resume.
    pub peg_resumable: Signal<Option<String>>,
    /// Whether the inferences of the plays carried over into the one shown
    /// are being run (carry_chart.rs).
    pub carry_inferring: Signal<bool>,
    /// Each turn's analysis, by its key (review.rs).
    pub saved: Signal<std::collections::HashMap<String, crate::review::SavedAnalysis>>,
    /// The keys of the analyses run since the app started, which the
    /// history grades turns by; analyses kept from earlier runs don't.
    pub ran_analyses: Signal<std::collections::HashSet<String>>,
    /// The grades of the game shown from its kept report (report.rs), by
    /// event: an analysis made before, by the engine or an earlier run.
    pub report_grades: Signal<std::collections::HashMap<usize, crate::game_analysis::TurnGrade>>,
    /// The folders being analyzed, or analyzed, whose Summary tabs are open
    /// (folder_run.rs).
    pub folder_runs: Signal<Vec<crate::folder_run::FolderRun>>,
    /// Racks typed at turns whose rack isn't recorded (the turn to play),
    /// by `position_key`, for coming back to them.
    pub typed_racks: Signal<std::collections::HashMap<String, String>>,
    /// Scores edited at turns for what-if analysis (score_edit.rs), each
    /// player's edit or `None`, by `position_key`.
    pub score_edits: Signal<std::collections::HashMap<String, [Option<i32>; 2]>>,
    /// The opponent's tiles typed at turns ("Bob has", sims and pre-endgame
    /// solves), by `position_key`, in place of those the record knows from
    /// phonies the opponent took back; empty for none.
    pub opponent_racks: Signal<std::collections::HashMap<String, String>>,
    /// The phony words typed moves form, by `phony_key`: a phony is listed
    /// like any move, marked `*`.
    pub phonies: Signal<std::collections::HashMap<String, Vec<String>>>,
    /// The phonies among those that were challenged off, by `phony_key`:
    /// each is a candidate that acts as a pass whose tiles the opponent saw.
    pub phony_off: Signal<std::collections::HashSet<String>>,
    /// Analyze game, while it runs.
    pub review: Signal<Option<crate::review::ReviewProgress>>,
    /// Analyze game's turns: queued, running and failed (game_analysis.rs),
    /// and the running turn's analysis, which Stop stops.
    pub game_analysis: Signal<crate::game_analysis::GameAnalysisQueue>,
    pub review_handle: Signal<Option<Rc<AnalysisHandle>>>,
    pub sim: Signal<SimStatus>,
    pub settings: Signal<Settings>,
    /// The tab picked last.
    pub tab: Signal<Tab>,
    /// The panel clicked or focused last: the one Ctrl+=, Ctrl+− and
    /// Ctrl+0 size.
    pub text_panel: Signal<crate::layout::PanelId>,
    /// The tabs, the one picked most recently first: each box of tabs
    /// shows the first of its own (layout.rs).
    pub tab_order: Signal<[Tab; 2]>,
    pub dialog: Signal<Option<Dialog>>,
    pub shuffle_seed: Signal<u64>,
    /// The order the rack's tiles are shown in, which shuffling, sorting
    /// and dragging set: the GUI's own, since the engine's rack is a
    /// multiset. Letters the rack no longer holds are skipped, and new
    /// ones go at the end (`order_letters`).
    pub rack_order: Signal<Vec<String>>,
    pub sim_seed: Signal<u64>,
    /// The move being entered on the board (entry.rs).
    pub draft: Signal<Vec<DraftTile>>,
    /// The rack tiles picked, in order: the first goes where a square is
    /// tapped, and Exchange throws them all back (entry.rs).
    pub held: Signal<Vec<HeldTile>>,
    pub typing: Signal<Option<TypingCursor>>,
    pub blank_pending: Signal<Option<PendingBlank>>,
    /// Opening a game: each step's log (diagnostics.rs), and why the last
    /// attempt failed.
    pub gcg_log: Signal<Vec<String>>,
    pub gcg_error: Signal<Option<String>>,
    /// The file the game shown was saved to, which Save writes over
    /// (desktop); another game forgets it.
    pub saved_path: Signal<Option<String>>,
    /// The game shown as it was last saved, or as it came (opened, new or
    /// followed): the window's title marks the game unsaved while the
    /// record differs, and annotation mode publishing on save writes it.
    pub saved_game: Signal<Option<GameRecord>>,
    /// Which game is shown, counting each one started or opened, and the
    /// changes to it that Undo takes back (undo.rs).
    pub game_shown: Signal<u64>,
    pub undo: Signal<crate::undo::UndoHistory>,
    /// The definitions shown beside a clicked square (definitions.rs).
    pub definitions_shown: Signal<Option<crate::definitions::ShownDefinitions>>,
    /// The lexicon whose definitions are downloading (definitions.rs).
    pub definitions_download: Signal<Option<String>>,
    /// Counts the data manifests the app has taken (lexicons.rs), for what
    /// lists the lexica to show a new one's.
    pub manifest_revision: Signal<u32>,
    /// An endgame line shown on the board through some of its moves: the
    /// line's first move (`ucgi`) and how many moves.
    pub line_preview: Signal<Option<(String, usize)>>,
    /// The move lists' filter (move_filter.rs), as typed, and whether its
    /// box shows: hidden until the filter's key or the lists' Filter chip opens it,
    /// and hidden again, cleared, by Escape or its Clear.
    pub move_filter: Signal<String>,
    pub filter_shown: Signal<bool>,
    /// A pre-endgame draw's line shown on the board through some of its
    /// moves, after the play (peg_outcomes.rs).
    pub peg_line: Signal<Option<PegLinePreview>>,
    /// The column the Infer tab sorts its letters by, and whether high to
    /// low.
    pub infer_sort: Signal<(crate::components::choices::InferSort, bool)>,
    /// The column the Infer tab sorts its likeliest racks by, and whether
    /// high to low.
    pub rack_sort: Signal<(crate::components::choices::RackSort, bool)>,
    /// The selected sim play's heat map, by its ucgi (heat_map.rs); which
    /// of them the board shows; and the analysis key of the position and
    /// sim the engine's heat maps are for.
    pub heat_map: Signal<Option<(String, magpie_client::types::HeatMap)>>,
    pub heat_source: Signal<Option<String>>,
    /// Heat maps of the sims Analyze game finished.
    pub heat_cache: Signal<crate::heat_map::HeatCache>,
    /// Draws of finished pre-endgame solves, by analysis key and play, for
    /// turns whose solve the engine holds no longer.
    pub draw_cache: Signal<crate::components::peg_outcomes::DrawCache>,
    /// What failed challenges cost their challengers, by what each depends
    /// on (challenge_cost.rs), once Analyze game costed them.
    pub challenge_costs:
        Signal<std::collections::HashMap<String, crate::challenge_cost::ChallengeCost>>,
    /// Pre-endgame draws whose endgames were solved exactly when opened,
    /// by lexicon and position (peg_outcomes.rs).
    pub solved_lines:
        Signal<std::collections::HashMap<String, crate::components::peg_outcomes::ExactSolve>>,
    /// Whether a word list is being imported as a lexicon (lexicons.rs).
    pub lexicon_import: Signal<bool>,
    /// The Words window's search, kept for the next time it opens.
    pub words_search: Signal<crate::words::WordsSearch>,
    /// Find a cross-tables game's search, kept likewise.
    pub find_games: Signal<crate::find_games::FindGames>,
    /// The event of the turn the history's win % graph points at, which
    /// its cell lights up for.
    pub win_graph_hover: Signal<Option<usize>>,
    /// The position being edited, if any (editor.rs).
    /// Who played the tiles of an edited position's start, which its CGP
    /// can't say.
    pub start_owners: Signal<Option<Vec<Vec<i8>>>>,
    /// Annotation mode's watch, if on (annotation.rs).
    pub annotation: Signal<crate::annotation::AnnotationStatus>,
    /// The woogles.io game followed, if any, and the lobby (live.rs).
    pub live: Signal<crate::live::LiveStatus>,
    pub live_follow: Signal<Option<std::rc::Rc<crate::platform::woogles::FollowHandle>>>,
    /// Contributing to birdtest, and the engine that does it, apart from the
    /// app's own (contribute.rs).
    pub contributing: Signal<crate::contribute::Contributing>,
    pub contribute_engine: Signal<Option<Engine>>,
    /// The game tabs (game_tabs.rs), and the one Analyze game runs in.
    pub game_tabs: Signal<crate::game_tabs::GameTabs>,
    pub review_tab: Signal<Option<crate::game_tabs::TabId>>,
}

/// The most moves a list holds (the Plays setting's most).
const MOST_MOVES: u32 = 1000;
/// How many of the opponent's threats the Threats tab lists.
/// Enough moves to hold every move a rack has, to find one not listed
/// (the engine's MAGPIE_ENGINE_MAX_GENERATE_COUNT).
const EVERY_MOVE: u32 = 100_000;

impl AppState {
    /// Shows `tab` in its box, and makes it the tab text sizes apply to.
    pub fn select_tab(mut self, tab: Tab) {
        if *self.tab.peek() != tab {
            self.tab.set(tab);
        }
        let panel = match tab {
            Tab::History => crate::layout::PanelId::History,
            Tab::Engine => crate::layout::PanelId::Engine,
        };
        if *self.text_panel.peek() != panel {
            self.text_panel.set(panel);
        }
        let order = *self.tab_order.peek();
        if order[0] != tab {
            let mut next = [tab; 2];
            let mut at = 1;
            for each in order {
                if each != tab && at < next.len() {
                    next[at] = each;
                    at += 1;
                }
            }
            self.tab_order.set(next);
        }
    }

    pub fn new() -> AppState {
        AppState {
            engine: Signal::new(None),
            engine_error: Signal::new(None),
            toasts: Signal::new(Vec::new()),
            update: Signal::new(None),
            busy: Signal::new(false),
            lexica: Signal::new(Vec::new()),
            board_layouts: Signal::new(Vec::new()),
            layout_draft: Signal::new(None),
            download: Signal::new(None),
            wordmap_build: Signal::new(None),
            wordmap_pending: Signal::new(None),
            distribution: Signal::new(None),
            distribution_lexicon: Signal::new(String::new()),
            distributions: Signal::new(std::collections::HashMap::new()),
            record: Signal::new(None),
            cursor: Signal::new(0),
            rack: Signal::new(String::new()),
            move_text: Signal::new(String::new()),
            next_note: Signal::new(String::new()),
            listed_plays: CopyValue::new(Default::default()),
            note_draft: Signal::new(None),
            commit_bonus: Signal::new(Vec::new()),
            rack_typing: Signal::new(false),
            auto_started: Signal::new(None),
            threats_play: Signal::new(None),
            threats_listed: Signal::new(Default::default()),
            choices: Signal::new(Vec::new()),
            play: Signal::new(None),
            scratch: Signal::new(String::new()),
            thinking: Signal::new(false),
            magpie_thinking: Signal::new(None),
            magpie_report: Signal::new(None),
            magpie_search: Signal::new(None),
            live_work: Signal::new(Default::default()),
            phone: Signal::new(false),
            paused_for_hidden: Signal::new(false),
            inference: Signal::new(None),
            selected: Signal::new(None),
            picked: Signal::new(Vec::new()),
            analysis_tab: Signal::new(crate::tabs::EngineTab::default()),
            stored_tabs: Signal::new(std::collections::HashMap::new()),
            typed_racks: Signal::new(std::collections::HashMap::new()),
            score_edits: Signal::new(std::collections::HashMap::new()),
            opponent_racks: Signal::new(std::collections::HashMap::new()),
            phonies: Signal::new(std::collections::HashMap::new()),
            phony_off: Signal::new(std::collections::HashSet::new()),
            running_tab: Signal::new(None),
            analysis: Signal::new(None),
            analysis_key: Signal::new(None),
            sim_base: Signal::new(None),
            sim_target: Signal::new(None),
            gcg_log: Signal::new(crate::diagnostics::load_gcg_log()),
            gcg_error: Signal::new(None),
            saved_path: Signal::new(None),
            saved_game: Signal::new(None),
            game_shown: Signal::new(0),
            undo: Signal::new(Default::default()),
            definitions_shown: Signal::new(None),
            definitions_download: Signal::new(None),
            manifest_revision: Signal::new(0),
            line_preview: Signal::new(None),
            move_filter: Signal::new(String::new()),
            filter_shown: Signal::new(false),
            peg_line: Signal::new(None),
            infer_sort: Signal::new((crate::components::choices::InferSort::Kept, true)),
            rack_sort: Signal::new((crate::components::choices::RackSort::Pct, true)),
            heat_map: Signal::new(None),
            heat_source: Signal::new(None),
            heat_cache: Signal::new(Default::default()),
            draw_cache: Signal::new(Default::default()),
            challenge_costs: Signal::new(Default::default()),
            solved_lines: Signal::new(Default::default()),
            lexicon_import: Signal::new(false),
            words_search: Signal::new(Default::default()),
            find_games: Signal::new(Default::default()),
            win_graph_hover: Signal::new(None),
            start_owners: Signal::new(None),
            annotation: Signal::new(Default::default()),
            live: Signal::new(Default::default()),
            live_follow: Signal::new(None),
            contributing: Signal::new(Default::default()),
            contribute_engine: Signal::new(None),
            game_tabs: Signal::new(Default::default()),
            review_tab: Signal::new(None),
            peg_resumable: Signal::new(None),
            carry_inferring: Signal::new(false),
            saved: Signal::new(std::collections::HashMap::new()),
            ran_analyses: Signal::new(std::collections::HashSet::new()),
            report_grades: Signal::new(std::collections::HashMap::new()),
            folder_runs: Signal::new(Vec::new()),
            review: Signal::new(None),
            game_analysis: Signal::new(Default::default()),
            review_handle: Signal::new(None),
            sim: Signal::new(SimStatus::default()),
            settings: Signal::new(crate::persist::load_settings()),
            tab: Signal::new(Tab::Engine),
            text_panel: Signal::new(crate::layout::PanelId::Engine),
            tab_order: Signal::new([Tab::Engine, Tab::History]),
            dialog: Signal::new(None),
            shuffle_seed: Signal::new(0),
            rack_order: Signal::new(Vec::new()),
            sim_seed: Signal::new(0),
            draft: Signal::new(Vec::new()),
            held: Signal::new(Vec::new()),
            typing: Signal::new(None),
            blank_pending: Signal::new(None),
        }
    }

    /// The position at the cursor.
    pub fn position(&self) -> Option<Position> {
        let record = self.record.read();
        record.as_ref()?.position(*self.cursor.read()).ok()
    }

    /// The notation coordinates are shown and typed in for the game shown
    /// (or, with none, a game in the lexicon Settings names).
    pub fn notation(&self) -> crate::notation::Notation {
        let record = self.record.read();
        match record.as_ref() {
            Some(record) => self.notation_for(&record.lexicon),
            None => self.notation_for(&self.settings.read().lexicon),
        }
    }

    /// The notation for a game in `lexicon` (Settings ▸ Appearance ▸
    /// Coordinates), by the distribution the engine, else the data
    /// manifest, gives the lexicon.
    pub fn notation_for(&self, lexicon: &str) -> crate::notation::Notation {
        let style = self.settings.read().coordinates;
        if style != crate::notation::CoordinateStyle::Automatic {
            return style.notation(None);
        }
        let distribution = self
            .lexica
            .read()
            .iter()
            .find(|known| known.name == lexicon)
            .map(|known| known.distribution.clone())
            .or_else(|| {
                crate::lexicons::manifest()
                    .lexicon(lexicon)
                    .map(|listed| listed.distribution.clone())
            });
        style.notation(distribution.as_deref())
    }

    pub(crate) fn engine(&self) -> Option<Engine> {
        self.engine.read().clone()
    }

    /// Shows the record at `cursor`, with the rack it records for the
    /// player on turn (in a game against MAGPIE, always the human's), and
    /// clears the choices.
    pub fn go_to(mut self, cursor: usize) {
        self.stop_analysis();
        let count = self
            .record
            .read()
            .as_ref()
            .map_or(0, GameRecord::event_count);
        let cursor = cursor.min(count);
        self.cursor.set(cursor);
        // The rack recorded, else the one typed here before.
        let mut rack = self.recorded_rack();
        if rack.is_empty() {
            if let Some(typed) = self
                .position_key()
                .and_then(|key| self.typed_racks.read().get(&key).cloned())
            {
                rack = typed;
            }
        }
        self.rack.set(rack);
        self.clear_tabs();
        self.commit_bonus.set(Vec::new());
        self.move_text.set(String::new());
        self.clear_draft();
        self.restore_saved();
    }

    /// The rack the record has for the player shown at the turn shown (in a
    /// game against MAGPIE, always the human's); empty when unrecorded.
    pub(crate) fn recorded_rack(&self) -> String {
        let Some(position) = self.position() else {
            return String::new();
        };
        let seat = self.session().map(|session| session.human);
        let player = seat.unwrap_or(position.on_turn);
        // On MAGPIE's turn the replay knows of the human's rack only the
        // tiles a phony taken back showed (or none); they held the rack
        // their next move records, which MAGPIE's move doesn't change.
        if player != position.on_turn {
            if let Some(rack) = self.next_recorded_rack(player) {
                return rack;
            }
        }
        position.rack_text(player)
    }

    /// The rack `player`'s next play, exchange or pass after the cursor
    /// records, if it records one.
    fn next_recorded_rack(&self, player: usize) -> Option<String> {
        let cursor = *self.cursor.read();
        let record = self.record.read();
        record
            .as_ref()?
            .events()
            .into_iter()
            .skip(cursor)
            .find(|event| {
                event.player == player
                    && event.description != "--"
                    && !event.description.starts_with('(')
            })
            .map(|event| event.rack)
            .filter(|rack| !rack.is_empty())
    }

    /// The turn shown's lexicon and position, which a rack typed there is
    /// kept under.
    pub(crate) fn position_key(&self) -> Option<String> {
        self.position_key_at(*self.cursor.read())
    }

    /// `position_key` at event `at` rather than the cursor.
    pub(crate) fn position_key_at(&self, at: usize) -> Option<String> {
        let record = self.record.read();
        let record = record.as_ref()?;
        let cgp = &record.positions.get(at)?.cgp;
        Some(format!("{}|{cgp}", record.rules_key()))
    }

    /// The rack typed at event `at`: in the rack box when the cursor is
    /// there, else the one kept for coming back to it.
    pub(crate) fn typed_rack_at(&self, at: usize) -> String {
        if *self.cursor.read() == at {
            let rack = self.rack.read().clone();
            if !rack.is_empty() {
                return rack;
            }
        }
        self.position_key_at(at)
            .and_then(|key| self.typed_racks.read().get(&key).cloned())
            .unwrap_or_default()
    }

    /// The opponent's tiles the record knows at the cursor: those of the
    /// phonies they took back that are still on their rack (the engine
    /// tracks them, gameplay.c), in alphabetical order.
    pub fn known_opponent_rack(&self) -> String {
        let record = self.record.read();
        let Some(snapshot) = record
            .as_ref()
            .and_then(|record| record.positions.get(*self.cursor.read()))
        else {
            return String::new();
        };
        snapshot.known[1 - snapshot.on_turn.min(1)].clone()
    }

    /// The name of the player not on turn at the cursor.
    pub fn opponent_name(&self) -> String {
        let record = self.record.read();
        let Some(record) = record.as_ref() else {
            return tr!("The opponent").into();
        };
        let on_turn = record
            .positions
            .get(*self.cursor.read())
            .map_or(0, |snapshot| snapshot.on_turn.min(1));
        record.players[1 - on_turn].clone()
    }

    /// The opponent's tiles typed at the cursor, if any, in place of
    /// `known_opponent_rack`.
    pub fn opponent_rack_override(&self) -> Option<String> {
        let key = self.position_key()?;
        self.opponent_racks.read().get(&key).cloned()
    }

    /// The opponent's tiles sims and pre-endgame solves deal them at the
    /// cursor: those typed, else those the record knows.
    pub fn opponent_rack(&self) -> String {
        self.opponent_rack_override()
            .unwrap_or_else(|| self.known_opponent_rack())
    }

    /// Types the opponent's tiles at the cursor; `None` goes back to those
    /// the record knows.
    pub fn set_opponent_rack(mut self, rack: Option<String>) {
        let Some(key) = self.position_key() else {
            return;
        };
        let known = self.known_opponent_rack();
        match rack.map(|rack| rack.trim().to_uppercase()) {
            Some(rack) if rack != known => {
                self.opponent_racks.write().insert(key, rack);
            }
            _ => {
                self.opponent_racks.write().remove(&key);
            }
        }
    }

    /// Goes to a turn as the history and the arrows do: shows its kept
    /// analysis, or analyzes it if auto-analyze is on.
    /// While Analyze game runs, turns can be visited: it analyzes each at
    /// its own position.
    pub fn visit(self, cursor: usize) {
        // Going to the turn shown would only lose its rack and results.
        if cursor == *self.cursor.read() {
            return;
        }
        self.go_to(cursor);
        if !self.has_results() {
            self.auto_analyze();
        }
    }

    /// Shows another game (a new one, or one opened). A woogles.io game
    /// followed stops being followed, or its next update would put it back.
    pub(crate) fn show_new_record(mut self, record: GameRecord, cursor: usize) {
        if self.live.peek().game.is_some() {
            self.stop_following();
        }
        self.show_record_fresh(record, cursor);
        // The game comes to the front, from a Summary tab shown over it.
        let mut tabs = self.game_tabs.write();
        if tabs.shown != tabs.live {
            let live = tabs.live;
            tabs.shown = live;
            tabs.touch(live);
        }
    }

    /// Shows another game, from the game followed or watched as well.
    pub(crate) fn show_record_fresh(mut self, record: GameRecord, cursor: usize) {
        // Another game in a run's tab is no longer the run's.
        if !self.reviewing_live() {
            self.ungroup_live();
        }
        self.start_owners.set(None);
        self.next_note.set(String::new());
        let game = *self.game_shown.peek() + 1;
        self.game_shown.set(game);
        self.saved_path.set(None);
        self.report_grades.write().clear();
        // A game started or opened builds its lexicon's word map if it has
        // none, whatever the game before was in.
        self.build_missing_wordmap(&record.lexicon);
        // Analyze game's marks were the last game's, unless it is analyzing
        // this one (a live game followed).
        if !self.reviewing_live()
            && self.game_analysis.peek().tab == Some(self.game_tabs.peek().live)
        {
            self.game_analysis.set(Default::default());
        }
        self.set_record(record, cursor);
        let shown = self.record.peek().clone();
        self.saved_game.set(shown);
    }

    /// Whether the game shown has changes since it was saved, or came.
    pub fn unsaved(&self) -> bool {
        match (self.record.read().as_ref(), self.saved_game.read().as_ref()) {
            (Some(record), Some(saved)) => record.gcg != saved.gcg,
            (Some(_), None) => true,
            (None, _) => false,
        }
    }

    /// The window's title: the file's name, then the players, with `*`
    /// after while the game has changes not saved.
    pub fn window_title(&self) -> String {
        let record = self.record.read();
        let Some(record) = record.as_ref() else {
            return "MAGPIE".into();
        };
        let path = self.saved_path.read();
        let file = path.as_deref().map(crate::game_tabs::file_name);
        window_title(file, &record.players, self.unsaved())
    }

    /// Shows `record` at `cursor`.
    pub(crate) fn set_record(mut self, record: GameRecord, cursor: usize) {
        // An edited start's owners, which every update from the engine
        // forgets.
        let record = match self.start_owners.read().as_ref() {
            Some(owners) if record.gcg.contains("#cgp ") => {
                crate::editor::with_start_owners(record, owners)
            }
            _ => record,
        };
        let lexicon = record.lexicon.clone();
        let lexicon_changed = *self.distribution_lexicon.read() != lexicon;
        self.record.set(Some(record));
        self.go_to(cursor);
        if lexicon_changed {
            self.distribution_lexicon.set(lexicon.clone());
            self.distribution.set(None);
            self.build_missing_wordmap(&lexicon);
            self.load_distribution(lexicon);
        }
    }

    fn load_distribution(mut self, lexicon: String) {
        let Some(engine) = self.engine() else { return };
        spawn_forever(async move {
            match engine.distribution(&lexicon).await {
                Ok(distribution) => self.distribution.set(Some(distribution)),
                Err(error) => self.report(error),
            }
        });
    }

    pub fn connect(mut self) {
        self.check_wordmap_build_crash();
        spawn_forever(async move {
            match Engine::connect(self.engine_config()).await {
                Ok(engine) => {
                    self.engine.set(Some(engine.clone()));
                    self.load_board_layouts(&engine).await;
                    match engine.lexica().await {
                        Ok(lexica) => {
                            let preferred = self.settings.read().lexicon.clone();
                            if !lexica.iter().any(|lexicon| lexicon.name == preferred) {
                                if let Some(first) = lexica.first() {
                                    self.settings.write().lexicon = first.name.clone();
                                }
                            }
                            let none = lexica.is_empty();
                            self.lexica.set(lexica);
                            self.fetch_missing_definitions();
                            if none {
                                self.offer_first_lexicon();
                            } else if !self.open_startup_link() {
                                self.restore_or_new_game();
                            }
                        }
                        Err(error) => self.report(error),
                    }
                    self.check_for_update();
                    self.check_data_manifest_at_startup();
                }
                Err(error) => self.engine_error.set(Some(error.to_string())),
            }
        });
    }

    pub fn new_game(self) {
        self.new_game_in(false);
    }

    /// Whether a new game in place of the one shown would lose it: it has
    /// moves, or a position it starts from, that aren't saved.
    pub fn new_game_would_lose_game(&self) -> bool {
        self.unsaved()
            && self
                .record
                .read()
                .as_ref()
                .is_some_and(|record| record.event_count() > 0 || record.gcg.contains("#cgp "))
    }

    /// Starts a new game, in a new tab or in place of the one shown, which
    /// stays in its tab when it isn't saved.
    pub fn new_game_in(mut self, new_tab: bool) {
        let Some(engine) = self.engine() else { return };
        let new_tab = new_tab || self.new_game_would_lose_game();
        if new_tab && !self.new_game_tab() {
            return;
        }
        let settings = self.settings.read().clone();
        if settings.against_magpie {
            self.start_play();
            return;
        }
        if same_player_names(&settings.players[0], &settings.players[1]) {
            self.report(tr!("The players need different names."));
            return;
        }
        self.end_live_work();
        self.play.set(None);
        self.busy.set(true);
        spawn_forever(async move {
            let players = [settings.players[0].as_str(), settings.players[1].as_str()];
            let layout = self.new_game_layout();
            match engine
                .new_game_on(&settings.lexicon, players, &layout)
                .await
            {
                Ok(record) => {
                    // Every new game's start is the same position: what
                    // was typed at an earlier game's start isn't this one's.
                    if let Some(start) = record.positions.first() {
                        let key = format!("{}|{}", record.rules_key(), start.cgp);
                        self.typed_racks.write().remove(&key);
                        self.opponent_racks.write().remove(&key);
                    }
                    self.show_new_record(record, 0);
                    self.focus_rack_box();
                }
                Err(error) => self.report(error),
            }
            self.busy.set(false);
        });
    }

    /// Reopens the autosaved game at the turn it showed, or starts a new
    /// game when there is none or it no longer opens.
    pub(crate) fn restore_or_new_game(mut self) {
        let Some(saved) = crate::persist::load_autosave() else {
            self.new_game();
            return;
        };
        let Some(engine) = self.engine() else { return };
        self.busy.set(true);
        spawn_forever(async move {
            match engine.import_gcg(&saved.gcg, &saved.lexicon, None).await {
                Ok(mut record) => {
                    self.busy.set(false);
                    self.start_owners.set(saved.start_owners);
                    self.next_note.set(saved.next_note);
                    // A game against MAGPIE goes on from both racks; a
                    // finished one is a game like any other.
                    let over = record.ended || record.played_out;
                    let live = saved.play.filter(|session| !session.finished);
                    if let (Some(session), Some(cgp), false) = (live, saved.last_cgp, over) {
                        if let Some(last) = record.positions.last_mut() {
                            last.cgp = cgp;
                        }
                        self.play.set(Some(session));
                        self.scratch.set(saved.scratch);
                        self.set_record(record, saved.cursor);
                        self.after_live_turn();
                        return;
                    }
                    self.set_record(record.clone(), saved.cursor);
                    // A game on clocks that is over keeps its clocks and
                    // result.
                    if let Some(session) = saved.play.filter(|session| session.finished) {
                        self.play.set(Some(session));
                    }
                    // Its file, unchanged since, makes it saved, and the
                    // report beside it grades its history.
                    if let Some(path) = saved.saved_path {
                        if crate::platform::read_file(&path).as_deref() == Some(record.gcg.as_str())
                        {
                            self.saved_game.set(Some(record));
                        }
                        self.saved_path.set(Some(path));
                        self.load_report_grades();
                    }
                }
                Err(error) => {
                    self.busy.set(false);
                    // The game kept (its lexicon gone, say) stays in a tab
                    // of its own, unopened, as the last run's other tabs
                    // are, not replaced by the new game.
                    self.keep_unopened_game(saved);
                    // Kept by its tab now, so not added again next time.
                    crate::persist::forget_autosave();
                    self.report(tr!(
                        "Couldn't open the game left open last time: {error}.",
                        error
                    ));
                    self.new_game();
                }
            }
        });
    }

    /// Imports a game as the command line's `load` does, into a new tab or
    /// in place of the one shown: from a cross-tables or woogles.io game id
    /// or link, a GCG's link, or a file (desktop: the web engine makes no
    /// downloads), then opens it as Open GCG does. A pasted CGP opens as it
    /// is.
    pub fn import_game_in(mut self, source: String, new_tab: bool) {
        let source = source.trim().to_string();
        if source.is_empty() {
            return;
        }
        // A MAGPIE share link opens its position or game, as Open GCG…'s
        // box does.
        if let Ok(Some(_)) = magpie_client::types::read_shared_link(&source) {
            if let Err(error) = self.open_link_text(&source) {
                self.gcg_error.set(Some(error));
            }
            return;
        }
        if crate::editor::looks_like_cgp(&source) {
            // The box is one line: positions pasted together run into one.
            if crate::editor::board_count(&source) > 1 {
                self.gcg_error.set(Some(
                    tr!("That's several positions run together: the Import box takes one. Type the file's path here, or paste them into Game ▸ Open GCG…").into(),
                ));
                return;
            }
            self.open_gcg_in(source, "pasted".into(), new_tab);
            return;
        }
        let Some(engine) = self.engine() else {
            self.gcg_error.set(Some(
                tr!("The engine isn't ready yet. Try again in a moment.").into(),
            ));
            return;
        };
        self.gcg_error.set(None);
        self.busy.set(true);
        self.log_gcg("import.start", serde_json::json!({ "source": source }));
        // A cross-tables game page's link is its game's number, opened at
        // its #N, and a Woogles link its game's id, opened at its ?turn=N
        // (game_preview.rs).
        let (fetch, seek) = crate::game_preview::load_target(&source);
        spawn_forever(async move {
            let fetched = engine.fetch_gcg(&fetch).await;
            self.busy.set(false);
            match fetched {
                Ok(text) => {
                    self.log_gcg("import.fetched", serde_json::json!({ "bytes": text.len() }));
                    let at = seek.map(|seek| seek.events_in(&text));
                    self.open_gcg_at(text, source, new_tab, at);
                }
                Err(error) => {
                    self.log_gcg(
                        "import.failed",
                        serde_json::json!({ "message": error.to_string() }),
                    );
                    self.gcg_error.set(Some(tr!(
                        "Couldn't import {source}: {error}",
                        source,
                        error
                    )));
                }
            }
        });
    }

    /// Opens a game the Load box's preview already downloaded from
    /// `source` (game_preview.rs), as importing it would, without
    /// downloading it again.
    pub fn open_fetched_gcg(mut self, text: String, source: String, new_tab: bool) {
        self.log_gcg(
            "import.reused",
            serde_json::json!({ "source": source, "bytes": text.len() }),
        );
        self.gcg_error.set(None);
        let at = crate::game_preview::load_target(&source)
            .1
            .map(|seek| seek.events_in(&text));
        self.open_gcg_at(text, source, new_tab, at);
    }

    /// Opens a game from its GCG text, from `source` (a file's name, or
    /// pasted), logging each step (diagnostics.rs).
    pub fn open_gcg(self, text: String, source: String) {
        self.open_gcg_in(text, source, false);
    }

    /// Opens a game from its GCG text, into a new tab or in place of the
    /// one shown.
    pub fn open_gcg_in(self, text: String, source: String, new_tab: bool) {
        self.open_gcg_at(text, source, new_tab, None);
    }

    /// Opens a game from its GCG text, showing the position before event
    /// `at` when given (a cross-tables link's #N or a Woogles link's
    /// ?turn=N, game_preview.rs), else its end.
    pub fn open_gcg_at(mut self, text: String, source: String, new_tab: bool, at: Option<usize>) {
        // Several CGPs, one a line: choose which to open.
        let positions = crate::editor::cgp_lines(&text);
        if positions.len() > 1 {
            self.gcg_error.set(None);
            self.dialog.set(Some(Dialog::Positions(positions)));
            return;
        }
        // A pasted CGP opens as a game that starts there.
        let text = if crate::editor::looks_like_cgp(&text) {
            let lexicon = GameRecord::cgp_lexicon(&text)
                .unwrap_or_else(|| self.settings.read().lexicon.clone());
            let players = self.settings.read().players.clone();
            GameRecord::gcg_from_position(
                &text,
                &lexicon,
                [players[0].as_str(), players[1].as_str()],
            )
        } else {
            text
        };
        let Some(engine) = self.engine() else {
            self.log_gcg("load.no-engine", serde_json::Value::Null);
            self.gcg_error.set(Some(
                tr!("The engine isn't ready yet. Try again in a moment.").into(),
            ));
            return;
        };
        let fallback = self.settings.read().lexicon.clone();
        self.gcg_error.set(None);
        self.busy.set(true);
        spawn_forever(async move {
            if let Err(error) = self
                .load_gcg(engine, text, source, fallback, new_tab, at)
                .await
            {
                self.gcg_error.set(Some(error));
            }
            self.busy.set(false);
        });
    }

    /// Opens several GCG files, `(text, name)`, one after another: the
    /// first as the Open GCG dialog says (in place or in a new tab), the
    /// rest each in a new tab. Those that don't open are listed after.
    pub fn open_gcgs(mut self, files: Vec<(String, String)>, new_tab: bool) {
        if files.len() == 1 {
            let (text, source) = files.into_iter().next().unwrap_or_default();
            self.open_gcg_in(text, source, new_tab);
            return;
        }
        let Some(engine) = self.engine() else {
            self.gcg_error.set(Some(
                tr!("The engine isn't ready yet. Try again in a moment.").into(),
            ));
            return;
        };
        self.gcg_error.set(None);
        self.busy.set(true);
        spawn_forever(async move {
            let (opened, failed) = self.load_gcgs(engine, files, new_tab).await;
            self.busy.set(false);
            if !failed.is_empty() {
                let list = failed.join("\n");
                if opened == 0 {
                    self.gcg_error
                        .set(Some(tr!("Couldn't open these games:\n{list}", list)));
                } else {
                    self.report(tr!("Couldn't open these games:\n{list}", list));
                }
            }
        });
    }

    /// Opens the GCG files the app was asked to open (platform/
    /// opened_files.rs: named on its command line, or sent by the system
    /// while it starts or runs), as `open_files_from_outside` says.
    pub fn open_waiting_files(self) {
        let paths = crate::platform::opened_files::take();
        if paths.is_empty() {
            return;
        }
        let mut files = Vec::new();
        let mut failed = Vec::new();
        for path in paths {
            match crate::platform::read_file(&path) {
                Some(text) => files.push((text, path)),
                None => failed.push(tr!("{path}: the file can't be read.", path)),
            }
        }
        self.open_files_from_outside(files, failed);
    }

    /// Opens GCG files dropped on the window, `(text, name)` (the name a
    /// full path on the desktop), as the files the system sends open; the
    /// files that couldn't be read are in `failed`.
    pub fn open_dropped_files(self, files: Vec<(String, String)>, failed: Vec<String>) {
        if files.is_empty() && failed.is_empty() {
            return;
        }
        if !self.ready_for_files() {
            self.report(tr!(
                "A game is loading or MAGPIE is choosing its move: drop the games again when it's done."
            ));
            return;
        }
        self.open_files_from_outside(files, failed);
    }

    /// Opens GCG files, `(text, name)`, that come from outside the app: the
    /// first in the tab shown when that holds a new game with nothing in it
    /// yet, else in a new tab, and the rest each in a new tab. A file a tab
    /// has open already, without changes, shows that tab instead. What
    /// doesn't open (with `failed`, the files that couldn't be read) is said
    /// in a message.
    fn open_files_from_outside(mut self, found: Vec<(String, String)>, mut failed: Vec<String>) {
        let mut files = Vec::new();
        let mut open_already = None;
        for (text, path) in found {
            match self.open_tab_of(&path, None) {
                Some(tab) => {
                    open_already.get_or_insert(tab);
                }
                None => files.push((text, path)),
            }
        }
        let Some(engine) = self.engine().filter(|_| !files.is_empty()) else {
            if let Some(tab) = open_already {
                self.switch_tab(tab);
            }
            if !failed.is_empty() {
                let list = failed.join("\n");
                self.report(tr!("Couldn't open these games:\n{list}", list));
            }
            return;
        };
        let new_tab = !self.shows_empty_game();
        self.busy.set(true);
        spawn_forever(async move {
            let (_, more) = self.load_gcgs(engine, files, new_tab).await;
            self.busy.set(false);
            failed.extend(more);
            if !failed.is_empty() {
                let list = failed.join("\n");
                self.report(tr!("Couldn't open these games:\n{list}", list));
            }
        });
    }

    /// Whether files the app is asked to open can open now: a game is
    /// shown (the last one restored, or a new one started), and no game is
    /// loading and MAGPIE isn't choosing its move.
    pub fn ready_for_files(&self) -> bool {
        self.engine.read().is_some()
            && self.record.read().is_some()
            && !*self.busy.read()
            && !*self.thinking.read()
    }

    /// Whether the tab shown holds a new game with nothing in it yet (no
    /// move, no starting position, no file, not against MAGPIE), which a
    /// game opened may take the place of.
    fn shows_empty_game(&self) -> bool {
        let tabs = self.game_tabs.peek();
        tabs.shown == tabs.live
            && self.play.peek().is_none()
            && self.saved_path.peek().is_none()
            && self
                .record
                .peek()
                .as_ref()
                .is_some_and(|record| record.event_count() == 0 && !record.gcg.contains("#cgp "))
    }

    /// Reads games from GCG files, `(text, name)`, and shows each in turn:
    /// the first in a new tab or in place of the one shown, the rest each
    /// in a new tab. How many opened, and why each other didn't.
    async fn load_gcgs(
        self,
        engine: Engine,
        files: Vec<(String, String)>,
        new_tab: bool,
    ) -> (usize, Vec<String>) {
        let fallback = self.settings.peek().lexicon.clone();
        let mut failed = Vec::new();
        let mut opened = 0;
        for (text, source) in files {
            let in_new_tab = new_tab || opened > 0;
            match self
                .load_gcg(
                    engine.clone(),
                    text,
                    source.clone(),
                    fallback.clone(),
                    in_new_tab,
                    None,
                )
                .await
            {
                Ok(()) => opened += 1,
                // i18n: A file that didn't open, and why.
                Err(error) => failed.push(tr!("{file}: {error}", file = source, error)),
            }
        }
        (opened, failed)
    }

    /// Reads a game from its GCG text and shows it, in a new tab or in
    /// place of the one shown; the error if it doesn't open.
    pub(crate) async fn load_gcg(
        mut self,
        engine: Engine,
        text: String,
        source: String,
        fallback: String,
        new_tab: bool,
        at: Option<usize>,
    ) -> Result<(), String> {
        let started = crate::platform::now_ms();
        self.log_gcg(
            "load.start",
            serde_json::json!({
                "source": source,
                "bytes": text.len(),
                "lines": text.lines().count(),
            }),
        );
        let elapsed = move || (crate::platform::now_ms() - started).round();
        {
            let header = engine.gcg_header(&text, &fallback).await;
            let stage = match &header {
                Ok(header) => {
                    self.log_gcg(
                        "load.header",
                        serde_json::json!({
                            "lexicon": header.lexicon,
                            "fromHeader": header.lexicon_from_header,
                            "elapsedMs": elapsed(),
                        }),
                    );
                    "engine.import"
                }
                Err(_) => "load.header",
            };
            let result = match header {
                Ok(_) => engine.import_gcg(&text, &fallback, None).await,
                Err(error) => Err(error),
            };
            match result {
                Ok(record) => {
                    self.log_gcg(
                        "load.complete",
                        serde_json::json!({
                            "events": record.event_count(),
                            "lexicon": record.lexicon,
                            "elapsedMs": elapsed(),
                        }),
                    );
                    if new_tab {
                        self.new_game_tab_now();
                    }
                    self.end_live_work();
                    self.play.set(None);
                    let end = record.event_count();
                    self.show_new_record(record, at.map_or(end, |at| at.min(end)));
                    // A game read from a file on disk is that file's: Save
                    // writes to it, and its analysis report is beside it.
                    if let Some(path) = crate::platform::existing_file(&source) {
                        self.saved_path.set(Some(path));
                    }
                    self.load_report_grades();
                    self.dialog.set(None);
                    Ok(())
                }
                Err(error) => {
                    self.log_gcg(
                        "load.failed",
                        serde_json::json!({
                            "stage": stage,
                            "message": error.to_string(),
                            "elapsedMs": elapsed(),
                        }),
                    );
                    Err(error.to_string())
                }
            }
        }
    }

    /// Lists the best moves by static equity, as many as Plays says.
    pub fn generate(mut self) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        self.stop_analysis();
        let at = *self.cursor.read();
        let rack = self.rack.read().clone();
        let key = self.analysis_key(crate::review::GENERATE_SLOT);
        // The best plays by static equity, as many as Plays says for the
        // bag's stage.
        let count = self
            .settings
            .read()
            .plays_for(self.bag_tiles())
            .clamp(1, MOST_MOVES);
        self.show_tab(EngineTab::Moves);
        self.busy.set(true);
        spawn_forever(async move {
            let opts = GenOpts {
                rack: (!rack.is_empty()).then_some(rack),
                count,
            };
            match engine.generate(&record, at, &opts).await {
                Ok(moves) => {
                    let choices: Vec<Choice> = moves
                        .into_iter()
                        .enumerate()
                        .map(|(index, mv)| Choice::unsimmed(mv, index + 1))
                        .collect();
                    self.in_tab(EngineTab::Moves, || {
                        self.choices.set(choices);
                        self.selected.set(None);
                        self.picked.set(Vec::new());
                        self.sim.set(SimStatus::default());
                        if let Some(key) = key {
                            self.save_analysis(key);
                        }
                    });
                    self.select_tab(Tab::Engine);
                }
                Err(error) => self.report(error),
            }
            self.busy.set(false);
        });
    }

    pub fn simulate(self) {
        self.simulate_keeping(Vec::new());
    }

    /// A new sim that simulates a game's first move even when the opening
    /// book has it, as any other position.
    pub fn simulate_without_book(self) {
        self.simulate_with(Vec::new(), false);
    }

    /// A new sim of the best plays, with the moves `keep` (engine notation)
    /// among them and never pruned.
    pub fn simulate_keeping(self, keep: Vec<String>) {
        self.simulate_with(keep, true);
    }

    fn simulate_with(self, mut keep: Vec<String>, book: bool) {
        // The game over, there is nothing to sim; the buttons and keys that
        // sim are off then, and this is the last word.
        if self.game_over_here() {
            return;
        }
        let rack = self.rack.read().clone();
        let settings = self.settings.read().for_sim(self.bag_tiles());
        // Plays with a challenge bonus or challenged off are simmed as such,
        // whether or not they rank among the plays generated.
        let adjustments = self.sim_adjustments();
        for adjustment in &adjustments {
            if !keep.contains(&adjustment.mv) {
                keep.push(adjustment.mv.clone());
            }
        }
        let params = SimParams {
            plies: settings.plies,
            iterations: settings.sim_iterations,
            seconds: settings.sim_seconds,
            num_plays: settings.plays_for(self.bag_tiles()),
            seed: next_seed(self.sim_seed),
            rack: (!rack.is_empty()).then_some(rack),
            inference: Some(self.sim_infers()),
            played: self.played().map(|played| played.text),
            opponent_rack: self.opponent_rack_override(),
            keep,
            adjustments,
            time_limit_includes_inference: settings.sim_time_includes_inference,
            heat_map: settings.sim_heat_map,
            options: settings.engine_options(AnalysisKind::Sim),
            ..SimParams::default()
        };
        let mut params = params;
        if !book {
            params.options.insert("sbook".into(), "false".into());
        }
        self.run_analysis(AnalysisKind::Sim, AnalysisRequest::Sim(params));
    }

    /// The tiles in the bag at the cursor, when the rack is known: what is
    /// unseen less the opponent's rack.
    pub fn bag_size(&self) -> Option<u32> {
        let rack = split_letters(&self.rack.read());
        if rack.is_empty() {
            return None;
        }
        let position = self.position()?;
        let distribution = self.distribution.read().clone()?;
        let unseen: u32 = distribution
            .unseen(&position, &rack)
            .iter()
            .map(|(_, count)| count)
            .sum();
        Some(unseen.saturating_sub(7))
    }

    /// The tiles in the bag at the cursor: `bag_size` with the rack known,
    /// else what is unseen less two full racks.
    pub fn bag_tiles(&self) -> Option<u32> {
        if let Some(size) = self.bag_size() {
            return Some(size);
        }
        let position = self.position()?;
        let distribution = self.distribution.read().clone()?;
        let unseen: u32 = distribution
            .unseen(&position, &[])
            .iter()
            .map(|(_, count)| count)
            .sum();
        Some(unseen.saturating_sub(14))
    }

    /// Whether a sim at the cursor infers the opponent's rack: as the
    /// setting says, but not with the bag empty, when the opponent's rack is
    /// just the tiles unseen, nor with nothing to infer it from (the game's
    /// first move, or after a bingo: `GameRecord::infers_before`).
    pub fn sim_infers(&self) -> bool {
        let cursor = *self.cursor.read();
        self.settings.read().sim_infer
            && self.bag_tiles() != Some(0)
            && self
                .record
                .read()
                .as_ref()
                .is_none_or(|record| record.infers_before(cursor))
    }

    /// Infers what the player who made the last play kept.
    pub fn infer(mut self) {
        self.inference.set(None);
        let options = self.settings.read().engine_options(AnalysisKind::Infer);
        // The rack shown, which the record lacks at its last turn: the
        // belief network infers only knowing it.
        let rack = self.rack.read().clone();
        self.run_analysis(
            AnalysisKind::Infer,
            AnalysisRequest::Infer(InferParams {
                options,
                rack: (!rack.is_empty()).then_some(rack),
            }),
        );
    }

    /// Solves the pre-endgame at the cursor, within the time limit setting.
    pub fn solve_pre_endgame(self) {
        self.solve_pre_endgame_over(Vec::new());
    }

    /// Solves the pre-endgame at the cursor over `moves` alone (UCGI), or
    /// every play when empty.
    pub fn solve_pre_endgame_over(self, moves: Vec<String>) {
        if self.game_over_here() {
            return;
        }
        let rack = self.rack.read().clone();
        let settings = self.settings.read().clone();
        let params = PegParams {
            seconds: settings.peg_seconds,
            rack: (!rack.is_empty()).then_some(rack),
            played: self.solvable_played(),
            opponent_rack: self.opponent_rack_override(),
            moves,
            spread: !settings.peg_ignore_spread,
            options: settings.engine_options(AnalysisKind::Peg),
            ..PegParams::default()
        };
        self.run_analysis(AnalysisKind::Peg, AnalysisRequest::Peg(params));
    }

    /// The move played at the turn shown, for a pre-endgame solve to keep:
    /// with more than 4 tiles in the bag, only a play that leaves 4 or
    /// fewer, which the solver can take.
    fn solvable_played(&self) -> Option<String> {
        let played = self.played()?.text;
        let bag = self.bag_tiles()?;
        if bag <= crate::game_analysis::PEG_MAX_BAG {
            return Some(played);
        }
        let placed = placed_tile_count(&played)?;
        (bag.saturating_sub(placed) <= crate::game_analysis::PEG_MAX_BAG).then_some(played)
    }

    /// Whether the pre-endgame solve shown stopped short and the engine
    /// still holds its checkpoint.
    pub fn can_resume_peg(&self) -> bool {
        let sim = self.sim.read();
        if sim.kind != AnalysisKind::Peg || sim.running || sim.searched_out || sim.ended.is_none() {
            return false;
        }
        drop(sim);
        // As the settings have it now: resuming one solved for spread, or
        // not, the other way would start again.
        let slot = crate::review::slot(AnalysisKind::Peg, &self.settings.read());
        self.engine_holds_peg_shown() && self.analysis_key(&slot) == *self.peg_resumable.read()
    }

    /// Whether the engine's pre-endgame solve, running or its last, whose
    /// draws it keeps, is the one shown, the PEG tab's or Analyze game's.
    /// Another solve after it, or a solve shown from before (kept for other
    /// scores, or from disk), has none here.
    pub fn engine_holds_peg_shown(&self) -> bool {
        let sim = self.sim.read();
        sim.kept_key.is_some() && sim.kept_key == *self.peg_resumable.read()
    }

    /// Carries the last pre-endgame solve on from where it stopped, for
    /// another time limit.
    pub fn resume_pre_endgame(self) {
        let rack = self.rack.read().clone();
        let settings = self.settings.read().clone();
        let params = PegParams {
            seconds: settings.peg_seconds,
            rack: (!rack.is_empty()).then_some(rack),
            played: self.solvable_played(),
            opponent_rack: self.opponent_rack_override(),
            resume: true,
            spread: !settings.peg_ignore_spread,
            options: settings.engine_options(AnalysisKind::Peg),
            ..PegParams::default()
        };
        self.run_analysis(AnalysisKind::Peg, AnalysisRequest::Peg(params));
    }

    /// Solves the endgame at the cursor, to the end unless stopped.
    pub fn solve_endgame(self) {
        self.solve_endgame_over(Vec::new());
    }

    /// Solves the endgame at the cursor over `moves` alone (UCGI), or every
    /// play when empty.
    pub fn solve_endgame_over(self, moves: Vec<String>) {
        if self.game_over_here() {
            return;
        }
        let rack = self.rack.read().clone();
        let settings = self.settings.read().clone();
        let params = EndgameParams {
            plies: settings.endgame_plies.clamp(1, 25),
            lines: settings.endgame_lines.clamp(1, ENDGAME_MAX_LINES),
            seconds: settings.endgame_seconds,
            rack: (!rack.is_empty()).then_some(rack),
            played: self.played().map(|played| played.text),
            moves,
            options: settings.engine_options(AnalysisKind::Endgame),
        };
        self.run_analysis(AnalysisKind::Endgame, AnalysisRequest::Endgame(params));
    }

    pub(crate) fn run_analysis(self, kind: AnalysisKind, request: AnalysisRequest) {
        if let Some(handle) = self.start_analysis(kind, request) {
            spawn_forever(async move {
                self.follow_analysis(handle).await;
            });
        }
    }

    /// Starts an analysis of the turn shown, which owns the panel until it
    /// ends or another starts; `follow_analysis` shows its events.
    pub(crate) fn start_analysis(
        mut self,
        kind: AnalysisKind,
        request: AnalysisRequest,
    ) -> Option<Rc<AnalysisHandle>> {
        let engine = self.engine()?;
        let record = self.record.read().clone()?;
        self.stop_analysis();
        let at = *self.cursor.read();
        // What-if scores, for the analyses they change (score_edit.rs).
        let scores = self
            .edited_scores()
            .filter(|_| !matches!(request, AnalysisRequest::Infer(_)));
        let handle = Rc::new(engine.analyze_with_scores(&record, at, &request, scores));
        // A solve that keeps no draw outcomes keeps no checkpoint either.
        let peg_checkpoint = match &request {
            AnalysisRequest::Peg(params) => Some(params.outcomes != Some(false)),
            _ => None,
        };
        self.analysis.set(Some(Rc::clone(&handle)));
        self.sim_base.set(None);
        self.sim_target.set(None);
        let key = self.analysis_key(&crate::review::slot(kind, &self.settings.read()));
        match peg_checkpoint {
            Some(true) => self.peg_resumable.set(key.clone()),
            Some(false) => self.peg_resumable.set(None),
            None => {}
        }
        // The engine's heat maps are this sim's now, or nobody's.
        let keeps_heat = matches!(&request, AnalysisRequest::Sim(params) if params.heat_map);
        self.heat_source.set(key.clone().filter(|_| keeps_heat));
        self.analysis_key.set(key.clone());
        let tab = EngineTab::of(kind);
        self.show_tab(tab);
        self.running_tab.set(Some(tab));
        let limit_seconds = match &request {
            AnalysisRequest::Sim(params) if params.time_limit_includes_inference => params.seconds,
            _ => 0,
        };
        let infers =
            matches!(&request, AnalysisRequest::Sim(params) if params.inference == Some(true));
        let adjustments = match &request {
            AnalysisRequest::Sim(params) => params.adjustments.clone(),
            _ => Vec::new(),
        };
        let named = match &request {
            AnalysisRequest::Sim(params) => params.moves.clone(),
            _ => Vec::new(),
        };
        let limit_after_inference = infers
            && matches!(&request, AnalysisRequest::Sim(params) if !params.time_limit_includes_inference);
        let (meter_seconds, meter_iterations) = meter_limits(&request);
        self.sim.set(SimStatus {
            kind,
            running: true,
            limit_seconds,
            infers,
            limit_after_inference,
            adjustments,
            named,
            kept_key: key,
            meter_seconds,
            meter_iterations,
            ..SimStatus::default()
        });
        self.select_tab(Tab::Engine);
        Some(handle)
    }

    /// Shows an analysis's events until it ends, and keeps its results for
    /// the turn. True when it finished or was stopped with results.
    pub(crate) async fn follow_analysis(mut self, handle: Rc<AnalysisHandle>) -> bool {
        let events = handle.events();
        let tab = (*self.running_tab.peek()).unwrap_or(*self.analysis_tab.peek());
        // When a snapshot was last shown: the engine sends one every 200 ms,
        // and redrawing the plays that often kept the window busy, so that
        // pointing at a play lagged. Every other event shows at once.
        let mut snapshot_shown_ms = f64::NEG_INFINITY;
        while let Ok(event) = events.recv().await {
            if matches!(event, AnalysisEvent::Snapshot(_)) {
                let now = crate::platform::now_ms();
                // A little early counts, the engine's 200 ms being ±.
                let every = f64::from(self.settings.peek().analysis_redraw_ms) - 50.0;
                if now - snapshot_shown_ms < every {
                    continue;
                }
                snapshot_shown_ms = now;
            }
            // A newer analysis owns the panel now.
            let current = self
                .analysis
                .read()
                .as_ref()
                .is_some_and(|running| Rc::ptr_eq(running, &handle));
            if !current {
                return false;
            }
            let finished = event.is_final();
            let completed = matches!(event, AnalysisEvent::Finished(_));
            let with_results = matches!(
                event,
                AnalysisEvent::Finished(_) | AnalysisEvent::Stopped(Some(_))
            );
            self.in_tab(tab, || self.show_analysis_event(event));
            if finished {
                self.analysis.set(None);
                self.running_tab.set(None);
                if let (true, Some(key)) = (with_results, self.analysis_key.take()) {
                    self.in_tab(tab, || self.save_analysis(key));
                }
                // A solve's draws, kept for once the engine moves on.
                if with_results
                    && tab == EngineTab::Solve
                    && self.in_tab(tab, || self.sim.peek().kind) == AnalysisKind::Peg
                {
                    self.keep_draws();
                }
                // A sim to a number of iterations a play goes on by rounds;
                // stopped, it stops.
                if completed && tab == EngineTab::Sim {
                    self.next_target_round();
                } else {
                    self.sim_target.set(None);
                }
                return with_results;
            }
        }
        false
    }

    /// Keeps the draws of the pre-endgame solve just finished, which the
    /// engine holds until its next solve, under the solve's key.
    fn keep_draws(self) {
        let Some(key) = self.peg_resumable.peek().clone() else {
            return;
        };
        let Some(engine) = self.engine() else {
            return;
        };
        let choices = self.in_tab(EngineTab::Solve, || self.choices.peek().clone());
        let mut cache = self.draw_cache;
        let resumable = self.peg_resumable;
        spawn_forever(async move {
            let draws = crate::components::peg_outcomes::fetch_draws(&engine, &choices).await;
            // Unless another solve started meanwhile.
            if !draws.is_empty() && resumable.peek().as_ref() == Some(&key) {
                cache.write().keep(key, draws);
            }
        });
    }

    pub(crate) fn show_analysis_event(mut self, event: AnalysisEvent) {
        let snapshot = match &event {
            AnalysisEvent::Snapshot(snapshot) => Some(snapshot.clone()),
            AnalysisEvent::Finished(result) => Some(result.snapshot.clone()),
            AnalysisEvent::Stopped(Some(result)) => Some(result.snapshot.clone()),
            _ => None,
        };
        if matches!(event, AnalysisEvent::Paused) && self.sim.read().paused {
            self.sim.write().pause_settled = true;
        }
        let inferring = self.sim.read().kind == AnalysisKind::Infer;
        if let (true, Some(snapshot)) = (inferring, &snapshot) {
            // An inference leaves the choices as they are.
            if let Some(inference) = &snapshot.inference {
                self.inference.set(Some(inference.clone()));
            }
            self.sim.write().seconds = snapshot.seconds;
        }
        // A sim that inferred first carries its inference, which the Infer
        // tab then shows instead of inferring again.
        if let (false, Some(inference)) = (
            inferring,
            snapshot
                .as_ref()
                .and_then(|snapshot| snapshot.inference.as_ref()),
        ) {
            if self.inference.peek().as_ref() != Some(inference) {
                self.inference.set(Some(inference.clone()));
            }
        }
        if let (false, Some(snapshot)) = (inferring, snapshot) {
            let selected_move = self.selected.read().and_then(|index| {
                self.choices
                    .read()
                    .get(index)
                    .map(|choice| choice.mv.ucgi.clone())
            });
            let mut choices = snapshot_choices(&snapshot);
            let removed = self.sim.peek().removed.clone();
            if !removed.is_empty() {
                choices.retain(|choice| !removed.contains(&choice.mv.ucgi));
                crate::selection::rank_again(&mut choices);
            }
            if let Some(peg) = &snapshot.peg {
                let mut sim = self.sim.write();
                sim.depth = peg.depth;
                sim.stage = peg.stage;
                sim.completed = peg.completed;
                sim.total = peg.total;
                sim.searched_out = peg.done;
                if sim.peg_working != peg.working {
                    sim.peg_working = peg.working.clone();
                }
            }
            if let Some(endgame) = &snapshot.endgame {
                let mut sim = self.sim.write();
                sim.depth = endgame.depth;
                sim.searched_out = endgame.status == "finished";
                sim.elapsed = endgame.elapsed;
            }
            // A continuation shows its run pooled with the sim it continues.
            let base = self.sim_base.read().clone();
            let (choices, iterations, seconds) = match base {
                Some(base) if self.sim.read().kind == AnalysisKind::Sim => (
                    crate::continuation::pool(&base.choices, choices),
                    base.iterations + snapshot.iterations,
                    base.seconds + snapshot.seconds,
                ),
                _ => (choices, snapshot.iterations, snapshot.seconds),
            };
            let selected = selected_move
                .and_then(|ucgi| choices.iter().position(|choice| choice.mv.ucgi == ucgi));
            self.choices.set(choices);
            self.selected.set(selected);
            let mut sim = self.sim.write();
            sim.iterations = iterations;
            sim.seconds = seconds;
            if snapshot.inference_seconds.is_some() {
                sim.inference_seconds = snapshot.inference_seconds;
            }
            sim.from_book = snapshot.from_book;
        }
        let name = self.sim.read().kind.english();
        let ended = match event {
            AnalysisEvent::Finished(_) => Some(format!("{name} finished")),
            AnalysisEvent::Stopped(Some(_)) => Some(format!("{name} stopped")),
            AnalysisEvent::Stopped(None) => Some(format!("{name} stopped before it had results")),
            AnalysisEvent::Failed(error) => {
                if *error == EngineError::Disconnected.to_string() {
                    // The engine restarts with the next request, and the
                    // game is in the record, so nothing is lost but this
                    // analysis.
                    self.report(tr!(
                        "The engine stopped. It restarts when you next use it; your game is intact."
                    ));
                } else {
                    self.report(error);
                }
                Some(format!("{name} failed"))
            }
            _ => None,
        };
        if let Some(ended) = ended {
            let mut sim = self.sim.write();
            sim.running = false;
            sim.ended = Some(ended);
        }
    }

    /// Whether a hidden tab pauses analysis: the setting, or by default on
    /// phones only (D28).
    pub fn pause_when_hidden(&self) -> bool {
        self.settings
            .read()
            .pause_when_hidden
            .unwrap_or(*self.phone.read())
    }

    /// Pauses a running analysis as the tab hides, to resume it on return.
    pub fn pause_for_hidden_tab(mut self) {
        let Some(sim) = self.running_status() else {
            return;
        };
        if !sim.paused {
            self.toggle_pause();
            self.paused_for_hidden.set(true);
        }
    }

    /// Resumes what a hidden tab paused.
    pub fn resume_after_hidden_tab(mut self) {
        if *self.paused_for_hidden.read() {
            self.paused_for_hidden.set(false);
            if self.running_status().is_some_and(|sim| sim.paused) {
                self.toggle_pause();
            }
        }
    }

    /// Pauses the running analysis in place, or resumes it.
    pub fn toggle_pause(mut self) {
        let Some(tab) = *self.running_tab.peek() else {
            return;
        };
        self.in_tab(tab, || {
            let paused = !self.sim.read().paused;
            if let Some(handle) = self.analysis.read().as_ref() {
                handle.set_paused(paused);
            } else {
                return;
            }
            let mut sim = self.sim.write();
            sim.paused = paused;
            sim.pause_settled = false;
        });
    }

    pub fn stop_analysis(mut self) {
        if let Some(handle) = self.analysis.read().as_ref() {
            handle.stop();
        }
        if self.analysis.read().is_some() {
            self.analysis.set(None);
            let tab = self.running_tab.take().unwrap_or(*self.analysis_tab.peek());
            self.in_tab(tab, || {
                {
                    let mut sim = self.sim.write();
                    sim.running = false;
                    sim.ended = Some(format!("{} stopped", sim.kind.english()));
                }
                // What it found so far is kept for the turn.
                if let Some(key) = self.analysis_key.take() {
                    self.save_analysis(key);
                }
            });
        }
    }

    /// A typed move as the engine reads it: `normalize_typed_move`, with
    /// the game's multi-character letters (Catalan's QU, NY and L·L)
    /// bracketed when typed without.
    /// Its tiles may use the keys for tiles a keyboard lacks (Catalan's Y
    /// for NY); its coordinates are read in the notation shown, H4 in
    /// French as 8D, and as they are (K is a column).
    pub fn read_typed_move(&self, typed: &str) -> String {
        let typed = normalize_typed_move(typed);
        let typed = self.notation().read_move(&typed);
        let Some(distribution) = self.distribution.peek().clone() else {
            return typed;
        };
        let mut words = typed.split_whitespace();
        match (words.next(), words.next(), words.next()) {
            (Some(first), Some(tiles), None) => {
                format!("{first} {}", distribution.read_typed_keys(tiles))
            }
            _ => distribution.read_typed(&typed),
        }
    }

    /// The move box's text, trimmed, with its coordinate read in the
    /// notation shown: standard, as the engine and `move_key` read it.
    pub fn typed_move_text(&self) -> String {
        self.notation().read_move(self.move_text.read().trim())
    }

    /// Puts the move typed or put on the board in the Moves list (Enter),
    /// and selects it: listing just it, at its rank among every move, when
    /// the list doesn't have it. With a sim shown, it is the sim's list, and
    /// a move it doesn't have is simmed with the others. Only Ctrl+Enter
    /// commits.
    pub fn add_typed_move(self) {
        let shown = self.move_text.read().trim().to_string();
        let typed = self.read_typed_move(&shown);
        if typed.is_empty() || !self.can_act() || self.engine_busy() {
            return;
        }
        let Some(move_key) = self
            .position()
            .and_then(|position| move_key(&position, &typed))
        else {
            self.report_about(
                crate::toasts::ToastTag::TypedMove,
                // i18n: {play} is the move as typed, as "8D QI".
                tr!("{play} isn't a move.", play = shown),
            );
            return;
        };
        if self.rack.read().is_empty() {
            self.report_about(
                crate::toasts::ToastTag::TypedMove,
                tr!("Cannot generate or add moves for an empty rack."),
            );
            return;
        }
        // The list shows, also where the History was in its place.
        self.select_tab(Tab::Engine);
        self.select_move(&move_key, &typed);
    }

    /// Whether a move typed goes to the sim's list: the Sim tab is the one
    /// shown, with a sim running or its results.
    pub(crate) fn typed_moves_are_simmed(&self) -> bool {
        *self.analysis_tab.peek() == EngineTab::Sim
            && !self.game_over_here()
            && (*self.running_tab.peek() == Some(EngineTab::Sim) || !self.choices.peek().is_empty())
    }

    /// Sims the plays of the sim shown again with `mv` among them, which it
    /// lists, last until it is simmed, and selects.
    fn add_to_sim(mut self, mv: Move) {
        let status = self.sim.peek().clone();
        let ucgi = mv.ucgi.clone();
        if status.named.is_empty() {
            let mut added = status.added;
            if !added.contains(&ucgi) {
                added.push(ucgi);
            }
            // Never the opening book, which has plays of its own.
            self.simulate_with(added.clone(), false);
            self.sim.write().added = added;
        } else {
            let mut named = status.named;
            if !named.contains(&ucgi) {
                named.push(ucgi);
            }
            self.simulate_only(named);
        }
        let listed_key = mv.key();
        let mut choices = self.choices.write();
        if !choices.iter().any(|choice| choice.mv.key() == listed_key) {
            let rank = choices.len() + 1;
            choices.push(Choice::unsimmed(mv, rank));
        }
    }

    /// Finds a move the list shown doesn't have among every move the rack
    /// has, lists it (Moves at its rank), and selects it.
    fn list_unlisted_move(mut self, move_key: MoveKey, text: String) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let at = *self.cursor.read();
        let rack = self.rack.read().clone();
        self.busy.set(true);
        spawn_forever(async move {
            let opts = GenOpts {
                rack: (!rack.is_empty()).then_some(rack.clone()),
                count: EVERY_MOVE,
            };
            let result = engine.generate_typed(&record, at, &opts, &text).await;
            self.busy.set(false);
            // The turn or rack changed meanwhile: the move is another's.
            if *self.cursor.peek() != at || *self.rack.peek() != rack {
                return;
            }
            let (moves, typed) = match result {
                Ok(reply) => reply,
                Err(error) => return self.report(error),
            };
            // A move the rack has is among every move; a phony isn't, and
            // ranks below the moves with more equity.
            if let Some(index) = moves.iter().position(|mv| mv.key() == move_key) {
                self.list_move(moves[index].clone(), index + 1, false, &text);
                return;
            }
            let typed = match typed {
                Ok(typed) => typed,
                Err(_) => {
                    self.report_about(
                        crate::toasts::ToastTag::TypedMove,
                        tr!(
                            "{play} isn't a move this rack can make.",
                            play = self.notation().move_text(&text)
                        ),
                    );
                    return;
                }
            };
            // A phony ranks below the moves with more equity; challenged
            // off, below the pass it acts as. Which it was is asked first.
            let rank = 1 + moves
                .iter()
                .filter(|mv| mv.equity > typed.mv.equity)
                .count();
            // A move the engine found no phony in lists at its rank.
            if typed.phonies.is_empty() {
                self.list_move(typed.mv, rank, false, &text);
                return;
            }
            let pass_index = moves.iter().position(|mv| mv.kind == MoveKind::Pass);
            let listing = PhonyListing {
                mv: typed.mv.clone(),
                rank,
                off_rank: pass_index.map_or(moves.len() + 1, |index| index + 2),
                pass: pass_index.map(|index| moves[index].clone()),
                typed: text.clone(),
            };
            let phony = PhonyCommit {
                ucgi: typed.mv.ucgi.clone(),
                text: typed.mv.text.clone(),
                words: typed.phonies,
                listing: Some(listing),
            };
            // Against MAGPIE, which challenges every phony, it comes off; one
            // MAGPIE decides about lists as any play, unmarked.
            if let Some(session) = self.session() {
                if session.hidden_phonies {
                    self.list_move(typed.mv, rank, false, &text);
                } else {
                    self.decide_phony(phony, true);
                }
                return;
            }
            // Asked once: listed again, it is as it was told.
            if self.is_phony(&phony.ucgi) {
                let challenged_off = self.is_challenged_off(&phony.ucgi);
                self.decide_phony(phony, challenged_off);
                return;
            }
            self.dialog.set(Some(Dialog::Phony(Box::new(phony))));
        });
    }

    /// Lists `mv` in the Moves tab at `rank`, or the sim shown, which sims
    /// it with its plays, and selects it. A move the
    /// ranking lacks (a phony) moves those at its rank and below down one.
    fn list_move(mut self, mv: Move, rank: usize, unranked: bool, typed: &str) {
        let listed_key = mv.key();
        if self.typed_moves_are_simmed() {
            let listed = |choice: &Choice| choice.mv.key() == listed_key;
            // Challenged off or not since it was simmed, it is simmed again.
            let stale = self.sim.peek().adjustments != self.sim_adjustments();
            if stale || !self.choices.peek().iter().any(listed) {
                self.add_to_sim(mv);
            }
            self.select_move(&listed_key, typed);
            return;
        }
        self.in_tab(EngineTab::Moves, || {
            let mut choices = self.choices.write();
            if choices.iter().any(|choice| choice.mv.key() == listed_key) {
                return;
            }
            if unranked {
                for choice in choices.iter_mut() {
                    if let Some(below) = choice.rank.as_mut().filter(|below| **below >= rank) {
                        *below += 1;
                    }
                }
            }
            choices.push(Choice::unsimmed(mv, rank));
            choices.sort_by_key(|choice| choice.rank.unwrap_or(usize::MAX));
        });
        if let Some(key) = self.analysis_key(crate::review::GENERATE_SLOT) {
            self.in_tab(EngineTab::Moves, || self.save_analysis(key));
        }
        self.select_move(&listed_key, typed);
    }

    /// Records what the Phony dialog was told of `phony`: whether it was
    /// challenged off. Then lists it in Moves (challenged off, as the pass
    /// it acts as: no score, and the pass's equity and leave), or commits
    /// it.
    pub fn decide_phony(mut self, phony: PhonyCommit, challenged_off: bool) {
        if let Some(key) = self.phony_key(&phony.ucgi) {
            self.phonies
                .write()
                .insert(key.clone(), phony.words.clone());
            if challenged_off {
                self.phony_off.write().insert(key);
            } else {
                self.phony_off.write().remove(&key);
            }
        }
        let Some(listing) = phony.listing else {
            self.commit_move_as(phony.ucgi, challenged_off);
            return;
        };
        if !challenged_off {
            self.list_move(listing.mv, listing.rank, true, &listing.typed);
            return;
        }
        let mut mv = listing.mv;
        mv.score = 0;
        if let Some(pass) = listing.pass {
            mv.equity = pass.equity;
            mv.leave = pass.leave;
        }
        self.list_move(mv, listing.off_rank, true, &listing.typed);
    }

    /// Where `phonies` keeps a move of the turn shown: the lexicon, the
    /// position and the move.
    pub(crate) fn phony_key(&self, ucgi: &str) -> Option<String> {
        let record = self.record.peek();
        let record = record.as_ref()?;
        let cgp = &record.positions.get(*self.cursor.peek())?.cgp;
        Some(format!("{}|{cgp}|{ucgi}", record.rules_key()))
    }

    /// Whether a move of the turn shown forms a phony, as typed.
    pub fn is_phony(&self, ucgi: &str) -> bool {
        let phonies = self.phonies.read();
        !phonies.is_empty()
            && self
                .phony_key(ucgi)
                .is_some_and(|key| phonies.contains_key(&key))
    }

    /// Whether a phony of the turn shown was challenged off: a candidate
    /// that acts as a pass whose tiles the opponent saw.
    pub fn is_challenged_off(&self, ucgi: &str) -> bool {
        let off = self.phony_off.read();
        !off.is_empty() && self.phony_key(ucgi).is_some_and(|key| off.contains(&key))
    }

    /// The phonies of the turn shown that were challenged off, in the
    /// engine's notation.
    pub fn challenged_off_plays(&self) -> Vec<String> {
        let off = self.phony_off.read();
        if off.is_empty() {
            return Vec::new();
        }
        let Some(prefix) = self.phony_key("") else {
            return Vec::new();
        };
        let mut plays: Vec<String> = off
            .iter()
            .filter_map(|key| key.strip_prefix(&prefix).map(str::to_string))
            .collect();
        plays.sort();
        plays
    }

    /// Selects the move in the Moves tab's list, or the sim's when one is
    /// shown, and scrolls to it.
    fn select_move(mut self, move_key: &MoveKey, text: &str) {
        if !self.typed_moves_are_simmed() {
            self.show_tab(EngineTab::Moves);
        }
        let index = self
            .choices
            .read()
            .iter()
            .position(|choice| choice.mv.key() == *move_key);
        let Some(index) = index else {
            self.list_unlisted_move(move_key.clone(), text.to_string());
            return;
        };
        self.clear_draft();
        self.move_text.set(String::new());
        self.put_right(crate::toasts::ToastTag::TypedMove);
        self.pick_only(index);
        spawn_forever(async move {
            // Once the list shows it: the play takes the keys, so Enter
            // again commits it.
            crate::platform::sleep_ms(50).await;
            // Where it is by then: a sim ranks its plays again as it runs.
            let Some(index) = *self.selected.peek() else {
                return;
            };
            document::eval(&format!(
                "{{ const row = document.getElementById('choice-{index}'); if (row) {{ row.focus({{preventScroll: true}}); row.scrollIntoView({{block: 'nearest'}}); }} }}"
            ));
        });
    }

    /// Commits the typed move, or else the selected choice.
    pub fn commit(mut self) {
        if self.engine().is_none() || self.record.read().is_none() {
            return;
        }
        let typed = self.move_text.read().trim().to_string();
        let mv = if typed.is_empty() {
            // Under the threats, the play they come after: they are the
            // opponent's.
            let play = self
                .play_before_threats()
                .or_else(|| self.selected_choice().map(|choice| choice.mv));
            match play {
                Some(mv) => mv.ucgi,
                None => {
                    self.report_about(
                        crate::toasts::ToastTag::TypedMove,
                        tr!("Type a move, or select one of the choices."),
                    );
                    return;
                }
            }
        } else {
            self.read_typed_move(&typed)
        };
        if typed.is_empty() || self.session().is_some() {
            self.commit_move(mv);
            return;
        }
        // A move typed: whether it forms a phony, which asks first.
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let at = *self.cursor.read();
        let rack = self.rack.read().clone();
        self.busy.set(true);
        spawn_forever(async move {
            let opts = GenOpts {
                rack: (!rack.is_empty()).then_some(rack),
                count: 1,
            };
            let checked = engine.generate_typed(&record, at, &opts, &mv).await;
            self.busy.set(false);
            if *self.cursor.peek() != at {
                return;
            }
            match checked {
                // A phony not listed yet asks whether it was challenged off.
                Ok((_, Ok(typed)))
                    if !typed.phonies.is_empty() && !self.is_phony(&typed.mv.ucgi) =>
                {
                    self.dialog.set(Some(Dialog::Phony(Box::new(PhonyCommit {
                        ucgi: typed.mv.ucgi,
                        text: typed.mv.text,
                        words: typed.phonies,
                        listing: None,
                    }))));
                }
                Ok((_, Ok(typed))) if !typed.phonies.is_empty() => {
                    self.commit_move(typed.mv.ucgi);
                }
                _ => self.commit_move(mv),
            }
        });
    }

    /// Commits the top choice, as the command line's `tcommit` (`t`) does:
    /// the first of the choices shown, as the last generate, sim or solve
    /// ranked them; with none, the best static play for the rack.
    /// Once the game is over there is nothing to commit.
    pub fn commit_top(self) {
        if !self.can_act() || self.engine_busy() || self.game_over_here() {
            return;
        }
        // The most thorough ranking there is, whatever tab is shown: the
        // endgame or PEG solve's, then the sim's, then the move list's.
        let top = [EngineTab::Solve, EngineTab::Sim, EngineTab::Moves]
            .into_iter()
            .find_map(|tab| top_choice(tab, &self.tab_choices(tab)));
        if let Some(mv) = top {
            self.commit_move(mv);
            return;
        }
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let rack = self.rack.read().clone();
        if rack.is_empty() {
            self.report(tr!("Cannot generate or add moves for an empty rack."));
            return;
        }
        let at = *self.cursor.read();
        let mut busy = self.busy;
        busy.set(true);
        spawn_forever(async move {
            let opts = GenOpts {
                rack: Some(rack),
                count: 1,
            };
            let best = engine.generate(&record, at, &opts).await;
            busy.set(false);
            match best {
                Ok(moves) => match moves.into_iter().next() {
                    Some(best) => self.commit_move(best.ucgi),
                    None => self.report(tr!("There is no play with this rack.")),
                },
                Err(error) => self.report(error),
            }
        });
    }

    /// Commits `mv` (the engine's notation, or as typed) at the cursor:
    /// in a game against MAGPIE as the human's move, else into the record,
    /// replacing any moves after it.
    /// A phony challenged off when it was listed (Dialog::Phony) commits
    /// as challenged off.
    pub fn commit_move(self, mv: String) {
        if self.session().is_some() {
            self.play_human_move(mv);
            return;
        }
        let challenged_off = self.is_challenged_off(&mv);
        self.commit_move_as(mv, challenged_off);
    }

    /// Commits `mv` as `commit_move` does, and with `challenged_off`, then
    /// challenges it off, as a phony.
    pub fn commit_move_as(mut self, mv: String, challenged_off: bool) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        self.stop_analysis();
        // Between a play and its challenge bonus, the move comes after the
        // bonus, which would go with the moves after the turn.
        let cursor = *self.cursor.read();
        let at = crate::bonus::commit_at(&record.events(), cursor);
        // A play challenged that stood: a bonus for each challenge, as it
        // was marked, or the one it has when it is committed again.
        let kept = self.recorded_bonus(&mv);
        let marks = self.take_commit_marks(&mv);
        let bonus = marks
            .map(|count| count * self.challenge_bonus_points())
            .or(kept)
            .filter(|_| !challenged_off)
            .filter(|points| *points > 0);
        let note = self.note_to_commit();
        let mut rack = self.rack.read().clone();
        // With the rack unknown, a typed placement records the tiles it puts
        // down as the rack, which the engine needs to hold them.
        if rack.is_empty() {
            if let Some(tiles) = self
                .position()
                .and_then(|position| typed_placement_tiles(&position, &mv))
            {
                rack = join_letters(&tiles);
            }
        }
        self.busy.set(true);
        spawn_forever(async move {
            let action = GameAction::Commit {
                at,
                rack,
                mv,
                note: String::new(),
            };
            let mut result = engine.apply(&record, &action).await;
            // Its note, apart, so that one the file can't hold doesn't keep
            // the move from being made.
            if let (Ok(update), false) = (&result, note.is_empty()) {
                let noted = GameAction::Note {
                    at: update.record.event_count(),
                    note,
                };
                result = match engine.apply(&update.record, &noted).await {
                    Ok(noted) => Ok(GameUpdate {
                        warning: update.warning.clone(),
                        ..noted
                    }),
                    Err(error) => {
                        self.report(tr!("The note wasn't saved: {error}", error));
                        result
                    }
                };
            }
            // A phony challenged off, right after it.
            if let (Ok(update), true) = (&result, challenged_off) {
                let challenge = GameAction::Challenge {
                    at: update.record.event_count(),
                    bonus: None,
                };
                result = match engine.apply(&update.record, &challenge).await {
                    Ok(challenged) => Ok(challenged),
                    Err(error) => {
                        self.report(tr!("The play wasn't challenged off: {error}", error));
                        result
                    }
                };
            }
            // A play challenged unsuccessfully: its bonus, right after it.
            if let (Ok(update), Some(points)) = (&result, bonus) {
                let challenge = GameAction::Challenge {
                    at: update.record.event_count(),
                    bonus: Some(points),
                };
                result = match engine.apply(&update.record, &challenge).await {
                    Ok(challenged) => Ok(challenged),
                    Err(error) => {
                        self.report(tr!("The challenge bonus wasn't added: {error}", error));
                        result
                    }
                };
            }
            // A play that went out ends the game: the pass the record waits
            // for, which counts the other rack.
            if let Ok(update) = &result {
                if update.record.played_out && !update.record.ended {
                    let end = GameAction::Commit {
                        at: update.record.event_count(),
                        rack: String::new(),
                        mv: "pass".to_string(),
                        note: String::new(),
                    };
                    result = match engine.apply(&update.record, &end).await {
                        Ok(ended) => Ok(ended),
                        Err(error) => {
                            self.report(tr!("The game wasn't ended: {error}", error));
                            result
                        }
                    };
                }
            }
            match result {
                Ok(update) => {
                    // A phony committed was asked about when it was typed
                    // (the Phony dialog): the engine's word about it isn't
                    // news.
                    let warning = without_phony_warnings(&update.warning);
                    if !warning.is_empty() {
                        self.warn(warning);
                    }
                    self.put_right(crate::toasts::ToastTag::TypedMove);
                    let end = update.record.event_count();
                    self.keep_turn_analysis(&update.record);
                    self.next_note.set(String::new());
                    self.set_record(update.record, end);
                    self.focus_rack_box();
                }
                Err(error) => self.report(error),
            }
            self.busy.set(false);
            // The next player's rack, drawn at random (Settings ▸ Game
            // setup), when the record has none for them.
            if self.settings.peek().random_rack_after_commit
                && self.rack.peek().is_empty()
                && self.recorded_rack().is_empty()
            {
                self.draw_rack_after_commit();
            }
        });
    }

    /// Renames a player of the game shown, and, outside a game against
    /// MAGPIE, the name new games give that seat.
    pub fn rename_player(mut self, player: usize, name: &str) {
        let name = name.trim();
        if name.is_empty() || player > 1 {
            return;
        }
        let Some(record) = self.record.read().clone() else {
            return;
        };
        if record.players[player] == name {
            return;
        }
        let other = &record.players[1 - player];
        if same_player_names(name, other) {
            self.report(tr!(
                "The other player is already {other}: the players need different names.",
                other
            ));
            return;
        }
        self.record
            .set(Some(with_player_name(record, player, name)));
        if self.session().is_none() {
            self.settings.write().players[player] = name.to_string();
        }
    }

    /// Swaps the players' names: each seat keeps its moves and racks under
    /// the other name. Not in a game against MAGPIE, whose seats are fixed.
    pub fn swap_player_names(mut self) {
        if self.session().is_some() {
            return;
        }
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let record = with_names_swapped(record);
        self.settings.write().players = record.players.clone();
        self.record.set(Some(record));
    }

    pub fn selected_choice(&self) -> Option<Choice> {
        let index = (*self.selected.read())?;
        self.choices.read().get(index).cloned()
    }

    /// The rack's letters in the order they are shown: as shuffled,
    /// sorted or dragged, else, for a rack new since, as the rack order
    /// setting sorts them.
    pub fn rack_letters(&self) -> Vec<String> {
        let letters = split_letters(&self.rack.read());
        let order = self.rack_order.read();
        if same_tiles(&letters, &order) {
            return order_letters(&letters, &order);
        }
        let settings = self.settings.read();
        sorted_letters(letters, settings.rack_sort, settings.rack_blanks_first)
    }

    /// Shuffles the rack's tiles.
    pub fn shuffle_rack(mut self) {
        self.held.set(Vec::new());
        let seed = next_seed(self.shuffle_seed);
        let letters = shuffle_letters(self.rack_letters(), seed);
        self.set_rack_order(letters);
    }

    /// Puts the rack's tiles in the rack order setting's order.
    pub fn sort_rack(self) {
        let letters = {
            let settings = self.settings.read();
            sorted_letters(
                self.rack_letters(),
                settings.rack_sort,
                settings.rack_blanks_first,
            )
        };
        self.set_rack_order(letters);
    }

    /// Moves the tile shown at `from` among the tiles still to play to
    /// before the one at `slot` (counted before the move), and returns its
    /// new index.
    pub fn move_rack_tile(self, from: usize, slot: usize) -> Option<usize> {
        // Counted among the tiles the rack shows, as the drag and the
        // arrows count them: a selected play's tiles are on the board.
        let mut letters = self.rack_shown();
        if from >= letters.len() || slot > letters.len() {
            return None;
        }
        let mut hidden = self.remaining_rack();
        for letter in &letters {
            if let Some(index) = hidden.iter().position(|each| each == letter) {
                hidden.remove(index);
            }
        }
        let letter = letters.remove(from);
        let to = if slot > from { slot - 1 } else { slot };
        // A picked tile moved stays picked where it goes, and one passed
        // over moves along with the tiles around it.
        let mut held = self.held;
        let moved: Vec<HeldTile> = self
            .held_tiles()
            .into_iter()
            .map(|mut tile| {
                if tile.index == from {
                    tile.index = to;
                } else if from < tile.index && tile.index <= to {
                    tile.index -= 1;
                } else if to <= tile.index && tile.index < from {
                    tile.index += 1;
                }
                tile
            })
            .collect();
        held.set(moved);
        letters.insert(to, letter);
        // The tiles on the board keep their places after the rest.
        let mut order = letters;
        order.extend(hidden);
        order.extend(self.draft.read().iter().map(DraftTile::rack_letter));
        self.set_rack_order(order);
        Some(to)
    }

    fn set_rack_order(mut self, order: Vec<String>) {
        self.rack_order.set(order);
        // The tiles put down from the rack come from tiles of their letters
        // in the new order: the last ones, where move_rack_tile puts them,
        // in the order they were put down.
        let letters = self.rack_letters();
        let places: Vec<Option<usize>> = {
            let draft = self.draft.read();
            let mut left = vec![true; letters.len()];
            let mut places = vec![None; draft.len()];
            for (tile_idx, tile) in draft.iter().enumerate().rev() {
                if tile.from.is_none() {
                    continue;
                }
                let used = tile.rack_letter();
                let place = (0..letters.len())
                    .rev()
                    .find(|&index| left[index] && letters[index] == used);
                if let Some(place) = place {
                    left[place] = false;
                }
                places[tile_idx] = place;
            }
            places
        };
        let changed = self
            .draft
            .read()
            .iter()
            .zip(&places)
            .any(|(tile, place)| tile.from.is_some() && tile.from != *place);
        if changed {
            for (tile, place) in self.draft.write().iter_mut().zip(places) {
                if tile.from.is_some() {
                    tile.from = place;
                }
            }
        }
    }
}

/// The order a rack's tiles are sorted into: alphabetical, or vowels or
/// consonants first, each alphabetical.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum RackSort {
    #[default]
    Alphabetical,
    VowelsFirst,
    ConsonantsFirst,
}

impl RackSort {
    pub const ALL: [RackSort; 3] = [
        RackSort::Alphabetical,
        RackSort::VowelsFirst,
        RackSort::ConsonantsFirst,
    ];

    pub fn value(self) -> &'static str {
        match self {
            RackSort::Alphabetical => "alphabetical",
            RackSort::VowelsFirst => "vowelsFirst",
            RackSort::ConsonantsFirst => "consonantsFirst",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            RackSort::Alphabetical => tr!("Alphabetical"),
            RackSort::VowelsFirst => tr!("Vowels, then consonants"),
            RackSort::ConsonantsFirst => tr!("Consonants, then vowels"),
        }
    }
}

/// Whether a tile is a vowel: A, E, I, O or U, accented or not.
fn is_vowel(letter: &str) -> bool {
    letter.chars().next().is_some_and(|first| {
        "AEIOUÀÁÂÄÈÉÊËÌÍÎÏÒÓÔÖÙÚÛÜ".contains(first.to_uppercase().next().unwrap_or(first))
    })
}

/// The letters sorted as `sort` says, blanks first or last, each group
/// alphabetical.
pub fn sorted_letters(mut letters: Vec<String>, sort: RackSort, blanks_first: bool) -> Vec<String> {
    letters.sort_by_key(|letter| {
        let blank = letter == "?";
        let group = match sort {
            RackSort::Alphabetical => 0,
            RackSort::VowelsFirst => u8::from(!is_vowel(letter)),
            RackSort::ConsonantsFirst => u8::from(is_vowel(letter)),
        };
        (blank != blanks_first, group, letter.clone())
    });
    letters
}

/// A leave in the engine's order, as its move lists write one: its tiles
/// in the distribution's order (the blank first), or with no
/// distribution, the blank first and the rest alphabetical.
pub fn leave_in_order(text: &str, distribution: Option<&Distribution>) -> String {
    let mut letters = split_letters(text);
    letters.sort_by_key(|letter| {
        let place = distribution
            .and_then(|distribution| {
                distribution
                    .letters
                    .iter()
                    .position(|entry| display_letter(&entry.letter) == letter.as_str())
            })
            .unwrap_or(usize::MAX);
        (letter != "?", place, letter.clone())
    });
    join_letters(&letters)
}

/// Whether two lists hold the same tiles, in any order.
fn same_tiles(first: &[String], second: &[String]) -> bool {
    let mut first = first.to_vec();
    let mut second = second.to_vec();
    first.sort();
    second.sort();
    first == second
}

/// The rack's letters in the order `order` gives: each of its letters the
/// rack holds, in turn, then the rack's others in the rack's own order.
/// The best play of `tab`'s ranking, for Ctrl+T: the first ranked play
/// the analysis has valued (a sim's simmed, a solve's solved; any of the
/// move list's).
fn top_choice(tab: EngineTab, choices: &[Choice]) -> Option<String> {
    choices
        .iter()
        .filter(|choice| choice.rank.is_some())
        .filter(|choice| match tab {
            EngineTab::Solve => choice.endgame.is_some() || choice.peg.is_some(),
            EngineTab::Sim => choice.win_pct.is_some(),
            _ => true,
        })
        .min_by_key(|choice| choice.rank)
        .map(|choice| choice.mv.ucgi.clone())
}

pub fn order_letters(rack: &[String], order: &[String]) -> Vec<String> {
    let mut rest = rack.to_vec();
    let mut letters = Vec::with_capacity(rack.len());
    for letter in order {
        if let Some(index) = rest.iter().position(|other| other == letter) {
            letters.push(rest.remove(index));
        }
    }
    letters.extend(rest);
    letters
}

/// The letters shuffled by a xorshift from `seed` (nonzero).
fn shuffle_letters(mut letters: Vec<String>, seed: u64) -> Vec<String> {
    let mut state = seed;
    for index in (1..letters.len()).rev() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        letters.swap(index, (state % (index as u64 + 1)) as usize);
    }
    letters
}

/// A typed move as the engine reads it: "exch ABC", "exchange ABC" and
/// "-ABC" are "ex ABC".
pub fn normalize_typed_move(typed: &str) -> String {
    // A minus and the tiles, as GCG writes an exchange and the TUI takes
    // it: -IUV, or - IUV.
    if let Some(tiles) = typed.trim().strip_prefix('-') {
        let tiles = tiles.trim();
        if !tiles.is_empty() && !tiles.contains(char::is_whitespace) {
            return format!("ex {tiles}");
        }
    }
    let mut words = typed.split_whitespace();
    match (words.next(), words.next(), words.next()) {
        (Some(first), Some(tiles), None)
            if ["ex", "exch", "exchange"].contains(&first.to_lowercase().as_str()) =>
        {
            format!("ex {tiles}")
        }
        _ => typed.to_string(),
    }
}

/// A fresh, nonzero value from a counter (no clock on the web's wasm32).
pub fn next_seed(mut counter: Signal<u64>) -> u64 {
    let next = counter
        .read()
        .wrapping_mul(6364136223846793005)
        .wrapping_add(1442695040888963407)
        | 1;
    counter.set(next);
    next
}

/// Whether two player names are the same to a GCG, or as good as: alike
/// but for case or spacing (`Bob Smith`, `bob_smith`). A game's players
/// need different names.
pub fn same_player_names(first: &str, second: &str) -> bool {
    let plain = |name: &str| {
        name.split_whitespace()
            .collect::<Vec<_>>()
            .join("_")
            .to_lowercase()
    };
    !plain(first).is_empty() && plain(first) == plain(second)
}

/// `record` with its players' names swapped: each seat keeps its moves,
/// under the other player's name and nickname.
pub fn with_names_swapped(mut record: GameRecord) -> GameRecord {
    let entry = |tag: &str| {
        record.gcg.lines().find_map(|line| {
            let rest = line.strip_prefix(tag)?.strip_prefix(' ')?;
            let (nickname, name) = rest.split_once(' ').unwrap_or((rest, ""));
            Some((nickname.to_string(), name.to_string()))
        })
    };
    let (Some(first), Some(second)) = (entry("#player1"), entry("#player2")) else {
        record.players.swap(0, 1);
        return record;
    };
    let line_for = |tag: &str, (nickname, name): &(String, String)| {
        if name.is_empty() {
            format!("{tag} {nickname}")
        } else {
            format!("{tag} {nickname} {name}")
        }
    };
    let first_prefix = format!(">{}:", first.0);
    let second_prefix = format!(">{}:", second.0);
    let mut gcg: Vec<String> = Vec::new();
    for line in record.gcg.lines() {
        let tag = line.split_whitespace().next();
        if tag == Some("#player1") {
            gcg.push(line_for("#player1", &second));
        } else if tag == Some("#player2") {
            gcg.push(line_for("#player2", &first));
        } else if let Some(rest) = line.strip_prefix(first_prefix.as_str()) {
            gcg.push(format!("{second_prefix}{rest}"));
        } else if let Some(rest) = line.strip_prefix(second_prefix.as_str()) {
            gcg.push(format!("{first_prefix}{rest}"));
        } else {
            gcg.push(line.to_string());
        }
    }
    let mut text = gcg.join("\n");
    if record.gcg.ends_with('\n') {
        text.push('\n');
    }
    record.gcg = text;
    record.players.swap(0, 1);
    record
}

/// `record` with player `player` (0 or 1) named `name`: in its GCG's
/// `#player` line, and in the nickname its moves are recorded under, which
/// is made from the name as a new game's is (unless the other player has
/// it).
pub fn with_player_name(mut record: GameRecord, player: usize, name: &str) -> GameRecord {
    let tag = format!("#player{}", player + 1);
    let other_tag = format!("#player{}", 2 - player);
    let nickname_of = |tag: &str| {
        record.gcg.lines().find_map(|line| {
            let mut words = line.split_whitespace();
            if words.next()? == tag {
                words.next().map(str::to_string)
            } else {
                None
            }
        })
    };
    let old = nickname_of(&tag);
    let other = nickname_of(&other_tag);
    let made: String = name
        .split_whitespace()
        .collect::<Vec<_>>()
        .join("_")
        .chars()
        .filter(|ch| ch.is_alphanumeric() || matches!(ch, '_' | '-' | '.'))
        .collect();
    let nickname = if made.is_empty() || Some(&made) == other.as_ref() {
        old.clone()
            .unwrap_or_else(|| format!("player{}", player + 1))
    } else {
        made
    };
    let old_prefix = old.as_ref().map(|old| format!(">{old}:"));
    let mut gcg: Vec<String> = Vec::new();
    for line in record.gcg.lines() {
        if line.split_whitespace().next() == Some(tag.as_str()) {
            gcg.push(format!("{tag} {nickname} {name}"));
        } else if let Some(rest) = old_prefix
            .as_ref()
            .and_then(|prefix| line.strip_prefix(prefix.as_str()))
        {
            gcg.push(format!(">{nickname}:{rest}"));
        } else {
            gcg.push(line.to_string());
        }
    }
    let mut text = gcg.join("\n");
    if record.gcg.ends_with('\n') {
        text.push('\n');
    }
    record.gcg = text;
    record.players[player] = name.to_string();
    record
}

#[cfg(test)]
mod tests {
    use super::*;

    /// MAGPIE's own choices are left to it, but for RLAMC in an untimed late
    /// sim where its search has it; the Simulation settings don't count.
    #[test]
    fn magpie_chooses_its_search_unless_told() {
        let mut settings = Settings {
            plies: 9,
            magpie_own_search: true,
            magpie_search: TurnSearch {
                method: SimPlan::MC_THEN_RLAMC,
                rlamc_bag: 11,
                ..TurnSearch::default()
            },
            ..Settings::default()
        };
        let options = settings.magpie_options(11, false);
        assert_eq!(options["pcrlamc"], "true");
        for name in ["pcinfer", "pcbelief", "pcbook"] {
            assert_eq!(options[name], "auto");
        }
        assert!(!options.contains_key("rlamc") && !options.contains_key("minplayiterations"));
        assert_eq!(settings.magpie_options(12, false)["pcrlamc"], "auto");
        assert_eq!(settings.magpie_options(11, true)["pcrlamc"], "auto");
        // Late sims keep their longer limit whatever the switch says.
        let late_seconds = settings.magpie_search.rlamc_seconds;
        for switch in [AutoSwitch::Auto, AutoSwitch::On, AutoSwitch::Off] {
            settings.magpie_rlamc = switch;
            let search = settings.magpie_turn_search();
            assert_eq!(search.seconds(AnalysisKind::Sim, 11), late_seconds);
        }
        // With RLAMC in every sim, every one takes that long.
        for (switch, seconds) in [
            (AutoSwitch::On, late_seconds),
            (AutoSwitch::Off, settings.magpie_search.sim_seconds),
        ] {
            settings.magpie_rlamc = switch;
            let search = settings.magpie_turn_search();
            assert_eq!(search.seconds(AnalysisKind::Sim, 40), seconds);
        }
        settings.magpie_infer = AutoSwitch::On;
        let options = settings.magpie_options(11, false);
        assert_eq!(options["pcrlamc"], "false");
        assert_eq!(options["pcinfer"], "true");
    }

    /// RLAMC throughout, which MAGPIE's own search could have, becomes the
    /// switch, and searches as it did.
    #[test]
    fn rlamc_throughout_becomes_a_switch() {
        let mut settings = Settings {
            version: 22,
            magpie_own_search: true,
            ..Settings::default()
        };
        settings.magpie_search.method = SimPlan::RLAMC;
        let before = settings.magpie_turn_search();
        let settings = settings.upgraded();
        assert_eq!(settings.magpie_search.method, SimPlan::MC_THEN_RLAMC);
        assert_eq!(settings.magpie_rlamc, AutoSwitch::On);
        assert_eq!(settings.magpie_turn_search(), before);
    }

    /// Version 24: the columns the Moves and Sim lists shared become each
    /// one's own, those hidden still hidden, and the Sim list loses the parts
    /// of the static equity.
    #[test]
    fn shared_columns_become_each_lists_own() {
        let old = r#"{"version": 23, "playColumns": {"rank": false, "pat": false},
            "rawEquityColumn": false, "showUtility": true, "showIterations": false,
            "pliesOnClick": true, "showMargins": true}"#;
        let settings = serde_json::from_str::<Settings>(old).unwrap().upgraded();
        let moves = PlayColumns {
            rank: false,
            pat: false,
            raw_equity: true,
            utility: true,
            iterations: false,
            ..PlayColumns::default()
        };
        assert_eq!(settings.moves_columns, moves);
        assert_eq!(
            settings.sim_columns,
            PlayColumns {
                leave_value: false,
                raw_equity: false,
                equity: false,
                ..moves
            }
        );
        assert!(!settings.plies_on_click && !settings.show_margins);
        // Settings that never changed them have the defaults, and a choice
        // made since stays through a save.
        let plain = serde_json::from_str::<Settings>(r#"{"version": 23}"#)
            .unwrap()
            .upgraded();
        assert_eq!(plain.moves_columns, PlayColumns::default());
        assert_eq!(plain.sim_columns, PlayColumns::sim_default());
        // Eq hidden in the Sim list, before version 28, was the sim's.
        let hidden = r#"{"version": 27, "simColumns": {"equity": false}}"#;
        let hidden = serde_json::from_str::<Settings>(hidden).unwrap().upgraded();
        assert!(!hidden.sim_columns.equity && !hidden.sim_columns.sim_equity);
        let mut chosen = Settings::default();
        chosen.sim_columns.pat = true;
        chosen.plies_on_click = true;
        chosen.show_margins = true;
        let saved = serde_json::to_string(&chosen).unwrap();
        let read = serde_json::from_str::<Settings>(&saved).unwrap().upgraded();
        assert_eq!(read, chosen);
    }

    #[test]
    fn a_committed_phonys_invalid_words_are_not_warned_of_again() {
        assert_eq!(
            without_phony_warnings("Invalid words formed by 8D QZ: QZ\n"),
            ""
        );
        assert_eq!(
            without_phony_warnings("Invalid words formed by 8D QZ: QZ\nThe bag is low\n"),
            "The bag is low"
        );
    }

    #[test]
    fn a_rack_sorts_as_the_setting_says() {
        let rack = |text: &str| split_letters(text);
        let sort = |text: &str, how: RackSort, blanks_first: bool| {
            sorted_letters(rack(text), how, blanks_first).concat()
        };
        assert_eq!(sort("?TEAROS", RackSort::Alphabetical, false), "AEORST?");
        assert_eq!(sort("?TEAROS", RackSort::Alphabetical, true), "?AEORST");
        assert_eq!(sort("?TEAROS", RackSort::VowelsFirst, false), "AEORST?");
        assert_eq!(sort("STRAIGHT", RackSort::VowelsFirst, false), "AIGHRSTT");
        assert_eq!(
            sort("STRAIGHT", RackSort::ConsonantsFirst, true),
            "GHRSTTAI"
        );
    }

    #[test]
    fn a_whole_rack_kept_reads_in_the_engines_order() {
        // With no distribution: the blank first, the rest alphabetical.
        assert_eq!(leave_in_order("TEQ?AEJ", None), "?AEEJQT");
        // A distribution's own order, multi-letter tiles bracketed: Ç after
        // C, L·L after L, NY after N.
        let distribution = Distribution {
            name: "catalan".into(),
            letters: ["?", "A", "C", "Ç", "L", "L·L", "N", "NY"]
                .into_iter()
                .map(|letter| magpie_client::types::DistributionLetter {
                    letter: letter.into(),
                    blank: String::new(),
                    count: 1,
                    score: 1,
                    vowel: false,
                })
                .collect(),
        };
        assert_eq!(
            leave_in_order("[NY]ÇN[L·L]?AL", Some(&distribution)),
            "?AÇL[L·L]N[NY]"
        );
    }

    #[test]
    fn an_exchange_reads_in_its_every_form() {
        for typed in [
            "ex IUV",
            "EXCH IUV",
            "exchange IUV",
            "-IUV",
            "- IUV",
            " -IUV ",
        ] {
            assert_eq!(normalize_typed_move(typed), "ex IUV", "{typed}");
        }
        // A minus alone, or before more than the tiles, is left as typed.
        assert_eq!(normalize_typed_move("-"), "-");
        assert_eq!(normalize_typed_move("- IUV X"), "- IUV X");
        assert_eq!(normalize_typed_move("8D RETAINS"), "8D RETAINS");
    }

    #[test]
    fn a_plays_placed_tiles_leave_out_those_played_through() {
        assert_eq!(placed_tile_count("8D RETAINS"), Some(7));
        assert_eq!(placed_tile_count("8D RE.AINS"), Some(6));
        assert_eq!(placed_tile_count("H4 (Q)I"), Some(1));
        assert_eq!(placed_tile_count("ex ABC"), None);
        assert_eq!(placed_tile_count("pass"), None);
    }

    #[test]
    fn rack_order_keeps_letters_and_appends_new_ones() {
        let letters = |text: &str| split_letters(text);
        // The order is kept; played tiles' places close up; new tiles go last.
        assert_eq!(
            order_letters(&letters("AEQRT?"), &letters("TQ?ERA")),
            letters("TQ?ERA")
        );
        assert_eq!(
            order_letters(&letters("ERTXYZ"), &letters("TQ?ERA")),
            letters("TERXYZ")
        );
        // Repeated letters count one by one.
        assert_eq!(
            order_letters(&letters("AAB"), &letters("ABA")),
            letters("ABA")
        );
        assert_eq!(
            order_letters(&letters("AAB"), &letters("A")),
            letters("AAB")
        );
        assert_eq!(shuffle_letters(letters("ABCDEFG"), 12345).len(), 7);
    }

    #[test]
    fn swapping_names_keeps_each_seat_its_moves() {
        let record = GameRecord {
            lexicon: "CSW24".into(),
            gcg: "#lexicon CSW24\n#player1 Josh Josh C\n#player2 Ann Ann B\n>Josh: AEINRST 8D ANESTRI +66 66\n>Ann: DEIQSTU E4 SQUITED +122 122\n".into(),
            players: ["Josh C".into(), "Ann B".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: Vec::new(),
        };
        let swapped = with_names_swapped(record.clone());
        assert_eq!(swapped.players, ["Ann B".to_string(), "Josh C".to_string()]);
        assert_eq!(
            swapped.gcg,
            "#lexicon CSW24\n#player1 Ann Ann B\n#player2 Josh Josh C\n>Ann: AEINRST 8D ANESTRI +66 66\n>Josh: DEIQSTU E4 SQUITED +122 122\n"
        );
        assert_eq!(with_names_swapped(swapped), record);
    }

    #[test]
    fn players_need_different_names() {
        assert!(same_player_names("Josh", "Josh"));
        assert!(same_player_names(" Bob  Smith", "bob_smith"));
        assert!(!same_player_names("Josh", "Ann"));
        assert!(!same_player_names("", ""));
    }

    #[test]
    fn the_window_is_titled_by_file_and_players() {
        let players = ["Ann".to_string(), "Bo".to_string()];
        assert_eq!(
            super::window_title(Some("game.gcg"), &players, false),
            "game.gcg - Ann vs. Bo"
        );
        assert_eq!(
            super::window_title(Some("game.gcg"), &players, true),
            "game.gcg - Ann vs. Bo*"
        );
        assert_eq!(super::window_title(None, &players, true), "Ann vs. Bo*");
    }

    #[test]
    fn plays_go_by_the_bags_stage() {
        let settings = Settings::default();
        assert_eq!(settings.plays_for(Some(86)), 100);
        assert_eq!(settings.plays_for(Some(50)), 100);
        assert_eq!(settings.plays_for(Some(49)), 300);
        assert_eq!(settings.plays_for(Some(0)), 300);
        assert_eq!(settings.plays_for(None), 100);
        // Stages in any order, sorted; the last always from an empty bag.
        let settings = Settings {
            play_stages: vec![
                PlayStage { bag: 10, plays: 50 },
                PlayStage {
                    bag: 60,
                    plays: 400,
                },
                PlayStage {
                    bag: 30,
                    plays: 200,
                },
            ],
            ..Default::default()
        };
        assert_eq!(settings.plays_for(Some(70)), 400);
        assert_eq!(settings.plays_for(Some(45)), 200);
        assert_eq!(settings.plays_for(Some(5)), 50);
        assert_eq!(settings.play_stages().last().unwrap().bag, 0);
        // A count of one's own, from before stages, holds at every stage.
        let old: Settings = serde_json::from_str(r#"{"version": 8, "numPlays": 40}"#).unwrap();
        let old = old.upgraded();
        assert_eq!((old.plays_for(Some(80)), old.plays_for(Some(3))), (40, 40));
        let old: Settings = serde_json::from_str(r#"{"version": 8, "numPlays": 300}"#).unwrap();
        assert_eq!(old.upgraded().plays_for(Some(3)), 300);
        // Version 11: the old default stages and Sim to step take the new.
        let old: Settings = serde_json::from_str(
            r#"{"version": 10, "playStages": [{"bag": 43, "plays": 300}, {"bag": 0, "plays": 100}], "simToIterations": 1000}"#,
        )
        .unwrap();
        let old = old.upgraded();
        assert_eq!(
            (old.play_stages, old.sim_to_iterations),
            (default_play_stages(), DEFAULT_SIM_TO)
        );
        // Version 12: stages the wrong way round take the default.
        for stages in [
            r#"[{"bag": 50, "plays": 300}, {"bag": 0, "plays": 100}]"#,
            r#"[{"bag": 50, "plays": 100}, {"bag": 0, "plays": 100}]"#,
        ] {
            let old: Settings =
                serde_json::from_str(&format!(r#"{{"version": 11, "playStages": {stages}}}"#))
                    .unwrap();
            let old = old.upgraded();
            assert_eq!(
                (old.plays_for(Some(80)), old.plays_for(Some(20))),
                (100, 300)
            );
        }
        let chosen: Settings = serde_json::from_str(
            r#"{"version": 10, "playStages": [{"bag": 0, "plays": 40}], "simToIterations": 500}"#,
        )
        .unwrap();
        let chosen = chosen.upgraded();
        assert_eq!(
            (chosen.play_stages[0].plays, chosen.sim_to_iterations),
            (40, 500)
        );
    }

    #[test]
    fn a_panels_text_steps_through_its_sizes() {
        use crate::layout::PanelId;
        let mut settings = Settings::default();
        settings.step_panel_text(PanelId::Notes, 1);
        assert_eq!(settings.notes_text_size, 110);
        settings.step_panel_text(PanelId::Board, 1);
        assert_eq!(settings.tile_text_size, 110);
        settings.step_panel_text(PanelId::Unseen, 1);
        assert_eq!(settings.unseen_text_size, 120);
        // The rack's panel sizes the rack, its field and its buttons.
        settings.step_panel_text(PanelId::Rack, -1);
        assert_eq!((settings.rack_size, settings.tile_text_size), (90, 110));
        for _ in 0..20 {
            settings.step_panel_text(PanelId::Scores, -1);
        }
        assert_eq!(settings.scores_text_size, PANEL_TEXT_SIZES.0);
        settings.step_panel_text(PanelId::Scores, 0);
        assert_eq!(settings.scores_text_size, 100);
    }

    #[test]
    fn settings_saved_with_rack_info_tables_on_still_load() {
        // Earlier versions saved the setting MAGPIE dropped with its rack
        // info tables; the rest of what they saved loads as it was.
        let old: Settings = serde_json::from_str(
            r#"{"rackInfoTable": true, "numPlays": 40, "openingBook": false}"#,
        )
        .unwrap();
        assert_eq!((old.num_plays, old.opening_book), (40, false));
        let saved = serde_json::to_string(&old).unwrap();
        assert!(!saved.contains("rackInfoTable"));
    }

    #[test]
    fn older_settings_take_new_defaults_unless_changed() {
        let old: Settings = serde_json::from_str(r#"{"numPlays": 15}"#).unwrap();
        assert_eq!(old.version, 0);
        let upgraded = old.upgraded();
        assert_eq!(
            (upgraded.num_plays, upgraded.version),
            (300, SETTINGS_VERSION)
        );
        let chosen: Settings = serde_json::from_str(r#"{"numPlays": 40}"#).unwrap();
        assert_eq!(chosen.upgraded().num_plays, 40);
        // Version 2: the PEG solver's old 60-second default becomes no limit.
        // Version 14: the unseen tiles' and the note's sizes go.
        let mut split = Settings {
            version: 13,
            ..Default::default()
        };
        split.layout.columns[2].slots[0].size = Some(447.0);
        split.layout.columns[2].slots[1].size = Some(422.0);
        let split = split.upgraded();
        assert_eq!(split.layout.columns[2].slots[0].size, None);
        assert_eq!(split.layout.columns[2].slots[1].size, None);
        let peg: Settings = serde_json::from_str(r#"{"version": 1, "pegSeconds": 60}"#).unwrap();
        assert_eq!(peg.upgraded().peg_seconds, 0);
        let peg: Settings = serde_json::from_str(r#"{"version": 1, "pegSeconds": 30}"#).unwrap();
        assert_eq!(peg.upgraded().peg_seconds, 30);
        // Version 25: the unseen tiles' font goes from the tiles' own to
        // sans serif; another chosen stays.
        use crate::appearance::UnseenFont;
        for (old, new) in [("tile", UnseenFont::Sans), ("serif", UnseenFont::Serif)] {
            let text = format!(r#"{{"version": 24, "unseenFont": "{old}"}}"#);
            let font: Settings = serde_json::from_str(&text).unwrap();
            assert_eq!(font.upgraded().unseen_font, new);
        }
        let chosen: Settings =
            serde_json::from_str(r#"{"version": 25, "unseenFont": "tile"}"#).unwrap();
        assert_eq!(chosen.upgraded().unseen_font, UnseenFont::Tile);
        // Version 21: the tabs share a box, where the window's size placed
        // them apart; a layout chosen since stays.
        let apart = |version: u32| -> Settings {
            let column = |panels: &[&str]| {
                let slots: Vec<_> = panels
                    .iter()
                    .map(|panel| serde_json::json!({"panels": [panel]}))
                    .collect();
                serde_json::json!({"size": 300.0, "slots": slots})
            };
            let columns = [
                column(&["scores", "history"]),
                column(&["engine"]),
                column(&["board", "rack"]),
                column(&["unseen", "notes"]),
            ];
            serde_json::from_value(serde_json::json!({
                "version": version,
                "layout": {"columns": columns, "fit": true, "hidden": []},
            }))
            .unwrap()
        };
        let combined = crate::layout::Layout::default();
        assert_ne!(apart(20).layout, combined);
        assert_eq!(apart(20).upgraded().layout, combined);
        assert_eq!(apart(SETTINGS_VERSION).upgraded().layout, apart(20).layout);
        // And a sim's least iterations a play follow the engine's, but for
        // ones chosen.
        let least = |json: &str| {
            let settings = serde_json::from_str::<Settings>(json).unwrap().upgraded();
            (settings.sim_min_iterations, settings.rlamc_min_iterations)
        };
        let old = r#"{"version": 20, "simMinIterations": 500, "rlamcMinIterations": 50}"#;
        assert_eq!(least(old), (1, 1));
        let chosen = r#"{"version": 20, "simMinIterations": 200, "rlamcMinIterations": 10}"#;
        assert_eq!(least(chosen), (200, 10));
        // Version 3: endgames 8 moves deep, not 25.
        let endgame: Settings =
            serde_json::from_str(r#"{"version": 2, "endgamePlies": 25}"#).unwrap();
        assert_eq!(endgame.upgraded().endgame_plies, 8);
        let endgame: Settings =
            serde_json::from_str(r#"{"version": 2, "endgamePlies": 12}"#).unwrap();
        assert_eq!(endgame.upgraded().endgame_plies, 12);
        // Version 4: flat tiles, not raised.
        let tiles: Settings =
            serde_json::from_str(r#"{"version": 3, "tileStyle": "raised"}"#).unwrap();
        assert_eq!(
            tiles.upgraded().tile_style,
            crate::appearance::TileStyle::Flat
        );
        let tiles: Settings =
            serde_json::from_str(r#"{"version": 4, "tileStyle": "raised"}"#).unwrap();
        assert_eq!(
            tiles.upgraded().tile_style,
            crate::appearance::TileStyle::Raised
        );
        // Version 5: column spacing 8 px, not 12.
        let spacing: Settings =
            serde_json::from_str(r#"{"version": 4, "columnSpacing": 12}"#).unwrap();
        assert_eq!(spacing.upgraded().column_spacing, 8);
        // Version 6: blanks in a thin circle, not color only (and version
        // 10 makes that an inset square); the old square and circle are the
        // inset square and thin circle.
        use crate::appearance::BlankMark;
        let blanks: Settings =
            serde_json::from_str(r#"{"version": 5, "blankMark": "none"}"#).unwrap();
        assert_eq!(blanks.upgraded().blank_mark, BlankMark::InsetSquare);
        // Version 10: blanks in an inset square, not a thin circle; other
        // marks stay.
        let blanks: Settings =
            serde_json::from_str(r#"{"version": 9, "blankMark": "thinCircle"}"#).unwrap();
        assert_eq!(blanks.upgraded().blank_mark, BlankMark::InsetSquare);
        let blanks: Settings =
            serde_json::from_str(r#"{"version": 9, "blankMark": "tintedDisc"}"#).unwrap();
        assert_eq!(blanks.upgraded().blank_mark, BlankMark::TintedDisc);
        let blanks: Settings =
            serde_json::from_str(r#"{"version": 6, "blankMark": "none"}"#).unwrap();
        assert_eq!(blanks.upgraded().blank_mark, BlankMark::ColorOnly);
        let blanks: Settings =
            serde_json::from_str(r#"{"version": 5, "blankMark": "box"}"#).unwrap();
        assert_eq!(blanks.upgraded().blank_mark, BlankMark::InsetSquare);
        // Version 7: Analyze game's pre-endgames 600 s and endgames 300 s,
        // where they were the old defaults; times of one's own stay.
        let times: Settings = serde_json::from_str(
            r#"{"version": 6, "analysisPegSeconds": 60, "analysisEndgameSeconds": 30}"#,
        )
        .unwrap();
        let times = times.upgraded();
        assert_eq!(
            (times.analysis_peg_seconds, times.analysis_endgame_seconds),
            (600, 300)
        );
        assert_eq!(times.analysis_rlamc_seconds, 180);
        // Version 13: RLAMC sims 180 s, where they were 120.
        let rlamc: Settings =
            serde_json::from_str(r#"{"version": 12, "analysisRlamcSeconds": 120}"#).unwrap();
        assert_eq!(rlamc.upgraded().analysis_rlamc_seconds, 180);
        let rlamc: Settings =
            serde_json::from_str(r#"{"version": 12, "analysisRlamcSeconds": 150}"#).unwrap();
        assert_eq!(rlamc.upgraded().analysis_rlamc_seconds, 150);
        let times: Settings = serde_json::from_str(
            r#"{"version": 6, "analysisPegSeconds": 90, "analysisEndgameSeconds": 0}"#,
        )
        .unwrap();
        let times = times.upgraded();
        assert_eq!(
            (times.analysis_peg_seconds, times.analysis_endgame_seconds),
            (90, 0)
        );
        // Version 8: Analyze game's PEG with up to 2 tiles in the bag, not 1.
        let peg: Settings =
            serde_json::from_str(r#"{"version": 7, "analysisPegMaxBag": 1}"#).unwrap();
        assert_eq!(peg.upgraded().analysis_peg_max_bag, 2);
        let peg: Settings =
            serde_json::from_str(r#"{"version": 7, "analysisPegMaxBag": 0}"#).unwrap();
        assert_eq!(peg.upgraded().analysis_peg_max_bag, 0);
        // Version 20: word maps build by themselves (off on a phone), and
        // the browser uses them but on a phone; desktop is neither.
        let wordmaps: Settings =
            serde_json::from_str(r#"{"version": 19, "webWordmaps": false}"#).unwrap();
        let wordmaps = wordmaps.upgraded();
        assert!(wordmaps.build_wordmaps);
        assert!(!wordmaps.web_wordmaps);
        // Version 26: a small bag has 11 tiles or fewer, not 14.
        let bags = |bag: u32| {
            let saved = format!(
                r#"{{"version": 25, "simRlamcBag": {bag}, "magpieSearch": {{"rlamcBag": {bag}}}}}"#
            );
            let settings: Settings = serde_json::from_str(&saved).unwrap();
            let settings = settings.upgraded();
            (settings.sim_rlamc_bag, settings.magpie_search.rlamc_bag)
        };
        assert_eq!(bags(14), (11, 11));
        assert_eq!(bags(20), (20, 20));
        let current: Settings =
            serde_json::from_str(&serde_json::to_string(&Settings::default()).unwrap()).unwrap();
        assert_eq!(current.version, SETTINGS_VERSION);
        assert_eq!(current.upgraded().num_plays, 300);
    }

    #[test]
    fn the_belief_network_is_on_until_turned_off_and_sent_to_infer_and_sims() {
        let mut settings = Settings::default();
        assert!(settings.infer_belief);
        for kind in [AnalysisKind::Infer, AnalysisKind::Sim] {
            let options = settings.engine_options(kind);
            assert_eq!(options.get("ibelief").map(String::as_str), Some("auto"));
        }
        // Not for a solve, which doesn't infer.
        assert!(!settings
            .engine_options(AnalysisKind::Peg)
            .contains_key("ibelief"));
        settings.infer_belief = false;
        let options = settings.engine_options(AnalysisKind::Infer);
        assert_eq!(options.get("ibelief").map(String::as_str), Some("false"));
        // Saved, and read back; settings from before it was on by default
        // turn it on.
        let saved: Settings =
            serde_json::from_str(&serde_json::to_string(&settings).unwrap()).unwrap();
        assert!(!saved.upgraded().infer_belief);
        let older: Settings =
            serde_json::from_str(r#"{"version": 20, "inferBelief": false}"#).unwrap();
        assert!(older.upgraded().infer_belief);
    }

    #[test]
    fn a_sim_cycles_the_bag_unless_told_not_to() {
        let mut settings = Settings::default();
        let options = settings.engine_options(AnalysisKind::Sim);
        assert_eq!(options.get("sbagcycle").map(String::as_str), Some("true"));
        settings.sim_bag_cycle = false;
        let options = settings.engine_options(AnalysisKind::Sim);
        assert_eq!(options.get("sbagcycle").map(String::as_str), Some("false"));
    }

    #[test]
    fn rlamc_sends_a_value_per_level_searched() {
        let mut settings = Settings::default();
        let off = settings.engine_options(AnalysisKind::Sim);
        assert_eq!(off.get("rlamc").map(String::as_str), Some("false"));
        assert!(!off.contains_key("rlamcplies"));
        assert_eq!(off.get("minplayiterations").map(String::as_str), Some("1"));
        settings.sim_rlamc = true;
        settings.rlamc_depth = 2;
        settings.rlamc_levels[1].plies = 0;
        settings.rlamc_levels[1].top_k = true;
        settings.rlamc_levels[2].plies = 3;
        let on = settings.engine_options(AnalysisKind::Sim);
        let option = |name: &str| on.get(name).map(String::as_str);
        assert_eq!(option("rlamc"), Some("true"));
        assert_eq!(option("rlamcdepth"), Some("2"));
        assert_eq!(option("rlamcplies"), Some("1,0"));
        assert_eq!(option("rlamcsearch"), Some("lamc,topk"));
        assert_eq!(option("rlamcpeg"), Some("true"));
        assert_eq!(option("minplayiterations"), Some("1"));
        // Settings saved before RLAMC had any take its defaults.
        let older: Settings = serde_json::from_str(r#"{"numPlays": 40}"#).unwrap();
        assert!(!older.sim_rlamc);
        assert_eq!(older.rlamc_levels[0], RlamcLevel::default());
    }

    #[test]
    fn magpie_searches_as_analyze_game_does_unless_told_otherwise() {
        use crate::game_analysis::{search_request, TurnSearchOf};
        let mut settings = Settings::default();
        assert_eq!(settings.magpie_turn_search(), settings.analysis_search());
        let search = settings.magpie_turn_search();
        assert_eq!(search.kind(0), AnalysisKind::Endgame);
        assert_eq!(search.kind(2), AnalysisKind::Peg);
        assert_eq!(search.kind(3), AnalysisKind::Sim);
        // RLAMC late in the game, with its own time.
        assert_eq!(
            search.seconds(AnalysisKind::Sim, 40),
            settings.review_seconds
        );
        assert_eq!(
            search.seconds(AnalysisKind::Sim, 10),
            settings.analysis_rlamc_seconds
        );
        let turn = |kind, bag| TurnSearchOf {
            kind,
            bag,
            inferable: true,
            rack: Some("AEINRST".into()),
            played: None,
            adjustments: Vec::new(),
            seed: 1,
        };
        // Its sims infer the opponent's rack, as the Simulation settings
        // say, and use RLAMC once the bag is small.
        let AnalysisRequest::Sim(early) =
            search_request(&settings, &search, turn(AnalysisKind::Sim, 40))
        else {
            panic!("a sim");
        };
        assert_eq!(early.inference, Some(true));
        assert_eq!(early.plies, settings.plies);
        assert_eq!(
            early.options.get("rlamc").map(String::as_str),
            Some("false")
        );
        assert_eq!(early.options.get("lamc").map(String::as_str), Some("false"));
        let AnalysisRequest::Sim(late) =
            search_request(&settings, &search, turn(AnalysisKind::Sim, 10))
        else {
            panic!("a sim");
        };
        assert_eq!(late.options.get("rlamc").map(String::as_str), Some("true"));
        assert_eq!(late.options.get("lamc").map(String::as_str), Some("true"));
        // Its own settings, once chosen.
        settings.magpie_own_search = true;
        settings.magpie_search.method = SimPlan::MC;
        settings.magpie_search.peg_max_bag = 0;
        let own = settings.magpie_turn_search();
        assert_eq!(own.kind(2), AnalysisKind::Sim);
        assert_eq!(own.seconds(AnalysisKind::Sim, 10), own.sim_seconds);
    }

    /// With a sim shown, a move typed is found and selected in its list, or
    /// goes to it; with none, it goes to the Moves tab's.
    #[test]
    fn a_move_typed_goes_to_the_sim_shown() {
        use crate::tabs::EngineTab;
        crate::score_edit::tests::with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.rack.set("AET".into());
            let play = |text: &str, tiles: [&str; 2]| {
                let mut play = crate::annotation::tests::sim_play(text, 4, 0.5, 4.0, 1);
                play.mv.tiles = tiles.map(String::from).to_vec();
                play
            };
            state.analysis_tab.set(EngineTab::Sim);
            assert!(!state.typed_moves_are_simmed());
            state
                .choices
                .set(vec![play("8H TA", ["T", "A"]), play("8H AT", ["A", "T"])]);
            assert!(state.typed_moves_are_simmed());
            let key = state.choices.read()[1].mv.key();
            state.select_move(&key, "8H AT");
            assert_eq!(*state.analysis_tab.read(), EngineTab::Sim);
            assert_eq!(*state.selected.read(), Some(1));
            // One it lacks joins it, selected, and stays with it.
            let et = play("8H ET", ["E", "T"]).mv;
            state.list_move(et.clone(), 9, false, "8H ET");
            assert_eq!(*state.analysis_tab.read(), EngineTab::Sim);
            assert_eq!(*state.selected.read(), Some(2));
            assert_eq!(state.choices.read()[2].rollouts, 0);
            assert_eq!(state.sim.read().added, std::slice::from_ref(&et.ucgi));
            // From Moves, the list there takes it.
            state.show_tab(EngineTab::Moves);
            assert!(!state.typed_moves_are_simmed());
            state.list_move(et, 9, false, "8H ET");
            assert_eq!(*state.analysis_tab.read(), EngineTab::Moves);
            assert_eq!(state.choices.read().len(), 1);
        });
    }

    #[test]
    fn a_sims_method_goes_by_the_bag() {
        let mut settings = Settings::default();
        let sent = |settings: &Settings, bag| {
            let options = settings.for_sim(bag).engine_options(AnalysisKind::Sim);
            (options["lamc"].clone(), options["rlamc"].clone())
        };
        let on_off = |lamc: bool, rlamc: bool| (lamc.to_string(), rlamc.to_string());
        assert_eq!(sent(&settings, Some(5)), on_off(false, false));
        settings.sim_method = SimPlan::throughout(SimMethod::Lamc);
        assert_eq!(sent(&settings, Some(5)), on_off(true, false));
        settings.sim_method = SimPlan::RLAMC;
        assert_eq!(sent(&settings, None), on_off(true, true));
        // Plays named are simmed as they are: no search for others.
        let named = settings.for_sim(None).sim_plays_options();
        assert_eq!(named["lamc"], "false");
        assert_eq!(named["rlamc"], "true");
        settings.sim_rlamc_bag = 14;
        settings.sim_method = SimPlan::MC_THEN_RLAMC;
        assert_eq!(sent(&settings, Some(14)), on_off(true, true));
        assert_eq!(sent(&settings, Some(15)), on_off(false, false));
        assert_eq!(sent(&settings, None), on_off(false, false));
        settings.sim_method = SimPlan::MC_THEN_RLAMC.with_lamc();
        assert_eq!(sent(&settings, Some(15)), on_off(true, false));
        // What each sim uses isn't saved, only the choice.
        let saved = serde_json::to_string(&settings.for_sim(Some(5))).unwrap();
        assert!(saved.contains("\"simMethod\":\"lamcThenRlamc\""));
        assert!(!saved.contains("\"simRlamc\"") && !saved.contains("\"simLamc\""));
    }

    #[test]
    fn a_method_picked_lasts_until_the_settings_give_another() {
        let mut settings = Settings {
            sim_method: SimPlan::MC_THEN_RLAMC,
            sim_rlamc_bag: 14,
            ..Settings::default()
        };
        settings.pick_sim_method(Some(50), SimMethod::Lamc);
        assert_eq!(settings.sim_method_at(Some(50)), SimMethod::Lamc);
        assert_eq!(settings.sim_method_at(Some(15)), SimMethod::Lamc);
        assert!(settings.for_sim(Some(15)).sim_lamc);
        assert!(!settings.sim_method_pick_over(Some(15)));
        // Few tiles left: the settings' method for that takes its place.
        assert_eq!(settings.sim_method_at(Some(14)), SimMethod::Rlamc);
        assert!(settings.sim_method_pick_over(Some(14)));
        // It can be changed there too.
        settings.pick_sim_method(Some(14), SimMethod::Mc);
        assert_eq!(settings.sim_method_at(Some(3)), SimMethod::Mc);
        // Back to the settings' own.
        settings.pick_sim_method(Some(14), SimMethod::Rlamc);
        assert_eq!(settings.sim_method_picked, None);
        // Another default counts at once.
        settings.pick_sim_method(Some(50), SimMethod::Rlamc);
        settings.sim_method.early = SimMethod::Lamc;
        assert_eq!(settings.sim_method_at(Some(50)), SimMethod::Lamc);
        // The settings saved are the settings' own.
        let saved = serde_json::to_string(&settings).unwrap();
        assert!(!saved.contains("simMethodPicked"));
    }

    #[test]
    fn older_settings_keep_when_they_used_lamc_and_rlamc() {
        let methods = |json: &str| {
            let settings = serde_json::from_str::<Settings>(json).unwrap().upgraded();
            assert!(!settings.sim_lamc && !settings.sim_rlamc);
            (
                settings.sim_method,
                settings.analysis_method,
                settings.magpie_search.method,
            )
        };
        // RLAMC when it was a switch: on, it is on always.
        let switch = methods(r#"{"version": 14, "simRlamc": true}"#);
        assert_eq!(switch.0, SimPlan::RLAMC);
        // Then off, late in the game or always, with LAMC every sim's.
        let plain = r#"{"version": 21, "simRlamcWhen": "late", "analysisRlamc": "always", "magpieSearch": {"rlamc": "off"}}"#;
        assert_eq!(
            methods(plain),
            (SimPlan::MC_THEN_RLAMC, SimPlan::RLAMC, SimPlan::MC)
        );
        let lamc = plain.replace("21,", "21, \"simLamc\": true,");
        assert_eq!(
            methods(&lamc),
            (
                SimPlan::MC_THEN_RLAMC.with_lamc(),
                SimPlan::RLAMC,
                SimPlan::throughout(SimMethod::Lamc)
            )
        );
        assert_eq!(
            methods(r#"{"version": 21}"#),
            (SimPlan::MC, SimPlan::MC_THEN_RLAMC, SimPlan::MC)
        );
    }

    #[test]
    fn renaming_a_player_renames_their_moves_too() {
        let record = GameRecord {
            lexicon: "CSW24".into(),
            gcg: "#lexicon CSW24\n#player1 Player_1 Player 1\n#player2 Player_2 Player 2\n>Player_1: AEINRST 8D ANESTRI +66 66\n>Player_2: DEIQSTU E4 SQUITED +122 122\n".into(),
            players: ["Player 1".into(), "Player 2".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: Vec::new(),
        };
        let renamed = with_player_name(record.clone(), 0, "Ann Lee");
        assert_eq!(
            renamed.players,
            ["Ann Lee".to_string(), "Player 2".to_string()]
        );
        assert_eq!(
            renamed.gcg,
            "#lexicon CSW24\n#player1 Ann_Lee Ann Lee\n#player2 Player_2 Player 2\n>Ann_Lee: AEINRST 8D ANESTRI +66 66\n>Player_2: DEIQSTU E4 SQUITED +122 122\n"
        );
        // The other player's nickname stays theirs.
        let clash = with_player_name(record, 1, "Player 1");
        assert!(clash.gcg.contains("#player2 Player_2 Player 1\n>"));
        assert!(clash.gcg.contains(">Player_2: DEIQSTU"));
    }
}
