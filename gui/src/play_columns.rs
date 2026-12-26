//! The Moves and Sim lists' columns: their order, one for both lists, which
//! a heading dragged or its right-click menu changes; which show; and the
//! hidden ones, listed under the lists to show again.

use crate::state::{AppState, PlayColumns, Settings};
use crate::tabs::EngineTab;
use dioxus::prelude::*;
use serde::{Deserialize, Serialize};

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
    Equity,
    Win,
    Utility,
    Iterations,
    Plies,
}

impl PlayColumn {
    /// Every column, in the order they start in.
    pub const ALL: [PlayColumn; 12] = [
        PlayColumn::Rank,
        PlayColumn::Play,
        PlayColumn::Score,
        PlayColumn::Leave,
        PlayColumn::LeaveValue,
        PlayColumn::Pat,
        PlayColumn::RawEquity,
        PlayColumn::Equity,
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
            // i18n: Eq: Equity, the play's value: its score and its leave's; at most ~4 characters.
            PlayColumn::Equity => trc!("column heading", "Eq"),
            // i18n: W%: Win percentage, the play's chance of winning the game; at most ~4 characters.
            PlayColumn::Win => trc!("column heading", "W%"),
            // i18n: BU: Blended utility, win % blended with spread; at most ~4 characters.
            PlayColumn::Utility => trc!("column heading", "BU"),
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
            PlayColumn::Iterations => tr!("Iterations"),
            PlayColumn::Plies => tr!("Ply scores and bingos"),
        }
    }

    /// Whether only a sim's list has it.
    fn sim_only(self) -> bool {
        matches!(
            self,
            PlayColumn::Win | PlayColumn::Utility | PlayColumn::Iterations | PlayColumn::Plies
        )
    }

    /// Whether a game against MAGPIE leaves it out, whatever the settings
    /// say: it would tell how good a play is.
    fn left_out_in_play(self) -> bool {
        matches!(
            self,
            PlayColumn::Rank
                | PlayColumn::LeaveValue
                | PlayColumn::Pat
                | PlayColumn::RawEquity
                | PlayColumn::Equity
                | PlayColumn::Utility
        )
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

    /// Whether a column shows, where the list has it.
    pub fn play_column_shown(&self, column: PlayColumn) -> bool {
        let shown = &self.play_columns;
        match column {
            PlayColumn::Rank => shown.rank,
            PlayColumn::Play => true,
            PlayColumn::Score => shown.score,
            PlayColumn::Leave => shown.leave,
            PlayColumn::LeaveValue => shown.leave_value,
            PlayColumn::Pat => shown.pat,
            PlayColumn::RawEquity => self.raw_equity_column,
            PlayColumn::Equity => shown.equity,
            PlayColumn::Win => shown.win,
            PlayColumn::Utility => self.show_utility,
            PlayColumn::Iterations => self.show_iterations,
            PlayColumn::Plies => shown.ply_scores || shown.ply_bingos,
        }
    }

    /// Shows a column or hides it; the play always shows.
    pub fn show_play_column(&mut self, column: PlayColumn, on: bool) {
        let shown = &mut self.play_columns;
        match column {
            PlayColumn::Rank => shown.rank = on,
            PlayColumn::Play => {}
            PlayColumn::Score => shown.score = on,
            PlayColumn::Leave => shown.leave = on,
            PlayColumn::LeaveValue => shown.leave_value = on,
            PlayColumn::Pat => shown.pat = on,
            PlayColumn::RawEquity => self.raw_equity_column = on,
            PlayColumn::Equity => shown.equity = on,
            PlayColumn::Win => shown.win = on,
            PlayColumn::Utility => self.show_utility = on,
            PlayColumn::Iterations => self.show_iterations = on,
            PlayColumn::Plies => {
                shown.ply_scores = on;
                shown.ply_bingos = on;
            }
        }
    }

    /// Puts the columns back as they start: their order, and which show.
    pub fn reset_play_columns(&mut self) {
        let start = Settings::default();
        self.play_column_order = start.play_column_order;
        self.play_columns = start.play_columns;
        self.raw_equity_column = start.raw_equity_column;
        self.show_utility = start.show_utility;
        self.show_iterations = start.show_iterations;
    }

    /// Whether the columns are other than they start.
    fn play_columns_changed(&self) -> bool {
        self.play_column_order() != PlayColumn::ALL
            || self.play_columns != PlayColumns::default()
            || {
                let start = Settings::default();
                self.raw_equity_column != start.raw_equity_column
                    || self.show_utility != start.show_utility
                    || self.show_iterations != start.show_iterations
            }
    }

    /// The columns hidden that the list would show, a `sim`'s or not, in
    /// order: not those a game against MAGPIE (`playing`) leaves out, nor the plies while
    /// they show under a play clicked instead.
    fn hidden_play_columns(&self, sim: bool, playing: bool) -> Vec<PlayColumn> {
        self.play_column_order()
            .into_iter()
            .filter(|column| !self.play_column_shown(*column))
            .filter(|column| sim || !column.sim_only())
            .filter(|column| !playing || !column.left_out_in_play())
            .filter(|column| {
                *column != PlayColumn::Plies || (!self.plies_on_click && self.show_plies > 0)
            })
            .collect()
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
                            settings.write().show_play_column(column, false);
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
                    onclick: move |_| {
                        onclose.call(());
                        settings.write().show_play_column(column, false);
                    },
                    {tr!("Hide column")}
                }
            }
        }
    }
}

/// What the button that shows a hidden column is called aloud. The name must
/// hold the text the button shows, for those who speak it to press it, so a
/// label the column's name doesn't hold (BU, for blended utility) is said too.
fn show_column_name(name: &str, label: &str) -> String {
    let label_said = name
        .split(' ')
        .any(|word| word.to_lowercase() == label.to_lowercase());
    if label_said {
        // i18n: {column} is a column's name: Score, Equity…
        tr!("Show the {column} column", column = name)
    } else {
        // i18n: {label} is a column's heading, as BU, and {column} its name in full, as "Blended utility".
        tr!("Show the {label} column ({column})", label, column = name)
    }
}

/// The columns hidden, in the settings under the Moves and Sim lists: a
/// click shows one again, where it was. Then, once the columns are other
/// than they start, a button to put them back.
#[component]
pub fn HiddenColumns(tab: EngineTab) -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let playing = state.session().is_some();
    let sim = tab == EngineTab::Sim
        || state
            .choices
            .read()
            .iter()
            .any(|choice| choice.win_pct.is_some());
    let hidden = settings.read().hidden_play_columns(sim, playing);
    let changed = settings.read().play_columns_changed();
    rsx! {
        if !hidden.is_empty() {
            span { class: "hidden-columns", role: "group", "aria-label": tr!("Hidden columns"),
                span { class: "muted small", {tr!("Hidden columns:")} }
                for column in hidden {
                    button {
                        key: "{column.key()}",
                        class: "value-chip",
                        r#type: "button",
                        "aria-label": show_column_name(column.name(), column.label()),
                        title: tr!("{column}: click to show its column. Right-click a heading to hide one, or drag it to move it", column = column.name()),
                        onclick: move |_| settings.write().show_play_column(column, true),
                        span { class: "chip-unit", "+" }
                        span { class: "chip-value", "{column.label()}" }
                    }
                }
            }
        }
        if changed {
            button {
                class: "quiet reset-columns",
                r#type: "button",
                title: tr!("Put the Moves and Sim lists' columns back in their first order, with the ones shown at first"),
                onclick: move |_| settings.write().reset_play_columns(),
                {tr!("Reset columns")}
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::PlayColumn::*;
    use super::*;

    #[test]
    fn a_hidden_columns_button_is_named_with_the_text_it_shows() {
        let name = |column: PlayColumn| show_column_name(column.name(), column.label());
        assert_eq!(name(RawEquity), "Show the Raw equity column");
        assert_eq!(name(Utility), "Show the BU column (Blended utility)");
        for column in PlayColumn::ALL {
            assert!(name(column).contains(column.label()), "{}", name(column));
        }
    }

    #[test]
    fn a_column_goes_beside_the_one_it_is_dropped_by() {
        let mut settings = Settings::default();
        assert_eq!(settings.play_column_order(), PlayColumn::ALL);
        assert!(!settings.play_columns_changed());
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
        assert!(settings.play_columns_changed());
        settings.reset_play_columns();
        assert!(!settings.play_columns_changed());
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
    }

    #[test]
    fn the_hidden_columns_are_the_ones_the_list_would_show() {
        let mut settings = Settings::default();
        assert_eq!(settings.hidden_play_columns(false, false), [RawEquity]);
        assert_eq!(
            settings.hidden_play_columns(true, false),
            [RawEquity, Utility]
        );
        assert!(settings.hidden_play_columns(true, true).is_empty());
        for column in PlayColumn::ALL {
            settings.show_play_column(column, false);
            assert_eq!(settings.play_column_shown(column), column == Play);
        }
        // The plies have columns only when they don't show on a click.
        let hidden = |settings: &Settings| settings.hidden_play_columns(true, false);
        settings.plies_on_click = true;
        assert!(!hidden(&settings).contains(&Plies));
        settings.plies_on_click = false;
        settings.show_plies = 2;
        assert!(hidden(&settings).contains(&Plies));
        settings.show_play_column(Plies, true);
        assert!(settings.play_columns.ply_scores && settings.play_columns.ply_bingos);
    }
}
