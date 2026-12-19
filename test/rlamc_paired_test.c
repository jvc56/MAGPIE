#include "rlamc_paired_test.h"

#include "../src/def/bai_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/thread_control.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/rlamc.h"
#include "../src/impl/rlamc_paired.h"
#include "../src/impl/simmer.h"
#include "../src/util/io_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static char *paired_command(Config *config, const char *cmd,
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

static void test_paired_command(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -numplays 2 -savesettings false");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  free(paired_command(config, "rsim paired 1", ERROR_STATUS_SIM_NO_MOVES));
  load_and_exec_config_or_die(config, "rack AAADERW");
  load_and_exec_config_or_die(config, "gen");
  free(paired_command(config, "rsim paired 1 4097",
                      ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS));
  free(paired_command(config, "rsim paired 0",
                      ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS));
  char *serial = paired_command(config,
                                "rsim paired 4 3 rows -rlamcplies 2 "
                                "-rlamcsearch topk -seed 42 -threads 1",
                                ERROR_STATUS_SUCCESS);
  char *parallel =
      paired_command(config, "rsimulate paired 4 3 rows -seed 42 -threads 3",
                     ERROR_STATUS_SUCCESS);
  assert(strstr(serial, "delta_pp\tpaired_se_pp") != NULL);
  assert(strstr(serial, "\t+0.0000\t0.0000\n") != NULL);
  assert(strstr(serial, "draw\tmove\twin_pct\tspread\tutility\n1\t") != NULL);
  assert(strcmp(serial, parallel) == 0);
  assert(!config_get_sim_rlamc(config));
  free(paired_command(config, "rsim paired 1 1 bogus",
                      ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG));
  free(paired_command(config, "rsim paired 500001",
                      ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS));
  free(paired_command(config, "rsim paired 2 rows", ERROR_STATUS_SUCCESS));
  free(serial);
  free(parallel);

  // A sixth consecutive scoreless turn ends the game with equal racks.
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 "
              "AAADERW/AAADERW 20/20 5");
  load_and_exec_config_or_die(config, "addmoves pass");
  char *tie = paired_command(config, "rsim paired 1 2", ERROR_STATUS_SUCCESS);
  assert(strstr(tie, "pass\t50.0000\t0.000\t+0.0000\tNA") != NULL);
  free(tie);
  config_destroy(config);
}

static void test_paired_order_and_threads(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -numplays 2 -threads 1 -savesettings false");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AAADERW");
  load_and_exec_config_or_die(config, "gen");
  ErrorStack *errors = error_stack_create();
  config_load_win_pcts(config, errors);
  SimArgs root = {0};
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &root);
  root.use_inference = false;
  root.seed = 17;
  root.rlamc_args.levels[0].lamc_search = false;
  root.rlamc_args.levels[0].num_candidates = 4;
  root.rlamc_args.levels[0].num_samples = 4;
  root.rlamc_args.levels[0].last_ply = 2;
  root.rlamc_args.levels[0].horizon_plies = 2;
  const int draws = 3;
  char *before = game_get_cgp(root.game, false);
  MoveList *moves = move_list_duplicate(root.move_list);
  assert(move_list_get_count(moves) == 2);
  thread_control_set_status(root.thread_control, THREAD_CONTROL_STATUS_STARTED);
  rlamc_totals_reset();
  RlamcSample *forward = rlamc_paired_simulate(&root, draws, 6, errors);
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
  RlamcSample *reverse = rlamc_paired_simulate(&root, draws, 6, errors);
  assert(reverse && error_stack_is_empty(errors));
  for (int draw = 0; draw < draws; draw++) {
    for (int branch = 0; branch < 2; branch++) {
      const int idx = (2 * draw) + branch;
      const int reversed = (2 * draw) + (1 - branch);
      assert(forward[idx].win_probability >= 0 &&
             forward[idx].win_probability <= 1);
      assert(isfinite(forward[idx].spread));
      assert(forward[idx].win_probability == reverse[reversed].win_probability);
      assert(forward[idx].spread == reverse[reversed].spread);
      assert(forward[idx].utility == reverse[reversed].utility);
    }
  }
  assert(forward[0].spread != forward[2].spread);
  assert(rlamc_get_totals().searches > 0);
  free(forward);
  free(reverse);
  thread_control_stop(root.thread_control);
  const RlamcSample *stopped = rlamc_paired_simulate(&root, draws, 6, errors);
  assert(!stopped && error_stack_is_empty(errors));
  move_list_destroy(moves);
  error_stack_destroy(errors);
  config_destroy(config);
}

// With an empty bag and width one, every choice is the static top move.
// Compare to playing the game out independently, including the starting gap.
static void test_paired_endgame(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -numplays 3 -threads 2 -s1 equity "
                           "-s2 equity -savesettings false");
  load_and_exec_config_or_die(config, "cgp " VS_JEREMY_WITH_P2_RACK);
  load_and_exec_config_or_die(config, "rack ??DDESW");
  load_and_exec_config_or_die(config, "gen");
  ErrorStack *errors = error_stack_create();
  config_load_win_pcts(config, errors);
  SimArgs root = {0};
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &root);
  root.use_inference = false;
  root.rlamc_args.levels[0].lamc_search = false;
  root.rlamc_args.levels[0].num_candidates = 1;
  root.known_opp_rack = player_get_rack(
      game_get_player(root.game, 1 - game_get_player_on_turn_index(root.game)));
  const int draws = 2;
  thread_control_set_status(root.thread_control, THREAD_CONTROL_STATUS_STARTED);
  RlamcSample *samples = rlamc_paired_simulate(&root, draws, 6, errors);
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
    for (int draw = 0; draw < draws; draw++) {
      const RlamcSample sample = samples[(draw * count) + idx];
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

// No leaf request must reproduce the ordinary fixed-work RLAMC run,
// including the starting spread and each play's share of the draws.
static void test_paired_vs_sim(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -numplays 2 -threads 2 -savesettings false");
  load_and_exec_config_or_die(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AAADERW/ 23/42 0");
  load_and_exec_config_or_die(config, "gen");
  ErrorStack *errors = error_stack_create();
  config_load_win_pcts(config, errors);
  SimArgs root = {0};
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &root);
  root.use_inference = false;
  root.seed = 811;
  root.rlamc_args.enabled = true;
  root.use_census_rollout = false;
  root.census_rollout_auto = false;
  root.bag_cycle = false;
  root.lamc_args.enabled = false;
  root.bai_options.threshold = BAI_THRESHOLD_NONE;
  root.bai_options.sampling_rule = BAI_SAMPLING_RULE_ROUND_ROBIN;
  root.bai_options.sample_minimum = 1;
  root.bai_options.sample_limit = 8;
  root.bai_options.time_limit_seconds = 0;
  SimResults *results = sim_results_create(0);
  thread_control_set_status(root.thread_control, THREAD_CONTROL_STATUS_STARTED);
  simulate_without_ctx(&root, results, errors);
  assert(error_stack_is_empty(errors));
  assert(sim_results_get_iteration_count(results) == 8);
  thread_control_set_status(root.thread_control, THREAD_CONTROL_STATUS_STARTED);
  RlamcSample *samples = rlamc_paired_simulate(&root, 4, 0, errors);
  assert(samples && error_stack_is_empty(errors));
  for (int move_idx = 0; move_idx < 2; move_idx++) {
    const SimmedPlay *play = sim_results_get_simmed_play(results, move_idx);
    double wins = 0;
    double spread = 0;
    for (int draw = 0; draw < 4; draw++) {
      wins += samples[draw * 2 + move_idx].win_probability;
      spread += samples[draw * 2 + move_idx].spread;
    }
    assert(fabs(wins / 4 - simmed_play_get_exact_win_pct_mean(play)) < 1e-7);
    assert(fabs(spread / 4 + 19 - simmed_play_get_exact_equity_mean(play)) <
           1e-7);
  }
  free(samples);
  sim_results_destroy(results);
  error_stack_destroy(errors);
  config_destroy(config);
}

// Playing MUZAKS implies an S leave. Inference should change the draws
// without replacing the ordinary sim results stored on the config.
static void test_paired_inference(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -numplays 2 -threads 1 -savesettings false "
      "-rlamcsearch topk -rlamck 2 -rlamcsamples 2 -rlamchorizon 2");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  assert(test_parse_gcg("muzaks_empyrean", config,
                        config_get_game_history(config)) ==
         ERROR_STATUS_SUCCESS);
  game_play_to_end_or_die(config_get_game_history(config),
                          config_get_game(config));
  load_and_exec_config_or_die(config, "addmoves h7 EMPYREAN,9g NAPERY");
  free(paired_command(
      config,
      "sim -sinfer false -it 8 -minp 1 -scond none -sbagcycle false -seed 15",
      ERROR_STATUS_SUCCESS));
  const SimResults *results = config_get_sim_results(config);
  const uint64_t before = sim_results_get_iteration_count(results);
  assert(before > 0);
  char *random = paired_command(config, "rsim paired 4 2 rows -seed 15",
                                ERROR_STATUS_SUCCESS);
  char *inferred =
      paired_command(config, "rsim paired 4 2 rows -sinfer true -seed 15",
                     ERROR_STATUS_SUCCESS);
  assert(strcmp(random, inferred) != 0);
  assert(sim_results_get_iteration_count(results) == before);
  free(inferred);
  free(random);
  config_destroy(config);
}

void test_rlamc_paired(void) {
  test_paired_command();
  test_paired_vs_sim();
  test_paired_inference();
  test_paired_order_and_threads();
  test_paired_endgame();
}
