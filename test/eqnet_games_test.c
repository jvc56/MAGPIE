// Research only (lab/eqnet): eqnetgames plays CSW24 game pairs between the
// static player and the static player re-ranked by a small net (see
// scripts/eqnet_train.py). Each pair plays one seed twice with the seats
// swapped. The net player takes the top K moves by static equity, adds the
// net's correction to each, and plays the best, on turns with more than
// RACK_SIZE tiles in the bag and tiles on the board (where the training rows
// came from); otherwise it plays as the static player.
//
// Environment:
//   EQNET_WEIGHTS  weights file from eqnet_train.py --set=context (required)
//   EQNET_PAIRS    game pairs (default 1000)
//   EQNET_SEED     seed base (default 1)
//   EQNET_K        candidates re-ranked (default 15)
//   EQNET_SCALE    factor on the net's correction (default 1; 0 must play
//                 exactly as static)
//   EQNET_MAXBAG   apply the net only with at most this many tiles in the
//                 bag (default 100: whenever the bag holds more than
//                 RACK_SIZE)
//   EQNET_WINDOW   when > 0, points: generate only the moves within this much
//                 static equity of the best (MOVE_RECORD_WITHIN_X_EQUITY_OF_
//                 BEST, which keeps shadow pruning) instead of every move
//   EQNET_MOVEGEN  1: the net player is the static player with the net
//                 attached (player_set_eqnet, ranked in movegen with
//                 EQNET_SLACK points of slack, default 5), and both players
//                 choose with get_top_move_for_player_on_turn
//   EQNET_SET      extra settings
#include "eqnet_games_test.h"

#include "../src/compat/ctime.h"
#include "../src/def/game_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/bonus_square.h"
#include "../src/ent/eqnet.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/move_undo.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/eqnet_rerank.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/str/move_string.h"
#include "../src/str/rack_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "eqnet_features.h"
#include "test_platform.h"
#include "test_util.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  EQNET_NET_MAX_LAYERS = 4,
  EQNET_NET_MAX_WIDTH = 64,
  EQNET_CONTEXT_INPUTS = 13,
  EQNET_HOOK_INPUTS = EQNET_CONTEXT_INPUTS + EQNET_HOOK_FEATURES,
  // Bingo-window inputs: the 6 features' change over the move, the 6 after
  // it, and the 7- and 8-window playability change times the unseen blanks
  // and S's.
  EQNET_WINDOW_FEATURES = 2 * EQNET_BINGO_FEATURES + 1,
  EQNET_WINDOW_INPUTS = EQNET_CONTEXT_INPUTS + EQNET_WINDOW_FEATURES,
  EQNET_WINDOW_HOOK_INPUTS = EQNET_WINDOW_INPUTS + EQNET_HOOK_FEATURES,
  // The second window set: nine features (fillable counts, both
  // playabilities) as change and after, two playability-times-power terms,
  // then the hooks.
  EQNET_WINDOW2_COLUMNS = 9,
  EQNET_WINDOW2_FEATURES = 2 * EQNET_WINDOW2_COLUMNS + 2,
  EQNET_WINDOW2_HOOK_INPUTS =
      EQNET_CONTEXT_INPUTS + EQNET_WINDOW2_FEATURES + EQNET_HOOK_FEATURES,
  EQNET_S_MACHINE_LETTER = 19,
};

typedef struct EqnetNet {
  int num_layers;
  int sizes[EQNET_NET_MAX_LAYERS + 1];
  float mu[EQNET_NET_MAX_WIDTH];
  float sd[EQNET_NET_MAX_WIDTH];
  float *weights[EQNET_NET_MAX_LAYERS];
  float *biases[EQNET_NET_MAX_LAYERS];
} EqnetNet;

static int eqnet_games_env_int(const char *name, int fallback) {
  const char *text = getenv(name);
  return text != NULL && text[0] != '\0' ? (int)strtol(text, NULL, 10)
                                         : fallback;
}

static void eqnet_read_floats(FILE *file, const char *label, float *dest,
                              int count) {
  char word[32];
  if (fscanf(file, "%31s", word) != 1 || strcmp(word, label) != 0) {
    log_fatal("eqnetgames: expected '%s' in the weights file", label);
  }
  for (int idx = 0; idx < count; idx++) {
    if (fscanf(file, "%f", &dest[idx]) != 1) {
      log_fatal("eqnetgames: short '%s' row", label);
    }
  }
}

static void eqnet_net_load(EqnetNet *net, const char *path) {
  FILE *file = fopen(path, "r");
  if (file == NULL) {
    log_fatal("eqnetgames: cannot open %s", path);
  }
  char line[256];
  if (fgets(line, sizeof(line), file) == NULL ||
      strncmp(line, "sizes", 5) != 0) {
    log_fatal("eqnetgames: no sizes row");
  }
  int count = 0;
  char *cursor = line + 5;
  char *end = NULL;
  for (long value = strtol(cursor, &end, 10); end != cursor;
       value = strtol(cursor, &end, 10)) {
    if (count > EQNET_NET_MAX_LAYERS) {
      log_fatal("eqnetgames: too many layers");
    }
    net->sizes[count++] = (int)value;
    cursor = end;
  }
  net->num_layers = count - 1;
  if ((net->sizes[0] != EQNET_CONTEXT_INPUTS &&
       net->sizes[0] != EQNET_HOOK_INPUTS &&
       net->sizes[0] != EQNET_WINDOW_INPUTS &&
       net->sizes[0] != EQNET_WINDOW_HOOK_INPUTS &&
       net->sizes[0] != EQNET_WINDOW2_HOOK_INPUTS &&
       net->sizes[0] != EQNET_LEAVE_NUM_INPUTS) ||
      (net->sizes[net->num_layers] != 1 &&
       net->sizes[net->num_layers] != 2)) {
    log_fatal("eqnetgames: expected %d or %d inputs and 1 output",
              EQNET_CONTEXT_INPUTS, EQNET_HOOK_INPUTS);
  }
  eqnet_read_floats(file, "mu", net->mu, net->sizes[0]);
  eqnet_read_floats(file, "sd", net->sd, net->sizes[0]);
  for (int layer = 0; layer < net->num_layers; layer++) {
    if (net->sizes[layer + 1] > EQNET_NET_MAX_WIDTH) {
      log_fatal("eqnetgames: layer too wide");
    }
    const int num_weights = net->sizes[layer] * net->sizes[layer + 1];
    net->weights[layer] = malloc_or_die(sizeof(float) * (size_t)num_weights);
    net->biases[layer] =
        malloc_or_die(sizeof(float) * (size_t)net->sizes[layer + 1]);
    eqnet_read_floats(file, "w", net->weights[layer], num_weights);
    eqnet_read_floats(file, "b", net->biases[layer], net->sizes[layer + 1]);
  }
  fclose(file);
}

static void eqnet_net_destroy(EqnetNet *net) {
  for (int layer = 0; layer < net->num_layers; layer++) {
    free(net->weights[layer]);
    free(net->biases[layer]);
  }
}

// The net's correction, in points, for one candidate's inputs.
// A two-head net's second output: win probability, in percent, up to a
// constant for the position.
static double eqnet_net_win_output = 0;
// With a two-head net, a candidate ranks by its win output plus its spread
// value (static equity plus the spread output) divided by this; 0 ranks by
// the spread value alone.
static double eqnet_spread_per_win = 0;
// EQNET_WINDOW_SET: which totals a net with the first set's 13 window inputs
// reads. 0 = counts of every window with the share playability (the engine's
// first set); 1 = counts of fillable windows only, share playability; 2 =
// fillable counts with the rack-holds playability. In 1 and 2 a window with
// a square that admits no tile adds nothing to any input.
static int eqnet_window_set = 0;

static double eqnet_net_eval(const EqnetNet *net, const float *inputs) {
  float acts[EQNET_NET_MAX_WIDTH];
  float next[EQNET_NET_MAX_WIDTH];
  for (int idx = 0; idx < net->sizes[0]; idx++) {
    acts[idx] = (inputs[idx] - net->mu[idx]) / net->sd[idx];
  }
  for (int layer = 0; layer < net->num_layers; layer++) {
    const int fan_in = net->sizes[layer];
    const int fan_out = net->sizes[layer + 1];
    for (int out = 0; out < fan_out; out++) {
      float sum = net->biases[layer][out];
      for (int in = 0; in < fan_in; in++) {
        sum += acts[in] * net->weights[layer][in * fan_out + out];
      }
      if (layer < net->num_layers - 1) {
        sum = sum < 0 ? 0 : (sum > 1 ? 1 : sum);
      }
      next[out] = sum;
    }
    memcpy(acts, next, sizeof(float) * (size_t)fan_out);
  }
  eqnet_net_win_output = net->sizes[net->num_layers] == 2 ? acts[1] : 0;
  return acts[0];
}

// The leave a move keeps from rack.
// Running sums of the inputs over re-ranked candidates, for checking them
// against the training means (EQNET_DEBUG).
static double eqnet_input_sums[EQNET_WINDOW2_HOOK_INPUTS];
// Scratch for the board after a candidate, for the hook inputs.
static Game *eqnet_after;
static double eqnet_input_count;

// CSW24 machine letters of A, E, I, O and U.
static const int eqnet_vowels[] = {1, 5, 9, 15, 21};

// The net player's move: the top K by static equity, re-ranked.
static int eqnet_max_bag = 100;
static int eqnet_window = 0;
static const EqNet *eqnet_movegen_net = NULL;
static Equity eqnet_movegen_slack = 0;
// EQNET_COMPARE=1: every candidate's inputs are also computed by the
// engine's rerank code (src/impl/eqnet_rerank.c) and compared.
static bool eqnet_compare = false;
static MoveUndo *eqnet_compare_undo = NULL;
static long eqnet_compare_candidates = 0;
static long eqnet_compare_mismatches = 0;
static double eqnet_compare_max_diff = 0;
static int eqnet_compare_worst_input = -1;

static const Move *eqnet_pick(Game *game, MoveList *moves, MoveList *best,
                              const EqnetNet *net, double scale, int *changed) {
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  const Board *board = game_get_board(game);
  if (bag_tiles <= RACK_SIZE || bag_tiles > eqnet_max_bag ||
      (board_get_tiles_played(board) == 0 &&
       getenv("MAGPIE_RERANK_OPENING_OFF") != NULL)) {
    return get_top_equity_move(game, best);
  }
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = moves,
      .move_record_type = eqnet_window > 0 ? MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST
                                           : MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = int_to_equity(eqnet_window),
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  const int count = move_list_get_count(moves);
  if (count == 0) {
    return get_top_equity_move(game, best);
  }
  const int mover = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, mover);
  const Rack *rack = player_get_rack(player);
  const KLV *klv = player_get_klv(player);
  const LetterDistribution *ld = game_get_ld(game);
  const double margin =
      (double)(player_get_score(player) -
               player_get_score(game_get_player(game, 1 - mover))) /
      1000.0;
  // The mover's unseen tiles: the bag and the opponent's rack.
  const Bag *bag = game_get_bag(game);
  const Rack *opp_rack = player_get_rack(game_get_player(game, 1 - mover));
  double unseen_total = 0;
  double unseen_vowels = 0;
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    const int held = bag_get_letter(bag, (MachineLetter)ml) +
                     rack_get_letter(opp_rack, (MachineLetter)ml);
    unseen_total += held;
    for (int vowel_idx = 0; vowel_idx < 5; vowel_idx++) {
      if (ml == eqnet_vowels[vowel_idx]) {
        unseen_vowels += held;
      }
    }
  }
  const int board_tiles = board_get_tiles_played(board);
  const bool window2_inputs = net->sizes[0] == EQNET_WINDOW2_HOOK_INPUTS;
  const bool hook_inputs = net->sizes[0] == EQNET_HOOK_INPUTS ||
                           net->sizes[0] == EQNET_WINDOW_HOOK_INPUTS ||
                           window2_inputs;
  const bool window_inputs = net->sizes[0] == EQNET_WINDOW_INPUTS ||
                             net->sizes[0] == EQNET_WINDOW_HOOK_INPUTS;
  const int hook_offset =
      window2_inputs
          ? EQNET_CONTEXT_INPUTS + EQNET_WINDOW2_FEATURES
          : (window_inputs ? EQNET_WINDOW_INPUTS : EQNET_CONTEXT_INPUTS);
  static const int window2_columns[EQNET_WINDOW2_COLUMNS] = {6, 1, 9, 7, 3,
                                                             10, 8, 5, 11};
  Rack unseen;
  if (hook_inputs || window_inputs || window2_inputs) {
    rack_set_dist_size_and_reset(&unseen, ld_get_size(ld));
    for (int ml = 0; ml < ld_get_size(ld); ml++) {
      const int held = bag_get_letter(bag, (MachineLetter)ml) +
                       rack_get_letter(opp_rack, (MachineLetter)ml);
      for (int count_idx = 0; count_idx < held; count_idx++) {
        rack_add_letter(&unseen, (MachineLetter)ml);
      }
    }
  }
  static const int window_set_columns[3][EQNET_BINGO_FEATURES] = {
      {0, 1, 2, 3, 4, 5}, {6, 1, 7, 3, 8, 5}, {6, 9, 7, 10, 8, 11}};
  const int *set_columns = window_set_columns[eqnet_window_set];
  const bool window_alt = window_inputs && eqnet_window_set != 0;
  double bingo2_before[EQNET_BINGO_FEATURES2] = {0};
  if (window2_inputs || window_alt) {
    eqnet_bingo_features2(board, ld, &unseen, bingo2_before);
  }
  double bingo_before[EQNET_BINGO_FEATURES] = {0};
  double power = 0;
  if (window2_inputs) {
    power = rack_get_letter(&unseen, BLANK_MACHINE_LETTER) +
            rack_get_letter(&unseen, EQNET_S_MACHINE_LETTER);
  }
  if (window_inputs) {
    eqnet_bingo_features(board, ld, &unseen, bingo_before);
    power = rack_get_letter(&unseen, BLANK_MACHINE_LETTER) +
            rack_get_letter(&unseen, EQNET_S_MACHINE_LETTER);
  }
  EqRerankPosition engine_position;
  if (eqnet_compare) {
    eqnet_rerank_position_load_set(&engine_position, game, net->sizes[0],
                                   eqnet_window_set);
  }
  Rack leave;
  int best_idx = 0;
  int static_idx = 0;
  double best_value = -1e300;
  double static_value = -1e300;
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const Move *move = move_list_get_move(moves, move_idx);
    eqnet_move_leave(move, rack, &leave);
    const double equity = (double)move_get_equity(move) / 1000.0;
    const double score = (double)move_get_score(move) / 1000.0;
    const double leave_value =
        (double)klv_get_leave_value(klv, &leave) / 1000.0;
    const int tiles = move_get_tiles_played(move);
    double leave_vowels = 0;
    for (int vowel_idx = 0; vowel_idx < 5; vowel_idx++) {
      leave_vowels +=
          rack_get_letter(&leave, (MachineLetter)eqnet_vowels[vowel_idx]);
    }
    float inputs[EQNET_WINDOW2_HOOK_INPUTS] = {
        (float)score,
        (float)tiles,
        (float)leave_value,
        (float)(equity - score - leave_value),
        (float)bag_tiles,
        (float)(bag_tiles - tiles),
        (float)(margin + score),
        (float)(board_tiles + tiles),
        (float)rack_get_total_letters(&leave),
        (float)leave_vowels,
        (float)rack_get_letter(&leave, BLANK_MACHINE_LETTER),
        (float)unseen_total,
        (float)(unseen_vowels / (unseen_total > 1 ? unseen_total : 1)),
    };
    if (hook_inputs || window_inputs) {
      game_copy(eqnet_after, game);
      play_move_without_drawing_tiles(move, eqnet_after);
    }
    if (window2_inputs) {
      double after2[EQNET_BINGO_FEATURES2];
      eqnet_bingo_features2(game_get_board(eqnet_after), ld, &unseen, after2);
      double change2[EQNET_BINGO_FEATURES2];
      for (int idx = 0; idx < EQNET_BINGO_FEATURES2; idx++) {
        change2[idx] = after2[idx] - bingo2_before[idx];
      }
      for (int idx = 0; idx < EQNET_WINDOW2_COLUMNS; idx++) {
        inputs[EQNET_CONTEXT_INPUTS + idx] =
            (float)change2[window2_columns[idx]];
        inputs[EQNET_CONTEXT_INPUTS + EQNET_WINDOW2_COLUMNS + idx] =
            (float)after2[window2_columns[idx]];
      }
      inputs[EQNET_CONTEXT_INPUTS + 2 * EQNET_WINDOW2_COLUMNS] =
          (float)((change2[1] + change2[3]) * power);
      inputs[EQNET_CONTEXT_INPUTS + 2 * EQNET_WINDOW2_COLUMNS + 1] =
          (float)((change2[9] + change2[10]) * power);
    }
    if (window_alt) {
      double after2[EQNET_BINGO_FEATURES2];
      eqnet_bingo_features2(game_get_board(eqnet_after), ld, &unseen, after2);
      for (int idx = 0; idx < EQNET_BINGO_FEATURES; idx++) {
        const int col = set_columns[idx];
        inputs[EQNET_CONTEXT_INPUTS + idx] =
            (float)(after2[col] - bingo2_before[col]);
        inputs[EQNET_CONTEXT_INPUTS + EQNET_BINGO_FEATURES + idx] =
            (float)after2[col];
      }
      const int seven = set_columns[1];
      const int eight = set_columns[3];
      inputs[EQNET_CONTEXT_INPUTS + 2 * EQNET_BINGO_FEATURES] =
          (float)((after2[seven] - bingo2_before[seven] + after2[eight] -
                   bingo2_before[eight]) *
                  power);
    } else if (window_inputs) {
      double bingo_after[EQNET_BINGO_FEATURES];
      eqnet_bingo_features(game_get_board(eqnet_after), ld, &unseen,
                           bingo_after);
      for (int idx = 0; idx < EQNET_BINGO_FEATURES; idx++) {
        inputs[EQNET_CONTEXT_INPUTS + idx] =
            (float)(bingo_after[idx] - bingo_before[idx]);
        inputs[EQNET_CONTEXT_INPUTS + EQNET_BINGO_FEATURES + idx] =
            (float)bingo_after[idx];
      }
      inputs[EQNET_CONTEXT_INPUTS + 2 * EQNET_BINGO_FEATURES] =
          (float)((bingo_after[1] - bingo_before[1] + bingo_after[3] -
                   bingo_before[3]) *
                  power);
    }
    if (hook_inputs) {
      double hook[EQNET_HOOK_FEATURES];
      eqnet_hook_features(board, game_get_board(eqnet_after), ld, &unseen,
                          &leave, hook);
      for (int hook_idx = 0; hook_idx < EQNET_HOOK_FEATURES; hook_idx++) {
        const double value = hook[hook_idx] > 0 ? hook[hook_idx] : 0;
        inputs[hook_offset + hook_idx] = (float)log1p(value);
      }
    }
    if (eqnet_compare) {
      float engine_inputs[EQNET_WINDOW2_HOOK_INPUTS] = {0};
      eqnet_rerank_move_inputs(&engine_position, game, move, eqnet_compare_undo,
                               engine_inputs);
      eqnet_compare_candidates++;
      bool mismatch = false;
      for (int input_idx = 0; input_idx < net->sizes[0]; input_idx++) {
        const double diff =
            fabs((double)engine_inputs[input_idx] - (double)inputs[input_idx]);
        const double scale = fabs((double)inputs[input_idx]) + 1.0;
        if (diff / scale > eqnet_compare_max_diff) {
          eqnet_compare_max_diff = diff / scale;
          eqnet_compare_worst_input = input_idx;
        }
        mismatch = mismatch || diff / scale > 1e-5;
      }
      eqnet_compare_mismatches += mismatch;
    }
    for (int input_idx = 0; input_idx < net->sizes[0]; input_idx++) {
      eqnet_input_sums[input_idx] += inputs[input_idx];
    }
    eqnet_input_count++;
    double value = equity + scale * eqnet_net_eval(net, inputs);
    if (net->sizes[net->num_layers] == 2 && eqnet_spread_per_win > 0) {
      value = eqnet_net_win_output + value / eqnet_spread_per_win;
    }
    if (value > best_value) {
      best_value = value;
      best_idx = move_idx;
    }
    if (equity > static_value) {
      static_value = equity;
      static_idx = move_idx;
    }
  }
  *changed += best_idx != static_idx;
  if (best_idx == static_idx) {
    return get_top_equity_move(game, best);
  }
  return move_list_get_move(moves, best_idx);
}

// Plays one game with the net player in seat net_seat and returns the net
// player's final spread, in points.
static int eqnet_play_game(Game *game, uint64_t seed, int start, int net_seat,
                           MoveList *moves, MoveList *best, const EqnetNet *net,
                           double scale, int *changed, int *net_turns) {
  game_reset(game);
  game_seed(game, seed);
  game_set_starting_player_index(game, start);
  draw_starting_racks(game);
  if (eqnet_movegen_net != NULL) {
    for (int seat = 0; seat < 2; seat++) {
      player_set_eqnet(game_get_player(game, seat),
                       seat == net_seat ? eqnet_movegen_net : NULL,
                       eqnet_movegen_slack, eqnet_max_bag);
    }
  }
  while (!game_over(game)) {
    const int mover = game_get_player_on_turn_index(game);
    const Move *move = NULL;
    if (eqnet_movegen_net != NULL) {
      if (mover == net_seat) {
        (*net_turns)++;
      }
      move = get_top_move_for_player_on_turn(game, best, false);
    } else if (mover == net_seat) {
      (*net_turns)++;
      move = eqnet_pick(game, moves, best, net, scale, changed);
    } else {
      move = get_top_equity_move(game, best);
    }
    play_move(move, game, NULL);
  }
  return equity_to_int(player_get_score(game_get_player(game, net_seat)) -
                       player_get_score(game_get_player(game, 1 - net_seat)));
}

void test_eqnet_games(void) {
  const char *weights_path = getenv("EQNET_WEIGHTS");
  if (weights_path == NULL || weights_path[0] == '\0') {
    log_fatal("eqnetgames: set EQNET_WEIGHTS");
  }
  const int pairs = eqnet_games_env_int("EQNET_PAIRS", 1000);
  const uint64_t seed = (uint64_t)eqnet_games_env_int("EQNET_SEED", 1);
  const int top_k = eqnet_games_env_int("EQNET_K", 15);
  const char *scale_text = getenv("EQNET_SCALE");
  const double scale =
      scale_text != NULL && scale_text[0] != '\0' ? atof(scale_text) : 1.0;
  const char *extra = getenv("EQNET_SET");
  eqnet_max_bag = eqnet_games_env_int("EQNET_MAXBAG", 100);
  eqnet_window = eqnet_games_env_int("EQNET_WINDOW", 0);
  EqNet *movegen_net = NULL;
  if (eqnet_games_env_int("EQNET_MOVEGEN", 0) != 0) {
    ErrorStack *load_errors = error_stack_create();
    movegen_net = eqnet_create(weights_path, load_errors);
    if (!error_stack_is_empty(load_errors)) {
      error_stack_print_and_reset(load_errors);
      log_fatal("eqnetgames: cannot load %s", weights_path);
    }
    error_stack_destroy(load_errors);
    eqnet_movegen_net = movegen_net;
    eqnet_movegen_slack = int_to_equity(eqnet_games_env_int("EQNET_SLACK", 5));
  }
  EqnetNet net = {0};
  eqnet_net_load(&net, weights_path);
  eqnet_spread_per_win =
      (double)eqnet_games_env_int("EQNET_SPREAD_PER_WIN", 0);
  eqnet_window_set = eqnet_games_env_int(
      "EQNET_WINDOW_SET", EQNET_RERANK_DEFAULT_WINDOW_SET);
  if (eqnet_window_set < 0 || eqnet_window_set > 2) {
    log_fatal("EQNET_WINDOW_SET must be 0, 1 or 2");
  }
  eqnet_compare = eqnet_games_env_int("EQNET_COMPARE", 0) != 0;
  if (eqnet_compare) {
    eqnet_compare_undo = malloc_or_die(sizeof(MoveUndo));
  }

  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat %s -threads 1 -numplays 1 -savesettings false "
      "-autosavegcg false %s",
      eqnet_pat_setting(), extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 "
              "-lex CSW24;");
  Game *game = config_get_game(config);
  eqnet_after = game_duplicate(game);
  MoveList *moves = move_list_create(top_k);
  MoveList *best = move_list_create(1);

  double spread_sum = 0;
  double spread_sq = 0;
  double win_sum = 0;
  double win_sq = 0;
  int differing = 0;
  int changed = 0;
  int net_turns = 0;
  for (int pair_idx = 0; pair_idx < pairs; pair_idx++) {
    const uint64_t game_seed_value =
        seed * UINT64_C(1000003) + (uint64_t)pair_idx;
    const int start = pair_idx % 2;
    const int first = eqnet_play_game(game, game_seed_value, start, 0, moves,
                                      best, &net, scale, &changed, &net_turns);
    const int second = eqnet_play_game(game, game_seed_value, start, 1, moves,
                                       best, &net, scale, &changed, &net_turns);
    // Per pair: the net player's spread summed over both seats, and its
    // wins (a tie counts half) less one, so 0 means even.
    const double pair_spread = first + second;
    const double pair_wins = (first > 0) + 0.5 * (first == 0) + (second > 0) +
                             0.5 * (second == 0) - 1.0;
    spread_sum += pair_spread;
    spread_sq += pair_spread * pair_spread;
    win_sum += pair_wins;
    win_sq += pair_wins * pair_wins;
    differing += first != -second;
    if ((pair_idx + 1) % 500 == 0 || pair_idx + 1 == pairs) {
      const double count = pair_idx + 1;
      const double spread_mean = spread_sum / count;
      const double win_mean = win_sum / count;
      const double spread_se =
          sqrt((spread_sq / count - spread_mean * spread_mean) / count);
      const double win_se =
          sqrt((win_sq / count - win_mean * win_mean) / count);
      printf("EQNETGAMES pairs %d spread/pair %+.3f se %.3f "
             "wins/game %+.4f se %.4f differing %d changed_turns %d/%d\n",
             pair_idx + 1, spread_mean, spread_se, win_mean / 2.0, win_se / 2.0,
             differing, changed, net_turns);
      (void)fflush(stdout);
    }
  }
  if (eqnet_compare) {
    printf("EQNETCOMPARE candidates %ld mismatches %ld max relative diff "
           "%.3g at input %d\n",
           eqnet_compare_candidates, eqnet_compare_mismatches,
           eqnet_compare_max_diff, eqnet_compare_worst_input);
    free(eqnet_compare_undo);
    eqnet_compare_undo = NULL;
    eqnet_compare = false;
  }
  if (getenv("EQNET_DEBUG") != NULL) {
    printf("EQNETINPUTS");
    for (int input_idx = 0; input_idx < net.sizes[0]; input_idx++) {
      printf(" %.4g/%.4g", eqnet_input_sums[input_idx] / eqnet_input_count,
             net.mu[input_idx]);
    }
    printf("\n");
  }
  game_destroy(eqnet_after);
  eqnet_movegen_net = NULL;
  eqnet_destroy(movegen_net);
  move_list_destroy(best);
  move_list_destroy(moves);
  config_destroy(config);
  eqnet_net_destroy(&net);
}

// eqnetcheck: on positions from static self-play, the best move the static
// player's movegen finds with the equity net (pruning against the best less
// the slack) must have the largest ranking value, static equity plus the
// net's correction clamped at the slack, of every move, which a generation of
// every move and the unfolded reference net (eqnet_net_eval) compute.
//   EQNET_WEIGHTS   weights file (required)
//   EQNET_POSITIONS positions to check (default 2000)
//   EQNET_SLACK     slack in points (default 5)
static void eqnet_check_positions(const char *weights_path, int positions,
                                  int slack_points, bool quiet,
                                  const char *extra) {
  EqnetNet reference = {0};
  eqnet_net_load(&reference, weights_path);
  ErrorStack *errors = error_stack_create();
  EqNet *eqnet = eqnet_create(weights_path, errors);
  if (!error_stack_is_empty(errors)) {
    error_stack_print_and_reset(errors);
    log_fatal("eqnetcheck: cannot load %s", weights_path);
  }
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat %s -threads 1 -numplays 1 -savesettings false "
      "-autosavegcg false %s",
      eqnet_pat_setting(), extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 "
              "-lex CSW24;");
  Game *game = config_get_game(config);
  const Equity slack = int_to_equity(slack_points);
  MoveList *all = move_list_create(10000);
  MoveList *best = move_list_create(1);
  MoveList *play = move_list_create(1);
  int checked = 0;
  int differing_moves = 0;
  int changed_by_net = 0;
  double max_value_gap = 0;
  for (uint64_t game_idx = 0; checked < positions; game_idx++) {
    game_reset(game);
    game_seed(game, UINT64_C(4242) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    while (!game_over(game) && checked < positions) {
      const int mover = game_get_player_on_turn_index(game);
      Player *player = game_get_player(game, mover);
      const int bag_tiles = bag_get_letters(game_get_bag(game));
      if (bag_tiles > RACK_SIZE &&
          board_get_tiles_played(game_get_board(game)) > 0) {
        // Brute force: every move, ranked by the reference net.
        player_set_eqnet(player, NULL, 0, 0);
        const MoveGenArgs all_args = {
            .game = game,
            .move_list = all,
            .move_record_type = MOVE_RECORD_ALL,
            .move_sort_type = MOVE_SORT_EQUITY,
            .override_kwg = NULL,
            .eq_margin_movegen = 0,
            .target_equity = EQUITY_MAX_VALUE,
        };
        generate_moves(&all_args);
        const Rack *rack = player_get_rack(player);
        const KLV *klv = player_get_klv(player);
        const LetterDistribution *ld = game_get_ld(game);
        const Bag *bag = game_get_bag(game);
        const Rack *opp_rack =
            player_get_rack(game_get_player(game, 1 - mover));
        double unseen_total = 0;
        double unseen_vowels = 0;
        for (int ml = 0; ml < ld_get_size(ld); ml++) {
          const int held = bag_get_letter(bag, (MachineLetter)ml) +
                           rack_get_letter(opp_rack, (MachineLetter)ml);
          unseen_total += held;
          for (int vowel_idx = 0; vowel_idx < 5; vowel_idx++) {
            if (ml == eqnet_vowels[vowel_idx]) {
              unseen_vowels += held;
            }
          }
        }
        const double margin = equity_to_double(
            player_get_score(player) -
            player_get_score(game_get_player(game, 1 - mover)));
        const int board_tiles = board_get_tiles_played(game_get_board(game));
        double best_value = -1e300;
        double static_best = -1e300;
        int best_idx = -1;
        int static_idx = -1;
        Rack leave;
        for (int move_idx = 0; move_idx < move_list_get_count(all);
             move_idx++) {
          const Move *move = move_list_get_move(all, move_idx);
          if (move_get_type(move) == GAME_EVENT_PASS) {
            continue;
          }
          eqnet_move_leave(move, rack, &leave);
          const double equity = equity_to_double(move_get_equity(move));
          const double score = equity_to_double(move_get_score(move));
          const double leave_value =
              equity_to_double(klv_get_leave_value(klv, &leave));
          const int tiles = move_get_tiles_played(move);
          double leave_vowels = 0;
          for (int vowel_idx = 0; vowel_idx < 5; vowel_idx++) {
            leave_vowels +=
                rack_get_letter(&leave, (MachineLetter)eqnet_vowels[vowel_idx]);
          }
          float inputs[EQNET_HOOK_INPUTS] = {
              (float)score,
              (float)tiles,
              (float)leave_value,
              (float)(equity - score - leave_value),
              (float)bag_tiles,
              (float)(bag_tiles - tiles),
              (float)(margin + score),
              (float)(board_tiles + tiles),
              (float)rack_get_total_letters(&leave),
              (float)leave_vowels,
              (float)rack_get_letter(&leave, BLANK_MACHINE_LETTER),
              (float)unseen_total,
              (float)(unseen_vowels / (unseen_total > 1 ? unseen_total : 1)),
          };
          double correction = 0;
          if (reference.sizes[0] == EQNET_LEAVE_NUM_INPUTS) {
            // A leave net: the position and the leave (leavenet_train.py).
            const int leave_size = rack_get_total_letters(&leave);
            const double share =
                unseen_vowels / (unseen_total > 1 ? unseen_total : 1);
            const int draws = tiles < bag_tiles ? tiles : bag_tiles;
            int duplicated = 0;
            float leave_inputs[EQNET_LEAVE_NUM_INPUTS] = {
                (float)bag_tiles,
                (float)margin,
                (float)board_tiles,
                (float)unseen_total,
                (float)share,
                (float)(bag_tiles < 40 ? bag_tiles : 40),
                (float)tiles,
                (float)leave_value,
                (float)leave_size,
                (float)leave_vowels,
                (float)rack_get_letter(&leave, BLANK_MACHINE_LETTER),
                bag_tiles - tiles < RACK_SIZE ? 1.0F : 0.0F,
                (float)(leave_vowels + draws * share),
                (float)(draws * share * (1 - share)),
                0,
            };
            for (int ml = 0; ml < EQNET_LEAVE_NUM_LETTERS; ml++) {
              const int held = rack_get_letter(&leave, (MachineLetter)ml);
              leave_inputs[EQNET_LEAVE_NUM_INPUTS - EQNET_LEAVE_NUM_LETTERS +
                           ml] = (float)held;
              duplicated += held > 1;
            }
            leave_inputs[14] = (float)duplicated;
            correction = eqnet_net_eval(&reference, leave_inputs);
          } else {
            correction = eqnet_net_eval(&reference, inputs);
            if (correction > slack_points) {
              correction = slack_points;
            }
          }
          if (equity + correction > best_value) {
            best_value = equity + correction;
            best_idx = move_idx;
          }
          if (equity > static_best) {
            static_best = equity;
            static_idx = move_idx;
          }
        }
        // The movegen with the net.
        player_set_eqnet(player, eqnet, slack, 100);
        const Move *found = get_top_move_for_player_on_turn(game, play, false);
        const double found_value = equity_to_double(move_get_equity(found));
        if (best_idx >= 0) {
          const Move *brute = move_list_get_move(all, best_idx);
          const double gap = fabs(found_value - best_value);
          if (gap > max_value_gap) {
            max_value_gap = gap;
          }
          if (compare_moves(found, brute, true) != 0 &&
              !(move_get_score(found) == move_get_score(brute) &&
                move_get_tiles_played(found) == move_get_tiles_played(brute) &&
                move_get_row_start(found) == move_get_row_start(brute) &&
                move_get_col_start(found) == move_get_col_start(brute))) {
            differing_moves++;
            if (gap > 0.01) {
              StringBuilder *sb = string_builder_create();
              string_builder_add_move(sb, game_get_board(game), found, ld,
                                      true);
              string_builder_add_string(sb, " | brute ");
              string_builder_add_move(sb, game_get_board(game), brute, ld,
                                      true);
              // The found move's static equity in the brute force list.
              double found_static = 0;
              for (int move_idx = 0; move_idx < move_list_get_count(all);
                   move_idx++) {
                const Move *other = move_list_get_move(all, move_idx);
                if (move_get_score(other) == move_get_score(found) &&
                    move_get_row_start(other) == move_get_row_start(found) &&
                    move_get_col_start(other) == move_get_col_start(found) &&
                    move_get_tiles_played(other) ==
                        move_get_tiles_played(found) &&
                    move_get_dir(other) == move_get_dir(found) &&
                    move_get_type(other) == move_get_type(found)) {
                  found_static = equity_to_double(move_get_equity(other));
                }
              }
              printf("EQNETCHECK MISMATCH %s found_static %.4f brute_static "
                     "%.4f\n",
                     string_builder_peek(sb), found_static,
                     equity_to_double(move_get_equity(brute)));
              string_builder_destroy(sb);
              log_fatal("eqnetcheck: position %d: movegen found value %.4f, "
                        "the best move's is %.4f",
                        checked, found_value, best_value);
            }
          }
          changed_by_net += best_idx != static_idx;
        }
        player_set_eqnet(player, NULL, 0, 0);
        checked++;
      }
      play_move(get_top_equity_move(game, best), game, NULL);
    }
  }
  if (!quiet) {
    printf("EQNETCHECK positions %d differing_moves %d (ties) changed_by_net "
           "%d max_value_gap %.5f\n",
           checked, differing_moves, changed_by_net, max_value_gap);
  }
  if (changed_by_net == 0) {
    log_fatal("eqnetcheck: the net changed no move, which checks nothing");
  }
  move_list_destroy(play);
  move_list_destroy(best);
  move_list_destroy(all);
  config_destroy(config);
  eqnet_destroy(eqnet);
  eqnet_net_destroy(&reference);
  error_stack_destroy(errors);
}

void test_eqnet_check(void) {
  const char *weights_path = getenv("EQNET_WEIGHTS");
  if (weights_path == NULL || weights_path[0] == '\0') {
    log_fatal("eqnetcheck: set EQNET_WEIGHTS");
  }
  eqnet_check_positions(
      weights_path, eqnet_games_env_int("EQNET_POSITIONS", 2000),
      eqnet_games_env_int("EQNET_SLACK", 5), false, getenv("EQNET_SET"));
}

// CI: a net with seeded random weights, written to a temporary file, must
// rank moves in movegen exactly as the brute force does (see
// eqnet_check_positions).
void test_eqnet(void) {
  char *path = test_platform_temporary_path("eqnet_random_weights.txt");
  FILE *file = fopen(path, "w");
  if (file == NULL) {
    log_fatal("eqnet: cannot write %s", path);
  }
  const int hidden = 16;
  // Means and scales near the training inputs' (see eqnet_train.py).
  static const double means[EQNET_CONTEXT_INPUTS] = {
      26, 3.6, 6.5, -7, 45, 41, 20, 45, 3.5, 1.4, 0.1, 52, 0.42};
  static const double scales[EQNET_CONTEXT_INPUTS] = {
      17, 1.4, 11.5, 4.3, 21.6, 21.5, 67, 21.5, 1.5, 1.0, 0.31, 21, 0.06};
  XoshiroPRNG *prng = prng_create(20261124);
  fprintf(file, "sizes %d %d %d 1\n", EQNET_CONTEXT_INPUTS, hidden, hidden);
  fprintf(file, "mu");
  for (int idx = 0; idx < EQNET_CONTEXT_INPUTS; idx++) {
    fprintf(file, " %g", means[idx]);
  }
  fprintf(file, "\nsd");
  for (int idx = 0; idx < EQNET_CONTEXT_INPUTS; idx++) {
    fprintf(file, " %g", scales[idx]);
  }
  fprintf(file, "\n");
  const int rows[3] = {EQNET_CONTEXT_INPUTS * hidden, hidden * hidden, hidden};
  const int biases[3] = {hidden, hidden, 1};
  // Output weights large enough that the corrections change moves and reach
  // the slack.
  const double spreads[3] = {0.6, 0.4, 6.0};
  for (int layer = 0; layer < 3; layer++) {
    fprintf(file, "w");
    for (int idx = 0; idx < rows[layer]; idx++) {
      const double unit =
          (double)prng_get_random_number(prng, 2000001) / 1000000.0 - 1.0;
      fprintf(file, " %.6f", spreads[layer] * unit);
    }
    fprintf(file, "\nb");
    for (int idx = 0; idx < biases[layer]; idx++) {
      const double unit =
          (double)prng_get_random_number(prng, 2000001) / 1000000.0 - 1.0;
      fprintf(file, " %.6f", 0.5 * unit);
    }
    fprintf(file, "\n");
  }
  fclose(file);
  prng_destroy(prng);
  eqnet_check_positions(path, 150, 5, true, NULL);
  // Pool-shifted leave values, and every exchange recorded.
  eqnet_check_positions(path, 150, 5, true, "-poolshift 1.2");
  free(path);
}

// eqnettime: on the positions of static self-play, the time the static
// player's movegen takes with the net and without it, each REPS times.
//   EQNET_WEIGHTS, EQNET_POSITIONS (default 3000), EQNET_SLACK (default 3),
//   EQNET_REPS (default 5)
void test_eqnet_time(void) {
  const char *weights_path = getenv("EQNET_WEIGHTS");
  if (weights_path == NULL || weights_path[0] == '\0') {
    log_fatal("eqnettime: set EQNET_WEIGHTS");
  }
  const int positions = eqnet_games_env_int("EQNET_POSITIONS", 3000);
  const Equity slack = int_to_equity(eqnet_games_env_int("EQNET_SLACK", 3));
  const int reps = eqnet_games_env_int("EQNET_REPS", 5);
  ErrorStack *errors = error_stack_create();
  EqNet *eqnet = eqnet_create(weights_path, errors);
  if (!error_stack_is_empty(errors)) {
    error_stack_print_and_reset(errors);
    log_fatal("eqnettime: cannot load %s", weights_path);
  }
  // EQNET_TIME_SET appends settings, e.g. "-poolshift 1.2".
  const char *extra = getenv("EQNET_TIME_SET");
  char set_cmd[512];
  snprintf(set_cmd, sizeof(set_cmd),
           "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
           "-pat auto -threads 1 -numplays 1 -savesettings false "
           "-autosavegcg false %s",
           extra != NULL ? extra : "");
  Config *config = config_create_or_die(set_cmd);
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 "
              "-lex CSW24;");
  Game *game = config_get_game(config);
  MoveList *best = move_list_create(1);
  MoveList *play = move_list_create(1);
  // EQNET_ADVANCE_NET=1: player 0 plays the net's moves, as in net-vs-prod
  // autoplay, so the timed positions are those games' positions.
  // EQNET_TIME_ALL=1: time every turn, not only those with the net active.
  const bool advance_net = eqnet_games_env_int("EQNET_ADVANCE_NET", 0) != 0;
  const bool time_all = eqnet_games_env_int("EQNET_TIME_ALL", 0) != 0;
  // EQNET_SINGLE=1: one timed call per position, with or without the net at
  // random, so neither arm runs on caches the other warmed.
  const bool single = eqnet_games_env_int("EQNET_SINGLE", 0) != 0;
  int single_calls[2] = {0, 0};
  uint64_t single_state = UINT64_C(0x9E3779B97F4A7C15);
  double seconds[2] = {0, 0};
  int timed = 0;
  for (uint64_t game_idx = 0; timed < positions; game_idx++) {
    game_reset(game);
    game_seed(game, UINT64_C(777) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    while (!game_over(game) && timed < positions) {
      const int on_turn = game_get_player_on_turn_index(game);
      Player *player = game_get_player(game, on_turn);
      if (time_all || (bag_get_letters(game_get_bag(game)) > RACK_SIZE &&
                       board_get_tiles_played(game_get_board(game)) > 0)) {
        if (single) {
          single_state ^= single_state << 13;
          single_state ^= single_state >> 7;
          single_state ^= single_state << 17;
          const int with_net = (int)((single_state >> 32) & 1);
          player_set_eqnet(player, with_net ? eqnet : NULL, slack, 100);
          Timer timer;
          ctimer_start(&timer);
          (void)get_top_move_for_player_on_turn(game, play, false);
          seconds[with_net] += ctimer_elapsed_seconds(&timer);
          single_calls[with_net]++;
        }
        for (int rep = 0; rep < (single ? 0 : reps); rep++) {
          for (int with_net = 0; with_net < 2; with_net++) {
            player_set_eqnet(player, with_net ? eqnet : NULL, slack, 100);
            Timer timer;
            ctimer_start(&timer);
            (void)get_top_move_for_player_on_turn(game, play, false);
            seconds[with_net] += ctimer_elapsed_seconds(&timer);
          }
        }
        player_set_eqnet(player, NULL, 0, 0);
        timed++;
      }
      const Move *move = NULL;
      if (advance_net && on_turn == 0) {
        player_set_eqnet(player, eqnet, slack, 100);
        move = get_top_move_for_player_on_turn(game, best, false);
        player_set_eqnet(player, NULL, 0, 0);
      } else {
        move = get_top_equity_move(game, best);
      }
      play_move(move, game, NULL);
    }
  }
  if (single) {
    const double without_us = 1e6 * seconds[0] / single_calls[0];
    const double with_us = 1e6 * seconds[1] / single_calls[1];
    printf("EQNETTIME single positions %d (without %d, with %d) us/position "
           "without %.3f with %.3f ratio %.4f\n",
           timed, single_calls[0], single_calls[1], without_us, with_us,
           with_us / without_us);
  } else {
    printf("EQNETTIME positions %d reps %d without %.3f s with %.3f s ratio "
           "%.4f us/position without %.3f with %.3f\n",
           timed, reps, seconds[0], seconds[1], seconds[1] / seconds[0],
           1e6 * seconds[0] / (timed * reps),
           1e6 * seconds[1] / (timed * reps));
  }
  move_list_destroy(play);
  move_list_destroy(best);
  config_destroy(config);
  eqnet_destroy(eqnet);
  error_stack_destroy(errors);
}

// taucheck: with the settings in EQNET_TIME_SET (e.g. a turnover table for
// both players), the best-move generation must return a move with the same
// equity as the best of a record-all generation, on EQNET_POSITIONS
// (default 3000) positions of static self-play, every bag included.
void test_tau_check(void) {
  const int positions = eqnet_games_env_int("EQNET_POSITIONS", 3000);
  const char *extra = getenv("EQNET_TIME_SET");
  char set_cmd[512];
  snprintf(set_cmd, sizeof(set_cmd),
           "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
           "-pat auto -threads 1 -numplays 1 -savesettings false "
           "-autosavegcg false %s",
           extra != NULL ? extra : "");
  Config *config = config_create_or_die(set_cmd);
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 "
              "-lex CSW24;");
  Game *game = config_get_game(config);
  MoveList *best = move_list_create(1);
  MoveList *all = move_list_create(20000);
  int checked = 0;
  int differing = 0;
  int with_adjustment = 0;
  for (uint64_t game_idx = 0; checked < positions; game_idx++) {
    game_reset(game);
    game_seed(game, UINT64_C(4242) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    while (!game_over(game) && checked < positions) {
      const Move *all_best = get_top_move_for_player_on_turn(game, all, true);
      const Equity all_equity = move_get_equity(all_best);
      const Move *best_move = get_top_equity_move(game, best);
      if (move_get_equity(best_move) != all_equity) {
        differing++;
      }
      if (bag_get_letters(game_get_bag(game)) > 20) {
        with_adjustment++;
      }
      checked++;
      play_move(best_move, game, NULL);
    }
  }
  printf("TAUCHECK positions %d (bag > 20: %d) differing %d\n", checked,
         with_adjustment, differing);
  move_list_destroy(all);
  move_list_destroy(best);
  config_destroy(config);
}

// rerankdump: positions where a rerank net (EQNET_WEIGHTS, top 3 within 3
// points) overrules static because static's best play opens bingo windows
// and the net's choice does not, written as JSON lines for a demonstration:
// the board, cross sets and unseen tiles before the move and after each
// candidate, with the net's inputs and corrections.
static void rerank_dump_board(const Game *game) {
  const Board *board = game_get_board(game);
  printf("\"letters\":\"");
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      const MachineLetter ml = board_get_letter(board, row, col);
      if (ml == ALPHABET_EMPTY_SQUARE_MARKER) {
        printf(".");
      } else {
        const char letter = (char)('A' + get_unblanked_machine_letter(ml) - 1);
        printf("%c", get_is_blanked(ml) ? (char)(letter + 32) : letter);
      }
    }
  }
  printf("\",\"cs\":[");
  for (int dir = 0; dir < 2; dir++) {
    printf("%s[", dir == 0 ? "" : ",");
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        printf("%s%u", row + col == 0 ? "" : ",",
               (unsigned)(board_get_cross_set(board, row, col, dir, 0) &
                          0x7FFFFFFU));
      }
    }
    printf("]");
  }
  printf("]");
}

void test_rerank_dump(void) {
  const char *weights_path = getenv("EQNET_WEIGHTS");
  const int wanted = eqnet_games_env_int("EQNET_POSITIONS", 10);
  const char *extra = getenv("EQNET_SET");
  ErrorStack *errors = error_stack_create();
  EqNet *eqnet = eqnet_create(weights_path, errors);
  if (!error_stack_is_empty(errors)) {
    error_stack_print_and_reset(errors);
    log_fatal("rerankdump: cannot load the weights");
  }
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat auto -threads 1 -numplays 1 -savesettings false "
      "-autosavegcg false %s",
      extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 "
              "-lex CSW24;");
  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  MoveList *best = move_list_create(1);
  MoveList *candidates = move_list_create(3);
  MoveUndo *undo = malloc_or_die(sizeof(MoveUndo));
  const Equity window = int_to_equity(3);
  // EQNET_DUMP_OPENING=1: opening moves only (the empty board), where the
  // net's choice differs from static's and goes back to static's when every
  // candidate is given static's choice's window inputs.
  const bool opening = eqnet_games_env_int("EQNET_DUMP_OPENING", 0) != 0;
  // The bag sizes dumped otherwise; each dumped position's CGP, with the
  // mover first, goes to stderr.
  const int dump_min_bag = eqnet_games_env_int("EQNET_DUMP_MIN_BAG", 20);
  const int dump_max_bag = eqnet_games_env_int("EQNET_DUMP_MAX_BAG", 60);
  long examined = 0;
  long overruled = 0;
  long attributed = 0;
  long opens_less = 0;
  int found = 0;
  for (uint64_t game_idx = 0; found < wanted; game_idx++) {
    game_reset(game);
    game_seed(game, UINT64_C(31337) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    while (!game_over(game) && found < wanted) {
      const int mover = game_get_player_on_turn_index(game);
      Player *player = game_get_player(game, mover);
      const int bag_tiles = bag_get_letters(game_get_bag(game));
      if (opening ? board_get_tiles_played(game_get_board(game)) == 0
                  : (bag_tiles >= dump_min_bag && bag_tiles <= dump_max_bag &&
                     board_get_tiles_played(game_get_board(game)) > 0)) {
        player_set_eqnet(player, eqnet, window, 100);
        const MoveGenArgs args = {
            .game = game,
            .move_list = best,
            .move_record_type = MOVE_RECORD_BEST,
            .move_sort_type = MOVE_SORT_EQUITY,
            .override_kwg = NULL,
            .eq_margin_movegen = 0,
            .target_equity = EQUITY_MAX_VALUE,
            .use_eqnet = true,
            .rerank_move_list = candidates,
            .rerank_tighten = true,
        };
        generate_moves(&args);
        player_set_eqnet(player, NULL, 0, 0);
        const Move *static_best = move_list_get_move(best, 0);
        const Equity cutoff = move_get_equity(static_best) - window;
        int count = move_list_get_count(candidates);
        int static_idx = -1;
        for (int move_idx = 0; move_idx < count;) {
          Move *move = move_list_get_move(candidates, move_idx);
          if (move_get_equity(move) < cutoff) {
            count--;
            move_copy(move, move_list_get_move(candidates, count));
            continue;
          }
          if (compare_moves(move, static_best, true) == -1) {
            static_idx = move_idx;
          }
          move_idx++;
        }
        if (count == 3 && static_idx >= 0) {
          EqRerankPosition position;
          eqnet_rerank_position_load_set(
        &position, game, EQNET_WINDOW_HOOK_INPUTS,
        eqnet_games_env_int("EQNET_WINDOW_SET",
                            EQNET_RERANK_DEFAULT_WINDOW_SET));
          float inputs[3][EQNET_WINDOW_HOOK_INPUTS];
          double corrections[3];
          int pick = 0;
          double pick_value = 0;
          bool placements = true;
          for (int idx = 0; idx < 3; idx++) {
            const Move *move = move_list_get_move(candidates, idx);
            placements = placements &&
                         move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE;
            eqnet_rerank_move_inputs(&position, game, move, undo, inputs[idx]);
            corrections[idx] = (double)eqnet_rerank_eval(eqnet, inputs[idx]);
            const double value =
                (double)move_get_equity(move) / 1000.0 + corrections[idx];
            if (idx == 0 || value > pick_value) {
              pick_value = value;
              pick = idx;
            }
          }
          const double opened_static =
              (double)inputs[static_idx][14] + (double)inputs[static_idx][16];
          const double opened_pick =
              (double)inputs[pick][14] + (double)inputs[pick][16];
          bool wanted_position = placements && pick != static_idx &&
                                 opened_static >= 0.4 && opened_pick <= 0.05;
          if (opening) {
            examined++;
            overruled += pick != static_idx;
            // The pick when every candidate has static's choice's window
            // inputs.
            int pick_without = 0;
            double value_without = 0;
            for (int idx = 0; idx < 3; idx++) {
              float swapped[EQNET_WINDOW_HOOK_INPUTS];
              memcpy(swapped, inputs[idx], sizeof(swapped));
              memcpy(swapped + EQNET_CONTEXT_INPUTS,
                     inputs[static_idx] + EQNET_CONTEXT_INPUTS,
                     sizeof(float) * EQNET_WINDOW_FEATURES);
              const double value =
                  (double)move_get_equity(move_list_get_move(candidates, idx)) /
                      1000.0 +
                  (double)eqnet_rerank_eval(eqnet, swapped);
              if (idx == 0 || value > value_without) {
                value_without = value;
                pick_without = idx;
              }
            }
            wanted_position = placements && pick != static_idx &&
                              pick_without == static_idx;
            if (wanted_position) {
              attributed++;
              opens_less += opened_pick < opened_static;
            }
          }
          if (wanted_position) {
            found++;
            char *position_cgp = game_get_cgp(game, true);
            (void)fprintf(stderr, "RERANKCGP %s\n", position_cgp);
            free(position_cgp);
            const Rack *opp_rack =
                player_get_rack(game_get_player(game, 1 - mover));
            StringBuilder *sb = string_builder_create();
            string_builder_add_rack(sb, player_get_rack(player), ld, false);
            printf("{\"game\":%llu,\"bag\":%d,\"rack\":\"%s\","
                   "\"margin\":%.0f,\"static\":%d,\"pick\":%d,\"unseen\":[",
                   (unsigned long long)game_idx, bag_tiles,
                   string_builder_peek(sb), position.margin, static_idx, pick);
            string_builder_destroy(sb);
            for (int ml = 0; ml < ld_get_size(ld); ml++) {
              printf("%s%d", ml == 0 ? "" : ",",
                     bag_get_letter(game_get_bag(game), (MachineLetter)ml) +
                         rack_get_letter(opp_rack, (MachineLetter)ml));
            }
            printf("],\"bonus\":\"");
            for (int row = 0; row < BOARD_DIM; row++) {
              for (int col = 0; col < BOARD_DIM; col++) {
                printf("%c", bonus_square_to_char(board_get_bonus_square(
                                 game_get_board(game), row, col)));
              }
            }
            printf("\",\"before6\":[");
            for (int idx = 0; idx < 6; idx++) {
              printf("%s%.10g", idx == 0 ? "" : ",", position.before[idx]);
            }
            printf("],\"before\":{");
            rerank_dump_board(game);
            printf("},\"moves\":[");
            for (int idx = 0; idx < 3; idx++) {
              const Move *move = move_list_get_move(candidates, idx);
              StringBuilder *move_sb = string_builder_create();
              string_builder_add_move(move_sb, game_get_board(game), move, ld,
                                      false);
              printf("%s{\"move\":\"%s\",\"score\":%d,\"equity\":%.3f,"
                     "\"correction\":%.3f,\"inputs\":[",
                     idx == 0 ? "" : ",", string_builder_peek(move_sb),
                     equity_to_int(move_get_score(move)),
                     (double)move_get_equity(move) / 1000.0, corrections[idx]);
              string_builder_destroy(move_sb);
              for (int in = 0; in < EQNET_WINDOW_HOOK_INPUTS; in++) {
                printf("%s%.6g", in == 0 ? "" : ",", (double)inputs[idx][in]);
              }
              printf("],");
              play_move_tiles_and_cross_sets(move, game, undo);
              rerank_dump_board(game);
              unplay_move_tiles_and_cross_sets(game, undo);
              printf("}");
            }
            printf("]}\n");
          }
        }
      }
      if (opening) {
        break;
      }
      play_move(get_top_equity_move(game, best), game, NULL);
    }
  }
  if (opening) {
    (void)fprintf(stderr,
                  "RERANKDUMP openings with three placements within 3 "
                  "points: %ld; net overrules static in %ld; the overrule "
                  "goes away with equal window inputs in %ld; of those the "
                  "net's move has less window playability in %ld\n",
                  examined, overruled, attributed, opens_less);
  }
  free(undo);
  move_list_destroy(candidates);
  move_list_destroy(best);
  config_destroy(config);
  eqnet_destroy(eqnet);
  error_stack_destroy(errors);
}

// rerankrack: every opening move of the racks in EQNET_RACKS (separated by
// commas) with a rerank net's correction (EQNET_WEIGHTS), as tab-separated
// lines: rack, move, score, static equity, correction, then the six window
// totals after the move.
enum { RERANK_RACK_MAX_MOVES = 2000000, RERANK_RACK_MAX_LENGTH = 16 };

void test_rerank_rack(void) {
  const char *weights_path = getenv("EQNET_WEIGHTS");
  const char *racks = getenv("EQNET_RACKS");
  const char *extra = getenv("EQNET_SET");
  if (racks == NULL) {
    log_fatal("rerankrack: set EQNET_RACKS");
  }
  ErrorStack *errors = error_stack_create();
  EqNet *eqnet = eqnet_create(weights_path, errors);
  if (!error_stack_is_empty(errors)) {
    error_stack_print_and_reset(errors);
    log_fatal("rerankrack: cannot load the weights");
  }
  if (eqnet_get_num_inputs(eqnet) != EQNET_WINDOW_HOOK_INPUTS) {
    log_fatal("rerankrack: the net must have the first window set's inputs");
  }
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat auto -threads 1 -numplays 1 -savesettings false "
      "-autosavegcg false %s",
      extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  MoveList *moves = move_list_create(RERANK_RACK_MAX_MOVES);
  MoveUndo *undo = malloc_or_die(sizeof(MoveUndo));
  const char *cursor = racks;
  while (*cursor != '\0') {
    char rack[RERANK_RACK_MAX_LENGTH];
    int length = 0;
    while (*cursor != '\0' && *cursor != ',') {
      if (length < RERANK_RACK_MAX_LENGTH - 1) {
        rack[length++] = *cursor;
      }
      cursor++;
    }
    rack[length] = '\0';
    if (*cursor == ',') {
      cursor++;
    }
    // EQNET_SCORES: the mover's and the opponent's scores, as "120/0".
    const char *scores = getenv("EQNET_SCORES");
    char *cgp = get_formatted_string(
        "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 %s/ %s 0 "
        "-lex CSW24;",
        rack, scores != NULL ? scores : "0/0");
    load_and_exec_config_or_die(config, cgp);
    free(cgp);
    Game *game = config_get_game(config);
    const LetterDistribution *ld = game_get_ld(game);
    const MoveGenArgs args = {
        .game = game,
        .move_list = moves,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_EQUITY,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&args);
    EqRerankPosition position;
    eqnet_rerank_position_load_set(&position, game,
                                   eqnet_get_num_inputs(eqnet),
                                   eqnet_rerank_window_set(eqnet));
    const int count = move_list_get_count(moves);
    for (int move_idx = 0; move_idx < count; move_idx++) {
      const Move *move = move_list_get_move(moves, move_idx);
      float inputs[EQNET_WINDOW_HOOK_INPUTS];
      eqnet_rerank_move_inputs(&position, game, move, undo, inputs);
      StringBuilder *move_sb = string_builder_create();
      string_builder_add_move(move_sb, game_get_board(game), move, ld, false);
      printf("%s\t%s\t%d\t%.3f\t%.4f", rack, string_builder_peek(move_sb),
             equity_to_int(move_get_score(move)),
             (double)move_get_equity(move) / 1000.0,
             (double)eqnet_rerank_eval(eqnet, inputs));
      string_builder_destroy(move_sb);
      for (int idx = 0; idx < EQNET_BINGO_FEATURES; idx++) {
        printf("\t%.5g", (double)inputs[EQNET_CONTEXT_INPUTS +
                                        EQNET_BINGO_FEATURES + idx]);
      }
      printf("\n");
    }
    (void)fprintf(stderr, "RERANKRACK %s moves %d\n", rack, count);
  }
  free(undo);
  move_list_destroy(moves);
  config_destroy(config);
  eqnet_destroy(eqnet);
  error_stack_destroy(errors);
}

// rerankscore: one position at several score margins. EQNET_CGP is the
// board and racks of a CGP with the mover first ("<board> <rack>/<rack>");
// the scores are set to each margin of EQNET_MARGINS (separated by commas)
// around a total of EQNET_TOTAL. Static's top 15 moves are scored by a
// one-head net (EQNET_WEIGHTS) and a two-head net (EQNET_WEIGHTS2), as
// tab-separated lines: margin, move, score, static equity, the one-head
// correction, the two-head spread correction and win output, and the move's
// change in summed window playability and in window count.
enum { RERANK_SCORE_MOVES = 15 };

void test_rerank_score(void) {
  const char *position_cgp = getenv("EQNET_CGP");
  const char *margins = getenv("EQNET_MARGINS");
  const char *extra = getenv("EQNET_SET");
  const int total = eqnet_games_env_int("EQNET_TOTAL", 600);
  if (position_cgp == NULL || margins == NULL ||
      getenv("EQNET_WEIGHTS") == NULL || getenv("EQNET_WEIGHTS2") == NULL) {
    log_fatal("rerankscore: set EQNET_CGP, EQNET_MARGINS, EQNET_WEIGHTS and "
              "EQNET_WEIGHTS2");
  }
  EqnetNet one_head;
  EqnetNet two_head;
  eqnet_net_load(&one_head, getenv("EQNET_WEIGHTS"));
  eqnet_net_load(&two_head, getenv("EQNET_WEIGHTS2"));
  // The engine's reading of the two-head net, checked against this one.
  ErrorStack *engine_errors = error_stack_create();
  EqNet *engine_two_head = eqnet_create(getenv("EQNET_WEIGHTS2"), engine_errors);
  if (!error_stack_is_empty(engine_errors)) {
    error_stack_print_and_reset(engine_errors);
    log_fatal("rerankscore: the engine cannot load the two-head net");
  }
  double engine_diff = 0;
  long engine_checked = 0;
  if (one_head.sizes[0] != EQNET_WINDOW_HOOK_INPUTS ||
      two_head.sizes[0] != EQNET_WINDOW_HOOK_INPUTS) {
    log_fatal("rerankscore: both nets must have the first window set's inputs");
  }
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat auto -threads 1 -numplays 1 -savesettings false "
      "-autosavegcg false %s",
      extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  MoveList *moves = move_list_create(RERANK_RACK_MAX_MOVES);
  MoveUndo *undo = malloc_or_die(sizeof(MoveUndo));
  const char *cursor = margins;
  while (*cursor != '\0') {
    char *end = NULL;
    const int margin = (int)strtol(cursor, &end, 10);
    cursor = *end == ',' ? end + 1 : end;
    char *cgp = get_formatted_string("cgp %s %d/%d 0 -lex CSW24;",
                                     position_cgp, (total + margin) / 2,
                                     (total - margin) / 2);
    load_and_exec_config_or_die(config, cgp);
    free(cgp);
    Game *game = config_get_game(config);
    const LetterDistribution *ld = game_get_ld(game);
    const MoveGenArgs args = {
        .game = game,
        .move_list = moves,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_EQUITY,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&args);
    move_list_sort_moves(moves);
    EqRerankPosition position;
    eqnet_rerank_position_load_set(
        &position, game, EQNET_WINDOW_HOOK_INPUTS,
        eqnet_games_env_int("EQNET_WINDOW_SET",
                            EQNET_RERANK_DEFAULT_WINDOW_SET));
    const int count = move_list_get_count(moves);
    for (int move_idx = 0; move_idx < count && move_idx < RERANK_SCORE_MOVES;
         move_idx++) {
      const Move *move = move_list_get_move(moves, move_idx);
      float inputs[EQNET_WINDOW_HOOK_INPUTS];
      eqnet_rerank_move_inputs(&position, game, move, undo, inputs);
      const double correction = eqnet_net_eval(&one_head, inputs);
      const double spread = eqnet_net_eval(&two_head, inputs);
      const double win = eqnet_net_win_output;
      float engine_win;
      const double engine_spread =
          (double)eqnet_rerank_eval_heads(engine_two_head, inputs, &engine_win);
      engine_diff = fmax(engine_diff, fabs(engine_spread - spread));
      engine_diff = fmax(engine_diff, fabs((double)engine_win - win));
      engine_checked++;
      StringBuilder *move_sb = string_builder_create();
      string_builder_add_move(move_sb, game_get_board(game), move, ld, false);
      printf("%d\t%s\t%d\t%.3f\t%.4f\t%.4f\t%.4f\t%.4f\t%.0f\n", margin,
             string_builder_peek(move_sb), equity_to_int(move_get_score(move)),
             (double)move_get_equity(move) / 1000.0, correction, spread, win,
             (double)inputs[EQNET_CONTEXT_INPUTS + 1] +
                 (double)inputs[EQNET_CONTEXT_INPUTS + 3],
             (double)inputs[EQNET_CONTEXT_INPUTS] +
                 (double)inputs[EQNET_CONTEXT_INPUTS + 2]);
      string_builder_destroy(move_sb);
    }
  }
  free(undo);
  move_list_destroy(moves);
  config_destroy(config);
  (void)fprintf(stderr,
                "RERANKSCORE engine two-head outputs: %ld moves checked, "
                "largest difference %.2e (outputs %d)\n",
                engine_checked, engine_diff,
                eqnet_get_num_outputs(engine_two_head));
  eqnet_destroy(engine_two_head);
  error_stack_destroy(engine_errors);
  eqnet_net_destroy(&one_head);
  eqnet_net_destroy(&two_head);
}

// scoredata: late-game positions for a score-aware net. The static player
// plays games against itself; at sampled turns with EQNET_MIN_BAG to
// EQNET_MAX_BAG tiles in the bag, each of static's top 15 moves is rolled
// out to the end of the game EQNET_SAMPLES times by static players, with the
// opponent's rack redrawn from the unseen tiles and the same seeds for every
// candidate. A candidate's final spreads give its mean spread change and,
// taking the rollouts as they are, its win probability at the real score
// margin and at each of a fixed list of others. Static equity, which reads
// the score, is recomputed at each margin. Lines written to EQNET_OUT:
//   M  the number of margins after the real one, then those margins
//   P  position, game, bag, real margin
//   C  position, candidate, score, tiles played, mean spread change; then
//      "I" and the net's 44 inputs at the real margin, "E" and static equity
//      at the real margin and each listed one, "W" and the win probability
//      at the same margins
enum {
  SCOREDATA_MOVES = 15,
  SCOREDATA_MARGINS = 13,
  SCOREDATA_MAX_SAMPLES = 1024,
  SCOREDATA_MAX_PLIES = 80,
  SCOREDATA_MAX_TURNS = 60,
};

static const int scoredata_margins[SCOREDATA_MARGINS] = {
    -140, -100, -70, -45, -25, -10, 0, 10, 25, 45, 70, 100, 140};

static bool scoredata_same_move(const Move *first, const Move *second) {
  if (move_get_type(first) != move_get_type(second) ||
      move_get_tiles_length(first) != move_get_tiles_length(second) ||
      move_get_tiles_played(first) != move_get_tiles_played(second)) {
    return false;
  }
  if (move_get_type(first) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
      (move_get_dir(first) != move_get_dir(second) ||
       move_get_row_start(first) != move_get_row_start(second) ||
       move_get_col_start(first) != move_get_col_start(second))) {
    return false;
  }
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(first); tile_idx++) {
    if (move_get_tile(first, tile_idx) != move_get_tile(second, tile_idx)) {
      return false;
    }
  }
  return true;
}

// Sets the scores of position to a margin for the player on turn, keeping
// their total.
static void scoredata_set_margin(const Game *game, int mover, int total,
                                 int margin) {
  player_set_score(game_get_player(game, mover),
                   int_to_equity((total + margin) / 2));
  player_set_score(game_get_player(game, 1 - mover),
                   int_to_equity((total + margin) / 2 - margin));
}

void test_score_data(void) {
  const char *out_path = getenv("EQNET_OUT");
  if (out_path == NULL || out_path[0] == '\0') {
    log_fatal("scoredata: set EQNET_OUT");
  }
  const int positions = eqnet_games_env_int("EQNET_POSITIONS", 100);
  const int samples = eqnet_games_env_int("EQNET_SAMPLES", 256);
  const int min_bag = eqnet_games_env_int("EQNET_MIN_BAG", 8);
  const int max_bag = eqnet_games_env_int("EQNET_MAX_BAG", 40);
  const int stride = eqnet_games_env_int("EQNET_STRIDE", 2);
  const uint64_t seed = (uint64_t)eqnet_games_env_int("EQNET_SEED", 1);
  const char *extra = getenv("EQNET_SET");
  if (samples > SCOREDATA_MAX_SAMPLES) {
    log_fatal("scoredata: at most %d samples", SCOREDATA_MAX_SAMPLES);
  }
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat auto -threads 1 -numplays 1 -savesettings false "
      "-autosavegcg false %s",
      extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 "
              "-lex CSW24;");
  FILE *out = fopen(out_path, "w");
  if (out == NULL) {
    log_fatal("scoredata: cannot open %s", out_path);
  }
  (void)fprintf(out, "M %d", SCOREDATA_MARGINS);
  for (int idx = 0; idx < SCOREDATA_MARGINS; idx++) {
    (void)fprintf(out, " %d", scoredata_margins[idx]);
  }
  (void)fprintf(out, "\n");
  Game *game = config_get_game(config);
  Game *work = game_duplicate(game);
  MoveList *best = move_list_create(1);
  MoveList *candidates = move_list_create(SCOREDATA_MOVES);
  MoveList *all = move_list_create(RERANK_RACK_MAX_MOVES);
  MoveUndo *undo = malloc_or_die(sizeof(MoveUndo));
  int *finals = malloc_or_die(sizeof(int) * (size_t)samples);
  int position_idx = 0;
  long rollouts = 0;
  long rollout_plies = 0;
  for (uint64_t game_idx = 0; position_idx < positions; game_idx++) {
    game_reset(game);
    game_seed(game, seed * UINT64_C(1000003) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    for (int turn = 0; !game_over(game) && turn < SCOREDATA_MAX_TURNS &&
                       position_idx < positions;
         turn++) {
      const int bag_tiles = bag_get_letters(game_get_bag(game));
      const int mover = game_get_player_on_turn_index(game);
      if (bag_tiles >= min_bag && bag_tiles <= max_bag &&
          board_get_tiles_played(game_get_board(game)) > 0 &&
          (turn + (int)game_idx) % stride == 0) {
        const int mover_score =
            equity_to_int(player_get_score(game_get_player(game, mover)));
        const int opp_score =
            equity_to_int(player_get_score(game_get_player(game, 1 - mover)));
        const int total = mover_score + opp_score;
        const int real_margin = mover_score - opp_score;
        const MoveGenArgs args = {
            .game = game,
            .move_list = candidates,
            .move_record_type = MOVE_RECORD_ALL,
            .move_sort_type = MOVE_SORT_EQUITY,
            .override_kwg = NULL,
            .eq_margin_movegen = 0,
            .target_equity = EQUITY_MAX_VALUE,
        };
        generate_moves(&args);
        move_list_sort_moves(candidates);
        const int count = move_list_get_count(candidates);
        if (count >= 2) {
          // Static equity of each candidate at the other margins.
          double equities[SCOREDATA_MOVES][SCOREDATA_MARGINS + 1];
          for (int move_idx = 0; move_idx < count; move_idx++) {
            equities[move_idx][0] =
                (double)move_get_equity(
                    move_list_get_move(candidates, move_idx)) /
                1000.0;
          }
          bool found_all = true;
          for (int margin_idx = 0; margin_idx < SCOREDATA_MARGINS;
               margin_idx++) {
            scoredata_set_margin(game, mover, total,
                                 scoredata_margins[margin_idx]);
            const MoveGenArgs all_args = {
                .game = game,
                .move_list = all,
                .move_record_type = MOVE_RECORD_ALL,
                .move_sort_type = MOVE_SORT_EQUITY,
                .override_kwg = NULL,
                .eq_margin_movegen = 0,
                .target_equity = EQUITY_MAX_VALUE,
            };
            generate_moves(&all_args);
            const int all_count = move_list_get_count(all);
            for (int move_idx = 0; move_idx < count; move_idx++) {
              const Move *move = move_list_get_move(candidates, move_idx);
              bool found = false;
              for (int all_idx = 0; all_idx < all_count && !found; all_idx++) {
                const Move *other = move_list_get_move(all, all_idx);
                if (scoredata_same_move(move, other)) {
                  equities[move_idx][margin_idx + 1] =
                      (double)move_get_equity(other) / 1000.0;
                  found = true;
                }
              }
              found_all = found_all && found;
            }
          }
          player_set_score(game_get_player(game, mover),
                           int_to_equity(mover_score));
          player_set_score(game_get_player(game, 1 - mover),
                           int_to_equity(opp_score));
          if (!found_all) {
            log_fatal("scoredata: a candidate is missing at another margin");
          }
          EqRerankPosition position;
          eqnet_rerank_position_load_set(
        &position, game, EQNET_WINDOW_HOOK_INPUTS,
        eqnet_games_env_int("EQNET_WINDOW_SET",
                            EQNET_RERANK_DEFAULT_WINDOW_SET));
          (void)fprintf(out, "P %d %llu %d %d\n", position_idx,
                        (unsigned long long)game_idx, bag_tiles, real_margin);
          for (int move_idx = 0; move_idx < count; move_idx++) {
            const Move *move = move_list_get_move(candidates, move_idx);
            float inputs[EQNET_WINDOW_HOOK_INPUTS];
            eqnet_rerank_move_inputs(&position, game, move, undo, inputs);
            double sum = 0;
            for (int sample = 0; sample < samples; sample++) {
              game_copy(work, game);
              game_seed(work,
                        (seed * UINT64_C(7919) + (uint64_t)position_idx) *
                                UINT64_C(1000003) +
                            (uint64_t)sample);
              // The mover does not know the opponent's rack.
              return_rack_to_bag(work, 1 - mover);
              draw_to_full_rack(work, 1 - mover);
              play_move(move, work, NULL);
              int plies = 0;
              while (!game_over(work) && plies < SCOREDATA_MAX_PLIES) {
                play_move(get_top_equity_move(work, best), work, NULL);
                plies++;
              }
              rollouts++;
              rollout_plies += plies;
              finals[sample] =
                  equity_to_int(player_get_score(game_get_player(work, mover))) -
                  equity_to_int(
                      player_get_score(game_get_player(work, 1 - mover))) -
                  real_margin;
              sum += finals[sample];
            }
            (void)fprintf(out, "C %d %d %d %d %.3f I", position_idx, move_idx,
                          equity_to_int(move_get_score(move)),
                          move_get_tiles_played(move), sum / samples);
            for (int in = 0; in < EQNET_WINDOW_HOOK_INPUTS; in++) {
              (void)fprintf(out, " %.6g", (double)inputs[in]);
            }
            (void)fprintf(out, " E");
            for (int idx = 0; idx <= SCOREDATA_MARGINS; idx++) {
              (void)fprintf(out, " %.3f", equities[move_idx][idx]);
            }
            (void)fprintf(out, " W");
            for (int idx = 0; idx <= SCOREDATA_MARGINS; idx++) {
              const int margin =
                  idx == 0 ? real_margin : scoredata_margins[idx - 1];
              int wins2 = 0;
              for (int sample = 0; sample < samples; sample++) {
                const int final = margin + finals[sample];
                wins2 += final > 0 ? 2 : (final == 0 ? 1 : 0);
              }
              (void)fprintf(out, " %.4f", (double)wins2 / (2.0 * samples));
            }
            (void)fprintf(out, "\n");
          }
          position_idx++;
          if (position_idx % 100 == 0) {
            (void)fflush(out);
          }
        }
      }
      play_move(get_top_equity_move(game, best), game, NULL);
    }
  }
  (void)fclose(out);
  (void)fprintf(stderr,
                "SCOREDATA positions %d rollouts %ld plies per rollout %.1f\n",
                position_idx, rollouts,
                rollouts > 0 ? (double)rollout_plies / (double)rollouts : 0.0);
  free(finals);
  free(undo);
  move_list_destroy(all);
  move_list_destroy(candidates);
  move_list_destroy(best);
  game_destroy(work);
  config_destroy(config);
}

// leavedump: each letter of the distribution with whether it is a vowel and
// the leave value of that one tile alone, for finding a lexicon's strongest
// tiles without naming them.
void test_leave_dump(void) {
  const char *extra = getenv("EQNET_SET");
  char *settings = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -numplays 1 -savesettings false -autosavegcg false %s",
      getenv("EQNET_LEX") != NULL ? getenv("EQNET_LEX") : "CSW24",
      extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  char *cgp = get_formatted_string(
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 -lex %s;",
      getenv("EQNET_LEX") != NULL ? getenv("EQNET_LEX") : "CSW24");
  load_and_exec_config_or_die(config, cgp);
  free(cgp);
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const KLV *klv = player_get_klv(game_get_player(game, 0));
  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_get_size(ld));
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    rack_reset(&rack);
    rack_add_letter(&rack, (MachineLetter)ml);
    printf("LEAVE %d %d %d %.3f\n", ml, ld_get_dist(ld, (MachineLetter)ml),
           ld_get_is_vowel(ld, (MachineLetter)ml) ? 1 : 0,
           (double)klv_get_leave_value(klv, &rack) / 1000.0);
  }
  config_destroy(config);
}

// bingolift: which tiles make bingos, found by play alone. The static
// player plays EQNET_PAIRS games against itself; for each letter, the share
// of turns on which a rack holding it played all its tiles, against the
// share for racks without it.
void test_bingo_lift(void) {
  const int games = eqnet_games_env_int("EQNET_PAIRS", 20000);
  const char *lexicon = getenv("EQNET_LEX") != NULL ? getenv("EQNET_LEX")
                                                    : "CSW24";
  const char *extra = getenv("EQNET_SET");
  char *settings = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -numplays 1 -savesettings false -autosavegcg false %s",
      lexicon, extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  char *cgp = get_formatted_string(
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 -lex %s;",
      lexicon);
  load_and_exec_config_or_die(config, cgp);
  free(cgp);
  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  MoveList *best = move_list_create(1);
  long held[MAX_ALPHABET_SIZE] = {0};
  long held_bingos[MAX_ALPHABET_SIZE] = {0};
  long turns = 0;
  long bingos = 0;
  for (int game_idx = 0; game_idx < games; game_idx++) {
    game_reset(game);
    game_seed(game, UINT64_C(424243) + (uint64_t)game_idx);
    game_set_starting_player_index(game, game_idx % 2);
    draw_starting_racks(game);
    while (!game_over(game)) {
      const Player *player =
          game_get_player(game, game_get_player_on_turn_index(game));
      const Rack *rack = player_get_rack(player);
      const bool full_rack = rack_get_total_letters(rack) == RACK_SIZE;
      const Move *move = get_top_equity_move(game, best);
      const bool bingo = move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
                         move_get_tiles_played(move) == RACK_SIZE;
      if (full_rack) {
        turns++;
        bingos += bingo;
        for (int ml = 0; ml < ld_get_size(ld); ml++) {
          if (rack_get_letter(rack, (MachineLetter)ml) > 0) {
            held[ml]++;
            held_bingos[ml] += bingo;
          }
        }
      }
      play_move(move, game, NULL);
    }
  }
  printf("BINGOLIFT %s turns %ld bingos %ld\n", lexicon, turns, bingos);
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    printf("BINGOLIFT %d %d %ld %ld\n", ml,
           ld_get_is_vowel(ld, (MachineLetter)ml) ? 1 : 0, held[ml],
           held_bingos[ml]);
  }
  move_list_destroy(best);
  config_destroy(config);
}

// bingoattrib: how much of a rerank net's correction comes from windows with
// several unlikely squares. On self-play positions with two or more
// candidates (top 3 within 3 points), each candidate's correction is computed
// as played, and again with the window inputs recomputed without the windows
// that have more than EQNET_MAX_TIGHT (default 1) squares admitting at most
// EQNET_TIGHT_SHARE percent (default 25) of the unseen tiles.
void test_bingo_attrib(void) {
  const char *weights_path = getenv("EQNET_WEIGHTS");
  const int wanted = eqnet_games_env_int("EQNET_POSITIONS", 3000);
  const double tight_share =
      eqnet_games_env_int("EQNET_TIGHT_SHARE", 25) / 100.0;
  const int max_tight = eqnet_games_env_int("EQNET_MAX_TIGHT", 1);
  const char *extra = getenv("EQNET_SET");
  ErrorStack *errors = error_stack_create();
  EqNet *eqnet = eqnet_create(weights_path, errors);
  if (!error_stack_is_empty(errors)) {
    error_stack_print_and_reset(errors);
    log_fatal("bingoattrib: cannot load the weights");
  }
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat auto -threads 1 -numplays 1 -savesettings false "
      "-autosavegcg false %s",
      extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 "
              "-lex CSW24;");
  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  MoveList *best = move_list_create(1);
  MoveList *candidates = move_list_create(3);
  MoveUndo *undo = malloc_or_die(sizeof(MoveUndo));
  const Equity window = int_to_equity(3);
  Rack unseen;
  rack_set_dist_size_and_reset(&unseen, ld_get_size(ld));
  int positions = 0;
  int flips = 0;
  long pairs = 0;
  long scored = 0;
  double sum_sq_change = 0;
  double sum_sq_full = 0;
  double sum_sq_spread_full = 0;
  double sum_sq_spread_change = 0;
  double tally[9] = {0};
  const bool skip_infeasible =
      eqnet_games_env_int("EQNET_SKIP_INFEASIBLE", 0) != 0;
  for (uint64_t game_idx = 0; positions < wanted; game_idx++) {
    game_reset(game);
    game_seed(game, UINT64_C(90001) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    while (!game_over(game) && positions < wanted) {
      const int mover = game_get_player_on_turn_index(game);
      Player *player = game_get_player(game, mover);
      const int bag_tiles = bag_get_letters(game_get_bag(game));
      if (bag_tiles > RACK_SIZE &&
          board_get_tiles_played(game_get_board(game)) > 0) {
        player_set_eqnet(player, eqnet, window, 100);
        const MoveGenArgs args = {
            .game = game,
            .move_list = best,
            .move_record_type = MOVE_RECORD_BEST,
            .move_sort_type = MOVE_SORT_EQUITY,
            .override_kwg = NULL,
            .eq_margin_movegen = 0,
            .target_equity = EQUITY_MAX_VALUE,
            .use_eqnet = true,
            .rerank_move_list = candidates,
            .rerank_tighten = true,
        };
        generate_moves(&args);
        player_set_eqnet(player, NULL, 0, 0);
        const Equity cutoff =
            move_get_equity(move_list_get_move(best, 0)) - window;
        int count = move_list_get_count(candidates);
        for (int move_idx = 0; move_idx < count;) {
          Move *move = move_list_get_move(candidates, move_idx);
          if (move_get_equity(move) < cutoff) {
            count--;
            move_copy(move, move_list_get_move(candidates, count));
            continue;
          }
          move_idx++;
        }
        if (count >= 2) {
          positions++;
          rack_reset(&unseen);
          const Rack *opp_rack =
              player_get_rack(game_get_player(game, 1 - mover));
          for (int ml = 0; ml < ld_get_size(ld); ml++) {
            const int held =
                bag_get_letter(game_get_bag(game), (MachineLetter)ml) +
                rack_get_letter(opp_rack, (MachineLetter)ml);
            for (int idx = 0; idx < held; idx++) {
              rack_add_letter(&unseen, (MachineLetter)ml);
            }
          }
          const double power =
              rack_get_letter(&unseen, BLANK_MACHINE_LETTER) +
              rack_get_letter(&unseen, EQNET_S_MACHINE_LETTER);
          EqRerankPosition position;
          eqnet_rerank_position_load_set(
        &position, game, EQNET_WINDOW_HOOK_INPUTS,
        eqnet_games_env_int("EQNET_WINDOW_SET",
                            EQNET_RERANK_DEFAULT_WINDOW_SET));
          // The windows of the board before the move, tallied once.
          double *running = eqnet_bingo_get_tally();
          memset(running, 0, 9 * sizeof(double));
          double before_all[EQNET_BINGO_FEATURES];
          eqnet_bingo_set_filter(tight_share, BOARD_DIM);
          eqnet_bingo_set_skip_infeasible(false);
          eqnet_bingo_features(game_get_board(game), ld, &unseen, before_all);
          for (int idx = 0; idx < 9; idx++) {
            tally[idx] += running[idx];
          }
          eqnet_bingo_set_skip_infeasible(skip_infeasible);
          double before_cut[EQNET_BINGO_FEATURES];
          eqnet_bingo_set_filter(tight_share, max_tight);
          eqnet_bingo_features(game_get_board(game), ld, &unseen, before_cut);
          double full[3];
          double cut[3];
          double values_full[3];
          double values_cut[3];
          for (int idx = 0; idx < count; idx++) {
            const Move *move = move_list_get_move(candidates, idx);
            float inputs[EQNET_WINDOW_HOOK_INPUTS];
            eqnet_rerank_move_inputs(&position, game, move, undo, inputs);
            full[idx] = (double)eqnet_rerank_eval(eqnet, inputs);
            double after_cut[EQNET_BINGO_FEATURES];
            memcpy(after_cut, before_cut, sizeof(after_cut));
            if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
              play_move_tiles_and_cross_sets(move, game, undo);
              eqnet_bingo_features(game_get_board(game), ld, &unseen,
                                   after_cut);
              unplay_move_tiles_and_cross_sets(game, undo);
            }
            for (int feature = 0; feature < EQNET_BINGO_FEATURES; feature++) {
              inputs[EQNET_CONTEXT_INPUTS + feature] =
                  (float)(after_cut[feature] - before_cut[feature]);
              inputs[EQNET_CONTEXT_INPUTS + EQNET_BINGO_FEATURES + feature] =
                  (float)after_cut[feature];
            }
            inputs[EQNET_CONTEXT_INPUTS + 2 * EQNET_BINGO_FEATURES] =
                (float)((after_cut[1] - before_cut[1] + after_cut[3] -
                         before_cut[3]) *
                        power);
            cut[idx] = (double)eqnet_rerank_eval(eqnet, inputs);
            const double equity = (double)move_get_equity(move) / 1000.0;
            values_full[idx] = equity + full[idx];
            values_cut[idx] = equity + cut[idx];
          }
          int pick_full = 0;
          int pick_cut = 0;
          for (int idx = 1; idx < count; idx++) {
            if (values_full[idx] > values_full[pick_full]) {
              pick_full = idx;
            }
            if (values_cut[idx] > values_cut[pick_cut]) {
              pick_cut = idx;
            }
          }
          flips += pick_full != pick_cut;
          scored += count;
          for (int first = 0; first < count; first++) {
            sum_sq_full += full[first] * full[first];
            sum_sq_change +=
                (full[first] - cut[first]) * (full[first] - cut[first]);
            for (int second = first + 1; second < count; second++) {
              const double spread_full = full[first] - full[second];
              const double spread_cut = cut[first] - cut[second];
              sum_sq_spread_full += spread_full * spread_full;
              sum_sq_spread_change +=
                  (spread_full - spread_cut) * (spread_full - spread_cut);
              pairs++;
            }
          }
        }
      }
      play_move(get_top_equity_move(game, best), game, NULL);
    }
  }
  eqnet_bingo_set_filter(0.25, BOARD_DIM);
  eqnet_bingo_set_skip_infeasible(false);
  printf("BINGOATTRIB windows no seven distinct unseen tiles can fill: "
         "%.2f per position (%.2f%% of windows), %.4f%% of playability; "
         "%.3f per position ruled out only by tile counts\n",
         tally[6] / positions,
         100 * tally[6] / (tally[0] + tally[1] + tally[2]),
         100 * tally[7] / (tally[3] + tally[4] + tally[5]),
         tally[8] / positions);
  const double windows = tally[0] + tally[1] + tally[2];
  const double playability = tally[3] + tally[4] + tally[5];
  printf("BINGOATTRIB positions %d tight share %.2f; windows per position "
         "%.1f, by tight squares 0/1/2+: %.1f%% %.1f%% %.1f%%; playability "
         "per position %.2f, share by tight squares 0/1/2+: %.2f%% %.2f%% "
         "%.3f%%\n",
         positions, tight_share, windows / positions,
         100 * tally[0] / windows, 100 * tally[1] / windows,
         100 * tally[2] / windows, playability / positions,
         100 * tally[3] / playability, 100 * tally[4] / playability,
         100 * tally[5] / playability);
  printf("BINGOATTRIB without windows of more than %d tight squares: picks "
         "changed %d of %d (%.2f%%); rms correction %.3f, rms change in it "
         "%.3f; rms difference between two candidates' corrections %.3f, "
         "rms change in that %.3f\n",
         max_tight, flips, positions, 100.0 * flips / positions,
         sqrt(sum_sq_full / (double)scored),
         sqrt(sum_sq_change / (double)scored),
         sqrt(sum_sq_spread_full / (double)pairs),
         sqrt(sum_sq_spread_change / (double)pairs));
  free(undo);
  move_list_destroy(candidates);
  move_list_destroy(best);
  config_destroy(config);
  eqnet_destroy(eqnet);
  error_stack_destroy(errors);
}
