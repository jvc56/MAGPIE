//! Games to come back to (D18): the recent games, which are the games the
//! app showed before another replaced them, and examples to try the
//! analyses on. The Open dialog lists both.

use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::GameRecord;
use serde::{Deserialize, Serialize};

/// Where the recent games are kept, beside the settings (D45).
const RECENT: &str = "recent.json";
/// The recent games kept, newest first.
const RECENT_LIMIT: usize = 10;

/// A game the app showed, and the turn it showed.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct RecentGame {
    pub players: [String; 2],
    pub lexicon: String,
    pub gcg: String,
    pub cursor: usize,
    pub events: usize,
    /// The scores at that turn, first player first ("140–209").
    #[serde(default)]
    pub score: String,
    /// When it was put aside, in milliseconds since the Unix epoch.
    pub saved_ms: f64,
}

impl RecentGame {
    pub fn title(&self) -> String {
        format!("{} vs {}", self.players[0], self.players[1])
    }

    pub fn detail(&self) -> String {
        let date: String = crate::diagnostics::iso_time(self.saved_ms)
            .chars()
            .take(10)
            .collect();
        format!(
            "{} · turn {} of {} · {} · {date}",
            self.lexicon,
            self.cursor.min(self.events) + 1,
            self.events + 1,
            self.score
        )
    }
}

/// A position to try, as a CGP (the player on turn's rack and score first).
pub struct Example {
    pub title: &'static str,
    pub detail: &'static str,
    pub lexicon: &'static str,
    pub cgp: &'static str,
}

pub const EXAMPLES: [Example; 4] = [
    Example {
        title: "An opening rack",
        detail: "Empty board: Generate, then Simulate to see where the static ranking goes wrong.",
        lexicon: "CSW24",
        cgp: "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 ADEIOQT/ 0/0 0",
    },
    Example {
        title: "A mid-game bingo rack",
        detail: "Behind by 69 with AEILPST: which bingo, if any, keeps the board right?",
        lexicon: "CSW24",
        cgp: "15/8U6/8N6/8I1DOGGY/4DAINTIER3/8I1C4/2DEFO2E1R4/3WAITES1INION/2GEE5a4/2U7L4/2R7S4/2U12/15/15/15 AEILPST/ 140/209 0",
    },
    Example {
        title: "A pre-endgame",
        detail: "One tile in the bag: Solve pre-endgame checks every draw.",
        lexicon: "CSW24",
        cgp: "9A4D/8UH4A/4R3NA4V/3VOLK1I1DOGGY/4DAINTIER1O1/8I1C2X1/2DEFO2E1R1Q2/B2WAITES1INION/O1GEE2P2a4/AYU2ZEIN1L4/BUR1JOWL2S4/1MU4A7/7T7/7E7/ExPIATES7 EMNORST/ 433/393 0",
    },
    Example {
        title: "An endgame",
        detail: "The bag is empty and the opponent holds F: Solve endgame finds the best sequence.",
        lexicon: "CSW24",
        cgp: "9A4D/8UH4A/4R3NA4V/3VOLK1I1DOGGY/4DAINTIER1O1/8I1C2X1/2DEFO2E1R1Q2/B2WAITES1INION/O1GEE2P2a4/AYU2ZEIN1L4/BUR1JOWL2S4/1MU4A7/7TORMENTS/7E7/ExPIATES7 ACEHLRT/F 393/505 0",
    },
];

pub fn load_recent() -> Vec<RecentGame> {
    crate::platform::load_text(RECENT)
        .and_then(|text| serde_json::from_str(&text).ok())
        .unwrap_or_default()
}

/// `game` first, without an older copy of it, within the limit.
fn with_recent(mut recent: Vec<RecentGame>, game: RecentGame) -> Vec<RecentGame> {
    recent.retain(|kept| kept.gcg != game.gcg);
    recent.insert(0, game);
    recent.truncate(RECENT_LIMIT);
    recent
}

impl AppState {
    /// Keeps the game shown among the recent games, as another replaces it.
    /// An empty game isn't worth keeping.
    pub(crate) fn remember_recent(mut self) {
        let Some(record) = self.record.read().clone() else {
            return;
        };
        if record.event_count() == 0 && !record.gcg.contains("\n#cgp ") {
            return;
        }
        let score = self
            .position()
            .map(|position| format!("{}–{}", position.scores[0], position.scores[1]))
            .unwrap_or_default();
        let game = RecentGame {
            score,
            players: record.players.clone(),
            lexicon: record.lexicon.clone(),
            events: record.event_count(),
            gcg: record.gcg,
            cursor: *self.cursor.read(),
            saved_ms: crate::platform::now_ms(),
        };
        let recent = with_recent(self.recent.read().clone(), game);
        if let Ok(text) = serde_json::to_string(&recent) {
            crate::platform::save_text(RECENT, &text);
        }
        self.recent.set(recent);
    }

    /// Reopens a recent game at the turn it showed.
    pub fn open_recent(mut self, game: RecentGame) {
        let Some(engine) = self.engine() else { return };
        self.stop_analysis();
        self.busy.set(true);
        spawn_forever(async move {
            match engine.import_gcg(&game.gcg, &game.lexicon, None).await {
                Ok(record) => {
                    self.play.set(None);
                    let cursor = game.cursor.min(record.event_count());
                    self.show_new_record(record, cursor);
                    self.dialog.set(None);
                }
                Err(error) => self.gcg_error.set(Some(error.to_string())),
            }
            self.busy.set(false);
        });
    }

    /// Opens an example as a game that starts there.
    pub fn open_example(mut self, example: &'static Example) {
        let Some(engine) = self.engine() else { return };
        let players = self.settings.read().players.clone();
        self.stop_analysis();
        self.busy.set(true);
        spawn_forever(async move {
            let gcg = GameRecord::gcg_from_position(
                example.cgp,
                example.lexicon,
                [players[0].as_str(), players[1].as_str()],
            );
            match engine.import_gcg(&gcg, example.lexicon, None).await {
                Ok(record) => {
                    self.play.set(None);
                    self.show_new_record(record, 0);
                    self.dialog.set(None);
                }
                Err(error) => self.gcg_error.set(Some(error.to_string())),
            }
            self.busy.set(false);
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn game(gcg: &str) -> RecentGame {
        RecentGame {
            players: ["A".into(), "B".into()],
            lexicon: "CSW24".into(),
            gcg: gcg.into(),
            cursor: 0,
            events: 0,
            score: String::new(),
            saved_ms: 0.0,
        }
    }

    #[test]
    fn keeps_each_game_once_newest_first() {
        let mut recent = Vec::new();
        for index in 0..12 {
            recent = with_recent(recent, game(&format!("game {index}")));
        }
        recent = with_recent(recent, game("game 5"));
        assert_eq!(recent.len(), RECENT_LIMIT);
        assert_eq!(recent[0].gcg, "game 5");
        assert_eq!(recent[1].gcg, "game 11");
        assert_eq!(recent.iter().filter(|kept| kept.gcg == "game 5").count(), 1);
    }

    #[test]
    fn examples_fill_the_board_and_both_racks_fields() {
        for example in &EXAMPLES {
            let fields: Vec<&str> = example.cgp.split_whitespace().collect();
            assert_eq!(fields.len(), 4, "{}", example.title);
            assert_eq!(fields[0].split('/').count(), 15, "{}", example.title);
        }
    }
}
