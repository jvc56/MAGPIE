//! Zeroberry's belief network as the app offers and shows it (-ibelief):
//! Infer and a sim's inference can use it in place of MAGPIE's own, in a
//! lexicon MAGPIE-DATA has its weights for. The network is a C port of
//! int3/zeroberry's (weights MIT, Jez Ng).
//!
//! Unlike MAGPIE's inference, it infers while the opponent holds tiles a
//! phony they took back showed: the engine sends those tiles (`known`), and
//! the app names the phony from the game record.

use crate::components::history::history_rows;
use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::{display_move_text, split_letters, GameRecord, Inference, LetterOdds};

/// Who made the belief network, for the setting and the inferences it makes.
const BELIEF_CREDIT: &str =
    n!("Zeroberry's belief network: a C port of int3/zeroberry's network, by Jez Ng (weights MIT)");

/// `BELIEF_CREDIT` in the language spoken.
pub fn belief_credit() -> &'static str {
    crate::i18n::text(BELIEF_CREDIT)
}

/// A phony taken back that showed tiles its player still holds.
#[derive(Clone, Debug, PartialEq)]
pub struct PhonyPlay {
    /// The play, as the history writes it (`9D GOATI`).
    pub play: String,
    /// The word it spelled along its line, through tiles already there.
    pub word: String,
    /// The history's turn number for it.
    pub turn: usize,
    /// Whether it was taken back just before the turn shown.
    pub just_now: bool,
}

/// The tiles the player who moved last holds from phonies they took back,
/// at the turn shown, and those phonies.
#[derive(Clone, Debug, PartialEq)]
pub struct PhonyNote {
    /// Their name.
    pub who: String,
    pub phonies: Vec<PhonyPlay>,
    /// The tiles, as letters.
    pub tiles: Vec<String>,
}

impl PhonyNote {
    /// What leads the tiles: "Bob took back GOATI; they still hold", with
    /// each phony's turn unless it was taken back just now.
    pub fn lead(&self) -> String {
        let names: Vec<String> = self
            .phonies
            .iter()
            .map(|phony| {
                if phony.just_now {
                    phony.word.clone()
                } else {
                    phony_on_turn(&phony.word, phony.turn)
                }
            })
            .collect();
        if names.is_empty() {
            // i18n: {player} is a player's name; the tiles follow, drawn as tiles, then " from it" or nothing, and a full stop.
            tr!(
                "{player} took back a phony; they still hold",
                player = self.who
            )
        } else {
            // i18n: {player} is a player's name, {phonies} words that aren't in the lexicon; the tiles follow, drawn as tiles, then " from it", " from them" or nothing, and a full stop.
            tr!(
                "{player} took back {phonies}; they still hold",
                player = self.who,
                phonies = and_list(&names)
            )
        }
    }

    /// What follows the tiles: nothing for a phony taken back just now,
    /// whose tiles they hold all of; else where the tiles came from.
    pub fn tail(&self) -> &'static str {
        match self.phonies.as_slice() {
            [only] if only.just_now => "",
            // i18n: after tiles: from the phony named before; the space first is kept.
            [_] => tr!(" from it"),
            [] => "",
            // i18n: after tiles: from the phonies named before; the space first is kept.
            _ => tr!(" from them"),
        }
    }

    /// The whole line as text, for a title or a screen reader.
    pub fn text(&self) -> String {
        format!("{} {}{}.", self.lead(), self.tiles.join(" "), self.tail())
    }
}

/// [`AppState::phony_note`] of `record` at event `at`.
pub fn phony_note_in(record: &GameRecord, at: usize) -> Option<PhonyNote> {
    let player = 1 - record.positions.get(at)?.on_turn.min(1);
    let held = record.phony_tiles_held(at, player)?;
    let events = record.events();
    let rows = history_rows(&events);
    // The last event before the turn, past a challenge bonus: a phony's
    // `--` when it was taken back just now.
    let last = (0..at.min(events.len()))
        .rev()
        .find(|&index| !events[index].description.starts_with('('));
    let phonies = held
        .phonies
        .iter()
        .filter_map(|&index| {
            let event = events.get(index)?;
            let play = record
                .position(index)
                .map(|position| display_move_text(&position, &event.description))
                .unwrap_or_else(|_| event.description.clone());
            let word: String = play
                .split_whitespace()
                .nth(1)
                .unwrap_or(&play)
                .chars()
                .filter(|letter| !matches!(letter, '(' | ')' | '.'))
                .collect();
            let turn = rows
                .iter()
                .position(|row| row.contains(&Some(index)))
                .map_or(0, |row| row + 1);
            Some(PhonyPlay {
                play,
                word,
                turn,
                just_now: last == Some(index + 1),
            })
        })
        .collect();
    Some(PhonyNote {
        who: record
            .players
            .get(player)
            .cloned()
            .filter(|name| !name.trim().is_empty())
            // i18n: a player with no name, as "They took back GOATI".
            .unwrap_or_else(|| tr!("They").to_string()),
        phonies,
        tiles: held.tiles,
    })
}

/// "GOATI on turn 5": a phony, or its play, with the history's turn.
pub fn phony_on_turn(phony: &str, turn: usize) -> String {
    // i18n: {phony} is a word, or a play as 9D GOATI, not in the lexicon.
    tr!("{phony} on turn {turn}", phony, turn)
}

/// "FN", "FN and UO", "FN, UO and FUTE".
fn and_list(words: &[String]) -> String {
    match words.split_last() {
        None => String::new(),
        Some((last, [])) => last.clone(),
        // i18n: a list of words: {words} all but the last, with commas between, and {last} the last.
        Some((last, rest)) => tr!("{words} and {last}", words = rest.join(", "), last),
    }
}

/// The phony words the last play before event `at` formed, when it stands
/// on the board there (not taken back before `at`), as "FUTE" or "FN, UO
/// and FUTE".
pub fn unchallenged_phony_in(record: &GameRecord, at: usize) -> Option<String> {
    let events = record.events();
    let index = (0..at.min(events.len())).rev().find(|&index| {
        let description = &events[index].description;
        description != "--" && !description.starts_with('(')
    })?;
    let taken_back = index + 1 < at
        && events
            .get(index + 1)
            .is_some_and(|next| next.description == "--");
    if taken_back || !record.formed_phony(index) {
        return None;
    }
    let words: Vec<String> = record
        .positions
        .get(index + 1)?
        .phonies
        .split(',')
        .map(str::trim)
        .filter(|word| !word.is_empty())
        .map(str::to_string)
        .collect();
    (!words.is_empty()).then(|| and_list(&words))
}

/// A whole rack the belief network guessed, split into the tiles known
/// from a phony and the rest, each in the rack's order: every known tile
/// is taken once from the rack, and any the rack lacks is left out.
pub fn split_known(rack: &str, known: &[String]) -> (Vec<String>, Vec<String>) {
    let mut guessed = split_letters(rack);
    let mut held = Vec::new();
    for tile in known {
        if let Some(at) = guessed.iter().position(|letter| letter == tile) {
            held.push(guessed.remove(at));
        }
    }
    (held, guessed)
}

/// The letters' chances, less the letters known to be on the rack, whose
/// chance is a certainty and shows apart.
pub fn letters_besides(letters: &[LetterOdds], known: &[String]) -> Vec<LetterOdds> {
    letters
        .iter()
        .filter(|odds| !known.contains(&odds.letter))
        .cloned()
        .collect()
}

/// How an inference is to be read, by what the record says of the play
/// before the turn.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum InferenceShape {
    /// Tiles kept from a play, exchange or pass, any known from a phony
    /// among them.
    Plain,
    /// Right after a phony was taken back: the engine's racks are the tiles
    /// it showed and a random draw of the rest (`played` empty), which is
    /// no guess, and shows as none.
    RandomRest,
    /// Right after a phony was taken back, MAGPIE's own inference of the
    /// rest of the rack from the phony's placement as if it had stood
    /// (`played` its tiles, nothing `known`): the racks it would have been a
    /// good play from.
    FromTakenBack,
}

/// [`InferenceShape`] of `inference` at a turn right after a phony was
/// taken back (`taken_back_just_now`) or any other.
pub fn inference_shape(inference: &Inference, taken_back_just_now: bool) -> InferenceShape {
    if !taken_back_just_now || inference.exchanged > 0 {
        InferenceShape::Plain
    } else if inference.played.is_empty() {
        InferenceShape::RandomRest
    } else {
        InferenceShape::FromTakenBack
    }
}

impl AppState {
    /// The tiles the player who moved last holds from phonies they took
    /// back, at the turn shown, naming the phonies; `None` when they hold
    /// none.
    pub fn phony_note(&self) -> Option<PhonyNote> {
        let at = *self.cursor.read();
        let record = self.record.read();
        phony_note_in(record.as_ref()?, at)
    }

    /// The phony the last play formed, when it stands on the board.
    pub fn unchallenged_phony(&self) -> Option<String> {
        let at = *self.cursor.read();
        let record = self.record.read();
        unchallenged_phony_in(record.as_ref()?, at)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use magpie_client::types::PositionSnapshot;

    /// The game the mock engine's phony cases are of: Bob's GOATI, event
    /// 1, is taken back at event 2; TAXI, event 4, plays A I T of it; Alice
    /// passes at event 5; GO, event 6, plays the rest.
    fn phony_game() -> GameRecord {
        let board = |rows: &[(usize, &str)]| {
            let mut all = vec!["15".to_string(); 15];
            for (row, text) in rows {
                all[*row] = text.to_string();
            }
            all.join("/")
        };
        let snapshot = |cgp: String, on_turn, known: &str, phonies: &str| PositionSnapshot {
            cgp: format!("{cgp} / 0/0 0"),
            on_turn,
            owners: Vec::new(),
            note: String::new(),
            known: [String::new(), known.to_string()],
            phonies: phonies.to_string(),
            board_score: None,
        };
        let ant = [(7, "7ANT5")];
        let goati = [(7, "7ANT5"), (8, "3GOATI7")];
        let rune = [(5, "8R6"), (6, "8U6"), (7, "7ANT5"), (8, "8E6")];
        let taxi = [
            (4, "10T4"),
            (5, "8R1A4"),
            (6, "8U1X4"),
            (7, "7ANTI4"),
            (8, "8E6"),
        ];
        let go = [
            (3, "11G3"),
            (4, "10TO3"),
            (5, "8R1A4"),
            (6, "8U1X4"),
            (7, "7ANTI4"),
            (8, "8E6"),
        ];
        let gcg = GameRecord::new_gcg("NWL23", ["Alice", "Bob"])
            + ">Alice: AELNRST 8H ANT +6 6\n"
            + ">Bob: AGIOTXY 9D GOATI +9 9\n"
            + ">Bob: AGIOTXY -- -9 0\n"
            + ">Alice: EELRSUW I6 RU.E +6 12\n"
            + ">Bob: AGIOTXY K5 TAXI +26 26\n"
            + ">Alice: DEILSWZ - +0 12\n"
            + ">Bob: DEGNOOY L4 GO +8 34\n";
        GameRecord {
            lexicon: "NWL23".into(),
            gcg,
            players: ["Alice".into(), "Bob".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: vec![
                snapshot(board(&[]), 0, "", ""),
                snapshot(board(&ant), 1, "", ""),
                snapshot(board(&goati), 0, "", "GOATI"),
                snapshot(board(&ant), 0, "AGIOT", ""),
                snapshot(board(&rune), 1, "AGIOT", ""),
                snapshot(board(&taxi), 0, "GO", ""),
                snapshot(board(&taxi), 1, "GO", ""),
                snapshot(board(&go), 0, "", ""),
            ],
        }
    }

    #[test]
    fn a_phony_on_the_board_is_named_until_it_is_taken_back() {
        let record = phony_game();
        assert_eq!(unchallenged_phony_in(&record, 2).as_deref(), Some("GOATI"));
        // Several words: each named.
        let mut crossed = record.clone();
        crossed.positions[2].phonies = "GOATI,XU".into();
        assert_eq!(
            unchallenged_phony_in(&crossed, 2).as_deref(),
            Some("GOATI and XU")
        );
        assert_eq!(phony_note_in(&record, 2), None);
        // Taken back, it is no phony on the board.
        assert_eq!(unchallenged_phony_in(&record, 3), None);
        assert_eq!(unchallenged_phony_in(&record, 5), None);
    }

    #[test]
    fn a_phony_taken_back_just_now_names_every_tile_it_showed() {
        let note = phony_note_in(&phony_game(), 3).unwrap();
        assert_eq!(note.who, "Bob");
        assert_eq!(note.tiles, ["A", "G", "I", "O", "T"]);
        assert_eq!(
            note.phonies,
            [PhonyPlay {
                play: "9D GOATI".into(),
                word: "GOATI".into(),
                turn: 1,
                just_now: true,
            }]
        );
        assert_eq!(
            note.text(),
            "Bob took back GOATI; they still hold A G I O T."
        );
    }

    #[test]
    fn later_turns_name_the_phonys_turn_and_only_the_tiles_still_held() {
        let record = phony_game();
        // Alice's RUNE: the inference is hers, and she holds none.
        assert_eq!(phony_note_in(&record, 4), None);
        // After TAXI.
        let note = phony_note_in(&record, 5).unwrap();
        assert_eq!(note.tiles, ["G", "O"]);
        assert_eq!(
            note.text(),
            "Bob took back GOATI on turn 1; they still hold G O from it."
        );
        // Alice's pass: the inference is Alice's, who holds none.
        assert_eq!(phony_note_in(&record, 6), None);
        // GO played the last of them.
        assert_eq!(phony_note_in(&record, 7), None);
    }

    #[test]
    fn known_tiles_are_drawn_apart_from_the_guessed_ones() {
        let known: Vec<String> = ["A", "G", "I", "O", "T"].map(String::from).to_vec();
        let (held, guessed) = split_known("AGIOTXY", &known);
        assert_eq!(held, ["A", "G", "I", "O", "T"]);
        assert_eq!(guessed, ["X", "Y"]);
        // A second of a known letter is a guess; one the rack lacks is left
        // out rather than invented.
        let (held, guessed) = split_known("AAGIOT?", &known);
        assert_eq!(held, ["A", "G", "I", "O", "T"]);
        assert_eq!(guessed, ["A", "?"]);
        let (held, guessed) = split_known("GOY", &known);
        assert_eq!(held, ["G", "O"]);
        assert_eq!(guessed, ["Y"]);
    }

    #[test]
    fn a_phony_taken_back_just_now_is_read_by_what_the_engine_sent() {
        let inference = |played: &str, known: &str| Inference {
            played: played.into(),
            known: known.into(),
            ..Inference::default()
        };
        // The belief network on: the known tiles and a random rest.
        assert_eq!(
            inference_shape(&inference("", "EFTU"), true),
            InferenceShape::RandomRest
        );
        // MAGPIE's own: from the phony's placement.
        assert_eq!(
            inference_shape(&inference("EFTU", ""), true),
            InferenceShape::FromTakenBack
        );
        // Later turns read as plays, known tiles and all.
        assert_eq!(
            inference_shape(&inference("EFITT", "U"), false),
            InferenceShape::Plain
        );
        assert_eq!(
            inference_shape(&inference("", ""), false),
            InferenceShape::Plain
        );
    }

    #[test]
    fn the_known_letters_leave_the_chances() {
        let odds = |letter: &str, pct: f64| LetterOdds {
            letter: letter.into(),
            pct,
            random_pct: 30.0,
        };
        let letters = [odds("A", 100.0), odds("E", 40.0), odds("G", 100.0)];
        let known = vec!["A".to_string(), "G".to_string()];
        let rest = letters_besides(&letters, &known);
        assert_eq!(rest, [odds("E", 40.0)]);
    }
}
