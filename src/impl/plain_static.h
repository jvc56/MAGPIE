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

// How far move is behind the best of move_list by plain static equity, in
// points, and 0 if it is ahead. plain_game and move_list are from
// plain_static_generate. A move outside the list, as a phony or one past the
// list's capacity is, is priced as the list would price it. So is a pass, whose
// equity in the list is a sentinel: it scores nothing and keeps the whole rack.
// When the list has no move but a pass, nothing is behind, and the gap is 0. On
// an empty board whose vertical openings transpose (opening), a move transposed
// from one in the list counts as that move.
double plain_static_gap(const Game *plain_game, const MoveList *move_list,
                        const Move *move, bool opening);

#endif
