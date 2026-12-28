//! Board coordinates as the user reads and types them (Settings ▸
//! Appearance ▸ Coordinates).
//!
//! The app works in the standard notation, GCG's: rows numbered 1 to 15
//! from the top and columns lettered A to O, a play across written row
//! first (`8D`) and one down column first (`D8`). French players (FISF,
//! Best Word Club, Elbbarcs) letter the rows and number the columns, in
//! the same order: across row first (`H4`), down column first (`4H`). The
//! one turns into the other by writing each number as its letter and each
//! letter as its number, in place: `8D` is `H4`, `D8` is `4H`.
//!
//! `8H` is a square in either, a different one, so text is converted once,
//! where it is shown, and what is typed is read in the notation shown.
//! GCG and CGP text, the engine's commands and results, share links,
//! saved settings and analyses, and file names stay standard.

use crate::i18n::{language, translate_in, Language};
use serde::{Deserialize, Serialize};

/// The Coordinates setting: a notation, or the one the game's word list
/// goes with (`french_style`).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum CoordinateStyle {
    #[default]
    Automatic,
    Standard,
    French,
}

impl CoordinateStyle {
    pub const ALL: [CoordinateStyle; 3] = [
        CoordinateStyle::Automatic,
        CoordinateStyle::Standard,
        CoordinateStyle::French,
    ];

    /// The setting's value.
    pub fn attribute(self) -> &'static str {
        match self {
            CoordinateStyle::Automatic => "automatic",
            CoordinateStyle::Standard => "standard",
            CoordinateStyle::French => "french",
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            // i18n: Board coordinates as the game's word list's players write them.
            CoordinateStyle::Automatic => tr!("Automatic (by the game's word list)"),
            // i18n: Keep "8D" and "D8" as they are: rows numbered, columns lettered.
            CoordinateStyle::Standard => tr!("Standard (8D across, D8 down)"),
            // i18n: Keep "H4" and "4H" as they are: rows lettered, columns numbered.
            CoordinateStyle::French => tr!("French (H4 across, 4H down)"),
        }
    }

    /// The notation a game in a lexicon of letter distribution
    /// `distribution` (`"english"`, `"french"`…) shows; `None` for a
    /// lexicon whose distribution isn't known, shown standard.
    pub fn notation(self, distribution: Option<&str>) -> Notation {
        match self {
            CoordinateStyle::Standard => Notation::Standard,
            CoordinateStyle::French => Notation::French,
            CoordinateStyle::Automatic if distribution.is_some_and(french_style) => {
                Notation::French
            }
            CoordinateStyle::Automatic => Notation::Standard,
        }
    }
}

/// Whether games in a word list of letter distribution `distribution` show
/// French coordinates when the setting is Automatic: the French lists
/// (FRA20 and on). Polish (OSPS) may join them once native speakers
/// confirm Polish players write coordinates so.
pub fn french_style(distribution: &str) -> bool {
    distribution.split('_').next() == Some("french")
}

/// How coordinates are shown and typed.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Notation {
    /// Rows numbered, columns lettered: `8D` across, `D8` down.
    #[default]
    Standard,
    /// Rows lettered, columns numbered: `H4` across, `4H` down.
    French,
}

impl Notation {
    /// A standard coordinate (`8D`, `D8`, or a ucgi's `8d`) as shown;
    /// anything that isn't one is left as it is.
    pub fn coordinate(self, standard: &str) -> String {
        match self {
            Notation::Standard => standard.to_string(),
            Notation::French => swapped(standard).unwrap_or_else(|| standard.to_string()),
        }
    }

    /// A move written with a standard coordinate first (`8D QI(N)`,
    /// `H8 ZO 32`, a ucgi's `8d.QI`) as shown, or an exchange or a pass
    /// (`exch AEI`, `(exch AEI)`, `pass`) in the language spoken. Anything
    /// else (`-ABC`, `(challenge)`) is left as it is.
    pub fn move_text(self, standard: &str) -> String {
        self.move_text_in(language(), standard)
    }

    fn move_text_in(self, language: Language, standard: &str) -> String {
        spoken_move(language, standard).unwrap_or_else(|| self.swap_first(standard))
    }

    /// `text` with the coordinate it starts with, if any, swapped between
    /// the standard notation and this one.
    fn swap_first(self, text: &str) -> String {
        match self {
            Notation::Standard => text.to_string(),
            Notation::French => first_coordinate_swapped(text),
        }
    }

    /// A move, or a square alone, typed in this notation (`H4 WORD`,
    /// `H4`), in the standard one (`8D WORD`, `8D`), for the parsing that
    /// reads moves and squares; an exchange or a pass in any language the
    /// app speaks, as move_text writes them, is `ex AEI` or `pass`.
    pub fn read_move(self, typed: &str) -> String {
        read_spoken_move(typed).unwrap_or_else(|| self.read_square(typed))
    }

    /// Text that may start with a square typed in this notation, with the
    /// square in the standard one, and its words as they are: the move
    /// filter's, where a word is one to look for.
    pub fn read_square(self, typed: &str) -> String {
        // Swapping is its own inverse.
        self.swap_first(typed)
    }

    /// Text typed or shown in this notation, the same move in `to`.
    pub fn rewritten_in(self, to: Notation, text: &str) -> String {
        to.move_text(&self.read_move(text))
    }

    /// Whether the board's rows are labeled with letters (and its columns
    /// with numbers): French, or Standard with `letter_rows` (Settings ▸
    /// Appearance ▸ Label rows with letters).
    pub fn letter_rows(self, letter_rows: bool) -> bool {
        self == Notation::French || letter_rows
    }
}

/// A coordinate with each number written as its letter and each letter as
/// its number, in place, the letter's case kept: `8D` is `H4`, `D8` is
/// `4H`, `8d` is `h4`. `None` for anything else.
fn swapped(token: &str) -> Option<String> {
    let digits_first = token.starts_with(|c: char| c.is_ascii_digit());
    let split = if digits_first {
        token.find(|c: char| !c.is_ascii_digit())?
    } else {
        token.find(|c: char| c.is_ascii_digit())?
    };
    let (first, second) = token.split_at(split);
    let (digits, letter) = if digits_first {
        (first, second)
    } else {
        (second, first)
    };
    let mut letters = letter.chars();
    let letter = letters.next().filter(char::is_ascii_alphabetic)?;
    if letters.next().is_some() || digits.is_empty() || digits.starts_with('0') {
        return None;
    }
    if !digits.chars().all(|c| c.is_ascii_digit()) || digits.len() > 2 {
        return None;
    }
    let number: u8 = digits.parse().ok()?;
    if !(1..=26).contains(&number) {
        return None;
    }
    let base = if letter.is_ascii_lowercase() {
        b'a'
    } else {
        b'A'
    };
    let as_letter = char::from(base + number - 1);
    let as_number = (letter.to_ascii_uppercase() as u8 - b'A' + 1).to_string();
    Some(if digits_first {
        format!("{as_letter}{as_number}")
    } else {
        format!("{as_number}{as_letter}")
    })
}

/// `text` with its first word's coordinate swapped (`swapped`), the rest
/// as it is: the word itself, or a ucgi's part before its dot (`8d.QI`).
fn first_coordinate_swapped(text: &str) -> String {
    let start = text.len() - text.trim_start().len();
    let rest = &text[start..];
    let word_end = rest.find(char::is_whitespace).unwrap_or(rest.len());
    let word = &rest[..word_end];
    let coordinate_end = word.find('.').unwrap_or(word.len());
    match swapped(&word[..coordinate_end]) {
        Some(coordinate) => format!("{}{coordinate}{}", &text[..start], &rest[coordinate_end..]),
        None => text.to_string(),
    }
}

/// The word an exchange starts with, before its tiles or their count.
fn exchange_word(language: Language) -> &'static str {
    // i18n: an exchange in a list of moves and as typed in the move box, before the tiles or how many: "exch AEI", "exch 3". One word, without spaces; short, as it's in a narrow column.
    const WORD: &str = n!("exch");
    translate_in(language, None, WORD)
}

fn pass_word(language: Language) -> &'static str {
    translate_in(language, Some("noun"), "pass")
}

/// An exchange or a pass as the engine writes it (`exch AEI`, `ex AEI`,
/// `(exch 3)`, `pass`, `(Pass)`) in `language`; `None` for anything else.
fn spoken_move(language: Language, text: &str) -> Option<String> {
    if language == Language::English {
        return None;
    }
    let (open, inside) = match text.strip_prefix('(') {
        Some(inside) => ("(", inside),
        None => ("", text),
    };
    match inside {
        "pass" => return Some(format!("{open}{}", pass_word(language))),
        "Pass)" => return Some(format!("{open}{})", pass_word(language))),
        _ => {}
    }
    let tiles = inside
        .strip_prefix("exch ")
        .or_else(|| inside.strip_prefix("ex "))?;
    Some(format!("{open}{} {tiles}", exchange_word(language)))
}

/// Other words an exchange may be typed with, as "exchange" is in English:
/// each language's in full, and the French one without its accent.
const EXCHANGE_WORDS: [&str; 6] = ["ech", "échange", "change", "tausch", "canvi", "wymiana"];

/// An exchange or a pass typed as spoken_move writes it in any of the
/// languages (the one spoken may have changed since the box was filled),
/// as the engine reads it; `None` for anything else.
fn read_spoken_move(typed: &str) -> Option<String> {
    let mut words = typed.split_whitespace();
    let (first, tiles) = (words.next()?.to_lowercase(), words.next());
    if words.next().is_some() {
        return None;
    }
    let is = |word: fn(Language) -> &'static str| {
        Language::ALL
            .into_iter()
            .filter(|language| *language != Language::English)
            .any(|language| word(language).to_lowercase() == first)
    };
    match tiles {
        Some(tiles) => (is(exchange_word) || EXCHANGE_WORDS.contains(&first.as_str()))
            .then(|| format!("ex {tiles}")),
        None => is(pass_word).then(|| "pass".to_string()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn exchanges_and_passes_are_in_the_language_spoken_and_read_back() {
        let shown = |language, text| Notation::Standard.move_text_in(language, text);
        assert_eq!(shown(Language::English, "(exch AEI)"), "(exch AEI)");
        assert_eq!(shown(Language::French, "(exch AEI)"), "(éch AEI)");
        assert_eq!(shown(Language::German, "exch 3"), "tau 3");
        assert_eq!(shown(Language::Dutch, "ex A[NY]"), "ruil A[NY]");
        assert_eq!(shown(Language::Catalan, "(exch 3)"), "(canv 3)");
        assert_eq!(shown(Language::Polish, "(exch ĄĆ)"), "(wym ĄĆ)");
        assert_eq!(shown(Language::Polish, "(Pass)"), "(pauza)");
        for language in Language::ALL {
            for notation in [Notation::Standard, Notation::French] {
                // A placement keeps its word, whatever it is.
                assert_eq!(
                    notation.read_move(&notation.move_text_in(language, "8D EXCH")),
                    "8D EXCH"
                );
                assert_eq!(
                    notation.read_move(&notation.move_text_in(language, "pass")),
                    "pass"
                );
                let read = notation.read_move(&notation.move_text_in(language, "ex AEI"));
                assert_eq!(read, "ex AEI");
            }
        }
        // Typed in any case; the filter looks for the word itself.
        assert_eq!(Notation::Standard.read_move("TAU AEI"), "ex AEI");
        assert_eq!(Notation::Standard.read_move("Tausch AEI"), "ex AEI");
        assert_eq!(Notation::Standard.read_move("ech AEI"), "ex AEI");
        assert_eq!(Notation::Standard.read_square("CANVI"), "CANVI");
    }

    #[test]
    fn coordinates_swap_numbers_and_letters_in_place() {
        let french = Notation::French;
        // Across: row 8, column D.
        assert_eq!(french.coordinate("8D"), "H4");
        // Down: column D, row 8.
        assert_eq!(french.coordinate("D8"), "4H");
        assert_eq!(french.coordinate("1A"), "A1");
        assert_eq!(french.coordinate("15O"), "O15");
        assert_eq!(french.coordinate("O15"), "15O");
        assert_eq!(french.coordinate("8d"), "h4");
        assert_eq!(Notation::Standard.coordinate("8D"), "8D");
        for odd in [
            "", "8", "D", "8DD", "DD8", "08D", "0A", "27A", "123A", "exch",
        ] {
            assert_eq!(french.coordinate(odd), odd, "{odd}");
        }
    }

    #[test]
    fn typed_coordinates_read_back_to_standard() {
        let french = Notation::French;
        assert_eq!(french.read_move("H4"), "8D");
        assert_eq!(french.read_move("4H"), "D8");
        assert_eq!(french.read_move("h4"), "8d");
        assert_eq!(Notation::Standard.read_move("H4"), "H4");
        // 8H is a square in either notation, a different one.
        assert_eq!(french.read_move("8H"), "H8");
        for row in 1..=15u8 {
            for col in b'A'..=b'O' {
                let col = char::from(col);
                for standard in [format!("{row}{col}"), format!("{col}{row}")] {
                    let shown = french.coordinate(&standard);
                    assert_ne!(shown, standard);
                    assert_eq!(french.read_move(&shown), standard);
                }
            }
        }
    }

    /// The move box's text, when the notation changes under it, still
    /// means the move it did.
    #[test]
    fn text_rewritten_in_another_notation_means_the_same_move() {
        use Notation::{French, Standard};
        assert_eq!(Standard.rewritten_in(French, "8H WORD"), "H8 WORD");
        assert_eq!(French.rewritten_in(Standard, "H8 WORD"), "8H WORD");
        for (from, to) in [
            (Standard, French),
            (French, Standard),
            (Standard, Standard),
            (French, French),
        ] {
            for text in ["8H WORD", "h8 word", "15A", "ex AEI", "-ABC", "8", ""] {
                let rewritten = from.rewritten_in(to, text);
                assert_eq!(to.read_move(&rewritten), from.read_move(text), "{text}");
            }
        }
    }

    #[test]
    fn moves_convert_their_coordinate_alone() {
        let french = Notation::French;
        assert_eq!(french.move_text("8D QI(N)"), "H4 QI(N)");
        assert_eq!(french.move_text("D8 ZO 32"), "4H ZO 32");
        assert_eq!(french.move_text("8d.QI"), "h4.QI");
        assert_eq!(french.move_text(" 8D QI"), " H4 QI");
        for unchanged in [
            "exch AEI",
            "ex AEI",
            "pass",
            "-ABC",
            "-",
            "--",
            "(challenge)",
            "(AEI)",
            "",
        ] {
            assert_eq!(french.move_text(unchanged), unchanged);
            assert_eq!(french.read_move(unchanged), unchanged);
        }
        assert_eq!(Notation::Standard.move_text("8D QI"), "8D QI");
    }

    #[test]
    fn typed_moves_read_in_the_notation_shown() {
        let french = Notation::French;
        assert_eq!(french.read_move("H4 QI"), "8D QI");
        assert_eq!(french.read_move("4H QI"), "D8 QI");
        assert_eq!(french.read_move("h4 qi"), "8d qi");
        assert_eq!(Notation::Standard.read_move("H4 QI"), "H4 QI");
        assert_eq!(french.read_move(&french.move_text("O15 ZA")), "O15 ZA");
    }

    #[test]
    fn automatic_goes_by_the_word_lists_language() {
        let automatic = CoordinateStyle::Automatic;
        assert_eq!(automatic.notation(Some("french")), Notation::French);
        assert_eq!(automatic.notation(Some("english")), Notation::Standard);
        assert_eq!(automatic.notation(Some("polish")), Notation::Standard);
        assert_eq!(automatic.notation(None), Notation::Standard);
        assert_eq!(
            CoordinateStyle::French.notation(Some("english")),
            Notation::French
        );
        assert_eq!(
            CoordinateStyle::Standard.notation(Some("french")),
            Notation::Standard
        );
    }

    #[test]
    fn french_labels_the_rows_with_letters() {
        assert!(Notation::French.letter_rows(false));
        assert!(!Notation::Standard.letter_rows(false));
        assert!(Notation::Standard.letter_rows(true));
        assert_eq!(
            crate::appearance::board_label(7, true, Notation::French.letter_rows(false)),
            "H"
        );
        assert_eq!(
            crate::appearance::board_label(3, false, Notation::French.letter_rows(false)),
            "4"
        );
        assert_eq!(
            crate::appearance::board_label(7, true, Notation::Standard.letter_rows(false)),
            "8"
        );
    }
}
