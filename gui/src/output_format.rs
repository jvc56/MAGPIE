//! Annotation mode's files (platform/annotate.rs), and the format each is
//! written in: a line of text with fields in braces, `{p1}`, filled in from
//! the game. `{p1:03}` pads a field with zeros to three characters, and
//! `{p1:3}` with spaces; `\n` starts a new line. The default formats write
//! what WatchGCG writes, byte for byte.

use crate::state::AnnotationSettings;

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
            OutputFile::Score => "Score",
            OutputFile::P1Score => "Player 1's score",
            OutputFile::P2Score => "Player 2's score",
            OutputFile::Unseen => "Unseen tiles",
            OutputFile::Count => "Unseen count",
            OutputFile::LastPlay => "Last play",
            OutputFile::Blank1 => "First blank",
            OutputFile::Blank2 => "Second blank",
            OutputFile::Stats1 => "Player 1's stats",
            OutputFile::Stats2 => "Player 2's stats",
            OutputFile::Analysis => "Analysis",
        }
    }

    pub fn about(self) -> &'static str {
        match self {
            OutputFile::Score => "Both scores; with two files, the name the two score files are made from (p1_ and p2_ before it)",
            OutputFile::P1Score | OutputFile::P2Score => {
                "With two files, a player's score; both or neither"
            }
            OutputFile::Unseen => "The tiles not yet seen, grouped by letter",
            OutputFile::Count => "How many tiles are unseen, and how many are vowels and consonants",
            OutputFile::LastPlay => "The last play, with the definition of its word",
            OutputFile::Blank1 | OutputFile::Blank2 => "The word a blank was played in",
            OutputFile::Stats1 | OutputFile::Stats2 => {
                "Tiles and power tiles (S, J, Q, X, Z and blanks) played"
            }
            OutputFile::Analysis => {
                "What the engine is working on in the app, its sim, pre-endgame or endgame, written every few seconds (Analysis, below)"
            }
        }
    }

    /// The format WatchGCG writes the file in.
    pub fn default_format(self) -> &'static str {
        match self {
            OutputFile::Score => "{p1:03} - {p2:03}",
            OutputFile::P1Score | OutputFile::P2Score => "{score:3}",
            OutputFile::Unseen => "{tiles}",
            OutputFile::Count => {
                "{count} {count_word}\\n{vowels:2} {vowels_word} | {consonants:2} {consonants_word}"
            }
            OutputFile::LastPlay => "     LAST PLAY: {player} {play} {score} {total}{gloss}",
            OutputFile::Blank1 | OutputFile::Blank2 => "{word}",
            OutputFile::Stats1 | OutputFile::Stats2 => "Tiles: {tiles}\\nPower: {power}",
            OutputFile::Analysis => "{analysis}",
        }
    }

    /// The fields its format can use, described.
    pub fn fields(self) -> &'static str {
        match self {
            OutputFile::Score => "{p1} and {p2}, the scores; {name1} and {name2}, the players",
            OutputFile::P1Score | OutputFile::P2Score => "{score}; {name}, the player",
            OutputFile::Unseen => {
                "{tiles}, grouped by letter; {count}; {vowels}; {consonants}"
            }
            OutputFile::Count => {
                "{count}, {vowels}, {consonants}, and {count_word}, {vowels_word}, {consonants_word}: tile or tiles, and so on"
            }
            OutputFile::LastPlay => {
                "{player}; {play}: 8H QI, exch ABC or pass; {score}: +22; {total}; {definition}; {gloss}: \" | \" and the definition, after a word played. Empty before the first play."
            }
            OutputFile::Blank1 | OutputFile::Blank2 => {
                "{word}, the word the blank was played in. Empty until then."
            }
            OutputFile::Stats1 | OutputFile::Stats2 => {
                "{tiles} and {power}, the tiles and power tiles played; {name}, the player"
            }
            OutputFile::Analysis => "{analysis}, the engine's best plays",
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
            AnalysisOutput::Sim => "Sim",
            AnalysisOutput::Peg => "Pre-endgame",
            AnalysisOutput::Endgame => "Endgame",
        }
    }

    /// Its heading, its columns in order, and an endgame's best line.
    pub fn columns(self) -> &'static [AnalysisColumn] {
        const SIM: &[AnalysisColumn] = &[
            AnalysisColumn {
                key: "heading",
                label: "Heading",
                default: "SIM: {iterations} iterations, {seconds}s{done}",
                fields: "{iterations}; {seconds}; {done}: \", done\" once it ends",
            },
            AnalysisColumn {
                key: "rank",
                label: "Rank",
                default: "{rank:2}.",
                fields: "{rank}",
            },
            AnalysisColumn {
                key: "play",
                label: "Play",
                default: "{play}",
                fields: "{play}, as wide as the widest; {leave}",
            },
            AnalysisColumn {
                key: "score",
                label: "Score",
                default: "{score:4}",
                fields: "{score}",
            },
            AnalysisColumn {
                key: "win",
                label: "Win %",
                default: " {win:6}%",
                fields: "{win}, to a hundredth",
            },
            AnalysisColumn {
                key: "equity",
                label: "Equity",
                default: " {equity}",
                fields: "{equity}, signed, to a tenth",
            },
            AnalysisColumn {
                key: "iterations",
                label: "Iterations",
                default: "",
                fields: "{iterations} for the play",
            },
        ];
        const PEG: &[AnalysisColumn] = &[
            AnalysisColumn {
                key: "heading",
                label: "Heading",
                default: "PRE-ENDGAME: {completed} of {total} plays solved{done}",
                fields: "{completed}; {total}; {done}: \", done\" once it ends",
            },
            AnalysisColumn {
                key: "rank",
                label: "Rank",
                default: "{rank:2}.",
                fields: "{rank}",
            },
            AnalysisColumn {
                key: "play",
                label: "Play",
                default: "{play}",
                fields: "{play}, as wide as the widest; {leave}",
            },
            AnalysisColumn {
                key: "score",
                label: "Score",
                default: "{score:4}",
                fields: "{score}",
            },
            AnalysisColumn {
                key: "win",
                label: "Win %",
                default: " {win:6}%",
                fields: "{win}, to a hundredth",
            },
            AnalysisColumn {
                key: "record",
                label: "Record",
                default: " {record}",
                fields: "{record}: its wins, draws and losses",
            },
            AnalysisColumn {
                key: "spread",
                label: "Spread",
                default: " {spread}",
                fields: "{spread}, signed, to a tenth",
            },
        ];
        const ENDGAME: &[AnalysisColumn] = &[
            AnalysisColumn {
                key: "heading",
                label: "Heading",
                default: "ENDGAME: depth {depth}{searched}{done}",
                fields: "{depth}; {searched}: \", searched out\" once it is; {done}: \", done\" once it ends",
            },
            AnalysisColumn {
                key: "rank",
                label: "Rank",
                default: "{rank:2}.",
                fields: "{rank}",
            },
            AnalysisColumn {
                key: "play",
                label: "Play",
                default: "{play}",
                fields: "{play}, as wide as the widest; {leave}",
            },
            AnalysisColumn {
                key: "score",
                label: "Score",
                default: "{score:4}",
                fields: "{score}",
            },
            AnalysisColumn {
                key: "value",
                label: "Spread",
                default: " {value}",
                fields: "{value}: the final spread it leads to, signed",
            },
            AnalysisColumn {
                key: "line",
                label: "Best line",
                default: "Line: {line}",
                fields: "{line}: the best play's line, move by move",
            },
        ];
        match self {
            AnalysisOutput::Sim => SIM,
            AnalysisOutput::Peg => PEG,
            AnalysisOutput::Endgame => ENDGAME,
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
