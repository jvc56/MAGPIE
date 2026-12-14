//! The game tabs' strip, in the top bar after Load (game_tabs.rs): a tab
//! for each game, named by its players, and a directory run's Σ tab with
//! its games grouped after it. Tabs shrink to TAB_LEAST wide; past that, ⌄
//! lists every tab. + opens a new game in a new tab.

use crate::game_tabs::{distinct_labels, tab_label, GameTab, TabId, TabKind};
use crate::state::{AppState, Dialog};
use dioxus::prelude::*;

/// The least width a tab shrinks to, and the room the strip keeps for its
/// ⌄ and + buttons, in pixels.
const TAB_LEAST: f64 = 90.0;
const BUTTONS_ROOM: f64 = 76.0;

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
    /// A Σ tab's run, and whether its games are folded away.
    run: Option<u64>,
    folded: bool,
    closable: bool,
}

#[component]
pub fn TabStrip() -> Element {
    let state = use_context::<AppState>();
    let mut width = use_signal(|| 0.0_f64);
    let mut list_open = use_signal(|| false);
    let mut menu = use_signal(|| None::<(TabId, f64, f64)>);
    let mut dragged = use_signal(|| None::<TabId>);
    let tabs = state.game_tabs.read().clone();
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
            .unwrap_or_else(|| "Not saved to a file".into());
        format!(
            "{file}\n{} · turn {} of {}",
            record.lexicon,
            *state.cursor.read() + 1,
            record.event_count() + 1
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
            let run = match tab.kind {
                TabKind::Summary(run) => Some(run),
                TabKind::Game(_) => None,
            };
            ShownTab {
                id: tab.id,
                label: if live {
                    live_label.clone().unwrap_or_else(|| "New game".into())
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
                run,
                folded: run.is_some_and(|run| tabs.folded.contains(&run)),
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
    // The tabs in the strip: a folded run's games are only in the list, as
    // are those past the room, the one shown kept in.
    let unfolded: Vec<ShownTab> = all
        .iter()
        .filter(|tab| {
            tab.id == tabs.shown
                || tab.group.is_none_or(|run| !tabs.folded.contains(&run))
                || tab.summary
        })
        .cloned()
        .collect();
    let room = ((*width.read() - BUTTONS_ROOM) / TAB_LEAST)
        .floor()
        .max(1.0) as usize;
    let mut strip: Vec<ShownTab> = unfolded.iter().take(room).cloned().collect();
    if !strip.iter().any(|tab| tab.id == tabs.shown) {
        if let Some(shown) = unfolded.iter().find(|tab| tab.id == tabs.shown) {
            strip.pop();
            strip.push(shown.clone());
        }
    }
    let hidden = all.len() - strip.len();
    let shown_id = tabs.shown;
    let menu_at = *menu.read();
    rsx! {
        div {
            class: "game-tabs",
            role: "tablist",
            "aria-label": "Games",
            onresize: move |event| {
                if let Ok(size) = event.get_content_box_size() {
                    width.set(size.width);
                }
            },
            for tab in strip {
                {
                    let id = tab.id;
                    let mut class = String::from("game-tab");
                    if id == shown_id {
                        class.push_str(" on");
                    }
                    if tab.summary {
                        class.push_str(" summary");
                    }
                    if tab.group.is_some() && !tab.summary {
                        class.push_str(" grouped");
                    }
                    rsx! {
                        div {
                            key: "{id}",
                            class: "{class}",
                            role: "tab",
                            tabindex: "0",
                            draggable: "true",
                            "aria-selected": id == shown_id,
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
                            ondragstart: move |_| dragged.set(Some(id)),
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
                                span { class: "tab-dot", title: "Analyze game is running here", "aria-label": "Analyzing" }
                            } else if tab.unsaved && !tab.summary {
                                span { class: "tab-unsaved", title: "Changes not saved", "aria-label": "Not saved", "●" }
                            }
                            if tab.summary {
                                span { class: "tab-sigma", "aria-hidden": "true", "Σ" }
                            }
                            span { class: "tab-name", "{tab.label}" }
                            if let Some(run) = tab.run {
                                {
                                    rsx! {
                                        button {
                                            class: "tab-fold",
                                            r#type: "button",
                                            title: if tab.folded { "Show this run's games" } else { "Fold this run's games away" },
                                            "aria-expanded": !tab.folded,
                                            onclick: move |event| {
                                                event.stop_propagation();
                                                let mut tabs = state.game_tabs;
                                                let mut tabs = tabs.write();
                                                if tabs.folded.contains(&run) {
                                                    tabs.folded.retain(|each| *each != run);
                                                } else {
                                                    tabs.folded.push(run);
                                                }
                                            },
                                            if tab.folded { "▸" } else { "▾" }
                                        }
                                    }
                                }
                            }
                            if tab.closable {
                                button {
                                    class: "tab-close",
                                    r#type: "button",
                                    title: "Close this tab (Ctrl+W)",
                                    "aria-label": "Close {tab.label}",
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
            }
            if hidden > 0 {
                div { class: "menu tab-list-menu",
                    button {
                        class: if *list_open.read() { "tab-more open" } else { "tab-more" },
                        r#type: "button",
                        "aria-haspopup": "menu",
                        "aria-expanded": *list_open.read(),
                        title: "Every tab",
                        onclick: move |_| {
                            let was = *list_open.read();
                            list_open.set(!was);
                        },
                        "⌄ {hidden}"
                    }
                    if *list_open.read() {
                        div { class: "menu-scrim", onclick: move |_| list_open.set(false) }
                        div { class: "menu-list tab-list", role: "menu", "aria-label": "Every tab",
                            for tab in all.clone() {
                                button {
                                    key: "{tab.id}",
                                    role: "menuitem",
                                    class: if tab.id == shown_id { "on" } else if tab.group.is_some() && !tab.summary { "grouped" } else { "" },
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
                                        span { class: "menu-keys", "not saved" }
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
                title: "New game in a new tab",
                "aria-label": "New game in a new tab",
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
                        span { "Close" }
                        span { class: "menu-keys", "Ctrl+W" }
                    }
                    button {
                        role: "menuitem",
                        disabled: all.len() < 2,
                        onclick: move |_| {
                            menu.set(None);
                            state.close_other_tabs(id);
                        },
                        span { "Close the others" }
                    }
                }
            }
        }
    }
}
