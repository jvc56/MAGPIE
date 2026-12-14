#include "pat_features_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/pat_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/board.h"
#include "../src/ent/game.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/pat.h"
#include "../src/ent/pat_eval.h"
#include "../src/ent/pat_features.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/impl/config.h"
#include "../src/util/io_util.h"
#include "pat_test_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// A lone Q on A7, directly above the A8 triple word square. CSW21's only
// Q? word is QI, so A8 hooks for a row play with exactly the unseen Is.
#define PAT_FEATURES_Q_CGP                                                     \
  "cgp 15/15/15/15/15/15/Q14/15/15/15/15/15/15/15/15 / 0/0 0"

// The features of the Q board, worked by hand. The A8 row walk starts on a
// hook square: hook_d1 is the unseen I count (9 in the bag's distribution,
// less the two on the rack). The A8 column walk meets the Q one square up
// (float_score_d1 = 10), and the A1 column walk meets it after five empty
// squares below A1 (float_score_d6 = 10). No other triple word walk reaches
// a hook or the Q.
static void test_pat_features_q_board(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, PAT_FEATURES_Q_CGP);
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const Square *lanes = board_get_readonly_lanes(game_get_board(game), 0);
  PATWeights *pat = pat_test_create_prepared("features_q", game);
  Rack *rack = rack_create(ld_get_size(ld));
  rack_set_to_string(ld, rack, "IIAEORS");

  int32_t features[PAT_NUM_FEATURES];
  pat_extract_features(lanes, ld, rack, pat, RACK_SIZE, features);
  assert(features[PAT_FEATURE_HOOK_START] == 7);
  for (int bin = 1; bin < PAT_HOOK_BIN_COUNT; bin++) {
    assert(features[PAT_FEATURE_HOOK_START + bin] == 0);
  }
  for (int bin = 0; bin < PAT_FLOATER_BIN_COUNT; bin++) {
    const int expected = (bin == 0 || bin == 5) ? 10 : 0;
    assert(features[PAT_FEATURE_FLOAT_SCORE_START + bin] == expected);
  }
  // Without a rack every I is unseen.
  pat_extract_features(lanes, ld, NULL, pat, RACK_SIZE, features);
  assert(features[PAT_FEATURE_HOOK_START] == 9);
  // An opponent holding a single tile can still play the one-tile hook.
  pat_extract_features(lanes, ld, rack, pat, 1, features);
  assert(features[PAT_FEATURE_HOOK_START] == 7);
  assert(features[PAT_FEATURE_FLOAT_SCORE_START + 5] == 0);

  rack_destroy(rack);
  pat_destroy(pat);
  config_destroy(config);
}

// From D1 the run CaT costs no extra rack tiles. Its blank scores zero,
// and the empty H1 puts the Z in the next bin. Asking for hook letters
// requires the full run scan but must give the same features and extent.
static void test_pat_dls_run(void) {
  Config *config = config_create_or_die("set -lex CSW21");
  load_and_exec_config_or_die(
      config, "cgp 4CaT1Z6/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0");
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const Square *lanes = board_get_readonly_lanes(game_get_board(game), 0);
  uint8_t unseen_counts[MAX_ALPHABET_SIZE];
  pat_compute_unseen_counts(lanes, ld, NULL, unseen_counts);
  for (int rack_size = 1; rack_size <= 2; rack_size++) {
    for (int collect_letters = 0; collect_letters <= 1; collect_letters++) {
      int32_t features[PAT_NUM_FEATURES] = {0};
      uint64_t letters = 0;
      int extent_hi = -1;
      pat_scan_unit(lanes, ld, unseen_counts, NULL, 0, 3, PAT_PREMIUM_DLS,
                    BOARD_HORIZONTAL_DIRECTION, NULL, features, NULL,
                    &extent_hi, rack_size, collect_letters ? &letters : NULL,
                    false, NULL);
      assert(features[PAT_FEATURE_DLS_FLOAT_SCORE_START] == 4);
      assert(features[PAT_FEATURE_DLS_FLOAT_SCORE_START + 1] ==
             (rack_size == 1 ? 0 : 10));
      assert(extent_hi == (rack_size == 1 ? 7 : 9));
    }
  }
  config_destroy(config);
}

static void assert_pat_empty_run_scans_match(const Square *lanes,
                                             const LetterDistribution *ld,
                                             const uint8_t *unseen_counts,
                                             PATSquareInfoCache *cache,
                                             int rack_size, int premium_class,
                                             const PATMoveOverlay *candidate) {
  for (int dir = 0; dir < 2; dir++) {
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        int32_t expected[PAT_NUM_FEATURES] = {0};
        int32_t actual[PAT_NUM_FEATURES] = {0};
        int expected_left;
        int expected_right;
        int actual_left;
        int actual_right;
        pat_scan_unit(lanes, ld, unseen_counts, NULL, row, col, premium_class,
                      dir, candidate, expected, &expected_left, &expected_right,
                      rack_size, NULL, false, NULL);
        pat_scan_unit(lanes, ld, unseen_counts, NULL, row, col, premium_class,
                      dir, candidate, actual, &actual_left, &actual_right,
                      rack_size, NULL, false, cache);
        assert(memcmp(expected, actual, sizeof(expected)) == 0);
        assert(expected_left == actual_left && expected_right == actual_right);
      }
    }
  }
}

// Compare both walks on the same board, then with SCaTS across and TaT
// down through the blank. Both moves interrupt runs and add nearby hooks.
// D8 is a brick and Q_V makes M8 dead for a horizontal play.
static void test_pat_skip_empty_runs(void) {
  Config *config = config_create_or_die("set -lex CSW21 -bdn 8D_is_bricked_15");
  load_and_exec_config_or_die(
      config,
      "cgp 15/15/15/15/15/15/12Q2/7CaT5/12V2/15/15/15/15/15/15 / 0/0 0");
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const Board *board = game_get_board(game);
  assert(board_get_is_brick(board, 7, 3));
  assert(board_get_cross_set(board, 7, 12, BOARD_HORIZONTAL_DIRECTION, 0) == 0);
  const Square *lanes = board_get_readonly_lanes(board, 0);
  uint8_t unseen_counts[MAX_ALPHABET_SIZE];
  pat_compute_unseen_counts(lanes, ld, NULL, unseen_counts);
  Move across = {0};
  Move down = {0};
  const MachineLetter across_tile = ld_hl_to_ml(ld, "S");
  const MachineLetter down_tile = ld_hl_to_ml(ld, "T");
  move_set_tile(&across, across_tile, 0);
  move_set_tile(&across, across_tile, 4);
  move_set_tile(&down, down_tile, 0);
  move_set_tile(&down, down_tile, 2);
  uint8_t hook_flex[MAX_ALPHABET_SIZE] = {0};
  hook_flex[across_tile] = 4;
  hook_flex[down_tile] = 3;
  const PATMoveOverlay horizontal = {.move = &across,
                                     .row_start = 7,
                                     .row_end = 7,
                                     .col_start = 6,
                                     .col_end = 10,
                                     .hook_flex = hook_flex};
  const PATMoveOverlay vertical = {.move = &down,
                                   .row_start = 6,
                                   .row_end = 8,
                                   .col_start = 8,
                                   .col_end = 8,
                                   .vertical = true,
                                   .hook_flex = hook_flex};
  PATMoveOverlay exact_across = horizontal;
  exact_across.kwg = player_get_kwg(game_get_player(game, 0));
  exact_across.lanes = lanes;
  PATMoveOverlay exact_down = vertical;
  exact_down.kwg = exact_across.kwg;
  exact_down.lanes = lanes;
  PATSquareInfoCache cache = {0};
  for (int premium_class = 0; premium_class < PAT_NUM_PREMIUM_CLASSES;
       premium_class++) {
    if (premium_class == PAT_PREMIUM_TWS) {
      continue;
    }
    for (int rack_size = 0; rack_size <= RACK_SIZE; rack_size++) {
      assert_pat_empty_run_scans_match(lanes, ld, unseen_counts, &cache,
                                       rack_size, premium_class, NULL);
      assert_pat_empty_run_scans_match(lanes, ld, unseen_counts, &cache,
                                       rack_size, premium_class, &horizontal);
      assert_pat_empty_run_scans_match(lanes, ld, unseen_counts, &cache,
                                       rack_size, premium_class, &vertical);
      assert_pat_empty_run_scans_match(lanes, ld, unseen_counts, &cache,
                                       rack_size, premium_class, &exact_across);
      assert_pat_empty_run_scans_match(lanes, ld, unseen_counts, &cache,
                                       rack_size, premium_class, &exact_down);
    }
  }
  // Change the tile and variant while keeping the same cache.
  move_set_tile(&across, ld_hl_to_ml(ld, "A"), 0);
  exact_down.woadwage = true;
  assert_pat_empty_run_scans_match(lanes, ld, unseen_counts, &cache, RACK_SIZE,
                                   PAT_PREMIUM_DLS, &exact_across);
  assert_pat_empty_run_scans_match(lanes, ld, unseen_counts, &cache, RACK_SIZE,
                                   PAT_PREMIUM_DLS, &exact_down);
  config_destroy(config);
}

// A fresh Q on H7 lets only I hook at H8. Reuse the same move, board
// and lexicon after taking two Is out of the unseen pool.
static void test_pat_hook_cache_reset(void) {
  Config *config = config_create_or_die("set -lex CSW21");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const Square *lanes = board_get_readonly_lanes(game_get_board(game), 0);
  Move across = {0};
  move_set_tile(&across, ld_hl_to_ml(ld, "Q"), 0);
  const PATMoveOverlay candidate = {
      .move = &across,
      .row_start = 6,
      .row_end = 6,
      .col_start = 7,
      .col_end = 7,
      .kwg = player_get_kwg(game_get_player(game, 0)),
      .lanes = lanes};
  PATSquareInfoCache cache = {0};
  Rack *rack = rack_create(ld_get_size(ld));
  rack_set_to_string(ld, rack, "IIAEORS");
  for (int rack_idx = 0; rack_idx < 2; rack_idx++) {
    uint8_t unseen_counts[MAX_ALPHABET_SIZE];
    pat_compute_unseen_counts(lanes, ld, rack_idx == 0 ? NULL : rack,
                              unseen_counts);
    pat_square_info_cache_reset(&cache);
    for (int scan_idx = 0; scan_idx < 2; scan_idx++) {
      int32_t features[PAT_NUM_FEATURES] = {0};
      pat_scan_unit(lanes, ld, unseen_counts, NULL, 7, 7, PAT_PREMIUM_DWS,
                    BOARD_HORIZONTAL_DIRECTION, &candidate, features, NULL,
                    NULL, 1, NULL, false, &cache);
      assert(features[PAT_FEATURE_DWS_HOOK_START] == (rack_idx == 0 ? 9 : 7));
    }
  }
  rack_destroy(rack);
  config_destroy(config);
}

// The training row for combined units: gamma times the sum of every unit's
// row plus (1 - gamma) of the worst unit's row, so its dot product with the
// weights is the combined term evaluation applies. On the Q board with
// weights on hook_d1 (-1 point per unseen I) and float_score_d1 (-0.001
// per point), the A8 row walk is the worst unit (-7000) and the A8 column
// walk (-10) the only other one charged: combined -7005 at gamma 0.5.
// Untrained weights have no worst unit, and the row is the plain sum.
static void test_pat_features_combined_row(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  load_and_exec_config_or_die(config, PAT_FEATURES_Q_CGP);
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const Square *lanes = board_get_readonly_lanes(game_get_board(game), 0);
  PATWeights *pat = pat_test_create_prepared("features_combined", game);
  Rack *rack = rack_create(ld_get_size(ld));
  rack_set_to_string(ld, rack, "IIAEORS");

  int32_t raw[PAT_NUM_FEATURES];
  pat_extract_features(lanes, ld, rack, pat, RACK_SIZE, raw);
  double combined[PAT_NUM_FEATURES];
  pat_extract_features_combined(lanes, ld, rack, pat, RACK_SIZE, combined);
  for (int feature_index = 0; feature_index < PAT_NUM_FEATURES;
       feature_index++) {
    assert(combined[feature_index] == (double)raw[feature_index]);
  }

  pat_set_combine_gamma(pat, 0.5);
  pat_set_weight(pat, PAT_FEATURE_HOOK_START, -1000);
  pat_set_weight(pat, PAT_FEATURE_FLOAT_SCORE_START, -1);
  pat_extract_features_combined(lanes, ld, rack, pat, RACK_SIZE, combined);
  // hook_d1 lies wholly in the worst unit; the floater scores lie in
  // units that are not the worst, so only gamma of them counts.
  assert(combined[PAT_FEATURE_HOOK_START] == 7.0);
  assert(combined[PAT_FEATURE_HOOK_SCORE_START] ==
         (double)raw[PAT_FEATURE_HOOK_SCORE_START]);
  assert(combined[PAT_FEATURE_FLOAT_SCORE_START] == 5.0);
  assert(combined[PAT_FEATURE_FLOAT_SCORE_START + 5] == 5.0);
  double dot = 0.0;
  for (int feature_index = 0; feature_index < PAT_NUM_FEATURES;
       feature_index++) {
    dot += (double)pat_get_weight(pat, feature_index) * combined[feature_index];
  }
  assert(fabs(dot - -7005.0) < 1e-9);
  PATEvalContext *pat_eval_ctx = malloc_or_die(sizeof(PATEvalContext));
  pat_eval_context_load(pat_eval_ctx, pat, lanes, ld, rack, PAT_CLASS_MASK_ALL,
                        RACK_SIZE);
  assert(pat_eval_non_placement_penalty(pat_eval_ctx) == -7005);
  free(pat_eval_ctx);

  rack_destroy(rack);
  pat_destroy(pat);
  config_destroy(config);
}

void test_pat_features(void) {
  test_pat_features_q_board();
  test_pat_dls_run();
  test_pat_skip_empty_runs();
  test_pat_hook_cache_reset();
  test_pat_features_combined_row();
}
