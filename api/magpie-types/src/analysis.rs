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

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub enum AnalysisRequest {
    Sim(SimParams),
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

/// The current ranking of a running analysis, best first.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct AnalysisSnapshot {
    pub iterations: u64,
    pub seconds: f64,
    pub plays: Vec<SimPlay>,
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
