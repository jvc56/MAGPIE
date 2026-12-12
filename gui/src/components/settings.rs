//! The settings: every one in the Settings window, a section at a time, and
//! the ones most used under an analysis tab's results, with More opening
//! the window at the tab's section. gui/SETTINGS.md lists every MAGPIE
//! setting and where the GUI has it.

use crate::appearance::{BlankMark, ColorSlot, TileStyle, UnseenFont};
use crate::output_format::OutputFile;
use crate::review::AutoAnalyze;
use crate::state::{
    AppState, Dialog, RlamcLevel, Settings, SettingsSection, Tab, Theme, TileOwner,
    COLUMN_SPACINGS, DEFAULT_COLUMN_SPACING, PANEL_TEXT_SIZES, RACK_SIZES, RLAMC_LEVELS,
    TILE_TEXT_SIZES, UNSEEN_TEXT_SIZES,
};
use crate::tabs::EngineTab;
use dioxus::prelude::*;

/// A number setting on one row: "Label: [input]".
#[component]
fn NumberSetting(
    label: String,
    value: f64,
    min: f64,
    max: f64,
    #[props(default = 1.0)] step: f64,
    #[props(default)] title: String,
    onchange: EventHandler<f64>,
) -> Element {
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", title: "{title}", "{label}:" }
            input {
                title: "{title}",
                r#type: "number",
                min: "{min}",
                max: "{max}",
                step: "{step}",
                value: "{value}",
                oninput: move |event| {
                    if let Ok(number) = event.value().trim().parse::<f64>() {
                        if number.is_finite() {
                            onchange.call(number.clamp(min, max));
                        }
                    }
                },
            }
        }
    }
}

/// A file or folder's path, typed or chosen.
#[component]
fn PathSetting(
    label: String,
    value: String,
    #[props(default)] folder: bool,
    #[props(default)] extensions: Vec<&'static str>,
    #[props(default)] title: String,
    onchange: EventHandler<String>,
) -> Element {
    rsx! {
        div { class: "setting-row path-setting",
            span { class: "setting-label", title: "{title}", "{label}:" }
            span { class: "path-controls",
                input {
                    r#type: "text",
                    class: "path-input",
                    title: "{title}",
                    "aria-label": "{label}",
                    value: "{value}",
                    spellcheck: "false",
                    onchange: move |event| onchange.call(event.value().trim().to_string()),
                }
                button {
                    r#type: "button",
                    onclick: move |_| {
                        let extensions = extensions.clone();
                        async move {
                            if let Some(path) = crate::platform::annotate::pick_path(folder, &extensions).await {
                                onchange.call(path);
                            }
                        }
                    },
                    "Choose…"
                }
            }
        }
    }
}

/// Annotation mode's settings, and its watch.
#[component]
fn AnnotationSettingsView() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let current = settings.read().annotation.clone();
    let status = state.annotation.read().clone();
    let files: Vec<OutputFile> = OutputFile::ALL
        .into_iter()
        .filter(|file| {
            current.australian || !matches!(file, OutputFile::P1Score | OutputFile::P2Score)
        })
        .collect();
    rsx! {
        div { class: "annotation-watch",
            button {
                class: "toggle-switch",
                r#type: "button",
                role: "switch",
                "aria-checked": current.on,
                title: "While on, the game open in the app is written out, as WatchGCG writes it, each time it changes",
                onclick: move |_| {
                    let on = settings.read().annotation.on;
                    settings.write().annotation.on = !on;
                },
                "Annotation mode"
                span { class: "switch-track", "aria-hidden": "true",
                    span { class: "switch-knob" }
                }
            }
            span {
                class: if status.failed { "annotation-status failed" } else { "annotation-status muted small" },
                role: "status",
                "{status.message}"
            }
        }
        p { class: "grid-note muted",
            "The game open in the app is the one written: its GCG goes to game.gcg in the output folder, beside the files below."
        }
        PathSetting {
            label: "Definitions",
            title: "WatchGCG's definitions CSV (WORD,\"definition\" lines); its name gives autosim's lexicon (NWL23defs.csv: NWL23)",
            value: current.definitions.clone(),
            extensions: vec!["csv", "txt"],
            onchange: move |path| settings.write().annotation.definitions = path,
        }
        PathSetting {
            label: "Output folder",
            title: "Where the game's GCG and the files below go, unless a path is absolute; the app's own annotation folder when empty",
            value: current.folder.clone(),
            folder: true,
            onchange: move |path| settings.write().annotation.folder = path,
        }
        label { class: "setting-row",
            span { class: "setting-label", "Score layout:" }
            select {
                title: "One file with both scores, or a file for each player's score",
                onchange: move |event| settings.write().annotation.australian = event.value() == "two",
                option { value: "one", selected: !current.australian, "Single file" }
                option { value: "two", selected: current.australian, "Two files" }
            }
        }
        h4 { class: "settings-subhead", "Files" }
        p { class: "grid-note muted",
            "Each file's name, and the format it is written in: fields in braces, {{p1:03}} padding with zeros to three characters, \\n a new line. The formats at first write what WatchGCG writes; empty a format to go back to it. Leave a name empty to write no such file."
        }
        for file in files {
            div { class: "setting-row output-file", key: "{file.key()}",
                span { class: "setting-label", title: "{file.about()}", "{file.label()}:" }
                span { class: "output-file-controls",
                    input {
                        r#type: "text",
                        class: "path-input output-name",
                        "aria-label": "{file.label()} file",
                        title: "{file.about()}",
                        spellcheck: "false",
                        value: "{file.name(&current)}",
                        onchange: move |event| *file.name_mut(&mut settings.write().annotation) = event.value().trim().to_string(),
                    }
                    input {
                        r#type: "text",
                        class: "mono output-format",
                        "aria-label": "{file.label()} format",
                        title: "Fields: {file.fields()}",
                        spellcheck: "false",
                        value: "{file.format(&current)}",
                        onchange: move |event| file.set_format(&mut settings.write().annotation, &event.value()),
                    }
                }
            }
        }
        h4 { class: "settings-subhead", "Board image" }
        PathSetting {
            label: "Picture folder",
            title: "A folder with board.jpg and a picture of each tile (A.png, B.png, …, a blank as its letter); the image is saved beside the GCG, named for the last play. None when empty.",
            value: current.image_folder.clone(),
            folder: true,
            onchange: move |path| settings.write().annotation.image_folder = path,
        }
        if !current.image_folder.is_empty() {
            NumberSetting {
                label: "First tile's x",
                value: current.tile_start_x as f64,
                min: -10000.0,
                max: 10000.0,
                onchange: move |x: f64| settings.write().annotation.tile_start_x = x as i64,
            }
            NumberSetting {
                label: "First tile's y",
                value: current.tile_start_y as f64,
                min: -10000.0,
                max: 10000.0,
                onchange: move |y: f64| settings.write().annotation.tile_start_y = y as i64,
            }
            NumberSetting {
                label: "Tile spacing",
                value: current.tile_spacing as f64,
                min: 0.0,
                max: 10000.0,
                onchange: move |spacing: f64| settings.write().annotation.tile_spacing = spacing as i64,
            }
            NumberSetting {
                label: "Board scale",
                value: current.board_scale,
                min: 0.01,
                max: 10.0,
                step: 0.05,
                onchange: move |scale| settings.write().annotation.board_scale = scale,
            }
            NumberSetting {
                label: "Tile scale",
                value: current.tile_scale,
                min: 0.01,
                max: 10.0,
                step: 0.05,
                onchange: move |scale| settings.write().annotation.tile_scale = scale,
            }
        }
        h4 { class: "settings-subhead", "While on" }
        CheckSetting {
            label: "Autosim",
            title: "Analyse each new position as WatchGCG's autosim does (gs, or endgame with 7 or fewer tiles unseen) and write it to the analysis file",
            checked: current.autosim,
            onchange: move |on| settings.write().annotation.autosim = on,
        }
    }
}

/// An on-or-off setting on one row.
#[component]
fn CheckSetting(
    label: String,
    checked: bool,
    #[props(default)] title: String,
    onchange: EventHandler<bool>,
) -> Element {
    rsx! {
        label { class: "setting-row check",
            span { class: "setting-label", title: "{title}", "{label}:" }
            input {
                title: "{title}",
                r#type: "checkbox",
                checked,
                onchange: move |event| onchange.call(event.checked()),
            }
        }
    }
}

/// The History tab's settings, under the moves, as an analysis tab's are,
/// with Analyze game's progress while it runs (its button is in the
/// Analysis tab).
#[component]
pub fn HistorySettings() -> Element {
    let state = use_context::<AppState>();
    let playing = state.session().is_some();
    let review = *state.review.read();
    rsx! {
        div { class: "tab-settings",
            div { class: "settings-grid",
                if let Some(progress) = review {
                    button {
                        class: "grid-button",
                        r#type: "button",
                        onclick: move |_| state.stop_review(),
                        "Stop analysis"
                    }
                    span { class: "muted small", role: "status",
                        "Analyzing: {progress.done} of {progress.total} turns"
                    }
                }
                button {
                    class: "grid-button",
                    r#type: "button",
                    disabled: playing,
                    title: if playing { "A game against MAGPIE keeps its seats" } else { "Give each player the other's name; the moves stay where they are" },
                    onclick: move |_| state.swap_player_names(),
                    "Swap names"
                }
            }
        }
    }
}

/// The Settings window: its sections down the left, and the settings of
/// the one chosen beside them.
#[component]
pub fn SettingsDialog(section: SettingsSection) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    rsx! {
        div { class: "settings-window",
            div { class: "settings-head",
                h2 { "Settings" }
                button { r#type: "button", onclick: move |_| dialog.set(None), "Done" }
            }
            div { class: "settings-body",
                nav { class: "settings-nav", "aria-label": "Settings sections",
                    for shown in SettingsSection::ALL
                        .into_iter()
                        .filter(|shown| *shown != SettingsSection::Annotation || crate::platform::ANNOTATION)
                    {
                        button {
                            key: "{shown:?}",
                            r#type: "button",
                            class: if shown == section { "settings-nav-item current" } else { "settings-nav-item" },
                            "aria-current": if shown == section { "page" } else { "false" },
                            onclick: move |_| dialog.set(Some(Dialog::Settings(shown))),
                            "{shown.name()}"
                        }
                    }
                }
                section { class: "settings-pane", "aria-label": "{section.name()}",
                    h3 { "{section.name()}" }
                    p { class: "muted small", "{section.about()}" }
                    div { class: "settings-grid", {section_settings(state, section)} }
                }
            }
        }
    }
}

/// A section's settings.
fn section_settings(state: AppState, section: SettingsSection) -> Element {
    let mut settings = state.settings;
    let current = settings.read().clone();
    match section {
        SettingsSection::Appearance => appearance_settings(state, &current),
        SettingsSection::GameSetup => game_settings(state, &current),
        SettingsSection::LookupTables => lookup_settings(state, &current),
        SettingsSection::MoveGeneration => rsx! {
            {num_plays_setting(settings, &current)}
            {threat_count_setting(settings, &current, None)}
        },
        SettingsSection::Simulation => rsx! {
            {plies_setting(settings, &current)}
            {sim_time_setting(settings, &current)}
            {sim_more_settings(settings, &current)}
        },
        SettingsSection::Rlamc => rlamc_settings(settings, &current),
        SettingsSection::Inference => rsx! {
            {infer_settings(settings, &current)}
            {infer_more_settings(settings, &current)}
        },
        SettingsSection::Endgame => endgame_settings(settings, &current),
        SettingsSection::Solver => rsx! {
            NumberSetting {
                label: "Solver memory share",
                title: "The share of memory the endgame and pre-endgame solvers' transposition table takes, at most 0.5",
                value: current.tt_fraction,
                min: 0.01,
                max: 0.5,
                step: 0.05,
                onchange: move |fraction| settings.write().tt_fraction = fraction,
            }
        },
        SettingsSection::Peg => rsx! {
            {peg_settings(settings, &current)}
            {peg_more_settings(settings, &current)}
        },
        SettingsSection::Analyze => analyze_settings(settings, &current),
        SettingsSection::Annotation => rsx! {
            AnnotationSettingsView {}
        },
        SettingsSection::Session => session_settings(state, &current),
    }
}

/// A color picker for each of `slots`, with a button back to the theme's
/// color (or, for one with none at first, to none).
fn color_rows(mut settings: Signal<Settings>, current: &Settings, slots: &[ColorSlot]) -> Element {
    let light = current.theme == Theme::Light;
    rsx! {
        for slot in slots.iter().copied() {
            {
                let chosen = current.colors.get(slot.key()).cloned();
                let unset = chosen.is_none() && slot.none_by_default();
                rsx! {
                    div { class: "setting-row", key: "{slot.key()}",
                        span { class: "setting-label", title: "{slot.about()}", "{slot.label()}:" }
                        span { class: "color-controls",
                            input {
                                r#type: "color",
                                class: if unset { "unset" } else { "" },
                                "aria-label": "{slot.label()}",
                                title: "{slot.about()}",
                                value: chosen.clone().unwrap_or_else(|| slot.theme_default(light).to_string()),
                                oninput: move |event| {
                                    settings.write().colors.insert(slot.key().to_string(), event.value());
                                },
                            }
                            button {
                                r#type: "button",
                                disabled: chosen.is_none(),
                                title: if slot.none_by_default() { "No border" } else { "Back to the theme's color" },
                                onclick: move |_| {
                                    settings.write().colors.remove(slot.key());
                                },
                                if slot.none_by_default() { "None" } else { "Default" }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// A size in percent, chosen from `sizes`.
fn percent_select(
    label: &'static str,
    title: &'static str,
    sizes: &[u32],
    value: u32,
    mut onchange: impl FnMut(u32) + 'static,
) -> Element {
    let sizes = sizes.to_vec();
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", title: "{title}", "{label}:" }
            select {
                title: "{title}",
                onchange: move |event| {
                    if let Ok(size) = event.value().parse::<u32>() {
                        onchange(size);
                    }
                },
                for size in sizes {
                    option {
                        value: "{size}",
                        selected: size == value,
                        if size == 100 { "100% (normal)" } else { "{size}%" }
                    }
                }
            }
        }
    }
}

fn appearance_settings(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", "Theme:" }
            select {
                onchange: move |event| {
                    settings.write().theme = match event.value().as_str() {
                        "light" => Theme::Light,
                        "system" => Theme::System,
                        _ => Theme::Dark,
                    };
                },
                for (theme, name) in [
                    (Theme::Dark, "Dark"),
                    (Theme::Light, "Light"),
                    (Theme::System, "Follow the system"),
                ]
                {
                    option {
                        value: theme.attribute(),
                        selected: theme == current.theme,
                        "{name}"
                    }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", "Who played each tile:" }
            select {
                onchange: move |event| {
                    let value = event.value();
                    settings.write().tile_owner = TileOwner::ALL
                        .into_iter()
                        .find(|owner| owner.attribute() == value)
                        .unwrap_or_default();
                },
                for owner in TileOwner::ALL {
                    option {
                        value: owner.attribute(),
                        selected: owner == current.tile_owner,
                        "{owner.name()}"
                    }
                }
            }
        }
        CheckSetting {
            label: "Label premium squares (TW, DW, TL, DL)",
            checked: current.premium_labels,
            onchange: move |checked| settings.write().premium_labels = checked,
        }
        CheckSetting {
            label: "Hide upcoming moves",
            title: "Hide the moves after the position shown, and the racks after them",
            checked: current.hide_spoilers,
            onchange: move |checked| {
                settings.write().hide_spoilers = checked;
                // The turn's analysis is kept apart with spoilers hidden.
                let at = *state.cursor.read();
                state.go_to(at);
            },
        }
        h4 { class: "settings-subhead", "Tiles" }
        label { class: "setting-row",
            span { class: "setting-label", "Tiles:" }
            select {
                onchange: move |event| {
                    let value = event.value();
                    settings.write().tile_style = TileStyle::ALL
                        .into_iter()
                        .find(|style| style.attribute() == value)
                        .unwrap_or_default();
                },
                for style in TileStyle::ALL {
                    option {
                        value: style.attribute(),
                        selected: style == current.tile_style,
                        "{style.label()}"
                    }
                }
            }
        }
        div { class: "tile-style-preview", "aria-hidden": "true",
            for letter in ["M", "A", "G", "P", "I", "E"] {
                span { class: "rack-tile", key: "{letter}",
                    span { class: "letter", "{letter}" }
                }
            }
        }
        {color_rows(settings, current, &ColorSlot::TILES)}
        {percent_select(
            "Tile letters' size",
            "The size of the letters on the tiles, on the board and the rack",
            &TILE_TEXT_SIZES,
            current.tile_text_size,
            move |size| settings.write().tile_text_size = size,
        )}
        {percent_select(
            "Rack size",
            "The size of the rack's tiles, the field the rack is typed in, and the buttons beside them",
            &RACK_SIZES,
            current.rack_size,
            move |size| settings.write().rack_size = size,
        )}
        label { class: "setting-row",
            span { class: "setting-label", title: "How a blank's letter shows on the board", "Blanks' letters:" }
            select {
                onchange: move |event| settings.write().blank_lowercase = event.value() == "lower",
                option { value: "lower", selected: current.blank_lowercase, "Lower case (e)" }
                option { value: "upper", selected: !current.blank_lowercase, "Upper case (E)" }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", title: "How a blank on the board is marked, beyond the color of its letter", "Blanks marked:" }
            select {
                onchange: move |event| {
                    let value = event.value();
                    settings.write().blank_mark = BlankMark::ALL
                        .into_iter()
                        .find(|mark| mark.attribute() == value)
                        .unwrap_or_default();
                },
                for mark in BlankMark::ALL {
                    option {
                        value: mark.attribute(),
                        selected: mark == current.blank_mark,
                        "{mark.label()}"
                    }
                }
            }
        }
        h4 { class: "settings-subhead", "Colors" }
        p { class: "grid-note muted",
            "The accent, blue at first, colors outlines, the tab shown, buttons and links; the text on it turns black or white, whichever reads better. Each player's color, blue and green at first, colors their score box (with a wash over it while they are to move), fills their tiles in an endgame line or a threat, and marks Who played each tile."
        }
        {color_rows(settings, current, &ColorSlot::APP)}
        button {
            class: "grid-button",
            r#type: "button",
            disabled: !ColorSlot::ALL.iter().any(|slot| current.colors.contains_key(slot.key())),
            title: "Every color back to the theme's, the tiles' too",
            onclick: move |_| settings.write().colors.clear(),
            "Default colors"
        }
        h4 { class: "settings-subhead", "Text and panels" }
        for (tab, name) in [
            (Tab::History, "History text"),
            (Tab::Engine, "Engine text"),
            (Tab::Analysis, "Analysis text"),
        ]
        {
            label { class: "setting-row", key: "{name}",
                span { class: "setting-label", "{name}:" }
                select {
                    title: "Ctrl+= and Ctrl+− change the size of the tab shown, Ctrl+0 puts it back",
                    onchange: move |event| {
                        if let Ok(size) = event.value().parse::<u32>() {
                            settings.write().set_text_size(tab, size);
                        }
                    },
                    for size in (PANEL_TEXT_SIZES.0..=PANEL_TEXT_SIZES.1).step_by(10) {
                        option {
                            value: "{size}",
                            selected: size == current.text_size(tab),
                            if size == 100 { "100% (normal)" } else { "{size}%" }
                        }
                    }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", "Unseen tiles:" }
            select {
                title: "The size of the unseen tiles' letters",
                onchange: move |event| {
                    if let Ok(size) = event.value().parse::<u32>() {
                        settings.write().unseen_text_size = size;
                    }
                },
                for size in UNSEEN_TEXT_SIZES {
                    option {
                        value: "{size}",
                        selected: size == current.unseen_text_size,
                        if size == 100 { "100% (normal)" } else { "{size}%" }
                    }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", "Unseen tiles' font:" }
            select {
                title: "The typeface of the unseen tiles' letters",
                onchange: move |event| {
                    let value = event.value();
                    settings.write().unseen_font = UnseenFont::ALL
                        .into_iter()
                        .find(|font| font.attribute() == value)
                        .unwrap_or_default();
                },
                for font in UnseenFont::ALL {
                    option {
                        value: font.attribute(),
                        selected: font == current.unseen_font,
                        "{font.label()}"
                    }
                }
            }
        }
        CheckSetting {
            label: "Unseen tiles in bold",
            checked: current.unseen_bold,
            onchange: move |checked| settings.write().unseen_bold = checked,
        }
        label { class: "setting-row",
            span { class: "setting-label", "Column spacing:" }
            select {
                title: "The room between the columns of the Moves, Sim, Infer and PEG tables",
                onchange: move |event| {
                    if let Ok(spacing) = event.value().parse::<u32>() {
                        settings.write().column_spacing = spacing;
                    }
                },
                for spacing in COLUMN_SPACINGS {
                    option {
                        value: "{spacing}",
                        selected: spacing == current.column_spacing,
                        if spacing == DEFAULT_COLUMN_SPACING { "{spacing} px (normal)" } else { "{spacing} px" }
                    }
                }
            }
        }
        button {
            class: "grid-button",
            r#type: "button",
            title: "The panels back where they were at first, at their first sizes",
            onclick: move |_| settings.write().layout = crate::layout::Layout::default(),
            "Reset layout"
        }
    }
}

fn game_settings(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    let lexica = state.lexica.read().clone();
    let same_names = crate::state::same_player_names(&current.players[0], &current.players[1]);
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", "Lexicon for new games:" }
            select {
                value: "{current.lexicon}",
                onchange: move |event| settings.write().lexicon = event.value(),
                crate::components::lexicons::LexiconOptions {
                    lexica: lexica.iter().map(|lexicon| lexicon.name.clone()).collect::<Vec<_>>(),
                    selected: current.lexicon.clone(),
                }
            }
        }
        for seat in 0..2 {
            label { key: "{seat}", class: "setting-row",
                span { class: "setting-label", "Player {seat + 1}:" }
                input {
                    value: "{current.players[seat]}",
                    "aria-invalid": same_names,
                    oninput: move |event| settings.write().players[seat] = event.value(),
                }
            }
        }
        if same_names {
            p { class: "grid-note error", role: "alert", "The players need different names." }
        }
        label { class: "setting-row",
            span { class: "setting-label", title: "Double challenge (NWL's): a play that stands costs the challenger a turn. Single (CSW's): it earns the play the challenge bonus.", "Challenge rule:" }
            crate::components::dialogs::ChallengeRuleSelect { lexicon: current.lexicon.clone() }
        }
        NumberSetting {
            label: "Challenge bonus",
            title: "The points a play challenged unsuccessfully gets: the + beside Commit, and the chip on a play in the history; 0 turns the chip off. Double challenge gives none: the challenger loses a turn instead.",
            value: current.challenge_bonus as f64,
            min: 0.0,
            max: 100.0,
            onchange: move |points: f64| settings.write().challenge_bonus = points as u32,
        }
    }
}

fn lookup_settings(state: AppState, current: &Settings) -> Element {
    rsx! {
        if !crate::platform::WEB {
            CheckSetting {
                label: "Use rack info tables",
                title: "Faster analysis, for about 1.9 GB of disk and memory per lexicon. Build them in Lexicons.",
                checked: current.rack_info_table,
                onchange: move |checked| state.set_rack_info_table(checked),
            }
            CheckSetting {
                label: "Use opening books",
                title: "A sim of a game's first move shows results simulated ahead of time. Download them in Lexicons (CSW24, about 1.3 GB).",
                checked: current.opening_book,
                onchange: move |checked| state.set_opening_book(checked),
            }
        }
        if crate::platform::WEB {
            CheckSetting {
                label: "Use word maps",
                title: "Faster move generation in English lexica. Each is built in this browser and kept in its storage, about 180 MB. Build them in Lexicons.",
                checked: current.web_wordmaps,
                onchange: move |checked| state.set_web_wordmaps(checked),
            }
        }
    }
}

fn analyze_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", "On going to a turn with no analysis:" }
            select {
                onchange: move |event| {
                    settings.write().auto_analyze = match event.value().as_str() {
                        "generate" => AutoAnalyze::Generate,
                        "search" => AutoAnalyze::Search,
                        _ => AutoAnalyze::Off,
                    };
                },
                for (mode, value, name) in [
                    (AutoAnalyze::Off, "off", "Do nothing"),
                    (AutoAnalyze::Generate, "generate", "Generate moves"),
                    (AutoAnalyze::Search, "search", "Simulate, or solve the endgame"),
                ]
                {
                    option { value, selected: mode == current.auto_analyze, "{name}" }
                }
            }
        }
        NumberSetting {
            label: "Analyze game: seconds per sim",
            value: current.review_seconds as f64,
            min: 1.0,
            max: 3600.0,
            onchange: move |seconds: f64| settings.write().review_seconds = seconds as u64,
        }
    }
}

fn session_settings(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    let pause_when_hidden = state.pause_when_hidden();
    let automatic = crate::platform::engine_config().budget.threads;
    let cores = std::thread::available_parallelism()
        .map_or(automatic, |cores| cores.get() as u32)
        .max(automatic)
        .max(current.threads);
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", "Threads:" }
            select {
                title: "How many threads the engine's sims, inferences and solvers use. More is faster, and leaves less of the computer for other programs.",
                onchange: move |event| {
                    if let Ok(threads) = event.value().parse::<u32>() {
                        state.set_threads(threads);
                    }
                },
                option { value: "0", selected: current.threads == 0, "Automatic ({automatic})" }
                for threads in 1..=cores {
                    option {
                        value: "{threads}",
                        selected: current.threads == threads,
                        "{threads}"
                    }
                }
            }
        }
        if crate::platform::WEB {
            CheckSetting {
                label: "Pause analysis while this tab is hidden",
                checked: pause_when_hidden,
                onchange: move |checked| settings.write().pause_when_hidden = Some(checked),
            }
        } else {
            CheckSetting {
                label: "Check for a new version at startup",
                checked: current.check_updates,
                onchange: move |checked| settings.write().check_updates = checked,
            }
        }
    }
}

/// An analysis tab's settings, under its results, as chips: each number
/// its value and unit ("5 plies"), a click editing it in place; each
/// on-or-off setting a pill, filled when on; More opens the Settings
/// window at the tab's section.
#[component]
pub fn TabSettings(tab: EngineTab) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut settings = state.settings;
    let current = settings.read().clone();
    let endgame = state.bag_tiles() == Some(0);
    let section = match tab {
        EngineTab::Moves | EngineTab::Threats => SettingsSection::MoveGeneration,
        EngineTab::Sim => SettingsSection::Simulation,
        EngineTab::Infer => SettingsSection::Inference,
        EngineTab::Solve if endgame => SettingsSection::Endgame,
        EngineTab::Solve => SettingsSection::Peg,
    };
    let chips = match tab {
        EngineTab::Moves => rsx! {
            {plays_chip(settings, &current)}
        },
        EngineTab::Sim => rsx! {
            ValueChip {
                name: "Plies",
                title: "Sim plies: the turns each rollout plays after the play",
                value: current.plies as f64,
                unit: ("ply", "plies"),
                min: 1.0,
                max: 10.0,
                onset: move |plies: f64| settings.write().plies = plies as u32,
            }
            {plays_chip(settings, &current)}
            ValueChip {
                name: "Time limit",
                title: "The sim's time limit, in seconds; 0: no limit",
                value: current.sim_seconds as f64,
                unit: ("s limit", "s limit"),
                zero: ("No", "limit"),
                min: 0.0,
                max: 86400.0,
                onset: move |seconds: f64| settings.write().sim_seconds = seconds as u64,
            }
            PillToggle {
                label: "RLAMC",
                on: current.sim_rlamc,
                title: "Recursive LAMC: the plays in the sim's rollouts are chosen by small searches of their own, not by static equity. Slower, and stronger late in the game. Its settings are in Settings ▸ RLAMC.",
                onclick: move |_| {
                    let on = settings.read().sim_rlamc;
                    settings.write().sim_rlamc = !on;
                },
            }
            crate::heat_map::HeatMapChips {}
            ValueChip {
                name: "Plies shown",
                title: "How many of the sim's plies the table shows, two columns each, the mean score (P1S) and bingo chance (P1B) of whoever moves then; 0: none",
                value: current.show_plies as f64,
                unit: ("ply shown", "plies shown"),
                zero: ("No", "plies shown"),
                min: 0.0,
                max: 10.0,
                onset: move |plies: f64| settings.write().show_plies = plies as u32,
            }
            OpponentRackChip {}
        },
        EngineTab::Threats => rsx! {
            ValueChip {
                name: "Threats shown",
                title: "How many of the opponent's highest-scoring plays the Threats tab lists",
                value: current.threat_count as f64,
                unit: ("threat", "threats"),
                min: 1.0,
                max: 300.0,
                onset: move |count: f64| {
                    settings.write().threat_count = count as u32;
                    state.find_threats();
                },
            }
        },
        EngineTab::Infer => rsx! {
            ValueChip {
                name: "Equity margin",
                title: "The most equity the play may have given up to the best, with each rack inferred",
                value: current.infer_margin,
                unit: ("point margin", "points margin"),
                min: 0.0,
                max: 100.0,
                step: 0.5,
                onset: move |margin: f64| settings.write().infer_margin = margin,
            }
        },
        EngineTab::Solve if endgame => rsx! {
            ValueChip {
                name: "Depth",
                title: "How many moves deep the endgame search goes",
                value: current.endgame_plies as f64,
                unit: ("move deep", "moves deep"),
                min: 1.0,
                max: 25.0,
                onset: move |plies: f64| settings.write().endgame_plies = plies as u32,
            }
            ValueChip {
                name: "Lines shown",
                title: "How many of the best lines the solve finds and lists",
                value: current.endgame_lines as f64,
                unit: ("line", "lines"),
                min: 1.0,
                max: 10.0,
                onset: move |lines: f64| settings.write().endgame_lines = lines as u32,
            }
            ValueChip {
                name: "Time limit",
                title: "The solve's time limit, in seconds; 0: no limit",
                value: current.endgame_seconds as f64,
                unit: ("s limit", "s limit"),
                zero: ("No", "limit"),
                min: 0.0,
                max: 86400.0,
                onset: move |seconds: f64| settings.write().endgame_seconds = seconds as u64,
            }
        },
        EngineTab::Solve => rsx! {
            ValueChip {
                name: "Time limit",
                title: "The solve's time limit, in seconds; 0: solve completely, which can take many minutes with more than one tile in the bag",
                value: current.peg_seconds as f64,
                unit: ("s limit", "s limit"),
                zero: ("No", "limit"),
                min: 0.0,
                max: 86400.0,
                onset: move |seconds: f64| settings.write().peg_seconds = seconds as u64,
            }
            ValueChip {
                name: "Endgame depth",
                title: "The depth of the endgames a complete solve searches; 0: to the end",
                value: current.peg_plies as f64,
                unit: ("move endgames", "move endgames"),
                zero: ("Full", "endgames"),
                min: 0.0,
                max: 25.0,
                onset: move |plies: f64| settings.write().peg_plies = plies as u32,
            }
            OpponentRackChip {}
        },
    };
    rsx! {
        div { class: "setting-chips", role: "group", "aria-label": "{section.name()} settings",
            {chips}
            button {
                class: "more-settings",
                r#type: "button",
                "aria-haspopup": "dialog",
                title: "Every {section.name()} setting, in the Settings window",
                onclick: move |_| dialog.set(Some(Dialog::Settings(section))),
                "More"
            }
            if tab == EngineTab::Moves {
                button {
                    class: "quiet clear-list",
                    r#type: "button",
                    disabled: state.choices.read().is_empty(),
                    title: "Empty the move list; Generate (Ctrl+G) lists the moves again",
                    onclick: move |_| state.clear_moves(),
                    "Clear list"
                }
            }
        }
    }
}

/// How many plays Moves lists and a sim simulates, as a chip.
fn plays_chip(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        ValueChip {
            name: "Plays",
            title: "How many plays, best by static equity, Moves lists and a sim simulates",
            value: current.num_plays as f64,
            unit: ("play", "plays"),
            min: 1.0,
            max: 1000.0,
            onset: move |count: f64| settings.write().num_plays = count as u32,
        }
    }
}

/// A chip's number: whole, or with its decimals and no trailing zeros.
fn chip_number(value: f64) -> String {
    let text = format!("{value:.2}");
    text.trim_end_matches('0').trim_end_matches('.').to_string()
}

/// A number setting as a chip, its value then its unit ("5 plies", the
/// first unit after 1, the second after any other number, `zero`'s words
/// at 0); a click edits the value in place, kept on Enter or when the field
/// is left (clamped to its range), Escape putting it back.
#[component]
pub fn ValueChip(
    /// The setting's name, for screen readers.
    name: &'static str,
    #[props(default)] title: String,
    value: f64,
    unit: (&'static str, &'static str),
    #[props(default)] zero: Option<(&'static str, &'static str)>,
    min: f64,
    max: f64,
    #[props(default = 1.0)] step: f64,
    onset: EventHandler<f64>,
) -> Element {
    let mut draft = use_signal(|| None::<String>);
    let (shown, words) = match zero {
        Some((shown, words)) if value == 0.0 => (shown.to_string(), words),
        _ if value == 1.0 => (chip_number(value), unit.0),
        _ => (chip_number(value), unit.1),
    };
    let mut commit = move || {
        let Some(typed) = draft.peek().clone() else {
            return;
        };
        draft.set(None);
        if let Ok(number) = typed.trim().parse::<f64>() {
            if number.is_finite() {
                let number = if step >= 1.0 { number.round() } else { number };
                onset.call(number.clamp(min, max));
            }
        }
    };
    let editing = draft.read().clone();
    rsx! {
        if let Some(typed) = editing {
            span { class: "value-chip editing", title: "{title}",
                input {
                    r#type: "number",
                    "aria-label": "{name}",
                    min: "{min}",
                    max: "{max}",
                    step: "{step}",
                    value: "{typed}",
                    onmounted: move |element| async move {
                        let _ = element.data().set_focus(true).await;
                    },
                    oninput: move |event| draft.set(Some(event.value())),
                    onblur: move |_| commit(),
                    onkeydown: move |event| {
                        match event.key() {
                            Key::Enter => {
                                event.prevent_default();
                                commit();
                            }
                            Key::Escape => {
                                event.prevent_default();
                                draft.set(None);
                            }
                            Key::Tab => return,
                            _ => {}
                        }
                        event.stop_propagation();
                    },
                }
                span { class: "chip-unit", "{unit.1}" }
            }
        } else {
            button {
                class: "value-chip",
                r#type: "button",
                title: "{title}",
                "aria-label": "{name}: {shown} {words}",
                onclick: move |_| draft.set(Some(chip_number(value))),
                span { class: "chip-value", "{shown}" }
                span { class: "chip-unit", "{words}" }
            }
        }
    }
}

/// An on-or-off setting as a pill, filled when on.
#[component]
pub fn PillToggle(
    label: &'static str,
    on: bool,
    #[props(default)] title: String,
    onclick: EventHandler<()>,
) -> Element {
    rsx! {
        button {
            class: "pill-toggle",
            r#type: "button",
            role: "switch",
            "aria-checked": on,
            title: "{title}",
            onclick: move |_| onclick.call(()),
            "{label}"
        }
    }
}

/// "Bob known rack:": the opponent's tiles a sim or pre-endgame solve deals them,
/// at first those the record knows from the phonies they took back (the
/// engine's own tracking), typed over to say otherwise, as for a tile
/// seen across the board.
#[component]
fn OpponentRackChip() -> Element {
    let state = use_context::<AppState>();
    let mut draft = use_signal(|| None::<String>);
    let known = state.known_opponent_rack();
    let rack = state.opponent_rack();
    let typed = state.opponent_rack_override().is_some();
    let name = state.opponent_name();
    let shown = draft.read().clone().unwrap_or_else(|| rack.clone());
    let mut commit = move || {
        let Some(typed) = draft.peek().clone() else {
            return;
        };
        draft.set(None);
        state.set_opponent_rack(Some(typed));
    };
    let title = if known.is_empty() {
        format!("Tiles {name} is known to have, which sims and pre-endgame solves deal them: those of phonies taken back, or seen; none known here")
    } else {
        format!("Tiles {name} is known to have, which sims and pre-endgame solves deal them: those of phonies taken back ({known} here), or seen")
    };
    rsx! {
        label {
            class: if typed { "value-chip rack-chip typed" } else { "value-chip rack-chip" },
            title: "{title}",
            span { class: "chip-unit", "{name} known rack:" }
            input {
                r#type: "text",
                "aria-label": "Tiles known on {name}'s rack",
                placeholder: "nothing",
                spellcheck: "false",
                autocomplete: "off",
                value: "{shown}",
                oninput: move |event| draft.set(Some(event.value().to_uppercase())),
                onblur: move |_| commit(),
                onkeydown: move |event| {
                    match event.key() {
                        Key::Enter => {
                            event.prevent_default();
                            commit();
                        }
                        Key::Escape => {
                            event.prevent_default();
                            draft.set(None);
                        }
                        Key::Tab => return,
                        _ => {}
                    }
                    event.stop_propagation();
                },
            }
        }
    }
}

fn plies_setting(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: "Sim plies",
            value: current.plies as f64,
            min: 1.0,
            max: 10.0,
            onchange: move |plies: f64| settings.write().plies = plies as u32,
        }
    }
}

fn num_plays_setting(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: "Plays",
            title: "How many plays, best by static equity, Moves lists and a sim simulates",
            value: current.num_plays as f64,
            min: 1.0,
            max: 1000.0,
            onchange: move |count: f64| settings.write().num_plays = count as u32,
        }
    }
}

/// How many threats the Threats tab lists; under the tab, a change lists
/// them again.
fn threat_count_setting(
    mut settings: Signal<Settings>,
    current: &Settings,
    relist: Option<AppState>,
) -> Element {
    rsx! {
        NumberSetting {
            label: "Threats shown",
            title: "How many of the opponent's highest-scoring plays the Threats tab lists",
            value: current.threat_count as f64,
            min: 1.0,
            max: 300.0,
            onchange: move |count: f64| {
                settings.write().threat_count = count as u32;
                if let Some(state) = relist {
                    state.find_threats();
                }
            },
        }
    }
}

fn sim_time_setting(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: "Time limit",
            title: "In seconds; 0: no limit",
            value: current.sim_seconds as f64,
            min: 0.0,
            max: 86400.0,
            onchange: move |seconds: f64| settings.write().sim_seconds = seconds as u64,
        }
    }
}

fn rlamc_setting(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        CheckSetting {
            label: "RLAMC",
            title: "Recursive LAMC: the plays in the sim's rollouts are chosen by small searches of their own, not by static equity. Slower, and stronger late in the game. Its settings are in Settings ▸ RLAMC.",
            checked: current.sim_rlamc,
            onchange: move |checked| settings.write().sim_rlamc = checked,
        }
    }
}

/// A number RLAMC takes per level of search: which of a level's settings
/// it is.
type LevelNumber = (fn(&RlamcLevel) -> u32, fn(&mut RlamcLevel, u32));
/// An on-or-off RLAMC setting per level.
type LevelFlag = (fn(&RlamcLevel) -> bool, fn(&mut RlamcLevel, bool));

/// RLAMC's settings: on or off, its levels of search, the settings of the
/// whole search, then each level's in a column of its own.
fn rlamc_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    let depth = (current.rlamc_depth as usize).clamp(1, RLAMC_LEVELS);
    let levels = current.rlamc_levels;
    let numbers: [(&str, &str, f64, f64, LevelNumber); 7] = [
        (
            "Last ply searched",
            "The last rollout ply whose play this level searches for: 0 is the reply to the candidate, 1 the reply and the next play",
            0.0,
            31.0,
            (|level| level.plies, |level, value| level.plies = value),
        ),
        (
            "Rollouts per play a round",
            "A search's own rollouts of each play, each round",
            1.0,
            4096.0,
            (|level| level.samples, |level, value| level.samples = value),
        ),
        (
            "Static plies after a play",
            "How many plies a search's rollout plays by static equity after its play",
            0.0,
            16.0,
            (|level| level.horizon, |level, value| level.horizon = value),
        ),
        (
            "LAMC plays a round",
            "The plays in each round of a LAMC search",
            2.0,
            64.0,
            (|level| level.pool, |level, value| level.pool = value),
        ),
        (
            "LAMC rounds",
            "The rounds of a LAMC search",
            1.0,
            32.0,
            (|level| level.rounds, |level, value| level.rounds = value),
        ),
        (
            "Top-k plays",
            "A top-k search: the most plays it considers, best by static equity",
            1.0,
            64.0,
            (|level| level.k, |level, value| level.k = value),
        ),
        (
            "Top-k margin (points)",
            "A top-k search: how far below the best by static equity its plays may be",
            0.0,
            1000.0,
            (|level| level.margin, |level, value| level.margin = value),
        ),
    ];
    let flags: [(&str, &str, LevelFlag); 2] = [
        (
            "Cache decisions",
            "A decision met again in another rollout is the same, and free",
            (|level| level.cache, |level, value| level.cache = value),
        ),
        (
            "Play the game out",
            "A search's rollouts play the game out from an empty bag (with the sim's own Play out the game)",
            (|level| level.finish, |level, value| level.finish = value),
        ),
    ];
    rsx! {
        {rlamc_setting(settings, current)}
        NumberSetting {
            label: "Levels of search",
            title: "A level's rollouts choose their plays by a search of the next level, 1 to 4",
            value: depth as f64,
            min: 1.0,
            max: RLAMC_LEVELS as f64,
            onchange: move |count: f64| settings.write().rlamc_depth = count as u32,
        }
        CheckSetting {
            label: "Reply by the pre-endgame rule",
            title: "With 1 or 2 tiles in the bag, the first level's reply to the candidate is the play with the best win chance over every way the unseen tiles could lie. Only in sims that start with 7 or more tiles in the bag.",
            checked: current.rlamc_peg,
            onchange: move |checked| settings.write().rlamc_peg = checked,
        }
        NumberSetting {
            label: "Least iterations per play",
            title: "With RLAMC on, each play gets at least this many iterations before it can be dropped (RLAMC's rollouts are slower)",
            value: current.rlamc_min_iterations as f64,
            min: 1.0,
            max: 1e6,
            step: 10.0,
            onchange: move |count: f64| settings.write().rlamc_min_iterations = count as u32,
        }
        table { class: "rlamc-levels",
            thead {
                tr {
                    th { "Each level" }
                    for level_idx in 0..depth {
                        th { key: "{level_idx}", class: "num", "Level {level_idx + 1}" }
                    }
                }
            }
            tbody {
                tr {
                    th { scope: "row", title: "LAMC searches every play; top-k the best few by static equity", "Search" }
                    for level_idx in 0..depth {
                        td { key: "{level_idx}",
                            select {
                                "aria-label": "Level {level_idx + 1}: search",
                                onchange: move |event| {
                                    settings.write().rlamc_levels[level_idx].top_k = event.value() == "topk";
                                },
                                option { value: "lamc", selected: !levels[level_idx].top_k, "LAMC" }
                                option { value: "topk", selected: levels[level_idx].top_k, "Top k" }
                            }
                        }
                    }
                }
                for (label, title, min, max, (get, set)) in numbers {
                    tr { key: "{label}",
                        th { scope: "row", title: "{title}", "{label}" }
                        for level_idx in 0..depth {
                            td { key: "{level_idx}",
                                input {
                                    r#type: "number",
                                    "aria-label": "Level {level_idx + 1}: {label}",
                                    title: "{title}",
                                    min: "{min}",
                                    max: "{max}",
                                    value: "{get(&levels[level_idx])}",
                                    oninput: move |event| {
                                        if let Ok(number) = event.value().trim().parse::<f64>() {
                                            if number.is_finite() {
                                                set(&mut settings.write().rlamc_levels[level_idx], number.clamp(min, max) as u32);
                                            }
                                        }
                                    },
                                }
                            }
                        }
                    }
                }
                for (label, title, (get, set)) in flags {
                    tr { key: "{label}",
                        th { scope: "row", title: "{title}", "{label}" }
                        for level_idx in 0..depth {
                            td { key: "{level_idx}",
                                input {
                                    r#type: "checkbox",
                                    "aria-label": "Level {level_idx + 1}: {label}",
                                    title: "{title}",
                                    checked: get(&levels[level_idx]),
                                    onchange: move |event| set(&mut settings.write().rlamc_levels[level_idx], event.checked()),
                                }
                            }
                        }
                    }
                }
            }
        }
        p { class: "grid-note muted",
            "RLAMC runs with LAMC's own search sizes unless they are set, and needs more time than a plain sim: give it a time limit of a few minutes."
        }
        p { class: "grid-note muted",
            "Each level searches inside the one above, so a second level can take minutes for one rollout. The time limit and Stop wait for the rollouts running to finish."
        }
    }
}

fn sim_more_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: "Iterations",
            title: "Stop after this many iterations in all; 0: no limit",
            value: current.sim_iterations as f64,
            min: 0.0,
            max: 1e12,
            step: 1000.0,
            onchange: move |count: f64| settings.write().sim_iterations = count as u64,
        }
        NumberSetting {
            label: "Stop at confidence (%)",
            title: "Stop once the best play is this sure to be best; 0: never",
            value: current.sim_confidence,
            min: 0.0,
            max: 99.99,
            onchange: move |percent| settings.write().sim_confidence = percent,
        }
        NumberSetting {
            label: "Least iterations per play",
            title: "Each play gets at least this many iterations before it can be dropped",
            value: current.sim_min_iterations as f64,
            min: 1.0,
            max: 1e6,
            step: 50.0,
            onchange: move |count: f64| settings.write().sim_min_iterations = count as u32,
        }
        NumberSetting {
            label: "Sure-result margin (%)",
            title: "Plays whose win chances are both within this of 100% or of 0% count as equal, and are ranked by equity",
            value: current.sim_cutoff,
            min: 0.0,
            max: 1.0,
            step: 0.001,
            onchange: move |cutoff| settings.write().sim_cutoff = cutoff,
        }
        CheckSetting {
            label: "Infer the opponent's rack first",
            checked: current.sim_infer,
            onchange: move |checked| settings.write().sim_infer = checked,
        }
        CheckSetting {
            label: "Keep heat maps",
            title: "Count where each play's rollouts put tiles, for the board's heat map; it costs the sim about 2% of its speed",
            checked: current.sim_heat_map,
            onchange: move |checked| settings.write().sim_heat_map = checked,
        }
        CheckSetting {
            label: "Play out the game from an empty bag",
            checked: current.sim_finish,
            onchange: move |checked| settings.write().sim_finish = checked,
        }
        CheckSetting {
            label: "Pick the plays by LAMC",
            title: "Locally Adaptive Monte Carlo searches for the plays to simulate, beyond the best by static equity",
            checked: current.sim_lamc,
            onchange: move |checked| settings.write().sim_lamc = checked,
        }
        CheckSetting {
            label: "Show each play's iterations",
            title: "An It (iterations) column in the plays' table: the rollouts each play got",
            checked: current.show_iterations,
            onchange: move |checked| settings.write().show_iterations = checked,
        }
        NumberSetting {
            label: "Plies shown in the table",
            title: "How many of a sim's plies the plays' table shows, two columns each: the mean score and bingo chance of whoever moves then; 0: none (also Show plies beside the sim's stats)",
            value: current.show_plies as f64,
            min: 0.0,
            max: 10.0,
            onchange: move |plies: f64| settings.write().show_plies = plies as u32,
        }
    }
}

fn infer_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: "Equity margin",
            title: "The most equity the play may have given up to the best, with each rack inferred",
            value: current.infer_margin,
            min: 0.0,
            max: 100.0,
            step: 0.5,
            onchange: move |margin| settings.write().infer_margin = margin,
        }
    }
}

fn infer_more_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        CheckSetting {
            label: "Carry over earlier plays",
            title: "What the opponent's earlier plays said counts too",
            checked: current.infer_carry,
            onchange: move |checked| settings.write().infer_carry = checked,
        }
        CheckSetting {
            label: "Steer by a short sim",
            checked: current.infer_steer,
            onchange: move |checked| settings.write().infer_steer = checked,
        }
        NumberSetting {
            label: "Steered racks",
            value: current.steer_racks as f64,
            min: 1.0,
            max: 100000.0,
            onchange: move |count: f64| settings.write().steer_racks = count as u32,
        }
        NumberSetting {
            label: "Steered rollouts per play",
            value: current.steer_rollouts as f64,
            min: 1.0,
            max: 100000.0,
            onchange: move |count: f64| settings.write().steer_rollouts = count as u32,
        }
        NumberSetting {
            label: "Steer with the bag at most",
            title: "Steer only when the bag held at most this many tiles before the play",
            value: current.steer_bag as f64,
            min: 0.0,
            max: 100.0,
            onchange: move |count: f64| settings.write().steer_bag = count as u32,
        }
    }
}

fn endgame_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: "Depth (moves)",
            value: current.endgame_plies as f64,
            min: 1.0,
            max: 25.0,
            onchange: move |plies: f64| settings.write().endgame_plies = plies as u32,
        }
        NumberSetting {
            label: "Lines shown",
            value: current.endgame_lines as f64,
            min: 1.0,
            max: 10.0,
            onchange: move |lines: f64| settings.write().endgame_lines = lines as u32,
        }
        NumberSetting {
            label: "Time limit",
            title: "In seconds; 0: no limit",
            value: current.endgame_seconds as f64,
            min: 0.0,
            max: 86400.0,
            onchange: move |seconds: f64| settings.write().endgame_seconds = seconds as u64,
        }
    }
}

fn peg_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: "Time limit",
            title: "In seconds; 0: solve completely, which can take many minutes with more than one tile in the bag",
            value: current.peg_seconds as f64,
            min: 0.0,
            max: 86400.0,
            onchange: move |seconds: f64| settings.write().peg_seconds = seconds as u64,
        }
        NumberSetting {
            label: "Endgame depth",
            title: "The depth of the endgames a complete solve searches; 0: to the end",
            value: current.peg_plies as f64,
            min: 0.0,
            max: 25.0,
            onchange: move |plies: f64| settings.write().peg_plies = plies as u32,
        }
    }
}

fn peg_more_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        CheckSetting {
            label: "Pessimistic opponent",
            title: "The opponent replies as if it could see your rack and the bag order, so a win chance is a guaranteed lower bound",
            checked: current.peg_pessimistic,
            onchange: move |checked| settings.write().peg_pessimistic = checked,
        }
        CheckSetting {
            label: "Nested lookahead",
            title: "Solve the opponent's own pre-endgames at the leaves: better decisions, slower solves",
            checked: current.peg_nested,
            onchange: move |checked| settings.write().peg_nested = checked,
        }
    }
}
