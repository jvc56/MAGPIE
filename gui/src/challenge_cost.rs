//! What a challenge that failed cost the player who made it (Analyze game).
//!
//! Under a bonus rule, a play challenged that stands earns its player the
//! bonus: the challenger's mistake, which Analyze game grades as it grades
//! a move, by the equity it gave away (the bonus's points) and the win % that
//! cost them, their win chance had they not challenged less their win chance
//! having paid the bonus:
//!
//! - With the bag empty after the play, by whether the bonus changed the
//!   game's result (a win to a tie, or a tie to a loss, costs 50%; a win to
//!   a loss 100%): the final score when the game is over, else the play's
//!   endgame solve, which ends the game as both sides play their best.
//! - With tiles in the bag, after a play whose turn a pre-endgame solve
//!   valued with spreads, by its draws: each draw's final spread with the
//!   bonus and without, weighted as the solve weighs the draws.
//! - Otherwise by the win percentage table a sim's rollouts end with (the
//!   engine's `winPct`), at the challenger's turn: their spread as it was and
//!   less the bonus, with the tiles in the bag and on the racks then.
//!
//! The play itself is graded as it was played, with no credit for the
//! bonus, which the challenger's choice gave it. Under double challenge the
//! challenger's lost turn is a pass already graded as one.

use crate::bonus::challenge_bonus;
use crate::state::{AnalysisKind, AppState};
use dioxus::prelude::*;
use magpie_client::types::{EventSummary, GameRecord};

/// What decided a failed challenge's win % cost.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CostBasis {
    /// The win percentage table, at the challenger's turn.
    Table,
    /// The pre-endgame solve's draws of the play.
    Draws,
    /// The game's result (or the endgame solve's).
    Result,
}

impl CostBasis {
    /// Its name in a report.
    pub fn label(self) -> &'static str {
        match self {
            CostBasis::Table => "table",
            CostBasis::Draws => "draws",
            CostBasis::Result => "result",
        }
    }

    pub fn from_label(label: &str) -> CostBasis {
        match label {
            "draws" => CostBasis::Draws,
            "result" => CostBasis::Result,
            _ => CostBasis::Table,
        }
    }

    /// The analysis it answers to, as a turn's grade has one.
    pub fn kind(self) -> AnalysisKind {
        match self {
            CostBasis::Table => AnalysisKind::Sim,
            CostBasis::Draws => AnalysisKind::Peg,
            CostBasis::Result => AnalysisKind::Endgame,
        }
    }
}

/// A failed challenge's cost to its challenger.
#[derive(Clone, Debug, PartialEq)]
pub struct ChallengeCost {
    /// The play challenged, as players write it.
    pub play: String,
    /// The bonus it earned.
    pub points: i32,
    pub basis: CostBasis,
    /// The tiles in the bag after the play.
    pub bag: u32,
    /// The challenger's win chance, in percent, had they not challenged,
    /// and having paid the bonus.
    pub win_before: f64,
    pub win_after: f64,
}

impl ChallengeCost {
    /// The win % the challenge lost.
    pub fn win_lost(&self) -> f64 {
        (self.win_before - self.win_after).max(0.0)
    }
}

/// The player a grade at event `at` belongs to: a challenge bonus's grade
/// is its challenger's, the player the bonus went against; any other
/// event's is its own player's.
pub fn graded_player(events: &[EventSummary], at: usize) -> usize {
    let Some(event) = events.get(at) else {
        return 0;
    };
    let seat = event.player.min(1);
    if is_bonus_event(events, at) {
        1 - seat
    } else {
        seat
    }
}

/// Whether the event at `at` is a play's challenge bonus.
pub fn is_bonus_event(events: &[EventSummary], at: usize) -> bool {
    at.checked_sub(1)
        .is_some_and(|play| challenge_bonus(events, play).is_some())
}

/// A result's worth in win %: 100 for a win, 50 for a tie, 0 for a loss.
fn result_win(spread: i32) -> f64 {
    50.0 * f64::from(spread.signum() + 1)
}

/// The challenger's win % without the bonus and with it, when the game
/// ends `final_spread` for them had they not challenged.
pub fn result_cost(final_spread: i32, points: i32) -> (f64, f64) {
    (result_win(final_spread), result_win(final_spread - points))
}

/// The challenger's win % without the bonus and with it, from the draws of
/// the play: each `(weight, final spread for the player who made the
/// play)`, as a pre-endgame solve finds them. `None` with no weight.
pub fn draws_cost(draws: &[(i64, i32)], points: i32) -> Option<(f64, f64)> {
    let total: i64 = draws.iter().map(|(weight, _)| weight).sum();
    if total <= 0 {
        return None;
    }
    let mean = |change: i32| {
        draws
            .iter()
            .map(|(weight, spread)| *weight as f64 * result_win(-spread - change))
            .sum::<f64>()
            / total as f64
    };
    Some((mean(0), mean(points)))
}

/// What a challenge's cost depends on, to keep it by: the game's lexicon,
/// the position after the play, the bonus and the game's end.
pub fn challenge_key(record: &GameRecord, bonus_at: usize) -> Option<String> {
    let events = record.events();
    let points = events.get(bonus_at)?.score;
    let after = &record.positions.get(bonus_at)?.cgp;
    let last = &record.positions.last()?.cgp;
    Some(format!(
        "{}|{after}|{points}|{}|{last}",
        record.rules_key(),
        record.ended
    ))
}

impl AppState {
    /// Costs the failed challenges of `record` whose challengers are
    /// `analyzed` that have no cost kept, keeping each (challenge_costs).
    pub(crate) async fn cost_challenges(
        mut self,
        engine: &magpie_client::Engine,
        record: &GameRecord,
        analyzed: [bool; 2],
    ) {
        let events = record.events();
        for play_at in 0..events.len() {
            if challenge_bonus(&events, play_at).is_none() {
                continue;
            }
            let bonus_at = play_at + 1;
            if !analyzed[graded_player(&events, bonus_at)] {
                continue;
            }
            let Some(key) = challenge_key(record, bonus_at) else {
                continue;
            };
            if self.challenge_costs.peek().contains_key(&key) {
                continue;
            }
            if let Some(cost) = self.challenge_cost(engine, record, play_at).await {
                self.challenge_costs.write().insert(key, cost);
            }
        }
    }

    /// The cost kept for the challenge bonus at event `bonus_at`.
    pub fn kept_challenge_cost(
        &self,
        record: &GameRecord,
        bonus_at: usize,
    ) -> Option<ChallengeCost> {
        let key = challenge_key(record, bonus_at)?;
        self.challenge_costs.read().get(&key).cloned()
    }

    /// What challenging the play at event `play_at`, which stood and earned
    /// the bonus after it, cost the challenger.
    async fn challenge_cost(
        self,
        engine: &magpie_client::Engine,
        record: &GameRecord,
        play_at: usize,
    ) -> Option<ChallengeCost> {
        let events = record.events();
        let bonus_at = play_at + 1;
        let points = events.get(bonus_at)?.score;
        if points <= 0 {
            return None;
        }
        let player = events.get(play_at)?.player.min(1);
        let challenger = 1 - player;
        // After the play, before the bonus: the challenger to move.
        let position = record.position(bonus_at).ok()?;
        let spread = position.scores[challenger] - position.scores[player];
        let distribution = self.distribution_for(&record.lexicon)?;
        let off_board: u32 = distribution
            .unseen(&position, &[])
            .iter()
            .map(|(_, count)| count)
            .sum();
        let rack = crate::entry::RACK_TILES as u32;
        let bag = off_board.saturating_sub(2 * rack);
        let cost = |basis: CostBasis, (win_before, win_after): (f64, f64)| ChallengeCost {
            play: events[play_at].description.clone(),
            points,
            basis,
            bag,
            win_before,
            win_after,
        };
        if bag == 0 {
            if record.ended {
                let last = record
                    .position(record.positions.len().checked_sub(1)?)
                    .ok()?;
                // The game's end, the bonus in it, as it would have been without.
                let final_spread = last.scores[challenger] - last.scores[player] + points;
                return Some(cost(CostBasis::Result, result_cost(final_spread, points)));
            }
            if let Some(value) = self.played_endgame_value(record, play_at) {
                // The solve's value is the spread the play and best play
                // after it add to the player's.
                let before = record.position(play_at).ok()?;
                let player_final = before.scores[player] - before.scores[challenger] + value;
                return Some(cost(CostBasis::Result, result_cost(-player_final, points)));
            }
        } else if let Some(draws) = self.played_draws(record, play_at) {
            if let Some(wins) = draws_cost(&draws, points) {
                return Some(cost(CostBasis::Draws, wins));
            }
        }
        // The racks full while the bag has tiles; with it empty, the
        // challenger's as full as the tiles left allow.
        let racks = if bag > 0 {
            [rack, rack]
        } else {
            let on_turn = off_board.min(rack);
            [on_turn, (off_board - on_turn).min(rack)]
        };
        let wins = engine
            .win_pct(&record.lexicon, spread, -points, bag, racks)
            .await
            .ok()?;
        Some(cost(CostBasis::Table, wins))
    }

    /// The endgame solve's value of the play at event `play_at`, kept from
    /// its turn's analysis: the spread it and best play after it add to its
    /// player's.
    fn played_endgame_value(&self, record: &GameRecord, play_at: usize) -> Option<i32> {
        let (kind, key, played, _) = self.turn_slot(record, play_at)?;
        if kind != AnalysisKind::Endgame {
            return None;
        }
        let analysis = self.saved_analysis(&key)?;
        let choice = analysis
            .choices
            .iter()
            .find(|choice| choice.mv.key() == played)?;
        choice.endgame.as_ref().map(|line| line.value)
    }

    /// The draws of the play at event `play_at`, as its turn's pre-endgame
    /// solve found them with spreads, each `(weight, final spread for its
    /// player)`; `None` from a solve that looked only for wins, or whose
    /// draws aren't kept.
    fn played_draws(&self, record: &GameRecord, play_at: usize) -> Option<Vec<(i64, i32)>> {
        let (kind, key, played, _) = self.turn_slot(record, play_at)?;
        if kind != AnalysisKind::Peg {
            return None;
        }
        let analysis = self.saved_analysis(&key)?;
        let choice = analysis
            .choices
            .iter()
            .find(|choice| choice.mv.key() == played)?;
        choice.peg.as_ref()?.spread?;
        let cache = self.draw_cache.peek();
        let outcomes = cache.get(&key, &choice.mv.text)?;
        Some(
            outcomes
                .rows
                .iter()
                .map(|row| (row.weight, row.margin))
                .collect(),
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_bonus_that_changes_the_result_costs_half_or_all_of_a_win() {
        // Ahead by 3 without the bonus: 5 makes it a loss.
        assert_eq!(result_cost(3, 5), (100.0, 0.0));
        // Ahead by 5: a tie.
        assert_eq!(result_cost(5, 5), (100.0, 50.0));
        // A tie becomes a loss.
        assert_eq!(result_cost(0, 5), (50.0, 0.0));
        // Ahead by 20, or behind: the result stands.
        assert_eq!(result_cost(20, 5), (100.0, 100.0));
        assert_eq!(result_cost(-1, 5), (0.0, 0.0));
    }

    #[test]
    fn draws_are_scored_with_the_bonus_and_weighted() {
        // The player who made the play ends +10 in 2 draws of 4, -3 in 1
        // and -20 in 1: the challenger wins 2 of 4 without the bonus. With
        // a 5-point bonus, the -3 draw turns to the player.
        let draws = [(2, 10), (1, -3), (1, -20)];
        assert_eq!(draws_cost(&draws, 5), Some((50.0, 25.0)));
        // A draw at -5 becomes a tie.
        assert_eq!(draws_cost(&[(1, -5)], 5), Some((100.0, 50.0)));
        assert_eq!(draws_cost(&[], 5), None);
    }

    fn cost(basis: CostBasis, bag: u32, win_before: f64, win_after: f64) -> ChallengeCost {
        ChallengeCost {
            play: "8D QI".into(),
            points: 5,
            basis,
            bag,
            win_before,
            win_after,
        }
    }

    #[test]
    fn a_failed_challenge_is_graded_as_a_move_would_be() {
        use crate::game_analysis::{challenge_grade, Grade};
        let grade = |cost: &ChallengeCost| challenge_grade(cost, true, true).grade;
        // The result lost: a tie is half a win.
        assert_eq!(
            grade(&cost(CostBasis::Result, 0, 100.0, 50.0)),
            Grade::Large
        );
        // The result kept: graded by its points, as an endgame's spread.
        assert_eq!(
            grade(&cost(CostBasis::Result, 0, 100.0, 100.0)),
            Grade::Small
        );
        assert_eq!(
            challenge_grade(&cost(CostBasis::Result, 0, 100.0, 100.0), false, true).grade,
            Grade::Optimal
        );
        // By the table: its win % lost, or late in a decided game its points.
        assert_eq!(
            grade(&cost(CostBasis::Table, 40, 52.0, 48.0)),
            Grade::Medium
        );
        assert_eq!(grade(&cost(CostBasis::Table, 40, 99.9, 99.8)), Grade::Small);
        assert_eq!(
            grade(&cost(CostBasis::Draws, 5, 60.0, 59.9)),
            Grade::Optimal
        );
        // Unsized, any mistake is a mistake.
        assert_eq!(
            challenge_grade(&cost(CostBasis::Table, 40, 52.0, 48.0), true, false).grade,
            Grade::Mistake
        );
    }

    fn event(player: usize, description: &str, score: i32) -> EventSummary {
        EventSummary {
            player,
            rack: String::new(),
            description: description.into(),
            score,
            total: 0,
        }
    }

    #[test]
    fn a_bonus_is_graded_as_its_challengers() {
        let events = [
            event(0, "8D QI", 22),
            event(0, crate::bonus::CHALLENGE, 5),
            event(1, "9C AX", 30),
        ];
        assert!(is_bonus_event(&events, 1));
        assert!(!is_bonus_event(&events, 0));
        assert!(!is_bonus_event(&events, 2));
        assert_eq!(graded_player(&events, 0), 0);
        assert_eq!(graded_player(&events, 1), 1);
        assert_eq!(graded_player(&events, 2), 1);
    }
}
