#ifndef INFERENCE_CARRY_SLOT_H
#define INFERENCE_CARRY_SLOT_H

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

// A leave's place in a carry-over table (see inference_carry.h): a float's
// bits, so that inference workers add to a slot without a lock.
typedef _Atomic uint32_t InferenceCarrySlot;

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

static inline void inference_carry_slot_store(InferenceCarrySlot *slot,
                                              float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  atomic_store_explicit(slot, bits, memory_order_relaxed);
}

#endif
