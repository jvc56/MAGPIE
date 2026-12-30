//! The analysis panel's tabs: Moves, Sim, Infer, and Endgame or
//! Pre-endgame. Each keeps its own results. The `choices`, `selected` and
//! `sim` signals hold the tab shown; the other tabs' results wait in
//! `stored_tabs`. An analysis that runs while another tab is shown writes to
//! its own tab's results (`in_tab`).

use crate::state::{AnalysisKind, AppState, Choice, SimStatus};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{move_key, GameRecord};

/// Turns in a row that score nothing end the game (src/def/game_defs.h).
const MAX_SCORELESS_TURNS: u32 = 6;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum EngineTab {
    /// Generated moves, ranked by static equity.
    #[default]
    Moves,
    Sim,
    Infer,
    /// The opponent's highest-scoring plays from the unseen tiles.
    Threats,
    /// The endgame with the bag empty, else the pre-endgame.
    Solve,
}

impl EngineTab {
    pub const ALL: [EngineTab; 5] = [
        EngineTab::Moves,
        EngineTab::Sim,
        EngineTab::Infer,
        EngineTab::Threats,
        EngineTab::Solve,
    ];

    /// The tab an analysis of `kind` writes to.
    pub fn of(kind: AnalysisKind) -> EngineTab {
        match kind {
            AnalysisKind::Sim => EngineTab::Sim,
            AnalysisKind::Infer => EngineTab::Infer,
            AnalysisKind::Endgame | AnalysisKind::Peg => EngineTab::Solve,
        }
    }
}

/// One tab's results.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct TabResults {
    pub choices: Vec<Choice>,
    pub selected: Option<usize>,
    pub picked: Vec<String>,
    pub sim: SimStatus,
}

impl TabResults {
    fn is_empty(&self) -> bool {
        self.choices.is_empty()
    }
}

impl AppState {
    fn take_shown(mut self) -> TabResults {
        TabResults {
            choices: std::mem::take(&mut *self.choices.write()),
            selected: self.selected.write().take(),
            picked: std::mem::take(&mut *self.picked.write()),
            sim: std::mem::take(&mut *self.sim.write()),
        }
    }

    fn put_shown(mut self, results: TabResults) {
        self.choices.set(results.choices);
        self.selected.set(results.selected);
        self.picked.set(results.picked);
        self.sim.set(results.sim);
    }

    /// Puts `tab`'s results in the signals, keeping the shown tab's.
    fn swap_to(mut self, tab: EngineTab) {
        let shown = *self.analysis_tab.peek();
        if shown == tab {
            return;
        }
        let results = self.take_shown();
        let next = {
            let mut stored = self.stored_tabs.write();
            stored.insert(shown, results);
            stored.remove(&tab).unwrap_or_default()
        };
        self.put_shown(next);
        self.analysis_tab.set(tab);
    }

    /// Shows `tab`, as clicking it does: the keyboard goes to its title,
    /// where ↓ takes its first play once there is one (a search just
    /// started has none yet, nor a list to focus), and ← and → the tabs
    /// beside it.
    pub fn open_tab(self, tab: EngineTab) {
        let tab = self.offered_tab(tab);
        self.show_tab(tab);
        spawn_forever(async move {
            crate::platform::sleep_ms(30).await;
            document::eval(&format!(
                "document.getElementById('subtab-{tab:?}')?.focus({{preventScroll: true}});"
            ));
        });
    }

    /// Shows `tab` and its results.
    pub fn show_tab(mut self, tab: EngineTab) {
        let tab = self.offered_tab(tab);
        if *self.analysis_tab.peek() == tab {
            return;
        }
        let left = self.selected_choice().map(|choice| choice.mv);
        self.swap_to(tab);
        self.line_preview.set(None);
        self.peg_line.set(None);
        if tab == EngineTab::Threats {
            self.enter_threats(left);
        }
    }

    /// Runs `action` with `tab`'s results in the signals, as if it were
    /// shown, and then shows the tab that was. Nothing renders in between.
    pub(crate) fn in_tab<R>(self, tab: EngineTab, action: impl FnOnce() -> R) -> R {
        let shown = *self.analysis_tab.peek();
        if shown == tab {
            return action();
        }
        self.swap_to(tab);
        let result = action();
        self.swap_to(shown);
        result
    }

    /// Clears every tab's results, as a new turn or rack does.
    pub(crate) fn clear_tabs(mut self) {
        self.stored_tabs.write().clear();
        self.put_shown(TabResults::default());
        self.inference.set(None);
        self.threats_play.set(None);
        self.threats_listed.set(Default::default());
        self.line_preview.set(None);
        self.peg_line.set(None);
    }

    /// Whether any tab has results.
    pub fn has_results(&self) -> bool {
        !self.choices.read().is_empty()
            || self.stored_tabs.read().values().any(|tab| !tab.is_empty())
    }

    /// The choices of `tab`, shown or not.
    pub fn tab_choices(&self, tab: EngineTab) -> Vec<Choice> {
        if *self.analysis_tab.read() == tab {
            return self.choices.read().clone();
        }
        self.stored_tabs
            .read()
            .get(&tab)
            .map(|results| results.choices.clone())
            .unwrap_or_default()
    }

    /// The score of the move `text` at the turn shown, when it is among
    /// any tab's choices.
    pub fn known_score(&self, text: &str) -> Option<i32> {
        let position = self.position()?;
        let key = move_key(&position, text.trim())?;
        let shown = self.choices.read();
        let stored = self.stored_tabs.read();
        shown
            .iter()
            .chain(stored.values().flat_map(|results| results.choices.iter()))
            .find(|choice| choice.mv.key() == key)
            .map(|choice| choice.mv.score)
    }

    /// The running analysis's status, whichever tab it writes to.
    pub fn running_status(&self) -> Option<SimStatus> {
        let tab = (*self.running_tab.read())?;
        let status = if *self.analysis_tab.read() == tab {
            self.sim.read().clone()
        } else {
            self.stored_tabs
                .read()
                .get(&tab)
                .map(|results| results.sim.clone())
                .unwrap_or_default()
        };
        status.running.then_some(status)
    }

    /// Whether `tab`'s analysis can run at the turn shown: a game with a
    /// move to make, the engine free, and what the analysis needs: a rack
    /// (none to infer, but a play before), and for a solve, an empty bag
    /// or 1 to 4 tiles in it.
    pub fn can_start_tab(&self, tab: EngineTab) -> bool {
        if !self.can_start_any() {
            return false;
        }
        let at = *self.cursor.read();
        let has_rack = !self.rack.read().is_empty();
        match tab {
            EngineTab::Moves | EngineTab::Sim => has_rack,
            EngineTab::Infer => at > 0 && self.played_whole_rack().is_none(),
            EngineTab::Threats => true,
            EngineTab::Solve => {
                has_rack
                    && self
                        .bag_tiles()
                        .is_some_and(|tiles| tiles <= crate::game_analysis::PEG_MAX_SOLVE_BAG)
            }
        }
    }

    /// Who made the last play before the turn shown, when it put down all
    /// seven of their tiles: they kept none, so there is nothing to infer.
    pub fn played_whole_rack(&self) -> Option<String> {
        let at = *self.cursor.read();
        let record = self.record.read();
        let record = record.as_ref()?;
        let tiles = |position: &magpie_client::types::Position| {
            position
                .board
                .iter()
                .flatten()
                .filter(|tile| tile.is_some())
                .count()
        };
        let before = record.position(at.checked_sub(1)?).ok()?;
        let after = record.position(at).ok()?;
        (tiles(&after) == tiles(&before) + 7).then(|| record.players[before.on_turn].clone())
    }

    /// Whether an analysis can start at the turn shown at all: a game with a
    /// move to make, and the engine free.
    pub fn can_start_any(&self) -> bool {
        self.can_act() && !self.engine_busy() && !*self.rack_typing.read() && !self.game_over_here()
    }

    /// Whether the PEG (or Endgame) tab is offered: with an empty bag or 1
    /// to 7 tiles in it, which its solvers take, or while it holds results
    /// or a solve runs in it.
    /// Whether the Sim tab is offered: not in the endgame (the bag empty),
    /// where the Endgame tab takes its place.
    pub fn sim_tab_offered(&self) -> bool {
        self.bag_tiles() != Some(0)
    }

    /// The tab shown for `tab`: the Endgame tab for Sim in the endgame.
    pub fn offered_tab(&self, tab: EngineTab) -> EngineTab {
        if tab == EngineTab::Sim && !self.sim_tab_offered() {
            EngineTab::Solve
        } else {
            tab
        }
    }

    pub fn solve_tab_offered(&self) -> bool {
        self.bag_tiles()
            .is_some_and(|tiles| tiles <= crate::game_analysis::PEG_MAX_SOLVE_BAG)
            || *self.running_tab.read() == Some(EngineTab::Solve)
            || !self.tab_choices(EngineTab::Solve).is_empty()
    }

    /// Whether the game is over at the turn shown, its last: it ended, or
    /// its last play went out with the bag empty, its rack points not yet
    /// recorded; or six turns in a row scored nothing (MAGPIE's
    /// MAX_SCORELESS_TURNS).
    pub fn game_over_here(&self) -> bool {
        let at = *self.cursor.read();
        let ended = self.record.read().as_ref().is_some_and(|record| {
            (record.ended || record.played_out) && at >= record.event_count()
        });
        ended
            || self
                .position()
                .is_some_and(|position| position.zero_turns >= MAX_SCORELESS_TURNS)
    }

    /// Who went out to end the game at the turn shown, when its last play did.
    pub fn played_out_by(&self) -> Option<String> {
        if !self.game_over_here() {
            return None;
        }
        let record = self.record.read();
        let record = record.as_ref()?;
        if !record.played_out {
            return None;
        }
        let last = record.events().last()?.player;
        record.players.get(last).cloned()
    }

    /// Runs `tab`'s analysis of the turn shown.
    pub fn start_tab(self, tab: EngineTab) {
        if !self.can_start_tab(tab) {
            return;
        }
        match tab {
            EngineTab::Moves => self.generate(),
            EngineTab::Sim => self.simulate(),
            EngineTab::Infer => self.infer(),
            EngineTab::Threats => self.find_threats(),
            EngineTab::Solve => match self.bag_tiles() {
                Some(0) => self.solve_endgame(),
                _ => self.solve_pre_endgame(),
            },
        }
    }

    /// Whether the tab shown has results, or its analysis ran (an
    /// inference, or one that stopped before it had any).
    fn shown_tab_ran(&self) -> bool {
        let tab = *self.analysis_tab.read();
        if *self.running_tab.read() == Some(tab) {
            return true;
        }
        // A sim of plays whose bonuses changed since is as good as none.
        if tab == EngineTab::Sim && self.sim_is_stale() {
            return false;
        }
        if !self.choices.read().is_empty() {
            return true;
        }
        tab == EngineTab::Infer && self.inference.read().is_some()
    }

    /// Starts the tab shown's analysis by itself, once for each tab and
    /// turn: when the tab is chosen, or the rack typed, with nothing shown.
    /// Not while another analysis runs, in a game against MAGPIE, or while
    /// Analyze game runs.
    pub(crate) fn auto_start(mut self) {
        // One analysis runs at a time: another tab's keeps running.
        let running = self.running_tab.read().is_some();
        let tab = *self.analysis_tab.read();
        // Threats listed for another move than the board shows are found
        // again.
        let stale = tab == EngineTab::Threats && self.threats_stale();
        if running
            || self.session().is_some()
            || self.review.read().is_some()
            || (self.shown_tab_ran() && !stale)
        {
            return;
        }
        if !self.can_start_tab(tab) || !self.starts_by_itself(tab) {
            return;
        }
        // A sim starts again by itself when its plays' bonuses change.
        let marks = if tab == EngineTab::Sim {
            format!("{:?}", self.sim_adjustments())
        } else if tab == EngineTab::Threats {
            format!("{:?}", self.threats_key())
        } else {
            String::new()
        };
        let Some(key) = self.analysis_key(&format!("{tab:?}{marks}")) else {
            return;
        };
        if self.auto_started.read().as_ref() == Some(&key) {
            return;
        }
        self.auto_started.set(Some(key));
        self.start_tab(tab);
    }

    /// Whether `tab`'s analysis starts by itself, as the settings have it
    /// for the Sim, PEG and Endgame tabs.
    pub(crate) fn starts_by_itself(&self, tab: EngineTab) -> bool {
        let settings = self.settings.read();
        match tab {
            EngineTab::Sim => settings.auto_sim,
            EngineTab::Solve if self.bag_tiles() == Some(0) => settings.auto_endgame,
            EngineTab::Solve => settings.auto_peg,
            EngineTab::Infer => settings.auto_infer,
            EngineTab::Moves | EngineTab::Threats => true,
        }
    }

    /// Reads what decides whether the tab shown's analysis starts by
    /// itself, so an effect that calls this runs again when it changes.
    pub(crate) fn watch_auto_start(&self) {
        let _ = (
            *self.analysis_tab.read(),
            self.rack.read().len(),
            *self.cursor.read(),
            *self.rack_typing.read(),
            *self.busy.read(),
            *self.thinking.read(),
            self.review.read().is_some(),
            self.engine.read().is_some(),
            self.record.read().as_ref().map(GameRecord::event_count),
            self.distribution.read().is_some(),
            self.running_tab.read().is_some(),
            self.commit_bonus.read().len(),
            self.phony_off.read().len(),
            // The move on the board, which the threats come after.
            self.draft.read().len(),
            self.move_text.read().len(),
            self.threats_play.read().is_some(),
        );
    }
}
