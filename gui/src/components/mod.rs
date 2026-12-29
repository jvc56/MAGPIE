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
pub mod solve_mark;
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
            parts.push(tr!("Board: {name}", name = layout.name));
        }
        parts.push(tr!(
            "Turn {turn} of {turns}",
            turn = cursor + 1,
            turns = record.event_count() + 1
        ));
        if record.ended && cursor >= record.event_count() {
            parts.push(tr!("Game over").into());
        }
    } else if state.engine.read().is_none() && state.engine_error.read().is_none() {
        parts.push(tr!("Starting the engine…").into());
    }
    if let Some(progress) = *state.review.read() {
        parts.push(trn!(
            "Analyzing the game: {done} of {n} turn",
            "Analyzing the game: {done} of {n} turns",
            progress.total,
            done = progress.done
        ));
    }
    let magpie = state.magpie_thinking.read().clone();
    if magpie.is_none() && *state.thinking.read() {
        parts.push(tr!("MAGPIE is thinking…").into());
    } else if magpie.is_none() && state.human_to_move() {
        parts.push(tr!("Your move").into());
    }
    if let Some(running) = state.running_status() {
        parts.push(match running.kind {
            // i18n: s: seconds.
            crate::state::AnalysisKind::Sim => trn!(
                "Simulating · {n} iteration · {seconds} s",
                "Simulating · {n} iterations · {seconds} s",
                running.iterations,
                seconds = format!("{:.0}", running.seconds)
            ),
            // An endgame's search time stops once it has searched to the
            // end, while the lines after the best are solved.
            // i18n: {analysis} is Endgame, PEG or Inference; s: seconds.
            kind => tr!(
                "{analysis}: running · {seconds} s",
                analysis = kind.name(),
                // The analysis's own clock, its pauses left out.
                seconds = format!(
                    "{:.0}",
                    if running.elapsed > 0.0 {
                        running.elapsed
                    } else {
                        running.seconds
                    }
                )
            ),
        });
    }
    if crate::platform::MOCK_ENGINE {
        parts.push(tr!("Mock engine").into());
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
                    title: tr!("Streaming mode is writing the stream's files as the game changes. Open its settings."),
                    onclick: move |_| dialog.set(Some(crate::state::Dialog::Settings(crate::state::SettingsSection::Annotation))),
                    span { class: "annotation-dot", "aria-hidden": "true" }
                    // i18n: a chip in the status bar: streaming mode is on.
                    {tr!("Streaming")}
                }
            }
            crate::contribute::ContributeChip {}
            // MAGPIE's search for its move, in short: the Engine panel's
            // MAGPIE tab has the whole.
            if let Some(thinking) = magpie {
                span { class: "status-magpie", title: tr!("MAGPIE is choosing its move: the Engine panel's MAGPIE tab says more"),
                    span { class: "magpie-dot", "aria-hidden": "true" }
                    if thinking.inferring() {
                        // i18n: MAGPIE's search for its move: {clock} is its time, as "3.2s of up to 10s".
                        {tr!("MAGPIE: {clock}", clock = thinking.clock())}
                    } else {
                        // i18n: MAGPIE's search for its move: {doing} as "simming", {clock} its time, as "3.2s of up to 10s".
                        {tr!("MAGPIE: {doing}, {clock}", doing = thinking.doing(), clock = thinking.clock())}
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
