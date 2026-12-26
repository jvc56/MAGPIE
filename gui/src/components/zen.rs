//! Zen mode: the board, the rack and the scores alone, without the menus,
//! the analysis and the other panels, for playing or going through a game
//! with nothing else in sight. Settings ▸ Appearance ▸ Zen mode says what
//! else it keeps; Ctrl+Shift+Z (or Leave zen) brings everything back as it was.

use crate::components::{
    board::Board,
    rack::RackPanel,
    side::{ScoresPanel, UnseenStrip},
};
use crate::state::AppState;
use dioxus::prelude::*;

impl AppState {
    /// Turns zen mode on or off. Leaving it, the panels are fitted to the
    /// window again (assets/dock.js refits on a resize); entering it, the
    /// board takes the keys, to type a move on.
    pub fn set_zen(self, on: bool) {
        let mut settings = self.settings;
        if settings.peek().zen == on {
            return;
        }
        settings.write().zen = on;
        if on {
            document::eval(
                "requestAnimationFrame(() => document.querySelector('.zen-view .board-frame')?.focus());",
            );
        } else {
            document::eval(
                "requestAnimationFrame(() => requestAnimationFrame(() => window.dispatchEvent(new Event('resize'))));",
            );
        }
    }
}

/// What zen mode shows in place of the window's menus and panels.
#[component]
pub fn ZenView() -> Element {
    let state = use_context::<AppState>();
    let settings = state.settings.read().clone();
    let key = settings
        .shortcut_key("zen")
        .map(|key| crate::shortcuts::display_key(&key));
    let bag = settings.zen_bag.then(|| state.bag_size()).flatten();
    let mut classes = vec!["zen-view"];
    if !settings.zen_coordinates {
        classes.push("zen-no-coords");
    }
    if !settings.zen_clocks {
        classes.push("zen-no-clocks");
    }
    let class = classes.join(" ");
    let leave_label = match &key {
        // i18n: {key} is the shortcut, as Ctrl+Shift+Z.
        Some(key) => tr!("Leave zen mode ({key})", key),
        None => tr!("Leave zen mode").to_string(),
    };
    rsx! {
        main { class: "{class}", "aria-label": tr!("Zen mode"),
            button {
                class: "zen-leave",
                r#type: "button",
                // i18n: {leave} is "Leave zen mode", with its key.
                title: tr!("{leave}: the menus and panels again", leave = leave_label),
                "aria-label": "{leave_label}",
                onclick: move |_| state.set_zen(false),
                svg {
                    width: "16",
                    height: "16",
                    view_box: "0 0 24 24",
                    fill: "none",
                    stroke: "currentColor",
                    stroke_width: "2",
                    stroke_linecap: "round",
                    stroke_linejoin: "round",
                    "aria-hidden": "true",
                    path { d: "M8 3H5a2 2 0 0 0-2 2v3M21 8V5a2 2 0 0 0-2-2h-3M3 16v3a2 2 0 0 0 2 2h3M16 21h3a2 2 0 0 0 2-2v-3" }
                }
                // i18n: a small button in zen mode's corner.
                {tr!("Leave zen")}
                if let Some(key) = key {
                    kbd { class: "zen-key", "{key}" }
                }
            }
            div { class: "zen-column",
                if settings.zen_scores {
                    div { class: "zen-scores", ScoresPanel {} }
                }
                div { class: "board-area zen-board", Board {} }
                div { class: "zen-rack", RackPanel {} }
                super::rack::LetterHelp {}
                if let Some(bag) = bag {
                    p { class: "zen-bag",
                        {trn!("{n} tile in the bag", "{n} tiles in the bag", bag)}
                    }
                }
                if settings.zen_unseen {
                    div { class: "zen-unseen", UnseenStrip {} }
                }
            }
        }
    }
}
