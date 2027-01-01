#include "gameplay.h"

#include "../def/board_defs.h"
#include "../def/cross_set_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bag.h"
#include "../ent/best_move_carry.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/if_only_event.h"
#include "../ent/if_only_move.h"
#include "../ent/if_only_notation.h"
#include "../ent/if_only_play.h"
#include "../ent/klv.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/move_undo.h"
#include "../ent/player.h"
#include "../ent/pool_shift.h"
#include "../ent/rack.h"
#include "../ent/validated_move.h"
#include "../str/rack_string.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "cgp.h"
#include "move_gen.h"
#include "rack_draw.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct PlayEventsData {
  Rack previously_played_letters_racks[2];
  Rack known_letters_from_phonies_racks[2];
  bool played_end_rack_penalty[2];
  bool played_time_penalty[2];
  bool played_end_rack_points;
  // What validation does with a play whose recorded score isn't the
  // board's (see gcg_scores_t).
  gcg_scores_t scores;
} PlayEventsData;

Equity get_leave_value_for_move(const KLV *klv, const Move *move, Rack *rack) {
  if_only_swap_on_rack(move_get_if_only(move), rack);
  for (int i = 0; i < move_get_tiles_length(move); i++) {
    if (move_get_tile(move, i) != PLAYED_THROUGH_MARKER) {
      move_take_tile_from_rack(move, i, rack);
    }
  }
  return klv_get_leave_value(klv, rack);
}

// The value to player_index of keeping leave from a rack of tiles_on_rack
// tiles: the leave's value and its pool shift (see pool_shift.h), as move
// generation values a play's leave. The shift is for the tiles the player
// sees as unseen before the play draws, and is 0 where move generation adds
// none.
Equity get_shifted_leave_value(const Game *game, int player_index,
                               const Rack *leave, int tiles_on_rack) {
  const Player *player = game_get_player(game, player_index);
  const KLV *klv = player_get_klv(player);
  return klv_get_leave_value(klv, leave) +
         pool_shift_get_leave_shift(
             player_get_pool_shift_table(player), klv,
             player_get_pool_shift_weight(player), game_get_ld(game),
             game_get_bag(game),
             player_get_rack(game_get_player(game, 1 - player_index)), leave,
             tiles_on_rack, game_get_real_bag_size(game));
}

// The value to the player of the tiles a play of theirs keeps, for a play
// not yet played (get_shifted_leave_value).
Equity get_leftover_value_for_move(const Game *game, int player_index,
                                   const Move *move) {
  const Player *player = game_get_player(game, player_index);
  const int tiles_on_rack = rack_get_total_letters(player_get_rack(player));
  Rack leave;
  rack_copy(&leave, player_get_rack(player));
  (void)get_leave_value_for_move(player_get_klv(player), move, &leave);
  return get_shifted_leave_value(game, player_index, &leave, tiles_on_rack);
}

// Assumes the move hasn't been played yet and is in the rack
void get_leave_for_move(const Move *move, const Game *game, Rack *leave) {
  rack_copy(leave, player_get_rack(game_get_player(
                       game, game_get_player_on_turn_index(game))));
  if_only_swap_on_rack(move_get_if_only(move), leave);
  int tiles_length = move_get_tiles_length(move);
  for (int idx = 0; idx < tiles_length; idx++) {
    if (move_get_tile(move, idx) == PLAYED_THROUGH_MARKER) {
      continue;
    }
    rack_take_letter(leave, move_get_rack_tile(move, idx));
  }
}

void play_move_on_board(const Move *move, const Game *game) {
  // PlaceMoveTiles
  Board *board = game_get_board(game);
  int row_start = move_get_row_start(move);
  int col_start = move_get_col_start(move);
  int move_dir = move_get_dir(move);

  bool board_was_transposed = false;
  if (!board_matches_dir(board, move_dir)) {
    board_transpose(board);
    board_was_transposed = true;
    row_start = move_get_col_start(move);
    col_start = move_get_row_start(move);
  }

  int tiles_length = move_get_tiles_length(move);

  for (int idx = 0; idx < tiles_length; idx++) {
    MachineLetter letter = move_get_tile(move, idx);
    if (letter == PLAYED_THROUGH_MARKER) {
      continue;
    }
    board_set_letter(board, row_start, col_start + idx, letter);
    letter = move_unflip_tile(move, idx, letter);
    if (get_is_blanked(letter)) {
      letter = BLANK_MACHINE_LETTER;
    }
    rack_take_letter(player_get_rack(game_get_player(
                         game, game_get_player_on_turn_index(game))),
                     letter);
  }
  if_only_place_flip(move_get_if_only(move), board, row_start, col_start);

  board_increment_tiles_played(board, move_get_tiles_played(move));

  for (int col = col_start; col < tiles_length + col_start; col++) {
    board_update_anchors(board, row_start, col);
    if (row_start > 0) {
      board_update_anchors(board, row_start - 1, col);
    }
    if (row_start < BOARD_DIM - 1) {
      board_update_anchors(board, row_start + 1, col);
    }
  }
  if (col_start - 1 >= 0) {
    board_update_anchors(board, row_start, col_start - 1);
  }
  if (tiles_length + col_start < BOARD_DIM) {
    board_update_anchors(board, row_start, tiles_length + col_start);
  }

  if (board_was_transposed) {
    board_transpose(board);
  }
}

void calc_for_across(const Move *move, const Game *game, int row_start,
                     int col_start, int csd) {
  for (int row = row_start; row < move_get_tiles_length(move) + row_start;
       row++) {
    if (move_get_tile(move, row - row_start) == PLAYED_THROUGH_MARKER) {
      continue;
    }

    const Board *board = game_get_board(game);
    const bool kwgs_are_shared =
        game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG);
    const int right_col =
        board_get_word_edge(board, row, col_start, WORD_DIRECTION_RIGHT);
    const int left_col =
        board_get_word_edge(board, row, col_start, WORD_DIRECTION_LEFT);
    game_gen_cross_set(game, row, right_col + 1, csd, 0);
    game_gen_cross_set(game, row, left_col - 1, csd, 0);
    game_gen_cross_set(game, row, col_start, csd, 0);
    if (!kwgs_are_shared) {
      game_gen_cross_set(game, row, right_col + 1, csd, 1);
      game_gen_cross_set(game, row, left_col - 1, csd, 1);
      game_gen_cross_set(game, row, col_start, csd, 1);
    }
  }
}

void calc_for_self(const Move *move, const Game *game, int row_start,
                   int col_start, int csd) {
  for (int col = col_start - 1; col <= col_start + move_get_tiles_length(move);
       col++) {
    game_gen_cross_set(game, row_start, col, csd, 0);
  }
  if (!game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG)) {
    for (int col = col_start - 1;
         col <= col_start + move_get_tiles_length(move); col++) {
      game_gen_cross_set(game, row_start, col, csd, 1);
    }
  }
}

// Update cross-sets for move region after unplay. Unlike calc_for_across,
// this doesn't use board_get_word_edge (which requires tiles to be on board).
// Instead, it directly iterates over the move's tile positions.
static void calc_for_across_after_unplay(const Move *move, const Game *game,
                                         int row_start, int col_start,
                                         int csd) {
  const Board *board = game_get_board(game);
  const bool kwgs_are_shared =
      game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG);

  for (int row = row_start; row < move_get_tiles_length(move) + row_start;
       row++) {
    if (move_get_tile(move, row - row_start) == PLAYED_THROUGH_MARKER) {
      continue;
    }

    // For each tile position, find the word edges by looking at adjacent tiles
    // that are still on the board (pre-existing tiles, not the ones we just
    // unplayed)
    int left_col = col_start - 1;
    while (left_col >= 0 && !board_is_empty_or_bricked(board, row, left_col)) {
      left_col--;
    }
    int right_col = col_start + 1;
    while (right_col < BOARD_DIM &&
           !board_is_empty_or_bricked(board, row, right_col)) {
      right_col++;
    }

    // Update cross-sets at left edge, right edge, and the move position itself
    game_gen_cross_set(game, row, left_col, csd, 0);
    game_gen_cross_set(game, row, right_col, csd, 0);
    game_gen_cross_set(game, row, col_start, csd, 0);
    if (!kwgs_are_shared) {
      game_gen_cross_set(game, row, left_col, csd, 1);
      game_gen_cross_set(game, row, right_col, csd, 1);
      game_gen_cross_set(game, row, col_start, csd, 1);
    }
  }
}

// Update cross-sets for squares affected by a move after unplaying it.
// This version doesn't rely on board_get_word_edge (which assumes tiles are on
// board).
void update_cross_sets_after_unplay(const Move *move, const Game *game) {
  Board *board = game_get_board(game);
  if (board_is_dir_vertical(move_get_dir(move))) {
    calc_for_across_after_unplay(move, game, move_get_row_start(move),
                                 move_get_col_start(move),
                                 BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
    calc_for_self(move, game, move_get_col_start(move),
                  move_get_row_start(move), BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
  } else {
    calc_for_self(move, game, move_get_row_start(move),
                  move_get_col_start(move), BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
    calc_for_across_after_unplay(move, game, move_get_col_start(move),
                                 move_get_row_start(move),
                                 BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
  }
}

// --- MoveUndo-based cross-set update functions ---
// These use the tiles_placed_mask instead of the Move's tiles array

// calc_for_across using MoveUndo (for forward update when tiles are on board)
static void calc_for_across_from_undo(const MoveUndo *move_undo,
                                      MoveUndo *save_undo, const Game *game,
                                      int row_start, int col_start, int csd) {
  const Board *board = game_get_board(game);
  const bool kwgs_are_shared =
      game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG);

  for (int i = 0; i < move_undo->move_tiles_length; i++) {
    // Check tiles_placed_mask: bit i is set if position i had an actual tile
    if ((move_undo->tiles_placed_mask & (UINT32_C(1) << i)) == 0) {
      continue; // This was a played-through position, skip it
    }

    int row = row_start + i;
    const int right_col =
        board_get_word_edge(board, row, col_start, WORD_DIRECTION_RIGHT);
    const int left_col =
        board_get_word_edge(board, row, col_start, WORD_DIRECTION_LEFT);
    game_gen_cross_set_tracked(game, row, right_col + 1, csd, 0, save_undo);
    game_gen_cross_set_tracked(game, row, left_col - 1, csd, 0, save_undo);
    if (!kwgs_are_shared) {
      game_gen_cross_set_tracked(game, row, right_col + 1, csd, 1, save_undo);
      game_gen_cross_set_tracked(game, row, left_col - 1, csd, 1, save_undo);
    }
  }
}

// calc_for_self using MoveUndo (doesn't need tiles info, just length)
static void calc_for_self_from_undo(const MoveUndo *move_undo,
                                    MoveUndo *save_undo, const Game *game,
                                    int row_start, int col_start, int csd) {
  // The move's interior is occupied. New tiles were initialized during
  // placement; played-through tiles already had zero cross sets/scores.
  const int end_col = col_start + move_undo->move_tiles_length;
  game_gen_cross_set_tracked(game, row_start, col_start - 1, csd, 0, save_undo);
  game_gen_cross_set_tracked(game, row_start, end_col, csd, 0, save_undo);
  if (!game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG)) {
    game_gen_cross_set_tracked(game, row_start, col_start - 1, csd, 1,
                               save_undo);
    game_gen_cross_set_tracked(game, row_start, end_col, csd, 1, save_undo);
  }
}

// Updates the anchors around the move recorded in move_undo, saving the
// squares written into save_undo. save_undo holds the number_of_row_anchors
// from before its own move, so unplaying that move restores the counts too.
static void update_anchors_into_undo(const MoveUndo *move_undo,
                                     MoveUndo *save_undo, Board *board,
                                     int cross_indices) {
  int row_start = move_undo->move_row_start;
  int col_start = move_undo->move_col_start;
  const int tiles_length = move_undo->move_tiles_length;
  if (tiles_length == 0) {
    return;
  }
  const bool board_was_transposed = board_is_dir_vertical(move_undo->move_dir);
  if (board_was_transposed) {
    board_transpose(board);
    row_start = move_undo->move_col_start;
    col_start = move_undo->move_row_start;
  }
  // In this orientation the move runs across. Only a newly placed tile
  // can change the anchors immediately above or below the word.
  const uint32_t placed = move_undo->tiles_placed_mask;
  const int end_col = col_start + tiles_length;
  for (int col = col_start; col < end_col; col++) {
    const uint32_t tile_bit = UINT32_C(1) << (col - col_start);
    if ((placed & tile_bit) == 0) {
      // This move can only remove an existing tile's across anchor by
      // filling the square to its right. A deferred move that fills the
      // square below handles the down anchor in its own update.
      if ((placed & (tile_bit << 1)) != 0) {
        board_set_anchor_tracked(board, row_start, col,
                                 BOARD_HORIZONTAL_DIRECTION, false,
                                 cross_indices, save_undo);
      }
      continue;
    }

    // Occupied squares anchor a run at its end. A later deferred move
    // may already have extended this word, so check beyond its last tile.
    const bool horizontal_anchor =
        col == end_col - 1 &&
        (end_col == BOARD_DIM || board_is_empty(board, row_start, end_col));
    const bool vertical_anchor =
        row_start == BOARD_DIM - 1 || board_is_empty(board, row_start + 1, col);
    board_set_anchor_tracked(board, row_start, col, BOARD_HORIZONTAL_DIRECTION,
                             horizontal_anchor, cross_indices, save_undo);
    board_set_anchor_tracked(board, row_start, col, BOARD_VERTICAL_DIRECTION,
                             vertical_anchor, cross_indices, save_undo);
    if (row_start > 0) {
      board_update_anchors_tracked(board, row_start - 1, col, cross_indices,
                                   save_undo);
    }
    if (row_start < BOARD_DIM - 1) {
      board_update_anchors_tracked(board, row_start + 1, col, cross_indices,
                                   save_undo);
    }
  }
  if (col_start > 0 && (placed & 1U) != 0) {
    board_update_anchors_tracked(board, row_start, col_start - 1, cross_indices,
                                 save_undo);
  }
  if (end_col < BOARD_DIM &&
      (placed & (UINT32_C(1) << (tiles_length - 1))) != 0) {
    board_update_anchors_tracked(board, row_start, end_col, cross_indices,
                                 save_undo);
  }
  if (board_was_transposed) {
    board_transpose(board);
  }
}

static void update_cross_sets_into_undo(const MoveUndo *move_undo,
                                        MoveUndo *save_undo, const Game *game) {
  Board *board = game_get_board(game);
  if (board_is_dir_vertical(move_undo->move_dir)) {
    calc_for_across_from_undo(
        move_undo, save_undo, game, move_undo->move_row_start,
        move_undo->move_col_start, BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
    calc_for_self_from_undo(
        move_undo, save_undo, game, move_undo->move_col_start,
        move_undo->move_row_start, BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
  } else {
    calc_for_self_from_undo(
        move_undo, save_undo, game, move_undo->move_row_start,
        move_undo->move_col_start, BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
    calc_for_across_from_undo(
        move_undo, save_undo, game, move_undo->move_col_start,
        move_undo->move_row_start, BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
  }
}

// Update cross-sets for move region using MoveUndo (forward update).
// Every square written is first saved into the undo, so unplaying the move
// restores the cross-sets without recomputation.
void update_cross_set_for_move_from_undo(MoveUndo *undo, const Game *game) {
  update_cross_sets_into_undo(undo, undo, game);
}

void update_deferred_move_into_undo(const MoveUndo *move_undo,
                                    MoveUndo *save_undo, const Game *game) {
  update_anchors_into_undo(
      move_undo, save_undo, game_get_board(game),
      game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG) ? 1 : 2);
  update_cross_sets_into_undo(move_undo, save_undo, game);
}

void update_cross_set_for_move(const Move *move, const Game *game) {
  Board *board = game_get_board(game);
  if (board_is_dir_vertical(move_get_dir(move))) {
    calc_for_across(move, game, move_get_row_start(move),
                    move_get_col_start(move), BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
    calc_for_self(move, game, move_get_col_start(move),
                  move_get_row_start(move), BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
  } else {
    calc_for_self(move, game, move_get_row_start(move),
                  move_get_col_start(move), BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
    calc_for_across(move, game, move_get_col_start(move),
                    move_get_row_start(move), BOARD_VERTICAL_DIRECTION);
    board_transpose(board);
  }
}

// Draws the required number of tiles to fill the rack to RACK_SIZE.
void draw_to_full_rack(const Game *game, const int player_index) {
  Bag *bag = game_get_bag(game);
  Rack *player_rack = player_get_rack(game_get_player(game, player_index));
  const int player_draw_index = game_get_player_draw_index(game, player_index);
  int num_to_draw = RACK_SIZE - rack_get_total_letters(player_rack);
  while (num_to_draw > 0 && !bag_is_empty(bag)) {
    rack_add_letter(player_rack,
                    bag_draw_random_letter(bag, player_draw_index));
    num_to_draw--;
  }
}

// Draws whatever the tiles in rack_to_draw from the bag to rack_to_update.
// If there are not enough tiles in the bag, it continues to draw normally
// and just returns whatever tiles were available.
void draw_leave_from_bag(Bag *bag, int player_draw_index, Rack *rack_to_update,
                         const Rack *rack_to_draw) {
  const uint16_t dist_size = rack_get_dist_size(rack_to_draw);
  for (int i = 0; i < dist_size; i++) {
    const uint16_t rack_number_of_letter = rack_get_letter(rack_to_draw, i);
    for (uint16_t j = 0; j < rack_number_of_letter; j++) {
      if (!bag_draw_letter(bag, i, player_draw_index)) {
        continue;
      }
      rack_add_letter(rack_to_update, i);
    }
  }
}

int bag_letters_after_play(const Bag *bag, const Move *play) {
  const int bag_letters = bag_get_letters(bag);
  if (move_get_type(play) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return bag_letters;
  }
  const int tiles_played = move_get_tiles_played(play);
  return tiles_played < bag_letters ? bag_letters - tiles_played : 0;
}

void return_rack_to_bag(const Game *game, const int player_index) {
  Bag *bag = game_get_bag(game);
  Rack *player_rack = player_get_rack(game_get_player(game, player_index));
  int player_draw_index = game_get_player_draw_index(game, player_index);
  const uint16_t dist_size = rack_get_dist_size(player_rack);
  for (int i = 0; i < dist_size; i++) {
    const uint16_t rack_number_of_letter = rack_get_letter(player_rack, i);
    for (uint16_t j = 0; j < rack_number_of_letter; j++) {
      bag_add_letter(bag, i, player_draw_index);
    }
  }
  rack_reset(player_rack);
}

void set_random_rack(const Game *game, const int player_index,
                     const Rack *known_rack) {
  return_rack_to_bag(game, player_index);
  if (known_rack) {
    if (!draw_rack_from_bag(game, player_index, known_rack)) {
      const LetterDistribution *ld = game_get_ld(game);
      StringBuilder *sb = string_builder_create();
      string_builder_add_string(sb, "unexpectedly failed to draw rack '");
      string_builder_add_rack(sb, known_rack, ld, false);
      string_builder_add_string(sb, "' from the bag");
      char *err_msg = string_builder_dump_and_destroy(sb, NULL);
      log_fatal("%s", err_msg);
      // Unreachable, but will silence static analyzer warnings
      free(err_msg);
    }
  }
  draw_to_full_rack(game, player_index);
}

void set_random_rack_after_exchange(const Game *game, const int player_index,
                                    const Rack *known_rack,
                                    const Rack *exchanged) {
  return_rack_to_bag(game, player_index);
  Bag *bag = game_get_bag(game);
  const int player_draw_index = game_get_player_draw_index(game, player_index);
  const uint16_t dist_size = rack_get_dist_size(exchanged);
  for (int ml = 0; ml < dist_size; ml++) {
    const uint16_t number_of_letter = rack_get_letter(exchanged, ml);
    for (uint16_t tile_idx = 0; tile_idx < number_of_letter; tile_idx++) {
      if (!bag_draw_letter(bag, ml, player_draw_index)) {
        const LetterDistribution *ld = game_get_ld(game);
        StringBuilder *sb = string_builder_create();
        string_builder_add_string(
            sb, "unexpectedly failed to draw exchanged tiles '");
        string_builder_add_rack(sb, exchanged, ld, false);
        string_builder_add_string(sb, "' from the bag");
        char *err_msg = string_builder_dump_and_destroy(sb, NULL);
        log_fatal("%s", err_msg);
        // Unreachable, but will silence static analyzer warnings
        free(err_msg);
      }
    }
  }
  set_random_rack(game, player_index, known_rack);
  for (int ml = 0; ml < dist_size; ml++) {
    const uint16_t number_of_letter = rack_get_letter(exchanged, ml);
    for (uint16_t tile_idx = 0; tile_idx < number_of_letter; tile_idx++) {
      bag_add_letter(bag, ml, player_draw_index);
    }
  }
}

void execute_exchange_move(const Move *move, const Game *game, Rack *leave) {
  int player_on_turn_index = game_get_player_on_turn_index(game);
  Rack *player_on_turn_rack =
      player_get_rack(game_get_player(game, player_on_turn_index));
  Bag *bag = game_get_bag(game);

  const int num_tiles_exchanged = move_get_tiles_played(move);

  for (int i = 0; i < num_tiles_exchanged; i++) {
    rack_take_letter(player_on_turn_rack, move_get_tile(move, i));
  }

  if (leave) {
    rack_copy(leave, player_on_turn_rack);
  }

  draw_to_full_rack(game, player_on_turn_index);
  assert(rack_get_total_letters(player_on_turn_rack) == RACK_SIZE);
  int player_draw_index = game_get_player_on_turn_draw_index(game);
  for (int i = 0; i < num_tiles_exchanged; i++) {
    bag_add_letter(bag, move_get_tile(move, i), player_draw_index);
  }
}

Equity calculate_end_rack_points(const Rack *rack,
                                 const LetterDistribution *ld) {
  // Note: updating this function will require updates to the endgame adjustment
  // functions in static_eval.h
  return 2 * rack_get_score(ld, rack);
}

Equity calculate_end_rack_penalty(const Rack *rack,
                                  const LetterDistribution *ld) {
  // Note: updating this function will require updates to the endgame adjustment
  // functions in static_eval.h
  return -rack_get_score(ld, rack);
}

void standard_end_of_game_calculations(Game *game) {
  int player_on_turn_index = game_get_player_on_turn_index(game);

  Player *player_on_turn = game_get_player(game, player_on_turn_index);
  const Player *opponent = game_get_player(game, 1 - player_on_turn_index);
  const LetterDistribution *ld = game_get_ld(game);

  player_add_to_score(player_on_turn,
                      calculate_end_rack_points(player_get_rack(opponent), ld));
  game_set_game_end_reason(game, GAME_END_REASON_STANDARD);
}

void draw_starting_racks(const Game *game) {
  draw_to_full_rack(game, 0);
  draw_to_full_rack(game, 1);
}

// Does not record a fake blank, so a game that has any is played otherwise: its
// rollouts copy the board (see game_backup) and the solvers refuse it.
static void play_move_on_board_tracked(const Move *move, const Game *game,
                                       MoveUndo *undo) {
  assert(!game_is_if_only(game));
  Board *board = game_get_board(game);
  int row_start = move_get_row_start(move);
  int col_start = move_get_col_start(move);
  int move_dir = move_get_dir(move);

  bool board_was_transposed = false;
  if (!board_matches_dir(board, move_dir)) {
    board_transpose(board);
    board_was_transposed = true;
    row_start = move_get_col_start(move);
    col_start = move_get_row_start(move);
  }

  int tiles_length = move_get_tiles_length(move);
  // Shared lexicon mode leaves the inactive cross index alone, as the
  // incremental updates do (see board_set_letter_tracked).
  const int cross_indices =
      game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG) ? 1 : 2;

  uint32_t tiles_placed_mask = 0;
  for (int idx = 0; idx < tiles_length; idx++) {
    const MachineLetter letter = move_get_tile(move, idx);
    if (letter == PLAYED_THROUGH_MARKER) {
      continue;
    }
    tiles_placed_mask |= UINT32_C(1) << idx;
    const MachineLetter rack_tile = move_get_rack_tile(move, idx);
    board_set_letter_tracked(board, row_start, col_start + idx, letter,
                             cross_indices, undo);
    rack_take_letter(player_get_rack(game_get_player(
                         game, game_get_player_on_turn_index(game))),
                     rack_tile);
  }

  undo->tiles_placed_mask = tiles_placed_mask;
  // Update tiles_played (old value already saved by play_move_incremental)
  board_increment_tiles_played(board, move_get_tiles_played(move));

  if (board_was_transposed) {
    board_transpose(board);
  }
}

// Plays move's tiles onto the board as play_move_on_board does, saving every
// square written into undo first. A sim rollout records all of its moves in one
// undo (see game_enable_rollout_board_undo), so the record keeps each square's
// value from before the rollout. With update_board_sets, the anchors and
// cross-sets around the move are brought up to date as well, the same way.
static void record_move_on_board(const Move *move, const Game *game,
                                 MoveUndo *undo, bool update_board_sets) {
  undo->move_row_start = (uint8_t)move_get_row_start(move);
  undo->move_col_start = (uint8_t)move_get_col_start(move);
  undo->move_tiles_length = (uint8_t)move_get_tiles_length(move);
  undo->move_dir = (uint8_t)move_get_dir(move);
  play_move_on_board_tracked(move, game, undo);
  if (update_board_sets) {
    update_deferred_move_into_undo(undo, undo, game);
  }
}

// Assumes the move has been validated
// If the input leave rack is not null, it will record the leave of
// the play in the leave rack.
static void play_move_internal(const Move *move, Game *game, Rack *leave,
                               bool update_cross_sets) {
  game_backup(game);
  const LetterDistribution *ld = game_get_ld(game);
  int player_on_turn_index = game_get_player_on_turn_index(game);
  Player *player_on_turn = game_get_player(game, player_on_turn_index);
  const Rack *player_on_turn_rack = player_get_rack(player_on_turn);
  if_only_play_swap(move_get_if_only(move), game, player_on_turn_index,
                    update_cross_sets);
  if_only_play_on_known_rack(move, game, player_on_turn_index);
  if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    // Cross-sets are scratch state used only by subsequent move generation.
    // Callers that play a terminal move whose board state is immediately
    // discarded (e.g. the final ply of a sim rollout) can skip this work, and
    // when the board's changes are recorded, the anchors' too.
    MoveUndo *board_undo = game_get_open_rollout_board_undo(game);
    if (board_undo != NULL) {
      record_move_on_board(move, game, board_undo, update_cross_sets);
    } else {
      play_move_on_board(move, game);
      if (update_cross_sets) {
        update_cross_set_for_move(move, game);
      }
    }
    if (leave) {
      rack_copy(leave, player_on_turn_rack);
    }
    game_set_consecutive_scoreless_turns(game, 0);

    player_add_to_score(player_on_turn, move_get_score(move));
    draw_to_full_rack(game, player_on_turn_index);
    if (rack_is_empty(player_on_turn_rack)) {
      standard_end_of_game_calculations(game);
    }
  } else if (move_get_type(move) == GAME_EVENT_PASS) {
    if (leave) {
      rack_copy(leave, player_on_turn_rack);
    }
    game_increment_consecutive_scoreless_turns(game);
  } else if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    execute_exchange_move(move, game, leave);
    game_increment_consecutive_scoreless_turns(game);
  }
  if (game_reached_max_scoreless_turns(game)) {
    Player *player0 = game_get_player(game, 0);
    Player *player1 = game_get_player(game, 1);
    player_add_to_score(
        player0, calculate_end_rack_penalty(player_get_rack(player0), ld));
    player_add_to_score(
        player1, calculate_end_rack_penalty(player_get_rack(player1), ld));
    game_set_game_end_reason(game, GAME_END_REASON_CONSECUTIVE_ZEROS);
  }
  game_start_next_player_turn(game);
}

void play_move(const Move *move, Game *game, Rack *leave) {
  play_move_internal(move, game, leave, true);
}

// Like play_move, but skips updating the board's cross-sets. Only safe when the
// resulting position is not used for move generation before being unplayed
// (which restores the cross-sets via the game backup).
void play_move_no_cross_set_update(const Move *move, Game *game, Rack *leave) {
  play_move_internal(move, game, leave, false);
}

void play_move_without_drawing_tiles(const Move *move, Game *game) {
  game_backup(game);
  int player_on_turn_index = game_get_player_on_turn_index(game);
  Player *player_on_turn = game_get_player(game, player_on_turn_index);
  const Rack *player_on_turn_rack = player_get_rack(player_on_turn);
  if_only_play_swap(move_get_if_only(move), game, player_on_turn_index,
                    /*update_cross_sets=*/true);
  if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    play_move_on_board(move, game);
    update_cross_set_for_move(move, game);
    game_set_consecutive_scoreless_turns(game, 0);
    player_add_to_score(player_on_turn, move_get_score(move));
    if (rack_is_empty(player_on_turn_rack) &&
        bag_get_letters(game_get_bag(game)) <= (RACK_SIZE)) {
      game_set_game_end_reason(game, GAME_END_REASON_STANDARD);
    }
  } else if (move_get_type(move) == GAME_EVENT_PASS) {
    game_increment_consecutive_scoreless_turns(game);
  } else if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    // An exchange that a game record gives by its count alone throws in
    // tiles that aren't known, which the rack doesn't hold.
    if (!move_is_unknown_exchange(move)) {
      execute_exchange_move(move, game, NULL);
    }
    game_increment_consecutive_scoreless_turns(game);
  }
  if (game_reached_max_scoreless_turns(game)) {
    game_set_game_end_reason(game, GAME_END_REASON_CONSECUTIVE_ZEROS);
  }
  game_start_next_player_turn(game);
}

void return_phony_letters(Game *game) {
  game_unplay_last_move(game);
  game_start_next_player_turn(game);
  game_increment_consecutive_scoreless_turns(game);
  if (game_reached_max_scoreless_turns(game)) {
    game_set_game_end_reason(game, GAME_END_REASON_CONSECUTIVE_ZEROS);
  }
}

void play_move_incremental_deferred(const Move *move, Game *game,
                                    MoveUndo *undo) {
  move_undo_reset(undo);

  // Save game state
  undo->player_on_turn_index = game_get_player_on_turn_index(game);
  undo->old_consecutive_scoreless_turns =
      game_get_consecutive_scoreless_turns(game);
  undo->old_game_end_reason = game_get_game_end_reason(game);

  Player *player_on_turn = game_get_player(game, undo->player_on_turn_index);
  const Rack *player_on_turn_rack = player_get_rack(player_on_turn);

  // Save rack and both players' scores
  rack_copy(&undo->old_rack, player_on_turn_rack);
  undo->old_scores[0] = player_get_score(game_get_player(game, 0));
  undo->old_scores[1] = player_get_score(game_get_player(game, 1));

  // Save board state
  Board *board = game_get_board(game);
  undo->old_tiles_played = board_get_tiles_played(board);
  undo->old_cross_sets_valid = board_get_cross_sets_valid(board);
  memcpy(undo->old_number_of_row_anchors, board->number_of_row_anchors,
         sizeof(undo->old_number_of_row_anchors));

  if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    record_move_on_board(move, game, undo, false);
    board_set_cross_sets_valid(board, false);
    game_set_consecutive_scoreless_turns(game, 0);

    player_add_to_score(player_on_turn, move_get_score(move));

    // Note: No tile drawing needed - incremental play/unplay is only used
    // during endgame when the bag is empty.

    if (rack_is_empty(player_on_turn_rack)) {
      const LetterDistribution *ld = game_get_ld(game);
      const Player *opponent =
          game_get_player(game, 1 - undo->player_on_turn_index);
      // Standard end game: player who went out gets 2x opponent's rack value
      Equity end_rack_points =
          calculate_end_rack_points(player_get_rack(opponent), ld);
      player_add_to_score(player_on_turn, end_rack_points);
      game_set_game_end_reason(game, GAME_END_REASON_STANDARD);
    }
  } else if (move_get_type(move) == GAME_EVENT_PASS) {
    game_increment_consecutive_scoreless_turns(game);
  }
  // Note: EXCHANGE is not typically used in endgame

  if (game_reached_max_scoreless_turns(game)) {
    const LetterDistribution *ld = game_get_ld(game);
    Player *player0 = game_get_player(game, 0);
    Player *player1 = game_get_player(game, 1);
    player_add_to_score(
        player0, calculate_end_rack_penalty(player_get_rack(player0), ld));
    player_add_to_score(
        player1, calculate_end_rack_penalty(player_get_rack(player1), ld));
    game_set_game_end_reason(game, GAME_END_REASON_CONSECUTIVE_ZEROS);
  }
  game_start_next_player_turn(game);
}

void play_move_incremental(const Move *move, Game *game, MoveUndo *undo) {
  play_move_incremental_deferred(move, game, undo);
  // Update the anchors and cross-sets now, tracked into this move's undo so
  // unplay restores them exactly. Deferring the update is only safe when
  // every deferred move still on the board is brought up to date before
  // anything reads the board. An earlier deferral updated only the most
  // recent move, which left older moves' neighbor squares with stale,
  // empty-isolated TRIVIAL cross-sets and let move generation place tiles
  // forming invalid words. The endgame defers safely (see
  // update_deferred_moves in endgame.c).
  if (undo->move_tiles_length > 0) {
    update_deferred_move_into_undo(undo, undo, game);
    board_set_cross_sets_valid(game_get_board(game), true);
  }
}

void unplay_move_incremental(Game *game, const MoveUndo *undo) {
  // Restore player turn
  game_set_player_on_turn_index(game, undo->player_on_turn_index);

  // Restore game state
  game_set_consecutive_scoreless_turns(game,
                                       undo->old_consecutive_scoreless_turns);
  game_set_game_end_reason(game, undo->old_game_end_reason);

  // Restore player rack and both players' scores
  // cppcheck-suppress constVariablePointer ; rack is modified via
  // player_get_rack
  Player *player_on_turn = game_get_player(game, undo->player_on_turn_index);
  rack_copy(player_get_rack(player_on_turn), &undo->old_rack);
  player_set_score(game_get_player(game, 0), undo->old_scores[0]);
  player_set_score(game_get_player(game, 1), undo->old_scores[1]);

  // Note: No bag state restoration needed - incremental play/unplay is only
  // used during endgame when the bag is empty.

  // Restore board
  Board *board = game_get_board(game);
  move_undo_restore_squares(undo, board);
  board_set_tiles_played(board, undo->old_tiles_played);
  board_set_cross_sets_valid(board, undo->old_cross_sets_valid);
  memcpy(board->number_of_row_anchors, undo->old_number_of_row_anchors,
         sizeof(board->number_of_row_anchors));
}

// Optimized play for endgame outplays (player plays all tiles).
// Skips board update and cross-set generation since game ends immediately.
// Only updates scores and game state - much faster for endgame search.
void play_move_endgame_outplay(const Move *move, Game *game, MoveUndo *undo) {
  move_undo_reset(undo);

  // Save game state for undo
  undo->player_on_turn_index = game_get_player_on_turn_index(game);
  undo->old_consecutive_scoreless_turns =
      game_get_consecutive_scoreless_turns(game);
  undo->old_game_end_reason = game_get_game_end_reason(game);

  Player *player_on_turn = game_get_player(game, undo->player_on_turn_index);
  const Player *opponent =
      game_get_player(game, 1 - undo->player_on_turn_index);
  const LetterDistribution *ld = game_get_ld(game);

  // Save rack (even though we don't modify it, unplay expects it)
  rack_copy(&undo->old_rack, player_get_rack(player_on_turn));

  // Save scores for undo
  undo->old_scores[0] = player_get_score(game_get_player(game, 0));
  undo->old_scores[1] = player_get_score(game_get_player(game, 1));

  // Save board state (even though we don't modify it, unplay expects it)
  const Board *board = game_get_board(game);
  undo->old_tiles_played = board_get_tiles_played(board);
  undo->old_cross_sets_valid = board_get_cross_sets_valid(board);
  memcpy(undo->old_number_of_row_anchors, board->number_of_row_anchors,
         sizeof(undo->old_number_of_row_anchors));

  // Add move score to player
  player_add_to_score(player_on_turn, move_get_score(move));

  // Add end rack bonus (2x opponent's rack value)
  player_add_to_score(player_on_turn,
                      calculate_end_rack_points(player_get_rack(opponent), ld));

  // Mark game as ended
  game_set_game_end_reason(game, GAME_END_REASON_STANDARD);

  // Switch turns for negamax sign flip
  game_start_next_player_turn(game);
}

void generate_moves_for_game_override_record_type(
    const MoveGenArgs *args, move_record_t move_record_type) {
  const Player *player_on_turn =
      game_get_player(args->game, game_get_player_on_turn_index(args->game));

  const MoveGenArgs args_with_overwritten_record_and_sort = {
      .game = args->game,
      .move_list = args->move_list,
      .move_record_type = move_record_type,
      .move_sort_type = player_get_move_sort_type(player_on_turn),
      .override_kwg = NULL,

      .eq_margin_movegen = args->eq_margin_movegen,
      .target_equity = EQUITY_MAX_VALUE,
      .disable_pat = args->disable_pat,
      .pat_disabled_classes_mask = args->pat_disabled_classes_mask,
  };

  generate_moves(&args_with_overwritten_record_and_sort);
}

// Overwrites the passed in values for the following MoveGenArgs fields:
// - move_record_type (with the player on turn's record type)
// - move_sort_type (with the player on turn's sort type)
// - override_kwg (with NULL)
void generate_moves_for_game(const MoveGenArgs *args) {
  generate_moves_for_game_override_record_type(
      args, player_get_move_record_type(game_get_player(
                args->game, game_get_player_on_turn_index(args->game))));
}

const Move *get_top_equity_move_with_carry(Game *game, MoveList *move_list,
                                           BestMoveCarry *best_move_carry) {
  const MoveGenArgs args = {.game = game,
                            .move_list = move_list,
                            .move_record_type = MOVE_RECORD_BEST,
                            .move_sort_type = MOVE_SORT_EQUITY,
                            .override_kwg = NULL,
                            .eq_margin_movegen = 0,
                            .target_equity = EQUITY_MAX_VALUE,
                            .best_move_carry = best_move_carry};
  generate_moves(&args);
  return move_list_get_move(move_list, 0);
}

const Move *get_top_equity_move(Game *game, MoveList *move_list) {
  return get_top_equity_move_with_carry(game, move_list, NULL);
}

// Like get_top_equity_move, but sorts by the move_sort_type configured for
// the player on turn instead of always using MOVE_SORT_EQUITY. This is what
// static (non-simming) play should use so that per-player sort type settings
// (e.g. the "s1"/"s2" args) actually affect play.
//
// record_all keeps every ranked move in move_list (up to its capacity)
// instead of just the one that gets played, matching how a simming player's
// SimResults already keeps its whole ranked list. It is off unless something
// -- currently, position capture -- actually wants the rest of the list.
//
// Recording every move leaves the list a min-heap, whose first element is the
// *worst* move, so it is sorted best-first before the top move is read: both
// the move to play and the list the positions recorder reports then come out
// ranked. Without it, capturing positions made a static player pass on every
// turn it could and reported its lowest-ranked plays as its analysis.
const Move *get_top_move_for_player_on_turn(Game *game, MoveList *move_list,
                                            bool record_all) {
  const MoveGenArgs args = {.game = game,
                            .move_list = move_list,
                            .eq_margin_movegen = 0,
                            .target_equity = EQUITY_MAX_VALUE};
  generate_moves_for_game_override_record_type(
      &args, record_all ? MOVE_RECORD_ALL : MOVE_RECORD_BEST);
  if (record_all) {
    move_list_sort_moves(move_list);
  }
  return move_list_get_move(move_list, 0);
}

Move *get_top_equity_move_for_inferences(Game *game, MoveList *move_list,
                                         Equity target_equity,
                                         Equity anchor_equity_cutoff) {
  const MoveGenArgs args = {.game = game,
                            .move_list = move_list,
                            .move_record_type = MOVE_RECORD_BEST,
                            .move_sort_type = MOVE_SORT_EQUITY,
                            .override_kwg = NULL,
                            .eq_margin_movegen = 0,
                            .target_equity = target_equity,
                            .anchor_equity_cutoff = anchor_equity_cutoff,
                            .has_anchor_equity_cutoff = true,
                            // Inference thresholds are built from score plus
                            // leave; the PAT term would misalign
                            // recorded equities with them.
                            .disable_pat = true};
  generate_moves(&args);
  return move_list_get_move(move_list, 0);
}

void validate_challenge_bonus_order(const GameEvent *game_event,
                                    const GameEvent *previous_game_event,
                                    ErrorStack *error_stack) {
  const int game_event_player_index = game_event_get_player_index(game_event);
  if (game_event_get_type(previous_game_event) !=
      GAME_EVENT_TILE_PLACEMENT_MOVE) {
    error_stack_push(
        error_stack, ERROR_STATUS_GCG_PARSE_CHALLENGE_BONUS_WITHOUT_PLAY,
        string_duplicate("encountered a challenge bonus without a play"));
    return;
  }
  if (game_event_get_player_index(previous_game_event) !=
      game_event_player_index) {
    error_stack_push(
        error_stack,
        ERROR_STATUS_GCG_PARSE_INVALID_CHALLENGE_BONUS_PLAYER_INDEX,
        string_duplicate("encountered a challenge bonus for the wrong player"));
    return;
  }
}

void validate_phony_tiles_returned_order(const GameEvent *game_event,
                                         const GameEvent *previous_game_event,
                                         ErrorStack *error_stack) {
  const int game_event_player_index = game_event_get_player_index(game_event);
  if (game_event_get_type(previous_game_event) !=
      GAME_EVENT_TILE_PLACEMENT_MOVE) {
    error_stack_push(
        error_stack, ERROR_STATUS_GCG_PARSE_PHONY_TILES_RETURNED_WITHOUT_PLAY,
        string_duplicate("encountered a phony letters return event without "
                         "a previous tile placement move"));
    return;
  }
  if (game_event_get_player_index(previous_game_event) !=
      game_event_player_index) {
    error_stack_push(
        error_stack, ERROR_STATUS_GCG_PARSE_INVALID_PHONY_TILES_PLAYER_INDEX,
        string_duplicate(
            "encountered a phony letters return event for the wrong player"));
    return;
  }
  if (!racks_are_equal(game_event_get_const_rack(game_event),
                       game_event_get_const_rack(previous_game_event))) {
    error_stack_push(
        error_stack, ERROR_STATUS_GCG_PARSE_PHONY_TILES_RETURNED_MISMATCH,
        string_duplicate(
            "phony letters played do not match the phony letters returned"));
    return;
  }
}

void validate_challenge_bonus_and_phony_tiles_returned_order(
    const GameEvent *game_event, const GameEvent *previous_game_event,
    ErrorStack *error_stack) {
  switch (game_event_get_type(game_event)) {
  case GAME_EVENT_CHALLENGE_BONUS:
    validate_challenge_bonus_order(game_event, previous_game_event,
                                   error_stack);
    break;
  case GAME_EVENT_PHONY_TILES_RETURNED:
    validate_phony_tiles_returned_order(game_event, previous_game_event,
                                        error_stack);
    break;
  default:
    return;
  }
}

void validate_time_penalty_order(const GameEvent *game_event,
                                 const GameEvent *previous_game_event,
                                 const GameEvent *next_game_event,
                                 ErrorStack *error_stack) {

  if (game_event_get_type(game_event) != GAME_EVENT_TIME_PENALTY) {
    return;
  }

  if (!previous_game_event) {
    error_stack_push(
        error_stack, ERROR_STATUS_GCG_PARSE_PREMATURE_TIME_PENALTY,
        string_duplicate(
            "encountered a time penalty event before the end rack event(s)"));
    return;
  }

  const game_event_t prev_ge_type = game_event_get_type(previous_game_event);
  if (prev_ge_type != GAME_EVENT_END_RACK_POINTS &&
      prev_ge_type != GAME_EVENT_END_RACK_PENALTY &&
      prev_ge_type != GAME_EVENT_TIME_PENALTY) {
    error_stack_push(
        error_stack, ERROR_STATUS_GCG_PARSE_PREMATURE_TIME_PENALTY,
        string_duplicate(
            "encountered a time penalty event before the end rack event(s)"));
    return;
  }

  if (!next_game_event) {
    return;
  }

  const game_event_t next_ge_type = game_event_get_type(next_game_event);
  if (next_ge_type != GAME_EVENT_TIME_PENALTY) {
    error_stack_push(
        error_stack, ERROR_STATUS_GCG_PARSE_PREMATURE_TIME_PENALTY,
        string_duplicate(
            "encountered a time penalty event before the end rack event(s)"));
    return;
  }
}

// Validates that the game event player indexes are
// aligned with the game and enforces game event sequence
// logic
void validate_game_event_order_and_index(const GameEvent *game_event,
                                         const GameEvent *previous_game_event,
                                         const GameEvent *next_game_event,
                                         int game_player_on_turn_index,
                                         bool game_is_over,
                                         ErrorStack *error_stack) {
  const game_event_t game_event_type = game_event_get_type(game_event);
  const int game_event_player_index = game_event_get_player_index(game_event);
  switch (game_event_type) {
  case GAME_EVENT_TILE_PLACEMENT_MOVE:
  case GAME_EVENT_EXCHANGE:
  case GAME_EVENT_PASS:
    // If this is an actual turn as opposed to a time or points penalty,
    // the Game object player on turn and the GCG player on turn should
    // match, since the play_move function would have updated the
    // player on turn index.
    if (game_player_on_turn_index != game_event_player_index) {
      error_stack_push(
          error_stack, ERROR_STATUS_GCG_PARSE_GAME_EVENT_OFF_TURN,
          get_formatted_string("encountered an off turn move: %s",
                               game_event_get_cgp_move_string(game_event)));
      return;
    }
    if (game_is_over) {
      error_stack_push(
          error_stack, ERROR_STATUS_GCG_PARSE_MOVE_EVENT_AFTER_GAME_END,
          get_formatted_string("encountered a move after the game ended: %s",
                               game_event_get_cgp_move_string(game_event)));
      return;
    }
    break;
  case GAME_EVENT_CHALLENGE_BONUS:
    validate_challenge_bonus_order(game_event, previous_game_event,
                                   error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    break;
  case GAME_EVENT_PHONY_TILES_RETURNED:
    validate_phony_tiles_returned_order(game_event, previous_game_event,
                                        error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    break;
  case GAME_EVENT_END_RACK_POINTS:
  case GAME_EVENT_END_RACK_PENALTY:
  case GAME_EVENT_TIME_PENALTY:
    if (!game_is_over) {
      char *err_str;
      if (game_event_type == GAME_EVENT_END_RACK_PENALTY) {
        err_str = string_duplicate(
            "encountered an end rack penalty event before the game "
            "ended");
      } else if (game_event_type == GAME_EVENT_END_RACK_POINTS) {
        err_str = string_duplicate(
            "encountered an end rack points event before the game "
            "ended");
      } else {
        err_str = string_duplicate(
            "encountered an end time penalty event before the game "
            "ended");
      }
      error_stack_push(error_stack,
                       ERROR_STATUS_GCG_PARSE_END_GAME_EVENT_BEFORE_GAME_END,
                       err_str);
      return;
    } else {
      validate_time_penalty_order(game_event, previous_game_event,
                                  next_game_event, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
      break;
    }
    break;
  case GAME_EVENT_UNKNOWN:
    log_fatal("encountered unknown game event in order and index validation");
    break;
  }
}

void copy_bag_to_rack(const Bag *bag, const Rack *rack_to_sub, Rack *rack) {
  int remaining_letters[MAX_ALPHABET_SIZE];
  memset(remaining_letters, 0, sizeof(remaining_letters));
  bag_increment_unseen_count(bag, remaining_letters);
  const int ld_size = rack_get_dist_size(rack);
  rack_set_dist_size_and_reset(rack, ld_size);
  for (int ml = 0; ml < ld_size; ml++) {
    int letters_to_sub = 0;
    if (rack_to_sub) {
      letters_to_sub = rack_get_letter(rack_to_sub, ml);
    }
    rack_add_letters(rack, ml, remaining_letters[ml] - letters_to_sub);
  }
}

// Assumes both player racks have been returned to the bag
// drawn_rack is the rack the event's player drew for the event, and
// unknown_tiles_left the number of its tiles the record doesn't know that the
// player still held after it.
void set_after_game_event_racks(const GameHistory *game_history,
                                const Game *game, int game_event_index,
                                PlayEventsData *play_events_data,
                                const bool all_letters_on_rack_played,
                                const Rack *drawn_rack, int unknown_tiles_left,
                                ErrorStack *error_stack) {
  GameEvent *current_game_event =
      game_history_get_event(game_history, game_event_index);
  Rack *after_event_player_on_turn_rack =
      game_event_get_after_event_player_on_turn_rack(current_game_event);
  Rack *after_event_player_off_turn_rack =
      game_event_get_after_event_player_off_turn_rack(current_game_event);
  const int ld_size = ld_get_size(game_get_ld(game));
  rack_set_dist_size_and_reset(after_event_player_on_turn_rack, ld_size);
  rack_set_dist_size_and_reset(after_event_player_off_turn_rack, ld_size);

  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const int number_of_game_events = game_history_get_num_events(game_history);
  bool player_on_turn_rack_set = false;
  // The tiles of the on-turn player's next rack that the record doesn't know.
  int player_on_turn_unknown_tiles = 0;
  const Bag *bag = game_get_bag(game);
  const int num_letters_in_bag = bag_get_letters(bag);
  if (all_letters_on_rack_played && num_letters_in_bag <= (RACK_SIZE)) {
    // If the bag has <= RACK_SIZE, then the last play must've been an outplay
    // and the opp must have all of the remaining letters.
    copy_bag_to_rack(bag, NULL, after_event_player_on_turn_rack);
    player_on_turn_rack_set = true;
  } else {
    for (int i = game_event_index + 1; i < number_of_game_events; i++) {
      const GameEvent *game_event_i = game_history_get_event(game_history, i);
      if (i > 0) {
        // Since this loop is looking ahead into the game history slightly
        // it might encounter game event order errors, so we check them
        // here so the potential errors are more coherent and a side effect
        // error is not returned later.
        validate_challenge_bonus_and_phony_tiles_returned_order(
            game_event_i, game_history_get_event(game_history, i - 1),
            error_stack);
        if (!error_stack_is_empty(error_stack)) {
          return;
        }
      }
      if (game_event_get_player_index(game_event_i) == player_on_turn_index &&
          game_event_get_type(game_event_i) != GAME_EVENT_END_RACK_POINTS &&
          rack_get_dist_size(game_event_get_const_rack(game_event_i)) != 0) {
        rack_copy(after_event_player_on_turn_rack,
                  game_event_get_const_rack(game_event_i));
        player_on_turn_unknown_tiles =
            game_event_get_num_unknown_rack_tiles(game_event_i);
        player_on_turn_rack_set = true;
        break;
      }
    }
  }

  if (!player_on_turn_rack_set) {
    const Rack *player_on_turn_last_rack =
        game_history_player_get_last_rack_const(game_history,
                                                player_on_turn_index);
    if (rack_get_dist_size(player_on_turn_last_rack) != 0) {
      rack_copy(after_event_player_on_turn_rack, player_on_turn_last_rack);
    } else {
      const Rack *initial_rack = game_history_get_unplayed_initial_rack(
          game_history, player_on_turn_index, game_event_index + 1);
      if (initial_rack) {
        rack_copy(after_event_player_on_turn_rack, initial_rack);
      }
    }
  }

  // With an unknown next rack, an empty bag still fixes the mover's leave.
  // Inferring all unseen tiles as the mover's rack would steal the opponent's
  // tiles. The pre-move unseen count reserves up to RACK_SIZE for that player.
  // A mover who still holds tiles the record doesn't know has no fixed leave.
  const game_event_t event_type = game_event_get_type(current_game_event);
  const Rack *before_rack = drawn_rack;
  if (rack_is_empty(after_event_player_on_turn_rack) &&
      unknown_tiles_left == 0 &&
      (event_type == GAME_EVENT_TILE_PLACEMENT_MOVE ||
       event_type == GAME_EVENT_PASS)) {
    Rack played;
    rack_set_dist_size_and_reset(&played, ld_size);
    if (event_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      validated_moves_set_rack_to_played_letters(
          game_event_get_vms(current_game_event), 0, &played);
    }
    if (num_letters_in_bag + rack_get_total_letters(&played) -
            rack_get_total_letters(before_rack) <=
        RACK_SIZE) {
      rack_copy(after_event_player_off_turn_rack, before_rack);
      if_only_swap_on_rack(game_event_get_if_only(current_game_event),
                           after_event_player_off_turn_rack);
      rack_subtract_using_floor_zero(after_event_player_off_turn_rack, &played);
      copy_bag_to_rack(bag, after_event_player_off_turn_rack,
                       after_event_player_on_turn_rack);
      return;
    }
  }

  if (player_on_turn_unknown_tiles == 0 &&
      num_letters_in_bag -
              rack_get_total_letters(after_event_player_on_turn_rack) <=
          (RACK_SIZE)) {
    // If there are no more than RACK_SIZE tiles in the bag, that means the
    // player off turn will necessarily have all of them and the actual game bag
    // is empty. (Not when the on-turn player's rack has tiles the record
    // doesn't know: some of the bag's tiles are theirs, and which isn't
    // known.)
    copy_bag_to_rack(bag, after_event_player_on_turn_rack,
                     after_event_player_off_turn_rack);
  } else {
    // Otherwise, the rack is only known from the previous phonies the player
    // made
    rack_copy(
        after_event_player_off_turn_rack,
        &play_events_data
             ->known_letters_from_phonies_racks[1 - player_on_turn_index]);
    if (num_letters_in_bag -
            rack_get_total_letters(after_event_player_off_turn_rack) <=
        (RACK_SIZE)) {
      // The known rack from phonies is all of the remaining letters in the bag
      // so we now the current player on turn rack
      copy_bag_to_rack(bag, after_event_player_off_turn_rack,
                       after_event_player_on_turn_rack);
    }
  }
}

void set_rack_from_bag_or_push_to_error_stack(const Game *game,
                                              const int player_index,
                                              const Rack *rack_to_draw,
                                              ErrorStack *error_stack) {
  // GCG racks are parsed without a size bound (rack_set_to_string allows
  // MAX_RACK_SIZE tiles), and this is the point where a replayed rack becomes
  // the live player rack. Move generation indexes RACK_SIZE-sized arrays by
  // the rack size, so refuse an over-full rack here, before the game state
  // is touched, rather than letting it reach the generator.
  const int number_of_letters = rack_get_total_letters(rack_to_draw);
  if (number_of_letters > RACK_SIZE) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_string(sb, "rack of ");
    string_builder_add_rack(sb, rack_to_draw, game_get_ld(game), false);
    string_builder_add_formatted_string(
        sb,
        " for player %d has %d tiles which exceeds the maximum rack size of %d",
        player_index + 1, number_of_letters, RACK_SIZE);
    char *err_msg = string_builder_dump(sb, NULL);
    string_builder_destroy(sb);
    error_stack_push(error_stack, ERROR_STATUS_GCG_PARSE_RACK_TOO_MANY_LETTERS,
                     err_msg);
    return;
  }
  return_rack_to_bag(game, player_index);
  if (!draw_rack_from_bag(game, player_index, rack_to_draw)) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_string(sb, "rack of ");
    string_builder_add_rack(sb, rack_to_draw, game_get_ld(game), false);
    string_builder_add_formatted_string(sb, " for player %d not in bag",
                                        player_index + 1);
    char *err_msg = string_builder_dump_and_destroy(sb, NULL);
    error_stack_push(error_stack, ERROR_STATUS_GCG_PARSE_RACK_NOT_IN_BAG,
                     err_msg);
  }
}

// Drops the tiles known from a player's earlier phonies that the event's rack
// doesn't have, when the record gives that rack whole: the player no longer
// holds them, whatever the phony showed.
static void limit_known_rack_to_recorded_rack(const GameEvent *game_event,
                                              Rack *known_rack) {
  const Rack *recorded_rack = game_event_get_const_rack(game_event);
  if (game_event_get_num_unknown_rack_tiles(game_event) > 0 ||
      rack_get_total_letters(recorded_rack) != RACK_SIZE) {
    return;
  }
  const int dist_size = rack_get_dist_size(known_rack);
  for (int ml = 0; ml < dist_size; ml++) {
    const int excess =
        rack_get_letter(known_rack, ml) - rack_get_letter(recorded_rack, ml);
    if (excess > 0) {
      rack_take_letters(known_rack, ml, excess);
    }
  }
}

// Adds to rack_to_draw the tile that the event's If Only swap gives, if the
// rack lacks it and has unknown tiles or isn't in the record at all. Returns
// the number of tiles that stay unknown.
static int add_swap_tile_to_event_rack(const GameEvent *game_event,
                                       const Game *game, Rack *rack_to_draw) {
  const int num_unknown_tiles =
      game_event_get_num_unknown_rack_tiles(game_event);
  // A swap that doesn't validate gives nothing here, and its validation says
  // why.
  ErrorStack *error_stack = error_stack_create();
  IfOnlyMove swap;
  const char *rest = NULL;
  Game *game_after_swap = if_only_create_game_after_swap(
      game, game_event_get_player_index(game_event),
      game_event_get_cgp_move_string(game_event), /*needs_rack=*/false, &swap,
      &rest, error_stack);
  error_stack_destroy(error_stack);
  if (game_after_swap == NULL ||
      rack_get_letter(rack_to_draw, swap.swap_given_tile) > 0 ||
      (num_unknown_tiles == 0 && !rack_is_empty(rack_to_draw))) {
    game_destroy(game_after_swap);
    return num_unknown_tiles;
  }
  game_destroy(game_after_swap);
  rack_add_letter(rack_to_draw, swap.swap_given_tile);
  return num_unknown_tiles == 0 ? 0 : num_unknown_tiles - 1;
}

// Sets rack_to_draw to the rack that the event's player draws to replay it:
// the recorded rack's known tiles and, for a rack with tiles the record
// doesn't know, those of the tiles the move takes that the known ones lack,
// which must have been among the unknown ones. Returns the number of unknown
// tiles that the move leaves unknown. Pushes an error when the move takes
// more tiles than the known and unknown ones together could hold.
static int get_event_rack_to_draw(const GameEvent *game_event, const Game *game,
                                  bool validate, Rack *rack_to_draw,
                                  ErrorStack *error_stack) {
  rack_copy(rack_to_draw, game_event_get_const_rack(game_event));
  const int num_unknown_tiles =
      game_event_get_num_unknown_rack_tiles(game_event);
  game_event_t game_event_type = game_event_get_type(game_event);
  if (game_event_is_swap_and_pass(game_event)) {
    // The swap gives a tile of the rack, as an exchange does.
    game_event_type = GAME_EVENT_EXCHANGE;
  }
  if (game_event_is_swap_and_unknown_exchange(game_event)) {
    return add_swap_tile_to_event_rack(game_event, game, rack_to_draw);
  }
  if (num_unknown_tiles == 0 ||
      (game_event_type != GAME_EVENT_TILE_PLACEMENT_MOVE &&
       game_event_type != GAME_EVENT_EXCHANGE)) {
    return num_unknown_tiles;
  }
  const char *cgp_move_string = game_event_get_cgp_move_string(game_event);
  if (game_event_type == GAME_EVENT_EXCHANGE &&
      validated_moves_get_unknown_exchange_count(cgp_move_string) > 0) {
    return num_unknown_tiles;
  }
  Rack tiles_taken;
  const ValidatedMoves *vms = game_event_get_vms(game_event);
  if (!validate && vms) {
    // The move was validated when the history was loaded.
    const Move *move = validated_moves_get_move(vms, 0);
    rack_set_dist_size_and_reset(&tiles_taken,
                                 rack_get_dist_size(rack_to_draw));
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
      const MachineLetter ml = move_get_tile(move, tile_idx);
      if (ml == PLAYED_THROUGH_MARKER &&
          game_event_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
        continue;
      }
      const MachineLetter rack_ml = move_unflip_tile(move, tile_idx, ml);
      rack_add_letter(&tiles_taken,
                      get_is_blanked(rack_ml) ? BLANK_MACHINE_LETTER : rack_ml);
    }
    if_only_tiles_before_swap(move_get_if_only(move), &tiles_taken);
  } else {
    // A move that doesn't validate takes nothing here, and its validation
    // says why.
    validated_moves_get_rack_tiles(game,
                                   game_event_get_player_index(game_event),
                                   cgp_move_string, &tiles_taken);
  }
  Rack tiles_unknown_taken;
  rack_copy(&tiles_unknown_taken, &tiles_taken);
  rack_subtract_using_floor_zero(&tiles_unknown_taken, rack_to_draw);
  const int num_unknown_taken = rack_get_total_letters(&tiles_unknown_taken);
  if (num_unknown_taken > num_unknown_tiles) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_formatted_string(sb, "move '%s' uses %d tiles that ",
                                        cgp_move_string, num_unknown_taken);
    string_builder_add_rack(sb, rack_to_draw, game_get_ld(game), false);
    string_builder_add_formatted_string(
        sb, " lacks, but the rack has only %d unknown tiles for player %d",
        num_unknown_tiles, game_event_get_player_index(game_event) + 1);
    error_stack_push(error_stack, ERROR_STATUS_GCG_PARSE_UNKNOWN_TILES_EXCEEDED,
                     string_builder_dump_and_destroy(sb, NULL));
    return 0;
  }
  rack_union(rack_to_draw, &tiles_taken);
  return num_unknown_tiles - num_unknown_taken;
}

ValidatedMoves *game_history_validate_move(const GameHistory *game_history,
                                           const Game *game, int player_index,
                                           const char *move_string,
                                           bool allow_phonies,
                                           ErrorStack *error_stack) {
  Player *player = game_get_player(game, player_index);
  const PoolShiftTable *pool_shift_table = player_get_pool_shift_table(player);
  const int pool_shift_weight = player_get_pool_shift_weight(player);
  if (game_history_get_ignores_pool_shift(game_history)) {
    player_set_pool_shift(player, NULL, 0);
  }
  ValidatedMoves *vms = validated_moves_create(
      game, player_index, move_string, allow_phonies, true, error_stack);
  player_set_pool_shift(player, pool_shift_table, pool_shift_weight);
  return vms;
}

void play_game_history_turn(const GameHistory *game_history, Game *game,
                            int game_event_index, bool validate,
                            PlayEventsData *play_events_data,
                            ErrorStack *error_stack) {
  GameEvent *game_event =
      game_history_get_event(game_history, game_event_index);
  const GameEvent *previous_game_event = NULL;
  if (game_event_index > 0) {
    previous_game_event =
        game_history_get_event(game_history, game_event_index - 1);
  }

  const GameEvent *next_game_event = NULL;
  if (game_event_index < game_history_get_num_events(game_history) - 1) {
    next_game_event =
        game_history_get_event(game_history, game_event_index + 1);
  }

  int game_player_on_turn_index = game_get_player_on_turn_index(game);
  const int game_event_player_index = game_event_get_player_index(game_event);
  const int game_event_opp_index = 1 - game_event_player_index;

  if (validate) {
    validate_game_event_order_and_index(
        game_event, previous_game_event, next_game_event,
        game_player_on_turn_index, game_over(game), error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  return_rack_to_bag(game, 0);
  return_rack_to_bag(game, 1);

  const game_event_t game_event_type = game_event_get_type(game_event);

  Rack rack_to_draw;
  const int unknown_tiles_left = get_event_rack_to_draw(
      game_event, game, validate, &rack_to_draw, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (game_event_type == GAME_EVENT_END_RACK_POINTS) {
    // For this game event, the rack field is the rack of the opponent
    // that the player receives as the end rack points bonus. The actual player
    // rack is assumed to be empty.
    set_rack_from_bag_or_push_to_error_stack(
        game, 1 - game_event_player_index,
        game_event_get_const_rack(game_event), error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  } else if (game_event_type != GAME_EVENT_PHONY_TILES_RETURNED) {
    // Since the previous play is already on the board, attempting to draw the
    // rack from this event might result in an error since this rack is
    // identical to the previous rack in the GCG and the rack tiles might not
    // be in the bag (for example if the phony played had an J, X, Q, or Z).
    set_rack_from_bag_or_push_to_error_stack(game, game_event_player_index,
                                             &rack_to_draw, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  ValidatedMoves *vms = NULL;
  const char *cgp_move_string = game_event_get_cgp_move_string(game_event);
  const Equity move_score = game_event_get_move_score(game_event);
  Player *player;
  const Rack *player_rack;
  const Rack *opp_rack;
  bool all_letters_on_rack_played = false;
  switch (game_event_type) {
  case GAME_EVENT_TILE_PLACEMENT_MOVE:
  case GAME_EVENT_EXCHANGE:
  case GAME_EVENT_PASS:
    if (validate) {
      const int unknown_exchange_count =
          game_event_type == GAME_EVENT_EXCHANGE
              ? validated_moves_get_unknown_exchange_count(cgp_move_string)
              : 0;
      if (unknown_exchange_count > 0) {
        vms = if_only_starts_with_swap(cgp_move_string)
                  ? validated_moves_create_unknown_exchange_after_swap(
                        game, game_event_player_index, cgp_move_string,
                        unknown_exchange_count, error_stack)
                  : validated_moves_create_unknown_exchange(
                        game, unknown_exchange_count, error_stack);
        // A rack whose unknown tiles are counted holds all its tiles.
        const int num_rack_tiles =
            rack_get_total_letters(game_event_get_const_rack(game_event)) +
            game_event_get_num_unknown_rack_tiles(game_event);
        if (error_stack_is_empty(error_stack) &&
            game_event_get_num_unknown_rack_tiles(game_event) > 0 &&
            unknown_exchange_count > num_rack_tiles) {
          error_stack_push(
              error_stack, ERROR_STATUS_MOVE_VALIDATION_UNKNOWN_EXCHANGE_COUNT,
              get_formatted_string(
                  "cannot exchange %d tiles from a rack of %d tiles",
                  unknown_exchange_count, num_rack_tiles));
        }
      } else {
        vms = game_history_validate_move(game_history, game,
                                         game_event_player_index,
                                         cgp_move_string, true, error_stack);
      }
      // Set the validated move in the game event immediately so
      // that the game event can take ownership of the vms.
      game_event_set_vms(game_event, vms);

      if (!error_stack_is_empty(error_stack)) {
        error_stack_push(
            error_stack, ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR,
            get_formatted_string("encountered a move validation error when "
                                 "playing game event '%s'",
                                 cgp_move_string));
        return;
      }

      // A recorded score that isn't the board's is kept, as what happened,
      // unless the scores are strict: the event remembers the board's.
      const Equity calculated_score =
          move_get_score(validated_moves_get_move(vms, 0));
      if (calculated_score != move_score &&
          play_events_data->scores == GCG_SCORES_STRICT) {
        error_stack_push(
            error_stack, ERROR_STATUS_GCG_PARSE_MOVE_SCORING_ERROR,
            get_formatted_string(
                "calculated move score (%d) does not match the move "
                "score in the GCG (%d) for move: %s",
                equity_to_int(move_get_score(validated_moves_get_move(vms, 0))),
                equity_to_int(move_score),
                game_event_get_cgp_move_string(game_event)));
        return;
      }
      game_event_set_calculated_move_score(game_event, calculated_score);
    } else {
      vms = game_event_get_vms(game_event);
    }
    {
      Rack *known_rack_from_phonies =
          &play_events_data
               ->known_letters_from_phonies_racks[game_event_player_index];
      limit_known_rack_to_recorded_rack(game_event, known_rack_from_phonies);
      if_only_swap_on_known_rack(game_event_get_if_only(game_event),
                                 known_rack_from_phonies);

      if (game_event_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
        Rack *previously_played_letters =
            &play_events_data
                 ->previously_played_letters_racks[game_event_player_index];
        validated_moves_set_rack_to_played_letters(vms, 0,
                                                   previously_played_letters);
        rack_subtract_using_floor_zero(known_rack_from_phonies,
                                       previously_played_letters);
      } else if (game_event_type == GAME_EVENT_EXCHANGE) {
        rack_reset(known_rack_from_phonies);
      }
    }

    const int player_on_turn_index = game_get_player_on_turn_index(game);
    const Move *played_move = validated_moves_get_move(vms, 0);
    game_set_backup_mode(game, BACKUP_MODE_GCG);
    play_move_without_drawing_tiles(played_move, game);
    game_set_backup_mode(game, BACKUP_MODE_OFF);
    // The board's score went on the player's total: a misscored play counts
    // as recorded. Taking a phony off restores the total from before it,
    // so it takes back the recorded score.
    if (game_event_is_misscored(game_event)) {
      player_add_to_score(game_get_player(game, game_event_player_index),
                          move_score -
                              game_event_get_calculated_move_score(game_event));
    }
    // A rack is played out only if the record knew all its tiles: the
    // player still holds any it doesn't know, and an exchange of tiles it
    // doesn't know takes none from the rack.
    all_letters_on_rack_played =
        unknown_tiles_left == 0 && !move_is_unknown_exchange(played_move) &&
        rack_is_empty(
            player_get_rack(game_get_player(game, player_on_turn_index)));
    // Nor does playing the known tiles go out with the bag empty.
    if (unknown_tiles_left > 0 &&
        game_get_game_end_reason(game) == GAME_END_REASON_STANDARD) {
      game_set_game_end_reason(game, GAME_END_REASON_NONE);
    }
    break;
  case GAME_EVENT_CHALLENGE_BONUS:
    player_add_to_score(game_get_player(game, game_event_player_index),
                        game_event_get_score_adjustment(game_event));
    break;
  case GAME_EVENT_PHONY_TILES_RETURNED:;
    {
      const Rack *previously_played_letters =
          &play_events_data
               ->previously_played_letters_racks[game_event_player_index];
      Rack *known_rack_from_phonies =
          &play_events_data
               ->known_letters_from_phonies_racks[game_event_player_index];
      // If the bag is empty at the time of the phony, then the rack
      // of the player who phonied is fully known.
      if (rack_get_total_letters(previously_played_letters) +
              rack_get_total_letters(
                  player_get_rack(game_get_player(game, 0))) +
              rack_get_total_letters(
                  player_get_rack(game_get_player(game, 1))) +
              bag_get_letters(game_get_bag(game)) <=
          RACK_SIZE * 2) {
        rack_copy(known_rack_from_phonies,
                  game_event_get_const_rack(previous_game_event));
        if_only_swap_on_known_rack(game_event_get_if_only(previous_game_event),
                                   known_rack_from_phonies);
      } else {
        rack_union(known_rack_from_phonies, previously_played_letters);
      }
    }
    // This event is guaranteed to immediately succeed
    // a tile placement move.
    return_phony_letters(game);
    if_only_play_swap(game_event_get_if_only(previous_game_event), game,
                      game_event_player_index, /*update_cross_sets=*/true);
    // The last scoreless turn ends the game, but a record in which the
    // players went on is kept, as what happened.
    if (next_game_event && game_event_is_move_type(next_game_event)) {
      game_set_game_end_reason(game, GAME_END_REASON_NONE);
    }
    break;
  case GAME_EVENT_TIME_PENALTY:
    if (play_events_data->played_time_penalty[game_event_player_index]) {
      error_stack_push(
          error_stack, ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY,
          get_formatted_string(
              "encountered a time penalty event '%s' for player '%s' when "
              "a previous time penalty event for that player has already been "
              "played",
              cgp_move_string,
              game_history_player_get_nickname(game_history,
                                               game_event_player_index)));
      return;
    }
    play_events_data->played_time_penalty[game_event_player_index] = true;
    player_add_to_score(game_get_player(game, game_event_player_index),
                        game_event_get_score_adjustment(game_event));
    break;
  case GAME_EVENT_END_RACK_PENALTY:
    if (!game_reached_max_scoreless_turns(game)) {
      // This error should have been caught earlier in game event order
      // validation
      log_fatal(
          "encountered unexpected end rack penalty before the end of the game");
    }
    if (validate &&
        play_events_data->played_end_rack_penalty[game_event_player_index]) {
      error_stack_push(
          error_stack, ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_END_RACK_PENALTY,
          get_formatted_string(
              "encountered an end rack penalty event '%s' for player '%s' when "
              "a previous end rack event for that player has already been "
              "played",
              cgp_move_string,
              game_history_player_get_nickname(game_history,
                                               game_event_player_index)));
      return;
    }
    play_events_data->played_end_rack_penalty[game_event_player_index] = true;
    player = game_get_player(game, game_event_player_index);
    player_rack = player_get_rack(player);
    if (rack_is_empty(player_rack)) {
      // This should be made impossible by the regex associated with this event
      log_fatal(
          "encountered an unexpected empty rack for an end rack penalty event");
    }
    player_add_to_score(
        player, calculate_end_rack_penalty(player_rack, game_get_ld(game)));
    game_start_next_player_turn(game);
    break;
  case GAME_EVENT_END_RACK_POINTS:
    player = game_get_player(game, game_event_player_index);
    player_rack = player_get_rack(player);
    opp_rack = player_get_rack(game_get_player(game, game_event_opp_index));
    if (!rack_is_empty(player_rack)) {
      log_fatal("player %s received end rack points with a nonempty rack "
                "before the game ended",
                game_history_player_get_nickname(game_history,
                                                 game_event_player_index));
    }
    if (rack_is_empty(opp_rack)) {
      log_fatal("player %s received end rack points before the game ended",
                game_history_player_get_nickname(game_history,
                                                 game_event_player_index));
    }
    if (validate && play_events_data->played_end_rack_points) {
      error_stack_push(error_stack,
                       ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_END_RACK_POINTS,
                       get_formatted_string(
                           "encountered an end rack points event when a "
                           "previous end rack event has already been played: "
                           "%s",
                           cgp_move_string));
      return;
    }
    play_events_data->played_end_rack_points = true;
    player_add_to_score(player,
                        calculate_end_rack_points(opp_rack, game_get_ld(game)));
    all_letters_on_rack_played = true;
    break;
  case GAME_EVENT_UNKNOWN:
    log_fatal("encountered unknown game event when playing game history turn");
    break;
  }

  return_rack_to_bag(game, 0);
  return_rack_to_bag(game, 1);

  if (validate) {
    const Equity game_event_cume = game_event_get_cumulative_score(game_event);
    const Equity player_score_cume =
        player_get_score(game_get_player(game, game_event_player_index));
    if (game_event_cume != player_score_cume) {
      error_stack_push(
          error_stack, ERROR_STATUS_GCG_PARSE_CUMULATIVE_SCORING_ERROR,
          get_formatted_string(
              "calculated cumulative score (%d) does not match the cumulative "
              "score in the GCG (%d)",
              equity_to_int(player_score_cume),
              equity_to_int(game_event_cume)));
      return;
    }
    set_after_game_event_racks(game_history, game, game_event_index,
                               play_events_data, all_letters_on_rack_played,
                               &rack_to_draw, unknown_tiles_left, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  game_player_on_turn_index = game_get_player_on_turn_index(game);
  set_rack_from_bag_or_push_to_error_stack(
      game, game_player_on_turn_index,
      game_event_get_after_event_player_on_turn_rack(game_event), error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  set_rack_from_bag_or_push_to_error_stack(
      game, 1 - game_player_on_turn_index,
      game_event_get_after_event_player_off_turn_rack(game_event), error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
}

// Publish an initial rack without changing the replay bag's draw order.
static bool replay_initial_position(GameHistory *game_history, const Game *game,
                                    GameHistoryCallback callback,
                                    void *user_data, ErrorStack *error_stack) {
  Game *initial_game = game_duplicate(game);
  const GameEvent *first_event = game_history_get_event(game_history, 0);
  set_rack_from_bag_or_push_to_error_stack(
      initial_game, game_event_get_player_index(first_event),
      game_event_get_const_rack(first_event), error_stack);
  const bool keep_replaying =
      error_stack_is_empty(error_stack) &&
      callback(game_history, initial_game, 0, user_data);
  game_destroy(initial_game);
  return keep_replaying;
}

static void replay_history(GameHistory *game_history, Game *game,
                           int num_events_to_play, const bool validate,
                           const gcg_scores_t scores,
                           GameHistoryCallback callback, void *user_data,
                           ErrorStack *error_stack) {
  game_reset(game);
  const char *initial_cgp = game_history_get_initial_cgp(game_history);
  if (initial_cgp) {
    // Rebuild position state using the current lexicon and settings. The stored
    // snapshot may reference lexicon data freed by a later configuration
    // change.
    game_load_cgp(game, initial_cgp, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (game_history_get_num_events(game_history) == 0) {
    const int player_on_turn_index = game_get_player_on_turn_index(game);
    const Rack *player_on_turn_index_rack =
        game_history_player_get_last_rack(game_history, player_on_turn_index);
    if (rack_get_dist_size(player_on_turn_index_rack) != 0) {
      set_rack_from_bag_or_push_to_error_stack(
          game, player_on_turn_index, player_on_turn_index_rack, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
    }
    if (callback) {
      callback(game_history, game, 0, user_data);
    }
    return;
  }
  if (num_events_to_play <= 0) {
    const GameEvent *first_event = game_history_get_event(game_history, 0);
    set_rack_from_bag_or_push_to_error_stack(
        game, game_event_get_player_index(first_event),
        game_event_get_const_rack(first_event), error_stack);
    if (callback && error_stack_is_empty(error_stack)) {
      callback(game_history, game, 0, user_data);
    }
    return;
  }
  if (callback && !replay_initial_position(game_history, game, callback,
                                           user_data, error_stack)) {
    return;
  }
  const int ld_size = ld_get_size(game_get_ld(game));

  Rack stack_allocated_racks[4];
  for (size_t i = 0; i < sizeof(stack_allocated_racks) / sizeof(Rack); i++) {
    rack_set_dist_size_and_reset(&stack_allocated_racks[i], ld_size);
  }

  PlayEventsData play_events_data;
  rack_set_dist_size_and_reset(
      &play_events_data.previously_played_letters_racks[0], ld_size);
  rack_set_dist_size_and_reset(
      &play_events_data.previously_played_letters_racks[1], ld_size);
  rack_set_dist_size_and_reset(
      &play_events_data.known_letters_from_phonies_racks[0], ld_size);
  rack_set_dist_size_and_reset(
      &play_events_data.known_letters_from_phonies_racks[1], ld_size);
  play_events_data.played_end_rack_penalty[0] = false;
  play_events_data.played_end_rack_penalty[1] = false;
  play_events_data.played_time_penalty[0] = false;
  play_events_data.played_time_penalty[1] = false;
  play_events_data.played_end_rack_points = false;
  play_events_data.scores = scores;

  int number_of_game_events = game_history_get_num_events(game_history);
  if (num_events_to_play > number_of_game_events) {
    num_events_to_play = number_of_game_events;
  }

  for (int game_event_index = 0; game_event_index < num_events_to_play;
       game_event_index++) {
    play_game_history_turn(game_history, game, game_event_index, validate,
                           &play_events_data, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    if (callback) {
      // Owner metadata is presentation-only; indexed replay and searches do
      // not pay for it. Challenge rollback restores the prior board snapshot.
      const GameEvent *event =
          game_history_get_event(game_history, game_event_index);
      if (game_event_get_type(event) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
        const Move *move =
            validated_moves_get_move(game_event_get_vms(event), 0);
        const bool vertical = move_get_dir(move) == BOARD_VERTICAL_DIRECTION;
        for (int tile_idx = 0; tile_idx < move_get_tiles_length(move);
             tile_idx++) {
          if (move_get_tile(move, tile_idx) != PLAYED_THROUGH_MARKER) {
            board_set_square_owner(
                game_get_board(game),
                move_get_row_start(move) + (vertical ? tile_idx : 0),
                move_get_col_start(move) + (vertical ? 0 : tile_idx),
                game_event_get_player_index(event));
          }
        }
      }
      for (int player_idx = 0; player_idx < 2; player_idx++) {
        rack_copy(
            player_get_known_rack_from_phonies(
                game_get_player(game, player_idx)),
            &play_events_data.known_letters_from_phonies_racks[player_idx]);
      }
      if (!callback(game_history, game, game_event_index + 1, user_data)) {
        return;
      }
    }
  }
  if (!callback) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      rack_copy(
          player_get_known_rack_from_phonies(game_get_player(game, player_idx)),
          &play_events_data.known_letters_from_phonies_racks[player_idx]);
    }
  }
}

void game_play_n_events(GameHistory *game_history, Game *game,
                        int num_events_to_play, bool validate,
                        ErrorStack *error_stack) {
  replay_history(game_history, game, num_events_to_play, validate,
                 GCG_SCORES_RECORDED, NULL, NULL, error_stack);
}

void game_play_n_events_validating_scores(GameHistory *game_history, Game *game,
                                          int num_events_to_play,
                                          gcg_scores_t scores,
                                          ErrorStack *error_stack) {
  replay_history(game_history, game, num_events_to_play, true, scores, NULL,
                 NULL, error_stack);
}

void game_replay_history(GameHistory *game_history, Game *game,
                         GameHistoryCallback callback, void *user_data,
                         ErrorStack *error_stack) {
  replay_history(game_history, game, game_history_get_num_events(game_history),
                 false, GCG_SCORES_RECORDED, callback, user_data, error_stack);
}
