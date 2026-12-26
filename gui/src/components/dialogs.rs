use crate::game_analysis::SimPlan;
use crate::play::Seat;
use crate::state::{AppState, Dialog};
use dioxus::html::HasFileData;
use dioxus::prelude::*;
use magpie_client::types::{ChallengeRule, ShareKind};

/// MAGPIE's repository, for About.
const REPO_URL: &str = "https://github.com/jvc56/MAGPIE";

/// The challenge rule's choices: the lexicon's default (double challenge
/// for NWL and TWL, the challenge bonus for the rest) until one is picked.
#[component]
pub fn ChallengeRuleSelect(lexicon: String) -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let current = settings.read().clone();
    let default_rule = crate::state::default_challenge_rule(&lexicon);
    // The rule in effect: a saved one no longer offered counts as none.
    let chosen = current.challenge_rule_chosen
        && CHALLENGE_RULES
            .iter()
            .any(|(rule, _, _, _)| *rule == current.challenge_rule);
    let default_text = CHALLENGE_RULES
        .iter()
        .find(|(rule, _, _, _)| *rule == default_rule)
        .map_or("", |(_, _, name, _)| name);
    rsx! {
        select {
            onchange: move |event| {
                let value = event.value();
                let mut settings = settings.write();
                if value == "default" {
                    settings.challenge_rule_chosen = false;
                } else if let Some((rule, _, _, _)) = CHALLENGE_RULES.iter().find(|(_, name, _, _)| *name == value) {
                    settings.challenge_rule = *rule;
                    settings.challenge_rule_chosen = true;
                }
            },
            option { value: "default", selected: !chosen,
                "Default for lexicon ({lexicon}: {default_text})"
            }
            for (rule, value, name, _) in CHALLENGE_RULES {
                option { value: value, selected: chosen && rule == current.challenge_rule, "{name}" }
            }
        }
    }
}

/// The board layouts a new game can be on, and the way to make another.
#[component]
pub fn BoardLayoutSelect() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let mut dialog = state.dialog;
    let chosen = settings.read().board_layout.clone();
    let layouts = state.board_layouts.read().clone();
    rsx! {
        span { class: "setting-pair",
            select {
                "aria-label": "Board",
                onchange: move |event| settings.write().board_layout = event.value(),
                option { value: "", selected: true, "Standard" }
                for info in layouts.into_iter().filter(|info| !info.built_in) {
                    option {
                        key: "{info.layout.name}",
                        value: "{info.layout.name}",
                        selected: info.layout.name == chosen,
                        "{info.layout.name}"
                    }
                }
            }
            button {
                r#type: "button",
                title: "Make a board layout, or change one of yours",
                onclick: move |event| {
                    event.prevent_default();
                    dialog.set(Some(Dialog::BoardLayouts));
                },
                "Edit layouts…"
            }
        }
    }
}

/// What the challenge rule in effect for new games in `lexicon` does: the
/// one picked, else the lexicon's own. Shown under the rule's select.
pub fn challenge_rule_note(settings: &crate::state::Settings, lexicon: &str) -> String {
    let rule = if settings.challenge_rule_chosen
        && CHALLENGE_RULES
            .iter()
            .any(|(rule, _, _, _)| *rule == settings.challenge_rule)
    {
        settings.challenge_rule
    } else {
        crate::state::default_challenge_rule(lexicon)
    };
    CHALLENGE_RULES
        .iter()
        .find(|(known, _, _, _)| *known == rule)
        .map_or(String::new(), |(_, _, _, about)| {
            about.replace("{lexicon}", lexicon)
        })
}

/// The challenge rules, as the New game dialog offers them: the rule, its
/// value, its name, and what it does (`{lexicon}` the game's lexicon).
const CHALLENGE_RULES: [(ChallengeRule, &str, &str, &str); 3] = [
    (
        ChallengeRule::Void,
        "void",
        "Void",
        "Words not in {lexicon} can't be played.",
    ),
    (
        ChallengeRule::Single,
        "single",
        "Challenge bonus",
        "A play forming a word not in {lexicon} comes off; a valid play stands, with the challenge bonus.",
    ),
    (
        ChallengeRule::Double,
        "double",
        "Double challenge",
        "A play forming a word not in {lexicon} comes off; a valid play stands, and the challenger loses their turn. Challenging a play that ends the game costs no turn.",
    ),
];

/// Focuses a dialog's first field once the dialog has taken focus, its
/// text selected to be typed over.
pub(crate) async fn focus_after_dialog(element: MountedEvent) {
    crate::platform::sleep_ms(30).await;
    let _ = element.data().set_focus(true).await;
    let _ = document::eval("document.activeElement?.select?.()");
}

fn seat_value(seat: Seat) -> &'static str {
    match seat {
        Seat::First => "first",
        Seat::Second => "second",
        Seat::Random => "random",
    }
}

/// Gives the focus back, as a dialog closes, to what had it before the
/// dialog opened (assets/shortcuts.js keeps it), unless the dialog's
/// choice put it somewhere already.
#[component]
fn DialogFocusReturn() -> Element {
    use_drop(|| {
        document::eval(
            "(function restore(tries) { if (document.querySelector('.dialog')) { if (tries < 10) requestAnimationFrame(() => restore(tries + 1)); return; } const before = window.magpieFocusBefore; const lost = !document.activeElement || document.activeElement === document.body; if (before && before.isConnected && lost) before.focus({preventScroll: true}); })(0);",
        );
    });
    rsx! {}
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
                class: match dialog {
                    Dialog::Settings(_) => "dialog wide",
                    Dialog::Lexicons => "dialog lexicons-dialog",
                    Dialog::Words => "dialog words-dialog",
                    Dialog::BoardLayouts => "dialog layouts-dialog",
                    Dialog::Guide => "dialog guide-dialog",
                    _ => "dialog",
                },
                role: "dialog",
                "aria-modal": "true",
                "aria-label": dialog.label(),
                // Focus moves into the dialog as it opens, so the keyboard
                // starts there, and Escape closes it.
                tabindex: "-1",
                onmounted: move |element| async move {
                    let _ = element.data().set_focus(true).await;
                },
                onclick: move |event| event.stop_propagation(),
                DialogFocusReturn {}
                match dialog {
                    Dialog::NewGame => rsx! { NewGameDialog {} },
                    Dialog::OpenGcg => rsx! { OpenGcgDialog {} },
                    Dialog::About => rsx! { AboutDialog {} },
                    Dialog::Guide => rsx! { super::guide::GuideDialog {} },
                    Dialog::Share => rsx! { ShareDialog {} },
                    Dialog::BlankPicker | Dialog::LetterPicker => rsx! { BlankPickerDialog {} },
                    Dialog::Lexicons => rsx! { super::lexicons::LexiconsDialog {} },
                    Dialog::Shortcuts => rsx! { ShortcutsDialog {} },
                    Dialog::Words => rsx! { crate::words::WordsDialog {} },
                    Dialog::BoardLayouts => rsx! { super::board_layouts::BoardLayoutsDialog {} },
                    Dialog::FollowWoogles => rsx! { crate::live::FollowWooglesDialog {} },
                    Dialog::Contribute => rsx! { crate::contribute::ContributeDialog {} },
                    Dialog::Settings(section) => rsx! { super::settings::SettingsDialog { section } },
                    Dialog::Positions(ref positions) => rsx! { PositionsDialog { positions: positions.clone() } },
                    Dialog::Phony(ref phony) => rsx! { PhonyDialog { phony: (**phony).clone() } },
                    Dialog::CloseTab(id, ref name) => rsx! { CloseTabDialog { id, name: name.clone() } },
                    Dialog::LostTurnCuts { index, cuts } => rsx! { LostTurnCutsDialog { index, cuts } },
                    Dialog::StopPlaying => rsx! { StopPlayingDialog {} },
                    Dialog::AnalyzeFolder(ref choice) => rsx! { AnalyzeFolderDialog { choice: choice.clone() } },
                    Dialog::Reset => rsx! { ResetDialog {} },
                }
            }
        }
    }
}

/// MAGPIEdx ▸ Reset…: which of its data to put back as it came, each
/// ticked, then Reset, which asks once more.
#[component]
fn ResetDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut choice = use_signal(crate::state::ResetChoice::default);
    let mut sure = use_signal(|| false);
    let picked = *choice.read();
    let any = picked.settings || picked.games || picked.analyses || picked.downloads;
    let web = crate::platform::WEB;
    let row = move |label: &'static str,
                    about: &'static str,
                    on: bool,
                    set: fn(&mut crate::state::ResetChoice, bool)| {
        rsx! {
            label { class: "reset-row",
                input {
                    r#type: "checkbox",
                    checked: on,
                    onchange: move |event| {
                        set(&mut choice.write(), event.checked());
                        sure.set(false);
                    },
                }
                span {
                    span { class: "strong", "{label}" }
                    span { class: "muted small", " {about}" }
                }
            }
        }
    };
    rsx! {
        h2 { "Reset MAGPIE" }
        p { "Restore to defaults:" }
        div { class: "reset-rows",
            {row("Settings", "Every setting restored to default, including the layout, colors, and shortcuts.", picked.settings, |choice, on| choice.settings = on)}
            {row("Games and tabs", "Close every game and tab, leaving a new game. Games saved to files stay.", picked.games, |choice, on| choice.games = on)}
            {row("Analyses", "Forget the analyses kept for turns, and the reports of games not saved to a file. Reports beside GCG files stay.", picked.analyses, |choice, on| choice.analyses = on)}
            if !web {
                {row("Downloaded lexica", "Remove downloaded lexica and the tables built for them. Lexica that came with MAGPIE stay.", picked.downloads, |choice, on| choice.downloads = on)}
            }
        }
        if *sure.read() {
            p { class: "notice", "This can't be undone. Reset what is selected?" }
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
            button {
                class: if *sure.read() { "danger" } else { "primary" },
                disabled: !any,
                onclick: move |_| {
                    if !*sure.read() {
                        sure.set(true);
                        return;
                    }
                    let picked = *choice.read();
                    dialog.set(None);
                    state.reset_data(picked);
                },
                if *sure.read() { "Reset" } else { "Reset…" }
            }
        }
    }
}

/// Analyze…: GCG files or a folder of them, dropped, chosen or typed, then
/// whose moves: both players of each game, or players picked by name, one
/// or several, those who play the most games first (D3).
#[component]
fn AnalyzeFolderDialog(choice: crate::folder_run::FolderChoice) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut folder = use_signal(|| choice.folder.clone());
    let mut found = use_signal(|| choice.clone());
    // The players picked, in the list's order; none for both of each game.
    let mut player = use_signal(Vec::<String>::new);
    // Files being dragged over the drop zone.
    let mut dragging = use_signal(|| false);
    let mut look = move |paths: Vec<String>| {
        let looked = crate::folder_run::games_choice(&paths);
        folder.set(looked.folder.clone());
        player.set(Vec::new());
        found.set(looked);
    };
    // Files dropped or chosen, by their paths: a folder dropped is a path
    // too.
    let mut look_files = move |files: Vec<dioxus::html::FileData>| {
        let paths: Vec<String> = files
            .iter()
            .map(|file| file.path().to_string_lossy().to_string())
            .filter(|path| !path.is_empty())
            .collect();
        if !paths.is_empty() {
            look(paths);
        }
    };
    let current = found.read().clone();
    let count = current.count();
    let games = if count == 1 { "game" } else { "games" };
    let picked = player.read().clone();
    let looked = !current.folder.is_empty();
    let open_tabs = !current.tabs.is_empty();
    // The games open in tabs, which one button picks.
    let open_games = state.open_games_choice();
    let open_count = open_games.count();
    rsx! {
        h2 { "Analyze games" }
        p { "Each game opens in a tab, several games open under a summary tab, and a game report is saved next to its GCG. A game that was already analyzed with these settings isn't analyzed again." }
        label {
            class: if *dragging.read() { "drop-zone dragging" } else { "drop-zone" },
            ondragover: move |event| {
                event.prevent_default();
                dragging.set(true);
            },
            ondragleave: move |_| dragging.set(false),
            ondrop: move |event| {
                event.prevent_default();
                // The window's own drop (app.rs) would open them again.
                event.stop_propagation();
                dragging.set(false);
                look_files(event.files());
            },
            input {
                class: "visually-hidden",
                r#type: "file",
                multiple: true,
                accept: ".gcg",
                "aria-label": "GCG files",
                onchange: move |event| look_files(event.files()),
            }
            svg {
                class: "drop-icon",
                view_box: "0 0 24 24",
                "aria-hidden": "true",
                path { d: "M12 15V4" }
                path { d: "M7 9l5-5 5 5" }
                path { d: "M4 15v3a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-3" }
            }
            span { class: "drop-title",
                if *dragging.read() { "Drop to select them" } else { "Drop GCG files or a folder here" }
            }
            span { class: "muted small", "or click to choose games" }
        }
        div { class: "or-rule muted small", span {} "or" span {} }
        button {
            r#type: "button",
            class: if open_tabs { "open-games picked" } else { "open-games" },
            disabled: open_count == 0,
            title: "Analyze the game of every open tab",
            onclick: move |_| {
                folder.set(String::new());
                player.set(Vec::new());
                found.set(state.open_games_choice());
            },
            "All open games"
        }
        div { class: "or-rule muted small", span {} "or" span {} }
        div { class: "folder-path",
            input {
                r#type: "text",
                placeholder: "A folder's or a GCG file's path",
                "aria-label": "Folder or GCG file",
                value: "{folder}",
                oninput: move |event| folder.set(event.value()),
                onchange: move |event| look(vec![event.value()]),
                onkeydown: move |event| {
                    if event.key() == Key::Enter {
                        event.prevent_default();
                        let path = folder.read().clone();
                        look(vec![path]);
                    }
                },
            }
            button {
                r#type: "button",
                onclick: move |_| async move {
                    if let Some(path) = crate::platform::annotate::pick_path(true, &[]).await {
                        look(vec![path]);
                    }
                },
                "Choose a folder…"
            }
        }
        if open_tabs {
            p { class: "muted small",
                {current.tabs.iter().map(|(_, name)| name.clone()).collect::<Vec<_>>().join(" · ")}
            }
        } else if looked && count == 0 {
            p { class: "muted", "No GCG files there." }
        } else if count == 1 {
            p { class: "muted small", "{crate::folder_run::file_name(&current.files[0])}" }
        }
        if count > 0 {
            fieldset { class: "folder-players",
                legend { "Select the moves to analyze in {count} {games}" }
                p { class: "muted small", "Tick one player or several: a game between two of them has both analyzed, and a game with none of them is skipped." }
                label {
                    input {
                        r#type: "checkbox",
                        checked: picked.is_empty(),
                        onchange: move |_| player.set(Vec::new()),
                    }
                    "Both players of each game"
                }
                for (name, played) in current.names.clone() {
                    label { key: "{name}",
                        input {
                            r#type: "checkbox",
                            checked: picked.contains(&name),
                            onchange: {
                                let name = name.clone();
                                let names = current.names.clone();
                                move |event: FormEvent| {
                                    let on = event.checked();
                                    let mut now = player.read().clone();
                                    now.retain(|each| *each != name);
                                    if on {
                                        now.push(name.clone());
                                    }
                                    // In the list's order, most games first.
                                    now.sort_by_key(|each| {
                                        names.iter().position(|(listed, _)| listed == each)
                                    });
                                    player.set(now);
                                }
                            },
                        }
                        "{name}"
                        span { class: "muted", " · {played}" }
                    }
                }
            }
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
            button {
                class: "primary",
                disabled: count == 0,
                onclick: move |_| {
                    let picked = player.read().clone();
                    let choice = found.read().clone();
                    dialog.set(None);
                    state.start_folder_run(choice, picked);
                },
                "Analyze"
            }
        }
    }
}

/// Closing a game tab whose game has changes not saved: save it first,
/// close it anyway, or keep it.
#[component]
fn CloseTabDialog(id: crate::game_tabs::TabId, name: String) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let live = state.game_tabs.read().live == id;
    rsx! {
        h2 { "Close {name}?" }
        p { "This game has changes that aren't saved to a file. They are lost when its tab closes." }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Keep it" }
            if live {
                button {
                    onclick: move |_| {
                        dialog.set(None);
                        state.save_gcg();
                    },
                    "Save…"
                }
            }
            button {
                class: "primary",
                onclick: move |_| {
                    dialog.set(None);
                    state.close_tab(id, true);
                },
                "Close without saving"
            }
        }
    }
}

/// Marking a lost turn on a play with moves after it: they go, as the
/// challenger's next turn becomes the pass.
#[component]
fn LostTurnCutsDialog(index: usize, cuts: usize) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let moves = if cuts == 1 {
        "the move".to_string()
    } else {
        format!("the {cuts} moves")
    };
    // The play challenged, by its move.
    let play = state
        .record
        .read()
        .as_ref()
        .and_then(|record| {
            record
                .events()
                .get(index)
                .map(|event| event.description.clone())
        })
        .unwrap_or_else(|| "the play".into());
    rsx! {
        h2 { "Delete the moves after {play}?" }
        p {
            "The challenger's lost turn is a pass right after {play}, so {moves} after it are deleted. This can't be undone, except by reopening the saved file."
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
            button {
                class: "primary",
                onclick: move |_| {
                    dialog.set(None);
                    state.set_lost_turn_confirmed(index, true, true);
                },
                "Delete them and mark the lost turn"
            }
        }
    }
}

/// Stopping a game against MAGPIE where it stands, to analyze or edit it.
#[component]
fn StopPlayingDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    rsx! {
        h2 { "Stop playing MAGPIE?" }
        p {
            "If you stop playing MAGPIE, you can analyze the game, edit it, or add new events, with MAGPIE's racks shown. However, you won't be able to resume the game."
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
            button {
                class: "primary",
                onclick: move |_| {
                    dialog.set(None);
                    state.stop_playing();
                },
                "Stop playing"
            }
        }
    }
}

/// The positions a file or paste of several CGPs holds: choosing one opens
/// it.
#[component]
fn PositionsDialog(positions: Vec<String>) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let busy = *state.busy.read();
    let error = state.gcg_error.read().clone();
    rsx! {
        h2 { "Choose a position" }
        p { class: "muted small", "{positions.len()} positions, one a line." }
        if let Some(error) = error.as_ref() {
            p { class: "error", role: "alert", "{error}" }
        }
        ol { class: "position-list",
            for (index, cgp) in positions.into_iter().enumerate() {
                li { key: "{index}",
                    button {
                        class: "library-item",
                        disabled: busy,
                        onclick: move |_| state.open_gcg(cgp.clone(), format!("position {}", index + 1)),
                        span { class: "strong", "Position {index + 1}" }
                        span { class: "muted small mono", "{crate::editor::cgp_summary(&cgp)}" }
                    }
                }
            }
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
        }
    }
}

/// A play that forms a phony, being listed in Moves or committed: was it
/// challenged off, or did it stay on the board? Asked once for each play
/// and turn; Cancel lists and commits nothing.
#[component]
fn PhonyDialog(phony: crate::state::PhonyCommit) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let lexicon = state
        .record
        .read()
        .as_ref()
        .map(|record| record.lexicon.clone())
        .unwrap_or_default();
    let words = match phony.words.as_slice() {
        [one] => one.clone(),
        [first @ .., last] => format!("{} and {last}", first.join(", ")),
        [] => String::new(),
    };
    let heading = if phony.words.len() == 1 {
        format!("{words} is not in {lexicon}")
    } else {
        format!("{words} are not in {lexicon}")
    };
    let listing = phony.listing.is_some();
    let (stayed_title, off_title) = if listing {
        (
            "This play stayed on the board",
            "List the play as challenged off: it acts as a pass, except the opponent knows the played tiles",
        )
    } else {
        (
            "This play stayed on the board",
            "Commit the play, then take it back as challenged off: the player keeps the tiles and loses their turn",
        )
    };
    let stayed = phony.clone();
    let off = phony.clone();
    rsx! {
        h2 { "{heading}" }
        p { "Was it challenged off, or did it stay on the board?" }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
            button {
                title: stayed_title,
                onclick: move |_| {
                    dialog.set(None);
                    state.decide_phony(stayed.clone(), false);
                },
                "It stayed"
            }
            button {
                class: "primary",
                title: off_title,
                onclick: move |_| {
                    dialog.set(None);
                    state.decide_phony(off.clone(), true);
                },
                "Challenged off"
            }
        }
    }
}

#[component]
fn NewGameDialog() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let mut dialog = state.dialog;
    // The game before's players, swapped: who went second goes first. Put
    // back if the dialog closes without starting a game.
    let mut started = use_signal(|| false);
    let before = use_hook(move || {
        let before = settings.peek().players.clone();
        let last = state
            .record
            .peek()
            .as_ref()
            .map(|record| record.players.clone());
        if let Some([first, second]) = last {
            let same = |one: &str, other: &str| crate::state::same_player_names(one, other);
            let these_two = (same(&first, &before[0]) && same(&second, &before[1]))
                || (same(&first, &before[1]) && same(&second, &before[0]));
            if !settings.peek().against_magpie && these_two {
                settings.write().players = [second, first];
            }
        }
        before
    });
    use_drop(move || {
        if !*started.peek() {
            settings.write().players = before.clone();
        }
    });
    let current = settings.read().clone();
    let lexica = state.lexica.read().clone();
    // A game's players need different names; MAGPIE plays as MAGPIE.
    let (names_clash, names_problem) = if current.against_magpie {
        let name = current.players[0].trim();
        (
            crate::state::same_player_names(if name.is_empty() { "You" } else { name }, "MAGPIE"),
            "MAGPIE is the computer's name: select another for yourself.",
        )
    } else {
        (
            crate::state::same_player_names(&current.players[0], &current.players[1]),
            "The players need different names.",
        )
    };
    rsx! {
        h2 { if state.game_tabs.read().dialog_new_tab { "New game in a new tab" } else { "New game" } }
        form {
            class: "dialog-form",
            onsubmit: move |event| {
                event.prevent_default();
                started.set(true);
                dialog.set(None);
                let new_tab = state.game_tabs.peek().dialog_new_tab;
                state.new_game_in(new_tab);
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
                "Board"
                BoardLayoutSelect {}
            }
            label {
                "Challenge rule"
                ChallengeRuleSelect { lexicon: current.lexicon.clone() }
            }
            p { class: "muted small field-note", "{challenge_rule_note(&current, &current.lexicon)}" }
            label {
                "Opponent"
                select {
                    onchange: move |event| settings.write().against_magpie = event.value() == "magpie",
                    option { value: "player", selected: !current.against_magpie, "Another player" }
                    option { value: "magpie", selected: current.against_magpie, "MAGPIE" }
                }
            }
            if current.against_magpie {
                label {
                    "Your name"
                    input {
                        value: "{current.players[0]}",
                        onmounted: focus_after_dialog,
                        oninput: move |event| settings.write().players[0] = event.value(),
                    }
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
                    "MAGPIE searches its moves"
                    select {
                        onchange: move |event| settings.write().magpie_own_search = event.value() == "own",
                        option { value: "analysis", selected: !current.magpie_own_search, "As Analyze game does" }
                        option { value: "own", selected: current.magpie_own_search, "With its own settings" }
                    }
                }
                p { class: "muted small field-note", "{magpie_search_note(&current)}" }
                label {
                    "Clocks"
                    select {
                        onchange: move |event| settings.write().magpie_clock = event.value() == "on",
                        option { value: "off", selected: !current.magpie_clock, "Untimed" }
                        option { value: "on", selected: current.magpie_clock, "Timed" }
                    }
                }
                if current.magpie_clock {
                    div { class: "clock-rules",
                        {crate::components::settings::clock_rule_rows(settings, &current)}
                    }
                    p { class: "muted small field-note", "{magpie_clock_note(&current)}" }
                }
                label { class: "check-row",
                    input {
                        r#type: "checkbox",
                        checked: current.magpie_hidden_phonies,
                        onchange: move |event| settings.write().magpie_hidden_phonies = event.checked(),
                    }
                    span { "Don't mark my phonies: MAGPIE decides whether to challenge" }
                }
            } else {
                label {
                    "First player"
                    input {
                        value: "{current.players[0]}",
                        onmounted: focus_after_dialog,
                        oninput: move |event| settings.write().players[0] = event.value(),
                    }
                }
                label {
                    "Second player"
                    input { value: "{current.players[1]}", "aria-invalid": names_clash, oninput: move |event| settings.write().players[1] = event.value() }
                }
            }
            if names_clash {
                p { class: "error", role: "alert", "{names_problem}" }
            }
            div { class: "actions",
                button { r#type: "button", onclick: move |_| dialog.set(None), "Cancel" }
                button {
                    class: "primary",
                    r#type: "submit",
                    disabled: names_clash,
                    "Start"
                }
            }
        }
    }
}

/// The clocks' rules, in a line under them.
fn magpie_clock_note(settings: &crate::state::Settings) -> String {
    let plural = |count: u32| if count == 1 { "" } else { "s" };
    let minutes = settings.human_start_minutes();
    let magpies = settings.magpie_start_minutes();
    let times = if magpies == minutes {
        format!("{} a side", crate::play::clock_time_text(minutes))
    } else {
        format!(
            "{} for you and {} for MAGPIE",
            crate::play::clock_time_text(minutes),
            crate::play::clock_time_text(magpies)
        )
    };
    let increment = match settings.magpie_increment {
        0 => String::new(),
        seconds => format!(
            ", and {seconds} second{} more after each move",
            plural(seconds)
        ),
    };
    let over = settings.magpie_max_overtime;
    if over == 0 {
        return format!("{times}{increment}; a clock that reaches 0:00 loses the game.");
    }
    let penalty = settings.magpie_overtime_penalty;
    let unit = if settings.magpie_penalty_per_second {
        "second"
    } else {
        "minute, or part of one,"
    };
    format!(
        "{times}{increment}; {penalty} point{} off for each {unit} over, and {over} minute{} over loses the game.",
        plural(penalty),
        plural(over)
    )
}

/// What MAGPIE's search takes, in a line under its choice.
fn magpie_search_note(settings: &crate::state::Settings) -> String {
    let search = settings.magpie_turn_search();
    let endgame = if search.endgame_seconds == 0 {
        "the endgame with no time limit".to_string()
    } else {
        format!("the endgame in up to {} s", search.endgame_seconds)
    };
    let method = match search.method {
        SimPlan::Mc => String::new(),
        SimPlan::Lamc => " with LAMC".to_string(),
        SimPlan::Rlamc => " with RLAMC".to_string(),
        SimPlan::McThenRlamc | SimPlan::LamcThenRlamc => format!(
            "{}, and with RLAMC for {} s once {} tiles or fewer are in the bag",
            if search.method == SimPlan::LamcThenRlamc {
                " with LAMC"
            } else {
                ""
            },
            search.rlamc_seconds.max(1),
            search.rlamc_bag
        ),
    };
    let peg = format!(
        "the pre-endgame with up to {} in the bag in {} s, ",
        crate::play::CHOOSER_PEG_MAX_BAG,
        search.peg_seconds.max(1)
    );
    if settings.magpie_clock {
        return format!(
            "On clocks MAGPIE budgets each move's time from its own clock: it sims{}, and solves the pre-endgame with up to {} in the bag and the endgame.",
            match search.method {
                SimPlan::Mc => "",
                SimPlan::Lamc => " with LAMC",
                SimPlan::Rlamc => " with RLAMC",
                SimPlan::McThenRlamc => ", with RLAMC late in the game",
                SimPlan::LamcThenRlamc => " with LAMC, then RLAMC late in the game",
            },
            crate::play::CHOOSER_PEG_MAX_BAG
        );
    }
    format!(
        "It sims for {} s a move{method}, and solves {peg}{endgame}. Change these in Settings ▸ Analysis.",
        if search.method == SimPlan::Rlamc {
            search.rlamc_seconds.max(1)
        } else {
            search.sim_seconds.max(1)
        }
    )
}

#[component]
fn OpenGcgDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut gcg_error = state.gcg_error;
    let mut text = use_signal(String::new);
    // A file being dragged over the drop zone.
    let mut dragging = use_signal(|| false);
    use_hook(move || {
        gcg_error.set(None);
        state.log_gcg(
            "dialog.open",
            serde_json::json!({ "busy": *state.busy.peek() }),
        );
    });
    let error = gcg_error.read().clone();
    let busy = *state.busy.read();
    // The files chosen or dropped open at once: the first as the dialog
    // says, the others each in a new tab.
    let open_files = move |files: Vec<dioxus::html::FileData>| async move {
        if files.is_empty() {
            state.log_gcg("chooser.cancel", serde_json::Value::Null);
            return;
        }
        let mut read = Vec::new();
        let mut failed = Vec::new();
        for file in files {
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
                    // The desktop's chosen or dropped file is known by its
                    // full path, which Save writes back to; a bare name
                    // would be looked up in the working folder instead.
                    let path = file.path();
                    let source = if path.is_absolute() {
                        path.to_string_lossy().to_string()
                    } else {
                        name
                    };
                    read.push((contents, source));
                }
                Err(failure) => {
                    let message = failure.to_string();
                    state.log_gcg("file.error", serde_json::json!({ "message": message }));
                    failed.push(format!("Couldn't read {name}: {message}"));
                }
            }
        }
        if read.is_empty() {
            gcg_error.set(Some(failed.join("\n")));
            return;
        }
        if !failed.is_empty() {
            state.report(failed.join("\n"));
        }
        let new_tab = state.game_tabs.peek().dialog_new_tab;
        state.open_gcgs(read, new_tab);
    };
    // Pasted GCG text (it has lines, or starts as a GCG does) opens as it
    // is; a link, a game's id, a path or a CGP is imported.
    let open_text = move || {
        let typed = text.read().clone();
        let trimmed = typed.trim();
        if trimmed.is_empty() {
            return;
        }
        if trimmed.contains('\n') || trimmed.starts_with('#') || trimmed.starts_with('>') {
            let new_tab = state.game_tabs.peek().dialog_new_tab;
            state.open_gcg_in(typed, "pasted".into(), new_tab);
        } else {
            let new_tab = state.game_tabs.peek().dialog_new_tab;
            state.import_game_in(trimmed.to_string(), new_tab);
        }
    };
    let typed_lines = text.read().lines().count().clamp(1, 6);
    rsx! {
        h2 { if state.game_tabs.read().dialog_new_tab { "Open a game in a new tab" } else { "Open a game" } }
        label {
            class: if *dragging.read() { "drop-zone dragging" } else { "drop-zone" },
            ondragover: move |event| {
                event.prevent_default();
                dragging.set(true);
            },
            ondragleave: move |_| dragging.set(false),
            ondrop: move |event| async move {
                event.prevent_default();
                // The window's own drop (app.rs) would open them again.
                event.stop_propagation();
                dragging.set(false);
                open_files(event.files()).await;
            },
            input {
                class: "visually-hidden",
                r#type: "file",
                multiple: true,
                accept: ".gcg,.cgp,text/plain",
                "aria-label": "GCG files",
                disabled: busy,
                onchange: move |event| async move {
                    open_files(event.files()).await;
                },
            }
            svg {
                class: "drop-icon",
                view_box: "0 0 24 24",
                "aria-hidden": "true",
                path { d: "M12 15V4" }
                path { d: "M7 9l5-5 5 5" }
                path { d: "M4 15v3a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-3" }
            }
            span { class: "drop-title",
                if *dragging.read() { "Drop to open the games" } else { "Drop GCG files here" }
            }
            span { class: "muted small", "or click to choose them: each game after the first opens in a new tab" }
        }
        div { class: "or-rule muted small", span {} "or" span {} }
        textarea {
            class: "open-text",
            rows: "{typed_lines}",
            placeholder: "A link, a game id, or a pasted GCG or CGP",
            "aria-label": "A link, a game id, or GCG or CGP text",
            spellcheck: "false",
            value: "{text}",
            oninput: move |event| text.set(event.value()),
            onkeydown: move |event| {
                // Enter opens a link or id; Shift+Enter starts a line.
                if event.key() == Key::Enter && !event.modifiers().shift() && !text.read().contains('\n') {
                    event.prevent_default();
                    open_text();
                }
            },
        }
        if let Some(error) = error.as_ref() {
            p { class: "error", role: "alert", "{error}" }
        } else if busy {
            p { class: "muted small", role: "status", "Opening…" }
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), "Cancel" }
            button {
                class: "primary",
                disabled: text.read().trim().is_empty() || busy,
                onclick: move |_| open_text(),
                "Open"
            }
        }
    }
}

/// Copies a link to the position shown or the game, or opens a pasted one.
#[component]
fn ShareDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut kind = use_signal(|| ShareKind::Position);
    let mut link = use_signal(String::new);
    let mut status = use_signal(String::new);
    let mut pasted = use_signal(String::new);
    let mut opening = use_signal(|| false);
    let mut making = use_signal(|| false);
    let can_share = state.can_share();
    let has_game = state.record.read().is_some();
    let busy = *state.busy.read() || *making.read();
    // The link, made as the dialog opens and each time the choice changes.
    use_effect(move || {
        let chosen = *kind.read();
        if !can_share {
            return;
        }
        spawn(async move {
            making.set(true);
            link.set(String::new());
            status.set(String::new());
            match state.make_share_link(chosen).await {
                Ok(url) => link.set(url),
                Err(error) => status.set(error),
            }
            making.set(false);
        });
    });
    // The button that copied says so a moment; only a failure has a line.
    let copied = use_signal(|| None::<&'static str>);
    let copy = move |text: String, what: &'static str| {
        spawn(async move {
            status.set(String::new());
            if !crate::toasts::copy_marking(text, what, copied).await {
                status.set("Couldn't copy: select the text and copy it.".into());
            }
        });
    };
    let copied_now = *copied.read();
    let label = move |what: &'static str, text: &'static str| {
        if copied_now == Some(what) {
            "Copied ✓"
        } else {
            text
        }
    };
    // What the link opens.
    let about = {
        let record = state.record.read();
        let cursor = *state.cursor.read();
        match (record.as_ref(), *kind.read()) {
            (Some(record), ShareKind::Game) => format!(
                "{} vs {}, {} moves. Opens anywhere, without an account.",
                record.players[0],
                record.players[1],
                record.event_count()
            ),
            (Some(record), _) => {
                let on_turn = state
                    .position()
                    .map_or(0, |position| position.on_turn.min(1));
                let rack = state.rack.read().clone();
                let with = if rack.is_empty() {
                    String::new()
                } else {
                    format!(" with {rack}")
                };
                format!(
                    "Turn {}, {} to move{with}. Opens anywhere, without an account.",
                    cursor + 1,
                    record.players[on_turn]
                )
            }
            (None, _) => "Opens anywhere, without an account.".to_string(),
        }
    };
    let shown_link = link.read().clone();
    rsx! {
        h2 { "Share" }
        if can_share {
            div { class: "segmented", role: "radiogroup", "aria-label": "What to share",
                for (choice, label) in [(ShareKind::Position, "This position"), (ShareKind::Game, "Whole game")] {
                    button {
                        key: "{label}",
                        r#type: "button",
                        role: "radio",
                        class: if *kind.read() == choice { "active" } else { "" },
                        "aria-checked": *kind.read() == choice,
                        onclick: move |_| kind.set(choice),
                        "{label}"
                    }
                }
            }
            div { class: "share-link-row",
                input {
                    class: "mono grow",
                    readonly: true,
                    "aria-label": "Share link",
                    placeholder: if *making.read() { "Making the link…" } else { "" },
                    value: "{shown_link}",
                    onfocus: move |_| {
                        document::eval("document.activeElement?.select?.()");
                    },
                }
                button {
                    class: "primary",
                    disabled: shown_link.is_empty(),
                    onclick: move |_| copy(link.read().clone(), "Link"),
                    {label("Link", "Copy link")}
                }
            }
            p { class: "muted small", "{about}" }
        } else {
            p { class: "muted small", "Share links work for English lexica only." }
        }
        div { class: "share-formats",
            span { class: "muted small", "Copy as" }
            button {
                title: "The position as CGP text",
                disabled: !has_game,
                onclick: move |_| {
                    let Some(mut position) = state.position() else { return };
                    let lexicon = state
                        .record
                        .read()
                        .as_ref()
                        .map(|record| record.lexicon.clone())
                        .unwrap_or_default();
                    let rack = magpie_client::types::split_letters(&state.rack.read());
                    if !rack.is_empty() {
                        position.racks[position.on_turn] = rack;
                    }
                    copy(format!("{} lex {lexicon};", position.to_cgp()), "CGP");
                },
                {label("CGP", "CGP")}
            }
            button {
                title: "The whole game as GCG text",
                disabled: !has_game,
                onclick: move |_| {
                    let Some(gcg) = state.record.read().as_ref().map(|record| record.gcg.clone()) else {
                        return;
                    };
                    copy(gcg, "GCG");
                },
                {label("GCG", "GCG")}
            }
            button {
                disabled: !has_game,
                onclick: move |_| state.save_gcg_as(),
                "Save GCG…"
            }
        }
        p { class: "muted small", role: "status", "{status}" }
        if *opening.read() {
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
                    onmounted: move |element| async move {
                        let _ = element.data().set_focus(true).await;
                    },
                    oninput: move |event| pasted.set(event.value()),
                }
                button { r#type: "submit", disabled: busy || pasted.read().trim().is_empty(), "Open" }
            }
        }
        div { class: "actions",
            if !*opening.read() {
                button { class: "link share-open", onclick: move |_| opening.set(true), "Open a link…" }
            }
            button { class: "primary", onclick: move |_| dialog.set(None), "Done" }
        }
    }
}

/// The keyboard shortcuts: those that can be given other keys, each a
/// button that takes the next key pressed (Escape to keep the key it has,
/// Backspace for none), then those that can't.
#[component]
fn ShortcutsDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut settings = state.settings;
    let current = settings.read().clone();
    // The action whose key is being chosen.
    let mut choosing = use_signal(|| None::<&'static str>);
    let customized = !current.shortcuts.is_empty();
    rsx! {
        h2 { "Keyboard shortcuts" }
        p { class: "muted small",
            if crate::platform::MAC {
                "Click a key to add another key to the shortcut: press it, with ⌘, ⌃ or ⌥ (or a function key alone); Delete for none, Escape to keep the current key."
            } else {
                "Click a key to add another key to the shortcut: press it, with Ctrl or Alt (or a function key alone); Backspace for none, Escape to keep the current key."
            }
        }
        table { class: "shortcuts",
            tbody {
                for binding in crate::shortcuts::BINDINGS.iter().copied().filter(|binding| binding.action != "quit" || !crate::platform::WEB) {
                    {
                        let key = current.shortcut_key(binding.action);
                        let shown = key.as_deref().map(crate::shortcuts::display_key).unwrap_or_else(|| "none".to_string());
                        let clashes = current.shortcut_clashes(binding.action);
                        let chosen = current.shortcuts.contains_key(binding.action);
                        let is_choosing = *choosing.read() == Some(binding.action);
                        rsx! {
                            tr { key: "{binding.action}",
                                td {
                                    button {
                                        r#type: "button",
                                        class: if is_choosing { "shortcut-key mono choosing" } else if chosen { "shortcut-key mono chosen" } else { "shortcut-key mono" },
                                        title: "Click, then press the key this shortcut should have",
                                        onclick: move |_| choosing.set(Some(binding.action)),
                                        onblur: move |_| {
                                            if *choosing.peek() == Some(binding.action) {
                                                choosing.set(None);
                                            }
                                        },
                                        onkeydown: move |event| {
                                            if *choosing.peek() != Some(binding.action) {
                                                return;
                                            }
                                            let key = event.key();
                                            match key {
                                                Key::Escape => {
                                                    event.stop_propagation();
                                                    event.prevent_default();
                                                    choosing.set(None);
                                                    return;
                                                }
                                                Key::Backspace | Key::Delete => {
                                                    event.prevent_default();
                                                    settings.write().shortcuts.insert(binding.action.to_string(), String::new());
                                                    choosing.set(None);
                                                    return;
                                                }
                                                Key::Control | Key::Alt | Key::Shift | Key::Meta | Key::Tab => return,
                                                _ => {}
                                            }
                                            event.prevent_default();
                                            event.stop_propagation();
                                            let modifiers = event.modifiers();
                                            let code = format!("{:?}", event.code());
                                            // With Alt, a letter or digit is its key's own.
                                            let name = if modifiers.alt() && code.len() == 4 && code.starts_with("Key") {
                                                code[3..].to_string()
                                            } else if modifiers.alt() && code.len() == 6 && code.starts_with("Digit") {
                                                code[5..].to_string()
                                            } else {
                                                key.to_string()
                                            };
                                            let mut written = String::new();
                                            // On a Mac, Control alone is its own (Sim's Control+M).
                                            if modifiers.meta() || (modifiers.ctrl() && !crate::platform::MAC) {
                                                written.push_str("Ctrl+");
                                            } else if modifiers.ctrl() {
                                                written.push_str("Control+");
                                            }
                                            if modifiers.alt() {
                                                written.push_str("Alt+");
                                            }
                                            if modifiers.shift() {
                                                written.push_str("Shift+");
                                            }
                                            written.push_str(&name);
                                            if crate::shortcuts::normalize_key(&written).is_some() {
                                                settings.write().shortcuts.insert(binding.action.to_string(), written);
                                                choosing.set(None);
                                            }
                                        },
                                        if is_choosing { "Press a key…" } else { "{shown}" }
                                    }
                                }
                                td {
                                    {crate::shortcuts::keys_in_text(binding.about)}
                                    if !clashes.is_empty() {
                                        span { class: "shortcut-clash small", " Same key as: {clashes.join(\", \")}" }
                                    }
                                }
                                td {
                                    if chosen {
                                        button {
                                            r#type: "button",
                                            class: "link small",
                                            title: format!("Back to {}", crate::shortcuts::normalize_key(binding.default_key()).as_deref().map_or_else(String::new, crate::shortcuts::display_key)),
                                            onclick: move |_| {
                                                settings.write().shortcuts.remove(binding.action);
                                            },
                                            "Default"
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                for (keys, action) in crate::shortcuts::FIXED_KEYS {
                    tr { key: "{keys}",
                        td { class: "mono fixed-key", {crate::shortcuts::keys_in_text(keys)} }
                        td { colspan: "2", {crate::shortcuts::keys_in_text(action)} }
                    }
                }
            }
        }
        div { class: "actions",
            button {
                r#type: "button",
                disabled: !customized,
                title: "Every shortcut back to its first key",
                onclick: move |_| settings.write().shortcuts.clear(),
                "Default keys"
            }
            button { class: "primary", onclick: move |_| dialog.set(None), "Close" }
        }
    }
}

#[component]
fn AboutDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    // The engine's version is MAGPIE's (config.c's MAGPIE_VERSION); the
    // GUI's crate has a version of its own that isn't released.
    let version = use_resource(move || async move {
        let engine = state.engine()?;
        engine.engine_version().await.ok()
    });
    let version = version.read().clone().flatten();
    rsx! {
        h2 { "MAGPIE" }
        p { class: "muted small",
            if let Some(version) = version {
                "Version {version}. "
            }
            "Free software under the GNU GPL, version 3."
        }
        ul { class: "about-links",
            li {
                a { href: "{REPO_URL}", target: "_blank", rel: "noopener", "MAGPIE on GitHub" }
            }
        }
        div { class: "actions",
            button { class: "primary", onclick: move |_| dialog.set(None), "Close" }
        }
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
    // The blank's letter, or a tile's, for a keyboard without its key.
    let blank = pending.read().is_none_or(|pending| pending.blank);
    let (heading, explanation, tile_class) = if blank {
        (
            "Blank",
            "Choose the letter it stands for.",
            "rack-tile blank",
        )
    } else {
        (
            "Letter",
            "Choose the letter to put on the board: the rack's tile, or its blank when it has none.",
            "rack-tile",
        )
    };
    rsx! {
        h2 { "{heading}" }
        p { class: "muted small", "{explanation}" }
        div { class: "tile-picker",
            for letter in letters {
                {
                    let chosen = letter.clone();
                    rsx! {
                        button {
                            key: "{letter}",
                            class: "{tile_class}",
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
