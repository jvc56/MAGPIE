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
    /// Whether its rack info table (D13) is on disk.
    #[serde(default)]
    pub has_rack_info_table: bool,
    /// Whether its opening book (D20) is on disk.
    #[serde(default)]
    pub has_opening_book: bool,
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

    /// The tiles a player hasn't seen: the distribution less the board and
    /// the player's own rack, in the distribution's order, with counts.
    pub fn unseen(&self, position: &crate::Position, own_rack: &[String]) -> Vec<(String, u32)> {
        let mut counts: Vec<(String, u32)> = self
            .letters
            .iter()
            .map(|entry| {
                (
                    crate::display_letter(&entry.letter).to_string(),
                    entry.count,
                )
            })
            .collect();
        let mut take = |letter: &str| {
            // The board gives blanks as "?"; rack letters are upper case.
            let letter = crate::display_letter(letter).to_uppercase();
            if let Some(entry) = counts.iter_mut().find(|(name, _)| *name == letter) {
                entry.1 = entry.1.saturating_sub(1);
            }
        };
        for letter in position.board_letters() {
            take(letter);
        }
        for letter in own_rack {
            take(letter);
        }
        counts.retain(|(_, count)| *count > 0);
        counts
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn counts_unseen_tiles() {
        let distribution = Distribution {
            name: "tiny".into(),
            letters: vec![
                DistributionLetter {
                    letter: "?".into(),
                    blank: String::new(),
                    count: 1,
                    score: 0,
                    vowel: false,
                },
                DistributionLetter {
                    letter: "A".into(),
                    blank: "a".into(),
                    count: 3,
                    score: 1,
                    vowel: true,
                },
                DistributionLetter {
                    letter: "[NY]".into(),
                    blank: "[ny]".into(),
                    count: 1,
                    score: 10,
                    vowel: false,
                },
            ],
        };
        let cgp = "[NY]a13/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0";
        let position = crate::Position::from_cgp(cgp, 0, None).unwrap();
        let unseen = distribution.unseen(&position, &["A".to_string()]);
        assert_eq!(unseen, vec![("A".to_string(), 2)]);
        assert_eq!(distribution.tile_score("NY", false), 10);
    }
}
