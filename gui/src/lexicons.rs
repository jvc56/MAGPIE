//! The Lexicons view's work (D45, D53): which lexica there are, downloading
//! one on desktop, and removing what was downloaded.

use crate::state::{AppState, Dialog};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{BookDownload, DataManifest, DownloadStatus, WordmapStatus};
use std::collections::BTreeMap;
use std::sync::OnceLock;

/// The files each lexicon downloads, pinned to one MAGPIE-DATA commit.
pub fn manifest() -> &'static DataManifest {
    static MANIFEST: OnceLock<DataManifest> = OnceLock::new();
    MANIFEST.get_or_init(|| {
        serde_json::from_str(include_str!("../data-manifest.json"))
            .expect("data-manifest.json is the manifest make_data_manifest.py writes")
    })
}

/// The current edition of each language's list, in the order lists show
/// them (D53); every other lexicon is under "Older lexica".
pub const CURRENT_LEXICA: [&str; 8] = [
    "CSW24", "NWL23", "WOW24", "FRA20", "DISC2", "RD29", "DSW25", "OSPS49",
];

/// `names` as lists show them (D53): the current editions in their order,
/// then the older ones by name.
pub fn current_and_older<'a>(
    names: impl IntoIterator<Item = &'a str>,
) -> (Vec<&'a str>, Vec<&'a str>) {
    let (mut current, mut older): (Vec<&str>, Vec<&str>) = names
        .into_iter()
        .partition(|name| CURRENT_LEXICA.contains(name));
    current.sort_by_key(|name| CURRENT_LEXICA.iter().position(|known| known == name));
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

/// An opening book (D20): a gzipped `.obk` attached to a MAGPIE-DATA
/// release, as `download_data.sh --book` lists them.
pub struct OpeningBook {
    pub lexicon: &'static str,
    pub tag: &'static str,
    pub gz_sha256: &'static str,
    pub sha256: &'static str,
    /// The unpacked book's size, which the download needs on disk.
    pub bytes: u64,
}

pub const OPENING_BOOKS: &[OpeningBook] = &[OpeningBook {
    lexicon: "CSW24",
    tag: "book-CSW24-20261206",
    gz_sha256: "289b870c0ce57d461f2ce67287db8691a058b3f9608c70eb526f522b1ca5eb6d",
    sha256: "009265ae35d60012bf4b49c956391112b1034dd9234d15044a8ee7cd8916f888",
    bytes: 1_300_000_000,
}];

const BOOK_RELEASES: &str = "https://github.com/jvc56/MAGPIE-DATA/releases/download";

pub fn opening_book(lexicon: &str) -> Option<&'static OpeningBook> {
    OPENING_BOOKS.iter().find(|book| book.lexicon == lexicon)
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

/// The SHA-256 the manifest gives a lexicon's KWG.
fn kwg_sha256(lexicon: &str) -> Option<String> {
    let path = format!("lexica/{lexicon}.kwg");
    manifest()
        .lexicon(lexicon)?
        .files
        .iter()
        .find(|file| file.path == path)
        .map(|file| file.sha256.clone())
}

/// Whether the word map the app built for `lexicon` came from another KWG
/// than the one this version pins, so it needs building again.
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

/// The space `lexicon`'s word map takes, as people say it: "about 180 MB",
/// to the nearest 10 MB; a lexicon not measured (one imported) says a few
/// hundred MB.
pub fn wordmap_size_text(lexicon: &str) -> String {
    match WORDMAP_MB.iter().find(|(name, _)| *name == lexicon) {
        Some((_, megabytes)) => {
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
    pub fn download_lexicon(mut self, name: String) {
        let Some(engine) = self.engine() else { return };
        if self.download.read().is_some() {
            return;
        }
        let files = manifest().files_for(&name);
        if files.is_empty() {
            return;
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
        spawn_forever(async move {
            let started = engine.download(&manifest().base_url, files).await;
            self.follow_download(engine, started, name).await;
        });
    }

    /// Downloads a lexicon's opening book (D20) into the user data folder.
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
            url: format!("{BOOK_RELEASES}/{}/{}.obk.gz", book.tag, book.lexicon),
            gz_sha256: book.gz_sha256.into(),
            sha256: book.sha256.into(),
            lexicon: lexicon.clone(),
            bytes: 0,
        };
        spawn_forever(async move {
            let started = engine.download_book(request).await;
            self.follow_download(engine, started, format!("the {lexicon} opening book"))
                .await;
        });
    }

    /// Follows the download started, reports how it ended, and lists the
    /// lexica again when it finished.
    async fn follow_download(
        mut self,
        engine: magpie_client::Engine,
        started: Result<(), magpie_client::types::EngineError>,
        name: String,
    ) {
        if let Err(error) = started {
            self.download.set(None);
            self.report(format!("Couldn't download {name}: {error}"));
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
                    if !error.contains("cancelled") {
                        self.report(format!("Couldn't download {name}: {error}"));
                    }
                }
                Ok(_) => {
                    // Its word map is built when a game is shown in it
                    // (build_missing_wordmap), not now.
                    self.refresh_lexica().await;
                    let mut ready = name.clone();
                    if let Some(first) = ready.get_mut(0..1) {
                        first.make_ascii_uppercase();
                    }
                    self.note(format!("{ready} is ready."));
                }
                Err(error) => self.report(format!("Couldn't download {name}: {error}")),
            }
        }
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
                if first_lexicon && self.record.read().is_none() {
                    self.new_game();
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
        let (current, older) = current_and_older([
            "TWL06", "OSPS49", "CSW21", "NWL23", "CSW24", "RD29", "CSW07",
        ]);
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
    fn the_manifest_has_every_current_edition() {
        for name in CURRENT_LEXICA {
            assert!(manifest().lexicon(name).is_some(), "{name}");
        }
    }
}
