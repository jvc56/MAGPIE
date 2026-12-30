#include "cube_string.h"

#include "../ent/cube.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/player.h"
#include "../util/string_util.h"
#include <stdbool.h>
#include <stddef.h>

static const char *get_plural_suffix(const int number) {
  return number == 1 ? "" : "s";
}

void string_builder_add_cube(StringBuilder *sb, const Game *game,
                             const GameHistory *history) {
  Cube cube;
  game_history_get_cube(history, &cube);
  if (!cube_is_used(&cube)) {
    return;
  }
  const char *doubler_name = NULL;
  const char *answerer_name = NULL;
  if (cube.doubler_index != CUBE_NO_PLAYER) {
    doubler_name = game_history_player_get_name(history, cube.doubler_index);
    answerer_name =
        game_history_player_get_name(history, 1 - cube.doubler_index);
  }
  switch (cube.offer) {
  case CUBE_OFFER_PENDING:
    string_builder_add_formatted_string(
        sb, "Cube: %s doubles to %d. Waiting for %s to accept or decline...\n",
        doubler_name, cube_get_offered_value(&cube), answerer_name);
    return;
  case CUBE_OFFER_ACCEPTED:
    string_builder_add_formatted_string(
        sb, "Cube: %d, accepted and held by %s. %s to play.\n", cube.value,
        answerer_name, doubler_name);
    return;
  case CUBE_OFFER_DECLINED:
    string_builder_add_formatted_string(
        sb, "Cube: %s declines the double to %d. %s wins %d point%s.\n",
        answerer_name, cube_get_offered_value(&cube), doubler_name, cube.value,
        get_plural_suffix(cube.value));
    return;
  case CUBE_OFFER_NONE:
    break;
  }
  const bool is_over =
      game_over(game) &&
      !game_history_get_waiting_for_final_pass_or_challenge(history) &&
      game_history_get_num_played_events(history) ==
          game_history_get_num_events(history);
  if (is_over) {
    const Equity spread = player_get_score(game_get_player(game, 0)) -
                          player_get_score(game_get_player(game, 1));
    const int points = cube_get_points(&cube, 0, spread);
    if (points == 0) {
      string_builder_add_string(sb, "Cube: the game is tied, for 0 points.\n");
      return;
    }
    string_builder_add_formatted_string(
        sb, "Cube: %s wins %d point%s.\n",
        game_history_player_get_name(history, points > 0 ? 0 : 1), cube.value,
        get_plural_suffix(cube.value));
    return;
  }
  if (cube.holder_index == CUBE_NO_PLAYER) {
    string_builder_add_formatted_string(
        sb, "Cube: %d, in the middle (limit %d)\n", cube.value, cube.limit);
    return;
  }
  string_builder_add_formatted_string(
      sb, "Cube: %d, held by %s (limit %d)\n", cube.value,
      game_history_player_get_name(history, cube.holder_index), cube.limit);
}
