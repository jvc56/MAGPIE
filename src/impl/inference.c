#include "inference.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/ctime.h"
#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/inference_defs.h"
#include "../def/klv_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/alias_method.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/cube.h"
#include "../ent/cube_strategy.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/inference_args.h"
#include "../ent/inference_carry.h"
#include "../ent/inference_cube.h"
#include "../ent/inference_loss_model.h"
#include "../ent/inference_results.h"
#include "../ent/inference_temperatures.h"
#include "../ent/klv.h"
#include "../ent/kwg.h"
#include "../ent/leave_rack.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/static_eval.h"
#include "../ent/stats.h"
#include "../ent/thread_control.h"
#include "../ent/validated_move.h"
#include "../str/inference_string.h"
#include "../str/rack_string.h"
#include "../util/io_util.h"
#include "../util/math_util.h"
#include "../util/string_util.h"
#include "census.h"
#include "census_opening.h"
#include "census_play_scores.h"
#include "cube_player.h"
#include "gameplay.h"
#include "inference_steer.h"
#include "move_gen.h"
#include "move_gen_base.h"
#include "rack_draw.h"
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// What the target did with the doubling cube, as far as it says something of
// their rack: whether they doubled before the play, and that they accepted a
// double on the turn before.
typedef struct InferenceCubeEvidence {
  bool goes_by_double;
  bool goes_by_accept;
  InferenceCubeModel double_model;
  InferenceCubeModel accept_model;
  // For accept_model, the census play scores of the board the double was made
  // on.
  const Equity *accept_census_play_scores;
} InferenceCubeEvidence;

typedef struct Inference {
  // KLV used to evaluate leaves to determine
  // which moves are top equity. This should be
  // the KLV of the target.
  const KLV *klv;
  ThreadControl *thread_control;
  // The move's budget, from the thread that started the inference: the
  // worker charges it and stops when it is spent (gen_set_movegen_budget).
  MovegenBudget *movegen_budget;

  // The following fields are owned by this struct.

  int ld_size;
  int leave_list_capacity;
  // Target player index in the game
  int target_index;
  // Target player score
  Equity target_score;
  // Opening placement adjustment for the target move, or 0 when not applicable
  Equity target_placement_adjustment;
  // Number of tiles played by the target
  int target_tiles_played;
  // Number of tiles exchanged by the target
  int target_number_of_tiles_exchanged;
  // Maximum equity loss the target can
  // lose while still being considered
  // the top move.
  Equity equity_margin;
  Equity temperature;
  bool use_infer_cutoff_optimization;
  // Every worker walks every possible leave in the same order;
  // current_rack_index is the position of the walk. A worker evaluates only
  // the leaves at the claim_size positions from claimed_rack_index, which it
  // has claimed from shared_next_rack_index, which hands each position to
  // exactly one worker. A claim of more than one position saves the workers'
  // contention for the counter when each leave is quick to evaluate.
  uint64_t current_rack_index;
  uint64_t claimed_rack_index;
  uint64_t claim_size;
  int num_threads;
  int print_interval;
  // When the walk must stop, or 0 for never, and whether it was cut short, by
  // that or by the end of its movegen budget.
  int64_t deadline_ns;
  bool out_of_time;
  _Atomic uint64_t *shared_next_rack_index;
  cpthread_t cpthread_id;
  // Rack containing just the unknown leave, which is
  // the tiles on the target's rack unseen to
  // the observer making the inference.
  Rack *current_target_leave;
  // Rack containing just the exchange, which is
  // the tiles the target put back into the bag which
  // are unseen to the observer making the inference.
  Rack *current_target_exchanged;
  // For an exchange of N tiles: the tiles kept by the best exchange of N
  // tiles from the rack being evaluated (see get_best_exchange_equity).
  Rack *best_exchange_leave;
  // Rack containing the leave and the other tiles
  // which the observer may know about (for example, due
  // to a lost challenge, coffee housing, or accidental flash).
  Rack *current_target_rack;
  // The bag represented by a rack for convenience
  Rack *bag_as_rack;
  // MoveList used by the inference to generate moves
  MoveList *move_list;
  // Game used by the inference to generate moves
  Game *game;
  InferenceResults *results;
  // The board's census play scores (see census_play_scores_build), owned by
  // the context and only read by the workers, or NULL when each rack's best
  // move comes from a move generation.
  const CensusLattice *census_lattice;
  const Equity *census_play_scores;
  // The KLV's leave values by lattice rank (census_leaves_from_klv), owned by
  // the context, when census_play_scores is set.
  const Equity *census_leave_values;
  // Carry-over (see inference_carry.h), set for each inference by
  // inference_ctx_set_carry. carry_in is the target's table from their last
  // inferred play, which kept carry_in_tiles_kept tiles, or NULL; carry_out is
  // the table this inference writes, or NULL.
  const InferenceCarrySlot *carry_in;
  int carry_in_tiles_kept;
  double carry_in_floor;
  InferenceCarrySlot *carry_out;
  // Sim steering (see inference_steer.h): the model that gives each rack its
  // loss, owned by the context and set for each inference by
  // inference_ctx_set_loss_model, or NULL for the static loss.
  const InferenceLossModel *loss_model;
  // What the target did with the doubling cube, owned by the context and set
  // for each inference by inference_ctx_set_cube_evidence, or NULL when it
  // says nothing or the inference does not use it.
  const InferenceCubeEvidence *cube_evidence;
} Inference;

struct InferenceCtx {
  // Whether the inference ran out of time (InferenceArgs.time_limit_seconds).
  bool out_of_time;
  Game *game;
  int num_workers;
  Inference **worker_inferences;
  _Atomic uint64_t shared_next_rack_index;
  Stat **leave_stats;
  Stat **exchanged_stats;
  Stat **rack_stats;
  // The census play scores' lattice and buffers, kept between inferences so
  // that they are allocated once; the workers point at them while an
  // inference uses them.
  CensusLattice *census_lattice;
  // The play scores, which every worker's thread builds into.
  Equity *census_play_scores;
  // The leave values by lattice rank of census_leave_klv, as it was when they
  // were read, which the next inference of that KLV reuses.
  Equity *census_leave_values;
  const KLV *census_leave_klv;
  uint64_t census_leave_klv_instance_id;
  uint64_t census_leave_klv_mutation_counter;
  // The model of the inference being run, when it is steered; allocated at
  // the first steered inference.
  InferenceLossModel *loss_model;
  // The workers' cube_evidence, when they have any.
  InferenceCubeEvidence cube_evidence;
  // The position the target accepted a double in, and the census play scores
  // of its board; made at the first inference that uses them.
  Game *accept_game;
  Equity *accept_census_play_scores;
};

void inference_destroy(Inference *inference) {
  if (!inference) {
    return;
  }
  rack_destroy(inference->current_target_leave);
  rack_destroy(inference->current_target_exchanged);
  rack_destroy(inference->best_exchange_leave);
  rack_destroy(inference->bag_as_rack);
  move_list_destroy(inference->move_list);
  inference_results_destroy(inference->results);
  game_destroy(inference->game);
  free(inference);
}

uint64_t get_number_of_draws_for_rack(const Rack *bag_as_rack,
                                      const Rack *rack) {
  uint64_t number_of_ways = 1;
  for (int i = 0; i < rack_get_dist_size(rack); i++) {
    if (rack_get_letter(rack, i) > 0) {
      number_of_ways *=
          choose(rack_get_letter(bag_as_rack, i) + rack_get_letter(rack, i),
                 rack_get_letter(rack, i));
    }
  }
  return number_of_ways;
}

void increment_subtotals_for_results(const Rack *rack,
                                     InferenceResults *results,
                                     inference_stat_t inference_stat_type,
                                     uint64_t number_of_draws_for_leave) {
  for (int i = 0; i < rack_get_dist_size(rack); i++) {
    if (rack_get_letter(rack, i) > 0) {
      inference_results_add_to_letter_subtotal(
          results, inference_stat_type, i, rack_get_letter(rack, i),
          INFERENCE_SUBTOTAL_DRAW, number_of_draws_for_leave);
      inference_results_add_to_letter_subtotal(results, inference_stat_type, i,
                                               rack_get_letter(rack, i),
                                               INFERENCE_SUBTOTAL_LEAVE, 1);
    }
  }
}

void record_valid_leave(const Rack *rack, InferenceResults *results,
                        inference_stat_t inference_stat_type,
                        double current_leave_value,
                        uint64_t number_of_draws_for_leave) {
  stat_push(inference_results_get_equity_values(results, inference_stat_type),
            current_leave_value, number_of_draws_for_leave);
  increment_subtotals_for_results(rack, results, inference_stat_type,
                                  number_of_draws_for_leave);
}

static void record_valid_leave_weighted(const Rack *rack,
                                        InferenceResults *results,
                                        inference_stat_t stat_type,
                                        double leave_value, uint64_t draws,
                                        double weight) {
  stat_push_weighted(inference_results_get_equity_values(results, stat_type),
                     leave_value, draws, weight);
  increment_subtotals_for_results(rack, results, stat_type, draws);
  for (int ml = 0; ml < rack_get_dist_size(rack); ml++) {
    const int count = rack_get_letter(rack, ml);
    if (count > 0) {
      inference_results_add_to_letter_weight_subtotal(results, stat_type, ml,
                                                      count, weight);
    }
  }
}

// Finds the best leave of exactly keep_size tiles drawn from the target's
// full rack (current_target_leave): the highest KLV value, the first found in
// this enumeration order on ties. Enumerates each multiset of tiles once.
// node_index and word_index locate the leave so far in the KLV, which each
// letter added walks one step further, as gen_look_up_leaves does.
static void find_best_exchange_leave(const Inference *inference, Rack *leave,
                                     int start_ml, int remaining,
                                     uint32_t node_index, uint32_t word_index,
                                     Equity *best_value) {
  if (remaining == 0) {
    Equity value = 0;
    if (word_index != KLV_UNFOUND_INDEX) {
      value = klv_get_indexed_leave_value(inference->klv, word_index - 1);
    }
    if (value > *best_value) {
      *best_value = value;
      rack_copy(inference->best_exchange_leave, leave);
    }
    return;
  }
  for (int ml = start_ml; ml < inference->ld_size; ml++) {
    if (rack_get_letter(leave, ml) <
        rack_get_letter(inference->current_target_leave, ml)) {
      uint32_t sibling_word_index;
      const uint32_t sibling_node_index =
          increment_node_to_ml(inference->klv, node_index, word_index,
                               &sibling_word_index, (MachineLetter)ml);
      uint32_t child_word_index;
      const uint32_t child_node_index =
          follow_arc(inference->klv, sibling_node_index, sibling_word_index,
                     &child_word_index);
      rack_add_letter(leave, ml);
      find_best_exchange_leave(inference, leave, ml, remaining - 1,
                               child_node_index, child_word_index, best_value);
      rack_take_letter(leave, ml);
    }
  }
}

// Writes the distinct letters of a rack of at most RACK_SIZE tiles, in
// increasing order, and their counts, and returns how many there are. Every
// letter is written and only those on the rack are kept, without a branch on
// each, so letters and counts hold RACK_SIZE + 1.
static int census_distinct_letters(const Rack *rack, int ld_size,
                                   MachineLetter *letters, uint8_t *counts) {
  int number_of_letters = 0;
  for (int ml = 0; ml < ld_size; ml++) {
    const int count = rack_get_letter(rack, ml);
    letters[number_of_letters] = (MachineLetter)ml;
    counts[number_of_letters] = (uint8_t)count;
    number_of_letters += count > 0;
  }
  return number_of_letters;
}

// klv_get_leave_value of the rack, from the census leave values when the
// inference has them.
static Equity inference_get_leave_value(const Inference *inference,
                                        const Rack *rack) {
  if (inference->census_leave_values == NULL) {
    return klv_get_leave_value(inference->klv, rack);
  }
  const CensusLattice *lattice = inference->census_lattice;
  int remaining = rack_get_total_letters(rack);
  uint32_t terms = 0;
  for (int ml = 0; ml < inference->ld_size; ml++) {
    const int count = rack_get_letter(rack, ml);
    terms +=
        census_lattice_rank_term(lattice, (MachineLetter)ml, remaining, count);
    remaining -= count;
  }
  return inference
      ->census_leave_values[census_lattice_get_size_start(
                                lattice, rack_get_total_letters(rack)) +
                            terms];
}

// find_best_exchange_leave from the census leave values, in the same order:
// letter letter_idx of the rack's distinct letters keeps from as many copies
// as it can down to none, the letters before it chosen in chosen, and
// remaining tiles still to keep. terms sums the rank terms of the letters
// chosen, which the rank of a leave of keep_size tiles takes in increasing
// order of its letters.
static void census_find_best_exchange_leave(
    const Inference *inference, const MachineLetter *letters,
    const uint8_t *counts, int number_of_letters, int keep_size, int letter_idx,
    int remaining, uint32_t terms, uint8_t *chosen, uint8_t *best_chosen,
    Equity *best_value) {
  const CensusLattice *lattice = inference->census_lattice;
  if (remaining == 0) {
    const Equity value =
        inference->census_leave_values[census_lattice_get_size_start(
                                           lattice, keep_size) +
                                       terms];
    if (value > *best_value) {
      *best_value = value;
      for (int chosen_idx = 0; chosen_idx < number_of_letters; chosen_idx++) {
        best_chosen[chosen_idx] =
            chosen_idx < letter_idx ? chosen[chosen_idx] : 0;
      }
    }
    return;
  }
  if (letter_idx == number_of_letters) {
    return;
  }
  const int most =
      counts[letter_idx] < remaining ? counts[letter_idx] : remaining;
  for (int kept_count = most; kept_count >= 0; kept_count--) {
    chosen[letter_idx] = (uint8_t)kept_count;
    census_find_best_exchange_leave(
        inference, letters, counts, number_of_letters, keep_size,
        letter_idx + 1, remaining - kept_count,
        terms + census_lattice_rank_term(lattice, letters[letter_idx],
                                         remaining, kept_count),
        chosen, best_chosen, best_value);
  }
}

// The equity of the target's exchange of target_number_of_tiles_exchanged
// tiles that keeps best_exchange_leave, worth leave_value, computed the way
// move generation computes it: an exchange leaves the bag as it is, so it
// gets no pre-endgame adjustment.
static Equity get_exchange_equity(const Inference *inference,
                                  Equity leave_value) {
  const Game *game = inference->game;
  return static_eval_get_nonopening_move_equity(
      game_get_ld(game), inference->best_exchange_leave,
      player_get_rack(game_get_player(game, 1 - inference->target_index)),
      bag_get_letters(game_get_bag(game)), 0, leave_value, 0);
}

// Sets best_exchange_leave to the tiles the target keeps in its best exchange
// of target_number_of_tiles_exchanged tiles and returns that exchange's
// equity.
static Equity get_best_exchange_equity(const Inference *inference) {
  const int keep_size = RACK_SIZE - inference->target_number_of_tiles_exchanged;
  Rack leave;
  rack_set_dist_size_and_reset(&leave, inference->ld_size);
  Equity best_value = EQUITY_MIN_VALUE;
  if (inference->census_leave_values != NULL) {
    MachineLetter letters[RACK_SIZE + 1];
    uint8_t counts[RACK_SIZE + 1];
    const int number_of_letters = census_distinct_letters(
        inference->current_target_leave, inference->ld_size, letters, counts);
    uint8_t chosen[RACK_SIZE];
    uint8_t best_chosen[RACK_SIZE] = {0};
    census_find_best_exchange_leave(inference, letters, counts,
                                    number_of_letters, keep_size, 0, keep_size,
                                    0, chosen, best_chosen, &best_value);
    rack_reset(inference->best_exchange_leave);
    for (int letter_idx = 0; letter_idx < number_of_letters; letter_idx++) {
      rack_add_letters(inference->best_exchange_leave, letters[letter_idx],
                       best_chosen[letter_idx]);
    }
  } else {
    find_best_exchange_leave(
        inference, &leave, 0, keep_size,
        kwg_get_dawg_root_node_index(klv_get_kwg(inference->klv)), 0,
        &best_value);
  }
  return get_exchange_equity(inference, best_value);
}

// The equity of the best move of the target's full rack, as
// get_top_equity_move_for_inferences finds it, from the census play scores
// instead of a move generation. Once it finds a move above the cutoff, it
// returns that move's equity instead.
//
// It values every split of the rack into the tiles a move uses and the tiles
// it keeps (census_rack_splits, in its order) the way generate_moves values
// the move it stands for: a play of the used tiles, at the best score the
// census found for them, and an exchange of them when exchanges are legal.
//
// play_scores are the census play scores of the board, number_of_tiles_in_bag
// is the game's, and add_exchange is whether exchanges are legal.
//
// strategy_rack, unless it is NULL, is set to what the cube strategy sees of
// the rack (see cube_player_get_strategy_rack), if there is a tile in the bag.
// On an empty board, the score in it includes the opening placement
// adjustment.
static inline __attribute__((always_inline)) Equity
search_census_splits(const Inference *inference, const Equity *play_scores,
                     int number_of_tiles_in_bag, bool add_exchange,
                     Equity cutoff, CubeStrategyRack *strategy_rack) {
  const Game *game = inference->game;
  const LetterDistribution *ld = game_get_ld(game);
  const CensusLattice *lattice = inference->census_lattice;
  MachineLetter letters[RACK_SIZE + 1];
  uint8_t counts[RACK_SIZE + 1];
  const int number_of_letters = census_distinct_letters(
      inference->current_target_rack, inference->ld_size, letters, counts);
  const Rack *opp_rack =
      player_get_rack(game_get_player(game, 1 - inference->target_index));
  // The tiles kept, which only the endgame adjustment reads.
  Rack kept;
  rack_set_dist_size_and_reset(&kept, inference->ld_size);
  CensusRackSplitter splitter;
  census_rack_splitter_init(&splitter, lattice, letters, counts,
                            number_of_letters);
  uint32_t played_indexes[INFERENCE_CENSUS_SPLIT_BATCH];
  uint32_t kept_indexes[INFERENCE_CENSUS_SPLIT_BATCH];
  uint8_t tiles_played[INFERENCE_CENSUS_SPLIT_BATCH];
  uint8_t kept_counts[INFERENCE_CENSUS_SPLIT_BATCH][RACK_SIZE] = {{0}};
  Equity best_equity = EQUITY_PASS_VALUE;
  // Of the best move so far, only for strategy_rack.
  Equity best_score = 0;
  Equity best_leave_value = EQUITY_PASS_VALUE;
  bool best_is_bingo = false;
  while (true) {
    const int number_of_splits = census_rack_splitter_next(
        &splitter, INFERENCE_CENSUS_SPLIT_BATCH, played_indexes, kept_indexes,
        tiles_played, number_of_tiles_in_bag == 0 ? kept_counts : NULL);
    if (number_of_splits == 0) {
      if (strategy_rack != NULL) {
        const bool is_pass = best_equity == EQUITY_PASS_VALUE;
        *strategy_rack = (CubeStrategyRack){
            .score = equity_to_double(best_score),
            .leave_value = is_pass ? CUBE_STRATEGY_PASS_LEAVE_VALUE
                                   : equity_to_double(best_leave_value),
            .is_bingo = best_is_bingo,
            .num_blanks = rack_get_letter(inference->current_target_rack,
                                          BLANK_MACHINE_LETTER)};
      }
      return best_equity;
    }
    for (int split_idx = 0; split_idx < number_of_splits; split_idx++) {
      if (number_of_tiles_in_bag == 0) {
        rack_reset(&kept);
        for (int letter_idx = 0; letter_idx < number_of_letters; letter_idx++) {
          rack_add_letters(&kept, letters[letter_idx],
                           kept_counts[split_idx][letter_idx]);
        }
      }
      const Equity leave_value =
          inference->census_leave_values[kept_indexes[split_idx]];
      const Equity play_score = play_scores[played_indexes[split_idx]];
      // Whether the tiles make a play is as good as random, so the play is
      // valued either way and dropped by a select, not a branch.
      const Equity play_equity = static_eval_get_nonopening_move_equity(
          ld, &kept, opp_rack, number_of_tiles_in_bag, play_score, leave_value,
          0);
      // Of two moves with the same equity, move generation prefers the one
      // with the higher score.
      if (strategy_rack != NULL && play_score != CENSUS_UNPLAYABLE &&
          (play_equity > best_equity ||
           (play_equity == best_equity && play_score > best_score))) {
        best_score = play_score;
        best_leave_value = leave_value;
        best_is_bingo = tiles_played[split_idx] == RACK_SIZE;
      }
      best_equity = play_score != CENSUS_UNPLAYABLE && play_equity > best_equity
                        ? play_equity
                        : best_equity;
      if (add_exchange) {
        const Equity exchange_equity = static_eval_get_nonopening_move_equity(
            ld, &kept, opp_rack, number_of_tiles_in_bag, 0, leave_value, 0);
        if (strategy_rack != NULL && exchange_equity > best_equity) {
          best_score = 0;
          best_leave_value = leave_value;
          best_is_bingo = false;
        }
        best_equity =
            exchange_equity > best_equity ? exchange_equity : best_equity;
      }
      if (best_equity > cutoff) {
        return best_equity;
      }
    }
  }
}

// Whether the target can exchange, by the same test as
// gen_look_up_leaves_and_record_exchanges.
static bool inference_can_exchange(const Inference *inference) {
  const Game *game = inference->game;
  return bag_get_letters(game_get_bag(game)) +
             rack_get_total_letters(player_get_rack(
                 game_get_player(game, 1 - inference->target_index))) >=
         RACK_SIZE * 2;
}

static Equity get_top_equity_from_census(const Inference *inference,
                                         Equity cutoff) {
  return search_census_splits(inference, inference->census_play_scores,
                              bag_get_letters(game_get_bag(inference->game)),
                              inference_can_exchange(inference), cutoff, NULL);
}

// Also sets strategy_rack, if the equity is not above the cutoff.
static Equity
get_top_equity_and_strategy_rack_from_census(const Inference *inference,
                                             Equity cutoff,
                                             CubeStrategyRack *strategy_rack) {
  return search_census_splits(inference, inference->census_play_scores,
                              bag_get_letters(game_get_bag(inference->game)),
                              inference_can_exchange(inference), cutoff,
                              strategy_rack);
}

// How likely the rack being evaluated makes it that the target accepted the
// double they were offered a turn before their play, with the same rack.
static double inference_get_accept_likelihood(const Inference *inference) {
  const InferenceCubeEvidence *cube_evidence = inference->cube_evidence;
  const int bag_letters = cube_evidence->accept_model.bag_letters;
  CubeStrategyRack strategy_rack = {0};
  search_census_splits(inference, cube_evidence->accept_census_play_scores,
                       bag_letters, bag_letters >= RACK_SIZE, EQUITY_MAX_VALUE,
                       &strategy_rack);
  return inference_cube_model_get_likelihood(&cube_evidence->accept_model,
                                             &strategy_rack);
}

// How likely the rack being evaluated makes what the target did with the
// doubling cube. strategy_rack is what the cube strategy sees of it on the
// play's own board.
static double
inference_get_cube_likelihood(const Inference *inference,
                              const CubeStrategyRack *strategy_rack) {
  const InferenceCubeEvidence *cube_evidence = inference->cube_evidence;
  double likelihood = 1.0;
  if (cube_evidence->goes_by_double) {
    likelihood = inference_cube_model_get_likelihood(
        &cube_evidence->double_model, strategy_rack);
  }
  if (cube_evidence->goes_by_accept) {
    likelihood *= inference_get_accept_likelihood(inference);
  }
  return likelihood;
}

// The carry-over weight of the rack being evaluated: the target's table from
// their last inferred play at the tiles kept then, averaged over every way to
// choose which of this rack's tiles those were, plus the floor.
static double inference_get_carry_weight(const Inference *inference) {
  const Rack *rack = inference->current_target_rack;
  const int number_of_tiles = rack_get_total_letters(rack);
  const int tiles_kept = inference->carry_in_tiles_kept;
  if (tiles_kept <= 0 || number_of_tiles > (RACK_SIZE) ||
      number_of_tiles < tiles_kept ||
      number_of_tiles >= INFERENCE_CARRY_CHOICE_BITS) {
    return 1.0;
  }
  MachineLetter tiles[RACK_SIZE] = {0};
  int tile_count = 0;
  for (int ml = 0; ml < inference->ld_size; ml++) {
    for (int copy_idx = 0; copy_idx < rack_get_letter(rack, ml); copy_idx++) {
      tiles[tile_count++] = (MachineLetter)ml;
    }
  }
  Rack kept;
  double sum = 0;
  int number_of_choices = 0;
  // Every choice of tiles_kept of the rack's tiles, as the set bits of
  // choice, from the lowest such number to the highest (Gosper's hack).
  const uint32_t choice_limit = (uint32_t)1 << number_of_tiles;
  uint32_t choice = ((uint32_t)1 << tiles_kept) - 1;
  while (choice < choice_limit) {
    rack_set_dist_size_and_reset(&kept, inference->ld_size);
    for (int tile_idx = 0; tile_idx < number_of_tiles; tile_idx++) {
      if ((choice >> tile_idx) & 1) {
        rack_add_letter(&kept, tiles[tile_idx]);
      }
    }
    const uint32_t leave_index = klv_get_word_index(inference->klv, &kept);
    if (leave_index != KLV_UNFOUND_INDEX) {
      sum += inference_carry_slot_load(&inference->carry_in[leave_index]);
    }
    number_of_choices++;
    const uint32_t lowest_bit = choice & (~choice + 1);
    const uint32_t ripple = choice + lowest_bit;
    choice = (((ripple ^ choice) >> 2) / lowest_bit) | ripple;
  }
  return sum / number_of_choices + inference->carry_in_floor;
}

// The number of ways to draw the tiles kept from the tiles the target's rack
// was drawn from. bag_as_rack lacks the tiles of the rack being evaluated,
// which for an exchange include the tiles thrown back, so they are counted
// back in: the tiles kept were drawn from a pool that held them too.
static uint64_t inference_get_carry_draws(const Inference *inference,
                                          const Rack *kept) {
  uint64_t number_of_draws = 1;
  for (int ml = 0; ml < inference->ld_size; ml++) {
    const int number_kept = rack_get_letter(kept, ml);
    if (number_kept > 0) {
      number_of_draws *=
          choose(rack_get_letter(inference->bag_as_rack, ml) +
                     rack_get_letter(inference->current_target_leave, ml),
                 number_kept);
    }
  }
  return number_of_draws;
}

// Adds to the table for the target's next turn what this rack says about the
// tiles kept: its weight over the ways to draw them.
static void inference_record_carry(const Inference *inference, const Rack *kept,
                                   double weight) {
  if (rack_is_empty(kept) || rack_get_total_letters(kept) >= (RACK_SIZE)) {
    return;
  }
  const uint32_t leave_index = klv_get_word_index(inference->klv, kept);
  if (leave_index == KLV_UNFOUND_INDEX) {
    return;
  }
  const uint64_t number_of_draws = inference_get_carry_draws(inference, kept);
  if (number_of_draws > 0) {
    inference_carry_slot_add(&inference->carry_out[leave_index],
                             (float)(weight / (double)number_of_draws));
  }
}

// The equity of the best move of the target's full rack, and what the cube
// strategy sees of the rack. Once it finds a move above the cutoff, it returns
// that move's equity instead and leaves strategy_rack undefined.
static Equity
get_top_equity_and_strategy_rack(const Inference *inference, Equity cutoff,
                                 CubeStrategyRack *strategy_rack) {
  if (inference->census_play_scores != NULL) {
    return get_top_equity_and_strategy_rack_from_census(inference, cutoff,
                                                        strategy_rack);
  }
  // Without an anchor cutoff, which may drop the best move if it is below the
  // observed one, as after a phony.
  const Move *top_move = get_top_equity_move_for_inferences(
      inference->game, inference->move_list, cutoff, EQUITY_MAX_VALUE);
  const Equity top_equity = move_get_equity(top_move);
  if (top_equity <= cutoff) {
    *strategy_rack = cube_player_get_strategy_rack(
        inference->klv, inference->current_target_rack, top_move);
  }
  return top_equity;
}

// A rack is consistent with the target's move when no move beats it by more
// than the equity margin. For a tile placement the move's equity is its
// score plus the leave value. For an exchange of N tiles it is the best
// exchange of N tiles that rack can make, and the leave and exchanged tiles
// recorded for the rack come from that exchange: the rack's alias method item
// holds both, so a sample of the leave comes with the tiles thrown back.
// Exchanges of other sizes are ordinary moves under this rule.
void evaluate_possible_leave(Inference *inference) {
  const Equity current_leave_value =
      inference_get_leave_value(inference, inference->current_target_leave);
  const bool is_exchange = inference->target_number_of_tiles_exchanged > 0;

  Equity observed_equity;
  if (is_exchange) {
    observed_equity = get_best_exchange_equity(inference);
  } else {
    const Game *game = inference->game;
    observed_equity =
        static_eval_get_nonopening_move_equity(
            game_get_ld(game), inference->current_target_leave,
            player_get_rack(game_get_player(game, 1 - inference->target_index)),
            bag_get_letters(game_get_bag(game)), inference->target_score,
            current_leave_value, 0) +
        inference->target_placement_adjustment;
  }
  const Equity target_equity_cutoff =
      observed_equity + inference->equity_margin;
  // Empty-bag racks are always admitted, so their posterior needs a full
  // search.
  const bool use_cutoff =
      inference->use_infer_cutoff_optimization &&
      !(inference->temperature > 0 && rack_is_empty(inference->bag_as_rack));
  // Accepted racks need the best equity above the observed play, even when
  // that equity is below the admission cutoff.
  const Equity anchor_cutoff =
      inference->temperature > 0 ? observed_equity : target_equity_cutoff;
  // Census exhausts every split for an admitted rack, so softmax receives
  // its exact best equity. Rejected racks can stop at the admission cutoff.
  Equity top_equity;
  // What the cube strategy sees of the rack: set only for an inference with
  // cube evidence, and if the rack is admitted.
  CubeStrategyRack strategy_rack;
  if (inference->cube_evidence != NULL) {
    top_equity = get_top_equity_and_strategy_rack(
        inference, use_cutoff ? target_equity_cutoff : EQUITY_MAX_VALUE,
        &strategy_rack);
  } else if (inference->census_play_scores != NULL) {
    top_equity = get_top_equity_from_census(
        inference, use_cutoff ? target_equity_cutoff : EQUITY_MAX_VALUE);
  } else {
    top_equity = move_get_equity(get_top_equity_move_for_inferences(
        inference->game, inference->move_list,
        use_cutoff ? target_equity_cutoff : EQUITY_MAX_VALUE,
        use_cutoff ? anchor_cutoff : EQUITY_MAX_VALUE));
  }

  const bool recordable = target_equity_cutoff >= top_equity ||
                          rack_is_empty(inference->bag_as_rack);
  if (!recordable) {
    return;
  }

  const uint64_t number_of_draws_for_leave = get_number_of_draws_for_rack(
      inference->bag_as_rack, inference->current_target_leave);
  if (inference->temperature > 0) {
    double loss = fmax(0.0, (double)top_equity - observed_equity);
    // Only a steered inference has a model, so one that is not pays for this
    // test alone.
    if (inference->loss_model != NULL) {
      loss = inference_loss_model_get_loss(
                 inference->loss_model, inference->current_target_leave,
                 inference->ld_size, loss / (double)EQUITY_RESOLUTION) *
             (double)EQUITY_RESOLUTION;
    }
    double weight =
        (double)number_of_draws_for_leave * exp(-loss / inference->temperature);
    // The target decided what to do with the cube by this rack. The carry-over
    // records the weight, so it carries this too.
    if (inference->cube_evidence != NULL) {
      weight *= inference_get_cube_likelihood(inference, &strategy_rack);
    }
    // An inference that carries over always writes a table, so one that
    // does not pays for this test alone.
    if (inference->carry_out != NULL) {
      if (inference->carry_in != NULL) {
        weight *= inference_get_carry_weight(inference);
      }
      inference_record_carry(inference,
                             is_exchange ? inference->best_exchange_leave
                                         : inference->current_target_leave,
                             weight);
    }
    if (is_exchange) {
      record_valid_leave_weighted(inference->current_target_leave,
                                  inference->results, INFERENCE_TYPE_RACK,
                                  equity_to_double(current_leave_value),
                                  number_of_draws_for_leave, weight);
      const Rack *best_exchange_leave = inference->best_exchange_leave;
      rack_copy(inference->current_target_exchanged,
                inference->current_target_leave);
      rack_subtract_using_floor_zero(inference->current_target_exchanged,
                                     best_exchange_leave);
      record_valid_leave_weighted(best_exchange_leave, inference->results,
                                  INFERENCE_TYPE_LEAVE,
                                  equity_to_double(inference_get_leave_value(
                                      inference, best_exchange_leave)),
                                  number_of_draws_for_leave, weight);
      record_valid_leave_weighted(
          inference->current_target_exchanged, inference->results,
          INFERENCE_TYPE_EXCHANGED,
          equity_to_double(inference_get_leave_value(
              inference, inference->current_target_exchanged)),
          number_of_draws_for_leave, weight);
      LeaveRackList *lrl =
          inference_results_get_leave_rack_list(inference->results);
      if (lrl) {
        leave_rack_list_insert_weighted_rack(
            best_exchange_leave, inference->current_target_exchanged,
            (int)number_of_draws_for_leave,
            inference_get_leave_value(inference, best_exchange_leave), weight,
            lrl);
      }
      alias_method_add_weighted_exchange(
          inference_results_get_alias_method(inference->results),
          best_exchange_leave, inference->current_target_exchanged,
          (int)number_of_draws_for_leave, weight);
      rack_reset(inference->current_target_exchanged);
    } else {
      record_valid_leave_weighted(inference->current_target_leave,
                                  inference->results, INFERENCE_TYPE_LEAVE,
                                  equity_to_double(current_leave_value),
                                  number_of_draws_for_leave, weight);
      alias_method_add_weighted_rack(
          inference_results_get_alias_method(inference->results),
          inference->current_target_leave, (int)number_of_draws_for_leave,
          weight);
      LeaveRackList *lrl =
          inference_results_get_leave_rack_list(inference->results);
      if (lrl) {
        leave_rack_list_insert_weighted_rack(
            inference->current_target_leave, NULL,
            (int)number_of_draws_for_leave, current_leave_value, weight, lrl);
      }
    }
    return;
  }
  if (is_exchange) {
    record_valid_leave(inference->current_target_leave, inference->results,
                       INFERENCE_TYPE_RACK,
                       equity_to_double(current_leave_value),
                       number_of_draws_for_leave);
    const Rack *best_exchange_leave = inference->best_exchange_leave;
    rack_copy(inference->current_target_exchanged,
              inference->current_target_leave);
    rack_subtract_using_floor_zero(inference->current_target_exchanged,
                                   best_exchange_leave);
    record_valid_leave(best_exchange_leave, inference->results,
                       INFERENCE_TYPE_LEAVE,
                       equity_to_double(inference_get_leave_value(
                           inference, best_exchange_leave)),
                       number_of_draws_for_leave);
    record_valid_leave(inference->current_target_exchanged, inference->results,
                       INFERENCE_TYPE_EXCHANGED,
                       equity_to_double(inference_get_leave_value(
                           inference, inference->current_target_exchanged)),
                       number_of_draws_for_leave);
    LeaveRackList *lrl =
        inference_results_get_leave_rack_list(inference->results);
    if (lrl) {
      leave_rack_list_insert_rack(
          best_exchange_leave, inference->current_target_exchanged,
          (int)number_of_draws_for_leave,
          inference_get_leave_value(inference, best_exchange_leave), lrl);
    }
    alias_method_add_exchange(
        inference_results_get_alias_method(inference->results),
        best_exchange_leave, inference->current_target_exchanged,
        (int)number_of_draws_for_leave);
    rack_reset(inference->current_target_exchanged);
  } else {
    record_valid_leave(inference->current_target_leave, inference->results,
                       INFERENCE_TYPE_LEAVE,
                       equity_to_double(current_leave_value),
                       number_of_draws_for_leave);
    alias_method_add_rack(
        inference_results_get_alias_method(inference->results),
        inference->current_target_leave, (int)number_of_draws_for_leave);
    LeaveRackList *lrl =
        inference_results_get_leave_rack_list(inference->results);
    if (lrl) {
      leave_rack_list_insert_rack(inference->current_target_leave, NULL,
                                  (int)number_of_draws_for_leave,
                                  current_leave_value, lrl);
    }
  }
}

void increment_letter_for_inference(Inference *inference,
                                    MachineLetter letter) {
  rack_take_letter(inference->bag_as_rack, letter);
  rack_add_letter(inference->current_target_rack, letter);
  rack_add_letter(inference->current_target_leave, letter);
}

void decrement_letter_for_inference(Inference *inference,
                                    MachineLetter letter) {
  rack_add_letter(inference->bag_as_rack, letter);
  rack_take_letter(inference->current_target_rack, letter);
  rack_take_letter(inference->current_target_leave, letter);
}

void complete_inference_setup(Inference *inference, const InferenceArgs *args) {
  // This will return the inference->current_target_rack to the bag.
  return_rack_to_bag(inference->game, 0);
  return_rack_to_bag(inference->game, 1);

  Rack temp_target_rack;
  rack_set_dist_size_and_reset(&temp_target_rack, inference->ld_size);

  rack_union(&temp_target_rack, args->target_played_tiles);
  rack_union(&temp_target_rack, args->target_known_rack);

  bool success = draw_rack_from_bag(inference->game, args->target_index,
                                    &temp_target_rack);
  if (!success) {
    const LetterDistribution *ld = game_get_ld(inference->game);
    StringBuilder *sb = string_builder_create();
    string_builder_add_string(sb, "failed to draw combined (");
    string_builder_add_rack(sb, &temp_target_rack, ld, false);
    string_builder_add_string(sb, ") inferred player played letters (");
    string_builder_add_rack(sb, args->target_played_tiles, ld, false);
    string_builder_add_string(sb, ") and inferred player known rack (");
    string_builder_add_rack(sb, args->target_known_rack, ld, false);
    string_builder_add_string(sb, ") from the bag");
    char *err_msg = string_builder_dump_and_destroy(sb, NULL);
    log_fatal("%s", err_msg);
    free(err_msg);
  }

  success = draw_rack_from_bag(inference->game, 1 - args->target_index,
                               args->nontarget_known_rack);

  if (!success) {
    const LetterDistribution *ld = game_get_ld(inference->game);
    StringBuilder *sb = string_builder_create();
    string_builder_add_string(sb, "failed to draw nontarget player rack (");
    string_builder_add_rack(sb, args->nontarget_known_rack, ld, false);
    string_builder_add_string(sb, ") from the bag");
    char *err_msg = string_builder_dump_and_destroy(sb, NULL);
    log_fatal("%s", err_msg);
    free(err_msg);
  }

  // Add the letters that are known to have been kept on the rack
  // for their target inferred play.
  rack_copy(inference->current_target_leave, args->target_known_rack);
  rack_subtract_using_floor_zero(inference->current_target_leave,
                                 args->target_played_tiles);

  // Set the bag_as_rack to the bag
  Bag *bag = game_get_bag(inference->game);
  int bag_letters_array[MAX_ALPHABET_SIZE];
  memset(bag_letters_array, 0, sizeof(bag_letters_array));
  bag_increment_unseen_count(bag, bag_letters_array);
  for (int i = 0; i < MAX_ALPHABET_SIZE; i++) {
    rack_add_letters(inference->bag_as_rack, i, bag_letters_array[i]);
  }

  // MoveGen reads only the count of tiles in game->bag (not their identities)
  // and checks bag_get_letters(bag) + rack_get_total_letters(&opponent_rack) >=
  // 2 * RACK_SIZE for exchange legality, which counts the opponent's tiles
  // that are not on its rack as bag tiles. After drawing temp_target_rack and
  // nontarget_known_rack, total_unseen_count is the number of tiles unseen to
  // the observer: the target's full rack, the real bag and the unknown tiles
  // of the nontarget's rack. Leave in game->bag all of them but the target's
  // rack, so that the bag is empty only when the real bag and the nontarget's
  // unknown tiles are, and the exchange test above passes only when the real
  // bag holds at least RACK_SIZE tiles.
  const int target_known_and_played =
      rack_get_total_letters(inference->current_target_rack);
  const int current_bag_count = bag_get_letters(bag);
  const int total_unseen_count = target_known_and_played + current_bag_count;
  const int target_bag_count =
      total_unseen_count > RACK_SIZE ? total_unseen_count - RACK_SIZE : 0;
  for (int draw_idx = current_bag_count; draw_idx > target_bag_count;
       draw_idx--) {
    bag_draw_random_letter(bag, args->target_index);
  }
  for (int add_idx = current_bag_count; add_idx < target_bag_count; add_idx++) {
    bag_add_letter(bag, BLANK_MACHINE_LETTER, args->target_index);
  }

  inference->target_tiles_played =
      rack_get_total_letters(args->target_played_tiles);
  inference->target_placement_adjustment = 0;
  const Board *board = game_get_board(inference->game);
  if (args->target_num_exch == 0 && args->target_move != NULL &&
      move_get_type(args->target_move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
      board_get_tiles_played(board) == 0) {
    Equity word_penalties[2 * BOARD_DIM];
    Equity letter_penalties[2 * BOARD_DIM];
    board_copy_opening_penalties(board, word_penalties, letter_penalties);
    inference->target_placement_adjustment =
        placement_adjustment(game_get_ld(inference->game), args->target_move,
                             word_penalties, letter_penalties, 0);
  }
}

// Inference leaves pre-endgame adjustments out, as it did before they were
// loadable: the equities it computes itself (the target's move, the census
// plays and the best exchange) pass none, so the moves it generates must get
// none either. The same goes for the pool shift. Copying a game brings both
// back, so every copy into the inference's game must clear them again.
static void clear_equity_adjustments(const Game *game) {
  for (int player_index = 0; player_index < 2; player_index++) {
    player_set_peg_adjust(game_get_player(game, player_index), NULL);
    player_set_pool_shift(game_get_player(game, player_index), NULL, 0);
  }
}

// The inferring player's (the one that is not the target's) temperatures by
// bag, or NULL.
static const InferenceTemperatures *
inference_get_temperatures(const InferenceArgs *args) {
  if (args->target_index < 0 || args->target_index > 1) {
    return NULL;
  }
  return args->temperatures[1 - args->target_index];
}

// The temperature of an inference of the target's play from game, the
// position before it: the inferring player's table's for the real bag when
// that player has one, otherwise the args' temperature (0 is a hard margin).
static Equity inference_get_temperature(const Game *game,
                                        const InferenceArgs *args) {
  const InferenceTemperatures *temperatures = inference_get_temperatures(args);
  if (temperatures == NULL) {
    return args->temperature;
  }
  return inference_temperatures_get(temperatures, game_get_real_bag_size(game),
                                    args->target_num_exch > 0);
}

// The admission margin: with a table, softmax weighs every rack, so the
// margin is effectively unlimited; otherwise the args' margin.
static Equity inference_get_equity_margin(const InferenceArgs *args) {
  if (inference_get_temperatures(args) == NULL) {
    return args->equity_margin;
  }
  return int_to_equity(INFERENCE_TEMPERATURES_EQUITY_MARGIN);
}

Inference *inference_create(const Game *game, const InferenceArgs *args,
                            const InferenceResults *results) {
  Inference *inference = malloc_or_die(sizeof(Inference));
  inference->game = game_duplicate(game);
  clear_equity_adjustments(inference->game);
  inference->move_list = move_list_create(1);
  inference->klv =
      player_get_klv(game_get_player(inference->game, args->target_index));

  inference->ld_size = ld_get_size(game_get_ld(inference->game));
  inference->leave_list_capacity = args->leave_list_capacity;
  inference->target_index = args->target_index;
  inference->target_score = args->target_score;
  inference->target_number_of_tiles_exchanged = args->target_num_exch;
  inference->equity_margin = inference_get_equity_margin(args);
  inference->temperature = inference_get_temperature(game, args);
  // Disable cutoff optimization for exchanges with large leaves
  // as benchmarks show it hurts performance for small exchanges
  const int leave_size = RACK_SIZE - args->target_num_exch;
  const bool is_small_exchange =
      args->target_num_exch > 0 &&
      leave_size >= INFERENCE_CUTOFF_MIN_EXCHANGE_LEAVE_SIZE;
  inference->use_infer_cutoff_optimization =
      args->use_inference_cutoff_optimization && !is_small_exchange;
  inference->current_rack_index = 0;

  inference->current_target_leave = rack_create(inference->ld_size);
  inference->current_target_exchanged = rack_create(inference->ld_size);
  inference->best_exchange_leave = rack_create(inference->ld_size);
  inference->current_target_rack =
      player_get_rack(game_get_player(inference->game, args->target_index));
  inference->bag_as_rack = rack_create(inference->ld_size);

  inference->census_lattice = NULL;
  inference->census_play_scores = NULL;
  inference->census_leave_values = NULL;
  inference->carry_in = NULL;
  inference->carry_in_tiles_kept = 0;
  inference->carry_in_floor = 0;
  inference->carry_out = NULL;
  inference->loss_model = NULL;
  inference->cube_evidence = NULL;
  inference->claim_size = 1;
  inference->results =
      inference_results_create(inference_results_get_alias_method(results));
  inference_results_reset(inference->results, inference->leave_list_capacity,
                          inference->ld_size);

  // Multithreading
  inference->num_threads = args->num_threads;
  inference->print_interval = args->print_interval;
  inference->thread_control = args->thread_control;
  complete_inference_setup(inference, args);

  return inference;
}

void inference_reset(Inference *inference, const Game *game,
                     const InferenceArgs *args) {
  // Only update fields that will change between
  // inferences that happen in autoplay simming.
  game_copy(inference->game, game);
  clear_equity_adjustments(inference->game);

  inference->target_index = args->target_index;
  // The target may have changed, and the players may value leaves differently.
  inference->klv =
      player_get_klv(game_get_player(inference->game, args->target_index));
  inference->target_score = args->target_score;
  inference->target_number_of_tiles_exchanged = args->target_num_exch;
  inference->equity_margin = inference_get_equity_margin(args);
  inference->temperature = inference_get_temperature(game, args);
  // Disable cutoff optimization for exchanges with large leaves
  const int leave_size = RACK_SIZE - args->target_num_exch;
  const bool is_small_exchange =
      args->target_num_exch > 0 &&
      leave_size >= INFERENCE_CUTOFF_MIN_EXCHANGE_LEAVE_SIZE;
  inference->use_infer_cutoff_optimization =
      args->use_inference_cutoff_optimization && !is_small_exchange;
  inference->current_rack_index = 0;

  rack_reset(inference->current_target_leave);
  rack_reset(inference->current_target_exchanged);
  inference->current_target_rack = player_get_rack(
      game_get_player(inference->game, inference->target_index));
  rack_reset(inference->bag_as_rack);

  inference_results_reset(inference->results, inference->leave_list_capacity,
                          inference->ld_size);

  // A caller may make a thread control for each inference.
  inference->thread_control = args->thread_control;
  complete_inference_setup(inference, args);
}

void add_inference_results(InferenceResults *inference_results_to_add,
                           InferenceResults *inference_results_to_update) {
  inference_results_add_subtotals(inference_results_to_add,
                                  inference_results_to_update);
  LeaveRackList *lrl_to_add =
      inference_results_get_leave_rack_list(inference_results_to_add);
  if (!lrl_to_add) {
    // This means that lrl_to_update is also necessarily NULL, so no leave racks
    // to add.
    return;
  }
  LeaveRackList *lrl_to_update =
      inference_results_get_leave_rack_list(inference_results_to_update);

  while (leave_rack_list_get_count(lrl_to_add) > 0) {
    const LeaveRack *leave_rack_to_add = leave_rack_list_pop_rack(lrl_to_add);
    leave_rack_list_insert_leave_rack(leave_rack_to_add, lrl_to_update);
  }
}

bool should_print_info(const Inference *inference) {
  return inference->print_interval > 0 && inference->current_rack_index > 0 &&
         inference->current_rack_index % inference->print_interval == 0;
}

// Claims the next claim_size unclaimed positions of the walk. The positions
// are handed out in increasing order, so the claim is never behind the
// claiming worker.
static void claim_next_racks(Inference *inference) {
  inference->claimed_rack_index =
      atomic_fetch_add_explicit(inference->shared_next_rack_index,
                                inference->claim_size, memory_order_relaxed);
}

void iterate_through_all_possible_leaves(Inference *inference,
                                         int tiles_to_infer, int start_letter) {
  if (thread_control_get_status(inference->thread_control) ==
          THREAD_CONTROL_STATUS_USER_INTERRUPT ||
      inference->out_of_time) {
    return;
  }
  // Out of move generations with some of the walk to go: cut short, as by the
  // clock. The walk goes in letter order, so what it has is no fair sample.
  if (gen_movegen_budget_spent()) {
    inference->out_of_time = true;
    return;
  }
  if (tiles_to_infer == 0) {
    if (inference->current_rack_index >= inference->claimed_rack_index) {
      if (inference->deadline_ns > 0 &&
          ctimer_monotonic_ns() >= inference->deadline_ns) {
        inference->out_of_time = true;
        return;
      }
      evaluate_possible_leave(inference);
      if (should_print_info(inference)) {
        print_ucgi_inference_current_rack(inference->current_rack_index,
                                          inference->thread_control);
      }
      if (inference->current_rack_index + 1 ==
          inference->claimed_rack_index + inference->claim_size) {
        // A pause holds the worker between claims; it holds no lock here.
        (void)thread_control_search_checkpoint(inference->thread_control);
        claim_next_racks(inference);
      }
    }
    inference->current_rack_index++;
    return;
  }
  for (int letter = start_letter; letter < inference->ld_size; letter++) {
    if (rack_get_letter(inference->bag_as_rack, letter) > 0) {
      increment_letter_for_inference(inference, letter);
      iterate_through_all_possible_leaves(inference, tiles_to_infer - 1,
                                          letter);
      decrement_letter_for_inference(inference, letter);
    }
  }
}

void *infer_worker(void *uncasted_inference) {
  Inference *inference = (Inference *)uncasted_inference;
  (void)gen_set_movegen_budget(inference->movegen_budget);
  claim_next_racks(inference);
  iterate_through_all_possible_leaves(
      inference,
      (RACK_SIZE)-rack_get_total_letters(inference->current_target_rack),
      BLANK_MACHINE_LETTER);
  (void)gen_set_movegen_budget(NULL);
  thread_control_worker_leave(inference->thread_control);
  return NULL;
}

void set_shared_variables_for_inference(
    Inference *inference, _Atomic uint64_t *shared_next_rack_index) {
  inference->shared_next_rack_index = shared_next_rack_index;
}

void infer_manager(InferenceCtx *ctx, InferenceResults *results) {
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    ctx->worker_inferences[thread_index]->movegen_budget =
        gen_get_movegen_budget();
    // Counted before it starts, so a pause never sees it missing.
    thread_control_worker_enter(
        ctx->worker_inferences[thread_index]->thread_control);
    cpthread_create(&ctx->worker_inferences[thread_index]->cpthread_id,
                    infer_worker, ctx->worker_inferences[thread_index]);
  }

  const bool tiles_were_exchanged =
      ctx->worker_inferences[0]->target_number_of_tiles_exchanged > 0;

  ThreadControl *thread_control = ctx->worker_inferences[0]->thread_control;
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    thread_control_park(thread_control);
    cpthread_join(ctx->worker_inferences[thread_index]->cpthread_id);
    thread_control_unpark(thread_control);
    InferenceResults *worker_results =
        ctx->worker_inferences[thread_index]->results;
    add_inference_results(worker_results, results);
    ctx->leave_stats[thread_index] = inference_results_get_equity_values(
        worker_results, INFERENCE_TYPE_LEAVE);
    if (tiles_were_exchanged) {
      ctx->exchanged_stats[thread_index] = inference_results_get_equity_values(
          worker_results, INFERENCE_TYPE_EXCHANGED);
      ctx->rack_stats[thread_index] = inference_results_get_equity_values(
          worker_results, INFERENCE_TYPE_RACK);
    }
  }

  stats_combine(
      ctx->leave_stats, ctx->num_workers,
      inference_results_get_equity_values(results, INFERENCE_TYPE_LEAVE));
  if (tiles_were_exchanged) {
    stats_combine(
        ctx->exchanged_stats, ctx->num_workers,
        inference_results_get_equity_values(results, INFERENCE_TYPE_EXCHANGED));
    stats_combine(
        ctx->rack_stats, ctx->num_workers,
        inference_results_get_equity_values(results, INFERENCE_TYPE_RACK));
  }
}

void verify_inference_args(const InferenceArgs *args, const Game *game_dup,
                           ErrorStack *error_stack) {
  const Bag *bag = game_get_bag(game_dup);
  int bag_letter_counts[MAX_ALPHABET_SIZE];
  memset(bag_letter_counts, 0, sizeof(bag_letter_counts));
  bag_increment_unseen_count(bag, bag_letter_counts);

  const int ld_size = ld_get_size(game_get_ld(game_dup));

  // Add the current player racks to the bag letter counts
  const Rack *player0_rack = player_get_rack(game_get_player(game_dup, 0));
  const Rack *player1_rack = player_get_rack(game_get_player(game_dup, 1));
  for (int i = 0; i < ld_size; i++) {
    bag_letter_counts[i] +=
        rack_get_letter(player0_rack, i) + rack_get_letter(player1_rack, i);
  }

  Rack temp_target_rack;
  rack_set_dist_size_and_reset(&temp_target_rack, ld_size);

  rack_union(&temp_target_rack, args->target_played_tiles);
  rack_union(&temp_target_rack, args->target_known_rack);

  if (rack_get_total_letters(&temp_target_rack) > (RACK_SIZE)) {
    const LetterDistribution *ld = game_get_ld(game_dup);
    StringBuilder *sb = string_builder_create();
    string_builder_add_string(sb, "inferred player rack (");
    string_builder_add_rack(sb, &temp_target_rack, ld, false);
    string_builder_add_string(sb,
                              ") derived from the union of played letters (");
    string_builder_add_rack(sb, args->target_played_tiles, ld, false);
    string_builder_add_string(sb, ") and known letters (");
    string_builder_add_rack(sb, args->target_known_rack, ld, false);
    string_builder_add_string(sb,
                              ") is greater than the maximum rack size of ");
    string_builder_add_int(sb, RACK_SIZE);
    error_stack_push(error_stack, ERROR_STATUS_INFERENCE_RACK_OVERFLOW,
                     string_builder_dump_and_destroy(sb, NULL));
    return;
  }

  for (int i = 0; i < ld_size; i++) {
    bag_letter_counts[i] -= rack_get_letter(&temp_target_rack, i);
    if (bag_letter_counts[i] < 0) {
      StringBuilder *sb = string_builder_create();
      string_builder_add_string(sb, "inferred player played letters (");
      string_builder_add_rack(sb, &temp_target_rack, game_get_ld(game_dup),
                              false);
      string_builder_add_string(sb, ") not available in the bag");
      error_stack_push(error_stack,
                       ERROR_STATUS_INFERENCE_TARGET_LETTERS_NOT_IN_BAG,
                       string_builder_dump_and_destroy(sb, NULL));
      return;
    }
  }

  // This is the total number of letters that are unseen from the nontarget's
  // perspective. We start with the total tiles in the bag and on both players'
  // racks, then subtract the letters known to be on the nontarget's rack.
  // After the loop below, this value equals: bag tiles + all tiles on the
  // target's rack + any unknown tiles on the nontarget's rack.
  int total_unseen_count = bag_get_letters(bag) +
                           rack_get_total_letters(player0_rack) +
                           rack_get_total_letters(player1_rack);
  for (int i = 0; i < ld_size; i++) {
    const int num_letter_i_on_nontarget_rack =
        rack_get_letter(args->nontarget_known_rack, i);
    bag_letter_counts[i] -= num_letter_i_on_nontarget_rack;
    if (bag_letter_counts[i] < 0) {
      StringBuilder *sb = string_builder_create();
      string_builder_add_string(sb, "noninferred player rack letters (");
      string_builder_add_rack(sb, args->nontarget_known_rack,
                              game_get_ld(game_dup), false);
      string_builder_add_string(sb, ") not available in the bag");
      char *err_msg = string_builder_dump_and_destroy(sb, NULL);
      log_fatal("%s", err_msg);
      free(err_msg);
      return;
    }
    total_unseen_count -= num_letter_i_on_nontarget_rack;
  }

  // The zero-played-and-zero-exchanged (pass) case is handled by the caller
  // (infer_with_initialized_ctx) before verify_inference_args is ever
  // reached, so it can't occur here.
  const int num_played_letters =
      rack_get_total_letters(args->target_played_tiles);

  if (num_played_letters != 0 && args->target_num_exch != 0) {
    error_stack_push(error_stack, ERROR_STATUS_INFERENCE_BOTH_PLAY_AND_EXCHANGE,
                     string_duplicate("cannot infer when both a tile placement "
                                      "and exchange move are specified"));
    return;
  }

  // The unseen tiles are the target's rack, the bag and the tiles of the
  // nontarget's rack that are not known, so with both racks full the bag holds
  // the unseen and known nontarget tiles less 2 * RACK_SIZE.
  const int real_bag_count =
      total_unseen_count + rack_get_total_letters(args->nontarget_known_rack) -
      2 * (RACK_SIZE);
  if (args->target_num_exch != 0 && real_bag_count < (RACK_SIZE)) {
    error_stack_push(
        error_stack, ERROR_STATUS_INFERENCE_EXCHANGE_NOT_ALLOWED,
        get_formatted_string("cannot infer an exchange where there are fewer "
                             "than %d tiles in the bag",
                             RACK_SIZE));
    return;
  }

  if (args->target_num_exch != 0 && args->target_score != 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_INFERENCE_EXCHANGE_SCORE_NOT_ZERO,
        string_duplicate("cannot infer an exchange with a nonzero score"));
    return;
  }

  if (num_played_letters > (RACK_SIZE)) {
    error_stack_push(
        error_stack, ERROR_STATUS_INFERENCE_RACK_OVERFLOW,
        get_formatted_string("inferred player played more tiles (%d) "
                             "than can fit in a rack (%d)",
                             num_played_letters, RACK_SIZE));
    return;
  }
}

void inference_get_cube_action(const GameHistory *game_history, int event_index,
                               InferenceCubeAction *cube_action) {
  *cube_action = (InferenceCubeAction){0};
  if (game_history_get_cube_match(game_history)->target != CUBE_MATCH_OFF) {
    // The model of these decisions is of playing for points.
    return;
  }
  const GameEvent *event = game_history_get_event(game_history, event_index);
  const int player_index = game_event_get_player_index(event);
  Cube cube;
  if (!game_history_get_cube_before_event(game_history, event_index, &cube)) {
    return;
  }
  if (cube_get_double_status(&cube, player_index) == CUBE_DOUBLE_ALLOWED) {
    cube_action->could_double = true;
    cube_action->doubled = game_event_get_began_with_double(event);
    cube_action->is_redouble = cube.holder_index != CUBE_NO_PLAYER;
  }
  // The rack is as old as the player's last turn.
  for (int prior_idx = event_index - 1; prior_idx >= 0; prior_idx--) {
    const GameEvent *prior_event =
        game_history_get_event(game_history, prior_idx);
    if (game_event_get_player_index(prior_event) == player_index) {
      return;
    }
    if (game_event_get_began_with_double(prior_event) &&
        game_history_get_cube_before_event(game_history, prior_idx, &cube)) {
      cube_action->accepted = true;
      cube_action->accepted_redouble = cube.holder_index != CUBE_NO_PLAYER;
      cube_action->accepted_event_index = prior_idx;
      return;
    }
  }
}

// Sets the args to infer the move of the game history's event at
// most_recent_move_event_index, and plays game_dup up to that move. With
// use_game_nontarget_rack, a nontarget known rack that is empty is taken
// from game_dup as it comes in, which must then be the position the
// nontarget player moves from next.
static void populate_inference_args_with_game_event(
    InferenceArgs *args, Game *game_dup, int most_recent_move_event_index,
    bool use_game_nontarget_rack, ErrorStack *error_stack) {
  GameHistory *game_history = args->game_history;
  const GameEvent *target_move_event =
      game_history_get_event(game_history, most_recent_move_event_index);
  const ValidatedMoves *last_move = game_event_get_vms(target_move_event);
  const Move *move = validated_moves_get_move(last_move, 0);
  const int move_tiles_length = move_get_tiles_length(move);
  rack_reset(args->target_played_tiles);
  for (int i = 0; i < move_tiles_length; i++) {
    if (move_get_tile(move, i) != PLAYED_THROUGH_MARKER) {
      if (get_is_blanked(move_get_tile(move, i))) {
        rack_add_letter(args->target_played_tiles, BLANK_MACHINE_LETTER);
      } else {
        rack_add_letter(args->target_played_tiles, move_get_tile(move, i));
      }
    }
  }
  args->target_index = game_event_get_player_index(target_move_event);
  // The board's score, which the plays the rack could have made are scored
  // by, rather than a recorded score that differs from it.
  args->target_score = move_get_score(move);
  args->target_num_exch = 0;
  args->target_move =
      (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) ? move : NULL;
  if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    args->target_num_exch = move_get_tiles_played(move);
    rack_reset(args->target_played_tiles);
  }
  // Only overwrite nontarget_known_rack from the replayed game state if the
  // caller has not already provided one. Callers such as analyze pre-set this
  // to the current player's actual GCG rack so that inference only considers
  // leaves whose tiles are genuinely available in the simulation bag. If we
  // always overwrote it here, we would copy the nontarget player's rack from
  // the replayed game_dup, which is empty (their tiles are in the bag at the
  // replayed state), allowing inference to enumerate racks that include tiles
  // already held by the current player — causing fatal draw failures when
  // simulation later tries to draw those tiles from the bag.
  if (use_game_nontarget_rack && rack_is_empty(args->nontarget_known_rack)) {
    rack_copy(
        args->nontarget_known_rack,
        player_get_rack(game_get_player(game_dup, 1 - args->target_index)));
  }
  if (rack_is_empty(args->target_known_rack)) {
    for (int i = most_recent_move_event_index - 1; i >= 0; i--) {
      GameEvent *event = game_history_get_event(game_history, i);
      if (game_event_get_player_index(event) == args->target_index) {
        rack_copy(args->target_known_rack,
                  game_event_get_after_event_player_off_turn_rack(event));
        break;
      }
    }
  }

  // An earlier play the carry-over needs has its own cube action, and not the
  // one of the args it was copied from.
  args->cube_action = (InferenceCubeAction){0};
  if (args->cube_trust > 0.0) {
    inference_get_cube_action(game_history, most_recent_move_event_index,
                              &args->cube_action);
  }

  // This will play all of the events right up to but not including the target
  // move event
  game_play_n_events(game_history, game_dup, most_recent_move_event_index,
                     false, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
}

void populate_inference_args_with_game_history(InferenceArgs *args,
                                               Game *game_dup,
                                               ErrorStack *error_stack) {
  const int most_recent_move_event_index =
      game_history_get_most_recent_move_event_index(args->game_history);
  if (most_recent_move_event_index < 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_INFERENCE_EMPTY_GAME_HISTORY,
        get_formatted_string(
            "cannot infer the previous play for an empty game history"));
    return;
  }
  populate_inference_args_with_game_event(
      args, game_dup, most_recent_move_event_index, true, error_stack);
}

// ***************************
// Inference Context functions
// ***************************

InferenceCtx *inference_ctx_create(int num_threads) {
  InferenceCtx *ctx = calloc_or_die(1, sizeof(InferenceCtx));
  ctx->num_workers = num_threads;
  ctx->worker_inferences = calloc_or_die(ctx->num_workers, sizeof(Inference *));
  return ctx;
}

void inference_ctx_set_game(InferenceCtx *ctx, const Game *game) {
  if (ctx->game) {
    game_copy(ctx->game, game);
  } else {
    ctx->game = game_duplicate(game);
  }
}

// Assumes that ctx->game is set
void inference_ctx_set_inferences(InferenceCtx *ctx, const InferenceArgs *args,
                                  InferenceResults *results) {
  atomic_store_explicit(&ctx->shared_next_rack_index, 0, memory_order_relaxed);
  inference_results_reset(results, args->leave_list_capacity,
                          ld_get_size(game_get_ld(args->game)));
  if (ctx->worker_inferences[0]) {
    for (int i = 0; i < ctx->num_workers; i++) {
      inference_reset(ctx->worker_inferences[i], ctx->game, args);
    }
  } else {
    for (int i = 0; i < ctx->num_workers; i++) {
      ctx->worker_inferences[i] = inference_create(ctx->game, args, results);
      set_shared_variables_for_inference(ctx->worker_inferences[i],
                                         &ctx->shared_next_rack_index);
    }
    ctx->leave_stats = malloc_or_die((sizeof(Stat *)) * (ctx->num_workers));
    ctx->exchanged_stats = malloc_or_die((sizeof(Stat *)) * (ctx->num_workers));
    ctx->rack_stats = malloc_or_die((sizeof(Stat *)) * (ctx->num_workers));
  }
}

static void inference_ctx_free_census(InferenceCtx *ctx) {
  free(ctx->census_play_scores);
  ctx->census_play_scores = NULL;
  free(ctx->accept_census_play_scores);
  ctx->accept_census_play_scores = NULL;
  free(ctx->census_leave_values);
  ctx->census_leave_values = NULL;
  ctx->census_leave_klv = NULL;
  census_lattice_destroy(ctx->census_lattice);
  ctx->census_lattice = NULL;
}

// Whether the census play scores value racks as move generation does in the
// inference's game, and on its earlier boards. The opening builder includes
// placement adjustments; neither builder includes PAT (which inferences leave
// out anyway). The census spells classic words with the first player's word
// graph, which must then be the target's.
static bool inference_census_fits_game(const Inference *inference) {
  const Game *game = inference->game;
  return inference->klv != NULL &&
         game_get_variant(game) == GAME_VARIANT_CLASSIC &&
         game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG) &&
         inference->ld_size <= CENSUS_MAX_LETTERS;
}

// Whether the census play scores value every rack of the inference exactly as
// get_top_equity_move_for_inferences does, and there are enough racks to pay
// for building them. generate_moves plays for the player on turn, which must
// then be the target.
static bool inference_can_use_census(const Inference *inference,
                                     const InferenceArgs *args) {
  const int tiles_to_infer =
      RACK_SIZE - rack_get_total_letters(inference->current_target_rack);
  return args->use_census_play_scores &&
         tiles_to_infer >= INFERENCE_CENSUS_MIN_TILES_TO_INFER &&
         !rack_is_empty(inference->bag_as_rack) &&
         game_get_player_on_turn_index(inference->game) ==
             inference->target_index &&
         inference_census_fits_game(inference);
}

// One thread's share of building the census play scores: its slice of the
// lattice to reset, then the units it claims.
typedef struct CensusBuildWorker {
  const Game *game;
  const CensusLattice *lattice;
  const uint8_t *unseen_tally;
  Equity *play_scores;
  int number_of_workers;
  int thread_index;
  _Atomic int *next_unit;
} CensusBuildWorker;

static void *census_reset_worker(void *uncasted_worker) {
  const CensusBuildWorker *worker = (const CensusBuildWorker *)uncasted_worker;
  const uint64_t lattice_size = census_lattice_get_size(worker->lattice);
  const uint32_t start =
      (uint32_t)(lattice_size * (uint64_t)worker->thread_index /
                 (uint64_t)worker->number_of_workers);
  const uint32_t end =
      (uint32_t)(lattice_size * (uint64_t)(worker->thread_index + 1) /
                 (uint64_t)worker->number_of_workers);
  for (uint32_t index = start; index < end; index++) {
    worker->play_scores[index] = CENSUS_UNPLAYABLE;
  }
  return NULL;
}

static void *census_build_worker(void *uncasted_worker) {
  const CensusBuildWorker *worker = (const CensusBuildWorker *)uncasted_worker;
  if (board_get_tiles_played(game_get_board(worker->game)) == 0) {
    census_opening_build_claimed(
        worker->game, worker->lattice, worker->unseen_tally,
        worker->play_scores,
        worker->number_of_workers > 1
            ? census_lattice_get_num_letters(worker->lattice)
            : 1,
        worker->next_unit);
    return NULL;
  }
  census_play_scores_build_claimed(
      worker->game, worker->lattice, worker->unseen_tally, worker->play_scores,
      worker->number_of_workers > 1
          ? census_lattice_get_num_letters(worker->lattice)
          : 1,
      worker->next_unit, CENSUS_ALL_LANES);
  return NULL;
}

// Makes the context's lattice and leave values fit the workers' inference.
// Returns false if the lattice would be too large. Any play scores for another
// lattice are freed.
static bool inference_ctx_prepare_census(InferenceCtx *ctx) {
  const Inference *first = ctx->worker_inferences[0];
  if (ctx->census_lattice == NULL ||
      census_lattice_get_num_letters(ctx->census_lattice) != first->ld_size) {
    inference_ctx_free_census(ctx);
    ErrorStack *error_stack = error_stack_create();
    ctx->census_lattice =
        census_lattice_create(first->ld_size, RACK_SIZE, error_stack);
    error_stack_destroy(error_stack);
  }
  if (ctx->census_lattice == NULL ||
      census_lattice_get_size(ctx->census_lattice) >
          INFERENCE_CENSUS_MAX_LATTICE_SIZE) {
    return false;
  }
  if (ctx->census_leave_values == NULL || ctx->census_leave_klv != first->klv ||
      ctx->census_leave_klv_instance_id != klv_get_instance_id(first->klv) ||
      ctx->census_leave_klv_mutation_counter !=
          klv_get_mutation_counter(first->klv)) {
    if (ctx->census_leave_values == NULL) {
      ctx->census_leave_values = malloc_or_die(
          sizeof(Equity) * census_lattice_get_size(ctx->census_lattice));
    }
    census_leaves_from_klv(ctx->census_lattice, first->klv,
                           ctx->census_leave_values);
    ctx->census_leave_klv = first->klv;
    ctx->census_leave_klv_instance_id = klv_get_instance_id(first->klv);
    ctx->census_leave_klv_mutation_counter =
        klv_get_mutation_counter(first->klv);
  }
  return true;
}

// Builds the census play scores of the game's board, for the player on turn,
// from the tiles the target may hold. Every worker's thread builds the units
// it claims into the same play scores.
static void inference_ctx_build_census_play_scores(InferenceCtx *ctx,
                                                   const Game *game,
                                                   Equity *play_scores) {
  const Inference *first = ctx->worker_inferences[0];
  // The pool every rack the inference values is drawn from: the target's
  // known tiles and what the observer has not seen. Not the board's unseen
  // tiles, which can differ from it when the bag has been set up by hand,
  // and are more tiles to spell words from.
  uint8_t unseen_tally[CENSUS_MAX_LETTERS];
  for (int ml = 0; ml < first->ld_size; ml++) {
    unseen_tally[ml] =
        (uint8_t)(rack_get_letter(first->bag_as_rack, ml) +
                  rack_get_letter(first->current_target_rack, ml));
  }
  _Atomic int next_unit;
  atomic_init(&next_unit, 0);
  CensusBuildWorker *workers =
      malloc_or_die(sizeof(CensusBuildWorker) * (size_t)ctx->num_workers);
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    workers[thread_index] = (CensusBuildWorker){
        .game = game,
        .lattice = ctx->census_lattice,
        .unseen_tally = unseen_tally,
        .number_of_workers = ctx->num_workers,
        .thread_index = thread_index,
        .next_unit = &next_unit,
    };
    workers[thread_index].play_scores = play_scores;
  }
  census_run_phase(workers, sizeof(CensusBuildWorker), ctx->num_workers,
                   census_reset_worker);
  census_run_phase(workers, sizeof(CensusBuildWorker), ctx->num_workers,
                   census_build_worker);
  free(workers);
}

// Builds the board's census play scores for the workers when
// inference_can_use_census allows it, and otherwise has them generate moves.
static void inference_ctx_set_census_play_scores(InferenceCtx *ctx,
                                                 const InferenceArgs *args) {
  const Inference *first = ctx->worker_inferences[0];
  const bool use_census = inference_can_use_census(first, args) &&
                          inference_ctx_prepare_census(ctx);
  if (use_census) {
    if (ctx->census_play_scores == NULL) {
      ctx->census_play_scores = malloc_or_die(
          sizeof(Equity) * census_lattice_get_size(ctx->census_lattice));
    }
    inference_ctx_build_census_play_scores(ctx, first->game,
                                           ctx->census_play_scores);
  }
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    Inference *inference = ctx->worker_inferences[thread_index];
    inference->census_lattice = use_census ? ctx->census_lattice : NULL;
    inference->census_play_scores = use_census ? ctx->census_play_scores : NULL;
    inference->census_leave_values =
        use_census ? ctx->census_leave_values : NULL;
    inference->claim_size = use_census ? INFERENCE_CENSUS_CLAIM_SIZE : 1;
  }
}

void inference_ctx_destroy(InferenceCtx *ctx) {
  if (!ctx) {
    return;
  }
  game_destroy(ctx->game);
  game_destroy(ctx->accept_game);
  inference_ctx_free_census(ctx);
  free(ctx->loss_model);
  for (int i = 0; i < ctx->num_workers; i++) {
    inference_destroy(ctx->worker_inferences[i]);
  }
  free(ctx->worker_inferences);
  free(ctx->leave_stats);
  free(ctx->exchanged_stats);
  free(ctx->rack_stats);
  free(ctx);
}

// Points the workers at the carry-over tables of the inference they are set
// up for: the target's table from their last inferred play, if there is one,
// and the table to write for their next. An inference with a hard margin
// writes no weights, and after a play from an empty bag the target draws
// nothing, so neither carries over.
static void inference_ctx_set_carry(InferenceCtx *ctx,
                                    const InferenceArgs *args) {
  const Inference *first = ctx->worker_inferences[0];
  const InferenceCarrySlot *carry_in = NULL;
  int carry_in_tiles_kept = 0;
  double carry_in_floor = 0;
  InferenceCarrySlot *carry_out = NULL;
  if (args->carry != NULL && first->temperature > 0 && first->klv != NULL &&
      game_get_real_bag_size(ctx->game) > 0) {
    const uint32_t number_of_leaves = klv_get_number_of_leaves(first->klv);
    carry_out = inference_carry_start_next_table(
        args->carry, first->target_index, number_of_leaves);
    carry_in = inference_carry_get_table(args->carry, first->target_index,
                                         number_of_leaves, &carry_in_tiles_kept,
                                         &carry_in_floor);
  }
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    Inference *inference = ctx->worker_inferences[thread_index];
    inference->carry_in = carry_in;
    inference->carry_in_tiles_kept = carry_in_tiles_kept;
    inference->carry_in_floor = carry_in_floor;
    inference->carry_out = carry_out;
  }
}

// Whether the inference the workers just ran was cut short.
static bool inference_was_stopped(const InferenceCtx *ctx,
                                  const InferenceArgs *args) {
  return ctx->out_of_time ||
         thread_control_get_status(args->thread_control) ==
             THREAD_CONTROL_STATUS_USER_INTERRUPT ||
         gen_movegen_budget_spent();
}

// Gives the workers the time args leaves them for their walk (see
// InferenceArgs.time_limit_seconds) of an inference that began at start_ns.
static void inference_ctx_set_deadline(const InferenceCtx *ctx,
                                       const InferenceArgs *args,
                                       int64_t start_ns) {
  int64_t deadline_ns = 0;
  if (args->time_limit_seconds > 0) {
    const double walk_seconds =
        args->time_limit_seconds - args->steer_time_limit_seconds;
    deadline_ns = start_ns + (int64_t)(args->time_limit_seconds * 1.0e9);
    const int64_t least_ns =
        ctimer_monotonic_ns() + (int64_t)(walk_seconds * 1.0e9);
    if (args->steer_racks > 0 && least_ns > deadline_ns) {
      deadline_ns = least_ns;
    }
  }
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    ctx->worker_inferences[thread_index]->deadline_ns = deadline_ns;
    ctx->worker_inferences[thread_index]->out_of_time = false;
  }
}

// Makes the table the workers wrote the target's table, as of the play that
// carry_key names. An inference that was cut short, or that wrote no table,
// leaves the target without one.
static void inference_ctx_finish_carry(const InferenceCtx *ctx,
                                       const InferenceArgs *args,
                                       uint64_t carry_key) {
  if (args->carry == NULL) {
    return;
  }
  const Inference *first = ctx->worker_inferences[0];
  if (inference_was_stopped(ctx, args)) {
    inference_carry_break(args->carry, first->target_index);
    return;
  }
  if (first->carry_out == NULL) {
    inference_carry_break_at_key(args->carry, first->target_index, carry_key);
    return;
  }
  const int tiles_used = first->target_number_of_tiles_exchanged > 0
                             ? first->target_number_of_tiles_exchanged
                             : first->target_tiles_played;
  inference_carry_finish_next_table(args->carry, first->target_index,
                                    (RACK_SIZE)-tiles_used, carry_key);
}

static uint64_t carry_key_mix(uint64_t key, uint64_t value) {
  key = (key ^ value) * UINT64_C(0x9E3779B97F4A7C15);
  return key ^ (key >> 32);
}

static uint64_t carry_key_mix_string(uint64_t key, const char *string) {
  if (string == NULL) {
    return carry_key_mix(key, 0);
  }
  for (size_t char_idx = 0; string[char_idx] != '\0'; char_idx++) {
    key = carry_key_mix(key, (unsigned char)string[char_idx]);
  }
  return carry_key_mix(key, 1);
}

static uint64_t carry_key_mix_rack(uint64_t key, const Rack *rack) {
  const int dist_size = rack_get_dist_size(rack);
  key = carry_key_mix(key, (uint64_t)dist_size);
  for (int ml = 0; ml < dist_size; ml++) {
    key = carry_key_mix(key, (uint64_t)rack_get_letter(rack, ml));
  }
  return key;
}

// The seed of the steering of the target's play from game, the position
// before it: the same for a play however its inference is reached, so that
// the inference is too.
static uint64_t inference_get_steer_seed(const InferenceArgs *args,
                                         const Game *game) {
  uint64_t seed = carry_key_mix(0, (uint64_t)args->target_index);
  seed = carry_key_mix(seed,
                       (uint64_t)board_get_tiles_played(game_get_board(game)));
  for (int player_index = 0; player_index < 2; player_index++) {
    seed = carry_key_mix(seed, (uint64_t)(int64_t)player_get_score(
                                   game_get_player(game, player_index)));
  }
  seed = carry_key_mix(seed, (uint64_t)(int64_t)args->target_score);
  return carry_key_mix_rack(seed, args->target_played_tiles);
}

// Fits the model of the inference the workers are set up for, when it is
// steered, and points them at it. Only a softmax inference of a tile
// placement that kept some tiles and drew some is steered, and only when the
// play itself is known and not just its tiles, and the bag before it held no
// more than the args' limit.
static void inference_ctx_set_loss_model(InferenceCtx *ctx,
                                         const InferenceArgs *args) {
  const Inference *first = ctx->worker_inferences[0];
  const InferenceLossModel *loss_model = NULL;
  if (args->steer_racks > 0 && args->target_move != NULL &&
      move_get_type(args->target_move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
      first->target_number_of_tiles_exchanged == 0 &&
      first->target_tiles_played < (RACK_SIZE) && first->temperature > 0 &&
      game_get_real_bag_size(ctx->game) > 0 &&
      game_get_real_bag_size(ctx->game) <= args->steer_max_bag) {
    if (ctx->loss_model == NULL) {
      ctx->loss_model = malloc_or_die(sizeof(InferenceLossModel));
    }
    const InferenceSteerArgs steer_args = {
        .game = ctx->game,
        .target_index = args->target_index,
        .target_move = args->target_move,
        .target_played_tiles = args->target_played_tiles,
        .target_known_rack = args->target_known_rack,
        .nontarget_known_rack = args->nontarget_known_rack,
        .num_racks = args->steer_racks,
        .num_rollouts = args->steer_rollouts,
        .num_threads = ctx->num_workers,
        .seed = inference_get_steer_seed(args, ctx->game),
        .time_limit_seconds = args->steer_time_limit_seconds,
        .thread_control = args->thread_control,
    };
    MovegenBudgetShare steer_budget;
    gen_start_movegen_budget_share(&steer_budget, args->steer_movegen_limit);
    if (inference_steer_fit(&steer_args, ctx->loss_model) > 0) {
      loss_model = ctx->loss_model;
    }
    gen_end_movegen_budget_share(&steer_budget);
  }
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    ctx->worker_inferences[thread_index]->loss_model = loss_model;
  }
}

static double inference_get_lead(const Game *game, int player_index) {
  return equity_to_double(
      player_get_score(game_get_player(game, player_index)) -
      player_get_score(game_get_player(game, 1 - player_index)));
}

// Sets the context's model of the target's accepting a double on the turn
// before their play, with the position the double was made in and the census
// play scores of its board. Returns false when that says nothing of their rack
// or is not to be had: racks are valued on that board by the census alone.
static bool inference_ctx_set_accept_model(InferenceCtx *ctx,
                                           const InferenceArgs *args) {
  const InferenceCubeAction *cube_action = &args->cube_action;
  const Inference *first = ctx->worker_inferences[0];
  if (!cube_action->accepted || !inference_census_fits_game(first)) {
    return false;
  }
  // A replay starts from any position of a game with the same players.
  const Game *position =
      args->use_game_history ? args->game : cube_action->accepted_position;
  if (ctx->accept_game == NULL) {
    ctx->accept_game = game_duplicate(position);
  } else {
    game_copy(ctx->accept_game, position);
  }
  if (args->use_game_history) {
    // The replay that found the play has been this way.
    ErrorStack *error_stack = error_stack_create();
    game_play_n_events(args->game_history, ctx->accept_game,
                       cube_action->accepted_event_index, false, error_stack);
    const bool is_replayed = error_stack_is_empty(error_stack);
    error_stack_destroy(error_stack);
    if (!is_replayed) {
      return false;
    }
  }
  const int bag_letters = game_get_real_bag_size(ctx->accept_game);
  if (bag_letters == 0 ||
      !inference_cube_model_fill(
          &ctx->cube_evidence.accept_model, INFERENCE_CUBE_ACCEPTED,
          cube_action->accepted_redouble,
          inference_get_lead(ctx->accept_game, 1 - args->target_index),
          bag_letters, args->cube_trust) ||
      !inference_ctx_prepare_census(ctx)) {
    return false;
  }
  // As though it were the target's turn, which is how they value their rack.
  game_set_player_on_turn_index(ctx->accept_game, args->target_index);
  if (ctx->accept_census_play_scores == NULL) {
    ctx->accept_census_play_scores = malloc_or_die(
        sizeof(Equity) * census_lattice_get_size(ctx->census_lattice));
  }
  inference_ctx_build_census_play_scores(ctx, ctx->accept_game,
                                         ctx->accept_census_play_scores);
  ctx->cube_evidence.accept_census_play_scores = ctx->accept_census_play_scores;
  return true;
}

// Points the workers at what the target did with the doubling cube, when the
// inference is a softmax one that uses it, there are tiles to infer, and it
// says something of them. With an empty bag the target knows the other rack and
// does not go by the strategy.
static void inference_ctx_set_cube_evidence(InferenceCtx *ctx,
                                            const InferenceArgs *args) {
  const Inference *first = ctx->worker_inferences[0];
  // The context's game is the position before the play.
  const int bag_letters = game_get_real_bag_size(ctx->game);
  const bool uses_cube =
      args->cube_trust > 0 && first->temperature > 0 && bag_letters > 0 &&
      rack_get_total_letters(first->current_target_rack) < (RACK_SIZE);
  InferenceCubeEvidence *cube_evidence = &ctx->cube_evidence;
  cube_evidence->goes_by_double =
      uses_cube && args->cube_action.could_double &&
      inference_cube_model_fill(
          &cube_evidence->double_model,
          args->cube_action.doubled ? INFERENCE_CUBE_DOUBLED
                                    : INFERENCE_CUBE_DID_NOT_DOUBLE,
          args->cube_action.is_redouble,
          inference_get_lead(ctx->game, args->target_index), bag_letters,
          args->cube_trust);
  cube_evidence->goes_by_accept =
      uses_cube && inference_ctx_set_accept_model(ctx, args);
  const bool has_evidence =
      cube_evidence->goes_by_double || cube_evidence->goes_by_accept;
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    Inference *inference = ctx->worker_inferences[thread_index];
    inference->cube_evidence = has_evidence ? cube_evidence : NULL;
    if (cube_evidence->goes_by_accept) {
      // The rest of what the census needs, which the workers do not have when
      // they generate moves on the play's own board.
      inference->census_lattice = ctx->census_lattice;
      inference->census_leave_values = ctx->census_leave_values;
    }
  }
}

bool inference_ctx_was_steered(const InferenceCtx *ctx) {
  return ctx != NULL && ctx->num_workers > 0 &&
         ctx->worker_inferences[0]->loss_model != NULL;
}

// Runs the inference the args describe on the context's game, which is the
// position before the target's move. carry_key names that move for the
// carry-over, or is 0.
static void infer_position(const InferenceArgs *args, InferenceCtx *ctx,
                           InferenceResults *results, uint64_t carry_key) {
  const int64_t start_ns = ctimer_monotonic_ns();
  inference_ctx_set_inferences(ctx, args, results);
  inference_ctx_set_census_play_scores(ctx, args);
  inference_ctx_set_carry(ctx, args);
  inference_ctx_set_loss_model(ctx, args);
  inference_ctx_set_cube_evidence(ctx, args);
  inference_ctx_set_deadline(ctx, args, start_ns);
  infer_manager(ctx, results);
  // The racks of any worker that ran out of time are missing.
  for (int thread_index = 0; thread_index < ctx->num_workers; thread_index++) {
    ctx->out_of_time =
        ctx->out_of_time || ctx->worker_inferences[thread_index]->out_of_time;
  }
  inference_ctx_finish_carry(ctx, args, carry_key);
}

// Names the play of the game history's event at event_index for the
// carry-over: a hash of the game up to and including that event, of the racks
// its inference takes as known, and of the settings that inference depends
// on. Two inferences of plays with the same key write the same table. Never
// 0.
static uint64_t inference_get_carry_key(const InferenceArgs *args,
                                        int event_index,
                                        const Rack *target_known_rack,
                                        const Rack *nontarget_known_rack) {
  const GameHistory *game_history = args->game_history;
  const Game *game = args->game;
  const int target_index = game_event_get_player_index(
      game_history_get_event(game_history, event_index));
  uint64_t key = carry_key_mix(0, (uint64_t)target_index);
  for (int player_index = 0; player_index < 2; player_index++) {
    const Player *player = game_get_player(game, player_index);
    const KLV *klv = player_get_klv(player);
    if (klv != NULL) {
      key = carry_key_mix(key, klv_get_instance_id(klv));
      key = carry_key_mix(key, klv_get_mutation_counter(klv));
    }
    const KWG *kwg = player_get_kwg(player);
    key = carry_key_mix_string(key, kwg == NULL ? NULL : kwg_get_name(kwg));
  }
  const LetterDistribution *ld = game_get_ld(game);
  key = carry_key_mix_string(key, ld_get_name(ld));
  key = carry_key_mix(key, (uint64_t)game_get_variant(game));
  key = carry_key_mix(key, (uint64_t)(int64_t)game_get_bingo_bonus(game));
  const Board *board = game_get_board(game);
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      key = carry_key_mix(
          key, (uint64_t)board_get_bonus_square(board, row, col).raw);
    }
  }
  key = carry_key_mix(key, (uint64_t)(int64_t)args->temperature);
  key = carry_key_mix(key, (uint64_t)(int64_t)args->equity_margin);
  key = carry_key_mix(key, (uint64_t)args->steer_racks);
  key = carry_key_mix(key, (uint64_t)args->steer_rollouts);
  key = carry_key_mix(key, (uint64_t)args->steer_max_bag);
  // The temperatures themselves, as a table of the same name can be loaded
  // again with other values.
  const InferenceTemperatures *temperatures =
      args->temperatures[1 - target_index];
  if (temperatures == NULL) {
    key = carry_key_mix(key, 0);
  } else {
    const int total_tiles = ld_get_total_tiles(ld);
    for (int bag_size = 0; bag_size <= total_tiles; bag_size++) {
      key = carry_key_mix(key, (uint64_t)(int64_t)inference_temperatures_get(
                                   temperatures, bag_size, false));
      key = carry_key_mix(key, (uint64_t)(int64_t)inference_temperatures_get(
                                   temperatures, bag_size, true));
    }
  }
  // What the players did with the cube, for an inference that uses it.
  const bool uses_cube =
      args->cube_trust > 0 &&
      game_history_get_cube_limit(game_history) != CUBE_LIMIT_OFF;
  if (uses_cube) {
    uint64_t cube_trust_bits;
    memcpy(&cube_trust_bits, &args->cube_trust, sizeof(cube_trust_bits));
    key = carry_key_mix(key, cube_trust_bits);
    key =
        carry_key_mix(key, (uint64_t)game_history_get_cube_limit(game_history));
  }
  key = carry_key_mix_string(key, game_history_get_initial_cgp(game_history));
  for (int prior_idx = 0; prior_idx <= event_index; prior_idx++) {
    const GameEvent *event = game_history_get_event(game_history, prior_idx);
    key = carry_key_mix(key, (uint64_t)game_event_get_type(event));
    key = carry_key_mix(key, (uint64_t)game_event_get_player_index(event));
    key = carry_key_mix(
        key, (uint64_t)(int64_t)game_event_get_cumulative_score(event));
    key =
        carry_key_mix(key, (uint64_t)(int64_t)game_event_get_move_score(event));
    key = carry_key_mix_string(key, game_event_get_cgp_move_string(event));
    key = carry_key_mix_rack(key, game_event_get_const_rack(event));
    if (uses_cube) {
      key =
          carry_key_mix(key, (uint64_t)game_event_get_began_with_double(event));
    }
  }
  key = carry_key_mix_rack(key, target_known_rack);
  key = carry_key_mix_rack(key, nontarget_known_rack);
  return key == 0 ? 1 : key;
}

// What a game event of the target's does to the carry-over.
typedef enum {
  // The target's rack is as it was: a pass, a challenge bonus, a time penalty.
  CARRY_EVENT_KEEPS,
  // A play that kept some tiles, which an inference can learn from.
  CARRY_EVENT_INFERS,
  // Nothing carries past it: a play or an exchange of the whole rack, tiles
  // taken back after a challenge, the end of the game.
  CARRY_EVENT_BREAKS,
} carry_event_t;

static carry_event_t inference_get_carry_event(const GameEvent *event) {
  switch (game_event_get_type(event)) {
  case GAME_EVENT_PASS:
  case GAME_EVENT_CHALLENGE_BONUS:
  case GAME_EVENT_TIME_PENALTY:
    return CARRY_EVENT_KEEPS;
  case GAME_EVENT_EXCHANGE:
  case GAME_EVENT_TILE_PLACEMENT_MOVE:
    return move_get_tiles_played(validated_moves_get_move(
               game_event_get_vms(event), 0)) < (RACK_SIZE)
               ? CARRY_EVENT_INFERS
               : CARRY_EVENT_BREAKS;
  default:
    return CARRY_EVENT_BREAKS;
  }
}

// The racks that the inference of the target's earlier play at event_index
// takes as known, which are the ones an inference made from the position
// just after that play would find: the target's from their event before it,
// and the other player's as the history has it after the play.
static void inference_get_carry_event_racks(const InferenceArgs *args,
                                            int event_index,
                                            Rack *target_known_rack,
                                            Rack *nontarget_known_rack) {
  const GameHistory *game_history = args->game_history;
  const int ld_size = ld_get_size(game_get_ld(args->game));
  rack_set_dist_size_and_reset(target_known_rack, ld_size);
  rack_set_dist_size_and_reset(nontarget_known_rack, ld_size);
  GameEvent *target_event = game_history_get_event(game_history, event_index);
  const int target_index = game_event_get_player_index(target_event);
  const Rack *nontarget_rack =
      game_event_get_after_event_player_on_turn_rack(target_event);
  if (rack_get_dist_size(nontarget_rack) == ld_size) {
    rack_copy(nontarget_known_rack, nontarget_rack);
  }
  for (int prior_idx = event_index - 1; prior_idx >= 0; prior_idx--) {
    GameEvent *prior_event = game_history_get_event(game_history, prior_idx);
    if (game_event_get_player_index(prior_event) == target_index) {
      const Rack *target_rack =
          game_event_get_after_event_player_off_turn_rack(prior_event);
      if (rack_get_dist_size(target_rack) == ld_size) {
        rack_copy(target_known_rack, target_rack);
      }
      break;
    }
  }
}

// Whether the tiles the args take as known are all among the tiles not on
// the board of game, which verify_inference_args requires of the other
// player's rack. A game history can pass its own checks and still give two
// players the same tile.
static bool inference_known_racks_are_available(const InferenceArgs *args,
                                                const Game *game) {
  int letter_counts[MAX_ALPHABET_SIZE];
  memset(letter_counts, 0, sizeof(letter_counts));
  bag_increment_unseen_count(game_get_bag(game), letter_counts);
  const int ld_size = ld_get_size(game_get_ld(game));
  Rack target_rack;
  rack_set_dist_size_and_reset(&target_rack, ld_size);
  rack_union(&target_rack, args->target_played_tiles);
  rack_union(&target_rack, args->target_known_rack);
  for (int ml = 0; ml < ld_size; ml++) {
    for (int player_index = 0; player_index < 2; player_index++) {
      letter_counts[ml] += rack_get_letter(
          player_get_rack(game_get_player(game, player_index)), ml);
    }
    if (letter_counts[ml] <
        rack_get_letter(&target_rack, ml) +
            rack_get_letter(args->nontarget_known_rack, ml)) {
      return false;
    }
  }
  return true;
}

// Infers the target's earlier play at event_index, for the table it leaves
// the carry-over. Returns false when the inference was cut short.
static bool infer_event_for_carry(const InferenceArgs *args, InferenceCtx *ctx,
                                  InferenceResults *results, int event_index) {
  const int target_index = game_event_get_player_index(
      game_history_get_event(args->game_history, event_index));
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles,
                               ld_get_size(game_get_ld(args->game)));
  Rack target_known_rack;
  Rack nontarget_known_rack;
  inference_get_carry_event_racks(args, event_index, &target_known_rack,
                                  &nontarget_known_rack);
  const uint64_t carry_key = inference_get_carry_key(
      args, event_index, &target_known_rack, &nontarget_known_rack);
  InferenceArgs event_args = *args;
  event_args.target_played_tiles = &target_played_tiles;
  event_args.target_known_rack = &target_known_rack;
  event_args.nontarget_known_rack = &nontarget_known_rack;
  event_args.print_interval = 0;
  ErrorStack *event_error_stack = error_stack_create();
  inference_ctx_set_game(ctx, args->game);
  populate_inference_args_with_game_event(&event_args, ctx->game, event_index,
                                          false, event_error_stack);
  bool can_infer = error_stack_is_empty(event_error_stack) &&
                   inference_known_racks_are_available(&event_args, ctx->game);
  if (can_infer) {
    verify_inference_args(&event_args, ctx->game, event_error_stack);
    can_infer = error_stack_is_empty(event_error_stack);
  }
  if (can_infer) {
    infer_position(&event_args, ctx, results, carry_key);
  } else {
    // A play that cannot be inferred says nothing about the tiles kept.
    inference_carry_break_at_key(args->carry, target_index, carry_key);
  }
  error_stack_destroy(event_error_stack);
  return !inference_was_stopped(ctx, args);
}

// The first event of the target's before the one at target_event_index whose
// play the carry-over's table lacks. *table_is_current is whether the table
// holds what goes before it, rather than nothing that applies.
static int inference_get_first_missing_event(const InferenceArgs *args,
                                             int target_event_index,
                                             bool *table_is_current) {
  const GameHistory *game_history = args->game_history;
  const int target_index = game_event_get_player_index(
      game_history_get_event(game_history, target_event_index));
  *table_is_current = false;
  for (int event_idx = target_event_index - 1; event_idx >= 0; event_idx--) {
    const GameEvent *event = game_history_get_event(game_history, event_idx);
    if (game_event_get_player_index(event) != target_index) {
      continue;
    }
    const carry_event_t carry_event = inference_get_carry_event(event);
    if (carry_event == CARRY_EVENT_BREAKS) {
      return event_idx + 1;
    }
    if (carry_event == CARRY_EVENT_INFERS) {
      Rack target_known_rack;
      Rack nontarget_known_rack;
      inference_get_carry_event_racks(args, event_idx, &target_known_rack,
                                      &nontarget_known_rack);
      if (inference_carry_get_key(args->carry, target_index) ==
          inference_get_carry_key(args, event_idx, &target_known_rack,
                                  &nontarget_known_rack)) {
        *table_is_current = true;
        return event_idx + 1;
      }
    }
  }
  return 0;
}

// Whether the event at event_idx is a play of the target's that an inference
// brings the carry-over up to date with.
static bool inference_carries_event(const GameHistory *game_history,
                                    int event_idx, int target_index) {
  const GameEvent *event = game_history_get_event(game_history, event_idx);
  return game_event_get_player_index(event) == target_index &&
         inference_get_carry_event(event) == CARRY_EVENT_INFERS;
}

int inference_get_events_to_catch_up(const InferenceArgs *args,
                                     int target_event_index,
                                     int *event_indexes) {
  const int target_index = game_event_get_player_index(
      game_history_get_event(args->game_history, target_event_index));
  bool table_is_current;
  int num_events = 0;
  for (int event_idx = inference_get_first_missing_event(
           args, target_event_index, &table_is_current);
       event_idx < target_event_index; event_idx++) {
    if (inference_carries_event(args->game_history, event_idx, target_index)) {
      event_indexes[num_events++] = event_idx;
    }
  }
  return num_events;
}

// Brings the carry-over up to date with the target's plays before the play
// at target_event_index, which is the one about to be inferred. The table
// depends on every play of the target's since the last one that nothing
// carries past. In a game inferred turn by turn, the table is already up to
// the target's last play; otherwise the plays it is missing are inferred
// here, oldest first, until one is cut short. They use results as scratch.
// Returns whether any were inferred.
static bool inference_ctx_sync_carry(const InferenceArgs *args,
                                     InferenceCtx *ctx,
                                     InferenceResults *results,
                                     int target_event_index) {
  const GameHistory *game_history = args->game_history;
  const int target_index = game_event_get_player_index(
      game_history_get_event(game_history, target_event_index));
  bool table_is_current;
  const int first_event_index = inference_get_first_missing_event(
      args, target_event_index, &table_is_current);
  if (!table_is_current) {
    inference_carry_break(args->carry, target_index);
  }
  bool inferred_any = false;
  for (int event_idx = first_event_index; event_idx < target_event_index;
       event_idx++) {
    if (!inference_carries_event(game_history, event_idx, target_index)) {
      continue;
    }
    inferred_any = true;
    if (!infer_event_for_carry(args, ctx, results, event_idx)) {
      break;
    }
  }
  return inferred_any;
}

void infer_with_initialized_ctx(InferenceArgs *args, InferenceCtx *ctx,
                                InferenceResults *results,
                                ErrorStack *error_stack) {
  ctx->out_of_time = false;
  inference_ctx_set_game(ctx, args->game);

  if (args->use_game_history) {
    populate_inference_args_with_game_history(args, ctx->game, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  // A target move with zero played and zero exchanged tiles is a pass:
  // there is no evidence to infer a leave from. This isn't an error (a pass
  // is a perfectly ordinary move to hand to inference, e.g. from analyze or
  // annotation mode replaying a whole game) -- just return an empty, valid
  // result instead of running verify_inference_args, which would otherwise
  // reject it.
  if (rack_get_total_letters(args->target_played_tiles) == 0 &&
      args->target_num_exch == 0) {
    const int ld_size = ld_get_size(game_get_ld(ctx->game));
    inference_results_reset(results, 1, ld_size);
    inference_results_set_valid_for_current_game_state(results, true);
    return;
  }

  verify_inference_args(args, ctx->game, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // The carry-over comes after the checks, so that a play that cannot be
  // inferred, or a pass, costs no inferences of the plays before it.
  uint64_t carry_key = 0;
  if (args->use_game_history && args->carry != NULL) {
    const int target_event_index =
        game_history_get_most_recent_move_event_index(args->game_history);
    carry_key = inference_get_carry_key(args, target_event_index,
                                        args->target_known_rack,
                                        args->nontarget_known_rack);
    // If an earlier play's inference was cut short, so will this one be,
    // and it then leaves the target without a table.
    if (inference_ctx_sync_carry(args, ctx, results, target_event_index)) {
      // The earlier plays' inferences left their own position in the
      // context's game, and their racks in the results' alias method, which
      // a reset of the results clears only when the results own it.
      AliasMethod *alias_method = inference_results_get_alias_method(results);
      if (alias_method != NULL) {
        alias_method_reset(alias_method);
      }
      inference_ctx_set_game(ctx, args->game);
      game_play_n_events(args->game_history, ctx->game, target_event_index,
                         false, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
    }
  }

  infer_position(args, ctx, results, carry_key);

  const Inference *wi = ctx->worker_inferences[0];
  inference_results_set_temperature(results, wi->temperature);
  const InferenceCubeEvidence *cube_evidence = &ctx->cube_evidence;
  inference_results_set_cube_use(
      results,
      (InferenceCubeUse){.goes_by_double = cube_evidence->goes_by_double,
                         .doubled = cube_evidence->goes_by_double &&
                                    cube_evidence->double_model.decision ==
                                        INFERENCE_CUBE_DOUBLED,
                         .goes_by_accept = cube_evidence->goes_by_accept});
  inference_results_finalize(
      args->target_played_tiles, wi->current_target_leave, wi->bag_as_rack,
      results, wi->target_score, wi->target_number_of_tiles_exchanged,
      wi->equity_margin,
      ctx->out_of_time || thread_control_get_status(args->thread_control) ==
                              THREAD_CONTROL_STATUS_USER_INTERRUPT);
}

// Creates a new context if *ctx is NULL
// The caller is responsible for destroying the context
void infer(InferenceArgs *args, InferenceCtx **ctx, InferenceResults *results,
           ErrorStack *error_stack) {
  // The **ctx is a pointer to a pointer and must never be null;
  assert(ctx);
  if (*ctx == NULL) {
    *ctx = inference_ctx_create(args->num_threads);
  }
  infer_with_initialized_ctx(args, *ctx, results, error_stack);
}

void infer_without_ctx(InferenceArgs *args, InferenceResults *results,
                       ErrorStack *error_stack) {
  InferenceCtx *ctx = NULL;
  infer(args, &ctx, results, error_stack);
  inference_ctx_destroy(ctx);
}
