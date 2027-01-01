//! Definitions for a lexicon's words, imported from a TSV of
//! `WORD<tab>definition` lines and kept in the app's folder, one file a
//! lexicon. Clicking a tile, played or of the play selected, shows the definitions of the words
//! through its square, across and down, when the Game setting
//! allows it then.

use std::cell::RefCell;
use std::collections::HashMap;
use std::rc::Rc;

use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::Position;
use serde::{Deserialize, Serialize};

use crate::state::AppState;

/// When clicking a played tile shows its words' definitions.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum ShowDefinitions {
    /// During the game too.
    Always,
    /// Once the game is over, at any of its turns.
    #[default]
    GameOver,
    Never,
}

impl ShowDefinitions {
    pub const ALL: [ShowDefinitions; 3] = [
        ShowDefinitions::Always,
        ShowDefinitions::GameOver,
        ShowDefinitions::Never,
    ];

    pub fn key(self) -> &'static str {
        match self {
            ShowDefinitions::Always => "always",
            ShowDefinitions::GameOver => "gameOver",
            ShowDefinitions::Never => "never",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            // i18n: When clicking a word on the board shows its definition.
            ShowDefinitions::Always => tr!("During the game"),
            ShowDefinitions::GameOver => tr!("Once the game is over"),
            ShowDefinitions::Never => tr!("Never"),
        }
    }
}

/// A word through the clicked square, and its definition when the
/// lexicon's definitions have it.
#[derive(Clone, Debug, PartialEq)]
pub struct WordDefinition {
    pub word: String,
    pub definition: Option<String>,
}

type Table = Rc<HashMap<String, String>>;

thread_local! {
    /// Each lexicon's definitions, read from its file the first time they
    /// are needed; `None` for a lexicon without any.
    static LOADED: RefCell<HashMap<String, Option<Table>>> = RefCell::new(HashMap::new());
}

/// Where a lexicon's definitions are kept, under the app's folder.
fn file_name(lexicon: &str) -> String {
    format!("definitions/{}.tsv", lexicon.to_uppercase())
}

/// Reads a TSV of `WORD<tab>definition` lines: a word is upper-cased, and a
/// line without a tab, or with nothing before or after it, is left out, as
/// are `#` lines. A later line for a word replaces an earlier one. Lexical
/// symbols after a word (ZAX#, QI$, ABOx) aren't part of it: a word in
/// capitals ends at its last capital, which leaves out a lower-case x.
pub fn parse(text: &str) -> HashMap<String, String> {
    let mut table = HashMap::new();
    for line in text.trim_start_matches('\u{feff}').lines() {
        if line.starts_with('#') {
            continue;
        }
        let Some((word, definition)) = line.split_once('\t') else {
            continue;
        };
        let word = word.trim();
        let word = if word.chars().any(char::is_uppercase) {
            word.trim_end_matches(|symbol: char| !symbol.is_uppercase())
        } else {
            word.trim_end_matches(|symbol: char| !symbol.is_alphanumeric())
        }
        .to_uppercase();
        let definition = definition.trim();
        if word.is_empty() || definition.is_empty() {
            continue;
        }
        table.insert(word, definition.to_string());
    }
    table
}

/// A lexicon's definitions, when it has any.
pub fn definitions(lexicon: &str) -> Option<Table> {
    let key = lexicon.to_uppercase();
    if let Some(known) = LOADED.with(|loaded| loaded.borrow().get(&key).cloned()) {
        return known;
    }
    let table = crate::platform::load_text(&file_name(&key))
        .map(|text| parse(&text))
        .filter(|table| !table.is_empty())
        .map(Rc::new);
    LOADED.with(|loaded| loaded.borrow_mut().insert(key, table.clone()));
    table
}

/// Whether a lexicon has definitions, without reading them.
pub fn has_definitions(lexicon: &str) -> bool {
    let key = lexicon.to_uppercase();
    if let Some(known) = LOADED.with(|loaded| loaded.borrow().get(&key).map(Option::is_some)) {
        return known;
    }
    crate::platform::has_text(&file_name(&key))
}

/// Keeps a TSV's definitions as a lexicon's, replacing any it had; the
/// number of words defined.
pub fn import(lexicon: &str, text: &str) -> Result<usize, String> {
    let table = parse(text);
    if table.is_empty() {
        // i18n: WORD<tab>definition is the form of a line of the file: a word, a tab, and its definition.
        return Err(tr!("The file has no WORD<tab>definition lines.").into());
    }
    let key = lexicon.to_uppercase();
    crate::platform::save_text(&file_name(&key), text);
    let count = table.len();
    LOADED.with(|loaded| loaded.borrow_mut().insert(key, Some(Rc::new(table))));
    Ok(count)
}

/// MAGPIE-DATA's definitions: `defs/<LEXICON>.tsv` holds a line for each
/// of a lexicon's words, the word and its lexical symbols, a tab, and its
/// definition, as `import` takes. From main, so a correction reaches the
/// app without a release.
const DEFINITIONS_FILES: &str = "https://raw.githubusercontent.com/jvc56/MAGPIE-DATA/main/defs/";

/// The size of each of MAGPIE-DATA's definitions files, in MB: an
/// estimate, since the files are on main and may change. One not listed
/// (a new edition's) is taken to be its list's newest listed one's.
const DEFINED_LEXICA: [(&str, u32); 3] = [("CSW24", 18), ("NWL23", 11), ("WOW24", 10)];

/// The definitions file `lexicon` downloads (`defs/<name>.tsv`): the one
/// the manifest names for it, else, for an older edition of a list with
/// definitions, its current edition's (CSW24 for CSW21, NWL23 for NWL20 or
/// TWL06), whose words are mostly its.
pub fn definitions_source(lexicon: &str) -> Option<String> {
    let manifest = crate::lexicons::manifest();
    let upper = lexicon.to_uppercase();
    if let Some(own) = manifest
        .lexicon(&upper)
        .and_then(|entry| entry.definitions.clone())
    {
        return Some(own);
    }
    let families: &[&str] = if upper.starts_with("CSW") {
        &["CSW"]
    } else if upper.starts_with("NWL") || upper.starts_with("TWL") {
        &["NWL"]
    } else {
        return None;
    };
    manifest
        .lexica
        .iter()
        .filter(|entry| entry.current && families.contains(&crate::lexicons::family(&entry.name)))
        .find_map(|entry| entry.definitions.clone())
}

/// Whether a lexicon's definitions download from MAGPIE-DATA, on desktop
/// (the web's storage can't hold them).
pub fn downloads_definitions(lexicon: &str) -> bool {
    !crate::platform::WEB && definitions_source(lexicon).is_some()
}

/// About how big the definitions `lexicon` downloads are, as the Lexicons
/// window says it: "about 18 MB".
pub fn download_size(lexicon: &str) -> String {
    let megabytes = definitions_source(lexicon)
        .and_then(|source| crate::lexicons::size_by_family(&DEFINED_LEXICA, &source))
        .unwrap_or(0);
    tr!(
        "about {megabytes} MB",
        megabytes = crate::i18n::count(u64::from(megabytes))
    )
}

/// The definitions `lexicon` downloads, as a TSV, and whose they are.
async fn fetch_definitions(lexicon: &str) -> Result<(String, String), String> {
    let source = definitions_source(lexicon)
        .ok_or_else(|| tr!("MAGPIE-DATA has no definitions for {lexicon}", lexicon))?;
    let text = crate::platform::installer::fetch_text(
        format!("{DEFINITIONS_FILES}{source}.tsv"),
        "text/plain",
        None,
    )
    .await
    .map_err(|error| tr!("Couldn't download the definitions: {error}", error))?;
    Ok((text, source))
}

/// Downloads a lexicon's definitions from MAGPIE-DATA and keeps them as its
/// definitions: the number of words, and the lexicon they're of.
pub async fn download_definitions(lexicon: String) -> Result<(usize, String), String> {
    let (text, source) = fetch_definitions(&lexicon).await?;
    let count = import(&lexicon, &text)?;
    Ok((count, source))
}

/// The size of a lexicon's definitions as kept: 0 for none.
pub fn stored_bytes(lexicon: &str) -> u64 {
    crate::platform::text_bytes(&file_name(&lexicon.to_uppercase()))
}

/// Forgets a lexicon's definitions.
pub fn remove(lexicon: &str) {
    let key = lexicon.to_uppercase();
    crate::platform::remove_text(&file_name(&key));
    LOADED.with(|loaded| loaded.borrow_mut().insert(key, None));
}

/// The words of two letters or more through a square, across and then
/// down: none when the square is empty.
#[cfg(test)]
pub fn words_through(position: &Position, row: usize, col: usize) -> Vec<String> {
    words_and_squares(position, row, col)
        .into_iter()
        .map(|(word, _)| word)
        .collect()
}

/// The words through a square, as `words_through`, each with its squares.
pub fn words_and_squares(
    position: &Position,
    row: usize,
    col: usize,
) -> Vec<(String, Vec<(usize, usize)>)> {
    if position.tile(row, col).is_none() {
        return Vec::new();
    }
    let letter = |row: usize, col: usize| position.tile(row, col).map(|tile| tile.letter.clone());
    let mut words = Vec::new();
    for (row_step, col_step) in [(0, 1), (1, 0)] {
        // Back to the word's first square.
        let (mut start_row, mut start_col) = (row, col);
        while start_row >= row_step
            && start_col >= col_step
            && letter(start_row - row_step, start_col - col_step).is_some()
        {
            start_row -= row_step;
            start_col -= col_step;
        }
        let mut word = String::new();
        let mut squares = Vec::new();
        let (mut at_row, mut at_col) = (start_row, start_col);
        while let Some(found) = letter(at_row, at_col) {
            word.push_str(&found);
            squares.push((at_row, at_col));
            at_row += row_step;
            at_col += col_step;
        }
        if squares.len() >= 2 {
            words.push((word.to_uppercase(), squares));
        }
    }
    words
}

/// The definitions shown beside a clicked square: the square, the turn it
/// was clicked at, the squares of its words (outlined), and the words.
#[derive(Clone, Debug, PartialEq)]
pub struct ShownDefinitions {
    pub row: usize,
    pub col: usize,
    pub cursor: usize,
    pub squares: Vec<(usize, usize)>,
    pub lexicon: String,
    pub words: Vec<WordDefinition>,
}

impl AppState {
    /// Shows the definitions of the words through a square, when the square
    /// holds a tile, played or of the play selected, the setting allows it now, and the game's
    /// lexicon has definitions. Whether it showed them.
    pub fn show_definitions(mut self, row: usize, col: usize) -> bool {
        let shown_now = {
            let record = self.record.read();
            let Some(record) = record.as_ref() else {
                return false;
            };
            match self.settings.read().show_definitions {
                ShowDefinitions::Always => true,
                ShowDefinitions::GameOver => record.ended || record.played_out,
                ShowDefinitions::Never => false,
            }
        };
        if !shown_now {
            return false;
        }
        let Some(lexicon) = self
            .record
            .read()
            .as_ref()
            .map(|record| record.lexicon.clone())
        else {
            return false;
        };
        // With the play selected on the board; a rack tile picked goes down
        // on its squares instead.
        let position = if self.held_tiles().is_empty() {
            crate::components::board::position_with_play(&self)
        } else {
            self.position()
        };
        let Some(position) = position else {
            return false;
        };
        let words = words_and_squares(&position, row, col);
        if words.is_empty() || !has_definitions(&lexicon) {
            return false;
        }
        let Some(table) = definitions(&lexicon) else {
            return false;
        };
        let squares = words
            .iter()
            .flat_map(|(_, squares)| squares.clone())
            .collect();
        let words = words
            .into_iter()
            .map(|(word, _)| WordDefinition {
                definition: table.get(&word).cloned(),
                word,
            })
            .collect();
        let cursor = *self.cursor.read();
        self.definitions_shown.set(Some(ShownDefinitions {
            row,
            col,
            cursor,
            squares,
            lexicon,
            words,
        }));
        true
    }

    /// Downloads a lexicon's definitions from MAGPIE-DATA, one lexicon at
    /// a time, saying how it went.
    pub fn download_definitions(mut self, lexicon: String) {
        if self.definitions_download.peek().is_some() {
            return;
        }
        self.definitions_download.set(Some(lexicon.clone()));
        spawn_forever(async move {
            match download_definitions(lexicon.clone()).await {
                Ok((count, source)) if source.eq_ignore_ascii_case(&lexicon) => self.note(trn!(
                    "Downloaded {lexicon}'s definitions: {n} word.",
                    "Downloaded {lexicon}'s definitions: {n} words.",
                    count,
                    lexicon
                )),
                // i18n: {source} is the lexicon whose definitions serve {lexicon}, an older edition.
                Ok((count, source)) => self.note(trn!(
                    "Downloaded {source}'s definitions for {lexicon}: {n} word.",
                    "Downloaded {source}'s definitions for {lexicon}: {n} words.",
                    count,
                    source,
                    lexicon
                )),
                Err(error) => self.report(tr!(
                    "Couldn't download {lexicon}'s definitions: {error}",
                    lexicon,
                    error
                )),
            }
            self.definitions_download.set(None);
        });
    }

    /// Gets the definitions of each current lexicon MAGPIE-DATA has them
    /// for (CSW24, NWL23 and WOW24; an older edition's are a click away) if
    /// it hasn't had them yet, so these lexica come with definitions:
    /// once each, so definitions deleted stay deleted (the Lexicons window
    /// offers them again, or a file of one's own). Quietly; a download that
    /// fails is tried again at the next start.
    pub fn fetch_missing_definitions(mut self) {
        if crate::platform::WEB || self.definitions_download.peek().is_some() {
            return;
        }
        let fetched = self.settings.peek().definitions_fetched.clone();
        let (present, missing): (Vec<String>, Vec<String>) = self
            .lexica
            .peek()
            .iter()
            .map(|lexicon| lexicon.name.clone())
            .filter(|name| {
                downloads_definitions(name)
                    && crate::lexicons::is_current(name)
                    && !fetched.contains(name)
            })
            .partition(|name| has_definitions(name));
        if !present.is_empty() {
            self.settings.write().definitions_fetched.extend(present);
        }
        let Some(first) = missing.first().cloned() else {
            return;
        };
        self.definitions_download.set(Some(first));
        spawn_forever(async move {
            for lexicon in missing {
                self.definitions_download.set(Some(lexicon.clone()));
                // Quietly: the Lexicons window's badge says so.
                if download_definitions(lexicon.clone()).await.is_ok() {
                    self.settings
                        .write()
                        .definitions_fetched
                        .push(lexicon.clone());
                }
            }
            self.definitions_download.set(None);
        });
    }

    /// The definitions shown at the turn shown, if any.
    pub fn shown_definitions(&self) -> Option<ShownDefinitions> {
        let cursor = *self.cursor.read();
        self.definitions_shown
            .read()
            .clone()
            .filter(|shown| shown.cursor == cursor)
    }
}

/// Waits for a click outside the definitions card, which it stops before
/// the app sees it, and reports it.
const CLOSE_ON_CLICK_ELSEWHERE: &str = r#"
    if (window.magpieDefinitionsClick) {
        window.removeEventListener("click", window.magpieDefinitionsClick, true);
    }
    window.magpieDefinitionsClick = (event) => {
        if (event.target instanceof Element && event.target.closest(".definitions-popover")) return;
        event.stopPropagation();
        event.preventDefault();
        window.removeEventListener("click", window.magpieDefinitionsClick, true);
        window.magpieDefinitionsClick = null;
        dioxus.send(true);
    };
    window.addEventListener("click", window.magpieDefinitionsClick, true);
"#;

/// Stops waiting for a click elsewhere, the card closed otherwise.
const FORGET_CLICK_ELSEWHERE: &str = r#"
    if (window.magpieDefinitionsClick) {
        window.removeEventListener("click", window.magpieDefinitionsClick, true);
        window.magpieDefinitionsClick = null;
    }
"#;

/// The definitions of the words through a clicked square, in a card
/// beside it that points at it; a click anywhere else, or Escape, closes
/// it. `flip` puts it left of the square, `low` lines it up with the
/// square's foot, for squares near the board's right and bottom edges.
#[component]
pub fn DefinitionsPopover(shown: ShownDefinitions, flip: bool, low: bool) -> Element {
    let state = use_context::<AppState>();
    let mut definitions_shown = state.definitions_shown;
    // A click anywhere else closes the card, and is taken so it doesn't
    // also act.
    use_hook(move || {
        spawn(async move {
            let mut eval = document::eval(CLOSE_ON_CLICK_ELSEWHERE);
            if eval.recv::<bool>().await.is_ok() {
                definitions_shown.set(None);
            }
        });
    });
    use_drop(|| {
        document::eval(FORGET_CLICK_ELSEWHERE);
    });
    let side = if flip { " flip" } else { "" };
    let end = if low { " low" } else { "" };
    rsx! {
        div {
            class: "definitions-popover{side}{end}",
            role: "dialog",
            "aria-label": tr!("Definitions"),
            tabindex: "-1",
            onmounted: move |element| async move {
                let _ = element.data().set_focus(true).await;
            },
            onclick: move |event| event.stop_propagation(),
            onkeydown: move |event| {
                event.stop_propagation();
                if event.key() == Key::Escape {
                    definitions_shown.set(None);
                }
            },
            span { class: "popover-pointer", "aria-hidden": "true" }
            for entry in shown.words.iter() {
                div { key: "{entry.word}", class: "definition",
                    span { class: "definition-word", "{entry.word}" }
                    if let Some(definition) = entry.definition.clone() {
                        span { class: "definition-text", " {definition}" }
                    } else {
                        // i18n: After a word, as "ZAX not in CSW24's definitions."
                        span { class: "definition-text muted", " " {tr!("not in {lexicon}'s definitions.", lexicon = shown.lexicon)} }
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Downloads the real files (about 39 MB): run by hand, with --ignored.
    #[test]
    #[ignore]
    fn magpie_datas_definitions_download() {
        if crate::platform::WEB {
            return;
        }
        for (lexicon, words) in [("CSW24", 280_887), ("NWL23", 196_601), ("WOW24", 195_383)] {
            let (text, source) =
                futures::executor::block_on(fetch_definitions(lexicon)).expect("downloaded");
            assert_eq!(source, lexicon);
            let table = parse(&text);
            assert_eq!(table.len(), words, "{lexicon}");
            assert!(table.contains_key("QI") && table.contains_key("AA"));
        }
    }

    #[test]
    fn a_lexicon_downloads_its_own_definitions_or_its_current_editions() {
        assert_eq!(definitions_source("CSW24"), Some("CSW24".to_string()));
        assert_eq!(definitions_source("nwl23"), Some("NWL23".to_string()));
        assert_eq!(definitions_source("WOW24"), Some("WOW24".to_string()));
        assert_eq!(definitions_source("CSW21"), Some("CSW24".to_string()));
        assert_eq!(definitions_source("TWL06"), Some("NWL23".to_string()));
        assert_eq!(definitions_source("FRA20"), None);
        assert_eq!(download_size("CSW21"), "about 18 MB");
        assert_eq!(download_size("WOW24"), "about 10 MB");
        assert!(downloads_definitions("NWL23") != crate::platform::WEB);
        assert!(!downloads_definitions("RD29"));
    }

    use magpie_client::types::Tile;

    #[test]
    fn a_tsv_gives_each_word_its_definition() {
        let table = parse("\u{feff}qi$\tvital force\n# comment\nZAX\ta tool for cutting slates\nnotab\n\tempty\nAXE\t\n");
        assert_eq!(table.len(), 2);
        assert_eq!(table["QI"], "vital force");
        assert_eq!(table["ZAX"], "a tool for cutting slates");
    }

    #[test]
    fn a_words_lexical_symbols_are_left_out() {
        let table = parse("ABOx\tan offensive word [n ABOS]\nABOUNDINGLY$x\tin an abounding manner [adv]\nAARTI#+\tan Indian ceremony\n");
        let mut words: Vec<&str> = table.keys().map(String::as_str).collect();
        words.sort();
        assert_eq!(words, ["AARTI", "ABO", "ABOUNDINGLY"]);
    }

    #[test]
    fn a_square_gives_the_words_across_and_down_through_it() {
        let mut position = Position::empty(15);
        let tile = |letter: &str| {
            Some(Tile {
                letter: letter.into(),
                blank: false,
                owner: None,
            })
        };
        // ZAX across row 7 from column 6, and XE down column 8 from it.
        position.board[7][6] = tile("Z");
        position.board[7][7] = tile("A");
        position.board[7][8] = tile("X");
        position.board[8][8] = tile("E");
        assert_eq!(words_through(&position, 7, 8), vec!["ZAX", "XE"]);
        assert_eq!(words_through(&position, 7, 6), vec!["ZAX"]);
        assert_eq!(words_through(&position, 8, 8), vec!["XE"]);
        assert!(words_through(&position, 0, 0).is_empty());
    }
}
