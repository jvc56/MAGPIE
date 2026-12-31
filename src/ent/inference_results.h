#ifndef INFERENCE_RESULTS_H
#define INFERENCE_RESULTS_H

#include "../def/inference_defs.h"
#include "alias_method.h"
#include "encoded_rack.h"
#include "leave_rack.h"
#include "rack.h"
#include "stats.h"
#include <stdint.h>

typedef struct InferenceResults InferenceResults;

InferenceResults *inference_results_create(AliasMethod *alias_method);
InferenceResults *
inference_results_duplicate(const InferenceResults *inference_results);
void inference_results_destroy(InferenceResults *inference_results);
void inference_results_reset(InferenceResults *results, int leave_list_capacity,
                             int ld_size);
void inference_results_finalize(const Rack *target_played_tiles,
                                const Rack *target_known_unplayed_tiles,
                                const Rack *bag_as_rack,
                                InferenceResults *results, Equity target_score,
                                int target_number_of_tiles_exchanged,
                                Equity equity_margin, bool interrupted);

int inference_results_get_target_number_of_tiles_exchanged(
    const InferenceResults *results);
Equity inference_results_get_target_score(const InferenceResults *results);
Equity inference_results_get_equity_margin(const InferenceResults *results);
double inference_results_get_elapsed_seconds(const InferenceResults *results);
void inference_results_set_elapsed_seconds(InferenceResults *results,
                                           double seconds);

// What the inference went by of the target's use of the doubling cube (see
// inference_cube.h); all false if it went by none.
typedef struct InferenceCubeUse {
  bool goes_by_double;
  bool doubled;
  bool goes_by_accept;
} InferenceCubeUse;

InferenceCubeUse
inference_results_get_cube_use(const InferenceResults *results);
void inference_results_set_cube_use(InferenceResults *results,
                                    InferenceCubeUse cube_use);

Equity inference_results_get_temperature(const InferenceResults *results);
void inference_results_set_temperature(InferenceResults *results,
                                       Equity temperature);
void inference_results_set_valid_for_current_game_state(
    InferenceResults *results, bool valid);
bool inference_results_get_valid_for_current_game_state(
    const InferenceResults *results);
bool inference_results_get_interrupted(const InferenceResults *results);
const Rack *
inference_results_get_target_played_tiles(const InferenceResults *results);
const Rack *inference_results_get_target_known_unplayed_tiles(
    const InferenceResults *results);
const Rack *inference_results_get_bag_as_rack(const InferenceResults *results);

Stat *inference_results_get_equity_values(InferenceResults *results,
                                          inference_stat_t inference_stat_type);
uint64_t inference_results_get_subtotal(const InferenceResults *results,
                                        inference_stat_t inference_stat_type,
                                        MachineLetter letter,
                                        int number_of_letters,
                                        inference_subtotal_t subtotal_type);

void inference_results_add_to_letter_subtotal(
    InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int number_of_letters,
    inference_subtotal_t subtotal_type, uint64_t delta);
uint64_t inference_results_get_subtotal_sum_with_minimum(
    const InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int minimum_number_of_letters,
    int subtotal_index_offset);
double inference_results_get_weight_subtotal(
    const InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int number_of_letters);
void inference_results_add_to_letter_weight_subtotal(
    InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int number_of_letters, double weight_delta);
double inference_results_get_weight_subtotal_sum_with_minimum(
    const InferenceResults *results, inference_stat_t inference_stat_type,
    MachineLetter letter, int minimum_number_of_letters);
LeaveRackList *inference_results_get_leave_rack_list(
    const InferenceResults *inference_results);
AliasMethod *
inference_results_get_alias_method(const InferenceResults *inference_results);
void inference_results_add_subtotals(InferenceResults *result_being_added,
                                     InferenceResults *result_being_updated);
void inference_results_set_stat_for_letter(InferenceResults *inference_results,
                                           inference_stat_t inference_stat_type,
                                           Stat *stat, MachineLetter letter);
// How far a finished inference moved from knowing nothing: the
// Kullback-Leibler divergence, in nats, of its distribution over the racks
// the target could have held (the one a sim samples from) from the draw
// prior, in which a rack's probability is its share of the draws of every
// such rack. The exponential of its negative is the share of those draws the
// inference is in effect left with; under a hard margin that is exactly the
// share of the draws it admitted. Returns a negative number when there is
// none to give: the inference found no racks or was interrupted, or the
// results have no alias method (a duplicate).
double
inference_results_get_divergence_from_draws(const InferenceResults *results);

// A leave an exchange may have kept, over every rack that would have kept it.
typedef struct InferredExchangeLeave {
  EncodedRack leave;
  uint64_t draws;
  // Its part of the inference's likelihood of every leave together.
  double probability;
} InferredExchangeLeave;

// The likeliest leaves of a finished inference of an exchange, likeliest
// first: at most max_leaves of them, written to leaves. Returns how many it
// wrote and sets num_distinct_leaves to how many there are. The leave rack
// list instead has an entry for each rack inferred, so a leave kept from
// several is in it several times. Zero of both for the results of a tile
// placement, and for a duplicate, which has no alias method.
int inference_results_get_exchange_leaves(const InferenceResults *results,
                                          int max_leaves,
                                          InferredExchangeLeave *leaves,
                                          uint64_t *num_distinct_leaves);
double get_probability_for_random_minimum_draw(
    const Rack *bag_as_rack, const Rack *target_rack, MachineLetter this_letter,
    int minimum, int number_of_target_played_tiles);

#endif