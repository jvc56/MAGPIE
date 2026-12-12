//! The Analysis tab: the game's analysis (game_analysis.rs). Analyze game,
//! each player's grades and what they lost, the first player's win chance
//! over the game, and every graded turn, filtered by player and grade.
//! Choosing a turn goes to it.

use crate::components::history::history_rows;
use crate::game_analysis::{Grade, TurnGrade};
use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::GameAction;

/// A graded turn, as the tab lists it.
#[derive(Clone, Debug, PartialEq)]
struct GradedTurn {
    /// The event, and its turn number as the history numbers it.
    at: usize,
    turn: usize,
    player: usize,
    grade: TurnGrade,
}

/// Which turns the list shows, by grade.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum GradeFilter {
    All,
    Errors,
    Mistakes,
    Blunders,
}

impl GradeFilter {
    const ALL: [(GradeFilter, &'static str, &'static str); 4] = [
        (GradeFilter::All, "all", "Every turn"),
        (GradeFilter::Errors, "errors", "Inaccuracies and worse"),
        (GradeFilter::Mistakes, "mistakes", "Mistakes and worse"),
        (GradeFilter::Blunders, "blunders", "Blunders"),
    ];

    fn keeps(self, grade: Grade) -> bool {
        match self {
            GradeFilter::All => true,
            GradeFilter::Errors => grade >= Grade::Inaccuracy,
            GradeFilter::Mistakes => grade >= Grade::Mistake,
            GradeFilter::Blunders => grade == Grade::Blunder,
        }
    }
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

/// A note with `grade` written first, as `[Mistake: 4.2% win lost; best
/// 8D RETAINS]`, in place of a grade written before.
fn with_grade_note(note: &str, grade: &TurnGrade) -> String {
    let own = match note.strip_prefix('[').and_then(|rest| rest.split_once(']')) {
        Some((written, rest))
            if Grade::ALL
                .iter()
                .any(|known| written.starts_with(known.name())) =>
        {
            rest.trim_start()
        }
        _ => note,
    };
    let mark = if grade.grade <= Grade::Best {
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
fn report_text(players: &[String; 2], turns: &[GradedTurn]) -> String {
    let mut text = String::from("Game analysis\n\n");
    for (seat, name) in players.iter().enumerate() {
        let mine: Vec<&GradedTurn> = turns.iter().filter(|turn| turn.player == seat).collect();
        let counts: Vec<String> = Grade::ALL
            .iter()
            .map(|grade| {
                let count = mine
                    .iter()
                    .filter(|turn| turn.grade.grade == *grade)
                    .count();
                format!("{} {count}", grade.name())
            })
            .collect();
        text.push_str(&format!("{name}: {}\n", counts.join(", ")));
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

#[component]
pub fn GameAnalysisPanel() -> Element {
    let state = use_context::<AppState>();
    let mut player_filter = use_signal(|| None::<usize>);
    let mut grade_filter = use_signal(|| GradeFilter::All);
    let Some(record) = state.record.read().clone() else {
        return rsx! { div { class: "empty", "No game." } };
    };
    let players = record.players.clone();
    let review = *state.review.read();
    let playing = state.session().is_some();
    let has_moves = (0..record.event_count()).any(|at| record.played_move(at).is_some());
    let busy = *state.busy.read() || *state.thinking.read();
    let seconds = state.settings.read().review_seconds;
    let turns = state.graded_turns();
    let cursor = *state.cursor.read();
    let shown: Vec<GradedTurn> = turns
        .iter()
        .filter(|turn| player_filter.read().is_none_or(|seat| seat == turn.player))
        .filter(|turn| grade_filter.read().keeps(turn.grade.grade))
        .cloned()
        .collect();
    let failed = state.game_analysis.read().failed.len();
    rsx! {
        div { class: "game-analysis",
            div { class: "game-analysis-bar",
                if let Some(progress) = review {
                    button {
                        class: "grid-button",
                        r#type: "button",
                        onclick: move |_| state.stop_review(),
                        "Stop"
                    }
                    span { class: "muted small", role: "status",
                        "Analyzing: {progress.done} of {progress.total} turns"
                    }
                } else {
                    button {
                        class: "primary",
                        r#type: "button",
                        disabled: playing || busy || !has_moves,
                        title: "Analyze each turn that has no analysis kept, and grade the move played: {seconds} s a sim (Settings ▸ Analyze game)",
                        onclick: move |_| state.analyze_game(),
                        "Analyze game"
                    }
                    span { class: "muted small", "{seconds} s a turn" }
                }
                if failed > 0 {
                    span { class: "muted small", "· {failed} turns couldn't be analyzed" }
                }
            }
            if turns.is_empty() {
                p { class: "muted small game-analysis-empty",
                    if review.is_some() {
                        "Each turn's grade shows here and in the history as it is analyzed."
                    } else {
                        "Analyze game grades each move against the best one: brilliant, best, strong, inaccuracy, mistake or blunder. Turns need their racks recorded."
                    }
                }
            } else {
                PlayerSummary { players: players.clone(), turns: turns.clone() }
                WinChart { players: players.clone(), turns: turns.clone(), cursor }
                div { class: "game-analysis-filters",
                    label {
                        span { class: "muted small", "Player" }
                        select {
                            onchange: move |event| {
                                player_filter.set(event.value().parse::<usize>().ok());
                            },
                            option { value: "all", selected: player_filter.read().is_none(), "Both" }
                            for (seat, name) in players.iter().enumerate() {
                                option { value: "{seat}", selected: *player_filter.read() == Some(seat), "{name}" }
                            }
                        }
                    }
                    label {
                        span { class: "muted small", "Show" }
                        select {
                            onchange: move |event| {
                                if let Some((filter, _, _)) = GradeFilter::ALL.iter().find(|(_, value, _)| *value == event.value()) {
                                    grade_filter.set(*filter);
                                }
                            },
                            for (filter, value, text) in GradeFilter::ALL {
                                option { value: value, selected: *grade_filter.read() == filter, "{text}" }
                            }
                        }
                    }
                }
                div { class: "table-scroll",
                    table { class: "choices graded-turns",
                        thead {
                            tr {
                                th { class: "num", "#" }
                                th { "Player" }
                                th { "Played" }
                                th { "Grade" }
                                th { "Best" }
                                th { class: "num", "Lost" }
                            }
                        }
                        tbody {
                            for turn in shown.iter().cloned() {
                                tr {
                                    key: "{turn.at}",
                                    class: if turn.at == cursor { "shown" } else { "" },
                                    tabindex: "0",
                                    title: "{turn.grade.summary()}",
                                    onclick: move |_| state.navigate(turn.at),
                                    onkeydown: move |event| {
                                        if crate::components::activates(&event) {
                                            event.prevent_default();
                                            state.navigate(turn.at);
                                        }
                                    },
                                    td { class: "num muted", "{turn.turn}" }
                                    td { class: "owner-text-{turn.player}", "{players.get(turn.player).cloned().unwrap_or_default()}" }
                                    td { class: "mono", "{turn.grade.played}" }
                                    td {
                                        span { class: "grade-mark {turn.grade.grade.class()}", "{turn.grade.grade.icon()}" }
                                        " {turn.grade.grade.name()}"
                                    }
                                    td { class: "mono muted",
                                        if turn.grade.grade > Grade::Best { "{turn.grade.best}" }
                                    }
                                    td { class: "num muted", "{turn.grade.loss_text()}" }
                                }
                            }
                        }
                    }
                }
                ReportActions { players: players.clone(), turns: turns.clone() }
            }
        }
    }
}

/// Each player's grades, what they lost, and their accuracy: the mean win %
/// kept a turn.
#[component]
fn PlayerSummary(players: [String; 2], turns: Vec<GradedTurn>) -> Element {
    rsx! {
        table { class: "choices grade-summary",
            thead {
                tr {
                    th { "Player" }
                    for grade in Grade::ALL {
                        th { class: "num", title: "{grade.name()}",
                            span { class: "grade-mark {grade.class()}", "{grade.icon()}" }
                        }
                    }
                    th { class: "num", title: "Win % lost over the game", "Win lost" }
                    th { class: "num", title: "Equity lost over the game, in points", "Eq lost" }
                    th { class: "num", title: "The mean win % kept a turn: 100 less the mean win % lost", "Accuracy" }
                }
            }
            tbody {
                for (seat, name) in players.iter().enumerate() {
                    {
                        let mine: Vec<&GradedTurn> = turns.iter().filter(|turn| turn.player == seat).collect();
                        // Summed from 0.0: an empty f64 sum is -0.0.
                        let win_lost = mine.iter().filter_map(|turn| turn.grade.win_lost).fold(0.0, |sum, lost| sum + lost);
                        let equity_lost = mine.iter().filter_map(|turn| turn.grade.equity_lost).fold(0.0, |sum, lost| sum + lost);
                        let with_win = mine.iter().filter(|turn| turn.grade.win_lost.is_some()).count();
                        let none = mine.is_empty();
                        let win_text = if none { "—".to_string() } else { format!("{win_lost:.1}%") };
                        let equity_text = if none { "—".to_string() } else { format!("{equity_lost:.1}") };
                        let accuracy = if with_win > 0 { format!("{:.1}", 100.0 - win_lost / with_win as f64) } else { "—".to_string() };
                        rsx! {
                            tr { key: "{seat}",
                                td { class: "owner-text-{seat}", "{name}" }
                                for grade in Grade::ALL {
                                    td { class: "num",
                                        "{mine.iter().filter(|turn| turn.grade.grade == grade).count()}"
                                    }
                                }
                                td { class: "num", "{win_text}" }
                                td { class: "num", "{equity_text}" }
                                td { class: "num strong", "{accuracy}" }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// The first player's win chance after each graded turn, as a line;
/// choosing a point goes to its turn.
#[component]
fn WinChart(players: [String; 2], turns: Vec<GradedTurn>, cursor: usize) -> Element {
    let state = use_context::<AppState>();
    // The win chance of the move played, for the first player.
    let points: Vec<(usize, f64, Grade)> = turns
        .iter()
        .filter_map(|turn| {
            let win = turn.grade.played_win?;
            Some((
                turn.at,
                if turn.player == 0 { win } else { 100.0 - win },
                turn.grade.grade,
            ))
        })
        .collect();
    if points.len() < 2 {
        return rsx! {};
    }
    const WIDTH: f64 = 320.0;
    const HEIGHT: f64 = 90.0;
    let last = points.len() - 1;
    let place = |index: usize, win: f64| {
        (
            6.0 + (WIDTH - 12.0) * index as f64 / last as f64,
            6.0 + (HEIGHT - 12.0) * (100.0 - win) / 100.0,
        )
    };
    let path: String = points
        .iter()
        .enumerate()
        .map(|(index, (_, win, _))| {
            let (x, y) = place(index, *win);
            format!("{}{x:.1},{y:.1}", if index == 0 { "M" } else { "L" })
        })
        .collect::<Vec<_>>()
        .join(" ");
    let middle = place(0, 50.0).1;
    rsx! {
        figure { class: "win-chart",
            figcaption { class: "muted small", "{players[0]}'s win chance after each move" }
            svg {
                view_box: "0 0 {WIDTH} {HEIGHT}",
                role: "img",
                "aria-label": "{players[0]}'s win chance over the game",
                line { class: "win-chart-mid", x1: "0", x2: "{WIDTH}", y1: "{middle}", y2: "{middle}" }
                path { class: "win-chart-line", d: "{path}" }
                for (index, (at, win, grade)) in points.iter().copied().enumerate() {
                    {
                        let (x, y) = place(index, win);
                        let radius = if grade.is_error() || at == cursor { 3.5 } else { 2.2 };
                        rsx! {
                            circle {
                                key: "{at}",
                                class: if at == cursor { "win-point {grade.class()} shown" } else { "win-point {grade.class()}" },
                                cx: "{x:.1}",
                                cy: "{y:.1}",
                                r: "{radius}",
                                onclick: move |_| state.navigate(at),
                                title { "{grade.name()}: {win:.1}%" }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// Copy the report, save it as CSV, or write the grades into the notes.
#[component]
fn ReportActions(players: [String; 2], turns: Vec<GradedTurn>) -> Element {
    let state = use_context::<AppState>();
    let text = report_text(&players, &turns);
    let csv = report_csv(&players, &turns);
    let name = crate::share::gcg_file_name(&players, crate::platform::now_ms())
        .replace(".gcg", "-analysis");
    let editable = state.session().is_none() && state.review.read().is_none();
    rsx! {
        div { class: "actions game-analysis-actions",
            button {
                r#type: "button",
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
                "Copy report"
            }
            button {
                r#type: "button",
                onclick: move |_| {
                    let csv = csv.clone();
                    let name = format!("{name}.csv");
                    async move {
                        match crate::platform::save_text_file(&name, "csv", csv).await {
                            Ok(true) => state.note("Saved the analysis."),
                            Ok(false) => {}
                            Err(error) => state.report(error),
                        }
                    }
                },
                "Save CSV…"
            }
            button {
                r#type: "button",
                disabled: !editable,
                title: "Write each turn's grade at the start of its note, as [Mistake: …], so the GCG keeps them",
                onclick: move |_| state.write_grades_to_notes(turns.clone()),
                "Write grades to notes"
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
        }
    }

    #[test]
    fn a_grade_goes_first_in_the_note_and_replaces_one_written_before() {
        let mistake = graded(Grade::Mistake);
        let first = with_grade_note("nice", &mistake);
        assert_eq!(
            first,
            "[Mistake: 4.2% win, 6.0 equity lost; best 8D RETAINS] nice"
        );
        assert_eq!(with_grade_note(&first, &mistake), first);
        assert_eq!(with_grade_note(&first, &graded(Grade::Best)), "[Best] nice");
        assert_eq!(
            with_grade_note("[aside] nice", &graded(Grade::Best)),
            "[Best] [aside] nice"
        );
    }
}
