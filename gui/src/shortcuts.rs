//! Keyboard shortcuts, Quackle's where it has one (quacker.cpp): the keys
//! assets/shortcuts.js reports, what each does, and the list Help ▸
//! Keyboard shortcuts shows.

use crate::state::{AnalysisKind, AppState, Dialog};
use crate::tabs::EngineTab;
use dioxus::prelude::*;

/// A shortcut that can be given another key (Settings ▸ Shortcuts): the
/// action assets/shortcuts.js reports, what it does, and its key at first.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Binding {
    pub action: &'static str,
    pub about: &'static str,
    pub default: &'static str,
}

const fn binding(action: &'static str, about: &'static str, default: &'static str) -> Binding {
    Binding {
        action,
        about,
        default,
    }
}

/// The shortcuts that can be given other keys, in the order Help ▸
/// Keyboard shortcuts and Settings list them.
pub const BINDINGS: [Binding; 31] = [
    binding("newGame", "New game", "Ctrl+N"),
    binding("newGameTab", "New game in a new tab", "Ctrl+Shift+N"),
    binding("open", "Open a GCG", "Ctrl+O"),
    binding("openTab", "Open a GCG in a new tab", "Ctrl+Shift+O"),
    binding("closeTab", "Close the game tab shown", "Ctrl+W"),
    binding("nextTab", "The next game tab", "Ctrl+Tab"),
    binding("previousTab", "The game tab before", "Ctrl+Shift+Tab"),
    binding("save", "Save the game, over the file saved to last", "Ctrl+S"),
    binding("saveAs", "Save the game as a new GCG file", "Ctrl+Shift+S"),
    binding("generate", "Generate the moves", "Ctrl+G"),
    binding("sim", "Sim the turn shown", "Alt+S"),
    binding("endgame", "Solve the endgame (the bag empty)", "Alt+E"),
    binding("peg", "Solve the pre-endgame (1 to 4 tiles in the bag)", "Alt+P"),
    binding("infer", "Infer what the last play kept", "Alt+I"),
    binding(
        "commit",
        "Commit the move typed, put on the board or selected (also Ctrl+Enter and Shift+Enter)",
        "Ctrl+I",
    ),
    binding(
        "commitTop",
        "Commit the top play: the endgame or PEG solve's, else the sim's, else the move list's, else the best play generated (as tcommit)",
        "Ctrl+T",
    ),
    binding("drawRack", "Draw a random rack from the tiles not on the board", "Ctrl+R"),
    binding("shuffle", "Shuffle the rack", "Ctrl+J"),
    binding("sort", "Sort the rack alphabetically, blanks last", "Ctrl+K"),
    binding("pause", "Pause or resume the analysis", "Ctrl+P"),
    binding("first", "First position", "Ctrl+Home"),
    binding("back", "Back to the previous position", "Ctrl+B"),
    binding("forward", "Forward to the next position", "Ctrl+F"),
    binding("last", "Last position", "Ctrl+End"),
    binding("textLarger", "Larger text in the panel clicked last", "Ctrl+="),
    binding("textSmaller", "Smaller text in the panel clicked last", "Ctrl+-"),
    binding("textNormal", "The panel's text back to its normal size", "Ctrl+0"),
    binding("movesTab", "Show the Moves tab", "Alt+1"),
    binding("simTab", "Show the Sim tab", "Alt+2"),
    binding("solveTab", "Show the Endgame or PEG tab", "Alt+3"),
    binding("quit", "Quit (desktop)", "Ctrl+Q"),
];

/// The keys that can't be given others, and what they do.
pub const FIXED_KEYS: [(&str, &str); 5] = [
    (
        "Enter",
        "In the move box or on the board: put the move in the Moves list, if it is not there, and select it; on a play in a list: commit it",
    ),
    ("Ctrl+Enter", "Commit, as Enter on a play does (also Shift+Enter)"),
    (
        "↑ / ↓",
        "In a list of plays (Moves, Sim, Endgame, PEG): the play above or below; from the tab, the first",
    ),
    (
        "Alt+← / Alt+→",
        "On a rack tile: move it left or right (tiles can also be dragged within the rack)",
    ),
    ("Escape", "Close the dialog or menu open, or stop typing on the board"),
];

/// A key as the settings write it ("Ctrl+Shift+S"), in the form
/// assets/shortcuts.js matches ("ctrl+shift+s"): Ctrl (or Cmd), Alt and
/// Shift in that order, then the key, `+` as `=`. `None` for no key, or
/// for one without Ctrl or Alt that isn't a function key, which would
/// take a letter from what is typed.
pub fn normalize_key(written: &str) -> Option<String> {
    let written = written.trim();
    if written.is_empty() {
        return None;
    }
    // "Ctrl++" is Ctrl and the plus key.
    let (mods, key) = match written.strip_suffix("++") {
        Some(mods) => (mods, "="),
        None => match written.rsplit_once('+') {
            Some((mods, key)) => (mods, key),
            None => ("", written),
        },
    };
    let mut ctrl = false;
    let mut alt = false;
    let mut shift = false;
    for part in mods.split('+').filter(|part| !part.trim().is_empty()) {
        match part.trim().to_lowercase().as_str() {
            "ctrl" | "cmd" | "control" | "meta" => ctrl = true,
            "alt" | "option" => alt = true,
            "shift" => shift = true,
            _ => return None,
        }
    }
    let mut key = key.trim().to_lowercase();
    if key == "+" {
        key = "=".into();
    }
    if key == "−" {
        key = "-".into();
    }
    if key.is_empty() {
        return None;
    }
    let function_key =
        key.len() >= 2 && key.starts_with('f') && key[1..].chars().all(|c| c.is_ascii_digit());
    if !ctrl && !alt && !function_key {
        return None;
    }
    let mut parts = Vec::new();
    if ctrl {
        parts.push("ctrl".to_string());
    }
    if alt {
        parts.push("alt".to_string());
    }
    if shift && key != "=" {
        parts.push("shift".to_string());
    }
    parts.push(key);
    Some(parts.join("+"))
}

/// A key in the form `normalize_key` gives, as people write it: "Ctrl+N".
pub fn display_key(normalized: &str) -> String {
    normalized
        .split('+')
        .map(|part| match part {
            "ctrl" => "Ctrl".to_string(),
            "alt" => "Alt".to_string(),
            "shift" => "Shift".to_string(),
            "home" => "Home".to_string(),
            "end" => "End".to_string(),
            "-" => "−".to_string(),
            other => {
                let mut chars = other.chars();
                match chars.next() {
                    Some(first) => first.to_uppercase().chain(chars).collect(),
                    None => String::new(),
                }
            }
        })
        .collect::<Vec<_>>()
        .join("+")
}

impl crate::state::Settings {
    /// The key `action` has: the one chosen, else its default; `None`
    /// when it has none.
    pub fn shortcut_key(&self, action: &str) -> Option<String> {
        let written = match self.shortcuts.get(action) {
            Some(chosen) => chosen.clone(),
            None => BINDINGS
                .iter()
                .find(|binding| binding.action == action)
                .map(|binding| binding.default.to_string())?,
        };
        normalize_key(&written)
    }

    /// Each key with its action, as assets/shortcuts.js takes them. Quit
    /// only on the desktop.
    pub fn keymap(&self) -> std::collections::BTreeMap<String, String> {
        BINDINGS
            .iter()
            .filter(|binding| binding.action != "quit" || !crate::platform::WEB)
            .filter_map(|binding| {
                self.shortcut_key(binding.action)
                    .map(|key| (key, binding.action.to_string()))
            })
            .collect()
    }

    /// The other actions that have the key `action` has.
    pub fn shortcut_clashes(&self, action: &str) -> Vec<&'static str> {
        let Some(key) = self.shortcut_key(action) else {
            return Vec::new();
        };
        BINDINGS
            .iter()
            .filter(|binding| binding.action != action)
            .filter(|binding| self.shortcut_key(binding.action).as_deref() == Some(key.as_str()))
            .map(|binding| binding.about)
            .collect()
    }
}

/// Starts listening for the shortcuts, for as long as the app runs.
pub fn run_shortcuts(state: AppState) {
    spawn(async move {
        let mut channel = document::eval(&format!(
            "{}\ninstallShortcuts((action) => dioxus.send(action));\nawait new Promise(() => {{}});",
            include_str!("../assets/shortcuts.js"),
        ));
        while let Ok(action) = channel.recv::<String>().await {
            state.shortcut(&action);
        }
    });
}

/// Gives assets/shortcuts.js the keys, again whenever they change.
pub fn send_keymap(keymap: &std::collections::BTreeMap<String, String>) {
    let json = serde_json::to_string(keymap).unwrap_or_else(|_| "{}".into());
    document::eval(&format!("window.magpieShortcutKeys = {json};"));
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

    /// Runs `kind`'s analysis from its shortcut, in `tab`, or says why it
    /// can't run at the turn shown.
    fn run_tab_shortcut(self, tab: EngineTab, kind: AnalysisKind) {
        if !self.can_start_any() {
            return;
        }
        let bag = self.bag_tiles();
        let why_not = match kind {
            _ if self.game_over_here() => Some("The game is over: there is nothing to analyze."),
            AnalysisKind::Endgame if bag != Some(0) => {
                Some("No endgame here: the bag isn't empty.")
            }
            AnalysisKind::Peg if !matches!(bag, Some(1..=4)) => {
                Some("No pre-endgame here: it needs 1 to 4 tiles in the bag.")
            }
            _ if !self.can_start_tab(tab) => Some(match kind {
                AnalysisKind::Infer => {
                    "Nothing to infer here: no play before this turn kept tiles."
                }
                _ => "Type the rack first.",
            }),
            _ => None,
        };
        if let Some(why_not) = why_not {
            self.note(why_not);
            return;
        }
        self.open_tab(tab);
        match kind {
            AnalysisKind::Sim => self.simulate(),
            AnalysisKind::Endgame => self.solve_endgame(),
            AnalysisKind::Peg => self.solve_pre_endgame(),
            AnalysisKind::Infer => self.infer(),
        }
    }

    fn shortcut(mut self, action: &str) {
        let cursor = *self.cursor.read();
        match action {
            "newGame" => self.open_game_dialog(Dialog::NewGame, false),
            "newGameTab" => self.open_game_dialog(Dialog::NewGame, true),
            "open" => self.open_game_dialog(Dialog::OpenGcg, false),
            "openTab" => self.open_game_dialog(Dialog::OpenGcg, true),
            "closeTab" => {
                let shown = self.game_tabs.peek().shown;
                self.close_tab(shown, false);
            }
            "nextTab" => self.step_game_tab(true),
            "previousTab" => self.step_game_tab(false),
            "save" => self.save_gcg(),
            "saveAs" => self.save_gcg_as(),
            "textLarger" | "textSmaller" | "textNormal" => {
                let step = match action {
                    "textLarger" => 1,
                    "textSmaller" => -1,
                    _ => 0,
                };
                let panel = *self.text_panel.peek();
                self.settings.write().step_panel_text(panel, step);
            }
            "quit" => crate::platform::quit(),
            "generate" => {
                if self.can_act() && !self.engine_busy() {
                    self.generate();
                }
            }
            "sim" => self.run_tab_shortcut(EngineTab::Sim, AnalysisKind::Sim),
            "endgame" => self.run_tab_shortcut(EngineTab::Solve, AnalysisKind::Endgame),
            "peg" => self.run_tab_shortcut(EngineTab::Solve, AnalysisKind::Peg),
            "infer" => self.run_tab_shortcut(EngineTab::Infer, AnalysisKind::Infer),
            "movesTab" => self.open_tab(EngineTab::Moves),
            "simTab" => self.open_tab(EngineTab::Sim),
            "solveTab" => {
                if self.solve_tab_offered() {
                    self.open_tab(EngineTab::Solve);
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
