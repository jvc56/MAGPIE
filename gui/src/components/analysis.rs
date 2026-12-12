//! The analysis panel: a tab for each analysis (tabs.rs), each with its
//! results and settings, and in Moves the move box and Commit at the foot. A tab's analysis starts by itself when the tab is
//! chosen and the turn has what it needs, once a turn: results kept for the
//! turn show instead. Rerun runs a sim again.

use crate::components::choices::ChoicesPanel;
use crate::components::rack::MoveBox;
use crate::components::settings::TabSettings;
use crate::state::AppState;
use crate::tabs::EngineTab;
use dioxus::prelude::*;

#[component]
pub fn EnginePanel() -> Element {
    let state = use_context::<AppState>();
    let shown = *state.analysis_tab.read();
    let running = *state.running_tab.read();
    use_effect(move || {
        state.watch_auto_start();
        // Started apart from the effect, which then watches only the above.
        spawn(async move { state.auto_start() });
    });
    let bag = state.bag_tiles();
    let solve_label = if bag == Some(0) { "Endgame" } else { "PEG" };
    // The PEG or Endgame tab only where its solvers can run (or while it
    // has results); shown where it isn't, Moves takes its place.
    let solve_offered = state.solve_tab_offered();
    use_effect(move || {
        if *state.analysis_tab.read() == EngineTab::Solve && !state.solve_tab_offered() {
            spawn(async move { state.show_tab(EngineTab::Moves) });
        }
    });
    rsx! {
        div { class: "subtabs", role: "tablist", "aria-label": "Analyses",
            for tab in EngineTab::ALL.into_iter().filter(|tab| *tab != EngineTab::Solve || solve_offered) {
                button {
                    key: "{tab:?}",
                    role: "tab",
                    class: if shown == tab { "subtab active" } else { "subtab" },
                    "aria-selected": shown == tab,
                    onclick: move |_| state.show_tab(tab),
                    match tab {
                        EngineTab::Moves => "Moves",
                        EngineTab::Sim => "Sim",
                        EngineTab::Infer => "Infer",
                        EngineTab::Threats => "Threats",
                        EngineTab::Solve => solve_label,
                    }
                    if running == Some(tab) {
                        span { class: "running-dot", title: "Running", "aria-label": "running" }
                    }
                }
            }
        }
        div { class: "analysis-results", role: "tabpanel",
            ActionBar { tab: shown }
            ChoicesPanel { tab: shown }
        }
        TabSettings { tab: shown }
        // The move typed, and Commit, under the moves.
        if shown == EngineTab::Moves {
            div { class: "tab-move", MoveBox {} }
        }
    }
}

/// Why the tab's analysis can't run here, when the turn can't have it.
#[component]
fn ActionBar(tab: EngineTab) -> Element {
    let state = use_context::<AppState>();
    let bag = state.bag_tiles();
    let has_rack = !state.rack.read().is_empty();
    // At the game's end there is nothing to analyze.
    let over = state.game_over_here().then(|| match state.played_out_by() {
        Some(who) => format!("The game is over: {who} played out."),
        None => "The game is over.".to_string(),
    });
    let note = match tab {
        _ if over.is_some() => None,
        EngineTab::Solve if has_rack && bag.is_some_and(|tiles| tiles > 4) => Some(
            "The PEG solver needs 1 to 4 tiles in the bag (with 5 to 7, only over picked plays that each leave 4 or fewer), and the endgame solver an empty bag.",
        ),
        _ => None,
    };
    // A play of every tile kept nothing to infer.
    let whole_rack = (tab == EngineTab::Infer && over.is_none())
        .then(|| state.played_whole_rack())
        .flatten()
        .map(|who| format!("{who} played all seven of their tiles, so they kept none: there is nothing to infer."));
    let note = note.map(str::to_string).or(whole_rack);
    rsx! {
        if let Some(over) = over {
            div { class: "action-bar game-over", role: "status", "{over}" }
        }
        if let Some(note) = note {
            div { class: "action-bar muted small", "{note}" }
        }
    }
}
