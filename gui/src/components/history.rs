use crate::state::AppState;
use dioxus::prelude::*;

#[component]
pub fn HistoryPanel() -> Element {
    let state = use_context::<AppState>();
    let record = state.record.read().clone();
    let cursor = *state.cursor.read();
    let Some(record) = record else {
        return rsx! { div { class: "empty", "No game." } };
    };
    let events = record.events();
    rsx! {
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
                        onclick: move |_| state.go_to(0),
                        td { class: "muted", "" }
                        td { colspan: "5", class: "muted", "Start of the game" }
                    }
                    for (index, event) in events.into_iter().enumerate() {
                        tr {
                            key: "{index}",
                            class: if cursor == index + 1 { "selected" } else { "" },
                            onclick: move |_| state.go_to(index + 1),
                            td { class: "muted", "{index + 1}" }
                            td { "{record.players[event.player]}" }
                            td { class: "mono", "{event.rack}" }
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
