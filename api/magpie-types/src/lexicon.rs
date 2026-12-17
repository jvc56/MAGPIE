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

    /// Letters typed (a rack) as the engine reads them: a multi-character
    /// letter of the distribution typed without its brackets (`QU`, `NY`,
    /// `L·L` in Catalan) is bracketed, the longest first; what is bracketed
    /// already, a blank, and any other character stay as they are.
    pub fn read_typed(&self, typed: &str) -> String {
        let mut multi: Vec<Vec<char>> = self
            .letters
            .iter()
            .map(|entry| crate::display_letter(&entry.letter).to_uppercase())
            .filter(|letter| letter.chars().count() > 1)
            .map(|letter| letter.chars().collect())
            .collect();
        multi.sort_by_key(|letter| std::cmp::Reverse(letter.len()));
        let chars: Vec<char> = typed.chars().collect();
        let mut text = String::new();
        let mut at = 0;
        while at < chars.len() {
            if chars[at] == '[' {
                let end = chars[at..]
                    .iter()
                    .position(|each| *each == ']')
                    .map_or(chars.len(), |end| at + end + 1);
                text.extend(&chars[at..end]);
                at = end;
                continue;
            }
            let matched = multi.iter().find(|letter| {
                chars.len() - at >= letter.len()
                    && letter
                        .iter()
                        .zip(&chars[at..])
                        .all(|(want, got)| got.to_uppercase().eq(want.to_uppercase()))
            });
            match matched {
                Some(letter) => {
                    text.push('[');
                    text.extend(&chars[at..at + letter.len()]);
                    text.push(']');
                    at += letter.len();
                }
                None => {
                    text.push(chars[at]);
                    at += 1;
                }
            }
        }
        text
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn letter(letter: &str) -> DistributionLetter {
        DistributionLetter {
            letter: letter.into(),
            blank: letter.to_lowercase(),
            count: 1,
            score: 1,
            vowel: false,
        }
    }

    #[test]
    fn typed_letters_bracket_the_distributions_multi_character_ones() {
        let catalan = Distribution {
            name: "catalan".into(),
            letters: ["?", "A", "L", "[L·L]", "[NY]", "[QU]", "S", "E", "N"]
                .into_iter()
                .map(letter)
                .collect(),
        };
        assert_eq!(catalan.read_typed("AQUENYS"), "A[QU]E[NY]S");
        assert_eq!(catalan.read_typed("L·LA?"), "[L·L]A?");
        assert_eq!(catalan.read_typed("A[QU]E"), "A[QU]E");
        assert_eq!(catalan.read_typed("anys"), "a[ny]s");
        let english = Distribution {
            name: "english".into(),
            letters: ["?", "Q", "U"].into_iter().map(letter).collect(),
        };
        assert_eq!(english.read_typed("QU"), "QU");
    }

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

/// A word looked up (`Engine::words`): a blank's letter in lower case, the
/// letters that hook it in front and behind, and whether it stays a word
/// without its first letter (`inner_front`) or its last (`inner_back`).
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LookedUpWord {
    pub word: String,
    /// Its length in letters (a letter may take more than one character).
    #[serde(default)]
    pub length: usize,
    #[serde(default)]
    pub front_hooks: Vec<String>,
    #[serde(default)]
    pub back_hooks: Vec<String>,
    #[serde(default)]
    pub inner_front: bool,
    #[serde(default)]
    pub inner_back: bool,
}

/// What a words request found: the words the letters spell, `truncated`
/// when there were more than the engine lists.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct WordLookup {
    #[serde(default)]
    pub lexicon: String,
    #[serde(default)]
    pub words: Vec<LookedUpWord>,
    #[serde(default)]
    pub truncated: bool,
}
