//! The controls for editing a position (editor.rs), in place of the move
//! box and rack while the board is being edited.

use crate::editor::rack_from_text;
use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::join_letters;

#[component]
pub fn EditPanel() -> Element {
    let state = use_context::<AppState>();
    let mut editing = state.editing;
    let Some(edit) = state.editing.read().clone() else {
        return rsx! {};
    };
    let players = state
        .record
        .read()
        .as_ref()
        .map(|record| record.players.clone())
        .unwrap_or_else(|| state.settings.read().players.clone());
    let lexica = state.lexica.read().clone();
    let busy = *state.busy.read();
    let position = edit.position.clone();
    let owner_value = match edit.owner {
        Some(owner) => owner.to_string(),
        None => "unknown".into(),
    };
    let cursor_tile = edit
        .cursor
        .and_then(|(row, col, _)| position.tile(row, col).cloned());
    rsx! {
        section { class: "edit-panel", "aria-label": "Edit the position",
            p { class: "muted small",
                "Tap a square, then type: a letter puts a tile, Shift and a letter a blank; Backspace and Delete take tiles off, arrows move, Space turns."
            }
            div { class: "edit-grid",
                for player in 0..2usize {
                    fieldset { key: "{player}",
                        legend {
                            span {
                                class: "owner-swatch owner-{player}",
                                "aria-hidden": "true",
                            }
                            "{players[player]}"
                        }
                        label {
                            "Rack"
                            input {
                                class: "mono",
                                value: "{join_letters(&position.racks[player])}",
                                maxlength: "20",
                                onchange: move |event| {
                                    let rack = rack_from_text(&event.value());
                                    state.change_edit(|position, _| position.racks[player] = rack);
                                },
                            }
                        }
                        label {
                            "Score"
                            input {
                                r#type: "number",
                                value: "{position.scores[player]}",
                                onchange: move |event| {
                                    if let Ok(score) = event.value().trim().parse::<i32>() {
                                        state.change_edit(|position, _| position.scores[player] = score);
                                    }
                                },
                            }
                        }
                        label { class: "check",
                            input {
                                r#type: "radio",
                                name: "on-turn",
                                checked: position.on_turn == player,
                                onchange: move |_| state.change_edit(|position, _| position.on_turn = player),
                            }
                            "On turn (moves first from here)"
                        }
                    }
                }
                fieldset {
                    legend { "Tiles" }
                    label {
                        "Tiles typed belong to"
                        select {
                            value: "{owner_value}",
                            onchange: move |event| {
                                let owner = event.value().parse::<usize>().ok();
                                if let Some(edit) = editing.write().as_mut() {
                                    edit.owner = owner;
                                }
                            },
                            option { value: "0", "{players[0]}" }
                            option { value: "1", "{players[1]}" }
                            option { value: "unknown", "Unknown" }
                        }
                    }
                    button {
                        disabled: cursor_tile.is_none(),
                        title: "Give the tile at the cursor to the player chosen above",
                        onclick: move |_| state.assign_owner(edit.owner),
                        "Assign the tile at the cursor"
                    }
                    label {
                        "Lexicon"
                        select {
                            value: "{edit.lexicon}",
                            onchange: move |event| {
                                let lexicon = event.value();
                                state.change_edit(|_, current| *current = lexicon);
                            },
                            crate::components::lexicons::LexiconOptions {
                                lexica: lexica.iter().map(|lexicon| lexicon.name.clone()).collect::<Vec<_>>(),
                                selected: edit.lexicon.clone(),
                            }
                        }
                    }
                }
            }
            if let Some(error) = edit.error.as_ref() {
                p { class: "error", role: "alert", "{error}" }
            }
            div { class: "actions",
                button {
                    disabled: edit.undo.is_empty(),
                    onclick: move |_| state.undo_edit(),
                    "Undo edit"
                }
                button { onclick: move |_| state.clear_edit_board(), "Clear board" }
                span { class: "spacer" }
                button { onclick: move |_| state.cancel_edit(), "Cancel" }
                button {
                    class: "primary",
                    disabled: busy,
                    title: "Start a game from this position; Undo game change goes back",
                    onclick: move |_| state.apply_edit(),
                    "Use this position"
                }
            }
        }
    }
}
