//! The plays whose inferences carry over into the one the Infer tab shows
//! (-icarry), and each one's own inference, for the Infer tab's chart of
//! them: what it says they kept, turn by turn. A play's inference is the one
//! kept for the turn after it; those missing are inferred in the background
//! while the engine has nothing else to do.

use crate::entry::RACK_TILES;
use crate::review::SavedAnalysis;
use crate::state::{AnalysisKind, AppState, SimStatus};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    display_move_text, split_letters, AnalysisEvent, AnalysisRequest, InferParams, Inference,
};

/// A play of the player inferred before the one shown, whose inference
/// carries over into it.
#[derive(Clone, Debug, PartialEq)]
pub struct CarriedPlay {
    /// Its event, counted from 0.
    pub event: usize,
    pub text: String,
    pub score: i32,
}

impl AppState {
    /// The earlier plays of the player inferred whose inferences carry over
    /// into `inference`, oldest first: their plays that kept tiles since
    /// their last play or exchange of a whole rack, a phony taken off, or
    /// the game's start, as the engine's carry-over walks them
    /// (inference_ctx_sync_carry). Their passes and challenge bonuses leave
    /// their rack as it was, so the walk goes past them. Empty when nothing
    /// carries over: carry-over off, an inference by margin, or the
    /// belief network's, which reads the whole game itself.
    pub fn carried_plays(&self, inference: &Inference) -> Vec<CarriedPlay> {
        let softmax = inference
            .summary
            .as_ref()
            .is_none_or(|summary| summary.temperature > 0.0);
        if !self.settings.read().infer_carry || !softmax || inference.by_belief() {
            return Vec::new();
        }
        let cursor = *self.cursor.read();
        let record = self.record.read();
        let Some(record) = record.as_ref() else {
            return Vec::new();
        };
        let events = record.events();
        let end = cursor.min(events.len());
        // The play inferred: the last play, exchange or pass before the turn.
        let Some(target) = (0..end).rev().find(|&index| {
            let description = &events[index].description;
            description != "--" && !description.starts_with('(')
        }) else {
            return Vec::new();
        };
        let player = events[target].player;
        let tiles_on = |at: usize| {
            record.position(at).ok().map(|position| {
                position
                    .board
                    .iter()
                    .flatten()
                    .filter(|tile| tile.is_some())
                    .count()
            })
        };
        let mut carried = Vec::new();
        for index in (0..target).rev() {
            let event = &events[index];
            if event.player != player {
                continue;
            }
            let description = event.description.as_str();
            if description == "-" || description == "(challenge)" || description == "(time)" {
                continue;
            }
            let text = if let Some(thrown) = description.strip_prefix('-') {
                if thrown == "-" {
                    break;
                }
                let count = thrown
                    .parse::<usize>()
                    .unwrap_or_else(|_| split_letters(thrown).len());
                if count >= RACK_TILES {
                    break;
                }
                format!("exch {count}")
            } else if !description.is_empty() && !description.starts_with('(') {
                match (tiles_on(index), tiles_on(index + 1)) {
                    (Some(before), Some(after)) if after - before < RACK_TILES => {}
                    _ => break,
                }
                match record.position(index) {
                    Ok(position) => display_move_text(&position, description),
                    Err(_) => description.to_string(),
                }
            } else {
                break;
            };
            carried.push(CarriedPlay {
                event: index,
                text,
                score: event.score,
            });
        }
        carried.reverse();
        carried
    }

    /// The key a play's inference is kept under: the turn after it's.
    fn carried_key(&self, play: &CarriedPlay) -> Option<String> {
        let slot = crate::review::slot(AnalysisKind::Infer, &self.settings.read());
        self.analysis_key_at(play.event + 1, &slot)
    }

    /// What is kept for `play`'s turn: `None` when it hasn't been inferred,
    /// `Some(None)` when it couldn't be, else its inference.
    pub fn carried_inference(&self, play: &CarriedPlay) -> Option<Option<Inference>> {
        let key = self.carried_key(play)?;
        self.saved_analysis(&key).map(|saved| saved.inference)
    }

    /// Whether the engine has nothing to do: no analysis, Analyze game or
    /// MAGPIE's search running.
    fn engine_idle(&self) -> bool {
        self.running_tab.read().is_none() && !self.engine_busy()
    }

    /// Infers `plays`, oldest first, in the background, keeping each one's
    /// inference as its turn's: while the engine has nothing else to do, the
    /// game stays as it is, and each finishes. An analysis started meanwhile
    /// stops the one running, and the rest wait for the next time.
    pub fn infer_carried(mut self, plays: Vec<CarriedPlay>) {
        if *self.carry_inferring.peek() || plays.is_empty() || !self.engine_idle() {
            return;
        }
        let (Some(engine), Some(record)) = (self.engine(), self.record.peek().clone()) else {
            return;
        };
        self.carry_inferring.set(true);
        spawn_forever(async move {
            for play in plays {
                let same_game = self
                    .record
                    .peek()
                    .as_ref()
                    .is_some_and(|shown| shown.gcg == record.gcg);
                if !same_game || !*self.carry_inferring.peek() || !self.engine_idle() {
                    break;
                }
                let Some(key) = self.carried_key(&play) else {
                    break;
                };
                if self.saved_analysis(&key).is_some() {
                    continue;
                }
                let options = self.settings.peek().engine_options(AnalysisKind::Infer);
                // The engine's heat maps are nobody's once it infers.
                self.heat_source.set(None);
                let handle = engine.analyze(
                    &record,
                    play.event + 1,
                    &AnalysisRequest::Infer(InferParams {
                        options,
                        rack: None,
                    }),
                );
                let events = handle.events();
                // Finished with its inference; failed, kept this run as
                // tried (`None`) so it isn't run again and again; or stopped
                // by another analysis, to run the next time.
                let mut outcome = None;
                while let Ok(event) = events.recv().await {
                    match event {
                        AnalysisEvent::Finished(result) => {
                            outcome = Some(result.snapshot.inference);
                            break;
                        }
                        AnalysisEvent::Failed(_) => {
                            outcome = Some(None);
                            break;
                        }
                        AnalysisEvent::Stopped(_) => break,
                        _ => {}
                    }
                }
                let Some(inference) = outcome else {
                    break;
                };
                let found = inference.is_some();
                let analysis = SavedAnalysis {
                    choices: Vec::new(),
                    status: SimStatus {
                        kind: AnalysisKind::Infer,
                        ended: Some("finished".into()),
                        ..SimStatus::default()
                    },
                    inference,
                    own: false,
                };
                if found {
                    crate::persist::save_analysis(&key, &analysis);
                }
                self.saved.write().insert(key, analysis);
            }
            self.carry_inferring.set(false);
        });
    }
}
