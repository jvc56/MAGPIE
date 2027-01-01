//! Challenges that stood, by the game's rule: under a bonus rule the
//! challenge bonus, under double challenge the challenger's lost turn.
//! Right-clicking a play in the history opens a popover with the rule's
//! control: − and + either side of its bonus in points, a bonus at a time
//! (D18), or a switch for the other player's lost turn. The play shown
//! has the rule's chip: +5 under a bonus rule, ✗ turn under double, which
//! only the game's last play has (the lost turn is marked once the play is
//! made, right after it). The popover marks it on any play: on one in the
//! middle of the game, after asking, the moves after the play go, as the
//! lost turn is the challenger's next turn. A green badge on the play shows the bonus. The
//! bonus is a `(challenge)` line after the play in the GCG; changing it
//! moves that player's later totals, and the engine reads the record again.
//! The lost turn is a pass noted `#unsuccessful-challenge`. In Moves, the
//! bonus heads the play's right-click menu, and marks it to be committed
//! with it. + and − on the selected play step the rule's one.

use crate::state::{AnalysisKind, AppState};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{move_key, EventSummary, GameAction, Move, MoveKind, SimAdjustment};

/// The most points of bonus a sim takes for a play (the engine's
/// MAGPIE_ENGINE_MAX_SIM_BONUS).
const MAX_SIM_BONUS: u32 = 1000;

/// How a GCG records a challenge bonus.
pub const CHALLENGE: &str = "(challenge)";

/// The note that marks a pass as a turn lost to an unsuccessful challenge
/// (double challenge), as Macondo writes it: GCG has no event of its own
/// for one.
pub const LOST_TURN: &str = "#unsuccessful-challenge";

/// Whether a note marks its pass as a turn lost to a challenge.
pub fn is_lost_turn(note: &str) -> bool {
    note.split_whitespace().any(|word| word == LOST_TURN)
}

/// A note without the lost-turn mark: what the note box shows.
pub fn note_text(note: &str) -> String {
    if !is_lost_turn(note) {
        return note.to_string();
    }
    note.lines()
        .map(|line| {
            line.split_whitespace()
                .filter(|word| *word != LOST_TURN)
                .collect::<Vec<_>>()
                .join(" ")
        })
        .collect::<Vec<_>>()
        .join("\n")
        .trim()
        .to_string()
}

/// `text` as a note, with the lost-turn mark first when `lost` is set, on
/// a line of its own: the GCG writes each line as a `#note` of its own,
/// and Macondo reads the mark only as a `#note` line by itself.
pub fn with_lost_turn(text: &str, lost: bool) -> String {
    let text = note_text(text);
    match (lost, text.is_empty()) {
        (true, true) => LOST_TURN.to_string(),
        (true, false) => format!("{LOST_TURN}\n{text}"),
        (false, _) => text,
    }
}

/// Whether the event at `index` is a pass, as a GCG records one.
pub fn is_pass(events: &[EventSummary], index: usize) -> bool {
    events
        .get(index)
        .is_some_and(|event| event.description == "-")
}

/// Where the turn after the play at `index` goes: the next event, or after
/// the play's challenge bonus when it has one.
pub fn after_challenge(events: &[EventSummary], index: usize) -> usize {
    if challenge_bonus(events, index).is_some() {
        index + 2
    } else {
        index + 1
    }
}

/// The event a move committed at the turn `cursor` goes in place of: past
/// the challenge bonus of the play before it, when that is the next event.
pub fn commit_at(events: &[EventSummary], cursor: usize) -> usize {
    let bonus_next = cursor
        .checked_sub(1)
        .is_some_and(|play| challenge_bonus(events, play).is_some());
    cursor + usize::from(bonus_next)
}

/// The pass that answers the play at `index`: the next event (after its
/// challenge bonus), a pass by the other player, which can be a turn lost
/// to challenging the play.
pub fn answering_pass(events: &[EventSummary], index: usize) -> Option<usize> {
    let event = events.get(index)?;
    let next = after_challenge(events, index);
    (is_pass(events, next) && events[next].player != event.player).then_some(next)
}

/// The play the turn at `index` can be lost challenging (double
/// challenge): the other player's play of tiles right before it (before its
/// challenge bonus, when it has one). Marking the turn lost
/// (`set_lost_turn` on that play) makes it a pass in place of the move
/// made, the moves after it deleted, or marks it, when it is a pass.
pub fn lost_turn_play(events: &[EventSummary], index: usize) -> Option<usize> {
    let event = events.get(index)?;
    let before = index.checked_sub(1)?;
    let play = match before.checked_sub(1) {
        Some(play) if challenge_bonus(events, play).is_some() => play,
        _ => before,
    };
    let at_end = event.description.starts_with('(');
    (after_challenge(events, play) == index
        && events[play].player != event.player
        && !at_end
        && takes_bonus(events, play))
    .then_some(play)
}

/// The challenge bonus the play at `index` earned: the event after it, by
/// the same player.
pub fn challenge_bonus(events: &[EventSummary], index: usize) -> Option<&EventSummary> {
    let event = events.get(index)?;
    events
        .get(index + 1)
        .filter(|next| next.description == CHALLENGE && next.player == event.player)
}

/// The withdrawal of the play at `index`, when it was a phony challenged
/// off: the event after it, by the same player, taking its tiles back.
pub fn phony_withdrawal(events: &[EventSummary], index: usize) -> Option<&EventSummary> {
    let event = events.get(index)?;
    events
        .get(index + 1)
        .filter(|next| next.description == "--" && next.player == event.player)
}

/// Whether the event at `index` can take a challenge bonus: a play of
/// tiles (not an exchange, a pass, or tiles left at the end) that wasn't
/// taken off.
pub fn takes_bonus(events: &[EventSummary], index: usize) -> bool {
    let Some(event) = events.get(index) else {
        return false;
    };
    let description = event.description.as_str();
    let tile_play =
        description.contains(' ') && !description.starts_with('(') && !description.starts_with('-');
    tile_play && phony_withdrawal(events, index).is_none()
}

/// Whether the challenger's lost turn can be marked on the play at
/// `index` (double challenge): a play of tiles answered by a pass, which
/// becomes the lost turn, the game's last play, the game not over, or a
/// play before others, which go once the user agrees (`set_lost_turn`).
pub fn lost_turn_markable(events: &[EventSummary], index: usize, ended: bool) -> bool {
    takes_bonus(events, index)
        && (answering_pass(events, index).is_some()
            || after_challenge(events, index) < events.len()
            || !ended)
}

/// The play the challenge shortcuts mark at the turn `cursor`: in the
/// history, the play shown (`shown`), the one made at that turn; otherwise,
/// or at the end of the game, the last one made before it. Between a play
/// and its bonus, the play.
fn play_to_mark(events: &[EventSummary], cursor: usize, shown: bool) -> Option<usize> {
    let before = cursor.checked_sub(1);
    if let Some(play) = before.filter(|play| challenge_bonus(events, *play).is_some()) {
        return Some(play);
    }
    if shown && cursor < events.len() {
        return Some(cursor);
    }
    // Past the last play's bonus, a turn lost challenging it, and what the
    // end of the game added.
    (0..before.map_or(0, |last| last + 1))
        .rev()
        .find(|&index| !events[index].description.starts_with('(') && !is_pass(events, index))
}

/// The last number on an event line: the player's total.
fn total_of(line: &str) -> Option<i64> {
    line.split_whitespace().last()?.parse().ok()
}

/// `line` with its total moved by `delta`.
pub fn with_total_moved(line: &str, delta: i64) -> String {
    let Some(total) = total_of(line) else {
        return line.to_string();
    };
    let trimmed = line.trim_end();
    let start = trimmed.rfind(char::is_whitespace).map_or(0, |at| at + 1);
    format!("{}{}", &trimmed[..start], total + delta)
}

/// `gcg` without its last event, and the notes on it.
pub fn without_last_event(gcg: &str) -> Option<String> {
    let mut lines: Vec<&str> = gcg.lines().collect();
    let last = lines.iter().rposition(|line| line.starts_with('>'))?;
    let mut end = last + 1;
    while lines.get(end).is_some_and(|line| line.starts_with("#note")) {
        end += 1;
    }
    lines.drain(last..end);
    let mut text = lines.join("\n");
    if gcg.ends_with('\n') {
        text.push('\n');
    }
    Some(text)
}

/// The nickname an event line is recorded under.
pub fn nickname_of(line: &str) -> Option<&str> {
    line.strip_prefix('>')?.split(':').next()
}

/// `gcg` with a challenge bonus of `points` after the event at `index`, or
/// with the bonus there taken off when `points` is `None`. The player's
/// later totals move with it. `None` when there is nothing to change.
pub fn with_bonus(gcg: &str, index: usize, points: Option<u32>) -> Option<String> {
    let mut lines: Vec<String> = gcg.lines().map(str::to_string).collect();
    let events: Vec<usize> = lines
        .iter()
        .enumerate()
        .filter(|(_, line)| line.starts_with('>'))
        .map(|(at, _)| at)
        .collect();
    let play_line = *events.get(index)?;
    let nickname = nickname_of(&lines[play_line])?.to_string();
    let bonus_line = events.get(index + 1).copied().filter(|at| {
        let line = &lines[*at];
        nickname_of(line) == Some(nickname.as_str()) && line.contains(CHALLENGE)
    });
    let (from, delta) = match (points, bonus_line) {
        (Some(points), None) => {
            let total = total_of(&lines[play_line])? + i64::from(points);
            // After the play's notes, which stay with it.
            let mut at = play_line + 1;
            while lines.get(at).is_some_and(|line| line.starts_with("#note")) {
                at += 1;
            }
            lines.insert(at, format!(">{nickname}:  {CHALLENGE} +{points} {total}"));
            (at + 1, i64::from(points))
        }
        (None, Some(at)) => {
            let removed = lines.remove(at);
            let body = removed.split_once(':').map_or("", |(_, body)| body);
            let tokens: Vec<&str> = body.split_whitespace().collect();
            let points: i64 = tokens
                .len()
                .checked_sub(2)
                .and_then(|second_last| tokens[second_last].trim_start_matches('+').parse().ok())?;
            (at, -points)
        }
        _ => return None,
    };
    let prefix = format!(">{nickname}:");
    for line in lines.iter_mut().skip(from) {
        if line.starts_with(&prefix) {
            *line = with_total_moved(line, delta);
        }
    }
    let mut text = lines.join("\n");
    if gcg.ends_with('\n') {
        text.push('\n');
    }
    Some(text)
}

/// The play the Challenge button adds a bonus to.
#[derive(Clone, Debug, PartialEq)]
pub enum ChallengedPlay {
    /// One selected in a list, which takes its bonus when committed.
    ToCommit(Move),
    /// The game's play at this index.
    Made(usize),
}

impl AppState {
    /// Whether a play in Moves or Sim can be marked to commit with the
    /// challenge bonus: a play of tiles, outside a game against MAGPIE (whose
    /// challenges happen live).
    pub fn can_mark_bonus(&self, mv: &Move) -> bool {
        mv.kind == MoveKind::Place && self.session().is_none() && !self.is_challenged_off(&mv.ucgi)
    }

    /// What the plays of the turn shown are simmed with: the challenge
    /// bonuses marked (as if they scored that much more), and the phonies
    /// challenged off (a pass whose tiles the opponent saw). In the
    /// engine's notation, sorted, so two sets compare.
    pub fn sim_adjustments(&self) -> Vec<SimAdjustment> {
        let points = self.challenge_bonus_points();
        let mut adjustments: Vec<SimAdjustment> = Vec::new();
        if points > 0 {
            for (ucgi, count) in self.commit_bonus.read().iter() {
                if self.is_challenged_off(ucgi) {
                    continue;
                }
                adjustments.push(SimAdjustment {
                    mv: ucgi.clone(),
                    bonus: (count * points).min(MAX_SIM_BONUS),
                    challenged_off: false,
                });
            }
        }
        for ucgi in self.challenged_off_plays() {
            adjustments.push(SimAdjustment {
                mv: ucgi,
                bonus: 0,
                challenged_off: true,
            });
        }
        adjustments.sort_by(|first, second| first.mv.cmp(&second.mv));
        adjustments
    }

    /// Whether the Sim tab's sim was of plays whose challenge bonuses or
    /// challenged-off phonies have changed since: a new sim replaces it.
    pub fn sim_is_stale(&self) -> bool {
        let shown = *self.analysis_tab.read() == EngineTab::Sim;
        let status = if shown {
            self.sim.read().clone()
        } else {
            match self.stored_tabs.read().get(&EngineTab::Sim) {
                Some(results) if !results.choices.is_empty() => results.sim.clone(),
                _ => return false,
            }
        };
        if shown && self.choices.read().is_empty() {
            return false;
        }
        status.kind == AnalysisKind::Sim
            && !status.running
            && !status.from_book
            && status.adjustments != self.sim_adjustments()
    }

    /// How many challenge bonuses the play `ucgi` is marked to commit with.
    pub fn bonus_count(&self, ucgi: &str) -> u32 {
        self.commit_bonus
            .read()
            .iter()
            .find(|(marked, _)| marked == ucgi)
            .map_or(0, |(_, count)| *count)
    }

    /// Marks the play `ucgi` to commit with `count` challenge bonuses; 0
    /// takes the mark off.
    pub fn set_bonus_count(mut self, ucgi: &str, count: u32) {
        let mut marked = self.commit_bonus.write();
        marked.retain(|(play, _)| play != ucgi);
        if count > 0 {
            marked.push((ucgi.to_string(), count));
        }
    }

    /// The challenge shortcuts, for the rule's own mark: one bonus more
    /// (`up`) or one fewer on the play selected, or under double challenge
    /// the challenger's lost turn marked (`up`) or unmarked. The play
    /// selected is, in the history (the panel clicked last), the one shown;
    /// otherwise, for a bonus, the one selected in a list of the player on
    /// turn's plays, to commit with it. With none selected it is the last
    /// play made before the turn shown. A lost turn is only marked on a play
    /// made.
    pub fn step_selected_bonus(self, up: bool) {
        let step = self.challenge_bonus_points();
        let double = self.challenge_rule() == magpie_client::types::ChallengeRule::Double;
        if step == 0 && !double {
            return;
        }
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let events = record.events();
        let cursor = *self.cursor.read();
        let in_history = *self.text_panel.peek() == crate::layout::PanelId::History;
        // The threats selected are the opponent's.
        let own_plays = *self.analysis_tab.peek() != EngineTab::Threats;
        if let (false, false, true, Some(choice)) =
            (in_history, double, own_plays, self.selected_choice())
        {
            if self.can_mark_bonus(&choice.mv) {
                let count = self.bonus_count(&choice.mv.ucgi);
                let count = if up {
                    count + 1
                } else {
                    count.saturating_sub(1)
                };
                self.set_bonus_count(&choice.mv.ucgi, count);
            }
            return;
        }
        let Some(index) = play_to_mark(&events, cursor, in_history) else {
            return;
        };
        if double {
            if lost_turn_markable(&events, index, record.ended) {
                self.set_lost_turn(index, up);
            }
            return;
        }
        if !takes_bonus(&events, index) {
            return;
        }
        let now = challenge_bonus(&events, index).map_or(0, |bonus| bonus.score.max(0) as u32);
        let points = if up {
            now + step
        } else {
            now.saturating_sub(step)
        };
        if points != now {
            self.set_challenge_bonus(index, Some(points));
        }
    }

    /// Whether the rack has a Challenge button: under a bonus rule, in a game
    /// not against MAGPIE.
    pub fn offers_challenge(&self) -> bool {
        self.session().is_none() && self.challenge_bonus_points() > 0
    }

    /// The play selected, which the Challenge button adds a bonus to, when
    /// it can take one: in the history (the panel clicked last), the one
    /// shown; otherwise the one selected in a list of the player on turn's
    /// plays, or, with none selected there, the one the history shows. At
    /// the end of the game the history shows none.
    pub fn challenged_play(&self) -> Option<ChallengedPlay> {
        if !self.offers_challenge() || *self.busy.read() || *self.thinking.read() {
            return None;
        }
        let in_history = *self.text_panel.read() == crate::layout::PanelId::History;
        if let (false, Some(choice)) = (in_history, self.selected_choice()) {
            // The threats selected are the opponent's.
            let own_plays = *self.analysis_tab.read() != EngineTab::Threats;
            return (own_plays && self.can_mark_bonus(&choice.mv))
                .then_some(ChallengedPlay::ToCommit(choice.mv));
        }
        let record = self.record.read();
        let events = record.as_ref()?.events();
        let cursor = *self.cursor.read();
        if cursor >= events.len() {
            return None;
        }
        play_to_mark(&events, cursor, true)
            .filter(|index| takes_bonus(&events, *index))
            .map(ChallengedPlay::Made)
    }

    /// Adds a challenge's bonus to the play selected.
    pub fn challenge_selected_play(self) {
        match self.challenged_play() {
            Some(ChallengedPlay::ToCommit(mv)) => {
                self.set_bonus_count(&mv.ucgi, self.bonus_count(&mv.ucgi) + 1);
            }
            Some(ChallengedPlay::Made(index)) => {
                let Some(record) = self.record.read().clone() else {
                    return;
                };
                let now = challenge_bonus(&record.events(), index)
                    .map_or(0, |bonus| bonus.score.max(0) as u32);
                self.set_challenge_bonus(index, Some(now + self.challenge_bonus_points()));
            }
            None => {}
        }
    }

    /// How many challenge bonuses the move about to be committed was
    /// marked with (by the engine's notation, or as the move is written).
    /// The marks go with the commit.
    pub(crate) fn take_commit_marks(mut self, mv: &str) -> Option<u32> {
        let bonuses = std::mem::take(&mut *self.commit_bonus.write());
        let is_move = |ucgi: &str| self.is_same_move(ucgi, mv);
        bonuses
            .iter()
            .find_map(|(ucgi, count)| is_move(ucgi).then_some(*count))
            .filter(|count| *count > 0)
    }

    /// Whether two moves, each in the engine's notation or as typed, are the
    /// same one at the turn shown.
    fn is_same_move(&self, first: &str, second: &str) -> bool {
        if first == second {
            return true;
        }
        let Some(position) = self.position() else {
            return false;
        };
        let key = move_key(&position, first);
        key.is_some() && key == move_key(&position, second)
    }

    /// The challenge bonus the game has for the move at the turn shown, when
    /// that is `mv`.
    pub(crate) fn recorded_bonus(&self, mv: &str) -> Option<u32> {
        let record = self.record.read();
        let events = record.as_ref()?.events();
        let cursor = *self.cursor.read();
        let bonus = challenge_bonus(&events, cursor)?.score.max(0) as u32;
        self.is_same_move(&events[cursor].description, mv)
            .then_some(bonus)
    }

    /// The challenge rule of the game shown: its lexicon's, as the settings
    /// give it.
    pub fn challenge_rule(&self) -> magpie_client::types::ChallengeRule {
        if let Some(rule) = self.live_rule() {
            return rule;
        }
        let lexicon = self.game_lexicon();
        self.settings.read().rule_for(&lexicon)
    }

    /// The points a play challenged unsuccessfully earns in the game shown:
    /// 0 under double challenge and void.
    pub fn challenge_bonus_points(&self) -> u32 {
        match self.challenge_rule() {
            magpie_client::types::ChallengeRule::Double
            | magpie_client::types::ChallengeRule::Void => 0,
            _ => self.settings.read().challenge_bonus,
        }
    }

    /// The lexicon of the game shown, else of new games.
    pub(crate) fn game_lexicon(&self) -> String {
        self.record
            .read()
            .as_ref()
            .map(|record| record.lexicon.clone())
            .unwrap_or_else(|| self.settings.read().lexicon.clone())
    }

    /// Marks the turn after the play at `index` as lost to challenging it
    /// (double challenge), or unmarks it. A pass by the other player right
    /// after the play is marked in its note; with the play last in the game,
    /// marking it records that pass, and unmarking it takes the pass away.
    pub fn set_lost_turn(self, index: usize, lost: bool) {
        self.set_lost_turn_confirmed(index, lost, false);
    }

    /// `set_lost_turn`, which on a play with moves after it (and no pass
    /// answering it) first asks whether they may go, unless `confirmed`.
    pub fn set_lost_turn_confirmed(mut self, index: usize, lost: bool, confirmed: bool) {
        // Analyze game goes on with the game edited (game_analysis.rs).
        if self.session().is_some() || *self.busy.read() || *self.thinking.read() {
            return;
        }
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let events = record.events();
        // A lost turn the game ends on so far is taken back whole: without
        // its mark it would be a pass nobody made.
        if let Some(pass) = answering_pass(&events, index).filter(|pass| {
            !lost && !record.ended && pass + 1 == events.len() && is_lost_turn(record.note(*pass))
        }) {
            let Some(gcg) = without_last_event(&record.gcg) else {
                return;
            };
            // The tiles the record doesn't know (`_`) aren't tiles to hold.
            let rack = events[pass].rack.replace('_', "");
            self.stop_analysis();
            self.busy.set(true);
            spawn_forever(async move {
                match engine
                    .import_gcg(&gcg, &record.lexicon, Some(&record.lexicon))
                    .await
                {
                    Ok(updated) => {
                        let end = updated.event_count();
                        self.set_record(updated, end);
                        // The challenger's rack stays, for the turn they play.
                        if self.rack.read().is_empty() && !rack.is_empty() {
                            self.rack.set(rack);
                        }
                    }
                    Err(error) => {
                        self.report(tr!("The lost turn couldn't be taken back: {error}", error))
                    }
                }
                self.busy.set(false);
            });
            return;
        }
        let action = if let Some(pass) = answering_pass(&events, index) {
            let note = with_lost_turn(record.note(pass), lost);
            if note == record.note(pass) {
                return;
            }
            GameAction::Note { at: pass + 1, note }
        } else if lost && lost_turn_markable(&events, index, record.ended) {
            let at = after_challenge(&events, index).min(events.len());
            let cuts = events.len() - at;
            if cuts > 0 && !confirmed {
                self.dialog
                    .set(Some(crate::state::Dialog::LostTurnCuts { index, cuts }));
                return;
            }
            // The pass is the next player's: with the rack the game holds
            // for that turn, else the one typed there, which the engine
            // needs.
            let rack = record
                .position(at)
                .map(|position| position.rack_text(position.on_turn))
                .unwrap_or_default();
            let rack = if rack.is_empty() {
                self.typed_rack_at(at)
            } else {
                rack
            };
            if rack.is_empty() {
                let challenger = record
                    .position(at)
                    .ok()
                    .and_then(|position| record.players.get(position.on_turn).cloned());
                self.report(match challenger {
                    Some(challenger) => tr!(
                        "{challenger} needs a nonempty rack for a challenge turn loss",
                        challenger
                    ),
                    None => tr!("The challenger needs a nonempty rack for a challenge turn loss")
                        .to_string(),
                });
                return;
            }
            // With the note waiting for that turn's move, if any.
            let note = if at == events.len() {
                self.next_note.read().clone()
            } else {
                String::new()
            };
            GameAction::Commit {
                at,
                rack,
                mv: "pass".into(),
                note: with_lost_turn(&note, true),
            }
        } else {
            return;
        };
        let records_pass = matches!(action, GameAction::Commit { .. });
        self.stop_analysis();
        let cursor = *self.cursor.read();
        self.busy.set(true);
        spawn_forever(async move {
            match engine.apply(&record, &action).await {
                Ok(update) => {
                    let end = update.record.event_count();
                    // The pass recorded is shown, as a commit is.
                    let at = if records_pass { end } else { cursor.min(end) };
                    if records_pass {
                        self.next_note.set(String::new());
                    }
                    self.set_record(update.record, at);
                }
                Err(error) => {
                    self.report(tr!("The lost turn couldn't be recorded: {error}", error))
                }
            }
            self.busy.set(false);
        });
    }

    /// Sets the challenge bonus of the play at `index` to `points`, or
    /// takes its bonus off (`None`). The turn shown stays the same.
    pub fn set_challenge_bonus(mut self, index: usize, points: Option<u32>) {
        // Analyze game goes on with the game edited (game_analysis.rs).
        if self.session().is_some() || *self.busy.read() || *self.thinking.read() {
            return;
        }
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let points = points.filter(|points| *points > 0);
        let had = challenge_bonus(&record.events(), index).is_some();
        // A bonus changed is the old one taken off and the new one added.
        let mut gcg = record.gcg.clone();
        if had {
            let Some(without) = with_bonus(&gcg, index, None) else {
                return;
            };
            gcg = without;
        }
        if points.is_some() {
            let Some(with) = with_bonus(&gcg, index, points) else {
                return;
            };
            gcg = with;
        }
        if gcg == record.gcg {
            return;
        }
        self.stop_analysis();
        // The bonus is an event of its own: the turns after it move along.
        let cursor = *self.cursor.read();
        let cursor = match (had, points.is_some(), cursor > index) {
            (false, true, true) => cursor + 1,
            (true, false, true) if cursor > index + 1 => cursor - 1,
            _ => cursor,
        };
        let rack = self.rack.read().clone();
        self.busy.set(true);
        spawn_forever(async move {
            match engine
                .import_gcg(&gcg, &record.lexicon, Some(&record.lexicon))
                .await
            {
                Ok(updated) => {
                    self.set_record(updated, cursor);
                    // A rack typed at the turn shown stays.
                    if self.rack.read().is_empty() && !rack.is_empty() {
                        self.rack.set(rack);
                    }
                }
                Err(error) => self.report(tr!(
                    "The challenge bonus couldn't be changed: {error}",
                    error
                )),
            }
            self.busy.set(false);
        });
    }
}

/// A play's challenge bonus, `total` points, as a green badge beside its
/// word. With `onremove`, on the play selected, a click takes the bonus off;
/// otherwise it is shown only, and set from the play's right-click menu.
/// Clicks on it that take the bonus off don't reach the cell beneath.
#[component]
pub fn BonusBadge(total: u32, #[props(default)] onremove: Option<EventHandler<()>>) -> Element {
    let Some(onremove) = onremove else {
        return rsx! {
            span { class: "bonus-badge", title: tr!("Challenge bonus of {total}", total), "+{total}" }
        };
    };
    rsx! {
        button {
            class: "bonus-badge removable",
            r#type: "button",
            title: tr!("Challenge bonus of {total}: click to take it off", total),
            "aria-label": tr!("Take off the challenge bonus of {total}", total),
            onmousedown: move |event| event.stop_propagation(),
            ondoubleclick: move |event| event.stop_propagation(),
            onkeydown: move |event| event.stop_propagation(),
            onclick: move |event| {
                event.stop_propagation();
                onremove.call(());
            },
            "+{total}"
        }
    }
}

/// A challenge bonus's − and + with its total between, in points: − takes
/// one bonus of `step` points off and + adds one. The + and − keys do the
/// same while it has the focus.
#[component]
pub fn BonusSteps(
    total: u32,
    step: u32,
    #[props(default)] disabled: bool,
    onchange: EventHandler<u32>,
) -> Element {
    let down = total.saturating_sub(step);
    let up = total + step;
    let shown = if total == 0 {
        "0".to_string()
    } else {
        format!("+{total}")
    };
    rsx! {
        span {
            class: "bonus-steps",
            role: "group",
            "aria-label": tr!("Challenge bonus"),
            title: tr!("Challenge bonus"),
            onkeydown: move |event| {
                if let Key::Character(key) = event.key() {
                    let points = match key.as_str() {
                        "+" | "=" if !disabled => Some(up),
                        "-" | "_" if !disabled && total > 0 => Some(down),
                        _ => None,
                    };
                    if let Some(points) = points {
                        event.prevent_default();
                        event.stop_propagation();
                        onchange.call(points);
                    }
                }
            },
            button {
                class: "step",
                r#type: "button",
                disabled: disabled || total == 0,
                title: tr!("One challenge bonus fewer"),
                "aria-label": tr!("One challenge bonus fewer"),
                onclick: move |_| onchange.call(down),
                "−"
            }
            span { class: if total == 0 { "bonus-value none" } else { "bonus-value" }, "aria-live": "polite", "{shown}" }
            button {
                class: "step add",
                r#type: "button",
                disabled,
                // i18n: {points} is a number of points, as "5".
                title: tr!("The play was challenged and stood: add a {points}-point challenge bonus", points = step),
                "aria-label": tr!("Add a challenge bonus of {points}", points = step),
                onclick: move |_| onchange.call(up),
                "+"
            }
        }
    }
}

/// A play's challenges, opened by right-clicking it: its challenge bonus
/// to `player` (`BonusSteps`, when `step` is more than 0) and an action that
/// marks `challenger`'s lost turn, or takes it back (none when `lost` is
/// `None`), in a popover at the pointer (`x`, `y`) that stays open while they
/// change. A click elsewhere or Esc closes it.
#[component]
pub fn ChallengePopover(
    x: f64,
    y: f64,
    player: String,
    challenger: String,
    total: u32,
    step: u32,
    /// Whether the challenger lost their turn, under double challenge;
    /// `None` under any other rule. `step` is 0 but under a bonus rule.
    lost: Option<bool>,
    #[props(default)] disabled: bool,
    /// Opens the overtime penalties, once the game is over.
    #[props(default)]
    onovertime: Option<EventHandler<()>>,
    onbonus: EventHandler<u32>,
    onlost: EventHandler<bool>,
    onclose: EventHandler<()>,
) -> Element {
    rsx! {
        div {
            class: "context-scrim",
            onclick: move |_| onclose.call(()),
            oncontextmenu: move |event| {
                event.prevent_default();
                onclose.call(());
            },
        }
        div {
            class: "challenge-popover",
            role: "dialog",
            "aria-label": trc!("noun", "Challenge"),
            tabindex: "-1",
            style: "left: min({x}px, calc(100vw - 260px)); top: min({y}px, calc(100vh - 130px));",
            onmounted: move |element| async move {
                let _ = element.data().set_focus(true).await;
            },
            onkeydown: move |event| {
                if event.key() == Key::Escape {
                    event.stop_propagation();
                    onclose.call(());
                }
            },
            if step > 0 {
                div { class: "challenge-popover-row",
                    span { {tr!("Challenge bonus for {player}", player)} }
                    BonusSteps { total, step, disabled, onchange: onbonus }
                }
            }
            if let Some(lost) = lost {
                button {
                    class: if lost { "challenge-action undo" } else { "challenge-action" },
                    r#type: "button",
                    title: if lost {
                        tr!("Take the lost turn back").to_string()
                    } else {
                        // i18n: {note} is the note the game's file records, #unsuccessful-challenge.
                        tr!("The challenger lost their turn: a pass after the play, noted {note}", note = LOST_TURN)
                    },
                    disabled,
                    onclick: move |_| {
                        onlost.call(!lost);
                        onclose.call(());
                    },
                    if lost { "↺ " {tr!("{challenger} didn't lose a turn", challenger)} } else { "✗ " {tr!("{challenger} lost a turn", challenger)} }
                }
            }
            if let Some(onovertime) = onovertime {
                button {
                    class: "challenge-action overtime",
                    r#type: "button",
                    onclick: move |_| {
                        onclose.call(());
                        onovertime.call(());
                    },
                    {tr!("Overtime penalties…")}
                }
            }
        }
    }
}

/// The challenge bonus's chip under a bonus rule: a faint "+5" on the play
/// shown (and any pointed at) that adds one bonus of `points`. Clicks on it
/// don't reach the cell beneath.
#[component]
pub fn BonusAddChip(
    points: u32,
    #[props(default)] shown: bool,
    #[props(default)] disabled: bool,
    onadd: EventHandler<()>,
) -> Element {
    rsx! {
        button {
            class: if shown { "bonus-add shown" } else { "bonus-add" },
            r#type: "button",
            disabled,
            title: tr!("The play was challenged and stood: add a {points}-point challenge bonus (right-click for more)", points),
            "aria-label": tr!("Add a challenge bonus of {points}", points),
            onmousedown: move |event| event.stop_propagation(),
            ondoubleclick: move |event| event.stop_propagation(),
            onkeydown: move |event| event.stop_propagation(),
            onclick: move |event| {
                event.stop_propagation();
                onadd.call(());
            },
            "+{points}"
        }
    }
}

/// An X of two straight strokes, then "turn": a lost turn's mark.
#[component]
fn LostTurnContent() -> Element {
    rsx! {
        svg {
            class: "lost-turn-x",
            view_box: "0 0 10 10",
            "aria-hidden": "true",
            path { d: "M2.2 2.2L7.8 7.8M7.8 2.2L2.2 7.8" }
        }
        // i18n: After an X, a lost turn's mark on the history: "✗ turn".
        {trc!("lost turn mark", "turn")}
    }
}

/// A turn lost to challenging the play before it (double challenge), on
/// the challenger's pass: a mark only, which a click passes to the cell
/// beneath; the play's right-click menu takes it back.
#[component]
pub fn LostTurnMark() -> Element {
    rsx! {
        span {
            class: "bonus-add lost-turn on",
            title: tr!("Lost this turn challenging the play before it, which stood (double challenge). Right-click the play to take it back"),
            LostTurnContent {}
        }
    }
}

/// The lost-turn chip under double challenge: a faint chip on the play
/// shown (or the turn to play after the last play) that marks the turn
/// after the play lost to challenging it. On a play with moves after it,
/// those moves go, once the user agrees (`set_lost_turn`). Clicks on it
/// don't reach the cell beneath.
#[component]
pub fn LostTurnChip(
    #[props(default)] shown: bool,
    #[props(default)] disabled: bool,
    onlose: EventHandler<()>,
) -> Element {
    rsx! {
        button {
            class: if shown { "bonus-add lost-turn shown" } else { "bonus-add lost-turn" },
            r#type: "button",
            disabled,
            title: tr!("The play was challenged and stood: the challenger loses the turn after it (double challenge; right-click for more)"),
            "aria-label": tr!("The challenger lost the turn after the play"),
            onmousedown: move |event| event.stop_propagation(),
            ondoubleclick: move |event| event.stop_propagation(),
            onkeydown: move |event| event.stop_propagation(),
            onclick: move |event| {
                event.stop_propagation();
                onlose.call(());
            },
            LostTurnContent {}
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_shortcuts_mark_the_play_shown_or_the_last_made() {
        let event = |player: usize, description: &str| EventSummary {
            player,
            rack: String::new(),
            description: description.into(),
            score: 0,
            total: 0,
        };
        let mut events = vec![event(0, "8D QI"), event(1, "9C ZA"), event(0, "7H AB")];
        // The one shown in the history, else the one before.
        assert_eq!(play_to_mark(&events, 1, true), Some(1));
        assert_eq!(play_to_mark(&events, 1, false), Some(0));
        assert_eq!(play_to_mark(&events, 0, false), None);
        // At the end none is shown: the last play, past its bonus.
        assert_eq!(play_to_mark(&events, 3, true), Some(2));
        events.push(event(0, CHALLENGE));
        assert_eq!(play_to_mark(&events, 4, true), Some(2));
        assert_eq!(play_to_mark(&events, 4, false), Some(2));
        assert_eq!(play_to_mark(&events, 3, true), Some(2));
        // Under double challenge, the play the turn was lost to.
        let lost = [event(0, "8D QI"), event(1, "-")];
        assert_eq!(play_to_mark(&lost, 2, false), Some(0));
        assert_eq!(play_to_mark(&[], 0, true), None);
    }

    #[test]
    fn a_move_after_a_play_goes_past_its_bonus() {
        let event = |player: usize, description: &str| EventSummary {
            player,
            rack: String::new(),
            description: description.into(),
            score: 0,
            total: 0,
        };
        let events = [event(0, "8D QI"), event(0, CHALLENGE), event(1, "9C ZA")];
        assert_eq!(commit_at(&events, 0), 0);
        assert_eq!(commit_at(&events, 1), 2);
        assert_eq!(commit_at(&events, 2), 2);
        assert_eq!(commit_at(&events, 3), 3);
        assert_eq!(commit_at(&[], 0), 0);
    }

    /// The Challenge button is for the play selected: the history's when it
    /// was clicked last or no other is selected, and never an unselected one.
    #[test]
    fn the_challenge_button_is_for_the_play_selected() {
        crate::score_edit::tests::with_state(|mut state| {
            state.settings.write().lexicon = "CSW24".into();
            let mut record =
                crate::score_edit::tests::record(&[[0, 0], [66, 0], [71, 0], [71, 20], [71, 20]]);
            record.gcg = "#player1 One One\n#player2 Two Two\n>One: AEINRST 8D RETAINS +66 66\n>One:  (challenge) +5 71\n>Two: DOU 9C DUO +20 20\n>One: EEE -EE +0 71\n".into();
            state.record.set(Some(record));
            assert!(state.offers_challenge());
            for (cursor, play) in [
                (0, Some(0)),
                (1, Some(0)),
                (2, Some(2)),
                (3, None),
                (4, None),
            ] {
                state.cursor.set(cursor);
                let play = play.map(ChallengedPlay::Made);
                assert_eq!(state.challenged_play(), play, "at {cursor}");
            }
            state.cursor.set(2);
            let choice = crate::annotation::tests::sim_play("9C DUO", 20, 50.0, 20.0, 1);
            let mv = choice.mv.clone();
            state.choices.set(vec![choice]);
            state.selected.set(Some(0));
            let marked = Some(ChallengedPlay::ToCommit(mv.clone()));
            assert_eq!(state.challenged_play(), marked);
            state.challenge_selected_play();
            state.challenge_selected_play();
            assert_eq!(state.bonus_count(&mv.ucgi), 2);
            state.text_panel.set(crate::layout::PanelId::History);
            assert_eq!(state.challenged_play(), Some(ChallengedPlay::Made(2)));
            state.text_panel.set(crate::layout::PanelId::Rack);
            state.analysis_tab.set(EngineTab::Threats);
            assert_eq!(state.challenged_play(), None);
            state.analysis_tab.set(EngineTab::Moves);
            state.busy.set(true);
            assert_eq!(state.challenged_play(), None);
        });
    }

    /// Committed again, a play keeps the bonus the game has for it; another
    /// play at its turn has none.
    #[test]
    fn a_play_committed_again_has_its_recorded_bonus() {
        crate::score_edit::tests::with_state(|mut state| {
            let mut record = crate::score_edit::tests::record(&[[0, 0], [66, 0], [71, 0]]);
            record.gcg = "#player1 One One\n#player2 Two Two\n>One: AEINRST 8D RETAINS +66 66\n>One:  (challenge) +5 71\n".into();
            state.record.set(Some(record));
            state.cursor.set(0);
            assert_eq!(state.recorded_bonus("8D RETAINS"), Some(5));
            assert_eq!(state.recorded_bonus("8d RETAINS"), Some(5));
            assert_eq!(state.recorded_bonus("8D ANESTRI"), None);
            state.cursor.set(2);
            assert_eq!(state.recorded_bonus("8D RETAINS"), None);
        });
    }

    #[test]
    fn the_last_event_goes_with_its_notes() {
        let gcg = "#player1 a A\n#player2 b B\n>a: AEINRST 8D RETAINS +66 66\n>b: DEIOSTU - +0 0\n#note #unsuccessful-challenge\n";
        assert_eq!(
            without_last_event(gcg).unwrap(),
            "#player1 a A\n#player2 b B\n>a: AEINRST 8D RETAINS +66 66\n"
        );
        assert_eq!(without_last_event("#player1 a A\n"), None);
    }

    #[test]
    fn a_lost_turn_is_a_mark_in_the_note() {
        assert!(is_lost_turn("#unsuccessful-challenge"));
        assert!(is_lost_turn("#unsuccessful-challenge close call"));
        assert!(!is_lost_turn("unsuccessful challenge"));
        assert_eq!(
            note_text("#unsuccessful-challenge close call"),
            "close call"
        );
        assert_eq!(
            with_lost_turn("close call", true),
            "#unsuccessful-challenge\nclose call"
        );
        assert_eq!(
            note_text("#unsuccessful-challenge\nclose call"),
            "close call"
        );
        assert_eq!(with_lost_turn("", true), LOST_TURN);
        assert_eq!(with_lost_turn("#unsuccessful-challenge", false), "");
        assert_eq!(
            with_lost_turn("#unsuccessful-challenge x", true),
            "#unsuccessful-challenge\nx"
        );
    }

    const GAME: &str = "#player1 alice Alice\n#player2 bob Bob\n\
>alice: AEINRST 8D RETAINS +66 66\n\
#note nice\n\
>bob: ADELOUZ 7I ZOA +34 34\n\
>alice: DEFGORU J4 FEUD +27 93\n\
>bob: AEJLOPU K9 JAPE +38 72\n";

    #[test]
    fn a_bonus_follows_the_play_and_moves_its_players_totals() {
        let added = with_bonus(GAME, 0, Some(5)).unwrap();
        assert_eq!(
            added,
            "#player1 alice Alice\n#player2 bob Bob\n\
>alice: AEINRST 8D RETAINS +66 66\n\
#note nice\n\
>alice:  (challenge) +5 71\n\
>bob: ADELOUZ 7I ZOA +34 34\n\
>alice: DEFGORU J4 FEUD +27 98\n\
>bob: AEJLOPU K9 JAPE +38 72\n"
        );
        // The bonus is event 1 now; taking it off gives the game back.
        assert_eq!(with_bonus(&added, 0, None).unwrap(), GAME);
        // Nothing to take off, or a bonus already there.
        assert_eq!(with_bonus(GAME, 1, None), None);
        assert_eq!(with_bonus(&added, 0, Some(5)), None);
    }

    #[test]
    fn a_lost_turn_is_found_past_the_plays_bonus() {
        let event = |description: &str, player: usize| EventSummary {
            player,
            rack: String::new(),
            description: description.into(),
            score: 0,
            total: 0,
        };
        // A play with a bonus and a lost turn, then one with a lost turn
        // alone, then one answered by a play.
        let events = [
            event("8D RETAINS", 0),
            event(CHALLENGE, 0),
            event("-", 1),
            event("J4 FEUD", 0),
            event("-", 1),
            event("K9 JAPE", 0),
            event("7I ZOA", 1),
        ];
        assert_eq!(after_challenge(&events, 0), 2);
        assert_eq!(answering_pass(&events, 0), Some(2));
        assert_eq!(answering_pass(&events, 3), Some(4));
        assert_eq!(answering_pass(&events, 5), None);
        // Each turn after a play of the other player's can be lost
        // challenging it, past its bonus; a turn after one's own, or the
        // first, can't.
        assert_eq!(lost_turn_play(&events, 2), Some(0));
        assert_eq!(lost_turn_play(&events, 4), Some(3));
        assert_eq!(lost_turn_play(&events, 6), Some(5));
        assert_eq!(lost_turn_play(&events, 3), None);
        assert_eq!(lost_turn_play(&events, 0), None);
    }

    #[test]
    fn only_plays_of_tiles_take_a_bonus() {
        let event = |description: &str, player: usize| EventSummary {
            player,
            rack: String::new(),
            description: description.into(),
            score: 0,
            total: 0,
        };
        let events = [
            event("8D RETAINS", 0),
            event("-ABC", 1),
            event("J4 FEUD", 0),
            event("--", 0),
            event("-", 1),
            event("(AEI)", 0),
        ];
        let takes: Vec<bool> = (0..events.len())
            .map(|at| takes_bonus(&events, at))
            .collect();
        assert_eq!(takes, [true, false, false, false, false, false]);
    }
}
