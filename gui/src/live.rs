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
        let (mut updates, handle) = crate::platform::woogles::follow(Some(id.clone()));
        self.live_follow.set(Some(Rc::new(handle)));
        let generation = {
            let mut status = self.live.write();
            status.generation += 1;
            status.game = Some(id);
            status.message = "Joining the game…".into();
            status.failed = false;
            status.ended = false;
            status.rule = None;
            status.generation
        };
        self.dialog.set(None);
        spawn_forever(async move {
            let mut first = true;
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
                            Err(message) => {
                                let mut status = self.live.write();
                                status.failed = true;
                                status.message =
                                    format!("Couldn't read the game's latest turn: {message}");
                            }
                        }
                    }
                    LiveUpdate::Ended => {
                        let mut status = self.live.write();
                        status.ended = true;
                        status.message = "The game is over.".into();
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
    }

    /// Reads the games being played on woogles.io now.
    pub fn load_lobby(mut self) {
        {
            let mut status = self.live.write();
            status.lobby_loading = true;
            status.lobby = None;
        }
        let (mut updates, handle) = crate::platform::woogles::follow(None);
        spawn_forever(async move {
            // Kept until the lobby is read: dropping it stops the read.
            let _handle = handle;
            let mut games = Vec::new();
            let mut failed = None;
            while let Some(update) = updates.next().await {
                match update {
                    LiveUpdate::Lobby(mut found) => {
                        // The strongest games first.
                        found.sort_by_key(|game| std::cmp::Reverse(game.combined_rating()));
                        games = found;
                        break;
                    }
                    LiveUpdate::Failed(message) => {
                        failed = Some(message);
                        break;
                    }
                    _ => {}
                }
            }
            let mut status = self.live.write();
            status.lobby_loading = false;
            status.lobby = Some(games);
            if let Some(message) = failed {
                status.failed = true;
                status.message = message;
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
    let Some(_) = status.game else {
        return rsx! {};
    };
    let end = state
        .record
        .read()
        .as_ref()
        .map_or(0, |record| record.event_count());
    let cursor = *state.cursor.read();
    let ahead = end.saturating_sub(cursor);
    let label = if status.failed {
        "Live: trouble".to_string()
    } else if status.ended {
        "Game over".to_string()
    } else {
        "Live".to_string()
    };
    rsx! {
        div { class: "live-chip", role: "status",
            span { class: if status.ended { "live-dot ended" } else { "live-dot" }, "aria-hidden": "true" }
            span { title: "{status.message}", "{label}" }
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
                title: "Stop following the game; it stays as it is",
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
            p { "Following woogles.io games needs the desktop app: Woogles lets only an app, not a page on another site, watch its games." }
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
}
