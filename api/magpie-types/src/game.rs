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
        index
            .checked_add(1)
            .and_then(|position| self.positions.get(position))
            .map_or("", |snapshot| snapshot.note.as_str())
    }

    /// The events, for the history: who moved, the rack, the move as
    /// recorded, its score and the running total.
    pub fn events(&self) -> Vec<EventSummary> {
        self.gcg
            .lines()
            .filter(|line| line.starts_with('>'))
            .enumerate()
            .map(|(index, line)| {
                let player = self
                    .positions
                    .get(index)
                    .map_or(0, |snapshot| snapshot.on_turn.min(1));
                EventSummary::from_gcg_line(line, player)
            })
            .collect()
    }
}

/// One event of a game, as the history shows it.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct EventSummary {
    pub player: usize,
    /// The rack the player held, when recorded.
    pub rack: String,
    /// The move as recorded: `8D RETAINS`, `-ABC` (exchange), `-` (pass),
    /// `--` (a phony taken off), `(challenge)`, `(AEI)` (tiles left at the
    /// end).
    pub description: String,
    pub score: i32,
    pub total: i32,
}

impl EventSummary {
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
    }
}
