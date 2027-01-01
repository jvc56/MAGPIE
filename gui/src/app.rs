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
use crate::notes::NoteBox;
use crate::state::{AppState, Tab};
use dioxus::html::HasFileData;
use dioxus::prelude::*;

const MAIN_CSS: Asset = asset!("/assets/main.css");
/// The tiles' letters and values: Inter Extra Bold and Semi Bold, cut down
/// to the Latin letters and digits (assets/fonts/Inter-LICENSE.txt), so a
/// tile looks the same on every system. The tiles' l is Inter's own with a
/// tail (its cv05 alternate, l.ss02 in Inter 4.1, in l's place in the file),
/// as its plain one, a blank's on the board, looks like an I.
const TILE_FONT: Asset = asset!("/assets/fonts/inter-tiles-800.woff2");
const VALUE_FONT: Asset = asset!("/assets/fonts/inter-values-600.woff2");
/// The panels' tab names: Inter Semi Bold, cut down to the Latin letters,
/// accented ones too (Latin-1 and Latin Extended-A, for the languages the
/// app speaks, and the middle dot of Catalan's L·L), whose i no system
/// font at that size can mistake for an I.
const LABEL_FONT: Asset = asset!("/assets/fonts/inter-labels-600.woff2");

/// The Quackle-style layout (D58): the menus and analysis buttons in one
/// row, and under them the panels, in columns the user arranges
/// (layout.rs). Narrow screens stack the panels (CSS).
#[component]
pub fn App() -> Element {
    let state = use_context_provider(AppState::new);
    use_hook(crate::platform::tune_webview);
    // The tabs the last run left, before anything saves them again.
    use_hook(move || state.restore_tabs());
    use_hook(move || state.connect());
    use_hook(move || state.load_saved_analysis());
    // GCG files the app is asked to open, on its command line or by the
    // system (platform/opened_files.rs), open once a game is shown: after
    // the last run's game and tabs are back, as tabs of their own.
    let mut files_sent = use_signal(|| 0u32);
    crate::platform::opened_files::use_opened_files(move || files_sent += 1);
    let ready_for_files = use_memo(move || state.ready_for_files());
    use_effect(move || {
        let _ = files_sent.read();
        if ready_for_files() {
            state.open_waiting_files();
        }
    });
    use_hook(move || crate::entry::run_tile_drag(state));
    use_hook(move || crate::play_columns::run_column_drag(state));
    use_hook(move || crate::layout::run_dock(state));
    use_hook(move || crate::shortcuts::run_shortcuts(state));
    // The shortcuts' keys, again whenever the settings change them.
    use_effect(move || crate::shortcuts::send_keymap(&state.settings.read().keymap()));
    // The menus in the system's menu bar, where the app has them there
    // (macOS).
    crate::menus::use_native_menu(state);
    use_hook(move || crate::lifecycle::run(state));
    crate::lifecycle::keep_awake(state);
    // Settings and the game on screen are saved whenever they change (D45),
    // so a closed window or a discarded tab loses nothing (D28).
    use_effect(move || crate::persist::save_settings(&state.settings.read()));
    // A sim method picked goes once the settings give another, as at a turn
    // with few tiles in the bag, so that it isn't back at an earlier turn.
    use_effect(move || {
        if state.record.read().is_none() {
            return;
        }
        let mut settings = state.settings;
        if settings.read().sim_method_pick_over(state.bag_tiles()) {
            settings.write().sim_method_picked = None;
        }
    });
    // Annotation mode on or off as its switch says, from the start too.
    use_effect(move || state.sync_annotation());
    use_effect(move || {
        let cursor = *state.cursor.read();
        // The session as it is, a finished one too: a game lost on time
        // keeps its clocks and result (restore_or_new_game).
        let play = *state.play.read();
        let scratch = state.scratch.read().clone();
        let next_note = state.next_note.read().clone();
        let start_owners = state.start_owners.read().clone();
        let saved_path = state.saved_path.read().clone();
        if let Some(record) = state.record.read().as_ref() {
            crate::persist::save_autosave(
                record,
                cursor,
                play,
                scratch,
                next_note,
                start_owners,
                saved_path,
            );
        }
    });
    // What each change to the game replaced, for Undo.
    use_effect(move || state.watch_changes());
    // The move box's text keeps meaning the move it did when the notation
    // changes (Settings ▸ Appearance ▸ Coordinates, or the word list's).
    let mut box_notation = use_signal(|| None::<crate::notation::Notation>);
    use_effect(move || {
        let now = state.notation();
        let before = box_notation.peek().unwrap_or(now);
        box_notation.set(Some(now));
        if before != now {
            let mut move_text = state.move_text;
            let rewritten = before.rewritten_in(now, &move_text.peek());
            move_text.set(rewritten);
        }
    });
    // The game tabs, kept for the next run (T5).
    use_effect(move || crate::persist::save_tabs(&state.stored_tabs()));
    // The page's language, for its hyphenation and its screen readers.
    use_effect(move || {
        let language = crate::i18n::chosen_language(state.settings.read().language.as_deref());
        document::eval(&format!(
            "document.documentElement.lang = {:?};",
            language.code()
        ));
    });
    use_effect(move || {
        let theme = state.settings.read().theme.attribute();
        document::eval(&format!(
            "document.documentElement.dataset.theme = {theme:?};"
        ));
    });
    // Colors of your own and the tiles' typeface (appearance.rs), over the
    // theme's: a style element of their own, its text replaced as they
    // change.
    use_effect(move || {
        let style = {
            let settings = state.settings.read();
            crate::appearance::custom_style(&settings.colors, settings.tile_font)
        };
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
    // The language spoken (i18n.rs): everything under the window is drawn
    // anew when it changes, its text read again. Set before the title is
    // made, so the title speaks it too.
    let language = crate::i18n::speak_chosen(state.settings.read().language.as_deref());
    // The players, and `*` while the game has changes not saved.
    let title = state.window_title();
    // The window's own title bar too, which on Wayland doesn't follow the
    // page's title (platform/desktop.rs).
    let mut shown_title = use_signal(String::new);
    if *shown_title.peek() != title {
        shown_title.set(title.clone());
    }
    use_effect(move || crate::platform::set_window_title(&shown_title.read()));
    let settings = state.settings.read().clone();
    let tile_style = settings.tile_style.attribute();
    let column_gap = settings.column_spacing;
    let report_width = settings.report_width;
    // How blanks on the board look, and the tiles' sizes (Settings ▸
    // Appearance).
    let blanks = if settings.blank_lowercase {
        "lower"
    } else {
        "upper"
    };
    let blank_mark = settings.blank_mark.attribute();
    // Letter scores on the tiles, or none (Settings ▸ Appearance).
    let tile_values = if settings.tile_values {
        ""
    } else {
        "no-tile-values"
    };
    // A Summary tab shown covers the panels (components/summary.rs).
    let summary_class = if crate::components::summary::shown_run(&state).is_some() {
        "summary-shown"
    } else {
        ""
    };
    let tile_scale = f64::from(settings.tile_text_size.clamp(50, 200)) / 100.0;
    let blank_mark_scale = f64::from(settings.blank_mark_width.clamp(25, 800)) / 100.0;
    // Below 100% the rack shrinks within its room; above, the largest its
    // tiles may be grows, and the panel with them.
    let rack_scale = f64::from(settings.rack_size.clamp(30, 100)) / 100.0;
    let rack_grow = f64::from(settings.rack_size.clamp(100, 200)) / 100.0;
    let zen = settings.zen;
    rsx! {
        document::Title { "{title}" }
        document::Meta { name: "viewport", content: "width=device-width, initial-scale=1, viewport-fit=cover" }
        document::Stylesheet { href: MAIN_CSS }
        Fonts {}
        div {
            class: "app tiles-{tile_style} blanks-{blanks} blank-mark-{blank_mark} {tile_values} {summary_class}",
            style: "--column-gap: {column_gap}px; --report-width: {report_width}px; --tile-text-scale: {tile_scale}; --rack-scale: {rack_scale}; --rack-grow: {rack_grow}; --blank-mark-scale: {blank_mark_scale};",
            // GCG files dropped anywhere on the window open as the files the
            // system sends do (AppState::open_dropped_files). The dialogs'
            // drop zones keep their own drops; a tab or a tile dragged
            // carries no files.
            ondragover: move |event| event.prevent_default(),
            ondrop: move |event| async move {
                let files = event.files();
                if files.is_empty() {
                    return;
                }
                event.prevent_default();
                let (read, failed) = read_dropped_files(files).await;
                state.open_dropped_files(read, failed);
            },
            // Keyed by the language, so that a new one draws everything
            // anew: a list of one, as Dioxus heeds a key only in a list
            // (language_tests::a_key_redraws_only_in_a_list).
            for language in [language] {
                Fragment { key: "{language.code()}",
                    // Zen mode (components/zen.rs) in place of the menus and panels.
                    if zen {
                        crate::components::zen::ZenView {}
                    } else {
                        TopBar {}
                        crate::update::UpdateBanner {}
                        Dock {}
                        crate::components::summary::SummaryView {}
                        StatusBar {}
                    }
                    crate::toasts::Toasts {}
                    Dialogs {}
                }
            }
        }
    }
}

/// The games in files dropped on the window, `(text, name)`, the name a
/// full path where the platform gives one (the desktop), so that Save
/// writes back to the file; and why each other file wasn't read. Only GCG
/// and CGP files (or plain text) are read.
async fn read_dropped_files(
    files: Vec<dioxus::html::FileData>,
) -> (Vec<(String, String)>, Vec<String>) {
    let mut read = Vec::new();
    let mut failed = Vec::new();
    for file in files {
        let name = file.name();
        if !is_game_file(&name) {
            failed.push(tr!("{name}: not a GCG file.", name));
            continue;
        }
        match file.read_string().await {
            Ok(text) => {
                let path = file.path();
                let source = if path.is_absolute() {
                    path.to_string_lossy().to_string()
                } else {
                    name
                };
                read.push((text, source));
            }
            Err(failure) => failed.push(format!("{name}: {failure}")),
        }
    }
    (read, failed)
}

/// Whether a file dropped on the window, by its name, holds a game: a
/// GCG, a CGP, or plain text, as the Open GCG dialog's chooser takes.
fn is_game_file(name: &str) -> bool {
    let name = name.to_ascii_lowercase();
    [".gcg", ".cgp", ".txt"]
        .iter()
        .any(|extension| name.ends_with(extension))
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
    // The width the Engine's columns need (assets/dock.js).
    let engine_want = crate::layout::engine_need(&state.settings.read());
    // Settings ▸ Appearance ▸ Hide the unseen tiles takes their panel out,
    // and a column that holds nothing else, with the divider beside it.
    // They stay in the layout, hidden, so the dividers keep their places.
    let hide_unseen = state.settings.read().hide_unseen;
    let slot_hidden =
        move |slot: &Slot| hide_unseen && slot.panels.iter().all(|panel| *panel == PanelId::Unseen);
    let column_hidden = |column_idx: usize| {
        layout
            .columns
            .get(column_idx)
            .is_some_and(|column| column.slots.iter().all(slot_hidden))
    };
    // A divider goes with the panel after it, or, for the first panel, the
    // one before it.
    let split_hidden = |hidden: &dyn Fn(usize) -> bool, after_idx: usize| {
        hidden(after_idx) || (after_idx == 1 && hidden(0))
    };
    rsx! {
        main { class: "dock", "data-fit": layout.fit, "data-engine-want": engine_want,
            for (column_idx, column) in layout.columns.iter().enumerate() {
                Fragment { key: "column-{column_idx}",
                    if column_idx > 0 {
                        div {
                            class: if split_hidden(&column_hidden, column_idx) { "splitter splitter-columns panel-hidden" } else { "splitter splitter-columns" },
                            role: "separator",
                            "aria-orientation": "vertical",
                            "data-split": "columns",
                            "data-index": "{column_idx - 1}",
                        }
                    }
                    div {
                        class: if column_hidden(column_idx) { "dock-column panel-hidden" } else { "dock-column" },
                        style: "flex: {column.size} {column.size} 0px;",
                        "data-key": column.slots.first().map(|slot| slot.lead().key()).unwrap_or_default(),
                        // Its panels, which tell assets/dock.js what the column is for.
                        "data-holds": column.slots.iter().flat_map(|slot| slot.panels.iter()).map(|panel| panel.key()).collect::<Vec<_>>().join(" "),
                        // The least width the column keeps (assets/dock.js).
                        "data-min": column.slots.iter().flat_map(|slot| slot.panels.iter()).map(|panel| panel.min_width()).max().unwrap_or_default(),
                        DockRail { panels: column.slots.iter().filter(|slot| !slot_hidden(slot)).flat_map(|slot| slot.panels.clone()).collect::<Vec<_>>() }
                        button {
                            class: "dock-fold",
                            title: tr!("Fold this column into a rail again"),
                            {trc!("verb", "Fold")}
                        }
                        div { class: "dock-stack",
                            for (slot_idx, (slot, flex)) in column.slots.iter().zip(Layout::slot_flex(column)).enumerate() {
                                Fragment { key: "{slot.lead().key()}",
                                    if slot_idx > 0 {
                                        div {
                                            class: if split_hidden(&|at: usize| column.slots.get(at).is_some_and(slot_hidden), slot_idx) { "splitter splitter-rows panel-hidden" } else { "splitter splitter-rows" },
                                            role: "separator",
                                            "aria-orientation": "horizontal",
                                            "data-split": "slots",
                                            "data-column": "{column_idx}",
                                            "data-index": "{slot_idx - 1}",
                                        }
                                    }
                                    DockPanel { slot: slot.clone(), flex, hidden: slot_hidden(slot) }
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
                    // i18n: {panel} is a panel's name, such as History.
                    title: tr!("Show {panel}", panel = panel.title()),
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
                title: tr!("Keep this column open, making the board smaller"),
                span { class: "rail-label", {tr!("Keep open")} }
            }
        }
    }
}

#[component]
fn DockPanel(slot: Slot, flex: String, #[props(default)] hidden: bool) -> Element {
    let state = use_context::<AppState>();
    let order = *state.tab_order.read();
    let shown = slot.shown(&order);
    let tabs = slot.is_tabs();
    let lead = slot.lead();
    // The panel shown: the tab shown in a box of tabs.
    let panel = match shown {
        Some(Tab::History) => PanelId::History,
        Some(Tab::Engine) => PanelId::Engine,
        None => lead,
    };
    // The panel's own text size (Settings, or Ctrl+= and Ctrl+− in it),
    // always written out: an empty style leaves the last tab's zoom behind.
    // The score boxes size their text to their room, so theirs scales that.
    let body_style = match panel {
        PanelId::History | PanelId::Engine | PanelId::Notes => {
            format!("zoom: {}%;", state.settings.read().panel_text_size(panel))
        }
        PanelId::Scores => format!(
            "--scores-text-scale: {};",
            f64::from(state.settings.read().scores_text_size) / 100.0
        ),
        _ => String::new(),
    };
    let mut text_panel = state.text_panel;
    let mut mark_text_panel = move || {
        if *text_panel.peek() != panel {
            text_panel.set(panel);
        }
    };
    // A panel given a share of the column, rather than its content's
    // height, may scale its content to the room (the score boxes do).
    let shared = if flex.ends_with(" 0px") {
        " shared"
    } else {
        ""
    };
    let kind = if tabs { "tabs" } else { lead.key() };
    // The rack at least as tall as its divider was dragged to, but never
    // more than half the window.
    let rack_height = Layout::rack_height(&slot)
        .map(|height| format!(" min-height: min({}px, 50vh);", height.round()))
        .unwrap_or_default();
    let hidden_class = if hidden { " panel-hidden" } else { "" };
    // A box of one tab needs no tab to pick: it has a grip, as the other
    // panels do.
    let header = tabs && slot.panels.len() > 1;
    let solo = if tabs && !header { " solo" } else { "" };
    let label = slot
        .panels
        .iter()
        .map(|panel| panel.title())
        .collect::<Vec<_>>()
        .join(", ");
    rsx! {
        section {
            class: "dock-panel panel-{kind}{shared}{solo}{hidden_class}",
            style: "flex: {flex};{rack_height}",
            "data-panel": lead.key(),
            "data-rack-height": Layout::rack_height(&slot).map(|height| height.round().to_string()),
            "aria-label": "{label}",
            // The panel Ctrl+=, Ctrl+− and Ctrl+0 size.
            onpointerdown: move |_| mark_text_panel(),
            onfocusin: move |_| mark_text_panel(),
            // Panels have no titles: the grip carries one, in its corner, or
            // beside the tabs. A tab is dragged by its name, out of its box
            // or into another's.
            if header {
                div { class: "panel-header",
                    span { class: "grip", title: tr!("Drag to move this panel"), "aria-hidden": "true", "⠿" }
                    div { class: "tabs", role: "tablist",
                        for panel in slot.panels.clone() {
                            if let Some(id) = panel.tab() {
                                button {
                                    key: "{panel.key()}",
                                    role: "tab",
                                    class: if shown == Some(id) { "tab active" } else { "tab" },
                                    "data-tab": panel.key(),
                                    "aria-selected": shown == Some(id),
                                    title: tr!("Drag to move this tab"),
                                    onclick: move |_| state.select_tab(id),
                                    "{panel.title()}"
                                }
                            }
                        }
                    }
                }
            } else {
                span { class: "grip corner-grip", title: tr!("Drag to move this panel"), "aria-hidden": "true", "⠿" }
            }
            div {
                class: "dock-body",
                style: "{body_style}",
                // The unseen tiles hold nothing that takes the keyboard, so
                // their box does, to scroll them where they overflow.
                tabindex: (shown.is_none() && lead == PanelId::Unseen).then_some("0"),
                match (shown, lead) {
                    (Some(Tab::History), _) => rsx! { HistoryPanel {} },
                    (Some(Tab::Engine), _) => rsx! { EnginePanel {} },
                    (None, PanelId::Board) => rsx! {
                        div { class: "board-area", Board {} }
                    },
                    (None, PanelId::Rack) => rsx! { RackPanel {} },
                    (None, PanelId::Unseen) if hidden => rsx! {},
                    (None, PanelId::Unseen) => rsx! { UnseenStrip {} },
                    (None, PanelId::Notes) => rsx! { NoteBox {} },
                    (None, _) => rsx! { ScoresPanel {} },
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::is_game_file;

    #[test]
    fn only_games_dropped_on_the_window_are_read() {
        for name in ["11-Clinchy.gcg", "GAME.GCG", "position.cgp", "notes.txt"] {
            assert!(is_game_file(name), "{name}");
        }
        for name in [
            "board.png",
            "games.zip",
            "gcg",
            "a.gcg.bak",
            "California-Open-2026-GCGs",
        ] {
            assert!(!is_game_file(name), "{name}");
        }
    }
}

#[cfg(test)]
mod language_tests {
    use dioxus::prelude::*;
    use std::sync::atomic::{AtomicU8, AtomicUsize, Ordering};

    static KEY: AtomicU8 = AtomicU8::new(0);
    static PLAIN: AtomicUsize = AtomicUsize::new(0);
    static LISTED: AtomicUsize = AtomicUsize::new(0);

    #[component]
    fn Plain() -> Element {
        PLAIN.fetch_add(1, Ordering::SeqCst);
        rsx! { div {} }
    }

    #[component]
    fn Listed() -> Element {
        LISTED.fetch_add(1, Ordering::SeqCst);
        rsx! { div {} }
    }

    fn keyed() -> Element {
        let key = KEY.load(Ordering::SeqCst);
        rsx! {
            Fragment { key: "{key}", Plain {} }
            for key in [key] {
                Fragment { key: "{key}", Listed {} }
            }
        }
    }

    /// Why App keys its contents by the language in a list of one: a new
    /// key there draws them anew, which a key alone doesn't.
    #[test]
    fn a_key_redraws_only_in_a_list() {
        let mut dom = VirtualDom::new(keyed);
        dom.rebuild_in_place();
        KEY.store(1, Ordering::SeqCst);
        dom.mark_dirty(ScopeId::APP);
        dom.render_immediate(&mut dioxus::dioxus_core::NoOpMutations);
        assert_eq!(LISTED.load(Ordering::SeqCst), 2);
        assert_eq!(PLAIN.load(Ordering::SeqCst), 1);
    }
}
