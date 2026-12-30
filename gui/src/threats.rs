//! The Threats tab's list: the opponent's highest-scoring plays from the
//! tiles the player on turn can't see. With a move of the player on turn's
//! on the board (tiles put down, or the play selected in the tab left), the
//! threats are those once it is played, and the board goes on showing it
//! under a threat selected.

use crate::state::{AppState, Choice, SimStatus};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{join_letters, move_key, typed_placement_tiles, GenOpts, Move, MoveKey};

/// What the threats listed are of.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct ThreatsListed {
    /// The move on the board when they were listed, if there was one.
    pub key: Option<MoveKey>,
    /// That move as the engine writes it, when they are the threats after
    /// it; `None` with a `key` when it can't be played as it is, and they
    /// are the threats before it.
    pub after: Option<String>,
}

/// A threat, or the move before them, as a choice of a list.
fn threat_choice(index: usize, mv: Move) -> Choice {
    Choice {
        mv,
        rank: Some(index + 1),
        win_pct: None,
        sim_equity: None,
        win_error: None,
        utility: None,
        utility_error: None,
        equity_error: None,
        rollouts: 0,
        dominated_by: None,
        plain_gap: None,
        plies: Vec::new(),
        endgame: None,
        peg: None,
    }
}

impl AppState {
    /// The move on the board the threats come after, as the engine reads
    /// it, and its key: the tiles put down, or else the play the board kept
    /// from the tab left. `None` with tiles that aren't a move yet.
    fn move_before_threats(&self) -> Option<(MoveKey, String)> {
        if !self.draft.read().is_empty() {
            let text = self.typed_move_text();
            let key = move_key(&self.position()?, &text)?;
            return Some((key, text));
        }
        let play = self.threats_play.read();
        play.as_ref().map(|mv| (mv.key(), mv.ucgi.clone()))
    }

    /// The key of the move on the board the threats come after.
    pub(crate) fn threats_key(&self) -> Option<MoveKey> {
        self.move_before_threats().map(|(key, _)| key)
    }

    /// Whether the threats listed are of another move than the board shows.
    pub(crate) fn threats_stale(&self) -> bool {
        self.threats_listed.read().key != self.threats_key()
    }

    /// The play the board shows under the threats: the one they come after,
    /// in the Threats tab, with no tiles put down.
    pub fn play_before_threats(&self) -> Option<Move> {
        if *self.analysis_tab.read() != EngineTab::Threats || !self.draft.read().is_empty() {
            return None;
        }
        self.threats_play.read().clone()
    }

    /// Keeps the play the tab left shows on the board, `left`, for the
    /// Threats tab, and drops the threats listed for another.
    pub(crate) fn enter_threats(mut self, left: Option<Move>) {
        let play = left.filter(|mv| self.draft.peek().is_empty() && !mv.placed_tiles().is_empty());
        self.threats_play.set(play);
        if self.threats_stale() {
            self.choices.set(Vec::new());
            self.selected.set(None);
            self.picked.set(Vec::new());
        }
    }

    /// Lists the opponent's highest-scoring plays at the turn shown, from
    /// the tiles the player on turn can't see, in the Threats tab: after
    /// the move on the board, if there is one.
    pub fn find_threats(mut self) {
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        self.stop_analysis();
        let at = *self.cursor.read();
        let mut rack = self.rack.read().clone();
        self.show_tab(EngineTab::Threats);
        let before = self.move_before_threats();
        // With the rack unknown, the move's own tiles, as a commit has it.
        if let (true, Some((_, text))) = (rack.is_empty(), &before) {
            if let Some(tiles) = self
                .position()
                .and_then(|position| typed_placement_tiles(&position, text))
            {
                rack = join_letters(&tiles);
            }
        }
        self.busy.set(true);
        spawn_forever(async move {
            let opts = GenOpts {
                rack: (!rack.is_empty()).then_some(rack),
                count: self.settings.peek().threat_count.max(1),
            };
            // Tiles that can't be played as they lie leave the threats
            // before them.
            let after = match &before {
                Some((_, text)) => engine.threats_after(&record, at, &opts, text).await.ok(),
                None => None,
            };
            let found = match after {
                Some((moves, play)) => Ok((moves, Some(play))),
                None => engine
                    .threats(&record, at, &opts)
                    .await
                    .map(|moves| (moves, None)),
            };
            match found {
                Ok((moves, play)) if *self.cursor.peek() == at => {
                    let choices: Vec<Choice> = moves
                        .into_iter()
                        .enumerate()
                        .map(|(index, mv)| threat_choice(index, mv))
                        .collect();
                    self.threats_listed.set(ThreatsListed {
                        key: before.map(|(key, _)| key),
                        after: play.as_ref().map(|mv| mv.text.clone()),
                    });
                    // Unless the board has moved on, the play stays on it
                    // once its tiles put down give way to a threat's.
                    if play.as_ref().map(Move::key) == self.threats_key() {
                        self.threats_play.set(play);
                    }
                    self.in_tab(EngineTab::Threats, || {
                        // The threat selected stays so while it is listed.
                        let kept = self.selected_choice().map(|choice| choice.mv.ucgi);
                        let selected = choices
                            .iter()
                            .position(|choice| Some(&choice.mv.ucgi) == kept.as_ref());
                        self.choices.set(choices);
                        self.selected.set(selected);
                        self.picked
                            .set(kept.filter(|_| selected.is_some()).into_iter().collect());
                        self.sim.set(SimStatus::default());
                    });
                }
                Ok(_) => {}
                Err(error) => self.report(error),
            }
            self.busy.set(false);
        });
    }
}

/// What the Threats tab's list is of, over it, when a move is on the board.
#[component]
pub fn ThreatsNote() -> Element {
    let state = use_context::<AppState>();
    let listed = state.threats_listed.read().clone();
    let none = state.choices.read().is_empty();
    let drafted = !state.draft.read().is_empty();
    let text = match (&listed.after, none) {
        (Some(play), true) => {
            // i18n: {play} is a move, as "8D RETAINS".
            tr!(
                "No threats after {play}",
                play = state.notation().move_text(play)
            )
        }
        (Some(play), false) => {
            // i18n: over the list of the opponent's best replies; {play} is a move, as "8D RETAINS".
            tr!(
                "Threats after {play}",
                play = state.notation().move_text(play)
            )
        }
        (None, _) if listed.key.is_some() || drafted => {
            tr!("The tiles on the board aren't a move that can be played: these are the threats without them.").to_string()
        }
        _ => return rsx! {},
    };
    rsx! {
        div { class: "status-note muted small", role: "status", "{text}" }
    }
}
