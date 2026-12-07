use serde::{Deserialize, Serialize};

/// A lexicon the engine has data for.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LexiconInfo {
    pub name: String,
    /// The letter distribution's name (`english`, `catalan`, …).
    pub distribution: String,
    /// Whether its wordmap is on disk.
    pub has_wordmap: bool,
    /// Whether a wordmap can exist for it (not for Polish).
    pub wordmap_supported: bool,
}

/// One letter of a distribution.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct DistributionLetter {
    /// The letter as the engine writes it; the blank is `?`.
    pub letter: String,
    /// The letter played as a blank (lower case); empty for the blank.
    pub blank: String,
    pub count: u32,
    pub score: i32,
    pub vowel: bool,
}

/// A lexicon's tiles, in the distribution's own order, the blank first.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Distribution {
    pub name: String,
    pub letters: Vec<DistributionLetter>,
}

impl Distribution {
    /// The letter's entry, found by its letter or its blank form.
    pub fn find(&self, letter: &str) -> Option<&DistributionLetter> {
        let letter = crate::display_letter(letter);
        self.letters.iter().find(|entry| {
            crate::display_letter(&entry.letter) == letter
                || (!entry.blank.is_empty() && crate::display_letter(&entry.blank) == letter)
        })
    }

    /// The score of a tile on the board: 0 for a blank (lower case).
    pub fn tile_score(&self, letter: &str, blank: bool) -> i32 {
        if blank {
            return 0;
        }
        self.find(letter).map_or(0, |entry| entry.score)
    }

    /// The position of a letter in the distribution's order, for sorting
    /// racks and the unseen tiles.
    pub fn order(&self, letter: &str) -> usize {
        let letter = crate::display_letter(letter);
        self.letters
            .iter()
            .position(|entry| crate::display_letter(&entry.letter) == letter)
            .unwrap_or(usize::MAX)
    }

    pub fn total_tiles(&self) -> u32 {
        self.letters.iter().map(|entry| entry.count).sum()
    }
}
