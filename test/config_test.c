#include "config_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/config_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/def/wmp_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/players_data.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/trie.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/wmp.h"
#include "../src/impl/config.h"
#include "../src/impl/contribute_tables.h"
#include "../src/impl/exec.h"
#include "../src/impl/help_table.h"
#include "../src/str/game_string.h"
#include "../src/str/move_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_GCG_FILENAME "a.gcg"

void test_config_load_error(Config *config, const char *cmd,
                            error_code_t expected_status,
                            ErrorStack *error_stack) {
  config_load_command(config, cmd, error_stack);
  error_code_t actual_status = error_stack_top(error_stack);
  if (actual_status != expected_status) {
    printf("config status mismatched:\nexpected: %d\nactual: %d\n>%s<\n",
           expected_status, actual_status, cmd);
    error_stack_print_and_reset(error_stack);
    assert(0);
  }
  error_stack_reset(error_stack);
}

void test_config_load_error_cases(void) {
  Config *config = config_create_default_test();
  ErrorStack *error_stack = error_stack_create();
  test_config_load_error(config, "playfortricks",
                         ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
                         error_stack);
  test_config_load_error(config, "sim -lex CSW21 -iter 1000 -plies 10 1",
                         ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
                         error_stack);
  test_config_load_error(config, "sim -plies 3 -plies 4",
                         ERROR_STATUS_CONFIG_LOAD_DUPLICATE_ARG, error_stack);
  test_config_load_error(config, "sim -it 1000 -infer",
                         ERROR_STATUS_CONFIG_LOAD_MISPLACED_COMMAND,
                         error_stack);
  test_config_load_error(config, "sim -i 1000",
                         ERROR_STATUS_CONFIG_LOAD_AMBIGUOUS_COMMAND,
                         error_stack);
  test_config_load_error(config, "sim -it 1000 -l2 CSW21",
                         ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING, error_stack);
  test_config_load_error(config, "set -leaves FRA20",
                         ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING, error_stack);
  test_config_load_error(config, "set -k1 NWL20",
                         ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING, error_stack);
  test_config_load_error(config, "set -k2 CSW21",
                         ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING, error_stack);
  test_config_load_error(config, "set -mode uci",
                         ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_EXEC_MODE,
                         error_stack);
  test_config_load_error(config, "set -gp on",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG,
                         error_stack);
  test_config_load_error(config, "set -gp off",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG,
                         error_stack);
  test_config_load_error(config, "set -hr on",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG,
                         error_stack);
  test_config_load_error(config, "set -hr off",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG,
                         error_stack);
  test_config_load_error(config, "set -tliminfer on",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG,
                         error_stack);
  test_config_load_error(config, "set -seed -2",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "set -pc1 -2",
                         ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "set -pc2 nope",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);
  test_config_load_error(config, "set -icube 1.5",
                         ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "set -icube2 -0.5",
                         ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "set -icube1 on",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);
  test_config_load_error(config, "set -otpenalty -1",
                         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "set -otperiod 0",
                         ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -lex CSW21 -it 1000 -plies",
                         ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES,
                         error_stack);
  test_config_load_error(config, "cgp 1 2 3",
                         ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES,
                         error_stack);
  test_config_load_error(config, "create klv",
                         ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES,
                         error_stack);
  test_config_load_error(config, "sim -bdn invalid_number_of_rows15",
                         ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
                         error_stack);
  test_config_load_error(config, "sim -var Lonify",
                         ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_GAME_VARIANT,
                         error_stack);
  test_config_load_error(config, "sim -bb 3b4",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -s1 random",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_MOVE_SORT_TYPE,
                         error_stack);
  test_config_load_error(config, "sim -s2 none",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_MOVE_SORT_TYPE,
                         error_stack);
  test_config_load_error(config, "sim -r1 top",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_MOVE_RECORD_TYPE,
                         error_stack);
  test_config_load_error(config, "sim -r2 3",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_MOVE_RECORD_TYPE,
                         error_stack);
  test_config_load_error(config, "sim -numplays three",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -numplays 123R456",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -numplays -2",
                         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -plies two",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -plies -3",
                         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -iter six",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -it -6",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -it 0",
                         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -minp 0",
                         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -scond -95",
                         ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -scond 102",
                         ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -scond F",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);
  test_config_load_error(config, "sim -ima 23434.32433.4324",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);
  test_config_load_error(config, "sim -ima -3",
                         ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -ima -4.5",
                         ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -ima none",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);
  test_config_load_error(config, "sim -seed zero",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -threads many",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -threads 0",
                         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -threads -100",
                         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -pfreq x",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                         error_stack);
  test_config_load_error(config, "sim -pfreq -40",
                         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                         error_stack);
  test_config_load_error(config, "sim -l1 CSW21",
                         ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING, error_stack);
  test_config_load_error(config, "sim -l1 CSW21 -l2 DISC2",
                         ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LEXICONS,
                         error_stack);
  test_config_load_error(config, "sim -l1 OSPS49 -l2 DISC2",
                         ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LEXICONS,
                         error_stack);
  test_config_load_error(config, "sim -l1 NWL20 -l2 OSPS49",
                         ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LEXICONS,
                         error_stack);
  test_config_load_error(config, "sim -l1 NWL20 -l2 NWL20 -k2 DISC2",
                         ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LEXICONS,
                         error_stack);
  test_config_load_error(
      config, "sim -l1 NWL20 -l2 CSW21 -ld german",
      ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LETTER_DISTRIBUTION, error_stack);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

void test_config_load_success(void) {
  Config *config = config_create_default_test();

  // Loading with whitespace should not fail
  load_and_exec_config_or_die(config, "           ");

  // Loading with no lexicon data should not fail
  load_and_exec_config_or_die(config, "set -plies 3");

  const char *ld_name = "english";
  int bingo_bonus = 73;
  const char *game_variant = "wordsmog";
  const char *l1 = "CSW21";
  const char *l2 = "NWL20";
  const char *s1 = "score";
  const char *r1 = "all";
  const char *s2 = "equity";
  const char *r2 = "best";
  int num_plays = 10;
  int plies = 4;
  uint64_t max_iterations = 400;
  int stopping_cond = 98;
  int seed = 101;
  int number_of_threads = 6;
  int print_info = 200;

  StringBuilder *test_string_builder = string_builder_create();
  string_builder_add_formatted_string(
      test_string_builder,
      "set -ld %s -bb %d -var %s -l1 %s -l2 %s -s1 %s -r1 "
      "%s -s2 %s -r2 %s  -numplays %d "
      "-plies %d -it "
      "%" PRIu64 " -scond %d -seed %d -threads %d -pfreq %d -gp true -hr true ",
      ld_name, bingo_bonus, game_variant, l1, l2, s1, r1, s2, r2, num_plays,
      plies, max_iterations, stopping_cond, seed, number_of_threads,
      print_info);

  load_and_exec_config_or_die(config, string_builder_peek(test_string_builder));

  assert(config_get_game_variant(config) == GAME_VARIANT_WORDSMOG);
  assert(players_data_get_move_sort_type(config_get_players_data(config), 0) ==
         MOVE_SORT_SCORE);
  assert(players_data_get_move_record_type(config_get_players_data(config),
                                           0) == MOVE_RECORD_ALL);
  assert(players_data_get_move_sort_type(config_get_players_data(config), 1) ==
         MOVE_SORT_EQUITY);
  assert(players_data_get_move_record_type(config_get_players_data(config),
                                           1) == MOVE_RECORD_BEST);
  assert(config_get_bingo_bonus(config) == bingo_bonus);
  assert(config_get_num_plays(config) == num_plays);
  assert(config_get_plies(config) == plies);
  assert(config_get_max_iterations(config) == max_iterations);
  assert(within_epsilon(config_get_stop_cond_pct(config), 98));
  assert(config_get_use_game_pairs(config));
  assert(config_get_human_readable(config));

  // Change some fields, confirm that
  // other fields retain their value.
  ld_name = "english";
  bingo_bonus = 22;
  l1 = "NWL20";
  l2 = "CSW21";
  s1 = "equity";
  r1 = "best";
  s2 = "score";
  r2 = "all";
  plies = 23;
  max_iterations = 6;
  number_of_threads = 9;
  print_info = 850;

  string_builder_clear(test_string_builder);
  string_builder_add_formatted_string(
      test_string_builder,
      "set -ld %s -bb %d -l1 %s -l2 %s  -s1 "
      "%s -r1 %s -s2 %s -r2 %s -plies %d -it %" PRIu64 " "
      "-threads %d "
      "-pfreq %d -gp false -hr false",
      ld_name, bingo_bonus, l1, l2, s1, r1, s2, r2, plies, max_iterations,
      number_of_threads, print_info);

  load_and_exec_config_or_die(config, string_builder_peek(test_string_builder));

  assert(config_get_game_variant(config) == GAME_VARIANT_WORDSMOG);
  assert(players_data_get_move_sort_type(config_get_players_data(config), 0) ==
         MOVE_SORT_EQUITY);
  assert(players_data_get_move_record_type(config_get_players_data(config),
                                           0) == MOVE_RECORD_BEST);
  assert(players_data_get_move_sort_type(config_get_players_data(config), 1) ==
         MOVE_SORT_SCORE);
  assert(players_data_get_move_record_type(config_get_players_data(config),
                                           1) == MOVE_RECORD_ALL);
  assert(config_get_bingo_bonus(config) == bingo_bonus);
  assert(config_get_num_plays(config) == num_plays);
  assert(config_get_plies(config) == plies);
  assert(config_get_max_iterations(config) == max_iterations);
  assert(within_epsilon(config_get_stop_cond_pct(config), 98));
  assert(!config_get_use_game_pairs(config));
  assert(!config_get_human_readable(config));

  string_builder_destroy(test_string_builder);
  config_destroy(config);
}

void assert_lexical_data(Config *config, const char *cmd, const char *l1_name,
                         const char *l2_name, const char *k1_name,
                         const char *k2_name, const char *w1_name,
                         const char *w2_name, const char *ld_name) {
  load_and_exec_config_or_die(config, cmd);
  const PlayersData *pd = config_get_players_data(config);
  assert_strings_equal(players_data_get_data_name(pd, PLAYERS_DATA_TYPE_KWG, 0),
                       l1_name);
  assert_strings_equal(players_data_get_data_name(pd, PLAYERS_DATA_TYPE_KWG, 1),
                       l2_name);
  assert_strings_equal(players_data_get_data_name(pd, PLAYERS_DATA_TYPE_KLV, 0),
                       k1_name);
  assert_strings_equal(players_data_get_data_name(pd, PLAYERS_DATA_TYPE_KLV, 1),
                       k2_name);
  assert_strings_equal(players_data_get_data_name(pd, PLAYERS_DATA_TYPE_WMP, 0),
                       w1_name);
  assert_strings_equal(players_data_get_data_name(pd, PLAYERS_DATA_TYPE_WMP, 1),
                       w2_name);
  const LetterDistribution *ld = config_get_ld(config);
  if (!ld) {
    assert_strings_equal(ld_name, NULL);
  } else {
    assert_strings_equal(ld_get_name(ld), ld_name);
  }
}

void test_config_lexical_data(void) {
  Config *config = config_create_default_test();
  // Check that defaults are set correctly
  assert_lexical_data(config, "set -lex CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", "CSW21", "CSW21", "english");
  // Check that lexicons, leaves, and ld change change
  // successfully if they belong to the same ld type.
  assert_lexical_data(config, "set -l2 NWL20 -ld english_blank_is_5 -k1 NWL20",
                      "CSW21", "NWL20", "NWL20", "CSW21", "CSW21", "NWL20",
                      "english_blank_is_5");
  // The leaves and ld should stay the same since they are
  // the same ld type.
  assert_lexical_data(config, "set -lex CSW21", "CSW21", "CSW21", "NWL20",
                      "CSW21", "CSW21", "CSW21", "english_blank_is_5");
  // Check that the leaves arg behaves as expected
  assert_lexical_data(config, "set -leaves CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", "CSW21", "CSW21", "english_blank_is_5");
  // Check that the leaves arg behaves as expected
  assert_lexical_data(config, "set -leaves NWL20", "CSW21", "CSW21", "NWL20",
                      "NWL20", "CSW21", "CSW21", "english_blank_is_5");
  // Check that defaults are set correctly when switching to a new language
  // and that settings are preserved across commands
  assert_lexical_data(config, "set -lex FRA20", "FRA20", "FRA20", "FRA20",
                      "FRA20", "FRA20", "FRA20", "french");
  assert_lexical_data(config, "set -minp 10", "FRA20", "FRA20", "FRA20",
                      "FRA20", "FRA20", "FRA20", "french");
  assert_lexical_data(config, "set -wmp false", "FRA20", "FRA20", "FRA20",
                      "FRA20", NULL, NULL, "french");
  assert_lexical_data(config, "set -minp 100", "FRA20", "FRA20", "FRA20",
                      "FRA20", NULL, NULL, "french");
  assert_lexical_data(config, "set -wmp false -w1 true", "FRA20", "FRA20",
                      "FRA20", "FRA20", "FRA20", NULL, "french");
  assert_lexical_data(config, "set -minp 20", "FRA20", "FRA20", "FRA20",
                      "FRA20", "FRA20", NULL, "french");
  assert_lexical_data(config, "set -wmp true -w1 false", "FRA20", "FRA20",
                      "FRA20", "FRA20", NULL, "FRA20", "french");
  assert_lexical_data(config, "set -minp 30", "FRA20", "FRA20", "FRA20",
                      "FRA20", NULL, "FRA20", "french");
  assert_lexical_data(config, "set -w1 true -w2 false", "FRA20", "FRA20",
                      "FRA20", "FRA20", "FRA20", NULL, "french");
  assert_lexical_data(config, "set -minp 40", "FRA20", "FRA20", "FRA20",
                      "FRA20", "FRA20", NULL, "french");
  assert_lexical_data(config, "set -wmp true", "FRA20", "FRA20", "FRA20",
                      "FRA20", "FRA20", "FRA20", "french");
  assert_lexical_data(config, "set -minp 50", "FRA20", "FRA20", "FRA20",
                      "FRA20", "FRA20", "FRA20", "french");
  config_destroy(config);

  // Test default use when available settings for WMP
  Config *config2 = config_create_default_test();
  assert_lexical_data(config2, "set -wmp true", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config2, "set -lex CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", "CSW21", "CSW21", "english");
  config_destroy(config2);

  Config *config3 = config_create_default_test();
  assert_lexical_data(config3, "set -wmp false", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config3, "set -lex CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", NULL, NULL, "english");
  config_destroy(config3);

  Config *config4 = config_create_default_test();
  assert_lexical_data(config4, "set -wmp true", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config4, "set -wmp false", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config4, "set -lex CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", NULL, NULL, "english");
  config_destroy(config4);

  Config *config5 = config_create_default_test();
  assert_lexical_data(config5, "set -wmp false", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config5, "set -wmp true", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config5, "set -lex CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", "CSW21", "CSW21", "english");
  config_destroy(config5);

  Config *config6 = config_create_default_test();
  assert_lexical_data(config6, "set -wmp true", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config6, "set -wmp false", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config6, "set -wmp true", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config6, "set -lex CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", "CSW21", "CSW21", "english");
  config_destroy(config6);

  Config *config7 = config_create_default_test();
  assert_lexical_data(config7, "set -wmp false", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config7, "set -wmp true", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config7, "set -wmp false", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config7, "set -lex CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", NULL, NULL, "english");
  config_destroy(config7);

  Config *config8 = config_create_default_test();
  assert_lexical_data(config8, "set -wmp false -w1 true", NULL, NULL, NULL,
                      NULL, NULL, NULL, NULL);
  assert_lexical_data(config8, "set -w2 true", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config8, "set -w2 false", NULL, NULL, NULL, NULL, NULL,
                      NULL, NULL);
  assert_lexical_data(config8, "set -lex CSW21", "CSW21", "CSW21", "CSW21",
                      "CSW21", "CSW21", NULL, "english");
  config_destroy(config8);
}

void test_config_exec_parse_args(void) {
  Config *config = config_create_default_test();

  // Ensure all commands that require game data fail correctly
  assert_config_exec_status(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0",
      ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "addmoves 1",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "gen",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "sim",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "infer 0 3",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "autoplay game 10",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);

  // CGP
  assert_config_exec_status(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 1/2 0/0 0 -lex CSW21",
      ERROR_STATUS_CGP_PARSE_MALFORMED_RACK_LETTERS);
  assert_config_exec_status(config, "cgp " VS_OXY, ERROR_STATUS_SUCCESS);

  // Adding moves
  assert_config_exec_status(config,
                            "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 "
                            "HADJI/ 0/0 0 -lex CSW21;",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(
      config, "add 8A HADJI",
      ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_DISCONNECTED);
  assert_config_exec_status(config, "add 8D HADJI", ERROR_STATUS_SUCCESS);

  // Setting the rack
  assert_config_exec_status(config, "cgp " EMPTY_CGP, ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack AB3C",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  // "." is an alias for "?" (blank tile), so these are well-formed racks.
  assert_config_exec_status(config, "rack .ABC", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack AB.C", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack ABC.", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack ABCDEFGH",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "rack ABCZZZ",
                            ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG);
  assert_config_exec_status(config, "cgp " OPENING_CGP, ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack  FF", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack  ZYYABCF", ERROR_STATUS_SUCCESS);

  // Generating moves
  assert_config_exec_status(config, "cgp " OPENING_CGP, ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);

  // Simulation
  assert_config_exec_status(config, "gen -numplays 2", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim -sinfer true", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -sinfer false", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim AEIN3R -it 1",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "sim AEIN3R -it 1",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "sim AEIN3R -it 1",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "sim AEIN3R -it 1",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "sim AEIN3R -it 1",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "sim -it 1", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim AEINR -it 1", ERROR_STATUS_SUCCESS);
  // Check the opp known rack is set correctly
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t ABCDEFG", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rgs RETINAS -it 1", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(
      config_get_ld(config),
      sim_results_get_known_opp_rack(config_get_sim_results(config)), "");
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com h8 CABFD", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rgs RETINAS -it 1", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(
      config_get_ld(config),
      sim_results_get_known_opp_rack(config_get_sim_results(config)), "ABCDF");
  assert_config_exec_status(config, "rgs RETINAS - -it 1",
                            ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(
      config_get_ld(config),
      sim_results_get_known_opp_rack(config_get_sim_results(config)), "");
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com h8 CABFD", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rgs RETINAS -it 1", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(
      config_get_ld(config),
      sim_results_get_known_opp_rack(config_get_sim_results(config)), "");

  // Inference
  assert_config_exec_status(config, "cgp " EMPTY_CGP, ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer 0 ABC 14",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG);
  assert_config_exec_status(config, "infer 3 ABC 14",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG);
  assert_config_exec_status(config, "infer 1 AB3C 14",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "infer 1 ABC 1R4",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG);
  assert_config_exec_status(config, "infer 1 -4",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "infer 1 8",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG);
  assert_config_exec_status(config, "infer 1 ABC",
                            ERROR_STATUS_CONFIG_LOAD_MISSING_ARG);
  assert_config_exec_status(config, "load testdata/gcgs/muzaks_empyrean.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer josh ABCDE 13",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer josh ABCDE 13 ABCD",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer josh ABCDE 13 ABCD EFG",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer josh ABCDE 13 - EFG",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer josh 3 ABCDE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer josh 3 ABCDE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer josh 3 ABCDE EFG",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer josh 3 ABCDE -",
                            ERROR_STATUS_SUCCESS);
  // Autoplay
  assert_config_exec_status(config,
                            "autoplay move 10 -l1 CSW21 -l2 NWL20 -r1 b -r2 b",
                            ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);
  assert_config_exec_status(config,
                            "autoplay ,,, 10 -l1 CSW21 -l2 NWL20 -r1 b -r2 b",
                            ERROR_STATUS_AUTOPLAY_EMPTY_OPTIONS);
  assert_config_exec_status(config,
                            "autoplay game -10 -l1 CSW21 -l2 NWL20 -r1 b -r2 b",
                            ERROR_STATUS_AUTOPLAY_MALFORMED_NUM_GAMES);
  assert_config_exec_status(config,
                            "autoplay game 10a -l1 CSW21 -l2 NWL20 -r1 b -r2 b",
                            ERROR_STATUS_AUTOPLAY_MALFORMED_NUM_GAMES);
  assert_config_exec_status(config,
                            "autoplay game h -l1 CSW21 -l2 NWL20 -r1 b -r2 b",
                            ERROR_STATUS_AUTOPLAY_MALFORMED_NUM_GAMES);
  assert_config_exec_status(config,
                            "autoplay game 10 -l1 CSW21 -l2 NWL20 -r1 b -r2 b",
                            ERROR_STATUS_SUCCESS);
  // Create
  assert_config_exec_status(
      config, "create klx CSW50 english",
      ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CREATE_DATA_TYPE);
  config_destroy(config);
  config = config_create_default_test();

  // Leave Gen
  assert_config_exec_status(config, "leavegen 2 0",

                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);

  load_and_exec_config_or_die(config, "set -l1 CSW21 -l2 NWL20");
  assert_config_exec_status(config, "leavegen 2 0",
                            ERROR_STATUS_LEAVE_GEN_DIFFERENT_LEXICA_OR_LEAVES);

  load_and_exec_config_or_die(config,
                              "set -l1 CSW21 -l2 CSW21 -k1 CSW21 -k2 NWL20");
  assert_config_exec_status(config, "leavegen 2 0",
                            ERROR_STATUS_LEAVE_GEN_DIFFERENT_LEXICA_OR_LEAVES);

  load_and_exec_config_or_die(config,
                              "set -l1 CSW21 -l2 CSW21 -k1 CSW21 -k2 NWL20");
  assert_config_exec_status(config, "leavegen 2 0",
                            ERROR_STATUS_LEAVE_GEN_DIFFERENT_LEXICA_OR_LEAVES);

  load_and_exec_config_or_die(config,
                              "set -l1 CSW21 -l2 CSW21 -k1 CSW21 -k2 CSW21");
  assert_config_exec_status(config, "leavegen 1 -1",

                            ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS);
  assert_config_exec_status(
      config, "leavegen 1,,1 0",
      ERROR_STATUS_AUTOPLAY_MALFORMED_MINIMUM_LEAVE_TARGETS);
  assert_config_exec_status(
      config, "leavegen 1,2,3,h 0",
      ERROR_STATUS_AUTOPLAY_MALFORMED_MINIMUM_LEAVE_TARGETS);
  assert_config_exec_status(
      config, "leavegen 1,2,3,-4 0",
      ERROR_STATUS_AUTOPLAY_MALFORMED_MINIMUM_LEAVE_TARGETS);
  assert_config_exec_status(config, "autoplay games,winpct 10000 -gp true",
                            ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);
  assert_config_exec_status(config, "autoplay games,leaves 10000 -gp true",
                            ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);
  assert_config_exec_status(config,
                            "autoplay winpct,games,leaves 10000 -gp true",
                            ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);

  // Load

  Config *config2 = config_create_default_test();
  assert_config_exec_status(
      config2, "load", ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES);
  assert_config_exec_status(config2, "load sheets.google.com",
                            ERROR_STATUS_GCG_PARSE_GAME_EVENT_BEFORE_PLAYER);
  assert_config_exec_status(config2, "load testdata/gcgs/lexicon_missing.gcg",
                            ERROR_STATUS_GCG_PARSE_LEXICON_NOT_SPECIFIED);
  assert_config_exec_status(config2, "load testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  config_destroy(config2);

  // Show

  Config *config3 = config_create_default_test();
  assert_config_exec_status(config3, "shgame",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  config_destroy(config3);

  Config *config4 = config_create_default_test();
  assert_config_exec_status(config4, "load testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config4, "shgame", ERROR_STATUS_SUCCESS);
  config_destroy(config4);

  // Next, previous, goto
  Config *config6 = config_create_default_test();

  // Failure case: game not loaded
  assert_config_exec_status(config6, "previous",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config6, "next",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config6, "goto 28",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);

  // Out-of-range failures and expected success behavior
  assert_config_exec_status(config6, "load testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config6, "previous",
                            ERROR_STATUS_GAME_HISTORY_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config6, "next", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config6, "goto 28000",
                            ERROR_STATUS_GAME_HISTORY_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config6, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config6, "next",
                            ERROR_STATUS_GAME_HISTORY_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config6, "previous", ERROR_STATUS_SUCCESS);
  config_destroy(config6);

  config_destroy(config);
}

// Confirms the "rg" command sets the player rack and generates moves (like
// "rack" followed by "generate"), without running a simulation like
// "rgsimulate"/"rgs" does. Also confirms "rg" resolves to itself rather
// than being treated as an ambiguous abbreviation of "rgsimulate": the full
// command name is "rg" so the exact-match check in get_token_from_string
// wins before "rg" is ever considered a prefix of "rgsimulate".
void test_config_rack_and_gen(void) {
  Config *config = config_create_default_test();

  assert_config_exec_status(config, "cgp " EMPTY_CGP, ERROR_STATUS_SUCCESS);

  // Malformed and unavailable racks are rejected the same way "rack"
  // rejects them.
  assert_config_exec_status(config, "rg AB3C",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG);
  assert_config_exec_status(config, "rg ABCZZZ",
                            ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG);

  assert_config_exec_status(config, "cgp " OPENING_CGP, ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rg AEINRST", ERROR_STATUS_SUCCESS);

  const Game *game = config_get_game(config);
  const Rack *player_on_turn_rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  assert_rack_equals_string(config_get_ld(config), player_on_turn_rack,
                            "AEINRST");
  assert(move_list_get_count(config_get_move_list(config)) > 0);
  // Unlike "rgsimulate"/"rgs", "rg" must not run a simulation.
  assert(sim_results_get_number_of_plays(config_get_sim_results(config)) == 0);

  config_destroy(config);
}

// Runs the given opponent known rack argument through the "sim", "gsim",
// and "rgs" commands and asserts each returns expected_status. The game is
// reloaded from OPENING_CGP before every invocation so that each command
// sees the same bag/rack state regardless of what a previous simulation
// left behind.
//
// Under OPENING_CGP, player 1 (the opponent) holds HIJKLM? and the bag
// holds everything else: A:8 B:1 C:1 D:3 E:11 F:1 G:2 H:1 I:8 J:0 K:0 L:3
// M:1 N:6 O:8 P:2 Q:1 R:6 S:4 T:6 U:4 V:2 W:2 X:1 Y:2 Z:1 blank:1 (opp_rack
// counts add back on top of the bag when checking drawability, so e.g. H is
// drawable even though the bag alone only has 1 left of the 2 total).
static void assert_sim_family_opp_rack_status(Config *config,
                                              const char *opp_rack_arg,
                                              error_code_t expected_status) {
  assert_config_exec_status(config, "cgp " OPENING_CGP, ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen -numplays 2", ERROR_STATUS_SUCCESS);
  char *sim_cmd = get_formatted_string("sim %s -it 1", opp_rack_arg);
  assert_config_exec_status(config, sim_cmd, expected_status);
  free(sim_cmd);

  // gsimulate and rgsimulate generate their own moves, so no prior "gen" is
  // needed.
  assert_config_exec_status(config, "cgp " OPENING_CGP, ERROR_STATUS_SUCCESS);
  char *gsim_cmd = get_formatted_string("gsim %s -it 1", opp_rack_arg);
  assert_config_exec_status(config, gsim_cmd, expected_status);
  free(gsim_cmd);

  assert_config_exec_status(config, "cgp " OPENING_CGP, ERROR_STATUS_SUCCESS);
  char *rgs_cmd = get_formatted_string("rgs RETINAS %s -it 1", opp_rack_arg);
  assert_config_exec_status(config, rgs_cmd, expected_status);
  free(rgs_cmd);
}

// Confirms that an opponent rack specified for the "sim"/"gsimulate"/
// "rgsimulate" commands is validated against the bag the same way the
// player's own rack is, across an empty, partially known, and fully known
// opponent rack. Before this check existed, an opponent rack that was not
// actually available in the bag (e.g. requesting tiles already held by the
// player or already exhausted from the bag) would reach set_random_rack()
// during simulation and log_fatal(), crashing the process instead of
// returning an error.
void test_config_sim_opp_rack_not_in_bag(void) {
  Config *config = config_create_default_test();

  // Empty: '-' forces an unknown/random opponent rack, which skips the bag
  // check entirely, so it must always succeed.
  assert_sim_family_opp_rack_status(config, "-", ERROR_STATUS_SUCCESS);

  // Partially known (fewer than RACK_SIZE letters).
  assert_sim_family_opp_rack_status(config, "AB", ERROR_STATUS_SUCCESS);
  // Only a single Z exists in the English tile distribution, and
  // OPENING_CGP does not place one on the board or in either player's
  // rack, so asking for two Z's in the opponent's rack is impossible.
  assert_sim_family_opp_rack_status(config, "ZZ",
                                    ERROR_STATUS_SIM_OPP_RACK_NOT_IN_BAG);

  // Fully known (RACK_SIZE letters).
  // A rack the bag can actually supply.
  assert_sim_family_opp_rack_status(config, "BCFGHIL", ERROR_STATUS_SUCCESS);
  // The opponent's own currently held rack is trivially drawable.
  assert_sim_family_opp_rack_status(config, "HIJKLM?", ERROR_STATUS_SUCCESS);
  // Only 1 Z exists in total, so 7 of them can never be drawn.
  assert_sim_family_opp_rack_status(config, "ZZZZZZZ",
                                    ERROR_STATUS_SIM_OPP_RACK_NOT_IN_BAG);

  config_destroy(config);
}

void test_config_wmp(void) {
  ErrorStack *error_stack = error_stack_create();
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  const PlayersData *players_data = config_get_players_data(config);
  WMP *wmp1 = NULL;
  const WMP *wmp2 = NULL;
  const char *invalid_wmp_name = "invalid wmp name";

  // Players start off with wmp by default
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) ==
         players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1));
  wmp1 = players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0);
  wmp2 = players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1);

  // Setting some unrelated fields shouldn't change the status of wmp
  test_config_load_error(config, "set -pfreq 1000", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == wmp1);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == wmp2);

  // Turn off the wmp for both players
  test_config_load_error(config, "set -wmp false", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == NULL);

  // Setting some unrelated fields shouldn't change the status of wmp
  test_config_load_error(config, "set -pfreq 500", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == NULL);

  // Both players should share the same wmp
  test_config_load_error(config, "set -wmp true -pfreq 1000",
                         ERROR_STATUS_SUCCESS, error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) ==
         players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1));
  wmp1 = players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0);
  wmp2 = players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1);

  // Setting some unrelated fields shouldn't change the status of wmp
  test_config_load_error(config, "set -pfreq 1000", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) ==
         players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1));
  assert(wmp1 == players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0));
  assert(wmp2 == players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1));

  // Unset the wmp for player one
  test_config_load_error(config, "set -w1 false", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == wmp1);

  // Setting some unrelated fields shouldn't change the status of wmp
  test_config_load_error(config, "set -pfreq 100", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == wmp1);

  // Update the name of wmp1 to confirm that the update is not persisted when
  // the wmp is reloaded later in this test.
  free(wmp1->name);
  wmp1->name = string_duplicate(invalid_wmp_name);

  // Unset the wmp for player two
  test_config_load_error(config, "set -w2 false", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == NULL);

  // Setting some unrelated fields shouldn't change the status of wmp
  test_config_load_error(config, "set -pfreq 1000", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == NULL);

  // Set the wmp for player one
  test_config_load_error(config, "set -w1 true", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == NULL);

  // The wmp should have been reloaded from the lexicon name.
  wmp1 = players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0);
  assert_strings_equal(wmp1->name, "CSW21");

  // Setting some unrelated fields shouldn't change the status of wmp
  test_config_load_error(config, "set -pfreq 100000", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == wmp1);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != wmp1);

  // Change lexicons
  test_config_load_error(config, "set -lex NWL20", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == NULL);
  // The wmp should be a different pointer now
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != wmp1);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != wmp1);
  wmp1 = players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0);

  // Setting some unrelated fields shouldn't change the status of wmp
  test_config_load_error(config, "set -pfreq 100000", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == wmp1);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != wmp1);

  // Set the wmp for player two
  test_config_load_error(config, "set -w2 true", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == wmp1);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == wmp1);

  // Setting some unrelated fields shouldn't change the status of wmp
  test_config_load_error(config, "set -pfreq 100000", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) == wmp1);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) == wmp1);

  // Change lexicons
  test_config_load_error(config, "set -lex CSW21", ERROR_STATUS_SUCCESS,
                         error_stack);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != wmp1);
  assert(players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) ==
         players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1));

  config_destroy(config);
  error_stack_destroy(error_stack);
}

// No two commands or options share a name, so that each name, with its dash
// or without, is typed for one of them.
static void test_config_names_unique(void) {
  Config *config = config_create_default_test();
  for (int token_idx = 0; token_idx < NUMBER_OF_ARG_TOKENS; token_idx++) {
    for (int other_idx = token_idx + 1; other_idx < NUMBER_OF_ARG_TOKENS;
         other_idx++) {
      if (strings_equal(config_get_parg_name(config, token_idx),
                        config_get_parg_name(config, other_idx))) {
        printf("tokens %d and %d share the name %s\n", token_idx, other_idx,
               config_get_parg_name(config, token_idx));
        assert(false);
      }
    }
  }
  config_destroy(config);
}

void test_trie(void) {
  // The Trie struct is used to find the shortest unambiguous strings for each
  // command
  Trie *trie = trie_create();
  assert(trie_get_shortest_unambiguous_index(trie, "anything") == 0);
  assert(trie_get_shortest_unambiguous_index(trie, "apron") == 0);
  assert(trie_get_shortest_unambiguous_index(trie, "banana") == 0);
  trie_add_word(trie, "apple");
  trie_add_word(trie, "banana");
  trie_add_word(trie, "apron");
  trie_add_word(trie, "carrot");
  assert(trie_get_shortest_unambiguous_index(trie, "apron") == 3);
  assert(trie_get_shortest_unambiguous_index(trie, "apple") == 3);
  assert(trie_get_shortest_unambiguous_index(trie, "banana") == 1);
  assert(trie_get_shortest_unambiguous_index(trie, "carrot") == 1);
  trie_add_word(trie, "carry");
  assert(trie_get_shortest_unambiguous_index(trie, "carrot") == 5);
  trie_destroy(trie);
}

void display_whole_game(const char *game_to_load) {
  Config *config = config_create_default_test();
  StringBuilder *cmd_sb = string_builder_create();
  string_builder_add_formatted_string(cmd_sb, "load %s -lex CSW21",
                                      game_to_load);
  assert_config_exec_status(config, string_builder_peek(cmd_sb),
                            ERROR_STATUS_SUCCESS);
  string_builder_clear(cmd_sb);
  const GameHistory *game_history = config_get_game_history(config);
  const int num_events = game_history_get_num_events(game_history);
  for (int i = 0; i < 2; i++) {
    for (int j = 0; j <= num_events; j++) {
      string_builder_add_formatted_string(cmd_sb, "goto %d", j);
      error_code_t error_code =
          get_config_exec_status(config, string_builder_peek(cmd_sb));
      string_builder_clear(cmd_sb);
      if (error_code == ERROR_STATUS_GAME_HISTORY_INDEX_OUT_OF_RANGE) {
        break;
      }
      if (error_code != ERROR_STATUS_SUCCESS) {
        log_fatal("display game test encountered unexpected error: %d",
                  error_code);
      }
    }
    assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
    assert_config_exec_status(config, "set -pretty true", ERROR_STATUS_SUCCESS);
  }
  string_builder_destroy(cmd_sb);
  config_destroy(config);
}

void test_game_display(void) {
  display_whole_game(TESTDATA_FILEPATH "gcgs/success.gcg");
  display_whole_game(TESTDATA_FILEPATH "gcgs/success_standard.gcg");
  display_whole_game(TESTDATA_FILEPATH "gcgs/success_six_pass.gcg");
  display_whole_game(TESTDATA_FILEPATH "gcgs/success_just_last_rack.gcg");
  display_whole_game(TESTDATA_FILEPATH "gcgs/success_long_game.gcg");
}

enum {
  // The longest first sentence of a help text, which a list shows on one line.
  HELP_SUMMARY_MAX_LENGTH = 100,
};

// The output of a help command that must succeed. Caller owns the result.
static char *get_help_output(Config *config, const char *command) {
  // assert_config_exec_status leaves the status at started.
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_FINISHED);
  ErrorStack *error_stack = error_stack_create();
  char *output = NULL;
  assert(run_str_api_command(config, error_stack, command, &output));
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return output;
}

static void assert_help_has(Config *config, const char *command,
                            const char *expected_text) {
  char *output = get_help_output(config, command);
  if (!has_substring(output, expected_text)) {
    printf("'%s' does not print '%s':\n%s\n", command, expected_text, output);
    abort();
  }
  free(output);
}

// Every option is in one group and every command in one section of the index,
// so nothing goes missing from help.
static void assert_help_table_is_complete(void) {
  int times_seen[NUMBER_OF_ARG_TOKENS + 1] = {0};
  for (int group_idx = 0; group_idx < NUMBER_OF_HELP_OPTION_GROUPS;
       group_idx++) {
    const HelpOptionGroup *group = help_table_get_option_group(group_idx);
    assert(group->num_rows > 0);
    for (int row_idx = 0; row_idx < group->num_rows; row_idx++) {
      const HelpOptionRow *row = &group->rows[row_idx];
      times_seen[row->both_players]++;
      times_seen[row->player_one]++;
      times_seen[row->player_two]++;
    }
  }
  const int num_sections = help_table_get_num_command_sections();
  for (int section_idx = 0; section_idx < num_sections; section_idx++) {
    const HelpCommandSection *section =
        help_table_get_command_section(section_idx);
    for (int command_idx = 0; command_idx < section->num_commands;
         command_idx++) {
      const arg_token_t command = section->commands[command_idx];
      times_seen[command]++;
      assert(help_table_find_option_group(command) ==
             NUMBER_OF_HELP_OPTION_GROUPS);
      // A command with no row in the table fails here.
      for (int group_idx = 0; group_idx < NUMBER_OF_HELP_OPTION_GROUPS;
           group_idx++) {
        assert(!(help_table_command_lists_group(command, group_idx) &&
                 help_table_command_points_to_group(command, group_idx)));
      }
    }
  }
  for (int token_idx = 0; token_idx < NUMBER_OF_ARG_TOKENS; token_idx++) {
    if (times_seen[token_idx] != 1) {
      printf("token %d is in the help table %d times\n", token_idx,
             times_seen[token_idx]);
      abort();
    }
  }
}

static void test_config_help(void) {
  assert_help_table_is_complete();

  Config *config = config_create_default_test();
  assert_config_exec_status(config, "help holp",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  assert_config_exec_status(config, "help l",
                            ERROR_STATUS_CONFIG_LOAD_AMBIGUOUS_COMMAND);
  assert_config_exec_status(config, "help set", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "help", ERROR_STATUS_SUCCESS);

  // The async commands are listed by help, so help knows them.
  assert_help_has(config, "help stop", "Stops the currently running command.");
  assert_help_has(config, "help sto", "Stops the currently running command.");
  assert_help_has(config, "help status", "Prints the status");
  assert_help_has(config, "help sta", "Prints the status");
  assert_help_has(config, "help s", "Shows the current game.");
  assert_config_exec_status(config, "help stopp",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);

  // An option can be asked about as it is typed, and asking does not set it.
  assert_help_has(config, "help -numplays", "Specifies the number of plays");
  assert_help_has(config, "help numplays", "Specifies the number of plays");
  assert_config_exec_status(config, "help -holp",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  assert_config_exec_status(config, "help -numplays 3",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  assert_config_exec_status(config, "help -",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);

  // Every name shown is one that reaches the entry, as it is typed.
  assert_help_has(config, "help", "\n  rr, rrack ");
  assert_help_has(config, "help", "\n  r, rack ");
  assert_help_has(config, "help", "\n  p1 ");
  assert_help_has(config, "help numplays", "-nump, -numplays\n");
  assert_help_has(config, "help numplays", "-numplays 150\n");
  assert_help_has(config, "help rrack", "rr, rrack\n");

  // A sentence ends at the end of a word, not at a dot inside one.
  assert_help_has(config, "help session",
                  "to settings.txt after every command.\n");

  // A command's help lists its own options and points to the rest.
  assert_help_has(config, "help simulate", "Simulation options\n");
  assert_help_has(config, "help simulate", "-plies, -pl1, -pl2");
  assert_help_has(config, "help simulate", "Also uses\n");
  assert_help_has(config, "help simulate", "help generate\n");
  assert_help_has(config, "help analyze", "-apegmaxbag");
  assert_help_has(config, "help analyze", "-arlamcbag");
  assert_help_has(config, "help analyze", "help peg\n");
  assert_help_has(config, "help peg", "-pegtlim");
  char *next_help = get_help_output(config, "help next");
  assert(!has_substring(next_help, "Also uses"));
  free(next_help);

  // An option's help names the commands that use it, in any of its forms.
  assert_help_has(config, "help plies", "Used by: ");
  assert_help_has(config, "help pl1", "simulate, gsimulate, rgsimulate");
  assert_help_has(config, "help -eplies", "endgame, analyze, autoplay");
  // A shared option applies too widely, so it points to its topic.
  assert_help_has(config, "help lex", "Game setup options: help setup\n");
  char *numplays_help = get_help_output(config, "help numplays");
  assert(!has_substring(numplays_help, "setoptions"));
  free(numplays_help);

  // The index is every command by task, and no options.
  char *index = get_help_output(config, "help");
  assert(!has_substring(index, "-numplays"));
  const int num_sections = help_table_get_num_command_sections();
  for (int section_idx = 0; section_idx < num_sections; section_idx++) {
    const HelpCommandSection *section =
        help_table_get_command_section(section_idx);
    assert(has_substring(index, section->title));
    for (int command_idx = 0; command_idx < section->num_commands;
         command_idx++) {
      StringBuilder *command_sb = string_builder_create();
      config_add_help_summary(config, section->commands[command_idx],
                              command_sb);
      assert(has_substring(index, string_builder_peek(command_sb)));
      string_builder_destroy(command_sb);
    }
  }
  assert(has_substring(index, "While a command runs"));
  assert(has_substring(index, "Stops the currently running command."));
  assert(has_substring(index, "help " HELP_TOPIC_ALL_OPTIONS));
  assert(has_substring(index, "help setup"));
  free(index);

  // Every group can be reached from where the table says it is.
  char *all_options = get_help_output(config, "help options");
  for (int group_idx = 0; group_idx < NUMBER_OF_HELP_OPTION_GROUPS;
       group_idx++) {
    const HelpOptionGroup *group = help_table_get_option_group(group_idx);
    assert(has_substring(all_options, group->title));
    char *group_command = get_formatted_string("help %s", group->help_subject);
    assert_help_has(config, group_command, group->title);
    assert_help_has(config, group_command, "-");
    free(group_command);
  }
  // Every row of every group is listed, with its summary.
  StringBuilder *row_sb = string_builder_create();
  for (int group_idx = 0; group_idx < NUMBER_OF_HELP_OPTION_GROUPS;
       group_idx++) {
    const HelpOptionGroup *group = help_table_get_option_group(group_idx);
    for (int row_idx = 0; row_idx < group->num_rows; row_idx++) {
      const HelpOptionRow *row = &group->rows[row_idx];
      string_builder_clear(row_sb);
      config_add_help_summary(config,
                              row->both_players != NUMBER_OF_ARG_TOKENS
                                  ? row->both_players
                                  : row->player_one,
                              row_sb);
      assert(has_substring(all_options, string_builder_peek(row_sb)));
    }
  }
  string_builder_destroy(row_sb);
  free(all_options);

  StringBuilder *summary_sb = string_builder_create();
  for (int token_idx = 0; token_idx < NUMBER_OF_ARG_TOKENS; token_idx++) {
    string_builder_clear(summary_sb);
    config_add_help_summary(config, token_idx, summary_sb);
    const size_t summary_length = string_builder_length(summary_sb);
    if (summary_length == 0 || summary_length > HELP_SUMMARY_MAX_LENGTH) {
      printf("help summary of token %d is %zu characters: %s\n", token_idx,
             summary_length, string_builder_peek(summary_sb));
      abort();
    }
  }
  string_builder_destroy(summary_sb);
  config_destroy(config);
}

void test_config_anno(void) {
  // Commit and challenge
  Config *config = config_create_default_test();
  assert_config_exec_status(config, "set -iterations 100",
                            ERROR_STATUS_SUCCESS);

  const char *p1_name = "Alice Lastname-Jones";
  const char *p1_nickname = "Alice_Lastname-Jones";
  const char *p2_name = "Bob Lastname-Jones";
  const char *p2_nickname = "Bob_Lastname-Jones";
  StringBuilder *name_sb = string_builder_create();
  assert_config_exec_status(config, "sw",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "note",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "note ",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "note a",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "note a b",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);

  assert_config_exec_status(config, "set -lex CSW21", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1",
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config, "sw", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);

  string_builder_add_formatted_string(name_sb, "p1 %s", p1_name);
  assert_config_exec_status(config, string_builder_peek(name_sb),
                            ERROR_STATUS_SUCCESS);
  string_builder_clear(name_sb);
  string_builder_add_formatted_string(name_sb, "p2 %s", p2_name);
  assert_config_exec_status(config, string_builder_peek(name_sb),
                            ERROR_STATUS_SUCCESS);
  string_builder_clear(name_sb);

  assert_config_exec_status(config, "note a b",
                            ERROR_STATUS_NOTE_NO_GAME_EVENTS);

  const GameHistory *game_history = config_get_game_history(config);
  assert_config_exec_status(config, "sw", ERROR_STATUS_SUCCESS);
  assert_strings_equal(game_history_player_get_name(game_history, 0), p2_name);
  assert_strings_equal(game_history_player_get_nickname(game_history, 0),
                       p2_nickname);
  assert_strings_equal(game_history_player_get_name(game_history, 1), p1_name);
  assert_strings_equal(game_history_player_get_nickname(game_history, 1),
                       p1_nickname);

  assert_config_exec_status(config, "sw", ERROR_STATUS_SUCCESS);
  assert_strings_equal(game_history_player_get_name(game_history, 0), p1_name);
  assert_strings_equal(game_history_player_get_nickname(game_history, 0),
                       p1_nickname);
  assert_strings_equal(game_history_player_get_name(game_history, 1), p2_name);
  assert_strings_equal(game_history_player_get_nickname(game_history, 1),
                       p2_nickname);

  p1_name = "a";
  p2_name = "b";
  string_builder_add_formatted_string(name_sb, "p1 %s", p1_name);
  assert_config_exec_status(config, string_builder_peek(name_sb),
                            ERROR_STATUS_SUCCESS);
  string_builder_clear(name_sb);
  string_builder_add_formatted_string(name_sb, "p2 %s", p2_name);
  assert_config_exec_status(config, string_builder_peek(name_sb),
                            ERROR_STATUS_SUCCESS);
  string_builder_clear(name_sb);

  const Game *game = config_get_game(config);
  const Bag *bag = game_get_bag(game);
  const int bag_initial_total = bag_get_letters(bag);

  // Generating moves with 0, 1, and 2 letters should complete without error
  assert_config_exec_status(config, "set -numplays 15", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "s", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "r A", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "s", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "r AB", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "s", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack ABC", ERROR_STATUS_SUCCESS);
  assert(bag_initial_total == bag_get_letters(bag) + 3);
  assert_config_exec_status(config, "rack ABCDEFG", ERROR_STATUS_SUCCESS);
  assert(bag_initial_total == bag_get_letters(bag) + 7);

  // Test error cases
  assert_config_exec_status(config, "com 1",
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config, "com pass ABC",
                            ERROR_STATUS_COMMIT_EXTRANEOUS_ARG);
  assert_config_exec_status(config, "com pass ABC EFG",
                            ERROR_STATUS_COMMIT_EXTRANEOUS_ARG);
  assert_config_exec_status(config, "com 8d FADGE XYZ",
                            ERROR_STATUS_COMMIT_EXTRANEOUS_ARG);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 100",
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config, "com pass ABC",
                            ERROR_STATUS_COMMIT_EXTRANEOUS_ARG);
  assert_config_exec_status(config, "com pass ABC EFG",
                            ERROR_STATUS_COMMIT_EXTRANEOUS_ARG);
  assert_config_exec_status(config, "com 8d FADGE XYZ",
                            ERROR_STATUS_COMMIT_EXTRANEOUS_ARG);
  // Sim should work normally even after commit errors
  assert_config_exec_status(config, "sim -seed 1 -iterations 100 -minp 50",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gsim -seed 1", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 0",
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config, "com 100",
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config, "com 1 ABC",
                            ERROR_STATUS_COMMIT_EXTRANEOUS_ARG);
  assert_config_exec_status(config, "com 1 ABC DEF",
                            ERROR_STATUS_COMMIT_EXTRANEOUS_ARG);
  assert_config_exec_status(config, "com ex",
                            ERROR_STATUS_COMMIT_MISSING_EXCHANGE_OR_PLAY);
  assert_config_exec_status(config, "com 8d",
                            ERROR_STATUS_COMMIT_MISSING_EXCHANGE_OR_PLAY);
  assert_config_exec_status(
      config, "ov a -10",
      ERROR_STATUS_TIME_PENALTY_NO_PREVIOUS_CUMULATIVE_SCORE);

  game = config_get_game(config);
  bag = game_get_bag(game);

  assert(game_get_player_on_turn_index(game) == 0);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 8d FADGE", ERROR_STATUS_SUCCESS);
  assert(bag_initial_total == bag_get_letters(bag) + 5);

  // Check that the note command works

  game_history = config_get_game_history(config);
  assert_config_exec_status(config, "note a", ERROR_STATUS_SUCCESS);
  assert_strings_equal(
      game_history_get_note_for_most_recent_event(game_history), "a");

  assert_config_exec_status(config, "note", ERROR_STATUS_SUCCESS);
  assert_strings_equal(
      game_history_get_note_for_most_recent_event(game_history), NULL);

  assert_config_exec_status(config, "note  a b", ERROR_STATUS_SUCCESS);
  assert_strings_equal(
      game_history_get_note_for_most_recent_event(game_history), " a b");

  assert_config_exec_status(config, "note  a b ", ERROR_STATUS_SUCCESS);
  assert_strings_equal(
      game_history_get_note_for_most_recent_event(game_history), " a b ");

  assert_config_exec_status(config, "note", ERROR_STATUS_SUCCESS);
  assert_strings_equal(
      game_history_get_note_for_most_recent_event(game_history), NULL);

  assert_config_exec_status(config, "note  ", ERROR_STATUS_SUCCESS);
  assert_strings_equal(
      game_history_get_note_for_most_recent_event(game_history), " ");

  assert_config_exec_status(config, "note ", ERROR_STATUS_SUCCESS);
  assert_strings_equal(
      game_history_get_note_for_most_recent_event(game_history), NULL);

  // Test an overtime error case
  assert_config_exec_status(
      config, "ov a -10",
      ERROR_STATUS_GCG_PARSE_END_GAME_EVENT_BEFORE_GAME_END);

  game = config_get_game(config);
  bag = game_get_bag(game);

  assert_config_exec_status(config, "r XEQUIES", ERROR_STATUS_SUCCESS);
  assert(bag_initial_total == bag_get_letters(bag) + 12);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gsim", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));
  assert_config_exec_status(config, "sim", ERROR_STATUS_SIM_NO_MOVES);

  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "rack JANIZAR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(153));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "chal 7", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "rack DISLINK", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "c i9 IDS", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(159));

  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "r SINATE?", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "c 11d ANTIQuES", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(274));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "r DISLINK", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex LKNSD", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(274));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "rack AAEEOT?", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex AAEEOT", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(274));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "rack IIIOOPY", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com PaSs", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(274));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  // Test game nav with challenge bonuses

  // Test next
  assert_config_exec_status(config, "goto 0", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(0));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));

  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));

  // The next command should play the turn and the challenge bonus
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  // The next command should play the turn and the challenge bonus
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  // The next command should play the turn but not the phony tiles returned
  // event
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(159));

  // The next command should play the phony tiles returned event
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(274));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  // Test previous
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(159));

  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));

  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(0));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));

  assert_config_exec_status(config, "p",
                            ERROR_STATUS_GAME_HISTORY_INDEX_OUT_OF_RANGE);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(0));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));

  // Test that goto correctly goes to the challenge bonus
  // Both goto 2 and goto 3 should go to the same challenge bonus
  assert_config_exec_status(config, "goto 2", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "goto 3", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  // Both goto 4 and goto 5 should go to the same challenge bonus
  assert_config_exec_status(config, "goto 4", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  assert_config_exec_status(config, "goto 5", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  // goto the IDS play before it was challenged off
  assert_config_exec_status(config, "goto 6", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(159));

  // goto the IDS play after it was challenged off
  assert_config_exec_status(config, "goto 7", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(130));

  // Remove the challenge on EXEQUIES
  assert_config_exec_status(config, "goto 3", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "unchal", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(28));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim", ERROR_STATUS_SIM_NO_MOVES);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(154));

  // Now that a challenge has been removed, the game event indexes
  // shift down by 1 and goto 3 is now the next play.
  assert_config_exec_status(config, "goto 3", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "goto 4", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(160));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "unchal", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(153));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  // Now that another challenge has been removed, the game event indexes
  // shift down by 1 and goto 3 is now the next play.
  assert_config_exec_status(config, "goto 3", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 1);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(153));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "goto EnD", ERROR_STATUS_SUCCESS);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(267));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "next",
                            ERROR_STATUS_GAME_HISTORY_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config, "goto StARt", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev",
                            ERROR_STATUS_GAME_HISTORY_INDEX_OUT_OF_RANGE);

  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BONSOIR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack DISLINK", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(267));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "rack BONSOIR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(258));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(113));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  // Make sure time penalty works after six pass
  assert_config_exec_status(config, "ov a -8", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(250));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(113));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(267));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(113));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(267));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(267));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(113));

  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(258));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(113));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_NONE);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(267));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  // **************************************
  // *** Test some six pass error cases ***
  // **************************************
  assert_config_exec_status(config, "rack DISLINK", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex DISLINK OVERHOTB",
                            ERROR_STATUS_COMMIT_INVALID_PASS_OUT_RACK);
  assert_config_exec_status(config, "com ex DISLINK OVE4OTB",
                            ERROR_STATUS_COMMIT_INVALID_PASS_OUT_RACK);
  assert_config_exec_status(config, "com ex DISLINK ZZZZZZZ",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BONSOIR", ERROR_STATUS_SUCCESS);
  // This error is from trying to draw ZZZZZZZ after the previous exchange
  assert_config_exec_status(config, "com ex BONSOIR EEEEGGP",
                            ERROR_STATUS_COMMIT_PASS_OUT_RACK_NOT_IN_BAG);
  // Go back one turn to redo the exchange
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack DISLINK", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  // In this scenario where the 5th 0 score turn is a pass with DISLINK
  // and the 6th 0 score turn is an exchange drawing into the K, there
  // should be an error thrown because the K is always on the rack
  // of the player who passed holding DISLINK.
  assert_config_exec_status(config, "rack BONSOIR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex BONSOIR EEEEGGK",
                            ERROR_STATUS_COMMIT_PASS_OUT_RACK_NOT_IN_BAG);
  // Go back one turn to redo the exchange
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);

  // **************************************
  // ********* Resume normal play *********
  // **************************************
  assert_config_exec_status(config, "com ex DISLINK ?BFHUVY",
                            ERROR_STATUS_SUCCESS);
  // Game was restored from backup after errors
  game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_NONE);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(267));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(125));

  assert_config_exec_status(config, "rack BONSOIR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex BONSOIR EEEEGGP",
                            ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(256));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(105));

  // Rewind past the six pass and commit a new tile placement move to
  // start towards a standard game end.
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack bonSOIR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack DISlink", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack undeway", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack ccttuu?", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack gveaway", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack BERLEED", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack OVERHOT", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack PLENIPO", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "rack MAMALIG", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "g", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_NONE);

  assert_config_exec_status(config, "rack FOOTROE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "s", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "HIRT");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)),
                            "EFOOORT");
  assert_config_exec_status(config, "com 2K FOP", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "HIRT");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)), "EOORT");
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "HIRT");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)),
                            "EFOOORT");
  assert_config_exec_status(config, "com C1 FORDO", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "HIRT");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)), "EOT");
  assert_config_exec_status(config, "com N1 HI", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "RT");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)), "EOT");
  assert_config_exec_status(config, "com J3 TO", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "RT");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)), "E");
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);

  // Commit FOOTROPE
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(595));
  assert(game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "rack THIR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(
      config, "com 1", ERROR_STATUS_COMMIT_WAITING_FOR_PASS_OR_CHALLENGE_BONUS);
  // This error triggers a restore from backup, so the game pointer and game
  // history has changed
  game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(595));
  assert(game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(609));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(595));
  assert(game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_NONE);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(515));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "rack FOOTROE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(595));
  assert(game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "chal 10", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(619));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(605));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_NONE);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(515));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(605));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "unchal", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(595));
  assert(game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  // Test an overtime error case
  assert_config_exec_status(config, "ov a -10",
                            ERROR_STATUS_GCG_PARSE_PREMATURE_TIME_PENALTY);

  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(609));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "s", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 2G TOOFROPE", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(607));
  assert(game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "s", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_NONE);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(515));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "HIRT");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)),
                            "EFOOORT");

  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack FOOTROE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(609));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  // Test overtime cases
  assert_config_exec_status(
      config, "ov c -10",
      ERROR_STATUS_TIME_PENALTY_UNRECOGNIZED_PLAYER_NICKNAME);
  assert_config_exec_status(config, "ov a 10",
                            ERROR_STATUS_TIME_PENALTY_INVALID_VALUE);

  assert_config_exec_status(config, "ov a -11", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(720));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(609));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "ov a -10",
                            ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY);
  assert_config_exec_status(config, "ov a -100",
                            ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY);

  assert_config_exec_status(config, "ov b -9", ERROR_STATUS_SUCCESS);
  game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(720));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(600));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "ov a -10",
                            ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY);
  assert_config_exec_status(config, "ov a -100",
                            ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY);
  assert_config_exec_status(config, "ov b -10",
                            ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY);
  assert_config_exec_status(config, "ov b -100",
                            ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY);

  // Go backwards 3 times (past 2 time penalty and one rack end points)
  // to re-commit and remove the time penalties
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(720));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(609));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  // Overtime penalties can only be added at the very end of the game
  assert_config_exec_status(config, "ov a -10",
                            ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY);
  game = config_get_game(config);

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(609));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(595));
  assert(game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_STANDARD);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(731));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(609));
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));

  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  game = config_get_game(config);

  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);
  assert_config_exec_status(config, "shinfer",
                            ERROR_STATUS_NO_INFERENCE_TO_SHOW);
  assert_config_exec_status(config, "shendgame",
                            ERROR_STATUS_NO_ENDGAME_TO_SHOW);
  assert_config_exec_status(config, "shpeg", ERROR_STATUS_NO_PEG_TO_SHOW);
  // The -pegoutcomes boolean setting (drives the peg/shpeg outcomes column)
  // parses and loads in both states.
  assert_config_exec_status(config, "set -pegoutcomes true",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -pegoutcomes false",
                            ERROR_STATUS_SUCCESS);
  // Passing a rack to the top commit should commit the best static move
  assert_config_exec_status(config, "t BARCHAN", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(86));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));
  // We're now at the live frontier, past the turn that was just
  // committed: nothing's been generated for the new on-turn player yet,
  // and there's no future turn recorded to fall back to, so shmoves
  // correctly shows nothing rather than that committed turn's own
  // (now stale, wrong-rack) analysis.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);

  // if a rack is present but there are no moves, moves should be automatically
  // generated to find the top play
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  // Back at the position the BARCHAN turn above was decided from: its
  // auto-generated move_list (used to pick that top play) is shown again.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BARCHAN", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(86));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));
  // Same as above: we're past the just-committed turn again, with
  // nothing generated for the new position, so nothing to show.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);

  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  // Shows the (re-auto-generated) move_list from the "t" just above,
  // saved on this same position.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BARCHAN -numplays 7",
                            ERROR_STATUS_SUCCESS);
  // Setting a fresh rack to explore this same position again clears the
  // live move list, but doesn't touch the saved historical one, so it's
  // still shown until something new is actually generated.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t BARCHAN", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(86));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));

  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BARCHAN", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  // Allow the sim to hit the stopping threshold
  assert_config_exec_status(config, "sim -seed 1 -iterations 100 -threads 10",
                            ERROR_STATUS_SUCCESS);
  const Equity best_simmed_score =
      move_get_score(sim_results_get_best_move(config_get_sim_results(config)));
  assert_config_exec_status(config, "t", ERROR_STATUS_SUCCESS);
  // No rack was given to the top commit command, so it should commit the best
  // simmed play, which is not the static best, 8H BARCHAN for 86.
  const Equity p0_score = player_get_score(game_get_player(game, 0));
  assert(p0_score == best_simmed_score);
  assert(p0_score != int_to_equity(86));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));

  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BARCHAN", ERROR_STATUS_SUCCESS);
  // Generate and sim. Single rollouts, so that 8D BARCHAN sims best on this
  // seed: the plays below build on it.
  assert_config_exec_status(config, "gsim -seed 1 -sbagcycle false",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shm 1 -shplies 1", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shm 2 -shplies 25", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shm 5 -shplies 3", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shm 8d", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shm BAR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shm 8e BAR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shm -", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shm - AB", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t", ERROR_STATUS_SUCCESS);
  // No rack was given to the top commit command, so it should commit the best
  // simmed play 8D BARCHAN should sim best
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(84));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));

  // The generated plays from the previous turn should be cleared.
  assert_config_exec_status(config, "t", ERROR_STATUS_COMMIT_EMPTY_RACK);
  assert_config_exec_status(config, "com 1",
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config, "com 10",
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);

  assert_config_exec_status(config, "rack VVWUUUI -s2 score",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t", ERROR_STATUS_SUCCESS);
  game = config_get_game(config);
  // This tests that
  // - the previously simmed plays are not used
  // - the top commit command uses the player sort type
  // Since player two is sorting by score, they will play E5 VIV(A)
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(84));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(20));

  // Test that E5 VIV(A) is committed using the commit command
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack VVWUUUI -s2 score",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(84));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(20));

  assert_config_exec_status(config, "rack EIINOOX -iterations 100",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com K4 NIXIE", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(123));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(20));

  assert_config_exec_status(config, "rack CEEUUUW", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);
  assert_config_exec_status(config, "shinfer", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shendgame",
                            ERROR_STATUS_NO_ENDGAME_TO_SHOW);
  assert_config_exec_status(config, "gsim", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shinfer", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shendgame",
                            ERROR_STATUS_NO_ENDGAME_TO_SHOW);

  assert_config_exec_status(config, "load testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(516));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(362));
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);

  // The inference above was for the game before this load.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);
  assert_config_exec_status(config, "shinfer",
                            ERROR_STATUS_NO_INFERENCE_TO_SHOW);
  assert_config_exec_status(config, "shendgame", ERROR_STATUS_SUCCESS);

  // A new game drops the previous game's inference and endgame.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);
  assert_config_exec_status(config, "shinfer",
                            ERROR_STATUS_NO_INFERENCE_TO_SHOW);
  assert_config_exec_status(config, "shendgame",
                            ERROR_STATUS_NO_ENDGAME_TO_SHOW);

  assert_config_exec_status(config, "rack ABCDEFG", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);
  const Game *old_game = config_get_game(config);
  assert_config_exec_status(config, "set -lex FRA20 -ld french",
                            ERROR_STATUS_SUCCESS);
  // Changing the letter distribution should have triggered a game recreation
  assert(old_game != config_get_game(config));
  // Changing the letter distribution to invalidate all of the results
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);
  assert_config_exec_status(config, "shinfer",
                            ERROR_STATUS_NO_INFERENCE_TO_SHOW);
  assert_config_exec_status(config, "shendgame",
                            ERROR_STATUS_NO_ENDGAME_TO_SHOW);

  assert_config_exec_status(config, "set -lex CSW21", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(
      config, "load testdata/gcgs/success_five_point_challenge.gcg",
      ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim", ERROR_STATUS_SIM_GAME_OVER);
  assert_config_exec_status(config, "t", ERROR_STATUS_COMMIT_GAME_OVER);

  // Test autosave
  assert_config_exec_status(config, "newgame au1.gcg", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t RETINAS", ERROR_STATUS_SUCCESS);
  assert(!cfile_access("au1.gcg", CFILE_ACCESS_EXISTS));
  assert_config_exec_status(config, "e", ERROR_STATUS_SUCCESS);
  assert(cfile_access("au1.gcg", CFILE_ACCESS_EXISTS));
  char *au1_contents_1 = get_string_from_file_or_die("au1.gcg");
  assert_config_exec_status(config, "t CAZIQUE", ERROR_STATUS_SUCCESS);
  char *au1_contents_2 = get_string_from_file_or_die("au1.gcg");
  assert_strings_equal(au1_contents_1, au1_contents_2);
  assert_config_exec_status(config, "e", ERROR_STATUS_SUCCESS);
  char *au1_contents_3 = get_string_from_file_or_die("au1.gcg");
  assert_strings_ne(au1_contents_1, au1_contents_3);
  remove_or_die("au1.gcg");
  free(au1_contents_1);
  free(au1_contents_2);
  free(au1_contents_3);

  assert_config_exec_status(config, "set -autosave true", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame au2.gcg", ERROR_STATUS_SUCCESS);
  assert(cfile_access("au2.gcg", CFILE_ACCESS_EXISTS));
  char *au2_contents_1 = get_string_from_file_or_die("au2.gcg");
  assert_config_exec_status(config, "t CAZIQUE", ERROR_STATUS_SUCCESS);
  char *au2_contents_2 = get_string_from_file_or_die("au2.gcg");
  assert_strings_ne(au2_contents_1, au2_contents_2);
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  char *au2_contents_3 = get_string_from_file_or_die("au2.gcg");
  assert_strings_ne(au2_contents_2, au2_contents_3);
  remove_or_die("au2.gcg");
  free(au2_contents_1);
  free(au2_contents_2);
  free(au2_contents_3);

  string_builder_destroy(name_sb);
  config_destroy(config);
}

void test_config_anno_challenge(void) {
  // Commit and challenge
  Config *config = config_create_default_test();
  assert_config_exec_status(config, "newgame -lex CSW24", ERROR_STATUS_SUCCESS);
  const Game *game = config_get_game(config);
  assert_config_exec_status(config, "t OAKMOSS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t ATALAYA", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t NGLEDUG", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(172));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(86));
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(86));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(91));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(177));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(86));
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(91));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(91));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(86));
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(177));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(86));

  assert_config_exec_status(config, "newgame -lex CSW24", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t OULDGYF", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(66));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(71));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(0));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(0));
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(71));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(30));

  assert_config_exec_status(config, "newgame -lex CSW24", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r WECH", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 8G WECH", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r HEW", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 8G HEW", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert(bag_get_letters(game_get_bag(config_get_game(config))) == 96);
  assert(bag_get_letter(game_get_bag(config_get_game(config)),
                        ld_hl_to_ml(config_get_ld(config), "C")) == 1);

  assert_config_exec_status(config, "lo testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 2g TTU", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "EIU");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)),
                            "IOQSTTU");
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 2g TT", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 0)), "EIU");
  assert_rack_equals_string(config_get_ld(config),
                            player_get_rack(game_get_player(game, 1)),
                            "IOQSTTU");

  config_destroy(config);
}

void test_config_anno_endgame_rack(void) {
  Config *config = config_create_default_test();

  assert_config_exec_status(config, "set -lex CSW21", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r GILLIE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 8D GILLIE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r WOF", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 9I WOF", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r VIBED", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 10F VIBED", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r RETINA?", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 11H ARENITe", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r EXDRA", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com N9 EXeDRA", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r AMEIOSS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com E2 AMEIOSIS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r VAMP", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com D1 VAMP", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r RHUS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com O8 RHUS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r DDGGQT?", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex DGGQT", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r ZRCON", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com L10 ZIRCON", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r YED", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 15L NYED", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r ADUNC", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 12D ADUNC", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r QI", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 9C QIS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r FUGUE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 7I FUGUE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r ?AYGONE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 13A wAYGONE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r WOK", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com F4 WOK", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r JEIE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com A11 JEwIE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r TTT", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com B12 TATT", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r TOPHES", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com N2 TOPHES", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r AALORRT", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 14D AALROT", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r AALORRT", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com M13 ARY", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r ABEILNO", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "s", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r BEIINNR", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "s", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r ALOLOTA",
                            ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG);

  config_destroy(config);
}

void test_config_load_incomplete(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  const Game *game;

  load_and_exec_config_or_die(config,
                              "load testdata/gcgs/incomplete_after_pass");
  load_and_exec_config_or_die(config, "goto end");
  game = config_get_game(config);
  assert(equity_to_int(player_get_score(game_get_player(game, 0))) == 360);
  assert(equity_to_int(player_get_score(game_get_player(game, 1))) == 232);
  assert_rack_equals_string(
      game_get_ld(game), player_get_rack(game_get_player(game, 0)), "CDEEFGO");

  load_and_exec_config_or_die(config,
                              "load testdata/gcgs/incomplete_after_exchange");
  load_and_exec_config_or_die(config, "goto end");
  game = config_get_game(config);
  assert(equity_to_int(player_get_score(game_get_player(game, 0))) == 0);
  assert(equity_to_int(player_get_score(game_get_player(game, 1))) == 0);
  assert_rack_equals_string(
      game_get_ld(game), player_get_rack(game_get_player(game, 1)), "AAENRSZ");

  load_and_exec_config_or_die(
      config, "load testdata/gcgs/incomplete_after_five_point_challenge");
  load_and_exec_config_or_die(config, "goto end");
  game = config_get_game(config);
  assert(equity_to_int(player_get_score(game_get_player(game, 0))) == 245);
  assert(equity_to_int(player_get_score(game_get_player(game, 1))) == 398);
  assert_rack_equals_string(
      game_get_ld(game), player_get_rack(game_get_player(game, 0)), "AEIOOST");

  assert(game_history_get_num_events(config_get_game_history(config)) > 0);
  load_and_exec_config_or_die(config, "set -ld english_small");
  assert(game_history_get_num_events(config_get_game_history(config)) == 0);

  config_destroy(config);
}

// The game ends on six passes with an empty bag. The tiles each player has to
// draw back for the end rack penalties are sitting on the other player's rack,
// so both racks must be returned to the bag before either player draws.
void test_config_six_pass_empty_bag(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");

  load_and_exec_config_or_die(config, "load testdata/gcgs/success_standard");
  // Rewind to the position just before the final outplay, where the bag is
  // empty, HastyBot holds I and RightBehindYou holds OST.
  load_and_exec_config_or_die(config, "goto 26");
  const Game *game = config_get_game(config);
  assert(bag_get_letters(game_get_bag(game)) == 0);
  assert_rack_equals_string(game_get_ld(game),
                            player_get_rack(game_get_player(game, 0)), "I");
  assert_rack_equals_string(game_get_ld(game),
                            player_get_rack(game_get_player(game, 1)), "OST");
  assert(equity_to_int(player_get_score(game_get_player(game, 0))) == 516);
  assert(equity_to_int(player_get_score(game_get_player(game, 1))) == 362);

  for (int pass_index = 0; pass_index < 6; pass_index++) {
    assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  }

  game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  // Both players keep the rack they passed with and are penalized for it.
  assert_rack_equals_string(game_get_ld(game),
                            player_get_rack(game_get_player(game, 0)), "I");
  assert_rack_equals_string(game_get_ld(game),
                            player_get_rack(game_get_player(game, 1)), "OST");
  assert(equity_to_int(player_get_score(game_get_player(game, 0))) == 515);
  assert(equity_to_int(player_get_score(game_get_player(game, 1))) == 359);
  // Six passes plus the two end rack penalty events.
  assert(game_history_get_num_events(config_get_game_history(config)) == 34);

  config_destroy(config);
}

// The game ends on six passes with fewer than RACK_SIZE tiles left in the bag,
// so the two racks do not account for every unseen tile.
void test_config_six_pass_partial_bag(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");

  load_and_exec_config_or_die(config, "load testdata/gcgs/success_standard");
  // Rewind to a position with 5 tiles left in the bag.
  load_and_exec_config_or_die(config, "goto 22");
  // RightBehindYou is on turn holding ILOOPQR. The other twelve unseen tiles
  // are still in the bag object, seven of which are HastyBot's unknown rack,
  // leaving five tiles that neither player will hold.
  const Game *game = config_get_game(config);
  assert(bag_get_letters(game_get_bag(game)) == 12);

  for (int pass_index = 0; pass_index < 6; pass_index++) {
    if (pass_index % 2 == 0) {
      assert_config_exec_status(config, "rack ILOOPQR", ERROR_STATUS_SUCCESS);
    } else {
      assert_config_exec_status(config, "rack EEIIPRU", ERROR_STATUS_SUCCESS);
    }
    assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);
  }

  game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(equity_to_int(player_get_score(game_get_player(game, 0))) == 472);
  assert(equity_to_int(player_get_score(game_get_player(game, 1))) == 271);

  config_destroy(config);
}

void test_config_export(void) {
  Config *config = config_create_default_test();
  assert_config_exec_status(config, "ex",
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);
  assert_config_exec_status(config, "ex " TEST_GCG_FILENAME,
                            ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING);

  assert_config_exec_status(config, "set -lex CSW21", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "ex", ERROR_STATUS_EXPORT_NO_GAME_EVENTS);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "ex", ERROR_STATUS_EXPORT_NO_GAME_EVENTS);
  assert_config_exec_status(config, "p1 Alice A", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p2 Bob B", ERROR_STATUS_SUCCESS);
  // A GCG can't hold two players with the same name or nickname.
  assert_config_exec_status(config, "p2 Alice A",
                            ERROR_STATUS_DUPLICATE_PLAYER_NAMES);
  assert_config_exec_status(config, "p1 Bob_B",
                            ERROR_STATUS_DUPLICATE_PLAYER_NAMES);
  assert_strings_equal(
      game_history_player_get_name(config_get_game_history(config), 0),
      "Alice A");
  assert_strings_equal(
      game_history_player_get_name(config_get_game_history(config), 1),
      "Bob B");
  assert_config_exec_status(config, "ex", ERROR_STATUS_EXPORT_NO_GAME_EVENTS);

  assert_config_exec_status(config, "rack ABCDEFG", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(28));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(0));

  assert_config_exec_status(config, "ex " TEST_GCG_FILENAME,
                            ERROR_STATUS_SUCCESS);

  assert(cfile_access(
      game_history_get_gcg_filename(config_get_game_history(config)),
      CFILE_ACCESS_EXISTS));

  assert_config_exec_status(config, "rack HIJKLMN", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(28));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(32));

  // This should export with the same "a.gcg" name using the export hotkey
  assert_config_exec_status(config, "e", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(0));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(0));

  assert_config_exec_status(config, "load " TEST_GCG_FILENAME,
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(28));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(32));

  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack OPQRSTU", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(52));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(0));

  // This should use a default name
  assert_config_exec_status(config, "ex", ERROR_STATUS_SUCCESS);

  char *default_name_1 = string_duplicate(
      game_history_get_gcg_filename(config_get_game_history(config)));
  assert(cfile_access(default_name_1, CFILE_ACCESS_EXISTS));

  // Names has not updated, so the "first try" default name will clash with the
  // existing file and it will have to be incremented.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack ATALAYA", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(78));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(0));

  // This should use a default name
  assert_config_exec_status(config, "ex", ERROR_STATUS_SUCCESS);

  char *default_name_2 = string_duplicate(
      game_history_get_gcg_filename(config_get_game_history(config)));
  assert(cfile_access(default_name_2, CFILE_ACCESS_EXISTS));

  // Names has not updated, so the "first try" and "second try" default names
  // will clash with the existing files and it will have to be incremented.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BEZIQUE", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(124));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(0));

  // This should use a default name
  assert_config_exec_status(config, "ex", ERROR_STATUS_SUCCESS);

  char *default_name_3 = string_duplicate(
      game_history_get_gcg_filename(config_get_game_history(config)));
  assert(cfile_access(default_name_3, CFILE_ACCESS_EXISTS));

  StringBuilder *sb_load_cmd = string_builder_create();

  string_builder_add_formatted_string(sb_load_cmd, "load %s", default_name_1);
  assert_config_exec_status(config, string_builder_peek(sb_load_cmd),
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(52));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(0));
  string_builder_clear(sb_load_cmd);

  string_builder_add_formatted_string(sb_load_cmd, "load %s", default_name_2);
  assert_config_exec_status(config, string_builder_peek(sb_load_cmd),
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(78));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(0));
  string_builder_clear(sb_load_cmd);

  string_builder_add_formatted_string(sb_load_cmd, "load %s", default_name_3);
  assert_config_exec_status(config, string_builder_peek(sb_load_cmd),
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert(player_get_score(game_get_player(config_get_game(config), 0)) ==
         int_to_equity(124));
  assert(player_get_score(game_get_player(config_get_game(config), 1)) ==
         int_to_equity(0));
  string_builder_clear(sb_load_cmd);

  remove_or_die(TEST_GCG_FILENAME);
  remove_or_die(default_name_3);
  remove_or_die(default_name_2);
  remove_or_die(default_name_1);

  string_builder_destroy(sb_load_cmd);
  free(default_name_3);
  free(default_name_2);
  free(default_name_1);
  config_destroy(config);
}

void test_config_challenge_rack(void) {
  Config *config = config_create_default_test();
  // This triggered a segfault in prod at one point
  assert_config_exec_status(config,
                            "load testdata/gcgs/malformed_challenge_rack.gcg",
                            ERROR_STATUS_GCG_PARSE_RACK_MALFORMED);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "chal", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t ABC", ERROR_STATUS_SUCCESS);
  config_destroy(config);
}

static void assert_note_with_move_ref(Config *config, int move_idx) {
  const MoveList *ml = config_get_move_list(config);
  const Move *move = move_list_get_move(ml, move_idx - 1);
  const Game *game = config_get_game(config);

  StringBuilder *expected_sb = string_builder_create();
  string_builder_add_move(expected_sb, game_get_board(game), move,
                          config_get_ld(config), false);

  StringBuilder *cmd_sb = string_builder_create();
  string_builder_add_formatted_string(cmd_sb, "note $%d", move_idx);
  assert_config_exec_status(config, string_builder_peek(cmd_sb),
                            ERROR_STATUS_SUCCESS);

  const GameHistory *gh = config_get_game_history(config);
  assert_strings_equal(game_history_get_note_for_most_recent_event(gh),
                       string_builder_peek(expected_sb));

  string_builder_destroy(expected_sb);
  string_builder_destroy(cmd_sb);
}

void test_config_note_move_interpolation(void) {
  // Adding a note after navigating back to the start should not crash.
  Config *config = config_create_or_die("set -lex CSW21");
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com h8 RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "note test",
                            ERROR_STATUS_NOTE_NO_GAME_EVENTS);
  config_destroy(config);

  // No moves: game has events but no moves have been generated.
  config = config_create_or_die("set -lex CSW21");
  assert_config_exec_status(config, "load testdata/gcgs/success.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "note $1",
                            ERROR_STATUS_NOTE_NO_GAME_EVENTS);
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "n", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "note $1",
                            ERROR_STATUS_NOTE_NO_MOVES_TO_INTERPOLATE);
  config_destroy(config);

  // Set up a game with generated moves for the remaining tests.
  // Use numplays 150 with RETINAS after one play to guarantee >= 100 moves.
  config = config_create_or_die("set -lex CSW21 -numplays 150");
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p1 a", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p2 b", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "r RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);

  // Move index out of range.
  const MoveList *ml = config_get_move_list(config);
  const int count = move_list_get_count(ml);
  StringBuilder *cmd_sb = string_builder_create();
  string_builder_add_formatted_string(cmd_sb, "note $%d", count + 1);
  assert_config_exec_status(config, string_builder_peek(cmd_sb),
                            ERROR_STATUS_NOTE_MOVE_INDEX_OUT_OF_RANGE);
  string_builder_destroy(cmd_sb);

  // 1-digit index.
  assert_note_with_move_ref(config, 1);

  // 2-digit index.
  assert_note_with_move_ref(config, 10);

  // 3-digit index.
  assert(count >= 100);
  assert_note_with_move_ref(config, 100);

  // Multiple move references in a single note.
  const Game *game = config_get_game(config);
  StringBuilder *expected_sb = string_builder_create();
  string_builder_add_string(expected_sb, "should have played ");
  string_builder_add_move(expected_sb, game_get_board(game),
                          move_list_get_move(ml, 0), config_get_ld(config),
                          false);
  string_builder_add_string(expected_sb, " instead of ");
  string_builder_add_move(expected_sb, game_get_board(game),
                          move_list_get_move(ml, 2), config_get_ld(config),
                          false);
  assert_config_exec_status(config, "note should have played $1 instead of $3",
                            ERROR_STATUS_SUCCESS);
  const GameHistory *gh = config_get_game_history(config);
  assert_strings_equal(game_history_get_note_for_most_recent_event(gh),
                       string_builder_peek(expected_sb));
  string_builder_destroy(expected_sb);

  config_destroy(config);

  // After an endgame, with nothing generated or simulated, $N names the first
  // play of the endgame's N-th line.
  config = config_create_or_die("set -s1 score -s2 score -threads 2 -etopk 3");
  assert_config_exec_status(config, "load testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);
  const EndgameResults *endgame_results = config_get_endgame_results(config);
  const int num_pvs = endgame_results_get_num_pvs(endgame_results);
  assert(num_pvs >= 2);
  expected_sb = string_builder_create();
  string_builder_add_string(expected_sb, "best was ");
  for (int pv_idx = 0; pv_idx < 2; pv_idx++) {
    if (pv_idx > 0) {
      string_builder_add_string(expected_sb, ", then ");
    }
    Move move;
    small_move_to_move(
        &move,
        &endgame_results_get_multi_pvline(endgame_results, pv_idx)->moves[0],
        game_get_board(config_get_game(config)));
    string_builder_add_move(expected_sb,
                            game_get_board(config_get_game(config)), &move,
                            config_get_ld(config), false);
  }
  assert_config_exec_status(config, "note best was $1, then $2",
                            ERROR_STATUS_SUCCESS);
  gh = config_get_game_history(config);
  assert_strings_equal(game_history_get_note_for_most_recent_event(gh),
                       string_builder_peek(expected_sb));
  string_builder_destroy(expected_sb);
  cmd_sb = string_builder_create();
  string_builder_add_formatted_string(cmd_sb, "note $%d", num_pvs + 1);
  assert_config_exec_status(config, string_builder_peek(cmd_sb),
                            ERROR_STATUS_NOTE_MOVE_INDEX_OUT_OF_RANGE);
  string_builder_destroy(cmd_sb);
  config_destroy(config);
}

void test_config_fg_required(void) {
  Config *config = config_create_default_test();
  assert_config_exec_status(config, "set -lex CSW21", ERROR_STATUS_SUCCESS);

  // fgrequired defaults to false in test config, so newgame without a
  // filename should succeed.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);

  // Enable fgrequired; newgame without a filename should now fail.
  assert_config_exec_status(config, "set -fgrequired true",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame",
                            ERROR_STATUS_CONFIG_LOAD_MISSING_ARG);
  config_destroy(config);
}

// The saved settings of `config`, for checking what a settings file loaded.
static char *saved_settings_string(const Config *config) {
  StringBuilder *sb = string_builder_create();
  config_add_saved_settings_to_string_builder(config, sb);
  return string_builder_dump_and_destroy(sb, NULL);
}

// The expected warnings of a settings file that loads without any.
static const char *const no_settings_warnings[] = {""};

// Loads `settings_string` as a settings file into `config` and checks that
// the warnings, in order, start with `expected_warning_prefixes`.
static void assert_load_settings(Config *config, const char *settings_string,
                                 const char *const *expected_warning_prefixes,
                                 int num_expected_warnings) {
  StringList *warnings = string_list_create();
  config_load_settings(config, settings_string, warnings);
  const int num_warnings = string_list_get_count(warnings);
  if (num_warnings != num_expected_warnings) {
    printf("expected %d settings warnings, got %d:\n", num_expected_warnings,
           num_warnings);
    for (int warning_idx = 0; warning_idx < num_warnings; warning_idx++) {
      printf("%s\n", string_list_get_string(warnings, warning_idx));
    }
    assert(0);
  }
  for (int warning_idx = 0; warning_idx < num_warnings; warning_idx++) {
    const char *warning = string_list_get_string(warnings, warning_idx);
    if (!has_prefix(expected_warning_prefixes[warning_idx], warning)) {
      printf("settings warning '%s' does not start with '%s'\n", warning,
             expected_warning_prefixes[warning_idx]);
      assert(0);
    }
  }
  string_list_destroy(warnings);
}

// A settings file loads each setting on its own: what it does not keep, or
// does not know, or cannot load, is left out and the rest still loads.
void test_config_load_settings(void) {
  Config *config = config_create_default_test();

  // An old file (no -fileversion), which recorded every setting, loads only
  // the settings a file keeps now, without those whose defaults changed
  // (-pegoutwidth, in version 2). A negative value goes with its setting.
  assert_load_settings(
      config,
      "setoptions -lex CSW21 -w1 true -tlim 60 -pegoutwidth 100 "
      "-pc1 -1.000000000000000 -hr false -threads 4 -bb 40",
      no_settings_warnings, 0);
  char *saved = saved_settings_string(config);
  assert(has_substring(saved, " -l1 CSW21"));
  assert(has_substring(saved, " -bb 40"));
  assert(has_substring(saved, " -hr false"));
  assert(has_substring(saved, " -pegoutwidth 200"));
  free(saved);
  assert(config_get_num_threads(config) == 1);

  // A version 2 file keeps -pegoutwidth, and a current one drops only the
  // settings a file does not keep, such as plies and endgame plies.
  assert_load_settings(config,
                       "setoptions -fileversion 2 -pegoutwidth 100 -scensus "
                       "false\nsetoptions -fileversion 3 -plies 3 -eplies 4 "
                       "-cb 9",
                       no_settings_warnings, 0);
  saved = saved_settings_string(config);
  assert(has_substring(saved, " -pegoutwidth 100"));
  assert(has_substring(saved, " -cb 9"));
  free(saved);
  assert(config_get_plies(config) != 3);
  assert(config_get_endgame_plies(config) != 4);

  // An unknown setting is dropped with its values, a value that fails to
  // load loses only its own setting, and a line that is not a set command
  // is not run.
  const char *const unknown_warnings[] = {
      "ignored unknown setting -oldsetting 3 4", "ignored -bb 2h3: (error",
      "ignored '7'",
      "ignored a line that is not a set command: autoplay games 5"};
  assert_load_settings(
      config,
      "setoptions -oldsetting 3 4 -bb 2h3 -cb 5 "
      "-maxnumdplays 20\nsetoptions 7 -bb 45\nautoplay games 5",
      unknown_warnings, 4);
  saved = saved_settings_string(config);
  assert(has_substring(saved, " -bb 45"));
  assert(has_substring(saved, " -cb 5"));
  assert(has_substring(saved, " -maxnumdplays 20"));
  free(saved);

  // A settings file that still has the retired word info table's options
  // loads: each is an unknown setting, and the settings beside it apply.
  const char *const retired_table_warnings[] = {
      "ignored unknown setting -wit auto", "ignored unknown setting -wit1 true",
      "ignored unknown setting -wit2 false"};
  assert_load_settings(
      config,
      "setoptions -fileversion 3 -wit auto -wit1 true -bb 46 -wit2 false",
      retired_table_warnings, 3);
  saved = saved_settings_string(config);
  assert(has_substring(saved, " -bb 46"));
  assert(!has_substring(saved, "-wit"));
  free(saved);

  // So does one with the retired rack info table's options, which settings
  // files from before its removal hold.
  const char *const retired_rit_warnings[] = {
      "ignored unknown setting -rit auto", "ignored unknown setting -rit1 true",
      "ignored unknown setting -rit2 false",
      "ignored unknown setting -ritmmap false"};
  assert_load_settings(config,
                       "setoptions -fileversion 3 -rit auto -rit1 true -bb 47 "
                       "-rit2 false -ritmmap false",
                       retired_rit_warnings, 4);
  saved = saved_settings_string(config);
  assert(has_substring(saved, " -bb 47"));
  assert(!has_substring(saved, "-rit"));
  free(saved);

  // The lexicon settings load together, after a trial: a missing lexicon
  // leaves the lexicon, leaves and distribution as they were.
  const char *const lexicon_warnings[] = {"ignored -ld english -l1 NOSUCHLEX"};
  assert_load_settings(
      config, "setoptions -ld english -l1 NOSUCHLEX -k1 CSW21 -hr true",
      lexicon_warnings, 1);
  saved = saved_settings_string(config);
  assert(has_substring(saved, " -l1 CSW21"));
  assert(has_substring(saved, " -k1 CSW21"));
  assert(has_substring(saved, " -hr true"));
  free(saved);

  // A win percentage table that fails to load is not left named.
  const char *const win_pct_warnings[] = {"ignored -winpct NOSUCHTABLE"};
  assert_load_settings(config, "setoptions -winpct NOSUCHTABLE",
                       win_pct_warnings, 1);
  saved = saved_settings_string(config);
  assert(!has_substring(saved, " -winpct "));
  free(saved);

  // Saved settings record the current version, and load without warnings.
  saved = saved_settings_string(config);
  assert(has_substring(saved, " -fileversion 3"));
  assert_load_settings(config, saved, no_settings_warnings, 0);
  free(saved);
  assert_config_exec_status(config, "set -fileversion 3", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -fileversion 4",
                            ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS);
  config_destroy(config);
}

// Saved settings keep what holds for a whole game -- the lexica, the letter
// distribution, the rules and the display -- and leave out what a command
// tunes, such as plies and endgame plies, while the full settings keep both.
static void test_config_saved_settings(void) {
  Config *config = config_create_default_test();
  assert_config_exec_status(
      config,
      "set -lex CSW21 -ld english -bb 40 -hr false -maxnumdplays 20 "
      "-boardcolor none -plies 3 -eplies 4 -numplays 30 -threads 2 -it 500",
      ERROR_STATUS_SUCCESS);
  StringBuilder *saved = string_builder_create();
  config_add_saved_settings_to_string_builder(config, saved);
  const char *saved_str = string_builder_peek(saved);
  const char *kept[] = {" -l1 CSW21",        " -l2 CSW21",       " -k1 CSW21",
                        " -ld english",      " -bb 40",          " -hr false",
                        " -maxnumdplays 20", " -boardcolor none"};
  for (size_t kept_idx = 0; kept_idx < sizeof(kept) / sizeof(kept[0]);
       kept_idx++) {
    assert(strstr(saved_str, kept[kept_idx]) != NULL);
  }
  const char *dropped[] = {" -plies ",   " -eplies ",      " -numplays ",
                           " -threads ", " -it ",          " -w1 ",
                           " -seed ",    " -savesettings "};
  for (size_t dropped_idx = 0;
       dropped_idx < sizeof(dropped) / sizeof(dropped[0]); dropped_idx++) {
    assert(strstr(saved_str, dropped[dropped_idx]) == NULL);
  }
  StringBuilder *all = string_builder_create();
  config_add_settings_to_string_builder(config, all);
  assert(strstr(string_builder_peek(all), " -plies 3") != NULL);
  assert(strstr(string_builder_peek(all), " -eplies 4") != NULL);
  string_builder_destroy(all);

  // A fresh config loaded from the saved settings has the saved settings and
  // the defaults of the rest.
  Config *reloaded = config_create_default_test();
  assert_config_exec_status(reloaded, saved_str, ERROR_STATUS_SUCCESS);
  StringBuilder *reloaded_saved = string_builder_create();
  config_add_saved_settings_to_string_builder(reloaded, reloaded_saved);
  assert_strings_equal(string_builder_peek(reloaded_saved), saved_str);
  string_builder_destroy(reloaded_saved);
  Config *defaults = config_create_default_test();
  assert(config_get_plies(config) == 3);
  assert(config_get_endgame_plies(config) == 4);
  assert(config_get_plies(reloaded) == config_get_plies(defaults));
  assert(config_get_endgame_plies(reloaded) ==
         config_get_endgame_plies(defaults));
  config_destroy(defaults);
  string_builder_destroy(saved);
  config_destroy(reloaded);
  config_destroy(config);
}

// -wmp takes auto beside true and false, and a settings file records auto as
// auto rather than what this machine's load decided.
void test_config_table_auto_settings(void) {
  Config *config = config_create_default_test();
  assert_config_exec_status(config, "set -lex CSW21 -wmp auto",
                            ERROR_STATUS_SUCCESS);
  StringBuilder *sb = string_builder_create();
  config_add_settings_to_string_builder(config, sb);
  assert(strstr(string_builder_peek(sb), " -w1 auto") != NULL);
  assert(strstr(string_builder_peek(sb), " -w2 auto") != NULL);
  assert(strstr(string_builder_peek(sb), " -rit") == NULL);
  string_builder_destroy(sb);
  assert_config_exec_status(config, "set -w2 true", ERROR_STATUS_SUCCESS);
  sb = string_builder_create();
  config_add_settings_to_string_builder(config, sb);
  assert(strstr(string_builder_peek(sb), " -w1 auto") != NULL);
  assert(strstr(string_builder_peek(sb), " -w2 true") != NULL);
  string_builder_destroy(sb);
  assert_config_exec_status(config, "set -wmp maybe",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG);
  config_destroy(config);
}

// Copies a file byte for byte.
static void copy_test_file(const char *from, const char *to) {
  FILE *in = cfile_open(from, "rbe", false);
  assert(in);
  FILE *out = cfile_open(to, "wbe", false);
  assert(out);
  int byte = 0;
  while ((byte = fgetc(in)) != EOF) {
    (void)fputc(byte, out);
  }
  (void)fclose(in);
  (void)fclose(out);
}

// Runs `command` on `config`, writing what it prints to `output` (`size`
// bytes, terminated).
static void exec_capturing_output(Config *config, const char *command,
                                  char *output, size_t size) {
  FILE *captured = tmpfile();
  assert(captured);
  io_set_stream_out(captured);
  load_and_exec_config_or_die(config, command);
  io_reset_stream_out();
  const int seek_result = fseek(captured, 0, SEEK_SET);
  assert(seek_result == 0);
  const size_t length = fread(output, 1, size - 1, captured);
  output[length] = '\0';
  (void)fclose(captured);
}

// Where the belief networks do not fit the game, -ibelief true says so and auto
// does not.
void test_config_belief_auto(void) {
  Config *config = config_create_default_test();
  char output[4096];
  exec_capturing_output(config, "set -lex CSW21 -var wordsmog -ibelief auto",
                        output, sizeof(output));
  assert(!strstr(output, "ibelief"));
  exec_capturing_output(config, "set -ibelief true", output, sizeof(output));
  assert(strstr(output, "ibelief: no belief inference for CSW21"));
  exec_capturing_output(config, "set -ibelief auto", output, sizeof(output));
  assert(!strstr(output, "ibelief"));
  StringBuilder *settings = string_builder_create();
  config_add_settings_to_string_builder(config, settings);
  assert(has_substring(string_builder_peek(settings), " -ibelief auto"));
  string_builder_destroy(settings);
  config_destroy(config);
}

// Keeps the first `bytes` of a file: a table a build or a disk cut short.
static void truncate_test_file(const char *path, size_t bytes) {
  FILE *stream = cfile_open(path, "rbe", false);
  assert(stream);
  uint8_t *contents = malloc_or_die(bytes);
  const size_t read_bytes = fread(contents, 1, bytes, stream);
  assert(read_bytes == bytes);
  (void)fclose(stream);
  stream = cfile_open(path, "wbe", false);
  assert(stream);
  const size_t written = fwrite(contents, 1, bytes, stream);
  assert(written == bytes);
  (void)fclose(stream);
  free(contents);
}

// From a table built on first use to the disk cap deleting another, and on to
// tables that turn out damaged: auto gets through it all without an error, and
// says each thing once.
static void test_config_auto_tables_from_build_to_eviction(void) {
  char *dir = test_platform_make_temporary_directory("magpie_eviction");
  char *lexica = get_formatted_string("%s/lexica", dir);
  assert(cfile_mkdir(lexica) == 0);
  const char *lexicon = "CSW21_abeviction";
  char *kwg = get_formatted_string("%s/%s.kwg", lexica, lexicon);
  char *klv = get_formatted_string("%s/%s.klv2", lexica, lexicon);
  copy_test_file("testdata/lexica/CSW21_ab.kwg", kwg);
  copy_test_file("testdata/lexica/CSW21_ab.klv2", klv);
  // A table an earlier run built, which this one does not use.
  char *old_table =
      get_formatted_string("%s/CSW21_old" WORDMAP_EXTENSION, lexica);
  copy_test_file("testdata/lexica/CSW21_ab.klv2", old_table);
  char *manifest_path =
      get_formatted_string("%s/" AUTO_TABLE_MANIFEST_FILENAME, dir);
  contribute_tables_record_built(manifest_path, "wmp", "CSW21_old", old_table);
  char *data_paths = get_formatted_string("%s:%s", dir, DEFAULT_TEST_DATA_PATH);
  const ConfigArgs args = {.data_paths = data_paths,
                           .settings_filename = DEFAULT_TEST_SETTINGS_FILENAME,
                           .use_wmp = true,
                           .auto_tables = true,
                           .build_missing_wordmaps = true,
                           .auto_table_cap_bytes = 1};
  ErrorStack *error_stack = error_stack_create();
  Config *config = config_create(&args, error_stack);
  assert(error_stack_is_empty(error_stack));
  char *command = get_formatted_string(
      "set -threads 1 -savesettings false -lex %s -ld english_ab", lexicon);
  char output[8192];
  exec_capturing_output(config, command, output, sizeof(output));
  if (strstr(output, "skipped")) {
    printf("config: skipped the eviction test: %s", output);
  } else {
    // Over the cap: the unused table goes, and those in use stay.
    assert(strstr(output, "to keep them within their disk cap"));
    assert(!cfile_access(old_table, CFILE_ACCESS_EXISTS));
    char *wmp =
        get_formatted_string("%s/%s" WORDMAP_EXTENSION, lexica, lexicon);
    assert(cfile_access(wmp, CFILE_ACCESS_EXISTS));

    // A wordmap cut short is left out: said once, with no error, and not
    // tried on the next command.
    config_destroy(config);
    truncate_test_file(wmp, 100);
    config = config_create(&args, error_stack);
    assert(error_stack_is_empty(error_stack));
    exec_capturing_output(config, command, output, sizeof(output));
    assert(strstr(output, "playing without the wordmap"));
    assert(strstr(output, "incomplete"));
    exec_capturing_output(config, "set -threads 1", output, sizeof(output));
    assert(!strstr(output, "building"));
    assert(!strstr(output, "without"));
    free(wmp);
  }
  error_stack_destroy(error_stack);
  config_destroy(config);
  free(command);
  free(data_paths);
  free(manifest_path);
  free(old_table);
  free(klv);
  free(kwg);
  free(lexica);
  test_platform_remove_directory_tree(dir);
  free(dir);
}

// What auto leaves out for want of room it leaves out for both players, though
// players sharing a lexicon are reported as one.
static void test_config_auto_tables_bind_both_players(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp auto -ttfraction 0.99");
  const PlayersData *players_data = config_get_players_data(config);
  const bool first =
      players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL;
  const bool second =
      players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 1) != NULL;
  assert(first == second);
  config_destroy(config);
}

// Where missing tables are built (data from `data fetch`), a lexicon's first
// use builds its wordmap, with a line naming it and the disk and memory it
// takes, and loads it; the next use builds nothing.
static void test_config_builds_missing_tables_on_first_use(void) {
  char *dir = test_platform_make_temporary_directory("magpie_first_use");
  char *lexica = get_formatted_string("%s/lexica", dir);
  assert(cfile_mkdir(lexica) == 0);
  // A lexicon name no other data directory has tables for.
  const char *lexicon = "CSW21_abfirstuse";
  char *kwg = get_formatted_string("%s/%s.kwg", lexica, lexicon);
  char *klv = get_formatted_string("%s/%s.klv2", lexica, lexicon);
  copy_test_file("testdata/lexica/CSW21_ab.kwg", kwg);
  copy_test_file("testdata/lexica/CSW21_ab.klv2", klv);
  char *data_paths = get_formatted_string("%s:%s", dir, DEFAULT_TEST_DATA_PATH);
  const ConfigArgs args = {.data_paths = data_paths,
                           .settings_filename = DEFAULT_TEST_SETTINGS_FILENAME,
                           .use_wmp = true,
                           .auto_tables = true,
                           .build_missing_wordmaps = true};
  ErrorStack *error_stack = error_stack_create();
  Config *config = config_create(&args, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  char *command = get_formatted_string(
      "set -threads 1 -savesettings false -lex %s -ld english_ab", lexicon);

  char output[4096];
  exec_capturing_output(config, command, output, sizeof(output));

  const PlayersData *players_data = config_get_players_data(config);
  if (strstr(output, "skipped")) {
    // A machine with less disk than the reserve the tables leave free, the
    // larger of 10 GB and 1% of the disk. Any other skip is a failure.
    int64_t free_bytes = 0;
    int64_t total_bytes = 0;
    assert(cfile_free_bytes(dir, &free_bytes));
    assert(cfile_total_bytes(dir, &total_bytes));
    const int64_t reserve_floor_bytes = 10000000000LL;
    const int64_t reserve_bytes = total_bytes / 100 > reserve_floor_bytes
                                      ? total_bytes / 100
                                      : reserve_floor_bytes;
    assert(free_bytes < reserve_bytes + reserve_floor_bytes);
    printf("config: skipped the first-use build: %s", output);
  } else {
    const char *line = strstr(output, "building the wordmap");
    assert(line);
    assert(strstr(line, " on disk, and up to "));
    assert(strstr(output, "using wordmap"));
    assert(strings_equal(
        players_data_get_data_name(players_data, PLAYERS_DATA_TYPE_WMP, 0),
        lexicon));
    // Loaded again from disk by a new config: nothing is built.
    config_destroy(config);
    error_stack = error_stack_create();
    config = config_create(&args, error_stack);
    assert(error_stack_is_empty(error_stack));
    error_stack_destroy(error_stack);
    exec_capturing_output(config, command, output, sizeof(output));
    assert(!strstr(output, "building"));
    assert(strings_equal(
        players_data_get_data_name(config_get_players_data(config),
                                   PLAYERS_DATA_TYPE_WMP, 0),
        lexicon));

    // What was built is in the program's own manifest, the only tables it
    // ever deletes, and not in contribute's.
    char *manifest_path =
        get_formatted_string("%s/" AUTO_TABLE_MANIFEST_FILENAME, dir);
    ContributeTableManifest *manifest =
        contribute_table_manifest_read(manifest_path);
    assert(manifest->count == 1);
    assert(contribute_table_manifest_touch(manifest, "wmp", lexicon, 1));
    // Eviction can run from any directory, so each path stands on its own.
    for (int entry_idx = 0; entry_idx < manifest->count; entry_idx++) {
      const char *entry_path = manifest->entries[entry_idx].path;
      char *absolute_path = cfile_absolute_path(entry_path);
      assert(strings_equal(absolute_path, entry_path));
      free(absolute_path);
    }
    contribute_table_manifest_destroy(manifest);
    free(manifest_path);
    char *contribute_manifest =
        get_formatted_string("%s/%s", dir, CONTRIBUTE_TABLE_MANIFEST_FILENAME);
    assert(!cfile_access(contribute_manifest, CFILE_ACCESS_EXISTS));
    free(contribute_manifest);

#ifndef MAGPIE_BIG
    // A lexicon with no wordmap support says why it has no wordmap instead
    // of naming a convert command that cannot build one.
    const char *unsupported = "CSW21_ab_superfirstuse";
    char *unsupported_kwg =
        get_formatted_string("%s/%s.kwg", lexica, unsupported);
    char *unsupported_klv =
        get_formatted_string("%s/%s.klv2", lexica, unsupported);
    copy_test_file("testdata/lexica/CSW21_ab.kwg", unsupported_kwg);
    copy_test_file("testdata/lexica/CSW21_ab.klv2", unsupported_klv);
    char *unsupported_command =
        get_formatted_string("set -lex %s -ld english_ab -k1 %s -k2 %s",
                             unsupported, unsupported, unsupported);
    exec_capturing_output(config, unsupported_command, output, sizeof(output));
    assert(strstr(output, "no wordmap (wordmaps do not support this board "
                          "size)"));
    assert(!strstr(output, "dawg2wordmap"));
    free(unsupported_command);
    free(unsupported_klv);
    free(unsupported_kwg);
#endif
  }
  free(command);
  config_destroy(config);
  free(data_paths);
  free(klv);
  free(kwg);
  free(lexica);
  test_platform_remove_directory_tree(dir);
  free(dir);
}

// With the opponent's rack unknown its tiles are counted in the bag, so 13
// tiles in the game's bag is only 6 in the real bag: commit refuses the
// exchange, as move generation does not offer one. 14 allows it (issue #1076).
static void test_config_exchange_unknown_opponent_rack(void) {
  Config *config = config_create_default_test();
  assert_config_exec_status(config, "set -lex CSW21", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config,
                            "cgp " WORMROOT_BOARD " BFQRTTV/ 1000/1000 0",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(
      config, "commit ex BFQ",
      ERROR_STATUS_MOVE_VALIDATION_EXCHANGE_INSUFFICIENT_TILES);
  assert_config_exec_status(config,
                            "cgp " WORMROOT_BOARD " BFQRTT/ 1000/1000 0",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit ex BFQ", ERROR_STATUS_SUCCESS);
  config_destroy(config);
}

void test_config_exchange_blank(void) {
  Config *config = config_create_default_test();
  assert_config_exec_status(config, "set -lex CSW21", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);

  // "com ex ?" when the rack has no blank should return a validation
  // error rather than crashing. BLANK_MACHINE_LETTER == PLAYED_THROUGH_MARKER
  // == 0, so the blank was previously skipped when building tiles_played_rack,
  // causing the rack-subtract check to pass silently and later triggering an
  // assert in rack_take_letter.
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(
      config, "com ex ?",
      ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK);

  // "com ex u" (lowercase) should unblank to uppercase U and exchange the U
  // tile rather than storing a blanked machine letter in the move and causing
  // an out-of-bounds rack access. Only '?' may denote the blank in an exchange.
  assert_config_exec_status(config, "rack QUIOEU?", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex u", ERROR_STATUS_SUCCESS);

  // Exchange both blanks from a rack with 5 non-blank tiles and 2 blanks.
  // impl_set_rack_internal returns the off-turn player's tiles to the bag
  // before drawing, so after "rack ABCDE??" the bag holds 93 tiles with
  // 0 blanks. execute_exchange_move draws new tiles before returning the
  // exchanged tiles to the bag, so both drawn tiles are guaranteed non-blank.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack ABCDE??", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex ??", ERROR_STATUS_SUCCESS);
  const Game *game = config_get_game(config);

  // After game_play_n_events replays the history, the live player rack is
  // empty: set_after_game_event_racks has no future events from which to
  // infer the post-exchange rack for the last event. Verify the exchange
  // is recorded correctly through the game history event instead. The
  // pre-exchange rack stored in the event must have the 5 non-blank tiles
  // plus the 2 blanks that were exchanged, and the validated move must
  // store exactly 2 blank machine letters as the exchanged tiles.
  const GameHistory *game_history = config_get_game_history(config);
  const GameEvent *last_event = game_history_get_event(
      game_history, game_history_get_num_played_events(game_history) - 1);
  const Rack *rack = game_event_get_const_rack(last_event);
  const LetterDistribution *ld = game_get_ld(game);
  assert(rack_get_total_letters(rack) == RACK_SIZE);
  assert(rack_get_letter(rack, BLANK_MACHINE_LETTER) == 2);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "A")) == 1);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "B")) == 1);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "C")) == 1);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "D")) == 1);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "E")) == 1);
  const Move *exchange_move =
      validated_moves_get_move(game_event_get_vms(last_event), 0);
  assert(exchange_move->tiles_played == 2);
  assert(exchange_move->tiles[0] == BLANK_MACHINE_LETTER);
  assert(exchange_move->tiles[1] == BLANK_MACHINE_LETTER);

  // Same test but with 1 blank
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack ABCDE??", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com ex ?", ERROR_STATUS_SUCCESS);
  game = config_get_game(config);

  game_history = config_get_game_history(config);
  last_event = game_history_get_event(
      game_history, game_history_get_num_played_events(game_history) - 1);
  rack = game_event_get_const_rack(last_event);
  ld = game_get_ld(game);
  assert(rack_get_total_letters(rack) == RACK_SIZE);
  assert(rack_get_letter(rack, BLANK_MACHINE_LETTER) == 2);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "A")) == 1);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "B")) == 1);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "C")) == 1);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "D")) == 1);
  assert(rack_get_letter(rack, ld_hl_to_ml(ld, "E")) == 1);
  exchange_move = validated_moves_get_move(game_event_get_vms(last_event), 0);
  assert(exchange_move->tiles_played == 1);
  assert(exchange_move->tiles[0] == BLANK_MACHINE_LETTER);

  config_destroy(config);
}

void test_config_utility_blend(void) {
  ErrorStack *error_stack = error_stack_create();

  // Defaults: (1.0, 0.5, 100.0), fanned out identically to both players.
  {
    Config *config = config_create_default_test();
    assert(within_epsilon(config_get_utility_w_winpct(config), 1.0));
    assert(within_epsilon(config_get_utility_w_spread(config), 0.5));
    assert(within_epsilon(config_get_utility_spread_scale(config), 100.0));
    assert(within_epsilon(config_get_p1_utility_w_winpct(config), 1.0));
    assert(within_epsilon(config_get_p1_utility_w_spread(config), 0.5));
    assert(within_epsilon(config_get_p1_utility_spread_scale(config), 100.0));
    assert(within_epsilon(config_get_p2_utility_w_winpct(config), 1.0));
    assert(within_epsilon(config_get_p2_utility_w_spread(config), 0.5));
    assert(within_epsilon(config_get_p2_utility_spread_scale(config), 100.0));
    config_destroy(config);
  }

  // Global -uwin / -uspread / -uspreadscale fans out to both players.
  {
    Config *config = config_create_default_test();
    load_and_exec_config_or_die(config,
                                "set -uwin 0.7 -uspread 0.3 -uspreadscale 80");
    assert(within_epsilon(config_get_utility_w_winpct(config), 0.7));
    assert(within_epsilon(config_get_utility_w_spread(config), 0.3));
    assert(within_epsilon(config_get_utility_spread_scale(config), 80.0));
    assert(within_epsilon(config_get_p1_utility_w_winpct(config), 0.7));
    assert(within_epsilon(config_get_p1_utility_w_spread(config), 0.3));
    assert(within_epsilon(config_get_p1_utility_spread_scale(config), 80.0));
    assert(within_epsilon(config_get_p2_utility_w_winpct(config), 0.7));
    assert(within_epsilon(config_get_p2_utility_w_spread(config), 0.3));
    assert(within_epsilon(config_get_p2_utility_spread_scale(config), 80.0));
    config_destroy(config);
  }

  // Per-player flags override the global on the matching player only.
  {
    Config *config = config_create_default_test();
    load_and_exec_config_or_die(config,
                                "set -uwin 0.5 -uspread 0.5 -uspreadscale 100 "
                                "-uwin1 1 -uspread1 2 -uspreadscale1 50 "
                                "-uwin2 1 -uspread2 0");
    // Global retains what was set.
    assert(within_epsilon(config_get_utility_w_winpct(config), 0.5));
    assert(within_epsilon(config_get_utility_w_spread(config), 0.5));
    assert(within_epsilon(config_get_utility_spread_scale(config), 100.0));
    // P1 overridden on all three.
    assert(within_epsilon(config_get_p1_utility_w_winpct(config), 1.0));
    assert(within_epsilon(config_get_p1_utility_w_spread(config), 2.0));
    assert(within_epsilon(config_get_p1_utility_spread_scale(config), 50.0));
    // P2 overridden on w_winpct/w_spread, scale inherited from global.
    assert(within_epsilon(config_get_p2_utility_w_winpct(config), 1.0));
    assert(within_epsilon(config_get_p2_utility_w_spread(config), 0.0));
    assert(within_epsilon(config_get_p2_utility_spread_scale(config), 100.0));
    config_destroy(config);
  }

  // Per-player flags alone (no global) override only the matching player;
  // the other player keeps the defaults.
  {
    Config *config = config_create_default_test();
    load_and_exec_config_or_die(config, "set -uwin1 0.4 -uspread1 0.6");
    assert(within_epsilon(config_get_utility_w_winpct(config), 1.0));
    assert(within_epsilon(config_get_utility_w_spread(config), 0.5));
    assert(within_epsilon(config_get_p1_utility_w_winpct(config), 0.4));
    assert(within_epsilon(config_get_p1_utility_w_spread(config), 0.6));
    assert(within_epsilon(config_get_p2_utility_w_winpct(config), 1.0));
    assert(within_epsilon(config_get_p2_utility_w_spread(config), 0.5));
    config_destroy(config);
  }

  // Validation cases: reuse one config across all (test_config_load_error
  // calls error_stack_reset, so subsequent calls aren't affected).
  Config *err_config = config_create_default_test();

  // Both global weights zero is rejected.
  test_config_load_error(err_config, "set -uwin 0 -uspread 0",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);

  // P1 weights summing to zero (via per-player overrides) is rejected
  // even when the global is positive.
  test_config_load_error(err_config, "set -uwin1 0 -uspread1 0",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);

  // P2 weights summing to zero is rejected.
  test_config_load_error(err_config, "set -uwin2 0 -uspread2 0",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);

  // Non-numeric value is rejected.
  test_config_load_error(err_config, "set -uwin abc",
                         ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                         error_stack);

  config_destroy(err_config);
  error_stack_destroy(error_stack);
}

// "shmoves" should still be able to show (and filter/limit into) the
// move_list results of a "gen" command after a commit changes the
// position: they're duplicated onto the GameEvent the commit created
// (see config_save_live_results_to_game_event), and shown as a fallback
// once nothing's live. The saved move_list is a real object, not a
// frozen rendering, so ordinary "shmoves" filter args keep working
// against it, and viewing it doesn't consume/clear it.
void test_config_move_list_saved_to_game_event(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 15 -mode sync");
  assert_config_exec_status(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 ABCDEFG/HIJKLM? "
      "0/0 0",
      ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert(move_list_get_count(config_get_move_list(config)) > 1);

  // Committing changes the position and clears the live move list right
  // away, same as always.
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(move_list_get_count(config_get_move_list(config)) == 0);

  // The move_list that was live just before the commit is now saved on
  // the GameEvent that commit created -- it belongs to the turn that was
  // just decided (and the rack that turn was decided from), not to the
  // new position that's on screen now.
  const GameHistory *game_history = config_get_game_history(config);
  const GameEvent *committed_event = game_history_get_event(
      game_history, game_history_get_num_played_events(game_history) - 1);
  const MoveList *saved_move_list = game_event_get_move_list(committed_event);
  assert(saved_move_list && move_list_get_count(saved_move_list) > 1);
  assert(!game_event_get_sim_results(committed_event));

  // Right after the commit, nothing is live for the new on-turn player
  // (nothing generated yet for their rack), and there's no future event to
  // fall back to either, so shmoves correctly finds nothing to show.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);

  // Navigating back to the position the committed move was actually chosen
  // from finds its saved move_list, as a real object, so ordinary filter
  // args (a max-count filter, here) still work against it...
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves 1", ERROR_STATUS_SUCCESS);

  // ...and viewing it doesn't consume/clear it, so a second (unfiltered)
  // "shmoves" still shows it too.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);

  config_destroy(config);
}

// A move committed by rank ("com 9") must resolve against whatever's
// actually being shown right now, exactly like "shmoves" does: after
// navigating back to a past position with nothing freshly generated, the
// move at that rank should come from the position's own saved move_list
// instead of failing with "no generated moves".
void test_config_commit_by_index_uses_saved_move_list(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 15 -mode sync");
  assert_config_exec_status(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 ABCDEFG/HIJKLM? "
      "0/0 0",
      ERROR_STATUS_SUCCESS);

  // Turn 1: gen (many possible openings for ABCDEFG on an empty board),
  // then commit a pass instead of one of the generated moves. The
  // generated move_list -- not the pass that was actually played -- is
  // what gets saved onto this turn's event.
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  const int num_turn_1_moves =
      move_list_get_count(config_get_move_list(config));
  assert(num_turn_1_moves >= 9);
  // Pick a non-top rank so this can't pass by accident via some other
  // "always commit rank 1" code path.
  const int chosen_rank = 9;
  Move chosen_move;
  move_copy(&chosen_move,
            move_list_get_move(config_get_move_list(config), chosen_rank - 1));
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);

  // Right after committing, nothing is live and we're at the live
  // frontier, so committing by index fails cleanly.
  StringBuilder *commit_cmd_sb = string_builder_create();
  string_builder_add_formatted_string(commit_cmd_sb, "com %d", chosen_rank);
  char *commit_cmd = string_builder_dump_and_destroy(commit_cmd_sb, NULL);
  assert_config_exec_status(config, commit_cmd,
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);

  // Navigate back to the position turn 1 was decided from (the start of
  // the game): nothing is live here either, but its own saved move_list
  // is available (the same one "shmoves" would fall back to).
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(move_list_get_count(config_get_move_list(config)) == 0);

  const Game *game = config_get_game(config);
  const int player_on_turn = game_get_player_on_turn_index(game);
  const Equity score_before =
      player_get_score(game_get_player(game, player_on_turn));

  // Committing by that same rank now commits the move from that saved
  // list rather than failing with "no generated moves".
  assert_config_exec_status(config, commit_cmd, ERROR_STATUS_SUCCESS);
  const Equity score_after =
      player_get_score(game_get_player(game, player_on_turn));
  assert(score_after == score_before + move_get_score(&chosen_move));
  free(commit_cmd);

  config_destroy(config);
}

// The SimResults saved onto a GameEvent is a full deep copy (see
// sim_results_duplicate), not just the move_list: it survives the live
// sim_results being invalidated on commit, supports the usual shmoves
// filter args, and is completely independent of (doesn't alias) the
// live, now-invalid sim_results.
void test_config_sim_results_saved_to_game_event(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 5 -mode sync");
  assert_config_exec_status(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 ABCDEFG/HIJKLM? "
      "0/0 0",
      ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim -iterations 100",
                            ERROR_STATUS_SUCCESS);
  const SimResults *live_sim_results = config_get_sim_results(config);
  assert(sim_results_get_valid_for_current_game_state(live_sim_results));
  const int num_simmed_plays =
      sim_results_get_number_of_plays(live_sim_results);
  assert(num_simmed_plays > 1);

  // Committing changes the position and invalidates the live sim_results
  // right away, same as always; the object itself is untouched (its
  // identity never changes), just marked invalid.
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);
  assert(config_get_sim_results(config) == live_sim_results);
  assert(!sim_results_get_valid_for_current_game_state(live_sim_results));

  // The sim_results that were live and valid just before the commit are
  // now saved (as an independent deep copy, not the same object) on the
  // GameEvent that commit created -- again, the turn that was just
  // decided, not the new position now on screen.
  const GameHistory *game_history = config_get_game_history(config);
  const GameEvent *committed_event = game_history_get_event(
      game_history, game_history_get_num_played_events(game_history) - 1);
  const SimResults *saved_sim_results =
      game_event_get_sim_results(committed_event);
  assert(saved_sim_results && saved_sim_results != live_sim_results);
  assert(sim_results_get_number_of_plays(saved_sim_results) ==
         num_simmed_plays);

  // Right after the commit, nothing is live for the new on-turn player and
  // there's no future event to fall back to, so shmoves finds nothing.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);

  // Navigating back to the position the sim was actually run from finds
  // the saved sim results, a real independent SimResults object, so an
  // ordinary shmoves max-count filter still works against them.
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves 1", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);

  config_destroy(config);
}

// A new game starts with no analysis. Left valid, the previous game's simmed
// plays were committed by index onto the empty board (where the replay
// rejected them as not connected to any tile), replayed by heatmap against
// the new game's empty racks, and saved onto the new game's first turn.
void test_config_new_game_drops_previous_analysis(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 5 -mode sync -useheatmap true -plies 2");
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "t BARCHAN", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack DEGILNO", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim -iterations 100",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "heat 1", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert(!sim_results_get_valid_for_current_game_state(
      config_get_sim_results(config)));
  assert(move_list_get_count(config_get_move_list(config)) == 0);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);
  assert_config_exec_status(config, "heat 1", ERROR_STATUS_NO_HEAT_MAP_TO_SHOW);
  assert_config_exec_status(config, "com 1",
                            ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE);
  assert_config_exec_status(config, "t", ERROR_STATUS_COMMIT_EMPTY_RACK);
  assert_config_exec_status(config, "shinfer",
                            ERROR_STATUS_NO_INFERENCE_TO_SHOW);

  // The new game's first turn keeps only what was analysed for it.
  assert_config_exec_status(config, "t BARCHAN", ERROR_STATUS_SUCCESS);
  const GameEvent *first_event =
      game_history_get_event(config_get_game_history(config), 0);
  assert(!game_event_get_sim_results(first_event));
  assert(!game_event_get_inference_results(first_event));
  assert(!game_event_get_endgame_results(first_event));

  config_destroy(config);
}

// A cgp position starts a new game history. Commits used to replay the
// previous game's events, or an empty board, and reject the move as not
// connected; the previous game's endgame results stayed valid, pointing at the
// lexicon the cgp's -lex freed.
// Started with set, cgp or load, magpie keeps running commands afterwards;
// started with another command, it exits once that command finishes.
static void test_config_continue_on_coldstart(void) {
  Config *config = config_create_default_test();
  ErrorStack *error_stack = error_stack_create();
  const char *continuing_cmds[] = {"set -threads 2", "cgp " EMPTY_CGP,
                                   "load " TEST_GCG_FILENAME};
  for (int cmd_idx = 0; cmd_idx < 3; cmd_idx++) {
    config_load_command(config, continuing_cmds[cmd_idx], error_stack);
    assert(error_stack_is_empty(error_stack));
    assert(config_continue_on_coldstart(config));
  }
  config_load_command(config, "shgame", error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(!config_continue_on_coldstart(config));
  error_stack_destroy(error_stack);
  config_destroy(config);
}

void test_config_cgp_starts_new_history(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -threads 2");
  assert_config_exec_status(config, "load testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);

  assert_config_exec_status(
      config,
      "cgp 7C6D/7H4LAR/7I2P1ALA/7VOGUE1AG/6RERAN2M1/7S1BY2O1/8OY2Id1/"
      "5JEUX3NEW/3C1U2O3A1E/3O1M6N1B/3ZIP2OAK1E2/2TI1sTIFLERS2/2WED5F1T2/"
      "1HIDEOUT7/VEG1N2IDOL4 AEINRST/AEINRST 372/369 0 -lex CSW24",
      ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shendgame",
                            ERROR_STATUS_NO_ENDGAME_TO_SHOW);
  const GameHistory *game_history = config_get_game_history(config);
  assert(game_history_get_num_events(game_history) == 0);
  assert(game_history_get_initial_cgp(game_history));

  const Game *game = config_get_game(config);
  const int tiles_before = board_get_tiles_played(game_get_board(game));
  assert_config_exec_status(config, "t", ERROR_STATUS_SUCCESS);
  assert(game_history_get_num_events(game_history) == 1);
  assert(board_get_tiles_played(game_get_board(game)) > tiles_before);
  assert(player_get_score(game_get_player(game, 0)) > int_to_equity(372));

  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert(board_get_tiles_played(game_get_board(game)) == tiles_before);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(372));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(369));

  config_destroy(config);
}

static void assert_game_borrows_current_kwgs(const Config *config,
                                             const Game *game) {
  const PlayersData *players_data = config_get_players_data(config);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    assert(player_get_kwg(game_get_player(game, player_idx)) ==
           players_data_get_kwg(players_data, player_idx));
  }
}

// Switching lexicon frees the one the live game and each endgame result's
// start game borrow. Both are rebuilt against the new lexicon: heatmap and
// shendgame used to replay moves through the freed one.
void test_config_lexicon_change_rebuilds_games(void) {
  Config *config = config_create_or_die(
      "set -s1 score -s2 score -threads 2 -useheatmap true -plies 2");
  assert_config_exec_status(config, "load testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);
  // Committing saves the endgame results onto the turn.
  assert_config_exec_status(config, "t", ERROR_STATUS_SUCCESS);
  const GameHistory *game_history = config_get_game_history(config);
  const EndgameResults *saved_endgame_results =
      game_event_get_endgame_results(game_history_get_event(
          game_history, game_history_get_num_played_events(game_history) - 1));
  assert(saved_endgame_results);
  assert_config_exec_status(config, "goto 6", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "gsim -iterations 100",
                            ERROR_STATUS_SUCCESS);

  assert_config_exec_status(config, "set -lex NWL20", ERROR_STATUS_SUCCESS);
  assert_game_borrows_current_kwgs(config, config_get_game(config));
  assert_game_borrows_current_kwgs(
      config,
      endgame_results_get_start_game(config_get_endgame_results(config)));
  assert_game_borrows_current_kwgs(
      config, endgame_results_get_start_game(saved_endgame_results));
  assert_config_exec_status(config, "heat 1", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shendgame", ERROR_STATUS_SUCCESS);

  config_destroy(config);
}

static int config_endgame_value(Config *config) {
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);
  return endgame_results_get_value(config_get_endgame_results(config),
                                   ENDGAME_RESULT_BEST);
}

// The endgame TT keeps a solve's values for the next solve, under keys that
// hash only the board, the racks and the player on turn. After set -lex, an
// NWL23 solve of this position read back CSW21's values and returned 51, where
// NWL23's value is 43. Every word on this board is valid in both lexica.
void test_config_lexicon_change_clears_endgame_tt(void) {
  Config *config = config_create_or_die("set -lex CSW21 -eplies 2 -threads 1");
  assert_config_exec_status(
      config,
      "cgp "
      "PISOLITH7/E14/r13E/I1MEW2F3H2C/ATENOLOL2NY2Z/G6A2AR1BE/U6VERBATIM/"
      "A4UPO2EX1NA/6OR7/5WO8/4IRKSOmE1T2/5I1QUINOA2/5N1U4Y2/5G1A7/"
      "GRICES1DELISTED ADDEJRT/FNV 536/474 0",
      ERROR_STATUS_SUCCESS);
  assert(config_endgame_value(config) == 47);
  assert_config_exec_status(config, "set -lex NWL23", ERROR_STATUS_SUCCESS);
  assert(config_endgame_value(config) == 43);
  assert_config_exec_status(config, "set -lex CSW21", ERROR_STATUS_SUCCESS);
  assert(config_endgame_value(config) == 47);
  config_destroy(config);
}

// The bingo bonus is part of a play's score, and the endgame TT's keys don't
// hash it. The player on turn here has only J and must pass, so the opponent's
// bingo, O8 FEELING(S), comes one move below the root, inside the entries a
// solve stores. After a solve with no bingo bonus, a solve with a bonus of 50
// read those entries back and returned -82, where its value is -105.
void test_config_bingo_bonus_change_clears_endgame_tt(void) {
  Config *config =
      config_create_or_die("set -lex NWL23 -eplies 2 -threads 1 -bb 0");
  assert_config_exec_status(
      config,
      "cgp "
      "2GRANTED5L/1XI5ABBOTCY/6FEG2WO1A/6EUOUAE2M/7O2D4/6OI2V1I2/1AN2MO3O1N2/"
      "CH1QUIRT1DuDS2/HIOI2I3T1T2/3NAPE3R1A2/4UR4Y1R2/3WAI1Z7/4SLEEVEEn3/"
      "5L1P7/7STARKENS J/EEFGILN 498/389 0",
      ERROR_STATUS_SUCCESS);
  assert(config_endgame_value(config) == -82);
  assert_config_exec_status(config, "set -bb 50", ERROR_STATUS_SUCCESS);
  assert(config_endgame_value(config) == -105);
  assert_config_exec_status(config, "set -bb 0", ERROR_STATUS_SUCCESS);
  assert(config_endgame_value(config) == -82);
  config_destroy(config);
}

static char *write_test_gcg(const char *directory, const char *name,
                            const char *contents) {
  char *path = get_formatted_string("%s/%s", directory, name);
  ErrorStack *error_stack = error_stack_create();
  write_string_to_file(path, "w", contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return path;
}

static void exec_with_path(Config *config, const char *command,
                           const char *path, error_code_t expected_status) {
  char *full_command = get_formatted_string("%s %s", command, path);
  assert_config_exec_status(config, full_command, expected_status);
  free(full_command);
}

// A failed load replaces the history, so it is looked up each time.
static int get_num_history_events(const Config *config) {
  return game_history_get_num_events(config_get_game_history(config));
}

// A game file that can't be read to its end leaves nothing of itself behind,
// whether load or analyze read it. What it left used to crash the next export.
void test_config_failed_first_load(void) {
  char *directory = test_platform_make_temporary_directory("magpie_bad_load");
  char *bad_path = write_test_gcg(directory, "bad.gcg",
                                  "#lexicon CSW21\n#player1 a a\n#player2 b b\n"
                                  ">a: AEINRST 8D NASTIER +66 66\nbad line\n");
  char *export_path = get_formatted_string("%s/export.gcg", directory);
  const char *commands[] = {"load", "analyze"};
  for (int command_idx = 0; command_idx < 2; command_idx++) {
    Config *config =
        config_create_or_die("set -lex CSW21 -wmp false -threads 1");
    const game_variant_t variant = config_get_game_variant(config);
    exec_with_path(config, commands[command_idx], bad_path,
                   ERROR_STATUS_GCG_PARSE_NO_MATCHING_TOKEN);
    assert(get_num_history_events(config) == 0);
    assert(config_get_game_variant(config) == variant);
    exec_with_path(config, "export", export_path,
                   ERROR_STATUS_EXPORT_NO_GAME_EVENTS);
    assert_config_exec_status(config, "new", ERROR_STATUS_SUCCESS);

    // A game that was there before stays.
    assert_config_exec_status(config, "load testdata/gcgs/success_standard.gcg",
                              ERROR_STATUS_SUCCESS);
    const int num_events = get_num_history_events(config);
    exec_with_path(config, commands[command_idx], bad_path,
                   ERROR_STATUS_GCG_PARSE_NO_MATCHING_TOKEN);
    assert(num_events > 0 && get_num_history_events(config) == num_events);
    exec_with_path(config, "export", export_path, ERROR_STATUS_SUCCESS);
    config_destroy(config);
  }
  free(export_path);
  free(bad_path);
  test_platform_remove_directory_tree(directory);
  free(directory);
}

static void assert_player_has_rack(const Config *config, int player_idx,
                                   const char *rack_string) {
  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_get_size(config_get_ld(config)));
  rack_set_to_string(config_get_ld(config), &rack, rack_string);
  assert(racks_are_equal(&rack, player_get_rack(game_get_player(
                                    config_get_game(config), player_idx))));
}

// With an empty bag, giving one player a short rack gives the other all the
// tiles it leaves, which can be ones that the first player's phony showed. The
// rack command then stopped MAGPIE.
void test_config_rack_after_phony_with_empty_bag(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp false");
  assert_config_exec_status(
      config,
      "cgp J6DENCH3/E8U5/R3B4R5/BRAVI2PUDDING1/OE2O4I5/AN2l1C2E5/1D2O1O1AR5/"
      "1ZO1G1QIS6/GIF1YOU1T6/AN3XI1E6/LAT1WO2R6/L1O4NIEVEFUL/AWK5A6/"
      "NYE2PEASAnT3/TERMLIES7 HIMT/EST 480/526 0",
      ERROR_STATUS_SUCCESS);
  const char *commands[] = {
      "commit N2 HIGMT", "challenge", "rack EST",
      "commit pass",     "rack T",    "commit pass",
  };
  for (size_t command_idx = 0;
       command_idx < sizeof(commands) / sizeof(commands[0]); command_idx++) {
    assert_config_exec_status(config, commands[command_idx],
                              ERROR_STATUS_SUCCESS);
  }
  assert_player_has_rack(config, 1, "EHIMST");
  const Bag *bag = game_get_bag(config_get_game(config));
  const int bag_count = bag_get_letters(bag);
  // Tiles that the phony showed aren't the other player's, and refusing them
  // leaves the racks as they were.
  assert_config_exec_status(config, "rack HI",
                            ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG);
  assert_player_has_rack(config, 0, "T");
  assert_player_has_rack(config, 1, "EHIMST");
  assert(bag_get_letters(bag) == bag_count);
  assert_config_exec_status(config, "rack EST", ERROR_STATUS_SUCCESS);
  assert_player_has_rack(config, 0, "HIMT");
  assert_player_has_rack(config, 1, "EST");
  config_destroy(config);
}

// After a failed load, the game from before it is back, along with the
// lexical data it and its saved endgame results borrow.
static void assert_restored_standard_game(const Config *config,
                                          int num_events) {
  const PlayersData *players_data = config_get_players_data(config);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    assert(strings_equal(players_data_get_data_name(
                             players_data, PLAYERS_DATA_TYPE_KWG, player_idx),
                         "CSW21"));
  }
  assert(strings_equal(ld_get_name(config_get_ld(config)), "english"));
  const GameHistory *game_history = config_get_game_history(config);
  assert(game_history_get_num_events(game_history) == num_events);
  assert_game_borrows_current_kwgs(config, config_get_game(config));
  const EndgameResults *saved_endgame_results = game_event_get_endgame_results(
      game_history_get_event(game_history, num_events - 1));
  assert_game_borrows_current_kwgs(
      config, endgame_results_get_start_game(saved_endgame_results));
}

// A GCG that names another lexicon or distribution loads it before its moves.
// A failed load then restored the previous game and history still borrowing
// the data the load had freed, and a load that changed the distribution kept
// using a game whose bag was sized for the previous one.
void test_config_load_replacing_lexical_data(void) {
  char *directory =
      test_platform_make_temporary_directory("magpie_load_lexical_data");
  // Scored one point too high: fails once NWL20 is loaded.
  char *nwl20_path =
      write_test_gcg(directory, "nwl20.gcg",
                     "#lexicon NWL20\n#player1 a a\n#player2 b b\n"
                     ">a: AAENRSZ 8G ZA +22 22\n"
                     ">b: ?CDEIRW 9E CRoWDIE +80 80\n");
  // Misses the center square: fails once the French distribution is loaded.
  char *bad_french_path =
      write_test_gcg(directory, "bad_french.gcg",
                     "#lexicon FRA20\n#tile-distribution french\n#player1 a a\n"
                     "#player2 b b\n>a: ABCDEFG 8D BAC +99 99\n");
  char *french_path = get_formatted_string("%s/french.gcg", directory);
  Config *french_config =
      config_create_or_die("set -lex FRA20 -s1 score -s2 score");
  assert_config_exec_status(french_config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(french_config, "t ABCDEFG", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(french_config, "t EEIRSTU", ERROR_STATUS_SUCCESS);
  exec_with_path(french_config, "ex", french_path, ERROR_STATUS_SUCCESS);
  config_destroy(french_config);

  // Strict scores, which refuse the NWL20 GCG's misscored play.
  Config *config = config_create_or_die(
      "set -s1 score -s2 score -threads 2 -gcgscores strict");
  assert_config_exec_status(config, "load testdata/gcgs/success_standard.gcg",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);
  // Committing saves the endgame results onto the turn.
  assert_config_exec_status(config, "t", ERROR_STATUS_SUCCESS);
  const int num_events =
      game_history_get_num_events(config_get_game_history(config));

  exec_with_path(config, "load", nwl20_path,
                 ERROR_STATUS_GCG_PARSE_MOVE_SCORING_ERROR);
  assert_restored_standard_game(config, num_events);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shendgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);

  exec_with_path(config, "load", bad_french_path,
                 ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR);
  assert_restored_standard_game(config, num_events);
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shendgame", ERROR_STATUS_SUCCESS);

  exec_with_path(config, "load", french_path, ERROR_STATUS_SUCCESS);
  assert(strings_equal(ld_get_name(config_get_ld(config)), "french"));
  assert(game_history_get_num_events(config_get_game_history(config)) == 2);
  assert_config_exec_status(config, "shgame", ERROR_STATUS_SUCCESS);

  config_destroy(config);
  free(french_path);
  free(bad_french_path);
  free(nwl20_path);
  test_platform_remove_directory_tree(directory);
  free(directory);
}

// The whole point of saving results per GameEvent rather than in a
// single "last turn" slot: navigating game history backward/forward
// shows the analysis that was actually done for whichever turn is about
// to be played from the current position -- i.e. the turn whose rack
// matches what's actually on screen -- not whatever was most recently
// committed and not the turn that was just played to get here.
void test_config_game_event_results_follow_navigation(void) {
  // -sinfer false: this test is only about move_list/sim_results, and
  // sim-with-inference (the default) can fail outright once a turn passes
  // with no tiles played/exchanged, which "com 1" may do depending on
  // what's in the generated move list.
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 15 -mode sync -sinfer false");
  assert_config_exec_status(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 ABCDEFG/HIJKLM? "
      "0/0 0",
      ERROR_STATUS_SUCCESS);

  // Turn 1: only "gen" (no sim) before committing.
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  // Turn 2: "gen" then "sim" before committing.
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim -iterations 100",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com pass", ERROR_STATUS_SUCCESS);

  const GameHistory *game_history = config_get_game_history(config);
  const GameEvent *event_1 = game_history_get_event(game_history, 0);
  const GameEvent *event_2 = game_history_get_event(game_history, 1);
  // Turn 1 only ever generated moves, so only a move_list was saved.
  assert(game_event_get_move_list(event_1));
  assert(!game_event_get_sim_results(event_1));
  // Turn 2 simmed, so its sim_results were saved (in addition to its
  // move_list).
  assert(game_event_get_sim_results(event_2));

  // Right after committing turn 2, we're at the live frontier (no turn 3
  // recorded yet) with nothing freshly generated, so shmoves finds
  // nothing -- turn 2's own results belong to the position it was
  // decided from, not to the new position on screen now.
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);

  // Stepping back to the position turn 2 was actually decided from shows
  // turn 2's (sim) results: that's the turn about to be played here.
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);

  // Stepping back once more, to the position turn 1 was decided from,
  // shows turn 1's (plain move_list) results instead of turn 2's.
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);

  // "goto start" lands on that same position (before turn 1 was played),
  // so it shows turn 1's results too, not nothing.
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);

  // "goto end" returns to the live frontier, where there's nothing to
  // fall back to again.
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);

  // Turn 3: "gen" (no sim) before committing.
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  // Turn 4: "gen" then a quick "sim" before committing. Only a couple of
  // moves/iterations: this isn't testing anything about the sim itself,
  // just that its saved results are still reachable after navigating more
  // than 2 turns away in either direction.
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim -numplays 2 -iterations 2",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  // Turn 5: "gen" (no sim) before committing.
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  // Turn 6: "gen" then another quick "sim" before committing.
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim -numplays 2 -iterations 2",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  const GameEvent *event_4 = game_history_get_event(game_history, 3);
  assert(game_event_get_sim_results(event_4));

  // Currently positioned at the live frontier, just after committing turn
  // 6. "goto 3" jumps back to the position turn 4 was decided from (3
  // turns already played, turn 4 next): turn 4's sim results are shown,
  // matching the rack actually on screen at that position.
  assert_config_exec_status(config, "goto 3", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);

  // From there, "goto end" jumps forward to the live frontier again,
  // past turn 6 (the last recorded turn), where there's nothing to fall
  // back to.
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_NO_MOVES_TO_SHOW);

  config_destroy(config);
}

// A sim that runs inference internally (-sinfer true) leaves
// inference_results's own "valid for current game state" flag restored to
// its pre-sim state, so a naive check of that flag alone would skip saving
// the inference onto the GameEvent. config_save_live_results_to_game_event
// also checks sim_used_valid_inference for exactly this case, so both the
// sim_results and the inference_results it used end up saved on the same
// GameEvent.
void test_config_sim_with_inference_results_saved_to_game_event(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 2 -mode sync -sinfer true");
  assert_config_exec_status(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 ABCDEFG/HIJKLM? "
      "0/0 0",
      ERROR_STATUS_SUCCESS);

  // Turn 1: a played event must already exist in the history for a sim to
  // use inference at all (it infers the opponent's leave from their move).
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  // Turn 2: "gen" then a quick sim that runs inference internally.
  assert_config_exec_status(config, "gen", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "sim -iterations 2", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "com 1", ERROR_STATUS_SUCCESS);

  const GameHistory *game_history = config_get_game_history(config);
  const GameEvent *event_2 = game_history_get_event(game_history, 1);
  assert(game_event_get_sim_results(event_2));
  assert(game_event_get_inference_results(event_2));

  // Stepping back to the position turn 2 was decided from shows both:
  // shmoves for the sim results, and shinfer falling back to the
  // inference results saved alongside them.
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shmoves", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "shinfer", ERROR_STATUS_SUCCESS);

  config_destroy(config);
}

// Narrow glyphs replace only the ones a Windows console font lacks.
void test_narrow_glyphs(void) {
  GameStringOptions *gso = game_string_options_create_pretty();
  game_string_options_use_narrow_glyphs(gso);
  assert(gso->board_tile_glyphs == GAME_STRING_BOARD_TILE_GLYPHS_PRIMARY);
  assert(gso->board_column_label == GAME_STRING_BOARD_COLUMN_LABEL_ASCII);
  assert(gso->on_turn_marker == GAME_STRING_ON_TURN_MARKER_ASCII);
  assert(gso->board_color == GAME_STRING_BOARD_COLOR_TRUECOLOR);
  assert(gso->board_border == GAME_STRING_BOARD_BORDER_BOX_DRAWING);
  assert(gso->on_turn_color == GAME_STRING_ON_TURN_COLOR_ANSI_GREEN);
  assert(gso->on_turn_score_style == GAME_STRING_ON_TURN_SCORE_BOLD);
  game_string_options_destroy(gso);
}

static void test_config_inference_temperature(void) {
  Config *config = config_create_default_test();
  assert(config_get_inference_temperature(config) == 0);
  load_and_exec_config_or_die(config,
                              "set -inftemp 2.5 -inftemp1 0 -inftemp2 4 "
                              "-imargin 27 -im1 0 -im2 12");
  assert(config_get_inference_temperature(config) == double_to_equity(2.5));
  assert(config_get_p1_inference_temperature(config) == 0);
  assert(config_get_p2_inference_temperature(config) == int_to_equity(4));
  StringBuilder *settings = string_builder_create();
  config_add_settings_to_string_builder(config, settings);
  Config *restored = config_create_default_test();
  load_and_exec_config_or_die(restored, string_builder_peek(settings));
  assert(config_get_inference_temperature(restored) == double_to_equity(2.5));
  assert(config_get_p1_inference_temperature(restored) == 0);
  assert(config_get_p2_inference_temperature(restored) == int_to_equity(4));
  assert(config_get_eq_margin_inference(restored) == int_to_equity(27));
  assert(config_get_p1_eq_margin_inference(restored) == 0);
  assert(config_get_p2_eq_margin_inference(restored) == int_to_equity(12));
  string_builder_destroy(settings);
  config_destroy(restored);
  config_destroy(config);
}

static void test_config_cube_styles(void) {
  Config *config = config_create_default_test();
  StringBuilder *settings = string_builder_create();
  config_add_settings_to_string_builder(config, settings);
  assert(
      has_substring(string_builder_peek(settings), "-cubestyles mixed,never"));
  load_and_exec_config_or_die(
      config, "set -cubeplayer 70/78 -cubeplayer2 never -cubestyles 85/62,n");
  string_builder_clear(settings);
  config_add_settings_to_string_builder(config, settings);
  Config *restored = config_create_default_test();
  load_and_exec_config_or_die(restored, string_builder_peek(settings));
  StringBuilder *restored_settings = string_builder_create();
  config_add_settings_to_string_builder(restored, restored_settings);
  const char *restored_str = string_builder_peek(restored_settings);
  assert(has_substring(restored_str, "-cubeplayer1 70/78"));
  assert(has_substring(restored_str, "-cubeplayer2 never"));
  assert(has_substring(restored_str, "-cubestyles 85/62,never"));
  assert_strings_equal(restored_str, string_builder_peek(settings));
  string_builder_destroy(restored_settings);
  string_builder_destroy(settings);
  config_destroy(restored);
  config_destroy(config);
}

static void test_config_inference_cube_trust(void) {
  Config *config = config_create_default_test();
  assert(config_get_inference_cube_trust(config) == 0.0);
  assert(config_get_player_inference_cube_trust(config, 0) == 0.0);
  assert(config_get_player_inference_cube_trust(config, 1) == 0.0);
  StringBuilder *settings = string_builder_create();
  config_add_settings_to_string_builder(config, settings);
  // Only settings that are not the default are written.
  assert(!has_substring(string_builder_peek(settings), "-icube"));
  load_and_exec_config_or_die(config, "set -icube 0.5");
  assert(config_get_inference_cube_trust(config) == 0.5);
  assert(config_get_player_inference_cube_trust(config, 0) == 0.5);
  assert(config_get_player_inference_cube_trust(config, 1) == 0.5);
  load_and_exec_config_or_die(config, "set -icube 0.75 -icube2 0");
  string_builder_clear(settings);
  config_add_settings_to_string_builder(config, settings);
  Config *restored = config_create_default_test();
  load_and_exec_config_or_die(restored, string_builder_peek(settings));
  assert(config_get_inference_cube_trust(restored) == 0.75);
  assert(config_get_player_inference_cube_trust(restored, 0) == 0.75);
  assert(config_get_player_inference_cube_trust(restored, 1) == 0.0);
  string_builder_destroy(settings);
  config_destroy(restored);
  config_destroy(config);
}

// `data fetch` takes a base URL, `data fetch book` a book's name, and either
// a release's tag: anything else is refused before any download.
static void test_config_data_fetch_arguments(void) {
  Config *config = config_create_or_die("set -lex CSW21");
  assert_config_exec_status(config, "data fetch book CSW24 -release ../x",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  assert_config_exec_status(config, "data fetch -release data/20260925",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  assert_config_exec_status(config, "data fetch http://127.0.0.1:9 extra",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  assert_config_exec_status(config, "data save",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  config_destroy(config);
}

void test_config(void) {
  test_config_data_fetch_arguments();
  test_config_inference_temperature();
  test_config_cube_styles();
  test_config_inference_cube_trust();
  test_game_display();
  test_narrow_glyphs();
  test_trie();
  test_config_names_unique();
  test_config_help();
  test_config_anno();
  test_config_anno_challenge();
  test_config_anno_endgame_rack();
  test_config_load_incomplete();
  test_config_six_pass_empty_bag();
  test_config_six_pass_partial_bag();
  test_config_challenge_rack();
  test_config_export();
  test_config_load_error_cases();
  test_config_load_success();
  test_config_exec_parse_args();
  test_config_rack_and_gen();
  test_config_sim_opp_rack_not_in_bag();
  test_config_lexical_data();
  test_config_wmp();
  test_config_note_move_interpolation();
  test_config_fg_required();
  test_config_load_settings();
  test_config_belief_auto();
  test_config_saved_settings();
  test_config_table_auto_settings();
  test_config_auto_tables_bind_both_players();
  test_config_builds_missing_tables_on_first_use();
  test_config_auto_tables_from_build_to_eviction();
  test_config_exchange_blank();
  test_config_exchange_unknown_opponent_rack();
  test_config_utility_blend();
  test_config_move_list_saved_to_game_event();
  test_config_commit_by_index_uses_saved_move_list();
  test_config_sim_results_saved_to_game_event();
  test_config_new_game_drops_previous_analysis();
  test_config_cgp_starts_new_history();
  test_config_continue_on_coldstart();
  test_config_lexicon_change_rebuilds_games();
  test_config_lexicon_change_clears_endgame_tt();
  test_config_bingo_bonus_change_clears_endgame_tt();
  test_config_load_replacing_lexical_data();
  test_config_failed_first_load();
  test_config_rack_after_phony_with_empty_bag();
  test_config_game_event_results_follow_navigation();
  test_config_sim_with_inference_results_saved_to_game_event();
}
