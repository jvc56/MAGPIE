use crate::appearance::UnseenView;
use crate::score_edit::{parse_score, score_change};
use crate::state::AppState;
use dioxus::prelude::*;

/// How often the score cards' clocks are redrawn, in milliseconds.
const CLOCK_TICK_MS: u64 = 250;
use magpie_client::types::{display_letter, split_letters};

/// Each player's name in their color, with their score under it; the
/// player to move has a wash of their color, a thicker band and an
/// outline. Clicking a name edits it, and clicking a score sets it to
/// another for a what-if (score_edit.rs): an edited score has a badge with
/// how far it is from the game's, and the game's under it with ↺ to put it
/// back. In a game against MAGPIE on clocks, each player's time left is
/// under their score, the one to move's running, and in red once in
/// overtime.
#[component]
pub fn ScoresPanel() -> Element {
    let state = use_context::<AppState>();
    // The clocks' time, moved on while a game on clocks goes on.
    let mut now_ms = use_signal(crate::platform::now_ms);
    use_future(move || async move {
        loop {
            crate::platform::sleep_ms(CLOCK_TICK_MS).await;
            if state
                .session()
                .is_some_and(|session| session.clock.is_some())
            {
                now_ms.set(crate::platform::now_ms());
            }
        }
    });
    let record = state.record.read().clone();
    let position = state.position();
    let (Some(record), Some(position)) = (record, position) else {
        return rsx! {};
    };
    // A finished game's turns still have a player to move, but its end:
    // there the winner's box is lit as the player to move's is, with
    // "Winner" over the name, and the loser's stays unlit; a tie lights both.
    let over = state.game_over_here();
    let playing = state.session().is_some();
    let can_edit = state.can_edit_scores();
    // Edited here, or carried on from an earlier turn's edit (at the end
    // too, which can't be edited itself, its result by the scores shown).
    let edits = [state.score_edit(0), state.score_edit(1)];
    let shown = [0, 1].map(|player| edits[player].unwrap_or(position.scores[player]));
    let spread = shown[0] - shown[1];
    // A game lost on time ends there: its cards say who won, whatever
    // the scores.
    let at_end = *state.cursor.read() >= record.event_count();
    let lost_on_time = state.time_loss().map(|(loser, _)| loser).filter(|_| at_end);
    // The clock runs for the player to move at the end of the game; a
    // finished game's clocks show as they stopped.
    let final_clocks = state
        .final_clocks()
        .map(|clock| [0, 1].map(|player| (clock.remaining(player, 2, 0.0), false)));
    let clocks = state
        .session()
        .and_then(|session| session.clock)
        .map(|clock| {
            let on_turn = record
                .position(record.event_count())
                .map_or(2, |position| position.on_turn);
            let now = *now_ms.read();
            [0, 1].map(|player| {
                (
                    clock.remaining(player, on_turn, now),
                    player == on_turn && clock.since_ms.is_some(),
                )
            })
        })
        .or(final_clocks);
    rsx! {
        div { class: "scores",
            button {
                class: "swap-names",
                r#type: "button",
                disabled: playing,
                title: if playing { tr!("A game against MAGPIE keeps its seats") } else { tr!("Swap names: give each player the other's name; the moves stay where they are") },
                "aria-label": tr!("Swap names"),
                onclick: move |_| state.swap_player_names(),
                "⇄"
            }
            for player in 0..2usize {
                ScoreCard {
                    key: "{player}",
                    player,
                    name: record.players[player].clone(),
                    score: position.scores[player],
                    edited: edits[player],
                    can_edit,
                    to_move: position.on_turn == player && !over && lost_on_time.is_none(),
                    clock: clocks.map(|clocks| clocks[player]),
                    result: game_result(player, lost_on_time, over, spread),
                }
            }
        }
    }
}

/// How a finished game went for a player.
#[derive(Clone, Copy, Debug, PartialEq)]
enum GameResult {
    Won,
    Tie,
    /// By this many points.
    Lost(u32),
    /// Out of time on the clock, whatever the scores.
    LostOnTime,
}

/// The result a player's card shows: none while the game goes on, and a
/// loss on time whatever the scores.
fn game_result(
    player: usize,
    lost_on_time: Option<usize>,
    over: bool,
    spread: i32,
) -> Option<GameResult> {
    if let Some(loser) = lost_on_time {
        return Some(if loser == player {
            GameResult::LostOnTime
        } else {
            GameResult::Won
        });
    }
    if !over {
        None
    } else if spread == 0 {
        Some(GameResult::Tie)
    } else if (spread > 0) == (player == 0) {
        Some(GameResult::Won)
    } else {
        Some(GameResult::Lost(spread.unsigned_abs()))
    }
}

#[component]
fn ScoreCard(
    player: usize,
    name: String,
    score: i32,
    /// The score edited for a what-if, if it is.
    edited: Option<i32>,
    can_edit: bool,
    to_move: bool,
    result: Option<GameResult>,
    /// The player's time left on a clock, in seconds (below zero in
    /// overtime), and whether it is running.
    clock: Option<(f64, bool)>,
) -> Element {
    let state = use_context::<AppState>();
    let mut editing = use_signal(|| false);
    let mut draft = use_signal(String::new);
    let mut editing_score = use_signal(|| false);
    let mut score_draft = use_signal(String::new);
    // Sets the score typed: empty puts the game's back, and anything but a
    // number changes nothing.
    let set_typed_score = move || {
        let typed = score_draft.read().clone();
        let mut editing_score = editing_score;
        editing_score.set(false);
        if typed.trim().is_empty() {
            state.set_score_edit(player, None);
        } else if let Some(typed) = parse_score(&typed) {
            state.set_score_edit(player, Some(typed));
        }
    };
    let shown = edited.unwrap_or(score);
    let change = edited.map(|edited| score_change(edited, score));
    let turn = match result {
        Some(GameResult::Won | GameResult::Tie) => " to-move result",
        Some(GameResult::Lost(_)) => " lost result",
        Some(GameResult::LostOnTime) => " lost result lost-on-time",
        None if to_move => " to-move",
        None => "",
    };
    let class = format!(
        "card score owner-{player}{turn}{}",
        if edited.is_some() { " edited" } else { "" }
    );
    let number = player + 1;
    let score_label = match edited {
        // i18n: {number} is 1 or 2; {score} the score edited, {game} the game's.
        Some(edited) => tr!(
            "Player {number}'s score, {score}, edited from the game's {game}; click to change it",
            number,
            score = edited,
            game = score
        ),
        // i18n: {number} is 1 or 2.
        None => tr!(
            "Player {number}'s score, {score}; click to change it",
            number,
            score
        ),
    };
    let result_label = match result {
        // i18n: over the winner's name, once the game is over.
        Some(GameResult::Won) => tr!("Winner").to_string(),
        // i18n: over both names, when the game ends in a tie.
        Some(GameResult::Tie) => trc!("game result", "Tie").to_string(),
        // i18n: over the loser's name; {points} is the spread.
        Some(GameResult::Lost(by)) => tr!("Lost by {points}", points = by),
        Some(GameResult::LostOnTime) => tr!("Lost on time").to_string(),
        None => String::new(),
    };
    rsx! {
        div { class: "{class}",
            if result.is_some() {
                div { class: "result-label", role: "status", "{result_label}" }
            }
            if *editing.read() {
                form {
                    class: "name-form",
                    onsubmit: move |event| {
                        event.prevent_default();
                        state.rename_player(player, &draft.read());
                        editing.set(false);
                    },
                    input {
                        class: "player-name",
                        // i18n: {number} is 1 or 2.
                        "aria-label": tr!("Player {number}'s name", number),
                        value: "{draft}",
                        onmounted: move |element| async move {
                            let _ = element.data().set_focus(true).await;
                        },
                        oninput: move |event| draft.set(event.value()),
                        onkeydown: move |event| {
                            if event.key() == Key::Escape {
                                event.stop_propagation();
                                editing.set(false);
                            }
                        },
                        onblur: move |_| {
                            if *editing.read() {
                                state.rename_player(player, &draft.read());
                                editing.set(false);
                            }
                        },
                    }
                }
            } else {
                button {
                    class: "player-name",
                    title: tr!("Click to rename"),
                    onclick: {
                        let name = name.clone();
                        move |_| {
                            draft.set(name.clone());
                            editing.set(true);
                        }
                    },
                    "{name}"
                    if to_move {
                        // i18n: said aloud after the player's name: theirs is the move.
                        span { class: "visually-hidden", {tr!(", to move")} }
                    }
                }
            }
            if *editing_score.read() {
                form {
                    class: "score-form",
                    onsubmit: move |event| {
                        event.prevent_default();
                        set_typed_score();
                    },
                    input {
                        class: "score-value score-input",
                        "aria-label": tr!("Player {number}'s score", number),
                        inputmode: "numeric",
                        value: "{score_draft}",
                        onmounted: move |element| async move {
                            let _ = element.data().set_focus(true).await;
                        },
                        oninput: move |event| score_draft.set(event.value()),
                        onkeydown: move |event| {
                            if event.key() == Key::Escape {
                                event.stop_propagation();
                                editing_score.set(false);
                            }
                        },
                        onblur: move |_| {
                            if *editing_score.read() {
                                set_typed_score();
                            }
                        },
                    }
                }
            } else if can_edit {
                button {
                    class: "score-value",
                    r#type: "button",
                    title: tr!("Click to set another score, for a sim, endgame or pre-endgame solve with it; the game keeps its own"),
                    "aria-label": "{score_label}",
                    onclick: move |_| {
                        score_draft.set(shown.to_string());
                        editing_score.set(true);
                    },
                    "{shown}"
                    if let Some(change) = &change {
                        span { class: "score-change", "aria-hidden": "true", "{change}" }
                    }
                }
            } else {
                div { class: "score-value", "{shown}",
                    if let Some(change) = &change {
                        span { class: "score-change", "aria-hidden": "true", "{change}" }
                    }
                }
            }
            if let Some((left, running)) = clock {
                div {
                    class: if left < 0.0 { "score-clock overtime" } else if running { "score-clock running" } else { "score-clock" },
                    title: if left < 0.0 { tr!("In overtime: points off for each minute, or part of one, at the end of the game") } else { tr!("Time left on the clock") },
                    "{crate::play::clock_text(left)}"
                }
            }
            if edited.is_some() {
                div { class: "score-was",
                    // i18n: under a score edited: the game's own score.
                    span { {tr!("was {score}", score)} }
                    if can_edit {
                        button {
                            class: "score-reset",
                            r#type: "button",
                            title: tr!("Back to the game's score, {score}", score),
                            // i18n: {number} is 1 or 2.
                            "aria-label": tr!("Back to Player {number}'s score in the game, {score}", number, score),
                            onclick: move |_| state.set_score_edit(player, None),
                            "↺"
                        }
                    }
                }
            }
        }
    }
}

/// A letter of the set: its name, its tiles unseen, all its tiles, and
/// whether it is a vowel.
pub(crate) type SetLetter = (String, u32, u32, bool);

/// Every letter of the set, in order with the blanks last (or first): its
/// tiles unseen by a player with `own_rack` at `position`, and all of its
/// tiles.
pub(crate) fn set_letters(
    distribution: &magpie_client::types::Distribution,
    position: &magpie_client::types::Position,
    own_rack: &[String],
    blanks_first: bool,
) -> Vec<SetLetter> {
    let unseen = distribution.unseen(position, own_rack);
    let unseen_of = |letter: &str| {
        unseen
            .iter()
            .find(|(name, _)| name == letter)
            .map_or(0, |(_, count)| *count)
    };
    let mut letters: Vec<SetLetter> = distribution
        .letters
        .iter()
        .map(|entry| {
            let letter = display_letter(&entry.letter).to_string();
            let left = unseen_of(&letter);
            (letter, left, entry.count, entry.vowel)
        })
        .collect();
    letters.sort_by_key(|(letter, ..)| (letter == "?") != blanks_first);
    letters
}

/// The tiles not on the board or the rack, in a panel of their own: the
/// total and how many are in the bag, then the tiles as letters (EEEEEEE),
/// as counts (E 7), or as the whole tile set with the tiles seen greyed
/// out. The tiles run in groups, a letter's together and a little apart
/// from the next letter's, wrapping as words do, at the largest size that
/// fits the panel (assets/dock.js, `--unseen-fit`), within the least and
/// most size of Settings ▸ Appearance; the panel's text size
/// (Ctrl+− and Ctrl+=) sizes the head alone.
#[component]
pub fn UnseenStrip() -> Element {
    let state = use_context::<AppState>();
    let Some(position) = state.position() else {
        return rsx! {};
    };
    let Some(distribution) = state.distribution.read().clone() else {
        return rsx! {};
    };
    let own_rack = split_letters(&state.rack.read());
    // Blanks last, or first, as Settings ▸ Appearance says.
    let blanks_first = state.settings.read().unseen_blanks_first;
    let letters = set_letters(&distribution, &position, &own_rack, blanks_first);
    let (head_scale, view, font_class, min_px, max_px) = {
        let settings = state.settings.read();
        (
            f64::from(settings.unseen_text_size) / 100.0,
            settings.unseen_view,
            format!(
                "font-{}{}",
                settings.unseen_font.attribute(),
                if settings.unseen_bold { " bold" } else { "" }
            ),
            settings.unseen_min_px,
            settings.unseen_max_px.max(settings.unseen_min_px),
        )
    };
    // What the groups' widths depend on, so dock.js measures them again
    // only when it changes: the view, the font, and the tiles.
    let measure = format!(
        "{}|{font_class}|{}",
        view.attribute(),
        letters
            .iter()
            .map(|(letter, left, count, _)| format!("{letter}{left}/{count}"))
            .collect::<Vec<_>>()
            .join(",")
    );
    rsx! {
        aside {
            class: "unseen-strip",
            "aria-label": tr!("Unseen tiles"),
            style: "--unseen-head-scale: {head_scale};",
            "data-min-px": "{min_px}",
            "data-max-px": "{max_px}",
            {unseen_head(&letters)}
            {unseen_body(&letters, view, &font_class, &measure)}
        }
    }
}

/// The strip's head: the tiles unseen, those in the bag, and their vowels,
/// consonants and blanks, in words when the panel is wide and as "5 V · 9
/// C · 1 ?" when it is narrow.
fn unseen_head(letters: &[SetLetter]) -> Element {
    let unseen_total: u32 = letters.iter().map(|(_, left, ..)| left).sum();
    let in_bag = unseen_total.saturating_sub(7);
    let blanks: u32 = letters
        .iter()
        .filter(|(letter, ..)| letter == "?")
        .map(|(_, left, ..)| left)
        .sum();
    let vowels: u32 = letters
        .iter()
        .filter(|(letter, _, _, vowel)| *vowel && letter != "?")
        .map(|(_, left, ..)| left)
        .sum();
    let consonants = unseen_total - vowels - blanks;
    let split = [
        trn!("{n} vowel", "{n} vowels", vowels),
        trn!("{n} consonant", "{n} consonants", consonants),
        // i18n: blank tiles.
        trn!("{n} blank", "{n} blanks", blanks),
    ]
    .join(" · ");
    // i18n: short for the vowels, consonants and blanks unseen, in a narrow panel: V vowels, C consonants, ? blanks.
    let short = tr!(
        "{vowels} V · {consonants} C · {blanks} ?",
        vowels,
        consonants,
        blanks
    );
    let bag = trn!("{n} in the bag", "{n} in the bag", in_bag);
    rsx! {
        div { class: "unseen-head",
            // i18n: tiles not seen: not on the board nor on the rack.
            span { class: "strong", {trn!("{n} unseen", "{n} unseen", unseen_total)} }
            // Narrow, each on a line of its own and short, the full words
            // on hover (main.css).
            span { class: "muted", title: "{bag}",
                span { class: "unseen-long", "{bag}" }
                // i18n: tiles in the bag, short, in a narrow panel.
                span { class: "unseen-short", {trn!("{n} in bag", "{n} in bag", in_bag)} }
            }
            span { class: "muted unseen-split unseen-long", "{split}" }
            span { class: "muted unseen-split unseen-short", title: "{split}", "{short}" }
        }
    }
}

/// The strip's tiles, as `view` shows them: a group for each letter.
pub(crate) fn unseen_body(
    letters: &[SetLetter],
    view: UnseenView,
    font_class: &str,
    measure: &str,
) -> Element {
    match view {
        UnseenView::Letters => rsx! {
            div { class: "unseen unseen-tiles unseen-letters mono {font_class}", "data-measure": "{measure}",
                for (letter, left, ..) in letters.iter().filter(|(_, left, ..)| *left > 0) {
                    span { key: "{letter}", class: if letter == "?" { "unseen-group blank" } else { "unseen-group" },
                        span { class: "visually-hidden", "{letter}: {left}" }
                        span { "aria-hidden": "true", "{tile_row(letter, *left)}" }
                    }
                }
            }
        },
        UnseenView::Counts => rsx! {
            div { class: "unseen unseen-tiles unseen-counts {font_class}", "data-measure": "{measure}",
                for (letter, left, _, vowel) in letters.iter().filter(|(_, left, ..)| *left > 0) {
                    span {
                        key: "{letter}",
                        class: if letter == "?" { "unseen-group unseen-count blank" } else if *vowel { "unseen-group unseen-count vowel" } else { "unseen-group unseen-count" },
                        span { class: "count-letter", "{letter}" }
                        span { class: "count-number", "{left}" }
                    }
                }
            }
        },
        UnseenView::TileSet => rsx! {
            div { class: "unseen unseen-tiles unseen-set {font_class}", "data-measure": "{measure}",
                for (letter, left, count, _) in letters.iter().filter(|(_, _, count, _)| *count > 0) {
                    span { key: "{letter}", class: "unseen-group set-letter",
                        // i18n: said aloud: {letter} is a tile's letter; {left} of its {count} tiles are unseen.
                        span { class: "visually-hidden", {tr!("{letter}: {left} of {count} unseen", letter, left, count)} }
                        for tile_idx in 0..*count {
                            span {
                                key: "{tile_idx}",
                                class: if tile_idx < *left { "set-tile" } else { "set-tile seen" },
                                "aria-hidden": "true",
                                "{letter}"
                            }
                        }
                    }
                }
            }
        },
    }
}

/// A letter's unseen tiles, one character each: `AAAAAAA`, `??`; a letter
/// of more than one character is spaced (`CH CH`).
fn tile_row(letter: &str, count: u32) -> String {
    let tiles = vec![letter; count as usize];
    if letter.chars().count() > 1 {
        tiles.join(" ")
    } else {
        tiles.concat()
    }
}
