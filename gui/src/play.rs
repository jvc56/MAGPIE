//! Untimed play against MAGPIE (D16): the human's moves and challenges go
//! in live, and MAGPIE answers within a seconds-per-move budget, simming
//! without inference (D47), or solving the pre-endgame or endgame.

use crate::state::{AnalysisKind, AppState};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    split_letters, AnalysisEvent, AnalysisRequest, ChallengeRule, EndgameParams, GameAction,
    GameRecord, GenOpts, PegParams, SimParams,
};
use serde::{Deserialize, Serialize};

/// The longest MAGPIE sims a move, whatever the per-move budget (D16, as
/// the current web UI's untimed play).
const SIM_SECONDS_CEILING: u64 = 10;

/// A game against MAGPIE: who the human is, and the challenge rule.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
pub struct PlaySession {
    /// The human's seat: 0 moves first.
    pub human: usize,
    pub rule: ChallengeRule,
}

impl PlaySession {
    pub fn computer(&self) -> usize {
        1 - self.human
    }
}

/// Who moves first in a new game against MAGPIE.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum Seat {
    #[default]
    First,
    Second,
    Random,
}

impl AppState {
    /// The game against MAGPIE, if one is on.
    pub fn session(&self) -> Option<PlaySession> {
        *self.play.read()
    }

    /// Whether it is the human's turn to move, at the end of a live game.
    pub fn human_to_move(&self) -> bool {
        let Some(session) = self.session() else {
            return false;
        };
        let record = self.record.read();
        let Some(record) = record.as_ref() else {
            return false;
        };
        !record.ended
            && *self.cursor.read() == record.event_count()
            && record
                .position(record.event_count())
                .is_ok_and(|position| position.on_turn == session.human)
    }

    /// Starts a game against MAGPIE with the New game settings: deals, and
    /// lets MAGPIE move if it goes first.
    pub fn start_play(mut self) {
        let Some(engine) = self.engine() else { return };
        let settings = self.settings.read().clone();
        let human = match settings.seat {
            Seat::First => 0,
            Seat::Second => 1,
            Seat::Random => (crate::platform::random_seed() & 1) as usize,
        };
        let human_name = if settings.players[0].trim().is_empty() {
            "You".to_string()
        } else {
            settings.players[0].trim().to_string()
        };
        if crate::state::same_player_names(&human_name, "MAGPIE") {
            self.report("MAGPIE is the computer's name: pick another for yourself.");
            return;
        }
        let mut names = [human_name.as_str(), "MAGPIE"];
        if human == 1 {
            names.swap(0, 1);
        }
        let names = [names[0].to_string(), names[1].to_string()];
        let session = PlaySession {
            human,
            rule: settings.rule_for(&settings.lexicon),
        };
        self.stop_analysis();
        self.busy.set(true);
        spawn_forever(async move {
            let dealt = async {
                let record = engine
                    .new_game(&settings.lexicon, [names[0].as_str(), names[1].as_str()])
                    .await?;
                let seed = crate::platform::random_seed();
                engine
                    .apply(&record, &GameAction::Deal { first: 0, seed })
                    .await
            };
            match dealt.await {
                Ok(update) => {
                    self.play.set(Some(session));
                    let end = update.record.event_count();
                    self.show_new_record(update.record, end);
                    self.busy.set(false);
                    self.after_live_turn();
                }
                Err(error) => {
                    self.busy.set(false);
                    self.report(error);
                }
            }
        });
    }

    /// Plays the human's move (UCGI or typed) in the game against MAGPIE.
    pub fn play_human_move(self, mv: String) {
        let Some(session) = self.session() else {
            return;
        };
        if !self.human_to_move() {
            let at_end = self
                .record
                .read()
                .as_ref()
                .is_some_and(|record| *self.cursor.read() == record.event_count());
            self.report(if at_end {
                "It's MAGPIE's turn."
            } else {
                "Go to the current turn (End) to play."
            });
            return;
        }
        self.live_move(session.human, mv);
    }

    /// Challenges MAGPIE's last play.
    pub fn challenge_live(mut self) {
        let Some(session) = self.session() else {
            return;
        };
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        if !self.human_to_move() {
            self.report("You can challenge MAGPIE's play on your turn.");
            return;
        }
        self.busy.set(true);
        spawn_forever(async move {
            let action = GameAction::LiveChallenge {
                player: session.human,
                rule: session.rule,
            };
            match engine.apply(&record, &action).await {
                Ok(update) => {
                    let warning = update.warning.trim().to_string();
                    let end = update.record.event_count();
                    self.set_record(update.record, end);
                    if !warning.is_empty() {
                        self.warn(warning);
                    }
                    self.busy.set(false);
                    self.after_live_turn();
                }
                Err(error) => {
                    self.busy.set(false);
                    self.report(error);
                }
            }
        });
    }

    fn live_move(mut self, player: usize, mv: String) {
        let Some(session) = self.session() else {
            return;
        };
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        self.stop_analysis();
        self.busy.set(true);
        spawn_forever(async move {
            let action = GameAction::LiveMove {
                player,
                mv,
                rule: session.rule,
                seed: crate::platform::random_seed(),
            };
            match engine.apply(&record, &action).await {
                Ok(update) => {
                    // MAGPIE challenges every phony off.
                    let mut warning = update.warning.trim().to_string();
                    if player == session.human && !warning.is_empty() {
                        warning = format!("MAGPIE challenged your play off. {warning}");
                    }
                    let end = update.record.event_count();
                    self.set_record(update.record, end);
                    if !warning.is_empty() {
                        self.warn(warning);
                    }
                    self.busy.set(false);
                    self.after_live_turn();
                }
                Err(error) => {
                    self.busy.set(false);
                    self.report(error);
                }
            }
        });
    }

    /// After any live turn: MAGPIE moves if it is on turn, and a finished
    /// game says who won.
    pub(crate) fn after_live_turn(self) {
        let Some(session) = self.session() else {
            return;
        };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let at = record.event_count();
        let Ok(position) = record.position(at) else {
            return;
        };
        if record.ended {
            let [first, second] = position.scores;
            let human = position.scores[session.human];
            let computer = position.scores[session.computer()];
            let outcome = if human > computer {
                "You won"
            } else if human < computer {
                "MAGPIE won"
            } else {
                "A tie"
            };
            self.note(format!("Game over. {outcome}, {first}–{second}."));
            return;
        }
        if position.on_turn == session.computer() {
            self.computer_turn(record, session);
        }
    }

    /// Chooses MAGPIE's move off the panel and plays it.
    fn computer_turn(mut self, record: GameRecord, session: PlaySession) {
        let Some(engine) = self.engine() else { return };
        let at = record.event_count();
        let Ok(position) = record.position(at) else {
            return;
        };
        let rack = position.racks[session.computer()].concat();
        let budget = self.settings.read().computer_seconds.max(1);
        let bag = self.distribution.read().as_ref().map(|distribution| {
            let unseen: u32 = distribution
                .unseen(&position, &split_letters(&rack))
                .iter()
                .map(|(_, count)| count)
                .sum();
            unseen.saturating_sub(7)
        });
        // MAGPIE keeps settings between analyses: its own moves set the
        // defaults again, whatever the analysis tabs' settings are.
        let defaults = crate::state::Settings::default();
        let request = match bag {
            Some(0) => AnalysisRequest::Endgame(EndgameParams {
                seconds: budget,
                rack: Some(rack.clone()),
                lines: 1,
                options: defaults.engine_options(AnalysisKind::Endgame),
                ..EndgameParams::default()
            }),
            Some(1..=4) => AnalysisRequest::Peg(PegParams {
                seconds: budget,
                rack: Some(rack.clone()),
                outcomes: Some(false),
                options: defaults.engine_options(AnalysisKind::Peg),
                ..PegParams::default()
            }),
            _ => AnalysisRequest::Sim(SimParams {
                plies: 2,
                seconds: budget.min(SIM_SECONDS_CEILING),
                num_plays: 15,
                seed: crate::platform::random_seed() as u64,
                rack: Some(rack.clone()),
                inference: Some(false),
                options: defaults.engine_options(AnalysisKind::Sim),
                ..SimParams::default()
            }),
        };
        self.thinking.set(true);
        self.heat_source.set(None);
        spawn_forever(async move {
            let handle = engine.analyze(&record, at, &request);
            let events = handle.events();
            let mut best = None;
            while let Ok(event) = events.recv().await {
                let snapshot = match &event {
                    AnalysisEvent::Finished(result) => Some(&result.snapshot),
                    AnalysisEvent::Stopped(Some(result)) => Some(&result.snapshot),
                    _ => None,
                };
                if let Some(snapshot) = snapshot {
                    best = snapshot
                        .plays
                        .first()
                        .map(|play| play.mv.ucgi.clone())
                        .or_else(|| {
                            let line = snapshot.endgame.as_ref()?.lines.first()?;
                            Some(line.moves.first()?.mv.ucgi.clone())
                        })
                        .or_else(|| Some(snapshot.peg.as_ref()?.plays.first()?.mv.ucgi.clone()));
                }
                if event.is_final() {
                    break;
                }
            }
            // A failed search still moves: the best play by static equity.
            if best.is_none() {
                let opts = GenOpts {
                    rack: Some(rack),
                    count: 1,
                };
                best = engine
                    .generate(&record, at, &opts)
                    .await
                    .ok()
                    .and_then(|moves| moves.first().map(|mv| mv.ucgi.clone()));
            }
            self.thinking.set(false);
            // The human may have left the game while MAGPIE thought.
            let still_this_game =
                self.session() == Some(session) && self.record.read().as_ref() == Some(&record);
            match best {
                Some(mv) if still_this_game => self.live_move(session.computer(), mv),
                Some(_) => {}
                None => self.report("MAGPIE couldn't find a move."),
            }
        });
    }
}
