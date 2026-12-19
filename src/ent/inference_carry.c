#include "inference_carry.h"

#include "../def/inference_defs.h"
#include "../def/rack_defs.h"
#include "../util/io_util.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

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
  }
  free(carry);
}

static void inference_carry_chain_break(InferenceCarryChain *chain,
                                        uint64_t key) {
  chain->tiles_kept = 0;
  chain->floor = 0;
  chain->key = key;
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
  inference_carry_break(carry, 0);
  inference_carry_break(carry, 1);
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

void inference_carry_finish_next_table(InferenceCarry *carry, int target_index,
                                       int tiles_kept, uint64_t key) {
  InferenceCarryChain *chain = &carry->chains[target_index];
  chain->plays_inferred++;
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
}

uint64_t inference_carry_get_key(const InferenceCarry *carry,
                                 int target_index) {
  return carry->chains[target_index].key;
}

uint64_t inference_carry_get_plays_inferred(const InferenceCarry *carry,
                                            int target_index) {
  return carry->chains[target_index].plays_inferred;
}
