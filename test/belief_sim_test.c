#include "belief_sim_test.h"

#include "../src/def/game_history_defs.h"
#include "../src/ent/alias_method.h"
#include "../src/ent/encoded_rack.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/move.h"
#include "../src/ent/validated_move.h"
#include "../src/impl/belief_features.h"
#include "../src/impl/belief_sim.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/util/io_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
  // The events of success.gcg before its phony, all tile placements.
  BELIEF_SIM_TEST_EVENTS = 22,
  BELIEF_SIM_TEST_SEED = 17,
  BELIEF_SIM_TEST_THREADS = 2,
  BELIEF_SIM_TEST_LEAVES = 10,
  // Too few inferences would mean the networks were not asked.
  BELIEF_SIM_TEST_MIN_INFERRED = 15,
};

static void assert_same_inference(const InferenceResults *left,
                                  const InferenceResults *right) {
  const AliasMethod *left_racks = inference_results_get_alias_method(left);
  const AliasMethod *right_racks = inference_results_get_alias_method(right);
  assert(left_racks->num_items > 0);
  assert(left_racks->num_items == right_racks->num_items);
  for (uint32_t item_idx = 0; item_idx < left_racks->num_items; item_idx++) {
    assert(left_racks->items[item_idx].count ==
           right_racks->items[item_idx].count);
    assert(memcmp(&left_racks->items[item_idx].rack,
                  &right_racks->items[item_idx].rack,
                  sizeof(EncodedRack)) == 0);
  }
}

void test_belief_sim_record(void) {
  Config *config = config_create_or_die("set -lex NWL23 -threads 1");
  load_and_exec_config_or_die(config, "load testdata/gcgs/success.gcg");
  ErrorStack *error_stack = error_stack_create();
  BeliefSim *from_history =
      belief_sim_create(config_get_data_paths(config), "NWL23", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("the belief record test needs the NWL23 belief networks");
  }
  BeliefSim *from_record = belief_sim_create_sharing_networks(from_history);

  GameHistory *game_history = config_get_game_history(config);
  Game *game = game_duplicate(config_get_game(config));
  Game *game_before = game_duplicate(game);
  InferenceResults *history_results = inference_results_create(NULL);
  InferenceResults *record_results = inference_results_create(NULL);
  BeliefRecord record;
  game_play_n_events(game_history, game, 0, false, error_stack);
  assert(error_stack_is_empty(error_stack));
  belief_record_reset(&record, game);
  int num_inferred = 0;
  for (int event_idx = 0; event_idx < BELIEF_SIM_TEST_EVENTS; event_idx++) {
    game_history_goto(game_history, event_idx, error_stack);
    game_play_n_events(game_history, game_before, event_idx, false,
                       error_stack);
    assert(error_stack_is_empty(error_stack));
    const GameEvent *event = game_history_get_event(game_history, event_idx);
    belief_record_add_move(
        &record, game_before,
        validated_moves_get_move(game_event_get_vms(event), 0));
    game_history_goto(game_history, event_idx + 1, error_stack);
    game_play_n_events(game_history, game, event_idx + 1, false, error_stack);
    assert(error_stack_is_empty(error_stack));

    const bool history_used = belief_sim_infer(
        from_history, game_history, game, NULL, BELIEF_SIM_TEST_THREADS,
        BELIEF_SIM_TEST_SEED, BELIEF_SIM_TEST_LEAVES, history_results, NULL);
    // Racks for both players, which the record's caller knows and the
    // networks must not read.
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      const int on_turn_idx = game_get_player_on_turn_index(game);
      if (player_idx != on_turn_idx) {
        return_rack_to_bag(game, player_idx);
        draw_to_full_rack(game, player_idx);
      }
      return_rack_to_bag(game_before, player_idx);
      draw_to_full_rack(game_before, player_idx);
    }
    BeliefSimReport report;
    const bool record_used = belief_sim_infer_record(
        from_record, &record, game_before, game, BELIEF_SIM_TEST_THREADS,
        BELIEF_SIM_TEST_SEED, BELIEF_SIM_TEST_LEAVES, record_results, &report);
    assert(history_used == record_used);
    assert((report.status == BELIEF_SIM_STATUS_USED) == record_used);
    if (record_used) {
      assert_same_inference(history_results, record_results);
      num_inferred++;
    }
  }
  assert(num_inferred >= BELIEF_SIM_TEST_MIN_INFERRED);

  // The player to move is not asked about their own move.
  game_copy(game_before, game);
  game_set_player_on_turn_index(game, 1 - game_get_player_on_turn_index(game));
  assert(!belief_sim_infer_record(
      from_record, &record, game_before, game, BELIEF_SIM_TEST_THREADS,
      BELIEF_SIM_TEST_SEED, BELIEF_SIM_TEST_LEAVES, record_results, NULL));

  inference_results_destroy(history_results);
  inference_results_destroy(record_results);
  game_destroy(game);
  game_destroy(game_before);
  belief_sim_destroy(from_record);
  belief_sim_destroy(from_history);
  error_stack_destroy(error_stack);
  config_destroy(config);
}
