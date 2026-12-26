#ifndef PEG_NEST_CUTOFF_H
#define PEG_NEST_CUTOFF_H

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

// Dropping a nested pre-endgame's candidates as soon as they cannot be chosen.
// The last stage of a first-win solve only names a winner, the first of the
// candidates with the highest value, and a value is the weighted average of
// scenario values of -1, 0 and 1. A candidate that could not be the winner even
// if it won all its remaining scenarios need not have them searched.

// The value of a candidate that was dropped, below every first-win value.
#define PEG_NEST_CUT_VALUE (-2.0)

// The best candidate valued so far, shared by the threads valuing them.
typedef struct PegNestBest {
  cpthread_mutex_t mutex;
  bool any;     // guarded by mutex
  double value; // guarded by mutex
  int cand_idx; // guarded by mutex
} PegNestBest;

static inline void peg_nest_best_init(PegNestBest *best) {
  cpthread_mutex_init(&best->mutex);
  best->any = false;
  best->value = 0.0;
  best->cand_idx = 0;
}

// Whether candidate cand_idx, whose value is at most max_value, cannot be the
// first with the highest value.
static inline bool peg_nest_best_beats(PegNestBest *best, double max_value,
                                       int cand_idx) {
  cpthread_mutex_lock(&best->mutex);
  const bool beats =
      best->any && (max_value < best->value ||
                    (max_value == best->value && best->cand_idx < cand_idx));
  cpthread_mutex_unlock(&best->mutex);
  return beats;
}

static inline void peg_nest_best_add(PegNestBest *best, double value,
                                     int cand_idx) {
  cpthread_mutex_lock(&best->mutex);
  if (!best->any || value > best->value ||
      (value == best->value && cand_idx < best->cand_idx)) {
    best->any = true;
    best->value = value;
    best->cand_idx = cand_idx;
  }
  cpthread_mutex_unlock(&best->mutex);
}

// One candidate's race against the best, shared by its scenarios' searches.
typedef struct PegNestCutoff {
  PegNestBest *best;
  int cand_idx;
  int64_t weight_sum;        // of all the candidate's scenarios
  _Atomic int64_t shortfall; // of the weighted sum of values below weight_sum
  atomic_bool cut;           // also ends the candidate's searches under way
} PegNestCutoff;

static inline void peg_nest_cutoff_init(PegNestCutoff *cutoff,
                                        PegNestBest *best, int cand_idx,
                                        int64_t weight_sum) {
  cutoff->best = best;
  cutoff->cand_idx = cand_idx;
  cutoff->weight_sum = weight_sum;
  atomic_init(&cutoff->shortfall, 0);
  atomic_init(&cutoff->cut, false);
}

// Counts a scenario's value, and drops the candidate if that settles it.
static inline void peg_nest_cutoff_add(PegNestCutoff *cutoff, int64_t weight,
                                       double value) {
  const int64_t added = weight * (int64_t)(1.0 - value);
  const int64_t shortfall = atomic_fetch_add(&cutoff->shortfall, added) + added;
  const double max_value =
      (double)(cutoff->weight_sum - shortfall) / (double)cutoff->weight_sum;
  if (added > 0 &&
      peg_nest_best_beats(cutoff->best, max_value, cutoff->cand_idx)) {
    atomic_store(&cutoff->cut, true);
  }
}

static inline bool peg_nest_cutoff_is_cut(PegNestCutoff *cutoff) {
  return atomic_load(&cutoff->cut);
}

#endif
