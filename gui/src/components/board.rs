use crate::state::{AppState, Choice};
use dioxus::prelude::*;
use magpie_client::types::{Bonus, Direction, Position, Tile};

/// A tile the board shows ahead of play: of the selected move, or of an
/// endgame line, with who plays it and at which of its moves.
struct PreviewTile {
    row: usize,
    col: usize,
    letter: String,
    player: Option<usize>,
    step: Option<usize>,
}

struct Square {
    letter: String,
    value: String,
    class: String,
    label: String,
    /// The typing cursor's arrow, on its square.
    arrow: Option<&'static str>,
    /// The candidate move's score, on one of its tiles.
    badge: Option<i32>,
}

/// The tiles of the selected play, `choice`, or of an endgame or
/// pre-endgame line of it through the moves chosen: each with who plays it
/// and at which move of the line.
fn selected_play_tiles(
    state: &AppState,
    choice: Option<&Choice>,
    position: Option<&Position>,
) -> Vec<PreviewTile> {
    let threats_shown = *state.analysis_tab.read() == crate::tabs::EngineTab::Threats;
    let line_preview = state.line_preview.read().clone();
    let peg_line = state.peg_line.read().clone();
    choice
        .map(|choice| {
            let through = line_preview
                .as_ref()
                .filter(|(first, _)| *first == choice.mv.ucgi)
                .map(|(_, steps)| *steps);
            let peg_through = peg_line
                .as_ref()
                .filter(|line| line.ucgi == choice.mv.ucgi && choice.peg.is_some());
            if let (Some(line), Some(at)) = (peg_through, position.as_ref()) {
                return peg_line_tiles(at, &choice.mv, line);
            }
            match (choice.endgame.as_ref(), through) {
                (Some(endgame), Some(steps)) if !endgame.line.is_empty() => {
                    endgame
                        .line
                        .iter()
                        .take(steps)
                        .enumerate()
                        .flat_map(|(step, line_move)| {
                            line_move.mv.placed_tiles().into_iter().map(
                                move |(row, col, letter)| PreviewTile {
                                    row,
                                    col,
                                    letter: letter.to_string(),
                                    player: Some(line_move.player),
                                    step: Some(step + 1),
                                },
                            )
                        })
                        .collect()
                }
                _ => {
                    // An endgame or pre-endgame move is shown in its
                    // player's color, as its line's moves are.
                    let player = match (&choice.endgame, &choice.peg) {
                        (Some(endgame), _) => endgame
                            .line
                            .first()
                            .map(|step| step.player)
                            .or(position.as_ref().map(|at| at.on_turn)),
                        (None, Some(_)) => position.as_ref().map(|at| at.on_turn),
                        // A threat is the opponent's.
                        (None, None) if threats_shown => position.as_ref().map(|at| 1 - at.on_turn),
                        (None, None) => None,
                    };
                    choice
                        .mv
                        .placed_tiles()
                        .into_iter()
                        .map(|(row, col, letter)| PreviewTile {
                            row,
                            col,
                            letter: letter.to_string(),
                            player,
                            step: None,
                        })
                        .collect()
                }
            }
        })
        .unwrap_or_default()
}

/// The position shown with the tiles on the board that aren't played: those
/// of the play selected, or of a line of it, and of the play the threats
/// come after.
pub(crate) fn position_with_play(state: &AppState) -> Option<Position> {
    let mut shown = state.position()?;
    let choice = state.selected_choice();
    let base = state
        .play_before_threats()
        .into_iter()
        .flat_map(|play| {
            play.placed_tiles()
                .into_iter()
                .map(|(row, col, letter)| (row, col, letter.to_string()))
                .collect::<Vec<_>>()
        })
        .collect::<Vec<_>>();
    let selected = selected_play_tiles(state, choice.as_ref(), Some(&shown))
        .into_iter()
        .map(|tile| (tile.row, tile.col, tile.letter));
    for (row, col, letter) in base.into_iter().chain(selected) {
        if let Some(square) = shown
            .board
            .get_mut(row)
            .and_then(|cells| cells.get_mut(col))
            .filter(|square| square.is_none())
        {
            *square = Some(Tile {
                blank: letter.chars().any(char::is_lowercase),
                letter: letter.to_uppercase(),
                owner: None,
            });
        }
    }
    Some(shown)
}

/// Where a candidate move's score badge goes: the word's first square, top
/// left, counting the tiles already on the board (`occupied`) that the new
/// ones join. A lone tile's word runs across unless it only joins tiles
/// above or below it.
fn badge_square(
    tiles: &[(usize, usize)],
    occupied: impl Fn(usize, usize) -> bool,
) -> Option<(usize, usize)> {
    let first = *tiles.iter().min()?;
    let filled = |row: usize, col: usize| tiles.contains(&(row, col)) || occupied(row, col);
    let across = if tiles.iter().any(|(row, _)| *row != first.0) {
        false
    } else if tiles.iter().any(|(_, col)| *col != first.1) {
        true
    } else {
        let (row, col) = first;
        let beside = (col > 0 && filled(row, col - 1)) || filled(row, col + 1);
        let above_below = (row > 0 && filled(row - 1, col)) || filled(row + 1, col);
        beside || !above_below
    };
    let (mut row, mut col) = first;
    if across {
        while col > 0 && filled(row, col - 1) {
            col -= 1;
        }
    } else {
        while row > 0 && filled(row - 1, col) {
            row -= 1;
        }
    }
    Some((row, col))
}

/// The squares the move to `position` covered (newly filled).
pub(crate) fn last_move_squares(
    before: Option<&Position>,
    after: &Position,
) -> Vec<(usize, usize)> {
    let Some(before) = before else {
        return Vec::new();
    };
    let mut squares = Vec::new();
    for row in 0..after.dim() {
        for col in 0..after.dim() {
            if after.tile(row, col).is_some() && before.tile(row, col).is_none() {
                squares.push((row, col));
            }
        }
    }
    squares
}

#[component]
pub fn Board() -> Element {
    let state = use_context::<AppState>();
    // The score of a play put down that no list has (against MAGPIE, the
    // Moves tab lists only the plays typed in), from the engine, for its
    // bubble: the play's text and its score.
    let draft_score = use_resource(move || async move {
        if !state.settings.read().score_badges || state.draft.read().is_empty() {
            return None;
        }
        let text = state.typed_move_text();
        if text.is_empty() || state.known_score(&text).is_some() {
            return None;
        }
        let record = state.record.read().clone()?;
        let at = *state.cursor.read();
        let rack = state.rack.read().clone();
        let engine = state.engine()?;
        let opts = magpie_client::types::GenOpts {
            rack: (!rack.is_empty()).then_some(rack),
            count: 1,
        };
        let (_, typed) = engine
            .generate_typed(&record, at, &opts, &text)
            .await
            .ok()?;
        Some((text, typed.ok()?.mv.score))
    });
    let layout = state.board();
    let position = state.position();
    let cursor = *state.cursor.read();
    let previous = if cursor > 0 {
        state
            .record
            .read()
            .as_ref()
            .and_then(|record| record.position(cursor - 1).ok())
    } else {
        None
    };
    let distribution = state.distribution.read().clone();
    let premium_labels = state.settings.read().premium_labels;
    let premium_style = state.settings.read().premium_style;
    // Rows lettered and columns numbered (French coordinates, or Settings
    // ▸ Appearance ▸ Label rows with letters), or the usual way round.
    let notation = state.notation();
    let letter_rows = notation.letter_rows(state.settings.read().letter_rows);
    let label = move |index: usize, is_row: bool| {
        crate::appearance::board_label(index, is_row, letter_rows)
    };
    let tile_owner = state.settings.read().tile_owner.attribute();
    // Who played each tile: 0, 1, or -1 when unknown (a game that starts
    // from a position).
    let owners = state
        .record
        .read()
        .as_ref()
        .and_then(|record| record.positions.get(cursor))
        .map(|snapshot| snapshot.owners.clone())
        .unwrap_or_default();
    let players = state
        .record
        .read()
        .as_ref()
        .map(|record| record.players.clone())
        .unwrap_or_default();
    let draft = state.draft.read().clone();
    let typing = *state.typing.read();
    let preview = state.selected_choice();
    let peg_line = state.peg_line.read().clone();
    let preview_tiles = selected_play_tiles(&state, preview.as_ref(), position.as_ref());
    // The play the threats come after, on the board under the one selected.
    let before_threats = state.play_before_threats();
    let base_tiles: Vec<PreviewTile> = before_threats
        .iter()
        .flat_map(|play| play.placed_tiles())
        .map(|(row, col, letter)| PreviewTile {
            row,
            col,
            letter: letter.to_string(),
            player: position.as_ref().map(|at| at.on_turn),
            step: None,
        })
        .collect();
    // The candidate's score: the selected choice's, or for tiles put down,
    // the score of that move among the choices.
    let on_board = |row: usize, col: usize| {
        position
            .as_ref()
            .is_some_and(|at| at.tile(row, col).is_some())
    };
    let occupied = |row: usize, col: usize| {
        on_board(row, col)
            || base_tiles
                .iter()
                .any(|tile| (tile.row, tile.col) == (row, col))
    };
    // An endgame line's moves each have theirs, on the word's first
    // square counting the line's earlier moves' tiles; a later move's
    // badge covers an earlier one's on the same square.
    let badges: Vec<((usize, usize), i32)> = if !draft.is_empty() {
        let tiles: Vec<(usize, usize)> = draft.iter().map(|tile| (tile.row, tile.col)).collect();
        let text = state.typed_move_text();
        let scored = draft_score
            .read()
            .clone()
            .flatten()
            .filter(|(scored, _)| *scored == text)
            .map(|(_, score)| score);
        state
            .known_score(&text)
            .or(scored)
            .and_then(|score| badge_square(&tiles, occupied).map(|at| (at, score)))
            .into_iter()
            .collect()
    } else if preview_tiles.iter().all(|tile| tile.step.is_none()) {
        let tiles: Vec<(usize, usize)> = preview_tiles
            .iter()
            .map(|tile| (tile.row, tile.col))
            .collect();
        let base: Vec<(usize, usize)> =
            base_tiles.iter().map(|tile| (tile.row, tile.col)).collect();
        let before = before_threats
            .as_ref()
            .and_then(|play| badge_square(&base, on_board).map(|at| (at, play.score)));
        let shown = preview
            .as_ref()
            .and_then(|choice| badge_square(&tiles, occupied).map(|at| (at, choice.mv.score)));
        before.into_iter().chain(shown).collect()
    } else {
        let steps = preview_tiles
            .iter()
            .filter_map(|tile| tile.step)
            .max()
            .unwrap_or(0);
        // Each move's score: an endgame line's, or a pre-endgame play's and
        // then its draw's line's, as the solver writes them.
        let scores: Vec<i32> = match (preview.as_ref(), peg_line.as_ref()) {
            (Some(choice), Some(line)) if choice.peg.is_some() && line.ucgi == choice.mv.ucgi => {
                std::iter::once(choice.mv.score)
                    .chain(line.moves.iter().map(|text| {
                        crate::components::peg_outcomes::split_score(text)
                            .1
                            .unwrap_or(0)
                    }))
                    .collect()
            }
            _ => preview
                .as_ref()
                .and_then(|choice| choice.endgame.as_ref())
                .map(|endgame| endgame.line.iter().map(|step| step.mv.score).collect())
                .unwrap_or_default(),
        };
        scores
            .iter()
            .take(steps)
            .enumerate()
            .filter_map(|(step, score)| {
                let tiles: Vec<(usize, usize)> = preview_tiles
                    .iter()
                    .filter(|tile| tile.step == Some(step + 1))
                    .map(|tile| (tile.row, tile.col))
                    .collect();
                let earlier = |row: usize, col: usize| {
                    occupied(row, col)
                        || preview_tiles.iter().any(|tile| {
                            tile.step.is_some_and(|at| at <= step)
                                && (tile.row, tile.col) == (row, col)
                        })
                };
                badge_square(&tiles, earlier).map(|at| (at, *score))
            })
            .collect()
    };
    // Settings ▸ Appearance can leave the bubbles out.
    let badges = if state.settings.read().score_badges {
        badges
    } else {
        Vec::new()
    };
    let badge_at = |row: usize, col: usize| {
        badges
            .iter()
            .rev()
            .find(|(at, _)| *at == (row, col))
            .map(|(_, score)| *score)
    };
    let dim = position.as_ref().map_or(layout.dim(), Position::dim);
    // Zen mode may leave the last move's tiles unlit (Settings ▸
    // Appearance ▸ Zen mode).
    let light_last = {
        let settings = state.settings.read();
        !settings.zen || settings.zen_last_move
    };
    let last = position
        .as_ref()
        .map(|after| last_move_squares(previous.as_ref(), after))
        .unwrap_or_default();
    let score_of = |letter: &str, blank: bool| {
        distribution
            .as_ref()
            .map(|distribution| distribution.tile_score(letter, blank))
            .filter(|_| !blank)
            .map(|score| score.to_string())
            .unwrap_or_default()
    };

    // The selected sim play's heat map, when shown: each square's share of
    // the rollouts, for the squares any put a tile on.
    let heat_view = state.settings.read().heat_view();
    let heat_percents = state.settings.read().heat_percents;
    let heat: Vec<Option<crate::heat_map::Heat>> = state
        .heat_map
        .read()
        .as_ref()
        .filter(|(play, map)| {
            map.dim == dim
                && state.settings.read().show_heat_map
                && preview
                    .as_ref()
                    .is_some_and(|choice| choice.mv.ucgi == *play)
        })
        .and_then(|(_, map)| {
            let ply = heat_view.ply.min(map.plies.len().saturating_sub(1));
            crate::heat_map::heat_levels(map, crate::heat_map::HeatView { ply, ..heat_view })
        })
        .map(|levels| {
            levels
                .into_iter()
                .map(|heat| (heat.level > 0.0).then_some(heat))
                .collect()
        })
        .unwrap_or_default();
    // Premium squares plain, and maybe unlabelled, while the heat map shows
    // (Settings ▸ Appearance ▸ Premium squares).
    let heat_shown = heat.iter().any(Option::is_some);
    let plain_premium = premium_style.plain(heat_shown);
    let premium_labels = premium_labels && !premium_style.hides_labels(heat_shown);
    let premium_class = if plain_premium { " premium-plain" } else { "" };

    let mut squares: Vec<Square> = Vec::with_capacity(dim * dim);
    for row in 0..dim {
        for col in 0..dim {
            // Named as its labels say: H8, or 8H with lettered rows; in
            // French coordinates row first, as its play across: H8.
            let name = if notation == crate::notation::Notation::French {
                format!("{}{}", label(row, true), label(col, false))
            } else {
                format!("{}{}", label(col, false), label(row, true))
            };
            let placed = position
                .as_ref()
                .and_then(|position| position.tile(row, col));
            let previewed = preview_tiles
                .iter()
                .chain(&base_tiles)
                .find(|tile| tile.row == row && tile.col == col);
            let drafted = draft.iter().find(|tile| tile.row == row && tile.col == col);
            let arrow = typing
                .filter(|cursor| cursor.row == row && cursor.col == col)
                .map(|cursor| match cursor.direction {
                    Direction::Horizontal => "→",
                    Direction::Vertical => "↓",
                });
            let square = if let Some(tile) = placed {
                let mut class = String::from("square tile");
                if tile.blank {
                    class.push_str(" blank");
                }
                if light_last && last.contains(&(row, col)) {
                    class.push_str(" last");
                }
                let owner = owners
                    .get(row)
                    .and_then(|cells| cells.get(col))
                    .copied()
                    .and_then(|owner| usize::try_from(owner).ok())
                    .filter(|owner| *owner < 2);
                if let Some(owner) = owner {
                    class.push_str(&format!(" owner-{owner}"));
                }
                let played_by = owner
                    .and_then(|owner| players.get(owner))
                    // i18n: said aloud of a tile on the board; {player} is a player's name.
                    .map(|player| format!(", {}", tr!("played by {player}", player)))
                    .unwrap_or_default();
                // A move's word can start on a tile already down, which
                // then carries its score.
                let badge = badge_at(row, col);
                let scores = badge
                    // i18n: said aloud of a square; {score} is the points a move starting there scores.
                    .map(|score| format!(", {}", tr!("a move from here scores {score}", score)))
                    .unwrap_or_default();
                let letter = if tile.blank {
                    // i18n: said aloud: a blank tile on the board, as the letter {letter}.
                    tr!("{letter} (blank)", letter = tile.letter)
                } else {
                    tile.letter.clone()
                };
                Square {
                    letter: shown_letter(&tile.letter, tile.blank),
                    value: score_of(&tile.letter, tile.blank),
                    class,
                    label: format!("{name}: {letter}{played_by}{scores}"),
                    arrow: None,
                    badge,
                }
            } else if let Some(tile) = drafted {
                let blank = tile.is_blank();
                let upper = tile.letter.to_uppercase();
                let badge = badge_at(row, col);
                let scores = badge
                    .map(|score| format!(", {}", tr!("the move scores {score}", score)))
                    .unwrap_or_default();
                Square {
                    value: score_of(&upper, blank),
                    // i18n: said aloud of a square: {square} as H8, {letter} the tile put down on it.
                    label: format!(
                        "{}{scores}",
                        tr!(
                            "{square}: {letter}, being placed; tap to take back",
                            square = name,
                            letter = upper
                        )
                    ),
                    letter: shown_letter(&upper, blank),
                    class: if blank {
                        "square tile draft blank".into()
                    } else {
                        "square tile draft".into()
                    },
                    arrow: None,
                    badge,
                }
            } else if let Some(tile) = previewed {
                let blank = tile.letter.chars().any(char::is_lowercase);
                let upper = tile.letter.to_uppercase();
                let mut class = String::from("square tile preview");
                if blank {
                    class.push_str(" blank");
                }
                let label = match (tile.step, tile.player) {
                    (Some(step), Some(player)) => {
                        class.push_str(&format!(" line owner-{player}"));
                        let who = players.get(player).cloned().unwrap_or_default();
                        // i18n: said aloud of a square: {square} as H8; {letter} a tile of a line of moves shown; {step} which move of it; {player} a player's name.
                        tr!(
                            "{square}: {letter}, move {step} of the line, by {player}",
                            square = name,
                            letter = upper,
                            step,
                            player = who
                        )
                    }
                    (None, Some(player)) => {
                        class.push_str(&format!(" line owner-{player}"));
                        let who = players.get(player).cloned().unwrap_or_default();
                        // i18n: said aloud of a square: {square} as H8; {letter} a tile of a play shown; {player} a player's name.
                        tr!(
                            "{square}: {letter}, proposed for {player}",
                            square = name,
                            letter = upper,
                            player = who
                        )
                    }
                    // i18n: said aloud of a square: {square} as H8; {letter} a tile of a play shown.
                    _ => tr!(
                        "{square}: {letter}, proposed",
                        square = name,
                        letter = upper
                    ),
                };
                let badge = badge_at(row, col);
                let label = match badge {
                    // i18n: said aloud of a square; {score} is the points the move scores.
                    Some(score) => format!("{label}, {}", tr!("the move scores {score}", score)),
                    None => label,
                };
                Square {
                    value: score_of(&upper, blank),
                    label,
                    letter: shown_letter(&upper, blank),
                    class,
                    arrow: None,
                    badge,
                }
            } else {
                let on_layout = dim == layout.dim();
                let bonus = if on_layout {
                    layout.bonus(row, col)
                } else {
                    Bonus::None
                };
                let start = on_layout && (row, col) == layout.start;
                let text = if start {
                    "★"
                } else {
                    crate::board_layouts::bonus_label(bonus)
                };
                let mut class = format!("square {}", bonus.class());
                let mut spoken = String::new();
                if start {
                    class.push_str(" start");
                    // i18n: said aloud of the board's start square.
                    spoken.push_str(&format!(", {}", tr!("start")));
                }
                if bonus != Bonus::None {
                    spoken.push_str(&format!(", {}", crate::board_layouts::bonus_name(bonus)));
                }
                // Without labels the color says it (when premium squares are
                // filled), and the spoken name always does.
                let shown = if premium_labels || start { text } else { "" };
                Square {
                    letter: shown.to_string(),
                    value: String::new(),
                    class: if arrow.is_some() {
                        format!("{class} typing")
                    } else {
                        class
                    },
                    label: match arrow {
                        // i18n: said aloud of the square typed on: the word goes down.
                        Some("↓") => format!("{name}{spoken}, {}", tr!("typing down")),
                        // i18n: said aloud of the square typed on: the word goes across.
                        Some(_) => format!("{name}{spoken}, {}", tr!("typing across")),
                        None => format!("{name}{spoken}"),
                    },
                    arrow,
                    badge: None,
                }
            };
            let mut square = square;
            if let Some(Some(square_heat)) = heat.get(row * dim + col) {
                let ply = heat_view.ply + 1;
                let percent = crate::i18n::percent(&format!("{:.0}", square_heat.share * 100.0));
                let heat_text = if heat_view.bingo {
                    // i18n: said aloud of a square of the heat map; {ply} is a ply of the sim's rollouts, {percent} as "45%".
                    tr!(
                        "a bingo at ply {ply} put a tile here in {percent} of the rollouts",
                        ply,
                        percent
                    )
                } else {
                    // i18n: said aloud of a square of the heat map; {ply} is a ply of the sim's rollouts, {percent} as "45%".
                    tr!(
                        "the move at ply {ply} put a tile here in {percent} of the rollouts",
                        ply,
                        percent
                    )
                };
                square.label.push_str(&format!(", {heat_text}"));
            }
            squares.push(square);
        }
    }

    let style = format!("--dim: {dim};");
    // The heat map's ramp, and the player to move, whose tint the tiles
    // of a play not yet made take.
    let (heat_low, heat_high) = crate::appearance::heat_ends(&state.settings.read().colors);
    let on_turn = position.as_ref().map_or(0, |at| at.on_turn.min(1));
    let shown_definitions = state.shown_definitions();
    rsx! {
        div {
            class: "board-frame",
            // Typed letters go to the typing square (D48).
            tabindex: "0",
            onkeydown: move |event| {
                if event.modifiers().ctrl() || event.modifiers().meta() || event.modifiers().alt() {
                    return;
                }
                let key = match event.key() {
                    Key::Character(text) => text,
                    Key::Escape => "Escape".into(),
                    Key::Backspace => "Backspace".into(),
                    Key::ArrowDown if !event.modifiers().shift() => "ArrowDown".into(),
                    // Shift+Enter commits (assets/shortcuts.js).
                    Key::Enter if !event.modifiers().shift() => "Enter".into(),
                    _ => return,
                };
                // Shift with a letter puts down the blank as it.
                let used = if event.modifiers().shift() {
                    state.type_shifted_key(&key)
                } else {
                    state.type_key(&key)
                };
                if used {
                    event.prevent_default();
                }
            },
            crate::heat_map::HeatMapFetcher {}
            div { class: "board owners-{tile_owner} turn-{on_turn}{premium_class}", style: "{style}", role: "grid", "aria-label": tr!("Board"),
                // Rows for assistive technology; display: contents leaves the
                // squares in the board's own grid.
                div { class: "board-row", role: "row",
                    div { class: "coord corner", role: "columnheader", "aria-label": tr!("Rows and columns") }
                    for col in 0..dim {
                        div { class: "coord col-label", key: "c{col}", role: "columnheader", {label(col, false)} }
                    }
                }
                for row in 0..dim {
                    div { class: "board-row", key: "row{row}", role: "row",
                        div { class: "coord row-label", role: "rowheader", {label(row, true)} }
                        for col in 0..dim {
                            {
                                let square = &squares[row * dim + col];
                                // A heated square takes the ramp's color for
                                // its level, laid over its own fill at 75%,
                                // for each theme; its bonus label stays put,
                                // in black or white to read on it.
                                let heated_colors = heat
                                    .get(row * dim + col)
                                    .copied()
                                    .flatten()
                                    .filter(|square_heat| square_heat.level >= crate::heat_map::HEAT_FLOOR)
                                    .map(|square_heat| {
                                        let fill = crate::appearance::heat_ramp(&heat_low, &heat_high, square_heat.level);
                                        crate::appearance::heated_square(&square.class, &fill, plain_premium)
                                    });
                                // Its percentage, when asked for, in place
                                // of its label; not over a tile put down.
                                let heat_percent = heated_colors
                                    .as_ref()
                                    .filter(|_| heat_percents && !square.class.contains("tile"))
                                    .and_then(|_| heat.get(row * dim + col).copied().flatten())
                                    .map(|square_heat| crate::heat_map::percent_label(square_heat.share));
                                let heated = if heated_colors.is_some() { " heated" } else { "" };
                                // The words whose definitions are shown, outlined; the
                                // square clicked more boldly.
                                let defined = match shown_definitions.as_ref() {
                                    Some(shown) if shown.row == row && shown.col == col => " defined clicked",
                                    Some(shown) if shown.squares.contains(&(row, col)) => " defined",
                                    _ => "",
                                };
                                let heat_style = heated_colors
                                    .as_ref()
                                    .map(|[(dark, dark_label), (light, light_label)]| {
                                        format!(
                                            "--heat-dark: {dark}; --heat-label-dark: {dark_label}; --heat-light: {light}; --heat-label-light: {light_label};"
                                        )
                                    })
                                    .unwrap_or_default();
                                rsx! {
                                    div {
                                        key: "{row}-{col}",
                                        class: "{square.class}{heated}{defined}",
                                        style: "{heat_style}",
                                        role: "gridcell",
                                        "data-row": "{row}",
                                        "data-col": "{col}",
                                        onclick: move |_| state.tap_square(row, col),
                                        // Named by its label, said in words; what
                                        // it shows (TW, a tile's value) is hidden.
                                        span { class: "visually-hidden", "{square.label}" }
                                        if heated_colors.is_some() {
                                            span { class: "heat", "aria-hidden": "true" }
                                        }
                                        if let Some(arrow) = square.arrow {
                                            // A large outlined arrow, turned
                                            // down for a play down the board.
                                            svg {
                                                class: if arrow == "↓" { "arrow down" } else { "arrow" },
                                                "aria-hidden": "true",
                                                view_box: "0 0 24 24",
                                                path { d: "M4 12h15M13 6l6 6-6 6" }
                                            }
                                        } else if let Some(percent) = heat_percent {
                                            span { class: "letter heat-percent", "aria-hidden": "true", "{percent}" }
                                        } else {
                                            span { class: "letter", "aria-hidden": "true", "{square.letter}" }
                                        }
                                        if !square.value.is_empty() {
                                            span { class: "value", "aria-hidden": "true", "{square.value}" }
                                        }
                                        if let Some(score) = square.badge {
                                            span { class: "score-badge", "aria-hidden": "true", "{score}" }
                                        }
                                        if let Some(shown) = shown_definitions.as_ref().filter(|shown| shown.row == row && shown.col == col) {
                                            crate::definitions::DefinitionsPopover {
                                                shown: shown.clone(),
                                                flip: col * 2 >= dim,
                                                low: row * 3 >= dim * 2,
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

/// A pre-endgame play and its draw's line through the moves chosen, as
/// tiles numbered by move: the play's first, then each move of the line,
/// read onto the board as it stands after the moves before it. The players
/// take turns from the play's.
fn peg_line_tiles(
    position: &magpie_client::types::Position,
    play: &magpie_client::types::Move,
    line: &crate::state::PegLinePreview,
) -> Vec<PreviewTile> {
    let mover = position.on_turn;
    let mut board = position.clone();
    let mut tiles = Vec::new();
    let mut put = |board: &mut magpie_client::types::Position,
                   placed: Vec<(usize, usize, String)>,
                   player: usize,
                   step: usize| {
        for (row, col, letter) in placed {
            let blank = letter.chars().any(char::is_lowercase);
            if let Some(square) = board
                .board
                .get_mut(row)
                .and_then(|cells| cells.get_mut(col))
            {
                *square = Some(magpie_client::types::Tile {
                    letter: letter.to_uppercase(),
                    blank,
                    owner: Some(player),
                });
            }
            tiles.push(PreviewTile {
                row,
                col,
                letter,
                player: Some(player),
                step: Some(step),
            });
        }
    };
    let placed: Vec<(usize, usize, String)> = play
        .placed_tiles()
        .into_iter()
        .map(|(row, col, letter)| (row, col, letter.to_string()))
        .collect();
    put(&mut board, placed, mover, 1);
    for (move_idx, text) in line.moves.iter().take(line.through).enumerate() {
        let player = if move_idx % 2 == 0 { 1 - mover } else { mover };
        let (text, _) = crate::components::peg_outcomes::split_score(text);
        let placed =
            magpie_client::types::typed_placement_squares(&board, text).unwrap_or_default();
        put(&mut board, placed, player, move_idx + 2);
    }
    tiles
}

/// A tile's letter as the board shows it: a blank's in lower case, as the
/// moves write it.
fn shown_letter(letter: &str, blank: bool) -> String {
    if blank {
        letter.to_lowercase()
    } else {
        letter.to_string()
    }
}

#[cfg(test)]
mod tests {
    use super::badge_square;

    #[test]
    fn the_badge_goes_on_the_words_first_square() {
        let empty = |_: usize, _: usize| false;
        // Across and down, on the first new tile.
        assert_eq!(badge_square(&[(7, 9), (7, 7), (7, 8)], empty), Some((7, 7)));
        assert_eq!(badge_square(&[(9, 4), (8, 4)], empty), Some((8, 4)));
        // Joining tiles on the board before it.
        let board = |row: usize, col: usize| (row, col) == (7, 5) || (row, col) == (7, 6);
        assert_eq!(badge_square(&[(7, 7), (7, 8)], board), Some((7, 5)));
        // A lone tile below a word down the board.
        let column = |row: usize, col: usize| col == 3 && (4..7).contains(&row);
        assert_eq!(badge_square(&[(7, 3)], column), Some((4, 3)));
        // A lone tile after a word across.
        assert_eq!(badge_square(&[(7, 7)], board), Some((7, 5)));
        assert_eq!(badge_square(&[], empty), None);
    }
}
