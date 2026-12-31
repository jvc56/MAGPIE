//! Entering a move on the board (D5, D48): tap a rack tile and then a
//! square, or tap a square and type, with a picker for a blank's letter.
//! The tiles put down are a draft; its move text fills the move box, and
//! Commit records it like a typed move.

use crate::state::{AppState, Dialog};
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    join_letters, placement_text, split_letters, Direction, Distribution, Position,
};
use serde::Deserialize;

/// The tiles a rack holds.
pub const RACK_TILES: usize = 7;

/// The tiles typed in `text`, as byte ranges: a letter, a `?` or `.`, a
/// bracketed letter, or one of `multi` (a distribution's letters of
/// several characters, upper case) typed without its brackets, the
/// longest first and in either case. Spaces are no tile.
pub fn rack_tokens(text: &str, multi: &[String]) -> Vec<(usize, usize)> {
    let mut multi: Vec<Vec<char>> = multi
        .iter()
        .filter(|letter| letter.chars().count() > 1)
        .map(|letter| letter.chars().collect())
        .collect();
    multi.sort_by_key(|letter| std::cmp::Reverse(letter.len()));
    let chars: Vec<(usize, char)> = text.char_indices().collect();
    let end_of = |index: usize| chars.get(index).map_or(text.len(), |(at, _)| *at);
    let mut tokens = Vec::new();
    let mut index = 0;
    while index < chars.len() {
        let (start, character) = chars[index];
        if character.is_whitespace() {
            index += 1;
            continue;
        }
        let length = if character == '[' {
            chars[index..]
                .iter()
                .position(|(_, each)| *each == ']')
                .map_or(chars.len() - index, |close| close + 1)
        } else {
            multi
                .iter()
                .find(|letter| {
                    chars.len() - index >= letter.len()
                        && letter
                            .iter()
                            .zip(&chars[index..])
                            .all(|(want, (_, got))| got.to_uppercase().eq(want.to_uppercase()))
                })
                .map_or(1, Vec::len)
        };
        tokens.push((start, end_of(index + length)));
        index += length;
    }
    tokens
}

/// A rack typed as `text`, cut to the tiles a rack holds (rack_tokens,
/// with `multi` the distribution's letters of several characters), and
/// whether it was cut.
pub fn limit_rack(text: &str, multi: &[String]) -> (String, bool) {
    match rack_tokens(text, multi).get(RACK_TILES) {
        Some((start, _)) => (text[..*start].trim_end().to_string(), true),
        None => (text.to_string(), false),
    }
}

/// A rack typed as `text` without the tiles the unseen tiles (`pool`, as
/// Distribution::unseen gives them, by letter) have run out of, and the
/// note to say so: a rack the bag can't hold is never taken, and the rack
/// before stays. `letters` are the distribution's (a letter run out of is
/// in them, not in `pool`), upper case, and `keys` the keys that type its
/// tiles a keyboard lacks (Distribution::tile_keys: Catalan's Y for NY);
/// a character that is neither isn't counted.
pub fn limit_to_unseen(
    text: &str,
    pool: &[(String, u32)],
    letters: &[String],
    keys: &[(char, String)],
) -> (String, Option<String>) {
    let mut left: Vec<(String, u32)> = pool.to_vec();
    let mut kept = String::new();
    let mut note = None;
    let mut copied = 0;
    for (start, end) in rack_tokens(text, letters) {
        // The spaces before the tile stay.
        kept.push_str(&text[copied..start]);
        copied = end;
        let token = &text[start..end];
        let mut letter = match token {
            "?" | "." => "?".to_string(),
            _ => magpie_client::types::display_letter(token).to_uppercase(),
        };
        if !letters.contains(&letter) {
            let mut chars = letter.chars();
            if let (Some(key), None) = (chars.next(), chars.next()) {
                if let Some((_, tile)) = keys.iter().find(|(each, _)| *each == key) {
                    letter = tile.clone();
                }
            }
        }
        match left.iter_mut().find(|(name, _)| *name == letter) {
            Some((_, count)) if *count > 0 => {
                *count -= 1;
                kept.push_str(token);
            }
            None if !letters.contains(&letter) => kept.push_str(token),
            _ => {
                note = Some(if letter == "?" {
                    tr!("No blank left to put on the rack: every blank is on the board or the rack already.")
                        .to_string()
                } else {
                    // i18n: {letter} is a tile's letter, as "Q".
                    tr!(
                        "No {letter} left to put on the rack: every {letter} is on the board or the rack already.",
                        letter
                    )
                });
            }
        }
    }
    kept.push_str(&text[copied..]);
    (kept, note)
}

/// A rack typed as `text`, with only what a rack can hold: the letters of
/// `distribution` (in either case), `?` or `.` for a blank, brackets around
/// a letter of several characters when it has one, and spaces. With no
/// distribution known, any letter.
pub fn rack_characters(text: &str, distribution: Option<&Distribution>) -> String {
    let Some(distribution) = distribution else {
        return text
            .chars()
            .filter(|letter| {
                letter.is_alphabetic()
                    || letter.is_whitespace()
                    || matches!(letter, '?' | '.' | '[' | ']')
            })
            .collect();
    };
    let mut allowed: std::collections::HashSet<char> = std::collections::HashSet::new();
    let mut brackets = false;
    for entry in &distribution.letters {
        let letter = magpie_client::types::display_letter(&entry.letter);
        brackets |= letter.chars().count() > 1;
        for form in [letter, entry.blank.as_str()] {
            for character in form.chars() {
                allowed.extend(character.to_uppercase());
                allowed.extend(character.to_lowercase());
            }
        }
    }
    // The keys for tiles a keyboard lacks (Catalan's W for L·L), read as
    // their tiles once the rack is taken.
    for (key, _) in distribution.tile_keys() {
        allowed.extend(key.to_uppercase());
        allowed.extend(key.to_lowercase());
    }
    text.chars()
        .filter(|letter| {
            letter.is_whitespace()
                || matches!(letter, '?' | '.')
                || (brackets && matches!(letter, '[' | ']'))
                || allowed.contains(letter)
        })
        .collect()
}

/// What a random rack is drawn from: the tiles of `leave` the player can
/// hold, and the tiles left to fill the rack with. Neither has the tiles
/// `known` to be on the opponent's rack, which the engine keeps there.
fn rack_pool(
    distribution: &Distribution,
    position: &Position,
    leave: Vec<String>,
    known: &[String],
) -> (Vec<String>, Vec<String>) {
    let mut pool: Vec<String> = distribution
        .unseen(position, known)
        .into_iter()
        .flat_map(|(letter, count)| std::iter::repeat_n(letter, count as usize))
        .collect();
    let mut kept = leave;
    kept.retain(|letter| {
        let shown = magpie_client::types::display_letter(letter).to_uppercase();
        match pool.iter().position(|unseen| *unseen == shown) {
            Some(index) => {
                pool.remove(index);
                true
            }
            None => false,
        }
    });
    (kept, pool)
}

/// `count` different indices below `len` (all of them, when there are
/// fewer), drawn from `seed`, in increasing order.
fn random_picks(len: usize, count: usize, seed: u64) -> Vec<usize> {
    let mut indices: Vec<usize> = (0..len).collect();
    let mut state = seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1;
    let take = count.min(len);
    for slot in 0..take {
        // xorshift64
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        let pick = slot + (state % (len - slot) as u64) as usize;
        indices.swap(slot, pick);
    }
    let mut picked = indices[..take].to_vec();
    picked.sort_unstable();
    picked
}

/// One end of a drag, as assets/tile-drag.js reports it: a rack tile by
/// its shown index (or the rack itself, as a target), or a square.
#[derive(Clone, Debug, Deserialize)]
pub struct DragEnd {
    #[serde(default)]
    rack: Option<serde_json::Value>,
    #[serde(default)]
    square: Option<[usize; 2]>,
    /// A place between rack tiles, as the index of the tile it is before.
    #[serde(default, rename = "rackSlot")]
    rack_slot: Option<usize>,
}

#[derive(Clone, Debug, Deserialize)]
pub struct TileDrop {
    source: DragEnd,
    target: DragEnd,
}

/// Starts the drag module; its drops arrive here for as long as the app
/// runs. Dragging is an addition to tapping, which works without it.
pub fn run_tile_drag(state: AppState) {
    spawn(async move {
        let mut channel = document::eval(concat!(
            include_str!("../assets/tile-drag.js"),
            "\ninstallTileDrag((drop) => dioxus.send(drop));\nawait new Promise(() => {});"
        ));
        while let Ok(drop) = channel.recv::<TileDrop>().await {
            state.drop_tile(drop);
        }
    });
}

/// A rack tile picked: its place among the tiles the rack shows, so of two
/// tiles of a letter the one tapped is the one picked, and its letter, so
/// a pick follows its tile when the tiles shown change.
#[derive(Clone, Debug, PartialEq)]
pub struct HeldTile {
    pub index: usize,
    pub letter: String,
}

/// A tile put on the board for the move being entered.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct DraftTile {
    pub row: usize,
    pub col: usize,
    /// The letter it plays: upper case, or a blank's letter in lower case.
    pub letter: String,
    /// The rack tile it came from, by its place in `rack_letters`, when it
    /// was tapped or dragged from the rack: the rack shows the others,
    /// not the first of its letter. A typed tile is the first of its
    /// letter left.
    pub from: Option<usize>,
}

impl DraftTile {
    pub fn is_blank(&self) -> bool {
        self.letter.chars().any(char::is_lowercase)
    }

    /// The rack tile it came from.
    pub fn rack_letter(&self) -> String {
        if self.is_blank() {
            "?".into()
        } else {
            self.letter.clone()
        }
    }
}

/// Where typed letters go next, and which way the word runs.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TypingCursor {
    pub row: usize,
    pub col: usize,
    pub direction: Direction,
}

/// A tile on its way to a square, waiting for its letter: a blank, or a
/// letter picked because the keyboard has no key for it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PendingBlank {
    pub row: usize,
    pub col: usize,
    pub blank: bool,
    /// The rack tile a blank came from (DraftTile::from).
    pub from: Option<usize>,
}

impl AppState {
    /// Whether the rack of the player on turn is known; with it unknown,
    /// any letter can be put down.
    fn rack_known(&self) -> bool {
        !self.rack.read().is_empty()
    }

    /// The rack tiles still to play, in their shown order: the rack minus
    /// the draft's tiles.
    pub fn remaining_rack(&self) -> Vec<String> {
        let letters = self.rack_letters();
        self.remaining_places(&letters)
            .into_iter()
            .map(|index| letters[index].clone())
            .collect()
    }

    /// The places in `letters` (`rack_letters`) of the tiles still to play:
    /// each tile put down takes the rack tile it came from, and a typed one
    /// the first of its letter left.
    fn remaining_places(&self, letters: &[String]) -> Vec<usize> {
        let draft = self.draft.read();
        let mut left = vec![true; letters.len()];
        let mut taken = vec![false; draft.len()];
        for (tile_idx, tile) in draft.iter().enumerate() {
            let own = tile.from.filter(|&from| {
                left.get(from) == Some(&true) && letters[from] == tile.rack_letter()
            });
            if let Some(from) = own {
                left[from] = false;
                taken[tile_idx] = true;
            }
        }
        for (tile_idx, tile) in draft.iter().enumerate() {
            if taken[tile_idx] {
                continue;
            }
            let used = tile.rack_letter();
            if let Some(index) =
                (0..letters.len()).find(|&index| left[index] && letters[index] == used)
            {
                left[index] = false;
            }
        }
        (0..letters.len()).filter(|&index| left[index]).collect()
    }

    /// The tiles the rack shows: those still to play, and with nothing put
    /// down, less the tiles of the selected move the board shows, which
    /// come from the rack as tiles put down do. A threat's tiles are the
    /// opponent's, so the rack keeps its own, less those of the play the
    /// threats come after.
    pub fn rack_shown(&self) -> Vec<String> {
        let letters = self.rack_letters();
        self.shown_places(&letters)
            .into_iter()
            .map(|index| letters[index].clone())
            .collect()
    }

    /// The places in `letters` (`rack_letters`) of the tiles the rack
    /// shows, in order (rack_shown).
    fn shown_places(&self, letters: &[String]) -> Vec<usize> {
        let mut shown = self.remaining_places(letters);
        let threats_shown = *self.analysis_tab.read() == crate::tabs::EngineTab::Threats;
        if !self.draft.read().is_empty() || !self.rack_known() {
            return shown;
        }
        let play = if threats_shown {
            self.play_before_threats()
        } else {
            self.selected_choice().map(|choice| choice.mv)
        };
        let Some(play) = play else {
            return shown;
        };
        for (_, _, letter) in play.placed_tiles() {
            let used = if letter.chars().any(char::is_lowercase) {
                "?".to_string()
            } else {
                letter.to_string()
            };
            if let Some(at) = shown.iter().position(|&index| {
                letters[index] == used
                    || magpie_client::types::display_letter(&letters[index]) == used
            }) {
                shown.remove(at);
            }
        }
        shown
    }

    /// The place in `rack_letters` of the tile the rack shows at `shown`.
    fn rack_place(&self, shown: usize) -> Option<usize> {
        let letters = self.rack_letters();
        self.shown_places(&letters).get(shown).copied()
    }

    /// Whether the square is a brick, which ends a word as the board's edge
    /// does.
    fn is_brick(&self, row: usize, col: usize) -> bool {
        self.record
            .read()
            .as_ref()
            .and_then(|record| Some(record.layout.as_ref()?.is_open(row, col)))
            .is_some_and(|open| !open)
    }

    fn square_is_open(&self, row: usize, col: usize) -> bool {
        let Some(position) = self.position() else {
            return false;
        };
        row < position.dim()
            && col < position.dim()
            && position.tile(row, col).is_none()
            && !self.is_brick(row, col)
            && !self
                .draft
                .read()
                .iter()
                .any(|tile| tile.row == row && tile.col == col)
    }

    /// The draft's move text, in the move box, in the notation shown.
    fn show_draft(mut self) {
        let draft = self.draft.read().clone();
        let text = if draft.is_empty() {
            String::new()
        } else {
            let direction = (*self.typing.read()).map(|cursor| cursor.direction);
            let tiles: Vec<_> = draft
                .iter()
                .map(|tile| (tile.row, tile.col, tile.letter.clone()))
                .collect();
            self.position()
                .and_then(|position| placement_text(&position, &tiles, direction))
                .map(|text| self.notation().move_text(&text))
                .unwrap_or_default()
        };
        self.move_text.set(text);
        self.selected.set(None);
        self.picked.set(Vec::new());
        self.threats_play.set(None);
    }

    /// Clears the draft, returning its tiles to the rack.
    pub fn clear_draft(mut self) {
        self.draft.set(Vec::new());
        self.held.set(Vec::new());
        self.typing.set(None);
        self.blank_pending.set(None);
    }

    /// Takes the tiles on the board back to the rack: those put down, or
    /// with none, the selected move's the board shows. Returns whether
    /// there were any.
    pub fn recall_tiles(mut self) -> bool {
        if !self.draft.read().is_empty() {
            self.return_tiles();
            return true;
        }
        let previewed = self.previews_tiles();
        if previewed {
            self.selected.set(None);
            self.picked.set(Vec::new());
        } else if self.play_before_threats().is_some() {
            self.threats_play.set(None);
            return true;
        }
        previewed
    }

    /// Whether the board shows the selected play's tiles, as one entered in
    /// the Moves list.
    fn previews_tiles(&self) -> bool {
        self.selected_choice()
            .is_some_and(|choice| !choice.mv.placed_tiles().is_empty())
    }

    /// Whether there are tiles on the board for `recall_tiles` to take back.
    pub fn has_tiles_to_recall(&self) -> bool {
        !self.draft.read().is_empty()
            || self.previews_tiles()
            || self.play_before_threats().is_some()
    }

    /// Takes every tile put down back to the rack, and empties the move
    /// box they filled.
    pub fn return_tiles(self) {
        self.clear_draft();
        self.show_draft();
    }

    /// Types `text` as the rack of the player on turn: a different rack
    /// ends the analysis of the old one, and takes back any tiles put down.
    /// Against MAGPIE the rack is the one dealt, which the engine plays
    /// from: it isn't typed.
    pub fn edit_rack(mut self, text: &str) {
        if self.session().is_some() {
            return;
        }
        // `.` is a blank too, as `?`; a multi-character letter (Catalan's
        // QU, NY and L·L) can be typed without its brackets, or with the
        // key for it (Y for NY).
        let rack: String = text
            .split_whitespace()
            .collect::<String>()
            .to_uppercase()
            .replace('.', "?");
        let rack = match self.distribution.peek().as_ref() {
            Some(distribution) => distribution.read_typed_keys(&rack),
            None => rack,
        };
        if *self.rack.read() == rack {
            return;
        }
        self.stop_analysis();
        self.clear_draft();
        self.move_text.set(String::new());
        // A turn with no rack recorded keeps the one typed, for coming back.
        if self.recorded_rack().is_empty() {
            if let Some(key) = self.position_key() {
                if rack.is_empty() {
                    self.typed_racks.write().remove(&key);
                } else {
                    self.typed_racks.write().insert(key, rack.clone());
                }
            }
        }
        self.rack.set(rack);
        self.clear_tabs();
        // Its analysis kept from before, if any.
        self.restore_saved();
    }

    /// Puts the keyboard in the rack's box, to type the rack of the turn
    /// shown at once: when it has none yet, outside a game against MAGPIE
    /// (which deals the racks).
    pub(crate) fn focus_rack_box(mut self) {
        if self.session().is_some() || !self.rack.peek().is_empty() || self.game_over_here() {
            return;
        }
        self.rack_typing.set(true);
        spawn_forever(async move {
            // Once the box is drawn. A message box open (a word map
            // building for the new game) keeps the keyboard, and gives it
            // to the rack's box when it closes (toasts.rs).
            crate::platform::sleep_ms(30).await;
            document::eval(
                "const box = document.getElementById('rack-input'); \
                 if (box && document.querySelector('.message-box')) { window.magpieMessageFocus = box; } \
                 else { box?.focus(); }",
            );
        });
    }

    /// Opens the rack's box to type the rack in (Ctrl+R), its letters
    /// selected to type over; not in a game against MAGPIE, whose rack is
    /// the one dealt, nor where the game is over.
    pub fn type_rack(mut self) {
        if self.session().is_some() || self.game_over_here() {
            return;
        }
        self.rack_typing.set(true);
        spawn_forever(async move {
            // Once the box is drawn.
            crate::platform::sleep_ms(30).await;
            document::eval(
                "const box = document.getElementById('rack-input'); if (box) { box.focus(); box.select(); }",
            );
        });
    }

    /// Whether Draw a random rack can draw: a game not against MAGPIE (whose
    /// racks come from its own bag), at a turn that takes a move, with its
    /// tiles known.
    pub fn can_draw_rack(&self) -> bool {
        let over = self
            .record
            .read()
            .as_ref()
            .is_some_and(|record| record.ended && *self.cursor.read() >= record.event_count());
        self.can_act()
            && !self.engine_busy()
            && !over
            && self.session().is_none()
            && self.distribution.read().is_some()
    }

    /// Draws a random rack from the tiles not on the board (the bag and the
    /// other rack, less the tiles the opponent is known to hold from a phony
    /// they took back), in alphabetical order; the shown tab then analyzes it.
    pub fn draw_random_rack(self) {
        self.draw_rack_keeping(false);
    }

    /// Draws the player on turn's rack after a commit (Settings ▸ Game
    /// ▸ Draw a random rack after each commit): what they kept from their
    /// last move, when the record has their rack, and random tiles for the
    /// rest.
    pub fn draw_rack_after_commit(self) {
        self.draw_rack_keeping(true);
    }

    fn draw_rack_keeping(mut self, keep_leave: bool) {
        if !self.can_draw_rack() {
            return;
        }
        let Some(position) = self.position() else {
            return;
        };
        let Some(distribution) = self.distribution.read().clone() else {
            return;
        };
        let leave: Vec<String> = if keep_leave {
            self.record
                .read()
                .as_ref()
                .map(|record| record.leave_before(*self.cursor.read(), position.on_turn))
                .unwrap_or_default()
        } else {
            Vec::new()
        };
        let known = split_letters(&self.known_opponent_rack());
        let (leave, pool) = rack_pool(&distribution, &position, leave, &known);
        let seed = u64::from(crate::platform::random_seed());
        let wanted = RACK_TILES.saturating_sub(leave.len());
        let mut tiles = leave;
        tiles.extend(
            random_picks(pool.len(), wanted, seed)
                .into_iter()
                .map(|index| pool[index].clone()),
        );
        // In the distribution's order, the kept tiles among the drawn.
        tiles.sort_by_key(|tile| {
            distribution
                .letters
                .iter()
                .position(|entry| magpie_client::types::display_letter(&entry.letter) == tile)
        });
        self.rack_typing.set(false);
        self.edit_rack(&join_letters(&tiles));
    }

    /// Puts down `letter` (a blank's in lower case) on an open square.
    /// Puts `letter` on the square, from the rack tile at `from` (its
    /// place in `rack_letters`), or typed.
    fn put(mut self, row: usize, col: usize, letter: String, from: Option<usize>) {
        if !self.square_is_open(row, col) {
            return;
        }
        self.draft.write().push(DraftTile {
            row,
            col,
            letter,
            from,
        });
        self.show_draft();
    }

    /// A rack tile was tapped: it is held, to go where a square is tapped
    /// next; tapping it again lets go.
    pub fn tap_rack_tile(mut self, index: usize, letter: String) {
        let tapped = HeldTile { index, letter };
        let mut picks = self.held_tiles();
        match picks.iter().position(|pick| *pick == tapped) {
            Some(at) => {
                picks.remove(at);
            }
            None => picks.push(tapped),
        }
        self.held.set(picks);
    }

    /// The rack tiles picked, in the order they were picked: the first goes
    /// down where a square is tapped, and Exchange throws them all back. A
    /// pick whose place no longer shows its letter (a tile put down, the
    /// tiles shown changed) moves to the nearest tile of its letter not
    /// picked already, or goes.
    pub fn held_tiles(&self) -> Vec<HeldTile> {
        let shown = self.rack_shown();
        let mut taken = vec![false; shown.len()];
        let mut picks = Vec::new();
        for pick in self.held.read().iter() {
            let place = (0..shown.len())
                .filter(|&index| !taken[index] && shown[index] == pick.letter)
                .min_by_key(|&index| index.abs_diff(pick.index));
            if let Some(index) = place {
                taken[index] = true;
                picks.push(HeldTile {
                    index,
                    letter: pick.letter.clone(),
                });
            }
        }
        picks
    }

    /// The rack tile picked first: the one a tapped square takes.
    pub fn held_tile(&self) -> Option<HeldTile> {
        self.held_tiles().into_iter().next()
    }

    /// Lets go of the picked rack tile at `index` (put down, or dragged),
    /// keeping the others.
    fn drop_pick(mut self, index: usize) {
        let mut picks = self.held_tiles();
        picks.retain(|pick| pick.index != index);
        self.held.set(picks);
    }

    /// Lets go of every rack tile picked. Returns whether any was.
    pub fn let_go_of_tiles(mut self) -> bool {
        let any = !self.held.read().is_empty();
        self.held.set(Vec::new());
        any
    }

    /// From the keyboard on a rack tile: picks the first tile of the letter
    /// typed not yet picked (a blank for `?`, Catalan's Y for NY), and with
    /// every tile of it picked, lets go of them all, so the letter again
    /// and again goes from one of them picked to all of them and back to
    /// none. Backspace lets go of the tile picked last. Returns whether the
    /// key is the rack's (a letter, `?` or Backspace).
    pub fn pick_rack_key(mut self, key: &str) -> bool {
        let mut picks = self.held_tiles();
        if key == "Backspace" {
            let had = picks.pop().is_some();
            self.held.set(picks);
            return had;
        }
        let mut chars = key.chars();
        let (Some(typed), None) = (chars.next(), chars.next()) else {
            return false;
        };
        if !(typed.is_alphabetic() || typed == '?') {
            return false;
        }
        let upper = typed.to_uppercase().to_string();
        let shown = self.rack_shown();
        let tiles_of = |wanted: &str| -> Vec<usize> {
            (0..shown.len())
                .filter(|&index| {
                    magpie_client::types::display_letter(&shown[index]).to_uppercase() == wanted
                })
                .collect()
        };
        // The letter's own tiles, or with none, those its key types.
        let mut tiles = tiles_of(&upper);
        if tiles.is_empty() {
            let keyed = self
                .distribution
                .peek()
                .as_ref()
                .and_then(|distribution| distribution.key_tile(typed.to_ascii_uppercase()))
                .map(|tile| tile.to_uppercase());
            tiles = keyed.as_deref().map(tiles_of).unwrap_or_default();
        }
        // A letter the rack hasn't does nothing, but is kept from going
        // elsewhere.
        if tiles.is_empty() {
            return true;
        }
        let free = tiles
            .iter()
            .copied()
            .find(|&index| !picks.iter().any(|pick| pick.index == index));
        match free {
            Some(index) => picks.push(HeldTile {
                index,
                letter: shown[index].clone(),
            }),
            None => picks.retain(|pick| !tiles.contains(&pick.index)),
        }
        self.held.set(picks);
        true
    }

    /// Whether the bag has the tiles an exchange needs: as many as a rack
    /// holds, the engine's rule (is_exchange_allowed, validated_move.c).
    /// With the bag unknown, the engine decides.
    pub fn bag_allows_exchange(&self) -> bool {
        self.bag_tiles()
            .is_none_or(|bag| bag as usize >= RACK_TILES)
    }

    /// Why the tiles picked can't be exchanged, if the bag is why.
    pub fn exchange_refusal(&self) -> Option<String> {
        if self.bag_allows_exchange() {
            return None;
        }
        let bag = self.bag_tiles().unwrap_or(0);
        Some(tr!(
            "Too few tiles in the bag to exchange: it has {bag}, and an exchange needs {tiles}.",
            bag,
            tiles = RACK_TILES
        ))
    }

    /// The rack's tiles an exchange of `picks` keeps, in the rack's order.
    pub fn kept_after(&self, picks: &[HeldTile]) -> Vec<String> {
        let mut kept = self.rack_letters();
        for pick in picks {
            if let Some(at) = kept.iter().position(|letter| *letter == pick.letter) {
                kept.remove(at);
            }
        }
        kept
    }

    /// Exchange: puts the exchange of the rack tiles picked in the Moves
    /// list, as "exch" and the tiles typed in the move box does. Returns
    /// false, doing nothing, with none picked; with too few tiles in the
    /// bag, says so instead.
    pub fn exchange_held(mut self) -> bool {
        let mut picks = self.held_tiles();
        if picks.is_empty() {
            return false;
        }
        if let Some(refusal) = self.exchange_refusal() {
            self.warn(refusal);
            return true;
        }
        picks.sort_by_key(|pick| pick.index);
        let letters: Vec<String> = picks.into_iter().map(|pick| pick.letter).collect();
        self.clear_draft();
        let exchange = format!("exch {}", join_letters(&letters));
        self.move_text.set(self.notation().move_text(&exchange));
        self.add_typed_move();
        true
    }

    /// A board square was tapped: a draft tile there goes back to the rack;
    /// on an open square the held tile goes down, or typing starts there
    /// (tapping the typing square again turns its direction across to down,
    /// and once more stops typing).
    pub fn tap_square(mut self, row: usize, col: usize) {
        // A tile played, or of the play selected, shows its words'
        // definitions, when they are shown.
        if self.show_definitions(row, col) {
            return;
        }
        // A finished game takes moves at its earlier turns, not its end.
        if self.game_over_here() {
            return;
        }
        let draft_index = self
            .draft
            .read()
            .iter()
            .position(|tile| tile.row == row && tile.col == col);
        if let Some(index) = draft_index {
            self.draft.write().remove(index);
            self.show_draft();
            return;
        }
        if !self.square_is_open(row, col) {
            return;
        }
        let held = self.held_tile();
        if let Some(HeldTile { letter, index }) = held {
            // The tile picked, not the first of its letter.
            let from = self.rack_place(index);
            self.drop_pick(index);
            if letter == "?" {
                self.ask_blank(row, col, from);
            } else {
                self.put(row, col, letter, from);
            }
            return;
        }
        let cursor = *self.typing.read();
        let direction = match cursor {
            // Tapping the typing square again: across, then down, then off.
            Some(cursor) if cursor.row == row && cursor.col == col => match cursor.direction {
                Direction::Horizontal => Direction::Vertical,
                Direction::Vertical => {
                    self.typing.set(None);
                    self.show_draft();
                    return;
                }
            },
            Some(cursor) => cursor.direction,
            None => Direction::Horizontal,
        };
        self.typing.set(Some(TypingCursor {
            row,
            col,
            direction,
        }));
        self.show_draft();
    }

    fn ask_blank(mut self, row: usize, col: usize, from: Option<usize>) {
        self.blank_pending.set(Some(PendingBlank {
            row,
            col,
            blank: true,
            from,
        }));
        self.dialog.set(Some(Dialog::BlankPicker));
    }

    /// Opens the letter picker for the typing square: for a letter the
    /// keyboard has no key for (Ä, Ł, Ç), or that the system's accent menu
    /// types without a key press the board sees. It goes down as a typed
    /// letter does.
    pub fn pick_letter(mut self) {
        let Some(cursor) = *self.typing.read() else {
            self.note(tr!(
                "Tap a square on the board first, then pick the letter to put there."
            ));
            return;
        };
        self.blank_pending.set(Some(PendingBlank {
            row: cursor.row,
            col: cursor.col,
            blank: false,
            from: None,
        }));
        self.dialog.set(Some(Dialog::LetterPicker));
    }

    /// A tile was dragged: from the rack to a square, from square to square,
    /// from a square back to the rack, or to another place in the rack.
    fn drop_tile(mut self, drop: TileDrop) {
        match (drop.source, drop.target) {
            (
                DragEnd {
                    rack: Some(index), ..
                },
                DragEnd {
                    rack_slot: Some(slot),
                    ..
                },
            ) => {
                if let Some(index) = index.as_u64() {
                    self.move_rack_tile(index as usize, slot);
                }
            }
            (
                DragEnd {
                    rack: Some(index), ..
                },
                DragEnd {
                    square: Some([row, col]),
                    ..
                },
            ) => {
                let letter = index
                    .as_u64()
                    .and_then(|index| self.rack_shown().get(index as usize).cloned());
                let Some(letter) = letter else { return };
                if !self.square_is_open(row, col) {
                    return;
                }
                // The tile dragged, not the first of its letter.
                let from = index
                    .as_u64()
                    .and_then(|index| self.rack_place(index as usize));
                if let Some(index) = index.as_u64() {
                    self.drop_pick(index as usize);
                }
                if letter == "?" {
                    self.ask_blank(row, col, from);
                } else {
                    self.put(row, col, letter, from);
                }
            }
            (
                DragEnd {
                    square: Some([from_row, from_col]),
                    ..
                },
                target,
            ) => {
                let index = self
                    .draft
                    .read()
                    .iter()
                    .position(|tile| tile.row == from_row && tile.col == from_col);
                let Some(index) = index else { return };
                match target {
                    DragEnd {
                        square: Some([row, col]),
                        ..
                    } if self.square_is_open(row, col) => {
                        let mut draft = self.draft.write();
                        draft[index].row = row;
                        draft[index].col = col;
                    }
                    DragEnd { rack: Some(_), .. } => {
                        self.draft.write().remove(index);
                    }
                    _ => return,
                }
                self.show_draft();
            }
            _ => {}
        }
    }

    /// The picker chose the pending blank's letter.
    pub fn choose_blank(mut self, letter: &str) {
        let pending = *self.blank_pending.read();
        self.blank_pending.set(None);
        self.dialog.set(None);
        match pending {
            Some(PendingBlank {
                row,
                col,
                blank: true,
                from,
            }) => {
                self.put(row, col, letter.to_lowercase(), from);
                self.advance_typing_from(row, col);
            }
            Some(PendingBlank {
                row,
                col,
                blank: false,
                ..
            }) => self.type_tile(row, col, letter.to_uppercase(), false),
            None => {}
        }
        // Typing carries on where the picker interrupted it.
        document::eval("document.querySelector('.board-frame')?.focus()");
    }

    /// Moves the typing cursor past (row, col) to the next open square.
    fn advance_typing_from(mut self, row: usize, col: usize) {
        let Some(cursor) = *self.typing.read() else {
            return;
        };
        if (cursor.row, cursor.col) != (row, col) {
            return;
        }
        let Some(dim) = self.position().map(|position| position.dim()) else {
            return;
        };
        let (mut next_row, mut next_col) = (row, col);
        loop {
            match cursor.direction {
                Direction::Horizontal => next_col += 1,
                Direction::Vertical => next_row += 1,
            }
            if next_row >= dim || next_col >= dim || self.is_brick(next_row, next_col) {
                self.typing.set(None);
                return;
            }
            if self.square_is_open(next_row, next_col) {
                self.typing.set(Some(TypingCursor {
                    row: next_row,
                    col: next_col,
                    ..cursor
                }));
                return;
            }
        }
    }

    /// Moves the typing cursor on to the next open square, leaving its
    /// own empty; at the board's edge it stays.
    fn skip_typing_square(mut self, cursor: TypingCursor) {
        let Some(dim) = self.position().map(|position| position.dim()) else {
            return;
        };
        let (mut row, mut col) = (cursor.row, cursor.col);
        loop {
            match cursor.direction {
                Direction::Horizontal => col += 1,
                Direction::Vertical => row += 1,
            }
            if row >= dim || col >= dim {
                return;
            }
            if self.square_is_open(row, col) {
                self.typing.set(Some(TypingCursor { row, col, ..cursor }));
                return;
            }
        }
    }

    /// Moves the typing cursor back to the open square before it, over
    /// any tiles already played; at the board's edge it stays.
    fn retreat_typing(mut self) {
        let Some(cursor) = *self.typing.read() else {
            return;
        };
        let (mut row, mut col) = (cursor.row, cursor.col);
        loop {
            let back = match cursor.direction {
                Direction::Horizontal => col.checked_sub(1).map(|back| (row, back)),
                Direction::Vertical => row.checked_sub(1).map(|back| (back, col)),
            };
            let Some((back_row, back_col)) = back else {
                return;
            };
            (row, col) = (back_row, back_col);
            if self.is_brick(row, col) {
                return;
            }
            if self.square_is_open(row, col) {
                self.typing.set(Some(TypingCursor { row, col, ..cursor }));
                return;
            }
        }
    }

    /// A key typed on the board. Returns whether it was used.
    pub fn type_key(mut self, key: &str) -> bool {
        match key {
            "Escape" => {
                self.clear_draft();
                self.show_draft();
                true
            }
            "Backspace" => {
                let removed = self.draft.write().pop();
                // With nothing put down, the cursor backs up past where
                // typing started, to start the play sooner.
                if removed.is_none() {
                    self.retreat_typing();
                }
                if let Some(tile) = removed {
                    let direction = self
                        .typing
                        .read()
                        .map_or(Direction::Horizontal, |cursor| cursor.direction);
                    self.typing.set(Some(TypingCursor {
                        row: tile.row,
                        col: tile.col,
                        direction,
                    }));
                    self.show_draft();
                }
                true
            }
            // Space moves the arrow on, over the square, as in Macondo.
            " " => {
                let Some(cursor) = *self.typing.read() else {
                    return false;
                };
                self.skip_typing_square(cursor);
                true
            }
            // Enter lists the move put down in Moves, and again commits
            // it once listed; Ctrl+Enter commits it (assets/shortcuts.js).
            // Zen mode shows no Moves: there Enter commits the move put
            // down at once, and never a play selected in the hidden list.
            "Enter" if self.settings.read().zen => {
                if !self.move_text.read().trim().is_empty() {
                    self.commit();
                }
                true
            }
            "Enter" => {
                let listed = self.draft.read().is_empty()
                    && self.move_text.read().trim().is_empty()
                    && self.selected_choice().is_some();
                if listed {
                    self.commit();
                } else {
                    self.add_typed_move();
                }
                true
            }
            // Down takes the tiles on the board back to the rack.
            "ArrowDown" => self.recall_tiles(),
            _ => self.type_letter(key, false),
        }
    }

    /// A key typed on the board with Shift: a letter puts down the blank
    /// as that letter when the rack has a blank (or isn't known), and
    /// otherwise the letter's own tile, as without Shift; any other key is
    /// as without Shift.
    pub fn type_shifted_key(self, key: &str) -> bool {
        let mut chars = key.chars();
        match (chars.next(), chars.next()) {
            (Some(typed), None) if typed.is_alphabetic() => self.type_letter(key, true),
            _ => self.type_key(key),
        }
    }

    /// Greedy typing (D48): a letter takes that tile from the rack, or the
    /// blank when the rack has no such tile; `?` asks for a blank's letter.
    /// With the rack unknown, any letter of the distribution goes down.
    /// `as_blank` (Shift) takes the blank first, when the rack has one.
    fn type_letter(self, key: &str, as_blank: bool) -> bool {
        let Some(cursor) = *self.typing.read() else {
            return false;
        };
        let mut chars = key.chars();
        let (Some(typed), None) = (chars.next(), chars.next()) else {
            return false;
        };
        if typed == '?' {
            self.ask_blank(cursor.row, cursor.col, None);
            return true;
        }
        if !typed.is_alphabetic() {
            return false;
        }
        let upper = typed.to_uppercase().to_string();
        // A letter of the distribution, or a key for a tile a keyboard
        // doesn't have (Catalan's Y for NY): anything else is let go.
        let tile = match self.distribution.read().as_ref() {
            None => Some(upper),
            Some(distribution) if distribution.find(&upper).is_some() => Some(upper),
            Some(distribution) => typed
                .to_uppercase()
                .next()
                .and_then(|key| distribution.key_tile(key)),
        };
        if let Some(tile) = tile {
            self.type_tile(cursor.row, cursor.col, tile, as_blank);
        }
        true
    }

    /// A tile typed or picked (upper case) for the square at (row, col),
    /// greedily (D48): the rack's own tile, or its blank as the letter
    /// when it has none (or with `as_blank`, first); with the rack
    /// unknown, the letter as asked. A rack with neither puts nothing.
    fn type_tile(self, row: usize, col: usize, upper: String, as_blank: bool) {
        let letter = if !self.rack_known() {
            if as_blank {
                upper.to_lowercase()
            } else {
                upper
            }
        } else {
            let remaining = self.remaining_rack();
            let has_blank = remaining.iter().any(|letter| letter == "?");
            if as_blank && has_blank {
                upper.to_lowercase()
            } else if remaining.contains(&upper) {
                upper
            } else if has_blank {
                upper.to_lowercase()
            } else {
                return;
            }
        };
        self.put(row, col, letter, None);
        self.advance_typing_from(row, col);
    }

    /// The letters the blank picker offers: the distribution's, without
    /// the blank.
    pub fn blank_choices(&self) -> Vec<String> {
        self.distribution
            .read()
            .as_ref()
            .map(|distribution| {
                distribution
                    .letters
                    .iter()
                    .filter(|letter| letter.letter != "?")
                    .map(|letter| letter.letter.clone())
                    .collect()
            })
            .unwrap_or_else(|| split_letters("ABCDEFGHIJKLMNOPQRSTUVWXYZ"))
    }
}

#[cfg(test)]
mod tests {
    use crate::play::PlaySession;
    use crate::state::AppState;
    use dioxus::prelude::*;
    use magpie_client::types::ChallengeRule;

    /// Runs `body` with an app state, in a runtime its signals can live in.
    fn with_state(body: impl FnOnce(AppState)) {
        let mut dom = VirtualDom::new(|| rsx! {});
        dom.rebuild_in_place();
        dom.in_scope(ScopeId::ROOT, || body(AppState::new()));
    }

    /// Shift with a letter puts the blank down as it, while the rack has a
    /// blank, and the letter's own tile when it hasn't.
    #[test]
    fn shift_puts_the_blank_down_as_the_letter() {
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.rack.set("AE?".into());
            state.typing.set(Some(super::TypingCursor {
                row: 7,
                col: 7,
                direction: super::Direction::Horizontal,
            }));
            assert!(state.type_shifted_key("A"));
            assert!(state.type_key("a"));
            assert!(state.type_shifted_key("E"));
            let letters: Vec<String> = state
                .draft
                .read()
                .iter()
                .map(|tile| tile.letter.clone())
                .collect();
            assert_eq!(letters, ["a", "A", "E"]);
        });
    }

    /// Of two tiles of a letter, the one tapped is picked, not the first;
    /// more taps pick more, in order, and a tapped square takes the first.
    /// Moved, a pick stays; a shuffle lets them all go.
    #[test]
    fn the_rack_tiles_tapped_are_the_ones_picked() {
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.rack.set("EAE".into());
            state
                .rack_order
                .set(vec!["E".into(), "A".into(), "E".into()]);
            assert_eq!(state.rack_shown(), ["E", "A", "E"]);
            let picked = |state: &AppState| -> Vec<usize> {
                state.held_tiles().iter().map(|tile| tile.index).collect()
            };
            state.tap_rack_tile(2, "E".into());
            state.tap_rack_tile(1, "A".into());
            assert_eq!(picked(&state), [2, 1]);
            // Tapped again, a tile is let go.
            state.tap_rack_tile(2, "E".into());
            assert_eq!(picked(&state), [1]);
            state.tap_rack_tile(2, "E".into());
            assert_eq!(picked(&state), [1, 2]);
            // Moved, the picks keep their tiles.
            assert_eq!(state.move_rack_tile(2, 0), Some(0));
            assert_eq!(state.rack_shown(), ["E", "E", "A"]);
            assert_eq!(picked(&state), [2, 0]);
            // The square tapped takes the A, picked first; the E is still
            // picked where the rack now shows it.
            state.tap_square(7, 7);
            assert_eq!(state.draft.read()[0].letter, "A");
            assert_eq!(state.rack_shown(), ["E", "E"]);
            assert_eq!(picked(&state), [0]);
            state.shuffle_rack();
            assert!(state.held_tiles().is_empty());
        });
    }

    /// A tile put down leaves the rack from where it was: of two E's, the
    /// second put down leaves the first in its place, and a reorder after
    /// keeps the tile put down its own.
    #[test]
    fn a_tile_put_down_is_the_one_tapped() {
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.rack.set("EAE".into());
            state
                .rack_order
                .set(vec!["E".into(), "A".into(), "E".into()]);
            state.tap_rack_tile(2, "E".into());
            state.tap_square(7, 7);
            assert_eq!(state.draft.read()[0].from, Some(2));
            assert_eq!(state.rack_shown(), ["E", "A"]);
            assert_eq!(state.remaining_places(&state.rack_letters()), [0, 1]);
            // Moving the A before the E left: the tile put down stays the
            // last E's.
            assert_eq!(state.move_rack_tile(1, 0), Some(0));
            assert_eq!(state.rack_shown(), ["A", "E"]);
        });
    }

    /// From the keyboard: a letter picks the next tile of it, and once all
    /// are picked lets go of them; Backspace lets go of the last picked,
    /// and a blank is picked with ?.
    #[test]
    fn letters_typed_on_the_rack_pick_its_tiles() {
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.rack.set("EIIUUV?".into());
            let picked = |state: &AppState| -> Vec<String> {
                state
                    .held_tiles()
                    .into_iter()
                    .map(|tile| tile.letter)
                    .collect()
            };
            assert!(state.pick_rack_key("i"));
            assert!(state.pick_rack_key("U"));
            assert!(state.pick_rack_key("i"));
            assert!(state.pick_rack_key("?"));
            assert_eq!(picked(&state), ["I", "U", "I", "?"]);
            // Both Is picked, I again lets go of them, and again picks one.
            assert!(state.pick_rack_key("I"));
            assert_eq!(picked(&state), ["U", "?"]);
            assert!(state.pick_rack_key("i"));
            assert_eq!(picked(&state), ["U", "?", "I"]);
            // A letter the rack hasn't is kept from elsewhere, and does
            // nothing.
            assert!(state.pick_rack_key("Z"));
            assert_eq!(picked(&state), ["U", "?", "I"]);
            assert!(state.pick_rack_key("Backspace"));
            assert_eq!(picked(&state), ["U", "?"]);
            // Space is the tile's own: it picks the tile focused.
            assert!(!state.pick_rack_key(" "));
            assert!(state.let_go_of_tiles());
            assert!(state.held_tiles().is_empty());
        });
    }

    /// An exchange keeps the rack's other tiles, one of each picked gone.
    #[test]
    fn an_exchange_keeps_the_tiles_not_picked() {
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.rack.set("EIIUUVW".into());
            state.rack_order.set(
                ["E", "I", "I", "U", "U", "V", "W"]
                    .map(String::from)
                    .to_vec(),
            );
            for (index, letter) in [(1, "I"), (3, "U"), (5, "V")] {
                state.tap_rack_tile(index, letter.into());
            }
            let picks = state.held_tiles();
            assert_eq!(state.kept_after(&picks), ["E", "I", "U", "W"]);
            // No lexicon's tiles known here: the bag is the engine's to judge.
            assert!(state.exchange_refusal().is_none());
        });
    }

    /// A Catalan game: tiles of several letters and Ç.
    fn catalan() -> magpie_client::types::Distribution {
        let letters = [
            "?", "A", "C", "Ç", "E", "L", "L·L", "N", "NY", "QU", "S", "U",
        ];
        magpie_client::types::Distribution {
            name: "catalan".into(),
            letters: letters
                .into_iter()
                .map(|letter| magpie_client::types::DistributionLetter {
                    letter: letter.into(),
                    blank: if letter == "?" {
                        String::new()
                    } else {
                        letter.to_lowercase()
                    },
                    count: 2,
                    score: 1,
                    vowel: false,
                })
                .collect(),
        }
    }

    /// Catalan's keys type the tiles a keyboard lacks, as on Woogles: Y is
    /// NY, Shift+W the blank as L·L, Q is QU; the letter picker puts a tile
    /// down as typing does.
    #[test]
    fn keys_type_catalans_tiles_of_several_letters() {
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.distribution.set(Some(catalan()));
            state.rack.set("A[NY]?[QU]E".into());
            state.typing.set(Some(super::TypingCursor {
                row: 7,
                col: 7,
                direction: super::Direction::Horizontal,
            }));
            assert!(state.type_key("y"));
            assert!(state.type_shifted_key("W"));
            assert!(state.type_key("Q"));
            // K is Ç, which the rack hasn't, nor a blank any more.
            assert!(state.type_key("K"));
            state.pick_letter();
            assert_eq!(
                *state.dialog.peek(),
                Some(crate::state::Dialog::LetterPicker)
            );
            state.choose_blank("E");
            let letters: Vec<String> = state
                .draft
                .read()
                .iter()
                .map(|tile| tile.letter.clone())
                .collect();
            assert_eq!(letters, ["NY", "l·l", "QU", "E"]);
        });
    }

    /// A recorded rack's tile of several letters stays one tile when its
    /// turn is shown, and goes to the engine in its brackets.
    #[test]
    fn a_recorded_rack_keeps_its_tiles_of_several_letters() {
        with_state(|mut state| {
            let mut record = crate::score_edit::tests::record(&[[0, 0]]);
            let cgp = &mut record.positions[0].cgp;
            *cgp = cgp.replace(" / ", " EEHI[NY]OS/ ");
            state.record.set(Some(record));
            state.distribution.set(Some(catalan()));
            state.go_to(0);
            assert_eq!(*state.rack.read(), "EEHI[NY]OS");
            let letters = state.rack_letters();
            assert_eq!(letters.len(), 7);
            assert!(letters.contains(&"NY".to_string()));
        });
    }

    /// The hint under the move box says which keys type which tiles.
    #[test]
    fn the_hint_names_the_keys_that_type_tiles() {
        assert_eq!(
            crate::components::rack::tile_keys_note(&catalan()).as_deref(),
            Some("Q types QU, W types L·L, Y types NY, K types Ç")
        );
    }

    /// The rack and move boxes read the same keys, and tiles typed out.
    #[test]
    fn the_rack_and_move_boxes_read_catalans_keys() {
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.distribution.set(Some(catalan()));
            state.edit_rack("AWYQUk");
            assert_eq!(*state.rack.peek(), "A[L·L][NY][QU][Ç]");
            // K is a column: only the tiles take the keys.
            assert_eq!(state.read_typed_move("8K AY"), "8K A[NY]");
            assert_eq!(state.read_typed_move("ex QW"), "ex [QU][L·L]");
        });
    }

    /// Against MAGPIE the engine plays from the rack it dealt: a rack typed
    /// in its place had moves listed that it refused ("tiles played 'GRUP'
    /// are not on the rack").
    #[test]
    fn a_rack_dealt_by_magpie_is_not_typed() {
        with_state(|mut state| {
            state.rack.set("AEGPRRX".into());
            state.play.set(Some(PlaySession {
                human: 0,
                rule: ChallengeRule::Double,
                hidden_phonies: true,
                clock: None,
                finished: false,
                lost_on_time: None,
                game_id: crate::play::new_game_id(),
            }));
            state.edit_rack("UGRAUPE");
            assert_eq!(*state.rack.peek(), "AEGPRRX");
            assert!(!state.can_draw_rack());
            // A game not against MAGPIE takes the rack typed.
            state.play.set(None);
            state.edit_rack("UGRAUPE");
            assert_eq!(*state.rack.peek(), "UGRAUPE");
        });
    }

    /// Drawn with a tile the opponent is known to hold, the rack was refused
    /// by the engine ("rack 'FGIILRS' is not available in the bag").
    #[test]
    fn a_random_rack_leaves_the_opponent_the_tiles_they_showed() {
        with_state(|mut state| {
            // Two of each letter: 24 tiles, 22 of them not the opponent's.
            state.distribution.set(Some(catalan()));
            let mut record = crate::score_edit::tests::record(&[[0, 0]]);
            record.positions[0].known = [String::new(), "AA".into()];
            state.record.set(Some(record));
            for _ in 0..50 {
                state.draw_random_rack();
                let rack = state.rack.peek().clone();
                assert_eq!(super::split_letters(&rack).len(), 7, "{rack}");
                assert!(!rack.contains('A'), "{rack}");
            }
            // What was kept stays, less what can't be.
            let position = state.position().unwrap();
            let letters = |text: &str| super::split_letters(text);
            let (leave, pool) =
                super::rack_pool(&catalan(), &position, letters("AEE?"), &letters("A"));
            assert_eq!(leave, ["A", "E", "E", "?"]);
            assert!(!pool.iter().any(|letter| letter == "A" || letter == "E"));
            assert_eq!(pool.len(), 24 - 1 - 4);
            let (leave, _) = super::rack_pool(&catalan(), &position, letters("AE"), &letters("AA"));
            assert_eq!(leave, ["E"]);
        });
    }

    /// Both players' random racks can have a letter's last tile. Once one
    /// played it, the other, having kept theirs, was dealt it again, for the
    /// engine to refuse ("rack 'AEEKNQX' is not available in the bag").
    #[test]
    fn a_random_rack_drops_a_kept_tile_the_other_player_played() {
        with_state(|_| {
            let position = super::Position::from_cgp("NYNYEA/6/6/6/6/6 / 0/0 0", 0, None);
            let position = position.unwrap();
            let letters = |text: &str| super::split_letters(text);
            let on_board: Vec<String> = position.board_letters().map(str::to_string).collect();
            assert!(on_board.iter().any(|letter| letter == "E"), "{on_board:?}");
            let (leave, pool) = super::rack_pool(&catalan(), &position, letters("AEE?"), &[]);
            assert_eq!(leave, ["A", "E", "?"]);
            assert!(!pool.iter().any(|letter| letter == "A" || letter == "E"));
        });
    }

    /// The selected play's tiles come off the rack, but not a threat's,
    /// which are the opponent's.
    #[test]
    fn a_threat_leaves_the_rack_whole() {
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.rack.set("AET".into());
            let mut threat = crate::annotation::tests::sim_play("8H AT", 4, 0.5, 4.0, 1);
            threat.mv.tiles = vec!["A".into(), "T".into()];
            state.choices.set(vec![threat]);
            state.selected.set(Some(0));
            assert_eq!(state.rack_shown(), ["E"]);
            state.analysis_tab.set(crate::tabs::EngineTab::Threats);
            assert_eq!(state.rack_shown(), ["A", "E", "T"]);
        });
    }

    /// The play selected in the tab left stays on the board in the Threats
    /// tab, its tiles off the rack, until it is taken back; threats listed
    /// for another play go.
    #[test]
    fn the_threats_come_after_the_play_on_the_board() {
        use crate::tabs::EngineTab;
        with_state(|mut state| {
            state
                .record
                .set(Some(crate::score_edit::tests::record(&[[0, 0]])));
            state.rack.set("AET".into());
            let mut play = crate::annotation::tests::sim_play("8H AT", 4, 0.5, 4.0, 1);
            play.mv.tiles = vec!["A".into(), "T".into()];
            state.choices.set(vec![play.clone()]);
            state.selected.set(Some(0));
            state.show_tab(EngineTab::Threats);
            assert_eq!(state.play_before_threats(), Some(play.mv.clone()));
            assert_eq!(state.rack_shown(), ["E"]);
            assert!(state.threats_stale());
            // Listed for it, they are kept on coming back to it alone.
            state.threats_listed.set(crate::threats::ThreatsListed {
                key: Some(play.mv.key()),
                after: Some(play.mv.text.clone()),
            });
            state.choices.set(vec![play.clone()]);
            state.show_tab(EngineTab::Moves);
            assert_eq!(state.play_before_threats(), None);
            state.show_tab(EngineTab::Threats);
            assert_eq!(state.choices.read().len(), 1);
            state.show_tab(EngineTab::Moves);
            state.selected.set(None);
            state.show_tab(EngineTab::Threats);
            assert!(state.choices.read().is_empty());
            assert_eq!(state.rack_shown(), ["A", "E", "T"]);
            // Taken back from the Threats tab, the play leaves the board.
            state.threats_play.set(Some(play.mv.clone()));
            assert!(state.has_tiles_to_recall());
            assert!(state.recall_tiles());
            assert_eq!(state.play_before_threats(), None);
        });
    }

    #[test]
    fn a_rack_takes_only_tiles_still_unseen() {
        let pool = vec![
            ("A".to_string(), 2),
            ("Z".to_string(), 1),
            ("?".to_string(), 1),
        ];
        let letters: Vec<String> = ["A", "E", "Z", "?"].map(String::from).to_vec();
        let limit = |text: &str| super::limit_to_unseen(text, &pool, &letters, &[]);
        assert_eq!(limit("AZ?"), ("AZ?".to_string(), None));
        let (kept, note) = limit("AZZ");
        assert_eq!(kept, "AZ");
        assert!(note.unwrap().contains("No Z left"));
        let (kept, note) = limit("a.?");
        assert_eq!(kept, "a.");
        assert!(note.unwrap().contains("blank"));
        // A letter run out of (none is left of E) goes, wherever it was typed.
        let (kept, _) = limit("EAZ");
        assert_eq!(kept, "AZ");
        // A letter the distribution doesn't have is left to be read later.
        assert_eq!(limit("QA").0, "QA");
    }

    #[test]
    fn a_rack_holds_seven_tiles() {
        let limit = |text: &str| limit_rack(text, &[]);
        assert_eq!(limit("AEINRST"), ("AEINRST".to_string(), false));
        assert_eq!(limit("AEINRSTU"), ("AEINRST".to_string(), true));
        assert_eq!(
            limit("A B C D E F ? G"),
            ("A B C D E F ?".to_string(), true)
        );
        assert_eq!(limit("[CH]ABCDEF"), ("[CH]ABCDEF".to_string(), false));
        assert_eq!(limit("[CH]ABCDEFG"), ("[CH]ABCDEF".to_string(), true));
        // Catalan's tiles of several letters typed bare are a tile each.
        let catalan: Vec<String> = ["QU", "NY", "L·L"].map(String::from).to_vec();
        let full = "QUANYL·LEAS";
        assert_eq!(limit_rack(full, &catalan), (full.to_string(), false));
        assert_eq!(
            limit_rack("QUANYL·LEASE", &catalan),
            (full.to_string(), true)
        );
    }

    /// A key for a tile a keyboard lacks counts as that tile: W is L·L.
    #[test]
    fn a_tile_key_counts_against_the_unseen_tiles() {
        let pool = vec![("L·L".to_string(), 1), ("A".to_string(), 3)];
        let letters: Vec<String> = ["A", "L·L"].map(String::from).to_vec();
        let keys = vec![('W', "L·L".to_string())];
        let (kept, note) = super::limit_to_unseen("AWW", &pool, &letters, &keys);
        assert_eq!(kept, "AW");
        assert!(note.unwrap().contains("No L·L left"));
        let (kept, note) = super::limit_to_unseen("al·lA", &pool, &letters, &keys);
        assert_eq!((kept.as_str(), note), ("al·lA", None));
    }

    use super::{limit_rack, random_picks};

    #[test]
    fn random_picks_are_distinct_sorted_and_in_range() {
        for seed in 0..200 {
            let picks = random_picks(20, 7, seed);
            assert_eq!(picks.len(), 7);
            assert!(picks.windows(2).all(|pair| pair[0] < pair[1]));
            assert!(picks.iter().all(|&index| index < 20));
        }
        // Fewer tiles than a rack: all of them.
        assert_eq!(random_picks(3, 7, 5), vec![0, 1, 2]);
        assert!(random_picks(0, 7, 5).is_empty());
        // Different seeds, different racks.
        assert_ne!(random_picks(100, 7, 1), random_picks(100, 7, 2));
    }
}
