//! The pre-endgame table's layout, as `shpeg` lays it out: the plays in
//! tiers by the endgame depth they were solved to, deepest first, with the
//! rank running on across them; and sorting by a column.

use crate::state::Choice;

/// The depth the engine gives a play solved to the end of the game
/// (`PEG_EXHAUSTIVE_PLIES`, which is `MAX_SEARCH_DEPTH`).
const EXHAUSTIVE_PLIES: i32 = 25;

/// A column the PEG table can be sorted by.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PegSort {
    /// The engine's ranking, in its tiers.
    Rank,
    Play,
    Score,
    Win,
    Spread,
}

/// A tier's heading in words.
pub fn tier_heading(depth: i32, current_depth: Option<i32>) -> String {
    let solved = if depth <= 0 {
        tr!("Quick first search").to_string()
    } else if depth >= EXHAUSTIVE_PLIES {
        tr!("Solved to the end").to_string()
    } else {
        // i18n: a pre-endgame table's tier: its plays' endgames were searched this many moves deep.
        trn!("Solved {n} move deep", "Solved {n} moves deep", depth)
    };
    match current_depth {
        Some(current) if current > depth => {
            // i18n: {solved} is a tier's heading ("Solved 2 moves deep"); {current} the depth, in moves, the search is at now.
            tr!("{solved}; not yet solved {current} deep", solved, current)
        }
        _ => solved,
    }
}

/// The plays in the order shown, each with its index among the choices,
/// in tiers: a tier's depth is `None` when there is only one tier, or the
/// plays are sorted by something else than rank.
pub fn peg_tiers(
    choices: &[Choice],
    sort: PegSort,
    descending: bool,
) -> Vec<(Option<i32>, Vec<usize>)> {
    let mut order: Vec<usize> = (0..choices.len()).collect();
    let depth_of = |index: usize| choices[index].peg.as_ref().map_or(0, |peg| peg.depth);
    if sort != PegSort::Rank {
        let key = |index: usize| -> f64 {
            let choice = &choices[index];
            match sort {
                PegSort::Score => f64::from(choice.mv.score),
                PegSort::Win => choice.win_pct.unwrap_or(-1.0),
                PegSort::Spread => choice
                    .peg
                    .as_ref()
                    .and_then(|peg| peg.spread)
                    .unwrap_or(f64::NEG_INFINITY),
                PegSort::Rank | PegSort::Play => 0.0,
            }
        };
        order.sort_by(|first, second| {
            let ordering = if sort == PegSort::Play {
                choices[*first].mv.text.cmp(&choices[*second].mv.text)
            } else {
                key(*first).total_cmp(&key(*second))
            };
            let ordering = if descending {
                ordering.reverse()
            } else {
                ordering
            };
            ordering.then(first.cmp(second))
        });
        return vec![(None, order)];
    } else if descending {
        order.reverse();
    }
    let mut tiers: Vec<(Option<i32>, Vec<usize>)> = Vec::new();
    for index in order {
        let depth = depth_of(index);
        match tiers.last_mut() {
            Some((Some(last), rows)) if *last == depth => rows.push(index),
            _ => tiers.push((Some(depth), vec![index])),
        }
    }
    if tiers.len() == 1 {
        tiers[0].0 = None;
    }
    tiers
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::state::PegChoice;
    use magpie_client::types::{Move, MoveKind};

    fn play(text: &str, depth: i32, win: f64, outcomes: Option<(i64, i64, i64)>) -> Choice {
        Choice {
            mv: Move {
                text: text.into(),
                ucgi: text.into(),
                kind: MoveKind::Place,
                score: 10,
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
            rank: None,
            win_pct: Some(win),
            sim_equity: None,
            win_error: None,
            utility: None,
            utility_error: None,
            equity_error: None,
            rollouts: 0,
            dominated_by: None,
            plain_gap: None,
            plies: Vec::new(),
            endgame: None,
            peg: Some(PegChoice {
                spread: Some(win / 10.0),
                record: String::new(),
                depth,
                cut: outcomes.is_none(),
                outcomes,
            }),
        }
    }

    #[test]
    fn tiers_follow_the_depths_and_sorting_drops_them() {
        let choices = [
            play("8D AB", 3, 75.0, Some((3, 0, 1))),
            play("8D CD", 3, 50.0, Some((2, 0, 2))),
            play("8D EF", 1, 80.0, None),
        ];
        assert_eq!(
            peg_tiers(&choices, PegSort::Rank, false),
            [(Some(3), vec![0, 1]), (Some(1), vec![2])]
        );
        assert_eq!(
            peg_tiers(&choices, PegSort::Win, true),
            [(None, vec![2, 0, 1])]
        );
        assert_eq!(
            peg_tiers(&choices[..2], PegSort::Rank, false),
            [(None, vec![0, 1])]
        );
        assert_eq!(
            tier_heading(1, Some(3)),
            "Solved 1 move deep; not yet solved 3 deep"
        );
        assert_eq!(tier_heading(25, None), "Solved to the end");
    }
}
