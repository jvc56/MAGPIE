#include "pat_eval_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/pat_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/kwg.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/pat.h"
#include "../src/ent/pat_eval.h"
#include "../src/ent/pat_features.h"
#include "../src/ent/pat_lexicon.h"
#include "../src/ent/player.h"
#include "../src/ent/players_data.h"
#include "../src/ent/rack.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/util/io_util.h"
#include "pat_test_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

// A lone Q on A7, directly above the A8 triple word square: A8 hooks a row
// play with exactly the unseen Is (CSW21's only Q? word is QI).
#define PAT_EVAL_Q_CGP                                                         \
  "cgp 15/15/15/15/15/15/Q14/15/15/15/15/15/15/15/15 / 0/0 0"

enum {
  // One point per unseen tile that fits a triple word hook one tile away.
  PAT_EVAL_TEST_HOOK_WEIGHT = -1000,
  PAT_EVAL_TEST_MOVE_CAPACITY = 60000,
  PAT_EVAL_TEST_A8_ROW = 7,
  // One point per unseen tile that could extend a floater run toward a
  // triple word square.
  PAT_EVAL_TEST_FLOAT_WEIGHT = -1000,
  PAT_EVAL_TEST_FLOAT_D3 = 2,
  // The walk check: its self-play games, how many turns of each it checks and
  // how many moves of each turn, the most negative weight, and how many of the
  // best moves the games choose from.
  PAT_WALK_TEST_GAMES = 20,
  // One game in this many has its boards scored with woadwage's words.
  PAT_WALK_TEST_WOADWAGE_STRIDE = 5,
  PAT_WALK_TEST_MAX_TURNS = 40,
  PAT_WALK_TEST_MOVES_PER_TURN = 60,
  PAT_WALK_TEST_MAX_WEIGHT = 3000,
  PAT_WALK_TEST_PLAY_CHOICES = 12,
  // The lane bound check: the most a stage scales the terms by, in
  // thousandths.
  PAT_BOUND_TEST_MAX_STAGE_SCALE = 3000,
};

static MoveList *pat_eval_test_generate(const Game *game) {
  MoveList *move_list = move_list_create(PAT_EVAL_TEST_MOVE_CAPACITY);
  const MoveGenArgs args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&args);
  return move_list;
}

// Whether the move puts a fresh tile on (row, col) or beside it, and
// whether any fresh tile lies within reach of a triple word square other
// than A8.
static void pat_eval_test_move_squares(const Move *move, int row, int col,
                                       bool *covers, bool *beside,
                                       bool *near_other) {
  *covers = false;
  *beside = false;
  *near_other = false;
  const bool vertical = board_is_dir_vertical(move_get_dir(move));
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    if (move_get_tile(move, tile_idx) == PLAYED_THROUGH_MARKER) {
      continue;
    }
    const int tile_row = move_get_row_start(move) + (vertical ? tile_idx : 0);
    const int tile_col = move_get_col_start(move) + (vertical ? 0 : tile_idx);
    const int row_distance = abs(tile_row - row);
    const int col_distance = abs(tile_col - col);
    if (row_distance + col_distance == 0) {
      *covers = true;
    } else if (row_distance + col_distance == 1) {
      *beside = true;
    }
    if (tile_row <= 1 || tile_row >= BOARD_DIM - 2 || tile_col >= 6) {
      *near_other = true;
    }
  }
}

// Worked by hand on the Q board with only hook_d1 weighted: the rack holds
// two of the nine Is, so A8's hook is worth 7 unseen tiles and the position
// baseline is -7000. A move covering A8 removes the only charged unit (0);
// a move that places nothing on or beside A8 leaves its cross set as it
// was (-7000), while one beside it creates a column hook there too. Every
// move's bound, and its lane's bound, is at least its exact term.
static void test_pat_eval_hand_position(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, PAT_EVAL_Q_CGP);
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const Player *player = game_get_player(game, 0);
  rack_set_to_string(ld, player_get_rack(player), "IIAEORS");
  PATWeights *pat = pat_test_create_prepared("eval_hand", game);
  pat_set_weight(pat, PAT_FEATURE_HOOK_START, PAT_EVAL_TEST_HOOK_WEIGHT);

  PATEvalContext *pat_eval_ctx = malloc_or_die(sizeof(PATEvalContext));
  pat_eval_context_load(pat_eval_ctx, pat,
                        board_get_readonly_lanes(game_get_board(game), 0), ld,
                        player_get_rack(player), PAT_CLASS_MASK_ALL, RACK_SIZE);
  pat_eval_context_set_kwg(pat_eval_ctx, player_get_kwg(player),
                           GAME_VARIANT_CLASSIC);
  assert(pat_eval_ctx->pre_penalty == 7 * PAT_EVAL_TEST_HOOK_WEIGHT);
  assert(pat_eval_non_placement_penalty(pat_eval_ctx) ==
         7 * PAT_EVAL_TEST_HOOK_WEIGHT);
  assert(pat_eval_utility_bound(pat_eval_ctx) == 0);
  assert(pat_eval_context_get_active_classes(pat_eval_ctx) ==
         PAT_CLASS_MASK_TWS_ONLY);

  MoveList *move_list = pat_eval_test_generate(game);
  const int num_moves = move_list_get_count(move_list);
  int covering = 0;
  int leaving = 0;
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    Rack leave;
    get_leave_for_move(move, game, &leave);
    const Equity exact = pat_eval_move_penalty(pat_eval_ctx, move, &leave);
    assert(exact <= 0);
    assert(exact <= pat_eval_move_penalty_bound(pat_eval_ctx, move, &leave));
    assert(exact <= pat_eval_move_penalty_bound(pat_eval_ctx, move, NULL));
    pat_test_assert_capped_penalty(pat_eval_ctx, move, &leave, exact);
    if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
      assert(exact == 7 * PAT_EVAL_TEST_HOOK_WEIGHT);
      continue;
    }
    const int dir = move_get_dir(move);
    const int lane = board_is_dir_vertical(dir) ? move_get_col_start(move)
                                                : move_get_row_start(move);
    assert(exact <= pat_eval_lane_penalty_bound(pat_eval_ctx, dir, lane));
    bool covers_a8;
    bool beside_a8;
    bool near_other;
    pat_eval_test_move_squares(move, PAT_EVAL_TEST_A8_ROW, 0, &covers_a8,
                               &beside_a8, &near_other);
    if (near_other) {
      continue;
    }
    if (covers_a8) {
      assert(exact == 0);
      covering++;
    } else if (beside_a8) {
      assert(exact < 7 * PAT_EVAL_TEST_HOOK_WEIGHT);
    } else {
      assert(exact == 7 * PAT_EVAL_TEST_HOOK_WEIGHT);
      leaving++;
    }
  }
  assert(covering > 0);
  assert(leaving > 0);
  move_list_destroy(move_list);
  free(pat_eval_ctx);
  pat_destroy(pat);
  config_destroy(config);
}

// The runtime class mask: a class it excludes is treated like one the file
// leaves unweighted, and the context reports only the classes it applies.
static void test_pat_eval_class_masks(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, PAT_EVAL_Q_CGP);
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  Rack *rack = rack_create(ld_get_size(ld));
  rack_set_to_string(ld, rack, "IIAEORS");
  PATWeights *pat = pat_test_create_prepared("eval_masks", game);
  pat_set_weight(pat, PAT_FEATURE_HOOK_START, PAT_EVAL_TEST_HOOK_WEIGHT);
  // No double word square here is a hook, so this weight charges nothing
  // but still marks the class as weighted.
  pat_set_weight(pat, PAT_FEATURE_DWS_HOOK_START, PAT_EVAL_TEST_HOOK_WEIGHT);
  const uint32_t dws_bit = 1U << PAT_PREMIUM_DWS;
  const struct {
    uint32_t enabled;
    uint32_t active;
    Equity baseline;
  } cases[] = {
      {PAT_CLASS_MASK_ALL, PAT_CLASS_MASK_TWS_ONLY | dws_bit,
       7 * PAT_EVAL_TEST_HOOK_WEIGHT},
      {PAT_CLASS_MASK_TWS_ONLY, PAT_CLASS_MASK_TWS_ONLY,
       7 * PAT_EVAL_TEST_HOOK_WEIGHT},
      {PAT_CLASS_MASK_ALL & ~PAT_CLASS_MASK_TWS_ONLY, dws_bit, 0},
      {0, 0, 0},
  };
  PATEvalContext *pat_eval_ctx = malloc_or_die(sizeof(PATEvalContext));
  for (size_t case_idx = 0; case_idx < sizeof(cases) / sizeof(cases[0]);
       case_idx++) {
    pat_eval_context_load(pat_eval_ctx, pat,
                          board_get_readonly_lanes(game_get_board(game), 0), ld,
                          rack, cases[case_idx].enabled, RACK_SIZE);
    assert(pat_eval_context_get_active_classes(pat_eval_ctx) ==
           cases[case_idx].active);
    assert(pat_eval_non_placement_penalty(pat_eval_ctx) ==
           cases[case_idx].baseline);
  }
  // A disabled context applies nothing.
  pat_eval_context_disable(pat_eval_ctx);
  assert(pat_eval_non_placement_penalty(pat_eval_ctx) == 0);
  assert(pat_eval_context_get_active_classes(pat_eval_ctx) == 0);
  assert(pat_eval_lane_penalty_bound(pat_eval_ctx, 0, 0) == 0);
  assert(pat_eval_non_placement_penalty(NULL) == 0);
  free(pat_eval_ctx);
  rack_destroy(rack);
  pat_destroy(pat);
  config_destroy(config);
}

static void assert_pat_move_lists_equal(const MoveList *first,
                                        const MoveList *second) {
  const int num_moves = move_list_get_count(first);
  assert(num_moves == move_list_get_count(second));
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *first_move = move_list_get_move(first, move_idx);
    const Move *second_move = move_list_get_move(second, move_idx);
    assert(compare_moves_without_equity(first_move, second_move, true) == -1);
    assert(move_get_equity(first_move) == move_get_equity(second_move));
  }
}

// Movegen applies PAT only while the bag has tiles: with the Q board's hook
// weighted, some move's equity changes while tiles remain, and none does
// once the bag is empty.
static void test_pat_eval_empty_bag(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, PAT_EVAL_Q_CGP);
  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  PlayersData *players_data = config_get_players_data(config);
  Player *player = game_get_player(game, 0);
  rack_set_to_string(ld, player_get_rack(player), "IIAEORS");
  PATWeights *pat = pat_test_create_prepared("eval_empty_bag", game);
  pat_set_weight(pat, PAT_FEATURE_HOOK_START, PAT_EVAL_TEST_HOOK_WEIGHT);

  MoveList *lists[2][2];
  for (int empty_bag = 0; empty_bag < 2; empty_bag++) {
    if (empty_bag) {
      Bag *bag = game_get_bag(game);
      while (bag_get_letters(bag) > 0) {
        bag_draw_random_letter(bag, 1);
      }
    }
    for (int with_pat = 0; with_pat < 2; with_pat++) {
      players_data_set_data(players_data, PLAYERS_DATA_TYPE_PAT, 0,
                            with_pat ? pat : NULL);
      player_update(players_data, player);
      lists[empty_bag][with_pat] = pat_eval_test_generate(game);
    }
  }
  const int num_moves = move_list_get_count(lists[0][0]);
  assert(num_moves == move_list_get_count(lists[0][1]));
  int changed = 0;
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *without = move_list_get_move(lists[0][0], move_idx);
    for (int other_idx = 0; other_idx < num_moves; other_idx++) {
      const Move *with = move_list_get_move(lists[0][1], other_idx);
      if (compare_moves_without_equity(without, with, true) == -1) {
        changed += move_get_equity(without) != move_get_equity(with);
        break;
      }
    }
  }
  assert(changed > 0);
  assert_pat_move_lists_equal(lists[1][0], lists[1][1]);
  players_data_set_data(players_data, PLAYERS_DATA_TYPE_PAT, 0, NULL);
  player_update(players_data, player);
  for (int empty_bag = 0; empty_bag < 2; empty_bag++) {
    for (int with_pat = 0; with_pat < 2; with_pat++) {
      move_list_destroy(lists[empty_bag][with_pat]);
    }
  }
  pat_destroy(pat);
  config_destroy(config);
}

// Class lists parse to masks and print back in canonical order.
static void test_pat_eval_class_names(void) {
  ErrorStack *error_stack = error_stack_create();
  const struct {
    const char *input;
    const char *canonical;
  } cases[] = {
      {"all", "all"},
      {"none", "none"},
      {"tws", "tws"},
      {"qls,tws", "tws,qls"},
      {"windows,dls,tws", "tws,dls,windows"},
      {"tws,dws,tls,dls,qws,qls,windows", "all"},
  };
  for (size_t case_idx = 0; case_idx < sizeof(cases) / sizeof(cases[0]);
       case_idx++) {
    const uint32_t mask =
        pat_parse_classes_mask(cases[case_idx].input, error_stack);
    assert(error_stack_is_empty(error_stack));
    char *printed = pat_classes_mask_to_string(mask);
    assert_strings_equal(printed, cases[case_idx].canonical);
    free(printed);
  }
  assert(pat_parse_classes_mask("tws,bogus", error_stack) == 0);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PAT_INVALID_CLASSES_ARG);
  error_stack_reset(error_stack);
  error_stack_destroy(error_stack);
}

// The PAT usage options: the defaults, and the class-list options reading
// and rejecting class names.
static void test_pat_eval_usage_options(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -patrolloutclasses none -patrolloutclasses2 tws");
  const PlayersData *players_data = config_get_players_data(config);
  assert(!players_data_get_pat_candidates_disabled(players_data, 0));
  assert(!players_data_get_pat_rollout_disabled(players_data, 0));
  assert(players_data_get_pat_disabled_classes_mask(players_data, 0) == 0);
  assert(players_data_get_pat_rollout_disabled_classes_mask(players_data, 0) ==
         PAT_CLASS_MASK_ALL);
  assert(players_data_get_pat_rollout_disabled_classes_mask(players_data, 1) ==
         (PAT_CLASS_MASK_ALL & ~PAT_CLASS_MASK_TWS_ONLY));
  ErrorStack *error_stack = error_stack_create();
  config_load_command(config, "set -patclasses tws,bogus", error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PAT_INVALID_CLASSES_ARG);
  error_stack_reset(error_stack);
  config_load_command(config, "set -patrolloutclasses bogus", error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PAT_INVALID_CLASSES_ARG);
  error_stack_reset(error_stack);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The penalty of the move on an empty CSW24 board, from player 0's rack
// ACEHMRS, under the given float_flex weights and exact_fresh_runs setting.
static Equity pat_eval_test_fresh_run_penalty(const char *move_string,
                                              bool exact_fresh_runs,
                                              int float_flex_d1,
                                              int float_flex_d3) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, "new");
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const Player *player = game_get_player(game, 0);
  rack_set_to_string(ld, player_get_rack(player), "ACEHMRS");
  PATWeights *pat = pat_test_create_prepared("eval_fresh_runs", game);
  pat_set_lexicon_floaters(pat, true);
  pat_set_exact_fresh_runs(pat, exact_fresh_runs);
  pat_set_weight(pat, PAT_FEATURE_FLOAT_FLEX_START, float_flex_d1);
  pat_set_weight(pat, PAT_FEATURE_FLOAT_FLEX_START + PAT_EVAL_TEST_FLOAT_D3,
                 float_flex_d3);
  PATEvalContext *pat_eval_ctx = malloc_or_die(sizeof(PATEvalContext));
  pat_eval_context_load(pat_eval_ctx, pat,
                        board_get_readonly_lanes(game_get_board(game), 0), ld,
                        player_get_rack(player), PAT_CLASS_MASK_ALL, RACK_SIZE);
  pat_eval_context_set_kwg(pat_eval_ctx, player_get_kwg(player),
                           GAME_VARIANT_CLASSIC);
  ValidatedMoves *vms = validated_moves_create_and_assert_status(
      game, 0, move_string, false, false, ERROR_STATUS_SUCCESS);
  const Move *move = validated_moves_get_move(vms, 0);
  Rack leave;
  get_leave_for_move(move, game, &leave);
  const Equity penalty = pat_eval_move_penalty(pat_eval_ctx, move, &leave);
  assert(penalty <= pat_eval_move_penalty_bound(pat_eval_ctx, move, &leave));
  pat_test_assert_capped_penalty(pat_eval_ctx, move, &leave, penalty);
  validated_moves_destroy(vms);
  free(pat_eval_ctx);
  pat_destroy(pat);
  config_destroy(config);
  return penalty;
}

// A floater run the move places is priced by the letters that extend the
// whole run toward the triple, not by the two-letter words of the tile
// facing it. From ACEHMRS on an empty board, with 8 As, 11 Es, 9 Is and 8
// Os unseen: 8H MACHERS ends beside O8 but takes no back hook; 8H MARCHES
// does (MARCHESA, MARCHESE, MARCHESI); 8D MACHERS leaves A8 three squares away
// with O the one letter that precedes it (STOMACHERS). With the flag off the
// facing tile's two-letter word count is charged as before.
static void test_pat_eval_exact_fresh_runs(void) {
  const int unseen_a = 8;
  const int unseen_e = 11;
  const int unseen_i = 9;
  const int unseen_o = 8;
  assert(pat_eval_test_fresh_run_penalty("8H MACHERS", true,
                                         PAT_EVAL_TEST_FLOAT_WEIGHT, 0) == 0);
  assert(pat_eval_test_fresh_run_penalty("8H MARCHES", true,
                                         PAT_EVAL_TEST_FLOAT_WEIGHT, 0) ==
         (unseen_a + unseen_e + unseen_i) * PAT_EVAL_TEST_FLOAT_WEIGHT);
  assert(pat_eval_test_fresh_run_penalty("8D MACHERS", true, 0,
                                         PAT_EVAL_TEST_FLOAT_WEIGHT) ==
         unseen_o * PAT_EVAL_TEST_FLOAT_WEIGHT);

  Config *config = config_create_or_die("set -lex CSW24");
  load_and_exec_config_or_die(config, "new");
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  PATWeights *pat = pat_test_create_prepared("eval_fresh_runs_flex", game);
  const int s_flex = pat_get_hook_flex(pat, ld_hl_to_ml(ld, "S"));
  const int m_flex = pat_get_hook_flex(pat, ld_hl_to_ml(ld, "M"));
  pat_destroy(pat);
  config_destroy(config);
  assert(s_flex > 0);
  assert(pat_eval_test_fresh_run_penalty("8H MACHERS", false,
                                         PAT_EVAL_TEST_FLOAT_WEIGHT, 0) ==
         s_flex * PAT_EVAL_TEST_FLOAT_WEIGHT);
  assert(pat_eval_test_fresh_run_penalty("8D MACHERS", false, 0,
                                         PAT_EVAL_TEST_FLOAT_WEIGHT) ==
         m_flex * PAT_EVAL_TEST_FLOAT_WEIGHT);
}

// The settings that change what a scan reads (see PATWeights).
typedef struct PATWalkTestSettings {
  bool exact_created_hooks;
  bool exact_fresh_runs;
  bool signed_through;
  bool run_through;
  bool lexicon_floaters;
  double combine_gamma;
  int opponent_rack_size;
} PATWalkTestSettings;

static void pat_walk_test_apply_settings(PATWeights *pat,
                                         const PATWalkTestSettings *settings) {
  pat->exact_created_hooks = settings->exact_created_hooks;
  pat->exact_fresh_runs = settings->exact_fresh_runs;
  pat_set_signed_through(pat, settings->signed_through);
  pat_set_run_through(pat, settings->run_through);
  pat_set_lexicon_floaters(pat, settings->lexicon_floaters);
  pat_set_combine_gamma(pat, settings->combine_gamma);
}

static void pat_walk_test_load(PATEvalContext *pat_eval_ctx,
                               const PATWeights *pat, const Game *game,
                               int opponent_rack_size) {
  const Player *player =
      game_get_player(game, game_get_player_on_turn_index(game));
  pat_eval_context_load(pat_eval_ctx, pat,
                        board_get_readonly_lanes(game_get_board(game), 0),
                        game_get_ld(game), player_get_rack(player),
                        PAT_CLASS_MASK_ALL, opponent_rack_size);
  pat_eval_context_set_kwg(pat_eval_ctx, player_get_kwg(player),
                           game_get_variant(game));
}

// Checks the moves of one position under one set of settings, and returns how
// many had another term than the position's. hook_sets has the hooks the games
// so far have resolved: the terms must be the same with it and without, with
// the words of either variant.
static int assert_walks_match_scans(const Game *game, const MoveList *moves,
                                    PATWeights *const *weights,
                                    PATEvalContext *const *contexts,
                                    const PATWalkTestSettings *settings,
                                    game_variant_t variant,
                                    PATHookSetCache *hook_sets) {
  const KWG *kwg = player_get_kwg(
      game_get_player(game, game_get_player_on_turn_index(game)));
  for (int copy_idx = 0; copy_idx < 2; copy_idx++) {
    pat_walk_test_apply_settings(weights[copy_idx], settings);
    pat_walk_test_load(contexts[copy_idx], weights[copy_idx], game,
                       settings->opponent_rack_size);
    pat_eval_context_set_kwg(contexts[copy_idx], kwg, variant);
  }
  const PATEvalContext *walked = contexts[0];
  const PATEvalContext *scanned = contexts[1];
  assert(walked->has_walks);
  assert(!scanned->has_walks);
  assert(walked->pre_penalty == scanned->pre_penalty);
  assert(walked->num_units == scanned->num_units);
  assert(walked->num_penalized_units == scanned->num_penalized_units);
  // Which units a move reaches comes from how far each walk went. A discount
  // widens the lanes' bounds, so those are checked against the moves instead.
  for (int unit_index = 0; unit_index < walked->num_units; unit_index++) {
    assert(walked->unit_penalty[unit_index] ==
           scanned->unit_penalty[unit_index]);
  }
  for (int lane = 0; lane < BOARD_DIM; lane++) {
    for (int word = 0; word < PAT_MASK_WORDS; word++) {
      assert(walked->unit_mask_by_row[lane][word] ==
             scanned->unit_mask_by_row[lane][word]);
      assert(walked->unit_mask_by_col[lane][word] ==
             scanned->unit_mask_by_col[lane][word]);
    }
  }
  int num_changed = 0;
  const int num_moves = move_list_get_count(moves);
  const int step = 1 + num_moves / PAT_WALK_TEST_MOVES_PER_TURN;
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = move_list_get_move(moves, move_idx);
    // Every word too long for hook_sets, and a sample of the other plays.
    if (move_idx % step != 0 &&
        move_get_tiles_length(move) <= PAT_HOOK_SET_MAX_LETTERS) {
      continue;
    }
    Rack leave;
    get_leave_for_move(move, game, &leave);
    const Equity expected = pat_eval_move_penalty(scanned, move, &leave);
    contexts[0]->hook_sets = NULL;
    assert(pat_eval_move_penalty(walked, move, &leave) == expected);
    pat_eval_context_set_hook_sets(contexts[0], hook_sets);
    assert(pat_eval_move_penalty(walked, move, &leave) == expected);
    pat_test_assert_capped_penalty(walked, move, &leave, expected);
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      const int dir = move_get_dir(move);
      const int lane = board_is_dir_vertical(dir) ? move_get_col_start(move)
                                                  : move_get_row_start(move);
      assert(expected <= pat_eval_lane_penalty_bound(walked, dir, lane));
    }
    num_changed += expected != pat_eval_non_placement_penalty(walked);
  }
  return num_changed;
}

// Gives the features from first_feature up to end_feature random weights, about
// a quarter of them zero, and the others none.
static void pat_walk_test_set_weights(PATWeights *pat, XoshiroPRNG *prng,
                                      int first_feature, int end_feature) {
  for (int feature = 0; feature < PAT_NUM_FEATURES; feature++) {
    Equity weight = 0;
    if (feature >= first_feature && feature < end_feature &&
        prng_get_random_number(prng, 4) != 0) {
      weight = -(Equity)prng_get_random_number(prng, PAT_WALK_TEST_MAX_WEIGHT);
    }
    pat_set_weight(pat, feature, weight);
  }
}

// Checks every play of one position, not a sample, against its lane's bound,
// under weights of its own. Every other turn only one channel has any, since
// the terms of the others can hide a bound that is too low for it. Returns how
// many plays have a bound below the one that takes off all of every unit the
// play reaches, which a bound that takes off all of every unit the lane reaches
// never is.
static int assert_lane_bounds_hold(const Game *game, const MoveList *moves,
                                   PATWeights *pat,
                                   PATEvalContext *pat_eval_ctx,
                                   const PATWalkTestSettings *settings,
                                   XoshiroPRNG *prng, bool one_channel) {
  int first_feature = 0;
  int end_feature = PAT_NUM_FEATURES;
  if (one_channel) {
    // Most channels have a feature per bin.
    first_feature =
        PAT_HOOK_BIN_COUNT * (int)prng_get_random_number(
                                 prng, PAT_NUM_FEATURES / PAT_HOOK_BIN_COUNT);
    end_feature = first_feature + PAT_HOOK_BIN_COUNT;
  }
  pat_walk_test_set_weights(pat, prng, first_feature, end_feature);
  for (int stage = 0; stage < PAT_STAGE_COUNT; stage++) {
    pat_set_stage_scale(
        pat, stage,
        (double)prng_get_random_number(prng, PAT_BOUND_TEST_MAX_STAGE_SCALE) /
            1000.0);
  }
  pat_walk_test_apply_settings(pat, settings);
  pat_walk_test_load(pat_eval_ctx, pat, game, settings->opponent_rack_size);
  int num_tighter = 0;
  const int num_moves = move_list_get_count(moves);
  // A full list may have left plays out.
  assert(num_moves < move_list_get_capacity(moves));
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = move_list_get_move(moves, move_idx);
    if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
      continue;
    }
    const int dir = move_get_dir(move);
    const int lane = board_is_dir_vertical(dir) ? move_get_col_start(move)
                                                : move_get_row_start(move);
    const Equity lane_bound =
        pat_eval_lane_penalty_bound(pat_eval_ctx, dir, lane);
    assert(pat_eval_move_penalty(pat_eval_ctx, move, NULL) <= lane_bound);
    num_tighter +=
        lane_bound < pat_eval_move_penalty_bound(pat_eval_ctx, move, NULL);
  }
  return num_tighter;
}

// A context reads its units' penalties off its lanes (see
// PATEvalContext.has_walks) unless the weights have an own-asset discount, and
// then it scans each unit. So the same weights with a discount too small to
// change anything must give every move of a position the same term. Checked on
// the boards of random games, with random weights in every channel and with
// each setting that changes what a scan reads turned off in turn. The lanes'
// bounds, which the walks yield too, are checked on the same boards.
static void test_pat_eval_walks_match_scans(void) {
  static const PATWalkTestSettings settings[] = {
      {true, true, true, true, true, 0.5, RACK_SIZE},
      {false, true, true, true, true, 0.5, RACK_SIZE},
      {true, false, true, true, true, 0.5, RACK_SIZE},
      {true, true, true, false, true, 0.0, RACK_SIZE},
      {true, true, false, false, true, 1.0, RACK_SIZE},
      {true, true, true, true, false, 0.5, RACK_SIZE},
      {true, true, true, true, true, 0.5, 3},
      {true, true, true, true, true, 0.5, 0},
  };
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  Game *game = game_duplicate(config_get_game(config));
  PATWeights *weights[2];
  PATEvalContext *contexts[2];
  for (int copy_idx = 0; copy_idx < 2; copy_idx++) {
    weights[copy_idx] = pat_test_create_prepared("eval_walks", game);
    contexts[copy_idx] = malloc_or_die(sizeof(PATEvalContext));
  }
  pat_set_own_asset_discount(weights[1], 1e-12);
  PATWeights *bound_weights = pat_test_create_prepared("eval_bounds", game);
  PATEvalContext *bound_context = malloc_or_die(sizeof(PATEvalContext));
  XoshiroPRNG *prng = prng_create(11);
  PATHookSetCache *hook_sets = calloc_or_die(1, sizeof(PATHookSetCache));
  const int num_settings = (int)(sizeof(settings) / sizeof(settings[0]));
  int num_changed = 0;
  int num_tighter = 0;
  for (int game_idx = 0; game_idx < PAT_WALK_TEST_GAMES; game_idx++) {
    const game_variant_t variant = game_idx % PAT_WALK_TEST_WOADWAGE_STRIDE == 1
                                       ? GAME_VARIANT_WOADWAGE
                                       : GAME_VARIANT_CLASSIC;
    pat_walk_test_set_weights(weights[0], prng, 0, PAT_NUM_FEATURES);
    for (int feature = 0; feature < PAT_NUM_FEATURES; feature++) {
      pat_set_weight(weights[1], feature, pat_get_weight(weights[0], feature));
    }
    game_reset(game);
    game_seed(game, (uint64_t)game_idx + 1);
    draw_starting_racks(game);
    for (int turn = 0; turn < PAT_WALK_TEST_MAX_TURNS && !game_over(game);
         turn++) {
      MoveList *moves = pat_eval_test_generate(game);
      for (int settings_idx = 0; settings_idx < num_settings; settings_idx++) {
        num_changed += assert_walks_match_scans(game, moves, weights, contexts,
                                                &settings[settings_idx],
                                                variant, hook_sets);
      }
      num_tighter += assert_lane_bounds_hold(
          game, moves, bound_weights, bound_context,
          &settings[prng_get_random_number(prng, (uint64_t)num_settings)], prng,
          turn % 2 == 1);
      const int num_moves = move_list_get_count(moves);
      const int num_choices = num_moves < PAT_WALK_TEST_PLAY_CHOICES
                                  ? num_moves
                                  : PAT_WALK_TEST_PLAY_CHOICES;
      move_list_sort_moves(moves);
      play_move(move_list_get_move(moves, (int)prng_get_random_number(
                                              prng, (uint64_t)num_choices)),
                game, NULL);
      move_list_destroy(moves);
    }
  }
  assert(num_changed > PAT_WALK_TEST_GAMES * PAT_WALK_TEST_MOVES_PER_TURN);
  assert(num_tighter > PAT_WALK_TEST_GAMES * PAT_WALK_TEST_MOVES_PER_TURN);
  // Another lexicon's hooks are not this one's.
  const KWG other_kwg = *player_get_kwg(game_get_player(game, 0));
  pat_eval_context_set_kwg(contexts[0], &other_kwg, GAME_VARIANT_CLASSIC);
  pat_eval_context_set_hook_sets(contexts[0], hook_sets);
  assert(hook_sets->kwg == &other_kwg);
  for (int slot = 0; slot < PAT_HOOK_SET_CACHE_SIZE; slot++) {
    assert(hook_sets->entries[slot].key == 0);
  }
  free(hook_sets);
  prng_destroy(prng);
  free(bound_context);
  pat_destroy(bound_weights);
  for (int copy_idx = 0; copy_idx < 2; copy_idx++) {
    free(contexts[copy_idx]);
    pat_destroy(weights[copy_idx]);
  }
  game_destroy(game);
  config_destroy(config);
}

void test_pat_rollout_default_classes(void) {
  PlayersData *players_data = players_data_create(false);
  for (int player_index = 0; player_index < 2; player_index++) {
    char *enabled = pat_classes_mask_to_string(
        PAT_CLASS_MASK_ALL &
        ~players_data_get_pat_rollout_disabled_classes_mask(players_data,
                                                            player_index));
    assert_strings_equal(enabled, "all");
    free(enabled);
  }
  players_data_destroy(players_data);
}

void test_pat_eval(void) {
  test_pat_eval_hand_position();
  test_pat_eval_class_masks();
  test_pat_eval_empty_bag();
  test_pat_eval_class_names();
  test_pat_eval_usage_options();
  test_pat_rollout_default_classes();
  test_pat_eval_exact_fresh_runs();
  test_pat_eval_walks_match_scans();
}
