//! One player's analysis report, the Summary tab's body (summary.rs): their
//! totals over the games, then a row per game that opens to its turns, each
//! of which opens to its board and its sim's plays; then their biggest
//! mistakes and their brilliancies, each a link to its turn in the table.

use crate::components::choices::{ply_owner, ply_title, SortHeader};
use crate::components::summary::{player_games, state_text, PlayerGame};
use crate::folder_run::{FolderRun, RunGameState};
use crate::game_analysis::Grade;
use crate::game_tabs::{RunId, TabId, TabKind};
use crate::report::{ReportMove, ReportTurn};
use crate::state::{AnalysisKind, AppState};
use dioxus::prelude::*;
use magpie_client::types::{typed_placement_squares, BoardLayout, Bonus, GameRecord};
use std::collections::{HashMap, HashSet};

/// How many mistakes the Biggest mistakes list has, at most.
const LISTED_MISTAKES: usize = 10;

/// How many plays the Brilliancies list has, at most: the brilliancies
/// and the plays that came closest.
const LISTED_BRILLIANCIES: usize = 10;

/// How a brilliancy is found, behind the Brilliancies heading's ?.
const BRILLIANCY_RULE: &str = "A brilliancy is a play the sim found optimal (the best, or within 0.25% win of it) that scoring and leave alone put well behind: 10 or more points behind the best play by plain static equity (score and leave, without PAT or dynamic leaves) is great (!), 20 or more brilliant (!!). The list has the 10 optimal plays furthest behind, the most first.";

/// How many of a turn's plays its detail lists, best first; the play made
/// is listed too when it ranks lower.
const SHOWN_PLAYS: usize = 10;

/// What a table's Eq lost is: analyze.c's adjusted equity lost.
const ADJUSTED_ABOUT: &str = "Equity lost against the best play, or where a play kept more equity than the best but less win %, the win % it lost at 2.26 points a percent";

/// One of the player's games: its place in the run, their seat, their part,
/// and their turns.
#[derive(Clone, Debug, PartialEq)]
struct ReportGame {
    index: usize,
    name: String,
    opponent: String,
    lexicon: String,
    part: PlayerGame,
    turns: Vec<ReportTurn>,
    tab: Option<TabId>,
    /// Its file, read for its boards when its tab was closed.
    path: String,
}

/// A game of the run with nothing for the player yet: waiting, running or
/// failed.
#[derive(Clone, Debug, PartialEq)]
struct PendingGame {
    index: usize,
    name: String,
    state: RunGameState,
}

/// A column of the games table, to sort it by. `Order` is the run's: the
/// games oldest first.
#[derive(Clone, Copy, Debug, PartialEq)]
enum GameSort {
    Order,
    Game,
    Lexicon,
    Opponent,
    Turns,
    Mi,
    Wpl,
    WplTurn,
    Eql,
    EqlTurn,
    Missed,
}

/// Sorts `games` by `column`, ties in the run's order either way.
fn sort_games(games: &mut [ReportGame], column: GameSort, descending: bool) {
    let per_turn = |total: f64, game: &ReportGame| total / game.part.turns.max(1) as f64;
    games.sort_by(|first, second| {
        let number = |game: &ReportGame| -> f64 {
            match column {
                GameSort::Turns => game.part.turns as f64,
                GameSort::Mi => game.part.mi,
                GameSort::Wpl => game.part.wpl,
                GameSort::WplTurn => per_turn(game.part.wpl, game),
                GameSort::Eql => game.part.aeql,
                GameSort::EqlTurn => per_turn(game.part.aeql, game),
                GameSort::Missed => game.part.missed_bingos as f64,
                _ => 0.0,
            }
        };
        let text = |game: &ReportGame| -> String {
            match column {
                GameSort::Game => game.name.to_lowercase(),
                GameSort::Lexicon => game.lexicon.to_lowercase(),
                GameSort::Opponent => game.opponent.to_lowercase(),
                _ => String::new(),
            }
        };
        let ordering = match column {
            GameSort::Order => first.index.cmp(&second.index),
            GameSort::Game | GameSort::Lexicon | GameSort::Opponent => {
                text(first).cmp(&text(second))
            }
            _ => number(first).total_cmp(&number(second)),
        };
        let ordering = if descending {
            ordering.reverse()
        } else {
            ordering
        };
        ordering.then(first.index.cmp(&second.index))
    });
}

fn game_key(index: usize) -> String {
    format!("g{index}")
}

fn turn_key(index: usize, event: usize) -> String {
    format!("g{index}t{event}")
}

/// The id of a turn's row, to scroll to.
fn turn_row_id(index: usize, event: usize) -> String {
    format!("report-g{index}-t{event}")
}

fn is_mistake(turn: &ReportTurn) -> bool {
    matches!(
        turn.grade.as_str(),
        "small" | "medium" | "large" | "mistake"
    )
}

fn is_brilliancy(turn: &ReportTurn) -> bool {
    matches!(turn.grade.as_str(), "great" | "brilliant")
}

/// A turn's brilliancy metric: for a sim's play graded optimal (the best
/// or not), how far behind the best by score and leave alone it was, in
/// points. A report from before the metric was kept gives a brilliancy its
/// grade's least.
fn brilliancy_gap(turn: &ReportTurn) -> Option<f64> {
    let optimal = matches!(turn.grade.as_str(), "optimal" | "great" | "brilliant");
    match turn.played.gap {
        Some(gap) if optimal && turn.kind == "sim" => Some(gap),
        _ => match turn.grade.as_str() {
            "brilliant" => Some(20.0),
            "great" => Some(10.0),
            _ => None,
        },
    }
}

fn grade_of(turn: &ReportTurn) -> Option<Grade> {
    turn.grade().map(|grade| grade.grade)
}

/// The player's games of `run`, in its order, and those with nothing for
/// them yet.
fn report_games(run: &FolderRun, player: &str) -> (Vec<ReportGame>, Vec<PendingGame>) {
    let mut games = Vec::new();
    let mut pending = Vec::new();
    for (index, game) in run.games.iter().enumerate() {
        let part = game.report.as_ref().and_then(|report| {
            player_games(index, &game.players, report)
                .into_iter()
                .find(|part| part.name == player)
                .map(|part| (report, part))
        });
        match part {
            Some((report, part)) => {
                let seat = part.seat;
                let opponent = if game.players[1 - seat].is_empty() {
                    report.players[1 - seat].clone()
                } else {
                    game.players[1 - seat].clone()
                };
                let mut turns: Vec<ReportTurn> = report
                    .turns
                    .iter()
                    .filter(|turn| turn.player == seat)
                    .cloned()
                    .collect();
                turns.sort_by_key(|turn| turn.event);
                games.push(ReportGame {
                    index,
                    name: game.name.clone(),
                    opponent,
                    lexicon: report.lexicon.clone(),
                    part,
                    turns,
                    tab: game.tab,
                    path: game.path.clone(),
                });
            }
            None => {
                let plays = game.players.iter().any(|name| name == player)
                    || game.players.iter().all(String::is_empty);
                let shows = matches!(
                    game.state,
                    RunGameState::Waiting | RunGameState::Running | RunGameState::Failed(_)
                );
                if plays && shows {
                    pending.push(PendingGame {
                        index,
                        name: game.name.clone(),
                        state: game.state.clone(),
                    });
                }
            }
        }
    }
    (games, pending)
}

/// The game of a run's game tab: the one in the app's signals for the tab
/// live, else its snapshot's; or the GCG and lexicon to read it from.
fn tab_game(state: &AppState, tab: TabId) -> (Option<GameRecord>, Option<(String, String)>) {
    let tabs = state.game_tabs.read();
    if tabs.live == tab {
        return (state.record.read().clone(), None);
    }
    match tabs.get(tab).map(|each| &each.kind) {
        Some(TabKind::Game(Some(snapshot))) => (
            snapshot.record.clone(),
            Some((snapshot.gcg.clone(), snapshot.lexicon.clone())),
        ),
        _ => (None, None),
    }
}

fn engine_tab_of(turn: &ReportTurn) -> crate::tabs::EngineTab {
    crate::tabs::EngineTab::of(match turn.kind.as_str() {
        "endgame" => AnalysisKind::Endgame,
        "peg" => AnalysisKind::Peg,
        _ => AnalysisKind::Sim,
    })
}

/// Shows the turn `event` of game `index` in the table, opening its game
/// and its row, and scrolls to it.
fn show_turn(
    mut open: Signal<HashSet<String>>,
    mut mistakes_only: Signal<bool>,
    index: usize,
    turn: &ReportTurn,
) {
    if *mistakes_only.peek() && !is_mistake(turn) {
        mistakes_only.set(false);
    }
    {
        let mut open = open.write();
        open.insert(game_key(index));
        open.insert(turn_key(index, turn.event));
    }
    let id = turn_row_id(index, turn.event);
    spawn(async move {
        crate::platform::sleep_ms(30).await;
        document::eval(&format!(
            "document.getElementById('{id}')?.scrollIntoView({{block: 'center'}});"
        ));
    });
}

/// One player's report over `run`'s games.
#[component]
pub fn PlayerReport(run: FolderRun, player: String) -> Element {
    let single = run.games.len() == 1;
    let mut open = use_signal(move || {
        let mut open = HashSet::new();
        if single {
            open.insert(game_key(0));
        }
        open
    });
    let mut mistakes_only = use_signal(|| false);
    let game_sort = use_signal(|| (GameSort::Order, false));
    let mut brilliancy_help = use_signal(|| false);
    let records: Signal<HashMap<usize, GameRecord>> = use_signal(HashMap::new);
    let run_id = run.id;
    let (mut games, pending) = report_games(&run, &player);
    let (sort_column, descending) = *game_sort.read();
    sort_games(&mut games, sort_column, descending);
    if games.is_empty() {
        return rsx! {
            p { class: "muted report-empty",
                if pending.is_empty() { "No game of {player}'s is analyzed yet." } else { "No game of {player}'s is analyzed yet: the run is on it." }
            }
        };
    }
    let open_now = open.read().clone();
    let only = *mistakes_only.read();

    // Their totals.
    let count = games.len() as f64;
    let turns: usize = games.iter().map(|game| game.part.turns).sum();
    let per_turn = |total: f64| total / turns.max(1) as f64;
    let sum = |part: fn(&PlayerGame) -> f64| games.iter().map(|game| part(&game.part)).sum::<f64>();
    let mi = sum(|part| part.mi);
    let wpl = sum(|part| part.wpl);
    let aeql = sum(|part| part.aeql);
    let missed = sum(|part| part.missed_bingos as f64);
    let games_count = games.len();
    // The banner's columns: each figure a game, a turn and in all.
    let figures: Vec<(&str, String, String, String, &str)> = vec![
        ("Mistake index", format!("{:.2}", mi / count), format!("{:.2}", per_turn(mi)), format!("{mi:.2}"), "Mistake index: 0.2 for an inaccuracy, 0.5 for a mistake, 1 for a blunder"),
        ("Win % lost", format!("{:.2}", wpl / count), format!("{:.2}", per_turn(wpl)), format!("{wpl:.2}"), "Win % lost against the best play"),
        ("Equity lost", format!("{:.2}", aeql / count), format!("{:.2}", per_turn(aeql)), format!("{aeql:.1}"), "Equity lost against the best play, or where a play kept more equity than the best but less win %, the win % it lost at 2.26 points a percent"),
        ("Bingos missed", format!("{:.2}", missed / count), format!("{:.1}%", per_turn(missed) * 100.0), format!("{missed:.0}"), "Turns where the best play was a bingo and no bingo was played: a game, the share of turns, and in all"),
    ];

    // The table's count of turns listed.
    let all_turns: Vec<(usize, &ReportTurn)> = games
        .iter()
        .flat_map(|game| game.turns.iter().map(move |turn| (game.index, turn)))
        .collect();
    let shown_turns: Vec<&(usize, &ReportTurn)> = all_turns
        .iter()
        .filter(|(_, turn)| !only || is_mistake(turn))
        .collect();
    let listed = shown_turns
        .iter()
        .filter(|(index, _)| open_now.contains(&game_key(*index)))
        .count();
    let count_text = if only {
        format!("{listed} of {} mistakes listed", shown_turns.len())
    } else {
        format!("{listed} of {} turns listed", all_turns.len())
    };

    // The lists at the end.
    let mut mistakes: Vec<(usize, String, ReportTurn)> = games
        .iter()
        .flat_map(|game| {
            game.turns
                .iter()
                .filter(|turn| is_mistake(turn))
                .map(move |turn| (game.index, game.name.clone(), turn.clone()))
        })
        .collect();
    mistakes.sort_by(|first, second| {
        second
            .2
            .wpl
            .total_cmp(&first.2.wpl)
            .then(second.2.aeql.total_cmp(&first.2.aeql))
    });
    mistakes.truncate(LISTED_MISTAKES);
    let mut brilliancies: Vec<(usize, String, ReportTurn, Option<ReportMove>)> = games
        .iter()
        .flat_map(|game| {
            game.turns
                .iter()
                .filter(|turn| brilliancy_gap(turn).is_some_and(|gap| gap > 0.0))
                .map(move |turn| {
                    let next = turn
                        .plays
                        .iter()
                        .find(|play| play.text != turn.played.text)
                        .cloned();
                    (game.index, game.name.clone(), turn.clone(), next)
                })
        })
        .collect();
    let ahead = |turn: &ReportTurn, next: &Option<ReportMove>| -> Option<f64> {
        Some(turn.played.win? - next.as_ref()?.win?)
    };
    brilliancies.sort_by(|first, second| {
        let gap = |turn: &ReportTurn| brilliancy_gap(turn).unwrap_or(0.0);
        gap(&second.2).total_cmp(&gap(&first.2)).then(
            ahead(&second.2, &second.3)
                .unwrap_or(0.0)
                .total_cmp(&ahead(&first.2, &first.3).unwrap_or(0.0)),
        )
    });
    brilliancies.truncate(LISTED_BRILLIANCIES);
    let brilliant_count = brilliancies
        .iter()
        .filter(|(_, _, turn, _)| is_brilliancy(turn))
        .count();

    rsx! {
        section { class: "report-figs", "aria-label": "{player}'s totals, a game and a turn",
            span { class: "report-fig-head report-fig-corner" }
            for (label, _, _, _, about) in figures.iter() {
                span { key: "head-{label}", class: "report-fig-head", title: "{about}", "{label}" }
            }
            span { class: "report-fig-row", title: "Each figure's average over the games",
                "A game"
                small { if games_count == 1 { "1 game" } else { "{games_count} games" } }
            }
            for (label, game, _, _, about) in figures.iter() {
                b { key: "game-{label}", class: "report-fig-value", title: "{about}", "{game}" }
            }
            span { class: "report-fig-row turn", title: "Each figure's average over the turns",
                "A turn"
                small { if turns == 1 { "1 turn" } else { "{turns} turns" } }
            }
            for (label, _, turn, _, about) in figures.iter() {
                b { key: "turn-{label}", class: "report-fig-value turn", title: "{about}", "{turn}" }
            }
            span { class: "report-fig-row total", title: "Each figure over all the games",
                "Total"
                small { if games_count == 1 { "1 game" } else { "{games_count} games" } }
            }
            for (label, _, _, total, about) in figures.iter() {
                b { key: "total-{label}", class: "report-fig-value total", title: "{about}", "{total}" }
            }
        }
        section { class: "summary-section report-games",
            h3 { "Games" }
            p { class: "muted report-hint",
                "Click a game to list its turns, and a turn for its board and plays. Any number can be open at once. Mistakes only opens every game with a mistake and lists just those turns."
            }
            div { class: "report-bar",
                div { class: "segmented", role: "group", "aria-label": "Turns listed",
                    button {
                        r#type: "button",
                        class: if !only { "active" } else { "" },
                        "aria-pressed": !only,
                        onclick: move |_| mistakes_only.set(false),
                        "All turns"
                    }
                    button {
                        r#type: "button",
                        class: if only { "active" } else { "" },
                        "aria-pressed": only,
                        onclick: {
                            let with_mistakes: Vec<usize> = games
                                .iter()
                                .filter(|game| game.turns.iter().any(is_mistake))
                                .map(|game| game.index)
                                .collect();
                            move |_| {
                                mistakes_only.set(true);
                                let mut open = open.write();
                                for index in &with_mistakes {
                                    open.insert(game_key(*index));
                                }
                            }
                        },
                        "Mistakes only"
                    }
                }
                button { r#type: "button", onclick: move |_| open.write().clear(), "Collapse all" }
                span { class: "muted report-count", "aria-live": "polite", "{count_text}" }
            }
            table { class: "summary-table report-table",
                thead {
                    tr {
                        th { class: "caret-cell" }
                        SortHeader { label: "#", column: GameSort::Order, sort: game_sort, class: "number", title: "The games in the order their files were made, oldest first" }
                        SortHeader { label: "Game", column: GameSort::Game, sort: game_sort, class: "", title: "" }
                        SortHeader { label: "Lexicon", column: GameSort::Lexicon, sort: game_sort, class: "", title: "" }
                        SortHeader { label: "Opponent", column: GameSort::Opponent, sort: game_sort, class: "", title: "" }
                        SortHeader { label: "Turns", column: GameSort::Turns, sort: game_sort, class: "number", title: "", high_first: true }
                        SortHeader { label: "MI", column: GameSort::Mi, sort: game_sort, class: "number", title: "Mistake index", high_first: true }
                        SortHeader { label: "W% lost", column: GameSort::Wpl, sort: game_sort, class: "number", title: "", high_first: true }
                        SortHeader { label: "per turn", column: GameSort::WplTurn, sort: game_sort, class: "number", title: "Win % lost per turn", high_first: true }
                        SortHeader { label: "Eq lost", column: GameSort::Eql, sort: game_sort, class: "number", title: ADJUSTED_ABOUT, high_first: true }
                        SortHeader { label: "per turn", column: GameSort::EqlTurn, sort: game_sort, class: "number", title: "Equity lost per turn", high_first: true }
                        SortHeader { label: "Bingos missed", column: GameSort::Missed, sort: game_sort, class: "number", title: "Turns where the best play was a bingo and no bingo was played", high_first: true }
                    }
                }
                tbody {
                    for game in games.iter().cloned() {
                        {
                            let key = game_key(game.index);
                            let is_open = open_now.contains(&key);
                            let part = game.part.clone();
                            let toggle_key = key.clone();
                            let mut toggle = move || {
                                let mut open = open.write();
                                if open.contains(&toggle_key) {
                                    let prefix = format!("{toggle_key}t");
                                    open.retain(|each| *each != toggle_key && !each.starts_with(&prefix));
                                } else {
                                    open.insert(toggle_key.clone());
                                }
                            };
                            let listed: Vec<ReportTurn> = game
                                .turns
                                .iter()
                                .filter(|turn| !only || is_mistake(turn))
                                .cloned()
                                .collect();
                            rsx! {
                                tr {
                                    key: "{key}",
                                    class: if is_open { "report-game open" } else { "report-game" },
                                    onclick: {
                                        let mut toggle = toggle.clone();
                                        move |_| toggle()
                                    },
                                    td { class: "caret-cell",
                                        button {
                                            class: "report-caret",
                                            r#type: "button",
                                            "aria-expanded": is_open,
                                            "aria-label": if is_open { "Close {game.name}" } else { "Open {game.name}" },
                                            onclick: move |event| {
                                                event.stop_propagation();
                                                toggle();
                                            },
                                            if is_open { "▾" } else { "▸" }
                                        }
                                    }
                                    td { class: "number muted", "{game.index + 1}" }
                                    td { class: "report-game-name", b { "{game.name}" } }
                                    td { class: "muted", "{game.lexicon}" }
                                    td { "{game.opponent}" }
                                    td { class: "number", "{part.turns}" }
                                    td { class: "number", "{part.mi:.1}" }
                                    td { class: "number", "{part.wpl:.2}" }
                                    td { class: "number muted", "{part.wpl / part.turns.max(1) as f64:.2}" }
                                    td { class: "number", "{part.aeql:.1}" }
                                    td { class: "number muted", "{part.aeql / part.turns.max(1) as f64:.2}" }
                                    td { class: "number", "{part.missed_bingos}" }
                                }
                                if is_open {
                                    tr { key: "{key}-turns", class: "report-nest",
                                        td { colspan: "12",
                                            TurnTable { run: run_id, game: game.clone(), turns: listed, open, mistakes_only, records }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    for game in pending {
                        tr { key: "pending-{game.index}", class: "report-pending",
                            td { class: "caret-cell" }
                            td { class: "number muted", "{game.index + 1}" }
                            td { "{game.name}" }
                            td { colspan: "9",
                                class: if matches!(game.state, RunGameState::Running) { "muted state running" } else if matches!(game.state, RunGameState::Failed(_)) { "state failed" } else { "muted" },
                                "{state_text(&game.state)}"
                            }
                        }
                    }
                }
            }
        }
        div { class: "report-pair",
            section { class: "summary-section",
                h3 { "Biggest mistakes" }
                if mistakes.is_empty() {
                    p { class: "muted report-none", "No mistakes." }
                } else {
                    div { class: "report-list-head", "aria-hidden": "true",
                        span {}
                        span {}
                        span { "Mistake" }
                        span { "Best play" }
                        span { class: "number", "W% lost" }
                        span { class: "number", "Eq lost" }
                    }
                    ol { class: "report-list",
                        for (rank, (index, name, turn)) in mistakes.into_iter().enumerate() {
                            {
                                let grade = grade_of(&turn);
                                let shown = turn.clone();
                                rsx! {
                                    li { key: "{index}-{turn.event}",
                                        button {
                                            r#type: "button",
                                            title: "Open this turn in the table",
                                            onclick: move |_| show_turn(open, mistakes_only, index, &shown),
                                            span { class: "muted number", "{rank + 1}" }
                                            GradeMark { grade }
                                            span { class: "report-list-play",
                                                span { class: "mono", "{turn.played.text}" }
                                                span { class: "muted small", if single { "Turn {turn.turn} · bag {turn.bag}" } else { "{name}, turn {turn.turn} · bag {turn.bag}" } }
                                            }
                                            span { class: "report-list-alt",
                                                span { class: "muted small report-list-label", "Best " }
                                                span { class: "mono", "{turn.best.text}" }
                                                span { class: "muted small", " {turn.best.score} pts" }
                                            }
                                            span { class: "number", "{turn.wpl:.2}" }
                                            span { class: "number", "{turn.aeql:.1}" }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            section { class: "summary-section",
                h3 { class: "with-info",
                    "Brilliancies"
                    button {
                        r#type: "button",
                        class: if *brilliancy_help.read() { "info-tip open" } else { "info-tip" },
                        "aria-label": "How brilliancies are found",
                        "aria-expanded": if *brilliancy_help.read() { "true" } else { "false" },
                        title: "{BRILLIANCY_RULE}",
                        onclick: move |_| brilliancy_help.toggle(),
                        "?"
                    }
                }
                if *brilliancy_help.read() {
                    p { class: "muted report-hint", "{BRILLIANCY_RULE}" }
                }
                if !brilliancies.is_empty() && brilliant_count == 0 {
                    p { class: "muted report-hint", "None got there; these came closest." }
                } else if !brilliancies.is_empty() && brilliant_count < brilliancies.len() {
                    p { class: "muted report-hint", "The plays without a mark came close." }
                }
                if brilliancies.is_empty() {
                    p { class: "muted report-none", "No brilliancies." }
                } else {
                    div { class: "report-list-head brilliancy-list", "aria-hidden": "true",
                        span {}
                        span {}
                        span { "Play" }
                        span { "Next best play" }
                        span { class: "number", title: "How far behind the best play score and leave alone had it", "Behind" }
                        span { class: "number", "W% ahead" }
                        span { class: "number", "Win %" }
                    }
                    ol { class: "report-list brilliancy-list",
                        for (rank, (index, name, turn, next)) in brilliancies.into_iter().enumerate() {
                            {
                                let grade = grade_of(&turn).filter(|_| is_brilliancy(&turn));
                                let by = ahead(&turn, &next);
                                let gap = brilliancy_gap(&turn);
                                let shown = turn.clone();
                                rsx! {
                                    li { key: "{index}-{turn.event}",
                                        button {
                                            r#type: "button",
                                            title: "Open this turn in the table",
                                            onclick: move |_| show_turn(open, mistakes_only, index, &shown),
                                            span { class: "muted number", "{rank + 1}" }
                                            GradeMark { grade }
                                            span { class: "report-list-play",
                                                span { class: "mono", "{turn.played.text}" }
                                                span { class: "muted small", if single { "Turn {turn.turn} · bag {turn.bag}" } else { "{name}, turn {turn.turn} · bag {turn.bag}" } }
                                            }
                                            span { class: "report-list-alt",
                                                if let Some(next) = next {
                                                    span { class: "muted small report-list-label", "Next best " }
                                                    span { class: "mono", "{next.text}" }
                                                    span { class: "muted small", " {next.score} pts" }
                                                }
                                            }
                                            span { class: if grade.is_some() { "number" } else { "number muted" },
                                                if let Some(gap) = gap { "{gap:.1}" } else { "—" }
                                            }
                                            span { class: "number",
                                                if let Some(by) = by { "+{by:.2}" } else { "—" }
                                            }
                                            span { class: "number",
                                                if let Some(win) = turn.played.win { "{win:.1}" } else { "—" }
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

/// A turn's grade mark, as the history has it.
#[component]
fn GradeMark(grade: Option<Grade>) -> Element {
    match grade {
        Some(grade) => rsx! {
            span { class: "grade-mark {grade.class()}", title: "{grade.name()}", "{grade.icon()}" }
        },
        None => rsx! { span {} },
    }
}

/// A game's turns, each opening to its board and plays.
#[component]
fn TurnTable(
    run: RunId,
    game: ReportGame,
    turns: Vec<ReportTurn>,
    open: Signal<HashSet<String>>,
    mistakes_only: Signal<bool>,
    records: Signal<HashMap<usize, GameRecord>>,
) -> Element {
    let open_now = open.read().clone();
    rsx! {
        table { class: "report-turns",
            thead {
                tr {
                    th { class: "caret-cell" }
                    th { class: "number", "Turn" }
                    th { class: "number", "Bag" }
                    th { "Rack" }
                    th { "Played" }
                    th { "Best" }
                    th { "Grade" }
                    th { class: "number", "W% lost" }
                    th { class: "number", title: ADJUSTED_ABOUT, "Eq lost" }
                }
            }
            tbody {
                if turns.is_empty() {
                    tr { td { colspan: "9", class: "muted", "No mistakes in this game." } }
                }
                for turn in turns {
                    {
                        let key = turn_key(game.index, turn.event);
                        let is_open = open_now.contains(&key);
                        let grade = grade_of(&turn);
                        let endgame = turn.kind == "endgame";
                        let none_lost = turn.wpl < 0.005 && turn.aeql < 0.005;
                        let toggle_key = key.clone();
                        let mut toggle = move || {
                            let mut open = open.write();
                            if !open.remove(&toggle_key) {
                                open.insert(toggle_key.clone());
                            }
                        };
                        rsx! {
                            tr {
                                key: "{key}",
                                id: turn_row_id(game.index, turn.event),
                                class: if is_open { "report-turn open" } else { "report-turn" },
                                onclick: {
                                    let mut toggle = toggle.clone();
                                    move |_| toggle()
                                },
                                td { class: "caret-cell",
                                    button {
                                        class: "report-caret",
                                        r#type: "button",
                                        "aria-expanded": is_open,
                                        "aria-label": if is_open { "Close turn {turn.turn}" } else { "Open turn {turn.turn}" },
                                        onclick: move |event| {
                                            event.stop_propagation();
                                            toggle();
                                        },
                                        if is_open { "▾" } else { "▸" }
                                    }
                                }
                                td { class: "number", "{turn.turn}" }
                                td { class: "number", "{turn.bag}" }
                                td { class: "mono", "{turn.rack}" }
                                td { class: "mono", "{turn.played.text}" }
                                td { class: "mono",
                                    if turn.best.text != turn.played.text {
                                        "{turn.best.text}"
                                    }
                                }
                                td {
                                    GradeMark { grade }
                                    span { class: "muted small",
                                        " {grade.map(|grade| grade.name()).unwrap_or(\"Not graded\")}"
                                    }
                                }
                                if endgame {
                                    td { class: "number muted", title: "An endgame is graded on spread", "—" }
                                    td { class: "number muted", "—" }
                                } else {
                                    td { class: if none_lost { "number muted" } else { "number" }, "{turn.wpl:.2}" }
                                    td { class: if none_lost { "number muted" } else { "number" }, "{turn.aeql:.1}" }
                                }
                            }
                            if is_open {
                                tr { key: "{key}-detail", class: "report-detail",
                                    td { colspan: "9",
                                        TurnDetail { turn: turn.clone(), run, game: game.clone(), records }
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

/// A turn opened: the board before it with the play made, or the play
/// chosen in the list; the play made and the best side by side with what
/// was lost; and the plays the analysis kept.
#[component]
fn TurnDetail(
    turn: ReportTurn,
    run: RunId,
    game: ReportGame,
    records: Signal<HashMap<usize, GameRecord>>,
) -> Element {
    let state = use_context::<AppState>();
    let index = game.index;
    // Its tab, unless that was closed.
    let tab = game.tab.filter(|tab| {
        let tabs = state.game_tabs.read();
        tabs.live == *tab || tabs.get(*tab).is_some()
    });
    let (held, source) = tab.map_or((None, None), |tab| tab_game(&state, tab));
    let cached = records.read().get(&index).cloned();
    let record = held.or(cached);
    // A game restored but not shown yet, or whose tab was closed, is read
    // once for its boards: from its tab, else from its file.
    let needs = record
        .is_none()
        .then(|| (source, game.path.clone(), game.lexicon.clone()));
    let load = use_resource(move || {
        let needs = needs.clone();
        let engine = state.engine.read().clone();
        let mut records = records;
        async move {
            let (source, path, lexicon) = needs?;
            let (gcg, lexicon) = match source {
                Some(source) => source,
                None => (crate::platform::read_file(&path)?, lexicon),
            };
            let record = engine?.import_gcg(&gcg, &lexicon, None).await.ok()?;
            records.write().insert(index, record);
            Some(())
        }
    });
    let failed = matches!(*load.read(), Some(None));
    // The play chosen in the list, by its place there: the board shows it
    // in place of the play made, and its plies are open.
    let mut chosen = use_signal(|| None::<usize>);
    let chosen_now = *chosen.read();
    let chosen_play = chosen_now
        .and_then(|at| turn.plays.get(at))
        .filter(|play| play.text != turn.played.text)
        .cloned();
    let mover = turn.player;
    let num_plies = turn
        .plays
        .iter()
        .map(|play| play.plies.len())
        .max()
        .unwrap_or(0);
    let grade = grade_of(&turn);
    let endgame = turn.kind == "endgame";
    let played_rank = turn.played.rank.or_else(|| {
        turn.plays
            .iter()
            .position(|play| play.text == turn.played.text)
            .map(|at| at + 1)
    });
    let iterations = turn.best.iterations;
    let engine_tab = engine_tab_of(&turn);
    let event = turn.event;
    let summary = turn
        .grade()
        .map(|grade| grade.summary())
        .unwrap_or_default();
    let missed = turn.is_missed_bingo();
    let value = |play: &ReportMove| -> String {
        if endgame {
            play.spread
                .map(|spread| format!("{spread:+}"))
                .unwrap_or_default()
        } else {
            play.win.map(|win| format!("{win:.1}%")).unwrap_or_default()
        }
    };
    rsx! {
        div { class: "report-turn-detail",
            div { class: "report-board-box",
                match record.as_ref() {
                    Some(record) => rsx! {
                        if let Some(other) = chosen_play.clone() {
                            MiniBoard { record: record.clone(), event, play: other.text.clone(), made: false }
                            div { class: "report-board-key muted small",
                                span { class: "key-other" }
                                span { class: "mono", " {other.text}" }
                                if let Some(rank) = other.rank { " (ranked {rank})" }
                                button {
                                    class: "link-button",
                                    r#type: "button",
                                    title: "Show the play made on the board",
                                    onclick: move |_| chosen.set(None),
                                    "Show played"
                                }
                            }
                        } else {
                            MiniBoard { record: record.clone(), event, play: turn.played.text.clone(), made: true }
                            div { class: "report-board-key muted small",
                                span { class: "key-played" }
                                " Played · click a play to see it here"
                            }
                        }
                    },
                    None if failed => rsx! {
                        p { class: "muted small report-no-board", "The board isn't available: the game couldn't be read." }
                    },
                    None => rsx! {
                        p { class: "muted small report-no-board", "Reading the game…" }
                    },
                }
            }
            div { class: "report-turn-info",
                div { class: "report-moves",
                    span { class: "muted", "Played" }
                    span { class: "mono strong", "{turn.played.text}" }
                    span { class: "number", "{turn.played.score} pts" }
                    span { class: "number", "{value(&turn.played)}" }
                    span { class: "muted", "Best" }
                    span { class: "mono strong", "{turn.best.text}" }
                    span { class: "number", "{turn.best.score} pts" }
                    span { class: "number", "{value(&turn.best)}" }
                }
                div { class: "report-losses",
                    if !endgame {
                        span { b { "{turn.wpl:.2}" } " W% lost" }
                        span { title: ADJUSTED_ABOUT, b { "{turn.aeql:.1}" } " Eq lost" }
                    }
                    span { b { "{turn.mi:.1}" } " MI" }
                    if missed {
                        span { class: "muted", "missed bingo" }
                    }
                    if let Some(grade) = grade {
                        span { class: "muted", title: "{summary}",
                            GradeMark { grade: Some(grade) }
                            " {grade.name()}"
                        }
                    }
                }
                if !turn.plays.is_empty() {
                    table { class: "report-plays",
                        thead {
                            tr {
                                th { class: "number", "#" }
                                th { "Move" }
                                th { class: "number", "Score" }
                                th { class: "number", "Equity" }
                                th { class: "number", if endgame { "Spread" } else { "Win %" } }
                            }
                        }
                        tbody {
                            for (at, play) in turn.plays.iter().enumerate().filter(|(at, play)| *at < SHOWN_PLAYS || play.text == turn.played.text) {
                                {
                                    let is_played = play.text == turn.played.text;
                                    let is_best = play.text == turn.best.text;
                                    let class = match (is_best, is_played) {
                                        (true, true) => "best played",
                                        (true, false) => "best",
                                        (false, true) => "played",
                                        _ => "",
                                    };
                                    let is_chosen = chosen_now == Some(at);
                                    let is_open = is_chosen && !endgame;
                                    let class = if is_chosen { format!("{class} chosen") } else { class.to_string() };
                                    rsx! {
                                        tr { key: "{at}", class: "{class} report-play-row",
                                            title: match (is_chosen, endgame) {
                                                (true, true) => "Click to show the play made on the board",
                                                (true, false) => "Click to close its plies and show the play made on the board",
                                                (false, true) => "Click to see it on the board",
                                                (false, false) => "Click to see it on the board, with its plies",
                                            },
                                            onclick: move |_| {
                                                let now = *chosen.peek();
                                                chosen.set(if now == Some(at) { None } else { Some(at) });
                                            },
                                            td { class: "number muted", "{play.rank.unwrap_or(at + 1)}" }
                                            td { class: "mono",
                                                "{play.text}"
                                                if is_played {
                                                    span { class: "report-played-tag", "played" }
                                                }
                                            }
                                            td { class: "number", "{play.score}" }
                                            td { class: "number",
                                                if let Some(equity) = play.equity { "{equity:.1}" }
                                            }
                                            td { class: "number", "{value(play)}" }
                                        }
                                        if is_open {
                                            tr { key: "{at}-plies", class: "report-ply-row",
                                                td { colspan: "5",
                                                    if play.plies.is_empty() {
                                                        span { class: "muted small", "No plies kept for this play: the report is from before they were." }
                                                    } else {
                                                        div { class: "ply-detail", style: "--plies: {num_plies};",
                                                            span { class: "muted ply-head" }
                                                            for ply in 0..num_plies {
                                                                span { key: "h{ply}", class: "ply-head num ply-owner-{ply_owner(ply, mover)}", title: "Ply {ply + 1}: {ply_title(ply)}", "P{ply + 1}" }
                                                            }
                                                            span { class: "muted ply-label", "Score" }
                                                            for ply in 0..num_plies {
                                                                span { key: "s{ply}", class: "num", title: "Ply {ply + 1}: {ply_title(ply)}, average score",
                                                                    if let Some(stat) = play.plies.get(ply) { "{stat.score:.1}" }
                                                                }
                                                            }
                                                            span { class: "muted ply-label", "Bingo" }
                                                            for ply in 0..num_plies {
                                                                span { key: "b{ply}", class: "num muted", title: "Ply {ply + 1}: {ply_title(ply)}, average bingo percentage",
                                                                    if let Some(stat) = play.plies.get(ply) { "{stat.bingo:.1}%" }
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
                }
                div { class: "report-detail-foot muted small",
                    span {
                        "Top {turn.plays.len().min(SHOWN_PLAYS)} of the {turn.plays.len()} plays kept"
                        if let Some(rank) = played_rank { " · played ranked {rank}" }
                        if let Some(iterations) = iterations { " · best ran {iterations} iterations" }
                    }
                    if tab.is_some() || !game.path.is_empty() {
                        button {
                            class: "link-button",
                            r#type: "button",
                            title: "Open the game at this turn, with its analysis",
                            onclick: move |_| state.open_run_turn(run, index, Some((event, engine_tab))),
                            "Open at this turn ›"
                        }
                    }
                }
            }
        }
    }
}

/// A small board: the position before the turn with one play on it, the
/// play made in amber or another of the turn's plays in green.
#[component]
fn MiniBoard(record: GameRecord, event: usize, play: String, made: bool) -> Element {
    let Ok(position) = record.position(event) else {
        return rsx! {
            p { class: "muted small report-no-board", "The board isn't available for this turn." }
        };
    };
    let layout = BoardLayout::standard();
    let dim = position.dim();
    let placed: HashMap<(usize, usize), String> = typed_placement_squares(&position, &play)
        .unwrap_or_default()
        .into_iter()
        .map(|(row, col, letter)| ((row, col), letter))
        .collect();
    let (placed_class, label) = if made {
        (
            "rb-sq tile played",
            format!("Board before the turn, with {play} as played"),
        )
    } else {
        (
            "rb-sq tile other",
            format!("Board before the turn, with {play} instead of the play made"),
        )
    };
    rsx! {
        div { class: "report-board", style: "--dim: {dim};", role: "img", "aria-label": "{label}",
            for row in 0..dim {
                for col in 0..dim {
                    {
                        let tile = position.tile(row, col).cloned();
                        let bonus = if dim == 15 { layout.bonus(row, col) } else { Bonus::None };
                        let bonus_class = match bonus {
                            Bonus::TripleWord => "tw",
                            Bonus::DoubleWord => "dw",
                            Bonus::TripleLetter => "tl",
                            Bonus::DoubleLetter => "dl",
                            Bonus::None => "",
                        };
                        let (class, letter) = if let Some(tile) = tile {
                            ("rb-sq tile".to_string(), tile.letter.clone())
                        } else if let Some(letter) = placed.get(&(row, col)) {
                            (placed_class.to_string(), letter.clone())
                        } else {
                            (format!("rb-sq {bonus_class}"), String::new())
                        };
                        let shown = letter.to_uppercase();
                        rsx! {
                            div { key: "{row}-{col}", class: "{class}", "{shown}" }
                        }
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn turn(kind: &str, grade: &str, rank: usize, gap: Option<f64>) -> ReportTurn {
        ReportTurn {
            kind: kind.into(),
            grade: grade.into(),
            best: ReportMove {
                text: "8D BEST".into(),
                ..ReportMove::default()
            },
            played: ReportMove {
                text: if rank == 1 { "8D BEST" } else { "8D OTHER" }.into(),
                rank: Some(rank),
                gap,
                ..ReportMove::default()
            },
            ..ReportTurn::default()
        }
    }

    #[test]
    fn the_brilliancy_metric_is_the_gap_of_a_sims_optimal_play() {
        // An optimal play near the mark, though not graded great, is
        // listed, the best or not.
        assert_eq!(
            brilliancy_gap(&turn("sim", "optimal", 2, Some(6.0))),
            Some(6.0)
        );
        assert_eq!(
            brilliancy_gap(&turn("sim", "optimal", 1, Some(8.5))),
            Some(8.5)
        );
        // A mistake, or not a sim: no metric.
        assert_eq!(brilliancy_gap(&turn("sim", "small", 3, Some(12.0))), None);
        assert_eq!(brilliancy_gap(&turn("peg", "optimal", 1, Some(12.0))), None);
        // A report from before the metric was kept: the grade's least.
        assert_eq!(
            brilliancy_gap(&turn("sim", "brilliant", 1, None)),
            Some(20.0)
        );
        assert_eq!(brilliancy_gap(&turn("sim", "great", 1, None)), Some(10.0));
        assert_eq!(brilliancy_gap(&turn("sim", "optimal", 1, None)), None);
    }
}
