use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::{BoardLayout, Bonus, Position};

const COLUMNS: &str = "ABCDEFGHIJKLMNOPQRSTU";

struct Square {
    letter: String,
    value: String,
    class: &'static str,
    label: String,
}

/// The squares the move to `position` covered (newly filled).
fn last_move_squares(before: Option<&Position>, after: &Position) -> Vec<(usize, usize)> {
    let Some(before) = before else {
        return Vec::new();
    };
    let mut squares = Vec::new();
    for row in 0..after.dim() {
        for col in 0..after.dim() {
            if after.tile(row, col).is_some() && before.tile(row, col).is_none() {
                squares.push((row, col));
            }
        }
    }
    squares
}

#[component]
pub fn Board() -> Element {
    let state = use_context::<AppState>();
    let layout = BoardLayout::standard();
    let position = state.position();
    let cursor = *state.cursor.read();
    let previous = if cursor > 0 {
        state
            .record
            .read()
            .as_ref()
            .and_then(|record| record.position(cursor - 1).ok())
    } else {
        None
    };
    let distribution = state.distribution.read().clone();
    let preview = state.selected_choice();
    let preview_tiles: Vec<(usize, usize, String)> = preview
        .as_ref()
        .map(|choice| {
            choice
                .mv
                .placed_tiles()
                .into_iter()
                .map(|(row, col, letter)| (row, col, letter.to_string()))
                .collect()
        })
        .unwrap_or_default();
    let dim = position.as_ref().map_or(layout.dim(), Position::dim);
    let last = position
        .as_ref()
        .map(|after| last_move_squares(previous.as_ref(), after))
        .unwrap_or_default();
    let score_of = |letter: &str, blank: bool| {
        distribution
            .as_ref()
            .map(|distribution| distribution.tile_score(letter, blank))
            .filter(|_| !blank)
            .map(|score| score.to_string())
            .unwrap_or_default()
    };

    let mut squares: Vec<Square> = Vec::with_capacity(dim * dim);
    for row in 0..dim {
        for col in 0..dim {
            let name = format!("{}{}", &COLUMNS[col..=col], row + 1);
            let placed = position
                .as_ref()
                .and_then(|position| position.tile(row, col));
            let previewed = preview_tiles
                .iter()
                .find(|(preview_row, preview_col, _)| *preview_row == row && *preview_col == col);
            let square = if let Some(tile) = placed {
                Square {
                    letter: tile.letter.clone(),
                    value: score_of(&tile.letter, tile.blank),
                    class: match (tile.blank, last.contains(&(row, col))) {
                        (true, true) => "square tile blank last",
                        (true, false) => "square tile blank",
                        (false, true) => "square tile last",
                        (false, false) => "square tile",
                    },
                    label: format!(
                        "{name}: {}{}",
                        tile.letter,
                        if tile.blank { " (blank)" } else { "" }
                    ),
                }
            } else if let Some((_, _, letter)) = previewed {
                let blank = letter.chars().any(char::is_lowercase);
                let upper = letter.to_uppercase();
                Square {
                    value: score_of(&upper, blank),
                    label: format!("{name}: {upper}, proposed"),
                    letter: upper,
                    class: if blank {
                        "square tile preview blank"
                    } else {
                        "square tile preview"
                    },
                }
            } else {
                let (text, class) = if dim == layout.dim() {
                    match layout.bonus(row, col) {
                        Bonus::TripleWord => ("TW", "square tw"),
                        Bonus::DoubleWord if (row, col) == layout.start => ("★", "square dw start"),
                        Bonus::DoubleWord => ("DW", "square dw"),
                        Bonus::TripleLetter => ("TL", "square tl"),
                        Bonus::DoubleLetter => ("DL", "square dl"),
                        Bonus::None => ("", "square"),
                    }
                } else {
                    ("", "square")
                };
                Square {
                    letter: text.to_string(),
                    value: String::new(),
                    class,
                    label: name,
                }
            };
            squares.push(square);
        }
    }

    let style = format!("--dim: {dim};");
    rsx! {
        div { class: "board-frame",
            div { class: "board", style: "{style}", role: "grid", "aria-label": "Board",
                div { class: "coord corner" }
                for col in 0..dim {
                    div { class: "coord", key: "c{col}", "{&COLUMNS[col..=col]}" }
                }
                for row in 0..dim {
                    div { class: "coord", key: "r{row}", "{row + 1}" }
                    for col in 0..dim {
                        {
                            let square = &squares[row * dim + col];
                            rsx! {
                                div {
                                    key: "{row}-{col}",
                                    class: "{square.class}",
                                    role: "gridcell",
                                    "aria-label": "{square.label}",
                                    span { class: "letter", "{square.letter}" }
                                    if !square.value.is_empty() {
                                        span { class: "value", "{square.value}" }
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
