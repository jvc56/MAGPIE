//! The PEG tab's In progress table, above the ranking while a solve runs:
//! the play solved alone, with a row for each of its draws, or the plays
//! solved at once, a row each, as the engine's status shows them. It folds
//! shut (Settings' `peg_progress_open`).

use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::{PegDrawProgress, PegWorking};

#[component]
pub fn PegProgress(working: PegWorking) -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let open = settings.read().peg_progress_open;
    let notation = state.notation();
    let alone = working.at_once == 0;
    let heading = match (&working.mv, alone) {
        (Some(play), true) => notation.move_text(play),
        // i18n: the pre-endgame plays being solved at the same time.
        _ => trn!("{n} play at once", "{n} plays at once", working.at_once),
    };
    let summary = if alone {
        format!(
            "{} · {}",
            seconds(Some(working.seconds)),
            // i18n: the play's draws (tiles it could draw from the bag) solved so far, of all.
            trn!(
                "{done} of {n} draw",
                "{done} of {n} draws",
                working.draws_total,
                done = working.draws_done
            )
        )
    } else {
        // i18n: the plays being solved at once are listed the longest-running first.
        tr!("longest first").to_string()
    };
    rsx! {
        section { class: "peg-progress", "aria-label": tr!("In progress"),
            button {
                class: "peg-progress-head",
                r#type: "button",
                "aria-expanded": open,
                title: if open { tr!("Fold the table shut") } else { tr!("Show each draw being solved") },
                onclick: move |_| {
                    let now = settings.read().peg_progress_open;
                    settings.write().peg_progress_open = !now;
                },
                span { class: "peg-progress-title",
                    span { class: "fold-mark", "aria-hidden": "true", if open { "▾" } else { "▸" } }
                    span { class: "muted", {tr!("In progress:")} }
                    span { class: if alone { "mono strong" } else { "" }, "{heading}" }
                }
                span { class: "muted small", "{summary}" }
            }
            if open {
                div { class: "peg-progress-scroll",
                    if alone {
                        table { class: "peg-progress-table",
                            thead {
                                tr {
                                    th { scope: "col", title: tr!("The tiles the play draws; a pass or an exchange draws none, and its draws differ in the bag it leaves (-/W)"), {trc!("noun", "Draw")} }
                                    th { scope: "col", {tr!("Status")} }
                                    th { scope: "col", class: "num", title: tr!("How long this draw's own solve has taken: draws wait for a thread, so they can start after the play"), {tr!("Time")} }
                                    // i18n: Spread: the difference between the players' scores.
                                    th { scope: "col", class: "num", title: tr!("The mean spread of the draw's endgames, once solved"), {tr!("Spread")} }
                                    th { scope: "col", class: "num", title: tr!("The depth of the endgame being searched; nested when the draw leaves tiles in the bag, and its solve works through the replies and later draws"), {tr!("Depth")} }
                                    th { scope: "col", class: "num", title: tr!("The endgame's first plays searched at that depth, of all"), {tr!("Root plays")} }
                                }
                            }
                            tbody {
                                for (index, draw) in working.draws.iter().enumerate() {
                                    DrawRow { key: "{index}", draw: draw.clone() }
                                }
                            }
                        }
                    } else {
                        table { class: "peg-progress-table",
                            thead {
                                tr {
                                    th { scope: "col", {trc!("noun", "Play")} }
                                    th { scope: "col", class: "num", title: tr!("The play's draws solved, of all"), {trc!("noun", "Draws")} }
                                    th { scope: "col", class: "num", {tr!("Time")} }
                                    th { scope: "col", title: tr!("The draw it is solving"), {trc!("noun", "Draw")} }
                                    th { scope: "col", class: "num", {tr!("Depth")} }
                                    th { scope: "col", class: "num", {tr!("Root plays")} }
                                }
                            }
                            tbody {
                                for (index, play) in working.plays.iter().enumerate() {
                                    tr { key: "{index}", class: if play.draw.is_some() { "running" } else { "" },
                                        td { class: "mono", "{notation.move_text(&play.mv)}" }
                                        td { class: "num", {tr!("{done} of {total}", done = play.draws_done, total = play.draws_total)} }
                                        td { class: "num", "{seconds(Some(play.seconds))}" }
                                        td { class: "mono", {play.draw.as_ref().map(|draw| draw.draw.clone()).unwrap_or_default()} }
                                        td { class: "num", {play.draw.as_ref().map(depth_text).unwrap_or_default()} }
                                        td { class: "num", {play.draw.as_ref().map(root_text).unwrap_or_default()} }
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

/// A draw of the play solved alone.
#[component]
fn DrawRow(draw: PegDrawProgress) -> Element {
    let (status, class) = status(&draw);
    let spread = draw
        .spread
        .map(|spread| crate::i18n::number_text(&format!("{spread:+.1}")))
        .unwrap_or_default();
    rsx! {
        tr { class: if draw.state == "running" { "running" } else { "" },
            td { class: "mono", "{draw.draw}" }
            td { class: "{class}", "{status}" }
            td { class: "num", "{seconds(draw.seconds)}" }
            td { class: "num", "{spread}" }
            td { class: "num", "{depth_text(&draw)}" }
            td { class: "num", "{root_text(&draw)}" }
        }
    }
}

/// A draw's status, and its class: waiting, solving, stopped, or once done
/// won, tied or lost when every draw order went that way, else how many of
/// each.
fn status(draw: &PegDrawProgress) -> (String, &'static str) {
    match draw.state.as_str() {
        "running" => (tr!("solving").into(), "accent"),
        "stopped" => (tr!("stopped").into(), "muted"),
        "done" => {
            let losses = draw.orderings - draw.wins - draw.ties;
            if draw.orderings > 0 && draw.wins == draw.orderings {
                (tr!("won").into(), "win")
            } else if draw.orderings > 0 && draw.ties == draw.orderings {
                (tr!("tied").into(), "tie")
            } else if draw.orderings > 0 && losses == draw.orderings {
                (tr!("lost").into(), "loss")
            } else {
                (
                    // i18n: how many of the draw's orders the player won (W), tied (T) and lost (L); keep it short.
                    tr!(
                        "{wins}W {ties}T {losses}L",
                        wins = draw.wins,
                        ties = draw.ties,
                        losses
                    ),
                    "",
                )
            }
        }
        _ => (tr!("waiting").into(), "muted"),
    }
}

fn seconds(seconds: Option<f64>) -> String {
    seconds
        // i18n: a time in seconds, abbreviated: "2.5s".
        .map(|seconds| tr!("{seconds}s", seconds = crate::i18n::decimal(seconds, 1)))
        .unwrap_or_default()
}

fn depth_text(draw: &PegDrawProgress) -> String {
    match draw.depth {
        Some(depth) => depth.to_string(),
        // i18n: the endgame search is nested: the draw leaves tiles in the bag.
        None if draw.nested => tr!("nested").into(),
        None => String::new(),
    }
}

fn root_text(draw: &PegDrawProgress) -> String {
    if draw.depth.is_some() && draw.root_total > 0 {
        tr!(
            "{done} of {total}",
            done = draw.root_done,
            total = draw.root_total
        )
    } else {
        String::new()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn done(wins: i64, ties: i64, orderings: i64) -> PegDrawProgress {
        PegDrawProgress {
            draw: "J".into(),
            state: "done".into(),
            wins,
            ties,
            orderings,
            ..Default::default()
        }
    }

    #[test]
    fn a_draw_says_how_it_went() {
        assert_eq!(status(&done(2, 0, 2)).0, "won");
        assert_eq!(status(&done(0, 1, 1)).0, "tied");
        assert_eq!(status(&done(0, 0, 1)).0, "lost");
        assert_eq!(status(&done(1, 1, 3)).0, "1W 1T 1L");
        let waiting = PegDrawProgress {
            state: "queued".into(),
            ..Default::default()
        };
        assert_eq!(status(&waiting).0, "waiting");
    }

    #[test]
    fn a_running_draw_shows_its_search() {
        let searching = PegDrawProgress {
            state: "running".into(),
            depth: Some(3),
            root_done: 2232,
            root_total: 4724,
            ..Default::default()
        };
        assert_eq!(depth_text(&searching), "3");
        assert_eq!(root_text(&searching), "2232 of 4724");
        let nested = PegDrawProgress {
            state: "running".into(),
            nested: true,
            ..Default::default()
        };
        assert_eq!(depth_text(&nested), "nested");
        assert_eq!(root_text(&nested), "");
    }
}
