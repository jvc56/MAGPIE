//! Keyboard shortcuts, Quackle's where it has one (quacker.cpp): the keys
//! assets/shortcuts.js reports, what each does, and the list Help ▸
//! Keyboard shortcuts shows.

use crate::game_analysis::PEG_MAX_SOLVE_BAG;
use crate::state::{AnalysisKind, AppState, Dialog};
use crate::tabs::EngineTab;
use dioxus::prelude::*;

/// A shortcut that can be given another key (Settings ▸ Shortcuts): the
/// action assets/shortcuts.js reports, what it does, and its key at first,
/// as Windows and Linux have it and, where it differs, as a Mac does.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Binding {
    pub action: &'static str,
    pub about: &'static str,
    pub default: &'static str,
    pub mac: Option<&'static str>,
    /// Its key on the web, where a browser keeps `default` for itself.
    pub web: Option<&'static str>,
}

const fn binding(action: &'static str, about: &'static str, default: &'static str) -> Binding {
    Binding {
        action,
        about,
        default,
        mac: None,
        web: None,
    }
}

/// A shortcut whose first key differs on a Mac (`mac`), where the system
/// has the ⌘ key `default` would be.
const fn mac_binding(
    action: &'static str,
    about: &'static str,
    default: &'static str,
    mac: &'static str,
) -> Binding {
    Binding {
        action,
        about,
        default,
        mac: Some(mac),
        web: None,
    }
}

/// A shortcut whose first key browsers keep for their own windows and tabs
/// (Ctrl+N, Ctrl+W), never giving it to the page: it is `web` in one.
const fn web_binding(
    action: &'static str,
    about: &'static str,
    default: &'static str,
    web: &'static str,
) -> Binding {
    Binding {
        action,
        about,
        default,
        mac: None,
        web: Some(web),
    }
}

impl Binding {
    /// The shortcut's first key on this platform.
    pub fn default_key(&self) -> &'static str {
        match (self.web, self.mac) {
            (Some(web), _) if crate::platform::WEB => web,
            (_, Some(mac)) if crate::platform::MAC => mac,
            _ => self.default,
        }
    }
}

/// The shortcuts that can be given other keys, in the order Help ▸
/// Keyboard shortcuts and Settings list them.
pub const BINDINGS: [Binding; 50] = [
    web_binding("newGame", n!("New game"), "Ctrl+N", "Alt+N"),
    web_binding("newGameTab", n!("New game in a new tab"), "Ctrl+Shift+N", "Alt+Shift+N"),
    binding("open", n!("Open a GCG"), "Ctrl+O"),
    binding("openTab", n!("Open a GCG in a new tab"), "Ctrl+Shift+O"),
    binding("findGames", n!("Find a cross-tables game"), "Ctrl+U"),
    web_binding("closeTab", n!("Close the game tab shown"), "Ctrl+W", "Alt+W"),
    web_binding("nextTab", n!("The next game tab"), "Ctrl+Tab", "Alt+K"),
    web_binding("previousTab", n!("The game tab before"), "Ctrl+Shift+Tab", "Alt+J"),
    web_binding(
        "reopenSummary",
        n!("Reopen the Summary tab closed last"),
        "Ctrl+Shift+T",
        "Alt+Shift+T",
    ),
    binding("save", n!("Save the game, over the file saved to last"), "Ctrl+S"),
    binding("saveAs", n!("Save the game as a new GCG file"), "Ctrl+Shift+S"),
    binding("generate", n!("Generate the moves"), "Ctrl+G"),
    // ⌘M minimizes the window on a Mac, so there Sim's keys are the
    // Control key's, as in Macondo.
    mac_binding(
        "sim",
        n!("Sim the turn shown; while a sim runs, pause or resume it"),
        "Ctrl+M",
        "Control+M",
    ),
    mac_binding(
        "simNew",
        n!("Restart the sim"),
        "Ctrl+Shift+M",
        "Control+Shift+M",
    ),
    // The endgame needs the bag empty and the PEG 1 to 4 tiles in it, so
    // one key runs whichever fits.
    binding(
        "endgame",
        n!("Solve the endgame or the pre-endgame if the bag allows; while an endgame or pre-endgame runs, pause or resume it"),
        "Ctrl+E",
    ),
    binding(
        "endgameNew",
        n!("Restart the endgame or pre-endgame"),
        "Ctrl+Shift+E",
    ),
    binding(
        "infer",
        n!("Infer what the last play kept; while an inference runs, pause or resume it"),
        "Ctrl+L",
    ),
    binding(
        "inferNew",
        n!("Restart the inference"),
        "Ctrl+Shift+L",
    ),
    binding(
        "commit",
        n!("Commit the move that was typed, put on the board, or selected (also Ctrl+Enter and Shift+Enter)"),
        "Ctrl+I",
    ),
    web_binding(
        "commitTop",
        n!("Commit the top play from the sim, endgame, or pre-endgame results if available, otherwise, commit the top equity play"),
        "Ctrl+T",
        "Alt+T",
    ),
    binding(
        "bonusUp",
        n!("Add a challenge bonus to the play selected (in a list, or shown in the history), or with none, to the last play made"),
        "Ctrl+Y",
    ),
    binding(
        "bonusDown",
        n!("Take a challenge bonus off the play selected, or with none, off the last play made"),
        "Ctrl+Shift+Y",
    ),
    binding(
        "undo",
        n!("Undo the last change: a tile put on the board, a move committed, a challenge bonus, a note, a rack, or a game replaced by another"),
        "Ctrl+Z",
    ),
    binding(
        "copyMove",
        n!("Copy the play selected, as 13C HAT"),
        "Ctrl+C",
    ),
    binding(
        "analyzeGame",
        n!("Analyze the current game"),
        "Ctrl+Shift+A",
    ),
    binding("drawRack", n!("Draw a random rack from the tiles not on the board"), "Ctrl+Shift+R"),
    binding("typeRack", n!("Type the rack"), "Ctrl+R"),
    binding("notes", n!("Write in the notes"), "Ctrl+;"),
    // ⌘H hides the app on a Mac.
    mac_binding(
        "filter",
        n!("Filter the move list: Moves, Sim, the PEG or the endgame (Escape clears it)"),
        "Ctrl+H",
        "Control+H",
    ),
    binding(
        "exchange",
        n!("Exchange the rack tiles picked, putting the exchange in the Moves list; with none picked, go to the rack to pick them (Space, or their letters)"),
        "Ctrl+X",
    ),
    binding("shuffle", n!("Shuffle the rack"), "Ctrl+J"),
    binding("sort", n!("Sort the rack alphabetically, blanks last"), "Ctrl+K"),
    binding("pause", n!("Pause or resume the analysis"), "Ctrl+P"),
    binding("first", n!("Go to the first position (also Ctrl+Shift+B)"), "Ctrl+Home"),
    binding("back", n!("Back to the previous position"), "Ctrl+B"),
    binding("forward", n!("Forward to the next position"), "Ctrl+F"),
    binding("last", n!("Go to the last position (also Ctrl+Shift+F)"), "Ctrl+End"),
    binding("textLarger", n!("Larger text in the panel clicked last"), "Ctrl+="),
    binding("textSmaller", n!("Smaller text in the panel clicked last"), "Ctrl+-"),
    binding("textNormal", n!("The panel's text back to its normal size"), "Ctrl+0"),
    binding("movesTab", n!("Show the Moves tab"), "Ctrl+1"),
    binding("simTab", n!("Show the Sim tab"), "Ctrl+2"),
    binding("inferTab", n!("Show the Infer tab"), "Ctrl+3"),
    binding("threatsTab", n!("Show the Threats tab"), "Ctrl+4"),
    binding("solveTab", n!("Show the Endgame or PEG tab"), "Ctrl+5"),
    binding(
        "words",
        n!("Open Anagram Search: check a word, or list the words letters spell"),
        "Ctrl+D",
    ),
    binding(
        "zen",
        n!("Zen mode: the board, the rack and the scores alone, or everything again"),
        "Ctrl+Shift+Z",
    ),
    binding("settings", n!("Open Settings"), "Ctrl+,"),
    binding("help", n!("List the keyboard shortcuts"), "Ctrl+/"),
    binding("quit", n!("Quit (desktop)"), "Ctrl+Q"),
];

/// The keys that can't be given others, and what they do.
pub const FIXED_KEYS: [(&str, &str); 7] = [
    (
        "Enter",
        n!("In the move box or on the board: put the move in the Moves list and select it; on a play in a list: commit it"),
    ),
    ("Ctrl+Enter", n!("Commit, as Enter on a play does, also from the notes (also Shift+Enter, except in the notes)")),
    (
        "Ctrl+Shift+Enter",
        n!("In the load box: load the game in a new tab"),
    ),
    ("Ctrl+Shift+B / Ctrl+Shift+F", n!("First and last position, as Ctrl+Home and Ctrl+End")),
    (
        "↑ / ↓",
        n!("In a list of plays (Moves, Sim, Endgame, PEG): the play above or below"),
    ),
    (
        "Ctrl+← / Ctrl+→",
        n!("On a rack tile: move it left or right (tiles can also be dragged within the rack)"),
    ),
    ("Escape", n!("Close the dialog or menu open, or stop typing on the board")),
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

/// A key in the form `normalize_key` gives, as people on this platform
/// write it: "Ctrl+Shift+N", or on a Mac "⇧⌘N" (⌃⌥⇧⌘ in that order).
pub fn display_key(normalized: &str) -> String {
    if crate::platform::MAC {
        mac_key(normalized)
    } else {
        windows_key(normalized)
    }
}

/// A key in the form `normalize_key` gives, as a Mac writes it: "⇧⌘N".
fn mac_key(normalized: &str) -> String {
    let (mods, key) = match normalized.strip_suffix("+=") {
        Some(mods) => (mods, "="),
        None => normalized.rsplit_once('+').unwrap_or(("", normalized)),
    };
    let mods: Vec<&str> = mods.split('+').collect();
    mac_keys(&mods, &key_name(key))
}

/// A key's name as written: "N", "Home", "−".
fn key_name(key: &str) -> String {
    match key {
        "-" => "−".to_string(),
        other => {
            let mut chars = other.chars();
            match chars.next() {
                Some(first) => first.to_uppercase().chain(chars).collect(),
                None => String::new(),
            }
        }
    }
}

/// Modifiers (as `normalize_key` names them: ctrl, control, alt, shift)
/// and a key, as a Mac writes them: ⌃⌥⇧⌘ before the key, "⌘-click" for
/// a click.
fn mac_keys(mods: &[&str], key: &str) -> String {
    let mut written: String = [
        ("control", "⌃"),
        ("alt", "⌥"),
        ("shift", "⇧"),
        ("ctrl", "⌘"),
    ]
    .iter()
    .filter(|(name, _)| mods.contains(name))
    .map(|(_, symbol)| *symbol)
    .collect();
    // A click, in any language (click, clic, Klick, klik), rather than a
    // key: a word, which a key's name never begins in lower case.
    if key.chars().count() > 1 && (key.starts_with(char::is_lowercase) || key == "Klick") {
        written.push('-');
    }
    written.push_str(key);
    written
}

/// A key in the form `normalize_key` gives, as Windows and Linux write it.
fn windows_key(normalized: &str) -> String {
    normalized
        .split('+')
        .map(|part| match part {
            "ctrl" => modifier_name("Ctrl").to_string(),
            "control" => modifier_name("Control").to_string(),
            "alt" => modifier_name("Alt").to_string(),
            "shift" => modifier_name("Shift").to_string(),
            "home" => modifier_name("Home").to_string(),
            "end" => modifier_name("End").to_string(),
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

/// A key's name on Windows and Linux in the language spoken: German
/// keyboards have Strg for Ctrl, French ones Maj for Shift.
fn modifier_name(english: &'static str) -> &'static str {
    match english {
        "Ctrl" => trc!("key", "Ctrl"),
        "Control" => trc!("key", "Control"),
        "Alt" => trc!("key", "Alt"),
        "Shift" => trc!("key", "Shift"),
        "Home" => trc!("key", "Home"),
        "End" => trc!("key", "End"),
        other => other,
    }
}

/// `text` with its keys as this platform writes them. Text names keys as
/// Windows does in English (Ctrl+Shift+S, Ctrl+click, Shift+Enter), in
/// every language; on a Mac each is written as the Mac has it (⇧⌘S,
/// ⌘-click, ⇧Enter), and a shortcut's default key the Mac gives the
/// Control key (Ctrl+M, Sim's) as that (⌃M). Elsewhere its modifiers take
/// the names the language's keyboards give them (Strg+Umschalt+S).
pub fn keys_in_text(text: &str) -> String {
    if crate::platform::MAC {
        mac_text(text)
    } else {
        windows_text(text)
    }
}

/// `keys_in_text` on Windows and Linux: each modifier, a word of its own,
/// named as the language names it.
pub fn windows_text(text: &str) -> String {
    if crate::i18n::language() == crate::i18n::Language::English {
        return text.to_string();
    }
    name_modifiers(text, modifier_name)
}

/// `text` with each modifier that is a word of its own named by `name_of`.
fn name_modifiers(text: &str, name_of: impl Fn(&'static str) -> &'static str) -> String {
    let mut out = String::with_capacity(text.len());
    let mut rest = text;
    'scan: while !rest.is_empty() {
        let starts_word = out
            .chars()
            .last()
            .is_none_or(|before| !before.is_alphanumeric());
        if starts_word {
            for name in ["Ctrl", "Control", "Alt", "Shift"] {
                // A modifier in a shortcut (Ctrl+S), or named alone
                // ("with Ctrl or Alt").
                if let Some(tail) = rest.strip_prefix(name) {
                    if tail
                        .chars()
                        .next()
                        .is_none_or(|next| !next.is_alphanumeric())
                    {
                        out.push_str(name_of(name));
                        rest = tail;
                        continue 'scan;
                    }
                }
            }
        }
        let next = rest.chars().next().unwrap();
        out.push(next);
        rest = &rest[next.len_utf8()..];
    }
    out
}

/// `keys_in_text` on a Mac.
pub fn mac_text(text: &str) -> String {
    const MODIFIERS: [(&str, &str); 4] = [
        ("Ctrl", "ctrl"),
        ("Control", "control"),
        ("Alt", "alt"),
        ("Shift", "shift"),
    ];
    let mut out = String::with_capacity(text.len());
    let mut rest = text;
    'scan: while !rest.is_empty() {
        let starts_word = out
            .chars()
            .last()
            .is_none_or(|before| !before.is_alphanumeric());
        if starts_word {
            // Modifiers, each followed by +, then the key: a word or one
            // character.
            let mut mods = Vec::new();
            let mut at = rest;
            while let Some((name, short)) = MODIFIERS
                .iter()
                .find(|(name, _)| at.starts_with(name) && at[name.len()..].starts_with('+'))
            {
                mods.push(*short);
                at = &at[name.len() + 1..];
            }
            if !mods.is_empty() {
                let word = at
                    .char_indices()
                    .find(|(_, letter)| !letter.is_alphanumeric())
                    .map_or(at.len(), |(index, _)| index);
                let length = if word > 0 {
                    word
                } else {
                    at.chars().next().map_or(0, char::len_utf8)
                };
                if length > 0 {
                    let key = &at[..length];
                    let written = &rest[..rest.len() - at.len() + length];
                    // A shortcut whose default the Mac gives another key.
                    let mac = BINDINGS
                        .iter()
                        .filter(|binding| binding.mac.is_some())
                        .find(|binding| {
                            normalize_key(binding.default).is_some()
                                && normalize_key(binding.default) == normalize_key(written)
                        })
                        .and_then(|binding| binding.mac)
                        .and_then(normalize_key);
                    out.push_str(&match mac {
                        Some(mac) => mac_key(&mac),
                        None => {
                            let name = if key.chars().count() == 1 {
                                key.to_uppercase()
                            } else {
                                key.to_string()
                            };
                            mac_keys(&mods, &name)
                        }
                    });
                    rest = &at[length..];
                    continue 'scan;
                }
            }
        }
        let next = rest.chars().next().unwrap();
        out.push(next);
        rest = &rest[next.len_utf8()..];
    }
    out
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
                .map(|binding| binding.default_key().to_string())?,
        };
        normalize_key(&written)
    }

    /// Each key with its action, as assets/shortcuts.js takes them. Quit
    /// only on the desktop.
    /// On the web, a shortcut with its key there also keeps its key
    /// elsewhere, which the app installed from a browser does get.
    pub fn keymap(&self) -> std::collections::BTreeMap<String, String> {
        let mut keys: std::collections::BTreeMap<String, String> = BINDINGS
            .iter()
            .filter(|binding| binding.action != "quit" || !crate::platform::WEB)
            .filter_map(|binding| {
                self.shortcut_key(binding.action)
                    .map(|key| (key, binding.action.to_string()))
            })
            .collect();
        if crate::platform::WEB {
            for binding in BINDINGS.iter().filter(|binding| {
                binding.web.is_some() && !self.shortcuts.contains_key(binding.action)
            }) {
                if let Some(key) = normalize_key(binding.default) {
                    keys.entry(key).or_insert(binding.action.to_string());
                }
            }
        }
        keys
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
            match action.strip_prefix("notePlay:") {
                Some(number) => state.write_play_in_note(number),
                None => state.shortcut(&action),
            }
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
            _ if self.game_over_here() => {
                Some(tr!("The game is over: there is nothing to analyze."))
            }
            AnalysisKind::Endgame if bag != Some(0) => Some(tr!(
                "No endgame or pre-endgame here: the bag has more than 7 tiles."
            )),
            AnalysisKind::Peg
                if !bag.is_some_and(|tiles| (1..=PEG_MAX_SOLVE_BAG).contains(&tiles)) =>
            {
                Some(tr!(
                    "No pre-endgame here: it needs 1 to 7 tiles in the bag."
                ))
            }
            _ if !self.can_start_tab(tab) => Some(match kind {
                AnalysisKind::Infer => {
                    tr!("Nothing to infer here: no play before this turn kept tiles.")
                }
                _ => tr!("Cannot generate or add moves for an empty rack."),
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

    /// Copies the play selected as the app writes it (13C HAT): in the
    /// history (the panel clicked last), the one shown; otherwise those
    /// selected in the list, a line each, or the one typed or put on the
    /// board.
    fn copy_selected_move(self) {
        let notation = self.notation();
        let in_history = *self.text_panel.peek() == crate::layout::PanelId::History;
        let shown = in_history
            .then(|| self.event_text(*self.cursor.peek()))
            .flatten();
        let text = shown.unwrap_or_else(|| {
            let picked: Vec<String> = self
                .picked_choices()
                .iter()
                .map(|choice| notation.move_text(&choice.mv.text))
                .collect();
            if picked.is_empty() {
                self.move_text.peek().trim().to_string()
            } else {
                picked.join("\n")
            }
        });
        if text.is_empty() {
            return;
        }
        spawn(async move {
            if !crate::platform::copy_text(text).await {
                self.report(tr!("The play couldn't be copied."));
            }
        });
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
            "findGames" => self.open_game_dialog(Dialog::FindGames, false),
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
            "undo" => self.undo_change(),
            "copyMove" => self.copy_selected_move(),
            "drawRack" => self.draw_random_rack(),
            "typeRack" => self.type_rack(),
            "notes" => self.focus_notes(),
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
    use super::{mac_key, mac_text, name_modifiers, normalize_key, windows_key, BINDINGS};

    /// Translated text has multi-byte letters wherever a modifier's name
    /// would end: none may be cut in two.
    #[test]
    fn modifiers_are_named_in_text_with_accented_letters() {
        let german = |name| match name {
            "Ctrl" | "Control" => "Strg",
            "Shift" => "Umschalt",
            other => other,
        };
        for text in [
            "grün",
            "àé",
            "aaà",
            "później",
            "Zażółć gęślą jaźń",
            "Été, où ça ? Déjà vu : écrêmé",
            "Fußgängerübergänge für Öl",
            "L’àrbitre és aquí: col·lecció",
            "Ctré Alté Shifté Controlé",
            "é",
            "",
        ] {
            assert_eq!(name_modifiers(text, german), text);
        }
        assert_eq!(
            name_modifiers("Später: Ctrl+Shift+S, później Control…", german),
            "Später: Strg+Umschalt+S, później Strg…"
        );
    }

    /// The script knows the load box, whose Ctrl+Shift+Enter isn't a
    /// commit, by a mark of its own: its label is translated.
    #[test]
    fn the_script_finds_the_load_box_in_every_language() {
        let script = include_str!("../assets/shortcuts.js");
        assert!(script.contains("input[data-load-box]"));
        assert!(!script.contains("[aria-label"));
        assert!(include_str!("components/toolbar.rs").contains("\"data-load-box\": \"true\""));
    }

    #[test]
    fn keys_are_written_as_each_platform_writes_them() {
        assert_eq!(windows_key("ctrl+shift+s"), "Ctrl+Shift+S");
        assert_eq!(mac_key("ctrl+shift+s"), "⇧⌘S");
        assert_eq!(mac_key("ctrl+alt+h"), "⌥⌘H");
        assert_eq!(mac_key("ctrl+="), "⌘=");
        assert_eq!(mac_key("ctrl+-"), "⌘−");
        assert_eq!(mac_key("ctrl+home"), "⌘Home");
        assert_eq!(mac_key("control+shift+m"), "⌃⇧M");
        assert_eq!(
            mac_text("Save (Ctrl+S, or Ctrl+Shift+S as a new file); Ctrl+click, Shift+Enter, Ctrl+, and Ctrl+5, Ctrl+−."),
            "Save (⌘S, or ⇧⌘S as a new file); ⌘-click, ⇧Enter, ⌘, and ⌘5, ⌘−."
        );
        // Words that aren't keys stay.
        assert_eq!(
            mac_text("with Ctrl or Alt; Shift with one"),
            "with Ctrl or Alt; Shift with one"
        );
        assert_eq!(mac_text("ShiftCtrl+S"), "ShiftCtrl+S");
        if crate::platform::MAC {
            // Sim's and the filter's keys are the Control key's on a Mac.
            assert_eq!(mac_text("Ctrl+M, Ctrl+Shift+M, Ctrl+H"), "⌃M, ⌃⇧M, ⌃H");
        }
    }

    #[test]
    fn the_default_keys_are_valid_and_distinct() {
        let mut seen = std::collections::BTreeMap::new();
        for binding in BINDINGS {
            let key = normalize_key(binding.default_key())
                .unwrap_or_else(|| panic!("{} has no valid key", binding.action));
            if let Some(other) = seen.insert(key.clone(), binding.action) {
                panic!("{key} is both {other}'s and {}'s", binding.action);
            }
            assert!(!key.contains("alt"), "{} still uses Alt", binding.action);
        }
        // The web's keys, one that replaces another's key there too.
        let mut seen = std::collections::BTreeSet::new();
        for binding in BINDINGS {
            let key = normalize_key(binding.web.unwrap_or(binding.default)).unwrap();
            assert!(
                seen.insert(key.clone()),
                "{key} is two shortcuts' on the web"
            );
        }
        assert_eq!(normalize_key("Ctrl+,").as_deref(), Some("ctrl+,"));
        assert_eq!(normalize_key("Ctrl+/").as_deref(), Some("ctrl+/"));
    }
}
