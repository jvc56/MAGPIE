//! Board layouts (Settings ▸ Board layouts, components/board_layouts.rs): the
//! boards a game can be played on, MAGPIE's own standard one and the user's,
//! painted a square at a time, saved by name and edited again. (The panels'
//! arrangement is layout.rs.)
//!
//! The engine keeps them, as files in the app's data folder that the command
//! line's `-bdn` reads too, and a game's GCG names its own. A browser's
//! engine starts with none, so there the app keeps the user's and hands them
//! to the engine as it starts.

use crate::game_tabs::TabKind;
use crate::state::{AppState, Dialog};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::user_message;
use magpie_client::types::{BoardLayout, Bonus, LayoutInfo, MAX_LAYOUT_NAME, STANDARD_LAYOUT};
use magpie_client::Engine;

/// What painting a square paints with it.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Symmetry {
    /// The square alone.
    #[default]
    None,
    /// Its mirror image across the middle column.
    LeftRight,
    /// Its mirror image across the middle row.
    TopBottom,
    /// Its images in all four quarters.
    Quarters,
    /// Those and their images across the diagonals, as the standard board
    /// has it.
    Eighths,
}

impl Symmetry {
    pub const ALL: [(Symmetry, &'static str, &'static str); 5] = [
        (Symmetry::None, "none", n!("That square only")),
        (Symmetry::LeftRight, "leftRight", n!("Left and right")),
        (Symmetry::TopBottom, "topBottom", n!("Top and bottom")),
        (Symmetry::Quarters, "quarters", n!("All four quarters")),
        (Symmetry::Eighths, "eighths", n!("All eight ways")),
    ];

    /// The square and its images, each once.
    pub fn images(self, row: usize, col: usize, dim: usize) -> Vec<(usize, usize)> {
        let far = dim - 1;
        let quarters = [
            (row, col),
            (row, far - col),
            (far - row, col),
            (far - row, far - col),
        ];
        let mut squares = match self {
            Symmetry::None => vec![quarters[0]],
            Symmetry::LeftRight => vec![quarters[0], quarters[1]],
            Symmetry::TopBottom => vec![quarters[0], quarters[2]],
            Symmetry::Quarters => quarters.to_vec(),
            Symmetry::Eighths => quarters
                .into_iter()
                .flat_map(|(row, col)| [(row, col), (col, row)])
                .collect(),
        };
        squares.sort_unstable();
        squares.dedup();
        squares
    }
}

/// A square's label on the board, in the language spoken: TW, DW…;
/// none for a plain square or a brick.
pub fn bonus_label(bonus: Bonus) -> &'static str {
    match bonus {
        // i18n: a premium square's label on the board, short for quadruple word (score).
        Bonus::QuadrupleWord => trc!("premium square", "QW"),
        // i18n: a premium square's label on the board, short for quadruple letter (score).
        Bonus::QuadrupleLetter => trc!("premium square", "QL"),
        // i18n: a premium square's label on the board, short for triple word (score).
        Bonus::TripleWord => trc!("premium square", "TW"),
        // i18n: a premium square's label on the board, short for double word (score).
        Bonus::DoubleWord => trc!("premium square", "DW"),
        // i18n: a premium square's label on the board, short for triple letter (score).
        Bonus::TripleLetter => trc!("premium square", "TL"),
        // i18n: a premium square's label on the board, short for double letter (score).
        Bonus::DoubleLetter => trc!("premium square", "DL"),
        Bonus::None | Bonus::Brick => bonus.label(),
    }
}

/// What a square is called when said aloud: "triple word", "brick".
pub fn bonus_name(bonus: Bonus) -> &'static str {
    match bonus {
        Bonus::QuadrupleWord => tr!("quadruple word"),
        Bonus::QuadrupleLetter => tr!("quadruple letter"),
        Bonus::TripleWord => tr!("triple word"),
        Bonus::DoubleWord => tr!("double word"),
        Bonus::TripleLetter => tr!("triple letter"),
        Bonus::DoubleLetter => tr!("double letter"),
        // i18n: said aloud of a square no tile can go on.
        Bonus::Brick => tr!("brick"),
        Bonus::None => tr!("no bonus"),
    }
}

/// What a click on a square of the editor's board does.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Brush {
    Square(Bonus),
    /// Makes it the start square.
    Start,
}

/// The most strokes Undo goes back.
const MOST_UNDO: usize = 200;

/// A layout being edited.
#[derive(Clone, Debug, PartialEq)]
pub struct LayoutDraft {
    pub layout: BoardLayout,
    /// The user's layout it is, saved under this name; `None` for one not
    /// saved yet, a copy of MAGPIE's included.
    pub saved_as: Option<String>,
    /// As it was opened or last saved.
    before: BoardLayout,
    undo: Vec<BoardLayout>,
    /// Whether the last of them was kept for a stroke still being made.
    stroke: bool,
    /// Whether it was saved since it was opened.
    saved: bool,
    /// Why the engine refuses it as it was opened, if it does.
    refused: Option<String>,
}

impl LayoutDraft {
    /// Opens `info`: one of the user's to change, or a copy, unnamed, of one
    /// of MAGPIE's.
    pub fn open(info: &LayoutInfo) -> LayoutDraft {
        let mut layout = info.layout.clone();
        if info.built_in {
            layout.name.clear();
        }
        LayoutDraft {
            saved_as: (!info.built_in).then(|| layout.name.clone()),
            before: layout.clone(),
            layout,
            undo: Vec::new(),
            stroke: false,
            saved: false,
            refused: info.problem.clone(),
        }
    }

    /// A board of plain squares.
    pub fn blank() -> LayoutDraft {
        let layout = BoardLayout::blank("", BoardLayout::standard().dim());
        LayoutDraft {
            saved_as: None,
            before: layout.clone(),
            layout,
            undo: Vec::new(),
            stroke: false,
            saved: false,
            refused: None,
        }
    }

    /// Why no game can be played on it, as it is saved.
    pub fn refusal(&self, letter_rows: bool) -> Option<String> {
        let refused = self.refused.as_deref().filter(|_| !self.changed())?;
        Some(refusal(&self.layout, refused, letter_rows))
    }

    /// Whether it has changes not saved.
    pub fn changed(&self) -> bool {
        self.layout != self.before
    }

    /// Whether it is as it was just saved.
    pub fn just_saved(&self) -> bool {
        self.saved && !self.changed()
    }

    pub fn can_undo(&self) -> bool {
        !self.undo.is_empty()
    }

    /// Keeps the squares as they are for Undo, before a stroke changes them.
    pub fn begin_stroke(&mut self) {
        if self.undo.len() == MOST_UNDO {
            self.undo.remove(0);
        }
        self.undo.push(self.layout.clone());
        self.stroke = true;
    }

    /// Whether a stroke is being made: the button went down on the board and
    /// hasn't come up or left it since.
    pub fn in_stroke(&self) -> bool {
        self.stroke
    }

    /// Ends a stroke, forgetting it when it changed nothing.
    pub fn end_stroke(&mut self) {
        if !std::mem::take(&mut self.stroke) {
            return;
        }
        if self.undo.last().is_some_and(|last| *last == self.layout) {
            self.undo.pop();
        }
    }

    pub fn undo(&mut self) {
        if let Some(mut last) = self.undo.pop() {
            // The name isn't a stroke's.
            last.name = self.layout.name.clone();
            self.layout = last;
        }
    }

    /// Paints the square with `brush`, and its images with a bonus or brick;
    /// a board has one start.
    pub fn paint(&mut self, row: usize, col: usize, brush: Brush, symmetry: Symmetry) {
        match brush {
            Brush::Start => self.layout.start = (row, col),
            Brush::Square(bonus) => {
                for (row, col) in symmetry.images(row, col, self.layout.dim()) {
                    self.layout.set_bonus(row, col, bonus);
                }
            }
        }
    }

    /// Makes every square plain, bricks and all; the start stays.
    pub fn clear(&mut self) {
        self.begin_stroke();
        let start = self.layout.start;
        self.layout = BoardLayout::blank(&self.layout.name, self.layout.dim());
        self.layout.start = start;
        self.end_stroke();
    }

    /// Why it can't be saved as it is, if it can't. `letter_rows` is whether
    /// the board's rows have the letters, not its columns.
    pub fn problem(&self, letter_rows: bool) -> Option<String> {
        if !self.layout.can_be_started() {
            return Some(
                tr!("The first word has nowhere to go: the start square (★) can't be a brick, and needs an open square beside it.")
                    .into(),
            );
        }
        multiplier_problem(&self.layout, letter_rows).or_else(|| name_problem(&self.layout.name))
    }
}

/// Why the engine refuses `layout`, in the app's words when its premium squares
/// are why, else as the engine has it in `problem`.
pub fn refusal(layout: &BoardLayout, problem: &str, letter_rows: bool) -> String {
    multiplier_problem(layout, letter_rows).unwrap_or_else(|| user_message(problem))
}

/// The rows and columns of `layout` along which one play could multiply a tile
/// by more than MAGPIE holds, if there are any, each with by how much. The
/// engine refuses such a layout too.
fn multiplier_problem(layout: &BoardLayout, letter_rows: bool) -> Option<String> {
    let most = layout.most_multiplied();
    let (rows, cols) = layout.potentials();
    let mut over = Vec::new();
    for (potentials, is_row) in [(rows, true), (cols, false)] {
        let label = |at: usize| crate::appearance::board_label(at, is_row, letter_rows);
        let mut first = 0;
        // Neighbours with the same potential are named together.
        for alike in potentials.chunk_by(|a, b| a == b) {
            let last = first + alike.len() - 1;
            if alike[0] > most {
                let lines = if first == last {
                    label(first)
                } else {
                    format!("{}–{}", label(first), label(last))
                };
                over.push(format!("{lines} (×{})", alike[0]));
            }
            first = last + 1;
        }
    }
    (!over.is_empty()).then(|| {
        // i18n: {lines} is rows and columns of the board, each with what a tile
        // could be multiplied by: "1–2 (×260), H (×732)".
        tr!(
            "One play could multiply a tile by more than {most}, the most MAGPIE can handle. Take some bonuses out of these rows and columns: {lines}",
            most,
            lines = over.join(", ")
        )
    })
}

/// Whether `name` is one of MAGPIE's own layouts, or what a GCG calls it.
fn is_built_in(name: &str) -> bool {
    [
        STANDARD_LAYOUT,
        "standard21",
        "CrosswordGame",
        "SuperCrosswordGame",
    ]
    .iter()
    .any(|known| known.eq_ignore_ascii_case(name))
}

/// Why a layout can't be saved under `name`, if it can't: the engine's
/// rules (src/impl/board_layout_files.c), said before it is asked.
pub fn name_problem(name: &str) -> Option<String> {
    if name.is_empty() {
        return Some(tr!("Give the layout a name to save it.").into());
    }
    let letter = |c: char| c.is_ascii_alphanumeric() || c == '-' || c == '_';
    if !name.chars().all(letter) || name.len() > MAX_LAYOUT_NAME {
        return Some(tr!(
            "A layout's name is letters, digits, - and _, at most {most} of them.",
            most = MAX_LAYOUT_NAME
        ));
    }
    is_built_in(name).then(|| {
        tr!(
            "{name} is MAGPIE's own layout. Give yours another name.",
            name
        )
    })
}

/// What a layout is called in the app's lists.
pub fn display_name(name: &str) -> &str {
    if name.is_empty() || is_built_in(name) {
        // i18n: the standard board, in a list of board layouts.
        trc!("board layout", "Standard")
    } else {
        name
    }
}

impl AppState {
    /// The board of the game shown, the standard one with no game.
    pub fn board(&self) -> BoardLayout {
        self.record
            .read()
            .as_ref()
            .map_or_else(BoardLayout::standard, |record| record.board())
    }

    /// Reads the engine's layouts, once it has the user's: in a browser,
    /// where the engine starts with none, the app's copies of them first.
    pub(crate) async fn load_board_layouts(mut self, engine: &Engine) {
        let mut refused = Vec::new();
        if crate::platform::WEB {
            for layout in crate::persist::load_layouts() {
                if let Err(error) = engine.save_layout(&layout).await {
                    self.report(tr!(
                        "Couldn't load the board layout {name}: {error}",
                        name = layout.name,
                        error
                    ));
                    // Kept and listed, to be changed or deleted.
                    refused.push(LayoutInfo {
                        layout,
                        built_in: false,
                        problem: Some(error.to_string()),
                    });
                }
            }
        }
        match engine.layouts().await {
            Ok(mut layouts) => {
                layouts.extend(refused);
                self.board_layouts.set(in_order(layouts));
            }
            Err(error) => self.report(tr!("Couldn't read the board layouts: {error}", error)),
        }
    }

    /// The layout new games are on, by its name to the engine: empty for the
    /// standard one, which a chosen one that is gone gives way to.
    pub fn new_game_layout(&self) -> String {
        let chosen = self.settings.peek().board_layout.clone();
        let known = self
            .board_layouts
            .peek()
            .iter()
            .any(|info| !info.built_in && info.problem.is_none() && info.layout.name == chosen);
        if known {
            chosen
        } else {
            String::new()
        }
    }

    /// Whether a game open in a tab is on the layout `name`, and whether one
    /// of them is a game against MAGPIE still being played.
    pub fn layout_in_use(&self, name: &str) -> (bool, bool) {
        let shown = self
            .record
            .peek()
            .as_ref()
            .is_some_and(|record| record.board().name == name);
        let mut used = shown;
        let mut playing = shown && self.session().is_some();
        for tab in &self.game_tabs.peek().tabs {
            let TabKind::Game(Some(snapshot)) = &tab.kind else {
                continue;
            };
            if magpie_client::types::GameRecord::gcg_layout(&snapshot.gcg).as_deref() == Some(name)
            {
                used = true;
                playing |= snapshot.play.is_some_and(|play| !play.finished);
            }
        }
        (used, playing)
    }

    /// Saves the layout being edited under its name.
    pub fn save_board_layout(mut self) {
        let Some(engine) = self.engine() else { return };
        let Some(draft) = self.layout_draft.peek().clone() else {
            return;
        };
        if draft.problem(false).is_some() {
            return;
        }
        let layout = draft.layout;
        // A game against MAGPIE under way is scored by the board it started
        // on, both players having seen it.
        // One it can't be played on is only put right.
        let refused = self
            .board_layouts
            .peek()
            .iter()
            .any(|info| info.layout.name == layout.name && info.problem.is_some());
        if !refused && self.layout_in_use(&layout.name).1 {
            self.report(tr!(
                "You are playing MAGPIE on {name}. Finish the game first, or save the layout under another name.",
                name = layout.name
            ));
            return;
        }
        spawn_forever(async move {
            if let Err(error) = engine.save_layout(&layout).await {
                self.report(tr!("Couldn't save the board layout: {error}", error));
                return;
            }
            {
                let mut layouts = self.board_layouts.write();
                layouts.retain(|info| info.layout.name != layout.name);
                layouts.push(LayoutInfo {
                    layout: layout.clone(),
                    built_in: false,
                    problem: None,
                });
                let ordered = in_order(std::mem::take(&mut *layouts));
                *layouts = ordered;
            }
            self.keep_board_layouts();
            self.show_changed_layout(&layout);
            // Edited on while it was being saved, it still has changes.
            if let Some(draft) = self.layout_draft.write().as_mut() {
                draft.saved_as = Some(layout.name.clone());
                draft.before = layout;
                draft.saved = true;
                draft.refused = None;
            }
        });
    }

    /// The games open on `layout` show it as it now is. Their scores are as
    /// recorded; the engine has the board from their next request.
    fn show_changed_layout(mut self, layout: &BoardLayout) {
        let on_it = self
            .record
            .peek()
            .as_ref()
            .is_some_and(|record| record.board().name == layout.name);
        if on_it {
            self.stop_analysis();
            if let Some(record) = self.record.write().as_mut() {
                record.layout = Some(layout.clone());
            }
        }
        for tab in &mut self.game_tabs.write().tabs {
            if let TabKind::Game(Some(snapshot)) = &mut tab.kind {
                if let Some(record) = snapshot.record.as_mut() {
                    if record.board().name == layout.name {
                        record.layout = Some(layout.clone());
                    }
                }
            }
        }
    }

    /// Deletes one of the user's layouts, unless a game open is on it.
    pub fn delete_board_layout(mut self, name: String) {
        let Some(engine) = self.engine() else { return };
        if self.layout_in_use(&name).0 {
            self.report(tr!(
                "A game open in a tab is on {name}. Close it before deleting the layout.",
                name
            ));
            return;
        }
        // A browser's engine was never given one it refuses.
        let in_engine = !crate::platform::WEB
            || !self
                .board_layouts
                .peek()
                .iter()
                .any(|info| info.layout.name == name && info.problem.is_some());
        spawn_forever(async move {
            if in_engine {
                if let Err(error) = engine.delete_layout(&name).await {
                    self.report(tr!("Couldn't delete the board layout: {error}", error));
                    return;
                }
            }
            self.board_layouts
                .write()
                .retain(|info| info.layout.name != name);
            self.keep_board_layouts();
            if self.settings.peek().board_layout == name {
                self.settings.write().board_layout.clear();
            }
            let editing = self
                .layout_draft
                .peek()
                .as_ref()
                .is_some_and(|draft| draft.saved_as.as_deref() == Some(name.as_str()));
            if editing {
                self.layout_draft.set(Some(LayoutDraft::blank()));
            }
        });
    }

    /// In a browser, keeps the user's layouts for the next visit's engine.
    fn keep_board_layouts(self) {
        if crate::platform::WEB {
            let own: Vec<BoardLayout> = self
                .board_layouts
                .peek()
                .iter()
                .filter(|info| !info.built_in)
                .map(|info| info.layout.clone())
                .collect();
            crate::persist::save_layouts(&own);
        }
    }

    /// Opens New game… with the layout `name` chosen.
    pub fn new_game_on_layout(mut self, name: &str) {
        self.settings.write().board_layout = name.to_string();
        self.open_game_dialog(Dialog::NewGame, false);
    }
}

/// The standard layout first, there whether or not the engine has read its
/// file yet (a browser's has not), then the user's by name.
fn in_order(mut layouts: Vec<LayoutInfo>) -> Vec<LayoutInfo> {
    layouts.retain(|info| !info.built_in);
    layouts.sort_by_key(|info| info.layout.name.to_lowercase());
    layouts.insert(
        0,
        LayoutInfo {
            layout: BoardLayout::standard(),
            built_in: true,
            problem: None,
        },
    );
    layouts
}

#[cfg(test)]
mod tests {
    use super::*;

    fn own(name: &str) -> LayoutInfo {
        LayoutInfo {
            layout: BoardLayout::blank(name, 15),
            built_in: false,
            problem: None,
        }
    }

    #[test]
    fn a_square_has_its_images_once_each() {
        assert_eq!(Symmetry::None.images(1, 2, 15), [(1, 2)]);
        assert_eq!(Symmetry::LeftRight.images(1, 2, 15), [(1, 2), (1, 12)]);
        assert_eq!(Symmetry::TopBottom.images(1, 2, 15), [(1, 2), (13, 2)]);
        assert_eq!(Symmetry::Quarters.images(1, 2, 15).len(), 4);
        assert_eq!(Symmetry::Eighths.images(1, 2, 15).len(), 8);
        // On the diagonal, a middle line and the center.
        assert_eq!(Symmetry::Eighths.images(3, 3, 15).len(), 4);
        assert_eq!(Symmetry::Eighths.images(7, 0, 15).len(), 4);
        assert_eq!(Symmetry::Eighths.images(7, 7, 15), [(7, 7)]);
        // The standard board is the same all eight ways.
        let standard = BoardLayout::standard();
        for row in 0..15 {
            for col in 0..15 {
                for (image_row, image_col) in Symmetry::Eighths.images(row, col, 15) {
                    assert_eq!(
                        standard.bonus(row, col),
                        standard.bonus(image_row, image_col)
                    );
                }
            }
        }
    }

    #[test]
    fn strokes_are_undone_whole() {
        let mut draft = LayoutDraft::open(&own("mine"));
        assert_eq!(draft.saved_as.as_deref(), Some("mine"));
        assert!(!draft.changed() && !draft.can_undo());
        let brick = Brush::Square(Bonus::Brick);
        draft.begin_stroke();
        draft.paint(0, 0, brick, Symmetry::Quarters);
        draft.paint(0, 1, brick, Symmetry::None);
        draft.end_stroke();
        assert!(draft.changed());
        assert_eq!(draft.layout.bonus(14, 14), Bonus::Brick);
        // A stroke that changes nothing isn't one to undo.
        draft.begin_stroke();
        draft.paint(0, 0, brick, Symmetry::None);
        draft.end_stroke();
        draft.layout.name = "other".into();
        draft.undo();
        assert_eq!(draft.layout.bonus(0, 0), Bonus::None);
        assert_eq!(draft.layout.bonus(0, 1), Bonus::None);
        assert_eq!(draft.layout.name, "other");
        assert!(!draft.can_undo());
    }

    #[test]
    fn says_which_rows_and_columns_multiply_by_too_much() {
        let mut draft = LayoutDraft::open(&own("mine"));
        let quadruple = Brush::Square(Bonus::QuadrupleWord);
        for col in 0..4 {
            draft.paint(0, col, quadruple, Symmetry::None);
            draft.paint(1, col + 4, quadruple, Symmetry::None);
        }
        for row in 5..11 {
            let triple = Brush::Square(Bonus::TripleWord);
            draft.paint(row, 14, triple, Symmetry::None);
        }
        let problem = draft.problem(false).unwrap();
        assert!(problem.contains("more than 255,"), "{problem}");
        assert!(problem.ends_with(": 1–2 (×260), O (×732)"), "{problem}");
        let lettered = draft.problem(true).unwrap();
        assert!(lettered.ends_with(": A–B (×260), 15 (×732)"), "{lettered}");
        // A brick in each, and no word covers them all.
        for (row, col) in [(0, 2), (1, 6), (8, 14)] {
            draft.paint(row, col, Brush::Square(Bonus::Brick), Symmetry::None);
        }
        assert_eq!(draft.problem(false), None);
        assert_eq!(multiplier_problem(&BoardLayout::standard(), false), None);
    }

    #[test]
    fn a_refused_layout_says_why_until_it_is_changed() {
        let mut draft = LayoutDraft::open(&LayoutInfo {
            problem: Some("(error 282) too much\n".into()),
            ..own("mine")
        });
        assert_eq!(draft.refusal(false).as_deref(), Some("too much"));
        draft.begin_stroke();
        draft.paint(0, 0, Brush::Square(Bonus::Brick), Symmetry::None);
        draft.end_stroke();
        assert_eq!(draft.refusal(false), None);
        draft.undo();
        assert!(draft.refusal(false).is_some());
        assert_eq!(LayoutDraft::open(&own("mine")).refusal(false), None);
        // For its premium squares, it says so as the editor does.
        let mut info = own("mine");
        info.problem = Some("(error 282) too much".into());
        for col in 0..4 {
            info.layout.set_bonus(0, col, Bonus::QuadrupleWord);
        }
        let refusal = LayoutDraft::open(&info).refusal(true).unwrap();
        assert!(refusal.ends_with(": A (×260)"), "{refusal}");
    }

    #[test]
    fn clearing_keeps_the_start() {
        let mut draft = LayoutDraft::open(&LayoutInfo {
            layout: BoardLayout::standard(),
            built_in: true,
            problem: None,
        });
        assert!(draft.saved_as.is_none() && draft.layout.name.is_empty());
        draft.begin_stroke();
        draft.paint(2, 3, Brush::Start, Symmetry::Eighths);
        draft.end_stroke();
        draft.clear();
        assert_eq!(draft.layout.start, (2, 3));
        assert!((0..15).all(|at| draft.layout.bonus(at, 0) == Bonus::None));
        draft.undo();
        assert_eq!(draft.layout.bonus(0, 0), Bonus::TripleWord);
        assert_eq!(draft.layout.start, (2, 3));
    }

    #[test]
    fn says_why_a_layout_cannot_be_saved() {
        let mut draft = LayoutDraft::blank();
        assert!(draft.problem(false).unwrap().contains("name"));
        draft.layout.name = "my-board_2".into();
        assert_eq!(draft.problem(false), None);
        draft.paint(7, 7, Brush::Square(Bonus::Brick), Symmetry::None);
        assert!(draft.problem(false).unwrap().contains("start square"));
        for bad in ["my board", "é", "a.b", "../x", &"x".repeat(41)] {
            assert!(name_problem(bad).unwrap().contains("letters"), "{bad}");
        }
        for taken in ["standard15", "Standard15", "crosswordgame"] {
            assert!(name_problem(taken).unwrap().contains("own"), "{taken}");
        }
        assert_eq!(name_problem(&"x".repeat(40)), None);
    }

    #[test]
    fn the_standard_layout_is_listed_first() {
        let names = |layouts: Vec<LayoutInfo>| -> Vec<String> {
            in_order(layouts)
                .into_iter()
                .map(|info| info.layout.name)
                .collect()
        };
        assert_eq!(names(Vec::new()), ["standard15"]);
        let standard = LayoutInfo {
            layout: BoardLayout::standard(),
            built_in: true,
            problem: None,
        };
        assert_eq!(
            names(vec![own("b"), standard, own("A")]),
            ["standard15", "A", "b"]
        );
        assert_eq!(display_name(""), "Standard");
        assert_eq!(display_name("CrosswordGame"), "Standard");
        assert_eq!(display_name("A"), "A");
    }
}
