use crate::state::{next_seed, AppState};
use dioxus::prelude::*;

#[component]
pub fn RackBar() -> Element {
    let state = use_context::<AppState>();
    let mut editing = use_signal(|| false);
    let mut draft = use_signal(String::new);
    let mut rack = state.rack;
    let letters = state.remaining_rack();
    let held = state.held.read().clone();
    let distribution = state.distribution.read().clone();
    let on_turn_name = {
        let record = state.record.read();
        let position = state.position();
        match (record.as_ref(), position) {
            // Against MAGPIE, the rack shown is always the human's.
            (Some(record), Some(position)) => {
                let seat = state
                    .session()
                    .map_or(position.on_turn, |session| session.human);
                record.players[seat].clone()
            }
            _ => String::new(),
        }
    };
    // A finished game takes no move at its end; earlier turns still can.
    let ended = state
        .record
        .read()
        .as_ref()
        .is_some_and(|record| record.ended && *state.cursor.read() >= record.event_count());
    rsx! {
        div { class: "rack-bar", "aria-label": "{on_turn_name}'s rack",
            if *editing.read() {
                form {
                    class: "rack-form",
                    onsubmit: move |event| {
                        event.prevent_default();
                        let text: String = draft.read().split_whitespace().collect::<String>().to_uppercase();
                        rack.set(text);
                        editing.set(false);
                        state.generate();
                    },
                    input {
                        class: "mono",
                        autocomplete: "off",
                        spellcheck: "false",
                        "aria-label": "Rack",
                        placeholder: "AEINRST or ?",
                        value: "{draft}",
                        autofocus: true,
                        oninput: move |event| draft.set(event.value()),
                    }
                    button { class: "primary", r#type: "submit", "Set" }
                    button { r#type: "button", onclick: move |_| editing.set(false), "Cancel" }
                }
            } else {
                div { class: "rack", "aria-label": "Rack",
                    if rack.read().is_empty() {
                        span { class: "muted small", "Unknown — set it to analyse" }
                    }
                    for (index, letter) in letters.iter().enumerate() {
                        {
                            let blank = letter == "?";
                            let value = distribution
                                .as_ref()
                                .filter(|_| !blank)
                                .map(|distribution| distribution.tile_score(letter, false).to_string())
                                .unwrap_or_default();
                            // One held tile of its letter is marked, the first.
                            let is_held = held.as_ref() == Some(letter)
                                && letters.iter().position(|other| other == letter) == Some(index);
                            let mut class = String::from("rack-tile");
                            if blank {
                                class.push_str(" blank");
                            }
                            if is_held {
                                class.push_str(" held");
                            }
                            let tapped = letter.clone();
                            rsx! {
                                button {
                                    key: "{index}",
                                    r#type: "button",
                                    class: "{class}",
                                    "aria-pressed": is_held,
                                    "data-rack-index": "{index}",
                                    onclick: move |_| state.tap_rack_tile(tapped.clone()),
                                    // Named in words; the tile's face is hidden.
                                    span { class: "visually-hidden",
                                        if blank { "Blank" } else { "{letter}, {value} points" }
                                    }
                                    span { class: "letter", "aria-hidden": "true", "{letter}" }
                                    span { class: "value", "aria-hidden": "true", "{value}" }
                                }
                            }
                        }
                    }
                }
                span { class: "spacer" }
                button {
                    disabled: ended,
                    onclick: move |_| {
                        draft.set(rack.read().clone());
                        editing.set(true);
                    },
                    "Set rack"
                }
                button {
                    disabled: letters.len() < 2,
                    onclick: move |_| {
                        next_seed(state.shuffle_seed);
                    },
                    "Shuffle"
                }
            }
        }
    }
}
