//! Keyboard shortcuts, Quackle's where it has one (quacker.cpp): the keys
//! assets/shortcuts.js reports, what each does, and the list Help ▸
//! Keyboard shortcuts shows.

use crate::game_analysis::PEG_MAX_SOLVE_BAG;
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
pub const BINDINGS: [Binding; 46] = [
    binding("newGame", "New game", "Ctrl+N"),
    binding("newGameTab", "New game in a new tab", "Ctrl+Shift+N"),
    binding("open", "Open a GCG", "Ctrl+O"),
    binding("openTab", "Open a GCG in a new tab", "Ctrl+Shift+O"),
    binding("closeTab", "Close the game tab shown", "Ctrl+W"),
    binding("nextTab", "The next game tab", "Ctrl+Tab"),
    binding("previousTab", "The game tab before", "Ctrl+Shift+Tab"),
    binding(
        "reopenSummary",
        "Reopen the Summary tab closed last",
        "Ctrl+Shift+T",
    ),
    binding("save", "Save the game, over the file saved to last", "Ctrl+S"),
    binding("saveAs", "Save the game as a new GCG file", "Ctrl+Shift+S"),
    binding("generate", "Generate the moves", "Ctrl+G"),
    // ⌘M minimizes the window on a Mac, so there Sim's keys are the
    // Control key's, as in Macondo.
    binding(
        "sim",
        "Sim the turn shown; while a sim runs, pause or resume it",
        if crate::platform::MAC {
            "Control+M"
        } else {
            "Ctrl+M"
        },
    ),
    binding(
        "simNew",
        "Restart the sim",
        if crate::platform::MAC {
            "Control+Shift+M"
        } else {
            "Ctrl+Shift+M"
        },
    ),
    // The endgame needs the bag empty and the PEG 1 to 4 tiles in it, so
    // one key runs whichever fits.
    binding(
        "endgame",
        "Solve the endgame or the pre-endgame if the bag allows; while an endgame or pre-endgame runs, pause or resume it",
        "Ctrl+E",
    ),
    binding(
        "endgameNew",
        "Restart the endgame or pre-endgame",
        "Ctrl+Shift+E",
    ),
    binding(
        "infer",
        "Infer what the last play kept; while an inference runs, pause or resume it",
        "Ctrl+L",
    ),
    binding(
        "inferNew",
        "Restart the inference",
        "Ctrl+Shift+L",
    ),
    binding(
        "commit",
        "Commit the move that was typed, put on the board, or selected (also Ctrl+Enter and Shift+Enter)",
        "Ctrl+I",
    ),
    binding(
        "commitTop",
        "Commit the top play from the sim, endgame, or pre-endgame results if available, otherwise, commit the top equity play",
        "Ctrl+T",
    ),
    binding(
        "bonusUp",
        "Add a challenge bonus to the play selected (in Moves, or shown in the history)",
        "Ctrl+Y",
    ),
    binding(
        "bonusDown",
        "Take a challenge bonus off the play selected",
        "Ctrl+Shift+Y",
    ),
    binding(
        "analyzeGame",
        "Analyze the current game",
        "Ctrl+Shift+A",
    ),
    binding("drawRack", "Draw a random rack from the tiles not on the board", "Ctrl+Shift+R"),
    binding("typeRack", "Type the rack", "Ctrl+R"),
    // ⌘H hides the app on a Mac.
    binding(
        "filter",
        "Filter the move list: Moves, Sim, the PEG or the endgame (Escape clears it)",
        if crate::platform::MAC {
            "Control+H"
        } else {
            "Ctrl+H"
        },
    ),
    binding(
        "exchange",
        "Exchange the rack tiles picked, putting the exchange in the Moves list; with none picked, go to the rack to pick them (Space, or their letters)",
        "Ctrl+X",
    ),
    binding("shuffle", "Shuffle the rack", "Ctrl+J"),
    binding("sort", "Sort the rack alphabetically, blanks last", "Ctrl+K"),
    binding("pause", "Pause or resume the analysis", "Ctrl+P"),
    binding("first", "Go to the first position (also Ctrl+Shift+B)", "Ctrl+Home"),
    binding("back", "Back to the previous position", "Ctrl+B"),
    binding("forward", "Forward to the next position", "Ctrl+F"),
    binding("last", "Go to the last position (also Ctrl+Shift+F)", "Ctrl+End"),
    binding("textLarger", "Larger text in the panel clicked last", "Ctrl+="),
    binding("textSmaller", "Smaller text in the panel clicked last", "Ctrl+-"),
    binding("textNormal", "The panel's text back to its normal size", "Ctrl+0"),
    binding("movesTab", "Show the Moves tab", "Ctrl+1"),
    binding("simTab", "Show the Sim tab", "Ctrl+2"),
    binding("inferTab", "Show the Infer tab", "Ctrl+3"),
    binding("threatsTab", "Show the Threats tab", "Ctrl+4"),
    binding("solveTab", "Show the Endgame or PEG tab", "Ctrl+5"),
    binding(
        "words",
        "Open Anagram Search: check a word, or list the words letters spell",
        "Ctrl+D",
    ),
    binding(
        "zen",
        "Zen mode: the board, the rack and the scores alone, or everything again",
        "Ctrl+Shift+Z",
    ),
    binding("settings", "Open Settings", "Ctrl+,"),
    binding("help", "List the keyboard shortcuts", "Ctrl+/"),
    binding("quit", "Quit (desktop)", "Ctrl+Q"),
];

/// The keys that can't be given others, and what they do.
pub const FIXED_KEYS: [(&str, &str); 7] = [
    (
        "Enter",
        "In the move box or on the board: put the move in the Moves list and select it; on a play in a list: commit it",
    ),
    ("Ctrl+Enter", "Commit, as Enter on a play does (also Shift+Enter)"),
    (
        "Ctrl+Shift+Enter",
        "In the load box: load the game in a new tab",
    ),
    ("Ctrl+Shift+B / Ctrl+Shift+F", "First and last position, as Ctrl+Home and Ctrl+End"),
    (
        "↑ / ↓",
        "In a list of plays (Moves, Sim, Endgame, PEG): the play above or below",
    ),
    (
        "Ctrl+← / Ctrl+→",
        "On a rack tile: move it left or right (tiles can also be dragged within the rack)",
    ),
    ("Escape", "Close the dialog or menu open, or stop typing on the board"),
];

/// A key as the settings write it ("Ctrl+Shift+S"), in the form
/// assets/shortcuts.js matches ("ctrl+shift+s"): Ctrl (or Cmd), Control,
/// Alt and Shift in that order, then the key, `+` as `=`. Control is the
/// Mac's Control key alone (Sim's, as ⌘M minimizes); elsewhere it is Ctrl. `None` for no key, or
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
    let mut control = false;
    let mut alt = false;
    let mut shift = false;
    for part in mods.split('+').filter(|part| !part.trim().is_empty()) {
        match part.trim().to_lowercase().as_str() {
            "control" if crate::platform::MAC => control = true,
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
    if !ctrl && !control && !alt && !function_key {
        return None;
    }
    let mut parts = Vec::new();
    if ctrl {
        parts.push("ctrl".to_string());
    }
    if control {
        parts.push("control".to_string());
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
            "control" => "Control".to_string(),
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

    /// `kind`'s shortcut: while its analysis runs in `tab`, pauses or
    /// resumes it, and shows the tab; otherwise runs it anew
    /// (`run_tab_shortcut`).
    fn tab_shortcut(self, tab: EngineTab, kind: AnalysisKind) {
        let running = *self.running_tab.peek() == Some(tab)
            && self.analysis.peek().is_some()
            && self.in_tab(tab, || {
                let sim = self.sim.peek();
                sim.running && (sim.kind == kind || tab == EngineTab::Solve)
            });
        if running {
            self.open_tab(tab);
            self.toggle_pause();
        } else {
            self.run_tab_shortcut(tab, kind);
        }
    }

    /// Runs `kind`'s analysis from its shortcut, in `tab`, anew (stopping
    /// one that runs), or says why it can't run at the turn shown.
    fn run_tab_shortcut(self, tab: EngineTab, kind: AnalysisKind) {
        if !self.can_start_any() {
            return;
        }
        let bag = self.bag_tiles();
        let why_not = match kind {
            _ if self.game_over_here() => Some("The game is over: there is nothing to analyze."),
            AnalysisKind::Endgame if bag != Some(0) => {
                Some("No endgame or pre-endgame here: the bag has more than 7 tiles.")
            }
            AnalysisKind::Peg
                if !bag.is_some_and(|tiles| (1..=PEG_MAX_SOLVE_BAG).contains(&tiles)) =>
            {
                Some("No pre-endgame here: it needs 1 to 7 tiles in the bag.")
            }
            _ if !self.can_start_tab(tab) => Some(match kind {
                AnalysisKind::Infer => {
                    "Nothing to infer here: no play before this turn kept tiles."
                }
                _ => "Cannot generate or add moves for an empty rack.",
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
            "reopenSummary" => self.reopen_summary(None),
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
            "analyzeGame" => {
                if self.can_act() && !self.engine_busy() {
                    self.select_tab(crate::state::Tab::History);
                    self.analyze_game();
                }
            }
            "generate" => {
                if self.can_act() && !self.engine_busy() {
                    self.generate();
                    self.open_tab(EngineTab::Moves);
                }
            }
            // In the endgame, with no Sim tab, the endgame.
            "sim" if !self.sim_tab_offered() => {
                self.tab_shortcut(EngineTab::Solve, AnalysisKind::Endgame)
            }
            "simNew" if !self.sim_tab_offered() => {
                self.run_tab_shortcut(EngineTab::Solve, AnalysisKind::Endgame)
            }
            "sim" => self.tab_shortcut(EngineTab::Sim, AnalysisKind::Sim),
            "simNew" => self.run_tab_shortcut(EngineTab::Sim, AnalysisKind::Sim),
            // The PEG with tiles in the bag, else the endgame, which says
            // why it can't run when the bag has more than seven.
            "endgame" | "endgameNew" => {
                let kind = if self
                    .bag_tiles()
                    .is_some_and(|tiles| (1..=PEG_MAX_SOLVE_BAG).contains(&tiles))
                {
                    AnalysisKind::Peg
                } else {
                    AnalysisKind::Endgame
                };
                if action == "endgame" {
                    self.tab_shortcut(EngineTab::Solve, kind);
                } else {
                    self.run_tab_shortcut(EngineTab::Solve, kind);
                }
            }
            "infer" => self.tab_shortcut(EngineTab::Infer, AnalysisKind::Infer),
            "inferNew" => self.run_tab_shortcut(EngineTab::Infer, AnalysisKind::Infer),
            "movesTab" => self.open_tab(EngineTab::Moves),
            "simTab" => self.open_tab(EngineTab::Sim),
            "inferTab" => self.open_tab(EngineTab::Infer),
            "threatsTab" => self.open_tab(EngineTab::Threats),
            "settings" => self.dialog.set(Some(Dialog::Settings(
                crate::state::SettingsSection::default(),
            ))),
            "help" => self.dialog.set(Some(Dialog::Shortcuts)),
            "zen" => {
                let zen = self.settings.read().zen;
                self.set_zen(!zen);
            }
            "words" => self.dialog.set(Some(Dialog::Words)),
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
            "bonusUp" => self.step_selected_bonus(true),
            "bonusDown" => self.step_selected_bonus(false),
            "drawRack" => self.draw_random_rack(),
            "typeRack" => self.type_rack(),
            "filter" => self.open_filter(),
            "exchange" => {
                // With none picked, the rack takes the keys, to pick them:
                // no message box, which would take them instead.
                if !self.exchange_held() && self.can_act() && !self.rack_shown().is_empty() {
                    crate::components::rack::focus_rack_tile(0);
                }
            }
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

#[cfg(test)]
mod tests {
    use super::{normalize_key, BINDINGS};

    #[test]
    fn the_default_keys_are_valid_and_distinct() {
        let mut seen = std::collections::BTreeMap::new();
        for binding in BINDINGS {
            let key = normalize_key(binding.default)
                .unwrap_or_else(|| panic!("{} has no valid key", binding.action));
            if let Some(other) = seen.insert(key.clone(), binding.action) {
                panic!("{key} is both {other}'s and {}'s", binding.action);
            }
            assert!(!key.contains("alt"), "{} still uses Alt", binding.action);
        }
        assert_eq!(normalize_key("Ctrl+,").as_deref(), Some("ctrl+,"));
        assert_eq!(normalize_key("Ctrl+/").as_deref(), Some("ctrl+/"));
    }
}
