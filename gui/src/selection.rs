//! Picking plays in the Moves and Sim tabs: one by a click, more by Ctrl+
//! click, a run by Shift+click or by dragging. In Moves the plays picked
//! can be simulated, a new sim of just them, or removed from the list, and
//! the list cleared. In Sim they can be simmed on, to a number of
//! iterations each (continuation.rs), or removed from its results.
//!
//! `picked` holds the plays picked, by their engine notation, so a sim
//! that ranks them again keeps them picked; `selected` is the one shown on
//! the board, and is picked too.

use crate::review::GENERATE_SLOT;
use crate::state::{AnalysisKind, AppState, Choice};
use crate::tabs::EngineTab;
use dioxus::prelude::*;
use magpie_client::types::{AnalysisRequest, MoveKind, SimParams};

impl AppState {
    /// Whether the play at `index` is picked.
    pub fn is_picked(&self, index: usize, choice: &Choice) -> bool {
        *self.selected.read() == Some(index) || self.picked.read().contains(&choice.mv.ucgi)
    }

    /// The plays picked, in the list's order.
    pub fn picked_choices(&self) -> Vec<Choice> {
        let selected = *self.selected.read();
        let picked = self.picked.read();
        self.choices
            .read()
            .iter()
            .enumerate()
            .filter(|(index, choice)| selected == Some(*index) || picked.contains(&choice.mv.ucgi))
            .map(|(_, choice)| choice.clone())
            .collect()
    }

    /// Picks the play at `index` alone, and shows it on the board.
    pub fn pick_only(mut self, index: usize) {
        let Some(ucgi) = self.ucgi_at(index) else {
            return;
        };
        self.clear_draft();
        self.move_text.set(String::new());
        self.picked.set(vec![ucgi]);
        self.selected.set(Some(index));
    }

    /// Picks the play at `index` too, or unpicks it (Ctrl+click). The play
    /// shown is the one last picked.
    pub fn pick_toggle(mut self, index: usize) {
        let Some(ucgi) = self.ucgi_at(index) else {
            return;
        };
        let mut picked = self.picked_choices();
        if picked.iter().any(|choice| choice.mv.ucgi == ucgi) {
            picked.retain(|choice| choice.mv.ucgi != ucgi);
            let shown = picked.last().and_then(|choice| {
                self.choices
                    .read()
                    .iter()
                    .position(|row| row.mv.ucgi == choice.mv.ucgi)
            });
            self.picked
                .set(picked.into_iter().map(|choice| choice.mv.ucgi).collect());
            self.selected.set(shown);
        } else {
            let mut ucgis: Vec<String> = picked.into_iter().map(|choice| choice.mv.ucgi).collect();
            ucgis.push(ucgi);
            self.clear_draft();
            self.move_text.set(String::new());
            self.picked.set(ucgis);
            self.selected.set(Some(index));
        }
    }

    /// Picks the plays from `anchor` to `index` (Shift+click, or a drag)
    /// as the table shows them, in `order` (the plays' indices, sorted as
    /// shown), keeping `anchor` the one shown.
    pub fn pick_range(mut self, order: &[usize], anchor: usize, index: usize) {
        let at = |choice: usize| order.iter().position(|shown| *shown == choice);
        let (Some(from), Some(to)) = (at(anchor), at(index)) else {
            return;
        };
        let (low, high) = (from.min(to), from.max(to));
        let choices = self.choices.read();
        let ucgis: Vec<String> = order[low..=high]
            .iter()
            .filter_map(|choice| choices.get(*choice))
            .map(|choice| choice.mv.ucgi.clone())
            .collect();
        drop(choices);
        if ucgis.is_empty() {
            return;
        }
        self.clear_draft();
        self.move_text.set(String::new());
        self.picked.set(ucgis);
        self.selected.set(Some(anchor));
    }

    /// Unpicks every play.
    pub fn clear_picks(mut self) {
        self.picked.set(Vec::new());
        self.selected.set(None);
    }

    fn ucgi_at(&self, index: usize) -> Option<String> {
        self.choices
            .read()
            .get(index)
            .map(|choice| choice.mv.ucgi.clone())
    }

    /// Whether the plays picked can be removed: in Moves and Sim.
    pub fn can_remove_picked(&self) -> bool {
        matches!(*self.analysis_tab.read(), EngineTab::Moves | EngineTab::Sim)
            && !self.picked_choices().is_empty()
    }

    /// Empties the move list, until the moves are generated again.
    pub fn clear_moves(mut self) {
        if *self.analysis_tab.read() != EngineTab::Moves {
            return;
        }
        self.choices.set(Vec::new());
        self.clear_picks();
        if let Some(key) = self.analysis_key(GENERATE_SLOT) {
            self.forget_analysis(&key);
        }
    }

    /// Takes the plays picked out of the list, and keeps the list so for
    /// coming back to the turn.
    pub fn remove_picked(mut self) {
        if !self.can_remove_picked() {
            return;
        }
        let gone: Vec<String> = self
            .picked_choices()
            .into_iter()
            .map(|choice| choice.mv.ucgi)
            .collect();
        self.choices
            .write()
            .retain(|choice| !gone.contains(&choice.mv.ucgi));
        self.clear_picks();
        if *self.analysis_tab.read() == EngineTab::Sim {
            self.forget_simmed(gone);
            return;
        }
        if let Some(key) = self.analysis_key(GENERATE_SLOT) {
            if self.choices.read().is_empty() {
                self.forget_analysis(&key);
            } else {
                self.save_analysis(key);
            }
        }
    }

    /// Leaves the plays `gone` out of the sim shown: out of what it goes on
    /// with, and of what it reports while it runs.
    fn forget_simmed(mut self, gone: Vec<String>) {
        rank_again(&mut self.choices.write());
        if let Some(base) = self.sim_base.write().as_mut() {
            base.choices
                .retain(|choice| !gone.contains(&choice.mv.ucgi));
        }
        let status = {
            let mut sim = self.sim.write();
            sim.named.retain(|play| !gone.contains(play));
            sim.added.retain(|play| !gone.contains(play));
            sim.removed.extend(gone);
            sim.clone()
        };
        // Running, it is kept once it ends.
        if status.running {
            return;
        }
        if let Some(key) = status.kept_key {
            if self.choices.read().is_empty() {
                self.forget_analysis(&key);
            } else {
                self.save_analysis(key);
            }
        }
    }

    /// Why the plays picked in the Sim tab can't be simmed on now, when they
    /// can't.
    pub fn sim_to_refusal(&self) -> Option<&'static str> {
        if *self.analysis_tab.read() != EngineTab::Sim || self.can_sim_picked() {
            return None;
        }
        let sim = self.sim.read();
        Some(if sim.running {
            tr!("The sim is still running: stop it first, then sim the plays selected on.")
        } else if sim.from_book {
            tr!("These results are the opening book's: sim the position instead to sim the plays yourself.")
        } else {
            tr!("There is no sim here to go on with: start a new one.")
        })
    }

    /// Whether the plays picked can be simulated: from Moves or a solve,
    /// or a sim that can go on. Not with the bag empty, where they are
    /// solved instead.
    pub fn can_sim_picked(&self) -> bool {
        let tab = *self.analysis_tab.read();
        let ready = match tab {
            EngineTab::Moves | EngineTab::Solve => self.can_start_tab(EngineTab::Sim),
            EngineTab::Sim => {
                self.can_continue_sim()
                    || (self.sim_is_stale() && self.can_start_tab(EngineTab::Sim))
            }
            _ => false,
        };
        ready
            && !self.game_over_here()
            && self.picked_solve_kind() != Some(AnalysisKind::Endgame)
            && !self.picked_choices().is_empty()
    }

    /// The solve the plays picked can have at the turn shown: an endgame
    /// with the bag empty, a pre-endgame with 1 to 4 tiles in it.
    /// With 5 to 7 tiles in the bag, a pre-endgame solve over plays that
    /// each leave 4 or fewer in it (the engine's own rule, peg.h): each
    /// hands the opponent a pre-endgame.
    pub fn picked_solve_kind(&self) -> Option<AnalysisKind> {
        match self.bag_tiles() {
            Some(0) => Some(AnalysisKind::Endgame),
            Some(1..=4) => Some(AnalysisKind::Peg),
            Some(bag @ 5..=7) => {
                let picked = self.picked_choices();
                (!picked.is_empty()
                    && picked.iter().all(|choice| {
                        choice.mv.kind == MoveKind::Place
                            && bag.saturating_sub(tiles_played(&choice.mv)) <= 4
                    }))
                .then_some(AnalysisKind::Peg)
            }
            _ => None,
        }
    }

    /// Whether the plays picked can be solved alone, from a list of plays.
    pub fn can_solve_picked(&self) -> bool {
        let tab = *self.analysis_tab.read();
        matches!(tab, EngineTab::Moves | EngineTab::Sim | EngineTab::Solve)
            && self.can_start_any()
            && !self.rack.read().is_empty()
            && self.picked_solve_kind().is_some()
    }

    /// Solves the endgame or pre-endgame over the plays picked alone.
    pub fn solve_picked(self) {
        if !self.can_solve_picked() {
            return;
        }
        let moves: Vec<String> = self
            .picked_choices()
            .into_iter()
            .map(|choice| choice.mv.ucgi)
            .collect();
        match self.picked_solve_kind() {
            Some(AnalysisKind::Endgame) => self.solve_endgame_over(moves),
            Some(AnalysisKind::Peg) => self.solve_pre_endgame_over(moves),
            _ => {}
        }
    }

    /// Simulates the plays picked: from Moves or a solve, a new sim of them
    /// alone, pruned as a sim is; in Sim, each to the iterations set beside
    /// the button, pooled with what they have.
    /// The iterations Sim to sims the plays selected to: the setting's
    /// count, or the least multiple of it past the most any of them has.
    pub fn sim_to_target(&self) -> u64 {
        let most = self
            .picked_choices()
            .iter()
            .map(|choice| choice.rollouts)
            .max()
            .unwrap_or(0);
        sim_to_target(self.settings.read().sim_to_iterations, most)
    }

    pub fn sim_picked(self) {
        if !self.can_sim_picked() {
            return;
        }
        // A sim whose plays' bonuses changed since sims them anew.
        if *self.analysis_tab.read() == EngineTab::Sim && self.can_continue_sim() {
            let iterations = self.sim_to_target();
            self.sim_picked_to(iterations);
            return;
        }
        let moves: Vec<String> = self
            .picked_choices()
            .into_iter()
            .map(|choice| choice.mv.ucgi)
            .collect();
        self.simulate_only(moves);
    }

    /// A new sim of `moves` (engine notation) alone.
    pub(crate) fn simulate_only(self, moves: Vec<String>) {
        let rack = self.rack.read().clone();
        let settings = self.settings.read().for_sim(self.bag_tiles());
        let params = SimParams {
            plies: settings.plies,
            iterations: settings.sim_iterations,
            seconds: settings.sim_seconds,
            num_plays: moves.len() as u32,
            seed: crate::state::next_seed(self.sim_seed),
            rack: (!rack.is_empty()).then_some(rack),
            inference: Some(self.sim_infers()),
            played: None,
            opponent_rack: self.opponent_rack_override(),
            moves,
            adjustments: self.sim_adjustments(),
            time_limit_includes_inference: settings.sim_time_includes_inference,
            heat_map: settings.sim_heat_map,
            options: settings.sim_plays_options(),
            ..SimParams::default()
        };
        self.run_analysis(AnalysisKind::Sim, AnalysisRequest::Sim(params));
    }
}

/// Numbers `choices` from 1 in their order, for plays taken out of them.
pub fn rank_again(choices: &mut [Choice]) {
    for (index, choice) in choices.iter_mut().enumerate() {
        choice.rank = Some(index + 1);
    }
}

/// The least multiple of `step` past `most` (`step` itself while no play
/// has as many).
pub fn sim_to_target(step: u64, most: u64) -> u64 {
    let step = step.max(1);
    step.saturating_mul(most / step + 1)
}

/// The tiles a placement puts down (none for any other move).
fn tiles_played(mv: &magpie_client::types::Move) -> u32 {
    mv.tiles.iter().filter(|tile| !tile.is_empty()).count() as u32
}

#[cfg(test)]
mod tests {
    use super::sim_to_target;

    #[test]
    fn sim_to_goes_past_the_most_iterated_play() {
        assert_eq!(sim_to_target(1000, 0), 1000);
        assert_eq!(sim_to_target(1000, 999), 1000);
        assert_eq!(sim_to_target(1000, 1000), 2000);
        assert_eq!(sim_to_target(1000, 2500), 3000);
        assert_eq!(sim_to_target(0, 5), 6);
    }
}
