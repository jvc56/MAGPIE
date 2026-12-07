use crate::state::{next_seed, AppState};
use dioxus::prelude::*;

#[component]
pub fn RackBar() -> Element {
    let state = use_context::<AppState>();
    let mut editing = use_signal(|| false);
    let mut draft = use_signal(String::new);
    let mut rack = state.rack;
    let letters = state.rack_letters();
    let distribution = state.distribution.read().clone();
    let on_turn_name = {
        let record = state.record.read();
        let position = state.position();
        match (record.as_ref(), position) {
            (Some(record), Some(position)) => record.players[position.on_turn].clone(),
            _ => String::new(),
        }
    };
    let ended = state
        .record
        .read()
        .as_ref()
        .is_some_and(|record| record.ended);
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
                    if letters.is_empty() {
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
                            rsx! {
                                span { key: "{index}", class: if blank { "rack-tile blank" } else { "rack-tile" },
                                    span { class: "letter", "{letter}" }
                                    span { class: "value", "{value}" }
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
