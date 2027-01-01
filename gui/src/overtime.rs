//! Overtime penalties taken off by hand: Game ▸ Overtime penalties…, or a
//! right-click on a turn in the history, once the game is over. Each is a
//! `(time)` line at the end of the GCG, as a game against MAGPIE on clocks
//! records its own (play.rs).

use crate::bonus::{nickname_of, with_total_moved};
use crate::components::settings::NumberInput;
use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::EventSummary;

/// How a GCG records a time penalty.
pub const TIME: &str = "(time)";

/// The most points a penalty can take off.
const MOST_PENALTY: f64 = 10_000.0;

/// The points each player lost for going over time.
pub fn penalties(events: &[EventSummary]) -> [u32; 2] {
    let mut penalties = [0; 2];
    for event in events.iter().filter(|event| event.description == TIME) {
        penalties[event.player.min(1)] += event.score.unsigned_abs();
    }
    penalties
}

/// The points a time penalty's line takes off, as it writes them ("-10").
fn line_points(line: &str) -> Option<i64> {
    line.split_once(TIME)?
        .1
        .split_whitespace()
        .next()?
        .parse()
        .ok()
}

/// `gcg` without its time penalties and the notes on them, the totals after
/// each given its points back.
fn without_penalties(gcg: &str) -> String {
    let mut lines: Vec<String> = Vec::new();
    let mut given_back: Vec<(String, i64)> = Vec::new();
    let mut after_penalty = false;
    for line in gcg.lines() {
        if let Some(nickname) = nickname_of(line) {
            after_penalty = false;
            if let (true, Some(points)) = (line.contains(TIME), line_points(line)) {
                given_back.push((nickname.to_string(), -points));
                after_penalty = true;
                continue;
            }
            let back: i64 = given_back
                .iter()
                .filter(|(who, _)| who == nickname)
                .map(|(_, points)| points)
                .sum();
            if back != 0 {
                lines.push(with_total_moved(line, back));
                continue;
            }
        } else if after_penalty && line.starts_with("#note") {
            continue;
        }
        lines.push(line.to_string());
    }
    lines.join("\n") + "\n"
}

impl AppState {
    /// Whether overtime penalties can be set: the game is over, and isn't
    /// one against MAGPIE, whose clocks set its own.
    pub fn can_set_overtime(&self) -> bool {
        self.session().is_none()
            && !*self.busy.read()
            && !*self.thinking.read()
            && self
                .record
                .read()
                .as_ref()
                .is_some_and(|record| record.ended)
    }

    /// Sets the points each player loses for going over time; 0 for none.
    pub fn set_overtime(mut self, points: [u32; 2]) {
        if !self.can_set_overtime() {
            return;
        }
        let Some(engine) = self.engine() else { return };
        let Some(record) = self.record.read().clone() else {
            return;
        };
        if penalties(&record.events()) == points {
            return;
        }
        let gcg = crate::play::with_time_penalties(&without_penalties(&record.gcg), points);
        let at_end = *self.cursor.read() >= record.event_count();
        let cursor = *self.cursor.read();
        self.stop_analysis();
        self.busy.set(true);
        spawn_forever(async move {
            match engine
                .import_gcg(&gcg, &record.lexicon, Some(&record.lexicon))
                .await
            {
                Ok(updated) => {
                    let end = updated.event_count();
                    self.set_record(updated, if at_end { end } else { cursor.min(end) });
                }
                Err(error) => self.report(tr!("The time penalties weren't added: {error}", error)),
            }
            self.busy.set(false);
        });
    }
}

/// Each player's points off for going over time.
#[component]
pub fn OvertimeDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let (players, now) = {
        let record = state.record.peek();
        record
            .as_ref()
            .map(|record| (record.players.clone(), penalties(&record.events())))
            .unwrap_or_default()
    };
    let mut points = use_signal(|| now);
    let step = f64::from(state.settings.peek().magpie_overtime_penalty.max(1));
    rsx! {
        h2 { {tr!("Overtime penalties")} }
        p { class: "muted small",
            {tr!("Points each player loses for going over their time, taken off at the end of the game. 0 for none.")}
        }
        form {
            onsubmit: move |event| {
                event.prevent_default();
                dialog.set(None);
                state.set_overtime(*points.peek());
            },
            for (seat, name) in players.into_iter().enumerate() {
                label { key: "{seat}", class: "setting-row",
                    span { class: "setting-label", "{name}" }
                    NumberInput {
                        // i18n: {player} is a player's name.
                        label: tr!("Points off {player}'s score", player = name),
                        value: f64::from(points.read()[seat]),
                        min: 0.0,
                        max: MOST_PENALTY,
                        step,
                        onchange: move |value: f64| points.write()[seat] = value as u32,
                    }
                }
            }
            div { class: "actions",
                button { r#type: "button", onclick: move |_| dialog.set(None), {tr!("Cancel")} }
                button { class: "primary", r#type: "submit", {trc!("verb", "Save")} }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::play::with_time_penalties;

    const GCG: &str = "#player1 ann Ann\n#player2 bob Bob\n>ann: AEINRST 8D RETAINS +66 66\n>bob: DEIOSTU 9C DUO +20 20\n>ann:  (EIST) +8 74\n";

    #[test]
    fn penalties_come_off_as_they_went_on() {
        let with = with_time_penalties(GCG, [30, 10]);
        assert_ne!(with, GCG);
        assert_eq!(without_penalties(&with), GCG);
        assert_eq!(without_penalties(GCG), GCG);
    }

    /// A file can have the penalty before the points for the tiles left.
    #[test]
    fn totals_after_a_penalty_get_its_points_back() {
        let early = GCG.replace(
            ">ann:  (EIST) +8 74",
            ">ann:  (time) -10 56\n#note slow\n>ann:  (EIST) +8 64",
        );
        assert_eq!(without_penalties(&early), GCG);
    }
}
