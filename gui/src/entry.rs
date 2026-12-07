//! Entering a move on the board (D5, D48): tap a rack tile and then a
//! square, or tap a square and type, with a picker for a blank's letter.
//! The tiles put down are a draft; its move text fills the move box, and
//! Commit records it like a typed move.

use crate::state::{AppState, Dialog};
use dioxus::prelude::*;
use magpie_client::types::{placement_text, split_letters, Direction};
use serde::Deserialize;

/// One end of a drag, as assets/tile-drag.js reports it: a rack tile by
/// its shown index (or the rack itself, as a target), or a square.
#[derive(Clone, Debug, Deserialize)]
pub struct DragEnd {
    #[serde(default)]
    rack: Option<serde_json::Value>,
    #[serde(default)]
    square: Option<[usize; 2]>,
}

#[derive(Clone, Debug, Deserialize)]
pub struct TileDrop {
    source: DragEnd,
    target: DragEnd,
}

/// Starts the drag module; its drops arrive here for as long as the app
/// runs. Dragging is an addition to tapping, which works without it.
pub fn run_tile_drag(state: AppState) {
    spawn(async move {
        let mut channel = document::eval(concat!(
            include_str!("../assets/tile-drag.js"),
            "\ninstallTileDrag((drop) => dioxus.send(drop));\nawait new Promise(() => {});"
        ));
        while let Ok(drop) = channel.recv::<TileDrop>().await {
            state.drop_tile(drop);
        }
    });
}

/// A tile put on the board for the move being entered.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct DraftTile {
    pub row: usize,
    pub col: usize,
    /// The letter it plays: upper case, or a blank's letter in lower case.
    pub letter: String,
}

impl DraftTile {
    pub fn is_blank(&self) -> bool {
        self.letter.chars().any(char::is_lowercase)
    }

    /// The rack tile it came from.
    fn rack_letter(&self) -> String {
        if self.is_blank() {
            "?".into()
        } else {
            self.letter.clone()
        }
    }
}

/// Where typed letters go next, and which way the word runs.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TypingCursor {
    pub row: usize,
    pub col: usize,
    pub direction: Direction,
}

/// A blank on its way to a square, waiting for its letter.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PendingBlank {
    pub row: usize,
    pub col: usize,
}

impl AppState {
    /// Whether the rack of the player on turn is known; with it unknown,
    /// any letter can be put down.
    fn rack_known(&self) -> bool {
        !self.rack.read().is_empty()
    }

    /// The rack tiles still to play, in their shown order: the rack minus
    /// the draft's tiles.
    pub fn remaining_rack(&self) -> Vec<String> {
        let mut letters = self.rack_letters();
        for tile in self.draft.read().iter() {
            let used = tile.rack_letter();
            if let Some(index) = letters.iter().position(|letter| *letter == used) {
                letters.remove(index);
            }
        }
        letters
    }

    fn square_is_open(&self, row: usize, col: usize) -> bool {
        let Some(position) = self.position() else {
            return false;
        };
        row < position.dim()
            && col < position.dim()
            && position.tile(row, col).is_none()
            && !self
                .draft
                .read()
                .iter()
                .any(|tile| tile.row == row && tile.col == col)
    }

    /// The draft's move text, in the move box.
    fn show_draft(mut self) {
        let draft = self.draft.read().clone();
        let text = if draft.is_empty() {
            String::new()
        } else {
            let direction = (*self.typing.read()).map(|cursor| cursor.direction);
            let tiles: Vec<_> = draft
                .iter()
                .map(|tile| (tile.row, tile.col, tile.letter.clone()))
                .collect();
            self.position()
                .and_then(|position| placement_text(&position, &tiles, direction))
                .unwrap_or_default()
        };
        self.move_text.set(text);
        self.selected.set(None);
    }

    /// Clears the draft, returning its tiles to the rack.
    pub fn clear_draft(mut self) {
        self.draft.set(Vec::new());
        self.held.set(None);
        self.typing.set(None);
        self.blank_pending.set(None);
    }

    /// Puts down `letter` (a blank's in lower case) on an open square.
    fn put(mut self, row: usize, col: usize, letter: String) {
        if !self.square_is_open(row, col) {
            return;
        }
        self.draft.write().push(DraftTile { row, col, letter });
        self.show_draft();
    }

    /// A rack tile was tapped: it is held, to go where a square is tapped
    /// next; tapping it again lets go.
    pub fn tap_rack_tile(mut self, letter: String) {
        let held = self.held.read().clone();
        self.held.set(if held.as_ref() == Some(&letter) {
            None
        } else {
            Some(letter)
        });
    }

    /// A board square was tapped: a draft tile there goes back to the rack;
    /// on an open square the held tile goes down, or typing starts there
    /// (tapping the typing square again turns its direction).
    pub fn tap_square(mut self, row: usize, col: usize) {
        if self
            .record
            .read()
            .as_ref()
            .is_some_and(|record| record.ended)
        {
            return;
        }
        let draft_index = self
            .draft
            .read()
            .iter()
            .position(|tile| tile.row == row && tile.col == col);
        if let Some(index) = draft_index {
            self.draft.write().remove(index);
            self.show_draft();
            return;
        }
        if !self.square_is_open(row, col) {
            return;
        }
        let held = self.held.read().clone();
        if let Some(letter) = held {
            self.held.set(None);
            if letter == "?" {
                self.ask_blank(row, col);
            } else {
                self.put(row, col, letter);
            }
            return;
        }
        let cursor = *self.typing.read();
        let direction = match cursor {
            Some(cursor) if cursor.row == row && cursor.col == col => match cursor.direction {
                Direction::Horizontal => Direction::Vertical,
                Direction::Vertical => Direction::Horizontal,
            },
            Some(cursor) => cursor.direction,
            None => Direction::Horizontal,
        };
        self.typing.set(Some(TypingCursor {
            row,
            col,
            direction,
        }));
        self.show_draft();
    }

    fn ask_blank(mut self, row: usize, col: usize) {
        self.blank_pending.set(Some(PendingBlank { row, col }));
        self.dialog.set(Some(Dialog::BlankPicker));
    }

    /// A tile was dragged: from the rack to a square, from square to square,
    /// or from a square back to the rack.
    fn drop_tile(mut self, drop: TileDrop) {
        match (drop.source, drop.target) {
            (
                DragEnd {
                    rack: Some(index), ..
                },
                DragEnd {
                    square: Some([row, col]),
                    ..
                },
            ) => {
                let letter = index
                    .as_u64()
                    .and_then(|index| self.remaining_rack().get(index as usize).cloned());
                let Some(letter) = letter else { return };
                if !self.square_is_open(row, col) {
                    return;
                }
                self.held.set(None);
                if letter == "?" {
                    self.ask_blank(row, col);
                } else {
                    self.put(row, col, letter);
                }
            }
            (
                DragEnd {
                    square: Some([from_row, from_col]),
                    ..
                },
                target,
            ) => {
                let index = self
                    .draft
                    .read()
                    .iter()
                    .position(|tile| tile.row == from_row && tile.col == from_col);
                let Some(index) = index else { return };
                match target {
                    DragEnd {
                        square: Some([row, col]),
                        ..
                    } if self.square_is_open(row, col) => {
                        let mut draft = self.draft.write();
                        draft[index].row = row;
                        draft[index].col = col;
                    }
                    DragEnd { rack: Some(_), .. } => {
                        self.draft.write().remove(index);
                    }
                    _ => return,
                }
                self.show_draft();
            }
            _ => {}
        }
    }

    /// The picker chose the pending blank's letter.
    pub fn choose_blank(mut self, letter: &str) {
        let pending = *self.blank_pending.read();
        self.blank_pending.set(None);
        self.dialog.set(None);
        if let Some(PendingBlank { row, col }) = pending {
            self.put(row, col, letter.to_lowercase());
            self.advance_typing_from(row, col);
        }
        // Typing carries on where the picker interrupted it.
        document::eval("document.querySelector('.board-frame')?.focus()");
    }

    /// Moves the typing cursor past (row, col) to the next open square.
    fn advance_typing_from(mut self, row: usize, col: usize) {
        let Some(cursor) = *self.typing.read() else {
            return;
        };
        if (cursor.row, cursor.col) != (row, col) {
            return;
        }
        let Some(dim) = self.position().map(|position| position.dim()) else {
            return;
        };
        let (mut next_row, mut next_col) = (row, col);
        loop {
            match cursor.direction {
                Direction::Horizontal => next_col += 1,
                Direction::Vertical => next_row += 1,
            }
            if next_row >= dim || next_col >= dim {
                self.typing.set(None);
                return;
            }
            if self.square_is_open(next_row, next_col) {
                self.typing.set(Some(TypingCursor {
                    row: next_row,
                    col: next_col,
                    ..cursor
                }));
                return;
            }
        }
    }

    /// A key typed on the board. Returns whether it was used.
    pub fn type_key(mut self, key: &str) -> bool {
        match key {
            "Escape" => {
                self.clear_draft();
                self.show_draft();
                true
            }
            "Backspace" => {
                let removed = self.draft.write().pop();
                if let Some(tile) = removed {
                    let direction = self
                        .typing
                        .read()
                        .map_or(Direction::Horizontal, |cursor| cursor.direction);
                    self.typing.set(Some(TypingCursor {
                        row: tile.row,
                        col: tile.col,
                        direction,
                    }));
                    self.show_draft();
                }
                true
            }
            "Enter" => {
                self.commit();
                true
            }
            _ => self.type_letter(key),
        }
    }

    /// Greedy typing (D48): a letter takes that tile from the rack, or the
    /// blank when the rack has no such tile; `?` asks for a blank's letter.
    /// With the rack unknown, any letter of the distribution goes down.
    fn type_letter(self, key: &str) -> bool {
        let Some(cursor) = *self.typing.read() else {
            return false;
        };
        let mut chars = key.chars();
        let (Some(typed), None) = (chars.next(), chars.next()) else {
            return false;
        };
        if typed == '?' {
            self.ask_blank(cursor.row, cursor.col);
            return true;
        }
        if !typed.is_alphabetic() {
            return false;
        }
        let upper = typed.to_uppercase().to_string();
        let in_distribution = self
            .distribution
            .read()
            .as_ref()
            .is_none_or(|distribution| distribution.find(&upper).is_some());
        if !in_distribution {
            return true;
        }
        let letter = if !self.rack_known() {
            upper
        } else {
            let remaining = self.remaining_rack();
            if remaining.contains(&upper) {
                upper
            } else if remaining.iter().any(|letter| letter == "?") {
                upper.to_lowercase()
            } else {
                return true;
            }
        };
        self.put(cursor.row, cursor.col, letter);
        self.advance_typing_from(cursor.row, cursor.col);
        true
    }

    /// The letters the blank picker offers: the distribution's, without
    /// the blank.
    pub fn blank_choices(&self) -> Vec<String> {
        self.distribution
            .read()
            .as_ref()
            .map(|distribution| {
                distribution
                    .letters
                    .iter()
                    .filter(|letter| letter.letter != "?")
                    .map(|letter| letter.letter.clone())
                    .collect()
            })
            .unwrap_or_else(|| split_letters("ABCDEFGHIJKLMNOPQRSTUVWXYZ"))
    }
}
