//! The workspace's panels: which column each is in, in what order, and how
//! big. The user drags panels between columns and resizes them
//! (assets/dock.js); the layout is saved with the settings, and Settings ▸
//! Appearance ▸ Reset layout brings the default back.

use crate::state::AppState;
use dioxus::prelude::*;
use serde::{Deserialize, Serialize};

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum PanelId {
    Scores,
    /// The History, Engine and Analysis tabs, with the settings under the
    /// engine's.
    Engine,
    Board,
    Rack,
    Unseen,
}

impl PanelId {
    pub const ALL: [PanelId; 5] = [
        PanelId::Scores,
        PanelId::Engine,
        PanelId::Board,
        PanelId::Rack,
        PanelId::Unseen,
    ];

    /// Its name in the page (`data-panel`) and from assets/dock.js.
    pub fn key(self) -> &'static str {
        match self {
            PanelId::Scores => "scores",
            PanelId::Engine => "analysis",
            PanelId::Board => "board",
            PanelId::Rack => "rack",
            PanelId::Unseen => "unseen",
        }
    }

    pub fn from_key(key: &str) -> Option<PanelId> {
        PanelId::ALL.into_iter().find(|panel| panel.key() == key)
    }

    pub fn title(self) -> &'static str {
        match self {
            PanelId::Scores => "Scores",
            PanelId::Engine => "History and engine",
            PanelId::Board => "Board",
            PanelId::Rack => "Rack",
            PanelId::Unseen => "Unseen tiles",
        }
    }

    /// Whether it takes the room its column has to spare, by default; the
    /// others are as tall as their content.
    pub fn fills(self) -> bool {
        matches!(self, PanelId::Engine | PanelId::Board | PanelId::Unseen)
    }
}

/// A panel in a column.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Slot {
    pub panel: PanelId,
    /// Its share of the column's height, as a weight against the others';
    /// unset until the user resizes the column, and then the default:
    /// filling the room, or as tall as its content (`PanelId::fills`).
    #[serde(default)]
    pub size: Option<f64>,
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
}

/// Where a dragged panel goes, beside the panel it is dropped on: above or
/// below it in its column, or in a new column to its left or right.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Zone {
    Above,
    Below,
    Left,
    Right,
}

fn slot(panel: PanelId) -> Slot {
    Slot { panel, size: None }
}

impl Default for Layout {
    /// The scores over the history and analysis on the left, the board with
    /// the rack under it in the middle, and the unseen tiles on the right.
    fn default() -> Self {
        Layout {
            columns: vec![
                Column {
                    size: 500.0,
                    slots: vec![slot(PanelId::Scores), slot(PanelId::Engine)],
                },
                Column {
                    size: 620.0,
                    slots: vec![slot(PanelId::Board), slot(PanelId::Rack)],
                },
                Column {
                    size: 180.0,
                    slots: vec![slot(PanelId::Unseen)],
                },
            ],
        }
    }
}

fn valid_size(size: f64) -> bool {
    size.is_finite() && size > 0.0
}

impl Layout {
    /// This layout if it shows every panel once, with sizes that make
    /// sense; otherwise (a saved layout from another version) the default.
    pub fn sanitized(self) -> Layout {
        let mut seen = Vec::new();
        for column in &self.columns {
            if column.slots.is_empty() || !valid_size(column.size) {
                return Layout::default();
            }
            for slot in &column.slots {
                if seen.contains(&slot.panel) || slot.size.is_some_and(|size| !valid_size(size)) {
                    return Layout::default();
                }
                seen.push(slot.panel);
            }
        }
        if seen.len() == PanelId::ALL.len() {
            self
        } else {
            Layout::default()
        }
    }

    /// The column and place in it of `panel`.
    pub fn find(&self, panel: PanelId) -> Option<(usize, usize)> {
        self.columns
            .iter()
            .enumerate()
            .find_map(|(column_idx, column)| {
                column
                    .slots
                    .iter()
                    .position(|slot| slot.panel == panel)
                    .map(|slot_idx| (column_idx, slot_idx))
            })
    }

    /// Moves `panel` beside `target`. A column left empty goes; a new
    /// column takes half of the target's column's width. The panel moved
    /// starts at its default size in its new place. Returns whether the
    /// layout changed.
    pub fn move_panel(&mut self, panel: PanelId, target: PanelId, zone: Zone) -> bool {
        if panel == target {
            return false;
        }
        let (Some((from_column, from_slot)), Some(_)) = (self.find(panel), self.find(target))
        else {
            return false;
        };
        let alone = self.columns[from_column].slots.len() == 1;
        // A panel alone in its column, dropped beside it into a new column,
        // stays where it is.
        if alone && matches!(zone, Zone::Left | Zone::Right) {
            let (target_column, _) = self.find(target).unwrap_or_default();
            let beside = match zone {
                Zone::Left => target_column == from_column + 1,
                _ => target_column + 1 == from_column,
            };
            if beside {
                return false;
            }
        }
        self.columns[from_column].slots.remove(from_slot);
        if self.columns[from_column].slots.is_empty() {
            self.columns.remove(from_column);
        }
        let Some((target_column, target_slot)) = self.find(target) else {
            return false;
        };
        match zone {
            Zone::Above => self.columns[target_column]
                .slots
                .insert(target_slot, slot(panel)),
            Zone::Below => self.columns[target_column]
                .slots
                .insert(target_slot + 1, slot(panel)),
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
                        slots: vec![slot(panel)],
                    },
                );
            }
        }
        true
    }

    /// The columns' widths, as dragging a divider left them.
    pub fn resize_columns(&mut self, sizes: &[f64]) -> bool {
        if sizes.len() != self.columns.len() || !sizes.iter().all(|size| valid_size(*size)) {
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

    /// Each slot's CSS `flex` in its column. A panel sized by the user
    /// keeps its weight; an unsized one that fills takes the mean of the
    /// sized ones' weights (or 1), and the rest are as tall as their
    /// content. A column with nothing to fill lets its last panel take the
    /// room left.
    pub fn slot_flex(column: &Column) -> Vec<String> {
        let sized: Vec<f64> = column.slots.iter().filter_map(|slot| slot.size).collect();
        let fill_weight = if sized.is_empty() {
            1.0
        } else {
            sized.iter().sum::<f64>() / sized.len() as f64
        };
        let any_fills = column
            .slots
            .iter()
            .any(|slot| slot.size.is_some() || slot.panel.fills());
        let last = column.slots.len().saturating_sub(1);
        column
            .slots
            .iter()
            .enumerate()
            .map(|(slot_idx, slot)| match slot.size {
                Some(weight) => format!("{weight} {weight} 0px"),
                None if slot.panel.fills() => format!("{fill_weight} {fill_weight} 0px"),
                None if !any_fills && slot_idx == last => "1 1 auto".to_string(),
                None => "0 1 auto".to_string(),
            })
            .collect()
    }
}

/// Reads a saved layout, or the default if it can't be read (one from
/// another version, naming a panel this one doesn't have), so the rest of
/// the settings still load.
pub fn lenient<'de, D: serde::Deserializer<'de>>(deserializer: D) -> Result<Layout, D::Error> {
    let value = serde_json::Value::deserialize(deserializer)?;
    Ok(serde_json::from_value(value).unwrap_or_default())
}

/// What assets/dock.js reports: a panel dropped beside another, or the
/// columns or a column's panels resized (their sizes in pixels).
#[derive(Clone, Debug, Deserialize)]
#[serde(tag = "kind", rename_all = "camelCase")]
enum DockEvent {
    Move {
        panel: String,
        target: String,
        zone: Zone,
    },
    Columns {
        sizes: Vec<f64>,
    },
    Slots {
        column: usize,
        sizes: Vec<f64>,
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
                } => match (PanelId::from_key(&panel), PanelId::from_key(&target)) {
                    (Some(panel), Some(target)) => layout.move_panel(panel, target, zone),
                    _ => false,
                },
                DockEvent::Columns { sizes } => layout.resize_columns(&sizes),
                DockEvent::Slots { column, sizes } => layout.resize_slots(column, &sizes),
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

    fn panels(layout: &Layout) -> Vec<Vec<PanelId>> {
        layout
            .columns
            .iter()
            .map(|column| column.slots.iter().map(|slot| slot.panel).collect())
            .collect()
    }

    #[test]
    fn the_default_shows_every_panel_once() {
        let layout = Layout::default();
        assert_eq!(layout.clone().sanitized(), layout);
    }

    #[test]
    fn a_layout_missing_a_panel_is_replaced_by_the_default() {
        let mut layout = Layout::default();
        layout.columns[0].slots.pop();
        assert_eq!(layout.sanitized(), Layout::default());
        let mut doubled = Layout::default();
        doubled.columns[2].slots.push(slot(PanelId::Board));
        assert_eq!(doubled.sanitized(), Layout::default());
    }

    #[test]
    fn a_saved_layout_naming_an_unknown_panel_reads_as_the_default() {
        #[derive(Deserialize)]
        struct Saved {
            #[serde(deserialize_with = "lenient")]
            layout: Layout,
            theme: String,
        }
        let text = r#"{"layout": {"columns": [{"size": 1.0, "slots": [{"panel": "notes"}]}]}, "theme": "light"}"#;
        let saved: Saved = serde_json::from_str(text).unwrap();
        assert_eq!(saved.layout, Layout::default());
        assert_eq!(saved.theme, "light");
    }

    #[test]
    fn panels_move_above_and_below_others() {
        use PanelId::*;
        let mut layout = Layout::default();
        assert!(layout.move_panel(Rack, Scores, Zone::Above));
        assert_eq!(
            panels(&layout),
            vec![vec![Rack, Scores, Engine], vec![Board], vec![Unseen]]
        );
        assert!(layout.move_panel(Scores, Board, Zone::Below));
        assert_eq!(
            panels(&layout),
            vec![vec![Rack, Engine], vec![Board, Scores], vec![Unseen]]
        );
    }

    #[test]
    fn a_panel_dropped_at_a_side_makes_a_column_and_empty_columns_go() {
        use PanelId::*;
        let mut layout = Layout::default();
        assert!(layout.move_panel(Unseen, Board, Zone::Left));
        assert_eq!(
            panels(&layout),
            vec![vec![Scores, Engine], vec![Unseen], vec![Board, Rack]]
        );
        assert_eq!(layout.columns[1].size, 310.0);
        assert_eq!(layout.columns[2].size, 310.0);
        assert!(layout.move_panel(Rack, Unseen, Zone::Below));
        assert_eq!(
            panels(&layout),
            vec![vec![Scores, Engine], vec![Unseen, Rack], vec![Board]]
        );
        assert_eq!(layout.clone().sanitized(), layout);
    }

    #[test]
    fn a_lone_panel_dropped_beside_itself_stays() {
        use PanelId::*;
        let mut layout = Layout::default();
        let before = layout.clone();
        assert!(!layout.move_panel(Unseen, Rack, Zone::Right));
        assert_eq!(layout, before);
        assert!(!layout.move_panel(Board, Board, Zone::Above));
    }

    #[test]
    fn resizing_sets_every_size_or_none() {
        let mut layout = Layout::default();
        assert!(layout.resize_slots(0, &[120.0, 600.0]));
        assert_eq!(layout.columns[0].slots[0].size, Some(120.0));
        assert!(!layout.resize_slots(0, &[120.0]));
        assert!(!layout.resize_columns(&[1.0, f64::NAN, 1.0]));
        assert!(layout.resize_columns(&[1.0, 2.0, 1.0]));
        assert_eq!(layout.columns[1].size, 2.0);
    }

    #[test]
    fn unsized_panels_fill_or_fit_their_content() {
        let layout = Layout::default();
        assert_eq!(
            Layout::slot_flex(&layout.columns[0]),
            vec!["0 1 auto", "1 1 0px"]
        );
        let lone = Column {
            size: 1.0,
            slots: vec![slot(PanelId::Scores), slot(PanelId::Rack)],
        };
        assert_eq!(Layout::slot_flex(&lone), vec!["0 1 auto", "1 1 auto"]);
        let sized = Column {
            size: 1.0,
            slots: vec![
                Slot {
                    panel: PanelId::Scores,
                    size: Some(100.0),
                },
                slot(PanelId::Board),
                Slot {
                    panel: PanelId::Rack,
                    size: Some(300.0),
                },
            ],
        };
        assert_eq!(
            Layout::slot_flex(&sized),
            vec!["100 100 0px", "200 200 0px", "300 300 0px"]
        );
    }
}
