#include "opening_move.h"

#include "../def/board_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../util/fnv.h"
#include "board.h"
#include "bonus_square.h"
#include "equity.h"
#include "if_only_move.h"
#include "move.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

bool opening_move_encode(const Move *move, OpeningMove *opening_move) {
  memset(opening_move, 0, sizeof(*opening_move));
  const game_event_t type = move_get_type(move);
  if (type == GAME_EVENT_PASS) {
    opening_move->kind = (uint8_t)OPENING_MOVE_KIND_PASS;
    return true;
  }
  if (if_only_move_has_flip(move_get_if_only(move))) {
    // The record has no room for the tile played upside down.
    return false;
  }
  const int num_tiles = move_get_tiles_played(move);
  if ((type != GAME_EVENT_TILE_PLACEMENT_MOVE && type != GAME_EVENT_EXCHANGE) ||
      num_tiles < 1 || num_tiles > RACK_SIZE ||
      move_get_tiles_length(move) != num_tiles) {
    return false;
  }
  const int score = equity_to_int(move_get_score(move));
  if (score < 0 || score > OPENING_MOVE_MAX_SCORE) {
    return false;
  }
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    const MachineLetter ml = move_get_tile(move, tile_idx);
    if (type == GAME_EVENT_TILE_PLACEMENT_MOVE && ml == PLAYED_THROUGH_MARKER) {
      memset(opening_move, 0, sizeof(*opening_move));
      return false;
    }
    opening_move->tiles[tile_idx] = ml;
  }
  opening_move->kind = type == GAME_EVENT_EXCHANGE
                           ? (uint8_t)OPENING_MOVE_KIND_EXCHANGE
                           : (uint8_t)OPENING_MOVE_KIND_PLACEMENT;
  if (type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    opening_move->row = (uint8_t)move_get_row_start(move);
    opening_move->col = (uint8_t)move_get_col_start(move);
    opening_move->dir = (uint8_t)move_get_dir(move);
  }
  opening_move->num_tiles = (uint8_t)num_tiles;
  opening_move->score_bytes[0] = (uint8_t)(score & 0xFF);
  opening_move->score_bytes[1] = (uint8_t)((score >> 8) & 0xFF);
  return true;
}

bool opening_move_decode(const OpeningMove *opening_move, Move *move) {
  const opening_move_kind_t kind = opening_move_get_kind(opening_move);
  const int num_tiles = opening_move->num_tiles;
  if (kind == OPENING_MOVE_KIND_PASS) {
    move_set_as_pass(move);
    return true;
  }
  if ((kind != OPENING_MOVE_KIND_PLACEMENT &&
       kind != OPENING_MOVE_KIND_EXCHANGE) ||
      num_tiles < 1 || num_tiles > RACK_SIZE) {
    return false;
  }
  const bool exchange = kind == OPENING_MOVE_KIND_EXCHANGE;
  if (!exchange &&
      (opening_move->row >= BOARD_DIM || opening_move->col >= BOARD_DIM ||
       opening_move->dir > BOARD_VERTICAL_DIRECTION ||
       (opening_move->dir == BOARD_HORIZONTAL_DIRECTION
            ? opening_move->col + num_tiles > BOARD_DIM
            : opening_move->row + num_tiles > BOARD_DIM))) {
    return false;
  }
  const Equity score = int_to_equity(opening_move_get_score(opening_move));
  move_set_all_except_equity(
      move, opening_move->tiles, 0, num_tiles - 1, score,
      exchange ? 0 : opening_move->row, exchange ? 0 : opening_move->col,
      num_tiles, exchange ? 0 : opening_move->dir,
      exchange ? GAME_EVENT_EXCHANGE : GAME_EVENT_TILE_PLACEMENT_MOVE);
  move_set_equity(move, score);
  return true;
}

uint64_t opening_move_board_layout_hash(const Board *board) {
  uint64_t hash = FNV_64_OFFSET_BASIS;
  hash = fnv64a_step(hash, (uint64_t)BOARD_DIM);
  hash = fnv64a_step(hash, (uint64_t)board_get_start_coord(board, 0));
  hash = fnv64a_step(hash, (uint64_t)board_get_start_coord(board, 1));
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      hash = fnv64a_step(hash,
                         (uint64_t)board_get_bonus_square(board, row, col).raw);
    }
  }
  return hash;
}
