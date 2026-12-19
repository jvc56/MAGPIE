use crate::state::{AppState, Dialog, SettingsSection};
use dioxus::prelude::*;

/// A menu's item: its label, the shortcut shown beside it, whether it is
/// available, and what it does.
#[derive(Clone, PartialEq)]
struct Item {
    label: String,
    keys: String,
    enabled: bool,
    action: Callback<()>,
}

/// A row of a menu: an item, the heading of a group of them, or an item
/// that opens a list of its own beside the menu.
enum Entry {
    Item(Item),
    Heading(&'static str),
    Sub(&'static str, Vec<Item>),
}

/// The menu that opens the Settings window, rather than a list.
const SETTINGS_MENU: &str = "Settings";

/// One row of menus: Game, Settings and Help, then the box a game is
/// imported from. Moves are made in the Moves tab, and the arrows by the
/// rack go through the game.
#[component]
pub fn TopBar() -> Element {
    let state = use_context::<AppState>();
    let mut open = use_signal(|| None::<&'static str>);
    // The list open beside the menu, by its item's label.
    let mut sub_open = use_signal(|| None::<&'static str>);
    let mut dialog = state.dialog;
    let has_game = state.record.read().is_some();
    let show = move |opened: Dialog| Callback::new(move |()| dialog.set(Some(opened.clone())));
    // The key each action has now (Help ▸ Keyboard shortcuts).
    let settings = state.settings.read().clone();
    let key = |action: &str| {
        settings
            .shortcut_key(action)
            .map(|written| crate::shortcuts::display_key(&written))
            .unwrap_or_default()
    };
    let item = |label: &str, keys: String, enabled: bool, action: Callback<()>| Item {
        label: label.to_string(),
        keys,
        enabled,
        action,
    };
    let mut game_items = vec![
        Entry::Heading("Game"),
        Entry::Item(item(
            "New game…",
            key("newGame"),
            true,
            Callback::new(move |()| state.open_game_dialog(Dialog::NewGame, false)),
        )),
        Entry::Item(item(
            "New game in new tab…",
            key("newGameTab"),
            true,
            Callback::new(move |()| state.open_game_dialog(Dialog::NewGame, true)),
        )),
        Entry::Item(item(
            "Open GCG…",
            key("open"),
            true,
            Callback::new(move |()| state.open_game_dialog(Dialog::OpenGcg, false)),
        )),
        Entry::Item(item(
            "Open GCG in new tab…",
            key("openTab"),
            true,
            Callback::new(move |()| state.open_game_dialog(Dialog::OpenGcg, true)),
        )),
    ];
    if crate::platform::FOLLOW_WOOGLES {
        game_items.push(Entry::Item(item(
            "Follow Woogles game…",
            String::new(),
            true,
            show(Dialog::FollowWoogles),
        )));
    }
    game_items.push(Entry::Heading("Save and share"));
    game_items.push(Entry::Item(item(
        "Save GCG",
        key("save"),
        has_game,
        Callback::new(move |()| state.save_gcg()),
    )));
    game_items.push(Entry::Item(item(
        "Save GCG as…",
        key("saveAs"),
        has_game,
        Callback::new(move |()| state.save_gcg_as()),
    )));
    game_items.push(Entry::Item(item(
        "Share…",
        String::new(),
        true,
        show(Dialog::Share),
    )));
    if crate::platform::ANNOTATION {
        game_items.push(Entry::Item(item(
            "Streaming mode…",
            String::new(),
            true,
            show(Dialog::Settings(SettingsSection::Annotation)),
        )));
    }
    if !crate::platform::WEB {
        game_items.push(Entry::Heading("Analysis"));
        game_items.push(Entry::Item(item(
            "Analyze…",
            String::new(),
            true,
            Callback::new(move |()| state.analyze_folder()),
        )));
        // A closed Summary tab comes back from here (or Ctrl+Shift+T): the
        // last closed, and the others in a list of their own.
        let closed = state.closed_runs();
        if let Some((run, folder)) = closed.first().cloned() {
            game_items.push(Entry::Item(item(
                &format!("Reopen summary: {folder}"),
                key("reopenSummary"),
                true,
                Callback::new(move |()| state.reopen_summary(Some(run))),
            )));
        }
        if closed.len() > 1 {
            game_items.push(Entry::Sub(
                "Older summaries",
                closed
                    .into_iter()
                    .skip(1)
                    .map(|(run, folder)| {
                        item(
                            &format!("Reopen summary: {folder}"),
                            String::new(),
                            true,
                            Callback::new(move |()| state.reopen_summary(Some(run))),
                        )
                    })
                    .collect(),
            ));
        }
    }
    game_items.push(Entry::Heading("MAGPIE"));
    game_items.push(Entry::Item(item(
        "Anagram Search…",
        key("words"),
        true,
        show(Dialog::Words),
    )));
    game_items.push(Entry::Item(item(
        "Zen mode",
        key("zen"),
        true,
        Callback::new(move |()| state.set_zen(true)),
    )));
    game_items.push(Entry::Item(item(
        "Lexicons…",
        String::new(),
        true,
        show(Dialog::Lexicons),
    )));
    if !crate::platform::WEB {
        game_items.push(Entry::Item(item(
            "Check for updates…",
            String::new(),
            true,
            Callback::new(move |()| state.check_for_update_now()),
        )));
    }
    game_items.push(Entry::Item(item(
        "Reset…",
        String::new(),
        true,
        show(Dialog::Reset),
    )));
    if !crate::platform::WEB {
        game_items.push(Entry::Item(item(
            "Quit",
            key("quit"),
            true,
            Callback::new(|()| crate::platform::quit()),
        )));
    }
    let help_items = vec![
        Entry::Item(item(
            "Using MAGPIEdx",
            String::new(),
            true,
            show(Dialog::Guide),
        )),
        Entry::Item(item(
            "Keyboard shortcuts",
            String::new(),
            true,
            show(Dialog::Shortcuts),
        )),
        Entry::Item(item(
            "About MAGPIE",
            String::new(),
            true,
            show(Dialog::About),
        )),
    ];
    let menus: Vec<(&'static str, Vec<Entry>)> = vec![
        ("MAGPIEdx", game_items),
        // The Settings window, rather than items (SETTINGS_MENU).
        (SETTINGS_MENU, Vec::new()),
        ("Help", help_items),
    ];
    let current = *open.read();
    rsx! {
        nav { class: "topbar", "aria-label": "Menu",
            if current.is_some() {
                div { class: "menu-scrim", onclick: move |_| open.set(None) }
            }
            for (name, items) in menus {
                div {
                    key: "{name}",
                    class: "menu",
                    onkeydown: move |event| {
                        if event.key() == Key::Escape {
                            event.stop_propagation();
                            open.set(None);
                        }
                    },
                    button {
                        class: if current == Some(name) { "menu-button open" } else { "menu-button" },
                        "aria-haspopup": if name == SETTINGS_MENU { "dialog" } else { "menu" },
                        "aria-expanded": current == Some(name),
                        onclick: move |_| {
                            if name == SETTINGS_MENU {
                                open.set(None);
                                dialog.set(Some(Dialog::Settings(SettingsSection::default())));
                                return;
                            }
                            let was = *open.read();
                            sub_open.set(None);
                            open.set(if was == Some(name) { None } else { Some(name) });
                        },
                        // With a menu open, pointing at another opens it, as
                        // in a desktop menu bar.
                        onmouseenter: move |_| {
                            let was = *open.read();
                            if was.is_some() && was != Some(name) && name != SETTINGS_MENU {
                                open.set(Some(name));
                            }
                        },
                        "{name}"
                    }
                    if current == Some(name) {
                        div {
                            class: "menu-list",
                            role: "menu",
                            "aria-label": "{name}",
                            // Focus goes into the menu as it opens, so Tab
                            // reaches its items and Escape closes it.
                            tabindex: "-1",
                            onmounted: move |element| async move {
                                let _ = element.data().set_focus(true).await;
                            },
                            for (at, entry) in items.into_iter().enumerate() {
                                match entry {
                                    Entry::Heading(heading) => rsx! {
                                        div {
                                            key: "heading-{heading}",
                                            class: if at == 0 { "menu-heading first" } else { "menu-heading" },
                                            role: "presentation",
                                            "{heading}"
                                        }
                                    },
                                    Entry::Item(item) => rsx! {
                                        MenuItem { item, open, sub_open, top: true }
                                    },
                                    Entry::Sub(label, items) => rsx! {
                                        div { key: "sub-{label}", class: "menu-sub",
                                            button {
                                                role: "menuitem",
                                                "aria-haspopup": "menu",
                                                "aria-expanded": *sub_open.read() == Some(label),
                                                onclick: move |event| {
                                                    event.stop_propagation();
                                                    let was = *sub_open.peek();
                                                    sub_open.set(if was == Some(label) { None } else { Some(label) });
                                                },
                                                onmouseenter: move |_| sub_open.set(Some(label)),
                                                span { "{label}" }
                                                span { class: "menu-keys", "aria-hidden": "true", "▸" }
                                            }
                                            if *sub_open.read() == Some(label) {
                                                div { class: "menu-list submenu", role: "menu", "aria-label": "{label}",
                                                    for item in items {
                                                        MenuItem { item, open, sub_open, top: false }
                                                    }
                                                }
                                            }
                                        }
                                    },
                                }
                            }
                        }
                    }
                }
            }
            if !crate::platform::WEB {
                span { class: "topbar-divider", "aria-hidden": "true" }
                ImportBox {}
            }
            crate::components::game_tabs::TabStrip {}
        }
    }
}

/// A menu's item. Pointing at one in the menu itself closes a list open
/// beside it (`top`).
#[component]
fn MenuItem(
    item: Item,
    open: Signal<Option<&'static str>>,
    sub_open: Signal<Option<&'static str>>,
    top: bool,
) -> Element {
    let mut open = open;
    let mut sub_open = sub_open;
    let action = item.action;
    rsx! {
        button {
            key: "{item.label}",
            role: "menuitem",
            "aria-label": "{item.label}",
            "aria-keyshortcuts": (!item.keys.is_empty()).then(|| item.keys.replace("Ctrl", "Control")),
            disabled: !item.enabled,
            onmouseenter: move |_| {
                if top && sub_open.peek().is_some() {
                    sub_open.set(None);
                }
            },
            onclick: move |_| {
                open.set(None);
                sub_open.set(None);
                action.call(());
            },
            span { "{item.label}" }
            span { class: "menu-keys", "aria-hidden": "true", "{item.keys}" }
        }
    }
}

/// Load, then the box for a cross-tables or Woogles game, a GCG file's
/// link or a CGP, loaded as it is entered. A failure shows under the box
/// until the text changes.
#[component]
fn ImportBox() -> Element {
    let state = use_context::<AppState>();
    let mut gcg_error = state.gcg_error;
    let mut source = use_signal(String::new);
    let mut sent = use_signal(|| None::<String>);
    let busy = *state.busy.read();
    let record = state.record;
    // The box empties once the game it imported opens.
    use_effect(move || {
        let _ = record.read();
        if sent.peek().is_some() && gcg_error.peek().is_none() && !*state.busy.peek() {
            sent.set(None);
            source.set(String::new());
        }
    });
    let failed = sent
        .read()
        .is_some()
        .then(|| gcg_error.read().clone())
        .flatten();
    let importing = busy && sent.read().is_some();
    rsx! {
        form {
            class: "import-box",
            role: "search",
            "aria-label": "Load a game",
            onsubmit: move |event| {
                event.prevent_default();
                let text = source.read().trim().to_string();
                if text.is_empty() || *state.busy.peek() {
                    return;
                }
                sent.set(Some(text.clone()));
                state.import_game(text);
            },
            button {
                class: "primary",
                r#type: "submit",
                title: "Load the game entered (Ctrl+click: in a new tab)",
                onclick: move |event| {
                    let modifiers = event.modifiers();
                    if modifiers.ctrl() || modifiers.meta() {
                        event.prevent_default();
                        let text = source.read().trim().to_string();
                        if text.is_empty() || *state.busy.peek() {
                            return;
                        }
                        sent.set(Some(text.clone()));
                        state.import_game_in(text, true);
                    }
                },
                disabled: source.read().trim().is_empty() || busy,
                if importing { "Loading…" } else { "Load" }
            }
            input {
                r#type: "text",
                autocomplete: "off",
                spellcheck: "false",
                "aria-label": "Game to load",
                title: "A cross-tables or Woogles game: its number, id or link; a link to a GCG file; a CGP; or, on the desktop, a GCG or CGP file's path. Enter loads it; Ctrl+Shift+Enter loads it in a new tab.",
                onkeydown: move |event| {
                    let modifiers = event.modifiers();
                    let in_new_tab = ((modifiers.ctrl() || modifiers.meta()) && modifiers.shift()) || modifiers.alt();
                    if event.key() == Key::Enter && in_new_tab {
                        event.prevent_default();
                        let text = source.read().trim().to_string();
                        if text.is_empty() || *state.busy.peek() {
                            return;
                        }
                        sent.set(Some(text.clone()));
                        state.import_game_in(text, true);
                    }
                },
                placeholder: "Enter a game ID, URL, or CGP",
                value: "{source}",
                oninput: move |event| {
                    source.set(event.value());
                    if sent.peek().is_some() {
                        sent.set(None);
                        gcg_error.set(None);
                    }
                },
            }
            if let Some(error) = failed {
                p { class: "import-error error", role: "alert", "{error}" }
            }
        }
    }
}

/// Start and Back, left of the rack, or Forward and End, right of it.
#[component]
pub fn NavButtons(forward: bool) -> Element {
    let state = use_context::<AppState>();
    // Analyze game leaves the turns free to visit (navigate).
    let blocked = *state.busy.read() || *state.thinking.read();
    let cursor = *state.cursor.read();
    let last = state.last_turn();
    rsx! {
        if forward {
            div { class: "nav-bar nav-forward", role: "group", "aria-label": "Later positions",
                button { disabled: blocked || cursor >= last, title: "Forward (Ctrl+F)", "aria-label": "Forward", onclick: move |_| state.navigate(cursor + 1),
                    NavIcon { path: "M9 5l7 7-7 7" }
                }
                button { disabled: blocked || cursor >= last, title: "Last position (Ctrl+End)", "aria-label": "End", onclick: move |_| state.navigate(last),
                    NavIcon { path: "M6 5l7 7-7 7M18 5v14" }
                }
            }
        } else {
            div { class: "nav-bar nav-back", role: "group", "aria-label": "Earlier positions",
                button { disabled: blocked || cursor == 0, title: "First position (Ctrl+Home)", "aria-label": "Start", onclick: move |_| state.navigate(0),
                    NavIcon { path: "M18 5l-7 7 7 7M6 5v14" }
                }
                button { disabled: blocked || cursor == 0, title: "Back (Ctrl+B)", "aria-label": "Back", onclick: move |_| state.navigate(cursor.saturating_sub(1)),
                    NavIcon { path: "M15 5l-7 7 7 7" }
                }
            }
        }
    }
}

/// A navigation arrow, the same size and weight for each.
#[component]
fn NavIcon(path: &'static str) -> Element {
    rsx! {
        svg {
            view_box: "0 0 24 24",
            width: "18",
            height: "18",
            "aria-hidden": "true",
            fill: "none",
            stroke: "currentColor",
            stroke_width: "2.4",
            stroke_linecap: "round",
            stroke_linejoin: "round",
            path { d: path }
        }
    }
}
