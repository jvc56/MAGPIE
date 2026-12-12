//! Annotation mode (desktop): while it is on, each time the game open in
//! the app changes, as it is entered for a broadcast, writes its GCG and
//! the files WatchGCG writes (platform/annotate.rs), byte for byte, so OBS
//! scenes made for WatchGCG keep working. With autosim on, the engine
//! analyses each new position as WatchGCG's autosim does, with the command
//! line program's commands and settings, and writes what it prints to the
//! analysis file.

use crate::output_format::{render, OutputFile};
use crate::platform::annotate::{self, Annotated};
use crate::state::{AnnotationSettings, AppState};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;

/// Writes the engine's analysis to its file, in its format.
fn write_analysis(settings: &AnnotationSettings, analysis: &str) -> Result<(), String> {
    let text = render(
        OutputFile::Analysis.format(settings),
        &[("analysis", analysis.to_string())],
    );
    annotate::write_output(settings, &settings.analysis, &text)
}

/// How often the watched file is checked, in milliseconds.
const WATCH_MS: u64 = 500;
/// How often a running analysis's progress is written, in milliseconds.
const ANALYSIS_MS: u64 = 1000;
/// The engine settings WatchGCG's autosim analyses with.
const AUTOSIM_SETTINGS: &str =
    "-ld english -printonf true -shwithmoves false -minp 200 -numplays 200 -eplies 25";

/// Where annotation mode stands.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct AnnotationStatus {
    pub watching: bool,
    /// Bumped each time the watch starts or stops, so an old watch's loop
    /// knows to end.
    pub generation: u64,
    /// Bumped for each analysis, so an older one stops writing.
    pub analysis: u64,
    /// What the last update did, or why it failed.
    pub message: String,
    pub failed: bool,
    /// The lexicon the engine's command handle was set to.
    pub engine_lexicon: Option<String>,
}

impl AppState {
    /// Starts annotation mode: the game open in the app is written at
    /// once, then whenever it changes.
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
            let mut last_written: Option<String> = None;
            loop {
                {
                    let status = self.annotation.peek();
                    if !status.watching || status.generation != generation {
                        break;
                    }
                }
                let gcg = self.record.peek().as_ref().map(|record| record.gcg.clone());
                if let Some(gcg) = gcg.filter(|gcg| last_written.as_ref() != Some(gcg)) {
                    let settings = self.settings.peek().annotation.clone();
                    self.annotation_update(&settings, &gcg).await;
                    last_written = Some(gcg);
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
        {
            let mut status = self.annotation.write();
            status.watching = false;
            status.generation += 1;
            status.analysis += 1;
            status.message = "Off.".into();
            status.failed = false;
        }
        if let Some(engine) = self.engine() {
            spawn_forever(async move {
                let _ = engine.stop_command().await;
            });
        }
    }

    /// Writes the outputs for the game as it is now, and analyses it with
    /// autosim on.
    async fn annotation_update(mut self, settings: &AnnotationSettings, gcg: &str) {
        match annotate::annotate(settings, gcg) {
            Ok(annotated) => {
                {
                    let mut status = self.annotation.write();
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
                if settings.autosim {
                    self.annotation_analysis(settings.clone(), &annotated);
                }
            }
            Err(error) => {
                let mut status = self.annotation.write();
                status.failed = true;
                status.message = error;
            }
        }
    }

    /// Analyses the position after the last move with the command line
    /// program's commands, as WatchGCG's autosim does: `gs` (or `endgame`
    /// once 7 or fewer tiles are unseen), writing its progress to the
    /// analysis file while it runs and `shm` (or `she`) once it is done.
    fn annotation_analysis(mut self, settings: AnnotationSettings, annotated: &Annotated) {
        let Some(engine) = self.engine() else { return };
        let analysis = {
            let mut status = self.annotation.write();
            status.analysis += 1;
            status.analysis
        };
        let endgame = annotated.unseen <= 7;
        let gcg = annotate::game_path(&settings);
        let lexicon = match annotate::lexicon_of_definitions(&settings.definitions) {
            lexicon if lexicon.is_empty() => self.settings.peek().lexicon.clone(),
            lexicon => lexicon,
        };
        spawn_forever(async move {
            let current = move || {
                let status = self.annotation.peek();
                status.watching && status.analysis == analysis
            };
            let _ = engine.stop_command().await;
            // A command already running finishes stopping first.
            while engine
                .command_status()
                .await
                .is_ok_and(|status| status.running)
            {
                crate::platform::sleep_ms(100).await;
            }
            if !current() {
                return;
            }
            let failed = |mut state: AppState, error: String| {
                let mut status = state.annotation.write();
                status.failed = true;
                status.message = format!("Autosim: {error}");
            };
            if self.annotation.peek().engine_lexicon.as_ref() != Some(&lexicon) {
                if let Err(error) = engine
                    .run_command(&format!("set -lex {lexicon} {AUTOSIM_SETTINGS}"))
                    .await
                {
                    failed(self, error.to_string());
                    return;
                }
                self.annotation.write().engine_lexicon = Some(lexicon.clone());
            }
            for line in [format!("load {gcg}"), "goto end".to_string()] {
                if let Err(error) = engine.run_command(&line).await {
                    failed(self, error.to_string());
                    return;
                }
            }
            let (command, show) = if endgame {
                ("endgame", "she")
            } else {
                ("gs", "shm")
            };
            if let Err(error) = engine.start_command(command).await {
                failed(self, error.to_string());
                return;
            }
            loop {
                crate::platform::sleep_ms(ANALYSIS_MS).await;
                if !current() {
                    return;
                }
                let Ok(status) = engine.command_status().await else {
                    return;
                };
                if !status.running {
                    break;
                }
                if !status.status.is_empty() {
                    let _ = write_analysis(&settings, &status.status);
                }
            }
            match engine.run_command(show).await {
                Ok(output) if current() => {
                    if let Err(error) = write_analysis(&settings, &output) {
                        failed(self, error);
                    }
                }
                Ok(_) => {}
                Err(error) => failed(self, error.to_string()),
            }
        });
    }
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
