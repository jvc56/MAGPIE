//! The move lists' filter: a line of text over Moves, Sim, the PEG and the
//! endgame, in the grammar the command line's move display takes (the
//! `shmoves` and `shsim` arguments): a square, `8D`, keeps the plays that
//! start there, in either direction; a word, `ZO`, the plays whose letters
//! (those played through included, a blank as its letter) start with it;
//! a square and a word, `4K OY`, both; a minus, `-`, the exchanges and
//! passes, and with tiles, `- OO`, the exchanges whose tiles start with
//! them; a number, `5`, the first plays of the list as it is shown.
//! A square is read in the notation shown (notation.rs): `H4` is `8D` in
//! French coordinates.

use crate::notation::Notation;
use dioxus::prelude::*;
use magpie_client::types::{Move, MoveKind};

/// A filter read from its text.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct MoveFilter {
    /// The square plays start on: row and column, counted from 0.
    square: Option<(u8, u8)>,
    /// Only exchanges and passes.
    others: bool,
    /// What a play's letters, or an exchange's tiles, start with: in upper
    /// case.
    prefix: Option<String>,
    /// How many of the plays kept show, the first of the list as shown.
    pub count: Option<usize>,
}

/// A square as players write it, row first for a play across (`8D`) or
/// column first for one down (`D8`): its row and column, counted from 0.
fn parse_square(text: &str) -> Option<(u8, u8)> {
    let upper = text.to_ascii_uppercase();
    let digits_first = upper.starts_with(|letter: char| letter.is_ascii_digit());
    let (number, letter): (String, String) = if digits_first {
        let split = upper.find(|letter: char| !letter.is_ascii_digit())?;
        (upper[..split].to_string(), upper[split..].to_string())
    } else {
        let split = upper.find(|letter: char| letter.is_ascii_digit())?;
        (upper[split..].to_string(), upper[..split].to_string())
    };
    let mut letters = letter.chars();
    let column = letters.next().filter(char::is_ascii_uppercase)?;
    if letters.next().is_some() || !number.chars().all(|digit| digit.is_ascii_digit()) {
        return None;
    }
    let row: u8 = number.parse().ok()?;
    if row == 0 {
        return None;
    }
    Some((row - 1, column as u8 - b'A'))
}

/// The letters of a word to match: upper case, without the brackets a
/// letter of several characters has.
fn word_letters(text: &str) -> String {
    text.chars()
        .filter(|letter| !matches!(letter, '(' | ')' | '[' | ']' | '.'))
        .flat_map(char::to_uppercase)
        .collect()
}

impl MoveFilter {
    /// Reads a filter typed in `notation`: `Ok(None)` for no filter (empty
    /// text), or why the text isn't one.
    pub fn parse_in(text: &str, notation: Notation) -> Result<Option<MoveFilter>, String> {
        MoveFilter::parse(&notation.read_square(text))
    }

    /// Reads a filter, its square standard: `Ok(None)` for no filter
    /// (empty text), or why the text isn't one.
    pub fn parse(text: &str) -> Result<Option<MoveFilter>, String> {
        let tokens: Vec<&str> = text.split_whitespace().collect();
        let Some(first) = tokens.first() else {
            return Ok(None);
        };
        if tokens.len() > 2 {
            return Err(tr!("At most two parts: a square or a minus, then a word").into());
        }
        let mut filter = MoveFilter::default();
        let takes_word = if let Some(square) = parse_square(first) {
            filter.square = Some(square);
            true
        } else if *first == "-" {
            filter.others = true;
            true
        } else if first.chars().all(|digit| digit.is_ascii_digit()) {
            match first.parse::<usize>() {
                Ok(count) if count > 0 => filter.count = Some(count),
                _ => return Err(tr!("A count of plays starts at 1").into()),
            }
            false
        } else {
            filter.prefix = Some(word_letters(first));
            false
        };
        if let Some(word) = tokens.get(1) {
            if !takes_word {
                return Err(tr!("Only a square or a minus can come before a word").into());
            }
            filter.prefix = Some(word_letters(word));
        }
        if filter.prefix.as_ref().is_some_and(|prefix| {
            prefix.is_empty()
                || prefix
                    .chars()
                    .any(|letter| !letter.is_alphabetic() && letter != '?')
        }) {
            return Err(tr!("A word is letters only").into());
        }
        Ok(Some(filter))
    }

    /// Whether a play passes the filter, but for its count.
    pub fn matches(&self, mv: &Move) -> bool {
        let placement = mv.kind == MoveKind::Place;
        if self.others && placement {
            return false;
        }
        if let Some((row, column)) = self.square {
            if !placement || mv.row != Some(row) || mv.col != Some(column) {
                return false;
            }
        }
        let Some(prefix) = &self.prefix else {
            return true;
        };
        let letters = match mv.kind {
            MoveKind::Place | MoveKind::Exchange => mv
                .text
                .split_once(' ')
                .map(|(_, word)| word_letters(word))
                .unwrap_or_default(),
            MoveKind::Pass => String::new(),
        };
        letters.starts_with(prefix.as_str())
    }

    /// What the filter keeps, in words, its square in `notation`.
    pub fn describe(&self, notation: Notation) -> String {
        let square = self.square.map(|(row, column)| {
            notation.coordinate(&format!("{}{}", row + 1, (b'A' + column) as char))
        });
        let mut parts = vec![match (square, self.others, &self.prefix) {
            // i18n: {square} is a square, as "4K"; {letters} the first letters of a word, as "OY".
            (Some(square), _, Some(letters)) => tr!(
                "Plays starting on {square}, whose letters start {letters}",
                square,
                letters
            ),
            // i18n: {square} is a square, as "4K".
            (Some(square), _, None) => tr!("Plays starting on {square}", square),
            // i18n: {letters} the first letters of the tiles exchanged, as "OO".
            (None, true, Some(letters)) => tr!(
                "Exchanges and passes, exchanging tiles that start {letters}",
                letters
            ),
            (None, true, None) => tr!("Exchanges and passes").to_string(),
            (None, false, Some(letters)) => {
                tr!("Plays whose letters start {letters}", letters)
            }
            (None, false, None) => String::new(),
        }];
        if let Some(count) = self.count {
            parts.push(if count == 1 {
                tr!("The first play").to_string()
            } else {
                trn!("The first {n} play", "The first {n} plays", count)
            });
        }
        parts.retain(|part| !part.is_empty());
        parts.join(", ")
    }
}

/// The plays of a list, in the order shown and in its groups (the PEG's
/// tiers), that pass `filter`, its count over all the groups: every play
/// with none. Groups left empty go.
pub fn filter_tiers<T>(
    tiers: Vec<(T, Vec<usize>)>,
    moves: &[&Move],
    filter: Option<&MoveFilter>,
) -> Vec<(T, Vec<usize>)> {
    let Some(filter) = filter else {
        return tiers;
    };
    let mut left = filter.count.unwrap_or(usize::MAX);
    tiers
        .into_iter()
        .map(|(tier, indices)| {
            let kept: Vec<usize> = indices
                .into_iter()
                .filter(|index| moves.get(*index).is_some_and(|mv| filter.matches(mv)))
                .take(left)
                .collect();
            left -= kept.len();
            (tier, kept)
        })
        .filter(|(_, kept)| !kept.is_empty())
        .collect()
}

impl crate::state::AppState {
    /// Shows the filter's box over the list shown, Moves's if the tab shown
    /// lists no plays, and puts the keys in it (the filter's key).
    pub fn open_filter(self) {
        let mut shown = self.filter_shown;
        shown.set(true);
        if matches!(
            *self.analysis_tab.peek(),
            crate::tabs::EngineTab::Infer | crate::tabs::EngineTab::Threats
        ) {
            self.show_tab(crate::tabs::EngineTab::Moves);
        }
        dioxus::core::spawn_forever(async move {
            crate::platform::sleep_ms(30).await;
            document::eval(
                "const box = document.getElementById('move-filter'); box?.focus(); box?.select();",
            );
        });
    }

    /// Clears the filter and hides its box, giving the keys to the list.
    pub fn close_filter(self) {
        let mut text = self.move_filter;
        let mut shown = self.filter_shown;
        text.set(String::new());
        shown.set(false);
        document::eval(
            "requestAnimationFrame(() => document.getElementById('choices-table')?.focus({preventScroll: true}));",
        );
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn placement(text: &str, row: u8, col: u8) -> Move {
        Move {
            text: text.into(),
            ucgi: String::new(),
            kind: MoveKind::Place,
            score: 0,
            equity: 0.0,
            leave: String::new(),
            leave_value: None,
            pat: None,
            raw_equity: None,
            row: Some(row),
            col: Some(col),
            dir: None,
            tiles: Vec::new(),
        }
    }

    fn other(text: &str, kind: MoveKind) -> Move {
        Move {
            row: None,
            col: None,
            kind,
            ..placement(text, 0, 0)
        }
    }

    fn kept(text: &str, moves: &[Move]) -> Vec<String> {
        let filter = MoveFilter::parse(text).unwrap();
        let refs: Vec<&Move> = moves.iter().collect();
        // Two groups, as the PEG's tiers: the count runs over both.
        let tiers = vec![((), vec![0, 1, 2]), ((), (3..moves.len()).collect())];
        filter_tiers(tiers, &refs, filter.as_ref())
            .into_iter()
            .flat_map(|(_, indices)| indices)
            .map(|index| moves[index].text.clone())
            .collect()
    }

    #[test]
    fn the_command_lines_grammar_keeps_the_plays_it_names() {
        let moves = [
            placement("9I ZOO", 8, 8),
            placement("I9 ZO", 8, 8),
            placement("10L G(E)IT", 9, 11),
            placement("4K OYEz", 3, 10),
            other("exch OORVY", MoveKind::Exchange),
            other("exch VY", MoveKind::Exchange),
            other("pass", MoveKind::Pass),
        ];
        // A square: either direction, as the command line's.
        assert_eq!(kept("9i", &moves), ["9I ZOO", "I9 ZO"]);
        assert_eq!(kept("I9 ZOO", &moves), ["9I ZOO"]);
        // A word: the letters played through count, a blank as its letter.
        assert_eq!(kept("GE", &moves), ["10L G(E)IT"]);
        assert_eq!(kept("oyez", &moves), ["4K OYEz"]);
        assert_eq!(kept("O", &moves), ["4K OYEz", "exch OORVY"]);
        // A minus: exchanges and passes, and with tiles, the exchanges.
        assert_eq!(kept("-", &moves), ["exch OORVY", "exch VY", "pass"]);
        assert_eq!(kept("- V", &moves), ["exch VY"]);
        // A count: the first plays of the list as shown.
        assert_eq!(kept("2", &moves), ["9I ZOO", "I9 ZO"]);
        assert_eq!(
            kept("4", &moves),
            ["9I ZOO", "I9 ZO", "10L G(E)IT", "4K OYEz"]
        );
        assert_eq!(MoveFilter::parse("  ").unwrap(), None);
        for wrong in ["ZO OY", "3 ZO", "0", "8D Z1", "a b c"] {
            assert!(MoveFilter::parse(wrong).is_err(), "{wrong}");
        }
        assert_eq!(
            MoveFilter::parse("4K OY")
                .unwrap()
                .unwrap()
                .describe(Notation::Standard),
            "Plays starting on 4K, whose letters start OY"
        );
        assert_eq!(
            MoveFilter::parse("- OO")
                .unwrap()
                .unwrap()
                .describe(Notation::Standard),
            "Exchanges and passes, exchanging tiles that start OO"
        );
    }

    #[test]
    fn french_coordinates_read_and_describe_squares_row_letter_first() {
        let french = Notation::French;
        // H4 is row 8, column 4: 8D.
        let filter = MoveFilter::parse_in("H4 OY", french).unwrap().unwrap();
        assert_eq!(filter, MoveFilter::parse("8D OY").unwrap().unwrap());
        assert_eq!(
            filter.describe(french),
            "Plays starting on H4, whose letters start OY"
        );
        // A square in either direction, as typed down: 4H.
        assert_eq!(
            MoveFilter::parse_in("4h", french).unwrap(),
            MoveFilter::parse("D8").unwrap()
        );
        assert_eq!(
            MoveFilter::parse_in("- OO", french).unwrap(),
            MoveFilter::parse("- OO").unwrap()
        );
        assert_eq!(
            MoveFilter::parse_in("5", french).unwrap(),
            MoveFilter::parse("5").unwrap()
        );
    }
}
