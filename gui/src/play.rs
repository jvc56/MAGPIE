//! Untimed play against MAGPIE (D16): the human's moves and challenges go
//! in live, and MAGPIE answers as Analyze game searches a turn (or with
//! search settings of its own): a sim with the Simulation settings, or the
//! pre-endgame or endgame solved.

use crate::state::{AnalysisKind, AppState};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    split_letters, AnalysisEvent, AnalysisRequest, ChallengeRule, GameAction, GameRecord, GenOpts,
};
use serde::{Deserialize, Serialize};

/// How often MAGPIE's clock moves on while it thinks, in milliseconds.
const THINKING_TICK_MS: u64 = 200;

/// What MAGPIE's search for its move is doing, for the Engine panel's
/// MAGPIE tab and the status bar.
#[derive(Clone, Debug, PartialEq)]
pub struct Thinking {
    /// Sim, PEG or Endgame.
    pub kind: AnalysisKind,
    /// When it started (`platform::now_ms`), which tells one search from
    /// the next.
    pub started_ms: f64,
    /// Seconds since it started, as of its last progress.
    pub elapsed: f64,
    /// Its time limit, in seconds; 0 for none.
    pub budget: u64,
    /// Tiles in the bag, when known.
    pub bag: Option<u32>,
    /// A sim's plays, plies, whether it infers the opponent's rack first
    /// and uses RLAMC, and its iterations so far.
    pub plays: u32,
    pub plies: u32,
    pub infers: bool,
    pub rlamc: bool,
    pub iterations: u64,
    /// What it searches later in the game, and in how long.
    pub later: Option<String>,
    /// A PEG or endgame's depth searched, and a PEG stage's plays solved,
    /// of how many.
    pub depth: Option<i32>,
    pub solved: Option<(u32, u32)>,
}

impl Thinking {
    /// What it does, in a word: "simming", "pre-endgame", "endgame".
    pub fn doing(&self) -> &'static str {
        match self.kind {
            AnalysisKind::Endgame => "endgame",
            AnalysisKind::Peg => "pre-endgame",
            _ => "simming",
        }
    }

    /// The share of its time limit used, from 0 to 1; none with no limit.
    pub fn share(&self) -> Option<f64> {
        (self.budget > 0).then(|| (self.elapsed / self.budget as f64).clamp(0.0, 1.0))
    }

    /// Takes in a snapshot's progress.
    fn take(&mut self, snapshot: &magpie_client::types::AnalysisSnapshot) {
        self.elapsed = (crate::platform::now_ms() - self.started_ms) / 1000.0;
        self.iterations = snapshot.iterations;
        if let Some(peg) = &snapshot.peg {
            self.depth = (peg.depth > 0).then_some(peg.depth);
            self.solved = (peg.total > 0).then_some((peg.completed, peg.total));
        }
        if let Some(endgame) = &snapshot.endgame {
            self.depth = (endgame.depth > 0).then_some(endgame.depth);
        }
    }
}

/// "in up to 30 s", or "with no time limit" for 0.
fn within(seconds: u64) -> String {
    if seconds == 0 {
        "with no time limit".to_string()
    } else {
        format!("in up to {seconds} s")
    }
}

/// What MAGPIE searches later in the game than a search of `kind`, by
/// `search`: the pre-endgame solved, then the endgame.
fn later_searches(kind: AnalysisKind, search: &crate::state::TurnSearch) -> Option<String> {
    let peg_max = search.peg_max_bag.min(crate::game_analysis::PEG_MAX_BAG);
    let endgame = format!(
        "with the bag empty, it solves the endgame {}",
        within(search.endgame_seconds)
    );
    let peg = match peg_max {
        0 => None,
        1 => Some(format!(
            "with 1 tile in the bag, it solves the pre-endgame {}",
            within(search.peg_seconds.max(1))
        )),
        most => Some(format!(
            "with 1 to {most} tiles in the bag, it solves the pre-endgame {}",
            within(search.peg_seconds.max(1))
        )),
    };
    match (kind, peg) {
        (AnalysisKind::Endgame, _) => None,
        (AnalysisKind::Sim, Some(peg)) => Some(format!("Later: {peg}, and {endgame}.")),
        _ => Some(format!("Later: {endgame}.")),
    }
}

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

/// An exchange as the human playing MAGPIE sees MAGPIE's: how many tiles,
/// not which (`exch 3` for `-AEI`). `None` for any other move.
pub fn private_exchange(description: &str) -> Option<String> {
    let tiles = description.trim().strip_prefix('-')?;
    if tiles.is_empty() || tiles.starts_with('-') {
        return None;
    }
    Some(format!("exch {}", split_letters(tiles).len()))
}

impl AppState {
    /// The seat of MAGPIE in the game against it, when its racks (and
    /// what it exchanges) are hidden, as they are unless the settings
    /// show them.
    pub fn hidden_magpie_seat(&self) -> Option<usize> {
        self.session()
            .filter(|_| !self.settings.read().magpie_racks)
            .map(|session| session.computer())
    }

    /// The game against MAGPIE, if one is on.
    /// The game against MAGPIE being played, if one is: once the game is
    /// over it is a game like any other, to analyze or edit, whatever
    /// session it kept (one reopened from a tab or the autosave).
    pub fn session(&self) -> Option<PlaySession> {
        let session = (*self.play.read())?;
        let over = self
            .record
            .read()
            .as_ref()
            .is_some_and(|record| record.ended || record.played_out);
        (!over).then_some(session)
    }

    /// Whether a game against MAGPIE is being played: on, and not over.
    pub fn playing_magpie(&self) -> bool {
        self.session().is_some()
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
        // The next game against MAGPIE has the human move the other way
        // round by default.
        let next = match settings.seat {
            Seat::First => Seat::Second,
            Seat::Second => Seat::First,
            Seat::Random => Seat::Random,
        };
        self.settings.write().seat = next;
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
                    // The board takes the keys, to type the first move on.
                    spawn_forever(async {
                        crate::platform::sleep_ms(30).await;
                        document::eval("document.querySelector('.board-frame')?.focus()");
                    });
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

    /// After any live turn: MAGPIE moves if it is on turn. A finished game
    /// is a game like any other; its scores say who won.
    pub(crate) fn after_live_turn(mut self) {
        // The session as it was, the game just over too.
        let Some(session) = *self.play.read() else {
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
            // The game is over: it is a game like any other now, to
            // analyze, edit or annotate, with MAGPIE's racks shown.
            self.play.set(None);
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
        let bag = self.distribution.read().as_ref().map(|distribution| {
            let unseen: u32 = distribution
                .unseen(&position, &split_letters(&rack))
                .iter()
                .map(|(_, count)| count)
                .sum();
            unseen.saturating_sub(7)
        });
        // As Analyze game searches a turn, or as MAGPIE's own settings say;
        // an unknown bag is simmed, as a full one.
        let settings = self.settings.read().clone();
        let search = settings.magpie_turn_search();
        let bag_or_full = bag.unwrap_or(u32::MAX);
        let kind = search.kind(bag_or_full);
        let mut request = crate::game_analysis::search_request(
            &settings,
            &search,
            crate::game_analysis::TurnSearchOf {
                kind,
                bag: bag_or_full,
                rack: Some(rack.clone()),
                played: None,
                adjustments: Vec::new(),
                seed: crate::platform::random_seed() as u64,
            },
        );
        // It needs only its best move.
        match &mut request {
            AnalysisRequest::Endgame(params) => params.lines = 1,
            AnalysisRequest::Peg(params) => params.outcomes = Some(false),
            _ => {}
        }
        self.thinking.set(true);
        self.magpie_thinking.set(Some(Thinking {
            kind,
            started_ms: crate::platform::now_ms(),
            elapsed: 0.0,
            budget: search.seconds(kind, bag_or_full),
            bag,
            plays: settings.plays_for(bag),
            plies: settings.plies,
            // Nothing to infer from before the human's first move.
            infers: kind == AnalysisKind::Sim && settings.sim_infer && bag != Some(0) && at > 0,
            rlamc: kind == AnalysisKind::Sim && search.rlamc_at(bag_or_full),
            later: later_searches(kind, &search),
            iterations: 0,
            depth: None,
            solved: None,
        }));
        self.heat_source.set(None);
        // Its clock, for the MAGPIE tab and the status bar, between the
        // engine's reports.
        let started = self
            .magpie_thinking
            .peek()
            .as_ref()
            .map(|each| each.started_ms);
        spawn_forever(async move {
            loop {
                crate::platform::sleep_ms(THINKING_TICK_MS).await;
                let mut slot = self.magpie_thinking;
                if slot.peek().as_ref().map(|each| each.started_ms) != started {
                    break;
                }
                let now = crate::platform::now_ms();
                slot.with_mut(|thinking| {
                    if let Some(thinking) = thinking {
                        thinking.elapsed = (now - thinking.started_ms) / 1000.0;
                    }
                });
            }
        });
        spawn_forever(async move {
            let handle = engine.analyze(&record, at, &request);
            let events = handle.events();
            let mut best = None;
            while let Ok(event) = events.recv().await {
                if let AnalysisEvent::Snapshot(snapshot) = &event {
                    if let Some(thinking) = self.magpie_thinking.write().as_mut() {
                        thinking.take(snapshot);
                    }
                }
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
            self.magpie_thinking.set(None);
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

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn magpies_exchange_shows_how_many_tiles_not_which() {
        assert_eq!(private_exchange("-AEI"), Some("exch 3".into()));
        assert_eq!(private_exchange("-?A"), Some("exch 2".into()));
        assert_eq!(private_exchange("-"), None);
        assert_eq!(private_exchange("--"), None);
        assert_eq!(private_exchange("8D RETAINS"), None);
    }
}
