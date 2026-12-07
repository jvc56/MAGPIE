//! Carrying a sim on (D18): Continue sim simulates the choices shown again,
//! Continue selected just the one picked, and Add to sim a move of your
//! own. Each new run's statistics are pooled with the ones shown, as the
//! plan's "prior results to continue (pooled)" asks.

use crate::state::{normalize_typed_move, AnalysisKind, AppState, Choice};
use dioxus::prelude::*;
use magpie_client::types::{engine_move_text, AnalysisRequest, SimParams};

/// The sim a continuation adds to: its choices and how long it ran.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct SimBase {
    pub choices: Vec<Choice>,
    pub iterations: u64,
    pub seconds: f64,
}

/// The choices of `base` with `fresh`'s statistics pooled in: each move's
/// win chance and equity weighted by the rollouts behind them, and moves
/// new to the sim added. Ranked again by win chance.
pub fn pool(base: &[Choice], fresh: Vec<Choice>) -> Vec<Choice> {
    let mut pooled = base.to_vec();
    for row in fresh {
        let key = row.mv.key();
        match pooled.iter_mut().find(|choice| choice.mv.key() == key) {
            Some(old) if row.rollouts > 0 => {
                let total = old.rollouts + row.rollouts;
                let weigh =
                    |old_value: Option<f64>, new_value: Option<f64>| match (old_value, new_value) {
                        (Some(old_value), Some(new_value)) if old.rollouts > 0 => Some(
                            (old_value * old.rollouts as f64 + new_value * row.rollouts as f64)
                                / total as f64,
                        ),
                        (_, new_value) => new_value,
                    };
                old.win_pct = weigh(old.win_pct, row.win_pct);
                old.sim_equity = weigh(old.sim_equity, row.sim_equity);
                old.rollouts = total;
            }
            Some(_) => {}
            None => pooled.push(row),
        }
    }
    pooled.sort_by(|first, second| {
        let win = |choice: &Choice| choice.win_pct.unwrap_or(f64::NEG_INFINITY);
        win(second)
            .total_cmp(&win(first))
            .then(second.mv.equity.total_cmp(&first.mv.equity))
    });
    for (index, choice) in pooled.iter_mut().enumerate() {
        choice.rank = Some(index + 1);
    }
    pooled
}

impl AppState {
    /// Whether the choices shown are a sim's, which a continuation adds to.
    pub fn can_continue_sim(&self) -> bool {
        !self.sim.read().running
            && self.sim.read().kind == AnalysisKind::Sim
            && !self.sim.read().from_book
            && self
                .choices
                .read()
                .iter()
                .any(|choice| choice.win_pct.is_some())
    }

    /// Simulates the choices shown again (or only the one selected), and
    /// pools the new iterations with theirs.
    pub fn continue_sim(self, selected_only: bool) {
        if !self.can_continue_sim() {
            return;
        }
        let choices = self.choices.read().clone();
        let moves: Vec<String> = if selected_only {
            match self.selected_choice() {
                Some(choice) => vec![choice.mv.ucgi],
                None => return,
            }
        } else {
            choices
                .iter()
                .map(|choice| choice.mv.ucgi.clone())
                .collect()
        };
        // One move alone is simulated to the end; a whole list prunes as a
        // sim does.
        let keep = if selected_only {
            moves.clone()
        } else {
            Vec::new()
        };
        self.continue_with(choices, moves, keep);
    }

    /// Adds the move typed or put on the board to the sim shown: simulates
    /// it alone and pools it in.
    pub fn add_to_sim(self) {
        if !self.can_continue_sim() {
            return;
        }
        let typed = normalize_typed_move(self.move_text.read().trim());
        let Some(position) = self.position() else {
            return;
        };
        let text = if typed == "pass" || typed.starts_with("ex ") {
            Some(typed)
        } else {
            engine_move_text(&position, &typed)
        };
        let Some(text) = text else {
            self.report("Type a move, or put one on the board, to add it to the sim.");
            return;
        };
        let choices = self.choices.read().clone();
        self.continue_with(choices, vec![text.clone()], vec![text]);
    }

    fn continue_with(mut self, choices: Vec<Choice>, moves: Vec<String>, keep: Vec<String>) {
        let rack = self.rack.read().clone();
        let settings = self.settings.read().clone();
        let status = self.sim.read().clone();
        let params = SimParams {
            plies: settings.plies,
            seconds: settings.sim_seconds,
            num_plays: settings.num_plays,
            seed: crate::state::next_seed(self.sim_seed),
            rack: (!rack.is_empty()).then_some(rack),
            played: self.played().map(|played| played.text),
            moves,
            keep,
            ..SimParams::default()
        };
        let base = SimBase {
            choices,
            iterations: status.iterations,
            seconds: status.seconds,
        };
        if let Some(handle) = self.start_analysis(AnalysisKind::Sim, AnalysisRequest::Sim(params)) {
            self.sim_base.set(Some(base));
            dioxus::core::spawn_forever(async move {
                self.follow_analysis(handle).await;
            });
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use magpie_client::types::{Move, MoveKind};

    fn choice(text: &str, win: f64, rollouts: u64) -> Choice {
        Choice {
            mv: Move {
                text: text.into(),
                ucgi: text.into(),
                kind: MoveKind::Exchange,
                score: 0,
                equity: 0.0,
                leave: String::new(),
                row: None,
                col: None,
                dir: None,
                tiles: vec![text.into()],
            },
            rank: None,
            win_pct: Some(win),
            sim_equity: Some(win / 10.0),
            rollouts,
            endgame: None,
            peg: None,
        }
    }

    #[test]
    fn pools_by_rollouts_and_ranks_again() {
        let base = [choice("A", 60.0, 100), choice("B", 50.0, 100)];
        let pooled = pool(&base, vec![choice("B", 80.0, 300), choice("C", 55.0, 50)]);
        let ranked: Vec<(&str, f64, u64, Option<usize>)> = pooled
            .iter()
            .map(|choice| {
                (
                    choice.mv.text.as_str(),
                    choice.win_pct.unwrap(),
                    choice.rollouts,
                    choice.rank,
                )
            })
            .collect();
        assert_eq!(
            ranked,
            [
                ("B", 72.5, 400, Some(1)),
                ("A", 60.0, 100, Some(2)),
                ("C", 55.0, 50, Some(3))
            ]
        );
    }
}
