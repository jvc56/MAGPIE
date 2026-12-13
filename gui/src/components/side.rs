use crate::appearance::{UnseenSide, UnseenView};
use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::{display_letter, split_letters};

/// Each player's name in their color, with their score under it; the
/// player to move has a wash of their color, a thicker band and an
/// outline. Clicking a name edits it.
#[component]
pub fn ScoresPanel() -> Element {
    let state = use_context::<AppState>();
    let record = state.record.read().clone();
    let position = state.position();
    let (Some(record), Some(position)) = (record, position) else {
        return rsx! {};
    };
    // A finished game's turns still have a player to move, but its end:
    // there the winner's box is lit as the player to move's is, with
    // "Winner" over the name, and the loser's fades; a tie lights both.
    let over = state.game_over_here();
    let spread = position.scores[0] - position.scores[1];
    let playing = state.play.read().is_some();
    rsx! {
        div { class: "scores",
            button {
                class: "swap-names",
                r#type: "button",
                disabled: playing,
                title: if playing { "A game against MAGPIE keeps its seats" } else { "Swap names: give each player the other's name; the moves stay where they are" },
                "aria-label": "Swap names",
                onclick: move |_| state.swap_player_names(),
                "⇄"
            }
            for player in 0..2usize {
                ScoreCard {
                    key: "{player}",
                    player,
                    name: record.players[player].clone(),
                    score: position.scores[player],
                    to_move: position.on_turn == player && !over,
                    result: if !over {
                        None
                    } else if spread == 0 {
                        Some(GameResult::Tie)
                    } else if (spread > 0) == (player == 0) {
                        Some(GameResult::Won)
                    } else {
                        Some(GameResult::Lost(spread.unsigned_abs()))
                    },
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
}

#[component]
fn ScoreCard(
    player: usize,
    name: String,
    score: i32,
    to_move: bool,
    result: Option<GameResult>,
) -> Element {
    let state = use_context::<AppState>();
    let mut editing = use_signal(|| false);
    let mut draft = use_signal(String::new);
    let turn = match result {
        Some(GameResult::Won | GameResult::Tie) => " to-move result",
        Some(GameResult::Lost(_)) => " lost result",
        None if to_move => " to-move",
        None => "",
    };
    let class = format!("card score owner-{player}{turn}");
    let result_label = match result {
        Some(GameResult::Won) => "Winner".to_string(),
        Some(GameResult::Tie) => "Tie".to_string(),
        Some(GameResult::Lost(by)) => format!("Lost by {by}"),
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
                        "aria-label": "Player {player + 1}'s name",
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
                    title: "Click to rename",
                    onclick: {
                        let name = name.clone();
                        move |_| {
                            draft.set(name.clone());
                            editing.set(true);
                        }
                    },
                    "{name}"
                    if to_move {
                        span { class: "visually-hidden", ", to move" }
                    }
                }
            }
            div { class: "score-value", "{score}" }
        }
    }
}

/// A letter of the set: its name, its tiles unseen, all its tiles, and
/// whether it is a vowel.
type SetLetter = (String, u32, u32, bool);

/// The tiles not on the board or the rack, in a strip on one side of the
/// board (Settings ▸ Appearance, or dragged there by its grip), `size`
/// pixels high or wide as its divider was dragged (0 to fit): the total
/// and how many are in the bag, then the tiles as letters (EEEEEEE), as
/// counts (E 7), or as the whole tile set with the tiles seen greyed out.
/// Fitted, it is as big as the whole bag's tiles would make it, under
/// what it shows: its size stays put as the game goes on.
#[component]
pub fn UnseenStrip(side: UnseenSide, size: u32) -> Element {
    let state = use_context::<AppState>();
    let Some(position) = state.position() else {
        return rsx! {};
    };
    let Some(distribution) = state.distribution.read().clone() else {
        return rsx! {};
    };
    let own_rack = split_letters(&state.rack.read());
    let unseen = distribution.unseen(&position, &own_rack);
    let unseen_of = |letter: &str| {
        unseen
            .iter()
            .find(|(name, _)| name == letter)
            .map_or(0, |(_, count)| *count)
    };
    // Every letter of the set, in order with the blanks last: its unseen
    // tiles and all of its tiles.
    let mut letters: Vec<SetLetter> = distribution
        .letters
        .iter()
        .map(|entry| {
            let letter = display_letter(&entry.letter).to_string();
            let left = unseen_of(&letter);
            (letter, left, entry.count, entry.vowel)
        })
        .collect();
    letters.sort_by_key(|(letter, ..)| letter == "?");
    // The whole bag, which sizes a fitted strip.
    let full: Vec<SetLetter> = letters
        .iter()
        .map(|(letter, _, count, vowel)| (letter.clone(), *count, *count, *vowel))
        .collect();
    let (letter_pixels, view, font_class) = {
        let settings = state.settings.read();
        (
            f64::from(crate::state::UNSEEN_LETTER_PIXELS) * f64::from(settings.unseen_text_size)
                / 100.0,
            settings.unseen_view,
            format!(
                "font-{}{}",
                settings.unseen_font.attribute(),
                if settings.unseen_bold { " bold" } else { "" }
            ),
        )
    };
    let shape = if side.across() { "across" } else { "down" };
    // Its divider's size, or as big as its tiles.
    let sized = match (size, side.across()) {
        (0, _) => String::new(),
        (size, true) => format!("flex: 0 0 {size}px; max-height: none;"),
        (size, false) => format!("flex: 0 0 {size}px; max-width: none;"),
    };
    rsx! {
        aside {
            class: "unseen-strip {shape}",
            style: "{sized}",
            "aria-label": "Unseen tiles",
            div { class: "unseen-stack",
                if size == 0 {
                    div { class: "unseen-sizer", "aria-hidden": "true",
                        {unseen_head(&full, false)}
                        {unseen_body(&full, view, letter_pixels, &font_class)}
                    }
                }
                div { class: "unseen-shown",
                    {unseen_head(&letters, true)}
                    {unseen_body(&letters, view, letter_pixels, &font_class)}
                }
            }
        }
    }
}

/// The strip's head: its grip (`grip`; the sizer's copy has none to
/// drag), the tiles unseen, those in the bag, and their vowels,
/// consonants and blanks, in words across the board and as "5 V · 9 C ·
/// 1 ?" beside it.
fn unseen_head(letters: &[SetLetter], grip: bool) -> Element {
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
    let split = format!(
        "{vowels} {} · {consonants} {} · {blanks} {}",
        if vowels == 1 { "vowel" } else { "vowels" },
        if consonants == 1 {
            "consonant"
        } else {
            "consonants"
        },
        if blanks == 1 { "blank" } else { "blanks" },
    );
    let short = format!("{vowels} V · {consonants} C · {blanks} ?");
    rsx! {
        div { class: "unseen-head",
            span {
                class: if grip { "unseen-grip" } else { "unseen-grip-space" },
                title: if grip { "Drag to another side of the board" } else { "" },
                "aria-hidden": "true",
                "⠿"
            }
            span { class: "strong", "{unseen_total} unseen" }
            // Beside the board, each on a line of its own and short, the
            // full words on hover (main.css).
            span { class: "muted", title: "{in_bag} in the bag",
                "{in_bag} in "
                span { class: "unseen-long", "the " }
                "bag"
            }
            span { class: "muted unseen-split unseen-long", "{split}" }
            span { class: "muted unseen-split unseen-short", title: "{split}", "{short}" }
        }
    }
}

/// The strip's tiles, as `view` shows them.
fn unseen_body(
    letters: &[SetLetter],
    view: UnseenView,
    letter_pixels: f64,
    font_class: &str,
) -> Element {
    match view {
        UnseenView::Letters => rsx! {
            div {
                class: "unseen unseen-letters mono {font_class}",
                // Settings ▸ Appearance ▸ Unseen tiles sets their size.
                style: "font-size: {letter_pixels:.1}px;",
                for (letter, left, ..) in letters.iter().filter(|(_, left, ..)| *left > 0) {
                    span { key: "{letter}",
                        span { class: "visually-hidden", "{letter}: {left}" }
                        span { "aria-hidden": "true", "{tile_row(letter, *left)}" }
                    }
                }
            }
        },
        UnseenView::Counts => rsx! {
            div {
                class: "unseen unseen-counts {font_class}",
                style: "font-size: {letter_pixels:.1}px;",
                for (letter, left, _, vowel) in letters.iter().filter(|(_, left, ..)| *left > 0) {
                    span {
                        key: "{letter}",
                        class: if letter == "?" { "unseen-count blank" } else if *vowel { "unseen-count vowel" } else { "unseen-count" },
                        span { class: "count-letter", "{letter}" }
                        span { class: "count-number", "{left}" }
                    }
                }
            }
        },
        UnseenView::TileSet => rsx! {
            div {
                class: "unseen-set {font_class}",
                style: "font-size: {letter_pixels:.1}px;",
                for (letter, left, count, _) in letters.iter().filter(|(_, _, count, _)| *count > 0) {
                    span { key: "{letter}", class: "set-letter",
                        span { class: "visually-hidden", "{letter}: {left} of {count} unseen" }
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
