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
}

impl Default for EndgameParams {
    fn default() -> Self {
        EndgameParams {
            plies: 25,
            lines: 5,
            seconds: 0,
            rack: None,
        }
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub enum AnalysisRequest {
    Sim(SimParams),
    Endgame(EndgameParams),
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
/// or an endgame's lines.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct AnalysisSnapshot {
    pub iterations: u64,
    pub seconds: f64,
    pub plays: Vec<SimPlay>,
    pub endgame: Option<EndgameStatus>,
}

impl AnalysisSnapshot {
    /// Whether it ranks anything yet.
    pub fn is_empty(&self) -> bool {
        self.plays.is_empty()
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
