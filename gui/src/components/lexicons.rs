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

#[component]
pub fn LexiconsDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut confirm_remove = use_signal(|| false);
    let ready = state.lexica.read().clone();
    let download = state.download.read().clone();
    let web = crate::platform::WEB;
    // Read again whenever the lexica or a download change.
    let used = crate::platform::downloaded_data_bytes();
    let mut rows: Vec<(String, String, Option<u64>, bool)> = Vec::new();
    if web {
        for lexicon in &ready {
            rows.push((
                lexicon.name.clone(),
                description(&lexicon.name, &lexicon.distribution),
                None,
                true,
            ));
        }
    } else {
        for lexicon in &manifest().lexica {
            let bytes = manifest()
                .files_for(&lexicon.name)
                .iter()
                .map(|file| file.bytes)
                .sum();
            let is_ready = ready.iter().any(|known| known.name == lexicon.name);
            rows.push((
                lexicon.name.clone(),
                description(&lexicon.name, &lexicon.distribution),
                Some(bytes),
                is_ready,
            ));
        }
        // Lexica the engine has that the manifest doesn't list.
        for lexicon in &ready {
            if manifest().lexicon(&lexicon.name).is_none() {
                rows.push((
                    lexicon.name.clone(),
                    description(&lexicon.name, &lexicon.distribution),
                    None,
                    true,
                ));
            }
        }
    }
    rsx! {
        h2 { "Lexicons" }
        if ready.is_empty() && !web {
            p { class: "notice", "MAGPIE needs a lexicon to play. Choose one to download." }
        }
        if web {
            p { class: "muted small", "Each lexicon downloads the first time a game uses it." }
        }
        div { class: "lexicon-list", role: "list",
            for (name , text , bytes , is_ready) in rows {
                div { class: "lexicon-row", role: "listitem", key: "{name}",
                    div { class: "grow",
                        div { class: "strong", "{name}" }
                        div { class: "muted small", "{text}" }
                    }
                    if let Some(running) = download.as_ref().filter(|running| running.lexicon == name) {
                        progress {
                            max: "{running.status.bytes.max(1)}",
                            value: "{running.status.bytes_done}",
                            "aria-label": "Downloading {name}",
                        }
                        button { onclick: move |_| state.cancel_download(), "Cancel" }
                    } else if is_ready {
                        span { class: "muted small", "Ready" }
                    } else if let Some(bytes) = bytes {
                        button {
                            disabled: download.is_some(),
                            "aria-label": "Download {name}",
                            onclick: {
                                let name = name.clone();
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
                    disabled: download.is_some() || used == 0,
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
