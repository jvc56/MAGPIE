#include "sim_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/def/bai_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/alias_method.h"
#include "../src/ent/autoplay_results.h"
#include "../src/ent/bag.h"
#include "../src/ent/bai_result.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/win_pct.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/move_gen_base.h"
#include "../src/impl/rack_draw.h"
#include "../src/impl/random_variable.h"
#include "../src/impl/simmer.h"
#include "../src/str/game_string.h"
#include "../src/str/move_string.h"
#include "../src/str/sim_string.h"
#include "../src/util/io_util.h"
#include "../src/util/json.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // How long a test waits on a thread before calling it hung. The work takes
  // seconds, but the sanitizer builds and Wine run it many times slower, so
  // this catches a hang, never a slow machine.
  HANG_TIMEOUT_SECONDS = 600,
  // The plays of the simulations a movegen budget cuts short, the seeds of
  // those that sample several plays, and the threads of the one that runs on
  // several (see test_sim_starved_plays_top_static_play).
  STARVED_SIM_NUM_PLAYS = 15,
  STARVED_SIM_NUM_SEEDS = 8,
  STARVED_SIM_NUM_THREADS = 4,
};

int get_best_simmed_play_index(const SimResults *sim_results) {
  const int num_simmed_plays = sim_results_get_number_of_plays(sim_results);
  if (num_simmed_plays == 0) {
    return -1;
  }
  int best_play_index = -1;
  const SimmedPlay *best_simmed_play = NULL;
  for (int i = 0; i < num_simmed_plays; i++) {
    const SimmedPlay *simmed_play = sim_results_get_simmed_play(sim_results, i);
    if (!best_simmed_play ||
        stat_get_mean(simmed_play_get_win_pct_stat(simmed_play)) >
            stat_get_mean(simmed_play_get_win_pct_stat(best_simmed_play))) {
      best_simmed_play = simmed_play;
      best_play_index = i;
    }
  }
  return best_play_index;
}

const SimmedPlay *get_best_simmed_play(const SimResults *sim_results) {
  const int best_play_index = get_best_simmed_play_index(sim_results);
  if (best_play_index < 0) {
    return NULL;
  }
  return sim_results_get_simmed_play(sim_results, best_play_index);
}

void test_sim_error_cases(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -s1 score -s2 score -r1 "
                           "all -r2 all -numplays 15 -plies "
                           "2 -threads 1 -iter 1 -scond none");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AAADERW");
  error_code_t status = config_simulate_and_return_status(
      config, NULL, NULL, config_get_sim_results(config));
  assert(status == ERROR_STATUS_SIM_NO_MOVES);
  config_destroy(config);
}

// Builds a known opponent rack from opp_rack_str (NULL means leave it
// empty/unknown), runs simulate() through config_simulate_and_return_status,
// and asserts the resulting status matches expected_status.
static void
assert_simulate_known_opp_rack_status(Config *config, const char *opp_rack_str,
                                      error_code_t expected_status) {
  const int ld_size = ld_get_size(config_get_ld(config));
  Rack known_opp_rack;
  rack_set_dist_size_and_reset(&known_opp_rack, ld_size);
  if (opp_rack_str) {
    rack_set_to_string(config_get_ld(config), &known_opp_rack, opp_rack_str);
  }
  error_code_t status = config_simulate_and_return_status(
      config, NULL, &known_opp_rack, config_get_sim_results(config));
  assert(status == expected_status);
}

// A known opponent rack that cannot actually be drawn from the bag (either
// because the letters are already spoken for by the player's own rack or
// board tiles, or because the letter distribution simply doesn't have
// enough of them) must be rejected with an error rather than reaching
// set_random_rack() during simulation, which fatally crashes the process.
// Covers an empty, a partially known, and a fully known opponent rack, each
// with both a drawable (pass) and an undrawable (fail) case.
void test_sim_opp_rack_not_in_bag(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -s1 score -s2 score -r1 "
                           "all -r2 all -numplays 15 -plies "
                           "2 -threads 1 -iter 1 -scond none");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AAADERW");
  load_and_exec_config_or_die(config, "gen");

  // Empty: bypasses the bag check entirely, so it must always succeed.
  assert_simulate_known_opp_rack_status(config, NULL, ERROR_STATUS_SUCCESS);

  // Partially known (fewer than RACK_SIZE letters).
  assert_simulate_known_opp_rack_status(config, "BC", ERROR_STATUS_SUCCESS);
  // Only a single Z exists in the English tile distribution, so requesting
  // two of them for the opponent's known rack is impossible.
  assert_simulate_known_opp_rack_status(config, "ZZ",
                                        ERROR_STATUS_SIM_OPP_RACK_NOT_IN_BAG);

  // Fully known (RACK_SIZE letters).
  assert_simulate_known_opp_rack_status(config, "BCFGHIL",
                                        ERROR_STATUS_SUCCESS);
  // The rack AAADERW already claimed 3 of the 9 A's, leaving only 6, so 7
  // A's for the opponent can never be drawn.
  assert_simulate_known_opp_rack_status(config, "AAAAAAA",
                                        ERROR_STATUS_SIM_OPP_RACK_NOT_IN_BAG);

  config_destroy(config);
}

// The plays a contribute task reports for an analysed position -- an opening
// rack or a position captured during a game -- come in the simulation's
// ranking, carrying its win percentage, blended utility and per-ply
// statistics, not in the move list's equity order with those attached.
void test_sim_ranked_plays_json(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -s1 score -s2 score -r1 "
                           "all -r2 all -numplays 15 -plies "
                           "2 -threads 1 -iter 300 -scond none -seed 10");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AAADERW");
  load_and_exec_config_or_die(config, "gen");
  SimResults *sim_results = config_get_sim_results(config);
  assert(config_simulate_and_return_status(config, NULL, NULL, sim_results) ==
         ERROR_STATUS_SUCCESS);
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = config_get_ld(config);

  StringBuilder *sb = string_builder_create();
  bool first = true;
  json_write_object_start(sb);
  const int ranked = autoplay_results_write_ranked_plays_json(
      sb, &first, game, config_get_move_list(config), sim_results, 5, 1);
  json_write_object_end(sb);
  assert(ranked == sim_results_get_number_of_plays(sim_results));

  ErrorStack *error_stack = error_stack_create();
  const JsonValue *root = json_parse(string_builder_peek(sb), error_stack);
  assert(error_stack_is_empty(error_stack));
  const JsonValue *moves = json_object_get(root, "moves");
  assert(json_array_length(moves) == 5);

  assert(sim_results_lock_and_sort_display_simmed_plays(sim_results));
  for (int i = 0; i < 5; i++) {
    const JsonValue *entry = json_array_get(moves, i);
    StringBuilder *move_sb = string_builder_create();
    string_builder_add_move(
        move_sb, game_get_board(game),
        simmed_play_get_move(
            sim_results_get_display_simmed_play(sim_results, i)),
        ld, false);
    assert_strings_equal(json_get_string_or_null(entry, "move"),
                         string_builder_peek(move_sb));
    string_builder_destroy(move_sb);
    assert(!json_is_null(json_object_get(entry, "win_percentage")));
    assert(!json_is_null(json_object_get(entry, "blended_utility")));
    assert(json_array_length(json_object_get(entry, "plies")) == 1);
  }
  sim_results_unlock_display_infos(sim_results);
  json_destroy(root);
  string_builder_destroy(sb);

  // A static player: move-list order, no simulation statistics.
  sb = string_builder_create();
  first = true;
  json_write_object_start(sb);
  autoplay_results_write_ranked_plays_json(
      sb, &first, game, config_get_move_list(config), NULL, 3, 1);
  json_write_object_end(sb);
  root = json_parse(string_builder_peek(sb), error_stack);
  assert(error_stack_is_empty(error_stack));
  const JsonValue *static_moves = json_object_get(root, "moves");
  assert(json_array_length(static_moves) == 3);
  assert(json_object_get(json_array_get(static_moves, 0), "win_percentage") ==
         NULL);
  json_destroy(root);
  string_builder_destroy(sb);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

void test_sim_single_iteration(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -s1 score -s2 score -r1 "
                           "all -r2 all -numplays 15 -plies "
                           "2 -threads 1 -iter 1 -scond none");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AAADERW");
  load_and_exec_config_or_die(config, "gen");
  error_code_t status = config_simulate_and_return_status(
      config, NULL, NULL, config_get_sim_results(config));
  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(
             sim_results_get_bai_result(config_get_sim_results(config))) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);
  config_destroy(config);
}

// Sims cycle the bag by default: each sample plays every rotation of its
// shuffle by RACK_SIZE until they wrap around, from an opening rack one per
// RACK_SIZE of the other letters, rounded up. The budget and the iteration
// count both count rollouts, so a budget of 40 cycles' rollouts runs exactly
// 40 cycles. A minimum below one cycle still gives every play one.
void test_sim_bag_cycle(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 4 -plies 2 -threads 1 -minp 1 -scond none -seed 10");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  const int unseen = ld_get_total_tiles(config_get_ld(config)) - RACK_SIZE;
  const int rotations = (unseen + RACK_SIZE - 1) / RACK_SIZE;
  assert(rv_sim_bag_cycle_rotations(config_get_game(config)) == rotations);
  const int cycles = 40;
  char *budget = get_formatted_string("set -iter %d", cycles * rotations);
  load_and_exec_config_or_die(config, budget);
  free(budget);
  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status =
      config_simulate_and_return_status(config, NULL, NULL, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);
  const uint64_t cycled_rollouts = (uint64_t)cycles * (uint64_t)rotations;
  assert(sim_results_get_iteration_count(sim_results) == cycled_rollouts);
  uint64_t play_rollouts = 0;
  uint64_t min_play_rollouts = UINT64_MAX;
  uint64_t max_play_rollouts = 0;
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const uint64_t num_rollouts = simmed_play_get_num_rollouts(
        sim_results_get_simmed_play(sim_results, play_idx));
    assert(num_rollouts >= (uint64_t)rotations);
    play_rollouts += num_rollouts;
    if (num_rollouts < min_play_rollouts) {
      min_play_rollouts = num_rollouts;
    }
    if (num_rollouts > max_play_rollouts) {
      max_play_rollouts = num_rollouts;
    }
  }
  assert(play_rollouts == cycled_rollouts);
  // BAI sizes its rounds in rollouts, so the top-two rule takes over within
  // this budget and the plays' counts differ. Rounds of 32 cycles would have
  // kept the whole sim round-robin.
  assert(max_play_rollouts > min_play_rollouts);
  config_destroy(config);
}

void test_more_iterations(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -s1 score -s2 score -r1 "
                           "all -r2 all -numplays 15 -plies "
                           "2 -threads 1 -iter 500 -scond none -seed 10");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status =
      config_simulate_and_return_status(config, NULL, NULL, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(
             sim_results_get_bai_result(config_get_sim_results(config))) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);

  const SimmedPlay *play = get_best_simmed_play(sim_results);
  StringBuilder *move_string_builder = string_builder_create();
  string_builder_add_move_description(
      move_string_builder, simmed_play_get_move(play), config_get_ld(config));

  assert(strings_equal(string_builder_peek(move_string_builder), "8G QI"));

  config_destroy(config);
  string_builder_destroy(move_string_builder);
}

typedef struct SimTestArgs {
  Config *config;
  SimResults *sim_results;
  error_code_t *status;
  cpthread_mutex_t *mutex;
  cpthread_cond_t *cond;
  int *done;
} SimTestArgs;

void *sim_thread_func(void *arg) {
  SimTestArgs *args = (SimTestArgs *)arg;
  *(args->status) = config_simulate_and_return_status(args->config, NULL, NULL,
                                                      args->sim_results);

  cpthread_mutex_lock(args->mutex);
  *(args->done) = 1;
  cpthread_cond_signal(args->cond);
  cpthread_mutex_unlock(args->mutex);

  return NULL;
}

void test_sim_threshold(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -plies 2 -threads 8 -iter 100000000 -scond 95");
  load_and_exec_config_or_die(config, "cgp " ZILLION_OPENING_CGP);
  load_and_exec_config_or_die(config, "addmoves 8F LIN,8D ZILLION,8F ZILLION");

  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status;
  int done = 0;

  cpthread_mutex_t mutex;
  cpthread_mutex_init(&mutex);
  cpthread_cond_t cond;
  cpthread_cond_init(&cond);

  SimTestArgs args = {.config = config,
                      .sim_results = sim_results,
                      .status = &status,
                      .mutex = &mutex,
                      .cond = &cond,
                      .done = &done};

  cpthread_t thread;
  cpthread_create(&thread, sim_thread_func, &args);
  cpthread_cond_timedwait_loop(&cond, &mutex, HANG_TIMEOUT_SECONDS, &done);
  cpthread_join(thread);

  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(sim_results_get_bai_result(
             config_get_sim_results(config))) == BAI_RESULT_STATUS_THRESHOLD);

  const SimmedPlay *play = get_best_simmed_play(sim_results);
  StringBuilder *move_string_builder = string_builder_create();
  string_builder_add_move_description(
      move_string_builder, simmed_play_get_move(play), config_get_ld(config));

  assert(strings_equal(string_builder_peek(move_string_builder), "8D ZILLION"));

  config_destroy(config);
  string_builder_destroy(move_string_builder);
}

void test_sim_time_limit(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-plies 2 -threads 1 -it 1000000000 -scond none -tlim 2");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack ACEIRST");
  load_and_exec_config_or_die(config, "gen");

  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status;
  int done = 0;

  cpthread_mutex_t mutex;
  cpthread_mutex_init(&mutex);
  cpthread_cond_t cond;
  cpthread_cond_init(&cond);

  SimTestArgs args = {.config = config,
                      .sim_results = sim_results,
                      .status = &status,
                      .mutex = &mutex,
                      .cond = &cond,
                      .done = &done};

  cpthread_t thread;
  cpthread_create(&thread, sim_thread_func, &args);
  cpthread_cond_timedwait_loop(&cond, &mutex, HANG_TIMEOUT_SECONDS, &done);
  cpthread_join(thread);

  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(sim_results_get_bai_result(
             config_get_sim_results(config))) == BAI_RESULT_STATUS_TIMEOUT);
  config_destroy(config);
}

// A sim whose plays are all similar ends, with no stopping threshold. On an
// empty board it tells them apart until it reaches its limit.
void test_all_plays_are_similar(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-plies 2 -numplays 4 -minp 100 -threads 1 -it 1100 -scond none");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack ACEIRST");
  load_and_exec_config_or_die(config,
                              "addmoves 8D ATRESIC,8D STEARIC,8D RACIEST");

  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status;
  int done = 0;

  cpthread_mutex_t mutex;
  cpthread_mutex_init(&mutex);
  cpthread_cond_t cond;
  cpthread_cond_init(&cond);

  SimTestArgs args = {.config = config,
                      .sim_results = sim_results,
                      .status = &status,
                      .mutex = &mutex,
                      .cond = &cond,
                      .done = &done};

  cpthread_t thread;
  cpthread_create(&thread, sim_thread_func, &args);
  cpthread_cond_timedwait_loop(&cond, &mutex, HANG_TIMEOUT_SECONDS, &done);
  cpthread_join(thread);

  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(
             sim_results_get_bai_result(config_get_sim_results(config))) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);
  config_destroy(config);
}

// Without a stopping threshold, similar plays are still told apart by their
// samples, however few each play gets to start with: neither is left at its
// minimum.
static void test_sim_similar_plays_without_threshold(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -minp 1 -threads 2 -it 4000 -scond none -sbagcycle false");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AGGJRUW");
  load_and_exec_config_or_die(config, "addmoves 8F GJU,8F JUG,8G JUG");
  for (int seed = 1; seed <= 8; seed++) {
    char *set_seed = get_formatted_string("set -seed %d", seed);
    load_and_exec_config_or_die(config, set_seed);
    free(set_seed);
    load_and_exec_config_or_die(config, "sim");
    const SimResults *sim_results = config_get_sim_results(config);
    for (int play_idx = 0; play_idx < 3; play_idx++) {
      const SimmedPlay *simmed_play =
          sim_results_get_simmed_play(sim_results, play_idx);
      if (move_get_col_start(simmed_play_get_move(simmed_play)) == 5) {
        assert(simmed_play_get_num_rollouts(simmed_play) >= 100);
      }
    }
  }
  config_destroy(config);
}

// A sim with no stopping threshold ends once its plays are all similar and the
// samples show them to be close.
static void test_sim_close_plays_without_threshold(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -minp 1 -threads 2 -it 20000 -scond none -seed 5 "
      "-prunemargin 5");
  load_and_exec_config_or_die(
      config,
      "cgp 7V1GOMUTI/7R3A3/6ROLLERS2/7U2PI3/10EE3/7BIZES3/4JOKY7/"
      "3BONIE7/2HOE10/15/15/15/15/15/15 AACDHII/ 193/141 0 -lex CSW21;");
  load_and_exec_config_or_die(config, "addmoves 10A CHAI,10A CHIA");
  load_and_exec_config_or_die(config, "sim");
  const SimResults *sim_results = config_get_sim_results(config);
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_THRESHOLD);
  for (int play_idx = 0; play_idx < 2; play_idx++) {
    assert(simmed_play_get_num_rollouts(
               sim_results_get_simmed_play(sim_results, play_idx)) >= 100);
  }
  config_destroy(config);
}

// The play a sim ranks first is never marked as ruled out, nor is one it was
// told not to prune, though the sim stopped with another play in the lead.
static void test_sim_best_play_is_not_ruled_out(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -minp 1 -threads 2 -it 20000 -scond 99 -prunemargin 5");
  load_and_exec_config_or_die(
      config,
      "cgp 7V1GOMUTI/7R3A3/6ROLLERS2/7U2PI3/10EE3/7BIZES3/4JOKY7/"
      "3BONIE7/2HOE10/15/15/15/15/15/15 AACDHII/ 193/141 0 -lex CSW21;");
  load_and_exec_config_or_die(config, "addmoves 10A CHAI,10A CHIA");
  for (int seed = 1; seed <= 20; seed++) {
    char *set_seed = get_formatted_string("set -seed %d", seed);
    load_and_exec_config_or_die(config, set_seed);
    free(set_seed);
    load_and_exec_config_or_die(config, "snoprune -, 10A CHAI, 10A CHIA");
    const SimResults *sim_results = config_get_sim_results(config);
    assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
           BAI_RESULT_STATUS_THRESHOLD);
    for (int play_idx = 0; play_idx < 2; play_idx++) {
      assert(!simmed_play_get_is_close_to_best(
          sim_results_get_simmed_play(sim_results, play_idx)));
    }
  }
  // A player so far ahead that every play wins: the plays rank by equity.
  load_and_exec_config_or_die(
      config,
      "cgp 7V1GOMUTI/7R3A3/6ROLLERS2/7U2PI3/10EE3/7BIZES3/4JOKY7/"
      "3BONIE7/2HOE10/15/15/15/15/15/15 AACDHII/ 893/141 0 -lex CSW21;");
  load_and_exec_config_or_die(config, "addmoves 10A CHAI,10A CHIA");
  for (int seed = 1; seed <= 8; seed++) {
    char *set_seed =
        get_formatted_string("set -uspread 0 -certainmargin 0 -seed %d", seed);
    load_and_exec_config_or_die(config, set_seed);
    free(set_seed);
    load_and_exec_config_or_die(config, "sim");
    const SimResults *sim_results = config_get_sim_results(config);
    assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
           BAI_RESULT_STATUS_THRESHOLD);
    assert(!simmed_play_get_is_close_to_best(sim_results_get_simmed_play(
        sim_results, sim_results_get_best_move_index(sim_results))));
  }
  config_destroy(config);
}

// A big lead or deficit, with spread counted, puts every play's value near 1 or
// 0. The plays still differ, and take no more telling apart than in a close
// game.
static void test_sim_lopsided_game_with_spread(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -threads 2 -it 20000 -tlim 0 -scond 99 -numplays 15 -seed 3");
  const char *scores[] = {"460/240", "240/460"};
  for (int score_idx = 0; score_idx < 2; score_idx++) {
    char *cgp =
        get_formatted_string("cgp "
                             "15/15/15/15/15/15/12BOA/6VOX1ATONY/7FIVER3/11E3/"
                             "8MOANED1/7QI2C3/8MU1H3/15/15 AAIRSSU/ %s 0",
                             scores[score_idx]);
    load_and_exec_config_or_die(config, cgp);
    free(cgp);
    load_and_exec_config_or_die(config, "gen");
    load_and_exec_config_or_die(config, "sim");
    assert(bai_result_get_status(sim_results_get_bai_result(
               config_get_sim_results(config))) == BAI_RESULT_STATUS_THRESHOLD);
  }
  config_destroy(config);
}

// Once a win is certain, every play that also always wins has enough samples to
// be ranked by its equity, however many there are.
static void test_sim_certain_win_ranks_every_play(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -threads 2 -it 1000000 -tlim 0 -scond 99 -numplays 200 "
      "-uspread 0 -seed 3");
  load_and_exec_config_or_die(
      config,
      "cgp "
      "15/4EN9/4NONVIRILE2/3ADO9/3WOK9/3AW10/4E10/3CRAAlED5/4S1XI7/5YEP1GOR3/"
      "2JIBE1EUOI4/1SAFE10/2IF2ACErBER2/GUL1TUM8/2STERILE6 ADDIPYZ/ 800/200 0");
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "sim");
  const SimResults *sim_results = config_get_sim_results(config);
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_WIN_PCT_CUTOFF);
  int num_winning = 0;
  for (int play_idx = 0;
       play_idx < sim_results_get_number_of_plays(sim_results); play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    if (simmed_play_get_is_dominated(simmed_play) ||
        simmed_play_get_exact_win_pct_mean(simmed_play) < 1.0) {
      continue;
    }
    num_winning++;
    assert(stat_get_num_samples(simmed_play_get_win_pct_stat(simmed_play)) >=
           BAI_MIN_PROVEN_SAMPLES);
  }
  // Too many for the samples that show the best one to win to cover them all.
  assert(num_winning > 100);
  config_destroy(config);
}

// With nothing to compare it to, a play is still sampled enough to report.
static void test_sim_only_play_is_sampled(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -threads 2 -it 20000 -tlim 0 -scond 99 -numplays 1");
  load_and_exec_config_or_die(
      config, "cgp "
              "15/15/15/15/15/15/12BOA/6VOX1ATONY/7FIVER3/11E3/8MOANED1/7QI2C3/"
              "8MU1H3/15/15 AAIRSSU/ 240/240 0");
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "sim");
  const SimResults *sim_results = config_get_sim_results(config);
  assert(sim_results_get_number_of_plays(sim_results) == 1);
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_THRESHOLD);
  assert(stat_get_num_samples(simmed_play_get_win_pct_stat(
             sim_results_get_simmed_play(sim_results, 0))) >=
         BAI_MIN_PROVEN_SAMPLES);
  config_destroy(config);
}

static void assert_prune_options(const BAIPruneOptions *prune_options,
                                 const double certain_pct,
                                 const double similar_pct,
                                 const uint64_t similar_samples) {
  assert(within_epsilon(100.0 * prune_options->certain_margin, certain_pct));
  assert(within_epsilon(100.0 * prune_options->similar_margin, similar_pct));
  assert(prune_options->similar_samples == similar_samples);
}

// Asserts what a sim's options and each autoplay player's are.
static void assert_config_prune_options(const Config *config,
                                        const double expected[3][3]) {
  SimArgs sim_args[3];
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &sim_args[0]);
  config_fill_autoplay_player_sim_args(config, 0, &sim_args[1]);
  config_fill_autoplay_player_sim_args(config, 1, &sim_args[2]);
  for (int args_idx = 0; args_idx < 3; args_idx++) {
    assert_prune_options(&sim_args[args_idx].bai_options.prune_options,
                         expected[args_idx][0], expected[args_idx][1],
                         (uint64_t)expected[args_idx][2]);
  }
}

// The pruning settings reach sims and each autoplay player: the shared ones
// set all three, and each player's own then override them.
static void test_sim_prune_settings(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 all -r2 all");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AGGJRUW");
  load_and_exec_config_or_die(config, "gen");
  const double defaults[3][3] = {
      {0.5, 0.1, 100}, {0.5, 0.1, 100}, {0.5, 0.1, 100}};
  assert_config_prune_options(config, defaults);
  load_and_exec_config_or_die(
      config, "set -certainmargin 1 -prunemargin 0 -prunesamples 7 "
              "-certainmargin1 2 -prunemargin2 100 -prunesamples2 9");
  const double given[3][3] = {{1, 0, 7}, {2, 0, 7}, {1, 100, 9}};
  assert_config_prune_options(config, given);
  load_and_exec_config_or_die(
      config, "set -certainmargin2 3 -prunemargin1 4 -prunesamples1 5");
  const double per_player[3][3] = {{1, 0, 7}, {2, 4, 5}, {3, 100, 9}};
  assert_config_prune_options(config, per_player);
  config_destroy(config);
}

// A play that is similar to the best one is ruled out when the samples show it
// to be no better by more than the margin, and marked, but never on an empty
// board.
static void test_sim_similar_plays(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -minp 1 -threads 2 -it 4000 -scond 99 -seed 5 -prunemargin 5");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AGGJRUW");
  load_and_exec_config_or_die(config, "addmoves 8F GJU,8F JUG");
  load_and_exec_config_or_die(config, "sim");
  const SimResults *sim_results = config_get_sim_results(config);
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);

  for (int play_idx = 0; play_idx < 2; play_idx++) {
    assert(!simmed_play_get_is_close_to_best(
        sim_results_get_simmed_play(sim_results, play_idx)));
  }

  load_and_exec_config_or_die(
      config,
      "cgp 7V1GOMUTI/7R3A3/6ROLLERS2/7U2PI3/10EE3/7BIZES3/4JOKY7/"
      "3BONIE7/2HOE10/15/15/15/15/15/15 AACDHII/ 193/141 0 -lex CSW21;");
  load_and_exec_config_or_die(config, "addmoves 10A CHAI,10A CHIA");
  load_and_exec_config_or_die(config, "sim");
  sim_results = config_get_sim_results(config);
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_THRESHOLD);
  const int best_idx = sim_results_get_best_move_index(sim_results);
  for (int play_idx = 0; play_idx < 2; play_idx++) {
    assert(simmed_play_get_is_close_to_best(sim_results_get_simmed_play(
               sim_results, play_idx)) == (play_idx != best_idx));
  }
  config_destroy(config);
}

void test_sim_round_robin_consistency(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -s1 score -s2 score -r1 "
                           "all -r2 all -numplays 3 -plies "
                           "2 -threads 1 -iter 52 -scond none -sr rr");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");

  uint64_t seed = ctime_get_current_time();
  SimResults *sim_results_single_threaded = config_get_sim_results(config);
  SimResults *sim_results_multithreaded =
      sim_results_create(convert_user_cutoff_to_cutoff(0.005));
  for (int i = 0; i < 11; i++) {
    char *set_threads_cmd =
        get_formatted_string("set -threads %d -seed %" PRIu64, i + 1, seed);
    load_and_exec_config_or_die(config, set_threads_cmd);
    free(set_threads_cmd);

    SimResults *sim_results;

    if (i == 0) {
      sim_results = sim_results_single_threaded;
    } else {
      sim_results = sim_results_multithreaded;
    }

    error_code_t status =
        config_simulate_and_return_status(config, NULL, NULL, sim_results);
    assert(status == ERROR_STATUS_SUCCESS);
    assert(bai_result_get_status(
               sim_results_get_bai_result(config_get_sim_results(config))) ==
           BAI_RESULT_STATUS_SAMPLE_LIMIT);

    if (i != 0) {
      assert_sim_results_equal(sim_results_single_threaded, sim_results);
    }
  }

  sim_results_destroy(sim_results_multithreaded);
  config_destroy(config);
}

void test_sim_top_two_consistency(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -numplays 15 -plies 5 -threads 10 "
      "-iter 30 -scond 99 -seed 33 -sr tt");
  load_and_exec_config_or_die(config, "cgp " PARRODQ_CGP);
  load_and_exec_config_or_die(config, "gen");

  // Get the initial reference results.
  SimResults *expected_sim_results = config_get_sim_results(config);
  assert(config_simulate_and_return_status(
             config, NULL, NULL, expected_sim_results) == ERROR_STATUS_SUCCESS);
  bai_result_status_t expected_exit_status = bai_result_get_status(
      sim_results_get_bai_result(config_get_sim_results(config)));

  SimResults *actual_sim_results =
      sim_results_create(convert_user_cutoff_to_cutoff(0.005));
  for (int i = 0; i < 2; i++) {
    assert(config_simulate_and_return_status(
               config, NULL, NULL, actual_sim_results) == ERROR_STATUS_SUCCESS);
    bai_result_status_t actual_exit_status = bai_result_get_status(
        sim_results_get_bai_result(config_get_sim_results(config)));
    assert(actual_exit_status == expected_exit_status);
    assert_sim_results_equal(expected_sim_results, actual_sim_results);
  }

  sim_results_destroy(actual_sim_results);
  config_destroy(config);
}

void perf_test_multithread_sim(void) {
  Config *config =
      config_create_or_die("set -s1 score -s2 score -r1 all -r2 all "
                           "-threads 4 -plies 2 -it 2000 -minp 50 -numplays 15 "
                           "-scond none -pfreq 100");
  load_and_exec_config_or_die(
      config,
      "cgp "
      "C14/O2TOY9/mIRADOR8/F4DAB2PUGH1/I5GOOEY3V/T4XI2MALTHA/14N/6GUM3OWN/"
      "7PEW2DOE/9EF1DOR/2KUNA1J1BEVELS/3TURRETs2S2/7A4T2/7N7/7S7 EEEIILZ/ "
      "336/298 0 -lex NWL20 -wmp true;");
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "sim -hr true");

  const SimResults *sim_results = config_get_sim_results(config);

  const SimmedPlay *play = get_best_simmed_play(sim_results);
  StringBuilder *move_string_builder = string_builder_create();
  string_builder_add_move_description(
      move_string_builder, simmed_play_get_move(play), config_get_ld(config));

  assert(strings_equal(string_builder_peek(move_string_builder), "14F ZI.E"));

  string_builder_destroy(move_string_builder);
  config_destroy(config);
}

void test_sim_with_and_without_inference_helper(
    const char *gcg_file, const char *known_opp_rack_str,
    const char **moves_to_add, const char *winner_without_inference,
    const char *winner_with_inference, const uint64_t sim_seed) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 10 -plies 2 -it 2000 -minp 50 -numplays 2 "
      "-scond none -ima 0 -seed 10 -sinfer false");
  // Load an empty CGP to create a new game.
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);

  assert(test_parse_gcg(gcg_file, config, config_get_game_history(config)) ==
         ERROR_STATUS_SUCCESS);

  Game *game = config_get_game(config);

  game_play_to_end_or_die(config_get_game_history(config), game);

  StringBuilder *sb = string_builder_create();

  int moves_to_add_index = 0;
  while (true) {
    const char *move_to_add = moves_to_add[moves_to_add_index];
    if (move_to_add == NULL) {
      break;
    }
    string_builder_clear(sb);
    string_builder_add_formatted_string(sb, "addmoves %s", move_to_add);
    load_and_exec_config_or_die(config, string_builder_peek(sb));
    moves_to_add_index++;
  }
  string_builder_clear(sb);

  Rack known_opp_rack;
  rack_set_dist_size_and_reset(&known_opp_rack,
                               ld_get_size(config_get_ld(config)));
  rack_set_to_string(config_get_ld(config), &known_opp_rack,
                     known_opp_rack_str);
  SimResults *sim_results = config_get_sim_results(config);

  // Set an explicit seed so results are independent of the auto-increment chain
  // in the code path above.
  char *seed_cmd = get_formatted_string("set -seed %" PRIu64, sim_seed);
  load_and_exec_config_or_die(config, seed_cmd);
  free(seed_cmd);

  // Without inference
  error_code_t status = config_simulate_and_return_status(
      config, NULL, &known_opp_rack, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(
             sim_results_get_bai_result(config_get_sim_results(config))) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);
  string_builder_add_ucgi_move(
      sb, simmed_play_get_move(get_best_simmed_play(sim_results)),
      game_get_board(game), config_get_ld(config));
  printf("Best move without inference: >%s<\n", string_builder_peek(sb));
  assert(strings_equal(string_builder_peek(sb), winner_without_inference));
  string_builder_clear(sb);

  // With inference
  load_and_exec_config_or_die(config, "set -sinfer true");
  status = config_simulate_and_return_status(config, NULL, &known_opp_rack,
                                             sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(
             sim_results_get_bai_result(config_get_sim_results(config))) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);
  string_builder_add_ucgi_move(
      sb, simmed_play_get_move(get_best_simmed_play(sim_results)),
      game_get_board(game), config_get_ld(config));
  printf("Actual best move:   >%s<\n", string_builder_peek(sb));
  printf("Expected best move: >%s<\n", winner_with_inference);
  assert(strings_equal(string_builder_peek(sb), winner_with_inference));

  string_builder_destroy(sb);
  config_destroy(config);
}

void test_sim_with_inference(void) {
  // 8H MUZAKS infers a leave of S, so playing EMPYREAN one short of the triple
  // word will sim worse with inference
  const char *empyrean_move_str = "h7 EMPYREAN";
  const char *napery_move_string = "9g NAPERY";
  test_sim_with_and_without_inference_helper(
      "muzaks_empyrean", "",
      (const char *[]){empyrean_move_str, napery_move_string, NULL},
      empyrean_move_str, napery_move_string, 14);

  // N6 ERE infers a leave of RE, so playing SYNCHRONIZE/D will sim worse with
  // inference because of the RESYNCHRONIZE/D extension.
  const char *synced_move_str = "1c SYNCHRONIZED";
  const char *sync_move_string = "1c SYNCHRONIZE";
  const char *ze_move_string = "b6 ZE";
  test_sim_with_and_without_inference_helper(
      "resynchronized", "",
      (const char *[]){synced_move_str, sync_move_string, ze_move_string, NULL},
      sync_move_string, ze_move_string, 15);

  test_sim_with_and_without_inference_helper(
      "muzaks_empyrean", "IIIIIII",
      (const char *[]){empyrean_move_str, napery_move_string, NULL},
      empyrean_move_str, empyrean_move_str, 14);

  // Test that the inferences fall back to simming
  // with random racks if the inference determines that there were
  // no possible racks that the opponent could have had with the given
  // equity margin.
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp true  "
                           "-plies 5 -threads 1 -iter 100 -minp 10 -numplays "
                           "10 -sinfer true -seed 10");
  load_and_exec_config_or_die(config, "new");
  load_and_exec_config_or_die(config, "r ZAIRERE");
  // ZAIRE at 8E is 20 fewer points than at 8D, so the inference for this play
  // will return 0 possible racks.
  load_and_exec_config_or_die(config, "com 8E ZAIRE");
  load_and_exec_config_or_die(config, "rgs ABCDEFG");
  const SimResults *sim_results = config_get_sim_results(config);
  assert(sim_results_get_num_infer_leaves(sim_results) == 0);
  const int num_moves = sim_results_get_number_of_plays(sim_results);
  const int num_plies = sim_results_get_num_plies(sim_results);
  for (int move_index = 0; move_index < num_moves; move_index++) {
    for (int ply_index = 0; ply_index < num_plies; ply_index++) {
      const Stat *score_stat = simmed_play_get_score_stat(
          sim_results_get_simmed_play(sim_results, move_index), ply_index);
      assert(stat_get_mean(score_stat) >= 0.001);
    }
  }

  config_destroy(config);
}

// A sim of the game's first move runs no inference, so an inference an
// earlier command left interrupted doesn't make its results invalid. A game
// loaded whole and gone back to its start has events but no move before the
// one on turn.
void test_sim_first_move_ignores_interrupted_inference(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp false -plies 2 -threads 1 "
                           "-iter 30 -minp 10 -numplays 5 -sinfer true "
                           "-seed 7");
  load_and_exec_config_or_die(config, "new");
  load_and_exec_config_or_die(config, "r ZAIRERE");
  load_and_exec_config_or_die(config, "com 8D ZAIRE");
  load_and_exec_config_or_die(config, "r ABCDEFG");
  load_and_exec_config_or_die(config, "infer");
  const int ld_size = ld_get_size(config_get_ld(config));
  Rack empty_rack;
  rack_set_dist_size_and_reset(&empty_rack, ld_size);
  InferenceResults *inference = config_get_inference_results(config);
  inference_results_finalize(&empty_rack, &empty_rack, &empty_rack, inference,
                             0, 0, 0, true);
  assert(inference_results_get_interrupted(inference));
  load_and_exec_config_or_die(config, "goto start");
  load_and_exec_config_or_die(config, "rgs ZAIRERE");
  const SimResults *sim_results = config_get_sim_results(config);
  assert(sim_results_get_valid_for_current_game_state(sim_results));
  assert(sim_results_get_number_of_plays(sim_results) > 0);
  config_destroy(config);
}

void test_play_similarity(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-plies 2 -threads 10 -it 1200 -minp 50 -scond none -pfreq 100");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack ACEIRST");
  load_and_exec_config_or_die(config, "gen");
  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status =
      config_simulate_and_return_status(config, NULL, NULL, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(
             sim_results_get_bai_result(config_get_sim_results(config))) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);
  config_destroy(config);
}

void test_similar_play_consistency(const int num_threads) {
  // The number of iterations needs to be less than 2 *
  // BAI_ARM_SAMPLE_MINIMUM so that neither play is marked as an epigon
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -it 90 -scond none -numplays 2 -sr "
      "rr");
  char *set_threads_cmd = get_formatted_string("set -threads %d", num_threads);
  load_and_exec_config_or_die(config, set_threads_cmd);
  free(set_threads_cmd);
  load_and_exec_config_or_die(config, "cgp " CACHEXIC_CGP);
  load_and_exec_config_or_die(config, "gen");

  // The two top plays are:
  //
  // A1 cACHEXI(C)
  // A1 CAcHEXI(C)
  //
  // which only differ in which C is the blank. There are no words in the
  // lexicon which fit the following patterns:
  //
  // C.OES*
  // C.GOO*
  //
  // and since all plays start with the same seed and are sampled the exact
  // same number of times by the round robin sampling method, the sim results
  // for these plays should be identical.
  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status =
      config_simulate_and_return_status(config, NULL, NULL, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(
             sim_results_get_bai_result(config_get_sim_results(config))) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);
  const SimmedPlay *p1 = sim_results_get_simmed_play(sim_results, 0);
  const Move *m1 = simmed_play_get_move(p1);
  const SimmedPlay *p2 = sim_results_get_simmed_play(sim_results, 1);
  const Move *m2 = simmed_play_get_move(p2);

  assert(move_get_score(m1) == move_get_score(m2));
  assert(move_get_col_start(m1) == move_get_col_start(m2));
  assert(move_get_row_start(m1) == move_get_row_start(m2));
  assert(move_get_dir(m1) == move_get_dir(m2));
  assert(move_get_tiles_length(m1) == move_get_tiles_length(m2));
  assert(move_get_tiles_played(m1) == move_get_tiles_played(m2));
  assert_simmed_plays_stats_are_equal(p1, p2, 2);

  config_destroy(config);
}

typedef struct SimStrategyStats {
  // ** Staged values ** //
  int staged_num_samples;
  double staged_total_time;
  // ******************* //
  int total;
  Stat *num_samples;
  Stat *total_time;
} SimStrategyStats;

SimStrategyStats *sim_strategy_stats_create(void) {
  SimStrategyStats *stats = malloc_or_die(sizeof(SimStrategyStats));
  stats->total = 0;
  stats->num_samples = stat_create(true);
  stats->total_time = stat_create(true);
  return stats;
}

void sim_strategy_stats_destroy(SimStrategyStats *stats) {
  stat_destroy(stats->num_samples);
  stat_destroy(stats->total_time);
  free(stats);
}

void sim_strategy_stats_stage(SimStrategyStats **stats, int j, int num_samples,
                              double total_time) {
  SimStrategyStats *sss = stats[j];
  sss->staged_num_samples = num_samples;
  sss->staged_total_time = total_time;
}

void sim_strategy_stats_commit(SimStrategyStats **stats, int j) {
  SimStrategyStats *sss = stats[j];
  sss->total++;
  stat_push(sss->num_samples, sss->staged_num_samples, 1);
  stat_push(sss->total_time, sss->staged_total_time, 1);
}

// Overwrites the existing file with the new updated stats
void write_stats_to_file(const char *filename, const char *strategies[],
                         SimStrategyStats **stats, int num_strategies) {
  FILE *output_file = fopen_or_die(filename, "w");
  // Write header row
  fprintf_or_die(output_file, "%-20s | %-11s | %-11s | %-11s\n", "Strategy",
                 "Samples", "Samples/Sec", "Total Time");

  // Write stats for each strategy
  for (int j = 0; j < num_strategies; j++) {
    const SimStrategyStats *stats_j = stats[j];
    fprintf_or_die(output_file, "%-20s | %-11.2f | %-11.2f | %-11.2f\n",
                   strategies[j], stat_get_mean(stats_j->num_samples),
                   stat_get_mean(stats_j->num_samples) /
                       stat_get_mean(stats_j->total_time),
                   stat_get_mean(stats_j->total_time));
  }

  fclose_or_die(output_file);
}

void append_game_with_moves_to_file(const char *filename, const Game *game,
                                    const MoveList *move_list) {
  FILE *output_file = fopen_or_die(filename, "a");
  StringBuilder *game_string = string_builder_create();
  GameStringOptions *gso = game_string_options_create_default();
  string_builder_add_game(game, move_list, gso, NULL, game_string);
  game_string_options_destroy(gso);
  fprintf_or_die(output_file, "%s\n", string_builder_peek(game_string));
  string_builder_destroy(game_string);
  fclose_or_die(output_file);
}

void append_content_to_file(const char *filename, const char *sim_stats_str) {
  FILE *output_file = fopen_or_die(filename, "a");
  fprintf_or_die(output_file, "%s\n", sim_stats_str);
  fclose_or_die(output_file);
}

void test_sim_perf(const char *sim_perf_iters) {
  ErrorStack *error_stack = error_stack_create();
  const int num_iters = string_to_int(sim_perf_iters, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("Invalid number of iterations: %s\n", sim_perf_iters);
  }
  error_stack_destroy(error_stack);
  if (num_iters < 0) {
    log_fatal("Invalid number of iterations: %s\n", sim_perf_iters);
  }
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 "
      "all -numplays 100 -plies 2 -scond 99");
  const uint64_t max_samples = 200000;
  char *set_threads_cmd =
      get_formatted_string("set -threads 1 -iter %" PRIu64, max_samples);
  load_and_exec_config_or_die(config, set_threads_cmd);
  free(set_threads_cmd);
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  Game *game = config_get_game(config);
  const Bag *bag = game_get_bag(game);
  const char *strategies[] = {
      "-sr oldtt -threads 12",
      "-sr tt -threads 12",
  };
  const int num_strategies = sizeof(strategies) / sizeof(strategies[0]);
  SimStrategyStats **stats =
      malloc_or_die(num_strategies * sizeof(SimStrategyStats *));
  for (int i = 0; i < num_strategies; i++) {
    stats[i] = sim_strategy_stats_create();
  }
  SimResults *sim_results = config_get_sim_results(config);
  const BAIResult *bai_result = sim_results_get_bai_result(sim_results);
  const char *sim_perf_filename = "sim_perf_stats.txt";
  const char *sim_perf_game_details_filename = "sim_perf_game_details.txt";
  if (remove(sim_perf_game_details_filename) != 0 && errno != ENOENT) {
    log_fatal("error deleting %s: %s", sim_perf_game_details_filename,
              strerror(errno));
  }
  draw_starting_racks(game);
  const int details_limit = 100;
  for (int i = 0; i < num_iters; i++) {
    if (bag_get_letters(bag) < RACK_SIZE) {
      game_reset(game);
      draw_starting_racks(game);
    }
    load_and_exec_config_or_die(config, "gen -wmp true");
    if (i < details_limit) {
      append_game_with_moves_to_file(sim_perf_game_details_filename, game,
                                     config_get_move_list(config));
    }
    for (int j = 0; j < num_strategies; j++) {
      char *set_strategies_cmd =
          get_formatted_string("set %s -wmp true -seed %d", strategies[j], i);
      load_and_exec_config_or_die(config, set_strategies_cmd);
      free(set_strategies_cmd);
      if (i < details_limit) {
        append_content_to_file(sim_perf_game_details_filename, strategies[j]);
      }
      const error_code_t status =
          config_simulate_and_return_status(config, NULL, NULL, sim_results);
      assert(status == ERROR_STATUS_SUCCESS);

      char *sim_stats_str =
          sim_results_get_string(game, sim_results, 100, 100, -1, -1, NULL, 0,
                                 false, true, false, NULL);
      if (i < details_limit) {
        append_content_to_file(sim_perf_game_details_filename, sim_stats_str);
      }
      free(sim_stats_str);
      sim_strategy_stats_stage(
          stats, j, (int)sim_results_get_iteration_count(sim_results),
          bai_result_get_elapsed_seconds(bai_result));
    }
    for (int j = 0; j < num_strategies; j++) {
      sim_strategy_stats_commit(stats, j);
    }
    write_stats_to_file(sim_perf_filename, strategies, stats, num_strategies);
    const Move *best_play =
        get_top_equity_move(game, config_get_move_list(config));
    play_move(best_play, game, NULL);
  }
  for (int i = 0; i < num_strategies; i++) {
    sim_strategy_stats_destroy(stats[i]);
  }
  free(stats);
  config_destroy(config);
}

// A rollout values the tiles each player's last play keeps as move generation
// values a leave: with the pool shift where the player has one (see
// pool_shift.h). With one ply and the opponent's rack known, every rollout of
// a play is the play and then the opponent's best reply, so the play's mean
// equity is its own static equity less the reply's, and both include the
// shift of the leave they keep.
void test_sim_leftover_has_pool_shift(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 5 -plies 1 -threads 1 -iter 20 -minp 4 -scond none "
      "-pat none -sinfer false -poolshift 1.2");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/8FOO4/7GAUNTER1/2MEDALeD6/3HOMIE7/4L10/4I10/"
              "4A10/15/15/15/15 CEIOQVZ/AEINRST 150/65 0");
  load_and_exec_config_or_die(config, "gen");
  const LetterDistribution *ld = config_get_ld(config);
  Rack known_opp_rack;
  rack_set_dist_size_and_reset(&known_opp_rack, ld_get_size(ld));
  rack_set_to_string(ld, &known_opp_rack, "AEINRST");
  SimResults *sim_results = config_get_sim_results(config);
  const error_code_t status = config_simulate_and_return_status(
      config, NULL, &known_opp_rack, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);

  MoveList *reply_list = move_list_create(1);
  bool any_play_is_shifted = false;
  const int number_of_plays = sim_results_get_number_of_plays(sim_results);
  assert(number_of_plays > 1);
  for (int play_idx = 0; play_idx < number_of_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    const Move *move = simmed_play_get_move(simmed_play);
    Game *game = game_duplicate(config_get_game(config));
    const Player *mover =
        game_get_player(game, game_get_player_on_turn_index(game));
    Rack leave;
    rack_copy(&leave, player_get_rack(mover));
    const Equity unshifted_equity =
        move_get_score(move) +
        get_leave_value_for_move(player_get_klv(mover), move, &leave);
    if (move_get_equity(move) != unshifted_equity) {
      any_play_is_shifted = true;
    }
    play_move(move, game, NULL);
    const Move *reply = get_top_equity_move(game, reply_list);
    const double expected_equity =
        equity_to_double(move_get_equity(move) - move_get_equity(reply));
    const Stat *equity_stat = simmed_play_get_equity_stat(simmed_play);
    assert(stat_get_num_samples(equity_stat) > 0);
    assert(within_epsilon(stat_get_mean(equity_stat), expected_equity));
    game_destroy(game);
  }
  // The pool is far from a full bag's, so the shift is not 0 throughout.
  assert(any_play_is_shifted);
  move_list_destroy(reply_list);
  config_destroy(config);
}

void test_sim_one_ply(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-plies 1 -threads 1 -iter 1000 -scond none");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack JIBERRS");
  load_and_exec_config_or_die(config, "gen");

  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status =
      config_simulate_and_return_status(config, NULL, NULL, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(bai_result_get_status(
             sim_results_get_bai_result(config_get_sim_results(config))) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);

  const SimmedPlay *play = get_best_simmed_play(sim_results);
  StringBuilder *move_string_builder = string_builder_create();
  string_builder_add_move_description(
      move_string_builder, simmed_play_get_move(play), config_get_ld(config));

  assert(strings_equal(string_builder_peek(move_string_builder), "8D JIBER"));

  config_destroy(config);
  string_builder_destroy(move_string_builder);
}

void test_sim_ctx(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 1 -threads 10 -iter 100 -scond none -seed 1768329572");
  const int ld_size = ld_get_size(config_get_ld(config));
  const int num_games = 3;
  SimCtx *sim_ctx = NULL;
  SimResults *sim_results = config_get_sim_results(config);
  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_size);
  Rack known_opp_rack;
  rack_set_dist_size_and_reset(&known_opp_rack, ld_size);
  StringBuilder *cmd_sb = string_builder_create();
  Rack leaves[2];
  rack_set_dist_size_and_reset(&leaves[0], ld_size);
  rack_set_dist_size_and_reset(&leaves[1], ld_size);
  for (int i = 0; i < num_games; i++) {
    load_and_exec_config_or_die(config, "newgame");
    int turn_num = 0;
    while (game_get_game_end_reason(config_get_game(config)) ==
               GAME_END_REASON_NONE &&
           bag_get_letters(game_get_bag(config_get_game(config))) >
               (RACK_SIZE * 2)) {
      const int player_index =
          game_get_player_on_turn_index(config_get_game(config));
      const int opp_index = 1 - player_index;

      return_rack_to_bag(config_get_game(config), 0);
      return_rack_to_bag(config_get_game(config), 1);
      draw_rack_from_bag(config_get_game(config), 0, &leaves[0]);
      draw_rack_from_bag(config_get_game(config), 1, &leaves[1]);
      draw_to_full_rack(config_get_game(config), player_index);
      return_rack_to_bag(config_get_game(config), opp_index);

      if (turn_num % 4 == 0) {
        rack_copy(&known_opp_rack, &leaves[opp_index]);
      } else {
        rack_reset(&known_opp_rack);
      }
      string_builder_clear(cmd_sb);
      string_builder_add_string(cmd_sb, "set -numplays ");
      string_builder_add_int(cmd_sb, turn_num % 5 + 2);
      string_builder_add_string(cmd_sb, " -sinfer ");
      if (turn_num % 6 == 5) {
        string_builder_add_string(cmd_sb, "true");
      } else {
        string_builder_add_string(cmd_sb, "false");
      }
      string_builder_add_string(cmd_sb, " -plies ");
      string_builder_add_int(cmd_sb, (turn_num + 3) % 5 + 1);

      load_and_exec_config_or_die(config, string_builder_peek(cmd_sb));
      load_and_exec_config_or_die(config, "gen");

      error_code_t status = config_simulate_and_return_status(
          config, &sim_ctx, &known_opp_rack, sim_results);
      assert(status == ERROR_STATUS_SUCCESS);
      sim_results_lock_and_sort_display_simmed_plays(sim_results);
      sim_results_unlock_display_infos(sim_results);
      const Move *best_move = simmed_play_get_move(
          sim_results_get_display_simmed_play(sim_results, 0));
      get_leave_for_move(best_move, config_get_game(config),
                         &leaves[player_index]);
      load_and_exec_config_or_die(config, "s");
      load_and_exec_config_or_die(config, "shm");
      sim_results_set_valid_for_current_game_state(sim_results, true);
      load_and_exec_config_or_die(config, "t");
      turn_num++;
    }
  }
  string_builder_destroy(cmd_sb);
  sim_ctx_destroy(sim_ctx);
  config_destroy(config);
}

void test_sim_endgame(void) {
  // Test that when the bag is empty, the simulator performs
  // only 1 iteration per move (sample_limit = num_moves, sample_minimum = 1)
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -plies 1 -numplays 37 "
                           "-threads 1 -minp 100 -iter 1000000 -scond none");

  load_and_exec_config_or_die(config, "cgp " VS_JEREMY_WITH_P2_RACK);
  load_and_exec_config_or_die(config, "r ??DDESW");
  load_and_exec_config_or_die(config, "gs");

  const int num_moves = move_list_get_count(config_get_move_list(config));
  const uint64_t iteration_count =
      sim_results_get_iteration_count(config_get_sim_results(config));

  assert(iteration_count == (uint64_t)num_moves);

  config_destroy(config);
}

// -sfinish after a rollout's last ply draws the bag's last tile: the finish
// must move-generate on that ply's cross-sets. With the opponent's rack known
// and 1 tile in the bag, a 1-ply rollout is one deterministic game: the
// candidate, then static plays to the end. After the pass, the opponent's
// reply (the last ply) empties the bag.
// The minimum gives every play at least two bag cycles, which must agree.
static void test_sim_finish_after_last_ply_empties_bag(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -plies 1 -numplays 6 -it 200 -minplayiterations 28 "
      "-scond none -tlim 0 -seed 7 -sinfer false -sfinish true -lamc false "
      "-rlamc false -savesettings false -hr false");
  load_and_exec_config_or_die(
      config, "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/"
              "E1D2EF3V4/F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/"
              "1GRADE1O1NOH3/WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 "
              "-lex NWL20");
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "addmoves pass");
  const Game *game = config_get_game(config);
  const int mover = game_get_player_on_turn_index(game);
  Rack known_opp_rack;
  rack_copy(&known_opp_rack, player_get_rack(game_get_player(game, 1 - mover)));
  SimResults *sim_results = config_get_sim_results(config);
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  ErrorStack *error_stack = error_stack_create();
  config_simulate(config, NULL, &known_opp_rack, sim_results, NULL, 0,
                  error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  MoveList *top = move_list_create(1);
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  bool found_pass = false;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    const Move *move = simmed_play_get_move(simmed_play);
    if (move_get_type(move) == GAME_EVENT_PASS) {
      found_pass = true;
    }
    Game *playout = game_duplicate(game);
    const Equity initial_spread =
        player_get_score(game_get_player(playout, mover)) -
        player_get_score(game_get_player(playout, 1 - mover));
    play_move(move, playout, NULL);
    while (!game_over(playout)) {
      play_move(get_top_equity_move(playout, top), playout, NULL);
    }
    const Equity final_spread =
        player_get_score(game_get_player(playout, mover)) -
        player_get_score(game_get_player(playout, 1 - mover));
    game_destroy(playout);
    const Stat *equity_stat = simmed_play_get_equity_stat(simmed_play);
    assert(stat_get_num_samples(equity_stat) >= 2);
    assert(within_epsilon(stat_get_mean(equity_stat),
                          equity_to_double(final_spread - initial_spread)));
    assert(within_epsilon(stat_get_stdev(equity_stat), 0.0));
  }
  assert(found_pass);
  move_list_destroy(top);
  config_destroy(config);
}

// -sfinish scores a game that ends within the rollout by its final spread,
// without leftover leaves, whether the game ends in the finish or on the
// rollout's last ply. With the opponent's rack known and both plays emptying
// the bag, each play's rollout is one deterministic game: the opponent's
// reply, then the mover goes out. With 2 plies the game ends on the last
// ply, with 3 in the finish; the equity is the final spread's change either
// way.
static void test_sim_finish_ended_game_has_no_leftover(const int plies) {
  StringBuilder *settings = string_builder_create();
  string_builder_add_formatted_string(
      settings,
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -plies %d -numplays 2 -it 12 -minplayiterations 2 "
      "-scond none -tlim 0 -seed 42 -sinfer false -sfinish true "
      "-sbagcycle false -lamc false -rlamc false -savesettings false -hr false",
      plies);
  Config *config = config_create_or_die(string_builder_peek(settings));
  string_builder_destroy(settings);
  load_and_exec_config_or_die(
      config, "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
              "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/"
              "4S8U1/12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 "
              "-lex CSW24");
  load_and_exec_config_or_die(config, "addmoves 3F OP.IN,3G P.ION");
  const Game *game = config_get_game(config);
  const int mover = game_get_player_on_turn_index(game);
  Rack known_opp_rack;
  rack_copy(&known_opp_rack, player_get_rack(game_get_player(game, 1 - mover)));
  SimResults *sim_results = config_get_sim_results(config);
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  ErrorStack *error_stack = error_stack_create();
  config_simulate(config, NULL, &known_opp_rack, sim_results, NULL, 0,
                  error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  MoveList *top = move_list_create(1);
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  assert(num_plays == 2);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    const Move *move = simmed_play_get_move(simmed_play);
    Game *playout = game_duplicate(game);
    const Equity initial_spread =
        player_get_score(game_get_player(playout, mover)) -
        player_get_score(game_get_player(playout, 1 - mover));
    play_move(move, playout, NULL);
    int game_plies = 0;
    while (!game_over(playout)) {
      play_move(get_top_equity_move(playout, top), playout, NULL);
      game_plies++;
    }
    // The opponent's reply and the mover's going out.
    assert(game_plies == 2);
    const Equity final_spread =
        player_get_score(game_get_player(playout, mover)) -
        player_get_score(game_get_player(playout, 1 - mover));
    game_destroy(playout);
    const Stat *equity_stat = simmed_play_get_equity_stat(simmed_play);
    assert(stat_get_num_samples(equity_stat) >= 2);
    assert(within_epsilon(stat_get_mean(equity_stat),
                          equity_to_double(final_spread - initial_spread)));
    assert(within_epsilon(stat_get_stdev(equity_stat), 0.0));
  }
  move_list_destroy(top);
  config_destroy(config);
}

void test_sim_avoid_prune(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 500 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");

  SimResults *sim_results = config_get_sim_results(config);

  // Mark arm index 3 as avoid-prune
  int arm_avoid_prune[] = {3};
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  ErrorStack *error_stack = error_stack_create();
  config_simulate(config, NULL, NULL, sim_results, arm_avoid_prune, 1,
                  error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_SUCCESS);
  error_stack_destroy(error_stack);

  const int winner_arm =
      bai_result_get_best_arm(sim_results_get_bai_result(sim_results));
  const uint64_t winner_count =
      stat_get_num_samples(simmed_play_get_equity_stat(
          sim_results_get_simmed_play(sim_results, winner_arm)));
  const uint64_t ap_count = stat_get_num_samples(
      simmed_play_get_equity_stat(sim_results_get_simmed_play(sim_results, 3)));
  assert(ap_count == winner_count);

  config_destroy(config);
}

void test_sim_avoid_prune_cmd(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 500 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  // "-" = empty opp rack; "8G QI" = avoid-prune move
  load_and_exec_config_or_die(config, "snoprune -, 8G QI");

  const SimResults *sim_results = config_get_sim_results(config);
  const int winner_arm =
      bai_result_get_best_arm(sim_results_get_bai_result(sim_results));
  const uint64_t winner_count =
      stat_get_num_samples(simmed_play_get_equity_stat(
          sim_results_get_simmed_play(sim_results, winner_arm)));

  const int num_plays = sim_results_get_number_of_plays(sim_results);
  bool found = false;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    StringBuilder *move_string_builder = string_builder_create();
    string_builder_add_move_description(move_string_builder,
                                        simmed_play_get_move(simmed_play),
                                        config_get_ld(config));
    if (strings_equal(string_builder_peek(move_string_builder), "8G QI")) {
      const uint64_t ap_count =
          stat_get_num_samples(simmed_play_get_equity_stat(simmed_play));
      assert(ap_count == winner_count);
      found = true;
    }
    string_builder_destroy(move_string_builder);
  }
  assert(found);
  config_destroy(config);
}

void test_sim_avoid_prune_multi(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 4 -iter 500 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");

  SimResults *sim_results = config_get_sim_results(config);

  // Mark arms 1, 5, and 9 as avoid-prune
  int arm_avoid_prune[] = {1, 5, 9};
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  ErrorStack *error_stack = error_stack_create();
  config_simulate(config, NULL, NULL, sim_results, arm_avoid_prune, 3,
                  error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_SUCCESS);
  error_stack_destroy(error_stack);

  const int winner_arm =
      bai_result_get_best_arm(sim_results_get_bai_result(sim_results));
  const uint64_t winner_count =
      stat_get_num_samples(simmed_play_get_equity_stat(
          sim_results_get_simmed_play(sim_results, winner_arm)));
  const int avoid_prune_arms[] = {1, 5, 9};
  for (int arm_idx = 0; arm_idx < 3; arm_idx++) {
    const uint64_t ap_count = stat_get_num_samples(simmed_play_get_equity_stat(
        sim_results_get_simmed_play(sim_results, avoid_prune_arms[arm_idx])));
    assert(ap_count == winner_count);
  }

  config_destroy(config);
}

// An exchange typed in another tile order than the move generator's is the
// listed exchange to snoprune too: it used to refuse ex QA, which addmoves
// had listed as ex AQ, as not among the plays.
static void test_sim_avoid_prune_exchange_order(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 200 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "addmoves ex QA");
  load_and_exec_config_or_die(config, "snoprune , ex QA");
  config_destroy(config);
}

// A move given twice, as the GUI gives a play it marked and that was also
// the play made at the turn, is never pruned like a move given once: it used
// to be refused as not among the plays.
static void test_sim_avoid_prune_duplicate(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 200 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack QUICKEN");
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "addmoves 8G QI,8g QI");
  load_and_exec_config_or_die(config, "snoprune , 8G QI,8g QI");
  config_destroy(config);
}

void test_sim_avoid_prune_cmd_multi(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 500 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack QUICKEN");
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "addmoves 8G QI,8H QI");
  // "-" = empty opp rack; "8G QI" and "8H QI" = comma-separated avoid-prune
  // moves. The comma is required because validated_moves_create splits on ','.
  load_and_exec_config_or_die(config, "snoprune -, 8G QI,8H QI");

  const SimResults *sim_results = config_get_sim_results(config);
  const int winner_arm =
      bai_result_get_best_arm(sim_results_get_bai_result(sim_results));
  const uint64_t winner_count =
      stat_get_num_samples(simmed_play_get_equity_stat(
          sim_results_get_simmed_play(sim_results, winner_arm)));

  const char *avoid_prune_moves[] = {"8G QI", "8H QI"};
  const int num_avoid_prune = 2;
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  int found_count = 0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    StringBuilder *move_string_builder = string_builder_create();
    string_builder_add_move_description(move_string_builder,
                                        simmed_play_get_move(simmed_play),
                                        config_get_ld(config));
    const char *move_str = string_builder_peek(move_string_builder);
    for (int ap_idx = 0; ap_idx < num_avoid_prune; ap_idx++) {
      if (strings_equal(move_str, avoid_prune_moves[ap_idx])) {
        const uint64_t ap_count =
            stat_get_num_samples(simmed_play_get_equity_stat(simmed_play));
        assert(ap_count == winner_count);
        found_count++;
      }
    }
    string_builder_destroy(move_string_builder);
  }
  assert(found_count == num_avoid_prune);
  config_destroy(config);
}

// Asserts that each of the moves, given as move descriptions, was simulated
// as often as the winner: none was pruned.
static void assert_snoprune_moves_unpruned(const Config *config,
                                           const char *const *moves,
                                           int num_moves) {
  const SimResults *sim_results = config_get_sim_results(config);
  const int winner_arm =
      bai_result_get_best_arm(sim_results_get_bai_result(sim_results));
  const uint64_t winner_count =
      stat_get_num_samples(simmed_play_get_equity_stat(
          sim_results_get_simmed_play(sim_results, winner_arm)));
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  int found_count = 0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    StringBuilder *move_string_builder = string_builder_create();
    string_builder_add_move_description(move_string_builder,
                                        simmed_play_get_move(simmed_play),
                                        config_get_ld(config));
    const char *move_str = string_builder_peek(move_string_builder);
    for (int ap_idx = 0; ap_idx < num_moves; ap_idx++) {
      if (strings_equal(move_str, moves[ap_idx])) {
        const uint64_t ap_count =
            stat_get_num_samples(simmed_play_get_equity_stat(simmed_play));
        assert(ap_count == winner_count);
        found_count++;
      }
    }
    string_builder_destroy(move_string_builder);
  }
  assert(found_count == num_moves);
}

void test_snoprune_with_opp_rack_and_mixed_coords(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 500 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  // Add both moves explicitly to ensure they appear in the move list.
  // "H8 QI" uses letter-first coordinates (vertical play at the center
  // square), "8H QI" uses number-first coordinates (horizontal play at
  // the center square). Together they verify that the snoprune parser
  // accepts both coordinate formats.
  load_and_exec_config_or_die(config, "addmoves H8 QI,8H QI");
  const char *avoid_prune_moves[] = {"H8 QI", "8H QI"};
  // "AB" is a non-empty, non-"-" opp rack.
  load_and_exec_config_or_die(config, "snoprune AB, H8 QI,8H QI");
  assert_snoprune_moves_unpruned(config, avoid_prune_moves, 2);
  // The period format peg takes, with no rack and no leading comma, and
  // after a rack.
  load_and_exec_config_or_die(config, "snoprune H8.QI,8H.QI");
  assert_snoprune_moves_unpruned(config, avoid_prune_moves, 2);
  load_and_exec_config_or_die(config, "snoprune AB,H8.QI, 8H QI");
  assert_snoprune_moves_unpruned(config, avoid_prune_moves, 2);
  config_destroy(config);
}

void test_sim_avoid_prune_errors(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 500 -scond none");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  // 8H QATERS is a phony using rack tiles AEIQRST (minus I) starting at H8.
  // It passes move validation (phonies allowed, start square occupied) but
  // is not in the generated NWL20 move list.
  assert_config_exec_status(config, "snoprune -, 8H QATERS",
                            ERROR_STATUS_SIM_AVOID_PRUNE_MOVE_NOT_FOUND);
  assert_config_exec_status(config, "snoprune A-A, 8H QATERS",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  // "H8" alone (no tiles) causes validated_moves_create to fail with
  // MISSING_FIELDS, exercising the validated_moves_destroy-on-error path.
  assert_config_exec_status(config, "snoprune -, H8",
                            ERROR_STATUS_MOVE_VALIDATION_MISSING_FIELDS);
  // Missing comma: snoprune_arg is non-empty but has no comma separator.
  assert_config_exec_status(config, "snoprune PASS",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  config_destroy(config);
}

void test_snoprune_exchange_and_pass(void) {
  // Verify that EXCH and PASS moves work as avoid-prune targets using the
  // comma-prefix format (no rack specified). The old digit-based heuristic
  // would have misparsed "EXCH AE" or "PASS" as rack tokens.
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 200 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  // Add EXCH AE and PASS explicitly; they won't appear in the top-15 list for
  // rack AEIQRST on an empty board.
  load_and_exec_config_or_die(config, "addmoves ex AE,pass");
  // Avoid-prune EXCH AE with no rack specified (comma-prefix syntax).
  load_and_exec_config_or_die(config, "snoprune , ex AE");

  const SimResults *sim_results = config_get_sim_results(config);
  const int winner_arm =
      bai_result_get_best_arm(sim_results_get_bai_result(sim_results));
  const uint64_t winner_count =
      stat_get_num_samples(simmed_play_get_equity_stat(
          sim_results_get_simmed_play(sim_results, winner_arm)));

  const int num_plays = sim_results_get_number_of_plays(sim_results);
  bool found_exch = false;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    StringBuilder *move_string_builder = string_builder_create();
    string_builder_add_move_description(move_string_builder,
                                        simmed_play_get_move(simmed_play),
                                        config_get_ld(config));
    if (strings_equal(string_builder_peek(move_string_builder), "(Exch AE)")) {
      const uint64_t ap_count =
          stat_get_num_samples(simmed_play_get_equity_stat(simmed_play));
      assert(ap_count == winner_count);
      found_exch = true;
    }
    string_builder_destroy(move_string_builder);
  }
  assert(found_exch);
  config_destroy(config);

  // Now test PASS with no rack specified.
  config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 2 -threads 1 -iter 200 -scond none -seed 42");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "addmoves pass");
  load_and_exec_config_or_die(config, "snoprune , pass");

  sim_results = config_get_sim_results(config);
  const int winner_arm2 =
      bai_result_get_best_arm(sim_results_get_bai_result(sim_results));
  const uint64_t winner_count2 =
      stat_get_num_samples(simmed_play_get_equity_stat(
          sim_results_get_simmed_play(sim_results, winner_arm2)));

  const int num_plays2 = sim_results_get_number_of_plays(sim_results);
  bool found_pass = false;
  for (int play_idx = 0; play_idx < num_plays2; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    StringBuilder *move_string_builder = string_builder_create();
    string_builder_add_move_description(move_string_builder,
                                        simmed_play_get_move(simmed_play),
                                        config_get_ld(config));
    if (strings_equal(string_builder_peek(move_string_builder), "(Pass)")) {
      const uint64_t ap_count =
          stat_get_num_samples(simmed_play_get_equity_stat(simmed_play));
      assert(ap_count == winner_count2);
      found_pass = true;
    }
    string_builder_destroy(move_string_builder);
  }
  assert(found_pass);
  config_destroy(config);
}

void test_sim_best_move_equity_tiebreak(void) {
  // Regression for best-move selection under the pure-win% utility default
  // (uspread = 0). BAI's sample utility is then the raw 0/0.5/1 win outcome,
  // which loses all gradient once win% saturates: in this fully-determined
  // endgame (empty bag, both racks known) every candidate's rollout returns
  // a loss, every arm's sample mean is identical, and BAI's "best arm" is
  // effectively arbitrary. Game-pair autoplay measured this bleeding 5-60+
  // points per decided turn (in this exact position it played the rank-7
  // 28-point SKEIN over the 48-point E8 (A)KES). sim_results_get_best_move
  // must fall back to the win%-with-equity-tiebreak comparator so the
  // played move is the equity-best arm among the win%-tied field.
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 15 -plies 4 -threads 1 -iter 1000 -seed 42 "
      "-uwin 1 -uspread 0 -uspreadscale 100");
  load_and_exec_config_or_die(
      config, "cgp IMSHI2F7/2A2B1I3PROG/2G2UPS5B1/2OU1TEC2MEAT1/2uN1AE1WRAXLED/"
              "2IT1N4l2C1/2NO1O1OILIEST1/3WANTY2G1A2/2JA1E3AN1V2/1VAR5ZE1ORT/"
              "1RID5OD1Y2/HI13/EL13/L14/E14 EFIKNRS/DEEOQUU 330/478 0");
  load_and_exec_config_or_die(config, "gen");
  SimResults *sim_results = config_get_sim_results(config);
  const error_code_t status =
      config_simulate_and_return_status(config, NULL, NULL, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  const Move *best = sim_results_get_best_move(sim_results);
  assert(best != NULL);
  StringBuilder *move_string_builder = string_builder_create();
  string_builder_add_move_description(move_string_builder, best,
                                      config_get_ld(config));
  printf("equity tiebreak best move: %s (score %d)\n",
         string_builder_peek(move_string_builder),
         equity_to_int(move_get_score(best)));
  assert(strings_equal(string_builder_peek(move_string_builder), "E8 .KES"));
  assert(equity_to_int(move_get_score(best)) == 48);
  string_builder_destroy(move_string_builder);
  config_destroy(config);
}

void test_sim_show_bu(void) {
  // Regression for the -showbu flag: it must parse correctly, default to
  // false, and gate the BU column in the rendered sim-results string. BU is
  // still omitted even when -showbu is true if the sim used a zero spread
  // weight, since BU would then be identical to Wp.
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 score -s2 score -r1 all -r2 all "
      "-numplays 5 -plies 2 -threads 1 -iter 200 -uspread 0.5");
  assert(!config_get_show_bu(config));
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  SimResults *sim_results = config_get_sim_results(config);
  error_code_t status =
      config_simulate_and_return_status(config, NULL, NULL, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);

  char *sim_str_default = sim_results_get_string(
      config_get_game(config), sim_results, 5, 2, -1, -1, NULL, 0, false, false,
      config_get_show_bu(config), NULL);
  assert(!has_substring(sim_str_default, "BU"));
  free(sim_str_default);

  load_and_exec_config_or_die(config, "set -showbu true");
  assert(config_get_show_bu(config));

  char *sim_str_shown = sim_results_get_string(
      config_get_game(config), sim_results, 5, 2, -1, -1, NULL, 0, false, false,
      config_get_show_bu(config), NULL);
  assert(has_substring(sim_str_shown, "BU"));
  free(sim_str_shown);

  // -showbu true still hides BU when the sim itself used a zero spread
  // weight, since BU is then identical to Wp.
  load_and_exec_config_or_die(config, "set -uspread 0");
  status = config_simulate_and_return_status(config, NULL, NULL, sim_results);
  assert(status == ERROR_STATUS_SUCCESS);
  char *sim_str_zero_spread = sim_results_get_string(
      config_get_game(config), sim_results, 5, 2, -1, -1, NULL, 0, false, false,
      config_get_show_bu(config), NULL);
  assert(!has_substring(sim_str_zero_spread, "BU"));
  free(sim_str_zero_spread);

  config_destroy(config);
}

// Fills args exactly as config_simulate does, but with resume_results set so
// the sim accumulates onto sim_results instead of resetting it.
static void simulate_resuming(const Config *config, SimResults *sim_results) {
  const int ld_size = ld_get_size(config_get_ld(config));
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack nontarget_known_tiles;
  rack_set_dist_size_and_reset(&nontarget_known_tiles, ld_size);
  Rack target_known_inference_tiles;
  rack_set_dist_size_and_reset(&target_known_inference_tiles, ld_size);
  SimArgs sim_args;
  config_fill_sim_args(config, NULL, &target_played_tiles,
                       &nontarget_known_tiles, &target_known_inference_tiles,
                       &sim_args);
  // As in config_simulate: the test position has no prior move to infer from.
  sim_args.use_inference = false;
  sim_args.resume_results = true;
  ErrorStack *error_stack = error_stack_create();
  simulate_without_ctx(&sim_args, sim_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
}

static void assert_simmed_plays_identical(const SimResults *sim_results_a,
                                          const SimResults *sim_results_b) {
  const int num_plays = sim_results_get_number_of_plays(sim_results_a);
  assert(num_plays == sim_results_get_number_of_plays(sim_results_b));
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *play_a =
        sim_results_get_simmed_play(sim_results_a, play_idx);
    const SimmedPlay *play_b =
        sim_results_get_simmed_play(sim_results_b, play_idx);
    const Stat *equity_a = simmed_play_get_equity_stat(play_a);
    const Stat *equity_b = simmed_play_get_equity_stat(play_b);
    assert(stat_get_num_samples(equity_a) == stat_get_num_samples(equity_b));
    assert(within_epsilon(stat_get_mean(equity_a), stat_get_mean(equity_b)));
    assert(within_epsilon(stat_get_mean(simmed_play_get_win_pct_stat(play_a)),
                          stat_get_mean(simmed_play_get_win_pct_stat(play_b))));
  }
}

// Sims the position after an exchange of 6 with inference, as
// config_simulate does, with the inference's cutoff optimization on or off.
static void simulate_after_exchange(Config *config, bool use_cutoff,
                                    SimResults *sim_results) {
  load_and_exec_config_or_die(config, "set -seed 10");
  const int ld_size = ld_get_size(config_get_ld(config));
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack nontarget_known_tiles;
  rack_set_dist_size_and_reset(&nontarget_known_tiles, ld_size);
  Rack target_known_inference_tiles;
  rack_set_dist_size_and_reset(&target_known_inference_tiles, ld_size);
  SimArgs sim_args;
  config_fill_sim_args(config, NULL, &target_played_tiles,
                       &nontarget_known_tiles, &target_known_inference_tiles,
                       &sim_args);
  // Simulation runs its inference with the cutoff optimization.
  assert(sim_args.use_inference);
  assert(sim_args.inference_args.use_inference_cutoff_optimization);
  sim_args.inference_args.use_inference_cutoff_optimization = use_cutoff;
  ErrorStack *error_stack = error_stack_create();
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  simulate_without_ctx(&sim_args, sim_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
}

// The inference a sim runs gives the same racks with and without the cutoff
// optimization, so the sim comes out the same.
void test_sim_with_inference_cutoff(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 4 -plies 2 -threads 1 -iter 200 -scond none -sinfer true "
      "-ima 5");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  assert(test_parse_gcg("exchange_with_seven_in_bag", config,
                        config_get_game_history(config)) ==
         ERROR_STATUS_SUCCESS);
  game_play_to_end_or_die(config_get_game_history(config),
                          config_get_game(config));
  load_and_exec_config_or_die(config, "gen");
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  SimResults *with_cutoff =
      sim_results_create(convert_user_cutoff_to_cutoff(0.005));
  SimResults *without_cutoff =
      sim_results_create(convert_user_cutoff_to_cutoff(0.005));
  simulate_after_exchange(config, true, with_cutoff);
  simulate_after_exchange(config, false, without_cutoff);
  assert(sim_results_get_num_infer_leaves(with_cutoff) > 0);
  assert(sim_results_get_num_infer_leaves(with_cutoff) ==
         sim_results_get_num_infer_leaves(without_cutoff));
  assert(sim_results_get_iteration_count(with_cutoff) ==
         sim_results_get_iteration_count(without_cutoff));
  assert_simmed_plays_identical(with_cutoff, without_cutoff);
  sim_results_destroy(with_cutoff);
  sim_results_destroy(without_cutoff);
  config_destroy(config);
}

// Sims the position after an exchange of 6 as simulate_after_exchange does,
// but with inference args that can't be inferred from (an exchange that
// scored), so the sim succeeds only by taking the inference the config's
// inference results already hold. Returns the sim's error status.
static error_code_t simulate_after_exchange_with_bad_inference_args(
    Config *config, bool use_precomputed_inference, SimResults *sim_results) {
  load_and_exec_config_or_die(config, "set -seed 10");
  const int ld_size = ld_get_size(config_get_ld(config));
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack nontarget_known_tiles;
  rack_set_dist_size_and_reset(&nontarget_known_tiles, ld_size);
  Rack target_known_inference_tiles;
  rack_set_dist_size_and_reset(&target_known_inference_tiles, ld_size);
  SimArgs sim_args;
  config_fill_sim_args(config, NULL, &target_played_tiles,
                       &nontarget_known_tiles, &target_known_inference_tiles,
                       &sim_args);
  assert(sim_args.use_inference);
  assert(!sim_args.use_precomputed_inference);
  sim_args.use_precomputed_inference = use_precomputed_inference;
  sim_args.inference_args.use_game_history = false;
  sim_args.inference_args.target_num_exch = 6;
  sim_args.inference_args.target_score = int_to_equity(10);
  ErrorStack *error_stack = error_stack_create();
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  simulate_without_ctx(&sim_args, sim_results, error_stack);
  const error_code_t status = error_stack_top(error_stack);
  error_stack_destroy(error_stack);
  return status;
}

// A sim told its inference is precomputed samples from the inference results
// as given, without inferring again, and comes out as the sim that inferred
// them did.
void test_sim_with_precomputed_inference(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 4 -plies 2 -threads 1 -iter 200 -scond none -sinfer true "
      "-ima 5");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  assert(test_parse_gcg("exchange_with_seven_in_bag", config,
                        config_get_game_history(config)) ==
         ERROR_STATUS_SUCCESS);
  game_play_to_end_or_die(config_get_game_history(config),
                          config_get_game(config));
  load_and_exec_config_or_die(config, "gen");
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  SimResults *inferred =
      sim_results_create(convert_user_cutoff_to_cutoff(0.005));
  SimResults *precomputed =
      sim_results_create(convert_user_cutoff_to_cutoff(0.005));
  // The first sim infers, leaving its inference in the config's results.
  simulate_after_exchange(config, true, inferred);
  assert(sim_results_get_num_infer_leaves(inferred) > 0);
  // Inferring from the bad args fails, so the next sim can't be inferring.
  const error_code_t inferring_status =
      simulate_after_exchange_with_bad_inference_args(config, false,
                                                      precomputed);
  assert(inferring_status != ERROR_STATUS_SUCCESS);
  // That failure came at the args check, before the inference results were
  // reset, so they still hold the first sim's inference.
  const error_code_t precomputed_status =
      simulate_after_exchange_with_bad_inference_args(config, true,
                                                      precomputed);
  assert(precomputed_status == ERROR_STATUS_SUCCESS);
  assert(sim_results_get_num_infer_leaves(precomputed) ==
         sim_results_get_num_infer_leaves(inferred));
  assert(sim_results_get_iteration_count(precomputed) ==
         sim_results_get_iteration_count(inferred));
  assert_simmed_plays_identical(inferred, precomputed);
  sim_results_destroy(inferred);
  sim_results_destroy(precomputed);
  config_destroy(config);
}

// Sims one play against an inference of two equally likely leaves and
// checks the play's win rate against the exact mixture over the opponent's
// full racks. The unseen pool is EGILNRSY, so the leave EGLNRS draws its
// seventh tile from I and Y, and GLNRSY draws it from E and I: the full rack
// is GILNRSY with probability 1/4, EGLNRSY with 1/2 and EGILNRS with 1/4.
// The rollouts reach the end of the game, so each full rack gives a fixed
// result, and the sampled sim must land on their weighted mean. A draw that
// depends on which leave was sampled moves the win rate well outside the
// tolerance. With mirrored, the seats are swapped, so the opponent draws
// from the other end of the bag. With after_exchange, the leaves are what an
// exchange kept: EGLNRS threw back the I and GLNRSY the E, tiles the
// opponent cannot have drawn again, which leaves each one seventh tile, so
// that the full rack is GILNRSY or EGLNRSY with probability 1/2 each.
static void assert_inferred_leave_draws_uniformly(const bool mirrored,
                                                  const bool after_exchange) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -plies 4 -numplays 100");
  load_and_exec_config_or_die(
      config,
      mirrored
          ? "cgp 7W6W/7U5LI/7D4KIF/MAISTERS4ONE/3HUE6BO1/1PrEPLAN1VOG1C1/"
            "6HEJAB2U1/3LOUIE1GAROTE/2QI10R/3pARROTY4I/2FAX2T6N/"
            "5ANTECEDE1I/7A6T/7V6E/7A6S DDIMNOO/EILRSYZ 417/375 0 -lex CSW24;"
          : "cgp 7W6W/7U5LI/7D4KIF/MAISTERS4ONE/3HUE6BO1/1PrEPLAN1VOG1C1/"
            "6HEJAB2U1/3LOUIE1GAROTE/2QI10R/3pARROTY4I/2FAX2T6N/"
            "5ANTECEDE1I/7A6T/7V6E/7A6S EILRSYZ/DDIMNOO 375/417 0 -lex CSW24;");
  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  if (mirrored) {
    ValidatedMoves *pass =
        validated_moves_create(game, 0, "pass", false, true, error_stack);
    assert(error_stack_is_empty(error_stack));
    play_move(validated_moves_get_move(pass, 0), game, NULL);
    validated_moves_destroy(pass);
  }
  const int opp_index = mirrored ? 1 : 0;
  ValidatedMoves *previous = validated_moves_create(game, opp_index, "14N Z.",
                                                    false, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  play_move(validated_moves_get_move(previous, 0), game, NULL);
  validated_moves_destroy(previous);
  assert(game_get_player_on_turn_index(game) == 1 - opp_index);
  load_and_exec_config_or_die(config, "gen");
  MoveList *only_play = move_list_create(1);
  move_list_add_move(only_play,
                     move_list_get_move(config_get_move_list(config), 0));

  InferenceResults *inference_results = inference_results_create(NULL);
  AliasMethod *alias_method =
      inference_results_get_alias_method(inference_results);
  const char *leaves[] = {"EGLNRS", "GLNRSY"};
  const char *exchanged_tiles[] = {"I", "E"};
  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_get_size(ld));
  Rack exchanged;
  rack_set_dist_size_and_reset(&exchanged, ld_get_size(ld));
  for (int leave_idx = 0; leave_idx < 2; leave_idx++) {
    rack_set_to_string(ld, &rack, leaves[leave_idx]);
    if (after_exchange) {
      rack_set_to_string(ld, &exchanged, exchanged_tiles[leave_idx]);
      alias_method_add_exchange(alias_method, &rack, &exchanged, 1);
    } else {
      alias_method_add_rack(alias_method, &rack, 1);
    }
  }
  const bool tables_generated = alias_method_generate_tables(alias_method);
  assert(tables_generated);

  enum { NUM_FULL_RACKS = 3, NUM_SAMPLED_ROLLOUTS = 8192 };
  const char *full_racks[NUM_FULL_RACKS] = {"GILNRSY", "EGLNRSY", "EGILNRS"};
  const double full_rack_probs_after_play[NUM_FULL_RACKS] = {0.25, 0.5, 0.25};
  const double full_rack_probs_after_exchange[NUM_FULL_RACKS] = {0.5, 0.5, 0.0};
  const double *full_rack_probs = after_exchange
                                      ? full_rack_probs_after_exchange
                                      : full_rack_probs_after_play;
  SimCtx *sim_ctx = NULL;
  SimResults *sim_results = sim_results_create(0);
  double expected_win = 0.0;
  double expected_win_after_play = 0.0;
  double min_win = 1.0;
  double max_win = 0.0;
  for (int sim_idx = 0; sim_idx <= NUM_FULL_RACKS; sim_idx++) {
    const bool sample_leave = sim_idx == NUM_FULL_RACKS;
    rack_reset(&rack);
    if (!sample_leave) {
      rack_set_to_string(ld, &rack, full_racks[sim_idx]);
    }
    SimArgs sim_args;
    config_fill_sim_args(config, &rack, NULL, NULL, NULL, &sim_args);
    sim_args.use_inference = sample_leave;
    sim_args.use_precomputed_inference = sample_leave;
    sim_args.inference_results = inference_results;
    sim_args.move_list = only_play;
    sim_args.num_plays = 1;
    sim_args.seed = 2120000002;
    // One rollout per sample, so that every draw is its own shuffle.
    sim_args.bag_cycle = false;
    sim_args.bai_options.threshold = BAI_THRESHOLD_NONE;
    sim_args.bai_options.sampling_rule = BAI_SAMPLING_RULE_ROUND_ROBIN;
    sim_args.bai_options.sample_minimum = 1;
    sim_args.bai_options.sample_limit = sample_leave ? NUM_SAMPLED_ROLLOUTS : 1;
    sim_args.bai_options.time_limit_seconds = 0;
    thread_control_set_status(sim_args.thread_control,
                              THREAD_CONTROL_STATUS_STARTED);
    simulate(&sim_args, &sim_ctx, sim_results, error_stack);
    assert(error_stack_is_empty(error_stack));
    const SimmedPlay *simmed_play = sim_results_get_simmed_play(sim_results, 0);
    assert(simmed_play_get_num_rollouts(simmed_play) ==
           sim_args.bai_options.sample_limit);
    const double win = stat_get_mean(simmed_play_get_win_pct_stat(simmed_play));
    if (sample_leave) {
      // The full racks must disagree, or any draw would pass.
      assert(max_win - min_win > 0.5);
      // The tiles thrown back must matter, or drawing them again would pass.
      assert(!after_exchange ||
             fabs(expected_win - expected_win_after_play) > 0.1);
      // Five standard errors of the sampled mean at this many rollouts.
      assert(fabs(win - expected_win) < 0.025);
    } else {
      expected_win += full_rack_probs[sim_idx] * win;
      expected_win_after_play += full_rack_probs_after_play[sim_idx] * win;
      min_win = win < min_win ? win : min_win;
      max_win = win > max_win ? win : max_win;
    }
  }
  sim_ctx_destroy(sim_ctx);
  sim_results_destroy(sim_results);
  inference_results_destroy(inference_results);
  move_list_destroy(only_play);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

void test_sim_inferred_leave_draws_uniformly(void) {
  assert_inferred_leave_draws_uniformly(false, false);
  assert_inferred_leave_draws_uniformly(true, false);
  assert_inferred_leave_draws_uniformly(false, true);
  assert_inferred_leave_draws_uniformly(true, true);
}

// A resumed sim continues accumulating onto the existing samples, and a
// duplicated SimResults resumes exactly as the original would: the duplicate
// copies each play's PRNG state rather than reseeding it.
void test_sim_resume(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -s1 score -s2 score -r1 "
                           "all -r2 all -numplays 8 -plies "
                           "2 -threads 1 -iter 200 -scond none -seed 10");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  load_and_exec_config_or_die(config, "rack AEIQRST");
  load_and_exec_config_or_die(config, "gen");
  SimResults *sim_results = config_get_sim_results(config);
  assert(config_simulate_and_return_status(config, NULL, NULL, sim_results) ==
         ERROR_STATUS_SUCCESS);
  const uint64_t first_run_iterations =
      sim_results_get_iteration_count(sim_results);
  assert(first_run_iterations > 0);

  SimResults *duplicate = sim_results_duplicate(sim_results);
  assert(sim_results_get_iteration_count(duplicate) == first_run_iterations);
  assert_simmed_plays_identical(sim_results, duplicate);

  simulate_resuming(config, sim_results);
  assert(sim_results_get_iteration_count(sim_results) > first_run_iterations);

  simulate_resuming(config, duplicate);
  assert(sim_results_get_iteration_count(duplicate) ==
         sim_results_get_iteration_count(sim_results));
  assert_simmed_plays_identical(sim_results, duplicate);

  // Without resume_results the sim starts over as before.
  assert(config_simulate_and_return_status(config, NULL, NULL, sim_results) ==
         ERROR_STATUS_SUCCESS);
  assert(sim_results_get_iteration_count(sim_results) == first_run_iterations);

  sim_results_destroy(duplicate);
  config_destroy(config);
}

// Runs the simulation of the player on turn as autoplay's simulating player
// does, under a movegen budget for the move of `limit` generations, of which
// `spent` are gone before it starts, and returns the play it chose. What
// stops the simulation is the budget, which each of its threads checks after
// every sample, and never a clock: on one thread it stops at the same sample
// on any machine, in any build.
static const Move *get_top_simming_move_within_budget(
    Game *game, MoveList *move_list, SimArgs *sim_args, SimCtx **sim_ctx,
    SimResults *sim_results, uint64_t limit, uint64_t spent) {
  MovegenBudget budget;
  movegen_budget_init(&budget, limit);
  atomic_store(&budget.spent, spent);
  ErrorStack *error_stack = error_stack_create();
  bool simulated = false;
  MovegenBudget *previous = gen_set_movegen_budget(&budget);
  const Move *move = get_top_simming_move(game, move_list, sim_args, sim_ctx,
                                          sim_results, &simulated, error_stack);
  (void)gen_set_movegen_budget(previous);
  assert(error_stack_is_empty(error_stack));
  assert(move != NULL && simulated);
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_MOVEGEN_BUDGET);
  error_stack_destroy(error_stack);
  return move;
}

// Checks a simulation that its budget stopped before every play had a sample
// against sorted_plays, its plays in descending order of static equity: the
// play it chose is the best static play, whichever plays it sampled. Returns
// the number of plays it sampled.
static int
assert_starved_sim_chose_top_static_play(const SimResults *sim_results,
                                         const MoveList *sorted_plays,
                                         const Move *chosen) {
  const int num_plays = move_list_get_count(sorted_plays);
  assert(sim_results_get_number_of_plays(sim_results) == num_plays);
  int num_sampled = 0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    if (simmed_play_get_num_rollouts(
            sim_results_get_simmed_play(sim_results, play_idx)) > 0) {
      num_sampled++;
    }
  }
  assert(num_sampled < num_plays);
  assert(!sim_results_all_plays_sampled(sim_results));
  assert(compare_moves_without_equity(
             chosen, move_list_get_move(sorted_plays, 0), true) == -1);
  return num_sampled;
}

// Checks that a simulation on one thread simulated sorted_plays in their
// order, and that the plays it sampled are the first num_sampled of them: it
// gives its plays their first samples in the order of its list.
static void assert_sim_sampled_top_static_plays(const SimResults *sim_results,
                                                const MoveList *sorted_plays,
                                                int num_sampled) {
  const int num_plays = move_list_get_count(sorted_plays);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    assert_moves_are_equal(simmed_play_get_move(simmed_play),
                           move_list_get_move(sorted_plays, play_idx));
    assert((simmed_play_get_num_rollouts(simmed_play) > 0) ==
           (play_idx < num_sampled));
  }
}

// A simulating player whose movegen budget for the move stops its simulation
// before every play has a sample plays the best static play: the simulation
// has not chosen among its plays, and the first play of the player's move
// list stands in for its choice.
//
// Such a player used to play poorly, for two reasons. Generated moves come as
// a min-heap, the worst play kept first, and the simulation gives its plays
// their first samples in the order of the list: simulated in that order, the
// player chose among its worst plays, and played the very worst when it had
// no sample at all. And with the list best first, it still chose among the
// few plays it had sampled, which on several threads need not be the best
// static plays.
//
// The budgets below are spent by a thread's first charge, if not before. A
// thread charges its generations MOVEGEN_BUDGET_BATCH (move_gen.c, 16) at a
// time and looks at the budget between samples, so a simulation on one thread
// takes one bag-cycled sample, which makes more generations than that, or as
// many single-rollout samples as make that many generations. The numbers of
// plays sampled are therefore asserted only as relations.
// A status shown while a sim starts renders its plays as soon as they are
// reset. The racks change with them, so the leaves come out of the rack the
// plays are made from: before, the previous sim's rack stayed until the
// simmer set the new one, and a leave taken out of it wrapped a tile count to
// 65535 and printed that letter 65535 times.
static void test_sim_reset_sets_racks_with_plays(void) {
  Config *config =
      config_create_or_die("set -lex NWL20 -wmp true -numplays 15 -plies 2");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  SimResults *sim_results =
      sim_results_create(convert_user_cutoff_to_cutoff(0.005));
  // Results nothing has simulated have taken no time, however long they wait.
  ctime_nap(1.0);
  assert(bai_result_get_elapsed_seconds(
             sim_results_get_bai_result(sim_results)) == 0.0);
  const int ld_size = ld_get_size(ld);
  Rack known_opp_rack;
  rack_set_dist_size_and_reset(&known_opp_rack, ld_size);
  rack_set_to_string(ld, &known_opp_rack, "EIO");

  load_and_exec_config_or_die(config, "rack AEINRST");
  load_and_exec_config_or_die(config, "gen");
  const MoveList *move_list = config_get_move_list(config);
  sim_results_reset(move_list, sim_results, 2, 0, false,
                    move_list_get_rack(move_list), &known_opp_rack);
  assert(racks_are_equal(sim_results_get_rack(sim_results),
                         move_list_get_rack(move_list)));
  assert(racks_are_equal(sim_results_get_known_opp_rack(sim_results),
                         &known_opp_rack));

  // As the first sim left it once it finished.
  bai_result_set_status(sim_results_get_bai_result(sim_results),
                        BAI_RESULT_STATUS_SAMPLE_LIMIT);

  // Plays none of whose tiles but the A are in the first rack.
  load_and_exec_config_or_die(config, "rack BCDGLOU");
  load_and_exec_config_or_die(config, "gen");
  move_list = config_get_move_list(config);
  Rack second_rack = *move_list_get_rack(move_list);
  sim_results_reset(move_list, sim_results, 2, 0, false, &second_rack, NULL);
  assert(racks_are_equal(sim_results_get_rack(sim_results), &second_rack));
  assert(rack_is_empty(sim_results_get_known_opp_rack(sim_results)));
  char *status = sim_results_get_string(game, sim_results, 15, 2, -1, -1, NULL,
                                        0, false, false, false, NULL);
  assert(has_substring(status, "Showing 15 of"));
  assert(strlen(status) < 4000);
  free(status);

  // The status the reset leaves says the sim is running, timed from the
  // reset: before, it kept the last sim's, or the time since the results
  // were made.
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_NONE);
  ctime_nap(0.01);
  const double elapsed =
      bai_result_get_elapsed_seconds(sim_results_get_bai_result(sim_results));
  assert(elapsed > 0.0 && elapsed < 1.0);

  // A resumed sim's reset keeps the racks the results have.
  sim_results_reset(move_list, sim_results, 2, 0, false, NULL, NULL);
  assert(racks_are_equal(sim_results_get_rack(sim_results), &second_rack));

  sim_results_destroy(sim_results);
  config_destroy(config);
}

static void test_sim_starved_plays_top_static_play(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -pl1 2 -np1 15 -i1 1000000 -sc1 none -si1 false -tl1 0");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "DEGUUVW/AEINRST 0/0 0 -lex CSW21;");
  ErrorStack *error_stack = error_stack_create();
  // As a simulation loads it, lazily: the win percentages sim_args point at.
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  Game *game = config_get_game(config);

  // Player 1's simulation in autoplay, of the fifteen best static plays.
  SimArgs sim_args;
  config_fill_autoplay_player_sim_args(config, 0, &sim_args);
  assert(sim_args.num_plays == STARVED_SIM_NUM_PLAYS);
  assert(sim_args.num_threads == 1);
  MoveList *move_list = move_list_create(STARVED_SIM_NUM_PLAYS);
  sim_args.move_list = move_list;
  sim_args.game = game;
  sim_args.seed = 42;
  SimResults *sim_results = sim_results_create(sim_args.bai_options.cutoff);
  SimCtx *sim_ctx = NULL;

  // The same plays in descending order of static equity.
  MoveList *sorted_plays = move_list_create(STARVED_SIM_NUM_PLAYS);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = sorted_plays,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(sorted_plays);
  assert(move_list_get_count(sorted_plays) == STARVED_SIM_NUM_PLAYS);
  // The order is only visible when the best play is not also the worst.
  assert(move_get_equity(move_list_get_move(sorted_plays, 0)) >
         move_get_equity(
             move_list_get_move(sorted_plays, STARVED_SIM_NUM_PLAYS - 1)));

  // A budget already spent, as when the player's inference took all of it:
  // the simulation samples nothing.
  const Move *chosen = get_top_simming_move_within_budget(
      game, move_list, &sim_args, &sim_ctx, sim_results, 1, 1);
  const int num_sampled_spent = assert_starved_sim_chose_top_static_play(
      sim_results, sorted_plays, chosen);
  assert(num_sampled_spent == 0);
  assert_sim_sampled_top_static_plays(sim_results, sorted_plays,
                                      num_sampled_spent);
  // The player's move list is left best first too, for callers that read its
  // first play as the top static play.
  for (int play_idx = 0; play_idx < STARVED_SIM_NUM_PLAYS; play_idx++) {
    assert_moves_are_equal(move_list_get_move(move_list, play_idx),
                           move_list_get_move(sorted_plays, play_idx));
  }

  // A budget the first bag-cycled sample spends.
  assert(sim_args.bag_cycle);
  chosen = get_top_simming_move_within_budget(game, move_list, &sim_args,
                                              &sim_ctx, sim_results, 1, 0);
  const int num_sampled_cycled = assert_starved_sim_chose_top_static_play(
      sim_results, sorted_plays, chosen);
  assert(num_sampled_cycled > 0);
  assert_sim_sampled_top_static_plays(sim_results, sorted_plays,
                                      num_sampled_cycled);

  // The same budget with single-rollout samples, which gets through several
  // plays, the best static ones. The play is the best static play whatever
  // their samples say, and under at least one of the seeds they favor
  // another play.
  sim_args.bag_cycle = false;
  int num_sampled_plain = 0;
  bool samples_favored_another_play = false;
  for (int seed_idx = 0; seed_idx < STARVED_SIM_NUM_SEEDS; seed_idx++) {
    sim_args.seed = 42 + (uint64_t)seed_idx;
    chosen = get_top_simming_move_within_budget(game, move_list, &sim_args,
                                                &sim_ctx, sim_results, 1, 0);
    num_sampled_plain = assert_starved_sim_chose_top_static_play(
        sim_results, sorted_plays, chosen);
    assert(num_sampled_plain > 1);
    assert_sim_sampled_top_static_plays(sim_results, sorted_plays,
                                        num_sampled_plain);
    if (compare_moves_without_equity(sim_results_get_best_move(sim_results),
                                     chosen, true) != -1) {
      samples_favored_another_play = true;
    }
  }
  assert(samples_favored_another_play);
  sim_ctx_destroy(sim_ctx);

  // On several threads, as when autoplay gives a game every thread: each
  // thread takes a run of plays of its own and stops after its first
  // bag-cycled sample, and the samples of the first thread to stop are the
  // only ones kept. They may be of any thread's plays, or there may be none.
  // The play is the best static play all the same.
  char *threads_cmd = get_formatted_string("set -threads %d -mtmode igp",
                                           STARVED_SIM_NUM_THREADS);
  load_and_exec_config_or_die(config, threads_cmd);
  free(threads_cmd);
  config_fill_autoplay_player_sim_args(config, 0, &sim_args);
  assert(sim_args.num_plays == STARVED_SIM_NUM_PLAYS);
  assert(sim_args.num_threads == STARVED_SIM_NUM_THREADS);
  assert(sim_args.bag_cycle);
  sim_args.move_list = move_list;
  sim_args.game = game;
  sim_args.seed = 42;
  SimCtx *threaded_sim_ctx = NULL;
  chosen = get_top_simming_move_within_budget(
      game, move_list, &sim_args, &threaded_sim_ctx, sim_results, 1, 0);
  const int num_sampled_threaded = assert_starved_sim_chose_top_static_play(
      sim_results, sorted_plays, chosen);
  printf("[sim_starved] plays=%d sampled: %d with a spent budget, %d "
         "bag-cycled, %d not, %d bag-cycled on %d threads\n",
         STARVED_SIM_NUM_PLAYS, num_sampled_spent, num_sampled_cycled,
         num_sampled_plain, num_sampled_threaded, STARVED_SIM_NUM_THREADS);

  // With no budget to stop it and a sample limit it soon reaches, the
  // simulation gives every play a sample and the play is its own best play:
  // the first play of the list stands in only for a simulation that could
  // not choose.
  sim_args.bai_options.sample_limit = STARVED_SIM_NUM_PLAYS;
  sim_args.bai_options.sample_minimum = 1;
  bool simulated = false;
  chosen = get_top_simming_move(game, move_list, &sim_args, &threaded_sim_ctx,
                                sim_results, &simulated, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(simulated);
  assert(bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
         BAI_RESULT_STATUS_SAMPLE_LIMIT);
  assert(sim_results_all_plays_sampled(sim_results));
  assert(chosen == sim_results_get_best_move(sim_results));

  error_stack_destroy(error_stack);
  sim_ctx_destroy(threaded_sim_ctx);
  sim_results_destroy(sim_results);
  move_list_destroy(sorted_plays);
  move_list_destroy(move_list);
  config_destroy(config);
}

// The move generations of a sim of the position of the game after num_events
// events, with its inference of the opponent's play steered or not.
static uint64_t count_inferring_sim_movegens(Config *config, int num_events,
                                             bool steers) {
  char *command = get_formatted_string("goto %d", num_events);
  load_and_exec_config_or_die(config, command);
  free(command);
  load_and_exec_config_or_die(config, steers ? "set -isteer true"
                                             : "set -isteer false");
  load_and_exec_config_or_die(config, "gen");
  gen_start_counting_movegens();
  const uint64_t movegens_before = gen_get_movegen_count();
  load_and_exec_config_or_die(config, "sim");
  const uint64_t num_movegens = gen_get_movegen_count() - movegens_before;
  gen_stop_counting_movegens();
  return num_movegens;
}

// Once the bag is empty the opponent holds every unseen tile, so a sim leaves
// the steering out of its inference. With tiles left it steers.
static void test_sim_steers_only_unknown_racks(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -threads 1 -numplays 2 "
      "-plies 2 -it 20 -minp 1 -scond none -sinfer true -inftemp 2 "
      "-isteerracks 20 -isteerrollouts 2 -isteerbag 20");
  load_and_exec_config_or_die(config,
                              "load testdata/gcgs/success_standard.gcg");
  // The 23rd event's play takes the last tiles in the bag and keeps three.
  const uint64_t known_rack_steered =
      count_inferring_sim_movegens(config, 23, true);
  const uint64_t known_rack_unsteered =
      count_inferring_sim_movegens(config, 23, false);
  assert(known_rack_steered == known_rack_unsteered);
  const uint64_t unknown_rack_steered =
      count_inferring_sim_movegens(config, 22, true);
  const uint64_t unknown_rack_unsteered =
      count_inferring_sim_movegens(config, 22, false);
  assert(unknown_rack_steered > unknown_rack_unsteered);
  config_destroy(config);
}

void test_sim(void) {
  const char *sim_perf_iters = getenv("SIM_PERF_ITERS");
  if (sim_perf_iters) {
    test_sim_perf(sim_perf_iters);
  } else {
    test_similar_play_consistency(1);
    test_similar_play_consistency(10);
    test_sim_error_cases();
    test_sim_opp_rack_not_in_bag();
    test_sim_single_iteration();
    test_sim_ranked_plays_json();
    test_sim_bag_cycle();
    test_sim_threshold();
    test_sim_time_limit();
    test_all_plays_are_similar();
    test_sim_prune_settings();
    test_sim_similar_plays();
    test_sim_similar_plays_without_threshold();
    test_sim_close_plays_without_threshold();
    test_sim_best_play_is_not_ruled_out();
    test_sim_lopsided_game_with_spread();
    test_sim_certain_win_ranks_every_play();
    test_sim_only_play_is_sampled();
    test_more_iterations();
    test_play_similarity();
    perf_test_multithread_sim();
    test_sim_with_inference();
    test_sim_steers_only_unknown_racks();
    test_sim_with_inference_cutoff();
    test_sim_first_move_ignores_interrupted_inference();
    test_sim_with_precomputed_inference();
    test_sim_inferred_leave_draws_uniformly();
    test_sim_round_robin_consistency();
    test_sim_top_two_consistency();
    test_sim_one_ply();
    test_sim_leftover_has_pool_shift();
    test_sim_ctx();
    test_sim_endgame();
    test_sim_finish_after_last_ply_empties_bag();
    test_sim_finish_ended_game_has_no_leftover(2);
    test_sim_finish_ended_game_has_no_leftover(3);
    test_sim_best_move_equity_tiebreak();
    test_sim_show_bu();
    test_sim_avoid_prune();
    test_sim_avoid_prune_multi();
    test_sim_avoid_prune_cmd();
    test_sim_avoid_prune_cmd_multi();
    test_sim_avoid_prune_exchange_order();
    test_sim_avoid_prune_duplicate();
    test_snoprune_with_opp_rack_and_mixed_coords();
    test_snoprune_exchange_and_pass();
    test_sim_avoid_prune_errors();
    test_sim_resume();
    test_sim_starved_plays_top_static_play();
    test_sim_reset_sets_racks_with_plays();
  }
}
