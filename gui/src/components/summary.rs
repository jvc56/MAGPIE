//! A folder run's Summary tab (folder_run.rs), shown in place of the panels
//! (S1): the players' totals with their accuracy game by game, a row per
//! game, the biggest mistakes, and the whole as text or CSV to copy. Names
//! are as the games write them (S2).

use crate::folder_run::{FolderRun, RunGameState};
use crate::game_tabs::TabKind;
use crate::notation::Notation;
use crate::report::{AnalysisReport, ReportTurn};
use crate::state::AppState;
use dioxus::prelude::*;

/// How many of the run's biggest mistakes the summary lists.
const BIGGEST_MISTAKES: usize = 12;

/// One player's part of one game.
#[derive(Clone, Debug, PartialEq)]
pub(crate) struct PlayerGame {
    pub game: usize,
    /// Their seat in the game.
    pub seat: usize,
    pub name: String,
    pub turns: usize,
    pub wpl: f64,
    pub eql: f64,
    pub aeql: f64,
    pub small: usize,
    pub medium: usize,
    pub large: usize,
    pub mi: f64,
    pub missed_bingos: usize,
}

/// A player's totals over the run.
#[derive(Clone, Debug, PartialEq)]
struct PlayerTotals {
    name: String,
    games: Vec<PlayerGame>,
}

impl PlayerTotals {
    fn sum(&self, part: impl Fn(&PlayerGame) -> f64) -> f64 {
        self.games.iter().map(part).sum()
    }

    fn turns(&self) -> usize {
        self.games.iter().map(|game| game.turns).sum()
    }

    fn per_turn(&self, part: impl Fn(&PlayerGame) -> f64) -> f64 {
        match self.turns() {
            0 => 0.0,
            turns => self.sum(part) / turns as f64,
        }
    }

    fn per_game(&self, part: impl Fn(&PlayerGame) -> f64) -> f64 {
        self.sum(part) / self.games.len().max(1) as f64
    }
}

/// Each analyzed player's part of game `game`, from its report.
pub(crate) fn player_games(
    game: usize,
    players: &[String; 2],
    report: &AnalysisReport,
) -> Vec<PlayerGame> {
    report
        .totals
        .iter()
        .filter(|totals| totals.player < 2)
        .map(|totals| {
            let turns: Vec<&ReportTurn> = report
                .turns
                .iter()
                .filter(|turn| turn.player == totals.player)
                .collect();
            let name = if players[totals.player].is_empty() {
                report.players[totals.player].clone()
            } else {
                players[totals.player].clone()
            };
            PlayerGame {
                game,
                seat: totals.player,
                name,
                turns: totals.turns,
                wpl: totals.wpl,
                eql: totals.eql,
                aeql: totals.aeql,
                small: totals.small,
                medium: totals.medium,
                large: totals.large,
                mi: totals.mi,
                // Counted from the turns: a report the engine wrote
                // has no count of its own.
                missed_bingos: turns.iter().filter(|turn| turn.is_missed_bingo()).count(),
            }
        })
        .collect()
}

/// The win % a game of a run lost: `player`'s, or both players'
/// analyzed together. None until it has a report.
pub(crate) fn game_win_lost(
    game: &crate::folder_run::RunGame,
    player: Option<&str>,
) -> Option<f64> {
    let report = game.report.as_ref()?;
    let parts: Vec<PlayerGame> = player_games(0, &game.players, report)
        .into_iter()
        .filter(|part| player.is_none_or(|name| part.name == name))
        .collect();
    (!parts.is_empty()).then(|| parts.iter().map(|part| part.wpl).sum())
}

/// The run's players' totals, most games first; only the run's players
/// when it was asked for some.
fn players_totals(run: &FolderRun) -> Vec<PlayerTotals> {
    let mut players: Vec<PlayerTotals> = Vec::new();
    for (index, game) in run.games.iter().enumerate() {
        let Some(report) = &game.report else { continue };
        for part in player_games(index, &game.players, report) {
            if !run.analyzes(&part.name) {
                continue;
            }
            match players.iter_mut().find(|each| each.name == part.name) {
                Some(each) => each.games.push(part),
                None => players.push(PlayerTotals {
                    name: part.name.clone(),
                    games: vec![part],
                }),
            }
        }
    }
    players.sort_by(|first, second| {
        second
            .games
            .len()
            .cmp(&first.games.len())
            .then(first.name.cmp(&second.name))
    });
    players
}

/// A mistake of the run's: its game, and the turn.
#[derive(Clone, Debug, PartialEq)]
struct Mistake {
    game: usize,
    name: String,
    turn: ReportTurn,
}

/// The run's biggest mistakes, by equity lost, then win % lost, as the
/// report's list has them at first.
fn biggest_mistakes(run: &FolderRun) -> Vec<Mistake> {
    let mut mistakes = run_turns(run, |turn| {
        matches!(
            turn.grade.as_str(),
            "small" | "medium" | "large" | "mistake"
        )
    });
    mistakes.truncate(BIGGEST_MISTAKES);
    mistakes
}

/// The run's missed bingos, every one, by equity lost, then win % lost.
fn missed_bingos(run: &FolderRun) -> Vec<Mistake> {
    run_turns(run, ReportTurn::is_missed_bingo)
}

/// The turns `keep` takes of the players the run analyzes, by equity lost,
/// then win % lost.
fn run_turns(run: &FolderRun, keep: impl Fn(&ReportTurn) -> bool) -> Vec<Mistake> {
    let keep = &keep;
    let mut mistakes: Vec<Mistake> = run
        .games
        .iter()
        .enumerate()
        .filter_map(|(index, game)| Some((index, game, game.report.as_ref()?)))
        .flat_map(|(index, game, report)| {
            report
                .turns
                .iter()
                .filter(move |turn| keep(turn))
                .map(move |turn| Mistake {
                    game: index,
                    name: game.players[turn.player.min(1)].clone(),
                    turn: turn.clone(),
                })
        })
        .filter(|mistake| run.analyzes(&mistake.name))
        .collect();
    mistakes.sort_by(|first, second| {
        second
            .turn
            .aeql
            .total_cmp(&first.turn.aeql)
            .then(second.turn.wpl.total_cmp(&first.turn.wpl))
    });
    mistakes
}

/// A game's state, as its row says it.
pub(crate) fn state_text(state: &RunGameState) -> String {
    match state {
        RunGameState::Waiting => tr!("Waiting").into(),
        RunGameState::Running => tr!("Analyzing…").into(),
        RunGameState::Done => tr!("Analyzed").into(),
        RunGameState::Reused => tr!("Analyzed before").into(),
        RunGameState::Skipped => tr!("Not playing").into(),
        RunGameState::Failed(error) => tr!("Failed: {error}", error),
    }
}

/// Text in columns, a row per line: each column as wide as its widest
/// cell, or `widths`' least, two spaces apart; a column set right when
/// `right` says. The last column isn't padded.
fn columns_text(rows: &[Vec<String>], widths: &[usize], right: &[bool]) -> String {
    let widths: Vec<usize> = widths
        .iter()
        .enumerate()
        .map(|(column, least)| {
            rows.iter()
                .filter_map(|row| row.get(column))
                .map(|cell| cell.chars().count())
                .fold(*least, usize::max)
        })
        .collect();
    let mut text = String::new();
    for row in rows {
        let last = row.len().saturating_sub(1);
        let cells: Vec<String> = row
            .iter()
            .enumerate()
            .map(|(column, cell)| {
                let width = widths.get(column).copied().unwrap_or(0);
                if right.get(column).copied().unwrap_or(false) {
                    format!("{cell:>width$}")
                } else if column == last {
                    cell.clone()
                } else {
                    format!("{cell:<width$}")
                }
            })
            .collect();
        text.push_str(&cells.join("  "));
        text.push('\n');
    }
    text
}

/// The summary as plain text, columns aligned with spaces; each game's
/// moves in the notation `notation_for` gives its lexicon.
fn summary_text(run: &FolderRun, notation_for: &dyn Fn(&str) -> Notation) -> String {
    let notation_of = |mistake: &Mistake| {
        run.games[mistake.game]
            .report
            .as_ref()
            .map(|report| notation_for(&report.lexicon))
            .unwrap_or_default()
    };
    let mut text = tr!("Analysis of {folder}", folder = run.folder);
    text.push('\n');
    if let Some(seconds) = run.seconds {
        text.push_str(&tr!(
            "Took {time}",
            time = crate::folder_run::duration_text(seconds)
        ));
        text.push('\n');
    }
    text.push('\n');
    let decimal = crate::i18n::decimal;
    let count = |value: usize| crate::i18n::count(value as u64);
    let mut rows = vec![vec![
        trc!("column heading", "Player").to_string(),
        trc!("column heading", "Games").to_string(),
        trc!("column heading", "Turns").to_string(),
        // i18n: Win % lost a turn.
        trc!("column heading", "W% lost/turn").to_string(),
        // i18n: Equity lost a turn.
        trc!("column heading", "Eq lost/turn").to_string(),
        // i18n: Win % lost a game.
        trc!("column heading", "W% lost/game").to_string(),
        // i18n: Equity lost a game.
        trc!("column heading", "Eq lost/game").to_string(),
        // i18n: The mistakes counted by size: inaccuracies, mistakes and blunders.
        trc!("column heading", "Mistakes (I/M/B)").to_string(),
        trc!("column heading", "Missed bingos").to_string(),
    ]];
    for player in players_totals(run) {
        let total = |part: fn(&PlayerGame) -> usize| player.games.iter().map(part).sum::<usize>();
        rows.push(vec![
            player.name.clone(),
            count(player.games.len()),
            count(player.turns()),
            decimal(player.per_turn(|game| game.wpl), 2),
            decimal(player.per_turn(|game| game.eql), 2),
            decimal(player.per_game(|game| game.wpl), 2),
            decimal(player.per_game(|game| game.eql), 2),
            format!(
                "{}/{}/{}",
                count(total(|game| game.small)),
                count(total(|game| game.medium)),
                count(total(|game| game.large))
            ),
            count(total(|game| game.missed_bingos)),
        ]);
    }
    text.push_str(&columns_text(
        &rows,
        &[20, 5, 5, 12, 12, 12, 12, 16, 0],
        &[false, true, true, true, true, true, true, false, false],
    ));
    text.push('\n');
    text.push_str(tr!("Games"));
    text.push('\n');
    for (index, game) in run.games.iter().enumerate() {
        let parts = game
            .report
            .as_ref()
            .map(|report| player_games(index, &game.players, report))
            .unwrap_or_default();
        let detail: Vec<String> = parts
            .iter()
            .map(|part| {
                tr!(
                    "{player} {percent} win lost",
                    player = part.name,
                    percent = crate::i18n::percent(&format!("{:.2}", part.wpl))
                )
            })
            .collect();
        let took = game
            .seconds
            .map(|seconds| format!(" ({})", crate::folder_run::duration_text(seconds)))
            .unwrap_or_default();
        text.push_str(&format!(
            "{}  {}{took}  {}\n",
            game.name,
            state_text(&game.state),
            detail.join("; ")
        ));
    }
    let mistakes = biggest_mistakes(run);
    if !mistakes.is_empty() {
        text.push('\n');
        text.push_str(tr!("Biggest mistakes"));
        text.push('\n');
        for mistake in mistakes {
            // i18n: A mistake of the run's: its game's file, the turn, who played what, and the best play.
            text.push_str(&tr!(
                "{game} turn {turn}: {player} played {played}, best {best} ({equity} equity, {percent} win lost)",
                game = run.games[mistake.game].name,
                turn = mistake.turn.turn,
                player = mistake.name,
                played = notation_of(&mistake).move_text(&mistake.turn.played.text),
                best = notation_of(&mistake).move_text(&mistake.turn.best.text),
                equity = decimal(mistake.turn.aeql, 1),
                percent = crate::i18n::percent(&format!("{:.2}", mistake.turn.wpl))
            ));
            text.push('\n');
        }
    }
    let missed = missed_bingos(run);
    if !missed.is_empty() {
        text.push('\n');
        text.push_str(tr!("Missed bingos"));
        text.push('\n');
        for mistake in missed {
            // i18n: A missed bingo: its game's file, the turn, who played what, and the bingo missed.
            text.push_str(&tr!(
                "{game} turn {turn}: {player} played {played}, missed {best} ({equity} equity, {percent} win lost)",
                game = run.games[mistake.game].name,
                turn = mistake.turn.turn,
                player = mistake.name,
                played = notation_of(&mistake).move_text(&mistake.turn.played.text),
                best = notation_of(&mistake).move_text(&mistake.turn.best.text),
                equity = decimal(mistake.turn.aeql, 1),
                percent = crate::i18n::percent(&format!("{:.2}", mistake.turn.wpl))
            ));
            text.push('\n');
        }
    }
    text
}

/// A CSV field, quoted when it holds a comma, a quote or a line break.
fn csv_field(field: &str) -> String {
    if field.contains([',', '"', '\n']) {
        format!("\"{}\"", field.replace('"', "\"\""))
    } else {
        field.to_string()
    }
}

/// The summary as CSV: a row for each player of each game.
fn summary_csv(run: &FolderRun) -> String {
    let mut csv = String::from(
        "game,player,turns,win_pct_lost,equity_lost,adjusted_equity_lost,small,medium,large,mistake_index,missed_bingos\n",
    );
    for (index, game) in run.games.iter().enumerate() {
        let Some(report) = &game.report else { continue };
        for part in player_games(index, &game.players, report) {
            if !run.analyzes(&part.name) {
                continue;
            }
            csv.push_str(&format!(
                "{},{},{},{:.2},{:.2},{:.2},{},{},{},{:.2},{}\n",
                csv_field(&game.name),
                csv_field(&part.name),
                part.turns,
                part.wpl,
                part.eql,
                part.aeql,
                part.small,
                part.medium,
                part.large,
                part.mi,
                part.missed_bingos,
            ));
        }
    }
    csv
}

/// The run of the Summary tab shown, if one is.
pub fn shown_run(state: &AppState) -> Option<crate::game_tabs::RunId> {
    let tabs = state.game_tabs.read();
    match tabs.get(tabs.shown).map(|tab| &tab.kind) {
        Some(TabKind::Summary(run)) => Some(*run),
        _ => None,
    }
}

/// The Summary tab shown, over the panels: one player's report (the one
/// the run analyzed, or the one picked of those it analyzed).
#[component]
pub fn SummaryView() -> Element {
    let state = use_context::<AppState>();
    let mut picked = use_signal(|| None::<String>);
    let copied = use_signal(|| None::<&'static str>);
    let Some(run_id) = shown_run(&state) else {
        return rsx! {};
    };
    let Some(run) = state
        .folder_runs
        .read()
        .iter()
        .find(|each| each.id == run_id)
        .cloned()
    else {
        return rsx! {
            main { class: "summary-view",
                p { class: "muted", {tr!("This folder's run is over: analyze the folder again to see its summary.")} }
            }
        };
    };
    let folder = crate::folder_run::file_name(&run.folder);
    let total = run.games.len();
    let finished = run.finished();
    let review = *state.review.read();
    let current = run
        .games
        .iter()
        .position(|game| game.state == RunGameState::Running);
    let status = if run.running && !run.stopped {
        match (current, review) {
            // i18n: {name} is the game's file name.
            (Some(index), Some(progress)) => tr!(
                "Analyzing game {game} of {total}, {name}: turn {turn} of {turns}",
                game = index + 1,
                total,
                name = run.games[index].name,
                turn = (progress.done + 1).min(progress.total),
                turns = progress.total
            ),
            (Some(index), None) => tr!(
                "Opening game {game} of {total}, {name}",
                game = index + 1,
                total,
                name = run.games[index].name
            ),
            _ => trn!(
                "{finished} of {n} game done",
                "{finished} of {n} games done",
                total,
                finished
            ),
        }
    } else if finished < total {
        trn!(
            "Stopped after {finished} of {n} game. Analyze the folder again to continue.",
            "Stopped after {finished} of {n} games. Analyze the folder again to continue.",
            total,
            finished
        )
    } else {
        match run.seconds {
            Some(seconds) => trn!(
                "All {n} game done in {time}.",
                "All {n} games done in {time}.",
                total,
                time = crate::folder_run::duration_text(seconds)
            ),
            // One game's summary, from the history's Full analysis.
            None if total == 1 => String::new(),
            None => trn!("All {n} game done.", "All {n} games done.", total),
        }
    };
    // One player at a time: the run's one, or the one picked (most games
    // first) of the players it analyzed.
    let names: Vec<String> = players_totals(&run)
        .into_iter()
        .map(|player| player.name)
        .collect();
    let player = run.only_player().or_else(|| {
        picked
            .read()
            .clone()
            .filter(|name| names.contains(name))
            .or_else(|| names.first().cloned())
    });
    let mut scoped = run.clone();
    if let Some(player) = &player {
        scoped.picked = vec![player.clone()];
    }
    let whose = player.clone().map_or_else(
        || tr!("No player's games analyzed yet").to_string(),
        |name| tr!("{player}'s moves", player = name),
    );
    let text = summary_text(&scoped, &|lexicon| state.notation_for(lexicon));
    let csv = summary_csv(&scoped);
    rsx! {
        main { class: "summary-view", "aria-label": tr!("Summary of {folder}", folder),
            header { class: "summary-head",
                div {
                    h2 { "{folder}" }
                    p { class: "muted",
                        if status.is_empty() { "{whose}" } else { "{whose} · {status}" }
                    }
                }
                div { class: "summary-actions",
                    if run.only_player().is_none() && names.len() > 1 {
                        label { class: "report-player",
                            span { class: "muted", {tr!("Player")} }
                            select {
                                "aria-label": tr!("Whose report"),
                                onchange: move |event| picked.set(Some(event.value())),
                                for name in names.iter().cloned() {
                                    option {
                                        key: "{name}",
                                        value: "{name}",
                                        selected: player.as_deref() == Some(name.as_str()),
                                        "{name}"
                                    }
                                }
                            }
                        }
                    }
                    if run.running && !run.stopped {
                        button { onclick: move |_| state.stop_folder_run(run_id), {trc!("verb", "Stop")} }
                    }
                    button {
                        title: tr!("Copy the summary as text"),
                        class: if *copied.read() == Some("text") { "copied" } else { "" },
                        onclick: move |_| {
                            let text = text.clone();
                            async move {
                                crate::toasts::copy_marking(text, "text", copied).await;
                            }
                        },
                        if *copied.read() == Some("text") { {tr!("Copied ✓")} } else { {tr!("Copy as text")} }
                    }
                    button {
                        title: tr!("Copy a row for each of the player's games, as CSV"),
                        class: if *copied.read() == Some("csv") { "copied" } else { "" },
                        onclick: move |_| {
                            let csv = csv.clone();
                            async move {
                                crate::toasts::copy_marking(csv, "csv", copied).await;
                            }
                        },
                        if *copied.read() == Some("csv") { {tr!("Copied ✓")} } else { {tr!("Copy as CSV")} }
                    }
                }
            }
            if total > 1 {
                progress { class: "summary-progress", max: "{total}", value: "{finished}" }
            }
            if let Some(player) = player {
                crate::components::player_report::PlayerReport { key: "{run_id}-{player}", run: scoped, player }
            } else {
                p { class: "muted report-empty", {tr!("No game is analyzed yet.")} }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::folder_run::RunGame;
    use crate::report::{ReportMove, ReportTotals};

    fn turn(player: usize, grade: &str, wpl: f64, event: usize) -> ReportTurn {
        ReportTurn {
            turn: event + 1,
            event,
            player,
            kind: "sim".into(),
            grade: grade.into(),
            wpl,
            played: ReportMove {
                text: format!("play {event}"),
                ..ReportMove::default()
            },
            ..ReportTurn::default()
        }
    }

    fn game(players: [&str; 2], turns: Vec<ReportTurn>) -> RunGame {
        let totals = (0..2)
            .map(|seat| ReportTotals {
                player: seat,
                turns: turns.iter().filter(|turn| turn.player == seat).count(),
                wpl: turns
                    .iter()
                    .filter(|turn| turn.player == seat)
                    .map(|turn| turn.wpl)
                    .sum(),
                ..ReportTotals::default()
            })
            .collect();
        RunGame {
            path: format!("{}-{}.gcg", players[0], players[1]),
            name: format!("{}-{}.gcg", players[0], players[1]),
            players: [players[0].into(), players[1].into()],
            seats: [true, true],
            tab: None,
            open: false,
            state: RunGameState::Done,
            seconds: None,
            report: Some(AnalysisReport {
                version: 1,
                players: [players[0].into(), players[1].into()],
                analyzed: [true, true],
                turns,
                totals,
                complete: true,
                ..AnalysisReport::default()
            }),
        }
    }

    fn run(picked: &[&str]) -> FolderRun {
        FolderRun {
            id: 1,
            tab: Some(2),
            folder: "/games/club".into(),
            picked: picked.iter().map(|name| name.to_string()).collect(),
            games: vec![
                game(
                    ["Josh", "Cresta"],
                    vec![
                        turn(0, "optimal", 0.0, 0),
                        turn(1, "large", 9.0, 1),
                        turn(0, "small", 1.0, 2),
                    ],
                ),
                game(
                    ["Ather", "Josh"],
                    vec![turn(0, "medium", 5.0, 0), turn(1, "great", 0.0, 1)],
                ),
            ],
            running: false,
            stopped: false,
            closed: false,
            started_ms: 0.0,
            seconds: None,
        }
    }

    #[test]
    fn a_players_totals_gather_their_games() {
        let players = players_totals(&run(&[]));
        assert_eq!(players[0].name, "Josh");
        assert_eq!(players[0].games.len(), 2);
        assert_eq!(players[0].turns(), 3);
        let only = players_totals(&run(&["Josh"]));
        assert_eq!(only.len(), 1);
        // Several picked: each of them, and none of the others.
        let two: Vec<String> = players_totals(&run(&["Josh", "Ather"]))
            .into_iter()
            .map(|player| player.name)
            .collect();
        assert_eq!(two, vec!["Josh", "Ather"]);
    }

    #[test]
    fn the_biggest_mistakes_come_first_and_only_the_players_asked_for() {
        let mistakes = biggest_mistakes(&run(&[]));
        let lost: Vec<f64> = mistakes.iter().map(|mistake| mistake.turn.wpl).collect();
        assert_eq!(lost, vec![9.0, 5.0, 1.0]);
        let joshs = biggest_mistakes(&run(&["Josh"]));
        assert_eq!(joshs.len(), 1);
        assert_eq!(joshs[0].name, "Josh");
        let theirs = biggest_mistakes(&run(&["Josh", "Cresta"]));
        let lost: Vec<f64> = theirs.iter().map(|mistake| mistake.turn.wpl).collect();
        assert_eq!(lost, vec![9.0, 1.0]);
    }

    #[test]
    fn the_csv_has_a_row_for_each_player_of_each_game() {
        let csv = summary_csv(&run(&[]));
        assert_eq!(csv.lines().count(), 5);
        assert!(csv.contains("Josh-Cresta.gcg,Cresta,1,9.00"));
        // Josh's two games and Cresta's one, without Ather's.
        assert_eq!(summary_csv(&run(&["Josh", "Cresta"])).lines().count(), 4);
    }
}
