//! Editing a position (D18): the board, both racks and scores, the player
//! on turn, the lexicon, and who played each tile, with its own undo. The
//! edit applies as a game that starts from the position, so the game
//! before it stays one Undo game change away.

use crate::state::{AppState, GameUndo};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{split_letters, Direction, GameRecord, Position, Tile};

/// A position being edited.
#[derive(Clone, Debug, PartialEq)]
pub struct PositionEdit {
    pub position: Position,
    pub lexicon: String,
    /// The position and lexicon before each change, newest last.
    pub undo: Vec<(Position, String)>,
    /// The square typed letters go to, and which way typing moves.
    pub cursor: Option<(usize, usize, Direction)>,
    /// Who the tiles typed belong to; `None` when unknown.
    pub owner: Option<usize>,
    pub error: Option<String>,
}

/// Rack text as the editor takes it: letters, `?` for a blank, and
/// brackets around a multi-character tile.
pub fn rack_from_text(text: &str) -> Vec<String> {
    let upper: String = text
        .chars()
        .filter(|character| !character.is_whitespace())
        .flat_map(char::to_uppercase)
        .collect();
    split_letters(&upper)
}

/// A game whose CGP's tiles' owners are unknown gets them from the edit:
/// the tiles there at the start never move.
pub fn with_start_owners(mut record: GameRecord, owners: &[Vec<i8>]) -> GameRecord {
    for snapshot in &mut record.positions {
        for (row, cells) in snapshot.owners.iter_mut().enumerate() {
            for (col, owner) in cells.iter_mut().enumerate() {
                if *owner < 0 {
                    if let Some(start) = owners.get(row).and_then(|start| start.get(col)) {
                        *owner = *start;
                    }
                }
            }
        }
    }
    record
}

/// Whether pasted text is a CGP rather than a GCG: its first field is the
/// board's rows.
pub fn looks_like_cgp(text: &str) -> bool {
    let text = text.trim();
    !text.starts_with('#')
        && text
            .split_whitespace()
            .next()
            .is_some_and(|rows| rows.split('/').count() >= 11)
}

impl AppState {
    /// Starts editing the position shown, with the rack shown.
    pub fn start_edit(mut self) {
        let Some(mut position) = self.position() else {
            return;
        };
        let Some(lexicon) = self
            .record
            .read()
            .as_ref()
            .map(|record| record.lexicon.clone())
        else {
            return;
        };
        self.stop_analysis();
        self.clear_draft();
        let rack = split_letters(&self.rack.read());
        if !rack.is_empty() {
            position.racks[position.on_turn] = rack;
        }
        self.editing.set(Some(PositionEdit {
            position,
            lexicon,
            undo: Vec::new(),
            cursor: None,
            owner: None,
            error: None,
        }));
    }

    pub fn cancel_edit(mut self) {
        self.editing.set(None);
    }

    /// Changes the position being edited, keeping the one before for Undo
    /// edit when it differs.
    pub fn change_edit(mut self, change: impl FnOnce(&mut Position, &mut String)) {
        let mut editing = self.editing.write();
        let Some(edit) = editing.as_mut() else {
            return;
        };
        let before = (edit.position.clone(), edit.lexicon.clone());
        change(&mut edit.position, &mut edit.lexicon);
        if (edit.position.clone(), edit.lexicon.clone()) != before {
            edit.undo.push(before);
            edit.error = None;
        }
    }

    pub fn undo_edit(mut self) {
        if let Some(edit) = self.editing.write().as_mut() {
            if let Some((position, lexicon)) = edit.undo.pop() {
                edit.position = position;
                edit.lexicon = lexicon;
                edit.error = None;
            }
        }
    }

    /// Empties the board, keeping the racks, scores and player on turn.
    pub fn clear_edit_board(self) {
        self.change_edit(|position, _| {
            for square in position.board.iter_mut().flatten() {
                *square = None;
            }
        });
    }

    /// A square tapped while editing: typing starts there, and tapping it
    /// again turns its direction.
    pub fn edit_tap(mut self, row: usize, col: usize) {
        if let Some(edit) = self.editing.write().as_mut() {
            edit.cursor = Some(match edit.cursor {
                Some((at_row, at_col, Direction::Horizontal)) if (at_row, at_col) == (row, col) => {
                    (row, col, Direction::Vertical)
                }
                Some((at_row, at_col, Direction::Vertical)) if (at_row, at_col) == (row, col) => {
                    (row, col, Direction::Horizontal)
                }
                _ => (row, col, Direction::Horizontal),
            });
        }
    }

    /// Assigns who played the tile at the cursor.
    pub fn assign_owner(self, owner: Option<usize>) {
        let Some((row, col, _)) = self.editing.read().as_ref().and_then(|edit| edit.cursor) else {
            return;
        };
        self.change_edit(|position, _| {
            if let Some(Some(tile)) = position
                .board
                .get_mut(row)
                .and_then(|cells| cells.get_mut(col))
            {
                tile.owner = owner;
            }
        });
    }

    /// A key typed on the board while editing: a letter puts a tile down
    /// (a blank with Shift), Backspace takes back the last, Delete empties
    /// the square, arrows move, Space turns. Returns whether it was used.
    pub fn edit_key(mut self, key: &str) -> bool {
        let Some(edit) = self.editing.read().clone() else {
            return false;
        };
        let dim = edit.position.dim();
        let Some((row, col, direction)) = edit.cursor else {
            return false;
        };
        let step = |row: usize, col: usize, forward: bool, direction: Direction| {
            let (row, col) = match (direction, forward) {
                (Direction::Horizontal, true) => (row, (col + 1).min(dim - 1)),
                (Direction::Horizontal, false) => (row, col.saturating_sub(1)),
                (Direction::Vertical, true) => ((row + 1).min(dim - 1), col),
                (Direction::Vertical, false) => (row.saturating_sub(1), col),
            };
            (row, col, direction)
        };
        let moved = match key {
            "ArrowRight" => Some(step(row, col, true, Direction::Horizontal)),
            "ArrowLeft" => Some(step(row, col, false, Direction::Horizontal)),
            "ArrowDown" => Some(step(row, col, true, Direction::Vertical)),
            "ArrowUp" => Some(step(row, col, false, Direction::Vertical)),
            " " => Some((
                row,
                col,
                match direction {
                    Direction::Horizontal => Direction::Vertical,
                    Direction::Vertical => Direction::Horizontal,
                },
            )),
            _ => None,
        };
        if let Some(cursor) = moved {
            if let Some(edit) = self.editing.write().as_mut() {
                edit.cursor = Some(cursor);
            }
            return true;
        }
        match key {
            "Delete" => {
                self.change_edit(|position, _| position.board[row][col] = None);
                true
            }
            "Backspace" => {
                let back = step(row, col, false, direction);
                // On an empty square, take back the tile before it.
                let (row, col) = if edit.position.tile(row, col).is_some() {
                    (row, col)
                } else {
                    (back.0, back.1)
                };
                self.change_edit(|position, _| position.board[row][col] = None);
                if let Some(edit) = self.editing.write().as_mut() {
                    edit.cursor = Some((row, col, direction));
                }
                true
            }
            _ => {
                let mut chars = key.chars();
                let (Some(typed), None) = (chars.next(), chars.next()) else {
                    return false;
                };
                if !typed.is_alphabetic() {
                    return false;
                }
                // Shift (an upper-case key) puts a blank.
                let blank = typed.is_uppercase();
                let letter = typed.to_uppercase().to_string();
                let known = self
                    .distribution
                    .read()
                    .as_ref()
                    .is_none_or(|distribution| distribution.find(&letter).is_some());
                if !known {
                    return true;
                }
                let owner = edit.owner;
                self.change_edit(|position, _| {
                    position.board[row][col] = Some(Tile {
                        letter,
                        blank,
                        owner,
                    });
                });
                if let Some(edit) = self.editing.write().as_mut() {
                    edit.cursor = Some(step(row, col, true, direction));
                }
                true
            }
        }
    }

    /// Applies the edit: a game that starts from the position, in its
    /// lexicon, with the players' names kept.
    pub fn apply_edit(mut self) {
        let Some(edit) = self.editing.read().clone() else {
            return;
        };
        let Some(engine) = self.engine() else { return };
        let before = self.record.read().clone().map(|record| GameUndo {
            record,
            cursor: *self.cursor.read(),
        });
        let mut players = before
            .as_ref()
            .map(|before| before.record.players.clone())
            .unwrap_or_else(|| self.settings.read().players.clone());
        // A game from a position starts with its first player on turn, so
        // the player on turn becomes the first player, owners and all.
        let mut owners = edit.position.owners();
        if edit.position.on_turn == 1 {
            players.swap(0, 1);
            for owner in owners.iter_mut().flatten() {
                if *owner >= 0 {
                    *owner = 1 - *owner;
                }
            }
        }
        self.busy.set(true);
        spawn_forever(async move {
            let gcg = GameRecord::gcg_from_position(
                &edit.position.to_cgp(),
                &edit.lexicon,
                [players[0].as_str(), players[1].as_str()],
            );
            match engine.import_gcg(&gcg, &edit.lexicon, None).await {
                Ok(record) => {
                    if let Some(before) = before {
                        self.remember_game(before);
                    }
                    self.play.set(None);
                    self.start_owners.set(Some(owners));
                    self.editing.set(None);
                    self.set_record(record, 0);
                }
                Err(error) => {
                    if let Some(edit) = self.editing.write().as_mut() {
                        edit.error = Some(error.to_string());
                    }
                }
            }
            self.busy.set(false);
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_racks_as_typed() {
        assert_eq!(rack_from_text("ae in?"), ["A", "E", "I", "N", "?"]);
        assert_eq!(rack_from_text("[ch]a"), ["CH", "A"]);
    }

    #[test]
    fn tells_a_cgp_from_a_gcg() {
        assert!(looks_like_cgp(
            "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AB/ 0/0 0 lex CSW24;"
        ));
        assert!(!looks_like_cgp("#player1 a A\n#player2 b B\n"));
        assert!(!looks_like_cgp(">a: ABC 8D CAB +14 14"));
    }
}
