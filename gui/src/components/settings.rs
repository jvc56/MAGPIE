//! The settings: every one in the Settings window, a section at a time, and
//! the ones most used under an analysis tab's results, with More opening
//! the window at the tab's section. gui/SETTINGS.md lists every MAGPIE
//! setting and where the GUI has it.

use crate::appearance::{
    BlankMark, ColorSlot, PremiumStyle, TileFont, TileStyle, UnseenFont, UnseenView,
};
use crate::definitions::ShowDefinitions;
use crate::game_analysis::{SimMethod, SimPlan};
use crate::layout::NotesPlace;
use crate::notation::CoordinateStyle;
use crate::output_format::OutputFile;
use crate::play_columns::PlayList;
use crate::review::AutoAnalyze;
use crate::state::{
    AppState, AutoSwitch, Dialog, PlayColumns, PlyInfo, RlamcLevel, Settings, SettingsSection,
    SimSort, Theme, TileOwner, BLANK_MARK_WIDTHS, COLUMN_SPACINGS, DEFAULT_COLUMN_SPACING,
    DEFAULT_REPORT_WIDTH, PANEL_TEXT_SIZES, RACK_SIZES, REPORT_WIDTHS, RLAMC_LEVELS,
    TILE_TEXT_SIZES, UNSEEN_TEXT_SIZES,
};
use crate::tabs::EngineTab;
use dioxus::prelude::*;

/// A number setting on one row: "Label: [input]".
#[component]
fn NumberSetting(
    #[props(into)] label: String,
    value: f64,
    min: f64,
    max: f64,
    #[props(default = 1.0)] step: f64,
    #[props(default, into)] title: String,
    onchange: EventHandler<f64>,
) -> Element {
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", title: "{title}", {label_colon(&label)} }
            NumberInput { value, min, max, step, title: title.clone(), onchange }
        }
    }
}

/// A setting's label as its row shows it, before its control: "Rack size:".
fn label_colon(label: &str) -> String {
    // i18n: a setting's label, before its control: "Rack size:"
    tr!("{label}:", label)
}

/// A number field: a number in range is taken as it is typed, and one out
/// of range once the field is left, brought in range then (so the 1 of 15
/// isn't made 3, with 3 the least).
#[component]
pub fn NumberInput(
    value: f64,
    min: f64,
    max: f64,
    #[props(default = 1.0)] step: f64,
    #[props(default)] title: String,
    #[props(default)] label: Option<String>,
    #[props(default)] disabled: bool,
    onchange: EventHandler<f64>,
) -> Element {
    let mut typed = use_signal(|| None::<String>);
    let shown = typed.read().clone().unwrap_or_else(|| value.to_string());
    let parse = |text: &str| {
        text.trim()
            .parse::<f64>()
            .ok()
            .filter(|number| number.is_finite())
    };
    rsx! {
        input {
            title: "{title}",
            "aria-label": label,
            disabled,
            r#type: "number",
            min: "{min}",
            max: "{max}",
            step: "{step}",
            value: "{shown}",
            oninput: move |event| {
                let text = event.value();
                if let Some(number) = parse(&text).filter(|number| (min..=max).contains(number)) {
                    onchange.call(number);
                }
                typed.set(Some(text));
            },
            onblur: move |_| {
                let text = typed.read().clone();
                typed.set(None);
                if let Some(number) = text.as_deref().and_then(parse) {
                    onchange.call(number.clamp(min, max));
                }
            },
        }
    }
}

/// A file or folder's path, typed or chosen.
#[component]
fn PathSetting(
    #[props(into)] label: String,
    value: String,
    #[props(default)] folder: bool,
    #[props(default)] extensions: Vec<&'static str>,
    #[props(default, into)] title: String,
    onchange: EventHandler<String>,
) -> Element {
    rsx! {
        div { class: "setting-row path-setting",
            span { class: "setting-label", title: "{title}", {label_colon(&label)} }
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
                    {tr!("Choose…")}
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
    // It writes only to a folder named.
    let has_folder = !current.folder.trim().is_empty();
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
                "aria-checked": current.on && has_folder,
                disabled: !has_folder && !current.on,
                title: if has_folder { tr!("While on, the game open in the app writes the stream's files") } else { tr!("Name an output folder below first: streaming mode writes there") },
                onclick: move |_| {
                    let on = settings.read().annotation.on;
                    settings.write().annotation.on = !on && has_folder;
                },
                {tr!("Streaming mode")}
                span { class: "switch-track", "aria-hidden": "true",
                    span { class: "switch-knob" }
                }
            }
            span {
                class: if status.failed { "annotation-status failed" } else { "annotation-status muted small" },
                role: "status",
                if has_folder { "{status.message}" } else { {tr!("Name an output folder to turn on Streaming mode.")} }
            }
        }
        // i18n: a heading: when the stream's files are written
        h4 { class: "settings-subhead", {trc!("verb", "Publish")} }
        CheckSetting {
            label: tr!("After each commit"),
            title: tr!("Update the output files when a move is committed."),
            checked: current.publish_commit,
            onchange: move |on: bool| settings.write().annotation.publish_commit = on,
        }
        CheckSetting {
            label: tr!("After each save"),
            title: tr!("Update the output files when the game is saved."),
            checked: current.publish_save,
            onchange: move |on: bool| settings.write().annotation.publish_save = on,
        }
        CheckSetting {
            label: tr!("After setting a rack"),
            title: tr!("Update the output files when the rack is set."),
            checked: current.publish_rack,
            onchange: move |on: bool| settings.write().annotation.publish_rack = on,
        }
        if !(current.publish_commit || current.publish_save || current.publish_rack) {
            p { class: "grid-note muted", role: "status",
                {tr!("With all three off, the game isn't written (the analysis still is).")}
            }
        }
        p { class: "grid-note muted",
            {tr!("The last play's definition comes from the game's lexicon's definitions, imported in Lexicons ▸ Import definitions….")}
        }
        PathSetting {
            label: tr!("Output folder"),
            title: tr!("Where the game's GCG and the files below go, unless a path is absolute. Streaming mode needs one"),
            value: current.folder.clone(),
            folder: true,
            onchange: move |path: String| {
                let mut settings = settings.write();
                if path.trim().is_empty() {
                    settings.annotation.on = false;
                }
                settings.annotation.folder = path;
            },
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Score layout:")} }
            select {
                title: tr!("One file with both scores, or a file for each player's score"),
                onchange: move |event| settings.write().annotation.australian = event.value() == "two",
                option { value: "one", selected: !current.australian, {tr!("Single file")} }
                option { value: "two", selected: current.australian, {tr!("Two files")} }
            }
        }
        h4 { class: "settings-subhead", {tr!("Files")} }
        p { class: "grid-note muted",
            // i18n: {p1:03} and \n are examples of a format's fields, written as they are, not values filled in
            {tr!("Each file's name, and the format it is written in: fields in braces, {p1:03} padding with zeros to three characters, \\n a new line. Leave a name empty to write no such file.")}
        }
        // A file a row: its name, and its format, each in a column of its own.
        div { class: "output-files", role: "table", "aria-label": tr!("Files"),
            div { class: "output-files-head", role: "row",
                span { role: "columnheader", {tr!("File")} }
                span { role: "columnheader", {tr!("Name")} }
                span { role: "columnheader", {trc!("noun", "Format")} }
            }
            for file in files {
                div { class: "output-file", role: "row", key: "{file.key()}",
                    span { class: "setting-label", role: "rowheader", title: "{file.about()}", "{file.label()}" }
                    input {
                        r#type: "text",
                        class: "path-input output-name",
                        "aria-label": tr!("{file} file", file = file.label()),
                        title: "{file.about()}",
                        spellcheck: "false",
                        value: "{file.name(&current)}",
                        onchange: move |event| *file.name_mut(&mut settings.write().annotation) = event.value().trim().to_string(),
                    }
                    input {
                        r#type: "text",
                        class: "mono output-format",
                        "aria-label": tr!("{file} format", file = file.label()),
                        title: tr!("Fields: {fields}", fields = file.fields()),
                        spellcheck: "false",
                        value: "{file.format(&current)}",
                        onchange: move |event| file.set_format(&mut settings.write().annotation, &event.value()),
                    }
                }
            }
        }
        h4 { class: "settings-subhead", {tr!("Analysis")} }
        NumberSetting {
            label: tr!("Write it every (seconds)"),
            title: tr!("How often the analysis file is written with what the engine is working on: the sim, pre-endgame or endgame running, else the one shown"),
            value: current.analysis_seconds as f64,
            min: 1.0,
            max: 3600.0,
            onchange: move |seconds: f64| settings.write().annotation.analysis_seconds = seconds as u64,
        }
        p { class: "grid-note muted",
            {tr!("The analysis file's heading, and each column of its plays, for each kind of analysis: fields in braces, as the files' formats have them, the columns a space apart. Empty a column to leave it out; Default puts one back.")}
        }
        for output in crate::output_format::AnalysisOutput::ALL {
            div { key: "{output.key()}", class: "output-files analysis-columns", role: "table", "aria-label": tr!("{analysis} columns", analysis = output.label()),
                div { class: "output-files-head", role: "row",
                    span { role: "columnheader", "{output.label()}" }
                    span { role: "columnheader", {trc!("noun", "Format")} }
                    span { role: "columnheader" }
                }
                for column in output.columns() {
                    div { class: "output-file", role: "row", key: "{column.key}",
                        span { class: "setting-label", role: "rowheader", title: tr!("Fields: {fields}", fields = column.fields), "{column.label}" }
                        input {
                            r#type: "text",
                            class: "mono output-format",
                            "aria-label": tr!("{analysis} {column} format", analysis = output.label(), column = column.label),
                            title: tr!("Fields: {fields}. Empty leaves it out.", fields = column.fields),
                            spellcheck: "false",
                            placeholder: tr!("left out"),
                            value: "{output.format(&current, column)}",
                            onchange: move |event| output.set_format(&mut settings.write().annotation, column, &event.value()),
                        }
                        button {
                            class: "link",
                            disabled: output.format(&current, column) == column.default,
                            // i18n: {default} is a column's default format, such as {score}
                            title: tr!("Back to {default}", default = column.default),
                            onclick: move |_| output.set_format(&mut settings.write().annotation, column, column.default),
                            {tr!("Default")}
                        }
                    }
                }
            }
        }
        h4 { class: "settings-subhead", {tr!("Board image")} }
        p { class: "grid-note muted",
            {tr!("A picture of the board after the last move, saved in the output folder: a PNG, or a JPEG when the name ends .jpg. Leave the name empty to save none.")}
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("File:")} }
            input {
                r#type: "text",
                class: "path-input output-name",
                spellcheck: "false",
                value: "{current.image}",
                onchange: move |event| settings.write().annotation.image = event.value().trim().to_string(),
            }
        }
        NumberSetting {
            label: tr!("Width (pixels)"),
            value: f64::from(current.image_size),
            min: 100.0,
            max: 8000.0,
            step: 50.0,
            onchange: move |size: f64| settings.write().annotation.image_size = size as u32,
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("The board as you see it in the app, or a custom style"), {tr!("Look:")} }
            select {
                onchange: move |event| {
                    let own = event.value() == "own";
                    let mut settings = settings.write();
                    if own && !settings.annotation.image_own_look {
                        // It starts from the app's.
                        let light = settings.theme == Theme::Light;
                        settings.annotation.image_look = crate::appearance::BoardLook::of(&settings, light);
                    }
                    settings.annotation.image_own_look = own;
                },
                option { value: "app", selected: !current.image_own_look, {tr!("Same as the app")} }
                // i18n: the board image's own look, set below, rather than the app's
                option { value: "own", selected: current.image_own_look, {tr!("Its own")} }
            }
        }
        if current.image_own_look {
            {image_look_settings(settings, &current.image_look)}
        }
        h4 { class: "settings-subhead", {tr!("Results image")} }
        p { class: "grid-note muted",
            {tr!("A picture of the Engine tab shown, Moves, Threats, Sim or Solve: its best plays as a table, written as often as the analysis file, in the board image's theme. A PNG, or a JPEG when the name ends .jpg. Leave the name empty to save none.")}
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("File:")} }
            input {
                r#type: "text",
                class: "path-input output-name",
                spellcheck: "false",
                value: "{current.results_image}",
                onchange: move |event| settings.write().annotation.results_image = event.value().trim().to_string(),
            }
        }
        NumberSetting {
            label: tr!("Width (pixels)"),
            value: f64::from(current.results_width),
            min: 100.0,
            max: 8000.0,
            step: 50.0,
            onchange: move |width: f64| settings.write().annotation.results_width = width as u32,
        }
        NumberSetting {
            label: trc!("noun", "Plays"),
            title: tr!("How many of the best plays the image lists"),
            value: f64::from(current.results_plays),
            min: 1.0,
            max: 20.0,
            onchange: move |plays: f64| settings.write().annotation.results_plays = plays as u32,
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("What a sim's image shows of each ply under each play"), {tr!("Ply info:")} }
            select {
                onchange: move |event| {
                    let chosen = PlyInfo::ALL.into_iter().find(|info| info.key() == event.value());
                    if let Some(info) = chosen {
                        settings.write().annotation.results_plies = info;
                    }
                },
                for info in PlyInfo::ALL {
                    option { value: info.key(), selected: info == current.results_plies, "{info.label()}" }
                }
            }
        }
        CheckSetting {
            label: tr!("Endgame and pre-endgame lines"),
            title: tr!("An endgame play's line under it, and the pre-endgame's best play's draws, each with its line"),
            checked: current.results_lines,
            onchange: move |on: bool| settings.write().annotation.results_lines = on,
        }
    }
}

/// The board image's own look (Settings ▸ Annotation mode ▸ Board image).
fn image_look_settings(
    mut settings: Signal<Settings>,
    look: &crate::appearance::BoardLook,
) -> Element {
    let look = look.clone();
    let mut edit = move |change: &dyn Fn(&mut crate::appearance::BoardLook)| {
        change(&mut settings.write().annotation.image_look);
    };
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Theme:")} }
            select {
                onchange: move |event| {
                    let light = event.value() == "light";
                    edit(&|look| look.light = light);
                },
                option { value: "dark", selected: !look.light, {trc!("theme", "Dark")} }
                option { value: "light", selected: look.light, {trc!("theme", "Light")} }
            }
        }
        CheckSetting {
            // i18n: TW, DW, TL, DL: the board's labels for triple word, double word, triple letter and double letter squares
            label: tr!("Label premium squares (TW, DW, TL, DL)"),
            checked: look.premium_labels,
            onchange: move |on: bool| edit(&|look| look.premium_labels = on),
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("How empty premium squares look: plain, as the other squares, or colored"), {tr!("Premium squares:")} }
            select {
                onchange: move |event| {
                    let value = event.value();
                    let style = PremiumStyle::ALL
                        .into_iter()
                        .find(|style| style.attribute() == value)
                        .unwrap_or_default();
                    edit(&|look| look.premium_style = style);
                },
                for style in PremiumStyle::IMAGE {
                    option {
                        value: style.attribute(),
                        selected: style == look.premium_style,
                        "{style.label()}"
                    }
                }
            }
        }
        CheckSetting {
            label: tr!("Row numbers and column letters"),
            checked: look.coordinates,
            onchange: move |on: bool| edit(&|look| look.coordinates = on),
        }
        CheckSetting {
            label: tr!("Label rows with letters and columns with numbers"),
            title: tr!("Rows A, B, C… down the side and columns 1, 2, 3… across the top, rather than the other way round"),
            checked: look.letter_rows,
            onchange: move |on: bool| edit(&|look| look.letter_rows = on),
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Tiles:")} }
            select {
                onchange: move |event| {
                    let value = event.value();
                    let style = TileStyle::ALL
                        .into_iter()
                        .find(|style| style.attribute() == value)
                        .unwrap_or_default();
                    edit(&|look| look.tile_style = style);
                },
                for style in TileStyle::ALL {
                    option {
                        value: style.attribute(),
                        selected: style == look.tile_style,
                        "{style.label()}"
                    }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Tiles' font:")} }
            select {
                title: tr!("The typeface of the letters and scores on the tiles"),
                onchange: move |event| {
                    let value = event.value();
                    let font = TileFont::ALL
                        .into_iter()
                        .find(|font| font.attribute() == value)
                        .unwrap_or_default();
                    edit(&|look| look.tile_font = font);
                },
                for font in TileFont::ALL {
                    option {
                        value: font.attribute(),
                        selected: font == look.tile_font,
                        "{font.label()}"
                    }
                }
            }
        }
        {percent_select(
            tr!("Tile letters' size"),
            tr!("The size of the tiles' letters"),
            &TILE_TEXT_SIZES,
            look.tile_text_size,
            move |size| edit(&|look| look.tile_text_size = size),
        )}
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Who played each tile:")} }
            select {
                onchange: move |event| {
                    let value = event.value();
                    let owner = TileOwner::ALL
                        .into_iter()
                        .find(|owner| owner.attribute() == value)
                        .unwrap_or_default();
                    edit(&|look| look.tile_owner = owner);
                },
                for owner in TileOwner::ALL {
                    option {
                        value: owner.attribute(),
                        selected: owner == look.tile_owner,
                        "{owner.name()}"
                    }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Blank letters:")} }
            select {
                onchange: move |event| {
                    let lower = event.value() == "lower";
                    edit(&|look| look.blank_lowercase = lower);
                },
                option { value: "lower", selected: look.blank_lowercase, {tr!("Lower case (e)")} }
                option { value: "upper", selected: !look.blank_lowercase, {tr!("Upper case (E)")} }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Blanks marked:")} }
            select {
                onchange: move |event| {
                    let value = event.value();
                    let mark = BlankMark::ALL
                        .into_iter()
                        .find(|mark| mark.attribute() == value)
                        .unwrap_or_default();
                    edit(&|look| look.blank_mark = mark);
                },
                for mark in BlankMark::ALL {
                    option {
                        value: mark.attribute(),
                        selected: mark == look.blank_mark,
                        "{mark.label()}"
                    }
                }
            }
        }
        if matches!(look.blank_mark, BlankMark::InsetSquare | BlankMark::ThinCircle) {
            {percent_select(
                tr!("Blank mark thickness"),
                tr!("How thick the line of a blank's inset square or circle is"),
                &BLANK_MARK_WIDTHS,
                look.blank_mark_width,
                move |width| edit(&|look| look.blank_mark_width = width),
            )}
        }
        for slot in [ColorSlot::Player1, ColorSlot::Player2].into_iter().chain(ColorSlot::TILES) {
            {
                let chosen = look.colors.get(slot.key()).cloned();
                let unset = chosen.is_none() && slot.none_by_default();
                let shown = look.color(slot).unwrap_or_else(|| slot.theme_default(look.light).to_string());
                rsx! {
                    div { class: "setting-row", key: "{slot.key()}",
                        span { class: "setting-label", title: "{slot.about()}", {label_colon(slot.label())} }
                        span { class: "color-controls",
                            input {
                                r#type: "color",
                                class: if unset { "unset" } else { "" },
                                "aria-label": "{slot.label()}",
                                value: "{shown}",
                                oninput: move |event| {
                                    let color = event.value();
                                    edit(&|look| {
                                        look.colors.insert(slot.key().to_string(), color.clone());
                                    });
                                },
                            }
                            button {
                                r#type: "button",
                                disabled: chosen.is_none(),
                                title: if slot.none_by_default() { tr!("No border") } else { tr!("Back to the theme's color") },
                                onclick: move |_| edit(&|look| {
                                    look.colors.remove(slot.key());
                                }),
                                if slot.none_by_default() { {trc!("border", "None")} } else { {tr!("Default")} }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// Columns shown, in Settings ▸ Move generation for the Moves list and in
/// Settings ▸ Simulation for the Sim list: a box for each of the list's
/// columns but the play's own, and once they are other than they start, a
/// button to put them back.
fn play_columns_setting(
    mut settings: Signal<Settings>,
    current: &Settings,
    list: PlayList,
) -> Element {
    // A column's heading, its name in full, its title and the setting that
    // shows it.
    type ColumnField = fn(&mut PlayColumns) -> &mut bool;
    type Column = (&'static str, &'static str, &'static str, ColumnField);
    let mut columns: Vec<Column> = vec![
        // i18n: the rank column's heading: each play's place in the list
        (
            trc!("column heading", "#"),
            tr!("Rank"),
            tr!("Rank: each play's place in the list"),
            |shown| &mut shown.rank,
        ),
        // i18n: short for Score
        (
            trc!("column heading", "Sc"),
            trc!("noun", "Score"),
            trc!("noun", "Score"),
            |shown| &mut shown.score,
        ),
        // i18n: short for Leave: the tiles the play keeps
        (
            trc!("column heading", "Lv"),
            trc!("noun", "Leave"),
            tr!("Leave: the tiles the play keeps"),
            |shown| &mut shown.leave,
        ),
        // i18n: short for Leave value
        (
            trc!("column heading", "Val"),
            tr!("Leave value"),
            tr!("Leave value: what the tiles kept are worth, with its pool shift, if any"),
            |shown| &mut shown.leave_value,
        ),
        // i18n: short for Positional Adjustment Term: what the play opens or blocks on the board
        (
            trc!("column heading", "PAT"),
            tr!("Positional adjustment"),
            tr!("PAT: the positional adjustment for what the play opens or blocks on the board"),
            |shown| &mut shown.pat,
        ),
        // i18n: Raw equity: the score plus the leave's own value
        (
            trc!("column heading", "Raw"),
            tr!("Raw equity"),
            tr!("Raw equity: the score and the leave's own value, without pool shift or PAT"),
            |shown| &mut shown.raw_equity,
        ),
        // i18n: short for Equity
        (
            trc!("column heading", "Eq"),
            tr!("Equity"),
            tr!("Equity: the play's score and leave value, with PAT; a sim's own, once it has one"),
            |shown| &mut shown.equity,
        ),
    ];
    if list == PlayList::Sim {
        columns.extend([
            // i18n: short for Win percentage
            (trc!("column heading", "W%"), tr!("Win percentage"), tr!("Win percentage, from a sim"), |shown| &mut shown.win),
            // i18n: short for Blended Utility: win % blended with spread
            (trc!("column heading", "BU"), tr!("Blended utility"), tr!("Blended utility: win % blended with spread, which a sim ranks the plays by. Hidden at first"), |shown| {
                &mut shown.utility
            }),
            // i18n: short for Adjusted Equity
            (trc!("column heading", "AEq"), tr!("Adjusted equity"), tr!("Adjusted equity: a play's equity, or for one with more equity than the best play but less win %, the best play's equity less 2.26 points for each 1% it loses"), |shown| &mut shown.adjusted_equity),
            // i18n: short for Iterations: how many rollouts each play got
            (trc!("column heading", "It"), tr!("Iterations"), tr!("Iterations: how many rollouts each play got in a sim"), |shown| &mut shown.iterations),
            // i18n: Ply n's mean Score, standing for the columns P1S, P2S, … (P for ply, S for score)
            (trc!("column heading", "PnS"), tr!("Each ply's mean score"), tr!("Each ply's mean score in a sim (P1S, P2S, …), for as many plies as Settings ▸ Simulation shows"), |shown| {
                &mut shown.ply_scores
            }),
            // i18n: Ply n's Bingo chance, standing for the columns P1B, P2B, … (P for ply, B for bingo)
            (trc!("column heading", "PnB"), tr!("Each ply's bingo chance"), tr!("Each ply's bingo chance in a sim (P1B, P2B, …), for as many plies as Settings ▸ Simulation shows"), |shown| {
                &mut shown.ply_bingos
            }),
        ] as [Column; 6]);
    }
    let mut snapshot = *current.columns_of(list);
    let changed = current.play_columns_changed(list);
    let rows: Vec<(usize, String, &str, ColumnField, bool)> = columns
        .into_iter()
        .enumerate()
        .map(|(index, (heading, name, title, field))| {
            let label = format!("{heading} ({name})");
            (index, label, title, field, *field(&mut snapshot))
        })
        .collect();
    rsx! {
        div { class: "setting-row column-choices",
            span {
                class: "setting-label",
                title: match list {
                    PlayList::Moves => tr!("The columns the Moves list shows beside each play. Right-click a heading in the list to hide its column, or drag it to move it"),
                    PlayList::Sim => tr!("The columns the Sim list shows beside each play. Right-click a heading in the list to hide its column, or drag it to move it"),
                },
                {tr!("Columns shown:")}
            }
            div { class: "column-checks", role: "group", "aria-label": tr!("Columns shown"),
                for (index, label, title, field, checked) in rows {
                    label { key: "{index}", class: "column-check", title: "{title}",
                        input {
                            r#type: "checkbox",
                            checked,
                            onchange: move |event| *field(settings.write().columns_of_mut(list)) = event.checked(),
                        }
                        "{label}"
                    }
                }
                if changed {
                    button {
                        class: "quiet reset-columns",
                        r#type: "button",
                        title: tr!("Put back the columns this list shows at first, and the first order of the columns, which the Moves and Sim lists share"),
                        onclick: move |_| settings.write().reset_play_columns(list),
                        {tr!("Reset columns")}
                    }
                }
            }
        }
    }
}

/// An on-or-off setting on one row.
#[component]
fn CheckSetting(
    #[props(into)] label: String,
    checked: bool,
    #[props(default, into)] title: String,
    onchange: EventHandler<bool>,
) -> Element {
    rsx! {
        label { class: "setting-row check",
            span { class: "setting-label", title: "{title}", {label_colon(&label)} }
            input {
                title: "{title}",
                r#type: "checkbox",
                checked,
                onchange: move |event| onchange.call(event.checked()),
            }
        }
    }
}

/// Hides the settings that don't match a search, in the results of every
/// section: a row matches when each word searched is in its text (its
/// label, choices and help), its subheading's or its section's name. A
/// subheading or section with nothing matching hides too.
const FILTER_SETTINGS_JS: &str = r#"
requestAnimationFrame(() => {
  const pane = document.querySelector(".settings-results");
  if (!pane) return;
  const words = QUERY.split(/\s+/).filter(Boolean);
  const matches = (text) => words.every((word) => text.includes(word));
  const textOf = (element) => [element, ...element.querySelectorAll("[title]")]
    .map((node) => node.getAttribute("title") || "")
    .concat(element.textContent)
    .join(" ")
    .toLowerCase();
  let any = false;
  for (const group of pane.querySelectorAll(".settings-group")) {
    const sectionHit = matches(group.querySelector("h3").textContent.toLowerCase());
    let subhead = null, subHit = false, subShown = false, shown = 0;
    const closeSubhead = () => { if (subhead) subhead.hidden = !subShown; };
    for (const child of group.querySelector(".settings-grid").children) {
      if (child.matches("h4.settings-subhead")) {
        closeSubhead();
        subhead = child;
        subHit = matches(child.textContent.toLowerCase());
        subShown = false;
        continue;
      }
      const hit = sectionHit || subHit || matches(textOf(child));
      child.hidden = !hit;
      if (hit) { shown += 1; subShown = true; }
    }
    closeSubhead();
    group.hidden = shown === 0;
    any = any || shown > 0;
  }
  const empty = pane.querySelector(".settings-empty");
  if (empty) empty.hidden = any;
});
"#;

/// Empties the settings' search, and its box.
fn clear_settings_search(mut query: Signal<String>) {
    query.set(String::new());
    document::eval(
        "const box = document.querySelector('.settings-search'); if (box) { box.value = ''; }",
    );
}

/// The Settings window: its sections down the left, and the settings of
/// the one chosen beside them; or, searching, the settings of every
/// section that match.
#[component]
pub fn SettingsDialog(section: SettingsSection) -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut query = use_signal(String::new);
    // The settings few need show with Show Advanced, for as long as this
    // window is open, or always, which is a setting itself. A search finds
    // them either way.
    let mut advanced_on = use_signal(|| false);
    let always_advanced = state.settings.read().always_advanced;
    let advanced = always_advanced || *advanced_on.read();
    let searched = query.read().trim().to_lowercase();
    let searching = !searched.is_empty();
    // Filters the results after each redraw: the search changed, or a
    // setting did, which can show rows of its own.
    use_effect(move || {
        let searched = query.read().trim().to_lowercase();
        let _ = state.settings.read();
        if !searched.is_empty() {
            let quoted = serde_json::to_string(&searched).unwrap_or_default();
            document::eval(&FILTER_SETTINGS_JS.replace("QUERY", &quoted));
        }
    });
    let sections: Vec<SettingsSection> = SettingsSection::ALL
        .into_iter()
        .filter(|shown| *shown != SettingsSection::Annotation || crate::platform::ANNOTATION)
        .collect();
    rsx! {
        div { class: "settings-window",
            div { class: "settings-head",
                h2 { {tr!("Settings")} }
                input {
                    class: "settings-search",
                    r#type: "search",
                    placeholder: tr!("Search settings"),
                    "aria-label": tr!("Search settings"),
                    // The box keeps what is typed: set from the search, it
                    // could lose a letter typed while the results redraw.
                    oninput: move |event| query.set(event.value()),
                    // Typing here isn't a shortcut.
                    onkeydown: move |event| {
                        if event.key() == Key::Escape && !query.read().is_empty() {
                            clear_settings_search(query);
                        }
                        event.stop_propagation();
                    },
                }
                label { class: "settings-always-advanced",
                    input {
                        r#type: "checkbox",
                        checked: always_advanced,
                        onchange: move |event| {
                            let mut settings = state.settings;
                            settings.write().always_advanced = event.checked();
                        },
                    }
                    {tr!("Always show advanced settings")}
                }
                div { class: "settings-head-actions",
                    // A file Export saved, chosen to take its settings.
                    label {
                        class: "button-like",
                        title: tr!("Take the settings from a file Export saved, here or on another computer"),
                        {tr!("Import settings…")}
                        input {
                            class: "visually-hidden",
                            r#type: "file",
                            accept: ".json,application/json",
                            "aria-label": tr!("Settings file"),
                            onchange: move |event| async move {
                                let Some(file) = event.files().into_iter().next() else {
                                    return;
                                };
                                match file.read_string().await {
                                    Ok(text) => state.import_settings(&text),
                                    Err(error) => state.report(tr!("Couldn't read {file}: {error}", file = file.name(), error)),
                                }
                            },
                        }
                    }
                    button {
                        r#type: "button",
                        title: tr!("Save these settings to a file, to import here later or on another computer"),
                        onclick: move |_| state.export_settings(),
                        {tr!("Export settings…")}
                    }
                    button { r#type: "button", class: "primary", onclick: move |_| dialog.set(None), {tr!("Done")} }
                }
            }
            div { class: "settings-body",
                nav { class: "settings-nav", "aria-label": tr!("Settings sections"),
                    for shown in sections.iter().copied() {
                        button {
                            key: "{shown:?}",
                            r#type: "button",
                            class: if shown == section && !searching { "settings-nav-item current" } else { "settings-nav-item" },
                            "aria-current": if shown == section && !searching { "page" } else { "false" },
                            onclick: move |_| {
                                clear_settings_search(query);
                                dialog.set(Some(Dialog::Settings(shown)));
                            },
                            "{shown.name()}"
                        }
                    }
                }
                // The same on a phone, which has no room for the list.
                select {
                    class: "settings-section-menu",
                    "aria-label": tr!("Settings sections"),
                    onchange: move |event| {
                        if let Some(shown) = event.value().parse().ok().and_then(|index: usize| SettingsSection::ALL.get(index).copied()) {
                            clear_settings_search(query);
                            dialog.set(Some(Dialog::Settings(shown)));
                        }
                    },
                    for (index, shown) in SettingsSection::ALL.into_iter().enumerate().filter(|(_, shown)| sections.contains(shown)) {
                        option {
                            key: "{shown:?}",
                            value: "{index}",
                            selected: shown == section,
                            "{shown.name()}"
                        }
                    }
                }
                if searching {
                    section { class: "settings-pane settings-results", "aria-label": tr!("Settings matching {search}", search = searched),
                        for shown in sections.iter().copied() {
                            div { key: "{shown:?}", class: "settings-group",
                                h3 { "{shown.name()}" }
                                div { class: "settings-grid",
                                    {section_settings(state, shown, false)}
                                    {section_settings(state, shown, true)}
                                }
                            }
                        }
                        p { class: "muted settings-empty", hidden: true, {tr!("No settings match.")} }
                    }
                } else {
                    section { class: "settings-pane", "aria-label": "{section.name()}",
                        h3 { "{section.name()}" }
                        if !section.about().is_empty() {
                            p { class: "muted small", "{section.about()}" }
                        }
                        if let Some(view) = section_view(section) {
                            {view}
                        } else if !only_advanced(section) {
                            div { class: "settings-grid", {section_settings(state, section, false)} }
                        } else if !always_advanced {
                            p { class: "muted small", {tr!("Every setting here is advanced.")} }
                        }
                        // The advanced ones all come after the button, in a
                        // grid of their own, so that showing them moves
                        // neither it nor the settings above it.
                        if section.has_advanced() && !always_advanced {
                            button {
                                r#type: "button",
                                class: "show-advanced",
                                "aria-expanded": advanced,
                                title: tr!("The settings most people never need to change"),
                                onclick: move |_| advanced_on.set(!advanced),
                                // i18n: a button under a section's settings, which shows its advanced ones below it.
                                if advanced { {tr!("Hide Advanced")} } else { {tr!("Show Advanced")} }
                            }
                        }
                        if section.has_advanced() && advanced {
                            if always_advanced && !only_advanced(section) {
                                // i18n: a heading in a section of Settings: its advanced settings follow.
                                h4 { class: "settings-advanced-head", {tr!("Advanced")} }
                            }
                            div { class: "settings-grid settings-advanced", {section_settings(state, section, true)} }
                        }
                    }
                }
            }
        }
    }
}

/// A section that is a view of its own rather than rows of settings.
fn section_view(section: SettingsSection) -> Option<Element> {
    match section {
        SettingsSection::Lexicons => Some(rsx! { super::lexicons::LexiconsView {} }),
        SettingsSection::BoardLayouts => Some(rsx! { super::board_layouts::BoardLayoutsView {} }),
        SettingsSection::Reset => Some(rsx! { super::dialogs::ResetView {} }),
        _ => None,
    }
}

/// Whether every setting of a section is advanced. The one of Lookup
/// tables that isn't, the opening books', is the desktop app's.
fn only_advanced(section: SettingsSection) -> bool {
    match section {
        SettingsSection::Rlamc => true,
        SettingsSection::LookupTables => crate::platform::WEB,
        _ => false,
    }
}

/// A section's settings: the ones most people change, or with `advanced`
/// the others alone (SettingsSection::has_advanced says which have any).
fn section_settings(state: AppState, section: SettingsSection, advanced: bool) -> Element {
    let mut settings = state.settings;
    let current = settings.read().clone();
    if advanced && !section.has_advanced() || !advanced && only_advanced(section) {
        return rsx! {};
    }
    match section {
        SettingsSection::Appearance => appearance_settings(state, &current),
        SettingsSection::History => history_settings(state, &current),
        SettingsSection::Zen => zen_settings(state, &current),
        SettingsSection::Game => game_settings(state, &current, advanced),
        // Views of their own (section_view): a search gives the way there.
        SettingsSection::Lexicons | SettingsSection::BoardLayouts | SettingsSection::Reset => {
            let mut dialog = state.dialog;
            rsx! {
                div { class: "setting-row",
                    span { class: "setting-label", "{section.about()}" }
                    button {
                        r#type: "button",
                        onclick: move |_| dialog.set(Some(Dialog::Settings(section))),
                        // i18n: opens a section of Settings, named: "Open Lexicons".
                        {tr!("Open {section}", section = section.name())}
                    }
                }
            }
        }
        SettingsSection::LookupTables => lookup_settings(state, &current, advanced),
        SettingsSection::MoveGeneration => rsx! {
            {num_plays_setting(settings, &current)}
            {threat_count_setting(settings, &current, None)}
            {play_columns_setting(settings, &current, PlayList::Moves)}
        },
        SettingsSection::Simulation if advanced => sim_more_settings(settings, &current, true),
        SettingsSection::Simulation => rsx! {
            CheckSetting {
                label: tr!("Sim when the Sim tab opens"),
                title: tr!("Going to the Sim tab sims the turn shown at once, when it has no sim yet; off, Sim starts it"),
                checked: current.auto_sim,
                onchange: move |checked| settings.write().auto_sim = checked,
            }
            {sim_method_setting(settings, &current)}
            {plies_setting(settings, &current)}
            {sim_time_setting(settings, &current)}
            {play_columns_setting(settings, &current, PlayList::Sim)}
            {sim_more_settings(settings, &current, false)}
        },
        SettingsSection::Rlamc => rlamc_settings(settings, &current),
        SettingsSection::Inference if advanced => rsx! {
            {belief_setting(state, &current)}
            {infer_settings(settings, &current)}
            {infer_more_settings(settings, &current)}
        },
        SettingsSection::Inference => rsx! {
            CheckSetting {
                label: tr!("Infer when the Infer tab opens"),
                title: tr!("Going to the Infer tab infers the turn shown at once, when it has nothing yet; off, Infer starts it"),
                checked: current.auto_infer,
                onchange: move |checked| settings.write().auto_infer = checked,
            }
        },
        SettingsSection::EndgamePeg if advanced => rsx! {
            h4 { class: "settings-subhead", {tr!("Endgame")} }
            {endgame_settings(settings, &current, true)}
            // i18n: PEG: the pre-endgame solver
            h4 { class: "settings-subhead", {tr!("PEG")} }
            {peg_more_settings(settings, &current)}
            // i18n: a heading: settings of both the endgame and the pre-endgame solvers
            h4 { class: "settings-subhead", {tr!("Both")} }
            NumberSetting {
                label: tr!("Solver memory share"),
                title: tr!("The share of memory the endgame and pre-endgame solvers' transposition table takes, at most 0.5"),
                value: current.tt_fraction,
                min: 0.01,
                max: 0.5,
                step: 0.05,
                onchange: move |fraction| settings.write().tt_fraction = fraction,
            }
        },
        SettingsSection::EndgamePeg => rsx! {
            h4 { class: "settings-subhead", {tr!("Endgame")} }
            CheckSetting {
                label: tr!("Solve when the Endgame tab opens"),
                title: tr!("Going to the Endgame tab solves the turn shown at once, when it has no solve yet; off, Solve starts it"),
                checked: current.auto_endgame,
                onchange: move |checked| settings.write().auto_endgame = checked,
            }
            {endgame_settings(settings, &current, false)}
            // i18n: PEG: the pre-endgame solver
            h4 { class: "settings-subhead", {tr!("PEG")} }
            CheckSetting {
                label: tr!("Solve when the PEG tab opens"),
                title: tr!("Going to the PEG tab solves the pre-endgame shown at once, when it has no solve yet; off, Solve starts it"),
                checked: current.auto_peg,
                onchange: move |checked| settings.write().auto_peg = checked,
            }
            {peg_settings(settings, &current)}
        },
        SettingsSection::Analyze => analyze_settings(settings, &current, advanced),
        SettingsSection::Annotation => rsx! {
            AnnotationSettingsView {}
        },
        SettingsSection::Session => session_settings(state, &current, advanced),
    }
}

/// A color picker for each of `slots`, with a button back to the theme's
/// color (or, for one with none at first, to none).
fn color_rows(mut settings: Signal<Settings>, current: &Settings, slots: &[ColorSlot]) -> Element {
    let light = current.theme == Theme::Light;
    let look = crate::appearance::BoardLook::of(current, light);
    rsx! {
        for slot in slots.iter().copied() {
            {
                let chosen = current.colors.get(slot.key()).cloned();
                let unset = chosen.is_none() && slot.none_by_default();
                rsx! {
                    div { class: "setting-row", key: "{slot.key()}",
                        span { class: "setting-label", title: "{slot.about()}", {label_colon(slot.label())} }
                        span { class: "color-controls",
                            input {
                                r#type: "color",
                                class: if unset { "unset" } else { "" },
                                "aria-label": "{slot.label()}",
                                title: "{slot.about()}",
                                value: look.color(slot).unwrap_or_else(|| slot.theme_default(light).to_string()),
                                oninput: move |event| {
                                    settings.write().colors.insert(slot.key().to_string(), event.value());
                                },
                            }
                            button {
                                r#type: "button",
                                disabled: chosen.is_none(),
                                title: if slot.none_by_default() { tr!("No border") } else { tr!("Back to the theme's color") },
                                onclick: move |_| {
                                    settings.write().colors.remove(slot.key());
                                },
                                if slot.none_by_default() { {trc!("border", "None")} } else { {tr!("Default")} }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// A size in percent as a choice shows it: "90%", "100% (normal)".
fn size_percent(size: u32) -> String {
    let percent = crate::i18n::percent(&size.to_string());
    if size == 100 {
        // i18n: {percent} is "100%": the size things have at first
        tr!("{percent} (normal)", percent)
    } else {
        percent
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
            span { class: "setting-label", title: "{title}", {label_colon(label)} }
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
                        {size_percent(size)}
                    }
                }
            }
        }
    }
}

fn appearance_settings(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    let notes_place = current.layout.clone().sanitized().notes_place();
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Language:")} }
            select {
                onchange: move |event| {
                    let value = event.value();
                    settings.write().language = (value != "system").then_some(value);
                },
                option {
                    value: "system",
                    selected: current.language.is_none(),
                    // i18n: The Language setting's choice that follows the
                    // system's language.
                    {tr!("The system's")}
                }
                for language in crate::i18n::Language::ALL {
                    option {
                        value: language.code(),
                        selected: current.language.as_deref() == Some(language.code()),
                        "{language.name()}"
                    }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Theme:")} }
            select {
                onchange: move |event| {
                    settings.write().theme = match event.value().as_str() {
                        "light" => Theme::Light,
                        "system" => Theme::System,
                        _ => Theme::Dark,
                    };
                },
                for (theme, name) in [
                    (Theme::Dark, trc!("theme", "Dark")),
                    (Theme::Light, trc!("theme", "Light")),
                    (Theme::System, tr!("Follow the system")),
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
            span { class: "setting-label", {tr!("Who played each tile:")} }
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
            // i18n: TW, DW, TL, DL: the board's labels for triple word, double word, triple letter and double letter squares
            label: tr!("Label premium squares (TW, DW, TL, DL)"),
            checked: current.premium_labels,
            onchange: move |checked| settings.write().premium_labels = checked,
        }
        label { class: "setting-row",
            span {
                class: "setting-label",
                // i18n: Keep the examples' coordinates (8D, D8, H4, 4H) as they are.
                title: tr!("How the board's edges, moves and squares are written, and how typed moves are read: Standard numbers the rows and letters the columns (8D across, D8 down); French letters the rows and numbers the columns (H4 across, 4H down). Automatic is French for games in a French word list, Standard for the others. Saved games, positions and share links are always standard."),
                {tr!("Coordinates:")}
            }
            select {
                onchange: move |event| {
                    let value = event.value();
                    settings.write().coordinates = CoordinateStyle::ALL
                        .into_iter()
                        .find(|style| style.attribute() == value)
                        .unwrap_or_default();
                },
                for style in CoordinateStyle::ALL {
                    option {
                        value: style.attribute(),
                        selected: style == current.coordinates,
                        "{style.name()}"
                    }
                }
            }
        }
        CheckSetting {
            label: tr!("Label rows with letters and columns with numbers"),
            // i18n: Keep "8D" and "D8" as they are.
            title: tr!("Rows A, B, C… down the side of the board and columns 1, 2, 3… across the top, rather than the other way round, with standard coordinates too (French coordinates label them so anyway). Moves keep their standard coordinates (8D across, D8 down)."),
            checked: current.letter_rows,
            onchange: move |checked| settings.write().letter_rows = checked,
        }
        CheckSetting {
            label: tr!("Show a play's score on the board"),
            title: tr!("A bubble with the score of the play put down, or picked in a list, on its first tile"),
            checked: current.score_badges,
            onchange: move |checked| settings.write().score_badges = checked,
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("How empty premium squares look: filled with their bonuses' colors, or plain, as the other squares, always or only while the heat map shows (then without their labels too)"), {tr!("Premium squares:")} }
            select {
                onchange: move |event| {
                    let value = event.value();
                    let style = PremiumStyle::ALL
                        .into_iter()
                        .find(|style| style.attribute() == value)
                        .unwrap_or_default();
                    settings.write().premium_style = style;
                },
                for style in PremiumStyle::ALL {
                    option {
                        value: style.attribute(),
                        selected: style == current.premium_style,
                        "{style.label()}"
                    }
                }
            }
        }
        h4 { class: "settings-subhead", {tr!("Tiles")} }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Tiles:")} }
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
        CheckSetting {
            label: tr!("Letter scores (subscripts) on the tiles"),
            title: tr!("Each tile's letter score, small in its corner, on the board and the rack"),
            checked: current.tile_values,
            onchange: move |checked| settings.write().tile_values = checked,
        }
        {color_rows(settings, current, &ColorSlot::TILES)}
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Tiles' font:")} }
            select {
                title: tr!("The typeface of the letters and scores on the tiles"),
                onchange: move |event| {
                    let value = event.value();
                    let font = TileFont::ALL
                        .into_iter()
                        .find(|font| font.attribute() == value)
                        .unwrap_or_default();
                    settings.write().tile_font = font;
                },
                for font in TileFont::ALL {
                    option {
                        value: font.attribute(),
                        selected: font == current.tile_font,
                        "{font.label()}"
                    }
                }
            }
        }
        {percent_select(
            tr!("Tile letters' size"),
            tr!("The size of the letters on the tiles, on the board and the rack"),
            &TILE_TEXT_SIZES,
            current.tile_text_size,
            move |size| settings.write().tile_text_size = size,
        )}
        {percent_select(
            tr!("Rack size"),
            tr!("The size of the rack's tiles, the field the rack is typed in, and the buttons beside them"),
            &RACK_SIZES,
            current.rack_size,
            move |size| settings.write().rack_size = size,
        )}
        label { class: "setting-row",
            span { class: "setting-label", title: crate::shortcuts::keys_in_text(tr!("The order a new rack's tiles show in, and the one Sort (Ctrl+K) puts them in; each group is alphabetical")), {tr!("Rack order:")} }
            select {
                onchange: move |event| {
                    let value = event.value();
                    settings.write().rack_sort = crate::state::RackSort::ALL
                        .into_iter()
                        .find(|sort| sort.value() == value)
                        .unwrap_or_default();
                },
                for sort in crate::state::RackSort::ALL {
                    option { value: sort.value(), selected: sort == current.rack_sort, "{sort.label()}" }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("Where the rack's blanks go when it is sorted"), {tr!("Blanks on the rack:")} }
            select {
                onchange: move |event| settings.write().rack_blanks_first = event.value() == "first",
                option { value: "last", selected: !current.rack_blanks_first, {trc!("place on the rack", "Last")} }
                option { value: "first", selected: current.rack_blanks_first, {trc!("place on the rack", "First")} }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("How a blank's letter shows on the board"), {tr!("Blanks' letters:")} }
            select {
                onchange: move |event| settings.write().blank_lowercase = event.value() == "lower",
                option { value: "lower", selected: current.blank_lowercase, {tr!("Lower case (e)")} }
                option { value: "upper", selected: !current.blank_lowercase, {tr!("Upper case (E)")} }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("How a blank on the board is marked: in the colors of Blank letters and Blank mark, below"), {tr!("Blanks marked:")} }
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
        if matches!(current.blank_mark, BlankMark::InsetSquare | BlankMark::ThinCircle) {
            {percent_select(
                tr!("Blank mark thickness"),
                tr!("How thick the line of a blank's inset square or circle is"),
                &BLANK_MARK_WIDTHS,
                current.blank_mark_width,
                move |width| settings.write().blank_mark_width = width,
            )}
        }
        h4 { class: "settings-subhead", {tr!("Colors")} }
        p { class: "grid-note muted",
            {tr!("The accent, blue at first, colors outlines, the tab shown, buttons and links; the text on it turns black or white, whichever reads better. Each player's color, blue and green at first, colors their score box (with a wash over it while they are to move), fills their tiles in an endgame line or a threat, and marks who played each tile.")}
        }
        {color_rows(settings, current, &ColorSlot::APP)}
        button {
            class: "grid-button",
            r#type: "button",
            disabled: !ColorSlot::ALL.iter().any(|slot| current.colors.contains_key(slot.key())),
            title: tr!("Every color back to the theme's, the tiles' and the heat map's too"),
            onclick: move |_| settings.write().colors.clear(),
            {tr!("Default colors")}
        }
        h4 { class: "settings-subhead", {tr!("Text and panels")} }
        {text_size_select(settings, current, crate::layout::PanelId::Engine, tr!("Engine text"))}
        {text_size_select(settings, current, crate::layout::PanelId::Scores, tr!("Score boxes' text"))}
        {text_size_select(settings, current, crate::layout::PanelId::Notes, tr!("Note text"))}
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Anagram Search text:")} }
            select {
                title: crate::shortcuts::keys_in_text(tr!("In Anagram Search, Ctrl+= and Ctrl+− change it too, and Ctrl+0 puts it back")),
                onchange: move |event| {
                    if let Ok(size) = event.value().parse::<u32>() {
                        settings.write().set_anagram_text_size(size);
                    }
                },
                for size in (PANEL_TEXT_SIZES.0..=PANEL_TEXT_SIZES.1).step_by(10) {
                    option {
                        value: "{size}",
                        selected: size == current.anagram_text_size,
                        {size_percent(size)}
                    }
                }
            }
        }
        CheckSetting {
            label: tr!("Hide the unseen tiles"),
            title: tr!("Take the unseen tiles' panel out of the window, to track them yourself"),
            checked: current.hide_unseen,
            onchange: move |checked| settings.write().hide_unseen = checked,
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Unseen tiles show as:")} }
            select {
                title: tr!("The unseen tiles written out as letters, each letter with its count, or the whole tile set with the tiles seen greyed out"),
                onchange: move |event| {
                    let value = event.value();
                    settings.write().unseen_view = UnseenView::ALL
                        .into_iter()
                        .find(|view| view.attribute() == value)
                        .unwrap_or_default();
                },
                for view in UnseenView::ALL {
                    option {
                        value: view.attribute(),
                        selected: view == current.unseen_view,
                        "{view.label()}"
                    }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Unseen vowel/consonant text:")} }
            select {
                title: tr!("The size of the text over the unseen tiles: how many are unseen and in the bag, and how many are vowels and consonants. The tiles' own letters fit their panel, between the minimum and maximum sizes below."),
                onchange: move |event| {
                    if let Ok(size) = event.value().parse::<u32>() {
                        settings.write().unseen_text_size = size;
                    }
                },
                for size in UNSEEN_TEXT_SIZES {
                    option {
                        value: "{size}",
                        selected: size == current.unseen_text_size,
                        {size_percent(size)}
                    }
                }
            }
        }
        NumberSetting {
            label: tr!("Unseen tiles' minimum size (px)"),
            title: tr!("The unseen tiles shrink to fit their panel down to this size, and scroll past it"),
            value: current.unseen_min_px as f64,
            min: crate::state::UNSEEN_PX_RANGE.0 as f64,
            max: crate::state::UNSEEN_PX_RANGE.1 as f64,
            onchange: move |px: f64| {
                let mut settings = settings.write();
                settings.unseen_min_px = px as u32;
                settings.unseen_max_px = settings.unseen_max_px.max(px as u32);
            },
        }
        NumberSetting {
            label: tr!("Unseen tiles' maximum size (px)"),
            title: tr!("The unseen tiles grow to fill their panel up to this size, as the bag empties"),
            value: current.unseen_max_px as f64,
            min: crate::state::UNSEEN_PX_RANGE.0 as f64,
            max: crate::state::UNSEEN_PX_RANGE.1 as f64,
            onchange: move |px: f64| {
                let mut settings = settings.write();
                settings.unseen_max_px = px as u32;
                settings.unseen_min_px = settings.unseen_min_px.min(px as u32);
            },
        }
        CheckSetting {
            label: tr!("Blanks first in the unseen tiles"),
            title: tr!("The unseen blanks before the letters, rather than after them"),
            checked: current.unseen_blanks_first,
            onchange: move |checked| settings.write().unseen_blanks_first = checked,
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Unseen tiles' font:")} }
            select {
                title: tr!("The typeface of the unseen tiles' letters"),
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
            label: tr!("Unseen tiles in bold"),
            checked: current.unseen_bold,
            onchange: move |checked| settings.write().unseen_bold = checked,
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Column spacing:")} }
            select {
                title: tr!("The room between the columns of the Moves, Sim, Infer and PEG tables"),
                onchange: move |event| {
                    if let Ok(spacing) = event.value().parse::<u32>() {
                        settings.write().column_spacing = spacing;
                    }
                },
                for spacing in COLUMN_SPACINGS {
                    option {
                        value: "{spacing}",
                        selected: spacing == current.column_spacing,
                        {pixels(spacing, spacing == DEFAULT_COLUMN_SPACING)}
                    }
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Report width:")} }
            select {
                title: tr!("How wide a Summary tab and a player's report are: wider only where a table needs more to show all it holds"),
                onchange: move |event| {
                    if let Ok(width) = event.value().parse::<u32>() {
                        settings.write().report_width = width;
                    }
                },
                for width in REPORT_WIDTHS {
                    option {
                        value: "{width}",
                        selected: width == current.report_width,
                        {pixels(width, width == DEFAULT_REPORT_WIDTH)}
                    }
                }
            }
        }
        CheckSetting {
            label: tr!("Hide the notes"),
            title: tr!("Hide the Notes panel. Shown again, it goes back under the unseen tiles; drag it by its title to put it anywhere else."),
            checked: notes_place == NotesPlace::Hidden,
            onchange: move |hide: bool| {
                let mut layout = settings.read().layout.clone().sanitized();
                layout.place_notes(if hide { NotesPlace::Hidden } else { NotesPlace::UnderUnseen });
                settings.write().layout = layout;
            },
        }
        CheckSetting {
            // i18n: $3 is typed as it is, in a note.
            label: tr!("Scores with $3 in notes"),
            title: tr!("When $3 and Tab write the 3rd play in the list in a note, write its score too: 13C HAT 24"),
            checked: current.note_play_scores,
            onchange: move |checked| settings.write().note_play_scores = checked,
        }
        button {
            class: "grid-button",
            r#type: "button",
            title: tr!("The panels back where they were at first, at their first sizes"),
            onclick: move |_| settings.write().layout = crate::layout::Layout::default(),
            {tr!("Reset layout")}
        }
    }
}

/// Settings ▸ Zen mode: whether it is on, and what it shows.
fn zen_settings(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    rsx! {
        CheckSetting {
            label: tr!("Zen mode"),
            title: crate::shortcuts::keys_in_text(tr!("The board, the rack and the scores alone, without the menus, the analysis and the other panels (Ctrl+Shift+Z, or Leave zen in its corner, brings them back). In zen, Enter on the board plays the move put down.")),
            checked: current.zen,
            onchange: move |checked| state.set_zen(checked),
        }
        CheckSetting {
            label: tr!("Show the scores"),
            title: tr!("Each player's name and score, and whose turn it is"),
            checked: current.zen_scores,
            onchange: move |checked| settings.write().zen_scores = checked,
        }
        CheckSetting {
            label: tr!("Show the clocks"),
            title: tr!("In a game on clocks, each player's time left, under their score"),
            checked: current.zen_clocks,
            onchange: move |checked| settings.write().zen_clocks = checked,
        }
        CheckSetting {
            label: tr!("Show the tiles in the bag"),
            title: tr!("How many tiles are left to draw, under the rack"),
            checked: current.zen_bag,
            onchange: move |checked| settings.write().zen_bag = checked,
        }
        CheckSetting {
            label: tr!("Light the last move"),
            title: tr!("The last move's tiles in their own color, as outside zen"),
            checked: current.zen_last_move,
            onchange: move |checked| settings.write().zen_last_move = checked,
        }
        CheckSetting {
            label: tr!("Show the board's labels"),
            title: tr!("The letters and numbers along the board's edges"),
            checked: current.zen_coordinates,
            onchange: move |checked| settings.write().zen_coordinates = checked,
        }
        CheckSetting {
            label: tr!("Show the unseen tiles"),
            title: tr!("The tiles you can't see, under the rack"),
            checked: current.zen_unseen,
            onchange: move |checked| settings.write().zen_unseen = checked,
        }
        CheckSetting {
            label: tr!("Zen in games against MAGPIE"),
            title: tr!("Turn zen mode on as each game against MAGPIE starts"),
            checked: current.zen_against_magpie,
            onchange: move |checked| settings.write().zen_against_magpie = checked,
        }
    }
}

/// A size in pixels as a choice shows it: "12 px", "16 px (normal)".
fn pixels(size: u32, normal: bool) -> String {
    if normal {
        // i18n: {size} is a number of pixels, the size things have at first
        tr!("{size} px (normal)", size)
    } else {
        // i18n: {size} is a number of pixels
        tr!("{size} px", size)
    }
}

/// A panel's text size, as a row of its own.
fn text_size_select(
    mut settings: Signal<Settings>,
    current: &Settings,
    panel: crate::layout::PanelId,
    name: &str,
) -> Element {
    let shown = current.panel_text_size(panel);
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", {label_colon(name)} }
            select {
                title: crate::shortcuts::keys_in_text(tr!("Ctrl+= and Ctrl+− change the size of the panel clicked last, Ctrl+0 puts it back")),
                onchange: move |event| {
                    if let Ok(size) = event.value().parse::<u32>() {
                        settings.write().set_panel_text_size(panel, size);
                    }
                },
                for size in (PANEL_TEXT_SIZES.0..=PANEL_TEXT_SIZES.1).step_by(10) {
                    option {
                        value: "{size}",
                        selected: size == shown,
                        {size_percent(size)}
                    }
                }
            }
        }
    }
}

/// Settings ▸ History: what the history shows of each move.
fn history_settings(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    rsx! {
        {text_size_select(settings, current, crate::layout::PanelId::History, tr!("History text"))}
        CheckSetting {
            label: tr!("Scores and running totals"),
            title: tr!("Each play's score, and each player's total after it, beside the play"),
            checked: current.history_scores,
            onchange: move |checked| settings.write().history_scores = checked,
        }
        label { class: "setting-row",
            span {
                class: "setting-label",
                title: tr!("The grade marks beside the plays: ?? a blunder, ? a mistake, ?! an inaccuracy, ! and !! brilliancies"),
                {tr!("Grade marks:")}
            }
            select {
                onchange: move |event| {
                    settings.write().grade_marks = match event.value().as_str() {
                        "all" => crate::state::HistoryGrades::All,
                        "off" => crate::state::HistoryGrades::Off,
                        _ => crate::state::HistoryGrades::Analyzed,
                    };
                },
                for (mode, value, name) in [
                    (crate::state::HistoryGrades::Analyzed, "analyzed", tr!("Only for the players Analyze game analyzed")),
                    (crate::state::HistoryGrades::All, "all", tr!("On every play graded")),
                    (crate::state::HistoryGrades::Off, "off", trc!("setting", "Off")),
                ]
                {
                    option { value, selected: mode == current.grade_marks, "{name}" }
                }
            }
        }
        CheckSetting {
            label: tr!("Racks under the plays"),
            title: tr!("Each play's rack on a line under it; off, the history is more compact"),
            checked: current.history_racks,
            onchange: move |checked| settings.write().history_racks = checked,
        }
        CheckSetting {
            label: tr!("Show MAGPIE's racks in games against it"),
            title: tr!("In a game against MAGPIE, the history shows the racks MAGPIE played from and the tiles it exchanged; off, they stay hidden, as across a board"),
            checked: current.magpie_racks,
            onchange: move |checked| settings.write().magpie_racks = checked,
        }
        CheckSetting {
            label: tr!("Hide upcoming moves"),
            title: tr!("Hide the moves after the position shown, and the racks after them"),
            checked: current.hide_spoilers,
            onchange: move |checked| {
                settings.write().hide_spoilers = checked;
                // The turn's analysis is kept apart with spoilers hidden.
                let at = *state.cursor.read();
                state.go_to(at);
            },
        }
    }
}

fn game_settings(state: AppState, current: &Settings, advanced: bool) -> Element {
    let mut settings = state.settings;
    if advanced {
        return rsx! {
            {pool_shift_setting(state, current)}
        };
    }
    rsx! {
        // The default lexicon is chosen in Lexicons.
        div { class: "setting-row",
            span { class: "setting-label", title: tr!("New games use this lexicon, as well as games and positions that don't specify a lexicon"), {tr!("Default lexicon:")} }
            // One cell for the name and its button, so the rows after
            // keep their columns.
            span { class: "setting-pair",
                span { class: "strong", "{current.lexicon}" }
                button {
                    r#type: "button",
                    title: tr!("Choose the default lexicon in the Lexicons window"),
                    onclick: move |_| state.open_lexicons(),
                    {tr!("Change in Lexicons…")}
                }
            }
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("The game's rule decides what a play challenged that stood records: under double challenge (NWL), the challenger losing their turn (✗ turn, on the game's last play); under challenge bonus (CSW), the bonus. Games against MAGPIE keep the rule they started with."), {tr!("Challenge rule:")} }
            crate::components::dialogs::ChallengeRuleSelect { lexicon: current.lexicon.clone() }
        }
        p { class: "grid-note muted small", "{crate::components::dialogs::challenge_rule_note(current, &current.lexicon)}" }
        NumberSetting {
            label: tr!("Challenge bonus"),
            title: tr!("The points a play challenged unsuccessfully gets under a bonus rule: the chip on the play shown in the history, and a play's right-click menu, in the history and in Moves; 0 turns the bonus off. Double challenge gives none: the challenger loses a turn instead."),
            value: current.challenge_bonus as f64,
            min: 0.0,
            max: 100.0,
            onchange: move |points: f64| settings.write().challenge_bonus = points as u32,
        }
        CheckSetting {
            label: tr!("Draw a random rack after each commit"),
            title: tr!("Once a move is committed, the next player gets a random rack from the unseen tiles, as Random rack draws, when the record has none for them; not in a game against MAGPIE, which deals its own"),
            checked: current.random_rack_after_commit,
            onchange: move |checked| settings.write().random_rack_after_commit = checked,
        }
        label { class: "setting-row",
            span {
                class: "setting-label",
                title: tr!("Clicking a played tile shows the definitions of the words through it, across and down. Import a lexicon's definitions in Lexicons."),
                {tr!("Show definitions:")}
            }
            select {
                onchange: move |event| {
                    let value = event.value();
                    settings.write().show_definitions = ShowDefinitions::ALL
                        .into_iter()
                        .find(|when| when.key() == value)
                        .unwrap_or_default();
                },
                for when in ShowDefinitions::ALL {
                    option {
                        value: when.key(),
                        selected: when == current.show_definitions,
                        "{when.label()}"
                    }
                }
            }
        }
    }
}

fn lookup_settings(state: AppState, current: &Settings, advanced: bool) -> Element {
    if advanced {
        return rsx! {
            if crate::platform::WEB {
                CheckSetting {
                    label: tr!("Use word maps"),
                    title: tr!("Faster move generation in English lexica. Each is built in this browser and kept in its storage, about 50 to 180 MB. Build them in Lexicons."),
                    checked: current.web_wordmaps,
                    onchange: move |checked| state.set_web_wordmaps(checked),
                }
                CheckSetting {
                    label: tr!("Build word maps automatically"),
                    title: tr!("While word maps are used, a game shown in an English lexicon without one builds it, saying so: move generation and sims about 3 times as fast, for about 50 to 180 MB of this browser's storage. Off by default on a phone or tablet."),
                    checked: current.build_wordmaps,
                    onchange: move |checked| state.set_build_wordmaps(checked),
                }
            } else {
                CheckSetting {
                    label: tr!("Use word maps"),
                    title: tr!("Faster move generation, for a few hundred MB of disk and memory per lexicon: a lexicon's word map is used whenever it is built. Lexicons builds or deletes them."),
                    checked: current.wordmaps,
                    onchange: move |checked| state.set_wordmaps(checked),
                }
                CheckSetting {
                    label: tr!("Build word maps automatically"),
                    title: tr!("While word maps are used, a game started or opened in a lexicon without one (or whose word map was deleted) builds it, saying so: move generation and sims about 3 times as fast, for about 50 to 520 MB of disk per lexicon."),
                    checked: current.build_wordmaps,
                    onchange: move |checked| state.set_build_wordmaps(checked),
                }
            }
        };
    }
    rsx! {
        // The opening books are the desktop app's.
        if !crate::platform::WEB {
            CheckSetting {
                label: "Use opening books",
                title: "A sim of a position the lexicon's opening book has (a game's first move) shows the results simulated ahead of time, when the book is downloaded and was made for the game's lexicon, board and rules. Download books in Lexicons (CSW24, about 1.3 GB).",
                checked: current.opening_book,
                onchange: move |checked| state.set_opening_book(checked),
            }
        }
    }
}

fn analyze_settings(mut settings: Signal<Settings>, current: &Settings, advanced: bool) -> Element {
    if advanced {
        return rsx! {
            h4 { class: "settings-subhead", {tr!("Analyze game")} }
            NumberSetting {
                label: tr!("Solve pre-endgames up to (tiles in the bag)"),
                title: tr!("Bigger bags are simulated. Each tile more makes a solve slower; 0 simulates every pre-endgame"),
                value: current.analysis_peg_max_bag as f64,
                min: 0.0,
                max: crate::game_analysis::PEG_MAX_BAG as f64,
                onchange: move |tiles: f64| settings.write().analysis_peg_max_bag = tiles as u32,
            }
            label { class: "setting-row",
                span { class: "setting-label", title: tr!("Win or loss: a move that keeps the result is optimal however many points it costs, and one that loses it is a blunder. Exact spread also sizes a mistake that keeps the result by the points it costs, as the win % scale at 2.26 points a percent: up to 7 an inaccuracy, up to 16 a mistake, more a blunder"), {tr!("Grade endgames on:")} }
                select {
                    onchange: move |event| settings.write().analysis_endgame_spread = event.value() == "spread",
                    option { value: "result", selected: !current.analysis_endgame_spread, {tr!("Win or loss")} }
                    option { value: "spread", selected: current.analysis_endgame_spread, {tr!("Exact spread")} }
                }
            }
            CheckSetting {
                label: tr!("Reuse my sims"),
                title: tr!("A turn you simulated yourself, at the plies Simulation sets, is graded by your sim rather than simulated again, if your sim has the move played (spoilers hidden or not). Off, Analyze game simulates it, and its sim replaces yours"),
                checked: current.analysis_reuse_sim,
                onchange: move |on| settings.write().analysis_reuse_sim = on,
            }
            CheckSetting {
                label: "Reuse my pre-endgame solves",
                title: tr!("A turn whose pre-endgame you solved yourself is graded by your solve rather than solved again, if it has the move played (and, with Ignore spread off, ran to its end). Off, Analyze game solves it, and its solve replaces yours"),
                checked: current.analysis_reuse_peg,
                onchange: move |on| settings.write().analysis_reuse_peg = on,
            }
            CheckSetting {
                label: tr!("Reuse my endgame solves"),
                title: tr!("A turn whose endgame you solved yourself is graded by your solve rather than solved again, if it has the move played. Off, Analyze game solves it, and its solve replaces yours"),
                checked: current.analysis_reuse_endgame,
                onchange: move |on| settings.write().analysis_reuse_endgame = on,
            }
            CheckSetting {
                label: tr!("Mistakes summary under the history"),
                title: tr!("What each player's moves lost and the bingos they missed, under the history of a game analyzed; hidden, its heading has Show"),
                checked: current.summary_history,
                onchange: move |on| settings.write().summary_history = on,
            }
            CheckSetting {
                label: tr!("Win % graph under the history's summary"),
                title: tr!("The first player's win % after each turn, under the history's analysis summary; hidden, the graph's heading has Show"),
                checked: current.win_graph_history,
                onchange: move |on| settings.write().win_graph_history = on,
            }
            CheckSetting {
                label: tr!("Win % graph in reports"),
                title: tr!("The first player's win % after each turn, under a game's turns in an analysis report; hidden, the graph's heading has Show"),
                checked: current.win_graph_report,
                onchange: move |on| settings.write().win_graph_report = on,
            }
            h4 { class: "settings-subhead", {tr!("Playing against MAGPIE")} }
            {magpie_search_settings(settings, current, true)}
        };
    }
    rsx! {
        h4 { class: "settings-subhead", {tr!("Going through a game")} }
        label { class: "setting-row",
            span {
                class: "setting-label",
                title: tr!("What happens by itself when you step to a turn of a game (with the arrows, or by clicking the history) that no analysis has been run on yet"),
                {tr!("On stepping to a turn not yet analyzed:")}
            }
            select {
                onchange: move |event| {
                    settings.write().auto_analyze = match event.value().as_str() {
                        "generate" => AutoAnalyze::Generate,
                        "search" => AutoAnalyze::Search,
                        _ => AutoAnalyze::Off,
                    };
                },
                for (mode, value, name) in [
                    (AutoAnalyze::Off, "off", tr!("Nothing: analyze it yourself")),
                    (AutoAnalyze::Generate, "generate", tr!("List its moves")),
                    (AutoAnalyze::Search, "search", tr!("Simulate it, or solve its endgame or pre-endgame")),
                ]
                {
                    option { value, selected: mode == current.auto_analyze, "{name}" }
                }
            }
        }
        h4 { class: "settings-subhead", {tr!("Analyze game")} }
        CheckSetting {
            label: tr!("Show each turn as it is analyzed"),
            title: tr!("Go to each turn as Analyze game reaches it, with its sim or solve in the Engine panel, while you stay on the turn it last showed. Off, the board stays where you leave it"),
            checked: current.analysis_follow,
            onchange: move |on| settings.write().analysis_follow = on,
        }
        NumberSetting {
            label: tr!("Seconds a simulated turn"),
            title: tr!("The sim's time for each turn that uses simulation, without RLAMC"),
            value: current.review_seconds as f64,
            min: 1.0,
            max: 3600.0,
            onchange: move |seconds: f64| settings.write().review_seconds = seconds as u64,
        }
        NumberSetting {
            label: "Seconds a simulated turn with RLAMC",
            title: tr!("The sim's time for each turn that uses RLAMC, which needs longer than MC or LAMC"),
            value: current.analysis_rlamc_seconds as f64,
            min: 1.0,
            max: 86400.0,
            onchange: move |seconds: f64| settings.write().analysis_rlamc_seconds = seconds as u64,
        }
        NumberSetting {
            label: tr!("Seconds a pre-endgame"),
            title: tr!("The pre-endgame solver's time for each turn it solves"),
            value: current.analysis_peg_seconds as f64,
            min: 1.0,
            max: 86400.0,
            onchange: move |seconds: f64| settings.write().analysis_peg_seconds = seconds as u64,
        }
        NumberSetting {
            label: tr!("Seconds an endgame"),
            title: tr!("The endgame solver's time for each turn with the bag empty; 0 means unlimited"),
            value: current.analysis_endgame_seconds as f64,
            min: 0.0,
            max: 86400.0,
            onchange: move |seconds: f64| settings.write().analysis_endgame_seconds = seconds as u64,
        }
        SimMethodSetting {
            title: tr!("RLAMC's settings are in Settings ▸ RLAMC"),
            plan: current.analysis_method,
            bag: current.analysis_rlamc_bag,
            onplan: move |plan| settings.write().analysis_method = plan,
            onbag: move |tiles| settings.write().analysis_rlamc_bag = tiles,
        }
        CheckSetting {
            label: tr!("Size each mistake: inaccuracy, mistake, blunder"),
            title: tr!("Macondo's scale: up to 3% win lost is an inaccuracy, up to 7% a mistake, more a blunder; the summary adds the mistake index. Off, each is just a mistake"),
            checked: current.analysis_sized,
            onchange: move |on| settings.write().analysis_sized = on,
        }
        h4 { class: "settings-subhead", {tr!("Playing against MAGPIE")} }
        CheckSetting {
            label: tr!("Allow user phonies: MAGPIE decides whether to challenge"),
            title: "Nothing says a play of yours is a phony before MAGPIE has had its say, and MAGPIE challenges one off only when that is worth more to it than letting it stand, as its play chooser judges; off, MAGPIE challenges every phony. The void rule refuses phonies either way",
            checked: current.magpie_hidden_phonies,
            onchange: move |checked| settings.write().magpie_hidden_phonies = checked,
        }
        CheckSetting {
            label: tr!("Hide the plays' scores in the Moves tab"),
            title: tr!("In a game against MAGPIE, the Moves tab leaves out the plays' scores, to count them yourself; the score on the board has its own setting (Appearance)"),
            checked: current.magpie_hide_scores,
            onchange: move |checked| settings.write().magpie_hide_scores = checked,
        }
        {magpie_clock_settings(settings, current)}
        {magpie_search_settings(settings, current, false)}
    }
}

/// Whether games against MAGPIE are on clocks, and their time and
/// overtime rules.
fn magpie_clock_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        CheckSetting {
            label: tr!("Play on clocks"),
            title: tr!("Each player has a clock that runs on their turns; MAGPIE budgets its time from its own. Off, games are untimed and MAGPIE takes the time its search settings give"),
            checked: current.magpie_clock,
            onchange: move |checked| settings.write().magpie_clock = checked,
        }
        if current.magpie_clock {
            {clock_rule_rows(settings, current)}
        }
    }
}

/// The clocks' rules, a row each: the time a side, the increment, the
/// overtime penalty and its unit, and the overtime that loses. The New game
/// dialog has them too, laid out its own way (new_game.rs).
fn clock_rule_rows(mut settings: Signal<Settings>, current: &Settings) -> Element {
    let penalty_title = if current.magpie_penalty_per_second {
        tr!("At the end of the game, a player over their time on the clock loses this many points for each second, or part of one, over")
    } else {
        tr!("At the end of the game, a player over their time on the clock loses this many points for each minute, or part of one, over")
    };
    rsx! {
        NumberSetting {
            label: tr!("Start time (minutes)"),
            title: tr!("Each player's time on the clock at the start of the game, in minutes: half a minute (30 seconds) at the least. With MAGPIE starting with a different time, this is yours alone."),
            value: current.human_start_minutes(),
            min: crate::play::MIN_CLOCK_MINUTES,
            max: 600.0,
            step: 0.5,
            onchange: move |minutes: f64| {
                settings.write().magpie_clock_minutes = minutes.max(crate::play::MIN_CLOCK_MINUTES)
            },
        }
        CheckSetting {
            label: tr!("MAGPIE starts with a different time"),
            title: tr!("Give MAGPIE a start time of its own, as a handicap for either side; off, both players start with the same time"),
            checked: current.magpie_clock_differs,
            onchange: move |checked: bool| settings.write().set_clock_differs(checked),
        }
        if current.magpie_clock_differs {
            NumberSetting {
                label: tr!("MAGPIE's start time (minutes)"),
                title: tr!("MAGPIE's time on the clock at the start of the game, in minutes: half a minute (30 seconds) at the least. It doesn't change with yours, nor yours with it."),
                value: current.magpie_start_minutes(),
                min: crate::play::MIN_CLOCK_MINUTES,
                max: 600.0,
                step: 0.5,
                onchange: move |minutes: f64| {
                    settings.write().magpie_own_clock_minutes =
                        Some(minutes.max(crate::play::MIN_CLOCK_MINUTES))
                },
            }
        }
        NumberSetting {
            label: tr!("Increment"),
            title: tr!("Seconds added after each move"),
            value: current.magpie_increment as f64,
            min: 0.0,
            max: 600.0,
            onchange: move |seconds: f64| settings.write().magpie_increment = seconds as u32,
        }
        NumberSetting {
            label: tr!("Overtime penalty (points)"),
            title: penalty_title,
            value: current.magpie_overtime_penalty as f64,
            min: 0.0,
            max: 1000.0,
            onchange: move |points: f64| settings.write().magpie_overtime_penalty = points as u32,
        }
        label { class: "setting-row",
            span { class: "setting-label", title: tr!("Whether the overtime penalty is for each minute over, or part of one, or for each second"), {tr!("Overtime penalty for each:")} }
            select {
                onchange: move |event| settings.write().magpie_penalty_per_second = event.value() == "second",
                option { value: "minute", selected: !current.magpie_penalty_per_second, {tr!("Minute, or part of one")} }
                option { value: "second", selected: current.magpie_penalty_per_second, {trc!("unit of time", "Second")} }
            }
        }
        NumberSetting {
            label: tr!("Minutes over that lose the game"),
            title: tr!("A player this many minutes over their time on the clock loses the game there; with 0, a clock that reaches 0:00 loses"),
            value: current.magpie_max_overtime as f64,
            min: 0.0,
            max: 600.0,
            onchange: move |minutes: f64| settings.write().magpie_max_overtime = minutes as u32,
        }
    }
}

/// How MAGPIE searches its moves in a game against it: as Analyze game
/// searches a turn, or with settings of its own, shown under the choice.
fn magpie_search_settings(
    mut settings: Signal<Settings>,
    current: &Settings,
    advanced: bool,
) -> Element {
    let own = current.magpie_search.clone();
    let always_rlamc = current.magpie_rlamc == AutoSwitch::On;
    if advanced {
        return rsx! {
            AutoSwitchSetting {
                label: tr!("MAGPIE infers your rack:"),
                title: tr!("Whether MAGPIE's sims first infer the tiles you kept from your last play. Automatic: when that is likely to help and there is time for it"),
                value: current.magpie_infer,
                onchange: move |value| settings.write().magpie_infer = value,
            }
            AutoSwitchSetting {
                label: tr!("MAGPIE's belief network:"),
                title: tr!("Whether a neural network trained by self-play guesses the tiles you kept, in the pre-endgame and, unless MAGPIE infers your rack is off, in sims. Automatic: in the games it fits (English, on the standard board), when the lexicon's data has the network"),
                value: current.magpie_belief,
                onchange: move |value| settings.write().magpie_belief = value,
            }
            AutoSwitchSetting {
                label: tr!("MAGPIE's opening book:"),
                title: tr!("Whether MAGPIE plays a game's first move from the lexicon's opening book, when it is installed. Automatic: when Settings has opening books on"),
                value: current.magpie_book,
                onchange: move |value| settings.write().magpie_book = value,
            }
            AutoSwitchSetting {
                label: tr!("RLAMC in MAGPIE's sims:"),
                title: tr!("Automatic: in the longer sims late in an untimed game; never on a clock. On: in every sim, each as long as a late one when untimed"),
                value: current.magpie_rlamc,
                onchange: move |value| settings.write().magpie_rlamc = value,
            }
        };
    }
    rsx! {
        MagpieSearchSelect {}
        if current.magpie_own_search {
            if !always_rlamc {
                NumberSetting {
                    label: tr!("MAGPIE's seconds a sim"),
                    title: tr!("MAGPIE's time to sim each move, but for the longer ones late in the game"),
                    value: own.sim_seconds as f64,
                    min: 1.0,
                    max: 3600.0,
                    onchange: move |seconds: f64| settings.write().magpie_search.sim_seconds = seconds as u64,
                }
                CheckSetting {
                    label: tr!("Longer sims late in the game"),
                    title: tr!("Whether MAGPIE sims for longer with few tiles in the bag, and with RLAMC where that is Automatic"),
                    checked: own.method.has_rlamc(),
                    onchange: move |late| settings.write().magpie_search.set_late(late),
                }
            }
            if own.method.changes() && !always_rlamc {
                NumberSetting {
                    label: tr!("Late game max bag size"),
                    title: tr!("The most tiles in the bag at which MAGPIE sims for longer"),
                    value: own.rlamc_bag as f64,
                    min: 0.0,
                    max: 100.0,
                    onchange: move |tiles: f64| settings.write().magpie_search.rlamc_bag = tiles as u32,
                }
            }
            if own.method.has_rlamc() || always_rlamc {
                NumberSetting {
                    label: tr!("MAGPIE's seconds a late sim"),
                    title: tr!("MAGPIE's time for a sim late in the game, or for every sim with RLAMC on"),
                    value: own.rlamc_seconds as f64,
                    min: 1.0,
                    max: 86400.0,
                    onchange: move |seconds: f64| settings.write().magpie_search.rlamc_seconds = seconds as u64,
                }
            }
            NumberSetting {
                label: tr!("MAGPIE's seconds a pre-endgame"),
                title: tr!("MAGPIE's time to solve a pre-endgame, which it does with 4 tiles or fewer in the bag"),
                value: own.peg_seconds as f64,
                min: 1.0,
                max: 86400.0,
                onchange: move |seconds: f64| settings.write().magpie_search.peg_seconds = seconds as u64,
            }
            NumberSetting {
                label: tr!("MAGPIE's seconds an endgame"),
                title: tr!("MAGPIE's time to solve an endgame; 0 means unlimited"),
                value: own.endgame_seconds as f64,
                min: 0.0,
                max: 86400.0,
                onchange: move |seconds: f64| settings.write().magpie_search.endgame_seconds = seconds as u64,
            }
        }
    }
}

/// A choice left to MAGPIE, or set on or off.
#[component]
fn AutoSwitchSetting(
    label: &'static str,
    title: &'static str,
    value: AutoSwitch,
    onchange: EventHandler<AutoSwitch>,
) -> Element {
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", title: "{title}", "{label}" }
            select {
                onchange: move |event| {
                    let chosen = event.value();
                    if let Some(switch) =
                        AutoSwitch::ALL.into_iter().find(|switch| switch.option() == chosen)
                    {
                        onchange.call(switch);
                    }
                },
                for switch in AutoSwitch::ALL {
                    option { value: switch.option(), selected: switch == value, {switch.name()} }
                }
            }
        }
    }
}

/// Whether MAGPIE, playing a game, searches as Analyze game does or with
/// custom settings.
#[component]
fn MagpieSearchSelect() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let own = settings.read().magpie_own_search;
    rsx! {
        label { class: "setting-row",
            span {
                class: "setting-label",
                title: tr!("How long it searches for a move in an untimed game: a sim, longer late in the game, a pre-endgame and an endgame. MAGPIE chooses the rest by itself, such as a sim's plays and plies"),
                {tr!("MAGPIE searches its moves:")}
            }
            select {
                onchange: move |event| settings.write().magpie_own_search = event.value() == "own",
                option { value: "analysis", selected: !own, {tr!("Same as Analysis settings")} }
                option { value: "own", selected: own, {tr!("Custom settings")} }
            }
        }
    }
}

fn session_settings(state: AppState, current: &Settings, advanced: bool) -> Element {
    let mut settings = state.settings;
    let pause_when_hidden = state.pause_when_hidden();
    let automatic = crate::platform::engine_config().budget.threads;
    let cores = std::thread::available_parallelism()
        .map_or(automatic, |cores| cores.get() as u32)
        .max(automatic)
        .max(current.threads);
    if advanced {
        return rsx! {
            if crate::platform::RECORDS_ON_DEMAND {
                NumberSetting {
                    label: tr!("Game tabs whose analyses stay in memory"),
                    title: tr!("The game tabs shown last keep their turns' analyses in memory, so going back to them is instant; the other tabs' are read from disk as their turns are shown"),
                    value: current.tabs_in_memory as f64,
                    min: 1.0,
                    max: 50.0,
                    onchange: move |tabs: f64| settings.write().tabs_in_memory = tabs as u32,
                }
            }
            label { class: "setting-row",
                span { class: "setting-label", {tr!("Redraw a running analysis:")} }
                select {
                    title: tr!("How often a running sim, endgame, PEG or inference redraws its plays and status. The engine reports every 200 ms; redrawing less often keeps the window quick to answer on a slower computer."),
                    onchange: move |event| {
                        if let Ok(every) = event.value().parse::<u32>() {
                            settings.write().analysis_redraw_ms = every;
                        }
                    },
                    for every in crate::state::ANALYSIS_REDRAW_MS {
                        option {
                            value: "{every}",
                            selected: current.analysis_redraw_ms == every,
                            if every == crate::state::DEFAULT_ANALYSIS_REDRAW_MS {
                                {tr!("Every {ms} ms (default)", ms = every)}
                            } else if every == 200 {
                                {tr!("Every {ms} ms (as the engine reports)", ms = every)}
                            } else {
                                {tr!("Every {ms} ms", ms = every)}
                            }
                        }
                    }
                }
            }
            if crate::platform::LINUX && !crate::platform::WEB {
                CheckSetting {
                    label: tr!("Compatible graphics (takes effect when MAGPIE starts again)"),
                    title: tr!("Draw the window through XWayland, without GPU buffers: slower, and animations, resizing and pointing at plays lag. For a window that stays blank or flickers. Always on with NVIDIA's own driver."),
                    checked: current.compatible_graphics,
                    onchange: move |on: bool| settings.write().compatible_graphics = on,
                }
            }
        };
    }
    rsx! {
        label { class: "setting-row",
            span { class: "setting-label", {tr!("Threads:")} }
            select {
                title: tr!("How many threads the engine's sims, inferences and solvers use. More is faster, and leaves less of the computer for other programs."),
                onchange: move |event| {
                    if let Ok(threads) = event.value().parse::<u32>() {
                        state.set_threads(threads);
                    }
                },
                // i18n: {threads} is the number of threads the engine picks by itself
                option { value: "0", selected: current.threads == 0, {tr!("Automatic ({threads})", threads = automatic)} }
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
                label: tr!("Pause analysis while this tab is hidden"),
                checked: pause_when_hidden,
                onchange: move |checked| settings.write().pause_when_hidden = Some(checked),
            }
        } else {
            CheckSetting {
                label: tr!("Check for a new version at startup"),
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
        EngineTab::Solve => SettingsSection::EndgamePeg,
    };
    let chips = match tab {
        EngineTab::Moves => rsx! {
            {plays_chip(state, &current)}
        },
        EngineTab::Sim => rsx! {
            ValueChip {
                name: tr!("Plies"),
                title: tr!("Sim plies: the turns each rollout plays after the play"),
                value: current.plies as f64,
                counted: trn!("{n} ply", "{n} plies", current.plies),
                min: 1.0,
                max: 10.0,
                steps: true,
                onset: move |plies: f64| settings.write().plies = plies as u32,
            }
            {plays_chip(state, &current)}
            ValueChip {
                name: tr!("Time limit"),
                title: tr!("The sim's time limit, in seconds; 0 means unlimited"),
                value: current.sim_seconds as f64,
                // i18n: a time limit in seconds, on a chip
                counted: trn!("{n} s limit", "{n} s limit", current.sim_seconds),
                // i18n: a chip's words for no time limit: the first word shows in bold
                zero: tr!("No limit"),
                min: 0.0,
                max: 86400.0,
                onset: move |seconds: f64| settings.write().sim_seconds = seconds as u64,
            }
            {min_iterations_chip(state, &current)}
            {method_chip(state, &current)}
            crate::heat_map::HeatMapChips {}
            // Plies shown under the play clicked have no columns to count.
            if !current.plies_on_click {
                ValueChip {
                    name: tr!("Plies shown"),
                    title: tr!("How many of the sim's plies the table shows, two columns each, the mean score (P1S) and bingo chance (P1B) of whoever moves for that ply"),
                    value: current.show_plies as f64,
                    counted: trn!("{n} ply shown", "{n} plies shown", current.show_plies),
                    // i18n: a chip's words for showing none of the sim's plies: the first word shows in bold
                    zero: tr!("No plies shown"),
                    min: 0.0,
                    max: 10.0,
                    steps: true,
                    onset: move |plies: f64| settings.write().show_plies = plies as u32,
                }
            }
            OpponentRackChip {}
        },
        // The equity margin is in the Settings window (More); the belief
        // network a click away, in a lexicon that has one.
        EngineTab::Infer => rsx! {
            if crate::lexicons::has_belief_network(&state.game_lexicon()) {
                PillToggle {
                    label: tr!("Belief network"),
                    on: current.infer_belief,
                    title: tr!("Infer with Zeroberry's belief network (a C port of int3/zeroberry's network, by Jez Ng, weights MIT) instead of MAGPIE's own inference. A sim's inference uses it too."),
                    onclick: move |_| {
                        let now = settings.read().infer_belief;
                        settings.write().infer_belief = !now;
                    },
                }
            }
        },
        EngineTab::Threats => rsx! {
            ValueChip {
                name: tr!("Threats shown"),
                title: tr!("How many of the opponent's highest-scoring plays the Threats tab lists"),
                value: current.threat_count as f64,
                counted: trn!("{n} threat", "{n} threats", current.threat_count),
                min: 1.0,
                max: 300.0,
                onset: move |count: f64| {
                    settings.write().threat_count = count as u32;
                    state.find_threats();
                },
            }
        },
        EngineTab::Solve if endgame => rsx! {
            ValueChip {
                name: tr!("Depth"),
                title: tr!("How many moves deep the endgame search goes"),
                value: current.endgame_plies as f64,
                // i18n: an endgame search's depth in moves, on a chip
                counted: trn!("{n} depth", "{n} depth", current.endgame_plies),
                min: 1.0,
                max: 25.0,
                onset: move |plies: f64| settings.write().endgame_plies = plies as u32,
            }
            ValueChip {
                name: tr!("Lines shown"),
                title: tr!("How many of the best lines the solve finds and lists"),
                value: current.endgame_lines as f64,
                counted: trn!("{n} line", "{n} lines", current.endgame_lines),
                min: 1.0,
                max: f64::from(crate::state::ENDGAME_MAX_LINES),
                onset: move |lines: f64| settings.write().endgame_lines = lines as u32,
            }
            ValueChip {
                name: tr!("Time limit"),
                title: tr!("The solve's time limit, in seconds; 0 means unlimited"),
                value: current.endgame_seconds as f64,
                counted: trn!("{n} s limit", "{n} s limit", current.endgame_seconds),
                zero: tr!("No limit"),
                min: 0.0,
                max: 86400.0,
                onset: move |seconds: f64| settings.write().endgame_seconds = seconds as u64,
            }
        },
        EngineTab::Solve => rsx! {
            ValueChip {
                name: tr!("Time limit"),
                title: tr!("The solve's time limit, in seconds; 0 means solve completely, which can take many minutes with more than one tile in the bag"),
                value: current.peg_seconds as f64,
                counted: trn!("{n} s limit", "{n} s limit", current.peg_seconds),
                zero: tr!("No limit"),
                min: 0.0,
                max: 86400.0,
                onset: move |seconds: f64| settings.write().peg_seconds = seconds as u64,
            }
            ValueChip {
                name: tr!("Endgame depth"),
                title: tr!("The depth of the endgames a solve searches; 0 is to the end"),
                value: current.peg_plies as f64,
                // i18n: the pre-endgame solver's endgames, searched this many moves deep
                counted: trn!("{n} move endgames", "{n} move endgames", current.peg_plies),
                // i18n: the pre-endgame solver's endgames searched to the end: the first word shows in bold
                zero: tr!("Full endgames"),
                min: 0.0,
                max: 25.0,
                onset: move |plies: f64| settings.write().peg_plies = plies as u32,
            }
            button {
                class: "value-chip",
                r#type: "button",
                "aria-pressed": current.peg_ignore_spread,
                title: if current.peg_ignore_spread { tr!("The solve looks only for wins and ranks the plays by win %: click to also solve for exact spreads, which break ties in win %") } else { tr!("The solve ranks the plays by win %, their exact average spreads breaking ties: click to look only for wins, which is faster") },
                onclick: move |_| {
                    let now = settings.read().peg_ignore_spread;
                    settings.write().peg_ignore_spread = !now;
                },
                span { class: "chip-unit", {tr!("Ignore spread")} }
                span { class: "chip-value", {on_off(current.peg_ignore_spread)} }
            }
            OpponentRackChip {}
        },
    };
    rsx! {
        div { class: "setting-chips", role: "group", "aria-label": tr!("{section} settings", section = section.name()),
            {chips}
            span { class: "chips-end",
                button {
                    class: "more-settings",
                    r#type: "button",
                    "aria-haspopup": "dialog",
                    // i18n: {section} is a section of the Settings window: Simulation, Inference…
                    title: tr!("Every {section} setting, in the Settings window", section = section.name()),
                    onclick: move |_| dialog.set(Some(Dialog::Settings(section))),
                    {tr!("More")}
                }
                if matches!(tab, EngineTab::Moves | EngineTab::Sim | EngineTab::Solve) {
                    {
                        let open = *state.filter_shown.read() || !state.move_filter.read().trim().is_empty();
                        rsx! {
                            button {
                                class: "quiet filter-chip",
                                r#type: "button",
                                "aria-pressed": open,
                                title: if open { tr!("Clear the filter and hide it (Escape in the filter)").to_string() } else { filter_title(&state.settings.read()) },
                                onclick: move |_| if open { state.close_filter() } else { state.open_filter() },
                                {trc!("noun", "Filter")}
                            }
                        }
                    }
                }
                if tab == EngineTab::Moves {
                    button {
                        class: "quiet clear-list",
                        r#type: "button",
                        disabled: state.choices.read().is_empty(),
                        title: crate::shortcuts::keys_in_text(tr!("Empty the move list; Generate (Ctrl+G) lists the moves again")),
                        onclick: move |_| state.clear_moves(),
                        {tr!("Clear list")}
                    }
                }
            }
        }
    }
}

/// How many plays Moves lists and a sim simulates at the bag's stage
/// here, as a chip: a change is that stage's.
fn plays_chip(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    let stages = current.play_stages();
    let index = current.play_stage_index(state.bag_tiles());
    let stage = stages[index];
    let title = if stages.len() == 1 {
        tr!("How many plays, best by static equity, Moves lists and a sim simulates at every stage of the game; Settings ▸ Move generation sets them for each stage").to_string()
    } else if stage.bag == 0 {
        tr!(
            "How many plays, best by static equity, Moves lists and a sim simulates while the bag holds under {tiles} tiles; Settings ▸ Move generation sets them for each stage",
            tiles = stages[index - 1].bag
        )
    } else {
        tr!(
            "How many plays, best by static equity, Moves lists and a sim simulates while the bag holds {tiles} tiles or more; Settings ▸ Move generation sets them for each stage",
            tiles = stage.bag
        )
    };
    rsx! {
        ValueChip {
            name: trc!("noun", "Plays"),
            title,
            value: stage.plays as f64,
            counted: trn!("{n} play", "{n} plays", stage.plays),
            min: 1.0,
            max: 1000.0,
            onset: move |count: f64| {
                let mut current = settings.write();
                let mut stages = current.play_stages();
                stages[index].plays = count as u32;
                current.play_stages = stages;
            },
        }
    }
}

/// A chip's "on" or "off".
fn on_off(on: bool) -> &'static str {
    if on {
        trc!("setting", "on")
    } else {
        trc!("setting", "off")
    }
}

/// A chip's number: whole, or with its decimals and no trailing zeros.
fn chip_number(value: f64) -> String {
    let text = format!("{value:.2}");
    text.trim_end_matches('0').trim_end_matches('.').to_string()
}

/// A chip's number as it shows: whole, with its thousands set apart, or
/// with its decimals, as the language writes them.
fn chip_text(value: f64) -> String {
    if value.fract() == 0.0 && value >= 0.0 {
        crate::i18n::count(value as u64)
    } else {
        crate::i18n::number_text(&chip_number(value))
    }
}

/// A number setting as a chip, its value with its unit ("5 plies", as
/// `counted` has it, or else `unit`'s first after 1 and its second after
/// any other number; `zero`'s words at 0); a click edits the value in
/// place, kept on Enter or when the field is left (clamped to its range),
/// Escape putting it back.
#[component]
pub fn ValueChip(
    /// The setting's name, for screen readers.
    name: &'static str,
    #[props(default)] title: String,
    value: f64,
    #[props(default)] unit: (&'static str, &'static str),
    /// The value with its unit, as `trn!` fills it in ("5 plies"): the
    /// number shows in bold where it stands, the words around it as the
    /// unit.
    #[props(default)]
    counted: Option<String>,
    /// What the chip says at 0, if not the number: a phrase whose first
    /// word shows in bold ("No limit").
    #[props(default)]
    zero: Option<&'static str>,
    min: f64,
    max: f64,
    #[props(default = 1.0)] step: f64,
    /// Whether − and + beside the chip step the value.
    #[props(default)]
    steps: bool,
    onset: EventHandler<f64>,
) -> Element {
    let mut draft = use_signal(|| None::<String>);
    let number = chip_text(value);
    // The unit's words before the number and after it.
    let (before, after) = match &counted {
        Some(text) => match text.split_once(number.as_str()) {
            Some((before, after)) => (before.trim().to_string(), after.trim().to_string()),
            None => (String::new(), text.clone()),
        },
        None if value == 1.0 => (String::new(), unit.0.to_string()),
        None => (String::new(), unit.1.to_string()),
    };
    let (lead, shown, words, said) = match zero {
        Some(phrase) if value == 0.0 => {
            let (first, rest) = phrase.split_once(' ').unwrap_or((phrase, ""));
            (
                String::new(),
                first.to_string(),
                rest.to_string(),
                phrase.to_string(),
            )
        }
        _ => {
            let said = counted
                .clone()
                .unwrap_or_else(|| format!("{number} {after}"));
            (before.clone(), number.clone(), after.clone(), said)
        }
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
    let chip = rsx! {
        button {
            class: "value-chip",
            r#type: "button",
            title: "{title}",
            // i18n: a setting's chip, for screen readers: "Sim plies: 5 plies"
            "aria-label": tr!("{setting}: {value}", setting = name, value = said),
            onclick: move |_| draft.set(Some(chip_number(value))),
            if !lead.is_empty() {
                span { class: "chip-unit", "{lead}" }
                " "
            }
            span { class: "chip-value", "{shown}" }
            " "
            span { class: "chip-unit", "{words}" }
        }
    };
    let editing = draft.read().clone();
    rsx! {
        if let Some(typed) = editing {
            span { class: "value-chip editing", title: "{title}",
                if !before.is_empty() {
                    span { class: "chip-unit", "{before}" }
                }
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
                span { class: "chip-unit", "{after}" }
            }
        } else if steps {
            span { class: "chip-steps", role: "group", "aria-label": "{name}",
                button {
                    class: "chip-step",
                    r#type: "button",
                    // i18n: {setting} is a setting's name, as "Plies".
                    "aria-label": tr!("{setting}: one fewer", setting = name),
                    disabled: value <= min,
                    onclick: move |_| onset.call((value - step).max(min)),
                    "−"
                }
                {chip}
                button {
                    class: "chip-step",
                    r#type: "button",
                    "aria-label": tr!("{setting}: one more", setting = name),
                    disabled: value >= max,
                    onclick: move |_| onset.call((value + step).min(max)),
                    "+"
                }
            }
        } else {
            {chip}
        }
    }
}

/// An on-or-off setting as a pill, filled when on.
#[component]
pub fn PillToggle(
    #[props(into)] label: String,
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

/// "Known rack:": the opponent's tiles a sim or pre-endgame solve deals them,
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
        // i18n: {player} is the opponent's name
        tr!("Tiles {player} is known to have", player = name)
    } else {
        // i18n: {player} is the opponent's name; {tiles} the tiles of their phonies taken back, such as AEQ
        tr!(
            "Tiles {player} is known to have, those of plays challenged off ({tiles} here), or that the player has seen",
            player = name,
            tiles = known
        )
    };
    rsx! {
        label {
            class: if typed { "value-chip rack-chip typed" } else { "value-chip rack-chip" },
            title: "{title}",
            span { class: "chip-unit", {tr!("Known rack:")} }
            input {
                r#type: "text",
                "aria-label": tr!("Tiles known on {player}'s rack", player = name),
                placeholder: "-",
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
            label: tr!("Sim plies"),
            value: current.plies as f64,
            min: 1.0,
            max: 10.0,
            onchange: move |plies: f64| settings.write().plies = plies as u32,
        }
    }
}

/// How many plays Moves lists and a sim simulates, by stage of the bag:
/// a row for each stage, from the fullest bag, the last from an empty one;
/// a stage can be added, and any but the last removed.
fn num_plays_setting(mut settings: Signal<Settings>, current: &Settings) -> Element {
    let stages = current.play_stages();
    let count = stages.len();
    // A change to stage `index`, kept in order.
    let mut change = move |index: usize, edit: &dyn Fn(&mut crate::state::PlayStage)| {
        let mut current = settings.write();
        let mut stages = current.play_stages();
        if let Some(stage) = stages.get_mut(index) {
            edit(stage);
        }
        current.play_stages = stages;
    };
    rsx! {
        div { class: "setting-row play-stages",
            span {
                class: "setting-label",
                title: tr!("How many plays Moves lists and a sim simulates, by how many tiles the bag holds"),
                {trc!("noun", "Plays:")}
            }
            div { class: "play-stage-list",
                for (index, stage) in stages.iter().copied().enumerate() {
                    div { key: "{index}-{stage.bag}", class: "play-stage",
                        for (at, piece) in sentence_pieces(stage_sentence(index, count)).into_iter().enumerate() {
                            match piece {
                                SentencePiece::Words(words) => rsx! {
                                    span { key: "{at}", class: "muted", "{words}" }
                                },
                                SentencePiece::Field(field) if field == "plays" => rsx! {
                                    input {
                                        key: "{at}",
                                        r#type: "number",
                                        "aria-label": trc!("noun", "Plays"),
                                        min: "1",
                                        max: "1000",
                                        value: "{stage.plays}",
                                        onchange: move |event| {
                                            if let Ok(plays) = event.value().trim().parse::<u32>() {
                                                change(index, &|stage| stage.plays = plays.clamp(1, 1000));
                                            }
                                        },
                                    }
                                },
                                SentencePiece::Field(_) => rsx! {
                                    input {
                                        key: "{at}",
                                        r#type: "number",
                                        "aria-label": tr!("Tiles in the bag"),
                                        min: "1",
                                        max: "200",
                                        value: "{stage.bag}",
                                        onchange: move |event| {
                                            if let Ok(bag) = event.value().trim().parse::<u32>() {
                                                change(index, &|stage| stage.bag = bag.clamp(1, 200));
                                            }
                                        },
                                    }
                                },
                            }
                        }
                        if index + 1 < count {
                            button {
                                class: "stage-remove",
                                title: tr!("Remove this stage"),
                                "aria-label": tr!("Remove this stage"),
                                onclick: move |_| {
                                    let mut current = settings.write();
                                    let mut stages = current.play_stages();
                                    stages.remove(index);
                                    current.play_stages = stages;
                                },
                                "×"
                            }
                        }
                    }
                }
                div { class: "play-stage-actions",
                    button {
                        title: tr!("Add a stage, for a fuller bag than the first"),
                        onclick: move |_| {
                            let mut current = settings.write();
                            let mut stages = current.play_stages();
                            let first = stages[0];
                            let bag = if stages.len() == 1 { crate::state::LATE_BAG } else { (first.bag + 10).min(200) };
                            stages.insert(0, crate::state::PlayStage { bag, plays: first.plays });
                            current.play_stages = stages;
                        },
                        {tr!("Add a stage")}
                    }
                    button {
                        title: tr!("100 plays while the bag holds 50 tiles or more, 300 after"),
                        onclick: move |_| settings.write().play_stages = crate::state::default_play_stages(),
                        {tr!("Default")}
                    }
                }
            }
        }
    }
}

/// A piece of a sentence with fields in it.
enum SentencePiece {
    Words(String),
    /// The field a `{name}` stands for.
    Field(String),
}

/// A translated sentence's words and fields, in its order: "{plays} plays
/// while the bag holds {tiles} tiles or more".
fn sentence_pieces(sentence: &str) -> Vec<SentencePiece> {
    let mut pieces = Vec::new();
    let mut rest = sentence;
    while let Some(open) = rest.find('{') {
        let Some(close) = rest[open..].find('}').map(|close| open + close) else {
            break;
        };
        let words = rest[..open].trim();
        if !words.is_empty() {
            pieces.push(SentencePiece::Words(words.to_string()));
        }
        pieces.push(SentencePiece::Field(rest[open + 1..close].to_string()));
        rest = &rest[close + 1..];
    }
    if !rest.trim().is_empty() {
        pieces.push(SentencePiece::Words(rest.trim().to_string()));
    }
    pieces
}

/// A play stage's row as a sentence, its fields `{plays}` and `{tiles}`:
/// the last stage's has no tiles.
fn stage_sentence(index: usize, count: usize) -> &'static str {
    if index + 1 == count && count > 1 {
        // i18n: {plays} is a field to type a number of plays in: the words can't change with it
        tr!("{plays} plays otherwise")
    } else if index + 1 == count {
        // i18n: {plays} is a field to type a number of plays in: the words can't change with it
        tr!("{plays} plays")
    } else {
        // i18n: {plays} and {tiles} are fields to type numbers in: the words can't change with them
        tr!("{plays} plays while the bag holds {tiles} tiles or more")
    }
}

/// The least iterations a sim gives each play, as a chip: RLAMC's own when
/// a sim at the turn shown uses it, as the sim is sent it.
fn min_iterations_chip(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    let rlamc = current.sim_method_at(state.bag_tiles()) == SimMethod::Rlamc;
    let least = if rlamc {
        current.rlamc_min_iterations
    } else {
        current.sim_min_iterations
    };
    rsx! {
        ValueChip {
            name: tr!("Minimum iterations per play"),
            title: tr!("The minimum number of iterations a play gets before the sim can rule it out"),
            value: least as f64,
            // i18n: a chip: the least iterations a sim gives each play; "min" is short for minimum, before the number so as not to read as minutes.
            counted: tr!("min {n}", n = least),
            min: 1.0,
            max: 1e6,
            onset: move |count: f64| {
                let mut settings = settings.write();
                if rlamc {
                    settings.rlamc_min_iterations = count as u32;
                } else {
                    settings.sim_min_iterations = count as u32;
                }
            },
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
            label: tr!("Threats shown"),
            title: tr!("How many of the opponent's highest-scoring plays the Threats tab lists"),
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

/// How leaves are valued for the tiles unseen now (-poolshift, one of
/// MAGPIE's game setup options): in Moves, in a sim's candidates and at its
/// root, and in MAGPIE's own play.
fn pool_shift_setting(state: AppState, current: &Settings) -> Element {
    use magpie_client::types::PoolShift;
    rsx! {
        label { class: "setting-row",
            span {
                class: "setting-label",
                title: tr!("A leave's value is an average over the tiles a typical game leaves unseen; the pool shift values it for the tiles unseen now. Exact: the mean value of the full racks the leave can become from them, for Moves and a sim's candidates, with the sim's rollouts shifting the exact values of its own pool linearly; a lexicon whose leaves have no table of full racks' values (a .rvt file) gets Linear instead. Linear: a first-order correction, at weight 1.2. Off: the leave values as they are. It applies while the bag holds at least a rack, to plays from a full rack."),
                {tr!("Pool shift:")}
            }
            select {
                onchange: move |event| {
                    state.set_pool_shift(match event.value().as_str() {
                        "linear" => PoolShift::Linear,
                        "off" => PoolShift::Off,
                        _ => PoolShift::Exact,
                    });
                },
                option { value: "exact", selected: current.pool_shift == PoolShift::Exact, {trc!("pool shift", "Exact")} }
                option { value: "linear", selected: current.pool_shift == PoolShift::Linear, {trc!("pool shift", "Linear")} }
                option { value: "off", selected: current.pool_shift == PoolShift::Off, {trc!("setting", "Off")} }
            }
        }
    }
}

fn sim_time_setting(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: tr!("Time limit"),
            title: tr!("In seconds; 0 means unlimited"),
            value: current.sim_seconds as f64,
            min: 0.0,
            max: 86400.0,
            onchange: move |seconds: f64| settings.write().sim_seconds = seconds as u64,
        }
    }
}

/// What each sim method does, for its choices' titles.
const SIM_METHOD_TITLE: &str = n!("MC (Monte Carlo) sims the best plays by static equity, and its rollouts make the top static play each turn. LAMC (Locally Adaptive Monte Carlo) first searches every play for the ones worth simming. RLAMC (Recursive LAMC) does that too, and its rollouts choose their plays by small searches of their own: slower, and stronger late in the game.");

/// `SIM_METHOD_TITLE` in the language spoken.
pub fn sim_method_title() -> &'static str {
    crate::i18n::text(SIM_METHOD_TITLE)
}

/// The choice of a sim's method.
#[component]
fn SimMethodSelect(
    method: SimMethod,
    /// Its name for screen readers, where no label holds it.
    label: Option<String>,
    onmethod: EventHandler<SimMethod>,
) -> Element {
    rsx! {
        select {
            "aria-label": label,
            onchange: move |event| {
                if let Some(method) = SimMethod::from_name(&event.value()) {
                    onmethod.call(method);
                }
            },
            for each in SimMethod::ALL {
                option { key: "{each.name()}", value: "{each.name()}", selected: each == method, "{each.name()}" }
            }
        }
    }
}

/// Sims' methods: the default, and the one with few tiles in the bag, with
/// how few those are.
#[component]
fn SimMethodSetting(
    title: String,
    plan: SimPlan,
    bag: u32,
    onplan: EventHandler<SimPlan>,
    onbag: EventHandler<u32>,
) -> Element {
    // i18n: {method} is a choice of a sim method and {tiles} a field to type a number in: the words can't change with it
    let late = tr!("{method} with {tiles} tiles or fewer in the bag");
    rsx! {
        div { class: "sim-methods", role: "group", "aria-label": tr!("Sim method"),
            span { class: "setting-label", title: "{title}", {format!("{}:", tr!("Sim method"))} }
            label { title: sim_method_title(),
                // i18n: the sim method used unless another is set or picked
                {trc!("sim method", "Default")}
                SimMethodSelect { method: plan.early, onmethod: move |early| onplan.call(SimPlan { early, ..plan }) }
            }
            div {
                class: "late-method",
                title: tr!("The method sims change to by themselves once the bag has this many tiles or fewer. The same as the default, nothing changes."),
                for (at, piece) in sentence_pieces(late).into_iter().enumerate() {
                    match piece {
                        SentencePiece::Words(words) => rsx! {
                            span { key: "{at}", "{words}" }
                        },
                        SentencePiece::Field(field) if field == "method" => rsx! {
                            SimMethodSelect {
                                key: "{at}",
                                method: plan.late,
                                label: tr!("Sim method with few tiles in the bag"),
                                onmethod: move |late| onplan.call(SimPlan { late, ..plan }),
                            }
                        },
                        SentencePiece::Field(_) => rsx! {
                            NumberInput {
                                key: "{at}",
                                label: tr!("Tiles in the bag"),
                                title: tr!("The most tiles in the bag at which sims change to this method"),
                                value: bag as f64,
                                min: 0.0,
                                max: 100.0,
                                onchange: move |tiles: f64| onbag.call(tiles as u32),
                            }
                        },
                    }
                }
            }
        }
    }
}

/// The user's own sims' methods, in Settings ▸ Simulation.
fn sim_method_setting(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        SimMethodSetting {
            title: tr!("RLAMC's settings are in Settings ▸ RLAMC. Analyze game has its own method, in Settings ▸ Analysis."),
            plan: current.sim_method,
            bag: current.sim_rlamc_bag,
            onplan: move |plan| settings.write().sim_method = plan,
            onbag: move |tiles| settings.write().sim_rlamc_bag = tiles,
        }
    }
}

/// The method of a sim at the turn shown, as a chip under the Sim tab: the
/// settings' for its bag, or the one picked here in its place.
fn method_chip(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    let bag = state.bag_tiles();
    let method = current.sim_method_at(bag);
    rsx! {
        label {
            class: if method == SimMethod::Mc { "value-chip method-chip" } else { "value-chip method-chip chosen" },
            title: format!("{} {}", sim_method_title(), tr!("Settings ▸ Simulation has the default, and the method sims change to with few tiles in the bag.")),
            // i18n: a chip: how the sim works, "Method RLAMC".
            span { class: "chip-unit", {trc!("sim method", "Method")} }
            // The method's name gives the chip its width: a select is as
            // wide as its longest choice, so it lies unseen over the chip.
            span { class: "chip-value", "aria-hidden": "true", "{method.name()}" }
            SimMethodSelect {
                method,
                onmethod: move |method| settings.write().pick_sim_method(bag, method),
            }
        }
    }
}

/// A number RLAMC takes per level of search: which of a level's settings
/// it is.
type LevelNumber = (fn(&RlamcLevel) -> u32, fn(&mut RlamcLevel, u32));
/// An on-or-off RLAMC setting per level.
type LevelFlag = (fn(&RlamcLevel) -> bool, fn(&mut RlamcLevel, bool));

/// RLAMC's settings: its levels of search, the settings of the
/// whole search, then each level's in a column of its own.
fn rlamc_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    let depth = (current.rlamc_depth as usize).clamp(1, RLAMC_LEVELS);
    let levels = current.rlamc_levels;
    let numbers: [(&str, &str, f64, f64, LevelNumber); 7] = [
        (
            tr!("Last ply searched"),
            tr!("The last rollout ply whose play this level searches for: 0 is the reply to the candidate, 1 the reply and the next play"),
            0.0,
            31.0,
            (|level| level.plies, |level, value| level.plies = value),
        ),
        (
            tr!("Rollouts per play a round"),
            tr!("A search's own rollouts of each play, each round"),
            1.0,
            4096.0,
            (|level| level.samples, |level, value| level.samples = value),
        ),
        (
            tr!("Static plies after a play"),
            tr!("How many plies a search's rollout plays by static equity after its play"),
            0.0,
            16.0,
            (|level| level.horizon, |level, value| level.horizon = value),
        ),
        (
            tr!("LAMC plays a round"),
            tr!("The plays in each round of a LAMC search"),
            2.0,
            64.0,
            (|level| level.pool, |level, value| level.pool = value),
        ),
        (
            tr!("LAMC rounds"),
            tr!("The rounds of a LAMC search"),
            1.0,
            32.0,
            (|level| level.rounds, |level, value| level.rounds = value),
        ),
        (
            tr!("Top-k plays"),
            tr!("A top-k search: the most plays it considers, best by static equity"),
            1.0,
            64.0,
            (|level| level.k, |level, value| level.k = value),
        ),
        (
            tr!("Top-k margin (points)"),
            tr!("A top-k search: how far below the best by static equity its plays may be"),
            0.0,
            1000.0,
            (|level| level.margin, |level, value| level.margin = value),
        ),
    ];
    let flags: [(&str, &str, LevelFlag); 2] = [
        (
            tr!("Cache decisions"),
            tr!("A decision met again in another rollout is the same, and free"),
            (|level| level.cache, |level, value| level.cache = value),
        ),
        (
            tr!("Play the game out"),
            tr!("A search's rollouts play the game out from an empty bag"),
            (|level| level.finish, |level, value| level.finish = value),
        ),
    ];
    rsx! {
        p { class: "grid-note muted",
            {tr!("Settings ▸ Simulation ▸ Sim method sets when your sims use RLAMC, and Settings ▸ Analysis when Analyze game's do.")}
        }
        NumberSetting {
            label: tr!("Levels of search"),
            title: tr!("A level's rollouts choose their plays by a search of the next level, 1 to 4"),
            value: depth as f64,
            min: 1.0,
            max: RLAMC_LEVELS as f64,
            onchange: move |count: f64| settings.write().rlamc_depth = count as u32,
        }
        CheckSetting {
            label: tr!("Reply by the pre-endgame rule"),
            title: tr!("With 1 or 2 tiles in the bag, the first level's reply to the candidate is the play with the best win chance over every way the unseen tiles could lie. Only in sims that start with 7 or more tiles in the bag."),
            checked: current.rlamc_peg,
            onchange: move |checked| settings.write().rlamc_peg = checked,
        }
        NumberSetting {
            label: tr!("Minimum iterations per play"),
            title: tr!("With RLAMC on, each play gets at least this many iterations before it can be dropped (RLAMC's rollouts are slower)"),
            value: current.rlamc_min_iterations as f64,
            min: 1.0,
            max: 1e6,
            step: 10.0,
            onchange: move |count: f64| settings.write().rlamc_min_iterations = count as u32,
        }
        table { class: "rlamc-levels",
            thead {
                tr {
                    th { {tr!("Each level")} }
                    for level_idx in 0..depth {
                        th { key: "{level_idx}", class: "num", {tr!("Level {level}", level = level_idx + 1)} }
                    }
                }
            }
            tbody {
                tr {
                    th { scope: "row", title: tr!("LAMC searches every play; top-k the best few by static equity"), {trc!("noun", "Search")} }
                    for level_idx in 0..depth {
                        td { key: "{level_idx}",
                            select {
                                "aria-label": tr!("Level {level}: search", level = level_idx + 1),
                                onchange: move |event| {
                                    settings.write().rlamc_levels[level_idx].top_k = event.value() == "topk";
                                },
                                // i18n: LAMC: Locally Adaptive Monte Carlo, a search over every play; top k: a search of the k best plays by static equity
                                option { value: "lamc", selected: !levels[level_idx].top_k, {tr!("LAMC")} }
                                option { value: "topk", selected: levels[level_idx].top_k, {tr!("Top k")} }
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
                                    // i18n: {setting} is one of a level's settings: "Level 2: LAMC rounds"
                                    "aria-label": tr!("Level {level}: {setting}", level = level_idx + 1, setting = label),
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
                                    // i18n: {setting} is one of a level's settings: "Level 2: LAMC rounds"
                                    "aria-label": tr!("Level {level}: {setting}", level = level_idx + 1, setting = label),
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
            {tr!("RLAMC runs with LAMC's own search sizes unless they are set, and needs more time than MC or LAMC: give it a time limit of a few minutes.")}
        }
        p { class: "grid-note muted",
            {tr!("Each level searches inside the one above, so a second level can take minutes for one rollout. The time limit and Stop wait for the rollouts running to finish.")}
        }
    }
}

fn sim_more_settings(
    mut settings: Signal<Settings>,
    current: &Settings,
    advanced: bool,
) -> Element {
    if advanced {
        return rsx! {
            NumberSetting {
                label: tr!("Iterations"),
                title: tr!("Stop after this many iterations in all; 0 means unlimited"),
                value: current.sim_iterations as f64,
                min: 0.0,
                max: 1e12,
                step: 1000.0,
                onchange: move |count: f64| settings.write().sim_iterations = count as u64,
            }
            NumberSetting {
                label: tr!("Sim selected plays to"),
                title: tr!("The Sim to button sims each play selected to this many iterations, or to the least multiple of it past the most any of them has"),
                value: current.sim_to_iterations as f64,
                min: 1.0,
                max: 1e12,
                step: 100.0,
                onchange: move |count: f64| settings.write().sim_to_iterations = (count as u64).max(1),
            }
            NumberSetting {
                label: tr!("Stop at confidence (%)"),
                title: tr!("Stop once the best play is this sure to be best; 0 means never stop based on confidence"),
                value: current.sim_confidence,
                min: 0.0,
                max: 99.99,
                onchange: move |percent| settings.write().sim_confidence = percent,
            }
            NumberSetting {
                label: "Minimum iterations per play",
                title: tr!("Each play gets at least this many iterations before it can be dropped. Raise it for dependable numbers on every play, not only the best few"),
                value: current.sim_min_iterations as f64,
                min: 1.0,
                max: 1e6,
                step: 50.0,
                onchange: move |count: f64| settings.write().sim_min_iterations = count as u32,
            }
            CheckSetting {
                label: tr!("Cycle the bag"),
                title: tr!("Each sample shuffles the unseen tiles once and plays out every rotation of them, so that every unseen tile starts on the opponent's rack once, and counts their average. The luck of the draw evens out sooner. Off, every iteration is a shuffle of its own. Iterations are counted the same way."),
                checked: current.sim_bag_cycle,
                onchange: move |checked| settings.write().sim_bag_cycle = checked,
            }
            NumberSetting {
                label: tr!("Sure-result margin (%)"),
                title: tr!("Plays whose win chances are both within this of 100% or of 0% count as equal, and are ranked by equity"),
                value: current.sim_cutoff,
                min: 0.0,
                max: 1.0,
                step: 0.001,
                onchange: move |cutoff| settings.write().sim_cutoff = cutoff,
            }
            NumberSetting {
                label: tr!("Blended utility: win % weight"),
                title: tr!("A sim ranks its plays, and decides when to stop, by their blended utility: win % and spread weighted together. This is win %'s weight."),
                value: current.utility_win_weight,
                min: 0.0,
                max: 1e6,
                step: 0.1,
                onchange: move |weight: f64| settings.write().utility_win_weight = weight.max(0.0),
            }
            NumberSetting {
                label: tr!("Blended utility: spread weight"),
                title: tr!("The spread's weight in the blended utility a sim ranks its plays by. 0 ranks them by win % alone."),
                value: current.utility_spread_weight,
                min: 0.0,
                max: 1e6,
                step: 0.1,
                onchange: move |weight: f64| settings.write().utility_spread_weight = weight.max(0.0),
            }
            NumberSetting {
                label: tr!("Blended utility: spread scale (points)"),
                title: tr!("How many points of spread count for much in the blended utility: the spread goes through a logistic curve of this scale, so a spread this big counts about 73% of the way to a sure win, and much bigger spreads add little more."),
                value: current.utility_spread_scale,
                min: 1.0,
                max: 1e6,
                step: 10.0,
                onchange: move |scale: f64| settings.write().utility_spread_scale = scale.max(1.0),
            }
            CheckSetting {
                label: tr!("Count the inference in the time limit"),
                title: tr!("On, a sim's time limit includes inferring the opponent's rack first. Off (the default), the sim gets its whole time limit after the inference"),
                checked: current.sim_time_includes_inference,
                onchange: move |checked| settings.write().sim_time_includes_inference = checked,
            }
            CheckSetting {
                label: tr!("Keep heat maps"),
                title: tr!("Count where each play's rollouts put tiles, for the board's heat map; it costs the sim about 2% of its speed"),
                checked: current.sim_heat_map,
                onchange: move |checked| settings.write().sim_heat_map = checked,
            }
            p { class: "grid-note muted",
                {tr!("The heat map blends each square it marks from its low color, for the squares the rollouts rarely put tiles on, to its high, for the one they put tiles on the most.")}
            }
            {color_rows(settings, current, &ColorSlot::HEAT)}
            CheckSetting {
                label: tr!("Play out the game from an empty bag"),
                checked: current.sim_finish,
                onchange: move |checked| settings.write().sim_finish = checked,
            }
            CheckSetting {
                label: "Show the ± margins",
                title: "Each sim result's margin of error beside it in the plays' table: win %, equity, and each ply's score and bingo percentage; off, the figures alone",
                checked: current.show_margins,
                onchange: move |checked| settings.write().show_margins = checked,
            }
            NumberSetting {
                label: tr!("Confidence of the ± margins"),
                title: tr!("The plays' table shows a sim's win %, equity, and each ply's score and bingo percentage ± a margin of error: the range the true value is in with this confidence, in percent. 0 shows no margins."),
                value: current.margin_confidence,
                min: 0.0,
                max: 99.9,
                step: 0.1,
                onchange: move |percent: f64| settings.write().margin_confidence = percent.clamp(0.0, 99.9),
            }
            label { class: "setting-row",
                span { class: "setting-label", title: tr!("The order the Sim tab lists its plays in at first; a column's heading orders them by it too"), {tr!("Order the plays by:")} }
                select {
                    onchange: move |event| {
                        settings.write().sim_sort = match event.value().as_str() {
                            "win" => SimSort::Win,
                            "equity" => SimSort::Equity,
                            _ => SimSort::Utility,
                        };
                    },
                    option { value: "utility", selected: current.sim_sort == SimSort::Utility, {tr!("Blended utility (the sim's ranking)")} }
                    option { value: "win", selected: current.sim_sort == SimSort::Win, {tr!("Win %")} }
                    option { value: "equity", selected: current.sim_sort == SimSort::Equity, {tr!("Equity")} }
                }
            }
            NumberSetting {
                label: tr!("Plies shown in the table"),
                title: tr!("How many of a sim's plies the plays' table shows, two columns each: the mean score and bingo chance of that play. Columns shown hides either column"),
                value: current.show_plies as f64,
                min: 0.0,
                max: 10.0,
                onchange: move |plies: f64| settings.write().show_plies = plies as u32,
            }
            label { class: "setting-row",
                span { class: "setting-label", title: tr!("Each ply's mean score and bingo chance"), {tr!("Plies' statistics:")} }
                select {
                    onchange: move |event| settings.write().plies_on_click = event.value() == "click",
                    option { value: "columns", selected: !current.plies_on_click, {tr!("In their own columns")} }
                    option { value: "click", selected: current.plies_on_click, {tr!("Under the play clicked")} }
                }
            }
        };
    }
    rsx! {
        CheckSetting {
            label: tr!("Infer the opponent's rack first"),
            checked: current.sim_infer,
            onchange: move |checked| settings.write().sim_infer = checked,
        }
    }
}

/// Zeroberry's belief network in place of MAGPIE's own inference
/// (-ibelief), for Infer and a sim's inference: on at first. In a lexicon
/// it has no weights for, the box is greyed out and says why.
fn belief_setting(state: AppState, current: &Settings) -> Element {
    let mut settings = state.settings;
    let lexicon = state.game_lexicon();
    let available = crate::lexicons::has_belief_network(&lexicon);
    let with_weights = crate::lexicons::belief_lexica().join(", ");
    let title = tr!("Guess the tiles the opponent kept with Zeroberry's belief network, a neural network trained by self-play, instead of MAGPIE's own inference. It also infers after a phony, and while the opponent holds tiles a phony they took back showed. A sim's inference uses it too. The Infer tab says which made each guess.");
    let unavailable = if with_weights.is_empty() {
        tr!(
            "No belief network for {lexicon}: none is downloaded with any lexicon.",
            lexicon
        )
    } else {
        // i18n: {lexica} is a word list, or several with commas between.
        tr!("No belief network for {lexicon}: Zeroberry's weights are for {lexica} only, so MAGPIE's own inference is used.", lexicon, lexica = with_weights)
    };
    rsx! {
        label { class: if available { "setting-row check" } else { "setting-row check unavailable" },
            span { class: "setting-label", title: "{title}", {tr!("Infer with the belief network:")} }
            input {
                title: if available { title.to_string() } else { unavailable.clone() },
                r#type: "checkbox",
                checked: current.infer_belief && available,
                disabled: !available,
                "aria-describedby": "belief-setting-note",
                onchange: move |event| settings.write().infer_belief = event.checked(),
            }
        }
        p { id: "belief-setting-note", class: "grid-note muted",
            if available {
                // i18n: {network} is "Zeroberry's belief network: …".
                {tr!("{network}. Off: MAGPIE's own inference.", network = crate::belief::belief_credit())}
            } else {
                "{unavailable}"
            }
        }
    }
}

fn infer_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        NumberSetting {
            label: tr!("Equity margin"),
            title: tr!("The most equity the play may have given up to the best, with each rack inferred"),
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
            label: tr!("Carry over earlier plays"),
            title: tr!("Inference for the opponent's earlier plays is used in the current inference"),
            checked: current.infer_carry,
            onchange: move |checked| settings.write().infer_carry = checked,
        }
        CheckSetting {
            label: tr!("Steer by a short sim"),
            checked: current.infer_steer,
            onchange: move |checked| settings.write().infer_steer = checked,
        }
        NumberSetting {
            label: tr!("Steered racks"),
            value: current.steer_racks as f64,
            min: 1.0,
            max: 100000.0,
            onchange: move |count: f64| settings.write().steer_racks = count as u32,
        }
        NumberSetting {
            label: tr!("Steered rollouts per play"),
            value: current.steer_rollouts as f64,
            min: 1.0,
            max: 100000.0,
            onchange: move |count: f64| settings.write().steer_rollouts = count as u32,
        }
        NumberSetting {
            label: tr!("Steer with the bag at most"),
            title: tr!("Steer only when the bag held at most this many tiles before the play"),
            value: current.steer_bag as f64,
            min: 0.0,
            max: 100.0,
            onchange: move |count: f64| settings.write().steer_bag = count as u32,
        }
    }
}

fn endgame_settings(mut settings: Signal<Settings>, current: &Settings, advanced: bool) -> Element {
    if advanced {
        return rsx! {
            CheckSetting {
                label: tr!("Line column"),
                title: tr!("Each line's moves in columns of the table; clicking a play shows its line under it either way"),
                checked: current.show_endgame_line,
                onchange: move |checked| settings.write().show_endgame_line = checked,
            }
        };
    }
    rsx! {
        NumberSetting {
            label: tr!("Depth (moves)"),
            value: current.endgame_plies as f64,
            min: 1.0,
            max: 25.0,
            onchange: move |plies: f64| settings.write().endgame_plies = plies as u32,
        }
        NumberSetting {
            label: tr!("Lines shown"),
            value: current.endgame_lines as f64,
            min: 1.0,
            max: f64::from(crate::state::ENDGAME_MAX_LINES),
            onchange: move |lines: f64| settings.write().endgame_lines = lines as u32,
        }
        NumberSetting {
            label: tr!("Time limit"),
            title: tr!("In seconds; 0 means unlimited"),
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
            label: tr!("Time limit"),
            title: tr!("In seconds; 0: solve completely, which can take many minutes with more than one tile in the bag"),
            value: current.peg_seconds as f64,
            min: 0.0,
            max: 86400.0,
            onchange: move |seconds: f64| settings.write().peg_seconds = seconds as u64,
        }
        NumberSetting {
            label: tr!("Endgame depth"),
            title: tr!("The depth of the endgames a solve searches; 0 is to the end"),
            value: current.peg_plies as f64,
            min: 0.0,
            max: 25.0,
            onchange: move |plies: f64| settings.write().peg_plies = plies as u32,
        }
        CheckSetting {
            label: tr!("Ignore spread"),
            title: tr!("Look only for wins (on at first): the plays rank by win %. Off, every endgame is solved for its exact spread too, and the plays rank by win % with their average spreads breaking ties, as in a game too far gone for win % to tell the plays apart; it is slower. Analyze game always ignores spread."),
            checked: current.peg_ignore_spread,
            onchange: move |checked| settings.write().peg_ignore_spread = checked,
        }
    }
}

fn peg_more_settings(mut settings: Signal<Settings>, current: &Settings) -> Element {
    rsx! {
        CheckSetting {
            label: tr!("Pessimistic opponent"),
            title: tr!("The opponent replies as if it could see your rack and the bag order, so a win chance is a guaranteed lower bound"),
            checked: current.peg_pessimistic,
            onchange: move |checked| settings.write().peg_pessimistic = checked,
        }
        CheckSetting {
            label: tr!("Nested lookahead"),
            title: tr!("Solve the opponent's own pre-endgames at the leaves: better decisions, slower solves"),
            checked: current.peg_nested,
            onchange: move |checked| settings.write().peg_nested = checked,
        }
    }
}

/// The Filter chip's tooltip, with the filter's key if it has one.
fn filter_title(settings: &Settings) -> String {
    let about = tr!("Filter the list: by a square, a word's start, exchanges or how many");
    match settings.shortcut_key("filter") {
        Some(key) => format!("{about} ({})", crate::shortcuts::display_key(&key)),
        None => about.to_string(),
    }
}
