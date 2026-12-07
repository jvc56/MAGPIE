//! App state (§6.2): signals the components read, and the actions that
//! change them through the engine.
//!
//! Actions spawn their tasks on the root scope (`spawn_forever`): one
//! started from a dialog would otherwise be cancelled when the dialog
//! closes.

use crate::entry::{DraftTile, PendingBlank, TypingCursor};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    join_letters, split_letters, typed_placement_tiles, AnalysisEvent, AnalysisRequest,
    ChallengeRule, Distribution, EndgameLine, EndgameMove, EndgameParams, EngineError, GameAction,
    GameRecord, GenOpts, InferParams, Inference, LexiconInfo, Move, PegParams, Position, SimParams,
};
use magpie_client::{AnalysisHandle, Engine};
use serde::{Deserialize, Serialize};
use std::rc::Rc;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Tab {
    Choices,
    History,
    Settings,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Dialog {
    NewGame,
    OpenGcg,
    ExportGcg,
    About,
    Share,
    /// The letter for a blank being put down.
    BlankPicker,
    /// The lexica, their downloads and disk use (D45, D53).
    Lexicons,
}

/// A ranked candidate: static, with its sim statistics, or the first move
/// of an endgame line.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Choice {
    pub mv: Move,
    /// Its place in the ranking, from 1; `None` for a played move shown
    /// below the ranking it isn't part of (an endgame's best lines).
    pub rank: Option<usize>,
    pub win_pct: Option<f64>,
    pub sim_equity: Option<f64>,
    pub rollouts: u64,
    pub endgame: Option<EndgameChoice>,
    pub peg: Option<PegChoice>,
}

/// What a pre-endgame solve says of a move.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct PegChoice {
    /// Mean spread over the draw orders, when known.
    pub spread: Option<f64>,
    /// Wins, ties and losses over the draw orders, as "5–1–2"; empty when
    /// the move was cut short.
    pub record: String,
    /// The endgame depth it was solved to; 0 for the quick first ranking.
    pub depth: i32,
    /// Cut short once it could not catch the best: its win chance is the
    /// most it could reach.
    pub cut: bool,
}

/// What an endgame line adds to its first move.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct EndgameChoice {
    /// The spread the player to move gains.
    pub value: i32,
    /// The rest of the line, `|` where the exact search ends.
    pub continuation: String,
    /// The whole line, to preview move by move, and how many of its moves
    /// the exact search found.
    #[serde(default)]
    pub line: Vec<EndgameMove>,
    #[serde(default)]
    pub exact: usize,
}

impl EndgameChoice {
    fn from_line(line: &EndgameLine) -> EndgameChoice {
        let mut continuation = String::new();
        for (index, step) in line.moves.iter().enumerate().skip(1) {
            if !continuation.is_empty() {
                continuation.push(' ');
            }
            if index == line.exact && line.exact > 0 {
                continuation.push_str("| ");
            }
            continuation.push_str(&step.mv.text);
            if let (Some(rack), Some(points)) = (&step.opponent_rack, step.rack_points) {
                continuation.push_str(&format!(" ({rack} +{points})"));
            }
        }
        if let Some(first) = line.moves.first() {
            if let (Some(rack), Some(points)) = (&first.opponent_rack, first.rack_points) {
                continuation = format!("out ({rack} +{points}) {continuation}");
            }
        }
        EndgameChoice {
            value: line.value,
            continuation: continuation.trim().to_string(),
            line: line.moves.clone(),
            exact: line.exact,
        }
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub enum AnalysisKind {
    #[default]
    Sim,
    Endgame,
    /// The pre-endgame solver, with 1 to 4 tiles in the bag.
    Peg,
    /// What the player who just moved most likely kept.
    Infer,
}

impl AnalysisKind {
    pub fn name(self) -> &'static str {
        match self {
            AnalysisKind::Sim => "Simulation",
            AnalysisKind::Endgame => "Endgame",
            AnalysisKind::Peg => "Pre-endgame",
            AnalysisKind::Infer => "Inference",
        }
    }
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct SimStatus {
    pub kind: AnalysisKind,
    pub running: bool,
    pub iterations: u64,
    pub seconds: f64,
    /// An endgame's depth searched, and whether it searched to the end.
    pub depth: i32,
    pub searched_out: bool,
    /// A pre-endgame solve's stage, and how many of its plays it solved.
    pub stage: i32,
    pub completed: u32,
    pub total: u32,
    /// Paused in place; the engine keeps its results.
    pub paused: bool,
    /// Whether the engine has said every worker stopped: until then a pause
    /// shows as pausing (a sim's LAMC search or table build runs to its end).
    pub pause_settled: bool,
    /// How the last sim ended, when it has.
    pub ended: Option<String>,
    /// A sim's time limit, which counts its inference, and how long the
    /// inference took (D47).
    pub limit_seconds: u64,
    pub inference_seconds: Option<f64>,
    /// A sim at the first move answered from the opening book (D20).
    pub from_book: bool,
}

/// The colour theme (D39).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Theme {
    #[default]
    Dark,
    Light,
    /// Follows the system's light or dark setting.
    System,
}

impl Theme {
    /// The `data-theme` value assets/main.css keys off.
    pub fn attribute(self) -> &'static str {
        match self {
            Theme::Dark => "dark",
            Theme::Light => "light",
            Theme::System => "system",
        }
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct Settings {
    pub theme: Theme,
    pub lexicon: String,
    pub plies: u32,
    pub num_plays: u32,
    /// 0: until stopped.
    pub sim_seconds: u64,
    /// Whether to pause analysis while the tab is hidden (web, D28); unset
    /// follows the device: on for phones, off for desktop browsers.
    pub pause_when_hidden: Option<bool>,
    /// New games: whether against MAGPIE, who moves first, and the
    /// challenge rule.
    pub against_magpie: bool,
    pub seat: crate::play::Seat,
    pub challenge_rule: ChallengeRule,
    /// MAGPIE's time per move, in seconds; its sims stop at 10 (D16).
    pub computer_seconds: u64,
    /// The pre-endgame solver's time limit; 0 solves completely, which can
    /// take many minutes with more than one tile in the bag.
    pub peg_seconds: u64,
    /// Review (D18): hide the moves after the turn shown, analyze a turn on
    /// going to it, and Analyze game's time per sim.
    pub hide_spoilers: bool,
    pub auto_analyze: crate::review::AutoAnalyze,
    pub review_seconds: u64,
    pub players: [String; 2],
    /// Whether empty premium squares say TW, DW, TL and DL, or show only
    /// their colour.
    pub premium_labels: bool,
    /// Whether the engine loads a lexicon's rack info table (D13, desktop):
    /// faster, for about 1.9 GB of disk and memory.
    pub rack_info_table: bool,
    /// Whether a sim at a game's first move shows the opening book's
    /// results, when the lexicon has a book (D20, desktop).
    #[serde(default)]
    pub opening_book: bool,
    /// Whether the browser builds, keeps and uses word maps (D3, web): off
    /// by default, and turned off after a build that stopped the page.
    #[serde(default)]
    pub web_wordmaps: bool,
    /// Whether the desktop app looks for a newer release at startup (D37).
    pub check_updates: bool,
}

impl Default for Settings {
    fn default() -> Self {
        Settings {
            theme: Theme::Dark,
            lexicon: "CSW24".into(),
            plies: 2,
            num_plays: 15,
            sim_seconds: 0,
            peg_seconds: 60,
            pause_when_hidden: None,
            against_magpie: false,
            seat: crate::play::Seat::First,
            challenge_rule: ChallengeRule::Single,
            computer_seconds: 10,
            hide_spoilers: false,
            auto_analyze: crate::review::AutoAnalyze::Off,
            review_seconds: 10,
            players: ["Player 1".into(), "Player 2".into()],
            premium_labels: true,
            rack_info_table: false,
            opening_book: false,
            web_wordmaps: false,
            check_updates: true,
        }
    }
}

#[derive(Clone, Copy)]
pub struct AppState {
    pub engine: Signal<Option<Engine>>,
    pub engine_error: Signal<Option<String>>,
    pub message: Signal<Option<String>>,
    /// A newer release with this platform's package (D37, desktop).
    pub update: Signal<Option<crate::update::Update>>,
    pub busy: Signal<bool>,
    pub lexica: Signal<Vec<LexiconInfo>>,
    /// The lexicon download running, if any (desktop).
    pub download: Signal<Option<crate::lexicons::Download>>,
    /// The word map build running, if any (desktop).
    pub wordmap_build: Signal<Option<magpie_client::types::WordmapStatus>>,
    pub distribution: Signal<Option<Distribution>>,
    /// The lexicon `distribution` belongs to.
    pub distribution_lexicon: Signal<String>,
    pub record: Signal<Option<GameRecord>>,
    /// The position shown: before event `cursor`.
    pub cursor: Signal<usize>,
    /// The rack of the player on turn at the cursor, as typed or recorded.
    pub rack: Signal<String>,
    pub move_text: Signal<String>,
    pub choices: Signal<Vec<Choice>>,
    /// The game against MAGPIE, if one is on, and whether MAGPIE is
    /// choosing its move.
    pub play: Signal<Option<crate::play::PlaySession>>,
    pub thinking: Signal<bool>,
    /// Whether this looks like a phone (the page says, D28).
    pub phone: Signal<bool>,
    /// Whether the running analysis was paused because the tab was hidden.
    pub paused_for_hidden: Signal<bool>,
    /// The last inference at this turn.
    pub inference: Signal<Option<Inference>>,
    pub selected: Signal<Option<usize>>,
    pub analysis: Signal<Option<Rc<AnalysisHandle>>>,
    /// Where the running analysis's results are kept (review.rs).
    pub analysis_key: Signal<Option<String>>,
    /// The sim a continuation pools its run with (continuation.rs).
    pub sim_base: Signal<Option<crate::continuation::SimBase>>,
    /// The key of the turn whose pre-endgame solve the engine can resume.
    pub peg_resumable: Signal<Option<String>>,
    /// Each turn's analysis, by its key (review.rs).
    pub saved: Signal<std::collections::HashMap<String, crate::review::SavedAnalysis>>,
    /// Analyze game, while it runs.
    pub review: Signal<Option<crate::review::ReviewProgress>>,
    pub sim: Signal<SimStatus>,
    pub settings: Signal<Settings>,
    pub tab: Signal<Tab>,
    pub dialog: Signal<Option<Dialog>>,
    pub shuffle_seed: Signal<u64>,
    pub sim_seed: Signal<u64>,
    /// The move being entered on the board (entry.rs).
    pub draft: Signal<Vec<DraftTile>>,
    /// The rack tile picked up, to go where a square is tapped.
    pub held: Signal<Option<String>>,
    pub typing: Signal<Option<TypingCursor>>,
    pub blank_pending: Signal<Option<PendingBlank>>,
    /// Opening a game: each step's log (diagnostics.rs), and why the last
    /// attempt failed.
    pub gcg_log: Signal<Vec<String>>,
    pub gcg_error: Signal<Option<String>>,
    /// The game before each change made to it, newest last (Undo game
    /// change).
    pub game_undo: Signal<Vec<GameUndo>>,
    /// Games the app showed before (library.rs).
    pub recent: Signal<Vec<crate::library::RecentGame>>,
    /// An endgame line shown on the board through some of its moves: the
    /// line's first move (`ucgi`) and how many moves.
    pub line_preview: Signal<Option<(String, usize)>>,
    /// The position being edited, if any (editor.rs).
    pub editing: Signal<Option<crate::editor::PositionEdit>>,
    /// Who played the tiles of an edited position's start, which its CGP
    /// can't say.
    pub start_owners: Signal<Option<Vec<Vec<i8>>>>,
}

/// A game as it was before a change, and the turn shown.
#[derive(Clone, PartialEq)]
pub struct GameUndo {
    pub record: GameRecord,
    pub cursor: usize,
}

/// The game changes Undo game change can go back through.
const GAME_UNDO_LIMIT: usize = 20;

impl AppState {
    pub fn new() -> AppState {
        AppState {
            engine: Signal::new(None),
            engine_error: Signal::new(None),
            message: Signal::new(None),
            update: Signal::new(None),
            busy: Signal::new(false),
            lexica: Signal::new(Vec::new()),
            download: Signal::new(None),
            wordmap_build: Signal::new(None),
            distribution: Signal::new(None),
            distribution_lexicon: Signal::new(String::new()),
            record: Signal::new(None),
            cursor: Signal::new(0),
            rack: Signal::new(String::new()),
            move_text: Signal::new(String::new()),
            choices: Signal::new(Vec::new()),
            play: Signal::new(None),
            thinking: Signal::new(false),
            phone: Signal::new(false),
            paused_for_hidden: Signal::new(false),
            inference: Signal::new(None),
            selected: Signal::new(None),
            analysis: Signal::new(None),
            analysis_key: Signal::new(None),
            sim_base: Signal::new(None),
            gcg_log: Signal::new(crate::diagnostics::load_gcg_log()),
            gcg_error: Signal::new(None),
            game_undo: Signal::new(Vec::new()),
            recent: Signal::new(crate::library::load_recent()),
            line_preview: Signal::new(None),
            editing: Signal::new(None),
            start_owners: Signal::new(None),
            peg_resumable: Signal::new(None),
            saved: Signal::new(std::collections::HashMap::new()),
            review: Signal::new(None),
            sim: Signal::new(SimStatus::default()),
            settings: Signal::new(crate::persist::load_settings()),
            tab: Signal::new(Tab::Choices),
            dialog: Signal::new(None),
            shuffle_seed: Signal::new(0),
            sim_seed: Signal::new(0),
            draft: Signal::new(Vec::new()),
            held: Signal::new(None),
            typing: Signal::new(None),
            blank_pending: Signal::new(None),
        }
    }

    /// The position at the cursor.
    pub fn position(&self) -> Option<Position> {
        let record = self.record.read();
        record.as_ref()?.position(*self.cursor.read()).ok()
    }

    pub(crate) fn engine(&self) -> Option<Engine> {
        self.engine.read().clone()
    }

    pub(crate) fn report(mut self, error: impl ToString) {
        self.message.set(Some(error.to_string()));
    }

    /// Shows the record at `cursor`, with the rack it records for the
    /// player on turn (in a game against MAGPIE, always the human's), and
    /// clears the choices.
    pub fn go_to(mut self, cursor: usize) {
        self.stop_analysis();
        let count = self
            .record
            .read()
            .as_ref()
            .map_or(0, GameRecord::event_count);
        let cursor = cursor.min(count);
        self.cursor.set(cursor);
        let seat = self.play.read().as_ref().map(|session| session.human);
        let rack = self
            .position()
            .map(|position| position.racks[seat.unwrap_or(position.on_turn)].concat())
            .unwrap_or_default();
        self.rack.set(rack);
        self.choices.set(Vec::new());
        self.inference.set(None);
        self.selected.set(None);
        self.move_text.set(String::new());
        self.clear_draft();
        self.sim.set(SimStatus::default());
        self.restore_saved();
    }

    /// Goes to a turn as the history and the arrows do: shows its kept
    /// analysis, or analyzes it if auto-analyze is on.
    /// Analyze game steps through the turns itself until it is stopped.
    pub fn visit(self, cursor: usize) {
        if self.review.read().is_some() {
            return;
        }
        self.go_to(cursor);
        if self.choices.read().is_empty() {
            self.auto_analyze();
        }
    }

    /// Shows another game (a new one, or one opened): Undo game change
    /// starts afresh.
    pub(crate) fn show_new_record(mut self, record: GameRecord, cursor: usize) {
        self.remember_recent();
        self.game_undo.set(Vec::new());
        self.start_owners.set(None);
        self.editing.set(None);
        self.set_record(record, cursor);
    }

    /// Shows `record` at `cursor`; a change to the game shown keeps what it
    /// replaced first (`remember_game`).
    pub(crate) fn set_record(mut self, record: GameRecord, cursor: usize) {
        // An edited start's owners, which every update from the engine
        // forgets.
        let record = match self.start_owners.read().as_ref() {
            Some(owners) if record.gcg.contains("#cgp ") => {
                crate::editor::with_start_owners(record, owners)
            }
            _ => record,
        };
        let lexicon = record.lexicon.clone();
        let lexicon_changed = *self.distribution_lexicon.read() != lexicon;
        self.record.set(Some(record));
        self.go_to(cursor);
        if lexicon_changed {
            self.distribution_lexicon.set(lexicon.clone());
            self.distribution.set(None);
            self.load_distribution(lexicon);
        }
    }

    fn load_distribution(mut self, lexicon: String) {
        let Some(engine) = self.engine() else { return };
        spawn_forever(async move {
            match engine.distribution(&lexicon).await {
                Ok(distribution) => self.distribution.set(Some(distribution)),
                Err(error) => self.report(error),
            }
        });
    }

    pub fn connect(mut self) {
        self.check_wordmap_build_crash();
        spawn_forever(async move {
            match Engine::connect(self.engine_config()).await {
                Ok(engine) => {
                    self.engine.set(Some(engine.clone()));
                    match engine.lexica().await {
                        Ok(lexica) => {
                            let preferred = self.settings.read().lexicon.clone();
                            if !lexica.iter().any(|lexicon| lexicon.name == preferred) {
                                if let Some(first) = lexica.first() {
                                    self.settings.write().lexicon = first.name.clone();
                                }
                            }
                            let none = lexica.is_empty();
                            self.lexica.set(lexica);
                            if none {
                                self.offer_first_lexicon();
                            } else if !self.open_startup_link() {
                                self.restore_or_new_game();
                            }
                        }
                        Err(error) => self.report(error),
                    }
                    self.check_for_update();
                }
                Err(error) => self.engine_error.set(Some(error.to_string())),
            }
        });
    }

    pub fn new_game(mut self) {
        let Some(engine) = self.engine() else { return };
        let settings = self.settings.read().clone();
        if settings.against_magpie {
            self.start_play();
            return;
        }
        self.play.set(None);
        self.busy.set(true);
        spawn_forever(async move {
            let players = [settings.players[0].as_str(), settings.players[1].as_str()];
            match engine.new_game(&settings.lexicon, players).await {
                Ok(record) => self.show_new_record(record, 0),
                Err(error) => self.report(error),
            }
            self.busy.set(false);
        });
    }

    /// Reopens the autosaved game at the turn it showed, or starts a new
    /// game when there is none or it no longer opens.
    pub(crate) fn restore_or_new_game(mut self) {
        let Some(saved) = crate::persist::load_autosave() else {
            self.new_game();
            return;
        };
        let Some(engine) = self.engine() else { return };
        self.busy.set(true);
        spawn_forever(async move {
            match engine.import_gcg(&saved.gcg, &saved.lexicon, None).await {
                Ok(mut record) => {
                    self.busy.set(false);
                    self.start_owners.set(saved.start_owners);
                    // A game against MAGPIE goes on from both racks.
                    if let (Some(session), Some(cgp)) = (saved.play, saved.last_cgp) {
                        if let Some(last) = record.positions.last_mut() {
                            last.cgp = cgp;
                        }
                        self.play.set(Some(session));
                        self.set_record(record, saved.cursor);
                        self.after_live_turn();
                        return;
                    }
                    self.set_record(record, saved.cursor);
                }
                Err(_) => {
                    self.busy.set(false);
                    self.new_game();
                }
            }
        });
    }

    /// Opens a game from its GCG text, from `source` (a file's name, or
    /// pasted), logging each step (diagnostics.rs).
    pub fn open_gcg(mut self, text: String, source: String) {
        // A pasted CGP opens as a game that starts there.
        let text = if crate::editor::looks_like_cgp(&text) {
            let lexicon = GameRecord::cgp_lexicon(&text)
                .unwrap_or_else(|| self.settings.read().lexicon.clone());
            let players = self.settings.read().players.clone();
            GameRecord::gcg_from_position(
                &text,
                &lexicon,
                [players[0].as_str(), players[1].as_str()],
            )
        } else {
            text
        };
        let Some(engine) = self.engine() else {
            self.log_gcg("load.no-engine", serde_json::Value::Null);
            self.gcg_error.set(Some(
                "The engine isn't ready yet. Try again in a moment.".into(),
            ));
            return;
        };
        let fallback = self.settings.read().lexicon.clone();
        self.gcg_error.set(None);
        self.busy.set(true);
        let started = crate::platform::now_ms();
        self.log_gcg(
            "load.start",
            serde_json::json!({
                "source": source,
                "bytes": text.len(),
                "lines": text.lines().count(),
            }),
        );
        let elapsed = move || (crate::platform::now_ms() - started).round();
        spawn_forever(async move {
            let header = engine.gcg_header(&text, &fallback).await;
            let stage = match &header {
                Ok(header) => {
                    self.log_gcg(
                        "load.header",
                        serde_json::json!({
                            "lexicon": header.lexicon,
                            "fromHeader": header.lexicon_from_header,
                            "elapsedMs": elapsed(),
                        }),
                    );
                    "engine.import"
                }
                Err(_) => "load.header",
            };
            let result = match header {
                Ok(_) => engine.import_gcg(&text, &fallback, None).await,
                Err(error) => Err(error),
            };
            match result {
                Ok(record) => {
                    self.log_gcg(
                        "load.complete",
                        serde_json::json!({
                            "events": record.event_count(),
                            "lexicon": record.lexicon,
                            "elapsedMs": elapsed(),
                        }),
                    );
                    self.play.set(None);
                    let end = record.event_count();
                    self.show_new_record(record, end);
                    self.dialog.set(None);
                }
                Err(error) => {
                    self.log_gcg(
                        "load.failed",
                        serde_json::json!({
                            "stage": stage,
                            "message": error.to_string(),
                            "elapsedMs": elapsed(),
                        }),
                    );
                    self.gcg_error.set(Some(error.to_string()));
                }
            }
            self.busy.set(false);
        });
    }

    pub fn generate(mut self) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        self.stop_analysis();
        let at = *self.cursor.read();
        let rack = self.rack.read().clone();
        let shown = self.settings.read().num_plays.max(15) as usize;
        // In review, rank the played move however far down it is.
        let played = self.played();
        let count = if played.is_some() { 500 } else { shown as u32 };
        let key = self.analysis_key(crate::review::GENERATE_SLOT);
        self.busy.set(true);
        spawn_forever(async move {
            let opts = GenOpts {
                rack: (!rack.is_empty()).then_some(rack),
                count,
            };
            match engine.generate(&record, at, &opts).await {
                Ok(moves) => {
                    let mut choices: Vec<Choice> = moves
                        .into_iter()
                        .enumerate()
                        .map(|(index, mv)| Choice {
                            mv,
                            rank: Some(index + 1),
                            win_pct: None,
                            sim_equity: None,
                            rollouts: 0,
                            endgame: None,
                            peg: None,
                        })
                        .collect();
                    let played_row = played.and_then(|played| {
                        choices
                            .iter()
                            .skip(shown)
                            .find(|choice| choice.mv.key() == played.key)
                            .cloned()
                    });
                    choices.truncate(shown);
                    choices.extend(played_row);
                    self.choices.set(choices);
                    self.selected.set(None);
                    self.tab.set(Tab::Choices);
                    if let Some(key) = key {
                        self.save_analysis(key);
                    }
                }
                Err(error) => self.report(error),
            }
            self.busy.set(false);
        });
    }

    pub fn simulate(self) {
        let rack = self.rack.read().clone();
        let settings = self.settings.read().clone();
        let params = SimParams {
            plies: settings.plies,
            iterations: 0,
            seconds: settings.sim_seconds,
            num_plays: settings.num_plays,
            seed: next_seed(self.sim_seed),
            rack: (!rack.is_empty()).then_some(rack),
            played: self.played().map(|played| played.text),
            time_limit_includes_inference: true,
            ..SimParams::default()
        };
        self.run_analysis(AnalysisKind::Sim, AnalysisRequest::Sim(params));
    }

    /// Whether the bag is empty at the cursor, with the rack known: an
    /// endgame, which is solved rather than simulated.
    pub fn bag_is_empty(&self) -> bool {
        self.bag_size() == Some(0)
    }

    /// Whether 1 to 4 tiles are in the bag at the cursor, with the rack
    /// known: a pre-endgame, which can be solved.
    pub fn in_pre_endgame(&self) -> bool {
        self.bag_size().is_some_and(|size| (1..=4).contains(&size))
    }

    /// The tiles in the bag at the cursor, when the rack is known: what is
    /// unseen less the opponent's rack.
    pub fn bag_size(&self) -> Option<u32> {
        let rack = split_letters(&self.rack.read());
        if rack.is_empty() {
            return None;
        }
        let position = self.position()?;
        let distribution = self.distribution.read().clone()?;
        let unseen: u32 = distribution
            .unseen(&position, &rack)
            .iter()
            .map(|(_, count)| count)
            .sum();
        Some(unseen.saturating_sub(7))
    }

    /// Infers what the player who made the last play kept.
    pub fn infer(mut self) {
        self.inference.set(None);
        self.run_analysis(AnalysisKind::Infer, AnalysisRequest::Infer(InferParams {}));
    }

    /// Solves the pre-endgame at the cursor, within the time limit setting.
    pub fn solve_pre_endgame(self) {
        let rack = self.rack.read().clone();
        let params = PegParams {
            seconds: self.settings.read().peg_seconds,
            rack: (!rack.is_empty()).then_some(rack),
            played: self.played().map(|played| played.text),
            ..PegParams::default()
        };
        self.run_analysis(AnalysisKind::Peg, AnalysisRequest::Peg(params));
    }

    /// Whether the pre-endgame solve shown stopped short and the engine
    /// still holds its checkpoint.
    pub fn can_resume_peg(&self) -> bool {
        let sim = self.sim.read();
        if sim.kind != AnalysisKind::Peg || sim.running || sim.searched_out || sim.ended.is_none() {
            return false;
        }
        drop(sim);
        let slot = crate::review::slot(AnalysisKind::Peg, &self.settings.read());
        let key = self.analysis_key(&slot);
        key.is_some() && *self.peg_resumable.read() == key
    }

    /// Carries the last pre-endgame solve on from where it stopped, for
    /// another time limit.
    pub fn resume_pre_endgame(self) {
        let rack = self.rack.read().clone();
        let params = PegParams {
            seconds: self.settings.read().peg_seconds,
            rack: (!rack.is_empty()).then_some(rack),
            played: self.played().map(|played| played.text),
            resume: true,
            ..PegParams::default()
        };
        self.run_analysis(AnalysisKind::Peg, AnalysisRequest::Peg(params));
    }

    /// Solves the endgame at the cursor, to the end unless stopped.
    pub fn solve_endgame(self) {
        let rack = self.rack.read().clone();
        let params = EndgameParams {
            rack: (!rack.is_empty()).then_some(rack),
            played: self.played().map(|played| played.text),
            ..EndgameParams::default()
        };
        self.run_analysis(AnalysisKind::Endgame, AnalysisRequest::Endgame(params));
    }

    fn run_analysis(self, kind: AnalysisKind, request: AnalysisRequest) {
        if let Some(handle) = self.start_analysis(kind, request) {
            spawn_forever(async move {
                self.follow_analysis(handle).await;
            });
        }
    }

    /// Starts an analysis of the turn shown, which owns the panel until it
    /// ends or another starts; `follow_analysis` shows its events.
    pub(crate) fn start_analysis(
        mut self,
        kind: AnalysisKind,
        request: AnalysisRequest,
    ) -> Option<Rc<AnalysisHandle>> {
        let engine = self.engine()?;
        let record = self.record.read().clone()?;
        self.stop_analysis();
        let at = *self.cursor.read();
        let handle = Rc::new(engine.analyze(&record, at, &request));
        // A solve that keeps no draw outcomes keeps no checkpoint either.
        let peg_checkpoint = match &request {
            AnalysisRequest::Peg(params) => Some(params.outcomes != Some(false)),
            _ => None,
        };
        self.analysis.set(Some(Rc::clone(&handle)));
        self.sim_base.set(None);
        let key = (kind != AnalysisKind::Infer)
            .then(|| self.analysis_key(&crate::review::slot(kind, &self.settings.read())))
            .flatten();
        match peg_checkpoint {
            Some(true) => self.peg_resumable.set(key.clone()),
            Some(false) => self.peg_resumable.set(None),
            None => {}
        }
        self.analysis_key.set(key);
        let limit_seconds = match &request {
            AnalysisRequest::Sim(params) if params.time_limit_includes_inference => params.seconds,
            _ => 0,
        };
        self.sim.set(SimStatus {
            kind,
            running: true,
            limit_seconds,
            ..SimStatus::default()
        });
        self.tab.set(Tab::Choices);
        Some(handle)
    }

    /// Shows an analysis's events until it ends, and keeps its results for
    /// the turn. True when it finished or was stopped with results.
    pub(crate) async fn follow_analysis(mut self, handle: Rc<AnalysisHandle>) -> bool {
        let events = handle.events();
        while let Ok(event) = events.recv().await {
            // A newer analysis owns the panel now.
            let current = self
                .analysis
                .read()
                .as_ref()
                .is_some_and(|running| Rc::ptr_eq(running, &handle));
            if !current {
                return false;
            }
            let finished = event.is_final();
            let with_results = matches!(
                event,
                AnalysisEvent::Finished(_) | AnalysisEvent::Stopped(Some(_))
            );
            self.show_analysis_event(event);
            if finished {
                self.analysis.set(None);
                if let (true, Some(key)) = (with_results, self.analysis_key.take()) {
                    self.save_analysis(key);
                }
                return with_results;
            }
        }
        false
    }

    fn show_analysis_event(mut self, event: AnalysisEvent) {
        let snapshot = match &event {
            AnalysisEvent::Snapshot(snapshot) => Some(snapshot.clone()),
            AnalysisEvent::Finished(result) => Some(result.snapshot.clone()),
            AnalysisEvent::Stopped(Some(result)) => Some(result.snapshot.clone()),
            _ => None,
        };
        if matches!(event, AnalysisEvent::Paused) && self.sim.read().paused {
            self.sim.write().pause_settled = true;
        }
        let inferring = self.sim.read().kind == AnalysisKind::Infer;
        if let (true, Some(snapshot)) = (inferring, &snapshot) {
            // An inference leaves the choices as they are.
            if let Some(inference) = &snapshot.inference {
                self.inference.set(Some(inference.clone()));
            }
            self.sim.write().seconds = snapshot.seconds;
        }
        if let (false, Some(snapshot)) = (inferring, snapshot) {
            let selected_move = self.selected.read().and_then(|index| {
                self.choices
                    .read()
                    .get(index)
                    .map(|choice| choice.mv.ucgi.clone())
            });
            let mut choices: Vec<Choice> = snapshot
                .plays
                .into_iter()
                .enumerate()
                .map(|(index, play)| Choice {
                    mv: play.mv,
                    rank: Some(index + 1),
                    win_pct: Some(play.win_pct),
                    sim_equity: Some(play.sim_equity),
                    rollouts: play.rollouts,
                    endgame: None,
                    peg: None,
                })
                .collect();
            if let Some(peg) = &snapshot.peg {
                choices.extend(peg.plays.iter().enumerate().map(|(index, play)| Choice {
                    mv: play.mv.clone(),
                    rank: Some(index + 1),
                    win_pct: play.win_pct,
                    sim_equity: None,
                    rollouts: 0,
                    endgame: None,
                    peg: Some(PegChoice {
                        spread: play.spread,
                        record: match (play.wins, play.ties, play.losses) {
                            (Some(wins), Some(ties), Some(losses)) => {
                                format!("{wins}–{ties}–{losses}")
                            }
                            _ => String::new(),
                        },
                        depth: play.depth,
                        cut: play.cut,
                    }),
                }));
                let mut sim = self.sim.write();
                sim.depth = peg.depth;
                sim.stage = peg.stage;
                sim.completed = peg.completed;
                sim.total = peg.total;
                sim.searched_out = peg.done;
            }
            if let Some(endgame) = &snapshot.endgame {
                choices.extend(
                    endgame
                        .lines
                        .iter()
                        .enumerate()
                        .filter_map(|(index, line)| {
                            Some(Choice {
                                mv: line.moves.first()?.mv.clone(),
                                rank: Some(index + 1),
                                win_pct: None,
                                sim_equity: None,
                                rollouts: 0,
                                endgame: Some(EndgameChoice::from_line(line)),
                                peg: None,
                            })
                        }),
                );
                // The played move, below the best lines when it isn't one.
                if let Some(line) = &endgame.played {
                    if let Some(first) = line.moves.first() {
                        let key = first.mv.key();
                        if !choices.iter().any(|choice| choice.mv.key() == key) {
                            choices.push(Choice {
                                mv: first.mv.clone(),
                                rank: None,
                                win_pct: None,
                                sim_equity: None,
                                rollouts: 0,
                                endgame: Some(EndgameChoice::from_line(line)),
                                peg: None,
                            });
                        }
                    }
                }
                let mut sim = self.sim.write();
                sim.depth = endgame.depth;
                sim.searched_out = endgame.status == "finished";
            }
            // A continuation shows its run pooled with the sim it continues.
            let base = self.sim_base.read().clone();
            let (choices, iterations, seconds) = match base {
                Some(base) if self.sim.read().kind == AnalysisKind::Sim => (
                    crate::continuation::pool(&base.choices, choices),
                    base.iterations + snapshot.iterations,
                    base.seconds + snapshot.seconds,
                ),
                _ => (choices, snapshot.iterations, snapshot.seconds),
            };
            let selected = selected_move
                .and_then(|ucgi| choices.iter().position(|choice| choice.mv.ucgi == ucgi));
            self.choices.set(choices);
            self.selected.set(selected);
            let mut sim = self.sim.write();
            sim.iterations = iterations;
            sim.seconds = seconds;
            if snapshot.inference_seconds.is_some() {
                sim.inference_seconds = snapshot.inference_seconds;
            }
            sim.from_book = snapshot.from_book;
        }
        let name = self.sim.read().kind.name();
        let ended = match event {
            AnalysisEvent::Finished(_) => Some(format!("{name} finished")),
            AnalysisEvent::Stopped(Some(_)) => Some(format!("{name} stopped")),
            AnalysisEvent::Stopped(None) => Some(format!("{name} stopped before it had results")),
            AnalysisEvent::Failed(error) => {
                if *error == EngineError::Disconnected.to_string() {
                    // The engine restarts with the next request, and the
                    // game is in the record, so nothing is lost but this
                    // analysis.
                    self.report("The engine stopped. It restarts when you next use it; your game is intact.");
                } else {
                    self.report(error);
                }
                Some(format!("{name} failed"))
            }
            _ => None,
        };
        if let Some(ended) = ended {
            let mut sim = self.sim.write();
            sim.running = false;
            sim.ended = Some(ended);
        }
    }

    /// Whether a hidden tab pauses analysis: the setting, or by default on
    /// phones only (D28).
    pub fn pause_when_hidden(&self) -> bool {
        self.settings
            .read()
            .pause_when_hidden
            .unwrap_or(*self.phone.read())
    }

    /// Pauses a running analysis as the tab hides, to resume it on return.
    pub fn pause_for_hidden_tab(mut self) {
        let sim = self.sim.read().clone();
        if sim.running && !sim.paused {
            self.toggle_pause();
            self.paused_for_hidden.set(true);
        }
    }

    /// Resumes what a hidden tab paused.
    pub fn resume_after_hidden_tab(mut self) {
        if *self.paused_for_hidden.read() {
            self.paused_for_hidden.set(false);
            if self.sim.read().running && self.sim.read().paused {
                self.toggle_pause();
            }
        }
    }

    /// Pauses the running analysis in place, or resumes it.
    pub fn toggle_pause(mut self) {
        let paused = !self.sim.read().paused;
        if let Some(handle) = self.analysis.read().as_ref() {
            handle.set_paused(paused);
        } else {
            return;
        }
        let mut sim = self.sim.write();
        sim.paused = paused;
        sim.pause_settled = false;
    }

    pub fn stop_analysis(mut self) {
        if let Some(handle) = self.analysis.read().as_ref() {
            handle.stop();
        }
        if self.analysis.read().is_some() {
            self.analysis.set(None);
            {
                let mut sim = self.sim.write();
                sim.running = false;
                sim.ended = Some(format!("{} stopped", sim.kind.name()));
            }
            // What it found so far is kept for the turn.
            if let Some(key) = self.analysis_key.take() {
                self.save_analysis(key);
            }
        }
    }

    /// Commits the typed move, or else the selected choice.
    pub fn commit(mut self) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let typed = self.move_text.read().trim().to_string();
        let mv = if typed.is_empty() {
            match self.selected_choice() {
                Some(choice) => choice.mv.ucgi,
                None => {
                    self.report("Type a move, or pick one of the choices.");
                    return;
                }
            }
        } else {
            normalize_typed_move(&typed)
        };
        if self.play.read().is_some() {
            self.play_human_move(mv);
            return;
        }
        self.stop_analysis();
        let at = *self.cursor.read();
        let mut rack = self.rack.read().clone();
        // With the rack unknown, a typed placement records the tiles it puts
        // down as the rack, which the engine needs to hold them.
        if rack.is_empty() {
            if let Some(tiles) = self
                .position()
                .and_then(|position| typed_placement_tiles(&position, &mv))
            {
                rack = join_letters(&tiles);
            }
        }
        self.busy.set(true);
        spawn_forever(async move {
            let before = GameUndo {
                record: record.clone(),
                cursor: at,
            };
            let action = GameAction::Commit {
                at,
                rack,
                mv,
                note: String::new(),
            };
            match engine.apply(&record, &action).await {
                Ok(update) => {
                    if !update.warning.trim().is_empty() {
                        self.report(update.warning.trim());
                    } else if at < before.record.event_count() {
                        self.report(
                            "The moves after this one were replaced. Undo game change brings them back.",
                        );
                    }
                    self.remember_game(before);
                    let end = update.record.event_count();
                    self.set_record(update.record, end);
                }
                Err(error) => self.report(error),
            }
            self.busy.set(false);
        });
    }

    pub fn challenge(self) {
        if self.play.read().is_some() {
            self.challenge_live();
            return;
        }
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let at = *self.cursor.read();
        spawn_forever(async move {
            let before = GameUndo {
                record: record.clone(),
                cursor: at,
            };
            match engine.apply(&record, &GameAction::Challenge { at }).await {
                Ok(update) => {
                    self.remember_game(before);
                    let end = update.record.event_count();
                    self.set_record(update.record, end);
                }
                Err(error) => self.report(error),
            }
        });
    }

    /// Saves the note on the event that led to the cursor's position.
    pub fn save_note(mut self, note: String) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let at = *self.cursor.read();
        if at == 0 {
            self.report("Select an event before adding a note.");
            return;
        }
        spawn_forever(async move {
            match engine.apply(&record, &GameAction::Note { at, note }).await {
                Ok(update) => {
                    // Keep the same position in view.
                    self.record.set(Some(update.record));
                }
                Err(error) => self.report(error),
            }
        });
    }

    /// Keeps the game as it was before a change, for Undo game change.
    pub(crate) fn remember_game(mut self, before: GameUndo) {
        let mut undo = self.game_undo.write();
        undo.push(before);
        let excess = undo.len().saturating_sub(GAME_UNDO_LIMIT);
        undo.drain(..excess);
    }

    /// Whether Undo game change has something to restore. A game against
    /// MAGPIE can't go back: MAGPIE's racks would be known.
    pub fn can_undo_game_change(&self) -> bool {
        !self.game_undo.read().is_empty() && self.play.read().is_none()
    }

    /// Restores the game before its last change, at the turn shown then.
    pub fn undo_game_change(mut self) {
        if !self.can_undo_game_change() || *self.busy.read() {
            return;
        }
        let Some(previous) = self.game_undo.write().pop() else {
            return;
        };
        self.set_record(previous.record, previous.cursor);
        self.report("Game change undone.");
    }

    pub fn selected_choice(&self) -> Option<Choice> {
        let index = (*self.selected.read())?;
        self.choices.read().get(index).cloned()
    }

    /// The rack's letters in their shuffled order.
    pub fn rack_letters(&self) -> Vec<String> {
        let mut letters = split_letters(&self.rack.read());
        let seed = *self.shuffle_seed.read();
        if seed != 0 {
            let mut state = seed;
            for index in (1..letters.len()).rev() {
                state ^= state << 13;
                state ^= state >> 7;
                state ^= state << 17;
                letters.swap(index, (state % (index as u64 + 1)) as usize);
            }
        }
        letters
    }
}

/// A typed move as the engine reads it: "exch ABC" or "exchange ABC" is
/// "ex ABC".
pub fn normalize_typed_move(typed: &str) -> String {
    let mut words = typed.split_whitespace();
    match (words.next(), words.next(), words.next()) {
        (Some(first), Some(tiles), None)
            if ["ex", "exch", "exchange"].contains(&first.to_lowercase().as_str()) =>
        {
            format!("ex {tiles}")
        }
        _ => typed.to_string(),
    }
}

/// A fresh, nonzero value from a counter (no clock on the web's wasm32).
pub fn next_seed(mut counter: Signal<u64>) -> u64 {
    let next = counter
        .read()
        .wrapping_mul(6364136223846793005)
        .wrapping_add(1442695040888963407)
        | 1;
    counter.set(next);
    next
}
