#ifndef CUBE_STRING_H
#define CUBE_STRING_H

#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../util/string_util.h"

// Adds a line about the doubling cube at the position the history is at: the
// cube's value and who holds it, a double that waits for an answer or for the
// doubler's play, or once the game is over what it was worth. In a match, adds
// a line with its score. Adds nothing for a game without a cube.
void string_builder_add_cube(StringBuilder *sb, const Game *game,
                             const GameHistory *history);

#endif
