//! Game tabs (the top bar's strip, components/game_tabs.rs): each tab a game
//! of its own, like a browser's, or a directory run's summary. The game of
//! the tab shown lives in the app's signals, as the one game did before
//! tabs; the others are kept as `GameSnapshot`s: the game, the turn, the
//! rack typed and the file, and not their analysis, which going to a turn
//! reads back from the store (review.rs, persist.rs). Leaving a tab pauses
//! a sim (stopped, its results kept, to Continue on return) and stops any
//! other analysis; Analyze game goes on in its own tab.

use crate::play::PlaySession;
use crate::state::{AnalysisKind, AppState};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::GameRecord;

pub type TabId = u64;

/// A directory run's id (game_analysis.rs): its Summary tab, and the tabs
/// of its games, grouped under it.
pub type RunId = u64;

/// A game not shown: enough to show it again as it was left.
#[derive(Clone, Debug, PartialEq)]
pub struct GameSnapshot {
    /// The game; `None` for one restored from the last run, imported again
    /// from `gcg` when it is first shown.
    pub record: Option<GameRecord>,
    pub lexicon: String,
    pub gcg: String,
    pub cursor: usize,
    /// The rack typed, where it isn't the one recorded.
    pub rack: String,
    pub play: Option<PlaySession>,
    /// A game against MAGPIE's last position, which holds both racks.
    pub last_cgp: Option<String>,
    /// A game against MAGPIE's scratch pad.
    pub scratch: String,
    /// The note on the move to be made next (notes.rs).
    pub next_note: String,
    pub start_owners: Option<Vec<Vec<i8>>>,
    pub saved_path: Option<String>,
    /// The game as last saved, or as it came, which marks it unsaved.
    pub saved_game: Option<GameRecord>,
    pub saved_gcg: Option<String>,
    pub engine_tab: EngineTab,
    /// Whether a sim was running when the tab was left: it was stopped, and
    /// Continue carries it on.
    pub sim_paused: bool,
}

/// What a tab holds.
#[derive(Clone, Debug, PartialEq)]
pub enum TabKind {
    /// A game: `None` while its tab is the one live in the app's signals.
    Game(Option<Box<GameSnapshot>>),
    /// A directory run's summary.
    Summary(RunId),
}

#[derive(Clone, Debug, PartialEq)]
pub struct GameTab {
    pub id: TabId,
    pub kind: TabKind,
    /// The directory run it belongs to, if any.
    pub group: Option<RunId>,
    /// "Cresta – Josh", and the file, lexicon and turn on hover.
    pub label: String,
    pub hover: String,
    pub unsaved: bool,
}

impl GameTab {
    pub fn is_game(&self) -> bool {
        matches!(self.kind, TabKind::Game(_))
    }
}

/// The tabs, which is shown, and whose game the app's signals hold.
#[derive(Clone, Debug, PartialEq)]
pub struct GameTabs {
    pub tabs: Vec<GameTab>,
    pub shown: TabId,
    /// The game tab live in the app's signals: the one shown, or with a
    /// Summary tab shown, the game tab shown before it.
    pub live: TabId,
    next_id: TabId,
    /// The tabs shown, most recent first: the analyses of the first
    /// `Settings::tabs_in_memory` stay in memory (M1).
    pub recent: Vec<TabId>,
    /// Whether the New game or Open GCG dialog open opens its game in a
    /// new tab.
    pub dialog_new_tab: bool,
    /// Tabs restored from the last run whose game didn't open: stepping
    /// through the tabs passes them, while a click tries again.
    unopenable: Vec<TabId>,
}

impl Default for GameTabs {
    fn default() -> GameTabs {
        GameTabs {
            tabs: vec![GameTab {
                id: 1,
                kind: TabKind::Game(None),
                group: None,
                label: tr!("New game").into(),
                hover: String::new(),
                unsaved: false,
            }],
            shown: 1,
            live: 1,
            next_id: 2,
            recent: vec![1],
            dialog_new_tab: false,
            unopenable: Vec::new(),
        }
    }
}

impl GameTabs {
    pub fn get(&self, id: TabId) -> Option<&GameTab> {
        self.tabs.iter().find(|tab| tab.id == id)
    }

    fn get_mut(&mut self, id: TabId) -> Option<&mut GameTab> {
        self.tabs.iter_mut().find(|tab| tab.id == id)
    }

    /// A new tab's id.
    pub fn take_id(&mut self) -> TabId {
        let id = self.next_id;
        self.next_id += 1;
        id
    }

    pub(crate) fn touch(&mut self, id: TabId) {
        self.recent.retain(|each| *each != id);
        self.recent.insert(0, id);
    }

    /// Where a tab opened beside the tab at `at` goes: right after it,
    /// or after its run's group when it is one of a run's tabs, which a
    /// new game is not.
    pub fn after(&self, at: usize) -> usize {
        let Some(run) = self.tabs.get(at).and_then(|tab| tab.group) else {
            return (at + 1).min(self.tabs.len());
        };
        self.tabs
            .iter()
            .rposition(|tab| tab.group == Some(run))
            .map_or(self.tabs.len(), |last| last + 1)
    }

    /// Takes tab `id` out of its run's group, after the group's tabs.
    /// Returns the run it was in.
    pub fn ungroup(&mut self, id: TabId) -> Option<RunId> {
        let at = self.tabs.iter().position(|tab| tab.id == id)?;
        let run = self.tabs[at].group?;
        let mut tab = self.tabs.remove(at);
        tab.group = None;
        let to = self
            .tabs
            .iter()
            .rposition(|each| each.group == Some(run))
            .map_or(self.tabs.len(), |last| last + 1);
        self.tabs.insert(to, tab);
        Some(run)
    }

    /// Moves tab `id` as `AppState::move_game_tab` says.
    fn move_tab(&mut self, id: TabId, before: Option<TabId>) {
        let Some(tab) = self.get(id) else {
            return;
        };
        let moving: Vec<TabId> = match (&tab.kind, tab.group) {
            (TabKind::Summary(run), _) => self
                .tabs
                .iter()
                .filter(|each| each.id == id || each.group == Some(*run))
                .map(|each| each.id)
                .collect(),
            (_, Some(_)) => return,
            _ => vec![id],
        };
        let before = before.and_then(|before| match self.get(before)?.group {
            Some(run) => self
                .tabs
                .iter()
                .find(|each| each.group == Some(run))
                .map(|each| each.id),
            None => Some(before),
        });
        if before.is_some_and(|before| moving.contains(&before)) {
            return;
        }
        let (block, rest): (Vec<GameTab>, Vec<GameTab>) = std::mem::take(&mut self.tabs)
            .into_iter()
            .partition(|each| moving.contains(&each.id));
        self.tabs = rest;
        let to = before
            .and_then(|before| self.tabs.iter().position(|each| each.id == before))
            .unwrap_or(self.tabs.len());
        self.tabs.splice(to..to, block);
    }

    /// How many game tabs there are.
    pub fn game_count(&self) -> usize {
        self.tabs.iter().filter(|tab| tab.is_game()).count()
    }

    /// The tab to show when `id` closes: the one after it, else before.
    fn neighbor(&self, id: TabId, games_only: bool) -> Option<TabId> {
        let at = self.tabs.iter().position(|tab| tab.id == id)?;
        let fits = |tab: &&GameTab| tab.id != id && (!games_only || tab.is_game());
        self.tabs[at + 1..]
            .iter()
            .find(fits)
            .or_else(|| self.tabs[..at].iter().rev().find(fits))
            .map(|tab| tab.id)
    }

    /// The game tab nearest `id` that can be live at once: its game open,
    /// or else empty; not one whose game isn't imported yet (restored from
    /// the last run, or a folder run's reused report).
    fn opened_neighbor(&self, id: TabId) -> Option<TabId> {
        self.nearest_game(
            id,
            |kind| matches!(kind, TabKind::Game(Some(kept)) if kept.record.is_some()),
        )
        .or_else(|| self.nearest_game(id, |kind| matches!(kind, TabKind::Game(None))))
    }

    fn nearest_game(&self, id: TabId, wanted: impl Fn(&TabKind) -> bool) -> Option<TabId> {
        let at = self.tabs.iter().position(|tab| tab.id == id)?;
        let fits = |tab: &&GameTab| tab.id != id && wanted(&tab.kind);
        self.tabs[at + 1..]
            .iter()
            .find(fits)
            .or_else(|| self.tabs[..at].iter().rev().find(fits))
            .map(|tab| tab.id)
    }
}

/// A tab's name: its players.
pub fn tab_label(players: &[String; 2]) -> String {
    format!("{} – {}", players[0], players[1])
}

/// A file's name, without its folders.
pub fn file_name(path: &str) -> &str {
    path.rsplit(['/', '\\']).next().unwrap_or(path)
}

/// Tabs' labels told apart: tabs that share a label get their file's name
/// after it, and those still alike a number, in order. `tabs` holds each
/// tab's label and file.
pub fn distinct_labels(tabs: &[(String, Option<String>)]) -> Vec<String> {
    let count =
        |labels: &[String], label: &str| labels.iter().filter(|other| *other == label).count();
    let plain: Vec<String> = tabs.iter().map(|(label, _)| label.clone()).collect();
    let named: Vec<String> = tabs
        .iter()
        .map(|(label, file)| match file {
            Some(file) if count(&plain, label) > 1 => format!("{label} · {}", file_name(file)),
            _ => label.clone(),
        })
        .collect();
    let mut seen: Vec<String> = Vec::new();
    named
        .iter()
        .map(|label| {
            let alike = count(&named, label);
            let before = count(&seen, label);
            seen.push(label.clone());
            if alike > 1 {
                format!("{label} ({})", before + 1)
            } else {
                label.clone()
            }
        })
        .collect()
}

/// What pointing at a tab says: the file (or that it isn't saved), the
/// lexicon, and the turn.
fn tab_hover(path: Option<&str>, lexicon: &str, cursor: usize, events: usize) -> String {
    let file = path.unwrap_or(tr!("Not saved to a file"));
    format!(
        "{file}\n{lexicon} · {}",
        tr!(
            "turn {turn} of {turns}",
            turn = cursor + 1,
            turns = events + 1
        )
    )
}

/// Whether a GCG has a move (a `>` line).
pub fn gcg_has_moves(gcg: &str) -> bool {
    gcg.lines().any(|line| line.starts_with('>'))
}

/// The players a GCG names (`#player1 nick Full Name`), for a tab's label
/// before its game is imported again.
pub fn gcg_players(gcg: &str) -> [String; 2] {
    let mut players = [String::from("Player 1"), String::from("Player 2")];
    for line in gcg.lines() {
        for (seat, tag) in ["#player1 ", "#player2 "].iter().enumerate() {
            if let Some(rest) = line.strip_prefix(tag) {
                let mut words = rest.split_whitespace();
                let nick = words.next().unwrap_or_default();
                let full: Vec<&str> = words.collect();
                players[seat] = if full.is_empty() {
                    nick.to_string()
                } else {
                    full.join(" ")
                };
            }
        }
    }
    players
}

impl AppState {
    /// The game live in the app's signals, kept to show again.
    pub(crate) fn live_snapshot(&self) -> Option<GameSnapshot> {
        let record = self.record.peek().clone()?;
        let saved_game = self.saved_game.peek().clone();
        let play = *self.play.peek();
        Some(GameSnapshot {
            lexicon: record.lexicon.clone(),
            gcg: record.gcg.clone(),
            cursor: *self.cursor.peek(),
            rack: self.rack.peek().clone(),
            play,
            last_cgp: play.and_then(|_| Some(record.positions.last()?.cgp.clone())),
            scratch: if play.is_some() {
                self.scratch.peek().clone()
            } else {
                String::new()
            },
            next_note: self.next_note.peek().clone(),
            start_owners: self.start_owners.peek().clone(),
            saved_path: self.saved_path.peek().clone(),
            saved_gcg: saved_game.as_ref().map(|game| game.gcg.clone()),
            saved_game,
            engine_tab: *self.analysis_tab.peek(),
            sim_paused: false,
            record: Some(record),
        })
    }

    /// Whether the tabs can change now: not while a game loads or MAGPIE
    /// chooses its move.
    pub fn can_change_tabs(&self) -> bool {
        !*self.busy.peek() && !*self.thinking.peek()
    }

    /// Keeps the live game in its tab: a running sim is stopped, its
    /// results kept, to Continue on return; any other analysis stops,
    /// keeping what it found. Analyze game goes on.
    fn leave_live(mut self) {
        self.end_live_work();
        self.pause_magpie_clock();
        let live = self.game_tabs.peek().live;
        if self.live.peek().game.is_some() {
            self.stop_following();
        }
        let sim_running =
            self.analysis.peek().is_some() && *self.running_tab.peek() == Some(EngineTab::Sim);
        self.stop_analysis();
        self.clear_draft();
        let snapshot = self.live_snapshot().map(|mut snapshot| {
            snapshot.sim_paused = sim_running;
            Box::new(snapshot)
        });
        let unsaved = self.unsaved();
        let mut tabs = self.game_tabs.write();
        if let Some(tab) = tabs.get_mut(live) {
            if let Some(snapshot) = &snapshot {
                if let Some(record) = &snapshot.record {
                    tab.label = tab_label(&record.players);
                    tab.hover = tab_hover(
                        snapshot.saved_path.as_deref(),
                        &record.lexicon,
                        snapshot.cursor,
                        record.event_count(),
                    );
                }
            }
            tab.unsaved = unsaved;
            tab.kind = TabKind::Game(snapshot);
        }
    }

    /// Settings ▸ Reset: puts back as they came the data `choice`
    /// picks, stopping what runs first.
    pub fn reset_data(mut self, choice: crate::state::ResetChoice) {
        if choice.games || choice.analyses {
            let runs: Vec<RunId> = self.folder_runs.peek().iter().map(|run| run.id).collect();
            for run in runs {
                self.stop_folder_run(run);
            }
            self.stop_review();
            self.stop_analysis();
        }
        if choice.analyses {
            crate::persist::forget_analyses();
            self.saved.write().clear();
            self.ran_analyses.write().clear();
            self.report_grades.write().clear();
        }
        if choice.games {
            self.folder_runs.write().clear();
            crate::persist::forget_games();
            self.game_tabs.set(GameTabs::default());
            self.clear_live();
            self.undo.set(Default::default());
            self.new_game_in(false);
        }
        if choice.settings {
            // The default lexicon stays when the first default isn't here.
            let lexicon = self.settings.peek().lexicon.clone();
            let mut fresh = crate::state::Settings::default();
            if !self
                .lexica
                .peek()
                .iter()
                .any(|each| each.name == fresh.lexicon)
            {
                fresh.lexicon = lexicon;
            }
            self.settings.set(fresh);
        }
        if choice.downloads {
            self.remove_downloaded_data();
        }
    }

    /// Takes the live tab out of its run's group, when another game comes
    /// into it: the run forgets it, as it is no longer the run's game.
    pub(crate) fn ungroup_live(mut self) {
        let live = self.game_tabs.peek().live;
        let Some(run) = self.game_tabs.write().ungroup(live) else {
            return;
        };
        if let Some(each) = self
            .folder_runs
            .write()
            .iter_mut()
            .find(|each| each.id == run)
        {
            for game in each.games.iter_mut() {
                if game.tab == Some(live) {
                    game.tab = None;
                }
            }
        }
    }

    /// The live game's signals emptied, for a new tab's game to come.
    fn clear_live(mut self) {
        self.end_live_work();
        self.record.set(None);
        self.cursor.set(0);
        self.rack.set(String::new());
        self.move_text.set(String::new());
        self.next_note.set(String::new());
        self.play.set(None);
        self.saved_path.set(None);
        self.saved_game.set(None);
        self.start_owners.set(None);
        self.report_grades.write().clear();
        self.clear_tabs();
    }

    /// Shows tab `id`. A game tab's game becomes the live one; a Summary
    /// tab shows over the live game, which stays as it is.
    pub fn switch_tab(mut self, id: TabId) {
        let (shown, live, target) = {
            let tabs = self.game_tabs.peek();
            (tabs.shown, tabs.live, tabs.get(id).cloned())
        };
        let Some(target) = target else { return };
        if shown == id {
            return;
        }
        if !self.can_change_tabs() {
            self.note(tr!(
                "Wait for the game to load, or MAGPIE to move, before changing tabs."
            ));
            return;
        }
        match target.kind {
            TabKind::Summary(_) => {
                let mut tabs = self.game_tabs.write();
                tabs.shown = id;
                tabs.touch(id);
            }
            TabKind::Game(Some(snapshot)) if snapshot.record.is_none() && live != id => {
                self.open_restored(id, *snapshot);
            }
            TabKind::Game(snapshot) => {
                if live != id {
                    let had_game = self.record.peek().is_some();
                    self.leave_live();
                    // An empty tab comes in: the game left is in its tab, so
                    // the autosave, rewritten only once a game is here, no
                    // longer holds it.
                    if had_game && snapshot.is_none() {
                        crate::persist::forget_autosave();
                    }
                    let mut tabs = self.game_tabs.write();
                    if let Some(tab) = tabs.get_mut(id) {
                        tab.kind = TabKind::Game(None);
                    }
                    tabs.live = id;
                }
                {
                    let mut tabs = self.game_tabs.write();
                    tabs.shown = id;
                    tabs.touch(id);
                }
                if live != id {
                    self.forget_old_analyses();
                    if let Some(snapshot) = snapshot {
                        self.enter(*snapshot);
                    } else {
                        self.clear_live();
                    }
                }
            }
        }
    }

    /// Keeps the autosave's game, which didn't open, in a tab of its own
    /// beside the live one, as a tab restored from the last run is kept.
    pub(crate) fn keep_unopened_game(mut self, saved: crate::persist::Autosave) {
        let mut tabs = self.game_tabs.write();
        let id = tabs.take_id();
        tabs.tabs.push(GameTab {
            id,
            kind: TabKind::Game(Some(Box::new(GameSnapshot {
                record: None,
                lexicon: saved.lexicon,
                gcg: saved.gcg.clone(),
                cursor: saved.cursor,
                rack: String::new(),
                play: saved.play,
                last_cgp: saved.last_cgp,
                scratch: saved.scratch,
                next_note: saved.next_note,
                start_owners: saved.start_owners,
                saved_path: saved.saved_path,
                saved_game: None,
                saved_gcg: None,
                engine_tab: EngineTab::default(),
                sim_paused: false,
            }))),
            group: None,
            label: tab_label(&gcg_players(&saved.gcg)),
            hover: String::new(),
            unsaved: true,
        });
    }

    /// Shows tab `id`, restored from the last run, once its game `snapshot`
    /// is imported again: until then the live game stays as it is, so a
    /// game that doesn't open (its lexicon gone, or the engine not started
    /// yet) leaves every tab and its game as they were.
    fn open_restored(mut self, id: TabId, mut snapshot: GameSnapshot) {
        let Some(engine) = self.engine() else {
            self.note(tr!(
                "The engine is starting: show the tab again in a moment."
            ));
            return;
        };
        self.busy.set(true);
        spawn_forever(async move {
            let imported = engine
                .import_gcg(&snapshot.gcg, &snapshot.lexicon, None)
                .await;
            self.busy.set(false);
            let mut record = match imported {
                Ok(record) => record,
                Err(error) => {
                    let mut tabs = self.game_tabs.write();
                    if !tabs.unopenable.contains(&id) {
                        tabs.unopenable.push(id);
                    }
                    drop(tabs);
                    self.report(tr!("Couldn't open this tab's game again: {error}.", error));
                    return;
                }
            };
            if let (Some(_), Some(cgp)) = (snapshot.play, snapshot.last_cgp.as_ref()) {
                if let Some(last) = record.positions.last_mut() {
                    last.cgp = cgp.clone();
                }
            }
            snapshot.saved_game = (snapshot.saved_gcg.as_deref() == Some(record.gcg.as_str()))
                .then(|| record.clone());
            snapshot.record = Some(record);
            {
                let mut tabs = self.game_tabs.write();
                tabs.unopenable.retain(|each| *each != id);
                if tabs.live == id {
                    return;
                }
                match tabs.get_mut(id) {
                    Some(tab) if matches!(tab.kind, TabKind::Game(Some(_))) => {
                        tab.kind = TabKind::Game(Some(Box::new(snapshot)));
                    }
                    _ => return,
                }
            }
            self.switch_tab(id);
        });
    }

    /// Puts a kept game in the app's signals and shows it as it was left.
    pub(crate) fn enter(mut self, snapshot: GameSnapshot) {
        self.end_live_work();
        // How MAGPIE chose its last move in the game left.
        self.magpie_report.set(None);
        if let Some(record) = snapshot.record.clone() {
            self.play.set(snapshot.play);
            self.scratch.set(snapshot.scratch.clone());
            self.next_note.set(snapshot.next_note.clone());
            self.start_owners.set(snapshot.start_owners.clone());
            self.saved_path.set(snapshot.saved_path.clone());
            self.saved_game.set(snapshot.saved_game.clone());
            self.show_entered(record, &snapshot);
            return;
        }
        // A tab restored from the last run: its game imported again. The
        // tab left shows nothing meanwhile, and gets this game's file only
        // once its game is here, so Save never writes the tab left's game
        // over it.
        self.clear_live();
        self.play.set(snapshot.play);
        self.scratch.set(snapshot.scratch.clone());
        self.next_note.set(snapshot.next_note.clone());
        self.start_owners.set(snapshot.start_owners.clone());
        let Some(engine) = self.engine() else { return };
        self.busy.set(true);
        spawn_forever(async move {
            let imported = engine
                .import_gcg(&snapshot.gcg, &snapshot.lexicon, None)
                .await;
            self.busy.set(false);
            match imported {
                Ok(mut record) => {
                    if let (Some(_), Some(cgp)) = (snapshot.play, snapshot.last_cgp.as_ref()) {
                        if let Some(last) = record.positions.last_mut() {
                            last.cgp = cgp.clone();
                        }
                    }
                    let saved = (snapshot.saved_gcg.as_deref() == Some(record.gcg.as_str()))
                        .then(|| record.clone());
                    self.saved_path.set(snapshot.saved_path.clone());
                    self.saved_game.set(saved);
                    self.show_entered(record, &snapshot);
                }
                Err(error) => {
                    self.clear_live();
                    self.report(match snapshot.saved_path.as_deref() {
                        Some(path) => tr!(
                            "Couldn't open this tab's game again: {error}. Its file, {path}, is as it was.",
                            error,
                            path
                        ),
                        None => tr!("Couldn't open this tab's game again: {error}.", error),
                    });
                }
            }
        });
    }

    fn show_entered(mut self, record: GameRecord, snapshot: &GameSnapshot) {
        self.build_missing_wordmap(&record.lexicon);
        self.set_record(record, snapshot.cursor);
        self.load_report_grades();
        if !snapshot.rack.is_empty() && *self.rack.peek() != snapshot.rack {
            self.rack.set(snapshot.rack.clone());
            self.clear_tabs();
            self.restore_saved();
        }
        self.show_tab(snapshot.engine_tab);
        if snapshot.sim_paused {
            self.in_tab(EngineTab::Sim, || {
                let mut sim = self.sim.write();
                if sim.kind == AnalysisKind::Sim && !sim.running {
                    sim.ended = Some(crate::state::PAUSED_ELSEWHERE.into());
                    sim.left_paused = true;
                }
            });
        }
        if snapshot.play.is_some() {
            // Its clock went on in its tab, unwatched.
            if let Some(session) = self.session() {
                if session.clock.is_some_and(|clock| clock.since_ms.is_some()) {
                    self.watch_clock(session);
                }
            }
            self.after_live_turn();
        }
    }

    /// Opens a new, empty game tab and shows it; its game comes next (a
    /// new game, or one opened). False when tabs can't change now.
    pub fn new_game_tab(self) -> bool {
        if !self.can_change_tabs() {
            self.note(tr!(
                "Wait for the game to load, or MAGPIE to move, before opening a tab."
            ));
            return false;
        }
        self.new_game_tab_now();
        true
    }

    /// Opens a new, empty game tab and shows it, as a game loading into it
    /// does (while the app is busy loading it).
    pub(crate) fn new_game_tab_now(mut self) {
        // The live game goes to its tab, so the autosave, which the new
        // tab's game replaces only once it has one, no longer holds it.
        let had_game = self.record.peek().is_some();
        self.leave_live();
        if had_game {
            crate::persist::forget_autosave();
        }
        {
            let mut tabs = self.game_tabs.write();
            let id = tabs.take_id();
            let at = tabs
                .tabs
                .iter()
                .position(|tab| tab.id == tabs.shown)
                .map_or(tabs.tabs.len(), |at| tabs.after(at));
            tabs.tabs.insert(
                at,
                GameTab {
                    id,
                    kind: TabKind::Game(None),
                    group: None,
                    label: tr!("New game").into(),
                    hover: String::new(),
                    unsaved: false,
                },
            );
            tabs.shown = id;
            tabs.live = id;
            tabs.touch(id);
        }
        self.clear_live();
        self.forget_old_analyses();
    }

    /// Opens the New game or Open GCG dialog, for a game in a new tab or
    /// in this one.
    pub fn open_game_dialog(mut self, dialog: crate::state::Dialog, new_tab: bool) {
        self.game_tabs.write().dialog_new_tab = new_tab;
        self.dialog.set(Some(dialog));
    }

    /// Closes tab `id`, showing its neighbor if it was shown. The last game
    /// tab can't close. A game with changes not saved asks first, unless
    /// `confirmed`.
    pub fn close_tab(mut self, id: TabId, confirmed: bool) {
        let (target, shown, live, games) = {
            let tabs = self.game_tabs.peek();
            (
                tabs.get(id).cloned(),
                tabs.shown,
                tabs.live,
                tabs.game_count(),
            )
        };
        let Some(target) = target else { return };
        if target.is_game() && games <= 1 {
            return;
        }
        if !self.can_change_tabs() {
            return;
        }
        // The live tab's game, kept from the last run, not loaded yet.
        if id == live && self.record.peek().is_none() && crate::persist::load_autosave().is_some() {
            self.note(tr!("Wait for the tab's game to load before closing it."));
            return;
        }
        // The tab a contribution is followed in: whether it goes on.
        if id == live && self.follows_running_contribution() {
            self.dialog
                .set(Some(crate::state::Dialog::StopFollowing(Some(id))));
            return;
        }
        let unsaved = if id == live {
            self.unsaved()
        } else {
            target.unsaved
        };
        if target.is_game() && unsaved && !confirmed {
            self.dialog.set(Some(crate::state::Dialog::CloseTab(
                id,
                target.label.clone(),
            )));
            return;
        }
        // Analyze game in this tab stops with it.
        if *self.review_tab.peek() == Some(id) {
            self.stop_review();
        }
        if id == shown || id == live {
            let games_only = id == live;
            // The live tab closing goes to the nearest game open; a tab
            // restored from the last run is only shown once imported.
            let next = {
                let tabs = self.game_tabs.peek();
                let opened = if id == live {
                    tabs.opened_neighbor(id)
                } else {
                    None
                };
                opened.or_else(|| tabs.neighbor(id, games_only))
            };
            if let Some(next) = next {
                if id == live && next != live {
                    let unopened = matches!(
                        self.game_tabs.peek().get(next).map(|tab| &tab.kind),
                        Some(TabKind::Game(Some(kept))) if kept.record.is_none()
                    );
                    // Only tabs whose game isn't imported besides: a game
                    // closing gives way to a new empty tab, which leaves them
                    // as they are; an empty tab stays, as one would replace it.
                    let next = match unopened {
                        true if self.record.peek().is_none() => {
                            self.note(tr!(
                                "Show another tab's game before closing this empty tab."
                            ));
                            return;
                        }
                        true => {
                            let mut tabs = self.game_tabs.write();
                            let new_id = tabs.take_id();
                            tabs.tabs.push(GameTab {
                                id: new_id,
                                kind: TabKind::Game(None),
                                group: None,
                                label: tr!("New game").into(),
                                hover: String::new(),
                                unsaved: false,
                            });
                            new_id
                        }
                        false => next,
                    };
                    // The closing game isn't kept: its tab goes, so leaving
                    // it only stops what runs, and the next run doesn't
                    // bring it back.
                    self.stop_analysis();
                    crate::persist::forget_autosave();
                    let snapshot = match self.game_tabs.peek().get(next).map(|tab| tab.kind.clone())
                    {
                        Some(TabKind::Game(snapshot)) => snapshot,
                        _ => None,
                    };
                    {
                        let mut tabs = self.game_tabs.write();
                        tabs.live = next;
                    }
                    {
                        let mut tabs = self.game_tabs.write();
                        if let Some(tab) = tabs.get_mut(next) {
                            tab.kind = TabKind::Game(None);
                        }
                        // A Summary tab shown stays shown.
                        if id == shown {
                            tabs.shown = next;
                        }
                        tabs.touch(next);
                    }
                    match snapshot {
                        Some(snapshot) => self.enter(*snapshot),
                        None => self.clear_live(),
                    }
                } else {
                    let mut tabs = self.game_tabs.write();
                    if id == shown {
                        // A Summary tab closed shows the live game, not
                        // another game tab, which only switch_tab brings in.
                        let other_game =
                            next != tabs.live && tabs.get(next).is_some_and(GameTab::is_game);
                        tabs.shown = if other_game { tabs.live } else { next };
                    }
                    let shown_now = tabs.shown;
                    tabs.touch(shown_now);
                }
            }
        }
        if let TabKind::Summary(run) = target.kind {
            self.close_folder_run(run);
        }
        let mut tabs = self.game_tabs.write();
        tabs.tabs.retain(|tab| tab.id != id);
        tabs.recent.retain(|each| *each != id);
        if let TabKind::Summary(run) = target.kind {
            for tab in tabs.tabs.iter_mut() {
                if tab.group == Some(run) {
                    tab.group = None;
                }
            }
        }
    }

    /// Closes every tab but `id`, which is shown; a game with changes not
    /// saved stays, and a note says so.
    pub fn close_other_tabs(self, id: TabId) {
        self.switch_tab(id);
        if self.game_tabs.peek().shown != id {
            // A tab restored from the last run opens first (open_restored).
            if *self.busy.peek() {
                self.note(tr!(
                    "Opening this tab's game: close the other tabs once it shows."
                ));
            }
            return;
        }
        let others: Vec<(TabId, bool)> = self
            .game_tabs
            .peek()
            .tabs
            .iter()
            .filter(|tab| tab.id != id)
            .map(|tab| (tab.id, tab.is_game() && tab.unsaved))
            .collect();
        let mut kept = 0;
        for (other, unsaved) in others {
            if unsaved {
                kept += 1;
            } else {
                self.close_tab(other, false);
            }
        }
        if kept > 0 {
            self.note(trn!(
                "{n} tab with changes not saved stayed open.",
                "{n} tabs with changes not saved stayed open.",
                kept
            ));
        }
    }

    /// The run tab `id` belongs to: its own, for a Summary tab, or the one
    /// its game is grouped under.
    pub fn run_of_tab(&self, id: TabId) -> Option<RunId> {
        let tabs = self.game_tabs.peek();
        let tab = tabs.get(id)?;
        match tab.kind {
            TabKind::Summary(run) => Some(run),
            _ => tab.group,
        }
    }

    /// Closes run `run`'s tabs all at once: its Summary tab and the game
    /// tabs grouped under it. A game with changes not saved stays, and a
    /// note says so; with no other game left open, a new empty one takes
    /// their place.
    pub fn close_tab_group(self, run: RunId) {
        if !self.can_change_tabs() {
            return;
        }
        let live_unsaved = self.unsaved();
        let (summary, games, others) = {
            let tabs = self.game_tabs.peek();
            let summary = tabs
                .tabs
                .iter()
                .find(|tab| matches!(tab.kind, TabKind::Summary(each) if each == run))
                .map(|tab| tab.id);
            let games: Vec<(TabId, bool)> = tabs
                .tabs
                .iter()
                .filter(|tab| tab.is_game() && tab.group == Some(run))
                .map(|tab| {
                    let unsaved = if tab.id == tabs.live {
                        live_unsaved
                    } else {
                        tab.unsaved
                    };
                    (tab.id, unsaved)
                })
                .collect();
            let others = tabs
                .tabs
                .iter()
                .filter(|tab| tab.is_game() && tab.group != Some(run))
                .count();
            (summary, games, others)
        };
        let kept = games.iter().filter(|(_, unsaved)| *unsaved).count();
        if others == 0 && kept == 0 && !games.is_empty() {
            self.new_game_tab_now();
        }
        for (id, unsaved) in games {
            if !unsaved {
                self.close_tab(id, false);
            }
        }
        if let Some(summary) = summary {
            self.close_tab(summary, false);
        }
        if kept > 0 {
            self.note(trn!(
                "{n} game with changes not saved stayed open.",
                "{n} games with changes not saved stayed open.",
                kept
            ));
        }
    }

    /// Shows the next tab (or the one before), round the strip.
    pub fn step_game_tab(self, forward: bool) {
        let next = {
            let tabs = self.game_tabs.peek();
            let count = tabs.tabs.len();
            let Some(at) = tabs.tabs.iter().position(|tab| tab.id == tabs.shown) else {
                return;
            };
            // Past tabs whose game didn't open, which would stop the step.
            let mut next = at;
            loop {
                next = if forward {
                    (next + 1) % count
                } else {
                    (next + count - 1) % count
                };
                if next == at || !tabs.unopenable.contains(&tabs.tabs[next].id) {
                    break;
                }
            }
            tabs.tabs[next].id
        };
        self.switch_tab(next);
    }

    /// Moves tab `id` to just before tab `before` (or to the end). A
    /// run's Σ tab moves with its games, a run's game stays in its run,
    /// and a tab dropped on a run goes before the whole run.
    pub fn move_game_tab(mut self, id: TabId, before: Option<TabId>) {
        let mut tabs = self.game_tabs.write();
        tabs.move_tab(id, before);
    }

    /// Keeps in memory only the analyses of the tabs used last (M1): the
    /// rest are on disk, and read again when their turn is shown. On the
    /// web, where the store is read all at once, all stay.
    fn forget_old_analyses(mut self) {
        if !crate::platform::RECORDS_ON_DEMAND {
            return;
        }
        let keep = self.settings.peek().tabs_in_memory.max(1) as usize;
        // A key starts with its lexicon and position (review.rs): the
        // positions of the recent tabs' games stay.
        let positions: std::collections::HashSet<String> = {
            let tabs = self.game_tabs.peek();
            let live = tabs.live;
            tabs.recent
                .iter()
                .take(keep)
                .filter_map(|id| tabs.get(*id))
                .filter_map(|tab| match &tab.kind {
                    TabKind::Game(Some(snapshot)) => snapshot.record.clone(),
                    TabKind::Game(None) if tab.id == live => self.record.peek().clone(),
                    _ => None,
                })
                .flat_map(|record| {
                    let rules = record.rules_key();
                    record
                        .positions
                        .iter()
                        .map(|position| format!("{rules}|{}|", position.cgp))
                        .collect::<Vec<_>>()
                })
                .collect()
        };
        if positions.is_empty() {
            return;
        }
        self.saved.write().retain(|key, _| {
            positions
                .iter()
                .any(|position| key.starts_with(position.as_str()))
        });
    }

    /// The tabs as the last run left them, for the next (T5): each game
    /// tab's game, turn and file, the live one's in the autosave.
    pub fn stored_tabs(&self) -> crate::persist::StoredTabs {
        let tabs = self.game_tabs.read();
        let live_label = self
            .record
            .read()
            .as_ref()
            .map(|record| tab_label(&record.players));
        let stored = tabs
            .tabs
            .iter()
            .filter_map(|tab| match &tab.kind {
                TabKind::Game(None) if tab.id == tabs.live => Some(crate::persist::StoredTab {
                    id: tab.id,
                    live: true,
                    group: tab.group,
                    label: live_label.clone().unwrap_or_else(|| tab.label.clone()),
                    game: None,
                }),
                TabKind::Game(Some(snapshot)) => Some(crate::persist::StoredTab {
                    id: tab.id,
                    live: false,
                    group: tab.group,
                    label: tab.label.clone(),
                    game: Some(crate::persist::StoredGame {
                        lexicon: snapshot.lexicon.clone(),
                        gcg: snapshot.gcg.clone(),
                        cursor: snapshot.cursor,
                        rack: snapshot.rack.clone(),
                        play: snapshot.play,
                        last_cgp: snapshot.last_cgp.clone(),
                        scratch: snapshot.scratch.clone(),
                        next_note: snapshot.next_note.clone(),
                        start_owners: snapshot.start_owners.clone(),
                        saved_path: snapshot.saved_path.clone(),
                        saved_gcg: snapshot.saved_gcg.clone(),
                    }),
                }),
                // An empty tab, and Summary tabs (their runs' reports stay
                // beside the games), aren't kept.
                _ => None,
            })
            .collect();
        crate::persist::StoredTabs { tabs: stored }
    }

    /// Puts back the tabs the last run left (T5), around the live game the
    /// autosave holds: none of their games is imported until shown.
    pub(crate) fn restore_tabs(mut self) {
        let Some(stored) = crate::persist::load_tabs() else {
            return;
        };
        let mut tabs = GameTabs::default();
        tabs.tabs.clear();
        tabs.recent.clear();
        let mut live = None;
        for stored_tab in stored.tabs {
            let id = tabs.take_id();
            let kind = match stored_tab.game {
                Some(game) => {
                    let label = tab_label(&gcg_players(&game.gcg));
                    let hover =
                        tab_hover(game.saved_path.as_deref(), &game.lexicon, game.cursor, 0)
                            .lines()
                            .next()
                            .unwrap_or_default()
                            .to_string();
                    tabs.tabs.push(GameTab {
                        id,
                        kind: TabKind::Game(None),
                        group: None,
                        label,
                        hover,
                        unsaved: game.saved_gcg.as_deref() != Some(game.gcg.as_str()),
                    });
                    TabKind::Game(Some(Box::new(GameSnapshot {
                        record: None,
                        lexicon: game.lexicon,
                        gcg: game.gcg,
                        cursor: game.cursor,
                        rack: game.rack,
                        play: game.play,
                        last_cgp: game.last_cgp,
                        scratch: game.scratch,
                        next_note: game.next_note,
                        start_owners: game.start_owners,
                        saved_path: game.saved_path,
                        saved_game: None,
                        saved_gcg: game.saved_gcg,
                        engine_tab: EngineTab::default(),
                        sim_paused: false,
                    })))
                }
                None if stored_tab.live && live.is_none() => {
                    live = Some(id);
                    tabs.tabs.push(GameTab {
                        id,
                        kind: TabKind::Game(None),
                        group: None,
                        label: stored_tab.label,
                        hover: String::new(),
                        unsaved: false,
                    });
                    TabKind::Game(None)
                }
                None => continue,
            };
            if let Some(tab) = tabs.get_mut(id) {
                tab.kind = kind;
            }
        }
        let Some(live) = live else { return };
        tabs.live = live;
        tabs.shown = live;
        tabs.recent = vec![live];
        self.game_tabs.set(tabs);
    }

    /// Carries on a sim paused by leaving its tab: its plays simmed further,
    /// the new rollouts pooled with the old (continuation.rs).
    pub fn continue_paused_sim(mut self) {
        self.in_tab(EngineTab::Sim, || {
            self.sim.write().left_paused = false;
        });
        // Paused before any play was simmed: nothing to carry on, so the
        // sim starts again.
        let simmed = self.in_tab(EngineTab::Sim, || {
            self.choices.peek().iter().any(|choice| choice.rollouts > 0)
        });
        if simmed {
            self.continue_sim();
        } else {
            self.simulate();
        }
    }
}

#[cfg(test)]
mod label_tests {
    use super::distinct_labels;

    #[test]
    fn tabs_with_the_same_players_are_told_apart() {
        let tab = |label: &str, file: Option<&str>| (label.to_string(), file.map(str::to_string));
        let labels = distinct_labels(&[
            tab("A – B", Some("/games/one.gcg")),
            tab("A – B", Some("C:\\games\\two.gcg")),
            tab("A – B", None),
            tab("A – B", None),
            tab("C – D", Some("/games/three.gcg")),
        ]);
        assert_eq!(
            labels,
            [
                "A – B · one.gcg",
                "A – B · two.gcg",
                "A – B (1)",
                "A – B (2)",
                "C – D"
            ]
        );
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_gcg_names_its_players_by_full_name_or_nickname() {
        let gcg = "#character-encoding UTF-8\n#player1 cresta Cresta Jones\n#player2 josh\n>cresta: AEINRST 8D RETAINS +74 74\n";
        assert_eq!(
            gcg_players(gcg),
            ["Cresta Jones".to_string(), "josh".to_string()]
        );
        assert_eq!(
            gcg_players(""),
            ["Player 1".to_string(), "Player 2".to_string()]
        );
    }

    #[test]
    fn a_closed_tab_gives_way_to_its_neighbor() {
        let mut tabs = GameTabs::default();
        for _ in 0..3 {
            let id = tabs.take_id();
            tabs.tabs.push(GameTab {
                id,
                kind: TabKind::Game(None),
                group: None,
                label: String::new(),
                hover: String::new(),
                unsaved: false,
            });
        }
        tabs.tabs.push(GameTab {
            id: 9,
            kind: TabKind::Summary(1),
            group: None,
            label: String::new(),
            hover: String::new(),
            unsaved: false,
        });
        assert_eq!(tabs.neighbor(2, false), Some(3));
        assert_eq!(tabs.neighbor(4, false), Some(9));
        assert_eq!(tabs.neighbor(4, true), Some(3));
        assert_eq!(tabs.neighbor(1, true), Some(2));
    }

    #[test]
    fn a_new_tab_beside_a_runs_tab_goes_after_the_run() {
        let mut tabs = GameTabs::default();
        let tab = |id, group| GameTab {
            id,
            kind: TabKind::Game(None),
            group,
            label: String::new(),
            hover: String::new(),
            unsaved: false,
        };
        tabs.tabs.push(tab(5, Some(7)));
        tabs.tabs.push(tab(6, Some(7)));
        tabs.tabs.push(tab(8, None));
        // Beside tab 1, right after it; beside the run's first, after
        // the run's last.
        assert_eq!(tabs.after(0), 1);
        assert_eq!(tabs.after(1), 3);
        // Another game in a run's tab takes it out, after the run.
        assert_eq!(tabs.ungroup(5), Some(7));
        let order: Vec<TabId> = tabs.tabs.iter().map(|each| each.id).collect();
        assert_eq!(order, vec![1, 6, 5, 8]);
        assert_eq!(tabs.get(5).unwrap().group, None);
        assert_eq!(tabs.ungroup(8), None);
    }

    #[test]
    fn a_run_moves_as_one_and_keeps_its_games() {
        let mut tabs = GameTabs::default();
        let tab = |id, kind, group| GameTab {
            id,
            kind,
            group,
            label: String::new(),
            hover: String::new(),
            unsaved: false,
        };
        tabs.tabs.push(tab(4, TabKind::Summary(7), Some(7)));
        tabs.tabs.push(tab(5, TabKind::Game(None), Some(7)));
        tabs.tabs.push(tab(6, TabKind::Game(None), Some(7)));
        tabs.tabs.push(tab(8, TabKind::Game(None), None));
        let order = |tabs: &GameTabs| tabs.tabs.iter().map(|each| each.id).collect::<Vec<_>>();
        // The Σ tab takes its games along.
        tabs.move_tab(4, None);
        assert_eq!(order(&tabs), vec![1, 8, 4, 5, 6]);
        // A tab dropped on a run's game goes before the run.
        tabs.move_tab(1, Some(6));
        assert_eq!(order(&tabs), vec![8, 1, 4, 5, 6]);
        // A run's game stays put.
        tabs.move_tab(5, None);
        assert_eq!(order(&tabs), vec![8, 1, 4, 5, 6]);
    }
}
