#include "infer_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/inference_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/static_eval_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/alias_method.h"
#include "../src/ent/bag.h"
#include "../src/ent/encoded_rack.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/inference_args.h"
#include "../src/ent/inference_carry.h"
#include "../src/ent/inference_carry_model.h"
#include "../src/ent/inference_carry_slot.h"
#include "../src/ent/inference_loss_model.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/klv.h"
#include "../src/ent/leave_rack.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/peg_adjust.h"
#include "../src/ent/player.h"
#include "../src/ent/players_data.h"
#include "../src/ent/rack.h"
#include "../src/ent/stats.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/inference.h"
#include "../src/impl/inference_steer.h"
#include "../src/impl/move_gen.h"
#include "../src/str/rack_string.h"
#include "../src/util/io_util.h"
#include "../src/util/math_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int leave_rack_get_leave_total_letters(const LeaveRack *leave_rack,
                                       const LetterDistribution *ld) {
  Rack rack;
  rack_set_dist_size(&rack, ld_get_size(ld));
  leave_rack_get_leave(leave_rack, &rack);
  return rack_get_total_letters(&rack);
}

int leave_rack_get_leave_letter(const LeaveRack *leave_rack, MachineLetter ml,
                                const LetterDistribution *ld) {
  Rack rack;
  rack_set_dist_size(&rack, ld_get_size(ld));
  leave_rack_get_leave(leave_rack, &rack);
  return rack_get_letter(&rack, ml);
}

error_code_t infer_for_test(InferenceCtx **ctx, const Config *config,
                            int target_index, int target_score,
                            int target_num_exch,
                            const char *target_played_tiles_str,
                            const char *target_known_rack_str,
                            const char *nontarget_known_rack_str,
                            InferenceResults *inference_results) {
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const int ld_size = ld_get_size(ld);

  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  if (target_played_tiles_str != NULL) {
    rack_set_to_string(ld, &target_played_tiles, target_played_tiles_str);
  }

  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  if (target_known_rack_str != NULL) {
    rack_set_to_string(ld, &target_known_rack, target_known_rack_str);
  }

  Rack nontarget_known_rack;
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);
  if (nontarget_known_rack_str != NULL) {
    rack_set_to_string(ld, &nontarget_known_rack, nontarget_known_rack_str);
  }

  ErrorStack *error_stack = error_stack_create();
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);

  InferenceArgs args;
  infer_args_fill(
      &args, config_get_num_plays(config),
      config_get_eq_margin_inference(config), NULL, game,
      config_get_num_threads(config), 0, config_get_print_interval(config),
      config_get_thread_control(config), false, true, target_index,
      int_to_equity(target_score), target_num_exch, &target_played_tiles,
      &target_known_rack, &nontarget_known_rack);
  args.temperature = config_get_inference_temperature(config);
  if (!ctx) {
    infer_without_ctx(&args, inference_results, error_stack);
  } else {
    infer(&args, ctx, inference_results, error_stack);
  }
  error_code_t status = error_stack_top(error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
  }
  error_stack_destroy(error_stack);
  return status;
}

// Assumes the config game history has been loaded
error_code_t
infer_for_test_with_history(Config *config, InferenceResults *inference_results,
                            const int num_events_to_play,
                            const char *play_on_turn_known_rack_str) {
  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const int ld_size = ld_get_size(ld);
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  Rack nontarget_known_rack;
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);
  ErrorStack *error_stack = error_stack_create();
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  GameHistory *game_history = config_get_game_history(config);
  if (game_history_get_num_events(game_history) != 0) {
    game_history_goto(game_history, num_events_to_play, error_stack);
    if (error_stack_is_empty(error_stack)) {
      game_play_n_events(game_history, game,
                         game_history_get_num_played_events(game_history),
                         false, error_stack);
    }
    if (!error_stack_is_empty(error_stack)) {
      error_stack_print_and_reset(error_stack);
      assert(0);
    }
  }
  if (!is_string_empty_or_null(play_on_turn_known_rack_str)) {
    StringBuilder *set_rack_cmd_sb = string_builder_create();
    string_builder_add_formatted_string(set_rack_cmd_sb, "r %s",
                                        play_on_turn_known_rack_str);
    load_and_exec_config_or_die(config, string_builder_peek(set_rack_cmd_sb));
    string_builder_destroy(set_rack_cmd_sb);
  }
  config_infer(config, true, 0, 0, 0, &target_played_tiles, &target_known_rack,
               &nontarget_known_rack, true, inference_results, error_stack);
  error_code_t status = error_stack_top(error_stack);
  error_stack_destroy(error_stack);
  return status;
}

void test_leave_rack_reset(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  const LetterDistribution *ld = config_get_ld(config);
  int ld_size = ld_get_size(ld);

  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_size);

  LeaveRackList *lrl = leave_rack_list_create(10);

  const int capacities[] = {10, 1, 3, 5, 20, 2, 15, 14, 9, 100, 50, 3, -1};
  int i = 0;
  while (true) {
    const int capacity = capacities[i];
    if (capacity == -1) {
      break;
    }
    leave_rack_list_reset(lrl, capacity);
    for (int j = 0; j < capacity; j++) {
      // The contents of the rack and the count doesn't matter since we are just
      // testing that the list resizing works.
      leave_rack_list_insert_rack(&rack, &rack, 0, 0, lrl);
    }
    i++;
  }

  leave_rack_list_destroy(lrl);
  config_destroy(config);
}

void test_trivial_random_probability(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 "
                           "all -r2 all -numplays 1");
  const LetterDistribution *ld = config_get_ld(config);
  int ld_size = ld_get_size(ld);
  Game *game = config_game_create(config);
  Rack *bag_as_rack = rack_create(ld_size);
  Rack *leave = rack_create(ld_size);

  // A minimum of zero should always be 100% probability
  assert(within_epsilon(get_probability_for_random_minimum_draw(
                            bag_as_rack, leave, ld_hl_to_ml(ld, "Z"), 0, 3),
                        1));
  assert(within_epsilon(get_probability_for_random_minimum_draw(
                            bag_as_rack, leave, ld_hl_to_ml(ld, "Z"), 0, 4),
                        1));
  assert(within_epsilon(get_probability_for_random_minimum_draw(
                            bag_as_rack, leave, ld_hl_to_ml(ld, "E"), 0, 6),
                        1));
  assert(within_epsilon(get_probability_for_random_minimum_draw(
                            bag_as_rack, leave, ld_hl_to_ml(ld, "E"), -1, 4),
                        1));

  // Minimum N where letters in bag is M and M > N
  // should always be 0
  assert(within_epsilon(get_probability_for_random_minimum_draw(
                            bag_as_rack, leave, ld_hl_to_ml(ld, "E"), 20, 4),
                        0));

  // If the player is emptying the bag and there are the minimum
  // number of leaves remaining, the probability is trivially 1.
  rack_add_letter(bag_as_rack, ld_hl_to_ml(ld, "E"));
  rack_add_letter(bag_as_rack, ld_hl_to_ml(ld, "E"));
  rack_add_letter(bag_as_rack, ld_hl_to_ml(ld, "E"));
  rack_add_letter(bag_as_rack, ld_hl_to_ml(ld, "E"));
  rack_add_letter(bag_as_rack, ld_hl_to_ml(ld, "E"));
  assert(within_epsilon(get_probability_for_random_minimum_draw(
                            bag_as_rack, leave, ld_hl_to_ml(ld, "E"), 4, 1),
                        1));

  rack_destroy(leave);
  rack_destroy(bag_as_rack);
  game_destroy(game);
  config_destroy(config);
}

void test_infer_rack_overflow(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 "
      "all -numplays 1 -threads 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  Game *game = config_get_game(config);
  InferenceResults *inference_results = inference_results_create(NULL);

  error_code_t status = infer_for_test(NULL, config, 0, 0, 0, "ABCDEFGH", "",
                                       "", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_RACK_OVERFLOW);
  game_reset(game);

  status = infer_for_test(NULL, config, 0, 0, 0, "DEFGH", "ABC", "",
                          inference_results);
  assert(status == ERROR_STATUS_INFERENCE_RACK_OVERFLOW);

  inference_results_destroy(inference_results);
  config_destroy(config);
}

// A target move with zero played and zero exchanged tiles is a pass: there
// is no evidence to infer a leave from. This isn't an error -- callers like
// analyze or annotation mode replay whole games including passes, and
// shouldn't have to special-case them -- so infer returns an empty, valid
// result instead.
void test_infer_no_tiles_played_rack_empty(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 "
                           "all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);

  ErrorStack *error_stack = error_stack_create();
  InferenceResults *inference_results = inference_results_create(NULL);
  error_code_t status =
      infer_for_test(NULL, config, 0, 0, 0, "", "", "", inference_results);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(inference_results_get_valid_for_current_game_state(inference_results));
  assert(leave_rack_list_get_count(
             inference_results_get_leave_rack_list(inference_results)) == 0);

  error_stack_destroy(error_stack);
  inference_results_destroy(inference_results);
  config_destroy(config);
}

void test_infer_both_play_and_exchange(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 "
                           "all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);

  InferenceResults *inference_results = inference_results_create(NULL);
  error_code_t status =
      infer_for_test(NULL, config, 0, 0, 1, "DEFGH", "", "", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_BOTH_PLAY_AND_EXCHANGE);

  inference_results_destroy(inference_results);
  config_destroy(config);
}

void test_infer_exchange_score_not_zero(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 "
                           "all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);

  InferenceResults *inference_results = inference_results_create(NULL);
  error_code_t status =
      infer_for_test(NULL, config, 0, 3, 1, "", "", "", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_EXCHANGE_SCORE_NOT_ZERO);

  inference_results_destroy(inference_results);
  config_destroy(config);
}

void test_infer_exchange_not_board_is_letter_allowed_in_cross_set(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 "
                           "all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  Game *game = config_get_game(config);
  Bag *bag = game_get_bag(game);

  // There are 13 tiles in the bag
  load_cgp_or_die(game, VS_JEREMY);
  InferenceResults *inference_results = inference_results_create(NULL);
  error_code_t status =
      infer_for_test(NULL, config, 0, 3, 1, "", "", "", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_EXCHANGE_NOT_ALLOWED);

  bag_add_letter(bag, BLANK_MACHINE_LETTER, 0);
  // The 14 unseen tiles now fill both racks and leave the bag empty
  status = infer_for_test(NULL, config, 0, 3, 1, "", "", "", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_EXCHANGE_NOT_ALLOWED);

  for (int tile_idx = 0; tile_idx < RACK_SIZE - 1; tile_idx++) {
    bag_add_letter(bag, BLANK_MACHINE_LETTER, 0);
  }
  // 20 unseen tiles leave 6 in the bag
  status = infer_for_test(NULL, config, 0, 3, 1, "", "", "", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_EXCHANGE_NOT_ALLOWED);

  bag_add_letter(bag, BLANK_MACHINE_LETTER, 0);
  // 21 unseen tiles leave 7 in the bag
  status = infer_for_test(NULL, config, 0, 3, 1, "", "", "", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_EXCHANGE_SCORE_NOT_ZERO);

  const char *cgp_16_unseen =
      "2CHIGOE3T3/3O6NAE2/3M6END2/2AY6UG1G1/2B7MO1L1/1VODKA5i1OD/2R2TANNERS1RE/"
      "OUTA2ZA3T1IF/2I1CRoWDIE2A1/2V6FEEBS1/1NEWISHLY1LEA2/15/15/15/15 "
      "AEEIJNX/ILOOPQR 437/289 0";
  load_cgp_or_die(game, cgp_16_unseen);
  load_and_exec_config_or_die(config, "s");
  // 16 unseen tiles leave 9 in the bag, exchanges should be allowed
  status = infer_for_test(NULL, config, 1, 0, 5, "", "", "AEEIJNX",
                          inference_results);
  assert(status == ERROR_STATUS_SUCCESS);

  const char *cgp_14_unseen =
      "2CHIGOE3T3/3O6NAE2/3M6END2/2AY6UG1G1/2B7MO1L1/1VODKA5i1OD/2R2TANNERS1RE/"
      "OUTA2ZA3T1IF/2I1CRoWDIE2A1/2V6FEEBS1/1NEWISHLY1LEA2/JA13/15/15/15 "
      "ILOOPQR/EEINTTX 289/456 0";
  load_cgp_or_die(game, cgp_14_unseen);
  load_and_exec_config_or_die(config, "s");
  // 14 unseen tiles leave 7 in the bag, exchanges should be allowed
  status = infer_for_test(NULL, config, 1, 0, 5, "", "", "ILOOPQR",
                          inference_results);
  assert(status == ERROR_STATUS_SUCCESS);
  // The unknown tiles of the other player's rack are not in the bag, which
  // still has 7
  status =
      infer_for_test(NULL, config, 1, 0, 5, "", "", "ILO", inference_results);
  assert(status == ERROR_STATUS_SUCCESS);
  status = infer_for_test(NULL, config, 1, 0, 5, "", "", "", inference_results);
  assert(status == ERROR_STATUS_SUCCESS);

  const char *cgp_13_unseen =
      "2CHIGOE3T3/3O6NAE2/3M6END2/1PAY6UG1G1/2B7MO1L1/1VODKA5i1OD/"
      "2R2TANNERS1RE/OUTA2ZA3T1IF/2I1CRoWDIE2A1/2V6FEEBS1/1NEWISHLY1LEA2/JA13/"
      "15/15/15 EEINTTX/ILOOQRU 456/297 0";
  load_cgp_or_die(game, cgp_13_unseen);
  load_and_exec_config_or_die(config, "s");
  // 13 unseen tiles leave 6 in the bag, exchanges should not be allowed
  status = infer_for_test(NULL, config, 1, 0, 5, "", "", "EEINTTX",
                          inference_results);
  assert(status == ERROR_STATUS_INFERENCE_EXCHANGE_NOT_ALLOWED);
  // However much of the other player's rack is known
  status =
      infer_for_test(NULL, config, 1, 0, 5, "", "", "EEI", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_EXCHANGE_NOT_ALLOWED);
  status = infer_for_test(NULL, config, 1, 0, 5, "", "", "", inference_results);
  assert(status == ERROR_STATUS_INFERENCE_EXCHANGE_NOT_ALLOWED);

  inference_results_destroy(inference_results);
  config_destroy(config);
}

void test_infer_tiles_played_not_in_bag(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 "
                           "all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);

  InferenceResults *inference_results = inference_results_create(NULL);
  load_and_exec_config_or_die(config, "set -ima 0 -threads 1");
  error_code_t status = infer_for_test(NULL, config, 0, 0, 1, "ACBYEYY", "", "",
                                       inference_results);
  assert(status == ERROR_STATUS_INFERENCE_TARGET_LETTERS_NOT_IN_BAG);

  inference_results_destroy(inference_results);
  config_destroy(config);
}

void test_infer_empty_game_history(void) {
  Config *config =
      config_create_or_die("set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 "
                           "all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  InferenceResults *inference_results = inference_results_create(NULL);
  load_and_exec_config_or_die(config, "set -ima 0 -threads 1");
  error_code_t status =
      infer_for_test_with_history(config, inference_results, 0, "");
  assert(status == ERROR_STATUS_INFERENCE_EMPTY_GAME_HISTORY);
  inference_results_destroy(inference_results);
  config_destroy(config);
}

void test_infer_nonerror_cases(const int number_of_threads,
                               const bool use_game_history) {
  char *config_settings_str = get_formatted_string(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 "
      "all -numplays 1 -threads %d",
      number_of_threads);
  Config *config = config_create_or_die(config_settings_str);
  free(config_settings_str);
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);

  Game *game = config_get_game(config);
  Bag *bag = game_get_bag(game);
  const LetterDistribution *ld = game_get_ld(game);
  int ld_size = ld_get_size(ld);
  Rack *rack = rack_create(ld_size);
  XoshiroPRNG *prng = prng_create(0);

  const Player *player0 = game_get_player(game, 0);
  const Player *player1 = game_get_player(game, 1);
  const KLV *klv = player_get_klv(player0);

  const Rack *player0_rack = player_get_rack(player0);
  const Rack *player1_rack = player_get_rack(player1);

  InferenceResults *inference_results = inference_results_create(NULL);
  Stat *letter_stat = stat_create(false);
  error_code_t status;
  const LeaveRackList *lrl;
  const char *gcg_string_header = "#character-encoding UTF-8\n#player1 Tim Tim "
                                  "Weiss\n#player2 Josh Josh Castellano\n";

  InferenceCtx *ctx = NULL;

  load_and_exec_config_or_die(config, "set -numplays 20");
  if (use_game_history) {
    load_game_history_with_gcg_string(config, gcg_string_header,
                                      ">Tim: MUZAKS 8H MUZAKS +52 52");
    status = infer_for_test_with_history(config, inference_results, 1, "");
  } else {
    status = infer_for_test(&ctx, config, 0, 52, 0, "MUZAKS", "", "",
                            inference_results);
  }
  assert(status == ERROR_STATUS_SUCCESS);
  // With this rack, only keeping an S is possible, and
  // there are 3 S remaining.

  const Stat *equity_values = inference_results_get_equity_values(
      inference_results, INFERENCE_TYPE_LEAVE);
  assert(stat_get_num_samples(equity_values) == 3);
  assert(stat_get_num_unique_samples(equity_values) == 1);
  rack_set_to_string(ld, rack, "S");
  assert(double_to_equity(stat_get_mean(equity_values)) ==
         klv_get_leave_value(klv, rack));
  AliasMethod *alias_method =
      inference_results_get_alias_method(inference_results);
  for (int i = 0; i < 100; i++) {
    assert(alias_method_sample(alias_method, prng, rack));
    assert(rack_get_total_letters(rack) == 1);
    assert(rack_get_letter(rack, ld_hl_to_ml(ld, "S")) == 1);
  }
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "S")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 3);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
    }
  }
  inference_results_set_stat_for_letter(inference_results, INFERENCE_TYPE_LEAVE,
                                        letter_stat, ld_hl_to_ml(ld, "S"));
  assert(within_epsilon(stat_get_mean(letter_stat), 1));
  assert(within_epsilon(stat_get_stdev(letter_stat), 0));
  assert(within_epsilon(
      get_probability_for_random_minimum_draw(
          inference_results_get_bag_as_rack(inference_results),
          inference_results_get_target_known_unplayed_tiles(inference_results),
          ld_hl_to_ml(ld, "S"), 1, 6),
      (double)3 / 94));

  lrl = inference_results_get_leave_rack_list(inference_results);

  assert(leave_rack_list_get_count(lrl) == 1);
  assert(leave_rack_get_leave_total_letters(leave_rack_list_get_rack(lrl, 0),
                                            ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 0),
                                     ld_hl_to_ml(ld, "S"), ld) == 1);

  // Both game racks should be empty
  assert(rack_get_total_letters(player0_rack) == 0);
  assert(rack_get_total_letters(player1_rack) == 0);

  load_and_exec_config_or_die(config, "set -numplays 20");
  if (use_game_history) {
    load_game_history_with_gcg_string(config, gcg_string_header,
                                      ">Tim: MUZAKY 8H MUZAKY +58 58");
    status = infer_for_test_with_history(config, inference_results, 1, "");
  } else {
    status = infer_for_test(&ctx, config, 0, 58, 0, "MUZAKY", "", "",
                            inference_results);
  }

  assert(status == ERROR_STATUS_SUCCESS);
  // Letters not possible:
  // A - YAKUZA
  // B - ZAMBUK
  // K - none in bag
  // Q - QUAKY
  // Z - none in bag
  // Refetch equity values because the underlying
  // inference_results results were recreated
  equity_values = inference_results_get_equity_values(inference_results,
                                                      INFERENCE_TYPE_LEAVE);
  assert(stat_get_num_samples(equity_values) == 83);
  assert(stat_get_num_unique_samples(equity_values) == 22);
  alias_method = inference_results_get_alias_method(inference_results);
  for (int i = 0; i < 100; i++) {
    assert(alias_method_sample(alias_method, prng, rack));
    assert(rack_get_total_letters(rack) == 1);
  }
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "A") || i == ld_hl_to_ml(ld, "B") ||
        i == ld_hl_to_ml(ld, "K") || i == ld_hl_to_ml(ld, "Q") ||
        i == ld_hl_to_ml(ld, "Z")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 0);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) != 0);
    }
  }
  inference_results_set_stat_for_letter(inference_results, INFERENCE_TYPE_LEAVE,
                                        letter_stat, ld_hl_to_ml(ld, "E"));
  assert(within_epsilon(stat_get_mean(letter_stat), (double)12 / 83));
  assert(within_epsilon(
      get_probability_for_random_minimum_draw(
          inference_results_get_bag_as_rack(inference_results),
          inference_results_get_target_known_unplayed_tiles(inference_results),
          ld_hl_to_ml(ld, "Q"), 1, 6),
      (double)1 / 94));
  assert(within_epsilon(
      get_probability_for_random_minimum_draw(
          inference_results_get_bag_as_rack(inference_results),
          inference_results_get_target_known_unplayed_tiles(inference_results),
          ld_hl_to_ml(ld, "B"), 1, 6),
      (double)2 / 94));

  lrl = inference_results_get_leave_rack_list(inference_results);

  assert(leave_rack_list_get_count(lrl) == 20);
  assert(leave_rack_get_leave_total_letters(leave_rack_list_get_rack(lrl, 0),
                                            ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 0),
                                     ld_hl_to_ml(ld, "E"), ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 1),
                                     ld_hl_to_ml(ld, "I"), ld) == 1);

  // Both game racks should be empty
  assert(rack_get_total_letters(player0_rack) == 0);
  assert(rack_get_total_letters(player1_rack) == 0);

  if (use_game_history) {
    load_game_history_with_gcg_string(config, gcg_string_header,
                                      ">Tim: MUZAK 8H MUZAK +50 50");
    status = infer_for_test_with_history(config, inference_results, 1, "");
  } else {
    status = infer_for_test(&ctx, config, 0, 50, 0, "MUZAK", "", "",
                            inference_results);
  }

  assert(status == ERROR_STATUS_SUCCESS);
  alias_method = inference_results_get_alias_method(inference_results);
  for (int i = 0; i < 100; i++) {
    assert(alias_method_sample(alias_method, prng, rack));
    assert(rack_get_total_letters(rack) == 2);
  }
  // Can't have B or Y because of ZAMBUK and MUZAKY
  // Can't have K or Z because there are none in the bag
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "B") || i == ld_hl_to_ml(ld, "K") ||
        i == ld_hl_to_ml(ld, "Y") || i == ld_hl_to_ml(ld, "Z")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) != 0);
    }
  }
  assert(within_epsilon(
      get_probability_for_random_minimum_draw(
          inference_results_get_bag_as_rack(inference_results),
          inference_results_get_target_known_unplayed_tiles(inference_results),
          ld_hl_to_ml(ld, "B"), 2, 5),
      (double)1 / choose(95, 2)));
  // Both game racks should be empty
  assert(rack_get_total_letters(player0_rack) == 0);
  assert(rack_get_total_letters(player1_rack) == 0);

  // Check that inference works with nontarget known rack
  if (use_game_history) {
    load_game_history_with_gcg_string(config, gcg_string_header,
                                      ">Tim: MUZAK 8H MUZAK +50 50");
    status = infer_for_test_with_history(config, inference_results, 1, "SSSS");
  } else {
    load_and_exec_config_or_die(config, "r SSSS");
    status = infer_for_test(&ctx, config, 0, 50, 0, "MUZAK", "", "SSSS",
                            inference_results);
  }

  assert(status == ERROR_STATUS_SUCCESS);
  alias_method = inference_results_get_alias_method(inference_results);
  for (int i = 0; i < 100; i++) {
    assert(alias_method_sample(alias_method, prng, rack));
    assert(rack_get_total_letters(rack) == 2);
  }
  // Can't have B or Y because of ZAMBUK and MUZAKY
  // Can't have K or Z because there are none in the bag
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "B") || i == ld_hl_to_ml(ld, "K") ||
        i == ld_hl_to_ml(ld, "Y") || i == ld_hl_to_ml(ld, "Z") ||
        i == ld_hl_to_ml(ld, "S")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) != 0);
    }
  }
  assert(within_epsilon(
      get_probability_for_random_minimum_draw(
          inference_results_get_bag_as_rack(inference_results),
          inference_results_get_target_known_unplayed_tiles(inference_results),
          ld_hl_to_ml(ld, "B"), 2, 5),
      (double)1 / choose(91, 2)));

  load_cgp_or_die(game, VS_JEREMY_WITH_P2_RACK);
  // Score doesn't matter since the bag
  // is empty and the inference_results should just be
  // the remaining tiles exactly. Since the played
  // tiles contain an E, the inferred leave should not
  // contain an E.
  load_and_exec_config_or_die(config, "set -ima 10000");
  if (use_game_history) {
    load_game_history_with_gcg(config, "vs_jeremy");
    status = infer_for_test_with_history(
        config, inference_results,
        game_history_get_num_events(config_get_game_history(config)), "");
  } else {
    status = infer_for_test(&ctx, config, 0, 32, 0, "DEW??", "", "AHIILR",
                            inference_results);
  }
  assert(status == ERROR_STATUS_SUCCESS);
  // Refetch equity values because the underlying
  // inference_results results were recreated
  equity_values = inference_results_get_equity_values(inference_results,
                                                      INFERENCE_TYPE_LEAVE);
  assert(stat_get_num_samples(equity_values) == 1);
  assert(stat_get_num_unique_samples(equity_values) == 1);
  rack_set_to_string(ld, rack, "DS");
  assert(double_to_equity(stat_get_mean(equity_values)) ==
         klv_get_leave_value(klv, rack));
  alias_method = inference_results_get_alias_method(inference_results);
  for (int i = 0; i < 100; i++) {
    assert(alias_method_sample(alias_method, prng, rack));
    assert(rack_get_total_letters(rack) == 2);
    assert(rack_get_letter(rack, ld_hl_to_ml(ld, "D")) == 1);
    assert(rack_get_letter(rack, ld_hl_to_ml(ld, "S")) == 1);
  }
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "D") || i == ld_hl_to_ml(ld, "S")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 1);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
    }
  }
  game_reset(game);

  if (use_game_history) {
    // Test that using the game history works for an event in the middle of the
    // game history
    load_and_exec_config_or_die(config, "set -ima 0");
    load_game_history_with_gcg(config, "vs_jeremy");
    status = infer_for_test_with_history(config, inference_results, 11, "");
    assert(status == ERROR_STATUS_SUCCESS);
    assert(stat_get_num_samples(equity_values) == 7);
    assert(stat_get_num_unique_samples(equity_values) == 4);
    alias_method = inference_results_get_alias_method(inference_results);
    const char *possible_leave_strs[] = {"E", "O", "P", "U"};
    const int num_possible_leave_strs =
        sizeof(possible_leave_strs) / sizeof(possible_leave_strs[0]);
    for (int i = 0; i < 100; i++) {
      assert(alias_method_sample(alias_method, prng, rack));
      assert(rack_get_total_letters(rack) == 1);
      bool has_letter = false;
      for (int j = 0; j < num_possible_leave_strs; j++) {
        has_letter =
            has_letter ||
            rack_get_letter(rack, ld_hl_to_ml(ld, possible_leave_strs[j])) == 1;
      }
      assert(has_letter);
    }
    game_reset(game);
  }

  load_and_exec_config_or_die(config, "set -numplays 100 -ima 0");
  if (use_game_history) {
    load_game_history_with_gcg_string(config, gcg_string_header,
                                      ">Tim: ERNT 8G RENT +8 8");
    status = infer_for_test_with_history(config, inference_results, 1, "");
  } else {
    status = infer_for_test(&ctx, config, 0, 8, 0, "ENRT", "", "",
                            inference_results);
  }

  assert(status == ERROR_STATUS_SUCCESS);
  // There are only 3 racks for which playing RENT for 8 on the opening is
  // top equity:
  // 1) ?ENNRRT keeping ?NR = 2 * 5 * 5  = 50 possible draws
  // 2) EENRRTT keeping ERT = 11 * 5 * 5 = 275 possible draws
  // 3) ENNRRTT keeping NRT = 5 * 5 * 5  = 125 possible draws which sums to 450
  // total draws. We use this case to easily check that the combinatorial math
  // is correct.
  // Refetch equity values because the underlying inference_results
  // results were recreated
  equity_values = inference_results_get_equity_values(inference_results,
                                                      INFERENCE_TYPE_LEAVE);
  assert(stat_get_num_samples(equity_values) == 450);
  assert(stat_get_num_unique_samples(equity_values) == 3);
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "?")) {
      // The blank was only in leave 1
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 50);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
    } else if (i == ld_hl_to_ml(ld, "E")) {
      // The E was only in leave 2
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 275);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
    } else if (i == ld_hl_to_ml(ld, "N")) {
      // The N was in leaves 1 and 3
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 175);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 2);
    } else if (i == ld_hl_to_ml(ld, "R")) {
      // The R was found in all of the leaves
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 450);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 3);
    } else if (i == ld_hl_to_ml(ld, "T")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 400);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 0);
    }
  }
  inference_results_set_stat_for_letter(inference_results, INFERENCE_TYPE_LEAVE,
                                        letter_stat, ld_hl_to_ml(ld, "E"));
  assert(within_epsilon(stat_get_mean(letter_stat), (double)275 / 450));
  assert(within_epsilon(stat_get_stdev(letter_stat), 0.48749802152178456360));
  inference_results_set_stat_for_letter(inference_results, INFERENCE_TYPE_LEAVE,
                                        letter_stat, ld_hl_to_ml(ld, "R"));
  assert(within_epsilon(stat_get_mean(letter_stat), 1));
  assert(within_epsilon(stat_get_stdev(letter_stat), 0));

  assert_equal_at_equity_resolution(stat_get_stdev(equity_values),
                                    6.53225818584641171327);

  lrl = inference_results_get_leave_rack_list(inference_results);

  assert(leave_rack_list_get_count(lrl) == 3);

  assert(leave_rack_get_leave_total_letters(leave_rack_list_get_rack(lrl, 0),
                                            ld) == 3);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 0),
                                     ld_hl_to_ml(ld, "E"), ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 0),
                                     ld_hl_to_ml(ld, "R"), ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 0),
                                     ld_hl_to_ml(ld, "T"), ld) == 1);

  assert(leave_rack_get_leave_total_letters(leave_rack_list_get_rack(lrl, 1),
                                            ld) == 3);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 1),
                                     ld_hl_to_ml(ld, "N"), ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 1),
                                     ld_hl_to_ml(ld, "R"), ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 1),
                                     ld_hl_to_ml(ld, "T"), ld) == 1);

  assert(leave_rack_get_leave_total_letters(leave_rack_list_get_rack(lrl, 2),
                                            ld) == 3);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 2),
                                     ld_hl_to_ml(ld, "N"), ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 2),
                                     ld_hl_to_ml(ld, "R"), ld) == 1);
  assert(leave_rack_get_leave_letter(leave_rack_list_get_rack(lrl, 2),
                                     BLANK_MACHINE_LETTER, ld) == 1);

  // Contrive an impossible situation to easily test
  // more combinatorics
  load_cgp_or_die(game, OOPSYCHOLOGY_CGP);

  // Empty the bag
  while (!bag_is_empty(bag)) {
    bag_draw_random_letter(bag, 0);
  }

  bag_add_letter(bag, ld_hl_to_ml(ld, "I"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "I"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "I"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "I"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "I"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "I"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "I"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "E"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "E"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "E"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "E"), 0);
  bag_add_letter(bag, ld_hl_to_ml(ld, "Z"), 0);

  // Z(OOPSYCHOLOGY) is over 100 points so keeping the Z will never be
  // inferred
  // for plays scoring 50.
  load_and_exec_config_or_die(config, "set -ima 0");
  status =
      infer_for_test(&ctx, config, 0, 50, 0, "IIII", "", "", inference_results);
  assert(status == ERROR_STATUS_SUCCESS);
  // There are only 4 racks for which not playing Z(OOPSYCHOLOGY) is
  // correct:
  // EEEIIII = 4 possible draws for E = 4 total
  // EEIIIII = 6 possible draws for the Es * 3 possible draws for the Is =
  // 18
  // total EIIIIII = 4 possible draws for E = 4  * 3 possible draws for the
  // Is =
  // 12 IIIIIII = 1 possible draw for the Is = 1 For a total of 35
  // possible draws
  // Refetch equity values because the underlying
  // inference_results results were recreated
  equity_values = inference_results_get_equity_values(inference_results,
                                                      INFERENCE_TYPE_LEAVE);
  assert(stat_get_num_samples(equity_values) == 35);
  assert(stat_get_num_unique_samples(equity_values) == 4);
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "E")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 12);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 1,
                 INFERENCE_SUBTOTAL_DRAW) == 34);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 1,
                 INFERENCE_SUBTOTAL_LEAVE) == 3);

      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 2,
                                            INFERENCE_SUBTOTAL_DRAW) == 18);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 2,
                 INFERENCE_SUBTOTAL_DRAW) == 22);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 2,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 2,
                 INFERENCE_SUBTOTAL_LEAVE) == 2);

      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 3,
                                            INFERENCE_SUBTOTAL_DRAW) == 4);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 3,
                 INFERENCE_SUBTOTAL_DRAW) == 4);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 3,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 3,
                 INFERENCE_SUBTOTAL_LEAVE) == 1);
    } else if (i == ld_hl_to_ml(ld, "I")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 18);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 1,
                 INFERENCE_SUBTOTAL_DRAW) == 31);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 1,
                 INFERENCE_SUBTOTAL_LEAVE) == 3);

      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 2,
                                            INFERENCE_SUBTOTAL_DRAW) == 12);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 2,
                 INFERENCE_SUBTOTAL_DRAW) == 13);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 2,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 2,
                 INFERENCE_SUBTOTAL_LEAVE) == 2);

      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 3,
                                            INFERENCE_SUBTOTAL_DRAW) == 1);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 3,
                 INFERENCE_SUBTOTAL_DRAW) == 1);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 3,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 3,
                 INFERENCE_SUBTOTAL_LEAVE) == 1);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 1,
                 INFERENCE_SUBTOTAL_DRAW) == 0);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 0);
      assert(inference_results_get_subtotal_sum_with_minimum(
                 inference_results, INFERENCE_TYPE_LEAVE, i, 1,
                 INFERENCE_SUBTOTAL_LEAVE) == 0);
    }
  }
  assert(within_epsilon(
      get_probability_for_random_minimum_draw(
          inference_results_get_bag_as_rack(inference_results),
          inference_results_get_target_known_unplayed_tiles(inference_results),
          ld_hl_to_ml(ld, "E"), 3, 4),
      (double)4 / choose(8, 3)));
  game_reset(game);

  // Check that the equity margin works
  load_and_exec_config_or_die(config, "set -ima 5");
  if (use_game_history) {
    load_game_history_with_gcg_string(config, gcg_string_header,
                                      ">Tim: MUZAKY 8H MUZAKY +58 58");
    status = infer_for_test_with_history(config, inference_results, 1, "");
  } else {
    status = infer_for_test(&ctx, config, 0, 58, 0, "MUZAKY", "", "",
                            inference_results);
  }

  assert(status == ERROR_STATUS_SUCCESS);
  // Letters not possible with equity margin of 5:
  // B - ZAMBUK
  // K - none in bag
  // Q - QUAKY
  // Z - none in bag
  // Letters now possible because of the additional 5 equity buffer:
  // A - YAKUZA
  // 2 Bs and 1 Q with 6 played tiles is 100 - (2 + 1 + 6) = 91
  // Refetch equity values because the underlying
  // inference_results results were recreated
  equity_values = inference_results_get_equity_values(inference_results,
                                                      INFERENCE_TYPE_LEAVE);
  assert(stat_get_num_samples(equity_values) == 91);
  // All letters except the 4 described above are possible, so 27 - 4 = 23
  assert(stat_get_num_unique_samples(equity_values) == 23);
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "B") || i == ld_hl_to_ml(ld, "K") ||
        i == ld_hl_to_ml(ld, "Q") || i == ld_hl_to_ml(ld, "Z")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) != 0);
    }
  }

  // Test partial leaves
  // play GRIND with partial leave of ?
  // Partially known leaves that are on the player's rack
  // before the inference_results are not removed from the bag, so
  // we have to remove it here.

  load_and_exec_config_or_die(config, "set -ima 0");
  if (use_game_history) {
    StringBuilder *gcg_builder = string_builder_create();
    // The phony of IX* should make the X a known tile for the inference of
    // GRIND
    string_builder_add_string(gcg_builder, ">Tim: I? 8H Iz +2 2\n");
    string_builder_add_string(gcg_builder, ">Tim: I? -- -2 0\n");
    string_builder_add_string(gcg_builder, ">Josh: AAAAAAA -AAAAAAA +0 0\n");
    string_builder_add_string(gcg_builder, ">Tim: GRIND 8D GRIND +18 18\n");
    load_game_history_with_gcg_string(config, gcg_string_header,
                                      string_builder_peek(gcg_builder));
    string_builder_destroy(gcg_builder);
    status = infer_for_test_with_history(config, inference_results, 4, "");
  } else {
    status = infer_for_test(&ctx, config, 0, 18, 0, "GRIND", "?", "",
                            inference_results);
  }

  assert(status == ERROR_STATUS_SUCCESS);
  // If GRIND is played keeping ?, the only
  // possible other tile is an X
  // Refetch equity values because the underlying
  // inference_results results were recreated
  equity_values = inference_results_get_equity_values(inference_results,
                                                      INFERENCE_TYPE_LEAVE);
  assert(stat_get_num_samples(equity_values) == 2);
  assert(stat_get_num_unique_samples(equity_values) == 1);
  rack_set_to_string(ld, rack, "X?");
  assert(double_to_equity(stat_get_mean(equity_values)) ==
         klv_get_leave_value(klv, rack));
  for (int i = 0; i < ld_size; i++) {
    if (i == ld_hl_to_ml(ld, "?") || i == ld_hl_to_ml(ld, "X")) {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 2);
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_LEAVE) == 1);
    } else {
      assert(inference_results_get_subtotal(inference_results,
                                            INFERENCE_TYPE_LEAVE, i, 1,
                                            INFERENCE_SUBTOTAL_DRAW) == 0);
    }
  }
  game_reset(game);

  load_and_exec_config_or_die(config, "set -ima 0");
  if (use_game_history) {
    StringBuilder *gcg_builder = string_builder_create();
    // The phony of IH* should make the H a known tile for the inference of
    // RIN
    string_builder_add_string(gcg_builder, ">Tim: IH 8H IH +10 10\n");
    string_builder_add_string(gcg_builder, ">Tim: IH -- -10 0\n");
    string_builder_add_string(gcg_builder, ">Josh: AAAAAAA -AAAAAAA +0 0\n");
    string_builder_add_string(gcg_builder, ">Tim: RIN 8G RIN +6 6\n");
    load_game_history_with_gcg_string(config, gcg_string_header,
                                      string_builder_peek(gcg_builder));
    string_builder_destroy(gcg_builder);
    status = infer_for_test_with_history(config, inference_results, 4, "");
  } else {
    status = infer_for_test(&ctx, config, 0, 6, 0, "RIN", "H", "",
                            inference_results);
  }

  // If the player opens with RIN for 6 keeping an H, there are only 3
  // possible racks where this would be correct:
  // 1) ?HIINRR keeping ?HIR = 2 * 2 * 8 * 5 = 160
  // 2) ?HINNRR keeping ?HNR = 2 * 2 * 5 * 5 = 100
  // 3) HIINNRR keeping HINR = 2 * 8 * 5 * 5 = 400
  // For a total of 660 possible draws
  assert(status == ERROR_STATUS_SUCCESS);
  // Refetch equity values because the underlying
  // inference_results results were recreated
  equity_values = inference_results_get_equity_values(inference_results,
                                                      INFERENCE_TYPE_LEAVE);
  assert(stat_get_num_samples(equity_values) == 660);
  assert(stat_get_num_unique_samples(equity_values) == 3);
  rack_set_to_string(ld, rack, "?HIR");
  const double bhir_value = equity_to_double(klv_get_leave_value(klv, rack));
  const double bhir_prop_value = bhir_value * 160;
  rack_set_to_string(ld, rack, "?HNR");
  const double bhnr_value = equity_to_double(klv_get_leave_value(klv, rack));
  const double bhnr_prop_value = bhnr_value * 100;
  rack_set_to_string(ld, rack, "HINR");
  const double hirn_value = equity_to_double(klv_get_leave_value(klv, rack));
  const double hirn_prop_value = hirn_value * 400;
  const double mean_rin_leave_value =
      (bhir_prop_value + bhnr_prop_value + hirn_prop_value) / 660;
  assert_equal_at_equity_resolution(stat_get_mean(equity_values),
                                    mean_rin_leave_value);

  // Test exchanges

  rack_reset(rack);
  load_and_exec_config_or_die(config, "set -ima 0");
  if (use_game_history) {
    GameHistory *game_history = config_get_game_history(config);
    test_parse_gcg("exchange_with_seven_in_bag", config, game_history);
    status = infer_for_test_with_history(
        config, inference_results,
        game_history_get_num_events(config_get_game_history(config)), "");
    assert(status == ERROR_STATUS_SUCCESS);
    assert(stat_get_num_samples(equity_values) == 10);
    assert(stat_get_num_unique_samples(equity_values) == 8);
    // Keeping any one of H, N, or R is valid
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_LEAVE, ld_hl_to_ml(ld, "H"), 1,
               INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_LEAVE, ld_hl_to_ml(ld, "N"), 1,
               INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_LEAVE, ld_hl_to_ml(ld, "R"), 1,
               INFERENCE_SUBTOTAL_DRAW) != 0);
  } else {
    load_cgp_or_die(game, VS_JEREMY);
    // Take out good letters and throw in bad ones to force certain
    // racks to have exchange as the best play
    bag_draw_letter(bag, ld_hl_to_ml(ld, "?"), 0);
    bag_draw_letter(bag, ld_hl_to_ml(ld, "?"), 0);
    bag_draw_letter(bag, ld_hl_to_ml(ld, "E"), 0);
    bag_draw_letter(bag, ld_hl_to_ml(ld, "A"), 0);

    bag_add_letter(bag, ld_hl_to_ml(ld, "Q"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "W"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "W"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "V"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "V"), 0);
    // With 14 unseen tiles both racks would hold all of them, leaving no bag
    // to exchange with. These 7 leave 7 in the bag.
    bag_add_letter(bag, ld_hl_to_ml(ld, "D"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "H"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "L"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "R"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "S"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "V"), 0);
    bag_add_letter(bag, ld_hl_to_ml(ld, "W"), 0);

    status =
        infer_for_test(&ctx, config, 0, 0, 6, "", "", "", inference_results);

    assert(status == ERROR_STATUS_SUCCESS);
    // Keeping any one of D, H, R, or S is valid
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_LEAVE, ld_hl_to_ml(ld, "D"), 1,
               INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_LEAVE, ld_hl_to_ml(ld, "H"), 1,
               INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_LEAVE, ld_hl_to_ml(ld, "R"), 1,
               INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_LEAVE, ld_hl_to_ml(ld, "S"), 1,
               INFERENCE_SUBTOTAL_DRAW) != 0);

    // There are exchanges where throwing back at least one
    // of these is correct
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_EXCHANGED,
               ld_hl_to_ml(ld, "D"), 1, INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_EXCHANGED,
               ld_hl_to_ml(ld, "L"), 1, INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_EXCHANGED,
               ld_hl_to_ml(ld, "Q"), 1, INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_EXCHANGED,
               ld_hl_to_ml(ld, "V"), 1, INFERENCE_SUBTOTAL_DRAW) != 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_EXCHANGED,
               ld_hl_to_ml(ld, "W"), 1, INFERENCE_SUBTOTAL_DRAW) != 0);

    // Exchanges with the I are never correct
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_LEAVE, ld_hl_to_ml(ld, "I"), 1,
               INFERENCE_SUBTOTAL_DRAW) == 0);
    assert(inference_results_get_subtotal(
               inference_results, INFERENCE_TYPE_EXCHANGED,
               ld_hl_to_ml(ld, "I"), 1, INFERENCE_SUBTOTAL_DRAW) == 0);
  }

  inference_ctx_destroy(ctx);

  stat_destroy(letter_stat);
  rack_destroy(rack);
  inference_results_destroy(inference_results);
  prng_destroy(prng);
  config_destroy(config);
}

// Infers an exchange of num_exch tiles by the player on turn, who is the
// target, from a rack the observer knows in full, so that exactly one rack is
// evaluated. Returns whether the inference accepted that rack.
static bool infer_known_rack_exchange(const Config *config,
                                      const char *rack_str, int num_exch,
                                      bool use_cutoff,
                                      InferenceResults *inference_results) {
  const LetterDistribution *ld = config_get_ld(config);
  const int ld_size = ld_get_size(ld);
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  rack_set_to_string(ld, &target_known_rack, rack_str);
  Rack nontarget_known_rack;
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);
  ErrorStack *error_stack = error_stack_create();
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  config_infer(
      config, false, game_get_player_on_turn_index(config_get_game(config)), 0,
      num_exch, &target_played_tiles, &target_known_rack, &nontarget_known_rack,
      use_cutoff, inference_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return stat_get_num_samples(inference_results_get_equity_values(
             inference_results, INFERENCE_TYPE_RACK)) > 0;
}

static void assert_known_rack_exchange_accepted(const Config *config,
                                                const char *rack_str,
                                                int num_exch, bool expected) {
  InferenceResults *inference_results = inference_results_create(NULL);
  for (int cutoff_idx = 0; cutoff_idx < 2; cutoff_idx++) {
    const bool use_cutoff = cutoff_idx == 1;
    const bool accepted = infer_known_rack_exchange(
        config, rack_str, num_exch, use_cutoff, inference_results);
    if (accepted != expected) {
      printf("exchange of %d from %s: expected %s, got %s (cutoff %s)\n",
             num_exch, rack_str, expected ? "accepted" : "rejected",
             accepted ? "accepted" : "rejected", use_cutoff ? "on" : "off");
      assert(0);
    }
  }
  inference_results_destroy(inference_results);
}

// An exchange of N tiles is consistent with a rack when no move beats the
// rack's best exchange of N tiles by more than the inference margin, the
// same test a tile placement's equity gets. The equities below are from the
// test CSW21 leaves on an empty board, with the best exchange of 5 keeping
// the blanks (37.559 points).
void test_infer_exchange_margin(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 1 -threads 1 -ima 5");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);

  // The exchange is itself the best move.
  assert_known_rack_exchange_accepted(config, "BBJVW??", 5, true);
  // A play (41.429) beats the exchange by 3.870, inside the margin.
  assert_known_rack_exchange_accepted(config, "BFNTT??", 5, true);
  // A play (43.753) beats the exchange by 6.194, outside the margin.
  assert_known_rack_exchange_accepted(config, "GNRRR??", 5, false);
  // An exchange of another size (37.753) and a play (39.397) both beat the
  // exchange of 5, the play by 1.838: exchanges of other sizes are ordinary
  // moves, so this is inside the margin.
  assert_known_rack_exchange_accepted(config, "BLNRV??", 5, true);

  load_and_exec_config_or_die(config, "set -ima 3");
  assert_known_rack_exchange_accepted(config, "BFNTT??", 5, false);
  assert_known_rack_exchange_accepted(config, "BLNRV??", 5, true);

  load_and_exec_config_or_die(config, "set -ima 0");
  assert_known_rack_exchange_accepted(config, "BBJVW??", 5, true);
  assert_known_rack_exchange_accepted(config, "BLNRV??", 5, false);

  // An accepted rack records the leave and exchanged tiles of its best
  // exchange of 5, even though a play is its best move.
  load_and_exec_config_or_die(config, "set -ima 5");
  const LetterDistribution *ld = config_get_ld(config);
  InferenceResults *inference_results = inference_results_create(NULL);
  assert(
      infer_known_rack_exchange(config, "BFNTT??", 5, true, inference_results));
  assert(inference_results_get_subtotal(inference_results, INFERENCE_TYPE_LEAVE,
                                        BLANK_MACHINE_LETTER, 2,
                                        INFERENCE_SUBTOTAL_LEAVE) == 1);
  assert(inference_results_get_subtotal(
             inference_results, INFERENCE_TYPE_EXCHANGED, ld_hl_to_ml(ld, "T"),
             2, INFERENCE_SUBTOTAL_LEAVE) == 1);
  assert(inference_results_get_subtotal(
             inference_results, INFERENCE_TYPE_EXCHANGED, ld_hl_to_ml(ld, "B"),
             1, INFERENCE_SUBTOTAL_LEAVE) == 1);
  inference_results_destroy(inference_results);
  config_destroy(config);
}

// The alias method of an exchange inference holds, with each rack kept, the
// tiles that exchange threw back. Its items, counted by the letters of the
// tiles kept, of the tiles thrown back and of both together, give the draws
// the inference recorded for the leaves, the exchanged tiles and the racks.
// The alias method of any other inference holds no exchanged tiles.
static void
assert_alias_method_exchanges_match_subtotals(const InferenceResults *results) {
  const AliasMethod *alias_method = inference_results_get_alias_method(results);
  const int num_exch =
      inference_results_get_target_number_of_tiles_exchanged(results);
  if (num_exch == 0) {
    assert(!alias_method_has_exchanged_racks(alias_method));
    return;
  }
  if (alias_method->num_items == 0) {
    // No rack was accepted, or none with a representable weight, which
    // empties the table.
    return;
  }
  assert(alias_method_has_exchanged_racks(alias_method));
  const int ld_size =
      rack_get_dist_size(inference_results_get_bag_as_rack(results));
  uint64_t draws[NUMBER_OF_INFER_TYPES][MAX_ALPHABET_SIZE][RACK_SIZE + 1];
  memset(draws, 0, sizeof(draws));
  Rack kept;
  Rack exchanged;
  rack_set_dist_size_and_reset(&kept, ld_size);
  rack_set_dist_size_and_reset(&exchanged, ld_size);
  for (uint32_t item_idx = 0; item_idx < alias_method->num_items; item_idx++) {
    const AliasMethodItem *item = &alias_method->items[item_idx];
    rack_decode(&item->rack, &kept);
    rack_decode(&alias_method->exchanged_racks[item_idx], &exchanged);
    assert(rack_get_total_letters(&exchanged) == num_exch);
    for (int ml = 0; ml < ld_size; ml++) {
      const int num_kept = rack_get_letter(&kept, ml);
      const int num_exchanged = rack_get_letter(&exchanged, ml);
      draws[INFERENCE_TYPE_LEAVE][ml][num_kept] += item->count;
      draws[INFERENCE_TYPE_EXCHANGED][ml][num_exchanged] += item->count;
      draws[INFERENCE_TYPE_RACK][ml][num_kept + num_exchanged] += item->count;
    }
  }
  for (int infer_type_idx = 0; infer_type_idx < NUMBER_OF_INFER_TYPES;
       infer_type_idx++) {
    for (int ml = 0; ml < ld_size; ml++) {
      for (int num_letters = 1; num_letters <= RACK_SIZE; num_letters++) {
        assert(draws[infer_type_idx][ml][num_letters] ==
               inference_results_get_subtotal(
                   results, (inference_stat_t)infer_type_idx, ml, num_letters,
                   INFERENCE_SUBTOTAL_DRAW));
      }
    }
  }
}

// Runs the same inference with and without the cutoff optimization, asserts
// that they record the same racks, and returns how many racks were accepted.
static uint64_t
assert_infer_cutoff_matches(const Config *config, bool use_game_history,
                            int num_exch, const char *target_known_rack_str,
                            const char *nontarget_known_rack_str) {
  const LetterDistribution *ld = config_get_ld(config);
  const int ld_size = ld_get_size(ld);
  InferenceResults *results[2] = {inference_results_create(NULL),
                                  inference_results_create(NULL)};
  for (int cutoff_idx = 0; cutoff_idx < 2; cutoff_idx++) {
    Rack target_played_tiles;
    rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
    Rack target_known_rack;
    rack_set_dist_size_and_reset(&target_known_rack, ld_size);
    rack_set_to_string(ld, &target_known_rack, target_known_rack_str);
    Rack nontarget_known_rack;
    rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);
    rack_set_to_string(ld, &nontarget_known_rack, nontarget_known_rack_str);
    ErrorStack *error_stack = error_stack_create();
    thread_control_set_status(config_get_thread_control(config),
                              THREAD_CONTROL_STATUS_STARTED);
    config_infer(config, use_game_history,
                 game_get_player_on_turn_index(config_get_game(config)), 0,
                 num_exch, &target_played_tiles, &target_known_rack,
                 &nontarget_known_rack, cutoff_idx == 1, results[cutoff_idx],
                 error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_print_and_reset(error_stack);
      assert(0);
    }
    error_stack_destroy(error_stack);
  }
  assert_inference_results_equal(results[0], results[1], ld_size);
  assert_alias_method_exchanges_match_subtotals(results[0]);
  assert_alias_method_exchanges_match_subtotals(results[1]);
  const uint64_t num_accepted_racks = stat_get_num_unique_samples(
      inference_results_get_equity_values(results[0], INFERENCE_TYPE_RACK));
  const uint64_t num_accepted_leaves = stat_get_num_unique_samples(
      inference_results_get_equity_values(results[0], INFERENCE_TYPE_LEAVE));
  const uint64_t num_accepted =
      num_accepted_racks > 0 ? num_accepted_racks : num_accepted_leaves;
  inference_results_destroy(results[0]);
  inference_results_destroy(results[1]);
  return num_accepted;
}

// The cutoff optimization only changes how fast inference finds out whether
// a move beats the target's by more than the margin, never the answer: for
// every exchange size, with and without a margin, from explicit arguments
// and from the game history.
void test_infer_exchange_cutoff_matches(void) {
  // The player on turn has ILOOPQR and 14 tiles are unseen to them, the
  // fewest that still allow inferring an exchange.
  const char *cgp_14_unseen =
      "cgp 2CHIGOE3T3/3O6NAE2/3M6END2/2AY6UG1G1/2B7MO1L1/1VODKA5i1OD/"
      "2R2TANNERS1RE/OUTA2ZA3T1IF/2I1CRoWDIE2A1/2V6FEEBS1/1NEWISHLY1LEA2/"
      "JA13/15/15/15 ILOOPQR/EEINTTX 0/0 0 -lex CSW21;";
  const char *margins[] = {"5 -inftemp 0", "0 -inftemp 0", "5 -inftemp 2",
                           "5 -inftemp 0.001", NULL};
  uint64_t num_accepted = 0;
  for (int margin_idx = 0; margins[margin_idx]; margin_idx++) {
    char *settings = get_formatted_string(
        "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
        "-numplays 1 -threads 2 -ima %s",
        margins[margin_idx]);
    for (int num_exch = 1; num_exch <= RACK_SIZE; num_exch++) {
      // A new config for each exchange starts a new game history.
      Config *config = config_create_or_die(settings);
      load_and_exec_config_or_die(config, cgp_14_unseen);
      num_accepted +=
          assert_infer_cutoff_matches(config, false, num_exch, "", "EEINTTX");
      // On an empty board, with four of the target's tiles known so that
      // only three are enumerated: a good leave and a bad one.
      load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
      num_accepted +=
          assert_infer_cutoff_matches(config, false, num_exch, "EIRS", "");
      num_accepted +=
          assert_infer_cutoff_matches(config, false, num_exch, "UVVW", "");
      // The same, inferred from the game history.
      load_and_exec_config_or_die(config, "r EUVVWIR");
      char *exchange_cmd =
          get_formatted_string("com ex %.*s", num_exch, "UVVWIRE");
      load_and_exec_config_or_die(config, exchange_cmd);
      free(exchange_cmd);
      num_accepted += assert_infer_cutoff_matches(config, true, 0, "EIRS", "");
      num_accepted += assert_infer_cutoff_matches(config, true, 0, "UVVW", "");
      config_destroy(config);
    }
    // A whole game's history ending in an exchange of 6.
    Config *config = config_create_or_die(settings);
    free(settings);
    load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
    assert(test_parse_gcg("exchange_with_seven_in_bag", config,
                          config_get_game_history(config)) ==
           ERROR_STATUS_SUCCESS);
    game_play_to_end_or_die(config_get_game_history(config),
                            config_get_game(config));
    num_accepted += assert_infer_cutoff_matches(config, true, 0, "", "");
    config_destroy(config);
  }
  // The comparisons above mean something only if racks were accepted.
  assert(num_accepted > 0);
}

// Asserts that two inferences of the same position counted the same leaves.
// The leave list's ties on draws and the low bits of the means may come out
// in a different order with more than one thread, so those are compared by
// draws and within epsilon.
static void
assert_inference_results_count_the_same(InferenceResults *results,
                                        InferenceResults *expected) {
  const int ld_size =
      rack_get_dist_size(inference_results_get_bag_as_rack(expected));
  assert_inference_results_equal(results, expected, ld_size);
  for (int infer_type_idx = 0; infer_type_idx < NUMBER_OF_INFER_TYPES;
       infer_type_idx++) {
    const Stat *stat = inference_results_get_equity_values(
        results, (inference_stat_t)infer_type_idx);
    const Stat *expected_stat = inference_results_get_equity_values(
        expected, (inference_stat_t)infer_type_idx);
    assert(stat_get_num_samples(stat) == stat_get_num_samples(expected_stat));
    assert(stat_get_num_unique_samples(stat) ==
           stat_get_num_unique_samples(expected_stat));
    assert(within_epsilon(stat_get_mean(stat), stat_get_mean(expected_stat)));
    for (int ml = 0; ml < ld_size; ml++) {
      for (int num_letters = 1; num_letters <= RACK_SIZE; num_letters++) {
        for (int subtotal_idx = 0; subtotal_idx < NUMBER_OF_INFERENCE_SUBTOTALS;
             subtotal_idx++) {
          assert(inference_results_get_subtotal(
                     results, (inference_stat_t)infer_type_idx, ml, num_letters,
                     (inference_subtotal_t)subtotal_idx) ==
                 inference_results_get_subtotal(
                     expected, (inference_stat_t)infer_type_idx, ml,
                     num_letters, (inference_subtotal_t)subtotal_idx));
        }
      }
    }
  }

  // The alias method's items are sorted before its tables are built, so the
  // tables a simulation samples from are identical, and so are the tiles
  // each item of an exchange inference threw back.
  const AliasMethod *alias_method = inference_results_get_alias_method(results);
  const AliasMethod *expected_alias_method =
      inference_results_get_alias_method(expected);
  assert(alias_method->num_items == expected_alias_method->num_items);
  assert(alias_method->total_item_count ==
         expected_alias_method->total_item_count);
  const bool has_exchanged_racks =
      alias_method_has_exchanged_racks(alias_method);
  assert(has_exchanged_racks ==
         alias_method_has_exchanged_racks(expected_alias_method));
  assert(
      has_exchanged_racks ==
      (inference_results_get_target_number_of_tiles_exchanged(expected) > 0));
  for (uint32_t item_idx = 0; item_idx < alias_method->num_items; item_idx++) {
    const AliasMethodItem *item = &alias_method->items[item_idx];
    const AliasMethodItem *expected_item =
        &expected_alias_method->items[item_idx];
    assert(memcmp(&item->rack, &expected_item->rack, sizeof(item->rack)) == 0);
    assert(item->count == expected_item->count);
    assert(item->alias == expected_item->alias);
    assert(item->probability == expected_item->probability);
    if (has_exchanged_racks) {
      assert(memcmp(&alias_method->exchanged_racks[item_idx],
                    &expected_alias_method->exchanged_racks[item_idx],
                    sizeof(EncodedRack)) == 0);
    }
  }

  const LeaveRackList *lrl = inference_results_get_leave_rack_list(results);
  const LeaveRackList *expected_lrl =
      inference_results_get_leave_rack_list(expected);
  assert(leave_rack_list_get_count(lrl) ==
         leave_rack_list_get_count(expected_lrl));
  for (int rack_idx = 0; rack_idx < leave_rack_list_get_count(lrl);
       rack_idx++) {
    assert(
        leave_rack_get_draws(leave_rack_list_get_rack(lrl, rack_idx)) ==
        leave_rack_get_draws(leave_rack_list_get_rack(expected_lrl, rack_idx)));
  }
}

static Config *create_config_for_threads_test(const int num_threads) {
  char *config_settings_str = get_formatted_string(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 "
      "all -numplays 20 -threads %d",
      num_threads);
  Config *config = config_create_or_die(config_settings_str);
  free(config_settings_str);
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  return config;
}

// Infers a tile placement with three unknown tiles (a few thousand possible
// leaves) or an exchange with three unknown tiles.
static void infer_for_threads_test(InferenceCtx **ctx, const Config *config,
                                   const bool exchange,
                                   InferenceResults *results) {
  error_code_t status;
  if (exchange) {
    status = infer_for_test(ctx, config, 0, 0, 3, "", "EIQU", "", results);
  } else {
    status = infer_for_test(ctx, config, 0, 20, 0, "HUJA", "", "", results);
  }
  assert(status == ERROR_STATUS_SUCCESS);
}

// The census path does not generate moves once per possible rack, so the
// contribution count's lower bound leaves inference out; the per-rack path
// still counts one generation per rack on every worker. This placement leaves
// three unknown tiles, which take the per-rack path.
static void test_infer_movegen_accounting(void) {
  const int thread_counts[] = {1, 3};
  const int number_of_thread_counts =
      (int)(sizeof(thread_counts) / sizeof(thread_counts[0]));
  for (int thread_count_idx = 0; thread_count_idx < number_of_thread_counts;
       thread_count_idx++) {
    Config *config =
        create_config_for_threads_test(thread_counts[thread_count_idx]);
    InferenceResults *results = inference_results_create(NULL);
    gen_start_counting_movegens();
    const uint64_t before = gen_get_movegen_count();
    infer_for_threads_test(NULL, config, false, results);
    const uint64_t movegens = gen_get_movegen_count() - before;
    gen_stop_counting_movegens();
    const AliasMethod *alias_method =
        inference_results_get_alias_method(results);
    assert(alias_method->num_items > 0);
    assert(movegens >= alias_method->num_items);
    inference_results_destroy(results);
    config_destroy(config);
  }
}

// Each possible leave is evaluated by exactly one of the workers, whichever
// claims it, so the inference counts the same leaves at any number of threads.
static void test_infer_same_results_for_any_number_of_threads(bool weighted) {
  Config *config = create_config_for_threads_test(1);
  load_and_exec_config_or_die(config, weighted ? "set -inftemp 2 -ima 10"
                                               : "set -inftemp 0");
  InferenceResults *expected_play_results = inference_results_create(NULL);
  InferenceResults *expected_exchange_results = inference_results_create(NULL);
  infer_for_threads_test(NULL, config, false, expected_play_results);
  infer_for_threads_test(NULL, config, true, expected_exchange_results);
  config_destroy(config);
  assert(stat_get_num_unique_samples(inference_results_get_equity_values(
             expected_play_results, INFERENCE_TYPE_LEAVE)) > 0);
  assert(stat_get_num_unique_samples(inference_results_get_equity_values(
             expected_exchange_results, INFERENCE_TYPE_EXCHANGED)) > 0);
  assert_alias_method_exchanges_match_subtotals(expected_exchange_results);

  const int thread_counts[] = {4, 16};
  const int num_thread_counts =
      (int)(sizeof(thread_counts) / sizeof(thread_counts[0]));
  for (int thread_count_idx = 0; thread_count_idx < num_thread_counts;
       thread_count_idx++) {
    config = create_config_for_threads_test(thread_counts[thread_count_idx]);
    load_and_exec_config_or_die(config, weighted ? "set -inftemp 2 -ima 10"
                                                 : "set -inftemp 0");
    // The second and third inferences reuse the context's workers, as
    // simulations do.
    InferenceCtx *ctx = NULL;
    InferenceResults *results = inference_results_create(NULL);
    infer_for_threads_test(&ctx, config, false, results);
    assert_inference_results_count_the_same(results, expected_play_results);
    infer_for_threads_test(&ctx, config, true, results);
    assert_inference_results_count_the_same(results, expected_exchange_results);
    infer_for_threads_test(&ctx, config, false, results);
    assert_inference_results_count_the_same(results, expected_play_results);
    inference_results_destroy(results);
    inference_ctx_destroy(ctx);
    config_destroy(config);
  }
  inference_results_destroy(expected_play_results);
  inference_results_destroy(expected_exchange_results);
}

// When 13 tiles are unseen to the observer (7 on the target's rack and 6 in
// the bag), exchanges are illegal because the bag has fewer than RACK_SIZE
// tiles. MoveGen must see those 6 bag tiles rather than 6 + tiles_to_infer,
// or it will generate phantom exchanges on clunky racks and reject the true
// leave at zero equity margin.
static void test_infer_preendgame_no_phantom_exchange(bool weighted) {
  // Swap the U on player 0's rack with an I from the 6-tile bag so player 0
  // holds IILOOQR (Q without U) and 6 tiles remain in the bag (13 unseen to
  // player 1's EEINTTX).
  const char *cgp_13_unseen_q_no_u =
      "cgp 2CHIGOE3T3/3O6NAE2/3M6END2/1PAY6UG1G1/2B7MO1L1/1VODKA5i1OD/"
      "2R2TANNERS1RE/OUTA2ZA3T1IF/2I1CRoWDIE2A1/2V6FEEBS1/1NEWISHLY1LEA2/"
      "JA13/15/15/15 IILOOQR/EEINTTX 297/456 0 -lex CSW21;";
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 1 -threads 1 -ima 0");
  load_and_exec_config_or_die(config,
                              weighted ? "set -inftemp 2" : "set -inftemp 0");
  load_and_exec_config_or_die(config, cgp_13_unseen_q_no_u);

  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const int ld_size = ld_get_size(ld);
  MoveList *move_list = move_list_create(1);
  const Move *top_move = get_top_equity_move(game, move_list);
  assert(move_get_type(top_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  const Equity target_score = move_get_score(top_move);

  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  const int tiles_length = move_get_tiles_length(top_move);
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    const MachineLetter ml = move_get_tile(top_move, tile_idx);
    if (ml != PLAYED_THROUGH_MARKER) {
      rack_add_letter(&target_played_tiles, get_unblanked_machine_letter(ml));
    }
  }
  move_list_destroy(move_list);

  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  Rack nontarget_known_rack;
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);
  rack_set_to_string(ld, &nontarget_known_rack, "EEINTTX");

  InferenceResults *results[2] = {inference_results_create(NULL),
                                  inference_results_create(NULL)};
  for (int cutoff_idx = 0; cutoff_idx < 2; cutoff_idx++) {
    ErrorStack *error_stack = error_stack_create();
    thread_control_set_status(config_get_thread_control(config),
                              THREAD_CONTROL_STATUS_STARTED);
    config_infer(config, false, 0, target_score, 0, &target_played_tiles,
                 &target_known_rack, &nontarget_known_rack, cutoff_idx == 1,
                 results[cutoff_idx], error_stack);
    assert(error_stack_is_empty(error_stack));
    error_stack_destroy(error_stack);
  }
  assert_inference_results_equal(results[0], results[1], ld_size);
  assert(stat_get_num_samples(inference_results_get_equity_values(
             results[0], INFERENCE_TYPE_LEAVE)) > 0);

  inference_results_destroy(results[0]);
  inference_results_destroy(results[1]);
  config_destroy(config);
}

// Infers player 0's placement of target_played_tiles for target_score, with
// player 1's rack known, reusing *ctx's workers when it has them.
static void infer_preendgame_placement(InferenceCtx **ctx, const Config *config,
                                       Equity target_score,
                                       Rack *target_played_tiles,
                                       InferenceResults *results) {
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_get_size(ld));
  Rack nontarget_known_rack;
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_get_size(ld));
  rack_set_to_string(ld, &nontarget_known_rack, "EEINTTX");

  ErrorStack *error_stack = error_stack_create();
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  InferenceArgs args;
  infer_args_fill(
      &args, config_get_num_plays(config),
      config_get_eq_margin_inference(config), NULL, game,
      config_get_num_threads(config), 0, config_get_print_interval(config),
      config_get_thread_control(config), false, true, 0, target_score, 0,
      target_played_tiles, &target_known_rack, &nontarget_known_rack);
  infer(&args, ctx, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
}

// Inference scores the observed move without pre-endgame adjustments, so the
// moves it generates must get none either. A context reused for a second
// inference, as autoplay and analyze reuse theirs, resets its workers by
// copying the game in again, and that copy must not bring back the players'
// adjustment tables.
static void test_infer_reused_context_ignores_peg_adjust(void) {
  const char *cgp_13_unseen =
      "cgp 2CHIGOE3T3/3O6NAE2/3M6END2/1PAY6UG1G1/2B7MO1L1/1VODKA5i1OD/"
      "2R2TANNERS1RE/OUTA2ZA3T1IF/2I1CRoWDIE2A1/2V6FEEBS1/1NEWISHLY1LEA2/"
      "JA13/15/15/15 IILOOQR/EEINTTX 297/456 0 -lex CSW21;";
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 1 -threads 2 -ima 0");
  load_and_exec_config_or_die(config, cgp_13_unseen);
  Game *game = config_get_game(config);
  const int ld_size = ld_get_size(game_get_ld(game));

  MoveList *move_list = move_list_create(1);
  const Move *top_move = get_top_equity_move(game, move_list);
  assert(move_get_type(top_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  const Equity target_score = move_get_score(top_move);
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(top_move);
       tile_idx++) {
    const MachineLetter ml = move_get_tile(top_move, tile_idx);
    if (ml != PLAYED_THROUGH_MARKER) {
      rack_add_letter(&target_played_tiles, get_unblanked_machine_letter(ml));
    }
  }
  move_list_destroy(move_list);

  InferenceResults *expected = inference_results_create(NULL);
  InferenceCtx *fresh_ctx = NULL;
  infer_preendgame_placement(&fresh_ctx, config, target_score,
                             &target_played_tiles, expected);
  inference_ctx_destroy(fresh_ctx);
  assert(stat_get_num_samples(inference_results_get_equity_values(
             expected, INFERENCE_TYPE_LEAVE)) > 0);

  // 20 points for every tile left unplayed: at a 0 margin, any adjustment
  // the candidates get and the observed move does not rejects most leaves.
  Equity values[PEG_ADJUST_MAX_VALUES_LENGTH] = {0};
  for (int index = 0; index < PEG_ADJUST_MAX_VALUES_LENGTH; index++) {
    values[index] = int_to_equity(20 * index);
  }
  PegAdjust *peg_adjust = peg_adjust_create_from_values(
      "per_tile_kept", values, PEG_ADJUST_MAX_VALUES_LENGTH);
  PlayersData *players_data = config_get_players_data(config);
  for (int player_index = 0; player_index < 2; player_index++) {
    players_data_set_data(players_data, PLAYERS_DATA_TYPE_PEG_ADJUST,
                          player_index, peg_adjust);
    player_update(players_data, game_get_player(game, player_index));
  }

  InferenceCtx *ctx = NULL;
  InferenceResults *results = inference_results_create(NULL);
  for (int inference_idx = 0; inference_idx < 3; inference_idx++) {
    infer_preendgame_placement(&ctx, config, target_score, &target_played_tiles,
                               results);
    assert_inference_results_equal(results, expected, ld_size);
  }
  inference_results_destroy(results);
  inference_ctx_destroy(ctx);

  for (int player_index = 0; player_index < 2; player_index++) {
    players_data_set_data(players_data, PLAYERS_DATA_TYPE_PEG_ADJUST,
                          player_index, NULL);
    player_update(players_data, game_get_player(game, player_index));
  }
  peg_adjust_destroy(peg_adjust);
  inference_results_destroy(expected);
  config_destroy(config);
}

// On an empty board, MoveGen applies placement_adjustment (the -0.7 pt vowel
// hotspot penalty adjacent to double-letter squares) to candidate opening
// moves. When the target move itself is known (e.g. from game history or
// autoplay), evaluate_possible_leave must apply the same placement_adjustment
// to the target move's equity cutoff.
static void test_infer_opening_placement_adjustment_parity(bool weighted) {
  const char *gcg_header = "#character-encoding UTF-8\n"
                           "#player1 Tim Tim Weiss\n"
                           "#player2 Josh Josh Castellano\n";
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 1 -threads 1 -ima 0");
  load_and_exec_config_or_die(config,
                              weighted ? "set -inftemp 2" : "set -inftemp 0");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);

  // 8H RIN places I on 8I (between the 7I and 9I double-letter squares,
  // incurring -0.7 pts placement_adjustment), whereas 8G RIN places R on 8G,
  // I on 8H, and N on 8I (0 penalty) for the same 6 points and the same leave.
  // At -ima 0, 8G RIN strictly dominates 8H RIN on every rack by 0.7 pts.
  load_game_history_with_gcg_string(config, gcg_header,
                                    ">Tim: RIN 8H RIN +6 6");
  game_play_to_end_or_die(config_get_game_history(config),
                          config_get_game(config));
  assert(assert_infer_cutoff_matches(config, true, 0, "H", "") == 0);

  // With a 0.7-point margin, the penalized 8H RIN placement has the exact
  // same target_equity_cutoff as the unpenalized 8G RIN placement at -ima 0
  // and accepts the same 3 unique leaves (?HIR, ?HNR, HINR).
  load_and_exec_config_or_die(config, "set -ima 0.7");
  const uint64_t accepted_with_margin =
      assert_infer_cutoff_matches(config, true, 0, "H", "");
  assert(accepted_with_margin == 3);

  load_and_exec_config_or_die(config, "set -ima 0");
  load_game_history_with_gcg_string(config, gcg_header,
                                    ">Tim: RIN 8G RIN +6 6");
  game_play_to_end_or_die(config_get_game_history(config),
                          config_get_game(config));
  const uint64_t accepted_unpenalized =
      assert_infer_cutoff_matches(config, true, 0, "H", "");
  assert(accepted_unpenalized == accepted_with_margin);

  config_destroy(config);
}

// Independently enumerate each admitted leave's best move and verify the
// posterior against its regret, including the draw-count prior.
static void test_softmax_weights(void) {
  Config *config = create_config_for_threads_test(1);
  load_and_exec_config_or_die(config, "set -inftemp 2 -ima 10 -numplays 10000");
  assert(config_get_inference_temperature(config) == int_to_equity(2));
  assert(config_get_p1_inference_temperature(config) == int_to_equity(2));
  load_and_exec_config_or_die(config, "set -inftemp1 3 -inftemp2 4");
  assert(config_get_p1_inference_temperature(config) == int_to_equity(3));
  assert(config_get_p2_inference_temperature(config) == int_to_equity(4));
  InferenceResults *results = inference_results_create(NULL);
  infer_for_threads_test(NULL, config, false, results);
  assert(inference_results_get_temperature(results) == int_to_equity(2));
  const LeaveRackList *leaves = inference_results_get_leave_rack_list(results);
  assert(leave_rack_list_get_count(leaves) > 1);
  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  Rack played;
  rack_set_dist_size_and_reset(&played, ld_get_size(ld));
  rack_set_to_string(ld, &played, "HUJA");
  Rack leave;
  rack_set_dist_size_and_reset(&leave, ld_get_size(ld));
  MoveList *moves = move_list_create(1);
  double min_likelihood = 1;
  double max_likelihood = 0;
  for (int leave_idx = 0; leave_idx < leave_rack_list_get_count(leaves);
       leave_idx++) {
    const LeaveRack *entry = leave_rack_list_get_rack(leaves, leave_idx);
    leave_rack_get_leave(entry, &leave);
    Rack *full_rack = player_get_rack(game_get_player(game, 0));
    rack_copy(full_rack, &leave);
    rack_add(full_rack, &played);
    const Move *best = get_top_equity_move_for_inferences(
        game, moves, EQUITY_MAX_VALUE, EQUITY_MAX_VALUE);
    const Equity observed =
        int_to_equity(20) +
        klv_get_leave_value(player_get_klv(game_get_player(game, 0)), &leave);
    const double regret = fmax(0.0, (double)move_get_equity(best) - observed);
    const double likelihood =
        leave_rack_get_weight(entry) / leave_rack_get_draws(entry);
    assert(within_epsilon(likelihood, exp(-regret / int_to_equity(2))));
    min_likelihood = fmin(min_likelihood, likelihood);
    max_likelihood = fmax(max_likelihood, likelihood);
  }
  assert(min_likelihood < max_likelihood);
  move_list_destroy(moves);
  inference_results_destroy(results);
  config_destroy(config);
}

// The divergence from the draw prior as the leave list gives it. The list
// holds every rack the inference admitted when it has room for them all, each
// with its draws and its weight.
static double get_divergence_from_leave_list(const InferenceResults *results,
                                             double total_draws) {
  const LeaveRackList *leaves = inference_results_get_leave_rack_list(results);
  const int number_of_leaves = leave_rack_list_get_count(leaves);
  assert((uint32_t)number_of_leaves ==
         inference_results_get_alias_method(results)->num_items);
  double total_weight = 0.0;
  for (int leave_idx = 0; leave_idx < number_of_leaves; leave_idx++) {
    total_weight +=
        leave_rack_get_weight(leave_rack_list_get_rack(leaves, leave_idx));
  }
  double divergence = 0.0;
  for (int leave_idx = 0; leave_idx < number_of_leaves; leave_idx++) {
    const LeaveRack *entry = leave_rack_list_get_rack(leaves, leave_idx);
    const double probability = leave_rack_get_weight(entry) / total_weight;
    if (probability > 0.0) {
      divergence += probability * log(probability * total_draws /
                                      (double)leave_rack_get_draws(entry));
    }
  }
  return divergence;
}

// An exchange's leaves, each once: the draws and the weight of the leave list's
// every entry for it, that list having room for every rack, and the value the
// target's leave file gives it. A short list has the first of a long one's.
static void test_infer_exchange_leaves(void) {
  enum { MAX_LEAVES = 10000, FEW_LEAVES = 2 };
  for (int weighted = 0; weighted < 2; weighted++) {
    Config *config = create_config_for_threads_test(3);
    load_and_exec_config_or_die(
        config, weighted ? "set -inftemp 2 -ima 10 -numplays 10000"
                         : "set -inftemp 0 -ima 10 -numplays 10000");
    InferenceResults *results = inference_results_create(NULL);
    infer_for_threads_test(NULL, config, true, results);
    const LeaveRackList *list = inference_results_get_leave_rack_list(results);
    const int num_racks = leave_rack_list_get_count(list);
    assert((uint32_t)num_racks ==
           inference_results_get_alias_method(results)->num_items);
    const KLV *klv =
        player_get_klv(game_get_player(config_get_game(config), 0));
    const int ld_size = ld_get_size(config_get_ld(config));
    double total_weight = 0.0;
    for (int rack_idx = 0; rack_idx < num_racks; rack_idx++) {
      const LeaveRack *entry = leave_rack_list_get_rack(list, rack_idx);
      total_weight += leave_rack_get_weight(entry);
      Rack leave;
      rack_set_dist_size_and_reset(&leave, ld_size);
      leave_rack_get_leave(entry, &leave);
      assert(leave_rack_get_equity(entry) == klv_get_leave_value(klv, &leave));
    }

    InferredExchangeLeave *leaves =
        malloc_or_die(sizeof(InferredExchangeLeave) * MAX_LEAVES);
    uint64_t num_distinct = 0;
    const int num_leaves = inference_results_get_exchange_leaves(
        results, MAX_LEAVES, leaves, &num_distinct);
    assert(num_leaves > FEW_LEAVES && num_leaves < MAX_LEAVES);
    assert(num_distinct == (uint64_t)num_leaves);
    // Some leave was kept from several racks.
    assert(num_leaves < num_racks);
    int racks_seen = 0;
    double total_probability = 0.0;
    for (int leave_idx = 0; leave_idx < num_leaves; leave_idx++) {
      Rack leave;
      rack_set_dist_size_and_reset(&leave, ld_size);
      rack_decode(&leaves[leave_idx].leave, &leave);
      uint64_t draws = 0;
      double weight = 0.0;
      for (int rack_idx = 0; rack_idx < num_racks; rack_idx++) {
        const LeaveRack *entry = leave_rack_list_get_rack(list, rack_idx);
        Rack entry_leave;
        rack_set_dist_size_and_reset(&entry_leave, ld_size);
        leave_rack_get_leave(entry, &entry_leave);
        if (racks_are_equal(&leave, &entry_leave)) {
          draws += (uint64_t)leave_rack_get_draws(entry);
          weight += leave_rack_get_weight(entry);
          racks_seen++;
        }
      }
      assert(leaves[leave_idx].draws == draws);
      assert(
          within_epsilon(leaves[leave_idx].probability, weight / total_weight));
      assert(leave_idx == 0 || leaves[leave_idx].probability <=
                                   leaves[leave_idx - 1].probability);
      total_probability += leaves[leave_idx].probability;
    }
    // Every rack is in one leave, so no leave is listed twice.
    assert(racks_seen == num_racks);
    assert(within_epsilon(total_probability, 1.0));

    InferredExchangeLeave few_leaves[FEW_LEAVES];
    assert(inference_results_get_exchange_leaves(
               results, FEW_LEAVES, few_leaves, &num_distinct) == FEW_LEAVES);
    assert(num_distinct == (uint64_t)num_leaves);
    for (int leave_idx = 0; leave_idx < FEW_LEAVES; leave_idx++) {
      assert(memcmp(&few_leaves[leave_idx].leave, &leaves[leave_idx].leave,
                    sizeof(EncodedRack)) == 0);
    }
    free(leaves);

    // A placement has none.
    infer_for_threads_test(NULL, config, false, results);
    assert(inference_results_get_exchange_leaves(
               results, FEW_LEAVES, few_leaves, &num_distinct) == 0);
    assert(num_distinct == 0);
    inference_results_destroy(results);
    config_destroy(config);
  }
}

// The divergence of an inference from the draw prior, for a placement and for
// an exchange by a rack with known tiles: none when every rack is admitted,
// the log of the share of draws admitted under a hard margin, and what the
// racks' own weights give under softmax.
static void test_infer_divergence_from_draws(void) {
  for (int exchange = 0; exchange < 2; exchange++) {
    Config *config = create_config_for_threads_test(1);
    InferenceResults *results = inference_results_create(NULL);
    assert(inference_results_get_divergence_from_draws(results) < 0.0);

    load_and_exec_config_or_die(config,
                                "set -inftemp 0 -ima 10000 -numplays 10000");
    infer_for_threads_test(NULL, config, exchange == 1, results);
    // Every rack was admitted, so these are the draws of every rack.
    const uint64_t total_draws =
        inference_results_get_alias_method(results)->total_item_count;
    if (exchange == 0) {
      // The three tiles kept, from the 96 unseen once HUJA is played.
      assert(total_draws == choose(96, 3));
    }
    assert(within_epsilon(inference_results_get_divergence_from_draws(results),
                          0.0));

    load_and_exec_config_or_die(config, "set -ima 10");
    infer_for_threads_test(NULL, config, exchange == 1, results);
    const uint64_t admitted_draws = stat_get_num_samples(
        inference_results_get_equity_values(results, INFERENCE_TYPE_LEAVE));
    assert(admitted_draws > 0);
    assert(admitted_draws < total_draws);
    const double admitted_share_divergence =
        log((double)total_draws / (double)admitted_draws);
    const double hard_margin_divergence =
        inference_results_get_divergence_from_draws(results);
    assert(within_epsilon(hard_margin_divergence, admitted_share_divergence));
    assert(within_epsilon(
        hard_margin_divergence,
        get_divergence_from_leave_list(results, (double)total_draws)));

    load_and_exec_config_or_die(config, "set -inftemp 2");
    infer_for_threads_test(NULL, config, exchange == 1, results);
    const double softmax_divergence =
        inference_results_get_divergence_from_draws(results);
    assert(softmax_divergence > hard_margin_divergence);
    assert(within_epsilon(
        softmax_divergence,
        get_divergence_from_leave_list(results, (double)total_draws)));

    InferenceResults *duplicate = inference_results_duplicate(results);
    assert(inference_results_get_divergence_from_draws(duplicate) < 0.0);
    inference_results_destroy(duplicate);
    inference_results_destroy(results);
    config_destroy(config);
  }
}

enum {
  NUMBER_OF_CARRY_TEST_VARIANTS = 4,
  NUMBER_OF_CARRY_TEST_LEAVES = 10,
  NUMBER_OF_CARRY_VALIDITY_VARIANTS = 3,
};

// The leaves an inference lists, with their weights, as a string.
static char *
get_inferred_leaves_string(const Config *config,
                           const InferenceResults *inference_results) {
  const LetterDistribution *ld = game_get_ld(config_get_game(config));
  const LeaveRackList *leave_rack_list =
      inference_results_get_leave_rack_list(inference_results);
  StringBuilder *leaves_sb = string_builder_create();
  Rack leave;
  rack_set_dist_size_and_reset(&leave, ld_get_size(ld));
  const int number_of_leaves = leave_rack_list_get_count(leave_rack_list);
  for (int leave_idx = 0; leave_idx < number_of_leaves; leave_idx++) {
    const LeaveRack *leave_rack =
        leave_rack_list_get_rack(leave_rack_list, leave_idx);
    leave_rack_get_leave(leave_rack, &leave);
    string_builder_add_rack(leaves_sb, &leave, ld, false);
    string_builder_add_formatted_string(leaves_sb, " %.17g\n",
                                        leave_rack_get_weight(leave_rack));
  }
  return string_builder_dump_and_destroy(leaves_sb, NULL);
}

// A config with success_long_game.gcg loaded, inferring with softmax weights
// on one thread so that the weights of two inferences of a play can be
// compared exactly.
static Config *create_carry_test_config(bool inference_carry) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 50 -threads 1 -inftemp 2 -ima 20 -isteer false");
  load_and_exec_config_or_die(config, inference_carry ? "set -icarry true"
                                                      : "set -icarry false");
  load_and_exec_config_or_die(config,
                              "load testdata/gcgs/success_long_game.gcg");
  return config;
}

// The leaves inferred for the last play of the first num_events_to_play
// events of the game, by a config that first infers each of the plays in
// earlier_events (which ends at -1), in that order.
static char *get_carry_test_leaves(bool inference_carry,
                                   const int *earlier_events,
                                   int num_events_to_play) {
  Config *config = create_carry_test_config(inference_carry);
  InferenceResults *inference_results = inference_results_create(NULL);
  for (int earlier_idx = 0; earlier_events[earlier_idx] >= 0; earlier_idx++) {
    const error_code_t earlier_status = infer_for_test_with_history(
        config, inference_results, earlier_events[earlier_idx], NULL);
    assert(earlier_status == ERROR_STATUS_SUCCESS);
  }
  const error_code_t status = infer_for_test_with_history(
      config, inference_results, num_events_to_play, NULL);
  assert(status == ERROR_STATUS_SUCCESS);
  char *leaves = get_inferred_leaves_string(config, inference_results);
  inference_results_destroy(inference_results);
  config_destroy(config);
  return leaves;
}

// Carry-over between a player's turns. In success_long_game.gcg Josh plays a
// whole rack (event 5, with a challenge bonus as event 6) and then OI
// (event 8), N..H (event 10) and LIDO (event 12); Ather plays a whole rack as
// event 4 and AA as event 7.
static void test_infer_carry(void) {
  if (BOARD_DIM != 15) {
    // The game is played on a 15 by 15 board.
    return;
  }
  const int no_events[] = {-1};
  const int event_10[] = {10, -1};
  const int events_8_and_10[] = {8, 10, -1};
  const int events_12_and_7[] = {12, 7, -1};
  const int *earlier_events[NUMBER_OF_CARRY_TEST_VARIANTS] = {
      no_events, event_10, events_8_and_10, events_12_and_7};

  // What LIDO's inference carries over does not depend on what was inferred
  // before it: the plays the tables lack are inferred again, and tables left
  // by another play are not used.
  char *lido_without_carry = get_carry_test_leaves(false, no_events, 12);
  char *lido_with_carry = get_carry_test_leaves(true, no_events, 12);
  assert(!strings_equal(lido_without_carry, lido_with_carry));
  for (int variant_idx = 1; variant_idx < NUMBER_OF_CARRY_TEST_VARIANTS;
       variant_idx++) {
    char *lido_after_others =
        get_carry_test_leaves(true, earlier_events[variant_idx], 12);
    assert_strings_equal(lido_with_carry, lido_after_others);
    free(lido_after_others);
  }
  free(lido_without_carry);
  free(lido_with_carry);

  // Nothing carries past a play of a whole rack: OI follows Josh's, with a
  // challenge bonus between, and AA follows Ather's.
  const int events_after_whole_rack[] = {8, 7};
  for (int event_idx = 0; event_idx < 2; event_idx++) {
    char *without_carry = get_carry_test_leaves(
        false, no_events, events_after_whole_rack[event_idx]);
    char *with_carry = get_carry_test_leaves(
        true, no_events, events_after_whole_rack[event_idx]);
    assert_strings_equal(without_carry, with_carry);
    free(without_carry);
    free(with_carry);
  }

  // A hard margin writes no weights, so it carries nothing over.
  char *hard_margin_leaves[2] = {NULL, NULL};
  for (int carry_idx = 0; carry_idx < 2; carry_idx++) {
    Config *config = create_carry_test_config(carry_idx == 1);
    load_and_exec_config_or_die(config, "set -inftemp 0 -ima 5");
    InferenceResults *inference_results = inference_results_create(NULL);
    const error_code_t status =
        infer_for_test_with_history(config, inference_results, 12, NULL);
    assert(status == ERROR_STATUS_SUCCESS);
    hard_margin_leaves[carry_idx] =
        get_inferred_leaves_string(config, inference_results);
    inference_results_destroy(inference_results);
    config_destroy(config);
  }
  assert_strings_equal(hard_margin_leaves[0], hard_margin_leaves[1]);
  free(hard_margin_leaves[0]);
  free(hard_margin_leaves[1]);
}

// The target's carry-over table in tables, as floats, with the number of
// tiles kept on the play it is for, or NULL when the target has none.
static float *get_carry_table(const InferenceCarry *tables, int target_index,
                              uint32_t number_of_leaves, int *tiles_kept) {
  double floor = 0;
  const InferenceCarrySlot *table = inference_carry_get_table(
      tables, target_index, number_of_leaves, tiles_kept, &floor);
  if (table == NULL) {
    return NULL;
  }
  float *values = malloc_or_die(number_of_leaves * sizeof(float));
  for (uint32_t leave_idx = 0; leave_idx < number_of_leaves; leave_idx++) {
    values[leave_idx] = inference_carry_slot_load(&table[leave_idx]);
  }
  return values;
}

// The play chooser's own settings for the tests of the choose command's
// carry-over: MAGPIE's own inference, unsteered as the infer command's here,
// whose largest bag to steer at is the chooser's too, as the carry-over's key
// has it even so.
static const char *const CHOOSE_CARRY_SETTINGS =
    "set -pcinfer true -pcsteer false -pcbelief false -pcplays 5 -pcplies 2 "
    "-isteerbag 1000";

// The choose command's play chooser lasts one play, but its inference of the
// opponent's last play carries over from their earlier plays, as the infer
// command's does, in the tables the config keeps. After 12 events of
// success_long_game.gcg Josh has played LIDO, after N..H and OI, and Ather
// chooses a play.
static void test_choose_infer_carry(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  // The chooser carries over by itself, whatever -icarry says.
  Config *config = create_carry_test_config(true);
  load_and_exec_config_or_die(config, CHOOSE_CARRY_SETTINGS);
  load_and_exec_config_or_die(config, "goto 12");
  const GameHistory *game_history = config_get_game_history(config);
  const int josh_index =
      game_event_get_player_index(game_history_get_event(game_history, 11));
  const InferenceCarry *tables = config_get_inference_carry_tables(config);
  assert(inference_carry_get_key(tables, josh_index) == 0);
  load_and_exec_config_or_die(config, "choose 4");
  assert(config_get_chosen_move(config) != NULL);
  // The chooser left Josh's table up to date with LIDO.
  const uint64_t chosen_key = inference_carry_get_key(tables, josh_index);
  assert(chosen_key != 0);
  const uint32_t number_of_leaves = klv_get_number_of_leaves(
      player_get_klv(game_get_player(config_get_game(config), josh_index)));
  int chosen_tiles_kept = 0;
  float *chosen_table =
      get_carry_table(tables, josh_index, number_of_leaves, &chosen_tiles_kept);
  assert(chosen_table != NULL);

  // The infer command's inference of LIDO finds the table a play ahead of
  // the one it needs, so it infers OI and N..H again first, and leaves the
  // same table: the chooser's carried over from them too.
  InferenceResults *inference_results = inference_results_create(NULL);
  const error_code_t status =
      infer_for_test_with_history(config, inference_results, 12, NULL);
  assert(status == ERROR_STATUS_SUCCESS);
  assert(inference_carry_get_key(tables, josh_index) == chosen_key);
  int inferred_tiles_kept = 0;
  float *inferred_table = get_carry_table(tables, josh_index, number_of_leaves,
                                          &inferred_tiles_kept);
  assert(inferred_table != NULL);
  assert(inferred_tiles_kept == chosen_tiles_kept);
  assert(memcmp(chosen_table, inferred_table,
                number_of_leaves * sizeof(float)) == 0);
  free(inferred_table);
  free(chosen_table);
  inference_results_destroy(inference_results);
  config_destroy(config);
}

// The first num_events events of the GCG text gcg, with its header lines:
// the game as the GUI sends it when the last of them was just played.
static char *get_gcg_prefix(const char *gcg, int num_events) {
  StringBuilder *sb = string_builder_create();
  int events = 0;
  const char *line = gcg;
  while (*line != '\0' && events < num_events) {
    const char *end = strchr(line, '\n');
    const size_t length = end ? (size_t)(end - line) + 1 : strlen(line);
    if (line[0] == '>') {
      events++;
    }
    if (line[0] == '>' || strncmp(line, "#note", 5) != 0) {
      string_builder_add_bytes(sb, line, length);
    }
    line += length;
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

// MAGPIE's play in a game against it as the GUI asks for it: the game's
// record to the last play (num_events events), loaded afresh, MAGPIE's rack
// on turn, and the choose command. Returns how many of opponent_index's
// plays the inference before its sim inferred.
static uint64_t choose_after_events(Config *config, const char *gcg,
                                    int num_events, const char *rack,
                                    int opponent_index) {
  const InferenceCarry *tables = config_get_inference_carry_tables(config);
  const uint64_t inferred_before =
      inference_carry_get_plays_inferred(tables, opponent_index);
  char *record = get_gcg_prefix(gcg, num_events);
  ErrorStack *error_stack = error_stack_create();
  config_parse_gcg_string(config, record, config_get_game_history(config),
                          error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  free(record);
  char *position = get_formatted_string("goto %d", num_events);
  load_and_exec_config_or_die(config, position);
  free(position);
  char *rack_command = get_formatted_string("rack %s", rack);
  load_and_exec_config_or_die(config, rack_command);
  free(rack_command);
  load_and_exec_config_or_die(config, "choose 4");
  assert(config_get_chosen_move(config) != NULL);
  return inference_carry_get_plays_inferred(tables, opponent_index) -
         inferred_before;
}

// MAGPIE keeps the opponent's carry-over table from one of its plays to the
// next, though each comes from a chooser of its own and a game record loaded
// afresh: its first infers Josh's OI again before N..H, which carries over
// from it, and its next infers LIDO alone.
static void test_choose_keeps_carry_between_moves(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = create_carry_test_config(true);
  load_and_exec_config_or_die(config, CHOOSE_CARRY_SETTINGS);
  const int josh_index = game_event_get_player_index(
      game_history_get_event(config_get_game_history(config), 11));
  ErrorStack *error_stack = error_stack_create();
  char *gcg =
      get_string_from_file("testdata/gcgs/success_long_game.gcg", error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  // After N..H (10 events) Ather plays U.A from AU, and after LIDO (12)
  // BU.L from BLU.
  assert(choose_after_events(config, gcg, 10, "AU", josh_index) == 2);
  assert(choose_after_events(config, gcg, 12, "BLU", josh_index) == 1);
  free(gcg);
  config_destroy(config);
}

// How much of one table's weight is elsewhere in the other, from 0 to 1, over
// leaves drawn at random from the model's pool. Every leave has the same weight
// in a table that is NULL.
static double get_table_distance(const float *first, const float *second,
                                 const InferenceCarryModel *model,
                                 const KLV *klv) {
  enum { NUM_DRAWS = 20000 };
  XoshiroPRNG *prng = prng_create(1);
  double (*weights)[2] = malloc_or_die(sizeof(double[2]) * NUM_DRAWS);
  double totals[2] = {0, 0};
  Rack leave;
  rack_set_dist_size(&leave, model->ld_size);
  for (int draw_idx = 0; draw_idx < NUM_DRAWS; draw_idx++) {
    int pool[MAX_ALPHABET_SIZE];
    memcpy(pool, model->pool, sizeof(pool));
    int left = 0;
    for (int ml = 0; ml < model->ld_size; ml++) {
      left += pool[ml];
    }
    rack_reset(&leave);
    for (int tile_idx = 0; tile_idx < model->tiles_kept; tile_idx++) {
      int drawn = (int)prng_get_random_number(prng, left--);
      int ml = 0;
      while (drawn >= pool[ml]) {
        drawn -= pool[ml++];
      }
      pool[ml]--;
      rack_add_letter(&leave, (MachineLetter)ml);
    }
    const uint32_t leave_idx = klv_get_word_index(klv, &leave);
    weights[draw_idx][0] = first == NULL ? 1 : (double)first[leave_idx];
    weights[draw_idx][1] = second == NULL ? 1 : (double)second[leave_idx];
    totals[0] += weights[draw_idx][0];
    totals[1] += weights[draw_idx][1];
  }
  double distance = 0;
  for (int draw_idx = 0; draw_idx < NUM_DRAWS; draw_idx++) {
    distance += fabs((weights[draw_idx][0] / totals[0]) -
                     (weights[draw_idx][1] / totals[1])) /
                2;
  }
  free(weights);
  prng_destroy(prng);
  return distance;
}

static char *get_model_text(const InferenceCarryModel *model) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_inference_carry_model(sb, model);
  return string_builder_dump_and_destroy(sb, NULL);
}

// The table a model stands for, which the caller frees.
static float *get_model_table(const InferenceCarryModel *model,
                              const KLV *klv) {
  const uint32_t number_of_leaves = klv_get_number_of_leaves(klv);
  InferenceCarrySlot *slots =
      calloc_or_die(number_of_leaves, sizeof(InferenceCarrySlot));
  inference_carry_model_fill(model, klv, slots);
  float *table = malloc_or_die(number_of_leaves * sizeof(float));
  for (uint32_t leave_idx = 0; leave_idx < number_of_leaves; leave_idx++) {
    table[leave_idx] = inference_carry_slot_load(&slots[leave_idx]);
  }
  free(slots);
  return table;
}

// Text comes back as it was written, and nothing else is taken for a model:
// it can come from another version or from anyone.
static void assert_model_text(const char *text, int ld_size) {
  InferenceCarryModel model;
  assert(inference_carry_model_parse(text, ld_size, &model));
  char *again = get_model_text(&model);
  assert_strings_equal(again, text);
  free(again);
  assert(!inference_carry_model_parse(text, ld_size - 1, &model));
  assert(!inference_carry_model_parse(text, ld_size + 1, &model));
  char *changed = get_formatted_string("%sA", text);
  assert(!inference_carry_model_parse(changed, ld_size, &model));
  for (size_t length = strlen(text); length > 0; length--) {
    changed[length - 1] = '\0';
    assert(!inference_carry_model_parse(changed, ld_size, &model));
  }
  // Any one character changed is refused or makes some other model, whose
  // text is its own.
  for (size_t char_idx = 0; char_idx < strlen(text); char_idx++) {
    const char others[] = {'~', ' ', '-', '9', 'Z', '\n'};
    for (size_t other_idx = 0; other_idx < sizeof(others); other_idx++) {
      memcpy(changed, text, strlen(text) + 1);
      changed[char_idx] = others[other_idx];
      if (inference_carry_model_parse(changed, ld_size, &model)) {
        char *other = get_model_text(&model);
        assert(strlen(other) < 600);
        free(other);
      }
    }
  }
  free(changed);
  assert(!inference_carry_model_parse("", ld_size, &model));
  assert(!inference_carry_model_parse("carry1", ld_size, &model));
}

// The fit finds the terms that a table was made from, or others that give much
// the same table, whether it takes every leave or a sample of them.
static void test_inference_carry_model_fit(void) {
  Config *config = create_carry_test_config(true);
  const KLV *klv = player_get_klv(game_get_player(config_get_game(config), 0));
  const LetterDistribution *ld = config_get_ld(config);
  const uint32_t number_of_leaves = klv_get_number_of_leaves(klv);
  XoshiroPRNG *prng = prng_create(1);
  for (int tiles_kept = 1; tiles_kept < (RACK_SIZE); tiles_kept++) {
    InferenceCarryModel model = {.shared_key = (uint64_t)tiles_kept,
                                 .tiles_kept = tiles_kept,
                                 .ld_size = ld_get_size(ld),
                                 .leave_value = 0.05,
                                 .tile_step = 0.04,
                                 .pair_step = 0.02};
    for (int ml = 0; ml < model.ld_size; ml++) {
      model.pool[ml] = ld_get_dist(ld, ml);
      model.tile[ml] = (int)prng_get_random_number(prng, 63) - 31;
      for (int first = 0; first <= ml; first++) {
        model.pair[first][ml] = (int)prng_get_random_number(prng, 63) - 31;
      }
    }
    InferenceCarrySlot *table =
        calloc_or_die(number_of_leaves, sizeof(InferenceCarrySlot));
    inference_carry_model_fill(&model, klv, table);
    InferenceCarryModel fitted;
    assert(inference_carry_model_fit(table, klv, tiles_kept, model.pool,
                                     model.ld_size, model.shared_key, &fitted));
    free(table);
    float *model_table = get_model_table(&model, klv);
    float *fitted_table = get_model_table(&fitted, klv);
    const double distance =
        get_table_distance(model_table, fitted_table, &model, klv);
    const double none_distance =
        get_table_distance(model_table, NULL, &model, klv);
    printf("fit of %d tiles kept: %.3f of the weight elsewhere, from %.3f\n",
           tiles_kept, distance, none_distance);
    assert(distance < none_distance / 5);
    free(fitted_table);
    free(model_table);
  }
  prng_destroy(prng);
  config_destroy(config);
}

// A process that never saw the game goes on from the model that another made
// of its table, and infers only the plays since.
static void test_choose_restores_carry(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  ErrorStack *error_stack = error_stack_create();
  char *gcg =
      get_string_from_file("testdata/gcgs/success_long_game.gcg", error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  // Josh plays N..H as event 10, after OI, and then LIDO as event 12.
  Config *config = create_carry_test_config(true);
  load_and_exec_config_or_die(config, CHOOSE_CARRY_SETTINGS);
  const int josh_index = game_event_get_player_index(
      game_history_get_event(config_get_game_history(config), 11));
  const InferenceCarry *tables = config_get_inference_carry_tables(config);
  const KLV *klv =
      player_get_klv(game_get_player(config_get_game(config), josh_index));
  const uint32_t number_of_leaves = klv_get_number_of_leaves(klv);
  const int ld_size = ld_get_size(config_get_ld(config));
  InferenceCarryModel model;
  assert(!inference_carry_get_model(tables, josh_index, klv, &model));
  assert(choose_after_events(config, gcg, 10, "AU", josh_index) == 2);
  assert(inference_carry_get_model(tables, josh_index, klv, &model));
  assert(model.shared_key ==
         inference_carry_get_shared_key(tables, josh_index));
  char *text = get_model_text(&model);
  assert(strlen(text) < 600);
  assert_model_text(text, ld_size);

  // The model gives a weight to the leaves that had one and to no others, and
  // is close to them.
  int tiles_kept = 0;
  float *table =
      get_carry_table(tables, josh_index, number_of_leaves, &tiles_kept);
  assert(tiles_kept == model.tiles_kept);
  float *model_table = get_model_table(&model, klv);
  for (uint32_t leave_idx = 0; leave_idx < number_of_leaves; leave_idx++) {
    assert(model_table[leave_idx] >= 0 && isfinite(model_table[leave_idx]));
    assert(table[leave_idx] <= 0 || model_table[leave_idx] > 0);
  }
  const double model_distance =
      get_table_distance(table, model_table, &model, klv);
  const double none_distance = get_table_distance(table, NULL, &model, klv);
  printf("carry model: %d bytes, %.3f of the weight elsewhere, from %.3f\n",
         (int)strlen(text), model_distance, none_distance);
  assert(model_distance < none_distance / 2);
  free(model_table);
  free(table);
  assert(choose_after_events(config, gcg, 12, "BLU", josh_index) == 1);
  float *lido_table =
      get_carry_table(tables, josh_index, number_of_leaves, &tiles_kept);
  InferenceCarryModel lido_model;
  assert(inference_carry_get_model(tables, josh_index, klv, &lido_model));

  // With the model it has LIDO alone to infer, and finds much the same as
  // after the plays before it: far closer than with a model that says nothing
  // of them. A model of another game is of no use, so that it has OI and N..H
  // to infer again first, and then finds exactly the same.
  enum { MODEL_OF_GAME, MODEL_OF_NOTHING, MODEL_OF_ANOTHER_GAME, NUM_MODELS };
  double distances[NUM_MODELS];
  for (int model_idx = 0; model_idx < NUM_MODELS; model_idx++) {
    Config *other_config = create_carry_test_config(true);
    load_and_exec_config_or_die(other_config, CHOOSE_CARRY_SETTINGS);
    InferenceCarry *other_tables =
        config_get_inference_carry_tables(other_config);
    InferenceCarryModel read_model;
    assert(inference_carry_model_parse(text, ld_size, &read_model));
    if (model_idx == MODEL_OF_NOTHING) {
      read_model.intercept = 0;
      read_model.leave_value = 0;
      read_model.tile_step = 0;
      read_model.pair_step = 0;
    } else if (model_idx == MODEL_OF_ANOTHER_GAME) {
      read_model.shared_key ^= 1;
    }
    inference_carry_set_saved_model(other_tables, josh_index, &read_model);
    assert(inference_carry_has_saved_model(other_tables, josh_index));
    const bool is_used = model_idx != MODEL_OF_ANOTHER_GAME;
    assert(choose_after_events(other_config, gcg, 12, "BLU", josh_index) ==
           (is_used ? 1 : 3));
    assert(inference_carry_get_plays_restored(other_tables, josh_index) ==
           (is_used ? 1 : 0));
    float *other_table = get_carry_table(other_tables, josh_index,
                                         number_of_leaves, &tiles_kept);
    distances[model_idx] =
        get_table_distance(lido_table, other_table, &lido_model, klv);
    free(other_table);
    inference_carry_reset(other_tables);
    assert(!inference_carry_has_saved_model(other_tables, josh_index));
    config_destroy(other_config);
  }
  printf("the next play's: %.4f with it, %.4f with one of nothing, %.4f after "
         "all the plays\n",
         distances[MODEL_OF_GAME], distances[MODEL_OF_NOTHING],
         distances[MODEL_OF_ANOTHER_GAME]);
  assert(distances[MODEL_OF_ANOTHER_GAME] < 1e-9);
  assert(distances[MODEL_OF_GAME] < distances[MODEL_OF_NOTHING] / 2);
  free(lido_table);
  free(text);
  free(gcg);
  config_destroy(config);
}

// The number of events up to and including the first event of the given type
// at or after first_event_index by the player at player_index (any player if
// negative), or -1.
static int get_carry_test_event(const GameHistory *game_history,
                                int first_event_index, game_event_t event_type,
                                int player_index) {
  const int number_of_events = game_history_get_num_events(game_history);
  for (int event_idx = first_event_index; event_idx < number_of_events;
       event_idx++) {
    const GameEvent *event = game_history_get_event(game_history, event_idx);
    if (game_event_get_type(event) == event_type &&
        (player_index < 0 ||
         game_event_get_player_index(event) == player_index)) {
      return event_idx + 1;
    }
  }
  return -1;
}

// A table is used again only by an inference it is right for, and a game
// history that cannot be inferred from is not fatal.
static void test_infer_carry_validity(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  const int no_events[] = {-1};

  // An exchange carries over like any other play, and the play after it is
  // inferred the same whether or not the exchange was inferred first.
  Config *config = create_carry_test_config(true);
  const GameHistory *game_history = config_get_game_history(config);
  const int exchange_events =
      get_carry_test_event(game_history, 0, GAME_EVENT_EXCHANGE, -1);
  assert(exchange_events > 0);
  const int exchanging_player_index = game_event_get_player_index(
      game_history_get_event(game_history, exchange_events - 1));
  const int next_play_events = get_carry_test_event(
      game_history, exchange_events, GAME_EVENT_TILE_PLACEMENT_MOVE,
      exchanging_player_index);
  assert(next_play_events > 0);
  config_destroy(config);
  const int exchange_first[] = {exchange_events, -1};
  char *without_carry =
      get_carry_test_leaves(false, no_events, next_play_events);
  char *with_carry = get_carry_test_leaves(true, no_events, next_play_events);
  char *with_carry_stepped =
      get_carry_test_leaves(true, exchange_first, next_play_events);
  assert(!strings_equal(without_carry, with_carry));
  assert_strings_equal(with_carry, with_carry_stepped);
  free(without_carry);
  free(with_carry_stepped);
  free(with_carry);

  // A table written by an inference that was told the other player's rack,
  // or made with other leaves or another lexicon, is not the table of the
  // play, so the play is inferred again.
  for (int variant_idx = 0; variant_idx < NUMBER_OF_CARRY_VALIDITY_VARIANTS;
       variant_idx++) {
    config = create_carry_test_config(true);
    InferenceResults *inference_results = inference_results_create(NULL);
    error_code_t status = infer_for_test_with_history(
        config, inference_results, 10, variant_idx == 0 ? "QXZJKWV" : NULL);
    assert(status == ERROR_STATUS_SUCCESS);
    if (variant_idx == 1) {
      load_and_exec_config_or_die(config, "set -lex CSW21 -leaves NWL20");
    } else if (variant_idx == 2) {
      load_and_exec_config_or_die(config, "set -lex NWL20 -leaves CSW21");
    }
    status = infer_for_test_with_history(config, inference_results, 12, NULL);
    assert(status == ERROR_STATUS_SUCCESS);
    char *leaves_after_other =
        get_inferred_leaves_string(config, inference_results);
    // The same settings, with nothing inferred before.
    Config *fresh_config = create_carry_test_config(true);
    if (variant_idx == 1) {
      load_and_exec_config_or_die(fresh_config, "set -lex CSW21 -leaves NWL20");
    } else if (variant_idx == 2) {
      load_and_exec_config_or_die(fresh_config, "set -lex NWL20 -leaves CSW21");
    }
    status =
        infer_for_test_with_history(fresh_config, inference_results, 12, NULL);
    assert(status == ERROR_STATUS_SUCCESS);
    char *fresh_leaves =
        get_inferred_leaves_string(fresh_config, inference_results);
    assert_strings_equal(fresh_leaves, leaves_after_other);
    free(fresh_leaves);
    free(leaves_after_other);
    inference_results_destroy(inference_results);
    config_destroy(fresh_config);
    config_destroy(config);
  }

  // This game passes the history's checks, but gives Josh the Q while Ather
  // still holds it, so Ather's exchange cannot be inferred. Inferring Ather's
  // next play skips it instead of failing.
  config = create_carry_test_config(true);
  load_game_history_with_gcg_string(
      config,
      "#character-encoding UTF-8\n#player1 Ather Ather\n"
      "#player2 Josh Josh\n",
      ">Ather: QAEIRTZ 8G QATZ +44 44\n"
      ">Ather: QAEIRTZ -- -44 0\n"
      ">Josh: EEEIIOO 8G OI +4 4\n"
      ">Ather: QAEIRTZ -Q +0 0\n"
      ">Josh: QEEEIIO I7 QI +24 28\n"
      ">Ather: AEIRTZN H7 A. +13 13\n");
  InferenceResults *inference_results = inference_results_create(NULL);
  const error_code_t status =
      infer_for_test_with_history(config, inference_results, 6, NULL);
  assert(status == ERROR_STATUS_SUCCESS);
  inference_results_destroy(inference_results);
  config_destroy(config);
}

// The tables of a carry-over: a target has a table once one is finished for
// a play that kept some tiles, and loses it when it is broken.
static void test_inference_carry_tables(void) {
  InferenceCarry *carry = inference_carry_create();
  int tiles_kept = 0;
  double floor = 0;
  assert(inference_carry_get_table(carry, 0, NUMBER_OF_CARRY_TEST_LEAVES,
                                   &tiles_kept, &floor) == NULL);
  assert(inference_carry_get_key(carry, 0) == 0);

  // A table nothing was written to is not kept.
  (void)inference_carry_start_next_table(carry, 0, NUMBER_OF_CARRY_TEST_LEAVES);
  inference_carry_finish_next_table(carry, 0, 3, 7);
  assert(inference_carry_get_table(carry, 0, NUMBER_OF_CARRY_TEST_LEAVES,
                                   &tiles_kept, &floor) == NULL);
  assert(inference_carry_get_key(carry, 0) == 7);

  InferenceCarrySlot *next_table =
      inference_carry_start_next_table(carry, 0, NUMBER_OF_CARRY_TEST_LEAVES);
  inference_carry_slot_add(&next_table[2], 0.5F);
  inference_carry_slot_add(&next_table[2], 1.5F);
  inference_carry_slot_add(&next_table[4], 1.0F);
  inference_carry_finish_next_table(carry, 0, 3, 8);
  const InferenceCarrySlot *table = inference_carry_get_table(
      carry, 0, NUMBER_OF_CARRY_TEST_LEAVES, &tiles_kept, &floor);
  assert(table != NULL);
  assert(tiles_kept == 3);
  assert(within_epsilon(floor, 2.0 * INFERENCE_CARRY_FLOOR_FRACTION));
  assert(within_epsilon(inference_carry_slot_load(&table[2]), 2.0));
  assert(within_epsilon(inference_carry_slot_load(&table[4]), 1.0));
  assert(within_epsilon(inference_carry_slot_load(&table[0]), 0.0));
  assert(inference_carry_get_key(carry, 0) == 8);
  // The other target has none, and neither does another KLV's leaves.
  assert(inference_carry_get_table(carry, 1, NUMBER_OF_CARRY_TEST_LEAVES,
                                   &tiles_kept, &floor) == NULL);
  assert(inference_carry_get_table(carry, 0, NUMBER_OF_CARRY_TEST_LEAVES + 1,
                                   &tiles_kept, &floor) == NULL);

  // The table stays the target's while the next one is written, and a play
  // that kept no tiles, or all of them, leaves the target without one.
  next_table =
      inference_carry_start_next_table(carry, 0, NUMBER_OF_CARRY_TEST_LEAVES);
  assert(inference_carry_get_table(carry, 0, NUMBER_OF_CARRY_TEST_LEAVES,
                                   &tiles_kept, &floor) == table);
  inference_carry_slot_add(&next_table[1], 1.0F);
  inference_carry_finish_next_table(carry, 0, RACK_SIZE, 9);
  assert(inference_carry_get_table(carry, 0, NUMBER_OF_CARRY_TEST_LEAVES,
                                   &tiles_kept, &floor) == NULL);
  assert(inference_carry_get_key(carry, 0) == 9);

  next_table =
      inference_carry_start_next_table(carry, 1, NUMBER_OF_CARRY_TEST_LEAVES);
  inference_carry_slot_add(&next_table[1], 1.0F);
  inference_carry_finish_next_table(carry, 1, 5, 10);
  assert(inference_carry_get_table(carry, 1, NUMBER_OF_CARRY_TEST_LEAVES,
                                   &tiles_kept, &floor) != NULL);
  inference_carry_break(carry, 1);
  assert(inference_carry_get_table(carry, 1, NUMBER_OF_CARRY_TEST_LEAVES,
                                   &tiles_kept, &floor) == NULL);
  assert(inference_carry_get_key(carry, 1) == 0);
  inference_carry_destroy(carry);
}

// The leaves inferred as get_carry_test_leaves infers them, by a config that
// steers its inferences with a small sample when inference_steer is set.
// steer_max_bag is the most tiles in the bag for a play to be steered, or 0
// for no steering.
static char *get_steer_test_leaves(bool inference_carry, int steer_max_bag,
                                   const int *earlier_events,
                                   int num_events_to_play) {
  Config *config = create_carry_test_config(inference_carry);
  if (steer_max_bag > 0) {
    char *steer_command = get_formatted_string(
        "set -isteer true -isteerracks 60 -isteerrollouts 3 -isteerbag %d",
        steer_max_bag);
    load_and_exec_config_or_die(config, steer_command);
    free(steer_command);
  }
  InferenceResults *inference_results = inference_results_create(NULL);
  for (int earlier_idx = 0; earlier_events[earlier_idx] >= 0; earlier_idx++) {
    const error_code_t earlier_status = infer_for_test_with_history(
        config, inference_results, earlier_events[earlier_idx], NULL);
    assert(earlier_status == ERROR_STATUS_SUCCESS);
  }
  const error_code_t status = infer_for_test_with_history(
      config, inference_results, num_events_to_play, NULL);
  assert(status == ERROR_STATUS_SUCCESS);
  char *leaves = get_inferred_leaves_string(config, inference_results);
  inference_results_destroy(inference_results);
  config_destroy(config);
  return leaves;
}

// The loss a model gives a rack: its terms for the static loss, for each tile
// kept and for each pair of tiles kept, never below 0, and the static loss
// itself above the clip.
static void test_inference_loss_model(void) {
  Config *config = config_create_or_die("set -lex CSW21");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  const LetterDistribution *ld = game_get_ld(config_get_game(config));
  const int ld_size = ld_get_size(ld);
  const MachineLetter ml_a = ld_hl_to_ml(ld, "A");
  const MachineLetter ml_e = ld_hl_to_ml(ld, "E");
  const MachineLetter ml_s = ld_hl_to_ml(ld, "S");
  InferenceLossModel *model = calloc_or_die(1, sizeof(InferenceLossModel));
  model->intercept = 1.0;
  model->slope = 0.5;
  model->clip = 40.0;
  model->letter[ml_a] = 2.0;
  model->letter[ml_s] = -3.0;
  model->pair[ml_a][ml_a] = 0.25;
  model->pair[ml_a][ml_e] = 0.125;
  Rack leave;
  rack_set_dist_size_and_reset(&leave, ld_size);
  // No tiles kept: the intercept and the static loss's term.
  assert(within_epsilon(
      inference_loss_model_get_loss(model, &leave, ld_size, 4.0), 3.0));
  // AAE: two As, the pair of As and the pair A and E. E has no term.
  rack_add_letters(&leave, ml_a, 2);
  rack_add_letter(&leave, ml_e);
  assert(within_epsilon(
      inference_loss_model_get_loss(model, &leave, ld_size, 4.0), 7.375));
  // A static loss above the clip is kept.
  assert(within_epsilon(
      inference_loss_model_get_loss(model, &leave, ld_size, 41.0), 41.0));
  // A loss is never below 0.
  rack_reset(&leave);
  rack_add_letter(&leave, ml_s);
  assert(within_epsilon(
      inference_loss_model_get_loss(model, &leave, ld_size, 1.0), 0.0));
  free(model);
  config_destroy(config);
}

static void assert_loss_models_are_equal(const InferenceLossModel *first,
                                         const InferenceLossModel *second) {
  assert(first->intercept == second->intercept);
  assert(first->slope == second->slope);
  assert(first->clip == second->clip);
  for (int first_ml = 0; first_ml < MAX_ALPHABET_SIZE; first_ml++) {
    assert(first->letter[first_ml] == second->letter[first_ml]);
    for (int second_ml = 0; second_ml < MAX_ALPHABET_SIZE; second_ml++) {
      assert(first->pair[first_ml][second_ml] ==
             second->pair[first_ml][second_ml]);
    }
  }
}

// Fits a model to the play that is the last of the first num_events_to_play
// events of the config's game. Returns the number of racks it was fitted on.
static int fit_steer_test_model(const Config *config, int num_events_to_play,
                                int num_racks, int num_threads,
                                double time_limit_seconds,
                                InferenceLossModel *model) {
  GameHistory *game_history = config_get_game_history(config);
  Game *game = game_duplicate(config_get_game(config));
  ErrorStack *error_stack = error_stack_create();
  game_play_n_events(game_history, game, num_events_to_play - 1, false,
                     error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  const GameEvent *event =
      game_history_get_event(game_history, num_events_to_play - 1);
  const Move *move = validated_moves_get_move(game_event_get_vms(event), 0);
  const int ld_size = ld_get_size(game_get_ld(game));
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    const MachineLetter ml = move_get_tile(move, tile_idx);
    if (ml != PLAYED_THROUGH_MARKER) {
      rack_add_letter(&target_played_tiles,
                      get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml);
    }
  }
  Rack no_tiles;
  rack_set_dist_size_and_reset(&no_tiles, ld_size);
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  const InferenceSteerArgs steer_args = {
      .game = game,
      .target_index = game_event_get_player_index(event),
      .target_move = move,
      .target_played_tiles = &target_played_tiles,
      .target_known_rack = &no_tiles,
      .nontarget_known_rack = &no_tiles,
      .num_racks = num_racks,
      .num_rollouts = 3,
      .num_threads = num_threads,
      .seed = 17,
      .time_limit_seconds = time_limit_seconds,
      .thread_control = config_get_thread_control(config),
  };
  const int number_of_fitted_racks = inference_steer_fit(&steer_args, model);
  game_destroy(game);
  return number_of_fitted_racks;
}

// Sim steering. The game and its events are those of test_infer_carry.
static void test_infer_steer(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  // The fit is the same for any number of threads, and is not made on too
  // few racks.
  Config *config = create_carry_test_config(false);
  InferenceLossModel *models[2];
  const int numbers_of_threads[2] = {1, 3};
  for (int model_idx = 0; model_idx < 2; model_idx++) {
    models[model_idx] = calloc_or_die(1, sizeof(InferenceLossModel));
    const int number_of_fitted_racks = fit_steer_test_model(
        config, 12, 60, numbers_of_threads[model_idx], 0, models[model_idx]);
    assert(number_of_fitted_racks >= INFERENCE_STEER_MIN_RACKS);
    assert(number_of_fitted_racks <= 60);
  }
  assert_loss_models_are_equal(models[0], models[1]);
  assert(isfinite(models[0]->intercept));
  assert(isfinite(models[0]->slope));
  assert(models[0]->clip == INFERENCE_STEER_LOSS_CLIP);
  assert(fit_steer_test_model(config, 12, INFERENCE_STEER_MIN_RACKS - 1, 1, 0,
                              models[1]) == 0);
  // Nor is it made when its time runs out before half of its racks are
  // sampled, and a limit it keeps within changes nothing.
  assert(fit_steer_test_model(config, 12, 60, 1, 1e-9, models[1]) == 0);
  assert(fit_steer_test_model(config, 12, 60, 3, 3600, models[1]) > 0);
  assert_loss_models_are_equal(models[0], models[1]);
  // It leaves the pool shift out, as the inference does.
  load_and_exec_config_or_die(config, "set -poolshift 1.2");
  assert(fit_steer_test_model(config, 12, 60, 1, 0, models[1]) > 0);
  assert_loss_models_are_equal(models[0], models[1]);
  free(models[0]);
  free(models[1]);
  config_destroy(config);

  const int no_events[] = {-1};
  const int events_8_and_10[] = {8, 10, -1};
  // Steering changes the inference of a tile placement, the same way each
  // time.
  char *lido_static = get_steer_test_leaves(false, 0, no_events, 12);
  char *lido_steered =
      get_steer_test_leaves(false, INFERENCE_STEER_MAX_MAX_BAG, no_events, 12);
  char *lido_steered_again =
      get_steer_test_leaves(false, INFERENCE_STEER_MAX_MAX_BAG, no_events, 12);
  assert(!strings_equal(lido_static, lido_steered));
  assert_strings_equal(lido_steered, lido_steered_again);
  // Only a play made with no more tiles in the bag than the limit is
  // steered.
  Config *bag_config = create_carry_test_config(false);
  Game *bag_game = game_duplicate(config_get_game(bag_config));
  ErrorStack *bag_error_stack = error_stack_create();
  game_play_n_events(config_get_game_history(bag_config), bag_game, 11, false,
                     bag_error_stack);
  assert(error_stack_is_empty(bag_error_stack));
  error_stack_destroy(bag_error_stack);
  const int lido_bag = game_get_real_bag_size(bag_game);
  game_destroy(bag_game);
  config_destroy(bag_config);
  assert(lido_bag > 1);
  char *lido_at_limit = get_steer_test_leaves(false, lido_bag, no_events, 12);
  char *lido_over_limit =
      get_steer_test_leaves(false, lido_bag - 1, no_events, 12);
  assert_strings_equal(lido_steered, lido_at_limit);
  assert_strings_equal(lido_static, lido_over_limit);
  free(lido_at_limit);
  free(lido_over_limit);
  free(lido_static);
  free(lido_steered);
  free(lido_steered_again);

  // With carry-over, the earlier plays are steered too, and the result does
  // not depend on which of them were inferred before.
  char *lido_carried =
      get_steer_test_leaves(true, INFERENCE_STEER_MAX_MAX_BAG, no_events, 12);
  char *lido_carried_stepped = get_steer_test_leaves(
      true, INFERENCE_STEER_MAX_MAX_BAG, events_8_and_10, 12);
  assert_strings_equal(lido_carried, lido_carried_stepped);
  free(lido_carried);
  free(lido_carried_stepped);

  // An exchange is not steered.
  config = create_carry_test_config(false);
  const int exchange_events = get_carry_test_event(
      config_get_game_history(config), 0, GAME_EVENT_EXCHANGE, -1);
  assert(exchange_events > 0);
  config_destroy(config);
  char *exchange_static =
      get_steer_test_leaves(false, 0, no_events, exchange_events);
  char *exchange_steered = get_steer_test_leaves(
      false, INFERENCE_STEER_MAX_MAX_BAG, no_events, exchange_events);
  assert_strings_equal(exchange_static, exchange_steered);
  free(exchange_static);
  free(exchange_steered);

  // Neither is an inference with a hard margin.
  char *hard_margin_leaves[2] = {NULL, NULL};
  for (int steer_idx = 0; steer_idx < 2; steer_idx++) {
    config = create_carry_test_config(false);
    load_and_exec_config_or_die(
        config, steer_idx == 1 ? "set -inftemp 0 -ima 5 -isteer true "
                                 "-isteerracks 60 -isteerrollouts 3 "
                                 "-isteerbag 1000"
                               : "set -inftemp 0 -ima 5");
    InferenceResults *inference_results = inference_results_create(NULL);
    const error_code_t status =
        infer_for_test_with_history(config, inference_results, 12, NULL);
    assert(status == ERROR_STATUS_SUCCESS);
    hard_margin_leaves[steer_idx] =
        get_inferred_leaves_string(config, inference_results);
    inference_results_destroy(inference_results);
    config_destroy(config);
  }
  assert_strings_equal(hard_margin_leaves[0], hard_margin_leaves[1]);
  free(hard_margin_leaves[0]);
  free(hard_margin_leaves[1]);
}

void test_infer(void) {
  test_inference_carry_tables();
  test_infer_carry();
  test_infer_carry_validity();
  test_choose_infer_carry();
  test_choose_keeps_carry_between_moves();
  test_inference_carry_model_fit();
  test_choose_restores_carry();
  test_inference_loss_model();
  test_infer_steer();
  test_softmax_weights();
  test_infer_exchange_leaves();
  test_infer_divergence_from_draws();
  test_infer_movegen_accounting();
  test_leave_rack_reset();
  test_trivial_random_probability();
  test_infer_rack_overflow();
  test_infer_no_tiles_played_rack_empty();
  test_infer_both_play_and_exchange();
  test_infer_exchange_score_not_zero();
  test_infer_exchange_not_board_is_letter_allowed_in_cross_set();
  test_infer_tiles_played_not_in_bag();
  test_infer_empty_game_history();
  test_infer_exchange_margin();
  test_infer_exchange_cutoff_matches();
  test_infer_preendgame_no_phantom_exchange(false);
  test_infer_preendgame_no_phantom_exchange(true);
  test_infer_reused_context_ignores_peg_adjust();
  test_infer_opening_placement_adjustment_parity(false);
  test_infer_opening_placement_adjustment_parity(true);
  for (int i = 0; i < 2; i++) {
    const bool use_game_history = i == 1;
    test_infer_nonerror_cases(1, use_game_history);
    test_infer_nonerror_cases(2, use_game_history);
    test_infer_nonerror_cases(7, use_game_history);
  }
  test_infer_same_results_for_any_number_of_threads(false);
  test_infer_same_results_for_any_number_of_threads(true);
}
