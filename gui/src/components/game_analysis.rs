//! The History tab's analysis: at its foot, Analyze… (whose moves it
//! grades chosen as it starts) or its progress, with links to the
//! settings; in the history's own foot, under each player's column, their
//! accuracy, marks and what their moves lost. The grades' marks are in the
//! history's cells (history.rs). While it runs, the turn it is on shows in
//! the Engine panel (game_analysis.rs).

use crate::game_analysis::{Grade, TurnGrade};
use crate::state::{AppState, Dialog, SettingsSection};
use dioxus::prelude::*;

/// A graded turn: whose move it was, and its grade.
#[derive(Clone, Debug, PartialEq)]
struct GradedTurn {
    player: usize,
    grade: TurnGrade,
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
                    player: events[at].player,
                    grade,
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
    let choices: Vec<(Option<usize>, String)> = std::iter::once((None, "Both players".to_string()))
        .chain(
            players
                .iter()
                .enumerate()
                .map(|(seat, name)| (Some(seat), name.clone())),
        )
        .collect();
    rsx! {
        div { class: "analysis-bar", role: "toolbar", "aria-label": "Game analysis",
            if let Some(progress) = review {
                if let Some((run_id, game, games)) = run {
                    button {
                        r#type: "button",
                        title: "Stop analyzing the folder's games, keeping what is done: analyzing the folder again carries on from here",
                        onclick: move |_| state.stop_folder_run(run_id),
                        "Stop folder"
                    }
                    span { class: "muted small", role: "status",
                        "Analyzing {progress.done} of {progress.total} · game {game} of {games}"
                    }
                } else {
                    button {
                        r#type: "button",
                        onclick: move |_| state.stop_review(),
                        "Stop"
                    }
                    span { class: "muted small", role: "status",
                        "Analyzing {progress.done} of {progress.total}"
                    }
                }
            } else if elsewhere {
                span { class: "muted small", role: "status", "Analyze game is running in another tab." }
                if let Some(tab) = review_tab {
                    button {
                        r#type: "button",
                        onclick: move |_| state.switch_tab(tab),
                        "Show it"
                    }
                }
            } else {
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
                        title: "Analyze each turn with no analysis kept, and grade the move played: both players' moves, or one's. {seconds} s a simulated turn (Settings ▸ Analysis)",
                        onclick: move |_| {
                            let was = *open.read();
                            open.set(!was);
                        },
                        "Analyze…"
                    }
                    if shown {
                        div {
                            class: "menu-list up",
                            role: "menu",
                            "aria-label": "Whose moves to analyze",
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
                                        if seat.is_some() { "{name}'s moves" } else { "{name}" }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if failed > 0 {
                span { class: "muted small", title: "Turns need their racks recorded", "{failed} not analyzed" }
            }
            span { class: "analysis-links",
                button {
                    class: "link-button",
                    r#type: "button",
                    "aria-haspopup": "dialog",
                    title: "Analyze time limits, how it grades endgames, RLAMC, and mistake sizes",
                    onclick: move |_| dialog.set(Some(Dialog::Settings(SettingsSection::Analyze))),
                    "Analysis settings"
                }
                button {
                    class: "link-button",
                    r#type: "button",
                    "aria-haspopup": "dialog",
                    title: "What the history shows of each move: scores, racks, upcoming moves",
                    onclick: move |_| dialog.set(Some(Dialog::Settings(SettingsSection::History))),
                    "History settings"
                }
            }
        }
    }
}

/// The history's foot, once Analyze game graded a turn of the game (or a
/// report of it did): under each player's column,
/// their accuracy (the mean win % kept a turn), how many of each mark
/// their moves have, with the mistake index when mistakes are sized, and
/// what their moves lost in all: win %, equity, and equity adjusted
/// (analyze.c's WPL, EqL and AEqL).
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
            if let Some(event) = events.get(*at) {
                if let Some(seat) = seats.get_mut(event.player) {
                    *seat = true;
                }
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
    rsx! {
        tfoot { class: "analysis-foot",
            tr {
                td { class: "turn muted small", title: "Analyze game's summary of each player's moves", "Σ" }
                // A player not analyzed has no turns here: an empty cell.
                for seat in 0..2 {
                    {
                        let mine: Vec<&GradedTurn> = turns.iter().filter(|turn| turn.player == seat).collect();
                        let summary = player_summary(&mine, sized);
                        let losses = [
                            ("W% lost", "Win % lost", summary.win_lost),
                            ("Eq lost", "Equity lost", summary.equity_lost),
                            ("Adj eq lost", "Adjusted equity lost: equity lost, or where the move kept more equity than the best but less win %, the win % lost at 2.26 points a percent", summary.adjusted_lost),
                        ];
                        rsx! {
                            td { key: "{seat}", class: "analysis-player",
                                div { class: "analysis-marks",
                                    for (grade, count) in summary.counts.iter().copied() {
                                        span { class: "analysis-count", title: "{grade.name()}: {count}",
                                            span { class: "grade-mark {grade.class()}", "{grade.icon()}" }
                                            "{count}"
                                        }
                                    }
                                    if summary.missed_bingos > 0 {
                                        span { class: "analysis-count", title: "Missed bingos: {summary.missed_bingos} turns where the best move was a bingo and no bingo was played",
                                            span { class: "missed-bingo-mark", "MB" }
                                            "{summary.missed_bingos}"
                                        }
                                    }
                                    if let Some(index) = summary.mistake_index {
                                        span { class: "muted", title: "Mistake index: 0.2 a small mistake, 0.5 a medium one, 1 a large one", "MI {index:.1}" }
                                    }
                                }
                                div { class: "analysis-losses small",
                                    for (label, about, loss) in losses {
                                        if let Some(loss) = loss {
                                            span {
                                                key: "{label}",
                                                class: "analysis-loss",
                                                title: "{about}: {loss.total:.1} in all over {loss.turns} turns, {loss.mean():.2} per turn",
                                                span { class: "muted", "{label}" }
                                                span { class: "num", "{loss.total:.1}" }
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

    /// The sum of the losses the turns have, or `None` when none has one.
    fn of(losses: impl Iterator<Item = Option<f64>>) -> Option<Loss> {
        let (total, turns) = losses
            .flatten()
            .fold((0.0, 0), |(sum, count), lost| (sum + lost, count + 1));
        (turns > 0).then_some(Loss { total, turns })
    }
}

/// What the summary says of a player's graded turns.
struct PlayerSummary {
    /// The marks their moves have, with how many of each, in the order of
    /// `Grade::ALL`.
    counts: Vec<(Grade, usize)>,
    /// With mistakes sized.
    mistake_index: Option<f64>,
    /// Turns where the best move was a bingo and they played none.
    missed_bingos: usize,
    win_lost: Option<Loss>,
    equity_lost: Option<Loss>,
    adjusted_lost: Option<Loss>,
}

fn player_summary(turns: &[&GradedTurn], sized: bool) -> PlayerSummary {
    let win_lost = Loss::of(turns.iter().map(|turn| turn.grade.win_lost));
    let counts = Grade::ALL
        .into_iter()
        .map(|grade| {
            let count = turns
                .iter()
                .filter(|turn| turn.grade.grade == grade)
                .count();
            (grade, count)
        })
        .filter(|(_, count)| *count > 0)
        .collect();
    PlayerSummary {
        counts,
        mistake_index: (sized && !turns.is_empty()).then(|| {
            turns
                .iter()
                .map(|turn| turn.grade.grade.mistake_points())
                .sum()
        }),
        missed_bingos: turns.iter().filter(|turn| turn.grade.missed_bingo).count(),
        win_lost,
        equity_lost: Loss::of(turns.iter().map(|turn| turn.grade.equity_lost)),
        adjusted_lost: Loss::of(turns.iter().map(|turn| turn.grade.adjusted_equity_lost)),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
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
        assert_eq!(
            summary.equity_lost,
            Some(Loss {
                total: 6.0,
                turns: 2
            })
        );
        let adjusted = summary.adjusted_lost.unwrap();
        assert!((adjusted.total - 10.52).abs() < 1e-9 && adjusted.turns == 2);
        assert_eq!(player_summary(&[], false).win_lost, None);
    }
}
