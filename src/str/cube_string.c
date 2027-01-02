#include "cube_string.h"

#include "../ent/cube.h"
#include "../ent/cube_result.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../util/string_util.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

static const char *get_plural_suffix(const int number) {
  return number == 1 ? "" : "s";
}

// Adds the score of the match the game is part of, if any: before the game, or
// with the game counted once it is over.
static void string_builder_add_match(StringBuilder *sb, const Game *game,
                                     const GameHistory *history) {
  CubeMatch match = *game_history_get_cube_match(history);
  if (match.target == CUBE_MATCH_OFF) {
    return;
  }
  int points = 0;
  const bool is_over = cube_result_get_p0_points(game, history, &points);
  const bool is_crawford_game = cube_match_is_crawford_game(&match);
  if (is_over) {
    cube_match_add_points(&match, points);
  }
  string_builder_add_formatted_string(sb, "Match to %d: ", match.target);
  const int winner_index = cube_match_get_winner(&match);
  if (winner_index != CUBE_NO_PLAYER) {
    string_builder_add_formatted_string(
        sb, "%s wins the match.\n",
        game_history_player_get_name(history, winner_index));
  } else if (match.p0_score == 0) {
    string_builder_add_string(sb, "tied\n");
  } else {
    string_builder_add_formatted_string(
        sb, "%s leads by %d\n",
        game_history_player_get_name(history, match.p0_score > 0 ? 0 : 1),
        abs(match.p0_score));
  }
  if (is_crawford_game && !is_over) {
    string_builder_add_string(sb, "This is the Crawford game: no doubling.\n");
  }
}

static void string_builder_add_cube_state(StringBuilder *sb, const Game *game,
                                          const GameHistory *history,
                                          const Cube *cube) {
  const char *doubler_name = NULL;
  const char *answerer_name = NULL;
  if (cube->doubler_index != CUBE_NO_PLAYER) {
    doubler_name = game_history_player_get_name(history, cube->doubler_index);
    answerer_name =
        game_history_player_get_name(history, 1 - cube->doubler_index);
  }
  switch (cube->offer) {
  case CUBE_OFFER_PENDING:
    string_builder_add_formatted_string(
        sb, "Cube: %s doubles to %d. Waiting for %s to accept or decline...\n",
        doubler_name, cube_get_offered_value(cube), answerer_name);
    return;
  case CUBE_OFFER_ACCEPTED:
    string_builder_add_formatted_string(
        sb, "Cube: %d, accepted and held by %s. %s to play.\n", cube->value,
        answerer_name, doubler_name);
    return;
  case CUBE_OFFER_DECLINED:
    string_builder_add_formatted_string(
        sb, "Cube: %s declines the double to %d. %s wins %d point%s.\n",
        answerer_name, cube_get_offered_value(cube), doubler_name, cube->value,
        get_plural_suffix(cube->value));
    return;
  case CUBE_OFFER_NONE:
    break;
  }
  int points = 0;
  if (cube_result_get_p0_points(game, history, &points)) {
    if (points == 0) {
      string_builder_add_string(sb, "Cube: the game is tied, for 0 points.\n");
      return;
    }
    string_builder_add_formatted_string(
        sb, "Cube: %s wins %d point%s.\n",
        game_history_player_get_name(history, points > 0 ? 0 : 1), cube->value,
        get_plural_suffix(cube->value));
    return;
  }
  if (cube->holder_index == CUBE_NO_PLAYER) {
    string_builder_add_formatted_string(
        sb, "Cube: %d, in the middle (limit %d)\n", cube->value, cube->limit);
    return;
  }
  string_builder_add_formatted_string(
      sb, "Cube: %d, held by %s (limit %d)\n", cube->value,
      game_history_player_get_name(history, cube->holder_index), cube->limit);
}

void string_builder_add_cube(StringBuilder *sb, const Game *game,
                             const GameHistory *history) {
  Cube cube;
  game_history_get_cube(history, &cube);
  if (!cube_is_used(&cube)) {
    return;
  }
  string_builder_add_cube_state(sb, game, history, &cube);
  string_builder_add_match(sb, game, history);
}
