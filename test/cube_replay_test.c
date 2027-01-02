#include "cube_replay_test.h"

#include "../src/ent/autoplay_results.h"
#include "../src/ent/cube.h"
#include "../src/ent/cube_match_strategy.h"
#include "../src/ent/cube_replay.h"
#include "../src/ent/cube_style.h"
#include "../src/ent/equity.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/config.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // Every way the cube can go is followed, so few turns.
  MAX_FOLLOWED_TURNS = 9,
  NUM_FOLLOWED_GAMES = 200,
  // More than a replay has room for at first.
  NUM_LONG_GAME_TURNS = 200,
};

static void assert_style_loads(const char *style_str, const CubeStyle *style,
                               const char *full_str) {
  ErrorStack *error_stack = error_stack_create();
  CubeStyle loaded_style = {.type = CUBE_STYLE_MIXED};
  cube_style_load(style_str, &loaded_style, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(cube_styles_are_equal(&loaded_style, style));
  error_stack_destroy(error_stack);
  StringBuilder *sb = string_builder_create();
  string_builder_add_cube_style(sb, &loaded_style);
  assert_strings_equal(string_builder_peek(sb), full_str);
  string_builder_destroy(sb);
}

static void assert_style_list_fails(const char *styles_str) {
  ErrorStack *error_stack = error_stack_create();
  CubeStyleList style_list = {.num_styles = 0};
  cube_style_list_load(styles_str, &style_list, error_stack);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CUBE_PLAYER);
  assert(style_list.num_styles == 0);
  error_stack_destroy(error_stack);
}

static void test_cube_styles(void) {
  assert_style_loads("mixed", &(CubeStyle){.type = CUBE_STYLE_MIXED}, "mixed");
  assert_style_loads("N", &(CubeStyle){.type = CUBE_STYLE_NEVER_DOUBLES},
                     "never");
  const CubeStyle fixed_style = {
      .type = CUBE_STYLE_FIXED_POINTS, .double_from = 70, .accept_to = 78};
  assert_style_loads("70/78", &fixed_style, "70/78");
  assert_style_loads("0/100",
                     &(CubeStyle){.type = CUBE_STYLE_FIXED_POINTS,
                                  .double_from = 0,
                                  .accept_to = 100},
                     "0/100");
  const char *const bad_lists[] = {"sometimes",
                                   "70",
                                   "70/",
                                   "/78",
                                   "70/101",
                                   "-1/50",
                                   "70/78/9",
                                   "mixed,",
                                   "7.5/80",
                                   "mixed,m",
                                   "",
                                   "70/78,mixed,70/78",
                                   "1/1,2/2,3/3,4/4,5/5,6/6,7/7,8/8,9/9"};
  for (size_t list_idx = 0; list_idx < sizeof(bad_lists) / sizeof(bad_lists[0]);
       list_idx++) {
    assert_style_list_fails(bad_lists[list_idx]);
  }

  CubeChances chances = {.bag_letters = 30,
                         .public_win_chance = 0.5,
                         .doubler_win_chance = 0.75,
                         .answerer_win_chance = 0.75};
  assert(cube_style_get_double_probability(&fixed_style, false, NULL,
                                           &chances) == 1.0);
  assert(cube_style_get_accept_probability(&fixed_style, false, NULL,
                                           &chances) == 1.0);
  chances.doubler_win_chance = 0.69;
  chances.answerer_win_chance = 0.79;
  assert(cube_style_get_double_probability(&fixed_style, true, NULL,
                                           &chances) == 0.0);
  assert(cube_style_get_accept_probability(&fixed_style, true, NULL,
                                           &chances) == 0.0);
  // With the bag empty only the result counts, and a tie is worth accepting.
  chances = (CubeChances){.bag_letters = 0,
                          .public_win_chance = 0.5,
                          .doubler_win_chance = 0.5,
                          .answerer_win_chance = 0.5};
  const CubeStyle eager_style = {
      .type = CUBE_STYLE_FIXED_POINTS, .double_from = 0, .accept_to = 0};
  assert(cube_style_get_double_probability(&eager_style, false, NULL,
                                           &chances) == 0.0);
  assert(cube_style_get_accept_probability(&eager_style, false, NULL,
                                           &chances) == 1.0);
}

typedef struct FollowedGame {
  CubeStyleList style_list;
  int style_indices[2];
  int num_turns;
  int player_indices[MAX_FOLLOWED_TURNS];
  CubeChances chances[MAX_FOLLOWED_TURNS];
  double p0_spread;
  // NULL without a match.
  const CubeMatchStrategy *match_strategy;
} FollowedGame;

// Adds up every way the rest of the game can go, by the rules of cube.h.
static void follow_game(const FollowedGame *followed_game, const int turn_idx,
                        const Cube *cube, const double chance,
                        CubeReplayOutcome *outcome) {
  if (chance == 0.0) {
    return;
  }
  if (turn_idx == followed_game->num_turns ||
      cube->offer == CUBE_OFFER_DECLINED) {
    int stake_idx = 0;
    while ((1 << stake_idx) < cube->value) {
      stake_idx++;
    }
    outcome->stakes[stake_idx] += chance;
    const int p0_points =
        cube_get_points(cube, 0, double_to_equity(followed_game->p0_spread));
    outcome->p0_points += chance * p0_points;
    if (followed_game->match_strategy != NULL) {
      CubeMatch match = cube->match;
      cube_match_add_points(&match, p0_points);
      outcome->p0_match_win_chance +=
          chance * cube_match_strategy_get_win_chance(
                       followed_game->match_strategy, &match, 0);
    }
    outcome->declined += cube->offer == CUBE_OFFER_DECLINED ? chance : 0.0;
    return;
  }
  const int player_index = followed_game->player_indices[turn_idx];
  const CubeChances *chances = &followed_game->chances[turn_idx];
  const bool is_redouble = cube->holder_index != CUBE_NO_PLAYER;
  double doubled = 0.0;
  if (cube_get_double_status(cube, player_index) == CUBE_DOUBLE_ALLOWED) {
    const int *style_indices = followed_game->style_indices;
    const CubeStyle *styles = followed_game->style_list.styles;
    CubeMatchDouble match_double;
    const CubeMatchDouble *match_double_or_null = NULL;
    if (followed_game->match_strategy != NULL) {
      int stake_idx = 0;
      while ((1 << stake_idx) < cube->value) {
        stake_idx++;
      }
      cube_match_strategy_get_double(followed_game->match_strategy,
                                     &cube->match, player_index, stake_idx,
                                     chances->bag_letters, &match_double);
      match_double_or_null = &match_double;
    }
    doubled = cube_style_get_double_probability(
        &styles[style_indices[player_index]], is_redouble, match_double_or_null,
        chances);
    const double accepted = cube_style_get_accept_probability(
        &styles[style_indices[1 - player_index]], is_redouble,
        match_double_or_null, chances);
    outcome->num_doubles[player_index] += chance * doubled;
    outcome->num_accepted[player_index] += chance * doubled * accepted;
    Cube accepted_cube = *cube;
    cube_double(&accepted_cube, player_index);
    Cube declined_cube = accepted_cube;
    cube_accept(&accepted_cube);
    cube_finish_turn(&accepted_cube);
    cube_decline(&declined_cube);
    follow_game(followed_game, turn_idx + 1, &accepted_cube,
                chance * doubled * accepted, outcome);
    follow_game(followed_game, turn_idx + 1, &declined_cube,
                chance * doubled * (1.0 - accepted), outcome);
  }
  follow_game(followed_game, turn_idx + 1, cube, chance * (1.0 - doubled),
              outcome);
}

static double draw_chance(XoshiroPRNG *prng) {
  return (double)prng_get_random_number(prng, 1001) / 1000.0;
}

// In games at the score of match, whose target may be CUBE_MATCH_OFF.
static void test_cube_replay_outcomes(const CubeMatch *match) {
  CubeStyleList style_list = {.num_styles = 0};
  ErrorStack *error_stack = error_stack_create();
  cube_style_list_load("mixed,points,55/90,0/100", &style_list, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  XoshiroPRNG *prng = prng_create(11);
  const bool is_match = match->target != CUBE_MATCH_OFF;
  CubeMatchStrategy *match_strategy =
      is_match ? cube_match_strategy_create(match, 64) : NULL;
  CubeReplay *cube_replay =
      cube_replay_create(&style_list, match, match_strategy);
  double most_doubles = 0.0;
  for (int game_idx = 0; game_idx < NUM_FOLLOWED_GAMES; game_idx++) {
    FollowedGame followed_game = {
        .style_list = style_list,
        .match_strategy = match_strategy,
        .num_turns = (int)prng_get_random_number(prng, MAX_FOLLOWED_TURNS + 1),
        .p0_spread = (double)prng_get_random_number(prng, 3) - 1.0};
    cube_replay_reset(cube_replay);
    for (int turn_idx = 0; turn_idx < followed_game.num_turns; turn_idx++) {
      // Mostly in turn, but nothing depends on that.
      const int player_index =
          (turn_idx + (prng_get_random_number(prng, 8) == 0 ? 1 : 0)) % 2;
      const CubeChances chances = {
          .bag_letters = 1 + (int)prng_get_random_number(prng, 86),
          .public_win_chance = draw_chance(prng),
          .doubler_win_chance = draw_chance(prng),
          .answerer_win_chance = draw_chance(prng)};
      followed_game.player_indices[turn_idx] = player_index;
      followed_game.chances[turn_idx] = chances;
      cube_replay_add_turn(cube_replay, player_index, &chances);
    }
    const int cube_limit = 1 << (1 + (int)prng_get_random_number(prng, 6));
    for (int pair_idx = 0; pair_idx < 16; pair_idx++) {
      followed_game.style_indices[0] = pair_idx / 4;
      followed_game.style_indices[1] = pair_idx % 4;
      CubeReplayOutcome expected;
      memset(&expected, 0, sizeof(expected));
      Cube cube;
      cube_reset(&cube, cube_limit);
      cube.match = *match;
      follow_game(&followed_game, 0, &cube, 1.0, &expected);
      CubeReplayOutcome outcome;
      cube_replay_get_outcome(cube_replay, cube_limit,
                              followed_game.style_indices,
                              followed_game.p0_spread, &outcome);
      assert(fabs(outcome.p0_points - expected.p0_points) < 1e-9);
      assert(fabs(outcome.p0_match_win_chance - expected.p0_match_win_chance) <
             1e-9);
      assert(fabs(outcome.declined - expected.declined) < 1e-9);
      for (int player_index = 0; player_index < 2; player_index++) {
        assert(fabs(outcome.num_doubles[player_index] -
                    expected.num_doubles[player_index]) < 1e-9);
        assert(fabs(outcome.num_accepted[player_index] -
                    expected.num_accepted[player_index]) < 1e-9);
        most_doubles = fmax(most_doubles, outcome.num_accepted[player_index]);
      }
      for (int stake_idx = 0; stake_idx < CUBE_REPLAY_NUM_STAKES; stake_idx++) {
        assert(fabs(outcome.stakes[stake_idx] - expected.stakes[stake_idx]) <
               1e-9);
      }
    }
  }
  // The games did have redoubles.
  if (cube_match_is_crawford_game(match)) {
    assert(most_doubles == 0.0);
  } else {
    assert(most_doubles > 1.5);
  }

  // The eager players double on every turn that lets them, up to the limit.
  cube_replay_reset(cube_replay);
  const CubeChances even_chances = {.bag_letters = 50,
                                    .public_win_chance = 0.5,
                                    .doubler_win_chance = 0.5,
                                    .answerer_win_chance = 0.5};
  for (int turn_idx = 0; turn_idx < NUM_LONG_GAME_TURNS; turn_idx++) {
    cube_replay_add_turn(cube_replay, turn_idx % 2, &even_chances);
  }
  CubeReplayOutcome outcome;
  cube_replay_get_outcome(cube_replay, CUBE_MAX_LIMIT, (int[2]){3, 3}, -1.0,
                          &outcome);
  const bool may_double = !cube_match_is_crawford_game(match);
  assert(outcome.p0_points == (may_double ? -CUBE_MAX_LIMIT : -1));
  assert(outcome.num_accepted[0] + outcome.num_accepted[1] ==
         (may_double ? CUBE_REPLAY_NUM_STAKES - 1 : 0));
  cube_replay_destroy(cube_replay);
  cube_match_strategy_destroy(match_strategy);
  prng_destroy(prng);
}

static char *run_autoplay(Config *config, const char *cmd) {
  load_and_exec_config_or_die(config, cmd);
  return autoplay_results_to_string(config_get_autoplay_results(config),
                                    /*human_readable=*/false,
                                    /*show_divergent=*/false);
}

// The number in the given place of the line that starts with prefix.
static double get_number(const char *results_str, const char *prefix,
                         const int field_idx) {
  const char *line = strstr(results_str, prefix);
  assert(line);
  StringSplitter *fields = split_string_by_whitespace(line, true);
  ErrorStack *error_stack = error_stack_create();
  const double number = string_to_double(
      string_splitter_get_item(fields, field_idx), error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  string_splitter_destroy(fields);
  return number;
}

static void test_cube_styles_recorder(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 best -r2 best -numplays 1 "
      "-threads 4 -cube 64 -gp false");
  char *replay_str = run_autoplay(
      config, "autoplay cubestyles 300 -seed 3 -cubestyles 70/78,85/62");

  // These players leave nothing to chance, so games with a cube come out the
  // same: from both seats, and with each against itself.
  char *live_str =
      run_autoplay(config, "autoplay games 300 -seed 3 -cubeplayer1 70/78 "
                           "-cubeplayer2 85/62");
  char *swapped_live_str =
      run_autoplay(config, "autoplay games 300 -seed 3 -cubeplayer1 85/62 "
                           "-cubeplayer2 70/78");
  const double live_points = (get_number(live_str, "cube 64", 2) -
                              get_number(swapped_live_str, "cube 64", 2)) /
                             2.0;
  assert(live_points != 0.0);
  assert(fabs(get_number(replay_str, "cubepair 70/78 85/62", 3) - live_points) <
         2e-6);
  free(live_str);
  free(swapped_live_str);
  live_str =
      run_autoplay(config, "autoplay games 300 -seed 3 -cubeplayer 70/78");
  assert(fabs(get_number(replay_str, "cubeself 70/78", 2) * 300.0 -
              get_number(live_str, "cube 64", 4) -
              get_number(live_str, "cube 64", 5)) < 1e-3);
  assert(fabs(get_number(replay_str, "cubeself 70/78", 3) * 300.0 -
              get_number(live_str, "cube 64", 6) -
              get_number(live_str, "cube 64", 7)) < 1e-3);
  assert(fabs(get_number(replay_str, "cubeself 70/78", 4) * 300.0 -
              get_number(live_str, "cube 64", 8)) < 1e-3);
  free(live_str);
  free(replay_str);

  // Neither the number of threads, nor the order of the players, nor the
  // recorder beside it makes a difference.
  replay_str = run_autoplay(
      config,
      "autoplay cubestyles 40 -seed 5 -cubestyles mixed,never -threads 1");
  char *other_replay_str = run_autoplay(
      config, "autoplay games,cubestyles 40 -seed 5 -cubestyles never,mixed "
              "-threads 3");
  assert(get_number(replay_str, "cubepair mixed never", 3) ==
         -get_number(other_replay_str, "cubepair never mixed", 3));
  assert(get_number(replay_str, "cubepair mixed never", 4) > 0.0);
  assert(get_number(replay_str, "cubeself never", 2) == 0.0);
  assert(get_number(replay_str, "cubeself never", 5) == 1.0);
  // The games themselves had no cube.
  assert(!strstr(other_replay_str, "cube 64"));
  free(replay_str);
  free(other_replay_str);
  char *human_readable_str = autoplay_results_to_string(
      config_get_autoplay_results(config), /*human_readable=*/true,
      /*show_divergent=*/false);
  assert(strstr(human_readable_str, "Doubling cube players over 40 games"));
  assert(strstr(human_readable_str, "Each against itself"));
  free(human_readable_str);

  assert_config_exec_status(config, "autoplay cubestyles 10 -cube 0",
                            ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);
  assert_config_exec_status(config, "autoplay cubestyles 10 -cube 64 -gp true",
                            ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);
  assert_config_exec_status(config, "set -cubestyles mixed,mixed",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CUBE_PLAYER);
  config_destroy(config);
}

void test_cube_replay(void) {
  test_cube_styles();
  test_cube_replay_outcomes(&(CubeMatch){.target = CUBE_MATCH_OFF});
  test_cube_replay_outcomes(&(CubeMatch){.target = 5, .p0_score = -2});
  test_cube_replay_outcomes(&(CubeMatch){.target = 3, .p0_score = 2});
  // Before, in and after the Crawford game.
  test_cube_replay_outcomes(&(CubeMatch){
      .target = 4, .p0_score = 2, .crawford = CUBE_CRAWFORD_AHEAD});
  test_cube_replay_outcomes(&(CubeMatch){
      .target = 4, .p0_score = -3, .crawford = CUBE_CRAWFORD_AHEAD});
  test_cube_replay_outcomes(&(CubeMatch){
      .target = 4, .p0_score = -3, .crawford = CUBE_CRAWFORD_PLAYED});
  test_cube_styles_recorder();
}
