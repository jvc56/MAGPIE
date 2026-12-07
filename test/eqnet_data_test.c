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
#include "../src/ent/bit_rack.h"
#include "../src/ent/board.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/pat.h"
#include "../src/ent/pat_features.h"
#include "../src/ent/player.h"
#include "../src/ent/pool_shift.h"
#include "../src/ent/rack.h"
#include "../src/ent/rack_value_table.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/wmp.h"
#include "../src/impl/bingo_split.h"
#include "../src/impl/config.h"
#include "../src/impl/eqnet_rerank.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/random_variable.h"
#include "../src/impl/simmer.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "eqnet_features.h"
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

// What a full rack that holds a word of RACK_SIZE letters is worth in the
// bingo table (EQNET_FEATURES_ONLY=4), in points: a leave's exact value by
// that table, over this, is the chance its draw makes such a rack.
enum { EQNET_BINGO_RACK_POINTS = 1000 };

// Values every rack the distribution can deal from letter ml on, added to
// the tiles of bit_rack: EQNET_BINGO_RACK_POINTS if its tiles make a word,
// blanks as any letters, and 0 if not.
static void eqnet_value_bingo_racks(const LetterDistribution *ld,
                                    const WMP *wmp, RackValueTable *rvt,
                                    BitRack *bit_rack, int ml, int tiles,
                                    long *racks, long *bingo_racks) {
  if (tiles == RACK_SIZE) {
    const bool bingo = wmp_get_word_entry(wmp, bit_rack, RACK_SIZE) != NULL;
    const bool valued = rack_value_table_set(
        rvt, bit_rack, bingo ? int_to_equity(EQNET_BINGO_RACK_POINTS) : 0);
    assert(valued);
    (void)valued;
    (*racks)++;
    *bingo_racks += bingo;
    return;
  }
  if (ml == ld_get_size(ld)) {
    return;
  }
  eqnet_value_bingo_racks(ld, wmp, rvt, bit_rack, ml + 1, tiles, racks,
                          bingo_racks);
  int added = 0;
  for (int count = 1;
       count <= ld_get_dist(ld, (MachineLetter)ml) &&
       tiles + count <= RACK_SIZE;
       count++) {
    bit_rack_add_letter(bit_rack, (MachineLetter)ml);
    added++;
    eqnet_value_bingo_racks(ld, wmp, rvt, bit_rack, ml + 1, tiles + count,
                            racks, bingo_racks);
  }
  for (; added > 0; added--) {
    bit_rack_take_letter(bit_rack, (MachineLetter)ml);
  }
}

// The exact value of leave for the pool by each of the tables, or nan where
// the exact values do not apply (EQNET_FEATURES_ONLY=5).
static void eqnet_write_table_values(FILE *out, PoolShiftTable **tables,
                                     int number_of_tables,
                                     const Player *mover_player,
                                     const LetterDistribution *ld,
                                     const Bag *bag, const Rack *other_rack,
                                     const Rack *leave, int bag_tiles) {
  const KLV *klv = player_get_klv(mover_player);
  const int tiles_on_rack =
      rack_get_total_letters(player_get_rack(mover_player));
  for (int table_idx = 0; table_idx < number_of_tables; table_idx++) {
    if (!pool_shift_applies(tables[table_idx], klv,
                            POOL_SHIFT_EXACT_WEIGHT_MILLI, tiles_on_rack,
                            bag_tiles) ||
        rack_get_total_letters(leave) >= RACK_SIZE) {
      fprintf(out, " nan");
      continue;
    }
    const Equity shift = pool_shift_get_leave_shift(
        tables[table_idx], klv, POOL_SHIFT_EXACT_WEIGHT_MILLI, ld, bag,
        other_rack, leave, RACK_SIZE, bag_tiles);
    fprintf(out, " %.3f",
            equity_to_double(shift + klv_get_leave_value(klv, leave)));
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
  // Positions with more tiles in the bag than EQNET_MAX_BAG, or numbered
  // below EQNET_MIN_POSITION, are counted but not simmed or written, so a
  // run relabels part of an earlier run's positions under the same numbers.
  const int max_bag = eqnet_env_int("EQNET_MAX_BAG", 1000);
  const int min_position = eqnet_env_int("EQNET_MIN_POSITION", 0);
  // EQNET_FEATURES_ONLY=1 replays the positions without sims and writes
  // only the second set of bingo-window features.
  // EQNET_FEATURES_ONLY=4 writes, for each candidate, "G" and the chance
  // that its leave and a draw from the unseen tiles make a rack that holds a
  // word of RACK_SIZE letters: the leave's exact value for the pool, by a
  // table of full racks that values those racks alone. -1 where the exact
  // values do not apply (a rack that is not full, a bag short of a rack).
  const int features_mode = eqnet_env_int("EQNET_FEATURES_ONLY", 0);
  const bool features_only = features_mode != 0;
  // EQNET_OPENING_ONLY=1 labels only each game's opening move, on the empty
  // board, which the other runs skip.
  const bool opening_only = eqnet_env_int("EQNET_OPENING_ONLY", 0) != 0;

  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat %s -numplays %d -savesettings false "
      "-autosavegcg false %s",
      eqnet_pat_setting(), num_plays, extra != NULL ? extra : "");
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

  RackValueTable *bingo_racks = NULL;
  PoolShiftTable *bingo_table = NULL;
  if (features_mode == 4) {
    const Player *first_player = game_get_player(game, 0);
    const KLV *klv = player_get_klv(first_player);
    uint8_t letter_counts[MAX_ALPHABET_SIZE];
    for (int ml = 0; ml < ld_get_size(ld); ml++) {
      letter_counts[ml] = (uint8_t)ld_get_dist(ld, (MachineLetter)ml);
    }
    bingo_racks = rack_value_table_create_unvalued(
        letter_counts, ld_get_size(ld), klv_get_hash(klv));
    BitRack bit_rack = bit_rack_create_empty();
    long racks = 0;
    long with_word = 0;
    eqnet_value_bingo_racks(ld, player_get_wmp(first_player), bingo_racks,
                            &bit_rack, 0, 0, &racks, &with_word);
    bingo_table = pool_shift_table_create(klv, ld);
    const bool set =
        pool_shift_table_set_exact_values(bingo_table, bingo_racks, ld);
    if (!set) {
      log_fatal("eqnetdata: the bingo table does not fit the leaves");
    }
    // The chance of such a rack from a full bag, as a check.
    Rack none;
    rack_set_dist_size_and_reset(&none, ld_get_size(ld));
    const Equity fresh = pool_shift_get_leave_shift(
        bingo_table, klv, POOL_SHIFT_EXACT_WEIGHT_MILLI, ld,
        game_get_bag(game), &none, &none, RACK_SIZE,
        bag_get_letters(game_get_bag(game)));
    (void)fprintf(stderr,
                  "EQNETDATA bingo racks %ld of %ld; from a full bag %.5f\n",
                  with_word, racks,
                  equity_to_double(fresh) / EQNET_BINGO_RACK_POINTS);
  }

  // EQNET_FEATURES_ONLY=5 writes, for each candidate, "T", the openness of
  // the board after it (the fit of bingo_split.c), and its leave's exact
  // value for the pool by each full-rack table EQNET_TABLES names (comma
  // separated), in the tables' units; each position's line carries the
  // openness of the board as it stands and the empty leave's values. nan
  // where the exact values do not apply. Needs -poolshift exact.
  enum { EQNET_MAX_TABLES = 8 };
  RackValueTable *named_racks[EQNET_MAX_TABLES];
  PoolShiftTable *named_tables[EQNET_MAX_TABLES];
  int number_of_named = 0;
  if (features_mode == 5) {
    const Player *first_player = game_get_player(game, 0);
    const KLV *klv = player_get_klv(first_player);
    const PoolShiftTable *own = player_get_pool_shift_table(first_player);
    if (own == NULL || own->exact_values == NULL) {
      log_fatal("eqnetdata: EQNET_FEATURES_ONLY=5 needs -poolshift exact");
    }
    StringSplitter *names = split_string(getenv("EQNET_TABLES"), ',', true);
    number_of_named = string_splitter_get_number_of_items(names);
    if (number_of_named > EQNET_MAX_TABLES) {
      log_fatal("eqnetdata: too many tables");
    }
    for (int table_idx = 0; table_idx < number_of_named; table_idx++) {
      named_racks[table_idx] = rack_value_table_create(
          config_get_data_paths(config),
          string_splitter_get_item(names, table_idx), false, errors);
      if (!error_stack_is_empty(errors)) {
        error_stack_print_and_reset(errors);
        log_fatal("eqnetdata: cannot load a table of EQNET_TABLES");
      }
      named_tables[table_idx] = pool_shift_table_create(klv, ld);
      // Whatever leaves the table was made with: set up for the player's
      // own table, then read the named one.
      if (!pool_shift_table_set_exact_values(named_tables[table_idx],
                                             own->exact_values, ld)) {
        log_fatal("eqnetdata: the player's table does not fit the leaves");
      }
      named_tables[table_idx]->exact_values = named_racks[table_idx];
    }
    string_splitter_destroy(names);
  }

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
      if (opening_only ? turn == 0
                       : (bag_tiles > RACK_SIZE && turn > 0 &&
                          (turn + (int)game_idx) % stride == 0)) {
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
        if (features_only && move_list_get_count(moves) >= 2 &&
            position < min_position) {
          // Another process writes this part of a replay.
          position++;
        } else if (features_only && move_list_get_count(moves) >= 2) {
          // No sims: the second set of bingo-window features of each
          // candidate, in the move list's order, with enough of the move to
          // match the rows of an earlier run.
          rack_reset(&unseen);
          const Rack *other_rack =
              player_get_rack(game_get_player(game, 1 - mover));
          for (int ml = 0; ml < ld_get_size(ld); ml++) {
            const int held = bag_get_letter(game_get_bag(game),
                                            (MachineLetter)ml) +
                             rack_get_letter(other_rack, (MachineLetter)ml);
            for (int count = 0; count < held; count++) {
              rack_add_letter(&unseen, (MachineLetter)ml);
            }
          }
          double before2[EQNET_BINGO_FEATURES2];
          if (features_mode < 4) {
            eqnet_bingo_features2(game_get_board(game), ld, &unseen, before2);
          }
          fprintf(out, "P %d %llu %d %d", position,
                  (unsigned long long)game_idx, turn, bag_tiles);
          for (int idx = 0; features_mode < 4 && idx < EQNET_BINGO_FEATURES2;
               idx++) {
            fprintf(out, " %.6g", before2[idx]);
          }
          EqRerankPosition rerank_position;
          if (features_mode == 5) {
            eqnet_rerank_position_load_set(&rerank_position, game,
                                           EQNET_RERANK_SHIP_INPUTS, 0);
            fprintf(out, " %.4f",
                    bingo_split_weight_of(rerank_position.before[1],
                                          rerank_position.before[3],
                                          rerank_position.before[5]));
            Rack none;
            rack_set_dist_size_and_reset(&none, ld_get_size(ld));
            eqnet_write_table_values(out, named_tables, number_of_named,
                                     mover_player, ld, game_get_bag(game),
                                     other_rack, &none, bag_tiles);
          }
          fprintf(out, "\n");
          for (int move_idx = 0; move_idx < move_list_get_count(moves);
               move_idx++) {
            const Move *move = move_list_get_move(moves, move_idx);
            if (features_mode == 5) {
              Rack leave_rack;
              eqnet_move_leave(move, player_get_rack(mover_player),
                               &leave_rack);
              float inputs[EQNET_RERANK_MAX_INPUTS];
              eqnet_rerank_move_inputs(&rerank_position, game, move,
                                       gen_get_rerank_undo(), inputs);
              // The context inputs, then the window totals' changes, then
              // the totals after the move.
              const float *after_totals = inputs + 13 +
                                          EQNET_RERANK_BINGO_FEATURES;
              fprintf(out, "C %d %.3f %d %d T %.4f", position,
                      (double)move_get_equity(move) / 1000.0,
                      equity_to_int(move_get_score(move)),
                      move_get_tiles_played(move),
                      bingo_split_weight_of(after_totals[1], after_totals[3],
                                            after_totals[5]));
              eqnet_write_table_values(out, named_tables, number_of_named,
                                       mover_player, ld, game_get_bag(game),
                                       other_rack, &leave_rack, bag_tiles);
              fprintf(out, "\n");
              continue;
            }
            if (features_mode == 4) {
              const KLV *klv = player_get_klv(mover_player);
              const Rack *mover_rack = player_get_rack(mover_player);
              Rack leave_rack;
              eqnet_move_leave(move, mover_rack, &leave_rack);
              double chance = -1;
              if (pool_shift_applies(bingo_table, klv,
                                     POOL_SHIFT_EXACT_WEIGHT_MILLI,
                                     rack_get_total_letters(mover_rack),
                                     bag_tiles) &&
                  rack_get_total_letters(&leave_rack) < RACK_SIZE) {
                const Equity shift = pool_shift_get_leave_shift(
                    bingo_table, klv, POOL_SHIFT_EXACT_WEIGHT_MILLI, ld,
                    game_get_bag(game), other_rack, &leave_rack, RACK_SIZE,
                    bag_tiles);
                chance = equity_to_double(
                             shift + klv_get_leave_value(klv, &leave_rack)) /
                         EQNET_BINGO_RACK_POINTS;
              }
              fprintf(out, "C %d %.3f %d %d G %.6f\n", position,
                      (double)move_get_equity(move) / 1000.0,
                      equity_to_int(move_get_score(move)),
                      move_get_tiles_played(move), chance);
              continue;
            }
            game_copy(after, game);
            play_move_without_drawing_tiles(move, after);
            double after2[EQNET_BINGO_FEATURES2];
            eqnet_bingo_features2(game_get_board(after), ld, &unseen, after2);
            // After the tiles played: the move's type, direction, start
            // and length (EQNET_FEATURES_ONLY=2 only).
            fprintf(out, "C %d %.3f %d %d", position,
                    (double)move_get_equity(move) / 1000.0,
                    equity_to_int(move_get_score(move)),
                    move_get_tiles_played(move));
            if (eqnet_env_int("EQNET_FEATURES_ONLY", 0) == 3) {
              // The opponent's reply (EQNET_FEATURES_ONLY=3): over
              // EQNET_SAMPLES redraws of its rack from the unseen tiles,
              // with the same seeds for every candidate, how often static's
              // reply plays a whole rack, and the reply's mean score.
              long bingo_replies = 0;
              double reply_score = 0;
              for (int sample = 0; sample < samples; sample++) {
                game_copy(after, game);
                game_seed(after,
                          (seed * UINT64_C(7919) + (uint64_t)position) *
                                  UINT64_C(1000003) +
                              (uint64_t)sample);
                return_rack_to_bag(after, 1 - mover);
                draw_to_full_rack(after, 1 - mover);
                play_move(move, after, NULL);
                if (game_over(after)) {
                  continue;
                }
                const Move *reply = get_top_equity_move(after, best);
                bingo_replies +=
                    move_get_type(reply) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
                    move_get_tiles_played(reply) == RACK_SIZE;
                reply_score += (double)equity_to_int(move_get_score(reply));
              }
              fprintf(out, " R %ld %d %.3f\n", bingo_replies, samples,
                      reply_score / samples);
              continue;
            }
            if (eqnet_env_int("EQNET_FEATURES_ONLY", 0) == 2) {
              fprintf(out, " L %d %d %d %d %d", (int)move_get_type(move),
                      move_get_dir(move), move_get_row_start(move),
                      move_get_col_start(move), move_get_tiles_length(move));
              fprintf(out, "\n");
              continue;
            }
            for (int idx = 0; idx < EQNET_BINGO_FEATURES2; idx++) {
              fprintf(out, " %.6g", after2[idx]);
            }
            fprintf(out, "\n");
          }
          position++;
        } else if (move_list_get_count(moves) >= 2 &&
                   (bag_tiles > max_bag || position < min_position)) {
          position++;
        } else if (move_list_get_count(moves) >= 2) {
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
            Rack leave_rack;
            eqnet_move_leave(move, player_get_rack(mover_player), &leave_rack);
            const Rack *leave = &leave_rack;
            eqnet_counts(game, leave, leave_counts);
            memset(features, 0, sizeof(features));
            if (pat != NULL) {
              pat_extract_features(
                  board_get_readonly_lanes(game_get_board(after), 0), ld, leave,
                  pat, RACK_SIZE, features);
            }
            fprintf(
                out, "C %d %d %.4f %.4f %.5f %.3f %d %d %.3f %s F", position,
                simmed_play_get_play_index_by_sort_type(simmed),
                stat_get_mean(eq_stat),
                weight > 1 ? stat_get_stdev(eq_stat) / sqrt(weight) : 0.0,
                stat_get_mean(win_stat), (double)move_get_equity(move) / 1000.0,
                equity_to_int(move_get_score(move)),
                move_get_tiles_played(move),
                (double)klv_get_leave_value(klv, leave) / 1000.0, leave_counts);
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
            // The leave's pool shift (to split PAT from it), then the
            // bingo windows before and after the move.
            const PoolShiftTable *shift_table =
                player_get_pool_shift_table(mover_player);
            const Equity shift =
                shift_table == NULL
                    ? 0
                    : pool_shift_get_leave_shift(
                          shift_table, klv,
                          player_get_pool_shift_weight(mover_player), ld, bag,
                          opp_rack, leave, RACK_SIZE, bag_tiles);
            fprintf(out, " B %.3f", equity_to_double(shift));
            double bingo[EQNET_BINGO_FEATURES];
            for (int side = 0; side < 2; side++) {
              eqnet_bingo_features(game_get_board(side == 0 ? game : after), ld,
                                   &unseen, bingo);
              for (int idx = 0; idx < EQNET_BINGO_FEATURES; idx++) {
                fprintf(out, " %.4g", bingo[idx]);
              }
            }
            fprintf(out, "\n");
          }
          fflush(out);
          fprintf(stderr, "eqnetdata: position %d/%d bag %d\n", position + 1,
                  positions, bag_tiles);
          position++;
        }
      }
      if (opening_only) {
        // One position a game: its opening move.
        break;
      }
      play_move(get_top_equity_move(game, best), game, NULL);
    }
  }
  fclose(out);
  game_destroy(after);
  sim_ctx_destroy(sim_ctx);
  pool_shift_table_destroy(bingo_table);
  rack_value_table_destroy(bingo_racks);
  sim_results_destroy(results);
  move_list_destroy(best);
  move_list_destroy(moves);
  error_stack_destroy(errors);
  config_destroy(config);
}
