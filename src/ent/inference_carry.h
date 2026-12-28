#ifndef INFERENCE_CARRY_H
#define INFERENCE_CARRY_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Carry-over of an inference between a player's turns.
//
// An inference of a player's play weighs each rack they might have held by
// the ways to draw it and by how well the play fits it. The tiles they kept
// are most of their next rack, so what one turn says about the tiles kept
// bears on the next turn's racks, and the next inference would otherwise
// start again from the draw alone.
//
// An InferenceCarry holds, for each player whose plays are inferred (the
// target), a table with one slot for each leave of the target's KLV. After an
// inference the slot of a leave the target may have kept holds that leave's
// weight over the number of ways to draw it: how much more or less likely
// than chance the play made it. The target's next inference multiplies each
// rack's weight by the mean of the table over the ways to choose which of the
// rack's tiles were the ones kept, plus a small floor (see
// INFERENCE_CARRY_FLOOR_FRACTION), and writes the table for the turn after.
// Only softmax inferences (a temperature above 0) carry over.
//
// The table is only right for the target's next play. With a game history,
// inference keeps it right by itself: it brings the table up to the play
// before the one inferred, inferring earlier plays again where it has to. A
// caller that infers without a game history (autoplay) must say when the
// table no longer applies: inference_carry_reset for a new game, and
// inference_carry_break when a play of the target's other than a pass went by
// without being inferred.

// A float's bits, so that inference workers add to a slot without a lock.
typedef _Atomic uint32_t InferenceCarrySlot;

typedef struct InferenceCarry InferenceCarry;

InferenceCarry *inference_carry_create(void);
void inference_carry_destroy(InferenceCarry *carry);

// Forgets both players' tables.
void inference_carry_reset(InferenceCarry *carry);
// Forgets the target's table.
void inference_carry_break(InferenceCarry *carry, int target_index);

// How many of the target's plays inferences have brought the table up to
// date with, in all, whether or not the play left anything to carry over:
// for tests and diagnostics, which tell from it how many plays an inference
// inferred again to catch up.
uint64_t inference_carry_get_plays_inferred(const InferenceCarry *carry,
                                            int target_index);

// The rest is for inference itself.

// The target's table from their last inferred play, when there is one and it
// has number_of_leaves slots, with the number of tiles kept on that play and
// the floor; otherwise NULL.
const InferenceCarrySlot *inference_carry_get_table(const InferenceCarry *carry,
                                                    int target_index,
                                                    uint32_t number_of_leaves,
                                                    int *tiles_kept,
                                                    double *floor);
// A zeroed table of number_of_leaves slots for the play being inferred. The
// target's current table stays as it is until the next one is finished.
InferenceCarrySlot *inference_carry_start_next_table(InferenceCarry *carry,
                                                     int target_index,
                                                     uint32_t number_of_leaves);
// Makes the table started the target's table, for a play that kept tiles_kept
// tiles, or leaves the target without a table when nothing was written to it
// or the play kept no tiles or all of them. key names the play (see
// inference_carry_get_key).
void inference_carry_finish_next_table(InferenceCarry *carry, int target_index,
                                       int tiles_kept, uint64_t key);
// Leaves the target without a table as of the play key names.
void inference_carry_break_at_key(InferenceCarry *carry, int target_index,
                                  uint64_t key);
// The key of the play that the target's table, or lack of one, is up to date
// with, or 0 when that is not known.
uint64_t inference_carry_get_key(const InferenceCarry *carry, int target_index);

static inline float inference_carry_slot_load(const InferenceCarrySlot *slot) {
  const uint32_t bits = atomic_load_explicit(slot, memory_order_relaxed);
  float value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

static inline void inference_carry_slot_add(InferenceCarrySlot *slot,
                                            float amount) {
  uint32_t old_bits = atomic_load_explicit(slot, memory_order_relaxed);
  while (true) {
    float value;
    memcpy(&value, &old_bits, sizeof(value));
    value += amount;
    uint32_t new_bits;
    memcpy(&new_bits, &value, sizeof(value));
    if (atomic_compare_exchange_weak_explicit(slot, &old_bits, new_bits,
                                              memory_order_relaxed,
                                              memory_order_relaxed)) {
      return;
    }
  }
}

#endif
