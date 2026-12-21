//! The workspace's panels: which column each is in, in what order, and how
//! big. The user drags panels between columns and resizes them
//! (assets/dock.js); the layout is saved with the settings, and Settings ▸
//! Appearance ▸ Reset layout brings the default back. History and Engine
//! are tabs: a box of them is one panel, and a tab dragged out of
//! its box becomes a box of its own (or joins another box's tabs). A box
//! of one tab has no tab to show: it is dragged by its grip, and dropped
//! on the middle of another box it joins that box's tabs.

use crate::state::{AppState, Tab};
use dioxus::prelude::*;
use serde::{Deserialize, Serialize};

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum PanelId {
    Scores,
    History,
    /// The engine's tabs, with the settings under them.
    Engine,
    Board,
    Rack,
    /// The tiles not on the board or the rack (components/side.rs).
    Unseen,
    /// The note on the move shown (notes.rs).
    Notes,
}

impl PanelId {
    pub const ALL: [PanelId; 7] = [
        PanelId::Scores,
        PanelId::History,
        PanelId::Engine,
        PanelId::Board,
        PanelId::Rack,
        PanelId::Unseen,
        PanelId::Notes,
    ];

    /// Its name in the page (`data-panel`, `data-tab`) and from
    /// assets/dock.js.
    pub fn key(self) -> &'static str {
        match self {
            PanelId::Scores => "scores",
            PanelId::History => "history",
            PanelId::Engine => "engine",
            PanelId::Board => "board",
            PanelId::Rack => "rack",
            PanelId::Unseen => "unseen",
            PanelId::Notes => "notes",
        }
    }

    pub fn from_key(key: &str) -> Option<PanelId> {
        PanelId::ALL.into_iter().find(|panel| panel.key() == key)
    }

    pub fn title(self) -> &'static str {
        match self {
            PanelId::Scores => "Scores",
            PanelId::History => "History",
            PanelId::Engine => "Engine",
            PanelId::Board => "Board",
            PanelId::Rack => "Rack",
            PanelId::Unseen => "Unseen tiles",
            PanelId::Notes => "Notes",
        }
    }

    /// The tab it is, if it is one of the tabs.
    pub fn tab(self) -> Option<Tab> {
        match self {
            PanelId::History => Some(Tab::History),
            PanelId::Engine => Some(Tab::Engine),
            _ => None,
        }
    }

    /// Whether it takes the room its column has to spare, by default; the
    /// others are as tall as their content. The unseen tiles fill too, so
    /// their box keeps its size as tiles are drawn.
    pub fn fills(self) -> bool {
        !matches!(self, PanelId::Scores | PanelId::Rack)
    }

    /// The least width its column keeps for it, in pixels, before the
    /// board takes the room or the column folds (assets/dock.js); the
    /// board's own is the dock's.
    pub fn min_width(self) -> u32 {
        match self {
            PanelId::Scores | PanelId::History => 260,
            PanelId::Engine => 360,
            PanelId::Board | PanelId::Rack => 380,
            PanelId::Unseen => 150,
            PanelId::Notes => 200,
        }
    }
}

/// A panel in a column: one of the panels, or a box of tabs.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Slot {
    /// The panel, or the box's tabs in order.
    pub panels: Vec<PanelId>,
    /// Its share of the column's height, as a weight against the others';
    /// unset until the user resizes the column, and then the default:
    /// filling the room, or as tall as its content (`PanelId::fills`).
    #[serde(default)]
    pub size: Option<f64>,
}

impl Slot {
    /// Whether it is a box of tabs (of one tab or more).
    pub fn is_tabs(&self) -> bool {
        !self.panels.is_empty() && self.panels.iter().all(|panel| panel.tab().is_some())
    }

    /// Its first panel, which names it in the page.
    pub fn lead(&self) -> PanelId {
        self.panels.first().copied().unwrap_or(PanelId::Scores)
    }

    fn fills(&self) -> bool {
        self.panels.iter().any(|panel| panel.fills())
    }

    /// The tab a box shows: of its tabs, the one picked most recently.
    pub fn shown(&self, order: &[Tab]) -> Option<Tab> {
        order
            .iter()
            .copied()
            .find(|tab| self.panels.iter().any(|panel| panel.tab() == Some(*tab)))
            .or_else(|| self.panels.iter().find_map(|panel| panel.tab()))
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Column {
    /// Its share of the width, as a weight against the other columns'.
    pub size: f64,
    pub slots: Vec<Slot>,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Layout {
    pub columns: Vec<Column>,
    /// Whether the columns' widths follow the window: the board's column as
    /// wide as the board is tall, so the board is as big as the window's
    /// height lets it be, and the other columns sharing the rest
    /// (assets/dock.js). Dragging a divider between columns turns it off;
    /// Reset layout turns it on again.
    pub fit: bool,
    /// The panels hidden (only the notes can be: Settings ▸ Appearance).
    pub hidden: Vec<PanelId>,
}

/// Where the notes are: Settings ▸ Appearance hides them or shows them
/// again under the unseen tiles, and they can be dragged anywhere.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NotesPlace {
    /// Under the unseen tiles, as at first.
    UnderUnseen,
    UnderHistory,
    Hidden,
    /// Wherever they were dragged.
    Elsewhere,
}

/// Where a dragged panel or tab goes, beside the panel it is dropped on:
/// above or below it in its column, in a new column to its left or right,
/// or (a tab, or a box of tabs) among its tabs.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Zone {
    Above,
    Below,
    Left,
    Right,
    Tabs,
}

fn slot(panel: PanelId) -> Slot {
    Slot {
        panels: vec![panel],
        size: None,
    }
}

/// The notes' share of the panel over them, in the default stacked
/// column: 20 of the unseen tiles' and their 45.
const NOTES_SHARE: f64 = 20.0 / 45.0;

fn sized(panel: PanelId, size: f64) -> Slot {
    Slot {
        panels: vec![panel],
        size: Some(size),
    }
}

/// The default layout's three shapes, which assets/dock.js picks among
/// to suit the window while the layout follows it: whichever gives the
/// board the most room with the Engine wide enough for its columns.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Arrangement {
    /// Wide windows: the scores over the history, the Engine, the board
    /// over the rack, and the unseen tiles over the notes.
    Four,
    /// Most laptops: the unseen tiles and the notes under the history,
    /// in its column, which leaves the board and the Engine the width a
    /// fourth column took.
    Stacked,
    /// Narrow, tall windows (one snapped to half the screen): the history,
    /// unseen tiles and notes in one column, and the board, its rack and
    /// the Engine under them in the other.
    EngineUnder,
}

impl Arrangement {
    pub const ALL: [Arrangement; 3] = [
        Arrangement::Four,
        Arrangement::Stacked,
        Arrangement::EngineUnder,
    ];

    pub fn key(self) -> &'static str {
        match self {
            Arrangement::Four => "four",
            Arrangement::Stacked => "stacked",
            Arrangement::EngineUnder => "under",
        }
    }

    pub fn from_key(key: &str) -> Option<Arrangement> {
        Arrangement::ALL.into_iter().find(|each| each.key() == key)
    }
}

/// The width the Engine panel needs for the Sim tab's default columns
/// (#, Play, Sc, Lv, Eq, W%, and It and the plies' as the settings show
/// them), at its text size and the column spacing, in pixels:
/// assets/dock.js gives it that much before the history and the unseen
/// tiles get more than their least, and keeps it before the board's last
/// pixels. Measured from the table's widest usual figures: "10", "8H
/// SNOWKED", "120", "EINRST", "+46.6 ±0.9", "75.94% ±1.20", "12.3k".
pub fn engine_need(settings: &crate::state::Settings) -> u32 {
    let margins = settings.shown_margin_confidence() > 0.0;
    // The columns' text, at 100%: the rank, play, score and leave, the
    // leave's value and PAT (Val, PAT, with their extra padding), equity
    // and win %.
    // Settings ▸ Move generation ▸ Columns shown: each hidden gives its
    // room back.
    let shown = settings.play_columns;
    let widths = [
        (shown.rank, 15.0),
        (shown.score, 26.0),
        (shown.leave, 50.0),
        (shown.leave_value, 44.0),
        (shown.pat, 44.0),
        (shown.equity, if margins { 40.0 + 31.0 } else { 40.0 }),
        (shown.win, if margins { 52.0 + 38.0 } else { 52.0 }),
    ];
    // The play's column always shows.
    let mut text = 92.0;
    let mut columns = 1.0;
    for (_, width) in widths.iter().filter(|(on, _)| *on) {
        text += width;
        columns += 1.0;
    }
    // Settings ▸ Move generation ▸ Raw equity column.
    if settings.raw_equity_column {
        text += 44.0;
        columns += 1.0;
    }
    if settings.show_iterations {
        text += 40.0;
        columns += 1.0;
    }
    if !settings.plies_on_click {
        // Each ply's score and bingo columns, either hidden.
        let shown = settings.play_columns;
        let per_ply = f64::from(u8::from(shown.ply_scores) + u8::from(shown.ply_bingos));
        let plies = f64::from(settings.show_plies);
        text += plies * per_ply * if margins { 70.0 } else { 40.0 };
        columns += per_ply * plies;
    }
    let zoom = f64::from(settings.engine_text_size.max(1)) / 100.0;
    // The table's outer padding, the panel's border and a scrollbar.
    let frame = 36.0;
    (text * zoom + f64::from(settings.column_spacing) * columns + frame).round() as u32
}

impl Default for Layout {
    /// From the left: the scores over the history, the engine, the board
    /// over the rack, and the unseen tiles over the note; assets/dock.js
    /// then picks the arrangement that suits the window.
    fn default() -> Self {
        Layout::arranged(Arrangement::Four)
    }
}

impl Layout {
    /// The default layout in `arrangement`, following the window.
    pub fn arranged(arrangement: Arrangement) -> Layout {
        // The history's column, holding the unseen tiles and the notes
        // too: the history takes 55% of what the scores leave, the unseen
        // tiles 25% and the notes 20%.
        let stacked_left = Column {
            size: 300.0,
            slots: vec![
                slot(PanelId::Scores),
                sized(PanelId::History, 55.0),
                sized(PanelId::Unseen, 25.0),
                sized(PanelId::Notes, 20.0),
            ],
        };
        let columns = match arrangement {
            Arrangement::Four => vec![
                Column {
                    size: 300.0,
                    slots: vec![slot(PanelId::Scores), slot(PanelId::History)],
                },
                Column {
                    size: 440.0,
                    slots: vec![slot(PanelId::Engine)],
                },
                Column {
                    size: 800.0,
                    slots: vec![slot(PanelId::Board), slot(PanelId::Rack)],
                },
                Column {
                    size: 220.0,
                    slots: vec![slot(PanelId::Unseen), slot(PanelId::Notes)],
                },
            ],
            Arrangement::Stacked => vec![
                stacked_left,
                Column {
                    size: 440.0,
                    slots: vec![slot(PanelId::Engine)],
                },
                Column {
                    size: 800.0,
                    slots: vec![slot(PanelId::Board), slot(PanelId::Rack)],
                },
            ],
            Arrangement::EngineUnder => vec![
                stacked_left,
                Column {
                    size: 800.0,
                    slots: vec![
                        slot(PanelId::Board),
                        slot(PanelId::Rack),
                        slot(PanelId::Engine),
                    ],
                },
            ],
        };
        Layout {
            columns,
            fit: true,
            hidden: Vec::new(),
        }
    }

    /// Which arrangement this layout is, while it still has one's shape
    /// (its sizes and the notes' place aside): moving a panel ends that, as
    /// dragging a divider ends following the window.
    pub fn arrangement(&self) -> Option<Arrangement> {
        let shape = |layout: &Layout| -> Vec<Vec<Vec<PanelId>>> {
            layout
                .columns
                .iter()
                .map(|column| {
                    column
                        .slots
                        .iter()
                        .map(|slot| slot.panels.clone())
                        .filter(|panels| panels != &[PanelId::Notes])
                        .collect()
                })
                .collect()
        };
        let mine = shape(self);
        Arrangement::ALL
            .into_iter()
            .find(|each| shape(&Layout::arranged(*each)) == mine)
    }

    /// Changes to `arrangement`, if this layout follows the window in
    /// another: the notes stay hidden if they were. Returns whether it
    /// changed.
    pub fn rearrange(&mut self, arrangement: Arrangement) -> bool {
        if !self.fit || self.arrangement().is_none_or(|each| each == arrangement) {
            return false;
        }
        let hidden = self.notes_place() == NotesPlace::Hidden;
        *self = Layout::arranged(arrangement);
        if hidden {
            self.place_notes(NotesPlace::Hidden);
        }
        true
    }
}

fn valid_size(size: f64) -> bool {
    size.is_finite() && size > 0.0
}

impl Layout {
    /// This layout if it shows every panel once, each tab in a box of
    /// tabs and every other panel alone, with sizes that make sense;
    /// otherwise (a saved layout from another version) the default.
    pub fn sanitized(self) -> Layout {
        let mut seen = Vec::new();
        for column in &self.columns {
            if column.slots.is_empty() || !valid_size(column.size) {
                return Layout::default();
            }
            for slot in &column.slots {
                if slot.panels.is_empty()
                    || (slot.panels.len() > 1 && !slot.is_tabs())
                    || slot.size.is_some_and(|size| !valid_size(size))
                {
                    return Layout::default();
                }
                for panel in &slot.panels {
                    if seen.contains(panel) {
                        return Layout::default();
                    }
                    seen.push(*panel);
                }
            }
        }
        for panel in &self.hidden {
            if seen.contains(panel) || *panel != PanelId::Notes {
                return Layout::default();
            }
            seen.push(*panel);
        }
        if seen.len() == PanelId::ALL.len() {
            self
        } else {
            Layout::default()
        }
    }

    /// Forgets the sizes of the unseen tiles' slot and the one right under
    /// it, for their default: the divider halfway down the window.
    pub fn reset_unseen_split(&mut self) {
        for column in self.columns.iter_mut() {
            if let Some(at) = column
                .slots
                .iter()
                .position(|slot| slot.panels == [PanelId::Unseen])
            {
                column.slots[at].size = None;
                if let Some(below) = column.slots.get_mut(at + 1) {
                    below.size = None;
                }
            }
        }
    }

    /// Where the notes are: right under the unseen tiles' or the history's
    /// box, hidden, or elsewhere.
    pub fn notes_place(&self) -> NotesPlace {
        if self.hidden.contains(&PanelId::Notes) {
            return NotesPlace::Hidden;
        }
        let under = |panel: PanelId| match (self.find(panel), self.find(PanelId::Notes)) {
            (Some((column, slot, _)), Some((notes_column, notes_slot, _))) => {
                column == notes_column && slot + 1 == notes_slot
            }
            _ => false,
        };
        if under(PanelId::Unseen) {
            NotesPlace::UnderUnseen
        } else if under(PanelId::History) {
            NotesPlace::UnderHistory
        } else {
            NotesPlace::Elsewhere
        }
    }

    /// Puts the notes under the unseen tiles or the history, or hides
    /// them; shown again, they start at their default size. Hidden, their
    /// share of the column goes to the panel over them, the others keeping
    /// theirs; shown again under a panel that has a share, they take
    /// theirs back from it (NOTES_SHARE of it, as at first).
    pub fn place_notes(&mut self, place: NotesPlace) {
        let anchor = match place {
            NotesPlace::UnderUnseen => PanelId::Unseen,
            NotesPlace::UnderHistory => PanelId::History,
            NotesPlace::Hidden => {
                if let Some((column, slot, _)) = self.find(PanelId::Notes) {
                    let share = self.columns[column].slots[slot].size;
                    let above = slot
                        .checked_sub(1)
                        .map(|above| &mut self.columns[column].slots[above]);
                    // The rack's size is its height, not a share.
                    let above = above.filter(|above| above.panels != [PanelId::Rack]);
                    if let (Some(share), Some(above)) = (share, above) {
                        if let Some(size) = above.size.as_mut() {
                            *size += share;
                        }
                    }
                }
                self.take(&[PanelId::Notes]);
                if !self.hidden.contains(&PanelId::Notes) {
                    self.hidden.push(PanelId::Notes);
                }
                return;
            }
            NotesPlace::Elsewhere => return,
        };
        if self.notes_place() == place {
            return;
        }
        self.hidden.retain(|panel| *panel != PanelId::Notes);
        self.take(&[PanelId::Notes]);
        if let Some((column, slot, _)) = self.find(anchor) {
            let slots = &mut self.columns[column].slots;
            let notes = match slots[slot].size.as_mut() {
                Some(size) => {
                    let share = *size * NOTES_SHARE;
                    *size -= share;
                    sized(PanelId::Notes, share)
                }
                None => self::slot(PanelId::Notes),
            };
            slots.insert(slot + 1, notes);
        }
    }

    /// Whether the History and Engine tabs are in boxes of their own, both
    /// shown at once.
    #[cfg(test)]
    pub fn tabs_apart(&self) -> bool {
        match (self.find(PanelId::History), self.find(PanelId::Engine)) {
            (Some((history_column, history_slot, _)), Some((engine_column, engine_slot, _))) => {
                (history_column, history_slot) != (engine_column, engine_slot)
            }
            _ => false,
        }
    }

    /// The column, the slot in it and the place in the slot of `panel`.
    pub fn find(&self, panel: PanelId) -> Option<(usize, usize, usize)> {
        self.columns
            .iter()
            .enumerate()
            .find_map(|(column_idx, column)| {
                column
                    .slots
                    .iter()
                    .enumerate()
                    .find_map(|(slot_idx, slot)| {
                        slot.panels
                            .iter()
                            .position(|each| *each == panel)
                            .map(|place| (column_idx, slot_idx, place))
                    })
            })
    }

    /// Takes `panels` out of their slots; a slot or column left empty goes.
    fn take(&mut self, panels: &[PanelId]) {
        for column in &mut self.columns {
            for slot in &mut column.slots {
                slot.panels.retain(|panel| !panels.contains(panel));
            }
            column.slots.retain(|slot| !slot.panels.is_empty());
        }
        self.columns.retain(|column| !column.slots.is_empty());
    }

    /// Moves `panel` beside `target`, or into its tabs (`Zone::Tabs`, at
    /// `index` among them). `tab_only` moves just that tab out of its box;
    /// otherwise the panel's whole slot moves. A column left empty goes; a
    /// new column takes half of the target's column's width. What moved
    /// starts at its default size in its new place. Returns whether the
    /// layout changed.
    pub fn move_panel(
        &mut self,
        panel: PanelId,
        tab_only: bool,
        target: PanelId,
        zone: Zone,
        index: usize,
    ) -> bool {
        let (Some((from_column, from_slot, _)), Some((target_column, target_slot, _))) =
            (self.find(panel), self.find(target))
        else {
            return false;
        };
        let source = self.columns[from_column].slots[from_slot].clone();
        let tab_only = tab_only && source.panels.len() > 1 && panel.tab().is_some();
        let moving = if tab_only {
            vec![panel]
        } else {
            source.panels.clone()
        };
        let same_slot = from_column == target_column && from_slot == target_slot;
        if zone == Zone::Tabs {
            let into = &self.columns[target_column].slots[target_slot];
            if !into.is_tabs() || !moving.iter().all(|each| each.tab().is_some()) {
                return false;
            }
            if same_slot && !tab_only {
                return false;
            }
            // Where it goes among the tabs left once it is out of them.
            let mut tabs = into.panels.clone();
            let mut at = index.min(tabs.len());
            if let Some(place) = tabs.iter().position(|each| *each == panel) {
                if tab_only && same_slot {
                    tabs.remove(place);
                    if place < at {
                        at -= 1;
                    }
                }
            }
            if same_slot {
                tabs.insert(at, panel);
                if tabs == into.panels {
                    return false;
                }
                self.columns[target_column].slots[target_slot].panels = tabs;
                return true;
            }
            self.take(&moving);
            let Some((column_idx, slot_idx, _)) = self.find(target) else {
                return false;
            };
            let panels = &mut self.columns[column_idx].slots[slot_idx].panels;
            let at = at.min(panels.len());
            for (offset, each) in moving.into_iter().enumerate() {
                panels.insert(at + offset, each);
            }
            return true;
        }
        if same_slot && !tab_only {
            return false;
        }
        // A slot alone in its column, dropped beside it into a new column,
        // stays where it is.
        let whole_column = !tab_only && self.columns[from_column].slots.len() == 1;
        if whole_column && matches!(zone, Zone::Left | Zone::Right) {
            let beside = match zone {
                Zone::Left => target_column == from_column + 1,
                _ => target_column + 1 == from_column,
            };
            if beside {
                return false;
            }
        }
        // The target is named by a panel that stays where it is.
        let anchor = self.columns[target_column].slots[target_slot]
            .panels
            .iter()
            .copied()
            .find(|each| !moving.contains(each));
        let Some(anchor) = anchor else {
            return false;
        };
        self.take(&moving);
        let Some((target_column, target_slot, _)) = self.find(anchor) else {
            return false;
        };
        let new_slot = Slot {
            panels: moving,
            size: None,
        };
        match zone {
            Zone::Above => self.columns[target_column]
                .slots
                .insert(target_slot, new_slot),
            Zone::Below | Zone::Tabs => self.columns[target_column]
                .slots
                .insert(target_slot + 1, new_slot),
            Zone::Left | Zone::Right => {
                let half = self.columns[target_column].size / 2.0;
                self.columns[target_column].size = half;
                let at = if zone == Zone::Left {
                    target_column
                } else {
                    target_column + 1
                };
                self.columns.insert(
                    at,
                    Column {
                        size: half,
                        slots: vec![new_slot],
                    },
                );
            }
        }
        true
    }

    /// The columns' widths, as dragging a divider left them: from then on
    /// they stay as set.
    pub fn resize_columns(&mut self, sizes: &[f64]) -> bool {
        if !self.set_column_sizes(sizes) {
            return false;
        }
        self.fit = false;
        true
    }

    /// The columns' widths fitted to the window, while they follow it.
    pub fn fit_columns(&mut self, sizes: &[f64]) -> bool {
        self.fit && self.set_column_sizes(sizes)
    }

    fn set_column_sizes(&mut self, sizes: &[f64]) -> bool {
        if sizes.len() != self.columns.len() || !sizes.iter().all(|size| valid_size(*size)) {
            return false;
        }
        let same = self
            .columns
            .iter()
            .zip(sizes)
            .all(|(column, size)| (column.size - size).abs() < 0.5);
        if same {
            return false;
        }
        for (column, size) in self.columns.iter_mut().zip(sizes) {
            column.size = *size;
        }
        true
    }

    /// The heights of a column's panels, as dragging a divider left them.
    pub fn resize_slots(&mut self, column_idx: usize, sizes: &[f64]) -> bool {
        let Some(column) = self.columns.get_mut(column_idx) else {
            return false;
        };
        if sizes.len() != column.slots.len() || !sizes.iter().all(|size| valid_size(*size)) {
            return false;
        }
        for (slot, size) in column.slots.iter_mut().zip(sizes) {
            slot.size = Some(*size);
        }
        true
    }

    /// The height the rack's divider was last dragged to, in pixels: the
    /// least its panel is (app.rs), its tiles growing into it, in two rows
    /// once it is tall enough for them (assets/dock.js, centerRack). It is
    /// never shorter than its tiles need.
    pub fn rack_height(slot: &Slot) -> Option<f64> {
        slot.size.filter(|_| slot.panels == [PanelId::Rack])
    }

    /// Each slot's CSS `flex` in its column. The rack is as tall as its
    /// content, or its divider's height (rack_height). Another panel sized by the user keeps its weight; an unsized one that fills takes the mean of the
    /// sized ones' weights (or 1), and the rest are as tall as their
    /// content. A column with nothing to fill lets its last panel take the
    /// room left.
    pub fn slot_flex(column: &Column) -> Vec<String> {
        // The rack is as tall as its tiles and arrows, or as its divider
        // was dragged to (rack_height): it takes no share of the column,
        // which would cut them off when the window is short.
        let rack = |slot: &Slot| slot.panels == [PanelId::Rack];
        let sized: Vec<f64> = column
            .slots
            .iter()
            .filter(|slot| !rack(slot))
            .filter_map(|slot| slot.size)
            .collect();
        let fill_weight = if sized.is_empty() {
            1.0
        } else {
            sized.iter().sum::<f64>() / sized.len() as f64
        };
        let any_fills = column
            .slots
            .iter()
            .any(|slot| !rack(slot) && (slot.size.is_some() || slot.fills()));
        let last = column.slots.len().saturating_sub(1);
        // The unseen tiles over a panel that fills, neither resized: the
        // divider between them halfway down the window, whatever tiles
        // are left (--stack-top is the columns' top, from assets/dock.js;
        // 4px is half the divider).
        let halves = |slot_idx: usize, slot: &Slot| {
            slot.panels == [PanelId::Unseen]
                && column.slots[slot_idx + 1..]
                    .iter()
                    .any(|below| below.size.is_none() && below.fills())
        };
        let board_over_filler = |slot_idx: usize, slot: &Slot| {
            slot.panels == [PanelId::Board]
                && column.slots[slot_idx + 1..]
                    .iter()
                    .any(|below| !rack(below) && below.size.is_none() && below.fills())
        };
        column
            .slots
            .iter()
            .enumerate()
            .map(|(slot_idx, slot)| match slot.size {
                // The board over a panel that fills (the Engine under it):
                // as tall as its square, which assets/dock.js works out
                // (--board-panel-h), and the panel below the rest.
                None if board_over_filler(slot_idx, slot) => {
                    "0 0 var(--board-panel-h, 60%)".to_string()
                }
                None if halves(slot_idx, slot) => {
                    "0 0 max(80px, calc(50vh - var(--stack-top, 0px) - 4px))".to_string()
                }
                _ if rack(slot) && !any_fills && slot_idx == last => "1 1 auto".to_string(),
                _ if rack(slot) => "0 0 auto".to_string(),
                Some(weight) => format!("{weight} {weight} 0px"),
                None if slot.fills() => format!("{fill_weight} {fill_weight} 0px"),
                None if !any_fills && slot_idx == last => "1 1 auto".to_string(),
                None => "0 1 auto".to_string(),
            })
            .collect()
    }
}

/// Reads a saved layout, or the default if it can't be read (one from
/// another version, naming a panel this one doesn't have), so the rest of
/// the settings still load. A slot named one panel before boxes of tabs
/// (`"panel"`), and `"engine"` was the box of all the tabs. The Analysis
/// tab became part of the History tab: a layout that has it loses it, and
/// its box if it was alone there. A layout from before the unseen tiles
/// and the note had panels of their own lacks them, and so reads as the
/// default (`Layout::sanitized`).
pub fn lenient<'de, D: serde::Deserializer<'de>>(deserializer: D) -> Result<Layout, D::Error> {
    let mut value = serde_json::Value::deserialize(deserializer)?;
    if let Some(columns) = value
        .get_mut("columns")
        .and_then(serde_json::Value::as_array_mut)
    {
        for column in columns.iter_mut() {
            if let Some(slots) = column
                .get_mut("slots")
                .and_then(serde_json::Value::as_array_mut)
            {
                for slot in slots.iter_mut() {
                    let Some(object) = slot.as_object_mut() else {
                        continue;
                    };
                    let Some(panel) = object.remove("panel") else {
                        continue;
                    };
                    let panels = if panel.as_str() == Some("engine") {
                        serde_json::json!(["history", "engine"])
                    } else {
                        serde_json::json!([panel])
                    };
                    object.entry("panels").or_insert(panels);
                }
                for slot in slots.iter_mut() {
                    if let Some(panels) = slot
                        .get_mut("panels")
                        .and_then(serde_json::Value::as_array_mut)
                    {
                        panels.retain(|panel| panel.as_str() != Some("analysis"));
                    }
                }
                slots.retain(|slot| {
                    slot.get("panels")
                        .and_then(serde_json::Value::as_array)
                        .is_none_or(|panels| !panels.is_empty())
                });
            }
        }
        columns.retain(|column| {
            column
                .get("slots")
                .and_then(serde_json::Value::as_array)
                .is_none_or(|slots| !slots.is_empty())
        });
    }
    Ok(serde_json::from_value(value).unwrap_or_default())
}

/// What assets/dock.js reports: a panel dropped beside another, or the
/// columns or a column's panels resized (their sizes in pixels).
#[derive(Clone, Debug, Deserialize)]
#[serde(tag = "kind", rename_all = "camelCase")]
enum DockEvent {
    /// A panel's slot, or (`tab`) just that tab, dropped beside `target`
    /// or among its tabs, at `index`.
    Move {
        panel: String,
        target: String,
        zone: Zone,
        #[serde(default)]
        tab: bool,
        #[serde(default)]
        index: usize,
    },
    Columns {
        sizes: Vec<f64>,
    },
    /// The columns' widths fitted to the window (`Layout::fit`).
    Fit {
        sizes: Vec<f64>,
    },
    Slots {
        column: usize,
        sizes: Vec<f64>,
    },
    /// The arrangement that suits the window better than the one shown.
    Arrange {
        arrangement: String,
    },
}

/// Starts the dock module; its drags arrive here for as long as the app
/// runs.
pub fn run_dock(state: AppState) {
    spawn(async move {
        let mut channel = document::eval(concat!(
            include_str!("../assets/dock.js"),
            "\ninstallDock((event) => dioxus.send(event));\nawait new Promise(() => {});"
        ));
        while let Ok(event) = channel.recv::<DockEvent>().await {
            let mut settings = state.settings;
            let mut layout = settings.read().layout.clone().sanitized();
            let changed = match event {
                DockEvent::Move {
                    panel,
                    target,
                    zone,
                    tab,
                    index,
                } => match (PanelId::from_key(&panel), PanelId::from_key(&target)) {
                    (Some(panel), Some(target)) => {
                        let moved = layout.move_panel(panel, tab, target, zone, index);
                        // A tab dropped somewhere shows there.
                        if moved && tab {
                            if let Some(tab) = panel.tab() {
                                state.select_tab(tab);
                            }
                        }
                        moved
                    }
                    _ => false,
                },
                DockEvent::Columns { sizes } => layout.resize_columns(&sizes),
                DockEvent::Fit { sizes } => layout.fit_columns(&sizes),
                DockEvent::Slots { column, sizes } => layout.resize_slots(column, &sizes),
                DockEvent::Arrange { arrangement } => {
                    Arrangement::from_key(&arrangement).is_some_and(|each| layout.rearrange(each))
                }
            };
            if changed {
                settings.write().layout = layout;
            }
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use PanelId::*;

    fn panels(layout: &Layout) -> Vec<Vec<Vec<PanelId>>> {
        layout
            .columns
            .iter()
            .map(|column| {
                column
                    .slots
                    .iter()
                    .map(|slot| slot.panels.clone())
                    .collect()
            })
            .collect()
    }

    fn moved(layout: &mut Layout, panel: PanelId, target: PanelId, zone: Zone) -> bool {
        layout.move_panel(panel, false, target, zone, 0)
    }

    /// The scores over a box of both tabs, the board over the rack, and the
    /// unseen tiles over the note.
    fn combined() -> Layout {
        Layout {
            columns: vec![
                Column {
                    size: 500.0,
                    slots: vec![
                        slot(Scores),
                        Slot {
                            panels: vec![History, Engine],
                            size: None,
                        },
                    ],
                },
                Column {
                    size: 800.0,
                    slots: vec![slot(Board), slot(Rack)],
                },
                Column {
                    size: 200.0,
                    slots: vec![slot(Unseen), slot(Notes)],
                },
            ],
            fit: true,
            hidden: Vec::new(),
        }
    }

    #[test]
    fn the_notes_go_under_the_history_or_hide_and_come_back() {
        let mut layout = Layout::default();
        assert_eq!(layout.notes_place(), NotesPlace::UnderUnseen);
        layout.place_notes(NotesPlace::UnderHistory);
        assert_eq!(layout.notes_place(), NotesPlace::UnderHistory);
        assert_eq!(
            panels(&layout),
            vec![
                vec![vec![Scores], vec![History], vec![Notes]],
                vec![vec![Engine]],
                vec![vec![Board], vec![Rack]],
                vec![vec![Unseen]],
            ]
        );
        layout.place_notes(NotesPlace::Hidden);
        assert_eq!(layout.notes_place(), NotesPlace::Hidden);
        // Hidden, the layout is still whole, and stays as it is.
        let kept = layout.clone().sanitized();
        assert_eq!(kept, layout);
        assert!(layout.find(Notes).is_none());
        layout.place_notes(NotesPlace::UnderUnseen);
        assert_eq!(layout, Layout::default());
        // With the History tab in a box with the Engine's, under that box.
        let mut layout = combined();
        layout.place_notes(NotesPlace::UnderHistory);
        assert_eq!(layout.notes_place(), NotesPlace::UnderHistory);
        assert_eq!(layout.clone().sanitized(), layout);
    }

    #[test]
    fn hidden_notes_give_their_share_to_the_unseen_tiles_and_take_it_back() {
        let stacked = Layout::arranged(Arrangement::Stacked);
        let sizes = |layout: &Layout| -> Vec<Option<f64>> {
            layout.columns[0]
                .slots
                .iter()
                .map(|slot| slot.size)
                .collect()
        };
        let mut layout = stacked.clone();
        layout.place_notes(NotesPlace::Hidden);
        // The history keeps its 55; the unseen tiles have the notes' 20 too.
        assert_eq!(sizes(&layout), [None, Some(55.0), Some(45.0)]);
        layout.place_notes(NotesPlace::UnderUnseen);
        let back = sizes(&layout);
        assert_eq!(back.len(), 4);
        assert_eq!(back[1], Some(55.0));
        assert!((back[2].unwrap() - 25.0).abs() < 1e-9);
        assert!((back[3].unwrap() - 20.0).abs() < 1e-9);
    }

    #[test]
    fn the_default_shows_every_panel_once_with_the_tabs_apart() {
        let layout = Layout::default();
        assert_eq!(layout.clone().sanitized(), layout);
        assert_eq!(
            panels(&layout),
            vec![
                vec![vec![Scores], vec![History]],
                vec![vec![Engine]],
                vec![vec![Board], vec![Rack]],
                vec![vec![Unseen], vec![Notes]],
            ]
        );
        assert!(layout.tabs_apart());
        assert!(!combined().tabs_apart());
        assert_eq!(combined().sanitized(), combined());
    }

    #[test]
    fn a_layout_missing_a_panel_is_replaced_by_the_default() {
        let mut layout = combined();
        layout.columns[0].slots.pop();
        assert_eq!(layout.sanitized(), Layout::default());
        let mut doubled = combined();
        doubled.columns[1].slots.push(slot(Board));
        assert_eq!(doubled.sanitized(), Layout::default());
        // Only tabs share a box.
        let mut mixed = combined();
        mixed.columns[1].slots.pop();
        mixed.columns[0].slots[1].panels.push(Rack);
        assert_eq!(mixed.sanitized(), Layout::default());
    }

    #[test]
    fn a_saved_layout_naming_an_unknown_panel_reads_as_the_default() {
        #[derive(Deserialize)]
        struct Saved {
            #[serde(deserialize_with = "lenient")]
            layout: Layout,
            theme: String,
        }
        let text = r#"{"layout": {"columns": [{"size": 1.0, "slots": [{"panel": "clock"}]}]}, "theme": "light"}"#;
        let saved: Saved = serde_json::from_str(text).unwrap();
        assert_eq!(saved.layout, Layout::default());
        assert_eq!(saved.theme, "light");
    }

    #[test]
    fn a_layout_from_before_the_unseen_and_notes_panels_reads_as_the_default() {
        #[derive(Deserialize)]
        struct Saved {
            #[serde(deserialize_with = "lenient")]
            layout: Layout,
        }
        let text = r#"{"layout": {"columns": [
            {"size": 500.0, "slots": [{"panels": ["scores"]}, {"panels": ["history", "engine"], "size": 300.0}]},
            {"size": 800.0, "slots": [{"panels": ["board"]}, {"panels": ["rack"]}]}
        ]}}"#;
        let saved: Saved = serde_json::from_str(text).unwrap();
        assert_eq!(saved.layout.sanitized(), Layout::default());
    }

    #[test]
    fn panels_move_above_and_below_others() {
        let mut layout = combined();
        assert!(moved(&mut layout, Rack, Scores, Zone::Above));
        assert_eq!(
            panels(&layout)[..2],
            [
                vec![vec![Rack], vec![Scores], vec![History, Engine]],
                vec![vec![Board]]
            ]
        );
        assert!(moved(&mut layout, Scores, Board, Zone::Below));
        assert_eq!(
            panels(&layout)[..2],
            [
                vec![vec![Rack], vec![History, Engine]],
                vec![vec![Board], vec![Scores]]
            ]
        );
    }

    #[test]
    fn a_panel_dropped_at_a_side_makes_a_column_and_empty_columns_go() {
        let mut layout = combined();
        assert!(moved(&mut layout, Rack, Board, Zone::Left));
        assert_eq!(
            panels(&layout)[..3],
            [
                vec![vec![Scores], vec![History, Engine]],
                vec![vec![Rack]],
                vec![vec![Board]]
            ]
        );
        assert_eq!(layout.columns[1].size, 400.0);
        assert_eq!(layout.columns[2].size, 400.0);
        assert!(moved(&mut layout, Scores, Rack, Zone::Below));
        assert_eq!(
            panels(&layout)[..3],
            [
                vec![vec![History, Engine]],
                vec![vec![Rack], vec![Scores]],
                vec![vec![Board]]
            ]
        );
        assert_eq!(layout.clone().sanitized(), layout);
    }

    #[test]
    fn a_tab_dragged_out_makes_a_box_of_its_own() {
        let mut layout = combined();
        // Engine to a new column right of the board.
        assert!(layout.move_panel(Engine, true, Board, Zone::Right, 0));
        assert_eq!(
            panels(&layout)[..3],
            [
                vec![vec![Scores], vec![History]],
                vec![vec![Board], vec![Rack]],
                vec![vec![Engine]]
            ]
        );
        assert!(layout.tabs_apart());
        // History over it.
        assert!(layout.move_panel(History, true, Engine, Zone::Above, 0));
        assert_eq!(
            panels(&layout)[..3],
            [
                vec![vec![Scores]],
                vec![vec![Board], vec![Rack]],
                vec![vec![History], vec![Engine]]
            ]
        );
        assert_eq!(layout.clone().sanitized(), layout);
    }

    #[test]
    fn a_tab_splits_off_its_own_box() {
        let mut layout = combined();
        assert!(layout.move_panel(History, true, History, Zone::Below, 0));
        assert_eq!(
            panels(&layout)[0],
            vec![vec![Scores], vec![Engine], vec![History]]
        );
        // A lone tab dropped on its own box stays.
        assert!(!layout.move_panel(History, true, History, Zone::Above, 0));
    }

    #[test]
    fn tabs_join_other_boxes_and_reorder() {
        let mut layout = combined();
        assert!(layout.move_panel(Engine, true, Board, Zone::Right, 0));
        // Back beside History, first.
        assert!(layout.move_panel(Engine, true, History, Zone::Tabs, 0));
        assert_eq!(
            panels(&layout)[0],
            vec![vec![Scores], vec![Engine, History]]
        );
        assert_eq!(layout.columns.len(), 3);
        // Within its box, to the end.
        assert!(layout.move_panel(Engine, true, Engine, Zone::Tabs, 2));
        assert_eq!(panels(&layout)[0][1], vec![History, Engine]);
        assert!(!layout.move_panel(Engine, true, Engine, Zone::Tabs, 2));
        // A whole box joins another; panels that aren't tabs don't.
        assert!(layout.move_panel(Engine, true, Board, Zone::Left, 0));
        assert!(moved(&mut layout, Engine, History, Zone::Tabs));
        assert_eq!(panels(&layout)[0][1], vec![Engine, History]);
        assert!(!moved(&mut layout, Rack, History, Zone::Tabs));
        assert!(!moved(&mut layout, History, Board, Zone::Tabs));
        assert!(!moved(&mut layout, Notes, History, Zone::Tabs));
        assert_eq!(layout.clone().sanitized(), layout);
        // The default's lone boxes join, the one dropped on the other's
        // middle going after its tab.
        let mut apart = Layout::default();
        assert!(apart.move_panel(Engine, false, History, Zone::Tabs, 1));
        assert_eq!(panels(&apart)[0], vec![vec![Scores], vec![History, Engine]]);
        assert_eq!(apart.columns.len(), 3);
    }

    #[test]
    fn the_tab_a_box_shows_is_its_latest() {
        let both = Slot {
            panels: vec![History, Engine],
            size: None,
        };
        let order = [Tab::Engine, Tab::History];
        assert_eq!(both.shown(&order), Some(Tab::Engine));
        assert_eq!(slot(Scores).shown(&order), None);
        assert_eq!(slot(History).shown(&order), Some(Tab::History));
    }

    #[test]
    fn a_saved_layout_with_the_analysis_tab_loses_it() {
        #[derive(Deserialize)]
        struct Saved {
            #[serde(deserialize_with = "lenient")]
            layout: Layout,
        }
        let text = r#"{"layout": {"columns": [
            {"size": 500.0, "slots": [{"panels": ["scores"]}, {"panels": ["history", "analysis", "engine"]}]},
            {"size": 620.0, "slots": [{"panels": ["board"]}, {"panels": ["rack"]}]},
            {"size": 180.0, "slots": [{"panels": ["analysis"]}]},
            {"size": 200.0, "slots": [{"panels": ["unseen"]}, {"panels": ["notes"]}]}
        ]}}"#;
        let saved: Saved = serde_json::from_str(text).unwrap();
        assert_eq!(
            panels(&saved.layout),
            vec![
                vec![vec![Scores], vec![History, Engine]],
                vec![vec![Board], vec![Rack]],
                vec![vec![Unseen], vec![Notes]],
            ]
        );
        assert_eq!(saved.layout.clone().sanitized(), saved.layout);
    }

    #[test]
    fn a_layout_saved_with_boxes_reads_back() {
        let mut layout = combined();
        assert!(layout.move_panel(Engine, true, Board, Zone::Right, 0));
        #[derive(Deserialize)]
        struct Saved {
            #[serde(deserialize_with = "lenient")]
            layout: Layout,
        }
        let text = format!(
            r#"{{"layout": {}}}"#,
            serde_json::to_string(&layout).unwrap()
        );
        let saved: Saved = serde_json::from_str(&text).unwrap();
        assert_eq!(saved.layout, layout);
    }

    #[test]
    fn a_lone_panel_dropped_beside_itself_stays() {
        let mut layout = combined();
        assert!(moved(&mut layout, Rack, Board, Zone::Right));
        let before = layout.clone();
        assert!(!moved(&mut layout, Rack, Board, Zone::Right));
        assert_eq!(layout, before);
        assert!(!moved(&mut layout, Board, Board, Zone::Above));
    }

    #[test]
    fn resizing_sets_every_size_or_none() {
        let mut layout = combined();
        assert!(layout.resize_slots(0, &[120.0, 600.0]));
        assert_eq!(layout.columns[0].slots[0].size, Some(120.0));
        assert!(!layout.resize_slots(0, &[120.0]));
        assert!(!layout.resize_columns(&[1.0, f64::NAN, 1.0]));
        assert!(layout.resize_columns(&[1.0, 2.0, 1.0]));
        assert_eq!(layout.columns[1].size, 2.0);
    }

    #[test]
    fn columns_follow_the_window_until_a_divider_is_dragged() {
        let mut layout = combined();
        assert!(layout.fit);
        assert!(layout.fit_columns(&[640.0, 900.0, 200.0]));
        assert_eq!(layout.columns[1].size, 900.0);
        assert!(!layout.fit_columns(&[640.0, 900.0, 200.0]));
        assert!(layout.resize_columns(&[700.0, 840.0, 200.0]));
        assert!(!layout.fit);
        assert!(!layout.fit_columns(&[640.0, 900.0, 200.0]));
        assert_eq!(layout.columns[0].size, 700.0);
        // A layout saved before it could follow the window does.
        let saved: Layout = serde_json::from_str(
            r#"{"columns": [{"size": 1.0, "slots": [{"panels": ["board"]}]}]}"#,
        )
        .unwrap();
        assert!(saved.fit);
    }

    #[test]
    fn unsized_panels_fill_or_fit_their_content() {
        let layout = Layout::default();
        assert_eq!(
            Layout::slot_flex(&layout.columns[0]),
            vec!["0 1 auto", "1 1 0px"]
        );
        // The unseen tiles reach halfway down the window, whatever tiles
        // are left; the note takes the rest.
        assert_eq!(
            Layout::slot_flex(&layout.columns[3]),
            vec![
                "0 0 max(80px, calc(50vh - var(--stack-top, 0px) - 4px))",
                "1 1 0px"
            ]
        );
        let lone = Column {
            size: 1.0,
            slots: vec![slot(Scores), slot(Rack)],
        };
        assert_eq!(Layout::slot_flex(&lone), vec!["0 1 auto", "1 1 auto"]);
        let sized = Column {
            size: 1.0,
            slots: vec![
                Slot {
                    panels: vec![Scores],
                    size: Some(100.0),
                },
                slot(Board),
                Slot {
                    panels: vec![Rack],
                    size: Some(300.0),
                },
            ],
        };
        // The rack keeps to its content, whatever its divider was dragged to.
        assert_eq!(
            Layout::slot_flex(&sized),
            vec!["100 100 0px", "100 100 0px", "0 0 auto"]
        );
    }

    #[test]
    fn each_arrangement_shows_every_panel_and_is_known_by_its_shape() {
        for arrangement in Arrangement::ALL {
            let layout = Layout::arranged(arrangement);
            assert_eq!(layout.clone().sanitized(), layout);
            assert_eq!(layout.arrangement(), Some(arrangement));
            assert!(layout.fit);
        }
        // Sizes and the notes' place aside.
        let mut resized = Layout::arranged(Arrangement::Stacked);
        resized.columns[0].size = 412.0;
        resized.place_notes(NotesPlace::Hidden);
        assert_eq!(resized.arrangement(), Some(Arrangement::Stacked));
        // A panel moved is the user's layout.
        let mut moved = Layout::default();
        assert!(moved.move_panel(Unseen, false, Engine, Zone::Below, 0));
        assert_eq!(moved.arrangement(), None);
    }

    #[test]
    fn the_layout_changes_arrangement_only_while_it_follows_the_window() {
        let mut layout = Layout::default();
        layout.place_notes(NotesPlace::Hidden);
        assert!(layout.rearrange(Arrangement::EngineUnder));
        assert_eq!(layout.arrangement(), Some(Arrangement::EngineUnder));
        // The notes stay hidden.
        assert_eq!(layout.notes_place(), NotesPlace::Hidden);
        assert!(!layout.rearrange(Arrangement::EngineUnder));
        // A divider dragged: it stays as set.
        assert!(layout.resize_columns(&[300.0, 900.0]));
        assert!(!layout.rearrange(Arrangement::Four));
        // A panel moved: so does it.
        let mut moved = Layout::default();
        assert!(moved.move_panel(Unseen, false, Engine, Zone::Below, 0));
        assert!(!moved.rearrange(Arrangement::Stacked));
    }

    #[test]
    fn the_history_column_splits_and_the_board_tops_the_engine() {
        let stacked = Layout::arranged(Arrangement::Stacked);
        assert_eq!(
            Layout::slot_flex(&stacked.columns[0]),
            vec!["0 1 auto", "55 55 0px", "25 25 0px", "20 20 0px"]
        );
        let under = Layout::arranged(Arrangement::EngineUnder);
        assert_eq!(
            Layout::slot_flex(&under.columns[1]),
            vec!["0 0 var(--board-panel-h, 60%)", "0 0 auto", "1 1 0px"]
        );
    }

    #[test]
    fn the_engine_needs_room_for_its_columns() {
        let mut settings = crate::state::Settings::default();
        let need = engine_need(&settings);
        // With Val and PAT, which the engine reports while the bag has tiles.
        assert!((500..=620).contains(&need), "{need}");
        settings.raw_equity_column = true;
        assert!(engine_need(&settings) > need + 40);
        settings.raw_equity_column = false;
        settings.engine_text_size = 150;
        assert!(engine_need(&settings) > need + 150);
        settings.engine_text_size = 100;
        settings.plies_on_click = false;
        assert!(engine_need(&settings) > need + 200);
        settings.plies_on_click = true;
        // Columns hidden give their room back.
        settings.play_columns.leave_value = false;
        settings.play_columns.pat = false;
        assert!(engine_need(&settings) < need - 80);
    }
}
