//! What-if scores: either player's score at a turn set to another, for a
//! sim, endgame or pre-endgame solve to answer for those scores rather than
//! the game's. An edit belongs to its turn (kept by `position_key`, so going
//! back to the turn shows it again) and lasts while the app runs. It is never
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

    /// The edit of `player`'s score at the turn shown, if there is one.
    pub fn score_edit(&self, player: usize) -> Option<i32> {
        if !self.can_edit_scores() {
            return None;
        }
        let key = self.position_key()?;
        self.score_edits.read().get(&key)?[player]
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
        let edit = score
            .map(|score| score.clamp(-MOST_EDITED_SCORE, MOST_EDITED_SCORE))
            .filter(|score| *score != position.scores[player]);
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
mod tests {
    use super::*;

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
