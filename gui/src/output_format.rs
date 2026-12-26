//! Annotation mode's files (platform/annotate.rs), and the format each is
//! written in: a line of text with fields in braces, `{p1}`, filled in from
//! the game. `{p1:03}` pads a field with zeros to three characters, and
//! `{p1:3}` with spaces; `\n` starts a new line. The default formats write
//! what WatchGCG writes, byte for byte.

use crate::i18n::Language;
use crate::state::AnnotationSettings;
use std::sync::OnceLock;

/// A file annotation mode writes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum OutputFile {
    Score,
    P1Score,
    P2Score,
    Unseen,
    Count,
    LastPlay,
    Blank1,
    Blank2,
    Stats1,
    Stats2,
    Analysis,
}

impl OutputFile {
    pub const ALL: [OutputFile; 11] = [
        OutputFile::Score,
        OutputFile::P1Score,
        OutputFile::P2Score,
        OutputFile::Unseen,
        OutputFile::Count,
        OutputFile::LastPlay,
        OutputFile::Blank1,
        OutputFile::Blank2,
        OutputFile::Stats1,
        OutputFile::Stats2,
        OutputFile::Analysis,
    ];

    /// Its key in `AnnotationSettings::formats`.
    pub fn key(self) -> &'static str {
        match self {
            OutputFile::Score => "score",
            OutputFile::P1Score => "p1Score",
            OutputFile::P2Score => "p2Score",
            OutputFile::Unseen => "unseen",
            OutputFile::Count => "count",
            OutputFile::LastPlay => "lastPlay",
            OutputFile::Blank1 => "blank1",
            OutputFile::Blank2 => "blank2",
            OutputFile::Stats1 => "stats1",
            OutputFile::Stats2 => "stats2",
            OutputFile::Analysis => "analysis",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            OutputFile::Score => trc!("noun", "Score"),
            OutputFile::P1Score => tr!("Player 1's score"),
            OutputFile::P2Score => tr!("Player 2's score"),
            OutputFile::Unseen => tr!("Unseen tiles"),
            OutputFile::Count => tr!("Unseen count"),
            OutputFile::LastPlay => tr!("Last play"),
            // i18n: the file of the word the first blank was played in.
            OutputFile::Blank1 => tr!("First blank"),
            OutputFile::Blank2 => tr!("Second blank"),
            OutputFile::Stats1 => tr!("Player 1's stats"),
            OutputFile::Stats2 => tr!("Player 2's stats"),
            OutputFile::Analysis => tr!("Analysis"),
        }
    }

    pub fn about(self) -> &'static str {
        match self {
            // i18n: p1_ and p2_ are what the two files' names start with: keep them as they are.
            OutputFile::Score => tr!("Both scores; with two files, the name the two score files are made from (p1_ and p2_ before it)"),
            OutputFile::P1Score | OutputFile::P2Score => {
                tr!("With two files, a player's score; both or neither")
            }
            OutputFile::Unseen => tr!("The tiles not yet seen, grouped by letter"),
            OutputFile::Count => tr!("How many tiles are unseen, and how many are vowels and consonants"),
            OutputFile::LastPlay => tr!("The last play, with the definition of its word"),
            OutputFile::Blank1 | OutputFile::Blank2 => tr!("The word a blank was played in"),
            OutputFile::Stats1 | OutputFile::Stats2 => {
                tr!("Tiles and power tiles (S, J, Q, X, Z and blanks) played")
            }
            OutputFile::Analysis => {
                tr!("What the engine is working on in the app, its sim, pre-endgame or endgame, written every few seconds (Analysis, below)")
            }
        }
    }

    /// The format WatchGCG writes the file in, its words in the language
    /// spoken.
    pub fn default_format(self) -> &'static str {
        match self {
            OutputFile::Score => "{p1:03} - {p2:03}",
            OutputFile::P1Score | OutputFile::P2Score => "{score:3}",
            OutputFile::Unseen => "{tiles}",
            OutputFile::Count => {
                "{count} {count_word}\\n{vowels:2} {vowels_word} | {consonants:2} {consonants_word}"
            }
            // i18n: the last play file's format, as a stream shows it: keep the spaces it starts with, and the fields in braces as they are.
            OutputFile::LastPlay => tr!("     LAST PLAY: {player} {play} {score} {total}{gloss}"),
            OutputFile::Blank1 | OutputFile::Blank2 => "{word}",
            // i18n: a player's stats file's format: the tiles and the power tiles (S, J, Q, X, Z and blanks) they played. \n starts a new line; keep it, and the fields in braces, as they are.
            OutputFile::Stats1 | OutputFile::Stats2 => tr!("Tiles: {tiles}\\nPower: {power}"),
            OutputFile::Analysis => "{analysis}",
        }
    }

    /// The fields its format can use, described.
    pub fn fields(self) -> &'static str {
        match self {
            // i18n: the names in braces are the fields a format can name: keep them as they are.
            OutputFile::Score => tr!("{p1} and {p2}, the scores; {name1} and {name2}, the players"),
            // i18n: the names in braces are the fields a format can name: keep them as they are.
            OutputFile::P1Score | OutputFile::P2Score => tr!("{score}; {name}, the player"),
            OutputFile::Unseen => {
                // i18n: the names in braces are the fields a format can name: keep them as they are.
                tr!("{tiles}, grouped by letter; {count}; {vowels}; {consonants}")
            }
            OutputFile::Count => {
                // i18n: the names in braces are the fields a format can name: keep them as they are. The _word fields are the words for the counts, "tile" or "tiles" and so on.
                tr!("{count}, {vowels}, {consonants}, and {count_word}, {vowels_word}, {consonants_word}: tile or tiles, and so on")
            }
            OutputFile::LastPlay => {
                // i18n: the names in braces are the fields a format can name: keep them as they are. "8H QI" and "exch ABC" are plays as written in the file; "pass" as the file writes a pass.
                tr!("{player}; {play}: 8H QI, exch ABC or pass; {score}: +22; {total}; {definition}; {gloss}: \" | \" and the definition, after a word played. Empty before the first play.")
            }
            OutputFile::Blank1 | OutputFile::Blank2 => {
                // i18n: the names in braces are the fields a format can name: keep them as they are.
                tr!("{word}, the word the blank was played in. Empty until then.")
            }
            OutputFile::Stats1 | OutputFile::Stats2 => {
                // i18n: the names in braces are the fields a format can name: keep them as they are.
                tr!("{tiles} and {power}, the tiles and power tiles played; {name}, the player")
            }
            // i18n: the names in braces are the fields a format can name: keep them as they are.
            OutputFile::Analysis => tr!("{analysis}, the engine's best plays"),
        }
    }

    /// The file's name, typed in the settings.
    pub fn name(self, settings: &AnnotationSettings) -> &String {
        match self {
            OutputFile::Score => &settings.score,
            OutputFile::P1Score => &settings.p1_score,
            OutputFile::P2Score => &settings.p2_score,
            OutputFile::Unseen => &settings.unseen,
            OutputFile::Count => &settings.count,
            OutputFile::LastPlay => &settings.last_play,
            OutputFile::Blank1 => &settings.blank1,
            OutputFile::Blank2 => &settings.blank2,
            OutputFile::Stats1 => &settings.stats1,
            OutputFile::Stats2 => &settings.stats2,
            OutputFile::Analysis => &settings.analysis,
        }
    }

    pub fn name_mut(self, settings: &mut AnnotationSettings) -> &mut String {
        match self {
            OutputFile::Score => &mut settings.score,
            OutputFile::P1Score => &mut settings.p1_score,
            OutputFile::P2Score => &mut settings.p2_score,
            OutputFile::Unseen => &mut settings.unseen,
            OutputFile::Count => &mut settings.count,
            OutputFile::LastPlay => &mut settings.last_play,
            OutputFile::Blank1 => &mut settings.blank1,
            OutputFile::Blank2 => &mut settings.blank2,
            OutputFile::Stats1 => &mut settings.stats1,
            OutputFile::Stats2 => &mut settings.stats2,
            OutputFile::Analysis => &mut settings.analysis,
        }
    }

    /// The format the file is written in: the one typed, or its default.
    pub fn format(self, settings: &AnnotationSettings) -> &str {
        settings
            .formats
            .get(self.key())
            .map(String::as_str)
            .filter(|format| !format.is_empty())
            .unwrap_or(self.default_format())
    }

    /// Keeps `format` for the file; empty, or the default, goes back to the
    /// default.
    pub fn set_format(self, settings: &mut AnnotationSettings, format: &str) {
        if format.is_empty() || format == self.default_format() {
            settings.formats.remove(self.key());
        } else {
            settings
                .formats
                .insert(self.key().to_string(), format.to_string());
        }
    }
}

/// The analysis file's kinds of analysis, each with its own columns.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AnalysisOutput {
    Sim,
    Peg,
    Endgame,
}

/// A part of the analysis file: its heading, a column of its plays' lines,
/// or (an endgame's) the best line under them.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct AnalysisColumn {
    pub key: &'static str,
    pub label: &'static str,
    /// What it is written as at first: what the analysis file always wrote.
    pub default: &'static str,
    pub fields: &'static str,
}

impl AnalysisOutput {
    pub const ALL: [AnalysisOutput; 3] = [
        AnalysisOutput::Sim,
        AnalysisOutput::Peg,
        AnalysisOutput::Endgame,
    ];

    pub fn key(self) -> &'static str {
        match self {
            AnalysisOutput::Sim => "sim",
            AnalysisOutput::Peg => "peg",
            AnalysisOutput::Endgame => "endgame",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            // i18n: a simulation (sim) of the best plays.
            AnalysisOutput::Sim => trc!("noun", "Sim"),
            AnalysisOutput::Peg => tr!("Pre-endgame"),
            AnalysisOutput::Endgame => tr!("Endgame"),
        }
    }

    /// Its heading, its columns in order, and an endgame's best line, in
    /// the language spoken.
    pub fn columns(self) -> &'static [AnalysisColumn] {
        static COLUMNS: [[OnceLock<Vec<AnalysisColumn>>; Language::ALL.len()]; 3] =
            [const { [const { OnceLock::new() }; Language::ALL.len()] }; 3];
        let output = AnalysisOutput::ALL
            .iter()
            .position(|output| *output == self)
            .unwrap_or(0);
        let language = Language::ALL
            .iter()
            .position(|language| *language == crate::i18n::language())
            .unwrap_or(0);
        COLUMNS[output][language].get_or_init(|| self.columns_spoken())
    }

    fn columns_spoken(self) -> Vec<AnalysisColumn> {
        let column = |key, label, default, fields| AnalysisColumn {
            key,
            label,
            default,
            fields,
        };
        // The columns each kind has.
        let rank = || column("rank", tr!("Rank"), "{rank:2}.", "{rank}");
        let play = || {
            column(
                "play",
                trc!("noun", "Play"),
                "{play}",
                // i18n: the names in braces are the fields a format can name: keep them as they are.
                tr!("{play}, as wide as the widest; {leave}"),
            )
        };
        let score = || column("score", trc!("noun", "Score"), "{score:4}", "{score}");
        let win = || {
            column(
                "win",
                tr!("Win %"),
                " {win:6}%",
                // i18n: the names in braces are the fields a format can name: keep them as they are.
                tr!("{win}, to a hundredth"),
            )
        };
        let spread = |key, default, fields| column(key, tr!("Spread"), default, fields);
        match self {
            AnalysisOutput::Sim => vec![
                column(
                    "heading",
                    tr!("Heading"),
                    // i18n: the analysis file's heading for a sim: keep the fields in braces as they are. {seconds} is a number of seconds; {done} is ", done" (translated as it is elsewhere) once the sim ends.
                    tr!("SIM: {iterations} iterations, {seconds}s{done}"),
                    // i18n: the names in braces are the fields a format can name: keep them as they are; ", done" is what {done} writes (translated as it is elsewhere).
                    tr!("{iterations}; {seconds}; {done}: \", done\" once it ends"),
                ),
                rank(),
                play(),
                score(),
                win(),
                column(
                    "equity",
                    tr!("Equity"),
                    " {equity}",
                    // i18n: the names in braces are the fields a format can name: keep them as they are.
                    tr!("{equity}, signed, to a tenth"),
                ),
                column(
                    "iterations",
                    tr!("Iterations"),
                    "",
                    // i18n: the names in braces are the fields a format can name: keep them as they are.
                    tr!("{iterations} for the play"),
                ),
            ],
            AnalysisOutput::Peg => vec![
                column(
                    "heading",
                    tr!("Heading"),
                    // i18n: the analysis file's heading for a pre-endgame: keep the fields in braces as they are. {done} is ", done" (translated as it is elsewhere) once it ends.
                    tr!("PRE-ENDGAME: {completed} of {total} plays solved{done}"),
                    // i18n: the names in braces are the fields a format can name: keep them as they are; ", done" is what {done} writes (translated as it is elsewhere).
                    tr!("{completed}; {total}; {done}: \", done\" once it ends"),
                ),
                rank(),
                play(),
                score(),
                win(),
                column(
                    "record",
                    tr!("Record"),
                    " {record}",
                    // i18n: the names in braces are the fields a format can name: keep them as they are.
                    tr!("{record}: its wins, draws and losses"),
                ),
                spread(
                    "spread",
                    " {spread}",
                    // i18n: the names in braces are the fields a format can name: keep them as they are.
                    tr!("{spread}, signed, to a tenth"),
                ),
            ],
            AnalysisOutput::Endgame => vec![
                column(
                    "heading",
                    tr!("Heading"),
                    // i18n: the analysis file's heading for an endgame: keep the fields in braces as they are. {searched} is ", searched out" once the search is, and {done} ", done" once it ends (each translated as it is elsewhere).
                    tr!("ENDGAME: depth {depth}{searched}{done}"),
                    // i18n: the names in braces are the fields a format can name: keep them as they are; ", searched out" and ", done" are what {searched} and {done} write (translated as they are elsewhere).
                    tr!("{depth}; {searched}: \", searched out\" once it is; {done}: \", done\" once it ends"),
                ),
                rank(),
                play(),
                score(),
                spread(
                    "value",
                    " {value}",
                    // i18n: the names in braces are the fields a format can name: keep them as they are.
                    tr!("{value}: the final spread it leads to, signed"),
                ),
                column(
                    "line",
                    tr!("Best line"),
                    // i18n: the analysis file's endgame line: keep {line} as it is.
                    tr!("Line: {line}"),
                    // i18n: the names in braces are the fields a format can name: keep them as they are.
                    tr!("{line}: the best play's line, move by move"),
                ),
            ],
        }
    }

    /// The format of `column`: the one typed (empty: left out), or its
    /// default.
    pub fn format<'a>(
        self,
        settings: &'a AnnotationSettings,
        column: &'a AnalysisColumn,
    ) -> &'a str {
        settings
            .analysis_columns
            .get(&format!("{}.{}", self.key(), column.key))
            .map_or(column.default, String::as_str)
    }

    /// Keeps `format` for `column`: its default goes back to it, and empty
    /// leaves the column out.
    pub fn set_format(
        self,
        settings: &mut AnnotationSettings,
        column: &AnalysisColumn,
        format: &str,
    ) {
        let key = format!("{}.{}", self.key(), column.key);
        if format == column.default {
            settings.analysis_columns.remove(&key);
        } else {
            settings.analysis_columns.insert(key, format.to_string());
        }
    }
}

/// The fields `format` names, without their specs.
fn fields_in(format: &str) -> Vec<&str> {
    let mut names = Vec::new();
    let mut rest = format;
    while let Some(open) = rest.find('{') {
        let after = &rest[open + 1..];
        let Some(close) = after.find('}') else { break };
        let inner = &after[..close];
        names.push(inner.split_once(':').map_or(inner, |(name, _)| name));
        rest = &after[close + 1..];
    }
    names
}

/// A column's cell: `format` filled in from `values`, or empty when it
/// names a field the play has no value for (a sim's win % before any
/// rollouts).
pub fn render_cell(format: &str, values: &[(&str, String)]) -> String {
    let known = fields_in(format)
        .iter()
        .all(|name| values.iter().any(|(field, _)| field == name));
    if known {
        render(format, values)
    } else {
        String::new()
    }
}

/// `text` padded at the front with `fill` to `width` characters.
fn pad(text: &str, width: usize, fill: char) -> String {
    let length = text.chars().count();
    if length >= width {
        return text.to_string();
    }
    let mut padded: String = std::iter::repeat_n(fill, width - length).collect();
    padded.push_str(text);
    padded
}

/// One field, `name` or `name:spec`, filled in; `None` for a field it
/// doesn't know or a spec it can't read.
fn field(inner: &str, values: &[(&str, String)]) -> Option<String> {
    let (name, spec) = match inner.split_once(':') {
        Some((name, spec)) => (name, Some(spec)),
        None => (inner, None),
    };
    let value = &values.iter().find(|(known, _)| *known == name)?.1;
    let Some(spec) = spec else {
        return Some(value.clone());
    };
    let (fill, width) = match spec.strip_prefix('0') {
        Some(width) if !width.is_empty() => ('0', width),
        _ => (' ', spec),
    };
    let width: usize = width.parse().ok()?;
    Some(pad(value, width, fill))
}

/// `format` with each field it names filled in from `values`; `\n` is a
/// new line. A field it doesn't know stays as it was typed.
pub fn render(format: &str, values: &[(&str, String)]) -> String {
    let format = format.replace("\\n", "\n");
    let mut text = String::new();
    let mut rest = format.as_str();
    while let Some(open) = rest.find('{') {
        text.push_str(&rest[..open]);
        let after = &rest[open + 1..];
        let Some(close) = after.find('}') else {
            rest = &rest[open..];
            break;
        };
        let inner = &after[..close];
        match field(inner, values) {
            Some(value) => text.push_str(&value),
            None => {
                text.push('{');
                text.push_str(inner);
                text.push('}');
            }
        }
        rest = &after[close + 1..];
    }
    text.push_str(rest);
    text
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fields_are_filled_in_and_padded() {
        let values = [("p1", "22".to_string()), ("p2", "0".to_string())];
        assert_eq!(render("{p1:03} - {p2:03}", &values), "022 - 000");
        assert_eq!(render("{p1:3}|{p2}", &values), " 22|0");
        assert_eq!(render("a\\nb {p3} {p1:x} {", &values), "a\nb {p3} {p1:x} {");
        assert_eq!(render("{p1:01}", &values), "22");
    }

    #[test]
    fn an_analysis_column_is_its_default_until_typed_and_empty_leaves_it_out() {
        let mut settings = AnnotationSettings::default();
        let sim = AnalysisOutput::Sim;
        let win = sim
            .columns()
            .iter()
            .find(|column| column.key == "win")
            .unwrap();
        assert_eq!(sim.format(&settings, win), " {win:6}%");
        sim.set_format(&mut settings, win, "");
        assert_eq!(sim.format(&settings, win), "");
        sim.set_format(&mut settings, win, win.default);
        assert!(settings.analysis_columns.is_empty());
        // A cell naming a value the play hasn't got is empty.
        let values = [("win", " 75.9".to_string())];
        assert_eq!(render_cell(" {win:5}%", &values), "  75.9%");
        assert_eq!(render_cell(" {equity}", &values), "");
    }

    #[test]
    fn a_format_typed_is_kept_unless_it_is_the_default() {
        let mut settings = AnnotationSettings::default();
        assert_eq!(OutputFile::Score.format(&settings), "{p1:03} - {p2:03}");
        OutputFile::Score.set_format(&mut settings, "{p1}-{p2}");
        assert_eq!(OutputFile::Score.format(&settings), "{p1}-{p2}");
        OutputFile::Score.set_format(&mut settings, "");
        assert!(settings.formats.is_empty());
    }
}
