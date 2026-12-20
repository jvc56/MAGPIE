use crate::components::toolbar::NavButtons;
use crate::state::AppState;
use dioxus::prelude::*;

/// The rack, in the order Start, Back, Shuffle, Return tiles, the rack,
/// Type the rack, Random rack, Forward, End. The rack is typed in its place
/// (RackBar). The row is in a room that dock.js centers on the board's
/// squares when the panel is right over or under the board.
#[component]
pub fn RackPanel() -> Element {
    rsx! {
        div { class: "rack-panel",
            div { class: "rack-room",
                div { class: "rack-row",
                    NavButtons { forward: false }
                    RackBar {}
                    NavButtons { forward: true }
                }
            }
        }
    }
}

/// Focuses the rack tile shown at `index`, once it is drawn.
pub(crate) fn focus_rack_tile(index: usize) {
    document::eval(&format!(
        "requestAnimationFrame(() => document.querySelector('.rack [data-rack-index=\"{index}\"]')?.focus());"
    ));
}

/// Whether the game is over at the turn shown: its end takes no move;
/// earlier turns still can.
fn game_over_here(state: &AppState) -> bool {
    state
        .record
        .read()
        .as_ref()
        .is_some_and(|record| record.ended && *state.cursor.read() >= record.event_count())
}

/// The Engine tab, its first play taking the keyboard (↓ from the rack).
fn to_first_play(state: AppState) {
    state.select_tab(crate::state::Tab::Engine);
    document::eval(&format!(
        "requestAnimationFrame(() => {{ {} }});",
        crate::components::analysis::FIRST_PLAY
    ));
}

/// The rack's tiles, or, while it is typed (and while it is empty), the
/// box it is typed in: Enter generates the moves for it, Escape or leaving
/// the box shows the tiles again.
#[component]
fn RackBar() -> Element {
    let state = use_context::<AppState>();
    let mut typing = state.rack_typing;
    let rack = state.rack.read().clone();
    let cursor = *state.cursor.read();
    let ended = game_over_here(&state);
    // Against MAGPIE the rack is the one dealt: it isn't typed.
    let dealt = state.session().is_some();
    // The buttons' keys, as Settings ▸ Shortcuts has them.
    let key_of = |action: &str| {
        state
            .settings
            .read()
            .shortcut_key(action)
            .map(|key| format!(" ({})", crate::shortcuts::display_key(&key)))
            .unwrap_or_default()
    };
    let type_title = format!("{}{}", tr!("Type the rack"), key_of("typeRack"));
    let exchange_key = key_of("exchange");
    let draw_title = format!("{}{}", tr!("Draw a random rack"), key_of("drawRack"));
    let show_input = !ended && !dealt && (*typing.read() || rack.is_empty());
    let letters = state.rack_shown();
    // The tiles picked, to put down or to exchange, and with them picked,
    // Exchange in Type the rack's place.
    let picks = state.held_tiles();
    let exchange_text = {
        let mut sorted = picks.clone();
        sorted.sort_by_key(|pick| pick.index);
        let letters: Vec<String> = sorted
            .into_iter()
            .map(|pick| magpie_client::types::display_letter(&pick.letter).to_string())
            .collect();
        letters.concat()
    };
    // What an exchange of them keeps, and whether the bag allows one.
    let kept_text = {
        let kept: Vec<String> = state
            .kept_after(&picks)
            .iter()
            .map(|letter| magpie_client::types::display_letter(letter).to_string())
            .collect();
        if kept.is_empty() {
            // i18n: what an exchange keeps, in "Exchange {tiles}, keeping {kept}".
            tr!("nothing").to_string()
        } else {
            kept.concat()
        }
    };
    let exchange_refusal = state.exchange_refusal();
    // Too few in the bag leaves Exchange to be pointed at and clicked, to
    // say why it can't: a disabled button shows no tooltip everywhere.
    let can_exchange = !ended && state.can_act();
    let bag_refuses = exchange_refusal.is_some();
    let exchange_title = match &exchange_refusal {
        Some(refusal) => refusal.clone(),
        // i18n: {tiles} and {kept} are tiles, as AEI and NRST (or "nothing"); {key} is the shortcut in brackets after a space, as " (Ctrl+X)", or nothing.
        None => tr!(
            "Exchange {tiles}, keeping {kept}: put it in the Moves list{key}. Escape on the rack lets go of the tiles",
            tiles = exchange_text,
            kept = kept_text,
            key = exchange_key
        ),
    };
    // What the keys do on a tile, and what is picked, said aloud.
    let mut pick_title = tr!("Click or Space picks the tile, to put down where you tap a square or to exchange; its letter picks a tile of it, one more each time, and once all are picked lets go of them; Backspace lets go of the last picked, Escape of all, and Enter or Ctrl+X exchanges them").to_string();
    if !exchange_key.is_empty() {
        pick_title.push_str(". ");
        // i18n: {key} is the shortcut in brackets after a space, as " (Ctrl+X)".
        pick_title.push_str(&tr!("Exchange:{key}", key = exchange_key));
    }
    let pick_title = crate::shortcuts::keys_in_text(&pick_title);
    let picked_aloud = if picks.is_empty() {
        String::new()
    } else {
        let names = picks
            .iter()
            .map(|pick| magpie_client::types::display_letter(&pick.letter).to_string())
            .collect::<Vec<_>>()
            .join(", ");
        match &exchange_refusal {
            // i18n: {tiles} are the rack's tiles picked, as "A, E, I".
            Some(refusal) => format!("{} {refusal}", tr!("Picked {tiles}.", tiles = names)),
            // i18n: {tiles} are the rack's tiles picked, as "A, E, I"; {kept} the others, as NRST; {key} the shortcut in brackets after a space, as " (Ctrl+X)", or nothing.
            None => tr!(
                "Picked {tiles}, keeping {kept}. Exchange{key}, or tap a square to put down the first.",
                tiles = names,
                kept = kept_text,
                key = exchange_key
            ),
        }
    };
    let distribution = state.distribution.read().clone();
    let placed = !state.draft.read().is_empty();
    let on_turn_name = {
        let record = state.record.read();
        let position = state.position();
        match (record.as_ref(), position) {
            // Against MAGPIE, the rack shown is always the human's.
            (Some(record), Some(position)) => {
                let seat = state
                    .session()
                    .map_or(position.on_turn, |session| session.human);
                record.players[seat].clone()
            }
            _ => String::new(),
        }
    };
    rsx! {
        div {
            class: "rack-bar",
            role: "group",
            // i18n: {player} is a player's name.
            "aria-label": tr!("{player}'s rack", player = on_turn_name),
            // Clicked, or left by Enter in the rack box, the bar takes the
            // keys: Left and Right, here or on anything in it but the rack
            // box, go to the event before and the next (Ctrl with them moves a rack tile),
            // and Down to the first play of the Engine tab shown.
            tabindex: "-1",
            onkeydown: move |event| {
                let modifiers = event.modifiers();
                let plain = !modifiers.shift()
                    && !modifiers.ctrl()
                    && !modifiers.alt()
                    && !modifiers.meta();
                if matches!(event.key(), Key::ArrowLeft | Key::ArrowRight) && plain {
                    event.prevent_default();
                    state.step_event(event.key() == Key::ArrowRight);
                } else if event.key() == Key::ArrowDown && plain {
                    // Down takes tiles on the board back first, and with
                    // none there, goes to the plays.
                    event.prevent_default();
                    event.stop_propagation();
                    if !state.recall_tiles() {
                        to_first_play(state);
                    }
                }
            },
            // Two buttons either side of the rack (Shuffle and Return
            // tiles, then Type the rack and Random rack), with Start and
            // Back and Forward and End beyond them: four a side, so the
            // rack is the row's middle.
            div { class: "rack-side rack-left",
                button {
                    class: "icon-button",
                    title: crate::shortcuts::keys_in_text(tr!("Shuffle (Ctrl+J); Ctrl+K sorts")),
                    "aria-label": trc!("verb", "Shuffle"),
                    disabled: letters.len() < 2,
                    onclick: move |_| state.shuffle_rack(),
                    svg {
                        view_box: "0 0 24 24",
                        width: "22",
                        height: "22",
                        "aria-hidden": "true",
                        fill: "none",
                        stroke: "currentColor",
                        stroke_width: "2",
                        stroke_linecap: "round",
                        stroke_linejoin: "round",
                        path { d: "M16 3h5v5" }
                        path { d: "M4 20L21 3" }
                        path { d: "M21 16v5h-5" }
                        path { d: "M15 15l6 6" }
                        path { d: "M4 4l5 5" }
                    }
                }
                // Always there: with no tiles on the board, it puts the
                // rack in order.
                button {
                    class: "icon-button",
                    title: if placed { tr!("Return the tiles to the rack, and put it in order") } else { tr!("Put the rack in order") },
                    "aria-label": tr!("Return the tiles to the rack, and put it in order"),
                    disabled: !placed && letters.is_empty(),
                    onclick: move |_| {
                        if !state.draft.peek().is_empty() {
                            state.return_tiles();
                        }
                        state.sort_rack();
                    },
                    svg {
                        view_box: "0 0 24 24",
                        width: "22",
                        height: "22",
                        "aria-hidden": "true",
                        fill: "none",
                        stroke: "currentColor",
                        stroke_width: "2",
                        stroke_linecap: "round",
                        stroke_linejoin: "round",
                        path { d: "M12 3v12" }
                        path { d: "M7 10l5 5 5-5" }
                        path { d: "M4 17v3h16v-3" }
                    }
                }
            }
            if show_input {
                form {
                    class: "rack rack-typing",
                    onsubmit: move |event| {
                        event.prevent_default();
                        typing.set(false);
                        if state.can_act() && !state.engine_busy() {
                            state.generate();
                        }
                        // The box gives way to the tiles: the bar keeps the
                        // keys, so Down goes on to the plays.
                        document::eval(
                            "requestAnimationFrame(() => document.querySelector('.rack-bar')?.focus({preventScroll: true}));",
                        );
                    },
                    // A new box for each turn, so it starts with that turn's
                    // rack: a key counts only on a list's items, so the box
                    // is the one item of a list keyed by the turn.
                    for turn in std::iter::once(cursor) {
                        input {
                            // Not bound to the rack as it is typed, which would
                            // put back a rack a keystroke behind and lose the
                            // letters typed since.
                            key: "{turn}",
                            id: "rack-input",
                            class: "mono",
                            "aria-label": trc!("noun", "Rack"),
                            autocomplete: "off",
                            spellcheck: "false",
                            initial_value: "{rack}",
                            onmounted: move |element| async move {
                                // Opened to type in: the box takes the keys.
                                if *typing.peek() {
                                    let _ = element.data().set_focus(true).await;
                                }
                            },
                            onfocus: move |_| typing.set(true),
                            onblur: move |_| typing.set(false),
                            // Left and Right move the caret through the letters
                            // typed, kept from the rack bar, where they go to
                            // the event before and the next. Down goes to the
                            // first play of the Engine tab shown, as from its
                            // title.
                            onkeydown: move |event| {
                                let modifiers = event.modifiers();
                                if event.key() == Key::Escape {
                                    typing.set(false);
                                } else if matches!(event.key(), Key::ArrowLeft | Key::ArrowRight) {
                                    event.stop_propagation();
                                } else if event.key() == Key::ArrowDown
                                    && !modifiers.shift()
                                    && !modifiers.ctrl()
                                    && !modifiers.alt()
                                    && !modifiers.meta()
                                {
                                    event.prevent_default();
                                    event.stop_propagation();
                                    to_first_play(state);
                                }
                            },
                            // Only the distribution's letters and the blank (? or
                            // .), and seven tiles: what else is typed goes, from
                            // the box too.
                            oninput: move |event| {
                                let typed = event.value();
                                let allowed = crate::entry::rack_characters(
                                    &typed,
                                    state.distribution.peek().as_ref(),
                                );
                                let distribution = state.distribution.peek().clone();
                                // The distribution's letters, upper case: those of
                                // several characters are a tile each, typed bare.
                                let letters: Vec<String> = distribution
                                    .iter()
                                    .flat_map(|distribution| &distribution.letters)
                                    .map(|entry| magpie_client::types::display_letter(&entry.letter).to_uppercase())
                                    .collect();
                                let (text, cut) = crate::entry::limit_rack(&allowed, &letters);
                                // Tiles the unseen tiles have run out of aren't taken.
                                let unseen = state.position().zip(distribution).map(|(position, distribution)| {
                                    (distribution.unseen(&position, &[]), distribution.tile_keys())
                                });
                                let (text, gone) = match unseen {
                                    Some((pool, keys)) => crate::entry::limit_to_unseen(&text, &pool, &letters, &keys),
                                    None => (text, None),
                                };
                                state.edit_rack(&text);
                                if let Some(gone) = gone {
                                    state.note(gone);
                                }
                                if text != typed {
                                    document::eval(
                                        &format!(
                                            "const box = document.getElementById('rack-input'); if (box) {{ box.value = {}; }}",
                                            serde_json::to_string(&text).unwrap_or_default(),
                                        ),
                                    );
                                }
                                if cut {
                                    state.note(tr!(
                                        "A rack cannot hold more than {tiles} tiles.",
                                        tiles = crate::entry::RACK_TILES
                                    ));
                                }
                            },
                        }
                    }
                }
            } else {
                span { class: "visually-hidden", "aria-live": "polite", "{picked_aloud}" }
                div {
                    class: "rack",
                    role: "group",
                    "aria-label": tr!("Rack tiles"),
                    title: if dealt { "" } else { tr!("Double-click to type the rack") },
                    ondoubleclick: move |_| {
                        if !dealt {
                            typing.set(true);
                        }
                    },
                    for (index, letter) in letters.iter().enumerate() {
                        {
                            let blank = letter == "?";
                            let value = distribution
                                .as_ref()
                                .filter(|_| !blank)
                                .map(|distribution| distribution.tile_score(letter, false).to_string())
                                .unwrap_or_default();
                            let pick_order = picks.iter().position(|pick| pick.index == index);
                            let is_held = pick_order.is_some();
                            // With two or more picked, each shows its turn
                            // to go down.
                            let order_mark = pick_order.filter(|_| picks.len() > 1).map(|at| at + 1);
                            let mut class = String::from("rack-tile");
                            if blank {
                                class.push_str(" blank");
                            }
                            if is_held {
                                class.push_str(" held");
                            }
                            let tapped = letter.clone();
                            rsx! {
                                button {
                                    key: "{index}",
                                    r#type: "button",
                                    class: "{class}",
                                    "aria-pressed": is_held,
                                    "data-rack-index": "{index}",
                                    title: "{pick_title}",
                                    onclick: move |_| state.tap_rack_tile(index, tapped.clone()),
                                    // Ctrl+Left and Ctrl+Right move the tile (⌘ on
                                    // a Mac, where Control+arrows switch Spaces);
                                    // Alt, the keys before, still do.
                                    // A letter picks a tile of it (all picked, it lets
                                    // go of them), Backspace lets go
                                    // of the tile picked last and Escape of all of
                                    // them; Space picks or lets go of this one, and
                                    // Enter exchanges the tiles picked (with none
                                    // picked, it picks this one, as a click).
                                    onkeydown: move |event| {
                                        let modifiers = event.modifiers();
                                        let moving = modifiers.ctrl() || modifiers.meta() || modifiers.alt();
                                        let used = match event.key() {
                                            Key::Character(text) if !moving => state.pick_rack_key(&text),
                                            Key::Backspace if !moving => state.pick_rack_key("Backspace"),
                                            Key::Escape => state.let_go_of_tiles(),
                                            Key::Enter if !moving => state.exchange_held(),
                                            _ => false,
                                        };
                                        if used {
                                            event.prevent_default();
                                            event.stop_propagation();
                                            return;
                                        }
                                        let step = match event.key() {
                                            Key::ArrowLeft if moving => index.checked_sub(1),
                                            Key::ArrowRight if moving => Some(index + 2),
                                            _ => return,
                                        };
                                        event.prevent_default();
                                        if let Some(to) = step.and_then(|slot| state.move_rack_tile(index, slot)) {
                                            focus_rack_tile(to);
                                        }
                                    },
                                    // Named in words; the tile's face is hidden.
                                    span { class: "visually-hidden",
                                        if blank {
                                            {trc!("tile", "Blank")}
                                        } else {
                                            // i18n: a rack tile, said aloud: its letter and its value.
                                            {trn!("{letter}, {n} point", "{letter}, {n} points", value.parse::<u64>().unwrap_or(0), letter)}
                                        }
                                    }
                                    // A blank tile shows blank, as it is.
                                    span { class: "letter", "aria-hidden": "true",
                                        if !blank {
                                            "{letter}"
                                        }
                                    }
                                    span { class: "value", "aria-hidden": "true", "{value}" }
                                    if let Some(order) = order_mark {
                                        // i18n: {order} is the tile's place in the order picked: 1, 2, 3.
                                        span { class: "pick-order", title: tr!("Picked {order}: the tile number {order} goes down where you tap", order), "{order}" }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            div { class: "rack-side rack-right",
                if !picks.is_empty() {
                    // Tiles picked: Exchange takes Type the rack's place,
                    // so the row keeps its shape.
                    button {
                        class: "icon-button exchange",
                        title: "{exchange_title}",
                        // i18n: {tiles} are the tiles picked, as AEI.
                        "aria-label": tr!("Exchange {tiles}", tiles = exchange_text),
                        "aria-disabled": bag_refuses,
                        disabled: !can_exchange,
                        onclick: move |_| {
                            state.exchange_held();
                        },
                        svg {
                            view_box: "0 0 24 24",
                            width: "20",
                            height: "20",
                            "aria-hidden": "true",
                            fill: "none",
                            stroke: "currentColor",
                            stroke_width: "2",
                            stroke_linecap: "round",
                            stroke_linejoin: "round",
                            path { d: "M7 4 3 8l4 4" }
                            path { d: "M3 8h14" }
                            path { d: "m17 20 4-4-4-4" }
                            path { d: "M21 16H7" }
                        }
                        span { class: "exchange-count", "aria-hidden": "true", "{picks.len()}" }
                    }
                } else {
                button {
                    class: "icon-button",
                    title: if dealt { tr!("In a game against MAGPIE the rack is the one dealt").to_string() } else { type_title },
                    "aria-label": tr!("Type the rack"),
                    "aria-pressed": show_input,
                    disabled: ended || dealt,
                    // Closes the box being typed in, or opens it with the
                    // keyboard in it: the box an empty rack already shows
                    // takes the keyboard too.
                    onclick: move |_| {
                        if *typing.read() {
                            typing.set(false);
                        } else {
                            state.type_rack();
                        }
                    },
                    svg {
                        view_box: "0 0 24 24",
                        width: "20",
                        height: "20",
                        "aria-hidden": "true",
                        fill: "none",
                        stroke: "currentColor",
                        stroke_width: "2",
                        stroke_linecap: "round",
                        stroke_linejoin: "round",
                        path { d: "M4 20h4L19 9l-4-4L4 16v4z" }
                        path { d: "M13.5 6.5l4 4" }
                    }
                }
                }
                button {
                    class: "icon-button",
                    title: "{draw_title}",
                    "aria-label": tr!("Draw a random rack"),
                    disabled: !state.can_draw_rack(),
                    onclick: move |_| state.draw_random_rack(),
                    svg {
                        view_box: "0 0 24 24",
                        width: "22",
                        height: "22",
                        "aria-hidden": "true",
                        fill: "none",
                        stroke: "currentColor",
                        stroke_width: "2",
                        stroke_linecap: "round",
                        stroke_linejoin: "round",
                        rect {
                            x: "3.5",
                            y: "3.5",
                            width: "17",
                            height: "17",
                            rx: "3.5",
                        }
                        circle {
                            cx: "8.5",
                            cy: "8.5",
                            r: "1.2",
                            fill: "currentColor",
                        }
                        circle {
                            cx: "12",
                            cy: "12",
                            r: "1.2",
                            fill: "currentColor",
                        }
                        circle {
                            cx: "15.5",
                            cy: "15.5",
                            r: "1.2",
                            fill: "currentColor",
                        }
                    }
                }
            }
        }
    }
}

/// The move typed, and Add Move: at the foot of the Moves tab.
/// For a lexicon with letters an English keyboard has no key for (D48):
/// the keys that type its tiles of several letters (Catalan's Y for NY),
/// and a picker that puts any of its letters on the typing square.
#[component]
pub fn LetterHelp() -> Element {
    let state = use_context::<AppState>();
    let distribution = state.distribution.read().clone();
    let Some(distribution) = distribution.filter(|distribution| distribution.has_unusual_letters())
    else {
        return rsx! {};
    };
    let keys = distribution.tile_keys_note();
    rsx! {
        div { class: "letter-help",
            if let Some(keys) = keys {
                // i18n: {keys} says which keys type which tiles, as "Y for NY".
                span { {tr!("When you type tiles: {keys}.", keys)} }
            }
            button {
                class: "link",
                r#type: "button",
                title: tr!("Put a letter your keyboard has no key for on the board, where you're typing"),
                onclick: move |_| state.pick_letter(),
                {tr!("Pick a letter…")}
            }
        }
    }
}

#[component]
pub fn MoveBox() -> Element {
    let state = use_context::<AppState>();
    let mut move_text = state.move_text;
    let ended = game_over_here(&state);
    let typed = !move_text.read().trim().is_empty();
    // The example in the notation moves are typed in.
    let example = state.notation().move_text("8D RETAINS");
    rsx! {
        form {
            class: "entry-row",
            // Enter, or Add Move, puts the move in the move list; Ctrl+Enter
            // commits it (assets/shortcuts.js).
            onsubmit: move |event| {
                event.prevent_default();
                state.add_typed_move();
            },
            input {
                id: "move",
                class: "mono",
                // i18n: the box a move is typed in.
                "aria-label": trc!("noun", "Move"),
                autocomplete: "off",
                spellcheck: "false",
                // i18n: {example} is a play as typed, as "8D RETAINS"; ex ABC, -ABC and pass are typed as they are: keep them as written.
                title: crate::shortcuts::keys_in_text(&tr!("Position and word ({example}), exchange and tiles (ex ABC, or -ABC), or pass. Enter adds it to the list; Ctrl+Enter commits it.", example)),
                value: "{move_text}",
                disabled: ended,
                oninput: move |event| {
                    // Typing the move replaces one put on the board.
                    state.clear_draft();
                    move_text.set(event.value());
                },
            }
            button {
                class: "primary commit",
                r#type: "submit",
                disabled: ended || !typed || state.engine_busy(),
                title: crate::shortcuts::keys_in_text(tr!("Add this move to the list (Enter); Ctrl+Enter commits it")),
                {tr!("Add Move")}
            }
        }
    }
}
