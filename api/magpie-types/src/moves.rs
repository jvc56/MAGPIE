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
