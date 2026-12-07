pub mod board;
pub mod choices;
pub mod dialogs;
pub mod edit_panel;
pub mod history;
pub mod lexicons;
pub mod peg_outcomes;
pub mod rack;
pub mod settings;
pub mod side;
pub mod toolbar;

use crate::state::AppState;
use dioxus::prelude::*;

/// Whether a key press activates a focused row, as a click does: Enter or
/// Space.
pub fn activates(event: &KeyboardEvent) -> bool {
    match event.key() {
        Key::Enter => true,
        Key::Character(text) => text == " ",
        _ => false,
    }
}

#[component]
pub fn StatusBar() -> Element {
    let state = use_context::<AppState>();
    let record = state.record.read();
    let cursor = *state.cursor.read();
    let sim = state.sim.read().clone();
    let mut parts: Vec<String> = Vec::new();
    if let Some(record) = record.as_ref() {
        parts.push(record.lexicon.clone());
        parts.push(format!(
            "Turn {} of {}",
            cursor + 1,
            record.event_count() + 1
        ));
        if record.ended && cursor >= record.event_count() {
            parts.push("Game over".into());
        }
    } else if state.engine.read().is_none() && state.engine_error.read().is_none() {
        parts.push("Starting the engine…".into());
    }
    if let Some(progress) = *state.review.read() {
        parts.push(format!(
            "Analyzing the game: {} of {} turns",
            progress.done, progress.total
        ));
    }
    if *state.thinking.read() {
        parts.push("MAGPIE is thinking…".into());
    } else if state.human_to_move() {
        parts.push("Your move".into());
    }
    if sim.running {
        parts.push(format!(
            "Simulating {} plays · {} iterations",
            state.choices.read().len(),
            sim.iterations
        ));
    } else if let Some(ended) = sim.ended {
        parts.push(ended);
    }
    if crate::platform::MOCK_ENGINE {
        parts.push("Mock engine".into());
    }
    let text = parts.join(" · ");
    rsx! {
        footer { class: "status", "{text}" }
    }
}
