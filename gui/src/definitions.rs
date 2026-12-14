//! Definitions for a lexicon's words, imported from a TSV of
//! `WORD<tab>definition` lines and kept in the app's folder, one file a
//! lexicon. Clicking a played tile shows the definitions of the words
//! through its square, across and down, when the Game setup setting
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
            ShowDefinitions::Always => "During the game",
            ShowDefinitions::GameOver => "Once the game is over",
            ShowDefinitions::Never => "Never",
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
/// are `#` lines. A later line for a word replaces an earlier one.
pub fn parse(text: &str) -> HashMap<String, String> {
    let mut table = HashMap::new();
    for line in text.trim_start_matches('\u{feff}').lines() {
        if line.starts_with('#') {
            continue;
        }
        let Some((word, definition)) = line.split_once('\t') else {
            continue;
        };
        // Lexicon symbols after a word (ZAX#, QI$) aren't part of it.
        let word = word
            .trim()
            .trim_end_matches(|symbol: char| !symbol.is_alphanumeric())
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
        return Err("The file has no WORD<tab>definition lines.".into());
    }
    let key = lexicon.to_uppercase();
    crate::platform::save_text(&file_name(&key), text);
    let count = table.len();
    LOADED.with(|loaded| loaded.borrow_mut().insert(key, Some(Rc::new(table))));
    Ok(count)
}

/// CSW's crowdsourced definitions (github.com/jvc56/CrowdsourcedDefs):
/// each edition is a folder of `editions/`, holding a TSV of every word
/// with its definition, as `import` takes. Other lexica's definitions are
/// imported from a file.
const CROWDSOURCED_TREE: &str =
    "https://api.github.com/repos/jvc56/CrowdsourcedDefs/git/trees/main?recursive=1";
const CROWDSOURCED_FILES: &str = "https://raw.githubusercontent.com/jvc56/CrowdsourcedDefs/main/";

/// Whether a lexicon's definitions download from the crowdsourced ones:
/// Collins Scrabble Words, on desktop (the web's storage can't hold them).
pub fn downloads_definitions(lexicon: &str) -> bool {
    !crate::platform::WEB && lexicon.to_uppercase().starts_with("CSW")
}

/// An edition's number, as its folder names it ("1.1"), for ordering.
fn edition_number(name: &str) -> Option<Vec<u32>> {
    name.split('.').map(|part| part.parse().ok()).collect()
}

/// The TSV to download for `lexicon` among the repository's paths: the
/// latest edition's file named for the lexicon (csw24.tsv for CSW24), else
/// the latest edition's TSV. With its edition.
fn latest_definitions(paths: &[String], lexicon: &str) -> Option<(String, String)> {
    let own = format!("{}.tsv", lexicon.to_lowercase());
    let mut found: Vec<(Vec<u32>, bool, String, String)> = paths
        .iter()
        .filter_map(|path| {
            let mut parts = path.split('/');
            let (Some("editions"), Some(edition), Some(file), None) =
                (parts.next(), parts.next(), parts.next(), parts.next())
            else {
                return None;
            };
            if !file.to_lowercase().ends_with(".tsv") {
                return None;
            }
            let number = edition_number(edition)?;
            Some((
                number,
                file.to_lowercase() == own,
                edition.to_string(),
                path.clone(),
            ))
        })
        .collect();
    // Named for the lexicon first, then the latest edition.
    found.sort();
    let named = found.iter().rev().find(|(_, named, ..)| *named);
    named
        .or_else(|| found.last())
        .map(|(_, _, edition, path)| (edition.clone(), path.clone()))
}

/// The latest crowdsourced definitions for a CSW lexicon, as a TSV, and
/// their edition.
async fn fetch_definitions(lexicon: &str) -> Result<(String, String), String> {
    let tree = crate::platform::installer::fetch_text(
        CROWDSOURCED_TREE.to_string(),
        "application/vnd.github+json",
        None,
    )
    .await
    .map_err(|error| format!("Couldn't list the crowdsourced definitions: {error}"))?;
    let tree: serde_json::Value = serde_json::from_str(&tree).map_err(|error| error.to_string())?;
    let paths: Vec<String> = tree["tree"]
        .as_array()
        .map(|entries| {
            entries
                .iter()
                .filter_map(|entry| entry["path"].as_str().map(str::to_string))
                .collect()
        })
        .unwrap_or_default();
    let (edition, path) = latest_definitions(&paths, lexicon)
        .ok_or("The crowdsourced definitions have no TSV to download")?;
    let text = crate::platform::installer::fetch_text(
        format!("{CROWDSOURCED_FILES}{path}"),
        "text/plain",
        None,
    )
    .await
    .map_err(|error| format!("Couldn't download the crowdsourced definitions: {error}"))?;
    Ok((text, edition))
}

/// Downloads the latest crowdsourced definitions for a CSW lexicon and
/// keeps them as its definitions: the number of words, and the edition.
pub async fn download_definitions(lexicon: String) -> Result<(usize, String), String> {
    let (text, edition) = fetch_definitions(&lexicon).await?;
    let count = import(&lexicon, &text)?;
    Ok((count, edition))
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
    /// holds a played tile, the setting allows it now, and the game's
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
        let Some(position) = self.position() else {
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

    /// Downloads a CSW lexicon's crowdsourced definitions, one lexicon at
    /// a time, saying how it went.
    pub fn download_definitions(mut self, lexicon: String) {
        if self.definitions_download.peek().is_some() {
            return;
        }
        self.definitions_download.set(Some(lexicon.clone()));
        spawn_forever(async move {
            match download_definitions(lexicon.clone()).await {
                Ok((count, edition)) => self.note(format!(
                    "Downloaded {lexicon}'s definitions: {count} words, from the crowdsourced definitions' edition {edition}."
                )),
                Err(error) => self.report(format!("Couldn't download {lexicon}'s definitions: {error}")),
            }
            self.definitions_download.set(None);
        });
    }

    /// Gets the crowdsourced definitions of the current CSW edition (an
    /// older one's are a click away) if it hasn't had them yet, so CSW
    /// comes with definitions:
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
                    && crate::lexicons::CURRENT_LEXICA.contains(&name.as_str())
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
            "aria-label": "Definitions",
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
                        span { class: "definition-text muted", " Not in {shown.lexicon}'s definitions." }
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Downloads the real file (about 18 MB): run by hand, with --ignored.
    #[cfg(not(target_arch = "wasm32"))]
    #[test]
    #[ignore]
    fn the_crowdsourced_definitions_download() {
        let (text, edition) =
            futures::executor::block_on(fetch_definitions("CSW24")).expect("downloaded");
        let table = parse(&text);
        assert!(table.len() > 250_000, "{} words", table.len());
        assert!(table.contains_key("QI") && table.contains_key("AA"));
        assert!(edition_number(&edition).is_some());
    }

    #[test]
    fn the_latest_edition_named_for_the_lexicon_is_downloaded() {
        let paths: Vec<String> = [
            "README.md",
            "editions",
            "editions/1",
            "editions/1/CSW24.zip",
            "editions/1/csw24.tsv",
            "editions/1.1/csw24.tsv",
            "editions/2/CSW24defs.csv",
            "editions/2/csw24.tsv",
            "editions/10/csw27.tsv",
        ]
        .map(str::to_string)
        .to_vec();
        assert_eq!(
            latest_definitions(&paths, "CSW24"),
            Some(("2".to_string(), "editions/2/csw24.tsv".to_string()))
        );
        // No file of its own: the latest edition's.
        assert_eq!(
            latest_definitions(&paths, "CSW21"),
            Some(("10".to_string(), "editions/10/csw27.tsv".to_string()))
        );
        assert_eq!(latest_definitions(&paths[..4], "CSW24"), None);
        assert!(downloads_definitions("CSW24") != crate::platform::WEB);
        assert!(!downloads_definitions("NWL23"));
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
