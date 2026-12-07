//! Game review (D18): each turn's analysis kept for when you come back to
//! it, the played move's rank and what it lost, analysis on going to a
//! turn, and Analyze game, which analyzes every turn in order.

use crate::state::{AnalysisKind, AppState, Choice, Settings, SimStatus};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    move_key, split_letters, AnalysisRequest, EndgameParams, MoveKey, PegParams, SimParams,
};
use serde::{Deserialize, Serialize};

/// The slot static rankings (Generate choices) are kept in.
pub const GENERATE_SLOT: &str = "generate";

/// What going to a turn does when it has no analysis kept (D18).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum AutoAnalyze {
    #[default]
    Off,
    /// Generate choices: a quick static ranking.
    Generate,
    /// Simulate, or solve the pre-endgame or endgame.
    Search,
}

/// A turn's analysis, kept for when you come back to it.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct SavedAnalysis {
    pub choices: Vec<Choice>,
    pub status: SimStatus,
}

/// Where Analyze game is.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ReviewProgress {
    /// Turns analyzed (or found analyzed), of those to analyze.
    pub done: usize,
    pub total: usize,
    pub failed: usize,
}

/// The move played at the turn shown, as review compares it.
#[derive(Clone, Debug, PartialEq)]
pub struct Played {
    /// As the engine reads it: `8D RETAINS`, `ex ABC`, `pass`.
    pub text: String,
    pub key: MoveKey,
}

/// The slot an analysis of `kind` is kept in: a sim's depends on its
/// plies.
pub fn slot(kind: AnalysisKind, settings: &Settings) -> String {
    match kind {
        AnalysisKind::Sim => format!("sim{}", settings.plies),
        AnalysisKind::Endgame => "endgame".into(),
        AnalysisKind::Peg => "peg".into(),
        AnalysisKind::Infer => "infer".into(),
    }
}

impl AppState {
    /// The key the analysis of the turn shown is kept under, in `slot`: the
    /// lexicon, the position, the rack, and whether spoilers are hidden
    /// (a hidden played move isn't in the analysis).
    pub fn analysis_key(&self, slot: &str) -> Option<String> {
        let record = self.record.read();
        let record = record.as_ref()?;
        let cgp = &record.positions.get(*self.cursor.read())?.cgp;
        let rack = self.rack.read();
        let hidden = if self.settings.read().hide_spoilers {
            "hidden"
        } else {
            ""
        };
        Some(format!("{}|{cgp}|{rack}|{slot}|{hidden}", record.lexicon))
    }

    /// Keeps the choices shown, and how they were found, under `key`.
    pub(crate) fn save_analysis(mut self, key: String) {
        let choices = self.choices.read().clone();
        if choices.is_empty() {
            return;
        }
        let mut status = self.sim.read().clone();
        status.running = false;
        status.paused = false;
        let analysis = SavedAnalysis { choices, status };
        crate::persist::save_analysis(&key, &analysis);
        self.saved.write().insert(key, analysis);
    }

    /// Reads the analysis saved in earlier runs, and shows the turn's if it
    /// has some and nothing else is shown.
    pub fn load_saved_analysis(mut self) {
        spawn_forever(async move {
            let loaded = crate::persist::load_analyses().await;
            {
                let mut saved = self.saved.write();
                for (key, analysis) in loaded {
                    saved.entry(key).or_insert(analysis);
                }
            }
            let idle = self.analysis.read().is_none() && self.choices.read().is_empty();
            if idle {
                self.restore_saved();
            }
        });
    }

    /// Shows the analysis kept for the turn shown, the most thorough first:
    /// its search, then a static ranking. False when there is none.
    pub(crate) fn restore_saved(mut self) -> bool {
        // The key holds the position, so only the search its bag calls for
        // can be kept; trying each needs no letter distribution, which a
        // reload shows the turn before it has.
        let settings = self.settings.read().clone();
        let slots = [
            slot(AnalysisKind::Endgame, &settings),
            slot(AnalysisKind::Peg, &settings),
            slot(AnalysisKind::Sim, &settings),
            GENERATE_SLOT.to_string(),
        ];
        for slot in slots {
            let Some(key) = self.analysis_key(&slot) else {
                continue;
            };
            let saved = self.saved.read().get(&key).cloned();
            if let Some(saved) = saved {
                self.choices.set(saved.choices);
                self.sim.set(saved.status);
                return true;
            }
        }
        false
    }

    /// Whether the turn shown has its search kept (Analyze game skips it).
    fn search_is_saved(&self) -> bool {
        let Some(kind) = self.search_kind() else {
            return false;
        };
        let slot = slot(kind, &self.settings.read());
        self.analysis_key(&slot)
            .is_some_and(|key| self.saved.read().contains_key(&key))
    }

    /// The search for the turn shown: the endgame with the bag empty, the
    /// pre-endgame with 1 to 4 tiles in it, else a sim. `None` without a
    /// rack.
    pub fn search_kind(&self) -> Option<AnalysisKind> {
        Some(match self.bag_size()? {
            0 => AnalysisKind::Endgame,
            1..=4 => AnalysisKind::Peg,
            _ => AnalysisKind::Sim,
        })
    }

    /// Simulates, or solves the pre-endgame or endgame, as the bag says.
    pub fn search(self) {
        match self.search_kind() {
            Some(AnalysisKind::Endgame) => self.solve_endgame(),
            Some(AnalysisKind::Peg) => self.solve_pre_endgame(),
            _ => self.simulate(),
        }
    }

    /// The move played at the turn shown, unless spoilers are hidden, the
    /// rack shown isn't the one recorded, or this is a game against MAGPIE.
    pub fn played(&self) -> Option<Played> {
        if self.settings.read().hide_spoilers || self.session().is_some() {
            return None;
        }
        let record = self.record.read();
        let record = record.as_ref()?;
        let at = *self.cursor.read();
        let text = record.played_move(at)?;
        let position = record.position(at).ok()?;
        let mut recorded = position.racks[position.on_turn].clone();
        recorded.sort();
        let mut rack = split_letters(&self.rack.read());
        rack.sort();
        if recorded != rack {
            return None;
        }
        let key = move_key(&position, &text)?;
        Some(Played { text, key })
    }

    /// How the played move fares among the choices: its rank, and what it
    /// gave up to the best.
    pub fn played_assessment(&self) -> Option<String> {
        let Some(played) = self.played() else {
            return self.withdrawn_phony();
        };
        let choices = self.choices.read();
        let best = choices.first()?;
        let Some(row) = choices.iter().find(|choice| choice.mv.key() == played.key) else {
            return Some(format!("Played {}: not among these choices", played.text));
        };
        let rank = match row.rank {
            Some(rank) => format!("#{rank}"),
            None => "below the best lines".to_string(),
        };
        if row.rank == Some(1) {
            return Some(format!("Played {}: #1, the top choice", row.mv.text));
        }
        let lost = match (&row.endgame, &best.endgame, &row.peg, &best.peg) {
            (Some(row_line), Some(best_line), _, _) => {
                let lost = (best_line.value - row_line.value).max(0);
                format!("{lost} points of spread lost")
            }
            (_, _, Some(row_peg), Some(best_peg)) if row_peg.depth != best_peg.depth => {
                "not yet solved as deep as the best".to_string()
            }
            _ => match (row.win_pct, best.win_pct) {
                (Some(row_win), Some(best_win)) => {
                    format!("{:.2} win %-points lost", (best_win - row_win).max(0.0))
                }
                _ => format!(
                    "{:.1} points of equity lost",
                    (best.mv.equity - row.mv.equity).max(0.0)
                ),
            },
        };
        Some(format!("Played {}: {rank} · {lost}", row.mv.text))
    }

    /// A phony played at the turn shown and taken off: there is nothing to
    /// rank it against.
    fn withdrawn_phony(&self) -> Option<String> {
        if self.settings.read().hide_spoilers || self.session().is_some() {
            return None;
        }
        let record = self.record.read();
        let events = record.as_ref()?.events();
        let at = *self.cursor.read();
        let (event, next) = (events.get(at)?, events.get(at + 1)?);
        (next.description == "--" && next.player == event.player)
            .then(|| format!("Played {}: a phony, challenged off", event.description))
    }

    /// Analyzes the turn shown on arrival, when the setting says to and it
    /// has a rack and a move to make.
    pub(crate) fn auto_analyze(self) {
        if self.review.read().is_some() || self.session().is_some() {
            return;
        }
        let ended = self
            .record
            .read()
            .as_ref()
            .is_some_and(|record| record.ended && *self.cursor.read() >= record.event_count());
        if ended || self.rack.read().is_empty() {
            return;
        }
        match self.settings.read().auto_analyze {
            AutoAnalyze::Off => {}
            AutoAnalyze::Generate => self.generate(),
            AutoAnalyze::Search => self.search(),
        }
    }

    /// The search Analyze game runs at the turn shown: sims stop after the
    /// review's seconds per turn; solves keep their own limits.
    fn review_request(&self) -> Option<(AnalysisKind, AnalysisRequest)> {
        let kind = self.search_kind()?;
        let settings = self.settings.read().clone();
        let rack = Some(self.rack.read().clone());
        let played = self.played().map(|played| played.text);
        let request = match kind {
            AnalysisKind::Endgame => AnalysisRequest::Endgame(EndgameParams {
                rack,
                played,
                ..EndgameParams::default()
            }),
            AnalysisKind::Peg => AnalysisRequest::Peg(PegParams {
                seconds: settings.peg_seconds,
                rack,
                played,
                ..PegParams::default()
            }),
            _ => AnalysisRequest::Sim(SimParams {
                plies: settings.plies,
                seconds: settings.review_seconds.max(1),
                num_plays: settings.num_plays,
                seed: crate::state::next_seed(self.sim_seed),
                rack,
                played,
                time_limit_includes_inference: true,
                ..SimParams::default()
            }),
        };
        Some((kind, request))
    }

    /// Analyzes every turn with a recorded move and rack that has no search
    /// kept, in order, then goes back to the turn shown.
    pub fn analyze_game(mut self) {
        if self.review.read().is_some() || self.session().is_some() {
            return;
        }
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let original = *self.cursor.read();
        let turns: Vec<usize> = (0..record.event_count())
            .filter(|at| record.played_move(*at).is_some())
            .collect();
        let total = turns.len();
        self.review.set(Some(ReviewProgress {
            total,
            ..ReviewProgress::default()
        }));
        spawn_forever(async move {
            let mut failed = 0;
            for (done, at) in turns.into_iter().enumerate() {
                let same_game = self.record.read().as_ref() == Some(&record);
                if self.review.read().is_none() || !same_game {
                    break;
                }
                self.review.set(Some(ReviewProgress {
                    done,
                    total,
                    failed,
                }));
                self.go_to(at);
                if self.search_is_saved() {
                    continue;
                }
                let Some((kind, request)) = self.review_request() else {
                    continue;
                };
                let finished = match self.start_analysis(kind, request) {
                    Some(handle) => self.follow_analysis(handle).await,
                    None => false,
                };
                if !finished && self.review.read().is_some() {
                    failed += 1;
                }
            }
            let completed = self.review.read().is_some();
            self.review.set(None);
            if self.record.read().as_ref() == Some(&record) {
                self.go_to(original);
            }
            self.report(match (completed, failed) {
                (false, _) => "Review stopped.".to_string(),
                (true, 0) => "Review complete: every turn is analyzed.".to_string(),
                (true, failed) => format!("Review complete; {failed} turns could not be analyzed."),
            });
        });
    }

    /// What a Stop button stops: Analyze game while it runs, else the
    /// analysis.
    pub fn stop(self) {
        if self.review.read().is_some() {
            self.stop_review();
        } else {
            self.stop_analysis();
        }
    }

    /// Stops Analyze game, keeping what it has done.
    pub fn stop_review(mut self) {
        self.review.set(None);
        self.stop_analysis();
    }
}
