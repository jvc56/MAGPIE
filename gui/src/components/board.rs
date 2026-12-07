use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::{BoardLayout, Bonus, Direction, Position};

const COLUMNS: &str = "ABCDEFGHIJKLMNOPQRSTU";

/// A tile the board shows ahead of play: of the selected move, or of an
/// endgame line, with who plays it and at which of its moves.
struct PreviewTile {
    row: usize,
    col: usize,
    letter: String,
    player: Option<usize>,
    step: Option<usize>,
}

struct Square {
    letter: String,
    value: String,
    class: String,
    label: String,
    /// The typing cursor's arrow, on its square.
    arrow: Option<&'static str>,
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
    // Editing shows the position being edited, with its cursor, and
    // nothing of the game's.
    let editing = state.editing.read().clone();
    let position = match &editing {
        Some(edit) => Some(edit.position.clone()),
        None => state.position(),
    };
    let edit_cursor = editing.as_ref().and_then(|edit| edit.cursor);
    let cursor = *state.cursor.read();
    let previous = if editing.is_some() {
        None
    } else if cursor > 0 {
        state
            .record
            .read()
            .as_ref()
            .and_then(|record| record.position(cursor - 1).ok())
    } else {
        None
    };
    let distribution = state.distribution.read().clone();
    let premium_labels = state.settings.read().premium_labels;
    // Who played each tile: 0, 1, or -1 when unknown (a game that starts
    // from a position).
    let owners = match &editing {
        Some(edit) => edit.position.owners(),
        None => state
            .record
            .read()
            .as_ref()
            .and_then(|record| record.positions.get(cursor))
            .map(|snapshot| snapshot.owners.clone())
            .unwrap_or_default(),
    };
    let players = state
        .record
        .read()
        .as_ref()
        .map(|record| record.players.clone())
        .unwrap_or_default();
    let draft = if editing.is_some() {
        Vec::new()
    } else {
        state.draft.read().clone()
    };
    let typing = match edit_cursor {
        Some((row, col, direction)) => Some(crate::entry::TypingCursor {
            row,
            col,
            direction,
        }),
        None if editing.is_some() => None,
        None => *state.typing.read(),
    };
    let preview = if editing.is_some() {
        None
    } else {
        state.selected_choice()
    };
    // The selected play, or an endgame line through the moves chosen:
    // each tile with who plays it and at which move of the line.
    let line_preview = state.line_preview.read().clone();
    let preview_tiles: Vec<PreviewTile> =
        preview
            .as_ref()
            .map(|choice| {
                let through = line_preview
                    .as_ref()
                    .filter(|(first, _)| *first == choice.mv.ucgi)
                    .map(|(_, steps)| *steps);
                match (choice.endgame.as_ref(), through) {
                    (Some(endgame), Some(steps)) if !endgame.line.is_empty() => endgame
                        .line
                        .iter()
                        .take(steps)
                        .enumerate()
                        .flat_map(|(step, line_move)| {
                            line_move.mv.placed_tiles().into_iter().map(
                                move |(row, col, letter)| PreviewTile {
                                    row,
                                    col,
                                    letter: letter.to_string(),
                                    player: Some(line_move.player),
                                    step: Some(step + 1),
                                },
                            )
                        })
                        .collect(),
                    _ => choice
                        .mv
                        .placed_tiles()
                        .into_iter()
                        .map(|(row, col, letter)| PreviewTile {
                            row,
                            col,
                            letter: letter.to_string(),
                            player: None,
                            step: None,
                        })
                        .collect(),
                }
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
                .find(|tile| tile.row == row && tile.col == col);
            let drafted = draft.iter().find(|tile| tile.row == row && tile.col == col);
            let arrow = typing
                .filter(|cursor| cursor.row == row && cursor.col == col)
                .map(|cursor| match cursor.direction {
                    Direction::Horizontal => "→",
                    Direction::Vertical => "↓",
                });
            let square = if let Some(tile) = placed {
                let mut class = String::from("square tile");
                if tile.blank {
                    class.push_str(" blank");
                }
                if last.contains(&(row, col)) {
                    class.push_str(" last");
                }
                let owner = owners
                    .get(row)
                    .and_then(|cells| cells.get(col))
                    .copied()
                    .and_then(|owner| usize::try_from(owner).ok())
                    .filter(|owner| *owner < 2);
                if let Some(owner) = owner {
                    class.push_str(&format!(" owner-{owner}"));
                }
                if edit_cursor.is_some_and(|(at_row, at_col, _)| (at_row, at_col) == (row, col)) {
                    class.push_str(" edit-cursor");
                }
                let played_by = owner
                    .and_then(|owner| players.get(owner))
                    .map(|player| format!(", played by {player}"))
                    .unwrap_or_default();
                Square {
                    letter: tile.letter.clone(),
                    value: score_of(&tile.letter, tile.blank),
                    class,
                    label: format!(
                        "{name}: {}{}{played_by}",
                        tile.letter,
                        if tile.blank { " (blank)" } else { "" }
                    ),
                    arrow: None,
                }
            } else if let Some(tile) = drafted {
                let blank = tile.is_blank();
                let upper = tile.letter.to_uppercase();
                Square {
                    value: score_of(&upper, blank),
                    label: format!("{name}: {upper}, being placed; tap to take back"),
                    letter: upper,
                    class: if blank {
                        "square tile draft blank".into()
                    } else {
                        "square tile draft".into()
                    },
                    arrow: None,
                }
            } else if let Some(tile) = previewed {
                let blank = tile.letter.chars().any(char::is_lowercase);
                let upper = tile.letter.to_uppercase();
                let mut class = String::from("square tile preview");
                if blank {
                    class.push_str(" blank");
                }
                let label = match (tile.step, tile.player) {
                    (Some(step), Some(player)) => {
                        class.push_str(&format!(" line owner-{player}"));
                        let who = players.get(player).cloned().unwrap_or_default();
                        format!("{name}: {upper}, move {step} of the line, by {who}")
                    }
                    _ => format!("{name}: {upper}, proposed"),
                };
                Square {
                    value: score_of(&upper, blank),
                    label,
                    letter: upper,
                    class,
                    arrow: None,
                }
            } else {
                let (text, class, spoken) = if dim == layout.dim() {
                    match layout.bonus(row, col) {
                        Bonus::TripleWord => ("TW", "square tw", ", triple word"),
                        Bonus::DoubleWord if (row, col) == layout.start => {
                            ("★", "square dw start", ", start, double word")
                        }
                        Bonus::DoubleWord => ("DW", "square dw", ", double word"),
                        Bonus::TripleLetter => ("TL", "square tl", ", triple letter"),
                        Bonus::DoubleLetter => ("DL", "square dl", ", double letter"),
                        Bonus::None => ("", "square", ""),
                    }
                } else {
                    ("", "square", "")
                };
                // Without labels the colour says it, and the label still does.
                let shown = if premium_labels || text == "★" {
                    text
                } else {
                    ""
                };
                Square {
                    letter: shown.to_string(),
                    value: String::new(),
                    class: if arrow.is_some() {
                        format!("{class} typing")
                    } else {
                        class.to_string()
                    },
                    label: match arrow {
                        Some("↓") => format!("{name}{spoken}, typing down"),
                        Some(_) => format!("{name}{spoken}, typing across"),
                        None => format!("{name}{spoken}"),
                    },
                    arrow,
                }
            };
            squares.push(square);
        }
    }

    let style = format!("--dim: {dim};");
    rsx! {
        div {
            class: "board-frame",
            // Typed letters go to the typing square (D48).
            tabindex: "0",
            onkeydown: move |event| {
                if event.modifiers().ctrl() || event.modifiers().meta() || event.modifiers().alt() {
                    return;
                }
                if state.editing.read().is_some() {
                    let key = match event.key() {
                        Key::Character(text) => text,
                        Key::Backspace => "Backspace".into(),
                        Key::Delete => "Delete".into(),
                        Key::ArrowLeft => "ArrowLeft".into(),
                        Key::ArrowRight => "ArrowRight".into(),
                        Key::ArrowUp => "ArrowUp".into(),
                        Key::ArrowDown => "ArrowDown".into(),
                        _ => return,
                    };
                    if state.edit_key(&key) {
                        event.prevent_default();
                    }
                    return;
                }
                let key = match event.key() {
                    Key::Character(text) => text,
                    Key::Escape => "Escape".into(),
                    Key::Backspace => "Backspace".into(),
                    Key::Enter => "Enter".into(),
                    _ => return,
                };
                if state.type_key(&key) {
                    event.prevent_default();
                }
            },
            div { class: "board", style: "{style}", role: "grid", "aria-label": "Board",
                // Rows for assistive technology; display: contents leaves the
                // squares in the board's own grid.
                div { class: "board-row", role: "row",
                    div { class: "coord corner", role: "columnheader", "aria-label": "Rows and columns" }
                    for col in 0..dim {
                        div { class: "coord", key: "c{col}", role: "columnheader", "{&COLUMNS[col..=col]}" }
                    }
                }
                for row in 0..dim {
                    div { class: "board-row", key: "row{row}", role: "row",
                        div { class: "coord", role: "rowheader", "{row + 1}" }
                        for col in 0..dim {
                            {
                                let square = &squares[row * dim + col];
                                rsx! {
                                    div {
                                        key: "{row}-{col}",
                                        class: "{square.class}",
                                        role: "gridcell",
                                        "data-row": "{row}",
                                        "data-col": "{col}",
                                        onclick: move |_| {
                                            if state.editing.read().is_some() {
                                                state.edit_tap(row, col);
                                            } else {
                                                state.tap_square(row, col);
                                            }
                                        },
                                        // Named by its label, said in words; what
                                        // it shows (TW, a tile's value) is hidden.
                                        span { class: "visually-hidden", "{square.label}" }
                                        if let Some(arrow) = square.arrow {
                                            span { class: "arrow", "aria-hidden": "true", "{arrow}" }
                                        } else {
                                            span { class: "letter", "aria-hidden": "true", "{square.letter}" }
                                        }
                                        if !square.value.is_empty() {
                                            span { class: "value", "aria-hidden": "true", "{square.value}" }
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
