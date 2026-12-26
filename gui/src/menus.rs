//! What the menus' items do, and the menus in the system's menu bar where
//! the app has them there (macOS, platform::NATIVE_MENU) in place of the
//! ones in the window's top row (components/toolbar.rs). Both run an item
//! through `AppState::run_command`, so an item does the same from either.

use crate::game_tabs::RunId;
use crate::state::{AppState, Dialog, SettingsSection};
use dioxus::prelude::*;

/// A menu item's action.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Command {
    NewGame,
    NewGameTab,
    OpenGcg,
    OpenGcgTab,
    FollowWoogles,
    Save,
    SaveAs,
    Share,
    Streaming,
    Contribute,
    Analyze,
    ReopenSummary(RunId),
    Words,
    /// Zen mode on, or off again.
    Zen,
    Lexicons,
    BoardLayouts,
    CheckForUpdates,
    Reset,
    Quit,
    Settings,
    Guide,
    Shortcuts,
    About,
    /// The window into the Dock (the menu bar's Window ▸ Minimize).
    Minimize,
    /// The app out of sight (the menu bar's MAGPIEdx ▸ Hide MAGPIEdx).
    Hide,
}

const REOPEN_SUMMARY: &str = "reopenSummary:";

/// The commands with no data, by the id a native item has.
const COMMAND_IDS: [(Command, &str); 24] = [
    (Command::NewGame, "newGame"),
    (Command::NewGameTab, "newGameTab"),
    (Command::OpenGcg, "openGcg"),
    (Command::OpenGcgTab, "openGcgTab"),
    (Command::FollowWoogles, "followWoogles"),
    (Command::Save, "save"),
    (Command::SaveAs, "saveAs"),
    (Command::Share, "share"),
    (Command::Streaming, "streaming"),
    (Command::Contribute, "contribute"),
    (Command::Analyze, "analyze"),
    (Command::Words, "words"),
    (Command::Zen, "zen"),
    (Command::Lexicons, "lexicons"),
    (Command::BoardLayouts, "boardLayouts"),
    (Command::CheckForUpdates, "checkForUpdates"),
    (Command::Reset, "reset"),
    (Command::Quit, "quit"),
    (Command::Settings, "settings"),
    (Command::Guide, "guide"),
    (Command::Shortcuts, "shortcuts"),
    (Command::About, "about"),
    (Command::Minimize, "minimize"),
    (Command::Hide, "hide"),
];

impl Command {
    /// The id of the command's native menu item, which `from_id` reads.
    pub fn id(self) -> String {
        match self {
            Command::ReopenSummary(run) => format!("{REOPEN_SUMMARY}{run}"),
            command => COMMAND_IDS
                .iter()
                .find(|(each, _)| *each == command)
                .map(|(_, id)| id.to_string())
                .unwrap_or_default(),
        }
    }

    /// The command a native menu item's id names.
    pub fn from_id(id: &str) -> Option<Command> {
        if let Some(run) = id.strip_prefix(REOPEN_SUMMARY) {
            return run.parse().ok().map(Command::ReopenSummary);
        }
        COMMAND_IDS
            .iter()
            .find(|(_, each)| *each == id)
            .map(|(command, _)| *command)
    }
}

impl AppState {
    /// Does what a menu item does.
    pub fn run_command(self, command: Command) {
        let mut dialog = self.dialog;
        let mut show = |opened: Dialog| dialog.set(Some(opened));
        match command {
            Command::NewGame => self.open_game_dialog(Dialog::NewGame, false),
            Command::NewGameTab => self.open_game_dialog(Dialog::NewGame, true),
            Command::OpenGcg => self.open_game_dialog(Dialog::OpenGcg, false),
            Command::OpenGcgTab => self.open_game_dialog(Dialog::OpenGcg, true),
            Command::FollowWoogles => show(Dialog::FollowWoogles),
            Command::Save => self.save_gcg(),
            Command::SaveAs => self.save_gcg_as(),
            Command::Share => show(Dialog::Share),
            Command::Streaming => show(Dialog::Settings(SettingsSection::Annotation)),
            Command::Contribute => show(Dialog::Contribute),
            Command::Analyze => self.analyze_folder(),
            Command::ReopenSummary(run) => self.reopen_summary(Some(run)),
            Command::Words => show(Dialog::Words),
            Command::Zen => {
                let zen = self.settings.peek().zen;
                self.set_zen(!zen);
            }
            Command::Lexicons => show(Dialog::Lexicons),
            Command::BoardLayouts => show(Dialog::BoardLayouts),
            Command::CheckForUpdates => self.check_for_update_now(),
            Command::Reset => show(Dialog::Reset),
            Command::Quit => crate::platform::quit(),
            Command::Settings => show(Dialog::Settings(SettingsSection::default())),
            Command::Guide => show(Dialog::Guide),
            Command::Shortcuts => show(Dialog::Shortcuts),
            Command::About => show(Dialog::About),
            Command::Minimize => crate::platform::native_menu::minimize(),
            Command::Hide => crate::platform::native_menu::hide(),
        }
    }
}

/// A menu of the menu bar.
#[derive(Clone, Debug, PartialEq)]
pub struct NativeMenu {
    pub title: &'static str,
    pub role: MenuRole,
    pub entries: Vec<NativeEntry>,
}

/// What a menu of the menu bar is to the system.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MenuRole {
    /// The application menu, first, named for the app.
    App,
    Plain,
    /// The Window menu, which the system lists the windows in.
    Window,
    /// The Help menu, which the system adds its search to.
    Help,
}

/// A row of a menu of the menu bar.
#[derive(Clone, Debug, PartialEq)]
pub enum NativeEntry {
    /// One of the app's items: its command's id, its label, its key as
    /// shortcuts.rs writes keys ("ctrl+shift+n"), whether it is available,
    /// and for an item with a check mark, whether it has it.
    Item {
        id: String,
        label: String,
        key: Option<String>,
        enabled: bool,
        checked: Option<bool>,
    },
    /// An item that opens a list of its own.
    Sub {
        label: String,
        entries: Vec<NativeEntry>,
    },
    Separator,
    /// One of the system's own items, which the system carries out.
    Standard(StandardItem),
}

/// The system's own items that the menus have.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum StandardItem {
    Services,
    HideOthers,
    ShowAll,
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    SelectAll,
    Zoom,
    BringAllToFront,
}

/// The keys of the system's items the menus have, as shortcuts.rs writes
/// keys (⌘ is "ctrl"): Hide Others, Undo, Redo, Cut, Copy, Paste and
/// Select All.
const SYSTEM_KEYS: [&str; 7] = [
    "ctrl+alt+h",
    "ctrl+z",
    "ctrl+shift+z",
    "ctrl+x",
    "ctrl+c",
    "ctrl+v",
    "ctrl+a",
];

/// A system item's key (⌘H, ⌘M), as shortcuts.rs writes keys, unless a
/// shortcut has it: the page takes a shortcut's key before the menu bar
/// does, so the item shows no key it wouldn't get.
fn system_key(settings: &crate::state::Settings, key: &str) -> Option<String> {
    (!settings.keymap().contains_key(key)).then(|| key.to_string())
}

/// The menu bar's menus: the app menu, File, Edit, View, Window and Help,
/// with every item of the window's own menus (components/toolbar.rs), the
/// same labels and keys, and enabled as they are. An item shows no key
/// that one of the system's items has (Zen mode's Ctrl+Shift+Z, Redo's
/// ⇧⌘Z): the menu bar shows one item a key. The shortcut still acts, from
/// the page (platform/native_menu.rs).
pub fn native_menus(state: &AppState) -> Vec<NativeMenu> {
    let settings = state.settings.read();
    let key = |action: &str| {
        settings
            .shortcut_key(action)
            .filter(|key| !SYSTEM_KEYS.contains(&key.as_str()))
    };
    let item =
        |command: Command, label: &str, key: Option<String>, enabled: bool| NativeEntry::Item {
            id: command.id(),
            label: label.to_string(),
            key,
            enabled,
            checked: None,
        };
    let has_game = state.record.read().is_some();

    // ⌘H is the system's Hide unless a shortcut has it (the move list's
    // filter, if given Ctrl+H; by default it is ⌃H). Hide is the app's own
    // item for that: the system's has ⌘H fixed.
    let hide_key = system_key(&settings, "ctrl+h");
    // i18n: The Mac's menu bar: in Apple's words for the language (Ablage,
    // Sichern in German), where the window's menus elsewhere have
    // Microsoft's.
    let mut app = vec![item(
        Command::About,
        trc!("macOS menu bar", "About MAGPIE"),
        None,
        true,
    )];
    if !crate::platform::WEB {
        app.push(item(
            Command::CheckForUpdates,
            trc!("macOS menu bar", "Check for updates…"),
            None,
            true,
        ));
    }
    app.extend([
        NativeEntry::Separator,
        item(
            Command::Settings,
            trc!("macOS menu bar", "Settings…"),
            key("settings"),
            true,
        ),
        item(
            Command::Lexicons,
            trc!("macOS menu bar", "Lexicons…"),
            None,
            true,
        ),
        item(
            Command::BoardLayouts,
            trc!("macOS menu bar", "Board layouts…"),
            None,
            true,
        ),
        item(Command::Reset, trc!("macOS menu bar", "Reset…"), None, true),
        NativeEntry::Separator,
        NativeEntry::Standard(StandardItem::Services),
        NativeEntry::Separator,
        item(
            Command::Hide,
            trc!("macOS menu bar", "Hide MAGPIEdx"),
            hide_key,
            true,
        ),
        NativeEntry::Standard(StandardItem::HideOthers),
        NativeEntry::Standard(StandardItem::ShowAll),
        NativeEntry::Separator,
        item(
            Command::Quit,
            trc!("macOS menu bar", "Quit MAGPIEdx"),
            key("quit"),
            true,
        ),
    ]);

    let mut file = vec![
        item(
            Command::NewGame,
            trc!("macOS menu bar", "New game…"),
            key("newGame"),
            true,
        ),
        item(
            Command::NewGameTab,
            trc!("macOS menu bar", "New game in new tab…"),
            key("newGameTab"),
            true,
        ),
        item(
            Command::OpenGcg,
            trc!("macOS menu bar", "Open GCG…"),
            key("open"),
            true,
        ),
        item(
            Command::OpenGcgTab,
            trc!("macOS menu bar", "Open GCG in new tab…"),
            key("openTab"),
            true,
        ),
    ];
    if crate::platform::FOLLOW_WOOGLES {
        file.push(item(
            Command::FollowWoogles,
            trc!("macOS menu bar", "Follow Woogles game…"),
            None,
            true,
        ));
    }
    file.extend([
        NativeEntry::Separator,
        item(
            Command::Save,
            trc!("macOS menu bar", "Save GCG"),
            key("save"),
            has_game,
        ),
        item(
            Command::SaveAs,
            trc!("macOS menu bar", "Save GCG as…"),
            key("saveAs"),
            has_game,
        ),
        item(Command::Share, trc!("macOS menu bar", "Share…"), None, true),
    ]);
    if crate::platform::ANNOTATION {
        file.push(item(
            Command::Streaming,
            trc!("macOS menu bar", "Streaming mode…"),
            None,
            true,
        ));
    }
    if crate::platform::CONTRIBUTE {
        file.push(item(
            Command::Contribute,
            trc!("macOS menu bar", "Contribute to birdtest…"),
            None,
            true,
        ));
    }
    if !crate::platform::WEB {
        file.push(NativeEntry::Separator);
        file.push(item(
            Command::Analyze,
            trc!("macOS menu bar", "Analyze…"),
            None,
            true,
        ));
        // The Summary tab closed last, and the others in a list of their
        // own, as in the window's menu.
        let closed = state.closed_runs();
        if let Some((run, folder)) = closed.first() {
            file.push(item(
                Command::ReopenSummary(*run),
                &trc!("macOS menu bar", "Reopen summary: {folder}", folder),
                key("reopenSummary"),
                true,
            ));
        }
        if closed.len() > 1 {
            file.push(NativeEntry::Sub {
                label: trc!("macOS menu bar", "Older summaries").into(),
                entries: closed
                    .iter()
                    .skip(1)
                    .map(|(run, folder)| {
                        item(
                            Command::ReopenSummary(*run),
                            &trc!("macOS menu bar", "Reopen summary: {folder}", folder),
                            None,
                            true,
                        )
                    })
                    .collect(),
            });
        }
    }

    let edit = [
        StandardItem::Undo,
        StandardItem::Redo,
        StandardItem::Cut,
        StandardItem::Copy,
        StandardItem::Paste,
        StandardItem::SelectAll,
    ]
    .into_iter()
    .flat_map(|standard| {
        let separator = matches!(standard, StandardItem::Cut | StandardItem::SelectAll);
        separator
            .then_some(NativeEntry::Separator)
            .into_iter()
            .chain([NativeEntry::Standard(standard)])
    })
    .collect();

    let view = vec![
        item(
            Command::Words,
            trc!("macOS menu bar", "Anagram Search…"),
            key("words"),
            true,
        ),
        NativeEntry::Item {
            id: Command::Zen.id(),
            label: trc!("macOS menu bar", "Zen mode").into(),
            key: key("zen"),
            enabled: true,
            checked: Some(settings.zen),
        },
    ];

    // ⌘M is the system's Minimize unless a shortcut has it (Ctrl+M, if Sim
    // is given it; by default it is ⌃M).
    let minimize_key = system_key(&settings, "ctrl+m");
    let window = vec![
        item(
            Command::Minimize,
            trc!("macOS menu bar", "Minimize"),
            minimize_key,
            true,
        ),
        NativeEntry::Standard(StandardItem::Zoom),
        NativeEntry::Separator,
        NativeEntry::Standard(StandardItem::BringAllToFront),
    ];

    let help = vec![
        item(
            Command::Guide,
            trc!("macOS menu bar", "Using MAGPIEdx"),
            None,
            true,
        ),
        item(
            Command::Shortcuts,
            trc!("macOS menu bar", "Keyboard shortcuts"),
            key("help"),
            true,
        ),
    ];

    vec![
        NativeMenu {
            title: "MAGPIEdx",
            role: MenuRole::App,
            entries: app,
        },
        NativeMenu {
            title: trc!("macOS menu bar", "File"),
            role: MenuRole::Plain,
            entries: file,
        },
        NativeMenu {
            title: trc!("macOS menu bar", "Edit"),
            role: MenuRole::Plain,
            entries: edit,
        },
        NativeMenu {
            title: trc!("macOS menu bar", "View"),
            role: MenuRole::Plain,
            entries: view,
        },
        NativeMenu {
            title: trc!("macOS menu bar", "Window"),
            role: MenuRole::Window,
            entries: window,
        },
        NativeMenu {
            title: trc!("macOS menu bar", "Help"),
            role: MenuRole::Help,
            entries: help,
        },
    ]
}

/// The keys assets/shortcuts.js keeps from the menu bar while a dialog is
/// open, where the shortcuts are off: the app's items' keys but Quit's,
/// Hide's and Minimize's, which act on the app or window, not the game. In
/// the window the page sees a key before the menu bar does, and a key it
/// takes (a shortcut, or one of these) never reaches it. The system's
/// items' keys (Edit's) go on to the menu bar, which carries them out.
fn dialog_held_keys(menus: &[NativeMenu]) -> std::collections::BTreeSet<String> {
    fn walk(entries: &[NativeEntry], held: &mut std::collections::BTreeSet<String>) {
        for entry in entries {
            match entry {
                NativeEntry::Item {
                    id, key: Some(key), ..
                } if ![Command::Quit, Command::Hide, Command::Minimize]
                    .iter()
                    .any(|command| *id == command.id()) =>
                {
                    held.insert(key.clone());
                }
                NativeEntry::Sub { entries, .. } => walk(entries, held),
                _ => {}
            }
        }
    }
    let mut held = std::collections::BTreeSet::new();
    for menu in menus {
        walk(&menu.entries, &mut held);
    }
    held
}

/// The menu bar's menus where the app has them there, kept as the state
/// changes, and its items carried out (platform/native_menu.rs). Called
/// once, from the app's root.
pub fn use_native_menu(state: AppState) {
    crate::platform::native_menu::use_events(move |id| {
        if let Some(command) = Command::from_id(id) {
            state.run_command(command);
        }
    });
    let menus = use_memo(move || {
        if crate::platform::NATIVE_MENU {
            // In the language Settings choose, which this may be made in
            // before the window is drawn in it (i18n::speak_chosen).
            crate::i18n::speak_chosen(state.settings.read().language.as_deref());
            native_menus(&state)
        } else {
            Vec::new()
        }
    });
    use_effect(move || {
        let menus = menus.read();
        if !crate::platform::NATIVE_MENU {
            return;
        }
        crate::platform::native_menu::sync(&menus);
        let held: std::collections::BTreeMap<String, bool> = dialog_held_keys(&menus)
            .into_iter()
            .map(|key| (key, true))
            .collect();
        let json = serde_json::to_string(&held).unwrap_or_else(|_| "{}".into());
        document::eval(&format!("window.magpieMenuKeys = {json};"));
    });
}

#[cfg(test)]
mod tests {
    use super::{system_key, Command, COMMAND_IDS};

    #[test]
    fn each_command_reads_back_from_its_id() {
        for (command, _) in COMMAND_IDS {
            assert_eq!(Command::from_id(&command.id()), Some(command));
        }
        let reopen = Command::ReopenSummary(12);
        assert_eq!(Command::from_id(&reopen.id()), Some(reopen));
        assert_eq!(Command::from_id("nothing"), None);
    }

    #[test]
    fn hide_and_minimize_show_their_keys_only_when_no_shortcut_has_them() {
        let mut settings = crate::state::Settings::default();
        // By default Ctrl+M sims and Ctrl+H filters the move list, but on
        // a Mac those are ⌃M and ⌃H, leaving ⌘M and ⌘H to the system.
        for key in ["ctrl+m", "ctrl+h"] {
            assert_eq!(system_key(&settings, key).is_some(), crate::platform::MAC);
        }
        settings.shortcuts.insert("filter".into(), "Ctrl+H".into());
        assert_eq!(system_key(&settings, "ctrl+h"), None);
        settings.shortcuts.insert("filter".into(), "Ctrl+J".into());
        assert_eq!(system_key(&settings, "ctrl+h").as_deref(), Some("ctrl+h"));
    }
}
