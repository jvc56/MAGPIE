use crate::state::{AppState, Dialog};
use dioxus::prelude::*;

#[component]
pub fn Dialogs() -> Element {
    let state = use_context::<AppState>();
    let dialog = state.dialog.read().clone();
    let Some(dialog) = dialog else {
        return rsx! {};
    };
    let mut close = state.dialog;
    rsx! {
        div {
            class: "scrim",
            onclick: move |_| close.set(None),
            div {
                class: "dialog",
                role: "dialog",
                "aria-modal": "true",
                onclick: move |event| event.stop_propagation(),
                match dialog {
                    Dialog::NewGame => rsx! { NewGameDialog {} },
                    Dialog::OpenGcg => rsx! { OpenGcgDialog {} },
                    Dialog::ExportGcg => rsx! { ExportGcgDialog {} },
                    Dialog::About => rsx! { AboutDialog {} },
                    Dialog::BlankPicker => rsx! { BlankPickerDialog {} },
                }
            }
        }
    }
}

#[component]
fn NewGameDialog() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let mut dialog = state.dialog;
    let current = settings.read().clone();
    let lexica = state.lexica.read().clone();
    rsx! {
        h2 { "New game" }
        form {
            class: "dialog-form",
            onsubmit: move |event| {
                event.prevent_default();
                dialog.set(None);
                state.new_game();
            },
            label {
                "Lexicon"
                select {
                    onchange: move |event| settings.write().lexicon = event.value(),
                    for lexicon in lexica {
                        option { value: "{lexicon.name}", selected: lexicon.name == current.lexicon, "{lexicon.name}" }
                    }
                }
            }
            label {
                "First player"
                input { value: "{current.players[0]}", oninput: move |event| settings.write().players[0] = event.value() }
            }
            label {
                "Second player"
                input { value: "{current.players[1]}", oninput: move |event| settings.write().players[1] = event.value() }
            }
            div { class: "actions",
                button { r#type: "button", onclick: move |_| dialog.set(None), "Cancel" }
                button { class: "primary", r#type: "submit", "Start" }
            }
        }
    }
}

#[component]
fn OpenGcgDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut text = use_signal(String::new);
    rsx! {
        h2 { "Open a game" }
        p { class: "muted small", "Choose a GCG file, or paste its text." }
        input {
            r#type: "file",
            accept: ".gcg,text/plain",
            onchange: move |event| async move {
                if let Some(file) = event.files().into_iter().next() {
                    if let Ok(contents) = file.read_string().await {
                        text.set(contents);
                    }
                }
            },
        }
        textarea {
            class: "mono",
            rows: "12",
            placeholder: "#player1 …",
            value: "{text}",
            oninput: move |event| text.set(event.value()),
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
            button {
                class: "primary",
                disabled: text.read().trim().is_empty() || *state.busy.read(),
                onclick: move |_| state.open_gcg(text.read().clone()),
                "Open"
            }
        }
    }
}

#[component]
fn ExportGcgDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let gcg = state
        .record
        .read()
        .as_ref()
        .map(|record| record.gcg.clone())
        .unwrap_or_default();
    let players = state
        .record
        .read()
        .as_ref()
        .map(|record| record.players.clone())
        .unwrap_or_default();
    let name = gcg_file_name(&players);
    let mut status = use_signal(String::new);
    let save_text = gcg.clone();
    let copy_text = gcg.clone();
    rsx! {
        h2 { "Export the game" }
        p { class: "muted small", "The game as GCG text." }
        textarea { class: "mono", rows: "14", readonly: true, value: "{gcg}" }
        p { class: "muted small", role: "status", "{status}" }
        div { class: "actions",
            button {
                onclick: move |_| {
                    let text = copy_text.clone();
                    async move {
                        status.set(if crate::platform::copy_text(text).await {
                            "Copied.".into()
                        } else {
                            "Couldn't copy: select the text and copy it.".into()
                        });
                    }
                },
                "Copy"
            }
            button {
                onclick: move |_| {
                    let text = save_text.clone();
                    let name = name.clone();
                    async move {
                        match crate::platform::save_text_file(&name, "gcg", text).await {
                            Ok(true) => dialog.set(None),
                            Ok(false) => {}
                            Err(error) => status.set(error),
                        }
                    }
                },
                "Save file…"
            }
            button { class: "primary", onclick: move |_| dialog.set(None), "Done" }
        }
    }
}

#[component]
fn AboutDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let diagnostics = state
        .engine
        .read()
        .as_ref()
        .map(|engine| engine.diagnostics().join("\n"))
        .unwrap_or_default();
    rsx! {
        h2 { "MAGPIE" }
        p { "A crossword game engine: move generation, simulation, inference and endgames." }
        p { class: "muted small", "Version {env!(\"CARGO_PKG_VERSION\")}. Free software under the GNU GPL, version 3." }
        if !diagnostics.is_empty() {
            details {
                summary { "Engine diagnostics" }
                textarea { class: "mono", rows: "8", readonly: true, value: "{diagnostics}" }
                button {
                    onclick: move |_| {
                        let text = diagnostics.clone();
                        async move {
                            crate::platform::copy_text(text).await;
                        }
                    },
                    "Copy diagnostics"
                }
            }
        }
        div { class: "actions",
            button { class: "primary", onclick: move |_| dialog.set(None), "Close" }
        }
    }
}

/// A file name for a game: its players, as letters, digits and dashes.
fn gcg_file_name(players: &[String]) -> String {
    let names: Vec<String> = players
        .iter()
        .map(|player| {
            player
                .chars()
                .map(|c| if c.is_alphanumeric() { c } else { '-' })
                .collect::<String>()
                .trim_matches('-')
                .to_string()
        })
        .filter(|name| !name.is_empty())
        .collect();
    if names.is_empty() {
        "game.gcg".into()
    } else {
        format!("{}.gcg", names.join("-vs-"))
    }
}

/// The tile picker (D48): the letter a blank stands for, from the
/// distribution's letters, multi-character ones included.
#[component]
fn BlankPickerDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut pending = state.blank_pending;
    let letters = state.blank_choices();
    rsx! {
        h2 { "Blank" }
        p { class: "muted small", "Choose the letter it stands for." }
        div { class: "tile-picker",
            for letter in letters {
                {
                    let chosen = letter.clone();
                    rsx! {
                        button {
                            key: "{letter}",
                            class: "rack-tile blank",
                            "aria-label": "{letter}",
                            onclick: move |_| state.choose_blank(&chosen),
                            span { class: "letter", "{letter}" }
                        }
                    }
                }
            }
        }
        div { class: "actions",
            button {
                onclick: move |_| {
                    pending.set(None);
                    dialog.set(None);
                },
                "Cancel"
            }
        }
    }
}
