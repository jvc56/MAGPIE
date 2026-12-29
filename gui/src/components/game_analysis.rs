//! The History tab's analysis: at its foot, Analyze… (whose moves it
//! grades chosen as it starts) or its progress, with links to the
//! settings; in the history's own foot, under each player's column, what
//! their moves lost, and a link to their full analysis. The grades' marks are in the
//! history's cells (history.rs). While it runs, the turn it is on shows in
//! the Engine panel (game_analysis.rs).

use crate::game_analysis::TurnGrade;
use crate::state::{AppState, Dialog, SettingsSection};
use dioxus::prelude::*;

/// A graded turn: whose move it was, and its grade.
#[derive(Clone, Debug, PartialEq)]
struct GradedTurn {
    /// The player graded: a failed challenge's challenger.
    player: usize,
    grade: TurnGrade,
    /// A failed challenge's cost, not a turn: its losses count, and it
    /// adds no turn to a mean a turn.
    challenge: bool,
}

impl AppState {
    /// Every turn of the game shown with a grade, in order.
    fn graded_turns(&self) -> Vec<GradedTurn> {
        let Some(record) = self.record.read().clone() else {
            return Vec::new();
        };
        let events = record.events();
        (0..events.len())
            .filter_map(|at| {
                let grade = self.turn_grade(at)?;
                Some(GradedTurn {
                    player: crate::challenge_cost::graded_player(&events, at),
                    grade,
                    challenge: crate::challenge_cost::is_bonus_event(&events, at),
                })
            })
            .collect()
    }
}

/// The bar at the history's foot: Analyze…, which asks whose moves to
/// grade, both players' or one's (or Stop, with its progress), and links
/// to Settings ▸ Analysis and Settings ▸ History.
#[component]
pub fn AnalysisBar() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let mut dialog = state.dialog;
    let mut open = use_signal(|| false);
    let Some(record) = state.record.read().clone() else {
        return rsx! {};
    };
    let players = record.players.clone();
    // Analyze game in this tab, or in another, which this one waits for.
    let here = state.reviewing_live();
    let review = if here { *state.review.read() } else { None };
    // A folder's run this game's analysis is part of: Stop stops the run.
    let run = state.running_run_of(state.game_tabs.read().live);
    let elsewhere = state.review.read().is_some() && !here;
    let review_tab = *state.review_tab.read();
    let playing = state.playing_magpie();
    let has_moves = (0..record.event_count()).any(|at| record.analyzed_move(at).is_some());
    let busy = *state.busy.read() || *state.thinking.read();
    let seconds = settings.read().review_seconds;
    let failed = {
        let queue = state.game_analysis.read();
        if queue.tab == Some(state.game_tabs.read().live) {
            queue.failed.len()
        } else {
            0
        }
    };
    let shown = *open.read() && review.is_none();
    // Both players', then each player's.
    let choices: Vec<(Option<usize>, String)> =
        std::iter::once((None, tr!("Both players").to_string()))
            .chain(
                players
                    .iter()
                    .enumerate()
                    .map(|(seat, name)| (Some(seat), name.clone())),
            )
            .collect();
    rsx! {
        div { class: "analysis-bar", role: "toolbar", "aria-label": tr!("Game analysis"),
            if let Some(progress) = review {
                if let Some((run_id, game, games)) = run {
                    button {
                        r#type: "button",
                        title: tr!("Stop analyzing every game of the run, keeping what is done: analyzing them again carries on from here"),
                        onclick: move |_| state.stop_folder_run(run_id),
                        {tr!("Stop all games")}
                    }
                    span { class: "muted small", role: "status",
                        {tr!("Analyzing {done} of {total} · game {game} of {games}", done = progress.done, total = progress.total, game, games)}
                    }
                } else {
                    button {
                        r#type: "button",
                        onclick: move |_| state.stop_review(),
                        {trc!("verb", "Stop")}
                    }
                    span { class: "muted small", role: "status",
                        {tr!("Analyzing {done} of {total}", done = progress.done, total = progress.total)}
                    }
                }
            } else if elsewhere {
                span { class: "muted small", role: "status", {tr!("Analyze game is running in another tab.")} }
                if let Some(tab) = review_tab {
                    button {
                        r#type: "button",
                        onclick: move |_| state.switch_tab(tab),
                        {tr!("Show it")}
                    }
                }
            } else {
                // A game against MAGPIE stops where it stands, to be
                // analyzed or edited at once.
                if playing {
                    button {
                        r#type: "button",
                        title: tr!("Stop playing MAGPIE: the game stays as it is, to analyze or edit"),
                        "aria-haspopup": "dialog",
                        onclick: move |_| dialog.set(Some(Dialog::StopPlaying)),
                        {tr!("Stop playing")}
                    }
                }
                div {
                    class: "menu",
                    onkeydown: move |event| {
                        if event.key() == Key::Escape {
                            event.stop_propagation();
                            open.set(false);
                        }
                    },
                    if shown {
                        div { class: "menu-scrim", onclick: move |_| open.set(false) }
                    }
                    button {
                        class: "primary",
                        r#type: "button",
                        "aria-haspopup": "menu",
                        "aria-expanded": shown,
                        disabled: playing || busy || !has_moves,
                        // i18n: {seconds} is a number of seconds; "Settings ▸ Analysis" names the Settings section.
                        title: tr!("Analyze each turn with no analysis kept, and grade the move played: both players' moves, or one's. {seconds} s a simulated turn (Settings ▸ Analysis)", seconds),
                        onclick: move |_| {
                            let was = *open.read();
                            open.set(!was);
                        },
                        {tr!("Analyze…")}
                    }
                    if shown {
                        div {
                            class: "menu-list up",
                            role: "menu",
                            "aria-label": tr!("Whose moves to analyze"),
                            tabindex: "-1",
                            onmounted: move |element| async move {
                                let _ = element.data().set_focus(true).await;
                            },
                            for (seat, name) in choices {
                                button {
                                    key: "{name}",
                                    role: "menuitem",
                                    onclick: move |_| {
                                        open.set(false);
                                        settings.write().analysis_player = seat;
                                        state.analyze_game();
                                    },
                                    span {
                                        if seat.is_some() { {tr!("{player}'s moves", player = name)} } else { "{name}" }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if failed > 0 {
                // i18n: {n} turns of the game.
                span { class: "muted small", title: tr!("Turns need their racks recorded"), {trn!("{n} not analyzed", "{n} not analyzed", failed)} }
            }
            span { class: "analysis-links",
                button {
                    class: "link-button",
                    r#type: "button",
                    "aria-haspopup": "dialog",
                    title: tr!("Analyze time limits, how it grades endgames, RLAMC, and mistake sizes"),
                    onclick: move |_| dialog.set(Some(Dialog::Settings(SettingsSection::Analyze))),
                    {tr!("Analysis settings")}
                }
                button {
                    class: "link-button",
                    r#type: "button",
                    "aria-haspopup": "dialog",
                    title: tr!("What the history shows of each move: scores, racks, upcoming moves"),
                    onclick: move |_| dialog.set(Some(Dialog::Settings(SettingsSection::History))),
                    {tr!("History settings")}
                }
            }
        }
    }
}

/// The history's foot, once Analyze game graded a turn of the game (or a
/// report of it did): a table across both columns, a label column and the
/// players side by side, of the mistake index (when mistakes are sized),
/// the win % and adjusted equity their moves lost (analyze.c's WPL and
/// AEqL), in all and a turn, and the bingos they missed; under each player's, a link to their full
/// analysis of the game, in a Summary tab.
#[component]
pub fn AnalysisFoot() -> Element {
    let state = use_context::<AppState>();
    let sized = state.settings.read().analysis_sized;
    // Only a game Analyze game went through, here or in a report kept: the
    // turns a sim of the user's own graded don't make a summary.
    let live = state.game_tabs.read().live;
    let analyzing_here = state.game_analysis.read().tab == Some(live);
    let reviewed = analyzing_here || !state.report_grades.read().is_empty();
    if !reviewed {
        return rsx! {};
    }
    // Only the players analyzed have a summary: a turn of the other's
    // graded by a sim of the user's own doesn't make one.
    let seats = if analyzing_here {
        state.game_analysis.read().seats
    } else {
        let events = state
            .record
            .read()
            .as_ref()
            .map(|record| record.events())
            .unwrap_or_default();
        let mut seats = [false, false];
        for at in state.report_grades.read().keys() {
            if *at < events.len() {
                seats[crate::challenge_cost::graded_player(&events, *at)] = true;
            }
        }
        seats
    };
    let turns: Vec<GradedTurn> = state
        .graded_turns()
        .into_iter()
        .filter(|turn| seats.get(turn.player).copied().unwrap_or(false))
        .collect();
    if turns.is_empty() {
        return rsx! {};
    }
    let names = state
        .record
        .read()
        .as_ref()
        .map(|record| record.players.clone())
        .unwrap_or_default();
    // Each player's summary, none for a player not analyzed.
    let summaries: Vec<Option<PlayerSummary>> = (0..2)
        .map(|seat| {
            let mine: Vec<&GradedTurn> = turns.iter().filter(|turn| turn.player == seat).collect();
            (!mine.is_empty()).then(|| player_summary(&mine, sized))
        })
        .collect();
    // The table's rows: a label, whether it is a mean a turn (indented
    // under its total), what it says on hover, and each player's value.
    let mut rows: Vec<(&'static str, bool, &'static str, [Option<String>; 2])> = Vec::new();
    let each = |value: &dyn Fn(&PlayerSummary) -> Option<String>| -> [Option<String>; 2] {
        [0, 1].map(|seat| summaries[seat].as_ref().and_then(value))
    };
    if sized {
        rows.push((
            // i18n: Short for "Mistake index".
            trc!("column heading", "MI"),
            false,
            tr!("Mistake index: 0.2 an inaccuracy, 0.5 a mistake, 1 a blunder"),
            each(&|summary| {
                summary
                    .mistake_index
                    .map(|index| crate::i18n::decimal(index, 1))
            }),
        ));
    }
    let adjusted_about = tr!("Equity lost against the best move, or where the move kept more equity than the best but less win %, the win % lost at 2.26 points a percent");
    rows.push((
        // i18n: Short for "Win % lost".
        trc!("column heading", "W% lost"),
        false,
        tr!("Win % lost, over the game"),
        each(&|summary| {
            summary
                .win_lost
                .map(|loss| crate::i18n::decimal(loss.total, 1))
        }),
    ));
    rows.push((
        // i18n: Under a total: its average a turn.
        trc!("column heading", "per turn"),
        true,
        tr!("Win % lost a turn"),
        each(&|summary| {
            summary
                .win_lost
                .map(|loss| crate::i18n::decimal(loss.mean(), 2))
        }),
    ));
    rows.push((
        // i18n: Short for "Equity lost".
        trc!("column heading", "Eq lost"),
        false,
        adjusted_about,
        each(&|summary| {
            summary
                .adjusted_lost
                .map(|loss| crate::i18n::decimal(loss.total, 1))
        }),
    ));
    rows.push((
        trc!("column heading", "per turn"),
        true,
        tr!("Equity lost a turn"),
        each(&|summary| {
            summary
                .adjusted_lost
                .map(|loss| crate::i18n::decimal(loss.mean(), 2))
        }),
    ));
    rows.push((
        trc!("column heading", "Bingos missed"),
        false,
        tr!("Turns where the best play was a bingo and no bingo was played"),
        each(&|summary| Some(crate::i18n::count(summary.missed_bingos as u64))),
    ));
    let analyzed = [summaries[0].is_some(), summaries[1].is_some()];
    // The win % graph: the moves to come stay hidden with spoilers, and
    // MAGPIE's exchanges its own, as the history keeps them.
    let hidden_from = state
        .settings
        .read()
        .hide_spoilers
        .then(|| *state.cursor.read());
    let graph_names: [String; 2] = [0, 1].map(|seat| names.get(seat).cloned().unwrap_or_default());
    let mut settings = state.settings;
    let shows_summary = settings.read().summary_history;
    let shows_graph = state.settings.read().win_graph_history;
    let graph_turns = state
        .record
        .read()
        .clone()
        .filter(|_| shows_graph)
        .map(|record| {
            crate::win_graph::record_turns(
                &record,
                |at| {
                    state.turn_grade(at).map(|grade| crate::win_graph::TurnWin {
                        played: grade.played_win,
                        best: grade.best_win,
                        grade: Some(grade.grade),
                    })
                },
                hidden_from,
                state.hidden_magpie_seat(),
            )
        })
        .map(|turns| crate::win_graph::in_notation(turns, state.notation()))
        .unwrap_or_default();
    let mut graph_hover = state.win_graph_hover;
    rsx! {
        tfoot { class: "analysis-foot",
            tr {
                td { class: "turn muted small", title: tr!("Analyze game's summary of each player's moves"), "Σ" }
                // One label column, and the players side by side.
                td { colspan: "2", class: "analysis-player",
                    // Hidden, only its heading, with Show.
                    p { class: "win-graph-head",
                        span { {tr!("Mistakes summary")} }
                        button {
                            class: "link-button win-graph-hide",
                            r#type: "button",
                            "aria-expanded": shows_summary,
                            title: if shows_summary { tr!("Hide the mistakes summary under the history, as Settings ▸ Analysis does: its Show shows it again") } else { tr!("Show the mistakes summary under the history, as Settings ▸ Analysis does") },
                            onclick: move |_| settings.write().summary_history = !shows_summary,
                            if shows_summary { {trc!("verb", "Hide")} } else { {trc!("verb", "Show")} }
                        }
                    }
                    if shows_summary {
                        table { class: "analysis-stats",
                            thead {
                                tr {
                                    th {}
                                    for seat in 0..2 {
                                        th {
                                            key: "{seat}",
                                            class: if analyzed[seat] { "num analysis-name owner-text-{seat}" } else { "num analysis-name muted" },
                                            title: if analyzed[seat] { names.get(seat).cloned().unwrap_or_default() } else { tr!("{player}: not analyzed", player = names.get(seat).cloned().unwrap_or_default()) },
                                            "{names.get(seat).cloned().unwrap_or_default()}"
                                        }
                                    }
                                }
                            }
                            tbody {
                                for (index, (label, per_turn, about, values)) in rows.into_iter().enumerate() {
                                    tr { key: "{index}", class: if per_turn { "per-turn" } else { "" }, title: "{about}",
                                        th { "{label}" }
                                        for seat in 0..2 {
                                            td { key: "{seat}", class: "num",
                                                match &values[seat] {
                                                    Some(value) => rsx! { "{value}" },
                                                    None if analyzed[seat] => rsx! { "—" },
                                                    None => rsx! {},
                                                }
                                            }
                                        }
                                    }
                                }
                                tr { class: "analysis-open",
                                    th { {tr!("Full analysis")} }
                                    for seat in 0..2 {
                                        td { key: "{seat}", class: "num",
                                            if analyzed[seat] {
                                                button {
                                                    class: "link-button analysis-more",
                                                    r#type: "button",
                                                    title: tr!("{player}'s full analysis of the game, in a Summary tab: their totals and their biggest mistakes, each a link to its turn", player = names.get(seat).cloned().unwrap_or_default()),
                                                    onclick: move |_| state.open_game_summary(seat),
                                                    {trc!("verb", "Open ›")}
                                                }
                                            } else {
                                                span { class: "muted not-analyzed", title: tr!("Analyze game didn't analyze this player's moves"), "—" }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    // Hidden, only its heading, with Show.
                    if !shows_graph || !graph_turns.is_empty() {
                        crate::win_graph::WinGraph {
                            turns: graph_turns,
                            names: graph_names,
                            report: false,
                            onhover: move |event| graph_hover.set(event),
                            onpick: move |at| state.navigate(at),
                        }
                    }
                }
            }
        }
    }
}

/// A loss summed over a player's graded turns that have it.
#[derive(Clone, Copy, Debug, PartialEq)]
struct Loss {
    total: f64,
    turns: usize,
}

impl Loss {
    fn mean(self) -> f64 {
        self.total / self.turns.max(1) as f64
    }

    /// The sum of the losses the turns have, or `None` when none has one:
    /// each `(loss, whether it is a turn)`, a failed challenge's being none.
    fn of(losses: impl Iterator<Item = (Option<f64>, bool)>) -> Option<Loss> {
        let (total, turns, any) = losses
            .filter_map(|(lost, turn)| Some((lost?, turn)))
            .fold((0.0, 0, false), |(sum, count, _), (lost, turn)| {
                (sum + lost, count + usize::from(turn), true)
            });
        any.then_some(Loss { total, turns })
    }
}

/// What the summary says of a player's graded turns.
struct PlayerSummary {
    /// With mistakes sized.
    mistake_index: Option<f64>,
    win_lost: Option<Loss>,
    adjusted_lost: Option<Loss>,
    /// The turns whose best play was a bingo where no bingo was played.
    missed_bingos: usize,
}

fn player_summary(turns: &[&GradedTurn], sized: bool) -> PlayerSummary {
    PlayerSummary {
        mistake_index: (sized && !turns.is_empty()).then(|| {
            turns
                .iter()
                .map(|turn| turn.grade.grade.mistake_points())
                .sum()
        }),
        win_lost: Loss::of(
            turns
                .iter()
                .map(|turn| (turn.grade.win_lost, !turn.challenge)),
        ),
        adjusted_lost: Loss::of(
            turns
                .iter()
                .map(|turn| (turn.grade.adjusted_equity_lost, !turn.challenge)),
        ),
        missed_bingos: turns.iter().filter(|turn| turn.grade.missed_bingo).count(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::game_analysis::Grade;
    use crate::state::AnalysisKind;

    fn graded(
        player: usize,
        grade: Grade,
        win: f64,
        equity: Option<f64>,
        adjusted: Option<f64>,
    ) -> GradedTurn {
        GradedTurn {
            player,
            grade: TurnGrade {
                grade,
                kind: AnalysisKind::Sim,
                played: "8D RETAIN".into(),
                best: "8D RETAINS".into(),
                played_win: Some(50.0),
                best_win: Some(50.0 + win),
                win_lost: Some(win),
                equity_lost: equity,
                adjusted_equity_lost: adjusted,
                spread_lost: None,
                plain_gap: None,
                missed_bingo: false,
            },
            challenge: false,
        }
    }

    #[test]
    fn a_players_losses_add_up_over_the_turns_that_have_them() {
        let turns = [
            graded(0, Grade::Medium, 4.0, Some(6.0), Some(6.0)),
            graded(0, Grade::Small, 2.0, Some(0.0), Some(4.52)),
            graded(0, Grade::Optimal, 0.0, None, None),
        ];
        let mine: Vec<&GradedTurn> = turns.iter().collect();
        let summary = player_summary(&mine, true);
        assert_eq!(
            summary.win_lost,
            Some(Loss {
                total: 6.0,
                turns: 3
            })
        );
        assert!((summary.mistake_index.unwrap() - 0.7).abs() < 1e-9);
        let adjusted = summary.adjusted_lost.unwrap();
        assert!((adjusted.total - 10.52).abs() < 1e-9 && adjusted.turns == 2);
        assert_eq!(player_summary(&[], false).win_lost, None);
        assert_eq!(summary.missed_bingos, 0);
        let mut missed = graded(1, Grade::Large, 9.0, Some(30.0), Some(30.0));
        missed.grade.missed_bingo = true;
        assert_eq!(player_summary(&[&missed], true).missed_bingos, 1);
    }

    #[test]
    fn a_failed_challenge_adds_its_losses_and_no_turn() {
        let mut challenge = graded(0, Grade::Medium, 5.0, Some(5.0), Some(5.0));
        challenge.challenge = true;
        let turns = [
            graded(0, Grade::Small, 2.0, Some(3.0), Some(3.0)),
            challenge,
        ];
        let mine: Vec<&GradedTurn> = turns.iter().collect();
        let summary = player_summary(&mine, true);
        assert_eq!(
            summary.win_lost,
            Some(Loss {
                total: 7.0,
                turns: 1
            })
        );
        assert!((summary.mistake_index.unwrap() - 0.7).abs() < 1e-9);
    }
}
