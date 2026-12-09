#ifndef LAMC_DEFS_H
#define LAMC_DEFS_H

// The kernel of a Gaussian process (gp.h). Both LAMC searches (lamc.h,
// rlamc.h) fit Matern 5/2; gp's tests cover the squared exponential too.
typedef enum {
  GP_KERNEL_MATERN52,
  GP_KERNEL_SQUARED_EXPONENTIAL,
} gp_kernel_t;

// How a LAMC search standardizes an embedding column or its static equity
// (lamc_standardize). The two searches grew apart here; each keeps its own
// until a measurement says which to use.
typedef enum {
  // The depth 0 search's: the mean, then the mean squared deviation from it.
  LAMC_STANDARDIZE_TWO_PASS,
  // The depth 1 search's: the mean and the mean square in one pass, the
  // variance their difference.
  LAMC_STANDARDIZE_ONE_PASS,
} lamc_standardize_t;

enum {
  LAMC_DEFAULT_POOL_SIZE = 16,
  LAMC_DEFAULT_KEEP = 4,
  LAMC_DEFAULT_SEED_PLAYS = 12,
  LAMC_DEFAULT_SHALLOW_SAMPLES = 4,
  LAMC_DEFAULT_MAX_ROUNDS = 12,
  LAMC_DEFAULT_STABLE_ROUNDS = 3,
  LAMC_DEFAULT_MAX_EVALUATED = 128,
  // The most plays retained from one round to the next.
  LAMC_MAX_KEEP = 64,
  // Bounds on the other settings.
  LAMC_MAX_POOL_SIZE = 256,
  LAMC_MAX_SHALLOW_SAMPLES = 1000,
  LAMC_MAX_ROUNDS = 1000,
  LAMC_MAX_UNIVERSE = 100000,
  // By default LAMC considers every play: no limit on their number or on
  // the bag. The recursive search runs used the search over every play at
  // every bag; Phase 1's replay, which suggested 20 tiles, had a narrower
  // search (docs/lamc-plan.md, "Measurements behind the defaults").
  LAMC_DEFAULT_MAX_UNIVERSE = LAMC_MAX_UNIVERSE,
  LAMC_MAX_EVALUATED = 2048,
  // A bag limit at least this large never stops a search.
  LAMC_MAX_BAG = 1000,
  LAMC_DEFAULT_MAX_BAG = LAMC_MAX_BAG,
  LAMC_DEFAULT_STATIC_FINALISTS = 10,
};

#define LAMC_DEFAULT_EXPLORE_SHARE 0.3
#define LAMC_DEFAULT_LENGTH_SCALE 1.5
#define LAMC_DEFAULT_UCB_BETA 1.0
// Both LAMC searches: the floor on a rollout utility's variance (win%
// blended with spread), the variance assumed before any play has two
// samples, and the standard deviation below which an embedding column (or
// static equity) is constant and zeroed.
#define LAMC_MIN_ROLLOUT_VARIANCE 1e-4
#define LAMC_DEFAULT_ROLLOUT_VARIANCE 0.1
#define LAMC_MIN_COLUMN_STDEV 1e-9

#endif
