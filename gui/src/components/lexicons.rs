//! The Lexicons view (D45, D52, D53): every lexicon, which are ready, the
//! downloads on desktop, and the disk they use.

use crate::lexicons::{current_and_older, description, manifest};
use crate::state::AppState;
use dioxus::prelude::*;

fn megabytes(bytes: u64) -> String {
    let megabytes = bytes as f64 / 1_048_576.0;
    if megabytes < 10.0 {
        format!("{megabytes:.1} MB")
    } else {
        format!("{megabytes:.0} MB")
    }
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
    /// Whether it has an opening book to download, and whether it is there.
    book_available: bool,
    book_bytes: u64,
    has_opening_book: bool,
    /// Whether the user data folder has its book, which can be removed.
    removable_book: bool,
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
            optgroup { label: "Older lexica",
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
            removable_book: !web && crate::platform::books::has_book(name),
        }
    };
    let mut rows: Vec<Row> = Vec::new();
    if !web {
        for lexicon in &manifest().lexica {
            let bytes = manifest()
                .files_for(&lexicon.name)
                .iter()
                .map(|file| file.bytes)
                .sum();
            rows.push(row(&lexicon.name, &lexicon.distribution, Some(bytes)));
        }
    }
    // Lexica the engine has that the manifest doesn't list (all, on the web).
    for lexicon in &ready {
        if web || manifest().lexicon(&lexicon.name).is_none() {
            rows.push(row(&lexicon.name, &lexicon.distribution, None));
        }
    }
    // Current editions first, then the older ones under their own heading
    // (D53).
    let (current_names, _) = current_and_older(rows.iter().map(|row| row.name.as_str()));
    let current_names: Vec<String> = current_names.into_iter().map(str::to_string).collect();
    let (mut current_rows, mut older_rows): (Vec<Row>, Vec<Row>) = rows
        .into_iter()
        .partition(|row| current_names.contains(&row.name));
    current_rows.sort_by_key(|row| current_names.iter().position(|name| *name == row.name));
    older_rows.sort_by(|a, b| a.name.cmp(&b.name));
    let mut groups: Vec<(Option<&'static str>, Vec<Row>)> = vec![(None, current_rows)];
    if !older_rows.is_empty() {
        groups.push((Some("Older lexica"), older_rows));
    }
    let importing = *state.book_import.read();
    let busy = download.is_some() || building.is_some() || importing;
    let rack_info_tables = !web && state.settings.read().rack_info_table;
    let opening_books = !web && state.settings.read().opening_book;
    rsx! {
        h2 { "Lexicons" }
        if ready.is_empty() && !web {
            p { class: "notice", "MAGPIE needs a lexicon to play. Choose one to download." }
        }
        if web {
            p { class: "muted small", "Each lexicon downloads the first time a game uses it." }
        }
        // Focusable, so the keyboard can scroll it.
        div { class: "lexicon-groups", tabindex: "0", role: "region", "aria-label": "Lexica",
            for (group, group_rows) in groups {
                if let Some(group) = group {
                    h3 { class: "lexicon-group", "{group}" }
                }
                div {
                    class: "lexicon-list",
                    role: "list",
                    "aria-label": group.unwrap_or("Lexicons"),
                    for row in group_rows {
                        div {
                            class: "lexicon-row",
                            role: "listitem",
                            key: "{row.name}",
                            div { class: "grow",
                                div { class: "strong", "{row.name}" }
                                div { class: "muted small", "{row.description}" }
                            }
                            if let Some(running) = download
                                .as_ref()
                                .filter(|running| running.lexicon == row.name && running.book)
                            {
                                progress { "aria-label": "Downloading the {row.name} opening book" }
                                span { class: "muted small", "{megabytes(running.status.bytes_done)}" }
                                button { onclick: move |_| state.cancel_download(), "Cancel" }
                            } else if row.ready && opening_books && row.book_available && !row.has_opening_book {
                                button {
                                    disabled: busy,
                                    title: "A sim at the first move then shows results simulated ahead of time.",
                                    onclick: {
                                        let name = row.name.clone();
                                        move |_| state.download_book(name.clone())
                                    },
                                    "Download opening book ({megabytes(row.book_bytes)})"
                                }
                            }
                            if row.removable_book {
                                span { class: "muted small", "Opening book" }
                                button {
                                    class: "quiet",
                                    disabled: busy,
                                    "aria-label": "Remove the {row.name} opening book",
                                    onclick: {
                                        let name = row.name.clone();
                                        move |_| state.remove_book(name.clone())
                                    },
                                    "Remove book"
                                }
                            }
                            if let Some(running) = download
                                .as_ref()
                                .filter(|running| running.lexicon == row.name && !running.book)
                            {
                                progress {
                                    max: "{running.status.bytes.max(1)}",
                                    value: "{running.status.bytes_done}",
                                    "aria-label": "Downloading {row.name}",
                                }
                                button { onclick: move |_| state.cancel_download(), "Cancel" }
                            } else if let Some(build) = building.as_ref().filter(|build| build.lexicon == row.name) {
                                if build.table == "rit" {
                                    // No progress or cancel: it takes a few minutes.
                                    progress { "aria-label": "Building the {row.name} rack info table" }
                                } else {
                                    progress {
                                        max: "1000",
                                        value: "{(build.fraction() * 1000.0).round()}",
                                        "aria-label": "Building the {row.name} word map",
                                    }
                                    button { onclick: move |_| state.cancel_wordmap(),
                                        "Cancel"
                                    }
                                }
                            } else if row.ready {
                                if row.wordmap_supported && (!row.has_wordmap || row.wordmap_stale) {
                                    button {
                                        disabled: busy,
                                        title: if web { "A word map makes move generation faster. It is built in this browser, which takes a minute or two, and kept in its storage (about 180 MB)." } else { "A word map makes move generation faster. It is built on this computer and uses about 150 MB." },
                                        onclick: {
                                            let name = row.name.clone();
                                            move |_| state.build_table(name.clone(), false)
                                        },
                                        if row.has_wordmap {
                                            "Rebuild word map"
                                        } else {
                                            "Build word map"
                                        }
                                    }
                                } else if rack_info_tables && row.has_wordmap && !row.has_rack_info_table {
                                    button {
                                        disabled: busy,
                                        title: "Takes a few minutes and about 1.9 GB of disk.",
                                        onclick: {
                                            let name = row.name.clone();
                                            move |_| state.build_table(name.clone(), true)
                                        },
                                        "Build rack info table"
                                    }
                                } else if row.has_wordmap {
                                    span { class: "muted small", "Ready, with word map" }
                                } else {
                                    span { class: "muted small", "Ready" }
                                }
                            } else if let Some(bytes) = row.bytes {
                                button {
                                    disabled: busy,
                                    "aria-label": "Download {row.name}",
                                    onclick: {
                                        let name = row.name.clone();
                                        move |_| state.download_lexicon(name.clone())
                                    },
                                    "Download ({megabytes(bytes)})"
                                }
                            }
                        }
                    }
                }
            }
        }
        p { class: "muted small", "French is FRA20 only. A game in FRA24 opens as FRA20." }
        if !web {
            if used > 0 {
                p { class: "small", "Downloaded data uses {megabytes(used)}." }
            } else {
                p { class: "small", "Nothing is downloaded." }
            }
                div { class: "book-import",
                    button {
                        disabled: busy || ready.is_empty(),
                        title: "Use an opening book file (.obk, or the releases' .obk.gz) for a lexicon MAGPIE has",
                        onclick: move |_| state.import_book(),
                        "Import opening book…"
                    }
                    if importing {
                        progress { "aria-label": "Importing the opening book" }
                        span { class: "muted small", "Importing…" }
                    } else if !opening_books {
                        span { class: "muted small", "Books are used once Settings ▸ Lookup tables ▸ Use opening books is on." }
                    }
                }
            if *confirm_remove.read() {
                p { class: "notice",
                    "Remove every downloaded lexicon and built table? Lexica that came with MAGPIE stay."
                }
                div { class: "actions",
                    button { onclick: move |_| confirm_remove.set(false), "Keep" }
                    button {
                        class: "danger",
                        onclick: move |_| {
                            confirm_remove.set(false);
                            state.remove_downloaded_data();
                        },
                        "Remove"
                    }
                }
            } else {
                button {
                    disabled: busy || used == 0,
                    onclick: move |_| confirm_remove.set(true),
                    "Remove all downloaded data…"
                }
            }
        }
        div { class: "actions",
            button { class: "primary", onclick: move |_| dialog.set(None), "Close" }
        }
    }
}
