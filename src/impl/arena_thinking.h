#ifndef ARENA_THINKING_H
#define ARENA_THINKING_H

// What the play chooser found, as the arena shows it beside a play.

#include "../ent/board.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../util/string_util.h"
#include "play_chooser.h"

// Adds a move in the arena's notation: 8G.S(CAT)TER, ex.AB or pass.
void string_builder_add_arena_move(StringBuilder *sb, const Move *move,
                                   const Board *board,
                                   const LetterDistribution *ld);

// Adds a JSON object of the search behind the chooser's last play, which was
// for the player on turn in `game`: the plays it weighed, the best first, how
// far it got, and what it took the opponent to have kept. The chooser must
// keep its analysis.
void string_builder_add_arena_thinking(StringBuilder *sb,
                                       const PlayChooser *play_chooser,
                                       const Game *game);

#endif
