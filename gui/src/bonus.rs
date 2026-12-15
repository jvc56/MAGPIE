//! The challenge bonus. Right-clicking a play in the history opens a pill
//! with − and + either side of its bonus in points, a bonus at a time
//! (D18); a green badge on the play shows it. The bonus is a `(challenge)`
//! line after the play in the GCG; changing it moves that player's later
//! totals, and the engine reads the record again. In Moves, the same −
//! and + head the play's right-click menu, and mark it to be committed
//! with as many bonuses as they show. + and − on the selected
//! play do the same.

use crate::state::{AnalysisKind, AppState};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{EventSummary, GameAction, Move, MoveKind, SimAdjustment};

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

/// `text` as a note, with the lost-turn mark first when `lost` is set.
pub fn with_lost_turn(text: &str, lost: bool) -> String {
    let text = note_text(text);
    match (lost, text.is_empty()) {
        (true, true) => LOST_TURN.to_string(),
        (true, false) => format!("{LOST_TURN} {text}"),
        (false, _) => text,
    }
}

/// Whether the event at `index` is a pass, as a GCG records one.
pub fn is_pass(events: &[EventSummary], index: usize) -> bool {
    events
        .get(index)
        .is_some_and(|event| event.description == "-")
}

/// The pass that answers the play at `index`: the next event, a pass by the
/// other player, which can be a turn lost to challenging the play.
pub fn answering_pass(events: &[EventSummary], index: usize) -> Option<usize> {
    let event = events.get(index)?;
    let next = index + 1;
    (is_pass(events, next) && events[next].player != event.player).then_some(next)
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

/// The last number on an event line: the player's total.
fn total_of(line: &str) -> Option<i64> {
    line.split_whitespace().last()?.parse().ok()
}

/// `line` with its total moved by `delta`.
fn with_total_moved(line: &str, delta: i64) -> String {
    let Some(total) = total_of(line) else {
        return line.to_string();
    };
    let trimmed = line.trim_end();
    let start = trimmed.rfind(char::is_whitespace).map_or(0, |at| at + 1);
    format!("{}{}", &trimmed[..start], total + delta)
}

/// The nickname an event line is recorded under.
fn nickname_of(line: &str) -> Option<&str> {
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

    /// The challenge bonus shortcuts: one bonus more (`up`) or one fewer
    /// on the play selected. In the history (the panel clicked last) that
    /// is the play shown; otherwise the play selected alone in Moves, to
    /// commit with its bonuses.
    /// Under double challenge, + marks the play in Moves as challenged (its
    /// challenger loses their turn) and − unmarks it.
    pub fn step_selected_bonus(self, up: bool) {
        let step = self.challenge_bonus_points();
        let double = self.challenge_rule() == magpie_client::types::ChallengeRule::Double;
        if step == 0 && !double {
            return;
        }
        if *self.text_panel.peek() == crate::layout::PanelId::History {
            if step == 0 {
                return;
            }
            let Some(record) = self.record.read().clone() else {
                return;
            };
            let events = record.events();
            let cursor = *self.cursor.read();
            // Between a play and its bonus, the play.
            let index = if cursor > 0 && challenge_bonus(&events, cursor - 1).is_some() {
                cursor - 1
            } else {
                cursor
            };
            let now = challenge_bonus(&events, index).map(|bonus| bonus.score.max(0) as u32);
            if now.is_none() && !takes_bonus(&events, index) {
                return;
            }
            let now = now.unwrap_or(0);
            let points = if up {
                now + step
            } else {
                now.saturating_sub(step)
            };
            if points != now {
                self.set_challenge_bonus(index, Some(points));
            }
            return;
        }
        if *self.analysis_tab.peek() != crate::tabs::EngineTab::Moves {
            return;
        }
        let picked = self.picked_choices();
        let [choice] = picked.as_slice() else {
            return;
        };
        if !self.can_mark_bonus(&choice.mv) {
            return;
        }
        let count = self.bonus_count(&choice.mv.ucgi);
        let count = if double {
            u32::from(up)
        } else if up {
            count + 1
        } else {
            count.saturating_sub(1)
        };
        self.set_bonus_count(&choice.mv.ucgi, count);
    }

    /// How many challenges the move about to be committed was marked with
    /// (by the engine's notation, or as the move is written): bonuses, or
    /// under double challenge, one for the challenger's lost turn. The
    /// marks go with the commit.
    pub(crate) fn take_commit_marks(mut self, mv: &str) -> Option<u32> {
        let marked = std::mem::take(&mut *self.commit_bonus.write());
        let choices = self.choices.read();
        let count = marked.iter().find_map(|(ucgi, count)| {
            let hit = ucgi == mv
                || choices.iter().any(|choice| {
                    choice.mv.ucgi == *ucgi && choice.mv.text.eq_ignore_ascii_case(mv)
                });
            hit.then_some(*count)
        })?;
        (count > 0).then_some(count)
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
    /// 0 under double challenge.
    pub fn challenge_bonus_points(&self) -> u32 {
        match self.live_rule() {
            Some(
                magpie_client::types::ChallengeRule::Double
                | magpie_client::types::ChallengeRule::Void,
            ) => 0,
            Some(_) => self.settings.read().challenge_bonus,
            None => {
                let lexicon = self.game_lexicon();
                self.settings.read().bonus_for(&lexicon)
            }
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
    /// marking it records that pass. The turn shown stays the same.
    pub fn set_lost_turn(mut self, index: usize, lost: bool) {
        // Analyze game goes on with the game edited (game_analysis.rs).
        if self.session().is_some() || *self.busy.read() || *self.thinking.read() {
            return;
        }
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let events = record.events();
        let action = if let Some(pass) = answering_pass(&events, index) {
            let note = with_lost_turn(record.note(pass), lost);
            if note == record.note(pass) {
                return;
            }
            GameAction::Note { at: pass + 1, note }
        } else if lost && index + 1 == events.len() && !record.ended {
            // The pass is the next player's: with the rack typed for that
            // turn, or the one the game holds, which the engine needs.
            let end = events.len();
            let rack = if *self.cursor.read() == end {
                self.rack.read().clone()
            } else {
                String::new()
            };
            let rack = if rack.is_empty() {
                record
                    .position(end)
                    .map(|position| position.racks[position.on_turn].concat())
                    .unwrap_or_default()
            } else {
                rack
            };
            GameAction::Commit {
                at: end,
                rack,
                mv: "pass".into(),
                note: LOST_TURN.into(),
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
                    // A pass recorded at the end is shown, as a commit is.
                    let at = if records_pass { end } else { cursor.min(end) };
                    self.set_record(update.record, at);
                }
                Err(error) => self.report(format!("The lost turn couldn't be recorded: {error}")),
            }
            self.busy.set(false);
        });
    }

    /// Records the turn lost to a challenge that waited for the
    /// challenger's rack (`pending_lost_turn`), now typed at that turn: a
    /// pass with the lost-turn mark. Returns whether it did.
    pub fn record_pending_lost_turn(mut self) -> bool {
        let Some((gcg, end)) = self.pending_lost_turn.peek().clone() else {
            return false;
        };
        let Some(record) = self.record.read().clone() else {
            return false;
        };
        if record.gcg != gcg || record.event_count() != end {
            self.pending_lost_turn.set(None);
            return false;
        }
        let rack = self.rack.read().clone();
        if *self.cursor.read() != end || rack.is_empty() {
            return false;
        }
        let Some(engine) = self.engine() else {
            return false;
        };
        self.pending_lost_turn.set(None);
        self.stop_analysis();
        self.busy.set(true);
        spawn_forever(async move {
            let action = GameAction::Commit {
                at: end,
                rack,
                mv: "pass".into(),
                note: LOST_TURN.into(),
            };
            match engine.apply(&record, &action).await {
                Ok(update) => {
                    let at = update.record.event_count();
                    self.set_record(update.record, at);
                    self.focus_rack_box();
                }
                Err(error) => self.report(format!("The lost turn wasn't recorded: {error}")),
            }
            self.busy.set(false);
        });
        true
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
                Err(error) => {
                    self.report(format!("The challenge bonus couldn't be changed: {error}"))
                }
            }
            self.busy.set(false);
        });
    }
}

/// A play's challenge bonus, `total` points, as a green badge beside its
/// word: shown only, set from the play's right-click menu (`BonusPill`).
#[component]
pub fn BonusBadge(total: u32) -> Element {
    rsx! {
        span { class: "bonus-badge", title: "Challenge bonus of {total}", "+{total}" }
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
            "aria-label": "Challenge bonus",
            title: "Challenge bonus",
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
                title: "One challenge bonus fewer",
                "aria-label": "One challenge bonus fewer",
                onclick: move |_| onchange.call(down),
                "−"
            }
            span { class: if total == 0 { "bonus-value none" } else { "bonus-value" }, "aria-live": "polite", "{shown}" }
            button {
                class: "step add",
                r#type: "button",
                disabled,
                title: "The play was challenged and stood: add a {step}-point challenge bonus",
                "aria-label": "Add a challenge bonus of {step}",
                onclick: move |_| onchange.call(up),
                "+"
            }
        }
    }
}

/// A play's challenge bonus, opened by right-clicking it: `BonusSteps`
/// alone in a pill at the pointer (`x`, `y`), which stays open while the
/// bonus is stepped. A click elsewhere or Esc closes it.
#[component]
pub fn BonusPill(
    x: f64,
    y: f64,
    total: u32,
    step: u32,
    #[props(default)] disabled: bool,
    onchange: EventHandler<u32>,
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
            class: "bonus-pill",
            role: "dialog",
            "aria-label": "Challenge bonus",
            tabindex: "-1",
            style: "left: min({x}px, calc(100vw - 150px)); top: min({y}px, calc(100vh - 50px));",
            onmounted: move |element| async move {
                let _ = element.data().set_focus(true).await;
            },
            onkeydown: move |event| {
                if event.key() == Key::Escape {
                    event.stop_propagation();
                    onclose.call(());
                }
            },
            BonusSteps { total, step, disabled, onchange }
        }
    }
}

/// A play's lost-turn chip under double challenge: off, a faint chip that
/// marks the next turn as lost to challenging the play; on, a chip that
/// unmarks it. Clicks on it don't reach the cell beneath.
#[component]
pub fn LostTurnChip(
    lost: bool,
    /// On the challenger's pass, the turn they lost, rather than on the
    /// play they challenged.
    #[props(default)]
    on_pass: bool,
    #[props(default)] shown: bool,
    #[props(default)] disabled: bool,
    onchange: EventHandler<bool>,
) -> Element {
    let class = match (lost, shown) {
        (true, _) => "bonus-add lost-turn on",
        (false, true) => "bonus-add lost-turn shown",
        (false, false) => "bonus-add lost-turn",
    };
    let title = if on_pass {
        "Lost this turn challenging the play before it, which stood (double challenge): click to unmark it"
    } else if lost {
        "The other player challenged this play and lost their turn (double challenge): click to unmark it"
    } else {
        "The other player challenged this play and it stood: they lose their turn (double challenge)"
    };
    rsx! {
        button {
            class,
            r#type: "button",
            disabled,
            title,
            "aria-pressed": lost,
            "aria-label": "Challenged: the challenger lost a turn",
            onmousedown: move |event| event.stop_propagation(),
            ondoubleclick: move |event| event.stop_propagation(),
            onkeydown: move |event| event.stop_propagation(),
            onclick: move |event| {
                event.stop_propagation();
                onchange.call(!lost);
            },
            "✗ turn"
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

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
            "#unsuccessful-challenge close call"
        );
        assert_eq!(with_lost_turn("", true), LOST_TURN);
        assert_eq!(with_lost_turn("#unsuccessful-challenge", false), "");
        assert_eq!(
            with_lost_turn("#unsuccessful-challenge x", true),
            "#unsuccessful-challenge x"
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
