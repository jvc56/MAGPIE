//! One player's analysis report, the Summary tab's body (summary.rs): their
//! totals over the games, then a row per game that opens to its turns, each
//! of which opens to its board and its sim's plays; then their biggest
//! mistakes and their brilliancies, each a link to its turn in the table.

use crate::components::choices::{ply_owner, ply_title, SortHeader};
use crate::components::side::{set_letters, unseen_body};
use crate::components::summary::{player_games, state_text, PlayerGame};
use crate::folder_run::{FolderRun, RunGameState};
use crate::game_analysis::Grade;
use crate::game_tabs::{RunId, TabId, TabKind};
use crate::notation::Notation;
use crate::report::{ReportMove, ReportTurn};
use crate::state::{AnalysisKind, AppState};
use dioxus::prelude::*;
use magpie_client::types::{
    split_letters, typed_placement_squares, BoardLayout, Bonus, GameRecord,
};
use std::collections::{HashMap, HashSet};

/// How many mistakes the Biggest mistakes list has, at most.
const LISTED_MISTAKES: usize = 10;

/// What the Biggest mistakes list goes by: the equity lost (at first) or
/// the win % lost, the other breaking ties.
#[derive(Clone, Copy, Debug, PartialEq)]
enum MistakeSort {
    Equity,
    Win,
}

/// The biggest mistakes first, by `by`.
fn sort_mistakes<T>(mistakes: &mut [T], by: MistakeSort, turn: impl Fn(&T) -> &ReportTurn) {
    mistakes.sort_by(|first, second| {
        let (first, second) = (turn(first), turn(second));
        let equity = second.aeql.total_cmp(&first.aeql);
        let win = second.wpl.total_cmp(&first.wpl);
        match by {
            MistakeSort::Equity => equity.then(win),
            MistakeSort::Win => win.then(equity),
        }
    });
}

/// How many plays the Brilliancies list has, at most: the brilliancies
/// and the plays that came closest.
const LISTED_BRILLIANCIES: usize = 10;

/// How a brilliancy is found, behind the Brilliancies heading's ?.
const BRILLIANCY_RULE: &str = n!("A brilliancy is a play the analysis found optimal (a sim's or pre-endgame solve's best, or within 0.25% win of it; an endgame's best, losing no spread) that scoring and leave alone put well behind: 10 or more equity behind the best play by plain static equity (score and leave, without PAT or dynamic leaves; in an endgame, score and going out's bonus) is great (!), 20 or more brilliant (!!).");

/// How many of a turn's plays its detail lists, best first; the play made
/// is listed too when it ranks lower.
const SHOWN_PLAYS: usize = 10;

/// A phony's word and its *, as the history marks them.
const PHONY_TITLE: &str = n!("A phony, challenged off: it scored nothing");

/// What a table's Eq lost is: analyze.c's adjusted equity lost.
const ADJUSTED_ABOUT: &str = n!("Equity lost against the best play (in an endgame, the spread lost), or where a sim's play kept more equity than the best but less win %, the win % it lost at 2.26 points a percent");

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
    /// Every turn the report has, both players', for its win % graph.
    all_turns: Vec<ReportTurn>,
    /// Its players, the first first.
    players: [String; 2],
    tab: Option<TabId>,
    /// Its file, read for its boards when its tab was closed.
    path: String,
}

impl ReportGame {
    fn game_ref(&self) -> GameRef {
        GameRef {
            index: self.index,
            name: self.name.clone(),
            lexicon: self.lexicon.clone(),
            tab: self.tab,
            path: self.path.clone(),
        }
    }
}

/// What a turn's row needs of its game: its place in the run, its name,
/// and where to read its boards from.
#[derive(Clone, Debug, PartialEq)]
struct GameRef {
    index: usize,
    name: String,
    lexicon: String,
    tab: Option<TabId>,
    /// Its file, read for its boards when its tab was closed.
    path: String,
}

/// A column of a turns table, to sort it by. `Order` is the games' order
/// in the run, then the turns'.
#[derive(Clone, Copy, Debug, PartialEq)]
enum TurnSort {
    Order,
    Game,
    Turn,
    Bag,
    Rack,
    Played,
    Best,
    Grade,
    Wpl,
    Eql,
}

/// Sorts a turns table's `rows` by `column`, ties in the run's order
/// either way.
fn sort_turns(rows: &mut [(GameRef, ReportTurn)], column: TurnSort, descending: bool) {
    rows.sort_by(|(first_game, first), (second_game, second)| {
        let ordering = match column {
            TurnSort::Order => std::cmp::Ordering::Equal,
            TurnSort::Game => first_game
                .name
                .to_lowercase()
                .cmp(&second_game.name.to_lowercase()),
            TurnSort::Turn => first.turn.cmp(&second.turn),
            TurnSort::Bag => first.bag.cmp(&second.bag),
            TurnSort::Rack => first.rack.cmp(&second.rack),
            TurnSort::Played => first.played.shown_text().cmp(second.played.shown_text()),
            TurnSort::Best => first.best.text.cmp(&second.best.text),
            // Best grade first; a turn not graded after every grade.
            TurnSort::Grade => match (grade_of(first), grade_of(second)) {
                (Some(one), Some(other)) => one.cmp(&other),
                (one, other) => one.is_none().cmp(&other.is_none()),
            },
            TurnSort::Wpl => first.wpl.total_cmp(&second.wpl),
            TurnSort::Eql => first.aeql.total_cmp(&second.aeql),
        };
        let ordering = if descending {
            ordering.reverse()
        } else {
            ordering
        };
        ordering
            .then(first_game.index.cmp(&second_game.index))
            .then(first.event.cmp(&second.event))
    });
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

/// A turn's brilliancy metric: for a play graded optimal (the best or
/// not), how far behind the best by score and leave alone it was, in
/// points. A report from before the metric was kept gives a brilliancy its
/// grade's least.
fn brilliancy_gap(turn: &ReportTurn) -> Option<f64> {
    let optimal = matches!(turn.grade.as_str(), "optimal" | "great" | "brilliant");
    match turn.played.gap {
        Some(gap) if optimal => Some(gap),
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
                let mut all_turns = report.turns.clone();
                all_turns.sort_by_key(|turn| turn.event);
                let players = [0, 1].map(|seat| {
                    if game.players[seat].is_empty() {
                        report.players[seat].clone()
                    } else {
                        game.players[seat].clone()
                    }
                });
                games.push(ReportGame {
                    index,
                    name: game.name.clone(),
                    opponent,
                    lexicon: report.lexicon.clone(),
                    part,
                    turns,
                    all_turns,
                    players,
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
    // The turns in one list, over every game, rather than under each.
    let mut flat = use_signal(|| false);
    let game_sort = use_signal(|| (GameSort::Order, false));
    let turn_sort = use_signal(|| (TurnSort::Order, false));
    let mut brilliancy_help = use_signal(|| false);
    let mut mistake_sort = use_signal(|| MistakeSort::Equity);
    let records: Signal<HashMap<usize, GameRecord>> = use_signal(HashMap::new);
    // The turn a game's win % graph points at: its game and event.
    let graph_hover = use_signal(|| None::<(usize, usize)>);
    let state = use_context::<AppState>();
    let shows_graph = state.settings.read().win_graph_report;
    let run_id = run.id;
    let (mut games, pending) = report_games(&run, &player);
    // Each game's moves in its own lexicon's notation, by its place in the
    // run.
    let notations: HashMap<usize, Notation> = games
        .iter()
        .map(|game| (game.index, state.notation_for(&game.lexicon)))
        .collect();
    let notation_of = |index: usize| notations.get(&index).copied().unwrap_or_default();
    let (sort_column, descending) = *game_sort.read();
    sort_games(&mut games, sort_column, descending);
    if games.is_empty() {
        if !pending.is_empty() {
            return rsx! {};
        }
        return rsx! {
            p { class: "muted report-empty", {tr!("No game of {player}'s is analyzed yet.", player)} }
        };
    }
    let open_now = open.read().clone();
    let only = *mistakes_only.read();
    let one_list = *flat.read();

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
    let decimal = crate::i18n::decimal;
    let figures: Vec<(&str, String, String, String, &str)> = vec![
        (tr!("Mistake index"), decimal(mi / count, 2), decimal(per_turn(mi), 2), decimal(mi, 2), tr!("Mistake index: 0.2 for an inaccuracy, 0.5 for a mistake, 1 for a blunder")),
        (tr!("Win % lost"), decimal(wpl / count, 2), decimal(per_turn(wpl), 2), decimal(wpl, 2), tr!("Win % lost against the best play")),
        (tr!("Equity lost"), decimal(aeql / count, 2), decimal(per_turn(aeql), 2), decimal(aeql, 1), crate::i18n::text(ADJUSTED_ABOUT)),
        (tr!("Bingos missed"), decimal(missed / count, 2), crate::i18n::percent(&format!("{:.1}", per_turn(missed) * 100.0)), decimal(missed, 0), tr!("Turns where the best play was a bingo and no bingo was played: per game, the share of turns, and in all")),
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
        .filter(|(index, _)| one_list || open_now.contains(&game_key(*index)))
        .count();
    // The one list's rows, sorted as its headings say.
    let flat_rows: Vec<(GameRef, ReportTurn)> = if one_list {
        let mut rows: Vec<(GameRef, ReportTurn)> = games
            .iter()
            .flat_map(|game| {
                let game_ref = game.game_ref();
                game.turns
                    .iter()
                    .filter(|turn| !only || is_mistake(turn))
                    .map(move |turn| (game_ref.clone(), turn.clone()))
            })
            .collect();
        let (column, descending) = *turn_sort.read();
        sort_turns(&mut rows, column, descending);
        rows
    } else {
        Vec::new()
    };
    let count_text = if only {
        trn!(
            "{listed} of {n} mistake listed",
            "{listed} of {n} mistakes listed",
            shown_turns.len(),
            listed
        )
    } else {
        trn!(
            "{listed} of {n} turn listed",
            "{listed} of {n} turns listed",
            all_turns.len(),
            listed
        )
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
    let by = *mistake_sort.read();
    sort_mistakes(&mut mistakes, by, |mistake| &mistake.2);
    mistakes.truncate(LISTED_MISTAKES);
    // Every missed bingo, in the Biggest mistakes list's order.
    let mut missed_bingos: Vec<(usize, String, ReportTurn)> = games
        .iter()
        .flat_map(|game| {
            game.turns
                .iter()
                .filter(|turn| turn.is_missed_bingo())
                .map(move |turn| (game.index, game.name.clone(), turn.clone()))
        })
        .collect();
    sort_mistakes(&mut missed_bingos, by, |missed| &missed.2);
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
                        .find(|play| !play.is_play_made(&turn.played))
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
        section { class: "report-figs", "aria-label": tr!("{player}'s totals, per game and per turn", player),
            span { class: "report-fig-head report-fig-corner" }
            for (label, _, _, _, about) in figures.iter() {
                span { key: "head-{label}", class: "report-fig-head", title: "{about}", "{label}" }
            }
            span { class: "report-fig-row", title: tr!("Each figure's average over the games"),
                // i18n: A row heading: each figure's average a game.
                {tr!("per Game")}
                small { {trn!("{n} game", "{n} games", games_count)} }
            }
            for (label, game, _, _, about) in figures.iter() {
                b { key: "game-{label}", class: "report-fig-value", title: "{about}", "{game}" }
            }
            span { class: "report-fig-row turn", title: tr!("Each figure's average over the turns"),
                // i18n: A row heading: each figure's average a turn.
                {tr!("per Turn")}
                small { {trn!("{n} turn", "{n} turns", turns)} }
            }
            for (label, _, turn, _, about) in figures.iter() {
                b { key: "turn-{label}", class: "report-fig-value turn", title: "{about}", "{turn}" }
            }
            span { class: "report-fig-row total", title: tr!("Each figure over all the games"),
                // i18n: A row heading: each figure over all the games.
                {trc!("row heading", "Total")}
                small { {trn!("{n} game", "{n} games", games_count)} }
            }
            for (label, _, _, total, about) in figures.iter() {
                b { key: "total-{label}", class: "report-fig-value total", title: "{about}", "{total}" }
            }
        }
        section { class: "summary-section report-games",
            h3 { if one_list { {tr!("Turns")} } else { {tr!("Games")} } }
            div { class: "report-bar",
                div { class: "segmented", role: "group", "aria-label": tr!("How the turns are listed"),
                    button {
                        r#type: "button",
                        class: if !one_list { "active" } else { "" },
                        "aria-pressed": !one_list,
                        title: tr!("A row a game, each opening to its turns"),
                        onclick: move |_| flat.set(false),
                        {tr!("By game")}
                    }
                    button {
                        r#type: "button",
                        class: if one_list { "active" } else { "" },
                        "aria-pressed": one_list,
                        title: tr!("Every game's turns in one table, to sort them all by a column"),
                        onclick: move |_| flat.set(true),
                        {tr!("One list")}
                    }
                }
                div { class: "segmented", role: "group", "aria-label": tr!("Turns listed"),
                    button {
                        r#type: "button",
                        class: if !only { "active" } else { "" },
                        "aria-pressed": !only,
                        onclick: move |_| mistakes_only.set(false),
                        {tr!("All turns")}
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
                        {tr!("Mistakes only")}
                    }
                }
                button { r#type: "button", onclick: move |_| open.write().clear(), {tr!("Collapse all")} }
                span { class: "muted report-count", "aria-live": "polite", "{count_text}" }
            }
            if one_list {
                TurnTable { run: run_id, rows: flat_rows, open, mistakes_only, records, sort: turn_sort, show_game: !single, hovered: graph_hover }
            } else {
            table { class: "summary-table report-table",
                thead {
                    tr {
                        th { class: "caret-cell" }
                        SortHeader { label: "#", column: GameSort::Order, sort: game_sort, class: "number", title: tr!("The games in the order their files were made, oldest first") }
                        SortHeader { label: trc!("column heading", "Game"), column: GameSort::Game, sort: game_sort, class: "", title: "" }
                        SortHeader { label: trc!("column heading", "Lexicon"), column: GameSort::Lexicon, sort: game_sort, class: "", title: "" }
                        SortHeader { label: trc!("column heading", "Opponent"), column: GameSort::Opponent, sort: game_sort, class: "", title: "" }
                        SortHeader { label: trc!("column heading", "Turns"), column: GameSort::Turns, sort: game_sort, class: "number", title: "", high_first: true }
                        // i18n: Short for "Mistake index".
                        SortHeader { label: trc!("column heading", "MI"), column: GameSort::Mi, sort: game_sort, class: "number", title: tr!("Mistake index"), high_first: true }
                        // i18n: Short for "Win % lost".
                        SortHeader { label: trc!("column heading", "W% lost"), column: GameSort::Wpl, sort: game_sort, class: "number", title: "", high_first: true }
                        // i18n: Under a total: its average a turn.
                        SortHeader { label: trc!("column heading", "per turn"), column: GameSort::WplTurn, sort: game_sort, class: "number", title: tr!("Win % lost per turn"), high_first: true }
                        // i18n: Short for "Equity lost".
                        SortHeader { label: trc!("column heading", "Eq lost"), column: GameSort::Eql, sort: game_sort, class: "number", title: crate::i18n::text(ADJUSTED_ABOUT), high_first: true }
                        SortHeader { label: trc!("column heading", "per turn"), column: GameSort::EqlTurn, sort: game_sort, class: "number", title: tr!("Equity lost per turn"), high_first: true }
                        SortHeader { label: trc!("column heading", "Bingos missed"), column: GameSort::Missed, sort: game_sort, class: "number", title: tr!("Turns where the best play was a bingo and no bingo was played"), high_first: true }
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
                            let game_ref = game.game_ref();
                            let mut listed: Vec<(GameRef, ReportTurn)> = game
                                .turns
                                .iter()
                                .filter(|turn| !only || is_mistake(turn))
                                .map(|turn| (game_ref.clone(), turn.clone()))
                                .collect();
                            let (column, descending) = *turn_sort.read();
                            sort_turns(&mut listed, column, descending);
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
                                            "aria-label": if is_open { tr!("Close {game}", game = game.name) } else { tr!("Open {game}", game = game.name) },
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
                                    td { class: "number", {crate::i18n::decimal(part.mi, 1)} }
                                    td { class: "number", {crate::i18n::decimal(part.wpl, 2)} }
                                    td { class: "number muted", {crate::i18n::decimal(part.wpl / part.turns.max(1) as f64, 2)} }
                                    td { class: "number", {crate::i18n::decimal(part.aeql, 1)} }
                                    td { class: "number muted", {crate::i18n::decimal(part.aeql / part.turns.max(1) as f64, 2)} }
                                    td { class: "number", "{part.missed_bingos}" }
                                }
                                if is_open {
                                    tr { key: "{key}-turns", class: "report-nest",
                                        td { colspan: "12",
                                            TurnTable { run: run_id, rows: listed, open, mistakes_only, records, sort: turn_sort, show_game: false, hovered: graph_hover }
                                            if shows_graph {
                                            ReportGraph {
                                                game: game_ref.clone(),
                                                all_turns: game.all_turns.clone(),
                                                own: game.turns.clone(),
                                                players: game.players.clone(),
                                                records,
                                                open,
                                                mistakes_only,
                                                hovered: graph_hover,
                                            }
                                            } else {
                                                // Hidden, only its heading, with
                                                // Show: the game isn't read.
                                                crate::win_graph::WinGraph {
                                                    turns: Vec::new(),
                                                    names: game.players.clone(),
                                                    report: true,
                                                    onhover: move |_| {},
                                                    onpick: move |_| {},
                                                }
                                            }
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
        }
        div { class: "report-lists",
            section { class: "summary-section",
                h3 { {tr!("Biggest mistakes")} }
                if mistakes.is_empty() {
                    p { class: "muted report-none", {tr!("No mistakes.")} }
                } else {
                    // Its order, by the equity lost or the win %: the
                    // figure's heading, its arrow on the one it goes by.
                    div { class: "report-list-head",
                        span { "aria-hidden": "true" }
                        span { "aria-hidden": "true" }
                        span { "aria-hidden": "true", {trc!("column heading", "Mistake")} }
                        span { "aria-hidden": "true", {trc!("column heading", "Best play")} }
                        for (column, label, about) in [
                            (MistakeSort::Win, trc!("column heading", "W% lost"), tr!("Biggest by win % lost")),
                            (MistakeSort::Equity, trc!("column heading", "Eq lost"), tr!("Biggest by equity lost")),
                        ]
                        {
                            span { key: "{label}", class: "number",
                                button {
                                    class: if by == column { "sort-header sorted" } else { "sort-header" },
                                    r#type: "button",
                                    title: "{about}",
                                    "aria-pressed": if by == column { "true" } else { "false" },
                                    onclick: move |_| mistake_sort.set(column),
                                    if by == column { "{label} ▾" } else { "{label}" }
                                }
                            }
                        }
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
                                            title: tr!("Open this turn in the table"),
                                            onclick: move |_| show_turn(open, mistakes_only, index, &shown),
                                            span { class: "muted number", "{rank + 1}" }
                                            GradeMark { grade }
                                            span { class: "report-list-play",
                                                PlayText { play: turn.played.clone(), notation: notation_of(index) }
                                                span { class: "muted small", if single { {tr!("Turn {turn}", turn = turn.turn)} } else { {tr!("{game}, turn {turn}", game = name, turn = turn.turn)} } }
                                            }
                                            span { class: "report-list-alt",
                                                PlayText { play: turn.best.clone(), notation: notation_of(index) }
                                            }
                                            span { class: "number", {crate::i18n::decimal(turn.wpl, 2)} }
                                            span { class: "number", {crate::i18n::decimal(turn.aeql, 1)} }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            section { class: "summary-section",
                h3 { {tr!("Missed bingos")} }
                if missed_bingos.is_empty() {
                    p { class: "muted report-none", {tr!("No bingos missed.")} }
                } else {
                    div { class: "report-list-head", "aria-hidden": "true",
                        span {}
                        span {}
                        span { {trc!("column heading", "Played")} }
                        span { {trc!("column heading", "Bingo missed")} }
                        span { class: "number", {trc!("column heading", "W% lost")} }
                        span { class: "number", {trc!("column heading", "Eq lost")} }
                    }
                    ol { class: "report-list",
                        for (rank, (index, name, turn)) in missed_bingos.into_iter().enumerate() {
                            {
                                let grade = grade_of(&turn);
                                let shown = turn.clone();
                                rsx! {
                                    li { key: "{index}-{turn.event}",
                                        button {
                                            r#type: "button",
                                            title: tr!("Open this turn in the table"),
                                            onclick: move |_| show_turn(open, mistakes_only, index, &shown),
                                            span { class: "muted number", "{rank + 1}" }
                                            GradeMark { grade }
                                            span { class: "report-list-play",
                                                PlayText { play: turn.played.clone(), notation: notation_of(index) }
                                                span { class: "muted small", if single { {tr!("Turn {turn}", turn = turn.turn)} } else { {tr!("{game}, turn {turn}", game = name, turn = turn.turn)} } }
                                            }
                                            span { class: "report-list-alt",
                                                PlayText { play: turn.best.clone(), notation: notation_of(index) }
                                            }
                                            span { class: "number", {crate::i18n::decimal(turn.wpl, 2)} }
                                            span { class: "number", {crate::i18n::decimal(turn.aeql, 1)} }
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
                    {tr!("Brilliancies")}
                    button {
                        r#type: "button",
                        class: if *brilliancy_help.read() { "info-tip open" } else { "info-tip" },
                        "aria-label": tr!("How brilliancies are found"),
                        "aria-expanded": if *brilliancy_help.read() { "true" } else { "false" },
                        title: crate::i18n::text(BRILLIANCY_RULE),
                        onclick: move |_| brilliancy_help.toggle(),
                        "?"
                    }
                }
                if *brilliancy_help.read() {
                    p { class: "muted report-hint", {crate::i18n::text(BRILLIANCY_RULE)} }
                }
                if !brilliancies.is_empty() && brilliant_count == 0 {
                    p { class: "muted report-hint", {tr!("No brilliancies were found; these plays came closest.")} }
                } else if !brilliancies.is_empty() && brilliant_count < brilliancies.len() {
                    p { class: "muted report-hint", {tr!("The plays without a mark came close.")} }
                }
                if brilliancies.is_empty() {
                    p { class: "muted report-none", {tr!("No brilliancies.")} }
                } else {
                    div { class: "report-list-head brilliancy-list", "aria-hidden": "true",
                        span {}
                        span {}
                        span { {trc!("column heading", "Play")} }
                        span { {trc!("column heading", "Next best play")} }
                        // i18n: Short for "Equity behind".
                        span { class: "number", title: tr!("How far behind the best static play it was, in static equity (score and leave)"), {trc!("column heading", "Eq behind")} }
                    }
                    ol { class: "report-list brilliancy-list",
                        for (rank, (index, name, turn, next)) in brilliancies.into_iter().enumerate() {
                            {
                                let grade = grade_of(&turn).filter(|_| is_brilliancy(&turn));
                                let gap = brilliancy_gap(&turn);
                                let shown = turn.clone();
                                rsx! {
                                    li { key: "{index}-{turn.event}",
                                        button {
                                            r#type: "button",
                                            title: tr!("Open this turn in the table"),
                                            onclick: move |_| show_turn(open, mistakes_only, index, &shown),
                                            span { class: "muted number", "{rank + 1}" }
                                            GradeMark { grade }
                                            span { class: "report-list-play",
                                                PlayText { play: turn.played.clone(), notation: notation_of(index) }
                                                span { class: "muted small", if single { {tr!("Turn {turn}", turn = turn.turn)} } else { {tr!("{game}, turn {turn}", game = name, turn = turn.turn)} } }
                                            }
                                            span { class: "report-list-alt",
                                                if let Some(next) = next {
                                                    PlayText { play: next, notation: notation_of(index) }
                                                }
                                            }
                                            span { class: if grade.is_some() { "number" } else { "number muted" },
                                                if let Some(gap) = gap { {crate::i18n::decimal(gap, 1)} } else { "—" }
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

/// A play as the report lists it: the move, then its score in the same
/// font (none for an exchange or a pass); a phony in amber with a raised *,
/// as the history has it.
#[component]
fn PlayText(
    play: ReportMove,
    /// The notation of its game's coordinates.
    notation: Notation,
    /// Leaves the score out, for a table that has it in a column.
    #[props(default)]
    no_score: bool,
) -> Element {
    let text = notation.move_text(play.shown_text());
    let score = play.shown_score().filter(|_| !no_score);
    let phony = play.is_phony();
    rsx! {
        span { class: "mono report-play-text",
            if phony {
                span { class: "phony-word", title: crate::i18n::text(PHONY_TITLE), "{text}" }
                span { class: "report-phony-star", title: crate::i18n::text(PHONY_TITLE), "*" }
            } else {
                "{text}"
            }
            if let Some(score) = score { " {score}" }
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

/// Turns, each opening to its board and plays: a game's, or with
/// `show_game`, every game's in one list, with a column for the game.
#[component]
fn TurnTable(
    run: RunId,
    rows: Vec<(GameRef, ReportTurn)>,
    open: Signal<HashSet<String>>,
    mistakes_only: Signal<bool>,
    records: Signal<HashMap<usize, GameRecord>>,
    sort: Signal<(TurnSort, bool)>,
    show_game: bool,
    hovered: Signal<Option<(usize, usize)>>,
) -> Element {
    let state = use_context::<AppState>();
    let open_now = open.read().clone();
    let pointed = *hovered.read();
    let columns = if show_game { "10" } else { "9" };
    rsx! {
        table { class: if show_game { "report-turns one-list" } else { "report-turns" },
            thead {
                tr {
                    th { class: "caret-cell" }
                    if show_game {
                        SortHeader { label: trc!("column heading", "Game"), column: TurnSort::Game, sort, class: "", title: "" }
                    }
                    SortHeader { label: trc!("column heading", "Turn"), column: TurnSort::Turn, sort, class: "number", title: "" }
                    SortHeader { label: trc!("column heading", "Bag"), column: TurnSort::Bag, sort, class: "number", title: tr!("Tiles in the bag"), high_first: true }
                    SortHeader { label: trc!("column heading", "Rack"), column: TurnSort::Rack, sort, class: "", title: "" }
                    SortHeader { label: trc!("column heading", "Played"), column: TurnSort::Played, sort, class: "", title: "" }
                    // i18n: The best play.
                    SortHeader { label: trc!("column heading", "Best"), column: TurnSort::Best, sort, class: "", title: "" }
                    SortHeader { label: trc!("column heading", "Grade"), column: TurnSort::Grade, sort, class: "", title: "" }
                    SortHeader { label: trc!("column heading", "W% lost"), column: TurnSort::Wpl, sort, class: "number", title: "", high_first: true }
                    SortHeader { label: trc!("column heading", "Eq lost"), column: TurnSort::Eql, sort, class: "number", title: crate::i18n::text(ADJUSTED_ABOUT), high_first: true }
                }
            }
            tbody {
                if rows.is_empty() {
                    tr {
                        td { colspan: columns, class: "muted",
                            if show_game { {tr!("No mistakes.")} } else { {tr!("No mistakes in this game.")} }
                        }
                    }
                }
                for (game, turn) in rows {
                    {
                        let key = turn_key(game.index, turn.event);
                        let notation = state.notation_for(&game.lexicon);
                        let is_open = open_now.contains(&key);
                        let grade = grade_of(&turn);
                        // An endgame's spread lost is its equity lost, and
                        // the result it loses its win % lost.
                        let endgame = turn.kind == "endgame";
                        let loss_title = if endgame { tr!("In an endgame: the result lost (a win 100%, a tie 50%), and the spread lost as equity lost") } else { "" };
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
                                class: format!(
                                    "report-turn{}{}",
                                    if is_open { " open" } else { "" },
                                    if pointed == Some((game.index, turn.event)) { " graph-hover" } else { "" },
                                ),
                                onclick: {
                                    let mut toggle = toggle.clone();
                                    move |_| toggle()
                                },
                                td { class: "caret-cell",
                                    button {
                                        class: "report-caret",
                                        r#type: "button",
                                        "aria-expanded": is_open,
                                        "aria-label": if is_open { tr!("Close turn {turn}", turn = turn.turn) } else { tr!("Open turn {turn}", turn = turn.turn) },
                                        onclick: move |event| {
                                            event.stop_propagation();
                                            toggle();
                                        },
                                        if is_open { "▾" } else { "▸" }
                                    }
                                }
                                if show_game {
                                    td { class: "report-game-name", title: "{game.name}", "{game.name}" }
                                }
                                td { class: "number", "{turn.turn}" }
                                td { class: "number", "{turn.bag}" }
                                td { class: "mono", "{turn.rack}" }
                                td {
                                    PlayText { play: turn.played.clone(), notation, no_score: true }
                                }
                                td { class: "mono",
                                    if !turn.best.is_play_made(&turn.played) {
                                        {notation.move_text(&turn.best.text)}
                                    }
                                }
                                td {
                                    GradeMark { grade }
                                    span { class: "muted small",
                                        " "
                                        {grade.map(|grade| grade.name()).unwrap_or(tr!("Not graded"))}
                                    }
                                }
                                td { class: if none_lost { "number muted" } else { "number" }, title: "{loss_title}", {crate::i18n::decimal(turn.wpl, 2)} }
                                td { class: if none_lost { "number muted" } else { "number" }, title: "{loss_title}", {crate::i18n::decimal(turn.aeql, 1)} }
                            }
                            if is_open {
                                tr { key: "{key}-detail", class: "report-detail",
                                    td { colspan: columns,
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
/// The game of `game`, for its boards and its win % graph: from its tab,
/// else read once into `records` (from its tab's GCG, else its file); and
/// whether reading it failed.
fn use_game_record(
    state: &AppState,
    game: &GameRef,
    records: Signal<HashMap<usize, GameRecord>>,
) -> (Option<GameRecord>, bool) {
    let state = *state;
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
    // once: from its tab, else from its file.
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
    (record, failed)
}

/// A game's win % graph, under its turns: from the game read, else from
/// the report's turns alone. Pointing at a turn of the player's lights its
/// row up; clicking one opens it.
#[component]
fn ReportGraph(
    game: GameRef,
    all_turns: Vec<ReportTurn>,
    own: Vec<ReportTurn>,
    players: [String; 2],
    records: Signal<HashMap<usize, GameRecord>>,
    open: Signal<HashSet<String>>,
    mistakes_only: Signal<bool>,
    hovered: Signal<Option<(usize, usize)>>,
) -> Element {
    let state = use_context::<AppState>();
    let (record, _) = use_game_record(&state, &game, records);
    let turns = match record.as_ref() {
        Some(record) => crate::win_graph::record_turns(
            record,
            |at| {
                all_turns
                    .iter()
                    .find(|turn| turn.event == at)
                    .map(crate::win_graph::TurnWin::of_report)
            },
            None,
            None,
        ),
        None => crate::win_graph::report_turns(&all_turns),
    };
    let turns = crate::win_graph::in_notation(turns, state.notation_for(&game.lexicon));
    if turns.is_empty() {
        return rsx! {};
    }
    let index = game.index;
    let mut hovered = hovered;
    rsx! {
        crate::win_graph::WinGraph {
            turns,
            names: players,
            report: true,
            onhover: move |event: Option<usize>| hovered.set(event.map(|at| (index, at))),
            onpick: move |at: usize| {
                if let Some(turn) = own.iter().find(|turn| turn.event == at) {
                    show_turn(open, mistakes_only, index, turn);
                }
            },
        }
    }
}

#[component]
fn TurnDetail(
    turn: ReportTurn,
    run: RunId,
    game: GameRef,
    records: Signal<HashMap<usize, GameRecord>>,
) -> Element {
    let state = use_context::<AppState>();
    let index = game.index;
    let notation = state.notation_for(&game.lexicon);
    // Its tab, unless that was closed.
    let tab = game.tab.filter(|tab| {
        let tabs = state.game_tabs.read();
        tabs.live == *tab || tabs.get(*tab).is_some()
    });
    let (record, failed) = use_game_record(&state, &game, records);
    // The play chosen in the list, by its place there: the board shows it
    // in place of the play made. Its plies open, and stay open while other
    // plays are chosen, until it is clicked again once chosen.
    let mut chosen = use_signal(|| None::<usize>);
    let mut opened = use_signal(std::collections::BTreeSet::<usize>::new);
    let chosen_now = *chosen.read();
    let opened_now = opened.read().clone();
    let chosen_play = chosen_now
        .and_then(|at| turn.plays.get(at))
        .filter(|play| !play.is_play_made(&turn.played))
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
    let engine_tab = engine_tab_of(&turn);
    let event = turn.event;
    let summary = turn
        .grade()
        .map(|grade| grade.summary(notation))
        .unwrap_or_default();
    let missed = turn.is_missed_bingo();
    let value = |play: &ReportMove| -> String {
        if endgame {
            play.spread
                .map(|spread| format!("{spread:+}"))
                .unwrap_or_default()
        } else {
            play.win
                .map(|win| crate::i18n::percent(&format!("{win:.2}")))
                .unwrap_or_default()
        }
    };
    rsx! {
        div { class: "report-turn-detail",
            div { class: "report-board-box",
                match record.as_ref() {
                    Some(record) => rsx! {
                        if let Some(other) = chosen_play.clone() {
                            MiniBoard { record: record.clone(), event, play: other.text.clone(), made: false }
                        } else {
                            MiniBoard { record: record.clone(), event, play: turn.played.shown_text().to_string(), made: true }
                        }
                        ReportUnseen { record: record.clone(), event, rack: turn.rack.clone() }
                    },
                    None if failed => rsx! {
                        p { class: "muted small report-no-board", {tr!("The board isn't available: the game couldn't be read.")} }
                    },
                    None => rsx! {
                        p { class: "muted small report-no-board", {tr!("Reading the game…")} }
                    },
                }
            }
            div { class: "report-turn-info",
                div { class: "report-moves",
                    span { class: "muted", {trc!("column heading", "Played")} }
                    span { class: "strong",
                        PlayText { play: turn.played.clone(), notation, no_score: true }
                    }
                    span { class: "mono strong",
                        if let Some(score) = turn.played.shown_score() { "{score}" }
                    }
                    span { class: "number", "{value(&turn.played)}" }
                    span { class: "muted", {trc!("column heading", "Best")} }
                    span { class: "mono strong", {notation.move_text(&turn.best.text)} }
                    span { class: "mono strong",
                        if let Some(score) = turn.best.shown_score() { "{score}" }
                    }
                    span { class: "number", "{value(&turn.best)}" }
                }
                div { class: "report-losses",
                    span { b { {crate::i18n::decimal(turn.wpl, 2)} } " " {trc!("column heading", "W% lost")} }
                    span { title: crate::i18n::text(ADJUSTED_ABOUT), b { {crate::i18n::decimal(turn.aeql, 1)} } " " {trc!("column heading", "Eq lost")} }
                    span { b { {crate::i18n::decimal(turn.mi, 1)} } " " {trc!("column heading", "MI")} }
                    if missed {
                        span { class: "muted", {tr!("missed bingo")} }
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
                                th { {trc!("column heading", "Move")} }
                                th { class: "number", {trc!("column heading", "Score")} }
                                th { class: "number", if endgame { {trc!("column heading", "Spread")} } else { {trc!("column heading", "Win %")} } }
                                th { class: "number", {trc!("column heading", "Equity")} }
                            }
                        }
                        tbody {
                            for (at, play) in turn.plays.iter().enumerate().filter(|(at, play)| *at < SHOWN_PLAYS || play.is_play_made(&turn.played)) {
                                {
                                    let is_played = play.is_play_made(&turn.played);
                                    let phony = play.is_phony() || (is_played && turn.played.is_phony());
                                    // A phony challenged off, an exchange or a pass
                                    // scored nothing.
                                    let score = if phony { 0 } else { play.shown_score().unwrap_or(0) };
                                    let is_best = play.text == turn.best.text;
                                    let class = match (is_best, is_played) {
                                        (true, true) => "best played",
                                        (true, false) => "best",
                                        (false, true) => "played",
                                        _ => "",
                                    };
                                    let is_chosen = chosen_now == Some(at);
                                    let is_open = opened_now.contains(&at) && !endgame;
                                    let class = if is_chosen { format!("{class} chosen") } else { class.to_string() };
                                    rsx! {
                                        tr { key: "{at}", class: "{class} report-play-row",
                                            title: match (is_chosen, endgame, is_open) {
                                                (true, true, _) => tr!("Click to show the play made on the board"),
                                                (true, false, _) => tr!("Click to close its plies and show the play made on the board"),
                                                (false, false, false) => tr!("Click to see it on the board, with its plies"),
                                                (false, _, _) => tr!("Click to see it on the board"),
                                            },
                                            // Chosen, it opens; clicked again, it closes
                                            // and the board shows the play made. The plays
                                            // opened before stay open.
                                            onclick: move |_| {
                                                if *chosen.peek() == Some(at) {
                                                    chosen.set(None);
                                                    opened.write().remove(&at);
                                                } else {
                                                    chosen.set(Some(at));
                                                    opened.write().insert(at);
                                                }
                                            },
                                            td { class: "number muted", "{play.rank.unwrap_or(at + 1)}" }
                                            td { class: "mono",
                                                if phony {
                                                    span { class: "phony-word", title: crate::i18n::text(PHONY_TITLE), {notation.move_text(play.shown_text())} }
                                                    span { class: "report-phony-star", title: crate::i18n::text(PHONY_TITLE), "*" }
                                                } else {
                                                    {notation.move_text(play.shown_text())}
                                                }
                                                if is_played {
                                                    // i18n: Tags the play that was made, in a list of plays.
                                                    span { class: "report-played-tag", {tr!("played")} }
                                                }
                                            }
                                            td { class: "number", "{score}" }
                                            td { class: "number", "{value(play)}" }
                                            td { class: "number",
                                                if let Some(equity) = play.equity { {crate::i18n::decimal(equity, 1)} }
                                            }
                                        }
                                        if is_open {
                                            tr { key: "{at}-plies", class: "report-ply-row",
                                                td { colspan: "5",
                                                    if play.plies.is_empty() {
                                                        span { class: "muted small", {tr!("No plies kept for this play: the report is from before they were.")} }
                                                    } else {
                                                        div { class: "ply-detail", style: "--plies: {num_plies};",
                                                            span { class: "muted ply-head" }
                                                            for ply in 0..num_plies {
                                                                // i18n: {title} says whose turn the ply is ("Your next turn"); P is short for Ply.
                                                                span { key: "h{ply}", class: "ply-head num ply-owner-{ply_owner(ply, mover)}", title: tr!("Ply {ply}: {title}", ply = ply + 1, title = ply_title(ply)), {trc!("column heading", "P{ply}", ply = ply + 1)} }
                                                            }
                                                            span { class: "muted ply-label", {trc!("column heading", "Score")} }
                                                            for ply in 0..num_plies {
                                                                span { key: "s{ply}", class: "num", title: tr!("Ply {ply}: {title}, average score", ply = ply + 1, title = ply_title(ply)),
                                                                    if let Some(stat) = play.plies.get(ply) { {crate::i18n::decimal(stat.score, 1)} }
                                                                }
                                                            }
                                                            span { class: "muted ply-label", {trc!("column heading", "Bingo")} }
                                                            for ply in 0..num_plies {
                                                                span { key: "b{ply}", class: "num muted", title: tr!("Ply {ply}: {title}, average bingo percentage", ply = ply + 1, title = ply_title(ply)),
                                                                    if let Some(stat) = play.plies.get(ply) { {crate::i18n::percent(&format!("{:.1}", stat.bingo))} }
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
                if tab.is_some() || !game.path.is_empty() {
                    div { class: "report-detail-foot muted small",
                        button {
                            class: "link-button",
                            r#type: "button",
                            title: tr!("Open the game at this turn, with its analysis"),
                            onclick: move |_| state.open_run_turn(run, index, Some((event, engine_tab))),
                            {tr!("Open at this turn ›")}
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
    let shown_play = use_context::<AppState>()
        .notation_for(&record.lexicon)
        .move_text(&play);
    let Ok(position) = record.position(event) else {
        return rsx! {
            p { class: "muted small report-no-board", {tr!("The board isn't available for this turn.")} }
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
            tr!(
                "Board before the turn, with {play} as played",
                play = shown_play
            ),
        )
    } else {
        (
            "rb-sq tile other",
            tr!(
                "Board before the turn, with {play} instead of the play made",
                play = shown_play
            ),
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

/// The tiles the mover couldn't see at the turn, under its board: those not
/// on the board before it or on their rack, as the unseen tiles' panel shows
/// them (Settings ▸ Appearance's view, font and blanks' place), with how
/// many there were, how many in the bag, and their vowels, consonants and
/// blanks.
#[component]
fn ReportUnseen(record: GameRecord, event: usize, rack: String) -> Element {
    let state = use_context::<AppState>();
    let lexicon = record.lexicon.clone();
    // The engine keeps each lexicon's tile set once read.
    let distribution = use_resource(move || {
        let engine = state.engine.read().clone();
        let lexicon = lexicon.clone();
        async move { engine?.distribution(&lexicon).await.ok() }
    });
    let Some(Some(distribution)) = distribution.read().clone() else {
        return rsx! {};
    };
    let Ok(position) = record.position(event) else {
        return rsx! {};
    };
    let (blanks_first, view, font_class) = {
        let settings = state.settings.read();
        (
            settings.unseen_blanks_first,
            settings.unseen_view,
            format!(
                "font-{}{}",
                settings.unseen_font.attribute(),
                if settings.unseen_bold { " bold" } else { "" }
            ),
        )
    };
    let letters = set_letters(
        &distribution,
        &position,
        &split_letters(&rack),
        blanks_first,
    );
    let unseen: u32 = letters.iter().map(|(_, left, ..)| left).sum();
    let blanks: u32 = letters
        .iter()
        .filter(|(letter, ..)| letter == "?")
        .map(|(_, left, ..)| left)
        .sum();
    let vowels: u32 = letters
        .iter()
        .filter(|(letter, _, _, vowel)| *vowel && letter != "?")
        .map(|(_, left, ..)| left)
        .sum();
    let consonants = unseen - vowels - blanks;
    let in_bag = unseen.saturating_sub(7);
    rsx! {
        div { class: "report-unseen", "aria-label": tr!("Tiles unseen by the player at this turn"),
            p { class: "report-unseen-head muted small",
                // i18n: {n} tiles unseen.
                span { class: "strong", {trn!("{n} unseen", "{n} unseen", unseen)} }
                " · "
                // i18n: {n} tiles in the bag.
                {trn!("{n} in the bag", "{n} in the bag", in_bag)}
                " · "
                // i18n: V is short for vowels.
                {trc!("vowels, abbreviated", "{count} V", count = vowels)}
                " · "
                // i18n: C is short for consonants.
                {trc!("consonants, abbreviated", "{count} C", count = consonants)}
                " · {blanks} ?"
            }
            {unseen_body(&letters, view, &font_class, "")}
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mistakes_go_by_equity_lost_or_win_lost() {
        let lost = |wpl: f64, aeql: f64| ReportTurn {
            wpl,
            aeql,
            ..ReportTurn::default()
        };
        let mut mistakes = vec![lost(9.0, 10.0), lost(2.0, 30.0), lost(5.0, 30.0)];
        sort_mistakes(&mut mistakes, MistakeSort::Equity, |turn| turn);
        let order: Vec<f64> = mistakes.iter().map(|turn| turn.wpl).collect();
        assert_eq!(order, [5.0, 2.0, 9.0]);
        sort_mistakes(&mut mistakes, MistakeSort::Win, |turn| turn);
        let order: Vec<f64> = mistakes.iter().map(|turn| turn.wpl).collect();
        assert_eq!(order, [9.0, 5.0, 2.0]);
    }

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
    fn one_list_sorts_every_games_turns_together() {
        let game = |index: usize, name: &str| GameRef {
            index,
            name: name.into(),
            lexicon: String::new(),
            tab: None,
            path: String::new(),
        };
        let row = |index: usize, name: &str, event: usize, wpl: f64, grade: &str| {
            (
                game(index, name),
                ReportTurn {
                    event,
                    turn: event + 1,
                    wpl,
                    grade: grade.into(),
                    kind: "sim".into(),
                    ..ReportTurn::default()
                },
            )
        };
        let mut rows = vec![
            row(1, "Second", 4, 2.5, "small"),
            row(0, "First", 6, 9.0, "large"),
            row(0, "First", 2, 0.0, "none"),
            row(1, "Second", 0, 0.0, "optimal"),
        ];
        let order = |rows: &[(GameRef, ReportTurn)]| -> Vec<(usize, usize)> {
            rows.iter()
                .map(|(game, turn)| (game.index, turn.event))
                .collect()
        };
        sort_turns(&mut rows, TurnSort::Order, false);
        assert_eq!(order(&rows), vec![(0, 2), (0, 6), (1, 0), (1, 4)]);
        // Most win % lost first, across the games; ties in the run's order.
        sort_turns(&mut rows, TurnSort::Wpl, true);
        assert_eq!(order(&rows), vec![(0, 6), (1, 4), (0, 2), (1, 0)]);
        // Best grade first, a turn not graded last.
        sort_turns(&mut rows, TurnSort::Grade, false);
        assert_eq!(order(&rows), vec![(1, 0), (1, 4), (0, 6), (0, 2)]);
    }

    #[test]
    fn the_brilliancy_metric_is_the_gap_of_an_optimal_play() {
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
        // A mistake: no metric. A pre-endgame or endgame play has one as a
        // sim's does.
        assert_eq!(brilliancy_gap(&turn("sim", "small", 3, Some(12.0))), None);
        assert_eq!(
            brilliancy_gap(&turn("peg", "optimal", 1, Some(12.0))),
            Some(12.0)
        );
        assert_eq!(
            brilliancy_gap(&turn("endgame", "brilliant", 1, Some(24.0))),
            Some(24.0)
        );
        // A report from before the metric was kept: the grade's least.
        assert_eq!(
            brilliancy_gap(&turn("sim", "brilliant", 1, None)),
            Some(20.0)
        );
        assert_eq!(brilliancy_gap(&turn("sim", "great", 1, None)), Some(10.0));
        assert_eq!(brilliancy_gap(&turn("sim", "optimal", 1, None)), None);
    }
}
