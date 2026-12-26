//! What-if scores: either player's score at a turn set to another, for a
//! sim, endgame or pre-endgame solve to answer for those scores rather than
//! the game's. An edit belongs to its turn (kept by `position_key`, so going
//! back to the turn shows it again) and lasts while the app runs. It carries
//! on to the turns after: each of them, and the history's totals after the
//! turn, have the player's score moved by as much, until a later edit of
//! theirs (one back to the game's score included). It is never
//! written to the game, Analyze game, a report or annotation mode's files:
//! results made with it are kept under a key with the scores in it
//! (`analysis_key`), in memory only, so no grade comes from them. The Moves
//! tab and inferences don't depend on the score and are shared with the
//! real scores.

use crate::state::AppState;
use dioxus::prelude::*;

/// The most a score can be edited to, either way: the engine's limit.
pub const MOST_EDITED_SCORE: i32 = 100_000;

impl AppState {
    /// Whether the turn shown's scores can be edited: not in a game against
    /// MAGPIE, whose scores are the game's, nor where the game is over,
    /// which has nothing to analyze.
    pub fn can_edit_scores(&self) -> bool {
        self.session().is_none() && !self.game_over_here() && self.position().is_some()
    }

    /// The edit of `player`'s score at the turn shown, if there is one:
    /// made there, or carried on from an earlier turn's.
    pub fn score_edit(&self, player: usize) -> Option<i32> {
        if self.session().is_some() {
            return None;
        }
        let at = *self.cursor.read();
        let shift = self.score_shifts().get(at)?[player];
        if shift == 0 {
            return None;
        }
        Some(self.position()?.scores[player] + shift)
    }

    /// How far each player's score is from the game's at each position of
    /// the game (`positions[n]`'s at `n`), by the score edits: an edit at a
    /// turn moves the player's score there and at every turn after it, up
    /// to their next edit. All zeros in a game against MAGPIE.
    pub fn score_shifts(&self) -> Vec<[i32; 2]> {
        let record = self.record.read();
        let Some(record) = record.as_ref() else {
            return Vec::new();
        };
        let edits = self.score_edits.read();
        let rules = record.rules_key();
        let mut shift = [0, 0];
        if edits.is_empty() || self.session().is_some() {
            return vec![shift; record.positions.len()];
        }
        record
            .positions
            .iter()
            .enumerate()
            .map(|(at, snapshot)| {
                let key = format!("{}|{}", rules, snapshot.cgp);
                if let Some(entry) = edits.get(&key).filter(|entry| **entry != [None, None]) {
                    if let Ok(position) = record.position(at) {
                        for player in 0..2 {
                            if let Some(score) = entry[player] {
                                shift[player] = score - position.scores[player];
                            }
                        }
                    }
                }
                shift
            })
            .collect()
    }

    /// Both players' scores at the turn shown, the first player's first,
    /// when either is edited: each the edited one, else the game's.
    pub fn edited_scores(&self) -> Option<[i32; 2]> {
        let edits = [self.score_edit(0), self.score_edit(1)];
        if edits == [None, None] {
            return None;
        }
        let real = self.position()?.scores;
        Some([edits[0].unwrap_or(real[0]), edits[1].unwrap_or(real[1])])
    }

    /// The scores shown at the turn shown: the edited ones, else the
    /// game's.
    pub fn shown_scores(&self) -> Option<[i32; 2]> {
        self.edited_scores()
            .or_else(|| self.position().map(|position| position.scores))
    }

    /// Sets `player`'s score at the turn shown to `score`, or back to the
    /// game's with `None` (or the game's score). The analysis running stops,
    /// and the tabs show what was kept for the new scores, if anything.
    pub fn set_score_edit(mut self, player: usize, score: Option<i32>) {
        if !self.can_edit_scores() {
            return;
        }
        let (Some(key), Some(position)) = (self.position_key(), self.position()) else {
            return;
        };
        // The score the turn has from an earlier turn's edit: an edit that
        // only says as much isn't kept, and going back to the game's score
        // is kept where an earlier edit moved it.
        let at = *self.cursor.read();
        let carried = at
            .checked_sub(1)
            .and_then(|before| self.score_shifts().get(before).copied())
            .map_or(0, |shift| shift[player]);
        let edit = score
            .map(|score| score.clamp(-MOST_EDITED_SCORE, MOST_EDITED_SCORE))
            .unwrap_or(position.scores[player]);
        let edit = (edit != position.scores[player] + carried).then_some(edit);
        let before = self.edited_scores();
        {
            let mut edits = self.score_edits.write();
            let entry = edits.entry(key.clone()).or_default();
            entry[player] = edit;
            if *entry == [None, None] {
                edits.remove(&key);
            }
        }
        if self.edited_scores() == before {
            return;
        }
        self.stop_analysis();
        self.clear_tabs();
        self.restore_saved();
    }
}

/// A score as typed: a whole number, `+` or `-` (or `−`) first if any;
/// `None` for anything else.
pub fn parse_score(text: &str) -> Option<i32> {
    let text = text.trim().replace('−', "-");
    let text = text.strip_prefix('+').unwrap_or(&text);
    text.parse::<i32>().ok()
}

/// How far an edited score is from the game's: `+68`, `−12`.
pub fn score_change(edited: i32, real: i32) -> String {
    let change = edited - real;
    if change < 0 {
        format!("−{}", change.unsigned_abs())
    } else {
        format!("+{change}")
    }
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use magpie_client::types::{GameRecord, PositionSnapshot};

    /// Runs `body` with an app state, in a runtime its signals can live in.
    pub(crate) fn with_state(body: impl FnOnce(AppState)) {
        let mut dom = VirtualDom::new(|| rsx! {});
        dom.rebuild_in_place();
        dom.in_scope(ScopeId::ROOT, || body(AppState::new()));
    }

    /// A game on an empty board whose positions have these scores, the
    /// first player's first, the first player always to move.
    pub(crate) fn record(scores: &[[i32; 2]]) -> GameRecord {
        let board = vec!["15"; 15].join("/");
        GameRecord {
            lexicon: "CSW24".into(),
            gcg: String::new(),
            players: ["One".into(), "Two".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: scores
                .iter()
                .map(|[first, second]| PositionSnapshot {
                    cgp: format!("{board} / {first}/{second} 0"),
                    on_turn: 0,
                    owners: vec![vec![-1; 15]; 15],
                    note: String::new(),
                    known: Default::default(),
                    phonies: String::new(),
                    board_score: None,
                })
                .collect(),
        }
    }

    #[test]
    fn an_edit_carries_on_to_the_later_turns() {
        with_state(|mut state| {
            state
                .record
                .set(Some(record(&[[0, 0], [10, 0], [10, 20], [30, 20]])));
            state.cursor.set(1);
            state.set_score_edit(0, Some(50));
            assert_eq!(
                state.score_shifts(),
                vec![[0, 0], [40, 0], [40, 0], [40, 0]]
            );
            state.cursor.set(3);
            assert_eq!(state.score_edit(0), Some(70));
            assert_eq!(state.score_edit(1), None);
            // An edit that says what the earlier one carried isn't kept.
            state.set_score_edit(0, Some(70));
            assert_eq!(state.score_edits.read().len(), 1);
            // Back to the game's score at a later turn, and from there on.
            state.cursor.set(2);
            state.set_score_edit(0, None);
            state.set_score_edit(1, Some(25));
            assert_eq!(state.score_shifts(), vec![[0, 0], [40, 0], [0, 5], [0, 5]]);
            state.cursor.set(3);
            assert_eq!(state.score_edit(0), None);
            assert_eq!(state.edited_scores(), Some([30, 25]));
        });
    }

    #[test]
    fn scores_parse_as_typed() {
        assert_eq!(parse_score(" 380 "), Some(380));
        assert_eq!(parse_score("+12"), Some(12));
        assert_eq!(parse_score("-5"), Some(-5));
        assert_eq!(parse_score("−5"), Some(-5));
        assert_eq!(parse_score("3a"), None);
        assert_eq!(parse_score(""), None);
    }

    #[test]
    fn changes_are_signed() {
        assert_eq!(score_change(380, 312), "+68");
        assert_eq!(score_change(300, 312), "−12");
        assert_eq!(score_change(312, 312), "+0");
    }
}
