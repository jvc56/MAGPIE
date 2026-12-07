use crate::moves::Move;
use serde::{Deserialize, Serialize};

/// Simulation settings.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SimParams {
    pub plies: u32,
    /// Stop after this many iterations; 0 for no limit.
    pub iterations: u64,
    /// Stop after this many seconds; 0 for no limit.
    pub seconds: u64,
    /// How many candidate moves to simulate.
    pub num_plays: u32,
    pub seed: u64,
    /// The rack to simulate for; `None` uses the record's.
    pub rack: Option<String>,
    /// Whether to infer the opponent's leave first; `None` uses the
    /// engine's setting. The computer's moves don't infer (D47).
    #[serde(default)]
    pub inference: Option<bool>,
    /// The move played here, in review: kept a candidate to the end.
    #[serde(default)]
    pub played: Option<String>,
    /// The candidates to simulate (engine notation); empty: the best
    /// `num_plays` by static equity.
    #[serde(default)]
    pub moves: Vec<String>,
    /// Moves added to the candidates and never pruned.
    #[serde(default)]
    pub keep: Vec<String>,
    /// Whether `seconds` counts the inference before the sim, which then
    /// gets what is left, and at least a moment (D42, D47).
    #[serde(default)]
    pub time_limit_includes_inference: bool,
}

impl Default for SimParams {
    fn default() -> Self {
        SimParams {
            plies: 2,
            iterations: 0,
            seconds: 0,
            num_plays: 15,
            seed: 0,
            rack: None,
            inference: None,
            played: None,
            moves: Vec::new(),
            keep: Vec::new(),
            time_limit_includes_inference: false,
        }
    }
}

/// Endgame settings: an exact search of a position with the bag empty.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EndgameParams {
    /// The search depth, in moves (at most 25).
    pub plies: u32,
    /// How many of the best lines to report.
    pub lines: u32,
    /// Stop after this many seconds; 0 for no limit.
    pub seconds: u64,
    /// The rack of the player to move; `None` uses the record's.
    pub rack: Option<String>,
    /// The move played here, in review: the solve values it too.
    #[serde(default)]
    pub played: Option<String>,
}

impl Default for EndgameParams {
    fn default() -> Self {
        EndgameParams {
            plies: 25,
            lines: 5,
            seconds: 0,
            rack: None,
            played: None,
        }
    }
}

/// Pre-endgame settings: a solve over every order the last few tiles in the
/// bag (1 to 4) can be drawn in.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegParams {
    /// Stop after this many seconds, which solves in stages that deepen as
    /// time allows; 0 solves completely, which can take minutes.
    pub seconds: u64,
    /// The rack of the player to move; `None` uses the record's.
    pub rack: Option<String>,
    /// The move played here, in review: kept through every stage.
    #[serde(default)]
    pub played: Option<String>,
    /// Whether to keep each move's draw outcomes, and the checkpoint a
    /// resumed solve needs; `None` keeps them. MAGPIE's own moves don't.
    #[serde(default)]
    pub outcomes: Option<bool>,
    /// Carry on from the last solve's checkpoint, with its candidates (the
    /// same position).
    #[serde(default)]
    pub resume: bool,
}

/// A move's outcomes over the orders the bag can be drawn in, from a
/// pre-endgame solve.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct PegOutcomes {
    /// The endgame depth they were solved to; 0 for the quick first pass.
    pub depth: i32,
    pub rows: Vec<PegOutcome>,
}

/// One draw: the tiles the mover draws, the ones left for the opponent,
/// how many of the possible draws go this way, and the final margin for
/// the mover (with the line, when known).
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct PegOutcome {
    pub drawn: String,
    pub remaining: String,
    pub weight: i64,
    pub margin: i32,
    #[serde(default)]
    pub pv: String,
}

/// Inference settings: what the player who just moved most likely kept,
/// from the play they made.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct InferParams {}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub enum AnalysisRequest {
    Sim(SimParams),
    Endgame(EndgameParams),
    Peg(PegParams),
    Infer(InferParams),
}

/// A leave the inferred player may have kept.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct InferredLeave {
    pub leave: String,
    /// For an exchange: the tiles thrown back.
    #[serde(default)]
    pub exchanged: Option<String>,
    /// How likely, in percent.
    pub pct: f64,
    /// How many draws give it.
    pub draws: u64,
    /// Its leave value, in points.
    pub equity: f64,
}

/// How likely a letter is among the inferred player's tiles.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LetterOdds {
    pub letter: String,
    /// The chance they kept at least one, in percent, given their play.
    pub pct: f64,
    /// The same chance for a random draw.
    pub random_pct: f64,
}

/// What an inference found.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Inference {
    /// The tiles they played, or empty for an exchange.
    pub played: String,
    /// How many they exchanged; 0 for a play.
    pub exchanged: u32,
    pub score: i32,
    /// How many racks fit the play; 0 when none does (their play was far
    /// from their best with every rack).
    pub racks: u64,
    pub leaves: Vec<InferredLeave>,
    pub letters: Vec<LetterOdds>,
}

/// A move ranked by the pre-endgame solve.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegPlay {
    #[serde(flatten)]
    pub mv: Move,
    /// Its chance to win over the draw orders, in percent: an upper bound
    /// when `cut`; `None` before it has one.
    #[serde(default)]
    pub win_pct: Option<f64>,
    /// Its mean spread over the draw orders, in points, when known.
    #[serde(default)]
    pub spread: Option<f64>,
    /// How many draw orders it wins, ties and loses; `None` when cut.
    #[serde(default)]
    pub wins: Option<i64>,
    #[serde(default)]
    pub ties: Option<i64>,
    #[serde(default)]
    pub losses: Option<i64>,
    /// The endgame depth it was solved to, in moves; 0 for the quick first
    /// ranking.
    pub depth: i32,
    /// Stopped early, once it could not catch the best play.
    pub cut: bool,
}

/// Where a pre-endgame solve stands.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegStatus {
    /// The stage: 0 is the quick first ranking; each later one solves the
    /// best plays so far deeper. Negative before the first.
    pub stage: i32,
    /// The current stage's endgame depth.
    pub depth: i32,
    /// How many of the stage's plays it has solved, of how many.
    pub completed: u32,
    pub total: u32,
    pub done: bool,
    pub plays: Vec<PegPlay>,
}

/// A move of an endgame line.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EndgameMove {
    #[serde(flatten)]
    pub mv: Move,
    /// Who plays it: 0 or 1.
    pub player: usize,
    /// On the move that ends the game: the tiles left on the other rack,
    /// and the points they give.
    #[serde(default)]
    pub opponent_rack: Option<String>,
    #[serde(default)]
    pub rack_points: Option<i32>,
}

/// One line of play from the position, best play for both sides.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EndgameLine {
    /// The spread the player to move gains, in points.
    pub value: i32,
    /// How many of the moves the exact search found; the rest are a greedy
    /// playout past its depth.
    pub exact: usize,
    pub moves: Vec<EndgameMove>,
}

/// Where an endgame search stands.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EndgameStatus {
    /// The depth fully searched; negative before the first.
    pub depth: i32,
    /// "running", "finished" (searched to the end) or "interrupted".
    pub status: String,
    /// While it runs, the best line so far; once done, the best lines.
    pub lines: Vec<EndgameLine>,
    /// The played move's line, once the solve has valued it (review).
    #[serde(default)]
    pub played: Option<EndgameLine>,
}

/// A simulated move with its statistics.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SimPlay {
    #[serde(flatten)]
    pub mv: Move,
    /// Win probability, in percent.
    pub win_pct: f64,
    pub win_pct_error: f64,
    /// Mean spread gained over the simulated plies, in points.
    pub sim_equity: f64,
    pub sim_equity_error: f64,
    pub rollouts: u64,
}

/// The current ranking of a running analysis, best first: a sim's plays,
/// an endgame's lines, or a pre-endgame solve's plays.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct AnalysisSnapshot {
    pub iterations: u64,
    pub seconds: f64,
    pub plays: Vec<SimPlay>,
    pub endgame: Option<EndgameStatus>,
    pub peg: Option<PegStatus>,
    /// An inference's result, once it has finished.
    pub inference: Option<Inference>,
    /// How long a sim's inference took, which a time limit that counts it
    /// spends first.
    #[serde(default)]
    pub inference_seconds: Option<f64>,
    /// A sim's results came from the opening book, not a simulation (D20).
    #[serde(default)]
    pub from_book: bool,
}

impl AnalysisSnapshot {
    /// Whether it ranks anything yet.
    pub fn is_empty(&self) -> bool {
        self.plays.is_empty()
            && self.inference.is_none()
            && self.peg.as_ref().is_none_or(|peg| peg.plays.is_empty())
            && self
                .endgame
                .as_ref()
                .is_none_or(|endgame| endgame.lines.iter().all(|line| line.moves.is_empty()))
    }
}

/// A finished analysis.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct AnalysisResult {
    pub snapshot: AnalysisSnapshot,
}

#[derive(Clone, Debug, PartialEq)]
pub enum AnalysisEvent {
    /// The current ranking, about five times a second.
    Snapshot(AnalysisSnapshot),
    Finished(AnalysisResult),
    /// Stopped: the result at the stop, or `None` when the analysis had none
    /// yet (or never started).
    Stopped(Option<AnalysisResult>),
    Failed(String),
    Paused,
    Resumed,
}

impl AnalysisEvent {
    /// Whether no events follow this one.
    pub fn is_final(&self) -> bool {
        matches!(
            self,
            AnalysisEvent::Finished(_) | AnalysisEvent::Stopped(_) | AnalysisEvent::Failed(_)
        )
    }
}
