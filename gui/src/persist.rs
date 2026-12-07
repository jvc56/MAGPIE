//! What the app keeps between runs (D45): the settings, and an autosave of
//! the game on screen, as JSON. Where it goes is the platform's business
//! (files under the GUI's root folder, or the site's local storage).

use crate::platform;
use crate::play::PlaySession;
use crate::state::Settings;
use magpie_client::types::GameRecord;
use serde::{Deserialize, Serialize};

const SETTINGS: &str = "settings.json";
const AUTOSAVE: &str = "autosave/current.json";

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
}

/// The saved settings; the defaults when there are none or they can't be
/// read. Fields a newer or older version doesn't know keep their defaults.
pub fn load_settings() -> Settings {
    platform::load_text(SETTINGS)
        .and_then(|text| serde_json::from_str(&text).ok())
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

pub fn save_autosave(record: &GameRecord, cursor: usize, play: Option<PlaySession>) {
    let autosave = Autosave {
        lexicon: record.lexicon.clone(),
        gcg: record.gcg.clone(),
        cursor,
        play,
        last_cgp: play.and_then(|_| Some(record.positions.last()?.cgp.clone())),
    };
    if let Ok(text) = serde_json::to_string(&autosave) {
        platform::save_text(AUTOSAVE, &text);
    }
}
