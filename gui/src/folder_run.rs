//! Game ▸ Analyze…: Analyze game over GCG files dropped or chosen, or every
//! GCG of a folder, a game at a time (D1). Each game gets a tab, several
//! grouped under the run's Summary tab (D2); the players analyzed are both, or one asked for by name (D3);
//! each game's report goes beside its GCG (D4), and a game whose report was
//! made with the same settings is not analyzed again (D5), which is also
//! how a stopped run resumes. The Summary tab (components/summary.rs) shows
//! the run as it goes.

use crate::game_tabs::{gcg_players, tab_label, GameSnapshot, GameTab, RunId, TabId, TabKind};
use crate::report::{read_report, settings_fingerprint, AnalysisReport};
use crate::state::{AppState, Dialog};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;

/// Games to analyze, for the dialog that asks whose moves (D3): empty
/// until some are dropped, typed or chosen.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct FolderChoice {
    /// The folder they are in, or the one file: what the Summary tab is
    /// named after.
    pub folder: String,
    /// Its GCG files' paths, in name order.
    pub files: Vec<String>,
    /// The players' names as the games write them, with how many games
    /// each plays in, most first.
    pub names: Vec<(String, usize)>,
}

/// How a game of a run stands.
#[derive(Clone, Debug, PartialEq)]
pub enum RunGameState {
    Waiting,
    Running,
    /// Analyzed by this run.
    Done,
    /// Its report, made with these settings, was used as it was (D5).
    Reused,
    /// The player asked for doesn't play in it.
    Skipped,
    Failed(String),
}

/// A game of a run.
#[derive(Clone, Debug, PartialEq)]
pub struct RunGame {
    pub path: String,
    /// The file's name, which the summary shows it by.
    pub name: String,
    pub players: [String; 2],
    /// The players whose moves are analyzed.
    pub seats: [bool; 2],
    pub tab: Option<TabId>,
    pub state: RunGameState,
    pub report: Option<AnalysisReport>,
}

/// A folder's run, shown by its Summary tab.
#[derive(Clone, Debug, PartialEq)]
pub struct FolderRun {
    pub id: RunId,
    /// Its Summary tab: none for a single game.
    pub tab: Option<TabId>,
    pub folder: String,
    /// The one player analyzed, by name; `None` for both of each game.
    pub player: Option<String>,
    pub games: Vec<RunGame>,
    pub running: bool,
    pub stopped: bool,
}

impl FolderRun {
    /// How many games are finished with, one way or another.
    pub fn finished(&self) -> usize {
        self.games
            .iter()
            .filter(|game| !matches!(game.state, RunGameState::Waiting | RunGameState::Running))
            .count()
    }
}

/// A path's last part: a file's or folder's name.
pub fn file_name(path: &str) -> String {
    std::path::Path::new(path)
        .file_name()
        .map(|name| name.to_string_lossy().to_string())
        .unwrap_or_else(|| path.to_string())
}

/// The players' names in `texts` (GCGs), with how many games each plays in,
/// most first, then by name.
fn player_names(texts: &[String]) -> Vec<(String, usize)> {
    let mut counts: Vec<(String, usize)> = Vec::new();
    for text in texts {
        let players = gcg_players(text);
        for (seat, name) in players.iter().enumerate() {
            // A player playing themself counts once.
            if seat == 1 && players[0] == *name {
                continue;
            }
            match counts.iter_mut().find(|(each, _)| each == name) {
                Some((_, count)) => *count += 1,
                None => counts.push((name.clone(), 1)),
            }
        }
    }
    counts.sort_by(|first, second| second.1.cmp(&first.1).then(first.0.cmp(&second.0)));
    counts
}

/// The seats `name` plays in a game between `players`; both for no name.
pub fn seats_of(players: &[String; 2], name: Option<&str>) -> [bool; 2] {
    match name {
        None => [true, true],
        Some(name) => [players[0] == name, players[1] == name],
    }
}

/// The games at `paths`, dropped, typed or chosen: each a GCG file, or a
/// folder of them; with their players.
pub fn games_choice(paths: &[String]) -> FolderChoice {
    let mut files: Vec<String> = Vec::new();
    for path in paths.iter().map(|path| path.trim()) {
        if path.is_empty() {
            continue;
        }
        match crate::platform::existing_file(path) {
            Some(file) => {
                if file.to_lowercase().ends_with(".gcg") {
                    files.push(file);
                }
            }
            None => files.extend(crate::platform::folder_files(path, "gcg")),
        }
    }
    files.sort();
    files.dedup();
    // Named for the one path given, or for the folder the files are in.
    let folder = match paths {
        [one] => one.trim().trim_end_matches(['/', '\\']).to_string(),
        _ => files
            .first()
            .and_then(|file| std::path::Path::new(file).parent())
            .map(|parent| parent.to_string_lossy().to_string())
            .unwrap_or_default(),
    };
    let texts: Vec<String> = files
        .iter()
        .filter_map(|path| crate::platform::read_file(path))
        .collect();
    FolderChoice {
        names: player_names(&texts),
        files,
        folder,
    }
}

impl AppState {
    /// Game ▸ Analyze…: the dialog that takes games or a folder, dropped,
    /// typed or chosen, and asks whose moves to analyze in them.
    pub fn analyze_folder(mut self) {
        self.dialog
            .set(Some(Dialog::AnalyzeFolder(FolderChoice::default())));
    }

    /// Starts a run over `choice`'s games for `player` (`None`: both of
    /// each game), its Summary tab shown until a game is analyzed, which
    /// shows instead.
    pub fn start_folder_run(mut self, choice: FolderChoice, player: Option<String>) {
        // Several games get a Summary tab; one is just its own tab.
        let summary = choice.files.len() > 1;
        let (run, tab) = {
            let mut tabs = self.game_tabs.write();
            let run = tabs.take_id();
            let tab = summary.then(|| tabs.take_id());
            if let Some(tab) = tab {
                tabs.tabs.push(GameTab {
                    id: tab,
                    kind: TabKind::Summary(run),
                    group: Some(run),
                    label: file_name(&choice.folder),
                    hover: choice.folder.clone(),
                    unsaved: false,
                });
            }
            (run, tab)
        };
        let games = choice
            .files
            .iter()
            .map(|path| RunGame {
                path: path.clone(),
                name: file_name(path),
                players: [String::new(), String::new()],
                seats: [false, false],
                tab: None,
                state: RunGameState::Waiting,
                report: None,
            })
            .collect();
        self.folder_runs.write().push(FolderRun {
            id: run,
            tab,
            folder: choice.folder,
            player,
            games,
            running: true,
            stopped: false,
        });
        if let Some(tab) = tab {
            self.switch_tab(tab);
        }
        spawn_forever(async move {
            self.run_folder(run).await;
        });
    }

    /// The run `run`, a copy.
    pub fn folder_run(&self, run: RunId) -> Option<FolderRun> {
        self.folder_runs
            .read()
            .iter()
            .find(|each| each.id == run)
            .cloned()
    }

    fn update_run(mut self, run: RunId, change: impl FnOnce(&mut FolderRun)) {
        if let Some(each) = self
            .folder_runs
            .write()
            .iter_mut()
            .find(|each| each.id == run)
        {
            change(each);
        }
    }

    fn update_run_game(self, run: RunId, index: usize, change: impl FnOnce(&mut RunGame)) {
        self.update_run(run, |each| {
            if let Some(game) = each.games.get_mut(index) {
                change(game);
            }
        });
    }

    /// Whether run `run` goes on: not stopped, and its Summary tab open.
    fn run_goes_on(&self, run: RunId) -> bool {
        self.folder_runs
            .peek()
            .iter()
            .any(|each| each.id == run && !each.stopped)
    }

    /// Stops run `run` after the turn being analyzed, keeping what is done:
    /// running it again carries on from there (D5).
    pub fn stop_folder_run(self, run: RunId) {
        let games: Vec<TabId> = self
            .folder_run(run)
            .map(|each| each.games.iter().filter_map(|game| game.tab).collect())
            .unwrap_or_default();
        self.update_run(run, |each| each.stopped = true);
        if self
            .review_tab
            .peek()
            .is_some_and(|tab| games.contains(&tab))
        {
            self.stop_review();
        }
    }

    /// The running run whose game tab `tab` is: its id, and which of its
    /// games and of how many.
    pub fn running_run_of(&self, tab: TabId) -> Option<(RunId, usize, usize)> {
        self.folder_runs.read().iter().find_map(|each| {
            let at = each.games.iter().position(|game| game.tab == Some(tab))?;
            (each.running && !each.stopped).then_some((each.id, at + 1, each.games.len()))
        })
    }

    /// Forgets run `run`, whose Summary tab closed: stopped, its games'
    /// tabs left open.
    pub fn forget_folder_run(mut self, run: RunId) {
        self.stop_folder_run(run);
        self.folder_runs.write().retain(|each| each.id != run);
    }

    /// Analyzes run `run`'s games in turn.
    async fn run_folder(self, run: RunId) {
        let Some(first) = self.folder_run(run) else {
            return;
        };
        let fingerprint = settings_fingerprint(&self.settings.peek());
        let lexicon = self.settings.peek().lexicon.clone();
        for (index, game) in first.games.iter().enumerate() {
            if !self.run_goes_on(run) {
                break;
            }
            let Some(text) = crate::platform::read_file(&game.path) else {
                self.update_run_game(run, index, |each| {
                    each.state = RunGameState::Failed("Couldn't read the file".into());
                });
                continue;
            };
            let players = gcg_players(&text);
            let seats = seats_of(&players, first.player.as_deref());
            self.update_run_game(run, index, |each| {
                each.players = players.clone();
                each.seats = seats;
            });
            if seats == [false, false] {
                self.update_run_game(run, index, |each| each.state = RunGameState::Skipped);
                continue;
            }
            // Analyzed before with these settings: its report stands (D5).
            if let Some(report) = read_report(Some(&game.path), &text)
                .filter(|report| report.reusable(&fingerprint, seats))
            {
                let tab = self.add_run_tab(run, &game.path, &text, &lexicon, None);
                self.update_run_game(run, index, |each| {
                    each.tab = Some(tab);
                    each.report = Some(report);
                    each.state = RunGameState::Reused;
                });
                continue;
            }
            let Some(engine) = self.engine() else { break };
            self.update_run_game(run, index, |each| each.state = RunGameState::Running);
            let record = match engine.import_gcg(&text, &lexicon, None).await {
                Ok(record) => record,
                Err(error) => {
                    self.update_run_game(run, index, |each| {
                        each.state = RunGameState::Failed(error.to_string());
                    });
                    continue;
                }
            };
            let tab = self.add_run_tab(run, &game.path, &text, &lexicon, Some(record.clone()));
            self.update_run_game(run, index, |each| each.tab = Some(tab));
            // The game analyzed shows, unless the user went to a tab of
            // another's.
            let shown = self.game_tabs.peek().shown;
            let following = first.tab.is_none()
                || self
                    .game_tabs
                    .peek()
                    .get(shown)
                    .is_some_and(|each| each.group == Some(run));
            if following && shown != tab && self.can_change_tabs() {
                self.switch_tab(tab);
            }
            // One analysis runs at a time: wait for an Analyze game of the
            // user's own to finish.
            while self.review.peek().is_some() && self.run_goes_on(run) {
                crate::platform::sleep_ms(500).await;
            }
            if !self.run_goes_on(run) {
                self.update_run_game(run, index, |each| each.state = RunGameState::Waiting);
                break;
            }
            let result = self.review_record(tab, record.clone(), seats).await;
            let report = read_report(Some(&game.path), &record.gcg);
            self.update_run_game(run, index, |each| {
                each.state = match result {
                    Some((true, _)) => RunGameState::Done,
                    Some((false, _)) => RunGameState::Waiting,
                    None => RunGameState::Failed("The engine isn't ready".into()),
                };
                each.report = report;
            });
        }
        self.update_run(run, |each| each.running = false);
        let finished = self
            .folder_run(run)
            .map(|each| each.finished())
            .unwrap_or(0);
        let total = first.games.len();
        if finished == total && total > 1 {
            self.note(format!(
                "{}: every game is analyzed.",
                file_name(&first.folder)
            ));
        } else if finished == total {
            self.note("Analysis complete: every turn is graded.");
        }
    }

    /// Adds a tab for a run's game, after the run's other tabs: imported
    /// already (`record`), or when it is first shown.
    fn add_run_tab(
        mut self,
        run: RunId,
        path: &str,
        text: &str,
        lexicon: &str,
        record: Option<magpie_client::types::GameRecord>,
    ) -> TabId {
        // A run of one game has no Summary tab to group under.
        let grouped = self.folder_run(run).is_some_and(|each| each.tab.is_some());
        if let Some(open) =
            self.open_tab_of(path, record.as_ref().map(|record| record.gcg.as_str()))
        {
            if !grouped {
                return open;
            }
            let mut tabs = self.game_tabs.write();
            let at = tabs.tabs.iter().position(|tab| tab.id == open);
            let after = tabs
                .tabs
                .iter()
                .rposition(|tab| tab.group == Some(run) && tab.id != open);
            // Moved in with the run's other tabs.
            if let (Some(at), Some(after)) = (at, after) {
                let mut tab = tabs.tabs.remove(at);
                tab.group = Some(run);
                let after = if after > at { after } else { after + 1 };
                let len = tabs.tabs.len();
                tabs.tabs.insert(after.min(len), tab);
            }
            return open;
        }
        let players = record
            .as_ref()
            .map_or_else(|| gcg_players(text), |record| record.players.clone());
        let gcg = record
            .as_ref()
            .map_or_else(|| text.to_string(), |record| record.gcg.clone());
        let snapshot = GameSnapshot {
            lexicon: record
                .as_ref()
                .map_or_else(|| lexicon.to_string(), |record| record.lexicon.clone()),
            gcg: gcg.clone(),
            cursor: record.as_ref().map_or(0, |record| record.event_count()),
            rack: String::new(),
            play: None,
            last_cgp: None,
            start_owners: None,
            saved_path: Some(path.to_string()),
            saved_game: record.clone(),
            saved_gcg: Some(gcg),
            engine_tab: EngineTab::default(),
            sim_paused: false,
            record,
        };
        let mut tabs = self.game_tabs.write();
        let id = tabs.take_id();
        // After the run's other tabs, or a lone game's after the tab shown.
        let shown = tabs.shown;
        let at = if grouped {
            tabs.tabs.iter().rposition(|tab| tab.group == Some(run))
        } else {
            tabs.tabs.iter().position(|tab| tab.id == shown)
        }
        .map_or(tabs.tabs.len(), |at| at + 1);
        tabs.tabs.insert(
            at,
            GameTab {
                id,
                kind: TabKind::Game(Some(Box::new(snapshot))),
                group: grouped.then_some(run),
                label: tab_label(&players),
                hover: path.to_string(),
                unsaved: false,
            },
        );
        id
    }

    /// The tab that has the game of the file at `path` open already, as it
    /// is (`gcg`, when known, the game it must still hold): a run uses it
    /// rather than opening the game again.
    fn open_tab_of(&self, path: &str, gcg: Option<&str>) -> Option<TabId> {
        let tabs = self.game_tabs.peek();
        tabs.tabs.iter().find_map(|tab| {
            let (saved_path, shown_gcg, unsaved) = if tab.id == tabs.live {
                let record = self.record.peek();
                (
                    self.saved_path.peek().clone(),
                    record.as_ref().map(|record| record.gcg.clone()),
                    self.unsaved(),
                )
            } else {
                match &tab.kind {
                    TabKind::Game(Some(snapshot)) => (
                        snapshot.saved_path.clone(),
                        Some(snapshot.gcg.clone()),
                        tab.unsaved,
                    ),
                    _ => return None,
                }
            };
            let same_game = gcg.is_none_or(|gcg| shown_gcg.as_deref() == Some(gcg));
            (saved_path.as_deref() == Some(path) && same_game && !unsaved).then_some(tab.id)
        })
    }

    /// Shows a run's game; at a turn (its event, and the Engine tab its
    /// analysis shows in) when given.
    pub fn open_run_game(mut self, tab: TabId, turn: Option<(usize, EngineTab)>) {
        if let Some((event, engine_tab)) = turn {
            let live = self.game_tabs.peek().live;
            if live == tab {
                self.switch_tab(tab);
                self.navigate(event);
                self.show_tab(engine_tab);
                return;
            }
            if let Some(TabKind::Game(Some(snapshot))) = self
                .game_tabs
                .write()
                .tabs
                .iter_mut()
                .find(|each| each.id == tab)
                .map(|each| &mut each.kind)
            {
                snapshot.cursor = event;
                snapshot.engine_tab = engine_tab;
            }
        }
        self.switch_tab(tab);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_folders_players_are_listed_by_their_games() {
        let game = |one: &str, two: &str| format!("#player1 {one} {one}\n#player2 {two} {two}\n");
        let texts = vec![
            game("Josh", "Cresta"),
            game("Ather", "Josh"),
            game("Cresta", "Ather"),
            game("Josh", "Will"),
        ];
        assert_eq!(
            player_names(&texts),
            vec![
                ("Josh".to_string(), 3),
                ("Ather".to_string(), 2),
                ("Cresta".to_string(), 2),
                ("Will".to_string(), 1)
            ]
        );
        let players = ["Josh".to_string(), "Cresta".to_string()];
        assert_eq!(seats_of(&players, Some("Cresta")), [false, true]);
        assert_eq!(seats_of(&players, Some("Will")), [false, false]);
        assert_eq!(seats_of(&players, None), [true, true]);
    }
}
