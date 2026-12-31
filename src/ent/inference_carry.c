#include "inference_carry.h"

#include "../def/inference_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../util/io_util.h"
#include "inference_carry_model.h"
#include "inference_carry_slot.h"
#include "klv.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// One target's tables: the current one, from their last inferred play, and
// the one the inference of their next play writes.
typedef struct InferenceCarryChain {
  InferenceCarrySlot *tables[2];
  uint32_t number_of_leaves;
  int current_table_index;
  // The tiles kept on the play of the current table, or 0 without one.
  int tiles_kept;
  double floor;
  uint64_t key;
  // The plays of the target's that inferences brought the table up to date
  // with (inference_carry_get_plays_inferred).
  uint64_t plays_inferred;
  uint64_t plays_restored;
  // Of the current table, or a shared key of 0 (see
  // inference_carry_describe_table).
  uint64_t shared_key;
  int pool[MAX_ALPHABET_SIZE];
  int ld_size;
  // The saved model, or NULL.
  InferenceCarryModel *saved_model;
} InferenceCarryChain;

struct InferenceCarry {
  InferenceCarryChain chains[2];
};

InferenceCarry *inference_carry_create(void) {
  return calloc_or_die(1, sizeof(InferenceCarry));
}

void inference_carry_destroy(InferenceCarry *carry) {
  if (!carry) {
    return;
  }
  for (int target_index = 0; target_index < 2; target_index++) {
    free(carry->chains[target_index].tables[0]);
    free(carry->chains[target_index].tables[1]);
    free(carry->chains[target_index].saved_model);
  }
  free(carry);
}

static void inference_carry_chain_break(InferenceCarryChain *chain,
                                        uint64_t key) {
  chain->tiles_kept = 0;
  chain->floor = 0;
  chain->key = key;
  chain->shared_key = 0;
}

void inference_carry_break_at_key(InferenceCarry *carry, int target_index,
                                  uint64_t key) {
  InferenceCarryChain *chain = &carry->chains[target_index];
  inference_carry_chain_break(chain, key);
  // An inference's play, which leaves nothing to carry over.
  chain->plays_inferred++;
}

void inference_carry_break(InferenceCarry *carry, int target_index) {
  inference_carry_chain_break(&carry->chains[target_index], 0);
}

void inference_carry_reset(InferenceCarry *carry) {
  for (int target_index = 0; target_index < 2; target_index++) {
    inference_carry_break(carry, target_index);
    free(carry->chains[target_index].saved_model);
    carry->chains[target_index].saved_model = NULL;
  }
}

const InferenceCarrySlot *inference_carry_get_table(const InferenceCarry *carry,
                                                    int target_index,
                                                    uint32_t number_of_leaves,
                                                    int *tiles_kept,
                                                    double *floor) {
  const InferenceCarryChain *chain = &carry->chains[target_index];
  if (chain->tiles_kept == 0 || chain->number_of_leaves != number_of_leaves) {
    return NULL;
  }
  *tiles_kept = chain->tiles_kept;
  *floor = chain->floor;
  return chain->tables[chain->current_table_index];
}

InferenceCarrySlot *
inference_carry_start_next_table(InferenceCarry *carry, int target_index,
                                 uint32_t number_of_leaves) {
  InferenceCarryChain *chain = &carry->chains[target_index];
  if (chain->number_of_leaves != number_of_leaves || chain->tables[0] == NULL) {
    // Another KLV's leaves: the current table says nothing about them.
    free(chain->tables[0]);
    free(chain->tables[1]);
    chain->tables[0] =
        malloc_or_die(sizeof(InferenceCarrySlot) * (size_t)number_of_leaves);
    chain->tables[1] =
        malloc_or_die(sizeof(InferenceCarrySlot) * (size_t)number_of_leaves);
    chain->number_of_leaves = number_of_leaves;
    chain->current_table_index = 0;
    inference_carry_break(carry, target_index);
  }
  InferenceCarrySlot *next_table =
      chain->tables[1 - chain->current_table_index];
  for (uint32_t leave_idx = 0; leave_idx < number_of_leaves; leave_idx++) {
    atomic_init(&next_table[leave_idx], 0);
  }
  return next_table;
}

static void inference_carry_chain_finish(InferenceCarryChain *chain,
                                         int tiles_kept, uint64_t key) {
  const InferenceCarrySlot *next_table =
      chain->tables[1 - chain->current_table_index];
  float largest_weight = 0;
  for (uint32_t leave_idx = 0; leave_idx < chain->number_of_leaves;
       leave_idx++) {
    const float weight = inference_carry_slot_load(&next_table[leave_idx]);
    if (weight > largest_weight) {
      largest_weight = weight;
    }
  }
  if (largest_weight <= 0 || tiles_kept <= 0 || tiles_kept >= (RACK_SIZE)) {
    inference_carry_chain_break(chain, key);
    return;
  }
  chain->current_table_index = 1 - chain->current_table_index;
  chain->tiles_kept = tiles_kept;
  chain->floor = INFERENCE_CARRY_FLOOR_FRACTION * (double)largest_weight;
  chain->key = key;
  chain->shared_key = 0;
}

void inference_carry_finish_next_table(InferenceCarry *carry, int target_index,
                                       int tiles_kept, uint64_t key) {
  InferenceCarryChain *chain = &carry->chains[target_index];
  chain->plays_inferred++;
  inference_carry_chain_finish(chain, tiles_kept, key);
}

uint64_t inference_carry_get_key(const InferenceCarry *carry,
                                 int target_index) {
  return carry->chains[target_index].key;
}

uint64_t inference_carry_get_plays_inferred(const InferenceCarry *carry,
                                            int target_index) {
  return carry->chains[target_index].plays_inferred;
}

uint64_t inference_carry_get_plays_restored(const InferenceCarry *carry,
                                            int target_index) {
  return carry->chains[target_index].plays_restored;
}

uint64_t inference_carry_get_shared_key(const InferenceCarry *carry,
                                        int target_index) {
  return carry->chains[target_index].shared_key;
}

void inference_carry_describe_table(InferenceCarry *carry, int target_index,
                                    uint64_t shared_key, const int *pool,
                                    int ld_size) {
  InferenceCarryChain *chain = &carry->chains[target_index];
  if (chain->tiles_kept == 0) {
    return;
  }
  chain->shared_key = shared_key;
  memcpy(chain->pool, pool, sizeof(int) * (size_t)ld_size);
  chain->ld_size = ld_size;
}

bool inference_carry_get_model(const InferenceCarry *carry, int target_index,
                               const KLV *klv, InferenceCarryModel *model) {
  const InferenceCarryChain *chain = &carry->chains[target_index];
  return chain->shared_key != 0 && klv != NULL &&
         chain->number_of_leaves == klv_get_number_of_leaves(klv) &&
         inference_carry_model_fit(chain->tables[chain->current_table_index],
                                   klv, chain->tiles_kept, chain->pool,
                                   chain->ld_size, chain->shared_key, model);
}

void inference_carry_set_saved_model(InferenceCarry *carry, int target_index,
                                     const InferenceCarryModel *model) {
  InferenceCarryChain *chain = &carry->chains[target_index];
  if (chain->saved_model == NULL) {
    chain->saved_model = malloc_or_die(sizeof(InferenceCarryModel));
  }
  *chain->saved_model = *model;
}

bool inference_carry_has_saved_model(const InferenceCarry *carry,
                                     int target_index) {
  return carry->chains[target_index].saved_model != NULL;
}

bool inference_carry_restore_table(InferenceCarry *carry, int target_index,
                                   const KLV *klv, uint64_t shared_key,
                                   uint64_t key) {
  InferenceCarryChain *chain = &carry->chains[target_index];
  const InferenceCarryModel *model = chain->saved_model;
  if (model == NULL || model->shared_key != shared_key || klv == NULL) {
    return false;
  }
  inference_carry_model_fill(
      model, klv,
      inference_carry_start_next_table(carry, target_index,
                                       klv_get_number_of_leaves(klv)));
  inference_carry_chain_finish(chain, model->tiles_kept, key);
  if (chain->tiles_kept == 0) {
    return false;
  }
  inference_carry_describe_table(carry, target_index, shared_key, model->pool,
                                 model->ld_size);
  chain->plays_restored++;
  return true;
}
