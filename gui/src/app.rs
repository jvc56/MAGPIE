use crate::components::{
    board::Board,
    choices::ChoicesPanel,
    dialogs::Dialogs,
    history::HistoryPanel,
    rack::RackBar,
    settings::SettingsPanel,
    side::SidePanel,
    toolbar::{MenuBar, Toolbar},
    StatusBar,
};
use crate::state::{AppState, Tab};
use dioxus::prelude::*;

const MAIN_CSS: Asset = asset!("/assets/main.css");

/// The Quackle-style layout (D58): a tabbed panel on the left, the board in
/// the middle, scores, unseen tiles and notes on the right. Narrow screens
/// stack them (CSS).
#[component]
pub fn App() -> Element {
    let state = use_context_provider(AppState::new);
    use_hook(move || state.connect());
    use_hook(move || state.load_saved_analysis());
    use_hook(move || crate::entry::run_tile_drag(state));
    use_hook(move || crate::lifecycle::run(state));
    crate::lifecycle::keep_awake(state);
    // Settings and the game on screen are saved whenever they change (D45),
    // so a closed window or a discarded tab loses nothing (D28).
    use_effect(move || crate::persist::save_settings(&state.settings.read()));
    use_effect(move || {
        let cursor = *state.cursor.read();
        let play = *state.play.read();
        let start_owners = state.start_owners.read().clone();
        if let Some(record) = state.record.read().as_ref() {
            crate::persist::save_autosave(record, cursor, play, start_owners);
        }
    });
    use_effect(move || {
        let theme = state.settings.read().theme.attribute();
        document::eval(&format!(
            "document.documentElement.dataset.theme = {theme:?};"
        ));
    });
    rsx! {
        document::Title { "MAGPIE" }
        document::Meta { name: "viewport", content: "width=device-width, initial-scale=1, viewport-fit=cover" }
        document::Stylesheet { href: MAIN_CSS }
        div { class: "app",
            MenuBar {}
            Toolbar {}
            EngineBanner {}
            div { class: "workspace",
                LeftPanel {}
                section { class: "center",
                    if state.editing.read().is_some() {
                        Board {}
                        crate::components::edit_panel::EditPanel {}
                    } else {
                        MoveBox {}
                        Board {}
                        RackBar {}
                    }
                }
                SidePanel {}
            }
            StatusBar {}
            Dialogs {}
        }
    }
}

#[component]
fn EngineBanner() -> Element {
    let state = use_context::<AppState>();
    let mut message = state.message;
    let engine_error = state.engine_error.read().clone();
    let current = message.read().clone();
    rsx! {
        if let Some(error) = engine_error {
            div { class: "banner error", role: "alert",
                "The engine couldn't start: {error}"
            }
        }
        crate::update::UpdateBanner {}
        if let Some(text) = current {
            div { class: "banner", role: "status",
                span { "{text}" }
                button { class: "link", onclick: move |_| message.set(None), "Dismiss" }
            }
        }
    }
}

#[component]
fn LeftPanel() -> Element {
    let state = use_context::<AppState>();
    let mut tab = state.tab;
    let current = *tab.read();
    let tabs = [
        (Tab::Choices, "Choices"),
        (Tab::History, "History"),
        (Tab::Settings, "Settings"),
    ];
    rsx! {
        section { class: "panel left",
            div { class: "tabs", role: "tablist",
                for (id, label) in tabs {
                    button {
                        role: "tab",
                        class: if current == id { "tab active" } else { "tab" },
                        "aria-selected": current == id,
                        onclick: move |_| tab.set(id),
                        "{label}"
                    }
                }
            }
            match current {
                Tab::Choices => rsx! { ChoicesPanel {} },
                Tab::History => rsx! { HistoryPanel {} },
                Tab::Settings => rsx! { SettingsPanel {} },
            }
        }
    }
}

#[component]
fn MoveBox() -> Element {
    let state = use_context::<AppState>();
    let mut move_text = state.move_text;
    let selected = state.selected_choice();
    let placeholder = selected
        .as_ref()
        .map_or("8D RETAINS".to_string(), |choice| choice.mv.text.clone());
    // A finished game takes no move at its end; earlier turns still can.
    let ended = state
        .record
        .read()
        .as_ref()
        .is_some_and(|record| record.ended && *state.cursor.read() >= record.event_count());
    let at_end = state
        .record
        .read()
        .as_ref()
        .is_some_and(|record| *state.cursor.read() == record.event_count());
    let label = if at_end { "Commit" } else { "Commit here" };
    rsx! {
        form {
            class: "move-box",
            onsubmit: move |event| {
                event.prevent_default();
                state.commit();
            },
            label { r#for: "move", "Move: position and word (8D RETAINS), \"exch\" and tiles, or \"pass\"" }
            div { class: "row",
                input {
                    id: "move",
                    class: "mono",
                    autocomplete: "off",
                    spellcheck: "false",
                    placeholder: "{placeholder}",
                    value: "{move_text}",
                    disabled: ended,
                    oninput: move |event| {
                        // Typing the move replaces one put on the board.
                        state.clear_draft();
                        move_text.set(event.value());
                    },
                }
                button {
                    class: "primary",
                    r#type: "submit",
                    disabled: ended || *state.busy.read() || *state.thinking.read(),
                    title: if at_end { "Record this move" } else { "Record this move here, replacing the later moves" },
                    "{label}"
                }
            }
        }
    }
}
