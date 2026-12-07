use crate::state::AppState;
use dioxus::prelude::*;

#[component]
pub fn HistoryPanel() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let record = state.record.read().clone();
    let cursor = *state.cursor.read();
    let Some(record) = record else {
        return rsx! { div { class: "empty", "No game." } };
    };
    let events = record.events();
    let hidden = settings.read().hide_spoilers;
    let review = *state.review.read();
    let playing = state.session().is_some();
    let busy = *state.busy.read() || *state.thinking.read();
    rsx! {
        div { class: "review-bar",
            if let Some(progress) = review {
                button { onclick: move |_| state.stop_review(), "Stop review" }
                span { class: "muted small", role: "status",
                    "Analyzing: {progress.done} of {progress.total} turns"
                }
            } else {
                button {
                    disabled: playing || busy || events.is_empty(),
                    title: "Analyze each turn that has no analysis kept, and rank the move played",
                    onclick: move |_| state.analyze_game(),
                    "Analyze game"
                }
            }
            button {
                disabled: busy || !state.can_undo_game_change(),
                title: "Restore the game as it was before the last move committed or challenge",
                onclick: move |_| state.undo_game_change(),
                "Undo game change"
            }
            span { class: "spacer" }
            label { class: "check small",
                input {
                    r#type: "checkbox",
                    checked: hidden,
                    onchange: move |event| {
                        settings.write().hide_spoilers = event.checked();
                        // The turn's analysis is kept apart with spoilers hidden.
                        let at = *state.cursor.read();
                        state.go_to(at);
                    },
                }
                "Hide upcoming moves"
            }
        }
        div { class: "table-scroll",
            table { class: "history",
                thead {
                    tr {
                        th { "#" }
                        th { "Player" }
                        th { "Rack" }
                        th { "Move" }
                        th { class: "num", "Score" }
                        th { class: "num", "Total" }
                    }
                }
                tbody {
                    tr {
                        class: if cursor == 0 { "selected" } else { "" },
                        onclick: move |_| state.visit(0),
                        td { class: "muted", "" }
                        td { colspan: "5", class: "muted", "Start of the game" }
                    }
                    for (index, event) in events.into_iter().enumerate() {
                        {
                            // Spoilers hidden: the move to come is hidden, and
                            // after it, the racks too.
                            let upcoming = hidden && index >= cursor;
                            let rack = if hidden && index > cursor { "•••".to_string() } else { event.rack.clone() };
                            rsx! {
                                tr {
                                    key: "{index}",
                                    class: if cursor == index + 1 { "selected" } else { "" },
                                    tabindex: "0",
                                    "aria-current": if cursor == index + 1 { "step" } else { "false" },
                                    onclick: move |_| state.visit(index + 1),
                                    onkeydown: move |event| {
                                        if crate::components::activates(&event) {
                                            event.prevent_default();
                                            state.visit(index + 1);
                                        }
                                    },
                                    td { class: "muted", "{index + 1}" }
                                    td { "{record.players[event.player]}" }
                                    td { class: "mono", "{rack}" }
                                    if upcoming {
                                        td { class: "mono muted", "•••" }
                                        td { class: "num muted", "" }
                                        td { class: "num muted", "" }
                                    } else {
                                        td { class: "mono", "{event.description}" }
                                        td { class: "num", "{event.score}" }
                                        td { class: "num strong", "{event.total}" }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
