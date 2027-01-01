use crate::belief::InferenceShape;
use crate::bonus::{BonusAddChip, BonusBadge, BonusSteps};
use crate::carry_chart::CarriedPlay;
use crate::components::peg_outcomes::PegOutcomesView;
use crate::components::solve_mark::{result_letters, SolveMark, SolveState};
use crate::notation::Notation;
use crate::peg_table::{peg_tiers, tier_heading, PegSort};
use crate::play_columns::{ColumnHeading, ColumnMenu, PlayColumn, PlayList};
use crate::state::{AnalysisKind, AppState, EndgameChoice, SimSort};
use crate::tabs::EngineTab;
use dioxus::html::input_data::MouseButton;
use dioxus::prelude::*;
use magpie_client::types::{
    display_move_text, join_letters, BagMeasures, EndgameMove, Inference, InferenceSummary,
    InferredLeave, InferredTiles, LetterOdds, Move, MoveKind,
};
use std::collections::HashMap;

/// The results of the analysis tab shown: its choices or inference, then
/// its status and what can be done. In Moves and Sim the plays can be
/// picked (selection.rs): a click picks one, Ctrl+click more, Shift+click
/// or a drag a run, and a right-click opens what can be done with them; a
/// bar above the status offers the same. Enter on a play commits it. In
/// Moves the chip beside a play marks it to commit with challenge bonuses.
/// A sim's table shows each play's iterations, and with Show plies on, two
/// columns a ply after it, named as the command line names them.
#[component]
pub fn ChoicesPanel(tab: EngineTab) -> Element {
    let state = use_context::<AppState>();
    let list_id = use_hook(dioxus::core::current_scope_id);
    use_drop(move || state.unlist_plays(list_id));
    let mut move_text = state.move_text;
    let sim = state.sim.read().clone();
    let choices = state.choices.read().clone();
    let simulated = choices.iter().any(|choice| choice.win_pct.is_some());
    let solved = choices.iter().any(|choice| choice.endgame.is_some());
    let pre_endgame = choices.iter().any(|choice| choice.peg.is_some());
    let current = *state.selected.read();
    let picked = state.picked.read().clone();
    let settings = state.settings.read().clone();
    let notation = state.notation();
    let bonus_points = state.challenge_bonus_points();
    // A play can be marked with challenge bonuses under a bonus rule; a
    // lost turn (double challenge) is marked once the play is made.
    let lexicon = state.game_lexicon();
    // Review: the move played here, marked in the list.
    let played_key = state.played().map(|played| played.key);
    let can_continue = state.can_continue_sim() && state.review.read().is_none();
    let moves_tab = tab == EngineTab::Moves;
    let can_resume = state.can_resume_peg() && state.review.read().is_none();
    let provisional_title = if sim.depth > 0 {
        tr!(
            "The best so far, at depth {depth}; it may change as the search goes deeper",
            depth = sim.depth
        )
    } else {
        tr!("The best so far; it may change as the search goes deeper").to_string()
    };
    let [win_letter, tie_letter, loss_letter] = result_letters();
    // An endgame's spreads count from the position's, for the player to
    // move; its lines' moves after the first line up in columns of their own.
    let start_spread = match (state.shown_scores(), state.position()) {
        (Some(scores), Some(position)) => scores[position.on_turn] - scores[1 - position.on_turn],
        _ => 0,
    };
    // Whose turn each ply is, for its heading's color: the opponent's first.
    let mover = state.position().map_or(0, |position| position.on_turn);
    // None with the Line column off (Settings ▸ Endgame and PEG).
    let line_cols = if settings.show_endgame_line {
        choices
            .iter()
            .filter_map(|choice| choice.endgame.as_ref())
            .map(|endgame| line_cells(endgame, notation).len())
            .max()
            .unwrap_or(0)
            .max(1)
    } else {
        0
    };
    // While the solve after the best line goes on: how many lines it solved.
    let listed_lines = choices
        .iter()
        .filter(|choice| choice.rank.is_some() && choice.endgame.is_some())
        .count();
    let solved_lines = choices
        .iter()
        .filter(|choice| {
            choice.rank.is_some()
                && choice
                    .endgame
                    .as_ref()
                    .is_some_and(|endgame| !endgame.provisional)
        })
        .count();
    let lines_progress = if solved_lines < listed_lines {
        // i18n: an endgame solve's progress: of the lines listed, how many are solved.
        trn!(
            "{solved} of {n} line solved",
            "{solved} of {n} lines solved",
            listed_lines,
            solved = solved_lines
        )
    } else {
        // i18n: an endgame solve, after solving the best lines, checks that no other play beats them.
        tr!("checking that no other play beats these").to_string()
    };
    // An endgame's time: the analysis's own clock, which leaves its pauses
    // out (results kept from before it was reported have the search's).
    let endgame_clock = if sim.elapsed > 0.0 {
        sim.elapsed
    } else {
        sim.seconds
    };
    // A pre-endgame solve's mean spreads, once it has any: not a solve that
    // looks only for wins, which proves results and not spreads.
    let peg_spreads = choices
        .iter()
        .any(|choice| choice.peg.as_ref().is_some_and(|peg| peg.spread.is_some()));
    // The endgame lines opened under their rows, by first move: several
    // can be open at once, to compare them.
    let mut expanded = use_signal(Vec::<String>::new);
    // The pre-endgame table's order: the engine's ranking in its tiers, or
    // a column's, and whether it runs high to low.
    let peg_sort = use_signal(|| (PegSort::Rank, false));
    // The right-click menu open on a heading: where, and its column.
    let mut column_menu = use_signal(|| None::<(f64, f64, PlayColumn)>);
    // The Moves and Sim tables' orders, each its own: by rank at first, or
    // by a column's values.
    let moves_sort = use_signal(|| (PlaySort::Rank, false));
    // The Sim table starts in the order Settings ▸ Simulation names, and
    // goes back to it when that setting changes.
    let sim_sort_setting = use_memo(move || state.settings.read().sim_sort);
    let mut sims_sort = use_signal(|| sim_order(*sim_sort_setting.peek()));
    use_effect(move || sims_sort.set(sim_order(sim_sort_setting())));
    let play_sort = if tab == EngineTab::Sim {
        sims_sort
    } else {
        moves_sort
    };
    // Against MAGPIE, the plays' ranks and equities are left out: a play
    // typed in shows only its score and leave.
    let playing = state.session().is_some();
    // Two parts of the plays' static equity, the leave's value (with its pool
    // shift, if any) and the PAT adjustment, from an engine that reports
    // them: not against MAGPIE, which leaves the equities out, nor in the
    // endgame, where the engine reports neither.
    let show_parts = !playing
        && choices
            .iter()
            .any(|choice| choice.mv.leave_value.is_some() || choice.mv.pat.is_some());
    // Raw equity: each play's score and its leave's own value, without pool
    // shift or PAT, where the engine reports it, as it does the parts.
    let show_raw = !playing && choices.iter().any(|choice| choice.mv.raw_equity.is_some());
    // A game where MAGPIE decides about the user's phonies marks none.
    let phonies_unmarked = state
        .session()
        .is_some_and(|session| session.hidden_phonies);
    let tiers = if pre_endgame {
        let (column, descending) = *peg_sort.read();
        peg_tiers(&choices, column, descending)
    } else if matches!(tab, EngineTab::Moves | EngineTab::Sim) && !solved {
        let (column, descending) = *play_sort.read();
        let bonus_points = state.challenge_bonus_points();
        let keys: Vec<PlayKeys> = choices
            .iter()
            .map(|choice| {
                let bonus = (state.bonus_count(&choice.mv.ucgi) * bonus_points) as i32;
                let score = if state.is_challenged_off(&choice.mv.ucgi) {
                    0
                } else {
                    choice.mv.score + bonus
                };
                PlayKeys {
                    rank: choice.rank,
                    score,
                    equity: choice.mv.equity + f64::from(bonus),
                    sim_equity: choice.sim_equity,
                    win: choice.win_pct,
                    utility: choice.utility,
                    leave_value: choice.mv.leave_value,
                    pat: choice.mv.pat,
                    raw_equity: choice.mv.raw_equity.map(|raw| raw + f64::from(bonus)),
                    dominated: choice.dominated_by.is_some(),
                }
            })
            .collect();
        vec![(None, sort_plays(&keys, column, descending))]
    } else {
        vec![(None, (0..choices.len()).collect())]
    };
    // Each play's place in the Moves and Sim lists as they are sorted, before
    // the filter leaves any out: the engine's own when sorted by it.
    let places: Vec<usize> = {
        let mut places = vec![0; choices.len()];
        for (place, &index) in tiers.iter().flat_map(|(_, order)| order).enumerate() {
            places[index] = place + 1;
        }
        places
    };
    let by_rank = play_sort.read().0 == PlaySort::Rank;
    // The move lists' filter (move_filter.rs): over Moves, Sim, the PEG and
    // the endgame, its box hidden until the filter's key or the Filter chip opens it.
    let filter_tab = matches!(tab, EngineTab::Moves | EngineTab::Sim | EngineTab::Solve);
    let filter_text = state.move_filter.read().clone();
    let filter_open = filter_tab && (*state.filter_shown.read() || !filter_text.trim().is_empty());
    let parsed_filter = if filter_tab {
        crate::move_filter::MoveFilter::parse_in(&filter_text, notation)
    } else {
        Ok(None)
    };
    let active_filter = parsed_filter.clone().ok().flatten();
    let tiers = {
        let moves: Vec<&magpie_client::types::Move> =
            choices.iter().map(|choice| &choice.mv).collect();
        crate::move_filter::filter_tiers(tiers, &moves, active_filter.as_ref())
    };
    let filter_reading = match &parsed_filter {
        Err(error) => error.clone(),
        Ok(Some(filter)) => filter.describe(notation),
        // i18n: what the move filter's box takes; keep the examples in brackets as they are: {square} is a square, as "8D"; {both} a square and a word's start, as "4K OY".
        Ok(None) => tr!(
            "A square ({square}), a word's start (ZO), both ({both}), a minus for exchanges and passes (- OO), or how many (5)",
            square = notation.coordinate("8D"),
            both = notation.move_text("4K OY")
        ),
    };
    let filter_error = parsed_filter.is_err();
    let filter_placeholder = format!(
        "{}, ZO, {}, - OO, 5",
        notation.coordinate("8D"),
        notation.move_text("4K OY")
    );
    // The plays in the order shown, for ↑ and ↓.
    let order: std::rc::Rc<Vec<usize>> = std::rc::Rc::new(
        tiers
            .iter()
            .flat_map(|(_, indices)| indices.iter().copied())
            .collect(),
    );
    // The plays by the numbers they have here, for the notes. A play with
    // none (a dominated one, or the move played below the ranking) can't be
    // asked for.
    {
        let hide_scores = !settings.note_play_scores
            || playing
                && matches!(tab, EngineTab::Moves | EngineTab::Sim)
                && settings.magpie_hide_scores;
        let numbered = matches!(tab, EngineTab::Moves | EngineTab::Sim) && !solved;
        let plays = order
            .iter()
            .filter(|&&index| playing || choices[index].rank.is_some())
            .filter(|&&index| choices[index].dominated_by.is_none())
            .map(|&index| {
                let choice = &choices[index];
                let number = match choice.rank {
                    Some(rank) if !numbered || by_rank => rank,
                    _ => places[index],
                };
                let bonus = if tab == EngineTab::Threats {
                    0
                } else {
                    (state.bonus_count(&choice.mv.ucgi) * bonus_points) as i32
                };
                let score = if state.is_challenged_off(&choice.mv.ucgi) {
                    0
                } else {
                    choice.mv.score + bonus
                };
                let play = notation.move_text(&choice.mv.text);
                let text = if hide_scores {
                    play
                } else {
                    format!("{play} {score}")
                };
                (number, text)
            })
            .collect();
        state.list_plays(list_id, plays);
    }
    let table_order = order.clone();
    let filter_order = order.clone();
    let filter_kept = order.len();
    // While a pre-endgame solve runs, the depth it is solving to: plays
    // ranked shallower are not yet solved that deep.
    let peg_depth = (pre_endgame && sim.running && sim.kind == AnalysisKind::Peg && sim.stage > 0)
        .then_some(sim.depth);
    // Moves and Sim list plays alike, in the same columns, so switching
    // between them keeps each row where it was.
    let plays_tab = matches!(tab, EngineTab::Moves | EngineTab::Sim);
    // Their plays, an endgame's and a pre-endgame's can be picked.
    let pick_tab = plays_tab || tab == EngineTab::Solve;
    let solve_tab = tab == EngineTab::Solve;
    let plain = plays_tab && !solved && !pre_endgame;
    // Threats list the opponent's plays: their rank, the play and its score.
    let threats_tab = tab == EngineTab::Threats;
    let hide_ranks = playing && plain;
    // Settings ▸ Analysis ▸ Hide the plays' scores, against MAGPIE.
    let hide_scores = hide_ranks && state.settings.read().magpie_hide_scores;
    // The Moves list's columns are its own, and so are the Sim list's:
    // Columns shown, in Settings ▸ Move generation for the Moves list and
    // Settings ▸ Simulation for the Sim list; the endgame's and the threats'
    // tables keep theirs.
    let list = PlayList::of(tab);
    let shown = if plain {
        *settings.columns_of(list)
    } else {
        crate::state::PlayColumns::default()
    };
    // The columns of a pre-endgame's table, for a row under another to span.
    let peg_columns = 5 + usize::from(peg_spreads);
    let picked_count = choices
        .iter()
        .enumerate()
        .filter(|(index, choice)| current == Some(*index) || picked.contains(&choice.mv.ucgi))
        .count();
    // The one play picked, which can be committed.
    let lone_pick = (picked_count == 1)
        .then(|| {
            choices
                .iter()
                .enumerate()
                .find(|(index, choice)| current == Some(*index) || picked.contains(&choice.mv.ucgi))
                .map(|(_, choice)| choice.mv.ucgi.clone())
        })
        .flatten()
        .filter(|_| state.review.read().is_none());
    // The lone play picked's challenge bonuses, in the Moves tab, which
    // marks plays to commit with them.
    let lone_bonus = lone_pick
        .as_ref()
        .filter(|_| moves_tab)
        .and_then(|ucgi| choices.iter().find(|choice| &choice.mv.ucgi == ucgi))
        .filter(|choice| bonus_points > 0 && state.can_mark_bonus(&choice.mv))
        .map(|choice| {
            let ucgi = choice.mv.ucgi.clone();
            let count = state.bonus_count(&ucgi);
            (ucgi, count)
        });
    let can_remove = state.can_remove_picked();
    let can_sim = state.can_sim_picked();
    let sim_to_refusal = state.sim_to_refusal();
    // With the bag empty or nearly, the plays picked can be solved alone:
    // an endgame in place of a sim, or a pre-endgame beside one.
    let solve_kind = state.picked_solve_kind();
    let can_solve = state.can_solve_picked();
    let offers_sim = solve_kind != Some(AnalysisKind::Endgame);
    let sim_shown = sim.running || sim.ended.is_some();
    // A sim's own columns: each play's iterations, and its plies'.
    let show_iterations = plain && simulated && shown.iterations;
    // A BU column: the blended utility the sim ranks by, when it has one.
    let show_utility =
        plain && shown.utility && !playing && choices.iter().any(|choice| choice.utility.is_some());
    let num_plies = if plain && simulated {
        choices
            .iter()
            .map(|choice| choice.plies.len())
            .max()
            .unwrap_or(0)
    } else {
        0
    };
    // The plies shown: as many as the setting asks for, of the sim's, in
    // columns of their own, or else every ply under the play shown.
    let plies_on_click = settings.plies_on_click;
    // A sim's margins of error, at the confidence the settings ask for.
    let z = confidence_z(settings.shown_margin_confidence());
    let margin = move |error: Option<f64>| -> String {
        match (z, error) {
            (Some(z), Some(error)) if error > 0.0 => {
                format!("±{}", crate::i18n::decimal(z * error, 1))
            }
            _ => String::new(),
        }
    };
    let ply_width = if z.is_some() { "11ch" } else { "7ch" };
    let confidence = settings.margin_confidence;
    let margin_title = move |what: &str| -> String {
        if z.is_some() {
            // i18n: {what} is a column's name ("Win %"); {confidence} a percentage, "95%".
            tr!(
                "{what}, ± its margin of error at {confidence} confidence",
                what,
                confidence = crate::i18n::percent(&confidence.to_string())
            )
        } else {
            what.to_string()
        }
    };
    let ply_count = if plies_on_click {
        0
    } else {
        num_plies.min(settings.show_plies as usize)
    };
    // Each ply's columns: its mean score and bingo chance, either hidden.
    let (ply_scores, ply_bingos) = (shown.ply_scores, shown.ply_bingos);
    // The columns the plays have here, in the user's order for the Moves and
    // Sim lists (play_columns.rs). The endgame's, the pre-endgame's and the
    // threats' tables have columns of their own, in a fixed order.
    let order_of_columns = if plain {
        settings.play_column_order()
    } else {
        PlayColumn::ALL.to_vec()
    };
    let play_columns: Vec<PlayColumn> = order_of_columns
        .into_iter()
        .filter(|column| match column {
            PlayColumn::Rank => plain && !playing && shown.rank,
            PlayColumn::Play => true,
            PlayColumn::Score => !hide_scores && shown.score,
            PlayColumn::Leave => shown.leave,
            PlayColumn::LeaveValue => show_parts && shown.leave_value,
            PlayColumn::Pat => show_parts && shown.pat,
            PlayColumn::RawEquity => plain && show_raw && shown.raw_equity,
            PlayColumn::Equity => !playing && shown.equity,
            PlayColumn::Win => simulated && shown.win,
            PlayColumn::Utility => show_utility,
            PlayColumn::SimEquity => {
                plain && simulated && !playing && tab == EngineTab::Sim && shown.sim_equity
            }
            PlayColumn::Iterations => show_iterations,
            PlayColumn::Plies => ply_count > 0 && (ply_scores || ply_bingos),
        })
        .collect();
    // The rank just before the play makes room between them for the played
    // move's dot, which is otherwise the play's.
    let rank_leads = play_columns
        .windows(2)
        .any(|pair| pair == [PlayColumn::Rank, PlayColumn::Play]);
    let column_span = move |column: PlayColumn| match column {
        PlayColumn::Plies => (usize::from(ply_scores) + usize::from(ply_bingos)) * ply_count,
        _ => 1,
    };
    let ply_span = play_columns
        .iter()
        .map(|column| column_span(*column))
        .sum::<usize>();
    let fixed_table = pre_endgame || solved || threats_tab;
    // With no rank just before it, the dot is the play's: not against
    // MAGPIE, which marks none.
    let own_dot = !(fixed_table || rank_leads || (plain && playing));
    // A heading of theirs: short, to leave the columns room; its full name
    // shows on hover.
    let heading_columns = play_columns.clone();
    let play_heading = move |column: PlayColumn| -> Element {
        let columns = heading_columns.clone();
        if column == PlayColumn::Plies {
            return rsx! {
                for ply in 0..ply_count {
                    Fragment { key: "s{ply}",
                        if ply_scores {
                            // i18n: P1S: Ply 1's average Score, {ply} the ply after the play (1, the reply); at most ~4 characters. {whose} is whose turn it is, "The opponent's next turn".
                            ColumnHeading {
                                column,
                                list,
                                columns: columns.clone(),
                                menu: column_menu,
                                class: "num col-ply ply-owner-{ply_owner(ply, mover)}",
                                title: tr!("Ply {ply} average score: {whose}", ply = ply + 1, whose = ply_title(ply)),
                                focusable: ply == 0,
                                {trc!("column heading", "P{ply}S", ply = ply + 1)}
                            }
                        }
                        if ply_bingos {
                            // i18n: P1B: Ply 1's Bingo percentage, {ply} the ply after the play (1, the reply); at most ~4 characters.
                            ColumnHeading {
                                column,
                                list,
                                columns: columns.clone(),
                                menu: column_menu,
                                class: "num col-ply ply-owner-{ply_owner(ply, mover)}",
                                title: tr!("Ply {ply} bingo percentage: {whose}", ply = ply + 1, whose = ply_title(ply)),
                                focusable: ply == 0 && !ply_scores,
                                {trc!("column heading", "P{ply}B", ply = ply + 1)}
                            }
                        }
                    }
                }
            };
        }
        let (class, title) = match column {
            PlayColumn::Rank if rank_leads => ("num col-rank", tr!("Rank")),
            PlayColumn::Rank => ("num", tr!("Rank")),
            PlayColumn::Score => ("num col-score", trc!("noun", "Score")),
            PlayColumn::Leave => ("num col-leave", trc!("noun", "Leave")),
            PlayColumn::LeaveValue => (
                "num col-part",
                tr!("Leave value: what the tiles kept are worth, with its pool shift, if any"),
            ),
            PlayColumn::Pat => (
                "num col-part",
                tr!(
                    "PAT: the positional adjustment for what the play opens or blocks on the board"
                ),
            ),
            PlayColumn::RawEquity => (
                "num col-part",
                tr!("Raw equity: the score and the leave's own value, without pool shift or PAT"),
            ),
            PlayColumn::Equity => ("num col-equity", tr!("Equity: the score and the leave's value, with PAT and pool shift, before any sim")),
            PlayColumn::Win => ("num col-win", tr!("Win percentage")),
            PlayColumn::Utility => (
                "num col-utility",
                tr!("Blended utility: win % blended with spread, which the sim ranks the plays by"),
            ),
            PlayColumn::SimEquity => ("num col-equity", tr!("Sim equity: the play's average equity over the sim's rollouts")),
            PlayColumn::Iterations => (
                "num col-iters",
                tr!("Iterations: how many rollouts each play got"),
            ),
            PlayColumn::Play if own_dot => ("own-dot", trc!("noun", "Play")),
            PlayColumn::Play | PlayColumn::Plies => ("", trc!("noun", "Play")),
        };
        let sorts_by = play_sort_of(column);
        rsx! {
            ColumnHeading {
                column,
                list,
                columns,
                menu: column_menu,
                class,
                title,
                sorted: sorts_by.map(|sorts_by| sort_order(sorts_by, *play_sort.read())),
                focusable: sorts_by.is_none(),
                if let Some(sorts_by) = sorts_by {
                    SortButton {
                        label: column.label(),
                        column: sorts_by,
                        sort: play_sort,
                        high_first: sorts_by != PlaySort::Rank,
                        no_arrow: *play_sort.read() == (PlaySort::Rank, false),
                    }
                } else {
                    {column.label()}
                }
            }
        }
    };
    // The sim's own plies, which the settings may have changed since.
    let sim_plies = if num_plies > 0 {
        num_plies as u32
    } else {
        settings.plies
    };
    let reviewing = state.review.read().is_some();
    // A sim that infers the opponent's rack first: until it has iterations,
    // that is what it is doing, its table listing the plays it will
    // simulate, with none yet.
    let inferring_first = sim.kind == AnalysisKind::Sim
        && sim.running
        && sim.infers
        && sim.iterations == 0
        && sim.inference_seconds.is_none();
    // The row a drag started on, and where the right-click menu is.
    let mut drag = use_signal(|| None::<usize>);
    let mut menu = use_signal(|| None::<(f64, f64)>);
    // Sim to: the setting's iterations, or the least multiple of it past
    // the most any play selected has.
    let sim_to = state.sim_to_target();
    let sim_to_label = short_count(sim_to);
    // i18n: how many plays are selected in the list.
    let plays = trn!("{n} selected", "{n} selected", picked_count);
    // How far the analysis is toward its limit, for the strip to fill: the
    // time limit's share or the iteration limit's, whichever is further;
    // with neither, a plain strip with an accent edge while it runs.
    let clock = if sim.elapsed > 0.0 {
        sim.elapsed
    } else {
        sim.seconds
    };
    // A limit that starts after the inference fills from there; a sim
    // that has iterations but no inference time inferred nothing (at the
    // game's first move, say), and its limit counts from the start.
    let clock = if sim.limit_after_inference {
        let inferred =
            sim.inference_seconds
                .unwrap_or(if sim.iterations > 0 { 0.0 } else { clock });
        (clock - inferred).max(0.0)
    } else {
        clock
    };
    let time_share = (sim.meter_seconds > 0).then(|| clock / sim.meter_seconds as f64);
    let iteration_share = (sim.kind == AnalysisKind::Sim && sim.meter_iterations > 0)
        .then(|| sim.iterations as f64 / sim.meter_iterations as f64);
    let share = match (time_share, iteration_share) {
        (Some(time), Some(iterations)) => Some(time.max(iterations)),
        (time, iterations) => time.or(iterations),
    };
    let meter_state = if !sim.running {
        "done"
    } else if sim.paused {
        "held"
    } else if share.is_some() {
        "filling"
    } else {
        "unbounded"
    };
    let meter_share = if sim.running {
        share.map(|share| (share * 100.0).clamp(0.0, 100.0))
    } else {
        None
    };
    // What the analysis is doing, which its dot says on hover.
    let status_title = if sim.from_book && !sim.running {
        tr!("From the opening book").to_string()
    } else if sim.running && sim.paused && sim.pause_settled {
        tr!("Paused").to_string()
    } else if sim.running && sim.paused {
        tr!("Pausing…").to_string()
    } else if sim.running {
        match sim.kind {
            AnalysisKind::Endgame if sim.searched_out => tr!("Solving the other lines…"),
            AnalysisKind::Endgame => tr!("Solving the endgame…"),
            // i18n: PEG: the pre-endgame.
            AnalysisKind::Peg => tr!("Solving the PEG…"),
            AnalysisKind::Infer => tr!("Inferring…"),
            AnalysisKind::Sim if inferring_first => {
                tr!("Inferring the opponent's rack, then simulating…")
            }
            AnalysisKind::Sim => tr!("Simulating…"),
        }
        .to_string()
    } else {
        sim.ended_text().unwrap_or_default()
    };
    // The analysis says what it is doing by its dot's color alone, and in
    // words on hover; while it has nothing to list yet, the panel says so
    // where its results go.
    let nothing_yet = if tab == EngineTab::Infer {
        state.inference.read().is_none()
    } else {
        choices.is_empty()
    };
    let dot = if sim.from_book && !sim.running {
        "book"
    } else if sim.running && sim.paused {
        "paused"
    } else if sim.running && (inferring_first || nothing_yet) {
        "starting"
    } else if sim.running {
        "running"
    } else {
        match sim.ended.as_deref() {
            Some(ended) if ended.ends_with("finished") => "finished",
            Some(ended) if ended.ends_with("failed") => "failed",
            _ => "stopped",
        }
    };
    let opponent = state
        .record
        .read()
        .as_ref()
        .zip(state.position())
        .map(|(record, position)| record.players[1 - position.on_turn].clone())
        .filter(|name| !name.trim().is_empty());
    let waiting: Option<(String, String)> = if sim.running && inferring_first {
        Some((
            match opponent {
                Some(player) => tr!("Inferring {player}'s rack from their last play…", player),
                None => tr!("Inferring the opponent's rack from their last play…").to_string(),
            },
            String::new(),
        ))
    } else if sim.running && nothing_yet {
        let text = match sim.kind {
            AnalysisKind::Endgame => tr!("Solving the endgame…"),
            AnalysisKind::Peg => tr!("Solving the pre-endgame: ranking the plays first…"),
            AnalysisKind::Infer => tr!("Inferring what the last play kept…"),
            AnalysisKind::Sim => tr!("Simulating…"),
        };
        Some((text.to_string(), String::new()))
    } else if !sim.running && nothing_yet && sim_shown && !sim.from_book {
        sim.ended
            .as_deref()
            .filter(|ended| !ended.ends_with("finished"))
            .map(|_| (sim.ended_text().unwrap_or_default(), String::new()))
    } else {
        None
    };
    // Its figures, each in a chip (F3): the iterations shortened, exact on
    // hover, and a sim's speed.
    let status_chips = status_chips(
        &sim,
        sim_plies,
        &lines_progress,
        endgame_clock,
        inferring_first,
    );
    // The scores a sim or solve was made with, when they are edited ones
    // (score_edit.rs), as the analysis's own chip.
    let edited_scores = state
        .edited_scores()
        .filter(|_| matches!(tab, EngineTab::Sim | EngineTab::Solve))
        // i18n: the scores, edited, that a sim or solve was made with: "Scores 320 – 298".
        .map(|[first, second]| tr!("Scores {first} – {second}", first, second));
    // With the belief network on, a sim says which inference drew the
    // opponent's racks: the network, or MAGPIE's own when it wasn't used.
    let inferred_by = (tab == EngineTab::Sim && sim.kind == AnalysisKind::Sim && sim.infers && settings.infer_belief
        && crate::lexicons::has_belief_network(&state.game_lexicon()))
        .then(|| state.inference.read().clone())
        .flatten()
        .map(|inference| match (inference.by_belief(), inference.fallback) {
            (true, _) => (
                tr!("Belief network").to_string(),
                // i18n: {network} is "Zeroberry's belief network: …".
                tr!("The opponent's racks were drawn from {network}", network = crate::belief::belief_credit()),
            ),
            (false, Some(reason)) => (
                // i18n: a label: MAGPIE's own inference, not the belief network, drew the racks.
                tr!("MAGPIE inference").to_string(),
                tr!("The belief network wasn't used ({reason}): the opponent's racks were drawn from MAGPIE's own inference", reason),
            ),
            (false, None) => (
                // i18n: a label: MAGPIE's own inference, not the belief network, drew the racks.
                tr!("MAGPIE inference").to_string(),
                tr!("The opponent's racks were drawn from MAGPIE's own inference").to_string(),
            ),
        });
    let status_strip = rsx! {
        // The analysis's status on one line under the results, a strip that
        // is its own progress meter (B5): it fills toward the time or
        // iteration limit, has an accent edge with none (A1), and fills
        // green once done; a
        // dot, what it is doing, its figures, and Pause and Stop as icons.
        if sim_shown {
            div { class: "sim-status meter-strip {meter_state}", role: "status",
                if let Some(share) = meter_share {
                    span { class: "meter-fill", style: "--meter-share: {share:.1}%;", "aria-hidden": "true" }
                }
                span { class: "status-dot {dot}", title: "{status_title}", "aria-hidden": "true" }
                span { class: "visually-hidden", "{status_title}" }
                if sim.from_book && !sim.running {
                    span { class: "status-stats muted small", {tr!("Results from opening book simulations")} }
                } else {
                    span { class: "status-stats small",
                        if let Some(label) = &edited_scores {
                            span {
                                class: "stat-chip edited-scores",
                                title: tr!("Made with edited scores, not the game's"),
                                "{label}"
                            }
                        }
                        if let Some((label, title)) = &inferred_by {
                            span { class: "stat-chip", title: "{title}",
                                span { class: "chip-unit", "{label}" }
                            }
                        }
                        for (index, chip) in status_chips.iter().enumerate() {
                            span { key: "{index}", class: "stat-chip", title: "{chip.title}",
                                if !chip.lead.is_empty() {
                                    span { class: "chip-unit", "{chip.lead}" }
                                }
                                if !chip.value.is_empty() {
                                    b { "{chip.value}" }
                                }
                                if !chip.unit.is_empty() {
                                    span { class: "chip-unit unit-long", "{chip.unit}" }
                                    span { class: "chip-unit unit-short", "aria-hidden": "true", "{chip.short_unit}" }
                                }
                            }
                        }
                    }
                }
                if sim.from_book && !sim.running && sim.kind == AnalysisKind::Sim {
                    button {
                        title: tr!("Simulate this position as any other, rather than show the opening book's results"),
                        onclick: move |_| state.simulate_without_book(),
                        {tr!("Simulate instead")}
                    }
                }
                if can_continue && sim.left_paused {
                    button {
                        class: "primary",
                        title: tr!("Carry the sim on from where it was when you went to another game, adding to these results"),
                        onclick: move |_| state.continue_paused_sim(),
                        {trc!("verb", "Continue")}
                    }
                }
                if can_continue {
                    button {
                        title: tr!("Sim again from the start, with the settings below, dropping these results"),
                        onclick: move |_| state.simulate(),
                        {tr!("Rerun")}
                    }
                }
                if !sim.running && matches!(tab, EngineTab::Infer | EngineTab::Solve) {
                    button {
                        disabled: !state.can_start_tab(tab),
                        title: tr!("Run this analysis again, with the settings below"),
                        onclick: move |_| state.start_tab(tab),
                        {tr!("Run again")}
                    }
                }
                if can_resume {
                    button {
                        title: tr!("Carry the solve on from where it stopped, for another time limit"),
                        onclick: move |_| state.resume_pre_endgame(),
                        {tr!("Resume solve")}
                    }
                }
                // Analyze game's search can be stopped, not paused.
                if sim.running && !reviewing {
                    button {
                        class: "icon-button",
                        "aria-label": if sim.paused { trc!("verb", "Resume") } else { trc!("verb", "Pause") },
                        title: if sim.paused { tr!("Resume: carry on from the same results") } else { tr!("Pause in place; Resume carries on from the same results") },
                        onclick: move |_| state.toggle_pause(),
                        svg { view_box: "0 0 24 24", "aria-hidden": "true",
                            if sim.paused {
                                path { d: "M8 5.5v13l10.5-6.5z" }
                            } else {
                                rect { x: "6", y: "5", width: "4", height: "14", rx: "1" }
                                rect { x: "14", y: "5", width: "4", height: "14", rx: "1" }
                            }
                        }
                    }
                }
                if sim.running {
                    button {
                        class: "icon-button",
                        "aria-label": if reviewing { tr!("Stop this turn's search") } else { trc!("verb", "Stop") },
                        title: if reviewing { tr!("Stop this turn's search: what it found is the turn's analysis, and Analyze game goes on with the next turn") } else { trc!("verb", "Stop") },
                        onclick: move |_| state.stop(),
                        svg { view_box: "0 0 24 24", "aria-hidden": "true",
                            rect { x: "6", y: "6", width: "12", height: "12", rx: "2" }
                        }
                    }
                }
            }
            // Inference spends a sim's time limit first (D47).
            if let Some(inferred) = sim
                .inference_seconds
                .filter(|inferred| sim.limit_seconds > 0 && *inferred >= sim.limit_seconds as f64)
            {
                div { class: "status-note muted small", role: "status",
                    {tr!(
                        "Inference took {seconds} s, past the {limit} s limit, so the sim had only a moment.",
                        seconds = crate::i18n::decimal(inferred, 1),
                        limit = sim.limit_seconds
                    )}
                }
            }
        }
    };
    rsx! {
        if let Some((text, more)) = waiting.clone() {
            div {
                class: if inferring_first && !choices.is_empty() { "analysis-waiting over-plays" } else { "analysis-waiting" },
                role: "status",
                p { class: "strong", "{text}" }
                if !more.is_empty() {
                    p { class: "muted small", "{more}" }
                }
            }
        }
        if tab == EngineTab::Infer {
            if let Some(inference) = state.inference.read().clone() {
                InferenceView { inference }
            }
        }
        // A pre-endgame solve's play or plays in progress, and their draws.
        if tab == EngineTab::Solve && sim.kind == AnalysisKind::Peg && sim.running && !sim.searched_out {
            if let Some(working) = sim.peg_working.clone() {
                super::peg_progress::PegProgress { working }
            }
        }
        if filter_open {
            div { class: "move-filter", role: "search",
                label { r#for: "move-filter", class: "small muted", {trc!("noun", "Filter")} }
                input {
                    id: "move-filter",
                    class: if filter_error { "mono invalid" } else { "mono" },
                    r#type: "text",
                    value: "{filter_text}",
                    placeholder: "{filter_placeholder}",
                    spellcheck: "false",
                    autocomplete: "off",
                    "aria-invalid": if filter_error { "true" } else { "false" },
                    "aria-describedby": "move-filter-reading",
                    title: tr!("Filter the list as the command line's move display does: Escape clears it, ↓ goes to the plays"),
                    oninput: move |event| {
                        let mut text = state.move_filter;
                        text.set(event.value());
                    },
                    onkeydown: move |event| {
                        // The list's and the game's own keys stay out of
                        // the box; the shortcuts came first.
                        event.stop_propagation();
                        match event.key() {
                            Key::Escape => {
                                event.prevent_default();
                                state.close_filter();
                            }
                            Key::ArrowDown | Key::Enter => {
                                if let Some(&first) = filter_order.first() {
                                    event.prevent_default();
                                    step_to_play(state, first);
                                }
                            }
                            _ => {}
                        }
                    },
                }
                if active_filter.is_some() {
                    // i18n: the plays the move filter keeps, of all.
                    span { class: "filter-count small", {trn!("{kept} of {n} play", "{kept} of {n} plays", choices.len(), kept = filter_kept)} }
                }
                button {
                    class: "quiet small",
                    title: tr!("Clear the filter and hide it (Escape)"),
                    onclick: move |_| state.close_filter(),
                    {trc!("verb", "Clear")}
                }
                span {
                    id: "move-filter-reading",
                    class: if filter_error { "filter-reading small error-text" } else { "filter-reading small muted" },
                    "{filter_reading}"
                }
            }
        }
        if threats_tab {
            crate::threats::ThreatsNote {}
        }
        if tab != EngineTab::Infer && !choices.is_empty() {
            div { class: "table-scroll choices-scroll",
                table {
                    id: "choices-table",
                    class: if plain { "choices plays" } else { "choices" },
                    // A tree grid: its rows are selected, several at once,
                    // and opened to show their plies, line or draws, which
                    // a plain table's rows can't say.
                    role: "treegrid",
                    "aria-multiselectable": pick_tab,
                    // Focused when its tab is chosen: ↓ then goes to the
                    // first play, and on from there.
                    tabindex: "-1",
                    onmouseup: move |_| drag.set(None),
                    onkeydown: move |event| {
                        if plays_tab && matches!(event.key(), Key::Delete | Key::Backspace) {
                            event.prevent_default();
                            state.remove_picked();
                            return;
                        }
                        // From the table itself (a row takes its own arrows).
                        if let Some(&first) = table_order.first() {
                            if event.key() == Key::ArrowDown && !has_modifier(&event) {
                                event.prevent_default();
                                step_to_play(state, first);
                            }
                        }
                    },
                    thead {
                        tr {
                            if pre_endgame {
                                SortHeader { label: "#", column: PegSort::Rank, sort: peg_sort, class: "num col-rank", title: tr!("Rank, tiered solve depth"), no_arrow: true }
                                SortHeader { label: trc!("noun", "Play"), column: PegSort::Play, sort: peg_sort, class: "", title: "", no_arrow: true }
                                SortHeader { label: trc!("noun", "Score"), column: PegSort::Score, sort: peg_sort, class: "num col-score", title: "", high_first: true, no_arrow: true }
                                SortHeader { label: tr!("Win %"), column: PegSort::Win, sort: peg_sort, class: "num", title: "", high_first: true, no_arrow: true }
                                if peg_spreads {
                                    SortHeader { label: tr!("Spread"), column: PegSort::Spread, sort: peg_sort, class: "num", title: tr!("Average spread over the draw orders"), high_first: true, no_arrow: true }
                                }
                                // i18n: W–T–L: the draw orders won, tied and lost; keep it about this short.
                                th { class: "wtl-col", title: tr!("Draw orders won, tied, and lost"), {trc!("column heading", "W–T–L")} }
                            } else if fixed_table {
                                if threats_tab {
                                    th { class: "num col-rank", title: tr!("Rank"), "#" }
                                } else {
                                    th { class: "col-status", "aria-label": tr!("Result"), title: tr!("Each line's result for the player to move: {win} a win, {tie} a tie, {loss} a loss. Filled in, it is solved; in a ring, the search may still change it; dotted, the solve is paused or stopped before solving it", win = win_letter, tie = tie_letter, loss = loss_letter) }
                                }
                                th { {trc!("noun", "Play")} }
                                th { class: "num col-score", {trc!("noun", "Score")} }
                                if solved {
                                    th { class: "num", title: tr!("The spread for the player to move at the end of the line"), {tr!("Spread")} }
                                    th { class: "num", title: tr!("The points of spread the player to move gains by the end of the line"), {tr!("Value")} }
                                    th { class: "num", title: tr!("How many moves deep the search that valued the line went"), {tr!("Depth")} }
                                    if line_cols > 0 {
                                        // i18n: an endgame's line of play: the best replies after the play.
                                        th { colspan: "{line_cols}", title: tr!("The best replies, one move a column"), {trc!("line of play", "Line")} }
                                    }
                                }
                            } else {
                                for column in play_columns.iter().copied() {
                                    Fragment { key: "{column.key()}", {play_heading(column)} }
                                }
                            }
                        }
                    }
                    for (tier_index, (tier, indices)) in tiers.into_iter().enumerate() {
                    tbody { key: "tier-{tier_index}",
                        if let Some(depth) = tier {
                            tr { class: "tier-row",
                                td { colspan: "{peg_columns}", "{tier_heading(depth, peg_depth)}" }
                            }
                        }
                        for index in indices {
                            {
                                let choice = choices[index].clone();
                                // A play marked to commit with challenge bonuses
                                // counts them in its score and equity (bonus.rs).
                                // The Sim tab's plays count them too: a sim plays them
                                // with their bonuses. The threats are the opponent's.
                                let bonus_count = if !threats_tab { state.bonus_count(&choice.mv.ucgi) } else { 0 };
                                let can_bonus = moves_tab && plain && bonus_points > 0 && state.can_mark_bonus(&choice.mv);
                                // The play selected has the rule's chip, as the
                                // history's does, which adds a bonus.
                                let adds_bonus = can_bonus && bonus_count == 0 && current == Some(index);
                                let bonus = (bonus_count * bonus_points) as i32;
                                // A phony challenged off scores nothing: it acts as a pass.
                                let challenged_off = state.is_challenged_off(&choice.mv.ucgi);
                                let score = if challenged_off { 0 } else { choice.mv.score + bonus };
                                // A pass, or a phony challenged off, keeps the
                                // whole rack: written in the engine's order, as
                                // the other plays' leaves are.
                                let leave = if challenged_off || choice.mv.kind == MoveKind::Pass {
                                    let kept = if challenged_off { state.rack.read().clone() } else { choice.mv.leave.clone() };
                                    crate::state::leave_in_order(&kept, state.distribution.read().as_ref())
                                } else {
                                    choice.mv.leave.clone()
                                };
                                let ucgi = choice.mv.ucgi.clone();
                                let commit_ucgi = choice.mv.ucgi.clone();
                                let bonus_ucgi = choice.mv.ucgi.clone();
                                let played = played_key.as_ref() == Some(&choice.mv.key());
                                // An endgame row's line, opened under it.
                                let line = choice
                                    .endgame
                                    .as_ref()
                                    .filter(|endgame| !endgame.line.is_empty())
                                    .map(|endgame| (endgame.line.clone(), endgame.exact, endgame.provisional));
                                let has_line = line.is_some();
                                // A pre-endgame row opens to its draws.
                                let peg_row = choice.peg.is_some();
                                // A sim's play opens to its plies, with Show plies on
                                // click: several can be open at once.
                                let ply_row = plies_on_click && plain && !choice.plies.is_empty();
                                let can_open = has_line || peg_row || ply_row;
                                let open = can_open && expanded.read().contains(&choice.mv.ucgi);
                                let draws_text = choice.mv.text.clone();
                                let draws_cut = choice.peg.as_ref().is_some_and(|peg| peg.cut);
                                let draws_exact = choice.peg.as_ref().is_some_and(|peg| peg.spread.is_some());
                                let unsolved = peg_depth.is_some_and(|depth| choice.peg.as_ref().is_some_and(|peg| peg.depth < depth));
                                let open_ucgi = choice.mv.ucgi.clone();
                                let key_ucgi = choice.mv.ucgi.clone();
                                let line_first = choice.mv.ucgi.clone();
                                let is_picked = current == Some(index) || picked.contains(&choice.mv.ucgi);
                                let mut class = String::new();
                                if peg_row {
                                    class.push_str("peg-row ");
                                    if open {
                                        class.push_str("open ");
                                    }
                                }
                                if is_picked {
                                    class.push_str("selected ");
                                }
                                if current == Some(index) {
                                    class.push_str("shown ");
                                }
                                if played {
                                    class.push_str("played ");
                                }
                                if choice.dominated_by.is_some() {
                                    class.push_str("dominated ");
                                }
                                if unsolved {
                                    class.push_str("unsolved");
                                }
                                // Moves and Sim give every play its rank, in a column
                                // of its own; elsewhere a played move shown below the
                                // ranking carries its rank.
                                let row_order = order.clone();
                                let range_order = order.clone();
                                let drag_order = order.clone();
                                // A play another is sure to be as good as: the sim
                                // dropped it after a few iterations, which say
                                // nothing, so a note stands in their place.
                                let dominating = choice
                                    .dominated_by
                                    .as_ref()
                                    .filter(|_| plain)
                                    .and_then(|ucgi| choices.iter().position(|other| other.mv.ucgi == *ucgi));
                                let dominated_note = dominating.map(|other| {
                                    let twin = &choices[other].mv;
                                    let twin_score = twin.score + (state.bonus_count(&twin.ucgi) * bonus_points) as i32;
                                    let less = (twin_score - score).max(0);
                                    dominated_by_text(&notation.move_text(&twin.text), less as usize)
                                });
                                let noted = dominating.filter(|_| choice.rollouts < LEAST_TRUSTED_ROLLOUTS);
                                let rank_cell = match choice.rank {
                                    None => "—".to_string(),
                                    Some(_) if choice.dominated_by.is_some() => "—".to_string(),
                                    Some(_) if plain && !by_rank => places[index].to_string(),
                                    Some(rank) => rank.to_string(),
                                };
                                let rank = match choice.rank {
                                    _ if plain || peg_row || threats_tab || playing => None,
                                    Some(rank) if rank != index + 1 => Some(format!("#{rank}")),
                                    None => Some("—".to_string()),
                                    _ => None,
                                };
                                // The play's cell in a column. In a pre-endgame's, an
                                // endgame's and the threats' tables, a few of these stand
                                // beside the table's own.
                                let cell = |column: PlayColumn| -> Element { match column {
                                    PlayColumn::Rank => rsx! {
                                        td {
                                            class: if rank_leads || fixed_table { "num muted rank-cell lead-cell" } else { "num muted rank-cell" },
                                            title: dominated_note.clone().unwrap_or_default(),
                                            "{rank_cell}"
                                            if played && (rank_leads || fixed_table) {
                                                span { class: "played-dot", title: tr!("The move played"), "aria-label": tr!("Played") }
                                            }
                                        }
                                    },
                                    PlayColumn::Play => rsx! {
                                        td { class: if own_dot { "mono play-cell own-dot" } else { "mono play-cell" },
                                            div { class: if bonus_count > 0 || adds_bonus { "play-line with-bonus" } else { "play-line" },
                                                if let Some(rank) = &rank {
                                                    span { class: "rank muted small", "{rank}" }
                                                }
                                                // With no rank column, the dot is the play's.
                                                if played && own_dot {
                                                    span { class: "played-dot", title: tr!("The move played"), "aria-label": tr!("Played") }
                                                }
                                                span { class: "play-text",
                                                    "{notation.move_text(&choice.mv.text)}"
                                                    if !phonies_unmarked && state.is_phony(&choice.mv.ucgi) {
                                                        // i18n: {lexicon} is a word list's name, CSW24.
                                                        span { class: "phony-mark", title: tr!("This play forms a word not in {lexicon}", lexicon), "*" }
                                                    }
                                                    if challenged_off {
                                                        span {
                                                            class: "off-chip small",
                                                            title: tr!("Challenged off"),
                                                            // i18n: a chip on a play challenged off (a phony taken back); keep it short.
                                                            {tr!("off")}
                                                        }
                                                    }
                                                }
                                                if bonus_count > 0 && bonus_points > 0 {
                                                    BonusBadge {
                                                        total: bonus_count * bonus_points,
                                                        onremove: (can_bonus && is_picked).then(|| {
                                                            let ucgi = choice.mv.ucgi.clone();
                                                            EventHandler::new(move |()| state.set_bonus_count(&ucgi, 0))
                                                        }),
                                                    }
                                                } else if adds_bonus {
                                                    BonusAddChip {
                                                        points: bonus_points,
                                                        shown: true,
                                                        onadd: {
                                                            let ucgi = choice.mv.ucgi.clone();
                                                            move |_| state.set_bonus_count(&ucgi, 1)
                                                        },
                                                    }
                                                }
                                            }
                                        }
                                    },
                                    PlayColumn::Score => rsx! {
                                        td { class: "num", "{score}" }
                                    },
                                    PlayColumn::Leave => rsx! {
                                        td { class: "num mono",
                                            "{leave}"
                                        }
                                    },
                                    PlayColumn::LeaveValue => rsx! {
                                        td { class: "num col-part",
                                            if let Some(value) = choice.mv.leave_value { {crate::i18n::number_text(&format!("{value:+.1}"))} }
                                        }
                                    },
                                    PlayColumn::Pat => rsx! {
                                        td { class: "num col-part",
                                            if let Some(pat) = choice.mv.pat { {crate::i18n::number_text(&format!("{pat:+.1}"))} }
                                        }
                                    },
                                    PlayColumn::RawEquity => rsx! {
                                        td { class: "num col-part",
                                            if let Some(raw) = choice.mv.raw_equity { {crate::i18n::decimal(raw + f64::from(bonus), 1)} }
                                        }
                                    },
                                    PlayColumn::Equity => rsx! {
                                        td { class: "num", title: if challenged_off { String::new() } else { equity_sum(&choice.mv, bonus) },
                                            {crate::i18n::decimal(choice.mv.equity + f64::from(bonus), 1)}
                                        }
                                    },
                                    // A sim's equity counts the bonus already.
                                    PlayColumn::SimEquity => rsx! {
                                        td { class: "num", title: if choice.sim_equity.is_some() { margin_title(tr!("Sim equity")) } else { String::new() },
                                            if let Some(equity) = choice.sim_equity { {crate::i18n::decimal(equity, 1)} }
                                            if choice.sim_equity.is_some() {
                                                small { class: "margin", "{margin(choice.equity_error)}" }
                                            }
                                        }
                                    },
                                    PlayColumn::Win => rsx! {
                                        td { class: "num strong", title: if choice.win_pct.is_some() { margin_title(tr!("Win %")) } else { String::new() },
                                            if let Some(win) = choice.win_pct { {percent(win, 2)} }
                                            if choice.win_pct.is_some() {
                                                small { class: "margin", "{margin(choice.win_error)}" }
                                            }
                                        }
                                    },
                                    PlayColumn::Utility => rsx! {
                                        td { class: "num", title: margin_title(tr!("Blended utility")),
                                            if let Some(utility) = choice.utility { {crate::i18n::decimal(utility, 2)} }
                                            if choice.utility.is_some() {
                                                small { class: "margin", "{margin(choice.utility_error)}" }
                                            }
                                        }
                                    },
                                    PlayColumn::Iterations => rsx! {
                                        td { class: "num muted iters", title: trn!("{n} iteration", "{n} iterations", choice.rollouts), "{short_count(choice.rollouts)}" }
                                    },
                                    PlayColumn::Plies => rsx! {
                                        for ply in 0..ply_count {
                                            {
                                                let stat = choice.plies.get(ply);
                                                rsx! {
                                                    Fragment { key: "s{ply}",
                                                        if ply_scores {
                                                            td { class: "num ply", title: margin_title(tr!("Average score")),
                                                                if let Some(stat) = stat {
                                                                    {crate::i18n::decimal(stat.score, 1)}
                                                                    small { class: "margin", "{margin(Some(stat.score_error))}" }
                                                                }
                                                            }
                                                        }
                                                        if ply_bingos {
                                                            td { class: "num muted ply", title: margin_title(tr!("Bingo percentage")),
                                                                if let Some(stat) = stat {
                                                                    {percent(stat.bingo, 1)}
                                                                    small { class: "margin", "{margin(Some(stat.bingo_error))}" }
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    },
                                } };
                                let cell = &cell;
                                rsx! {
                                    tr {
                                        key: "{index}-{choice.mv.ucgi}",
                                        id: "choice-{index}",
                                        class: "{class}",
                                        "aria-selected": pick_tab && is_picked,
                                        "aria-expanded": can_open.then_some(if open { "true" } else { "false" }),
                                        tabindex: "0",
                                        onmousedown: move |event| {
                                            if event.trigger_button() != Some(MouseButton::Primary) {
                                                return;
                                            }
                                            let modifiers = event.modifiers();
                                            let anchor = *state.selected.read();
                                            if pick_tab && (modifiers.ctrl() || modifiers.meta()) {
                                                state.pick_toggle(index);
                                            } else if pick_tab && modifiers.shift() {
                                                event.prevent_default();
                                                state.pick_range(&range_order, anchor.unwrap_or(index), index);
                                            } else if can_open && expanded.read().contains(&open_ucgi) {
                                                // An open play closes with one click, and is
                                                // unpicked if picked, the other plays left as
                                                // they are.
                                                expanded.write().retain(|shown| *shown != open_ucgi);
                                                if state.is_picked(index, &state.choices.read()[index]) {
                                                    state.pick_toggle(index);
                                                }
                                            } else if anchor == Some(index) && state.picked.read().len() <= 1 {
                                                // Clicking the one play picked unpicks it,
                                                // closing its line or draws.
                                                state.clear_picks();
                                                expanded.write().retain(|shown| *shown != open_ucgi);
                                            } else {
                                                state.pick_only(index);
                                                if pick_tab {
                                                    drag.set(Some(index));
                                                }
                                                // Choosing an endgame row opens its line,
                                                // a pre-endgame row its draws.
                                                if can_open && !expanded.read().contains(&open_ucgi) {
                                                    expanded.write().push(open_ucgi.clone());
                                                }
                                            }
                                        },
                                        onmouseenter: move |event| {
                                            let Some(start) = *drag.read() else { return };
                                            if event.held_buttons().contains(MouseButton::Primary) {
                                                state.pick_range(&drag_order, start, index);
                                            } else {
                                                drag.set(None);
                                            }
                                        },
                                        oncontextmenu: move |event| {
                                            if !pick_tab {
                                                return;
                                            }
                                            event.prevent_default();
                                            if !state.is_picked(index, &state.choices.read()[index]) {
                                                state.pick_only(index);
                                            }
                                            let point = event.client_coordinates();
                                            menu.set(Some((point.x, point.y)));
                                        },
                                        // Enter commits the play; Space picks it, as a
                                        // click does.
                                        onkeydown: move |event| {
                                            // ↑ and ↓ go to the play above or below, as shown.
                                            if matches!(event.key(), Key::ArrowUp | Key::ArrowDown) && !has_modifier(&event) {
                                                event.prevent_default();
                                                event.stop_propagation();
                                                let at = row_order.iter().position(|shown| *shown == index);
                                                let next = match (at, event.key() == Key::ArrowDown) {
                                                    (Some(at), true) => row_order.get(at + 1),
                                                    (Some(at), false) => at.checked_sub(1).and_then(|above| row_order.get(above)),
                                                    (None, _) => row_order.first(),
                                                };
                                                if let Some(&next) = next {
                                                    step_to_play(state, next);
                                                }
                                                return;
                                            }
                                            // + and − add a challenge bonus to the play and
                                            // take one off, as its right-click menu does.
                                            if can_bonus && !event.modifiers().ctrl() && !event.modifiers().alt() && !event.modifiers().meta() {
                                                if let Key::Character(key) = event.key() {
                                                    let count = match key.as_str() {
                                                        "+" | "=" => Some(bonus_count + 1),
                                                        "-" | "_" => bonus_count.checked_sub(1),
                                                        _ => None,
                                                    };
                                                    if let Some(count) = count {
                                                        event.prevent_default();
                                                        event.stop_propagation();
                                                        state.set_bonus_count(&bonus_ucgi, count);
                                                        return;
                                                    }
                                                }
                                            }
                                            let modified = event.modifiers().shift() || event.modifiers().ctrl() || event.modifiers().meta();
                                            // Ctrl+Enter (or Shift+Enter) commits the selected
                                            // play through the shortcut (assets/shortcuts.js):
                                            // the row leaves it selected.
                                            if event.key() == Key::Enter && modified {
                                                return;
                                            }
                                            if pick_tab && event.key() == Key::Enter {
                                                event.prevent_default();
                                                event.stop_propagation();
                                                state.clear_draft();
                                                move_text.set(String::new());
                                                state.commit_move(commit_ucgi.clone());
                                            } else if crate::components::activates(&event) {
                                                event.prevent_default();
                                                if can_open && expanded.read().contains(&key_ucgi) {
                                                    expanded.write().retain(|shown| *shown != key_ucgi);
                                                    if state.is_picked(index, &state.choices.read()[index]) {
                                                        state.pick_toggle(index);
                                                    }
                                                } else if *state.selected.read() == Some(index) {
                                                    state.clear_picks();
                                                    expanded.write().retain(|shown| *shown != key_ucgi);
                                                } else {
                                                    state.pick_only(index);
                                                    if can_open && !expanded.read().contains(&key_ucgi) {
                                                        expanded.write().push(key_ucgi.clone());
                                                    }
                                                }
                                            }
                                        },
                                        ondoubleclick: move |_| {
                                            state.clear_draft();
                                            // In the box as it is read back:
                                            // in the notation shown.
                                            move_text.set(notation.move_text(&ucgi));
                                        },
                                        // In the tables with columns of their own, the rank
                                        // or an endgame line's state, and between it and the
                                        // play a dot for the move played.
                                        if !fixed_table {
                                            for (at, column) in play_columns.iter().copied().enumerate() {
                                                Fragment { key: "{column.key()}",
                                                    match (noted, dominated_note.as_ref()) {
                                                        (Some(other), Some(note)) if is_sim_result(column) => {
                                                            // One note over the results side by side;
                                                            // any apart from them stay empty.
                                                            let first = play_columns.iter().position(|each| is_sim_result(*each)) == Some(at);
                                                            let run = play_columns[at..].iter().take_while(|each| is_sim_result(**each));
                                                            let span: usize = run.map(|each| column_span(*each)).sum();
                                                            let after_first = at > 0 && is_sim_result(play_columns[at - 1]);
                                                            rsx! {
                                                                if first {
                                                                    td { class: "dominated-note", colspan: "{span}",
                                                                        button {
                                                                            r#type: "button",
                                                                            class: "link",
                                                                            title: tr!("Go to that play. It has the same letters on the same squares and the same leave, so this one can't be worth more, and the sim dropped it."),
                                                                            onmousedown: move |event| event.stop_propagation(),
                                                                            onkeydown: move |event| event.stop_propagation(),
                                                                            ondoubleclick: move |event| event.stop_propagation(),
                                                                            onclick: move |event| {
                                                                                event.stop_propagation();
                                                                                step_to_play(state, other);
                                                                            },
                                                                            "{note}"
                                                                        }
                                                                    }
                                                                } else if !after_first {
                                                                    td { colspan: "{span}" }
                                                                }
                                                            }
                                                        }
                                                        _ => cell(column),
                                                    }
                                                }
                                            }
                                        } else if peg_row || threats_tab {
                                            {cell(PlayColumn::Rank)}
                                        } else if solved {
                                            td { class: "status-cell lead-cell",
                                                if let Some(endgame) = &choice.endgame {
                                                    {
                                                        let mark = SolveState::of(endgame.provisional, sim.running, sim.paused);
                                                        rsx! {
                                                            SolveMark {
                                                                spread: start_spread + endgame.value,
                                                                state: mark,
                                                                about: match mark {
                                                                    SolveState::Solving | SolveState::Paused => provisional_title.clone(),
                                                                    SolveState::Stopped => tr!("Not solved: the search stopped first").to_string(),
                                                                    SolveState::Solved => tr!("Solved").to_string(),
                                                                },
                                                            }
                                                        }
                                                    }
                                                }
                                                if played {
                                                    span { class: "played-dot", title: tr!("The move played"), "aria-label": tr!("Played") }
                                                }
                                            }
                                        }
                                        if fixed_table {
                                            {cell(PlayColumn::Play)}
                                            {cell(PlayColumn::Score)}
                                        }
                                        if let Some(peg) = &choice.peg {
                                            td { class: "num strong",
                                                title: if peg.cut { tr!("Cut short: this value is the maximum this play could win") } else { "" },
                                                match choice.win_pct {
                                                    Some(win) if peg.cut => format!("≤{}", percent(win, 2)),
                                                    Some(win) => percent(win, 2),
                                                    None => "…".to_string(),
                                                }
                                            }
                                            if peg_spreads {
                                                match peg.spread {
                                                    Some(spread) => rsx! {
                                                        td { class: "num", {crate::i18n::number_text(&format!("{spread:+.1}"))} }
                                                    },
                                                    None => rsx! {
                                                        td { class: "num" }
                                                    },
                                                }
                                            }
                                            td { class: "wtl mono", "{peg.record}" }
                                        } else if let Some(endgame) = &choice.endgame {
                                            {
                                                let cells = if line_cols > 0 { line_cells(endgame, notation) } else { Vec::new() };
                                                let padding = line_cols.saturating_sub(cells.len());
                                                rsx! {
                                                    td {
                                                        class: if endgame.provisional { "num provisional" } else { "num" },
                                                        "{signed(start_spread + endgame.value)}"
                                                    }
                                                    td {
                                                        class: if endgame.provisional { "num provisional" } else { "num" },
                                                        title: if endgame.provisional { "{provisional_title}" } else { "" },
                                                        "{signed(endgame.value)}"
                                                    }
                                                    td { class: "num muted",
                                                        if endgame.depth > 0 { "{endgame.depth}" } else { "—" }
                                                    }
                                                    for (cell_index, (text, beyond)) in cells.into_iter().enumerate() {
                                                        td {
                                                            key: "c{cell_index}",
                                                            class: if beyond { "mono small line-move beyond" } else { "mono small line-move" },
                                                            title: if beyond { tr!("Past the exact search: a greedy playout") } else { "" },
                                                            "{text}"
                                                        }
                                                    }
                                                    for pad in 0..padding {
                                                        td { key: "p{pad}" }
                                                    }
                                                }
                                            }
                                        } else if fixed_table && !threats_tab {
                                            // A play among an endgame's lines that has none.
                                            for column in play_columns.iter().copied().filter(|column| !matches!(column, PlayColumn::Play | PlayColumn::Score)) {
                                                Fragment { key: "{column.key()}", {cell(column)} }
                                            }
                                        }
                                    }
                                    if ply_row && open {
                                        tr { class: "line-row ply-row",
                                            td { colspan: "{ply_span}",
                                                // A column for each ply, as many for every
                                                // play and each as wide, so a ply stays put
                                                // from one play clicked to the next: with no
                                                // ± margins, only as wide as a percentage.
                                                div { class: "ply-detail", style: "--plies: {num_plies}; --ply-width: {ply_width};",
                                                    span { class: "muted ply-head" }
                                                    for ply in 0..num_plies {
                                                        // i18n: P1: Ply 1, the first ply after the play (the reply); at most ~3 characters. {whose} is whose turn it is, "Your next turn".
                                                        span { key: "h{ply}", class: "ply-head num ply-owner-{ply_owner(ply, mover)}", title: tr!("Ply {ply}: {whose}", ply = ply + 1, whose = ply_title(ply)), {trc!("column heading", "P{ply}", ply = ply + 1)} }
                                                    }
                                                    span { class: "muted ply-label", {trc!("noun", "Score")} }
                                                    for ply in 0..num_plies {
                                                        span { key: "s{ply}", class: "num", title: tr!("Ply {ply}: {whose}, average score", ply = ply + 1, whose = ply_title(ply)),
                                                            if let Some(stat) = choice.plies.get(ply) {
                                                                {crate::i18n::decimal(stat.score, 1)}
                                                                small { class: "margin", "{margin(Some(stat.score_error))}" }
                                                            }
                                                        }
                                                    }
                                                    // i18n: a bingo: a play of all seven tiles of a rack.
                                                    span { class: "muted ply-label", {tr!("Bingo")} }
                                                    for ply in 0..num_plies {
                                                        span { key: "b{ply}", class: "num muted", title: tr!("Ply {ply}: {whose}, average bingo percentage", ply = ply + 1, whose = ply_title(ply)),
                                                            if let Some(stat) = choice.plies.get(ply) {
                                                                {percent(stat.bingo, 1)}
                                                                small { class: "margin", "{margin(Some(stat.bingo_error))}" }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    if open {
                                        if let Some((line, exact, provisional)) = line {
                                            EndgameStepRows { first: line_first, index, line, exact, provisional, start_spread, line_cols }
                                        } else if peg_row {
                                            tr { class: "line-row",
                                                td { colspan: "{peg_columns}",
                                                    // Keyed by its move, which it fetches once: a key
                                                    // counts only on a list's items.
                                                    for move_text in std::iter::once(draws_text) {
                                                        PegOutcomesView { key: "{move_text}", move_text: move_text.clone(), cut: draws_cut, ucgi: line_first.clone(), index, exact: draws_exact }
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
        if active_filter.is_some() && filter_kept == 0 && !choices.is_empty() {
            p { class: "filter-empty muted small", role: "status",
                {tr!("No play matches the filter. Clear it to see them all.")}
            }
        }
        // The plays picked, and what can be done with them.
        if pick_tab && picked_count > 0 {
            div { class: "picked-bar", role: "toolbar", "aria-label": tr!("Selected plays"),
                span { class: "strong grow", "{plays}" }
                if let Some(ucgi) = lone_pick.clone() {
                    button {
                        class: "primary",
                        title: crate::shortcuts::keys_in_text(tr!("Commit this play at this turn (Enter on the play, or Ctrl+Enter)")),
                        onclick: move |_| {
                            state.clear_draft();
                            move_text.set(String::new());
                            state.commit_move(ucgi.clone());
                        },
                        // i18n: a button: plays the play selected at this turn.
                        {trc!("verb", "Commit")}
                    }
                }
                if offers_sim && tab == EngineTab::Sim {
                    // Shown though it can't be used, to say why when clicked:
                    // a disabled button shows no tooltip everywhere.
                    button {
                        "aria-disabled": sim_to_refusal.is_some(),
                        title: if let Some(refusal) = sim_to_refusal { refusal.to_string() } else { tr!(
                            "Sim each play selected until it has {iterations} iterations, adding to its statistics; plays that have them already stay as they are (Settings ▸ Simulation ▸ Sim selected plays to)",
                            iterations = crate::i18n::count(sim_to)
                        ) },
                        onclick: move |_| match state.sim_to_refusal() {
                            Some(refusal) => state.note(refusal),
                            None => state.sim_picked(),
                        },
                        // i18n: a button: sims the plays selected to this many iterations, shortened: "Sim to 10k".
                        {tr!("Sim to {iterations}", iterations = sim_to_label)}
                    }
                } else if offers_sim {
                    button {
                        disabled: !can_sim,
                        title: tr!("A new sim of just these plays"),
                        onclick: move |_| state.sim_picked(),
                        {trc!("verb", "Sim")}
                    }
                }
                match solve_kind {
                    Some(AnalysisKind::Endgame) => rsx! {
                        button {
                            disabled: !can_solve,
                            title: tr!("Solve the endgame over just these plays"),
                            onclick: move |_| state.solve_picked(),
                            // i18n: a button: solves the endgame over the plays selected.
                            {trc!("button", "Endgame")}
                        }
                    },
                    Some(_) => rsx! {
                        button {
                            disabled: !can_solve,
                            title: tr!("Solve the pre-endgame over just these plays"),
                            onclick: move |_| state.solve_picked(),
                            // i18n: a button: solves the pre-endgame (PEG) over the plays selected.
                            {trc!("button", "PEG")}
                        }
                    },
                    None => rsx! {},
                }
                if plays_tab {
                    button {
                        disabled: !can_remove,
                        title: tr!("Take them out of the list (Delete)"),
                        onclick: move |_| state.remove_picked(),
                        {tr!("Remove")}
                    }
                }
                if moves_tab || solve_tab {
                    button {
                        class: "quiet",
                        title: tr!("Deselect them all"),
                        onclick: move |_| state.clear_picks(),
                        {trc!("verb", "Clear")}
                    }
                }
            }
        }
        {status_strip}
        if let Some((x, y, column)) = *column_menu.read() {
            ColumnMenu { x, y, column, list, columns: play_columns.clone(), onclose: move |()| column_menu.set(None) }
        }
        if let Some((x, y)) = *menu.read() {
            PicksMenu {
                x,
                y,
                tab,
                can_sim: offers_sim.then_some(can_sim),
                solve: solve_kind.map(|kind| (kind, can_solve)),
                can_remove,
                count: picked_count,
                commit: lone_pick.clone(),
                bonus: lone_bonus.clone(),
                bonus_points,
                onclose: move |_| menu.set(None),
            }
        }
    }
}

/// The z-score of a two-sided confidence level in percent (95 gives
/// 1.96), by Abramowitz and Stegun's 26.2.23, good to 0.0005; `None` for
/// a level of 0, which shows no margins, or one out of range.
pub(crate) fn confidence_z(percent: f64) -> Option<f64> {
    if !(percent > 0.0 && percent < 100.0) {
        return None;
    }
    let tail = (1.0 - percent / 100.0) / 2.0;
    let t = (-2.0 * tail.ln()).sqrt();
    let numerator = 2.515517 + 0.802853 * t + 0.010328 * t * t;
    let denominator = 1.0 + 1.432788 * t + 0.189269 * t * t + 0.001308 * t * t * t;
    Some(t - numerator / denominator)
}

/// A column heading of a table that sorts by its column: choosing the
/// column sorted by turns its order around. A new column sorts high to low
/// first when `high_first`.
#[component]
pub(crate) fn SortHeader<T: Copy + PartialEq + 'static>(
    label: &'static str,
    column: T,
    sort: Signal<(T, bool)>,
    class: &'static str,
    title: &'static str,
    #[props(default)] high_first: bool,
    /// Leaves out the arrow on the column sorted by.
    #[props(default)]
    no_arrow: bool,
) -> Element {
    rsx! {
        th { class: "{class}", title: "{title}", "aria-sort": sort_order(column, *sort.read()),
            SortButton { label, column, sort, high_first, no_arrow }
        }
    }
}

/// How a column is sorted, for its heading's `aria-sort`.
fn sort_order<T: PartialEq>(column: T, (sorted, descending): (T, bool)) -> &'static str {
    match (sorted == column, descending) {
        (false, _) => "none",
        (true, true) => "descending",
        (true, false) => "ascending",
    }
}

/// The button of a sorting heading.
#[component]
fn SortButton<T: Copy + PartialEq + 'static>(
    label: &'static str,
    column: T,
    sort: Signal<(T, bool)>,
    high_first: bool,
    no_arrow: bool,
) -> Element {
    let (sorted, descending) = *sort.read();
    let arrow = match (sorted == column, descending) {
        _ if no_arrow => "",
        (false, _) => "",
        (true, true) => " ▾",
        (true, false) => " ▴",
    };
    rsx! {
        button {
            class: "sort-header",
            onclick: move |_| {
                let (sorted, descending) = *sort.read();
                let next = if sorted == column {
                    (column, !descending)
                } else {
                    (column, high_first)
                };
                sort.set(next);
            },
            "{label}{arrow}"
        }
    }
}

/// A count in at most five characters: 7670, 16.2k, 182k, 1.4M.
/// Whether a key came with Ctrl, Cmd, Alt or Shift.
fn has_modifier(event: &KeyboardEvent) -> bool {
    let modifiers = event.modifiers();
    modifiers.ctrl() || modifiers.meta() || modifiers.alt() || modifiers.shift()
}

/// A column the Moves and Sim tables sort their plays by: rank (the
/// engine's order) at first.
#[derive(Clone, Copy, Debug, PartialEq)]
enum PlaySort {
    Rank,
    Score,
    Equity,
    Win,
    Utility,
    LeaveValue,
    Pat,
    RawEquity,
    SimEquity,
}

/// What a column of the Moves and Sim lists sorts them by, if it does.
fn play_sort_of(column: PlayColumn) -> Option<PlaySort> {
    match column {
        PlayColumn::Rank => Some(PlaySort::Rank),
        PlayColumn::Score => Some(PlaySort::Score),
        PlayColumn::LeaveValue => Some(PlaySort::LeaveValue),
        PlayColumn::Pat => Some(PlaySort::Pat),
        PlayColumn::RawEquity => Some(PlaySort::RawEquity),
        PlayColumn::Equity => Some(PlaySort::Equity),
        PlayColumn::Win => Some(PlaySort::Win),
        PlayColumn::Utility => Some(PlaySort::Utility),
        PlayColumn::SimEquity => Some(PlaySort::SimEquity),
        PlayColumn::Play | PlayColumn::Leave | PlayColumn::Iterations | PlayColumn::Plies => None,
    }
}

/// The Sim table's order for Settings ▸ Simulation's Order the plays by:
/// the sim's own ranking (by its blended utility), or win % or the
/// sim's equity, high to low.
fn sim_order(sort: SimSort) -> (PlaySort, bool) {
    match sort {
        SimSort::Utility => (PlaySort::Rank, false),
        SimSort::Win => (PlaySort::Win, true),
        SimSort::Equity => (PlaySort::SimEquity, true),
    }
}

/// What a play sorts by: its rank, its score and static equity as shown
/// (with any challenge bonus), the sim's equity, win % and blended utility, the two parts
/// of its static equity the engine reports apart, and its raw equity (with
/// any challenge bonus).
struct PlayKeys {
    rank: Option<usize>,
    score: i32,
    equity: f64,
    win: Option<f64>,
    utility: Option<f64>,
    sim_equity: Option<f64>,
    leave_value: Option<f64>,
    pat: Option<f64>,
    raw_equity: Option<f64>,
    /// Whether another play is sure to be worth at least as much.
    dominated: bool,
}

/// The least iterations that make a dominated play's results worth showing
/// (the engine's BAI_MIN_PROVEN_SAMPLES): it has as many when it was the move
/// played, or was simmed on its own.
const LEAST_TRUSTED_ROLLOUTS: u64 = 30;

/// Whether a column of the Sim list is a result of the sim.
fn is_sim_result(column: PlayColumn) -> bool {
    matches!(
        column,
        PlayColumn::SimEquity
            | PlayColumn::Win
            | PlayColumn::Utility
            | PlayColumn::Iterations
            | PlayColumn::Plies
    )
}

/// How a play's equity adds up: its score (with any challenge bonus), its
/// leave's value (with its pool shift), its PAT and, where there is one, the
/// opening's or the pre-endgame's adjustment. Empty when the engine didn't
/// report the parts.
fn equity_sum(mv: &Move, bonus: i32) -> String {
    let Some(leave_value) = mv.leave_value else {
        return String::new();
    };
    let signed = |value: f64| {
        let sign = if value < -0.049 { '-' } else { '+' };
        format!("{sign} {}", crate::i18n::decimal(value.abs(), 1))
    };
    let score = mv.score + bonus;
    let pat = mv.pat.unwrap_or(0.0);
    let equity = mv.equity + f64::from(bonus);
    let other = mv.equity - f64::from(mv.score) - leave_value - pat;
    let (leave, pat) = (signed(leave_value), signed(pat));
    let equity = crate::i18n::decimal(equity, 1);
    // The parts are as the engine rounds them: less than this is no part.
    if other.abs() < 0.15 {
        // i18n: how a play's equity adds up, as "26 score + 3.3 leave - 0.8 PAT = 28.5"; {leave} and {pat} have their signs.
        tr!(
            "{score} score {leave} leave {pat} PAT = {equity}",
            score,
            leave,
            pat,
            equity
        )
    } else {
        // i18n: how a play's equity adds up, as "26 score + 3.3 leave - 0.8 PAT - 2.0 opening or pre-endgame adjustment = 26.5"; {leave}, {pat} and {other} have their signs.
        tr!("{score} score {leave} leave {pat} PAT {other} opening or pre-endgame adjustment = {equity}", score, leave, pat, other = signed(other), equity)
    }
}

/// What a dominated play's row says of it: the play as good or better, and
/// how much more that scores.
fn dominated_by_text(play: &str, less: usize) -> String {
    if less == 0 {
        // i18n: a play in the Sim list that comes to the same as another, {play}, as "13C OoN".
        tr!("Same as {play}, the same score", play)
    } else {
        // i18n: a play in the Sim list that comes to the same as another, {play}, as "13C OoN", but scores less.
        trn!(
            "Same as {play}, {n} point less",
            "Same as {play}, {n} points less",
            less,
            play
        )
    }
}

/// The plays' indices in the order `column` puts them, high to low when
/// `descending`; plays with no value for it (no rank, no win %) last, and
/// ties in the engine's order. Dominated plays go below all the others
/// either way.
fn sort_plays(keys: &[PlayKeys], column: PlaySort, descending: bool) -> Vec<usize> {
    let value = |keys: &PlayKeys| -> Option<f64> {
        match column {
            PlaySort::Rank => keys.rank.map(|rank| rank as f64),
            PlaySort::Score => Some(f64::from(keys.score)),
            PlaySort::Equity => Some(keys.equity),
            PlaySort::Win => keys.win,
            PlaySort::Utility => keys.utility,
            PlaySort::LeaveValue => keys.leave_value,
            PlaySort::Pat => keys.pat,
            PlaySort::RawEquity => keys.raw_equity,
            PlaySort::SimEquity => keys.sim_equity,
        }
    };
    let mut order: Vec<usize> = (0..keys.len()).collect();
    order.sort_by(|&first, &second| {
        let by_value = match (value(&keys[first]), value(&keys[second])) {
            (Some(left), Some(right)) => {
                let ordering = left.total_cmp(&right);
                if descending {
                    ordering.reverse()
                } else {
                    ordering
                }
            }
            (Some(_), None) => std::cmp::Ordering::Less,
            (None, Some(_)) => std::cmp::Ordering::Greater,
            (None, None) => std::cmp::Ordering::Equal,
        };
        keys[first]
            .dominated
            .cmp(&keys[second].dominated)
            .then(by_value)
    });
    order
}

/// Picks the play at `index` alone and puts the keyboard on its row, as
/// ↑ and ↓ do.
fn step_to_play(state: AppState, index: usize) {
    state.pick_only(index);
    document::eval(&format!(
        "requestAnimationFrame(() => {{ const row = document.getElementById('choice-{index}'); if (row) {{ row.focus({{preventScroll: true}}); row.scrollIntoView({{block: 'nearest'}}); }} }});"
    ));
}

/// A figure of the status strip, in its chip: a word before it, the
/// number, and its unit (shorter in a narrow panel).
struct StatChip {
    lead: &'static str,
    value: String,
    unit: String,
    short_unit: &'static str,
    title: String,
}

impl StatChip {
    fn new(value: String, unit: impl Into<String>, short_unit: &'static str) -> StatChip {
        StatChip {
            lead: "",
            value,
            unit: unit.into(),
            short_unit,
            title: String::new(),
        }
    }

    /// Words alone, with no number.
    fn words(text: &'static str) -> StatChip {
        StatChip {
            lead: text,
            ..StatChip::new(String::new(), "", "")
        }
    }

    fn seconds(seconds: f64) -> StatChip {
        // i18n: the unit of a time in seconds, after the number: "2.5 s".
        let unit = trc!("unit", "s");
        StatChip::new(crate::i18n::decimal(seconds, 1), unit, unit)
    }
}

/// What a pre-endgame solve's stages are, for its stage chip.
const PEG_STAGES_ABOUT: &str = n!("The solve goes in stages: the first ranks every play, and each stage after solves the plays the one before ranked best, a ply deeper, so the count of plays starts again at each stage, often with fewer plays");

/// The status strip's figures for the analysis `sim` shows.
fn status_chips(
    sim: &crate::state::SimStatus,
    sim_plies: u32,
    lines_progress: &str,
    endgame_clock: f64,
    inferring_first: bool,
) -> Vec<StatChip> {
    match sim.kind {
        AnalysisKind::Infer => vec![StatChip::seconds(sim.seconds)],
        AnalysisKind::Peg if sim.searched_out => {
            vec![
                StatChip::words(tr!("Solved")),
                StatChip::seconds(sim.seconds),
            ]
        }
        AnalysisKind::Peg if sim.stage <= 0 => vec![
            StatChip::words(tr!("Ranking the plays")),
            StatChip::seconds(sim.seconds),
        ],
        // The plays count is the stage's: each stage solves the plays the
        // one before ranked best, a ply deeper, so it starts again (often
        // with fewer plays) at each, which the chips say as one.
        AnalysisKind::Peg => vec![
            // i18n: a pre-endgame solve's chip, "stage 2: 5 of 12 plays": the word before the figures.
            StatChip {
                lead: tr!("stage"),
                title: crate::i18n::text(PEG_STAGES_ABOUT).to_string(),
                ..StatChip::new(
                    // i18n: a pre-endgame solve's stage, and its plays solved of all.
                    tr!(
                        "{stage}: {done} of {total}",
                        stage = sim.stage,
                        done = sim.completed,
                        total = sim.total
                    ),
                    // i18n: the unit after a pre-endgame stage's count of plays, and that unit shortened for a narrow panel ("pl").
                    trc!("unit", "plays"),
                    trc!("unit", "pl"),
                )
            },
            // i18n: a chip, "3 deep": how deep, in plies, the solve searches; shortened "dp" in a narrow panel.
            StatChip::new(
                sim.depth.to_string(),
                trc!("unit", "deep"),
                trc!("unit", "dp"),
            ),
            StatChip::seconds(sim.seconds),
        ],
        AnalysisKind::Endgame if sim.searched_out && sim.running => vec![
            // i18n: a chip: the endgame's best line was found in this many seconds, "best line in 2.5 s".
            StatChip {
                lead: tr!("best line in"),
                ..StatChip::seconds(sim.seconds)
            },
            StatChip {
                title: lines_progress.to_string(),
                ..StatChip::new(lines_progress.to_string(), "", "")
            },
            StatChip::new(
                format!("{:.0}", sim.elapsed),
                trc!("unit", "s"),
                trc!("unit", "s"),
            ),
        ],
        AnalysisKind::Endgame if sim.searched_out => vec![
            StatChip::words(tr!("Searched to the end")),
            StatChip::seconds(endgame_clock),
        ],
        AnalysisKind::Endgame if sim.depth > 0 => vec![
            // i18n: a chip, "depth 7": the depth, in plies, the endgame search is at.
            StatChip::new(
                sim.depth.to_string(),
                trc!("unit", "depth"),
                trc!("unit", "dp"),
            ),
            StatChip::seconds(endgame_clock),
        ],
        AnalysisKind::Endgame => vec![
            StatChip::words(tr!("Starting")),
            StatChip::seconds(endgame_clock),
        ],
        AnalysisKind::Sim if inferring_first => vec![StatChip::seconds(sim.seconds)],
        AnalysisKind::Sim => {
            let mut chips = vec![
                // i18n: the unit after a sim's count of plies, "2 plies", and that unit shortened for a narrow panel ("pl", for plies, not plays).
                StatChip::new(
                    sim_plies.to_string(),
                    trn!("ply", "plies", sim_plies),
                    trc!("unit, plies", "pl"),
                ),
                // i18n: "it": iterations, after their count, "16.2k it".
                StatChip {
                    title: trn!("{n} iteration", "{n} iterations", sim.iterations),
                    ..StatChip::new(
                        short_count(sim.iterations),
                        trc!("unit", "it"),
                        trc!("unit", "it"),
                    )
                },
                StatChip::seconds(sim.seconds),
            ];
            if sim.seconds >= 0.5 && sim.iterations > 0 {
                let rate = (sim.iterations as f64 / sim.seconds).round() as u64;
                chips.push(StatChip {
                    title: trn!("{n} iteration a second", "{n} iterations a second", rate),
                    // i18n: a rate, a second: "1.2k /s".
                    ..StatChip::new(short_count(rate), trc!("unit", "/s"), trc!("unit", "/s"))
                });
            }
            chips
        }
    }
}

fn short_count(count: u64) -> String {
    // A round count without its ".0": 10k, not 10.0k.
    let tenths = |value: f64, unit: &str| {
        let text = format!("{value:.1}");
        let text = text.strip_suffix(".0").unwrap_or(&text);
        format!("{}{unit}", crate::i18n::number_text(text))
    };
    match count {
        0..=9_999 => count.to_string(),
        10_000..=99_999 => tenths(count as f64 / 1e3, "k"),
        100_000..=999_999 => format!("{}k", count / 1000),
        _ => tenths(count as f64 / 1e6, "M"),
    }
}

/// Who moves at ply `ply` (0 the reply) after a play by `mover`.
pub(crate) fn ply_owner(ply: usize, mover: usize) -> usize {
    if ply.is_multiple_of(2) {
        1 - mover.min(1)
    } else {
        mover.min(1)
    }
}

/// A ply's column title, in words.
pub(crate) fn ply_title(ply: usize) -> String {
    let opponent = ply.is_multiple_of(2);
    match (opponent, ply / 2) {
        (true, 0) => tr!("The opponent's next turn").to_string(),
        (false, 0) => tr!("Your next turn").to_string(),
        (true, 1) => tr!("The opponent's second turn").to_string(),
        (false, 1) => tr!("Your second turn").to_string(),
        (true, 2) => tr!("The opponent's third turn").to_string(),
        (false, 2) => tr!("Your third turn").to_string(),
        // i18n: {turn} counts the player's turns after the play: 4 for the fourth.
        (true, later) => tr!("The opponent's turn {turn}", turn = later + 1),
        (false, later) => tr!("Your turn {turn}", turn = later + 1),
    }
}

/// What can be done with the plays picked, at the pointer.
#[component]
fn PicksMenu(
    x: f64,
    y: f64,
    tab: EngineTab,
    /// Whether the plays can be simmed; `None` when a sim isn't offered.
    can_sim: Option<bool>,
    /// The solve offered for the plays, endgame or pre-endgame, and
    /// whether it can start.
    solve: Option<(AnalysisKind, bool)>,
    can_remove: bool,
    count: usize,
    /// The one play picked, to commit.
    commit: Option<String>,
    /// The one play picked, when it can be marked with challenge bonuses,
    /// and how many it has; the points of one bonus.
    bonus: Option<(String, u32)>,
    bonus_points: u32,
    onclose: EventHandler<()>,
) -> Element {
    let mut move_text = use_context::<AppState>().move_text;
    let state = use_context::<AppState>();
    let sim_label = if tab == EngineTab::Sim {
        let iterations = crate::i18n::count(state.sim_to_target());
        trn!(
            "Sim the play selected to {iterations} iterations each",
            "Sim the {n} plays selected to {iterations} iterations each",
            count,
            iterations
        )
    } else {
        trn!("Sim the play selected", "Sim the {n} plays selected", count)
    };
    rsx! {
        div {
            class: "context-scrim",
            onclick: move |_| onclose.call(()),
            oncontextmenu: move |event| {
                event.prevent_default();
                onclose.call(());
            },
        }
        div {
            class: "menu-list context-menu",
            role: "menu",
            "aria-label": tr!("Selected plays"),
            tabindex: "-1",
            style: "left: min({x}px, calc(100vw - 300px)); top: min({y}px, calc(100vh - 140px));",
            onmounted: move |element| async move {
                let _ = element.data().set_focus(true).await;
            },
            onkeydown: move |event| {
                if event.key() == Key::Escape {
                    event.stop_propagation();
                    onclose.call(());
                }
            },
            // The play's challenge bonuses, which stay open as they step.
            if let Some((bonus_ucgi, count)) = bonus.filter(|_| bonus_points > 0) {
                div { class: "menu-bonus",
                    span { {tr!("Challenge bonus")} }
                    BonusSteps {
                        total: count * bonus_points,
                        step: bonus_points,
                        onchange: move |points: u32| {
                            state.set_bonus_count(&bonus_ucgi, points / bonus_points.max(1));
                        },
                    }
                }
            }
            if let Some(ucgi) = commit {
                button {
                    role: "menuitem",
                    onclick: move |_| {
                        onclose.call(());
                        state.clear_draft();
                        move_text.set(String::new());
                        state.commit_move(ucgi.clone());
                    },
                    span { {tr!("Commit this play")} }
                    span { class: "menu-keys", "aria-hidden": "true", "Enter" }
                }
            }
            if let Some(can_sim) = can_sim {
                button {
                    role: "menuitem",
                    disabled: !can_sim,
                    title: if tab == EngineTab::Sim { tr!("Sim each until it has this many iterations (set in the bar below the list), adding to its statistics") } else { tr!("A new sim of just these plays") },
                    onclick: move |_| {
                        onclose.call(());
                        state.sim_picked();
                    },
                    span { "{sim_label}" }
                }
            }
            if let Some((kind, can_solve)) = solve {
                button {
                    role: "menuitem",
                    disabled: !can_solve,
                    onclick: move |_| {
                        onclose.call(());
                        state.solve_picked();
                    },
                    span {
                        if kind == AnalysisKind::Endgame {
                            {trn!("Solve the endgame over the play selected", "Solve the endgame over the {n} plays selected", count)}
                        } else {
                            {trn!("Solve the PEG over the play selected", "Solve the PEG over the {n} plays selected", count)}
                        }
                    }
                }
            }
            if matches!(tab, EngineTab::Moves | EngineTab::Sim) {
                button {
                    role: "menuitem",
                    disabled: !can_remove,
                    onclick: move |_| {
                        onclose.call(());
                        state.remove_picked();
                    },
                    span { {trn!("Remove it from the list", "Remove them from the list", count)} }
                    span { class: "menu-keys", "aria-hidden": "true", "Delete" }
                }
            }
            button {
                role: "menuitem",
                onclick: move |_| {
                    onclose.call(());
                    state.clear_picks();
                },
                span { {tr!("Deselect all")} }
            }
        }
    }
}

/// An endgame line's moves after its first, each a row under the play's in
/// the table's columns: its score, the spread after it and the value
/// through it, both for the player to move at the start; then, once a move
/// ends the game, a row for the tiles left on the other rack, the points
/// they give and the spread and value with them, which are the line's.
/// Choosing a move shows the board through it.
#[component]
fn EndgameStepRows(
    first: String,
    index: usize,
    line: Vec<EndgameMove>,
    exact: usize,
    provisional: bool,
    start_spread: i32,
    line_cols: usize,
) -> Element {
    let state = use_context::<AppState>();
    let mut preview = state.line_preview;
    let through = preview
        .read()
        .as_ref()
        .filter(|(shown, _)| *shown == first)
        .map(|(_, steps)| *steps)
        .filter(|_| *state.selected.read() == Some(index));
    let players = state
        .record
        .read()
        .as_ref()
        .map(|record| record.players.clone())
        .unwrap_or_default();
    let spreads = running_spreads(&line);
    let mover = line.first().map_or(0, |step| step.player);
    let notation = state.notation();
    rsx! {
        for (step_index, step) in line.into_iter().enumerate() {
            {
                // The tiles left when this move ends the game count apart,
                // in a row of their own.
                let rack_points = step.rack_points.unwrap_or(0);
                let signed_rack_points = if step.player == mover { rack_points } else { -rack_points };
                let after_move = spreads[step_index] - signed_rack_points;
                let left = step.opponent_rack.clone().filter(|_| step.rack_points.is_some());
                let beyond = !provisional && exact > 0 && step_index >= exact;
                let who = players.get(step.player).cloned().unwrap_or_default();
                // i18n: a move of an endgame line, for screen readers: who makes it, the move, its score, and the spread after it.
                let label = trn!(
                    "{player}: {play}, {n} point, spread {spread}",
                    "{player}: {play}, {n} points, spread {spread}",
                    step.mv.score.max(0),
                    player = who,
                    play = notation.move_text(&step.mv.text),
                    spread = signed(start_spread + after_move)
                );
                let shown = through == Some(step_index + 1);
                let first = first.clone();
                let mut show = move || {
                    if shown {
                        preview.set(None);
                    } else {
                        if *state.selected.read() != Some(index) {
                            state.pick_only(index);
                        }
                        preview.set(Some((first.clone(), step_index + 1)));
                    }
                };
                rsx! {
                    if step_index > 0 {
                        tr {
                            key: "step-{step_index}",
                            class: if shown { "step-row shown-step" } else { "step-row" },
                            tabindex: "0",
                            title: if beyond { tr!("Past the exact search: a greedy playout. Choose it to show the board through this move.") } else { tr!("Show the board through this move") },
                            "aria-label": "{label}",
                            "aria-current": if shown { "step" } else { "false" },
                            onclick: {
                                let mut show = show.clone();
                                move |_| show()
                            },
                            onkeydown: move |event| {
                                if crate::components::activates(&event) {
                                    event.prevent_default();
                                    show();
                                }
                            },
                            td {}
                            td { class: "mono play-cell",
                                div { class: "play-line step-play",
                                    span { class: "muted step-number", "{step_index + 1}." }
                                    span { class: if beyond { "play-text beyond" } else { "play-text" }, {notation.move_text(&step.mv.text)} }
                                }
                            }
                            td { class: "num", "{step.mv.score}" }
                            td { class: "num", "{signed(start_spread + after_move)}" }
                            td { class: "num", "{signed(after_move)}" }
                            td {}
                            if line_cols > 0 {
                                td { colspan: "{line_cols}" }
                            }
                        }
                    }
                    if let Some(left) = left {
                        tr {
                            key: "left-{step_index}",
                            class: "step-row rack-left-row",
                            "aria-label": trn!("Tiles left on the other rack: {tiles}, {n} point", "Tiles left on the other rack: {tiles}, {n} points", rack_points.max(0), tiles = left),
                            td {}
                            td { class: "mono play-cell",
                                div { class: "play-line step-play",
                                    span { class: "muted step-number" }
                                    span { class: "play-text", title: tr!("The tiles left on the other rack"), "({left})" }
                                }
                            }
                            td { class: "num", "{rack_points}" }
                            td { class: "num", "{signed(start_spread + spreads[step_index])}" }
                            td { class: "num", "{signed(spreads[step_index])}" }
                            td {}
                            if line_cols > 0 {
                                td { colspan: "{line_cols}" }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// The cells of an endgame line's Line column: each move after the first,
/// marked past the exact search, and after the move that ends the game the
/// tiles left on the other rack with the points they give. Moves are
/// written in `notation`.
fn line_cells(endgame: &EndgameChoice, notation: Notation) -> Vec<(String, bool)> {
    let mut cells = Vec::new();
    for (index, step) in endgame.line.iter().enumerate() {
        if index > 0 {
            let beyond = !endgame.provisional && endgame.exact > 0 && index >= endgame.exact;
            cells.push((notation.move_text(&step.mv.text), beyond));
        }
        if let (Some(rack), Some(points)) = (&step.opponent_rack, step.rack_points) {
            cells.push((format!("({rack} +{points})"), false));
        }
    }
    cells
}

/// A spread or value with its sign: +12, -3, 0.
fn signed(points: i32) -> String {
    if points == 0 {
        "0".to_string()
    } else {
        format!("{points:+}")
    }
}

/// The spread after each move of a line, for the player who makes its
/// first move: their scores count for them, the other's against, and the
/// tiles left on a rack when the game ends go to whoever went out.
fn running_spreads(line: &[EndgameMove]) -> Vec<i32> {
    let Some(mover) = line.first().map(|step| step.player) else {
        return Vec::new();
    };
    let mut spread = 0;
    line.iter()
        .map(|step| {
            let points = step.mv.score + step.rack_points.unwrap_or(0);
            if step.player == mover {
                spread += points;
            } else {
                spread -= points;
            }
            spread
        })
        .collect()
}

/// A column of the Infer tab's letters, to sort them by.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum InferSort {
    Letter,
    Kept,
    Random,
    /// The chance kept less a random draw's.
    Diff,
    /// An exchange's: the chance it threw one back.
    Threw,
    /// The chance thrown back less a random draw's.
    ThrewDiff,
}

/// Sorts the letters by `column`, ties in letter order either way. `thrown`
/// is each letter's chance of being among the tiles an exchange threw back,
/// by letter (empty for a tile placement).
fn rank_letters(
    letters: &mut [LetterOdds],
    thrown: &HashMap<String, LetterOdds>,
    column: InferSort,
    descending: bool,
) {
    let key = |odds: &LetterOdds| {
        let threw = thrown.get(&odds.letter);
        match column {
            InferSort::Letter => 0.0,
            InferSort::Kept => odds.pct,
            InferSort::Random => odds.random_pct,
            InferSort::Diff => odds.pct - odds.random_pct,
            InferSort::Threw => threw.map_or(0.0, |threw| threw.pct),
            InferSort::ThrewDiff => threw.map_or(0.0, |threw| threw.pct - threw.random_pct),
        }
    };
    letters.sort_by(|a, b| {
        let ordering = if column == InferSort::Letter {
            a.letter.cmp(&b.letter)
        } else {
            key(a).total_cmp(&key(b))
        };
        let ordering = if descending {
            ordering.reverse()
        } else {
            ordering
        };
        ordering.then_with(|| a.letter.cmp(&b.letter))
    });
}

/// A column of the Infer tab's likeliest racks, to sort them by.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum RackSort {
    /// The tiles kept, alphabetically.
    Kept,
    /// An exchange's tiles thrown back, alphabetically.
    Threw,
    /// How likely the rack is.
    Pct,
    /// The leave's value.
    Value,
}

/// Sorts the racks by `column`, ties likeliest first either way.
fn rank_racks(leaves: &mut [InferredLeave], column: RackSort, descending: bool) {
    leaves.sort_by(|a, b| {
        let ordering = match column {
            RackSort::Kept => a.leave.cmp(&b.leave),
            RackSort::Threw => a.exchanged.cmp(&b.exchanged),
            RackSort::Pct => a.pct.total_cmp(&b.pct),
            RackSort::Value => a.equity.total_cmp(&b.equity),
        };
        let ordering = if descending {
            ordering.reverse()
        } else {
            ordering
        };
        ordering.then_with(|| b.pct.total_cmp(&a.pct))
    });
}

/// The move an inference is of, as the history writes it ("13C FEE"),
/// "exch 3" for an exchange or "pass": the last move before the cursor
/// (past a challenge bonus), or the inference's tiles when it isn't a
/// play of them.
fn inferred_play_text(state: AppState, inference: &Inference) -> String {
    if inference.exchanged > 0 {
        return state
            .notation()
            .move_text(&format!("exch {}", inference.exchanged));
    }
    if inference.played.is_empty() {
        return trc!("noun", "pass").to_string();
    }
    let cursor = *state.cursor.read();
    let record = state.record.read();
    let Some(record) = record.as_ref() else {
        return inference.played.clone();
    };
    let events = record.events();
    let end = cursor.min(events.len());
    events[..end]
        .iter()
        .enumerate()
        .rev()
        .find(|(_, event)| !event.description.starts_with('('))
        .filter(|(_, event)| is_tile_play(&event.description))
        .and_then(|(index, event)| {
            record
                .position(index)
                .ok()
                .map(|position| display_move_text(&position, &event.description))
        })
        .map(|text| state.notation().move_text(&text))
        .unwrap_or_else(|| inference.played.clone())
}

/// Whether a GCG move places tiles: not a pass, exchange, phony taken off,
/// challenge bonus or end-of-game tiles.
fn is_tile_play(description: &str) -> bool {
    !(description.is_empty() || description.starts_with('-') || description.starts_with('('))
}

/// `value` percent with `places` decimals, as the language spoken writes it.
fn percent(value: f64, places: usize) -> String {
    crate::i18n::percent(&format!("{value:.places$}"))
}

/// A chance, in percent, as a whole percentage, with "<1%" and ">99%" for the
/// chances that would round to a certainty they aren't.
fn chance_text(pct: f64) -> String {
    if pct > 0.0 && pct < 0.5 {
        format!("<{}", percent(1.0, 0))
    } else if (99.5..100.0).contains(&pct) {
        format!(">{}", percent(99.0, 0))
    } else {
        percent(pct, 0)
    }
}

/// A temperature or margin in points: whole numbers without a decimal point.
fn points_text(points: f64) -> String {
    if points.fract() == 0.0 {
        format!("{points:.0}")
    } else {
        crate::i18n::decimal(points, 1)
    }
}

/// What the inference says of the player's tiles and of the bag, as the TUI
/// shows it above its candidates: how much the play told it and how it
/// weighed the racks, and how the tiles kept (and those an exchange threw
/// back), and a tile of the bag left to draw from, measure against random
/// ones. Their letters are in the letters table below it.
#[component]
fn InferenceSummaryView(summary: InferenceSummary, belief: bool) -> Element {
    let weighing = if summary.temperature > 0.0 {
        // i18n: the inference's temperature, in points: how softly it weighs the racks.
        tr!(
            "temperature {points}",
            points = points_text(summary.temperature)
        )
    } else {
        // i18n: the inference's margin, in points: racks whose best play was within it of the play made are kept.
        tr!("margin {points}", points = points_text(summary.margin))
    };
    let weighing_title = if summary.temperature > 0.0 {
        tr!("Each rack weighed by how close the play is to its best, softened by this many points")
    } else {
        tr!("The racks kept: those whose best play was within this many points of the play made")
    };
    // The tiles kept, and those an exchange threw back (`true`).
    let groups: Vec<(bool, InferredTiles)> = [(false, &summary.kept), (true, &summary.thrown)]
        .into_iter()
        .filter_map(|(threw, tiles)| tiles.clone().map(|tiles| (threw, tiles)))
        .collect();
    rsx! {
        div { class: "inference-summary",
            div { class: "muted small",
                if let Some(bits) = summary.telegraphed_bits {
                    span { title: tr!("How much the play told about the rack: 1 bit more each time it halves the draws left"),
                        // i18n: how much information, in bits, the play gave away about the rack.
                        {tr!("Told {bits} bits", bits = crate::i18n::decimal(bits, 1))}
                        " · "
                    }
                }
                // The belief network weighs racks by what it learned, with
                // no temperature or margin.
                if belief {
                    span { title: tr!("Each rack weighed by the belief network's guess"), {tr!("weighed by the network")} }
                } else {
                    span { title: "{weighing_title}", "{weighing}" }
                }
            }
            table { class: "choices inference-measures",
                thead {
                    tr {
                        th {}
                        th { class: "num", title: tr!("Their mean value as a leave, in points; for the bag, a tile's as a leave of one. In brackets, as many random tiles' (for the bag, a tile of a full bag)"), {tr!("Value")} }
                        th { class: "num", title: tr!("Their mean face value; for the bag, a tile's. In brackets, as many random tiles' (for the bag, a tile of a full bag)"), {tr!("Points")} }
                        th { class: "num", title: tr!("Their mean number of vowels; for the bag, the share of its tiles. In brackets, as many random tiles' (for the bag, a full bag's)"), {tr!("Vowels")} }
                    }
                }
                tbody {
                    for (threw, tiles) in groups.iter() {
                        tr { key: "{threw}",
                            // i18n: "Kept 3": the 3 tiles the player kept; "Threw 4": the 4 an exchange threw back.
                            td { title: tr!("Against as many tiles drawn at random from those unseen"),
                                if *threw { {tr!("Threw {count}", count = tiles.count)} } else { {tr!("Kept {count}", count = tiles.count)} }
                            }
                            td { class: "num",
                                if let (Some(value), Some(random)) = (tiles.leave_value, tiles.leave_value_random) {
                                    Measure { value: signed_tenths(value), random: signed_tenths(random) }
                                } else {
                                    span { class: "muted", title: tr!("A whole rack has no leave value"), "–" }
                                }
                            }
                            td { class: "num",
                                Measure { value: crate::i18n::decimal(tiles.face_value, 1), random: crate::i18n::decimal(tiles.face_value_random, 1) }
                            }
                            td { class: "num",
                                Measure { value: crate::i18n::decimal(tiles.vowels, 1), random: crate::i18n::decimal(tiles.vowels_random, 1) }
                            }
                        }
                    }
                    if let Some(bag) = summary.bag.clone() {
                        BagRow { bag, full_bag: summary.full_bag.clone() }
                    }
                }
            }
        }
    }
}

/// A letter's chance of being among the tiles an exchange threw back, and
/// how much that is above a random draw's; dimmed when well below it.
#[component]
fn ThrownCells(odds: Option<LetterOdds>) -> Element {
    let Some(odds) = odds else {
        return rsx! {
            td { class: "num threw-start muted", "–" }
            td {}
        };
    };
    let diff = odds.pct - odds.random_pct;
    let class = if diff < -5.0 { "num odds-down" } else { "num" };
    rsx! {
        // i18n: {chance} is a percentage, "12%": the chance for as many tiles drawn at random.
        td { class: "{class} threw-start", title: tr!("{chance} at random", chance = chance_text(odds.random_pct)), {percent(odds.pct, 0)} }
        td { class: "{class}", "{diff:+.0}" }
    }
}

/// A value with its sign and a decimal, as the language spoken writes it:
/// +1.5, -0.3.
fn signed_tenths(value: f64) -> String {
    crate::i18n::number_text(&format!("{value:+.1}"))
}

/// A measure of some tiles, and in brackets a random draw's.
#[component]
fn Measure(value: String, random: String) -> Element {
    rsx! {
        "{value}"
        span { class: "muted", " ({random})" }
    }
}

/// The measures row of a tile of the bag the player on turn draws from,
/// against a tile of a full bag.
#[component]
fn BagRow(bag: BagMeasures, full_bag: BagMeasures) -> Element {
    rsx! {
        tr {
            // i18n: {tiles} is how many tiles are in the bag.
            td { title: tr!("A tile of the {tiles} in the bag the player on turn draws from. In brackets, a tile of a full bag", tiles = bag.tiles), {tr!("Bag")} }
            td { class: "num",
                Measure { value: crate::i18n::number_text(&format!("{:+.2}", bag.tile_value)), random: crate::i18n::number_text(&format!("{:+.2}", full_bag.tile_value)) }
            }
            td { class: "num",
                Measure { value: crate::i18n::decimal(bag.face_value, 2), random: crate::i18n::decimal(full_bag.face_value, 2) }
            }
            td { class: "num",
                Measure { value: percent(bag.vowel_pct, 0), random: percent(full_bag.vowel_pct, 0) }
            }
        }
    }
}

/// The plays whose inferences carry over into the one shown, oldest first,
/// small, then the one shown: what each one's inference says they kept, a
/// row each, to follow across their turns.
#[component]
fn CarryChart(carried: Vec<CarriedPlay>, inference: Inference, what: String) -> Element {
    let state = use_context::<AppState>();
    let notation = state.notation();
    let inferring = *state.carry_inferring.read();
    let score = if inference.exchanged == 0 && !inference.played.is_empty() {
        format!(" · {}", inference.score)
    } else {
        String::new()
    };
    rsx! {
        table { class: "choices inference-chart",
            thead {
                tr {
                    th { title: tr!("Their plays since their last bingo (or the game's start), whose inferences carry over into the last"), {trc!("noun", "Play")} }
                    th { class: "num", title: tr!("How many tiles they kept"), {tr!("Kept")} }
                    th { class: "num", title: tr!("The tiles kept's mean value as a leave, in points. In brackets, as many random tiles'"), {tr!("Value")} }
                    th { class: "num", title: tr!("Their mean face value. In brackets, as many random tiles'"), {tr!("Points")} }
                    th { class: "num", title: tr!("Their mean number of vowels. In brackets, as many random tiles'"), {tr!("Vowels")} }
                    // i18n: Top ±: the letter most likelier kept than at random. "Kept" and "Rand" are the Infer tab's column headings.
                    th { title: tr!("The letter they most likelier kept than a random draw would have: Kept less Rand"), {trc!("column heading", "Top ±")} }
                }
            }
            tbody {
                for play in carried.iter() {
                    match state.carried_inference(play) {
                        Some(Some(earlier)) => rsx! {
                            CarryRow { key: "{play.event}", class: "carried", play: format!("{} · {}", notation.move_text(&play.text), play.score), inference: earlier }
                        },
                        found => rsx! {
                            tr { key: "{play.event}", class: "carried",
                                td { class: "mono", "{notation.move_text(&play.text)} · {play.score}" }
                                td { class: "muted", colspan: "5",
                                    if found.is_none() && inferring { {tr!("Inferring…")} } else if found.is_none() { {tr!("Waits for the engine")} } else { {tr!("Couldn't be inferred")} }
                                }
                            }
                        },
                    }
                }
                CarryRow { class: "current", play: format!("{what}{score}"), inference }
            }
        }
    }
}

/// A row of the carry-over chart: a play, and what its inference says they
/// kept.
#[component]
fn CarryRow(class: String, play: String, inference: Inference) -> Element {
    let kept = inference
        .summary
        .as_ref()
        .and_then(|summary| summary.kept.clone());
    let top = inference
        .letters
        .iter()
        .max_by(|left, right| {
            (left.pct - left.random_pct).total_cmp(&(right.pct - right.random_pct))
        })
        .cloned();
    rsx! {
        tr { class: "{class}",
            td { class: "mono", "{play}" }
            if let Some(kept) = kept {
                td { class: "num", "{kept.count}" }
                td { class: "num",
                    if let (Some(value), Some(random)) = (kept.leave_value, kept.leave_value_random) {
                        Measure { value: signed_tenths(value), random: signed_tenths(random) }
                    } else {
                        "–"
                    }
                }
                td { class: "num",
                    Measure { value: crate::i18n::decimal(kept.face_value, 1), random: crate::i18n::decimal(kept.face_value_random, 1) }
                }
                td { class: "num",
                    Measure { value: crate::i18n::decimal(kept.vowels, 1), random: crate::i18n::decimal(kept.vowels_random, 1) }
                }
            } else {
                td { class: "muted", colspan: "4", {tr!("No racks found")} }
            }
            td { class: "mono",
                if let Some(top) = top.filter(|_| inference.racks > 0) {
                    span { class: "strong", "{top.letter}" }
                    " {top.pct - top.random_pct:+.0}"
                }
            }
        }
    }
}

/// Which inference made the guess: a small label beside the play.
#[component]
fn InferenceSource(belief: bool) -> Element {
    let (label, title) = if belief {
        (
            tr!("Belief network"),
            tr!(
                "Guessed by {network}",
                network = crate::belief::belief_credit()
            ),
        )
    } else {
        (
            "MAGPIE",
            { tr!("MAGPIE's own inference: the racks for which the play was close to their best") }
                .to_string(),
        )
    };
    rsx! {
        span { class: if belief { "inference-source belief" } else { "inference-source" }, title: "{title}",
            // i18n: said aloud: {source} is "Belief network" or "MAGPIE".
            span { class: "visually-hidden", {tr!("Inferred by {source}", source = label)} }
            span { "aria-hidden": "true", "{label}" }
        }
    }
}

/// Tiles known from a phony taken back, each drawn as a tile, solid: the
/// guessed ones beside them are plain letters.
#[component]
pub fn KnownTiles(tiles: Vec<String>) -> Element {
    rsx! {
        span { class: "known-tiles",
            for (index, tile) in tiles.iter().enumerate() {
                span { key: "{index}", class: "known-tile", "{tile}" }
            }
        }
    }
}

/// A rack guessed around tiles known from a phony: the known ones as tiles,
/// then the guessed ones as letters.
#[component]
fn KnownRackCell(rack: String, known: Vec<String>) -> Element {
    let (held, guessed) = crate::belief::split_known(&rack, &known);
    let spoken = // i18n: a rack said aloud: {known} and {guessed} are tiles, as AG and INRST.
        tr!("{known} known, {guessed} guessed", known = held.concat(), guessed = guessed.concat());
    let guessed = guessed.concat();
    rsx! {
        td { class: "known-rack", "aria-label": "{spoken}", title: "{spoken}",
            KnownTiles { tiles: held }
            span { class: "mono guessed-tiles", "{guessed}" }
        }
    }
}

/// The phony the player inferred took back, and the tiles of it they still
/// hold: "Bob took back GOATI; they still hold A G I O T".
#[component]
pub fn PhonyLine(note: crate::belief::PhonyNote) -> Element {
    let notation = use_context::<AppState>().notation();
    let plays = note
        .phonies
        .iter()
        .map(|phony| crate::belief::phony_on_turn(&notation.move_text(&phony.play), phony.turn))
        .collect::<Vec<_>>()
        .join(", ");
    // i18n: {held} is a sentence, "Bob took back GOATI; they still hold A G I O T."; {plays} the plays taken back, as 9D GOATI.
    let title = tr!("{held} The phony: {plays}.", held = note.text(), plays);
    rsx! {
        p { class: "phony-held", title: "{title}",
            "{note.lead()} "
            KnownTiles { tiles: note.tiles.clone() }
            "{note.tail()}."
        }
    }
}

/// What the player who just moved most likely kept: every letter, ranked by
/// the chance they kept one (or by how far that is from a random draw's),
/// against a random draw's; then their likeliest racks.
#[component]
fn InferenceView(inference: Inference) -> Element {
    let state = use_context::<AppState>();
    let infer_sort = state.infer_sort;
    let (sort_column, descending) = *infer_sort.read();
    let what = inferred_play_text(state, &inference);
    let carried = state.carried_plays(&inference);
    // The carried plays not yet inferred are, while the engine is idle.
    use_effect(move || {
        let _ = *state.carry_inferring.read();
        let Some(shown) = state.inference.read().clone() else {
            return;
        };
        let missing: Vec<CarriedPlay> = state
            .carried_plays(&shown)
            .into_iter()
            .filter(|play| state.carried_inference(play).is_none())
            .collect();
        state.infer_carried(missing);
    });
    let exchange = inference.exchanged > 0;
    // Which inference made it, and why not the belief network when it was
    // on; tiles known from a phony taken back, the phony named from the
    // record.
    let belief = inference.by_belief();
    let phony_note = state.phony_note();
    let unchallenged = state.unchallenged_phony();
    let just_taken_back = phony_note
        .as_ref()
        .and_then(|note| note.phonies.iter().find(|phony| phony.just_now))
        .map(|phony| phony.play.clone());
    let shape = crate::belief::inference_shape(&inference, just_taken_back.is_some());
    // A phony taken back scored nothing: no score beside it.
    let scored =
        inference.exchanged == 0 && !inference.played.is_empty() && just_taken_back.is_none();
    let what = just_taken_back
        // i18n: {play} is a move, as 9D GOATI, challenged off.
        .map(|play| {
            tr!(
                "{play} taken back",
                play = state.notation().move_text(&play)
            )
        })
        .unwrap_or(what);
    // The tiles drawn solid: those the engine says are known; for MAGPIE's
    // inference from a phony just taken back, which infers the rest of the
    // rack as if the phony had stood, the phony's own tiles from the record,
    // each rack then those and the rest.
    let from_taken_back = shape == InferenceShape::FromTakenBack;
    let known = if from_taken_back {
        phony_note
            .as_ref()
            .map(|note| note.tiles.clone())
            .unwrap_or_default()
    } else {
        inference.known_tiles()
    };
    let prefix = if from_taken_back {
        join_letters(&known)
    } else {
        String::new()
    };
    // The columns' headings: of the tiles kept, or of the whole rack.
    let (kept_label, kept_title): (&'static str, &'static str) = if from_taken_back {
        (
            // i18n: a column: the chance the other tiles have the letter; short.
            trc!("column heading", "Has"),
            tr!("The chance their other tiles have at least one, by MAGPIE's inference from the phony"),
        )
    } else if known.is_empty() {
        (
            tr!("Kept"),
            tr!("The chance they kept at least one, given the play"),
        )
    } else {
        (
            tr!("Kept"),
            tr!("The chance they kept at least one besides the known tiles, given the play"),
        )
    };
    let (rack_label, rack_title, pct_title): (&'static str, &'static str, &'static str) =
        if from_taken_back {
            (
                trc!("noun", "Rack"),
                tr!("Their rack: the phony's tiles, drawn solid, then the others MAGPIE inferred"),
                tr!("The chance of this rack"),
            )
        } else {
            (
                tr!("Kept"),
                tr!("The tiles kept, alphabetically"),
                tr!("The chance they kept this, given the play"),
            )
        };
    // An exchange's chances of each letter being among the tiles thrown back.
    let thrown: HashMap<String, LetterOdds> = inference
        .summary
        .as_ref()
        .and_then(|summary| summary.thrown.as_ref())
        .map(|thrown| {
            thrown
                .letters
                .iter()
                .map(|odds| (odds.letter.clone(), odds.clone()))
                .collect()
        })
        .unwrap_or_default();
    let has_thrown = !thrown.is_empty();
    // Sorted by a column of tiles thrown back, a tile placement's go by kept.
    let sort_column = match sort_column {
        InferSort::Threw | InferSort::ThrewDiff if !has_thrown => InferSort::Kept,
        column => column,
    };
    // The known letters are certain: they show apart, not as 100% rows.
    // MAGPIE's inference from a phony taken back gives the other tiles'
    // chances, which leave them out already.
    let mut letters = if from_taken_back {
        inference.letters.clone()
    } else {
        crate::belief::letters_besides(&inference.letters, &known)
    };
    rank_letters(&mut letters, &thrown, sort_column, descending);
    let rack_sort = state.rack_sort;
    let (rack_column, racks_descending) = *rack_sort.read();
    // Sorted by the tiles thrown back, a tile placement's go by likelihood.
    let rack_column = match rack_column {
        RackSort::Threw if !exchange => RackSort::Pct,
        column => column,
    };
    let mut leaves = inference.leaves.clone();
    rank_racks(&mut leaves, rack_column, racks_descending);
    rsx! {
        section { class: "inference", "aria-label": tr!("Inference"),
            div { class: "inference-head",
                if carried.is_empty() {
                    div { class: "inference-play mono strong",
                        "{what}"
                        if scored {
                            span { class: "muted", " · {inference.score}" }
                        }
                    }
                } else {
                    CarryChart { carried: carried.clone(), inference: inference.clone(), what: what.clone() }
                }
                if shape != InferenceShape::RandomRest {
                    InferenceSource { belief }
                }
            }
            if let (Some(reason), false) = (inference.fallback.clone(), shape == InferenceShape::RandomRest) {
                p { class: "inference-note small", role: "status",
                    {tr!("The belief network wasn't used: {reason}. This is MAGPIE's own inference.", reason)}
                }
            }
            if let Some(note) = phony_note.clone() {
                PhonyLine { note }
            } else if !known.is_empty() {
                p { class: "phony-held",
                    // i18n: tiles follow, then " from a phony they took back."
                    {tr!("They still hold")}
                    " "
                    KnownTiles { tiles: known.clone() }
                    " "
                    // i18n: after "They still hold" and tiles.
                    {tr!("from a phony they took back.")}
                }
            }
            if shape == InferenceShape::RandomRest {
                p { class: "inference-note", role: "status",
                    {tr!("The rest of their rack is a random draw from the unseen tiles: a phony taken back shows its tiles but says nothing of the others, so there is no guess to make this turn, by the belief network or MAGPIE. A sim deals them these tiles and the rest at random.")}
                }
            }
            if from_taken_back {
                p { class: "inference-note small",
                    {tr!("MAGPIE inferred their other tiles from the phony as if it had stood: the racks it would have been a good play from. The belief network doesn't guess here.")}
                }
            }
            if let (Some(word), false) = (unchallenged.clone(), belief) {
                p { class: "inference-note small",
                    if inference.racks == 0 {
                        {tr!("No racks found: the play formed {word}, not in {lexicon}, and MAGPIE's inference finds racks by weighing a play against the valid plays each rack had. Infer with the belief network (Settings ▸ Inference) to read a phony.", word, lexicon = state.game_lexicon())}
                    } else {
                        {tr!("The play formed {word}, not in {lexicon}: MAGPIE's inference weighed it against the valid plays each rack had, as if it were valid.", word, lexicon = state.game_lexicon())}
                    }
                }
            }
            if shape == InferenceShape::RandomRest {
            } else if inference.racks == 0 && (unchallenged.is_none() || belief) {
                p { class: "muted small",
                    {tr!("No racks found: the play was too far from the best options for every rack it could have been played from.")}
                }
            } else if inference.racks > 0 {
                div { class: "muted small",
                    if belief { {trn!("{n} rack drawn", "{n} racks drawn", inference.racks)} } else { {trn!("{n} rack found", "{n} racks found", inference.racks)} }
                }
                if let Some(summary) = inference.summary.clone() {
                    InferenceSummaryView { summary, belief }
                }
                div { class: "inference-columns",
                    div { class: "inference-column",
                        h4 { class: "inference-heading",
                            if has_thrown { {tr!("Letters kept and thrown")} } else if from_taken_back { {tr!("Their other tiles")} } else { {tr!("Letters kept")} }
                        }
                        if !known.is_empty() {
                            div { class: "known-letters small",
                                // i18n: tiles follow.
                                span { class: "muted", {tr!("Known:")} " " }
                                KnownTiles { tiles: known.clone() }
                                // i18n: after "Known:" and tiles.
                                span { class: "muted", " " {tr!("certain, from the phony")} }
                            }
                        }
                        table { class: "choices letter-ranks",
                            thead {
                                tr {
                                    SortHeader { label: tr!("Tile"), column: InferSort::Letter, sort: infer_sort, class: "", title: tr!("The letter") }
                                    SortHeader { label: kept_label, column: InferSort::Kept, sort: infer_sort, class: "num", title: kept_title, high_first: true }
                                    // i18n: Rand: Random, the same chance for a random draw; at most ~4 characters.
                                    SortHeader { label: trc!("column heading", "Rand"), column: InferSort::Random, sort: infer_sort, class: "num", title: tr!("At random: the same chance for a random draw"), high_first: true }
                                    SortHeader { label: "±", column: InferSort::Diff, sort: infer_sort, class: "num", title: tr!("Kept less Rand: how much likelier they kept one than a random draw would"), high_first: true }
                                    if has_thrown {
                                        // i18n: Threw: the tiles an exchange threw back into the bag.
                                        SortHeader { label: tr!("Threw"), column: InferSort::Threw, sort: infer_sort, class: "num threw-start", title: tr!("The chance they threw at least one back, given the exchange"), high_first: true }
                                        SortHeader { label: "±", column: InferSort::ThrewDiff, sort: infer_sort, class: "num", title: tr!("Threw less the same chance for as many tiles drawn at random: how much likelier they threw one back"), high_first: true }
                                    }
                                }
                            }
                            tbody {
                                for odds in letters.iter() {
                                    tr {
                                        key: "{odds.letter}",
                                        class: if odds.pct > odds.random_pct + 5.0 { "odds-up" } else if odds.pct + 5.0 < odds.random_pct { "odds-down" } else { "" },
                                        td { class: "mono strong", "{odds.letter}" }
                                        td { class: "num", {percent(odds.pct, 0)} }
                                        td { class: "num muted", {percent(odds.random_pct, 0)} }
                                        td { class: "num", "{odds.pct - odds.random_pct:+.0}" }
                                        if has_thrown {
                                            ThrownCells { odds: thrown.get(&odds.letter).cloned() }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    div { class: "inference-column",
                        h4 { class: "inference-heading", {tr!("Likeliest racks")} }
                        if !known.is_empty() {
                            div { class: "known-legend small muted",
                                KnownTiles { tiles: known.iter().take(1).cloned().collect::<Vec<_>>() }
                                " " {tr!("Tiles drawn solid are known from the phony; plain letters are guessed.")}
                            }
                        }
                        table { class: "choices",
                            thead {
                                tr {
                                    SortHeader { label: rack_label, column: RackSort::Kept, sort: rack_sort, class: "", title: rack_title }
                                    if exchange {
                                        SortHeader { label: tr!("Threw"), column: RackSort::Threw, sort: rack_sort, class: "", title: tr!("The tiles thrown back, alphabetically") }
                                    }
                                    SortHeader { label: "%", column: RackSort::Pct, sort: rack_sort, class: "num", title: pct_title, high_first: true }
                                    if !from_taken_back {
                                        SortHeader { label: tr!("Value"), column: RackSort::Value, sort: rack_sort, class: "num", title: tr!("What the leave is worth, in points"), high_first: true }
                                    }
                                }
                            }
                            tbody {
                                for (index, leave) in leaves.iter().take(20).enumerate() {
                                    tr { key: "{index}",
                                        if known.is_empty() {
                                            td { class: "mono", "{leave.leave}" }
                                        } else {
                                            KnownRackCell { rack: format!("{prefix}{}", leave.leave), known: known.clone() }
                                        }
                                        if exchange {
                                            td { class: "mono", "{leave.exchanged.clone().unwrap_or_default()}" }
                                        }
                                        td { class: "num", {percent(leave.pct, 1)} }
                                        if !from_taken_back {
                                            td { class: "num", {signed_tenths(leave.equity)} }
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

#[cfg(test)]
mod tests {

    #[test]
    fn plays_sort_by_a_column_with_the_unvalued_last() {
        use super::{sort_plays, PlayKeys, PlaySort};
        let keys = vec![
            PlayKeys {
                rank: Some(1),
                score: 20,
                equity: 30.0,
                win: Some(55.0),
                utility: Some(52.0),
                sim_equity: None,
                leave_value: None,
                pat: None,
                raw_equity: None,
                dominated: false,
            },
            PlayKeys {
                rank: Some(2),
                score: 40,
                equity: 25.0,
                win: None,
                utility: None,
                sim_equity: None,
                leave_value: None,
                pat: None,
                raw_equity: None,
                dominated: false,
            },
            PlayKeys {
                rank: None,
                score: 30,
                equity: 10.0,
                win: Some(60.0),
                utility: Some(57.0),
                sim_equity: None,
                leave_value: None,
                pat: None,
                raw_equity: None,
                dominated: false,
            },
        ];
        assert_eq!(sort_plays(&keys, PlaySort::Utility, true), [2, 0, 1]);
        assert_eq!(sort_plays(&keys, PlaySort::Rank, false), [0, 1, 2]);
        assert_eq!(sort_plays(&keys, PlaySort::Rank, true), [1, 0, 2]);
        assert_eq!(sort_plays(&keys, PlaySort::Score, true), [1, 2, 0]);
        assert_eq!(sort_plays(&keys, PlaySort::Score, false), [0, 2, 1]);
        assert_eq!(sort_plays(&keys, PlaySort::Equity, true), [0, 1, 2]);
        assert_eq!(sort_plays(&keys, PlaySort::Win, true), [2, 0, 1]);
    }

    /// A dominated play stays below the others whatever it is sorted by, but
    /// a play with few iterations keeps the place its results give it.
    #[test]
    fn dominated_plays_sort_below_the_others() {
        use super::{sort_plays, PlayKeys, PlaySort};
        let play = |rank: usize, win: f64, dominated: bool| PlayKeys {
            rank: Some(rank),
            score: win as i32,
            equity: win,
            win: Some(win),
            utility: Some(win),
            sim_equity: Some(win),
            leave_value: None,
            pat: None,
            raw_equity: None,
            dominated,
        };
        let keys = vec![
            play(1, 93.12, false),
            play(2, 95.22, false),
            play(3, 75.0, true),
            play(995, 100.0, true),
        ];
        for column in [
            PlaySort::Win,
            PlaySort::Utility,
            PlaySort::Equity,
            PlaySort::SimEquity,
            PlaySort::Score,
        ] {
            assert_eq!(sort_plays(&keys, column, true), [1, 0, 3, 2]);
            assert_eq!(sort_plays(&keys, column, false), [0, 1, 2, 3]);
        }
        assert_eq!(sort_plays(&keys, PlaySort::Rank, false), [0, 1, 2, 3]);
        assert_eq!(sort_plays(&keys, PlaySort::Rank, true), [1, 0, 3, 2]);
    }

    #[test]
    fn an_equity_adds_up_from_its_parts() {
        use super::equity_sum;
        let mut mv = crate::annotation::tests::sim_play("8D AB", 26, 50.0, 28.5, 1).mv;
        assert_eq!(equity_sum(&mv, 0), "");
        mv.leave_value = Some(3.3);
        mv.pat = Some(-0.8);
        assert_eq!(equity_sum(&mv, 0), "26 score + 3.3 leave - 0.8 PAT = 28.5");
        assert_eq!(equity_sum(&mv, 5), "31 score + 3.3 leave - 0.8 PAT = 33.5");
        mv.equity = 26.5;
        assert_eq!(
            equity_sum(&mv, 0),
            "26 score + 3.3 leave - 0.8 PAT - 2.0 opening or pre-endgame adjustment = 26.5"
        );
    }

    #[test]
    fn a_dominated_play_names_the_better_one() {
        use super::dominated_by_text;
        assert_eq!(
            dominated_by_text("13C OoN", 1),
            "Same as 13C OoN, 1 point less"
        );
        assert_eq!(
            dominated_by_text("G12 sOGS", 0),
            "Same as G12 sOGS, the same score"
        );
    }

    #[test]
    fn plays_sort_by_leave_value_and_pat_with_the_unvalued_last() {
        use super::{sort_plays, PlayKeys, PlaySort};
        let play = |leave_value: Option<f64>, pat: Option<f64>| PlayKeys {
            rank: None,
            score: 0,
            equity: 0.0,
            win: None,
            utility: None,
            sim_equity: None,
            leave_value,
            pat,
            raw_equity: leave_value.map(|value| value + 20.0),
            dominated: false,
        };
        // A play typed in that the engine valued without its parts (the
        // last) goes after the others, either way.
        let keys = vec![
            play(Some(-0.1), Some(-3.6)),
            play(Some(12.4), Some(0.0)),
            play(Some(-6.8), Some(-1.2)),
            play(None, None),
        ];
        assert_eq!(sort_plays(&keys, PlaySort::LeaveValue, true), [1, 0, 2, 3]);
        assert_eq!(sort_plays(&keys, PlaySort::LeaveValue, false), [2, 0, 1, 3]);
        assert_eq!(sort_plays(&keys, PlaySort::Pat, true), [1, 2, 0, 3]);
        assert_eq!(sort_plays(&keys, PlaySort::Pat, false), [0, 2, 1, 3]);
        assert_eq!(sort_plays(&keys, PlaySort::RawEquity, true), [1, 0, 2, 3]);
        assert_eq!(sort_plays(&keys, PlaySort::RawEquity, false), [2, 0, 1, 3]);
    }

    #[test]
    fn only_moves_that_place_tiles_are_inferred_plays() {
        assert!(is_tile_play("8D RETAINS"));
        assert!(!is_tile_play("-"));
        assert!(!is_tile_play("-ABC"));
        assert!(!is_tile_play("--"));
        assert!(!is_tile_play("(challenge)"));
        assert!(!is_tile_play("(AEI)"));
    }

    #[test]
    fn confidence_levels_give_their_z_scores() {
        let z = |percent: f64| confidence_z(percent).unwrap();
        assert!((z(95.0) - 1.96).abs() < 0.001);
        assert!((z(99.0) - 2.576).abs() < 0.001);
        assert!((z(68.27) - 1.0).abs() < 0.001);
        assert_eq!(confidence_z(0.0), None);
        assert_eq!(confidence_z(100.0), None);
    }

    #[test]
    fn racks_sort_by_their_columns() {
        let leave = |kept: &str, threw: &str, pct: f64, equity: f64| InferredLeave {
            leave: kept.into(),
            exchanged: Some(threw.into()),
            pct,
            draws: 1,
            equity,
        };
        let mut leaves = vec![
            leave("ER", "AIOU", 5.0, 3.0),
            leave("AE", "IOUV", 9.0, 1.0),
            leave("ST", "AEIO", 2.0, 20.0),
        ];
        let order = |leaves: &[InferredLeave]| -> Vec<String> {
            leaves.iter().map(|leave| leave.leave.clone()).collect()
        };
        super::rank_racks(&mut leaves, RackSort::Pct, true);
        assert_eq!(order(&leaves), ["AE", "ER", "ST"]);
        super::rank_racks(&mut leaves, RackSort::Value, true);
        assert_eq!(order(&leaves), ["ST", "ER", "AE"]);
        super::rank_racks(&mut leaves, RackSort::Kept, false);
        assert_eq!(order(&leaves), ["AE", "ER", "ST"]);
        super::rank_racks(&mut leaves, RackSort::Kept, true);
        assert_eq!(order(&leaves), ["ST", "ER", "AE"]);
        super::rank_racks(&mut leaves, RackSort::Threw, false);
        assert_eq!(order(&leaves), ["ST", "ER", "AE"]);
    }

    #[test]
    fn letters_sort_by_their_columns() {
        let odds = |letter: &str, pct: f64, random_pct: f64| LetterOdds {
            letter: letter.into(),
            pct,
            random_pct,
        };
        let mut letters = vec![
            odds("A", 60.0, 55.0),
            odds("Q", 2.0, 30.0),
            odds("S", 40.0, 20.0),
        ];
        let order = |letters: &[LetterOdds]| -> Vec<String> {
            letters.iter().map(|odds| odds.letter.clone()).collect()
        };
        let none = HashMap::new();
        super::rank_letters(&mut letters, &none, InferSort::Kept, true);
        assert_eq!(order(&letters), ["A", "S", "Q"]);
        super::rank_letters(&mut letters, &none, InferSort::Diff, true);
        assert_eq!(order(&letters), ["S", "A", "Q"]);
        super::rank_letters(&mut letters, &none, InferSort::Diff, false);
        assert_eq!(order(&letters), ["Q", "A", "S"]);
        super::rank_letters(&mut letters, &none, InferSort::Letter, false);
        assert_eq!(order(&letters), ["A", "Q", "S"]);
        super::rank_letters(&mut letters, &none, InferSort::Letter, true);
        assert_eq!(order(&letters), ["S", "Q", "A"]);
        // An exchange's: by the chance thrown back, and by how far that is
        // from a random draw's.
        let thrown: HashMap<String, LetterOdds> = [
            odds("A", 10.0, 50.0),
            odds("Q", 30.0, 10.0),
            odds("S", 20.0, 15.0),
        ]
        .into_iter()
        .map(|odds| (odds.letter.clone(), odds))
        .collect();
        super::rank_letters(&mut letters, &thrown, InferSort::Threw, true);
        assert_eq!(order(&letters), ["Q", "S", "A"]);
        super::rank_letters(&mut letters, &thrown, InferSort::ThrewDiff, false);
        assert_eq!(order(&letters), ["A", "S", "Q"]);
    }
    use super::*;
    use magpie_client::types::{Move, MoveKind};

    fn step(player: usize, score: i32, rack_points: Option<i32>) -> EndgameMove {
        EndgameMove {
            mv: Move {
                text: "8D AB".into(),
                ucgi: "8d.AB".into(),
                kind: MoveKind::Place,
                score,
                equity: 0.0,
                leave: String::new(),
                leave_value: None,
                pat: None,
                raw_equity: None,
                row: None,
                col: None,
                dir: None,
                tiles: Vec::new(),
            },
            player,
            opponent_rack: rack_points.map(|_| "EI".into()),
            rack_points,
        }
    }

    #[test]
    fn a_line_keeps_the_first_movers_spread() {
        let line = [step(1, 30, None), step(0, 12, None), step(1, 8, Some(4))];
        assert_eq!(running_spreads(&line), [30, 18, 30]);
        assert!(running_spreads(&[]).is_empty());
    }

    #[test]
    fn counts_and_plies_read_short() {
        let counts: Vec<String> = [507, 9_999, 16_198, 182_431, 1_400_000]
            .into_iter()
            .map(short_count)
            .collect();
        assert_eq!(counts, ["507", "9999", "16.2k", "182k", "1.4M"]);
        let titles: Vec<String> = (0..3).map(ply_title).collect();
        assert_eq!(
            titles,
            [
                "The opponent's next turn",
                "Your next turn",
                "The opponent's second turn"
            ]
        );
    }
}
