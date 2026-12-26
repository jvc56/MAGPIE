//! Annotation mode's text outputs, as WatchGCG (`watch_gcg.py`) writes
//! them, byte for byte, so the OBS scenes made for it keep working. It
//! reads the GCG's text itself, line by line with WatchGCG's patterns,
//! rather than the GUI's game, so that its quirks carry over:
//! - the unseen tiles start from a fixed English bag;
//! - each `#rack` line's tiles are taken out of the unseen tiles;
//! - a `--` line takes the previous play's tiles off the board and puts
//!   them back in the bag.
//!
//! Where WatchGCG fails the whole update (a name it doesn't know, a square
//! off the board, a letter not in the bag), this leaves out only what
//! can't be read: the tile off the board, the letter, the player's counts.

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
#[cfg(test)]
static LEX_SUFFIX: LazyLock<Regex> = LazyLock::new(|| pattern(r"[+#x$]+$"));

/// Whether a tile counts as a power tile: its upper case is one of them.
fn is_power(tile: char) -> bool {
    let upper: String = tile.to_uppercase().collect();
    upper.chars().count() == 1 && POWER_TILES.contains(upper.as_str())
}

/// A Python list index: negative counts from the end; `None` outside it.
fn py_index(index: i64, len: usize) -> Option<usize> {
    let resolved = if index < 0 { index + len as i64 } else { index };
    (0..len as i64)
        .contains(&resolved)
        .then_some(resolved as usize)
}

/// Python's `int()` of a run of digits.
fn py_int(text: &str) -> Option<i64> {
    let digits = text.trim();
    if digits.is_empty() || !digits.chars().all(|c| c.is_ascii_digit()) {
        return None;
    }
    digits.parse().ok()
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum MoveType {
    Unspecified,
    Placement,
    Exchange,
    Pass,
}

/// Where a position's first square is, and whether it runs across;
/// `None` for a position that can't be read.
fn square_of(position: &str) -> Option<(i64, i64, bool)> {
    let chars: Vec<char> = position.chars().collect();
    let first = *chars.first()?;
    if first.is_ascii_digit() {
        let second = *chars.get(1)?;
        let row_end = if second.is_ascii_digit() { 2 } else { 1 };
        let row = py_int(&chars[..row_end].iter().collect::<String>())? - 1;
        let rest = &chars[row_end..];
        if rest.len() != 1 {
            return None;
        }
        Some((row, i64::from(u32::from(rest[0])) - i64::from(b'A'), true))
    } else {
        let col = i64::from(u32::from(first)) - i64::from(b'A');
        let row = py_int(&chars[1..].iter().collect::<String>())? - 1;
        Some((row, col, false))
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

    /// The square, or `None` off the board.
    fn square(&mut self, row: i64, col: i64) -> Option<&mut String> {
        let row = py_index(row, BOARD_SIZE)?;
        let col = py_index(col, BOARD_SIZE)?;
        Some(&mut self.squares[row][col])
    }

    /// Puts the word's tiles on the board, or takes them off; a tile off
    /// the board is left out.
    fn set_tiles(&mut self, position: &str, word: &str, place: bool) {
        let Some((row, col, across)) = square_of(position) else {
            return;
        };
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
            if let Some(square) = self.square(at_row, at_col) {
                *square = if place {
                    tile.to_string()
                } else {
                    String::new()
                };
            }
        }
    }

    /// The word as played, the tiles played through in parentheses.
    fn filled_in_word(&mut self, position: &str, word: &str) -> String {
        let Some((mut row, mut col, across)) = square_of(position) else {
            return word.to_string();
        };
        let tiles: Vec<char> = word.chars().collect();
        let mut filled = String::new();
        for (index, &tile) in tiles.iter().enumerate() {
            let shown = if tile == '.' {
                let through = self.square(row, col).cloned().unwrap_or_default();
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
        filled
    }
}

struct Bag {
    counts: Vec<(char, i32)>,
}

impl Bag {
    /// The count of a tile, or `None` for a letter not in the bag.
    fn count(&mut self, tile: char) -> Option<&mut i32> {
        let key = if tile.is_lowercase() { '?' } else { tile };
        self.counts
            .iter_mut()
            .find(|(letter, _)| *letter == key)
            .map(|(_, count)| count)
    }

    /// Takes the word's tiles out of the bag (-1) or puts them back (1),
    /// leaving out letters not in it.
    fn change(&mut self, word: &str, step: i32) {
        for tile in word.chars().filter(|tile| *tile != '.') {
            if let Some(count) = self.count(tile) {
                *count += step;
            }
        }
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
    /// How the last play's coordinate is written (notation.rs): standard,
    /// as WatchGCG writes it, unless the game shows French coordinates.
    pub notation: crate::notation::Notation,
}

/// Each word's definition, and the lexicon symbols written after it: the
/// game's lexicon's definitions (definitions.rs), which have none.
#[derive(Default)]
pub struct Definitions {
    definitions: std::rc::Rc<HashMap<String, String>>,
    symbols: HashMap<String, String>,
}

impl Definitions {
    /// A lexicon's definitions, by upper-case word.
    pub fn of(definitions: std::rc::Rc<HashMap<String, String>>) -> Definitions {
        Definitions {
            definitions,
            symbols: HashMap::new(),
        }
    }
}

/// Reads a definitions CSV of `WORD[symbols],"definition"` lines, as
/// WatchGCG reads it: a line without a comma fails it.
#[cfg(test)]
pub fn read_definitions(text: &str) -> Result<Definitions, String> {
    let mut words = HashMap::new();
    let mut symbols_of = HashMap::new();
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
        words.insert(key.clone(), definition);
        symbols_of.insert(key, symbols);
    }
    Ok(Definitions {
        definitions: std::rc::Rc::new(words),
        symbols: symbols_of,
    })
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
    /// Reads a GCG's text as WatchGCG does, leaving out what it would fail
    /// on.
    pub fn parse(gcg: &str) -> Annotation {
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
            notation: crate::notation::Notation::Standard,
        };
        for line in py_lines(gcg) {
            game.read_line(&line);
        }
        game
    }

    /// The seat of a player, by the name in the GCG; WatchGCG writes a
    /// name's `_` as a space, so either finds it. `None` for a stranger.
    fn index_of(&self, name: &str) -> Option<usize> {
        self.indexes
            .get(name)
            .or_else(|| self.indexes.get(&name.replace(' ', "_")))
            .copied()
    }

    fn read_line(&mut self, line: &str) {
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
            if let (Some(seat), Some(score)) = (self.index_of(found[1].trim()), py_int(&found[2])) {
                self.scores[seat] = score;
            }
        }
        if let Some(found) = PLACEMENT.captures(line) {
            self.previous_player = found[1].trim().to_string();
            self.previous_position = found[2].trim().to_string();
            self.previous_word = found[3].trim().to_string();
            self.previous_score = found[4].trim().to_string();
            self.previous_total = found[5].trim().to_string();
            self.previous_type = MoveType::Placement;
            self.place_tiles();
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
            self.unplace_tiles();
        }
        if let Some(found) = RACK.captures(line) {
            self.bag.change(found[1].trim(), -1);
        }
        self.previous_player = self.previous_player.replace('_', " ");
    }

    /// A player's tile counts, one tile played (1) or taken back (-1).
    fn count_tile(&mut self, seat: Option<usize>, tile: char, step: i64) {
        let Some(seat) = seat else { return };
        self.tiles_played[seat] += step;
        if tile.is_lowercase() || is_power(tile) {
            self.power_played[seat] += step;
        }
    }

    fn place_tiles(&mut self) {
        let (position, word) = (self.previous_position.clone(), self.previous_word.clone());
        self.board.set_tiles(&position, &word, true);
        self.bag.change(&word, -1);
        let seat = self.index_of(&self.previous_player);
        for tile in word.chars().filter(|tile| *tile != '.') {
            self.count_tile(seat, tile, 1);
            if tile.is_lowercase() {
                let word = self.board.filled_in_word(&position, &word);
                self.blanks.push(Blank { word });
            }
        }
    }

    fn unplace_tiles(&mut self) {
        let seat = self.index_of(&self.previous_player);
        let (position, word) = (self.previous_position.clone(), self.previous_word.clone());
        for tile in word.chars().filter(|tile| *tile != '.') {
            self.count_tile(seat, tile, -1);
            if tile.is_lowercase() {
                self.blanks.pop();
            }
        }
        self.board.set_tiles(&position, &word, false);
        self.bag.change(&word, 1);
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
    pub fn last_play_text(&mut self, definitions: &Definitions) -> String {
        let (player, score, total) = (
            self.previous_player.clone(),
            self.previous_score.clone(),
            self.previous_total.clone(),
        );
        match self.previous_type {
            MoveType::Unspecified => String::new(),
            MoveType::Placement => {
                let (position, word) = (self.previous_position.clone(), self.previous_word.clone());
                let filled = self.board.filled_in_word(&position, &word);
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
        }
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
    ) -> Option<Vec<(&'static str, String)>> {
        let seat_of = |file: OutputFile| match file {
            OutputFile::P2Score | OutputFile::Stats2 => 1,
            _ => 0,
        };
        Some(match file {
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
                    // i18n: the unseen count file's word for its count of tiles, written after the count ("12 tiles").
                    ("count_word", trn!("tile", "tiles", tiles)),
                    // i18n: the unseen count file's word for its count of vowels, written after the count ("5 vowels").
                    ("vowels_word", trn!("vowel", "vowels", vowels)),
                    (
                        "consonants_word",
                        // i18n: the unseen count file's word for its count of consonants, written after the count ("7 consonants").
                        trn!("consonant", "consonants", consonants),
                    ),
                ]
            }
            OutputFile::LastPlay => {
                let (play, definition, gloss) = match self.previous_type {
                    MoveType::Unspecified => return None,
                    MoveType::Placement => {
                        let (position, word) =
                            (self.previous_position.clone(), self.previous_word.clone());
                        let filled = self.board.filled_in_word(&position, &word);
                        let plain = letters_only(&filled);
                        let definition = definitions
                            .definitions
                            .get(&plain)
                            .cloned()
                            .unwrap_or_default();
                        let symbols = definitions.symbols.get(&plain).cloned().unwrap_or_default();
                        (
                            format!("{} {filled}{symbols}", self.notation.coordinate(&position)),
                            definition.clone(),
                            format!(" | {definition}"),
                        )
                    }
                    MoveType::Exchange => (
                        self.notation
                            .move_text(&format!("exch {}", self.previous_word)),
                        String::new(),
                        String::new(),
                    ),
                    MoveType::Pass => (
                        trc!("noun", "pass").to_string(),
                        String::new(),
                        String::new(),
                    ),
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
                vec![("word", self.blanks.get(which)?.word.clone())]
            }
            OutputFile::Stats1 | OutputFile::Stats2 => {
                let seat = seat_of(file);
                vec![
                    ("tiles", self.tiles_played[seat].to_string()),
                    ("power", self.power_played[seat].to_string()),
                    ("name", self.names[seat].clone()),
                ]
            }
            OutputFile::Analysis => return None,
        })
    }

    /// `file`'s text in `format`: empty when it has nothing to show yet.
    pub fn formatted(
        &mut self,
        file: OutputFile,
        format: &str,
        definitions: &Definitions,
    ) -> String {
        self.values(file, definitions)
            .map(|values| render(format, &values))
            .unwrap_or_default()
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

// --- Desktop: the files -------------------------------------------------

use crate::output_format::{render, OutputFile};
use crate::state::AnnotationSettings;
use std::path::{Path, PathBuf};

/// What an update did.
pub struct Annotated {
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

/// Writes every output WatchGCG would for the game's GCG, and the picture
/// of the board when there is one and a file for it.
/// The last play's definition comes from `definitions`, and its coordinate
/// is written in `notation`.
pub fn annotate(
    settings: &AnnotationSettings,
    gcg: &str,
    definitions: &Definitions,
    picture: Option<&super::BoardPicture>,
    notation: crate::notation::Notation,
) -> Result<Annotated, String> {
    let folder = output_folder(settings);
    std::fs::create_dir_all(&folder).map_err(|error| {
        tr!(
            "Couldn't make {folder}: {error}",
            folder = folder.display(),
            error
        )
    })?;
    let mut game = Annotation::parse(gcg);
    game.notation = notation;
    let mut outputs: Vec<(Option<PathBuf>, String)> = Vec::new();
    let text = |game: &mut Annotation, file: OutputFile| {
        game.formatted(file, file.format(settings), definitions)
    };
    if settings.australian {
        if let Some((first, second)) = australian_paths(settings) {
            outputs.push((Some(first), text(&mut game, OutputFile::P1Score)));
            outputs.push((Some(second), text(&mut game, OutputFile::P2Score)));
        }
    } else {
        outputs.push((
            output_path(settings, &settings.score),
            text(&mut game, OutputFile::Score),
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
            text(&mut game, file),
        ));
    }
    let mut written = 0;
    for (path, text) in outputs {
        let Some(path) = path else { continue };
        std::fs::write(&path, as_written(&text)).map_err(|error| {
            tr!(
                "Couldn't write {file}: {error}",
                file = path.display(),
                error
            )
        })?;
        written += 1;
    }
    if let (Some(picture), Some(path)) = (picture, output_path(settings, &settings.image)) {
        super::board_image::save_board_image(picture, settings.image_size, &path)?;
        written += 1;
    }
    Ok(Annotated { written })
}

/// Writes one output, as `annotate` writes them (the analysis).
pub fn write_output(settings: &AnnotationSettings, name: &str, text: &str) -> Result<(), String> {
    let Some(path) = output_path(settings, name) else {
        return Ok(());
    };
    std::fs::write(&path, as_written(text)).map_err(|error| {
        tr!(
            "Couldn't write {file}: {error}",
            file = path.display(),
            error
        )
    })
}

/// Saves the results image, `picture`, or with nothing to show a blank
/// one, where the settings name it; nothing without a name.
pub fn write_results(
    settings: &AnnotationSettings,
    picture: Option<&super::ResultsPicture>,
) -> Result<(), String> {
    let Some(path) = output_path(settings, &settings.results_image) else {
        return Ok(());
    };
    super::results_image::save_results_image(picture, settings.results_width, &path)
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

/// A text file's contents, as a picked file is read.
pub fn read_file(path: &str) -> Result<String, String> {
    std::fs::read_to_string(path)
        .map_err(|error| tr!("Couldn't read {file}: {error}", file = path, error))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Every output for each case of `testdata/annotate/golden.json`,
    /// which `testdata/annotate/make_golden.py` wrote with WatchGCG's own
    /// `Game` and `read_definitions`. Those files are kept out of the
    /// repository, so the test is skipped where they are missing.
    #[test]
    fn outputs_match_watch_gcg() {
        let directory = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("testdata/annotate");
        let (Ok(golden), Ok(definitions)) = (
            std::fs::read_to_string(directory.join("golden.json")),
            std::fs::read_to_string(directory.join("defs.csv")),
        ) else {
            eprintln!("skipped: {} is missing", directory.display());
            return;
        };
        let golden: serde_json::Value = serde_json::from_str(&golden).unwrap();
        let definitions = read_definitions(&definitions).unwrap();
        let cases = golden.as_array().unwrap();
        assert!(cases.len() > 10);
        for case in cases {
            let name = case["name"].as_str().unwrap();
            let gcg = case["gcg"].as_str().unwrap();
            let mut game = Annotation::parse(gcg);
            if case["error"].as_bool() == Some(true) {
                // WatchGCG fails on it; this writes what it can read.
                game.last_play_text(&definitions);
                continue;
            }
            let expect = |field: &str| case[field].as_str().unwrap().to_string();
            assert_eq!(game.scores_text(), expect("score"), "{name}: score");
            assert_eq!(game.score_text(0), expect("p1score"), "{name}: p1score");
            assert_eq!(game.score_text(1), expect("p2score"), "{name}: p2score");
            assert_eq!(game.unseen_text(), expect("unseen"), "{name}: unseen");
            assert_eq!(game.count_text(), expect("count"), "{name}: count");
            assert_eq!(
                game.last_play_text(&definitions),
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
                    game.formatted(file, file.format(&settings), &definitions),
                    expect(field),
                    "{name}: {field} in its default format"
                );
            }
        }
    }

    /// What WatchGCG fails on leaves out only what can't be read.
    #[test]
    fn what_watch_gcg_fails_on_is_left_out() {
        // A name with `_`, its play challenged off: the tiles go back.
        let game = Annotation::parse(
            "#player1 Ann_Lee Ann\n#player2 Bob Bob\n>Ann_Lee: AEINRST 8D RETAINS +66 66\n>Ann_Lee: AEINRST -- -66 0\n",
        );
        assert_eq!(game.stats_text(0), "Tiles: 0\nPower: 0");
        assert_eq!(game.scores_text(), "000 - 000");
        assert!(game.unseen_text().starts_with("AAAAAAAAA "));
        // A tile off the board, and a player not in the game.
        let mut game = Annotation::parse(
            "#player1 a a\n#player2 b b\n>a: ABC 8N ABC +9 9\n>c: DEF 9H DEF +9 9\n",
        );
        assert_eq!(game.scores_text(), "009 - 000");
        assert_eq!(game.stats_text(0), "Tiles: 3\nPower: 0");
        assert!(game
            .last_play_text(&Definitions::default())
            .contains("9H DEF"));
    }

    #[test]
    fn an_update_writes_watch_gcgs_files() {
        use crate::notation::Notation::{French, Standard};
        let folder = std::env::temp_dir().join(format!("magpie-annotate-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        let gcg = "#player1 a a\n#player2 b b\n>a: QIZ 8H QI +22 22\n";
        let mut settings = AnnotationSettings {
            folder: folder.to_string_lossy().to_string(),
            blank2: String::new(),
            ..AnnotationSettings::default()
        };
        let annotated = annotate(&settings, gcg, &Definitions::default(), None, Standard).unwrap();
        assert_eq!(annotated.written, 7);
        // The game itself is saved where the app saves it, not here.
        assert!(!folder.join("game.gcg").exists());
        let read = |name: &str| std::fs::read_to_string(folder.join(name)).unwrap();
        assert_eq!(read("score.txt"), "022 - 000");
        assert_eq!(read("lastplay.txt"), "     LAST PLAY: a 8H QI +22 22 | ");
        assert!(!folder.join("blank2.txt").exists());
        settings.australian = true;
        annotate(&settings, gcg, &Definitions::default(), None, Standard).unwrap();
        assert_eq!(read("p1_score.txt"), " 22");
        assert_eq!(read("p2_score.txt"), "  0");
        OutputFile::P1Score.set_format(&mut settings, "{name}: {score}");
        OutputFile::LastPlay.set_format(&mut settings, "{play} ({score})");
        annotate(&settings, gcg, &Definitions::default(), None, Standard).unwrap();
        assert_eq!(read("p1_score.txt"), "a: 22");
        assert_eq!(read("lastplay.txt"), "8H QI (+22)");
        // In French coordinates, the row's letter first.
        annotate(&settings, gcg, &Definitions::default(), None, French).unwrap();
        assert_eq!(read("lastplay.txt"), "H8 QI (+22)");
        // With a picture of the board, it is saved too, in the folder.
        let picture = super::super::BoardPicture {
            position: magpie_client::types::Position::from_cgp(
                "15/15/15/15/15/15/15/7QI6/15/15/15/15/15/15/15 / 22/0 0",
                1,
                None,
            )
            .unwrap(),
            layout: magpie_client::types::BoardLayout::standard(),
            last: vec![(7, 7), (7, 8)],
            distribution: None,
            look: crate::appearance::BoardLook::default(),
        };
        settings.image_size = 200;
        let annotated = annotate(
            &settings,
            gcg,
            &Definitions::default(),
            Some(&picture),
            Standard,
        )
        .unwrap();
        assert_eq!(annotated.written, 9);
        assert_eq!(image::open(folder.join("board.png")).unwrap().width(), 200);
        std::fs::remove_dir_all(&folder).unwrap();
    }
}
