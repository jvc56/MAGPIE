#ifndef INFERENCE_CARRY_MODEL_H
#define INFERENCE_CARRY_MODEL_H

#include "../def/letter_distribution_defs.h"
#include "../util/string_util.h"
#include "inference_carry_slot.h"
#include "klv.h"
#include <stdbool.h>
#include <stdint.h>

// A carry-over table (see inference_carry.h) in a few hundred bytes, for
// another process to go on from: the logarithm of a leave's weight as a sum
// of a term for each tile, a term for each pair of tiles, and the leave's KLV
// value times a coefficient. A pair of the same tile counts once for each two
// of them.
//
// A table's weights are what a play says about the tiles kept: about
// exp(-loss / temperature), where the loss is what the best play of the rack
// was worth over the play made, the leave's value included. The pairs stand in
// for the best play. The play's own score is the same for every leave, so it
// makes no difference.
//
// The terms are the ones whose leaves come closest to the table's (the least
// Kullback-Leibler divergence), each rounded to one of CARRY_MODEL_LEVELS
// steps to either side of zero.
typedef struct InferenceCarryModel {
  // The play the table is of (see inference_carry_get_shared_key).
  uint64_t shared_key;
  int tiles_kept;
  int ld_size;
  // The tiles that the ones kept were drawn from.
  int pool[MAX_ALPHABET_SIZE];
  // What makes the mean weight 1 over the ways to draw a leave.
  double intercept;
  // For each point of the leave's value.
  double leave_value;
  double tile_step;
  double pair_step;
  int tile[MAX_ALPHABET_SIZE];
  // Of tiles first and second with first <= second.
  int pair[MAX_ALPHABET_SIZE][MAX_ALPHABET_SIZE];
} InferenceCarryModel;

// Fits the model to a table of the KLV's leaves, for a play that kept
// tiles_kept of the tiles in pool. Returns false if there is nothing to fit.
bool inference_carry_model_fit(const InferenceCarrySlot *table, const KLV *klv,
                               int tiles_kept, const int *pool, int ld_size,
                               uint64_t shared_key, InferenceCarryModel *model);

// Writes the model's weights to a zeroed table of the KLV's leaves.
void inference_carry_model_fill(const InferenceCarryModel *model,
                                const KLV *klv, InferenceCarrySlot *table);

// The model as a line of text, and back. Terms are written only for tiles in
// the pool. Returns false if the text isn't such a line, for an alphabet of
// ld_size letters: it may come from another version, or from anyone.
void string_builder_add_inference_carry_model(StringBuilder *sb,
                                              const InferenceCarryModel *model);
bool inference_carry_model_parse(const char *text, int ld_size,
                                 InferenceCarryModel *model);

#endif
