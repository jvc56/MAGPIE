#ifndef MOVE_UNDO_H
#define MOVE_UNDO_H

#include "../def/board_defs.h"
#include "../def/game_defs.h"
#include "../def/rack_defs.h"
#include "board.h"
#include "rack.h"
#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Maximum squares that can be modified by a single move, including the lazy
// cross-set updates saved into the same undo so unplay can restore them.
//
// Each board square (including direction and cross index) can appear in
// square_changes only once, even when recording several moves in one undo.
// The unused tail of the array is never cleared or restored.
#define MAX_UNDO_SQUARE_CHANGES (2 * 2 * BOARD_DIM * BOARD_DIM)

typedef struct SquareChange {
  int16_t index; // flat index into Board.squares
  Square old_value;
} SquareChange;

typedef struct MoveUndo {
  // A byte per square makes the first-write check a single indexed load.
  // Keep these flags and the other frequently accessed fields together,
  // before the much larger array of saved copies.
  bool saved_squares[MAX_UNDO_SQUARE_CHANGES];
  int num_square_changes;

  // Board scalar state
  int old_tiles_played;
  uint8_t old_number_of_row_anchors[BOARD_DIM * 2];
  bool old_cross_sets_valid;

  // Player on turn state
  int player_on_turn_index;
  Rack old_rack;
  Equity old_scores[2]; // Both players' scores (needed for end game penalty)

  // Game state
  int old_consecutive_scoreless_turns;
  game_end_reason_t old_game_end_reason;

  // Minimal move info for lazy cross-set updates
  // Only valid if tiles were placed (not pass/exchange)
  uint8_t move_row_start;
  uint8_t move_col_start;
  uint8_t move_tiles_length;
  uint8_t move_dir;
  // One bit per position in the word, including on the 21x21 board.
  // Only newly placed tiles have their bits set.
  uint32_t tiles_placed_mask;

  SquareChange square_changes[MAX_UNDO_SQUARE_CHANGES];
} MoveUndo;

// The anchor update also tests the bit just past a played-through tile.
static_assert(BOARD_DIM < sizeof(((MoveUndo *)0)->tiles_placed_mask) * CHAR_BIT,
              "placement mask needs a bit per square and one spare bit");

static inline void move_undo_reset(MoveUndo *undo) {
  undo->num_square_changes = 0;
  undo->move_tiles_length = 0;
  memset(undo->saved_squares, 0, sizeof(undo->saved_squares));
}

// Save the original square only on its first write within this undo.
static inline void move_undo_save_square(MoveUndo *undo, const Board *board,
                                         unsigned int index) {
  assert(index < MAX_UNDO_SQUARE_CHANGES);
  if (undo->saved_squares[index]) {
    return;
  }
  assert(undo->num_square_changes < MAX_UNDO_SQUARE_CHANGES);
  undo->saved_squares[index] = true;
  SquareChange *change = &undo->square_changes[undo->num_square_changes++];
  change->index = (int16_t)index;
  change->old_value = board->squares[index];
}

// Restore all saved squares
static inline void move_undo_restore_squares(const MoveUndo *undo,
                                             Board *board) {
  for (int i = undo->num_square_changes - 1; i >= 0; i--) {
    board->squares[undo->square_changes[i].index] =
        undo->square_changes[i].old_value;
  }
}

// Helper to save square by row/col/dir/ci before modification
static inline void move_undo_save_square_at(MoveUndo *undo, const Board *board,
                                            int row, int col, int dir, int ci) {
  int index = board_get_square_index(board, row, col, dir, ci);
  move_undo_save_square(undo, board, index);
}

static inline void board_mark_cross_word_tracked(Board *board, int index,
                                                 MoveUndo *undo) {
  Square *square = &board->squares[index];
  move_undo_save_square(undo, board, index);
  square_set_is_cross_word(square, true);
}

// This placement-only version of board_set_letter requires a nonempty
// letter and also clears the occupied square's cross set and cross score.
// In each direction the tile makes a cross word for its two perpendicular
// neighbors. Adjacent rows in either orientation are BOARD_DIM squares apart.
static inline void board_set_letter_tracked(Board *board, int row, int col,
                                            MachineLetter letter,
                                            int cross_indices, MoveUndo *undo) {
  assert(letter != ALPHABET_EMPTY_SQUARE_MARKER);
  for (int cross_idx = 0; cross_idx < cross_indices; cross_idx++) {
    for (int dir = 0; dir < 2; dir++) {
      const int index = board_get_square_index(board, row, col, dir, cross_idx);
      move_undo_save_square(undo, board, index);
      Square *square = &board->squares[index];
      square_set_letter(square, letter);
      square_set_cross_set(square, 0);
      square_set_cross_score(square, 0);
      const int lane = dir == BOARD_HORIZONTAL_DIRECTION ? row : col;
      if (lane > 0) {
        board_mark_cross_word_tracked(board, index - BOARD_DIM, undo);
      }
      if (lane < BOARD_DIM - 1) {
        board_mark_cross_word_tracked(board, index + BOARD_DIM, undo);
      }
    }
  }
}

// Tracked version of board_set_cross_set
static inline void board_set_cross_set_tracked(Board *b, int row, int col,
                                               int dir, int ci,
                                               uint64_t cross_set,
                                               MoveUndo *undo) {
  move_undo_save_square_at(undo, b, row, col, dir, ci);
  square_set_cross_set(board_get_writable_square(b, row, col, dir, ci),
                       cross_set);
}

// Tracked version of board_set_cross_set_with_blank
static inline void board_set_cross_set_with_blank_tracked(Board *b, int row,
                                                          int col, int dir,
                                                          int ci,
                                                          uint64_t cross_set,
                                                          MoveUndo *undo) {
  move_undo_save_square_at(undo, b, row, col, dir, ci);
  const uint64_t cross_set_with_blank = cross_set + !!cross_set;
  square_set_cross_set(board_get_writable_square(b, row, col, dir, ci),
                       cross_set_with_blank);
}

// Tracked version of board_set_cross_score
static inline void board_set_cross_score_tracked(Board *b, int row, int col,
                                                 int dir, int ci,
                                                 Equity cross_score,
                                                 MoveUndo *undo) {
  move_undo_save_square_at(undo, b, row, col, dir, ci);
  square_set_cross_score(board_get_writable_square(b, row, col, dir, ci),
                         cross_score);
}

// Tracked version of board_set_anchor
// Sets the anchor on each of the cross_indices cross indices in use, as
// board_set_letter_tracked does its letter, and updates number_of_row_anchors
// like board_set_anchor.
static inline void board_set_anchor_tracked(Board *board, int row, int col,
                                            int dir, bool anchor,
                                            int cross_indices, MoveUndo *undo) {
  // Every anchor writer sets every cross index in use, so ci 0 holds the value
  // of all of them. An unchanged anchor needs no save and no write.
  if (board_get_readonly_square(board, row, col, dir, 0)->anchor == anchor) {
    assert(cross_indices == 1 ||
           board_get_readonly_square(board, row, col, dir, 1)->anchor ==
               anchor);
    return;
  }
  // The value changed, so the lane count changes exactly once.
  const int lane = board_get_number_of_row_anchors_index(board, row, col, dir);
  board->number_of_row_anchors[lane] += anchor ? 1 : -1;
  for (int cross_idx = 0; cross_idx < cross_indices; cross_idx++) {
    const int index = board_get_square_index(board, row, col, dir, cross_idx);
    move_undo_save_square(undo, board, index);
    square_set_anchor(&board->squares[index], anchor);
  }
}

// Tracked version of board_set_left_extension_set_with_blank
static inline void board_set_left_extension_set_with_blank_tracked(
    Board *b, int row, int col, int dir, int csi, uint64_t left_extension_set,
    MoveUndo *undo) {
  move_undo_save_square_at(undo, b, row, col, dir, csi);
  const uint64_t left_extension_set_with_blank =
      left_extension_set + !!left_extension_set;
  square_set_left_extension_set(
      board_get_writable_square(b, row, col, dir, csi),
      left_extension_set_with_blank);
}

// Tracked version of board_set_right_extension_set_with_blank
static inline void board_set_right_extension_set_with_blank_tracked(
    Board *b, int row, int col, int dir, int csi, uint64_t right_extension_set,
    MoveUndo *undo) {
  move_undo_save_square_at(undo, b, row, col, dir, csi);
  const uint64_t right_extension_set_with_blank =
      right_extension_set + !!right_extension_set;
  square_set_right_extension_set(
      board_get_writable_square(b, row, col, dir, csi),
      right_extension_set_with_blank);
}

// Tracked version of board_update_anchors - must match original exactly
static inline void board_update_anchors_tracked(Board *board, int row, int col,
                                                int cross_indices,
                                                MoveUndo *undo) {
  bool horizontal_anchor = false;
  bool vertical_anchor = false;
  if (!board_get_is_brick(board, row, col)) {
    if (board_is_empty(board, row, col)) {
      // Both letter setters update these flags at placement time, even
      // when anchor and cross-set updates are deferred. A cross word for
      // an across play means there is a tile above or below, and vice versa.
      const bool has_vertical_neighbor =
          board_get_is_cross_word(board, row, col, BOARD_HORIZONTAL_DIRECTION);
      const bool has_horizontal_neighbor =
          board_get_is_cross_word(board, row, col, BOARD_VERTICAL_DIRECTION);
      assert(has_vertical_neighbor ==
             ((row > 0 && !board_is_empty(board, row - 1, col)) ||
              (row + 1 < BOARD_DIM && !board_is_empty(board, row + 1, col))));
      assert(has_horizontal_neighbor ==
             ((col > 0 && !board_is_empty(board, row, col - 1)) ||
              (col + 1 < BOARD_DIM && !board_is_empty(board, row, col + 1))));
      horizontal_anchor = has_vertical_neighbor && !has_horizontal_neighbor;
      vertical_anchor = has_horizontal_neighbor && !has_vertical_neighbor;
    } else {
      horizontal_anchor =
          col == BOARD_DIM - 1 || board_is_empty(board, row, col + 1);
      vertical_anchor =
          row == BOARD_DIM - 1 || board_is_empty(board, row + 1, col);
    }
  }
  // Save the original state and write each final anchor value once.
  board_set_anchor_tracked(board, row, col, BOARD_HORIZONTAL_DIRECTION,
                           horizontal_anchor, cross_indices, undo);
  board_set_anchor_tracked(board, row, col, BOARD_VERTICAL_DIRECTION,
                           vertical_anchor, cross_indices, undo);
}

#endif
