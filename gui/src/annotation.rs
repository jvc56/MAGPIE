//! Annotation mode (desktop): while it is on, each time the game changes,
//! as it is entered for a broadcast, writes the files WatchGCG
//! writes (platform/annotate.rs), byte for byte, so OBS scenes made for
//! WatchGCG keep working, and a picture of the board. The game is the one
//! in the app as each move is committed, or as it was last saved. Every
//! few seconds it writes what the app's engine is working on, its sim,
//! pre-endgame or endgame, to the analysis file.

use crate::appearance::BoardLook;
use crate::output_format::{render, render_cell, AnalysisOutput, OutputFile};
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
        analysis_text(&choices, &status, running == Some(tab), &settings)
    }
}

/// The engine's results as text: a heading, then the best plays, one to a
/// line, with what the analysis says of each; an endgame's best line under
/// them. Each part is written in its format (Settings ▸ Annotation mode ▸
/// Analysis, output_format.rs): a column with an empty format is left out,
/// and so is a play's cell naming a value it hasn't got.
pub fn analysis_text(
    choices: &[Choice],
    status: &SimStatus,
    running: bool,
    settings: &AnnotationSettings,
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
    let done = if running { "" } else { ", done" };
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
                ", searched out".to_string()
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
                ("play", choice.mv.text.clone()),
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
                    values.push(("win", format!("{win:.1}")));
                }
                if let Some(peg) = &choice.peg {
                    if !peg.record.is_empty() {
                        values.push(("record", peg.record.clone()));
                    }
                    if let Some(spread) = peg.spread {
                        values.push(("spread", format!("{spread:+.1}")));
                    }
                } else if let Some(equity) = choice.sim_equity {
                    values.push(("equity", format!("{equity:+.1}")));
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
        let moves: Vec<&str> = endgame
            .line
            .iter()
            .map(|step| step.mv.text.as_str())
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
mod tests {
    use super::*;
    use magpie_client::types::{Direction, Move, MoveKind};

    fn sim_play(text: &str, score: i32, win: f64, equity: f64, rank: usize) -> Choice {
        Choice {
            mv: Move {
                text: text.into(),
                ucgi: text.into(),
                kind: MoveKind::Place,
                score,
                equity,
                leave: String::new(),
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
            rollouts: 100,
            plain_gap: None,
            plies: Vec::new(),
            endgame: None,
            peg: None,
        }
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
            analysis_text(&choices, &status, false, &settings),
            "SIM: 152544 iterations, 7s, done\n 1. 8H SNOWKED   90   75.9%  +46.6\n 2. 8E WONK      22   60.9%  +4.0"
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
            analysis_text(&choices, &status, true, &settings),
            " 1. 8H SNOWKED   90  +46.6 (100)\n 2. 8E WONK      22  +4.0 (100)"
        );
    }
}
