//! The analysis panel: a tab for each analysis (tabs.rs), each with its
//! results and settings, and in Moves the move box and Commit at the foot. A tab's analysis starts by itself when the tab is
//! chosen and the turn has what it needs, once a turn: results kept for the
//! turn show instead. Rerun runs a sim again. While Analyze game runs, the
//! turn it is analyzing shows its search in the tab of its kind, and the
//! other tabs say why they wait.

use crate::components::choices::ChoicesPanel;
use crate::components::rack::MoveBox;
use crate::components::settings::TabSettings;
use crate::state::AppState;
use crate::tabs::EngineTab;
use dioxus::prelude::*;

/// ↓ from a tab's title: the tab's list of plays takes the keyboard and
/// its own ↓, which goes to its first play; a tab without one (Infer) gives
/// the keyboard to the first thing in it that takes it.
const FIRST_PLAY: &str = r#"
const table = document.getElementById('choices-table');
if (table) {
  table.focus({preventScroll: true});
  table.dispatchEvent(new KeyboardEvent('keydown', {key: 'ArrowDown', code: 'ArrowDown', bubbles: true}));
} else {
  document.querySelector('.analysis-results :is(button, [tabindex="0"], input, select)')?.focus();
}
"#;

#[component]
pub fn EnginePanel() -> Element {
    let state = use_context::<AppState>();
    let shown = *state.analysis_tab.read();
    let running = *state.running_tab.read();
    // The tab Analyze game's search shows in, at the turn it is analyzing.
    let review_tab = state
        .game_analysis
        .read()
        .tab_at(state.game_tabs.read().live, *state.cursor.read());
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
    let offered: Vec<EngineTab> = EngineTab::ALL
        .into_iter()
        .filter(|tab| *tab != EngineTab::Solve || solve_offered)
        .collect();
    rsx! {
        div { class: "subtabs", role: "tablist", "aria-label": "Analyses",
            for tab in offered.iter().copied() {
                button {
                    key: "{tab:?}",
                    id: "subtab-{tab:?}",
                    role: "tab",
                    class: if shown == tab { "subtab active" } else { "subtab" },
                    "aria-selected": shown == tab,
                    // A click keeps the keyboard on the titles, for ← and →
                    // (↓ goes on to the plays); the tab shortcuts go
                    // straight to the plays (open_tab).
                    onclick: move |_| {
                        state.show_tab(tab);
                        document::eval(&format!(
                            "requestAnimationFrame(() => document.getElementById('subtab-{tab:?}')?.focus({{preventScroll: true}}));"
                        ));
                    },
                    // On a tab's title, ← and → show the tab beside it, the
                    // keyboard staying on the titles; ↓ goes to the first
                    // play in the tab's list.
                    onkeydown: {
                        let offered = offered.clone();
                        move |event: KeyboardEvent| {
                            if event.modifiers().ctrl() || event.modifiers().alt() || event.modifiers().meta() {
                                return;
                            }
                            let at = offered.iter().position(|offer| *offer == tab).unwrap_or(0);
                            let beside = match event.key() {
                                Key::ArrowLeft => Some((at + offered.len() - 1) % offered.len()),
                                Key::ArrowRight => Some((at + 1) % offered.len()),
                                Key::ArrowDown => {
                                    event.prevent_default();
                                    event.stop_propagation();
                                    document::eval(FIRST_PLAY);
                                    None
                                }
                                _ => None,
                            };
                            if let Some(beside) = beside {
                                event.prevent_default();
                                event.stop_propagation();
                                let next = offered[beside];
                                state.show_tab(next);
                                document::eval(&format!(
                                    "requestAnimationFrame(() => document.getElementById('subtab-{next:?}')?.focus());"
                                ));
                            }
                        }
                    },
                    match tab {
                        EngineTab::Moves => "Moves",
                        EngineTab::Sim => "Sim",
                        EngineTab::Infer => "Infer",
                        EngineTab::Threats => "Threats",
                        EngineTab::Solve => solve_label,
                    }
                    if running == Some(tab) || review_tab == Some(tab) {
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

/// A tab's name, as its title says it.
fn tab_name(state: &AppState, tab: EngineTab) -> &'static str {
    match tab {
        EngineTab::Moves => "Moves",
        EngineTab::Sim => "Sim",
        EngineTab::Infer => "Infer",
        EngineTab::Threats => "Threats",
        EngineTab::Solve if state.bag_tiles() == Some(0) => "Endgame",
        EngineTab::Solve => "PEG",
    }
}

/// Why the tab's analysis can't run here, when the turn can't have it, or
/// why the tab is empty.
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
        .map(|who| format!("{who} played all of their tiles, so there is nothing to infer."));
    let note = note.map(str::to_string);
    // A tab with nothing in it says why: another analysis running (one
    // runs at a time, and this tab's starts by itself once it ends), MAGPIE
    // choosing its move, or no rack to analyze.
    let empty = {
        let sim = state.sim.read();
        state.choices.read().is_empty()
            && !sim.running
            && sim.ended.is_none()
            && !(tab == EngineTab::Infer && state.inference.read().is_some())
    };
    let running = *state.running_tab.read();
    let quiet = !empty || over.is_some() || whole_rack.is_some() || note.is_some();
    // What the tab needs that the turn hasn't got, first: waiting for
    // another analysis to end would change nothing.
    let idle_reason = if quiet {
        None
    } else if !has_rack && matches!(tab, EngineTab::Moves | EngineTab::Sim | EngineTab::Solve) {
        Some("No rack yet: type or draw one to see its plays.")
    } else if tab == EngineTab::Infer && *state.cursor.read() == 0 {
        Some("Nothing to infer yet: there is no play before this turn.")
    } else if running.is_none() && *state.thinking.read() {
        Some("MAGPIE is choosing its move; analysis waits until it has played.")
    } else {
        None
    };
    // Analyze game has the engine: the tab its search shows in has it, and
    // the others wait for it to end.
    let review_tab = state
        .game_analysis
        .read()
        .tab_at(state.game_tabs.read().live, *state.cursor.read());
    let review_waits =
        state.review.read().is_some() && !quiet && idle_reason.is_none() && review_tab != Some(tab);
    let waiting = running
        .filter(|other| !quiet && idle_reason.is_none() && *other != tab)
        .map(|other| {
            (
                other,
                format!(
                    "{} is running, so {} waits: it starts here when that ends.",
                    tab_name(&state, other),
                    tab_name(&state, tab)
                ),
            )
        });
    rsx! {
        if review_waits {
            div { class: "action-bar tab-waiting", role: "status",
                span { class: "muted",
                    "Analyze game is running, so {tab_name(&state, tab)} can't run until it ends."
                }
                if let Some(other) = review_tab {
                    button {
                        title: "Show the search Analyze game is running on this turn",
                        onclick: move |_| state.show_tab(other),
                        "Show {tab_name(&state, other)}"
                    }
                }
                button {
                    title: "Stop Analyze game, keeping the turns it has graded",
                    onclick: move |_| state.stop_review(),
                    "Stop analysis"
                }
            }
        }
        if let Some((other, text)) = waiting {
            div { class: "action-bar tab-waiting", role: "status",
                span { class: "muted", "{text}" }
                button {
                    title: "Show the analysis that is running",
                    onclick: move |_| state.show_tab(other),
                    "Show {tab_name(&state, other)}"
                }
                button {
                    title: "Stop it; this tab's analysis then starts",
                    onclick: move |_| state.stop(),
                    "Stop it"
                }
            }
        }
        if let Some(reason) = idle_reason {
            // Centered and bold, as the tabs' other notes on why they can't run.
            div { class: "action-bar game-over", role: "status", "{reason}" }
        }
        if let Some(over) = over {
            div { class: "action-bar game-over", role: "status", "{over}" }
        }
        if let Some(whole_rack) = whole_rack {
            div { class: "action-bar game-over strong", role: "status", "{whole_rack}" }
        }
        if let Some(note) = note {
            div { class: "action-bar muted small", "{note}" }
        }
    }
}
