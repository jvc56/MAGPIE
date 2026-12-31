#ifndef IF_ONLY_NOTATION_H
#define IF_ONLY_NOTATION_H

#include "../def/board_defs.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "game.h"
#include "if_only_move.h"
#include "move.h"
#include "rack.h"
#include <stdbool.h>
#include <stddef.h>

// Reading If Only's notation (see if_only_move.h), all of which a big build
// alone knows. str/if_only_string.h writes it.
//
// - A placement that plays a blank ends with a slash and an entry for each
//   blank it plays, in order: "?" for a real blank, or the tile under a fake
//   one. "8D zEATINs/?J" plays a blank as the Z and an upside-down J as the S.
//   In an If Only game the slash can't be left out.
// - A move that starts with a swap starts with its square: "@J8 8D RETAINS",
//   "@J8 ex ABC" or "@J8 pass". So does one in a GCG, whose rack is the one
//   from before the swap.
// - A CGP board with a fake blank ends with a slash after its last row and an
//   entry for each blank on the board, left to right and top down.

// Whether the move string starts with a swap. A NULL string doesn't.
static inline bool if_only_starts_with_swap(const char *move_string) {
#ifdef MAGPIE_BIG
  return move_string != NULL && move_string[0] == '@';
#else
  (void)move_string;
  return false;
#endif
}

#ifdef MAGPIE_BIG

// Reads and checks the swap that move_string starts with, for player_index in
// game, into *swap, and sets *rest to the rest of the string. Returns a copy of
// the game with the swap made, which the caller destroys and the rest of the
// move is to be checked on, or NULL and an error if there is no such swap. With
// needs_rack, it is also an error if the player's rack lacks the tile to give;
// without it the copy's rack is of no use.
Game *if_only_create_game_after_swap(const Game *game, int player_index,
                                     const char *move_string, bool needs_rack,
                                     IfOnlyMove *swap, const char **rest,
                                     ErrorStack *error_stack);

// The entries of the blanks that a move plays, which follow the slash in its
// tiles, or NULL if there is no slash.
const char *if_only_find_blanks(const char *tiles);

// Sets the flip of a move, whose tiles are set, from those entries, or from
// their absence if blanks is NULL, and changes tiles_played_rack, which has a
// blank for each, to have the tile under a fake one. It is an error for the
// entries not to fit the move or the game. Does nothing after another error.
void if_only_validate_blanks(const Game *game, Move *move, const char *blanks,
                             Rack *tiles_played_rack, ErrorStack *error_stack);

#else

static inline Game *
if_only_create_game_after_swap(const Game *game, int player_index,
                               const char *move_string, bool needs_rack,
                               IfOnlyMove *swap, const char **rest,
                               ErrorStack *error_stack) {
  (void)game;
  (void)player_index;
  (void)move_string;
  (void)needs_rack;
  (void)error_stack;
  *swap = (IfOnlyMove){0};
  *rest = NULL;
  return NULL;
}

static inline const char *if_only_find_blanks(const char *tiles) {
  (void)tiles;
  return NULL;
}

static inline void if_only_validate_blanks(const Game *game, Move *move,
                                           const char *blanks,
                                           Rack *tiles_played_rack,
                                           ErrorStack *error_stack) {
  (void)game;
  (void)move;
  (void)blanks;
  (void)tiles_played_rack;
  (void)error_stack;
}

#endif

// The entries of the blanks on a CGP's board, whose rows are split at the
// slashes, or NULL if it has none or the game is not an If Only one.
static inline const char *
if_only_get_cgp_blanks(const Game *game, const StringSplitter *board_rows) {
#ifdef MAGPIE_BIG
  if (game_is_if_only(game) &&
      string_splitter_get_number_of_items(board_rows) == BOARD_DIM + 1) {
    return string_splitter_get_item(board_rows, BOARD_DIM);
  }
#else
  (void)game;
  (void)board_rows;
#endif
  return NULL;
}

#ifdef MAGPIE_BIG
// The bodies of the functions below, for a CGP with entries.
void if_only_trade_cgp_blanks(const Game *game, const char *blanks,
                              ErrorStack *error_stack);
void if_only_place_cgp_blanks(const Game *game, const char *blanks,
                              ErrorStack *error_stack);
#endif

// Before a CGP's rows are read, which draws a blank from the bag for each blank
// on the board, puts a blank in it for each fake one and draws the tile that is
// under that. blanks can be NULL.
static inline void if_only_start_cgp_blanks(const Game *game,
                                            const char *blanks,
                                            ErrorStack *error_stack) {
#ifdef MAGPIE_BIG
  if (blanks != NULL) {
    if_only_trade_cgp_blanks(game, blanks, error_stack);
  }
#else
  (void)game;
  (void)blanks;
  (void)error_stack;
#endif
}

// After its rows are read, puts the tiles under the fake blanks. blanks can be
// NULL.
static inline void if_only_finish_cgp_blanks(const Game *game,
                                             const char *blanks,
                                             ErrorStack *error_stack) {
#ifdef MAGPIE_BIG
  if (blanks != NULL && error_stack_is_empty(error_stack)) {
    if_only_place_cgp_blanks(game, blanks, error_stack);
  }
#else
  (void)game;
  (void)blanks;
  (void)error_stack;
#endif
}

#endif
