//! The History tab's analysis (game_analysis.rs): the bar over the moves
//! (Analyze game, its progress and whose moves), each player's accuracy
//! and marks, and under the moves the turn shown's analysis: its grade,
//! the top plays, and the way to the Engine tab or the turn's note. The
//! grades' marks are in the history's cells (history.rs), and Analyze
//! game's settings in the chips under it (settings.rs, AnalysisChips).

use crate::components::history::history_rows;
use crate::game_analysis::{Grade, TurnGrade};
use crate::state::{AnalysisKind, AppState, Choice, Tab};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::GameAction;

/// A graded turn, as the report lists it.
#[derive(Clone, Debug, PartialEq)]
struct GradedTurn {
    /// The event, and its turn number as the history numbers it.
    at: usize,
    turn: usize,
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
        let mut turn_of = vec![0; events.len()];
        for (row_idx, row) in history_rows(&events).into_iter().enumerate() {
            for index in row.into_iter().flatten() {
                turn_of[index] = row_idx + 1;
            }
        }
        (0..events.len())
            .filter_map(|at| {
                let grade = self.turn_grade(at)?;
                Some(GradedTurn {
                    at,
                    turn: turn_of[at],
                    player: events[at].player,
                    grade,
                })
            })
            .collect()
    }

    /// Writes each graded turn's grade into its note, as `[Mistake: …]`
    /// before the note's own text; a grade written before is replaced.
    fn write_grades_to_notes(mut self, turns: Vec<GradedTurn>) {
        let Some(engine) = self.engine() else { return };
        if self.engine_busy() {
            return;
        }
        self.busy.set(true);
        spawn_forever(async move {
            let mut written = 0;
            for turn in turns {
                let Some(record) = self.record.read().clone() else {
                    break;
                };
                let note = with_grade_note(record.note(turn.at), &turn.grade);
                if note == record.note(turn.at) {
                    continue;
                }
                match engine
                    .apply(
                        &record,
                        &GameAction::Note {
                            at: turn.at + 1,
                            note,
                        },
                    )
                    .await
                {
                    Ok(update) => {
                        let cursor = *self.cursor.read();
                        self.set_record(update.record, cursor);
                        written += 1;
                    }
                    Err(error) => {
                        self.report(format!("The grades weren't all written: {error}"));
                        break;
                    }
                }
            }
            self.busy.set(false);
            if written > 0 {
                self.note(format!("Wrote {written} grades into the game's notes."));
            }
        });
    }
}

/// The grades of an earlier scale, which a note may still start with.
const OLD_GRADE_NAMES: [&str; 4] = ["Best", "Strong", "Inaccuracy", "Blunder"];

/// A note with `grade` written first, as `[Mistake: 4.2% win lost; best
/// 8D RETAINS]`, in place of a grade written before.
fn with_grade_note(note: &str, grade: &TurnGrade) -> String {
    let own = match note.strip_prefix('[').and_then(|rest| rest.split_once(']')) {
        Some((written, rest))
            if Grade::ALL
                .iter()
                .map(|known| known.name())
                .chain(OLD_GRADE_NAMES)
                .any(|known| written.starts_with(known)) =>
        {
            rest.trim_start()
        }
        _ => note,
    };
    let mark = if grade.grade <= Grade::Optimal {
        format!("[{}]", grade.grade.name())
    } else {
        format!(
            "[{}: {}; best {}]",
            grade.grade.name(),
            grade.loss_text(),
            grade.best
        )
    };
    if own.is_empty() {
        mark
    } else {
        format!("{mark} {own}")
    }
}

/// The report as text: each player's summary, then every graded turn.
fn report_text(players: &[String; 2], turns: &[GradedTurn], sized: bool) -> String {
    let mut text = String::from("Game analysis\n\n");
    for (seat, name) in players.iter().enumerate() {
        let mine: Vec<&GradedTurn> = turns.iter().filter(|turn| turn.player == seat).collect();
        let summary = player_summary(&mine, sized);
        let mut parts: Vec<String> = Vec::new();
        if let Some(accuracy) = summary.accuracy {
            parts.push(format!("accuracy {accuracy:.1}%"));
        }
        parts.extend(
            summary
                .counts
                .iter()
                .map(|(grade, count)| format!("{} {count}", grade.name())),
        );
        if let Some(index) = summary.mistake_index {
            parts.push(format!("mistake index {index:.1}"));
        }
        text.push_str(&format!("{name}: {}\n", parts.join(", ")));
    }
    text.push_str("\nTurn\tPlayer\tPlayed\tGrade\tBest\tLost\n");
    for turn in turns {
        text.push_str(&format!(
            "{}\t{}\t{}\t{}\t{}\t{}\n",
            turn.turn,
            players.get(turn.player).cloned().unwrap_or_default(),
            turn.grade.played,
            turn.grade.grade.name(),
            turn.grade.best,
            turn.grade.loss_text(),
        ));
    }
    text
}

/// The report as CSV, a row a graded turn.
fn report_csv(players: &[String; 2], turns: &[GradedTurn]) -> String {
    let quote = |text: &str| format!("\"{}\"", text.replace('"', "\"\""));
    let number = |value: Option<f64>| value.map_or(String::new(), |value| format!("{value:.2}"));
    let mut csv = String::from(
        "turn,player,played,grade,best,played_win_pct,best_win_pct,win_pct_lost,equity_lost,spread_lost\n",
    );
    for turn in turns {
        let grade = &turn.grade;
        csv.push_str(&format!(
            "{},{},{},{},{},{},{},{},{},{}\n",
            turn.turn,
            quote(players.get(turn.player).map_or("", String::as_str)),
            quote(&grade.played),
            grade.grade.name(),
            quote(&grade.best),
            number(grade.played_win),
            number(grade.best_win),
            number(grade.win_lost),
            number(grade.equity_lost),
            grade
                .spread_lost
                .map_or(String::new(), |spread| spread.to_string()),
        ));
    }
    csv
}

/// The bar over the history: Analyze game (or Stop, with its progress),
/// whose moves it grades, and the report; under it, each player's
/// accuracy and marks.
#[component]
pub fn AnalysisBar() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let Some(record) = state.record.read().clone() else {
        return rsx! {};
    };
    let players = record.players.clone();
    let review = *state.review.read();
    let playing = state.session().is_some();
    let has_moves = (0..record.event_count()).any(|at| record.played_move(at).is_some());
    let busy = *state.busy.read() || *state.thinking.read();
    let player = settings.read().analysis_player;
    let seconds = settings.read().review_seconds;
    let turns = state.graded_turns();
    let failed = state.game_analysis.read().failed.len();
    rsx! {
        div { class: "analysis-bar", role: "toolbar", "aria-label": "Game analysis",
            if let Some(progress) = review {
                button {
                    r#type: "button",
                    onclick: move |_| state.stop_review(),
                    "Stop"
                }
                span { class: "muted small", role: "status",
                    "Analyzing {progress.done} of {progress.total}"
                }
            } else {
                button {
                    class: "primary",
                    r#type: "button",
                    disabled: playing || busy || !has_moves,
                    title: "Analyze each turn with no analysis kept, and grade the move played: {seconds} s a simulated turn (Settings ▸ Analysis)",
                    onclick: move |_| state.analyze_game(),
                    "Analyze game"
                }
            }
            select {
                "aria-label": "Whose moves",
                title: "Whose moves Analyze game grades",
                disabled: review.is_some(),
                onchange: move |event| settings.write().analysis_player = event.value().parse::<usize>().ok(),
                option { value: "both", selected: player.is_none(), "Both players" }
                for (seat, name) in players.iter().enumerate() {
                    option { value: "{seat}", selected: player == Some(seat), "{name}" }
                }
            }
            if failed > 0 {
                span { class: "muted small", title: "Turns need their racks recorded", "{failed} not analyzed" }
            }
            if !turns.is_empty() {
                ReportActions { players: players.clone(), turns: turns.clone() }
            }
        }
        if !turns.is_empty() {
            AnalysisSummary { players, turns }
        }
    }
}

/// Each player's accuracy (the mean win % kept a turn) and how many of
/// each mark their moves have, with the mistake index when mistakes are
/// sized.
#[component]
fn AnalysisSummary(players: [String; 2], turns: Vec<GradedTurn>) -> Element {
    let state = use_context::<AppState>();
    let sized = state.settings.read().analysis_sized;
    rsx! {
        div { class: "analysis-summary",
            for (seat, name) in players.iter().enumerate() {
                {
                    let mine: Vec<&GradedTurn> = turns.iter().filter(|turn| turn.player == seat).collect();
                    let summary = player_summary(&mine, sized);
                    rsx! {
                        span { key: "{seat}", class: "analysis-player",
                            span { class: "strong owner-text-{seat}", "{name}" }
                            if let Some(accuracy) = summary.accuracy {
                                span { title: "Accuracy: the mean win % kept a turn, 100 less the mean win % lost", " {accuracy:.1}%" }
                            }
                            for (grade, count) in summary.counts.iter().copied() {
                                span { class: "analysis-count", title: "{grade.name()}: {count}",
                                    span { class: "grade-mark {grade.class()}", "{grade.icon()}" }
                                    "{count}"
                                }
                            }
                            if let Some(index) = summary.mistake_index {
                                span { class: "muted", title: "Mistake index: 0.2 a small mistake, 0.5 a medium one, 1 a large one", " MI {index:.1}" }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// What the summary says of a player's graded turns.
struct PlayerSummary {
    accuracy: Option<f64>,
    /// The marks their moves have, with how many of each, in the order of
    /// `Grade::ALL`.
    counts: Vec<(Grade, usize)>,
    /// With mistakes sized.
    mistake_index: Option<f64>,
}

fn player_summary(turns: &[&GradedTurn], sized: bool) -> PlayerSummary {
    let (win_lost, with_win) = turns
        .iter()
        .filter_map(|turn| turn.grade.win_lost)
        .fold((0.0, 0), |(sum, count), lost| (sum + lost, count + 1));
    let counts = Grade::ALL
        .into_iter()
        .filter(|grade| grade.is_marked())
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
        accuracy: (with_win > 0).then(|| 100.0 - win_lost / with_win as f64),
        counts,
        mistake_index: (sized && !turns.is_empty()).then(|| {
            turns
                .iter()
                .map(|turn| turn.grade.grade.mistake_points())
                .sum()
        }),
    }
}

/// How many of a turn's plays the pane lists, with the one played under
/// them when it isn't one.
const TOP_PLAYS: usize = 3;

/// Under the history: the turn shown's analysis. Its grade and what it
/// lost, the top plays with the one played, and buttons to open it in the
/// Engine tab or write its grade into its note; a turn not analyzed can
/// be, on its own.
#[component]
pub fn TurnDetails() -> Element {
    let state = use_context::<AppState>();
    let cursor = *state.cursor.read();
    let Some(record) = state.record.read().clone() else {
        return rsx! {};
    };
    if record.played_move(cursor).is_none() || state.settings.read().hide_spoilers {
        return rsx! {};
    }
    let events = record.events();
    let Some(event) = events.get(cursor) else {
        return rsx! {};
    };
    let player = event.player;
    let who = record.players.get(player).cloned().unwrap_or_default();
    let turn = history_rows(&events)
        .iter()
        .position(|row| row.contains(&Some(cursor)))
        .map_or(0, |row_idx| row_idx + 1);
    let review = state.review.read().is_some();
    let running = state.game_analysis.read().running == Some(cursor);
    let any_graded = !state.graded_turns().is_empty();
    let grade = state.turn_grade(cursor);
    let analysis = state.turn_analysis(cursor);
    let (Some(grade), Some((kind, choices, played))) = (grade, analysis) else {
        // Only once the game has analysis, so a game never analyzed keeps
        // its room.
        if !any_graded && !running {
            return rsx! {};
        }
        let busy = *state.busy.read() || *state.thinking.read() || state.session().is_some();
        return rsx! {
            div { class: "turn-details",
                div { class: "turn-verdict",
                    span { class: "strong", "Turn {turn} · " span { class: "owner-text-{player}", "{who}" } }
                    if running {
                        span { class: "muted small", "Being analyzed…" }
                    } else {
                        span { class: "muted small", "Not analyzed" }
                        button {
                            r#type: "button",
                            disabled: review || busy,
                            title: "Analyze this turn as Analyze game does, and grade the move played",
                            onclick: move |_| state.analyze_turn(cursor),
                            "Analyze this turn"
                        }
                    }
                }
            }
        };
    };
    let rows = top_plays(&choices, &played);
    let endgame = kind == AnalysisKind::Endgame;
    let editable = state.session().is_none() && !review && !*state.busy.read();
    let loss = if grade.grade.is_error() {
        grade.loss_text()
    } else {
        String::new()
    };
    let for_note = grade.clone();
    rsx! {
        div { class: "turn-details",
            div { class: "turn-verdict",
                span { class: "strong", "Turn {turn} · " span { class: "owner-text-{player}", "{who}" } }
                span { class: "grade-mark {grade.grade.class()}", "{grade.grade.icon()}" }
                span { class: "strong", title: "{grade.summary()}", "{grade.grade.name()}" }
                span { class: "muted small grow turn-loss", "{loss}" }
            }
            table { class: "choices turn-plays",
                thead {
                    tr {
                        th { "Play" }
                        th { class: "num", "Score" }
                        th { class: "num", if endgame { "Spread" } else { "Win" } }
                        th { class: "num", "Lost" }
                    }
                }
                tbody {
                    for row in rows {
                        tr { key: "{row.text}",
                            class: if row.played { "played" } else { "" },
                            td { class: "mono",
                                "{row.text}"
                                if row.played {
                                    span { class: "muted small", " played" }
                                }
                            }
                            td { class: "num", "{row.score}" }
                            td { class: "num", "{row.value}" }
                            td { class: "num muted", "{row.lost}" }
                        }
                    }
                }
            }
            div { class: "actions turn-actions",
                button {
                    r#type: "button",
                    title: "Show this turn's analysis in the Engine tab",
                    onclick: move |_| {
                        state.navigate(cursor);
                        if !state.has_results() {
                            state.restore_saved();
                        }
                        state.select_tab(Tab::Engine);
                        state.open_tab(EngineTab::of(kind));
                    },
                    "Open in Engine"
                }
                button {
                    r#type: "button",
                    disabled: !editable,
                    title: "Write the grade at the start of the turn's note, as [Medium mistake: …], so the GCG keeps it",
                    onclick: move |_| {
                        state.write_grades_to_notes(vec![GradedTurn { at: cursor, turn, player, grade: for_note.clone() }]);
                    },
                    "Write to note"
                }
            }
        }
    }
}

/// A play as the turn's pane lists it.
#[derive(Clone, Debug, PartialEq)]
struct PlayRow {
    text: String,
    score: i32,
    /// Its win % or, for an endgame, its spread.
    value: String,
    /// What it lost against the best, empty for the best.
    lost: String,
    played: bool,
}

/// The top plays of a turn's analysis, and the one `played` after them
/// when it isn't one.
fn top_plays(choices: &[Choice], played: &magpie_client::types::MoveKey) -> Vec<PlayRow> {
    let ranked: Vec<&Choice> = choices
        .iter()
        .filter(|choice| choice.rank.is_some())
        .collect();
    let Some(best) = ranked.first() else {
        return Vec::new();
    };
    let row = |choice: &Choice| {
        let (value, lost) = match (&choice.endgame, &best.endgame, choice.win_pct, best.win_pct) {
            (Some(line), Some(best_line), _, _) => {
                let lost = best_line.value - line.value;
                (
                    format!("{:+}", line.value),
                    if lost > 0 {
                        lost.to_string()
                    } else {
                        String::new()
                    },
                )
            }
            (_, _, Some(win), Some(best_win)) => {
                let lost = best_win - win;
                (
                    format!("{win:.1}%"),
                    if lost >= 0.05 {
                        format!("{lost:.1}")
                    } else {
                        String::new()
                    },
                )
            }
            _ => (String::new(), String::new()),
        };
        PlayRow {
            text: choice.mv.text.clone(),
            score: choice.mv.score,
            value,
            lost,
            played: &choice.mv.key() == played,
        }
    };
    let mut rows: Vec<PlayRow> = ranked
        .iter()
        .take(TOP_PLAYS)
        .map(|choice| row(choice))
        .collect();
    if !rows.iter().any(|row| row.played) {
        if let Some(mine) = choices.iter().find(|choice| &choice.mv.key() == played) {
            rows.push(row(mine));
        }
    }
    rows
}

/// Copy the report, save it as CSV, or write the grades into the notes.
#[component]
fn ReportActions(players: [String; 2], turns: Vec<GradedTurn>) -> Element {
    let state = use_context::<AppState>();
    let text = report_text(&players, &turns, state.settings.read().analysis_sized);
    let csv = report_csv(&players, &turns);
    let name = crate::share::gcg_file_name(&players, crate::platform::now_ms())
        .replace(".gcg", "-analysis");
    let editable = state.session().is_none() && state.review.read().is_none();
    rsx! {
        span { class: "analysis-report",
            button {
                class: "quiet",
                r#type: "button",
                title: "Copy the report: each player's marks, and every graded turn",
                onclick: move |_| {
                    let text = text.clone();
                    async move {
                        if crate::platform::copy_text(text).await {
                            state.note("Copied the analysis.");
                        } else {
                            state.report("Couldn't copy the analysis.");
                        }
                    }
                },
                "Copy"
            }
            button {
                class: "quiet",
                r#type: "button",
                title: "Save the graded turns as a CSV file",
                onclick: move |_| {
                    let csv = csv.clone();
                    let name = format!("{name}.csv");
                    async move {
                        match crate::platform::save_text_file(&name, "csv", csv).await {
                            Ok(Some(_)) => state.note("Saved the analysis."),
                            Ok(None) => {}
                            Err(error) => state.report(error),
                        }
                    }
                },
                "CSV…"
            }
            button {
                class: "quiet",
                r#type: "button",
                disabled: !editable,
                title: "Write each turn's grade at the start of its note, as [Medium mistake: …], so the GCG keeps them",
                onclick: move |_| state.write_grades_to_notes(turns.clone()),
                "To notes"
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::state::AnalysisKind;

    fn graded(grade: Grade) -> TurnGrade {
        TurnGrade {
            grade,
            kind: AnalysisKind::Sim,
            played: "8D RETAIN".into(),
            best: "8D RETAINS".into(),
            played_win: Some(50.0),
            best_win: Some(54.2),
            win_lost: Some(4.2),
            equity_lost: Some(6.0),
            spread_lost: None,
            plain_gap: None,
        }
    }

    #[test]
    fn a_grade_goes_first_in_the_note_and_replaces_one_written_before() {
        let mistake = graded(Grade::Medium);
        let first = with_grade_note("nice", &mistake);
        assert_eq!(
            first,
            "[Medium mistake: 4.2% win, 6.0 equity lost; best 8D RETAINS] nice"
        );
        assert_eq!(with_grade_note(&first, &mistake), first);
        assert_eq!(
            with_grade_note(&first, &graded(Grade::Optimal)),
            "[Optimal] nice"
        );
        assert_eq!(
            with_grade_note("[aside] nice", &graded(Grade::Optimal)),
            "[Optimal] [aside] nice"
        );
    }
}
