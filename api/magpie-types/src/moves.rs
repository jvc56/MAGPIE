use crate::letters::{join_letters, split_letters};
use crate::position::Position;
use serde::{Deserialize, Serialize};

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum MoveKind {
    Place,
    Exchange,
    Pass,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub enum Direction {
    #[serde(rename = "h")]
    Horizontal,
    #[serde(rename = "v")]
    Vertical,
}

/// A move as the engine ranks it.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Move {
    /// The move as players write it: `8D QI(N)`, `exch AEI`, `pass`.
    #[serde(rename = "move")]
    pub text: String,
    /// The move in the engine's own notation, which a commit accepts.
    pub ucgi: String,
    #[serde(rename = "type")]
    pub kind: MoveKind,
    pub score: i32,
    /// Static equity, in points.
    pub equity: f64,
    /// The tiles kept, as engine text (multi-character letters bracketed).
    pub leave: String,
    /// The first square, for a placement, counted from 0.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub row: Option<u8>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub col: Option<u8>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub dir: Option<Direction>,
    /// A placement's letters along its word, `""` where it plays through a
    /// tile already on the board (a blank's letter is lower case); an
    /// exchange's tiles thrown in.
    pub tiles: Vec<String>,
}

impl Move {
    /// The squares a placement covers with new tiles, with each tile's
    /// letter: (row, col, letter).
    pub fn placed_tiles(&self) -> Vec<(usize, usize, &str)> {
        let (Some(row), Some(col), Some(dir)) = (self.row, self.col, self.dir) else {
            return Vec::new();
        };
        self.tiles
            .iter()
            .enumerate()
            .filter(|(_, letter)| !letter.is_empty())
            .map(|(offset, letter)| match dir {
                Direction::Horizontal => (row as usize, col as usize + offset, letter.as_str()),
                Direction::Vertical => (row as usize + offset, col as usize, letter.as_str()),
            })
            .collect()
    }
}

/// The tiles a typed placement (`8D RETAINS`, `H8 QI(N)`) puts down in
/// `position`, as rack letters: the letters on its empty squares, `?` for a
/// blank (a lower-case letter). Letters in parentheses, or on squares that
/// hold a tile, are played through. `None` when the text isn't a placement
/// that fits the board or it puts nothing down.
pub fn typed_placement_tiles(position: &Position, text: &str) -> Option<Vec<String>> {
    let mut words = text.split_whitespace();
    let (coordinate, word) = (words.next()?, words.next()?);
    if words.next().is_some() {
        return None;
    }
    let column_of = |letters: &str| -> Option<usize> {
        let mut chars = letters.chars();
        let letter = chars.next()?.to_ascii_uppercase();
        (chars.next().is_none() && letter.is_ascii_uppercase())
            .then(|| (letter as u8 - b'A') as usize)
    };
    let digits_end = coordinate
        .find(|c: char| !c.is_ascii_digit())
        .unwrap_or(coordinate.len());
    let (row, col, direction) = if digits_end > 0 {
        let row: usize = coordinate[..digits_end].parse().ok()?;
        (row.checked_sub(1)?, column_of(&coordinate[digits_end..])?, Direction::Horizontal)
    } else {
        let letters_end = coordinate.find(|c: char| c.is_ascii_digit())?;
        let row: usize = coordinate[letters_end..].parse().ok()?;
        (row.checked_sub(1)?, column_of(&coordinate[..letters_end])?, Direction::Vertical)
    };
    let mut tiles = Vec::new();
    let mut through = false;
    let mut offset = 0;
    let mut letters = Vec::new();
    for piece in split_letters(word) {
        match piece.as_str() {
            "(" => through = true,
            ")" => through = false,
            _ => letters.push((piece, through)),
        }
    }
    for (letter, marked_through) in letters {
        let (square_row, square_col) = match direction {
            Direction::Horizontal => (row, col + offset),
            Direction::Vertical => (row + offset, col),
        };
        offset += 1;
        let occupied = position.board.get(square_row)?.get(square_col)?.is_some();
        if occupied || marked_through || letter == "." {
            continue;
        }
        let is_blank = letter.chars().any(char::is_lowercase);
        tiles.push(if is_blank { "?".to_string() } else { letter });
    }
    (!tiles.is_empty()).then_some(tiles)
}

/// The letters of a board's columns, for coordinates.
const COLUMN_LETTERS: &str = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";

/// The move text (`8D RE.AINS`) for tiles put on empty squares of
/// `position`: `(row, col, letter)`, a blank's letter in lower case. The
/// word runs through every tile on its line next to the new ones, each
/// written `.`. A single tile runs along `direction` when given, unless it
/// touches tiles only the other way; else across a word it touches,
/// preferring a horizontal one. `None` when the
/// tiles don't share a line, leave a gap, or cover a filled square.
pub fn placement_text(
    position: &Position,
    tiles: &[(usize, usize, String)],
    direction: Option<Direction>,
) -> Option<String> {
    let (first_row, first_col, _) = tiles.first()?;
    let (first_row, first_col) = (*first_row, *first_col);
    let filled = |row: usize, col: usize| position.tile(row, col).is_some();
    let size = position.dim();
    let direction = if tiles.len() > 1 {
        if tiles.iter().all(|(row, _, _)| *row == first_row) {
            Direction::Horizontal
        } else if tiles.iter().all(|(_, col, _)| *col == first_col) {
            Direction::Vertical
        } else {
            return None;
        }
    } else {
        let across = (first_col > 0 && filled(first_row, first_col - 1))
            || filled(first_row, first_col + 1);
        let down = (first_row > 0 && filled(first_row - 1, first_col))
            || filled(first_row + 1, first_col);
        match (direction, across, down) {
            // The direction asked for, unless the tile only hooks the other
            // way.
            (Some(Direction::Horizontal), false, true) => Direction::Vertical,
            (Some(Direction::Vertical), true, false) => Direction::Horizontal,
            (Some(direction), _, _) => direction,
            (None, false, true) => Direction::Vertical,
            (None, _, _) => Direction::Horizontal,
        }
    };
    // Squares along the line, by their offset on it.
    let square = |offset: usize| match direction {
        Direction::Horizontal => (first_row, offset),
        Direction::Vertical => (offset, first_col),
    };
    let offset_of = |(row, col): (usize, usize)| match direction {
        Direction::Horizontal => col,
        Direction::Vertical => row,
    };
    let new_tile = |offset: usize| {
        let (row, col) = square(offset);
        tiles
            .iter()
            .find(|(tile_row, tile_col, _)| *tile_row == row && *tile_col == col)
    };
    if tiles.iter().any(|(row, col, _)| *row >= size || *col >= size || filled(*row, *col)) {
        return None;
    }
    let offsets = tiles.iter().map(|(row, col, _)| offset_of((*row, *col)));
    let (mut start, mut end) = (offsets.clone().min()?, offsets.max()?);
    while start > 0 && {
        let (row, col) = square(start - 1);
        filled(row, col)
    } {
        start -= 1;
    }
    while end + 1 < size && {
        let (row, col) = square(end + 1);
        filled(row, col)
    } {
        end += 1;
    }
    let mut word: Vec<String> = Vec::new();
    for offset in start..=end {
        if let Some((_, _, letter)) = new_tile(offset) {
            word.push(letter.clone());
        } else {
            let (row, col) = square(offset);
            if !filled(row, col) {
                return None;
            }
            word.push(".".into());
        }
    }
    let (row, col) = square(start);
    let column = COLUMN_LETTERS.get(col..=col)?;
    let coordinate = match direction {
        Direction::Horizontal => format!("{}{column}", row + 1),
        Direction::Vertical => format!("{column}{}", row + 1),
    };
    Some(format!("{coordinate} {}", join_letters(&word)))
}

/// Options for static move generation.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct GenOpts {
    /// The rack to generate for; `None` uses the rack the record gives the
    /// player on turn.
    pub rack: Option<String>,
    /// How many moves, best first.
    pub count: u32,
}

impl Default for GenOpts {
    fn default() -> Self {
        GenOpts {
            rack: None,
            count: 15,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn position_with_retains() -> Position {
        let rows = "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15";
        Position::from_cgp(&format!("{rows} / 0/0 0"), 0, None).unwrap()
    }

    fn tiles(list: &[(usize, usize, &str)]) -> Vec<(usize, usize, String)> {
        list.iter()
            .map(|(row, col, letter)| (*row, *col, letter.to_string()))
            .collect()
    }

    #[test]
    fn placements_read_as_moves() {
        let board = position_with_retains();
        // Hooking S onto the end of RETAINS at 8L: across, through the word.
        assert_eq!(
            placement_text(&board, &tiles(&[(7, 10, "S")]), None).unwrap(),
            "8D .......S"
        );
        // A and E around the R at 8D, down column D.
        assert_eq!(
            placement_text(&board, &tiles(&[(6, 3, "A"), (8, 3, "e")]), None).unwrap(),
            "D7 A.e"
        );
        // A lone tile under the R reads down.
        assert_eq!(
            placement_text(&board, &tiles(&[(8, 3, "E")]), None).unwrap(),
            "D8 .E"
        );
        assert_eq!(
            placement_text(&board, &tiles(&[(8, 3, "E")]), Some(Direction::Horizontal)).unwrap(),
            "D8 .E"
        );
        assert_eq!(
            placement_text(&board, &tiles(&[(0, 0, "E")]), Some(Direction::Vertical)).unwrap(),
            "A1 E"
        );
        // A gap, two lines, and a filled square.
        assert!(placement_text(&board, &tiles(&[(0, 0, "A"), (0, 2, "B")]), None).is_none());
        assert!(placement_text(&board, &tiles(&[(0, 0, "A"), (1, 1, "B")]), None).is_none());
        assert!(placement_text(&board, &tiles(&[(7, 3, "A")]), None).is_none());
        assert_eq!(
            placement_text(&board, &tiles(&[(0, 0, "NY")]), None).unwrap(),
            "1A [NY]"
        );
    }

    #[test]
    fn typed_placements_give_the_tiles_they_put_down() {
        let empty = Position::from_cgp("15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0", 0, None)
            .unwrap();
        assert_eq!(
            typed_placement_tiles(&empty, "8D RETaINS").unwrap().concat(),
            "RET?INS"
        );
        let board = position_with_retains();
        // Through the R of RETAINS at 8D, down column D.
        assert_eq!(typed_placement_tiles(&board, "D7 A(R)E").unwrap().concat(), "AE");
        assert_eq!(typed_placement_tiles(&board, "D7 ARE").unwrap().concat(), "AE");
        assert_eq!(typed_placement_tiles(&board, "D7 A.E").unwrap().concat(), "AE");
        assert!(typed_placement_tiles(&board, "8D RETAINS").is_none());
        assert!(typed_placement_tiles(&board, "8N TOO").is_none());
        assert!(typed_placement_tiles(&board, "exch ABC").is_none());
        assert!(typed_placement_tiles(&board, "pass").is_none());
    }
}
