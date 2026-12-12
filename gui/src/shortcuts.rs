//! Keyboard shortcuts, Quackle's where it has one (quacker.cpp): the keys
//! assets/shortcuts.js reports, what each does, and the list Help ▸
//! Keyboard shortcuts shows.

use crate::state::{AppState, Dialog};
use dioxus::prelude::*;

/// The keys, what they do, and the action assets/shortcuts.js reports.
pub const SHORTCUTS: [(&str, &str); 21] = [
    ("Ctrl+N", "New game"),
    ("Ctrl+O", "Open a GCG"),
    ("Ctrl+S", "Save the game as a GCG file"),
    ("Ctrl+G", "Generate the moves"),
    (
        "Enter",
        "In the move box or on the board: put the move in the Moves list, if it is not there, and select it; on a play in the Moves or Sim list: commit it",
    ),
    (
        "Ctrl+Enter",
        "Commit the move typed, put on the board or selected (also Shift+Enter, Ctrl+I)",
    ),
    ("Ctrl+I", "Commit, as Ctrl+Enter"),
    (
        "Ctrl+T",
        "Commit the top choice, or the best play if there are none (as tcommit)",
    ),
    (
        "Ctrl+R",
        "Draw a random rack from the tiles not on the board",
    ),
    ("Ctrl+J", "Shuffle the rack"),
    ("Ctrl+K", "Sort the rack alphabetically, blanks last"),
    (
        "Alt+← / Alt+→",
        "On a rack tile: move it left or right (tiles can also be dragged within the rack)",
    ),
    ("Ctrl+P", "Pause or resume the analysis"),
    ("Ctrl+Home", "First position"),
    ("Ctrl+B", "Back to the previous position"),
    ("Ctrl+F", "Forward to the next position"),
    ("Ctrl+End", "Last position"),
    ("Ctrl+=", "Larger text in the History, Engine or Analysis tab shown"),
    ("Ctrl+−", "Smaller text in the tab shown"),
    ("Ctrl+0", "The tab's text back to its normal size"),
    ("Ctrl+Q", "Quit (desktop)"),
];

/// Starts listening for the shortcuts, for as long as the app runs.
pub fn run_shortcuts(state: AppState) {
    spawn(async move {
        let quit = !crate::platform::WEB;
        let mut channel = document::eval(&format!(
            "{}\ninstallShortcuts({{quit: {quit}}}, (action) => dioxus.send(action));\nawait new Promise(() => {{}});",
            include_str!("../assets/shortcuts.js"),
        ));
        while let Ok(action) = channel.recv::<String>().await {
            state.shortcut(&action);
        }
    });
}

impl AppState {
    /// Whether an engine search has the engine, so the actions that use it
    /// wait: a command's, MAGPIE's move, or Analyze game.
    pub fn engine_busy(&self) -> bool {
        *self.busy.read() || *self.thinking.read() || self.review.read().is_some()
    }

    /// Whether the game shown can take engine actions: there is one.
    pub fn can_act(&self) -> bool {
        self.record.read().is_some()
    }

    /// Moves to the turn `cursor` as the arrows do, unless a search has the
    /// engine.
    pub fn navigate(self, cursor: usize) {
        // Analyze game leaves the view free: it analyzes turns where they are.
        let busy = *self.busy.read() || *self.thinking.read();
        if busy {
            return;
        }
        self.visit(cursor);
    }

    /// Goes to the next event (`forward`) or the one before, as Forward
    /// and Back do.
    pub fn step_event(self, forward: bool) {
        let cursor = *self.cursor.read();
        if forward && cursor < self.last_turn() {
            self.navigate(cursor + 1);
        } else if !forward && cursor > 0 {
            self.navigate(cursor - 1);
        }
    }

    /// The number of the last turn, which the End arrow goes to.
    pub fn last_turn(&self) -> usize {
        self.record
            .read()
            .as_ref()
            .map_or(0, |record| record.event_count())
    }

    fn shortcut(mut self, action: &str) {
        let mut dialog = self.dialog;
        let cursor = *self.cursor.read();
        match action {
            "newGame" => dialog.set(Some(Dialog::NewGame)),
            "open" => dialog.set(Some(Dialog::OpenGcg)),
            "save" => self.save_gcg(),
            "textLarger" | "textSmaller" | "textNormal" => {
                let step = match action {
                    "textLarger" => 1,
                    "textSmaller" => -1,
                    _ => 0,
                };
                let tab = *self.tab.read();
                self.settings.write().step_text(tab, step);
            }
            "quit" => crate::platform::quit(),
            "generate" => {
                if self.can_act() && !self.engine_busy() {
                    self.generate();
                }
            }
            "commit" => {
                if self.can_act() && !self.engine_busy() {
                    self.commit();
                }
            }
            "commitTop" => self.commit_top(),
            "drawRack" => self.draw_random_rack(),
            "shuffle" => self.shuffle_rack(),
            "sort" => self.sort_rack(),
            "pause" => self.toggle_pause(),
            "first" => self.navigate(0),
            "back" => self.navigate(cursor.saturating_sub(1)),
            "forward" => {
                if cursor < self.last_turn() {
                    self.navigate(cursor + 1);
                }
            }
            "last" => self.navigate(self.last_turn()),
            _ => {}
        }
    }
}
