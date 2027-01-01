#include "census_test.h"

#include "../src/compat/cfile.h"
#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/bit_rack.h"
#include "../src/ent/board.h"
#include "../src/ent/dictionary_word.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/kwg.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/rack_value_table.h"
#include "../src/ent/static_eval.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/census.h"
#include "../src/impl/census_opening.h"
#include "../src/impl/census_play_scores.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/kwg_maker.h"
#include "../src/impl/move_gen.h"
#include "../src/util/io_util.h"
#include "../src/util/math_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The threads that share a claimed build's units.
  CLAIMED_BUILD_THREADS = 3,
  // The bags that positions are loaded with on boards the CGPs don't fit.
  NUM_BAG_SIZES = 5,
};

static CensusLattice *create_lattice_or_die(int num_letters, int rack_size) {
  ErrorStack *error_stack = error_stack_create();
  CensusLattice *lattice =
      census_lattice_create(num_letters, rack_size, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return lattice;
}

static int tally_size(const uint8_t *tally, int num_letters) {
  int size = 0;
  for (int ml = 0; ml < num_letters; ml++) {
    size += tally[ml];
  }
  return size;
}

static void test_lattice_ranks_round_trip(void) {
  for (int num_letters = 1; num_letters <= 6; num_letters++) {
    for (int rack_size = 1; rack_size <= 5; rack_size++) {
      CensusLattice *lattice = create_lattice_or_die(num_letters, rack_size);
      const uint32_t size = census_lattice_get_size(lattice);
      // C(num_letters + rack_size, rack_size) multisets of 0 to rack_size
      assert(size == choose(num_letters + rack_size, rack_size));
      uint8_t tally[CENSUS_MAX_LETTERS];
      int previous_size = 0;
      for (uint32_t index = 0; index < size; index++) {
        census_lattice_unrank(lattice, index, tally);
        const int multiset_size = tally_size(tally, num_letters);
        // ordered by size first
        assert(multiset_size >= previous_size);
        assert(multiset_size <= rack_size);
        previous_size = multiset_size;
        assert(index >= census_lattice_get_size_start(lattice, multiset_size));
        assert(index <
               census_lattice_get_size_start(lattice, multiset_size + 1));
        assert(census_lattice_rank(lattice, tally) == index);
      }
      census_lattice_destroy(lattice);
    }
  }
  // English: 27 letters and 7 tiles
  CensusLattice *lattice = create_lattice_or_die(27, 7);
  assert(census_lattice_get_size(lattice) == 5379616);
  uint8_t tally[CENSUS_MAX_LETTERS];
  for (uint32_t index = 0; index < census_lattice_get_size(lattice);
       index += 997) {
    census_lattice_unrank(lattice, index, tally);
    assert(census_lattice_rank(lattice, tally) == index);
    // the same multiset as its letters and counts, with an absent letter
    // among them
    const int num_letters = census_lattice_get_num_letters(lattice);
    MachineLetter letters[CENSUS_MAX_LETTERS] = {0};
    uint8_t counts[CENSUS_MAX_LETTERS] = {0};
    int number_of_letters = 0;
    for (int ml = 0; ml < num_letters; ml++) {
      if (tally[ml] > 0 || ml == num_letters / 2) {
        letters[number_of_letters] = (MachineLetter)ml;
        counts[number_of_letters] = tally[ml];
        number_of_letters++;
      }
    }
    assert(census_lattice_rank_sparse(lattice, letters, counts,
                                      number_of_letters) == index);
  }
  memset(tally, 0, sizeof(tally));
  tally[3] = 8;
  assert(census_lattice_rank(lattice, tally) == CENSUS_UNRANKED);
  census_lattice_destroy(lattice);

  ErrorStack *error_stack = error_stack_create();
  assert(!census_lattice_create(65, 7, error_stack));
  assert(error_stack_top(error_stack) == ERROR_STATUS_CENSUS_INVALID_LATTICE);
  error_stack_destroy(error_stack);
}

static void test_add_table(void) {
  CensusLattice *lattice = create_lattice_or_die(5, 4);
  CensusAddTable *add_table = census_add_table_create(lattice, 3);
  uint8_t tally[CENSUS_MAX_LETTERS];
  for (uint32_t index = 0; index < census_lattice_get_full_rack_start(lattice);
       index++) {
    for (int ml = 0; ml < 5; ml++) {
      census_lattice_unrank(lattice, index, tally);
      tally[ml]++;
      assert(census_add_table_add(add_table, index, ml) ==
             census_lattice_rank(lattice, tally));
    }
  }
  census_add_table_destroy(add_table);
  census_lattice_destroy(lattice);
}

// The slow references

// The best play_scores[P] + leave[K] over every split of rack into P + K.
static Equity naive_best_equity(const CensusLattice *lattice,
                                const Equity *play_scores, const Equity *leave,
                                const uint8_t *rack) {
  const int num_letters = census_lattice_get_num_letters(lattice);
  const uint32_t size = census_lattice_get_size(lattice);
  uint8_t played[CENSUS_MAX_LETTERS];
  uint8_t kept[CENSUS_MAX_LETTERS];
  Equity best = CENSUS_UNPLAYABLE;
  for (uint32_t index = 0; index < size; index++) {
    census_lattice_unrank(lattice, index, played);
    bool within = true;
    for (int ml = 0; ml < num_letters; ml++) {
      if (played[ml] > rack[ml]) {
        within = false;
        break;
      }
      kept[ml] = (uint8_t)(rack[ml] - played[ml]);
    }
    if (!within) {
      continue;
    }
    const Equity value =
        play_scores[index] + leave[census_lattice_rank(lattice, kept)];
    if (value > best) {
      best = value;
    }
  }
  return best;
}

// Every full rack the pool can deal, weighted by its draw count, pushed into
// each of its subracks.
static void naive_apportion(const CensusLattice *lattice,
                            const Equity *play_scores, const Equity *leave,
                            const uint8_t *unseen, double *num, double *den) {
  const int num_letters = census_lattice_get_num_letters(lattice);
  const uint32_t size = census_lattice_get_size(lattice);
  uint8_t rack[CENSUS_MAX_LETTERS];
  uint8_t subrack[CENSUS_MAX_LETTERS];
  for (uint32_t rack_index = census_lattice_get_full_rack_start(lattice);
       rack_index < size; rack_index++) {
    census_lattice_unrank(lattice, rack_index, rack);
    double weight = 1.0;
    for (int ml = 0; ml < num_letters; ml++) {
      weight *= (double)choose(unseen[ml], rack[ml]);
    }
    if (weight == 0.0) {
      continue;
    }
    const double best =
        (double)naive_best_equity(lattice, play_scores, leave, rack);
    for (uint32_t subrack_index = 0; subrack_index < size; subrack_index++) {
      census_lattice_unrank(lattice, subrack_index, subrack);
      bool within = true;
      for (int ml = 0; ml < num_letters; ml++) {
        if (subrack[ml] > rack[ml]) {
          within = false;
          break;
        }
      }
      if (within) {
        num[subrack_index] += weight * best;
        den[subrack_index] += weight;
      }
    }
  }
}

static void test_apportion_matches_naive(void) {
  XoshiroPRNG *prng = prng_create(42);
  const int num_letters = 5;
  const int rack_size = 4;
  CensusLattice *lattice = create_lattice_or_die(num_letters, rack_size);
  CensusAddTable *add_table = census_add_table_create(lattice, 2);
  const uint32_t size = census_lattice_get_size(lattice);
  Equity *play_scores = malloc_or_die(sizeof(Equity) * size);
  Equity *leave = malloc_or_die(sizeof(Equity) * size);
  Equity *rack_best = malloc_or_die(sizeof(Equity) * size);
  Equity *leave_max_over_subsets = malloc_or_die(sizeof(Equity) * size);
  double *expected_num = malloc_or_die(sizeof(double) * size);
  double *expected_den = malloc_or_die(sizeof(double) * size);
  CensusSums *sums = malloc_or_die(sizeof(CensusSums) * size);
  for (int trial_idx = 0; trial_idx < 40; trial_idx++) {
    const bool null_leave = trial_idx % 4 == 0;
    uint8_t unseen[CENSUS_MAX_LETTERS];
    for (int ml = 0; ml < num_letters; ml++) {
      unseen[ml] = (uint8_t)prng_get_random_number(prng, 6);
    }
    for (uint32_t index = 0; index < size; index++) {
      // Small whole values keep every sum exact in a double, so each path
      // must match the reference exactly. Most played groups score nothing,
      // as most groups spell no word.
      play_scores[index] = prng_get_random_number(prng, 3) == 0
                               ? (Equity)prng_get_random_number(prng, 50)
                               : 0;
      leave[index] =
          null_leave ? 0 : (Equity)prng_get_random_number(prng, 41) - 20;
    }
    play_scores[0] = 0;
    leave[0] = 0;
    memset(expected_num, 0, sizeof(double) * size);
    memset(expected_den, 0, sizeof(double) * size);
    naive_apportion(lattice, play_scores, leave, unseen, expected_num,
                    expected_den);
    census_max_over_subsets(lattice, add_table, leave, leave_max_over_subsets);
    // push, superset sum, scatter, and scatter from a max over subsets made
    // beforehand
    for (int mode_idx = 0; mode_idx < 4; mode_idx++) {
      const CensusApportionArgs args = {
          .lattice = lattice,
          .add_table = add_table,
          .play_scores = play_scores,
          .leave = leave,
          .leave_max_over_subsets =
              mode_idx == 3 ? leave_max_over_subsets : NULL,
          .unseen_tally = unseen,
          .null_leave = null_leave,
          .superset_sum = mode_idx >= 1,
          .scatter = mode_idx >= 2};
      memset(sums, 0, sizeof(CensusSums) * size);
      census_apportion(&args, sums, rack_best);
      for (uint32_t index = 0; index < size; index++) {
        assert(sums[index].num == expected_num[index]);
        assert(sums[index].den == expected_den[index]);
      }
    }
  }
  free(sums);
  free(expected_den);
  free(expected_num);
  free(leave_max_over_subsets);
  free(rack_best);
  free(leave);
  free(play_scores);
  census_add_table_destroy(add_table);
  census_lattice_destroy(lattice);
  prng_destroy(prng);
}

// Every choice of which placed tiles are blanks, each letter keeping at most
// min(unseen, rack_size) real copies and the play at most num_blanks blanks.
static void naive_blank_variants(const CensusLattice *lattice,
                                 Equity *play_scores, Equity real_score,
                                 const CensusPlacedTile *placed,
                                 int number_of_placed,
                                 const uint8_t *unseen_tally, int num_blanks) {
  const int num_letters = census_lattice_get_num_letters(lattice);
  const int rack_size = census_lattice_get_rack_size(lattice);
  for (uint32_t blanked = 0; blanked < (1U << number_of_placed); blanked++) {
    uint8_t tally[CENSUS_MAX_LETTERS];
    memset(tally, 0, sizeof(tally));
    Equity value = real_score;
    for (int placed_idx = 0; placed_idx < number_of_placed; placed_idx++) {
      if (blanked & (1U << placed_idx)) {
        tally[BLANK_MACHINE_LETTER]++;
        value -= placed[placed_idx].blank_drop;
      } else {
        tally[placed[placed_idx].ml]++;
      }
    }
    bool possible = tally[BLANK_MACHINE_LETTER] <= num_blanks;
    for (int ml = 1; ml < num_letters; ml++) {
      const int real_available =
          unseen_tally[ml] < rack_size ? unseen_tally[ml] : rack_size;
      if (tally[ml] > real_available) {
        possible = false;
      }
    }
    if (!possible) {
      continue;
    }
    const uint32_t rank = census_lattice_rank(lattice, tally);
    if (value > play_scores[rank]) {
      play_scores[rank] = value;
    }
  }
}

static void test_blank_variants_match_naive(void) {
  XoshiroPRNG *prng = prng_create(7);
  const int num_letters = 5;
  const int rack_size = 5;
  CensusLattice *lattice = create_lattice_or_die(num_letters, rack_size);
  const uint32_t size = census_lattice_get_size(lattice);
  Equity *play_scores = calloc_or_die(size, sizeof(Equity));
  Equity *expected = calloc_or_die(size, sizeof(Equity));
  for (int trial_idx = 0; trial_idx < 2000; trial_idx++) {
    uint8_t unseen[CENSUS_MAX_LETTERS];
    for (int ml = 0; ml < num_letters; ml++) {
      unseen[ml] = (uint8_t)prng_get_random_number(prng, 4);
    }
    const int num_blanks = unseen[BLANK_MACHINE_LETTER];
    const int number_of_placed = 1 + (int)prng_get_random_number(prng, 5);
    CensusPlacedTile placed[CENSUS_MAX_LETTERS] = {{0}};
    int placed_of_letter[CENSUS_MAX_LETTERS] = {0};
    int blanks_needed = 0;
    for (int placed_idx = 0; placed_idx < number_of_placed; placed_idx++) {
      const uint8_t ml = (uint8_t)(1 + prng_get_random_number(prng, 4));
      placed[placed_idx] = (CensusPlacedTile){
          .ml = ml, .blank_drop = (Equity)prng_get_random_number(prng, 30)};
      placed_of_letter[ml]++;
      if (placed_of_letter[ml] > unseen[ml]) {
        blanks_needed++;
      }
    }
    // a play the generator could have made: real tiles first, blanks only
    // for the copies the pool lacks
    if (blanks_needed > num_blanks) {
      continue;
    }
    const Equity real_score = 100 + (Equity)prng_get_random_number(prng, 50);
    CensusPlacedTile placed_copy[CENSUS_MAX_LETTERS];
    memcpy(placed_copy, placed, sizeof(placed));
    census_record_blank_variants(lattice, play_scores, real_score, placed_copy,
                                 number_of_placed, unseen, num_blanks);
    naive_blank_variants(lattice, expected, real_score, placed,
                         number_of_placed, unseen, num_blanks);
    for (uint32_t index = 0; index < size; index++) {
      assert(play_scores[index] == expected[index]);
    }
  }
  free(expected);
  free(play_scores);
  census_lattice_destroy(lattice);
  prng_destroy(prng);
}

typedef struct PlacedBest {
  uint32_t rank;
  Equity score;
} PlacedBest;

// For random racks drawn from the board's unseen pool, play_scores[P] must be
// the best score the move generator finds for a play placing exactly P, for
// every P within the rack.
static void
assert_play_scores_match_movegen(Game *game, const CensusLattice *lattice,
                                 Equity *play_scores, XoshiroPRNG *prng,
                                 int number_of_racks, bool opening_adjusted) {
  const LetterDistribution *ld = game_get_ld(game);
  const int ld_size = ld_get_size(ld);
  const uint32_t size = census_lattice_get_size(lattice);
  uint8_t unseen[CENSUS_MAX_LETTERS];
  census_get_unseen_tally(game, unseen);
  for (uint32_t index = 0; index < size; index++) {
    play_scores[index] = CENSUS_UNPLAYABLE;
  }
  _Atomic int next_unit;
  atomic_init(&next_unit, 0);
  const uint64_t number_of_plays =
      opening_adjusted
          ? census_opening_build_claimed(game, lattice, unseen, play_scores, 1,
                                         &next_unit)
          : census_play_scores_build(game, lattice, unseen, play_scores);
  assert(number_of_plays > 0);

  MachineLetter pool[200];
  int pool_size = 0;
  for (int ml = 0; ml < ld_size; ml++) {
    for (int copy_idx = 0; copy_idx < unseen[ml]; copy_idx++) {
      pool[pool_size++] = (MachineLetter)ml;
    }
  }
  assert(pool_size >= RACK_SIZE);
  const int player_index = game_get_player_on_turn_index(game);
  Rack *rack = player_get_rack(game_get_player(game, player_index));
  MoveList *move_list = move_list_create(100000);
  for (int rack_idx = 0; rack_idx < number_of_racks; rack_idx++) {
    // draw RACK_SIZE tiles from the pool without replacement
    for (int draw_idx = 0; draw_idx < RACK_SIZE; draw_idx++) {
      const int pick = draw_idx + (int)prng_get_random_number(
                                      prng, (uint64_t)(pool_size - draw_idx));
      const MachineLetter swap = pool[draw_idx];
      pool[draw_idx] = pool[pick];
      pool[pick] = swap;
    }
    uint8_t rack_tally[CENSUS_MAX_LETTERS];
    memset(rack_tally, 0, sizeof(rack_tally));
    rack_reset(rack);
    for (int draw_idx = 0; draw_idx < RACK_SIZE; draw_idx++) {
      rack_add_letter(rack, pool[draw_idx]);
      rack_tally[pool[draw_idx]]++;
    }
    if (opening_adjusted && rack_idx < 2) {
      rack_set_to_string(ld, rack, rack_idx == 0 ? "??AEIRS" : "AEEIIOU");
      for (int ml = 0; ml < ld_size; ml++) {
        rack_tally[ml] = (uint8_t)rack_get_letter(rack, ml);
      }
    }
    const MoveGenArgs move_gen_args = {
        .game = game,
        .move_list = move_list,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_SCORE,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&move_gen_args);
    // the best score by placed multiset; a rack has at most 2^RACK_SIZE
    PlacedBest best_by_placed[1 << RACK_SIZE];
    int number_of_placed = 0;
    for (int move_idx = 0; move_idx < move_list_get_count(move_list);
         move_idx++) {
      const Move *move = move_list_get_move(move_list, move_idx);
      if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
        continue;
      }
      uint8_t placed_tally[CENSUS_MAX_LETTERS];
      memset(placed_tally, 0, sizeof(placed_tally));
      for (int tile_idx = 0; tile_idx < move_get_tiles_length(move);
           tile_idx++) {
        const MachineLetter tile = move_get_tile(move, tile_idx);
        if (tile == PLAYED_THROUGH_MARKER) {
          continue;
        }
        placed_tally[get_is_blanked(tile) ? BLANK_MACHINE_LETTER : tile]++;
      }
      const uint32_t rank = census_lattice_rank(lattice, placed_tally);
      Equity score = move_get_score(move);
      if (opening_adjusted) {
        const Board *board = game_get_board(game);
        score += placement_adjustment(
            ld, move, board_get_opening_move_word_penalties(board),
            board_get_opening_move_letter_penalties(board), 0);
      }
      int found_idx = 0;
      while (found_idx < number_of_placed &&
             best_by_placed[found_idx].rank != rank) {
        found_idx++;
      }
      if (found_idx == number_of_placed) {
        best_by_placed[number_of_placed++] =
            (PlacedBest){.rank = rank, .score = score};
      } else if (score > best_by_placed[found_idx].score) {
        best_by_placed[found_idx].score = score;
      }
    }
    // every nonempty sub-multiset of the rack, as a mixed-radix counter over
    // the rack's letters
    uint8_t subrack[CENSUS_MAX_LETTERS];
    memset(subrack, 0, sizeof(subrack));
    while (true) {
      int ml = 0;
      while (ml < ld_size && subrack[ml] == rack_tally[ml]) {
        subrack[ml] = 0;
        ml++;
      }
      if (ml == ld_size) {
        break;
      }
      subrack[ml]++;
      const uint32_t index = census_lattice_rank(lattice, subrack);
      Equity expected = CENSUS_UNPLAYABLE;
      for (int found_idx = 0; found_idx < number_of_placed; found_idx++) {
        if (best_by_placed[found_idx].rank == index) {
          expected = best_by_placed[found_idx].score;
        }
      }
      assert(play_scores[index] == expected);
    }
  }
  move_list_destroy(move_list);
  rack_reset(rack);
}

// Loads a CGP, whose board is 15x15. On a board of another size, loads a
// position from a static game instead, a different one for each position_idx.
static void load_position_or_die(Game *game, const char *cgp,
                                 int position_idx) {
  static const int bag_sizes[NUM_BAG_SIZES] = {120, 70, 35, 12, 3};
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM || strings_equal(cgp, EMPTY_CGP)) {
    load_cgp_or_die(game, cgp);
    return;
  }
  MoveList *move_list = move_list_create(1);
  game_reset(game);
  game_seed(game, (uint64_t)position_idx);
  draw_starting_racks(game);
  const int bag_size = bag_sizes[position_idx % NUM_BAG_SIZES];
  while (!game_over(game) && bag_get_letters(game_get_bag(game)) > bag_size) {
    play_move(get_top_equity_move(game, move_list), game, NULL);
  }
  move_list_destroy(move_list);
}

static void test_play_scores_match_movegen(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp false");
  Game *game = config_game_create(config);
  const int num_letters = ld_get_size(game_get_ld(game));
  CensusLattice *lattice = create_lattice_or_die(num_letters, RACK_SIZE);
  Equity *play_scores =
      malloc_or_die(sizeof(Equity) * census_lattice_get_size(lattice));
  XoshiroPRNG *prng = prng_create(11);
  const char *cgps[] = {DOUG_V_EMELY_CGP, VS_ANDY_CGP, VS_FRENTZ_CGP,
                        NOAH_VS_PETER_CGP, GUY_VS_BOT_CGP};
  for (size_t cgp_idx = 0; cgp_idx < sizeof(cgps) / sizeof(cgps[0]);
       cgp_idx++) {
    load_position_or_die(game, cgps[cgp_idx], (int)cgp_idx);
    assert_play_scores_match_movegen(game, lattice, play_scores, prng, 40,
                                     false);
  }
  load_cgp_or_die(game, EMPTY_CGP);
  assert_play_scores_match_movegen(game, lattice, play_scores, prng, 40, true);
  prng_destroy(prng);
  free(play_scores);
  census_lattice_destroy(lattice);
  game_destroy(game);
  config_destroy(config);
}

// The census end to end on the A/B lexicon, whose lattice is 120 multisets:
// the output matches a known-good table and does not depend on the thread
// count, and the blend of two tables is their weighted mean.
// The leaves from one walk of the KLV are its values, multiset by multiset,
// 0 for those it does not hold.
static void test_leaves_from_klv(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp false");
  Game *game = config_game_create(config);
  const LetterDistribution *ld = game_get_ld(game);
  const int num_letters = ld_get_size(ld);
  const KLV *klv = player_get_klv(game_get_player(game, 0));
  CensusLattice *lattice = create_lattice_or_die(num_letters, RACK_SIZE);
  const uint32_t lattice_size = census_lattice_get_size(lattice);
  Equity *leave = malloc_or_die(sizeof(Equity) * lattice_size);
  census_leaves_from_klv(lattice, klv, leave);
  uint8_t tally[CENSUS_MAX_LETTERS];
  Rack leave_rack;
  rack_set_dist_size_and_reset(&leave_rack, num_letters);
  int number_held = 0;
  for (uint32_t index = 0; index < lattice_size; index += 13) {
    census_lattice_unrank(lattice, index, tally);
    rack_reset(&leave_rack);
    for (int ml = 0; ml < num_letters; ml++) {
      rack_add_letters(&leave_rack, (MachineLetter)ml, tally[ml]);
    }
    assert(leave[index] == klv_get_leave_value(klv, &leave_rack));
    if (leave[index] != 0) {
      number_held++;
    }
  }
  assert(number_held > 0);
  free(leave);
  census_lattice_destroy(lattice);
  game_destroy(game);
  config_destroy(config);
}

// The expected best of a drawn rack is the same on any number of threads, and
// is census_apportion's sum at the empty multiset, which every drawn rack
// adds to.
static void test_expected_best_matches_apportion(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp false");
  Game *game = config_game_create(config);
  const int num_letters = ld_get_size(game_get_ld(game));
  CensusLattice *lattice = create_lattice_or_die(num_letters, RACK_SIZE);
  const uint32_t size = census_lattice_get_size(lattice);
  CensusAddTable *add_table = census_add_table_create(lattice, 8);
  Equity *leave = malloc_or_die(sizeof(Equity) * size);
  Equity *leave_max_over_subsets = malloc_or_die(sizeof(Equity) * size);
  Equity *play_scores = malloc_or_die(sizeof(Equity) * size);
  Equity *rack_best = malloc_or_die(sizeof(Equity) * size);
  CensusSums *sums = malloc_or_die(sizeof(CensusSums) * size);
  census_leaves_from_klv(lattice, player_get_klv(game_get_player(game, 0)),
                         leave);
  census_max_over_subsets(lattice, add_table, leave, leave_max_over_subsets);
  const char *cgps[] = {DOUG_V_EMELY_CGP, VS_ANDY_CGP, NOAH_VS_PETER_CGP};
  for (size_t cgp_idx = 0; cgp_idx < sizeof(cgps) / sizeof(cgps[0]);
       cgp_idx++) {
    load_position_or_die(game, cgps[cgp_idx], (int)cgp_idx);
    uint8_t unseen[CENSUS_MAX_LETTERS];
    census_get_unseen_tally(game, unseen);
    for (uint32_t index = 0; index < size; index++) {
      play_scores[index] = 0;
    }
    census_play_scores_build(game, lattice, unseen, play_scores);
    const CensusApportionArgs args = {
        .lattice = lattice,
        .add_table = add_table,
        .play_scores = play_scores,
        .leave = leave,
        .leave_max_over_subsets = leave_max_over_subsets,
        .unseen_tally = unseen,
        .null_leave = false,
        .superset_sum = true,
        .scatter = true,
    };
    CensusSums serial;
    census_expected_best(&args, rack_best, &serial, 1);
    CensusSums threaded;
    census_expected_best(&args, rack_best, &threaded, 4);
    assert(serial.num == threaded.num);
    assert(serial.den == threaded.den);
    memset(sums, 0, sizeof(CensusSums) * size);
    census_apportion(&args, sums, rack_best);
    assert(fabs(serial.den - sums[0].den) <= 1e-9 * sums[0].den);
    assert(fabs(serial.num - sums[0].num) <= 1e-9 * fabs(sums[0].num));
  }
  free(sums);
  free(rack_best);
  free(play_scores);
  free(leave_max_over_subsets);
  free(leave);
  census_add_table_destroy(add_table);
  census_lattice_destroy(lattice);
  game_destroy(game);
  config_destroy(config);
}

typedef struct ClaimedBuildThread {
  const Game *game;
  const CensusLattice *lattice;
  const uint8_t *unseen_tally;
  Equity *play_scores;
  int second_tile_groups;
  bool opening_adjusted;
  _Atomic int *next_unit;
  uint64_t number_of_plays;
  cpthread_t cpthread_id;
} ClaimedBuildThread;

static void *claimed_build_thread(void *uncasted_thread) {
  ClaimedBuildThread *thread = (ClaimedBuildThread *)uncasted_thread;
  if (thread->opening_adjusted) {
    thread->number_of_plays = census_opening_build_claimed(
        thread->game, thread->lattice, thread->unseen_tally,
        thread->play_scores, thread->second_tile_groups, thread->next_unit);
    return NULL;
  }
  thread->number_of_plays = census_play_scores_build_claimed(
      thread->game, thread->lattice, thread->unseen_tally, thread->play_scores,
      thread->second_tile_groups, thread->next_unit, CENSUS_ALL_LANES);
  return NULL;
}

// Threads sharing a build's units and its play scores find every play of the
// serial build once: the play scores they leave are the serial build's, and
// their plays add up to its.
static void test_play_scores_claimed_units_match_serial(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp false");
  Game *game = config_game_create(config);
  const int num_letters = ld_get_size(game_get_ld(game));
  CensusLattice *lattice = create_lattice_or_die(num_letters, RACK_SIZE);
  const uint32_t size = census_lattice_get_size(lattice);
  Equity *serial = malloc_or_die(sizeof(Equity) * size);
  Equity *shared = malloc_or_die(sizeof(Equity) * size);
  const char *cgps[] = {EMPTY_CGP,     DOUG_V_EMELY_CGP,  VS_ANDY_CGP,
                        VS_FRENTZ_CGP, NOAH_VS_PETER_CGP, EMPTY_CGP};
  // up to one group for each letter, as an inference splits its builds
  const int groups[] = {1, 2, 8, num_letters};
  for (size_t cgp_idx = 0; cgp_idx < sizeof(cgps) / sizeof(cgps[0]);
       cgp_idx++) {
    load_position_or_die(game, cgps[cgp_idx], (int)cgp_idx);
    uint8_t unseen[CENSUS_MAX_LETTERS];
    census_get_unseen_tally(game, unseen);
    for (uint32_t index = 0; index < size; index++) {
      serial[index] = CENSUS_UNPLAYABLE;
    }
    const bool opening_adjusted = cgp_idx + 1 == sizeof(cgps) / sizeof(cgps[0]);
    _Atomic int serial_unit;
    atomic_init(&serial_unit, 0);
    const uint64_t serial_plays =
        opening_adjusted
            ? census_opening_build_claimed(game, lattice, unseen, serial, 1,
                                           &serial_unit)
            : census_play_scores_build(game, lattice, unseen, serial);
    for (size_t group_idx = 0; group_idx < sizeof(groups) / sizeof(groups[0]);
         group_idx++) {
      _Atomic int next_unit;
      atomic_init(&next_unit, 0);
      for (uint32_t index = 0; index < size; index++) {
        shared[index] = CENSUS_UNPLAYABLE;
      }
      ClaimedBuildThread threads[CLAIMED_BUILD_THREADS];
      for (int thread_idx = 0; thread_idx < CLAIMED_BUILD_THREADS;
           thread_idx++) {
        threads[thread_idx] = (ClaimedBuildThread){
            .game = game,
            .lattice = lattice,
            .unseen_tally = unseen,
            .play_scores = shared,
            .second_tile_groups = groups[group_idx],
            .opening_adjusted = opening_adjusted,
            .next_unit = &next_unit,
        };
        cpthread_create(&threads[thread_idx].cpthread_id, claimed_build_thread,
                        &threads[thread_idx]);
      }
      uint64_t plays = 0;
      for (int thread_idx = 0; thread_idx < CLAIMED_BUILD_THREADS;
           thread_idx++) {
        cpthread_join(threads[thread_idx].cpthread_id);
        plays += threads[thread_idx].number_of_plays;
      }
      assert(plays == serial_plays);
      for (uint32_t index = 0; index < size; index++) {
        assert(shared[index] == serial[index]);
      }
    }
  }
  free(shared);
  free(serial);
  census_lattice_destroy(lattice);
  game_destroy(game);
  config_destroy(config);
}

static void test_census_command(void) {
  char *tmp_dir = test_platform_make_temporary_directory("magpie_census_");
  char *lexica_dir = get_formatted_string("%s/lexica", tmp_dir);
  assert(cfile_mkdir(lexica_dir) == 0);
  char *set_cmd = get_formatted_string(
      "set -path %s:%s -lex CSW21_ab -ld english_ab -wmp false", tmp_dir,
      DEFAULT_TEST_DATA_PATH);
  Config *config = config_create_or_die(set_cmd);

  // 72 boards a generation cover each fill level of the window once.
  load_and_exec_config_or_die(config,
                              "census 2x72,80 ab_census_1 null -threads 1 "
                              "-seed 3");
  load_and_exec_config_or_die(config,
                              "census 2x72,80 ab_census_3 null -threads 3 "
                              "-seed 3");
  char *csv_1_filename = get_formatted_string("%s/ab_census_1.csv", lexica_dir);
  char *csv_3_filename = get_formatted_string("%s/ab_census_3.csv", lexica_dir);
  char *csv_1 = get_string_from_file_or_die(csv_1_filename);
  char *csv_3 = get_string_from_file_or_die(csv_3_filename);
  char *expected_csv =
      get_string_from_file_or_die("./test/fixtures/census_CSW21_ab.csv");
  assert_strings_equal(csv_1, csv_3);
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    assert_strings_equal(csv_1, expected_csv);
  }

  // The full racks' values come out the same on any number of threads, and
  // carry the hash of the leaves written with them. With no blank in the
  // distribution, the full racks of A and B are RACK_SIZE + 1.
  ErrorStack *table_error_stack = error_stack_create();
  RackValueTable *table_1 =
      rack_value_table_create(tmp_dir, "ab_census_1", false, table_error_stack);
  RackValueTable *table_3 =
      rack_value_table_create(tmp_dir, "ab_census_3", true, table_error_stack);
  KLV *table_klv = klv_create(tmp_dir, "ab_census_1", table_error_stack);
  assert(error_stack_is_empty(table_error_stack));
  assert(rack_value_table_get_number_of_valued_racks(table_1) == RACK_SIZE + 1);
  assert(rack_value_table_get_number_of_valued_racks(table_3) == RACK_SIZE + 1);
  assert(rack_value_table_get_klv_hash(table_1) == klv_get_hash(table_klv));
  assert(rack_value_table_get_klv_hash(table_3) == klv_get_hash(table_klv));
  bool any_nonzero = false;
  for (int number_of_as = 0; number_of_as <= RACK_SIZE; number_of_as++) {
    BitRack bit_rack = bit_rack_create_empty();
    for (int tile_idx = 0; tile_idx < RACK_SIZE; tile_idx++) {
      bit_rack_add_letter(&bit_rack, tile_idx < number_of_as ? 1 : 2);
    }
    Equity value_1 = 0;
    Equity value_3 = 0;
    const bool found_1 = rack_value_table_lookup(table_1, &bit_rack, &value_1);
    const bool found_3 = rack_value_table_lookup(table_3, &bit_rack, &value_3);
    assert(found_1);
    assert(found_3);
    assert(value_1 == value_3);
    any_nonzero = any_nonzero || value_1 != 0;
  }
  assert(any_nonzero);
  klv_destroy(table_klv);
  rack_value_table_destroy(table_3);
  rack_value_table_destroy(table_1);
  error_stack_destroy(table_error_stack);

  free(expected_csv);
  free(csv_3);
  free(csv_1);
  free(csv_3_filename);
  free(csv_1_filename);

  assert_config_exec_status(config, "census 0x5",
                            ERROR_STATUS_CENSUS_MALFORMED_RECIPE);
  assert_config_exec_status(config, "census 3x",
                            ERROR_STATUS_CENSUS_MALFORMED_RECIPE);
  assert_config_exec_status(config, "census 2,,4",
                            ERROR_STATUS_CENSUS_MALFORMED_RECIPE);
  assert_config_exec_status(config, "census 4x2y",
                            ERROR_STATUS_CENSUS_MALFORMED_RECIPE);
  assert_config_exec_status(config, "census 2 ab_census_x maybe",
                            ERROR_STATUS_CENSUS_MALFORMED_RECIPE);

  load_and_exec_config_or_die(
      config, "leaveblend ab_census_1 ab_census_1_gen_1 0.25 ab_blend");
  assert_config_exec_status(config,
                            "leaveblend ab_census_1 ab_census_1_gen_1 1.5 x",
                            ERROR_STATUS_LEAVE_BLEND_INVALID_WEIGHT);
  ErrorStack *error_stack = error_stack_create();
  const char *data_paths = config_get_data_paths(config);
  KLV *first = klv_create(data_paths, "ab_census_1", error_stack);
  KLV *second = klv_create(data_paths, "ab_census_1_gen_1", error_stack);
  KLV *blend = klv_create(data_paths, "ab_blend", error_stack);
  assert(error_stack_is_empty(error_stack));
  DictionaryWordList *leaves = dictionary_word_list_create();
  kwg_write_words(klv_get_kwg(first),
                  kwg_get_dawg_root_node_index(klv_get_kwg(first)), leaves,
                  NULL);
  // the leaves of 1 to RACK_SIZE - 1 tiles of A and B
  assert(dictionary_word_list_get_count(leaves) == 27);
  Rack leave;
  rack_set_dist_size_and_reset(&leave, 3);
  for (int leave_idx = 0; leave_idx < dictionary_word_list_get_count(leaves);
       leave_idx++) {
    const DictionaryWord *word =
        dictionary_word_list_get_word(leaves, leave_idx);
    rack_reset(&leave);
    for (int letter_idx = 0; letter_idx < dictionary_word_get_length(word);
         letter_idx++) {
      rack_add_letter(&leave, dictionary_word_get_word(word)[letter_idx]);
    }
    const double expected = 0.75 * (double)klv_get_leave_value(first, &leave) +
                            0.25 * (double)klv_get_leave_value(second, &leave);
    const double actual = (double)klv_get_leave_value(blend, &leave);
    assert(actual - expected <= 1.0 && expected - actual <= 1.0);
  }
  dictionary_word_list_destroy(leaves);
  klv_destroy(blend);
  klv_destroy(second);
  klv_destroy(first);
  error_stack_destroy(error_stack);

  config_destroy(config);
  free(set_cmd);
  free(lexica_dir);
  test_platform_remove_directory_tree(tmp_dir);
  free(tmp_dir);
}

// as the census derives a board's seed (census_mix64 in census_gen.c)
static uint64_t census_test_mix64(uint64_t value) {
  value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
  value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
  return value ^ (value >> 31);
}

// Leaves game at the census's board number 0 of a null-start run with the
// seed: the first game, played greedily by score, to stop with two racks'
// worth of tiles on the board or more, and a tile left for the bag.
static void play_first_census_board(Game *game, MoveList *move_list,
                                    uint64_t seed) {
  const int target = 2 * RACK_SIZE;
  const int high_tiles =
      ld_get_total_tiles(game_get_ld(game)) - 2 * RACK_SIZE - 1;
  const uint64_t base_seed = census_test_mix64(seed + census_test_mix64(0));
  for (uint64_t try_idx = 0; try_idx < 1000; try_idx++) {
    game_reset(game);
    game_seed(game, try_idx == 0 ? base_seed
                                 : census_test_mix64(base_seed + try_idx));
    draw_starting_racks(game);
    while (!game_over(game)) {
      const int fill = board_get_tiles_played(game_get_board(game));
      if (fill >= target) {
        if (fill <= high_tiles) {
          return;
        }
        break;
      }
      const MoveGenArgs move_gen_args = {
          .game = game,
          .move_list = move_list,
          .move_record_type = MOVE_RECORD_BEST,
          .move_sort_type = MOVE_SORT_SCORE,
          .override_kwg = NULL,
          .eq_margin_movegen = 0,
          .target_equity = EQUITY_MAX_VALUE,
      };
      generate_moves(&move_gen_args);
      play_move(move_list_get_move(move_list, 0), game, NULL);
    }
  }
  assert(false);
}

// The best score the rack of the tally has on the game's board, 0 if it has
// no play: what a one-board census from leaves of zero takes the rack's best
// equity to be.
static Equity best_score_of_rack(Game *game, MoveList *move_list,
                                 const uint8_t *rack_tally) {
  const int ld_size = ld_get_size(game_get_ld(game));
  Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  rack_reset(rack);
  for (int ml = 0; ml < ld_size; ml++) {
    for (int copy_idx = 0; copy_idx < rack_tally[ml]; copy_idx++) {
      rack_add_letter(rack, (MachineLetter)ml);
    }
  }
  const MoveGenArgs move_gen_args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_BEST,
      .move_sort_type = MOVE_SORT_SCORE,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&move_gen_args);
  const Move *best = move_list_get_move(move_list, 0);
  if (move_get_type(best) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return 0;
  }
  return move_get_score(best);
}

static BitRack bit_rack_of_tally(const uint8_t *rack_tally, int ld_size) {
  BitRack bit_rack = bit_rack_create_empty();
  for (int ml = 0; ml < ld_size; ml++) {
    for (int copy_idx = 0; copy_idx < rack_tally[ml]; copy_idx++) {
      bit_rack_add_letter(&bit_rack, (MachineLetter)ml);
    }
  }
  return bit_rack;
}

// The full racks' values of a one-board census from leaves of zero, against
// the move generator on that board, replayed here: every rack of the
// two-letter lexicon to the millipoint, baseline included.
static void test_rack_values_match_movegen_ab(void) {
  char *tmp_dir = test_platform_make_temporary_directory("magpie_census_");
  char *lexica_dir = get_formatted_string("%s/lexica", tmp_dir);
  assert(cfile_mkdir(lexica_dir) == 0);
  char *set_cmd = get_formatted_string(
      "set -path %s:%s -lex CSW21_ab -ld english_ab -wmp false", tmp_dir,
      DEFAULT_TEST_DATA_PATH);
  Config *config = config_create_or_die(set_cmd);
  ErrorStack *error_stack = error_stack_create();
  MoveList *move_list = move_list_create(1);
  for (uint64_t seed = 5; seed < 9; seed++) {
    char *census_cmd = get_formatted_string(
        "census 1 ab_one null -threads 2 -seed %lu", (unsigned long)seed);
    load_and_exec_config_or_die(config, census_cmd);
    free(census_cmd);
    RackValueTable *rvt =
        rack_value_table_create(tmp_dir, "ab_one", false, error_stack);
    assert(error_stack_is_empty(error_stack));

    Game *game = config_game_create(config);
    play_first_census_board(game, move_list, seed);
    uint8_t unseen[CENSUS_MAX_LETTERS];
    census_get_unseen_tally(game, unseen);
    assert(unseen[0] == 0);
    Equity best[RACK_SIZE + 1];
    double weighted_sum = 0.0;
    double weight_sum = 0.0;
    for (int number_of_as = 0; number_of_as <= RACK_SIZE; number_of_as++) {
      uint8_t rack_tally[CENSUS_MAX_LETTERS];
      memset(rack_tally, 0, sizeof(rack_tally));
      rack_tally[1] = (uint8_t)number_of_as;
      rack_tally[2] = (uint8_t)(RACK_SIZE - number_of_as);
      best[number_of_as] = best_score_of_rack(game, move_list, rack_tally);
      // the ways to draw the rack from the unseen tiles
      double weight = 1.0;
      for (int ml = 1; ml <= 2; ml++) {
        for (int copy_idx = 0; copy_idx < rack_tally[ml]; copy_idx++) {
          weight *= (double)(unseen[ml] - copy_idx) / (double)(copy_idx + 1);
        }
      }
      assert(weight > 0.0);
      weighted_sum += weight * (double)best[number_of_as];
      weight_sum += weight;
    }
    const double baseline = round(weighted_sum / weight_sum);
    bool values_differ = false;
    for (int number_of_as = 0; number_of_as <= RACK_SIZE; number_of_as++) {
      uint8_t rack_tally[CENSUS_MAX_LETTERS];
      memset(rack_tally, 0, sizeof(rack_tally));
      rack_tally[1] = (uint8_t)number_of_as;
      rack_tally[2] = (uint8_t)(RACK_SIZE - number_of_as);
      const BitRack bit_rack = bit_rack_of_tally(rack_tally, 3);
      Equity value = 0;
      const bool found = rack_value_table_lookup(rvt, &bit_rack, &value);
      assert(found);
      const double expected = (double)best[number_of_as] - baseline;
      assert(fabs((double)value - expected) <= 1.0);
      values_differ = values_differ || best[number_of_as] != best[0];
    }
    // a board on which every rack scores the same would check nothing
    assert(values_differ);
    game_destroy(game);
    rack_value_table_destroy(rvt);
  }
  move_list_destroy(move_list);
  error_stack_destroy(error_stack);
  config_destroy(config);
  free(set_cmd);
  free(lexica_dir);
  test_platform_remove_directory_tree(tmp_dir);
  free(tmp_dir);
}

// The same on a full lexicon, for racks drawn at random: the baseline is the
// same for every rack of a board, so two racks' values differ by what their
// best scores differ by. The table holds the racks the board's unseen tiles
// can deal and no others.
static void test_rack_values_match_movegen_csw(void) {
  char *tmp_dir = test_platform_make_temporary_directory("magpie_census_");
  char *lexica_dir = get_formatted_string("%s/lexica", tmp_dir);
  assert(cfile_mkdir(lexica_dir) == 0);
  char *set_cmd = get_formatted_string("set -path %s:%s -lex CSW21 -wmp false",
                                       tmp_dir, DEFAULT_TEST_DATA_PATH);
  Config *config = config_create_or_die(set_cmd);
  const uint64_t seed = 11;
  load_and_exec_config_or_die(config,
                              "census 1 csw_one null -threads 4 -seed 11");
  ErrorStack *error_stack = error_stack_create();
  RackValueTable *rvt =
      rack_value_table_create(tmp_dir, "csw_one", true, error_stack);
  KLV *klv = klv_create(tmp_dir, "csw_one", error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(rack_value_table_get_klv_hash(rvt) == klv_get_hash(klv));
  klv_destroy(klv);

  MoveList *move_list = move_list_create(1);
  Game *game = config_game_create(config);
  play_first_census_board(game, move_list, seed);
  const int ld_size = ld_get_size(game_get_ld(game));
  uint8_t unseen[CENSUS_MAX_LETTERS];
  census_get_unseen_tally(game, unseen);

  // the multisets of RACK_SIZE tiles within the unseen tally, letter by letter
  uint64_t ways[RACK_SIZE + 1];
  memset(ways, 0, sizeof(ways));
  ways[0] = 1;
  MachineLetter pool[200];
  int pool_size = 0;
  int scarce_letter = -1;
  for (int ml = 0; ml < ld_size; ml++) {
    for (int tiles = RACK_SIZE; tiles >= 1; tiles--) {
      for (int copies = 1; copies <= unseen[ml] && copies <= tiles; copies++) {
        ways[tiles] += ways[tiles - copies];
      }
    }
    for (int copy_idx = 0; copy_idx < unseen[ml]; copy_idx++) {
      pool[pool_size++] = (MachineLetter)ml;
    }
    if (unseen[ml] < RACK_SIZE) {
      scarce_letter = ml;
    }
  }
  assert(rack_value_table_get_number_of_valued_racks(rvt) == ways[RACK_SIZE]);

  // a rack with one copy more of a letter than is unseen has no value
  assert(scarce_letter >= 0);
  uint8_t undealt_tally[CENSUS_MAX_LETTERS];
  memset(undealt_tally, 0, sizeof(undealt_tally));
  undealt_tally[scarce_letter] = (uint8_t)(unseen[scarce_letter] + 1);
  for (int ml = 0; ml < ld_size; ml++) {
    if (ml != scarce_letter && unseen[ml] >= RACK_SIZE) {
      undealt_tally[ml] = (uint8_t)(RACK_SIZE - undealt_tally[scarce_letter]);
      break;
    }
  }
  const BitRack undealt = bit_rack_of_tally(undealt_tally, ld_size);
  Equity undealt_value = 0;
  const bool undealt_found =
      rack_value_table_lookup(rvt, &undealt, &undealt_value);
  assert(!undealt_found);

  XoshiroPRNG *prng = prng_create(17);
  Equity first_best = 0;
  Equity first_value = 0;
  int racks_differing = 0;
  for (int rack_idx = 0; rack_idx < 300; rack_idx++) {
    for (int draw_idx = 0; draw_idx < RACK_SIZE; draw_idx++) {
      const int pick = draw_idx + (int)prng_get_random_number(
                                      prng, (uint64_t)(pool_size - draw_idx));
      const MachineLetter swap = pool[draw_idx];
      pool[draw_idx] = pool[pick];
      pool[pick] = swap;
    }
    uint8_t rack_tally[CENSUS_MAX_LETTERS];
    memset(rack_tally, 0, sizeof(rack_tally));
    for (int draw_idx = 0; draw_idx < RACK_SIZE; draw_idx++) {
      rack_tally[pool[draw_idx]]++;
    }
    const Equity best = best_score_of_rack(game, move_list, rack_tally);
    const BitRack bit_rack = bit_rack_of_tally(rack_tally, ld_size);
    Equity value = 0;
    const bool found = rack_value_table_lookup(rvt, &bit_rack, &value);
    assert(found);
    if (rack_idx == 0) {
      first_best = best;
      first_value = value;
    }
    assert(abs((value - first_value) - (best - first_best)) <= 1);
    racks_differing += best != first_best ? 1 : 0;
  }
  assert(racks_differing > 200);
  prng_destroy(prng);
  game_destroy(game);
  move_list_destroy(move_list);
  rack_value_table_destroy(rvt);
  error_stack_destroy(error_stack);
  config_destroy(config);
  free(set_cmd);
  free(lexica_dir);
  test_platform_remove_directory_tree(tmp_dir);
  free(tmp_dir);
}

// With table, the census writes the full racks' values of the current leaves,
// as a census from those leaves finds them, with those leaves' hash and
// nothing else.
static void test_census_table_only(void) {
  char *tmp_dir = test_platform_make_temporary_directory("magpie_census_");
  char *lexica_dir = get_formatted_string("%s/lexica", tmp_dir);
  assert(cfile_mkdir(lexica_dir) == 0);
  char *set_cmd = get_formatted_string("set -path %s:%s -lex CSW21 -wmp false",
                                       tmp_dir, DEFAULT_TEST_DATA_PATH);
  Config *config = config_create_or_die(set_cmd);
  load_and_exec_config_or_die(config,
                              "census 2 csw_from leaves -threads 4 -seed 12");
  load_and_exec_config_or_die(config,
                              "census 2 csw_only table -threads 4 -seed 12");
  const uint64_t current_leaves_hash =
      klv_get_hash(player_get_klv(game_get_player(config_get_game(config), 0)));

  ErrorStack *error_stack = error_stack_create();
  RackValueTable *from_leaves =
      rack_value_table_create(tmp_dir, "csw_from", false, error_stack);
  RackValueTable *table_only =
      rack_value_table_create(tmp_dir, "csw_only", false, error_stack);
  KLV *written_leaves = klv_create(tmp_dir, "csw_from", error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(rack_value_table_get_klv_hash(from_leaves) ==
         klv_get_hash(written_leaves));
  assert(klv_get_hash(written_leaves) != current_leaves_hash);
  assert(rack_value_table_get_klv_hash(table_only) == current_leaves_hash);
  klv_destroy(written_leaves);

  // the same values, rack by rack
  const uint32_t number_of_valued_racks =
      rack_value_table_get_number_of_valued_racks(table_only);
  assert(number_of_valued_racks > 100000);
  assert(number_of_valued_racks ==
         rack_value_table_get_number_of_valued_racks(from_leaves));
  const LetterDistribution *ld = game_get_ld(config_get_game(config));
  const int ld_size = ld_get_size(ld);
  XoshiroPRNG *prng = prng_create(13);
  int racks_found = 0;
  for (int rack_idx = 0; rack_idx < 2000; rack_idx++) {
    uint8_t rack_tally[MAX_ALPHABET_SIZE] = {0};
    for (int tile_idx = 0; tile_idx < RACK_SIZE; tile_idx++) {
      MachineLetter ml = (MachineLetter)prng_get_random_number(prng, ld_size);
      while (rack_tally[ml] >= ld_get_dist(ld, ml)) {
        ml = (MachineLetter)prng_get_random_number(prng, ld_size);
      }
      rack_tally[ml]++;
    }
    const BitRack bit_rack = bit_rack_of_tally(rack_tally, ld_size);
    Equity from_value = 0;
    Equity only_value = 0;
    const bool from_found =
        rack_value_table_lookup(from_leaves, &bit_rack, &from_value);
    const bool only_found =
        rack_value_table_lookup(table_only, &bit_rack, &only_value);
    assert(from_found == only_found);
    if (from_found) {
      assert(from_value == only_value);
      racks_found++;
    }
  }
  assert(racks_found > 200);
  prng_destroy(prng);
  rack_value_table_destroy(table_only);
  rack_value_table_destroy(from_leaves);

  error_stack_destroy(error_stack);

  // the table and nothing beside it
  const char *written[] = {"csw_only.rvt", "csw_from.klv2",
                           "csw_from_gen_1.klv2", "csw_from.csv"};
  const char *not_written[] = {"csw_only.klv2", "csw_only_gen_1.klv2",
                               "csw_only.csv"};
  for (size_t file_idx = 0; file_idx < sizeof(written) / sizeof(written[0]);
       file_idx++) {
    char *filename =
        get_formatted_string("%s/%s", lexica_dir, written[file_idx]);
    assert(cfile_access(filename, CFILE_ACCESS_EXISTS));
    free(filename);
  }
  for (size_t file_idx = 0;
       file_idx < sizeof(not_written) / sizeof(not_written[0]); file_idx++) {
    char *filename =
        get_formatted_string("%s/%s", lexica_dir, not_written[file_idx]);
    assert(!cfile_access(filename, CFILE_ACCESS_EXISTS));
    free(filename);
  }

  // one generation only
  assert_config_exec_status(config, "census 2x2 csw_two table",
                            ERROR_STATUS_CENSUS_MALFORMED_RECIPE);
  assert_config_exec_status(config, "census 2,2 csw_two table",
                            ERROR_STATUS_CENSUS_MALFORMED_RECIPE);

  config_destroy(config);
  free(set_cmd);
  free(lexica_dir);
  test_platform_remove_directory_tree(tmp_dir);
  free(tmp_dir);
}

void test_census(void) {
  test_lattice_ranks_round_trip();
  test_add_table();
  test_apportion_matches_naive();
  test_blank_variants_match_naive();
  test_play_scores_match_movegen();
  test_play_scores_claimed_units_match_serial();
  test_leaves_from_klv();
  test_expected_best_matches_apportion();
  test_census_command();
  test_rack_values_match_movegen_ab();
  test_rack_values_match_movegen_csw();
  test_census_table_only();
}
