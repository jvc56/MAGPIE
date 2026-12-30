//! Carrying a sim on (D18): the plays picked in a sim simmed to a number of
//! iterations each (selection.rs).
//! Each new run's statistics are pooled with the ones shown, as the plan's
//! "prior results to continue (pooled)" asks.

use crate::state::{AnalysisKind, AppState, Choice};
use crate::tabs::EngineTab;
use dioxus::prelude::*;
use magpie_client::types::{AnalysisRequest, PlyStat, SimParams};

/// The most rounds a sim to a number of iterations a play runs: each
/// round brings one play or more to the number, unless the engine falls a
/// little short.
const MOST_TARGET_ROUNDS: u32 = 12;

/// A sim of plays to a number of iterations each: the plays, the number,
/// and the rounds run.
#[derive(Clone, Debug, PartialEq)]
pub struct SimTarget {
    pub plays: Vec<String>,
    pub iterations: u64,
    pub rounds: u32,
}

/// The sim a continuation adds to: its choices and how long it ran.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct SimBase {
    pub choices: Vec<Choice>,
    pub iterations: u64,
    pub seconds: f64,
}

/// The choices of `base` with `fresh`'s statistics pooled in: each move's
/// win chance and equity weighted by the rollouts behind them, and moves
/// new to the sim added. Ranked again by win chance, dominated plays last.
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
                // A standard error pooled as the mean's is: each weighed
                // by its rollouts, in quadrature.
                let (old_weight, new_weight) = (
                    old.rollouts as f64 / total as f64,
                    row.rollouts as f64 / total as f64,
                );
                let pool_error = |old_error: f64, new_error: f64| {
                    ((old_weight * old_error).powi(2) + (new_weight * new_error).powi(2)).sqrt()
                };
                let weigh_error =
                    |old_error: Option<f64>, new_error: Option<f64>| match (old_error, new_error) {
                        (Some(old_error), Some(new_error)) if old.rollouts > 0 => {
                            Some(pool_error(old_error, new_error))
                        }
                        (_, new_error) => new_error,
                    };
                old.win_pct = weigh(old.win_pct, row.win_pct);
                old.sim_equity = weigh(old.sim_equity, row.sim_equity);
                old.win_error = weigh_error(old.win_error, row.win_error);
                old.equity_error = weigh_error(old.equity_error, row.equity_error);
                // Each ply's statistics pooled alike, when both sims went
                // as deep; else the fresh sim's.
                old.plies = if old.plies.len() == row.plies.len() && old.rollouts > 0 {
                    old.plies
                        .iter()
                        .zip(&row.plies)
                        .map(|(old_ply, new_ply)| PlyStat {
                            score: (old_ply.score * old.rollouts as f64
                                + new_ply.score * row.rollouts as f64)
                                / total as f64,
                            bingo: (old_ply.bingo * old.rollouts as f64
                                + new_ply.bingo * row.rollouts as f64)
                                / total as f64,
                            score_error: pool_error(old_ply.score_error, new_ply.score_error),
                            bingo_error: pool_error(old_ply.bingo_error, new_ply.bingo_error),
                        })
                        .collect()
                } else {
                    row.plies
                };
                old.rollouts = total;
                old.dominated_by = row.dominated_by.or(old.dominated_by.take());
            }
            Some(_) => {}
            None => pooled.push(row),
        }
    }
    pooled.sort_by(|first, second| {
        let win = |choice: &Choice| choice.win_pct.unwrap_or(f64::NEG_INFINITY);
        // A dominated play can have the better mean by luck, but is never
        // better.
        let dominated = |choice: &Choice| choice.dominated_by.is_some();
        dominated(first)
            .cmp(&dominated(second))
            .then(win(second).total_cmp(&win(first)))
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
        !self.game_over_here()
            && !self.sim.read().running
            && !self.sim_is_stale()
            && self.sim.read().kind == AnalysisKind::Sim
            && !self.sim.read().from_book
            && self
                .choices
                .read()
                .iter()
                .any(|choice| choice.win_pct.is_some())
    }

    /// Sims the plays picked in a sim until each has `iterations`
    /// iterations, pooled with what they have: by rounds, each giving every
    /// play still short the least any of them lacks, by round robin with no
    /// pruning, so none goes past by more than the threads' last few.
    pub fn sim_picked_to(mut self, iterations: u64) {
        if !self.can_continue_sim() || iterations == 0 {
            return;
        }
        let plays: Vec<String> = self
            .picked_choices()
            .into_iter()
            .map(|choice| choice.mv.ucgi)
            .collect();
        if plays.is_empty() {
            return;
        }
        self.sim_target.set(Some(SimTarget {
            plays,
            iterations,
            rounds: 0,
        }));
        self.next_target_round();
    }

    /// The next round of a sim to a number of iterations a play, if any
    /// play is still short (and the rounds haven't run out); else it ends.
    pub(crate) fn next_target_round(mut self) {
        let Some(mut target) = self.sim_target.peek().clone() else {
            return;
        };
        self.sim_target.set(None);
        if target.rounds >= MOST_TARGET_ROUNDS {
            return;
        }
        self.in_tab(EngineTab::Sim, || {
            if !self.can_continue_sim() {
                return;
            }
            let choices = self.choices.read().clone();
            let short: Vec<(String, u64)> = choices
                .iter()
                .filter(|choice| target.plays.contains(&choice.mv.ucgi))
                .filter(|choice| choice.rollouts < target.iterations)
                .map(|choice| (choice.mv.ucgi.clone(), target.iterations - choice.rollouts))
                .collect();
            let Some(least) = short.iter().map(|(_, lacking)| *lacking).min() else {
                return;
            };
            let moves: Vec<String> = short.into_iter().map(|(ucgi, _)| ucgi).collect();
            let mut options = self
                .settings
                .read()
                .for_sim(self.bag_tiles())
                .sim_plays_options();
            options.insert("sr".into(), "rr".into());
            options.insert("scondition".into(), "none".into());
            // Else each play gets its least iterations first, past the round.
            options.insert("minplayiterations".into(), "1".into());
            let params = SimParams {
                iterations: least * moves.len() as u64,
                seconds: 0,
                options,
                ..self.continuation_params(moves.clone(), moves)
            };
            if self.continue_run(choices, params) {
                target.rounds += 1;
                self.sim_target.set(Some(target));
            }
        });
    }

    /// Carries the sim shown on: the plays it simmed, simmed again under
    /// the sim's settings, the new rollouts pooled with the old.
    pub fn continue_sim(self) {
        self.in_tab(EngineTab::Sim, || {
            if !self.can_continue_sim() {
                return;
            }
            let choices = self.choices.read().clone();
            let moves: Vec<String> = choices
                .iter()
                .filter(|choice| choice.rollouts > 0)
                .map(|choice| choice.mv.ucgi.clone())
                .collect();
            if moves.is_empty() {
                return;
            }
            let params = self.continuation_params(moves, Vec::new());
            self.continue_run(choices, params);
        });
    }

    /// A continuation's sim of `moves`, with `keep` never pruned, under
    /// the sim's settings.
    fn continuation_params(&self, moves: Vec<String>, keep: Vec<String>) -> SimParams {
        let rack = self.rack.read().clone();
        let settings = self.settings.read().for_sim(self.bag_tiles());
        SimParams {
            plies: settings.plies,
            seconds: settings.sim_seconds,
            num_plays: settings.plays_for(self.bag_tiles()),
            seed: crate::state::next_seed(self.sim_seed),
            rack: (!rack.is_empty()).then_some(rack),
            played: self.played().map(|played| played.text),
            opponent_rack: self.opponent_rack_override(),
            moves,
            keep,
            adjustments: self.sim_adjustments(),
            inference: Some(self.sim_infers()),
            heat_map: settings.sim_heat_map,
            options: settings.sim_plays_options(),
            ..SimParams::default()
        }
    }

    /// Runs a continuation, its results pooled with `choices`; whether it
    /// started.
    fn continue_run(mut self, choices: Vec<Choice>, params: SimParams) -> bool {
        let status = self.sim.read().clone();
        let base = SimBase {
            choices,
            iterations: status.iterations,
            seconds: status.seconds,
        };
        let Some(handle) = self.start_analysis(AnalysisKind::Sim, AnalysisRequest::Sim(params))
        else {
            return false;
        };
        self.sim_base.set(Some(base));
        // The sim it carries on is still of the plays it was of.
        {
            let mut sim = self.sim.write();
            sim.named = status.named;
            sim.added = status.added;
        }
        dioxus::core::spawn_forever(async move {
            self.follow_analysis(handle).await;
        });
        true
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
                leave_value: None,
                pat: None,
                raw_equity: None,
                row: None,
                col: None,
                dir: None,
                tiles: vec![text.into()],
            },
            rank: None,
            win_pct: Some(win),
            sim_equity: Some(win / 10.0),
            win_error: None,
            utility: None,
            utility_error: None,
            equity_error: None,
            rollouts,
            dominated_by: None,
            plain_gap: None,
            plies: vec![PlyStat {
                score: win / 2.0,
                bingo: 10.0,
                ..PlyStat::default()
            }],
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
        // A ply's mean score pooled by rollouts too: (25 × 100 + 40 × 300) / 400.
        assert_eq!(pooled[0].plies[0].score, 36.25);
    }
}
