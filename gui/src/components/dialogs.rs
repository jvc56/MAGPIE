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
            .any(|(rule, _, _)| *rule == current.challenge_rule);
    let default_text = challenge_rule_name(default_rule);
    rsx! {
        select {
            onchange: move |event| {
                let value = event.value();
                let mut settings = settings.write();
                if value == "default" {
                    settings.challenge_rule_chosen = false;
                } else if let Some((rule, _, _)) = CHALLENGE_RULES.iter().find(|(_, value_of, _)| *value_of == value) {
                    settings.challenge_rule = *rule;
                    settings.challenge_rule_chosen = true;
                }
            },
            option { value: "default", selected: !chosen,
                {tr!("Default for lexicon ({lexicon}: {rule})", lexicon, rule = default_text)}
            }
            for (rule, value, _) in CHALLENGE_RULES {
                option { value: value, selected: chosen && rule == current.challenge_rule, {challenge_rule_name(rule)} }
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
                "aria-label": tr!("Board"),
                onchange: move |event| settings.write().board_layout = event.value(),
                option { value: "", selected: true, {trc!("board layout", "Standard")} }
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
                title: tr!("Make a board layout, or change one of yours"),
                onclick: move |event| {
                    event.prevent_default();
                    dialog.set(Some(Dialog::Settings(crate::state::SettingsSection::BoardLayouts)));
                },
                {tr!("Edit layouts…")}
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
            .any(|(rule, _, _)| *rule == settings.challenge_rule)
    {
        settings.challenge_rule
    } else {
        crate::state::default_challenge_rule(lexicon)
    };
    CHALLENGE_RULES
        .iter()
        .find(|(known, _, _)| *known == rule)
        .map_or(String::new(), |(_, _, about)| {
            crate::i18n::fill(
                crate::i18n::text(about),
                &[("lexicon", lexicon.to_string())],
            )
        })
}

/// The challenge rules, as the New game dialog offers them: the rule, its
/// value, and what it does (`{lexicon}` the game's lexicon).
const CHALLENGE_RULES: [(ChallengeRule, &str, &str); 3] = [
    (
        ChallengeRule::Void,
        "void",
        // i18n: {lexicon} is the lexicon's name, as CSW24.
        n!("Words not in {lexicon} can't be played."),
    ),
    (
        ChallengeRule::Single,
        "single",
        n!("A play forming a word not in {lexicon} comes off; a valid play stands, with the challenge bonus."),
    ),
    (
        ChallengeRule::Double,
        "double",
        n!("A play forming a word not in {lexicon} comes off; a valid play stands, and the challenger loses their turn. Challenging a play that ends the game costs no turn."),
    ),
];

/// A challenge rule's name, for the rules offered (CHALLENGE_RULES).
/// "Challenge bonus" names the rule here, and the points elsewhere, which
/// some languages say differently.
fn challenge_rule_name(rule: ChallengeRule) -> &'static str {
    match rule {
        // i18n: a challenge rule: a phony can't be played at all.
        ChallengeRule::Void => tr!("Void"),
        // i18n: a challenge rule: a valid play challenged gets bonus points.
        ChallengeRule::Single => trc!("challenge rule", "Challenge bonus"),
        // i18n: a challenge rule: a wrong challenge costs the challenger a turn.
        ChallengeRule::Double => tr!("Double challenge"),
        // Rules the dialog doesn't offer.
        _ => "",
    }
}

/// Focuses a dialog's first field once the dialog has taken focus, its
/// text selected to be typed over.
pub(crate) async fn focus_after_dialog(element: MountedEvent) {
    crate::platform::sleep_ms(30).await;
    let _ = element.data().set_focus(true).await;
    let _ = document::eval("document.activeElement?.select?.()");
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
                    Dialog::NewGame => "dialog new-game-dialog",
                    Dialog::Settings(_) => "dialog wide",
                    Dialog::Words => "dialog words-dialog",
                    Dialog::FindGames => "dialog find-dialog",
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
                    Dialog::NewGame => rsx! { super::new_game::NewGameDialog {} },
                    Dialog::OpenGcg => rsx! { OpenGcgDialog {} },
                    Dialog::About => rsx! { AboutDialog {} },
                    Dialog::Guide => rsx! { super::guide::GuideDialog {} },
                    Dialog::Share => rsx! { ShareDialog {} },
                    Dialog::BlankPicker | Dialog::LetterPicker => rsx! { BlankPickerDialog {} },
                    Dialog::Shortcuts => rsx! { ShortcutsDialog {} },
                    Dialog::Words => rsx! { crate::words::WordsDialog {} },
                    Dialog::FindGames => rsx! { crate::find_games::FindGamesDialog {} },
                    Dialog::FollowWoogles => rsx! { crate::live::FollowWooglesDialog {} },
                    Dialog::Contribute => rsx! { crate::contribute::ContributeDialog {} },
                    Dialog::Settings(section) => rsx! { super::settings::SettingsDialog { section } },
                    Dialog::Positions(ref positions) => rsx! { PositionsDialog { positions: positions.clone() } },
                    Dialog::Phony(ref phony) => rsx! { PhonyDialog { phony: (**phony).clone() } },
                    Dialog::CloseTab(id, ref name) => rsx! { CloseTabDialog { id, name: name.clone() } },
                    Dialog::LostTurnCuts { index, cuts } => rsx! { LostTurnCutsDialog { index, cuts } },
                    Dialog::StopPlaying => rsx! { StopPlayingDialog {} },
                    Dialog::StopFollowing(tab) => rsx! { StopFollowingDialog { tab } },
                    Dialog::AnalyzeFolder(ref choice) => rsx! { AnalyzeFolderDialog { choice: choice.clone() } },
                }
            }
        }
    }
}

/// Settings ▸ Reset: which of its data to put back as it came, each
/// ticked, then Reset, which asks once more.
#[component]
pub fn ResetView() -> Element {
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
        p { {tr!("Restore to defaults:")} }
        div { class: "reset-rows",
            {row(tr!("Settings"), tr!("Every setting restored to default, including the layout, colors, and shortcuts."), picked.settings, |choice, on| choice.settings = on)}
            {row(tr!("Games and tabs"), tr!("Close every game and tab, leaving a new game. Games saved to files stay."), picked.games, |choice, on| choice.games = on)}
            {row(tr!("Analyses"), tr!("Forget the analyses kept for turns, and the reports of games not saved to a file. Reports beside GCG files stay."), picked.analyses, |choice, on| choice.analyses = on)}
            if !web {
                {row(tr!("Downloaded lexica"), tr!("Remove downloaded lexica and the tables built for them. Lexica that came with MAGPIE stay."), picked.downloads, |choice, on| choice.downloads = on)}
            }
        }
        if *sure.read() {
            p { class: "notice", {tr!("This can't be undone. Reset what is selected?")} }
        }
        div { class: "actions pane-actions",
            if *sure.read() {
                button { onclick: move |_| sure.set(false), {tr!("Cancel")} }
            }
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
                if *sure.read() { {trc!("verb", "Reset")} } else { {tr!("Reset…")} }
            }
        }
    }
}

/// Analyze game(s)…: GCG files or a folder of them, dropped, chosen or typed
/// (or the games open in tabs, chosen already: Analyze all games in
/// every tab…), then whose moves: both players of each game, or players picked by name, one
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
    let picked = player.read().clone();
    let looked = !current.folder.is_empty();
    let open_tabs = !current.tabs.is_empty();
    rsx! {
        h2 { {tr!("Analyze games")} }
        if open_tabs {
            p { {tr!("The game in each tab is analyzed in turn, several of them with a summary tab. A game that was already analyzed with these settings isn't analyzed again.")} }
        } else {
            p { {tr!("Each game opens in a tab, several games open under a summary tab, and a game report is saved next to its GCG. A game that was already analyzed with these settings isn't analyzed again.")} }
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
                    "aria-label": tr!("GCG files"),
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
                    if *dragging.read() { {tr!("Drop to select them")} } else { {tr!("Drop GCG files or a folder here")} }
                }
                span { class: "muted small", {tr!("or click to choose games")} }
            }
            // i18n: between two ways of choosing games, as a divider.
            div { class: "or-rule muted small", span {} {tr!("or")} span {} }
            div { class: "folder-path",
                input {
                    r#type: "text",
                    placeholder: tr!("A folder's or a GCG file's path"),
                    "aria-label": tr!("Folder or GCG file"),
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
                    {tr!("Choose a folder…")}
                }
            }
        }
        if open_tabs {
            p { class: "muted small",
                {current.tabs.iter().map(|(_, name)| name.clone()).collect::<Vec<_>>().join(" · ")}
            }
        } else if looked && count == 0 {
            p { class: "muted", {tr!("No GCG files there.")} }
        } else if count == 1 {
            p { class: "muted small", "{crate::folder_run::file_name(&current.files[0])}" }
        }
        if count > 0 {
            fieldset { class: "folder-players",
                legend { {trn!("Select the moves to analyze in {n} game", "Select the moves to analyze in {n} games", count)} }
                p { class: "muted small", {tr!("Tick one player or several: a game between two of them has both analyzed, and a game with none of them is skipped.")} }
                label {
                    input {
                        r#type: "checkbox",
                        checked: picked.is_empty(),
                        onchange: move |_| player.set(Vec::new()),
                    }
                    {tr!("Both players of each game")}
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
                        span { class: "muted", " · {crate::i18n::count(played as u64)}" }
                    }
                }
            }
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), {tr!("Cancel")} }
            button {
                class: "primary",
                disabled: count == 0,
                onclick: move |_| {
                    let picked = player.read().clone();
                    let choice = found.read().clone();
                    dialog.set(None);
                    state.start_folder_run(choice, picked);
                },
                // i18n: a button: analyze the games chosen.
                {trc!("verb", "Analyze")}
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
        // i18n: {name} is the game tab's name.
        h2 { {tr!("Close {name}?", name)} }
        p { {tr!("This game has changes that aren't saved to a file. They are lost when its tab closes.")} }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), {tr!("Keep it")} }
            if live {
                button {
                    onclick: move |_| {
                        dialog.set(None);
                        state.save_gcg();
                    },
                    {tr!("Save…")}
                }
            }
            button {
                class: "primary",
                onclick: move |_| {
                    dialog.set(None);
                    state.close_tab(id, true);
                },
                {tr!("Close without saving")}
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
    // The play challenged, by its move.
    let play = state
        .record
        .read()
        .as_ref()
        .and_then(|record| {
            record
                .events()
                .get(index)
                .map(|event| state.notation().move_text(&event.description))
        })
        .unwrap_or_else(|| tr!("the play").into());
    rsx! {
        // i18n: {play} is the move challenged, as "8D QUIZ" (or "the play").
        h2 { {tr!("Delete the moves after {play}?", play)} }
        p {
            {trn!("The challenger's lost turn is a pass right after {play}, so the move after it is deleted. This can't be undone, except by reopening the saved file.", "The challenger's lost turn is a pass right after {play}, so the {n} moves after it are deleted. This can't be undone, except by reopening the saved file.", cuts, play)}
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), {tr!("Cancel")} }
            button {
                class: "primary",
                onclick: move |_| {
                    dialog.set(None);
                    state.set_lost_turn_confirmed(index, true, true);
                },
                {tr!("Delete them and mark the lost turn")}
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
        h2 { {tr!("Stop playing MAGPIE?")} }
        p {
            {tr!("If you stop playing MAGPIE, you can analyze the game, edit it, or add new events, with MAGPIE's racks shown. However, you won't be able to resume the game.")}
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), {tr!("Cancel")} }
            button {
                class: "primary",
                onclick: move |_| {
                    dialog.set(None);
                    state.stop_playing();
                },
                {tr!("Stop playing")}
            }
        }
    }
}

/// No longer following the contribution, by the Live chip's × or by closing
/// its tab (`tab`): contributing goes on without the board unless it is
/// stopped too.
#[component]
fn StopFollowingDialog(tab: Option<crate::game_tabs::TabId>) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let stop = move |contributing_too: bool| {
        dialog.set(None);
        state.stop_following();
        if contributing_too {
            state.stop_contributing();
        }
        if let Some(tab) = tab {
            state.close_tab(tab, false);
        }
    };
    rsx! {
        h2 { {tr!("Stop following the contribution?")} }
        p {
            {tr!("MAGPIE is contributing to birdtest, and goes on doing so when the board no longer follows its games.")}
        }
        // i18n: Game ▸ Contribute… is the menu's command.
        p { class: "muted", {tr!("You can start or stop contributing at any time in Game ▸ Contribute….")} }
        div { class: "actions stacked",
            button { onclick: move |_| dialog.set(None), {tr!("Cancel (keep following and contributing)")} }
            button {
                onclick: {
                    let mut stop = stop;
                    move |_| stop(true)
                },
                {tr!("Stop following and stop contributing")}
            }
            button {
                class: "primary",
                onclick: {
                    let mut stop = stop;
                    move |_| stop(false)
                },
                {tr!("Stop following and continue contributing")}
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
        h2 { {tr!("Choose a position")} }
        p { class: "muted small", {trn!("{n} position, one a line.", "{n} positions, one a line.", positions.len())} }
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
                        span { class: "strong", {tr!("Position {number}", number = index + 1)} }
                        span { class: "muted small mono", "{crate::editor::cgp_summary(&cgp)}" }
                    }
                }
            }
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), {tr!("Cancel")} }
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
        // i18n: the last of several words, as "QI, ZA and XU": {words} is the others, joined by ", ".
        [first @ .., last] => tr!("{words} and {last}", words = first.join(", "), last),
        [] => String::new(),
    };
    // i18n: {words} is one word or several ("QI, ZA and XU"); {lexicon} as CSW24.
    let heading = trn!(
        "{words} is not in {lexicon}",
        "{words} are not in {lexicon}",
        phony.words.len(),
        words,
        lexicon
    );
    let listing = phony.listing.is_some();
    let (stayed_title, off_title) = if listing {
        (
            tr!("This play stayed on the board"),
            tr!("List the play as challenged off: it acts as a pass, except the opponent knows the played tiles"),
        )
    } else {
        (
            tr!("This play stayed on the board"),
            tr!("Commit the play, then take it back as challenged off: the player keeps the tiles and loses their turn"),
        )
    };
    let stayed = phony.clone();
    let off = phony.clone();
    rsx! {
        h2 { "{heading}" }
        p { {tr!("Was it challenged off, or did it stay on the board?")} }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), {tr!("Cancel")} }
            button {
                title: stayed_title,
                onclick: move |_| {
                    dialog.set(None);
                    state.decide_phony(stayed.clone(), false);
                },
                {tr!("It stayed")}
            }
            button {
                class: "primary",
                title: off_title,
                onclick: move |_| {
                    dialog.set(None);
                    state.decide_phony(off.clone(), true);
                },
                {tr!("Challenged off")}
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
                    // i18n: {name} is a file's name; {error} the system's reason, as it gives it.
                    failed.push(tr!("Couldn't read {name}: {error}", name, error = message));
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
        h2 { if state.game_tabs.read().dialog_new_tab { {tr!("Open a game in a new tab")} } else { {tr!("Open a game")} } }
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
                "aria-label": tr!("GCG files"),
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
                if *dragging.read() { {tr!("Drop to open the games")} } else { {tr!("Drop GCG files here")} }
            }
            span { class: "muted small", {tr!("or click to choose them: each game after the first opens in a new tab")} }
        }
        div { class: "or-rule muted small", span {} {tr!("or")} span {} }
        textarea {
            class: "open-text",
            rows: "{typed_lines}",
            placeholder: tr!("A link, a game id, or a pasted GCG or CGP"),
            "aria-label": tr!("A link, a game id, or GCG or CGP text"),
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
        button {
            r#type: "button",
            class: "link open-find",
            // The tab chosen for this window's game goes for that one's.
            onclick: move |_| dialog.set(Some(Dialog::FindGames)),
            {tr!("Find a game on cross-tables…")}
        }
        if let Some(error) = error.as_ref() {
            p { class: "error", role: "alert", "{error}" }
        } else if busy {
            p { class: "muted small", role: "status", {tr!("Opening…")} }
        }
        div { class: "actions",
            button { onclick: move |_| dialog.set(None), {tr!("Cancel")} }
            button {
                class: "primary",
                disabled: text.read().trim().is_empty() || busy,
                onclick: move |_| open_text(),
                {trc!("verb", "Open")}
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
                status.set(tr!("Couldn't copy: select the text and copy it.").into());
            }
        });
    };
    let copied_now = *copied.read();
    let label = move |what: &'static str, text: &'static str| {
        if copied_now == Some(what) {
            tr!("Copied ✓")
        } else {
            text
        }
    };
    // What the link opens.
    let about = {
        let record = state.record.read();
        let cursor = *state.cursor.read();
        match (record.as_ref(), *kind.read()) {
            // i18n: {first} and {second} are the players' names.
            (Some(record), ShareKind::Game) => trn!(
                "{first} vs {second}, {n} move. Opens anywhere, without an account.",
                "{first} vs {second}, {n} moves. Opens anywhere, without an account.",
                record.event_count(),
                first = record.players[0],
                second = record.players[1]
            ),
            (Some(record), _) => {
                let on_turn = state
                    .position()
                    .map_or(0, |position| position.on_turn.min(1));
                let rack = state.rack.read().clone();
                let turn = cursor + 1;
                let player = &record.players[on_turn];
                if rack.is_empty() {
                    // i18n: {player} is the name of the player to move.
                    tr!(
                        "Turn {turn}, {player} to move. Opens anywhere, without an account.",
                        turn,
                        player
                    )
                } else {
                    // i18n: {player} is the name of the player to move; {rack} their tiles, as AEINRST.
                    tr!(
                        "Turn {turn}, {player} to move with {rack}. Opens anywhere, without an account.",
                        turn,
                        player,
                        rack
                    )
                }
            }
            (None, _) => tr!("Opens anywhere, without an account.").to_string(),
        }
    };
    let shown_link = link.read().clone();
    rsx! {
        h2 { {trc!("verb", "Share")} }
        if can_share {
            div { class: "segmented", role: "radiogroup", "aria-label": tr!("What to share"),
                for (choice, label) in [(ShareKind::Position, tr!("This position")), (ShareKind::Game, tr!("Whole game"))] {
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
                    "aria-label": tr!("Share link"),
                    placeholder: if *making.read() { tr!("Making the link…") } else { "" },
                    value: "{shown_link}",
                    onfocus: move |_| {
                        document::eval("document.activeElement?.select?.()");
                    },
                }
                button {
                    class: "primary",
                    disabled: shown_link.is_empty(),
                    onclick: move |_| copy(link.read().clone(), "Link"),
                    {label("Link", tr!("Copy link"))}
                }
            }
            p { class: "muted small", "{about}" }
        } else {
            p { class: "muted small", {tr!("Share links work for English lexica only.")} }
        }
        div { class: "share-formats",
            // i18n: before the buttons CGP and GCG: copy the position or game as that text.
            span { class: "muted small", {tr!("Copy as")} }
            button {
                title: tr!("The position as CGP text"),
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
                title: tr!("The whole game as GCG text"),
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
                {tr!("Save GCG…")}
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
                    "aria-label": tr!("Link to open"),
                    // i18n: the shape of a share link; only "or" is words.
                    placeholder: tr!("https://…?xsp=… or ?xsg=…"),
                    value: "{pasted}",
                    onmounted: move |element| async move {
                        let _ = element.data().set_focus(true).await;
                    },
                    oninput: move |event| pasted.set(event.value()),
                }
                button { r#type: "submit", disabled: busy || pasted.read().trim().is_empty(), {trc!("verb", "Open")} }
            }
        }
        div { class: "actions",
            if !*opening.read() {
                button { class: "link share-open", onclick: move |_| opening.set(true), {tr!("Open a link…")} }
            }
            button { class: "primary", onclick: move |_| dialog.set(None), {tr!("Done")} }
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
        h2 { {tr!("Keyboard shortcuts")} }
        p { class: "muted small",
            if crate::platform::MAC {
                {tr!("Click a key to add another key to the shortcut: press it, with ⌘, ⌃ or ⌥ (or a function key alone); Delete for none, Escape to keep the current key.")}
            } else {
                {tr!("Click a key to add another key to the shortcut: press it, with Ctrl or Alt (or a function key alone); Backspace for none, Escape to keep the current key.")}
            }
        }
        table { class: "shortcuts",
            tbody {
                for binding in crate::shortcuts::BINDINGS.iter().copied().filter(|binding| binding.action != "quit" || !crate::platform::WEB) {
                    {
                        let key = current.shortcut_key(binding.action);
                        // i18n: in place of a shortcut's key, when it has none.
                        let shown = key.as_deref().map(crate::shortcuts::display_key).unwrap_or_else(|| trc!("shortcut key", "none").to_string());
                        let clashes: Vec<String> = current
                            .shortcut_clashes(binding.action)
                            .into_iter()
                            .map(|about| crate::shortcuts::keys_in_text(crate::i18n::text(about)))
                            .collect();
                        let chosen = current.shortcuts.contains_key(binding.action);
                        let is_choosing = *choosing.read() == Some(binding.action);
                        rsx! {
                            tr { key: "{binding.action}",
                                td {
                                    button {
                                        r#type: "button",
                                        class: if is_choosing { "shortcut-key mono choosing" } else if chosen { "shortcut-key mono chosen" } else { "shortcut-key mono" },
                                        title: tr!("Click, then press the key this shortcut should have"),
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
                                        if is_choosing { {tr!("Press a key…")} } else { "{shown}" }
                                    }
                                }
                                td {
                                    {crate::shortcuts::keys_in_text(crate::i18n::text(binding.about))}
                                    if !clashes.is_empty() {
                                        // i18n: {shortcuts} lists what the other shortcuts with this key do, joined by ", ".
                                        span { class: "shortcut-clash small", " " {tr!("Same key as: {shortcuts}", shortcuts = clashes.join(", "))} }
                                    }
                                }
                                td {
                                    if chosen {
                                        button {
                                            r#type: "button",
                                            class: "link small",
                                            // i18n: {key} is the shortcut's first key, as Ctrl+S.
                                            title: tr!("Back to {key}", key = crate::shortcuts::normalize_key(binding.default_key()).as_deref().map_or_else(String::new, crate::shortcuts::display_key)),
                                            onclick: move |_| {
                                                settings.write().shortcuts.remove(binding.action);
                                            },
                                            // i18n: a button: give the shortcut its first key again.
                                            {trc!("shortcut key", "Default")}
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
                        td { colspan: "2", {crate::shortcuts::keys_in_text(crate::i18n::text(action))} }
                    }
                }
            }
        }
        div { class: "actions",
            button {
                r#type: "button",
                disabled: !customized,
                title: tr!("Every shortcut back to its first key"),
                onclick: move |_| settings.write().shortcuts.clear(),
                {tr!("Default keys")}
            }
            button { class: "primary", onclick: move |_| dialog.set(None), {trc!("verb", "Close")} }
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
                // i18n: {version} is MAGPIE's version number, as 0.9.2.
                {tr!("Version {version}.", version)}
                " "
            }
            {tr!("Free software under the GNU GPL, version 3.")}
        }
        ul { class: "about-links",
            li {
                a { href: "{REPO_URL}", target: "_blank", rel: "noopener", {tr!("MAGPIE on GitHub")} }
            }
        }
        div { class: "actions",
            button { class: "primary", onclick: move |_| dialog.set(None), {trc!("verb", "Close")} }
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
            // i18n: the blank tile, as a heading.
            trc!("tile", "Blank"),
            tr!("Choose the letter it stands for."),
            "rack-tile blank",
        )
    } else {
        (
            tr!("Letter"),
            tr!("Choose the letter to put on the board: the rack's tile, or its blank when it has none."),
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
                {tr!("Cancel")}
            }
        }
    }
}
