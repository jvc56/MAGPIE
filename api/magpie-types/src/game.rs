use crate::position::{Position, PositionError};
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
    /// `positions[0]` is the start; `positions[n]` follows the n-th event.
    pub positions: Vec<PositionSnapshot>,
}

impl GameRecord {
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

    /// The note on event `index` (counted from 0), if any.
    pub fn note(&self, index: usize) -> &str {
        self.positions
            .get(index + 1)
            .map_or("", |snapshot| snapshot.note.as_str())
    }

    /// The GCG's event lines (`>name: …`), one per event, for the history.
    pub fn event_lines(&self) -> Vec<&str> {
        self.gcg
            .lines()
            .filter(|line| line.starts_with('>'))
            .collect()
    }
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
    /// Challenges the last move.
    Challenge { at: usize },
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
}
