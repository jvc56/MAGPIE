#ifndef CUBE_RESULT_H
#define CUBE_RESULT_H

#include "game.h"
#include "game_history.h"
#include <stdbool.h>

// Whether game, at the position history is at, is finished and has a doubling
// cube. If so, p0_points is what it is worth to player 0 (see cube_get_points).
bool cube_result_get_p0_points(const Game *game, const GameHistory *history,
                               int *p0_points);

#endif
