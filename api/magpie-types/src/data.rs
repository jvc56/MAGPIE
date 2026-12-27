//! MAGPIE's data, as a MAGPIE-DATA release's `manifest.json` lists it: the
//! release's tag, its tarball, and each lexicon's files, whether it is a
//! current edition, its definitions and its opening book. The desktop app
//! reads the latest release's at run time, so new editions reach it with no
//! new MAGPIE; the one built into the app is used until it has one.

use serde::{Deserialize, Serialize};

/// The manifest format this MAGPIE reads, as the engine's `data fetch`
/// does (DATA_FETCH_FORMAT). A manifest of another format is ignored.
pub const DATA_MANIFEST_FORMAT: u32 = 1;

/// MAGPIE-DATA's releases: the latest's manifest, and where a release's
/// files are (`<DATA_RELEASES_URL>/<tag>/<file>`).
pub const LATEST_DATA_MANIFEST_URL: &str =
    "https://github.com/jvc56/MAGPIE-DATA/releases/latest/download/manifest.json";
pub const DATA_RELEASES_URL: &str = "https://github.com/jvc56/MAGPIE-DATA/releases/download";

/// One file: where it goes under the data folder, where it is under the
/// manifest's base URL, and what it holds.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct DataFile {
    pub path: String,
    pub source: String,
    pub sha256: String,
    pub bytes: u64,
}

/// A release's data tarball, which `data fetch` downloads.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct Tarball {
    pub source: String,
    pub sha256: String,
    pub bytes: u64,
}

/// A lexicon's opening book (D20): a gzipped `.obk` attached to a
/// MAGPIE-DATA release of its own, checked before and after it is unpacked.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ManifestBook {
    pub tag: String,
    pub source: String,
    pub gz_sha256: String,
    pub gz_bytes: u64,
    pub sha256: String,
    /// The unpacked book's size, which the download needs on disk.
    pub bytes: u64,
}

impl ManifestBook {
    pub fn url(&self) -> String {
        format!("{DATA_RELEASES_URL}/{}/{}", self.tag, self.source)
    }
}

/// A lexicon's own files, and what the app shows of it.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct ManifestLexicon {
    pub name: String,
    pub distribution: String,
    /// Whether it is its list's current edition, listed before the older
    /// ones (D53).
    #[serde(default)]
    pub current: bool,
    /// The lexicon whose definitions it has (`defs/<name>.tsv`), if any.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub definitions: Option<String>,
    pub files: Vec<DataFile>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub book: Option<ManifestBook>,
}

#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DataManifest {
    pub format: u32,
    pub tag: String,
    pub base_url: String,
    #[serde(default)]
    pub tarball: Tarball,
    /// What every game needs.
    pub common: Vec<DataFile>,
    /// Each letter distribution's files, by name.
    pub distributions: std::collections::BTreeMap<String, Vec<DataFile>>,
    /// In the order lists show the current editions in.
    pub lexica: Vec<ManifestLexicon>,
}

/// Why a manifest can't be used.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum ManifestError {
    /// Of a format newer than this MAGPIE reads: a newer MAGPIE is needed.
    NewerFormat(u32),
    /// Of an older format, or not a manifest at all.
    Unreadable(String),
}

impl std::fmt::Display for ManifestError {
    fn fmt(&self, formatter: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            ManifestError::NewerFormat(format) => write!(
                formatter,
                "the data manifest is format {format}, newer than this MAGPIE reads \
                 ({DATA_MANIFEST_FORMAT})"
            ),
            ManifestError::Unreadable(why) => write!(formatter, "the data manifest {why}"),
        }
    }
}

impl DataManifest {
    /// A manifest of the format this MAGPIE reads, every entry of it read.
    pub fn from_value(value: serde_json::Value) -> Result<DataManifest, ManifestError> {
        let format = value.get("format").and_then(serde_json::Value::as_u64);
        match format {
            None => {
                return Err(ManifestError::Unreadable(
                    "has no format: it isn't a MAGPIE data manifest".into(),
                ))
            }
            Some(format) if format > u64::from(DATA_MANIFEST_FORMAT) => {
                return Err(ManifestError::NewerFormat(
                    u32::try_from(format).unwrap_or(u32::MAX),
                ))
            }
            Some(format) if format != u64::from(DATA_MANIFEST_FORMAT) => {
                return Err(ManifestError::Unreadable(format!(
                    "is format {format}, which this MAGPIE no longer reads"
                )))
            }
            Some(_) => {}
        }
        serde_json::from_value(value)
            .map_err(|error| ManifestError::Unreadable(format!("doesn't read: {error}")))
    }

    pub fn parse(text: &str) -> Result<DataManifest, ManifestError> {
        let value: serde_json::Value = serde_json::from_str(text)
            .map_err(|error| ManifestError::Unreadable(format!("isn't JSON: {error}")))?;
        DataManifest::from_value(value)
    }

    pub fn lexicon(&self, name: &str) -> Option<&ManifestLexicon> {
        self.lexica.iter().find(|lexicon| lexicon.name == name)
    }

    /// Everything a game in `name` needs: the common files, its
    /// distribution's, and its own.
    pub fn files_for(&self, name: &str) -> Vec<DataFile> {
        let Some(lexicon) = self.lexicon(name) else {
            return Vec::new();
        };
        let mut files = self.common.clone();
        if let Some(distribution) = self.distributions.get(&lexicon.distribution) {
            files.extend(distribution.iter().cloned());
        }
        files.extend(lexicon.files.iter().cloned());
        files
    }

    /// Every file the manifest lists, once.
    pub fn all_files(&self) -> impl Iterator<Item = &DataFile> {
        self.common
            .iter()
            .chain(self.distributions.values().flatten())
            .chain(self.lexica.iter().flat_map(|lexicon| lexicon.files.iter()))
    }
}

/// How the engine's fetch of the latest data manifest is going: the
/// manifest as it came, for the app to check, or why it couldn't.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ManifestStatus {
    pub finished: bool,
    #[serde(default)]
    pub manifest: Option<serde_json::Value>,
    #[serde(default)]
    pub fetch_error: Option<String>,
}

/// An opening book (D20): a gzipped file, checked before and after it is
/// unpacked to `books/<lexicon>.obk`.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BookDownload {
    pub url: String,
    pub gz_sha256: String,
    pub sha256: String,
    pub lexicon: String,
    /// The download's size, when known, for progress; 0 when not.
    pub bytes: u64,
}

/// How the engine's data download is going.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DownloadStatus {
    pub files_done: u32,
    pub files: u32,
    pub bytes_done: u64,
    pub bytes: u64,
    pub finished: bool,
    #[serde(default)]
    pub download_error: Option<String>,
}

/// Where a command line run in the background (`Engine::start_command`)
/// stands: its status message while it runs, as the command line's
/// `status` prints it, and its output once it is done.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CommandStatus {
    pub running: bool,
    #[serde(default)]
    pub status: String,
    #[serde(default)]
    pub output: Option<String>,
}

/// How a run contributing to birdtest (`Engine::start_contributing`)
/// stands.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ContributeStatus {
    pub running: bool,
    /// Why the run ended, unless it was stopped or the server ended it.
    #[serde(default)]
    pub error: Option<String>,
    /// The task it is on; none between tasks.
    #[serde(default)]
    pub task: Option<ContributeTask>,
    /// The tasks submitted and accepted.
    #[serde(default)]
    pub completed: u32,
    /// What is followed, or was last.
    #[serde(default)]
    pub follow: Option<FollowedWork>,
}

#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ContributeTask {
    /// Counted from 1 in this run.
    pub number: u32,
    /// Its job's name.
    pub name: String,
    /// `games`, `game_pairs`, `opening_rack` or `leave_generation`.
    #[serde(rename = "type")]
    pub kind: String,
    /// Its games are played one at a time, by players that search: each can
    /// take minutes, and the one being played can be followed at once.
    #[serde(default)]
    pub one_at_a_time: bool,
}

/// One game, both games of a pair, or one opening rack of a contribute
/// run's, as far as it has got.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct FollowedWork {
    /// Another for each game, pair or rack followed.
    pub id: u64,
    /// The number of its task.
    pub task: u32,
    pub over: bool,
    /// The game, or a pair's two; none for a rack.
    #[serde(default)]
    pub games: Vec<FollowedGame>,
    /// The opening rack, the GCG of the empty board with it, which of its
    /// task's racks it is (from 0) and of how many, and once it is over, its
    /// best plays, the best first.
    #[serde(default)]
    pub rack: Option<String>,
    #[serde(default)]
    pub gcg: String,
    #[serde(default)]
    pub index: u32,
    #[serde(default)]
    pub count: u32,
    #[serde(default)]
    pub moves: Vec<FollowedPlay>,
}

#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct FollowedGame {
    pub gcg: String,
    pub over: bool,
}

/// One of an opening rack's best plays.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct FollowedPlay {
    /// "8D STAINER", "(exch ABC)" or "(Pass)".
    #[serde(rename = "move")]
    pub text: String,
    pub score: i32,
    pub equity: f64,
    /// In percent, when the rack was simmed.
    #[serde(default, rename = "win_percentage")]
    pub win_pct: Option<f64>,
}

/// How the engine's word map build is going. Its stages are the engine's
/// (`wmp_build_stage_t`): the word list, words, blanks, double blanks and
/// indexes, each counted in word-length groups.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct WordmapStatus {
    pub lexicon: String,
    /// `wordmap`.
    #[serde(default)]
    pub table: String,
    pub stage: u32,
    pub completed: u32,
    pub total: u32,
    pub finished: bool,
    #[serde(default)]
    pub build_error: Option<String>,
}

impl WordmapStatus {
    pub const STAGES: u32 = 5;

    /// How far the build has come, from 0 to 1.
    pub fn fraction(&self) -> f64 {
        let within = if self.total > 0 {
            f64::from(self.completed) / f64::from(self.total)
        } else {
            0.0
        };
        ((f64::from(self.stage) + within) / f64::from(Self::STAGES)).min(1.0)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_lexicon_brings_its_distribution_and_the_common_files() {
        let file = |path: &str| DataFile {
            path: path.into(),
            source: path.into(),
            sha256: String::new(),
            bytes: 1,
        };
        let manifest = DataManifest {
            format: DATA_MANIFEST_FORMAT,
            tag: "data-20270115".into(),
            base_url: "u".into(),
            tarball: Tarball::default(),
            common: vec![file("layouts/standard15.txt")],
            distributions: [(
                "english".to_string(),
                vec![file("letterdistributions/english.csv")],
            )]
            .into_iter()
            .collect(),
            lexica: vec![ManifestLexicon {
                name: "CSW24".into(),
                distribution: "english".into(),
                current: true,
                definitions: None,
                files: vec![file("lexica/CSW24.kwg")],
                book: None,
            }],
        };
        let paths: Vec<String> = manifest
            .files_for("CSW24")
            .into_iter()
            .map(|file| file.path)
            .collect();
        assert_eq!(
            paths,
            [
                "layouts/standard15.txt",
                "letterdistributions/english.csv",
                "lexica/CSW24.kwg"
            ]
        );
        assert!(manifest.files_for("NWL23").is_empty());
    }

    #[test]
    fn a_manifest_of_another_format_or_unreadable_is_refused() {
        let manifest = |format: u32| {
            format!(
                r#"{{"format": {format}, "tag": "data-20270115", "baseUrl": "u", "common": [],
                    "distributions": {{}}, "lexica": [{{"name": "CSW27",
                    "distribution": "english", "current": true, "files": []}}]}}"#
            )
        };
        let read = DataManifest::parse(&manifest(DATA_MANIFEST_FORMAT)).unwrap();
        assert_eq!(read.tag, "data-20270115");
        assert!(read.lexica[0].current);
        assert_eq!(
            DataManifest::parse(&manifest(DATA_MANIFEST_FORMAT + 1)),
            Err(ManifestError::NewerFormat(DATA_MANIFEST_FORMAT + 1))
        );
        assert!(matches!(
            DataManifest::parse(&manifest(0)),
            Err(ManifestError::Unreadable(_))
        ));
        // An entry that doesn't read spoils the manifest.
        let spoiled = manifest(DATA_MANIFEST_FORMAT).replace(r#""files": []"#, r#""files": 3"#);
        assert!(matches!(
            DataManifest::parse(&spoiled),
            Err(ManifestError::Unreadable(_))
        ));
        assert!(matches!(
            DataManifest::parse("not json"),
            Err(ManifestError::Unreadable(_))
        ));
    }
}
