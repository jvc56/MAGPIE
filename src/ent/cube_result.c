#include "cube_result.h"

#include "cube.h"
#include "equity.h"
#include "game.h"
#include "game_history.h"
#include "player.h"
#include <stdbool.h>

bool cube_result_get_p0_points(const Game *game, const GameHistory *history,
                               int *p0_points) {
  Cube cube;
  game_history_get_cube(history, &cube);
  if (!cube_is_used(&cube)) {
    return false;
  }
  const bool is_over =
      cube.offer == CUBE_OFFER_DECLINED ||
      (game_over(game) &&
       !game_history_get_waiting_for_final_pass_or_challenge(history) &&
       game_history_get_num_played_events(history) ==
           game_history_get_num_events(history));
  if (!is_over) {
    return false;
  }
  const Equity spread = player_get_score(game_get_player(game, 0)) -
                        player_get_score(game_get_player(game, 1));
  *p0_points = cube_get_points(&cube, 0, spread);
  return true;
}
