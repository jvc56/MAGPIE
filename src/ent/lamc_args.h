#ifndef LAMC_ARGS_H
#define LAMC_ARGS_H

#include "../def/lamc_defs.h"
#include "../def/play_feature_defs.h"
#include <stdbool.h>

typedef struct LamcArgs {
  bool enabled;
  // P: the plays sampled each round.
  int pool_size;
  // K: the plays retained from one round to the next.
  int keep;
  // Of the first pool, the plays taken in static equity order; the rest
  // spread over the embedding.
  int seed_plays;
  // I_shallow: samples per play per round.
  int shallow_samples;
  // The most rounds before refinement (see refine), which runs on past them.
  // With the default pool, keep and max_evaluated (16, 4, 128) the surrogate
  // fills in round 11, so the default of 12 binds only when max_evaluated is
  // raised.
  int max_rounds;
  // The rounds before refinement end once the top K is unchanged for this
  // many rounds; with refine, the search then refines until its share is
  // spent.
  int stable_rounds;
  // The share of the sim's rollouts, and of its time limit, exploring may use.
  double explore_share;
  // Whether the search also keeps to explore_share of what is left of the
  // move's movegen budget (gen_set_movegen_budget), if it has one. Without it,
  // such a budget ends the search only once it is all spent.
  bool share_movegen_budget;
  // The most plays considered, best by static equity first.
  int max_universe;
  // The most plays evaluated: the surrogate's capacity.
  int max_evaluated;
  // The search runs only when the bag holds at most this many tiles.
  int max_bag;
  // The plays handed to the sim; 0 hands it as many as it would simulate
  // without LAMC.
  int num_finalists;
  // With num_finalists 0, the most plays handed to the sim, 0 for no cap:
  // RLAMC's default where the user has not set -lamcfinal. It caps the plays
  // the sim would simulate, whose number the caller (a sim's -numplays, or
  // the play chooser's own candidates) and the position decide. A cap no
  // larger than static_finalists is ignored: it would leave the search no
  // place to fill.
  int max_finalists;
  // The candidates always include this many top plays by static equity.
  int static_finalists;
  // Whether a search that ends with rollouts left in its share spends them
  // on the plays whose place relative to the cut for the candidates is least
  // certain: rounds of shallow_samples for the pool_size plays whose
  // surrogate means are fewest standard deviations from the cut. On by
  // default: without it the search may stop after a fraction of its share,
  // with a few samples a play, and miss strong plays that static equity
  // ranks low, such as exchanges (docs/lamc-plan.md, "Measurements behind
  // the defaults").
  bool refine;
  // On by default (-lamctwins): whether each round's new
  // plays take at most one play per embedding row (the best by static
  // equity, which has its row's highest upper confidence bound) and none at
  // the row of a sampled play. Plays at one row ("twins", such as anagrams
  // on the same squares) are one point to the surrogate; one left out keeps
  // the prediction it shares. Refinement is unchanged. A second twin's
  // samples teach the surrogate nothing more samples of the first would not.
  bool skip_twins;
  // The surrogate's length scale, in standard deviations of each feature. Fits
  // choose among multiples of it by marginal likelihood.
  double length_scale;
  // The weight of the standard deviation in the upper confidence bound by
  // which new plays are proposed.
  double ucb_beta;
  // Indexed by play_feature_t.
  bool features[NUMBER_OF_PLAY_FEATURES];
} LamcArgs;

// LAMC off, with every other field at its default. The features are left to
// the caller (see play_feature_parse_set and PLAY_FEATURE_DEFAULT_SET).
static inline void lamc_args_set_defaults(LamcArgs *args) {
  args->enabled = false;
  args->pool_size = LAMC_DEFAULT_POOL_SIZE;
  args->keep = LAMC_DEFAULT_KEEP;
  args->seed_plays = LAMC_DEFAULT_SEED_PLAYS;
  args->shallow_samples = LAMC_DEFAULT_SHALLOW_SAMPLES;
  args->max_rounds = LAMC_DEFAULT_MAX_ROUNDS;
  args->stable_rounds = LAMC_DEFAULT_STABLE_ROUNDS;
  args->explore_share = LAMC_DEFAULT_EXPLORE_SHARE;
  args->share_movegen_budget = false;
  args->max_universe = LAMC_DEFAULT_MAX_UNIVERSE;
  args->max_evaluated = LAMC_DEFAULT_MAX_EVALUATED;
  args->max_bag = LAMC_DEFAULT_MAX_BAG;
  args->num_finalists = 0;
  args->max_finalists = 0;
  args->static_finalists = LAMC_DEFAULT_STATIC_FINALISTS;
  args->refine = true;
  args->skip_twins = true;
  args->length_scale = LAMC_DEFAULT_LENGTH_SCALE;
  args->ucb_beta = LAMC_DEFAULT_UCB_BETA;
  for (int feature_idx = 0; feature_idx < NUMBER_OF_PLAY_FEATURES;
       feature_idx++) {
    args->features[feature_idx] = false;
  }
}

#endif
