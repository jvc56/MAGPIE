//! The win % graph: the first player's win % after each turn of a game,
//! from Analyze game's analyses, under the history's analysis summary and
//! under a game's turns in an analysis report. The first player winning is
//! at the top, the second at the bottom, with a dashed line at 50%; the
//! area between the line and 50% is shaded in the colour of whoever leads.
//! A turn not analyzed is joined across; the line starts at the first
//! turn's win % and, in a game over, ends at its result. Mistakes have a dot
//! in their grade's colour, and a hollow dot marks the best play's win %.
//! Pointing at a turn says what it was and lights its row up; clicking it
//! goes to it. Its heading's Hide hides it, under the history's summary
//! or in reports, as Settings ▸ Analysis does for each, and Show shows it
//! again.

use crate::bonus::{challenge_bonus, phony_withdrawal};
use crate::game_analysis::Grade;
use crate::report::ReportTurn;
use dioxus::prelude::*;
use magpie_client::types::{display_move_text, GameRecord};
use std::fmt::Write;
use std::sync::atomic::{AtomicUsize, Ordering};

/// The graphs made so far, to give each its own ids.
static GRAPHS: AtomicUsize = AtomicUsize::new(0);

/// The graph's height in the history, and in a report.
pub const HISTORY_HEIGHT: f64 = 130.0;
pub const REPORT_HEIGHT: f64 = 250.0;

/// Room for the players' names beside the plot, in the history and in a
/// report; above it, and below it for the turn numbers.
const NAMES_WIDTH: f64 = 72.0;
const REPORT_NAMES_WIDTH: f64 = 92.0;
const RIGHT_GAP: f64 = 8.0;
const TOP_GAP: f64 = 8.0;
const TICKS_HEIGHT: f64 = 24.0;
/// The fewest pixels between two turn numbers, in the history and in a
/// report; the turns numbered go 1, 2, 5 or 10 apart, as fits.
const TICK_SPACE: f64 = 24.0;
const REPORT_TICK_SPACE: f64 = 28.0;
const TICK_STEPS: [usize; 4] = [1, 2, 5, 10];
/// About how wide a name's letter is, bold at 11px.
const NAME_LETTER_WIDTH: f64 = 6.6;
/// How strong the shading of the lead is.
const FILL_OPACITY: f64 = 0.6;
/// A best play's win % this close to the move's isn't marked.
const BEST_SHOWN_FROM: f64 = 0.05;

/// One turn of the graph: the move made and the first player's win %
/// after it, when it was analyzed.
#[derive(Clone, Debug, PartialEq)]
pub struct GraphTurn {
    /// Its number among the game's moves, from 1, as a report numbers it.
    pub turn: usize,
    /// Its event in the game, from 0.
    pub event: usize,
    pub player: usize,
    /// The move as the history writes it; empty when not known.
    pub text: String,
    pub score: Option<i32>,
    /// The first player's win %, in percent, after the move.
    pub win: Option<f64>,
    /// The first player's, had the best play been made.
    pub best: Option<f64>,
    pub grade: Option<Grade>,
    /// The win % is the game's result (100, 50 or 0), not an analysis's.
    pub result: bool,
}

/// What an analysis says of a turn: the mover's win % after the move made
/// and after the best play, and its grade.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct TurnWin {
    pub played: Option<f64>,
    pub best: Option<f64>,
    pub grade: Option<Grade>,
}

impl TurnWin {
    pub fn of_report(turn: &ReportTurn) -> TurnWin {
        TurnWin {
            played: turn.played.win,
            best: turn.best.win,
            grade: turn.grade().map(|grade| grade.grade),
        }
    }
}

/// `player`'s win % as the first player's.
fn first_players(player: usize, win: f64) -> f64 {
    if player == 0 {
        win
    } else {
        100.0 - win
    }
}

/// The first player's result in a game over: 100 for a win, 50 for a tie,
/// 0 for a loss; `None` for a game not over.
fn game_result(record: &GameRecord) -> Option<f64> {
    if !record.ended {
        return None;
    }
    let mut totals = [0, 0];
    for event in record.events() {
        totals[event.player.min(1)] = event.total;
    }
    Some(match totals[0].cmp(&totals[1]) {
        std::cmp::Ordering::Greater => 100.0,
        std::cmp::Ordering::Equal => 50.0,
        std::cmp::Ordering::Less => 0.0,
    })
}

/// The game's turns, the moves a report numbers, with what `analysis` says
/// of each by its event. Only the events before `before`, when given (the
/// moves to come stay hidden), and with the exchange of `private` (MAGPIE's
/// seat, in a game against it) kept to itself, as the history keeps it. A
/// game over that is all shown ends at its result, on a last turn without
/// a win %.
pub fn record_turns(
    record: &GameRecord,
    analysis: impl Fn(usize) -> Option<TurnWin>,
    before: Option<usize>,
    private: Option<usize>,
) -> Vec<GraphTurn> {
    let events = record.events();
    let mut turns: Vec<GraphTurn> = Vec::new();
    for (at, event) in events.iter().enumerate() {
        if record.analyzed_move(at).is_none() {
            continue;
        }
        let number = turns.len() + 1;
        if before.is_some_and(|before| at >= before) {
            return turns;
        }
        let player = event.player.min(1);
        let hidden = (private == Some(player))
            .then(|| crate::play::private_exchange(&event.description))
            .flatten();
        let text = if event.description == "-" {
            trc!("noun", "pass").to_string()
        } else if let Some(hidden) = hidden {
            hidden
        } else {
            record
                .position(at)
                .map(|position| display_move_text(&position, &event.description))
                .unwrap_or_else(|_| event.description.clone())
        };
        // A phony taken off scored nothing; a challenge bonus counts.
        let score = if phony_withdrawal(&events, at).is_some() {
            0
        } else {
            event.score + challenge_bonus(&events, at).map_or(0, |bonus| bonus.score)
        };
        let found = analysis(at).unwrap_or_default();
        turns.push(GraphTurn {
            turn: number,
            event: at,
            player,
            text,
            score: Some(score),
            win: found.played.map(|win| first_players(player, win)),
            best: found.best.map(|win| first_players(player, win)),
            grade: found.grade,
            result: false,
        });
    }
    if let (Some(result), Some(last)) = (game_result(record), turns.last_mut()) {
        if last.win.is_none() {
            last.win = Some(result);
            last.result = true;
        }
    }
    turns
}

/// `turns` with their moves written in `notation`, as the graph's hover
/// shows them.
pub fn in_notation(
    mut turns: Vec<GraphTurn>,
    notation: crate::notation::Notation,
) -> Vec<GraphTurn> {
    for turn in &mut turns {
        turn.text = notation.move_text(&turn.text);
    }
    turns
}

/// A report's turns, when its game can't be read: the turns it analyzed,
/// and the others between them with only whose they were (the players
/// take turns).
pub fn report_turns(report: &[ReportTurn]) -> Vec<GraphTurn> {
    let Some(known) = report.iter().find(|turn| turn.turn > 0) else {
        return Vec::new();
    };
    let last = report.iter().map(|turn| turn.turn).max().unwrap_or(0);
    (1..=last)
        .map(|number| {
            let player = if (number + known.turn) % 2 == 0 {
                known.player
            } else {
                1 - known.player.min(1)
            };
            match report.iter().find(|turn| turn.turn == number) {
                Some(turn) => {
                    let found = TurnWin::of_report(turn);
                    GraphTurn {
                        turn: number,
                        event: turn.event,
                        player: turn.player.min(1),
                        text: turn.played.shown_text().to_string(),
                        score: turn.played.shown_score(),
                        win: found.played.map(|win| first_players(turn.player, win)),
                        best: found.best.map(|win| first_players(turn.player, win)),
                        grade: found.grade,
                        result: false,
                    }
                }
                None => GraphTurn {
                    turn: number,
                    event: usize::MAX,
                    player,
                    text: String::new(),
                    score: None,
                    win: None,
                    best: None,
                    grade: None,
                    result: false,
                },
            }
        })
        .collect()
}

/// The line's points, as (turn, first player's win %): each turn with a
/// win %, from the first, a turn without one joined across.
fn line_points(turns: &[GraphTurn]) -> Vec<(f64, f64)> {
    turns
        .iter()
        .enumerate()
        .filter_map(|(index, turn)| turn.win.map(|win| ((index + 1) as f64, win)))
        .collect()
}

/// The turns numbered under the graph: the first, then every `step`th as
/// fits `space` pixels apart, and the last, in place of one too close to
/// it.
fn ticks(count: usize, pixels_per_turn: f64, space: f64) -> Vec<usize> {
    if count == 0 {
        return Vec::new();
    }
    let step = TICK_STEPS
        .iter()
        .copied()
        .find(|step| *step as f64 * pixels_per_turn >= space)
        .unwrap_or(TICK_STEPS[TICK_STEPS.len() - 1]);
    let apart = |first: usize, second: usize| (second - first) as f64 * pixels_per_turn >= space;
    let mut shown = vec![1];
    for turn in (step..=count).step_by(step) {
        let last = shown[shown.len() - 1];
        if turn > last && apart(last, turn) {
            shown.push(turn);
        }
    }
    if shown[shown.len() - 1] != count {
        if shown.len() > 1 && !apart(shown[shown.len() - 1], count) {
            shown.pop();
        }
        if apart(shown[shown.len() - 1], count) {
            shown.push(count);
        }
    }
    shown
}

/// A grade's colour, as main.css's `.grade-*` marks have it.
fn grade_colour(grade: Grade) -> &'static str {
    match grade {
        Grade::Brilliant => "#1c9aa0",
        Grade::Great => "#2f7fc1",
        Grade::Optimal => "#2e9e5b",
        Grade::Small => "#c99a17",
        Grade::Medium | Grade::Mistake => "#df7a24",
        Grade::Large => "#cf3b3b",
    }
}

fn escape(text: &str) -> String {
    text.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
}

/// A name cut to `letters`, with an ellipsis when cut.
fn fitted(name: &str, letters: usize) -> String {
    if name.chars().count() <= letters {
        name.to_string()
    } else {
        let kept: String = name.chars().take(letters.saturating_sub(1)).collect();
        format!("{}…", kept.trim_end())
    }
}

/// The graph's geometry: where a turn and a win % are drawn.
#[derive(Clone, Copy, Debug, PartialEq)]
struct Frame {
    left: f64,
    width: f64,
    height: f64,
    turns: usize,
}

impl Frame {
    fn new(width: f64, height: f64, turns: usize, report: bool) -> Frame {
        let left = if report {
            REPORT_NAMES_WIDTH
        } else {
            NAMES_WIDTH
        };
        Frame {
            left,
            width: (width - left - RIGHT_GAP).max(1.0),
            height: (height - TOP_GAP - TICKS_HEIGHT).max(1.0),
            turns: turns.max(1),
        }
    }

    /// The pixels from one turn to the next.
    fn step(&self) -> f64 {
        self.width / (self.turns.max(2) - 1) as f64
    }

    /// Where turn `turn` (from 1) is: the first at the plot's left, the
    /// last at its right; a lone turn in the middle.
    fn x(&self, turn: f64) -> f64 {
        if self.turns < 2 {
            self.left + self.width / 2.0
        } else {
            self.left + (turn - 1.0) * self.step()
        }
    }

    fn y(&self, win: f64) -> f64 {
        TOP_GAP + (1.0 - win / 100.0) * self.height
    }
}

/// The graph as SVG, `width` by `height` pixels, with the turn at `hover`
/// (an index into `turns`) marked.
fn plot_svg(
    id: usize,
    turns: &[GraphTurn],
    names: &[String; 2],
    width: f64,
    height: f64,
    report: bool,
    hover: Option<usize>,
) -> String {
    let frame = Frame::new(width, height, turns.len(), report);
    let (left, right) = (frame.left, frame.left + frame.width);
    let (top, bottom, middle) = (frame.y(100.0), frame.y(0.0), frame.y(50.0));
    let mut svg = String::new();
    let _ = write!(
        svg,
        r#"<svg class="win-graph-svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}" aria-hidden="true">"#
    );
    // The halves, for the lead's shading: the first player's above 50%.
    let _ = write!(
        svg,
        r#"<defs><clipPath id="wg{id}-top"><rect x="{left}" y="{}" width="{}" height="{}"/></clipPath><clipPath id="wg{id}-bottom"><rect x="{left}" y="{middle}" width="{}" height="{}"/></clipPath></defs>"#,
        top - 10.0,
        frame.width + 10.0,
        middle - top + 10.0,
        frame.width + 10.0,
        bottom - middle + 10.0,
    );
    let _ = write!(
        svg,
        r#"<line class="wg-edge" x1="{left}" x2="{right}" y1="{top}" y2="{top}"/><line class="wg-edge" x1="{left}" x2="{right}" y1="{bottom}" y2="{bottom}"/>"#
    );
    let points: Vec<(f64, f64)> = line_points(turns)
        .into_iter()
        .map(|(turn, win)| (frame.x(turn), frame.y(win)))
        .collect();
    let line: String = points
        .iter()
        .enumerate()
        .map(|(index, (x, y))| format!("{}{x:.1},{y:.1}", if index == 0 { "M" } else { "L" }))
        .collect();
    if let (Some(first), Some(last)) = (points.first(), points.last()) {
        let area = format!(
            "{line}L{:.1},{middle:.1}L{:.1},{middle:.1}Z",
            last.0, first.0
        );
        let _ = write!(
            svg,
            r#"<path class="wg-fill-0" d="{area}" opacity="{FILL_OPACITY}" clip-path="url(#wg{id}-top)"/><path class="wg-fill-1" d="{area}" opacity="{FILL_OPACITY}" clip-path="url(#wg{id}-bottom)"/>"#
        );
    }
    let _ = write!(
        svg,
        r#"<line class="wg-half" x1="{left}" x2="{right}" y1="{middle}" y2="{middle}"/>"#
    );
    let _ = write!(svg, r#"<path class="wg-line" d="{line}"/>"#);
    // A lone point, which no line joins: a dot.
    if let [(x, y)] = points.as_slice() {
        let _ = write!(
            svg,
            r#"<circle class="wg-lone" cx="{x:.1}" cy="{y:.1}" r="3.5"/>"#
        );
    }
    // The best plays' win %, then the mistakes' dots.
    let radius = if report { 4.0 } else { 3.5 };
    for (index, turn) in turns.iter().enumerate() {
        let (Some(win), Some(best)) = (turn.win, turn.best) else {
            continue;
        };
        if turn.result || (best - win).abs() < BEST_SHOWN_FROM {
            continue;
        }
        let x = frame.x((index + 1) as f64);
        let stroke = turn.grade.map_or_else(
            || "var(--muted)".to_string(),
            |grade| grade_colour(grade).to_string(),
        );
        let _ = write!(
            svg,
            r#"<circle class="wg-best" cx="{x:.1}" cy="{:.1}" r="{radius}" style="stroke:{stroke}"/>"#,
            frame.y(best)
        );
    }
    for (index, turn) in turns.iter().enumerate() {
        let (Some(win), Some(grade)) = (turn.win, turn.grade) else {
            continue;
        };
        if !grade.is_error() || turn.result {
            continue;
        }
        let _ = write!(
            svg,
            r#"<circle class="wg-dot" cx="{:.1}" cy="{:.1}" r="{radius}" fill="{}"/>"#,
            frame.x((index + 1) as f64),
            frame.y(win),
            grade_colour(grade)
        );
    }
    // The players' names, the first's at the top.
    let letters = ((frame.left - 18.0) / NAME_LETTER_WIDTH).floor().max(3.0) as usize;
    for (seat, y) in [(0, top + 6.0), (1, bottom - 6.0)] {
        let _ = write!(
            svg,
            r#"<circle class="wg-fill-{seat}" cx="8" cy="{y:.1}" r="4"/><text class="wg-name" x="16" y="{y:.1}">{}</text>"#,
            escape(&fitted(&names[seat], letters))
        );
    }
    let space = if report {
        REPORT_TICK_SPACE
    } else {
        TICK_SPACE
    };
    for turn in ticks(turns.len(), frame.step(), space) {
        let _ = write!(
            svg,
            r#"<text class="wg-tick" x="{:.1}" y="{:.1}">{turn}</text>"#,
            frame.x(turn as f64),
            bottom + 13.0
        );
    }
    if let Some(turn) = hover.and_then(|index| turns.get(index).map(|turn| (index, turn))) {
        let x = frame.x((turn.0 + 1) as f64);
        let _ = write!(
            svg,
            r#"<line class="wg-cross" x1="{x:.1}" x2="{x:.1}" y1="{top}" y2="{bottom}"/>"#
        );
        if let Some(win) = turn.1.win {
            let seat = usize::from(win < 50.0);
            let _ = write!(
                svg,
                r#"<circle class="wg-fill-{seat} wg-hover" cx="{x:.1}" cy="{:.1}" r="5"/>"#,
                frame.y(win)
            );
        }
    }
    svg.push_str("</svg>");
    svg
}

/// A win %, as the graph's hover says it.
fn percent(win: f64) -> String {
    let places = if win >= 99.95 || win <= 0.05 { 0 } else { 1 };
    crate::i18n::percent(&format!("{win:.places$}"))
}

/// The win % of a turn, the first player's, with their colour's dot when
/// the move was the second player's; or that it wasn't analyzed.
#[component]
fn HoverWin(turn: GraphTurn) -> Element {
    match turn.win {
        Some(win) => rsx! {
            if turn.player != 0 {
                span { class: "wg-swatch wg-bg-0" }
            }
            "{percent(win)}"
        },
        None => rsx! { span { class: "muted", {tr!("not analyzed")} } },
    }
}

/// The turn's grade, its mark and its name, or that the win % is the
/// game's result; with `errors_only`, only a mistake's.
#[component]
fn HoverGrade(turn: GraphTurn, errors_only: bool) -> Element {
    if turn.result {
        // i18n: in the win % graph's hover, instead of a grade: the win % is the game's result.
        return rsx! { span { class: "muted", {tr!("result")} } };
    }
    match turn.grade {
        Some(grade) if grade.is_error() || (!errors_only && grade != Grade::Optimal) => rsx! {
            span { class: "wg-grade",
                span { class: "grade-mark {grade.class()}", "{grade.icon()}" }
                " {grade.name()}"
            }
        },
        _ => rsx! {},
    }
}

/// The move, or "a move" when its text isn't known.
#[component]
fn HoverMove(turn: GraphTurn, score: bool) -> Element {
    rsx! {
        if turn.text.is_empty() {
            span { class: "muted", {tr!("a move")} }
        } else {
            span { class: "mono", "{turn.text}" }
            if score {
                if let Some(points) = turn.score {
                    " {points}"
                }
            }
        }
    }
}

/// The graph, `turns` of a game between `names`, `height` pixels high: in
/// a report (`report`) with the hovered turn's say beside it, else in the
/// history with it on the heading's line. `onhover` has the event of the
/// turn pointed at (or `None`), and `onpick` the event of one clicked.
#[component]
pub fn WinGraph(
    turns: Vec<GraphTurn>,
    names: [String; 2],
    report: bool,
    onhover: EventHandler<Option<usize>>,
    onpick: EventHandler<usize>,
) -> Element {
    let id = use_hook(|| GRAPHS.fetch_add(1, Ordering::Relaxed));
    let mut width = use_signal(|| 0.0_f64);
    let mut hover = use_signal(|| None::<usize>);
    let mut settings = use_context::<crate::state::AppState>().settings;
    let shown_here = if report {
        settings.read().win_graph_report
    } else {
        settings.read().win_graph_history
    };
    // Shows or hides the graph, here: in reports, or under the history's
    // summary.
    let mut show = move |on: bool| {
        let mut settings = settings.write();
        if report {
            settings.win_graph_report = on;
        } else {
            settings.win_graph_history = on;
        }
    };
    if !shown_here {
        let about = if report {
            tr!("Show the win % graph in reports, as Settings ▸ Analysis does")
        } else {
            tr!("Show the win % graph under the history's summary, as Settings ▸ Analysis does")
        };
        return rsx! {
            div { class: "win-graph hidden",
                p { class: "win-graph-head",
                    span { {tr!("Win %")} }
                    button {
                        class: "link-button win-graph-hide",
                        r#type: "button",
                        "aria-expanded": "false",
                        title: about,
                        onclick: move |_| show(true),
                        {trc!("verb", "Show")}
                    }
                }
            }
        };
    }
    let height = if report {
        REPORT_HEIGHT
    } else {
        HISTORY_HEIGHT
    };
    let shown_width = *width.read();
    let count = turns.len();
    // A game shorter than a turn hovered (another game, now) has none.
    let hovered = (*hover.read()).filter(|index| *index < count);
    let frame = Frame::new(shown_width, height, count, report);
    let svg = if shown_width > 0.0 && count > 0 {
        plot_svg(id, &turns, &names, shown_width, height, report, hovered)
    } else {
        String::new()
    };
    let shown = hovered.and_then(|index| turns.get(index).cloned());
    let events: Vec<usize> = turns.iter().map(|turn| turn.event).collect();
    let events_hover = events.clone();
    let events_key = events.clone();
    let set_hover = move |index: Option<usize>| {
        if *hover.peek() != index {
            hover.set(index);
            onhover.call(index.and_then(|index| events_hover.get(index).copied()));
        }
    };
    let mut set_hover_key = set_hover.clone();
    // The tip beside the hovered turn's point: right of it in the graph's
    // left half, left of it in the right; below a point in the top half,
    // above one in the bottom, so it covers the line least.
    let tip_style = hovered.zip(shown.as_ref()).map(|(index, turn)| {
        let x = frame.x((index + 1) as f64);
        let win = turn.win.unwrap_or(50.0);
        let y = frame.y(win);
        let across = if x > shown_width / 2.0 {
            "calc(-100% - 10px)"
        } else {
            "10px"
        };
        let down = if win >= 50.0 {
            "10px"
        } else {
            "calc(-100% - 10px)"
        };
        format!("left: {x:.0}px; top: {y:.0}px; transform: translate({across}, {down});")
    });
    let label = tr!(
        "{first}'s win % after each turn, {first} at the top and {second} at the bottom. Left and right arrows go through the turns; Enter goes to one.",
        first = names[0],
        second = names[1]
    );
    rsx! {
        div { class: if report { "win-graph report" } else { "win-graph" },
            p { class: "win-graph-head",
                span { {tr!("Win %")} }
                if !report {
                    if let Some(turn) = shown.clone() {
                        span { class: "win-graph-say",
                            b { "{turn.turn}" }
                            " "
                            span { class: "wg-swatch wg-bg-{turn.player}" }
                            HoverMove { turn: turn.clone(), score: false }
                            " "
                            HoverWin { turn: turn.clone() }
                            " "
                            HoverGrade { turn: turn.clone(), errors_only: true }
                        }
                    }
                }
                button {
                    class: "link-button win-graph-hide",
                    r#type: "button",
                    "aria-expanded": "true",
                    title: if report { tr!("Hide the win % graph in reports, as Settings ▸ Analysis does: its Show shows it again") } else { tr!("Hide the win % graph under the history's summary, as Settings ▸ Analysis does: its Show shows it again") },
                    onclick: move |_| {
                        if hover.peek().is_some() {
                            hover.set(None);
                            onhover.call(None);
                        }
                        show(false);
                    },
                    {trc!("verb", "Hide")}
                }
            }
            div {
                class: "win-graph-plot",
                style: "height: {height}px;",
                tabindex: "0",
                role: "img",
                "aria-label": "{label}",
                onresize: move |event| {
                    if let Ok(size) = event.get_content_box_size() {
                        let shown = size.width.round();
                        if *width.peek() != shown {
                            width.set(shown);
                        }
                    }
                },
                onmouseleave: move |_| {
                    if hover.peek().is_some() {
                        hover.set(None);
                        onhover.call(None);
                    }
                },
                onkeydown: move |event| {
                    if count == 0 {
                        return;
                    }
                    let now = *hover.peek();
                    let next = match event.key() {
                        Key::ArrowLeft => now.map_or(0, |index| index.saturating_sub(1)),
                        Key::ArrowRight => now.map_or(0, |index| (index + 1).min(count - 1)),
                        Key::Home => 0,
                        Key::End => count - 1,
                        Key::Enter => {
                            if let Some(at) = now.and_then(|index| events_key.get(index)) {
                                event.prevent_default();
                                onpick.call(*at);
                            }
                            return;
                        }
                        _ => return,
                    };
                    event.prevent_default();
                    set_hover_key(Some(next));
                },
                onblur: move |_| {
                    if hover.peek().is_some() {
                        hover.set(None);
                        onhover.call(None);
                    }
                },
                div { class: "win-graph-svg-box", dangerous_inner_html: "{svg}" }
                // A column over each turn, which it points at and clicks:
                // the panels' zoom leaves the pointer's place unreliable.
                for (index, at) in events.iter().copied().enumerate() {
                    {
                        let middle = frame.x((index + 1) as f64);
                        let column = frame.step();
                        let left = (middle - column / 2.0).max(frame.left - RIGHT_GAP);
                        let right = (middle + column / 2.0).min(frame.left + frame.width + RIGHT_GAP);
                        let column = right - left;
                        let mut set_hover = set_hover.clone();
                        rsx! {
                            div {
                                key: "{index}",
                                class: "win-graph-hit",
                                style: "left: {left:.1}px; width: {column:.1}px;",
                                onmouseenter: move |_| set_hover(Some(index)),
                                onclick: move |_| onpick.call(at),
                            }
                        }
                    }
                }
                if report {
                    if let (Some(turn), Some(style)) = (shown, tip_style) {
                        div { class: "win-graph-tip", style: "{style}",
                            div {
                                span { class: "wg-swatch wg-bg-{turn.player}" }
                                "{names[turn.player]} "
                                HoverMove { turn: turn.clone(), score: true }
                            }
                            div {
                                HoverWin { turn: turn.clone() }
                                if turn.result || turn.grade.is_some_and(|grade| grade != Grade::Optimal) {
                                    span { class: "muted", " · " }
                                    HoverGrade { turn: turn.clone(), errors_only: false }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn turn(number: usize, player: usize, win: Option<f64>) -> GraphTurn {
        GraphTurn {
            turn: number,
            event: number - 1,
            player,
            text: String::new(),
            score: None,
            win,
            best: None,
            grade: None,
            result: false,
        }
    }

    #[test]
    fn a_line_starts_at_the_first_turn_analyzed() {
        let turns = [turn(1, 0, None), turn(2, 1, Some(45.0))];
        assert_eq!(line_points(&turns), vec![(2.0, 45.0)]);
    }

    #[test]
    fn the_line_starts_at_the_first_turn_and_joins_across_a_turn_not_analyzed() {
        let turns = [
            turn(1, 0, Some(60.0)),
            turn(2, 1, None),
            turn(3, 0, Some(70.0)),
        ];
        assert_eq!(line_points(&turns), vec![(1.0, 60.0), (3.0, 70.0)]);
    }

    #[test]
    fn a_win_is_the_first_players() {
        assert_eq!(first_players(0, 62.5), 62.5);
        assert_eq!(first_players(1, 62.5), 37.5);
    }

    #[test]
    fn turn_numbers_fit_and_end_on_the_last_turn() {
        // A turn every 40px: each is numbered.
        assert_eq!(ticks(4, 40.0, 28.0), vec![1, 2, 3, 4]);
        // 10px: the first, every 5th, and the last; 26 is too close to 25
        // for both.
        assert_eq!(ticks(26, 10.0, 28.0), vec![1, 5, 10, 15, 20, 26]);
        assert_eq!(ticks(23, 10.0, 28.0), vec![1, 5, 10, 15, 20, 23]);
        // 15px: every 2nd, but 2 is too close to 1.
        assert_eq!(ticks(10, 15.0, 28.0), vec![1, 4, 6, 8, 10]);
        assert_eq!(ticks(1, 15.0, 28.0), vec![1]);
        assert!(ticks(0, 10.0, 28.0).is_empty());
    }

    #[test]
    fn a_reports_turns_fill_the_turns_it_lacks_with_whose_they_were() {
        let mut first = ReportTurn {
            turn: 2,
            event: 1,
            player: 1,
            ..Default::default()
        };
        first.played.win = Some(40.0);
        first.best.win = Some(45.0);
        let second = ReportTurn {
            turn: 4,
            event: 3,
            player: 1,
            ..Default::default()
        };
        let turns = report_turns(&[first, second]);
        assert_eq!(turns.len(), 4);
        assert_eq!(
            turns.iter().map(|turn| turn.player).collect::<Vec<_>>(),
            vec![0, 1, 0, 1]
        );
        // The second player's 40% is the first player's 60%.
        assert_eq!(turns[1].win, Some(60.0));
        assert_eq!(turns[1].best, Some(55.0));
        assert_eq!(turns[0].win, None);
    }

    #[test]
    fn turns_spread_across_the_plot() {
        let frame = Frame::new(400.0, 130.0, 10, false);
        assert_eq!(frame.x(1.0), NAMES_WIDTH);
        assert_eq!(frame.x(10.0), 400.0 - RIGHT_GAP);
        assert_eq!(frame.step(), (400.0 - NAMES_WIDTH - RIGHT_GAP) / 9.0);
        // A lone turn is in the middle.
        let lone = Frame::new(400.0, 130.0, 1, false);
        assert_eq!(
            lone.x(1.0),
            NAMES_WIDTH + (400.0 - NAMES_WIDTH - RIGHT_GAP) / 2.0
        );
        assert_eq!(frame.y(100.0), TOP_GAP);
        assert_eq!(frame.y(0.0), 130.0 - TICKS_HEIGHT);
    }

    #[test]
    fn a_long_name_is_cut() {
        assert_eq!(fitted("Ann", 8), "Ann");
        assert_eq!(fitted("Bartholomew", 8), "Barthol…");
    }
}
