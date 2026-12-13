//! Annotation mode (desktop): while it is on, each time the game changes,
//! as it is entered for a broadcast, writes its GCG and the files WatchGCG
//! writes (platform/annotate.rs), byte for byte, so OBS scenes made for
//! WatchGCG keep working, and a picture of the board. The game is the one
//! in the app as each move is committed, or as it was last saved. Every
//! few seconds it writes what the app's engine is working on, its sim,
//! pre-endgame or endgame, to the analysis file.

use crate::appearance::BoardLook;
use crate::output_format::{render, OutputFile};
use crate::platform::annotate;
use crate::platform::BoardPicture;
use crate::state::{AnalysisKind, AnnotationSettings, AppState, Choice, Publish, SimStatus, Theme};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::GameRecord;

/// How often the game is checked for changes, in milliseconds.
const WATCH_MS: u64 = 500;
/// How many of the engine's plays the analysis file lists.
const ANALYSIS_ROWS: usize = 10;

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

/// What the files were last written for: the game, the settings, and the
/// picture of the board.
type Written = (String, AnnotationSettings, Option<BoardPicture>);

impl AppState {
    /// Starts annotation mode: the game is written at once, then whenever
    /// it changes, and the engine's analysis every `analysis_seconds`.
    pub fn start_annotation(mut self) {
        let generation = {
            let mut status = self.annotation.write();
            status.watching = true;
            status.generation += 1;
            status.failed = false;
            status.message = "On: writing the game as it changes.".into();
            status.generation
        };
        spawn_forever(async move {
            let mut last_written: Option<Written> = None;
            let mut last_analysis: Option<(String, String)> = None;
            let mut next_analysis = 0.0;
            loop {
                {
                    let status = self.annotation.peek();
                    if !status.watching || status.generation != generation {
                        break;
                    }
                }
                let settings = self.settings.peek().annotation.clone();
                if let Some(record) = self.published(settings.publish) {
                    let picture = self.board_picture(&settings, &record).await;
                    let key = (record.gcg.clone(), settings.clone(), picture);
                    if last_written.as_ref() != Some(&key) {
                        self.annotation_update(&settings, &key.0, key.2.as_ref());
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
                }
                crate::platform::sleep_ms(WATCH_MS).await;
            }
        });
    }

    /// Starts or stops annotation mode as its switch says (Settings ▸
    /// Annotation mode).
    pub fn sync_annotation(self) {
        let on = self.settings.read().annotation.on;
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
        status.message = "Off.".into();
        status.failed = false;
    }

    /// The game the outputs show: the one in the app, or as last saved.
    fn published(&self, publish: Publish) -> Option<GameRecord> {
        match publish {
            Publish::Commit => self.record.peek().clone(),
            Publish::Save => self.saved_game.peek().clone(),
        }
    }

    /// The picture of the board after the game's last move, in the
    /// image's look or the app's; `None` without a file for it.
    async fn board_picture(
        &self,
        settings: &AnnotationSettings,
        record: &GameRecord,
    ) -> Option<BoardPicture> {
        if settings.image.trim().is_empty() {
            return None;
        }
        let end = record.positions.len().checked_sub(1)?;
        let position = record.position(end).ok()?;
        let previous = end.checked_sub(1).and_then(|at| record.position(at).ok());
        let look = if settings.image_own_look {
            settings.image_look.clone()
        } else {
            let app = self.settings.peek().clone();
            let light = match app.theme {
                Theme::Light => true,
                Theme::Dark => false,
                Theme::System => prefers_light().await,
            };
            BoardLook::of(&app, light)
        };
        Some(BoardPicture {
            last: crate::components::board::last_move_squares(previous.as_ref(), &position),
            position,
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
    ) {
        // The last play's definition, from the game's lexicon's.
        let definitions = crate::definitions::definitions(&self.game_lexicon())
            .map(annotate::Definitions::of)
            .unwrap_or_default();
        let result = annotate::annotate(settings, gcg, &definitions, picture);
        let mut status = self.annotation.write();
        match result {
            Ok(annotated) => {
                status.failed = false;
                status.message = format!(
                    "Wrote {} {} at {}.",
                    annotated.written,
                    if annotated.written == 1 {
                        "file"
                    } else {
                        "files"
                    },
                    clock_time(crate::platform::now_ms())
                );
            }
            Err(error) => {
                status.failed = true;
                status.message = error;
            }
        }
    }

    /// What the engine is working on, as the analysis file shows it: the
    /// sim, pre-endgame or endgame running, else the one shown; empty with
    /// neither.
    fn engine_analysis_text(&self) -> String {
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
        analysis_text(&choices, &status, running == Some(tab))
    }
}

/// The engine's results as text: a heading, then the best plays, one to a
/// line, with what the analysis says of each.
pub fn analysis_text(choices: &[Choice], status: &SimStatus, running: bool) -> String {
    let ranked: Vec<&Choice> = choices
        .iter()
        .filter(|choice| choice.rank.is_some())
        .take(ANALYSIS_ROWS)
        .collect();
    if ranked.is_empty() {
        return String::new();
    }
    let state = if running { "" } else { ", done" };
    let heading = match status.kind {
        AnalysisKind::Endgame => format!(
            "ENDGAME: depth {}{}{state}",
            status.depth,
            if status.searched_out {
                ", searched out"
            } else {
                ""
            }
        ),
        AnalysisKind::Peg if status.total > 0 => format!(
            "PRE-ENDGAME: {} of {} plays solved{state}",
            status.completed, status.total
        ),
        AnalysisKind::Peg => format!("PRE-ENDGAME{state}"),
        AnalysisKind::Sim | AnalysisKind::Infer => format!(
            "SIM: {} iterations, {:.0}s{state}",
            status.iterations, status.seconds
        ),
    };
    let width = ranked
        .iter()
        .map(|choice| choice.mv.text.chars().count())
        .max()
        .unwrap_or(0);
    let mut lines = vec![heading];
    for choice in &ranked {
        let mut line = format!(
            "{:>2}. {:<width$} {:>4}",
            choice.rank.unwrap_or(0),
            choice.mv.text,
            choice.mv.score
        );
        if let Some(endgame) = &choice.endgame {
            line.push_str(&format!("  {:+}", endgame.value));
        } else {
            if let Some(win) = choice.win_pct {
                line.push_str(&format!("  {win:5.1}%"));
            }
            if let Some(peg) = &choice.peg {
                if !peg.record.is_empty() {
                    line.push_str(&format!("  {}", peg.record));
                }
                if let Some(spread) = peg.spread {
                    line.push_str(&format!("  {spread:+.1}"));
                }
            } else if let Some(equity) = choice.sim_equity {
                line.push_str(&format!("  {equity:+.1}"));
            }
        }
        lines.push(line);
    }
    // The best endgame line, move by move.
    if let Some(endgame) = ranked.first().and_then(|choice| choice.endgame.as_ref()) {
        let moves: Vec<&str> = endgame
            .line
            .iter()
            .map(|step| step.mv.text.as_str())
            .collect();
        if !moves.is_empty() {
            lines.push(format!("Line: {}", moves.join(", ")));
        }
    }
    lines.join("\n")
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
