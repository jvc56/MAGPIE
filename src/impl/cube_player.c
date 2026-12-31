#include "cube_player.h"

#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bag.h"
#include "../ent/cube.h"
#include "../ent/cube_strategy.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/klv.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/xoshiro.h"
#include "../util/io_util.h"
#include "gameplay.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

// Mixed into the seed. A game's bag is often shuffled from the same seed, and
// the decisions must not follow the tiles to come.
#define CUBE_PLAYER_SEED_SALT UINT64_C(0x6375626520706c79)

struct CubePlayer {
  cube_style_t style;
  MoveList *move_list;
  XoshiroPRNG *prng;
};

CubePlayer *cube_player_create(const cube_style_t style, const uint64_t seed) {
  CubePlayer *cube_player = (CubePlayer *)malloc_or_die(sizeof(CubePlayer));
  cube_player->style = style;
  cube_player->move_list = move_list_create(1);
  cube_player->prng = prng_create(seed ^ CUBE_PLAYER_SEED_SALT);
  return cube_player;
}

void cube_player_destroy(CubePlayer *cube_player) {
  if (cube_player == NULL) {
    return;
  }
  move_list_destroy(cube_player->move_list);
  prng_destroy(cube_player->prng);
  free(cube_player);
}

bool cube_player_knows_racks(const Game *game) {
  return game_get_real_bag_size(game) == 0;
}

// Sets is_yes from the probability.
static void cube_player_draw(CubePlayer *cube_player, CubeDecision *decision) {
  const double draw =
      (double)prng_next(cube_player->prng) / (double)XOSHIRO_MAX;
  decision->is_yes = draw < decision->probability;
}

CubeStrategyRack cube_player_get_strategy_rack(const KLV *klv, const Rack *rack,
                                               const Move *best_move) {
  CubeStrategyRack strategy_rack = {
      .num_blanks = rack_get_letter(rack, BLANK_MACHINE_LETTER)};
  if (move_get_type(best_move) == GAME_EVENT_PASS) {
    // The equity of a pass is no number of points.
    strategy_rack.leave_value = CUBE_STRATEGY_PASS_LEAVE_VALUE;
    return strategy_rack;
  }
  strategy_rack.score = equity_to_double(move_get_score(best_move));
  // Not the rest of the play's equity, which depends on the player's settings:
  // it may count what the play opens, or the end of the game.
  Rack leave;
  rack_copy(&leave, rack);
  strategy_rack.leave_value =
      equity_to_double(get_leave_value_for_move(klv, best_move, &leave));
  strategy_rack.is_bingo =
      move_get_type(best_move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
      move_get_tiles_played(best_move) == RACK_SIZE;
  return strategy_rack;
}

// What the strategy sees of player_index's rack.
static CubeStrategyRack cube_player_get_rack(const CubePlayer *cube_player,
                                             Game *game,
                                             const int player_index) {
  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, player_index);
  const Rack *rack = player_get_rack(player);
  game_set_player_on_turn_index(game, player_index);
  const Move *move = get_top_equity_move(game, cube_player->move_list);
  game_set_player_on_turn_index(game, player_on_turn_index);
  return cube_player_get_strategy_rack(player_get_klv(player), rack, move);
}

static double cube_player_get_lead(const Game *game) {
  const int player_index = game_get_player_on_turn_index(game);
  return equity_to_double(
      player_get_score(game_get_player(game, player_index)) -
      player_get_score(game_get_player(game, 1 - player_index)));
}

// The final score of the player on turn less the opponent's if both make their
// best static plays, once the players know each other's racks.
static double cube_player_play_out(const CubePlayer *cube_player,
                                   const Game *game) {
  Game *final_game = game_duplicate(game);
  const int doubler_index = game_get_player_on_turn_index(game);
  // A rack that isn't filled in is what is left of the tiles.
  if (bag_get_letters(game_get_bag(final_game)) > 0) {
    draw_to_full_rack(final_game, doubler_index);
    draw_to_full_rack(final_game, 1 - doubler_index);
  }
  while (!game_over(final_game)) {
    play_move(get_top_equity_move(final_game, cube_player->move_list),
              final_game, NULL);
  }
  const double spread = equity_to_double(
      player_get_score(game_get_player(final_game, doubler_index)) -
      player_get_score(game_get_player(final_game, 1 - doubler_index)));
  game_destroy(final_game);
  return spread;
}

static void cube_player_set_known_result(const double doubler_spread,
                                         const bool is_yes,
                                         CubeDecision *decision) {
  double result = 0.5;
  if (doubler_spread != 0.0) {
    result = doubler_spread > 0.0 ? 1.0 : 0.0;
  }
  *decision = (CubeDecision){.is_yes = is_yes,
                             .probability = is_yes ? 1.0 : 0.0,
                             .public_win_chance = result,
                             .win_chance = result};
}

void cube_player_decide_double_from_spread(const CubePlayer *cube_player,
                                           const double doubler_spread,
                                           CubeDecision *decision) {
  cube_player_set_known_result(
      doubler_spread,
      cube_player->style == CUBE_STYLE_MIXED && doubler_spread > 0.0, decision);
}

void cube_player_decide_accept_from_spread(const double doubler_spread,
                                           CubeDecision *decision) {
  cube_player_set_known_result(doubler_spread, doubler_spread <= 0.0, decision);
}

void cube_player_decide_double(CubePlayer *cube_player, Game *game,
                               const Cube *cube, CubeDecision *decision) {
  if (cube_player_knows_racks(game)) {
    cube_player_decide_double_from_spread(
        cube_player, cube_player_play_out(cube_player, game), decision);
    return;
  }
  const double lead = cube_player_get_lead(game);
  const int bag_letters = game_get_real_bag_size(game);
  const CubeStrategyRack rack = cube_player_get_rack(
      cube_player, game, game_get_player_on_turn_index(game));
  *decision =
      (CubeDecision){.public_win_chance =
                         cube_strategy_get_public_win_chance(lead, bag_letters),
                     .win_chance = cube_strategy_get_doubler_win_chance(
                         lead, bag_letters, &rack)};
  if (cube_player->style == CUBE_STYLE_NEVER_DOUBLES) {
    return;
  }
  decision->probability = cube_strategy_get_double_probability(
      cube->holder_index != CUBE_NO_PLAYER, bag_letters,
      decision->public_win_chance, decision->win_chance);
  cube_player_draw(cube_player, decision);
}

void cube_player_decide_accept(CubePlayer *cube_player, Game *game,
                               const Cube *cube, CubeDecision *decision) {
  if (cube_player_knows_racks(game)) {
    cube_player_decide_accept_from_spread(
        cube_player_play_out(cube_player, game), decision);
    return;
  }
  const double lead = cube_player_get_lead(game);
  const int bag_letters = game_get_real_bag_size(game);
  const CubeStrategyRack rack = cube_player_get_rack(
      cube_player, game, 1 - game_get_player_on_turn_index(game));
  *decision =
      (CubeDecision){.public_win_chance =
                         cube_strategy_get_public_win_chance(lead, bag_letters),
                     .win_chance = cube_strategy_get_win_chance_against(
                         lead, bag_letters, &rack)};
  decision->probability = cube_strategy_get_accept_probability(
      cube->holder_index != CUBE_NO_PLAYER, bag_letters,
      decision->public_win_chance, decision->win_chance);
  cube_player_draw(cube_player, decision);
}
