use crate::review::AutoAnalyze;
use crate::state::{AppState, Theme};
use dioxus::prelude::*;

#[component]
pub fn SettingsPanel() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let current = settings.read().clone();
    let lexica = state.lexica.read().clone();
    let pause_when_hidden = state.pause_when_hidden();
    rsx! {
        div { class: "settings",
            label {
                "Theme"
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
            label { class: "check",
                input {
                    r#type: "checkbox",
                    checked: current.premium_labels,
                    onchange: move |event| settings.write().premium_labels = event.checked(),
                }
                "Label premium squares (TW, DW, TL, DL)"
            }
            if crate::platform::WEB {
                label { class: "check",
                    input {
                        r#type: "checkbox",
                        checked: current.web_wordmaps,
                        onchange: move |event| state.set_web_wordmaps(event.checked()),
                    }
                    "Use word maps: faster move generation in English lexica. Each is built in this browser and kept in its storage, about 180 MB. Build them in Lexicons."
                }
            }
            if !crate::platform::WEB {
                label { class: "check",
                    input {
                        r#type: "checkbox",
                        checked: current.check_updates,
                        onchange: move |event| settings.write().check_updates = event.checked(),
                    }
                    "Check for a new version at startup"
                }
                label { class: "check",
                    input {
                        r#type: "checkbox",
                        checked: current.rack_info_table,
                        onchange: move |event| state.set_rack_info_table(event.checked()),
                    }
                    "Use rack info tables: faster analysis, for about 1.9 GB of disk and memory per lexicon. Build them in Lexicons."
                }
                label { class: "check",
                    input {
                        r#type: "checkbox",
                        checked: current.opening_book,
                        onchange: move |event| state.set_opening_book(event.checked()),
                    }
                    "Use opening books: a sim of a game's first move shows results simulated ahead of time. Download them in Lexicons (CSW24, about 1.3 GB)."
                }
            }
            label {
                "Lexicon for new games"
                select {
                    value: "{current.lexicon}",
                    onchange: move |event| settings.write().lexicon = event.value(),
                    crate::components::lexicons::LexiconOptions {
                        lexica: lexica.iter().map(|lexicon| lexicon.name.clone()).collect::<Vec<_>>(),
                        selected: current.lexicon.clone(),
                    }
                }
            }
            label {
                "Sim plies"
                input {
                    r#type: "number",
                    min: "1",
                    max: "10",
                    value: "{current.plies}",
                    oninput: move |event| {
                        if let Ok(plies) = event.value().parse::<u32>() {
                            settings.write().plies = plies.clamp(1, 10);
                        }
                    },
                }
            }
            label {
                "Plays to simulate"
                input {
                    r#type: "number",
                    min: "1",
                    max: "100",
                    value: "{current.num_plays}",
                    oninput: move |event| {
                        if let Ok(count) = event.value().parse::<u32>() {
                            settings.write().num_plays = count.clamp(1, 100);
                        }
                    },
                }
            }
            label {
                "Stop sims after (seconds, 0: never)"
                input {
                    r#type: "number",
                    min: "0",
                    value: "{current.sim_seconds}",
                    oninput: move |event| {
                        if let Ok(seconds) = event.value().parse::<u64>() {
                            settings.write().sim_seconds = seconds;
                        }
                    },
                }
            }
            if crate::platform::WEB {
                label { class: "check",
                    input {
                        r#type: "checkbox",
                        checked: pause_when_hidden,
                        onchange: move |event| settings.write().pause_when_hidden = Some(event.checked()),
                    }
                    "Pause analysis while this tab is hidden"
                }
            }
            label {
                "Stop pre-endgame solves after (seconds, 0: solve completely)"
                input {
                    r#type: "number",
                    min: "0",
                    value: "{current.peg_seconds}",
                    oninput: move |event| {
                        if let Ok(seconds) = event.value().parse::<u64>() {
                            settings.write().peg_seconds = seconds;
                        }
                    },
                }
            }
            label {
                "On going to a turn with no analysis"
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
                        (AutoAnalyze::Generate, "generate", "Generate choices"),
                        (AutoAnalyze::Search, "search", "Simulate, or solve the endgame"),
                    ]
                    {
                        option { value, selected: mode == current.auto_analyze, "{name}" }
                    }
                }
            }
            label {
                "Analyze game: seconds per sim"
                input {
                    r#type: "number",
                    min: "1",
                    value: "{current.review_seconds}",
                    oninput: move |event| {
                        if let Ok(seconds) = event.value().parse::<u64>() {
                            settings.write().review_seconds = seconds.max(1);
                        }
                    },
                }
            }
            label {
                "Player 1"
                input {
                    value: "{current.players[0]}",
                    oninput: move |event| settings.write().players[0] = event.value(),
                }
            }
            label {
                "Player 2"
                input {
                    value: "{current.players[1]}",
                    oninput: move |event| settings.write().players[1] = event.value(),
                }
            }
        }
    }
}
