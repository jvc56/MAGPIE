//! Game analysis (Analyze game): every turn with a recorded move and rack
//! analyzed in order, each at its own position so the view stays where the
//! user leaves it, and each turn's move graded against the best. The
//! analysis of a turn is kept as the turn's own (review.rs), so its grade
//! comes back after a restart. The grades' thresholds are the engine's
//! (`src/impl/analyze.c`, `compute_mistake_size`), with best, strong and
//! brilliant added.

use crate::review::{slot, SavedAnalysis};
use crate::state::{snapshot_choices, AnalysisKind, AppState, Choice, SimStatus};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    move_key, AnalysisEvent, AnalysisRequest, EndgameParams, GameRecord, MoveKey, PegParams,
    SimParams,
};
use magpie_client::AnalysisHandle;

/// Win % lost at which a move is an inaccuracy, a mistake and a blunder
/// (analyze.c's MISTAKE_WPL_SMALL_MIN, _MEDIUM_MIN and _LARGE_MIN).
const WIN_INACCURACY: f64 = 0.5;
const WIN_MISTAKE: f64 = 3.0;
const WIN_BLUNDER: f64 = 7.0;
/// Win % lost under which a move is as good as the best: within the sim's
/// noise.
const WIN_TIED: f64 = 0.1;
/// How far ahead of the second best the best play must be, in win %, to be
/// brilliant, and how far down the static ranking it must start.
const BRILLIANT_MARGIN: f64 = 3.0;
const BRILLIANT_STATIC_RANK: usize = 3;
/// With both moves' win chances past these, the game is decided and equity
/// lost grades the move instead: points at which it is an inaccuracy, a
/// mistake and a blunder.
const DECIDED_HIGH: f64 = 99.0;
const DECIDED_LOW: f64 = 1.0;
const EQUITY_INACCURACY: f64 = 3.0;
const EQUITY_MISTAKE: f64 = 8.0;
const EQUITY_BLUNDER: f64 = 15.0;
/// Endgame spread lost at which a move is an inaccuracy, a mistake and a
/// blunder; a move that changes the result is a blunder however few points
/// it costs.
const SPREAD_INACCURACY: i32 = 1;
const SPREAD_MISTAKE: i32 = 5;
const SPREAD_BLUNDER: i32 = 15;

/// How good a move was, best first.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub enum Grade {
    Brilliant,
    Best,
    Strong,
    Inaccuracy,
    Mistake,
    Blunder,
}

impl Grade {
    pub const ALL: [Grade; 6] = [
        Grade::Brilliant,
        Grade::Best,
        Grade::Strong,
        Grade::Inaccuracy,
        Grade::Mistake,
        Grade::Blunder,
    ];

    pub fn name(self) -> &'static str {
        match self {
            Grade::Brilliant => "Brilliant",
            Grade::Best => "Best",
            Grade::Strong => "Strong",
            Grade::Inaccuracy => "Inaccuracy",
            Grade::Mistake => "Mistake",
            Grade::Blunder => "Blunder",
        }
    }

    /// Its mark, as chess annotators write them.
    pub fn icon(self) -> &'static str {
        match self {
            Grade::Brilliant => "!!",
            Grade::Best => "★",
            Grade::Strong => "✓",
            Grade::Inaccuracy => "?!",
            Grade::Mistake => "?",
            Grade::Blunder => "??",
        }
    }

    /// Its class in main.css, which gives its color.
    pub fn class(self) -> &'static str {
        match self {
            Grade::Brilliant => "grade-brilliant",
            Grade::Best => "grade-best",
            Grade::Strong => "grade-strong",
            Grade::Inaccuracy => "grade-inaccuracy",
            Grade::Mistake => "grade-mistake",
            Grade::Blunder => "grade-blunder",
        }
    }

    /// Whether the move lost something worth looking at.
    pub fn is_error(self) -> bool {
        self >= Grade::Inaccuracy
    }
}

/// A turn's move, graded against the best one its analysis found.
#[derive(Clone, Debug, PartialEq)]
pub struct TurnGrade {
    pub grade: Grade,
    pub kind: AnalysisKind,
    /// The move played, and the best, as players write them.
    pub played: String,
    pub best: String,
    /// Their win chances, in percent, when the analysis has them (sims,
    /// pre-endgames).
    pub played_win: Option<f64>,
    pub best_win: Option<f64>,
    /// Win % lost, equity lost (points), and for an endgame spread lost.
    pub win_lost: Option<f64>,
    pub equity_lost: Option<f64>,
    pub spread_lost: Option<i32>,
}

impl TurnGrade {
    /// What the move lost, as the history's hover and the turn list say it.
    pub fn loss_text(&self) -> String {
        if let Some(spread) = self.spread_lost {
            return match spread {
                0 => "no spread lost".into(),
                spread => format!("{spread} spread lost"),
            };
        }
        match (self.win_lost, self.equity_lost) {
            (Some(win), Some(equity)) => format!("{win:.1}% win, {equity:.1} equity lost"),
            (Some(win), None) => format!("{win:.1}% win lost"),
            (None, Some(equity)) => format!("{equity:.1} equity lost"),
            (None, None) => String::new(),
        }
    }

    /// The hover text: "Mistake: lost 4.2% win. Best was 8D RETAINS (61.5%)".
    pub fn summary(&self) -> String {
        let name = self.grade.name();
        if self.grade <= Grade::Best {
            return format!("{name}: {} was the best move", self.played);
        }
        let best = match self.best_win {
            Some(win) => format!("{} ({win:.1}%)", self.best),
            None => self.best.clone(),
        };
        format!("{name}: {}. Best was {best}", self.loss_text())
    }
}

/// Grades the move `played` by a turn's analysis, `choices` (best first),
/// with `spread` the mover's lead before it (for an endgame's result).
/// `None` when the analysis doesn't have the move.
pub fn grade_turn(choices: &[Choice], played: &MoveKey, spread: i32) -> Option<TurnGrade> {
    let ranked: Vec<&Choice> = choices
        .iter()
        .filter(|choice| choice.rank.is_some())
        .collect();
    let best = *ranked.first()?;
    let mine = choices.iter().find(|choice| &choice.mv.key() == played)?;
    let is_best = &best.mv.key() == played;
    let base = |grade: Grade, kind: AnalysisKind| TurnGrade {
        grade,
        kind,
        played: mine.mv.text.clone(),
        best: best.mv.text.clone(),
        played_win: mine.win_pct,
        best_win: best.win_pct,
        win_lost: None,
        equity_lost: None,
        spread_lost: None,
    };
    // An endgame: spread lost, and whether the result changed.
    if let (Some(best_line), Some(my_line)) = (&best.endgame, &mine.endgame) {
        let lost = (best_line.value - my_line.value).max(0);
        let result = |value: i32| (spread + value).signum();
        let grade = if is_best || lost == 0 {
            Grade::Best
        } else if result(best_line.value) != result(my_line.value) || lost >= SPREAD_BLUNDER {
            Grade::Blunder
        } else if lost >= SPREAD_MISTAKE {
            Grade::Mistake
        } else if lost >= SPREAD_INACCURACY {
            Grade::Inaccuracy
        } else {
            Grade::Strong
        };
        return Some(TurnGrade {
            spread_lost: Some(lost),
            ..base(grade, AnalysisKind::Endgame)
        });
    }
    let kind = if best.peg.is_some() {
        AnalysisKind::Peg
    } else {
        AnalysisKind::Sim
    };
    let (Some(best_win), Some(my_win)) = (best.win_pct, mine.win_pct) else {
        return None;
    };
    let win_lost = (best_win - my_win).max(0.0);
    let equity_lost = match (best.sim_equity, mine.sim_equity) {
        (Some(best_equity), Some(my_equity)) => Some((best_equity - my_equity).max(0.0)),
        _ => None,
    };
    let decided = (best_win >= DECIDED_HIGH && my_win >= DECIDED_HIGH)
        || (best_win <= DECIDED_LOW && my_win <= DECIDED_LOW);
    let grade = if is_best || win_lost < WIN_TIED {
        if is_best && brilliant(&ranked, best_win) {
            Grade::Brilliant
        } else {
            Grade::Best
        }
    } else if let (true, Some(equity)) = (decided, equity_lost) {
        if equity >= EQUITY_BLUNDER {
            Grade::Blunder
        } else if equity >= EQUITY_MISTAKE {
            Grade::Mistake
        } else if equity >= EQUITY_INACCURACY {
            Grade::Inaccuracy
        } else {
            Grade::Strong
        }
    } else if win_lost >= WIN_BLUNDER {
        Grade::Blunder
    } else if win_lost >= WIN_MISTAKE {
        Grade::Mistake
    } else if win_lost >= WIN_INACCURACY {
        Grade::Inaccuracy
    } else {
        Grade::Strong
    };
    Some(TurnGrade {
        win_lost: Some(win_lost),
        equity_lost,
        ..base(grade, kind)
    })
}

/// Whether the best play, played, was brilliant: well ahead of the second
/// best, and not among the plays static equity ranks highest.
fn brilliant(ranked: &[&Choice], best_win: f64) -> bool {
    let Some(second) = ranked.get(1).and_then(|choice| choice.win_pct) else {
        return false;
    };
    if best_win - second < BRILLIANT_MARGIN {
        return false;
    }
    let best_equity = ranked[0].mv.equity;
    let above = ranked
        .iter()
        .filter(|choice| choice.mv.equity > best_equity)
        .count();
    above >= BRILLIANT_STATIC_RANK
}

/// Where Analyze game stands: the turns still to analyze, the one being
/// analyzed, and those that couldn't be.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct GameAnalysisQueue {
    pub queued: Vec<usize>,
    pub running: Option<usize>,
    pub failed: Vec<usize>,
}

/// What the history shows beside a turn.
#[derive(Clone, Debug, PartialEq)]
pub enum TurnStatus {
    Queued,
    Running,
    Failed,
    Graded(TurnGrade),
}

/// A turn's analysis request, its kind, and the key it is kept under.
struct TurnRequest {
    kind: AnalysisKind,
    key: String,
    request: AnalysisRequest,
}

impl AppState {
    /// The kind of search a turn needs, and its key: by the tiles left in
    /// the bag with the rack recorded there. `None` without a recorded rack
    /// and move, or the distribution.
    fn turn_slot(&self, record: &GameRecord, at: usize) -> Option<(AnalysisKind, String, MoveKey)> {
        let played = record.played_move(at)?;
        let position = record.position(at).ok()?;
        let rack = position.racks[position.on_turn].clone();
        if rack.is_empty() {
            return None;
        }
        let distribution = self.distribution.read().clone()?;
        let unseen: u32 = distribution
            .unseen(&position, &rack)
            .iter()
            .map(|(_, count)| count)
            .sum();
        let kind = match unseen.saturating_sub(7) {
            0 => AnalysisKind::Endgame,
            1..=4 => AnalysisKind::Peg,
            _ => AnalysisKind::Sim,
        };
        let mut letters = rack;
        letters.sort();
        let cgp = &record.positions.get(at)?.cgp;
        let slot = slot(kind, &self.settings.read());
        // Spoilers shown: the played move is part of a game's analysis.
        let key = format!("{}|{cgp}|{}|{slot}|", record.lexicon, letters.concat());
        Some((kind, key, move_key(&position, &played)?))
    }

    /// The grade of the move played at event `at`, from the turn's kept
    /// analysis, once one has run for it since the app started: Analyze
    /// game, or the turn's own.
    pub fn turn_grade(&self, at: usize) -> Option<TurnGrade> {
        let record = self.record.read();
        let record = record.as_ref()?;
        let (_, key, played) = self.turn_slot(record, at)?;
        if !self.ran_analyses.read().contains(&key) {
            return None;
        }
        let saved = self.saved.read();
        let analysis = saved.get(&key)?;
        let position = record.position(at).ok()?;
        let spread = position.scores[position.on_turn] - position.scores[1 - position.on_turn];
        grade_turn(&analysis.choices, &played, spread)
    }

    /// What the history shows beside the move at event `at`.
    pub fn turn_status(&self, at: usize) -> Option<TurnStatus> {
        {
            let queue = self.game_analysis.read();
            if queue.running == Some(at) {
                return Some(TurnStatus::Running);
            }
            if queue.queued.contains(&at) {
                return Some(TurnStatus::Queued);
            }
            if queue.failed.contains(&at) {
                return Some(TurnStatus::Failed);
            }
        }
        self.turn_grade(at).map(TurnStatus::Graded)
    }

    /// The search Analyze game runs at event `at`: sims stop after the
    /// review's seconds per turn; solves keep their own limits, but a
    /// pre-endgame solve with none, which can take many minutes, stops
    /// after the review's seconds too.
    fn turn_request(&self, record: &GameRecord, at: usize) -> Option<TurnRequest> {
        let (kind, key, _) = self.turn_slot(record, at)?;
        let position = record.position(at).ok()?;
        let rack = Some(position.racks[position.on_turn].concat());
        let played = record.played_move(at);
        let settings = self.settings.read().clone();
        let request = match kind {
            AnalysisKind::Endgame => AnalysisRequest::Endgame(EndgameParams {
                plies: settings.endgame_plies.clamp(1, 25),
                lines: settings.endgame_lines.clamp(1, 10),
                seconds: settings.endgame_seconds,
                rack,
                played,
                moves: Vec::new(),
                options: settings.engine_options(kind),
            }),
            AnalysisKind::Peg => AnalysisRequest::Peg(PegParams {
                seconds: match settings.peg_seconds {
                    0 => settings.review_seconds.max(1),
                    seconds => seconds,
                },
                rack,
                played,
                options: settings.engine_options(kind),
                ..PegParams::default()
            }),
            _ => AnalysisRequest::Sim(SimParams {
                plies: settings.plies,
                seconds: settings.review_seconds.max(1),
                num_plays: settings.num_plays,
                seed: crate::state::next_seed(self.sim_seed),
                rack,
                inference: Some(settings.sim_infer),
                played,
                time_limit_includes_inference: true,
                options: settings.engine_options(AnalysisKind::Sim),
                ..SimParams::default()
            }),
        };
        Some(TurnRequest { kind, key, request })
    }

    /// Analyzes every turn with a recorded move and rack that has no
    /// analysis kept, in order, each at its own position: the turn shown
    /// stays, and can change meanwhile. Each turn's grade shows as it is
    /// done.
    pub fn analyze_game(mut self) {
        if self.review.read().is_some() || self.session().is_some() {
            return;
        }
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        if self.distribution.read().is_none() {
            self.report("The letter distribution isn't loaded yet: try again in a moment.");
            return;
        }
        let turns: Vec<usize> = (0..record.event_count())
            .filter(|at| record.played_move(*at).is_some())
            .collect();
        let todo: Vec<usize> = turns
            .iter()
            .copied()
            .filter(|at| {
                self.turn_slot(&record, *at)
                    .is_some_and(|(_, key, _)| !self.saved.read().contains_key(&key))
            })
            .collect();
        // The turns analyzed before count as run now, and grade too.
        let kept: Vec<String> = turns
            .iter()
            .filter_map(|at| self.turn_slot(&record, *at).map(|(_, key, _)| key))
            .filter(|key| self.saved.read().contains_key(key))
            .collect();
        self.ran_analyses.write().extend(kept);
        self.stop_analysis();
        let total = turns.len();
        let already = total - todo.len();
        self.review.set(Some(crate::review::ReviewProgress {
            done: already,
            total,
            failed: 0,
        }));
        self.game_analysis.set(GameAnalysisQueue {
            queued: todo.clone(),
            running: None,
            failed: Vec::new(),
        });
        spawn_forever(async move {
            let mut failed = 0;
            for (step, at) in todo.into_iter().enumerate() {
                let same_game = self
                    .record
                    .read()
                    .as_ref()
                    .is_some_and(|shown| shown.gcg == record.gcg);
                if self.review.read().is_none() || !same_game {
                    break;
                }
                {
                    let mut queue = self.game_analysis.write();
                    queue.queued.retain(|queued| *queued != at);
                    queue.running = Some(at);
                }
                self.review.set(Some(crate::review::ReviewProgress {
                    done: already + step,
                    total,
                    failed,
                }));
                let analyzed = match self.turn_request(&record, at) {
                    Some(turn) => {
                        self.heat_source.set(None);
                        let handle = std::rc::Rc::new(engine.analyze(&record, at, &turn.request));
                        self.review_handle.set(Some(std::rc::Rc::clone(&handle)));
                        let result = follow_turn(handle).await;
                        self.review_handle.set(None);
                        match result {
                            Some((choices, status)) if !choices.is_empty() => {
                                let analysis = SavedAnalysis {
                                    choices,
                                    status: SimStatus {
                                        kind: turn.kind,
                                        ..status
                                    },
                                    inference: None,
                                };
                                crate::persist::save_analysis(&turn.key, &analysis);
                                self.ran_analyses.write().insert(turn.key.clone());
                                self.saved.write().insert(turn.key, analysis);
                                true
                            }
                            _ => false,
                        }
                    }
                    None => false,
                };
                self.game_analysis.write().running = None;
                if !analyzed && self.review.read().is_some() {
                    failed += 1;
                    self.game_analysis.write().failed.push(at);
                }
            }
            let completed = self.review.read().is_some();
            self.review.set(None);
            {
                let mut queue = self.game_analysis.write();
                queue.queued.clear();
                queue.running = None;
            }
            // The turn shown gets its analysis, now kept.
            if !self.has_results() {
                self.restore_saved();
            }
            match (completed, failed) {
                (false, _) => self.note("Analysis stopped."),
                (true, 0) => self.note("Analysis complete: every turn is graded."),
                (true, failed) => self.warn(format!(
                    "Analysis complete; {failed} turns could not be analyzed."
                )),
            }
        });
    }

    /// Stops Analyze game, keeping the grades done.
    pub fn stop_review(mut self) {
        self.review.set(None);
        if let Some(handle) = self.review_handle.read().as_ref() {
            handle.stop();
        }
        self.game_analysis.write().queued.clear();
        self.stop_analysis();
    }
}

/// Follows a turn's analysis to its end: its ranked choices and how it
/// ended, or `None` without results.
async fn follow_turn(handle: std::rc::Rc<AnalysisHandle>) -> Option<(Vec<Choice>, SimStatus)> {
    let events = handle.events();
    while let Ok(event) = events.recv().await {
        let (snapshot, ended) = match event {
            AnalysisEvent::Finished(result) => (result.snapshot, "finished"),
            AnalysisEvent::Stopped(Some(result)) => (result.snapshot, "stopped"),
            AnalysisEvent::Stopped(None) | AnalysisEvent::Failed(_) => return None,
            _ => continue,
        };
        let choices = snapshot_choices(&snapshot);
        let mut status = SimStatus {
            iterations: snapshot.iterations,
            seconds: snapshot.seconds,
            ..SimStatus::default()
        };
        if let Some(endgame) = &snapshot.endgame {
            status.depth = endgame.depth;
            status.searched_out = endgame.status == "finished";
            status.elapsed = endgame.elapsed;
        }
        if let Some(peg) = &snapshot.peg {
            status.depth = peg.depth;
            status.stage = peg.stage;
            status.completed = peg.completed;
            status.total = peg.total;
            status.searched_out = peg.done;
        }
        status.ended = Some(ended.to_string());
        return Some((choices, status));
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::state::EndgameChoice;
    use magpie_client::types::{Direction, Move, MoveKind};

    fn play(text: &str, equity: f64, win: f64, rank: usize) -> Choice {
        Choice {
            mv: Move {
                text: text.into(),
                ucgi: text.into(),
                kind: MoveKind::Place,
                score: 0,
                equity,
                leave: String::new(),
                row: Some(7),
                // Each play on squares of its own: its own key.
                col: Some(rank as u8),
                dir: Some(Direction::Horizontal),
                tiles: text.chars().map(|c| c.to_string()).collect(),
            },
            rank: Some(rank),
            win_pct: Some(win),
            sim_equity: Some(win),
            rollouts: 100,
            plies: Vec::new(),
            endgame: None,
            peg: None,
        }
    }

    fn grade_of(choices: &[Choice], played: usize) -> Grade {
        let key = choices[played].mv.key();
        grade_turn(choices, &key, 0).unwrap().grade
    }

    #[test]
    fn win_lost_grades_the_move() {
        let choices = vec![
            play("A", 30.0, 60.0, 1),
            play("B", 29.0, 59.8, 2),
            play("C", 28.0, 58.0, 3),
            play("D", 27.0, 55.0, 4),
            play("E", 26.0, 50.0, 5),
        ];
        assert_eq!(grade_of(&choices, 0), Grade::Best);
        assert_eq!(grade_of(&choices, 1), Grade::Strong);
        assert_eq!(grade_of(&choices, 2), Grade::Inaccuracy);
        assert_eq!(grade_of(&choices, 3), Grade::Mistake);
        assert_eq!(grade_of(&choices, 4), Grade::Blunder);
    }

    #[test]
    fn a_best_play_far_ahead_and_low_in_static_equity_is_brilliant() {
        let choices = vec![
            play("A", 10.0, 70.0, 1),
            play("B", 40.0, 60.0, 2),
            play("C", 35.0, 59.0, 3),
            play("D", 30.0, 58.0, 4),
        ];
        assert_eq!(grade_of(&choices, 0), Grade::Brilliant);
        // The static favourite, as far ahead, is only best.
        let obvious = vec![play("A", 50.0, 70.0, 1), play("B", 40.0, 60.0, 2)];
        assert_eq!(grade_of(&obvious, 0), Grade::Best);
    }

    #[test]
    fn a_decided_game_grades_by_equity() {
        let mut choices = vec![play("A", 30.0, 99.9, 1), play("B", 29.0, 99.5, 2)];
        choices[0].sim_equity = Some(40.0);
        choices[1].sim_equity = Some(20.0);
        assert_eq!(grade_of(&choices, 1), Grade::Blunder);
        choices[1].sim_equity = Some(35.0);
        assert_eq!(grade_of(&choices, 1), Grade::Inaccuracy);
    }

    #[test]
    fn an_endgame_grades_by_spread_and_result() {
        let line = |value| EndgameChoice {
            value,
            line: Vec::new(),
            exact: 0,
            depth: 0,
            provisional: false,
        };
        let mut best = play("A", 0.0, 0.0, 1);
        best.win_pct = None;
        best.endgame = Some(line(10));
        let mut close = play("B", 0.0, 0.0, 2);
        close.win_pct = None;
        close.endgame = Some(line(7));
        let mut losing = play("C", 0.0, 0.0, 3);
        losing.win_pct = None;
        losing.endgame = Some(line(-2));
        let choices = vec![best, close, losing];
        let grade = |index: usize, spread: i32| {
            grade_turn(&choices, &choices[index].mv.key(), spread)
                .unwrap()
                .grade
        };
        assert_eq!(grade(0, 0), Grade::Best);
        assert_eq!(grade(1, 0), Grade::Inaccuracy);
        // From 0, C loses the game that A wins.
        assert_eq!(grade(2, 0), Grade::Blunder);
        // Far ahead, C still wins: graded by the 12 points it costs.
        assert_eq!(grade(2, 100), Grade::Mistake);
    }
}
