//! Annotation mode (desktop): while it is on, each time the game changes,
//! as it is entered for a broadcast, writes the files WatchGCG
//! writes (platform/annotate.rs), byte for byte, so OBS scenes made for
//! WatchGCG keep working, and a picture of the board. The game is the one
//! in the app as each move is committed, or as it was last saved. Every
//! few seconds it writes what the app's engine is working on, its sim,
//! pre-endgame or endgame, to the analysis file, and a picture of the
//! Engine tab shown's results to the results image.

use crate::appearance::BoardLook;
use crate::components::peg_outcomes::{group_outcomes, line_moves, sort_outcomes, GroupedOutcome};
use crate::output_format::{render, render_cell, AnalysisOutput, OutputFile};
use crate::platform::annotate;
use crate::platform::{BoardPicture, ResultsDetail, ResultsPicture, ResultsRow};
use crate::state::{AnalysisKind, AnnotationSettings, AppState, Choice, PlyInfo, SimStatus, Theme};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::GameRecord;

/// How often the game is checked for changes, in milliseconds.
const WATCH_MS: u64 = 500;
/// How many of the engine's plays the analysis file lists.
const ANALYSIS_ROWS: usize = 10;
/// The most plays the results image lists, and the most draws of the
/// pre-endgame's best play it shows.
const MOST_RESULTS_PLAYS: u32 = 20;
const RESULTS_DRAWS: usize = 6;

/// Where annotation mode stands.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct AnnotationStatus {
    pub watching: bool,
    /// Bumped each time the watch starts or stops, so an old watch's loop
    /// knows to end.
    pub generation: u64,
    /// What the last update did, or why it failed.
    pub message: String,
    pub failed: bool,
}

/// What the files were last written for: the game, the settings, the
/// picture of the board, the coordinates' notation, and the language.
type Written = (
    String,
    AnnotationSettings,
    Option<BoardPicture>,
    crate::notation::Notation,
    crate::i18n::Language,
);

impl AppState {
    /// Starts annotation mode: the game is written at once, then whenever
    /// it changes, and the engine's analysis every `analysis_seconds`.
    pub fn start_annotation(mut self) {
        let generation = {
            let mut status = self.annotation.write();
            status.watching = true;
            status.generation += 1;
            status.failed = false;
            status.message = tr!("On: writing the game as it changes.").into();
            status.generation
        };
        spawn_forever(async move {
            let mut last_written: Option<Written> = None;
            let mut last_analysis: Option<(String, String)> = None;
            let mut last_results: Option<(String, u32, Option<ResultsPicture>)> = None;
            let mut next_analysis = 0.0;
            let mut publishing = PublishState::default();
            loop {
                {
                    let status = self.annotation.peek();
                    if !status.watching || status.generation != generation {
                        break;
                    }
                }
                let settings = self.settings.peek().annotation.clone();
                let published = self.published(&settings, &mut publishing);
                if let Some(record) = published {
                    let notation = self.notation_for(&record.lexicon);
                    // As it is before anything is drawn: if it changes
                    // meanwhile, the next time round writes them again.
                    let language = crate::i18n::language();
                    let picture = self.board_picture(&settings, &record, notation).await;
                    let key = (
                        record.gcg.clone(),
                        settings.clone(),
                        picture,
                        notation,
                        language,
                    );
                    // A write that failed is tried again the next time round.
                    if last_written.as_ref() != Some(&key)
                        && self.annotation_update(&settings, &key.0, key.2.as_ref(), notation)
                    {
                        last_written = Some(key);
                    }
                }
                let now = crate::platform::now_ms();
                if now >= next_analysis {
                    next_analysis = now + settings.analysis_seconds.max(1) as f64 * 1000.0;
                    let text = render(
                        OutputFile::Analysis.format(&settings),
                        &[("analysis", self.engine_analysis_text())],
                    );
                    let key = (settings.analysis.clone(), text);
                    if last_analysis.as_ref() != Some(&key) {
                        match annotate::write_output(&settings, &key.0, &key.1) {
                            Ok(()) => last_analysis = Some(key),
                            Err(error) => {
                                let mut status = self.annotation.write();
                                status.failed = true;
                                status.message = error;
                            }
                        }
                    }
                    if !settings.results_image.trim().is_empty() {
                        let picture = self.engine_results_picture(&settings).await;
                        let key = (
                            settings.results_image.clone(),
                            settings.results_width,
                            picture,
                        );
                        if last_results.as_ref() != Some(&key) {
                            match annotate::write_results(&settings, key.2.as_ref()) {
                                Ok(()) => last_results = Some(key),
                                Err(error) => {
                                    let mut status = self.annotation.write();
                                    status.failed = true;
                                    status.message = error;
                                }
                            }
                        }
                    }
                }
                crate::platform::sleep_ms(WATCH_MS).await;
            }
        });
    }

    /// Starts or stops annotation mode as its switch says (Settings ▸
    /// Annotation mode): on only with an output folder named.
    pub fn sync_annotation(self) {
        let on = {
            let settings = self.settings.read();
            settings.annotation.on && !settings.annotation.folder.trim().is_empty()
        };
        let watching = self.annotation.peek().watching;
        if on && !watching {
            self.start_annotation();
        } else if !on && watching {
            self.stop_annotation();
        }
    }

    pub fn stop_annotation(mut self) {
        let mut status = self.annotation.write();
        status.watching = false;
        status.generation += 1;
        status.message = tr!("Off.").into();
        status.failed = false;
    }

    /// The `#rack` line of the rack set for the turn to play, to go after
    /// `record`'s GCG when `record` ends at that turn: none while the rack
    /// is being typed, at a turn before the game's last, once the game is
    /// over, or when the GCG has a rack line of its own.
    fn rack_line(&self, record: &GameRecord) -> Option<String> {
        if *self.rack_typing.peek() {
            return None;
        }
        let rack = self.rack.peek().clone();
        if rack.is_empty() {
            return None;
        }
        let current = self.record.peek();
        let current = current.as_ref()?;
        let at = *self.cursor.peek();
        let shown = current.positions.get(at)?;
        if at + 1 != current.positions.len() || current.ended || record.ended {
            return None;
        }
        if record.positions.last()?.cgp != shown.cgp
            || record.gcg.lines().any(|line| line.starts_with("#rack"))
        {
            return None;
        }
        Some(format!("#rack{} {rack}", shown.on_turn + 1))
    }

    /// The game the outputs show: as of the last of the events whose
    /// switches are on, a commit (the game in the app), a save (the game
    /// as saved) or a rack set for the turn to play (the game in the app
    /// with it); with the rack set after it whenever it ends at that turn.
    /// `None` until one has happened, or with every switch off.
    fn published(
        &self,
        settings: &AnnotationSettings,
        state: &mut PublishState,
    ) -> Option<GameRecord> {
        let current = self.record.peek().clone();
        let saved = self.saved_game.peek().clone();
        let rack_line = current.as_ref().and_then(|record| self.rack_line(record));
        let current_gcg = current.as_ref().map(|record| record.gcg.clone());
        let saved_gcg = saved.as_ref().map(|record| record.gcg.clone());
        // At the start, what each shows now: the game in the app over the
        // saved one, as it is the newer.
        let started = state.started;
        state.started = true;
        if settings.publish_save && (!started || state.saved != saved_gcg) {
            if let Some(saved) = saved {
                state.game = Some(saved);
            }
        }
        if settings.publish_commit && (!started || state.record != current_gcg) {
            if let Some(current) = current.clone() {
                state.game = Some(current);
            }
        }
        if settings.publish_rack && state.rack != rack_line {
            if let (Some(current), Some(line)) = (current, rack_line.as_ref()) {
                state.game = Some(with_rack(current, line));
            }
        }
        state.record = current_gcg;
        state.saved = saved_gcg;
        state.rack = rack_line;
        // Every switch off publishes nothing.
        if !(settings.publish_commit || settings.publish_save || settings.publish_rack) {
            state.game = None;
        }
        let game = state.game.clone()?;
        Some(match self.rack_line(&game) {
            Some(line) => with_rack(game, &line),
            None => game,
        })
    }

    /// The picture of the board after the game's last move, in the
    /// image's look or the app's, its rows lettered in French coordinates;
    /// `None` without a file for it.
    async fn board_picture(
        &self,
        settings: &AnnotationSettings,
        record: &GameRecord,
        notation: crate::notation::Notation,
    ) -> Option<BoardPicture> {
        if settings.image.trim().is_empty() {
            return None;
        }
        let end = record.positions.len().checked_sub(1)?;
        let position = record.position(end).ok()?;
        let previous = end.checked_sub(1).and_then(|at| record.position(at).ok());
        let mut look = if settings.image_own_look {
            settings.image_look.clone()
        } else {
            let app = self.settings.peek().clone();
            BoardLook::of(&app, self.app_light().await)
        };
        look.letter_rows = notation.letter_rows(look.letter_rows);
        Some(BoardPicture {
            last: crate::components::board::last_move_squares(previous.as_ref(), &position),
            position,
            layout: record.board(),
            distribution: self.distribution.peek().clone(),
            look,
        })
    }

    /// Writes the outputs for the game as it is now.
    fn annotation_update(
        mut self,
        settings: &AnnotationSettings,
        gcg: &str,
        picture: Option<&BoardPicture>,
        notation: crate::notation::Notation,
    ) -> bool {
        // The last play's definition, from the game's lexicon's.
        let definitions = crate::definitions::definitions(&self.game_lexicon())
            .map(annotate::Definitions::of)
            .unwrap_or_default();
        let result = annotate::annotate(settings, gcg, &definitions, picture, notation);
        let mut status = self.annotation.write();
        let written = result.is_ok();
        match result {
            Ok(annotated) => {
                status.failed = false;
                // i18n: {time} is a time of day, such as 14:05:09.
                status.message = trn!(
                    "Wrote {n} file at {time}.",
                    "Wrote {n} files at {time}.",
                    annotated.written,
                    time = clock_time(crate::platform::now_ms())
                );
            }
            Err(error) => {
                status.failed = true;
                status.message = error;
            }
        }
        written
    }

    /// Whether the app shows its light theme.
    async fn app_light(&self) -> bool {
        let theme = self.settings.peek().theme;
        match theme {
            Theme::Light => true,
            Theme::Dark => false,
            Theme::System => prefers_light().await,
        }
    }

    /// The results image's picture of the Engine tab shown (Moves,
    /// Threats, Sim or Solve), in the board image's theme; `None` with
    /// nothing to show, or with the scores edited, whose results aren't
    /// the game's.
    async fn engine_results_picture(
        &self,
        settings: &AnnotationSettings,
    ) -> Option<ResultsPicture> {
        if self.edited_scores().is_some() {
            return None;
        }
        let tab = *self.analysis_tab.peek();
        let running = *self.running_tab.peek() == Some(tab);
        let choices = self.choices.peek().clone();
        let status = self.sim.peek().clone();
        // The pre-endgame's best play's draws, with its lines.
        let draws = if tab == EngineTab::Solve
            && status.kind == AnalysisKind::Peg
            && settings.results_lines
        {
            match (
                choices.iter().find(|choice| choice.rank == Some(1)),
                self.engine.peek().clone(),
            ) {
                // The engine's draws are its last solve's: the one shown's
                // only while no other came after it.
                (Some(best), Some(engine)) if self.engine_holds_peg_shown() => engine
                    .peg_outcomes(&best.mv.text)
                    .await
                    .ok()
                    .flatten()
                    .map(|outcomes| {
                        let exact = best.peg.as_ref().is_some_and(|peg| peg.spread.is_some());
                        let mut grouped = group_outcomes(&outcomes, exact);
                        sort_outcomes(&mut grouped);
                        grouped
                    }),
                _ => None,
            }
        } else {
            None
        };
        let light = if settings.image_own_look {
            settings.image_look.light
        } else {
            self.app_light().await
        };
        results_picture(
            tab,
            &choices,
            &status,
            running,
            settings,
            draws.as_deref(),
            light,
            self.notation(),
        )
    }

    /// What the engine is working on, as the analysis file shows it: the
    /// sim, pre-endgame or endgame running, else the one shown; empty with
    /// neither.
    fn engine_analysis_text(&self) -> String {
        // Results for edited scores aren't the game's (score_edit.rs).
        if self.edited_scores().is_some() {
            return String::new();
        }
        let shown = *self.analysis_tab.peek();
        let running = *self.running_tab.peek();
        let Some(tab) = [running, Some(shown)]
            .into_iter()
            .flatten()
            .find(|tab| matches!(tab, EngineTab::Sim | EngineTab::Solve))
        else {
            return String::new();
        };
        let (choices, status) = if tab == shown {
            (self.choices.peek().clone(), self.sim.peek().clone())
        } else {
            match self.stored_tabs.peek().get(&tab) {
                Some(results) => (results.choices.clone(), results.sim.clone()),
                None => return String::new(),
            }
        };
        let settings = self.settings.peek().annotation.clone();
        analysis_text(
            &choices,
            &status,
            running == Some(tab),
            &settings,
            self.notation(),
        )
    }
}

/// The engine's results as text: a heading, then the best plays, one to a
/// line, with what the analysis says of each; an endgame's best line under
/// them. Each part is written in its format (Settings ▸ Annotation mode ▸
/// Analysis, output_format.rs): a column with an empty format is left out,
/// and so is a play's cell naming a value it hasn't got. Moves are written
/// in `notation`.
pub fn analysis_text(
    choices: &[Choice],
    status: &SimStatus,
    running: bool,
    settings: &AnnotationSettings,
    notation: crate::notation::Notation,
) -> String {
    let ranked: Vec<&Choice> = choices
        .iter()
        .filter(|choice| choice.rank.is_some())
        .take(ANALYSIS_ROWS)
        .collect();
    if ranked.is_empty() {
        return String::new();
    }
    let output = match status.kind {
        AnalysisKind::Endgame => AnalysisOutput::Endgame,
        AnalysisKind::Peg => AnalysisOutput::Peg,
        AnalysisKind::Sim | AnalysisKind::Infer => AnalysisOutput::Sim,
    };
    let format = |key: &str| {
        output
            .columns()
            .iter()
            .find(|column| column.key == key)
            .map_or("", |column| output.format(settings, column))
    };
    // i18n: written after the analysis file's heading once the sim, pre-endgame or endgame ends: "SIM: 4000 iterations, 7s, done".
    let done = if running { "" } else { tr!(", done") };
    let heading_values: Vec<(&str, String)> = vec![
        ("done", done.to_string()),
        ("iterations", status.iterations.to_string()),
        ("seconds", format!("{:.0}", status.seconds)),
        ("completed", status.completed.to_string()),
        ("total", status.total.to_string()),
        ("depth", status.depth.to_string()),
        (
            "searched",
            if status.searched_out {
                // i18n: written after the analysis file's endgame heading once the endgame is searched to the game's end: "ENDGAME: depth 5, searched out".
                tr!(", searched out").to_string()
            } else {
                String::new()
            },
        ),
    ];
    let mut lines = Vec::new();
    let heading = render_cell(format("heading"), &heading_values);
    if !heading.is_empty() {
        lines.push(heading);
    }
    // Each play's cells, a column at a time; the play's padded to the
    // widest.
    let columns: Vec<&str> = output
        .columns()
        .iter()
        .map(|column| column.key)
        .filter(|key| !matches!(*key, "heading" | "line"))
        .collect();
    let rows: Vec<Vec<(&str, String)>> = ranked
        .iter()
        .map(|choice| {
            let mut values: Vec<(&str, String)> = vec![
                ("rank", choice.rank.unwrap_or(0).to_string()),
                ("play", notation.move_text(&choice.mv.text)),
                ("leave", choice.mv.leave.clone()),
                ("score", choice.mv.score.to_string()),
            ];
            if choice.rollouts > 0 {
                values.push(("iterations", choice.rollouts.to_string()));
            }
            if let Some(endgame) = &choice.endgame {
                values.push(("value", format!("{:+}", endgame.value)));
            } else {
                if let Some(win) = choice.win_pct {
                    values.push(("win", crate::i18n::decimal(win, 2)));
                }
                if let Some(peg) = &choice.peg {
                    if !peg.record.is_empty() {
                        values.push(("record", peg.record.clone()));
                    }
                    if let Some(spread) = peg.spread {
                        values.push(("spread", signed_decimal(spread)));
                    }
                } else if let Some(equity) = choice.sim_equity {
                    values.push(("equity", signed_decimal(equity)));
                }
            }
            columns
                .iter()
                .map(|key| (*key, render_cell(format(key), &values)))
                .collect()
        })
        .collect();
    let play_width = rows
        .iter()
        .flat_map(|row| row.iter().filter(|(key, _)| *key == "play"))
        .map(|(_, cell)| cell.chars().count())
        .max()
        .unwrap_or(0);
    for row in rows {
        let cells: Vec<String> = row
            .into_iter()
            .filter(|(_, cell)| !cell.is_empty())
            .map(|(key, cell)| {
                if key == "play" {
                    format!("{cell:<play_width$}")
                } else {
                    cell
                }
            })
            .collect();
        lines.push(cells.join(" ").trim_end().to_string());
    }
    // The best endgame line, move by move.
    if let Some(endgame) = ranked.first().and_then(|choice| choice.endgame.as_ref()) {
        let moves: Vec<String> = endgame
            .line
            .iter()
            .map(|step| notation.move_text(&step.mv.text))
            .collect();
        if !moves.is_empty() {
            let line = render_cell(format("line"), &[("line", moves.join(", "))]);
            if !line.is_empty() {
                lines.push(line);
            }
        }
    }
    lines.join("\n")
}

/// The results image's picture of an Engine tab: its title, then its best
/// plays (as many as the settings say), each with the details the
/// settings ask for: a sim's plies, an endgame play's line, and the
/// pre-endgame's best play's `draws`, its moves written in `notation`.
/// `None` for a tab with no plays, or one it doesn't picture (Infer).
#[allow(clippy::too_many_arguments)]
pub fn results_picture(
    tab: EngineTab,
    choices: &[Choice],
    status: &SimStatus,
    running: bool,
    settings: &AnnotationSettings,
    draws: Option<&[GroupedOutcome]>,
    light: bool,
    notation: crate::notation::Notation,
) -> Option<ResultsPicture> {
    let count = settings.results_plays.clamp(1, MOST_RESULTS_PLAYS) as usize;
    let ranked: Vec<&Choice> = choices
        .iter()
        .filter(|choice| choice.rank.is_some())
        .take(count)
        .collect();
    if ranked.is_empty() {
        return None;
    }
    let kind = match tab {
        EngineTab::Moves | EngineTab::Threats => None,
        EngineTab::Sim | EngineTab::Solve => Some(status.kind),
        EngineTab::Infer => return None,
    };
    let plies = ranked
        .iter()
        .map(|choice| choice.plies.len())
        .max()
        .unwrap_or(0);
    // The title's parts, " · " apart.
    let mut title = match kind {
        None if tab == EngineTab::Threats => vec![trc!("tab", "Threats").to_string()],
        None => vec![trc!("tab", "Moves").to_string()],
        Some(AnalysisKind::Sim) => vec![
            trc!("tab", "Sim").to_string(),
            trn!("{n} ply", "{n} plies", plies),
            // i18n: in the results image's title: how many iterations a sim has run, written without thousands separators.
            trn!(
                "{iterations} iteration",
                "{iterations} iterations",
                status.iterations,
                iterations = status.iterations
            ),
        ],
        Some(AnalysisKind::Peg) => vec![
            tr!("Pre-endgame").to_string(),
            tr!("depth {depth}", depth = status.depth),
        ],
        Some(AnalysisKind::Endgame) => vec![
            tr!("Endgame").to_string(),
            if status.searched_out {
                // i18n: in the results image's title: an endgame searched to the game's end.
                tr!("depth {depth}, searched out", depth = status.depth)
            } else {
                tr!("depth {depth}", depth = status.depth)
            },
        ],
        Some(AnalysisKind::Infer) => return None,
    };
    if running {
        title.push(tr!("running").to_string());
    }
    let title = title.join(" · ");
    let rank_head = ("#", true);
    let play_head = (trc!("column heading", "Play"), false);
    // i18n: the tiles the play keeps on the rack.
    let leave_head = (trc!("column heading", "Leave"), false);
    let score_head = (trc!("column heading", "Score"), true);
    let win_head = (tr!("Win %"), true);
    let equity_head = (tr!("Equity"), true);
    let spread_head = (tr!("Spread"), true);
    let heads: Vec<(&str, bool)> = match kind {
        None => vec![rank_head, play_head, leave_head, score_head, equity_head],
        Some(AnalysisKind::Sim) => vec![
            rank_head,
            play_head,
            leave_head,
            score_head,
            win_head,
            equity_head,
            (tr!("Iterations"), true),
        ],
        Some(AnalysisKind::Peg) => vec![
            rank_head,
            play_head,
            score_head,
            win_head,
            // i18n: W–T–L: the draw orders won, tied and lost; keep it about this short.
            (trc!("column heading", "W–T–L"), true),
            spread_head,
        ],
        _ => vec![rank_head, play_head, score_head, spread_head],
    };
    let or_dash = |value: Option<String>| value.unwrap_or_else(|| "—".into());
    let rows = ranked
        .iter()
        .map(|choice| {
            let rank = choice.rank.unwrap_or(0).to_string();
            let play = notation.move_text(&choice.mv.text);
            let score = choice.mv.score.to_string();
            let win = or_dash(choice.win_pct.map(|win| crate::i18n::decimal(win, 2)));
            let cells = match kind {
                None => vec![
                    rank,
                    play,
                    choice.mv.leave.clone(),
                    score,
                    crate::i18n::decimal(choice.mv.equity, 1),
                ],
                Some(AnalysisKind::Sim) => vec![
                    rank,
                    play,
                    choice.mv.leave.clone(),
                    score,
                    win,
                    or_dash(choice.sim_equity.map(signed_decimal)),
                    choice.rollouts.to_string(),
                ],
                Some(AnalysisKind::Peg) => {
                    let peg = choice.peg.as_ref();
                    vec![
                        rank,
                        play,
                        score,
                        win,
                        or_dash(
                            peg.map(|peg| peg.record.clone())
                                .filter(|record| !record.is_empty()),
                        ),
                        or_dash(peg.and_then(|peg| peg.spread).map(signed_decimal)),
                    ]
                }
                _ => vec![
                    rank,
                    play,
                    score,
                    or_dash(
                        choice
                            .endgame
                            .as_ref()
                            .map(|endgame| format!("{:+}", endgame.value)),
                    ),
                ],
            };
            let mut details = Vec::new();
            if kind == Some(AnalysisKind::Sim) && !choice.plies.is_empty() {
                if settings.results_plies != PlyInfo::None {
                    details.push(ResultsDetail {
                        label: trc!("column heading", "Score").into(),
                        cells: choice
                            .plies
                            .iter()
                            .enumerate()
                            .map(|(ply, stat)| ply_cell(ply, crate::i18n::decimal(stat.score, 1)))
                            .collect(),
                        grid: true,
                    });
                }
                if settings.results_plies == PlyInfo::ScoresAndBingos {
                    details.push(ResultsDetail {
                        label: tr!("Bingo").into(),
                        cells: choice
                            .plies
                            .iter()
                            .enumerate()
                            .map(|(ply, stat)| {
                                ply_cell(ply, crate::i18n::percent(&format!("{:.1}", stat.bingo)))
                            })
                            .collect(),
                        grid: true,
                    });
                }
            }
            if settings.results_lines {
                if let Some(endgame) = &choice.endgame {
                    // The line after the play.
                    let moves: Vec<String> = endgame
                        .line
                        .iter()
                        .skip(usize::from(
                            endgame
                                .line
                                .first()
                                .is_some_and(|step| step.mv.text == choice.mv.text),
                        ))
                        .map(|step| notation.move_text(&step.mv.text))
                        .collect();
                    if !moves.is_empty() {
                        details.push(ResultsDetail {
                            label: trc!("line of play", "Line").into(),
                            cells: moves,
                            grid: false,
                        });
                    }
                }
                if choice.rank == Some(1) {
                    let total: i64 =
                        draws.map_or(0, |draws| draws.iter().map(|draw| draw.weight).sum());
                    for draw in draws.unwrap_or_default().iter().take(RESULTS_DRAWS) {
                        let sequence = if draw.sequence.is_empty() {
                            "—"
                        } else {
                            draw.sequence.as_str()
                        };
                        let share = 100.0 * draw.weight as f64 / total.max(1) as f64;
                        details.push(ResultsDetail {
                            label: format!(
                                "{sequence}  {}  {}",
                                draw.result_text(),
                                crate::i18n::percent(&format!("{share:.0}"))
                            ),
                            cells: line_moves(&draw.pv)
                                .iter()
                                .map(|text| notation.move_text(text))
                                .collect(),
                            grid: false,
                        });
                    }
                }
            }
            ResultsRow { cells, details }
        })
        .collect();
    Some(ResultsPicture {
        title,
        columns: heads
            .iter()
            .map(|(head, numeric)| (head.to_string(), *numeric))
            .collect(),
        rows,
        light,
    })
}

/// A signed number to a tenth, as the language spoken writes it: +46.6.
fn signed_decimal(value: f64) -> String {
    crate::i18n::number_text(&format!("{value:+.1}"))
}

/// A sim's ply's figure in the results image: P1 31.0.
fn ply_cell(ply: usize, value: String) -> String {
    // i18n: a sim's figure for a ply after the play, in the results image: P1 is the first ply (P for ply; keep it short); {value} is the figure, such as 31.0 or 12.5%.
    tr!("P{ply} {value}", ply = ply + 1, value)
}

/// What annotation mode last published, and what it last saw of the
/// events that publish: the game in the app's GCG, the saved game's, and the
/// rack line set.
#[derive(Default)]
struct PublishState {
    started: bool,
    game: Option<GameRecord>,
    record: Option<String>,
    saved: Option<String>,
    rack: Option<String>,
}

/// `record` with the rack line `line` after its GCG.
fn with_rack(mut record: GameRecord, line: &str) -> GameRecord {
    record.gcg = with_line(&record.gcg, line);
    record
}

/// `gcg` with `line` after it.
fn with_line(gcg: &str, line: &str) -> String {
    let mut text = gcg.to_string();
    if !text.is_empty() && !text.ends_with('\n') {
        text.push('\n');
    }
    text.push_str(line);
    text.push('\n');
    text
}

/// Whether the system asks for the light theme, as the page sees it.
async fn prefers_light() -> bool {
    let mut eval =
        document::eval("dioxus.send(window.matchMedia('(prefers-color-scheme: light)').matches);");
    eval.recv::<bool>().await.unwrap_or(false)
}

/// A time of day, `HH:MM:SS` in UTC's offset from the epoch's clock: the
/// local time is the platform's to know, and the time only tells updates
/// apart.
fn clock_time(ms: f64) -> String {
    let seconds = (ms / 1000.0) as u64;
    format!(
        "{:02}:{:02}:{:02}",
        (seconds / 3600) % 24,
        (seconds / 60) % 60,
        seconds % 60
    )
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use crate::notation::Notation::{French, Standard};
    use magpie_client::types::{Direction, Move, MoveKind};

    pub(crate) fn sim_play(text: &str, score: i32, win: f64, equity: f64, rank: usize) -> Choice {
        Choice {
            mv: Move {
                text: text.into(),
                ucgi: text.into(),
                kind: MoveKind::Place,
                score,
                equity,
                leave: String::new(),
                leave_value: None,
                pat: None,
                raw_equity: None,
                row: Some(7),
                col: Some(rank as u8),
                dir: Some(Direction::Horizontal),
                tiles: Vec::new(),
            },
            rank: Some(rank),
            win_pct: Some(win),
            sim_equity: Some(equity),
            win_error: None,
            equity_error: None,
            utility: None,
            utility_error: None,
            rollouts: 100,
            dominated_by: None,
            plain_gap: None,
            plies: Vec::new(),
            endgame: None,
            peg: None,
        }
    }

    #[test]
    fn the_results_picture_has_the_plays_and_the_details_asked_for() {
        let mut choices = vec![
            sim_play("8H SNOWKED", 90, 75.94, 46.6, 1),
            sim_play("8E WONK", 22, 60.9, 4.0, 2),
            sim_play("8E WONKS", 24, 50.0, 2.0, 3),
        ];
        choices[0].plies = vec![
            magpie_client::types::PlyStat {
                score: 31.04,
                bingo: 12.5,
                score_error: 0.0,
                bingo_error: 0.0,
            },
            magpie_client::types::PlyStat {
                score: 28.4,
                bingo: 20.0,
                score_error: 0.0,
                bingo_error: 0.0,
            },
        ];
        let status = SimStatus {
            kind: AnalysisKind::Sim,
            iterations: 4000,
            ..SimStatus::default()
        };
        let mut settings = AnnotationSettings {
            results_plays: 2,
            ..AnnotationSettings::default()
        };
        let picture = results_picture(
            EngineTab::Sim,
            &choices,
            &status,
            false,
            &settings,
            None,
            false,
            Standard,
        )
        .unwrap();
        assert_eq!(picture.title, "Sim · 2 plies · 4000 iterations");
        assert_eq!(picture.rows.len(), 2);
        assert_eq!(picture.rows[0].cells[1], "8H SNOWKED");
        assert_eq!(picture.rows[0].cells[4], "75.94");
        assert!(picture.rows[0].details.is_empty());
        settings.results_plies = PlyInfo::ScoresAndBingos;
        let picture = results_picture(
            EngineTab::Sim,
            &choices,
            &status,
            true,
            &settings,
            None,
            false,
            Standard,
        )
        .unwrap();
        assert!(picture.title.ends_with("running"));
        assert_eq!(picture.rows[0].details.len(), 2);
        assert_eq!(picture.rows[0].details[0].cells, ["P1 31.0", "P2 28.4"]);
        assert_eq!(picture.rows[0].details[1].cells, ["P1 12.5%", "P2 20.0%"]);
        // The Moves tab: static equity; Infer: none.
        let moves = results_picture(
            EngineTab::Moves,
            &choices,
            &status,
            false,
            &settings,
            None,
            false,
            Standard,
        )
        .unwrap();
        assert_eq!(moves.title, "Moves");
        assert_eq!(moves.rows[0].cells[4], "46.6");
        assert!(moves.rows[0].details.is_empty());
        assert!(results_picture(
            EngineTab::Infer,
            &choices,
            &status,
            false,
            &settings,
            None,
            false,
            Standard,
        )
        .is_none());
        // The pre-endgame's best play's draws, with lines asked for.
        let peg = SimStatus {
            kind: AnalysisKind::Peg,
            depth: 3,
            ..SimStatus::default()
        };
        let draws = [GroupedOutcome {
            sequence: "E/S".into(),
            margin: 12,
            weight: 3,
            pv: "8A WE → pass".into(),
            exact: true,
            deep: true,
            start: None,
        }];
        let picture = results_picture(
            EngineTab::Solve,
            &choices,
            &peg,
            false,
            &settings,
            Some(&draws),
            false,
            Standard,
        )
        .unwrap();
        assert_eq!(picture.title, "Pre-endgame · depth 3");
        assert_eq!(picture.rows[0].details[0].label, "E/S  +12  100%");
        assert_eq!(picture.rows[0].details[0].cells, ["8A WE", "pass"]);
        // In French coordinates, the moves' rows are letters.
        let picture = results_picture(
            EngineTab::Solve,
            &choices,
            &peg,
            false,
            &settings,
            Some(&draws),
            false,
            French,
        )
        .unwrap();
        assert_eq!(picture.rows[0].cells[1], "H8 SNOWKED");
        assert_eq!(picture.rows[0].details[0].cells, ["H1 WE", "pass"]);
        settings.results_lines = false;
        let picture = results_picture(
            EngineTab::Solve,
            &choices,
            &peg,
            false,
            &settings,
            Some(&draws),
            false,
            Standard,
        )
        .unwrap();
        assert!(picture.rows[0].details.is_empty());
    }

    #[test]
    fn the_analysis_file_writes_its_columns_in_their_formats() {
        let choices = [
            sim_play("8H SNOWKED", 90, 75.94, 46.6, 1),
            sim_play("8E WONK", 22, 60.9, 4.0, 2),
        ];
        let status = SimStatus {
            kind: AnalysisKind::Sim,
            iterations: 152544,
            seconds: 7.0,
            ..SimStatus::default()
        };
        let mut settings = AnnotationSettings::default();
        // The defaults write what the file always held.
        assert_eq!(
            analysis_text(&choices, &status, false, &settings, Standard),
            "SIM: 152544 iterations, 7s, done\n 1. 8H SNOWKED   90   75.94%  +46.6\n 2. 8E WONK      22   60.90%  +4.0"
        );
        // A column emptied is left out; one typed is used.
        let sim = AnalysisOutput::Sim;
        let column = |key: &str| {
            sim.columns()
                .iter()
                .find(|column| column.key == key)
                .unwrap()
        };
        sim.set_format(&mut settings, column("win"), "");
        sim.set_format(&mut settings, column("heading"), "");
        sim.set_format(&mut settings, column("iterations"), "({iterations})");
        assert_eq!(
            analysis_text(&choices, &status, true, &settings, Standard),
            " 1. 8H SNOWKED   90  +46.6 (100)\n 2. 8E WONK      22  +4.0 (100)"
        );
        assert_eq!(
            analysis_text(&choices, &status, true, &settings, French),
            " 1. H8 SNOWKED   90  +46.6 (100)\n 2. H5 WONK      22  +4.0 (100)"
        );
    }
}
