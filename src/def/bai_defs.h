#ifndef BAI_DEFS_H
#define BAI_DEFS_H

#include <stdbool.h>
#include <stdint.h>

enum {
  // Sample values whose sums must not depend on the order samples complete in
  // are accumulated as integers scaled by 2^BAI_FIXED_POINT_SHIFT: BAI's arm
  // statistics (bai.h) and the sim means that move selection ranks by
  // (sim_results.c). Integer addition is exactly commutative and associative;
  // double addition is not, so an identical multiset of samples summed in a
  // different order gives last-bit-different means, which can tip the
  // comparison between two near-tied arms. Both sides share this one scale,
  // and fold the same samples, so BAI's mean for an arm and the sim's mean
  // for the same play are bit-identical and a near-tie breaks the same way in
  // both.
  BAI_FIXED_POINT_SHIFT = 30,
  // The samples an arm needs before its win% is worth reporting, and before
  // having won all of them, or none, counts for anything when plays are ranked.
  BAI_MIN_PROVEN_SAMPLES = 30,
};

#define BAI_FIXED_POINT_SCALE ((int64_t)1 << BAI_FIXED_POINT_SHIFT)

typedef enum {
  BAI_THRESHOLD_NONE,
  BAI_THRESHOLD_GK16,
} bai_threshold_t;

#define BAI_THRESHOLD_NONE_STRING "none"
#define BAI_THRESHOLD_GK16_STRING "gk16"

typedef enum {
  BAI_SAMPLING_RULE_ROUND_ROBIN,
  BAI_SAMPLING_RULE_TOP_TWO_IDS,
} bai_sampling_rule_t;

#define BAI_SAMPLING_RULE_ROUND_ROBIN_STRING "rr"
#define BAI_SAMPLING_RULE_TOP_TWO_IDS_STRING "tt"

// How sure bai() must be of a result, beyond its delta, before it stops for
// other reasons than every arm being beaten. Fractions of 1, not percentages.
typedef struct BAIPruneOptions {
  // The sim stops once the best arm is shown to be this close to 1, or every
  // arm to be this close to 0. It never does at 0.
  double certain_margin;
  // An arm similar to the best one is ruled out once it is shown to be no more
  // than this much better, from at least similar_samples samples that share
  // their luck with the best arm's.
  double similar_margin;
  uint64_t similar_samples;
  // Whether that goes for every arm, not only for those similar to the best.
  // Only where the samples share their luck.
  bool margin_for_all;
} BAIPruneOptions;

// Whether bai() may run past its time limit, which is then the time at which it
// begins to ask, after every fold, whether the choice is still hard: whether
// the best arm leads one that is not ruled out by less than hard_z. It stops
// once it is not. A choice is never hard once every other arm is ruled out,
// each shown at this delta to be worse than the best or no more than margin
// better (see BAIPruneOptions.similar_margin). That is asked only here, so
// that a sim that may not stop early may still run on.
typedef struct BAIOverrunOptions {
  // The most it may run past the time limit. 0: it never does.
  double seconds;
  // In the units of the stopping test's statistic (see bai_paired_z).
  double hard_z;
  double delta;
  double margin;
} BAIOverrunOptions;

// The settings' defaults, in percentage points as the user gives them.
#define BAI_DEFAULT_CERTAIN_MARGIN_PCT 0.5
#define BAI_DEFAULT_SIMILAR_MARGIN_PCT 0.1

enum {
  BAI_DEFAULT_SIMILAR_SAMPLES = 100,
};

static inline BAIPruneOptions bai_prune_options_default(void) {
  const BAIPruneOptions prune_options = {
      .certain_margin = BAI_DEFAULT_CERTAIN_MARGIN_PCT / 100.0,
      .similar_margin = BAI_DEFAULT_SIMILAR_MARGIN_PCT / 100.0,
      .similar_samples = BAI_DEFAULT_SIMILAR_SAMPLES,
  };
  return prune_options;
}

typedef struct BAIOptions {
  bai_sampling_rule_t sampling_rule;
  bai_threshold_t threshold;
  double delta;
  uint64_t sample_limit;
  uint64_t sample_minimum;
  double time_limit_seconds;
  BAIOverrunOptions overrun;
  int num_threads;
  int parent_worker_thread_index;
  // Plays whose win% are both this close to 0 or both this close to 1 rank by
  // equity (see compare_simmed_plays). bai() does not read it.
  double cutoff;
  BAIPruneOptions prune_options;
  // Array of arm indices to avoid pruning. NULL if none.
  // NOTE: bai() mutates this array in-place via swap-and-shrink during
  // sim_unpruned_to_winner. The caller must not rely on its contents
  // being preserved after bai() returns.
  int *arm_avoid_prune;
  int num_arm_avoid_prune;
  // The draws one sample averages, such as a bag-cycled sim sample's
  // rotations; 0 or 1 when each sample is a single draw. Rounds are sized in
  // draws (see BAI_SCHEDULE_ROUND_SIZE), so samples that average many draws
  // still get an adaptive schedule at small budgets.
  uint64_t draws_per_sample;
} BAIOptions;

#endif