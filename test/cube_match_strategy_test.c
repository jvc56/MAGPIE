#include "cube_match_strategy_test.h"

#include "../src/ent/autoplay_results.h"
#include "../src/ent/cube.h"
#include "../src/ent/cube_match_strategy.h"
#include "../src/ent/cube_strategy.h"
#include "../src/impl/config.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum { HIGH_LIMIT = 128 };

static void assert_near(const double value, const double expected,
                        const double tolerance) {
  assert(fabs(value - expected) < tolerance);
}

static void test_cube_match_win_chances(void) {
  // The strategy works these out from the chances of the other scores, which
  // come from solving all of them together: so the chances must be their own
  // solution. Those for a match to 20 come from the formula for long matches.
  const struct {
    int target;
    int points_needed;
    double win_chance;
  } solved_chances[] = {{1, 1, 0.5},      {2, 1, 0.66667},   {3, 1, 0.75001},
                        {3, 2, 0.63045},  {5, 1, 0.83298},   {5, 4, 0.58576},
                        {12, 3, 0.84528}, {12, 11, 0.53822}, {20, 1, 0.95197},
                        {20, 2, 0.93105}, {20, 5, 0.85604},  {20, 17, 0.57107}};
  for (size_t chance_idx = 0;
       chance_idx < sizeof(solved_chances) / sizeof(solved_chances[0]);
       chance_idx++) {
    const int target = solved_chances[chance_idx].target;
    const int points_needed = solved_chances[chance_idx].points_needed;
    CubeMatchStrategy *match_strategy =
        cube_match_strategy_create(target, HIGH_LIMIT);
    assert(cube_match_strategy_get_target(match_strategy) == target);
    assert_near(
        cube_match_strategy_get_win_chance(match_strategy, points_needed),
        solved_chances[chance_idx].win_chance, 2e-4);
    double previous_win_chance = 1.0;
    assert(cube_match_strategy_get_win_chance(match_strategy, 0) == 1.0);
    assert(cube_match_strategy_get_win_chance(match_strategy, -5) == 1.0);
    for (int need = 1; need < 2 * target; need++) {
      const double win_chance =
          cube_match_strategy_get_win_chance(match_strategy, need);
      assert(win_chance < previous_win_chance);
      assert_near(win_chance + cube_match_strategy_get_win_chance(
                                   match_strategy, 2 * target - need),
                  1.0, 1e-9);
      previous_win_chance = win_chance;
    }
    assert(cube_match_strategy_get_win_chance(match_strategy, 2 * target) ==
           0.0);
    assert(cube_match_strategy_get_win_chance(match_strategy, 2 * target + 5) ==
           0.0);
    cube_match_strategy_destroy(match_strategy);
  }
}

static void test_cube_match_doubles(void) {
  CubeMatchStrategy *match_strategy =
      cube_match_strategy_create(10, HIGH_LIMIT);
  CubeMatchDouble match_double;
  for (int bag_letters = 1; bag_letters <= 86; bag_letters++) {
    // A player whose win of the stake is enough never doubles, and one whose
    // loss of it loses the match always does.
    cube_match_strategy_get_double(match_strategy, 1, 0, bag_letters,
                                   &match_double);
    assert(match_double.type == CUBE_MATCH_DOUBLE_NEVER);
    assert(cube_match_double_get_double_probability(&match_double, 0.8, 0.8) ==
           0.0);
    // If they do after all, the other has nothing to lose by accepting.
    assert(cube_match_double_get_accept_probability(&match_double, 0.99,
                                                    0.99) == 1.0);
    cube_match_strategy_get_double(match_strategy, 4, 2, bag_letters,
                                   &match_double);
    assert(match_double.type == CUBE_MATCH_DOUBLE_NEVER);
    cube_match_strategy_get_double(match_strategy, 19, 0, bag_letters,
                                   &match_double);
    assert(match_double.type == CUBE_MATCH_DOUBLE_ALWAYS);
    assert(cube_match_double_get_double_probability(&match_double, 0.1, 0.1) ==
           1.0);
    // Such a double says nothing, so the answer goes by the rack alone.
    assert(cube_match_double_get_accept_probability(&match_double, 0.9, 0.3) ==
           1.0);
    assert(cube_match_double_get_accept_probability(&match_double, 0.3, 0.97) ==
           0.0);
    // No stake beyond the model's can matter.
    cube_match_strategy_get_double(match_strategy, 19, 12, bag_letters,
                                   &match_double);
    assert(match_double.type == CUBE_MATCH_DOUBLE_NEVER);
  }
  // Winning a stake of 2 is the match to one who needs 2 points, and once the
  // other holds the cube there they redouble for nothing. So the double comes
  // earlier than for points, and is declined earlier. One who needs 3 points
  // gains less than twice as much from a stake of 2, and doubles later.
  cube_match_strategy_get_double(match_strategy, 2, 0, 40, &match_double);
  assert(match_double.type == CUBE_MATCH_DOUBLE_BY_CHANCE);
  assert(match_double.double_from < match_double.points_double_from);
  assert(match_double.accept_to < match_double.points_accept_to);
  cube_match_strategy_get_double(match_strategy, 3, 0, 40, &match_double);
  assert(match_double.type == CUBE_MATCH_DOUBLE_BY_CHANCE);
  assert(match_double.double_from > match_double.points_double_from);
  assert(match_double.accept_to > match_double.points_accept_to);
  assert(cube_match_double_get_double_probability(&match_double, 0.7, 0.75) <=
         cube_strategy_get_double_probability(false, 40, 0.7, 0.75));
  assert(cube_match_double_get_accept_probability(&match_double, 0.8, 0.8) >=
         cube_strategy_get_accept_probability(false, 40, 0.8, 0.8));
  cube_match_strategy_destroy(match_strategy);

  // Far from the end of a long match, points are what counts.
  match_strategy =
      cube_match_strategy_create(CUBE_MATCH_MAX_TARGET, HIGH_LIMIT);
  cube_match_strategy_get_double(match_strategy, CUBE_MATCH_MAX_TARGET, 0, 50,
                                 &match_double);
  assert(match_double.type == CUBE_MATCH_DOUBLE_BY_CHANCE);
  assert_near(match_double.double_from, match_double.points_double_from, 0.05);
  assert_near(match_double.accept_to, match_double.points_accept_to, 0.05);
  const double live_accept_to = match_double.accept_to;
  cube_match_strategy_destroy(match_strategy);

  // A double that is the last there can be gives the other no cube to use, so
  // they can accept less.
  match_strategy = cube_match_strategy_create(CUBE_MATCH_MAX_TARGET, 2);
  cube_match_strategy_get_double(match_strategy, CUBE_MATCH_MAX_TARGET, 0, 50,
                                 &match_double);
  assert(match_double.accept_to < live_accept_to);
  cube_match_strategy_destroy(match_strategy);
}

static char *run_autoplay(Config *config, const char *cmd,
                          const bool human_readable) {
  load_and_exec_config_or_die(config, cmd);
  return autoplay_results_to_string(config_get_autoplay_results(config),
                                    human_readable, /*show_divergent=*/false);
}

// The number in the given place of what follows prefix.
static double get_number(const char *results_str, const char *prefix,
                         const int field_idx) {
  const char *field = strstr(results_str, prefix);
  assert(field);
  field += strlen(prefix);
  for (int skipped_idx = 0; skipped_idx < field_idx; skipped_idx++) {
    field = strchr(field + 1, ' ');
    assert(field);
  }
  return strtod(field, NULL);
}

static void test_cube_match_autoplay(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 best -r2 best -numplays 1 "
      "-threads 4 -gp false -cube 64 -match 1");
  // Nobody doubles in a match to 1, and each game but a tie is a match.
  char *results_str = run_autoplay(config, "autoplay games 100 -seed 3", false);
  assert(get_number(results_str, "cube 64 ", 2) == 0.0);
  assert(get_number(results_str, "cube 64 ", 3) == 0.0);
  const double num_wins = get_number(results_str, "autoplay games ", 1);
  const double num_losses = get_number(results_str, "autoplay games ", 2);
  assert(get_number(results_str, "match 1 0 ", 0) == num_wins);
  assert(get_number(results_str, "match 1 0 ", 1) == num_losses);
  free(results_str);

  // Longer matches take several games, in mirrored pairs too.
  results_str = run_autoplay(
      config, "autoplay games 200 -seed 4 -match 4 -gp true", false);
  const double num_matches = get_number(results_str, "match 4 0 ", 0) +
                             get_number(results_str, "match 4 0 ", 1);
  assert(num_matches > 20.0);
  assert(num_matches < 200.0);
  free(results_str);
  results_str = autoplay_results_to_string(config_get_autoplay_results(config),
                                           /*human_readable=*/true,
                                           /*show_divergent=*/false);
  assert(strstr(results_str, "Matches to 4: "));
  free(results_str);

  // Going by the score wins more matches than ignoring it does, above all when
  // a player needs 1 point, and next to nothing when the match is tied.
  results_str = run_autoplay(config,
                             "autoplay cubestyles 300 -seed 5 -gp false -match "
                             "10 -matchscore 9 -cubestyles mixed,points",
                             false);
  assert(strstr(results_str, "cubestyles 64 300 match 10 9\n"));
  const double gain = get_number(results_str, "cubepair mixed points ", 0);
  const double standard_error =
      get_number(results_str, "cubepair mixed points ", 1);
  assert(gain > 0.01);
  assert(gain > 4.0 * standard_error);
  free(results_str);
  results_str = autoplay_results_to_string(config_get_autoplay_results(config),
                                           /*human_readable=*/true,
                                           /*show_divergent=*/false);
  assert(strstr(results_str, "limit 64, in a match to 10 at +9\n"));
  free(results_str);
  results_str = run_autoplay(
      config, "autoplay cubestyles 300 -seed 5 -matchscore 0", false);
  assert(fabs(get_number(results_str, "cubepair mixed points ", 0)) < 0.01);
  free(results_str);

  // With no cube there is no match.
  results_str =
      run_autoplay(config, "autoplay games 10 -seed 3 -cube 0", false);
  assert(!strstr(results_str, "match"));
  free(results_str);
  config_destroy(config);
}

static void assert_decision(Config *config, const char *cmd,
                            const char *expected_start) {
  ErrorStack *error_stack = error_stack_create();
  char *decision = NULL;
  config_load_command(config, cmd, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(config_run_str_api_command(config, error_stack, &decision));
  assert(error_stack_is_empty(error_stack));
  assert(has_prefix(expected_start, decision));
  free(decision);
  error_stack_destroy(error_stack);
}

static void test_cube_match_choices(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -cube 64 -match 5 -matchscore 4");
  // Player 1 needs a point, so even the best of racks is no reason to double.
  assert_decision(config, "choosecube AEINRS?", "play 0.000 ");
  load_and_exec_config_or_die(config, "set -cubeplayer 1/99");
  assert_decision(config, "choosecube AEINRS?", "double 1.000 ");
  load_and_exec_config_or_die(config, "set -cubeplayer never");
  assert_decision(config, "choosecube AEINRS?", "play 0.000 ");
  // Player 1 has lost the match with any loss, and doubles with any rack.
  load_and_exec_config_or_die(config, "set -cubeplayer mixed -matchscore -4");
  assert_decision(config, "choosecube UUVVIIW", "double 1.000 ");
  load_and_exec_config_or_die(config, "set -cubeplayer points");
  assert_decision(config, "choosecube UUVVIIW", "play ");
  // The other accepts that double, unless their rack says they are losing.
  load_and_exec_config_or_die(config, "set -cubeplayer mixed");
  load_and_exec_config_or_die(config, "rack UUVVIIW");
  load_and_exec_config_or_die(config, "double");
  assert_decision(config, "choosecube AEINRS?", "accept 1.000 ");
  config_destroy(config);
}

void test_cube_match_strategy(void) {
  test_cube_match_win_chances();
  test_cube_match_doubles();
  test_cube_match_choices();
  test_cube_match_autoplay();
}
