//! The Lexicons view's work (D45, D53): which lexica there are, downloading
//! and updating one on desktop, and removing what was downloaded.
//!
//! The lexica, their files and their books are a MAGPIE-DATA release's
//! manifest's. The app reads the latest release's (at startup at most once a
//! day, and when the Lexicons window opens at most once an hour) and keeps it
//! in the user data folder, so a new edition shows with no new MAGPIEdx; the
//! manifest built into the app is the one used until then.

use crate::state::{AppState, Dialog};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    BookDownload, DataFile, DataManifest, DownloadStatus, ManifestBook, ManifestError,
    WordmapStatus, LATEST_DATA_MANIFEST_URL,
};
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, OnceLock, RwLock};

/// The manifest built into the app: a copy of the release
/// `data-release.txt` names, whose data the desktop packages bundle.
pub fn built_in_manifest() -> &'static DataManifest {
    static MANIFEST: OnceLock<DataManifest> = OnceLock::new();
    MANIFEST.get_or_init(|| {
        DataManifest::parse(include_str!("../data-manifest.json"))
            .expect("data-manifest.json is a release's manifest.json")
    })
}

/// Where the app keeps the last manifest it fetched, and when it fetched it
/// (milliseconds since the epoch).
const MANIFEST_FILE: &str = "manifest.json";
const MANIFEST_FETCHED_FILE: &str = "manifest-fetched";
const DAY_MS: f64 = 24.0 * 3_600_000.0;
pub(crate) const HOUR_MS: f64 = 3_600_000.0;
/// How long a fetch is followed: the engine gives up on one that makes no
/// progress for 20 seconds.
const MANIFEST_POLL_MS: u64 = 500;
const MANIFEST_POLLS: u32 = 90;

/// The fetched manifest, once one is read; and whether the latest is of a
/// format this app can't read.
static FETCHED_MANIFEST: RwLock<Option<Arc<DataManifest>>> = RwLock::new(None);
static NEEDS_NEWER_APP: AtomicBool = AtomicBool::new(false);
/// When this run last tried to fetch it.
static LAST_ATTEMPT_MS: Mutex<f64> = Mutex::new(0.0);

/// Of two releases, whether `tag` is the later: data-YYYYMMDD, then -2 and
/// on for a later one that day.
fn is_later_release(tag: &str, than: &str) -> bool {
    let key = |tag: &str| {
        let mut parts = tag.trim_start_matches("data-").splitn(2, '-');
        let date = parts.next().unwrap_or_default().to_string();
        let number = parts
            .next()
            .and_then(|number| number.parse::<u32>().ok())
            .unwrap_or(1);
        (date, number)
    };
    key(tag) > key(than)
}

/// The manifest the app goes by: the one it last fetched, unless the one
/// built into it is of a later release.
pub fn manifest() -> Arc<DataManifest> {
    static LOADED: OnceLock<()> = OnceLock::new();
    LOADED.get_or_init(|| {
        if let Some(saved) = crate::platform::load_text(MANIFEST_FILE)
            .and_then(|text| DataManifest::parse(&text).ok())
        {
            keep_manifest(saved);
        }
    });
    let fetched = FETCHED_MANIFEST
        .read()
        .ok()
        .and_then(|fetched| fetched.clone());
    newer_manifest(fetched, built_in_manifest())
}

/// The fetched manifest, unless the built-in one is of a later release (an
/// app updated since, offline).
fn newer_manifest(
    fetched: Option<Arc<DataManifest>>,
    built_in: &DataManifest,
) -> Arc<DataManifest> {
    match fetched {
        Some(fetched) if !is_later_release(&built_in.tag, &fetched.tag) => fetched,
        _ => Arc::new(built_in.clone()),
    }
}

/// What to do with a manifest the engine fetched.
#[derive(Debug, PartialEq)]
enum Fetched {
    /// Go by it.
    Use(DataManifest),
    /// Keep the one the app has, and say a newer app reads the latest.
    NeedsNewerApp,
    /// Keep the one the app has.
    Ignore,
}

fn classify_fetched(value: serde_json::Value) -> Fetched {
    match DataManifest::from_value(value) {
        Ok(manifest) => Fetched::Use(manifest),
        Err(ManifestError::NewerFormat(_)) => Fetched::NeedsNewerApp,
        Err(ManifestError::Unreadable(_)) => Fetched::Ignore,
    }
}

fn keep_manifest(manifest: DataManifest) {
    if let Ok(mut fetched) = FETCHED_MANIFEST.write() {
        *fetched = Some(Arc::new(manifest));
    }
}

/// Whether MAGPIE-DATA's latest data is of a format this app can't read.
pub fn manifest_needs_newer_app() -> bool {
    NEEDS_NEWER_APP.load(Ordering::Relaxed)
}

/// Reads a manifest the engine fetched: one this app reads replaces the
/// one it had (and is kept for the next run); one of a newer format says a
/// newer app is needed; anything else is ignored. Returns whether the app's
/// manifest changed or the note did.
fn take_fetched_manifest(value: serde_json::Value) -> bool {
    let text = value.to_string();
    match classify_fetched(value) {
        Fetched::Use(fetched) => {
            crate::platform::save_text(MANIFEST_FILE, &text);
            keep_manifest(fetched);
            NEEDS_NEWER_APP.store(false, Ordering::Relaxed);
            true
        }
        Fetched::NeedsNewerApp => {
            NEEDS_NEWER_APP.store(true, Ordering::Relaxed);
            true
        }
        Fetched::Ignore => false,
    }
}

/// Whether `name` is its list's current edition, listed before the older
/// ones (D53).
pub fn is_current(name: &str) -> bool {
    manifest()
        .lexicon(name)
        .is_some_and(|lexicon| lexicon.current)
}

/// `names` as lists show them (D53): the current editions in the
/// manifest's order, then the older ones by name. A lexicon the manifest
/// doesn't list (imported, or dropped from a newer release) is an older one.
pub fn current_and_older<'a>(
    names: impl IntoIterator<Item = &'a str>,
) -> (Vec<&'a str>, Vec<&'a str>) {
    current_and_older_in(&manifest(), names)
}

fn current_and_older_in<'a>(
    manifest: &DataManifest,
    names: impl IntoIterator<Item = &'a str>,
) -> (Vec<&'a str>, Vec<&'a str>) {
    let position = |name: &str| {
        manifest
            .lexica
            .iter()
            .position(|lexicon| lexicon.name == name && lexicon.current)
    };
    let (mut current, mut older): (Vec<&str>, Vec<&str>) =
        names.into_iter().partition(|name| position(name).is_some());
    current.sort_by_key(|name| position(name));
    older.sort();
    (current, older)
}

/// A lexicon's description, when it is one players know by name.
pub fn description(name: &str, distribution: &str) -> String {
    let year = |prefix: &str| {
        name.strip_prefix(prefix)
            .and_then(|digits| digits.parse::<u32>().ok())
            .map(|year| if year < 50 { 2000 + year } else { 1900 + year })
    };
    if let Some(year) = year("CSW") {
        return format!("Collins Scrabble Words {year}");
    }
    if let Some(year) = year("NWL") {
        return format!("NASPA Word List {year}");
    }
    if let Some(year) = year("TWL") {
        return format!("Tournament Word List {year}");
    }
    if let Some(year) = year("WOW") {
        return format!("WGPO Official Words {year}");
    }
    let mut language = distribution.to_string();
    if let Some(first) = language.get_mut(0..1) {
        first.make_ascii_uppercase();
    }
    language
}

/// A letter distribution's language, as people name it: "english" is
/// English.
pub fn language_name(distribution: &str) -> String {
    let base = distribution.split('_').next().unwrap_or(distribution);
    let mut language = base.to_string();
    if let Some(first) = language.get_mut(0..1) {
        first.make_ascii_uppercase();
    }
    language
}

/// The download running, for which lexicon, whether it is the lexicon's
/// opening book, and how far it has come.
#[derive(Clone, Debug, PartialEq)]
pub struct Download {
    pub lexicon: String,
    pub book: bool,
    pub status: DownloadStatus,
}

/// What a download installs, recorded once it finishes: each file's path
/// and SHA-256, the release they are of, whether it is an update, and
/// whether it only puts in place files the app has the contents of, which
/// says nothing (place_shared_files).
struct Installs {
    files: Vec<(String, String)>,
    tag: String,
    update: bool,
    quiet: bool,
}

/// A lexicon's opening book (D20), as the manifest gives it.
pub fn opening_book(lexicon: &str) -> Option<ManifestBook> {
    manifest().lexicon(lexicon)?.book.clone()
}

/// Where a lexicon's opening book goes under the data folder.
fn book_path(lexicon: &str) -> String {
    format!("books/{lexicon}.obk")
}

/// What the app installed from MAGPIE-DATA, by path under the data folder:
/// each file's SHA-256 and the release it came from. Files aren't hashed:
/// a download records what it checked.
const INSTALLED_FILE: &str = "installed.json";

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
struct Installed {
    files: BTreeMap<String, InstalledFile>,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
struct InstalledFile {
    sha256: String,
    tag: String,
}

fn installed() -> Installed {
    crate::platform::load_text(INSTALLED_FILE)
        .and_then(|text| serde_json::from_str(&text).ok())
        .unwrap_or_default()
}

fn save_installed(installed: &Installed) {
    if let Ok(text) = serde_json::to_string_pretty(installed) {
        crate::platform::save_text(INSTALLED_FILE, &text);
    }
}

/// Records files a download installed, `(path, sha256)`, from release `tag`.
fn record_installed(files: &[(String, String)], tag: &str) {
    let mut record = installed();
    for (path, sha256) in files {
        record.files.insert(
            path.clone(),
            InstalledFile {
                sha256: sha256.clone(),
                tag: tag.into(),
            },
        );
    }
    save_installed(&record);
}

/// Forgets the files at `paths`, deleted.
fn forget_installed(paths: &[String]) {
    let mut record = installed();
    let before = record.files.len();
    record.files.retain(|path, _| !paths.contains(path));
    if record.files.len() != before {
        save_installed(&record);
    }
}

/// The SHA-256 of the file at `path` the app has: the one it recorded
/// installing, else the built-in manifest's, whose release the app's data
/// came from (bundled, or downloaded before the app recorded downloads).
fn installed_sha256(installed: &Installed, path: &str) -> Option<String> {
    if let Some(file) = installed.files.get(path) {
        return Some(file.sha256.clone());
    }
    let built_in = built_in_manifest();
    if let Some(file) = built_in.all_files().find(|file| file.path == path) {
        return Some(file.sha256.clone());
    }
    built_in
        .lexica
        .iter()
        .filter_map(|lexicon| lexicon.book.as_ref().map(|book| (&lexicon.name, book)))
        .find(|(name, _)| book_path(name) == path)
        .map(|(_, book)| book.sha256.clone())
}

/// The files of `lexicon` that the current manifest has other contents
/// for than the app has: what Update downloads.
fn changed_files_in(
    manifest: &DataManifest,
    installed: &Installed,
    lexicon: &str,
) -> Vec<DataFile> {
    manifest
        .files_for(lexicon)
        .into_iter()
        .filter(|file| installed_sha256(installed, &file.path).as_deref() != Some(&file.sha256))
        .collect()
}

pub fn changed_files(lexicon: &str) -> Vec<DataFile> {
    changed_files_in(&manifest(), &installed(), lexicon)
}

/// The contents the app has downloaded, by SHA-256.
fn held_contents(installed: &Installed) -> BTreeSet<String> {
    installed
        .files
        .values()
        .map(|file| file.sha256.clone())
        .collect()
}

/// The bytes a download of `files` fetches: each contents once, and none the
/// app has already, which the engine puts in place from the file that has
/// them rather than downloading.
fn new_bytes(files: &[DataFile], held: &BTreeSet<String>) -> u64 {
    let mut seen = BTreeSet::new();
    files
        .iter()
        .filter(|file| !held.contains(&file.sha256) && seen.insert(file.sha256.clone()))
        .map(|file| file.bytes)
        .sum()
}

/// What downloading `lexicon` fetches.
pub fn download_bytes(lexicon: &str) -> u64 {
    new_bytes(&manifest().files_for(lexicon), &held_contents(&installed()))
}

/// What updating `lexicon` fetches, when the release has contents for it
/// the app has nowhere. Changed files the app has the contents of are put
/// in place by themselves (place_shared_files), with no update to offer.
pub fn update_bytes(lexicon: &str) -> Option<u64> {
    let held = held_contents(&installed());
    let changed = changed_files(lexicon);
    changed
        .iter()
        .any(|file| !held.contains(&file.sha256))
        .then(|| new_bytes(&changed, &held))
}

/// The files of the downloaded lexica, but `except`, that the app has the
/// contents of, or that `coming` brings, but not at their own path. A
/// download places them too, as links to the file that has the contents
/// (data_fetch_files), so a file several lexica share is downloaded for one
/// and is there for all of them that the app has.
fn shared_placements(
    manifest: &DataManifest,
    installed: &Installed,
    except: Option<&str>,
    coming: &[DataFile],
) -> Vec<DataFile> {
    let mut held = held_contents(installed);
    held.extend(coming.iter().map(|file| file.sha256.clone()));
    let mut placements: Vec<DataFile> = Vec::new();
    for lexicon in &manifest.lexica {
        // Downloaded: the app installed its word graph.
        let downloaded = lexicon
            .files
            .iter()
            .any(|file| file.path.ends_with(".kwg") && installed.files.contains_key(&file.path));
        if Some(lexicon.name.as_str()) == except || !downloaded {
            continue;
        }
        for file in &lexicon.files {
            if held.contains(&file.sha256)
                && installed_sha256(installed, &file.path).as_deref() != Some(&file.sha256)
                && !coming.iter().any(|other| other.path == file.path)
                && !placements.iter().any(|other| other.path == file.path)
            {
                placements.push(file.clone());
            }
        }
    }
    placements
}

/// Whether the manifest has another opening book for `lexicon` than the
/// one the app has.
pub fn book_changed(lexicon: &str) -> bool {
    opening_book(lexicon).is_some_and(|book| {
        installed_sha256(&installed(), &book_path(lexicon)).as_deref() != Some(&book.sha256)
    })
}

/// A kind of a lexicon's files in the user data folder
/// (platform/lexicon_files.rs): the lexicon itself (its word graph and the
/// other files its download brought), its word map, its rack info table,
/// and its opening book.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LexiconFile {
    Lexicon,
    Wordmap,
    RackInfoTable,
    OpeningBook,
}

impl LexiconFile {
    pub const ALL: [LexiconFile; 4] = [
        LexiconFile::Lexicon,
        LexiconFile::Wordmap,
        LexiconFile::RackInfoTable,
        LexiconFile::OpeningBook,
    ];

    /// What it is called in the menu that removes it.
    pub fn label(self) -> &'static str {
        match self {
            LexiconFile::Lexicon => "word graph",
            LexiconFile::Wordmap => "word map",
            LexiconFile::RackInfoTable => "rack info table",
            LexiconFile::OpeningBook => "opening book",
        }
    }
}

/// How often the view asks the engine how the download is going.
const DOWNLOAD_POLL_MS: u64 = 250;

/// Where the app records, by lexicon, the SHA-256 of the KWG each word map
/// it built came from: a word map holds no record of its own (D45).
const WORDMAPS_FILE: &str = "wordmaps.json";

/// The lexicon whose word map the browser is building, saved until the
/// build ends: a page that stops mid-build leaves it behind (D3).
const WORDMAP_BUILD_FILE: &str = "wordmap-building";

fn built_wordmaps() -> BTreeMap<String, String> {
    crate::platform::load_text(WORDMAPS_FILE)
        .and_then(|text| serde_json::from_str(&text).ok())
        .unwrap_or_default()
}

/// The SHA-256 of the KWG the app has for a lexicon, which a word map built
/// from it records.
fn kwg_sha256(lexicon: &str) -> Option<String> {
    installed_sha256(&installed(), &format!("lexica/{lexicon}.kwg"))
}

/// Whether the word map the app built for `lexicon` came from another KWG
/// than the one it has now, so it needs building again.
pub fn wordmap_is_stale(lexicon: &str) -> bool {
    match (built_wordmaps().get(lexicon), kwg_sha256(lexicon)) {
        (Some(built), Some(current)) => *built != current,
        _ => false,
    }
}

/// The size of each downloadable lexicon's word map, in MB (10^6 bytes),
/// as `convert text2wordmap` built them on 2026-12-17. OSPS49 can't have
/// one.
const WORDMAP_MB: [(&str, u32); 20] = [
    ("CSW07", 170),
    ("CSW12", 171),
    ("CSW15", 176),
    ("CSW21", 178),
    ("CSW24", 179),
    ("DISC2", 244),
    ("DSW25", 518),
    ("FRA20", 209),
    ("NWL20", 123),
    ("NWL23", 128),
    ("OSW1", 48),
    ("OSW2", 49),
    ("OSW3", 51),
    ("OSW4", 51),
    ("OSWI", 155),
    ("RD29", 437),
    ("TWL06", 116),
    ("TWL14", 120),
    ("TWL98", 111),
    ("WOW24", 127),
];

/// How much faster move generation runs with a word map: measured
/// 2026-12-17 at 2.5 to 3.3 times as fast across CSW24, NWL23, FRA20,
/// DISC2, DSW25 and RD29 (static autoplay), and 3.2 for a 2-ply CSW24 sim.
const WORDMAP_SPEEDUP: &str = "about 3 times as fast";

/// A lexicon's list, its name without its edition's number: CSW for CSW27.
pub fn family(name: &str) -> &str {
    name.trim_end_matches(|character: char| character.is_ascii_digit())
}

/// How recent an edition is, from its number: a two-digit year (98 is
/// 1998, 24 2024), else the number itself.
fn edition_order(name: &str) -> u32 {
    let digits = &name[family(name).len()..];
    match digits.parse::<u32>() {
        Ok(year) if digits.len() == 2 => {
            if year < 50 {
                2000 + year
            } else {
                1900 + year
            }
        }
        Ok(number) => number,
        Err(_) => 0,
    }
}

/// The entry `sizes` has for `name`, else that of the newest edition of its
/// list it has: a new edition's is about its predecessor's.
pub fn size_by_family<T: Copy>(sizes: &[(&str, T)], name: &str) -> Option<T> {
    if let Some((_, size)) = sizes.iter().find(|(known, _)| *known == name) {
        return Some(*size);
    }
    sizes
        .iter()
        .filter(|(known, _)| family(known) == family(name) && *known != family(known))
        .max_by_key(|(known, _)| edition_order(known))
        .map(|(_, size)| *size)
}

/// The space `lexicon`'s word map takes, as people say it: "about 180 MB",
/// to the nearest 10 MB, a new edition's as its list's newest measured
/// one's; a lexicon of no list measured (one imported) says a few hundred
/// MB.
pub fn wordmap_size_text(lexicon: &str) -> String {
    match size_by_family(&WORDMAP_MB, lexicon) {
        Some(megabytes) => {
            let tens = ((megabytes + 5) / 10).max(1);
            format!("about {} MB", tens * 10)
        }
        None => "a few hundred MB".to_string(),
    }
}

/// The message that says a game's lexicon's word map is being built: what
/// it gives, the space it takes, how to get the space back (and, in the
/// browser, that analysis waits for it), and the setting that turns this
/// off.
pub fn wordmap_build_note(lexicon: &str, stale: bool, web: bool) -> String {
    let what = if stale {
        format!("The {lexicon} word map is out of date, so it's being built again.")
    } else {
        format!("Building the {lexicon} word map.")
    };
    let size = wordmap_size_text(lexicon);
    let (room, delete) = if web {
        (
            "of this browser's storage",
            "Analysis waits until it's built. It stays in this browser's storage until the \
             site's data is cleared.",
        )
    } else {
        (
            "of disk space",
            "To delete a word map, open MAGPIEdx ▸ Lexicons… and choose Delete word map from \
             the ⋯ menu at the end of its lexicon's row.",
        )
    };
    format!(
        "{what} It makes move generation and sims {WORDMAP_SPEEDUP}, and takes {size} \
         {room}. {delete} To stop word maps from being built by themselves, turn off \
         Settings ▸ Lookup tables ▸ Build word maps automatically."
    )
}

impl AppState {
    /// The engine's config, with the table settings (D13).
    pub(crate) fn engine_config(&self) -> magpie_client::types::EngineConfig {
        let mut config = crate::platform::engine_config();
        if !crate::platform::WEB && self.settings.read().rack_info_table {
            config.budget.rack_info_table = magpie_client::types::TablePolicy::Auto;
        }
        config.budget.opening_book = !crate::platform::WEB && self.settings.read().opening_book;
        config.budget.pool_shift = self.settings.read().pool_shift;
        if crate::platform::WEB && self.settings.read().web_wordmaps {
            config.budget.wordmap = magpie_client::types::TablePolicy::Auto;
        }
        if !crate::platform::WEB {
            config.budget.wordmap = if self.settings.read().wordmaps {
                magpie_client::types::TablePolicy::On
            } else {
                magpie_client::types::TablePolicy::Off
            };
        }
        let threads = self.settings.read().threads;
        if threads > 0 {
            config.budget.threads = threads;
        }
        config
    }

    /// Sets how many threads the engine uses (0: the device's budget), in
    /// the running engine too.
    pub fn set_threads(mut self, threads: u32) {
        self.settings.write().threads = threads;
        self.reconfigure();
    }

    /// Turns the browser's word maps on or off (D3), in the running engine
    /// too, and lists the lexica again to show which have one; on, the game
    /// shown's is built if it isn't.
    pub fn set_web_wordmaps(mut self, on: bool) {
        self.settings.write().web_wordmaps = on;
        let Some(engine) = self.engine() else { return };
        let budget = self.engine_config().budget;
        spawn_forever(async move {
            if let Err(error) = engine.configure(&budget).await {
                self.report(error);
            }
            self.refresh_lexica().await;
            if on {
                self.build_shown_games_wordmap();
            }
        });
    }

    /// Turns building word maps by themselves on or off; on, the game
    /// shown's is built if it isn't.
    pub fn set_build_wordmaps(mut self, on: bool) {
        self.settings.write().build_wordmaps = on;
        if on {
            self.build_shown_games_wordmap();
        }
    }

    fn build_shown_games_wordmap(self) {
        let lexicon = self
            .record
            .peek()
            .as_ref()
            .map(|record| record.lexicon.clone());
        if let Some(lexicon) = lexicon {
            self.build_missing_wordmap(&lexicon);
        }
    }

    /// With Build word maps automatically on and word maps used, a game
    /// started, opened or shown in `lexicon` builds its word map when it has
    /// none (one deleted too) or one out of date, saying so, every time,
    /// even after a build stopped or failed. While another table builds, it
    /// waits for that build to end (the last such game's lexicon).
    pub(crate) fn build_missing_wordmap(mut self, lexicon: &str) {
        let web = crate::platform::WEB;
        {
            let settings = self.settings.peek();
            let used = if web {
                settings.web_wordmaps
            } else {
                settings.wordmaps
            };
            if !settings.build_wordmaps || !used {
                return;
            }
        }
        if self.engine().is_none() {
            return;
        }
        let Some(known) = self
            .lexica
            .peek()
            .iter()
            .find(|known| known.name == lexicon)
            .cloned()
        else {
            return;
        };
        let stale = !web && known.has_wordmap && wordmap_is_stale(lexicon);
        if !known.wordmap_supported || (known.has_wordmap && !stale) {
            return;
        }
        let running = self
            .wordmap_build
            .peek()
            .as_ref()
            .map(|build| build.lexicon == lexicon && build.table != "rit");
        match running {
            Some(true) => return,
            Some(false) => {
                self.wordmap_pending.set(Some(lexicon.to_string()));
                return;
            }
            None => {}
        }
        self.note_wordmap_build(lexicon, wordmap_build_note(lexicon, stale, web));
        self.start_table_build(lexicon.to_string(), false, false);
    }

    /// Builds the word map a game started while another table was building
    /// waits for, if it still needs one.
    fn build_pending_wordmap(mut self) {
        let pending = self.wordmap_pending.peek().clone();
        if let Some(lexicon) = pending {
            self.wordmap_pending.set(None);
            self.build_missing_wordmap(&lexicon);
        }
    }

    /// A word map build that was running when the page last closed may have
    /// stopped it, out of memory: word maps go off, and the user is told.
    pub(crate) fn check_wordmap_build_crash(mut self) {
        if !crate::platform::WEB {
            return;
        }
        let building = crate::platform::load_text(WORDMAP_BUILD_FILE).unwrap_or_default();
        if building.is_empty() {
            return;
        }
        crate::platform::save_text(WORDMAP_BUILD_FILE, "");
        if self.settings.read().web_wordmaps {
            self.settings.write().web_wordmaps = false;
            self.report(format!(
                "The page stopped while building the {building} word map, so word maps are off. \
                 This device may not have the memory for them."
            ));
        }
    }

    /// Turns the rack info table on or off (D13), in the running engine too.
    pub fn set_rack_info_table(mut self, on: bool) {
        self.settings.write().rack_info_table = on;
        self.reconfigure();
    }

    /// Turns the desktop's word maps on or off, in the running engine too;
    /// on, the game shown's is built if it isn't.
    pub fn set_wordmaps(mut self, on: bool) {
        self.settings.write().wordmaps = on;
        self.reconfigure();
        if on {
            self.build_shown_games_wordmap();
        }
    }

    /// Turns the opening book on or off (D20), in the running engine too.
    pub fn set_opening_book(mut self, on: bool) {
        self.settings.write().opening_book = on;
        self.reconfigure();
    }

    /// Sets how leaves are valued for the unseen tiles (-poolshift), in
    /// the running engine too: Moves and sims from then on use it.
    pub fn set_pool_shift(mut self, pool_shift: magpie_client::types::PoolShift) {
        self.settings.write().pool_shift = pool_shift;
        self.reconfigure();
    }

    /// Gives the running engine the settings' budget.
    pub(crate) fn reconfigure(self) {
        let Some(engine) = self.engine() else { return };
        let budget = self.engine_config().budget;
        spawn_forever(async move {
            if let Err(error) = engine.configure(&budget).await {
                self.report(error);
            }
        });
    }

    /// Downloads a lexicon's files into the user data folder, then lists
    /// the lexica again. One download at a time.
    pub fn download_lexicon(self, name: String) {
        let files = manifest().files_for(&name);
        self.download_files(name, files, false);
    }

    /// Update: downloads the files of a lexicon that MAGPIE-DATA's latest
    /// release has other contents for than the app has. The engine keeps
    /// the old ones it has loaded until it loads the lexicon again.
    pub fn update_lexicon(self, name: String) {
        let files = changed_files(&name);
        self.download_files(name, files, true);
    }

    fn download_files(self, name: String, files: Vec<DataFile>, update: bool) {
        self.start_download(name, files, update, false);
    }

    /// Puts in place, without downloading, the files of the downloaded
    /// lexica whose contents the app has at another path: after a new
    /// release lists a file one lexicon shares with another the app has.
    /// Says nothing, and waits for the next chance while a download runs.
    pub(crate) fn place_shared_files(self) {
        let files = shared_placements(&manifest(), &installed(), None, &[]);
        self.start_download(String::new(), files, false, true);
    }

    /// Downloads `files`, and with them, unless `quiet`, the files of the
    /// other downloaded lexica that share their contents
    /// (shared_placements).
    fn start_download(mut self, name: String, mut files: Vec<DataFile>, update: bool, quiet: bool) {
        let Some(engine) = self.engine() else { return };
        if self.download.read().is_some() || files.is_empty() {
            return;
        }
        let manifest = manifest();
        if !quiet {
            let shared = shared_placements(&manifest, &installed(), Some(&name), &files);
            files.extend(shared);
        }
        let bytes = files.iter().map(|file| file.bytes).sum();
        self.download.set(Some(Download {
            lexicon: name.clone(),
            book: false,
            status: DownloadStatus {
                files: files.len() as u32,
                bytes,
                ..DownloadStatus::default()
            },
        }));
        let installs: Vec<(String, String)> = files
            .iter()
            .map(|file| (file.path.clone(), file.sha256.clone()))
            .collect();
        spawn_forever(async move {
            let started = engine.download(&manifest.base_url, files).await;
            let done = Installs {
                files: installs,
                tag: manifest.tag.clone(),
                update,
                quiet,
            };
            self.follow_download(engine, started, name, done).await;
        });
    }

    /// Downloads a lexicon's opening book (D20) into the user data folder,
    /// or a newer one in place of the one there.
    pub fn download_book(mut self, lexicon: String) {
        let Some(engine) = self.engine() else { return };
        let Some(book) = opening_book(&lexicon) else {
            return;
        };
        if self.download.read().is_some() {
            return;
        }
        self.download.set(Some(Download {
            lexicon: lexicon.clone(),
            book: true,
            status: DownloadStatus::default(),
        }));
        let request = BookDownload {
            url: book.url(),
            gz_sha256: book.gz_sha256.clone(),
            sha256: book.sha256.clone(),
            lexicon: lexicon.clone(),
            bytes: book.gz_bytes,
        };
        let done = Installs {
            files: vec![(book_path(&lexicon), book.sha256.clone())],
            tag: book.tag.clone(),
            update: false,
            quiet: false,
        };
        spawn_forever(async move {
            let started = engine.download_book(request).await;
            self.follow_download(engine, started, format!("the {lexicon} opening book"), done)
                .await;
        });
    }

    /// Follows the download started, reports how it ended, and, when it
    /// finished, records what it installed and lists the lexica again.
    async fn follow_download(
        mut self,
        engine: magpie_client::Engine,
        started: Result<(), magpie_client::types::EngineError>,
        name: String,
        installs: Installs,
    ) {
        if let Err(error) = started {
            self.download.set(None);
            if !installs.quiet {
                self.report(format!("Couldn't download {name}: {error}"));
            }
            return;
        }
        {
            let status = loop {
                crate::platform::sleep_ms(DOWNLOAD_POLL_MS).await;
                match engine.download_status().await {
                    Ok(Some(status)) if status.finished => break Ok(status),
                    Ok(Some(status)) => {
                        if let Some(download) = self.download.write().as_mut() {
                            download.status = status;
                        }
                    }
                    Ok(None) => break Err("the engine lost the download".to_string()),
                    Err(error) => break Err(error.to_string()),
                }
            };
            self.download.set(None);
            match status {
                Ok(DownloadStatus {
                    download_error: Some(error),
                    ..
                }) => {
                    if !error.contains("cancelled") && !installs.quiet {
                        self.report(format!("Couldn't download {name}: {error}"));
                    }
                }
                Ok(_) if installs.quiet => {
                    record_installed(&installs.files, &installs.tag);
                    self.refresh_lexica().await;
                }
                Ok(_) => {
                    record_installed(&installs.files, &installs.tag);
                    // Its word map is built when a game is shown in it
                    // (build_missing_wordmap), not now; a changed word
                    // graph makes the one it has out of date, built again
                    // the same way.
                    self.refresh_lexica().await;
                    let mut ready = name.clone();
                    if let Some(first) = ready.get_mut(0..1) {
                        first.make_ascii_uppercase();
                    }
                    if installs.update {
                        self.note(format!(
                            "{ready} is up to date with MAGPIE-DATA's {}. A game already open \
                             in it uses the new files once MAGPIEdx restarts.",
                            installs.tag
                        ));
                    } else {
                        self.note(format!("{ready} is ready."));
                    }
                }
                Err(error) if !installs.quiet => {
                    self.report(format!("Couldn't download {name}: {error}"));
                }
                Err(_) => {}
            }
        }
    }

    /// Fetches MAGPIE-DATA's latest manifest unless the app has had it
    /// within `interval_ms`: at startup once a day (DAY_MS), and when the
    /// Lexicons window opens once an hour (HOUR_MS). A manifest the app
    /// reads lists new editions and offers updates; failing to fetch one
    /// (offline) leaves the one the app has, saying nothing. On the web the
    /// worker answers with the manifest of the data the site serves, read
    /// on each visit, since a deploy may change it.
    pub(crate) fn check_data_manifest(mut self, interval_ms: f64) {
        let interval_ms = if crate::platform::WEB {
            0.0
        } else {
            interval_ms
        };
        let now = crate::platform::now_ms();
        let fetched = crate::platform::load_text(MANIFEST_FETCHED_FILE)
            .and_then(|text| text.trim().parse::<f64>().ok())
            .unwrap_or(0.0);
        let Ok(mut attempted) = LAST_ATTEMPT_MS.lock() else {
            return;
        };
        if now - fetched.max(*attempted) < interval_ms {
            return;
        }
        *attempted = now;
        drop(attempted);
        let Some(engine) = self.engine() else { return };
        spawn_forever(async move {
            if engine
                .fetch_manifest(LATEST_DATA_MANIFEST_URL)
                .await
                .is_err()
            {
                return;
            }
            for _ in 0..MANIFEST_POLLS {
                crate::platform::sleep_ms(MANIFEST_POLL_MS).await;
                let Ok(Some(status)) = engine.manifest_status().await else {
                    return;
                };
                if !status.finished {
                    continue;
                }
                let Some(value) = status.manifest else { return };
                if take_fetched_manifest(value) {
                    crate::platform::save_text(MANIFEST_FETCHED_FILE, &now.to_string());
                    *self.manifest_revision.write() += 1;
                    if !crate::platform::WEB {
                        self.place_shared_files();
                    }
                }
                return;
            }
        });
    }

    /// At startup, at most once a day.
    pub(crate) fn check_data_manifest_at_startup(self) {
        self.check_data_manifest(DAY_MS);
    }

    /// Builds a lexicon's word map, or with `rack_info_table` its rack info
    /// table (desktop), then lists the lexica again and says it's ready. A
    /// word map built here is built again by itself when out of date.
    pub fn build_table(self, name: String, rack_info_table: bool) {
        self.start_table_build(name, rack_info_table, true);
    }

    /// As `build_table`, saying the table is ready when `announce`: a word
    /// map building by itself said so as it started.
    fn start_table_build(mut self, name: String, rack_info_table: bool, announce: bool) {
        let Some(engine) = self.engine() else { return };
        if self.wordmap_build.read().is_some() {
            return;
        }
        let what = if rack_info_table {
            "rack info table"
        } else {
            "word map"
        };
        self.wordmap_build.set(Some(WordmapStatus {
            lexicon: name.clone(),
            table: if rack_info_table { "rit" } else { "wordmap" }.into(),
            ..WordmapStatus::default()
        }));
        if crate::platform::WEB {
            crate::platform::save_text(WORDMAP_BUILD_FILE, &name);
        }
        spawn_forever(async move {
            let started = if rack_info_table {
                engine.build_rack_info_table(&name).await
            } else {
                engine.build_wordmap(&name).await
            };
            if let Err(error) = started {
                self.wordmap_build.set(None);
                if crate::platform::WEB {
                    crate::platform::save_text(WORDMAP_BUILD_FILE, "");
                }
                if !rack_info_table {
                    self.end_wordmap_build_note(&name, false);
                }
                self.report(format!("Couldn't build the {name} {what}: {error}"));
                self.build_pending_wordmap();
                return;
            }
            let status = loop {
                crate::platform::sleep_ms(DOWNLOAD_POLL_MS).await;
                match engine.wordmap_status().await {
                    Ok(Some(status)) if status.finished => break Ok(status),
                    Ok(Some(status)) => self.wordmap_build.set(Some(status)),
                    Ok(None) => break Err("the engine lost the build".to_string()),
                    Err(error) => break Err(error.to_string()),
                }
            };
            self.wordmap_build.set(None);
            if crate::platform::WEB {
                crate::platform::save_text(WORDMAP_BUILD_FILE, "");
            }
            match status {
                Ok(WordmapStatus {
                    build_error: Some(error),
                    ..
                }) => {
                    if !rack_info_table {
                        self.end_wordmap_build_note(&name, false);
                    }
                    if !error.contains("cancelled") {
                        self.report(format!("Couldn't build the {name} {what}: {error}"));
                    }
                }
                Ok(_) => {
                    if let (false, Some(sha256)) = (rack_info_table, kwg_sha256(&name)) {
                        let mut built = built_wordmaps();
                        built.insert(name.clone(), sha256);
                        if let Ok(text) = serde_json::to_string(&built) {
                            crate::platform::save_text(WORDMAPS_FILE, &text);
                        }
                    }
                    self.refresh_lexica().await;
                    // The note following the build says it's built once
                    // the lexica say the word map is there.
                    if !rack_info_table {
                        self.end_wordmap_build_note(&name, true);
                    }
                    if announce {
                        self.note(format!("The {name} {what} is ready."));
                    }
                }
                Err(error) => {
                    if !rack_info_table {
                        self.end_wordmap_build_note(&name, false);
                    }
                    self.report(format!("Couldn't build the {name} {what}: {error}"));
                }
            }
            self.build_pending_wordmap();
        });
    }

    pub fn cancel_wordmap(self) {
        let Some(engine) = self.engine() else { return };
        spawn_forever(async move {
            let _ = engine.cancel_wordmap().await;
        });
    }

    pub fn cancel_download(self) {
        let Some(engine) = self.engine() else { return };
        spawn_forever(async move {
            let _ = engine.cancel_download().await;
        });
    }

    /// Builds the lexicon `name` from the word list at `source` (desktop),
    /// in `distribution`'s language, playing with `leaves`' leaves, then
    /// lists the lexica again.
    pub fn import_lexicon(
        mut self,
        name: String,
        distribution: String,
        source: String,
        leaves: String,
    ) {
        let Some(engine) = self.engine() else { return };
        if *self.lexicon_import.peek() {
            return;
        }
        self.lexicon_import.set(true);
        spawn_forever(async move {
            let imported = engine
                .import_lexicon(&name, &distribution, &source, &leaves)
                .await;
            self.lexicon_import.set(false);
            match imported {
                Ok(words) => {
                    self.refresh_lexica().await;
                    self.note(format!(
                        "Imported {name}: {words} words, with the {leaves} leaves."
                    ));
                }
                Err(error) => self.report(error),
            }
        });
    }

    /// Removes a lexicon's files of `kind` from the user data folder
    /// (desktop), then lists the lexica again.
    pub fn remove_lexicon_file(self, lexicon: String, kind: LexiconFile) {
        self.remove_lexicon_files(lexicon, &[kind]);
    }

    /// Removes all of a lexicon's files from the user data folder, and its
    /// definitions: a downloaded lexicon goes, and can be downloaded again.
    pub fn remove_all_lexicon_files(self, lexicon: String) {
        crate::definitions::remove(&lexicon);
        self.remove_lexicon_files(lexicon, &LexiconFile::ALL);
    }

    fn remove_lexicon_files(self, lexicon: String, kinds: &[LexiconFile]) {
        if self.download.read().is_some() || self.wordmap_build.read().is_some() {
            return;
        }
        let kinds = kinds.to_vec();
        spawn_forever(async move {
            // The engine lets go of the tables it holds first: a file still
            // mapped keeps its space once deleted, and on Windows can't be.
            if !crate::platform::WEB {
                if let Some(engine) = self.engine() {
                    if let Err(error) = engine.release_tables().await {
                        self.report(format!("Couldn't delete {lexicon}'s files: {error}"));
                        return;
                    }
                }
            }
            self.delete_lexicon_files(lexicon, &kinds).await;
        });
    }

    async fn delete_lexicon_files(self, lexicon: String, kinds: &[LexiconFile]) {
        for kind in kinds {
            if let Err(error) = crate::platform::lexicon_files::remove(&lexicon, *kind) {
                self.report(error);
                break;
            }
            // What's left of it is what it was bundled with, if anything.
            let deleted: Vec<String> = match kind {
                LexiconFile::Lexicon => manifest()
                    .lexicon(&lexicon)
                    .map(|entry| entry.files.iter().map(|file| file.path.clone()).collect())
                    .unwrap_or_default(),
                LexiconFile::OpeningBook => vec![book_path(&lexicon)],
                LexiconFile::Wordmap | LexiconFile::RackInfoTable => Vec::new(),
            };
            forget_installed(&deleted);
        }
        // A word map built again is checked anew against its word graph.
        if kinds
            .iter()
            .any(|kind| matches!(kind, LexiconFile::Wordmap | LexiconFile::Lexicon))
        {
            let mut built = built_wordmaps();
            if built.remove(&lexicon).is_some() {
                if let Ok(text) = serde_json::to_string(&built) {
                    crate::platform::save_text(WORDMAPS_FILE, &text);
                }
            }
        }
        self.refresh_lexica().await;
    }

    /// Lists the lexica the engine has data for again, and starts a game if
    /// there was none for want of a lexicon (first run).
    pub async fn refresh_lexica(mut self) {
        let Some(engine) = self.engine() else { return };
        match engine.lexica().await {
            Ok(lexica) => {
                let preferred = self.settings.read().lexicon.clone();
                if !lexica.iter().any(|lexicon| lexicon.name == preferred) {
                    if let Some(first) = lexica.first() {
                        self.settings.write().lexicon = first.name.clone();
                    }
                }
                let first_lexicon = self.lexica.read().is_empty() && !lexica.is_empty();
                self.lexica.set(lexica);
                self.fetch_missing_definitions();
                // The game left open last time comes back (or stays in a
                // tab of its own when it doesn't open), else a new one.
                if first_lexicon && self.record.read().is_none() {
                    self.restore_or_new_game();
                }
            }
            Err(error) => self.report(error),
        }
    }

    /// Removes every downloaded lexicon and built table (D45).
    pub fn remove_downloaded_data(self) {
        if self.download.read().is_some() || self.wordmap_build.read().is_some() {
            return;
        }
        spawn_forever(async move {
            // As for one lexicon's files: the engine lets go of its tables
            // first, so deleting them frees their space.
            if let Some(engine) = self.engine() {
                if let Err(error) = engine.release_tables().await {
                    self.report(format!("Couldn't delete the downloaded data: {error}"));
                    return;
                }
            }
            if let Err(error) = crate::platform::remove_downloaded_data() {
                self.report(error);
            }
            crate::platform::save_text(WORDMAPS_FILE, "{}");
            save_installed(&Installed::default());
            self.refresh_lexica().await;
        });
    }

    /// Opens the Lexicons window.
    pub fn open_lexicons(mut self) {
        self.dialog.set(Some(Dialog::Lexicons));
    }

    /// With no lexicon to play in (a first run with no data), the Lexicons
    /// view opens to get one.
    pub(crate) fn offer_first_lexicon(mut self) {
        self.dialog.set(Some(Dialog::Lexicons));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn current_editions_come_first() {
        let (current, older) = current_and_older_in(
            built_in_manifest(),
            [
                "TWL06", "OSPS49", "CSW21", "NWL23", "CSW24", "RD29", "CSW07",
            ],
        );
        assert_eq!(current, ["CSW24", "NWL23", "RD29", "OSPS49"]);
        assert_eq!(older, ["CSW07", "CSW21", "TWL06"]);
    }

    #[test]
    fn known_lists_are_described_by_name() {
        assert_eq!(description("WOW24", "english"), "WGPO Official Words 2024");
        assert_eq!(description("NWL23", "english"), "NASPA Word List 2023");
        assert_eq!(description("FRA20", "french"), "French");
    }

    #[test]
    fn word_map_sizes_round_to_ten_mb() {
        assert_eq!(wordmap_size_text("CSW24"), "about 180 MB");
        assert_eq!(wordmap_size_text("OSW1"), "about 50 MB");
        assert_eq!(wordmap_size_text("DSW25"), "about 520 MB");
        assert_eq!(wordmap_size_text("MINE"), "a few hundred MB");
    }

    #[test]
    fn every_downloadable_word_map_has_a_size() {
        for lexicon in &manifest().lexica {
            let measured = WORDMAP_MB.iter().any(|(name, _)| *name == lexicon.name);
            assert_eq!(measured, lexicon.name != "OSPS49", "{}", lexicon.name);
        }
    }

    #[test]
    fn the_build_note_says_size_speed_and_setting() {
        let note = wordmap_build_note("NWL23", false, false);
        assert!(note.starts_with("Building the NWL23 word map."), "{note}");
        assert!(note.contains("about 3 times as fast"), "{note}");
        assert!(note.contains("about 130 MB of disk space"), "{note}");
        assert!(!note.contains("analysis runs without it"), "{note}");
        assert!(
            note.contains("MAGPIEdx ▸ Lexicons… and choose Delete word map"),
            "{note}"
        );
        assert!(
            note.contains("Settings ▸ Lookup tables ▸ Build word maps automatically"),
            "{note}"
        );
        let web = wordmap_build_note("CSW24", true, true);
        assert!(
            web.starts_with("The CSW24 word map is out of date"),
            "{web}"
        );
        assert!(
            web.contains("about 180 MB of this browser's storage"),
            "{web}"
        );
        assert!(web.contains("Analysis waits"), "{web}");
    }

    #[test]
    fn the_built_in_manifest_lists_the_current_editions_first() {
        let current: Vec<&str> = built_in_manifest()
            .lexica
            .iter()
            .filter(|lexicon| lexicon.current)
            .map(|lexicon| lexicon.name.as_str())
            .collect();
        assert_eq!(
            current,
            ["CSW24", "NWL23", "WOW24", "FRA20", "DISC2", "RD29", "DSW25", "OSPS49"]
        );
    }

    /// The built-in manifest with a new edition, CSW27, in place of CSW24
    /// as current, its leaves changed, from a later release.
    fn with_new_edition() -> DataManifest {
        let mut manifest = built_in_manifest().clone();
        manifest.tag = "data-20991231".into();
        let csw24 = manifest
            .lexica
            .iter_mut()
            .find(|lexicon| lexicon.name == "CSW24")
            .unwrap();
        csw24.current = false;
        let mut csw27 = csw24.clone();
        for file in &mut csw24.files {
            if file.path == "lexica/CSW24.klv2" {
                file.sha256 = "0".repeat(64);
            }
        }
        csw27.name = "CSW27".into();
        csw27.current = true;
        for file in &mut csw27.files {
            file.path = file.path.replace("CSW24", "CSW27");
        }
        manifest.lexica.insert(0, csw27);
        manifest
    }

    #[test]
    fn a_fetched_manifest_replaces_the_built_in_one() {
        let fetched = Arc::new(with_new_edition());
        let used = newer_manifest(Some(fetched.clone()), built_in_manifest());
        assert!(used.lexicon("CSW27").is_some());
        // The built-in one, of a later release than the one fetched, wins.
        let mut later = built_in_manifest().clone();
        later.tag = "data-21000101".into();
        assert_eq!(newer_manifest(Some(fetched), &later).tag, "data-21000101");
        assert_eq!(newer_manifest(None, &later).tag, "data-21000101");
        assert!(is_later_release("data-20270115-2", "data-20270115"));
        assert!(!is_later_release("data-20260925", "data-20270115"));
    }

    #[test]
    fn a_manifest_of_an_unknown_format_or_unreadable_is_ignored() {
        let mut value = serde_json::to_value(with_new_edition()).unwrap();
        assert!(matches!(classify_fetched(value.clone()), Fetched::Use(_)));
        value["format"] = serde_json::json!(magpie_client::types::DATA_MANIFEST_FORMAT + 1);
        assert_eq!(classify_fetched(value.clone()), Fetched::NeedsNewerApp);
        value["format"] = serde_json::json!(magpie_client::types::DATA_MANIFEST_FORMAT);
        value["lexica"][0]["files"] = serde_json::json!("not a list");
        assert_eq!(classify_fetched(value), Fetched::Ignore);
        assert_eq!(
            classify_fetched(serde_json::json!("not json")),
            Fetched::Ignore
        );
    }

    #[test]
    fn the_current_and_older_split_follows_current() {
        let (current, older) =
            current_and_older_in(&with_new_edition(), ["CSW24", "NWL23", "CSW27", "MINE"]);
        assert_eq!(current, ["CSW27", "NWL23"]);
        assert_eq!(older, ["CSW24", "MINE"]);
    }

    #[test]
    fn a_changed_manifest_marks_exactly_the_changed_lexica_for_update() {
        let built_in = built_in_manifest();
        // Installed from the built-in manifest's release, as the app records.
        let mut installed = Installed::default();
        for file in built_in.all_files() {
            installed.files.insert(
                file.path.clone(),
                InstalledFile {
                    sha256: file.sha256.clone(),
                    tag: built_in.tag.clone(),
                },
            );
        }
        let newer = with_new_edition();
        let changed = changed_files_in(&newer, &installed, "CSW24");
        let paths: Vec<&str> = changed.iter().map(|file| file.path.as_str()).collect();
        assert_eq!(paths, ["lexica/CSW24.klv2"]);
        for lexicon in &built_in.lexica {
            if lexicon.name != "CSW24" {
                assert!(
                    changed_files_in(&newer, &installed, &lexicon.name).is_empty(),
                    "{}",
                    lexicon.name
                );
            }
        }
        // The new edition's files aren't installed at all.
        assert!(!changed_files_in(&newer, &installed, "CSW27").is_empty());
    }

    /// NWL23 and CSW24 sharing one file, as a release lists the belief
    /// networks every English lexicon uses: NWL23's word graph and the
    /// shared file installed, and CSW24's word graph alone.
    fn sharing() -> (DataManifest, Installed) {
        let mut manifest = built_in_manifest().clone();
        let shared = |path: &str| DataFile {
            path: path.into(),
            source: "lexica__NWL23.belief".into(),
            sha256: "b".repeat(64),
            bytes: 15_000_000,
        };
        for lexicon in &mut manifest.lexica {
            if lexicon.name == "NWL23" || lexicon.name == "CSW24" {
                lexicon
                    .files
                    .push(shared(&format!("lexica/{}.belief", lexicon.name)));
            }
        }
        let mut installed = Installed::default();
        let mut install = |path: &str, sha256: &str| {
            installed.files.insert(
                path.into(),
                InstalledFile {
                    sha256: sha256.into(),
                    tag: manifest.tag.clone(),
                },
            );
        };
        for name in ["NWL23", "CSW24"] {
            let kwg = manifest
                .lexicon(name)
                .unwrap()
                .files
                .iter()
                .find(|file| file.path.ends_with(".kwg"))
                .unwrap()
                .clone();
            install(&kwg.path, &kwg.sha256);
        }
        install("lexica/NWL23.belief", &"b".repeat(64));
        (manifest, installed)
    }

    #[test]
    fn a_shared_file_downloaded_for_one_lexicon_is_placed_for_the_others() {
        let (manifest, installed) = sharing();
        let placed = shared_placements(&manifest, &installed, None, &[]);
        let paths: Vec<&str> = placed.iter().map(|file| file.path.as_str()).collect();
        assert_eq!(paths, ["lexica/CSW24.belief"]);
        // A download of CSW24 brings it itself.
        assert!(shared_placements(&manifest, &installed, Some("CSW24"), &[]).is_empty());
        // A lexicon the app hasn't downloaded gets nothing placed.
        let mut without_csw24 = installed.clone();
        without_csw24
            .files
            .retain(|path, _| !path.contains("CSW24"));
        assert!(shared_placements(&manifest, &without_csw24, None, &[]).is_empty());
        // Contents a download brings are placed for the others with it.
        let mut without_belief = installed.clone();
        without_belief.files.remove("lexica/NWL23.belief");
        let coming = manifest.lexicon("NWL23").unwrap().files.clone();
        let placed = shared_placements(&manifest, &without_belief, Some("NWL23"), &coming);
        let paths: Vec<&str> = placed.iter().map(|file| file.path.as_str()).collect();
        assert_eq!(paths, ["lexica/CSW24.belief"]);
    }

    #[test]
    fn contents_the_app_has_are_not_counted_in_what_a_download_fetches() {
        let (manifest, _) = sharing();
        let held = BTreeSet::from(["b".repeat(64)]);
        let files = manifest.files_for("CSW24");
        let all: u64 = files.iter().map(|file| file.bytes).sum();
        assert_eq!(new_bytes(&files, &BTreeSet::new()), all);
        assert_eq!(new_bytes(&files, &held), all - 15_000_000);
        // Two files with the same contents in one download count once.
        let twice = [files[0].clone(), files[0].clone()];
        assert_eq!(new_bytes(&twice, &BTreeSet::new()), files[0].bytes);
    }

    #[test]
    fn a_new_editions_word_map_is_sized_as_its_lists_newest() {
        assert_eq!(wordmap_size_text("CSW27"), "about 180 MB");
        assert_eq!(wordmap_size_text("TWL26"), "about 120 MB");
        assert_eq!(wordmap_size_text("OSPS50"), "a few hundred MB");
        assert_eq!(family("OSWI"), "OSWI");
    }
}
