//! The Lexicons view (D45, D52, D53): every lexicon, which are ready, the
//! downloads on desktop, and the disk they use.

use crate::lexicons::{current_and_older, description, manifest, LexiconFile};
use crate::state::AppState;
use dioxus::prelude::*;

fn megabytes(bytes: u64) -> String {
    megabytes_text(bytes as f64 / 1_048_576.0)
}

/// One lexicon in the list.
#[derive(Clone, PartialEq)]
struct Row {
    name: String,
    description: String,
    /// The download's size, when it can be downloaded.
    bytes: Option<u64>,
    ready: bool,
    /// Whether a word map can be built for it, is there, or is stale.
    wordmap_supported: bool,
    has_wordmap: bool,
    wordmap_stale: bool,
    has_rack_info_table: bool,
    /// Whether it has an opening book to download, whether it is there, and
    /// whether MAGPIE-DATA has another than the one there.
    book_available: bool,
    book_bytes: u64,
    has_opening_book: bool,
    book_changed: bool,
    /// What Update downloads, when MAGPIE-DATA has other files for it than
    /// the app has.
    update_bytes: Option<u64>,
    /// Its language, as a heading says it ("English").
    language: String,
    /// Whether it has definitions (definitions.rs).
    has_definitions: bool,
}

/// A language's lexica: its current editions, and its older ones.
struct LanguageGroup {
    language: String,
    current: Vec<Row>,
    older: Vec<Row>,
}

/// A lexicon's row: its name and what it is, then a badge for each of its
/// word map, rack info table, opening book and definitions, in the same
/// places on every row, each saying whether it is there and getting it
/// when it isn't; a lexicon not downloaded has its download instead.
#[component]
fn LexiconRow(row: Row, busy: bool, definitions_revision: Signal<u32>) -> Element {
    let state = use_context::<AppState>();
    let web = crate::platform::WEB;
    let download = state.download.read().clone();
    let building = state.wordmap_build.read().clone();
    let name = row.name.clone();
    let lexicon_download = download
        .as_ref()
        .filter(|running| running.lexicon == name && !running.book);
    let book_download = download
        .as_ref()
        .filter(|running| running.lexicon == name && running.book);
    let build = building.as_ref().filter(|build| build.lexicon == name);
    let wordmap_build = build.filter(|build| build.table != "rit");
    let rit_build = build.filter(|build| build.table == "rit");
    let mut settings = state.settings;
    let default = settings.read().lexicon == name;
    let default_title = if default {
        // i18n: {name} is a lexicon's name, as CSW24.
        tr!("{name} is the default lexicon for new games and loaded games which don't have a lexicon", name)
    } else if row.ready {
        // i18n: {name} is a lexicon's name, as CSW24.
        tr!("Make {name} the default lexicon, for new games and loaded games which don't have a lexicon", name)
    } else {
        tr!("Download it to make it the default").to_string()
    };
    rsx! {
        div { class: "lexicon-row", role: "listitem",
            // Its name, by a radio button saying whether it is the lexicon
            // new games use, and games and positions that name none; any
            // downloaded one can be chosen.
            label {
                class: "lexicon-name-cell",
                title: "{default_title}",
                input {
                    r#type: "radio",
                    name: "default-lexicon",
                    checked: default,
                    disabled: !row.ready,
                    "aria-label": tr!("{name} as the default lexicon", name),
                    onchange: {
                        let name = name.clone();
                        move |_| settings.write().lexicon = name.clone()
                    },
                }
                span { class: "lexicon-name strong", "{row.name}" }
                if default {
                    // i18n: a tag by the default lexicon's name.
                    span { class: "default-tag", {trc!("lexicon", "Default")} }
                }
            }
            span { class: "lexicon-about muted small grow", "{row.description}" }
            if let Some(running) = lexicon_download {
                div { class: "lexicon-badges",
                    progress {
                        max: "{running.status.bytes.max(1)}",
                        value: "{running.status.bytes_done}",
                        "aria-label": tr!("Downloading {lexicon}", lexicon = row.name),
                    }
                    button { onclick: move |_| state.cancel_download(), {tr!("Cancel")} }
                }
            } else if !row.ready {
                if let Some(bytes) = row.bytes {
                    button {
                        class: "lexicon-download",
                        disabled: busy,
                        "aria-label": tr!("Download {lexicon}", lexicon = row.name),
                        onclick: {
                            let name = name.clone();
                            move |_| state.download_lexicon(name.clone())
                        },
                        // i18n: {size} is the download's size, as "12 MB".
                        "↓ " {tr!("Download {size}", size = megabytes(bytes))}
                    }
                }
            } else {
                div { class: "lexicon-badges",
                    // An update to its files.
                    if let Some(bytes) = row.update_bytes {
                        button {
                            class: "lexicon-badge stale",
                            disabled: busy,
                            // i18n: {size} is the download's size, as "12 MB".
                            title: tr!("Update available: MAGPIE-DATA has newer files for {lexicon}. Download the ones that changed ({size})", lexicon = row.name, size = megabytes(bytes)),
                            "aria-label": tr!("Update {lexicon}", lexicon = row.name),
                            onclick: {
                                let name = name.clone();
                                move |_| state.update_lexicon(name.clone())
                            },
                            "↻ " {trc!("verb", "Update")}
                        }
                    }
                    // The word map.
                    if let Some(build) = wordmap_build {
                        span {
                            class: "lexicon-badge running",
                            style: "--done: {(build.fraction() * 100.0).round()}%;",
                            title: tr!("Building the word map"),
                            // i18n: {percent} is how much is built, as "45%".
                            {tr!("Word map {percent}", percent = crate::i18n::percent(&format!("{:.0}", (build.fraction() * 100.0).round())))}
                            button {
                                class: "badge-x",
                                title: tr!("Stop building it"),
                                "aria-label": tr!("Stop building the {lexicon} word map", lexicon = row.name),
                                onclick: move |_| state.cancel_wordmap(),
                                "×"
                            }
                        }
                    } else if !row.wordmap_supported {
                        span { class: "lexicon-badge none", title: tr!("No word map for this lexicon here"), {tr!("No word map")} }
                    } else if row.has_wordmap && row.wordmap_stale {
                        button {
                            class: "lexicon-badge stale",
                            disabled: busy,
                            title: tr!("Word map is out of date: rebuild it"),
                            onclick: {
                                let name = name.clone();
                                move |_| state.build_table(name.clone(), false)
                            },
                            // i18n: a small badge: the lexicon's word map (a table for faster move generation).
                            "↻ " {tr!("Word map")}
                        }
                    } else if row.has_wordmap {
                        span { class: "lexicon-badge ok", title: tr!("Has a word map: faster move generation"), "✓ " {tr!("Word map")} }
                    } else {
                        button {
                            class: "lexicon-badge get",
                            disabled: busy,
                            title: if web { tr!("Build a word map: faster move generation. It is built in this browser, which takes a minute or two, and kept in its storage (about 180 MB).") } else { tr!("Build a word map: faster move generation. It is built on this computer and uses about 150 MB.") },
                            onclick: {
                                let name = name.clone();
                                move |_| state.build_table(name.clone(), false)
                            },
                            "+ " {tr!("Word map")}
                        }
                    }
                    // The rack info table.
                    if rit_build.is_some() {
                        span { class: "lexicon-badge running pulse", title: tr!("Building the rack info table: a few minutes"), {tr!("Rack info…")} }
                    } else if row.has_rack_info_table {
                        // i18n: a small badge: the lexicon's rack info table.
                        span { class: "lexicon-badge ok", title: tr!("Has a rack info table"), "✓ " {tr!("Rack info")} }
                    } else if web || !row.wordmap_supported {
                        span { class: "lexicon-badge none", {tr!("No rack info")} }
                    } else if !row.has_wordmap {
                        span { class: "lexicon-badge need", title: tr!("Build the word map first"), {tr!("Rack info")} }
                    } else {
                        button {
                            class: "lexicon-badge get",
                            disabled: busy,
                            title: tr!("Build a rack info table: slightly faster analysis. Takes a few minutes and about 1.9 GB of disk."),
                            onclick: {
                                let name = name.clone();
                                move |_| state.build_table(name.clone(), true)
                            },
                            "+ " {tr!("Rack info")}
                        }
                    }
                    // The opening book.
                    if let Some(running) = book_download {
                        span { class: "lexicon-badge running pulse", title: tr!("Downloading the opening book"),
                            // i18n: a small badge: the opening book downloading, {size} so far, as "12 MB".
                            {trc!("opening book", "Book {size}", size = megabytes(running.status.bytes_done))}
                            button {
                                class: "badge-x",
                                title: tr!("Stop the download"),
                                "aria-label": tr!("Stop downloading the {lexicon} opening book", lexicon = row.name),
                                onclick: move |_| state.cancel_download(),
                                "×"
                            }
                        }
                    } else if row.has_opening_book && row.book_changed && !web {
                        button {
                            class: "lexicon-badge stale",
                            disabled: busy,
                            // i18n: {size} is the download's size, as "12 MB".
                            title: tr!("Update available: MAGPIE-DATA has a newer opening book ({size}). Download it in place of this one", size = megabytes(row.book_bytes)),
                            onclick: {
                                let name = name.clone();
                                move |_| state.download_book(name.clone())
                            },
                            // i18n: a small badge: the lexicon's opening book.
                            "↻ " {trc!("opening book", "Book")}
                        }
                    } else if row.has_opening_book {
                        span { class: "lexicon-badge ok", title: tr!("Has an opening book"), "✓ " {trc!("opening book", "Book")} }
                    } else if row.book_available {
                        button {
                            class: "lexicon-badge get",
                            disabled: busy,
                            // i18n: {size} is the download's size, as "12 MB".
                            title: tr!("Download the opening book ({size}): a sim for the first move shows precomputed results instead of running a sim", size = megabytes(row.book_bytes)),
                            onclick: {
                                let name = name.clone();
                                move |_| state.download_book(name.clone())
                            },
                            "+ " {trc!("opening book", "Book")}
                        }
                    } else {
                        span { class: "lexicon-badge none", {tr!("No book")} }
                    }
                    // Definitions.
                    if row.has_definitions {
                        // i18n: a small badge, short for definitions.
                        span { class: "lexicon-badge ok", title: tr!("Has definitions: click a played tile to see them"), "✓ " {tr!("Defs")} }
                    } else if state.definitions_download.read().as_deref() == Some(row.name.as_str()) {
                        // i18n: a small badge, short for definitions: downloading them.
                        span { class: "lexicon-badge running pulse", title: tr!("Downloading the definitions"), {tr!("Defs…")} }
                    } else if crate::definitions::downloads_definitions(&row.name) {
                        DefinitionsChoice { lexicon: name.clone(), definitions_revision }
                    } else if web {
                        // i18n: a small badge, short for no definitions.
                        span { class: "lexicon-badge none", {tr!("No defs")} }
                    } else {
                        button {
                            class: "lexicon-badge get",
                            title: tr!("Import definitions: a TSV file with a word and its definition a line, with a tab between them. Clicking a played tile then shows the definitions of the words through it."),
                            onclick: {
                                let name = name.clone();
                                move |_| import_definitions_file(state, name.clone(), definitions_revision)
                            },
                            "+ " {tr!("Defs")}
                        }
                    }
                }
            }
            LexiconMenu { row: row.clone(), busy, definitions_revision }
        }
    }
}

/// Asks for a definitions file, a word and its definition a line with a
/// tab between them, and keeps it as `lexicon`'s definitions.
fn import_definitions_file(
    state: AppState,
    lexicon: String,
    mut definitions_revision: Signal<u32>,
) {
    spawn(async move {
        let Some(path) = crate::platform::annotate::pick_path(false, &["tsv", "txt"]).await else {
            return;
        };
        let imported = crate::platform::annotate::read_file(&path)
            .and_then(|text| crate::definitions::import(&lexicon, &text));
        match imported {
            Ok(count) => state.note(trn!(
                "Imported definitions for {lexicon}: {n} word.",
                "Imported definitions for {lexicon}: {n} words.",
                count,
                lexicon
            )),
            Err(error) => state.report(error),
        }
        definitions_revision += 1;
    });
}

/// What + Defs ▸ Download the definitions downloads: the lexicon's own, or
/// its current edition's.
fn definitions_title(lexicon: &str) -> String {
    match crate::definitions::definitions_source(lexicon) {
        // i18n: {source} is a lexicon's name, as CSW24.
        Some(source) if source.eq_ignore_ascii_case(lexicon) => {
            tr!("{source}'s definitions, from MAGPIE-DATA (github.com/jvc56/MAGPIE-DATA)", source)
        }
        // i18n: {source} and {lexicon} are lexicons' names, as CSW24 and CSW21.
        Some(source) => tr!(
            "{source}'s definitions, from MAGPIE-DATA (github.com/jvc56/MAGPIE-DATA): {lexicon}'s words that {source} has",
            source,
            lexicon
        ),
        None => String::new(),
    }
}

/// Places the definitions choice under its button, as PLACE_MENU does.
const PLACE_DEFINITIONS_MENU: &str = r#"
const menu = document.getElementById('definitions-menu');
const button = menu && menu.parentElement.querySelector('.definitions-choice-button');
if (menu && button) {
  const spot = button.getBoundingClientRect();
  const height = menu.offsetHeight;
  let top = spot.bottom + 2;
  if (top + height > window.innerHeight - 8) {
    top = Math.max(8, spot.top - 2 - height);
  }
  menu.style.top = top + 'px';
  menu.style.right = Math.max(8, window.innerWidth - spot.right) + 'px';
  menu.style.visibility = 'visible';
  menu.querySelector('button:not(:disabled)')?.focus();
}
"#;

/// A lexicon without definitions that MAGPIE-DATA has some for (they came
/// by themselves, so these were deleted, or couldn't be downloaded, or the
/// lexicon is an older edition): + Defs offers MAGPIE-DATA's, or a file of
/// one's own.
#[component]
fn DefinitionsChoice(lexicon: String, definitions_revision: Signal<u32>) -> Element {
    let state = use_context::<AppState>();
    let mut open = use_signal(|| false);
    let busy = state.definitions_download.read().is_some();
    rsx! {
        span { class: "definitions-choice",
            button {
                class: "lexicon-badge get definitions-choice-button",
                title: tr!("Definitions: download MAGPIE's, or use a file of your own. Clicking a played tile then shows the definitions of the words through it."),
                "aria-haspopup": "menu",
                "aria-expanded": *open.read(),
                onclick: move |_| {
                    let was = *open.read();
                    open.set(!was);
                },
                "+ " {tr!("Defs")}
            }
            if *open.read() {
                div { class: "lexicon-menu-scrim", onclick: move |_| open.set(false) }
                div {
                    id: "definitions-menu",
                    class: "lexicon-menu",
                    role: "menu",
                    "aria-label": tr!("{lexicon}'s definitions", lexicon),
                    onmounted: move |_| {
                        document::eval(PLACE_DEFINITIONS_MENU);
                    },
                    onkeydown: move |event| {
                        if event.key() == Key::Escape {
                            event.prevent_default();
                            event.stop_propagation();
                            open.set(false);
                        }
                    },
                    button {
                        class: "lexicon-menu-item",
                        role: "menuitem",
                        disabled: busy,
                        title: "{definitions_title(&lexicon)}",
                        onclick: {
                            let lexicon = lexicon.clone();
                            move |_| {
                                state.download_definitions(lexicon.clone());
                                open.set(false);
                            }
                        },
                        span { {tr!("Download the definitions")} }
                        span { class: "muted", "{crate::definitions::download_size(&lexicon)}" }
                    }
                    button {
                        class: "lexicon-menu-item",
                        role: "menuitem",
                        title: tr!("A TSV file with a word and its definition a line, with a tab between them"),
                        onclick: {
                            let lexicon = lexicon.clone();
                            move |_| {
                                open.set(false);
                                import_definitions_file(state, lexicon.clone(), definitions_revision);
                            }
                        },
                        span { {tr!("Use your own file…")} }
                        span { class: "muted", "TSV" }
                    }
                }
            }
        }
    }
}

/// A size on disk: 12 KB, 9.2 MB, 171 MB, 1.8 GB.
fn size_text(bytes: u64) -> String {
    let megabytes = bytes as f64 / 1_048_576.0;
    if bytes < 1024 * 1024 {
        // i18n: kilobytes; French writes Ko.
        tr!("{size} KB", size = crate::i18n::count(bytes.div_ceil(1024)))
    } else if megabytes >= 1024.0 {
        // i18n: gigabytes; French writes Go.
        tr!(
            "{size} GB",
            size = crate::i18n::decimal(megabytes / 1024.0, 1)
        )
    } else {
        megabytes_text(megabytes)
    }
}

fn megabytes_text(megabytes: f64) -> String {
    let size = crate::i18n::decimal(megabytes, if megabytes < 10.0 { 1 } else { 0 });
    // i18n: megabytes; French writes Mo.
    tr!("{size} MB", size)
}

/// A thing in a lexicon's menu that can be deleted, with the bytes
/// deleting it frees: one of its files, or its definitions. What came with
/// MAGPIE can't be, and isn't listed.
#[derive(Clone, PartialEq)]
enum MenuItem {
    File(LexiconFile, u64),
    Definitions(u64),
}

/// What a lexicon's menu lists: each of its files in the user data folder
/// with its size, and its definitions.
fn menu_items(row: &Row) -> Vec<MenuItem> {
    let mut items = Vec::new();
    let lexicon_bytes = crate::platform::lexicon_files::bytes(&row.name, LexiconFile::Lexicon);
    for kind in [
        LexiconFile::Wordmap,
        LexiconFile::RackInfoTable,
        LexiconFile::OpeningBook,
    ] {
        let bytes = crate::platform::lexicon_files::bytes(&row.name, kind);
        if bytes > 0 {
            items.push(MenuItem::File(kind, bytes));
        }
    }
    if row.has_definitions {
        items.push(MenuItem::Definitions(crate::definitions::stored_bytes(
            &row.name,
        )));
    }
    if lexicon_bytes > 0 {
        items.push(MenuItem::File(LexiconFile::Lexicon, lexicon_bytes));
    }
    items
}

/// Places the lexicon's menu under its ⋯ button, right edges lined up, or
/// over it when the window has no room below. It is fixed to the window,
/// since the list of lexica scrolls and would clip it.
const PLACE_MENU: &str = r#"
const menu = document.getElementById('lexicon-menu');
const button = menu && menu.parentElement.querySelector('.lexicon-menu-button');
if (menu && button) {
  const spot = button.getBoundingClientRect();
  const height = menu.offsetHeight;
  let top = spot.bottom + 2;
  if (top + height > window.innerHeight - 8) {
    top = Math.max(8, spot.top - 2 - height);
  }
  menu.style.top = top + 'px';
  menu.style.right = Math.max(8, window.innerWidth - spot.right) + 'px';
  menu.style.visibility = 'visible';
  menu.querySelector('button:not(:disabled)')?.focus();
}
"#;

/// The ⋯ button at a row's end, and its menu: Delete for each of the
/// lexicon's files, with the space it frees, and at the foot the whole lot,
/// which a second click confirms. A downloaded lexicon goes with its files,
/// unless the game shown is in it.
#[component]
fn LexiconMenu(row: Row, busy: bool, definitions_revision: Signal<u32>) -> Element {
    let state = use_context::<AppState>();
    let mut open = use_signal(|| false);
    let mut confirm = use_signal(|| false);
    let web = crate::platform::WEB;
    // Only the definitions can go on the web, where the lexica's files are
    // the site's.
    if !row.ready || (web && !row.has_definitions) {
        return rsx! {
            span { class: "lexicon-menu-slot", "aria-hidden": "true" }
        };
    }
    let name = row.name.clone();
    let mut close = move || {
        open.set(false);
        confirm.set(false);
    };
    let items = if *open.read() {
        menu_items(&row)
    } else {
        Vec::new()
    };
    let removable: u64 = items
        .iter()
        .map(|item| match item {
            MenuItem::File(_, bytes) | MenuItem::Definitions(bytes) => *bytes,
        })
        .sum();
    let removable_count = items.len();
    let downloaded = items
        .iter()
        .any(|item| matches!(item, MenuItem::File(LexiconFile::Lexicon, _)));
    let in_use = state.game_lexicon() == name;
    rsx! {
        div { class: "lexicon-menu-slot",
            button {
                class: "lexicon-menu-button",
                title: tr!("File info and management"),
                // i18n: {name} is a lexicon's name, as CSW24.
                "aria-label": tr!("{name}'s files", name),
                "aria-haspopup": "menu",
                "aria-expanded": *open.read(),
                onclick: move |_| {
                    let was = *open.read();
                    close();
                    open.set(!was);
                },
                "⋯"
            }
            if *open.read() {
                div { class: "lexicon-menu-scrim", onclick: move |_| close() }
                div {
                    id: "lexicon-menu",
                    class: "lexicon-menu",
                    role: "menu",
                    "aria-label": tr!("{name}'s files", name),
                    onmounted: move |_| {
                        document::eval(PLACE_MENU);
                    },
                    onkeydown: move |event| {
                        if event.key() == Key::Escape {
                            event.prevent_default();
                            event.stop_propagation();
                            close();
                        }
                    },
                    for item in items.iter().cloned() {
                        match item {
                            MenuItem::File(kind, bytes) if kind != LexiconFile::Lexicon => rsx! {
                                button {
                                    class: "lexicon-menu-item",
                                    role: "menuitem",
                                    disabled: busy,
                                    onclick: {
                                        let name = name.clone();
                                        move |_| {
                                            state.remove_lexicon_file(name.clone(), kind);
                                            close();
                                        }
                                    },
                                    // i18n: {file} is one of a lexicon's files, as "word map".
                                    span { {tr!("Delete {file}", file = kind.label())} }
                                    // i18n: {size} is the space deleting it frees, as "12 MB".
                                    span { class: "muted", {tr!("frees {size}", size = size_text(bytes))} }
                                }
                            },
                            MenuItem::File(_, bytes) => rsx! {
                                div { class: "lexicon-menu-item installed", role: "menuitem", "aria-disabled": "true",
                                    span { {tr!("Word graph, downloaded")} }
                                    span { class: "muted", "{size_text(bytes)}" }
                                }
                            },
                            MenuItem::Definitions(bytes) => rsx! {
                                button {
                                    class: "lexicon-menu-item",
                                    role: "menuitem",
                                    onclick: {
                                        let name = name.clone();
                                        let mut definitions_revision = definitions_revision;
                                        move |_| {
                                            crate::definitions::remove(&name);
                                            definitions_revision += 1;
                                            close();
                                        }
                                    },
                                    span { {tr!("Delete definitions")} }
                                    span { class: "muted", {tr!("frees {size}", size = size_text(bytes))} }
                                }
                                // MAGPIE-DATA's definitions get corrections:
                                // the latest replace these.
                                if crate::definitions::downloads_definitions(&name) {
                                    button {
                                        class: "lexicon-menu-item",
                                        role: "menuitem",
                                        disabled: state.definitions_download.read().is_some(),
                                        title: tr!("Download the latest of MAGPIE's definitions, in place of these"),
                                        onclick: {
                                            let name = name.clone();
                                            move |_| {
                                                state.download_definitions(name.clone());
                                                close();
                                            }
                                        },
                                        span { {tr!("Download the latest definitions")} }
                                        span { class: "muted", "{crate::definitions::download_size(&name)}" }
                                    }
                                }
                                button {
                                    class: "lexicon-menu-item",
                                    role: "menuitem",
                                    title: tr!("A TSV file with a word and its definition a line, with a tab between them, in place of these"),
                                    onclick: {
                                        let name = name.clone();
                                        move |_| {
                                            close();
                                            import_definitions_file(state, name.clone(), definitions_revision);
                                        }
                                    },
                                    span { {tr!("Use your own definitions file…")} }
                                    span { class: "muted", "TSV" }
                                }
                            },
                        }
                    }
                    if removable_count == 0 {
                        div { class: "lexicon-menu-item installed", {tr!("Nothing to delete")} }
                    } else if removable_count > 1 || downloaded {
                        div { class: "lexicon-menu-rule", role: "separator" }
                        button {
                            class: if *confirm.read() { "lexicon-menu-item remove-all danger" } else { "lexicon-menu-item remove-all" },
                            role: "menuitem",
                            disabled: busy || (downloaded && in_use),
                            title: if downloaded && in_use { tr!("The game shown is in {name}: start a game in another lexicon to delete it", name) } else { String::new() },
                            onclick: {
                                let name = name.clone();
                                let mut definitions_revision = definitions_revision;
                                move |_| {
                                    if !*confirm.read() {
                                        confirm.set(true);
                                        return;
                                    }
                                    state.remove_all_lexicon_files(name.clone());
                                    // A lexicon deleted outright gets its definitions
                                    // by themselves again if it is downloaded again.
                                    if downloaded {
                                        let mut settings = state.settings;
                                        settings.write().definitions_fetched.retain(|fetched| *fetched != name);
                                    }
                                    definitions_revision += 1;
                                    close();
                                }
                            },
                            span {
                                if *confirm.read() {
                                    {tr!("Click again to delete")}
                                } else if downloaded {
                                    {tr!("Delete {name} (this deletes every file for this lexicon)", name)}
                                } else {
                                    {tr!("Delete all of these")}
                                }
                            }
                            span { {tr!("frees {size}", size = size_text(removable))} }
                        }
                    }
                }
            }
        }
    }
}

/// A lexicon select's options: the current editions, then the older ones
/// in their own group (D53).
#[component]
pub fn LexiconOptions(lexica: Vec<String>, selected: String) -> Element {
    let (current, older) = current_and_older(lexica.iter().map(String::as_str));
    let current: Vec<String> = current.into_iter().map(str::to_string).collect();
    let older: Vec<String> = older.into_iter().map(str::to_string).collect();
    rsx! {
        for name in current {
            option { key: "{name}", value: "{name}", selected: name == selected, "{name}" }
        }
        if !older.is_empty() {
            optgroup { label: tr!("Older lexica"),
                for name in older {
                    option {
                        key: "{name}",
                        value: "{name}",
                        selected: name == selected,
                        "{name}"
                    }
                }
            }
        }
    }
}

#[component]
pub fn LexiconsDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut confirm_remove = use_signal(|| false);
    let definitions_revision = use_signal(|| 0u32);
    let ready = state.lexica.read().clone();
    let download = state.download.read().clone();
    let building = state.wordmap_build.read().clone();
    let web = crate::platform::WEB;
    let web_wordmaps = state.settings.read().web_wordmaps;
    // Read again whenever the lexica, a download or a build change.
    let used = crate::platform::downloaded_data_bytes();
    let row = |name: &str, distribution: &str, bytes: Option<u64>| {
        let known = ready.iter().find(|known| known.name == name);
        Row {
            name: name.to_string(),
            description: description(name, distribution),
            bytes,
            ready: known.is_some(),
            wordmap_supported: (!web || web_wordmaps)
                && known.is_some_and(|known| known.wordmap_supported),
            has_wordmap: known.is_some_and(|known| known.has_wordmap),
            wordmap_stale: !web && crate::lexicons::wordmap_is_stale(name),
            has_rack_info_table: known.is_some_and(|known| known.has_rack_info_table),
            book_available: !web && crate::lexicons::opening_book(name).is_some(),
            book_bytes: crate::lexicons::opening_book(name).map_or(0, |book| book.bytes),
            has_opening_book: known.is_some_and(|known| known.has_opening_book),
            book_changed: !web && crate::lexicons::book_changed(name),
            update_bytes: if web || known.is_none() {
                None
            } else {
                let changed = crate::lexicons::changed_files(name);
                (!changed.is_empty()).then(|| changed.iter().map(|file| file.bytes).sum())
            },
            language: crate::lexicons::language_name(distribution),
            has_definitions: known.is_some() && crate::definitions::has_definitions(name),
        }
    };
    // Read again after definitions are imported or removed.
    let _ = definitions_revision.read();
    // And when the app takes a newer data manifest, which it fetches as the
    // window opens, at most once an hour.
    let _ = state.manifest_revision.read();
    use_hook(move || state.check_data_manifest(crate::lexicons::HOUR_MS));
    let manifest = manifest();
    // And once a download of them ends.
    let _ = state.definitions_download.read();
    let mut rows: Vec<Row> = Vec::new();
    if !web {
        for lexicon in &manifest.lexica {
            let bytes = manifest
                .files_for(&lexicon.name)
                .iter()
                .map(|file| file.bytes)
                .sum();
            rows.push(row(&lexicon.name, &lexicon.distribution, Some(bytes)));
        }
    }
    // Lexica the engine has that the manifest doesn't list (all, on the web).
    for lexicon in &ready {
        if web || manifest.lexicon(&lexicon.name).is_none() {
            rows.push(row(&lexicon.name, &lexicon.distribution, None));
        }
    }
    // A heading for each language, English first, then as the lexica
    // come; its current editions, then its older ones (D53).
    let (current_names, _) = current_and_older(rows.iter().map(|row| row.name.as_str()));
    let current_names: Vec<String> = current_names.into_iter().map(str::to_string).collect();
    let mut languages: Vec<String> = Vec::new();
    for row in &rows {
        if !languages.contains(&row.language) {
            languages.push(row.language.clone());
        }
    }
    let english = crate::lexicons::language_name("english");
    languages.sort_by_key(|language| *language != english);
    let groups: Vec<LanguageGroup> = languages
        .into_iter()
        .map(|language| {
            let (mut current, mut older): (Vec<Row>, Vec<Row>) = rows
                .iter()
                .filter(|row| row.language == language)
                .cloned()
                .partition(|row| current_names.contains(&row.name));
            current.sort_by_key(|row| current_names.iter().position(|name| *name == row.name));
            older.sort_by(|a, b| a.name.cmp(&b.name));
            // A language with older editions alone shows them.
            if current.is_empty() {
                current = std::mem::take(&mut older);
            }
            LanguageGroup {
                language,
                current,
                older,
            }
        })
        .collect();
    let busy = download.is_some() || building.is_some();
    let rack_info_tables = !web && state.settings.read().rack_info_table;
    let opening_books = !web && state.settings.read().opening_book;
    let default_lexicon = state.settings.read().lexicon.clone();
    rsx! {
        h2 { {tr!("Lexicons")} }
        if ready.is_empty() && !web {
            p { class: "notice", {tr!("MAGPIE needs a lexicon to play. Choose one to download.")} }
        } else {
            p { class: "default-lexicon muted small",
                {tr!("Default lexicon:")}
                " "
                span { class: "strong", "{default_lexicon}" }
                ". "
                {tr!("New games and loaded games which don't have a lexicon will use this lexicon. To change it, choose the round button by another lexicon's name.")}
            }
        }
        if web {
            p { class: "muted small", {tr!("Each lexicon downloads the first time a game uses it.")} }
        }
        if !web && crate::lexicons::manifest_needs_newer_app() {
            p { class: "notice",
                {tr!("MAGPIE-DATA has newer data than this version of MAGPIEdx can read. Update MAGPIEdx for the newest lexica; these stay as they are.")}
            }
        }
        // Focusable, so the keyboard can scroll it.
        div { class: "lexicon-groups", tabindex: "0", role: "region", "aria-label": tr!("Lexica"),
            for group in groups {
                {
                    let all = group.current.len() + group.older.len();
                    let got = group.current.iter().chain(group.older.iter()).filter(|row| row.ready).count();
                    let count = if all > 1 {
                        // i18n: how many of a language's lexica are downloaded.
                        tr!("{got} of {all} downloaded", got, all)
                    } else if got > 0 {
                        tr!("Downloaded").to_string()
                    } else {
                        tr!("Not downloaded").to_string()
                    };
                    rsx! {
                        div { key: "{group.language}", class: "language-group",
                            div { class: "language-head",
                                h3 { "{group.language}" }
                                span { class: "muted small", "{count}" }
                            }
                            div { class: "lexicon-list", role: "list", "aria-label": "{group.language}",
                                for row in group.current.into_iter().chain(group.older) {
                                    LexiconRow { key: "{row.name}", row, busy, definitions_revision }
                                }
                            }
                        }
                    }
                }
            }
        }
        if !web && (!rack_info_tables || !opening_books) {
            p { class: "muted small",
                if !rack_info_tables && !opening_books {
                    {tr!("Rack info tables and opening books are used if Settings ▸ Lookup tables turns them on.")}
                } else if !rack_info_tables {
                    {tr!("Rack info tables are used if Settings ▸ Lookup tables ▸ Use rack info tables is on.")}
                } else {
                    {tr!("Opening books are used if Settings ▸ Lookup tables ▸ Use opening books is on.")}
                }
            }
        }
        if !web {
            if used > 0 {
                // i18n: {size} as "120 MB".
                p { class: "small", {tr!("Downloaded data uses {size}.", size = megabytes(used))} }
            } else {
                p { class: "small", {tr!("Nothing is downloaded.")} }
            }
            WordListImport { busy }
            if *confirm_remove.read() {
                p { class: "notice",
                    {tr!("Delete every downloaded lexicon and built table, freeing their space? Lexica that came with MAGPIE stay.")}
                }
                div { class: "actions",
                    button { onclick: move |_| confirm_remove.set(false), {tr!("Keep")} }
                    button {
                        class: "danger",
                        onclick: move |_| {
                            confirm_remove.set(false);
                            state.remove_downloaded_data();
                        },
                        {tr!("Delete")}
                    }
                }
            } else {
                button {
                    disabled: busy || used == 0,
                    onclick: move |_| confirm_remove.set(true),
                    {tr!("Delete all downloaded data…")}
                }
            }
        }
        div { class: "actions",
            button { class: "primary", onclick: move |_| dialog.set(None), {trc!("verb", "Close")} }
        }
    }
}

/// A word list to import as a lexicon (desktop): the file, a name, its
/// language, and the lexicon of that language whose leaves it plays with.
/// Its word map, rack info table and the rest are built in its row, as for
/// any lexicon.
#[component]
fn WordListImport(busy: bool) -> Element {
    let state = use_context::<AppState>();
    let ready = state.lexica.read().clone();
    let importing = *state.lexicon_import.read();
    let mut open = use_signal(|| false);
    let mut source = use_signal(String::new);
    let mut name = use_signal(String::new);
    let mut language = use_signal(String::new);
    let mut leaves = use_signal(String::new);
    // The languages of the lexica MAGPIE has, whose leaves a new one plays
    // with.
    let mut languages: Vec<String> = ready
        .iter()
        .map(|lexicon| lexicon.distribution.clone())
        .collect();
    languages.sort();
    languages.dedup();
    let chosen_language = if languages.contains(&language.read()) {
        language.read().clone()
    } else {
        languages.first().cloned().unwrap_or_default()
    };
    let leaves_options: Vec<String> = ready
        .iter()
        .filter(|lexicon| lexicon.distribution == chosen_language)
        .map(|lexicon| lexicon.name.clone())
        .collect();
    let chosen_leaves = if leaves_options.contains(&leaves.read()) {
        leaves.read().clone()
    } else {
        leaves_options.first().cloned().unwrap_or_default()
    };
    let typed_name = name.read().trim().to_string();
    let name_ok = !typed_name.is_empty()
        && typed_name.len() <= 40
        && typed_name
            .chars()
            .all(|letter| letter.is_ascii_alphanumeric() || letter == '-' || letter == '_');
    let taken = ready
        .iter()
        .any(|lexicon| lexicon.name.eq_ignore_ascii_case(&typed_name));
    let can_import = !busy
        && !importing
        && name_ok
        && !taken
        && !source.read().is_empty()
        && !chosen_leaves.is_empty();
    if !*open.read() {
        return rsx! {
            div { class: "book-import",
                button {
                    disabled: busy || importing || ready.is_empty(),
                    title: tr!("Build a lexicon from a word list: a text file with one word per line (anything after a line's first word, like a definition, is left out)"),
                    onclick: move |_| open.set(true),
                    {tr!("Import a word list…")}
                }
                if importing {
                    progress { "aria-label": tr!("Importing the word list") }
                    span { class: "muted small", {tr!("Building the lexicon…")} }
                }
            }
        };
    }
    let file_name = source
        .read()
        .rsplit(['/', '\\'])
        .next()
        .unwrap_or_default()
        .to_string();
    rsx! {
        div { class: "word-list-import",
            h3 { class: "lexicon-group", {tr!("Import a word list")} }
            div { class: "setting-row",
                span { class: "setting-label", {tr!("Word list:")} }
                button {
                    r#type: "button",
                    title: tr!("A text file with one word per line"),
                    onclick: move |_| {
                        spawn(async move {
                            if let Some(path) = crate::platform::annotate::pick_path(false, &["txt", "tsv", "csv"]).await {
                                if name.peek().is_empty() {
                                    let stem = path
                                        .rsplit(['/', '\\'])
                                        .next()
                                        .unwrap_or_default()
                                        .split('.')
                                        .next()
                                        .unwrap_or_default()
                                        .chars()
                                        .filter(|letter| letter.is_ascii_alphanumeric() || *letter == '-' || *letter == '_')
                                        .take(40)
                                        .collect::<String>();
                                    name.set(stem);
                                }
                                source.set(path);
                            }
                        });
                    },
                    if file_name.is_empty() { {tr!("Choose a file…")} } else { "{file_name}" }
                }
            }
            label { class: "setting-row",
                span { class: "setting-label", {tr!("Name:")} }
                input {
                    r#type: "text",
                    value: "{name}",
                    placeholder: "MYLIST",
                    spellcheck: "false",
                    oninput: move |event| name.set(event.value()),
                }
            }
            if taken {
                p { class: "error small", {tr!("There is already a lexicon named {name}.", name = typed_name)} }
            } else if !typed_name.is_empty() && !name_ok {
                p { class: "error small", {tr!("A name is letters, digits, - and _, at most 40 of them.")} }
            }
            label { class: "setting-row",
                span { class: "setting-label", {tr!("Language:")} }
                select {
                    onchange: move |event| language.set(event.value()),
                    for option in languages.iter() {
                        option { value: "{option}", selected: *option == chosen_language, "{crate::lexicons::language_name(option)}" }
                    }
                }
            }
            label { class: "setting-row",
                // i18n: leaves: the tiles a play keeps, whose values the lexicon plays with.
                span { class: "setting-label", title: tr!("The lexicon whose leaves the new lexicon plays with"), {tr!("Leaves from:")} }
                select {
                    onchange: move |event| leaves.set(event.value()),
                    for option in leaves_options.iter() {
                        option { value: "{option}", selected: *option == chosen_leaves, "{option}" }
                    }
                }
            }
            div { class: "actions",
                button { r#type: "button", onclick: move |_| open.set(false), {tr!("Cancel")} }
                button {
                    r#type: "button",
                    class: "primary",
                    disabled: !can_import,
                    onclick: move |_| {
                        state.import_lexicon(
                            name.peek().trim().to_string(),
                            chosen_language.clone(),
                            source.peek().clone(),
                            chosen_leaves.clone(),
                        );
                        open.set(false);
                        source.set(String::new());
                        name.set(String::new());
                    },
                    {trc!("verb", "Import")}
                }
            }
        }
    }
}
