#include "inference_results.h"

#include "../def/inference_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../ent/equity.h"
#include "../util/io_util.h"
#include "../util/math_util.h"
#include "alias_method.h"
#include "leave_rack.h"
#include "rack.h"
#include "stats.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SUBTOTALS_SIZE                                                         \
  (MAX_ALPHABET_SIZE * (RACK_SIZE) * NUMBER_OF_INFERENCE_SUBTOTALS)
#define WEIGHT_SUBTOTALS_SIZE (MAX_ALPHABET_SIZE * (RACK_SIZE))

struct InferenceResults {
  // Indexed by inference_stat_t
  Stat *equity_values[NUMBER_OF_INFER_TYPES];
  // Indexed by inference_stat_t
  uint64_t subtotals[NUMBER_OF_INFER_TYPES][SUBTOTALS_SIZE];
  double weight_subtotals[NUMBER_OF_INFER_TYPES][WEIGHT_SUBTOTALS_SIZE];
  bool has_weights;
  LeaveRackList *leave_rack_list;
  AliasMethod *alias_method;
  bool alias_method_created_internally;

  // Fields that are finalized at the end of
  // the inference execution
  int target_number_of_tiles_exchanged;
  Equity target_score;
  Equity equity_margin;
  Equity temperature;
  InferenceCubeUse cube_use;
  double elapsed_seconds;
  Rack target_played_tiles;
  Rack target_known_unplayed_tiles;
  Rack bag_as_rack;
  bool valid_for_current_game_state;
  bool interrupted;
};

InferenceResults *inference_results_create(AliasMethod *alias_method) {
  InferenceResults *results = malloc_or_die(sizeof(InferenceResults));
  for (int i = 0; i < NUMBER_OF_INFER_TYPES; i++) {
    results->equity_values[i] = stat_create(false);
  }
  memset(results->weight_subtotals, 0, sizeof(results->weight_subtotals));
  results->has_weights = false;
  results->temperature = 0;
  results->cube_use = (InferenceCubeUse){0};
  results->elapsed_seconds = 0;
  results->leave_rack_list = NULL;
  if (alias_method) {
    results->alias_method = alias_method;
    results->alias_method_created_internally = false;
  } else {
    results->alias_method_created_internally = true;
    results->alias_method = alias_method_create();
  }
  results->valid_for_current_game_state = false;
  results->interrupted = false;
  return results;
}

// A full, independent deep copy: the equity stats, subtotals, leave rack
// list, and racks are duplicated rather than shared. The alias method is
// not duplicated: it only drives active inference execution
// (sampling/table generation), and a sim that needs an inference result
// always reruns the inference rather than reading one of these duplicates,
// which exist purely for display.
InferenceResults *
inference_results_duplicate(const InferenceResults *inference_results) {
  if (!inference_results) {
    return NULL;
  }
  InferenceResults *new_results = malloc_or_die(sizeof(InferenceResults));
  for (int i = 0; i < NUMBER_OF_INFER_TYPES; i++) {
    new_results->equity_values[i] = stat_create(false);
    stat_copy(new_results->equity_values[i],
              inference_results->equity_values[i]);
  }
  memcpy(new_results->subtotals, inference_results->subtotals,
         sizeof(new_results->subtotals));
  new_results->has_weights = inference_results->has_weights;
  if (inference_results->has_weights) {
    memcpy(new_results->weight_subtotals, inference_results->weight_subtotals,
           sizeof(new_results->weight_subtotals));
  } else {
    memset(new_results->weight_subtotals, 0,
           sizeof(new_results->weight_subtotals));
  }
  new_results->leave_rack_list =
      leave_rack_list_duplicate(inference_results->leave_rack_list);
  new_results->alias_method = NULL;
  new_results->alias_method_created_internally = false;
  new_results->target_number_of_tiles_exchanged =
      inference_results->target_number_of_tiles_exchanged;
  new_results->target_score = inference_results->target_score;
  new_results->equity_margin = inference_results->equity_margin;
  new_results->temperature = inference_results->temperature;
  new_results->cube_use = inference_results->cube_use;
  new_results->elapsed_seconds = inference_results->elapsed_seconds;
  new_results->target_played_tiles = inference_results->target_played_tiles;
  new_results->target_known_unplayed_tiles =
      inference_results->target_known_unplayed_tiles;
  new_results->bag_as_rack = inference_results->bag_as_rack;
  new_results->valid_for_current_game_state =
      inference_results->valid_for_current_game_state;
  new_results->interrupted = inference_results->interrupted;
  return new_results;
}

void inference_results_destroy(InferenceResults *results) {
  if (!results) {
    return;
  }
  for (int i = 0; i < NUMBER_OF_INFER_TYPES; i++) {
    stat_destroy(results->equity_values[i]);
  }
  leave_rack_list_destroy(results->leave_rack_list);
  if (results->alias_method_created_internally) {
    alias_method_destroy(results->alias_method);
  }
  free(results);
}

void inference_results_reset(InferenceResults *results, int leave_list_capacity,
                             int ld_size) {
  for (int i = 0; i < NUMBER_OF_INFER_TYPES; i++) {
    stat_reset(results->equity_values[i]);
  }
  memset(results->subtotals, 0, sizeof(results->subtotals));
  if (results->has_weights) {
    memset(results->weight_subtotals, 0, sizeof(results->weight_subtotals));
    results->has_weights = false;
  }
  results->temperature = 0;
  results->cube_use = (InferenceCubeUse){0};
  results->elapsed_seconds = 0;
  if (leave_list_capacity > 0) {
    if (!results->leave_rack_list) {
      results->leave_rack_list = leave_rack_list_create(leave_list_capacity);
    } else {
      leave_rack_list_reset(results->leave_rack_list, leave_list_capacity);
    }
  }
  rack_set_dist_size_and_reset(&results->target_played_tiles, ld_size);
  rack_set_dist_size_and_reset(&results->target_known_unplayed_tiles, ld_size);
  rack_set_dist_size_and_reset(&results->bag_as_rack, ld_size);
  if (results->alias_method_created_internally) {
    alias_method_reset(results->alias_method);
  }
  results->valid_for_current_game_state = false;
  results->interrupted = false;
}

void inference_results_finalize(const Rack *target_played_tiles,
                                const Rack *target_known_unplayed_tiles,
                                const Rack *bag_as_rack,
                                InferenceResults *results, Equity target_score,
                                int target_number_of_tiles_exchanged,
                                Equity equity_margin, bool interrupted) {
  results->target_score = target_score;
  results->target_number_of_tiles_exchanged = target_number_of_tiles_exchanged;
  results->equity_margin = equity_margin;
  rack_copy(&results->target_played_tiles, target_played_tiles);
  rack_copy(&results->target_known_unplayed_tiles, target_known_unplayed_tiles);
  rack_copy(&results->bag_as_rack, bag_as_rack);
  if (results->leave_rack_list) {
    leave_rack_list_sort(results->leave_rack_list);
  }
  alias_method_generate_tables(results->alias_method);
  results->interrupted = interrupted;
  if (interrupted) {
    results->valid_for_current_game_state = false;
  }
}

int inference_results_get_target_number_of_tiles_exchanged(
    const InferenceResults *results) {
  return results->target_number_of_tiles_exchanged;
}

Equity inference_results_get_target_score(const InferenceResults *results) {
  return results->target_score;
}

Equity inference_results_get_equity_margin(const InferenceResults *results) {
  return results->equity_margin;
}

double inference_results_get_elapsed_seconds(const InferenceResults *results) {
  return results->elapsed_seconds;
}

void inference_results_set_elapsed_seconds(InferenceResults *results,
                                           double seconds) {
  results->elapsed_seconds = seconds;
}

InferenceCubeUse
inference_results_get_cube_use(const InferenceResults *results) {
  return results->cube_use;
}

void inference_results_set_cube_use(InferenceResults *results,
                                    const InferenceCubeUse cube_use) {
  results->cube_use = cube_use;
}

Equity inference_results_get_temperature(const InferenceResults *results) {
  return results->temperature;
}

void inference_results_set_temperature(InferenceResults *results,
                                       Equity temperature) {
  results->temperature = temperature;
}

// Always sets to false if interrupted
void inference_results_set_valid_for_current_game_state(
    InferenceResults *results, bool valid) {
  results->valid_for_current_game_state = !results->interrupted && valid;
}

bool inference_results_get_valid_for_current_game_state(
    const InferenceResults *results) {
  return results->valid_for_current_game_state;
}

bool inference_results_get_interrupted(const InferenceResults *results) {
  return results->interrupted;
}

const Rack *
inference_results_get_target_played_tiles(const InferenceResults *results) {
  return &results->target_played_tiles;
}

const Rack *inference_results_get_target_known_unplayed_tiles(
    const InferenceResults *results) {
  return &results->target_known_unplayed_tiles;
}

const Rack *inference_results_get_bag_as_rack(const InferenceResults *results) {
  return &results->bag_as_rack;
}

Stat *
inference_results_get_equity_values(InferenceResults *results,
                                    inference_stat_t inference_stat_type) {
  return results->equity_values[(int)inference_stat_type];
}

LeaveRackList *inference_results_get_leave_rack_list(
    const InferenceResults *inference_results) {
  return inference_results->leave_rack_list;
}

AliasMethod *
inference_results_get_alias_method(const InferenceResults *inference_results) {
  return inference_results->alias_method;
}

int get_letter_subtotal_index(MachineLetter letter, int number_of_letters,
                              inference_subtotal_t subtotal_type) {
  return (int)((letter * NUMBER_OF_INFERENCE_SUBTOTALS * (RACK_SIZE)) +
               ((number_of_letters - 1) * NUMBER_OF_INFERENCE_SUBTOTALS) +
               subtotal_type);
}

static inline int get_letter_weight_subtotal_index(MachineLetter letter,
                                                   int number_of_letters) {
  return (letter * RACK_SIZE) + (number_of_letters - 1);
}

uint64_t inference_results_get_subtotal(const InferenceResults *results,
                                        inference_stat_t inference_stat_type,
                                        MachineLetter letter,
                                        int number_of_letters,
                                        inference_subtotal_t subtotal_type) {
  return results->subtotals[(int)inference_stat_type][get_letter_subtotal_index(
      letter, number_of_letters, (int)subtotal_type)];
}

void inference_results_add_to_letter_subtotal(
    InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int number_of_letters,
    inference_subtotal_t subtotal_type, uint64_t delta) {
  results->subtotals[inference_stat_type][get_letter_subtotal_index(
      letter, number_of_letters, (int)subtotal_type)] += delta;
}

uint64_t inference_results_get_subtotal_sum_with_minimum(
    const InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int minimum_number_of_letters,
    int subtotal_index_offset) {
  uint64_t sum = 0;
  for (int i = minimum_number_of_letters; i <= (RACK_SIZE); i++) {
    sum += inference_results_get_subtotal(results, inference_stat_type, letter,
                                          i, subtotal_index_offset);
  }
  return sum;
}

double inference_results_get_weight_subtotal(
    const InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int number_of_letters) {
  if (!results->has_weights) {
    return (double)inference_results_get_subtotal(results, inference_stat_type,
                                                  letter, number_of_letters,
                                                  INFERENCE_SUBTOTAL_DRAW);
  }
  return results->weight_subtotals[(int)inference_stat_type]
                                  [get_letter_weight_subtotal_index(
                                      letter, number_of_letters)];
}

void inference_results_add_to_letter_weight_subtotal(
    InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int number_of_letters, double weight_delta) {
  results->has_weights = true;
  results
      ->weight_subtotals[inference_stat_type][get_letter_weight_subtotal_index(
          letter, number_of_letters)] += weight_delta;
}

double inference_results_get_weight_subtotal_sum_with_minimum(
    const InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int minimum_number_of_letters) {
  if (!results->has_weights) {
    return (double)inference_results_get_subtotal_sum_with_minimum(
        results, inference_stat_type, letter, minimum_number_of_letters,
        INFERENCE_SUBTOTAL_DRAW);
  }
  double sum = 0.0;
  for (int count = minimum_number_of_letters; count <= (RACK_SIZE); count++) {
    sum += inference_results_get_weight_subtotal(results, inference_stat_type,
                                                 letter, count);
  }
  return sum;
}

void inference_results_add_subtotals(InferenceResults *result_being_added,
                                     InferenceResults *result_being_updated) {
  for (int i = 0; i < NUMBER_OF_INFER_TYPES; i++) {
    for (int j = 0; j < SUBTOTALS_SIZE; j++) {
      result_being_updated->subtotals[i][j] +=
          result_being_added->subtotals[i][j];
    }
  }
  if (result_being_added->has_weights) {
    result_being_updated->has_weights = true;
    for (int stat_type_idx = 0; stat_type_idx < NUMBER_OF_INFER_TYPES;
         stat_type_idx++) {
      for (int idx = 0; idx < WEIGHT_SUBTOTALS_SIZE; idx++) {
        result_being_updated->weight_subtotals[stat_type_idx][idx] +=
            result_being_added->weight_subtotals[stat_type_idx][idx];
      }
    }
  }
}

void inference_results_set_stat_for_letter(InferenceResults *inference_results,
                                           inference_stat_t inference_stat_type,
                                           Stat *stat, MachineLetter letter) {
  stat_reset(stat);
  if (inference_results->has_weights) {
    for (int count = 1; count <= (RACK_SIZE); count++) {
      const uint64_t number_of_draws_with_exactly_count_of_letter =
          inference_results_get_subtotal(inference_results, inference_stat_type,
                                         letter, count,
                                         INFERENCE_SUBTOTAL_DRAW);
      if (number_of_draws_with_exactly_count_of_letter > 0) {
        const double weight_with_exactly_count_of_letter =
            inference_results_get_weight_subtotal(
                inference_results, inference_stat_type, letter, count);
        stat_push_weighted(stat, count,
                           number_of_draws_with_exactly_count_of_letter,
                           weight_with_exactly_count_of_letter);
      }
    }
    const Stat *equity_values = inference_results_get_equity_values(
        inference_results, inference_stat_type);
    const uint64_t number_of_draws_without_letter =
        stat_get_num_samples(equity_values) - stat_get_num_samples(stat);
    double weight_without_letter =
        stat_get_total_weight(equity_values) - stat_get_total_weight(stat);
    if (weight_without_letter < 0.0) {
      weight_without_letter = 0.0;
    }
    stat_push_weighted(stat, 0, number_of_draws_without_letter,
                       weight_without_letter);
    return;
  }
  for (int i = 1; i <= (RACK_SIZE); i++) {
    uint64_t number_of_draws_with_exactly_i_of_letter =
        inference_results_get_subtotal(inference_results, inference_stat_type,
                                       letter, i, INFERENCE_SUBTOTAL_DRAW);
    if (number_of_draws_with_exactly_i_of_letter > 0) {
      stat_push(stat, i, number_of_draws_with_exactly_i_of_letter);
    }
  }
  // Add the zero case to the stat
  // We do not have direct stats for when the letter
  // was never drawn so we infer it here
  uint64_t number_of_draws_without_letter =
      stat_get_num_samples(inference_results_get_equity_values(
          inference_results, inference_stat_type)) -
      stat_get_num_samples(stat);
  stat_push(stat, 0, number_of_draws_without_letter);
}

// The draws of every rack the target could have held: the sum, over each way
// to fill the rack's number_of_tiles_to_draw unseen tiles from pool, of the
// draws inference counts for that rack (get_number_of_draws_for_rack), which
// for a letter with pool_count unseen, known_count known and drawn_count
// drawn is choose(pool_count + known_count, known_count + drawn_count). With
// no known tiles this is the number of ways to draw the tiles from the pool.
// Summed one letter at a time: draws_by_tiles[tiles] is the sum over the
// letters so far for racks with that many drawn tiles.
static double get_draws_of_every_rack(const Rack *pool,
                                      const Rack *known_unplayed_tiles,
                                      int number_of_tiles_to_draw) {
  double draws_by_tiles[(RACK_SIZE) + 1] = {0.0};
  draws_by_tiles[0] = 1.0;
  const int dist_size = rack_get_dist_size(pool);
  for (int ml = 0; ml < dist_size; ml++) {
    const int pool_count = rack_get_letter(pool, ml);
    const int known_count = rack_get_letter(known_unplayed_tiles, ml);
    if (pool_count == 0 && known_count == 0) {
      continue;
    }
    // From the most tiles down, so that each entry read is still the sum
    // without this letter.
    for (int tiles = number_of_tiles_to_draw; tiles >= 0; tiles--) {
      double draws = 0.0;
      for (int drawn_count = 0;
           drawn_count <= pool_count && drawn_count <= tiles; drawn_count++) {
        draws += draws_by_tiles[tiles - drawn_count] *
                 (double)choose((uint64_t)pool_count + (uint64_t)known_count,
                                (uint64_t)known_count + (uint64_t)drawn_count);
      }
      draws_by_tiles[tiles] = draws;
    }
  }
  return draws_by_tiles[number_of_tiles_to_draw];
}

double
inference_results_get_divergence_from_draws(const InferenceResults *results) {
  const AliasMethod *alias_method = results->alias_method;
  if (alias_method == NULL || results->interrupted ||
      alias_method->num_items == 0 || alias_method->total_item_count == 0) {
    return -1.0;
  }
  const int number_of_tiles_to_draw =
      (RACK_SIZE)-rack_get_total_letters(&results->target_played_tiles) -
      rack_get_total_letters(&results->target_known_unplayed_tiles);
  if (number_of_tiles_to_draw < 0) {
    return -1.0;
  }
  const double total_draws = get_draws_of_every_rack(
      &results->bag_as_rack, &results->target_known_unplayed_tiles,
      number_of_tiles_to_draw);
  if (total_draws <= 0.0) {
    return -1.0;
  }
  double divergence = 0.0;
  if (alias_method->use_weights) {
    double *probabilities =
        malloc_or_die(sizeof(double) * alias_method->num_items);
    alias_method_get_sample_probabilities(alias_method, probabilities);
    for (uint32_t item_idx = 0; item_idx < alias_method->num_items;
         item_idx++) {
      const double probability = probabilities[item_idx];
      const uint32_t draws = alias_method->items[item_idx].count;
      if (probability > 0.0 && draws > 0) {
        divergence +=
            probability * log(probability * total_draws / (double)draws);
      }
    }
    free(probabilities);
  } else {
    // Every admitted rack keeps its share of the draws admitted.
    divergence = log(total_draws / (double)alias_method->total_item_count);
  }
  // Rounding can leave a divergence of 0 slightly below it.
  return divergence > 0.0 ? divergence : 0.0;
}

// Whether an exchange's leave is listed before another: the likelier first,
// and of two as likely the one drawn more. Leaves equal in both stay in the
// order of the alias method's items, which is no accident of the threads.
static bool exchange_leave_is_before(const InferredExchangeLeave *leave,
                                     const InferredExchangeLeave *other) {
  if (leave->probability != other->probability) {
    return leave->probability > other->probability;
  }
  return leave->draws > other->draws;
}

int inference_results_get_exchange_leaves(const InferenceResults *results,
                                          int max_leaves,
                                          InferredExchangeLeave *leaves,
                                          uint64_t *num_distinct_leaves) {
  *num_distinct_leaves = 0;
  const AliasMethod *am = results->alias_method;
  if (am == NULL || !alias_method_has_exchanged_racks(am) ||
      am->num_items == 0 || am->total_item_count == 0) {
    return 0;
  }
  // Generating the tables replaced the items' weights, which the tables give
  // back. Without weights the draws are the likelihood, and are exact.
  double *probabilities = NULL;
  if (am->use_weights) {
    probabilities = malloc_or_die(sizeof(double) * am->num_items);
    alias_method_get_sample_probabilities(am, probabilities);
  }
  int num_leaves = 0;
  uint32_t item_idx = 0;
  while (item_idx < am->num_items) {
    // It also sorted the items by leave, so a leave's are together.
    InferredExchangeLeave next = {.leave = am->items[item_idx].rack};
    for (; item_idx < am->num_items &&
           memcmp(&am->items[item_idx].rack, &next.leave, sizeof(next.leave)) ==
               0;
         item_idx++) {
      next.draws += am->items[item_idx].count;
      if (probabilities != NULL) {
        next.probability += probabilities[item_idx];
      }
    }
    if (probabilities == NULL) {
      next.probability = (double)next.draws / (double)am->total_item_count;
    }
    (*num_distinct_leaves)++;
    int insert_idx = num_leaves;
    while (insert_idx > 0 &&
           exchange_leave_is_before(&next, &leaves[insert_idx - 1])) {
      insert_idx--;
    }
    if (insert_idx >= max_leaves) {
      continue;
    }
    if (num_leaves < max_leaves) {
      num_leaves++;
    }
    memmove(&leaves[insert_idx + 1], &leaves[insert_idx],
            sizeof(InferredExchangeLeave) *
                (size_t)(num_leaves - 1 - insert_idx));
    leaves[insert_idx] = next;
  }
  free(probabilities);
  return num_leaves;
}

// Gets the probability that the target has at least
// 'minimum' of 'this_letter' on their rack assuming
// a uniform random distribution.
double get_probability_for_random_minimum_draw(
    const Rack *bag_as_rack, const Rack *target_rack, MachineLetter this_letter,
    int minimum, int number_of_target_played_tiles) {
  const uint16_t number_of_this_letters_already_on_rack =
      rack_get_letter(target_rack, this_letter);
  int minimum_adjusted_for_partial_rack =
      minimum - (int)number_of_this_letters_already_on_rack;
  // If the partial leave already has the minimum
  // number of letters, the probability is trivially 1.
  if (minimum_adjusted_for_partial_rack <= 0) {
    return 1;
  }
  const uint8_t total_number_of_letters_in_bag =
      rack_get_total_letters(bag_as_rack);
  const uint8_t total_number_of_letters_on_rack =
      rack_get_total_letters(target_rack);
  int number_of_this_letter_in_bag =
      (int)rack_get_letter(bag_as_rack, this_letter);

  // If there are not enough letters to meet the minimum, the probability
  // is trivially 0.
  if (number_of_this_letter_in_bag < minimum_adjusted_for_partial_rack) {
    return 0;
  }

  int total_number_of_letters_to_draw =
      (RACK_SIZE) -
      (total_number_of_letters_on_rack + number_of_target_played_tiles);

  // If the player is emptying the bag and there are the minimum
  // number of leaves remaining, the probability is trivially 1.
  if (total_number_of_letters_in_bag <= total_number_of_letters_to_draw) {
    return 1;
  }

  uint64_t total_draws =
      choose(total_number_of_letters_in_bag, total_number_of_letters_to_draw);
  if (total_draws == 0) {
    return 0;
  }
  int number_of_other_letters_in_bag =
      total_number_of_letters_in_bag - number_of_this_letter_in_bag;
  uint64_t total_draws_for_this_letter_minimum = 0;
  for (int i = minimum_adjusted_for_partial_rack;
       i <= total_number_of_letters_to_draw; i++) {
    total_draws_for_this_letter_minimum +=
        choose(number_of_this_letter_in_bag, i) *
        choose(number_of_other_letters_in_bag,
               total_number_of_letters_to_draw - i);
  }

  return ((double)total_draws_for_this_letter_minimum) / (double)total_draws;
}