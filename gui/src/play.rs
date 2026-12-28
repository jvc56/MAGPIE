//! Play against MAGPIE (D16): the human's moves and challenges go in live,
//! and MAGPIE's play chooser answers, from the opening book, by a sim, or
//! with the pre-endgame or endgame solved, for as long as Analyze game
//! searches a turn (or MAGPIE's own search settings say), or, on a clock,
//! for as long as it budgets from its time left. It decides whether to
//! challenge the human's phonies too, unless it challenges every one.

use crate::state::{AnalysisKind, AppState, AutoSwitch};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    split_letters, AnalysisEvent, AnalysisRequest, ChallengeParams, ChallengeRule, ChooseClock,
    ChooseParams, ChooseReport, GameAction, GameRecord, GenOpts, Position,
};
use serde::{Deserialize, Serialize};
use std::sync::atomic::{AtomicU64, Ordering};

/// How often MAGPIE's clock moves on while it thinks, in milliseconds.
const THINKING_TICK_MS: u64 = 200;

/// How often a game's clocks are checked for a player out of time, in
/// milliseconds.
const CLOCK_CHECK_MS: u64 = 500;

/// The most tiles in the bag at which the play chooser solves the
/// pre-endgame (the engine's PEG_MAX_BAG); it sims bigger bags.
pub const CHOOSER_PEG_MAX_BAG: u32 = 4;

/// How the play chooser searches with `bag` tiles in the bag.
fn chooser_search(bag: u32) -> AnalysisKind {
    match bag {
        0 => AnalysisKind::Endgame,
        1..=CHOOSER_PEG_MAX_BAG => AnalysisKind::Peg,
        _ => AnalysisKind::Sim,
    }
}

/// The most seconds MAGPIE takes to decide whether to challenge, untimed.
const CHALLENGE_SECONDS: u64 = 5;

/// The seconds an untimed search with no time limit is given.
const UNLIMITED_SEARCH_SECONDS: u64 = 86_400;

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
    /// Whether a sim may infer the opponent's rack first, and its iterations
    /// so far.
    pub infers: bool,
    pub iterations: u64,
    /// Whether it budgets its time from its clock, which it doesn't say.
    pub on_clock: bool,
    /// How long the inference took, once it is done.
    pub inference_seconds: Option<f64>,
    /// A PEG or endgame's depth searched, and a PEG stage's plays solved,
    /// of how many, and which stage (from 1) that is.
    pub depth: Option<i32>,
    pub solved: Option<(u32, u32)>,
    pub stage: Option<i32>,
}

impl Thinking {
    /// What it does, in a word: "simming", "pre-endgame", "endgame".
    pub fn doing(&self) -> &'static str {
        match self.kind {
            // i18n: What MAGPIE is doing while it thinks, as "MAGPIE: endgame, 4.2s of up to 10s".
            AnalysisKind::Endgame => trc!("MAGPIE thinking", "endgame"),
            AnalysisKind::Peg => trc!("MAGPIE thinking", "pre-endgame"),
            _ => trc!("MAGPIE thinking", "simming"),
        }
    }

    /// Whether it is still inferring the opponent's rack, before its sim.
    pub fn inferring(&self) -> bool {
        self.infers && self.inference_seconds.is_none() && self.iterations == 0
    }

    /// The share of its time limit used, from 0 to 1; none with no limit.
    pub fn share(&self) -> Option<f64> {
        (self.budget > 0).then(|| (self.elapsed / self.budget as f64).clamp(0.0, 1.0))
    }

    /// Its time so far against its limit: "4.2s of up to 10s".
    pub fn clock(&self) -> String {
        let seconds = crate::i18n::decimal(self.elapsed, 1);
        match self.budget {
            // i18n: Seconds, as "4.2s".
            0 => tr!("{seconds}s", seconds),
            // i18n: Seconds used of a time limit in seconds, as "4.2s of up to 10s".
            budget => tr!("{seconds}s of up to {budget}s", seconds, budget),
        }
    }

    /// Takes in a snapshot's progress.
    fn take(&mut self, snapshot: &magpie_client::types::AnalysisSnapshot) {
        self.elapsed = (crate::platform::now_ms() - self.started_ms) / 1000.0;
        self.iterations = snapshot.iterations;
        if snapshot.inference_seconds.is_some() {
            self.inference_seconds = snapshot.inference_seconds;
        }
        if let Some(peg) = &snapshot.peg {
            self.depth = (peg.depth > 0).then_some(peg.depth);
            self.solved = (peg.total > 0).then_some((peg.completed, peg.total));
            self.stage = (peg.stage > 0).then_some(peg.stage);
        }
        if let Some(endgame) = &snapshot.endgame {
            self.depth = (endgame.depth > 0).then_some(endgame.depth);
        }
    }
}

/// How MAGPIE chose a move, in a line: "a sim of 40 plays, 5 plies deep, with
/// LAMC and your rack inferred, in 12.3s".
pub fn describe_report(report: &ChooseReport) -> String {
    let mut said: Vec<String> = Vec::new();
    match report.search.as_str() {
        "book" => said.push(tr!("from the opening book").to_string()),
        "peg" => {
            said.push(tr!("pre-endgame solver").to_string());
            if report.nested {
                said.push(tr!("with a second look ahead").to_string());
            }
        }
        "endgame" if report.solved => said.push(tr!("endgame solved to the end").to_string()),
        "endgame" => said.push(trn!(
            "endgame solver, {n} move deep",
            "endgame solver, {n} moves deep",
            report.depth.max(0) as u64
        )),
        "sim" if report.plays == 0 => said.push(tr!("its only legal play").to_string()),
        "sim" => {
            // i18n: A simulation of that many candidate plays, each played on for that many turns.
            said.push(tr!(
                "sim of {plays} plays, {plies} plies deep",
                plays = report.plays,
                plies = report.plies
            ));
            if report.rlamc {
                said.push("RLAMC".to_string());
            } else if report.lamc {
                said.push("LAMC".to_string());
            }
        }
        _ if report.plays > 0 => {
            said.push(tr!("by static equity, before its sim had chosen").to_string());
        }
        _ => said.push(tr!("by static equity, with no time to search").to_string()),
    }
    let searched = report.search == "peg" || (report.search == "sim" && report.plays > 0);
    if !searched {
        // Whatever it guessed of the rack, the move didn't come from it.
    } else if report.belief {
        said.push(tr!("your rack guessed by the belief network").to_string());
    } else if report.inferred {
        said.push(tr!("your rack inferred").to_string());
    }
    let seconds = crate::i18n::decimal(report.seconds, 1);
    said.push(tr!("{seconds}s", seconds));
    said.join(", ")
}

/// A game against MAGPIE: who the human is, the challenge rule, whether
/// MAGPIE decides which phonies to challenge, and the clocks.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PlaySession {
    /// The human's seat: 0 moves first.
    pub human: usize,
    pub rule: ChallengeRule,
    /// Whether nothing says a play of the human's is a phony before MAGPIE
    /// has had its say: MAGPIE challenges it off only when that is worth
    /// more to it than letting it stand. Off, MAGPIE challenges every
    /// phony, which the Moves tab shows as it is listed.
    #[serde(default)]
    pub hidden_phonies: bool,
    /// The game's clocks; `None` for an untimed game.
    #[serde(default)]
    pub clock: Option<GameClock>,
    /// Whether the game is over: a game on clocks keeps its session once
    /// over, for its clocks and its result; it is a game like any other.
    #[serde(default)]
    pub finished: bool,
    /// The player who lost on time, when one did: the game stopped there.
    #[serde(default)]
    pub lost_on_time: Option<usize>,
    /// Which game it is, of those this run has started or reopened.
    #[serde(skip, default = "new_game_id")]
    pub game_id: u64,
}

/// A number no other game of this run has.
pub fn new_game_id() -> u64 {
    static LAST: AtomicU64 = AtomicU64::new(0);
    LAST.fetch_add(1, Ordering::Relaxed) + 1
}

/// What the game against MAGPIE is waiting for: MAGPIE's move or its
/// decision on a challenge, or a play going in. Each has a number of its own,
/// so that one that was ended leaves the next one's state alone.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct LiveWork {
    number: u64,
    /// Whether it holds the app busy.
    busy: bool,
}

impl PlaySession {
    pub fn computer(&self) -> usize {
        1 - self.human
    }

    /// Whether it is the same game as `other`, whatever its clocks read.
    fn same_game(&self, other: &PlaySession) -> bool {
        self.game_id == other.game_id
    }
}

/// The least time a side a game on clocks has, in minutes: 30 seconds.
pub const MIN_CLOCK_MINUTES: f64 = 0.5;

/// The clocks of a game against MAGPIE: each player's time and the
/// overtime rules, and the time each has used.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct GameClock {
    /// Each player's time, in minutes (0.5 for 30 seconds), by seat: the
    /// human and MAGPIE can start with different times. A clock saved
    /// with one time for both reads as that time each.
    #[serde(deserialize_with = "seat_minutes")]
    pub minutes: [f64; 2],
    /// The points a player loses for each minute, or part of one, past it;
    /// with `per_second`, for each second, or part of one.
    pub penalty: u32,
    #[serde(default)]
    pub per_second: bool,
    /// How many minutes past it a player can go before losing the game:
    /// with 0, a clock that reaches 0:00 loses.
    pub max_overtime: u32,
    /// The seconds added to a player's clock after each of their moves.
    #[serde(default)]
    pub increment: u32,
    /// The seconds each player has used, as of the end of their last turn.
    pub used: [f64; 2],
    /// When the turn under way began (`platform::now_ms`): none until the
    /// game's first turn, nor in a game reopened until it goes on.
    #[serde(skip)]
    pub since_ms: Option<f64>,
    /// When the player on turn ended theirs, while the other decides whether
    /// to challenge the play, on their own time.
    #[serde(skip)]
    pub handed_ms: Option<f64>,
}

/// A clock's minutes: one time for both seats, as clocks were saved
/// before each seat had its own, or a time for each.
fn seat_minutes<'de, D: serde::Deserializer<'de>>(deserializer: D) -> Result<[f64; 2], D::Error> {
    #[derive(Deserialize)]
    #[serde(untagged)]
    enum Minutes {
        Both(f64),
        Each([f64; 2]),
    }
    Ok(match Minutes::deserialize(deserializer)? {
        Minutes::Both(minutes) => [minutes; 2],
        Minutes::Each(minutes) => minutes,
    })
}

impl GameClock {
    /// A clock of `minutes` for each player.
    pub fn new(minutes: f64, penalty: u32, max_overtime: u32) -> Self {
        GameClock {
            minutes: [minutes; 2],
            penalty,
            per_second: false,
            max_overtime,
            increment: 0,
            used: [0.0; 2],
            since_ms: None,
            handed_ms: None,
        }
    }

    /// The clocks the settings give a new game, with the human in seat
    /// `human`: their time, and MAGPIE's (the same unless set apart).
    pub fn from_settings(settings: &crate::state::Settings, human: usize) -> Self {
        let yours = settings.human_start_minutes();
        let magpies = settings.magpie_start_minutes();
        let mut minutes = [magpies; 2];
        minutes[human.min(1)] = yours;
        GameClock {
            minutes,
            per_second: settings.magpie_penalty_per_second,
            increment: settings.magpie_increment,
            ..GameClock::new(
                yours,
                settings.magpie_overtime_penalty,
                settings.magpie_max_overtime,
            )
        }
    }

    /// The seconds `player` has left at `now_ms`, below zero in overtime:
    /// `on_turn`'s clock is running.
    pub fn remaining(&self, player: usize, on_turn: usize, now_ms: f64) -> f64 {
        let running = match (self.since_ms, self.handed_ms) {
            (Some(since), handed) if player == on_turn => handed.unwrap_or(now_ms) - since,
            (Some(_), Some(handed)) if player + on_turn == 1 => now_ms - handed,
            _ => 0.0,
        };
        let running = (running / 1000.0).max(0.0);
        self.minutes[player.min(1)] * 60.0 - self.used[player.min(1)] - running
    }

    /// Whose clock runs on `on_turn`'s turn, if any does.
    pub fn running(&self, on_turn: usize) -> Option<usize> {
        self.since_ms?;
        Some(match self.handed_ms {
            Some(_) => 1 - on_turn.min(1),
            None => on_turn,
        })
    }

    /// `player`'s clock on `on_turn`'s turn, as the play chooser is told of it: up
    /// to a second less than they have, for what the app itself takes, but
    /// never none while they have some, which to the chooser is overtime,
    /// with a whole period of it to spend. With more time left than the game
    /// began with, from increments, they have had that much.
    fn for_chooser(&self, player: usize, on_turn: usize, now_ms: f64) -> ChooseClock {
        let left = self.remaining(player, on_turn, now_ms);
        let told = if left > 0.0 {
            (left - 1.0).max(left / 2.0)
        } else {
            left
        };
        let total = (self.minutes[player.min(1)] * 60.0).max(left);
        ChooseClock {
            used: total - told,
            total,
            increment: u64::from(self.increment),
        }
    }

    /// Whether `seconds` left is out of time: the most overtime used up.
    pub fn out_of_time(&self, seconds: f64) -> bool {
        seconds <= -f64::from(self.max_overtime) * 60.0
    }

    /// The points off for a player who ended with `seconds` left: the
    /// penalty for each minute (or second), or part of one, of overtime.
    pub fn penalty_for(&self, seconds: f64) -> u32 {
        if seconds >= 0.0 {
            return 0;
        }
        let unit = if self.per_second { 1.0 } else { 60.0 };
        let units = (-seconds / unit).ceil() as u32;
        units * self.penalty
    }

    /// Ends `player`'s turn at `at_ms`: the time since it began counts
    /// against them, the increment goes back on their clock, and the next
    /// turn begins.
    fn end_turn(&mut self, player: usize, at_ms: f64) {
        if let Some(since) = self.since_ms {
            self.used[player.min(1)] += ((at_ms - since) / 1000.0).max(0.0);
            self.used[player.min(1)] -= f64::from(self.increment);
        }
        self.since_ms = Some(at_ms);
        self.handed_ms = None;
    }

    /// Stops the clocks at `at_ms`, on `on_turn`'s turn, with no increment:
    /// the game is over.
    fn stop(&mut self, on_turn: usize, at_ms: f64) {
        let left = [0, 1].map(|player| self.remaining(player, on_turn, at_ms));
        self.used = [0, 1].map(|player| self.minutes[player] * 60.0 - left[player]);
        self.since_ms = None;
        self.handed_ms = None;
    }
}

/// A clock's time: `24:59`, with an hour or more `9:59:32`, or in overtime
/// `−0:42`. Time left shows the seconds begun (24:59 until a full 25
/// minutes have gone), overtime the seconds used.
pub fn clock_text(seconds: f64) -> String {
    let (sign, whole) = if seconds < 0.0 {
        ("\u{2212}", (-seconds).ceil() as u64)
    } else {
        ("", seconds.floor() as u64)
    };
    let (hours, minutes, seconds) = (whole / 3600, whole / 60 % 60, whole % 60);
    if hours > 0 {
        format!("{sign}{hours}:{minutes:02}:{seconds:02}")
    } else {
        format!("{sign}{minutes}:{seconds:02}")
    }
}

/// `gcg` with a time penalty line for each player whose `penalties` is
/// above zero, at the end of the game: `>Nick:  (time) -10 340` (no rack,
/// so two spaces), the total the player's last total less the penalty.
pub fn with_time_penalties(gcg: &str, penalties: [u32; 2]) -> String {
    let mut text = gcg.trim_end().to_string();
    for (player, penalty) in penalties.into_iter().enumerate() {
        if penalty == 0 {
            continue;
        }
        let tag = if player == 0 { "#player1" } else { "#player2" };
        let Some(nickname) = gcg.lines().find_map(|line| {
            let mut words = line.split_whitespace();
            (words.next() == Some(tag)).then(|| words.next()).flatten()
        }) else {
            continue;
        };
        let prefix = format!(">{nickname}:");
        let total = text
            .lines()
            .filter(|line| line.starts_with(&prefix))
            .filter_map(|line| line.split_whitespace().next_back()?.parse::<i64>().ok())
            .next_back()
            .unwrap_or(0);
        text.push_str(&format!(
            "\n{prefix}  (time) -{penalty} {}",
            total - i64::from(penalty)
        ));
    }
    text.push('\n');
    text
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
        if session.finished {
            return None;
        }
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
            // i18n: The name of the player against MAGPIE when they give none.
            tr!("You").to_string()
        } else {
            settings.players[0].trim().to_string()
        };
        if crate::state::same_player_names(&human_name, "MAGPIE") {
            self.report(tr!(
                "MAGPIE is the computer's name: choose another name for yourself."
            ));
            return;
        }
        let mut names = [human_name.as_str(), "MAGPIE"];
        if human == 1 {
            names.swap(0, 1);
        }
        let names = [names[0].to_string(), names[1].to_string()];
        let rule = settings.rule_for(&settings.lexicon);
        let session = PlaySession {
            human,
            rule,
            hidden_phonies: settings.magpie_hidden_phonies && rule != ChallengeRule::Void,
            clock: settings
                .magpie_clock
                .then(|| GameClock::from_settings(&settings, human)),
            finished: false,
            lost_on_time: None,
            game_id: new_game_id(),
        };
        self.end_live_work();
        self.stop_analysis();
        self.busy.set(true);
        spawn_forever(async move {
            let dealt = async {
                let record = engine
                    .new_game_on(
                        &settings.lexicon,
                        [names[0].as_str(), names[1].as_str()],
                        &self.new_game_layout(),
                    )
                    .await?;
                let seed = crate::platform::random_seed();
                engine
                    .apply(&record, &GameAction::Deal { first: 0, seed })
                    .await
            };
            match dealt.await {
                Ok(update) => {
                    // A game started meanwhile, too, stops here.
                    self.end_live_work();
                    self.play.set(Some(session));
                    self.magpie_report.set(None);
                    self.scratch.set(String::new());
                    let end = update.record.event_count();
                    self.show_new_record(update.record, end);
                    self.busy.set(false);
                    self.after_live_turn();
                    // Settings ▸ Appearance ▸ Zen mode ▸ in games against
                    // MAGPIE.
                    if settings.zen_against_magpie {
                        self.set_zen(true);
                    }
                    // The board takes the keys, to type the first move on.
                    spawn_forever(async {
                        crate::platform::sleep_ms(30).await;
                        document::eval("document.querySelector('.board-frame')?.focus()");
                    });
                }
                Err(error) => {
                    self.busy.set(false);
                    // The game before goes on: MAGPIE's move, if it was due.
                    self.after_live_turn();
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
        if *self.busy.peek() {
            // MAGPIE is deciding whether to challenge the play just made.
            return;
        }
        if !self.human_to_move() {
            let at_end = self
                .record
                .read()
                .as_ref()
                .is_some_and(|record| *self.cursor.read() == record.event_count());
            self.report(if at_end {
                tr!("It's MAGPIE's turn.")
            } else {
                // i18n: End is the key that goes to the current turn.
                tr!("Go to the current turn (End) to play.")
            });
            return;
        }
        // The human's turn ends as they play: MAGPIE's clock runs while it
        // decides whether to challenge.
        let ended_ms = crate::platform::now_ms();
        if !session.hidden_phonies {
            self.live_move(session.human, mv, false, ended_ms, ended_ms);
            return;
        }
        self.challenge_or_not(session, mv, ended_ms);
    }

    /// MAGPIE decides whether to challenge the human's play `mv`, as its
    /// play chooser does, and the play goes in: a phony it lets stand stays
    /// on the board, and nothing tells the human it was one.
    fn challenge_or_not(mut self, session: PlaySession, mv: String, ended_ms: f64) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let at = record.event_count();
        let Ok(position) = record.position(at) else {
            return;
        };
        self.stop_analysis();
        let work = self.begin_live_work(true);
        // MAGPIE decides on its own time, by its own rack and settings.
        self.hand_over(Some(ended_ms));
        let clock = self.session().and_then(|now| now.clock).map(|clock| {
            let now = crate::platform::now_ms();
            clock.for_chooser(session.computer(), session.human, now)
        });
        let rack = position.rack_text(session.computer());
        let settings = self.settings.peek().clone();
        let bag = self.bag_seen_with(&position, &rack).unwrap_or(u32::MAX);
        // Untimed, no longer than it searches for a move.
        let seconds = match settings
            .magpie_turn_search()
            .seconds(chooser_search(bag), bag)
        {
            0 => CHALLENGE_SECONDS,
            seconds => seconds.min(CHALLENGE_SECONDS),
        };
        let request = AnalysisRequest::Challenge(ChallengeParams {
            mv: mv.clone(),
            seconds,
            clock,
            rack: Some(position.rack_text(session.human)),
            challenger_rack: Some(rack),
            options: settings.magpie_options(bag, clock.is_some()),
        });
        // Judging a phony takes seconds: MAGPIE is seen to think, as it is
        // after a valid play.
        self.thinking.set(true);
        spawn_forever(async move {
            if !self.live_work_is(work) {
                return;
            }
            let handle = std::rc::Rc::new(engine.analyze(&record, at, &request));
            // Stop playing stops it.
            self.magpie_search.set(Some(handle.clone()));
            let events = handle.events();
            let mut verdict = None;
            while let Ok(event) = events.recv().await {
                if let AnalysisEvent::Finished(result) = &event {
                    verdict = result.snapshot.verdict;
                }
                if event.is_final() {
                    break;
                }
            }
            if !self.finish_live_work(work) {
                return;
            }
            // A play that isn't a move goes in as it is, and says so; a
            // failed decision challenges a phony, as MAGPIE otherwise does.
            let unchallenged = verdict.is_some_and(|verdict| verdict.phony && !verdict.challenge);
            if self.still_at(&session, &record) {
                let decided_ms = crate::platform::now_ms();
                self.live_move(session.human, mv, unchallenged, ended_ms, decided_ms);
            } else if self.session().is_some_and(|now| now.same_game(&session)) {
                // The game changed meanwhile, so the human is still on turn.
                self.hand_over(None);
            }
        });
    }

    /// Begins something the game against MAGPIE waits for, holding the app
    /// busy or not, in place of anything it was waiting for: its number.
    fn begin_live_work(mut self, busy: bool) -> u64 {
        self.end_live_work();
        let number = self.live_work.peek().number;
        self.live_work.set(LiveWork { number, busy });
        if busy {
            self.busy.set(true);
        }
        number
    }

    /// Whether the game still waits for `work`.
    fn live_work_is(&self, work: u64) -> bool {
        self.live_work.peek().number == work
    }

    /// Ends `work`, done, unless something else did before: whether it was
    /// still waited for.
    fn finish_live_work(mut self, work: u64) -> bool {
        if !self.live_work_is(work) {
            return false;
        }
        // It is over, so there is nothing to stop.
        self.magpie_search.set(None);
        self.clear_live_work();
        true
    }

    /// Ends whatever the game against MAGPIE waits for: a search stops, and
    /// what it finds, or a play going in, comes to nothing. Its player is
    /// still on turn.
    pub(crate) fn end_live_work(mut self) {
        let search = self.magpie_search.take();
        if let Some(search) = search {
            search.stop();
        }
        self.clear_live_work();
        self.hand_over(None);
    }

    fn clear_live_work(mut self) {
        let LiveWork { number, busy } = *self.live_work.peek();
        self.live_work.set(LiveWork {
            number: number + 1,
            busy: false,
        });
        self.magpie_thinking.set(None);
        self.thinking.set(false);
        if busy {
            self.busy.set(false);
        }
    }

    /// Stops MAGPIE's clock, on its turn, while the game is in a tab not
    /// shown, where it doesn't search: it goes on with the game.
    pub(crate) fn pause_magpie_clock(mut self) {
        let Some(session) = self.session() else {
            return;
        };
        let on_turn = self
            .record
            .peek()
            .as_ref()
            .and_then(|record| record.position(record.event_count()).ok())
            .map(|position| position.on_turn);
        if on_turn != Some(session.computer()) {
            return;
        }
        self.play.with_mut(|play| {
            if let Some(clock) = play.as_mut().and_then(|play| play.clock.as_mut()) {
                clock.stop(session.computer(), crate::platform::now_ms());
            }
        });
    }

    /// Runs the clock of the player not on turn from `at_ms`, or (`None`) the
    /// player on turn's again.
    fn hand_over(mut self, at_ms: Option<f64>) {
        self.play.with_mut(|play| {
            if let Some(clock) = play.as_mut().and_then(|play| play.clock.as_mut()) {
                clock.handed_ms = at_ms;
            }
        });
    }

    /// Plays `mv` for `player` live, a phony staying on the board when
    /// `unchallenged`; the player's turn ended at `ended_ms`, and the other's
    /// clock ran until `decided_ms`, should the play end the game.
    fn live_move(
        mut self,
        player: usize,
        mv: String,
        unchallenged: bool,
        ended_ms: f64,
        decided_ms: f64,
    ) {
        let Some(session) = self.session() else {
            return;
        };
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        self.stop_analysis();
        let work = self.begin_live_work(true);
        // The player's clock stops as they play, however long the play takes
        // to go in.
        self.hand_over(Some(ended_ms));
        spawn_forever(async move {
            let action = GameAction::LiveMove {
                player,
                mv,
                rule: session.rule,
                seed: crate::platform::random_seed(),
                unchallenged,
            };
            let applied = engine.apply(&record, &action).await;
            if !self.finish_live_work(work) {
                // The game stopped, or another began, before it went in.
                return;
            }
            match applied {
                Ok(_) if !self.still_at(&session, &record) => self.hand_over(None),
                Ok(update) => {
                    // A phony MAGPIE challenged comes off.
                    let mut warning = update.warning.trim().to_string();
                    if player == session.human && !warning.is_empty() {
                        warning = tr!("MAGPIE challenged your play off. {warning}", warning);
                    }
                    // The game's last move earns no increment.
                    let ended = update.record.ended;
                    self.play.with_mut(|play| {
                        if let Some(clock) = play.as_mut().and_then(|play| play.clock.as_mut()) {
                            if ended {
                                // MAGPIE's time to decide counts too.
                                clock.stop(player, decided_ms);
                            } else {
                                clock.end_turn(player, ended_ms);
                            }
                        }
                    });
                    let end = update.record.event_count();
                    self.set_record(update.record, end);
                    if !warning.is_empty() {
                        self.warn(warning);
                    }
                    self.after_live_turn();
                }
                Err(error) => {
                    // The play didn't go in, so its player is still on turn.
                    self.hand_over(None);
                    self.report(error);
                }
            }
        });
    }

    /// After any live turn: MAGPIE moves if it is on turn. A finished game
    /// is a game like any other; its scores say who won.
    pub(crate) fn after_live_turn(mut self) {
        // The session as it was, the game just over too; a game over
        // already goes no further.
        let Some(session) = *self.play.read() else {
            return;
        };
        if session.finished {
            return;
        }
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let at = record.event_count();
        let Ok(position) = record.position(at) else {
            return;
        };
        if record.ended {
            // The game is over: it is a game like any other now, to
            // analyze, edit or annotate, with MAGPIE's racks shown. A game
            // on clocks keeps them, stopped, for its score cards, and time
            // over costs its penalty.
            let Some(mut clock) = session.clock else {
                self.play.set(None);
                return;
            };
            clock.since_ms = None;
            self.play.set(Some(PlaySession {
                clock: Some(clock),
                finished: true,
                ..session
            }));
            let now = crate::platform::now_ms();
            let penalties = [0, 1].map(|player| clock.penalty_for(clock.remaining(player, 2, now)));
            if penalties.iter().any(|penalty| *penalty > 0) {
                self.add_time_penalties(record, penalties);
            }
            return;
        }
        // A clock starts with the game's first turn, and a reopened game's
        // as it goes on.
        if let Some(clock) = session.clock {
            if clock.since_ms.is_none() {
                self.play.with_mut(|play| {
                    if let Some(clock) = play.as_mut().and_then(|play| play.clock.as_mut()) {
                        clock.since_ms = Some(crate::platform::now_ms());
                    }
                });
                self.watch_clock(session);
            }
        }
        if position.on_turn == session.computer() {
            self.computer_turn(record, session);
        }
    }

    /// Takes the overtime penalties off the finished game's scores, as
    /// time penalties at its end.
    fn add_time_penalties(self, record: GameRecord, penalties: [u32; 2]) {
        let Some(engine) = self.engine() else { return };
        spawn_forever(async move {
            let gcg = with_time_penalties(&record.gcg, penalties);
            match engine
                .import_gcg(&gcg, &record.lexicon, Some(&record.lexicon))
                .await
            {
                Ok(penalized) => {
                    // Not over a change made meanwhile.
                    let same = self
                        .record
                        .peek()
                        .as_ref()
                        .is_some_and(|current| current.gcg == record.gcg);
                    if same {
                        let end = penalized.event_count();
                        self.set_record(penalized, end);
                    }
                }
                Err(error) => self.report(tr!("The time penalties weren't added: {error}", error)),
            }
        });
    }

    /// Watches the game's clocks while it goes on: a player whose overtime
    /// runs out loses.
    pub(crate) fn watch_clock(self, session: PlaySession) {
        spawn_forever(async move {
            loop {
                crate::platform::sleep_ms(CLOCK_CHECK_MS).await;
                let Some(now) = self.session().filter(|now| now.same_game(&session)) else {
                    break;
                };
                let Some(clock) = now.clock else { break };
                let on_turn = self
                    .record
                    .peek()
                    .as_ref()
                    .and_then(|record| record.position(record.event_count()).ok())
                    .map(|position| position.on_turn);
                let Some(on_turn) = on_turn else { continue };
                let Some(running) = clock.running(on_turn) else {
                    continue;
                };
                let left = clock.remaining(running, on_turn, crate::platform::now_ms());
                if clock.out_of_time(left) {
                    self.lose_on_time(running, on_turn);
                    break;
                }
            }
        });
    }

    /// `player` ran out of overtime on `on_turn`'s turn: the game stops
    /// there, lost, its session keeping who lost and the clocks as they
    /// stopped.
    fn lose_on_time(mut self, player: usize, on_turn: usize) {
        let Some(mut session) = self.session() else {
            return;
        };
        if let Some(clock) = session.clock.as_mut() {
            clock.stop(on_turn, crate::platform::now_ms());
            // At the most overtime, as the watch, every half second, found.
            let seat = player.min(1);
            let most = (clock.minutes[seat] + f64::from(clock.max_overtime)) * 60.0;
            clock.used[seat] = clock.used[seat].min(most);
        }
        session.finished = true;
        session.lost_on_time = Some(player);
        self.play.set(Some(session));
        self.end_live_work();
        let name = self
            .record
            .peek()
            .as_ref()
            .and_then(|record| record.players.get(player).cloned())
            .unwrap_or_default();
        self.warn(tr!("{player} lost on time.", player = name));
        let at = *self.cursor.peek();
        self.go_to(at);
    }

    /// The player who lost the game shown on time, and the clocks as they
    /// stopped: `None` unless a game on clocks was lost on time.
    pub fn time_loss(&self) -> Option<(usize, GameClock)> {
        let session = (*self.play.read())?;
        Some((session.lost_on_time?, session.clock?))
    }

    /// The clocks of a game on clocks that is over, as they stopped.
    pub fn final_clocks(&self) -> Option<GameClock> {
        (*self.play.read())
            .filter(|session| session.finished)
            .and_then(|session| session.clock)
    }

    /// Stops playing MAGPIE, the game as it stands: a game like any other
    /// from now on, to analyze, edit or annotate, with MAGPIE's racks shown.
    /// A search MAGPIE has under way stops without playing its move.
    pub fn stop_playing(mut self) {
        if self.session().is_none() {
            return;
        }
        self.play.set(None);
        self.end_live_work();
        self.magpie_report.set(None);
        let at = *self.cursor.peek();
        self.go_to(at);
    }

    /// Stops MAGPIE's search for its move: it plays the best play found so
    /// far (Play now).
    pub fn play_now(self) {
        if let Some(handle) = self.magpie_search.peek().as_ref() {
            handle.stop();
        }
    }

    /// MAGPIE's turn: its search goes by the tiles in the bag, so it waits
    /// for the letter distribution, which a game just reopened hasn't yet.
    fn computer_turn(mut self, record: GameRecord, session: PlaySession) {
        if self.distribution.peek().is_some() {
            self.computer_search(record, session);
            return;
        }
        let Some(engine) = self.engine() else { return };
        let work = self.begin_live_work(false);
        self.thinking.set(true);
        spawn_forever(async move {
            let distribution = engine.distribution(&record.lexicon).await;
            if !self.finish_live_work(work) || !self.still_at(&session, &record) {
                return;
            }
            if let Ok(distribution) = distribution {
                self.distribution.set(Some(distribution));
            }
            // Its clock has started since.
            let session = self.session().unwrap_or(session);
            self.computer_search(record, session);
        });
    }

    /// Whether the game shown is still `session`'s, at `record`.
    fn still_at(&self, session: &PlaySession, record: &GameRecord) -> bool {
        self.session().is_some_and(|now| now.same_game(session))
            && self.record.peek().as_ref() == Some(record)
    }

    /// The tiles in the bag at `position`, as the player holding `rack` sees
    /// it, once the letter distribution is here.
    fn bag_seen_with(&self, position: &Position, rack: &str) -> Option<u32> {
        self.distribution.read().as_ref().map(|distribution| {
            let unseen: u32 = distribution
                .unseen(position, &split_letters(rack))
                .iter()
                .map(|(_, count)| count)
                .sum();
            unseen.saturating_sub(7)
        })
    }

    /// Chooses MAGPIE's move off the panel and plays it.
    fn computer_search(mut self, record: GameRecord, session: PlaySession) {
        let Some(engine) = self.engine() else { return };
        let at = record.event_count();
        let Ok(position) = record.position(at) else {
            return;
        };
        let rack = position.rack_text(session.computer());
        let bag = self.bag_seen_with(&position, &rack);
        // The play chooser searches as its stage needs: a sim, the
        // pre-endgame or the endgame. Untimed, each search takes as long as
        // Analyze game searches a turn, or MAGPIE's own settings say; on a
        // clock, as long as it budgets from its time left. An unknown bag
        // is simmed, as a full one.
        let settings = self.settings.read().clone();
        let search = settings.magpie_turn_search();
        let bag_or_full = bag.unwrap_or(u32::MAX);
        let kind = chooser_search(bag_or_full);
        // An endgame with no time limit is solved to the end, which the
        // chooser does well within a day.
        let seconds_for = |kind| match search.seconds(kind, bag_or_full) {
            0 => UNLIMITED_SEARCH_SECONDS,
            seconds => seconds,
        };
        let seconds = seconds_for(kind);
        let now = crate::platform::now_ms();
        let clock = session
            .clock
            .map(|clock| clock.for_chooser(session.computer(), session.computer(), now));
        // A sim's inference: nothing to infer before the human's first move,
        // after their bingo, or from a phony taken off.
        let events = record.events();
        let withdrawn = events.len() >= 2
            && crate::bonus::phony_withdrawal(&events, events.len() - 2).is_some();
        let infers = kind == AnalysisKind::Sim
            && settings.magpie_infer != AutoSwitch::Off
            && record.infers_before(at)
            && !withdrawn;
        let request = AnalysisRequest::Choose(ChooseParams {
            // The chooser picks the search, so it gets each one's time.
            seconds: seconds_for(AnalysisKind::Sim),
            peg_seconds: Some(seconds_for(AnalysisKind::Peg)),
            endgame_seconds: Some(seconds_for(AnalysisKind::Endgame)),
            clock,
            rack: Some(rack.clone()),
            options: settings.magpie_options(bag_or_full, clock.is_some()),
        });
        let work = self.begin_live_work(false);
        self.thinking.set(true);
        self.magpie_thinking.set(Some(Thinking {
            kind,
            started_ms: crate::platform::now_ms(),
            elapsed: 0.0,
            budget: if clock.is_some() { 0 } else { seconds },
            bag,
            infers,
            on_clock: clock.is_some(),
            iterations: 0,
            inference_seconds: None,
            depth: None,
            solved: None,
            stage: None,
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
            if !self.live_work_is(work) {
                return;
            }
            let handle = std::rc::Rc::new(engine.analyze(&record, at, &request));
            self.magpie_search.set(Some(handle.clone()));
            let events = handle.events();
            let mut best = None;
            let mut report = None;
            while let Ok(event) = events.recv().await {
                if let AnalysisEvent::Snapshot(snapshot) = &event {
                    if self.live_work_is(work) {
                        if let Some(thinking) = self.magpie_thinking.write().as_mut() {
                            thinking.take(snapshot);
                        }
                    }
                }
                let snapshot = match &event {
                    AnalysisEvent::Finished(result) => Some(&result.snapshot),
                    AnalysisEvent::Stopped(Some(result)) => Some(&result.snapshot),
                    _ => None,
                };
                if let Some(chosen) = snapshot.and_then(|snapshot| snapshot.chosen.as_ref()) {
                    best = Some(chosen.mv.ucgi.clone());
                    report = Some(chosen.report.clone());
                }
                if event.is_final() {
                    break;
                }
            }
            // A failed search still moves: the best play by static equity.
            if best.is_none() && self.live_work_is(work) {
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
            if !self.finish_live_work(work) {
                return;
            }
            // The human may have left the game while MAGPIE thought.
            match best {
                Some(mv) if self.still_at(&session, &record) => {
                    if let Some(report) = report.as_mut() {
                        // After a play that emptied the human's rack there
                        // was nothing to guess.
                        let guesses = record.infers_before(at);
                        report.inferred &= guesses;
                        report.belief &= guesses;
                    }
                    self.magpie_report.set(report);
                    let now = crate::platform::now_ms();
                    self.live_move(session.computer(), mv, false, now, now)
                }
                // The game changed, as by a new name for a player, and it is
                // still MAGPIE's turn there.
                Some(_) if self.session().is_some_and(|now| now.same_game(&session)) => {
                    self.after_live_turn()
                }
                Some(_) => {}
                None => self.report(tr!("MAGPIE couldn't find a move.")),
            }
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_report_says_how_magpie_chose() {
        let sim = ChooseReport {
            search: "sim".into(),
            seconds: 14.26,
            inferred: true,
            plays: 40,
            plies: 5,
            lamc: true,
            ..ChooseReport::default()
        };
        assert_eq!(
            describe_report(&sim),
            "sim of 40 plays, 5 plies deep, LAMC, your rack inferred, 14.3s"
        );
        let peg = ChooseReport {
            search: "peg".into(),
            seconds: 9.0,
            belief: true,
            ..ChooseReport::default()
        };
        assert_eq!(
            describe_report(&peg),
            "pre-endgame solver, your rack guessed by the belief network, 9.0s"
        );
        let endgame = ChooseReport {
            search: "endgame".into(),
            depth: 1,
            ..ChooseReport::default()
        };
        assert_eq!(
            describe_report(&endgame),
            "endgame solver, 1 move deep, 0.0s"
        );
        let book = ChooseReport {
            search: "book".into(),
            ..ChooseReport::default()
        };
        assert_eq!(describe_report(&book), "from the opening book, 0.0s");
        let only_play = ChooseReport {
            search: "sim".into(),
            ..ChooseReport::default()
        };
        assert_eq!(describe_report(&only_play), "its only legal play, 0.0s");
        let cut_short = ChooseReport {
            search: "static".into(),
            seconds: 5.6,
            inferred: true,
            plays: 15,
            ..ChooseReport::default()
        };
        assert_eq!(
            describe_report(&cut_short),
            "by static equity, before its sim had chosen, 5.6s"
        );
    }

    /// The chooser is told of a little less time than MAGPIE has, never of
    /// none while it has some, and of its overtime as it is.
    #[test]
    fn the_chooser_is_told_of_less_time_than_is_left() {
        let mut clock = GameClock::from_settings(&crate::state::Settings::default(), 0);
        clock.minutes = [3.0, 3.0];
        clock.since_ms = None;
        for (used, told) in [(60.0, 119.0), (179.0, 0.5), (179.5, 0.25), (190.0, -10.0)] {
            clock.used = [0.0, used];
            let sent = clock.for_chooser(1, 1, 0.0);
            assert!((sent.total - sent.used - told).abs() < 1e-9, "{sent:?}");
            assert_eq!(sent.total, 180.0);
        }
        // More time than it began with, from increments.
        clock.used = [0.0, -20.0];
        let sent = clock.for_chooser(1, 1, 0.0);
        assert_eq!((sent.used, sent.total), (1.0, 200.0));
    }

    #[test]
    fn magpies_exchange_shows_how_many_tiles_not_which() {
        assert_eq!(private_exchange("-AEI"), Some("exch 3".into()));
        assert_eq!(private_exchange("-?A"), Some("exch 2".into()));
        assert_eq!(private_exchange("-"), None);
        assert_eq!(private_exchange("--"), None);
        assert_eq!(private_exchange("8D RETAINS"), None);
    }

    #[test]
    fn a_clock_shows_the_seconds_begun_and_overtime_used() {
        assert_eq!(clock_text(1500.0), "25:00");
        assert_eq!(clock_text(1499.3), "24:59");
        assert_eq!(clock_text(0.0), "0:00");
        assert_eq!(clock_text(-0.3), "\u{2212}0:01");
        assert_eq!(clock_text(-61.0), "\u{2212}1:01");
        assert_eq!(clock_text(3599.9), "59:59");
        assert_eq!(clock_text(3600.0), "1:00:00");
        assert_eq!(clock_text(35_972.0), "9:59:32");
        assert_eq!(clock_text(-3725.0), "\u{2212}1:02:05");
    }

    #[test]
    fn a_clock_can_add_an_increment_charge_by_the_second_and_lose_at_zero() {
        let mut clock = GameClock {
            per_second: true,
            increment: 5,
            ..GameClock::new(3.0, 2, 0)
        };
        assert_eq!(clock.penalty_for(-0.5), 2);
        assert_eq!(clock.penalty_for(-61.2), 124);
        // With no overtime, a clock that reaches 0:00 loses.
        assert!(!clock.out_of_time(0.4));
        assert!(clock.out_of_time(0.0));
        // Each move gives its player the increment back; the game's last
        // move doesn't.
        clock.since_ms = Some(0.0);
        clock.end_turn(0, 2_000.0);
        assert_eq!(clock.remaining(0, 1, 2_000.0), 183.0);
        clock.stop(1, 12_000.0);
        assert_eq!(clock.remaining(1, 2, 99_000.0), 170.0);
        assert_eq!(clock.since_ms, None);
    }

    /// What an earlier game was waiting for ends without touching what the
    /// game after it waits for, and each game is only ever itself.
    #[test]
    fn a_wait_that_ended_leaves_the_next_one_alone() {
        crate::score_edit::tests::with_state(|mut state| {
            let session = PlaySession {
                human: 0,
                rule: ChallengeRule::Double,
                hidden_phonies: true,
                clock: Some(GameClock::new(3.0, 2, 0)),
                finished: false,
                lost_on_time: None,
                game_id: new_game_id(),
            };
            let next = PlaySession {
                game_id: new_game_id(),
                ..session
            };
            assert!(session.same_game(&session) && !session.same_game(&next));
            state.play.set(Some(session));
            let decision = state.begin_live_work(true);
            state.thinking.set(true);
            state.hand_over(Some(5.0));
            assert!(*state.busy.peek());
            // Another game takes its place, and MAGPIE searches there.
            state.end_live_work();
            assert!(!*state.busy.peek() && !*state.thinking.peek());
            assert_eq!(state.play.peek().unwrap().clock.unwrap().handed_ms, None);
            state.play.set(Some(next));
            let search = state.begin_live_work(false);
            state.thinking.set(true);
            assert!(!state.finish_live_work(decision));
            assert!(*state.thinking.peek());
            assert!(state.finish_live_work(search));
            assert!(!*state.thinking.peek());
        });
    }

    /// While MAGPIE decides whether to challenge, still on the human's turn,
    /// its own clock runs and the human's has stopped.
    #[test]
    fn magpie_decides_on_a_challenge_on_its_own_clock() {
        let mut clock = GameClock::new(3.0, 2, 0);
        assert_eq!(clock.running(0), None);
        clock.since_ms = Some(0.0);
        assert_eq!(clock.running(0), Some(0));
        clock.handed_ms = Some(10_000.0);
        assert_eq!(clock.running(0), Some(1));
        assert_eq!(clock.remaining(0, 0, 14_000.0), 170.0);
        assert_eq!(clock.remaining(1, 0, 14_000.0), 176.0);
        let sent = clock.for_chooser(1, 0, 14_000.0);
        assert_eq!(sent.total - sent.used, 175.0);
        // The play goes in, and MAGPIE's turn has run since the human's end.
        let mut played = clock;
        played.end_turn(0, 10_000.0);
        assert_eq!(played.running(1), Some(1));
        assert_eq!(played.remaining(0, 1, 15_000.0), 170.0);
        assert_eq!(played.remaining(1, 1, 15_000.0), 175.0);
        // On its own turn, its clock stops while the game is in another tab.
        let mut away = played;
        away.stop(1, 15_000.0);
        assert_eq!(away.running(1), None);
        assert_eq!(away.remaining(1, 1, 900_000.0), 175.0);
        // Or it ends the game, both charged for their own time.
        clock.stop(0, 14_000.0);
        assert_eq!(
            [0, 1].map(|player| clock.remaining(player, 2, 0.0)),
            [170.0, 176.0]
        );
        assert_eq!(clock.running(0), None);
    }

    #[test]
    fn a_game_can_have_30_seconds_a_side() {
        let settings = crate::state::Settings {
            magpie_clock_minutes: 0.0,
            ..crate::state::Settings::default()
        };
        // Less is raised to the least, 30 seconds.
        let clock = GameClock::from_settings(&settings, 0);
        assert_eq!(clock.minutes, [MIN_CLOCK_MINUTES; 2]);
        assert_eq!(clock.remaining(0, 1, 0.0), 30.0);
        // A clock saved in whole minutes still reads.
        let saved: GameClock = serde_json::from_str(
            r#"{"minutes":25,"penalty":10,"maxOvertime":10,"used":[0.0,0.0]}"#,
        )
        .unwrap();
        assert_eq!(saved.minutes, [25.0, 25.0]);
    }

    #[test]
    fn the_human_and_magpie_can_start_with_different_times() {
        let settings = crate::state::Settings {
            magpie_clock_minutes: 5.0,
            magpie_clock_differs: true,
            magpie_own_clock_minutes: Some(1.0),
            ..crate::state::Settings::default()
        };
        // The human second: MAGPIE has seat 0's clock.
        let clock = GameClock::from_settings(&settings, 1);
        assert_eq!(clock.minutes, [1.0, 5.0]);
        assert_eq!(clock.remaining(0, 1, 0.0), 60.0);
        assert_eq!(clock.remaining(1, 0, 0.0), 300.0);
        // Unticked, MAGPIE has the human's time, its own kept for later.
        let same = crate::state::Settings {
            magpie_clock_differs: false,
            ..settings.clone()
        };
        assert_eq!(GameClock::from_settings(&same, 0).minutes, [5.0, 5.0]);
        // Ticked, the two never change together: MAGPIE's stays its own
        // when the human's changes, even to the same time.
        let changed = crate::state::Settings {
            magpie_clock_minutes: 1.0,
            ..settings.clone()
        };
        assert_eq!(GameClock::from_settings(&changed, 0).minutes, [1.0, 1.0]);
        let later = crate::state::Settings {
            magpie_clock_minutes: 3.0,
            ..changed
        };
        assert_eq!(GameClock::from_settings(&later, 0).minutes, [3.0, 1.0]);
        // A clock saved with a time each reads back.
        let saved: GameClock = serde_json::from_str(
            r#"{"minutes":[1.0,5.0],"penalty":10,"maxOvertime":10,"used":[0.0,0.0]}"#,
        )
        .unwrap();
        assert_eq!(saved.minutes, [1.0, 5.0]);
    }

    #[test]
    fn overtime_costs_its_penalty_for_each_minute_begun_and_ends_the_game_at_the_most() {
        let mut clock = GameClock::new(25.0, 10, 10);
        assert_eq!(clock.penalty_for(12.0), 0);
        assert_eq!(clock.penalty_for(-0.5), 10);
        assert_eq!(clock.penalty_for(-60.0), 10);
        assert_eq!(clock.penalty_for(-60.5), 20);
        assert!(!clock.out_of_time(-599.0));
        assert!(clock.out_of_time(-600.0));
        // The clock to move runs; the other's stands.
        clock.since_ms = Some(1_000.0);
        assert_eq!(clock.remaining(0, 0, 61_000.0), 1440.0);
        assert_eq!(clock.remaining(1, 0, 61_000.0), 1500.0);
        clock.end_turn(0, 61_000.0);
        assert_eq!(clock.used, [60.0, 0.0]);
        assert_eq!(clock.remaining(0, 1, 121_000.0), 1440.0);
        assert_eq!(clock.remaining(1, 1, 121_000.0), 1440.0);
    }

    #[test]
    fn time_penalties_go_at_the_end_with_the_players_totals_less_them() {
        let gcg = "#player1 ann Ann\n#player2 bob Bob\n>ann: AEINRST 8D RETAINS +66 66\n>bob: DEIOSTU 9C DUO +20 20\n";
        assert_eq!(with_time_penalties(gcg, [0, 0]), gcg);
        assert_eq!(
            with_time_penalties(gcg, [30, 10]),
            format!("{gcg}>ann:  (time) -30 36\n>bob:  (time) -10 10\n")
        );
    }
}
