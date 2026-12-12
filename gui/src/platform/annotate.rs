//! Annotation mode's text outputs, as WatchGCG (`watch_gcg.py`) writes
//! them, byte for byte, so the OBS scenes made for it keep working. It
//! reads the GCG's text itself, line by line with WatchGCG's patterns,
//! rather than the GUI's game, so that its quirks carry over:
//! - the unseen tiles start from a fixed English bag;
//! - each `#rack` line's tiles are taken out of the unseen tiles;
//! - a `--` line takes the previous play's tiles off the board and puts
//!   them back in the bag;
//! - a line WatchGCG fails on (a name it doesn't know, a square off the
//!   board, a letter not in the bag) fails the whole update here too.

use regex::Regex;
use std::collections::HashMap;
use std::sync::LazyLock;

const BOARD_SIZE: usize = 15;
#[cfg(test)]
const LAST_PLAY_PREFIX: &str = "     LAST PLAY: ";
const POWER_TILES: &str = "SJQXZ?";
const VOWELS: &str = "aeiouAEIOU";
/// The bag the unseen tiles start from, in WatchGCG's order.
const BAG: [(char, i32); 27] = [
    ('A', 9),
    ('B', 2),
    ('C', 2),
    ('D', 4),
    ('E', 12),
    ('F', 2),
    ('G', 3),
    ('H', 2),
    ('I', 9),
    ('J', 1),
    ('K', 1),
    ('L', 4),
    ('M', 2),
    ('N', 6),
    ('O', 8),
    ('P', 2),
    ('Q', 1),
    ('R', 6),
    ('S', 4),
    ('T', 6),
    ('U', 4),
    ('V', 2),
    ('W', 2),
    ('X', 1),
    ('Y', 2),
    ('Z', 1),
    ('?', 2),
];

fn pattern(text: &str) -> Regex {
    Regex::new(text).expect("the pattern is valid")
}

static PLAYER1: LazyLock<Regex> = LazyLock::new(|| pattern(r"#player1\s+(\S+)"));
static PLAYER2: LazyLock<Regex> = LazyLock::new(|| pattern(r"#player2\s+(\S+)"));
static SCORE: LazyLock<Regex> = LazyLock::new(|| pattern(r"^>([^:]+).*\D(\d+)$"));
static PLACEMENT: LazyLock<Regex> =
    LazyLock::new(|| pattern(r"^>([^:]+):\s+[\w\?]+\s+(\w+)\s+([\w\.]+)\s+(\S+)\s+(\S+)"));
static EXCHANGE: LazyLock<Regex> =
    LazyLock::new(|| pattern(r"^>([^:]+):\s+[\w\?]+\s+-([\w\?]+)\s+(\S+)\s+(\d+)"));
static PASS: LazyLock<Regex> =
    LazyLock::new(|| pattern(r"^>([^:]+):\s+[\w\?]+\s+-\s+(\S+)\s+(\d+)"));
static WITHDRAWN: LazyLock<Regex> = LazyLock::new(|| pattern(r"^>[^:]+:\s+[\w\?]+\s+--"));
static RACK: LazyLock<Regex> = LazyLock::new(|| pattern(r"^#rack\d\s([\w\?]+)"));
static LEX_SUFFIX: LazyLock<Regex> = LazyLock::new(|| pattern(r"[+#x$]+$"));

/// Why an update failed, as WatchGCG would have failed on it.
pub type Failure = String;

/// Whether a tile counts as a power tile: its upper case is one of them.
fn is_power(tile: char) -> bool {
    let upper: String = tile.to_uppercase().collect();
    upper.chars().count() == 1 && POWER_TILES.contains(upper.as_str())
}

/// A Python list index: negative counts from the end.
fn py_index(index: i64, len: usize) -> Result<usize, Failure> {
    let resolved = if index < 0 { index + len as i64 } else { index };
    if (0..len as i64).contains(&resolved) {
        Ok(resolved as usize)
    } else {
        Err(format!("index {index} out of range"))
    }
}

/// Python's `int()` of a run of digits.
fn py_int(text: &str) -> Result<i64, Failure> {
    let digits = text.trim();
    if digits.is_empty() || !digits.chars().all(|c| c.is_ascii_digit()) {
        return Err(format!("invalid literal for int(): '{text}'"));
    }
    digits
        .parse()
        .map_err(|_| format!("invalid literal for int(): '{text}'"))
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum MoveType {
    Unspecified,
    Placement,
    Exchange,
    Pass,
}

/// Where a position's first square is, and whether it runs across.
fn square_of(position: &str) -> Result<(i64, i64, bool), Failure> {
    let chars: Vec<char> = position.chars().collect();
    let first = *chars.first().ok_or("string index out of range")?;
    if first.is_ascii_digit() {
        let second = *chars.get(1).ok_or("string index out of range")?;
        let row_end = if second.is_ascii_digit() { 2 } else { 1 };
        let row = py_int(&chars[..row_end].iter().collect::<String>())? - 1;
        let rest = &chars[row_end..];
        if rest.len() != 1 {
            return Err("ord() expected a character".into());
        }
        Ok((row, i64::from(u32::from(rest[0])) - i64::from(b'A'), true))
    } else {
        let col = i64::from(u32::from(first)) - i64::from(b'A');
        let row = py_int(&chars[1..].iter().collect::<String>())? - 1;
        Ok((row, col, false))
    }
}

struct Board {
    squares: [[String; BOARD_SIZE]; BOARD_SIZE],
}

impl Board {
    fn new() -> Board {
        Board {
            squares: std::array::from_fn(|_| std::array::from_fn(|_| String::new())),
        }
    }

    fn square(&mut self, row: i64, col: i64) -> Result<&mut String, Failure> {
        let row = py_index(row, BOARD_SIZE)?;
        let col = py_index(col, BOARD_SIZE)?;
        Ok(&mut self.squares[row][col])
    }

    fn set_tiles(&mut self, position: &str, word: &str, place: bool) -> Result<(), Failure> {
        let (row, col, across) = square_of(position)?;
        for (offset, tile) in word.chars().enumerate() {
            if tile == '.' {
                continue;
            }
            let offset = offset as i64;
            let (at_row, at_col) = if across {
                (row, col + offset)
            } else {
                (row + offset, col)
            };
            *self.square(at_row, at_col)? = if place {
                tile.to_string()
            } else {
                String::new()
            };
        }
        Ok(())
    }

    /// The word as played, the tiles played through in parentheses.
    fn filled_in_word(&mut self, position: &str, word: &str) -> Result<String, Failure> {
        let (mut row, mut col, across) = square_of(position)?;
        let tiles: Vec<char> = word.chars().collect();
        let mut filled = String::new();
        for (index, &tile) in tiles.iter().enumerate() {
            let shown = if tile == '.' {
                let through = self.square(row, col)?.clone();
                if index == 0 {
                    filled.push('(');
                }
                through
            } else {
                tile.to_string()
            };
            filled.push_str(&shown);
            if tile == '.' && (index == tiles.len() - 1 || tiles[index + 1] != '.') {
                filled.push(')');
            }
            if tile != '.' && index + 1 < tiles.len() && tiles[index + 1] == '.' {
                filled.push('(');
            }
            if across {
                col += 1;
            } else {
                row += 1;
            }
        }
        Ok(filled)
    }
}

struct Bag {
    counts: Vec<(char, i32)>,
}

impl Bag {
    fn count(&mut self, tile: char) -> Result<&mut i32, Failure> {
        let key = if tile.is_lowercase() { '?' } else { tile };
        self.counts
            .iter_mut()
            .find(|(letter, _)| *letter == key)
            .map(|(_, count)| count)
            .ok_or_else(|| format!("KeyError: '{key}'"))
    }

    fn change(&mut self, word: &str, step: i32) -> Result<(), Failure> {
        for tile in word.chars().filter(|tile| *tile != '.') {
            *self.count(tile)? += step;
        }
        Ok(())
    }

    fn text(&self) -> String {
        let mut text = String::new();
        for (letter, count) in &self.counts {
            if *count > 0 {
                for _ in 0..*count {
                    text.push(*letter);
                }
                text.push(' ');
            }
        }
        text
    }

    /// How many tiles are unseen, and how many of them are vowels.
    fn unseen(&self) -> (i32, i32) {
        self.counts.iter().filter(|(_, count)| *count > 0).fold(
            (0, 0),
            |(tiles, vowels), (letter, count)| {
                (
                    tiles + count,
                    vowels + if VOWELS.contains(*letter) { *count } else { 0 },
                )
            },
        )
    }
}

/// A blank played: the word it was played in, as WatchGCG writes it.
struct Blank {
    word: String,
}

/// The game as WatchGCG reads it from a GCG.
pub struct Annotation {
    names: [String; 2],
    scores: [i64; 2],
    indexes: HashMap<String, usize>,
    board: Board,
    bag: Bag,
    previous_player: String,
    previous_position: String,
    previous_word: String,
    previous_score: String,
    previous_total: String,
    previous_type: MoveType,
    blanks: Vec<Blank>,
    tiles_played: [i64; 2],
    power_played: [i64; 2],
}

/// A definitions file: each word's definition, and the lexicon symbols
/// written after it.
#[derive(Default)]
pub struct Definitions {
    definitions: HashMap<String, String>,
    symbols: HashMap<String, String>,
}

/// Reads a definitions CSV of `WORD[symbols],"definition"` lines, as
/// WatchGCG reads it: a line without a comma fails it.
pub fn read_definitions(text: &str) -> Result<Definitions, Failure> {
    let mut definitions = Definitions::default();
    for line in py_lines(text) {
        let trimmed = line.trim();
        let Some((raw_word, definition)) = trimmed.split_once(',') else {
            return Err(format!("Invalid definition: {line}"));
        };
        let definition = definition.trim();
        let chars: Vec<char> = definition.chars().collect();
        let definition: String = if chars.len() >= 2 {
            chars[1..chars.len() - 1].iter().collect()
        } else {
            String::new()
        };
        let key = LEX_SUFFIX.replace(raw_word.trim(), "").to_uppercase();
        let symbols = LEX_SUFFIX
            .find(raw_word)
            .map(|found| found.as_str().to_string())
            .unwrap_or_default();
        definitions.definitions.insert(key.clone(), definition);
        definitions.symbols.insert(key, symbols);
    }
    Ok(definitions)
}

/// A file's lines as Python's text mode reads them: any of `\r\n`, `\r`
/// and `\n` ends a line, and the ending is left off.
fn py_lines(text: &str) -> Vec<String> {
    let text = text.replace("\r\n", "\n").replace('\r', "\n");
    let mut lines: Vec<String> = text.split('\n').map(str::to_string).collect();
    if text.ends_with('\n') || text.is_empty() {
        lines.pop();
    }
    lines
}

/// Only letters, upper-cased: the word without its parentheses.
fn letters_only(word: &str) -> String {
    word.to_uppercase()
        .chars()
        .filter(|c| c.is_ascii_alphabetic())
        .collect()
}

/// Python's `str.rjust`.
#[cfg(test)]
fn rjust(text: &str, width: usize, fill: char) -> String {
    let len = text.chars().count();
    let mut padded: String = std::iter::repeat_n(fill, width.saturating_sub(len)).collect();
    padded.push_str(text);
    padded
}

impl Annotation {
    /// Reads a GCG's text as WatchGCG does.
    pub fn parse(gcg: &str) -> Result<Annotation, Failure> {
        let mut game = Annotation {
            names: [String::new(), String::new()],
            scores: [0, 0],
            indexes: HashMap::new(),
            board: Board::new(),
            bag: Bag {
                counts: BAG.to_vec(),
            },
            previous_player: String::new(),
            previous_position: String::new(),
            previous_word: String::new(),
            previous_score: String::new(),
            previous_total: String::new(),
            previous_type: MoveType::Unspecified,
            blanks: Vec::new(),
            tiles_played: [0, 0],
            power_played: [0, 0],
        };
        for line in py_lines(gcg) {
            game.read_line(&line)?;
        }
        Ok(game)
    }

    fn index_of(&self, name: &str) -> Result<usize, Failure> {
        self.indexes
            .get(name)
            .copied()
            .ok_or_else(|| format!("Could not find index for player: {name}"))
    }

    fn read_line(&mut self, line: &str) -> Result<(), Failure> {
        for (seat, pattern) in [(0, &*PLAYER1), (1, &*PLAYER2)] {
            if let Some(found) = pattern.captures(line) {
                if self.names[seat].is_empty() {
                    let name = found[1].trim().to_string();
                    self.indexes.insert(name.clone(), seat);
                    self.names[seat] = name;
                }
            }
        }
        if let Some(found) = SCORE.captures(line) {
            let seat = self.index_of(found[1].trim())?;
            self.scores[seat] = py_int(&found[2])?;
        }
        if let Some(found) = PLACEMENT.captures(line) {
            self.previous_player = found[1].trim().to_string();
            self.previous_position = found[2].trim().to_string();
            self.previous_word = found[3].trim().to_string();
            self.previous_score = found[4].trim().to_string();
            self.previous_total = found[5].trim().to_string();
            self.previous_type = MoveType::Placement;
            self.place_tiles()?;
        }
        if let Some(found) = EXCHANGE.captures(line) {
            self.previous_player = found[1].trim().to_string();
            self.previous_word = found[2].trim().to_string();
            self.previous_score = found[3].trim().to_string();
            self.previous_total = found[4].trim().to_string();
            self.previous_type = MoveType::Exchange;
        }
        if let Some(found) = PASS.captures(line) {
            self.previous_player = found[1].trim().to_string();
            self.previous_score = found[2].trim().to_string();
            self.previous_total = found[3].trim().to_string();
            self.previous_type = MoveType::Pass;
        }
        if WITHDRAWN.is_match(line) {
            self.unplace_tiles()?;
        }
        if let Some(found) = RACK.captures(line) {
            self.bag.change(found[1].trim(), -1)?;
        }
        self.previous_player = self.previous_player.replace('_', " ");
        Ok(())
    }

    fn place_tiles(&mut self) -> Result<(), Failure> {
        let (position, word) = (self.previous_position.clone(), self.previous_word.clone());
        self.board.set_tiles(&position, &word, true)?;
        self.bag.change(&word, -1)?;
        let seat = self.index_of(&self.previous_player)?;
        // Checks the position as WatchGCG does, though only blanks use it.
        square_of(&position)?;
        for tile in word.chars().filter(|tile| *tile != '.') {
            self.tiles_played[seat] += 1;
            if tile.is_lowercase() {
                let word = self.board.filled_in_word(&position, &word)?;
                self.blanks.push(Blank { word });
                self.power_played[seat] += 1;
            } else if is_power(tile) {
                self.power_played[seat] += 1;
            }
        }
        Ok(())
    }

    fn unplace_tiles(&mut self) -> Result<(), Failure> {
        let seat = self.index_of(&self.previous_player)?;
        let (position, word) = (self.previous_position.clone(), self.previous_word.clone());
        for tile in word.chars().filter(|tile| *tile != '.') {
            self.tiles_played[seat] -= 1;
            if tile.is_lowercase() {
                self.blanks.pop().ok_or("pop from empty list")?;
                self.power_played[seat] -= 1;
            } else if is_power(tile) {
                self.power_played[seat] -= 1;
            }
        }
        self.board.set_tiles(&position, &word, false)?;
        self.bag.change(&word, 1)
    }

    /// `NNN - NNN`, one score file; the tests check the formats against
    /// these, WatchGCG's own.
    #[cfg(test)]
    pub fn scores_text(&self) -> String {
        format!(
            "{} - {}",
            rjust(&self.scores[0].to_string(), 3, '0'),
            rjust(&self.scores[1].to_string(), 3, '0')
        )
    }

    /// A player's score, right-aligned in three spaces (two files).
    #[cfg(test)]
    pub fn score_text(&self, seat: usize) -> String {
        rjust(&self.scores[seat].to_string(), 3, ' ')
    }

    #[cfg(test)]
    pub fn unseen_text(&self) -> String {
        self.bag.text()
    }

    #[cfg(test)]
    pub fn count_text(&self) -> String {
        let (tiles, vowels) = self.bag.unseen();
        let consonants = tiles - vowels;
        format!(
            "{tiles} {}\n{} {} | {} {}",
            if tiles == 1 { "tile" } else { "tiles" },
            rjust(&vowels.to_string(), 2, ' '),
            if vowels == 1 { "vowel" } else { "vowels" },
            rjust(&consonants.to_string(), 2, ' '),
            if consonants == 1 {
                "consonant"
            } else {
                "consonants"
            },
        )
    }

    #[cfg(test)]
    pub fn last_play_text(&mut self, definitions: &Definitions) -> Result<String, Failure> {
        let (player, score, total) = (
            self.previous_player.clone(),
            self.previous_score.clone(),
            self.previous_total.clone(),
        );
        Ok(match self.previous_type {
            MoveType::Unspecified => String::new(),
            MoveType::Placement => {
                let (position, word) = (self.previous_position.clone(), self.previous_word.clone());
                let filled = self.board.filled_in_word(&position, &word)?;
                let plain = letters_only(&filled);
                let definition = definitions
                    .definitions
                    .get(&plain)
                    .cloned()
                    .unwrap_or_default();
                let symbols = definitions.symbols.get(&plain).cloned().unwrap_or_default();
                format!("{LAST_PLAY_PREFIX}{player} {position} {filled}{symbols} {score} {total} | {definition}")
            }
            MoveType::Exchange => {
                format!(
                    "{LAST_PLAY_PREFIX}{player} exch {} {score} {total}",
                    self.previous_word
                )
            }
            MoveType::Pass => format!("{LAST_PLAY_PREFIX}{player} pass {score} {total}"),
        })
    }

    /// The word the first (0) or second (1) blank was played in.
    #[cfg(test)]
    pub fn blank_text(&self, which: usize) -> String {
        self.blanks
            .get(which)
            .map(|blank| blank.word.clone())
            .unwrap_or_default()
    }

    #[cfg(test)]
    pub fn stats_text(&self, seat: usize) -> String {
        format!(
            "Tiles: {}\nPower: {}",
            self.tiles_played[seat], self.power_played[seat]
        )
    }

    /// The fields `file`'s format is filled in from (output_format.rs);
    /// `None` when the file has nothing to show yet: the last play before
    /// the first, a blank before it is played.
    pub fn values(
        &mut self,
        file: OutputFile,
        definitions: &Definitions,
    ) -> Result<Option<Vec<(&'static str, String)>>, Failure> {
        let plural =
            |count: i32, one: &str, many: &str| if count == 1 { one } else { many }.to_string();
        let seat_of = |file: OutputFile| match file {
            OutputFile::P2Score | OutputFile::Stats2 => 1,
            _ => 0,
        };
        Ok(Some(match file {
            OutputFile::Score => vec![
                ("p1", self.scores[0].to_string()),
                ("p2", self.scores[1].to_string()),
                ("name1", self.names[0].clone()),
                ("name2", self.names[1].clone()),
            ],
            OutputFile::P1Score | OutputFile::P2Score => {
                let seat = seat_of(file);
                vec![
                    ("score", self.scores[seat].to_string()),
                    ("name", self.names[seat].clone()),
                ]
            }
            OutputFile::Unseen | OutputFile::Count => {
                let (tiles, vowels) = self.bag.unseen();
                let consonants = tiles - vowels;
                vec![
                    ("tiles", self.bag.text()),
                    ("count", tiles.to_string()),
                    ("vowels", vowels.to_string()),
                    ("consonants", consonants.to_string()),
                    ("count_word", plural(tiles, "tile", "tiles")),
                    ("vowels_word", plural(vowels, "vowel", "vowels")),
                    (
                        "consonants_word",
                        plural(consonants, "consonant", "consonants"),
                    ),
                ]
            }
            OutputFile::LastPlay => {
                let (play, definition, gloss) = match self.previous_type {
                    MoveType::Unspecified => return Ok(None),
                    MoveType::Placement => {
                        let (position, word) =
                            (self.previous_position.clone(), self.previous_word.clone());
                        let filled = self.board.filled_in_word(&position, &word)?;
                        let plain = letters_only(&filled);
                        let definition = definitions
                            .definitions
                            .get(&plain)
                            .cloned()
                            .unwrap_or_default();
                        let symbols = definitions.symbols.get(&plain).cloned().unwrap_or_default();
                        (
                            format!("{position} {filled}{symbols}"),
                            definition.clone(),
                            format!(" | {definition}"),
                        )
                    }
                    MoveType::Exchange => (
                        format!("exch {}", self.previous_word),
                        String::new(),
                        String::new(),
                    ),
                    MoveType::Pass => ("pass".to_string(), String::new(), String::new()),
                };
                vec![
                    ("player", self.previous_player.clone()),
                    ("play", play),
                    ("score", self.previous_score.clone()),
                    ("total", self.previous_total.clone()),
                    ("definition", definition),
                    ("gloss", gloss),
                ]
            }
            OutputFile::Blank1 | OutputFile::Blank2 => {
                let which = usize::from(file == OutputFile::Blank2);
                match self.blanks.get(which) {
                    Some(blank) => vec![("word", blank.word.clone())],
                    None => return Ok(None),
                }
            }
            OutputFile::Stats1 | OutputFile::Stats2 => {
                let seat = seat_of(file);
                vec![
                    ("tiles", self.tiles_played[seat].to_string()),
                    ("power", self.power_played[seat].to_string()),
                    ("name", self.names[seat].clone()),
                ]
            }
            OutputFile::Analysis => return Ok(None),
        }))
    }

    /// `file`'s text in `format`: empty when it has nothing to show yet.
    pub fn formatted(
        &mut self,
        file: OutputFile,
        format: &str,
        definitions: &Definitions,
    ) -> Result<String, Failure> {
        Ok(self
            .values(file, definitions)?
            .map(|values| render(format, &values))
            .unwrap_or_default())
    }

    /// The tiles on the board, upper-cased, by row and column.
    pub fn board_tiles(&self) -> Vec<(usize, usize, String)> {
        let mut tiles = Vec::new();
        for (row, squares) in self.board.squares.iter().enumerate() {
            for (col, tile) in squares.iter().enumerate() {
                if !tile.is_empty() {
                    tiles.push((row, col, tile.to_uppercase()));
                }
            }
        }
        tiles
    }

    /// What WatchGCG adds to the board image's name: `_` and the last
    /// play's letters, or nothing before the first play.
    pub fn image_suffix(&mut self) -> Result<String, Failure> {
        if self.previous_type == MoveType::Unspecified {
            return Ok(String::new());
        }
        let (position, word) = (self.previous_position.clone(), self.previous_word.clone());
        Ok(format!(
            "_{}",
            letters_only(&self.board.filled_in_word(&position, &word)?)
        ))
    }

    /// How many tiles are unseen: the endgame's turn comes at 7 or fewer.
    pub fn unseen_count(&self) -> i32 {
        self.bag.unseen().0
    }
}

/// Text as Python's text mode writes it: on Windows, each `\n` as `\r\n`.
pub fn as_written(text: &str) -> String {
    if cfg!(windows) {
        text.replace('\n', "\r\n")
    } else {
        text.to_string()
    }
}

/// The lexicon a definitions file is for, as WatchGCG names it: its file
/// name without the extension and a final `defs` (`NWL23defs.csv`: NWL23).
pub fn lexicon_of_definitions(path: &str) -> String {
    let stem = std::path::Path::new(path)
        .file_stem()
        .map(|stem| stem.to_string_lossy().to_string())
        .unwrap_or_default();
    if stem.to_lowercase().ends_with("defs") {
        stem[..stem.len() - 4].to_string()
    } else {
        stem
    }
}

// --- Desktop: the files -------------------------------------------------

use crate::output_format::{render, OutputFile};
use crate::state::AnnotationSettings;
use std::path::{Path, PathBuf};

/// What an update did.
pub struct Annotated {
    /// How many tiles are unseen, as WatchGCG counts them.
    pub unseen: i32,
    /// How many files it wrote.
    pub written: usize,
}

/// The folder the outputs go in: the one set, else the app's own
/// `annotation` folder.
fn output_folder(settings: &AnnotationSettings) -> PathBuf {
    if settings.folder.trim().is_empty() {
        super::desktop::root_dir()
            .unwrap_or_default()
            .join("annotation")
    } else {
        PathBuf::from(settings.folder.trim())
    }
}

/// Where the game's GCG is written for the outputs, the board image's
/// name and autosim's `load`: `game.gcg` in the output folder.
pub fn game_path(settings: &AnnotationSettings) -> String {
    absolute_path(&output_folder(settings).join("game.gcg").to_string_lossy())
}

/// Where an output goes: its path in the output folder, or itself when
/// absolute; `None` for an empty name.
pub fn output_path(settings: &AnnotationSettings, name: &str) -> Option<PathBuf> {
    let name = name.trim();
    if name.is_empty() {
        return None;
    }
    let path = Path::new(name);
    if path.is_absolute() {
        return Some(path.to_path_buf());
    }
    Some(output_folder(settings).join(path))
}

/// The two Australian score files: the ones named, or `p1_` and `p2_`
/// before the score file's name, as WatchGCG names them.
fn australian_paths(settings: &AnnotationSettings) -> Option<(PathBuf, PathBuf)> {
    if !settings.p1_score.trim().is_empty() && !settings.p2_score.trim().is_empty() {
        return Some((
            output_path(settings, &settings.p1_score)?,
            output_path(settings, &settings.p2_score)?,
        ));
    }
    let score = output_path(settings, &settings.score)?;
    let folder = score.parent().map(Path::to_path_buf).unwrap_or_default();
    let name = score.file_name()?.to_string_lossy().to_string();
    Some((
        folder.join(format!("p1_{name}")),
        folder.join(format!("p2_{name}")),
    ))
}

/// Writes the game's GCG (`game_path`), every output WatchGCG would for
/// it, and the board image when a folder for it is set.
pub fn annotate(settings: &AnnotationSettings, gcg: &str) -> Result<Annotated, String> {
    let folder = output_folder(settings);
    std::fs::create_dir_all(&folder)
        .map_err(|error| format!("Couldn't make {}: {error}", folder.display()))?;
    let game_file = game_path(settings);
    std::fs::write(&game_file, gcg)
        .map_err(|error| format!("Couldn't write {game_file}: {error}"))?;
    let definitions = match settings.definitions.trim() {
        "" => Definitions::default(),
        path => {
            let text = std::fs::read_to_string(path)
                .map_err(|error| format!("Couldn't read {path}: {error}"))?;
            read_definitions(&text)?
        }
    };
    let mut game = Annotation::parse(gcg)?;
    let mut outputs: Vec<(Option<PathBuf>, String)> = Vec::new();
    let text = |game: &mut Annotation, file: OutputFile| {
        game.formatted(file, file.format(settings), &definitions)
    };
    if settings.australian {
        if let Some((first, second)) = australian_paths(settings) {
            outputs.push((Some(first), text(&mut game, OutputFile::P1Score)?));
            outputs.push((Some(second), text(&mut game, OutputFile::P2Score)?));
        }
    } else {
        outputs.push((
            output_path(settings, &settings.score),
            text(&mut game, OutputFile::Score)?,
        ));
    }
    for file in [
        OutputFile::Unseen,
        OutputFile::Count,
        OutputFile::LastPlay,
        OutputFile::Blank1,
        OutputFile::Blank2,
        OutputFile::Stats1,
        OutputFile::Stats2,
    ] {
        outputs.push((
            output_path(settings, file.name(settings)),
            text(&mut game, file)?,
        ));
    }
    let mut written = 0;
    for (path, text) in outputs {
        let Some(path) = path else { continue };
        std::fs::write(&path, as_written(&text))
            .map_err(|error| format!("Couldn't write {}: {error}", path.display()))?;
        written += 1;
    }
    if !settings.image_folder.trim().is_empty() {
        save_board_image(settings, &mut game)?;
        written += 1;
    }
    Ok(Annotated {
        unseen: game.unseen_count(),
        written,
    })
}

/// Writes one output, as `annotate` writes them (the analysis).
pub fn write_output(settings: &AnnotationSettings, name: &str, text: &str) -> Result<(), String> {
    let Some(path) = output_path(settings, name) else {
        return Ok(());
    };
    std::fs::write(&path, as_written(text))
        .map_err(|error| format!("Couldn't write {}: {error}", path.display()))
}

/// The picture of a tile: the one file in the folder named for it, with
/// any extension.
fn tile_picture(folder: &Path, letter: &str) -> Result<PathBuf, String> {
    let entries = std::fs::read_dir(folder)
        .map_err(|error| format!("Couldn't read {}: {error}", folder.display()))?;
    let matches: Vec<PathBuf> = entries
        .filter_map(Result::ok)
        .map(|entry| entry.path())
        .filter(|path| {
            path.file_stem()
                .is_some_and(|stem| stem.to_string_lossy() == letter)
        })
        .collect();
    match matches.as_slice() {
        [only] => Ok(only.clone()),
        [] => Err(format!(
            "No file named '{letter}' found in {}",
            folder.display()
        )),
        _ => Err(format!(
            "Several files named '{letter}' in {}",
            folder.display()
        )),
    }
}

/// The board image, as WatchGCG makes it: `board.jpg` scaled, each tile's
/// picture scaled and put at its square, saved as a JPEG beside the game's
/// GCG named for the last play (`game_WORD.jpg`).
fn save_board_image(settings: &AnnotationSettings, game: &mut Annotation) -> Result<(), String> {
    use image::imageops::FilterType;
    let folder = PathBuf::from(settings.image_folder.trim());
    let board_path = folder.join("board.jpg");
    let board = image::open(&board_path)
        .map_err(|error| format!("Couldn't open {}: {error}", board_path.display()))?
        .to_rgb8();
    let scaled = |width: u32, scale: f64| ((f64::from(width) * scale) as u32).max(1);
    let mut board = image::imageops::resize(
        &board,
        scaled(board.width(), settings.board_scale),
        scaled(board.height(), settings.board_scale),
        FilterType::Lanczos3,
    );
    let mut pictures: HashMap<String, image::RgbImage> = HashMap::new();
    for (row, col, letter) in game.board_tiles() {
        if !pictures.contains_key(&letter) {
            let path = tile_picture(&folder, &letter)?;
            let tile = image::open(&path)
                .map_err(|error| format!("Couldn't open {}: {error}", path.display()))?
                .to_rgb8();
            let tile = image::imageops::resize(
                &tile,
                scaled(tile.width(), settings.tile_scale),
                scaled(tile.height(), settings.tile_scale),
                FilterType::Lanczos3,
            );
            pictures.insert(letter.clone(), tile);
        }
        let x = settings.tile_start_x + col as i64 * settings.tile_spacing;
        let y = settings.tile_start_y + row as i64 * settings.tile_spacing;
        image::imageops::replace(&mut board, &pictures[&letter], x, y);
    }
    let game_file = game_path(settings);
    let stem = Path::new(&game_file).with_extension("");
    let name = format!("{}{}.jpg", stem.display(), game.image_suffix()?);
    let file =
        std::fs::File::create(&name).map_err(|error| format!("Couldn't write {name}: {error}"))?;
    let mut writer = std::io::BufWriter::new(file);
    image::codecs::jpeg::JpegEncoder::new_with_quality(&mut writer, 75)
        .encode_image(&board)
        .map_err(|error| format!("Couldn't write {name}: {error}"))
}

/// Asks for a file (with one of `extensions`, when there are any) or a
/// folder; `None` when cancelled.
pub async fn pick_path(folder: bool, extensions: &[&str]) -> Option<String> {
    let mut chooser = rfd::AsyncFileDialog::new();
    if !extensions.is_empty() {
        chooser = chooser.add_filter(extensions[0].to_uppercase(), extensions);
    }
    let handle = if folder {
        chooser.pick_folder().await
    } else {
        chooser.pick_file().await
    }?;
    Some(handle.path().to_string_lossy().to_string())
}

/// A path made absolute, for the engine's `load`.
pub fn absolute_path(path: &str) -> String {
    std::path::absolute(path.trim())
        .map(|path| path.to_string_lossy().to_string())
        .unwrap_or_else(|_| path.trim().to_string())
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Every output for each case of `testdata/annotate/golden.json`,
    /// which `testdata/annotate/make_golden.py` wrote with WatchGCG's own
    /// `Game` and `read_definitions`.
    #[test]
    fn outputs_match_watch_gcg() {
        let golden: serde_json::Value =
            serde_json::from_str(include_str!("../../testdata/annotate/golden.json")).unwrap();
        let definitions =
            read_definitions(include_str!("../../testdata/annotate/defs.csv")).unwrap();
        let cases = golden.as_array().unwrap();
        assert!(cases.len() > 10);
        for case in cases {
            let name = case["name"].as_str().unwrap();
            let gcg = case["gcg"].as_str().unwrap();
            let parsed = Annotation::parse(gcg);
            if case["error"].as_bool() == Some(true) {
                let failed = match parsed {
                    Err(_) => true,
                    Ok(mut game) => game.last_play_text(&definitions).is_err(),
                };
                assert!(failed, "{name}: WatchGCG fails on it");
                continue;
            }
            let mut game = parsed.unwrap_or_else(|error| panic!("{name}: {error}"));
            let expect = |field: &str| case[field].as_str().unwrap().to_string();
            assert_eq!(game.scores_text(), expect("score"), "{name}: score");
            assert_eq!(game.score_text(0), expect("p1score"), "{name}: p1score");
            assert_eq!(game.score_text(1), expect("p2score"), "{name}: p2score");
            assert_eq!(game.unseen_text(), expect("unseen"), "{name}: unseen");
            assert_eq!(game.count_text(), expect("count"), "{name}: count");
            assert_eq!(
                game.last_play_text(&definitions).unwrap(),
                expect("lp"),
                "{name}: lp"
            );
            assert_eq!(game.blank_text(0), expect("blank1"), "{name}: blank1");
            assert_eq!(game.blank_text(1), expect("blank2"), "{name}: blank2");
            assert_eq!(game.stats_text(0), expect("stats1"), "{name}: stats1");
            assert_eq!(game.stats_text(1), expect("stats2"), "{name}: stats2");
            // Each file in its default format writes the same.
            let settings = AnnotationSettings::default();
            for (file, field) in [
                (OutputFile::Score, "score"),
                (OutputFile::P1Score, "p1score"),
                (OutputFile::P2Score, "p2score"),
                (OutputFile::Unseen, "unseen"),
                (OutputFile::Count, "count"),
                (OutputFile::LastPlay, "lp"),
                (OutputFile::Blank1, "blank1"),
                (OutputFile::Blank2, "blank2"),
                (OutputFile::Stats1, "stats1"),
                (OutputFile::Stats2, "stats2"),
            ] {
                assert_eq!(
                    game.formatted(file, file.format(&settings), &definitions)
                        .unwrap(),
                    expect(field),
                    "{name}: {field} in its default format"
                );
            }
            assert_eq!(
                game.image_suffix().unwrap(),
                expect("image"),
                "{name}: image"
            );
        }
    }

    #[test]
    fn an_update_writes_watch_gcgs_files() {
        let folder = std::env::temp_dir().join(format!("magpie-annotate-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        let gcg = "#player1 a a\n#player2 b b\n>a: QIZ 8H QI +22 22\n";
        let mut settings = AnnotationSettings {
            folder: folder.to_string_lossy().to_string(),
            blank2: String::new(),
            ..AnnotationSettings::default()
        };
        let annotated = annotate(&settings, gcg).unwrap();
        assert_eq!(annotated.written, 7);
        // The game's GCG goes beside the outputs.
        assert_eq!(
            std::fs::read_to_string(folder.join("game.gcg")).unwrap(),
            gcg
        );
        assert_eq!(annotated.unseen, 98);
        let read = |name: &str| std::fs::read_to_string(folder.join(name)).unwrap();
        assert_eq!(read("score.txt"), "022 - 000");
        assert_eq!(read("lastplay.txt"), "     LAST PLAY: a 8H QI +22 22 | ");
        assert!(!folder.join("blank2.txt").exists());
        settings.australian = true;
        annotate(&settings, gcg).unwrap();
        assert_eq!(read("p1_score.txt"), " 22");
        assert_eq!(read("p2_score.txt"), "  0");
        OutputFile::P1Score.set_format(&mut settings, "{name}: {score}");
        OutputFile::LastPlay.set_format(&mut settings, "{play} ({score})");
        annotate(&settings, gcg).unwrap();
        assert_eq!(read("p1_score.txt"), "a: 22");
        assert_eq!(read("lastplay.txt"), "8H QI (+22)");
        std::fs::remove_dir_all(&folder).unwrap();
    }

    #[test]
    fn the_board_image_is_named_for_the_last_play() {
        let folder =
            std::env::temp_dir().join(format!("magpie-annotate-image-{}", std::process::id()));
        let pictures = folder.join("img");
        std::fs::create_dir_all(&pictures).unwrap();
        image::RgbImage::from_pixel(200, 200, image::Rgb([200, 180, 140]))
            .save(pictures.join("board.jpg"))
            .unwrap();
        for letter in ["Q", "I"] {
            image::RgbImage::from_pixel(20, 20, image::Rgb([20, 20, 20]))
                .save(pictures.join(format!("{letter}.png")))
                .unwrap();
        }
        let gcg = "#player1 a a\n#player2 b b\n>a: QIZ 8H QI +22 22\n";
        let settings = AnnotationSettings {
            folder: folder.to_string_lossy().to_string(),
            image_folder: pictures.to_string_lossy().to_string(),
            tile_start_x: 5,
            tile_start_y: 5,
            tile_spacing: 12,
            board_scale: 0.5,
            ..AnnotationSettings::default()
        };
        annotate(&settings, gcg).unwrap();
        let saved = image::open(folder.join("game_QI.jpg")).unwrap();
        assert_eq!((saved.width(), saved.height()), (100, 100));
        std::fs::remove_dir_all(&folder).unwrap();
    }

    #[test]
    fn a_definitions_file_names_its_lexicon() {
        assert_eq!(lexicon_of_definitions("/x/NWL23defs.csv"), "NWL23");
        assert_eq!(lexicon_of_definitions("CSW24DEFS.csv"), "CSW24");
        assert_eq!(lexicon_of_definitions("words.csv"), "words");
    }
}
