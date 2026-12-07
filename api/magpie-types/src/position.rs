use crate::letters::split_letters;
use serde::{Deserialize, Serialize};
use std::fmt;

/// A tile on the board.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Tile {
    /// The letter it stands for, upper case, without brackets.
    pub letter: String,
    /// Whether it is a blank.
    pub blank: bool,
    /// The player who played it, when known.
    pub owner: Option<usize>,
}

/// A position: the board, both racks and scores, and the player on turn.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Position {
    /// Rows of squares, top to bottom.
    pub board: Vec<Vec<Option<Tile>>>,
    /// Each player's rack as the record knows it (often only the player on
    /// turn's), as letters without brackets; `?` is a blank.
    pub racks: [Vec<String>; 2],
    pub scores: [i32; 2],
    pub on_turn: usize,
    /// Consecutive scoreless turns.
    pub zero_turns: u32,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct PositionError(pub String);

impl fmt::Display for PositionError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(formatter, "invalid position: {}", self.0)
    }
}

impl std::error::Error for PositionError {}

impl Position {
    /// Reads a CGP (`<rows> <rack>/<rack> <score>/<score> <zero turns>`),
    /// whose racks and scores list the player on turn first. `owners` is the
    /// engine's grid of who played each square (-1 for nobody), when known.
    pub fn from_cgp(
        cgp: &str,
        on_turn: usize,
        owners: Option<&[Vec<i8>]>,
    ) -> Result<Position, PositionError> {
        let mut fields = cgp.split_whitespace();
        let rows = fields.next().ok_or_else(|| PositionError("empty".into()))?;
        let racks = fields.next().unwrap_or("/");
        let scores = fields.next().unwrap_or("0/0");
        let zero_turns = fields.next().unwrap_or("0");
        let board = rows
            .split('/')
            .enumerate()
            .map(|(row, text)| parse_row(text, row, owners))
            .collect::<Result<Vec<_>, _>>()?;
        if board.is_empty() || board.iter().any(|row| row.len() != board.len()) {
            return Err(PositionError(format!("the board isn't square: {rows}")));
        }
        let on_turn = on_turn.min(1);
        let other = 1 - on_turn;
        let (first_rack, second_rack) = racks
            .split_once('/')
            .ok_or_else(|| PositionError(format!("bad racks: {racks}")))?;
        let (first_score, second_score) = scores
            .split_once('/')
            .ok_or_else(|| PositionError(format!("bad scores: {scores}")))?;
        let parse_score = |text: &str| {
            text.parse::<i32>()
                .map_err(|_| PositionError(format!("bad score: {text}")))
        };
        let mut position = Position {
            board,
            racks: [Vec::new(), Vec::new()],
            scores: [0, 0],
            on_turn,
            zero_turns: zero_turns.parse().unwrap_or(0),
        };
        position.racks[on_turn] = split_letters(first_rack);
        position.racks[other] = split_letters(second_rack);
        position.scores[on_turn] = parse_score(first_score)?;
        position.scores[other] = parse_score(second_score)?;
        Ok(position)
    }

    pub fn dim(&self) -> usize {
        self.board.len()
    }

    pub fn tile(&self, row: usize, col: usize) -> Option<&Tile> {
        self.board.get(row)?.get(col)?.as_ref()
    }

    pub fn is_empty(&self) -> bool {
        self.board.iter().flatten().all(Option::is_none)
    }

    /// The letters on the board, blanks as `?`, for counting unseen tiles.
    pub fn board_letters(&self) -> impl Iterator<Item = &str> {
        self.board.iter().flatten().flatten().map(|tile| {
            if tile.blank {
                "?"
            } else {
                tile.letter.as_str()
            }
        })
    }
}

fn parse_row(
    text: &str,
    row: usize,
    owners: Option<&[Vec<i8>]>,
) -> Result<Vec<Option<Tile>>, PositionError> {
    let mut squares = Vec::new();
    let mut empty_run = String::new();
    let flush = |run: &mut String, squares: &mut Vec<Option<Tile>>| -> Result<(), PositionError> {
        if !run.is_empty() {
            let count: usize = run
                .parse()
                .map_err(|_| PositionError(format!("bad row: {text}")))?;
            squares.extend(std::iter::repeat_n(None, count));
            run.clear();
        }
        Ok(())
    };
    let mut letters = String::new();
    for character in text.chars() {
        if character.is_ascii_digit() && !letters_open(&letters) {
            if !letters.is_empty() {
                push_letters(&letters, row, owners, &mut squares);
                letters.clear();
            }
            empty_run.push(character);
        } else {
            flush(&mut empty_run, &mut squares)?;
            letters.push(character);
        }
    }
    flush(&mut empty_run, &mut squares)?;
    push_letters(&letters, row, owners, &mut squares);
    Ok(squares)
}

/// Whether a bracketed letter is still open, so a digit inside it isn't a
/// run of empty squares.
fn letters_open(letters: &str) -> bool {
    letters
        .rfind('[')
        .is_some_and(|open| letters[open..].find(']').is_none())
}

fn push_letters(
    letters: &str,
    row: usize,
    owners: Option<&[Vec<i8>]>,
    squares: &mut Vec<Option<Tile>>,
) {
    for letter in split_letters(letters) {
        let col = squares.len();
        let blank = letter.chars().any(char::is_lowercase);
        let owner = owners
            .and_then(|grid| grid.get(row)?.get(col).copied())
            .filter(|owner| *owner >= 0)
            .map(|owner| owner as usize);
        squares.push(Some(Tile {
            letter: letter.to_uppercase(),
            blank,
            owner,
        }));
    }
}

/// A premium square.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub enum Bonus {
    None,
    DoubleLetter,
    TripleLetter,
    DoubleWord,
    TripleWord,
}

/// The board's premium squares.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct BoardLayout {
    squares: Vec<Vec<Bonus>>,
    pub start: (usize, usize),
}

impl BoardLayout {
    /// The standard 15×15 board (the engine's `CrosswordGame` layout).
    pub fn standard() -> BoardLayout {
        const ROWS: [&str; 15] = [
            "W..l...W...l..W",
            ".w...L...L...w.",
            "..w...l.l...w..",
            "l..w...l...w..l",
            "....w.....w....",
            ".L...L...L...L.",
            "..l...l.l...l..",
            "W..l...w...l..W",
            "..l...l.l...l..",
            ".L...L...L...L.",
            "....w.....w....",
            "l..w...l...w..l",
            "..w...l.l...w..",
            ".w...L...L...w.",
            "W..l...W...l..W",
        ];
        let squares = ROWS
            .iter()
            .map(|row| {
                row.chars()
                    .map(|square| match square {
                        'W' => Bonus::TripleWord,
                        'w' => Bonus::DoubleWord,
                        'L' => Bonus::TripleLetter,
                        'l' => Bonus::DoubleLetter,
                        _ => Bonus::None,
                    })
                    .collect()
            })
            .collect();
        BoardLayout {
            squares,
            start: (7, 7),
        }
    }

    pub fn dim(&self) -> usize {
        self.squares.len()
    }

    pub fn bonus(&self, row: usize, col: usize) -> Bonus {
        self.squares[row][col]
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_a_cgp() {
        let cgp = "15/15/15/15/15/15/15/3RETAiNS5/15/15/15/15/15/15/15 DEIOSTU/ 0/66 0";
        let mut owners = vec![vec![-1i8; 15]; 15];
        owners[7][3] = 0;
        let position = Position::from_cgp(cgp, 1, Some(&owners)).unwrap();
        assert_eq!(position.dim(), 15);
        assert_eq!(position.scores, [66, 0]);
        assert_eq!(position.racks[1].join(""), "DEIOSTU");
        assert!(position.racks[0].is_empty());
        let tile = position.tile(7, 3).unwrap();
        assert_eq!(tile.letter, "R");
        assert_eq!(tile.owner, Some(0));
        let blank = position.tile(7, 7).unwrap();
        assert!(blank.blank);
        assert_eq!(blank.letter, "I");
        assert!(position.tile(7, 10).is_none());
        assert_eq!(position.board_letters().count(), 7);
    }

    #[test]
    fn reads_multi_character_letters() {
        let row = "[NY]A[l·l]12";
        let mut rows = vec!["15"; 15];
        rows[0] = row;
        let cgp = format!("{} [QU]A?/ 1/2 0", rows.join("/"));
        let position = Position::from_cgp(&cgp, 0, None).unwrap();
        assert_eq!(position.tile(0, 0).unwrap().letter, "NY");
        assert_eq!(position.tile(0, 2).unwrap().letter, "L·L");
        assert!(position.tile(0, 2).unwrap().blank);
        assert_eq!(position.racks[0], vec!["QU", "A", "?"]);
        assert_eq!(position.scores, [1, 2]);
    }

    #[test]
    fn layout_is_symmetric() {
        let layout = BoardLayout::standard();
        for row in 0..15 {
            for col in 0..15 {
                assert_eq!(layout.bonus(row, col), layout.bonus(col, row));
            }
        }
        assert_eq!(layout.bonus(7, 7), Bonus::DoubleWord);
    }
}
