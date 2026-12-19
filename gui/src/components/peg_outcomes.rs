//! A pre-endgame play's draw outcomes (D18): for each order the bag can be
//! drawn in, the mover's result or final spread, how many of the possible
//! draws go that way, and the line, where it is the draw's best. Draws that
//! only differ in order within a block are grouped, as the current web UI
//! groups them. A draw whose solve proved less than its best line (one that
//! looked only for wins, or searched only a few moves deep) is solved exactly
//! when opened, from its own endgame (`Engine::solve_line`).

use crate::state::{AppState, PegLinePreview};
use dioxus::prelude::*;
use magpie_client::types::{PegOutcome, PegOutcomes};
use std::collections::{BTreeMap, BTreeSet};

/// The draws shown before Show all.
const FIRST_ROWS: usize = 8;

/// The endgame depth that searches to the game's end: the engine's deepest
/// (MAX_SEARCH_DEPTH), which a solve with Pre-endgame depth "end" reaches.
pub const FULL_DEPTH: i32 = 25;

/// Outcomes grouped: the draw sequence in blocks (`/` between them;
/// letters within a block in any order), the margin, how many draws, the
/// solve's line when it is the draw's best, and the draw's endgame.
///
/// A solve that looked only for wins (Ignore spread, with no time limit)
/// proves each draw's result and nothing more: its endgames search a window
/// around a tie, so the number they end with is only a bound, and their line
/// isn't play (the loser's moves all fail low, so any is kept, and the
/// winner's is the first that proves the win). Then the margin is the
/// result's sign, `exact` is false and the line is left out. A solve for
/// spreads whose endgames stop short of the game's end (`deep` false) values
/// the positions where they stop by playing them out: its margins are its
/// own, which can differ from the exact ones, and its lines are left out too.
#[derive(Clone, Debug, PartialEq)]
pub struct GroupedOutcome {
    pub sequence: String,
    pub margin: i32,
    pub weight: i64,
    /// The solve's line, when it is the draw's best: from a solve for
    /// spreads, its endgames searched to the game's end and the line not
    /// cut short. Else empty.
    pub pv: String,
    /// Whether the solve found spreads, so `margin` is a spread.
    pub exact: bool,
    /// Whether its endgames searched to the game's end, so a spread is the
    /// draw's exact one.
    pub deep: bool,
    /// The draw's own endgame (`PegOutcome::start_cgp`), to solve exactly:
    /// `None` for a draw that leaves tiles in the bag.
    pub start: Option<DrawStart>,
}

/// A draw's endgame: the position after the play and the draw, the mover's
/// spread there, and whether the mover is to move there.
#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct DrawStart {
    pub cgp: String,
    pub spread: i32,
    pub mover_to_move: bool,
}

/// A draw's endgame solved exactly (`Engine::solve_line`), in
/// `AppState::solved_lines` by `solve_key`.
#[derive(Clone, Debug, PartialEq)]
pub enum ExactSolve {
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

/// How long a draw's endgame is solved for, at most, in seconds.
const SOLVE_DRAW_SECONDS: u32 = 10;

/// Where a draw's exact solve is kept: by the lexicon and the position.
fn solve_key(lexicon: &str, cgp: &str) -> String {
    format!("{lexicon} {cgp}")
}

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
    /// The final spread for the player to move (+12, -3, 0) from a solve
    /// for spreads, else the result: win, tie or loss.
    pub fn result_text(&self) -> String {
        if self.exact {
            return signed(self.margin);
        }
        match self.margin.signum() {
            1 => "win".into(),
            0 => "tie".into(),
            _ => "loss".into(),
        }
    }

    /// Whether opening the draw solves its endgame exactly: it has one, and
    /// the solve's own line isn't its best.
    pub fn solves_when_opened(&self) -> bool {
        self.pv.is_empty() && self.start.is_some()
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

/// The draws of `outcomes` grouped, by the tiles drawn, the margin, the line
/// kept and the draw's endgame. With `exact` false (a solve with no
/// spreads), each by its result alone, without its line; with endgames that
/// stop short of the game's end, without their lines.
pub fn group_outcomes(outcomes: &PegOutcomes, exact: bool) -> Vec<GroupedOutcome> {
    let deep = outcomes.depth >= FULL_DEPTH;
    group_draws(outcomes.rows.iter().map(|row| {
        let margin = if exact {
            row.margin
        } else {
            row.margin.signum()
        };
        // The solve's line is the draw's best only from an exact search to
        // the game's end that it didn't cut short (`stop_cgp`).
        let pv = if exact && deep && row.stop_cgp.is_none() {
            row.pv.clone()
        } else {
            String::new()
        };
        (
            row.drawn.as_str(),
            row.remaining.as_str(),
            row.weight,
            (margin, pv, draw_start(row)),
        )
    }))
    .into_iter()
    .map(|(sequence, weight, (margin, pv, start))| GroupedOutcome {
        sequence,
        margin,
        weight,
        pv,
        exact,
        deep,
        start,
    })
    .collect()
}

/// A draw's endgame, when it has one.
fn draw_start(row: &PegOutcome) -> Option<DrawStart> {
    row.start_cgp.clone().map(|cgp| DrawStart {
        cgp,
        spread: row.start_spread,
        mover_to_move: row.start_mover_to_move,
    })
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

/// Sorts the draws best first for the player to move: by spread (or
/// result), then the likelier first, then by their draws.
pub(crate) fn sort_outcomes(rows: &mut [GroupedOutcome]) {
    rows.sort_by(|first, second| {
        second
            .margin
            .cmp(&first.margin)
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

/// Solves a draw's endgame exactly, keeping what it finds in
/// `AppState::solved_lines`.
fn solve_draw(state: AppState, start: DrawStart, lexicon: String) {
    let mut solved = state.solved_lines;
    let engine = state.engine.peek().clone();
    let key = solve_key(&lexicon, &start.cgp);
    solved.write().insert(key.clone(), ExactSolve::Solving);
    dioxus::core::spawn_forever(async move {
        let result = match engine {
            Some(engine) => engine
                .solve_line(&lexicon, &start.cgp, SOLVE_DRAW_SECONDS)
                .await
                .map_err(|error| error.to_string()),
            None => Err("The engine isn't ready.".to_string()),
        };
        let solve = match result {
            Ok(found) => match found.lines.first() {
                Some(line) => ExactSolve::Solved {
                    moves: solved_moves(line),
                    // The line's value is the player to move's there.
                    spread: start.spread
                        + if start.mover_to_move {
                            line.value
                        } else {
                            -line.value
                        },
                    finished: found.status == "finished",
                },
                None => ExactSolve::Failed("The solve found no line.".into()),
            },
            Err(error) => ExactSolve::Failed(error),
        };
        solved.write().insert(key, solve);
    });
}

/// The note opening a draw's line solved exactly: solving, what the solve
/// found, or why it failed, with Try again.
#[component]
fn SolveNote(solve: Option<ExactSolve>, start: DrawStart, lexicon: String) -> Element {
    let state = use_context::<AppState>();
    match solve {
        None | Some(ExactSolve::Solving) => rsx! {
            div { class: "solve-note small", role: "status", "Solving this draw's endgame exactly…" }
        },
        Some(ExactSolve::Solved {
            spread,
            finished: true,
            ..
        }) => rsx! {
            div { class: "solve-note solved small",
                title: "This draw's endgame solved exactly, from the position after the play and the draw: its best line, for both players",
                "Solved exactly: ends {signed(spread)}"
            }
        },
        Some(ExactSolve::Solved {
            spread,
            finished: false,
            ..
        }) => rsx! {
            div { class: "solve-note small",
                title: "The endgame ran out of time before it finished: the line is the best it found, not proven best",
                "Not proven: the best line found in {SOLVE_DRAW_SECONDS} s ends {signed(spread)}"
            }
        },
        Some(ExactSolve::Failed(error)) => rsx! {
            div { class: "solve-note small",
                "Couldn't solve this draw exactly: {error} "
                button {
                    class: "quiet small",
                    onclick: move |event: MouseEvent| {
                        event.stop_propagation();
                        solve_draw(state, start.clone(), lexicon.clone());
                    },
                    onkeydown: move |event: KeyboardEvent| event.stop_propagation(),
                    "Try again"
                }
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
/// each draw's tiles, its result or the spread it ends with, how many of
/// the possible draws go that way, and its line where that is its best.
/// Clicking a draw shows its line under it, a move a row, as an endgame
/// play's; a draw whose line the solve didn't find (it looked only for
/// wins, or searched only a few moves deep) is solved exactly then, once.
/// The best draws show first, and the rest on Show all. Choosing a move of
/// a line shows the board through it, after the play (`ucgi`, the choice
/// at `index`).
#[component]
pub fn PegOutcomesView(
    move_text: String,
    cut: bool,
    ucgi: String,
    index: usize,
    /// Whether the solve found the play's spreads (`PegResult.spread`), so
    /// its draws' are spreads; without, only their results are known.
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
    let fetched = fetched.unwrap_or(PegOutcomes {
        depth: 0,
        rows: Vec::new(),
    });
    if fetched.rows.is_empty() {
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
    let total: i64 = fetched
        .rows
        .iter()
        .map(|row| row.weight)
        .sum::<i64>()
        .max(1);
    let mut grouped = group_outcomes(&fetched, exact);
    sort_outcomes(&mut grouped);
    let deep = fetched.depth >= FULL_DEPTH;
    let depth = fetched.depth;
    let hidden = grouped.len().saturating_sub(FIRST_ROWS);
    let lexicon = state
        .record
        .read()
        .as_ref()
        .map(|record| record.lexicon.clone())
        .unwrap_or_default();
    let solved_lines = state.solved_lines.read().clone();
    // Each draw with its exact solve, if it has one under way or done, and
    // its line: the solve's own where that is its best, else the exact
    // solve's once that has finished.
    let shown: Vec<(GroupedOutcome, Option<ExactSolve>, Vec<String>)> = grouped
        .into_iter()
        .take(if show_all() { usize::MAX } else { FIRST_ROWS })
        .map(|row| {
            let solve = row
                .start
                .as_ref()
                .filter(|_| row.solves_when_opened())
                .and_then(|start| solved_lines.get(&solve_key(&lexicon, &start.cgp)).cloned());
            let moves = match &solve {
                _ if !row.pv.is_empty() => line_moves(&row.pv),
                Some(ExactSolve::Solved { moves, .. }) => moves.clone(),
                _ => Vec::new(),
            };
            (row, solve, moves)
        })
        .collect();
    // The line columns: a move a column, then whether the game ends there.
    // A line not proven best (a solve out of time) shows only when opened.
    let proven = |solve: &Option<ExactSolve>| {
        !matches!(
            solve,
            Some(ExactSolve::Solved {
                finished: false,
                ..
            })
        )
    };
    let line_cols = shown
        .iter()
        .filter(|(_, solve, _)| proven(solve))
        .map(|(_, _, moves)| moves.len())
        .max()
        .unwrap_or(0);
    let any_passing = shown
        .iter()
        .any(|(_, solve, moves)| proven(solve) && ends_passing(moves));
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
    let spread_title = if !exact {
        "Result: whether the player to move wins, ties or loses. With Settings ▸ Pre-endgame ▸ Ignore spread on, the solve proves who wins each draw and not by how much, nor how: click a draw to solve its endgame exactly, for its final spread and best line".to_string()
    } else if !deep {
        format!("Spread: the final spread for the player to move from {depth}-move endgames, which value the positions past their depth by playing them out, so it can differ from the exact spread: click a draw to solve its endgame exactly, for its final spread and best line")
    } else {
        "Spread: the final spread for the player to move".to_string()
    };
    rsx! {
        div { class: "peg-outcomes",
            table { "aria-label": "Draws",
                thead {
                    tr {
                        th { "aria-label": "Draw", title: "The tiles drawn, in order. Click a draw for its line" }
                        th { class: "num", title: "{spread_title}", "S" }
                        th { class: "num", title: "Weight: how many of the possible draws go this way", "W" }
                        if line_cols > 0 {
                            th { colspan: "{header_cols}", title: "The draw's best line, for both players", "Line" }
                        }
                    }
                }
                tbody {
                    // `row_index` and not `index`, which is the play's place
                    // among the choices, which a move of the line picks.
                    for (row_index, (row, solve, moves)) in shown.into_iter().enumerate() {
                        {
                            let solves = row.solves_when_opened();
                            let has_line = !moves.is_empty() || solves;
                            let open = has_line && open_draws.contains(&row.sequence);
                            let sequence = row.sequence.clone();
                            let ucgi_here = ucgi.clone();
                            let start = row.start.clone();
                            let lexicon_here = lexicon.clone();
                            // A draw opened is solved, unless it is solved,
                            // or solving, already.
                            let needs_solve = solves
                                && matches!(solve, None | Some(ExactSolve::Failed(_)));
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
                                    if let (true, Some(start)) = (needs_solve, start.clone()) {
                                        solve_draw(state, start, lexicon_here.clone());
                                    }
                                }
                            };
                            let line_proven = proven(&solve);
                            let passing = line_proven && ends_passing(&moves);
                            // The spread of a draw solved exactly, which
                            // shows in place of the solve's own result.
                            let solved_spread = match &solve {
                                Some(ExactSolve::Solved { spread, finished: true, .. }) => Some(*spread),
                                _ => None,
                            };
                            let shown_margin = solved_spread.unwrap_or(row.margin);
                            let result = solved_spread.map_or_else(|| row.result_text(), signed);
                            let result_title = if solved_spread.is_some() {
                                "The final spread for the player to move, with this draw's endgame solved exactly".to_string()
                            } else if !row.exact {
                                format!(
                                    "The result for the player to move: the solve proved who wins this draw, not by how much{}",
                                    if solves { ". Click it to solve its endgame exactly" } else { "" }
                                )
                            } else if !row.deep {
                                format!(
                                    "The final spread for the player to move from {depth}-move endgames, which can differ from the exact spread{}",
                                    if solves { ". Click the draw to solve its endgame exactly" } else { "" }
                                )
                            } else {
                                "The final spread for the player to move".to_string()
                            };
                            let row_title = if open {
                                "Hide this draw's line"
                            } else if !moves.is_empty() {
                                "Show this draw's line"
                            } else if solves {
                                "Solve this draw's endgame exactly, for its final spread and best line"
                            } else {
                                ""
                            };
                            // Who moves first in the line: the opponent,
                            // after the play, unless the draw's endgame
                            // starts with the mover.
                            let mover_first = row.start.as_ref().is_some_and(|start| start.mover_to_move);
                            rsx! {
                                tr {
                                    key: "{row_index}-{row.sequence}",
                                    class: match (has_line, open) {
                                        (true, true) => "draw-row open",
                                        (true, false) => "draw-row",
                                        _ => "",
                                    },
                                    tabindex: if has_line { "0" } else { "-1" },
                                    title: "{row_title}",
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
                                        class: match (shown_margin.signum(), solved_spread.is_some()) {
                                            (1, true) => "num winning solved",
                                            (1, false) => "num winning",
                                            (-1, true) => "num losing solved",
                                            (-1, false) => "num losing",
                                            (_, true) => "num solved",
                                            _ => "num",
                                        },
                                        title: "{result_title}",
                                        "{result}"
                                    }
                                    td { class: "num", title: "How many of the possible draws go this way",
                                        "{row.weight} / {total} ({100.0 * row.weight as f64 / total as f64:.1}%)"
                                    }
                                    for column in 0..line_cols {
                                        {
                                            let text = if line_proven { moves.get(column).cloned().unwrap_or_default() } else { String::new() };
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
                                                        class: if shown { "mono small line-move shown-step" } else { "mono small line-move" },
                                                        tabindex: "0",
                                                        title: "Show the board through this move, after the play",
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
                                    if let (true, Some(start)) = (solves, row.start.clone()) {
                                        tr { key: "{row_index}-solve", class: "line-end-row",
                                            td { colspan: "{all_cols}", class: "step-play",
                                                SolveNote { solve: solve.clone(), start, lexicon: lexicon.clone() }
                                            }
                                        }
                                    }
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
                                            let opponent_moves = (column % 2 == 0) != mover_first;
                                            rsx! {
                                                tr {
                                                    key: "{row_index}-step-{column}",
                                                    class: if shown { "step-row shown-step" } else { "step-row" },
                                                    tabindex: "0",
                                                    title: "Show the board through this move",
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
                                                        span { class: "muted step-number", "{column + 2}." }
                                                        span { class: "step-who", style: "{who_width}", if opponent_moves { "{opponent}" } else { "{mover}" } }
                                                        "{text}"
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    if ends_passing(&moves) {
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
            start_cgp: None,
            start_spread: 0,
            start_mover_to_move: false,
        }
    }

    fn outcomes(depth: i32, rows: &[PegOutcome]) -> PegOutcomes {
        PegOutcomes {
            depth,
            rows: rows.to_vec(),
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
        let mut grouped = group_outcomes(&outcomes(FULL_DEPTH, &rows), true);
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
                    deep: true,
                    start: None,
                },
                GroupedOutcome {
                    sequence: "I/A/B".into(),
                    margin: -3,
                    weight: 1,
                    pv: String::new(),
                    exact: true,
                    deep: true,
                    start: None,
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
        let mut grouped = group_outcomes(&outcomes(3, &rows), false);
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

    /// The draw where olaugh draws the H after 13C LIEGE: a first-win
    /// solve's line for it was two passes, ending ≈+156, which isn't play.
    fn liege_h(margin: i32) -> PegOutcome {
        PegOutcome {
            pv: "pass → pass".into(),
            searched: 2,
            line_spread: Some(156),
            start_cgp: Some(
                "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AACDILT/CHO 315/469 0".into(),
            ),
            start_spread: 154,
            ..outcome("H", "", margin)
        }
    }

    #[test]
    fn shows_only_lines_that_are_the_draws_best() {
        // Looking only for wins: the result, no line, solved when opened.
        let grouped = group_outcomes(&outcomes(3, &[liege_h(1)]), false);
        assert_eq!(grouped[0].result_text(), "win");
        assert!(grouped[0].pv.is_empty());
        assert!(grouped[0].solves_when_opened());
        assert_eq!(
            grouped[0].start.as_ref().map(|start| start.spread),
            Some(154)
        );
        // Spreads from 3-move endgames: the solve's spread, and still no
        // line, solved when opened.
        let grouped = group_outcomes(&outcomes(3, &[liege_h(156)]), true);
        assert_eq!(grouped[0].result_text(), "+156");
        assert!(grouped[0].solves_when_opened());
        // Spreads from endgames to the game's end: the line is the best.
        let mut deep = liege_h(165);
        deep.pv = "10B CAD 23 → 12H HOC 26".into();
        let grouped = group_outcomes(&outcomes(FULL_DEPTH, &[deep.clone()]), true);
        assert_eq!(grouped[0].pv, "10B CAD 23 → 12H HOC 26");
        assert!(!grouped[0].solves_when_opened());
        // Unless the line was cut short of the game's end.
        deep.stop_cgp =
            Some("15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AILT/CHO 338/469 0".into());
        let grouped = group_outcomes(&outcomes(FULL_DEPTH, &[deep]), true);
        assert!(grouped[0].pv.is_empty());
        assert!(grouped[0].solves_when_opened());
        // A draw that leaves tiles in the bag has no endgame to solve.
        let grouped = group_outcomes(&outcomes(3, &[outcome("E", "AB", -1)]), false);
        assert!(!grouped[0].solves_when_opened());
    }
}
