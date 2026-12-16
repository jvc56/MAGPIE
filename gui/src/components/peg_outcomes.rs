//! A pre-endgame play's draw outcomes (D18): for each order the bag can be
//! drawn in, the mover's final spread, how many of the possible draws go
//! that way, and the line. Draws that only differ in order within a block
//! are grouped, as the current web UI groups them.

use crate::state::{AppState, PegLinePreview};
use dioxus::prelude::*;
use magpie_client::types::{PegOutcome, PegOutcomes};
use std::collections::{BTreeMap, BTreeSet};

/// The draws shown before Show all.
const FIRST_ROWS: usize = 8;

/// Outcomes grouped: the draw sequence in blocks (`/` between them;
/// letters within a block in any order), the margin, how many draws, and
/// the line. A solve that looked only for wins (Ignore spread, with no
/// time limit) finds each draw's result and not its final spread: its
/// endgames search a window around a tie, so the number they end with is
/// only a bound, and the line one that reaches the result. Then the margin
/// is the result's sign and `exact` is false.
#[derive(Clone, Debug, PartialEq)]
pub struct GroupedOutcome {
    pub sequence: String,
    pub margin: i32,
    pub weight: i64,
    pub pv: String,
    pub exact: bool,
    /// How many of the line's moves the search found; the rest play it out
    /// greedily (0: all of them).
    pub searched: usize,
    /// The spread the line ends with: without `exact`, the estimate shown.
    pub line_spread: Option<i32>,
    /// Where the search stopped, when the line goes on past it: the
    /// position to solve the rest from exactly, the mover's spread there,
    /// and whether the mover is to move there.
    pub stop: Option<LineStop>,
    /// Whether the line's rest was solved exactly (Solve exactly), its
    /// `line_spread` then that solve's.
    pub solved: bool,
}

/// Where a draw's line's search stopped (`PegOutcome::stop_cgp`).
#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct LineStop {
    pub cgp: String,
    pub spread: i32,
    pub mover_to_move: bool,
}

/// The rest of a draw's line solved exactly from where its search stopped
/// (`Engine::solve_line`), by the stop's CGP in `AppState::solved_lines`.
#[derive(Clone, Debug, PartialEq)]
pub enum SolvedRest {
    Solving,
    /// The moves (with their scores, as the solver writes a line's), the
    /// mover's final spread, and whether the search finished in its time.
    Solved {
        moves: Vec<String>,
        spread: i32,
        finished: bool,
    },
    Failed(String),
}

/// How long Solve exactly searches a line's rest, in seconds.
const SOLVE_LINE_SECONDS: u32 = 10;

/// A move of a line as the solver writes it, "8D WORD 30" (a placement
/// with its score), split into the move and its score.
pub(crate) fn split_score(text: &str) -> (&str, Option<i32>) {
    match text.rsplit_once(' ') {
        Some((mv, score))
            if !score.is_empty() && score.chars().all(|letter| letter.is_ascii_digit()) =>
        {
            (mv, score.parse().ok())
        }
        _ => (text, None),
    }
}

/// An endgame line's moves as a draw's line writes them: a placement with
/// its score.
fn solved_moves(line: &magpie_client::types::EndgameLine) -> Vec<String> {
    line.moves
        .iter()
        .map(|step| match step.mv.kind {
            magpie_client::types::MoveKind::Place => format!("{} {}", step.mv.text, step.mv.score),
            _ => step.mv.text.clone(),
        })
        .collect()
}

fn signed(spread: i32) -> String {
    if spread > 0 {
        format!("+{spread}")
    } else {
        spread.to_string()
    }
}

impl GroupedOutcome {
    /// The final spread for the player to move (+12, -3, 0); without it,
    /// the spread its line ends with, an estimate (≈+12), or failing that
    /// the result: win, tie or loss.
    pub fn result_text(&self) -> String {
        if let (true, Some(spread)) = (self.solved, self.line_spread) {
            return signed(spread);
        }
        if self.exact {
            return signed(self.margin);
        }
        if let Some(estimate) = self.line_spread {
            return format!("≈{}", signed(estimate));
        }
        match self.margin.signum() {
            1 => "win".into(),
            0 => "tie".into(),
            _ => "loss".into(),
        }
    }

    /// Whether the move at `column` of its line is past the search, played
    /// out greedily.
    pub fn played_out(&self, column: usize, moves: usize) -> bool {
        self.searched > 0 && self.searched < moves && column >= self.searched
    }
}

fn sorted_letters(text: &str) -> String {
    let mut letters: Vec<char> = text.chars().collect();
    letters.sort_unstable();
    letters.into_iter().collect()
}

fn factorial(count: usize) -> u128 {
    (1..=count as u128).product()
}

/// How many distinct orders a multiset of letters has.
fn permutations(letters: &str) -> u128 {
    let mut counts: BTreeMap<char, usize> = BTreeMap::new();
    for letter in letters.chars() {
        *counts.entry(letter).or_default() += 1;
    }
    counts
        .values()
        .fold(factorial(letters.chars().count()), |total, count| {
            total / factorial(*count)
        })
}

/// One way to write a set of sequences: blocks of letters, and the
/// sequences that form covers.
struct Form {
    blocks: Vec<String>,
    sequences: Vec<String>,
}

/// Writes a set of equal-length sequences as blocks, factoring only
/// complete products of prefixes and suffixes, or every order of a
/// multiset.
fn factor(sequences: &[String]) -> Vec<Form> {
    let unique: Vec<String> = sequences
        .iter()
        .cloned()
        .collect::<BTreeSet<_>>()
        .into_iter()
        .collect();
    let Some(first) = unique.first() else {
        return Vec::new();
    };
    let width = first.chars().count();
    if width == 0 {
        return vec![Form {
            blocks: Vec::new(),
            sequences: vec![String::new()],
        }];
    }
    let split_at = |text: &str, split: usize| -> (String, String) {
        let prefix: String = text.chars().take(split).collect();
        let suffix: String = text.chars().skip(split).collect();
        (prefix, suffix)
    };
    let members: BTreeSet<&String> = unique.iter().collect();
    for split in 1..width {
        let left: BTreeSet<String> = unique.iter().map(|text| split_at(text, split).0).collect();
        let right: BTreeSet<String> = unique.iter().map(|text| split_at(text, split).1).collect();
        let complete = unique.len() == left.len() * right.len()
            && left.iter().all(|prefix| {
                right
                    .iter()
                    .all(|suffix| members.contains(&format!("{prefix}{suffix}")))
            });
        if !complete {
            continue;
        }
        let left: Vec<String> = left.into_iter().collect();
        let right: Vec<String> = right.into_iter().collect();
        let mut forms = Vec::new();
        for prefix in factor(&left) {
            for suffix in factor(&right) {
                let mut blocks = prefix.blocks.clone();
                blocks.extend(suffix.blocks.iter().cloned());
                let sequences = prefix
                    .sequences
                    .iter()
                    .flat_map(|head| {
                        suffix
                            .sequences
                            .iter()
                            .map(move |tail| format!("{head}{tail}"))
                    })
                    .collect();
                forms.push(Form { blocks, sequences });
            }
        }
        return forms;
    }
    let letters = sorted_letters(first);
    let all_orders = unique.iter().all(|text| sorted_letters(text) == letters)
        && unique.len() as u128 == permutations(&letters);
    if all_orders {
        return vec![Form {
            blocks: vec![letters],
            sequences: unique,
        }];
    }
    unique
        .into_iter()
        .map(|text| Form {
            blocks: text.chars().map(String::from).collect(),
            sequences: vec![text],
        })
        .collect()
}

/// How many of a finished solve's plays, best first, keep their draws, and
/// of how many solves, the latest kept.
pub const KEPT_DRAW_PLAYS: usize = 40;
const KEPT_DRAW_SOLVES: usize = 48;

/// The draws of finished pre-endgame solves, by the analysis key they were
/// kept under and the play: the engine keeps only its last solve's, so a
/// turn solved before (by Analyze game, or before another solve) shows them
/// from here.
#[derive(Clone, Debug, Default)]
pub struct DrawCache {
    order: std::collections::VecDeque<String>,
    draws: std::collections::HashMap<String, std::collections::HashMap<String, PegOutcomes>>,
}

impl DrawCache {
    /// Keeps a solve's draws, forgetting the oldest solve's past
    /// `KEPT_DRAW_SOLVES`.
    pub fn keep(&mut self, key: String, draws: std::collections::HashMap<String, PegOutcomes>) {
        self.order.retain(|each| *each != key);
        self.order.push_back(key.clone());
        self.draws.insert(key, draws);
        while self.order.len() > KEPT_DRAW_SOLVES {
            if let Some(oldest) = self.order.pop_front() {
                self.draws.remove(&oldest);
            }
        }
    }

    pub fn get(&self, key: &str, play: &str) -> Option<&PegOutcomes> {
        self.draws.get(key)?.get(play)
    }
}

/// Fetches the draws of a finished solve's best plays (not those cut
/// short) from the engine, which still holds them, to keep.
pub async fn fetch_draws(
    engine: &magpie_client::Engine,
    choices: &[crate::state::Choice],
) -> std::collections::HashMap<String, PegOutcomes> {
    let mut draws = std::collections::HashMap::new();
    for choice in choices
        .iter()
        .filter(|choice| choice.peg.as_ref().is_some_and(|peg| !peg.cut))
        .take(KEPT_DRAW_PLAYS)
    {
        if let Ok(Some(outcomes)) = engine.peg_outcomes(&choice.mv.text).await {
            draws.insert(choice.mv.text.clone(), outcomes);
        }
    }
    draws
}

/// Groups draws with the same tiles drawn, margin and line.
/// The draws grouped; with `exact` false (a solve with no spreads), each
/// by its result alone.
pub fn group_outcomes(rows: &[PegOutcome], exact: bool) -> Vec<GroupedOutcome> {
    group_draws(rows.iter().map(|row| {
        let margin = if exact {
            row.margin
        } else {
            row.margin.signum()
        };
        (
            row.drawn.as_str(),
            row.remaining.as_str(),
            row.weight,
            (
                margin,
                row.line_spread,
                row.pv.clone(),
                row.searched,
                row.stop_cgp.clone().map(|cgp| LineStop {
                    cgp,
                    spread: row.stop_spread,
                    mover_to_move: row.stop_mover_to_move,
                }),
            ),
        )
    }))
    .into_iter()
    .map(
        |(sequence, weight, (margin, line_spread, pv, searched, stop))| GroupedOutcome {
            sequence,
            margin,
            weight,
            pv,
            exact,
            searched,
            line_spread,
            stop,
            solved: false,
        },
    )
    .collect()
}

/// Groups draws with the same tiles drawn and the same `key`, writing each
/// group's draw orders as blocks: (sequence, weight, key).
fn group_draws<'a, K: Ord + Clone>(
    rows: impl Iterator<Item = (&'a str, &'a str, i64, K)>,
) -> Vec<(String, i64, K)> {
    // (drawn, remaining multiset, key) -> weight by remaining order
    let mut groups: BTreeMap<(String, String, K), BTreeMap<String, i64>> = BTreeMap::new();
    for (drawn, remaining, weight, key) in rows {
        *groups
            .entry((sorted_letters(drawn), sorted_letters(remaining), key))
            .or_default()
            .entry(remaining.to_string())
            .or_default() += weight;
    }
    let mut grouped = Vec::new();
    for ((drawn, _, key), weights) in groups {
        let orders: Vec<String> = weights.keys().cloned().collect();
        for form in factor(&orders) {
            let mut blocks = vec![drawn.clone()];
            blocks.extend(form.blocks);
            let sequence = blocks
                .into_iter()
                .filter(|block| !block.is_empty())
                .collect::<Vec<_>>()
                .join("/");
            let weight = form
                .sequences
                .iter()
                .map(|sequence| weights.get(sequence).copied().unwrap_or(0))
                .sum();
            grouped.push((sequence, weight, key.clone()));
        }
    }
    grouped
}

/// Sorts the draws best first for the player to move: by spread, then
/// the likelier first, then by their draws.
pub(crate) fn sort_outcomes(rows: &mut [GroupedOutcome]) {
    rows.sort_by(|first, second| {
        second
            .margin
            .cmp(&first.margin)
            .then(second.line_spread.cmp(&first.line_spread))
            .then(second.weight.cmp(&first.weight))
            .then_with(|| first.sequence.cmp(&second.sequence))
    });
}

/// Whether a draw's line ends with both players passing: the solver stops
/// there, the position only repeating, and scores the game as ended by
/// scoreless turns, each player losing their rack's value.
fn ends_passing(moves: &[String]) -> bool {
    moves.len() >= 2 && moves[moves.len() - 2..].iter().all(|text| text == "pass")
}

/// A move of a draw's line past the search's own.
const PLAYED_OUT_TITLE: &str = "Past the search: the line played out to the game's end as the solver plays out the positions where its search stops, which values them. Choose it to show the board through this move";

/// Where a shown draw's line's search stopped: the move it stopped before,
/// the spread the playout ended with, and the rest solved exactly, if it
/// was.
#[derive(Clone, Debug, PartialEq)]
pub struct StopShown {
    column: usize,
    playout_spread: Option<i32>,
    stop: LineStop,
    rest: Option<SolvedRest>,
}

/// Solves the rest of a draw's line exactly from where its search stopped,
/// keeping what it finds in `AppState::solved_lines`.
fn solve_rest(state: AppState, stop: LineStop, lexicon: String) {
    let mut solved = state.solved_lines;
    let engine = state.engine.peek().clone();
    solved.write().insert(stop.cgp.clone(), SolvedRest::Solving);
    dioxus::core::spawn_forever(async move {
        let result = match engine {
            Some(engine) => engine
                .solve_line(&lexicon, &stop.cgp, SOLVE_LINE_SECONDS)
                .await
                .map_err(|error| error.to_string()),
            None => Err("The engine isn't ready.".to_string()),
        };
        let rest = match result {
            Ok(found) => match found.lines.first() {
                Some(line) => SolvedRest::Solved {
                    moves: solved_moves(line),
                    // The line's value is the player to move's there.
                    spread: stop.spread
                        + if stop.mover_to_move {
                            line.value
                        } else {
                            -line.value
                        },
                    finished: found.status == "finished",
                },
                None => SolvedRest::Failed("The solve found no line.".into()),
            },
            Err(error) => SolvedRest::Failed(error),
        };
        solved.write().insert(stop.cgp, rest);
    });
}

/// The note in a draw's opened line where its search stopped: the playout
/// after it, with Solve exactly, or the rest solved exactly.
#[component]
fn LineStopNote(stop: StopShown, lexicon: String) -> Element {
    let state = use_context::<AppState>();
    let playout = stop
        .playout_spread
        .map(|spread| format!(" (the playout ended ≈{})", signed(spread)))
        .unwrap_or_default();
    let solve = {
        let line_stop = stop.stop.clone();
        let lexicon = lexicon.clone();
        move |event: MouseEvent| {
            event.stop_propagation();
            solve_rest(state, line_stop.clone(), lexicon.clone());
        }
    };
    let solve_button = rsx! {
        button {
            class: "quiet small",
            title: "Solve the rest of this line exactly from where the search stopped, in place of the playout: an endgame of its own, for up to {SOLVE_LINE_SECONDS} seconds",
            onclick: solve,
            onkeydown: move |event: KeyboardEvent| event.stop_propagation(),
            "Solve exactly"
        }
    };
    match stop.rest {
        None => rsx! {
            div { class: "playout-start small", title: PLAYED_OUT_TITLE,
                "Past the search, played out as the solver values it: "
                {solve_button}
            }
        },
        Some(SolvedRest::Solving) => rsx! {
            div { class: "playout-start small", role: "status", "Solving the rest exactly…" }
        },
        Some(SolvedRest::Solved {
            spread,
            finished: true,
            ..
        }) => rsx! {
            div { class: "playout-start solved small",
                title: "The rest of the line from here is an endgame solved exactly",
                "Solved exactly from here: ends {signed(spread)}{playout}"
            }
        },
        Some(SolvedRest::Solved {
            spread,
            finished: false,
            ..
        }) => rsx! {
            div { class: "playout-start solved small",
                title: "The endgame from here ran out of time: the line is the best it found",
                "The best line found in {SOLVE_LINE_SECONDS} s from here: ends {signed(spread)}{playout}"
            }
        },
        Some(SolvedRest::Failed(error)) => rsx! {
            div { class: "playout-start small",
                "Couldn't solve the rest: {error} "
                {solve_button}
            }
        },
    }
}

/// A draw's line, a move a cell.
pub(crate) fn line_moves(pv: &str) -> Vec<String> {
    pv.split(" → ")
        .map(str::trim)
        .filter(|text| !text.is_empty())
        .map(str::to_string)
        .collect()
}

/// The draw outcomes of a pre-endgame play, from the last solve (an
/// earlier run's saved results have none, nor has a play `cut` short):
/// each draw's tiles, the spread it ends with, how many of the possible
/// draws go that way; clicking a draw shows its line under it, a move a
/// row, as an endgame play's. The best draws show first, and the rest on
/// Show all. Choosing a move of a line shows the board through it, after
/// the play (`ucgi`, the choice at `index`).
#[component]
pub fn PegOutcomesView(
    move_text: String,
    cut: bool,
    ucgi: String,
    index: usize,
    /// Whether the solve found the play's spreads (`PegResult.spread`), so
    /// its draws' are exact; without, only their results are known.
    exact: bool,
) -> Element {
    let state = use_context::<AppState>();
    let mut peg_line = state.peg_line;
    let shown_line = peg_line
        .read()
        .clone()
        .filter(|line| line.ucgi == ucgi && *state.selected.read() == Some(index));
    let mut show_all = use_signal(|| false);
    // The draws whose lines show under them, by their sequences: any
    // number at once.
    let open_draws = use_signal(std::collections::HashSet::<String>::new);
    let mut open_draws_signal = open_draws;
    // Fetched again as the solve deepens or ends.
    let progress = use_memo(move || {
        let sim = state.sim.read();
        (sim.depth, sim.stage, sim.searched_out, sim.running)
    });
    // The caller keys this view by move, so the move never changes here.
    let query = move_text.clone();
    let outcomes = use_resource(move || {
        let _ = progress();
        // The engine keeps only its last solve's draws: those of the solve
        // shown, unless another (with other scores, say) came after it.
        let engines = state.engine_holds_peg_shown();
        // Else those kept when the solve finished: the tab's own solve's,
        // or Analyze game's.
        let kept = {
            let settings = state.settings.peek().clone();
            [
                crate::review::slot(crate::state::AnalysisKind::Peg, &settings),
                crate::review::analysis_slot(crate::state::AnalysisKind::Peg, &settings),
            ]
            .iter()
            .filter_map(|slot| state.analysis_key(slot))
            .find_map(|key| state.draw_cache.peek().get(&key, &query).cloned())
        };
        let query = query.clone();
        let engine = state.engine.peek().clone();
        async move {
            if !engines {
                return kept;
            }
            engine?.peg_outcomes(&query).await.ok().flatten()
        }
    });
    let fetched = outcomes.read().clone();
    let Some(fetched) = fetched else {
        return rsx! {
            div { class: "peg-outcomes muted small", role: "status", "Finding the draws…" }
        };
    };
    let rows = fetched
        .map(|PegOutcomes { rows, .. }| rows)
        .unwrap_or_default();
    if rows.is_empty() {
        let why = if cut {
            "No draws for this play: the solve cut it short before counting them."
        } else if state.sim.read().running {
            "No draws for this play yet: the solve hasn't reached it."
        } else {
            "No draws for this play: these results are from an earlier solve. Run again to count them."
        };
        return rsx! {
            div { class: "peg-outcomes muted small", role: "status", "{why}" }
        };
    }
    let total: i64 = rows.iter().map(|row| row.weight).sum::<i64>().max(1);
    let mut grouped = group_outcomes(&rows, exact);
    sort_outcomes(&mut grouped);
    let hidden = grouped.len().saturating_sub(FIRST_ROWS);
    let solved_lines = state.solved_lines.read().clone();
    // Each draw with its line's moves and, for a line that goes on past its
    // search, where it stopped, the playout's spread, and its rest solved
    // exactly (in place of the playout) once Solve exactly has run.
    let shown: Vec<(GroupedOutcome, Vec<String>, Option<StopShown>)> = grouped
        .into_iter()
        .take(if show_all() { usize::MAX } else { FIRST_ROWS })
        .map(|mut row| {
            let mut moves = line_moves(&row.pv);
            let stop = row.stop.clone().map(|stop| {
                let rest = solved_lines.get(&stop.cgp).cloned();
                let stopped = StopShown {
                    column: row.searched.min(moves.len()),
                    playout_spread: row.line_spread,
                    stop,
                    rest,
                };
                if let Some(SolvedRest::Solved {
                    moves: rest,
                    spread,
                    ..
                }) = &stopped.rest
                {
                    moves.truncate(stopped.column);
                    moves.extend(rest.iter().cloned());
                    row.searched = moves.len();
                    row.line_spread = Some(*spread);
                    row.solved = true;
                }
                stopped
            });
            (row, moves, stop)
        })
        .collect();
    // The line columns: a move a column, then whether the game ends there.
    let line_cols = shown
        .iter()
        .map(|(_, moves, _)| moves.len())
        .max()
        .unwrap_or(0);
    let any_passing = shown.iter().any(|(_, moves, _)| ends_passing(moves));
    let lexicon = state
        .record
        .read()
        .as_ref()
        .map(|record| record.lexicon.clone())
        .unwrap_or_default();
    let header_cols = line_cols + usize::from(any_passing);
    let all_cols = 3 + header_cols;
    // Who makes each move of a line: the opponent first, after the play.
    let (mover, opponent) = {
        let record = state.record.read();
        let cursor = *state.cursor.read();
        record
            .as_ref()
            .and_then(|record| {
                let on_turn = record.positions.get(cursor)?.on_turn.min(1);
                Some((
                    record.players[on_turn].clone(),
                    record.players[1 - on_turn].clone(),
                ))
            })
            .unwrap_or_default()
    };
    let open_draws = open_draws.read().clone();
    // Every line's moves start at one place: the names before them take
    // the room of the longer one.
    let who_width = format!(
        "width: {:.1}em;",
        mover.chars().count().max(opponent.chars().count()).max(4) as f64 * 0.62 + 0.3
    );
    rsx! {
        div { class: "peg-outcomes",
            table { "aria-label": "Draws",
                thead {
                    tr {
                        th { "aria-label": "Draw", title: "The tiles drawn, in order. Click a draw for its line" }
                        if exact {
                            th { class: "num", title: "Spread: the final spread for the player to move", "S" }
                        } else {
                            th { class: "num", title: "An estimate of the final spread for the player to move (≈), or without one, whether they win, tie or lose. With Settings ▸ Pre-endgame ▸ Ignore spread on, the solve proves each draw's result, not its spread, and its line is one that gets there rather than the best: the estimate is the spread that line ends with, played out to the game's end", "S" }
                        }
                        th { class: "num", title: "Weight: how many of the possible draws go this way", "W" }
                        if line_cols > 0 {
                            th { colspan: "{header_cols}", title: "The line played out after the draw", "Line" }
                        }
                    }
                }
                tbody {
                    // `row_index` and not `index`, which is the play's place
                    // among the choices, which a move of the line picks.
                    for (row_index, (row, moves, stop)) in shown.into_iter().enumerate() {
                        {
                            let has_line = !moves.is_empty();
                            let open = has_line && open_draws.contains(&row.sequence);
                            let sequence = row.sequence.clone();
                            let ucgi_here = ucgi.clone();
                            let mut toggle = move || {
                                if open {
                                    open_draws_signal.write().remove(&sequence);
                                    // A move of the line closed no longer shows.
                                    if peg_line
                                        .peek()
                                        .as_ref()
                                        .is_some_and(|line| line.ucgi == ucgi_here && line.draw == sequence)
                                    {
                                        peg_line.set(None);
                                    }
                                } else {
                                    open_draws_signal.write().insert(sequence.clone());
                                }
                            };
                            let passing = ends_passing(&moves);
                            rsx! {
                                tr {
                                    key: "{row_index}-{row.sequence}",
                                    class: match (has_line, open) {
                                        (true, true) => "draw-row open",
                                        (true, false) => "draw-row",
                                        _ => "",
                                    },
                                    tabindex: if has_line { "0" } else { "-1" },
                                    title: if open { "Hide this draw's line" } else if has_line { "Show the line played out after this draw" } else { "" },
                                    "aria-expanded": if has_line { if open { "true" } else { "false" } } else { "" },
                                    onclick: {
                                        let mut toggle = toggle.clone();
                                        move |event: MouseEvent| {
                                            event.stop_propagation();
                                            if has_line {
                                                toggle();
                                            }
                                        }
                                    },
                                    onkeydown: move |event| {
                                        if has_line && crate::components::activates(&event) {
                                            event.prevent_default();
                                            event.stop_propagation();
                                            toggle();
                                        }
                                    },
                                    td { class: "mono", title: "The tiles drawn, in order: / separates the draws, and letters together are drawn in any order",
                                        if row.sequence.is_empty() { "—" } else { "{row.sequence}" }
                                    }
                                    td {
                                        class: if row.margin > 0 { "num winning" } else if row.margin < 0 { "num losing" } else { "num" },
                                        title: if row.solved { "The final spread for the player to move, with the line's rest solved exactly from where its search stopped" } else if exact { "The final spread for the player to move" } else if row.line_spread.is_some() { "An estimate of the final spread for the player to move: the spread its line ends with. The solve proved the result (win, tie or loss), not the spread" } else { "The result for the player to move: the solve found no spreads" },
                                        "{row.result_text()}"
                                    }
                                    td { class: "num", title: "How many of the possible draws go this way",
                                        "{row.weight} / {total} ({100.0 * row.weight as f64 / total as f64:.1}%)"
                                    }
                                    for column in 0..line_cols {
                                        {
                                            let text = moves.get(column).cloned().unwrap_or_default();
                                            let shown = shown_line.as_ref().is_some_and(|line| {
                                                line.draw == row.sequence && line.through == column + 1
                                            });
                                            let preview = PegLinePreview {
                                                ucgi: ucgi.clone(),
                                                moves: moves.clone(),
                                                draw: row.sequence.clone(),
                                                through: column + 1,
                                            };
                                            let mut show = move || {
                                                if shown {
                                                    peg_line.set(None);
                                                } else {
                                                    if *state.selected.read() != Some(index) {
                                                        state.pick_only(index);
                                                    }
                                                    peg_line.set(Some(preview.clone()));
                                                }
                                            };
                                            rsx! {
                                                if text.is_empty() {
                                                    td { key: "m{column}", class: "mono small line-move" }
                                                } else {
                                                    td {
                                                        key: "m{column}",
                                                        class: match (shown, row.played_out(column, moves.len())) {
                                                            (true, true) => "mono small line-move shown-step played-out",
                                                            (true, false) => "mono small line-move shown-step",
                                                            (false, true) => "mono small line-move played-out",
                                                            (false, false) => "mono small line-move",
                                                        },
                                                        tabindex: "0",
                                                        title: if row.played_out(column, moves.len()) { PLAYED_OUT_TITLE } else { "Show the board through this move, after the play" },
                                                        "aria-current": if shown { "step" } else { "false" },
                                                        onclick: {
                                                            let mut show = show.clone();
                                                            move |event: MouseEvent| {
                                                                event.stop_propagation();
                                                                show();
                                                            }
                                                        },
                                                        onkeydown: move |event| {
                                                            if crate::components::activates(&event) {
                                                                event.prevent_default();
                                                                event.stop_propagation();
                                                                show();
                                                            }
                                                        },
                                                        "{text}"
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    if any_passing {
                                        td { class: "muted small line-end",
                                            title: if passing { "Both players pass: the game ends there, as six scoreless turns end it, each player losing their rack's value" } else { "" },
                                            if passing { "game ends" }
                                        }
                                    }
                                }
                                if open {
                                    for (column, text) in moves.iter().enumerate() {
                                        {
                                            let shown = shown_line.as_ref().is_some_and(|line| {
                                                line.draw == row.sequence && line.through == column + 1
                                            });
                                            let preview = PegLinePreview {
                                                ucgi: ucgi.clone(),
                                                moves: moves.clone(),
                                                draw: row.sequence.clone(),
                                                through: column + 1,
                                            };
                                            let mut show = move || {
                                                if shown {
                                                    peg_line.set(None);
                                                } else {
                                                    if *state.selected.read() != Some(index) {
                                                        state.pick_only(index);
                                                    }
                                                    peg_line.set(Some(preview.clone()));
                                                }
                                            };
                                            // The note where the search stopped, with
                                            // Solve exactly or what it found.
                                            let stop_here = stop
                                                .clone()
                                                .filter(|stop| stop.column == column);
                                            rsx! {
                                                tr {
                                                    key: "{row_index}-step-{column}",
                                                    class: match (shown, row.played_out(column, moves.len())) {
                                                        (true, true) => "step-row shown-step played-out",
                                                        (true, false) => "step-row shown-step",
                                                        (false, true) => "step-row played-out",
                                                        (false, false) => "step-row",
                                                    },
                                                    tabindex: "0",
                                                    title: if row.played_out(column, moves.len()) { PLAYED_OUT_TITLE } else { "Show the board through this move" },
                                                    "aria-current": if shown { "step" } else { "false" },
                                                    onclick: {
                                                        let mut show = show.clone();
                                                        move |event: MouseEvent| {
                                                            event.stop_propagation();
                                                            show();
                                                        }
                                                    },
                                                    onkeydown: move |event| {
                                                        if crate::components::activates(&event) {
                                                            event.prevent_default();
                                                            event.stop_propagation();
                                                            show();
                                                        }
                                                    },
                                                    td { colspan: "{all_cols}", class: "mono step-play",
                                                        if let Some(stop) = stop_here {
                                                            LineStopNote { stop, lexicon: lexicon.clone() }
                                                        }
                                                        span { class: "muted step-number", "{column + 2}." }
                                                        span { class: "step-who", style: "{who_width}", if column % 2 == 0 { "{opponent}" } else { "{mover}" } }
                                                        "{text}"
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    if passing {
                                        tr { key: "{row_index}-ends", class: "line-end-row",
                                            td { colspan: "{all_cols}", class: "muted small step-play",
                                                title: "Both players pass: the game ends there, as six scoreless turns end it, each player losing their rack's value",
                                                "Both pass: the game ends"
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if hidden > 0 {
                div { class: "peg-outcomes-bar",
                    button {
                        class: "quiet",
                        onclick: move |_| show_all.toggle(),
                        if show_all() { "Show fewer" } else { "Show all" }
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn outcome(drawn: &str, remaining: &str, margin: i32) -> PegOutcome {
        PegOutcome {
            drawn: drawn.into(),
            remaining: remaining.into(),
            weight: 1,
            margin,
            pv: String::new(),
            searched: 0,
            line_spread: None,
            stop_cgp: None,
            stop_spread: 0,
            stop_mover_to_move: false,
        }
    }

    #[test]
    fn splits_a_line_moves_score() {
        assert_eq!(split_score("8D WORD 30"), ("8D WORD", Some(30)));
        assert_eq!(split_score("7H E(N)O(L) 17"), ("7H E(N)O(L)", Some(17)));
        assert_eq!(split_score("8D WORD"), ("8D WORD", None));
        assert_eq!(split_score("pass"), ("pass", None));
        assert_eq!(split_score("(exch ABC)"), ("(exch ABC)", None));
    }

    #[test]
    fn groups_draw_orders_into_blocks() {
        // Every order of AB after drawing E wins by 5: one row, "E/AB".
        let rows = [
            outcome("E", "AB", 5),
            outcome("E", "BA", 5),
            outcome("I", "AB", -3),
        ];
        let mut grouped = group_outcomes(&rows, true);
        sort_outcomes(&mut grouped);
        assert_eq!(
            grouped,
            [
                GroupedOutcome {
                    sequence: "E/AB".into(),
                    margin: 5,
                    weight: 2,
                    pv: String::new(),
                    exact: true,
                    searched: 0,
                    line_spread: None,
                    stop: None,
                    solved: false,
                },
                GroupedOutcome {
                    sequence: "I/A/B".into(),
                    margin: -3,
                    weight: 1,
                    pv: String::new(),
                    exact: true,
                    searched: 0,
                    line_spread: None,
                    stop: None,
                    solved: false,
                },
            ]
        );
        assert_eq!(grouped[0].result_text(), "+5");
        assert_eq!(grouped[1].result_text(), "-3");
        // A solve with no spreads: each draw's number is only a bound, so
        // the draws show (and group by) their results.
        let rows = [
            outcome("E", "AB", 5),
            outcome("E", "BA", 9),
            outcome("I", "AB", -3),
        ];
        let mut grouped = group_outcomes(&rows, false);
        sort_outcomes(&mut grouped);
        assert_eq!(grouped.len(), 2);
        assert_eq!(
            (grouped[0].sequence.as_str(), grouped[0].weight),
            ("E/AB", 2)
        );
        assert_eq!(grouped[0].result_text(), "win");
        assert_eq!(grouped[1].result_text(), "loss");
        assert_eq!(
            line_moves("8D WORD → 9E (pass) → "),
            ["8D WORD", "9E (pass)"]
        );
    }
}
