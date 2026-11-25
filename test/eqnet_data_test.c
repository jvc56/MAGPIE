// Research only (lab/eqnet): eqnetdata writes training rows for a small
// net over PAT's features. It plays static CSW24 self-play with PAT, and on
// sampled turns sims the top candidates by static equity. For each candidate
// it records the sim's mean equity and win%, the static equity and its parts,
// the leave, and the PAT feature row of the board after the move.
//
// Environment:
//   EQNET_OUT        output path (required)
//   EQNET_POSITIONS  positions to sim (default 100)
//   EQNET_SAMPLES    samples per candidate (default 128)
//   EQNET_NUMPLAYS   candidates per sim (default 15)
//   EQNET_SEED       game seed base (default 1)
//   EQNET_STRIDE     sim every STRIDE-th turn with more than 7 in the bag
//                   (default 2)
//   EQNET_SET        extra settings, e.g. "-plies 2 -threads 12"
#include "eqnet_data_test.h"
#include "../src/def/bai_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/pat_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/pat.h"
#include "../src/ent/pat_features.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/random_variable.h"
#include "../src/impl/simmer.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  EQNET_RACK_CHARS = 64,
  EQNET_MAX_TURNS = 60,
};

static int eqnet_env_int(const char *name, int fallback) {
  const char *text = getenv(name);
  return text != NULL && text[0] != '\0' ? (int)strtol(text, NULL, 10)
                                         : fallback;
}

// One base-36 digit per letter of the distribution: the rack's count of it.
static void eqnet_counts(const Game *game, const Rack *rack, char *dest) {
  const int ld_size = ld_get_size(game_get_ld(game));
  static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  for (int ml = 0; ml < ld_size && ml < EQNET_RACK_CHARS - 1; ml++) {
    dest[ml] = digits[rack_get_letter(rack, (MachineLetter)ml)];
  }
  dest[ld_size < EQNET_RACK_CHARS - 1 ? ld_size : EQNET_RACK_CHARS - 1] = '\0';
}

enum {
  EQNET_HOOK_FEATURES = 18,
};

// How many of rack's tiles cross_set admits (a blank fits any square that
// admits some letter), and their face score.
static void eqnet_fit(const LetterDistribution *ld, uint64_t cross_set,
                     const Rack *rack, double *count, double *score) {
  *count = 0;
  *score = 0;
  bool any = false;
  for (int ml = 1; ml < ld_get_size(ld); ml++) {
    if ((cross_set >> ml) & 1) {
      any = true;
      const int held = rack_get_letter(rack, (MachineLetter)ml);
      *count += held;
      *score += held * (double)ld_get_score(ld, (MachineLetter)ml) / 1000.0;
    }
  }
  if (any) {
    *count += rack_get_letter(rack, BLANK_MACHINE_LETTER);
  }
}

// Hook features of the squares whose cross set the move changed: every empty
// square after the move, in either direction, whose cross set differs from
// the one before it. Summed over those squares:
//   0 squares changed
//   1 unseen tiles admitted before the move
//   2 unseen tiles admitted after
//   3 face score of the unseen tiles admitted after
//   4 unseen tiles admitted after, times (letter multiplier - 1)
//   5 unseen tiles admitted after on word-multiplier squares
//   6 hooks opened for the unseen tiles (none admitted before, some after)
//   7 hooks closed for them (some before, none after)
//   8 leave tiles admitted after
//   9 leave tiles admitted after on premium squares
//  10 squares only the leave can fill (leave admitted, no unseen)
//  11 squares only the unseen tiles can fill
//  12 face score of the unseen tiles admitted after, times the word
//     multiplier, on premium squares
// and the scores of the hooking words (the cross word a tile there makes:
// the cross score plus the tile's score times the letter multiplier, all
// times the word multiplier; a blank scores 0):
//  13 the best an unseen tile makes, summed over the squares
//  14 the sum over the unseen tiles admitted (each tile counted)
//  15 the best an unseen tile makes on any one square
//  16 the best a leave tile makes on any one square
//  17 the sum over the leave tiles admitted
static void eqnet_hook_features(const Board *pre, const Board *post,
                               const LetterDistribution *ld,
                               const Rack *unseen, const Rack *leave,
                               double *hook) {
  memset(hook, 0, EQNET_HOOK_FEATURES * sizeof(double));
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (!board_is_empty(post, row, col)) {
        continue;
      }
      const BonusSquare bonus = board_get_bonus_square(post, row, col);
      const int letter_mult = bonus_square_get_letter_multiplier(bonus);
      const int word_mult = bonus_square_get_word_multiplier(bonus);
      const bool premium = letter_mult > 1 || word_mult > 1;
      for (int dir = 0; dir < 2; dir++) {
        const uint64_t before = board_get_cross_set(pre, row, col, dir, 0);
        const uint64_t after = board_get_cross_set(post, row, col, dir, 0);
        if (before == after) {
          continue;
        }
        double unseen_before;
        double unseen_after;
        double unseen_score;
        double leave_after;
        double leave_score;
        eqnet_fit(ld, before, unseen, &unseen_before, &unseen_score);
        eqnet_fit(ld, after, unseen, &unseen_after, &unseen_score);
        eqnet_fit(ld, after, leave, &leave_after, &leave_score);
        hook[0] += 1;
        hook[1] += unseen_before;
        hook[2] += unseen_after;
        hook[3] += unseen_score;
        hook[4] += unseen_after * (letter_mult - 1);
        hook[5] += word_mult > 1 ? unseen_after : 0;
        hook[6] += unseen_before == 0 && unseen_after > 0;
        hook[7] += unseen_before > 0 && unseen_after == 0;
        hook[8] += leave_after;
        hook[9] += premium ? leave_after : 0;
        hook[10] += leave_after > 0 && unseen_after == 0;
        hook[11] += unseen_after > 0 && leave_after == 0;
        hook[12] += premium ? unseen_score * word_mult : 0;
        const double cross_score =
            (double)board_get_cross_score(post, row, col, dir, 0) / 1000.0;
        double best_unseen = -1;
        double best_leave = -1;
        for (int ml = 0; ml < ld_get_size(ld); ml++) {
          const bool fits =
              ml == BLANK_MACHINE_LETTER ? (after & ~(uint64_t)1) != 0
                                         : ((after >> ml) & 1) != 0;
          if (!fits) {
            continue;
          }
          const double tile =
              ml == BLANK_MACHINE_LETTER
                  ? 0
                  : (double)ld_get_score(ld, (MachineLetter)ml) / 1000.0;
          const double word = (cross_score + tile * letter_mult) * word_mult;
          const int unseen_held = rack_get_letter(unseen, (MachineLetter)ml);
          const int leave_held = rack_get_letter(leave, (MachineLetter)ml);
          if (unseen_held > 0 && word > best_unseen) {
            best_unseen = word;
          }
          if (leave_held > 0 && word > best_leave) {
            best_leave = word;
          }
          hook[14] += unseen_held * word;
          hook[17] += leave_held * word;
        }
        if (best_unseen >= 0) {
          hook[13] += best_unseen;
          hook[15] = best_unseen > hook[15] ? best_unseen : hook[15];
        }
        if (best_leave >= 0) {
          hook[16] = best_leave > hook[16] ? best_leave : hook[16];
        }
      }
    }
  }
}

void test_eqnet_data(void) {
  const char *out_path = getenv("EQNET_OUT");
  if (out_path == NULL || out_path[0] == '\0') {
    log_fatal("eqnetdata: set EQNET_OUT");
  }
  const int positions = eqnet_env_int("EQNET_POSITIONS", 100);
  const int samples = eqnet_env_int("EQNET_SAMPLES", 128);
  const int num_plays = eqnet_env_int("EQNET_NUMPLAYS", 15);
  const int stride = eqnet_env_int("EQNET_STRIDE", 2);
  const uint64_t seed = (uint64_t)eqnet_env_int("EQNET_SEED", 1);
  const char *extra = getenv("EQNET_SET");

  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat auto -numplays %d -savesettings false "
      "-autosavegcg false %s",
      num_plays, extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 "
              "-lex CSW24;");
  ErrorStack *errors = error_stack_create();
  config_load_win_pcts(config, errors);
  assert(error_stack_is_empty(errors));

  FILE *out = fopen(out_path, "w");
  if (out == NULL) {
    log_fatal("eqnetdata: cannot open %s", out_path);
  }
  fprintf(out,
          "S positions=%d samples=%d numplays=%d stride=%d seed=%llu "
          "plies=%d features=%d settings=\"%s\"\n",
          positions, samples, num_plays, stride, (unsigned long long)seed,
          config_get_plies(config), PAT_NUM_FEATURES, settings);
  free(settings);

  Game *game = config_get_game(config);
  Game *after = game_duplicate(game);
  const LetterDistribution *ld = game_get_ld(game);
  MoveList *moves = move_list_create(num_plays);
  MoveList *best = move_list_create(1);
  SimResults *results = sim_results_create(0);
  SimCtx *sim_ctx = NULL;
  Rack unseen;
  rack_set_dist_size_and_reset(&unseen, ld_get_size(ld));
  char counts[EQNET_RACK_CHARS];
  char rack_counts[EQNET_RACK_CHARS];
  char leave_counts[EQNET_RACK_CHARS];
  int32_t features[PAT_NUM_FEATURES];

  int position = 0;
  for (uint64_t game_idx = 0; position < positions; game_idx++) {
    game_reset(game);
    game_seed(game, seed * UINT64_C(1000003) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    for (int turn = 0;
         !game_over(game) && turn < EQNET_MAX_TURNS && position < positions;
         turn++) {
      const int bag_tiles = bag_get_letters(game_get_bag(game));
      const int mover = game_get_player_on_turn_index(game);
      const Player *mover_player = game_get_player(game, mover);
      // The sampled turns' parity alternates by game, so both the first
      // player's turns and the second's are sampled.
      if (bag_tiles > RACK_SIZE && turn > 0 &&
          (turn + (int)game_idx) % stride == 0) {
        const MoveGenArgs gen_args = {
            .game = game,
            .move_list = moves,
            .move_record_type = MOVE_RECORD_ALL,
            .move_sort_type = MOVE_SORT_EQUITY,
            .override_kwg = NULL,
            .eq_margin_movegen = 0,
            .target_equity = EQUITY_MAX_VALUE,
        };
        generate_moves(&gen_args);
        if (move_list_get_count(moves) >= 2) {
          SimArgs args;
          config_fill_sim_args(config, NULL, NULL, NULL, NULL, &args);
          args.move_list = moves;
          args.num_plays = num_plays;
          args.game = game;
          args.seed = seed * UINT64_C(7919) + (uint64_t)position;
          args.use_inference = false;
          args.bai_options.time_limit_seconds = 0;
          args.bai_options.threshold = BAI_THRESHOLD_NONE;
          args.bai_options.sampling_rule = BAI_SAMPLING_RULE_ROUND_ROBIN;
          // The limit counts rollouts, and a bag-cycled sample plays one per
          // rotation.
          args.bai_options.sample_limit =
              (uint64_t)samples * (uint64_t)num_plays *
              (uint64_t)rv_sim_bag_cycle_rotations(game);
          args.bai_options.sample_minimum = (uint64_t)samples;
          simulate(&args, &sim_ctx, results, errors);
          if (!error_stack_is_empty(errors)) {
            error_stack_print_and_reset(errors);
            log_fatal("eqnetdata: sim failed");
          }
          rack_reset(&unseen);
          const Bag *bag = game_get_bag(game);
          for (int ml = 0; ml < ld_get_size(ld); ml++) {
            for (int count = 0; count < bag_get_letter(bag, (MachineLetter)ml);
                 count++) {
              rack_add_letter(&unseen, (MachineLetter)ml);
            }
          }
          // rack_union takes the larger count per letter; the unseen tiles
          // are the sum of the bag and the opponent's rack.
          const Rack *opp_rack =
              player_get_rack(game_get_player(game, 1 - mover));
          for (int ml = 0; ml < ld_get_size(ld); ml++) {
            for (int count = 0;
                 count < rack_get_letter(opp_rack, (MachineLetter)ml);
                 count++) {
              rack_add_letter(&unseen, (MachineLetter)ml);
            }
          }
          eqnet_counts(game, &unseen, counts);
          eqnet_counts(game, player_get_rack(mover_player), rack_counts);
          const Equity margin =
              player_get_score(mover_player) -
              player_get_score(game_get_player(game, 1 - mover));
          fprintf(out, "P %d %llu %d %d %.3f %d %s %s\n", position,
                  (unsigned long long)game_idx, turn, bag_tiles,
                  (double)margin / 1000.0,
                  board_get_tiles_played(game_get_board(game)), counts,
                  rack_counts);
          const KLV *klv = player_get_klv(mover_player);
          const PATWeights *pat = player_get_pat(mover_player);
          const int num_simmed = sim_results_get_number_of_plays(results);
          for (int play_idx = 0; play_idx < num_simmed; play_idx++) {
            const SimmedPlay *simmed =
                sim_results_get_simmed_play(results, play_idx);
            const Move *move = simmed_play_get_move(simmed);
            const Stat *eq_stat = simmed_play_get_equity_stat(simmed);
            const Stat *win_stat = simmed_play_get_win_pct_stat(simmed);
            const double weight = stat_get_total_weight(eq_stat);
            game_copy(after, game);
            play_move_without_drawing_tiles(move, after);
            const Rack *leave =
                player_get_rack(game_get_player(after, mover));
            eqnet_counts(game, leave, leave_counts);
            memset(features, 0, sizeof(features));
            if (pat != NULL) {
              pat_extract_features(
                  board_get_readonly_lanes(game_get_board(after), 0), ld,
                  leave, pat, RACK_SIZE, features);
            }
            fprintf(out, "C %d %d %.4f %.4f %.5f %.3f %d %d %.3f %s F", position,
                    simmed_play_get_play_index_by_sort_type(simmed),
                    stat_get_mean(eq_stat),
                    weight > 1 ? stat_get_stdev(eq_stat) /
                                     sqrt(weight)
                               : 0.0,
                    stat_get_mean(win_stat),
                    (double)move_get_equity(move) / 1000.0,
                    equity_to_int(move_get_score(move)),
                    move_get_tiles_played(move),
                    (double)klv_get_leave_value(klv, leave) / 1000.0,
                    leave_counts);
            for (int feature_idx = 0; feature_idx < PAT_NUM_FEATURES;
                 feature_idx++) {
              fprintf(out, " %d", features[feature_idx]);
            }
            double hook[EQNET_HOOK_FEATURES];
            eqnet_hook_features(game_get_board(game), game_get_board(after), ld,
                               &unseen, leave, hook);
            fprintf(out, " X");
            for (int hook_idx = 0; hook_idx < EQNET_HOOK_FEATURES; hook_idx++) {
              fprintf(out, " %.4g", hook[hook_idx]);
            }
            fprintf(out, "\n");
          }
          fflush(out);
          fprintf(stderr, "eqnetdata: position %d/%d bag %d\n", position + 1,
                  positions, bag_tiles);
          position++;
        }
      }
      play_move(get_top_equity_move(game, best), game, NULL);
    }
  }
  fclose(out);
  game_destroy(after);
  sim_ctx_destroy(sim_ctx);
  sim_results_destroy(results);
  move_list_destroy(best);
  move_list_destroy(moves);
  error_stack_destroy(errors);
  config_destroy(config);
}
