#include "infer_cube_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/inference_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/alias_method.h"
#include "../src/ent/autoplay_results.h"
#include "../src/ent/cube.h"
#include "../src/ent/cube_strategy.h"
#include "../src/ent/cube_style.h"
#include "../src/ent/encoded_rack.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/inference_args.h"
#include "../src/ent/inference_carry.h"
#include "../src/ent/inference_cube.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/rack.h"
#include "../src/ent/stats.h"
#include "../src/ent/validated_move.h"
#include "../src/impl/config.h"
#include "../src/impl/cube_player.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/inference.h"
#include "../src/impl/rack_draw.h"
#include "../src/str/inference_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The most racks of an inference whose weights are checked one by one.
  MAX_CHECKED_RACKS = 1500,
  // Of the inferences, in points.
  TEST_MARGIN = 10000,
  TEST_TEMPERATURE = 3,
};

static const double TEST_TRUST = 0.6;

// The chance the decision's player gives it when their rack is of no matter,
// as inference_cube.c has it.
static double get_base_rate(const bool is_accept, const bool is_redouble,
                            const int bag_letters,
                            const double public_win_chance) {
  const CubeStrategyRackSpread spread =
      is_accept ? cube_strategy_get_accept_rack_spread(is_redouble, bag_letters,
                                                       public_win_chance)
                : cube_strategy_get_double_rack_spread(is_redouble, bag_letters,
                                                       public_win_chance);
  return fmin(fmax(spread.mean, 0.05), 0.95);
}

static void test_inference_cube_model(void) {
  const CubeStrategyRack weak = {.score = 12.0, .leave_value = -8.0};
  const CubeStrategyRack strong = {.score = 90.0, .is_bingo = true};
  InferenceCubeModel model;
  // No trust, no evidence.
  assert(!inference_cube_model_fill(&model, INFERENCE_CUBE_DOUBLED, false, 40.0,
                                    50, 0.0));
  // Nobody doubles when far behind, whatever their rack, and no rack makes
  // them.
  assert(!inference_cube_model_fill(&model, INFERENCE_CUBE_DID_NOT_DOUBLE,
                                    false, -400.0, 20, 1.0));
  int num_models = 0;
  for (int bag_letters = 1; bag_letters <= 86; bag_letters += 5) {
    for (int lead = -120; lead <= 120; lead += 10) {
      for (int is_redouble = 0; is_redouble < 2; is_redouble++) {
        const bool says_something =
            inference_cube_model_fill(&model, INFERENCE_CUBE_DOUBLED,
                                      is_redouble, lead, bag_letters, 1.0);
        InferenceCubeModel opposite;
        assert(says_something == inference_cube_model_fill(
                                     &opposite, INFERENCE_CUBE_DID_NOT_DOUBLE,
                                     is_redouble, lead, bag_letters, 1.0));
        if (!says_something) {
          continue;
        }
        num_models++;
        const CubeStrategyRack *racks[] = {&weak, &strong};
        for (int rack_idx = 0; rack_idx < 2; rack_idx++) {
          const double likelihood =
              inference_cube_model_get_likelihood(&model, racks[rack_idx]);
          // Even full trust rules no rack out.
          assert(likelihood > 0.0);
          assert(likelihood < 1.0);
          assert(
              within_epsilon(likelihood + inference_cube_model_get_likelihood(
                                              &opposite, racks[rack_idx]),
                             1.0));
        }
      }
    }
  }
  assert(num_models > 100);
  // A little behind, only a strong rack doubles.
  assert(inference_cube_model_fill(&model, INFERENCE_CUBE_DOUBLED, false, -20.0,
                                   45, 1.0));
  assert(inference_cube_model_get_likelihood(&model, &strong) >
         5.0 * inference_cube_model_get_likelihood(&model, &weak));
  // Less trust tells the racks less apart.
  InferenceCubeModel doubtful;
  assert(inference_cube_model_fill(&doubtful, INFERENCE_CUBE_DOUBLED, false,
                                   -20.0, 45, 0.3));
  assert(inference_cube_model_get_likelihood(&doubtful, &strong) <
         inference_cube_model_get_likelihood(&model, &strong));
  assert(inference_cube_model_get_likelihood(&doubtful, &weak) >
         inference_cube_model_get_likelihood(&model, &weak));
}

static Config *create_infer_cube_config(void) {
  // Without the tables that inferences leave out, the cube player values racks
  // exactly as they do.
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 15 -pat none -pegadjust none -cube 64 "
      "-threads 1 -savesettings false");
  load_and_exec_config_or_die(config, "newgame");
  return config;
}

static void play_best(Config *config, const char *rack_command,
                      const bool doubles) {
  assert_config_exec_status(config, rack_command, ERROR_STATUS_SUCCESS);
  if (doubles) {
    assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
    assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  }
  assert_config_exec_status(config, "tcommit", ERROR_STATUS_SUCCESS);
}

// Player 1, player 2, player 1, player 2 and player 1. With doubles, the second
// turn begins with a first double and the third with a redouble.
static void play_test_game(Config *config, const bool doubles) {
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  play_best(config, "rack IIUVWBO", false);
  play_best(config, "rack AEGNTLB", doubles);
  play_best(config, "rack HIIUTSO", doubles);
  play_best(config, "rack DEAAOLP", false);
  play_best(config, "rack NNEKIRO", false);
}

// How an inference is run: the trust, and whether the census values racks.
typedef struct InferCubeRun {
  double trust;
  bool uses_census;
  int num_threads;
  InferenceCarry *carry;
} InferCubeRun;

// Infers the play of the event from the config's game history.
static void infer_event(Config *config, const int event_index,
                        const InferCubeRun *run, InferenceResults *results) {
  char *command = get_formatted_string("goto %d", event_index + 1);
  load_and_exec_config_or_die(config, command);
  free(command);
  const int ld_size = ld_get_size(config_get_ld(config));
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  Rack nontarget_known_rack;
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);
  InferenceArgs args;
  infer_args_fill(&args, 0, int_to_equity(TEST_MARGIN),
                  config_get_game_history(config), config_get_game(config),
                  run->num_threads, 0, 0, config_get_thread_control(config),
                  true, true, 0, 0, 0, &target_played_tiles, &target_known_rack,
                  &nontarget_known_rack);
  args.temperature = int_to_equity(TEST_TEMPERATURE);
  args.cube_trust = run->trust;
  args.use_census_play_scores = run->uses_census;
  args.carry = run->carry;
  ErrorStack *error_stack = error_stack_create();
  infer_without_ctx(&args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  load_and_exec_config_or_die(config, "goto end");
}

// The probability of each rack of an inference, by its item index.
static double *get_probabilities(const InferenceResults *results,
                                 uint32_t *num_items) {
  const AliasMethod *alias_method = inference_results_get_alias_method(results);
  *num_items = alias_method->num_items;
  assert(*num_items > 0);
  double *probabilities = calloc_or_die(*num_items, sizeof(double));
  for (uint32_t item_idx = 0; item_idx < *num_items; item_idx++) {
    const AliasMethodItem *item = &alias_method->items[item_idx];
    probabilities[item_idx] += item->probability / *num_items;
    probabilities[item->alias] += (1.0 - item->probability) / *num_items;
  }
  return probabilities;
}

static void assert_same_probabilities(const InferenceResults *first,
                                      const InferenceResults *second,
                                      const bool expected) {
  uint32_t num_first = 0;
  uint32_t num_second = 0;
  double *first_probabilities = get_probabilities(first, &num_first);
  double *second_probabilities = get_probabilities(second, &num_second);
  assert(num_first == num_second);
  double largest_difference = 0.0;
  for (uint32_t item_idx = 0; item_idx < num_first; item_idx++) {
    largest_difference =
        fmax(largest_difference, fabs(first_probabilities[item_idx] -
                                      second_probabilities[item_idx]));
  }
  assert((largest_difference < 1e-12) == expected);
  free(first_probabilities);
  free(second_probabilities);
}

// The position before the event, with no racks.
static Game *create_game_before_event(const Config *config,
                                      const int event_index) {
  Game *game = game_duplicate(config_get_game(config));
  ErrorStack *error_stack = error_stack_create();
  game_play_n_events(config_get_game_history(config), game, event_index, false,
                     error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return_rack_to_bag(game, 0);
  return_rack_to_bag(game, 1);
  return game;
}

// How likely the cube player, asked in the position before the event with the
// rack in player_index's hands, makes what was done there.
static double get_cube_player_likelihood(const Config *config,
                                         const int event_index, Game *game,
                                         const int player_index,
                                         const Rack *rack) {
  const GameHistory *game_history = config_get_game_history(config);
  const GameEvent *event = game_history_get_event(game_history, event_index);
  const bool is_accept = game_event_get_player_index(event) != player_index;
  Cube cube;
  assert(game_history_get_cube_before_event(game_history, event_index, &cube));
  const bool is_redouble = cube.holder_index != CUBE_NO_PLAYER;
  assert(draw_rack_from_bag(game, player_index, rack));
  CubePlayer *cube_player =
      cube_player_create(&(CubeStyle){.type = CUBE_STYLE_MIXED}, NULL, 1);
  CubeDecision decision;
  if (is_accept) {
    cube_player_decide_accept(cube_player, game, &cube, &decision);
  } else {
    cube_player_decide_double(cube_player, game, &cube, &decision);
  }
  cube_player_destroy(cube_player);
  const double base_rate =
      get_base_rate(is_accept, is_redouble, game_get_real_bag_size(game),
                    decision.public_win_chance);
  return_rack_to_bag(game, player_index);
  const double probability =
      TEST_TRUST * decision.probability + (1.0 - TEST_TRUST) * base_rate;
  return is_accept || game_event_get_began_with_double(event)
             ? probability
             : 1.0 - probability;
}

// Infers the play of the event with the cube and without, and checks that each
// rack's weight changes by the cube player's own likelihood of what the target
// did: before the play, and on the turn before if the other player doubled.
static void assert_weights_follow_cube_player(Config *config,
                                              const int event_index,
                                              const bool uses_census) {
  InferCubeRun run = {
      .trust = 0.0, .uses_census = uses_census, .num_threads = 1};
  InferenceResults *without_cube = inference_results_create(NULL);
  infer_event(config, event_index, &run, without_cube);
  const InferenceCubeUse no_use = inference_results_get_cube_use(without_cube);
  assert(!no_use.goes_by_double);
  assert(!no_use.goes_by_accept);
  run.trust = TEST_TRUST;
  InferenceResults *with_cube = inference_results_create(NULL);
  infer_event(config, event_index, &run, with_cube);

  const GameHistory *game_history = config_get_game_history(config);
  const GameEvent *event = game_history_get_event(game_history, event_index);
  const int target_index = game_event_get_player_index(event);
  const bool accepted = event_index > 0 &&
                        game_event_get_began_with_double(game_history_get_event(
                            game_history, event_index - 1));
  const InferenceCubeUse use = inference_results_get_cube_use(with_cube);
  assert(use.goes_by_double);
  assert(use.doubled == game_event_get_began_with_double(event));
  assert(use.goes_by_accept == accepted);

  Rack played;
  rack_set_dist_size_and_reset(&played, ld_get_size(config_get_ld(config)));
  rack_copy(&played, inference_results_get_target_played_tiles(with_cube));
  assert(!rack_is_empty(&played));
  assert(rack_get_total_letters(&played) < RACK_SIZE);
  Game *game = create_game_before_event(config, event_index);
  Game *double_game =
      accepted ? create_game_before_event(config, event_index - 1) : NULL;

  uint32_t num_items = 0;
  uint32_t num_items_with_cube = 0;
  double *off = get_probabilities(without_cube, &num_items);
  double *with = get_probabilities(with_cube, &num_items_with_cube);
  assert(num_items == num_items_with_cube);
  const AliasMethod *alias_method =
      inference_results_get_alias_method(with_cube);
  const uint32_t stride = num_items / MAX_CHECKED_RACKS + 1;
  double scale = 0.0;
  double lowest = INFINITY;
  double highest = 0.0;
  for (uint32_t item_idx = 0; item_idx < num_items; item_idx += stride) {
    if (off[item_idx] < 1e-9) {
      continue;
    }
    Rack rack;
    rack_set_dist_size_and_reset(&rack, ld_get_size(config_get_ld(config)));
    rack_decode(&alias_method->items[item_idx].rack, &rack);
    for (int ml = 0; ml < rack_get_dist_size(&rack); ml++) {
      rack_add_letters(&rack, ml, rack_get_letter(&played, ml));
    }
    assert(rack_get_total_letters(&rack) == RACK_SIZE);
    double likelihood = get_cube_player_likelihood(config, event_index, game,
                                                   target_index, &rack);
    if (accepted) {
      likelihood *= get_cube_player_likelihood(
          config, event_index - 1, double_game, target_index, &rack);
    }
    // The same for every rack.
    const double rack_scale = with[item_idx] / off[item_idx] / likelihood;
    if (scale == 0.0) {
      scale = rack_scale;
    }
    assert(fabs(rack_scale / scale - 1.0) < 1e-4);
    lowest = fmin(lowest, likelihood);
    highest = fmax(highest, likelihood);
  }
  // It tells racks apart.
  assert(highest > 1.1 * lowest);
  free(off);
  free(with);
  game_destroy(game);
  game_destroy(double_game);
  inference_results_destroy(without_cube);
  inference_results_destroy(with_cube);
}

static void test_infer_cube_weights(void) {
  Config *config = create_infer_cube_config();
  play_test_game(config, true);
  for (int uses_census = 0; uses_census < 2; uses_census++) {
    // A first double; a redouble by the player who had just accepted it; no
    // double from the player who had just accepted that; and a turn that only
    // the other player could have begun with a double.
    assert_weights_follow_cube_player(config, 1, uses_census);
    assert_weights_follow_cube_player(config, 2, uses_census);
    assert_weights_follow_cube_player(config, 3, uses_census);
  }
  InferCubeRun run = {.trust = 0.0, .uses_census = true, .num_threads = 1};
  InferenceResults *without_cube = inference_results_create(NULL);
  infer_event(config, 4, &run, without_cube);
  run.trust = TEST_TRUST;
  InferenceResults *with_cube = inference_results_create(NULL);
  infer_event(config, 4, &run, with_cube);
  assert_same_probabilities(without_cube, with_cube, true);
  inference_results_destroy(without_cube);
  inference_results_destroy(with_cube);
  config_destroy(config);
}

// Neither trust in a game without a cube nor a cube without trust changes an
// inference, and neither does the number of threads.
static void test_infer_cube_off(void) {
  Config *config = create_infer_cube_config();
  play_test_game(config, true);
  InferenceResults *no_trust = inference_results_create(NULL);
  InferCubeRun run = {.trust = 0.0, .uses_census = true, .num_threads = 1};
  infer_event(config, 3, &run, no_trust);
  InferenceResults *with_cube = inference_results_create(NULL);
  run.trust = TEST_TRUST;
  infer_event(config, 3, &run, with_cube);
  assert_same_probabilities(no_trust, with_cube, false);

  InferenceResults *threaded = inference_results_create(NULL);
  run.num_threads = 3;
  infer_event(config, 3, &run, threaded);
  run.num_threads = 1;
  const Stat *one_thread_leaves =
      inference_results_get_equity_values(with_cube, INFERENCE_TYPE_LEAVE);
  const Stat *threaded_leaves =
      inference_results_get_equity_values(threaded, INFERENCE_TYPE_LEAVE);
  assert(fabs(stat_get_mean(one_thread_leaves) -
              stat_get_mean(threaded_leaves)) < 1e-9);
  assert(stat_get_num_samples(one_thread_leaves) ==
         stat_get_num_samples(threaded_leaves));

  // The same plays with no cube.
  load_and_exec_config_or_die(config, "set -cube 0");
  play_test_game(config, false);
  InferenceResults *no_cube = inference_results_create(NULL);
  infer_event(config, 3, &run, no_cube);
  assert_same_probabilities(no_trust, no_cube, true);
  inference_results_destroy(no_trust);
  inference_results_destroy(with_cube);
  inference_results_destroy(threaded);
  inference_results_destroy(no_cube);
  config_destroy(config);
}

// The carry-over from the earlier plays holds what was done with the cube
// then, whether they are inferred turn by turn or all at once, and is not
// taken from an inference with another trust.
static void test_infer_cube_carry(void) {
  Config *config = create_infer_cube_config();
  play_test_game(config, true);
  InferenceCarry *one_carry = inference_carry_create();
  InferCubeRun run = {.trust = TEST_TRUST,
                      .uses_census = true,
                      .num_threads = 1,
                      .carry = one_carry};
  InferenceResults *at_once = inference_results_create(NULL);
  infer_event(config, 3, &run, at_once);

  InferenceCarry *turn_carry = inference_carry_create();
  InferenceResults *turn_by_turn = inference_results_create(NULL);
  run.carry = turn_carry;
  infer_event(config, 1, &run, turn_by_turn);
  infer_event(config, 3, &run, turn_by_turn);
  assert_same_probabilities(at_once, turn_by_turn, true);

  // One that begins with a table made without the cube makes its own.
  InferenceCarry *other_carry = inference_carry_create();
  InferenceResults *after_other = inference_results_create(NULL);
  run.carry = other_carry;
  run.trust = 0.0;
  infer_event(config, 1, &run, after_other);
  infer_event(config, 3, &run, after_other);
  assert_same_probabilities(at_once, after_other, false);
  run.trust = TEST_TRUST;
  infer_event(config, 3, &run, after_other);
  assert_same_probabilities(at_once, after_other, true);

  // The first play's double weighs on the second's inference, and not only the
  // cube's part in the second.
  InferenceResults *without_carry = inference_results_create(NULL);
  run.carry = NULL;
  infer_event(config, 3, &run, without_carry);
  assert_same_probabilities(at_once, without_carry, false);

  inference_carry_destroy(one_carry);
  inference_carry_destroy(turn_carry);
  inference_carry_destroy(other_carry);
  inference_results_destroy(at_once);
  inference_results_destroy(turn_by_turn);
  inference_results_destroy(after_other);
  inference_results_destroy(without_carry);
  config_destroy(config);
}

// A caller without a game history gives what was done with the cube itself.
static void test_infer_cube_without_history(void) {
  Config *config = create_infer_cube_config();
  play_test_game(config, true);
  const int event_index = 2;
  InferCubeRun run = {
      .trust = TEST_TRUST, .uses_census = true, .num_threads = 1};
  InferenceResults *from_history = inference_results_create(NULL);
  infer_event(config, event_index, &run, from_history);

  GameHistory *game_history = config_get_game_history(config);
  const GameEvent *event = game_history_get_event(game_history, event_index);
  const Move *move = validated_moves_get_move(game_event_get_vms(event), 0);
  Game *game = create_game_before_event(config, event_index);
  Game *double_game = create_game_before_event(config, event_index - 1);
  Rack played;
  rack_set_dist_size_and_reset(&played, ld_get_size(config_get_ld(config)));
  rack_copy(&played, inference_results_get_target_played_tiles(from_history));
  // The observer's, which they play from next.
  Rack observer_rack;
  rack_copy(&observer_rack, game_event_get_const_rack(game_history_get_event(
                                game_history, event_index + 1)));
  Rack no_tiles;
  rack_set_dist_size_and_reset(&no_tiles, ld_get_size(config_get_ld(config)));
  InferenceArgs args;
  infer_args_fill(&args, 0, int_to_equity(TEST_MARGIN), NULL, game, 1, 0, 0,
                  config_get_thread_control(config), false, true,
                  game_event_get_player_index(event), move_get_score(move), 0,
                  &played, &no_tiles, &observer_rack);
  args.temperature = int_to_equity(TEST_TEMPERATURE);
  args.cube_trust = TEST_TRUST;
  args.cube_action = (InferenceCubeAction){.could_double = true,
                                           .doubled = true,
                                           .is_redouble = true,
                                           .accepted = true,
                                           .accepted_redouble = false,
                                           .accepted_position = double_game};
  ErrorStack *error_stack = error_stack_create();
  InferenceResults *from_args = inference_results_create(NULL);
  infer_without_ctx(&args, from_args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert_same_probabilities(from_history, from_args, true);

  // Told nothing, it says nothing.
  args.cube_action = (InferenceCubeAction){0};
  infer_without_ctx(&args, from_args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert_same_probabilities(from_history, from_args, false);
  const InferenceCubeUse use = inference_results_get_cube_use(from_args);
  assert(!use.goes_by_double);
  assert(!use.goes_by_accept);
  error_stack_destroy(error_stack);
  inference_results_destroy(from_history);
  inference_results_destroy(from_args);
  game_destroy(game);
  game_destroy(double_game);
  config_destroy(config);
}

// The event at event_index of the config's game goes by these, as the output
// says.
static void assert_cube_row(Config *config, const int event_index,
                            const char *expected_row) {
  const InferCubeRun run = {
      .trust = TEST_TRUST, .uses_census = true, .num_threads = 1};
  InferenceResults *results = inference_results_create(NULL);
  infer_event(config, event_index, &run, results);
  StringBuilder *description = string_builder_create();
  string_builder_add_inference(description, results, config_get_ld(config), 1,
                               false);
  if (expected_row == NULL) {
    assert(!has_substring(string_builder_peek(description), "cube"));
  } else {
    assert(has_substring(string_builder_peek(description), expected_row));
  }
  string_builder_destroy(description);
  inference_results_destroy(results);
}

static void test_infer_cube_events(void) {
  Config *config = create_infer_cube_config();
  play_test_game(config, true);
  assert_cube_row(config, 1, "Doubling cube: doubled");
  assert_cube_row(config, 2, "Doubling cube: accepted, then doubled");
  assert_cube_row(config, 3, "Doubling cube: accepted, then did not double");
  assert_cube_row(config, 4, NULL);

  // A phony that is challenged off keeps its turn's double, which the other
  // player accepted with the rack of their play after it.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  play_best(config, "rack IIUVWBO", false);
  assert_config_exec_status(config, "rack AEGNTLB", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit 9G GAB", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "challenge", ERROR_STATUS_SUCCESS);
  play_best(config, "rack HIIUTSO", false);
  assert_cube_row(config, 3, "Doubling cube: accepted, then did not double");
  config_destroy(config);
}

// The infer command goes by the cube as far as -icube says.
static void test_infer_cube_command(void) {
  Config *config = create_infer_cube_config();
  play_test_game(config, true);
  load_and_exec_config_or_die(config,
                              "set -inftemp 3 -imargin 10000 -ibelief false "
                              "-icarry false -icube1 1 -icube2 1");
  load_and_exec_config_or_die(config, "goto 3");
  load_and_exec_config_or_die(config, "infer");
  const InferenceResults *results = config_get_inference_results(config);
  InferenceCubeUse use = inference_results_get_cube_use(results);
  assert(!use.goes_by_double);
  assert(!use.goes_by_accept);
  load_and_exec_config_or_die(config, "infer -icube 0.6");
  use = inference_results_get_cube_use(results);
  assert(use.goes_by_double);
  assert(use.doubled);
  assert(use.goes_by_accept);

  InferCubeRun run = {
      .trust = TEST_TRUST, .uses_census = true, .num_threads = 1};
  InferenceResults *expected = inference_results_create(NULL);
  infer_event(config, 2, &run, expected);
  assert_same_probabilities(expected, results, true);
  run.trust = 0.0;
  infer_event(config, 2, &run, expected);
  assert_same_probabilities(expected, results, false);

  // A play of the whole rack leaves nothing to infer.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  play_best(config, "rack IIUVWBO", true);
  play_best(config, "rack AEINRST", true);
  load_and_exec_config_or_die(config, "infer");
  use = inference_results_get_cube_use(results);
  assert(!use.goes_by_double);
  assert(!use.goes_by_accept);
  inference_results_destroy(expected);
  config_destroy(config);
}

static char *run_sims(Config *config, const char *options) {
  char *command = get_formatted_string(
      "autoplay games 3 -gp false -seed 11 -mtmode pgp %s", options);
  load_and_exec_config_or_die(config, command);
  free(command);
  return autoplay_results_to_string(config_get_autoplay_results(config),
                                    /*human_readable=*/false,
                                    /*show_divergent=*/false);
}

// Autoplay's simming players infer from the cube, however many threads play.
static void test_infer_cube_autoplay(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 3 "
      "-plies 2 -iterations 15 -minplayiterations 3 -scond none -sinfer true "
      "-ibelief false -isteer false -inftemp 4 -ima 1000 -cube 64 -threads 3 "
      "-savesettings false");
  char *without_trust = run_sims(config, "-icube 0");
  char *with_trust = run_sims(config, "-icube 1");
  assert(!strings_equal(without_trust, with_trust));
  char *one_thread = run_sims(config, "-icube 1 -threads 1");
  assert_strings_equal(with_trust, one_thread);
  // A player's trust is in the other's use of the cube, for their own
  // inferences.
  char *first_infers = run_sims(config, "-icube 0 -si2 false");
  char *second_trusts = run_sims(config, "-icube1 0 -icube2 1");
  char *first_trusts = run_sims(config, "-icube1 1 -icube2 0");
  assert_strings_equal(first_infers, second_trusts);
  assert(!strings_equal(first_infers, first_trusts));
  free(first_infers);
  free(second_trusts);
  free(first_trusts);
  free(without_trust);
  free(with_trust);
  free(one_thread);
  config_destroy(config);
}

void test_infer_cube(void) {
  test_inference_cube_model();
  if (BOARD_DIM != 15) {
    // The games are played on a 15 by 15 board.
    return;
  }
  test_infer_cube_events();
  test_infer_cube_weights();
  test_infer_cube_off();
  test_infer_cube_carry();
  test_infer_cube_without_history();
  test_infer_cube_command();
  test_infer_cube_autoplay();
}
