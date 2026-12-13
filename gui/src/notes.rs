//! Notes on a game's moves (a GCG's `#note` lines). Under the history, a
//! box holds the note on the move shown and saves it as it is typed; a
//! move with a note has a bubble in its cell, and pointing at the bubble
//! shows the note.

use crate::bonus::{is_lost_turn, note_text, with_lost_turn, CHALLENGE};
use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{display_move_text, GameAction};

/// How long typing pauses before the note is saved, in milliseconds.
const SAVE_PAUSE_MS: u64 = 700;

/// The note's text area's height, in pixels: three lines at first, and the
/// least and most its grip sets.
const NOTE_HEIGHT: f64 = 68.0;
const NOTE_HEIGHTS: (f64, f64) = (40.0, 480.0);

/// How far an arrow key moves the note's grip: a line.
const NOTE_STEP: f64 = 18.0;

impl AppState {
    /// The event the note box writes on: the move played from the position
    /// shown, or at the end of the game, the last one; a challenge bonus's
    /// note goes on its play.
    pub fn note_target(&self) -> Option<usize> {
        let record = self.record.read();
        let events = record.as_ref()?.events();
        let cursor = *self.cursor.read();
        let mut index = if cursor < events.len() {
            cursor
        } else {
            events.len().checked_sub(1)?
        };
        if events[index].description == CHALLENGE && index > 0 {
            index -= 1;
        }
        Some(index)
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
                Err(error) => self.report(format!("The note wasn't saved: {error}")),
            }
        });
    }
}

/// The note on the move shown, under the history: saved after a pause in
/// typing, and on leaving the box. The box sits at the foot of the panel,
/// so it grows upward: the grip along its top edge sets its height.
#[component]
pub fn NoteBox() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    // Where a drag of the grip started: the pointer's height on the page,
    // and the text area's.
    let mut drag = use_signal(|| None::<(f64, f64)>);
    // The height while dragging, saved with the settings as the drag ends.
    let mut dragged = use_signal(|| None::<f64>);
    let saved_height = settings.read().note_height;
    let height = dragged.read().unwrap_or(if saved_height > 0 {
        f64::from(saved_height)
    } else {
        NOTE_HEIGHT
    });
    let clamp = |to: f64| to.clamp(NOTE_HEIGHTS.0, NOTE_HEIGHTS.1).round();
    let mut end_drag = move || {
        drag.set(None);
        if let Some(to) = dragged.take() {
            settings.write().note_height = to as u32;
        }
    };
    let Some(index) = state.note_target() else {
        return rsx! {};
    };
    let record = state.record.read().clone();
    let Some(record) = record else {
        return rsx! {};
    };
    let events = record.events();
    let event = &events[index];
    let player = record
        .players
        .get(event.player)
        .cloned()
        .unwrap_or_default();
    let description = record
        .position(index)
        .map(|position| display_move_text(&position, &event.description))
        .unwrap_or_else(|_| event.description.clone());
    let saved = note_text(record.note(index));
    let hidden = state.settings.read().hide_spoilers && index >= *state.cursor.read();
    let can_edit = state.session().is_none() && state.review.read().is_none();
    rsx! {
        div { class: "note-box",
            div {
                class: "note-grip",
                role: "separator",
                tabindex: "0",
                "aria-orientation": "horizontal",
                "aria-label": "Note height",
                "aria-valuenow": "{height}",
                "aria-valuemin": "{NOTE_HEIGHTS.0}",
                "aria-valuemax": "{NOTE_HEIGHTS.1}",
                title: "Drag up to make the note taller, down to make it shorter",
                onpointerdown: move |event| {
                    event.prevent_default();
                    drag.set(Some((event.client_coordinates().y, height)));
                },
                onkeydown: move |event| {
                    let step = match event.key() {
                        Key::ArrowUp => NOTE_STEP,
                        Key::ArrowDown => -NOTE_STEP,
                        _ => return,
                    };
                    event.prevent_default();
                    event.stop_propagation();
                    settings.write().note_height = clamp(height + step) as u32;
                },
                span { class: "note-grip-bar", "aria-hidden": "true" }
            }
            // While the grip is dragged, the whole page follows the pointer.
            if drag.read().is_some() {
                div {
                    class: "resize-scrim",
                    onpointermove: move |event| {
                        if let Some((from_y, from_height)) = *drag.peek() {
                            dragged.set(Some(clamp(from_height + from_y - event.client_coordinates().y)));
                        }
                    },
                    onpointerup: move |_| end_drag(),
                    onpointerleave: move |_| end_drag(),
                }
            }
            label { r#for: "move-note", class: "note-label",
                span { class: "strong", "Note" }
                if hidden {
                    span { class: "muted", " on the move to come" }
                } else {
                    span { class: "muted", " on {player}'s {description}" }
                }
            }
            if hidden {
                p { class: "muted small", "Hidden with the upcoming moves." }
            } else {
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
                        height,
                    }
                }
            }
        }
    }
}

/// The note's text area, for event `index`, starting from its `saved`
/// note.
#[component]
fn NoteText(index: usize, saved: String, disabled: bool, height: f64) -> Element {
    let state = use_context::<AppState>();
    let mut text = use_signal(|| saved.clone());
    // Each edit's number: only the last one's pause saves.
    let mut edits = use_signal(|| 0u64);
    rsx! {
        textarea {
            id: "move-note",
            class: "note-text",
            style: "height: {height}px;",
            disabled,
            placeholder: "A note on this move",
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
