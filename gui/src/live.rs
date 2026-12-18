//! Games that grow while you watch them: a woogles.io game followed as it
//! is played (platform/woogles.rs, desktop), and annotation mode's GCG
//! (annotation.rs). Each change loads the whole game again. The board
//! stays at the latest turn unless you have gone back to another; then a
//! chip says how many turns there are past the one shown, and goes to the
//! latest.

use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use futures::StreamExt;
use magpie_client::types::ChallengeRule;
use std::rc::Rc;

pub use crate::platform::LiveUpdate;

/// How long, with no game to follow, before the lobby is read again.
const LOBBY_RETRY_SECONDS: u64 = 30;
/// The most games passed over (ended, or not followed) that the search for
/// the top game remembers.
const MOST_PASSED_OVER: usize = 20;

/// A game being played on woogles.io, from its lobby.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct LiveGame {
    pub id: String,
    /// Each player's name and rating.
    pub players: Vec<(String, String)>,
    pub lexicon: String,
    pub time_control: String,
    pub challenge_rule: Option<ChallengeRule>,
}

impl LiveGame {
    /// The players' ratings added up; a rating's digits are read up to
    /// anything else (a provisional "1500?" is 1500), and none counts 0.
    pub fn combined_rating(&self) -> u32 {
        self.players
            .iter()
            .map(|(_, rating)| {
                rating
                    .trim()
                    .chars()
                    .take_while(char::is_ascii_digit)
                    .collect::<String>()
                    .parse::<u32>()
                    .unwrap_or(0)
            })
            .sum()
    }
}

/// The game followed, if any, and the lobby's games.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct LiveStatus {
    /// The id of the game followed.
    pub game: Option<String>,
    /// Bumped each time a follow starts or stops.
    pub generation: u64,
    pub message: String,
    pub failed: bool,
    /// The followed game's challenge rule, which the game shown is under.
    pub rule: Option<ChallengeRule>,
    pub ended: bool,
    /// The lobby's games, once read.
    pub lobby: Option<Vec<LiveGame>>,
    pub lobby_loading: bool,
    /// Looking for the top game being played, to follow it.
    pub searching: bool,
    /// The games the search for the top game passes over: those that ended
    /// while followed, and those that couldn't be followed.
    pub passed_over: Vec<String>,
}

/// The game whose players' ratings add up to the most (the first of those
/// that tie), of those not passed over.
pub fn top_game<'a>(games: &'a [LiveGame], passed_over: &[String]) -> Option<&'a LiveGame> {
    games
        .iter()
        .filter(|game| !passed_over.contains(&game.id))
        .min_by_key(|game| std::cmp::Reverse(game.combined_rating()))
}

/// The games being played on woogles.io now, the strongest first.
async fn read_lobby() -> Result<Vec<LiveGame>, String> {
    let (mut updates, handle) = crate::platform::woogles::follow(None);
    // Kept until the lobby is read: dropping it stops the read.
    let _handle = handle;
    while let Some(update) = updates.next().await {
        match update {
            LiveUpdate::Lobby(mut found) => {
                found.sort_by_key(|game| std::cmp::Reverse(game.combined_rating()));
                return Ok(found);
            }
            LiveUpdate::Failed(message) => return Err(message),
            _ => {}
        }
    }
    Ok(Vec::new())
}

/// A woogles.io game's id, from its link or itself.
pub fn woogles_game_id(text: &str) -> Option<String> {
    let text = text.trim().trim_end_matches('/');
    let id = match text.rfind("/game/") {
        Some(at) => &text[at + "/game/".len()..],
        None if !text.contains('/') => text,
        None => return None,
    };
    let id = id.split(['?', '#', '/']).next().unwrap_or("");
    (!id.is_empty() && id.chars().all(|c| c.is_ascii_alphanumeric())).then(|| id.to_string())
}

impl AppState {
    /// Follows a woogles.io game, by its link or id.
    pub fn follow_woogles(mut self, link: &str) {
        let Some(id) = woogles_game_id(link) else {
            self.report("That isn't a woogles.io game's link or id.");
            return;
        };
        self.stop_following();
        // The game followed takes the place of a game against MAGPIE, as
        // Open's does, with its clocks and Stop playing; one still being
        // played keeps its tab, and the game followed takes a new one,
        // opened before the follow starts (leaving a tab stops its follow).
        if self.playing_magpie() {
            self.new_game_tab_now();
        }
        self.play.set(None);
        let (mut updates, handle) = crate::platform::woogles::follow(Some(id.clone()));
        self.live_follow.set(Some(Rc::new(handle)));
        let generation = {
            let mut status = self.live.write();
            status.generation += 1;
            status.game = Some(id.clone());
            status.message = "Joining the game…".into();
            status.failed = false;
            status.ended = false;
            status.rule = None;
            status.generation
        };
        self.dialog.set(None);
        spawn_forever(async move {
            let mut first = true;
            // Following the top game, a game that ends (or can't be
            // followed) gives way to the top game being played then.
            let follow_top = move || self.settings.peek().follow_top_woogles;
            while let Some(update) = updates.next().await {
                if self.live.peek().generation != generation {
                    return;
                }
                match update {
                    LiveUpdate::Game { gcg, rule, ended } => {
                        {
                            let mut status = self.live.write();
                            status.rule = Some(rule);
                            status.ended = ended;
                            status.failed = false;
                            status.message = if ended {
                                "The game is over.".into()
                            } else {
                                "Live".into()
                            };
                        }
                        // The first time, the game is shown at its latest turn.
                        match self.follow_gcg(&gcg, first).await {
                            Ok(()) => first = false,
                            Err(_) if first && follow_top() => {
                                self.follow_next_top(&id);
                                return;
                            }
                            Err(message) => {
                                let mut status = self.live.write();
                                status.failed = true;
                                status.message =
                                    format!("Couldn't read the game's latest turn: {message}");
                            }
                        }
                        if ended && follow_top() && self.live.peek().generation == generation {
                            self.follow_next_top(&id);
                            return;
                        }
                    }
                    LiveUpdate::Ended if follow_top() => {
                        self.follow_next_top(&id);
                        return;
                    }
                    LiveUpdate::Ended => {
                        let mut status = self.live.write();
                        status.ended = true;
                        status.message = "The game is over.".into();
                    }
                    LiveUpdate::Failed(_) if first && follow_top() => {
                        self.follow_next_top(&id);
                        return;
                    }
                    LiveUpdate::Status(message) => self.live.write().message = message,
                    LiveUpdate::Failed(message) => {
                        let mut status = self.live.write();
                        status.failed = true;
                        status.message = message;
                    }
                    LiveUpdate::Lobby(_) => {}
                }
            }
        });
    }

    /// Stops following; the game stays as it was.
    pub fn stop_following(mut self) {
        if let Some(handle) = self.live_follow.write().take() {
            handle.stop();
        }
        let mut status = self.live.write();
        status.generation += 1;
        status.game = None;
        status.rule = None;
        status.message.clear();
        status.failed = false;
        status.searching = false;
    }

    /// Follows the top game being played: the one whose players' ratings
    /// add up to the most, of those not `passed_over`. With none, the
    /// lobby is read again every LOBBY_RETRY_SECONDS until one is played or
    /// the search is stopped.
    pub fn follow_top_woogles(mut self, passed_over: Vec<String>) {
        self.stop_following();
        let generation = {
            let mut status = self.live.write();
            status.searching = true;
            status.passed_over = passed_over.clone();
            status.message = "Finding the top game being played…".into();
            status.generation
        };
        spawn_forever(async move {
            loop {
                let found = read_lobby().await;
                if self.live.peek().generation != generation {
                    return;
                }
                let waiting = match found {
                    Ok(games) => {
                        let top = top_game(&games, &passed_over).map(|game| game.id.clone());
                        self.live.write().lobby = Some(games);
                        if let Some(id) = top {
                            self.follow_woogles(&id);
                            return;
                        }
                        format!("No other game is being played; looking again in {LOBBY_RETRY_SECONDS} s.")
                    }
                    Err(message) => format!(
                        "Couldn't read the games being played ({message}); looking again in {LOBBY_RETRY_SECONDS} s."
                    ),
                };
                self.live.write().message = waiting;
                for _ in 0..LOBBY_RETRY_SECONDS * 2 {
                    crate::platform::sleep_ms(500).await;
                    if self.live.peek().generation != generation {
                        return;
                    }
                }
            }
        });
    }

    /// Passes over the game followed, which ended or couldn't be followed,
    /// for the top game being played now.
    fn follow_next_top(self, id: &str) {
        let mut passed_over = self.live.peek().passed_over.clone();
        passed_over.retain(|passed| passed != id);
        passed_over.push(id.to_string());
        let excess = passed_over.len().saturating_sub(MOST_PASSED_OVER);
        passed_over.drain(..excess);
        self.follow_top_woogles(passed_over);
    }

    /// Reads the games being played on woogles.io now.
    pub fn load_lobby(mut self) {
        {
            let mut status = self.live.write();
            status.lobby_loading = true;
            status.lobby = None;
        }
        spawn_forever(async move {
            let found = read_lobby().await;
            let mut status = self.live.write();
            status.lobby_loading = false;
            match found {
                Ok(games) => status.lobby = Some(games),
                Err(message) => {
                    status.lobby = Some(Vec::new());
                    status.failed = true;
                    status.message = message;
                }
            }
        });
    }

    /// The followed game's challenge rule, while the game shown is it.
    pub fn live_rule(&self) -> Option<ChallengeRule> {
        let status = self.live.read();
        status.game.as_ref().and(status.rule)
    }

    /// Loads a game that grows while you watch it: at its latest turn when
    /// it is `fresh` or the board was at the latest turn (or showed another
    /// game), else at the turn shown.
    /// The engine's refusal is passed on, for the live chip to show.
    pub(crate) async fn follow_gcg(self, gcg: &str, fresh: bool) -> Result<(), String> {
        let Some(engine) = self.engine() else {
            return Ok(());
        };
        let fallback = self.settings.peek().lexicon.clone();
        let record = engine
            .import_gcg(gcg, &fallback, None)
            .await
            .map_err(|error| error.to_string())?;
        let end = record.event_count();
        let shown = self.record.peek().as_ref().filter(|_| !fresh).map(|shown| {
            let cursor = *self.cursor.peek();
            (
                shown.players == record.players,
                cursor >= shown.event_count(),
                cursor,
            )
        });
        match shown {
            Some((true, false, cursor)) => self.set_record(record, cursor.min(end)),
            Some((true, true, _)) => self.set_record(record, end),
            _ => self.show_record_fresh(record, end),
        }
        Ok(())
    }
}

/// The followed game, beside the menus: whether it is live, how many turns
/// it has past the one shown (going to the latest), and a stop.
#[component]
pub fn LiveChip() -> Element {
    let state = use_context::<AppState>();
    let status = state.live.read().clone();
    if status.game.is_none() && !status.searching {
        return rsx! {};
    }
    let follow_top = state.settings.read().follow_top_woogles;
    let end = state
        .record
        .read()
        .as_ref()
        .map_or(0, |record| record.event_count());
    let cursor = *state.cursor.read();
    let ahead = end.saturating_sub(cursor);
    let label = if status.searching {
        "Finding the top game…".to_string()
    } else if status.failed {
        "Live: error".to_string()
    } else if status.ended {
        "Game over".to_string()
    } else {
        "Live".to_string()
    };
    rsx! {
        div { class: "live-chip", role: "status",
            span { class: if status.ended || status.searching { "live-dot ended" } else { "live-dot" }, "aria-hidden": "true" }
            span { title: "{status.message}", "{label}" }
            if follow_top && !status.searching {
                span { class: "muted small", title: "When this game ends, the top game being played then is followed", "· top game" }
            }
            if ahead > 0 {
                button {
                    class: "quiet",
                    title: "Go to the latest turn",
                    onclick: move |_| state.navigate(end),
                    if ahead == 1 { "1 new turn" } else { "{ahead} new turns" }
                }
            }
            button {
                class: "quiet",
                title: if status.searching { "Stop looking for a game to follow" } else { "Stop following the game; it stays as it is" },
                "aria-label": "Stop following",
                onclick: move |_| state.stop_following(),
                "×"
            }
        }
    }
}

/// Follow a woogles.io game: by its link, or from the games being played.
#[component]
pub fn FollowWooglesDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut link = use_signal(String::new);
    let status = state.live.read().clone();
    use_hook(move || {
        if crate::platform::FOLLOW_WOOGLES && state.live.peek().lobby.is_none() {
            state.load_lobby();
        }
    });
    rsx! {
        h2 { "Follow a Woogles game" }
        if !crate::platform::FOLLOW_WOOGLES {
            p { "Following woogles.io games is only available on the desktop app." }
        } else {
            p { class: "muted small",
                "The board follows the game as it is played. Go back to look at a turn, and the game carries on without moving the board."
            }
            form {
                class: "follow-form",
                onsubmit: move |event| {
                    event.prevent_default();
                    state.follow_woogles(&link.read());
                },
                input {
                    r#type: "text",
                    placeholder: "https://woogles.io/game/… or the game's id",
                    "aria-label": "Game link or id",
                    value: "{link}",
                    oninput: move |event| link.set(event.value()),
                }
                button { r#type: "submit", class: "primary", disabled: woogles_game_id(&link.read()).is_none(), "Follow" }
            }
            div { class: "follow-top",
                button {
                    title: "Follow the game being played whose players' ratings add up to the most",
                    onclick: move |_| {
                        dialog.set(None);
                        state.follow_top_woogles(Vec::new());
                    },
                    "Follow the top game"
                }
                label { class: "check",
                    title: "When the game followed ends, follow the game being played then whose players' ratings add up to the most, and so on",
                    input {
                        r#type: "checkbox",
                        checked: state.settings.read().follow_top_woogles,
                        onchange: move |event| {
                            let mut settings = state.settings;
                            settings.write().follow_top_woogles = event.checked();
                        },
                    }
                    "Keep following the top game: when a game ends, follow the top game being played then"
                }
            }
            div { class: "lobby-head",
                h3 { "Being played now" }
                button {
                    class: "quiet",
                    disabled: status.lobby_loading,
                    onclick: move |_| state.load_lobby(),
                    "Refresh"
                }
            }
            if status.lobby_loading {
                p { class: "muted small", "Reading the lobby…" }
            } else if let Some(games) = status.lobby.clone() {
                if games.is_empty() {
                    p { class: "muted small",
                        if status.failed { "{status.message}" } else { "No games are being played." }
                    }
                } else {
                    div { class: "lobby-list",
                        table { class: "choices",
                            thead {
                                tr {
                                    th { "Players" }
                                    th { "Lexicon" }
                                    th { "Time" }
                                    th {}
                                }
                            }
                            tbody {
                                for game in games {
                                    tr { key: "{game.id}",
                                        td {
                                            {
                                                game.players
                                                    .iter()
                                                    .map(|(name, rating)| if rating.is_empty() { name.clone() } else { format!("{name} ({rating})") })
                                                    .collect::<Vec<_>>()
                                                    .join(" vs ")
                                            }
                                        }
                                        td { class: "mono", "{game.lexicon}" }
                                        td { class: "muted small", "{game.time_control}" }
                                        td {
                                            button {
                                                onclick: {
                                                    let id = game.id.clone();
                                                    move |_| state.follow_woogles(&id)
                                                },
                                                "Follow"
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        div { class: "dialog-actions",
            button { onclick: move |_| dialog.set(None), "Close" }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_game_link_gives_its_id() {
        assert_eq!(
            woogles_game_id("https://woogles.io/game/AbC123xy").as_deref(),
            Some("AbC123xy")
        );
        assert_eq!(
            woogles_game_id("woogles.io/game/AbC123xy/?turn=4").as_deref(),
            Some("AbC123xy")
        );
        assert_eq!(woogles_game_id(" AbC123xy ").as_deref(), Some("AbC123xy"));
        assert_eq!(woogles_game_id("https://woogles.io/profile/someone"), None);
        assert_eq!(woogles_game_id(""), None);
    }

    #[test]
    fn a_games_ratings_add_up() {
        let game = LiveGame {
            id: "x".into(),
            players: vec![("a".into(), "1850".into()), ("b".into(), "1500?".into())],
            lexicon: "CSW24".into(),
            time_control: String::new(),
            challenge_rule: None,
        };
        assert_eq!(game.combined_rating(), 3350);
        let unrated = LiveGame {
            players: vec![("a".into(), String::new())],
            ..game
        };
        assert_eq!(unrated.combined_rating(), 0);
    }

    #[test]
    fn the_top_game_is_the_highest_rated_not_passed_over() {
        let game = |id: &str, first: &str, second: &str| LiveGame {
            id: id.into(),
            players: vec![("a".into(), first.into()), ("b".into(), second.into())],
            ..Default::default()
        };
        let games = vec![
            game("low", "1500", "1500"),
            game("high", "2000", "1900"),
            game("tie", "1950", "1950"),
        ];
        let top = |passed: &[&str]| {
            let passed: Vec<String> = passed.iter().map(|id| id.to_string()).collect();
            top_game(&games, &passed).map(|game| game.id.clone())
        };
        assert_eq!(top(&[]).as_deref(), Some("high"));
        assert_eq!(top(&["high"]).as_deref(), Some("tie"));
        assert_eq!(top(&["high", "tie", "low"]), None);
        assert_eq!(top_game(&[], &[]), None);
    }
}
