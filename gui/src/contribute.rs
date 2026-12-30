//! Contributing to birdtest (desktop): MAGPIE runs the tasks birdtest.org
//! hands out, on as many threads as you give it, and sends the results
//! back, until you stop it. It runs in an engine process of its own, so your
//! games and their analysis go on as they were. The games, pairs of games
//! and opening racks it works on can be followed on the board, as a
//! woogles.io game is (live.rs), at a pace to watch.
//!
//! What it runs with is a contribute.txt, the command line's settings file
//! for `contribute`, in the app's own folder. The API key is only ever
//! there: not in the app's settings, which Export writes out.

use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{ContributeStatus, ContributeTask, FollowedPlay, FollowedWork};
use magpie_client::Engine;

/// The settings file, in the app's folder.
const SETTINGS_FILE: &str = "contribute.txt";
/// How often the run is asked how it stands, in milliseconds.
const POLL_MS: u64 = 400;
/// How often the board looks for something new to show.
const LOOK_MS: u64 = 100;
/// How many turns' time a finished game, and an opening rack's best play,
/// stay on the board, and the least time.
const END_TURNS: f64 = 3.0;
const LEAST_END_SECONDS: f64 = 2.0;
/// The most threads the engine contributes with (CONTRIBUTE_MAX_THREADS).
const MOST_THREADS: u32 = 255;
/// What the live game followed is called when it is a contribution's.
const FOLLOW_NAME: &str = "birdtest";
const DEFAULT_SERVER: &str = "https://birdtest.org";

/// Where contributing stands.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Contributing {
    /// From the start until the run has ended and its last task is back
    /// with the server.
    pub running: bool,
    pub stopping: bool,
    pub threads: u32,
    pub status: ContributeStatus,
    /// Why the last run ended, or didn't start.
    pub message: String,
    pub failed: bool,
    /// The id of the work the board is done with, while it waits for the
    /// next (0 for none yet).
    pub seen: Option<u64>,
    /// Which of a pair's games the board shows.
    pub game: usize,
}

/// What the settings file says that the window shows.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct ContributeSettings {
    pub api_key: String,
    pub server: String,
}

/// A settings line's name and value; none for a comment or a blank line.
fn setting(line: &str) -> Option<(&str, &str)> {
    let line = line.trim_start_matches('\u{feff}').trim();
    if line.is_empty() || line.starts_with('#') {
        return None;
    }
    Some(match line.split_once(char::is_whitespace) {
        Some((name, value)) => (name, value.trim()),
        None => (line, ""),
    })
}

pub fn read_settings(text: &str) -> ContributeSettings {
    let mut read = ContributeSettings {
        server: DEFAULT_SERVER.into(),
        ..Default::default()
    };
    for (name, value) in text.lines().filter_map(setting) {
        match name {
            "apikey" => read.api_key = value.into(),
            "server" => read.server = value.into(),
            _ => {}
        }
    }
    read
}

/// The settings file with this key (none when empty) and this many threads.
/// Its other lines stay: the identity birdtest gave an anonymous
/// contributor, and whatever was put in it by hand.
pub fn with_settings(text: &str, api_key: &str, threads: u32) -> String {
    let mut lines: Vec<String> = text
        .lines()
        .filter(|line| !matches!(setting(line), Some(("apikey" | "threads", _))))
        .map(String::from)
        .collect();
    if lines.is_empty() {
        lines.push("# MAGPIEdx's settings for contributing to birdtest".into());
    }
    if !api_key.is_empty() {
        lines.push(format!("apikey {api_key}"));
    }
    lines.push(format!("threads {threads}"));
    lines.join("\n") + "\n"
}

/// Whether this is what an API key looks like: `bt_`, then letters, digits
/// and underscores.
pub fn is_api_key(text: &str) -> bool {
    text.strip_prefix("bt_").is_some_and(|rest| {
        !rest.is_empty() && rest.chars().all(|c| c.is_ascii_alphanumeric() || c == '_')
    })
}

/// How many threads this computer runs.
fn cores() -> u32 {
    std::thread::available_parallelism()
        .map_or(1, |cores| cores.get() as u32)
        .min(MOST_THREADS)
}

/// What a kind of task is called.
fn task_kind(kind: &str) -> &str {
    match kind {
        // i18n: a kind of birdtest's tasks.
        "games" => trc!("birdtest task", "games"),
        // i18n: a kind of birdtest's tasks: two games with the same tiles, the seats swapped.
        "game_pairs" => trc!("birdtest task", "game pairs"),
        // i18n: a kind of birdtest's tasks.
        "opening_rack" => trc!("birdtest task", "opening racks"),
        // i18n: a kind of birdtest's tasks: working out what the tiles kept are worth.
        "leave_generation" => trc!("birdtest task", "leave generation"),
        other => other,
    }
}

fn describe(task: &ContributeTask) -> String {
    // i18n: {kind} is a kind of birdtest's tasks, as "game pairs".
    tr!(
        "Task {number}: {name} ({kind})",
        number = task.number,
        name = task.name,
        kind = task_kind(&task.kind)
    )
}

/// What the board waits for before its first game or rack.
fn waiting_for(task: Option<&ContributeTask>) -> &'static str {
    match task {
        None => tr!("Waiting for a task…"),
        // A game is followed from its first move, which such a task's players
        // take a while over.
        Some(task) if task.one_at_a_time => tr!("Waiting for a game's first move…"),
        Some(_) => tr!("Waiting for the next game…"),
    }
}

/// The id of the work a new follow is done with: what was followed before,
/// unless it is still going on, which the board goes back to.
fn done_with(before: Option<&FollowedWork>) -> u64 {
    before.filter(|work| work.over).map_or(0, |work| work.id)
}

/// Why the server ended the run, from what the engine printed: all it said
/// after "Cannot contribute…", which says what to do about it.
fn why_it_ended(diagnostics: &[String]) -> String {
    let lines: Vec<&str> = diagnostics
        .iter()
        .rposition(|line| line.starts_with("Cannot contribute"))
        .map(|at| {
            diagnostics[at..]
                .iter()
                .map(|line| line.trim())
                .filter(|line| !line.is_empty())
                .collect()
        })
        .unwrap_or_default();
    if lines.is_empty() {
        tr!("The run ended.").into()
    } else {
        lines.join(" ")
    }
}

/// Whether a GCG's line is a move, rather than the points for the tiles left
/// at the end of the game.
fn is_move(line: &str) -> bool {
    line.starts_with('>') && !line.contains(" (")
}

/// The moves in a followed game's GCG so far.
pub fn turns_in(gcg: &str) -> usize {
    gcg.lines().filter(|line| is_move(line)).count()
}

/// A followed game's GCG as it was after `turns` moves, with the rack of the
/// player on turn then, which the next move's line gives.
pub fn gcg_after(gcg: &str, turns: usize) -> String {
    let mut lines: Vec<String> = Vec::new();
    let mut moves = 0;
    for line in gcg.lines() {
        if is_move(line) {
            if moves == turns {
                let mut words = line[1..].split_whitespace();
                let player = words.next().unwrap_or("").trim_end_matches(':');
                let rack = words.next().unwrap_or("");
                let second = format!("#player2 {player} ");
                let seat = if gcg.lines().any(|line| line.starts_with(&second)) {
                    2
                } else {
                    1
                };
                lines.push(format!("#rack{seat} {rack}"));
                break;
            }
            moves += 1;
        }
        lines.push(line.into());
    }
    lines.join("\n") + "\n"
}

/// The lexicon a GCG names.
fn gcg_lexicon(gcg: &str) -> &str {
    gcg.lines()
        .find_map(|line| line.strip_prefix("#lexicon "))
        .unwrap_or("")
        .trim()
}

/// An opening rack's GCG with its best play made, and its best plays in the
/// play's note.
pub fn with_best_play(gcg: &str, rack: &str, moves: &[FollowedPlay]) -> String {
    let Some(best) = moves.first() else {
        return gcg.into();
    };
    let played = if let Some(tiles) = best.text.strip_prefix("(exch ") {
        format!("-{}", tiles.trim_end_matches(')'))
    } else if best.text.starts_with('(') {
        "-".into()
    } else {
        best.text.clone()
    };
    let mut lines: Vec<String> = gcg
        .lines()
        .filter(|line| !line.starts_with("#rack"))
        .map(String::from)
        .collect();
    lines.push(format!(">p1: {rack} {played} +{0} {0}", best.score));
    lines.push(format!(
        "#note {}",
        tr!("The best plays with {rack}:", rack)
    ));
    for (at, play) in moves.iter().enumerate() {
        let worth = match play.win_pct {
            Some(win_pct) => crate::i18n::percent(&format!("{win_pct:.1}")),
            None => tr!(
                "equity {equity}",
                equity = crate::i18n::decimal(play.equity, 1)
            ),
        };
        lines.push(format!(
            "#note {}. {}",
            at + 1,
            // i18n: {play} is a move; {worth} is a win %, as "55.1%", or "equity 32.5".
            trn!(
                "{play}, {n} point, {worth}",
                "{play}, {n} points, {worth}",
                play.score.max(0),
                play = play.text,
                worth
            )
        ));
    }
    lines.join("\n") + "\n"
}

impl AppState {
    /// How many threads contribute unless you say: as many as the engine
    /// uses here, every core but one unless Settings ▸ Session says.
    fn automatic_contribute_threads(&self) -> u32 {
        self.engine_config().budget.threads.clamp(1, MOST_THREADS)
    }

    /// How many threads to contribute with: the number chosen, or the
    /// automatic one.
    fn contribute_threads(&self) -> u32 {
        match self.settings.read().contribute_threads {
            0 => self.automatic_contribute_threads(),
            threads => threads.min(MOST_THREADS),
        }
    }

    /// Starts contributing, with this key (none when empty), kept for the
    /// next time, and this many threads.
    pub fn start_contributing(mut self, api_key: &str, threads: u32) {
        if self.contributing.peek().running {
            return;
        }
        let text = with_settings(
            &crate::platform::load_text(SETTINGS_FILE).unwrap_or_default(),
            api_key,
            threads,
        );
        let path = match crate::platform::save_private_text(SETTINGS_FILE, &text) {
            Ok(path) => path,
            Err(message) => {
                self.contributing.set(Contributing {
                    message,
                    failed: true,
                    ..Default::default()
                });
                return;
            }
        };
        self.contributing.set(Contributing {
            running: true,
            threads,
            ..Default::default()
        });
        spawn_forever(async move {
            let ended = self.contribute_until_it_ends(&path).await;
            let stopped = self.contributing.peek().stopping;
            let completed = self.contributing.peek().status.completed;
            self.contribute_engine.set(None);
            let (message, failed) = match ended {
                _ if stopped => (String::new(), false),
                Ok(why) => (why, false),
                Err(why) => (why, true),
            };
            // The window says it itself, when it is open.
            let window_open = *self.dialog.peek() == Some(crate::state::Dialog::Contribute);
            if !message.is_empty() && !window_open {
                let said = tr!("Contributing to birdtest has stopped. {message}", message);
                if failed {
                    self.report(said);
                } else {
                    self.note(said);
                }
            }
            self.contributing.set(Contributing {
                message,
                failed,
                status: ContributeStatus {
                    completed,
                    ..Default::default()
                },
                ..Default::default()
            });
        });
    }

    /// Runs the contribution to its end: why it ended.
    async fn contribute_until_it_ends(mut self, settings: &str) -> Result<String, String> {
        let engine = Engine::connect(self.engine_config())
            .await
            .map_err(|error| error.to_string())?;
        self.contribute_engine.set(Some(engine.clone()));
        if self.contributing.peek().stopping {
            return Ok(String::new());
        }
        engine
            .start_contributing(settings)
            .await
            .map_err(|error| error.to_string())?;
        loop {
            let seen = self.contributing.peek().seen;
            let status = engine
                .contribute_status(seen)
                .await
                .map_err(|error| error.to_string())?;
            if !status.running {
                return match status.error {
                    Some(error) => Err(error),
                    None => Ok(why_it_ended(&engine.diagnostics())),
                };
            }
            // Written only when it says something new: everything that shows
            // it draws again.
            let changed = self.contributing.peek().status != status;
            if changed {
                self.contributing.write().status = status;
            }
            crate::platform::sleep_ms(POLL_MS).await;
        }
    }

    /// Stops contributing. The task under way goes back to birdtest, for
    /// another contributor.
    pub fn stop_contributing(mut self) {
        if !self.contributing.peek().running {
            return;
        }
        self.contributing.write().stopping = true;
        let engine = self.contribute_engine.peek().clone();
        if let Some(engine) = engine {
            spawn_forever(async move {
                if let Err(error) = engine.stop_contributing().await {
                    self.report(error);
                }
            });
        }
    }

    /// Whether the board follows the contribution.
    pub fn following_contribution(&self) -> bool {
        let status = self.live.read();
        status.contribution && status.game.is_some()
    }

    /// Whether the board follows a contribution that goes on without it:
    /// to stop following it asks whether to stop contributing too
    /// (Dialog::StopFollowing).
    pub fn follows_running_contribution(&self) -> bool {
        let contributing = self.contributing.peek();
        let status = self.live.peek();
        status.contribution
            && status.game.is_some()
            && contributing.running
            && !contributing.stopping
    }

    /// Follows on the board what the contribution works on.
    pub fn follow_contribution(mut self) {
        if !self.contributing.peek().running || !self.follow_in_a_tab() {
            return;
        }
        let generation = {
            let mut status = self.live.write();
            status.generation += 1;
            status.game = Some(FOLLOW_NAME.into());
            status.contribution = true;
            status.tab = Some(self.game_tabs.peek().live);
            status.message = waiting_for(self.contributing.peek().status.task.as_ref()).into();
            status.failed = false;
            status.ended = false;
            status.rule = None;
            status.generation
        };
        self.dialog.set(None);
        spawn_forever(async move {
            self.show_contribution(generation).await;
            self.contributing.write().seen = None;
        });
    }

    /// Whether the follow started as `generation` goes on.
    fn follows(&self, generation: u64) -> bool {
        self.live.peek().generation == generation
    }

    fn say_live(mut self, message: String, failed: bool) {
        let said = {
            let status = self.live.peek();
            status.message == message && status.failed == failed
        };
        if !said {
            let mut status = self.live.write();
            status.message = message;
            status.failed = failed;
        }
    }

    /// Shows a followed game, or tells why not: whether it was shown.
    async fn show_followed(mut self, gcg: &str, fresh: bool, message: String) -> bool {
        let lexicon = gcg_lexicon(gcg);
        let installed = self.lexica.peek().iter().any(|known| known.name == lexicon);
        if !installed {
            self.say_live(
                tr!(
                    "{lexicon} isn't installed: add it in Lexicons… to watch its games",
                    lexicon
                ),
                true,
            );
            return false;
        }
        match self.follow_gcg(gcg, fresh).await {
            Ok(()) => {
                // Nothing here is yours to save.
                let shown = self.record.peek().clone();
                self.saved_game.set(shown);
                self.say_live(message, false);
                true
            }
            Err(error) => {
                self.say_live(tr!("Couldn't show the game: {error}", error), true);
                false
            }
        }
    }

    /// Whether the board is at the latest turn, so that it can go on to
    /// another game. Gone back to look at a turn, it stays with this one.
    fn at_the_latest_turn(&self) -> bool {
        let end = self
            .record
            .peek()
            .as_ref()
            .map_or(0, |record| record.event_count());
        *self.cursor.peek() >= end
    }

    /// Waits `seconds`, and until the board is at the latest turn, or until
    /// the pair's other game than `game` is asked for: whether the follow
    /// goes on.
    async fn linger(self, generation: u64, seconds: f64, game: Option<usize>) -> bool {
        let mut waited = 0.0;
        while waited < seconds || !self.at_the_latest_turn() {
            let asked = self.contributing.peek().game.min(1);
            if game.is_some_and(|game| game != asked) {
                return true;
            }
            crate::platform::sleep_ms(LOOK_MS).await;
            waited += LOOK_MS as f64 / 1000.0;
            if !self.follows(generation) {
                return false;
            }
        }
        true
    }

    /// Shows one piece of work after another until the follow stops.
    async fn show_contribution(mut self, generation: u64) {
        let mut done = done_with(self.contributing.peek().status.follow.as_ref());
        let mut waiting = true;
        while self.follows(generation) {
            let (running, next) = {
                let contributing = self.contributing.peek();
                let next = contributing
                    .status
                    .follow
                    .as_ref()
                    .filter(|work| work.id != done)
                    .cloned();
                (contributing.running, next)
            };
            if let Some(work) = next {
                self.contributing.write().seen = None;
                done = work.id;
                waiting = false;
                let shown = if work.rack.is_some() {
                    self.show_rack(generation, work).await
                } else {
                    self.show_games(generation, work).await
                };
                // What can't be shown isn't asked for again at once.
                if !shown && !self.linger(generation, LEAST_END_SECONDS, None).await {
                    return;
                }
                continue;
            }
            if !running {
                let mut status = self.live.write();
                status.ended = true;
                status.failed = false;
                status.message = tr!("MAGPIE is no longer contributing.").into();
                return;
            }
            if self.contributing.peek().seen != Some(done) {
                self.contributing.write().seen = Some(done);
            }
            if waiting {
                let message = waiting_for(self.contributing.peek().status.task.as_ref());
                self.say_live(message.into(), false);
            }
            crate::platform::sleep_ms(LOOK_MS).await;
        }
    }

    /// The work followed as it is now: as last seen, once the run has gone
    /// on to other work or ended.
    fn work_now(&self, last: FollowedWork) -> FollowedWork {
        let contributing = self.contributing.peek();
        match &contributing.status.follow {
            Some(work) if work.id == last.id => work.clone(),
            _ if !contributing.running => FollowedWork { over: true, ..last },
            _ => last,
        }
    }

    fn turn_seconds(&self) -> f64 {
        self.settings.peek().contribute_turn_seconds
    }

    fn end_seconds(&self) -> f64 {
        (self.turn_seconds() * END_TURNS).max(LEAST_END_SECONDS)
    }

    /// An opening rack: the rack on the empty board, then its best play.
    async fn show_rack(self, generation: u64, mut work: FollowedWork) -> bool {
        let rack = work.rack.clone().unwrap_or_default();
        let which = tr!(
            "Opening rack {number} of {count}",
            number = work.index + 1,
            count = work.count
        );
        if !self
            .show_followed(
                &work.gcg,
                true, // i18n: {which} is "Opening rack 3 of 100".
                tr!("{which}: finding the best plays", which),
            )
            .await
        {
            return false;
        }
        if !self.linger(generation, self.turn_seconds(), None).await {
            return true;
        }
        while !work.over {
            crate::platform::sleep_ms(LOOK_MS).await;
            if !self.follows(generation) {
                return true;
            }
            work = self.work_now(work);
        }
        // A task cut short leaves its rack without plays.
        if !work.moves.is_empty() {
            let gcg = with_best_play(&work.gcg, &rack, &work.moves);
            if !self.show_followed(&gcg, false, which).await {
                return false;
            }
        }
        self.linger(generation, self.end_seconds(), None).await;
        true
    }

    /// A game, or a pair's two: each turn by turn, no faster than the pace
    /// set and no sooner than it is played.
    async fn show_games(mut self, generation: u64, mut work: FollowedWork) -> bool {
        // How many turns of each game the board has shown; none before its
        // empty board.
        let mut shown: [Option<usize>; 2] = [None, None];
        let mut on_board: Option<usize> = None;
        self.contributing.write().game = 0;
        loop {
            if !self.follows(generation) {
                return true;
            }
            work = self.work_now(work);
            let at = self.contributing.peek().game.min(1);
            let Some(game) = work.games.get(at) else {
                if work.over {
                    return true;
                }
                crate::platform::sleep_ms(LOOK_MS).await;
                continue;
            };
            let turns = turns_in(&game.gcg);
            let other = 1 - at;
            if on_board != Some(at) || shown[at].is_some_and(|shown| shown < turns) {
                // The other game of a pair comes back as far as it was shown.
                let next = match shown[at] {
                    None => 0,
                    Some(shown) if on_board == Some(at) => shown + 1,
                    Some(shown) => shown,
                };
                let which = match (work.games.len(), at) {
                    (1, _) => tr!("Game"),
                    (_, 0) => tr!("Game 1 of a pair"),
                    _ => tr!("Game 2 of a pair"),
                };
                if !self
                    .show_followed(
                        &gcg_after(&game.gcg, next),
                        on_board != Some(at),
                        which.to_string(),
                    )
                    .await
                {
                    return false;
                }
                shown[at] = Some(next);
                on_board = Some(at);
                self.wait_a_turn(generation, at).await;
                continue;
            }
            // This game is shown as far as it goes. Once it is over, the
            // other game of the pair is next, then other work.
            if game.over || work.over {
                let other_left = work.games.get(other).is_some_and(|game| {
                    shown[other].is_none_or(|shown| shown < turns_in(&game.gcg))
                });
                if other_left || work.over {
                    if !self.linger(generation, self.end_seconds(), Some(at)).await {
                        return true;
                    }
                    if self.contributing.peek().game.min(1) != at {
                        continue;
                    }
                    if !other_left {
                        return true;
                    }
                    self.contributing.write().game = other;
                    continue;
                }
            }
            crate::platform::sleep_ms(LOOK_MS).await;
        }
    }

    /// Waits a turn's time, or until the pair's other game is asked for.
    async fn wait_a_turn(self, generation: u64, game: usize) {
        let mut waited = 0.0;
        while waited < self.turn_seconds()
            && self.follows(generation)
            && self.contributing.peek().game.min(1) == game
        {
            crate::platform::sleep_ms(LOOK_MS).await;
            waited += LOOK_MS as f64 / 1000.0;
        }
    }
}

/// The status bar's sign that MAGPIE is contributing, which opens the
/// window.
#[component]
pub fn ContributeChip() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let contributing = state.contributing.read();
    if !contributing.running {
        return rsx! {};
    }
    let threads = trn!("{n} thread", "{n} threads", contributing.threads);
    let task = contributing
        .status
        .task
        .as_ref()
        .map_or_else(|| tr!("Waiting for a task").to_string(), describe);
    let label = if contributing.stopping {
        tr!("Stopping…")
    } else {
        // i18n: a chip: MAGPIE is contributing to birdtest.
        tr!("Contributing")
    };
    rsx! {
        button {
            class: "annotation-chip contribute-chip",
            // i18n: {threads} is "7 threads"; {task} what it is doing, as "Task 3: … (games)".
            title: tr!("Contributing to birdtest on {threads}. {task}. Open the window.", threads, task),
            onclick: move |_| dialog.set(Some(crate::state::Dialog::Contribute)),
            span { class: "contribute-dot", "aria-hidden": "true" }
            "{label}"
        }
    }
}

/// Contribute, in the top row.
#[component]
pub fn ContributeDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let saved =
        use_hook(|| read_settings(&crate::platform::load_text(SETTINGS_FILE).unwrap_or_default()));
    let mut settings = state.settings;
    let chosen_threads = settings.read().contribute_threads;
    let automatic_threads = state.automatic_contribute_threads();
    let most = cores()
        .max(automatic_threads)
        .max(chosen_threads.min(MOST_THREADS));
    let initial_key = saved.api_key.clone();
    let mut api_key = use_signal(move || initial_key.clone());
    let mut show_key = use_signal(|| false);
    let contributing = state.contributing.read().clone();
    let running = contributing.running;
    let key = api_key.read().trim().to_string();
    let key_fits = key.is_empty() || is_api_key(&key);
    let turn_seconds = state.settings.read().contribute_turn_seconds;
    let following = state.following_contribution();
    let completed = trn!(
        "{n} task finished",
        "{n} tasks finished",
        contributing.status.completed
    );
    let task = contributing.status.task.as_ref().map(describe);
    if !crate::platform::CONTRIBUTE {
        return rsx! {
            h2 { {tr!("Contribute to birdtest")} }
            p { {tr!("Contributing is only available on the desktop app.")} }
            div { class: "dialog-actions",
                button { onclick: move |_| dialog.set(None), {trc!("verb", "Close")} }
            }
        };
    }
    rsx! {
        h2 { {tr!("Contribute to birdtest")} }
        p { class: "muted small",
            {tr!("Birdtest tries out changes to MAGPIE by having computers like yours play games and analyze positions. MAGPIE works through its tasks, sending the results to {server}, until you stop it.", server = saved.server)}
        }
        form {
            class: "contribute-form",
            onsubmit: move |event| {
                event.prevent_default();
                if !running && key_fits {
                    state.start_contributing(api_key.read().trim(), state.contribute_threads());
                }
            },
            label { class: "contribute-row",
                span { {tr!("API key (optional)")} }
                span { class: "contribute-key",
                    input {
                        r#type: if *show_key.read() { "text" } else { "password" },
                        autocomplete: "off",
                        spellcheck: "false",
                        placeholder: "bt_…",
                        disabled: running,
                        initial_value: "{saved.api_key}",
                        oninput: move |event| api_key.set(event.value()),
                    }
                    button {
                        r#type: "button",
                        class: "quiet",
                        onclick: move |_| {
                            let shown = *show_key.peek();
                            show_key.set(!shown);
                        },
                        if *show_key.read() { {trc!("verb", "Hide")} } else { {trc!("verb", "Show")} }
                    }
                }
            }
            p { class: if key_fits { "muted small contribute-hint" } else { "notice small contribute-hint" },
                if key_fits {
                    {tr!("A key from your birdtest account credits the work to you. Without one you contribute anonymously.")}
                } else {
                    {tr!("An API key is bt_ and then letters, digits and underscores.")}
                }
            }
            label { class: "contribute-row",
                span { {tr!("Threads")} }
                span { class: "contribute-value",
                select {
                    title: tr!("How many threads contribute. More is faster, and leaves less of the computer for your own analysis and other programs. Automatic is as many as MAGPIEdx's own analysis uses: all but one, unless Settings ▸ Session sets another number."),
                    disabled: running,
                    onchange: move |event| {
                        if let Ok(count) = event.value().parse::<u32>() {
                            settings.write().contribute_threads = count;
                        }
                    },
                    option { value: "0", selected: chosen_threads == 0, {tr!("Automatic ({threads})", threads = automatic_threads)} }
                    for count in 1..=most {
                        option { key: "{count}", value: "{count}", selected: chosen_threads == count, "{count}" }
                    }
                }
                span { class: "muted small", // i18n: after a number of threads: {cores} is how many the computer has.
                {tr!("of this computer's {cores}", cores = cores())} }
                }
            }
            label { class: "contribute-row",
                span { {tr!("Seconds a turn when following")} }
                crate::components::settings::NumberInput {
                    value: turn_seconds,
                    min: 0.2,
                    max: 30.0,
                    step: 0.1,
                    title: tr!("Following along, the board shows a turn no faster than this"),
                    onchange: move |seconds| {
                        let mut settings = state.settings;
                        settings.write().contribute_turn_seconds = seconds;
                    },
                }
            }
            if running {
                div { class: "contribute-status", role: "status",
                    if contributing.stopping {
                        p { {tr!("Stopping, and handing the task back…")} }
                    } else {
                        p { {task.unwrap_or_else(|| tr!("Waiting for a task…").into())} }
                    }
                    p { class: "muted small", "{completed}" }
                }
            } else if !contributing.message.is_empty() {
                p { class: if contributing.failed { "error-text" } else { "notice" }, role: "status", "{contributing.message}" }
            }
            div { class: "actions",
                button { r#type: "button", onclick: move |_| dialog.set(None), {trc!("verb", "Close")} }
                if running {
                    button {
                        r#type: "button",
                        disabled: contributing.stopping,
                        onclick: move |_| state.stop_contributing(),
                        {tr!("Stop contributing")}
                    }
                    if following {
                        button { r#type: "button", onclick: move |_| state.stop_following(), {tr!("Stop following")} }
                    } else {
                        button {
                            r#type: "button",
                            class: "primary",
                            title: tr!("Show the games, game pairs and opening racks MAGPIE is working on, on the board, in a tab of their own"),
                            disabled: contributing.stopping,
                            onclick: move |_| state.follow_contribution(),
                            {tr!("Follow on the board")}
                        }
                    }
                } else {
                    button { r#type: "submit", class: "primary", disabled: !key_fits, {tr!("Start contributing")} }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const GAME: &str = "#character-encoding UTF-8\n#lexicon CSW24\n#player1 p2 P2 static\n#player2 p1 P1 static\n>p2: AEINRST 8D STAINER +70 70\n>p1: ABCDEFG -ABC +0 0\n>p2: EE 9D EE +12 82\n>p2: (DEFG) +18 100\n";

    #[test]
    fn the_settings_file_keeps_its_other_lines() {
        assert_eq!(
            with_settings("", "", 4),
            "# MAGPIEdx's settings for contributing to birdtest\nthreads 4\n"
        );
        let text = "# mine\nserver http://localhost:1\nthreads 2\nuuid abc\napikey bt_old\n";
        let changed = with_settings(text, "bt_new", 6);
        assert_eq!(
            changed,
            "# mine\nserver http://localhost:1\nuuid abc\napikey bt_new\nthreads 6\n"
        );
        assert_eq!(
            read_settings(&changed),
            ContributeSettings {
                api_key: "bt_new".into(),
                server: "http://localhost:1".into()
            }
        );
        // The key goes when the box is emptied.
        assert!(!with_settings(&changed, "", 6).contains("apikey"));
        assert_eq!(read_settings("").server, DEFAULT_SERVER);
        assert_eq!(read_settings("# apikey bt_x\n").api_key, "");
    }

    #[test]
    fn it_contributes_with_the_engines_threads_unless_told() {
        crate::score_edit::tests::with_state(|mut state| {
            // Other tests' settings stay out of it.
            state.settings.set(crate::state::Settings::default());
            let engines = crate::platform::engine_config().budget.threads;
            assert_eq!(state.contribute_threads(), engines);
            state.settings.write().threads = 3;
            assert_eq!(state.contribute_threads(), 3);
            state.settings.write().contribute_threads = 2;
            assert_eq!(state.contribute_threads(), 2);
        });
    }

    #[test]
    fn a_key_is_told_from_other_text() {
        assert!(is_api_key("bt_Ab3_x"));
        for text in ["", "bt_", "bt_a b", "sk_abc", "bt_a\nserver x"] {
            assert!(!is_api_key(text), "{text}");
        }
    }

    #[test]
    fn a_game_is_shown_turn_by_turn() {
        assert_eq!(turns_in(GAME), 3);
        let start = gcg_after(GAME, 0);
        assert!(start.ends_with("P1 static\n#rack1 AEINRST\n"));
        assert!(!start.contains('>'));
        let first = gcg_after(GAME, 1);
        assert!(first.ends_with("8D STAINER +70 70\n#rack2 ABCDEFG\n"));
        // The points for the tiles left come with the last move.
        assert_eq!(gcg_after(GAME, 3), GAME);
        // A game still being played ends with the rack on turn.
        let live = first.clone();
        assert_eq!(turns_in(&live), 1);
        assert_eq!(gcg_after(&live, 1), live);
        assert_eq!(gcg_lexicon(GAME), "CSW24");
    }

    #[test]
    fn an_opening_racks_best_play_is_made() {
        let gcg = "#lexicon CSW24\n#player1 p1 A\n#player2 p2 B\n#rack1 AEINRST\n";
        let play = |text: &str, score: i32, win_pct: Option<f64>| FollowedPlay {
            text: text.into(),
            score,
            equity: f64::from(score) + 1.25,
            win_pct,
        };
        let shown = with_best_play(
            gcg,
            "AEINRST",
            &[
                play("8D STAINER", 70, None),
                play("8D RETAINS", 68, Some(61.25)),
            ],
        );
        assert!(shown.contains("\n>p1: AEINRST 8D STAINER +70 70\n#note The best plays"));
        assert!(shown.contains("#note 1. 8D STAINER, 70 points, equity 71.2"));
        assert!(shown.contains("#note 2. 8D RETAINS, 68 points, 61.2%"));
        assert!(!shown.contains("#rack1"));
        let exchanged = with_best_play(gcg, "AEINRST", &[play("(exch AE)", 0, None)]);
        assert!(exchanged.contains(">p1: AEINRST -AE +0 0\n"));
        let passed = with_best_play(gcg, "AEINRST", &[play("(Pass)", 0, None)]);
        assert!(passed.contains(">p1: AEINRST - +0 0\n"));
        assert_eq!(with_best_play(gcg, "AEINRST", &[]), gcg);
    }

    #[test]
    fn a_new_follow_goes_back_to_work_still_going_on() {
        let work = |over| FollowedWork {
            id: 4,
            over,
            ..Default::default()
        };
        assert_eq!(done_with(None), 0);
        assert_eq!(done_with(Some(&work(false))), 0);
        assert_eq!(done_with(Some(&work(true))), 4);
    }

    #[test]
    fn the_wait_says_what_it_is_for() {
        let task = |one_at_a_time| ContributeTask {
            one_at_a_time,
            ..Default::default()
        };
        assert_eq!(waiting_for(None), "Waiting for a task…");
        assert_eq!(
            waiting_for(Some(&task(true))),
            "Waiting for a game's first move…"
        );
        assert_eq!(
            waiting_for(Some(&task(false))),
            "Waiting for the next game…"
        );
    }

    #[test]
    fn the_servers_reason_is_told() {
        let lines = |text: &str| text.lines().map(String::from).collect::<Vec<_>>();
        assert_eq!(
            why_it_ended(&lines(
                "[1] started task #1\n\nCannot contribute to any available job.\n\nToo old.\nUpdate MAGPIE."
            )),
            "Cannot contribute to any available job. Too old. Update MAGPIE."
        );
        assert_eq!(
            why_it_ended(&lines("[1] started task #1")),
            "The run ended."
        );
    }
}
