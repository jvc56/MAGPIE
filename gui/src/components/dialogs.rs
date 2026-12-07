use crate::play::Seat;
use crate::state::{AppState, Dialog};
use dioxus::prelude::*;
use magpie_client::types::{ChallengeRule, ShareKind};

/// The challenge rules, as the New game dialog offers them.
const CHALLENGE_RULES: [(ChallengeRule, &str, &str); 7] = [
    (
        ChallengeRule::Single,
        "single",
        "Single: a phony comes off; a valid play stands",
    ),
    (
        ChallengeRule::Double,
        "double",
        "Double: the loser of a challenge loses a turn",
    ),
    (ChallengeRule::Void, "void", "Void: phonies can't be played"),
    (
        ChallengeRule::FivePerPlay,
        "five-per-play",
        "5 points per play challenged off",
    ),
    (
        ChallengeRule::TenPerPlay,
        "ten-per-play",
        "10 points per play challenged off",
    ),
    (
        ChallengeRule::FivePerWord,
        "five-per-word",
        "5 points per word, a valid play",
    ),
    (
        ChallengeRule::TenPerWord,
        "ten-per-word",
        "10 points per word, a valid play",
    ),
];

fn seat_value(seat: Seat) -> &'static str {
    match seat {
        Seat::First => "first",
        Seat::Second => "second",
        Seat::Random => "random",
    }
}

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
            onkeydown: move |event| {
                if event.key() == Key::Escape {
                    event.stop_propagation();
                    close.set(None);
                }
            },
            div {
                class: "dialog",
                role: "dialog",
                "aria-modal": "true",
                // Focus moves into the dialog as it opens, so the keyboard
                // starts there, and Escape closes it.
                tabindex: "-1",
                onmounted: move |element| async move {
                    let _ = element.data().set_focus(true).await;
                },
                onclick: move |event| event.stop_propagation(),
                match dialog {
                    Dialog::NewGame => rsx! { NewGameDialog {} },
                    Dialog::OpenGcg => rsx! { OpenGcgDialog {} },
                    Dialog::ExportGcg => rsx! { ExportGcgDialog {} },
                    Dialog::About => rsx! { AboutDialog {} },
                    Dialog::Share => rsx! { ShareDialog {} },
                    Dialog::BlankPicker => rsx! { BlankPickerDialog {} },
                    Dialog::Lexicons => rsx! { super::lexicons::LexiconsDialog {} },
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
                    crate::components::lexicons::LexiconOptions {
                        lexica: lexica.iter().map(|lexicon| lexicon.name.clone()).collect::<Vec<_>>(),
                        selected: current.lexicon.clone(),
                    }
                }
            }
            label {
                "Opponent"
                select {
                    onchange: move |event| settings.write().against_magpie = event.value() == "magpie",
                    option { value: "player", selected: !current.against_magpie, "Another player (record and analyze)" }
                    option { value: "magpie", selected: current.against_magpie, "MAGPIE" }
                }
            }
            if current.against_magpie {
                label {
                    "Your name"
                    input { value: "{current.players[0]}", oninput: move |event| settings.write().players[0] = event.value() }
                }
                label {
                    "You move"
                    select {
                        onchange: move |event| {
                            settings.write().seat = match event.value().as_str() {
                                "second" => Seat::Second,
                                "random" => Seat::Random,
                                _ => Seat::First,
                            };
                        },
                        for (seat, text) in [(Seat::First, "First"), (Seat::Second, "Second"), (Seat::Random, "At random")] {
                            option { value: seat_value(seat), selected: seat == current.seat, "{text}" }
                        }
                    }
                }
                label {
                    "Challenge rule"
                    select {
                        onchange: move |event| {
                            if let Some((rule, _, _)) = CHALLENGE_RULES.iter().find(|(_, value, _)| *value == event.value()) {
                                settings.write().challenge_rule = *rule;
                            }
                        },
                        for (rule, value, text) in CHALLENGE_RULES {
                            option { value: value, selected: rule == current.challenge_rule, "{text}" }
                        }
                    }
                }
                label {
                    "MAGPIE's seconds per move"
                    input {
                        r#type: "number",
                        min: "1",
                        max: "600",
                        value: "{current.computer_seconds}",
                        oninput: move |event| {
                            if let Ok(seconds) = event.value().parse::<u64>() {
                                settings.write().computer_seconds = seconds.clamp(1, 600);
                            }
                        },
                    }
                }
                p { class: "muted small", "MAGPIE sims for at most 10 seconds, and uses the whole budget for the pre-endgame and endgame." }
            } else {
                label {
                    "First player"
                    input { value: "{current.players[0]}", oninput: move |event| settings.write().players[0] = event.value() }
                }
                label {
                    "Second player"
                    input { value: "{current.players[1]}", oninput: move |event| settings.write().players[1] = event.value() }
                }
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
    let mut gcg_error = state.gcg_error;
    let mut text = use_signal(String::new);
    // A file's name, or "pasted".
    let mut source = use_signal(|| "pasted".to_string());
    let mut copied = use_signal(String::new);
    use_hook(move || {
        gcg_error.set(None);
        state.log_gcg(
            "dialog.open",
            serde_json::json!({ "busy": *state.busy.peek() }),
        );
    });
    let error = gcg_error.read().clone();
    let busy = *state.busy.read();
    let log = state.gcg_log.read().join("\n");
    let recent = state.recent.read().clone();
    rsx! {
        h2 { "Open a game" }
        p { class: "muted small", "Choose a GCG file, or paste a GCG or a CGP position." }
        input {
            r#type: "file",
            accept: ".gcg,text/plain",
            "aria-label": "GCG file",
            onchange: move |event| async move {
                let files = event.files();
                let Some(file) = files.into_iter().next() else {
                    state.log_gcg("chooser.cancel", serde_json::Value::Null);
                    return;
                };
                let name = file.name();
                state.log_gcg(
                    "chooser.selection",
                    serde_json::json!({ "name": name, "bytes": file.size() }),
                );
                let started = crate::platform::now_ms();
                match file.read_string().await {
                    Ok(contents) => {
                        state.log_gcg(
                            "file.read",
                            serde_json::json!({
                                "bytes": contents.len(),
                                "elapsedMs": (crate::platform::now_ms() - started).round(),
                            }),
                        );
                        text.set(contents);
                        source.set(name);
                    }
                    Err(failure) => {
                        let message = failure.to_string();
                        state.log_gcg("file.error", serde_json::json!({ "message": message }));
                        gcg_error.set(Some(format!("Couldn't read {name}: {message}")));
                    }
                }
            },
        }
        textarea {
            class: "mono",
            rows: "12",
            placeholder: "#player1 …",
            "aria-label": "GCG or CGP text",
            value: "{text}",
            oninput: move |event| {
                text.set(event.value());
                source.set("pasted".into());
            },
        }
        if let Some(error) = error.as_ref() {
            p { class: "error", role: "alert", "{error}" }
        } else if busy {
            p { class: "muted small", role: "status", "Opening…" }
        }
        div { class: "library",
            if !recent.is_empty() {
                section {
                    h3 { "Recent games" }
                    ul {
                        for (index, game) in recent.into_iter().enumerate() {
                            li { key: "{index}",
                                button {
                                    class: "library-item",
                                    disabled: busy,
                                    onclick: {
                                        let game = game.clone();
                                        move |_| state.open_recent(game.clone())
                                    },
                                    span { class: "strong", "{game.title()}" }
                                    span { class: "muted small", "{game.detail()}" }
                                }
                            }
                        }
                    }
                }
            }
            section {
                h3 { "Examples" }
                ul {
                    for (index, example) in crate::library::EXAMPLES.iter().enumerate() {
                        li { key: "{index}",
                            button {
                                class: "library-item",
                                disabled: busy,
                                onclick: move |_| state.open_example(&crate::library::EXAMPLES[index]),
                                span { class: "strong", "{example.title}" }
                                span { class: "muted small", "{example.detail}" }
                            }
                        }
                    }
                }
            }
        }
        details { open: error.is_some(),
            summary { "Diagnostics" }
            p { class: "muted small",
                "Each step of opening a game, kept on this device. If a game won't open, copy the log into a report."
            }
            pre { class: "mono small log", "{log}" }
            button {
                onclick: move |_| {
                    let text = state.gcg_log.read().join("\n");
                    async move {
                        copied.set(if crate::platform::copy_text(text).await {
                            "Copied.".into()
                        } else {
                            "Couldn't copy: select the log and copy it.".into()
                        });
                    }
                },
                "Copy log"
            }
            span { class: "muted small", role: "status", " {copied}" }
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
            button {
                class: "primary",
                disabled: text.read().trim().is_empty() || busy,
                onclick: move |_| state.open_gcg(text.read().clone(), source.read().clone()),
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
        textarea { class: "mono", rows: "14", readonly: true, "aria-label": "The game as GCG", value: "{gcg}" }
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

/// Copies a link to the position shown or the game, or opens a pasted one.
#[component]
fn ShareDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut link = use_signal(String::new);
    let mut status = use_signal(String::new);
    let mut pasted = use_signal(String::new);
    let mut making = use_signal(|| false);
    let can_share = state.can_share();
    let busy = *state.busy.read() || *making.read();
    let make = move |kind: ShareKind| {
        spawn(async move {
            making.set(true);
            status.set("Making the link…".into());
            match state.make_share_link(kind).await {
                Ok(url) => {
                    link.set(url.clone());
                    status.set(if crate::platform::copy_text(url).await {
                        "Link copied.".into()
                    } else {
                        "Couldn't copy: select the link and copy it.".into()
                    });
                }
                Err(error) => {
                    link.set(String::new());
                    status.set(error);
                }
            }
            making.set(false);
        });
    };
    rsx! {
        h2 { "Share" }
        if can_share {
            p { class: "muted small",
                "A link holds the whole position or game, so it opens anywhere without an account."
            }
            div { class: "actions start",
                button { disabled: busy, onclick: move |_| make(ShareKind::Position), "Copy position link" }
                button { disabled: busy, onclick: move |_| make(ShareKind::Game), "Copy game link" }
            }
        } else {
            p { class: "muted small", "Share links work for English lexica only." }
        }
        div { class: "actions start",
            button {
                title: "The position as CGP text; who played each tile isn't part of it",
                onclick: move |_| async move {
                    let Some(position) = state.position() else { return };
                    let lexicon = state
                        .record
                        .read()
                        .as_ref()
                        .map(|record| record.lexicon.clone())
                        .unwrap_or_default();
                    let mut position = position;
                    let rack = magpie_client::types::split_letters(&state.rack.read());
                    if !rack.is_empty() {
                        position.racks[position.on_turn] = rack;
                    }
                    let cgp = format!("{} lex {lexicon};", position.to_cgp());
                    link.set(cgp.clone());
                    status.set(if crate::platform::copy_text(cgp).await {
                        "CGP copied.".into()
                    } else {
                        "Couldn't copy: select the text and copy it.".into()
                    });
                },
                "Copy CGP"
            }
        }
        if !link.read().is_empty() {
            input {
                class: "mono",
                readonly: true,
                "aria-label": "Share link or CGP",
                value: "{link}",
                onfocus: move |_| {
                    document::eval("document.activeElement?.select?.()");
                },
            }
        }
        p { class: "muted small", role: "status", "{status}" }
        h3 { "Open a link" }
        form {
            class: "inline",
            onsubmit: move |event| {
                event.prevent_default();
                let text = pasted.read().clone();
                match state.open_link_text(&text) {
                    // Opening goes on behind; its outcome shows in the banner.
                    Ok(()) => dialog.set(None),
                    Err(error) => status.set(error),
                }
            },
            input {
                class: "mono grow",
                "aria-label": "Link to open",
                placeholder: "https://…?xsp=… or ?xsg=…",
                value: "{pasted}",
                oninput: move |event| pasted.set(event.value()),
            }
            button { r#type: "submit", disabled: busy || pasted.read().trim().is_empty(), "Open" }
        }
        div { class: "actions",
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
                textarea { class: "mono", rows: "8", readonly: true, "aria-label": "Engine diagnostics", value: "{diagnostics}" }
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
