//! A game's machine-readable analysis report, `<game>.analysis.json`: the
//! engine's `analyze <folder>` writes one beside each GCG (analyze.c), and
//! Analyze game writes the same for the game it analyzed. Its turns grade
//! the game's history when the game is opened again, and its totals make a
//! folder's summary.

use crate::challenge_cost::{graded_player, ChallengeCost, CostBasis};
use crate::game_analysis::{
    challenge_grade, endgame_points_grade, grade_turn, Grade, GradeRules, TurnGrade,
};
use crate::review::SavedAnalysis;
use crate::state::{AnalysisKind, AppState, Choice, Settings};
use dioxus::prelude::*;
use magpie_client::types::{GameRecord, PlyStat};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;

/// The version of the format this reads and writes (analyze.h's
/// `ANALYSIS_JSON_VERSION`).
pub const REPORT_VERSION: u32 = 1;

/// The most plays a turn lists, besides the play made when it ranks lower
/// (analyze.h's `ANALYSIS_JSON_MAX_PLAYS`, and the plays a saved sim keeps).
const REPORT_PLAYS: usize = crate::review::KEPT_SIM_PLAYS;

/// The store a game's report is kept in when it has no GCG file beside
/// which to write it, or that file's folder can't be written.
pub(crate) const REPORTS: &str = "reports";

/// What the app writes as the report's writer.
const WRITER: &str = "magpie-gui";

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct AnalysisReport {
    pub version: u32,
    #[serde(default)]
    pub writer: String,
    /// The GCG file analyzed, as the writer named it.
    #[serde(default)]
    pub gcg: String,
    #[serde(default)]
    pub lexicon: String,
    /// The settings the analysis ran with: a later run with the same reuses
    /// it.
    #[serde(default)]
    pub settings: String,
    pub players: [String; 2],
    pub analyzed: [bool; 2],
    pub turns: Vec<ReportTurn>,
    /// The challenges that failed and what each cost its challenger
    /// (challenge_cost.rs); the engine's reports have none.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub challenges: Vec<ReportChallenge>,
    pub totals: Vec<ReportTotals>,
    pub complete: bool,
}

/// A challenge that failed, graded as its challenger's mistake: the play
/// challenged stood, and its player took the bonus.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct ReportChallenge {
    /// The bonus's event in the game, from 0: the history row after the
    /// play challenged.
    pub event: usize,
    /// The challenger.
    pub player: usize,
    /// The play challenged, as players write it.
    pub play: String,
    pub points: i32,
    /// What decided its win % cost: `table`, `draws` or `result`.
    pub basis: String,
    pub bag: u32,
    /// The challenger's win %, had they not challenged and having paid
    /// the bonus.
    pub win_before: f64,
    pub win_after: f64,
    /// As a turn's grade.
    pub grade: String,
    pub wpl: f64,
    pub eql: f64,
    #[serde(default)]
    pub mi: f64,
}

impl ReportChallenge {
    fn cost(&self) -> ChallengeCost {
        ChallengeCost {
            play: self.play.clone(),
            points: self.points,
            basis: CostBasis::from_label(&self.basis),
            bag: self.bag,
            win_before: self.win_before,
            win_after: self.win_after,
        }
    }

    /// Its grade, as the history shows it beside the bonus.
    pub fn grade(&self) -> Option<TurnGrade> {
        let grade = Grade::ALL
            .into_iter()
            .find(|grade| grade_label(*grade) == self.grade)?;
        Some(TurnGrade {
            grade,
            ..challenge_grade(&self.cost(), true, true)
        })
    }
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct ReportTurn {
    /// The turn's number among the game's moves, from 1.
    pub turn: usize,
    /// Its event in the game, from 0: the history row it grades.
    pub event: usize,
    pub player: usize,
    pub rack: String,
    /// What analyzed it: `sim`, `peg`, `endgame` or `static`.
    pub kind: String,
    #[serde(default)]
    pub bag: u32,
    /// `brilliant`, `great`, `optimal`, `small`, `medium`, `large`,
    /// `mistake` (unsized), or `none` (a static turn, not graded).
    pub grade: String,
    pub wpl: f64,
    pub eql: f64,
    pub aeql: f64,
    #[serde(default)]
    pub mi: f64,
    /// The best move was a bingo and the move played none.
    #[serde(default)]
    pub missed_bingo: bool,
    pub best: ReportMove,
    pub played: ReportMove,
    #[serde(default)]
    pub plays: Vec<ReportMove>,
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct ReportMove {
    #[serde(rename = "move")]
    pub text: String,
    pub score: i32,
    /// None for a pass in a static analysis, which has no static equity.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub equity: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub win: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub iterations: Option<u64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub rank: Option<usize>,
    /// An endgame turn's final spread.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub spread: Option<i32>,
    /// How far behind the best play by plain static equity (score and leave
    /// alone) it was, in points: the brilliancy metric. The play made has it
    /// only where its grade could mark it (`grade_turn`).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub gap: Option<f64>,
    /// A sim's play: each ply of its rollouts, from the reply on.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub plies: Vec<PlyStat>,
    /// The play made formed a phony and was challenged off. The engine's
    /// report marks one with a `*` after the move instead.
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub phony: bool,
}

impl ReportMove {
    /// A phony challenged off: it scored nothing.
    pub fn is_phony(&self) -> bool {
        self.phony || self.text.ends_with('*')
    }

    /// The move as the report shows it, without the engine's phony `*`.
    pub fn shown_text(&self) -> &str {
        self.text.trim_end_matches('*')
    }

    /// The score the report shows: 0 for a phony, and none for an
    /// exchange or a pass, which can't score.
    pub fn shown_score(&self) -> Option<i32> {
        if self.is_phony() {
            Some(0)
        } else {
            tiles_placed(&self.text).map(|_| self.score)
        }
    }

    /// Whether this play of a turn's list is `played`, the play made: the
    /// same move, or a phony's move without its `*`.
    pub fn is_play_made(&self, played: &ReportMove) -> bool {
        self.text == played.text || (played.is_phony() && self.text == played.shown_text())
    }
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct ReportTotals {
    pub player: usize,
    pub turns: usize,
    pub wpl: f64,
    pub eql: f64,
    pub aeql: f64,
    pub small: usize,
    pub medium: usize,
    pub large: usize,
    pub mi: f64,
    #[serde(default)]
    pub missed_bingos: usize,
}

impl AnalysisReport {
    /// Whether a run with `settings` can reuse this report for `players`:
    /// complete, made with the same settings, and covering each of them.
    pub fn reusable(&self, settings: &str, players: [bool; 2]) -> bool {
        self.version == REPORT_VERSION
            && self.complete
            && self.settings == settings
            && (0..2).all(|seat| !players[seat] || self.analyzed[seat])
    }

    /// The history's grades from this report, by event, for the game whose
    /// events are `record`'s: a turn whose event doesn't hold its player's
    /// move is left out, as is one not graded.
    pub fn grades(&self, record: &GameRecord) -> HashMap<usize, TurnGrade> {
        let events = record.events();
        let challenges = self
            .challenges
            .iter()
            .filter(|challenge| {
                crate::challenge_cost::is_bonus_event(&events, challenge.event)
                    && graded_player(&events, challenge.event) == challenge.player
                    && events[challenge.event].score == challenge.points
            })
            .filter_map(|challenge| Some((challenge.event, challenge.grade()?)));
        self.turns
            .iter()
            .filter(|turn| {
                events
                    .get(turn.event)
                    .is_some_and(|event| event.player == turn.player)
            })
            .filter_map(|turn| Some((turn.event, turn.grade()?)))
            .chain(challenges)
            .collect()
    }
}

/// A grade's name in a report.
fn grade_label(grade: Grade) -> &'static str {
    match grade {
        Grade::Brilliant => "brilliant",
        Grade::Great => "great",
        Grade::Optimal => "optimal",
        Grade::Small => "small",
        Grade::Medium => "medium",
        Grade::Large => "large",
        Grade::Mistake => "mistake",
    }
}

fn kind_label(kind: AnalysisKind) -> &'static str {
    match kind {
        AnalysisKind::Endgame => "endgame",
        AnalysisKind::Peg => "peg",
        _ => "sim",
    }
}

/// How many tiles a move, as players write it (`8D RE(T)AINS`), places:
/// its word's letters outside parentheses, a bracketed multi-letter tile
/// counting once; `None` for an exchange or a pass.
fn tiles_placed(text: &str) -> Option<usize> {
    let mut parts = text.split_whitespace();
    let place = parts.next()?;
    let word = parts.next()?;
    let is_square =
        place.chars().any(|c| c.is_ascii_digit()) && place.chars().any(|c| c.is_ascii_alphabetic());
    if !is_square {
        return None;
    }
    let mut placed = 0;
    let mut through = 0usize;
    let mut in_tile = false;
    for c in word.chars() {
        match c {
            '(' => through += 1,
            ')' => through = through.saturating_sub(1),
            '[' => {
                in_tile = true;
                if through == 0 {
                    placed += 1;
                }
            }
            ']' => in_tile = false,
            _ if in_tile || through > 0 => {}
            _ => placed += 1,
        }
    }
    Some(placed)
}

/// Whether a move, as players write it, is a bingo.
fn text_is_bingo(text: &str) -> bool {
    tiles_placed(text).is_some_and(|placed| placed >= crate::game_analysis::BINGO_TILES)
}

impl ReportTurn {
    /// A missed bingo: the best move a bingo and the move played none, as
    /// the report says, or else as their moves show it (a report the
    /// engine wrote doesn't say).
    pub fn is_missed_bingo(&self) -> bool {
        self.missed_bingo || (text_is_bingo(&self.best.text) && !text_is_bingo(&self.played.text))
    }

    /// The turn's grade, as the history shows it; `None` for a turn not
    /// graded (a static one).
    pub fn grade(&self) -> Option<TurnGrade> {
        let grade = Grade::ALL
            .into_iter()
            .find(|grade| grade_label(*grade) == self.grade)?;
        let kind = match self.kind.as_str() {
            "endgame" => AnalysisKind::Endgame,
            "peg" => AnalysisKind::Peg,
            "sim" => AnalysisKind::Sim,
            _ => return None,
        };
        let endgame = kind == AnalysisKind::Endgame;
        let spread_lost = match (endgame, self.best.spread, self.played.spread) {
            (true, Some(best), Some(played)) => Some((best - played).max(0)),
            _ => None,
        };
        Some(TurnGrade {
            grade,
            kind,
            played: self.played.text.clone(),
            best: self.best.text.clone(),
            played_win: self.played.win,
            best_win: self.best.win,
            win_lost: Some(self.wpl),
            equity_lost: if endgame {
                spread_lost.map(f64::from)
            } else {
                Some(self.eql)
            },
            adjusted_equity_lost: if endgame {
                spread_lost.map(f64::from)
            } else {
                Some(self.aeql)
            },
            spread_lost,
            plain_gap: None,
            missed_bingo: self.is_missed_bingo(),
        })
    }
}

/// A choice as a report lists it.
fn report_move(choice: &Choice) -> ReportMove {
    ReportMove {
        text: choice.mv.text.clone(),
        score: choice.mv.score,
        equity: Some(
            choice
                .sim_equity
                .or_else(|| choice.endgame.as_ref().map(|line| f64::from(line.value)))
                .unwrap_or(choice.mv.equity),
        ),
        win: choice.win_pct,
        iterations: (choice.rollouts > 0).then_some(choice.rollouts),
        rank: choice.rank,
        spread: choice.endgame.as_ref().map(|line| line.value),
        gap: choice.plain_gap,
        plies: choice.plies.clone(),
        phony: false,
    }
}

/// Each player's totals over `turns`, for the players `analyzed`, with what
/// their failed `challenges` lost (which are no turns of theirs).
fn totals(
    turns: &[ReportTurn],
    challenges: &[ReportChallenge],
    analyzed: [bool; 2],
) -> Vec<ReportTotals> {
    (0..2)
        .filter(|seat| analyzed[*seat])
        .map(|seat| {
            let mut totals = ReportTotals {
                player: seat,
                ..ReportTotals::default()
            };
            for turn in turns.iter().filter(|turn| turn.player == seat) {
                totals.turns += 1;
                totals.wpl += turn.wpl;
                totals.eql += turn.eql;
                totals.aeql += turn.aeql;
                totals.mi += turn.mi;
                totals.missed_bingos += usize::from(turn.is_missed_bingo());
                match turn.grade.as_str() {
                    "small" => totals.small += 1,
                    "medium" => totals.medium += 1,
                    "large" => totals.large += 1,
                    _ => {}
                }
            }
            for challenge in challenges
                .iter()
                .filter(|challenge| challenge.player == seat)
            {
                totals.wpl += challenge.wpl;
                totals.eql += challenge.eql;
                totals.aeql += challenge.eql;
                totals.mi += challenge.mi;
                match challenge.grade.as_str() {
                    "small" => totals.small += 1,
                    "medium" => totals.medium += 1,
                    "large" => totals.large += 1,
                    _ => {}
                }
            }
            totals
        })
        .collect()
}

/// The settings Analyze game's results depend on, as a report records
/// them: a report made with others is analyzed again.
pub fn settings_fingerprint(settings: &Settings) -> String {
    // losses=2: endgame turns count their spread lost as equity lost and
    // their result lost as win % lost; losses=3: failed challenges cost
    // their challengers. So a report made before is made again when Analyze
    // game next runs on the game.
    format!(
        "gui losses=3 lexicon={} plies={} seconds={} plays={} infer={} peg-bag={} peg-seconds={} \
         endgame-seconds={} endgame-spread={} rlamc={} rlamc-bag={} rlamc-seconds={} sized={}",
        settings.lexicon,
        settings.plies,
        settings.review_seconds,
        settings
            .play_stages()
            .iter()
            .map(|stage| format!("{}@{}", stage.plays, stage.bag))
            .collect::<Vec<_>>()
            .join(","),
        settings.sim_infer,
        settings.analysis_peg_max_bag,
        settings.analysis_peg_seconds,
        settings.analysis_endgame_seconds,
        settings.analysis_endgame_spread,
        settings.analysis_method.key(),
        settings.analysis_rlamc_bag,
        settings.analysis_rlamc_seconds,
        settings.analysis_sized,
    )
}

/// Where the report of the game in the GCG file at `path` goes: beside it,
/// `round-07.gcg` → `round-07.analysis.json`.
pub fn report_path(gcg_path: &str) -> String {
    let base = gcg_path
        .strip_suffix(".gcg")
        .or_else(|| gcg_path.strip_suffix(".GCG"))
        .unwrap_or(gcg_path);
    format!("{base}.analysis.json")
}

/// The report kept for a game: beside its GCG file when it has one, else
/// in the app's data folder, keyed by the game.
pub fn read_report(gcg_path: Option<&str>, gcg: &str) -> Option<AnalysisReport> {
    let text = gcg_path
        .and_then(|path| crate::platform::read_file(&report_path(path)))
        .or_else(|| crate::platform::load_record(REPORTS, gcg))?;
    let mut report: AnalysisReport = serde_json::from_str(&text).ok()?;
    report.count_endgame_spread();
    Some(report)
}

impl AnalysisReport {
    /// Counts each endgame turn's spread lost as its equity lost, and sizes
    /// a mistake that kept the result by those points as equity lost is
    /// sized, with the totals, as reports made before (or by the engine's
    /// `analyze`) didn't.
    fn count_endgame_spread(&mut self) {
        let mut changed = false;
        for turn in self.turns.iter_mut().filter(|turn| turn.kind == "endgame") {
            let (Some(best), Some(played)) = (turn.best.spread, turn.played.spread) else {
                continue;
            };
            let points = (best - played).max(0);
            let lost = f64::from(points);
            if turn.eql != lost || turn.aeql != lost {
                turn.eql = lost;
                turn.aeql = lost;
                changed = true;
            }
            // A sized mistake that kept the result (no win % lost); an
            // unsized one, or one graded on the result alone, stays.
            let kept_result = turn.wpl <= 0.0;
            let sized = matches!(turn.grade.as_str(), "small" | "medium" | "large");
            if kept_result && sized {
                let grade = endgame_points_grade(points);
                if turn.grade != grade_label(grade) {
                    turn.grade = grade_label(grade).into();
                    turn.mi = grade.mistake_points();
                    changed = true;
                }
            }
        }
        if changed {
            self.totals = totals(&self.turns, &self.challenges, self.analyzed);
        }
    }
}

/// Keeps a game's report beside its GCG file, or where that can't be
/// written (or there is none), in the app's data folder. Returns where it
/// went, when that's a file.
pub fn write_report(gcg_path: Option<&str>, gcg: &str, report: &AnalysisReport) -> Option<String> {
    let text = serde_json::to_string_pretty(report).ok()?;
    if let Some(path) = gcg_path.map(report_path) {
        if crate::platform::write_text_file(&path, &text).is_ok() {
            return Some(path);
        }
    }
    crate::platform::save_record(REPORTS, gcg, &text);
    None
}

impl AppState {
    /// The report of Analyze game's turns `turns` (events) of `record`, from
    /// their kept analyses: complete when every one has one.
    pub fn game_report(
        &self,
        record: &GameRecord,
        turns: &[usize],
        analyzed: [bool; 2],
    ) -> AnalysisReport {
        let events = record.events();
        let settings = self.settings.peek().clone();
        let moves: Vec<usize> = (0..record.event_count())
            .filter(|at| record.analyzed_move(*at).is_some())
            .collect();
        let mut report_turns = Vec::new();
        for &at in turns {
            let Some(turn) = self.report_turn(record, at, &settings) else {
                continue;
            };
            let number = moves
                .iter()
                .position(|played| *played == at)
                .map_or(0, |index| index + 1);
            let player = events.get(at).map_or(0, |event| event.player);
            report_turns.push(ReportTurn {
                turn: number,
                player,
                ..turn
            });
        }
        let complete = report_turns.len() == turns.len();
        let challenges = self.report_challenges(record, analyzed, &settings);
        AnalysisReport {
            version: REPORT_VERSION,
            writer: WRITER.into(),
            gcg: self.saved_path.peek().clone().unwrap_or_default(),
            lexicon: record.lexicon.clone(),
            settings: settings_fingerprint(&settings),
            players: record.players.clone(),
            analyzed,
            totals: totals(&report_turns, &challenges, analyzed),
            turns: report_turns,
            challenges,
            complete,
        }
    }

    /// The failed challenges of `record` by the players `analyzed`, with
    /// their kept costs (challenge_cost.rs).
    fn report_challenges(
        &self,
        record: &GameRecord,
        analyzed: [bool; 2],
        settings: &Settings,
    ) -> Vec<ReportChallenge> {
        let events = record.events();
        (0..events.len())
            .filter(|at| crate::challenge_cost::is_bonus_event(&events, *at))
            .filter(|at| analyzed[graded_player(&events, *at)])
            .filter_map(|at| {
                let cost = self.kept_challenge_cost(record, at)?;
                let grade = challenge_grade(
                    &cost,
                    settings.analysis_endgame_spread,
                    settings.analysis_sized,
                );
                Some(ReportChallenge {
                    event: at,
                    player: graded_player(&events, at),
                    play: cost.play.clone(),
                    points: cost.points,
                    basis: cost.basis.label().into(),
                    bag: cost.bag,
                    win_before: cost.win_before,
                    win_after: cost.win_after,
                    grade: grade_label(grade.grade).into(),
                    wpl: cost.win_lost(),
                    eql: f64::from(cost.points),
                    mi: grade.grade.mistake_points(),
                })
            })
            .collect()
    }

    /// The turn at event `at` as a report has it, from its kept analysis.
    fn report_turn(
        &self,
        record: &GameRecord,
        at: usize,
        settings: &Settings,
    ) -> Option<ReportTurn> {
        let (kind, key, played, bag) = self.turn_slot(record, at)?;
        let analysis: SavedAnalysis = self.saved_analysis(&key)?;
        let position = record.position(at).ok()?;
        let rules = GradeRules {
            spread: position.scores[position.on_turn] - position.scores[1 - position.on_turn],
            bag,
            endgame_spread: settings.analysis_endgame_spread,
            sized: settings.analysis_sized,
            phony: record.analyzed_move(at).is_some_and(|(_, phony)| phony),
        };
        let grade = grade_turn(&analysis.choices, &played, rules)?;
        let best = analysis
            .choices
            .iter()
            .find(|choice| choice.rank.is_some())?;
        let mine = analysis
            .choices
            .iter()
            .find(|choice| choice.mv.key() == played)?;
        // A phony, challenged off or not, graded as challenged off: a sim
        // keeps its move, a solve a pass, which the report shows as the
        // phony, scoring nothing.
        let (made, phony) = record.analyzed_move(at)?;
        let plays = analysis
            .choices
            .iter()
            .filter(|choice| choice.rank.is_some())
            .enumerate()
            .filter(|(index, choice)| *index < REPORT_PLAYS || choice.mv.key() == played)
            .map(|(_, choice)| ReportMove {
                phony: phony && kind == AnalysisKind::Sim && choice.mv.key() == played,
                ..report_move(choice)
            })
            .collect();
        let mut played_move = ReportMove {
            gap: grade.plain_gap,
            ..report_move(mine)
        };
        if phony {
            played_move.phony = true;
            played_move.score = 0;
            if kind != AnalysisKind::Sim {
                played_move.text = made;
            }
        }
        Some(ReportTurn {
            turn: 0,
            event: at,
            player: position.on_turn,
            rack: position.racks[position.on_turn].concat(),
            kind: kind_label(kind).into(),
            bag,
            grade: grade_label(grade.grade).into(),
            wpl: grade.win_lost.unwrap_or(0.0),
            eql: grade.equity_lost.unwrap_or(0.0),
            aeql: grade.adjusted_equity_lost.unwrap_or(0.0),
            mi: grade.grade.mistake_points(),
            missed_bingo: grade.missed_bingo,
            best: report_move(best),
            played: played_move,
            plays,
        })
    }

    /// Reads the report kept for the game shown, so its history shows the
    /// grades of an analysis made before (by the engine's `analyze`, or
    /// Analyze game in an earlier run).
    pub fn load_report_grades(mut self) {
        let grades = self
            .record
            .peek()
            .as_ref()
            .and_then(|record| {
                let path = self.saved_path.peek().clone();
                let report = read_report(path.as_deref(), &record.gcg)?;
                Some(report.grades(record))
            })
            .unwrap_or_default();
        self.report_grades.set(grades);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn play(text: &str, score: i32, phony: bool) -> ReportMove {
        ReportMove {
            text: text.into(),
            score,
            phony,
            ..ReportMove::default()
        }
    }

    #[test]
    fn a_phony_scores_nothing_and_an_exchange_or_pass_shows_no_score() {
        assert_eq!(play("8D RETAINS", 74, false).shown_score(), Some(74));
        // The app's report flags a phony; the engine's marks it with a *.
        let flagged = play("8D QI", 22, true);
        assert!(flagged.is_phony());
        assert_eq!(flagged.shown_score(), Some(0));
        let starred = play("8D QAT*", 0, false);
        assert!(starred.is_phony());
        assert_eq!(starred.shown_text(), "8D QAT");
        assert_eq!(starred.shown_score(), Some(0));
        assert_eq!(play("exch ABC", 0, false).shown_score(), None);
        assert_eq!(play("-ABC", 0, false).shown_score(), None);
        assert_eq!(play("pass", 0, false).shown_score(), None);
        // The engine's phony is the same play as its move in the list.
        assert!(play("8D QAT", 24, false).is_play_made(&starred));
        assert!(!play("8D QI", 22, false).is_play_made(&starred));
    }

    #[test]
    fn an_endgame_turns_spread_lost_counts_as_its_equity_lost() {
        let spread = |value: i32| ReportMove {
            spread: Some(value),
            ..play("8D QI", 22, false)
        };
        let sim = ReportTurn {
            kind: "sim".into(),
            eql: 3.0,
            aeql: 4.0,
            ..ReportTurn::default()
        };
        let endgame = ReportTurn {
            kind: "endgame".into(),
            grade: "small".into(),
            best: spread(20),
            played: spread(12),
            ..ReportTurn::default()
        };
        let mut report = AnalysisReport {
            analyzed: [true, false],
            turns: vec![sim, endgame],
            ..AnalysisReport::default()
        };
        report.count_endgame_spread();
        assert_eq!((report.turns[1].eql, report.turns[1].aeql), (8.0, 8.0));
        assert_eq!(report.totals.len(), 1);
        assert_eq!((report.totals[0].eql, report.totals[0].aeql), (11.0, 12.0));
        let grade = report.turns[1].grade().unwrap();
        assert_eq!(grade.equity_lost, Some(8.0));
        assert_eq!(grade.adjusted_equity_lost, Some(8.0));
    }

    #[test]
    fn an_endgame_mistake_that_kept_the_result_is_sized_by_its_points() {
        let spread = |value: i32| ReportMove {
            spread: Some(value),
            ..play("8D QI", 22, false)
        };
        let turn = |grade: &str, best: i32, played: i32, wpl: f64| ReportTurn {
            kind: "endgame".into(),
            grade: grade.into(),
            mi: 1.0,
            wpl,
            best: spread(best),
            played: spread(played),
            ..ReportTurn::default()
        };
        let mut report = AnalysisReport {
            analyzed: [true, false],
            turns: vec![
                // 10 points lost, the result kept: an inaccuracy by the
                // limits before, a mistake now (over 7 points, 3% win).
                turn("small", 40, 30, 0.0),
                // The result lost: still a blunder.
                turn("large", 5, -5, 100.0),
                // Unsized, or graded on the result: kept.
                turn("mistake", 40, 20, 0.0),
                turn("optimal", 40, 20, 0.0),
            ],
            ..AnalysisReport::default()
        };
        report.count_endgame_spread();
        let grades: Vec<&str> = report
            .turns
            .iter()
            .map(|turn| turn.grade.as_str())
            .collect();
        assert_eq!(grades, ["medium", "large", "mistake", "optimal"]);
        assert_eq!(report.turns[0].mi, Grade::Medium.mistake_points());
        assert_eq!(report.totals[0].medium, 1);
        assert_eq!(report.totals[0].large, 1);
    }

    #[test]
    fn a_reports_moves_say_whether_a_bingo_was_missed() {
        assert_eq!(tiles_placed("8D RETAINS"), Some(7));
        assert_eq!(tiles_placed("H1 RE(T)AINS"), Some(6));
        assert_eq!(tiles_placed("8D RET(AINS)"), Some(3));
        assert_eq!(tiles_placed("8D [CH]ABOLAS"), Some(7));
        assert_eq!(tiles_placed("exch AEI"), None);
        assert_eq!(tiles_placed("pass"), None);
        let turn = |best: &str, played: &str| ReportTurn {
            best: ReportMove {
                text: best.into(),
                ..ReportMove::default()
            },
            played: ReportMove {
                text: played.into(),
                ..ReportMove::default()
            },
            ..ReportTurn::default()
        };
        assert!(turn("8D RETAINS", "8D TRAINS").is_missed_bingo());
        assert!(turn("8D RETAINS", "exch AEI").is_missed_bingo());
        assert!(!turn("8D RETAINS", "H8 NASTIER").is_missed_bingo());
        assert!(!turn("8D TRAINS", "8D TRAIN").is_missed_bingo());
    }

    #[test]
    fn a_report_beside_its_game_takes_the_games_name() {
        assert_eq!(
            report_path("/games/round-07.gcg"),
            "/games/round-07.analysis.json"
        );
        assert_eq!(report_path("round-07"), "round-07.analysis.json");
    }

    #[test]
    fn the_engines_report_reads_and_is_reused_only_with_its_settings() {
        let text = r#"{"version":1,"writer":"magpie","gcg":"t.gcg","lexicon":"CSW21",
            "settings":"-plies 0","players":["Tim","Josh"],"analyzed":[true,false],
            "turns":[{"turn":1,"event":0,"player":0,"rack":"AEITW","kind":"sim","bag":88,
              "grade":"small","wpl":1.5,"eql":3.0,"aeql":3.0,"mi":0.2,
              "best":{"move":"8D WAITE","score":24,"equity":15.2,"win":51.0,"rank":1},
              "played":{"move":"8H TAWIE","score":18,"equity":12.2,"win":49.5,"rank":2},
              "plays":[{"move":"8D WAITE","score":24,"equity":15.2,"rank":1}]}],
            "totals":[{"player":0,"turns":1,"wpl":1.5,"eql":3.0,"aeql":3.0,
              "small":1,"medium":0,"large":0,"mi":0.2}],"complete":true}"#;
        let report: AnalysisReport = serde_json::from_str(text).unwrap();
        assert!(report.reusable("-plies 0", [true, false]));
        assert!(!report.reusable("-plies 2", [true, false]));
        assert!(!report.reusable("-plies 0", [true, true]));
        let grade = report.turns[0].grade().unwrap();
        assert_eq!(grade.grade, Grade::Small);
        assert_eq!(grade.best, "8D WAITE");
        assert_eq!(grade.win_lost, Some(1.5));
        let totals = totals(&report.turns, &report.challenges, report.analyzed);
        assert_eq!(totals, report.totals);
    }

    /// A failed challenge adds its losses and its mistake to its
    /// challenger's totals, and no turn; its grade reads back as it went.
    #[test]
    fn a_failed_challenge_counts_in_its_challengers_totals() {
        let challenge = ReportChallenge {
            event: 5,
            player: 1,
            play: "8D QI".into(),
            points: 5,
            basis: "table".into(),
            bag: 40,
            win_before: 50.0,
            win_after: 45.0,
            grade: "medium".into(),
            wpl: 5.0,
            eql: 5.0,
            mi: 0.5,
        };
        let totals = totals(&[], std::slice::from_ref(&challenge), [true, true]);
        assert_eq!(totals[1].turns, 0);
        assert_eq!(totals[1].wpl, 5.0);
        assert_eq!(totals[1].aeql, 5.0);
        assert_eq!(totals[1].medium, 1);
        assert_eq!(totals[1].mi, 0.5);
        assert_eq!(totals[0].wpl, 0.0);
        let grade = challenge.grade().unwrap();
        assert_eq!(grade.grade, Grade::Medium);
        assert_eq!(grade.played, "challenging 8D QI");
        assert_eq!(grade.win_lost, Some(5.0));
        assert_eq!(grade.kind, AnalysisKind::Sim);
    }
}
