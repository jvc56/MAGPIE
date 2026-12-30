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
    /// It is a contribution's to birdtest (contribute.rs), not woogles.io's.
    pub contribution: bool,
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
    /// The lexicon the game followed was found as the top game in (empty
    /// for any); `None` for a game picked by its link or from the lobby.
    pub top_in: Option<String>,
    /// The games the search for the top game passes over: those that ended
    /// while followed, and those that couldn't be followed.
    pub passed_over: Vec<String>,
    /// The game tab the last game followed showed in, which the next game
    /// followed takes over.
    pub tab: Option<crate::game_tabs::TabId>,
}

/// The game whose players' ratings add up to the most (the first of those
/// that tie), of those not passed over, in `lexicon` unless it is empty.
pub fn top_game<'a>(
    games: &'a [LiveGame],
    passed_over: &[String],
    lexicon: &str,
) -> Option<&'a LiveGame> {
    games
        .iter()
        .filter(|game| !passed_over.contains(&game.id))
        .filter(|game| lexicon.is_empty() || game.lexicon.eq_ignore_ascii_case(lexicon))
        .min_by_key(|game| std::cmp::Reverse(game.combined_rating()))
}

/// What the Live chip says of Keep following the top game, in `lexicon`
/// (empty for any): that the game followed is the top game, when it was
/// found as that (`top_in`), else that the top game comes after it, as a
/// game picked can be in any lexicon.
fn top_label(top_in: Option<&str>, lexicon: &str) -> String {
    let game = if lexicon.is_empty() {
        tr!("top game").to_string()
    } else {
        tr!("top {lexicon} game", lexicon)
    };
    if top_in == Some(lexicon) {
        format!("· {game}")
    } else {
        // i18n: {game} is "top game" or "top CSW24 game", followed once the game shown ends.
        format!("· {}", tr!("then {game}", game))
    }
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

/// The Top game in select's value for any lexicon.
const ANY_LEXICON: &str = "*";

/// The lexica the top game can be followed in: those installed, those of
/// the games being played, and the one chosen, each once, in order.
pub fn lexicon_choices(installed: &[String], lobby: &[LiveGame], chosen: &str) -> Vec<String> {
    let mut choices: Vec<String> = Vec::new();
    let names = installed
        .iter()
        .map(String::as_str)
        .chain(lobby.iter().map(|game| game.lexicon.as_str()))
        .chain(std::iter::once(chosen));
    for name in names {
        let name = name.trim();
        if !name.is_empty() && !choices.iter().any(|known| known.eq_ignore_ascii_case(name)) {
            choices.push(name.to_string());
        }
    }
    choices.sort();
    choices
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
    /// Follows a woogles.io game picked, by its link or id.
    pub fn follow_woogles(self, link: &str) {
        self.follow_woogles_game(link, None);
    }

    /// Follows a woogles.io game: one picked, or the top game found in the
    /// lexicon `top_in`.
    fn follow_woogles_game(mut self, link: &str, top_in: Option<String>) {
        let Some(id) = woogles_game_id(link) else {
            self.report(tr!("That isn't a woogles.io game's link or id."));
            return;
        };
        if !self.follow_in_a_tab() {
            return;
        }
        let (mut updates, handle) = crate::platform::woogles::follow(Some(id.clone()));
        self.live_follow.set(Some(Rc::new(handle)));
        let generation = {
            let mut status = self.live.write();
            status.generation += 1;
            status.game = Some(id.clone());
            status.top_in = top_in;
            status.contribution = false;
            status.tab = Some(self.game_tabs.peek().live);
            status.message = tr!("Joining the game…").into();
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
                                tr!("The game is over.").into()
                            } else {
                                // i18n: A game followed as it is played.
                                tr!("Live").into()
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
                                status.message = tr!(
                                    "Couldn't read the game's latest turn: {error}",
                                    error = message
                                );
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
                        status.message = tr!("The game is over.").into();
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

    /// Goes to the tab that a game followed is shown in, ending any follow:
    /// whether it could. That is the last game followed's, or an empty one,
    /// else a new one: a game of your own, one against MAGPIE or one Analyze
    /// game is going through keeps its tab. The new tab opens before the
    /// follow starts, as leaving a tab stops its follow.
    pub(crate) fn follow_in_a_tab(mut self) -> bool {
        let live_tab = self.game_tabs.peek().live;
        let followed_here = self.live.peek().tab == Some(live_tab);
        let empty = self
            .record
            .peek()
            .as_ref()
            .is_none_or(|record| record.event_count() == 0);
        let new_tab = self.playing_magpie() || self.reviewing_live() || !(followed_here || empty);
        if new_tab && !self.can_change_tabs() {
            self.note(tr!(
                "Wait for the game to load, or MAGPIE to move, before following a game."
            ));
            return false;
        }
        self.stop_following();
        if new_tab {
            self.new_game_tab_now();
        }
        // Out of a Summary tab's report, to the game.
        {
            let mut tabs = self.game_tabs.write();
            let live = tabs.live;
            tabs.shown = live;
            tabs.touch(live);
        }
        // The clocks and Stop playing of a game against MAGPIE over here
        // are no longer the game shown's.
        self.end_live_work();
        self.play.set(None);
        true
    }

    /// Stops following; the game stays as it was.
    pub fn stop_following(mut self) {
        if let Some(handle) = self.live_follow.write().take() {
            handle.stop();
        }
        let mut status = self.live.write();
        status.generation += 1;
        status.game = None;
        status.top_in = None;
        status.contribution = false;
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
            status.message = tr!("Finding the top game being played…").into();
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
                        let lexicon = self.settings.peek().follow_top_lexicon.clone();
                        let top = top_game(&games, &passed_over, &lexicon)
                            .map(|game| game.id.clone());
                        self.live.write().lobby = Some(games);
                        if let Some(id) = top {
                            self.follow_woogles_game(&id, Some(lexicon));
                            return;
                        }
                        if lexicon.is_empty() {
                            tr!(
                                "No other game is being played; looking again in {seconds} s.",
                                seconds = LOBBY_RETRY_SECONDS
                            )
                        } else {
                            tr!(
                                "No other {lexicon} game is being played; looking again in {seconds} s.",
                                lexicon,
                                seconds = LOBBY_RETRY_SECONDS
                            )
                        }
                    }
                    Err(message) => tr!(
                        "Couldn't read the games being played ({error}); looking again in {seconds} s.",
                        error = message,
                        seconds = LOBBY_RETRY_SECONDS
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
        let generation = self.live.peek().generation;
        let record = engine
            .import_gcg(gcg, &fallback, None)
            .await
            .map_err(|error| error.to_string())?;
        // Stopped following meanwhile (another tab or game shown): the
        // game shown now isn't this one's to replace.
        if self.live.peek().generation != generation {
            return Ok(());
        }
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
    let (follow_top, top_lexicon) = {
        let settings = state.settings.read();
        (
            settings.follow_top_woogles,
            settings.follow_top_lexicon.clone(),
        )
    };
    let top_label = top_label(status.top_in.as_deref(), &top_lexicon);
    let end = state
        .record
        .read()
        .as_ref()
        .map_or(0, |record| record.event_count());
    let cursor = *state.cursor.read();
    let ahead = end.saturating_sub(cursor);
    // A contribution's: which game or rack it is, and for a pair, its other
    // game.
    let (pair, shown_game) = {
        let contributing = state.contributing.read();
        let pair = status.contribution
            && !status.failed
            && contributing
                .status
                .follow
                .as_ref()
                .is_some_and(|work| work.games.len() == 2);
        (pair, contributing.game)
    };
    let label = if status.searching {
        tr!("Finding the top game…")
    } else if status.failed && !status.contribution {
        tr!("Live: error")
    } else if status.ended && status.contribution {
        tr!("No longer contributing")
    } else if status.ended {
        tr!("Game over")
    } else {
        // i18n: A game followed as it is played.
        tr!("Live")
    };
    rsx! {
        div { class: "live-chip", role: "status",
            span { class: if status.ended || status.searching { "live-dot ended" } else { "live-dot" }, "aria-hidden": "true" }
            span { title: "{status.message}", "{label}" }
            if status.contribution && !status.ended {
                span { class: "muted small", "· {status.message}" }
            }
            if pair {
                button {
                    class: "quiet",
                    title: tr!("Show the pair's other game: the same tiles, with the players' seats swapped"),
                    onclick: move |_| {
                        let mut contributing = state.contributing;
                        contributing.write().game = 1 - shown_game.min(1);
                    },
                    // i18n: a button: the other of a pair of games played with the same tiles.
                    {tr!("Other game")}
                }
            }
            if follow_top && !status.searching && !status.contribution {
                span { class: "muted small", title: tr!("When this game ends, the top game being played then is followed"), "{top_label}" }
            }
            if ahead > 0 {
                button {
                    class: "quiet",
                    title: tr!("Go to the latest turn"),
                    onclick: move |_| state.navigate(end),
                    {trn!("{n} new turn", "{n} new turns", ahead)}
                }
            }
            button {
                class: "quiet",
                title: if status.searching { tr!("Stop looking for a game to follow") } else { tr!("Stop following the game; it stays as it is") },
                "aria-label": tr!("Stop following"),
                onclick: move |_| {
                    if state.follows_running_contribution() {
                        let mut dialog = state.dialog;
                        dialog.set(Some(crate::state::Dialog::StopFollowing(None)));
                    } else {
                        state.stop_following();
                    }
                },
                "×"
            }
        }
    }
}

/// A lobby game's players, with their ratings: "Ann (1850) vs Bo (1500?)".
fn players_text(players: &[(String, String)]) -> String {
    let names: Vec<String> = players
        .iter()
        .map(|(name, rating)| {
            if rating.is_empty() {
                name.clone()
            } else {
                // i18n: A player's name and rating, as "Ann (1850)".
                tr!("{player} ({rating})", player = name, rating)
            }
        })
        .collect();
    match names.as_slice() {
        [first, second] => tr!("{player} vs {opponent}", player = first, opponent = second),
        _ => names.join(", "),
    }
}

/// Follow a woogles.io game: by its link, or from the games being played.
#[component]
pub fn FollowWooglesDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut link = use_signal(String::new);
    let status = state.live.read().clone();
    let top_lexicon = state.settings.read().follow_top_lexicon.clone();
    use_hook(move || {
        if crate::platform::FOLLOW_WOOGLES && state.live.peek().lobby.is_none() {
            state.load_lobby();
        }
    });
    rsx! {
        h2 { {tr!("Follow a Woogles game")} }
        if !crate::platform::FOLLOW_WOOGLES {
            p { {tr!("Following woogles.io games is only available on the desktop app.")} }
        } else {
            p { class: "muted small",
                {tr!("The board follows the game as it is played. Go back to look at a turn, and the game carries on without moving the board.")}
            }
            form {
                class: "follow-form",
                onsubmit: move |event| {
                    event.prevent_default();
                    state.follow_woogles(&link.read());
                },
                input {
                    r#type: "text",
                    placeholder: tr!("https://woogles.io/game/… or the game's id"),
                    "aria-label": tr!("Game link or id"),
                    value: "{link}",
                    oninput: move |event| link.set(event.value()),
                }
                button { r#type: "submit", class: "primary", disabled: woogles_game_id(&link.read()).is_none(), {tr!("Follow")} }
            }
            div { class: "follow-top",
                button {
                    title: tr!("Follow the game being played whose players' ratings add up to the most, in the lexicon chosen"),
                    onclick: move |_| {
                        dialog.set(None);
                        state.follow_top_woogles(Vec::new());
                    },
                    {tr!("Follow the top game")}
                }
                label { class: "check",
                    title: tr!("When the game followed ends, follow the game being played then whose players' ratings add up to the most, and so on"),
                    input {
                        r#type: "checkbox",
                        checked: state.settings.read().follow_top_woogles,
                        onchange: move |event| {
                            let mut settings = state.settings;
                            settings.write().follow_top_woogles = event.checked();
                        },
                    }
                    {tr!("Keep following the top game: when a game ends, follow the top game being played then")}
                }
                label { class: "follow-lexicon",
                    title: tr!("The top game followed is the top game in this lexicon"),
                    // i18n: Followed by a menu of lexica ("any lexicon", CSW24, …).
                    {tr!("Top game in")}
                    select {
                        onchange: move |event| {
                            let mut settings = state.settings;
                            let value = event.value();
                            settings.write().follow_top_lexicon = if value == ANY_LEXICON { String::new() } else { value };
                        },
                        option { value: ANY_LEXICON, selected: top_lexicon.is_empty(), {tr!("any lexicon")} }
                        crate::components::lexicons::LexiconOptions {
                            lexica: lexicon_choices(&state.lexica.read().iter().map(|lexicon| lexicon.name.clone()).collect::<Vec<_>>(), status.lobby.as_deref().unwrap_or(&[]), &top_lexicon),
                            selected: top_lexicon.clone(),
                        }
                    }
                }
            }
            div { class: "lobby-head",
                h3 { {tr!("Being played now")} }
                button {
                    class: "quiet",
                    disabled: status.lobby_loading,
                    onclick: move |_| state.load_lobby(),
                    {tr!("Refresh")}
                }
            }
            if status.lobby_loading {
                p { class: "muted small", {tr!("Reading the lobby…")} }
            } else if let Some(games) = status.lobby.clone() {
                if games.is_empty() {
                    p { class: "muted small",
                        if status.failed { "{status.message}" } else { {tr!("No games are being played.")} }
                    }
                } else {
                    div { class: "lobby-list",
                        table { class: "choices",
                            thead {
                                tr {
                                    th { {tr!("Players")} }
                                    th { {tr!("Lexicon")} }
                                    // i18n: A game's time control, as "25 0".
                                    th { {trc!("column heading", "Time")} }
                                    th {}
                                }
                            }
                            tbody {
                                for game in games {
                                    tr { key: "{game.id}",
                                        td {
                                            {players_text(&game.players)}
                                        }
                                        td { class: "mono", "{game.lexicon}" }
                                        td { class: "muted small", "{game.time_control}" }
                                        td {
                                            button {
                                                onclick: {
                                                    let id = game.id.clone();
                                                    move |_| state.follow_woogles(&id)
                                                },
                                                {tr!("Follow")}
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
            button { onclick: move |_| dialog.set(None), {trc!("verb", "Close")} }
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
            top_game(&games, &passed, "").map(|game| game.id.clone())
        };
        assert_eq!(top(&[]).as_deref(), Some("high"));
        assert_eq!(top(&["high"]).as_deref(), Some("tie"));
        assert_eq!(top(&["high", "tie", "low"]), None);
        assert_eq!(top_game(&[], &[], ""), None);
    }

    /// An NWL23 game picked was called the "top CSW24 game".
    #[test]
    fn a_game_picked_is_not_called_the_top_game() {
        assert_eq!(top_label(Some("CSW24"), "CSW24"), "· top CSW24 game");
        assert_eq!(top_label(None, "CSW24"), "· then top CSW24 game");
        assert_eq!(top_label(Some(""), ""), "· top game");
        assert_eq!(top_label(None, ""), "· then top game");
        // The lexicon changed while the top game in another was followed.
        assert_eq!(top_label(Some("NWL23"), "CSW24"), "· then top CSW24 game");
    }

    #[test]
    fn the_top_game_can_be_one_lexicons() {
        let game = |id: &str, lexicon: &str, rating: &str| LiveGame {
            id: id.into(),
            players: vec![("a".into(), rating.into()), ("b".into(), rating.into())],
            lexicon: lexicon.into(),
            ..Default::default()
        };
        let games = vec![
            game("csw", "CSW24", "2000"),
            game("nwl", "NWL23", "1900"),
            game("nwl-low", "NWL23", "1500"),
        ];
        let top = |lexicon: &str| top_game(&games, &[], lexicon).map(|game| game.id.clone());
        assert_eq!(top("").as_deref(), Some("csw"));
        assert_eq!(top("NWL23").as_deref(), Some("nwl"));
        assert_eq!(top("nwl23").as_deref(), Some("nwl"));
        assert_eq!(top("RD29"), None);
        assert_eq!(
            lexicon_choices(&["NWL23".into(), "CSW24".into()], &games, "RD29"),
            ["CSW24", "NWL23", "RD29"]
        );
    }
}
