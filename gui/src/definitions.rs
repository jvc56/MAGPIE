//! Definitions for a lexicon's words, imported from a TSV of
//! `WORD<tab>definition` lines and kept in the app's folder, one file a
//! lexicon. Clicking a played tile shows the definitions of the words
//! through its square, across and down, when the Game setup setting
//! allows it then.

use std::cell::RefCell;
use std::collections::HashMap;
use std::rc::Rc;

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
