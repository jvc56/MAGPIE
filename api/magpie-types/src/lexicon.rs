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

/// Keys for tiles a keyboard doesn't have, as Woogles and Macondo have
/// them: Catalan's QU on Q, L·L on W, NY on Y and Ç on K, and Spanish's
/// CH, LL and RR on 1, 2 and 3, and on K, [ and W. A key types its tile
/// only in a distribution with the tile and without the key's own letter.
const TILE_KEYS: [(char, &str); 10] = [
    ('Q', "QU"),
    ('W', "L·L"),
    ('Y', "NY"),
    ('K', "Ç"),
    ('1', "CH"),
    ('2', "LL"),
    ('3', "RR"),
    ('K', "CH"),
    ('[', "LL"),
    ('W', "RR"),
];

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

    /// The distribution's letters as they're shown: upper case, without
    /// brackets, the blank left out.
    fn shown_letters(&self) -> Vec<String> {
        self.letters
            .iter()
            .map(|entry| crate::display_letter(&entry.letter).to_uppercase())
            .filter(|letter| letter != "?")
            .collect()
    }

    /// The keys that type tiles a keyboard doesn't have (TILE_KEYS), and
    /// the tiles: Catalan's Q for QU, W for L·L, Y for NY and K for Ç.
    pub fn tile_keys(&self) -> Vec<(char, String)> {
        let letters = self.shown_letters();
        TILE_KEYS
            .iter()
            .filter(|(key, tile)| {
                letters.iter().any(|letter| letter == tile) && !letters.contains(&key.to_string())
            })
            .map(|(key, tile)| (*key, (*tile).to_string()))
            .collect()
    }

    /// The tile a key types (in its case: a lower-case key gives the
    /// tile in lower case, a blank's), if it is one of tile_keys.
    pub fn key_tile(&self, key: char) -> Option<String> {
        let upper = key.to_uppercase().next()?;
        let tile = self
            .tile_keys()
            .into_iter()
            .find(|(each, _)| *each == upper)?
            .1;
        Some(if key.is_lowercase() {
            tile.to_lowercase()
        } else {
            tile
        })
    }

    /// What tile_keys says, for people: "Q types QU, W types L·L, …";
    /// None when the distribution has none.
    pub fn tile_keys_note(&self) -> Option<String> {
        let mut by_tile: Vec<(String, Vec<char>)> = Vec::new();
        for (key, tile) in self.tile_keys() {
            match by_tile.iter_mut().find(|(each, _)| *each == tile) {
                Some((_, keys)) => keys.push(key),
                None => by_tile.push((tile, vec![key])),
            }
        }
        if by_tile.is_empty() {
            return None;
        }
        let parts: Vec<String> = by_tile
            .iter()
            .map(|(tile, keys)| {
                let keys: Vec<String> = keys.iter().map(char::to_string).collect();
                format!("{} types {tile}", keys.join(" or "))
            })
            .collect();
        Some(parts.join(", "))
    }

    /// The distribution's letters that an English keyboard has no key
    /// for: Ä, Ö and Ü in German, Ç and the tiles of several letters in
    /// Catalan.
    pub fn has_unusual_letters(&self) -> bool {
        self.shown_letters().iter().any(|letter| {
            letter.chars().count() > 1 || !letter.chars().all(|c| c.is_ascii_uppercase())
        })
    }

    /// Tiles typed (a rack, or a move's tiles) as the engine reads them:
    /// read_typed, with the keys of tile_keys read as their tiles where
    /// they aren't part of a tile typed out (Catalan's "QU" is QU, and
    /// "Q" alone is QU too).
    pub fn read_typed_keys(&self, typed: &str) -> String {
        let bracketed = self.read_typed(typed);
        let mut text = String::new();
        let mut inside = false;
        for character in bracketed.chars() {
            if inside || character == '[' {
                inside = character != ']';
                text.push(character);
                continue;
            }
            match self.key_tile(character) {
                Some(tile) => {
                    text.push('[');
                    text.push_str(&tile);
                    text.push(']');
                }
                None => text.push(character),
            }
        }
        text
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

    fn catalan() -> Distribution {
        Distribution {
            name: "catalan".into(),
            letters: [
                "?", "A", "C", "Ç", "E", "L", "L·L", "N", "NY", "QU", "S", "U",
            ]
            .into_iter()
            .map(letter)
            .collect(),
        }
    }

    #[test]
    fn keys_type_the_tiles_a_keyboard_lacks() {
        let catalan = catalan();
        assert_eq!(catalan.key_tile('Q'), Some("QU".into()));
        assert_eq!(catalan.key_tile('w'), Some("l·l".into()));
        assert_eq!(catalan.key_tile('K'), Some("Ç".into()));
        assert_eq!(catalan.key_tile('A'), None);
        assert_eq!(
            catalan.tile_keys_note().as_deref(),
            Some("Q types QU, W types L·L, Y types NY, K types Ç")
        );
        // A tile typed out stays itself; a key alone is its tile.
        assert_eq!(catalan.read_typed_keys("QUAY"), "[QU]A[NY]");
        assert_eq!(catalan.read_typed_keys("AWQ"), "A[L·L][QU]");
        assert_eq!(catalan.read_typed_keys("ayk"), "a[ny][ç]");
        assert!(catalan.has_unusual_letters());
        // English has every key's own letter: no keys, nothing unusual.
        let english = Distribution {
            name: "english".into(),
            letters: ["?", "A", "K", "Q", "U", "W", "Y"]
                .into_iter()
                .map(letter)
                .collect(),
        };
        assert!(english.tile_keys().is_empty());
        assert_eq!(english.tile_keys_note(), None);
        assert_eq!(english.read_typed_keys("QUWAY"), "QUWAY");
        assert!(!english.has_unusual_letters());
        let german = Distribution {
            name: "german".into(),
            letters: ["?", "A", "Ä", "U", "Ü"].into_iter().map(letter).collect(),
        };
        assert!(german.has_unusual_letters());
        assert_eq!(german.tile_keys_note(), None);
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
