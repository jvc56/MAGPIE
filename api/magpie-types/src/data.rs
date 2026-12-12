//! The data files the desktop app can download, pinned to one MAGPIE-DATA
//! commit (D45), as `gui/scripts/make_data_manifest.py` writes them.

use serde::{Deserialize, Serialize};

/// One file: where it goes under the data folder, where it is under the
/// manifest's base URL, and what it holds.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct DataFile {
    pub path: String,
    pub source: String,
    pub sha256: String,
    pub bytes: u64,
}

/// A lexicon's own files.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct ManifestLexicon {
    pub name: String,
    pub distribution: String,
    pub files: Vec<DataFile>,
}

#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DataManifest {
    pub version: u32,
    pub commit: String,
    pub base_url: String,
    /// What every game needs.
    pub common: Vec<DataFile>,
    /// Each letter distribution's files, by name.
    pub distributions: std::collections::BTreeMap<String, Vec<DataFile>>,
    pub lexica: Vec<ManifestLexicon>,
}

impl DataManifest {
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

/// How the engine's word map build is going. Its stages are the engine's
/// (`wmp_build_stage_t`): the word list, words, blanks, double blanks and
/// indexes, each counted in word-length groups.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct WordmapStatus {
    pub lexicon: String,
    /// `wordmap`, or `rit` for a rack info table, which reports no stages.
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
            version: 1,
            commit: "c".into(),
            base_url: "u".into(),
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
                files: vec![file("lexica/CSW24.kwg")],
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
}
