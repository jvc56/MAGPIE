#ifndef TRANSPOSITION_TABLE_H
#define TRANSPOSITION_TABLE_H

#include "../compat/memory_info.h"
#include "zobrist.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// 16-byte entries for lockless hashing on all platforms
#define TTENTRY_SIZE_BYTES 16

// Entries are grouped into buckets that share an index and fill one cache line
// (4 x 16 bytes). A bucket is searched linearly on lookup and a store replaces
// the shallowest entry in it, so a deep entry is not evicted by a shallow one
// that happens to map to the same slot.
#ifndef TT_BUCKET_POWER
#define TT_BUCKET_POWER 2
#endif
#define TT_BUCKET_SIZE (1 << TT_BUCKET_POWER)
// The diagnostic counters are updated on every lookup and store. When many
// threads share a table that write contention costs ~8% of endgame solve time,
// so release builds (NDEBUG) skip it; test and dev builds keep the counters.
#ifdef NDEBUG
#define TT_STAT(x) ((void)0)
#else
#define TT_STAT(x) x
#endif
#define TT_STORED_HASH_MASK ((1ULL << 40) - 1)

enum {
  TT_EXACT = 0x01,
  TT_LOWER = 0x02,
  TT_UPPER = 0x03,
  DEPTH_MASK = ((1 << 6) - 1),
  // ABDADA nproc table: use a smaller table than TT to reduce memory and
  // improve cache locality. Collisions just cause extra deferrals.
  NPROC_SIZE_POWER = 18, // 2^18 = 256K entries
  NPROC_SIZE = (1 << NPROC_SIZE_POWER),
  NPROC_MASK = (NPROC_SIZE - 1),
  // A table starts with at most this many buckets in use (2^21, 128 MB) and
  // doubles them as it fills, up to its full size (see
  // transposition_table_grow).
  TT_START_INDEX_BITS = 21,
  // One in 2^TT_FILL_SAMPLE_POWER stores is counted toward how full the
  // buckets in use are, so that threads sharing a table seldom write the count.
  TT_FILL_SAMPLE_POWER = 10,
};

typedef struct TTEntry {
  uint32_t top_4_bytes; // Bits [63:32] of hash
  int16_t score;
  uint8_t fifth_byte; // Bits [31:24] of hash (40 stored bits total)
  uint8_t flag_and_depth;
  uint64_t tiny_move;
} TTEntry;

static_assert(sizeof(TTEntry) == TTENTRY_SIZE_BYTES,
              "TTEntry must be exactly 16 bytes for lockless hashing");

inline static uint8_t ttentry_flag(TTEntry t) { return t.flag_and_depth >> 6; }

inline static uint8_t ttentry_depth(TTEntry t) {
  return t.flag_and_depth & DEPTH_MASK;
}

inline static int16_t ttentry_score(TTEntry t) { return t.score; }

inline static bool ttentry_valid(TTEntry t) { return ttentry_flag(t) != 0; }

inline static uint64_t ttentry_move(TTEntry t) { return t.tiny_move; }

inline static void ttentry_reset(TTEntry *t) {
  t->top_4_bytes = 0;
  t->score = 0;
  t->fifth_byte = 0;
  t->flag_and_depth = 0;
  t->tiny_move = 0;
}

typedef struct TranspositionTable {
  _Atomic uint64_t *table; // Pairs of uint64_t for lockless hashing
  atomic_uchar *nproc; // ABDADA: small table for tracking concurrent searches
  void *table_allocation; // what to free; table is aligned within it
  int size_power_of_2;    // log2 of the number of entries, once fully grown
  int index_bits;         // log2 of the number of buckets, once fully grown
  // The low hash_shift bits of a hash are in no entry: they always pick the
  // bucket. An entry stores the 40 bits above them.
  int hash_shift;
  // The buckets in use less one: 2^hash_shift of them at first.
  _Atomic uint64_t bucket_mask;
  // Entries stored to an empty slot, one in 2^TT_FILL_SAMPLE_POWER counted.
  _Atomic uint64_t sampled_fills;
  atomic_bool growing;
  Zobrist *zobrist;
  // Diagnostic counters, maintained only when NDEBUG is not defined (see
  // TT_STAT).
  atomic_int created;
  atomic_int hits;
  atomic_int lookups;
  atomic_int t2_collisions;
} TranspositionTable;

// Puts the first buckets in use, with nothing in them.
static inline void tt_start_small(TranspositionTable *tt) {
  tt->hash_shift = tt->index_bits < TT_START_INDEX_BITS ? tt->index_bits
                                                        : TT_START_INDEX_BITS;
  atomic_init(&tt->bucket_mask, ((uint64_t)1 << tt->hash_shift) - 1);
  atomic_init(&tt->sampled_fills, 0);
  atomic_init(&tt->growing, false);
}

// The power of two of the entries a table of fraction_of_memory of the
// search memory budget holds: the largest power of two that fits, before any
// minimum.
static inline int transposition_table_size_power(double fraction_of_memory) {
  const uint64_t total_memory = get_search_memory_budget_base();
  uint64_t desired_n_elems =
      (uint64_t)(fraction_of_memory *
                 ((double)(total_memory) / (double)TTENTRY_SIZE_BYTES));
  // find biggest power of 2 lower than desired.
  int size_required = 0;
  while (desired_n_elems >>= 1) {
    size_required++;
  }
  return size_required;
}

// The memory a table of fraction_of_memory takes: as little as half that
// fraction, the table being a power of two. None for no fraction.
static inline uint64_t transposition_table_bytes(double fraction_of_memory) {
  if (fraction_of_memory <= 0) {
    return 0;
  }
  return (uint64_t)TTENTRY_SIZE_BYTES
         << transposition_table_size_power(fraction_of_memory);
}

static inline TranspositionTable *
transposition_table_create_with_minimum(double fraction_of_memory,
                                        int minimum_size_power) {
  TranspositionTable *tt = malloc_or_die(sizeof(TranspositionTable));

  uint64_t total_memory = get_search_memory_budget_base();
  tt->size_power_of_2 = transposition_table_size_power(fraction_of_memory);

  // Platform-specific minimum table size
  if (tt->size_power_of_2 < minimum_size_power) {
    tt->size_power_of_2 = minimum_size_power;
    log_warn("TT size clamped to minimum: 2^%d elements (%d KiB)",
             minimum_size_power,
             (1 << minimum_size_power) * TTENTRY_SIZE_BYTES / 1024);
  }
  int num_elems = 1 << tt->size_power_of_2;
  size_t memory_mb = ((size_t)TTENTRY_SIZE_BYTES * num_elems) / (1024 * 1024);
  log_info("Creating transposition table. System memory: %llu, TT size: 2^%d "
           "(elements: %d, memory: %zu MB)",
           (unsigned long long)total_memory, tt->size_power_of_2, num_elems,
           memory_mb);
  tt->index_bits = tt->size_power_of_2 - TT_BUCKET_POWER;
  tt_start_small(tt);
  // The whole table is reserved here, so that growing it moves nothing, but a
  // large calloc is zero pages the system fills in as they are first touched:
  // a short solve pays for the buckets it uses, not for gigabytes it does not.
  const size_t alignment = TT_BUCKET_SIZE * TTENTRY_SIZE_BYTES;
  tt->table_allocation = calloc_or_die(
      ((size_t)TTENTRY_SIZE_BYTES * num_elems) + alignment, sizeof(char));
  tt->table =
      (_Atomic uint64_t *)(((uintptr_t)tt->table_allocation + alignment - 1) &
                           ~(uintptr_t)(alignment - 1));
  // ABDADA: allocate smaller nproc table for tracking concurrent searches
  // Using a smaller table (256K vs millions) improves cache locality
  tt->nproc = (atomic_uchar *)malloc_or_die(sizeof(atomic_uchar) * NPROC_SIZE);
  for (int i = 0; i < NPROC_SIZE; i++) {
    atomic_init(&tt->nproc[i], 0);
  }
  tt->zobrist = zobrist_create(12345); // Fixed seed for determinism
  atomic_init(&tt->created, 0);
  atomic_init(&tt->hits, 0);
  atomic_init(&tt->lookups, 0);
  atomic_init(&tt->t2_collisions, 0);
  return tt;
}

static inline TranspositionTable *
transposition_table_create(double fraction_of_memory) {
  return transposition_table_create_with_minimum(fraction_of_memory,
                                                 TT_MIN_SIZE_POWER);
}

static inline void transposition_table_reset(TranspositionTable *tt) {
  // This function resets the transposition table. If you want to reallocate
  // space for it, destroy and recreate it with the new space.
  // Only the buckets in use have ever been written.
  const uint64_t num_buckets =
      atomic_load_explicit(&tt->bucket_mask, memory_order_relaxed) + 1;
  memset(tt->table, 0,
         (size_t)num_buckets * TT_BUCKET_SIZE * TTENTRY_SIZE_BYTES);
  tt_start_small(tt);
  // ABDADA: reset nproc counters (smaller table)
  for (int i = 0; i < NPROC_SIZE; i++) {
    atomic_store_explicit(&tt->nproc[i], 0, memory_order_relaxed);
  }
  atomic_store(&tt->created, 0);
  atomic_store(&tt->hits, 0);
  atomic_store(&tt->lookups, 0);
  atomic_store(&tt->t2_collisions, 0);
}

// Lockless hashing (Hyatt 1999): each TTEntry is stored as two 8-byte halves
// with the key half XOR'd against the data half. Each half is loaded
// atomically (relaxed ordering) so it is internally consistent. If a
// concurrent write causes a torn read (halves from different writes), the XOR
// produces invalid hash bits and the check rejects the entry, preventing
// incorrect alpha-beta pruning from corrupted TT data.
static inline TTEntry tt_load_slot(const _Atomic uint64_t *slot) {
  uint64_t xored_key = atomic_load_explicit(&slot[0], memory_order_relaxed);
  uint64_t data = atomic_load_explicit(&slot[1], memory_order_relaxed);
  uint64_t key_half = xored_key ^ data;
  TTEntry entry;
  memcpy(&entry, &key_half, 8);
  entry.tiny_move = data;
  return entry;
}

inline static uint64_t ttentry_stored_hash(TTEntry t) {
  return ((uint64_t)(t.top_4_bytes) << 8) | t.fifth_byte;
}

// Starts loading zval's bucket, for a lookup that is about to come.
static inline void transposition_table_prefetch(const TranspositionTable *tt,
                                                uint64_t zval) {
#if defined(__has_builtin) && __has_builtin(__builtin_prefetch)
  const uint64_t bucket =
      zval & atomic_load_explicit(&tt->bucket_mask, memory_order_relaxed);
  __builtin_prefetch(&tt->table[bucket * TT_BUCKET_SIZE * 2]);
#else
  (void)tt;
  (void)zval;
#endif
}

static inline TTEntry transposition_table_lookup(TranspositionTable *tt,
                                                 uint64_t zval) {
  const uint64_t bucket =
      zval & atomic_load_explicit(&tt->bucket_mask, memory_order_relaxed);
  const uint64_t want = (zval >> tt->hash_shift) & TT_STORED_HASH_MASK;
  TT_STAT(atomic_fetch_add(&tt->lookups, 1));

  const _Atomic uint64_t *slots = &tt->table[bucket * TT_BUCKET_SIZE * 2];
  bool other_valid = false;
  for (int i = 0; i < TT_BUCKET_SIZE; i++) {
    TTEntry entry = tt_load_slot(&slots[i * 2]);
    if (ttentry_valid(entry) && ttentry_stored_hash(entry) == want) {
      TT_STAT(atomic_fetch_add(&tt->hits, 1));
      // Assume the same zobrist hash is the same position. If it's not,
      // that's a type 1 collision, which we can't do anything about. It
      // should happen extremely rarely.
      return entry;
    }
    other_valid |= ttentry_valid(entry);
  }
  if (other_valid) {
    // There are only unrelated nodes in this bucket. This is a type 2
    // collision.
    TT_STAT(atomic_fetch_add(&tt->t2_collisions, 1));
  }
  TTEntry e;
  ttentry_reset(&e);
  return e;
}

// Doubles the buckets in use. An entry's bucket is the low bits of its hash,
// so with one more bit in the index it either stays or moves up by the old
// number of buckets, and the hash bits it stores say which.
//
// Other threads keep reading and writing the table meanwhile, by the old mask
// until the new one is set. An entry they store to a bucket this has already
// passed may be left where the new mask does not look, and one read halfway
// through its move fails the lockless check: either is a miss, never a wrong
// entry.
static inline void transposition_table_grow(TranspositionTable *tt) {
  const uint64_t old_mask =
      atomic_load_explicit(&tt->bucket_mask, memory_order_relaxed);
  const uint64_t num_old_buckets = old_mask + 1;
  const uint64_t moves_bit = num_old_buckets >> tt->hash_shift;
  const uint64_t num_old_slots = num_old_buckets * TT_BUCKET_SIZE;
  _Atomic uint64_t *upper_half = &tt->table[num_old_slots * 2];
  for (uint64_t slot_idx = 0; slot_idx < num_old_slots; slot_idx++) {
    _Atomic uint64_t *slot = &tt->table[slot_idx * 2];
    const TTEntry entry = tt_load_slot(slot);
    if (!ttentry_valid(entry) ||
        (ttentry_stored_hash(entry) & moves_bit) == 0) {
      continue;
    }
    uint64_t key_half;
    memcpy(&key_half, &entry, 8);
    _Atomic uint64_t *moved = &upper_half[slot_idx * 2];
    atomic_store_explicit(&moved[0], key_half ^ entry.tiny_move,
                          memory_order_relaxed);
    atomic_store_explicit(&moved[1], entry.tiny_move, memory_order_relaxed);
    atomic_store_explicit(&slot[0], 0, memory_order_relaxed);
    atomic_store_explicit(&slot[1], 0, memory_order_relaxed);
  }
  atomic_store(&tt->bucket_mask, old_mask + num_old_buckets);
}

// Counts an entry stored to an empty slot, and grows the table once half the
// slots in use are full: fuller, buckets overflow and lose entries. One thread
// grows it while the others go on.
static inline void transposition_table_count_fill(TranspositionTable *tt) {
  const uint64_t fills =
      atomic_fetch_add_explicit(&tt->sampled_fills, 1, memory_order_relaxed) +
      1;
  const uint64_t mask =
      atomic_load_explicit(&tt->bucket_mask, memory_order_relaxed);
  if (mask + 1 >= (uint64_t)1 << tt->index_bits ||
      (fills << TT_FILL_SAMPLE_POWER) < (mask + 1) * (TT_BUCKET_SIZE / 2)) {
    return;
  }
  if (!atomic_exchange(&tt->growing, true)) {
    // Another thread may have grown it since the mask was read.
    if (atomic_load(&tt->bucket_mask) == mask) {
      transposition_table_grow(tt);
    }
    atomic_store(&tt->growing, false);
  }
}

static inline void transposition_table_store(TranspositionTable *tt,
                                             uint64_t zval, TTEntry tentry) {
  const uint64_t bucket =
      zval & atomic_load_explicit(&tt->bucket_mask, memory_order_relaxed);
  // Store the 40 bits of the hash above those that always pick the bucket.
  const uint64_t stored_hash = (zval >> tt->hash_shift) & TT_STORED_HASH_MASK;
  tentry.top_4_bytes = (uint32_t)(stored_hash >> 8);
  tentry.fifth_byte = (uint8_t)(stored_hash & 0xFF);
  TT_STAT(atomic_fetch_add(&tt->created, 1));

  _Atomic uint64_t *slots = &tt->table[bucket * TT_BUCKET_SIZE * 2];
  // Replace, in order of preference: the entry for this position, an empty
  // slot, the shallowest entry.
  int victim = 0;
  int victim_rank = INT32_MAX;
  for (int i = 0; i < TT_BUCKET_SIZE; i++) {
    TTEntry entry = tt_load_slot(&slots[i * 2]);
    int rank;
    if (ttentry_valid(entry)) {
      if (ttentry_stored_hash(entry) == stored_hash) {
        victim = i;
        break;
      }
      rank = 1 + ttentry_depth(entry);
      // A pure entry (depth DEPTH_MASK) comes from a subtree that reached only
      // terminal positions, which is cheap to search again, so it is replaced
      // before any entry that records real search effort.
      if (ttentry_depth(entry) == DEPTH_MASK) {
        rank = 1;
      }
    } else {
      rank = 0;
    }
    if (rank < victim_rank) {
      victim_rank = rank;
      victim = i;
    }
  }

  uint64_t key_half;
  memcpy(&key_half, &tentry, 8);
  _Atomic uint64_t *slot = &slots[victim * 2];
  atomic_store_explicit(&slot[0], key_half ^ tentry.tiny_move,
                        memory_order_relaxed);
  atomic_store_explicit(&slot[1], tentry.tiny_move, memory_order_relaxed);
  if (victim_rank == 0 && zval >> (64 - TT_FILL_SAMPLE_POWER) == 0) {
    transposition_table_count_fill(tt);
  }
}

static inline void transposition_table_destroy(TranspositionTable *tt) {
  if (!tt) {
    return;
  }
  zobrist_destroy(tt->zobrist);
  free(tt->table_allocation);
  free(tt->nproc);
  free(tt);
}

// ABDADA functions for tracking concurrent node searches
// Uses a smaller table (256K entries) with relaxed memory ordering for speed

// Check if node is being searched by another processor
// Uses relaxed ordering since exact count doesn't matter, just > 0
static inline bool transposition_table_is_busy(TranspositionTable *tt,
                                               uint64_t zval) {
  uint64_t idx = zval & NPROC_MASK;
  return atomic_load_explicit(&tt->nproc[idx], memory_order_relaxed) > 0;
}

// Enter node: increment nproc counter
// Uses relaxed ordering - we just need eventual visibility
static inline void transposition_table_enter_node(TranspositionTable *tt,
                                                  uint64_t zval) {
  uint64_t idx = zval & NPROC_MASK;
  atomic_fetch_add_explicit(&tt->nproc[idx], 1, memory_order_relaxed);
}

// Leave node: decrement nproc counter
// Uses relaxed ordering - we just need eventual visibility
static inline void transposition_table_leave_node(TranspositionTable *tt,
                                                  uint64_t zval) {
  uint64_t idx = zval & NPROC_MASK;
  atomic_fetch_sub_explicit(&tt->nproc[idx], 1, memory_order_relaxed);
}

#endif