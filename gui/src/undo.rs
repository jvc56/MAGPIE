//! Undo (Ctrl+Z): the changes to the game shown, taken back one at a time:
//! a move committed, a challenge bonus or lost turn marked, a note, a rack
//! typed or drawn, a score edited, a game opened or started in place of
//! another. What each change replaced is kept for each tab as the change is
//! seen, by comparing the game with how it last was, so whatever makes a
//! change needs to do nothing for it. Not in a game against MAGPIE being
//! played, nor of a game followed on woogles.io, whose moves stand.

use crate::game_tabs::{GameSnapshot, TabId};
use crate::state::AppState;
use dioxus::prelude::*;
use std::collections::HashMap;

/// The most changes kept for a tab.
const MOST_CHANGES: usize = 50;

/// What Undo puts back: the game as a tab keeps it, and what the user
/// entered beside it.
#[derive(Clone, Debug, PartialEq)]
pub struct UndoState {
    game: GameSnapshot,
    /// Which of the games shown it is (`AppState::game_shown`).
    game_shown: u64,
    commit_bonus: Vec<(String, u32)>,
    score_edits: HashMap<String, [Option<i32>; 2]>,
    opponent_racks: HashMap<String, String>,
}

/// How a state came from the one before it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Change {
    /// Nothing Undo takes back: another turn shown, the game saved.
    None,
    Rack,
    Note,
    Other,
}

/// A GCG without its notes.
fn without_notes(gcg: &str) -> impl Iterator<Item = &str> {
    gcg.lines().filter(|line| !line.starts_with("#note"))
}

fn change(before: &UndoState, after: &UndoState) -> Change {
    let same_turn = before.game.cursor == after.game.cursor;
    if before.game_shown != after.game_shown
        || !without_notes(&before.game.gcg).eq(without_notes(&after.game.gcg))
    {
        Change::Other
    } else if before.game.gcg != after.game.gcg {
        Change::Note
    } else if before.score_edits != after.score_edits
        || before.opponent_racks != after.opponent_racks
        || (same_turn && before.commit_bonus != after.commit_bonus)
    {
        Change::Other
    } else if same_turn && before.game.rack != after.game.rack {
        Change::Rack
    } else {
        Change::None
    }
}

/// The changes Undo can take back.
#[derive(Clone, Debug, Default)]
pub struct UndoHistory {
    /// The game as last seen, and its tab.
    last: Option<(TabId, UndoState)>,
    /// What each tab's changes replaced, the latest last.
    past: HashMap<TabId, Vec<UndoState>>,
    /// Whether the last change seen was to a note, which is saved over and
    /// over as it is typed: one change.
    typing_note: bool,
}

impl UndoHistory {
    /// Takes in the game as it is `now`, in tab `tab`. While the rack is
    /// being typed (`typing_rack`), it isn't changed until it is done.
    fn see(&mut self, tab: TabId, now: UndoState, typing_rack: bool) {
        let before = match self.last.take() {
            Some((last_tab, before)) if last_tab == tab => before,
            _ => {
                self.typing_note = false;
                self.last = Some((tab, now));
                return;
            }
        };
        let change = change(&before, &now);
        if change == Change::Rack && typing_rack {
            self.last = Some((tab, before));
            return;
        }
        let same_note = change == Change::Note && self.typing_note;
        if change != Change::None && !same_note {
            let past = self.past.entry(tab).or_default();
            past.push(before);
            if past.len() > MOST_CHANGES {
                past.remove(0);
            }
        }
        if change != Change::None {
            self.typing_note = change == Change::Note;
        }
        self.last = Some((tab, now));
    }

    /// Takes in the game as it is `now` with nothing before it to go back
    /// to: one being played against MAGPIE or followed.
    fn start_over(&mut self, tab: TabId, now: UndoState) {
        self.past.remove(&tab);
        self.typing_note = false;
        self.last = Some((tab, now));
    }
}

impl AppState {
    fn undo_state(&self) -> Option<UndoState> {
        Some(UndoState {
            game: self.live_snapshot()?,
            game_shown: *self.game_shown.peek(),
            commit_bonus: self.commit_bonus.peek().clone(),
            score_edits: self.score_edits.peek().clone(),
            opponent_racks: self.opponent_racks.peek().clone(),
        })
    }

    /// Keeps what a change to the game replaced. An effect: it runs again
    /// whenever anything Undo puts back changes.
    pub fn watch_changes(self) {
        let _ = (
            self.record.read().is_some(),
            *self.cursor.read(),
            self.rack.read().len(),
            self.commit_bonus.read().len(),
            self.score_edits.read().len(),
            self.opponent_racks.read().len(),
            self.next_note.read().len(),
            self.start_owners.read().is_some(),
            self.saved_path.read().is_some(),
            self.saved_game.read().is_some(),
            *self.game_shown.read(),
        );
        let typing_rack = *self.rack_typing.read();
        let stands = self.session().is_some() || self.live.read().game.is_some();
        let (tab, tabs): (TabId, Vec<TabId>) = {
            let tabs = self.game_tabs.read();
            (tabs.live, tabs.tabs.iter().map(|tab| tab.id).collect())
        };
        let mut undo = self.undo;
        let mut history = undo.write();
        history.past.retain(|id, _| tabs.contains(id));
        let Some(now) = self.undo_state() else {
            return;
        };
        if stands {
            history.start_over(tab, now);
        } else {
            history.see(tab, now, typing_rack);
        }
    }

    /// Takes back the last change (Ctrl+Z): the last tile put down on the
    /// board, or with none there, the last change to the game.
    pub fn undo_change(mut self) {
        if !self.draft.peek().is_empty() {
            self.type_key("Backspace");
            return;
        }
        let tab = {
            let tabs = self.game_tabs.peek();
            if tabs.shown != tabs.live {
                return;
            }
            tabs.live
        };
        if !self.can_change_tabs() || self.session().is_some() || self.live.peek().game.is_some() {
            return;
        }
        // The changes as they are, one not seen yet among them.
        self.watch_changes();
        let before = self
            .undo
            .write()
            .past
            .get_mut(&tab)
            .and_then(|past| past.pop());
        let Some(before) = before else { return };
        let UndoState {
            mut game,
            game_shown,
            commit_bonus,
            score_edits,
            opponent_racks,
        } = before;
        self.stop_analysis();
        // Saving the game isn't taken back: a change to the same game
        // leaves its file, and the game as saved there.
        if game_shown == *self.game_shown.peek() {
            game.saved_path = self.saved_path.peek().clone();
            game.saved_game = self.saved_game.peek().clone();
            game.saved_gcg = game.saved_game.as_ref().map(|saved| saved.gcg.clone());
        }
        game.engine_tab = *self.analysis_tab.peek();
        self.game_shown.set(game_shown);
        self.score_edits.set(score_edits);
        self.opponent_racks.set(opponent_racks);
        self.rack_typing.set(false);
        let rack = game.rack.clone();
        self.enter(game);
        // A rack typed where the game has none is kept for the turn, so
        // showing the turn brought it back.
        if *self.rack.peek() != rack {
            self.edit_rack(&rack);
        }
        self.commit_bonus.set(commit_bonus);
        let now = self.undo_state();
        let mut history = self.undo.write();
        history.last = now.map(|now| (tab, now));
        history.typing_note = false;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::score_edit::tests::{record, with_state};

    /// The game shown with `gcg`, at its end.
    fn show(mut state: AppState, gcg: &str) {
        let events = gcg.lines().filter(|line| line.starts_with('>')).count();
        let mut shown = record(&vec![[0, 0]; events + 1]);
        shown.gcg = gcg.into();
        state.record.set(Some(shown));
        state.cursor.set(events);
        state.rack.set(String::new());
        state.commit_bonus.set(Vec::new());
    }

    fn gcg(state: &AppState) -> String {
        state.record.peek().as_ref().unwrap().gcg.clone()
    }

    #[test]
    fn changes_are_taken_back_one_at_a_time() {
        with_state(|mut state| {
            let first = ">a: QI 8H QI +22 22\n";
            show(state, "");
            state.next_note.set("a note to come".into());
            state.watch_changes();
            // The move, which took the note, then its bonus.
            show(state, first);
            state.next_note.set(String::new());
            state.watch_changes();
            show(state, &format!("{first}>a:  (challenge) +5 27\n"));
            state.watch_changes();
            // Going to another turn is no change.
            state.cursor.set(0);
            state.watch_changes();
            state.undo_change();
            assert_eq!(gcg(&state), first);
            assert_eq!(*state.cursor.peek(), 1);
            state.watch_changes();
            state.undo_change();
            assert_eq!(gcg(&state), "");
            assert_eq!(*state.next_note.peek(), "a note to come");
            // Nothing left.
            state.undo_change();
            assert_eq!(gcg(&state), "");
        });
    }

    #[test]
    fn a_rack_typed_is_one_change_after_the_move_before_it() {
        with_state(|mut state| {
            show(state, "");
            state.watch_changes();
            // A commit opens the next rack's box at once.
            show(state, ">a: QI 8H QI +22 22\n");
            state.rack_typing.set(true);
            state.watch_changes();
            for typed in ["A", "AB", "ABC"] {
                state.edit_rack(typed);
                state.watch_changes();
            }
            state.rack_typing.set(false);
            state.watch_changes();
            state.undo_change();
            assert_eq!(*state.rack.peek(), "");
            assert_eq!(gcg(&state), ">a: QI 8H QI +22 22\n");
            state.undo_change();
            assert_eq!(gcg(&state), "");
        });
    }

    #[test]
    fn a_note_typed_is_one_change() {
        with_state(|state| {
            let first = ">a: QI 8H QI +22 22\n";
            show(state, first);
            state.watch_changes();
            for note in ["w", "wh", "why"] {
                show(state, &format!("{first}#note {note}\n"));
                state.watch_changes();
            }
            state.undo_change();
            assert_eq!(gcg(&state), first);
        });
    }

    #[test]
    fn a_game_replaced_comes_back_with_its_file() {
        with_state(|mut state| {
            show(state, ">a: QI 8H QI +22 22\n");
            state.saved_path.set(Some("/games/one.gcg".into()));
            state.watch_changes();
            state.show_record_fresh(record(&[[0, 0]]), 0);
            assert_eq!(*state.saved_path.peek(), None);
            state.watch_changes();
            state.undo_change();
            assert_eq!(gcg(&state), ">a: QI 8H QI +22 22\n");
            assert_eq!(state.saved_path.peek().as_deref(), Some("/games/one.gcg"));
        });
    }
}
