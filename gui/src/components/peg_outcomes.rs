//! A pre-endgame play's draw outcomes (D18): for each order the bag can be
//! drawn in, the mover's final margin, how many of the possible draws go
//! that way, and the line. Draws that only differ in order within a block
//! are grouped, as the current web UI groups them.

use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::{PegOutcome, PegOutcomes};
use std::collections::{BTreeMap, BTreeSet};

/// Rows per page.
const PAGE_ROWS: usize = 8;

/// Outcomes grouped: the draw sequence in blocks (`/` between them;
/// letters within a block in any order), the margin, how many draws, and
/// the line.
#[derive(Clone, Debug, PartialEq)]
pub struct GroupedOutcome {
    pub sequence: String,
    pub margin: i32,
    pub weight: i64,
    pub pv: String,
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

/// Groups draws with the same tiles drawn, margin and line.
pub fn group_outcomes(rows: &[PegOutcome]) -> Vec<GroupedOutcome> {
    // (drawn, remaining multiset, margin, line) -> weight by remaining order
    let mut groups: BTreeMap<(String, String, i32, String), BTreeMap<String, i64>> =
        BTreeMap::new();
    for row in rows {
        let key = (
            sorted_letters(&row.drawn),
            sorted_letters(&row.remaining),
            row.margin,
            row.pv.clone(),
        );
        *groups
            .entry(key)
            .or_default()
            .entry(row.remaining.clone())
            .or_default() += row.weight;
    }
    let mut grouped = Vec::new();
    for ((drawn, _, margin, pv), weights) in groups {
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
            grouped.push(GroupedOutcome {
                sequence,
                margin,
                weight,
                pv: pv.clone(),
            });
        }
    }
    grouped
}

#[derive(Clone, Copy, PartialEq)]
enum Sort {
    BestFirst,
    WorstFirst,
    MostFrequent,
    LeastFrequent,
}

fn sort_outcomes(rows: &mut [GroupedOutcome], sort: Sort) {
    rows.sort_by(|first, second| {
        let by_result = second
            .margin
            .cmp(&first.margin)
            .then(second.weight.cmp(&first.weight));
        let by_weight = second
            .weight
            .cmp(&first.weight)
            .then(second.margin.cmp(&first.margin));
        let order = match sort {
            Sort::BestFirst => by_result,
            Sort::WorstFirst => by_result.reverse(),
            Sort::MostFrequent => by_weight,
            Sort::LeastFrequent => by_weight.reverse(),
        };
        order.then_with(|| first.sequence.cmp(&second.sequence))
    });
}

/// The draw outcomes of the pre-endgame play selected, from the last solve
/// (an earlier run's saved results have none).
#[component]
pub fn PegOutcomesView(move_text: String) -> Element {
    let state = use_context::<AppState>();
    let mut sort = use_signal(|| Sort::BestFirst);
    let mut page = use_signal(|| 0usize);
    // Fetched again as the solve deepens or ends.
    let progress = use_memo(move || {
        let sim = state.sim.read();
        (sim.depth, sim.stage, sim.searched_out, sim.running)
    });
    // The caller keys this view by move, so the move never changes here.
    let query = move_text.clone();
    let outcomes = use_resource(move || {
        let _ = progress();
        let query = query.clone();
        let engine = state.engine.peek().clone();
        async move { engine?.peg_outcomes(&query).await.ok().flatten() }
    });
    let Some(Some(outcomes)) = outcomes.read().clone() else {
        return rsx! {};
    };
    let PegOutcomes { depth, rows } = outcomes;
    let total: i64 = rows.iter().map(|row| row.weight).sum::<i64>().max(1);
    let mut grouped = group_outcomes(&rows);
    sort_outcomes(&mut grouped, sort());
    let pages = grouped.len().div_ceil(PAGE_ROWS).max(1);
    let current = page().min(pages - 1);
    let shown: Vec<GroupedOutcome> = grouped
        .into_iter()
        .skip(current * PAGE_ROWS)
        .take(PAGE_ROWS)
        .collect();
    let has_lines = shown.iter().any(|row| !row.pv.is_empty());
    let depth_text = if depth > 0 {
        format!("{depth} moves deep")
    } else {
        "a quick first pass".to_string()
    };
    rsx! {
        div { class: "peg-outcomes",
            div { class: "peg-outcomes-bar",
                strong { "Draws for {move_text} · {depth_text}" }
                select {
                    "aria-label": "Sort draw outcomes",
                    onchange: move |event| {
                        sort.set(match event.value().as_str() {
                            "worst" => Sort::WorstFirst,
                            "most" => Sort::MostFrequent,
                            "least" => Sort::LeastFrequent,
                            _ => Sort::BestFirst,
                        });
                        page.set(0);
                    },
                    option { value: "best", "Result: best first" }
                    option { value: "worst", "Result: worst first" }
                    option { value: "most", "Most frequent first" }
                    option { value: "least", "Least frequent first" }
                }
            }
            table {
                thead {
                    tr {
                        th { "Draws" }
                        th { "Result" }
                        th { class: "num", "Weight" }
                        if has_lines {
                            th { "Line" }
                        }
                    }
                }
                tbody {
                    for (index, row) in shown.into_iter().enumerate() {
                        tr { key: "{index}-{row.sequence}",
                            td { class: "mono", if row.sequence.is_empty() { "—" } else { "{row.sequence}" } }
                            td {
                                class: if row.margin > 0 { "winning" } else if row.margin < 0 { "losing" } else { "" },
                                if row.margin > 0 {
                                    "Win {row.margin}"
                                } else if row.margin < 0 {
                                    "Loss {-row.margin}"
                                } else {
                                    "Tie"
                                }
                            }
                            td { class: "num",
                                "{row.weight} ({100.0 * row.weight as f64 / total as f64:.1}%)"
                            }
                            if has_lines {
                                td { class: "mono small",
                                    if row.pv.is_empty() {
                                        "—"
                                    } else {
                                        details {
                                            summary { "Show" }
                                            div { "{row.pv}" }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            div { class: "peg-outcomes-bar muted small",
                span { "Letters within a block are drawn in any order; / separates the draws. Weight counts the possible draws." }
                span { class: "pager",
                    button {
                        "aria-label": "Previous outcomes",
                        disabled: current == 0,
                        onclick: move |_| page.set(current.saturating_sub(1)),
                        "←"
                    }
                    " {current + 1} / {pages} "
                    button {
                        "aria-label": "Next outcomes",
                        disabled: current + 1 >= pages,
                        onclick: move |_| page.set(current + 1),
                        "→"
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
        }
    }

    #[test]
    fn groups_draw_orders_into_blocks() {
        // Every order of AB after drawing E wins by 5: one row, "E/AB".
        let rows = [
            outcome("E", "AB", 5),
            outcome("E", "BA", 5),
            outcome("I", "AB", -3),
        ];
        let mut grouped = group_outcomes(&rows);
        sort_outcomes(&mut grouped, Sort::BestFirst);
        assert_eq!(
            grouped,
            [
                GroupedOutcome {
                    sequence: "E/AB".into(),
                    margin: 5,
                    weight: 2,
                    pv: String::new()
                },
                GroupedOutcome {
                    sequence: "I/A/B".into(),
                    margin: -3,
                    weight: 1,
                    pv: String::new()
                },
            ]
        );
    }
}
