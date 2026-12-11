#include "rerank_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/autoplay_results.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/bonus_square.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/move_undo.h"
#include "../src/ent/player.h"
#include "../src/ent/players_data.h"
#include "../src/ent/rack.h"
#include "../src/ent/rerank_net.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/thread_control.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/rerank.h"
#include "../src/impl/simmer.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  RERANK_TEST_GAMES = 12,
  // The moves of a position whose inputs are checked: its best by static
  // equity, and its best exchange.
  RERANK_TEST_MOVES = 10,
  RERANK_TEST_ALL_MOVES_CAPACITY = 20000,
  RERANK_TEST_CONTEXT_INPUTS = 13,
  RERANK_TEST_POWER_INPUT = 2 * RERANK_LANE_FEATURES,
  RERANK_TEST_WINDOW_INPUTS = RERANK_TEST_POWER_INPUT + 1,
  RERANK_TEST_HIDDEN = 2,
  RERANK_TEST_POWER_WEIGHTS = 27,
  RERANK_TEST_SIM_GAMES = 3,
  RERANK_TEST_SIM_PLAYS = 5,
  // A bag the sims of test_rerank_rollouts start from: a few tiles more than
  // the net's 7, so that most candidates leave the net a rollout to act in.
  RERANK_TEST_SIM_MAX_BAG = 11,
  RERANK_TEST_FULL_BAG = 200,
  RERANK_TEST_AUTOPLAY_GAMES = 2,
};

// What the reference below knows of a position: the unseen tiles and the
// leave by machine letter.
typedef struct RerankReference {
  const LetterDistribution *ld;
  int unseen[MAX_ALPHABET_SIZE];
  int unseen_total;
  int leave[MAX_ALPHABET_SIZE];
} RerankReference;

// The reference definitions of the window and hook inputs, written from
// their description in rerank.h and reading whole boards through the board's
// accessors, where rerank.c reads only the squares a move changed.

static bool reference_admits(uint64_t cross_set, int ml) {
  return ((cross_set >> ml) & 1) != 0;
}

static bool reference_admits_any_letter(const RerankReference *reference,
                                        uint64_t cross_set) {
  for (int ml = 1; ml < ld_get_size(reference->ld); ml++) {
    if (reference_admits(cross_set, ml)) {
      return true;
    }
  }
  return false;
}

// How many of tiles (by machine letter) fit a square with this cross set.
static int reference_fitting(const RerankReference *reference,
                             uint64_t cross_set, const int *tiles) {
  int fitting = 0;
  for (int ml = 1; ml < ld_get_size(reference->ld); ml++) {
    if (reference_admits(cross_set, ml)) {
      fitting += tiles[ml];
    }
  }
  if (reference_admits_any_letter(reference, cross_set)) {
    fitting += tiles[BLANK_MACHINE_LETTER];
  }
  return fitting;
}

// The chance that a rack of the unseen tiles holds one of count of them.
static double reference_rack_holds(int total, int count) {
  double miss = 1;
  for (int drawn = 0; drawn < (RACK_SIZE) && drawn < total; drawn++) {
    const int others = total - count - drawn;
    miss *= others > 0 ? (double)others / (double)(total - drawn) : 0.0;
  }
  return 1 - miss;
}

// Whether distinct unseen tiles can go on these squares.
static bool reference_fillable(const RerankReference *reference,
                               const uint64_t *cross_sets, int num_squares,
                               int square_idx, int *remaining) {
  if (square_idx == num_squares) {
    return true;
  }
  for (int ml = 0; ml < ld_get_size(reference->ld); ml++) {
    const bool fits =
        ml == BLANK_MACHINE_LETTER
            ? reference_admits_any_letter(reference, cross_sets[square_idx])
            : reference_admits(cross_sets[square_idx], ml);
    if (!fits || remaining[ml] == 0) {
      continue;
    }
    remaining[ml]--;
    const bool filled = reference_fillable(reference, cross_sets, num_squares,
                                           square_idx + 1, remaining);
    remaining[ml]++;
    if (filled) {
      return true;
    }
  }
  return false;
}

// The square at lane_pos of a lane: a row for direction 0, a column for 1.
static int reference_row(int direction, int lane, int lane_pos) {
  return direction == BOARD_HORIZONTAL_DIRECTION ? lane : lane_pos;
}

static int reference_col(int direction, int lane, int lane_pos) {
  return direction == BOARD_HORIZONTAL_DIRECTION ? lane_pos : lane;
}

static bool reference_has_tile(const Board *board, int direction, int lane,
                               int lane_pos) {
  if (lane < 0 || lane >= BOARD_DIM || lane_pos < 0 || lane_pos >= BOARD_DIM) {
    return false;
  }
  return !board_is_empty(board, reference_row(direction, lane, lane_pos),
                         reference_col(direction, lane, lane_pos));
}

// The six window features summed over the board.
static void reference_window_features(const RerankReference *reference,
                                      const Board *board, double *features) {
  memset(features, 0, sizeof(double) * RERANK_LANE_FEATURES);
  const int total = reference->unseen_total;
  for (int direction = 0; direction < 2; direction++) {
    for (int lane = 0; lane < BOARD_DIM; lane++) {
      bool lane_has_window = false;
      for (int length = (RACK_SIZE); length <= (RACK_SIZE) + 1; length++) {
        for (int start = 0; start + length <= BOARD_DIM; start++) {
          int num_tiles = 0;
          bool beside_a_tile = false;
          bool every_square_fits = true;
          double chance = 1;
          int word_multiplier = 1;
          uint64_t constrained[BOARD_DIM];
          int num_constrained = 0;
          for (int lane_pos = start; lane_pos < start + length; lane_pos++) {
            if (reference_has_tile(board, direction, lane, lane_pos)) {
              num_tiles++;
              continue;
            }
            beside_a_tile =
                beside_a_tile ||
                reference_has_tile(board, direction, lane - 1, lane_pos) ||
                reference_has_tile(board, direction, lane + 1, lane_pos);
            const int row = reference_row(direction, lane, lane_pos);
            const int col = reference_col(direction, lane, lane_pos);
            const uint64_t cross_set =
                board_get_cross_set(board, row, col, direction, 0);
            const int fitting =
                reference_fitting(reference, cross_set, reference->unseen);
            word_multiplier *= bonus_square_get_word_multiplier(
                board_get_bonus_square(board, row, col));
            if (fitting == 0) {
              every_square_fits = false;
            } else if (fitting < total) {
              chance *= reference_rack_holds(total, fitting);
              constrained[num_constrained] = cross_set;
              num_constrained++;
            }
          }
          const bool shape = length == (RACK_SIZE)
                                 ? num_tiles == 0 && beside_a_tile
                                 : num_tiles == 1;
          if (!shape || !every_square_fits || total < (RACK_SIZE) ||
              reference_has_tile(board, direction, lane, start - 1) ||
              reference_has_tile(board, direction, lane, start + length)) {
            continue;
          }
          if (num_constrained >= 2 && num_constrained <= 4) {
            int remaining[MAX_ALPHABET_SIZE];
            memcpy(remaining, reference->unseen, sizeof(remaining));
            if (!reference_fillable(reference, constrained, num_constrained, 0,
                                    remaining)) {
              continue;
            }
          }
          lane_has_window = true;
          features[length == (RACK_SIZE) ? 0 : 2] += 1;
          features[length == (RACK_SIZE) ? 1 : 3] += chance;
          features[5] += chance * word_multiplier;
        }
      }
      features[4] += lane_has_window ? 1 : 0;
    }
  }
}

// The eighteen hook features of a move, from the boards before and after
// it, before the logarithm.
static void reference_hook_features(const RerankReference *reference,
                                    const Board *before, const Board *after,
                                    double *hook) {
  memset(hook, 0, sizeof(double) * RERANK_HOOK_FEATURES);
  const LetterDistribution *ld = reference->ld;
  for (int direction = 0; direction < 2; direction++) {
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        const uint64_t cross_set_before =
            board_get_cross_set(before, row, col, direction, 0);
        const uint64_t cross_set_after =
            board_get_cross_set(after, row, col, direction, 0);
        if (!board_is_empty(after, row, col) ||
            cross_set_before == cross_set_after) {
          continue;
        }
        const BonusSquare bonus_square =
            board_get_bonus_square(after, row, col);
        const int letter_multiplier =
            bonus_square_get_letter_multiplier(bonus_square);
        const int word_multiplier =
            bonus_square_get_word_multiplier(bonus_square);
        const bool premium = letter_multiplier > 1 || word_multiplier > 1;
        const double cross_score = equity_to_double(
            board_get_cross_score(after, row, col, direction, 0));
        const int unseen_before =
            reference_fitting(reference, cross_set_before, reference->unseen);
        const int unseen_after =
            reference_fitting(reference, cross_set_after, reference->unseen);
        const int leave_after =
            reference_fitting(reference, cross_set_after, reference->leave);
        double unseen_tile_points = 0;
        double unseen_word_points = 0;
        double leave_word_points = 0;
        double best_unseen = -1;
        double best_leave = -1;
        for (int ml = 0; ml < ld_get_size(ld); ml++) {
          const bool fits =
              ml == BLANK_MACHINE_LETTER
                  ? reference_admits_any_letter(reference, cross_set_after)
                  : reference_admits(cross_set_after, ml);
          if (!fits) {
            continue;
          }
          const double tile_points =
              ml == BLANK_MACHINE_LETTER
                  ? 0.0
                  : equity_to_double(ld_get_score(ld, (MachineLetter)ml));
          const double word_points =
              (cross_score + tile_points * letter_multiplier) * word_multiplier;
          unseen_tile_points += reference->unseen[ml] * tile_points;
          unseen_word_points += reference->unseen[ml] * word_points;
          leave_word_points += reference->leave[ml] * word_points;
          if (reference->unseen[ml] > 0 && word_points > best_unseen) {
            best_unseen = word_points;
          }
          if (reference->leave[ml] > 0 && word_points > best_leave) {
            best_leave = word_points;
          }
        }
        hook[0] += 1;
        hook[1] += unseen_before;
        hook[2] += unseen_after;
        hook[3] += unseen_tile_points;
        hook[4] += unseen_after * (letter_multiplier - 1);
        hook[5] += word_multiplier > 1 ? unseen_after : 0;
        hook[6] += unseen_before == 0 && unseen_after > 0 ? 1 : 0;
        hook[7] += unseen_before > 0 && unseen_after == 0 ? 1 : 0;
        hook[8] += leave_after;
        hook[9] += premium ? leave_after : 0;
        hook[10] += leave_after > 0 && unseen_after == 0 ? 1 : 0;
        hook[11] += unseen_after > 0 && leave_after == 0 ? 1 : 0;
        hook[12] += premium ? unseen_tile_points * word_multiplier : 0;
        if (best_unseen >= 0) {
          hook[13] += best_unseen;
          hook[15] = fmax(hook[15], best_unseen);
        }
        hook[14] += unseen_word_points;
        if (best_leave >= 0) {
          hook[16] = fmax(hook[16], best_leave);
        }
        hook[17] += leave_word_points;
      }
    }
  }
}

// A move's static equity in points. A pass has a fixed, very low equity
// that is not a number of points, and is read like any other here, as
// rerank.c reads it.
static double move_equity_in_points(const Move *move) {
  return (double)move_get_equity(move) / 1000.0;
}

static void assert_input_close(float actual, double expected) {
  const double tolerance = 1e-4 * fmax(1.0, fabs(expected));
  assert(fabs((double)actual - expected) <= tolerance);
}

// Checks the inputs rerank_move_inputs gives for a move of the player on
// turn against the reference. power_weights are the net's.
static void assert_move_inputs(const Game *game, const RerankPosition *position,
                               const float *power_weights, const Move *move,
                               MoveUndo *undo) {
  char *cgp_before = game_get_cgp(game, true);
  float inputs[RERANK_NUM_INPUTS];
  rerank_move_inputs(position, game, move, undo, inputs);
  // Reading a move's inputs leaves the game as it was.
  char *cgp_after = game_get_cgp(game, true);
  assert(strings_equal(cgp_before, cgp_after));
  free(cgp_before);
  free(cgp_after);

  const LetterDistribution *ld = game_get_ld(game);
  const int mover_index = game_get_player_on_turn_index(game);
  const Player *mover = game_get_player(game, mover_index);
  const Player *opponent = game_get_player(game, 1 - mover_index);
  const Bag *bag = game_get_bag(game);
  RerankReference reference;
  reference.ld = ld;
  reference.unseen_total = 0;
  int unseen_vowels = 0;
  double power = 0;
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    reference.unseen[ml] =
        bag_get_letter(bag, (MachineLetter)ml) +
        rack_get_letter(player_get_rack(opponent), (MachineLetter)ml);
    reference.unseen_total += reference.unseen[ml];
    if (ld_get_is_vowel(ld, (MachineLetter)ml)) {
      unseen_vowels += reference.unseen[ml];
    }
    if (ml < RERANK_TEST_POWER_WEIGHTS) {
      power += reference.unseen[ml] * (double)power_weights[ml];
    }
  }
  // The leave, from the rack the move is played from.
  Rack leave_rack;
  rack_copy(&leave_rack, player_get_rack(mover));
  const game_event_t move_type = move_get_type(move);
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    const MachineLetter tile = move_get_tile(move, tile_idx);
    if (move_type == GAME_EVENT_EXCHANGE) {
      rack_take_letter(&leave_rack, tile);
    } else if (move_type == GAME_EVENT_TILE_PLACEMENT_MOVE &&
               tile != PLAYED_THROUGH_MARKER) {
      rack_take_letter(&leave_rack,
                       get_is_blanked(tile) ? BLANK_MACHINE_LETTER : tile);
    }
  }
  int leave_vowels = 0;
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    reference.leave[ml] = rack_get_letter(&leave_rack, (MachineLetter)ml);
    if (ld_get_is_vowel(ld, (MachineLetter)ml)) {
      leave_vowels += reference.leave[ml];
    }
  }

  const double score = equity_to_double(move_get_score(move));
  const double leave_value =
      equity_to_double(klv_get_leave_value(player_get_klv(mover), &leave_rack));
  const int tiles_played = move_get_tiles_played(move);
  const int bag_tiles = bag_get_letters(bag);
  const int board_tiles = board_get_tiles_played(game_get_board(game));
  const double context[RERANK_TEST_CONTEXT_INPUTS] = {
      score,
      tiles_played,
      leave_value,
      move_equity_in_points(move) - score - leave_value,
      bag_tiles,
      bag_tiles - tiles_played,
      equity_to_double(player_get_score(mover) - player_get_score(opponent)) +
          score,
      board_tiles + tiles_played,
      rack_get_total_letters(&leave_rack),
      leave_vowels,
      reference.leave[BLANK_MACHINE_LETTER],
      reference.unseen_total,
      (double)unseen_vowels /
          (reference.unseen_total > 1 ? reference.unseen_total : 1),
  };
  for (int input_idx = 0; input_idx < RERANK_TEST_CONTEXT_INPUTS; input_idx++) {
    assert_input_close(inputs[input_idx], context[input_idx]);
  }

  double windows_before[RERANK_LANE_FEATURES];
  double windows_after[RERANK_LANE_FEATURES];
  double hook[RERANK_HOOK_FEATURES] = {0};
  reference_window_features(&reference, game_get_board(game), windows_before);
  memcpy(windows_after, windows_before, sizeof(windows_after));
  if (move_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    Game *game_after = game_duplicate(game);
    play_move(move, game_after, NULL);
    reference_window_features(&reference, game_get_board(game_after),
                              windows_after);
    reference_hook_features(&reference, game_get_board(game),
                            game_get_board(game_after), hook);
    game_destroy(game_after);
  }
  const float *window_inputs = inputs + RERANK_TEST_CONTEXT_INPUTS;
  for (int feature_idx = 0; feature_idx < RERANK_LANE_FEATURES; feature_idx++) {
    assert_input_close(window_inputs[feature_idx],
                       windows_after[feature_idx] -
                           windows_before[feature_idx]);
    assert_input_close(window_inputs[RERANK_LANE_FEATURES + feature_idx],
                       windows_after[feature_idx]);
  }
  assert_input_close(window_inputs[RERANK_TEST_POWER_INPUT],
                     ((windows_after[1] - windows_before[1]) +
                      (windows_after[3] - windows_before[3])) *
                         power);
  const float *hook_inputs = window_inputs + RERANK_TEST_WINDOW_INPUTS;
  for (int hook_idx = 0; hook_idx < RERANK_HOOK_FEATURES; hook_idx++) {
    assert_input_close(hook_inputs[hook_idx], log1p(hook[hook_idx]));
  }
}

// Every move of the position by static equity, best first.
static void generate_all_moves(Game *game, MoveList *all_moves) {
  const MoveGenArgs args = {.game = game,
                            .move_list = all_moves,
                            .move_record_type = MOVE_RECORD_ALL,
                            .move_sort_type = MOVE_SORT_EQUITY,
                            .override_kwg = NULL,
                            .eq_margin_movegen = 0,
                            .target_equity = EQUITY_MAX_VALUE};
  generate_moves(&args);
  move_list_sort_moves(all_moves);
}

// The move rerank_top_move should return, chosen from every move of the
// position as its description says.
static const Move *expected_top_move(const Game *game,
                                     const RerankNet *rerank_net, Equity window,
                                     int max_moves, const MoveList *all_moves,
                                     MoveUndo *undo) {
  RerankPosition position;
  rerank_position_load(&position, game, rerank_net);
  const Move *static_best = move_list_get_move(all_moves, 0);
  const Move *best_move = static_best;
  double best_value = 0;
  int num_scored = 0;
  bool exchange_scored = false;
  for (int move_idx = 0;
       move_idx < move_list_get_count(all_moves) && num_scored < max_moves;
       move_idx++) {
    const Move *move = move_list_get_move(all_moves, move_idx);
    if (move_get_equity(move) < move_get_equity(static_best) - window) {
      break;
    }
    if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
      if (exchange_scored) {
        continue;
      }
      exchange_scored = true;
    }
    float inputs[RERANK_NUM_INPUTS];
    rerank_move_inputs(&position, game, move, undo, inputs);
    const double value = move_equity_in_points(move) +
                         (double)rerank_net_eval(rerank_net, inputs);
    if (num_scored == 0 || value > best_value) {
      best_value = value;
      best_move = move;
    }
    num_scored++;
  }
  return best_move;
}

// A weights file for a net of the rerank's inputs with two units a layer:
// the correction is output_weight times the first input_weight-scaled input
// (held to 0..1), and 0 with an output_weight of 0. Every letter has a power
// weight.
static RerankNet *create_test_net(const char *path, int input_idx,
                                  double input_weight, double output_weight) {
  StringBuilder *contents = string_builder_create();
  string_builder_add_formatted_string(contents, "sizes %d %d %d 1\npower",
                                      RERANK_NUM_INPUTS, RERANK_TEST_HIDDEN,
                                      RERANK_TEST_HIDDEN);
  for (int ml = 0; ml < RERANK_TEST_POWER_WEIGHTS; ml++) {
    string_builder_add_formatted_string(contents, " %g", 0.25 * (ml % 4));
  }
  string_builder_add_string(contents, "\nmu");
  for (int idx = 0; idx < RERANK_NUM_INPUTS; idx++) {
    string_builder_add_string(contents, " 0");
  }
  string_builder_add_string(contents, "\nsd");
  for (int idx = 0; idx < RERANK_NUM_INPUTS; idx++) {
    string_builder_add_string(contents, " 1");
  }
  string_builder_add_string(contents, "\nw");
  for (int idx = 0; idx < RERANK_NUM_INPUTS; idx++) {
    string_builder_add_formatted_string(contents, " %g 0",
                                        idx == input_idx ? input_weight : 0.0);
  }
  string_builder_add_formatted_string(
      contents, "\nb 0 0\nw 1 0 0 0\nb 0 0\nw %g 0\nb 0\n", output_weight);
  ErrorStack *error_stack = error_stack_create();
  write_string_to_file(path, "w", string_builder_peek(contents), error_stack);
  assert(error_stack_is_empty(error_stack));
  RerankNet *rerank_net = rerank_net_create_from_file(path, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(rerank_net != NULL);
  assert(rerank_net_is_supported(rerank_net));
  error_stack_destroy(error_stack);
  string_builder_destroy(contents);
  return rerank_net;
}

typedef struct RerankTestCounts {
  int positions;
  int placements_checked;
  int exchanges_checked;
  int moves_with_window_change;
  int moves_with_hooks;
  int choices_not_static;
} RerankTestCounts;

// The inputs of the position's best moves and its best exchange.
static void check_position_inputs(const Game *game, const RerankNet *rerank_net,
                                  const MoveList *all_moves, MoveUndo *undo,
                                  RerankTestCounts *counts) {
  RerankPosition position;
  rerank_position_load(&position, game, rerank_net);
  int num_power_weights = 0;
  const float *power_weights =
      rerank_net_get_power_weights(rerank_net, &num_power_weights);
  assert(num_power_weights == RERANK_TEST_POWER_WEIGHTS);
  bool exchange_checked = false;
  for (int move_idx = 0; move_idx < move_list_get_count(all_moves);
       move_idx++) {
    const Move *move = move_list_get_move(all_moves, move_idx);
    const bool is_exchange = move_get_type(move) == GAME_EVENT_EXCHANGE;
    if (move_idx >= RERANK_TEST_MOVES && (!is_exchange || exchange_checked)) {
      continue;
    }
    assert_move_inputs(game, &position, power_weights, move, undo);
    if (is_exchange) {
      exchange_checked = true;
      counts->exchanges_checked++;
    } else if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      counts->placements_checked++;
      float inputs[RERANK_NUM_INPUTS];
      rerank_move_inputs(&position, game, move, undo, inputs);
      const float *window_inputs = inputs + RERANK_TEST_CONTEXT_INPUTS;
      for (int feature_idx = 0; feature_idx < RERANK_LANE_FEATURES;
           feature_idx++) {
        if (window_inputs[feature_idx] != 0) {
          counts->moves_with_window_change++;
          break;
        }
      }
      if (window_inputs[RERANK_TEST_WINDOW_INPUTS] > 0) {
        counts->moves_with_hooks++;
      }
    }
  }
}

// rerank_top_move returns the move its description gives, and leaves the
// game as it was.
static void check_position_choice(Game *game, const RerankNet *rerank_net,
                                  Equity window, int max_moves,
                                  const MoveList *all_moves,
                                  MoveList *candidates, MoveUndo *undo,
                                  bool expect_static,
                                  RerankTestCounts *counts) {
  const Move *expected =
      expected_top_move(game, rerank_net, window, max_moves, all_moves, undo);
  char *cgp_before = game_get_cgp(game, true);
  const Move *chosen =
      rerank_top_move(game, rerank_net, window, max_moves, candidates, undo);
  char *cgp_after = game_get_cgp(game, true);
  assert(strings_equal(cgp_before, cgp_after));
  free(cgp_before);
  free(cgp_after);
  assert(compare_moves(chosen, expected, true) == -1);
  const Move *static_best = move_list_get_move(all_moves, 0);
  // The list's first move is the best by static equity.
  assert(compare_moves(move_list_get_move(candidates, 0), static_best, true) ==
         -1);
  const bool is_static = compare_moves(chosen, static_best, true) == -1;
  if (expect_static) {
    assert(is_static);
  } else if (!is_static) {
    counts->choices_not_static++;
  }
}

// Loads into config the first position, in a game of best static moves from
// seed, that has no more than max_bag tiles in the bag, and generates its
// moves. Returns how many tiles its bag has.
static int load_position_by_bag(Config *config, uint64_t seed, int max_bag) {
  Game *game = config_game_create(config);
  MoveList *move_list = move_list_create(1);
  game_seed(game, seed);
  draw_starting_racks(game);
  while (bag_get_letters(game_get_bag(game)) > max_bag) {
    play_move(get_top_equity_move(game, move_list), game, NULL);
  }
  assert(!game_over(game));
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  char *cgp = game_get_cgp(game, true);
  char *command = get_formatted_string("cgp %s", cgp);
  load_and_exec_config_or_die(config, command);
  load_and_exec_config_or_die(config, "gen");
  free(command);
  free(cgp);
  move_list_destroy(move_list);
  game_destroy(game);
  return bag_tiles;
}

// What a sim found for each of its plays.
typedef struct RerankTestSim {
  int num_plays;
  uint64_t num_samples[RERANK_TEST_SIM_PLAYS];
  double equity_mean[RERANK_TEST_SIM_PLAYS];
  double equity_variance[RERANK_TEST_SIM_PLAYS];
  double win_pct_mean[RERANK_TEST_SIM_PLAYS];
} RerankTestSim;

// What sim_results holds of a sim.
static RerankTestSim get_sim_found(const SimResults *sim_results) {
  RerankTestSim sim;
  sim.num_plays = sim_results_get_number_of_plays(sim_results);
  assert(sim.num_plays > 1 && sim.num_plays <= RERANK_TEST_SIM_PLAYS);
  for (int play_idx = 0; play_idx < sim.num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    const Stat *equity_stat = simmed_play_get_equity_stat(simmed_play);
    sim.num_samples[play_idx] = stat_get_num_samples(equity_stat);
    assert(sim.num_samples[play_idx] > 0);
    sim.equity_mean[play_idx] = stat_get_mean(equity_stat);
    sim.equity_variance[play_idx] = stat_get_variance(equity_stat);
    sim.win_pct_mean[play_idx] =
        stat_get_mean(simmed_play_get_win_pct_stat(simmed_play));
  }
  return sim;
}

// Sims config's position with its rollouts choosing moves by rerank_net, or
// by static equity alone if it is NULL. A sim context keeps the results of
// its first sim, so every sim of one context takes the same sim_results.
static RerankTestSim simulate_with_rerank_net(const Config *config,
                                              const RerankNet *rerank_net,
                                              SimCtx **sim_ctx,
                                              SimResults *sim_results) {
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
  assert(sim_args.rerank_net == NULL);
  sim_args.use_inference = false;
  sim_args.rerank_net = rerank_net;
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  ErrorStack *error_stack = error_stack_create();
  simulate(&sim_args, sim_ctx, sim_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return get_sim_found(sim_results);
}

// Whether two sims of a position gave every play the same rollouts.
static bool sims_are_identical(const RerankTestSim *sim_a,
                               const RerankTestSim *sim_b) {
  assert(sim_a->num_plays == sim_b->num_plays);
  for (int play_idx = 0; play_idx < sim_a->num_plays; play_idx++) {
    assert(sim_a->num_samples[play_idx] == sim_b->num_samples[play_idx]);
    if (sim_a->equity_mean[play_idx] != sim_b->equity_mean[play_idx] ||
        sim_a->equity_variance[play_idx] != sim_b->equity_variance[play_idx] ||
        sim_a->win_pct_mean[play_idx] != sim_b->win_pct_mean[play_idx]) {
      return false;
    }
  }
  return true;
}

// Sims config's position without a net, with zero_net and with
// few_tiles_net, in one sim context and then in a new one. A net whose
// correction is always 0 chooses the best static move, so its sim is the sim
// without a net. few_tiles_net chooses other moves, so its sim is another
// one if net_acts, which says whether the net has a say in this position's
// rollouts.
static void check_rerank_rollouts(const Config *config,
                                  const RerankNet *zero_net,
                                  const RerankNet *few_tiles_net,
                                  bool net_acts) {
  SimResults *sim_results = sim_results_create(0);
  SimCtx *sim_ctx = NULL;
  const RerankTestSim without_net =
      simulate_with_rerank_net(config, NULL, &sim_ctx, sim_results);
  const RerankTestSim with_zero_net =
      simulate_with_rerank_net(config, zero_net, &sim_ctx, sim_results);
  assert(sims_are_identical(&without_net, &with_zero_net));
  const RerankTestSim with_net =
      simulate_with_rerank_net(config, few_tiles_net, &sim_ctx, sim_results);
  assert(sims_are_identical(&without_net, &with_net) == !net_acts);
  // The net of one sim is not the next one's.
  const RerankTestSim without_net_again =
      simulate_with_rerank_net(config, NULL, &sim_ctx, sim_results);
  assert(sims_are_identical(&without_net, &without_net_again));
  sim_ctx_destroy(sim_ctx);
  sim_results_destroy(sim_results);
  // A sim context whose first sim has the net.
  sim_results = sim_results_create(0);
  sim_ctx = NULL;
  const RerankTestSim with_net_first =
      simulate_with_rerank_net(config, few_tiles_net, &sim_ctx, sim_results);
  assert(sims_are_identical(&with_net, &with_net_first));
  sim_ctx_destroy(sim_ctx);
  sim_results_destroy(sim_results);
}

// SimArgs.rerank_net: the net chooses the moves of a sim's rollouts with 1 to
// 7 tiles in the bag, when both players have one lexicon.
static void test_rerank_rollouts(const RerankNet *zero_net,
                                 const RerankNet *few_tiles_net) {
  const char *sim_settings =
      "-wmp true -s1 equity -s2 equity -r1 all -r2 all -numplays 5 -plies 4 "
      "-threads 1 -iter 60 -scond none -sinfer false -scensus false "
      "-lamc false -rlamc false -seed 11 -hr false -savesettings false";
  char *settings = get_formatted_string("set -lex CSW24 %s", sim_settings);
  Config *config = config_create_or_die(settings);
  free(settings);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  // Each seed's game comes to a position whose rollouts pass through 1 to 7
  // tiles in the bag.
  for (uint64_t seed = 1; seed <= RERANK_TEST_SIM_GAMES; seed++) {
    const int bag_tiles =
        load_position_by_bag(config, seed, RERANK_TEST_SIM_MAX_BAG);
    assert(bag_tiles > 1);
    check_rerank_rollouts(config, zero_net, few_tiles_net, true);
  }
  // The rollouts of the opening position's sim have a full bag, and those
  // of an endgame an empty one.
  load_position_by_bag(config, 1, RERANK_TEST_FULL_BAG);
  check_rerank_rollouts(config, zero_net, few_tiles_net, false);
  assert(load_position_by_bag(config, 1, 0) == 0);
  check_rerank_rollouts(config, zero_net, few_tiles_net, false);
  config_destroy(config);

  // With two lexica the net has no say.
  settings = get_formatted_string("set -l1 CSW21 -l2 NWL20 %s", sim_settings);
  config = config_create_or_die(settings);
  free(settings);
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  load_position_by_bag(config, 1, RERANK_TEST_SIM_MAX_BAG);
  check_rerank_rollouts(config, zero_net, few_tiles_net, false);
  config_destroy(config);
  error_stack_destroy(error_stack);
}

// Writes contents to <dir>/strategy/<name>.txt.
static void write_net_file(const char *dir, const char *name,
                           const char *contents) {
  char *strategy_dir = get_formatted_string("%s/strategy", dir);
  (void)cfile_mkdir(strategy_dir);
  char *path = get_formatted_string("%s/%s.txt", strategy_dir, name);
  ErrorStack *error_stack = error_stack_create();
  write_string_to_file(path, "w", contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  free(path);
  free(strategy_dir);
}

// Writes the net of a file made by create_test_net to
// <dir>/strategy/<name>.txt.
static void copy_net_file(const char *dir, const char *name,
                          const char *source_path) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = get_string_from_file(source_path, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  write_net_file(dir, name, contents);
  free(contents);
}

static void assert_rerank_net_names(const Config *config, const char *first,
                                    const char *second) {
  const PlayersData *players_data = config_get_players_data(config);
  const char *expected[2] = {first, second};
  for (int player_index = 0; player_index < 2; player_index++) {
    const RerankNet *rerank_net =
        players_data_get_rerank_net(players_data, player_index);
    if (expected[player_index] == NULL) {
      assert(rerank_net == NULL);
    } else {
      assert(rerank_net != NULL);
      assert_strings_equal(rerank_net_get_name(rerank_net),
                           expected[player_index]);
    }
    // The live game's players have the nets the players' data holds.
    const Game *game = config_get_game(config);
    if (game != NULL) {
      assert(player_get_rerank_net(game_get_player(game, player_index)) ==
             rerank_net);
    }
  }
}

// Whether a settings file keeps setting for the config.
static bool settings_file_keeps(const Config *config, const char *setting) {
  StringBuilder *saved = string_builder_create();
  config_add_saved_settings_to_string_builder(config, saved);
  const bool keeps = has_substring(string_builder_peek(saved), setting);
  string_builder_destroy(saved);
  return keeps;
}

// Sims the config's position as the sim command does, from one seed: the
// config takes a new one with every command.
static RerankTestSim simulate_by_config(Config *config) {
  load_and_exec_config_or_die(config, "set -seed 11");
  SimResults *sim_results = config_get_sim_results(config);
  assert(config_simulate_and_return_status(config, NULL, NULL, sim_results) ==
         ERROR_STATUS_SUCCESS);
  return get_sim_found(sim_results);
}

// Plays the config's autoplay games and returns their results as text. The
// caller frees.
static char *autoplay_by_config(Config *config, const char *options) {
  char *command = get_formatted_string("autoplay games %d -seed 5 %s",
                                       RERANK_TEST_AUTOPLAY_GAMES, options);
  load_and_exec_config_or_die(config, command);
  free(command);
  return autoplay_results_to_string(config_get_autoplay_results(config), false,
                                    false);
}

// The rerank, rerank1 and rerank2 options: a player's net by name, none, or
// auto for its lexicon's own, which the player's sims choose their rollouts'
// moves with.
static void test_rerank_option(const char *zero_net_path,
                               const char *few_tiles_net_path) {
  char *dir = test_platform_make_temporary_directory("magpie_rerank_option_");
  copy_net_file(dir, "zero", zero_net_path);
  copy_net_file(dir, "few_tiles", few_tiles_net_path);
  copy_net_file(dir, "CSW24_rerank", few_tiles_net_path);
  write_net_file(dir, "broken", "sizes 44 2\n");
  // A net, but not of the inputs the rerank computes.
  write_net_file(dir, "two_inputs",
                 "sizes 2 1 1 1\nmu 0 0\nsd 1 1\nw 1 1\nb 0\nw 1\nb 0\n"
                 "w 1\nb 0\n");
  char *settings = get_formatted_string(
      "set -lex CSW24 -path %s:%s -wmp true -s1 equity -s2 equity -r1 all "
      "-r2 all -numplays 5 -plies 4 -threads 1 -iter 60 -scond none "
      "-sinfer false -scensus false -lamc false -rlamc false -seed 11 "
      "-hr false -savesettings false",
      dir, DEFAULT_TEST_DATA_PATH);
  Config *config = config_create_or_die(settings);
  free(settings);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  load_position_by_bag(config, 1, RERANK_TEST_SIM_MAX_BAG);
  const int mover = game_get_player_on_turn_index(config_get_game(config)) + 1;

  // No net until one is asked for, and a settings file says nothing of it.
  assert_rerank_net_names(config, NULL, NULL);
  assert(!settings_file_keeps(config, "rerank"));
  const RerankTestSim without_net = simulate_by_config(config);

  // A net for both players is one net, and a sim with it chooses its
  // rollouts' moves by it.
  load_and_exec_config_or_die(config, "set -rerank zero");
  assert_rerank_net_names(config, "zero", "zero");
  assert(players_data_get_rerank_net(config_get_players_data(config), 0) ==
         players_data_get_rerank_net(config_get_players_data(config), 1));
  assert(settings_file_keeps(config, "-rerank1 zero"));
  assert(settings_file_keeps(config, "-rerank2 zero"));
  RerankTestSim with_net = simulate_by_config(config);
  assert(sims_are_identical(&without_net, &with_net));
  load_and_exec_config_or_die(config, "set -rerank few_tiles");
  with_net = simulate_by_config(config);
  assert(!sims_are_identical(&without_net, &with_net));

  // A sim's net is that of its player on turn, for both players' plies.
  char *command =
      get_formatted_string("set -rerank none -rerank%d few_tiles", mover);
  load_and_exec_config_or_die(config, command);
  free(command);
  assert_rerank_net_names(config, mover == 1 ? "few_tiles" : NULL,
                          mover == 2 ? "few_tiles" : NULL);
  const RerankTestSim with_movers_net = simulate_by_config(config);
  assert(sims_are_identical(&with_net, &with_movers_net));
  command = get_formatted_string("set -rerank few_tiles -rerank%d NONE", mover);
  load_and_exec_config_or_die(config, command);
  free(command);
  const RerankTestSim with_opponents_net = simulate_by_config(config);
  assert(sims_are_identical(&without_net, &with_opponents_net));

  // A net that is missing or does not load is an error that changes nothing.
  load_and_exec_config_or_die(config, "set -rerank1 zero -rerank2 few_tiles");
  assert_config_exec_status(config, "set -rerank1 broken",
                            ERROR_STATUS_RERANK_NET_INVALID_FILE);
  assert_config_exec_status(config, "set -rerank2 missing",
                            ERROR_STATUS_FILEPATH_FILE_NOT_FOUND);
  assert_rerank_net_names(config, "zero", "few_tiles");

  // The settings name the nets, and loading them back restores them.
  settings = get_formatted_string(
      "set -lex CSW24 -path %s:%s -rerank1 zero -rerank2 few_tiles", dir,
      DEFAULT_TEST_DATA_PATH);
  Config *named = config_create_or_die(settings);
  free(settings);
  StringBuilder *saved = string_builder_create();
  config_add_settings_to_string_builder(named, saved);
  Config *restored = config_create_or_die(string_builder_peek(saved));
  assert_rerank_net_names(restored, "zero", "few_tiles");
  config_destroy(restored);
  string_builder_destroy(saved);
  config_destroy(named);

  // auto is the lexicon's own net where the data has one.
  load_and_exec_config_or_die(config, "set -rerank auto");
  assert_rerank_net_names(config, "CSW24_rerank", "CSW24_rerank");
  assert(settings_file_keeps(config, "-rerank1 auto"));
  load_and_exec_config_or_die(config, "set -lex CSW21");
  assert_rerank_net_names(config, NULL, NULL);
  load_and_exec_config_or_die(config, "set -lex CSW24");
  assert_rerank_net_names(config, "CSW24_rerank", "CSW24_rerank");
  load_and_exec_config_or_die(config, "set -rerank none");
  assert_rerank_net_names(config, NULL, NULL);

  // Autoplay's simming players choose their rollouts' moves by their nets.
  char *games_without_net = autoplay_by_config(config, "-rerank none");
  char *games_with_zero_net = autoplay_by_config(config, "-rerank zero");
  char *games_with_net = autoplay_by_config(config, "-rerank1 few_tiles");
  assert_strings_equal(games_without_net, games_with_zero_net);
  assert(!strings_equal(games_without_net, games_with_net));
  free(games_with_net);
  free(games_with_zero_net);
  free(games_without_net);

  // A net of other inputs loads, and a sim with it is an error.
  load_position_by_bag(config, 1, RERANK_TEST_SIM_MAX_BAG);
  load_and_exec_config_or_die(config, "set -rerank two_inputs");
  assert(config_simulate_and_return_status(config, NULL, NULL,
                                           config_get_sim_results(config)) ==
         ERROR_STATUS_SIM_RERANK_NET_UNSUPPORTED);

  config_destroy(config);

  // The command line program, which takes each lexicon's own tables where
  // the data has them, leaves the lexicon's net out until it is asked for.
  char *data_paths = get_formatted_string("%s:%s", dir, DEFAULT_TEST_DATA_PATH);
  const ConfigArgs args = {.data_paths = data_paths,
                           .settings_filename = DEFAULT_TEST_SETTINGS_FILENAME,
                           .use_wmp = true,
                           .auto_tables = true};
  error_stack = error_stack_create();
  config = config_create(&args, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  load_and_exec_config_or_die(
      config, "set -lex CSW24 -threads 1 -savesettings false -hr false");
  assert_rerank_net_names(config, NULL, NULL);
  assert(!settings_file_keeps(config, "rerank"));
  load_and_exec_config_or_die(config, "set -rerank auto");
  assert_rerank_net_names(config, "CSW24_rerank", "CSW24_rerank");
  config_destroy(config);
  free(data_paths);

  test_platform_remove_directory_tree(dir);
  free(dir);
}

void test_rerank(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 1");
  Game *game = config_game_create(config);
  MoveList *move_list = move_list_create(1);
  MoveList *all_moves = move_list_create(RERANK_TEST_ALL_MOVES_CAPACITY);
  MoveList *candidates = move_list_create(RERANK_CANDIDATES_CAPACITY);
  MoveUndo *undo = malloc_or_die(sizeof(MoveUndo));
  char *directory = test_platform_make_temporary_directory("magpie_rerank_");
  char *path = get_formatted_string("%s/net.txt", directory);
  // A net whose correction is always 0, one that takes 30 points off a move
  // for each tile it plays (input 1, up to 8 tiles), and one that adds 40
  // points for each tile left in the bag after it (input 5).
  char *zero_net_path = get_formatted_string("%s/zero_net.txt", directory);
  char *few_tiles_net_path =
      get_formatted_string("%s/few_tiles_net.txt", directory);
  RerankNet *zero_net = create_test_net(zero_net_path, 1, 0.125, 0);
  RerankNet *few_tiles_net =
      create_test_net(few_tiles_net_path, 1, 0.125, -240);
  RerankNet *bag_net = create_test_net(path, 5, 0.01, 4000);
  const Equity wide_window = int_to_equity(12);
  const Equity narrow_window = int_to_equity(3);

  RerankTestCounts counts = {0};
  for (uint64_t seed = 1; seed <= RERANK_TEST_GAMES; seed++) {
    game_reset(game);
    game_seed(game, seed);
    draw_starting_racks(game);
    while (!game_over(game)) {
      generate_all_moves(game, all_moves);
      counts.positions++;
      check_position_inputs(game, few_tiles_net, all_moves, undo, &counts);
      check_position_choice(game, zero_net, wide_window, 12, all_moves,
                            candidates, undo, true, &counts);
      check_position_choice(game, few_tiles_net, wide_window, 12, all_moves,
                            candidates, undo, false, &counts);
      check_position_choice(game, few_tiles_net, narrow_window, 3, all_moves,
                            candidates, undo, false, &counts);
      check_position_choice(game, bag_net, wide_window, 2, all_moves,
                            candidates, undo, false, &counts);
      // One move scored is the best static move, whatever the net.
      check_position_choice(game, few_tiles_net, wide_window, 1, all_moves,
                            candidates, undo, true, &counts);
      play_move(get_top_equity_move(game, move_list), game, NULL);
    }
  }
  // The games gave the checks something to check.
  assert(counts.positions > 100);
  assert(counts.placements_checked > 1000);
  assert(counts.exchanges_checked > 50);
  assert(counts.moves_with_window_change > 100);
  assert(counts.moves_with_hooks > 500);
  assert(counts.choices_not_static > 100);

  test_rerank_rollouts(zero_net, few_tiles_net);
  test_rerank_option(zero_net_path, few_tiles_net_path);

  rerank_net_destroy(zero_net);
  rerank_net_destroy(few_tiles_net);
  rerank_net_destroy(bag_net);
  free(path);
  free(few_tiles_net_path);
  free(zero_net_path);
  test_platform_remove_directory_tree(directory);
  free(directory);
  free(undo);
  move_list_destroy(candidates);
  move_list_destroy(all_moves);
  move_list_destroy(move_list);
  game_destroy(game);
  config_destroy(config);
}
