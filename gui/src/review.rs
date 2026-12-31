//! Game review (D18): each turn's analysis kept for when you come back to
//! it, the played move's rank and what it lost, analysis on going to a
//! turn, and Analyze game, which analyzes every turn in order.

use crate::state::{AnalysisKind, AppState, Choice, Settings, SimStatus};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    move_key, split_letters, GameRecord, Inference, MoveKey, SimAdjustment,
};
use serde::{Deserialize, Serialize};

/// The slot static rankings (Generate choices) are kept in.
pub const GENERATE_SLOT: &str = "generate";

/// What going to a turn does when it has no analysis kept (D18).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum AutoAnalyze {
    #[default]
    Off,
    /// Generate choices: a quick static ranking.
    Generate,
    /// Simulate, or solve the pre-endgame or endgame.
    Search,
}

/// A turn's analysis, kept for when you come back to it: an inference's
/// is what it found, and no choices.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct SavedAnalysis {
    pub choices: Vec<Choice>,
    pub status: SimStatus,
    #[serde(default)]
    pub inference: Option<Inference>,
    /// Run at the turn, by the user, rather than by Analyze game. One kept
    /// before this was marked counts as Analyze game's.
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub own: bool,
}

/// How many of a sim's plays are saved, best first: the rest, never or
/// barely simmed, are generated again by Moves or a rerun.
pub const KEPT_SIM_PLAYS: usize = 30;

impl SavedAnalysis {
    /// A sim's best `KEPT_SIM_PLAYS` plays, and the move played (to grade
    /// it) wherever it ranked; any other analysis whole.
    pub fn trimmed(mut self, played: Option<&MoveKey>) -> SavedAnalysis {
        if self.status.kind == AnalysisKind::Sim && self.choices.len() > KEPT_SIM_PLAYS {
            let mut index = 0;
            self.choices.retain(|choice| {
                index += 1;
                index <= KEPT_SIM_PLAYS || played.is_some_and(|played| &choice.mv.key() == played)
            });
        }
        self
    }
}

/// The most sim plies a kept sim is looked for at.
const MOST_SIM_PLIES: u32 = 10;

/// Where Analyze game is.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ReviewProgress {
    /// Turns analyzed (or found analyzed), of those to analyze.
    pub done: usize,
    pub total: usize,
    pub failed: usize,
}

/// The move played at the turn shown, as review compares it.
#[derive(Clone, Debug, PartialEq)]
pub struct Played {
    /// As the engine reads it: `8D RETAINS`, `ex ABC`, `pass`.
    pub text: String,
    pub key: MoveKey,
}

/// What marks an analysis key whose analysis was made with edited scores.
const SCORES_MARK: &str = "|scores=";

/// What ends a turn's analysis key when it was made with spoilers hidden.
pub(crate) const SPOILERS_HIDDEN: &str = "hidden";

/// The slot of a pre-endgame solve for exact spreads.
const PEG_SPREAD_SLOT: &str = "pegspread";

/// The key a turn's pre-endgame solve for exact spreads is kept under, from
/// `key`, the one its solve by win % is.
pub(crate) fn peg_spread_key(key: &str) -> Option<String> {
    let turn = key.strip_suffix("|peg|")?;
    Some(format!("{turn}|{PEG_SPREAD_SLOT}|"))
}

/// The slot an analysis of `kind` is kept in: a sim's depends on its
/// plies, and a pre-endgame solve's on whether it solves for exact spreads.
pub fn slot(kind: AnalysisKind, settings: &Settings) -> String {
    match kind {
        AnalysisKind::Peg if !settings.peg_ignore_spread => PEG_SPREAD_SLOT.into(),
        _ => slot_name(kind, settings.plies),
    }
}

/// The slot Analyze game keeps a turn's analysis of `kind` in: a sim's
/// depends on its plies; its pre-endgame solves rank by win %.
pub fn analysis_slot(kind: AnalysisKind, settings: &Settings) -> String {
    slot_name(kind, settings.plies)
}

/// The slot an analysis of `kind` is kept in, a sim's at `plies`.
fn slot_name(kind: AnalysisKind, plies: u32) -> String {
    match kind {
        AnalysisKind::Sim => format!("sim{plies}"),
        AnalysisKind::Endgame => "endgame".into(),
        AnalysisKind::Peg => "peg".into(),
        AnalysisKind::Infer => "infer".into(),
    }
}

impl AppState {
    /// The key the analysis of the turn shown is kept under, in `slot`: the
    /// lexicon, the position, the rack in order (but not for an inference,
    /// which doesn't use it), and whether spoilers are hidden (a hidden
    /// played move isn't in the analysis).
    pub fn analysis_key(&self, slot: &str) -> Option<String> {
        self.analysis_key_at(*self.cursor.read(), slot)
    }

    /// `analysis_key` at event `at` rather than the cursor. The rack, the
    /// opponent's tiles and edited scores are the turn shown's, so only an
    /// inference's key, which takes none of them, is right at another turn.
    pub fn analysis_key_at(&self, at: usize, slot: &str) -> Option<String> {
        let record = self.record.read();
        let record = record.as_ref()?;
        let cgp = &record.positions.get(at)?.cgp;
        let rack = if slot == slot_name(AnalysisKind::Infer, 0) {
            String::new()
        } else {
            let mut letters = split_letters(&self.rack.read());
            letters.sort();
            letters.concat()
        };
        let hidden = if self.settings.read().hide_spoilers {
            SPOILERS_HIDDEN
        } else {
            ""
        };
        // The opponent's tiles, when typed in place of those the record
        // knows, for a sim or pre-endgame solve.
        let opponent = if slot.starts_with("sim") || slot.starts_with("peg") {
            self.opponent_rack_override()
                .map(|rack| format!("|opp={rack}"))
                .unwrap_or_default()
        } else {
            String::new()
        };
        // Scores edited for a what-if, for the analyses they change: a
        // sim, endgame or pre-endgame solve (score_edit.rs).
        let scores = if slot.starts_with("sim") || slot.starts_with("peg") || slot == "endgame" {
            self.edited_scores()
                .map(|[first, second]| format!("{SCORES_MARK}{first}/{second}"))
                .unwrap_or_default()
        } else {
            String::new()
        };
        Some(format!(
            "{}|{cgp}|{rack}|{slot}|{hidden}{opponent}{scores}",
            record.rules_key()
        ))
    }

    /// Keeps the choices shown, and how they were found, under `key`.
    pub(crate) fn save_analysis(mut self, key: String) {
        let choices = self.choices.read().clone();
        let mut status = self.sim.read().clone();
        // An inference's own, or the one a sim inferred first, kept with
        // the sim for the Infer tab.
        let inference = if status.kind == AnalysisKind::Infer || status.infers {
            self.inference.read().clone()
        } else {
            None
        };
        if choices.is_empty() && inference.is_none() {
            return;
        }
        status.running = false;
        status.paused = false;
        let played = self.played().map(|played| played.key);
        let analysis = SavedAnalysis {
            choices,
            status,
            inference,
            own: true,
        }
        .trimmed(played.as_ref());
        // A what-if's results last the run, as its edited scores do.
        if !key.contains(SCORES_MARK) {
            crate::persist::save_analysis(&key, &analysis);
        }
        self.ran_analyses.write().insert(key.clone());
        self.saved.write().insert(key, analysis);
    }

    /// The analysis kept under `key`: saved this run (or, on the web, read
    /// at the start), or read from disk as it is needed.
    pub fn saved_analysis(&self, key: &str) -> Option<SavedAnalysis> {
        let kept = self.saved.read().get(key).cloned();
        kept.or_else(|| crate::persist::read_analysis(key))
    }

    /// Forgets the analysis kept under `key`, as when every play it had is
    /// removed.
    pub(crate) fn forget_analysis(mut self, key: &str) {
        self.saved.write().remove(key);
        let empty = SavedAnalysis {
            choices: Vec::new(),
            status: SimStatus::default(),
            inference: None,
            own: true,
        };
        if !key.contains(SCORES_MARK) {
            crate::persist::save_analysis(key, &empty);
        }
    }

    /// Reads the analysis saved in earlier runs, and shows the turn's if it
    /// has some and nothing else is shown.
    pub fn load_saved_analysis(mut self) {
        spawn_forever(async move {
            let loaded = crate::persist::load_analyses().await;
            {
                let mut saved = self.saved.write();
                for (key, analysis) in loaded {
                    saved.entry(key).or_insert(analysis);
                }
            }
            let idle = self.analysis.read().is_none() && !self.has_results();
            if idle {
                self.restore_saved();
            }
        });
    }

    /// Puts the analysis kept for the turn shown in its tabs: the moves
    /// generated, the sim, the inference, and the endgame or pre-endgame
    /// solve. False when there is none.
    pub(crate) fn restore_saved(mut self) -> bool {
        let mut restored: Vec<EngineTab> = Vec::new();
        for (tab, slot) in self.kept_slots() {
            if restored.contains(&tab) {
                continue;
            }
            let Some(key) = self.analysis_key(&slot) else {
                continue;
            };
            if let Some(saved) = self.saved_analysis(&key) {
                if saved.inference.is_some() {
                    self.inference.set(saved.inference);
                }
                if tab == EngineTab::Sim {
                    self.mark_as_simmed(&saved.status.adjustments);
                }
                self.in_tab(tab, || {
                    self.choices.set(saved.choices);
                    self.selected.set(None);
                    self.picked.set(Vec::new());
                    self.sim.set(SimStatus {
                        kept_key: Some(key),
                        ..saved.status
                    });
                });
                restored.push(tab);
            }
        }
        // Show the most thorough analysis kept, unless the tab shown has
        // one.
        let shown = *self.analysis_tab.peek();
        if let Some(first) = restored.first() {
            if !restored.contains(&shown) {
                self.show_tab(*first);
            }
        }
        !restored.is_empty()
    }

    /// The slots a turn's analysis may be kept in, each with the tab that
    /// shows it, the first found for a tab being its.
    fn kept_slots(&self) -> Vec<(EngineTab, String)> {
        // The key holds the position, so only the solve its bag calls for
        // can be kept; trying each needs no letter distribution, which a
        // reload shows the turn before it has. A sim at the plies set comes
        // first, then one at any other; and a pre-endgame solve as Ignore
        // spread has it first, then Analyze game's, by win %.
        let settings = self.settings.read().clone();
        let mut slots = vec![
            (EngineTab::Solve, slot(AnalysisKind::Endgame, &settings)),
            (EngineTab::Solve, slot(AnalysisKind::Peg, &settings)),
            (
                EngineTab::Solve,
                analysis_slot(AnalysisKind::Peg, &settings),
            ),
            (EngineTab::Sim, slot(AnalysisKind::Sim, &settings)),
        ];
        slots.extend(
            (1..=MOST_SIM_PLIES)
                .filter(|plies| *plies != settings.plies)
                .map(|plies| (EngineTab::Sim, slot_name(AnalysisKind::Sim, plies))),
        );
        slots.push((EngineTab::Infer, slot(AnalysisKind::Infer, &settings)));
        slots.push((EngineTab::Moves, GENERATE_SLOT.to_string()));
        slots
    }

    /// Marks the turn shown's plays as they were in a sim of it kept: with
    /// their challenge bonuses, and the phonies challenged off. Else the
    /// sim would count as one of other plays, and start again.
    fn mark_as_simmed(mut self, adjustments: &[SimAdjustment]) {
        let points = self.challenge_bonus_points();
        if points > 0 && self.commit_bonus.peek().is_empty() {
            let marks: Vec<(String, u32)> = adjustments
                .iter()
                .filter(|adjustment| adjustment.bonus > 0)
                .map(|adjustment| (adjustment.mv.clone(), adjustment.bonus / points))
                .collect();
            if !marks.is_empty() {
                self.commit_bonus.set(marks);
            }
        }
        for adjustment in adjustments.iter().filter(|each| each.challenged_off) {
            // One asked about since is as it was told.
            if let Some(key) = self.phony_key(&adjustment.mv) {
                if !self.phonies.peek().contains_key(&key) {
                    self.phony_off.write().insert(key);
                }
            }
        }
    }

    /// Keeps the turn shown's analyses for coming back to it once a move is
    /// committed there. `after` is the game with the move: the move's rack
    /// is then in the turn's position, which analyses, and what was entered
    /// at the turn, are kept under.
    pub(crate) fn keep_turn_analysis(mut self, after: &GameRecord) {
        let at = *self.cursor.peek();
        let (Some(old), Some(new)) = (
            self.position_key(),
            after
                .positions
                .get(at)
                .map(|position| format!("{}|{}", after.rules_key(), position.cgp)),
        ) else {
            return;
        };
        if old == new {
            return;
        }
        let moved = |key: &str| {
            key.strip_prefix(old.as_str())
                .filter(|rest| rest.starts_with('|'))
                .map(|rest| format!("{new}{rest}"))
        };
        for (_, slot) in self.kept_slots() {
            let Some(key) = self.analysis_key(&slot) else {
                continue;
            };
            let (Some(kept), Some(also)) = (self.saved_analysis(&key), moved(&key)) else {
                continue;
            };
            if !also.contains(SCORES_MARK) {
                crate::persist::save_analysis(&also, &kept);
            }
            self.draw_cache.write().keep_as(&key, &also);
            self.ran_analyses.write().insert(also.clone());
            self.saved.write().insert(also, kept);
        }
        for mut held in [self.heat_source, self.peg_resumable] {
            let also = held.peek().as_deref().and_then(moved);
            if also.is_some() {
                held.set(also);
            }
        }
        let rack = self.opponent_racks.peek().get(&old).cloned();
        if let Some(rack) = rack {
            self.opponent_racks.write().insert(new.clone(), rack);
        }
        let edits = self.score_edits.peek().get(&old).copied();
        if let Some(edits) = edits {
            self.score_edits.write().insert(new.clone(), edits);
        }
        let phonies: Vec<(String, _)> = self
            .phonies
            .peek()
            .iter()
            .filter_map(|(key, words)| Some((moved(key)?, words.clone())))
            .collect();
        if !phonies.is_empty() {
            self.phonies.write().extend(phonies);
        }
        let off: Vec<String> = self
            .phony_off
            .peek()
            .iter()
            .filter_map(|key| moved(key))
            .collect();
        if !off.is_empty() {
            self.phony_off.write().extend(off);
        }
    }

    /// The search for the turn shown: the endgame with the bag empty, the
    /// pre-endgame with 1 to 4 tiles in it, else a sim. `None` without a
    /// rack.
    pub fn search_kind(&self) -> Option<AnalysisKind> {
        Some(match self.bag_size()? {
            0 => AnalysisKind::Endgame,
            1..=4 => AnalysisKind::Peg,
            _ => AnalysisKind::Sim,
        })
    }

    /// Simulates, or solves the pre-endgame or endgame, as the bag says.
    pub fn search(self) {
        match self.search_kind() {
            Some(AnalysisKind::Endgame) => self.solve_endgame(),
            Some(AnalysisKind::Peg) => self.solve_pre_endgame(),
            _ => self.simulate(),
        }
    }

    /// The move played at the turn shown, unless spoilers are hidden, the
    /// rack shown isn't the one recorded, or this is a game against MAGPIE.
    pub fn played(&self) -> Option<Played> {
        if self.settings.read().hide_spoilers || self.session().is_some() {
            return None;
        }
        let record = self.record.read();
        let record = record.as_ref()?;
        let at = *self.cursor.read();
        // A phony, even one that stayed on, isn't marked as the play made:
        // its grade is Analyze game's, as challenged off.
        let (text, phony) = record.analyzed_move(at)?;
        if phony {
            return None;
        }
        let position = record.position(at).ok()?;
        let mut recorded = position.racks[position.on_turn].clone();
        recorded.sort();
        let mut rack = split_letters(&self.rack.read());
        rack.sort();
        if recorded != rack {
            return None;
        }
        let key = move_key(&position, &text)?;
        Some(Played { text, key })
    }

    /// Analyzes the turn shown on arrival, when the setting says to and it
    /// has a rack and a move to make.
    pub(crate) fn auto_analyze(self) {
        if self.review.read().is_some() || self.session().is_some() {
            return;
        }
        let ended = self
            .record
            .read()
            .as_ref()
            .is_some_and(|record| record.ended && *self.cursor.read() >= record.event_count());
        if ended || self.rack.read().is_empty() {
            return;
        }
        match self.settings.read().auto_analyze {
            AutoAnalyze::Off => {}
            AutoAnalyze::Generate => self.generate(),
            AutoAnalyze::Search => self.search(),
        }
    }

    /// What a Stop button stops: while Analyze game runs, the search of
    /// the turn it is on, whose results so far are then that turn's (it
    /// goes on with the next turn); else the analysis.
    pub fn stop(self) {
        if self.review.read().is_some() {
            self.stop_review_turn();
        } else {
            self.stop_analysis();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use magpie_client::types::{Move, MoveKind};

    fn exchange(tiles: &str, rank: usize) -> Choice {
        Choice {
            mv: Move {
                text: format!("ex {tiles}"),
                ucgi: format!("ex.{tiles}"),
                kind: MoveKind::Exchange,
                score: 0,
                equity: 0.0,
                leave: String::new(),
                leave_value: None,
                pat: None,
                raw_equity: None,
                row: None,
                col: None,
                dir: None,
                tiles: tiles.chars().map(|tile| tile.to_string()).collect(),
            },
            rank: Some(rank),
            win_pct: None,
            sim_equity: None,
            win_error: None,
            equity_error: None,
            utility: None,
            utility_error: None,
            rollouts: 0,
            dominated_by: None,
            plain_gap: None,
            plies: Vec::new(),
            endgame: None,
            peg: None,
        }
    }

    fn analysis(kind: AnalysisKind, count: usize) -> SavedAnalysis {
        let letters = ["A", "B", "C", "D", "E", "F", "G"];
        SavedAnalysis {
            // Every play a different exchange, so each has its own key.
            choices: (0..count)
                .map(|index| {
                    let tiles: String = (0..7)
                        .filter(|bit| index & (1 << bit) != 0)
                        .map(|bit| letters[bit])
                        .collect();
                    exchange(&tiles, index + 1)
                })
                .collect(),
            status: SimStatus {
                kind,
                ..SimStatus::default()
            },
            inference: None,
            own: false,
        }
    }

    /// Committing a move puts its rack in the turn's position: the turn's
    /// sim is still found on going back, with its plays marked as simmed.
    #[test]
    fn a_turns_sim_is_there_after_its_move_is_committed() {
        crate::score_edit::tests::with_state(|mut state| {
            let before = crate::score_edit::tests::record(&[[0, 0]]);
            let mut after = crate::score_edit::tests::record(&[[0, 0], [22, 0]]);
            after.positions[0].cgp = after.positions[0].cgp.replace(" / ", " AEINRST/ ");
            state.record.set(Some(before));
            state.rack.set("AEINRST".into());
            state.settings.write().challenge_bonus = 5;
            let mut sim = analysis(AnalysisKind::Sim, 3);
            sim.status.adjustments = vec![SimAdjustment {
                mv: sim.choices[1].mv.ucgi.clone(),
                bonus: 10,
                challenged_off: false,
            }];
            let marked = sim.choices[1].mv.ucgi.clone();
            let key = state
                .analysis_key(&slot(AnalysisKind::Sim, &state.settings.peek()))
                .unwrap();
            state.saved.write().insert(key, sim);
            state.keep_turn_analysis(&after);
            state.record.set(Some(after));
            state.rack.set("AEINRST".into());
            assert!(state.restore_saved());
            assert_eq!(state.tab_choices(EngineTab::Sim).len(), 3);
            assert_eq!(state.bonus_count(&marked), 2);
            assert!(!state.in_tab(EngineTab::Sim, || state.sim_is_stale()));
        });
    }

    #[test]
    fn a_saved_sim_keeps_its_best_plays_and_the_move_played() {
        let sim = analysis(AnalysisKind::Sim, 100);
        let played = sim.choices[80].mv.key();
        let kept = sim.clone().trimmed(Some(&played));
        assert_eq!(kept.choices.len(), KEPT_SIM_PLAYS + 1);
        assert_eq!(
            kept.choices[..KEPT_SIM_PLAYS],
            sim.choices[..KEPT_SIM_PLAYS]
        );
        assert_eq!(kept.choices[KEPT_SIM_PLAYS].mv.key(), played);
        // The move played among the best adds nothing.
        let best = sim.choices[3].mv.key();
        assert_eq!(
            sim.clone().trimmed(Some(&best)).choices.len(),
            KEPT_SIM_PLAYS
        );
        // Other analyses are kept whole.
        let moves = analysis(AnalysisKind::Endgame, 100);
        assert_eq!(moves.clone().trimmed(None).choices.len(), 100);
    }
}
