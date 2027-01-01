use crate::bonus::{
    after_challenge, answering_pass, challenge_bonus, is_lost_turn, lost_turn_markable,
    lost_turn_play, note_text, phony_withdrawal, takes_bonus, BonusAddChip, BonusBadge,
    ChallengePopover, LostTurnChip, LostTurnMark,
};
use crate::game_analysis::TurnStatus;
use crate::state::{AppState, HistoryGrades};
use dioxus::prelude::*;
use magpie_client::types::{display_move_text, ChallengeRule, EventSummary};

#[component]
pub fn HistoryPanel() -> Element {
    let state = use_context::<AppState>();
    let settings = state.settings;
    let record = state.record.read().clone();
    let cursor = *state.cursor.read();
    // The turn the win % graph points at, under the analysis summary.
    let graph_hover = *state.win_graph_hover.read();
    let Some(record) = record else {
        return rsx! { div { class: "empty", {tr!("No game.")} } };
    };
    let events = record.events();
    // A position loaded from a CGP has no moves before it; its history
    // starts with the first move made from it.
    if events.is_empty() {
        let from_position = record.gcg.lines().any(|line| line.starts_with("#cgp "));
        return rsx! {
            div { class: "empty",
                if from_position {
                    {tr!("A CGP position is loaded, so there is no history yet: the moves made from it will show here.")}
                } else {
                    {tr!("No moves yet.")}
                }
            }
        };
    }
    let hidden = settings.read().hide_spoilers;
    let notation = state.notation();
    let show_racks = settings.read().history_racks;
    let show_scores = settings.read().history_scores;
    // Scores edited for a what-if move the totals after them (score_edit.rs).
    let shifts = state.score_shifts();
    let playing = state.session().is_some();
    let magpie_seat = state.hidden_magpie_seat();
    let busy = *state.busy.read() || *state.thinking.read();
    // The chip on a play adds or takes off its challenge bonus; while
    // Analyze game runs too, which goes on with the game edited.
    let can_edit = !playing && !busy;
    let can_overtime = state.can_set_overtime();
    let bonus_points = state.challenge_bonus_points();
    // The play shown has the rule's chip: under double challenge, one that
    // marks the turn after it lost (on the game's last play only); under a
    // bonus rule, one that adds a bonus. Its right-click has the same.
    let double = state.challenge_rule() == ChallengeRule::Double;
    let last_event = events.len().checked_sub(1);
    let ended = record.ended;
    // After the last move, the turn to play: a cell of its own, in the
    // player to move's column, that goes to it (with the rack the record
    // has for it), in the last row or a row of its own.
    let mut rows = history_rows(&events);
    let end = events.len();
    // The last event with a cell of its own: the game's end is its.
    let last_cell = rows.iter().flatten().flatten().copied().max();
    // A game lost on time: a row across the history says so at its end,
    // and nobody is to play.
    let time_loss = state.time_loss().map(|(loser, clock)| {
        let name = record.players.get(loser).cloned().unwrap_or_default();
        let left = clock.remaining(loser, 2, 0.0);
        (name, crate::play::clock_text(left))
    });
    let next_cell = if ended || record.played_out || time_loss.is_some() {
        None
    } else {
        let seat = record
            .positions
            .last()
            .map_or(0, |snapshot| snapshot.on_turn.min(1));
        let last_seat = rows
            .last()
            .and_then(|row| row.iter().rposition(Option::is_some))
            .unwrap_or(1);
        if seat > last_seat {
            Some((rows.len() - 1, seat))
        } else {
            rows.push([None, None]);
            Some((rows.len() - 1, seat))
        }
    };
    // Under double challenge, the game's last play, when its challenger's
    // lost turn can be marked on the turn to play.
    let losable = last_event
        .map(|last| {
            if last > 0 && challenge_bonus(&events, last - 1).is_some() {
                last - 1
            } else {
                last
            }
        })
        .filter(|play| {
            double
                && can_edit
                && !(hidden && *play >= cursor)
                && after_challenge(&events, *play) == end
                && lost_turn_markable(&events, *play, ended)
        });
    // The play whose challenges are open, from right-clicking it, and
    // where: its bonus, and its challenger's lost turn.
    let mut dialog = state.dialog;
    let mut bonus_menu = use_signal(|| None::<(usize, f64, f64)>);
    let popover = (*bonus_menu.read()).and_then(|(index, x, y)| {
        let event = events.get(index)?;
        let total = challenge_bonus(&events, index).map(|bonus| bonus.score.max(0) as u32);
        let bonus_step = if total.is_some() || takes_bonus(&events, index) {
            bonus_points
        } else {
            0
        };
        let lost = if double {
            challenge_lost(&record, &events, index)
        } else {
            None
        };
        (bonus_step > 0 || lost.is_some() || can_overtime).then(|| {
            let name = |seat: usize| record.players.get(seat).cloned().unwrap_or_default();
            (
                index,
                x,
                y,
                total.unwrap_or(0),
                bonus_step,
                lost,
                name(event.player),
                name(1 - event.player.min(1)),
            )
        })
    });
    // The turns' marks (grades, Analyze game's progress) go in a gutter
    // between the turn's number and the play, kept while any turn has one,
    // so a play doesn't move when it is marked.
    let graded = graded_seats(state, &events);
    let marked =
        (0..events.len()).any(|index| shown_status(state, &events, graded, index).is_some());
    rsx! {
        div { class: "table-scroll history-scroll",
            table {
                class: if marked { "history with-marks" } else { "history" },
                // Down or right goes to the next event, up or left to the
                // one before, and the current event's cell takes the focus.
                onkeydown: move |event| {
                    let forward = match event.key() {
                        Key::ArrowDown | Key::ArrowRight => true,
                        Key::ArrowUp | Key::ArrowLeft => false,
                        _ => return,
                    };
                    if event.modifiers().ctrl() || event.modifiers().alt() || event.modifiers().meta() {
                        return;
                    }
                    event.prevent_default();
                    state.step_event(forward);
                    document::eval(
                        "requestAnimationFrame(() => { const cell = document.querySelector('table.history td[aria-current=\"step\"]'); if (cell) { cell.focus(); cell.scrollIntoView({block: 'nearest'}); } });",
                    );
                },
                thead {
                    tr {
                        th { class: "turn", "#" }
                        th { "{record.players[0]}" }
                        th { "{record.players[1]}" }
                    }
                }
                tbody {
                    for (row_idx, row) in rows.into_iter().enumerate() {
                        tr { key: "{row_idx}",
                            td { class: "muted turn", "{row_idx + 1}" }
                            for (seat, cell) in row.into_iter().enumerate() {
                                if let Some(index) = cell {
                                    {
                                        let event = &events[index];
                                        // Tiles played through, as their letters in parentheses.
                                        // A turn lost to a challenge reads as one.
                                        let passed = event.description == "-";
                                        let lost_here = passed && is_lost_turn(record.note(index));
                                        // What MAGPIE exchanged stays its own, as its racks do.
                                        let private = (magpie_seat == Some(event.player))
                                            .then(|| crate::play::private_exchange(&event.description))
                                            .flatten();
                                        let description = if lost_here {
                                            // i18n: a turn lost to a challenge (double challenge), in the game's history.
                                            tr!("lost turn").to_string()
                                        } else if passed {
                                            trc!("noun", "pass").to_string()
                                        } else if let Some(private) = private {
                                            notation.move_text(&private)
                                        } else {
                                            let text = record
                                                .position(index)
                                                .map(|position| display_move_text(&position, &event.description))
                                                .unwrap_or_else(|_| event.description.clone());
                                            notation.move_text(&text)
                                        };
                                        // Spoilers hidden: the move to come is hidden,
                                        // and after it, the racks too.
                                        let upcoming = hidden && index >= cursor;
                                        // MAGPIE's racks stay its own in a game against
                                        // it, unless the settings show them.
                                        let magpie_rack = magpie_seat == Some(event.player);
                                        let rack = if magpie_rack {
                                            String::new()
                                        } else if hidden && index > cursor {
                                            "•••".to_string()
                                        } else {
                                            event.rack.clone()
                                        };
                                        // A cell goes to the position the move was
                                        // played from, and is current there (and,
                                        // for a play with a challenge bonus or a
                                        // phony taken back, between the two).
                                        let bonus = challenge_bonus(&events, index);
                                        let withdrawal = phony_withdrawal(&events, index);
                                        let follow = bonus.or(withdrawal);
                                        // The tiles left at the end (and any time penalty)
                                        // go to the game's end, its winner shown.
                                        let to_end = events[index..].iter().all(is_rack_points);
                                        let target = if to_end { end } else { index };
                                        let current = if to_end {
                                            cursor == end && Some(index) == last_cell
                                        } else {
                                            cursor == index || (follow.is_some() && cursor == index + 1)
                                        };
                                        let bonus_score = bonus.map(|bonus| bonus.score);
                                        // A time penalty at the game's end shows on its
                                        // player's last turn, with a chip.
                                        let time = time_penalty(&events, index).map(|at| (at, events[at].score));
                                        // The play's score with its bonus, or with the
                                        // points taken back, as it counted, and any
                                        // time penalty.
                                        let counted = event.score
                                            + follow.map_or(0, |follow| follow.score)
                                            + time.map_or(0, |(_, points)| points);
                                        let score = if counted < 0 { counted.to_string() } else { format!("+{counted}") };
                                        let score_title = match (bonus_score, withdrawal) {
                                            (Some(points), _) => tr!("{score} for the play, and {bonus} challenge bonus", score = event.score, bonus = points),
                                            (None, Some(_)) => tr!("{score} for the play, taken back when it was challenged off", score = event.score),
                                            (None, None) => String::new(),
                                        };
                                        let time_title = time.map(|(_, points)| trn!("{n} point off for going over time on the clock", "{n} points off for going over time on the clock", -points));
                                        let score_title = match (&time_title, score_title.is_empty()) {
                                            // i18n: {penalty} says the points taken off for going over time.
                                            (Some(time_title), true) => tr!("{score} for the turn; {penalty}", score = event.score, penalty = time_title),
                                            (Some(time_title), false) => format!("{score_title}; {time_title}"),
                                            (None, _) => score_title,
                                        };
                                        let game_total = match time {
                                            Some((at, _)) => events[at].total,
                                            None => follow.map_or(event.total, |follow| follow.total),
                                        };
                                        let after = match time {
                                            Some((at, _)) => at + 1,
                                            None => index + if follow.is_some() { 2 } else { 1 },
                                        };
                                        let shift = shifts.get(after).map_or(0, |shift| shift[event.player.min(1)]);
                                        let total = game_total + shift;
                                        let total_class = if shift != 0 { "num strong move-total edited" } else { "num strong move-total" };
                                        let total_title = if shift != 0 {
                                            // i18n: a total changed by a score edited for a what-if: {change} is how ("110 (+12)"), {total} the game's own total.
                                            tr!("Edited, {change}; {total} in the game", change = crate::score_edit::score_change(total, game_total), total = game_total)
                                        } else {
                                            String::new()
                                        };
                                        let challenged_off = withdrawal.is_some();
                                        // A play the record scores otherwise than the
                                        // board: its score (and the totals) as recorded,
                                        // marked, with the board's on pointing at it.
                                        let misscore = record.board_score(index).map(|board| {
                                            // i18n: a play the game's record scores otherwise than the board: its score as recorded, and as the board scores it.
                                            let recorded = tr!("Recorded {score}; the board scores {board}", score = event.score, board);
                                            if score_title.is_empty() { recorded } else { format!("{recorded}. {score_title}") }
                                        });
                                        let score_title = match (&misscore, challenged_off) {
                                            (Some(misscore), true) => misscore.clone(),
                                            _ => score_title,
                                        };
                                        let misscore = misscore.filter(|_| !challenged_off);
                                        // The phony words the play formed.
                                        let phonies = record
                                            .positions
                                            .get(index + 1)
                                            .map(|snapshot| snapshot.phonies.replace(',', ", "))
                                            .unwrap_or_default();
                                        let phony_title = if challenged_off {
                                            // i18n: {lexicon} is a word list's name (CSW24); {words} the play's words not in it.
                                            tr!("Challenged off: not in {lexicon}: {words}", lexicon = record.lexicon, words = phonies)
                                        } else {
                                            tr!("Stayed on, though not in {lexicon}: {words}", lexicon = record.lexicon, words = phonies)
                                        };
                                        // A note on the play, or on its challenge bonus
                                        // or withdrawal.
                                        let note = if upcoming {
                                            String::new()
                                        } else {
                                            let own = note_text(record.note(index));
                                            let on_follow = if follow.is_some() { note_text(record.note(index + 1)) } else { String::new() };
                                            if own.is_empty() { on_follow } else { own }
                                        };
                                        let who = record.players.get(event.player).cloned().unwrap_or_default();
                                        let can_lose = double && lost_turn_markable(&events, index, ended);
                                        // Whether its challenge bonus can be set here.
                                        let bonus_now = bonus_score.map_or(0, |points| points.max(0) as u32);
                                        let can_bonus = can_edit
                                            && bonus_points > 0
                                            && !upcoming
                                            && (bonus_score.is_some() || takes_bonus(&events, index));
                                        // Whether its right-click opens: a bonus, a
                                        // lost turn or overtime penalties to set.
                                        let can_challenge = can_bonus || (can_edit && !upcoming && can_lose) || can_overtime;
                                        // Under double challenge, the play before this turn
                                        // that it can be lost challenging: the turn becomes
                                        // a pass in place of its move.
                                        let lost_to = if double && can_edit && !upcoming {
                                            lost_turn_play(&events, index)
                                        } else {
                                            None
                                        };
                                        rsx! {
                                            td {
                                                key: "{seat}",
                                                class: format!(
                                                    "move-cell{}{}",
                                                    if current { " selected" } else { "" },
                                                    if graph_hover == Some(index) { " graph-hover" } else { "" },
                                                ),
                                                tabindex: "0",
                                                "aria-current": if current { "step" } else { "false" },
                                                // The rack, when it has no line of its own.
                                                title: if show_racks || rack.is_empty() { String::new() } else { tr!("Rack: {rack}", rack) },
                                                onclick: move |_| state.navigate(target),
                                                // The clicks before it went to the turn.
                                                ondoubleclick: move |_| state.select_tab(crate::state::Tab::Engine),
                                                // Right-clicking a play opens its challenges
                                                // (bonus.rs).
                                                oncontextmenu: move |event| {
                                                    if can_challenge {
                                                        event.prevent_default();
                                                        let point = event.client_coordinates();
                                                        bonus_menu.set(Some((index, point.x, point.y)));
                                                    }
                                                },
                                                onkeydown: move |event| {
                                                    if crate::components::activates(&event) {
                                                        event.prevent_default();
                                                        state.navigate(target);
                                                        return;
                                                    }
                                                    // + and − add a challenge bonus to the play and
                                                    // take one off, as its popover does; under
                                                    // double challenge, mark the turn after it lost
                                                    // and unmark it.
                                                    let modified = event.modifiers().ctrl() || event.modifiers().alt() || event.modifiers().meta();
                                                    if double {
                                                        // This turn lost, or not.
                                                        if let (false, Some(play), Key::Character(key)) = (modified, lost_to, event.key()) {
                                                            let lose = match key.as_str() {
                                                                "+" | "=" if !lost_here => Some(true),
                                                                "-" | "_" if lost_here => Some(false),
                                                                _ => None,
                                                            };
                                                            if let Some(lose) = lose {
                                                                event.prevent_default();
                                                                event.stop_propagation();
                                                                state.set_lost_turn(play, lose);
                                                            }
                                                        }
                                                        return;
                                                    }
                                                    if let (true, false, Key::Character(key)) = (can_bonus, modified, event.key()) {
                                                        let points = match key.as_str() {
                                                            "+" | "=" => Some(bonus_now + bonus_points),
                                                            "-" | "_" if bonus_now > 0 => Some(bonus_now - bonus_points.min(bonus_now)),
                                                            _ => None,
                                                        };
                                                        if let Some(points) = points {
                                                            event.prevent_default();
                                                            event.stop_propagation();
                                                            state.set_challenge_bonus(index, Some(points));
                                                        }
                                                    }
                                                },
                                                div { class: "move-body",
                                                    div { class: "move-line",
                                                        if upcoming {
                                                            span { class: "mono muted", "•••" }
                                                        } else {
                                                            // The grade goes in the gutter before the play;
                                                            // the play's chips after it;
                                                            // a phony challenged off has an ✕ after it.
                                                            if let Some(status) = shown_status(state, &events, graded, index) {
                                                                span { class: "turn-mark-slot",
                                                                    TurnMark { status }
                                                                }
                                                            }
                                                            // A turn lost to a challenge is the challenger's:
                                                            // its mark goes in their column, on the pass.
                                                            if lost_here {
                                                                LostTurnMark {}
                                                            } else if passed && !lost_here {
                                                                span { class: "pass-badge", title: tr!("A pass"), {trc!("noun", "pass")} }
                                                            } else if !phonies.is_empty() {
                                                                // A play that formed a phony, challenged
                                                                // off or not: its word in amber, with a
                                                                // raised *.
                                                                span { class: "mono phony-word", title: "{phony_title}", "{description}" }
                                                                span { class: "phony-star", title: "{phony_title}", "aria-hidden": "true", "*" }
                                                            } else {
                                                                span { class: if passed { "mono lost-turn-text" } else { "mono" },
                                                                    title: if challenged_off { tr!("Challenged off: an invalid play, taken back") } else { "" },
                                                                    "{description}"
                                                                }
                                                            }
                                                            if challenged_off {
                                                                OffMark {}
                                                            }
                                                            if !note.is_empty() {
                                                                NoteMark { seat, who: who.clone(), description: description.clone(), note: note.clone() }
                                                            }
                                                        }
                                                    }
                                                    // The play's chips, score and total: beside
                                                    // the play, or under it (and its rack) in a
                                                    // history too narrow for both (main.css).
                                                    if !upcoming {
                                                        span { class: "move-figures",
                                                            // Adding a bonus, under a bonus rule, to the
                                                            // play shown.
                                                            if current && can_bonus && bonus_now == 0 {
                                                                BonusAddChip {
                                                                    points: bonus_points,
                                                                    shown: current,
                                                                    onadd: move |_| state.set_challenge_bonus(index, Some(bonus_points)),
                                                                }
                                                            }
                                                            if let Some(points) = bonus_score.filter(|points| *points > 0) {
                                                                BonusBadge {
                                                                    total: points as u32,
                                                                    onremove: (current && can_bonus).then(|| {
                                                                        EventHandler::new(move |()| state.set_challenge_bonus(index, None))
                                                                    }),
                                                                }
                                                                // What challenging the play cost the
                                                                // challenger, once Analyze game costed it.
                                                                if let Some(status) = challenge_status(state, &events, graded, index) {
                                                                    span { class: "challenge-mark",
                                                                        TurnMark { status }
                                                                    }
                                                                }
                                                            }
                                                            if let (Some((_, points)), Some(time_title)) = (time, time_title.clone()) {
                                                                span { class: "time-penalty-chip", title: "{time_title}",
                                                                    // i18n: a chip: the points taken off a player for going over time on the clock ("−10 time").
                                                                    {tr!("\u{2212}{points} time", points = -points)}
                                                                }
                                                            }
                                                            // Marking, under double challenge, the turn
                                                            // shown lost challenging the play before it.
                                                            if let Some(play) = lost_to.filter(|_| current && !lost_here) {
                                                                LostTurnChip {
                                                                    shown: current,
                                                                    onlose: move |_| state.set_lost_turn(play, true),
                                                                }
                                                            }
                                                            if show_scores {
                                                                if let Some(misscore) = misscore.clone() {
                                                                    MisscoreMark { seat, score: score.clone(), detail: misscore }
                                                                } else {
                                                                    span { class: "num muted move-score", title: "{score_title}",
                                                                        if challenged_off { "—" } else { "{score}" }
                                                                    }
                                                                }
                                                                span { class: "{total_class}", title: "{total_title}", "{total}" }
                                                            }
                                                        }
                                                    }
                                                    if show_racks && !rack.is_empty() {
                                                        div { class: "mono muted small move-rack", "{rack}" }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                } else if next_cell == Some((row_idx, seat)) {
                                    td {
                                        key: "{seat}",
                                        class: if cursor == end { "move-cell next-cell selected" } else { "move-cell next-cell" },
                                        tabindex: "0",
                                        title: tr!("The turn to play"),
                                        "aria-current": if cursor == end { "step" } else { "false" },
                                        onclick: move |_| state.navigate(end),
                                        ondoubleclick: move |_| state.select_tab(crate::state::Tab::Engine),
                                        onkeydown: move |event| {
                                            if crate::components::activates(&event) {
                                                event.prevent_default();
                                                state.navigate(end);
                                            }
                                        },
                                        div { class: "move-line",
                                            // i18n: in the history, the cell of the player to play next.
                                            span { class: "muted", {tr!("to play")} }
                                            // The turn the challenger of the last play
                                            // loses: marked here, where it is lost.
                                            if let Some(play) = losable {
                                                LostTurnChip {
                                                    shown: cursor == end,
                                                    disabled: !can_edit,
                                                    onlose: move |_| state.set_lost_turn(play, true),
                                                }
                                            }
                                        }
                                    }
                                } else {
                                    td { key: "{seat}", class: "move-cell empty-cell" }
                                }
                            }
                        }
                    }
                    if let Some((name, left)) = time_loss {
                        tr {
                            class: "time-loss-row",
                            onclick: move |_| state.navigate(end),
                            td { colspan: "3",
                                div { class: "time-loss",
                                    span { class: "time-loss-who",
                                        svg {
                                            width: "16",
                                            height: "16",
                                            view_box: "0 0 24 24",
                                            fill: "none",
                                            stroke: "currentColor",
                                            stroke_width: "2",
                                            "aria-hidden": "true",
                                            path { d: "M5 21V4h11l-2 4 2 4H5" }
                                        }
                                        {tr!("{player} lost on time", player = name)}
                                    }
                                    // i18n: {time} is the time on the player's clock, "-0:12".
                                    span { class: "num muted", {tr!("{time} on the clock", time = left)} }
                                }
                            }
                        }
                    }
                }
                crate::components::game_analysis::AnalysisFoot {}
            }
        }
        if let Some((index, x, y, total, step, lost, player, challenger)) = popover {
            ChallengePopover {
                x,
                y,
                player,
                challenger,
                total,
                step,
                lost,
                disabled: !can_edit,
                onovertime: can_overtime.then(|| EventHandler::new(move |()| dialog.set(Some(crate::state::Dialog::Overtime)))),
                onbonus: move |points: u32| state.set_challenge_bonus(index, Some(points)),
                onlost: move |lose: bool| state.set_lost_turn(index, lose),
                onclose: move |_| bonus_menu.set(None),
            }
        }
        crate::components::game_analysis::AnalysisBar {}
    }
}

/// Whether the challenger of the play at `index` lost their turn, when
/// that can be marked (double challenge): a play of tiles answered by a
/// pass, or the last move of a game not over. `None` otherwise.
fn challenge_lost(
    record: &magpie_client::types::GameRecord,
    events: &[EventSummary],
    index: usize,
) -> Option<bool> {
    if !lost_turn_markable(events, index, record.ended) {
        return None;
    }
    Some(answering_pass(events, index).is_some_and(|pass| is_lost_turn(record.note(pass))))
}

/// Whether an event comes after the game's last turn: the tiles left on a
/// rack at the end, `(AEI)`, or a time penalty, `(time)`; not a challenge.
fn is_rack_points(event: &EventSummary) -> bool {
    let text = event.description.as_str();
    text.len() > 2 && text.starts_with('(') && text.ends_with(')') && text != "(challenge)"
}

/// Whether an event is a time penalty, `(time)`.
fn is_time_penalty(event: &EventSummary) -> bool {
    event.description == "(time)"
}

/// The time penalty that shows on the turn at `index`: the one at the
/// game's end that is its player's next event (after the turn's challenge
/// bonus, or its withdrawal), so on their last turn.
fn time_penalty(events: &[EventSummary], index: usize) -> Option<usize> {
    let event = events.get(index)?;
    if is_time_penalty(event) {
        return None;
    }
    let follows = challenge_bonus(events, index)
        .or_else(|| phony_withdrawal(events, index))
        .is_some();
    let next = (index + 1 + usize::from(follows)..events.len())
        .find(|at| events[*at].player == event.player)?;
    is_time_penalty(&events[next]).then_some(next)
}

/// The history's rows: each event, by index, in its player's column. A
/// row holds the first player's turn and then the second's; an event that
/// can't follow in its row (a player moving twice) starts the next. A
/// challenge bonus, or a phony's withdrawal, has no cell: it shows with its
/// play.
pub fn history_rows(events: &[EventSummary]) -> Vec<[Option<usize>; 2]> {
    let mut rows: Vec<[Option<usize>; 2]> = Vec::new();
    for (index, event) in events.iter().enumerate() {
        if index > 0
            && challenge_bonus(events, index - 1)
                .or_else(|| phony_withdrawal(events, index - 1))
                .is_some_and(|follow| std::ptr::eq(follow, event))
        {
            continue;
        }
        // A time penalty shows on its player's last turn, when they had one.
        if is_time_penalty(event) && (0..index).any(|at| time_penalty(events, at) == Some(index)) {
            continue;
        }
        let seat = event.player.min(1);
        let fits = rows
            .last()
            .is_some_and(|row| row[seat].is_none() && (seat == 1 || row[1].is_none()));
        if !fits {
            rows.push([None, None]);
        }
        if let Some(row) = rows.last_mut() {
            row[seat] = Some(index);
        }
    }
    rows
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::bonus::CHALLENGE;

    fn by(players: &[usize]) -> Vec<EventSummary> {
        players
            .iter()
            .map(|&player| EventSummary {
                player,
                rack: String::new(),
                description: String::new(),
                score: 0,
                total: 0,
            })
            .collect()
    }

    #[test]
    fn only_the_events_after_the_last_turn_are_rack_points() {
        let event = |description: &str| EventSummary {
            player: 0,
            rack: String::new(),
            description: description.into(),
            score: 0,
            total: 0,
        };
        assert!(is_rack_points(&event("(AEI)")));
        assert!(is_rack_points(&event("(time)")));
        assert!(!is_rack_points(&event("(challenge)")));
        assert!(!is_rack_points(&event("8D RETAINS")));
        assert!(!is_rack_points(&event("-")));
        assert!(!is_rack_points(&event("--")));
    }

    #[test]
    fn turns_pair_up_and_a_repeated_player_starts_a_row() {
        assert_eq!(
            history_rows(&by(&[0, 1, 0, 1, 0])),
            vec![[Some(0), Some(1)], [Some(2), Some(3)], [Some(4), None]]
        );
        // A player moving twice starts a row.
        assert_eq!(
            history_rows(&by(&[0, 1, 1, 0])),
            vec![[Some(0), Some(1)], [None, Some(2)], [Some(3), None]]
        );
        // The second player starting.
        assert_eq!(
            history_rows(&by(&[1, 0, 1])),
            vec![[None, Some(0)], [Some(1), Some(2)]]
        );
    }

    #[test]
    fn a_phony_taken_back_shows_with_its_play() {
        let mut events = by(&[0, 1, 1, 0]);
        events[2].description = "--".to_string();
        assert_eq!(
            history_rows(&events),
            vec![[Some(0), Some(1)], [Some(3), None]]
        );
    }

    #[test]
    fn a_challenge_bonus_shows_with_its_play() {
        let mut events = by(&[0, 0, 1, 0]);
        events[1].description = CHALLENGE.to_string();
        assert_eq!(
            history_rows(&events),
            vec![[Some(0), Some(2)], [Some(3), None]]
        );
    }

    #[test]
    fn a_time_penalty_shows_on_its_players_last_turn() {
        // The first player goes out, takes the rack left, and the second
        // has a time penalty, then the first.
        let mut events = by(&[0, 1, 0, 0, 1, 0]);
        events[3].description = "(EIU)".to_string();
        events[4].description = "(time)".to_string();
        events[5].description = "(time)".to_string();
        assert_eq!(time_penalty(&events, 1), Some(4));
        assert_eq!(time_penalty(&events, 3), Some(5));
        assert_eq!(time_penalty(&events, 2), None);
        assert_eq!(
            history_rows(&events),
            vec![[Some(0), Some(1)], [Some(2), None], [Some(3), None]]
        );
        // A penalty with no turn of its player's before it keeps its cell.
        let mut alone = by(&[0, 1]);
        alone[1].description = "(time)".to_string();
        assert_eq!(history_rows(&alone), vec![[Some(0), Some(1)]]);
    }
}

/// The bubble on a move with a note; pointing at it, or focusing it, shows
/// the note. Its empty title keeps the move's own (its rack) from showing
/// over the note.
#[component]
fn NoteMark(seat: usize, who: String, description: String, note: String) -> Element {
    rsx! {
        span {
            class: "note-mark owner-{seat}",
            title: "",
            tabindex: "0",
            "aria-label": tr!("Note: {note}", note),
            onclick: move |event| event.stop_propagation(),
            svg {
                view_box: "0 0 16 16",
                width: "12",
                height: "12",
                "aria-hidden": "true",
                path {
                    d: "M3 3.5h10a1 1 0 0 1 1 1v6a1 1 0 0 1-1 1H7l-3 2.5V11.5H3a1 1 0 0 1-1-1v-6a1 1 0 0 1 1-1z",
                    fill: "currentColor",
                }
            }
            span { class: "note-card", role: "tooltip",
                // i18n: who wrote the note, on which move: "Ann, on 8D QI".
                span { class: "muted small note-card-who", {tr!("{player}, on {play}", player = who, play = description)} }
                "{note}"
            }
        }
    }
}

/// A misscored play's score, as recorded: in amber with a raised ≠, as a
/// phony's word is with its *, and pointing at it, or focusing it, shows
/// `detail`, the recorded score and the board's, inward from `seat`'s side
/// of the history. Its empty title keeps the move's own (its rack) from
/// showing over the card.
#[component]
fn MisscoreMark(seat: usize, score: String, detail: String) -> Element {
    rsx! {
        span {
            class: "num move-score misscored owner-{seat}",
            title: "",
            tabindex: "0",
            "aria-label": "{score}: {detail}",
            onclick: move |event| event.stop_propagation(),
            "{score}"
            span { class: "misscore-mark", "aria-hidden": "true", "\u{2260}" }
            span { class: "note-card misscore-card", role: "tooltip", "{detail}" }
        }
    }
}

/// Beside a move: Analyze game's mark for it. Queued, analyzing, couldn't
/// be analyzed, or its grade (a mistake, ✓ for an optimal move, or a
/// great or brilliant play), which says on hover what it lost.
/// The ✕ before a phony challenged off.
#[component]
fn OffMark() -> Element {
    rsx! {
        svg {
            class: "off-mark",
            view_box: "0 0 16 16",
            role: "img",
            "aria-label": tr!("Challenged off"),
            circle { cx: "8", cy: "8", r: "7", fill: "none", stroke: "currentColor", stroke_width: "1.6" }
            path { d: "M5.4 5.4l5.2 5.2M10.6 5.4l-5.2 5.2", stroke: "currentColor", stroke_width: "1.8", stroke_linecap: "round" }
        }
    }
}

/// The players whose plays the history marks with their grades, as
/// Settings ▸ History has it: under `Analyzed`, those Analyze game is
/// analyzing or analyzed, now or in the report kept for the game.
fn graded_seats(state: AppState, events: &[EventSummary]) -> [bool; 2] {
    match state.settings.read().grade_marks {
        HistoryGrades::All => [true, true],
        HistoryGrades::Off => [false, false],
        HistoryGrades::Analyzed => {
            // Analyze game's players, when it ran on this game here; else
            // those its report kept graded.
            {
                let queue = state.game_analysis.read();
                if queue.tab == Some(state.game_tabs.read().live) {
                    return queue.seats;
                }
            }
            let mut seats = [false, false];
            for at in state.report_grades.read().keys() {
                if *at < events.len() {
                    seats[crate::challenge_cost::graded_player(events, *at)] = true;
                }
            }
            seats
        }
    }
}

/// What the gutter before a move shows: Analyze game's progress on it, or
/// its grade's mark (✓ for an optimal move), for a player in `graded`.
fn shown_status(
    state: AppState,
    events: &[EventSummary],
    graded: [bool; 2],
    index: usize,
) -> Option<TurnStatus> {
    let status = state.turn_status(index)?;
    let seat = events.get(index).map_or(0, |event| event.player.min(1));
    match status {
        TurnStatus::Graded(_) if !graded[seat] => None,
        status => Some(status),
    }
}

/// The grade of the failed challenge of the play at event `index`, for a
/// challenger in `graded`: the bonus after it is theirs to answer for.
fn challenge_status(
    state: AppState,
    events: &[EventSummary],
    graded: [bool; 2],
    index: usize,
) -> Option<TurnStatus> {
    let bonus_at = index + 1;
    if !crate::challenge_cost::is_bonus_event(events, bonus_at)
        || !graded[crate::challenge_cost::graded_player(events, bonus_at)]
    {
        return None;
    }
    state.turn_grade(bonus_at).map(TurnStatus::Graded)
}

#[component]
fn TurnMark(status: TurnStatus) -> Element {
    let notation = use_context::<AppState>().notation();
    match status {
        TurnStatus::Queued => rsx! {
            span { class: "turn-mark queued", title: tr!("Waiting to be analyzed"), "aria-label": tr!("Waiting to be analyzed"), "○" }
        },
        // Still, not animated: WebKitGTK paints the whole window again for
        // every frame of an animation (main.css). A filled ●, as the
        // waiting turns' ○ filled in.
        TurnStatus::Running => rsx! {
            span { class: "turn-mark running", title: tr!("Being analyzed"), "aria-label": tr!("Being analyzed"), "●" }
        },
        TurnStatus::Failed => rsx! {
            span { class: "turn-mark failed", title: tr!("Couldn't be analyzed"), "aria-label": tr!("Couldn't be analyzed"), "⚠" }
        },
        TurnStatus::Graded(grade) => rsx! {
            span {
                class: "turn-mark grade-mark {grade.grade.class()}",
                title: "{grade.summary(notation)}",
                "aria-label": "{grade.summary(notation)}",
                "{grade.grade.icon()}"
            }
        },
    }
}
