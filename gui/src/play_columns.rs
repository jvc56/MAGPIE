//! The Moves and Sim lists' columns: their order, one for both lists, which
//! a heading dragged or its right-click menu changes; and which show, each
//! list's own, which that menu and the settings change (Settings ▸ Move
//! generation and Settings ▸ Simulation, Columns shown).

use crate::state::{AppState, PlayColumns, Settings};
use crate::tabs::EngineTab;
use dioxus::prelude::*;
use serde::{Deserialize, Serialize};

/// The list of plays whose columns are meant: each shows its own.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PlayList {
    Moves,
    Sim,
}

impl PlayList {
    /// The list the Engine tab `tab` shows its plays in.
    pub fn of(tab: EngineTab) -> PlayList {
        match tab {
            EngineTab::Sim => PlayList::Sim,
            _ => PlayList::Moves,
        }
    }

    /// The columns it shows at first.
    fn default_columns(self) -> PlayColumns {
        match self {
            PlayList::Moves => PlayColumns::default(),
            PlayList::Sim => PlayColumns::sim_default(),
        }
    }
}

/// A column of the Moves and Sim lists. A sim's plies, two columns each at
/// most, are one here, and move together.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum PlayColumn {
    Rank,
    Play,
    Score,
    Leave,
    LeaveValue,
    Pat,
    RawEquity,
    /// The equity before any sim. Settings saved while the Sim list had it
    /// apart, as adjusted equity, may name it so.
    #[serde(alias = "adjustedEquity")]
    Equity,
    SimEquity,
    Win,
    Utility,
    Iterations,
    Plies,
}

impl PlayColumn {
    /// Every column, in the order they start in.
    pub const ALL: [PlayColumn; 13] = [
        PlayColumn::Rank,
        PlayColumn::Play,
        PlayColumn::Score,
        PlayColumn::Leave,
        PlayColumn::LeaveValue,
        PlayColumn::Pat,
        PlayColumn::RawEquity,
        PlayColumn::Equity,
        PlayColumn::SimEquity,
        PlayColumn::Win,
        PlayColumn::Utility,
        PlayColumn::Iterations,
        PlayColumn::Plies,
    ];

    /// Its name in the page, as assets/column-drag.js reports it and as it
    /// is saved.
    pub fn key(self) -> &'static str {
        match self {
            PlayColumn::Rank => "rank",
            PlayColumn::Play => "play",
            PlayColumn::Score => "score",
            PlayColumn::Leave => "leave",
            PlayColumn::LeaveValue => "leaveValue",
            PlayColumn::Pat => "pat",
            PlayColumn::RawEquity => "rawEquity",
            PlayColumn::Equity => "equity",
            PlayColumn::Win => "win",
            PlayColumn::Utility => "utility",
            PlayColumn::SimEquity => "simEquity",
            PlayColumn::Iterations => "iterations",
            PlayColumn::Plies => "plies",
        }
    }

    /// Its heading, or a name as short.
    pub fn label(self) -> &'static str {
        match self {
            PlayColumn::Rank => "#",
            PlayColumn::Play => trc!("noun", "Play"),
            // i18n: Sc: Score, the points the play scores; at most ~4 characters.
            PlayColumn::Score => trc!("column heading", "Sc"),
            // i18n: Lv: Leave, the tiles the play keeps on the rack; at most ~4 characters.
            PlayColumn::Leave => trc!("column heading", "Lv"),
            // i18n: Val: Leave value, what the tiles kept are worth; at most ~4 characters.
            PlayColumn::LeaveValue => trc!("column heading", "Val"),
            // i18n: PAT: the positional adjustment (for what the play opens or blocks), an engine's term; at most ~4 characters.
            PlayColumn::Pat => trc!("column heading", "PAT"),
            // i18n: Raw: Raw equity, the score and the leave's own value; at most ~4 characters.
            PlayColumn::RawEquity => trc!("column heading", "Raw"),
            // i18n: Eq: Equity, the play's value before any sim: its score and its leave's, with PAT and pool shift; at most ~4 characters.
            PlayColumn::Equity => trc!("column heading", "Eq"),
            // i18n: W%: Win percentage, the play's chance of winning the game; at most ~4 characters.
            PlayColumn::Win => trc!("column heading", "W%"),
            // i18n: BU: Blended utility, win % blended with spread; at most ~4 characters.
            PlayColumn::Utility => trc!("column heading", "BU"),
            // i18n: SEq: Sim equity, the play's average equity over a sim's rollouts; at most ~4 characters.
            PlayColumn::SimEquity => trc!("column heading", "SEq"),
            // i18n: It: Iterations, how many rollouts the sim gave the play; at most ~4 characters.
            PlayColumn::Iterations => trc!("column heading", "It"),
            PlayColumn::Plies => tr!("Plies"),
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            PlayColumn::Rank => tr!("Rank"),
            PlayColumn::Play => trc!("noun", "Play"),
            PlayColumn::Score => trc!("noun", "Score"),
            PlayColumn::Leave => trc!("noun", "Leave"),
            PlayColumn::LeaveValue => tr!("Leave value"),
            PlayColumn::Pat => trc!("column heading", "PAT"),
            PlayColumn::RawEquity => tr!("Raw equity"),
            PlayColumn::Equity => tr!("Equity"),
            PlayColumn::Win => tr!("Win percentage"),
            PlayColumn::Utility => tr!("Blended utility"),
            PlayColumn::SimEquity => tr!("Sim equity"),
            PlayColumn::Iterations => tr!("Iterations"),
            PlayColumn::Plies => tr!("Ply scores and bingos"),
        }
    }
}

/// `saved` with every column once: one it lacks, as settings from before
/// there was that column do, goes after the one it starts after.
fn whole_order(saved: &[PlayColumn]) -> Vec<PlayColumn> {
    let mut order: Vec<PlayColumn> = Vec::with_capacity(PlayColumn::ALL.len());
    for column in saved {
        if !order.contains(column) {
            order.push(*column);
        }
    }
    let mut before = None;
    for column in PlayColumn::ALL {
        if !order.contains(&column) {
            let at = before
                .and_then(|before| order.iter().position(|each| *each == before))
                .map_or(0, |index| index + 1);
            order.insert(at, column);
        }
        before = Some(column);
    }
    order
}

impl Settings {
    /// The lists' columns in order, hidden ones among them.
    pub fn play_column_order(&self) -> Vec<PlayColumn> {
        whole_order(&self.play_column_order)
    }

    /// Puts a column just before `target`, or just after it.
    pub fn move_play_column(&mut self, column: PlayColumn, target: PlayColumn, after: bool) {
        if column == target {
            return;
        }
        let mut order = self.play_column_order();
        order.retain(|each| *each != column);
        if let Some(index) = order.iter().position(|each| *each == target) {
            order.insert(index + usize::from(after), column);
            self.play_column_order = order;
        }
    }

    /// Which columns a list shows.
    pub fn columns_of(&self, list: PlayList) -> &PlayColumns {
        match list {
            PlayList::Moves => &self.moves_columns,
            PlayList::Sim => &self.sim_columns,
        }
    }

    pub fn columns_of_mut(&mut self, list: PlayList) -> &mut PlayColumns {
        match list {
            PlayList::Moves => &mut self.moves_columns,
            PlayList::Sim => &mut self.sim_columns,
        }
    }

    /// Puts a list's columns back as they start: the ones it shows, and
    /// the order it shares with the other list.
    pub fn reset_play_columns(&mut self, list: PlayList) {
        self.play_column_order = PlayColumn::ALL.to_vec();
        *self.columns_of_mut(list) = list.default_columns();
    }

    /// Whether a list's columns are other than they start.
    pub fn play_columns_changed(&self, list: PlayList) -> bool {
        self.play_column_order() != PlayColumn::ALL
            || *self.columns_of(list) != list.default_columns()
    }
}

impl PlayColumns {
    /// Hides a column; the play always shows.
    fn hide(&mut self, column: PlayColumn) {
        match column {
            PlayColumn::Rank => self.rank = false,
            PlayColumn::Play => {}
            PlayColumn::Score => self.score = false,
            PlayColumn::Leave => self.leave = false,
            PlayColumn::LeaveValue => self.leave_value = false,
            PlayColumn::Pat => self.pat = false,
            PlayColumn::RawEquity => self.raw_equity = false,
            PlayColumn::Equity => self.equity = false,
            PlayColumn::Win => self.win = false,
            PlayColumn::Utility => self.utility = false,
            PlayColumn::SimEquity => self.sim_equity = false,
            PlayColumn::Iterations => self.iterations = false,
            PlayColumn::Plies => {
                self.ply_scores = false;
                self.ply_bingos = false;
            }
        }
    }
}

/// A heading dropped, as assets/column-drag.js reports it.
#[derive(Clone, Debug, Deserialize)]
struct ColumnDrop {
    column: PlayColumn,
    target: PlayColumn,
    after: bool,
}

/// Starts the module that drags headings; its drops arrive here for as long
/// as the app runs.
pub fn run_column_drag(state: AppState) {
    let mut settings = state.settings;
    spawn(async move {
        let mut channel = document::eval(concat!(
            include_str!("../assets/column-drag.js"),
            "\ninstallColumnDrag((drop) => dioxus.send(drop));\nawait new Promise(() => {});"
        ));
        while let Ok(drop) = channel.recv::<ColumnDrop>().await {
            settings
                .write()
                .move_play_column(drop.column, drop.target, drop.after);
        }
    });
}

/// The columns left and right of `column`, of the ones shown.
fn beside(columns: &[PlayColumn], column: PlayColumn) -> (Option<PlayColumn>, Option<PlayColumn>) {
    let Some(at) = columns.iter().position(|each| *each == column) else {
        return (None, None);
    };
    let left = at.checked_sub(1).and_then(|left| columns.get(left));
    (left.copied(), columns.get(at + 1).copied())
}

/// Focuses a column's heading once the list is drawn again: one that moves
/// in the page loses the focus, and one hidden takes it with it.
fn focus_heading(column: PlayColumn) {
    document::eval(&format!(
        "requestAnimationFrame(() => requestAnimationFrame(() => {{
            const heading = document.querySelector('#choices-table th[data-column=\"{}\"]');
            (heading?.querySelector('button') ?? heading)?.focus();
        }}));",
        column.key()
    ));
}

/// A heading of the Moves and Sim lists: dragged, it moves its column
/// (assets/column-drag.js), and a right-click opens its menu. With the
/// focus on it, ← and → move the column, and Delete hides it.
#[component]
pub fn ColumnHeading(
    column: PlayColumn,
    list: PlayList,
    /// The columns the list shows, in order.
    columns: Vec<PlayColumn>,
    menu: Signal<Option<(f64, f64, PlayColumn)>>,
    class: String,
    title: String,
    /// How the list is sorted by it, if it can be.
    #[props(default)]
    sorted: Option<&'static str>,
    /// Whether the heading takes the focus itself: not when a button in it
    /// does.
    focusable: bool,
    children: Element,
) -> Element {
    let mut settings = use_context::<AppState>().settings;
    let mut menu = menu;
    rsx! {
        th {
            class: "{class}",
            title: format!("{title}\n{}", tr!("Drag to move the column; right-click for more")),
            "aria-sort": sorted,
            "data-column": column.key(),
            "data-label": column.label(),
            tabindex: focusable.then_some("0"),
            oncontextmenu: move |event| {
                event.prevent_default();
                let point = event.client_coordinates();
                menu.set(Some((point.x, point.y, column)));
            },
            onkeydown: move |event| {
                let modifiers = event.modifiers();
                if modifiers.ctrl() || modifiers.meta() || modifiers.alt() || modifiers.shift() {
                    return;
                }
                let (left, right) = beside(&columns, column);
                match event.key() {
                    Key::ArrowLeft => {
                        if let Some(left) = left {
                            settings.write().move_play_column(column, left, false);
                            focus_heading(column);
                        }
                    }
                    Key::ArrowRight => {
                        if let Some(right) = right {
                            settings.write().move_play_column(column, right, true);
                            focus_heading(column);
                        }
                    }
                    Key::Delete | Key::Backspace => {
                        if column != PlayColumn::Play {
                            settings.write().columns_of_mut(list).hide(column);
                            focus_heading(right.or(left).unwrap_or(PlayColumn::Play));
                        }
                    }
                    _ => return,
                }
                // Not the list's Delete, which removes the plays picked.
                event.prevent_default();
                event.stop_propagation();
            },
            {children}
        }
    }
}

/// A heading's right-click menu, at the pointer: moving its column past the
/// one beside it, of `columns`, the ones the list shows; and hiding it.
#[component]
pub fn ColumnMenu(
    x: f64,
    y: f64,
    column: PlayColumn,
    list: PlayList,
    columns: Vec<PlayColumn>,
    onclose: EventHandler<()>,
) -> Element {
    let mut settings = use_context::<AppState>().settings;
    let (left, right) = beside(&columns, column);
    rsx! {
        div {
            class: "context-scrim",
            onclick: move |_| onclose.call(()),
            oncontextmenu: move |event| {
                event.prevent_default();
                onclose.call(());
            },
        }
        div {
            class: "menu-list context-menu column-menu",
            role: "menu",
            // i18n: {column} is a column's name: Score, Equity…
            "aria-label": tr!("{column} column", column = column.name()),
            tabindex: "-1",
            style: "left: min({x}px, calc(100vw - 200px)); top: min({y}px, calc(100vh - 160px));",
            onmounted: move |element| async move {
                let _ = element.data().set_focus(true).await;
            },
            onkeydown: move |event| {
                if event.key() == Key::Escape {
                    event.stop_propagation();
                    onclose.call(());
                }
            },
            div { class: "menu-heading first", "{column.name()}" }
            // It stays open as the column moves, to move it on.
            button {
                role: "menuitem",
                disabled: left.is_none(),
                onclick: move |_| {
                    if let Some(left) = left {
                        settings.write().move_play_column(column, left, false);
                    }
                },
                {tr!("Move left")}
            }
            button {
                role: "menuitem",
                disabled: right.is_none(),
                onclick: move |_| {
                    if let Some(right) = right {
                        settings.write().move_play_column(column, right, true);
                    }
                },
                {tr!("Move right")}
            }
            if column != PlayColumn::Play {
                button {
                    role: "menuitem",
                    title: match list {
                        PlayList::Moves => tr!("Settings ▸ Move generation ▸ Columns shown shows it again"),
                        PlayList::Sim => tr!("Settings ▸ Simulation ▸ Columns shown shows it again"),
                    },
                    onclick: move |_| {
                        onclose.call(());
                        settings.write().columns_of_mut(list).hide(column);
                    },
                    {tr!("Hide column")}
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::PlayColumn::*;
    use super::*;

    #[test]
    fn a_column_goes_beside_the_one_it_is_dropped_by() {
        let mut settings = Settings::default();
        assert_eq!(settings.play_column_order(), PlayColumn::ALL);
        assert!(!settings.play_columns_changed(PlayList::Moves));
        settings.move_play_column(Win, Play, true);
        assert_eq!(settings.play_column_order()[..4], [Rank, Play, Win, Score]);
        settings.move_play_column(Win, Rank, false);
        assert_eq!(settings.play_column_order()[..4], [Win, Rank, Play, Score]);
        settings.move_play_column(Rank, Plies, true);
        assert_eq!(settings.play_column_order().last(), Some(&Rank));
        // By itself, it stays.
        let order = settings.play_column_order();
        settings.move_play_column(Rank, Rank, true);
        assert_eq!(settings.play_column_order(), order);
        assert!(settings.play_columns_changed(PlayList::Sim));
        settings.reset_play_columns(PlayList::Sim);
        assert!(!settings.play_columns_changed(PlayList::Sim));
    }

    #[test]
    fn a_column_moves_past_the_one_shown_beside_it() {
        let shown = [Rank, Play, Equity];
        assert_eq!(beside(&shown, Rank), (None, Some(Play)));
        assert_eq!(beside(&shown, Equity), (Some(Play), None));
        assert_eq!(beside(&shown, Leave), (None, None));
        // Over the hidden ones between them.
        let mut settings = Settings::default();
        settings.move_play_column(Equity, Play, false);
        assert_eq!(settings.play_column_order()[..3], [Rank, Equity, Play]);
    }

    #[test]
    fn the_order_is_saved_and_older_settings_have_the_first() {
        let mut settings = Settings::default();
        settings.move_play_column(Equity, Score, false);
        let saved = serde_json::to_string(&settings).unwrap();
        let read: Settings = serde_json::from_str(&saved).unwrap();
        assert_eq!(read.play_column_order(), settings.play_column_order());
        for column in PlayColumn::ALL {
            let key = serde_json::to_value(column).unwrap();
            assert_eq!(key, serde_json::json!(column.key()));
        }
        let older: Settings = serde_json::from_str(r#"{"version": 22}"#).unwrap();
        assert_eq!(older.play_column_order(), PlayColumn::ALL);
        // A column the settings don't know goes after the one it starts
        // after, wherever that is; one twice counts once.
        let some = [Play, Win, Rank, Play, Leave];
        let whole = whole_order(&some);
        assert_eq!(whole.len(), PlayColumn::ALL.len());
        assert_eq!(whole[..4], [Play, Score, Win, Utility]);
        assert_eq!(whole_order(&[]), PlayColumn::ALL);
        // The sim's equity goes where the one column was, and settings with
        // the adjusted equity still load.
        let named = r#"{"playColumnOrder": ["play", "adjustedEquity", "equity", "win"]}"#;
        let named: Settings = serde_json::from_str(named).unwrap();
        let named = named.play_column_order();
        let at = named.iter().position(|column| *column == Equity).unwrap();
        assert_eq!(named[at..at + 2], [Equity, SimEquity]);
        assert_eq!(named.len(), PlayColumn::ALL.len());
    }

    #[test]
    fn each_list_shows_columns_of_its_own() {
        let mut settings = Settings::default();
        let parts = |columns: &PlayColumns| (columns.leave_value, columns.pat, columns.raw_equity);
        assert_eq!(
            parts(settings.columns_of(PlayList::Moves)),
            (true, true, false)
        );
        assert_eq!(
            parts(settings.columns_of(PlayList::Sim)),
            (false, false, false)
        );
        // One hidden in a list stays in the other, and only that list's
        // reset brings it back.
        settings.columns_of_mut(PlayList::Sim).hide(Score);
        settings.columns_of_mut(PlayList::Sim).hide(Plies);
        assert!(settings.moves_columns.score && !settings.sim_columns.score);
        assert!(!settings.sim_columns.ply_scores && !settings.sim_columns.ply_bingos);
        assert!(!settings.play_columns_changed(PlayList::Moves));
        settings.reset_play_columns(PlayList::Moves);
        assert!(settings.play_columns_changed(PlayList::Sim));
        settings.reset_play_columns(PlayList::Sim);
        assert_eq!(settings, Settings::default());
    }
}
