//! What the app keeps between runs (D45): the settings, an autosave of the
//! game on screen, and each turn's analysis, as JSON, read as it is needed
//! on desktop. Where it goes is the
//! platform's business: files under the GUI's root folder, or the site's
//! local storage and IndexedDB.

use crate::platform;
use crate::play::PlaySession;
use crate::review::SavedAnalysis;
use crate::state::Settings;
use dioxus::prelude::*;
use magpie_client::types::{BoardLayout, GameRecord};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;

const SETTINGS: &str = "settings.json";
const AUTOSAVE: &str = "autosave/current.json";
/// The game tabs (game_tabs.rs): the live one's game is the autosave's.
const TABS: &str = "autosave/tabs.json";
/// The user's board layouts, in a browser (board_layouts.rs).
const LAYOUTS: &str = "board-layouts.json";
/// The store saved analysis lives in: `analysis/` on desktop (D45).
const ANALYSIS: &str = "analysis";
/// Saved analysis of another version is left unread: bump it when a change
/// to the engine or the GUI makes old results wrong to show.
const ANALYSIS_VERSION: u32 = 1;

/// A turn's analysis as saved, with the key it is kept under.
#[derive(Serialize, Deserialize)]
struct StoredAnalysis {
    version: u32,
    key: String,
    analysis: SavedAnalysis,
}

/// The game on screen: its GCG, which holds its moves, racks and notes, and
/// the turn shown. A game against MAGPIE also keeps the session and the
/// last position's CGP, which holds both racks (the GCG records only the
/// rack on turn).
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Autosave {
    pub lexicon: String,
    pub gcg: String,
    pub cursor: usize,
    #[serde(default)]
    pub play: Option<PlaySession>,
    #[serde(default)]
    pub last_cgp: Option<String>,
    /// A game against MAGPIE's scratch pad (notes.rs).
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub scratch: String,
    /// The note on the move to be made next (notes.rs).
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub next_note: String,
    /// Who played an edited start's tiles (editor.rs).
    #[serde(default)]
    pub start_owners: Option<Vec<Vec<i8>>>,
    /// The file the game was saved to or opened from, whose report beside
    /// it grades its history again (report.rs).
    #[serde(default)]
    pub saved_path: Option<String>,
}

/// The saved settings; the defaults when there are none or they can't be
/// read. Fields a newer or older version doesn't know keep their defaults.
pub fn load_settings() -> Settings {
    platform::load_text(SETTINGS)
        .and_then(|text| serde_json::from_str::<Settings>(&text).ok())
        .map(Settings::upgraded)
        .unwrap_or_default()
}

pub fn save_settings(settings: &Settings) {
    if let Ok(text) = serde_json::to_string_pretty(settings) {
        platform::save_text(SETTINGS, &text);
    }
}

/// The user's board layouts kept in this browser; on desktop they are files
/// in the data folder, which the engine reads.
pub fn load_layouts() -> Vec<BoardLayout> {
    platform::load_text(LAYOUTS)
        .and_then(|text| serde_json::from_str(&text).ok())
        .unwrap_or_default()
}

pub fn save_layouts(layouts: &[BoardLayout]) {
    if let Ok(text) = serde_json::to_string(layouts) {
        platform::save_text(LAYOUTS, &text);
    }
}

/// The name an exported settings file gets at first.
const EXPORTED_SETTINGS: &str = "magpie-settings.json";

impl crate::state::AppState {
    /// Saves the settings to a file of the user's choosing (a download on
    /// the web), to import on another computer or after a reset.
    pub fn export_settings(self) {
        let Ok(text) = serde_json::to_string_pretty(&*self.settings.peek()) else {
            return;
        };
        dioxus::core::spawn_forever(async move {
            match platform::save_text_file(EXPORTED_SETTINGS, "json", text).await {
                Ok(Some(path)) => self.note(tr!("Settings exported to {path}.", path)),
                Ok(None) => {}
                Err(error) => self.report(error),
            }
        });
    }

    /// Takes the settings in `text`, a file Export settings wrote, in place
    /// of these. What belongs to this computer stays as it is: the
    /// definitions it fetched, the browser's word maps, whether word maps
    /// build by themselves (off by default on a phone) and the window's
    /// graphics; and a default lexicon it doesn't have stays this one.
    pub fn import_settings(mut self, text: &str) {
        let Some(imported) = parse_settings(text) else {
            self.report(
                // i18n: "Export settings" is the name of the command that saves them.
                tr!("That file doesn't hold MAGPIE's settings: choose one Export settings saved."),
            );
            return;
        };
        let mut imported = imported.upgraded();
        let current = self.settings.peek().clone();
        imported.definitions_fetched = current.definitions_fetched.clone();
        imported.web_wordmaps = current.web_wordmaps;
        imported.build_wordmaps = current.build_wordmaps;
        imported.compatible_graphics = current.compatible_graphics;
        let known = self
            .lexica
            .peek()
            .iter()
            .any(|lexicon| lexicon.name == imported.lexicon);
        if !known {
            imported.lexicon = current.lexicon.clone();
        }
        self.settings.set(imported);
        // The engine's threads, tables and books as they say.
        self.reconfigure();
        self.note(tr!("Settings imported."));
    }
}

/// Settings from a file's text: `None` unless it is a JSON object with
/// settings' fields in it (any it lacks keep their defaults).
fn parse_settings(text: &str) -> Option<Settings> {
    let value: serde_json::Value = serde_json::from_str(text).ok()?;
    let object = value.as_object()?;
    if !["version", "theme", "lexicon", "plies"]
        .iter()
        .any(|key| object.contains_key(*key))
    {
        return None;
    }
    serde_json::from_value(value).ok()
}

/// Forgets the live game kept: it was closed, or is kept in a tab now.
pub fn forget_autosave() {
    platform::remove_text(AUTOSAVE);
}

/// Forgets the games open and their tabs, which then don't come back when
/// the app starts again.
pub fn forget_games() {
    platform::remove_text(AUTOSAVE);
    platform::remove_text(TABS);
}

/// Forgets every turn's analysis kept, and the reports of games not saved
/// to a file (report.rs); reports beside GCG files stay.
pub fn forget_analyses() {
    platform::remove_store(ANALYSIS);
    platform::remove_store(crate::report::REPORTS);
}

pub fn load_autosave() -> Option<Autosave> {
    serde_json::from_str(&platform::load_text(AUTOSAVE)?).ok()
}

pub fn save_autosave(
    record: &GameRecord,
    cursor: usize,
    play: Option<PlaySession>,
    scratch: String,
    next_note: String,
    start_owners: Option<Vec<Vec<i8>>>,
    saved_path: Option<String>,
) {
    let autosave = Autosave {
        lexicon: record.lexicon.clone(),
        gcg: record.gcg.clone(),
        cursor,
        play,
        last_cgp: play.and_then(|_| Some(record.positions.last()?.cgp.clone())),
        scratch: if play.is_some() {
            scratch
        } else {
            String::new()
        },
        next_note,
        start_owners,
        saved_path,
    };
    if let Ok(text) = serde_json::to_string(&autosave) {
        platform::save_text(AUTOSAVE, &text);
    }
}

/// A stored analysis, if it can be shown: of this version, and with plays
/// or an inference left (one whose plays were all removed is forgotten).
fn readable(stored: StoredAnalysis) -> Option<StoredAnalysis> {
    (stored.version == ANALYSIS_VERSION
        && (!stored.analysis.choices.is_empty() || stored.analysis.inference.is_some()))
    .then_some(stored)
}

/// Every turn's analysis saved, by key, where the platform reads its store
/// all at once (the web); elsewhere none, each read as it is needed
/// (`read_analysis`).
pub async fn load_analyses() -> HashMap<String, SavedAnalysis> {
    if platform::RECORDS_ON_DEMAND {
        return HashMap::new();
    }
    platform::load_records(ANALYSIS)
        .await
        .into_iter()
        .filter_map(|text| serde_json::from_str::<StoredAnalysis>(&text).ok())
        .filter_map(readable)
        .map(|stored| (stored.key, stored.analysis))
        .collect()
}

/// How many analyses read from disk are kept at hand, so a history drawn
/// again doesn't read its turns again.
const READ_CACHE: usize = 96;

thread_local! {
    /// The analyses read last, newest last: `None` for a key with none.
    static READ: std::cell::RefCell<std::collections::VecDeque<(String, Option<SavedAnalysis>)>> =
        const { std::cell::RefCell::new(std::collections::VecDeque::new()) };
}

fn remember_read(key: &str, analysis: Option<SavedAnalysis>) {
    READ.with(|read| {
        let mut read = read.borrow_mut();
        read.retain(|(kept, _)| kept != key);
        read.push_back((key.to_string(), analysis));
        while read.len() > READ_CACHE {
            read.pop_front();
        }
    });
}

/// The analysis saved under `key` in an earlier run, read from disk as it
/// is needed, where the platform can (desktop); `None` elsewhere, where
/// they were all read at the start (`load_analyses`).
pub fn read_analysis(key: &str) -> Option<SavedAnalysis> {
    if !platform::RECORDS_ON_DEMAND {
        return None;
    }
    let cached = READ.with(|read| {
        read.borrow()
            .iter()
            .find(|(kept, _)| kept == key)
            .map(|(_, analysis)| analysis.clone())
    });
    if let Some(analysis) = cached {
        return analysis;
    }
    let analysis = platform::load_record(ANALYSIS, key)
        .and_then(|text| serde_json::from_str::<StoredAnalysis>(&text).ok())
        .and_then(readable)
        .filter(|stored| stored.key == key)
        .map(|stored| stored.analysis);
    remember_read(key, analysis.clone());
    analysis
}

pub fn save_analysis(key: &str, analysis: &SavedAnalysis) {
    let stored = StoredAnalysis {
        version: ANALYSIS_VERSION,
        key: key.to_string(),
        analysis: analysis.clone(),
    };
    if platform::RECORDS_ON_DEMAND {
        let kept = (!analysis.choices.is_empty() || analysis.inference.is_some())
            .then(|| analysis.clone());
        remember_read(key, kept);
    }
    if let Ok(text) = serde_json::to_string(&stored) {
        platform::save_record(ANALYSIS, key, &text);
    }
}

/// A game tab not shown, as kept between runs: its game, turn and file.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct StoredGame {
    pub lexicon: String,
    pub gcg: String,
    pub cursor: usize,
    #[serde(default)]
    pub rack: String,
    #[serde(default)]
    pub play: Option<PlaySession>,
    #[serde(default)]
    pub last_cgp: Option<String>,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub scratch: String,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub next_note: String,
    #[serde(default)]
    pub start_owners: Option<Vec<Vec<i8>>>,
    #[serde(default)]
    pub saved_path: Option<String>,
    #[serde(default)]
    pub saved_gcg: Option<String>,
}

/// A game tab as kept between runs: the live one's game is the autosave.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct StoredTab {
    pub id: u64,
    pub live: bool,
    #[serde(default)]
    pub group: Option<u64>,
    #[serde(default)]
    pub label: String,
    #[serde(default)]
    pub game: Option<StoredGame>,
}

/// The game tabs as kept between runs, in their order (T5).
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct StoredTabs {
    pub tabs: Vec<StoredTab>,
}

pub fn load_tabs() -> Option<StoredTabs> {
    serde_json::from_str(&platform::load_text(TABS)?).ok()
}

pub fn save_tabs(tabs: &StoredTabs) {
    if let Ok(text) = serde_json::to_string(tabs) {
        platform::save_text(TABS, &text);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn exported_settings_import_and_other_files_do_not() {
        let mut settings = Settings {
            plies: 3,
            ..Default::default()
        };
        settings.players[0] = "Ana".into();
        let text = serde_json::to_string_pretty(&settings).unwrap();
        assert_eq!(parse_settings(&text), Some(settings));
        // A file of some other JSON, or none, is not settings.
        assert_eq!(parse_settings(r#"{"turns": [], "totals": []}"#), None);
        assert_eq!(parse_settings("[1, 2]"), None);
        assert_eq!(parse_settings("plies = 3"), None);
        // Settings of an older version are brought up to date.
        let older = parse_settings(r#"{"version": 14, "plies": 2}"#).unwrap();
        assert_eq!(older.upgraded().plies, 5);
    }
}
