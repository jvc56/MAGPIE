//! What the app keeps between runs (D45): the settings, an autosave of the
//! game on screen, and each turn's analysis, as JSON. Where it goes is the
//! platform's business: files under the GUI's root folder, or the site's
//! local storage and IndexedDB.

use crate::platform;
use crate::play::PlaySession;
use crate::review::SavedAnalysis;
use crate::state::Settings;
use magpie_client::types::GameRecord;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;

const SETTINGS: &str = "settings.json";
const AUTOSAVE: &str = "autosave/current.json";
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
    /// Who played an edited start's tiles (editor.rs).
    #[serde(default)]
    pub start_owners: Option<Vec<Vec<i8>>>,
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

pub fn load_autosave() -> Option<Autosave> {
    serde_json::from_str(&platform::load_text(AUTOSAVE)?).ok()
}

pub fn save_autosave(
    record: &GameRecord,
    cursor: usize,
    play: Option<PlaySession>,
    start_owners: Option<Vec<Vec<i8>>>,
) {
    let autosave = Autosave {
        lexicon: record.lexicon.clone(),
        gcg: record.gcg.clone(),
        cursor,
        play,
        last_cgp: play.and_then(|_| Some(record.positions.last()?.cgp.clone())),
        start_owners,
    };
    if let Ok(text) = serde_json::to_string(&autosave) {
        platform::save_text(AUTOSAVE, &text);
    }
}

/// Every turn's analysis saved, by key.
pub async fn load_analyses() -> HashMap<String, SavedAnalysis> {
    platform::load_records(ANALYSIS)
        .await
        .into_iter()
        .filter_map(|text| serde_json::from_str::<StoredAnalysis>(&text).ok())
        .filter(|stored| stored.version == ANALYSIS_VERSION)
        // An analysis whose plays were all removed is forgotten.
        .filter(|stored| !stored.analysis.choices.is_empty() || stored.analysis.inference.is_some())
        .map(|stored| (stored.key, stored.analysis))
        .collect()
}

pub fn save_analysis(key: &str, analysis: &SavedAnalysis) {
    let stored = StoredAnalysis {
        version: ANALYSIS_VERSION,
        key: key.to_string(),
        analysis: analysis.clone(),
    };
    if let Ok(text) = serde_json::to_string(&stored) {
        platform::save_record(ANALYSIS, key, &text);
    }
}
