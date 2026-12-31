#ifndef IF_ONLY_PLAY_H
#define IF_ONLY_PLAY_H

#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "board.h"
#include "equity.h"
#include "game.h"
#include "if_only_board.h"
#include "if_only_move.h"
#include "move.h"
#include "player.h"
#include "rack.h"
#include <stdbool.h>

// Playing the flips and swaps of If Only (see if_only_move.h). The callers play
// every variant: without a flip or a swap these do nothing, and in the normal
// build, where no move has either, they compile to nothing.

#ifdef MAGPIE_BIG
// The body of if_only_play_swap, for a move with a swap.
void if_only_make_swap(IfOnlyMove if_only, const Game *game, int player_index,
                       bool update_cross_sets);
#endif

// Makes the swap that starts a move of player_index's, if it has one, on the
// board and the player's rack, which must hold the tile given. As it changes
// the scores of the words through the square, update_cross_sets regenerates
// the cross sets beside them.
static inline void if_only_play_swap(IfOnlyMove if_only, const Game *game,
                                     int player_index, bool update_cross_sets) {
#ifdef MAGPIE_BIG
  if (if_only_move_has_swap(if_only)) {
    if_only_make_swap(if_only, game, player_index, update_cross_sets);
  }
#else
  (void)if_only;
  (void)game;
  (void)player_index;
  (void)update_cross_sets;
#endif
}

// Puts the flipped tile of a placement under its blank, once the placement's
// tiles are on the board, which is transposed as they are placed: across from
// (row_start, col_start).
static inline void if_only_place_flip(IfOnlyMove if_only, Board *board,
                                      int row_start, int col_start) {
  if (if_only_move_has_flip(if_only)) {
    board_set_fake_blank(board, row_start, col_start + if_only.flipped_index,
                         if_only.flipped_tile);
  }
}

// Makes the swap that starts a move on a copy of the rack the move is from.
static inline void if_only_swap_on_rack(IfOnlyMove if_only, Rack *rack) {
  if (if_only_move_has_swap(if_only)) {
    rack_take_letter(rack, if_only.swap_given_tile);
    rack_add_letter(rack, if_only.swap_taken_tile);
  }
}

// Does the same to the tiles of a player's rack that are known, which may not
// include the tile given. The tile taken was public, so it is known.
static inline void if_only_swap_on_known_rack(IfOnlyMove if_only,
                                              Rack *known_rack) {
  if (if_only_move_has_swap(if_only)) {
    if (rack_get_letter(known_rack, if_only.swap_given_tile) > 0) {
      rack_take_letter(known_rack, if_only.swap_given_tile);
    }
    rack_add_letter(known_rack, if_only.swap_taken_tile);
  }
}

// Brings the tiles of player_index's rack that are known up to date with a move
// of theirs in an If Only game: the tile taken in a swap is known until they
// play it, and an exchange hides what they keep. In other games the tiles known
// from a phony are only compared with the rack they are read for.
static inline void if_only_play_on_known_rack(const Move *move,
                                              const Game *game,
                                              int player_index) {
#ifdef MAGPIE_BIG
  if (!game_is_if_only(game)) {
    return;
  }
  Rack *known_rack =
      player_get_known_rack_from_phonies(game_get_player(game, player_index));
  if_only_swap_on_known_rack(move_get_if_only(move), known_rack);
  if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    rack_reset(known_rack);
  } else if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
             !rack_is_empty(known_rack)) {
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
      if (move_get_tile(move, tile_idx) == PLAYED_THROUGH_MARKER) {
        continue;
      }
      const MachineLetter rack_tile = move_get_rack_tile(move, tile_idx);
      if (rack_get_letter(known_rack, rack_tile) > 0) {
        rack_take_letter(known_rack, rack_tile);
      }
    }
  }
#else
  (void)move;
  (void)game;
  (void)player_index;
#endif
}

// Turns the tiles that a move places or throws in into the ones that the rack
// needs before the swap that starts it: the tile given, and not the one taken.
static inline void if_only_tiles_before_swap(IfOnlyMove if_only, Rack *tiles) {
  if (if_only_move_has_swap(if_only)) {
    if (rack_get_letter(tiles, if_only.swap_taken_tile) > 0) {
      rack_take_letter(tiles, if_only.swap_taken_tile);
    }
    rack_add_letter(tiles, if_only.swap_given_tile);
  }
}

// Starts pass, a pass that stands for a play taken off by a challenge, with the
// swap in if_only, the play's, which stands.
static inline void if_only_keep_swap(IfOnlyMove if_only, Move *pass) {
  move_set_if_only(pass, if_only_move_with_swap((IfOnlyMove){0}, if_only));
}

// Whether the move is a placement with a flip that scores too little for one.
// Validation takes such a play only where it takes phonies, and it comes off
// like one when challenged.
static inline bool move_is_short_flip(const Move *move) {
  return if_only_move_has_flip(move_get_if_only(move)) &&
         move_get_score(move) < int_to_equity(IF_ONLY_MIN_FLIP_SCORE);
}

#endif
