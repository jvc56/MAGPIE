use crate::components::{
    analysis::EnginePanel,
    board::Board,
    dialogs::Dialogs,
    history::HistoryPanel,
    rack::RackPanel,
    side::{ScoresPanel, UnseenStrip},
    toolbar::TopBar,
    StatusBar,
};
use crate::layout::{Layout, PanelId, Slot};
use crate::state::{AppState, Tab};
use dioxus::prelude::*;

const MAIN_CSS: Asset = asset!("/assets/main.css");
/// The tiles' letters and values: Inter Extra Bold and Semi Bold, cut down
/// to the Latin letters and digits (assets/fonts/Inter-LICENSE.txt), so a
/// tile looks the same on every system.
const TILE_FONT: Asset = asset!("/assets/fonts/inter-tiles-800.woff2");
const VALUE_FONT: Asset = asset!("/assets/fonts/inter-values-600.woff2");
/// The panels' tab names: Inter Semi Bold, cut down to the Latin letters,
/// whose i no system font at that size can mistake for an I.
const LABEL_FONT: Asset = asset!("/assets/fonts/inter-labels-600.woff2");

/// The Quackle-style layout (D58): the menus and analysis buttons in one
/// row, and under them the panels, in columns the user arranges
/// (layout.rs). Narrow screens stack the panels (CSS).
#[component]
pub fn App() -> Element {
    let state = use_context_provider(AppState::new);
    use_hook(crate::platform::tune_webview);
    use_hook(move || state.connect());
    use_hook(move || state.load_saved_analysis());
    use_hook(move || crate::entry::run_tile_drag(state));
    use_hook(move || crate::layout::run_dock(state));
    use_hook(move || crate::shortcuts::run_shortcuts(state));
    // The shortcuts' keys, again whenever the settings change them.
    use_effect(move || crate::shortcuts::send_keymap(&state.settings.read().keymap()));
    use_hook(move || crate::lifecycle::run(state));
    crate::lifecycle::keep_awake(state);
    // Settings and the game on screen are saved whenever they change (D45),
    // so a closed window or a discarded tab loses nothing (D28).
    use_effect(move || crate::persist::save_settings(&state.settings.read()));
    // Annotation mode on or off as its switch says, from the start too.
    use_effect(move || state.sync_annotation());
    use_effect(move || {
        let cursor = *state.cursor.read();
        let play = *state.play.read();
        let start_owners = state.start_owners.read().clone();
        if let Some(record) = state.record.read().as_ref() {
            crate::persist::save_autosave(record, cursor, play, start_owners);
        }
    });
    use_effect(move || {
        let theme = state.settings.read().theme.attribute();
        document::eval(&format!(
            "document.documentElement.dataset.theme = {theme:?};"
        ));
    });
    // Colors of your own (appearance.rs), over the theme's: a style element
    // of their own, its text replaced as they change.
    use_effect(move || {
        let style = crate::appearance::custom_style(&state.settings.read().colors);
        document::eval(&format!(
            "let sheet = document.getElementById('custom-colors');
             if (!sheet) {{
               sheet = document.createElement('style');
               sheet.id = 'custom-colors';
               document.head.append(sheet);
             }}
             sheet.textContent = {style:?};"
        ));
    });
    // The players, and `*` while the game has changes not saved.
    let title = state.window_title();
    let settings = state.settings.read().clone();
    let tile_style = settings.tile_style.attribute();
    let column_gap = settings.column_spacing;
    // How blanks on the board look, and the tiles' sizes (Settings ▸
    // Appearance).
    let blanks = if settings.blank_lowercase {
        "lower"
    } else {
        "upper"
    };
    let blank_mark = settings.blank_mark.attribute();
    let tile_scale = f64::from(settings.tile_text_size.clamp(50, 200)) / 100.0;
    let rack_scale = f64::from(settings.rack_size.clamp(30, 100)) / 100.0;
    rsx! {
        document::Title { "{title}" }
        document::Meta { name: "viewport", content: "width=device-width, initial-scale=1, viewport-fit=cover" }
        document::Stylesheet { href: MAIN_CSS }
        Fonts {}
        div {
            class: "app tiles-{tile_style} blanks-{blanks} blank-mark-{blank_mark}",
            style: "--column-gap: {column_gap}px; --tile-text-scale: {tile_scale}; --rack-scale: {rack_scale};",
            TopBar {}
            crate::update::UpdateBanner {}
            Dock {}
            StatusBar {}
            crate::toasts::Toasts {}
            Dialogs {}
        }
    }
}

/// The tiles' and labels' fonts. A component of its own, with no props,
/// so the app's renders (each settings change) leave its style alone:
/// Dioxus can't change a Style's props, and warns on each try.
#[component]
fn Fonts() -> Element {
    rsx! {
        document::Style {
            "@font-face {{ font-family: 'MAGPIE Tiles'; src: url('{TILE_FONT}') format('woff2'); font-weight: 800; font-display: block; }}
            @font-face {{ font-family: 'MAGPIE Values'; src: url('{VALUE_FONT}') format('woff2'); font-weight: 600; font-display: block; }}
            @font-face {{ font-family: 'MAGPIE Labels'; src: url('{LABEL_FONT}') format('woff2'); font-weight: 600; font-display: block; }}"
        }
    }
}

/// The panels in their columns, with a divider between each two columns
/// and each two panels to resize them by (assets/dock.js). A column the
/// window has no room for folds into a rail of its panels' names, which
/// slide it out over the board (assets/dock.js sets `data-folded`).
#[component]
fn Dock() -> Element {
    let state = use_context::<AppState>();
    let layout = state.settings.read().layout.clone().sanitized();
    rsx! {
        main { class: "dock", "data-fit": layout.fit,
            for (column_idx, column) in layout.columns.iter().enumerate() {
                Fragment { key: "column-{column_idx}",
                    if column_idx > 0 {
                        div {
                            class: "splitter splitter-columns",
                            role: "separator",
                            "aria-orientation": "vertical",
                            "data-split": "columns",
                            "data-index": "{column_idx - 1}",
                        }
                    }
                    div {
                        class: "dock-column",
                        style: "flex: {column.size} {column.size} 0px;",
                        "data-key": column.slots.first().map(|slot| slot.lead().key()).unwrap_or_default(),
                        DockRail { panels: column.slots.iter().flat_map(|slot| slot.panels.clone()).collect::<Vec<_>>() }
                        button {
                            class: "dock-fold",
                            title: "Fold this column into a rail again",
                            "Fold"
                        }
                        div { class: "dock-stack",
                            for (slot_idx, (slot, flex)) in column.slots.iter().zip(Layout::slot_flex(column)).enumerate() {
                                Fragment { key: "{slot.lead().key()}",
                                    if slot_idx > 0 {
                                        div {
                                            class: "splitter splitter-rows",
                                            role: "separator",
                                            "aria-orientation": "horizontal",
                                            "data-split": "slots",
                                            "data-column": "{column_idx}",
                                            "data-index": "{slot_idx - 1}",
                                        }
                                    }
                                    DockPanel { slot: slot.clone(), flex }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// A folded column's rail: its panels' names, each sliding the column out
/// (assets/dock.js) and showing that tab, then Keep open, which unfolds it.
#[component]
fn DockRail(panels: Vec<PanelId>) -> Element {
    let state = use_context::<AppState>();
    rsx! {
        div { class: "dock-rail",
            for panel in panels {
                button {
                    key: "{panel.key()}",
                    class: "rail-item",
                    "data-panel": panel.key(),
                    title: "Show {panel.title()}",
                    onclick: move |_| {
                        if let Some(tab) = panel.tab() {
                            state.select_tab(tab);
                        }
                    },
                    span { class: "rail-label", "{panel.title()}" }
                }
            }
            button {
                class: "rail-item rail-pin",
                title: "Keep this column open, making the board smaller",
                span { class: "rail-label", "Keep open" }
            }
        }
    }
}

#[component]
fn DockPanel(slot: Slot, flex: String) -> Element {
    let state = use_context::<AppState>();
    let order = *state.tab_order.read();
    let shown = slot.shown(&order);
    let tabs = slot.is_tabs();
    let lead = slot.lead();
    // The tab's own text size (Settings ▸ Appearance, or Ctrl+= and Ctrl+−),
    // always written out: an empty style leaves the last tab's zoom behind.
    let body_style = match shown {
        Some(tab) => format!("zoom: {}%;", state.settings.read().text_size(tab)),
        None => String::new(),
    };
    // A panel given a share of the column, rather than its content's
    // height, may scale its content to the room (the score boxes do).
    let shared = if flex.ends_with(" 0px") {
        " shared"
    } else {
        ""
    };
    let kind = if tabs { "tabs" } else { lead.key() };
    let label = slot
        .panels
        .iter()
        .map(|panel| panel.title())
        .collect::<Vec<_>>()
        .join(", ");
    rsx! {
        section {
            class: "dock-panel panel-{kind}{shared}",
            style: "flex: {flex};",
            "data-panel": lead.key(),
            "aria-label": "{label}",
            // Panels have no titles: the grip carries one, in its corner, or
            // beside the tabs. A tab is dragged by its name, out of its box
            // or into another's.
            if tabs {
                div { class: "panel-header",
                    span { class: "grip", title: "Drag to move this panel", "aria-hidden": "true", "⠿" }
                    div { class: "tabs", role: "tablist",
                        for panel in slot.panels.clone() {
                            if let Some(id) = panel.tab() {
                                button {
                                    key: "{panel.key()}",
                                    role: "tab",
                                    class: if shown == Some(id) { "tab active" } else { "tab" },
                                    "data-tab": panel.key(),
                                    "aria-selected": shown == Some(id),
                                    title: "Drag to move this tab",
                                    onclick: move |_| state.select_tab(id),
                                    "{panel.title()}"
                                }
                            }
                        }
                    }
                }
            } else {
                span { class: "grip corner-grip", title: "Drag to move this panel", "aria-hidden": "true", "⠿" }
            }
            div { class: "dock-body", style: "{body_style}",
                match (shown, lead) {
                    (Some(Tab::History), _) => rsx! { HistoryPanel {} },
                    (Some(Tab::Engine), _) => rsx! { EnginePanel {} },
                    (None, PanelId::Board) => {
                        let (side, size) = {
                            let settings = state.settings.read();
                            let side = settings.unseen_side;
                            let size = if side.across() {
                                settings.unseen_height
                            } else {
                                settings.unseen_width
                            };
                            (side, size)
                        };
                        rsx! {
                            div {
                                class: "board-unseen side-{side.attribute()}",
                                "data-side": side.attribute(),
                                UnseenStrip { side, size }
                                // Dragged to size the strip; a double click
                                // makes it as big as its tiles again.
                                div {
                                    class: if side.across() { "unseen-splitter across" } else { "unseen-splitter down" },
                                    role: "separator",
                                    "aria-orientation": if side.across() { "horizontal" } else { "vertical" },
                                    title: "Drag to resize the unseen tiles; double-click to fit them",
                                }
                                div { class: "board-area", Board {} }
                            }
                        }
                    }
                    (None, PanelId::Rack) => rsx! { RackPanel {} },
                    (None, _) => rsx! { ScoresPanel {} },
                }
            }
        }
    }
}
