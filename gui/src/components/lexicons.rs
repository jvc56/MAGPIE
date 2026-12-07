//! The Lexicons view (D45, D52, D53): every lexicon, which are ready, the
//! downloads on desktop, and the disk they use.

use crate::lexicons::{description, manifest};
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
    // Read again whenever the lexica, a download or a build change.
    let used = crate::platform::downloaded_data_bytes();
    let row = |name: &str, distribution: &str, bytes: Option<u64>| {
        let known = ready.iter().find(|known| known.name == name);
        Row {
            name: name.to_string(),
            description: description(name, distribution),
            bytes,
            ready: known.is_some(),
            wordmap_supported: !web && known.is_some_and(|known| known.wordmap_supported),
            has_wordmap: known.is_some_and(|known| known.has_wordmap),
            wordmap_stale: !web && crate::lexicons::wordmap_is_stale(name),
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
    let busy = download.is_some() || building.is_some();
    rsx! {
        h2 { "Lexicons" }
        if ready.is_empty() && !web {
            p { class: "notice", "MAGPIE needs a lexicon to play. Choose one to download." }
        }
        if web {
            p { class: "muted small", "Each lexicon downloads the first time a game uses it." }
        }
        div { class: "lexicon-list", role: "list",
            for row in rows {
                div { class: "lexicon-row", role: "listitem", key: "{row.name}",
                    div { class: "grow",
                        div { class: "strong", "{row.name}" }
                        div { class: "muted small", "{row.description}" }
                    }
                    if let Some(running) = download.as_ref().filter(|running| running.lexicon == row.name) {
                        progress {
                            max: "{running.status.bytes.max(1)}",
                            value: "{running.status.bytes_done}",
                            "aria-label": "Downloading {row.name}",
                        }
                        button { onclick: move |_| state.cancel_download(), "Cancel" }
                    } else if let Some(build) = building.as_ref().filter(|build| build.lexicon == row.name) {
                        progress {
                            max: "1000",
                            value: "{(build.fraction() * 1000.0).round()}",
                            "aria-label": "Building the {row.name} word map",
                        }
                        button { onclick: move |_| state.cancel_wordmap(), "Cancel" }
                    } else if row.ready {
                        if row.wordmap_supported && (!row.has_wordmap || row.wordmap_stale) {
                            button {
                                disabled: busy,
                                title: "A word map makes move generation faster. It is built on this computer and uses about 150 MB.",
                                onclick: {
                                    let name = row.name.clone();
                                    move |_| state.build_wordmap(name.clone())
                                },
                                if row.has_wordmap { "Rebuild word map" } else { "Build word map" }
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
        p { class: "muted small",
            "French is FRA20 only. A game in FRA24 opens as FRA20."
        }
        if !web {
            if used > 0 {
                p { class: "small", "Downloaded data uses {megabytes(used)}." }
            } else {
                p { class: "small", "Nothing is downloaded." }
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
