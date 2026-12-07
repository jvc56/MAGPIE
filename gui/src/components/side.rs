use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::split_letters;

#[component]
pub fn SidePanel() -> Element {
    let state = use_context::<AppState>();
    let record = state.record.read().clone();
    let position = state.position();
    let distribution = state.distribution.read().clone();
    let cursor = *state.cursor.read();
    let (Some(record), Some(position)) = (record, position) else {
        return rsx! { aside { class: "side" } };
    };
    let events = record.events();
    let last_by = |player: usize| {
        events[..cursor.min(events.len())]
            .iter()
            .rev()
            .find(|event| event.player == player)
            .map(|event| format!("last {} {}", event.description, event.score))
            .unwrap_or_default()
    };
    let own_rack = split_letters(&state.rack.read());
    let unseen = distribution
        .as_ref()
        .map(|distribution| distribution.unseen(&position, &own_rack))
        .unwrap_or_default();
    let unseen_total: u32 = unseen.iter().map(|(_, count)| count).sum();
    let in_bag = unseen_total.saturating_sub(7);
    let note = match cursor.checked_sub(1) {
        Some(event) => record.note(event).to_string(),
        None => String::new(),
    };
    rsx! {
        aside { class: "side",
            div { class: "scores",
            for player in 0..2usize {
                div { class: if position.on_turn == player && !record.ended { "card score to-move" } else { "card score" },
                    div { class: "label",
                        if position.on_turn == player && !record.ended { "TO MOVE" } else { "{last_by(player)}" }
                    }
                    div { class: "score-row",
                        span {
                            span { class: "owner-swatch owner-{player}", "aria-hidden": "true" }
                            "{record.players[player]}"
                        }
                        span { "{position.scores[player]}" }
                    }
                }
            }
            }
            div { class: "card",
                div { class: "strong", "Unseen: {unseen_total} tiles" }
                div { class: "muted small", "{in_bag} in the bag, {unseen_total - in_bag} on the other rack" }
                div { class: "unseen mono",
                    for (letter, count) in unseen {
                        span { key: "{letter}", "{letter}{count}" }
                    }
                }
            }
            NotesBox { key: "{cursor}", cursor, note }
        }
    }
}

/// The note on the move that led to the shown position; keyed by the cursor,
/// so its draft starts over on every move.
#[component]
fn NotesBox(cursor: usize, note: String) -> Element {
    let state = use_context::<AppState>();
    let mut draft = use_signal(|| note.clone());
    let changed = *draft.read() != note;
    rsx! {
        label { class: "notes",
            "Notes on this move"
            textarea {
                rows: "5",
                disabled: cursor == 0,
                placeholder: if cursor == 0 { "Pick a move in the history to note it" } else { "" },
                value: "{draft}",
                oninput: move |event| draft.set(event.value()),
            }
            if changed {
                button { onclick: move |_| state.save_note(draft.read().clone()), "Save note" }
            }
        }
    }
}
