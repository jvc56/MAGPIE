//! One player's analysis report, the Summary tab's body (summary.rs): their
//! totals over the games, then a row per game that opens to its turns, each
//! of which opens to its board and its sim's plays; then their biggest
//! mistakes and their brilliancies, each a link to its turn in the table.

use crate::components::summary::{player_games, state_text, PlayerGame};
use crate::folder_run::{FolderRun, RunGameState};
use crate::game_analysis::Grade;
use crate::game_tabs::{TabId, TabKind};
use crate::report::{ReportMove, ReportTurn};
use crate::state::{AnalysisKind, AppState};
use dioxus::prelude::*;
use magpie_client::types::{typed_placement_squares, BoardLayout, Bonus, GameRecord};
use std::collections::{HashMap, HashSet};

/// How many mistakes the Biggest mistakes list has, at most.
const LISTED_MISTAKES: usize = 10;

/// How many of a turn's plays its detail lists, best first; the play made
/// is listed too when it ranks lower.
const SHOWN_PLAYS: usize = 8;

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
}

/// A game of the run with nothing for the player yet: waiting, running or
/// failed.
#[derive(Clone, Debug, PartialEq)]
struct PendingGame {
    index: usize,
    name: String,
    state: RunGameState,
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
    let records: Signal<HashMap<TabId, GameRecord>> = use_signal(HashMap::new);
    let (games, pending) = report_games(&run, &player);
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
    let eql = sum(|part| part.eql);
    let aeql = sum(|part| part.aeql);
    let missed = sum(|part| part.missed_bingos as f64);
    let figures: Vec<(&str, String, String, &str)> = vec![
        ("Games", format!("{}", games.len()), String::new(), "Games with this player's moves analyzed"),
        ("Turns", format!("{turns}"), format!("{:.1} a game", turns as f64 / count), "Their turns analyzed"),
        ("Mistake index", format!("{:.2}", mi / count), format!("a game · {:.2} a turn", per_turn(mi)), "Mistake index: 0.2 for a small mistake, 0.5 for a medium one, 1 for a large one"),
        ("Win % lost", format!("{:.2}", wpl / count), format!("a game · {:.2} a turn", per_turn(wpl)), "Win % lost against the best play"),
        ("Equity lost", format!("{:.2}", eql / count), format!("a game · {:.2} a turn", per_turn(eql)), "Equity lost against the best play"),
        ("Adj. equity lost", format!("{:.2}", aeql / count), format!("a game · {:.2} a turn", per_turn(aeql)), "Equity lost, or where a play kept more equity than the best but less win %, the win % it lost at 2.26 points a percent"),
        ("Bingos missed", format!("{missed:.0}"), format!("of {turns} turns"), "Turns where the best play was a bingo and no bingo was played"),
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
                .filter(|turn| is_brilliancy(turn))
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
        (second.2.grade == "brilliant")
            .cmp(&(first.2.grade == "brilliant"))
            .then(
                ahead(&second.2, &second.3)
                    .unwrap_or(0.0)
                    .total_cmp(&ahead(&first.2, &first.3).unwrap_or(0.0)),
            )
    });

    rsx! {
        section { class: "report-figs", "aria-label": "{player}'s totals",
            for (label, value, detail, about) in figures {
                div { key: "{label}", class: "report-fig", title: "{about}",
                    span { class: "report-fig-label", "{label}" }
                    b { "{value}" }
                    if !detail.is_empty() {
                        small { "{detail}" }
                    }
                }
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
                        th { "Game" }
                        th { "Opponent" }
                        th { class: "number", "Turns" }
                        th { class: "number", title: "Mistake index", "MI" }
                        th { class: "number", "W% lost" }
                        th { class: "number", "per turn" }
                        th { class: "number", title: "Adjusted equity lost", "Adj eq lost" }
                        th { class: "number", "per turn" }
                        th { class: "number", title: "Turns where the best play was a bingo and no bingo was played", "Bingos missed" }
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
                                    td { class: "report-game-name",
                                        b { "{game.name}" }
                                        if !game.lexicon.is_empty() {
                                            span { class: "muted small", " {game.lexicon}" }
                                        }
                                    }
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
                                        td { colspan: "10",
                                            TurnTable { game: game.clone(), turns: listed, open, mistakes_only, records }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    for game in pending {
                        tr { key: "pending-{game.index}", class: "report-pending",
                            td { class: "caret-cell" }
                            td { "{game.name}" }
                            td { colspan: "8",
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
                p { class: "muted report-hint", "{player}'s costliest turns by win % lost. Click one to open it in the table." }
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
                                            span { class: "number", "{turn.eql:.1}" }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            section { class: "summary-section",
                h3 { "Brilliancies" }
                p { class: "muted report-hint",
                    "The sim's best play, found though score and leave alone had it 10 points behind (!) or 20 (!!)."
                }
                if brilliancies.is_empty() {
                    p { class: "muted report-none", "No brilliancies." }
                } else {
                    div { class: "report-list-head", "aria-hidden": "true",
                        span {}
                        span {}
                        span { "Play" }
                        span { "Next best play" }
                        span { class: "number", "W% ahead" }
                        span { class: "number", "Win %" }
                    }
                    ol { class: "report-list",
                        for (rank, (index, name, turn, next)) in brilliancies.into_iter().enumerate() {
                            {
                                let grade = grade_of(&turn);
                                let by = ahead(&turn, &next);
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
    game: ReportGame,
    turns: Vec<ReportTurn>,
    open: Signal<HashSet<String>>,
    mistakes_only: Signal<bool>,
    records: Signal<HashMap<TabId, GameRecord>>,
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
                    th { class: "number", "Eq lost" }
                    th { class: "number", title: "Adjusted equity lost", "Adj eq lost" }
                }
            }
            tbody {
                if turns.is_empty() {
                    tr { td { colspan: "10", class: "muted", "No mistakes in this game." } }
                }
                for turn in turns {
                    {
                        let key = turn_key(game.index, turn.event);
                        let is_open = open_now.contains(&key);
                        let grade = grade_of(&turn);
                        let endgame = turn.kind == "endgame";
                        let none_lost = turn.wpl < 0.005 && turn.eql < 0.005;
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
                                    if turn.best.text == turn.played.text {
                                        span { class: "muted", "same" }
                                    } else {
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
                                    td { class: "number muted", "—" }
                                } else {
                                    td { class: if none_lost { "number muted" } else { "number" }, "{turn.wpl:.2}" }
                                    td { class: if none_lost { "number muted" } else { "number" }, "{turn.eql:.1}" }
                                    td { class: if none_lost { "number muted" } else { "number" }, "{turn.aeql:.1}" }
                                }
                            }
                            if is_open {
                                tr { key: "{key}-detail", class: "report-detail",
                                    td { colspan: "10",
                                        TurnDetail { turn: turn.clone(), tab: game.tab, records }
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

/// A turn opened: the board before it with the play made and the best, the
/// two side by side with what was lost, and the plays the analysis kept.
#[component]
fn TurnDetail(
    turn: ReportTurn,
    tab: Option<TabId>,
    records: Signal<HashMap<TabId, GameRecord>>,
) -> Element {
    let state = use_context::<AppState>();
    let (held, source) = tab.map_or((None, None), |tab| tab_game(&state, tab));
    let cached = tab.and_then(|tab| records.read().get(&tab).cloned());
    let record = held.or(cached);
    // A game restored but not shown yet is read once, for its boards.
    let needs = record.is_none().then_some(()).and(tab.zip(source));
    let _load = use_resource(move || {
        let needs = needs.clone();
        let engine = state.engine.peek().clone();
        let mut records = records;
        async move {
            let (tab, (gcg, lexicon)) = needs?;
            let record = engine?.import_gcg(&gcg, &lexicon, None).await.ok()?;
            records.write().insert(tab, record);
            Some(())
        }
    });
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
                        MiniBoard { record: record.clone(), event, played: turn.played.text.clone(), best: turn.best.text.clone() }
                        div { class: "report-board-key muted small",
                            span { class: "key-played" }
                            " Played "
                            span { class: "key-best" }
                            " Best"
                        }
                    },
                    None if tab.is_some() => rsx! {
                        p { class: "muted small report-no-board", "Reading the game…" }
                    },
                    None => rsx! {
                        p { class: "muted small report-no-board", "The board isn't available: the game's tab was closed." }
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
                        span { b { "{turn.eql:.1}" } " Eq lost" }
                        span { b { "{turn.aeql:.1}" } " Adj eq lost" }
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
                                    rsx! {
                                        tr { key: "{at}", class,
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
                    if let Some(tab) = tab {
                        button {
                            class: "link-button",
                            r#type: "button",
                            title: "Open the game at this turn, with its analysis",
                            onclick: move |_| state.open_run_game(tab, Some((event, engine_tab))),
                            "Open at this turn ›"
                        }
                    }
                }
            }
        }
    }
}

/// A small board: the position before the turn, the play made on it in
/// amber and the best play outlined in green (where both put a tile, the
/// best's letter in the corner).
#[component]
fn MiniBoard(record: GameRecord, event: usize, played: String, best: String) -> Element {
    let Ok(position) = record.position(event) else {
        return rsx! {
            p { class: "muted small report-no-board", "The board isn't available for this turn." }
        };
    };
    let layout = BoardLayout::standard();
    let dim = position.dim();
    let squares = |text: &str| -> HashMap<(usize, usize), String> {
        typed_placement_squares(&position, text)
            .unwrap_or_default()
            .into_iter()
            .map(|(row, col, letter)| ((row, col), letter))
            .collect()
    };
    let played_at = squares(&played);
    let best_at = if best == played {
        HashMap::new()
    } else {
        squares(&best)
    };
    let label = format!("Board before {played}: played in amber, best {best} outlined in green");
    rsx! {
        div { class: "report-board", style: "--dim: {dim};", role: "img", "aria-label": "{label}",
            for row in 0..dim {
                for col in 0..dim {
                    {
                        let tile = position.tile(row, col).cloned();
                        let mine = played_at.get(&(row, col)).cloned();
                        let theirs = best_at.get(&(row, col)).cloned();
                        let bonus = if dim == 15 { layout.bonus(row, col) } else { Bonus::None };
                        let bonus_class = match bonus {
                            Bonus::TripleWord => "tw",
                            Bonus::DoubleWord => "dw",
                            Bonus::TripleLetter => "tl",
                            Bonus::DoubleLetter => "dl",
                            Bonus::None => "",
                        };
                        let (class, letter, corner) = if let Some(tile) = tile {
                            ("rb-sq tile".to_string(), tile.letter.clone(), None)
                        } else if let Some(letter) = mine {
                            let same_best = theirs.as_ref().is_some_and(|best| best.eq_ignore_ascii_case(&letter));
                            let corner = theirs.filter(|best| !best.eq_ignore_ascii_case(&letter));
                            let class = if same_best || best == played { "rb-sq tile played isbest" } else { "rb-sq tile played" };
                            (class.to_string(), letter, corner)
                        } else if let Some(letter) = theirs {
                            ("rb-sq ghost".to_string(), letter, None)
                        } else {
                            (format!("rb-sq {bonus_class}"), String::new(), None)
                        };
                        let shown = letter.to_uppercase();
                        rsx! {
                            div { key: "{row}-{col}", class: "{class}",
                                "{shown}"
                                if let Some(corner) = corner {
                                    em { "{corner.to_uppercase()}" }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
