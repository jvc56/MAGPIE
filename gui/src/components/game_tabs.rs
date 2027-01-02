//! The game tabs' strip, in the top bar after Load (game_tabs.rs): a tab
//! for each game, named by its players, and a directory run as one chip:
//! its Σ tab, a menu of its games, and the one of its games shown, inside
//! the chip. Tabs shrink to 90 px wide; past that, ⌄ lists the tabs with
//! no room. + opens a new game in a new tab.

use crate::folder_run::{duration_text, FolderRun, RunGame, RunGameState};
use crate::game_tabs::{distinct_labels, tab_label, GameTab, TabId, TabKind};
use crate::state::{AppState, Dialog};
use dioxus::prelude::*;

/// The least room a tab takes, gap included, a run's chip takes besides
/// the game of it inside (its Σ tab, its menu button, its edge), and the
/// strip keeps for its ⌄ and + buttons, in pixels (assets/main.css).
const TAB_ROOM: f64 = 92.0;
const RUN_ROOM: f64 = 176.0;
const BUTTONS_ROOM: f64 = 90.0;

/// A tab as the strip draws it.
#[derive(Clone, Debug, PartialEq)]
struct ShownTab {
    id: TabId,
    label: String,
    hover: String,
    unsaved: bool,
    analyzing: bool,
    summary: bool,
    group: Option<u64>,
    closable: bool,
}

/// What the strip holds, in order: a tab, or a run's chip with its Σ tab
/// and the game of it shown.
#[derive(Clone, Debug, PartialEq)]
enum Unit {
    Tab(ShownTab),
    Run {
        run: u64,
        summary: ShownTab,
        game: Option<ShownTab>,
    },
}

impl Unit {
    fn holds(&self, id: TabId) -> bool {
        match self {
            Unit::Tab(tab) => tab.id == id,
            Unit::Run { summary, game, .. } => {
                summary.id == id || game.as_ref().is_some_and(|game| game.id == id)
            }
        }
    }

    /// The least room it takes, in pixels.
    fn room(&self) -> f64 {
        match self {
            Unit::Tab(_) => TAB_ROOM,
            Unit::Run { game, .. } => RUN_ROOM + if game.is_some() { TAB_ROOM } else { 0.0 },
        }
    }
}

/// A line of a run's menu: a game, its tab if it has one, and how it
/// stands.
#[derive(Clone, Debug, PartialEq)]
struct RunLine {
    tab: Option<TabId>,
    label: String,
    hover: String,
    status: String,
}

/// A run's game, named by the player who isn't the one in every game.
fn run_game_label(players: &[String; 2], common: Option<&str>) -> String {
    match common {
        Some(name) if players[0] == name && !players[1].is_empty() => {
            tr!("vs {player}", player = players[1])
        }
        Some(name) if players[1] == name && !players[0].is_empty() => {
            tr!("vs {player}", player = players[0])
        }
        _ => tab_label(players),
    }
}

/// How a run's game stands, as its menu line says it.
fn run_game_status(game: &RunGame, player: Option<&str>) -> String {
    match &game.state {
        RunGameState::Waiting => tr!("waiting").into(),
        RunGameState::Running => tr!("analyzing…").into(),
        RunGameState::Skipped => tr!("not playing").into(),
        RunGameState::Failed(_) => tr!("failed").into(),
        RunGameState::Done | RunGameState::Reused => {
            crate::components::summary::game_win_lost(game, player).map_or_else(
                || tr!("analyzed").into(),
                |lost| {
                    tr!(
                        "{percent} win lost",
                        percent = crate::i18n::percent(&format!("{lost:.2}"))
                    )
                },
            )
        }
    }
}

/// The run's menu: its games in run order, then any other tab of its.
fn run_lines(run: Option<&FolderRun>, grouped: &[ShownTab]) -> Vec<RunLine> {
    let mut lines = Vec::new();
    let mut listed = Vec::new();
    if let Some(run) = run {
        let common = run.common_player();
        // A game's win % lost: the player in every game's, when the run
        // analyzes them, else the analyzed players' together.
        let shown = common.clone().filter(|name| run.analyzes(name));
        for game in &run.games {
            let tab = game
                .tab
                .filter(|tab| grouped.iter().any(|each| each.id == *tab));
            listed.extend(tab);
            lines.push(RunLine {
                tab,
                label: run_game_label(&game.players, common.as_deref()),
                hover: game.name.clone(),
                status: run_game_status(game, shown.as_deref()),
            });
        }
    }
    for tab in grouped {
        if !listed.contains(&tab.id) {
            lines.push(RunLine {
                tab: Some(tab.id),
                label: tab.label.clone(),
                hover: tab.hover.clone(),
                status: String::new(),
            });
        }
    }
    lines
}

#[component]
pub fn TabStrip() -> Element {
    let state = use_context::<AppState>();
    let mut width = use_signal(|| 0.0_f64);
    let mut list_open = use_signal(|| false);
    let mut run_open = use_signal(|| None::<u64>);
    let mut menu = use_signal(|| None::<(TabId, f64, f64)>);
    let mut dragged = use_signal(|| None::<TabId>);
    let tabs = state.game_tabs.read().clone();
    let runs = state.folder_runs.read().clone();
    let review_tab = if state.review.read().is_some() {
        *state.review_tab.read()
    } else {
        None
    };
    // The live tab's name and mark from the game shown.
    let live_label = state
        .record
        .read()
        .as_ref()
        .map(|record| tab_label(&record.players));
    let live_hover = state.record.read().as_ref().map(|record| {
        let file = state
            .saved_path
            .read()
            .clone()
            .unwrap_or_else(|| tr!("Not saved to a file").into());
        format!(
            "{file}\n{} · {}",
            record.lexicon,
            tr!(
                "turn {turn} of {turns}",
                turn = *state.cursor.read() + 1,
                turns = record.event_count() + 1
            )
        )
    });
    let live_unsaved = state.unsaved();
    let games = tabs.game_count();
    let live_path = state.saved_path.read().clone();
    let mut all: Vec<ShownTab> = tabs
        .tabs
        .iter()
        .map(|tab: &GameTab| {
            let live = tab.id == tabs.live;
            let summary = !tab.is_game();
            ShownTab {
                id: tab.id,
                label: if live {
                    live_label.clone().unwrap_or_else(|| tr!("New game").into())
                } else {
                    tab.label.clone()
                },
                hover: if live {
                    live_hover.clone().unwrap_or_default()
                } else {
                    tab.hover.clone()
                },
                unsaved: if live { live_unsaved } else { tab.unsaved },
                analyzing: review_tab == Some(tab.id),
                summary,
                group: tab.group,
                closable: summary || games > 1,
            }
        })
        .collect();
    // Games with the same players told apart, by file or number.
    let files: Vec<(String, Option<String>)> = tabs
        .tabs
        .iter()
        .zip(&all)
        .map(|(tab, shown)| {
            let file = match &tab.kind {
                TabKind::Game(_) if tab.id == tabs.live => live_path.clone(),
                TabKind::Game(Some(snapshot)) => snapshot.saved_path.clone(),
                _ => None,
            };
            // A Σ tab keeps its own label.
            let key = if shown.summary {
                format!("Σ{}", shown.id)
            } else {
                shown.label.clone()
            };
            (key, file)
        })
        .collect();
    for ((shown, label), (key, _)) in all.iter_mut().zip(distinct_labels(&files)).zip(&files) {
        if !shown.summary && label != *key {
            shown.label = label;
        }
    }
    // A run is one unit, from its Σ tab; a run's game is in the strip only
    // inside its chip, when it is the one shown.
    let shown_id = tabs.shown;
    let mut units: Vec<Unit> = Vec::new();
    for (tab, shown) in tabs.tabs.iter().zip(&all) {
        match (&tab.kind, tab.group) {
            (TabKind::Summary(run), _) => {
                let common = runs
                    .iter()
                    .find(|each| each.id == *run)
                    .and_then(FolderRun::common_player);
                let game = all
                    .iter()
                    .find(|each| each.id == shown_id && !each.summary && each.group == Some(*run))
                    .cloned()
                    .map(|mut game| {
                        if let Some(players) = tabs_players(&state, &tabs, game.id) {
                            let label = run_game_label(&players, common.as_deref());
                            if label != tab_label(&players) {
                                game.label = label;
                            }
                        }
                        game
                    });
                units.push(Unit::Run {
                    run: *run,
                    summary: shown.clone(),
                    game,
                });
            }
            // A game of a run with its Σ tab gone stands alone.
            (_, Some(run))
                if tabs.tabs.iter().any(
                    |each| matches!(each.kind, TabKind::Summary(each_run) if each_run == run),
                ) => {}
            _ => units.push(Unit::Tab(shown.clone())),
        }
    }
    // As many units as there is room for, the one shown kept in.
    let room = *width.read() - BUTTONS_ROOM;
    let shown_at = units.iter().position(|unit| unit.holds(shown_id));
    let mut kept = vec![false; units.len()];
    let mut used = shown_at.map_or(0.0, |at| units[at].room());
    if let Some(at) = shown_at {
        kept[at] = true;
    }
    for (index, unit) in units.iter().enumerate() {
        if kept[index] {
            continue;
        }
        if used + unit.room() > room {
            break;
        }
        used += unit.room();
        kept[index] = true;
    }
    let hidden: Vec<ShownTab> = units
        .iter()
        .zip(&kept)
        .filter(|(_, kept)| !**kept)
        .map(|(unit, _)| match unit {
            Unit::Tab(tab) => tab.clone(),
            Unit::Run { summary, .. } => summary.clone(),
        })
        .collect();
    let strip: Vec<Unit> = units
        .into_iter()
        .zip(kept)
        .filter(|(_, kept)| *kept)
        .map(|(unit, _)| unit)
        .collect();
    let menu_at = *menu.read();
    let open_run = *run_open.read();
    rsx! {
        // The bar: the tabs, in a tab list of their own (its buttons are
        // beside it, as a tab list holds only tabs), then ⌄ and +.
        div {
            class: "game-tabs",
            // Whole pixels, and only a change: a window being resized
            // reports every frame.
            onresize: move |event| {
                if let Ok(size) = event.get_content_box_size() {
                    let shown = size.width.round();
                    if *width.peek() != shown {
                        width.set(shown);
                    }
                }
            },
            div { class: "game-tab-strip", role: "tablist", "aria-label": tr!("Games"),
            for unit in strip {
                match unit {
                    Unit::Tab(tab) => rsx! {
                        TabButton { key: "{tab.id}", tab, shown: shown_id, menu, dragged }
                    },
                    Unit::Run { run, summary, game } => {
                        let found = runs.iter().find(|each| each.id == run);
                        let grouped: Vec<ShownTab> = all
                            .iter()
                            .filter(|each| !each.summary && each.group == Some(run))
                            .cloned()
                            .collect();
                        let lines = run_lines(found, &grouped);
                        let count = lines.len();
                        let heading = match found.and_then(FolderRun::whose_moves) {
                            Some(whose) => format!("{} · {whose}", summary.label),
                            None => summary.label.clone(),
                        };
                        let progress = found.map(|run| {
                            let mut text = tr!(
                                "{done} of {games} analyzed",
                                done = run.finished(),
                                games = run.games.len()
                            );
                            if let Some(seconds) = run.seconds {
                                text.push_str(&format!(" · {}", duration_text(seconds)));
                            }
                            text
                        });
                        let summary_id = summary.id;
                        let is_open = open_run == Some(run);
                        let current = game.is_some() || summary.id == shown_id;
                        rsx! {
                            div {
                                key: "run-{run}",
                                class: if current { "tab-run on" } else { "tab-run" },
                                role: "group",
                                "aria-label": "{summary.label}",
                                TabButton { tab: summary.clone(), shown: shown_id, menu, dragged }
                                button {
                                    class: if is_open { "tab-run-games open" } else { "tab-run-games" },
                                    r#type: "button",
                                    "aria-haspopup": "menu",
                                    "aria-expanded": is_open,
                                    title: tr!("This run's games"),
                                    onclick: move |_| run_open.set(if is_open { None } else { Some(run) }),
                                    {trn!("{n} game ▾", "{n} games ▾", count)}
                                }
                                if let Some(game) = game {
                                    TabButton { tab: game, shown: shown_id, menu, dragged }
                                }
                                if is_open {
                                    div { class: "menu-scrim", onclick: move |_| run_open.set(None) }
                                    div { class: "menu-list tab-list run-list", role: "menu", "aria-label": "{heading}",
                                        div { class: "menu-heading", "{heading}" }
                                        button {
                                            role: "menuitem",
                                            class: if summary_id == shown_id { "on" } else { "" },
                                            onclick: move |_| {
                                                run_open.set(None);
                                                state.switch_tab(summary_id);
                                            },
                                            span { span { class: "tab-sigma", "Σ" } " " {tr!("Summary")} }
                                            if let Some(progress) = progress {
                                                span { class: "menu-keys", "{progress}" }
                                            }
                                        }
                                        for (index, line) in lines.into_iter().enumerate() {
                                            button {
                                                key: "{index}",
                                                role: "menuitem",
                                                class: if line.tab == Some(shown_id) { "on" } else { "" },
                                                disabled: line.tab.is_none(),
                                                title: "{line.hover}",
                                                onclick: move |_| {
                                                    run_open.set(None);
                                                    if let Some(tab) = line.tab {
                                                        state.switch_tab(tab);
                                                    }
                                                },
                                                span { "{line.label}" }
                                                span { class: "menu-keys", "{line.status}" }
                                            }
                                        }
                                        div { class: "menu-divider", role: "separator" }
                                        button {
                                            role: "menuitem",
                                            title: tr!("Close the summary and every game tab of this run; a game with changes not saved stays open"),
                                            onclick: move |_| {
                                                run_open.set(None);
                                                state.close_tab_group(run);
                                            },
                                            span { {tr!("Close the summary and its games")} }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            }
            if !hidden.is_empty() {
                div { class: "menu tab-list-menu",
                    button {
                        class: if *list_open.read() { "tab-more open" } else { "tab-more" },
                        r#type: "button",
                        "aria-haspopup": "menu",
                        "aria-expanded": *list_open.read(),
                        title: tr!("Tabs with no room in the bar"),
                        onclick: move |_| {
                            let was = *list_open.read();
                            list_open.set(!was);
                        },
                        "⌄ {hidden.len()}"
                    }
                    if *list_open.read() {
                        div { class: "menu-scrim", onclick: move |_| list_open.set(false) }
                        div { class: "menu-list tab-list", role: "menu", "aria-label": tr!("Tabs with no room in the bar"),
                            for tab in hidden.clone() {
                                button {
                                    key: "{tab.id}",
                                    role: "menuitem",
                                    title: "{tab.hover}",
                                    onclick: move |_| {
                                        list_open.set(false);
                                        state.switch_tab(tab.id);
                                    },
                                    span {
                                        if tab.summary { "Σ " }
                                        "{tab.label}"
                                    }
                                    if tab.unsaved && !tab.summary {
                                        span { class: "menu-keys", {tr!("not saved")} }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            button {
                class: "tab-new",
                r#type: "button",
                title: tr!("New game in a new tab"),
                "aria-label": tr!("New game in a new tab"),
                onclick: move |_| state.open_game_dialog(Dialog::NewGame, true),
                ondragover: move |event| event.prevent_default(),
                ondrop: move |event| {
                    event.prevent_default();
                    if let Some(from) = dragged.take() {
                        state.move_game_tab(from, None);
                    }
                },
                "+"
            }
            if let Some((id, x, y)) = menu_at {
                div { class: "menu-scrim", onclick: move |_| menu.set(None) }
                div {
                    class: "menu-list context-menu",
                    role: "menu",
                    style: "position: fixed; left: {x}px; top: {y}px;",
                    button {
                        role: "menuitem",
                        disabled: !all.iter().any(|tab| tab.id == id && tab.closable),
                        onclick: move |_| {
                            menu.set(None);
                            state.close_tab(id, false);
                        },
                        span { {trc!("verb", "Close")} }
                        span { class: "menu-keys", {state.settings.read().shortcut_key("closeTab").as_deref().map(crate::shortcuts::display_key).unwrap_or_default()} }
                    }
                    button {
                        role: "menuitem",
                        disabled: all.len() < 2,
                        onclick: move |_| {
                            menu.set(None);
                            state.close_other_tabs(id);
                        },
                        span { {tr!("Close the others")} }
                    }
                    if let Some(run) = state.run_of_tab(id) {
                        button {
                            role: "menuitem",
                            title: tr!("Close the summary and every game tab of its run; a game with changes not saved stays open"),
                            onclick: move |_| {
                                menu.set(None);
                                state.close_tab_group(run);
                            },
                            span { {tr!("Close the summary and its games")} }
                        }
                    }
                }
            }
        }
    }
}

/// The players of game tab `id`: the game shown's when it is live.
fn tabs_players(
    state: &AppState,
    tabs: &crate::game_tabs::GameTabs,
    id: TabId,
) -> Option<[String; 2]> {
    if id == tabs.live {
        return state
            .record
            .read()
            .as_ref()
            .map(|record| record.players.clone());
    }
    match &tabs.get(id)?.kind {
        TabKind::Game(Some(snapshot)) => snapshot
            .saved_game
            .as_ref()
            .map(|record| record.players.clone())
            .or_else(|| Some(crate::game_tabs::gcg_players(&snapshot.gcg))),
        _ => None,
    }
}

/// One tab: a game's, or a run's Σ tab.
#[component]
fn TabButton(
    tab: ShownTab,
    shown: TabId,
    menu: Signal<Option<(TabId, f64, f64)>>,
    dragged: Signal<Option<TabId>>,
) -> Element {
    let state = use_context::<AppState>();
    let id = tab.id;
    let mut class = String::from("game-tab");
    if id == shown {
        class.push_str(" on");
    }
    if tab.summary {
        class.push_str(" summary");
    }
    let close_title = match state.settings.read().shortcut_key("closeTab") {
        // i18n: {key} is the shortcut's key, as "Ctrl+W".
        Some(key) => tr!(
            "Close this tab ({key})",
            key = crate::shortcuts::display_key(&key)
        ),
        None => tr!("Close this tab").into(),
    };
    // A run's game moves with its run, by its Σ tab.
    let draggable = tab.summary || tab.group.is_none();
    rsx! {
        div {
            class: "{class}",
            role: "tab",
            tabindex: "0",
            draggable: "{draggable}",
            "aria-selected": id == shown,
            title: "{tab.hover}",
            onclick: move |_| state.switch_tab(id),
            onkeydown: move |event| {
                if crate::components::activates(&event) {
                    event.prevent_default();
                    state.switch_tab(id);
                }
            },
            // A middle click closes it, as in a browser.
            onmousedown: move |event| {
                if event.trigger_button() == Some(dioxus::html::input_data::MouseButton::Auxiliary) && tab.closable {
                    event.prevent_default();
                    state.close_tab(id, false);
                }
            },
            oncontextmenu: move |event| {
                event.prevent_default();
                let point = event.client_coordinates();
                menu.set(Some((id, point.x, point.y)));
            },
            ondragstart: move |_| {
                if draggable {
                    dragged.set(Some(id));
                }
            },
            ondragover: move |event| event.prevent_default(),
            ondrop: move |event| {
                event.prevent_default();
                if let Some(from) = dragged.take() {
                    if from != id {
                        state.move_game_tab(from, Some(id));
                    }
                }
            },
            if tab.analyzing {
                span { class: "tab-dot", title: tr!("Analyze game is running here"), "aria-label": tr!("Analyzing") }
            } else if tab.unsaved && !tab.summary {
                span { class: "tab-unsaved", title: tr!("Changes not saved"), "aria-label": tr!("Not saved"), "●" }
            }
            if tab.summary {
                span { class: "tab-sigma", "aria-hidden": "true", "Σ" }
            }
            span { class: "tab-name", "{tab.label}" }
            if tab.closable {
                button {
                    class: "tab-close",
                    r#type: "button",
                    title: "{close_title}",
                    "aria-label": tr!("Close {tab}", tab = tab.label),
                    onclick: move |event| {
                        event.stop_propagation();
                        state.close_tab(id, false);
                    },
                    "×"
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_runs_game_is_named_by_the_other_player() {
        let players = ["Josh".to_string(), "Etim".to_string()];
        assert_eq!(run_game_label(&players, Some("Josh")), "vs Etim");
        let players = ["Will".to_string(), "Josh".to_string()];
        assert_eq!(run_game_label(&players, Some("Josh")), "vs Will");
        assert_eq!(run_game_label(&players, None), tab_label(&players));
    }
}
