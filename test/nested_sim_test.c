#include "nested_sim_test.h"

#include "../src/def/thread_control_defs.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/thread_control.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/nested_sim.h"
#include "../src/util/io_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static char *nested_command(Config *config, const char *cmd,
                            error_code_t expected) {
  ErrorStack *errors = error_stack_create();
  config_load_command(config, cmd, errors);
  assert(error_stack_is_empty(errors));
  char *output = NULL;
  config_run_str_api_command(config, errors, &output);
  assert(error_stack_top(errors) == expected);
  error_stack_destroy(errors);
  return output;
}

static void test_nested_command(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -numplays 2 -savesettings false");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  free(nested_command(config, "nsim", ERROR_STATUS_SIM_NO_MOVES));
  load_and_exec_config_or_die(config, "rack AAADERW");
  load_and_exec_config_or_die(config, "gen");
  free(nested_command(config, "nsim 1 2 3 4",
                      ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS));
  free(nested_command(config, "nsim 0",
                      ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS));
  char *serial = nested_command(config, "nsim 4 16 4 4 -seed 42 -threads 1",
                                ERROR_STATUS_SUCCESS);
  char *parallel = nested_command(
      config, "nsimulate 4 16 4 4 -seed 42 -threads 3", ERROR_STATUS_SUCCESS);
  assert(strstr(serial, "delta_pp\tpaired_se_pp") != NULL);
  assert(strstr(serial, "\t+0.0000\t0.0000\n") != NULL);
  assert(strcmp(serial, parallel) == 0);
  free(serial);
  free(parallel);

  // A sixth consecutive scoreless turn ends the game with equal racks.
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 "
              "AAADERW/AAADERW 20/20 5");
  load_and_exec_config_or_die(config, "addmoves pass");
  char *tie = nested_command(config, "nsim 1", ERROR_STATUS_SUCCESS);
  assert(strstr(tie, "pass\t50.0000\t0.000\t+0.0000\tNA") != NULL);
  free(tie);
  config_destroy(config);
}

static void test_nested_pairing(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -numplays 2 -threads 1 -savesettings false");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AAADERW");
  load_and_exec_config_or_die(config, "gen");
  ErrorStack *errors = error_stack_create();
  config_load_win_pcts(config, errors);
  SimArgs root;
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &root);
  root.seed = 17;
  const NestedSimOptions options = {
      .draws = 3,
      .inner_iterations = 16,
      .leaf_iterations = 6,
      .width = 4,
  };
  char *before = game_get_cgp(root.game, false);
  MoveList *moves = move_list_duplicate(root.move_list);
  assert(move_list_get_count(moves) == 2);
  thread_control_set_status(root.thread_control, THREAD_CONTROL_STATUS_STARTED);
  NestedSimSample *forward = nested_simulate(&root, &options, errors);
  assert(forward && error_stack_is_empty(errors));
  char *after = game_get_cgp(root.game, false);
  assert(strcmp(before, after) == 0);
  free(before);
  free(after);
  for (int idx = 0; idx < 2; idx++) {
    assert(compare_moves_without_equity(move_list_get_move(moves, idx),
                                        move_list_get_move(root.move_list, idx),
                                        true) == -1);
    move_copy(move_list_get_move(moves, idx),
              move_list_get_move(root.move_list, 1 - idx));
  }
  root.move_list = moves;
  root.num_threads = 2;
  NestedSimSample *reverse = nested_simulate(&root, &options, errors);
  assert(reverse && error_stack_is_empty(errors));
  for (int draw = 0; draw < options.draws; draw++) {
    for (int branch = 0; branch < 2; branch++) {
      const int idx = (2 * draw) + branch;
      const int reversed = (2 * draw) + (1 - branch);
      assert(forward[idx].win_probability >= 0 &&
             forward[idx].win_probability <= 1);
      assert(isfinite(forward[idx].spread));
      assert(forward[idx].win_probability == reverse[reversed].win_probability);
      assert(forward[idx].spread == reverse[reversed].spread);
    }
  }
  assert(forward[0].spread != forward[2].spread);
  free(forward);
  free(reverse);
  thread_control_stop(root.thread_control);
  const NestedSimSample *stopped = nested_simulate(&root, &options, errors);
  assert(!stopped && error_stack_is_empty(errors));
  move_list_destroy(moves);
  error_stack_destroy(errors);
  config_destroy(config);
}

// With an empty bag and width one, every choice is the static top move.
// Compare to playing the game out independently, including the starting gap.
static void test_nested_endgame(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -numplays 3 -threads 2 -s1 equity "
                           "-s2 equity -savesettings false");
  load_and_exec_config_or_die(config, "cgp " VS_JEREMY_WITH_P2_RACK);
  load_and_exec_config_or_die(config, "rack ??DDESW");
  load_and_exec_config_or_die(config, "gen");
  ErrorStack *errors = error_stack_create();
  config_load_win_pcts(config, errors);
  SimArgs root;
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &root);
  const NestedSimOptions options = {
      .draws = 2,
      .inner_iterations = 1,
      .leaf_iterations = 24,
      .width = 1,
  };
  thread_control_set_status(root.thread_control, THREAD_CONTROL_STATUS_STARTED);
  NestedSimSample *samples = nested_simulate(&root, &options, errors);
  assert(samples && error_stack_is_empty(errors));
  const int count = move_list_get_count(root.move_list);
  assert(count > 0);
  const int mover = game_get_player_on_turn_index(root.game);
  MoveList *top = move_list_create(1);
  for (int idx = 0; idx < count; idx++) {
    Game *game = game_duplicate(root.game);
    play_move(move_list_get_move(root.move_list, idx), game, NULL);
    while (!game_over(game)) {
      play_move(get_top_equity_move(game, top), game, NULL);
    }
    const double spread =
        equity_to_double(player_get_score(game_get_player(game, mover)) -
                         player_get_score(game_get_player(game, 1 - mover)));
    for (int draw = 0; draw < options.draws; draw++) {
      const NestedSimSample sample = samples[(draw * count) + idx];
      assert(sample.spread == spread);
      assert(sample.win_probability ==
             (spread == 0 ? 0.5 : (double)(spread > 0)));
    }
    game_destroy(game);
  }
  move_list_destroy(top);
  free(samples);
  error_stack_destroy(errors);
  config_destroy(config);
}

void test_nested_sim(void) {
  test_nested_command();
  test_nested_pairing();
  test_nested_endgame();
}
