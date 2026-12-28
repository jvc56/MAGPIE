#ifndef PLAIN_STATIC_H
#define PLAIN_STATIC_H

#include "../ent/game.h"
#include "../ent/move.h"
#include <stdbool.h>

// Fills move_list with every move of the player on turn in game, by plain
// static equity: score and leave, without PAT, the pool shift or pre-endgame
// adjustments. plain_game is a game of the same configuration as game, which
// this overwrites with game and then changes.
void plain_static_generate(const Game *game, Game *plain_game,
                           MoveList *move_list);

// How far move is behind the best of move_list (from plain_static_generate)
// by plain static equity, in points. A move outside the list is at least as
// far behind as its last move, which is the gap given then. On an empty
// board whose vertical openings transpose (opening), a move transposed
// from one in the list counts as that move.
double plain_static_gap(const MoveList *move_list, const Move *move,
                        bool opening);

#endif
