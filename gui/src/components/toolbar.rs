use crate::state::{AppState, Dialog};
use dioxus::prelude::*;

#[component]
pub fn MenuBar() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    rsx! {
        nav { class: "menubar", "aria-label": "Menu",
            button { onclick: move |_| dialog.set(Some(Dialog::NewGame)), "New game…" }
            button { onclick: move |_| dialog.set(Some(Dialog::OpenGcg)), "Open GCG…" }
            button { onclick: move |_| dialog.set(Some(Dialog::ExportGcg)), "Export GCG…" }
            button { onclick: move |_| dialog.set(Some(Dialog::Share)), "Share…" }
            button {
                disabled: state.editing.read().is_some() || state.play.read().is_some(),
                title: "Edit the board, racks and scores, and start from there",
                onclick: move |_| state.start_edit(),
                "Edit position"
            }
            button { onclick: move |_| state.challenge(), "Challenge last move" }
            button { onclick: move |_| dialog.set(Some(Dialog::Lexicons)), "Lexicons…" }
            span { class: "spacer" }
            button { onclick: move |_| dialog.set(Some(Dialog::About)), "About" }
        }
    }
}

#[component]
pub fn Toolbar() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    // While MAGPIE thinks, its search has the engine (D16).
    let busy = *state.busy.read() || *state.thinking.read() || state.review.read().is_some();
    let ready = state.record.read().is_some();
    let running = state.sim.read().running;
    let endgame = state.bag_is_empty();
    let pre_endgame = state.in_pre_endgame();
    let cursor = *state.cursor.read();
    let count = state
        .record
        .read()
        .as_ref()
        .map_or(0, |record| record.event_count());
    rsx! {
        div { class: "toolbar",
            button { class: "new-game", onclick: move |_| dialog.set(Some(Dialog::NewGame)), "New game" }
            button { disabled: !ready || busy, onclick: move |_| state.generate(), "Generate choices" }
            if running {
                button { class: "primary", onclick: move |_| state.stop(),
                    if state.review.read().is_some() { "Stop review" } else { "Stop" }
                }
            } else {
                if endgame {
                    button {
                        class: "primary",
                        disabled: !ready || busy,
                        title: "The bag is empty: search the endgame exactly",
                        onclick: move |_| state.solve_endgame(),
                        "Solve endgame"
                    }
                } else {
                    button { class: "primary", disabled: !ready || busy, onclick: move |_| state.simulate(), "Simulate" }
                    button {
                        disabled: !ready || busy || cursor == 0,
                        title: "Infer what the player who just moved kept, from their play",
                        onclick: move |_| state.infer(),
                        "Infer"
                    }
                    if pre_endgame {
                        button {
                            disabled: !ready || busy,
                            title: "1 to 4 tiles in the bag: solve every order they can be drawn in",
                            onclick: move |_| state.solve_pre_endgame(),
                            "Solve pre-endgame"
                        }
                    }
                }
            }
            span { class: "spacer" }
            button { disabled: busy || cursor == 0, title: "Start", "aria-label": "Start", onclick: move |_| state.visit(0), "«" span { class: "nav-label", " Start" } }
            button { disabled: busy || cursor == 0, title: "Back", "aria-label": "Back", onclick: move |_| state.visit(cursor.saturating_sub(1)), "◀" span { class: "nav-label", " Back" } }
            button { disabled: busy || cursor >= count, title: "Forward", "aria-label": "Forward", onclick: move |_| state.visit(cursor + 1), span { class: "nav-label", "Forward " } "▶" }
            button { disabled: busy || cursor >= count, title: "End", "aria-label": "End", onclick: move |_| state.visit(count), span { class: "nav-label", "End " } "»" }
        }
    }
}
