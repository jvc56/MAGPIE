use crate::state::{AnalysisKind, AppState};
use dioxus::prelude::*;

#[component]
pub fn ChoicesPanel() -> Element {
    let state = use_context::<AppState>();
    let mut selected = state.selected;
    let mut move_text = state.move_text;
    let sim = state.sim.read().clone();
    let choices = state.choices.read().clone();
    let simulated = choices.iter().any(|choice| choice.win_pct.is_some());
    let solved = choices.iter().any(|choice| choice.endgame.is_some());
    let current = *selected.read();
    let settings = state.settings.read().clone();
    rsx! {
        if sim.running || sim.ended.is_some() {
            div { class: "sim-status",
                div { class: "grow",
                    div { class: "strong",
                        if sim.running && sim.paused {
                            "Paused"
                        } else if sim.running {
                            if sim.kind == AnalysisKind::Endgame { "Solving the endgame…" } else { "Simulating…" }
                        } else {
                            "{sim.ended.clone().unwrap_or_default()}"
                        }
                    }
                    div { class: "muted small",
                        if sim.kind == AnalysisKind::Endgame {
                            if sim.searched_out {
                                "Searched to the end · {sim.seconds:.1} s"
                            } else if sim.depth > 0 {
                                "{sim.depth} moves deep · {sim.seconds:.1} s"
                            } else {
                                "Starting · {sim.seconds:.1} s"
                            }
                        } else {
                            "{settings.plies} plies · {sim.iterations} iterations · {sim.seconds:.1} s"
                        }
                    }
                }
                if sim.running {
                    button {
                        title: "Pause in place; Resume carries on from the same results",
                        onclick: move |_| state.toggle_pause(),
                        if sim.paused { "Resume" } else { "Pause" }
                    }
                    button { onclick: move |_| state.stop_analysis(), "Stop" }
                }
            }
        }
        if choices.is_empty() {
            div { class: "empty",
                p { "No choices yet." }
                p { class: "muted small",
                    "Set the rack, then Generate choices to rank moves by static equity, or Simulate to rank them by win chance."
                }
            }
        } else {
            div { class: "table-scroll",
                table { class: "choices",
                    thead {
                        tr {
                            th { "Play" }
                            th { class: "num", "Score" }
                            if solved {
                                th { class: "num", "Value" }
                                th { "Then" }
                            } else {
                                th { class: "num", "Leave" }
                                th { class: "num", if simulated { "Equity" } else { "Valuation" } }
                                if simulated {
                                    th { class: "num", "Win %" }
                                }
                            }
                        }
                    }
                    tbody {
                        for (index, choice) in choices.into_iter().enumerate() {
                            {
                                let valuation = choice.sim_equity.unwrap_or(choice.mv.equity);
                                let ucgi = choice.mv.ucgi.clone();
                                rsx! {
                                    tr {
                                        key: "{index}-{choice.mv.ucgi}",
                                        class: if current == Some(index) { "selected" } else { "" },
                                        "aria-selected": current == Some(index),
                                        onclick: move |_| {
                                            if *selected.read() == Some(index) {
                                                selected.set(None);
                                            } else {
                                                state.clear_draft();
                                                selected.set(Some(index));
                                                move_text.set(String::new());
                                            }
                                        },
                                        ondoubleclick: move |_| {
                                            state.clear_draft();
                                            move_text.set(ucgi.clone());
                                        },
                                        td { class: "mono", "{choice.mv.text}" }
                                        td { class: "num", "{choice.mv.score}" }
                                        if let Some(endgame) = &choice.endgame {
                                            td { class: "num strong",
                                                if endgame.value > 0 { "+{endgame.value}" } else { "{endgame.value}" }
                                            }
                                            td { class: "mono small line", "{endgame.continuation}" }
                                        } else {
                                            td { class: "num mono", "{choice.mv.leave}" }
                                            td { class: "num", "{valuation:.1}" }
                                            if let Some(win) = choice.win_pct {
                                                td { class: "num strong", "{win:.1}%" }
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
    }
}
