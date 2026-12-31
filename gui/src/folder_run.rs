//! Analyze ▸ Analyze…: Analyze game over GCG files dropped or chosen, or every
//! GCG of a folder, a game at a time (D1). Each game gets a tab, several
//! grouped under the run's Summary tab (D2); the players analyzed are both, or those asked for by name (D3);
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
    /// The games open in tabs, in their order, for a run over them instead
    /// of files: each tab with its game's name.
    pub tabs: Vec<(TabId, String)>,
}

impl FolderChoice {
    /// How many games it has.
    pub fn count(&self) -> usize {
        if self.tabs.is_empty() {
            self.files.len()
        } else {
            self.tabs.len()
        }
    }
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
    /// None of the players asked for plays in it.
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
    /// A game already open in its tab (`tab`), analyzed as it is there
    /// rather than read from `path`, which is its file's if it has one.
    pub open: bool,
    pub state: RunGameState,
    pub report: Option<AnalysisReport>,
    /// How long this run took to analyze it, in seconds: none for a game
    /// not analyzed by it.
    pub seconds: Option<f64>,
}

/// A folder's run, shown by its Summary tab.
#[derive(Clone, Debug, PartialEq)]
pub struct FolderRun {
    pub id: RunId,
    /// Its Summary tab: none for a single game.
    pub tab: Option<TabId>,
    pub folder: String,
    /// The players analyzed, by name: in a game between two of them, both;
    /// empty for both players of each game.
    pub picked: Vec<String>,
    pub games: Vec<RunGame>,
    pub running: bool,
    pub stopped: bool,
    /// Whether its Summary tab was closed: Analyze ▸ Reopen summary brings it
    /// back (MAX_CLOSED_RUNS are kept).
    pub closed: bool,
    /// When it started (`platform::now_ms`).
    pub started_ms: f64,
    /// How long it ran, in seconds, once it is over.
    pub seconds: Option<f64>,
}

/// How many runs whose Summary tabs closed are kept to reopen.
pub const MAX_CLOSED_RUNS: usize = 8;

impl FolderRun {
    /// Whether the run analyzes `name`'s moves.
    pub fn analyzes(&self, name: &str) -> bool {
        self.picked.is_empty() || self.picked.iter().any(|picked| picked == name)
    }

    /// The one player the run analyzes, when it was asked for just one.
    pub fn only_player(&self) -> Option<String> {
        match self.picked.as_slice() {
            [only] => Some(only.clone()),
            _ => None,
        }
    }

    /// Whose moves the run analyzes, when it was asked for some players:
    /// "Josh's moves", "Josh and Will's moves", "Josh, Will and Ann's moves".
    pub fn whose_moves(&self) -> Option<String> {
        let (last, rest) = self.picked.split_last()?;
        if rest.is_empty() {
            return Some(tr!("{player}'s moves", player = last));
        }
        // i18n: {players} is a list of players' names, as "Josh, Will"; {player} the last one's.
        Some(tr!(
            "{players} and {player}'s moves",
            players = rest.join(", "),
            player = last
        ))
    }

    /// The player in every game of the run: the one analyzed, else one
    /// whose name every game has.
    pub fn common_player(&self) -> Option<String> {
        if let Some(player) = self.only_player() {
            return Some(player);
        }
        let first = self.games.first()?;
        first
            .players
            .iter()
            .find(|name| {
                !name.is_empty() && self.games.iter().all(|game| game.players.contains(name))
            })
            .cloned()
    }

    /// How many games are finished with, one way or another.
    pub fn finished(&self) -> usize {
        self.games
            .iter()
            .filter(|game| !matches!(game.state, RunGameState::Waiting | RunGameState::Running))
            .count()
    }
}

/// A time taken, as "1h 04m", "3m 12s" or "48s".
pub fn duration_text(seconds: f64) -> String {
    let whole = seconds.max(0.0).round() as u64;
    let (hours, minutes, secs) = (whole / 3600, whole / 60 % 60, whole % 60);
    if hours > 0 {
        // i18n: Hours and minutes, as "1h 04m".
        tr!(
            "{hours}h {minutes}m",
            hours,
            minutes = format!("{minutes:02}")
        )
    } else if minutes > 0 {
        // i18n: Minutes and seconds, as "3m 12s".
        tr!(
            "{minutes}m {seconds}s",
            minutes,
            seconds = format!("{secs:02}")
        )
    } else {
        // i18n: Seconds, as "48s".
        tr!("{seconds}s", seconds = secs)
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

/// The seats `names` play in a game between `players`: both when two of
/// them play each other, and both for no names.
pub fn seats_of(players: &[String; 2], names: &[String]) -> [bool; 2] {
    if names.is_empty() {
        return [true, true];
    }
    players.clone().map(|player| names.contains(&player))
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
    // Oldest first, by when each file was made.
    files.sort_by_cached_key(|file| {
        crate::platform::file_created_ms(file).map_or(i64::MAX, |ms| ms as i64)
    });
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
        tabs: Vec::new(),
    }
}

/// A game open in a tab, as `open_game` finds it.
struct OpenGame {
    gcg: String,
    lexicon: String,
    path: Option<String>,
    record: Option<magpie_client::types::GameRecord>,
}

/// What the run over the games open in tabs is named after.
pub const OPEN_GAMES: &str = n!("Open games");

impl AppState {
    /// Analyze ▸ Analyze game(s)…: the dialog that takes games or a folder, dropped,
    /// typed or chosen, and asks whose moves to analyze in them.
    pub fn analyze_folder(mut self) {
        self.dialog
            .set(Some(Dialog::AnalyzeFolder(FolderChoice::default())));
    }

    /// Analyze ▸ Analyze all games in every tab…: the same dialog for the games
    /// open in tabs, which asks only whose moves to analyze.
    pub fn analyze_open_games(mut self) {
        let choice = self.open_games_choice();
        self.dialog.set(Some(Dialog::AnalyzeFolder(choice)));
    }

    /// Whether a tab has a game to analyze.
    pub fn has_open_games(&self) -> bool {
        // Read, so what asks is drawn again when they change.
        let _ = (self.record.read(), self.play.read());
        let tab_ids: Vec<TabId> = self
            .game_tabs
            .read()
            .tabs
            .iter()
            .map(|tab| tab.id)
            .collect();
        tab_ids.into_iter().any(|tab| self.open_game(tab).is_some())
    }

    /// The game open in tab `tab`, as it is now: its GCG, its lexicon, its
    /// file's path, and its record when imported. A game against MAGPIE
    /// still being played, or one with no moves, has none.
    fn open_game(&self, tab: TabId) -> Option<OpenGame> {
        let tabs = self.game_tabs.peek();
        let game = if tabs.live == tab {
            if self.session().is_some() {
                return None;
            }
            let record = self.record.peek().clone()?;
            OpenGame {
                gcg: record.gcg.clone(),
                lexicon: record.lexicon.clone(),
                path: self.saved_path.peek().clone(),
                record: Some(record),
            }
        } else {
            match &tabs.get(tab)?.kind {
                TabKind::Game(Some(snapshot)) if snapshot.play.is_none() => OpenGame {
                    gcg: snapshot.gcg.clone(),
                    lexicon: snapshot.lexicon.clone(),
                    path: snapshot.saved_path.clone(),
                    record: snapshot.record.clone(),
                },
                _ => return None,
            }
        };
        crate::game_tabs::gcg_has_moves(&game.gcg).then_some(game)
    }

    /// The games open in tabs, to analyze them all.
    pub fn open_games_choice(&self) -> FolderChoice {
        let tab_ids = self
            .game_tabs
            .peek()
            .tabs
            .iter()
            .map(|tab| tab.id)
            .collect();
        self.games_choice_in(tab_ids)
    }

    /// The games open in `tab_ids`, to analyze them.
    pub fn games_choice_in(&self, tab_ids: Vec<TabId>) -> FolderChoice {
        let mut tabs = Vec::new();
        let mut texts = Vec::new();
        for tab in tab_ids {
            if let Some(game) = self.open_game(tab) {
                let name = game
                    .path
                    .as_deref()
                    .map_or_else(|| tab_label(&gcg_players(&game.gcg)), file_name);
                tabs.push((tab, name));
                texts.push(game.gcg);
            }
        }
        FolderChoice {
            folder: crate::i18n::text(OPEN_GAMES).into(),
            files: Vec::new(),
            names: player_names(&texts),
            tabs,
        }
    }

    /// Starts a run over `choice`'s games for the players `picked` (none:
    /// both of each game), its Summary tab shown until a game is analyzed,
    /// which shows instead.
    pub fn start_folder_run(mut self, choice: FolderChoice, picked: Vec<String>) {
        // Several games get a Summary tab; one is just its own tab.
        let summary = choice.count() > 1;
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
        let games = if choice.tabs.is_empty() {
            choice
                .files
                .iter()
                .map(|path| RunGame {
                    path: path.clone(),
                    name: file_name(path),
                    players: [String::new(), String::new()],
                    seats: [false, false],
                    tab: None,
                    open: false,
                    state: RunGameState::Waiting,
                    report: None,
                    seconds: None,
                })
                .collect()
        } else {
            choice
                .tabs
                .iter()
                .map(|(tab, name)| RunGame {
                    path: String::new(),
                    name: name.clone(),
                    players: [String::new(), String::new()],
                    seats: [false, false],
                    tab: Some(*tab),
                    open: true,
                    state: RunGameState::Waiting,
                    report: None,
                    seconds: None,
                })
                .collect()
        };
        self.folder_runs.write().push(FolderRun {
            id: run,
            tab,
            folder: choice.folder,
            picked,
            games,
            running: true,
            stopped: false,
            closed: false,
            started_ms: crate::platform::now_ms(),
            seconds: None,
        });
        if let Some(tab) = tab {
            self.switch_tab(tab);
        }
        spawn_forever(async move {
            self.run_folder(run).await;
        });
    }

    /// Opens a Summary tab of the game shown for `seat`'s moves (the
    /// history's Full analysis link): a run over just this game, over
    /// already, its report from the turns' kept analyses, or else the one
    /// kept for the game.
    pub fn open_game_summary(mut self, seat: usize) {
        let Some(record) = self.record.peek().clone() else {
            return;
        };
        // Both players' turns, for the game's win % graph; the totals and
        // the lists are the player's alone, the one analyzed.
        let turns: Vec<usize> = (0..record.event_count())
            .filter(|at| record.analyzed_move(*at).is_some())
            .collect();
        let analyzed = [seat == 0, seat == 1];
        let built = self.game_report(&record, &turns, analyzed);
        let report = if !built.turns.iter().any(|turn| turn.player == seat) {
            let path = self.saved_path.peek().clone();
            match read_report(path.as_deref(), &record.gcg) {
                Some(report) => report,
                None => {
                    // i18n: "Analyze game" is the name of a command.
                    self.note(tr!(
                        "This game's turns have no analysis yet: Analyze game first."
                    ));
                    return;
                }
            }
        } else {
            built
        };
        let players = record.players.clone();
        let name = players[seat.min(1)].clone();
        let (live, label) = {
            let tabs = self.game_tabs.peek();
            let label = tabs
                .get(tabs.live)
                .map_or_else(|| tab_label(&players), |tab| tab.label.clone());
            (tabs.live, label)
        };
        let path = self.saved_path.peek().clone().unwrap_or_default();
        let (run, tab) = {
            let mut tabs = self.game_tabs.write();
            let run = tabs.take_id();
            let tab = tabs.take_id();
            // Beside the game's tab.
            let at = tabs
                .tabs
                .iter()
                .position(|each| each.id == live)
                .map_or(tabs.tabs.len(), |at| at + 1);
            tabs.tabs.insert(
                at,
                GameTab {
                    id: tab,
                    kind: TabKind::Summary(run),
                    group: Some(run),
                    // i18n: A player's summary tab: {player} is the player's name, {game} the game's tab's label.
                    label: tr!("{player}: {game}", player = name, game = label),
                    hover: tr!("{player}'s moves in {game}", player = name, game = label),
                    unsaved: false,
                },
            );
            (run, tab)
        };
        let now = crate::platform::now_ms();
        self.folder_runs.write().push(FolderRun {
            id: run,
            tab: Some(tab),
            folder: label.clone(),
            picked: vec![name],
            games: vec![RunGame {
                path,
                name: label,
                players,
                seats: analyzed,
                tab: Some(live),
                open: true,
                state: RunGameState::Reused,
                report: Some(report),
                seconds: None,
            }],
            running: false,
            stopped: false,
            closed: false,
            started_ms: now,
            seconds: None,
        });
        self.switch_tab(tab);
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

    /// Puts run `run` aside, its Summary tab closed: stopped, its games'
    /// tabs left open, and kept to reopen, as are the last MAX_CLOSED_RUNS
    /// closed.
    pub fn close_folder_run(mut self, run: RunId) {
        self.stop_folder_run(run);
        let mut runs = self.folder_runs.write();
        if let Some(each) = runs.iter_mut().find(|each| each.id == run) {
            each.closed = true;
            each.tab = None;
        }
        // The closed runs in the order they closed: the oldest go.
        let mut closed = runs.iter().filter(|each| each.closed).count();
        runs.retain(|each| {
            if each.closed && each.id != run && closed > MAX_CLOSED_RUNS {
                closed -= 1;
                return false;
            }
            true
        });
        // The run just closed goes last, as the most recent.
        if let Some(at) = runs.iter().position(|each| each.id == run) {
            let each = runs.remove(at);
            runs.push(each);
        }
    }

    /// The runs whose Summary tabs closed, the most recent first: their
    /// ids and folder names.
    pub fn closed_runs(&self) -> Vec<(RunId, String)> {
        self.folder_runs
            .read()
            .iter()
            .rev()
            .filter(|each| each.closed)
            .map(|each| (each.id, file_name(&each.folder)))
            .collect()
    }

    /// Opens run `run`'s Summary tab again (the most recent closed with
    /// `None`), with the game tabs of its still open grouped under it.
    pub fn reopen_summary(mut self, run: Option<RunId>) {
        let Some(run) = run.or_else(|| self.closed_runs().first().map(|(id, _)| *id)) else {
            return;
        };
        let Some(found) = self.folder_run(run).filter(|each| each.closed) else {
            return;
        };
        let games: Vec<TabId> = found.games.iter().filter_map(|game| game.tab).collect();
        let tab = {
            let mut tabs = self.game_tabs.write();
            let tab = tabs.take_id();
            tabs.tabs.push(GameTab {
                id: tab,
                kind: TabKind::Summary(run),
                group: Some(run),
                label: file_name(&found.folder),
                hover: found.folder.clone(),
                unsaved: false,
            });
            for each in tabs.tabs.iter_mut() {
                if games.contains(&each.id) && each.group.is_none() {
                    each.group = Some(run);
                }
            }
            tab
        };
        self.update_run(run, |each| {
            each.closed = false;
            each.tab = Some(tab);
        });
        self.switch_tab(tab);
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
            if game.open {
                if !self
                    .run_open_game(run, index, game, first.tab, &first.picked, &fingerprint)
                    .await
                {
                    break;
                }
                continue;
            }
            let Some(text) = crate::platform::read_file(&game.path) else {
                self.update_run_game(run, index, |each| {
                    each.state = RunGameState::Failed(tr!("Couldn't read the file").into());
                });
                continue;
            };
            let players = gcg_players(&text);
            let seats = seats_of(&players, &first.picked);
            self.update_run_game(run, index, |each| {
                each.players = players.clone();
                each.seats = seats;
            });
            if seats == [false, false] {
                self.update_run_game(run, index, |each| each.state = RunGameState::Skipped);
                continue;
            }
            // Analyzed before with these settings, and the GCG not changed
            // since its report beside it was written: its report stands (D5).
            let gcg_changed = matches!(
                (
                    crate::platform::file_modified_ms(&game.path),
                    crate::platform::file_modified_ms(&crate::report::report_path(&game.path)),
                ),
                (Some(gcg), Some(report)) if gcg > report
            );
            if let Some(report) = read_report(Some(&game.path), &text)
                .filter(|report| !gcg_changed && report.reusable(&fingerprint, seats))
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
            if !self
                .analyze_run_game(run, index, tab, first.tab, record, seats, Some(&game.path))
                .await
            {
                break;
            }
        }
        let seconds = (crate::platform::now_ms() - first.started_ms) / 1000.0;
        self.update_run(run, |each| {
            each.running = false;
            each.seconds = Some(seconds);
        });
        let Some(done) = self.folder_run(run) else {
            return;
        };
        let total = first.games.len();
        if done.finished() < total {
            return;
        }
        match done.tab {
            // Every game done: the Summary says how they went, shown
            // unless the user is away from the run's tabs.
            Some(summary) => {
                let shown = self.game_tabs.peek().shown;
                let following = shown == summary
                    || done.games.iter().any(|game| game.tab == Some(shown))
                    || self
                        .game_tabs
                        .peek()
                        .get(shown)
                        .is_some_and(|each| each.group == Some(run));
                if following && shown != summary && self.can_change_tabs() {
                    self.switch_tab(summary);
                } else if !following {
                    // i18n: {folder} is the name of the folder (or "Open games") analyzed; {time} how long it took, as "3m 12s".
                    self.note(tr!(
                        "{folder}: every game is analyzed, in {time}.",
                        folder = file_name(&first.folder),
                        time = duration_text(seconds)
                    ));
                }
            }
            // i18n: {time} is how long it took, as "3m 12s".
            None => self.note(tr!(
                "Analysis complete in {time}: every turn is graded.",
                time = duration_text(seconds)
            )),
        }
    }

    /// Shows a run's game `tab` as it is analyzed, unless the user went to a
    /// tab of another's, then analyzes it, once the user's own Analyze game
    /// is done. Returns whether the run goes on.
    #[allow(clippy::too_many_arguments)]
    async fn analyze_run_game(
        self,
        run: RunId,
        index: usize,
        tab: TabId,
        summary: Option<TabId>,
        record: magpie_client::types::GameRecord,
        seats: [bool; 2],
        path: Option<&str>,
    ) -> bool {
        let shown = self.game_tabs.peek().shown;
        let run_tabs: Vec<TabId> = self
            .folder_run(run)
            .map(|each| each.games.iter().filter_map(|game| game.tab).collect())
            .unwrap_or_default();
        let following = summary.is_none()
            || run_tabs.contains(&shown)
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
            return false;
        }
        let started = crate::platform::now_ms();
        let result = self.review_record(tab, record.clone(), seats).await;
        let seconds = (crate::platform::now_ms() - started) / 1000.0;
        // A browser's kept reports can't be read back while the app runs, but
        // it has every turn's analysis in memory.
        let report =
            read_report(path, &record.gcg).or_else(|| self.kept_report(&record, seats, path));
        self.update_run_game(run, index, |each| {
            each.seconds = Some(seconds);
            each.state = match result {
                Some((true, _, _)) => RunGameState::Done,
                Some((false, _, _)) => RunGameState::Waiting,
                None => RunGameState::Failed(tr!("The engine isn't ready").into()),
            };
            each.report = report;
        });
        true
    }

    /// The report of the players `seats` of a game from its turns' kept
    /// analyses, if any has one.
    fn kept_report(
        &self,
        record: &magpie_client::types::GameRecord,
        seats: [bool; 2],
        path: Option<&str>,
    ) -> Option<AnalysisReport> {
        let events = record.events();
        let turns: Vec<usize> = (0..record.event_count())
            .filter(|at| record.analyzed_move(*at).is_some())
            .filter(|at| {
                events
                    .get(*at)
                    .is_some_and(|event| seats[event.player.min(1)])
            })
            .collect();
        let mut report = self.game_report(record, &turns, seats);
        report.gcg = path.unwrap_or_default().into();
        (!report.turns.is_empty()).then_some(report)
    }

    /// Analyzes a run's game open in its tab, as it is there now. Returns
    /// whether the run goes on.
    async fn run_open_game(
        mut self,
        run: RunId,
        index: usize,
        game: &RunGame,
        summary: Option<TabId>,
        picked: &[String],
        fingerprint: &str,
    ) -> bool {
        let Some(tab) = game.tab else { return true };
        let Some(open) = self.open_game(tab) else {
            self.update_run_game(run, index, |each| {
                each.state = RunGameState::Failed(
                    tr!("Its tab was closed, or its game has no moves").into(),
                );
            });
            return true;
        };
        let players = gcg_players(&open.gcg);
        let seats = seats_of(&players, picked);
        self.update_run_game(run, index, |each| {
            each.players = players.clone();
            each.seats = seats;
            each.path = open.path.clone().unwrap_or_default();
        });
        if seats == [false, false] {
            self.update_run_game(run, index, |each| each.state = RunGameState::Skipped);
            return true;
        }
        if let Some(report) = read_report(open.path.as_deref(), &open.gcg)
            .filter(|report| report.reusable(fingerprint, seats))
        {
            self.update_run_game(run, index, |each| {
                each.report = Some(report);
                each.state = RunGameState::Reused;
            });
            return true;
        }
        let Some(engine) = self.engine() else {
            return false;
        };
        self.update_run_game(run, index, |each| each.state = RunGameState::Running);
        let record = match open.record {
            Some(record) => record,
            None => match engine.import_gcg(&open.gcg, &open.lexicon, None).await {
                Ok(record) => {
                    // The tab keeps the game imported, as showing it would.
                    let mut tabs = self.game_tabs.write();
                    if let Some(GameTab {
                        kind: TabKind::Game(Some(snapshot)),
                        ..
                    }) = tabs.tabs.iter_mut().find(|each| each.id == tab)
                    {
                        if snapshot.gcg == open.gcg {
                            snapshot.record = Some(record.clone());
                        }
                    }
                    record
                }
                Err(error) => {
                    self.update_run_game(run, index, |each| {
                        each.state = RunGameState::Failed(error.to_string());
                    });
                    return true;
                }
            },
        };
        self.analyze_run_game(
            run,
            index,
            tab,
            summary,
            record,
            seats,
            open.path.as_deref(),
        )
        .await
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
            scratch: String::new(),
            next_note: String::new(),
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
            tabs.tabs
                .iter()
                .rposition(|tab| tab.group == Some(run))
                .map_or(tabs.tabs.len(), |at| at + 1)
        } else {
            tabs.tabs
                .iter()
                .position(|tab| tab.id == shown)
                .map_or(tabs.tabs.len(), |at| tabs.after(at))
        };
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
    pub(crate) fn open_tab_of(&self, path: &str, gcg: Option<&str>) -> Option<TabId> {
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
    /// Opens game `index` of run `run` (at a turn, on an analysis tab),
    /// reading it from its file into a tab again if its tab was closed.
    pub fn open_run_turn(self, run: RunId, index: usize, turn: Option<(usize, EngineTab)>) {
        let Some(game) = self
            .folder_run(run)
            .and_then(|each| each.games.get(index).cloned())
        else {
            return;
        };
        let open = game.tab.filter(|tab| {
            let tabs = self.game_tabs.peek();
            tabs.live == *tab || tabs.get(*tab).is_some()
        });
        let tab = match open {
            Some(tab) => tab,
            None => {
                let Some(text) = crate::platform::read_file(&game.path) else {
                    self.note(tr!("Couldn't read {file}.", file = game.name));
                    return;
                };
                let lexicon = game.report.as_ref().map_or_else(
                    || self.settings.peek().lexicon.clone(),
                    |report| report.lexicon.clone(),
                );
                let tab = self.add_run_tab(run, &game.path, &text, &lexicon, None);
                self.update_run_game(run, index, |each| each.tab = Some(tab));
                tab
            }
        };
        self.open_run_game(tab, turn);
    }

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
                // The rack kept is the one shown at the turn left, which
                // entering the tab would put on this turn in place of its own.
                if snapshot.cursor != event {
                    snapshot.rack.clear();
                }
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
    fn times_read_in_hours_minutes_or_seconds() {
        assert_eq!(duration_text(48.4), "48s");
        assert_eq!(duration_text(192.0), "3m 12s");
        assert_eq!(duration_text(3840.0), "1h 04m");
    }

    #[test]
    fn a_run_analyzes_the_players_picked() {
        let run = |picked: &[&str]| FolderRun {
            id: 0,
            tab: None,
            folder: String::new(),
            picked: picked.iter().map(|name| name.to_string()).collect(),
            games: Vec::new(),
            running: false,
            stopped: false,
            closed: false,
            started_ms: 0.0,
            seconds: None,
        };
        let both = run(&[]);
        assert!(both.analyzes("Josh") && both.only_player().is_none());
        assert_eq!(both.whose_moves(), None);
        let one = run(&["Josh"]);
        assert!(one.analyzes("Josh") && !one.analyzes("Will"));
        assert_eq!(one.only_player().as_deref(), Some("Josh"));
        assert_eq!(one.whose_moves().as_deref(), Some("Josh's moves"));
        let two = run(&["Josh", "Will"]);
        assert!(two.analyzes("Will") && !two.analyzes("Ann") && two.only_player().is_none());
        assert_eq!(two.whose_moves().as_deref(), Some("Josh and Will's moves"));
        assert_eq!(
            run(&["Josh", "Will", "Ann"]).whose_moves().as_deref(),
            Some("Josh, Will and Ann's moves")
        );
    }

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
        let names = |names: &[&str]| {
            names
                .iter()
                .map(|name| name.to_string())
                .collect::<Vec<_>>()
        };
        assert_eq!(seats_of(&players, &names(&["Cresta"])), [false, true]);
        assert_eq!(seats_of(&players, &names(&["Will"])), [false, false]);
        assert_eq!(seats_of(&players, &names(&["Will", "Josh"])), [true, false]);
        assert_eq!(
            seats_of(&players, &names(&["Cresta", "Josh"])),
            [true, true]
        );
        assert_eq!(seats_of(&players, &[]), [true, true]);
    }
}
