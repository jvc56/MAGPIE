#include "transposition_table_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/memory_info.h"
#include "../src/def/board_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/transposition_table.h"
#include "../src/ent/xoshiro.h"
#include "../src/ent/zobrist.h"
#include "../src/impl/peg_memory.h"
#include "../src/util/io_util.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  GROWTH_TEST_NUM_THREADS = 4,
  GROWTH_TEST_NUM_KEPT_ENTRIES = 300 * 1000,
};

// Spreads consecutive numbers over all 64 bits, as Zobrist hashes are spread.
static uint64_t growth_test_get_hash(uint64_t hash_idx) {
  uint64_t hash = (hash_idx + 1) * 0x9E3779B97F4A7C15ULL;
  hash = (hash ^ (hash >> 30)) * 0xBF58476D1CE4E5B9ULL;
  hash = (hash ^ (hash >> 27)) * 0x94D049BB133111EBULL;
  return hash ^ (hash >> 31);
}

// The one entry ever stored for a hash, so that any other is a mistake.
static TTEntry growth_test_get_entry(uint64_t hash) {
  TTEntry entry;
  ttentry_reset(&entry);
  entry.score = (int16_t)(hash >> 13);
  entry.flag_and_depth = (uint8_t)((TT_EXACT << 6) + ((hash >> 40) % 60));
  entry.tiny_move = hash * 3;
  return entry;
}

// Whether the table has the hash's entry, which must then be the right one.
static bool growth_test_find(TranspositionTable *tt, uint64_t hash) {
  const TTEntry found = transposition_table_lookup(tt, hash);
  if (!ttentry_valid(found)) {
    return false;
  }
  const TTEntry expected = growth_test_get_entry(hash);
  assert(found.score == expected.score);
  assert(found.flag_and_depth == expected.flag_and_depth);
  assert(found.tiny_move == expected.tiny_move);
  (void)expected;
  return true;
}

static uint64_t tt_get_num_buckets_in_use(TranspositionTable *tt) {
  return atomic_load(&tt->bucket_mask) + 1;
}

// Growing moves entries and loses none, and a reset table starts over.
static void test_transposition_table_growth_keeps_entries(void) {
  TranspositionTable *tt = transposition_table_create(0);
  const uint64_t start_buckets = tt_get_num_buckets_in_use(tt);
  assert(start_buckets == (uint64_t)1 << tt->hash_shift);
  if (tt->hash_shift == tt->index_bits) {
    transposition_table_destroy(tt);
    return; // the browser's smallest table is all in use from the start
  }
  int num_found = 0;
  bool *was_found = calloc_or_die(GROWTH_TEST_NUM_KEPT_ENTRIES, sizeof(bool));
  for (int hash_idx = 0; hash_idx < GROWTH_TEST_NUM_KEPT_ENTRIES; hash_idx++) {
    const uint64_t hash = growth_test_get_hash((uint64_t)hash_idx);
    transposition_table_store(tt, hash, growth_test_get_entry(hash));
  }
  for (int hash_idx = 0; hash_idx < GROWTH_TEST_NUM_KEPT_ENTRIES; hash_idx++) {
    was_found[hash_idx] =
        growth_test_find(tt, growth_test_get_hash((uint64_t)hash_idx));
    num_found += was_found[hash_idx];
  }
  assert(num_found > GROWTH_TEST_NUM_KEPT_ENTRIES / 10 * 9);
  assert(tt_get_num_buckets_in_use(tt) == start_buckets);

  transposition_table_grow(tt);
  assert(tt_get_num_buckets_in_use(tt) == start_buckets * 2);
  int num_in_upper_half = 0;
  for (int hash_idx = 0; hash_idx < GROWTH_TEST_NUM_KEPT_ENTRIES; hash_idx++) {
    const uint64_t hash = growth_test_get_hash((uint64_t)hash_idx);
    assert(growth_test_find(tt, hash) == was_found[hash_idx]);
    num_in_upper_half += was_found[hash_idx] &&
                         (hash & (2 * start_buckets - 1)) >= start_buckets;
  }
  assert(num_in_upper_half > num_found / 3);
  // Hashes never stored are not found, by way of the larger index either.
  for (int hash_idx = 0; hash_idx < GROWTH_TEST_NUM_KEPT_ENTRIES; hash_idx++) {
    assert(!growth_test_find(
        tt, growth_test_get_hash((uint64_t)hash_idx + (UINT64_C(1) << 40))));
  }

  transposition_table_reset(tt);
  assert(tt_get_num_buckets_in_use(tt) == start_buckets);
  transposition_table_grow(tt);
  for (int hash_idx = 0; hash_idx < GROWTH_TEST_NUM_KEPT_ENTRIES; hash_idx++) {
    assert(!growth_test_find(tt, growth_test_get_hash((uint64_t)hash_idx)));
  }
  free(was_found);
  transposition_table_destroy(tt);
}

typedef struct GrowthTestThread {
  TranspositionTable *tt;
  uint64_t first_hash_idx;
  uint64_t num_hashes;
  uint64_t num_found;
} GrowthTestThread;

// Stores the thread's own hashes, and looks up them and other threads'.
static void *growth_test_thread_main(void *uncasted_thread) {
  GrowthTestThread *thread = (GrowthTestThread *)uncasted_thread;
  for (uint64_t offset = 0; offset < thread->num_hashes; offset++) {
    const uint64_t hash = growth_test_get_hash(thread->first_hash_idx + offset);
    transposition_table_store(thread->tt, hash, growth_test_get_entry(hash));
    const uint64_t other_idx =
        (hash >> 20) % (thread->num_hashes * GROWTH_TEST_NUM_THREADS);
    thread->num_found +=
        growth_test_find(thread->tt, growth_test_get_hash(other_idx));
  }
  return NULL;
}

// The table grows by itself at about half full, while threads go on storing
// and looking up: they may miss an entry but never get a wrong one.
static void test_transposition_table_grows_under_threads(void) {
  TranspositionTable *tt = transposition_table_create(0);
  const uint64_t start_buckets = tt_get_num_buckets_in_use(tt);
  const uint64_t start_slots = start_buckets * TT_BUCKET_SIZE;
  GrowthTestThread threads[GROWTH_TEST_NUM_THREADS];
  cpthread_t thread_ids[GROWTH_TEST_NUM_THREADS];
  // Enough for one doubling, with some to spare, and too few for another.
  const uint64_t num_hashes = start_slots * 5 / 8 / GROWTH_TEST_NUM_THREADS;
  for (int thread_idx = 0; thread_idx < GROWTH_TEST_NUM_THREADS; thread_idx++) {
    threads[thread_idx] =
        (GrowthTestThread){.tt = tt,
                           .first_hash_idx = (uint64_t)thread_idx * num_hashes,
                           .num_hashes = num_hashes};
    cpthread_create(&thread_ids[thread_idx], growth_test_thread_main,
                    &threads[thread_idx]);
  }
  for (int thread_idx = 0; thread_idx < GROWTH_TEST_NUM_THREADS; thread_idx++) {
    cpthread_join(thread_ids[thread_idx]);
  }
  const bool can_grow = tt->hash_shift < tt->index_bits;
  assert(tt_get_num_buckets_in_use(tt) == start_buckets * (can_grow ? 2 : 1));
  if (can_grow) {
    uint64_t num_kept = 0;
    const uint64_t num_stored = num_hashes * GROWTH_TEST_NUM_THREADS;
    for (uint64_t hash_idx = 0; hash_idx < num_stored; hash_idx++) {
      num_kept += growth_test_find(tt, growth_test_get_hash(hash_idx));
    }
    assert(num_kept > num_stored / 10 * 9);
  }
  transposition_table_destroy(tt);
}

void test_transposition_table(void) {
  const uint64_t zobrist_bytes =
      sizeof(Zobrist) + prng_allocation_size() +
      ((uint64_t)BOARD_DIM * BOARD_DIM * sizeof(uint64_t *)) +
      ((uint64_t)BOARD_DIM * BOARD_DIM * ZOBRIST_MAX_LETTERS * 2 *
       sizeof(uint64_t)) +
      (2ULL * ZOBRIST_MAX_LETTERS * sizeof(uint64_t *)) +
      (2ULL * ZOBRIST_MAX_LETTERS * (RACK_SIZE + 1) * sizeof(uint64_t));
  assert(zobrist_allocation_size() == zobrist_bytes);
  test_transposition_table_growth_keeps_entries();
  test_transposition_table_grows_under_threads();
  // PEG workers share one endgame table: the per-worker fraction scaled by the
  // largest power of two not above the worker count. One worker keeps its own.
  for (int workers = 1; workers <= 40; workers++) {
    int largest_power_of_two = 1;
    while (largest_power_of_two * 2 <= workers) {
      largest_power_of_two *= 2;
    }
    const double shared_fraction = peg_memory_shared_fraction(0.01, workers);
    assert(shared_fraction == 0.01 * largest_power_of_two);
    assert(shared_fraction <= 0.01 * workers);
    (void)shared_fraction;
  }
  assert(peg_memory_shared_fraction(0.05, 1) == 0.05);
  if (search_memory_is_bounded()) {
    const uint64_t budget_base = get_search_memory_budget_base();
    assert(budget_base == 256ULL * 1024 * 1024);
    // Deep PEG sizes its shared endgame table from a table per worker plus the
    // helper. Check actual allocations, including ABDADA storage, at every
    // supported count: the per-worker tables fit the budget together, and the
    // shared table has no more entries than they would.
    for (int budget_mb = 16; budget_mb <= 32; budget_mb *= 2) {
      const int capacity = peg_memory_max_tables((double)budget_mb / 256);
      assert(capacity >= 33);
      double worker_fraction = 0;
      const bool over_budget = peg_memory_worker_fraction(
          (double)budget_mb / 256, capacity + 1, &worker_fraction);
      assert(!over_budget);
      (void)over_budget;
      for (int workers = 1; workers <= capacity; workers++) {
        const bool fits = peg_memory_worker_fraction((double)budget_mb / 256,
                                                     workers, &worker_fraction);
        assert(fits);
        (void)fits;
        TranspositionTable *worker_tt = transposition_table_create_with_minimum(
            worker_fraction, PEG_TT_MIN_SIZE_POWER);
        const uint64_t bytes =
            ((uint64_t)TTENTRY_SIZE_BYTES << worker_tt->size_power_of_2) +
            NPROC_SIZE * sizeof(atomic_uchar) + sizeof(TranspositionTable) +
            zobrist_bytes;
        assert(bytes * workers <= (uint64_t)budget_mb * 1024 * 1024);
        TranspositionTable *shared_tt = transposition_table_create_with_minimum(
            peg_memory_shared_fraction(worker_fraction, workers),
            PEG_TT_MIN_SIZE_POWER);
        assert(((uint64_t)1 << shared_tt->size_power_of_2) <=
               ((uint64_t)workers << worker_tt->size_power_of_2));
        assert(shared_tt->size_power_of_2 >= worker_tt->size_power_of_2);
        transposition_table_destroy(shared_tt);
        transposition_table_destroy(worker_tt);
      }
      TranspositionTable *endgame_tt =
          transposition_table_create((double)budget_mb / 256);
      assert(((uint64_t)TTENTRY_SIZE_BYTES << endgame_tt->size_power_of_2) ==
             (uint64_t)budget_mb * 1024 * 1024);
      transposition_table_destroy(endgame_tt);
    }
  }
  // Passing 0 clamps to the platform minimum.
  TranspositionTable *tt = transposition_table_create(0);
  assert(tt->size_power_of_2 == TT_MIN_SIZE_POWER);

  // The top bits are set so this hash would be lost if the stored bits were
  // reconstructed and compared in full: only 40 hash bits are stored, so
  // small tables (WASM, size_power=21) drop the top bits of the hash.
  const uint64_t base_hash = 0xF234567890ABCDEFULL;

  TTEntry entry;
  ttentry_reset(&entry);
  entry.score = 12;
  entry.flag_and_depth = 128 + 64 + 23;
  transposition_table_store(tt, base_hash, entry);

  TTEntry lu_entry = transposition_table_lookup(tt, base_hash);
  assert(ttentry_depth(lu_entry) == 23);
  assert(ttentry_flag(lu_entry) == TT_UPPER);
  assert(ttentry_score(lu_entry) == 12);

  assert(atomic_load(&tt->t2_collisions) == 0);
  // Create a type-2 collision: same index bits, different stored hash.
  // Offset by 2^size_power so the index wraps to the same slot.
  const uint64_t collision_hash = base_hash + (1ULL << tt->size_power_of_2);
  TTEntry te = transposition_table_lookup(tt, collision_hash);
  assert(te.fifth_byte == 0);
  assert(te.top_4_bytes == 0);
  assert(te.flag_and_depth == 0);
  assert(te.score == 0);
  assert(te.tiny_move == 0);
  assert(atomic_load(&tt->t2_collisions) == 1);

  // Another lookup, but not a collision (different index).
  TTEntry te2 = transposition_table_lookup(tt, base_hash + 1);
  assert(te2.fifth_byte == 0);
  assert(te2.top_4_bytes == 0);
  assert(te2.flag_and_depth == 0);
  assert(te2.score == 0);
  assert(te2.tiny_move == 0);
  assert(atomic_load(&tt->t2_collisions) == 1);
  assert(atomic_load(&tt->lookups) == 3);

  // Entries whose hashes share a bucket but differ in the stored bits coexist,
  // up to the bucket size.
  const uint64_t bucket_bits = 0x5A5A5AULL & tt->bucket_mask;
  uint64_t bucket_hashes[TT_BUCKET_SIZE + 1];
  for (int i = 0; i <= TT_BUCKET_SIZE; i++) {
    bucket_hashes[i] = ((uint64_t)(i + 1) << tt->index_bits) | bucket_bits;
  }
  for (int i = 0; i < TT_BUCKET_SIZE; i++) {
    TTEntry e;
    ttentry_reset(&e);
    e.score = (int16_t)i;
    e.flag_and_depth = (uint8_t)((TT_EXACT << 6) + 5 * (i + 1));
    transposition_table_store(tt, bucket_hashes[i], e);
  }
  for (int i = 0; i < TT_BUCKET_SIZE; i++) {
    const TTEntry e = transposition_table_lookup(tt, bucket_hashes[i]);
    assert(ttentry_valid(e));
    assert(ttentry_score(e) == i);
    assert(ttentry_depth(e) == 5 * (i + 1));
  }

  // Storing the same position again replaces its entry in place.
  TTEntry same;
  ttentry_reset(&same);
  same.score = 99;
  same.flag_and_depth = (TT_LOWER << 6) + 1;
  transposition_table_store(tt, bucket_hashes[1], same);
  const TTEntry same_lu = transposition_table_lookup(tt, bucket_hashes[1]);
  assert(ttentry_score(same_lu) == 99);
  assert(ttentry_depth(same_lu) == 1);
  assert(ttentry_valid(transposition_table_lookup(tt, bucket_hashes[0])));

  // A new position in a full bucket evicts the shallowest entry (now the one
  // that was just overwritten with depth 1) and keeps the deeper ones.
  TTEntry extra;
  ttentry_reset(&extra);
  extra.score = 77;
  extra.flag_and_depth = (TT_EXACT << 6) + 30;
  transposition_table_store(tt, bucket_hashes[TT_BUCKET_SIZE], extra);
  assert(ttentry_score(transposition_table_lookup(
             tt, bucket_hashes[TT_BUCKET_SIZE])) == 77);
  assert(!ttentry_valid(transposition_table_lookup(tt, bucket_hashes[1])));
  for (int i = 0; i < TT_BUCKET_SIZE; i++) {
    if (i != 1) {
      assert(ttentry_valid(transposition_table_lookup(tt, bucket_hashes[i])));
    }
  }

  transposition_table_destroy(tt);
}