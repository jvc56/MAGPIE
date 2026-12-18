//! A folder run's Summary tab (folder_run.rs), shown in place of the panels
//! (S1): the players' totals with their accuracy game by game, a row per
//! game, the biggest mistakes, and the whole as text or CSV to copy. Names
//! are as the games write them (S2).

use crate::folder_run::{FolderRun, RunGameState};
use crate::game_tabs::TabKind;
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
        RunGameState::Waiting => "Waiting".into(),
        RunGameState::Running => "Analyzing…".into(),
        RunGameState::Done => "Analyzed".into(),
        RunGameState::Reused => "Analyzed before".into(),
        RunGameState::Skipped => "Not playing".into(),
        RunGameState::Failed(error) => format!("Failed: {error}"),
    }
}

/// The summary as plain text, columns aligned with spaces.
fn summary_text(run: &FolderRun) -> String {
    let mut text = format!("Analysis of {}\n", run.folder);
    if let Some(seconds) = run.seconds {
        text.push_str(&format!(
            "Took {}\n",
            crate::folder_run::duration_text(seconds)
        ));
    }
    text.push('\n');
    text.push_str("Player                Games  Turns  W% lost/turn  Eq lost/turn  W% lost/game  Eq lost/game  Mistakes (I/M/B)  Missed bingos\n");
    for player in players_totals(run) {
        text.push_str(&format!(
            "{:<20}  {:>5}  {:>5}  {:>12.2}  {:>12.2}  {:>12.2}  {:>12.2}  {:<16}  {}\n",
            player.name,
            player.games.len(),
            player.turns(),
            player.per_turn(|game| game.wpl),
            player.per_turn(|game| game.eql),
            player.per_game(|game| game.wpl),
            player.per_game(|game| game.eql),
            format!(
                "{}/{}/{}",
                player.sum(|game| game.small as f64),
                player.sum(|game| game.medium as f64),
                player.sum(|game| game.large as f64)
            ),
            player.sum(|game| game.missed_bingos as f64),
        ));
    }
    text.push_str("\nGames\n");
    for (index, game) in run.games.iter().enumerate() {
        let parts = game
            .report
            .as_ref()
            .map(|report| player_games(index, &game.players, report))
            .unwrap_or_default();
        let detail: Vec<String> = parts
            .iter()
            .map(|part| format!("{} {:.2}% win lost", part.name, part.wpl))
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
        text.push_str("\nBiggest mistakes\n");
        for mistake in mistakes {
            text.push_str(&format!(
                "{} turn {}: {} played {}, best {} ({:.1} equity, {:.2}% win lost)\n",
                run.games[mistake.game].name,
                mistake.turn.turn,
                mistake.name,
                mistake.turn.played.text,
                mistake.turn.best.text,
                mistake.turn.aeql,
                mistake.turn.wpl,
            ));
        }
    }
    let missed = missed_bingos(run);
    if !missed.is_empty() {
        text.push_str("\nMissed bingos\n");
        for mistake in missed {
            text.push_str(&format!(
                "{} turn {}: {} played {}, missed {} ({:.1} equity, {:.2}% win lost)\n",
                run.games[mistake.game].name,
                mistake.turn.turn,
                mistake.name,
                mistake.turn.played.text,
                mistake.turn.best.text,
                mistake.turn.aeql,
                mistake.turn.wpl,
            ));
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
                p { class: "muted", "This folder's run is over: analyze the folder again to see its summary." }
            }
        };
    };
    let folder = crate::folder_run::file_name(&run.folder);
    let total = run.games.len();
    let finished = run.finished();
    let review = state.review.read().clone();
    let current = run
        .games
        .iter()
        .position(|game| game.state == RunGameState::Running);
    let status = if run.running && !run.stopped {
        match (current, review) {
            (Some(index), Some(progress)) => format!(
                "Analyzing game {} of {total}, {}: turn {} of {}",
                index + 1,
                run.games[index].name,
                (progress.done + 1).min(progress.total),
                progress.total
            ),
            (Some(index), None) => format!(
                "Opening game {} of {total}, {}",
                index + 1,
                run.games[index].name
            ),
            _ => format!("{finished} of {total} games done"),
        }
    } else if finished < total {
        format!("Stopped after {finished} of {total} games. Analyze the folder again to continue.")
    } else {
        match run.seconds {
            Some(seconds) => format!(
                "All {total} games done in {}.",
                crate::folder_run::duration_text(seconds)
            ),
            // One game's summary, from the history's Full analysis.
            None if total == 1 => String::new(),
            None => format!("All {total} games done."),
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
        || "No player's games analyzed yet".to_string(),
        |name| format!("{name}'s moves"),
    );
    let text = summary_text(&scoped);
    let csv = summary_csv(&scoped);
    rsx! {
        main { class: "summary-view", "aria-label": "Summary of {folder}",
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
                            span { class: "muted", "Player" }
                            select {
                                "aria-label": "Whose report",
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
                        button { onclick: move |_| state.stop_folder_run(run_id), "Stop" }
                    }
                    button {
                        title: "Copy the summary as text",
                        class: if *copied.read() == Some("text") { "copied" } else { "" },
                        onclick: move |_| {
                            let text = text.clone();
                            async move {
                                crate::toasts::copy_marking(text, "text", copied).await;
                            }
                        },
                        if *copied.read() == Some("text") { "Copied ✓" } else { "Copy as text" }
                    }
                    button {
                        title: "Copy a row for each of the player's games, as CSV",
                        class: if *copied.read() == Some("csv") { "copied" } else { "" },
                        onclick: move |_| {
                            let csv = csv.clone();
                            async move {
                                crate::toasts::copy_marking(csv, "csv", copied).await;
                            }
                        },
                        if *copied.read() == Some("csv") { "Copied ✓" } else { "Copy as CSV" }
                    }
                }
            }
            if total > 1 {
                progress { class: "summary-progress", max: "{total}", value: "{finished}" }
            }
            if let Some(player) = player {
                crate::components::player_report::PlayerReport { key: "{run_id}-{player}", run: scoped, player }
            } else {
                p { class: "muted report-empty", "No game is analyzed yet." }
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
