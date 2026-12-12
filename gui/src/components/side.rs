use crate::state::AppState;
use dioxus::prelude::*;
use magpie_client::types::split_letters;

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
    // A finished game's turns still have a player to move, but its end.
    let over = state.game_over_here();
    rsx! {
        div { class: "scores",
            for player in 0..2usize {
                ScoreCard {
                    key: "{player}",
                    player,
                    name: record.players[player].clone(),
                    score: position.scores[player],
                    to_move: position.on_turn == player && !over,
                }
            }
        }
    }
}

#[component]
fn ScoreCard(player: usize, name: String, score: i32, to_move: bool) -> Element {
    let state = use_context::<AppState>();
    let mut editing = use_signal(|| false);
    let mut draft = use_signal(String::new);
    let turn = if to_move { " to-move" } else { "" };
    let class = format!("card score owner-{player}{turn}");
    rsx! {
        div { class: "{class}",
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

/// Every tile not on the board or the rack shown, a row per letter.
#[component]
pub fn UnseenPanel() -> Element {
    let state = use_context::<AppState>();
    let Some(position) = state.position() else {
        return rsx! {};
    };
    let distribution = state.distribution.read().clone();
    let own_rack = split_letters(&state.rack.read());
    let mut unseen = distribution
        .as_ref()
        .map(|distribution| distribution.unseen(&position, &own_rack))
        .unwrap_or_default();
    // The letters in order, then the blanks.
    unseen.sort_by_key(|(letter, _)| letter == "?");
    let unseen_total: u32 = unseen.iter().map(|(_, count)| count).sum();
    let in_bag = unseen_total.saturating_sub(7);
    let letter_pixels = f64::from(crate::state::UNSEEN_LETTER_PIXELS)
        * f64::from(state.settings.read().unseen_text_size)
        / 100.0;
    let unseen_class = {
        let settings = state.settings.read();
        format!(
            "unseen mono font-{}{}",
            settings.unseen_font.attribute(),
            if settings.unseen_bold { " bold" } else { "" }
        )
    };
    rsx! {
        div { class: "unseen-panel",
            div { class: "strong", "{unseen_total} unseen tiles" }
            div { class: "muted small", "{in_bag} in the bag, {unseen_total - in_bag} on the other rack" }
            div {
                class: "{unseen_class}",
                // Settings ▸ Appearance ▸ Unseen tiles sets their size.
                style: "font-size: {letter_pixels:.1}px;",
                for (letter, count) in unseen.into_iter().filter(|(_, count)| *count > 0) {
                    div { key: "{letter}",
                        span { class: "visually-hidden", "{letter}: {count}" }
                        span { "aria-hidden": "true", "{tile_row(&letter, count)}" }
                    }
                }
            }
        }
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
