//! The app's text in the user's language: English, French, German, Dutch,
//! Catalan or Polish, as the system's languages (or Settings ▸ Language)
//! say.
//!
//! Text is written in English in the code, through `tr!` (and `trc!`,
//! `trn!`, `n!`); the English is the key to its translations, which are
//! gettext catalogs, `locales/<code>.po`, built into the app.
//! `scripts/i18n.py` gathers the code's text into `locales/messages.pot`
//! and brings each catalog up to date with it. Text a catalog doesn't
//! translate yet (or marks fuzzy) shows in English.
//!
//! - `tr!("Save")` is the text; `tr!("{count} games", count = n)` fills in
//!   named values, which a translation may put in any order. A value named
//!   like a variable can be written alone: `tr!("Ply {ply}", ply)`.
//! - `trc!("verb", "Play")` gives the text a context, for words English
//!   uses in more than one sense (a play, to play).
//! - `trn!("{n} tile", "{n} tiles", count)` picks the form for `count`
//!   (Polish has three), filled in as `{n}`, with other values after it.
//! - `n!("Score")` only marks text for the catalogs, where a table holds
//!   it: `i18n::text` translates it where it is shown.

use std::collections::HashMap;
use std::sync::atomic::{AtomicU8, Ordering};
use std::sync::LazyLock;

/// A language the app speaks.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Language {
    English,
    French,
    German,
    Dutch,
    Catalan,
    Polish,
}

impl Language {
    pub const ALL: [Language; 6] = [
        Language::English,
        Language::French,
        Language::German,
        Language::Dutch,
        Language::Catalan,
        Language::Polish,
    ];

    /// Its ISO 639-1 code, as Settings and the catalogs' names have it.
    pub fn code(self) -> &'static str {
        match self {
            Language::English => "en",
            Language::French => "fr",
            Language::German => "de",
            Language::Dutch => "nl",
            Language::Catalan => "ca",
            Language::Polish => "pl",
        }
    }

    /// Its name in itself, as Settings lists it.
    pub fn name(self) -> &'static str {
        match self {
            Language::English => "English",
            Language::French => "Français",
            Language::German => "Deutsch",
            Language::Dutch => "Nederlands",
            Language::Catalan => "Català",
            Language::Polish => "Polski",
        }
    }

    pub fn from_code(code: &str) -> Option<Language> {
        Language::ALL
            .into_iter()
            .find(|language| language.code() == code)
    }

    /// The language of a system language tag ("fr-CA", "nl_BE",
    /// "ca-ES-valencia", "pl"), if the app speaks it.
    pub fn from_tag(tag: &str) -> Option<Language> {
        let primary = tag
            .split(['-', '_', '.', '@'])
            .next()
            .unwrap_or("")
            .to_ascii_lowercase();
        Language::from_code(&primary)
    }

    /// The first of the system's languages, in its order of preference,
    /// that the app speaks; English if none is.
    pub fn preferred(tags: &[String]) -> Language {
        tags.iter()
            .find_map(|tag| Language::from_tag(tag))
            .unwrap_or(Language::English)
    }

    fn index(self) -> u8 {
        self as u8
    }

    /// Which of a text's plural forms goes with `count`, in the order its
    /// catalog lists them (CLDR's cardinal rules).
    fn plural_form(self, count: u64) -> usize {
        match self {
            Language::English | Language::German | Language::Dutch | Language::Catalan => {
                usize::from(count != 1)
            }
            Language::French => usize::from(count > 1),
            Language::Polish => {
                if count == 1 {
                    0
                } else if (2..=4).contains(&(count % 10)) && !(12..=14).contains(&(count % 100)) {
                    1
                } else {
                    2
                }
            }
        }
    }
}

static CURRENT: AtomicU8 = AtomicU8::new(0);

/// The language the app speaks now.
pub fn language() -> Language {
    Language::ALL[usize::from(CURRENT.load(Ordering::Relaxed))]
}

/// Speaks `language` from now on; the app shows it once it draws again
/// (app.rs draws everything anew when the language changes).
pub fn set_language(language: Language) {
    CURRENT.store(language.index(), Ordering::Relaxed);
}

/// Speaks the language Settings choose from now on, and gives it. What is
/// translated outside the window's drawing (the menu bar, the window's
/// title) calls it before reading any text, as it may run before the
/// window is drawn again in the new language.
pub fn speak_chosen(setting: Option<&str>) -> Language {
    let chosen = chosen_language(setting);
    if chosen != language() {
        set_language(chosen);
    }
    chosen
}

/// The language Settings choose: theirs, or else the system's.
pub fn chosen_language(setting: Option<&str>) -> Language {
    setting
        .and_then(Language::from_code)
        .unwrap_or_else(|| *SYSTEM_LANGUAGE)
}

/// The system's language, as the app starts.
static SYSTEM_LANGUAGE: LazyLock<Language> =
    LazyLock::new(|| Language::preferred(&crate::platform::system_languages()));

/// A catalog's translations: by context and English text, each of the
/// translation's forms (one, or one per plural form).
#[derive(Default)]
struct Catalog {
    texts: HashMap<(Option<String>, String), Vec<String>>,
    /// Each plural text's English plural, which the forms may fill in
    /// too: "the picked play" / "the {n} picked plays".
    plurals: HashMap<(Option<String>, String), String>,
}

static CATALOGS: [LazyLock<Catalog>; 5] = [
    LazyLock::new(|| parse_po(include_str!("../locales/fr.po"))),
    LazyLock::new(|| parse_po(include_str!("../locales/de.po"))),
    LazyLock::new(|| parse_po(include_str!("../locales/nl.po"))),
    LazyLock::new(|| parse_po(include_str!("../locales/ca.po"))),
    LazyLock::new(|| parse_po(include_str!("../locales/pl.po"))),
];

fn catalog(language: Language) -> Option<&'static Catalog> {
    match language {
        Language::English => None,
        other => Some(&CATALOGS[usize::from(other.index()) - 1]),
    }
}

/// `english`, with `context` if any, in the language spoken now.
pub fn translate(context: Option<&str>, english: &'static str) -> &'static str {
    translate_in(language(), context, english)
}

pub(crate) fn translate_in(
    language: Language,
    context: Option<&str>,
    english: &'static str,
) -> &'static str {
    catalog(language)
        .and_then(|catalog| {
            catalog
                .texts
                .get(&(context.map(str::to_string), english.to_string()))
        })
        .and_then(|forms| forms.first())
        .map_or(english, String::as_str)
}

/// Text a table holds (marked with `n!`), translated where it is shown.
pub fn text(english: &'static str) -> &'static str {
    translate(None, english)
}

/// The form of `one`/`other` (English's two) for `count`, in the language
/// spoken now.
pub fn translate_plural(
    context: Option<&str>,
    one: &'static str,
    other: &'static str,
    count: u64,
) -> &'static str {
    let language = language();
    catalog(language)
        .and_then(|catalog| {
            catalog
                .texts
                .get(&(context.map(str::to_string), one.to_string()))
        })
        .and_then(|forms| forms.get(language.plural_form(count)))
        .map_or(if count == 1 { one } else { other }, String::as_str)
}

/// `template` with each `{name}` replaced by its value; `{{` and `}}` are
/// braces.
pub fn fill(template: &str, values: &[(&str, String)]) -> String {
    let mut out = String::with_capacity(template.len() + 16);
    let mut rest = template;
    while let Some(at) = rest.find(['{', '}']) {
        out.push_str(&rest[..at]);
        let tail = &rest[at..];
        if tail.starts_with("{{") || tail.starts_with("}}") {
            out.push_str(&tail[..1]);
            rest = &tail[2..];
            continue;
        }
        if let (true, Some(end)) = (tail.starts_with('{'), tail.find('}')) {
            let name = &tail[1..end];
            match values.iter().find(|(key, _)| *key == name) {
                Some((_, value)) => out.push_str(value),
                None => out.push_str(&tail[..=end]),
            }
            rest = &tail[end + 1..];
        } else {
            out.push_str(&tail[..1]);
            rest = &tail[1..];
        }
    }
    out.push_str(rest);
    out
}

/// The `{name}`s a text fills in, in order, each once.
#[cfg(test)]
fn placeholders(text: &str) -> Vec<String> {
    let mut names = Vec::new();
    let mut rest = text;
    while let Some(at) = rest.find('{') {
        let tail = &rest[at..];
        if let Some(after) = tail.strip_prefix("{{") {
            rest = after;
            continue;
        }
        match tail.find('}') {
            Some(end) => {
                let name = tail[1..end].to_string();
                if !names.contains(&name) {
                    names.push(name);
                }
                rest = &tail[end + 1..];
            }
            None => break,
        }
    }
    names
}

/// The text, in the language spoken now: `tr!("Save")`, or with named
/// values filled in, `tr!("{count} games", count = n)` (or `count` alone,
/// for a variable of that name).
#[macro_export]
macro_rules! tr {
    ($english:literal) => {
        $crate::i18n::translate(None, $english)
    };
    ($english:literal, $($name:ident $(= $value:expr)?),+ $(,)?) => {
        $crate::i18n::fill(
            $crate::i18n::translate(None, $english),
            &[$((stringify!($name), $crate::tr!(@value $name $($value)?).to_string())),+],
        )
    };
    (@value $name:ident) => { $name };
    (@value $name:ident $value:expr) => { $value };
}

/// `tr!` with a context, for a word English uses in more than one sense:
/// `trc!("verb", "Play")`.
#[macro_export]
macro_rules! trc {
    ($context:literal, $english:literal) => {
        $crate::i18n::translate(Some($context), $english)
    };
    ($context:literal, $english:literal, $($name:ident $(= $value:expr)?),+ $(,)?) => {
        $crate::i18n::fill(
            $crate::i18n::translate(Some($context), $english),
            &[$((stringify!($name), $crate::tr!(@value $name $($value)?).to_string())),+],
        )
    };
}

/// The form for a count, filled in as `{n}`:
/// `trn!("{n} tile", "{n} tiles", count)`, with other named values after
/// the count.
#[macro_export]
macro_rules! trn {
    ($one:literal, $other:literal, $count:expr $(, $name:ident $(= $value:expr)?)* $(,)?) => {{
        let count = $count;
        $crate::i18n::fill(
            $crate::i18n::translate_plural(None, $one, $other, count as u64),
            &[
                ("n", $crate::i18n::count(count as u64)),
                $((stringify!($name), $crate::tr!(@value $name $($value)?).to_string())),*
            ],
        )
    }};
}

/// Marks text for the catalogs where a table holds it; `i18n::text`
/// translates it where it is shown.
#[macro_export]
macro_rules! n {
    ($english:literal) => {
        $english
    };
}

/// `value` with `places` decimals, as the language spoken writes it:
/// 45.3, or 45,3.
pub fn decimal(value: f64, places: usize) -> String {
    number_text(&format!("{value:.places$}"))
}

/// A number written in English with a decimal point ("45.3", "-0.25"),
/// as the language spoken writes it: every language but English writes a
/// decimal comma, and thousands are set apart as in `count`.
pub fn number_text(written: &str) -> String {
    number_text_in(language(), written)
}

fn number_text_in(language: Language, written: &str) -> String {
    let unsigned = written.trim_start_matches(['+', '-']);
    let sign = &written[..written.len() - unsigned.len()];
    let end = unsigned
        .find(|c: char| !c.is_ascii_digit())
        .unwrap_or(unsigned.len());
    let (whole, rest) = unsigned.split_at(end);
    let rest = if language == Language::English {
        rest.to_string()
    } else {
        rest.replace('.', ",")
    };
    format!("{sign}{}{rest}", grouped(language, whole))
}

/// `count` with its thousands set apart as the language spoken does.
pub fn count(count: u64) -> String {
    count_in(language(), count)
}

/// 14,950; 14 950 (French, with a narrow no-break space; Polish, with a
/// no-break space, from five digits); 14.950 (German, Dutch, Catalan).
fn count_in(language: Language, count: u64) -> String {
    grouped(language, &count.to_string())
}

/// A whole number's ASCII digits with its thousands set apart.
fn grouped(language: Language, digits: &str) -> String {
    let separator = match language {
        Language::English => ",",
        Language::French => "\u{202f}",
        Language::Polish if digits.len() > 4 => "\u{a0}",
        Language::Polish => "",
        Language::German | Language::Dutch | Language::Catalan => ".",
    };
    let mut out = String::new();
    for (at, digit) in digits.chars().enumerate() {
        if at > 0 && (digits.len() - at).is_multiple_of(3) {
            out.push_str(separator);
        }
        out.push(digit);
    }
    out
}

/// A percentage as the language spoken writes it, from the number already
/// written ("45.3").
pub fn percent(written: &str) -> String {
    percent_in(language(), written)
}

/// 45.3%; 45,3 % (French, German, Catalan, with a no-break space); 45,3%
/// (Dutch, Polish).
fn percent_in(language: Language, written: &str) -> String {
    let number = number_text_in(language, written);
    match language {
        Language::French => format!("{number}\u{a0}%"),
        Language::German | Language::Catalan => format!("{number}\u{a0}%"),
        Language::English | Language::Dutch | Language::Polish => format!("{number}%"),
    }
}

/// A gettext catalog's translations. It reads what scripts/i18n.py
/// writes: `msgctxt`, `msgid`, `msgid_plural` and `msgstr`/`msgstr[n]`,
/// each a quoted string continued on the lines after it, and comments; an
/// entry marked fuzzy, or not translated, is left out.
fn parse_po(source: &str) -> Catalog {
    #[derive(Default)]
    struct Entry {
        fuzzy: bool,
        context: Option<String>,
        id: Option<String>,
        plural: Option<String>,
        forms: Vec<String>,
    }
    let mut catalog = Catalog::default();
    let mut entry = Entry::default();
    // Which string the quoted lines go on: 0 context, 1 id, 2 plural id,
    // 3 + n the form msgstr[n].
    let mut field: Option<usize> = None;
    let mut finish = |entry: &mut Entry| {
        let done = std::mem::take(entry);
        if let Some(id) = done.id {
            if !done.fuzzy
                && !id.is_empty()
                && done.forms.iter().all(|form| !form.is_empty())
                && !done.forms.is_empty()
            {
                let key = (done.context, id);
                if let Some(plural) = done.plural {
                    catalog.plurals.insert(key.clone(), plural);
                }
                catalog.texts.insert(key, done.forms);
            }
        }
    };
    for line in source.lines() {
        let line = line.trim();
        if line.is_empty() {
            finish(&mut entry);
            field = None;
            continue;
        }
        if let Some(flags) = line.strip_prefix("#,") {
            if entry.id.is_some() {
                finish(&mut entry);
            }
            entry.fuzzy |= flags.split(',').any(|flag| flag.trim() == "fuzzy");
            continue;
        }
        if line.starts_with('#') {
            continue;
        }
        let (keyword, quoted) = match line.find('"') {
            Some(at) => (line[..at].trim(), &line[at..]),
            None => continue,
        };
        let value = unquote(quoted);
        match keyword {
            "msgctxt" => {
                if entry.id.is_some() {
                    finish(&mut entry);
                }
                entry.context = Some(value);
                field = Some(0);
            }
            "msgid" => {
                if entry.id.is_some() {
                    finish(&mut entry);
                }
                entry.id = Some(value);
                field = Some(1);
            }
            "msgid_plural" => {
                entry.plural = Some(value);
                field = Some(2);
            }
            "msgstr" => {
                set_form(&mut entry.forms, 0, value);
                field = Some(3);
            }
            "" => match field {
                Some(0) => entry
                    .context
                    .get_or_insert_with(String::new)
                    .push_str(&value),
                Some(1) => entry.id.get_or_insert_with(String::new).push_str(&value),
                Some(2) => entry
                    .plural
                    .get_or_insert_with(String::new)
                    .push_str(&value),
                Some(form) => {
                    if let Some(text) = entry.forms.get_mut(form - 3) {
                        text.push_str(&value);
                    }
                }
                None => {}
            },
            plural if plural.starts_with("msgstr[") => {
                // A form goes where its number says, in whatever order the
                // file has them; one with no usable number is dropped.
                field = plural_index(plural).map(|index| {
                    set_form(&mut entry.forms, index, value);
                    3 + index
                });
            }
            _ => {}
        }
    }
    finish(&mut entry);
    // The header (msgid "") is never kept.
    catalog
}

/// The most plural forms a language has (CLDR: Arabic's six).
const MOST_PLURAL_FORMS: usize = 6;

/// The n of `msgstr[n]`, if it is one a language could have.
fn plural_index(keyword: &str) -> Option<usize> {
    keyword
        .strip_prefix("msgstr[")?
        .strip_suffix(']')?
        .parse()
        .ok()
        .filter(|&index| index < MOST_PLURAL_FORMS)
}

/// Puts `value` at `index`, any form skipped left empty, so that an entry
/// with a gap counts as not translated.
fn set_form(forms: &mut Vec<String>, index: usize, value: String) {
    if forms.len() <= index {
        forms.resize(index + 1, String::new());
    }
    forms[index] = value;
}

/// A PO file's quoted string, its escapes undone.
fn unquote(quoted: &str) -> String {
    let inner = quoted
        .trim()
        .strip_prefix('"')
        .and_then(|rest| rest.strip_suffix('"'))
        .unwrap_or("");
    let mut out = String::with_capacity(inner.len());
    let mut chars = inner.chars();
    while let Some(c) = chars.next() {
        if c != '\\' {
            out.push(c);
            continue;
        }
        match chars.next() {
            Some('n') => out.push('\n'),
            Some('t') => out.push('\t'),
            Some('r') => out.push('\r'),
            Some('0') => out.push('\0'),
            Some(other) => out.push(other),
            None => {}
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_system_languages_pick_the_first_spoken() {
        let tags = |list: &[&str]| list.iter().map(|tag| tag.to_string()).collect::<Vec<_>>();
        assert_eq!(
            Language::preferred(&tags(&["fr-CA", "en-US"])),
            Language::French
        );
        assert_eq!(
            Language::preferred(&tags(&["es-ES", "ca-ES"])),
            Language::Catalan
        );
        assert_eq!(
            Language::preferred(&tags(&["nl_BE.UTF-8"])),
            Language::Dutch
        );
        assert_eq!(
            Language::preferred(&tags(&["en-GB", "pl-PL"])),
            Language::English
        );
        assert_eq!(Language::preferred(&tags(&["ja-JP"])), Language::English);
        assert_eq!(Language::preferred(&[]), Language::English);
    }

    #[test]
    fn polish_has_three_plural_forms() {
        let forms: Vec<usize> = [1, 2, 4, 5, 12, 14, 21, 22, 25, 102, 112]
            .iter()
            .map(|&count| Language::Polish.plural_form(count))
            .collect();
        assert_eq!(forms, [0, 1, 1, 2, 2, 2, 2, 1, 2, 1, 2]);
        assert_eq!(Language::French.plural_form(0), 0);
        assert_eq!(Language::German.plural_form(0), 1);
    }

    #[test]
    fn values_fill_in_by_name_in_any_order() {
        let values = [("a", "1".to_string()), ("b", "2".to_string())];
        assert_eq!(fill("{b} then {a} {{x}} {c}", &values), "2 then 1 {x} {c}");
        assert_eq!(placeholders("{b} then {a} {{x}} {b}"), ["b", "a"]);
    }

    #[test]
    fn catalogs_read_contexts_plurals_and_continued_lines() {
        let catalog = parse_po(
            r#"msgid ""
msgstr ""
"Plural-Forms: nplurals=3;\n"

#: src/a.rs:1
msgctxt "verb"
msgid "Play"
msgstr "Zagraj"

msgid "{n} tile"
msgid_plural "{n} tiles"
msgstr[0] "{n} płytka"
msgstr[1] "{n} płytki"
msgstr[2] "{n} "
"płytek"

#, fuzzy
msgid "Save"
msgstr "Zapisz"

msgid "Open"
msgstr ""

msgid "Say \"hi\"\n"
msgstr "Powiedz \"cześć\"\n"
"#,
        );
        let get = |context: Option<&str>, id: &str| {
            catalog
                .texts
                .get(&(context.map(str::to_string), id.to_string()))
                .cloned()
        };
        assert_eq!(get(Some("verb"), "Play"), Some(vec!["Zagraj".to_string()]));
        assert_eq!(get(None, "Play"), None);
        assert_eq!(
            get(None, "{n} tile"),
            Some(vec![
                "{n} płytka".into(),
                "{n} płytki".into(),
                "{n} płytek".into()
            ])
        );
        assert_eq!(get(None, "Save"), None);
        assert_eq!(get(None, "Open"), None);
        assert_eq!(
            get(None, "Say \"hi\"\n"),
            Some(vec!["Powiedz \"cześć\"\n".to_string()])
        );
        assert_eq!(get(None, ""), None);
    }

    #[test]
    fn plural_forms_go_where_their_numbers_say() {
        let catalog = parse_po(
            r#"msgid "{n} tile"
msgid_plural "{n} tiles"
msgstr[2] "many"
msgstr[0] "one"
msgstr[1] "a "
"few"

msgid "gap"
msgid_plural "gaps"
msgstr[0] "one"
msgstr[2] "many"

msgid "bad"
msgid_plural "bads"
msgstr[0] "one"
msgstr[x] "no number"
"nor its next line"
msgstr[4000000000] "out of range"
msgstr[1] "other"
"#,
        );
        let get = |id: &str| catalog.texts.get(&(None, id.to_string())).cloned();
        assert_eq!(
            get("{n} tile"),
            Some(vec!["one".into(), "a few".into(), "many".into()])
        );
        assert_eq!(get("gap"), None);
        assert_eq!(get("bad"), Some(vec!["one".into(), "other".into()]));
    }

    #[test]
    fn escapes_are_undone_as_the_script_writes_them() {
        assert_eq!(unquote(r#""a\r\n\t\0\"\\z""#), "a\r\n\t\0\"\\z");
    }

    /// Every translation fills in the values its English does, so none is
    /// lost or left as `{name}`. A plural form may show the count, `{n}`,
    /// or leave it to the words ("the picked play"), as either English
    /// form may.
    #[test]
    fn translations_keep_their_values() {
        for language in Language::ALL.into_iter().skip(1) {
            let catalog = catalog(language).unwrap();
            for (key, forms) in &catalog.texts {
                let english = &key.1;
                let plural = catalog.plurals.get(key);
                let mut wanted = placeholders(english);
                if let Some(plural) = plural {
                    wanted.extend(placeholders(plural));
                    wanted.retain(|name| name != "n");
                }
                wanted.sort();
                wanted.dedup();
                for form in forms {
                    let mut got = placeholders(form);
                    if plural.is_some() {
                        got.retain(|name| name != "n");
                    }
                    got.sort();
                    assert_eq!(
                        got,
                        wanted,
                        "{}: {english:?} is translated as {form:?}",
                        language.code()
                    );
                }
            }
        }
    }

    #[test]
    fn numbers_are_written_as_each_language_writes_them() {
        use Language::*;
        assert_eq!(count_in(English, 14950), "14,950");
        assert_eq!(count_in(German, 14950), "14.950");
        assert_eq!(count_in(French, 14950), "14\u{202f}950");
        assert_eq!(count_in(Polish, 4000), "4000");
        assert_eq!(count_in(Polish, 14950), "14\u{a0}950");
        assert_eq!(number_text_in(English, "-0.25"), "-0.25");
        assert_eq!(number_text_in(Dutch, "-0.25"), "-0,25");
        assert_eq!(number_text_in(English, "14950.5"), "14,950.5");
        assert_eq!(number_text_in(German, "-14950.25"), "-14.950,25");
        assert_eq!(number_text_in(French, "+1000.0"), "+1\u{202f}000,0");
        assert_eq!(number_text_in(Polish, "4000.5"), "4000,5");
        assert_eq!(number_text_in(Catalan, "1234567"), "1.234.567");
        assert_eq!(number_text_in(French, "999.9"), "999,9");
        assert_eq!(percent_in(English, "45.3"), "45.3%");
        assert_eq!(percent_in(French, "45.3"), "45,3\u{a0}%");
        assert_eq!(percent_in(Polish, "45.3"), "45,3%");
    }
}
