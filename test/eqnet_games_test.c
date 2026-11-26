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
#include "../src/impl/config.h"
#include "../src/impl/eqnet_rerank.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/str/move_string.h"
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
       net->sizes[0] != EQNET_LEAVE_NUM_INPUTS) ||
      net->sizes[net->num_layers] != 1) {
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
  return acts[0];
}

// The leave a move keeps from rack.
// Running sums of the inputs over re-ranked candidates, for checking them
// against the training means (EQNET_DEBUG).
static double eqnet_input_sums[EQNET_WINDOW_HOOK_INPUTS];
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
      board_get_tiles_played(board) == 0) {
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
  const bool hook_inputs = net->sizes[0] == EQNET_HOOK_INPUTS ||
                           net->sizes[0] == EQNET_WINDOW_HOOK_INPUTS;
  const bool window_inputs = net->sizes[0] == EQNET_WINDOW_INPUTS ||
                             net->sizes[0] == EQNET_WINDOW_HOOK_INPUTS;
  const int hook_offset =
      window_inputs ? EQNET_WINDOW_INPUTS : EQNET_CONTEXT_INPUTS;
  Rack unseen;
  if (hook_inputs || window_inputs) {
    rack_set_dist_size_and_reset(&unseen, ld_get_size(ld));
    for (int ml = 0; ml < ld_get_size(ld); ml++) {
      const int held = bag_get_letter(bag, (MachineLetter)ml) +
                       rack_get_letter(opp_rack, (MachineLetter)ml);
      for (int count_idx = 0; count_idx < held; count_idx++) {
        rack_add_letter(&unseen, (MachineLetter)ml);
      }
    }
  }
  double bingo_before[EQNET_BINGO_FEATURES] = {0};
  double power = 0;
  if (window_inputs) {
    eqnet_bingo_features(board, ld, &unseen, bingo_before);
    power = rack_get_letter(&unseen, BLANK_MACHINE_LETTER) +
            rack_get_letter(&unseen, EQNET_S_MACHINE_LETTER);
  }
  EqRerankPosition engine_position;
  if (eqnet_compare) {
    eqnet_rerank_position_load(&engine_position, game, hook_inputs);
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
    float inputs[EQNET_WINDOW_HOOK_INPUTS] = {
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
    if (window_inputs) {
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
      float engine_inputs[EQNET_WINDOW_HOOK_INPUTS];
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
    const double value = equity + scale * eqnet_net_eval(net, inputs);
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
