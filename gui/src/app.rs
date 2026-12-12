use crate::components::{
    analysis::EnginePanel,
    board::Board,
    dialogs::Dialogs,
    history::HistoryPanel,
    rack::RackPanel,
    side::{ScoresPanel, UnseenPanel},
    toolbar::TopBar,
    StatusBar,
};
use crate::layout::{Layout, PanelId};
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
    use_hook(move || state.connect());
    use_hook(move || state.load_saved_analysis());
    use_hook(move || crate::entry::run_tile_drag(state));
    use_hook(move || crate::layout::run_dock(state));
    use_hook(move || crate::shortcuts::run_shortcuts(state));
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
        document::Title { "MAGPIE" }
        document::Meta { name: "viewport", content: "width=device-width, initial-scale=1, viewport-fit=cover" }
        document::Stylesheet { href: MAIN_CSS }
        document::Style {
            "@font-face {{ font-family: 'MAGPIE Tiles'; src: url('{TILE_FONT}') format('woff2'); font-weight: 800; font-display: block; }}
            @font-face {{ font-family: 'MAGPIE Values'; src: url('{VALUE_FONT}') format('woff2'); font-weight: 600; font-display: block; }}
            @font-face {{ font-family: 'MAGPIE Labels'; src: url('{LABEL_FONT}') format('woff2'); font-weight: 600; font-display: block; }}"
        }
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

/// The panels in their columns, with a divider between each two columns
/// and each two panels to resize them by (assets/dock.js).
#[component]
fn Dock() -> Element {
    let state = use_context::<AppState>();
    let layout = state.settings.read().layout.clone().sanitized();
    rsx! {
        main { class: "dock",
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
                        for (slot_idx, (slot, flex)) in column.slots.iter().zip(Layout::slot_flex(column)).enumerate() {
                            Fragment { key: "{slot.panel.key()}",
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
                                DockPanel { panel: slot.panel, flex }
                            }
                        }
                    }
                }
            }
        }
    }
}

#[component]
fn DockPanel(panel: PanelId, flex: String) -> Element {
    let state = use_context::<AppState>();
    let mut tab = state.tab;
    let current = *tab.read();
    let tabs = [
        (Tab::History, "History"),
        (Tab::Engine, "Engine"),
        (Tab::Analysis, "Analysis"),
    ];
    // The tab's own text size (Settings ▸ Appearance, or Ctrl+= and Ctrl+−),
    // always written out: an empty style leaves the last tab's zoom behind.
    let body_style = if panel == PanelId::Engine {
        format!("zoom: {}%;", state.settings.read().text_size(current))
    } else {
        String::new()
    };
    // A panel given a share of the column, rather than its content's
    // height, may scale its content to the room (the score boxes do).
    let shared = if flex.ends_with(" 0px") {
        " shared"
    } else {
        ""
    };
    rsx! {
        section {
            class: "dock-panel panel-{panel.key()}{shared}",
            style: "flex: {flex};",
            "data-panel": panel.key(),
            "aria-label": panel.title(),
            // Panels have no titles: the grip carries one, in its corner, or
            // beside the History, Engine and Analysis tabs.
            if panel == PanelId::Engine {
                div { class: "panel-header",
                    span { class: "grip", title: "Drag to move this panel", "aria-hidden": "true", "⠿" }
                    div { class: "tabs", role: "tablist",
                        for (id, label) in tabs {
                            button {
                                role: "tab",
                                class: if current == id { "tab active" } else { "tab" },
                                "aria-selected": current == id,
                                onclick: move |_| tab.set(id),
                                "{label}"
                            }
                        }
                    }
                }
            } else {
                span { class: "grip corner-grip", title: "Drag to move this panel", "aria-hidden": "true", "⠿" }
            }
            div { class: "dock-body", style: "{body_style}",
                match panel {
                    PanelId::Scores => rsx! { ScoresPanel {} },
                    PanelId::Engine => match current {
                        Tab::History => rsx! { HistoryPanel {} },
                        Tab::Engine => rsx! { EnginePanel {} },
                        Tab::Analysis => rsx! { crate::components::game_analysis::GameAnalysisPanel {} },
                    },
                    PanelId::Board => rsx! {
                        div { class: "board-area", Board {} }
                    },
                    PanelId::Rack => rsx! { RackPanel {} },
                    PanelId::Unseen => rsx! { UnseenPanel {} },
                }
            }
        }
    }
}
