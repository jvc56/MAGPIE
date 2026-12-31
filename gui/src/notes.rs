//! Notes on a game's moves (a GCG's `#note` lines). The Notes panel holds
//! the note on the move made from the position shown and saves it as it is
//! typed; at the end of the game, where that move is yet to be made, the
//! note waits for it (`next_note`) and is recorded with it. A move with a
//! note has a bubble in its history cell, and pointing at the bubble shows
//! the note.

use crate::bonus::{challenge_bonus, is_lost_turn, note_text, phony_withdrawal, with_lost_turn};
use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{display_move_text, GameAction};

/// How long typing pauses before the note is saved, in milliseconds.
const SAVE_PAUSE_MS: u64 = 700;

impl AppState {
    /// Event `index` of the game as the app writes it, "8D Q(U)IT"; an
    /// exchange of MAGPIE's whose tiles are hidden, by their number.
    pub fn event_text(&self, index: usize) -> Option<String> {
        let record = self.record.read();
        let record = record.as_ref()?;
        let event = record.events().get(index)?.clone();
        let private = (self.hidden_magpie_seat() == Some(event.player))
            .then(|| crate::play::private_exchange(&event.description))
            .flatten();
        let text = private.unwrap_or_else(|| {
            record
                .position(index)
                .map(|position| display_move_text(&position, &event.description))
                .unwrap_or_else(|_| event.description.clone())
        });
        Some(self.notation().move_text(&text))
    }

    /// Whether the note box holds the note on a move not made yet: at the
    /// end of a game that isn't over.
    pub fn notes_next_move(&self) -> bool {
        let at_end = self
            .record
            .read()
            .as_ref()
            .is_some_and(|record| *self.cursor.read() >= record.event_count());
        at_end && !self.game_over_here()
    }

    /// The note the move about to be committed takes: what the note box
    /// holds, which for a move that replaces one is that one's note.
    pub(crate) fn note_to_commit(&self) -> String {
        if self.notes_next_move() {
            return self.next_note.read().trim().to_string();
        }
        // A note hidden with the upcoming moves isn't in the box.
        if self.settings.read().hide_spoilers {
            return String::new();
        }
        let cursor = *self.cursor.read();
        match (self.note_target(), self.record.read().as_ref()) {
            (Some((note_at, play)), Some(record)) if play == cursor => {
                note_text(record.note(note_at)).trim().to_string()
            }
            _ => String::new(),
        }
    }

    /// The event the note box writes on, and the play it is about: the
    /// move played from the position shown, or once the game is over, the
    /// last one. A play with a challenge bonus or challenged off is one
    /// turn with the event after it, as in the history: its note is the
    /// play's, or the other event's when only that one has a note (a GCG
    /// often puts it after the withdrawal).
    pub fn note_target(&self) -> Option<(usize, usize)> {
        let record = self.record.read();
        let record = record.as_ref()?;
        let events = record.events();
        let cursor = *self.cursor.read();
        let mut play = if cursor < events.len() {
            cursor
        } else {
            events.len().checked_sub(1)?
        };
        let follows = |play: usize| {
            challenge_bonus(&events, play).is_some() || phony_withdrawal(&events, play).is_some()
        };
        if play > 0 && follows(play - 1) {
            play -= 1;
        }
        let note_at = if follows(play)
            && note_text(record.note(play)).is_empty()
            && !note_text(record.note(play + 1)).is_empty()
        {
            play + 1
        } else {
            play
        };
        Some((note_at, play))
    }

    /// Sets the note on event `index`. The record changes in place: the
    /// turn shown and its analysis stay.
    pub fn save_note(mut self, index: usize, note: String) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        if index >= record.event_count() {
            return;
        }
        // A turn lost to a challenge keeps its mark, which the box hides.
        let note = with_lost_turn(&note, is_lost_turn(record.note(index)));
        if record.note(index).trim() == note.trim() {
            return;
        }
        spawn_forever(async move {
            let action = GameAction::Note {
                at: index + 1,
                note,
            };
            match engine.apply(&record, &action).await {
                Ok(update) => {
                    // Not over a change made meanwhile.
                    let same = self
                        .record
                        .peek()
                        .as_ref()
                        .is_some_and(|current| current.gcg == record.gcg);
                    if same && update.record.event_count() == record.event_count() {
                        self.record.set(Some(update.record));
                    }
                }
                Err(error) => self.report(tr!("The note wasn't saved: {error}", error)),
            }
        });
    }
}

/// The note on the move shown, in its panel, which the text fills: saved
/// after a pause in typing, and on leaving the box.
#[component]
pub fn NoteBox() -> Element {
    let state = use_context::<AppState>();
    // Against MAGPIE the panel is a scratch pad, kept with the game.
    if state.session().is_some() {
        return rsx! { ScratchPad {} };
    }
    if state.notes_next_move() {
        return rsx! { NextNote {} };
    }
    let Some((index, play)) = state.note_target() else {
        return rsx! {
            div { class: "note-box",
                span { class: "strong note-label", {tr!("Notes")} }
                p { class: "muted small", {tr!("Notes go on moves, and there are none yet.")} }
            }
        };
    };
    let record = state.record.read().clone();
    let Some(record) = record else {
        return rsx! {};
    };
    let events = record.events();
    let event = &events[play];
    let player = record
        .players
        .get(event.player)
        .cloned()
        .unwrap_or_default();
    let description = state.event_text(play).unwrap_or_default();
    let saved = note_text(record.note(index));
    let misscore = record.board_score(play);
    let hidden = state.settings.read().hide_spoilers && play >= *state.cursor.read();
    let can_edit = state.session().is_none();
    rsx! {
        div { class: "note-box",
            label { r#for: "move-note", class: "note-label",
                span { class: "strong", {tr!("Notes")} }
                if hidden {
                    // i18n: After "Notes", as the label of the note on a move.
                    span { class: "muted", " " {tr!("on the move to come")} }
                } else {
                    // i18n: After "Notes": {player} is a player's name, {play} the move, as "8D QI".
                    span { class: "muted", " " {tr!("on {player}'s {play}", player, play = description)} }
                }
            }
            if hidden {
                p { class: "muted small", {tr!("Hidden with the upcoming moves.")} }
            } else {
                // A play the record scores otherwise than the board.
                if let Some(board) = misscore {
                    // i18n: A play's score as the game records it, and as the board scores it.
                    p { class: "small misscore-note", {tr!("Recorded {score}; the board scores {board}.", score = event.score, board)} }
                }
                // Kept while the note is typed, though each save changes
                // the record: anew for another move or game. A key counts
                // only on a list's items, so the box is the one item of a
                // list keyed by the move and the game.
                for box_key in std::iter::once(format!("{index}-{}-{player}", events.len())) {
                    NoteText {
                        key: "{box_key}",
                        index,
                        saved: saved.clone(),
                        disabled: !can_edit,
                    }
                }
            }
        }
    }
}

/// The note on the move to be made next, which is recorded with it.
#[component]
fn NextNote() -> Element {
    let state = use_context::<AppState>();
    let mut note = state.next_note;
    let player = state
        .position()
        .and_then(|position| {
            let record = state.record.read();
            record.as_ref()?.players.get(position.on_turn).cloned()
        })
        .unwrap_or_default();
    rsx! {
        div { class: "note-box",
            label { r#for: "move-note", class: "note-label",
                span { class: "strong", {tr!("Notes")} }
                // i18n: After "Notes", as the label of the note on the move about to be made: {player} is a player's name.
                span { class: "muted", " " {tr!("on {player}'s next move", player)} }
            }
            textarea {
                id: "move-note",
                class: "note-text",
                placeholder: tr!("A note on the move you commit next"),
                value: "{note}",
                oninput: move |event| note.set(event.value()),
                // Typing here isn't a shortcut or a board key.
                onkeydown: move |event| event.stop_propagation(),
            }
        }
    }
}

/// A game against MAGPIE's scratch pad, in place of the notes: anything
/// typed (tracking, the unseen tiles worked out, plans), kept with the game
/// but not in its GCG.
#[component]
fn ScratchPad() -> Element {
    let state = use_context::<AppState>();
    let mut scratch = state.scratch;
    // The + adds the play on the board, with its score when known: the
    // one put down, or the one selected in a list. With none, the rack.
    let typed = state.typed_move_text();
    let selected = state.selected_choice().map(|choice| choice.mv);
    let (play, score) = if !typed.is_empty() {
        (typed.clone(), state.known_score(&typed))
    } else if let Some(mv) = &selected {
        (mv.text.clone(), Some(mv.score))
    } else {
        (String::new(), None)
    };
    // The tiles played through as their letters: 7H Q(I), not 7H Q.
    let play = match state.position() {
        Some(position) if !play.is_empty() => display_move_text(&position, &play),
        _ => play,
    };
    let play = state.notation().move_text(&play);
    let entry = if play.is_empty() {
        state.rack.read().trim().to_string()
    } else {
        match score {
            Some(score) => format!("{play} {score}"),
            None => play.clone(),
        }
    };
    let add_title = if play.is_empty() {
        tr!("Add your rack to the notes")
    } else {
        tr!("Add the play on the board to the notes")
    };
    rsx! {
        div { class: "note-box",
            div { class: "note-label scratch-head",
                label { r#for: "scratch-pad",
                    span { class: "strong", {tr!("Notes")} }
                }
                button {
                    r#type: "button",
                    class: "scratch-add",
                    title: "{add_title}",
                    "aria-label": "{add_title}",
                    disabled: entry.is_empty(),
                    onclick: move |_| {
                        let mut text = scratch.peek().clone();
                        if !text.is_empty() && !text.ends_with('\n') {
                            text.push('\n');
                        }
                        text.push_str(&entry);
                        text.push('\n');
                        scratch.set(text);
                    },
                    "+"
                }
            }
            textarea {
                id: "scratch-pad",
                class: "note-text scratch-pad",
                placeholder: tr!("Anything you want to keep track of in this game"),
                spellcheck: "false",
                value: "{scratch}",
                oninput: move |event| scratch.set(event.value()),
                // Typing here isn't a shortcut or a board key.
                onkeydown: move |event| event.stop_propagation(),
            }
        }
    }
}

/// The note's text area, for event `index`, starting from its `saved`
/// note.
#[component]
fn NoteText(index: usize, saved: String, disabled: bool) -> Element {
    let state = use_context::<AppState>();
    let mut text = use_signal(|| saved.clone());
    // Each edit's number: only the last one's pause saves.
    let mut edits = use_signal(|| 0u64);
    rsx! {
        textarea {
            id: "move-note",
            class: "note-text",
            disabled,
            placeholder: tr!("A note on this move"),
            value: "{text}",
            oninput: move |event| {
                text.set(event.value());
                let edit = *edits.peek() + 1;
                edits.set(edit);
                spawn(async move {
                    crate::platform::sleep_ms(SAVE_PAUSE_MS).await;
                    if *edits.peek() == edit {
                        state.save_note(index, text.peek().clone());
                    }
                });
            },
            onblur: move |_| {
                let edit = *edits.peek() + 1;
                edits.set(edit);
                state.save_note(index, text.peek().clone());
            },
            // Typing here isn't a shortcut or a board key.
            onkeydown: move |event| event.stop_propagation(),
        }
    }
}

#[cfg(test)]
mod tests {
    use dioxus::prelude::*;

    use crate::score_edit::tests::{record, with_state};

    #[test]
    fn a_note_goes_with_the_move_about_to_be_committed() {
        with_state(|mut state| {
            let mut game = record(&[[0, 0], [22, 0]]);
            game.gcg = ">One: QI 8H QI +22 22\n#note first\n".into();
            game.positions[1].note = "first".into();
            state.record.set(Some(game.clone()));
            state.next_note.set("second".into());
            // At the end, the move to come's; the move before has its own.
            state.cursor.set(1);
            assert!(state.notes_next_move());
            assert_eq!(state.note_to_commit(), "second");
            // Back at a move made, one in its place takes the note shown.
            state.cursor.set(0);
            assert!(!state.notes_next_move());
            assert_eq!(state.note_to_commit(), "first");
            // Once the game is over, the box is the last move's.
            state.cursor.set(1);
            game.ended = true;
            state.record.set(Some(game));
            assert!(!state.notes_next_move());
            assert_eq!(state.note_target(), Some((0, 0)));
        });
    }
}
