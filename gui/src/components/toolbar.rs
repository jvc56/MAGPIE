use crate::game_preview::{
    cross_tables_details_url, load_target, remote_source, site_of, GameSummary, RemoteSource,
};
use crate::menus::Command;
use crate::state::AppState;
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

/// What a menu of one item does: its button does it at once, with no list
/// to choose from.
fn only_action(entries: &[Entry]) -> Option<Callback<()>> {
    match entries {
        [Entry::Item(item)] => Some(item.action),
        _ => None,
    }
}

/// One row of menus: Game, Analyze, Settings and Help, then the box a game
/// is imported from. Moves are made in the Moves tab, and the arrows by the
/// rack go through the game. Where the menus are in the system's menu bar
/// (macOS, menus.rs), the row starts at the box. Each item runs its
/// command as the menu bar's does (`AppState::run_command`).
#[component]
pub fn TopBar() -> Element {
    let state = use_context::<AppState>();
    let mut open = use_signal(|| None::<&'static str>);
    // The list open beside the menu, by its item's label.
    let mut sub_open = use_signal(|| None::<&'static str>);
    let has_game = state.record.read().is_some();
    let act = move |command: Command| Callback::new(move |()| state.run_command(command));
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
        Entry::Item(item(
            tr!("New game…"),
            key("newGame"),
            true,
            act(Command::NewGame),
        )),
        Entry::Item(item(
            tr!("New game in new tab…"),
            key("newGameTab"),
            true,
            act(Command::NewGameTab),
        )),
        Entry::Item(item(
            tr!("Open GCG…"),
            key("open"),
            true,
            act(Command::OpenGcg),
        )),
        Entry::Item(item(
            tr!("Open GCG in new tab…"),
            key("openTab"),
            true,
            act(Command::OpenGcgTab),
        )),
        Entry::Item(item(
            tr!("Find a cross-tables game…"),
            key("findGames"),
            true,
            act(Command::FindGames),
        )),
    ];
    if crate::platform::FOLLOW_WOOGLES {
        game_items.push(Entry::Item(item(
            tr!("Follow Woogles game…"),
            String::new(),
            true,
            act(Command::FollowWoogles),
        )));
    }
    game_items.push(Entry::Item(item(
        tr!("Overtime penalties…"),
        String::new(),
        state.can_set_overtime(),
        act(Command::Overtime),
    )));
    game_items.push(Entry::Heading(tr!("Save and share")));
    game_items.push(Entry::Item(item(
        tr!("Save GCG"),
        key("save"),
        has_game,
        act(Command::Save),
    )));
    game_items.push(Entry::Item(item(
        tr!("Save GCG as…"),
        key("saveAs"),
        has_game,
        act(Command::SaveAs),
    )));
    game_items.push(Entry::Item(item(
        tr!("Share…"),
        String::new(),
        true,
        act(Command::Share),
    )));
    let mut analyze_items = Vec::new();
    if !crate::platform::WEB {
        analyze_items.push(Entry::Item(item(
            tr!("Analyze game(s)…"),
            String::new(),
            true,
            act(Command::Analyze),
        )));
    }
    analyze_items.push(Entry::Item(item(
        tr!("Analyze all games in every tab…"),
        String::new(),
        state.has_open_games(),
        act(Command::AnalyzeTabs),
    )));
    let can_analyze = state.can_analyze_game();
    analyze_items.push(Entry::Sub(
        tr!("Analyze current game"),
        state
            .analysis_choices()
            .into_iter()
            .map(|(seat, label)| {
                // The shortcut analyzes for whoever was chosen last.
                let keys = if settings.analysis_player == seat {
                    key("analyzeGame")
                } else {
                    String::new()
                };
                item(&label, keys, can_analyze, act(Command::AnalyzeGame(seat)))
            })
            .collect(),
    ));
    // A closed Summary tab comes back from here (or Ctrl+Shift+T): the last
    // closed, and the others in a list of their own.
    let closed = state.closed_runs();
    if let Some((run, folder)) = closed.first().cloned() {
        analyze_items.push(Entry::Item(item(
            &tr!("Reopen summary: {folder}", folder),
            key("reopenSummary"),
            true,
            act(Command::ReopenSummary(run)),
        )));
    }
    if closed.len() > 1 {
        analyze_items.push(Entry::Sub(
            tr!("Older summaries"),
            closed
                .into_iter()
                .skip(1)
                .map(|(run, folder)| {
                    item(
                        &tr!("Reopen summary: {folder}", folder),
                        String::new(),
                        true,
                        act(Command::ReopenSummary(run)),
                    )
                })
                .collect(),
        ));
    }
    game_items.push(Entry::Heading("MAGPIE"));
    game_items.push(Entry::Item(item(
        tr!("Anagram Search…"),
        key("words"),
        true,
        act(Command::Words),
    )));
    if crate::platform::CONTRIBUTE {
        game_items.push(Entry::Item(item(
            tr!("Contribute…"),
            String::new(),
            true,
            act(Command::Contribute),
        )));
    }
    if !crate::platform::WEB {
        game_items.push(Entry::Item(item(
            tr!("Check for updates…"),
            String::new(),
            true,
            act(Command::CheckForUpdates),
        )));
        game_items.push(Entry::Item(item(
            tr!("Quit"),
            key("quit"),
            true,
            act(Command::Quit),
        )));
    }
    let help_items = vec![
        Entry::Item(item(
            tr!("Using MAGPIEdx"),
            String::new(),
            true,
            act(Command::Guide),
        )),
        Entry::Item(item(
            tr!("Keyboard shortcuts"),
            String::new(),
            true,
            act(Command::Shortcuts),
        )),
        Entry::Item(item(
            tr!("About MAGPIE"),
            String::new(),
            true,
            act(Command::About),
        )),
    ];
    // None where the menu bar has them (menus.rs). Each by its name, which
    // `open` keeps, and its label.
    let menus: Vec<(&'static str, &'static str, Vec<Entry>)> = if crate::platform::NATIVE_MENU {
        Vec::new()
    } else {
        let settings = trc!("menu", "Settings");
        // Of one item, so its button opens it at once (only_action).
        let settings_items = vec![Entry::Item(item(
            settings,
            String::new(),
            true,
            act(Command::Settings),
        ))];
        vec![
            ("Game", trc!("menu", "Game"), game_items),
            ("Analyze", trc!("menu", "Analyze"), analyze_items),
            ("Settings", settings, settings_items),
            ("Help", trc!("menu", "Help"), help_items),
        ]
    };
    let menus = menus.into_iter().map(|(name, label, items)| {
        let only = only_action(&items);
        (name, label, items, only)
    });
    let current = *open.read();
    rsx! {
        nav { class: "topbar", "aria-label": tr!("Menu"),
            if current.is_some() {
                div { class: "menu-scrim", onclick: move |_| open.set(None) }
            }
            for (name, label, items, only) in menus {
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
                        "aria-haspopup": if only.is_some() { "dialog" } else { "menu" },
                        "aria-expanded": current == Some(name),
                        onclick: move |_| {
                            if let Some(action) = only {
                                open.set(None);
                                action.call(());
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
                            if was.is_some() && was != Some(name) && only.is_none() {
                                open.set(Some(name));
                            }
                        },
                        "{label}"
                    }
                    if current == Some(name) && only.is_none() {
                        div {
                            class: "menu-list",
                            role: "menu",
                            "aria-label": "{label}",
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
                                                // Opens it, never closes it: pointing at the item, or a
                                                // tap, which points first, has it open by the click.
                                                onclick: move |event| {
                                                    event.stop_propagation();
                                                    sub_open.set(Some(label));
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
            if !crate::platform::NATIVE_MENU {
                span { class: "topbar-divider", "aria-hidden": "true" }
            }
            ImportBox {}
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
            // Named by its label, the text it shows: the keys beside it are
            // hidden from screen readers, which hear them as its shortcut.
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
/// link or a CGP, loaded as it is entered. A game to be downloaded is
/// looked up as it is typed or pasted, and shown under the box (its
/// players, and its event and date when the site gives them) before it
/// loads (game_preview.rs); a failure shows under the box until the text
/// changes.
#[component]
fn ImportBox() -> Element {
    let state = use_context::<AppState>();
    let mut gcg_error = state.gcg_error;
    let mut source = use_signal(String::new);
    let mut sent = use_signal(|| None::<String>);
    // The latest lookup's text and what it found, and how many lookups
    // the typing has started: a lookup the text has since moved on from
    // is dropped.
    let mut preview = use_signal(|| None::<Preview>);
    let mut lookups = use_signal(|| 0u64);
    // A load asked for while its lookup was still downloading the game:
    // whether in a new tab. The lookup's download then opens it.
    let mut waiting_load = use_signal(|| None::<bool>);
    // Escape hides the preview until the text changes.
    let mut dismissed = use_signal(|| false);
    let busy = *state.busy.read();
    let record = state.record;
    // The box empties once the game it imported opens.
    use_effect(move || {
        let _ = record.read();
        if sent.peek().is_some()
            && gcg_error.peek().is_none()
            && !*state.busy.peek()
            && waiting_load.peek().is_none()
        {
            sent.set(None);
            source.set(String::new());
        }
    });
    let failed = sent
        .read()
        .is_some()
        .then(|| gcg_error.read().clone())
        .flatten();
    let importing = (busy && sent.read().is_some()) || waiting_load.read().is_some();
    // Loads `text`: from its preview's download when the box looked it up
    // (waiting for that download when it hasn't finished), else as the
    // command line's `load` does.
    let load = move |text: String, new_tab: bool| {
        if text.is_empty() || *state.busy.peek() || waiting_load.peek().is_some() {
            return;
        }
        sent.set(Some(text.clone()));
        let looked_up = preview
            .peek()
            .as_ref()
            .filter(|preview| preview.text == text)
            .map(|preview| preview.status.clone());
        match looked_up {
            Some(PreviewStatus::Found { gcg, .. }) => state.open_fetched_gcg(gcg, text, new_tab),
            Some(PreviewStatus::Looking) => waiting_load.set(Some(new_tab)),
            _ => {
                // Load downloads it, so a lookup still waiting for the
                // typing to pause would only download it again.
                lookups += 1;
                state.import_game_in(text, new_tab);
            }
        }
    };
    // Looks up the game the text names, once the typing pauses.
    let look_up = move |typed: String| {
        let text = typed.trim().to_string();
        if preview
            .peek()
            .as_ref()
            .is_some_and(|preview| preview.text == text)
        {
            return;
        }
        let lookup = *lookups.peek() + 1;
        lookups.set(lookup);
        preview.set(None);
        let Some(remote) = remote_source(&text) else {
            return;
        };
        spawn(async move {
            crate::platform::sleep_ms(LOOKUP_PAUSE_MS).await;
            if *lookups.peek() != lookup {
                return;
            }
            preview.set(Some(Preview {
                text: text.clone(),
                status: PreviewStatus::Looking,
            }));
            let status = fetch_preview(state, &text, &remote).await;
            if *lookups.peek() != lookup {
                return;
            }
            preview.set(Some(Preview {
                text: text.clone(),
                status: status.clone(),
            }));
            if let Some(new_tab) = waiting_load.take() {
                match status {
                    PreviewStatus::Found { gcg, .. } => state.open_fetched_gcg(gcg, text, new_tab),
                    PreviewStatus::Failed(error) => {
                        // i18n: {text} is the game asked for (an id, a link); {error} why it failed.
                        gcg_error.set(Some(tr!("Couldn't import {text}: {error}", text, error)));
                    }
                    PreviewStatus::Looking => {}
                }
            }
        });
    };
    let typed = source.read().trim().to_string();
    let shown = preview.read().clone().filter(|preview| {
        preview.text == typed && !*dismissed.read() && failed.is_none() && !importing
    });
    // An error under the box (the load's, or the lookup's "No game
    // found") goes away with a click elsewhere, Escape, or the focus
    // leaving the box, as well as with the text changing.
    let shows_error = failed.is_some()
        || shown
            .as_ref()
            .is_some_and(|shown| matches!(shown.status, PreviewStatus::Failed(_)));
    let dismiss_error = move || {
        if sent.peek().is_some() && gcg_error.peek().is_some() {
            sent.set(None);
            gcg_error.set(None);
        }
        if preview
            .peek()
            .as_ref()
            .is_some_and(|preview| matches!(preview.status, PreviewStatus::Failed(_)))
        {
            dismissed.set(true);
        }
    };
    rsx! {
        form {
            class: "import-box",
            role: "search",
            "aria-label": tr!("Load a game"),
            onfocusout: move |_| {
                if shows_error {
                    let mut dismiss_error = dismiss_error;
                    dismiss_error();
                }
            },
            onsubmit: move |event| {
                event.prevent_default();
                let mut load = load;
                load(source.read().trim().to_string(), false);
            },
            button {
                class: "primary",
                r#type: "submit",
                title: crate::shortcuts::keys_in_text(tr!("Load the game entered (Ctrl+click: in a new tab)")),
                onclick: move |event| {
                    let modifiers = event.modifiers();
                    if modifiers.ctrl() || modifiers.meta() {
                        event.prevent_default();
                        let mut load = load;
                        load(source.read().trim().to_string(), true);
                    }
                },
                disabled: source.read().trim().is_empty() || busy || waiting_load.read().is_some(),
                // i18n: a button: load the game entered in the box beside it.
                if importing { {tr!("Loading…")} } else { {trc!("verb", "Load")} }
            }
            input {
                r#type: "text",
                autocomplete: "off",
                spellcheck: "false",
                // What assets/shortcuts.js knows the box by, in any language.
                "data-load-box": "true",
                "aria-label": tr!("Game to load"),
                title: crate::shortcuts::keys_in_text(tr!("A cross-tables or Woogles game: its number, id or link; a link to a GCG file; a CGP; or, on the desktop, a GCG or CGP file's path. A game to download shows under the box as you type; Enter or clicking it loads it, and Ctrl+Shift+Enter loads it in a new tab.")),
                onkeydown: move |event| {
                    let modifiers = event.modifiers();
                    let in_new_tab = ((modifiers.ctrl() || modifiers.meta()) && modifiers.shift()) || modifiers.alt();
                    if event.key() == Key::Enter && in_new_tab {
                        event.prevent_default();
                        let mut load = load;
                        load(source.read().trim().to_string(), true);
                    } else if event.key() == Key::Escape && preview.peek().is_some() {
                        dismissed.set(true);
                    } else if event.key() == Key::Escape && shows_error {
                        let mut dismiss_error = dismiss_error;
                        dismiss_error();
                    }
                },
                placeholder: tr!("Enter a game ID, URL, or CGP"),
                value: "{source}",
                oninput: move |event| {
                    let value = event.value();
                    source.set(value.clone());
                    dismissed.set(false);
                    if sent.peek().is_some() {
                        sent.set(None);
                        gcg_error.set(None);
                    }
                    let mut look_up = look_up;
                    look_up(value);
                },
            }
            if shows_error {
                DismissOnClickElsewhere {
                    ondismiss: move |_| {
                        let mut dismiss_error = dismiss_error;
                        dismiss_error();
                    },
                }
            }
            if let Some(error) = failed {
                p { class: "import-error error", role: "alert", "{error}" }
            } else if let Some(shown) = shown {
                match shown.status {
                    PreviewStatus::Looking => rsx! {
                        p { class: "import-preview muted small", role: "status", {tr!("Looking up the game…")} }
                    },
                    PreviewStatus::Found { summary, .. } => {
                        let text = shown.text.clone();
                        let details = summary.details();
                        rsx! {
                            button {
                                class: "import-preview found",
                                r#type: "button",
                                title: crate::shortcuts::keys_in_text(tr!("Load this game (Ctrl+click: in a new tab)")),
                                onclick: move |event| {
                                    let modifiers = event.modifiers();
                                    let mut load = load;
                                    load(text.clone(), modifiers.ctrl() || modifiers.meta());
                                },
                                span { class: "import-preview-title", "{summary.title()}" }
                                if !details.is_empty() {
                                    span { class: "import-preview-details muted small", "{details}" }
                                }
                            }
                        }
                    }
                    PreviewStatus::Failed(error) => rsx! {
                        // i18n: {error} says why, as the site or the engine gives it.
                        p { class: "import-preview muted small", role: "status", {tr!("No game found: {error}", error)} }
                    },
                }
            }
        }
    }
}

/// Waits for a press anywhere outside the Load box, which still acts, and
/// reports it.
const IMPORT_PRESS_ELSEWHERE: &str = r#"
    if (window.magpieImportPress) {
        window.removeEventListener("pointerdown", window.magpieImportPress, true);
    }
    window.magpieImportPress = (event) => {
        if (event.target instanceof Element && event.target.closest(".import-box")) return;
        window.removeEventListener("pointerdown", window.magpieImportPress, true);
        window.magpieImportPress = null;
        dioxus.send(true);
    };
    window.addEventListener("pointerdown", window.magpieImportPress, true);
"#;

/// Stops waiting for a press elsewhere, the error gone otherwise.
const FORGET_IMPORT_PRESS: &str = r#"
    if (window.magpieImportPress) {
        window.removeEventListener("pointerdown", window.magpieImportPress, true);
        window.magpieImportPress = null;
    }
"#;

/// While the Load box shows an error: calls `ondismiss` on a press
/// anywhere outside the box (which it lets act).
#[component]
fn DismissOnClickElsewhere(ondismiss: EventHandler<()>) -> Element {
    use_hook(move || {
        spawn(async move {
            let mut eval = document::eval(IMPORT_PRESS_ELSEWHERE);
            if eval.recv::<bool>().await.is_ok() {
                ondismiss.call(());
            }
        });
    });
    use_drop(|| {
        document::eval(FORGET_IMPORT_PRESS);
    });
    rsx! {}
}

/// How long the typing pauses before the Load box looks the game up: a
/// pasted link is looked up at once, and an id typed a digit at a time
/// once it's whole.
const LOOKUP_PAUSE_MS: u64 = 400;

/// What the Load box found for a text it looked up (game_preview.rs).
#[derive(Clone, Debug, PartialEq)]
struct Preview {
    text: String,
    status: PreviewStatus,
}

#[derive(Clone, Debug, PartialEq)]
enum PreviewStatus {
    Looking,
    /// The game's GCG, which Load opens without downloading it again, and
    /// what the preview says of it.
    Found {
        gcg: String,
        summary: Box<GameSummary>,
    },
    Failed(String),
}

/// Downloads the game `text` names as Load would, and at the same time
/// its details from cross-tables' API, or for a Woogles game Woogles'.
async fn fetch_preview(state: AppState, text: &str, remote: &RemoteSource) -> PreviewStatus {
    let Some(engine) = state.engine() else {
        // i18n: put after "No game found: ".
        return PreviewStatus::Failed(tr!("the engine isn't ready yet").into());
    };
    state.log_gcg("preview.start", serde_json::json!({ "source": text }));
    let started = crate::platform::now_ms();
    let details = async {
        if let Some(id) = remote.cross_tables_id() {
            Some(
                crate::platform::fetch_page_text(&cross_tables_details_url(id), DETAILS_TIMEOUT_MS)
                    .await,
            )
        } else if let Some(id) = remote.woogles_id() {
            Some(crate::platform::woogles::game_metadata(id.to_string()).await)
        } else {
            None
        }
    };
    let (fetch, _) = load_target(text);
    let (gcg, details) = futures::join!(engine.fetch_gcg(&fetch), details);
    state.log_gcg(
        "preview.fetched",
        serde_json::json!({
            "found": gcg.is_ok(),
            "details": details.as_ref().map(Result::is_ok),
            "elapsedMs": (crate::platform::now_ms() - started).round(),
        }),
    );
    match gcg {
        Ok(gcg) => {
            let mut summary = GameSummary::from_gcg(&gcg);
            summary.site = site_of(remote);
            // The details only add to the GCG's own names.
            if let Some(Ok(json)) = details {
                let _ = if remote.woogles_id().is_some() {
                    summary.add_woogles(&json)
                } else {
                    summary.add_cross_tables(&json)
                };
            }
            PreviewStatus::Found {
                gcg,
                summary: Box::new(summary),
            }
        }
        // cross-tables says plainly when there's no such game.
        Err(error) => PreviewStatus::Failed(
            match details {
                Some(Ok(json)) if remote.cross_tables_id().is_some() => {
                    GameSummary::default().add_cross_tables(&json).err()
                }
                _ => None,
            }
            .unwrap_or_else(|| error.to_string()),
        ),
    }
}

/// How long cross-tables' API gets to send a game's details.
const DETAILS_TIMEOUT_MS: u64 = 10_000;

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
            div { class: "nav-bar nav-forward", role: "group", "aria-label": tr!("Later positions"),
                // i18n: going through the game: to the next position.
                button { disabled: blocked || cursor >= last, title: crate::shortcuts::keys_in_text(tr!("Forward (Ctrl+F)")), "aria-label": trc!("go to position", "Forward"), onclick: move |_| state.navigate(cursor + 1),
                    NavIcon { path: "M9 5l7 7-7 7" }
                }
                // i18n: going through the game: to the last position.
                button { disabled: blocked || cursor >= last, title: crate::shortcuts::keys_in_text(tr!("Last position (Ctrl+End)")), "aria-label": trc!("go to position", "End"), onclick: move |_| state.navigate(last),
                    NavIcon { path: "M6 5l7 7-7 7M18 5v14" }
                }
            }
        } else {
            div { class: "nav-bar nav-back", role: "group", "aria-label": tr!("Earlier positions"),
                // i18n: going through the game: to the first position.
                button { disabled: blocked || cursor == 0, title: crate::shortcuts::keys_in_text(tr!("First position (Ctrl+Home)")), "aria-label": trc!("go to position", "Start"), onclick: move |_| state.navigate(0),
                    NavIcon { path: "M18 5l-7 7 7 7M6 5v14" }
                }
                // i18n: going through the game: to the position before.
                button { disabled: blocked || cursor == 0, title: crate::shortcuts::keys_in_text(tr!("Back (Ctrl+B)")), "aria-label": trc!("go to position", "Back"), onclick: move |_| state.navigate(cursor.saturating_sub(1)),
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
