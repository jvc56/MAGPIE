#ifndef OPENING_GAME_H
#define OPENING_GAME_H

#include "../ent/game.h"
#include "../ent/opening_move.h"
#include "../util/io_util.h"
#include <stdbool.h>

// The empty-board game that opening data (an openings file, a pooled book)
// is checked in: the lexicon, letter distribution, layout, bingo bonus and
// variant the data was simulated with, loaded on their own so that the data
// does not depend on how the caller's game is set up. Player 0 holds the
// rack whose plays are being read.
typedef struct OpeningGame OpeningGame;

// Loads everything from `data_paths`. The variant is a name ("classic"); an
// unknown one, or anything that fails to load, pushes an error and returns
// NULL.
OpeningGame *opening_game_create(const char *data_paths, const char *lexicon,
                                 const char *ld_name, const char *layout_name,
                                 const char *variant_name, int bingo_bonus,
                                 ErrorStack *error_stack);
void opening_game_destroy(OpeningGame *opening_game);

const Game *opening_game_get_game(const OpeningGame *opening_game);

// Gives player 0 the rack `rack_string` from a full bag. Returns false when
// it is not a rack of exactly RACK_SIZE tiles that the bag holds.
bool opening_game_set_rack(const OpeningGame *opening_game,
                           const char *rack_string);

// Reads `play`, in the notation MAGPIE prints (an exchange as "(exch TILES)",
// a pass as "pass"), as a play of player 0's rack, and encodes it into
// `opening`. Returns false for a play that is malformed or not legal on the
// empty board with that rack; move validation may have pushed its own error
// to `error_stack`, which the caller resets or adds to.
bool opening_game_encode_play(const OpeningGame *opening_game, const char *play,
                              OpeningMove *opening, ErrorStack *error_stack);

#endif
