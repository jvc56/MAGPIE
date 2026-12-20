//! Notes on a game's moves (a GCG's `#note` lines). The Notes panel holds
//! the note on the move shown and saves it as it is typed; a move with a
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
    /// The event the note box writes on, and the play it is about: the
    /// move played from the position shown, or at the end of the game, the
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
    let private = (state.hidden_magpie_seat() == Some(event.player))
        .then(|| crate::play::private_exchange(&event.description))
        .flatten();
    let description = private.unwrap_or_else(|| {
        record
            .position(play)
            .map(|position| display_move_text(&position, &event.description))
            .unwrap_or_else(|_| event.description.clone())
    });
    let description = state.notation().move_text(&description);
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
