use crate::letters::{join_letters, split_letters};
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

    /// `player`'s rack as the engine reads it, letters of several characters
    /// in brackets ("AE[NY]"); empty when unknown.
    pub fn rack_text(&self, player: usize) -> String {
        join_letters(&self.racks[player])
    }

    pub fn is_empty(&self) -> bool {
        self.board.iter().flatten().all(Option::is_none)
    }

    /// An empty board of `dim` squares a side, player 0 on turn.
    pub fn empty(dim: usize) -> Position {
        Position {
            board: vec![vec![None; dim]; dim],
            racks: [Vec::new(), Vec::new()],
            scores: [0, 0],
            on_turn: 0,
            zero_turns: 0,
        }
    }

    /// The position as a CGP, the player on turn's rack and score first
    /// (`from_cgp`'s inverse; who played each tile isn't part of it).
    pub fn to_cgp(&self) -> String {
        let rows: Vec<String> = self
            .board
            .iter()
            .map(|row| {
                let mut text = String::new();
                let mut empty = 0;
                for square in row {
                    match square {
                        None => empty += 1,
                        Some(tile) => {
                            if empty > 0 {
                                text.push_str(&empty.to_string());
                                empty = 0;
                            }
                            let letter = if tile.blank {
                                tile.letter.to_lowercase()
                            } else {
                                tile.letter.clone()
                            };
                            text.push_str(&join_letters(&[letter]));
                        }
                    }
                }
                if empty > 0 {
                    text.push_str(&empty.to_string());
                }
                text
            })
            .collect();
        let on_turn = self.on_turn.min(1);
        let other = 1 - on_turn;
        format!(
            "{} {}/{} {}/{} {}",
            rows.join("/"),
            self.rack_text(on_turn),
            self.rack_text(other),
            self.scores[on_turn],
            self.scores[other],
            self.zero_turns
        )
    }

    /// Who played each square, as the engine writes it (-1 for nobody or
    /// unknown).
    pub fn owners(&self) -> Vec<Vec<i8>> {
        self.board
            .iter()
            .map(|row| {
                row.iter()
                    .map(|square| {
                        square
                            .as_ref()
                            .and_then(|tile| tile.owner)
                            .map_or(-1, |owner| owner as i8)
                    })
                    .collect()
            })
            .collect()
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

/// What a square of the board does to the tiles played on it.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash, Serialize, Deserialize)]
pub enum Bonus {
    #[default]
    None,
    DoubleLetter,
    TripleLetter,
    QuadrupleLetter,
    DoubleWord,
    TripleWord,
    QuadrupleWord,
    /// No tile goes here, and words end at it as at the board's edge.
    Brick,
}

impl Bonus {
    pub const ALL: [Bonus; 8] = [
        Bonus::None,
        Bonus::DoubleLetter,
        Bonus::TripleLetter,
        Bonus::QuadrupleLetter,
        Bonus::DoubleWord,
        Bonus::TripleWord,
        Bonus::QuadrupleWord,
        Bonus::Brick,
    ];

    /// The square in a layout file (the engine's `bonus_square.h`).
    pub fn character(self) -> char {
        match self {
            Bonus::None => ' ',
            Bonus::DoubleLetter => '\'',
            Bonus::TripleLetter => '"',
            Bonus::QuadrupleLetter => '^',
            Bonus::DoubleWord => '-',
            Bonus::TripleWord => '=',
            Bonus::QuadrupleWord => '~',
            Bonus::Brick => '#',
        }
    }

    pub fn from_character(character: char) -> Option<Bonus> {
        Bonus::ALL
            .into_iter()
            .find(|bonus| bonus.character() == character)
    }

    /// Its label on the board; none for a plain square or a brick.
    pub fn label(self) -> &'static str {
        match self {
            Bonus::None | Bonus::Brick => "",
            Bonus::DoubleLetter => "DL",
            Bonus::TripleLetter => "TL",
            Bonus::QuadrupleLetter => "QL",
            Bonus::DoubleWord => "DW",
            Bonus::TripleWord => "TW",
            Bonus::QuadrupleWord => "QW",
        }
    }

    /// Its name in words, in lower case; none for a plain square.
    pub fn name(self) -> &'static str {
        match self {
            Bonus::None => "",
            Bonus::DoubleLetter => "double letter",
            Bonus::TripleLetter => "triple letter",
            Bonus::QuadrupleLetter => "quadruple letter",
            Bonus::DoubleWord => "double word",
            Bonus::TripleWord => "triple word",
            Bonus::QuadrupleWord => "quadruple word",
            Bonus::Brick => "brick",
        }
    }

    /// The style class of its squares; none for a plain square.
    pub fn class(self) -> &'static str {
        match self {
            Bonus::None => "",
            Bonus::DoubleLetter => "dl",
            Bonus::TripleLetter => "tl",
            Bonus::QuadrupleLetter => "ql",
            Bonus::DoubleWord => "dw",
            Bonus::TripleWord => "tw",
            Bonus::QuadrupleWord => "qw",
            Bonus::Brick => "brick",
        }
    }
}

/// The standard layout's name to the engine.
pub const STANDARD_LAYOUT: &str = "standard15";

/// The most characters a layout's name has (the engine's
/// `BOARD_LAYOUT_MAX_NAME_LENGTH`).
pub const MAX_LAYOUT_NAME: usize = 40;

/// A board: its name, its squares, and the one the first word covers.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(try_from = "WireLayout", into = "WireLayout")]
pub struct BoardLayout {
    pub name: String,
    squares: Vec<Vec<Bonus>>,
    pub start: (usize, usize),
}

/// A layout as the engine writes one: its rows a character a square, as a
/// layout file has them.
#[derive(Clone, Debug, Serialize, Deserialize)]
struct WireLayout {
    name: String,
    start: (usize, usize),
    rows: Vec<String>,
}

impl TryFrom<WireLayout> for BoardLayout {
    type Error = PositionError;

    fn try_from(wire: WireLayout) -> Result<BoardLayout, PositionError> {
        let squares: Vec<Vec<Bonus>> = wire
            .rows
            .iter()
            .map(|row| row.chars().map(Bonus::from_character).collect())
            .collect::<Option<_>>()
            .ok_or_else(|| PositionError("a board square isn't known".into()))?;
        let dim = squares.len();
        if dim == 0
            || squares.iter().any(|row| row.len() != dim)
            || wire.start.0 >= dim
            || wire.start.1 >= dim
        {
            return Err(PositionError("the board layout isn't square".into()));
        }
        Ok(BoardLayout {
            name: wire.name,
            squares,
            start: wire.start,
        })
    }
}

impl From<BoardLayout> for WireLayout {
    fn from(layout: BoardLayout) -> WireLayout {
        WireLayout {
            rows: layout.rows(),
            name: layout.name,
            start: layout.start,
        }
    }
}

impl BoardLayout {
    /// The standard 15×15 board (the engine's `standard15`).
    pub fn standard() -> BoardLayout {
        const ROWS: [&str; 15] = [
            "=  '   =   '  =",
            " -   \"   \"   - ",
            "  -   ' '   -  ",
            "'  -   '   -  '",
            "    -     -    ",
            " \"   \"   \"   \" ",
            "  '   ' '   '  ",
            "=  '   -   '  =",
            "  '   ' '   '  ",
            " \"   \"   \"   \" ",
            "    -     -    ",
            "'  -   '   -  '",
            "  -   ' '   -  ",
            " -   \"   \"   - ",
            "=  '   =   '  =",
        ];
        let squares = ROWS
            .iter()
            .map(|row| {
                row.chars()
                    .map(|square| Bonus::from_character(square).unwrap_or_default())
                    .collect()
            })
            .collect();
        BoardLayout {
            name: STANDARD_LAYOUT.into(),
            squares,
            start: (7, 7),
        }
    }

    /// A board of plain squares, its start in the middle.
    pub fn blank(name: &str, dim: usize) -> BoardLayout {
        BoardLayout {
            name: name.into(),
            squares: vec![vec![Bonus::None; dim]; dim],
            start: (dim / 2, dim / 2),
        }
    }

    pub fn dim(&self) -> usize {
        self.squares.len()
    }

    pub fn bonus(&self, row: usize, col: usize) -> Bonus {
        self.squares[row][col]
    }

    pub fn set_bonus(&mut self, row: usize, col: usize, bonus: Bonus) {
        self.squares[row][col] = bonus;
    }

    /// Whether the two are the same board, whatever they are called.
    pub fn squares_match(&self, other: &BoardLayout) -> bool {
        self.squares == other.squares && self.start == other.start
    }

    /// Whether tiles can go on the square: it is on the board, and isn't a
    /// brick.
    pub fn is_open(&self, row: usize, col: usize) -> bool {
        self.squares
            .get(row)
            .and_then(|squares| squares.get(col))
            .is_some_and(|bonus| *bonus != Bonus::Brick)
    }

    /// Whether a word can be played on the start square.
    pub fn can_be_started(&self) -> bool {
        let (row, col) = self.start;
        self.is_open(row, col)
            && (self.is_open(row + 1, col)
                || self.is_open(row, col + 1)
                || (row > 0 && self.is_open(row - 1, col))
                || (col > 0 && self.is_open(row, col - 1)))
    }

    /// Each row, a character a square.
    pub fn rows(&self) -> Vec<String> {
        self.squares
            .iter()
            .map(|row| row.iter().map(|bonus| bonus.character()).collect())
            .collect()
    }

    /// The layout file's text.
    pub fn to_text(&self) -> String {
        format!(
            "{}, {}\n{}",
            self.start.0,
            self.start.1,
            self.rows().join("\n")
        )
    }
}

/// A layout the engine has.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LayoutInfo {
    #[serde(flatten)]
    pub layout: BoardLayout,
    /// MAGPIE's own, which can't be changed or deleted.
    pub built_in: bool,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn layouts_go_through_the_engines_json() {
        let mut layout = BoardLayout::standard();
        assert_eq!(layout.bonus(0, 0), Bonus::TripleWord);
        for (col, bonus) in Bonus::ALL.into_iter().enumerate() {
            layout.set_bonus(1, col, bonus);
        }
        layout.start = (3, 9);
        let text = serde_json::to_string(&layout).unwrap();
        assert!(text.contains(r##"" '\"^-=~#"##), "{text}");
        assert_eq!(serde_json::from_str::<BoardLayout>(&text).unwrap(), layout);
        let info: LayoutInfo =
            serde_json::from_str(&text.replacen('{', r#"{"builtIn":true,"#, 1)).unwrap();
        assert!(info.built_in);
        assert_eq!(info.layout, layout);
        for bad in [
            r#"{"name":"a","start":[0,0],"rows":["  "," "]}"#,
            r#"{"name":"a","start":[0,2],"rows":["  ","  "]}"#,
            r#"{"name":"a","start":[0,0],"rows":["x ","  "]}"#,
        ] {
            assert!(serde_json::from_str::<BoardLayout>(bad).is_err(), "{bad}");
        }
    }

    #[test]
    fn a_walled_in_start_cannot_be_played() {
        let mut layout = BoardLayout::blank("mine", 15);
        assert!(layout.can_be_started());
        layout.start = (0, 0);
        layout.set_bonus(0, 1, Bonus::Brick);
        assert!(layout.can_be_started());
        layout.set_bonus(1, 0, Bonus::Brick);
        assert!(!layout.can_be_started());
        layout.start = (0, 1);
        assert!(!layout.can_be_started());
        assert!(!layout.is_open(0, 1) && !layout.is_open(15, 0));
    }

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
        // Back as text, the tile stays one tile.
        assert_eq!(position.rack_text(0), "[QU]A?");
        assert_eq!(position.rack_text(1), "");
        assert_eq!(position.scores, [1, 2]);
    }

    #[test]
    fn writes_the_cgp_it_reads() {
        for cgp in [
            "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15 AB?/CD 66/12 1",
            "15/15/15/15/15/15/15/3[CH]A[ll]E8/15/15/15/15/15/15/15 [LL]X/ 0/0 0",
            "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0",
        ] {
            for on_turn in 0..2 {
                let position = Position::from_cgp(cgp, on_turn, None).unwrap();
                assert_eq!(position.to_cgp(), cgp);
            }
        }
        let mut empty = Position::empty(15);
        empty.on_turn = 1;
        empty.scores = [10, 20];
        assert!(empty.to_cgp().ends_with(" / 20/10 0"));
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
