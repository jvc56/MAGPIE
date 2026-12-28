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
pub(crate) const FIRST_PLAY: &str = r#"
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
    // The PEG or Endgame tab only where its solvers can run (or while it
    // has results); shown where it isn't, Moves takes its place.
    let solve_offered = state.solve_tab_offered();
    // In the endgame the Endgame tab takes the Sim tab's place.
    let sim_offered = state.sim_tab_offered();
    use_effect(move || {
        let tab = *state.analysis_tab.read();
        if tab == EngineTab::Solve && !state.solve_tab_offered() {
            spawn(async move { state.show_tab(EngineTab::Moves) });
        } else if tab == EngineTab::Sim && !state.sim_tab_offered() {
            spawn(async move { state.show_tab(EngineTab::Solve) });
        }
    });
    let offered: Vec<EngineTab> = EngineTab::ALL
        .into_iter()
        .filter(|tab| *tab != EngineTab::Solve || solve_offered)
        .filter(|tab| *tab != EngineTab::Sim || sim_offered)
        .collect();
    // While MAGPIE chooses its move, its own tab, first and shown, until
    // another tab is chosen for this move.
    let mut left_magpie = use_signal(|| None::<f64>);
    let magpie = state.magpie_thinking.read().clone();
    let magpie_shown = magpie
        .as_ref()
        .is_some_and(|thinking| *left_magpie.read() != Some(thinking.started_ms));
    let magpie_started = magpie.as_ref().map(|thinking| thinking.started_ms);
    rsx! {
        div { class: "subtabs", role: "tablist", "aria-label": tr!("Analyses"),
            if let Some(started) = magpie_started {
                button {
                    id: "subtab-Magpie",
                    role: "tab",
                    class: if magpie_shown { "subtab magpie active" } else { "subtab magpie" },
                    "aria-selected": magpie_shown,
                    title: tr!("What MAGPIE is doing to choose its move"),
                    onclick: move |_| {
                        if *left_magpie.peek() == Some(started) {
                            left_magpie.set(None);
                        }
                    },
                    "MAGPIE"
                    span { class: "running-dot magpie-dot", title: tr!("Thinking"), "aria-label": tr!("thinking") }
                }
            }
            for tab in offered.iter().copied() {
                button {
                    key: "{tab:?}",
                    id: "subtab-{tab:?}",
                    role: "tab",
                    class: if shown == tab && !magpie_shown { "subtab active" } else { "subtab" },
                    "aria-selected": shown == tab && !magpie_shown,
                    // A click keeps the keyboard on the titles, for ← and →
                    // (↓ goes on to the plays), as the tab shortcuts do
                    // (open_tab).
                    onclick: move |_| {
                        left_magpie.set(magpie_started);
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
                    {tab_name(&state, tab)}
                    if running == Some(tab) || review_tab == Some(tab) {
                        span { class: "running-dot", title: tr!("Running"), "aria-label": tr!("running") }
                    }
                }
            }
        }
        if let (Some(thinking), true) = (magpie, magpie_shown) {
            div { class: "analysis-results", role: "tabpanel",
                MagpieThinking { thinking }
            }
        } else {
            div { class: "analysis-results", role: "tabpanel",
                ActionBar { tab: shown }
                ChoicesPanel { tab: shown }
            }
            TabSettings { tab: shown }
            // The move typed, and Commit, under the moves.
            if shown == EngineTab::Moves {
                div { class: "tab-move",
                    MoveBox {}
                    super::rack::LetterHelp {}
                }
            }
        }
    }
}

/// The MAGPIE tab: the search MAGPIE runs for its move, its settings, its
/// time against its budget, and Play now.
#[component]
fn MagpieThinking(thinking: crate::play::Thinking) -> Element {
    use crate::state::AnalysisKind;
    let state = use_context::<AppState>();
    let heading = match thinking.kind {
        AnalysisKind::Endgame => tr!("Solving the endgame").to_string(),
        AnalysisKind::Peg => match thinking.bag {
            Some(bag) => trn!(
                "Solving the pre-endgame, {n} tile in the bag",
                "Solving the pre-endgame, {n} tiles in the bag",
                bag
            ),
            None => tr!("Solving the pre-endgame").to_string(),
        },
        // i18n: MAGPIE (the app's player) is simulating the best plays it found.
        _ => tr!("Simming its best plays").to_string(),
    };
    let mut chips: Vec<String> = Vec::new();
    match thinking.kind {
        AnalysisKind::Endgame | AnalysisKind::Peg => {
            // A pre-endgame solve's count starts again at each stage,
            // which solves the plays the stage before ranked best, deeper.
            match (thinking.solved, thinking.stage) {
                (Some((done, total)), Some(stage)) => {
                    // i18n: a pre-endgame solve's stage, each solving the plays the stage before ranked best, deeper.
                    chips.push(tr!(
                        "stage {stage}: {done} of {total} plays solved",
                        stage,
                        done,
                        total
                    ));
                }
                (Some((done, total)), None) => {
                    chips.push(tr!("{done} of {total} plays solved", done, total))
                }
                _ => {}
            }
            chips.push(match thinking.depth {
                Some(depth) => tr!("depth {depth}", depth),
                None => tr!("searching").to_string(),
            });
        }
        _ => {
            chips.push(
                if thinking.infers {
                    tr!("may infer your rack")
                } else {
                    tr!("no inference")
                }
                .to_string(),
            );
        }
    }
    if thinking.on_clock {
        // i18n: MAGPIE is using its game clock's time, not a set time per move.
        chips.push(tr!("on its clock").to_string());
    }
    let share = thinking.share();
    let last_move = state
        .magpie_report
        .read()
        .as_ref()
        .map(crate::play::describe_report);
    rsx! {
        div { class: "magpie-thinking", "aria-live": "off",
            h3 { "{heading}" }
            div { class: "magpie-chips",
                for (index, chip) in chips.into_iter().enumerate() {
                    span { key: "{index}", class: "chip", "{chip}" }
                }
            }
            if let Some(share) = share {
                div {
                    class: "magpie-bar",
                    role: "progressbar",
                    "aria-label": tr!("MAGPIE's time"),
                    "aria-valuemin": "0",
                    "aria-valuemax": "{thinking.budget}",
                    "aria-valuenow": "{thinking.elapsed:.0}",
                    span { style: "width: {share * 100.0:.1}%;" }
                }
            }
            div { class: "magpie-time",
                span { class: "mono", "{thinking.clock()}" }
                if thinking.on_clock {
                    span { {tr!("as long as its clock allows")} }
                } else if thinking.budget == 0 {
                    span { {tr!("with no time limit")} }
                }
                button {
                    class: "magpie-play-now",
                    r#type: "button",
                    title: tr!("Stop MAGPIE's search now: it plays the best play it has found so far"),
                    disabled: state.magpie_search.read().is_none(),
                    onclick: move |_| state.play_now(),
                    {tr!("Play now")}
                }
            }
            if let Some(last_move) = last_move {
                div { class: "magpie-last-move",
                    // i18n: Then how MAGPIE chose the move it played last.
                    {tr!("Its last move: {how}", how = last_move)}
                }
            }
        }
    }
}

/// A tab's name, as its title says it.
fn tab_name(state: &AppState, tab: EngineTab) -> &'static str {
    match tab {
        EngineTab::Moves => trc!("tab", "Moves"),
        // i18n: the tab of simulations (sims) of the best plays.
        EngineTab::Sim => trc!("tab", "Sim"),
        // i18n: the tab inferring what the opponent kept, from their last play.
        EngineTab::Infer => trc!("tab", "Infer"),
        EngineTab::Threats => trc!("tab", "Threats"),
        EngineTab::Solve if state.bag_tiles() == Some(0) => trc!("tab", "Endgame"),
        // i18n: the pre-endgame solver's tab (PEG: pre-endgame), where 1 to 7 tiles are in the bag.
        EngineTab::Solve => trc!("tab", "PEG"),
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
        // i18n: {player} is a player's name; to play out is to play one's last tiles, ending the game.
        Some(who) => tr!("The game is over: {player} played out.", player = who),
        None => tr!("The game is over.").to_string(),
    });
    let note = match tab {
        _ if over.is_some() => None,
        EngineTab::Solve if has_rack && bag.is_some_and(|tiles| tiles > crate::game_analysis::PEG_MAX_SOLVE_BAG) => Some(
            tr!("The PEG solver needs 1 to 7 tiles in the bag, and the endgame solver needs an empty bag."),
        ),
        EngineTab::Solve if has_rack && bag.is_some_and(|tiles| tiles > crate::game_analysis::PEG_MAX_BAG) => Some(
            tr!("With 5 to 7 tiles in the bag, the PEG solver solves the plays that leave at most 1 tile in it, as the command line's peg does. To solve other plays that leave 4 or fewer, select them in Moves or Sim and choose Solve."),
        ),
        _ => None,
    };
    // A play of every tile kept nothing to infer.
    let whole_rack = (tab == EngineTab::Infer && over.is_none())
        .then(|| state.played_whole_rack())
        .flatten()
        .map(|who| {
            tr!(
                "{player} played all of their tiles, so there is nothing to infer.",
                player = who
            )
        });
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
        Some(tr!("No rack yet."))
    } else if tab == EngineTab::Infer && *state.cursor.read() == 0 {
        Some(tr!(
            "Nothing to infer yet: there is no play before this turn."
        ))
    } else if running.is_none() && *state.thinking.read() {
        Some(tr!(
            "MAGPIE is choosing its move; analysis waits until it has played."
        ))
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
                // i18n: {tab} and {other} are the names of the analysis panel's tabs (Moves, Sim…).
                tr!(
                    "{tab} waits while {other} is running.",
                    tab = tab_name(&state, tab),
                    other = tab_name(&state, other)
                ),
            )
        });
    // A tab set not to start by itself (Settings) starts from its button,
    // alone in the tab.
    let manual = !quiet
        && idle_reason.is_none()
        && running.is_none()
        && state.review.read().is_none()
        && state.session().is_none()
        && !state.starts_by_itself(tab)
        && state.can_start_tab(tab);
    let start_label = match tab {
        EngineTab::Sim => trc!("verb", "Sim"),
        EngineTab::Infer => trc!("verb", "Infer"),
        _ => trc!("verb", "Solve"),
    };
    rsx! {
        if manual {
            div { class: "action-bar tab-waiting tab-start",
                button {
                    class: "primary",
                    title: tr!("Run this analysis of the turn shown, with its settings (its section of Settings can have it start by itself when the tab opens)"),
                    onclick: move |_| state.start_tab(tab),
                    "{start_label}"
                }
            }
        }
        if review_waits {
            div { class: "action-bar tab-waiting", role: "status",
                span { class: "muted",
                    {tr!("{tab} waits while Analyze game is running.", tab = tab_name(&state, tab))}
                }
                if let Some(other) = review_tab {
                    button {
                        title: tr!("Show the search Analyze game is running on this turn"),
                        onclick: move |_| state.show_tab(other),
                        // i18n: {tab} is the name of an analysis panel's tab (Moves, Sim…).
                        {tr!("Show {tab}", tab = tab_name(&state, other))}
                    }
                }
                button {
                    title: tr!("Stop Analyze game, keeping the turns it has graded"),
                    onclick: move |_| state.stop_review(),
                    {tr!("Stop analysis")}
                }
            }
        }
        if let Some((other, text)) = waiting {
            div { class: "action-bar tab-waiting", role: "status",
                span { class: "muted", "{text}" }
                button {
                    title: tr!("Show the analysis that is running"),
                    onclick: move |_| state.show_tab(other),
                    {tr!("Show {tab}", tab = tab_name(&state, other))}
                }
                button {
                    title: tr!("Stop it; this tab's analysis then starts"),
                    onclick: move |_| state.stop(),
                    {tr!("Stop it")}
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
