#include "autoplay_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/autoplay_defs.h"
#include "../src/def/pat_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/ent/autoplay_results.h"
#include "../src/ent/bai_sched_stats.h"
#include "../src/ent/data_filepaths.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/pat.h"
#include "../src/ent/pat_file.h"
#include "../src/ent/players_data.h"
#include "../src/impl/autoplay.h"
#include "../src/impl/config.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/play_chooser.h"
#include "../src/util/io_util.h"
#include "../src/util/json.h"
#include "../src/util/math_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_platform.h"
#include "test_util.h"
#include "wmp_move_gen_test.h"
#include <assert.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void test_odds_that_player_is_better(void) {
  assert(within_epsilon(odds_that_player_is_better(0.6, 10), 73.645537));
  assert(within_epsilon(odds_that_player_is_better(0.6, 100), 97.724987));
  assert(within_epsilon(odds_that_player_is_better(0.6, 1000), 100.0));
  assert(within_epsilon(odds_that_player_is_better(0.7, 10), 89.704839));
  assert(within_epsilon(odds_that_player_is_better(0.7, 100), 99.996833));
  assert(within_epsilon(odds_that_player_is_better(0.7, 1000), 100.0));
  assert(within_epsilon(odds_that_player_is_better(0.9, 10), 99.429398));
  assert(within_epsilon(odds_that_player_is_better(0.9, 100), 100.0));
  assert(within_epsilon(odds_that_player_is_better(0.9, 1000), 100.0));
}

void assert_autoplay_output(const char *output, int expected_newlines,
                            const char **expected_substrs) {
  int newlines_in_output = count_newlines(output);
  bool success = true;
  if (newlines_in_output != expected_newlines) {
    printf("mismatched autoplay output:\nexpected: %d\ngot:%d\n",
           expected_newlines, newlines_in_output);
    success = false;
  }

  StringSplitter *split_output = split_string_by_newline(output, false);
  assert(string_splitter_get_number_of_items(split_output) ==
         expected_newlines + 1);
  // We don't really care about what comes after the last newline
  for (int i = 0; i < expected_newlines; i++) {
    const char *actual = string_splitter_get_item(split_output, i);
    const char *expected = expected_substrs[i];
    if (!has_substring(actual, expected)) {
      printf("pattern not found in autoplay output:\n%s\n***\n%s\n", expected,
             actual);
      success = false;
    }
  }

  assert(success);
  string_splitter_destroy(split_output);
}

void test_autoplay_default(void) {
  Config *csw_config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 "
      "all -numplays 1 -gp true -threads 11");

  load_and_exec_config_or_die(csw_config, "autoplay games 100 -seed 26");

  char *ar1_str = autoplay_results_to_string(
      config_get_autoplay_results(csw_config), false, false);
  assert_autoplay_output(ar1_str, 1,
                         (const char *[]){"autoplay games 200 100 100 0"});

  load_and_exec_config_or_die(csw_config,
                              "autoplay games 100 -r1 best -r2 best -seed 26");

  char *ar2_str = autoplay_results_to_string(
      config_get_autoplay_results(csw_config), false, false);
  // Autoplay using the "best" move recorder should be the same
  // as autoplay using the "all" move recorder.
  assert_strings_equal(ar1_str, ar2_str);

  load_and_exec_config_or_die(csw_config,
                              "autoplay games 7 -gp false -threads 2 -seed 27");

  // Autoplay should reset the stats
  char *ar3_str = autoplay_results_to_string(
      config_get_autoplay_results(csw_config), false, false);
  assert_autoplay_output(ar3_str, 1, (const char *[]){"autoplay games 7"});

  // Ensure pseudo-randomness is consistent for any number of threads
  char *single_thread_str = NULL;
  char *multi_thread_str = NULL;
  for (int i = 0; i < 11; i++) {
    char *options_string =
        get_formatted_string("autoplay games 20 -r1 best -r2 best -gp false "
                             "-threads %d -seed 28",
                             i + 1);

    load_and_exec_config_or_die(csw_config, options_string);

    free(options_string);

    if (i == 0) {
      single_thread_str = autoplay_results_to_string(
          config_get_autoplay_results(csw_config), false, false);
    } else {
      free(multi_thread_str);
      multi_thread_str = autoplay_results_to_string(
          config_get_autoplay_results(csw_config), false, false);
      assert_strings_equal(single_thread_str, multi_thread_str);
    }
  }

  free(ar1_str);
  free(ar2_str);
  free(ar3_str);
  free(single_thread_str);
  free(multi_thread_str);
  config_destroy(csw_config);
}

void test_autoplay_leavegen(void) {
  Config *ab_config =
      config_create_or_die("set -lex CSW21_ab -ld english_ab -wmp false -s1 "
                           "equity -s2 equity -r1 best -r2 "
                           "best -numplays 1 -threads 1");
  PlayersData *players_data = config_get_players_data(ab_config);

  // The minimum leave count should be achieved quickly, so if this takes too
  // long, we know it failed.
  // CSW21_ab has no RIT. Pretend one was enabled by an earlier command and
  // verify that leavegen goes without it rather than attempting to load it.
  // The setting itself stands for later commands.
  players_data_set_use_when_available(players_data, PLAYERS_DATA_TYPE_RIT, 0,
                                      true);
  players_data_set_use_when_available(players_data, PLAYERS_DATA_TYPE_RIT, 1,
                                      true);
  load_and_exec_config_or_die_timed(ab_config, "leavegen 1 0 -seed 3", 60);
  assert(!players_data_get_rack_info_table(players_data, 0));
  assert(!players_data_get_rack_info_table(players_data, 1));

  // Explicit shared and per-player RIT options are also ignored by leavegen.
  load_and_exec_config_or_die_timed(ab_config, "leavegen 1 0 -seed 3 -rit true",
                                    60);

  // Load known-good later-generation outputs. This exercises the full
  // generation boundary: generation 1 primes MoveGen's leave caches,
  // rack_list_write_to_klv changes the live KLV, and generations 2 and 3 must
  // use the new values rather than cached ones.
  const char *gen_2_csv_filename = "./testdata/lexica/CSW21_ab_gen_2.csv";
  const char *gen_3_csv_filename = "./testdata/lexica/CSW21_ab_gen_3.csv";
  char *expected_gen_2_csv = get_string_from_file_or_die(
      "./test/fixtures/leavegen_CSW21_ab_gen_2.csv");
  char *expected_gen_3_csv = get_string_from_file_or_die(
      "./test/fixtures/leavegen_CSW21_ab_gen_3.csv");

  load_and_exec_config_or_die_timed(
      ab_config, "leavegen 1,2,1 0 -seed 3 -rit1 true -rit2 true", 60);

  char *actual_gen_2_csv = get_string_from_file_or_die(gen_2_csv_filename);
  char *actual_gen_3_csv = get_string_from_file_or_die(gen_3_csv_filename);
  assert_strings_equal(expected_gen_2_csv, actual_gen_2_csv);
  assert_strings_equal(expected_gen_3_csv, actual_gen_3_csv);
  free(actual_gen_2_csv);
  free(actual_gen_3_csv);
  free(expected_gen_2_csv);
  free(expected_gen_3_csv);

  assert(!players_data_get_rack_info_table(players_data, 0));
  assert(!players_data_get_rack_info_table(players_data, 1));

  config_destroy(ab_config);
}

void test_autoplay_pat_gen(void) {
  char *tmp_dir = test_platform_make_temporary_directory("magpie_patgen_");
  char *strategy_dir = get_formatted_string("%s/strategy", tmp_dir);
  assert(cfile_mkdir(strategy_dir) == 0);
  free(strategy_dir);

  char *set_cmd = get_formatted_string(
      "set -path %s:%s -lex CSW21_ab -ld english_ab -wmp false -s1 equity "
      "-s2 equity -r1 best -r2 best -numplays 1 -threads 2",
      tmp_dir, DEFAULT_TEST_DATA_PATH);
  Config *ab_config = config_create_or_die(set_cmd);
  free(set_cmd);

  load_and_exec_config_or_die_timed(ab_config, "patgen 4,4 patgen_test -seed 3",
                                    60);

  // Both generation snapshots and the final weights reload cleanly with
  // every applied weight <= 0.
  ErrorStack *error_stack = error_stack_create();
  const char *const pat_names[3] = {"patgen_test_gen_1", "patgen_test_gen_2",
                                    "patgen_test"};
  for (int name_index = 0; name_index < 3; name_index++) {
    PATWeights *pat = pat_create(tmp_dir, pat_names[name_index], error_stack);
    assert(error_stack_is_empty(error_stack));
    assert(pat);
    for (int feature_index = 0; feature_index < PAT_NUM_FEATURES;
         feature_index++) {
      assert(pat_get_weight(pat, feature_index) <= 0);
    }
    pat_destroy(pat);
  }
  error_stack_destroy(error_stack);
  config_destroy(ab_config);
  test_platform_remove_directory_tree(tmp_dir);
  free(tmp_dir);
}

void test_autoplay_divergent_games(void) {
  Config *csw_config =
      config_create_or_die("set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 "
                           "all -numplays 1 -gp true -threads 11");
  const Game *game;

  AutoplayResults *ar = autoplay_results_create();

  ErrorStack *error_stack = error_stack_create();
  autoplay_results_set_options(ar, "games", error_stack);
  assert(error_stack_is_empty(error_stack));

  load_and_exec_config_or_die(csw_config, "cgp " VS_ANDY_CGP);
  game = config_get_game(csw_config);
  autoplay_results_add_game(ar, game, 20, false, 1);

  load_and_exec_config_or_die(csw_config, "cgp " VS_FRENTZ_CGP);
  game = config_get_game(csw_config);
  autoplay_results_add_game(ar, game, 20, true, 2);

  load_and_exec_config_or_die(csw_config, "cgp " MANY_MOVES);
  game = config_get_game(csw_config);
  autoplay_results_add_game(ar, game, 20, false, 3);

  load_and_exec_config_or_die(csw_config, "cgp " UEY_CGP);
  game = config_get_game(csw_config);
  autoplay_results_add_game(ar, game, 20, true, 4);

  char *ar_str = autoplay_results_to_string(ar, false, true);
  assert_autoplay_output(
      ar_str, 2, (const char *[]){"autoplay games 4", "autoplay games 2"});

  free(ar_str);

  autoplay_results_destroy(ar);

  load_and_exec_config_or_die(csw_config,
                              "autoplay games 50 -seed 50 -lex CSW21 -gp true");

  // There should be no divergent games for CSW21 vs CSW21
  char *ar_gp_same_lex_str = autoplay_results_to_string(
      config_get_autoplay_results(csw_config), false, true);
  assert_autoplay_output(
      ar_gp_same_lex_str, 2,
      (const char *[]){"autoplay games 100", "autoplay games 0"});

  free(ar_gp_same_lex_str);

  load_and_exec_config_or_die(
      csw_config, "autoplay games 50 -seed 50 -l1 CSW21 -l2 NWL20 -gp true");

  char *ar_gp_diff_lex_str = autoplay_results_to_string(
      config_get_autoplay_results(csw_config), false, true);
  assert_autoplay_output(
      ar_gp_diff_lex_str, 2,
      (const char *[]){"autoplay games 100", "autoplay games 100"});

  free(ar_gp_diff_lex_str);

  load_and_exec_config_or_die(csw_config, "set -lex CSW21");

  KLV *small_diff_klv = klv_create_or_die(DEFAULT_TEST_DATA_PATH, "CSW21");
  const uint32_t num = klv_get_number_of_leaves(small_diff_klv);

  for (uint32_t i = 0; i < num; i++) {
    small_diff_klv->leave_values[i] += int_to_equity(-1 + (int)(2 * (i % 2)));
  }

  klv_write_or_die(small_diff_klv, DEFAULT_TEST_DATA_PATH, "CSW21_small_diff");
  klv_destroy(small_diff_klv);

  load_and_exec_config_or_die(
      csw_config,
      "autoplay games 50 -seed 50 -k1 CSW21 -k2 CSW21_small_diff -gp true");

  char *small_diff_str = autoplay_results_to_string(
      config_get_autoplay_results(csw_config), false, true);
  assert_autoplay_output(
      small_diff_str, 2,
      (const char *[]){"autoplay games 100", "autoplay games 88"});

  free(small_diff_str);

  error_stack_destroy(error_stack);
  config_destroy(csw_config);
}

// Regression test: static (non-simming) autoplay must respect each player's
// configured move_sort_type ("s1"/"s2"). Before this was fixed, static play
// always used get_top_equity_move regardless of the configured sort type, so
// the "s1"/"s2" args had no effect on play and game pairs never diverged.
void test_autoplay_sort_type_divergence(void) {
  Config *csw_config = config_create_or_die("set -lex CSW21");

  // With one player sorting moves by score and the other by equity, the two
  // players in a game pair should almost always choose different moves, so
  // essentially every game pair should be recorded as divergent.
  load_and_exec_config_or_die(
      csw_config, "autoplay games 50 -seed 50 -s1 equity -s2 score -gp true");

  char *ar_diff_sort_str = autoplay_results_to_string(
      config_get_autoplay_results(csw_config), false, true);
  assert_autoplay_output(
      ar_diff_sort_str, 2,
      (const char *[]){"autoplay games 100", "autoplay games 100"});

  free(ar_diff_sort_str);

  // Sanity check: with both players using the same sort type, the games
  // should not diverge (mirrors the same-lexicon case in
  // test_autoplay_divergent_games).
  load_and_exec_config_or_die(
      csw_config, "autoplay games 50 -seed 50 -s1 equity -s2 equity -gp true");

  char *ar_same_sort_str = autoplay_results_to_string(
      config_get_autoplay_results(csw_config), false, true);
  assert_autoplay_output(
      ar_same_sort_str, 2,
      (const char *[]){"autoplay games 100", "autoplay games 0"});

  free(ar_same_sort_str);

  config_destroy(csw_config);
}

void test_autoplay_win_pct_record(void) {
  // The recorder adds to an existing record, so start from none and leave
  // none behind (see also test_win_pct_record).
  (void)remove("./testdata/strategy/CSW21_winpct_record.csv");
  Config *csw_config =
      config_create_or_die("set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 "
                           "all -numplays 1  -gp false -threads 1");
  load_and_exec_config_or_die(csw_config,
                              "autoplay winpct 50 -seed 50 -wb 1000000 ");
  config_destroy(csw_config);
  (void)remove("./testdata/strategy/CSW21_winpct_record.csv");
}

void test_autoplay_leaves_record(void) {
  Config *csw_config =
      config_create_or_die("set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 "
                           "all -numplays 1  -gp false -threads 1");
  load_and_exec_config_or_die(csw_config,
                              "autoplay leaves 2 -seed 50 -wb 1000000 ");
  config_destroy(csw_config);
}

void test_autoplay_leavegen_force_racks(void) {
  Config *ab_config =
      config_create_or_die("set -lex CSW21_ab -ld english_ab -wmp false -s1 "
                           "equity -s2 equity -r1 best -r2 "
                           "best -numplays 1 -threads 1 -seed 3");

  AutoplayResults *autoplay_results = autoplay_results_create();
  ErrorStack *error_stack = error_stack_create();
  autoplay_results_set_options(autoplay_results, "games", error_stack);
  assert(error_stack_is_empty(error_stack));

  // Forced racks restrict which racks leavegen's RackList treats as eligible
  // to be forced (see rack_list_create), and only ever come from a
  // contribute leave_generation task's JSON request, so there is no command
  // that sets them: call config_autoplay directly, the way
  // config_contribute_leave_gen does. CSW21_ab/english_ab only has 8
  // possible full racks (see test_rack_list in rack_list_test.c), so
  // restricting to 2 of them makes the generation converge almost
  // immediately.
  const char *forced_racks[] = {"AAAAAAB", "ABBBBBB"};
  config_autoplay(ab_config, autoplay_results, AUTOPLAY_TYPE_LEAVE_GEN, "1", 0,
                  forced_racks, 2, NULL, error_stack);
  assert(error_stack_is_empty(error_stack));

  // Racks must all be full RACK_SIZE racks, and no rack may be listed twice
  // (see rack_list_test.c for what each rejection protects).
  const char *malformed_racks[] = {"AAAAAAB", "AB"};
  config_autoplay(ab_config, autoplay_results, AUTOPLAY_TYPE_LEAVE_GEN, "1", 0,
                  malformed_racks, 2, NULL, error_stack);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_AUTOPLAY_FORCE_RACKS_MALFORMED_RACK);
  error_stack_reset(error_stack);

  const char *duplicate_racks[] = {"AAAAAAB", "ABBBBBB", "AAAAAAB"};
  config_autoplay(ab_config, autoplay_results, AUTOPLAY_TYPE_LEAVE_GEN, "1", 0,
                  duplicate_racks, 3, NULL, error_stack);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_AUTOPLAY_FORCE_RACKS_DUPLICATE_RACK);
  error_stack_reset(error_stack);

  error_stack_destroy(error_stack);
  autoplay_results_destroy(autoplay_results);
  config_destroy(ab_config);
}

// Check wmp movegen correctness by comparing results in gamepair autoplay to
// the legacy recursive_gen algorithm. Auto-discovers .wmp lexica under the
// configured data paths so the test stays in sync with available data.
void test_autoplay_wmp_correctness(void) {
  ErrorStack *error_stack = error_stack_create();
  StringList *wmp_files = data_filepaths_get_all_data_path_names(
      DEFAULT_TEST_DATA_PATH, DATA_FILEPATH_TYPE_WORDMAP, error_stack);
  StringList *kwg_files = data_filepaths_get_all_data_path_names(
      DEFAULT_TEST_DATA_PATH, DATA_FILEPATH_TYPE_KWG, error_stack);
  assert(error_stack_is_empty(error_stack));
  const int pairs_per_lex = 1000;

  // Build a list of lexicon names (basename without extension) that exist in
  // both the WMP and KWG data lists so we only test lexica that have both.
  StringList *lex_names = string_list_create();
  const int wmp_count = string_list_get_count(wmp_files);
  for (int wmp_idx = 0; wmp_idx < wmp_count; wmp_idx++) {
    const char *wmp_path = string_list_get_string(wmp_files, wmp_idx);
    const char *slash = strrchr(wmp_path, '/');
    const char *wmp_name = slash ? slash + 1 : wmp_path;
    const char *dot = strrchr(wmp_name, '.');
    const int len = dot ? (int)(dot - wmp_name) : (int)strlen(wmp_name);
    char *base = malloc_or_die(len + 1);
    memcpy(base, wmp_name, len);
    base[len] = '\0';

    /* Check if a matching KWG exists for this base name */
    const int kwg_count = string_list_get_count(kwg_files);
    bool found_kwg = false;
    for (int kwg_idx = 0; kwg_idx < kwg_count; kwg_idx++) {
      const char *kwg_path = string_list_get_string(kwg_files, kwg_idx);
      const char *kslash = strrchr(kwg_path, '/');
      const char *kwg_name = kslash ? kslash + 1 : kwg_path;
      const char *kdot = strrchr(kwg_name, '.');
      const int klen = kdot ? (int)(kdot - kwg_name) : (int)strlen(kwg_name);
      if (klen == len && strncmp(kwg_name, base, len) == 0) {
        found_kwg = true;
        break;
      }
    }

    if (found_kwg) {
      string_list_add_string(lex_names, base);
    }
    free(base);
  }

  // Iterate over lex_names (those that have both .wmp and .kwg)
  const int num_lexes = string_list_get_count(lex_names);
  for (int i = 0; i < num_lexes; i++) {
    const char *lex = string_list_get_string(lex_names, i);

    // Configure player 1 to use WMP and player 2 not to. Use game pairs.
    char *config_cmd = get_formatted_string(
        "set -lex %s -s1 equity -s2 equity -r1 all -r2 "
        "all -numplays 1 -gp true -w1 true -w2 false -threads 4",
        lex);
    Config *c = config_create_or_die(config_cmd);
    free(config_cmd);

    char *autocmd = get_formatted_string("autoplay games %d -seed %d -gp true",
                                         pairs_per_lex, 1000 + i);
    load_and_exec_config_or_die(c, autocmd);
    free(autocmd);

    char *res =
        autoplay_results_to_string(config_get_autoplay_results(c), false, true);
    const char *expected_zero = "autoplay games 0";
    if (!has_substring(res, expected_zero)) {
      (void)fprintf(stderr, "autoplay divergence detected for lex %s:\n%s\n",
                    lex, res ? res : "(no output)");
      free(res);
      string_list_destroy(kwg_files);
      string_list_destroy(wmp_files);
      string_list_destroy(lex_names);
      error_stack_destroy(error_stack);
      assert(false);
    }
    free(res);

    config_destroy(c);
  }

  string_list_destroy(kwg_files);
  string_list_destroy(wmp_files);
  string_list_destroy(lex_names);
  error_stack_destroy(error_stack);
}

void test_autoplay_rit_correctness(void) {
  // Fast, exact check first: the RIT-backed and plain move generators must
  // produce identical move lists. Runs here because this shard is where the
  // TWL98 RIT exists, and it must run before the cleanup below removes it.
  test_rit_movegen_equality();
  test_rit_toggle_subrack_cache();

  // Build a RIT for TWL98 using the release binary (fast), then run
  // game pairs under ASAN where player 1 uses RIT and player 2 does not.
  // Any divergence means the RIT changed move selection.
  const char *lex = "TWL98";
  const int num_pairs = 5000;

  // The RIT must be pre-built before running this test. On CI, the
  // release binary builds it. Locally: run
  //   echo "convert klvwmp2rit TWL98" | ./bin/magpie "set -lex TWL98 -wmp true
  //   -rit false"
  printf("Running %d game pairs with RIT correctness check for %s...\n",
         num_pairs, lex);
  (void)fflush(stdout);

  // Run game pairs: player 1 uses RIT, player 2 does not.
  Config *c = config_create_or_die(
      "set -lex TWL98 -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 1 -gp true -w1 true -w2 true "
      "-rit1 true -rit2 false -threads 4");
  load_and_exec_config_or_die(c, "autoplay games 5000 -seed 42 -gp true");

  char *res =
      autoplay_results_to_string(config_get_autoplay_results(c), false, true);
  const char *expected_zero = "autoplay games 0";
  if (!has_substring(res, expected_zero)) {
    (void)fprintf(stderr, "RIT autoplay divergence detected for %s:\n%s\n", lex,
                  res ? res : "(no output)");
    assert(false);
  }
  free(res);
  config_destroy(c);

  // Clean up the RIT file.
  char *rit_path =
      get_formatted_string("%s/lexica/%s.rit", DEFAULT_TEST_DATA_PATH, lex);
  (void)remove(rit_path);
  free(rit_path);

  printf("RIT correctness: PASSED (%d game pairs, 0 divergent)\n", num_pairs);
}

void test_autoplay_sim(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 3 -pl1 2 -minp 2 -iter 10 -threads 10 -sinfer false");
  load_and_exec_config_or_die(config,
                              "autoplay games 1 -seed 1 -mtmode pgp -gp false");
  load_and_exec_config_or_die(config,
                              "autoplay games 1 -seed 1 -mtmode pgp -gp true");
  load_and_exec_config_or_die(
      config, "autoplay games 1 -seed 2 -mtmode igp -sinfer true -isteer false "
              "-gp false");
  load_and_exec_config_or_die(config,
                              "autoplay games 2 -seed 3 -mtmode igp -np1 3 "
                              "-np2 2 -plies 2 -gp true ");
  // Softmax inferences, which carry over between a player's turns. The two
  // games of a pair are played a move at a time in turn, each with its own
  // carry-over.
  load_and_exec_config_or_die(
      config, "autoplay games 1 -seed 4 -mtmode igp -sinfer true -inftemp 2 "
              "-ima 20 -icarry true -isteer false -gp true");
  // The same, with each inference of a tile placement steered by a small
  // simulation.
  load_and_exec_config_or_die(
      config, "autoplay games 1 -seed 5 -mtmode igp -sinfer true -inftemp 2 "
              "-ima 20 -isteer true -isteerracks 20 -isteerrollouts 2 "
              "-isteerbag 100 -gp false");
  config_destroy(config);
}

void test_autoplay_play_chooser(void) {
  assert(autoplay_overtime_penalty_points(0.0, 10, 60.0) == 0);
  assert(autoplay_overtime_penalty_points(0.001, 10, 60.0) == 10);
  assert(autoplay_overtime_penalty_points(60.0, 10, 60.0) == 10);
  assert(autoplay_overtime_penalty_points(60.001, 10, 60.0) == 20);
  assert(autoplay_overtime_penalty_points(0.001, 1, 1.0) == 1);
  assert(autoplay_overtime_penalty_points(1.001, 1, 1.0) == 2);
  assert(autoplay_overtime_penalty_points(1.0, 0, 1.0) == 0);

  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 best -r2 best "
      "-numplays 1 -gp false -threads 1 -hr true -pc1 1 -pc2 -1 "
      "-otpenalty 1 -otperiod 1");

  load_and_exec_config_or_die(config, "autoplay games 1 -seed 123");
  char *human_output = autoplay_results_to_string(
      config_get_autoplay_results(config), true, false);
  assert(has_substring(human_output, "PlayChooser Timing"));
  assert(has_substring(human_output, "Time control (ms):"));
  assert(has_substring(human_output, "Penalty points:"));
  assert(has_substring(human_output, "Rate: 1 point per started 1 ms"));
  free(human_output);

  char *machine_output = autoplay_results_to_string(
      config_get_autoplay_results(config), false, false);
  assert(has_substring(machine_output, "playchooser 1 0 1 0"));
  const char *play_chooser_output = strstr(machine_output, "playchooser");
  int active[2];
  double time_control_ms[2];
  double seconds_used_ms[2];
  double overtime_ms[2];
  unsigned long penalty_points[2];
  // The parsed values are test data, and sscanf's field count is checked
  // immediately below.
  // NOLINTNEXTLINE(cert-err34-c)
  const int parsed_fields = sscanf(
      play_chooser_output, "playchooser %d %d %lf %lf %lf %lf %lf %lf %lu %lu",
      &active[0], &active[1], &time_control_ms[0], &time_control_ms[1],
      &seconds_used_ms[0], &seconds_used_ms[1], &overtime_ms[0],
      &overtime_ms[1], &penalty_points[0], &penalty_points[1]);
  assert(parsed_fields == 10);
  assert(active[0] == 1);
  assert(active[1] == 0);
  assert(time_control_ms[0] == 1.0);
  // The player must have used measurable clock, but whether a 1 ms control
  // is overrun depends on machine speed and build type (a fast release
  // build can finish every static-fallback move in under 1 ms total), so
  // assert the overtime accounting is CONSISTENT rather than that overtime
  // occurred: any overrun must produce overtime and a penalty (1 point per
  // started 1 ms period), and no overrun must produce neither.
  assert(seconds_used_ms[0] > 0.0);
  if (seconds_used_ms[0] > time_control_ms[0]) {
    assert(overtime_ms[0] > 0.0);
    assert(penalty_points[0] > 0);
  } else {
    assert(overtime_ms[0] == 0.0);
    assert(penalty_points[0] == 0);
  }
  free(machine_output);

  load_and_exec_config_or_die(config,
                              "autoplay games 1 -pc1 -1 -pc2 -1 -seed 124");
  human_output = autoplay_results_to_string(config_get_autoplay_results(config),
                                            true, false);
  assert(!has_substring(human_output, "PlayChooser Timing"));
  free(human_output);

  machine_output = autoplay_results_to_string(
      config_get_autoplay_results(config), false, false);
  assert(!has_substring(machine_output, "playchooser"));
  free(machine_output);

  load_and_exec_config_or_die(config,
                              "autoplay games 0 -hr false -pc1 -1 -pc2 2");
  machine_output = autoplay_results_to_string(
      config_get_autoplay_results(config), false, false);
  assert(has_substring(machine_output, "playchooser 0 1 0 2"));
  free(machine_output);

  load_and_exec_config_or_die(config,
                              "autoplay games 1 -pc1 3 -pc2 4 -seed 125");
  machine_output = autoplay_results_to_string(
      config_get_autoplay_results(config), false, false);
  assert(has_substring(machine_output, "playchooser 1 1 3 4"));
  free(machine_output);

  human_output = autoplay_results_to_string(config_get_autoplay_results(config),
                                            true, false);
  assert(has_substring(human_output, "PlayChooser Timing"));
  free(human_output);

  // A chooser whose player infers does so before its sims, with carry-over
  // and steering.
  play_chooser_benchmark_reset();
  load_and_exec_config_or_die(
      config, "autoplay games 1 -pc1 2000 -pc2 -1 -seed 126 -sinfer true "
              "-inftemp 2 -ima 20 -icarry true -isteer true -isteerracks 20 "
              "-isteerrollouts 2 -isteerbag 100");
  PlayChooserBenchmarkStats stats;
  play_chooser_benchmark_get(&stats);
  play_chooser_benchmark_stop();
  assert(stats.sim_inferences > 0);

  config_destroy(config);
}

// Reads the five pentanomial counts out of a finished paired run's JSON, and
// checks them against the game-level totals in the same JSON. The two are
// different views of the same games, so they must agree exactly:
//
//   sum(counts)              == pairs             (every pair lands in one
//   bucket) sum(i * counts[i])       == 2*wins + ties     (both count player
//   1's
//                                                  half-points over the pair)
//
// The second is the load-bearing one: it fails if a pair is ever dropped,
// double-counted, or filed in the wrong bucket.
static void assert_pentanomial_agrees_with_games(AutoplayResults *ar,
                                                 uint64_t expected_pairs,
                                                 uint64_t expected_bucket_2) {
  const char *json = autoplay_results_get_json(ar, true);
  ErrorStack *error_stack = error_stack_create();
  JsonValue *parsed = json_parse(json, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(parsed);

  const JsonValue *pentanomial = json_object_get(parsed, "pentanomial");
  assert(pentanomial);
  assert(json_is_array(pentanomial));
  assert(json_array_length(pentanomial) == 5);

  uint64_t counts[5];
  uint64_t total_pairs = 0;
  uint64_t total_half_points = 0;
  for (int i = 0; i < 5; i++) {
    counts[i] = (uint64_t)json_array_get_int_or(pentanomial, i, -1);
    total_pairs += counts[i];
    total_half_points += (uint64_t)i * counts[i];
  }

  const JsonValue *all_games = json_object_get(parsed, "all_games");
  assert(all_games);
  const int64_t games = json_get_int(all_games, "games", error_stack);
  const int64_t wins = json_get_int(all_games, "wins", error_stack);
  const int64_t ties = json_get_int(all_games, "ties", error_stack);
  assert(error_stack_is_empty(error_stack));

  assert(total_pairs == expected_pairs);
  assert(total_pairs * 2 == (uint64_t)games);
  assert(total_half_points == (uint64_t)(2 * wins + ties));
  assert(counts[2] == expected_bucket_2);

  json_destroy(parsed);
  error_stack_destroy(error_stack);
}

void test_autoplay_pentanomial(void) {
  Config *csw_config = config_create_or_die("set -lex CSW21");

  // Both players sort the same way, so no pair diverges. Every pair is then a
  // guaranteed 1-1 split and lands in bucket 2 -- and this is exactly the run
  // where a consumer that looked only at divergent games would see an empty
  // sample and conclude nothing, or worse, conclude something. The pentanomial
  // reports all 50 pairs.
  load_and_exec_config_or_die(
      csw_config, "autoplay games 50 -seed 50 -s1 equity -s2 equity -gp true");
  assert_pentanomial_agrees_with_games(config_get_autoplay_results(csw_config),
                                       50, 50);

  // One player sorts by score and the other by equity, so essentially every
  // pair diverges and the counts spread across the buckets.
  load_and_exec_config_or_die(
      csw_config, "autoplay games 50 -seed 50 -s1 equity -s2 score -gp true");
  const char *json =
      autoplay_results_get_json(config_get_autoplay_results(csw_config), true);
  ErrorStack *error_stack = error_stack_create();
  const JsonValue *parsed = json_parse(json, error_stack);
  assert(error_stack_is_empty(error_stack));
  const JsonValue *pentanomial = json_object_get(parsed, "pentanomial");
  const int64_t split_pairs = json_array_get_int_or(pentanomial, 2, -1);
  json_destroy(parsed);
  error_stack_destroy(error_stack);
  assert(split_pairs >= 0);
  assert(split_pairs < 50);
  assert_pentanomial_agrees_with_games(config_get_autoplay_results(csw_config),
                                       50, (uint64_t)split_pairs);

  config_destroy(csw_config);
}

void test_autoplay_remaining(void) {
  test_odds_that_player_is_better();
  test_autoplay_leavegen();
  test_autoplay_pat_gen();
  test_autoplay_divergent_games();
  test_autoplay_sort_type_divergence();
  test_autoplay_pentanomial();
  test_autoplay_win_pct_record();
  test_autoplay_leaves_record();
  test_autoplay_leavegen_force_racks();
  test_autoplay_sim();
  test_autoplay_play_chooser();
}

// -movegenlimit stops a command once its move generations, across its
// threads, reach the limit: at the limit or a little past it (a batch per
// thread, and a game in progress), never short of it. A limit of 0 is none,
// and each command has its own budget.
static void test_autoplay_stops_at_its_movegen_limit(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 best -r2 best "
      "-numplays 1 -gp false -threads 2");
  // 200 static games make some 5,000 generations: the limit stops them.
  const uint64_t limit = 1000;
  uint64_t before = gen_get_movegen_count();
  load_and_exec_config_or_die(config,
                              "autoplay games 200 -seed 9 -movegenlimit 1000");
  const uint64_t limited = gen_get_movegen_count() - before;
  printf("autoplay at a movegen limit of %" PRIu64 " made %" PRIu64
         " generations\n",
         limit, limited);
  assert(limited >= limit);
  assert(limited < 2 * limit);
  assert(config_get_movegen_limit(config) == limit);

  // A limit of 0 is none: 20 games play out, some 20 generations each.
  gen_start_counting_movegens();
  before = gen_get_movegen_count();
  load_and_exec_config_or_die(config,
                              "autoplay games 20 -seed 9 -movegenlimit 0");
  assert(gen_get_movegen_count() - before >= 200);
  gen_stop_counting_movegens();

  // With no limit, budget or counting session, nothing is counted.
  before = gen_get_movegen_count();
  load_and_exec_config_or_die(config, "autoplay games 5 -seed 9");
  assert(gen_get_movegen_count() == before);
  config_destroy(config);
}

void test_autoplay(void) {
  test_autoplay_stops_at_its_movegen_limit();
  test_autoplay_remaining();
  test_autoplay_default();
  test_autoplay_wmp_correctness();
}

// Regression test for multithreaded sim determinism under intra-game
// parallelism (-mtmode igp), where a single sim gets every worker thread.
//
// With identical p1/p2 configurations every game pair must be non-divergent.
// game_get_player_draw_index is seat-based (player_index ^
// starting_player_index) and the pair swaps only the starting player index
// while keeping the same bag seed, so at every turn the two games present the
// same board, rack and bag to whoever is on turn. Two identical strategies can
// therefore only disagree if the sim itself is nondeterministic, which makes
// the divergent count an exact, binary determinism check with no statistical
// interpretation needed.
//
// Must be run under igp specifically. Under pgp every sim gets exactly one
// worker thread, so there is no thread timing inside a sim and the property
// holds trivially; passing under pgp proves nothing.
//
// Requires -tlim 0. A clocked sim is nondeterministic by construction and can
// never be made pair-exact, so this test must not be run with a time limit or
// with the -pc1/-pc2 play choosers, whose budgets are clocks.
//
// One game pair at 200 iterations per sim. The budget runs well past the
// initial phase (4 plays x 5 samples) and the round-robin rounds laid out
// before it folds, so most samples come from top-two rounds, and with six
// workers on adaptive rounds that lag only two rounds behind, idle workers
// speculate.
static void run_sim_determinism_igp(const bool bag_cycle) {
  const int num_pairs = 1;
  const int num_iters = 200;
  char *settings = get_formatted_string(
      "set -lex CSW21 -pl1 1 -pl2 1 -np1 4 -np2 4 -iterations %d "
      "-minplayiterations 5 -tlim 0 -threads 6 -mtmode igp -sbagcycle %s",
      num_iters, bag_cycle ? "true" : "false");
  Config *config = config_create_or_die(settings);
  free(settings);
  bai_sched_stats_reset();
  char *autoplay_cmd =
      get_formatted_string("autoplay games %d -gp true -seed 7", num_pairs);
  load_and_exec_config_or_die(config, autoplay_cmd);
  free(autoplay_cmd);

  char *res = autoplay_results_to_string(config_get_autoplay_results(config),
                                         false, true);
  char *expected_total =
      get_formatted_string("autoplay games %d", num_pairs * 2);
  assert_autoplay_output(res, 2,
                         (const char *[]){expected_total, "autoplay games 0"});
  free(expected_total);
  free(res);
  config_destroy(config);

  printf("IGP sim determinism%s: PASSED (%d game pairs, 0 divergent)\n",
         bag_cycle ? " (bag cycle)" : "", num_pairs);
#ifdef BAI_SCHED_STATS
  // An instrumented build (make BUILD=bai_stats) shows how much of the budget
  // went past the initial phase and how often idle workers speculated.
  uint64_t bai_samples = 0;
  uint64_t speculations = 0;
  uint64_t speculation_hits = 0;
  const int num_sims = bai_sched_stats_get_count();
  for (int sim_idx = 0; sim_idx < num_sims; sim_idx++) {
    BAISchedSimStats sim_stats;
    bai_sched_stats_get(sim_idx, &sim_stats);
    bai_samples += sim_stats.bai_samples;
    speculations += sim_stats.speculations;
    speculation_hits += sim_stats.speculation_hits;
  }
  printf("IGP sim determinism coverage: %d sims, %" PRIu64
         " samples past the initial phase, %" PRIu64 " speculations, %" PRIu64
         " used\n",
         num_sims, bai_samples, speculations, speculation_hits);
  bai_sched_stats_reset();
#endif
}

void test_autoplay_sim_determinism_igp(void) {
  run_sim_determinism_igp(false);
  // Bag-cycled sims take the same budget in rollouts; their samples are whole
  // cycles, and the budget still runs past the initial phase.
  run_sim_determinism_igp(true);
}
