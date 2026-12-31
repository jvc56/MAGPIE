#include "random_variable.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/memory_info.h"
#include "../def/bai_defs.h"
#include "../def/game_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../ent/alias_method.h"
#include "../ent/bag.h"
#include "../ent/best_move_carry.h"
#include "../ent/board.h"
#include "../ent/cross_set_cache.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/if_only_play.h"
#include "../ent/inference_results.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/pat_board_cache.h"
#include "../ent/peg_adjust.h"
#include "../ent/player.h"
#include "../ent/pool_shift.h"
#include "../ent/rack.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include "../ent/win_pct.h"
#include "../ent/wmp.h"
#include "../ent/wmp_filter_view.h"
#include "../ent/xoshiro.h"
#include "../str/sim_string.h"
#include "../util/io_util.h"
#include "bai_logger.h"
#include "census_rollout.h"
#include "gameplay.h"
#include "move_gen.h"
#include "move_gen_base.h"
#include "play_dominance.h"
#include "rlamc.h"
#include "rollout_wmp.h"
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SIMILARITY_EPSILON 1e-6

typedef double (*rvs_sample_func_t)(RandomVariables *, const uint64_t,
                                    const uint64_t, const int, const uint64_t,
                                    BAILogger *);
typedef bool (*rvs_similar_func_t)(RandomVariables *, const int, const int);
typedef void (*rvs_destroy_data_func_t)(RandomVariables *);
typedef int (*rvs_get_best_arm_index_func_t)(const RandomVariables *);
// Reserves the next seed for arm k, advancing that arm's seed stream. Lets a
// caller that schedules samples ahead of time bind each scheduled sample to a
// seed, instead of letting whichever thread runs first take the next one.
typedef uint64_t (*rvs_next_seed_func_t)(RandomVariables *, const uint64_t);
// The seed rvs_next_seed_func_t would return after `ahead` more calls, without
// advancing the stream.
typedef uint64_t (*rvs_peek_seed_func_t)(RandomVariables *, const uint64_t,
                                         const uint64_t);
// Like rvs_sample_func_t, but writes the sample's effect on the random
// variable's results to a record instead of applying it.
typedef double (*rvs_sample_into_record_func_t)(RandomVariables *,
                                                const uint64_t, const uint64_t,
                                                const int, const uint64_t,
                                                BAILogger *, void *);
// Applies a record written by a rvs_sample_into_record_func_t.
typedef void (*rvs_apply_record_func_t)(const RandomVariables *, const uint64_t,
                                        const void *);

typedef bool (*rvs_dominated_func_t)(RandomVariables *, const int, const int);
typedef void (*rvs_close_to_best_func_t)(RandomVariables *, const int,
                                         const bool);

struct RandomVariables {
  uint64_t num_rvs;
  atomic_uint_fast64_t total_samples;
  rvs_sample_func_t sample_func;
  rvs_similar_func_t similar_func;
  // NULL when no arm can be known to be worth less than another.
  rvs_dominated_func_t dominated_func;
  // NULL when the results don't keep which arms were close to the best.
  rvs_close_to_best_func_t close_to_best_func;
  // See rvs_can_prune_similar.
  bool can_prune_similar;
  rvs_destroy_data_func_t destroy_data_func;
  rvs_get_best_arm_index_func_t get_best_arm_index_func;
  rvs_next_seed_func_t next_seed_func;
  rvs_peek_seed_func_t peek_seed_func;
  // NULL and 0 for random variables whose samples have no deferrable effect.
  rvs_sample_into_record_func_t sample_into_record_func;
  rvs_apply_record_func_t apply_record_func;
  size_t sample_record_size;
  // Whether every arm's n-th sample uses the same seed (see
  // rvs_arms_share_seeds).
  bool arms_share_seeds;
  // Whether every sample lies in [0, 1].
  bool samples_are_unit;
  // The share of every sample that is its win%, 1 when that is all it is. 0
  // for samples that have none.
  double win_pct_weight;
  void *data;
};

// The share of a sample that is its win%, given the weights of the win% and the
// spread in it.
static double win_pct_weight_with_spread(const double w_win_pct,
                                         const double w_spread) {
  return w_spread > 0.0 ? w_win_pct / (w_win_pct + w_spread) : 1.0;
}

// Draws a uniform value in [0, 1) from prng. Caller must hold whatever mutex
// guards prng (see uniform_sample for the self-locking variant).
static inline double uniform_sample_while_locked(XoshiroPRNG *prng) {
  return (double)prng_next(prng) / ((double)UINT64_MAX);
}

double uniform_sample(XoshiroPRNG *prng, cpthread_mutex_t *mutex) {
  cpthread_mutex_lock(mutex);
  double result = uniform_sample_while_locked(prng);
  cpthread_mutex_unlock(mutex);
  return result;
}

typedef struct RVUniform {
  XoshiroPRNG *xoshiro_prng;
  cpthread_mutex_t mutex;
} RVUniform;

double rv_uniform_sample(RandomVariables *rvs,
                         const uint64_t __attribute__((unused)) k,
                         const uint64_t __attribute__((unused)) reserved_seed,
                         const int __attribute__((unused)) thread_index,
                         const uint64_t __attribute__((unused)) sample_count,
                         BAILogger __attribute__((unused)) * bai_logger) {
  RVUniform *rv_uniform = (RVUniform *)rvs->data;
  return uniform_sample(rv_uniform->xoshiro_prng, &rv_uniform->mutex);
}

bool rv_uniform_are_similar(RandomVariables __attribute__((unused)) * rvs,
                            const int __attribute__((unused)) i,
                            const int __attribute__((unused)) j) {
  return false;
}

void rv_uniform_destroy(RandomVariables *rvs) {
  RVUniform *rv_uniform = (RVUniform *)rvs->data;
  prng_destroy(rv_uniform->xoshiro_prng);
  free(rv_uniform);
}

static int rv_unsupported_get_best_arm_index(const RandomVariables *rvs
                                             __attribute__((unused))) {
  log_fatal("rvs_get_best_arm_index called on non-simmed-plays "
            "RandomVariables");
  return -1;
}

void rv_uniform_create(RandomVariables *rvs, const uint64_t seed) {
  rvs->sample_func = rv_uniform_sample;
  rvs->similar_func = rv_uniform_are_similar;
  rvs->destroy_data_func = rv_uniform_destroy;
  rvs->get_best_arm_index_func = rv_unsupported_get_best_arm_index;
  RVUniform *rv_uniform = malloc_or_die(sizeof(RVUniform));
  rv_uniform->xoshiro_prng = prng_create(seed);
  cpthread_mutex_init(&rv_uniform->mutex);
  rvs->data = rv_uniform;
}

void rv_uniform_reset(RandomVariables *rvs, const uint64_t seed) {
  RVUniform *rv_uniform = (RVUniform *)rvs->data;
  prng_seed(rv_uniform->xoshiro_prng, seed);
}

typedef struct RVUniformPredetermined {
  uint64_t num_samples;
  uint64_t index;
  double *samples;
  cpthread_mutex_t mutex;
} RVUniformPredetermined;

double rv_uniform_predetermined_sample(
    RandomVariables *rvs, const uint64_t __attribute__((unused)) k,
    const uint64_t __attribute__((unused)) reserved_seed,
    const int __attribute__((unused)) thread_index,
    const uint64_t __attribute__((unused)) sample_count,
    BAILogger __attribute__((unused)) * bai_logger) {
  RVUniformPredetermined *rv_uniform_predetermined =
      (RVUniformPredetermined *)rvs->data;
  cpthread_mutex_lock(&rv_uniform_predetermined->mutex);
  if (rv_uniform_predetermined->index >=
      rv_uniform_predetermined->num_samples) {
    log_fatal("ran out of uniform predetermined samples");
  }
  const uint64_t index = rv_uniform_predetermined->index++;
  cpthread_mutex_unlock(&rv_uniform_predetermined->mutex);
  return rv_uniform_predetermined->samples[index];
}

bool rv_uniform_predetermined_are_similar(RandomVariables
                                              __attribute__((unused)) *
                                              rvs,
                                          const int __attribute__((unused)) i,
                                          const int __attribute__((unused)) j) {
  return false;
}

void rv_uniform_predetermined_destroy(RandomVariables *rvs) {
  RVUniformPredetermined *rv_uniform_predetermined =
      (RVUniformPredetermined *)rvs->data;
  free(rv_uniform_predetermined->samples);
  free(rv_uniform_predetermined);
}

void rv_uniform_predetermined_create(RandomVariables *rvs,
                                     const double *samples,
                                     const uint64_t num_samples) {
  rvs->sample_func = rv_uniform_predetermined_sample;
  rvs->similar_func = rv_uniform_predetermined_are_similar;
  rvs->destroy_data_func = rv_uniform_predetermined_destroy;
  rvs->get_best_arm_index_func = rv_unsupported_get_best_arm_index;
  RVUniformPredetermined *rv_uniform_predetermined =
      malloc_or_die(sizeof(RVUniformPredetermined));
  rv_uniform_predetermined->num_samples = num_samples;
  rv_uniform_predetermined->index = 0;
  rv_uniform_predetermined->samples =
      malloc_or_die(rv_uniform_predetermined->num_samples * sizeof(double));
  memcpy(rv_uniform_predetermined->samples, samples,
         rv_uniform_predetermined->num_samples * sizeof(double));
  cpthread_mutex_init(&rv_uniform_predetermined->mutex);
  rvs->data = rv_uniform_predetermined;
}

void rv_uniform_predetermined_reset(RandomVariables *rvs) {
  RVUniformPredetermined *rv_uniform_predetermined =
      (RVUniformPredetermined *)rvs->data;
  rv_uniform_predetermined->index = 0;
}

typedef struct RVNormal {
  // One PRNG per arm, each seeded with a non-overlapping subsequence, guarded
  // by its own mutex. See rv_normal_seed_arm_prngs / rv_normal_sample for why.
  XoshiroPRNG **xoshiro_prngs;
  cpthread_mutex_t *mutexes;
  uint64_t num_arms;
  double *means_and_vars;
} RVNormal;

// Re-seeds every arm's PRNG so arm k draws from the subsequence reached by
// jumping the base stream k times (2^128 draws apart). Independent per-arm
// streams make an arm's sample sequence -- hence its running mean/variance
// after N draws -- a function of N alone, not of how worker threads interleave
// across arms, which keeps BAI results reproducible across thread counts.
static void rv_normal_seed_arm_prngs(RVNormal *rv_normal, const uint64_t seed) {
  if (rv_normal->num_arms == 0) {
    return;
  }
  // Arm k's stream is the base stream jumped k times. Build them in O(num_arms)
  // jumps by seeding arm 0, then copying the previous arm and advancing it one
  // jump, rather than re-seeding and jumping k times per arm (O(num_arms^2)).
  prng_seed(rv_normal->xoshiro_prngs[0], seed);
  for (uint64_t arm = 1; arm < rv_normal->num_arms; arm++) {
    prng_copy(rv_normal->xoshiro_prngs[arm], rv_normal->xoshiro_prngs[arm - 1]);
    prng_jump(rv_normal->xoshiro_prngs[arm]);
  }
}

double rv_normal_sample(RandomVariables *rvs, const uint64_t k,
                        const uint64_t __attribute__((unused)) reserved_seed,
                        const int __attribute__((unused)) thread_index,
                        const uint64_t __attribute__((unused)) sample_count,
                        BAILogger __attribute__((unused)) * bai_logger) {
  // Implements the Box-Muller transform. The arm's mutex is held across the
  // entire rejection loop so each logical sample consumes a contiguous block
  // of draws; otherwise concurrent draws on the same arm could re-pair (u, v)
  // and change the nonlinear result, breaking reproducibility.
  RVNormal *rv_normal = (RVNormal *)rvs->data;
  XoshiroPRNG *arm_prng = rv_normal->xoshiro_prngs[k];
  cpthread_mutex_t *arm_mutex = &rv_normal->mutexes[k];
  double u = 0.0;
  double s = 2.0;
  cpthread_mutex_lock(arm_mutex);
  while (s >= 1.0 || s == 0.0) {
    u = 2.0 * uniform_sample_while_locked(arm_prng) - 1.0;
    const double v = 2.0 * uniform_sample_while_locked(arm_prng) - 1.0;
    s = u * u + v * v;
  }
  cpthread_mutex_unlock(arm_mutex);
  s = sqrt(-2.0 * log(s) / s);
  // means_and_vars holds {mean, variance} per arm, so scale the unit normal
  // (u * s) by the standard deviation. This matches the variance semantics used
  // by rv_normal_predetermined_sample (which multiplies its unit sample by
  // sqrt(sigma2)); without the sqrt the arm's variance would be variance^2.
  const double mean = rv_normal->means_and_vars[k * 2];
  const double variance = rv_normal->means_and_vars[k * 2 + 1];
  return mean + sqrt(variance) * u * s;
}

bool rv_normal_are_similar(RandomVariables *rvs, const int i, const int j) {
  if (i == j) {
    return false;
  }
  const RVNormal *rv_normal = (RVNormal *)rvs->data;
  return fabs(rv_normal->means_and_vars[(ptrdiff_t)(i * 2)] -
              rv_normal->means_and_vars[(ptrdiff_t)(j * 2)]) <
             SIMILARITY_EPSILON &&
         fabs(rv_normal->means_and_vars[(ptrdiff_t)(i * 2 + 1)] -
              rv_normal->means_and_vars[(ptrdiff_t)(j * 2 + 1)]) <
             SIMILARITY_EPSILON;
}

void rv_normal_destroy(RandomVariables *rvs) {
  RVNormal *rv_normal = (RVNormal *)rvs->data;
  for (uint64_t arm = 0; arm < rv_normal->num_arms; arm++) {
    prng_destroy(rv_normal->xoshiro_prngs[arm]);
  }
  free(rv_normal->xoshiro_prngs);
  free(rv_normal->mutexes);
  free(rv_normal->means_and_vars);
  free(rv_normal);
}

void rv_normal_create(RandomVariables *rvs, const uint64_t seed,
                      const double *means_and_vars) {
  rvs->sample_func = rv_normal_sample;
  rvs->similar_func = rv_normal_are_similar;
  rvs->destroy_data_func = rv_normal_destroy;
  rvs->get_best_arm_index_func = rv_unsupported_get_best_arm_index;
  RVNormal *rv_normal = malloc_or_die(sizeof(RVNormal));
  rv_normal->num_arms = rvs->num_rvs;
  rv_normal->xoshiro_prngs =
      malloc_or_die(rv_normal->num_arms * sizeof(XoshiroPRNG *));
  rv_normal->mutexes =
      malloc_or_die(rv_normal->num_arms * sizeof(cpthread_mutex_t));
  for (uint64_t arm = 0; arm < rv_normal->num_arms; arm++) {
    rv_normal->xoshiro_prngs[arm] = prng_create(seed);
    cpthread_mutex_init(&rv_normal->mutexes[arm]);
  }
  rv_normal_seed_arm_prngs(rv_normal, seed);
  rv_normal->means_and_vars = malloc_or_die(rvs->num_rvs * 2 * sizeof(double));
  memcpy(rv_normal->means_and_vars, means_and_vars,
         rvs->num_rvs * 2 * sizeof(double));
  rvs->data = rv_normal;
}

void rv_normal_reset(RandomVariables *rvs, const uint64_t seed) {
  RVNormal *rv_normal = (RVNormal *)rvs->data;
  rv_normal_seed_arm_prngs(rv_normal, seed);
}

typedef struct RVNormalPredetermined {
  uint64_t num_samples;
  uint64_t index;
  double *samples;
  double *means_and_vars;
  cpthread_mutex_t mutex;
} RVNormalPredetermined;

double rv_normal_predetermined_sample(RandomVariables *rvs, const uint64_t k,
                                      const uint64_t
                                      __attribute__((unused)) reserved_seed,
                                      const int
                                      __attribute__((unused)) thread_index,
                                      const uint64_t
                                      __attribute__((unused)) sample_count,
                                      BAILogger *bai_logger) {
  RVNormalPredetermined *rv_normal_predetermined =
      (RVNormalPredetermined *)rvs->data;
  cpthread_mutex_lock(&rv_normal_predetermined->mutex);
  if (rv_normal_predetermined->index >= rv_normal_predetermined->num_samples) {
    log_fatal("ran out of normal predetermined samples");
  }
  const uint64_t index = rv_normal_predetermined->index++;
  cpthread_mutex_unlock(&rv_normal_predetermined->mutex);
  const double mean = rv_normal_predetermined->means_and_vars[k * 2];
  const double sigma2 = rv_normal_predetermined->means_and_vars[k * 2 + 1];
  const double sample = rv_normal_predetermined->samples[index];
  const double result = mean + sqrt(sigma2) * sample;
  bai_logger_log_title(bai_logger, "DETERMINISTIC_SAMPLE");
  bai_logger_log_int(bai_logger, "index", (int)(index + 1));
  bai_logger_log_int(bai_logger, "arm", (int)k + 1);
  bai_logger_log_double(bai_logger, "s", result);
  bai_logger_log_double(bai_logger, "u", mean);
  bai_logger_log_double(bai_logger, "sigma2", sigma2);
  bai_logger_log_double(bai_logger, "samp", sample);
  bai_logger_flush(bai_logger);
  return result;
}

bool rv_normal_predetermined_are_similar(RandomVariables *rvs, const int i,
                                         const int j) {
  if (i == j) {
    return false;
  }
  const RVNormalPredetermined *rv_normal_predetermined =
      (RVNormalPredetermined *)rvs->data;
  return fabs(rv_normal_predetermined->means_and_vars[(ptrdiff_t)(i * 2)] -
              rv_normal_predetermined->means_and_vars[(ptrdiff_t)(j * 2)]) <
             SIMILARITY_EPSILON &&
         fabs(rv_normal_predetermined->means_and_vars[(ptrdiff_t)(i * 2 + 1)] -
              rv_normal_predetermined->means_and_vars[(ptrdiff_t)(j * 2 + 1)]) <
             SIMILARITY_EPSILON;
}

void rv_normal_predetermined_destroy(RandomVariables *rvs) {
  RVNormalPredetermined *rv_normal_predetermined =
      (RVNormalPredetermined *)rvs->data;
  free(rv_normal_predetermined->samples);
  free(rv_normal_predetermined->means_and_vars);
  free(rv_normal_predetermined);
}

void rv_normal_predetermined_create(RandomVariables *rvs, const double *samples,
                                    const uint64_t num_samples,
                                    const double *means_and_vars) {
  rvs->sample_func = rv_normal_predetermined_sample;
  rvs->similar_func = rv_normal_predetermined_are_similar;
  rvs->destroy_data_func = rv_normal_predetermined_destroy;
  rvs->get_best_arm_index_func = rv_unsupported_get_best_arm_index;
  RVNormalPredetermined *rv_normal_predetermined =
      malloc_or_die(sizeof(RVNormalPredetermined));
  rv_normal_predetermined->num_samples = num_samples;
  rv_normal_predetermined->index = 0;
  rv_normal_predetermined->samples =
      malloc_or_die(rv_normal_predetermined->num_samples * sizeof(double));
  memcpy(rv_normal_predetermined->samples, samples,
         rv_normal_predetermined->num_samples * sizeof(double));
  rv_normal_predetermined->means_and_vars =
      malloc_or_die(rvs->num_rvs * 2 * sizeof(double));
  memcpy(rv_normal_predetermined->means_and_vars, means_and_vars,
         rvs->num_rvs * 2 * sizeof(double));
  cpthread_mutex_init(&rv_normal_predetermined->mutex);
  rvs->data = rv_normal_predetermined;
}

void rv_normal_predetermined_reset(RandomVariables *rvs) {
  RVNormalPredetermined *rv_normal_predetermined =
      (RVNormalPredetermined *)rvs->data;
  rv_normal_predetermined->index = 0;
}

typedef struct SimmerWorker {
  Game *game;
  MoveList *move_list;
  XoshiroPRNG *prng;
  // The classic cross sets of the worker's game (see cross_set_cache.h),
  // salted anew for each simulation, whose lexica may not be the last one's.
  CrossSetCache *cross_set_cache;
  uint64_t cross_set_salt;
  // The census rollout's state for this worker's rollouts, made by the first
  // sim that uses the census (see SimArgs.use_census_rollout).
  CensusRolloutWorker *census_rollout_worker;
  // The worker's cache for board-only PAT (see pat_board_cache.h), made by
  // the first sim whose rollouts use it and emptied for each one.
  PATBoardCache *pat_board_cache;
  // The worker's recursive searches (see rlamc.h), made by the first
  // sim whose rollouts use them.
  RlamcWorker *rlamc_worker;
} SimmerWorker;

// The most static plies a rollout plays to finish a game whose bag is empty
// at its horizon (see SimArgs.finish_endgame); the game ends well before.
enum { SIM_FINISH_MAX_PLIES = 40 };

// What a sim's length is estimated from (see
// simmer_expected_thread_generations): the rollouts of a sim that stops once it
// is sure, about the median of default sims, the tiles a ply plays, and the
// plies a thread plays in a second, fewer than the 60,000 of a fast desktop
// core so that a slow one is not overrated.
enum {
  SIMMER_ROLLOUTS_TO_THRESHOLD = 30000,
  SIMMER_TILES_PER_PLY = 5,
  SIMMER_PLIES_PER_SECOND = 25000,
};

// The step of a simulation worker's cross set salt: odd, so a worker's
// salts do not repeat.
static const uint64_t SIMMER_CROSS_SET_SALT_STEP = 0xD1B54A32D192ED03ULL;

typedef struct Simmer {
  Rack *known_opp_rack;
  SimmerWorker **workers;
  // Owned by the caller
  const WinPct *win_pcts;
  const InferenceResults *inference_results;
  // Utility blend weights consumed by rv_sim_sample (see sim_utility_blend
  // in sim_args.h). Copied from SimArgs on create/reset.
  double utility_w_winpct;
  double utility_w_spread;
  double utility_spread_scale;
  ThreadControl *thread_control;
  SimResults *sim_results;
  // The game the plays are made in, which does not change during the sim.
  // Owned by the caller.
  const Game *root_game;
  // The best moves the current simulation's playouts found, by rack, shared
  // by all of its workers.
  BestMoveCarry *best_move_carry;
  // Made by the first sim that uses the census (see use_census_rollout).
  CensusRollout *census_rollout;
  // The leaves of the pool of the tiles neither player has played, which
  // the sim's rollouts read when the mover's leave values are exact (see
  // PoolLeaves), and a copy of the sim's game whose players have them as the
  // rollouts' do, for the census: NULL for any other sim.
  PoolLeaves *pool_leaves;
  Game *pool_leaves_game;
  // The view of the players' wordmap that the workers' players have for this
  // sim (see rollout_wmp.h): NULL when they have the wordmap itself.
  WMPFilterView *rollout_wmp_view;
  // How SimArgs.rlamc_args's recursive rollouts are scored, and the args.
  RlamcEval rlamc_eval;
  RlamcArgs rlamc_args;
  Equity initial_spread;
  int initial_player;
  int dist_size;
  int num_threads;
  // In PGP mode, each autoplay worker has its own simmer with num_threads
  // workers indexed 0..num_threads-1. However, the global rvs_thread_index
  // passed to rv_sim_sample is parent_worker_thread_index + bai_thread_index,
  // which can exceed num_threads-1. Storing parent_worker_thread_index lets us
  // compute the local 0-based worker index: thread_index - parent_offset.
  int parent_worker_thread_index;
  int print_interval;
  int max_num_display_plays;
  int max_num_display_plies;
  bool use_inference;
  bool use_alias_method;
  bool use_margin_forecast;
  // SimArgs.bag_cycle.
  bool bag_cycle;
  // Whether this sim's rollouts are steered by the census, which the first
  // sim that uses it makes (SimArgs.use_census_rollout).
  bool use_census_rollout;
  // SimArgs.finish_endgame.
  bool finish_endgame;
} Simmer;

// A worker's copy of the game plays the sim's rollouts, so both of its
// players take the simming player's rollout PAT settings. Unless those ask
// for the term static evaluation uses, a player with PAT weights gets the
// worker's board cache, emptied for this sim, and with it board-only PAT.
static void simmer_worker_set_rollout_pat(SimmerWorker *simmer_worker,
                                          const SimArgs *sim_args) {
  const bool board_only =
      !sim_args->pat_rollout_disabled && !sim_args->pat_rollout_exact;
  for (int player_index = 0; player_index < 2; player_index++) {
    Player *player = game_get_player(simmer_worker->game, player_index);
    player_set_pat_usage(player, sim_args->pat_rollout_disabled,
                         sim_args->pat_rollout_disabled_classes_mask);
    PATBoardCache *board_cache = NULL;
    if (board_only && player_get_pat(player) != NULL) {
      if (simmer_worker->pat_board_cache == NULL) {
        simmer_worker->pat_board_cache = pat_board_cache_create();
      }
      board_cache = simmer_worker->pat_board_cache;
    }
    player_set_pat_board_cache(player, board_cache);
  }
  if (simmer_worker->pat_board_cache != NULL) {
    pat_board_cache_reset(simmer_worker->pat_board_cache);
  }
}

// The rollouts model the opponent as playing by the simming player's
// pre-endgame adjustments, whichever table the opponent itself plays by: both
// players of a worker's copy of the game take the table of the player on
// turn, and none if that player has none.
static void
simmer_worker_set_rollout_peg_adjust(const SimmerWorker *simmer_worker,
                                     const SimArgs *sim_args) {
  const PegAdjust *peg_adjust = player_get_peg_adjust(game_get_player(
      sim_args->game, game_get_player_on_turn_index(sim_args->game)));
  for (int player_index = 0; player_index < 2; player_index++) {
    player_set_peg_adjust(game_get_player(simmer_worker->game, player_index),
                          peg_adjust);
  }
}

// The same goes for the pool shift (see pool_shift.h): both players of a
// worker's copy of the game take the table and weight of the player on turn.
// A player with other leaves than that table's gets no shift from it. A
// player whose leave values are exact has them for the moves simmed, which
// are generated from the game itself, and the plies of the rollouts take the
// shift at POOL_SHIFT_EXACT_ROLLOUT_WEIGHT_MILLI in their place, unless the
// sim builds the leaves of its pool (see simmer_prepare_pool_leaves).
static void
simmer_worker_set_rollout_pool_shift(const SimmerWorker *simmer_worker,
                                     const SimArgs *sim_args) {
  const Player *simming_player = game_get_player(
      sim_args->game, game_get_player_on_turn_index(sim_args->game));
  int weight_milli = player_get_pool_shift_weight(simming_player);
  if (weight_milli == POOL_SHIFT_EXACT_WEIGHT_MILLI) {
    weight_milli = POOL_SHIFT_EXACT_ROLLOUT_WEIGHT_MILLI;
  }
  for (int player_index = 0; player_index < 2; player_index++) {
    player_set_pool_shift(game_get_player(simmer_worker->game, player_index),
                          player_get_pool_shift_table(simming_player),
                          weight_milli);
  }
}

SimmerWorker *simmer_create_worker(const SimArgs *sim_args) {
  SimmerWorker *simmer_worker = malloc_or_die(sizeof(SimmerWorker));
  simmer_worker->game = game_duplicate(sim_args->game);
  simmer_worker->pat_board_cache = NULL;
  simmer_worker_set_rollout_pat(simmer_worker, sim_args);
  simmer_worker_set_rollout_peg_adjust(simmer_worker, sim_args);
  simmer_worker_set_rollout_pool_shift(simmer_worker, sim_args);
  game_set_backup_mode(simmer_worker->game, BACKUP_MODE_SIMULATION);
  // A rollout plays its candidate and plies, then unplays them all at once,
  // so recording the squares they change beats copying the board twice.
  game_enable_rollout_board_undo(simmer_worker->game);
  // A rollout's plays recompute the cross sets around them, of the same few
  // words again and again.
  simmer_worker->cross_set_cache =
      cross_set_cache_create(CROSS_SET_CACHE_INDEX_BITS);
  simmer_worker->cross_set_salt = SIMMER_CROSS_SET_SALT_STEP;
  cross_set_cache_set_salt(simmer_worker->cross_set_cache,
                           simmer_worker->cross_set_salt);
  game_set_cross_set_cache(simmer_worker->game, simmer_worker->cross_set_cache);
  simmer_worker->move_list = move_list_create(1);
  simmer_worker->prng = prng_create(0);
  simmer_worker->census_rollout_worker = NULL;
  simmer_worker->rlamc_worker = NULL;
  if (sim_args->rlamc_args.enabled) {
    simmer_worker->rlamc_worker = rlamc_worker_create(
        simmer_worker->game, simmer_worker->cross_set_cache);
    rlamc_worker_reset(simmer_worker->rlamc_worker, sim_args->seed);
  }
  return simmer_worker;
}

void simmer_reset_worker(SimmerWorker *simmer_worker, const SimArgs *sim_args) {
  game_copy(simmer_worker->game, sim_args->game);
  simmer_worker->cross_set_salt += SIMMER_CROSS_SET_SALT_STEP;
  cross_set_cache_set_salt(simmer_worker->cross_set_cache,
                           simmer_worker->cross_set_salt);
  simmer_worker_set_rollout_pat(simmer_worker, sim_args);
  simmer_worker_set_rollout_peg_adjust(simmer_worker, sim_args);
  simmer_worker_set_rollout_pool_shift(simmer_worker, sim_args);
  if (sim_args->rlamc_args.enabled && simmer_worker->rlamc_worker == NULL) {
    simmer_worker->rlamc_worker = rlamc_worker_create(
        simmer_worker->game, simmer_worker->cross_set_cache);
  }
  if (simmer_worker->rlamc_worker != NULL) {
    rlamc_worker_reset(simmer_worker->rlamc_worker, sim_args->seed);
  }
}

void simmer_worker_destroy(SimmerWorker *simmer_worker) {
  if (!simmer_worker) {
    return;
  }
  game_destroy(simmer_worker->game);
  cross_set_cache_destroy(simmer_worker->cross_set_cache);
  move_list_destroy(simmer_worker->move_list);
  prng_destroy(simmer_worker->prng);
  census_rollout_worker_destroy(simmer_worker->census_rollout_worker);
  pat_board_cache_destroy(simmer_worker->pat_board_cache);
  rlamc_worker_destroy(simmer_worker->rlamc_worker);
  free(simmer_worker);
}

// Adds the tiles move places (a blank as a blank) to known_rack, as a phony
// challenged off shows them: a letter already known is not counted twice.
static void sim_reveal_played_tiles(const Move *move, Rack *known_rack) {
  Rack played;
  rack_set_dist_size_and_reset(&played, rack_get_dist_size(known_rack));
  const int tiles_length = move_get_tiles_length(move);
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    if (move_get_tile(move, tile_idx) == PLAYED_THROUGH_MARKER) {
      continue;
    }
    rack_add_letter(&played, move_get_rack_tile(move, tile_idx));
  }
  rack_union(known_rack, &played);
}

// One rollout of simmed_play from seed's shuffled bag, rotated left by
// rotation * RACK_SIZE letters (see bag_rotate) before the opponent's rack is
// drawn. When record is non-NULL, the rollout's contributions to its
// SimmedPlay are written there instead of applied. Returns its utility.
static double sim_rollout(const Simmer *simmer, SimmerWorker *simmer_worker,
                          SimmedPlay *simmed_play, const uint64_t seed,
                          const int rotation, SimmedPlaySampleRecord *record) {
  SimResults *sim_results = simmer->sim_results;
  Game *game = simmer_worker->game;
  MoveList *move_list = simmer_worker->move_list;
  const int plies = sim_results_get_num_plies(sim_results);
  const int player_off_turn_index = 1 - game_get_player_on_turn_index(game);
  // Canonicalize the bag before seeding it. game_seed alphabetizes and
  // reshuffles whatever the bag currently holds, so the shuffle -- and
  // therefore the opponent rack drawn below -- depends on the bag's contents,
  // not just the seed. A worker's game copy starts each sim holding the real
  // opponent rack, while every sample after the first starts with those tiles
  // already back in the bag (returned by the previous sample's cleanup). The
  // first sample on each worker therefore drew a different opponent rack than
  // any later sample with the same seed, and which samples ran first depended
  // on how the worker threads interleaved. Returning the rack here makes
  // every sample seed an identical bag, so a sample's value is a pure
  // function of its seed again. set_random_rack's own return_rack_to_bag
  // below is then a no-op.
  return_rack_to_bag(game, player_off_turn_index);

  // This will shuffle the bag, so there is no need
  // to call bag_shuffle explicitly.
  game_seed(game, seed);
  if (rotation > 0) {
    bag_rotate(game_get_bag(game), rotation * RACK_SIZE);
  }

  bool set_player_off_turn_rack_with_known_opp_rack = false;
  if (simmer->use_alias_method) {
    // The inferred leave and the shuffle that replenishes it must be drawn
    // independently. Seeded alike, the alias bin is tied to the first shuffle
    // index, which biases the tiles the opponent draws to fill their rack.
    prng_seed(simmer_worker->prng, seed ^ UINT64_C(0xD1B54A32D192ED03));
    AliasMethod *alias_method =
        inference_results_get_alias_method(simmer->inference_results);
    Rack inferred_rack;
    rack_set_dist_size(&inferred_rack, simmer->dist_size);
    if (alias_method_has_exchanged_racks(alias_method)) {
      // The opponent has just exchanged. The tiles thrown back went into the
      // bag after the new tiles were drawn, so the leave is replenished from
      // the rest of the bag.
      Rack inferred_exchanged;
      rack_set_dist_size(&inferred_exchanged, simmer->dist_size);
      if (alias_method_sample_exchange(alias_method, simmer_worker->prng,
                                       &inferred_rack, &inferred_exchanged)) {
        set_random_rack_after_exchange(game, player_off_turn_index,
                                       &inferred_rack, &inferred_exchanged);
      } else {
        set_player_off_turn_rack_with_known_opp_rack = true;
      }
    } else if (alias_method_sample(alias_method, simmer_worker->prng,
                                   &inferred_rack)) {
      set_random_rack(game, player_off_turn_index, &inferred_rack);
    } else {
      set_player_off_turn_rack_with_known_opp_rack = true;
    }
  } else {
    set_player_off_turn_rack_with_known_opp_rack = true;
  }

  if (set_player_off_turn_rack_with_known_opp_rack) {
    set_random_rack(game, player_off_turn_index, simmer->known_opp_rack);
  }

  // A play challenged off is rolled out as a pass that shows its tiles to
  // the opponent: they join the player's known rack from phonies, which the
  // rollout's searches deal that player (see rlamc_rollout), until the
  // rollout is undone. The game's backups restore scores, not known racks, but
  // in If Only games, where playing the pass adds the tile of a swap to them.
  const bool challenged_off = simmed_play_get_challenged_off(simmed_play);
  Move challenged_pass;
  Rack known_before;
  Rack *known_rack = NULL;
  const Move *candidate = simmed_play_get_move(simmed_play);
  if (challenged_off) {
    known_rack = player_get_known_rack_from_phonies(
        game_get_player(game, simmer->initial_player));
    rack_copy(&known_before, known_rack);
    move_set_as_pass(&challenged_pass);
    if_only_keep_swap(move_get_if_only(candidate), &challenged_pass);
    candidate = &challenged_pass;
  }

  Equity leftover = 0;
  game_set_backup_mode(game, BACKUP_MODE_SIMULATION);
  // For one-ply sims, we need to account for the candidate move's leave value
  if (plies == 1) {
    leftover +=
        get_leftover_value_for_move(game, simmer->initial_player, candidate);
  }
  // play move
  play_move(candidate, game, NULL);
  if (challenged_off) {
    sim_reveal_played_tiles(simmed_play_get_move(simmed_play), known_rack);
  }
  // A challenge bonus, as if the play scored that much more. The backup
  // play_move made restores the score.
  const Equity score_bonus = simmed_play_get_score_bonus(simmed_play);
  if (score_bonus != 0) {
    player_add_to_score(game_get_player(game, simmer->initial_player),
                        score_bonus);
  }
  if (simmer->use_census_rollout) {
    census_rollout_worker_set_candidate(simmer_worker->census_rollout_worker,
                                        simmer->census_rollout, game,
                                        candidate);
  }
  sim_results_increment_node_count(sim_results);
  game_set_backup_mode(game, BACKUP_MODE_OFF);
  // further plies will NOT be backed up.
  for (int ply = 0; ply < plies; ply++) {
    const int player_on_turn_index = game_get_player_on_turn_index(game);

    if (game_over(game)) {
      break;
    }

    const Move *best_play = NULL;
    if (simmer->rlamc_args.enabled &&
        simmer->rlamc_args.levels[0].pre_endgame) {
      // With 1 to RLAMC_PEG_BAG tiles in the bag, RLAMC's pre-endgame rule.
      best_play = rlamc_pre_endgame_play(simmer_worker->rlamc_worker,
                                         &simmer->rlamc_args,
                                         &simmer->rlamc_eval, game, ply);
    }
    if (best_play != NULL) {
      // Chosen by the pre-endgame rule.
    } else if (simmer->rlamc_args.enabled &&
               rlamc_applies_at(&simmer->rlamc_args, ply,
                                bag_get_letters(game_get_bag(game)))) {
      rlamc_worker_set_census(
          simmer_worker->rlamc_worker,
          simmer->use_census_rollout ? simmer_worker->census_rollout_worker
                                     : NULL,
          simmer->use_census_rollout ? simmer->census_rollout : NULL, ply + 1);
      best_play = rlamc_choose_move(
          simmer_worker->rlamc_worker, &simmer->rlamc_args, &simmer->rlamc_eval,
          game, seed ^ ((uint64_t)(ply + 1) * 0xA24BAED4963EE407ULL),
          simmer->best_move_carry);
    } else if (simmer->use_census_rollout) {
      best_play = census_rollout_get_best_move(
          simmer_worker->census_rollout_worker, simmer->census_rollout, game,
          move_list, ply);
    } else {
      best_play = get_top_equity_move_with_carry(game, move_list,
                                                 simmer->best_move_carry);
    }
    // Each player's last play of the rollout leaves tiles the rollout never
    // plays: their value, read before the play draws from the pool.
    Equity this_leftover = 0;
    const bool is_last_play_of_player = ply == plies - 2 || ply == plies - 1;
    if (is_last_play_of_player) {
      this_leftover =
          get_leftover_value_for_move(game, player_on_turn_index, best_play);
    }

    // On the final ply the resulting cross-sets are never read (no further move
    // generation happens before game_unplay_last_move restores the board), so
    // skip the cross-set update for that play, unless the finish below will
    // generate moves after it: the bag it tests is the one this play's draw
    // leaves.
    if (ply == plies - 1 &&
        !(simmer->finish_endgame &&
          bag_letters_after_play(game_get_bag(game), best_play) == 0)) {
      play_move_no_cross_set_update(best_play, game, NULL);
    } else {
      play_move(best_play, game, NULL);
    }
    sim_results_increment_node_count(sim_results);
    if (is_last_play_of_player) {
      if (player_on_turn_index == simmer->initial_player) {
        leftover += this_leftover;
      } else {
        leftover -= this_leftover;
      }
    }
    simmed_play_add_stats_for_ply(simmed_play, ply, best_play, record);
  }

  // With finish_endgame, a rollout whose bag is empty at its horizon plays
  // on by static equity to the end of the game, which then scores it.
  bool horizon_plies_odd = plies % 2 == 1;
  bool finish_ran = false;
  if (simmer->finish_endgame && !game_over(game) &&
      bag_get_letters(game_get_bag(game)) == 0) {
    finish_ran = true;
    int extra_plies = 0;
    // With RLAMC, both players finish by search too (RLAMC_LOW_BAG).
    const bool search_finish = simmer->rlamc_args.enabled;
    while (!game_over(game) && extra_plies < SIM_FINISH_MAX_PLIES) {
      const Move *play;
      if (search_finish) {
        rlamc_worker_set_census(simmer_worker->rlamc_worker, NULL, NULL, 0);
        play = rlamc_choose_move(simmer_worker->rlamc_worker,
                                 &simmer->rlamc_args, &simmer->rlamc_eval, game,
                                 seed ^ ((uint64_t)(plies + extra_plies + 1) *
                                         0xA24BAED4963EE407ULL),
                                 simmer->best_move_carry);
      } else {
        play = get_top_equity_move_with_carry(game, move_list,
                                              simmer->best_move_carry);
      }
      play_move(play, game, NULL);
      sim_results_increment_node_count(sim_results);
      extra_plies++;
    }
    if (!game_over(game)) {
      horizon_plies_odd =
          game_get_player_on_turn_index(game) == simmer->initial_player;
    }
  }
  // With finish_endgame, a game that has ended is scored by its final spread
  // alone, whether it ended in the finish or within the rollout's plies. So
  // is one the finish stopped at SIM_FINISH_MAX_PLIES: the finish has played
  // and scored the tiles whose leave values leftover holds.
  if (simmer->finish_endgame && (finish_ran || game_over(game))) {
    leftover = 0;
  }

  const Equity spread =
      player_get_score(game_get_player(game, simmer->initial_player)) -
      player_get_score(game_get_player(game, 1 - simmer->initial_player));
  const int horizon_on_turn_index = game_get_player_on_turn_index(game);
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  const int on_turn_rack_tiles = rack_get_total_letters(
      player_get_rack(game_get_player(game, horizon_on_turn_index)));
  const int off_turn_rack_tiles = rack_get_total_letters(
      player_get_rack(game_get_player(game, 1 - horizon_on_turn_index)));
  const game_end_reason_t game_end_reason = game_get_game_end_reason(game);
  // With the margin forecast, the equity and the utility's spread term use
  // the projected final margin: the horizon spread and leave values plus the
  // expected swing from the horizon's bag and rack sizes, which carries who is
  // likely to get the last turns. The win% lookup already accounts for the
  // state and still uses the horizon spread.
  Equity projected_leftover = leftover;
  if (simmer->use_margin_forecast && game_end_reason == GAME_END_REASON_NONE) {
    Equity expected_swing = win_pct_get_expected_swing(
        simmer->win_pcts, (unsigned int)bag_tiles,
        (unsigned int)on_turn_rack_tiles, (unsigned int)off_turn_rack_tiles);
    if (horizon_on_turn_index != simmer->initial_player) {
      expected_swing = -expected_swing;
    }
    projected_leftover = leftover + expected_swing;
  }
  simmed_play_add_equity_stat(simmed_play, simmer->initial_spread, spread,
                              projected_leftover, record);
  const double wpct = simmed_play_add_win_pct_stat(
      simmer->win_pcts, simmed_play, spread, leftover, game_end_reason,
      bag_tiles, on_turn_rack_tiles, off_turn_rack_tiles, horizon_plies_odd,
      record);
  // reset to first state. we only need to restore one backup.
  game_unplay_last_move(game);
  if (known_rack) {
    rack_copy(known_rack, &known_before);
  }
  return_rack_to_bag(game, player_off_turn_index);

  const Equity utility_spread =
      simmer->use_margin_forecast ? spread + projected_leftover : spread;
  const double utility =
      sim_utility_blend(wpct, utility_spread, simmer->utility_w_winpct,
                        simmer->utility_w_spread, simmer->utility_spread_scale);
  // With a zero spread weight, utility_stat is never read: BU is hidden from
  // display (see show_bu in sim_string.c) and both the best-move choice and
  // sort comparator fall back to win_pct_stat/equity_stat instead (see
  // sim_results_get_best_move and compare_simmed_plays). Skip the extra
  // mutex lock + stat_push on this hot path in that case.
  if (simmer->utility_w_spread > 0.0) {
    simmed_play_add_utility_stat(simmed_play, utility, record);
  }
  return utility;
}

int rv_sim_bag_cycle_rotations(const Game *game) {
  const int unseen = bag_get_letters(game_get_bag(game)) +
                     rack_get_total_letters(player_get_rack(game_get_player(
                         game, 1 - game_get_player_on_turn_index(game))));
  return unseen > RACK_SIZE ? (unseen + RACK_SIZE - 1) / RACK_SIZE : 1;
}

// A bag-cycled sample (SimArgs.bag_cycle): one rollout per rotation of
// seed's shuffled bag by RACK_SIZE letters, until the rotations wrap around,
// so that every unseen letter starts on the opponent's rack once (once or
// twice when the letters don't divide evenly). The rotations share one
// shuffle, so their mean is one sample, with the equity, leftover, win% and
// utility averaged over them and the per-ply statistics taken from the first
// rotation. Records into record, or applies under the play's lock once when
// it is NULL. Returns the mean utility.
static double sim_cycled_rollouts(const Simmer *simmer,
                                  SimmerWorker *simmer_worker,
                                  SimmedPlay *simmed_play, const uint64_t seed,
                                  SimmedPlaySampleRecord *record) {
  const int rotations = rv_sim_bag_cycle_rotations(simmer_worker->game);
  SimmedPlaySampleRecord combined;
  SimmedPlaySampleRecord *out = record != NULL ? record : &combined;
  simmed_play_sample_record_clear(out);
  SimmedPlaySampleRecord rollout;
  double utility_sum = 0.0;
  double win_pct_sum = 0.0;
  double equity_sum = 0.0;
  double leftover_sum = 0.0;
  for (int rotation = 0; rotation < rotations; rotation++) {
    simmed_play_sample_record_clear(&rollout);
    utility_sum += sim_rollout(simmer, simmer_worker, simmed_play, seed,
                               rotation, &rollout);
    if (rotation == 0) {
      *out = rollout;
    }
    equity_sum += (double)rollout.equity_sample;
    leftover_sum += (double)rollout.leftover;
    win_pct_sum += rollout.win_pct;
  }
  const double scale = 1.0 / (double)rotations;
  out->equity_sample = (Equity)llround(equity_sum * scale);
  out->leftover = (Equity)llround(leftover_sum * scale);
  out->win_pct = win_pct_sum * scale;
  out->utility = utility_sum * scale;
  out->num_rollouts = rotations;
  if (record == NULL) {
    simmed_play_apply_sample_record(simmed_play, out);
    sim_results_add_iteration_count(simmer->sim_results, (uint64_t)rotations);
  }
  return out->utility;
}

// When record is non-NULL, the sample's contributions to its SimmedPlay are
// written there instead of applied; rv_sim_apply_record applies them.
static double rv_sim_sample_impl(RandomVariables *rvs,
                                 const uint64_t play_index,
                                 const uint64_t reserved_seed,
                                 const int thread_index,
                                 const uint64_t sample_count,
                                 SimmedPlaySampleRecord *record) {
  Simmer *simmer = (Simmer *)rvs->data;
  SimResults *sim_results = simmer->sim_results;
  SimmedPlay *simmed_play =
      sim_results_get_simmed_play(sim_results, (int)play_index);
  // In PGP mode, rvs_thread_index = parent_worker_thread_index +
  // bai_thread_index. The local index into the workers array is always
  // bai_thread_index (0-based), while the global thread_index is used for
  // movegen to avoid cache conflicts.
  const int local_worker_index =
      thread_index - simmer->parent_worker_thread_index;
  if (local_worker_index < 0 || local_worker_index >= simmer->num_threads) {
    log_fatal("local worker index (%d) is out of bounds for simmer with "
              "num_threads %d (thread_index=%d, parent=%d)",
              local_worker_index, simmer->num_threads, thread_index,
              simmer->parent_worker_thread_index);
  }
  SimmerWorker *simmer_worker = simmer->workers[local_worker_index];
  if (record) {
    simmed_play_sample_record_clear(record);
  }
  // A caller that scheduled this sample ahead of time already reserved its
  // seed; only draw one here when it did not.
  const uint64_t seed = (reserved_seed != RVS_SEED_UNRESERVED)
                            ? reserved_seed
                            : simmed_play_get_seed(simmed_play);
  double utility;
  if (!simmer->bag_cycle) {
    utility = sim_rollout(simmer, simmer_worker, simmed_play, seed, 0, record);
    // A recorded sample is counted when its record is applied.
    if (!record) {
      sim_results_increment_iteration_count(sim_results);
    }
  } else {
    utility =
        sim_cycled_rollouts(simmer, simmer_worker, simmed_play, seed, record);
  }
  if (simmer->print_interval > 0 &&
      sample_count % simmer->print_interval == 0) {
    sim_results_print(simmer->thread_control, simmer_worker->game,
                      simmer->sim_results, simmer->max_num_display_plays,
                      simmer->max_num_display_plies, true, false, NULL);
  }
  return utility;
}

double rv_sim_sample(RandomVariables *rvs, const uint64_t play_index,
                     const uint64_t reserved_seed, const int thread_index,
                     const uint64_t sample_count,
                     BAILogger __attribute__((unused)) * bai_logger) {
  return rv_sim_sample_impl(rvs, play_index, reserved_seed, thread_index,
                            sample_count, NULL);
}

static double
rv_sim_sample_into_record(RandomVariables *rvs, const uint64_t play_index,
                          const uint64_t reserved_seed, const int thread_index,
                          const uint64_t sample_count,
                          BAILogger __attribute__((unused)) * bai_logger,
                          void *record) {
  return rv_sim_sample_impl(rvs, play_index, reserved_seed, thread_index,
                            sample_count, (SimmedPlaySampleRecord *)record);
}

static void rv_sim_apply_record(const RandomVariables *rvs,
                                const uint64_t play_index, const void *record) {
  const Simmer *simmer = (const Simmer *)rvs->data;
  simmed_play_apply_sample_record(
      sim_results_get_simmed_play(simmer->sim_results, (int)play_index),
      (const SimmedPlaySampleRecord *)record);
  sim_results_add_iteration_count(
      simmer->sim_results,
      (uint64_t)((const SimmedPlaySampleRecord *)record)->num_rollouts);
}

// Reserves arm k's next rollout seed. All plays' PRNGs are seeded from the
// same sim seed, so arm k's n-th reserved seed is the same value for every
// arm: common random numbers across arms, for free.
static uint64_t rv_sim_next_seed(RandomVariables *rvs, const uint64_t k) {
  const Simmer *simmer = (const Simmer *)rvs->data;
  return simmed_play_get_seed(
      sim_results_get_simmed_play(simmer->sim_results, (int)k));
}

static uint64_t rv_sim_peek_seed(RandomVariables *rvs, const uint64_t k,
                                 const uint64_t ahead) {
  const Simmer *simmer = (const Simmer *)rvs->data;
  return simmed_play_peek_seed(
      sim_results_get_simmed_play(simmer->sim_results, (int)k), ahead);
}

static int rv_sim_get_best_arm_index(const RandomVariables *rvs) {
  const Simmer *simmer = (const Simmer *)rvs->data;
  return sim_results_get_best_move_index(simmer->sim_results);
}

bool rv_sim_are_similar(RandomVariables *rvs, const int i, const int j) {
  const Simmer *simmer = (Simmer *)rvs->data;
  return sim_results_plays_are_similar(simmer->sim_results, i, j);
}

static bool rv_sim_is_dominated_by(RandomVariables *rvs, const int k,
                                   const int other) {
  const Simmer *simmer = (const Simmer *)rvs->data;
  const SimmedPlay *simmed_play =
      sim_results_get_simmed_play(simmer->sim_results, k);
  const SimmedPlay *other_simmed_play =
      sim_results_get_simmed_play(simmer->sim_results, other);
  // A play simmed as challenged off is a pass, whatever its tiles.
  if (simmed_play_get_challenged_off(simmed_play) ||
      simmed_play_get_challenged_off(other_simmed_play)) {
    return false;
  }
  const Move *play = simmed_play_get_move(simmed_play);
  const Move *other_play = simmed_play_get_move(other_simmed_play);
  const Equity score =
      move_get_score(play) + simmed_play_get_score_bonus(simmed_play);
  const Equity other_score = move_get_score(other_play) +
                             simmed_play_get_score_bonus(other_simmed_play);
  if (score > other_score || (score == other_score && k <= other) ||
      !play_dominance_same_future(simmer->root_game, play, other_play)) {
    return false;
  }
  sim_results_set_play_is_dominated(simmer->sim_results, k, other);
  return true;
}

static void rv_sim_set_is_close_to_best(RandomVariables *rvs, const int k,
                                        const bool is_close_to_best) {
  const Simmer *simmer = (const Simmer *)rvs->data;
  sim_results_set_play_is_close_to_best(simmer->sim_results, k,
                                        is_close_to_best);
}

void rv_sim_destroy(RandomVariables *rvs) {
  Simmer *simmer = (Simmer *)rvs->data;
  rack_destroy(simmer->known_opp_rack);
  for (int thread_index = 0; thread_index < simmer->num_threads;
       thread_index++) {
    simmer_worker_destroy(simmer->workers[thread_index]);
  }
  free(simmer->workers);
  best_move_carry_destroy(simmer->best_move_carry);
  census_rollout_destroy(simmer->census_rollout);
  game_destroy(simmer->pool_leaves_game);
  pool_leaves_destroy(simmer->pool_leaves);
  wmp_filter_view_destroy(simmer->rollout_wmp_view);
  free(simmer);
}

// Frees the census and its workers, which a sim without the census does not
// read, so that they do not hold their memory through it.
static void simmer_release_census_rollout(Simmer *simmer) {
  census_rollout_destroy(simmer->census_rollout);
  simmer->census_rollout = NULL;
  for (int thread_index = 0; thread_index < simmer->num_threads;
       thread_index++) {
    SimmerWorker *simmer_worker = simmer->workers[thread_index];
    census_rollout_worker_destroy(simmer_worker->census_rollout_worker);
    simmer_worker->census_rollout_worker = NULL;
  }
}

uint64_t rv_sim_census_rollout_held_bytes(const RandomVariables *rvs) {
  const Simmer *simmer = (const Simmer *)rvs->data;
  uint64_t bytes = census_rollout_held_bytes(simmer->census_rollout);
  for (int thread_index = 0; thread_index < simmer->num_threads;
       thread_index++) {
    bytes += census_rollout_worker_held_bytes(
        simmer->workers[thread_index]->census_rollout_worker);
  }
  return bytes;
}

bool rv_sim_has_rollout_wmp_view(const RandomVariables *rvs) {
  return ((const Simmer *)rvs->data)->rollout_wmp_view != NULL;
}

// The rollouts the sim is likely to play, short of a time limit: its sample
// limit without a stopping threshold, and otherwise what its caller expects,
// SIMMER_ROLLOUTS_TO_THRESHOLD if that is not given, or its sample minimum for
// every play if that is more, up to the limit. A bag-cycled sample is a cycle
// of draws_per_sample rollouts.
static uint64_t simmer_expected_rollouts(const SimArgs *sim_args) {
  const BAIOptions *bai_options = &sim_args->bai_options;
  const uint64_t draws_per_sample =
      bai_options->draws_per_sample > 1 ? bai_options->draws_per_sample : 1;
  uint64_t samples = bai_options->sample_limit;
  if (bai_options->threshold != BAI_THRESHOLD_NONE) {
    uint64_t expected_samples =
        (uint64_t)move_list_get_count(sim_args->move_list) *
        bai_options->sample_minimum;
    const uint64_t samples_to_threshold =
        (sim_args->expected_rollouts > 0 ? sim_args->expected_rollouts
                                         : SIMMER_ROLLOUTS_TO_THRESHOLD) /
        draws_per_sample;
    if (expected_samples < samples_to_threshold) {
      expected_samples = samples_to_threshold;
    }
    if (expected_samples < samples) {
      samples = expected_samples;
    }
  }
  return samples * draws_per_sample;
}

// The move generations each of the sim's threads can make in the time limit and
// what is left of the move's movegen budget: UINT64_MAX without either.
static uint64_t simmer_max_thread_generations(const SimArgs *sim_args) {
  uint64_t generations = UINT64_MAX;
  const double time_limit_seconds = sim_args->bai_options.time_limit_seconds;
  if (time_limit_seconds > 0) {
    const double timed_generations =
        time_limit_seconds * SIMMER_PLIES_PER_SECOND;
    if (timed_generations < (double)generations) {
      generations = (uint64_t)timed_generations;
    }
  }
  const MovegenBudget *budget = gen_get_movegen_budget();
  if (budget != NULL && budget->limit > 0) {
    const uint64_t spent = movegen_budget_get_spent(budget);
    const uint64_t left = budget->limit > spent ? budget->limit - spent : 0;
    const uint64_t thread_left = left / (uint64_t)sim_args->num_threads;
    if (thread_left < generations) {
      generations = thread_left;
    }
  }
  return generations;
}

// The rollouts the sim is likely to play, as many as fit in the time limit and
// the move's movegen budget.
static uint64_t simmer_expected_timed_rollouts(const SimArgs *sim_args) {
  const uint64_t rollouts = simmer_expected_rollouts(sim_args);
  const uint64_t thread_generations = simmer_max_thread_generations(sim_args);
  if (thread_generations == UINT64_MAX || sim_args->num_plies < 1) {
    return rollouts;
  }
  const uint64_t timed_rollouts = thread_generations *
                                  (uint64_t)sim_args->num_threads /
                                  (uint64_t)sim_args->num_plies;
  return timed_rollouts < rollouts ? timed_rollouts : rollouts;
}

// Gives the pool leaves built from table's leaves to the players of game that
// have those leaves. A player with others keeps them, and gets no shift, as in
// simmer_worker_set_rollout_pool_shift. The game's players are changed through
// the game, as in the functions that set a worker's rollout players above.
static void simmer_set_pool_leaves_players(const Simmer *simmer,
                                           const PoolShiftTable *table,
                                           const Game *game) {
  for (int player_index = 0; player_index < 2; player_index++) {
    Player *player = game_get_player(game, player_index);
    if (!pool_shift_table_matches_klv(table, player_get_klv(player))) {
      continue;
    }
    player_set_leaves(player, simmer->pool_leaves->klv);
    player_set_pool_shift(player, simmer->pool_leaves->table,
                          POOL_SHIFT_POOL_LEAVES_WEIGHT_MILLI);
  }
}

// At the start of a sim, after its workers have the sim's game: when the
// mover's leave values are exact and the bag holds at least a rack, builds
// the leaves of the pool of the bag and both racks and gives them to the
// players of every worker's game that have the mover's leaves, in place of
// those leaves and the pool shift simmer_worker_set_rollout_pool_shift gave
// them.
static void simmer_prepare_pool_leaves(Simmer *simmer,
                                       const SimArgs *sim_args) {
  game_destroy(simmer->pool_leaves_game);
  simmer->pool_leaves_game = NULL;
  pool_leaves_destroy(simmer->pool_leaves);
  simmer->pool_leaves = NULL;
  const Game *game = sim_args->game;
  const int mover_index = game_get_player_on_turn_index(game);
  const Player *mover = game_get_player(game, mover_index);
  const PoolShiftTable *table = player_get_pool_shift_table(mover);
  if (table == NULL ||
      player_get_pool_shift_weight(mover) != POOL_SHIFT_EXACT_WEIGHT_MILLI ||
      table->exact_values == NULL ||
      table->ld_size != ld_get_size(game_get_ld(game)) ||
      !pool_shift_table_matches_klv(table, player_get_klv(mover)) ||
      game_get_real_bag_size(game) < RACK_SIZE) {
    return;
  }
  simmer->pool_leaves = pool_leaves_create(
      table, game_get_ld(game), game_get_bag(game),
      player_get_rack(game_get_player(game, 1 - mover_index)),
      player_get_rack(mover), simmer->num_threads);
  for (int thread_index = 0; thread_index < simmer->num_threads;
       thread_index++) {
    simmer_set_pool_leaves_players(simmer, table,
                                   simmer->workers[thread_index]->game);
  }
  simmer->pool_leaves_game = game_duplicate(game);
  simmer_set_pool_leaves_players(simmer, table, simmer->pool_leaves_game);
}

// The game the census reads the leaves and the pool shift of: the rollouts'.
static const Game *simmer_get_census_game(const Simmer *simmer,
                                          const SimArgs *sim_args) {
  return simmer->pool_leaves_game != NULL ? simmer->pool_leaves_game
                                          : sim_args->game;
}

// At the start of a sim steered by the census: the census of its position and
// candidates, built on the sim's threads, and a census worker for each of its
// workers. Under -scensus auto, the census steers the sim only when the
// rollouts it is likely to play pay for the candidates' tables; when they do
// not, it keeps what it holds for a later sim. A sim without the census
// releases it.
static void simmer_prepare_census_rollout(Simmer *simmer,
                                          const SimArgs *sim_args) {
  simmer->use_census_rollout = sim_args->use_census_rollout;
  if (!simmer->use_census_rollout) {
    simmer_release_census_rollout(simmer);
    sim_results_set_census_rollout(simmer->sim_results, false);
    return;
  }
  if (simmer->census_rollout == NULL) {
    simmer->census_rollout = census_rollout_create(simmer->num_threads);
  }
  if (sim_args->census_rollout_auto) {
    simmer->use_census_rollout = census_rollout_prepare_if_it_pays(
        simmer->census_rollout, simmer_get_census_game(simmer, sim_args),
        sim_args->move_list, simmer_expected_timed_rollouts(sim_args),
        sim_args->num_plies, sim_args->bai_options.time_limit_seconds);
  } else {
    census_rollout_prepare(simmer->census_rollout,
                           simmer_get_census_game(simmer, sim_args),
                           sim_args->move_list);
  }
  sim_results_set_census_rollout(simmer->sim_results,
                                 simmer->use_census_rollout);
  if (!simmer->use_census_rollout) {
    return;
  }
  for (int thread_index = 0; thread_index < simmer->num_threads;
       thread_index++) {
    SimmerWorker *simmer_worker = simmer->workers[thread_index];
    if (simmer_worker->census_rollout_worker == NULL) {
      simmer_worker->census_rollout_worker = census_rollout_worker_create();
    }
  }
}

// The move generations from full racks each of the sim's threads is likely to
// make: the plies of its share of the expected rollouts, as many as fit in the
// time limit and the move's movegen budget.
static uint64_t simmer_expected_thread_generations(const SimArgs *sim_args) {
  // Once the bag is empty a rollout ends in a few plies, most of them quick,
  // from few tiles: they count as two.
  int plies = game_get_real_bag_size(sim_args->game) / SIMMER_TILES_PER_PLY + 2;
  if (sim_args->num_plies < plies) {
    plies = sim_args->num_plies;
  }
  const uint64_t num_threads = (uint64_t)sim_args->num_threads;
  const uint64_t generations =
      simmer_expected_rollouts(sim_args) / num_threads * (uint64_t)plies;
  const uint64_t max_generations = simmer_max_thread_generations(sim_args);
  return generations < max_generations ? generations : max_generations;
}

// At the start of a sim, after its workers have the sim's game, and with it the
// players' own wordmap: gives both players of every worker's game a view of it
// if that pays for this sim (see rollout_wmp.h). The last sim's view goes: it
// has the words of another position. A resumed sim makes its own again.
//
// Only the workers' games have the view, and so the copies of them that
// recursive rollouts play from, whose positions a rollout can reach. The census
// steers their generations by scores it reads off the word graph. The caller's
// games keep the wordmap: the candidates, LAMC's universe and an inference are
// generated from them, the last from an earlier position with more words.
static void simmer_prepare_rollout_wmp(Simmer *simmer,
                                       const SimArgs *sim_args) {
  wmp_filter_view_destroy(simmer->rollout_wmp_view);
  simmer->rollout_wmp_view =
      rollout_wmp_create_view(simmer->workers[0]->game, sim_args->move_list,
                              simmer_expected_thread_generations(sim_args));
  if (simmer->rollout_wmp_view == NULL) {
    return;
  }
  const WMP *view_wmp = wmp_filter_view_get_wmp(simmer->rollout_wmp_view);
  for (int thread_index = 0; thread_index < simmer->num_threads;
       thread_index++) {
    const Game *worker_game = simmer->workers[thread_index]->game;
    for (int player_index = 0; player_index < 2; player_index++) {
      player_set_wmp(game_get_player(worker_game, player_index), view_wmp);
    }
  }
}

// True when the sim args request a resume and the existing results are
// compatible (same play and ply counts). The reset is skipped in that
// case so sampling keeps accumulating onto the existing per-play stats
// — the move list is expected to hold the same plays the SimResults
// was built from (sampling reads moves from the SimmedPlays).
static bool rv_sim_can_resume(const SimArgs *sim_args,
                              const SimResults *sim_results) {
  return sim_args->resume_results &&
         sim_results_get_number_of_plays(sim_results) ==
             move_list_get_count(sim_args->move_list) &&
         sim_results_get_num_plies(sim_results) == sim_args->num_plies;
}

static void simmer_set_rlamc(Simmer *simmer, const SimArgs *sim_args) {
  simmer->finish_endgame = sim_args->finish_endgame;
  simmer->rlamc_args = sim_args->rlamc_args;
  // The pre-endgame rule plays only in sims that start with
  // RLAMC_PEG_MIN_ROOT_BAG tiles or more in the bag.
  if (game_get_real_bag_size(sim_args->game) < RLAMC_PEG_MIN_ROOT_BAG) {
    simmer->rlamc_args.levels[0].pre_endgame = false;
  }
  simmer->rlamc_eval.win_pcts = sim_args->win_pcts;
  simmer->rlamc_eval.utility_w_winpct = sim_args->utility_w_winpct;
  simmer->rlamc_eval.utility_w_spread = sim_args->utility_w_spread;
  simmer->rlamc_eval.utility_spread_scale = sim_args->utility_spread_scale;
  simmer->rlamc_eval.finish_endgame = sim_args->finish_endgame;
}

RandomVariables *rv_sim_create(RandomVariables *rvs, const SimArgs *sim_args,
                               SimResults *sim_results,
                               const Rack *results_rack,
                               const Rack *results_known_opp_rack) {
  rvs->sample_func = rv_sim_sample;
  rvs->similar_func = rv_sim_are_similar;
  rvs->dominated_func = rv_sim_is_dominated_by;
  rvs->close_to_best_func = rv_sim_set_is_close_to_best;
  rvs->destroy_data_func = rv_sim_destroy;
  rvs->get_best_arm_index_func = rv_sim_get_best_arm_index;
  rvs->next_seed_func = rv_sim_next_seed;
  rvs->peek_seed_func = rv_sim_peek_seed;
  rvs->arms_share_seeds = true;
  rvs->samples_are_unit = true;
  rvs->sample_into_record_func = rv_sim_sample_into_record;
  rvs->apply_record_func = rv_sim_apply_record;
  rvs->sample_record_size = sizeof(SimmedPlaySampleRecord);

  rvs->num_rvs = move_list_get_count(sim_args->move_list);

  Simmer *simmer = malloc_or_die(sizeof(Simmer));
  ThreadControl *thread_control = sim_args->thread_control;

  simmer->root_game = sim_args->game;
  rvs->can_prune_similar =
      board_get_tiles_played(game_get_board(sim_args->game)) > 0;
  simmer->initial_player = game_get_player_on_turn_index(sim_args->game);
  const Player *player =
      game_get_player(sim_args->game, simmer->initial_player);
  const Player *opponent =
      game_get_player(sim_args->game, 1 - simmer->initial_player);

  simmer->initial_spread =
      player_get_score(player) - player_get_score(opponent);

  const Rack *known_opp_rack = sim_args->known_opp_rack;
  if (known_opp_rack && !rack_is_empty(known_opp_rack)) {
    simmer->known_opp_rack = rack_duplicate(known_opp_rack);
  } else {
    simmer->known_opp_rack = NULL;
  }

  simmer->dist_size = ld_get_size(game_get_ld(sim_args->game));

  simmer->num_threads = sim_args->num_threads;
  simmer->parent_worker_thread_index =
      sim_args->bai_options.parent_worker_thread_index;
  simmer->print_interval = sim_args->print_interval;
  simmer->max_num_display_plays = sim_args->max_num_display_plays;
  simmer->max_num_display_plies = sim_args->max_num_display_plies;

  simmer->workers =
      malloc_or_die((sizeof(SimmerWorker *)) * (simmer->num_threads));
  for (int thread_index = 0; thread_index < simmer->num_threads;
       thread_index++) {
    simmer->workers[thread_index] = simmer_create_worker(sim_args);
  }
  simmer->best_move_carry =
      best_move_carry_create(SIM_BEST_MOVE_CARRY_BUCKETS, true);

  simmer->win_pcts = sim_args->win_pcts;
  simmer->use_inference = sim_args->use_inference;
  simmer->use_alias_method =
      simmer->use_inference &&
      (!simmer->known_opp_rack || rack_is_empty(simmer->known_opp_rack) ||
       sim_args->inference_holds_known_opp_rack);
  simmer->inference_results = sim_args->inference_results;

  simmer->utility_w_winpct = sim_args->utility_w_winpct;
  simmer->utility_w_spread = sim_args->utility_w_spread;
  rvs->win_pct_weight = win_pct_weight_with_spread(sim_args->utility_w_winpct,
                                                   sim_args->utility_w_spread);
  simmer->utility_spread_scale = sim_args->utility_spread_scale;
  simmer->use_margin_forecast = sim_args->use_margin_forecast;
  simmer->bag_cycle = sim_args->bag_cycle;
  simmer_set_rlamc(simmer, sim_args);

  simmer->thread_control = thread_control;

  if (!rv_sim_can_resume(sim_args, sim_results)) {
    sim_results_reset(sim_args->move_list, sim_results, sim_args->num_plies,
                      sim_args->seed, sim_args->use_heat_map, results_rack,
                      results_known_opp_rack);
  }
  simmer->sim_results = sim_results;
  simmer->census_rollout = NULL;
  simmer->pool_leaves = NULL;
  simmer->pool_leaves_game = NULL;
  simmer->rollout_wmp_view = NULL;
  simmer_prepare_pool_leaves(simmer, sim_args);
  simmer_prepare_rollout_wmp(simmer, sim_args);
  simmer_prepare_census_rollout(simmer, sim_args);

  rvs->data = simmer;
  return rvs;
}

void rv_sim_reset(RandomVariables *rvs, const SimArgs *sim_args,
                  const Rack *results_rack,
                  const Rack *results_known_opp_rack) {
  Simmer *simmer = (Simmer *)rvs->data;
  rvs->num_rvs = move_list_get_count(sim_args->move_list);

  simmer->root_game = sim_args->game;
  rvs->can_prune_similar =
      board_get_tiles_played(game_get_board(sim_args->game)) > 0;
  simmer->initial_player = game_get_player_on_turn_index(sim_args->game);
  const Player *player =
      game_get_player(sim_args->game, simmer->initial_player);
  const Player *opponent =
      game_get_player(sim_args->game, 1 - simmer->initial_player);

  simmer->initial_spread =
      player_get_score(player) - player_get_score(opponent);

  const Rack *known_opp_rack = sim_args->known_opp_rack;
  if (known_opp_rack && !rack_is_empty(known_opp_rack)) {
    if (!simmer->known_opp_rack) {
      simmer->known_opp_rack = rack_duplicate(known_opp_rack);
    } else {
      rack_copy(simmer->known_opp_rack, known_opp_rack);
    }
  } else {
    if (simmer->known_opp_rack) {
      // FIXME: avoid repeated alloc/free if resetting multiple times
      rack_destroy(simmer->known_opp_rack);
    }
    simmer->known_opp_rack = NULL;
  }

  for (int thread_index = 0; thread_index < simmer->num_threads;
       thread_index++) {
    simmer_reset_worker(simmer->workers[thread_index], sim_args);
  }
  best_move_carry_reset(simmer->best_move_carry);

  simmer->win_pcts = sim_args->win_pcts;
  simmer->use_inference = sim_args->use_inference;
  simmer->use_alias_method =
      simmer->use_inference &&
      (!simmer->known_opp_rack || rack_is_empty(simmer->known_opp_rack) ||
       sim_args->inference_holds_known_opp_rack);
  simmer->inference_results = sim_args->inference_results;

  simmer->utility_w_winpct = sim_args->utility_w_winpct;
  simmer->utility_w_spread = sim_args->utility_w_spread;
  rvs->win_pct_weight = win_pct_weight_with_spread(sim_args->utility_w_winpct,
                                                   sim_args->utility_w_spread);
  simmer->utility_spread_scale = sim_args->utility_spread_scale;
  simmer->use_margin_forecast = sim_args->use_margin_forecast;
  simmer->bag_cycle = sim_args->bag_cycle;
  simmer_set_rlamc(simmer, sim_args);

  if (!rv_sim_can_resume(sim_args, simmer->sim_results)) {
    sim_results_reset(sim_args->move_list, simmer->sim_results,
                      sim_args->num_plies, sim_args->seed,
                      sim_args->use_heat_map, results_rack,
                      results_known_opp_rack);
  }
  simmer_prepare_pool_leaves(simmer, sim_args);
  simmer_prepare_rollout_wmp(simmer, sim_args);
  simmer_prepare_census_rollout(simmer, sim_args);
}

typedef struct RVTable {
  uint64_t num_samples;
  double *samples;
  uint64_t *cursors;
  bool arms_are_similar;
  cpthread_mutex_t mutex;
} RVTable;

static double rv_table_sample(RandomVariables *rvs, const uint64_t k,
                              const uint64_t
                              __attribute__((unused)) reserved_seed,
                              const int __attribute__((unused)) thread_index,
                              const uint64_t
                              __attribute__((unused)) sample_count,
                              BAILogger __attribute__((unused)) * bai_logger) {
  RVTable *table = (RVTable *)rvs->data;
  cpthread_mutex_lock(&table->mutex);
  const uint64_t index = table->cursors[k]++;
  cpthread_mutex_unlock(&table->mutex);
  if (index >= table->num_samples) {
    log_fatal("ran out of table samples for arm %llu", (unsigned long long)k);
  }
  return table->samples[k * table->num_samples + index];
}

static bool rv_table_are_similar(RandomVariables *rvs,
                                 const int __attribute__((unused)) i,
                                 const int __attribute__((unused)) j) {
  return ((const RVTable *)rvs->data)->arms_are_similar;
}

static void rv_table_destroy(RandomVariables *rvs) {
  RVTable *table = (RVTable *)rvs->data;
  free(table->samples);
  free(table->cursors);
  free(table);
}

// Copies the samples of rvs->num_rvs arms, replacing any the table held, and
// starts every arm over, so that a reset may change the arms and samples.
static void rv_table_load(RandomVariables *rvs, const double *samples,
                          const uint64_t num_samples) {
  RVTable *table = (RVTable *)rvs->data;
  free(table->samples);
  free(table->cursors);
  table->num_samples = num_samples;
  table->samples = malloc_or_die(sizeof(double) * rvs->num_rvs * num_samples);
  memcpy(table->samples, samples, sizeof(double) * rvs->num_rvs * num_samples);
  table->cursors = malloc_or_die(sizeof(uint64_t) * rvs->num_rvs);
  for (uint64_t arm = 0; arm < rvs->num_rvs; arm++) {
    table->cursors[arm] = 0;
  }
}

static void rv_table_create(RandomVariables *rvs, const double *samples,
                            const uint64_t num_samples) {
  rvs->sample_func = rv_table_sample;
  rvs->similar_func = rv_table_are_similar;
  rvs->destroy_data_func = rv_table_destroy;
  rvs->get_best_arm_index_func = rv_unsupported_get_best_arm_index;
  RVTable *table = malloc_or_die(sizeof(RVTable));
  table->samples = NULL;
  table->cursors = NULL;
  cpthread_mutex_init(&table->mutex);
  rvs->data = table;
  rv_table_load(rvs, samples, num_samples);
}

typedef struct RVSubset {
  RandomVariables *base;
  const int *arm_indices;
  RVSubsetStats *stats;
} RVSubset;

static double rv_subset_record(const RVSubset *subset, const uint64_t base_arm,
                               const double value) {
  if (subset->stats) {
    const RVSubsetStats *stats = subset->stats;
    atomic_fetch_add(&stats->counts[base_arm], 1);
    atomic_fetch_add(&stats->sums[base_arm],
                     (int64_t)llround(value * (double)BAI_FIXED_POINT_SCALE));
    atomic_fetch_add(
        &stats->squares[base_arm],
        (int64_t)llround(value * value * (double)BAI_FIXED_POINT_SCALE));
  }
  return value;
}

static uint64_t rv_subset_base_arm(const RandomVariables *rvs,
                                   const uint64_t k) {
  const RVSubset *subset = (const RVSubset *)rvs->data;
  return (uint64_t)subset->arm_indices[k];
}

static double rv_subset_sample(RandomVariables *rvs, const uint64_t k,
                               const uint64_t reserved_seed,
                               const int thread_index,
                               const uint64_t sample_count,
                               BAILogger *bai_logger) {
  const RVSubset *subset = (const RVSubset *)rvs->data;
  RandomVariables *base = subset->base;
  const uint64_t base_arm = rv_subset_base_arm(rvs, k);
  return rv_subset_record(subset, base_arm,
                          base->sample_func(base, base_arm, reserved_seed,
                                            thread_index, sample_count,
                                            bai_logger));
}

static double rv_subset_sample_into_record(
    RandomVariables *rvs, const uint64_t k, const uint64_t reserved_seed,
    const int thread_index, const uint64_t sample_count, BAILogger *bai_logger,
    void *record) {
  const RVSubset *subset = (const RVSubset *)rvs->data;
  RandomVariables *base = subset->base;
  const uint64_t base_arm = rv_subset_base_arm(rvs, k);
  return rv_subset_record(
      subset, base_arm,
      base->sample_into_record_func(base, base_arm, reserved_seed, thread_index,
                                    sample_count, bai_logger, record));
}

static void rv_subset_apply_record(const RandomVariables *rvs, const uint64_t k,
                                   const void *record) {
  const RandomVariables *base = ((const RVSubset *)rvs->data)->base;
  base->apply_record_func(base, rv_subset_base_arm(rvs, k), record);
}

static uint64_t rv_subset_next_seed(RandomVariables *rvs, const uint64_t k) {
  return rvs_next_seed(((RVSubset *)rvs->data)->base,
                       rv_subset_base_arm(rvs, k));
}

static uint64_t rv_subset_peek_seed(RandomVariables *rvs, const uint64_t k,
                                    const uint64_t ahead) {
  return rvs_peek_seed(((RVSubset *)rvs->data)->base,
                       rv_subset_base_arm(rvs, k), ahead);
}

static bool rv_subset_are_similar(RandomVariables *rvs, const int i,
                                  const int j) {
  return rvs_are_similar(((RVSubset *)rvs->data)->base,
                         (int)rv_subset_base_arm(rvs, (uint64_t)i),
                         (int)rv_subset_base_arm(rvs, (uint64_t)j));
}

static bool rv_subset_is_dominated_by(RandomVariables *rvs, const int k,
                                      const int other) {
  return rvs_is_dominated_by(((RVSubset *)rvs->data)->base,
                             (int)rv_subset_base_arm(rvs, (uint64_t)k),
                             (int)rv_subset_base_arm(rvs, (uint64_t)other));
}

static void rv_subset_set_is_close_to_best(RandomVariables *rvs, const int k,
                                           const bool is_close_to_best) {
  rvs_set_is_close_to_best(((RVSubset *)rvs->data)->base,
                           (int)rv_subset_base_arm(rvs, (uint64_t)k),
                           is_close_to_best);
}

static void rv_subset_destroy(RandomVariables *rvs) { free(rvs->data); }

static void rv_subset_point_at_base(RandomVariables *rvs,
                                    const RandomVariablesArgs *rvs_args) {
  RVSubset *subset = (RVSubset *)rvs->data;
  RandomVariables *base = rvs_args->base_rvs;
  subset->base = base;
  subset->arm_indices = rvs_args->arm_indices;
  subset->stats = rvs_args->subset_stats;
  rvs->arms_share_seeds = base->arms_share_seeds;
  rvs->samples_are_unit = base->samples_are_unit;
  rvs->win_pct_weight = base->win_pct_weight;
  rvs->dominated_func = base->dominated_func ? rv_subset_is_dominated_by : NULL;
  rvs->close_to_best_func =
      base->close_to_best_func ? rv_subset_set_is_close_to_best : NULL;
  rvs->can_prune_similar = base->can_prune_similar;
  rvs->next_seed_func = base->next_seed_func ? rv_subset_next_seed : NULL;
  rvs->peek_seed_func = base->peek_seed_func ? rv_subset_peek_seed : NULL;
  rvs->sample_into_record_func =
      base->sample_into_record_func ? rv_subset_sample_into_record : NULL;
  rvs->apply_record_func =
      base->apply_record_func ? rv_subset_apply_record : NULL;
  rvs->sample_record_size = base->sample_record_size;
}

static void rv_subset_create(RandomVariables *rvs,
                             const RandomVariablesArgs *rvs_args) {
  rvs->sample_func = rv_subset_sample;
  rvs->similar_func = rv_subset_are_similar;
  rvs->destroy_data_func = rv_subset_destroy;
  rvs->get_best_arm_index_func = rv_unsupported_get_best_arm_index;
  rvs->data = malloc_or_die(sizeof(RVSubset));
  rv_subset_point_at_base(rvs, rvs_args);
}

RandomVariables *rvs_create(const RandomVariablesArgs *rvs_args) {
  RandomVariables *rvs = malloc_or_die(sizeof(RandomVariables));
  rvs->dominated_func = NULL;
  rvs->close_to_best_func = NULL;
  rvs->can_prune_similar = true;
  rvs->next_seed_func = NULL;
  rvs->peek_seed_func = NULL;
  rvs->arms_share_seeds = false;
  rvs->samples_are_unit = false;
  rvs->win_pct_weight = 0.0;
  rvs->sample_into_record_func = NULL;
  rvs->apply_record_func = NULL;
  rvs->sample_record_size = 0;
  // The num_rvs field will be overwritten in the rv_sim_create function
  // since it is cumbersome and unnecessary for the caller to set
  // rvs_args->num_rvs for simmed plays.
  rvs->num_rvs = rvs_args->num_rvs;
  atomic_store(&rvs->total_samples, 0);
  switch (rvs_args->type) {
  case RANDOM_VARIABLES_UNIFORM:
    rv_uniform_create(rvs, rvs_args->seed);
    break;
  case RANDOM_VARIABLES_UNIFORM_PREDETERMINED:
    rv_uniform_predetermined_create(rvs, rvs_args->samples,
                                    rvs_args->num_samples);
    break;
  case RANDOM_VARIABLES_NORMAL:
    rv_normal_create(rvs, rvs_args->seed, rvs_args->means_and_vars);
    break;
  case RANDOM_VARIABLES_NORMAL_PREDETERMINED:
    rv_normal_predetermined_create(rvs, rvs_args->samples,
                                   rvs_args->num_samples,
                                   rvs_args->means_and_vars);
    break;
  case RANDOM_VARIABLES_SIMMED_PLAYS:
    rv_sim_create(rvs, rvs_args->sim_args, rvs_args->sim_results,
                  rvs_args->results_rack, rvs_args->results_known_opp_rack);
    break;
  case RANDOM_VARIABLES_SUBSET:
    rv_subset_create(rvs, rvs_args);
    break;
  case RANDOM_VARIABLES_TABLE:
    rv_table_create(rvs, rvs_args->samples, rvs_args->num_samples);
    rvs->arms_share_seeds = rvs_args->table_is_sim;
    rvs->samples_are_unit = rvs_args->table_is_sim;
    rvs->win_pct_weight =
        rvs_args->table_is_sim
            ? win_pct_weight_with_spread(1.0, rvs_args->table_spread_weight)
            : 0.0;
    ((RVTable *)rvs->data)->arms_are_similar = rvs_args->table_arms_are_similar;
    break;
  }
  return rvs;
}

void rvs_reset(RandomVariables *rvs, const RandomVariablesArgs *rvs_args) {
  rvs->num_rvs = rvs_args->num_rvs;
  atomic_store(&rvs->total_samples, 0);
  switch (rvs_args->type) {
  case RANDOM_VARIABLES_UNIFORM:
    rv_uniform_reset(rvs, rvs_args->seed);
    break;
  case RANDOM_VARIABLES_UNIFORM_PREDETERMINED:
    rv_uniform_predetermined_reset(rvs);
    break;
  case RANDOM_VARIABLES_NORMAL:
    rv_normal_reset(rvs, rvs_args->seed);
    break;
  case RANDOM_VARIABLES_NORMAL_PREDETERMINED:
    rv_normal_predetermined_reset(rvs);
    break;
  case RANDOM_VARIABLES_SIMMED_PLAYS:
    rv_sim_reset(rvs, rvs_args->sim_args, rvs_args->results_rack,
                 rvs_args->results_known_opp_rack);
    break;
  case RANDOM_VARIABLES_SUBSET:
    rv_subset_point_at_base(rvs, rvs_args);
    break;
  case RANDOM_VARIABLES_TABLE:
    rv_table_load(rvs, rvs_args->samples, rvs_args->num_samples);
    break;
  }
}

void rvs_destroy(RandomVariables *rvs) {
  if (!rvs) {
    return;
  }
  if (rvs->destroy_data_func == NULL) {
    return;
  }
  rvs->destroy_data_func(rvs);
  free(rvs);
}

double rvs_sample(RandomVariables *rvs, const uint64_t k,
                  const int thread_index, BAILogger *bai_logger) {
  return rvs_sample_with_seed(rvs, k, RVS_SEED_UNRESERVED, thread_index,
                              bai_logger, NULL);
}

// Samples arm k using a seed reserved earlier by rvs_next_seed. Random
// variables that do not draw from a seed ignore it. With a non-NULL record
// (of rvs_get_sample_record_size bytes), a random variable that supports
// records writes the sample's effect there instead of applying it.
double rvs_sample_with_seed(RandomVariables *rvs, const uint64_t k,
                            const uint64_t reserved_seed,
                            const int thread_index, BAILogger *bai_logger,
                            void *record) {
  const uint64_t prev_total_samples = atomic_fetch_add(&rvs->total_samples, 1);
  if (record != NULL && rvs->sample_into_record_func != NULL) {
    return rvs->sample_into_record_func(rvs, k, reserved_seed, thread_index,
                                        prev_total_samples + 1, bai_logger,
                                        record);
  }
  return rvs->sample_func(rvs, k, reserved_seed, thread_index,
                          prev_total_samples + 1, bai_logger);
}

uint64_t rvs_peek_seed(RandomVariables *rvs, const uint64_t k,
                       const uint64_t ahead) {
  if (rvs->peek_seed_func == NULL) {
    return RVS_SEED_UNRESERVED;
  }
  return rvs->peek_seed_func(rvs, k, ahead);
}

size_t rvs_get_sample_record_size(const RandomVariables *rvs) {
  return rvs->sample_record_size;
}

void rvs_apply_sample_record(const RandomVariables *rvs, const uint64_t k,
                             const void *record) {
  if (rvs->apply_record_func != NULL) {
    rvs->apply_record_func(rvs, k, record);
  }
}

bool rvs_arms_share_seeds(const RandomVariables *rvs) {
  return rvs->arms_share_seeds;
}

bool rvs_samples_are_unit(const RandomVariables *rvs) {
  return rvs->samples_are_unit;
}

double rvs_get_win_pct_weight(const RandomVariables *rvs) {
  return rvs->win_pct_weight;
}

uint64_t rvs_next_seed(RandomVariables *rvs, const uint64_t k) {
  if (rvs->next_seed_func == NULL) {
    return RVS_SEED_UNRESERVED;
  }
  return rvs->next_seed_func(rvs, k);
}

bool rvs_are_similar(RandomVariables *rvs, const int i, const int j) {
  return rvs->similar_func(rvs, i, j);
}

bool rvs_can_have_dominated_arms(const RandomVariables *rvs) {
  return rvs->dominated_func != NULL;
}

bool rvs_is_dominated_by(RandomVariables *rvs, const int k, const int other) {
  return rvs->dominated_func != NULL && rvs->dominated_func(rvs, k, other);
}

bool rvs_can_prune_similar(const RandomVariables *rvs) {
  return rvs->can_prune_similar;
}

void rvs_set_is_close_to_best(RandomVariables *rvs, const int k,
                              const bool is_close_to_best) {
  if (rvs->close_to_best_func != NULL) {
    rvs->close_to_best_func(rvs, k, is_close_to_best);
  }
}

uint64_t rvs_get_num_rvs(const RandomVariables *rvs) { return rvs->num_rvs; }

// NOT THREAD SAFE: caller is responsible for ensuring thread safety.
uint64_t rvs_get_total_samples(const RandomVariables *rvs) {
  return rvs->total_samples;
}

int rvs_get_best_arm_index(const RandomVariables *rvs) {
  return rvs->get_best_arm_index_func(rvs);
}