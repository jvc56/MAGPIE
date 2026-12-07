/// Splits engine text (a rack, a CGP row's letters, a move's tiles) into
/// letters. A multi-character letter is bracketed, as the engine writes it
/// (`[NY]`, `[L·L]`), and comes back without its brackets; anything else is
/// one character per letter.
pub fn split_letters(text: &str) -> Vec<String> {
    let mut letters = Vec::new();
    let mut chars = text.chars();
    while let Some(letter) = chars.next() {
        if letter == '[' {
            let mut multi = String::new();
            for inner in chars.by_ref() {
                if inner == ']' {
                    break;
                }
                multi.push(inner);
            }
            letters.push(multi);
        } else {
            letters.push(letter.to_string());
        }
    }
    letters
}

/// A letter as the engine writes it, without the brackets of a
/// multi-character letter.
pub fn display_letter(letter: &str) -> &str {
    letter
        .strip_prefix('[')
        .and_then(|inner| inner.strip_suffix(']'))
        .unwrap_or(letter)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn splits_multi_character_letters() {
        assert_eq!(split_letters("A[NY]?ç"), vec!["A", "NY", "?", "ç"]);
        assert_eq!(split_letters("[l·l]a"), vec!["l·l", "a"]);
        assert_eq!(display_letter("[QU]"), "QU");
        assert_eq!(display_letter("Q"), "Q");
    }
}
