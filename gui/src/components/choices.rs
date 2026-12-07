use crate::components::peg_outcomes::PegOutcomesView;
use crate::state::{AnalysisKind, AppState};
use dioxus::prelude::*;
use magpie_client::types::{EndgameMove, Inference};

#[component]
pub fn ChoicesPanel() -> Element {
    let state = use_context::<AppState>();
    let mut selected = state.selected;
    let mut move_text = state.move_text;
    let sim = state.sim.read().clone();
    let choices = state.choices.read().clone();
    let simulated = choices.iter().any(|choice| choice.win_pct.is_some());
    let solved = choices.iter().any(|choice| choice.endgame.is_some());
    let pre_endgame = choices.iter().any(|choice| choice.peg.is_some());
    let current = *selected.read();
    let settings = state.settings.read().clone();
    // Review: the move played here, and how it fares.
    let played_key = state.played().map(|played| played.key);
    let assessment = state.played_assessment();
    let can_continue = state.can_continue_sim() && state.review.read().is_none();
    let can_resume = state.can_resume_peg() && state.review.read().is_none();
    // The endgame line selected, to step through on the board.
    let line_selected = current
        .and_then(|index| choices.get(index))
        .and_then(|choice| {
            let endgame = choice.endgame.as_ref()?;
            (!endgame.line.is_empty())
                .then(|| (choice.mv.ucgi.clone(), endgame.line.clone(), endgame.exact))
        });
    // The pre-endgame play selected, whose draw outcomes show below.
    let peg_selected = current
        .and_then(|index| choices.get(index))
        .filter(|choice| choice.peg.is_some())
        .map(|choice| choice.mv.text.clone());
    let typed = !state.move_text.read().trim().is_empty();
    rsx! {
        if sim.running || sim.ended.is_some() {
            div { class: "sim-status",
                div { class: "grow",
                    div { class: "strong",
                        if sim.from_book && !sim.running {
                            "From the opening book"
                        } else if sim.running && sim.paused && sim.pause_settled {
                            "Paused"
                        } else if sim.running && sim.paused {
                            "Pausing…"
                        } else if sim.running {
                            match sim.kind {
                                AnalysisKind::Endgame => "Solving the endgame…",
                                AnalysisKind::Peg => "Solving the pre-endgame…",
                                AnalysisKind::Infer => "Inferring…",
                                AnalysisKind::Sim => "Simulating…",
                            }
                        } else {
                            "{sim.ended.clone().unwrap_or_default()}"
                        }
                    }
                    div { class: "muted small",
                        if sim.kind == AnalysisKind::Infer {
                            "{sim.seconds:.1} s"
                        } else if sim.kind == AnalysisKind::Peg {
                            if sim.searched_out {
                                "Solved · {sim.seconds:.1} s"
                            } else if sim.stage <= 0 {
                                "Ranking the plays · {sim.seconds:.1} s"
                            } else {
                                "{sim.depth} moves deep: {sim.completed} of {sim.total} plays · {sim.seconds:.1} s"
                            }
                        } else if sim.kind == AnalysisKind::Endgame {
                            if sim.searched_out {
                                "Searched to the end · {sim.seconds:.1} s"
                            } else if sim.depth > 0 {
                                "{sim.depth} moves deep · {sim.seconds:.1} s"
                            } else {
                                "Starting · {sim.seconds:.1} s"
                            }
                        } else if sim.from_book {
                            "Results from simulations made ahead of time"
                        } else {
                            "{settings.plies} plies · {sim.iterations} iterations · {sim.seconds:.1} s"
                        }
                    }
                    // Inference spends a sim's time limit first (D47).
                    if let Some(inferred) = sim
                        .inference_seconds
                        .filter(|inferred| sim.limit_seconds > 0 && *inferred >= sim.limit_seconds as f64)
                    {
                        div { class: "muted small", role: "status",
                            "Inference took {inferred:.1} s, past the {sim.limit_seconds} s limit, so the sim had only a moment."
                        }
                    }
                }
                if can_continue {
                    div { class: "continue",
                        button {
                            title: "Simulate these plays again, adding to their statistics",
                            onclick: move |_| state.continue_sim(false),
                            "Continue sim"
                        }
                        button {
                            disabled: current.is_none(),
                            title: "Simulate the selected play alone, adding to its statistics",
                            onclick: move |_| state.continue_sim(true),
                            "Continue selected"
                        }
                        button {
                            disabled: !typed,
                            title: "Simulate the move typed or put on the board, and add it to these",
                            onclick: move |_| state.add_to_sim(),
                            "Add to sim"
                        }
                    }
                }
                if can_resume {
                    div { class: "continue",
                        button {
                            title: "Carry the solve on from where it stopped, for another time limit",
                            onclick: move |_| state.resume_pre_endgame(),
                            "Resume solve"
                        }
                    }
                }
                if sim.running {
                    button {
                        title: "Pause in place; Resume carries on from the same results",
                        onclick: move |_| state.toggle_pause(),
                        if sim.paused { "Resume" } else { "Pause" }
                    }
                    button { onclick: move |_| state.stop(),
                        if state.review.read().is_some() { "Stop review" } else { "Stop" }
                    }
                }
            }
        }
        if let Some(inference) = state.inference.read().clone() {
            InferenceView { inference }
        }
        if let Some(assessment) = assessment {
            div { class: "played-note", role: "status", "{assessment}" }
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
                            } else if pre_endgame {
                                th { class: "num", "Win %" }
                                th { class: "num", "Spread" }
                                th { class: "num", title: "Draw orders won, tied and lost", "W–T–L" }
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
                                let played = played_key.as_ref() == Some(&choice.mv.key());
                                let mut class = String::new();
                                if current == Some(index) {
                                    class.push_str("selected ");
                                }
                                if played {
                                    class.push_str("played");
                                }
                                // A played move shown below the ranking carries its rank.
                                let rank = match choice.rank {
                                    Some(rank) if rank != index + 1 => Some(format!("#{rank}")),
                                    None => Some("—".to_string()),
                                    _ => None,
                                };
                                rsx! {
                                    tr {
                                        key: "{index}-{choice.mv.ucgi}",
                                        class: "{class}",
                                        "aria-selected": current == Some(index),
                                        tabindex: "0",
                                        onclick: move |_| {
                                            if *selected.read() == Some(index) {
                                                selected.set(None);
                                            } else {
                                                state.clear_draft();
                                                selected.set(Some(index));
                                                move_text.set(String::new());
                                            }
                                        },
                                        // Enter or Space selects, as a click does.
                                        onkeydown: move |event| {
                                            if crate::components::activates(&event) {
                                                event.prevent_default();
                                                if *selected.read() == Some(index) {
                                                    selected.set(None);
                                                } else {
                                                    state.clear_draft();
                                                    selected.set(Some(index));
                                                    move_text.set(String::new());
                                                }
                                            }
                                        },
                                        ondoubleclick: move |_| {
                                            state.clear_draft();
                                            move_text.set(ucgi.clone());
                                        },
                                        td { class: "mono",
                                            if let Some(rank) = rank {
                                                span { class: "rank muted small", "{rank} " }
                                            }
                                            "{choice.mv.text}"
                                            if played {
                                                span { class: "played-tag", "played" }
                                            }
                                        }
                                        td { class: "num", "{choice.mv.score}" }
                                        if let Some(peg) = &choice.peg {
                                            td { class: "num strong",
                                                title: if peg.cut { "Cut short: at most this" } else { "" },
                                                match choice.win_pct {
                                                    Some(win) if peg.cut => format!("≤{win:.1}%"),
                                                    Some(win) => format!("{win:.1}%"),
                                                    None => "…".to_string(),
                                                }
                                            }
                                            td { class: "num",
                                                match peg.spread {
                                                    Some(spread) => format!("{spread:+.1}"),
                                                    None => String::new(),
                                                }
                                            }
                                            td { class: "num mono", "{peg.record}" }
                                        } else if let Some(endgame) = &choice.endgame {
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
            if let Some((first, line, exact)) = line_selected {
                EndgameLineView { key: "{first}", first, line, exact }
            }
            if let Some(move_text) = peg_selected {
                PegOutcomesView { key: "{move_text}", move_text }
            }
        }
    }
}

/// An endgame line's moves, each showing the board through it.
#[component]
fn EndgameLineView(first: String, line: Vec<EndgameMove>, exact: usize) -> Element {
    let state = use_context::<AppState>();
    let mut preview = state.line_preview;
    let through = preview
        .read()
        .as_ref()
        .filter(|(shown, _)| *shown == first)
        .map(|(_, steps)| *steps);
    let players = state
        .record
        .read()
        .as_ref()
        .map(|record| record.players.clone())
        .unwrap_or_default();
    rsx! {
        div { class: "endgame-line",
            div { class: "peg-outcomes-bar",
                strong { "The line" }
                span { class: "muted small", "Choose a move to show the line through it on the board." }
            }
            div { class: "line-steps", role: "group", "aria-label": "Endgame line",
                for (index, step) in line.into_iter().enumerate() {
                    if index == exact && exact > 0 {
                        span {
                            class: "muted small",
                            title: "The exact search ends here; the rest is a quick playout",
                            "|"
                        }
                    }
                    button {
                        class: "line-step owner-{step.player}",
                        "aria-pressed": through == Some(index + 1),
                        "aria-label": {
                            let who = players.get(step.player).cloned().unwrap_or_default();
                            format!("{who}: {}, {} points", step.mv.text, step.mv.score)
                        },
                        onclick: {
                            let first = first.clone();
                            move |_| {
                                if through == Some(index + 1) {
                                    preview.set(None);
                                } else {
                                    preview.set(Some((first.clone(), index + 1)));
                                }
                            }
                        },
                        span { class: "owner-swatch owner-{step.player}", "aria-hidden": "true" }
                        "{index + 1}. {step.mv.text} · {step.mv.score}"
                        if let (Some(rack), Some(points)) = (&step.opponent_rack, step.rack_points) {
                            " (out: {rack} +{points})"
                        }
                    }
                }
            }
        }
    }
}

/// What the player who just moved most likely kept: their likeliest leaves,
/// and each letter's chance against a random draw's.
#[component]
fn InferenceView(inference: Inference) -> Element {
    let what = if inference.exchanged > 0 {
        format!("Exchanged {}", inference.exchanged)
    } else {
        format!("Played {} for {}", inference.played, inference.score)
    };
    let exchange = inference.exchanged > 0;
    let mut letters = inference.letters.clone();
    // The letters the play says most about first.
    letters.sort_by(|a, b| {
        (b.pct - b.random_pct)
            .abs()
            .total_cmp(&(a.pct - a.random_pct).abs())
    });
    rsx! {
        section { class: "inference", "aria-label": "Inference",
            div { class: "strong", "{what}" }
            if inference.racks == 0 {
                p { class: "muted small",
                    "No rack fits: the play was far from the best with every rack it could have come from."
                }
            } else {
                div { class: "muted small", "{inference.racks} racks fit the play" }
                div { class: "letter-odds",
                    for odds in letters.iter().take(12) {
                        span {
                            key: "{odds.letter}",
                            class: if odds.pct > odds.random_pct + 5.0 { "odds up" } else if odds.pct + 5.0 < odds.random_pct { "odds down" } else { "odds" },
                            title: "{odds.pct:.0}% given the play; {odds.random_pct:.0}% at random",
                            b { "{odds.letter}" }
                            " {odds.pct:.0}%"
                        }
                    }
                }
                table { class: "choices",
                    thead {
                        tr {
                            th { "Kept" }
                            if exchange { th { "Threw" } }
                            th { class: "num", "Chance" }
                            th { class: "num", "Leave value" }
                        }
                    }
                    tbody {
                        for (index, leave) in inference.leaves.iter().take(10).enumerate() {
                            tr { key: "{index}",
                                td { class: "mono", "{leave.leave}" }
                                if exchange {
                                    td { class: "mono", "{leave.exchanged.clone().unwrap_or_default()}" }
                                }
                                td { class: "num", "{leave.pct:.1}%" }
                                td { class: "num", "{leave.equity:+.1}" }
                            }
                        }
                    }
                }
            }
        }
    }
}
