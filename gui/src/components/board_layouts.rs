//! Board layouts…: the boards a game can be played on, down the left, and
//! the one being edited, painted a square at a time (board_layouts.rs).

use crate::board_layouts::{display_name, Brush, LayoutDraft, Symmetry};
use crate::state::AppState;
use dioxus::html::input_data::MouseButton;
use dioxus::prelude::*;
use magpie_client::types::{Bonus, LayoutInfo};

/// The brushes, in the palette's order, each with its key.
const BRUSHES: [(Brush, &str, &str); 9] = [
    (Brush::Square(Bonus::None), "0", "No bonus"),
    (Brush::Square(Bonus::DoubleLetter), "1", "Double letter"),
    (Brush::Square(Bonus::TripleLetter), "2", "Triple letter"),
    (
        Brush::Square(Bonus::QuadrupleLetter),
        "3",
        "Quadruple letter",
    ),
    (Brush::Square(Bonus::DoubleWord), "4", "Double word"),
    (Brush::Square(Bonus::TripleWord), "5", "Triple word"),
    (Brush::Square(Bonus::QuadrupleWord), "6", "Quadruple word"),
    (Brush::Square(Bonus::Brick), "7", "Brick"),
    (Brush::Start, "8", "Start square"),
];

/// Something that would lose what is on screen, asked about first.
#[derive(Clone, PartialEq)]
enum Asking {
    /// Opening another layout over changes not saved: the one to open, or a
    /// blank board.
    Open(Option<LayoutInfo>),
    Delete(String),
    /// Saving over another of the user's layouts.
    Replace(String),
}

#[component]
pub fn BoardLayoutsDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let mut draft_signal = state.layout_draft;
    let mut brush = use_signal(|| Brush::Square(Bonus::DoubleLetter));
    let mut symmetry = use_signal(Symmetry::default);
    let mut asking = use_signal(|| None::<Asking>);
    // Counts the layouts opened: the name box starts over with each.
    let mut opened = use_signal(|| 0_u32);
    // The square the arrow keys are on.
    let mut at = use_signal(|| None::<(usize, usize)>);
    let layouts = state.board_layouts.read().clone();
    // The layout of the game shown to start with, else the first.
    use_hook(move || {
        if draft_signal.peek().is_none() {
            let shown = state.board().name;
            let layouts = state.board_layouts.peek();
            let first = layouts
                .iter()
                .find(|info| info.layout.name == shown)
                .or(layouts.first());
            let draft = first.map_or_else(LayoutDraft::blank, LayoutDraft::open);
            draft_signal.set(Some(draft));
        }
    });
    let draft = draft_signal
        .read()
        .clone()
        .unwrap_or_else(LayoutDraft::blank);
    let layout = draft.layout.clone();
    let dim = layout.dim();
    let problem = draft.problem();
    let changed = draft.changed();
    let can_save = problem.is_none() && (changed || draft.saved_as.is_none());
    let letter_rows = state.settings.read().letter_rows;
    let label = move |index: usize, is_row: bool| {
        crate::appearance::board_label(index, is_row, letter_rows)
    };

    let mut open = move |info: Option<LayoutInfo>| {
        draft_signal.set(Some(
            info.as_ref()
                .map_or_else(LayoutDraft::blank, LayoutDraft::open),
        ));
        *opened.write() += 1;
        asking.set(None);
        at.set(None);
    };
    let mut ask_open = move |info: Option<LayoutInfo>| {
        if draft_signal
            .peek()
            .as_ref()
            .is_some_and(LayoutDraft::changed)
        {
            asking.set(Some(Asking::Open(info)));
        } else {
            open(info);
        }
    };
    let mut paint = move |row: usize, col: usize, starts: bool| {
        if let Some(draft) = draft_signal.write().as_mut() {
            if starts {
                draft.begin_stroke();
            }
            draft.paint(row, col, *brush.peek(), *symmetry.peek());
        }
    };
    let mut end_stroke = move || {
        if let Some(draft) = draft_signal.write().as_mut() {
            draft.end_stroke();
        }
    };
    let mut undo = move || {
        if let Some(draft) = draft_signal.write().as_mut() {
            draft.undo();
        }
    };
    let mut save = move || {
        let Some(draft) = draft_signal.peek().clone() else {
            return;
        };
        let name = draft.layout.name.clone();
        let replaces = draft.saved_as.as_deref() != Some(name.as_str())
            && state
                .board_layouts
                .peek()
                .iter()
                .any(|info| info.layout.name == name);
        if replaces && *asking.peek() != Some(Asking::Replace(name.clone())) {
            asking.set(Some(Asking::Replace(name)));
        } else {
            asking.set(None);
            state.save_board_layout();
        }
    };
    let saved_name = draft.saved_as.clone();
    // What New game on this layout starts on: a layout as it is saved.
    let playable = if changed {
        None
    } else if saved_name.is_none() {
        // A copy of MAGPIE's, unchanged, is MAGPIE's.
        (layout.squares_match(&magpie_client::types::BoardLayout::standard())).then(String::new)
    } else {
        saved_name.clone()
    };
    let save_label = match &saved_name {
        Some(name) if *name != layout.name => "Save as new",
        _ => "Save",
    };
    let square_label = move |row: usize, col: usize, bonus: Bonus, start: bool| {
        let what = if bonus == Bonus::None {
            "no bonus"
        } else {
            bonus.name()
        };
        format!(
            "{}{}: {what}{}",
            label(col, false),
            label(row, true),
            if start { ", start" } else { "" }
        )
    };
    rsx! {
        div { class: "layouts-head",
            h2 { "Board layouts" }
            button { r#type: "button", class: "quiet", "aria-label": "Close", onclick: move |_| dialog.set(None), "✕" }
        }
        div { class: "layouts-window",
            div { class: "layouts-list",
                div { class: "layouts-names", role: "list", "aria-label": "Layouts",
                    for info in layouts.iter().cloned() {
                        {
                            let name = info.layout.name.clone();
                            let open_now = if info.built_in {
                                saved_name.is_none() && playable.is_some()
                            } else {
                                saved_name.as_deref() == Some(name.as_str())
                            };
                            rsx! {
                                div { key: "{name}", role: "listitem",
                                    button {
                                        r#type: "button",
                                        class: if open_now { "layout-item chosen" } else { "layout-item" },
                                        "aria-current": open_now,
                                        title: if info.built_in { "The standard board: change it and save it under a name of your own" } else { "Open this layout to edit it" },
                                        onclick: move |_| {
                                            if !open_now || changed {
                                                ask_open(Some(info.clone()));
                                            }
                                        },
                                        span { "{display_name(&name)}" }
                                        if open_now && changed {
                                            span { class: "muted small", " edited" }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                // Not one of the layouts, so beside their list.
                button { r#type: "button", class: "layout-new", title: "Start from a board of plain squares", onclick: move |_| ask_open(None), "+ New blank board" }
            }
            div { class: "layouts-edit",
                div { class: "layout-tools",
                    div { class: "layout-brushes", role: "radiogroup", "aria-label": "Paint squares with",
                        for (each, key, name) in BRUSHES {
                            button {
                                key: "{key}",
                                r#type: "button",
                                role: "radio",
                                "aria-checked": *brush.read() == each,
                                class: if *brush.read() == each { "layout-brush chosen" } else { "layout-brush" },
                                title: "{name} ({key})",
                                onclick: move |_| brush.set(each),
                                {
                                    let (class, text) = match each {
                                        Brush::Square(bonus) => (bonus.class(), bonus.label()),
                                        Brush::Start => ("start", "★"),
                                    };
                                    rsx! { span { class: "square {class}", "aria-hidden": "true", "{text}" } }
                                }
                                span { "{name}" }
                            }
                        }
                    }
                    label { class: "layout-symmetry",
                        "Each click paints"
                        select {
                            onchange: move |event| {
                                let value = event.value();
                                if let Some((chosen, _, _)) = Symmetry::ALL.iter().find(|(_, key, _)| *key == value) {
                                    symmetry.set(*chosen);
                                }
                            },
                            for (each, key, name) in Symmetry::ALL {
                                option { value: key, selected: *symmetry.read() == each, "{name}" }
                            }
                        }
                    }
                    div { class: "layout-undo",
                        button { r#type: "button", disabled: !draft.can_undo(), title: "Take back the last stroke (Ctrl+Z)", onclick: move |_| undo(), "Undo" }
                        button {
                            r#type: "button",
                            title: "Make every square plain",
                            onclick: move |_| {
                                if let Some(draft) = draft_signal.write().as_mut() {
                                    draft.clear();
                                }
                            },
                            "Clear"
                        }
                    }
                }
                div {
                    class: "layout-board",
                    tabindex: "0",
                    role: "application",
                    "aria-label": "Board layout: click or drag to paint squares, or use the arrow keys and Space; 0 to 8 choose what to paint",
                    style: "--dim: {dim};",
                    onkeydown: move |event| {
                        let ctrl = event.modifiers().ctrl() || event.modifiers().meta();
                        let key = event.key();
                        if ctrl {
                            if matches!(&key, Key::Character(text) if text.eq_ignore_ascii_case("z")) {
                                event.prevent_default();
                                event.stop_propagation();
                                undo();
                            }
                            return;
                        }
                        let (row, col) = at.peek().unwrap_or((dim / 2, dim / 2));
                        let far = dim - 1;
                        match key {
                            Key::ArrowUp => at.set(Some((row.saturating_sub(1), col))),
                            Key::ArrowDown => at.set(Some(((row + 1).min(far), col))),
                            Key::ArrowLeft => at.set(Some((row, col.saturating_sub(1)))),
                            Key::ArrowRight => at.set(Some((row, (col + 1).min(far)))),
                            Key::Enter => {
                                paint(row, col, true);
                                end_stroke();
                            }
                            Key::Character(text) if text == " " => {
                                paint(row, col, true);
                                end_stroke();
                            }
                            Key::Character(text) => {
                                let Some((chosen, _, _)) = BRUSHES.iter().find(|(_, key, _)| *key == text) else {
                                    return;
                                };
                                brush.set(*chosen);
                            }
                            _ => return,
                        }
                        event.prevent_default();
                    },
                    onpointerup: move |_| end_stroke(),
                    onpointerleave: move |_| end_stroke(),
                    div { class: "coord" }
                    for col in 0..dim {
                        div { key: "c{col}", class: "coord col-label", "aria-hidden": "true", {label(col, false)} }
                    }
                    for row in 0..dim {
                        div { key: "r{row}", class: "coord row-label", "aria-hidden": "true", {label(row, true)} }
                        for col in 0..dim {
                            {
                                let bonus = layout.bonus(row, col);
                                let start = layout.start == (row, col);
                                let here = *at.read() == Some((row, col));
                                let text = if start { "★" } else { bonus.label() };
                                rsx! {
                                    div {
                                        key: "{row}-{col}",
                                        class: format!(
                                            "square {}{}{}",
                                            bonus.class(),
                                            if start { " start" } else { "" },
                                            if here { " here" } else { "" }
                                        ),
                                        "data-row": "{row}",
                                        "data-col": "{col}",
                                        title: square_label(row, col, bonus, start),
                                        onpointerdown: move |event| {
                                            if event.trigger_button() == Some(MouseButton::Primary) {
                                                at.set(None);
                                                paint(row, col, true);
                                            }
                                        },
                                        onpointerenter: move |event| {
                                            if event.held_buttons().contains(MouseButton::Primary) {
                                                // Dragged onto the board with the button down
                                                // already, it starts a stroke here.
                                                let in_stroke = draft_signal
                                                    .peek()
                                                    .as_ref()
                                                    .is_some_and(LayoutDraft::in_stroke);
                                                paint(row, col, !in_stroke);
                                            }
                                        },
                                        "{text}"
                                    }
                                }
                            }
                        }
                    }
                }
                // What the arrow keys are on, for a screen reader.
                p { class: "visually-hidden", role: "status",
                    if let Some((row, col)) = *at.read() {
                        {square_label(row, col, layout.bonus(row, col), layout.start == (row, col))}
                    }
                }
                form {
                    class: "layout-save",
                    onsubmit: move |event| {
                        event.prevent_default();
                        save();
                    },
                    label {
                        "Name"
                        input {
                            // Its own as it is typed in: drawing the board
                            // between keys would lose some.
                            key: "{opened}",
                            initial_value: "{layout.name}",
                            maxlength: "40",
                            placeholder: "my-board",
                            spellcheck: false,
                            oninput: move |event| {
                                asking.set(None);
                                if let Some(draft) = draft_signal.write().as_mut() {
                                    draft.layout.name = event.value();
                                }
                            },
                        }
                    }
                    button {
                        class: "primary",
                        r#type: "submit",
                        disabled: !can_save,
                        "{save_label}"
                    }
                    if let Some(name) = saved_name.clone() {
                        button {
                            r#type: "button",
                            title: "Delete the layout {name}",
                            onclick: move |_| asking.set(Some(Asking::Delete(name.clone()))),
                            "Delete…"
                        }
                    }
                    button {
                        r#type: "button",
                        disabled: playable.is_none(),
                        title: if playable.is_some() { "Start a new game on this board" } else { "Save the layout to play on it" },
                        onclick: move |_| {
                            if let Some(name) = playable.clone() {
                                state.new_game_on_layout(&name);
                            }
                        },
                        "New game on it…"
                    }
                }
                if let Some(question) = asking.read().clone() {
                    {
                        let (text, action) = match &question {
                            Asking::Open(_) => ("This layout has changes that aren't saved.".to_string(), "Discard them"),
                            Asking::Delete(name) => (format!("Delete {name}? Saved games on it won't open without it."), "Delete"),
                            Asking::Replace(name) => (format!("You already have a layout named {name}."), "Replace it"),
                        };
                        rsx! {
                            div { class: "layout-ask", role: "alert",
                                span { class: "notice", "{text}" }
                                button { r#type: "button", onclick: move |_| asking.set(None), "Cancel" }
                                button {
                                    r#type: "button",
                                    class: "danger",
                                    onclick: move |_| match question.clone() {
                                        Asking::Open(info) => open(info),
                                        Asking::Delete(name) => {
                                            asking.set(None);
                                            *opened.write() += 1;
                                            state.delete_board_layout(name);
                                        }
                                        Asking::Replace(_) => save(),
                                    },
                                    "{action}"
                                }
                            }
                        }
                    }
                } else {
                    // There always, so the board stays where it is as it is
                    // painted.
                    p { class: "layout-message small muted", role: "status",
                        if let Some(problem) = problem.filter(|_| changed) {
                            "{problem}"
                        } else if draft.just_saved() {
                            "Saved {layout.name}."
                        } else {
                            {saved_name.as_ref().map_or_else(String::new, |name| match state.layout_in_use(name) {
                                (_, true) => format!("You are playing MAGPIE on {name}: save changes to it under another name."),
                                (true, false) => format!("A game open in a tab is on {name}: saved changes show on its board, and its next move is scored by them."),
                                _ => String::new(),
                            })}
                        }
                    }
                }
            }
        }
    }
}
