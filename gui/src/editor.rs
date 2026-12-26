//! Games that start from a position: telling a pasted CGP from a GCG, and
//! filling in who played the tiles a CGP starts with.

use magpie_client::types::GameRecord;

/// A game whose CGP's tiles' owners are unknown gets them from the edit:
/// the tiles there at the start never move.
pub fn with_start_owners(mut record: GameRecord, owners: &[Vec<i8>]) -> GameRecord {
    for snapshot in &mut record.positions {
        for (row, cells) in snapshot.owners.iter_mut().enumerate() {
            for (col, owner) in cells.iter_mut().enumerate() {
                if *owner < 0 {
                    if let Some(start) = owners.get(row).and_then(|start| start.get(col)) {
                        *owner = *start;
                    }
                }
            }
        }
    }
    record
}

/// Whether pasted text is a CGP rather than a GCG: its first field is the
/// board's rows.
pub fn looks_like_cgp(text: &str) -> bool {
    let text = text.trim();
    !text.starts_with('#')
        && text
            .split_whitespace()
            .next()
            .is_some_and(|rows| rows.split('/').count() >= 11)
}

/// How many boards text holds: its words with a board's rows.
pub fn board_count(text: &str) -> usize {
    text.split_whitespace()
        .filter(|word| word.split('/').count() >= 11)
        .count()
}

/// The CGPs in pasted text or a file, one a line: lines that aren't one
/// (blank, or a comment) are skipped.
pub fn cgp_lines(text: &str) -> Vec<String> {
    text.lines()
        .map(str::trim)
        .filter(|line| looks_like_cgp(line))
        .map(str::to_string)
        .collect()
}

/// A CGP's racks and scores, to tell it from others in a list: the rack on
/// turn, the other rack when it is given, and the scores.
pub fn cgp_summary(cgp: &str) -> String {
    let mut fields = cgp.split_whitespace().skip(1);
    let racks = fields.next().unwrap_or_default();
    let scores = fields.next().unwrap_or_default().replace('/', "–");
    let (mine, theirs) = racks.split_once('/').unwrap_or((racks, ""));
    if theirs.is_empty() {
        // i18n: {rack} is the rack on turn (letters); {scores} the two scores, as "312–280".
        tr!("{rack} to play, {scores}", rack = mine, scores)
    } else {
        // i18n: {rack} is the rack on turn, {other} the other player's rack (letters); {scores} the two scores, as "312–280".
        tr!(
            "{rack} to play against {other}, {scores}",
            rack = mine,
            other = theirs,
            scores
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn finds_each_cgp_in_a_file() {
        let board = "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15";
        let text = format!("# positions\n{board} AB/CD 1/2 0 -lex CSW24\n\n{board} EF/ 3/4 0\n");
        let found = cgp_lines(&text);
        assert_eq!(found.len(), 2);
        assert_eq!(cgp_summary(&found[0]), "AB to play against CD, 1–2");
        assert_eq!(cgp_summary(&found[1]), "EF to play, 3–4");
        assert!(cgp_lines(">a: ABC 8D CAB +14 14").is_empty());
        assert_eq!(board_count(&found[0]), 1);
        assert_eq!(board_count(&found.join("")), 2);
    }

    #[test]
    fn tells_a_cgp_from_a_gcg() {
        assert!(looks_like_cgp(
            "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AB/ 0/0 0 lex CSW24;"
        ));
        assert!(!looks_like_cgp("#player1 a A\n#player2 b B\n"));
        assert!(!looks_like_cgp(">a: ABC 8D CAB +14 14"));
    }
}
