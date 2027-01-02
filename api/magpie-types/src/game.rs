use crate::position::{BoardLayout, Position, PositionError};
use serde::{Deserialize, Serialize};

/// The position after one event of a game, as the engine reports it.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PositionSnapshot {
    pub cgp: String,
    pub on_turn: usize,
    /// Who played each square: 0, 1, or -1 for nobody.
    pub owners: Vec<Vec<i8>>,
    #[serde(default)]
    pub note: String,
    /// Each player's tiles known from phonies they had taken back and have
    /// not played since: on their rack still, as letters (`?` a blank).
    #[serde(default)]
    pub known: [String; 2],
    /// The phony words the event's play formed, comma-separated: empty for
    /// none, and for the start and an event that isn't a play.
    #[serde(default)]
    pub phonies: String,
    /// The score the board gives the event's play, when the record has
    /// another (a misscored play, kept as the players recorded it): the
    /// event's score and the totals are the recorded ones. `None` for a
    /// play recorded at the board's score, and for any other event.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub board_score: Option<i32>,
}

/// A game, the GUI's canonical state (§5.1): its GCG text, which the engine
/// works on, and the position before the first event and after each one.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct GameRecord {
    pub lexicon: String,
    pub gcg: String,
    pub players: [String; 2],
    pub ended: bool,
    /// The last play went out and its rack points are yet to be recorded:
    /// the game is over unless the play is challenged off.
    #[serde(default)]
    pub played_out: bool,
    /// `positions[0]` is the start; `positions[n]` follows the n-th event.
    pub positions: Vec<PositionSnapshot>,
    /// The board, when it isn't the standard one ([`GameRecord::board`]).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub layout: Option<BoardLayout>,
}

impl GameRecord {
    /// The board the game is played on.
    pub fn board(&self) -> BoardLayout {
        self.layout.clone().unwrap_or_else(BoardLayout::standard)
    }

    /// What a position's analysis depends on besides the position: the
    /// lexicon, and a board that isn't the standard one, by its squares, so
    /// that one edited since is another.
    pub fn rules_key(&self) -> String {
        let Some(layout) = &self.layout else {
            return self.lexicon.clone();
        };
        // FNV-1a, the same in every version and on every platform.
        let hash = layout
            .to_text()
            .bytes()
            .fold(0xcbf2_9ce4_8422_2325_u64, |hash, byte| {
                (hash ^ u64::from(byte)).wrapping_mul(0x0100_0000_01b3)
            });
        format!("{}@{hash:016x}", self.lexicon)
    }

    /// A game's GCG text with the board it is played on named, the standard
    /// one when `layout` is empty.
    pub fn gcg_on_layout(gcg: &str, layout: &str) -> String {
        let mut lines: Vec<&str> = gcg
            .lines()
            .filter(|line| !line.starts_with("#board-layout"))
            .collect();
        let named = format!("#board-layout {layout}");
        if !layout.is_empty() {
            // Before the players, among the game's other settings.
            let at = lines
                .iter()
                .position(|line| line.starts_with("#player1"))
                .unwrap_or(0);
            lines.insert(at, &named);
        }
        lines.join("\n") + "\n"
    }

    /// The board a GCG names, if it names one.
    pub fn gcg_layout(gcg: &str) -> Option<String> {
        gcg.lines()
            .find_map(|line| line.strip_prefix("#board-layout"))
            .map(|name| name.trim().to_string())
            .filter(|name| !name.is_empty())
    }

    /// An empty game between two players.
    pub fn new_gcg(lexicon: &str, players: [&str; 2]) -> String {
        let mut gcg = format!("#character-encoding UTF-8\n#lexicon {lexicon}\n");
        for (index, name) in players.iter().enumerate() {
            let nickname: String = name.split_whitespace().collect::<Vec<_>>().join("_");
            let nickname = if nickname.is_empty() {
                format!("player{}", index + 1)
            } else {
                nickname
            };
            gcg.push_str(&format!("#player{} {} {}\n", index + 1, nickname, name));
        }
        gcg
    }

    /// A game that starts from a position (a CGP: board, racks, scores,
    /// zero-score turns, and any options, which are dropped).
    pub fn gcg_from_position(cgp: &str, lexicon: &str, players: [&str; 2]) -> String {
        let fields: Vec<&str> = cgp.split_whitespace().take(4).collect();
        let mut gcg = GameRecord::new_gcg(lexicon, players);
        gcg.push_str(&format!("#cgp {} lex {lexicon};\n", fields.join(" ")));
        gcg
    }

    /// The lexicon a CGP names (`lex NAME;` or `-lex NAME`), if any.
    pub fn cgp_lexicon(cgp: &str) -> Option<String> {
        let words: Vec<&str> = cgp.split(|c: char| c.is_whitespace() || c == ';').collect();
        let at = words
            .iter()
            .position(|word| *word == "lex" || *word == "-lex")?;
        words
            .get(at + 1)
            .filter(|name| !name.is_empty())
            .map(|name| name.to_string())
    }

    /// The number of events.
    pub fn event_count(&self) -> usize {
        self.positions.len().saturating_sub(1)
    }

    /// The position before event `at` (after the last event when `at` is the
    /// event count).
    pub fn position(&self, at: usize) -> Result<Position, PositionError> {
        let snapshot = self
            .positions
            .get(at)
            .ok_or_else(|| PositionError(format!("no position {at}")))?;
        Position::from_cgp(&snapshot.cgp, snapshot.on_turn, Some(&snapshot.owners))
    }

    /// The game as it physically stands, for a live action: the last
    /// position's CGP with its racks and scores in player order, as the
    /// engine loads a live position (a snapshot's CGP lists the player on
    /// turn first).
    pub fn live_cgp(&self) -> String {
        let Some(snapshot) = self.positions.last() else {
            return String::new();
        };
        if snapshot.on_turn == 0 {
            return snapshot.cgp.clone();
        }
        let mut fields: Vec<String> = snapshot.cgp.split(' ').map(str::to_string).collect();
        for index in [1, 2] {
            if let Some(field) = fields.get_mut(index) {
                if let Some((first, second)) = field.split_once('/') {
                    *field = format!("{second}/{first}");
                }
            }
        }
        fields.join(" ")
    }

    /// The move made at event `at`, as the engine reads it (`8D RETAINS`,
    /// `ex ABC`, `pass`): for review, where the analysis keeps it a
    /// candidate. `None` when the event isn't a play, exchange or pass by
    /// the player on turn, was a phony taken off, or was made from a rack
    /// the record doesn't fully know (see [`EventSummary::rack_is_unknown`]).
    pub fn played_move(&self, at: usize) -> Option<String> {
        let events = self.events();
        let event = events.get(at)?;
        let position = self.position(at).ok()?;
        if event.player != position.on_turn || event.rack_is_unknown() {
            return None;
        }
        if events
            .get(at + 1)
            .is_some_and(|next| next.description == "--" && next.player == event.player)
        {
            return None;
        }
        crate::moves::engine_move_text(&position, &event.description)
    }

    /// The phony played at event `at` and challenged off (the next event is
    /// its player's `--`), as the engine reads it: analysis sims it as a
    /// pass that showed its tiles. `None` for any other event.
    pub fn phony_move(&self, at: usize) -> Option<String> {
        let events = self.events();
        let event = events.get(at)?;
        let position = self.position(at).ok()?;
        if event.player != position.on_turn
            || event.rack_is_unknown()
            || !events
                .get(at + 1)
                .is_some_and(|next| next.description == "--" && next.player == event.player)
        {
            return None;
        }
        crate::moves::engine_move_text(&position, &event.description)
    }

    /// The move analysis grades at event `at`, and whether it is a phony
    /// (`true`): the one played, or a phony challenged off. A play that
    /// formed a phony and stayed on the board is a phony too: analysis
    /// grades it as if it had been challenged off, as it could have been,
    /// rather than as the valid play it wasn't.
    pub fn analyzed_move(&self, at: usize) -> Option<(String, bool)> {
        self.played_move(at)
            .map(|text| (text, self.formed_phony(at)))
            .or_else(|| self.phony_move(at).map(|text| (text, true)))
    }

    /// Whether the play at event `at` formed a word the lexicon lacks,
    /// challenged off or not.
    pub fn formed_phony(&self, at: usize) -> bool {
        at.checked_add(1)
            .and_then(|after| self.positions.get(after))
            .is_some_and(|snapshot| !snapshot.phonies.is_empty())
    }

    /// The board's score for the play at event `at` when the record has
    /// another, the one its score and the totals follow (a misscored play):
    /// `None` for a play the record scores as the board does, and for any
    /// other event.
    pub fn board_score(&self, at: usize) -> Option<i32> {
        at.checked_add(1)
            .and_then(|after| self.positions.get(after))
            .and_then(|snapshot| snapshot.board_score)
    }

    /// What `player` kept from their last move before event `at`: the rack
    /// they held less the tiles they put down or threw in, all of it after a
    /// pass or a phony taken off. Empty when that rack wasn't recorded, an
    /// exchange recorded only its count, or they haven't moved.
    pub fn leave_before(&self, at: usize, player: usize) -> Vec<String> {
        let events = self.events();
        let end = at.min(events.len());
        // A play, exchange or pass: not a phony's `--`, a challenge bonus or
        // the end's rack points.
        let Some(index) = (0..end).rev().find(|&index| {
            let event = &events[index];
            event.player == player
                && event.description != "--"
                && !event.description.starts_with('(')
        }) else {
            return Vec::new();
        };
        let event = &events[index];
        // The tiles the record doesn't know (`_`) aren't any the player kept.
        let mut rack: Vec<String> = crate::letters::split_letters(&event.rack)
            .into_iter()
            .filter(|letter| letter != UNKNOWN_TILE)
            .collect();
        let taken_off = events
            .get(index + 1)
            .is_some_and(|next| next.description == "--" && next.player == player);
        if rack.is_empty() || taken_off {
            return rack;
        }
        let used = if let Some(thrown) = event.description.strip_prefix('-') {
            if thrown.chars().any(|letter| letter.is_ascii_digit()) {
                return Vec::new();
            }
            crate::letters::split_letters(thrown)
        } else {
            let (Ok(before), Ok(after)) = (self.position(index), self.position(index + 1)) else {
                return Vec::new();
            };
            placed_tiles(&before, &after)
        };
        for letter in used {
            if let Some(found) = rack.iter().position(|held| *held == letter) {
                rack.remove(found);
            }
        }
        rack
    }

    /// Whether a sim at event `at` has anything to infer about the
    /// opponent's rack from the last move before it: a play that kept
    /// tiles, an exchange or a pass. Not at the game's start, with no move
    /// yet, nor after a bingo, which kept none of the rack.
    pub fn infers_before(&self, at: usize) -> bool {
        let events = self.events();
        let end = at.min(events.len());
        // A play, exchange or pass: not a phony's `--`, a challenge bonus or
        // the end's rack points.
        let Some(index) = (0..end).rev().find(|&index| {
            let description = &events[index].description;
            description != "--" && !description.starts_with('(')
        }) else {
            return false;
        };
        let event = &events[index];
        let taken_off = events
            .get(index + 1)
            .is_some_and(|next| next.description == "--" && next.player == event.player);
        if event.description.starts_with('-') || taken_off {
            return true;
        }
        match (self.position(index), self.position(index + 1)) {
            (Ok(before), Ok(after)) => placed_tiles(&before, &after).len() < FULL_RACK,
            _ => true,
        }
    }

    /// The tiles `player` holds at event `at` that they showed in phonies
    /// they took back and haven't played since, and those phonies: `None`
    /// when they hold none. The tiles are the record's (each position's
    /// `known`), which the engine tracks; the phonies are the plays taken
    /// back (`--`) since they last held none of them, oldest first.
    pub fn phony_tiles_held(&self, at: usize, player: usize) -> Option<PhonyTilesHeld> {
        let known = |at: usize| {
            self.positions
                .get(at)
                .and_then(|snapshot| snapshot.known.get(player))
                .map_or("", String::as_str)
        };
        let tiles = crate::letters::split_letters(known(at));
        if tiles.is_empty() {
            return None;
        }
        let events = self.events();
        let mut phonies = Vec::new();
        for index in (0..at.min(events.len())).rev() {
            let event = &events[index];
            if event.description == "--"
                && event.player == player
                && index > 0
                && events[index - 1].player == player
            {
                phonies.push(index - 1);
            }
            // Before this event they held none: the phonies before it were
            // played out.
            if known(index).is_empty() {
                break;
            }
        }
        phonies.reverse();
        Some(PhonyTilesHeld {
            player,
            tiles,
            phonies,
        })
    }

    /// The note on event `index` (counted from 0), if any.
    pub fn note(&self, index: usize) -> &str {
        index
            .checked_add(1)
            .and_then(|position| self.positions.get(position))
            .map_or("", |snapshot| snapshot.note.as_str())
    }

    /// The events, for the history: who moved, the rack, the move as
    /// recorded, its score and the running total.
    ///
    /// Each event names its player by nickname: a phony taken off or a
    /// challenge bonus belongs to the player who made the play, not the one
    /// on turn.
    pub fn events(&self) -> Vec<EventSummary> {
        let nicknames: Vec<(usize, &str)> = self
            .gcg
            .lines()
            .filter_map(|line| {
                let mut words = line.split_whitespace();
                let player = match words.next()? {
                    "#player1" => 0,
                    "#player2" => 1,
                    _ => return None,
                };
                Some((player, words.next()?))
            })
            .collect();
        self.gcg
            .lines()
            .filter(|line| line.starts_with('>'))
            .enumerate()
            .map(|(index, line)| {
                let nickname = line[1..].split(':').next().unwrap_or("");
                let player = nicknames
                    .iter()
                    .find(|(_, name)| *name == nickname)
                    .map(|(player, _)| *player)
                    .unwrap_or_else(|| {
                        self.positions
                            .get(index)
                            .map_or(0, |snapshot| snapshot.on_turn.min(1))
                    });
                EventSummary::from_gcg_line(line, player)
            })
            .collect()
    }
}

/// Tiles a player holds that a phony they took back showed
/// ([`GameRecord::phony_tiles_held`]).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct PhonyTilesHeld {
    pub player: usize,
    /// The tiles, as letters (`?` a blank).
    pub tiles: Vec<String>,
    /// The events of the phonies that showed them, oldest first: each the
    /// play, followed by its `--`.
    pub phonies: Vec<usize>,
}

/// How a GCG writes a rack tile it doesn't know (`DEOR___`).
const UNKNOWN_TILE: &str = "_";

/// One event of a game, as the history shows it.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct EventSummary {
    pub player: usize,
    /// The rack the player held, when recorded: a tile the record doesn't
    /// know is `_`.
    pub rack: String,
    /// The move as recorded: `8D RETAINS`, `-ABC` (exchange), `-` (pass),
    /// `--` (a phony taken off), `(challenge)`, `(AEI)` (tiles left at the
    /// end).
    pub description: String,
    pub score: i32,
    pub total: i32,
}

impl EventSummary {
    /// Whether the record doesn't fully know the rack the move was made
    /// from: some of its tiles are `_`, or the move is an exchange recorded
    /// by its count alone (`-5`). Analysis has no rack to grade it from.
    pub fn rack_is_unknown(&self) -> bool {
        self.rack.contains(UNKNOWN_TILE)
            || self.description.strip_prefix('-').is_some_and(|thrown| {
                !thrown.is_empty() && thrown.chars().all(|c| c.is_ascii_digit())
            })
    }

    fn from_gcg_line(line: &str, player: usize) -> EventSummary {
        let body = line.split_once(':').map_or("", |(_, body)| body);
        let tokens: Vec<&str> = body.split_whitespace().collect();
        let number = |token: Option<&&str>| {
            token
                .map(|token| token.trim_start_matches('+'))
                .and_then(|token| token.parse::<i32>().ok())
                .unwrap_or(0)
        };
        let count = tokens.len();
        let total = number(tokens.last());
        let score = if count >= 2 {
            number(tokens.get(count - 2))
        } else {
            0
        };
        let middle: &[&str] = if count >= 2 {
            &tokens[..count - 2]
        } else {
            &[]
        };
        let (rack, description) = match middle.first() {
            Some(first) if !first.starts_with('(') && middle.len() > 1 => {
                (first.to_string(), middle[1..].join(" "))
            }
            _ => (String::new(), middle.join(" ")),
        };
        EventSummary {
            player,
            rack,
            description,
            score,
            total,
        }
    }
}

/// The tiles on `after`'s board that weren't on `before`'s, as rack letters
/// (`?` a blank).
/// The tiles a full rack holds: a play that places them all is a bingo.
const FULL_RACK: usize = 7;

fn placed_tiles(before: &Position, after: &Position) -> Vec<String> {
    let mut placed = Vec::new();
    for (row, squares) in after.board.iter().enumerate() {
        for (col, square) in squares.iter().enumerate() {
            let Some(tile) = square else {
                continue;
            };
            let was_empty = before
                .board
                .get(row)
                .and_then(|row| row.get(col))
                .is_none_or(|square| square.is_none());
            if was_empty {
                placed.push(if tile.blank {
                    "?".to_string()
                } else {
                    tile.letter.clone()
                });
            }
        }
    }
    placed
}

/// How a phony is penalised.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum ChallengeRule {
    Void,
    #[default]
    Single,
    Double,
    FivePerPlay,
    TenPerPlay,
    FivePerWord,
    TenPerWord,
}

impl ChallengeRule {
    pub fn wire_value(self) -> i32 {
        self as i32
    }
}

/// A change to a game, applied by the engine's game context.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(tag = "action", rename_all = "camelCase")]
pub enum GameAction {
    /// Records a move at event `at` with the player's rack, discarding any
    /// later events.
    Commit {
        at: usize,
        rack: String,
        #[serde(rename = "move")]
        mv: String,
        note: String,
    },
    /// Sets the note on the event before `at`.
    Note { at: usize, note: String },
    /// Challenges the last move: takes a phony off, else gives its player
    /// the challenge bonus, `bonus` points or by default the engine's (5).
    Challenge {
        at: usize,
        #[serde(default)]
        bonus: Option<u32>,
    },
    /// Starts a live game (D16): deals both racks from a shuffled bag, with
    /// `first` to move. The record then holds the on-turn player's rack in
    /// its GCG and both racks only in its last position.
    Deal { first: usize, seed: u32 },
    /// Plays `mv` (UCGI, as `Move::ucgi`) for `player` in a live game,
    /// drawing from the bag. Under any rule but `Void` a phony is played
    /// and then taken off by challenge, unless `unchallenged`, when the
    /// opponent lets it stand; under `Void` it is refused.
    LiveMove {
        player: usize,
        #[serde(rename = "move")]
        mv: String,
        rule: ChallengeRule,
        seed: u32,
        #[serde(default)]
        unchallenged: bool,
    },
    /// `player` challenges the other player's last play in a live game.
    LiveChallenge { player: usize, rule: ChallengeRule },
}

/// The result of a game action: the new record, any warning, and the score
/// of a committed move.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct GameUpdate {
    pub record: GameRecord,
    pub warning: String,
    pub score: i32,
}

/// A player named in a GCG header.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct HeaderPlayer {
    pub nickname: String,
    pub name: String,
}

/// What a GCG's header says, read before importing it (D52).
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct GcgHeader {
    pub lexicon: String,
    /// False when the GCG names no lexicon and `lexicon` is the fallback.
    pub lexicon_from_header: bool,
    pub players: [HeaderPlayer; 2],
    /// The variant the GCG names, "classic" when it names none, whether or
    /// not the engine plays it ([`crate::EngineCapabilities`] says).
    /// `None` from an engine that doesn't say.
    #[serde(default)]
    pub variant: Option<String>,
    /// The board the GCG names, when it isn't the standard 15×15 one.
    #[serde(default)]
    pub board: Option<HeaderBoard>,
}

/// The board a GCG's header names.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct HeaderBoard {
    /// The layout's name, as [`crate::LayoutInfo`] has it.
    pub name: String,
    /// Its rows; `None` when no layout of that name is in the data.
    #[serde(default)]
    pub dim: Option<usize>,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn summarizes_events() {
        let line = ">alice: AEINRST 8D RETAINS +66 66";
        let event = EventSummary::from_gcg_line(line, 0);
        assert_eq!(event.rack, "AEINRST");
        assert_eq!(event.description, "8D RETAINS");
        assert_eq!((event.score, event.total), (66, 66));
        let end = EventSummary::from_gcg_line(">bob: (AEI) +6 300", 1);
        assert_eq!(end.rack, "");
        assert_eq!(end.description, "(AEI)");
        let exchange = EventSummary::from_gcg_line(">bob: ABCDEFG -ABC +0 20", 1);
        assert_eq!(exchange.description, "-ABC");
        let phony = EventSummary::from_gcg_line(">bob: ABCDEFG -- -12 8", 1);
        assert_eq!((phony.description.as_str(), phony.score), ("--", -12));
        assert!(!event.rack_is_unknown() && !exchange.rack_is_unknown());
    }

    #[test]
    fn summarizes_events_with_unknown_tiles() {
        let partial = EventSummary::from_gcg_line(">Cheryl: DEOR___ E8 .ORED +16 16", 1);
        assert_eq!(partial.rack, "DEOR___");
        assert_eq!(partial.description, "E8 .ORED");
        assert!(partial.rack_is_unknown());
        let counted = EventSummary::from_gcg_line(">Cheryl: IO_____ -5 +0 182", 1);
        assert_eq!(
            (counted.rack.as_str(), counted.description.as_str()),
            ("IO_____", "-5")
        );
        assert!(counted.rack_is_unknown());
        let no_rack = EventSummary::from_gcg_line(">liana:  -2 +0 12", 0);
        assert_eq!(
            (no_rack.rack.as_str(), no_rack.description.as_str()),
            ("", "-2")
        );
        assert_eq!((no_rack.score, no_rack.total), (0, 12));
        assert!(no_rack.rack_is_unknown());
    }

    #[test]
    fn unknown_tiles_are_no_leave_and_no_move_to_grade() {
        let board = |row8: &str| {
            let mut rows = vec!["15"; 15];
            rows[7] = row8;
            rows.join("/")
        };
        let snapshot = |cgp: String, on_turn| PositionSnapshot {
            cgp,
            on_turn,
            owners: Vec::new(),
            note: String::new(),
            known: Default::default(),
            phonies: String::new(),
            board_score: None,
        };
        let empty = board("15");
        let played = board("3RAId8");
        let record = GameRecord {
            lexicon: "CSW24".into(),
            gcg: GameRecord::new_gcg("CSW24", ["Alice", "Bob"])
                + ">Alice: ADEIR__ 8D RAId +10 10\n"
                + ">Bob: BC_____ -5 +0 0\n",
            players: ["Alice".into(), "Bob".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: vec![
                snapshot(format!("{empty} ADEIR/ 0/0 0"), 0),
                snapshot(format!("{played} BC/ 0/10 0"), 1),
                snapshot(format!("{played} / 10/0 1"), 0),
            ],
        };
        // The unknown tiles aren't kept letters; the count alone keeps nothing
        // known.
        assert_eq!(record.leave_before(2, 0), ["D", "E"]);
        assert!(record.leave_before(2, 1).is_empty());
        // Neither move has a rack to grade it from, but an exchange still
        // says something about what was kept.
        assert_eq!(record.played_move(0), None);
        assert_eq!(record.played_move(1), None);
        assert_eq!(record.analyzed_move(0), None);
        assert!(record.infers_before(2));
    }

    #[test]
    fn a_leave_is_the_rack_less_what_went() {
        let board = |row8: &str| {
            let mut rows = vec!["15"; 15];
            rows[7] = row8;
            rows.join("/")
        };
        let snapshot = |cgp: String, on_turn| PositionSnapshot {
            cgp,
            on_turn,
            owners: Vec::new(),
            note: String::new(),
            known: Default::default(),
            phonies: String::new(),
            board_score: None,
        };
        let empty = board("15");
        let played = board("3RAId8");
        let gcg = GameRecord::new_gcg("CSW24", ["Alice", "Bob"])
            + ">Alice: ADEIRS? 8D RAId +10 10\n"
            + ">Bob: BCEFGHO -BCF +0 0\n";
        let record = GameRecord {
            lexicon: "CSW24".into(),
            gcg,
            players: ["Alice".into(), "Bob".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: vec![
                snapshot(format!("{empty} ADEIRS?/ 0/0 0"), 0),
                snapshot(format!("{played} BCEFGHO/ 0/10 0"), 1),
                snapshot(format!("{played} / 10/0 1"), 0),
            ],
        };
        assert_eq!(record.leave_before(2, 0), ["D", "E", "S"]);
        assert_eq!(record.leave_before(2, 1), ["E", "G", "H", "O"]);
        assert!(record.leave_before(0, 0).is_empty());
        // A phony taken off keeps the whole rack.
        let phony = GameRecord {
            gcg: GameRecord::new_gcg("CSW24", ["Alice", "Bob"])
                + ">Alice: ADEIRS? 8D RAId +10 10\n"
                + ">Alice: ADEIRS? -- -10 0\n",
            ..record
        };
        assert_eq!(phony.leave_before(2, 0).len(), 7);
    }

    #[test]
    fn a_sim_infers_only_from_a_move_that_kept_tiles() {
        let board = |row8: &str| {
            let mut rows = vec!["15"; 15];
            rows[7] = row8;
            rows.join("/")
        };
        let snapshot = |cgp: String, on_turn| PositionSnapshot {
            cgp,
            on_turn,
            owners: Vec::new(),
            note: String::new(),
            known: Default::default(),
            phonies: String::new(),
            board_score: None,
        };
        let empty = board("15");
        let bingo = board("3RETAINS5");
        let record = |gcg_moves: &str, after: &str| GameRecord {
            lexicon: "CSW24".into(),
            gcg: GameRecord::new_gcg("CSW24", ["Alice", "Bob"]) + gcg_moves,
            players: ["Alice".into(), "Bob".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: vec![
                snapshot(format!("{empty} AEINRST/ 0/0 0"), 0),
                snapshot(format!("{after} / 0/66 0"), 1),
            ],
        };
        // Nothing to infer from at the game's first move, nor from a bingo.
        let bingoed = record(">Alice: AEINRST 8D RETAINS +66 66\n", &bingo);
        assert!(!bingoed.infers_before(0));
        assert!(!bingoed.infers_before(1));
        // A play that kept tiles, an exchange and a pass leave something.
        let kept = record(">Alice: AEINRST 8D RET +6 6\n", &board("3RET9"));
        assert!(kept.infers_before(1));
        let exchanged = record(">Alice: AEINRST -AE +0 0\n", &empty);
        assert!(exchanged.infers_before(1));
        let passed = record(">Alice: AEINRST - +0 0\n", &empty);
        assert!(passed.infers_before(1));
    }

    #[test]
    fn tiles_a_phony_showed_are_held_until_played() {
        let snapshot = |on_turn, known: &str| PositionSnapshot {
            cgp: String::new(),
            on_turn,
            owners: Vec::new(),
            note: String::new(),
            known: [String::new(), known.to_string()],
            phonies: String::new(),
            board_score: None,
        };
        let gcg = GameRecord::new_gcg("NWL23", ["Alice", "Bob"])
            + ">Alice: AELNRST 8H ANT +6 6\n"
            + ">Bob: AGIOTXY 9D GOATI +9 9\n"
            + ">Bob: AGIOTXY -- -9 0\n"
            + ">Alice: EELRSUW I6 RU.E +6 12\n"
            + ">Bob: AGIOTXY K5 TAXI +26 26\n"
            + ">Alice: DEILSWZ - +0 12\n"
            + ">Bob: DEGNOOY L4 GO +8 34\n";
        let record = GameRecord {
            lexicon: "NWL23".into(),
            gcg,
            players: ["Alice".into(), "Bob".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: vec![
                snapshot(0, ""),
                snapshot(1, ""),
                snapshot(0, ""),
                snapshot(0, "AGIOT"),
                snapshot(1, "AGIOT"),
                snapshot(0, "GO"),
                snapshot(1, "GO"),
                snapshot(0, ""),
            ],
        };
        // On the board, unchallenged: nothing known yet.
        assert_eq!(record.phony_tiles_held(2, 1), None);
        // Taken back: all five, from the play at event 1.
        let held = record.phony_tiles_held(3, 1).unwrap();
        assert_eq!(held.tiles, ["A", "G", "I", "O", "T"]);
        assert_eq!(held.phonies, [1]);
        assert_eq!(record.phony_tiles_held(3, 0), None);
        // After TAXI, the two still held, from the same phony.
        let later = record.phony_tiles_held(6, 1).unwrap();
        assert_eq!(later.tiles, ["G", "O"]);
        assert_eq!(later.phonies, [1]);
        // Played out: back to nothing known.
        assert_eq!(record.phony_tiles_held(7, 1), None);
    }

    #[test]
    fn events_belong_to_the_named_player() {
        let snapshot = |on_turn| PositionSnapshot {
            cgp: String::new(),
            on_turn,
            owners: Vec::new(),
            note: String::new(),
            known: Default::default(),
            phonies: String::new(),
            board_score: None,
        };
        let gcg = GameRecord::new_gcg("CSW24", ["Alice", "MAGPIE"])
            + ">Alice: AADMNST 8D TSNMD +18 18\n"
            + ">Alice: AADMNST -- -18 0\n"
            + ">MAGPIE: DFGLNOP 8D PLONGD +26 26\n";
        let record = GameRecord {
            lexicon: "CSW24".into(),
            gcg,
            players: ["Alice".into(), "MAGPIE".into()],
            ended: false,
            played_out: false,
            layout: None,
            positions: vec![snapshot(0), snapshot(1), snapshot(1), snapshot(0)],
        };
        let players: Vec<usize> = record.events().iter().map(|event| event.player).collect();
        assert_eq!(players, [0, 0, 1]);
    }

    #[test]
    fn a_misscored_play_keeps_its_recorded_score_and_the_boards() {
        // As the engine sends a game: the misscored play's position has the
        // board's score; the GCG, the recorded one and the totals from it.
        let json = r##"{"lexicon":"CSW24","players":["Alice","Bob"],"ended":false,
            "gcg":"#player1 Alice Alice\n#player2 Bob Bob\n>Alice: ADDIRT? 8D TRIAD +23 23\n>Bob: ABCDEFG -ABC +0 0\n",
            "positions":[{"cgp":"","onTurn":0,"owners":[],"phonies":""},
              {"cgp":"","onTurn":1,"owners":[],"phonies":"","boardScore":24},
              {"cgp":"","onTurn":0,"owners":[],"phonies":""}]}"##;
        let record: GameRecord = serde_json::from_str(json).unwrap();
        assert_eq!(record.board_score(0), Some(24));
        assert_eq!(record.board_score(1), None);
        assert_eq!(record.board_score(5), None);
        let events = record.events();
        assert_eq!((events[0].score, events[0].total), (23, 23));
        // Written back without a board score where there is none.
        let written = serde_json::to_string(&record).unwrap();
        assert_eq!(written.matches("boardScore").count(), 1);
    }
}
