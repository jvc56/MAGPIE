pub mod analysis;
pub mod board;
pub mod board_layouts;
pub mod choices;
pub mod dialogs;
pub mod game_analysis;
pub mod game_tabs;
pub mod guide;
pub mod history;
pub mod lexicons;
pub mod new_game;
pub mod peg_outcomes;
pub mod peg_progress;
pub mod player_report;
pub mod rack;
pub mod settings;
pub mod side;
pub mod summary;
pub mod toolbar;
pub mod zen;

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
    let mut parts: Vec<String> = Vec::new();
    if let Some(record) = record.as_ref() {
        parts.push(record.lexicon.clone());
        if let Some(layout) = &record.layout {
            parts.push(format!("Board: {}", layout.name));
        }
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
    let magpie = state.magpie_thinking.read().clone();
    if magpie.is_none() && *state.thinking.read() {
        parts.push("MAGPIE is thinking…".into());
    } else if magpie.is_none() && state.human_to_move() {
        parts.push("Your move".into());
    }
    if let Some(running) = state.running_status() {
        parts.push(match running.kind {
            crate::state::AnalysisKind::Sim => format!(
                "Simulating · {} iterations · {:.0} s",
                running.iterations, running.seconds
            ),
            // An endgame's search time stops once it has searched to the
            // end, while the lines after the best are solved.
            kind => format!(
                "{}: running · {:.0} s",
                kind.name(),
                // The analysis's own clock, its pauses left out.
                if running.elapsed > 0.0 {
                    running.elapsed
                } else {
                    running.seconds
                }
            ),
        });
    }
    if crate::platform::MOCK_ENGINE {
        parts.push("Mock engine".into());
    }
    let text = parts.join(" · ");
    let watching = state.annotation.read().watching;
    let mut dialog = state.dialog;
    rsx! {
        footer { class: "status",
            // Live and Annotating, at the bar's left, leaving the top bar to
            // the game tabs.
            crate::live::LiveChip {}
            // Annotation mode's watch, while it runs.
            if watching {
                button {
                    class: "annotation-chip",
                    title: "Streaming mode is writing the stream's files as the game changes. Open its settings.",
                    onclick: move |_| dialog.set(Some(crate::state::Dialog::Settings(crate::state::SettingsSection::Annotation))),
                    span { class: "annotation-dot", "aria-hidden": "true" }
                    "Streaming"
                }
            }
            crate::contribute::ContributeChip {}
            // MAGPIE's search for its move, in short: the Engine panel's
            // MAGPIE tab has the whole.
            if let Some(thinking) = magpie {
                span { class: "status-magpie", title: "MAGPIE is choosing its move: the Engine panel's MAGPIE tab says more",
                    span { class: "magpie-dot", "aria-hidden": "true" }
                    if thinking.inferring() {
                        "MAGPIE: {thinking.clock()}"
                    } else {
                        "MAGPIE: {thinking.doing()}, {thinking.clock()}"
                    }
                    if let Some(share) = thinking.share() {
                        span { class: "magpie-bar small", "aria-hidden": "true",
                            span { style: "width: {share * 100.0:.1}%;" }
                        }
                    }
                }
            }
            span { class: "status-text", "{text}" }
        }
    }
}
