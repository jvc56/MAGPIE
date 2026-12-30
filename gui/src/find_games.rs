//! Game ▸ Find a cross-tables game…: cross-tables' annotated games, by up
//! to two players, a word played and a lexicon, newest upload first. One
//! clicked opens; several selected open in tabs, or go on to Analyze games.
//! Everything is read from cross-tables' API (https://api.cross-tables.com),
//! which any site's page may read, so the browser finds games as the desktop
//! does. The API asks to be spared, so a search waits for the typing to
//! pause, takes a page of games at a time, and keeps what it was sent.

use crate::game_tabs::tab_label;
use crate::state::{AppState, Dialog};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use std::cell::RefCell;
use std::collections::HashMap;

const API: &str = "https://api.cross-tables.com";
/// How many games a search lists at a time.
const PAGE_GAMES: usize = 50;
/// How many players a name being typed suggests.
const MOST_SUGGESTED: usize = 6;
/// How long the typing pauses before anything is asked.
const PAUSE_MS: u64 = 500;
const TIMEOUT_MS: u64 = 15_000;
/// How long an answer is used again before it is asked for anew.
const ANSWER_KEPT_MS: f64 = 10.0 * 60.0 * 1000.0;
const MOST_ANSWERS_KEPT: usize = 100;
/// The shortest part of a name, and the shortest word, that is searched
/// for: cross-tables looks for no shorter word.
const NAME_MIN_CHARS: usize = 2;
const WORD_MIN_CHARS: usize = 3;

/// The lexica cross-tables' games are under, as it names them, newest
/// first.
const LEXICA: [&str; 14] = [
    "CSW24", "NWL23", "WOW24", "CSW21", "NWL20", "CSW19", "NWL18", "CSW15", "TWL15", "CSW12",
    "CSW07", "TWL06", "TWL98", "THTWL85",
];

/// A player searched for: part of a name as typed, or with `id` the player
/// picked from those it suggested.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct PlayerPick {
    pub text: String,
    pub id: Option<u64>,
}

/// The window's search, and the games selected in it, kept for the next time
/// it opens.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct FindGames {
    pub players: [PlayerPick; 2],
    pub words: String,
    /// Empty for any.
    pub lexicon: String,
    pub selected: Vec<FoundGame>,
}

/// An annotated game, as cross-tables lists it.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct FoundGame {
    pub id: u64,
    pub players: [String; 2],
    pub lexicon: String,
    /// Its tournament and round, or how it was played; may be empty.
    pub event: String,
    pub date: String,
    /// The bingos, as cross-tables writes them: tiles played through in
    /// parentheses, blanks in lower case.
    pub bingos: String,
}

impl FindGames {
    /// Selects every game of `listed`, besides those selected already, which
    /// may be from other searches.
    fn select_all(&mut self, listed: &[FoundGame]) {
        for game in listed {
            if !self.selected.iter().any(|each| each.id == game.id) {
                self.selected.push(game.clone());
            }
        }
    }
}

impl FoundGame {
    fn title(&self) -> String {
        tab_label(&self.players)
    }

    /// "Albany, NY · Round 1 · Jul 2, 2026 · CSW24".
    fn details(&self) -> String {
        [&self.event, &self.date, &self.lexicon]
            .into_iter()
            .filter(|part| !part.is_empty())
            .cloned()
            .collect::<Vec<_>>()
            .join(" · ")
    }
}

/// A player cross-tables knows.
#[derive(Clone, Debug, PartialEq)]
struct KnownPlayer {
    id: u64,
    name: String,
    /// Where they live and their rating, which tell namesakes apart.
    about: String,
}

/// `text` as a URL's query takes it.
fn encoded(text: &str) -> String {
    text.bytes()
        .map(|byte| match byte {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => {
                char::from(byte).to_string()
            }
            _ => format!("%{byte:02X}"),
        })
        .collect()
}

/// The words of `text` long enough to search for.
fn words_in(text: &str) -> Vec<String> {
    text.split(|letter: char| !letter.is_alphabetic())
        .filter(|word| word.chars().count() >= WORD_MIN_CHARS)
        .map(str::to_uppercase)
        .collect()
}

/// The API's address for a search, but for which page of it.
fn search_url(find: &FindGames) -> String {
    let mut url = format!("{API}/recentanno.php?maxcount={PAGE_GAMES}");
    for (player, suffix) in find.players.iter().zip(["", "2"]) {
        let name = player.text.split_whitespace().collect::<Vec<_>>().join(" ");
        if let Some(id) = player.id {
            url.push_str(&format!("&playerid{suffix}={id}"));
        } else if name.chars().count() >= NAME_MIN_CHARS {
            url.push_str(&format!("&playernamefragment{suffix}={}", encoded(&name)));
        }
    }
    let words = words_in(&find.words);
    if !words.is_empty() {
        url.push_str(&format!("&words={}", encoded(&words.join(" "))));
    }
    if !find.lexicon.is_empty() {
        url.push_str(&format!("&lexicon={}", encoded(&find.lexicon)));
    }
    url
}

/// A number the API writes as text or as a number.
fn number(value: &serde_json::Value) -> Option<u64> {
    value
        .as_u64()
        .or_else(|| value.as_str().and_then(|text| text.trim().parse().ok()))
}

fn text(value: &serde_json::Value) -> String {
    value.as_str().unwrap_or_default().trim().to_string()
}

/// The list of `key` in an answer, or the error it gives instead.
fn answer_list(
    json: &str,
    key: &str,
) -> Result<(Vec<serde_json::Value>, serde_json::Value), String> {
    let value: serde_json::Value = serde_json::from_str(json)
        .map_err(|_| tr!("cross-tables sent something else").to_string())?;
    if let Some(error) = value.get("error").and_then(|error| error.as_str()) {
        return Err(error.to_string());
    }
    let list = value[key].as_array().cloned().unwrap_or_default();
    Ok((list, value))
}

/// A page of a search: its games, and how many the search finds in all
/// (which only the first page says).
fn read_games(json: &str) -> Result<(Vec<FoundGame>, Option<usize>), String> {
    let (list, value) = answer_list(json, "anno")?;
    let games = list
        .iter()
        .filter_map(|game| {
            let round = number(&game["tourneyround"]).filter(|round| *round > 0);
            let mut event = text(&game["tourneyname"]);
            if let (Some(round), false) = (round, event.is_empty()) {
                event = format!("{event} · {}", tr!("Round {round}", round));
            }
            Some(FoundGame {
                id: number(&game["id"])?,
                players: [text(&game["player1name"]), text(&game["player2name"])],
                lexicon: text(&game["lexicon"]),
                event,
                date: crate::game_preview::iso_date(&text(&game["tourneydate"]))
                    .unwrap_or_default(),
                bingos: text(&game["bingos"]),
            })
        })
        .collect();
    Ok((
        games,
        number(&value["overallcount"]).map(|count| count as usize),
    ))
}

fn read_players(json: &str) -> Result<Vec<KnownPlayer>, String> {
    let (list, _) = answer_list(json, "players")?;
    Ok(list
        .iter()
        .filter_map(|player| {
            let rating = ["twlrating", "cswrating"]
                .iter()
                .filter_map(|key| number(&player[*key]))
                .max()
                .filter(|rating| *rating > 0)
                .map(|rating| rating.to_string());
            Some(KnownPlayer {
                id: number(&player["playerid"])?,
                name: text(&player["name"]),
                about: [Some(text(&player["location"])), rating]
                    .into_iter()
                    .flatten()
                    .filter(|part| !part.is_empty())
                    .collect::<Vec<_>>()
                    .join(" · "),
            })
        })
        .collect())
}

/// `gcg` with cross-tables' full names for the players it names only by
/// their nicknames ("#player1 Zach Zach"), so that a player's games are
/// theirs whoever wrote them down.
fn with_full_names(gcg: &str, players: &[String; 2]) -> String {
    let mut lines: Vec<String> = Vec::new();
    for line in gcg.lines() {
        let named = ["#player1 ", "#player2 "]
            .iter()
            .zip(players)
            .find_map(|(tag, player)| {
                let mut words = line.strip_prefix(tag)?.split_whitespace();
                let nickname = words.next()?;
                let name = words.collect::<Vec<_>>().join(" ");
                ((name.is_empty() || name == nickname) && !player.is_empty())
                    .then(|| format!("{tag}{nickname} {player}"))
            });
        lines.push(named.unwrap_or_else(|| line.to_string()));
    }
    lines.join("\n") + "\n"
}

thread_local! {
    /// The API's latest answers, by address, and when each came.
    static ANSWERS: RefCell<HashMap<String, (f64, String)>> = RefCell::new(HashMap::new());
}

/// The API's answer at `url`, or the one kept from asking it lately.
async fn ask(url: &str) -> Result<String, String> {
    let now = crate::platform::now_ms();
    let kept = ANSWERS.with(|answers| {
        answers
            .borrow()
            .get(url)
            .filter(|(at, _)| now - at < ANSWER_KEPT_MS)
            .map(|(_, answer)| answer.clone())
    });
    if let Some(answer) = kept {
        return Ok(answer);
    }
    let answer = crate::platform::fetch_page_text(url, TIMEOUT_MS).await?;
    ANSWERS.with(|answers| {
        let mut answers = answers.borrow_mut();
        if answers.len() >= MOST_ANSWERS_KEPT {
            answers.clear();
        }
        answers.insert(url.to_string(), (now, answer.clone()));
    });
    Ok(answer)
}

/// What the search found so far.
#[derive(Clone, Debug, Default, PartialEq)]
struct Results {
    games: Vec<FoundGame>,
    total: usize,
    /// Asking for the search, or for more of it.
    looking: bool,
    error: Option<String>,
}

impl AppState {
    /// Opens games downloaded from cross-tables, `(gcg, name)` each: the
    /// first in place of the game shown or in a new tab, the others each in
    /// a tab of its own. With `analyze`, Analyze games then opens for them.
    /// `failed` says which couldn't be downloaded, listed with those that
    /// don't open.
    pub fn open_found_games(
        mut self,
        files: Vec<(String, String)>,
        mut failed: Vec<String>,
        new_tab: bool,
        analyze: bool,
    ) {
        let Some(engine) = self.engine() else {
            self.gcg_error.set(Some(
                tr!("The engine isn't ready yet. Try again in a moment.").into(),
            ));
            return;
        };
        self.gcg_error.set(None);
        self.busy.set(true);
        spawn_forever(async move {
            let fallback = self.settings.peek().lexicon.clone();
            let mut tabs = Vec::new();
            for (gcg, name) in files {
                let in_new_tab = new_tab || !tabs.is_empty();
                match self
                    .load_gcg(
                        engine.clone(),
                        gcg,
                        name.clone(),
                        fallback.clone(),
                        in_new_tab,
                        None,
                    )
                    .await
                {
                    Ok(()) => tabs.push(self.game_tabs.peek().live),
                    Err(error) => failed.push(tr!("{file}: {error}", file = name, error)),
                }
            }
            self.busy.set(false);
            if !failed.is_empty() {
                let message = tr!(
                    "Couldn't open these games:\n{list}",
                    list = failed.join("\n")
                );
                if tabs.is_empty() {
                    self.gcg_error.set(Some(message));
                } else {
                    self.report(message);
                }
            }
            if analyze && !tabs.is_empty() {
                let choice = self.games_choice_in(tabs);
                self.dialog.set(Some(Dialog::AnalyzeFolder(choice)));
            }
        });
    }
}

#[component]
pub fn FindGamesDialog() -> Element {
    let state = use_context::<AppState>();
    let mut find = state.find_games;
    let mut dialog = state.dialog;
    let mut results = use_signal(Results::default);
    // How many searches were started: one the search has moved on from is
    // dropped.
    let mut searches = use_signal(|| 0u64);
    // The game being downloaded, of how many.
    let mut opening = use_signal(|| None::<(usize, usize)>);
    let mut gcg_error = state.gcg_error;
    use_hook(move || gcg_error.set(None));
    let url = use_memo(move || search_url(&find.read()));

    let mut search = move |url: String, pause: bool| {
        let started = *searches.peek() + 1;
        searches.set(started);
        spawn(async move {
            if pause {
                crate::platform::sleep_ms(PAUSE_MS).await;
                if *searches.peek() != started {
                    return;
                }
            }
            results.write().looking = true;
            let found = ask(&url).await.and_then(|json| read_games(&json));
            if *searches.peek() != started {
                return;
            }
            results.set(match found {
                Ok((games, total)) => Results {
                    total: total.unwrap_or(games.len()),
                    games,
                    ..Default::default()
                },
                Err(error) => Results {
                    error: Some(error),
                    ..Default::default()
                },
            });
        });
    };
    use_effect(move || {
        let url = url();
        let first = *searches.peek() == 0;
        search(url, !first);
    });
    let more = move |_| {
        if results.peek().looking {
            return;
        }
        let started = *searches.peek();
        let page = format!(
            "{}&offset={}&nocount=1",
            url.peek(),
            results.peek().games.len()
        );
        results.write().looking = true;
        spawn(async move {
            let found = ask(&page).await.and_then(|json| read_games(&json));
            if *searches.peek() != started {
                return;
            }
            let mut results = results.write();
            results.looking = false;
            match found {
                Ok((games, _)) => {
                    // None when games were taken down since it was counted.
                    if games.is_empty() {
                        results.total = results.games.len();
                    }
                    // One uploaded meanwhile moves the others down.
                    for game in games {
                        if !results.games.iter().any(|known| known.id == game.id) {
                            results.games.push(game);
                        }
                    }
                    results.error = None;
                }
                Err(error) => results.error = Some(error),
            }
        });
    };
    // Downloads the games one after another, then opens them. Closing the
    // window stops it.
    let open = move |games: Vec<FoundGame>, new_tab: bool, analyze: bool| {
        if games.is_empty() || opening.peek().is_some() || *state.busy.peek() {
            return;
        }
        let Some(engine) = state.engine() else {
            gcg_error.set(Some(
                tr!("The engine isn't ready yet. Try again in a moment.").into(),
            ));
            return;
        };
        gcg_error.set(None);
        let new_tab = new_tab || state.game_tabs.peek().dialog_new_tab;
        spawn(async move {
            let mut files = Vec::new();
            let mut failed = Vec::new();
            let total = games.len();
            for (index, game) in games.into_iter().enumerate() {
                opening.set(Some((index + 1, total)));
                match engine.fetch_gcg(&game.id.to_string()).await {
                    Ok(gcg) => files.push((with_full_names(&gcg, &game.players), game.title())),
                    Err(error) => {
                        failed.push(tr!("{file}: {error}", file = game.title(), error));
                    }
                }
            }
            opening.set(None);
            if files.is_empty() {
                gcg_error.set(Some(tr!(
                    "Couldn't open these games:\n{list}",
                    list = failed.join("\n")
                )));
                return;
            }
            find.write().selected.clear();
            state.open_found_games(files, failed, new_tab, analyze);
        });
    };

    let current = find.read().clone();
    let found = results.read().clone();
    let selected = current.selected.clone();
    let count = selected.len();
    let some_unselected = found
        .games
        .iter()
        .any(|game| !selected.iter().any(|each| each.id == game.id));
    let busy = opening.read().is_some() || *state.busy.read();
    let error = gcg_error.read().clone();
    // i18n: buttons under the games selected: {n} is how many.
    let (analyze_label, open_label) = if count == 1 {
        (
            trc!("verb", "Analyze…").to_string(),
            trc!("verb", "Open").to_string(),
        )
    } else {
        (
            tr!("Analyze {n}…", n = count),
            tr!("Open {n} in tabs", n = count),
        )
    };
    let status = if let Some((n, total)) = *opening.read() {
        if total == 1 {
            tr!("Downloading the game…").to_string()
        } else {
            tr!("Downloading game {n} of {total}…", n, total)
        }
    } else if count > 0 {
        trn!("{n} game selected", "{n} games selected", count)
    } else {
        tr!("Click a game to open it, or select several to open or analyze together.").to_string()
    };
    rsx! {
        h2 { if state.game_tabs.read().dialog_new_tab { {tr!("Find a cross-tables game for a new tab")} } else { {tr!("Find a cross-tables game")} } }
        div { class: "find-fields",
            PlayerField { seat: 0, label: tr!("Player:"), hint: tr!("Any player") }
            PlayerField { seat: 1, label: tr!("Opponent:"), hint: tr!("Any opponent") }
            label { class: "find-field",
                span { {tr!("Word played:")} }
                input {
                    r#type: "text",
                    class: "find-word",
                    autocomplete: "off",
                    spellcheck: "false",
                    placeholder: tr!("Any word"),
                    title: tr!("Three letters or more. Several words find the games with any of them."),
                    initial_value: "{current.words}",
                    oninput: move |event| find.write().words = event.value(),
                }
            }
            label { class: "find-field",
                span { {tr!("Lexicon:")} }
                select {
                    onchange: move |event| find.write().lexicon = event.value(),
                    // i18n: any lexicon.
                    option { value: "", selected: current.lexicon.is_empty(), {trc!("lexicon", "Any")} }
                    for name in LEXICA {
                        option { key: "{name}", value: "{name}", selected: current.lexicon == name, "{name}" }
                    }
                }
            }
        }
        p { class: "muted small find-count", role: "status",
            if found.looking && found.games.is_empty() {
                {tr!("Searching cross-tables…")}
            } else if found.error.is_none() || !found.games.is_empty() {
                {trn!("{n} game, newest upload first", "{n} games, newest upload first", found.total)}
            }
        }
        div { class: if found.looking { "find-results looking" } else { "find-results" },
            if !found.games.is_empty() {
                table { class: "find-table",
                    thead {
                        tr {
                            th { class: "find-tick", span { class: "visually-hidden", {tr!("Selected")} } }
                            th { class: "find-players", {tr!("Players")} }
                            th { class: "find-event", {tr!("Event")} }
                            th { class: "find-date", {tr!("Date")} }
                            th { class: "find-lexicon", {tr!("Lexicon")} }
                            th { class: "find-bingos", {tr!("Bingos")} }
                        }
                    }
                    tbody {
                        for game in found.games.iter().cloned() {
                            {
                                let on = selected.iter().any(|each| each.id == game.id);
                                let title = game.title();
                                let details = game.details();
                                let clicked = game.clone();
                                let toggled = game.clone();
                                rsx! {
                                    tr { key: "{game.id}", class: if on { "on" } else { "" },
                                        td { class: "find-tick",
                                            label {
                                                input {
                                                    r#type: "checkbox",
                                                    checked: on,
                                                    disabled: busy,
                                                    // i18n: a checkbox: {game} is its players, "Ann – Bo".
                                                    "aria-label": tr!("Select {game}", game = title),
                                                    onchange: move |event| {
                                                        let mut find = find.write();
                                                        find.selected.retain(|each| each.id != toggled.id);
                                                        if event.checked() {
                                                            find.selected.push(toggled.clone());
                                                        }
                                                    },
                                                }
                                            }
                                        }
                                        td { class: "find-players",
                                            button {
                                                r#type: "button",
                                                class: "find-open",
                                                disabled: busy,
                                                title: crate::shortcuts::keys_in_text(tr!("Open this game (Ctrl+click: in a new tab)")),
                                                onclick: move |event| {
                                                    let modifiers = event.modifiers();
                                                    let mut open = open;
                                                    open(vec![clicked.clone()], modifiers.ctrl() || modifiers.meta(), false);
                                                },
                                                span { class: "find-title", "{title}" }
                                                // On a phone, in place of the columns.
                                                span { class: "find-details muted small", "{details}" }
                                            }
                                        }
                                        td { class: "find-event", title: "{game.event}", "{game.event}" }
                                        td { class: "find-date", "{game.date}" }
                                        td { class: "find-lexicon", "{game.lexicon}" }
                                        td { class: "find-bingos", title: "{game.bingos}", "{game.bingos}" }
                                    }
                                }
                            }
                        }
                    }
                }
                if found.games.len() < found.total && found.error.is_none() {
                    button {
                        r#type: "button",
                        class: "find-more",
                        disabled: found.looking,
                        onclick: more,
                        if found.looking { {tr!("Loading…")} } else { {tr!("Show more games")} }
                    }
                }
            } else if !found.looking && found.error.is_none() && *searches.read() > 0 {
                p { class: "muted find-empty", {tr!("No games found. Try part of a name, or fewer filters.")} }
            }
            if let Some(error) = found.error.clone() {
                p { class: "error find-empty", role: "alert",
                    // i18n: {error} says why, as "the site couldn't be reached".
                    {tr!("Couldn't search cross-tables: {error}.", error)}
                    " "
                    button {
                        r#type: "button",
                        class: "link",
                        onclick: move |_| {
                            let mut search = search;
                            search(url.peek().clone(), false);
                        },
                        {tr!("Try again")}
                    }
                }
            }
        }
        if let Some(error) = error {
            p { class: "error find-error", role: "alert", "{error}" }
        }
        div { class: "actions find-actions",
            p { class: "muted small find-status", role: "status",
                "{status}"
                if some_unselected && !busy {
                    " "
                    button {
                        r#type: "button",
                        class: "link",
                        title: tr!("Select every game listed above"),
                        onclick: move |_| find.write().select_all(&results.peek().games),
                        {tr!("Select all")}
                    }
                }
                if count > 0 && !busy {
                    " "
                    button {
                        r#type: "button",
                        class: "link",
                        onclick: move |_| find.write().selected.clear(),
                        {tr!("Deselect all")}
                    }
                }
            }
            div { class: "find-buttons",
                button { r#type: "button", onclick: move |_| dialog.set(None), {tr!("Cancel")} }
                if count > 0 {
                    button {
                        r#type: "button",
                        disabled: busy,
                        onclick: move |_| {
                            let selected = find.peek().selected.clone();
                            let mut open = open;
                            open(selected, false, true);
                        },
                        "{analyze_label}"
                    }
                    if count == 1 && !state.game_tabs.read().dialog_new_tab {
                        button {
                            r#type: "button",
                            disabled: busy,
                            onclick: move |_| {
                                let selected = find.peek().selected.clone();
                                let mut open = open;
                                open(selected, true, false);
                            },
                            {tr!("Open in new tab")}
                        }
                    }
                    button {
                        r#type: "button",
                        class: "primary",
                        disabled: busy,
                        onclick: move |_| {
                            let selected = find.peek().selected.clone();
                            let mut open = open;
                            open(selected, false, false);
                        },
                        "{open_label}"
                    }
                }
            }
        }
    }
}

/// A player's box: part of a name finds the games of everyone it fits, and
/// the players it suggests can be picked, with the arrow keys and Enter or
/// a click, to find that player's alone.
#[component]
fn PlayerField(seat: usize, label: &'static str, hint: &'static str) -> Element {
    let state = use_context::<AppState>();
    let mut find = state.find_games;
    let mut suggested = use_signal(Vec::<KnownPlayer>::new);
    let mut marked = use_signal(|| None::<usize>);
    let mut lookups = use_signal(|| 0u64);
    let id = format!("find-player-{seat}");
    let list_id = format!("{id}-list");
    let mut close = move || {
        // Drops a lookup on its way too.
        lookups += 1;
        suggested.set(Vec::new());
        marked.set(None);
    };
    let mut pick = move |player: KnownPlayer| {
        find.write().players[seat] = PlayerPick {
            text: player.name,
            id: Some(player.id),
        };
        close();
    };
    let suggest = move |typed: String| {
        let name = typed.split_whitespace().collect::<Vec<_>>().join(" ");
        let lookup = *lookups.peek() + 1;
        lookups.set(lookup);
        if name.chars().count() < NAME_MIN_CHARS {
            suggested.set(Vec::new());
            marked.set(None);
            return;
        }
        spawn(async move {
            crate::platform::sleep_ms(PAUSE_MS).await;
            if *lookups.peek() != lookup {
                return;
            }
            let url = format!(
                "{API}/players.php?search={}&maxcount={MOST_SUGGESTED}&nocount=1",
                encoded(&name)
            );
            // With none, the part of the name still finds games.
            let players = ask(&url)
                .await
                .and_then(|json| read_players(&json))
                .unwrap_or_default();
            if *lookups.peek() == lookup {
                suggested.set(players);
                marked.set(None);
            }
        });
    };
    let players = suggested.read().clone();
    let open = !players.is_empty();
    let at = *marked.read();
    rsx! {
        div { class: "find-field",
            label { r#for: "{id}", "{label}" }
            input {
                id: "{id}",
                r#type: "text",
                role: "combobox",
                autocomplete: "off",
                spellcheck: "false",
                placeholder: hint,
                "aria-expanded": open,
                "aria-autocomplete": "list",
                "aria-controls": "{list_id}",
                "aria-activedescendant": at.map(|index| format!("{list_id}-{index}")),
                value: "{find.read().players[seat].text}",
                oninput: move |event| {
                    let typed = event.value();
                    find.write().players[seat] = PlayerPick { text: typed.clone(), id: None };
                    let mut suggest = suggest;
                    suggest(typed);
                },
                onblur: move |_| close(),
                onkeydown: move |event| {
                    let count = suggested.peek().len();
                    if count == 0 {
                        return;
                    }
                    let now = *marked.peek();
                    match event.key() {
                        Key::ArrowDown => {
                            event.prevent_default();
                            marked.set(Some(now.map_or(0, |index| (index + 1) % count)));
                        }
                        Key::ArrowUp => {
                            event.prevent_default();
                            marked.set(Some(now.map_or(count - 1, |index| (index + count - 1) % count)));
                        }
                        Key::Enter => {
                            let player = now.and_then(|index| suggested.peek().get(index).cloned());
                            if let Some(player) = player {
                                event.prevent_default();
                                pick(player);
                            }
                        }
                        // Closes the list, not the window.
                        Key::Escape => {
                            event.stop_propagation();
                            close();
                        }
                        _ => {}
                    }
                },
            }
            div {
                id: "{list_id}",
                class: "find-suggested",
                role: "listbox",
                "aria-label": tr!("Players on cross-tables"),
                hidden: !open,
                for (index, player) in players.into_iter().enumerate() {
                    {
                        let pressed = player.clone();
                        rsx! {
                            div {
                                key: "{player.id}",
                                id: "{list_id}-{index}",
                                class: if at == Some(index) { "find-suggestion marked" } else { "find-suggestion" },
                                role: "option",
                                "aria-selected": at == Some(index),
                                // Before the box loses the focus, which
                                // closes the list.
                                onmousedown: move |event| {
                                    event.prevent_default();
                                    pick(pressed.clone());
                                },
                                span { "{player.name}" }
                                span { class: "muted small", "{player.about}" }
                            }
                        }
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn select_all_adds_the_games_listed_to_those_selected() {
        let game = |id| FoundGame {
            id,
            ..Default::default()
        };
        let mut find = FindGames {
            selected: vec![game(9), game(2)],
            ..Default::default()
        };
        find.select_all(&[game(1), game(2), game(3)]);
        let ids: Vec<u64> = find.selected.iter().map(|each| each.id).collect();
        assert_eq!(ids, [9, 2, 1, 3]);
    }

    #[test]
    fn a_search_asks_for_what_was_filled_in() {
        let mut find = FindGames::default();
        assert_eq!(
            search_url(&find),
            "https://api.cross-tables.com/recentanno.php?maxcount=50"
        );
        find.players[0] = PlayerPick {
            text: "Nigel Richards".into(),
            id: Some(6003),
        };
        find.players[1].text = " o'connor  m ".into();
        find.words = "qi, quixotry zebra".into();
        find.lexicon = "CSW24".into();
        assert_eq!(
            search_url(&find),
            "https://api.cross-tables.com/recentanno.php?maxcount=50&playerid=6003\
             &playernamefragment2=o%27connor%20m&words=QUIXOTRY%20ZEBRA&lexicon=CSW24"
        );
        // A name or word still too short to look for is left out.
        find = FindGames::default();
        find.players[0].text = "n".into();
        find.words = "qi".into();
        assert_eq!(
            search_url(&find),
            "https://api.cross-tables.com/recentanno.php?maxcount=50"
        );
    }

    #[test]
    fn games_are_read_as_cross_tables_lists_them() {
        let json = r#"{"anno": [
            {"id": "60869", "player1name": "Nigel Richards", "player2name": "Daniel Blake",
             "bingos": "(T)RITONES, ANODiSE", "lexicon": "CSW24", "tourneyname": "Albany, NY",
             "tourneyround": "1", "tourneydate": "2026-07-02"},
            {"id": 60822, "player1name": "Nigel Richards", "player2name": "Adam Logan",
             "bingos": null, "lexicon": "CSW24", "tourneyname": "Tournament Game",
             "tourneyround": "0", "tourneydate": null}
        ], "overallcount": "41"}"#;
        let (games, total) = read_games(json).unwrap();
        assert_eq!(total, Some(41));
        assert_eq!(games[0].id, 60869);
        assert_eq!(games[0].title(), "Nigel Richards – Daniel Blake");
        assert_eq!(
            games[0].details(),
            "Albany, NY · Round 1 · Jul 2, 2026 · CSW24"
        );
        assert_eq!(games[1].details(), "Tournament Game · CSW24");
        assert_eq!(
            read_games(r#"{"error": "no such player"}"#),
            Err("no such player".to_string())
        );
        assert!(read_games("<html>").is_err());
        assert_eq!(read_games(r#"{"anno": []}"#), Ok((Vec::new(), None)));
    }

    #[test]
    fn players_are_told_apart_by_where_they_live_and_their_rating() {
        let json = r#"{"players": [
            {"playerid": "6003", "name": "Nigel Richards", "location": "Kuala Lumpur (MYS)",
             "twlrating": "2170", "cswrating": "2214"},
            {"playerid": "7", "name": "Nigel New", "location": "", "twlrating": "0", "cswrating": "0"}
        ]}"#;
        let players = read_players(json).unwrap();
        assert_eq!(players[0].about, "Kuala Lumpur (MYS) · 2214");
        assert_eq!(players[1].about, "");
    }

    #[test]
    fn nicknames_alone_get_the_full_names() {
        let players = ["Zach Bittker".to_string(), "Evan Chester".to_string()];
        assert_eq!(
            with_full_names(
                "#player1 Zach Zach\n#player2 Evan\n>Zach: GINSZ H4 ZINGS +50 50\n",
                &players
            ),
            "#player1 Zach Zach Bittker\n#player2 Evan Evan Chester\n>Zach: GINSZ H4 ZINGS +50 50\n"
        );
        // Names a GCG gives stay as it writes them.
        let named = "#player1 zb Zachary Bittker\n#player2 Evan_C Evan C\n";
        assert_eq!(with_full_names(named, &players), named);
    }
}
