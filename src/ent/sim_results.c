#include "sim_results.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../def/bai_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/rack_defs.h"
#include "../util/io_util.h"
#include "../util/stable_sort.h"
#include "bai_result.h"
#include "equity.h"
#include "heat_map.h"
#include "move.h"
#include "rack.h"
#include "stats.h"
#include "win_pct.h"
#include "xoshiro.h"
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// A win% this close to 0 or 1 is too close for its samples' variance to be
// trusted.
#define SIM_RESULTS_LOW_WIN_PCT 0.05

// The largest standard deviation that values between 0 and 1 can have.
#define SIM_RESULTS_MAX_WIN_PCT_STDEV 0.5

enum {
  // The dominating play index of a play that no other play dominates.
  SIM_RESULTS_NOT_DOMINATED = -1,
};

typedef struct PlyInfo {
  Stat *score_stat;
  Stat *bingo_stat;
  HeatMap *heat_map;
  uint64_t ply_info_counts[NUM_PLY_INFO_COUNT_TYPES];
} PlyInfo;

// An exactly order-independent mean. compare_simmed_plays ranks plays by mean
// win%, mean equity and mean blended utility, and those rankings decide which
// move the sim returns. Reading them from the Stat objects below made the
// choice depend on the order samples happened to complete in: Stat keeps a
// running Welford mean, and double addition is not associative, so an
// identical multiset of samples merged in a different order gives a
// last-bit-different mean -- enough to flip the comparison between two
// near-tied plays, and therefore enough to make a multithreaded sim return a
// different move than a single-threaded one.
//
// Integer addition is exactly commutative and associative, so these sums are
// a pure function of the sample multiset. The Stat objects are still
// maintained for display (variance, standard error, and the printed mean).
//
// win% and blended utility are both in [0, 1] and are scaled by
// BAI_FIXED_POINT_SCALE, the same scale BAI uses, so the means move selection
// ranks by are bit-identical to BAI's arm means. 10^9 samples * 2^30 is about
// 1.07e18, well inside int64.
typedef struct ExactMean {
  int64_t scaled_sum;
  uint64_t num_samples;
} ExactMean;

static inline void exact_mean_reset(ExactMean *exact_mean) {
  exact_mean->scaled_sum = 0;
  exact_mean->num_samples = 0;
}

static inline void exact_mean_push_scaled(ExactMean *exact_mean,
                                          const int64_t scaled_value) {
  exact_mean->scaled_sum += scaled_value;
  exact_mean->num_samples++;
}

// Scales a value in [0, 1] into the fixed-point domain.
static inline int64_t exact_mean_scale_unit_value(const double value) {
  return llround(value * (double)BAI_FIXED_POINT_SCALE);
}

// The division runs on an exact integer numerator in a fixed operation order,
// so the result is bit-reproducible for a given sample multiset.
static inline double exact_mean_get(const ExactMean *exact_mean,
                                    const double value_per_unit) {
  if (exact_mean->num_samples == 0) {
    return 0.0;
  }
  return (double)exact_mean->scaled_sum * value_per_unit /
         (double)exact_mean->num_samples;
}

static inline double exact_mean_get_unit(const ExactMean *exact_mean) {
  return exact_mean_get(exact_mean, 1.0 / (double)BAI_FIXED_POINT_SCALE);
}

// Equity is accumulated as raw millipoints; the mean is reported in points.
static inline double exact_mean_get_equity(const ExactMean *exact_mean) {
  return exact_mean_get(exact_mean, 1.0 / (double)EQUITY_RESOLUTION);
}

struct SimmedPlay {
  Move move;
  Stat *equity_stat;
  Stat *leftover_stat;
  Stat *win_pct_stat;
  // Mean of the per-sample blended utility (see sim_utility_blend). Only
  // meaningful for comparison/display when utility_w_spread > 0.
  Stat *utility_stat;
  // The rollouts behind the samples: one per sample, or a bag-cycled sample's
  // rotations. For display; the stats count samples.
  uint64_t num_rollouts;
  // Exact, order-independent counterparts of the three stats above that
  // compare_simmed_plays ranks by. equity accumulates raw Equity millipoints,
  // which are already integral, so its mean carries no quantization at all.
  ExactMean exact_equity;
  ExactMean exact_win_pct;
  ExactMean exact_utility;
  uint64_t similarity_key;
  // The index of another play of the sim that is worth at least as much
  // whatever happens (see rvs_is_dominated_by), so that this one is never the
  // best, or SIM_RESULTS_NOT_DOMINATED.
  int dominating_play_index;
  // Whether the sim stopped having ruled this play out for being similar to
  // its best play and no better by more than its margin.
  bool is_close_to_best;
  int play_index_by_sort_type;
  XoshiroPRNG *prng;
  int num_alloc_plies;
  PlyInfo *ply_infos;
  cpthread_mutex_t mutex;
  double cutoff;
  // Copied from SimResults at the same points cutoff is refreshed. Nonzero
  // means the BU (blended utility) stat is meaningful for this play.
  double utility_w_spread;
  // Points added to the player's score after the play in each rollout: a
  // challenge bonus the play is simmed with (simmed_play_set_adjustment).
  Equity score_bonus;
  // Whether the play is simmed as a phony challenged off: each rollout plays
  // a pass instead, and the opponent knows the play's tiles are on the
  // player's rack.
  bool challenged_off;
};

struct SimResults {
  int num_simmed_plays;
  int num_alloc_simmed_plays;
  int num_plies;
  atomic_uint_least64_t iteration_count;
  atomic_uint_least64_t node_count;
  cpthread_mutex_t simmed_plays_mutex;
  cpthread_mutex_t display_mutex;
  SimmedPlay **simmed_plays;
  SimmedPlay **display_simmed_plays;
  Rack rack;
  Rack known_opp_rack;
  BAIResult *bai_result;
  bool valid_for_current_game_state;
  double cutoff;
  // Utility-blend spread weight the last sim ran with (the SimArgs value,
  // recorded by simulate()). Selects the best-move path in
  // sim_results_get_best_move; see the comment there.
  double utility_w_spread;
  uint64_t num_infer_leaves;
  // Whether the census steered the last sim's rollouts.
  bool census_rollout;
  // Whether every rollout of a play is the same, so that one shows its result
  // exactly.
  bool is_exact;
};

void ply_info_init(PlyInfo *ply_info, bool use_heat_map) {
  ply_info->score_stat = stat_create(true);
  ply_info->bingo_stat = stat_create(true);
  if (use_heat_map) {
    ply_info->heat_map = heat_map_create();
  } else {
    ply_info->heat_map = NULL;
  }
  memset(ply_info->ply_info_counts, 0, sizeof(ply_info->ply_info_counts));
}

void ply_info_reset(PlyInfo *ply_info, bool use_heat_map) {
  stat_reset(ply_info->score_stat);
  stat_reset(ply_info->bingo_stat);
  if (use_heat_map) {
    if (!ply_info->heat_map) {
      ply_info->heat_map = heat_map_create();
    } else {
      heat_map_reset(ply_info->heat_map);
    }
  } else {
    heat_map_destroy(ply_info->heat_map);
    ply_info->heat_map = NULL;
  }
  memset(ply_info->ply_info_counts, 0, sizeof(ply_info->ply_info_counts));
}

SimmedPlay *simmed_play_create(const MoveList *move_list, int num_plies,
                               uint64_t seed, double cutoff, bool use_heat_map,
                               const int i) {
  SimmedPlay *simmed_play = malloc_or_die(sizeof(SimmedPlay));
  move_copy(&simmed_play->move, move_list_get_move(move_list, i));
  simmed_play->equity_stat = stat_create(true);
  simmed_play->leftover_stat = stat_create(true);
  simmed_play->win_pct_stat = stat_create(true);
  simmed_play->utility_stat = stat_create(true);
  exact_mean_reset(&simmed_play->exact_equity);
  exact_mean_reset(&simmed_play->exact_win_pct);
  exact_mean_reset(&simmed_play->exact_utility);
  simmed_play->num_rollouts = 0;
  simmed_play->num_alloc_plies = num_plies;
  simmed_play->ply_infos = malloc_or_die(sizeof(PlyInfo) * num_plies);
  for (int j = 0; j < num_plies; j++) {
    ply_info_init(&simmed_play->ply_infos[j], use_heat_map);
  }
  simmed_play->similarity_key = 0;
  simmed_play->dominating_play_index = SIM_RESULTS_NOT_DOMINATED;
  simmed_play->is_close_to_best = false;
  simmed_play->play_index_by_sort_type = i;
  simmed_play->cutoff = cutoff;
  simmed_play->utility_w_spread = 0.0;
  simmed_play->score_bonus = 0;
  simmed_play->challenged_off = false;
  simmed_play->prng = prng_create(seed);
  cpthread_mutex_init(&simmed_play->mutex);
  return simmed_play;
}

SimmedPlay *simmed_play_reset(SimmedPlay *simmed_play,
                              const MoveList *move_list, int new_num_plies,
                              uint64_t seed, double cutoff, bool use_heat_map,
                              const int i) {
  move_copy(&simmed_play->move, move_list_get_move(move_list, i));
  stat_reset(simmed_play->equity_stat);
  stat_reset(simmed_play->leftover_stat);
  stat_reset(simmed_play->win_pct_stat);
  stat_reset(simmed_play->utility_stat);
  exact_mean_reset(&simmed_play->exact_equity);
  exact_mean_reset(&simmed_play->exact_win_pct);
  exact_mean_reset(&simmed_play->exact_utility);
  simmed_play->num_rollouts = 0;
  for (int j = 0; j < simmed_play->num_alloc_plies && j < new_num_plies; j++) {
    ply_info_reset(&simmed_play->ply_infos[j], use_heat_map);
  }
  if (new_num_plies > simmed_play->num_alloc_plies) {
    simmed_play->ply_infos =
        realloc_or_die(simmed_play->ply_infos, sizeof(PlyInfo) * new_num_plies);
    for (int j = simmed_play->num_alloc_plies; j < new_num_plies; j++) {
      ply_info_init(&simmed_play->ply_infos[j], use_heat_map);
    }
    simmed_play->num_alloc_plies = new_num_plies;
  }
  simmed_play->similarity_key = 0;
  simmed_play->dominating_play_index = SIM_RESULTS_NOT_DOMINATED;
  simmed_play->is_close_to_best = false;
  simmed_play->play_index_by_sort_type = i;
  simmed_play->cutoff = cutoff;
  simmed_play->score_bonus = 0;
  simmed_play->challenged_off = false;
  prng_seed(simmed_play->prng, seed);
  return simmed_play;
}

SimmedPlay **create_simmed_plays_array(const MoveList *move_list,
                                       const int num_simmed_plays,
                                       const int num_plies, const uint64_t seed,
                                       const double cutoff,
                                       const bool use_heat_map) {
  SimmedPlay **simmed_plays =
      malloc_or_die((sizeof(SimmedPlay *)) * num_simmed_plays);
  for (int i = 0; i < num_simmed_plays; i++) {
    simmed_plays[i] =
        simmed_play_create(move_list, num_plies, seed, cutoff, use_heat_map, i);
  }
  return simmed_plays;
}

SimmedPlay **
realloc_simmed_plays_array(SimmedPlay **simmed_plays, const MoveList *move_list,
                           const int old_num_alloc_sps,
                           const int new_num_alloc_sps, const int num_plies,
                           const uint64_t seed, const double cutoff,
                           const bool use_heat_map) {
  simmed_plays =
      realloc_or_die(simmed_plays, (sizeof(SimmedPlay *)) * new_num_alloc_sps);
  for (int i = old_num_alloc_sps; i < new_num_alloc_sps; i++) {
    simmed_plays[i] =
        simmed_play_create(move_list, num_plies, seed, cutoff, use_heat_map, i);
  }
  return simmed_plays;
}

void sim_results_create_simmed_plays(SimResults *sim_results,
                                     const MoveList *move_list, int num_plies,
                                     uint64_t seed, bool use_heat_map) {
  const int num_simmed_plays = move_list_get_count(move_list);
  sim_results->num_simmed_plays = num_simmed_plays;
  sim_results->num_alloc_simmed_plays = num_simmed_plays;
  sim_results->num_plies = num_plies;
  // FIXME: ensure heatmaps are off for sim autoplay
  sim_results->simmed_plays =
      create_simmed_plays_array(move_list, num_simmed_plays, num_plies, seed,
                                sim_results->cutoff, use_heat_map);
  // FIXME: don't create display simmed plays for sim autoplay
  sim_results->display_simmed_plays = create_simmed_plays_array(
      move_list, num_simmed_plays, num_plies, 0, 0, false);
}

void sim_results_simmed_plays_reset(SimResults *sim_results,
                                    const MoveList *move_list, int num_plies,
                                    uint64_t seed, bool use_heat_map) {
  const int new_num_sps = move_list_get_count(move_list);
  for (int i = 0; i < sim_results->num_alloc_simmed_plays && i < new_num_sps;
       i++) {
    simmed_play_reset(sim_results->simmed_plays[i], move_list, num_plies, seed,
                      sim_results->cutoff, use_heat_map, i);
    simmed_play_reset(sim_results->display_simmed_plays[i], move_list,
                      num_plies, 0, 0, false, i);
  }
  sim_results->num_plies = num_plies;
  sim_results->num_simmed_plays = new_num_sps;
  if (new_num_sps > sim_results->num_alloc_simmed_plays) {
    sim_results->simmed_plays = realloc_simmed_plays_array(
        sim_results->simmed_plays, move_list,
        sim_results->num_alloc_simmed_plays, new_num_sps, num_plies, seed,
        sim_results->cutoff, use_heat_map);
    sim_results->display_simmed_plays =
        realloc_simmed_plays_array(sim_results->display_simmed_plays, move_list,
                                   sim_results->num_alloc_simmed_plays,
                                   new_num_sps, num_plies, 0, 0, false);
    sim_results->num_alloc_simmed_plays = new_num_sps;
  }
}

// Does not copy the following fields:
// - PRNG
// - mutex
// - heat_map
// - num_alloc_plies
// - cutoff
// - utility_w_spread
void simmed_play_copy(SimmedPlay *dst, const SimmedPlay *src,
                      const int num_plies) {
  move_copy(&dst->move, &src->move);
  stat_copy(dst->equity_stat, src->equity_stat);
  stat_copy(dst->leftover_stat, src->leftover_stat);
  stat_copy(dst->win_pct_stat, src->win_pct_stat);
  stat_copy(dst->utility_stat, src->utility_stat);
  dst->exact_equity = src->exact_equity;
  dst->exact_win_pct = src->exact_win_pct;
  dst->exact_utility = src->exact_utility;
  dst->num_rollouts = src->num_rollouts;
  dst->similarity_key = src->similarity_key;
  dst->dominating_play_index = src->dominating_play_index;
  dst->is_close_to_best = src->is_close_to_best;
  dst->play_index_by_sort_type = src->play_index_by_sort_type;
  dst->score_bonus = src->score_bonus;
  dst->challenged_off = src->challenged_off;
  for (int i = 0; i < num_plies; i++) {
    stat_copy(dst->ply_infos[i].score_stat, src->ply_infos[i].score_stat);
    stat_copy(dst->ply_infos[i].bingo_stat, src->ply_infos[i].bingo_stat);
    memcpy(dst->ply_infos[i].ply_info_counts, src->ply_infos[i].ply_info_counts,
           sizeof(dst->ply_infos[i].ply_info_counts));
  }
}

// A full, independent copy of src, for a buffered SimResults that must
// support the same reads (and re-sorts/re-renders) as the original
// without aliasing any of its memory. The mutex is fresh; the PRNG state is
// copied so a resumed simulation continues the same random stream.
static SimmedPlay *simmed_play_duplicate(const SimmedPlay *src) {
  SimmedPlay *dst = malloc_or_die(sizeof(SimmedPlay));
  move_copy(&dst->move, &src->move);
  dst->equity_stat = stat_create(true);
  stat_copy(dst->equity_stat, src->equity_stat);
  dst->leftover_stat = stat_create(true);
  stat_copy(dst->leftover_stat, src->leftover_stat);
  dst->win_pct_stat = stat_create(true);
  stat_copy(dst->win_pct_stat, src->win_pct_stat);
  dst->utility_stat = stat_create(true);
  stat_copy(dst->utility_stat, src->utility_stat);
  dst->exact_equity = src->exact_equity;
  dst->exact_win_pct = src->exact_win_pct;
  dst->exact_utility = src->exact_utility;
  dst->num_rollouts = src->num_rollouts;
  dst->similarity_key = src->similarity_key;
  dst->dominating_play_index = src->dominating_play_index;
  dst->is_close_to_best = src->is_close_to_best;
  dst->play_index_by_sort_type = src->play_index_by_sort_type;
  dst->score_bonus = src->score_bonus;
  dst->challenged_off = src->challenged_off;
  dst->num_alloc_plies = src->num_alloc_plies;
  dst->ply_infos = malloc_or_die(sizeof(PlyInfo) * src->num_alloc_plies);
  for (int i = 0; i < src->num_alloc_plies; i++) {
    dst->ply_infos[i].score_stat = stat_create(true);
    stat_copy(dst->ply_infos[i].score_stat, src->ply_infos[i].score_stat);
    dst->ply_infos[i].bingo_stat = stat_create(true);
    stat_copy(dst->ply_infos[i].bingo_stat, src->ply_infos[i].bingo_stat);
    if (src->ply_infos[i].heat_map) {
      dst->ply_infos[i].heat_map = heat_map_create();
      // HeatMap is a plain value type (fixed-size arrays, no owned
      // pointers), so a struct copy is a correct full duplicate.
      *dst->ply_infos[i].heat_map = *src->ply_infos[i].heat_map;
    } else {
      dst->ply_infos[i].heat_map = NULL;
    }
    memcpy(dst->ply_infos[i].ply_info_counts, src->ply_infos[i].ply_info_counts,
           sizeof(dst->ply_infos[i].ply_info_counts));
  }
  dst->cutoff = src->cutoff;
  dst->utility_w_spread = src->utility_w_spread;
  dst->prng = prng_create(0);
  prng_copy(dst->prng, src->prng);
  cpthread_mutex_init(&dst->mutex);
  return dst;
}

void simmed_plays_destroy(SimmedPlay **simmed_plays, int num_alloc_sps) {
  if (!simmed_plays) {
    return;
  }
  for (int i = 0; i < num_alloc_sps; i++) {
    for (int j = 0; j < simmed_plays[i]->num_alloc_plies; j++) {
      stat_destroy(simmed_plays[i]->ply_infos[j].bingo_stat);
      stat_destroy(simmed_plays[i]->ply_infos[j].score_stat);
      heat_map_destroy(simmed_plays[i]->ply_infos[j].heat_map);
    }
    free(simmed_plays[i]->ply_infos);
    stat_destroy(simmed_plays[i]->equity_stat);
    stat_destroy(simmed_plays[i]->leftover_stat);
    stat_destroy(simmed_plays[i]->win_pct_stat);
    stat_destroy(simmed_plays[i]->utility_stat);
    prng_destroy(simmed_plays[i]->prng);
    free(simmed_plays[i]);
  }
  free(simmed_plays);
}

void sim_results_destroy(SimResults *sim_results) {
  if (!sim_results) {
    return;
  }
  simmed_plays_destroy(sim_results->simmed_plays,
                       sim_results->num_alloc_simmed_plays);
  simmed_plays_destroy(sim_results->display_simmed_plays,
                       sim_results->num_alloc_simmed_plays);
  bai_result_destroy(sim_results->bai_result);
  free(sim_results);
}

void sim_results_lock_simmed_plays(SimResults *sim_results) {
  cpthread_mutex_lock(&sim_results->simmed_plays_mutex);
}

void sim_results_unlock_simmed_plays(SimResults *sim_results) {
  cpthread_mutex_unlock(&sim_results->simmed_plays_mutex);
}

void sim_results_reset(const MoveList *move_list, SimResults *sim_results,
                       int num_plies, uint64_t seed, bool use_heat_map,
                       const Rack *rack, const Rack *known_opp_rack) {
  cpthread_mutex_lock(&sim_results->display_mutex);
  // The plays are this sim's, so the status is too: running, from now.
  bai_result_reset(sim_results->bai_result, 0);
  if (rack) {
    sim_results->rack = *rack;
    if (known_opp_rack) {
      sim_results->known_opp_rack = *known_opp_rack;
    } else {
      rack_set_dist_size_and_reset(&sim_results->known_opp_rack, 0);
    }
  }
  if (!sim_results->simmed_plays) {
    sim_results_create_simmed_plays(sim_results, move_list, num_plies, seed,
                                    use_heat_map);
  } else {
    sim_results_simmed_plays_reset(sim_results, move_list, num_plies, seed,
                                   use_heat_map);
  }
  atomic_init(&sim_results->node_count, 0);
  atomic_init(&sim_results->iteration_count, 0);
  sim_results->valid_for_current_game_state = false;
  cpthread_mutex_unlock(&sim_results->display_mutex);
}

void sim_results_clear(SimResults *sim_results) {
  cpthread_mutex_lock(&sim_results->display_mutex);
  sim_results->num_simmed_plays = 0;
  atomic_store(&sim_results->node_count, 0);
  atomic_store(&sim_results->iteration_count, 0);
  // The last sim's inference is not this one's: until this sim's inference
  // ends, the results report none.
  sim_results->num_infer_leaves = 0;
  sim_results->valid_for_current_game_state = false;
  cpthread_mutex_unlock(&sim_results->display_mutex);
}

SimResults *sim_results_create(const double cutoff) {
  SimResults *sim_results = malloc_or_die(sizeof(SimResults));
  sim_results->num_simmed_plays = 0;
  sim_results->num_alloc_simmed_plays = 0;
  sim_results->num_plies = 0;
  atomic_init(&sim_results->node_count, 0);
  atomic_init(&sim_results->iteration_count, 0);
  cpthread_mutex_init(&sim_results->simmed_plays_mutex);
  cpthread_mutex_init(&sim_results->display_mutex);
  sim_results->simmed_plays = NULL;
  sim_results->display_simmed_plays = NULL;
  sim_results->bai_result = bai_result_create();
  sim_results->valid_for_current_game_state = false;
  sim_results->cutoff = cutoff;
  sim_results->utility_w_spread = 0.0;
  sim_results->num_infer_leaves = 0;
  sim_results->census_rollout = false;
  sim_results->is_exact = false;
  rack_set_dist_size_and_reset(&sim_results->rack, 0);
  rack_set_dist_size_and_reset(&sim_results->known_opp_rack, 0);
  return sim_results;
}

// A full, independent deep copy: every SimmedPlay (and its stats/heat
// maps), the BAI result, and the racks are duplicated rather than
// shared, so the result can be read, re-sorted, and displayed exactly
// like a SimResults that just finished simulating, without aliasing any
// memory owned by src. Only the mutexes and each SimmedPlay's PRNG are
// freshly created rather than copied. Each SimmedPlay's PRNG state is
// copied so the TUI can resume the analysis from the duplicate. The source
// is locked while it is read, since it may still be live.
SimResults *sim_results_duplicate(SimResults *sim_results) {
  if (!sim_results) {
    return NULL;
  }
  SimResults *new_sim_results = malloc_or_die(sizeof(SimResults));
  new_sim_results->num_simmed_plays = sim_results->num_simmed_plays;
  new_sim_results->num_alloc_simmed_plays = sim_results->num_alloc_simmed_plays;
  new_sim_results->num_plies = sim_results->num_plies;
  atomic_init(&new_sim_results->node_count,
              atomic_load(&sim_results->node_count));
  atomic_init(&new_sim_results->iteration_count,
              atomic_load(&sim_results->iteration_count));
  cpthread_mutex_init(&new_sim_results->simmed_plays_mutex);
  cpthread_mutex_init(&new_sim_results->display_mutex);
  cpthread_mutex_lock(&sim_results->simmed_plays_mutex);
  cpthread_mutex_lock(&sim_results->display_mutex);
  new_sim_results->simmed_plays = NULL;
  if (sim_results->simmed_plays) {
    new_sim_results->simmed_plays = malloc_or_die(
        sizeof(SimmedPlay *) * sim_results->num_alloc_simmed_plays);
    for (int i = 0; i < sim_results->num_alloc_simmed_plays; i++) {
      new_sim_results->simmed_plays[i] =
          simmed_play_duplicate(sim_results->simmed_plays[i]);
    }
  }
  new_sim_results->display_simmed_plays = NULL;
  if (sim_results->display_simmed_plays) {
    new_sim_results->display_simmed_plays = malloc_or_die(
        sizeof(SimmedPlay *) * sim_results->num_alloc_simmed_plays);
    for (int i = 0; i < sim_results->num_alloc_simmed_plays; i++) {
      new_sim_results->display_simmed_plays[i] =
          simmed_play_duplicate(sim_results->display_simmed_plays[i]);
    }
  }
  new_sim_results->rack = sim_results->rack;
  new_sim_results->known_opp_rack = sim_results->known_opp_rack;
  new_sim_results->bai_result = bai_result_duplicate(sim_results->bai_result);
  new_sim_results->valid_for_current_game_state =
      sim_results->valid_for_current_game_state;
  new_sim_results->cutoff = sim_results->cutoff;
  new_sim_results->utility_w_spread = sim_results->utility_w_spread;
  new_sim_results->num_infer_leaves = sim_results->num_infer_leaves;
  new_sim_results->census_rollout = sim_results->census_rollout;
  new_sim_results->is_exact = sim_results->is_exact;
  cpthread_mutex_unlock(&sim_results->display_mutex);
  cpthread_mutex_unlock(&sim_results->simmed_plays_mutex);
  return new_sim_results;
}

const Move *simmed_play_get_move(const SimmedPlay *simmed_play) {
  return &simmed_play->move;
}

void simmed_play_set_adjustment(SimmedPlay *simmed_play,
                                const Equity score_bonus,
                                const bool challenged_off) {
  simmed_play->score_bonus = score_bonus;
  simmed_play->challenged_off = challenged_off;
}

Equity simmed_play_get_score_bonus(const SimmedPlay *simmed_play) {
  return simmed_play->score_bonus;
}

bool simmed_play_get_challenged_off(const SimmedPlay *simmed_play) {
  return simmed_play->challenged_off;
}

const Stat *simmed_play_get_score_stat(const SimmedPlay *simmed_play,
                                       int ply_index) {
  return simmed_play->ply_infos[ply_index].score_stat;
}

const Stat *simmed_play_get_bingo_stat(const SimmedPlay *simmed_play,
                                       int ply_index) {
  return simmed_play->ply_infos[ply_index].bingo_stat;
}

HeatMap *simmed_play_get_heat_map(SimmedPlay *simmed_play, int ply_index) {
  return simmed_play->ply_infos[ply_index].heat_map;
}

bool simmed_play_copy_heat_map(SimmedPlay *simmed_play, int ply_index,
                               HeatMap *heat_map, uint64_t *moves) {
  cpthread_mutex_lock(&simmed_play->mutex);
  const PlyInfo *ply_info = &simmed_play->ply_infos[ply_index];
  const HeatMap *source = ply_info->heat_map;
  if (source) {
    *heat_map = *source;
    *moves = ply_info->ply_info_counts[PLY_INFO_COUNT_PASS] +
             ply_info->ply_info_counts[PLY_INFO_COUNT_EXCHANGE] +
             ply_info->ply_info_counts[PLY_INFO_COUNT_TILE_PLACEMENT];
  }
  cpthread_mutex_unlock(&simmed_play->mutex);
  return source != NULL;
}

uint64_t simmed_play_get_ply_info_count(const SimmedPlay *simmed_play,
                                        int ply_index,
                                        ply_info_count_t count_type) {
  return simmed_play->ply_infos[ply_index].ply_info_counts[count_type];
}

const Stat *simmed_play_get_equity_stat(const SimmedPlay *simmed_play) {
  return simmed_play->equity_stat;
}

const Stat *simmed_play_get_win_pct_stat(const SimmedPlay *simmed_play) {
  return simmed_play->win_pct_stat;
}

uint64_t simmed_play_get_num_rollouts(const SimmedPlay *simmed_play) {
  return simmed_play->num_rollouts;
}

const Stat *simmed_play_get_utility_stat(const SimmedPlay *simmed_play) {
  return simmed_play->utility_stat;
}

double simmed_play_get_exact_equity_mean(const SimmedPlay *simmed_play) {
  return exact_mean_get_equity(&simmed_play->exact_equity);
}

double simmed_play_get_exact_win_pct_mean(const SimmedPlay *simmed_play) {
  return exact_mean_get_unit(&simmed_play->exact_win_pct);
}

double simmed_play_get_exact_utility_mean(const SimmedPlay *simmed_play) {
  return exact_mean_get_unit(&simmed_play->exact_utility);
}

bool simmed_play_get_utility_w_spread_is_set(const SimmedPlay *simmed_play) {
  return simmed_play->utility_w_spread > 0.0;
}

int simmed_play_get_play_index_by_sort_type(const SimmedPlay *simmed_play) {
  return simmed_play->play_index_by_sort_type;
}

// Returns the current seed and updates the seed using prng_next
uint64_t simmed_play_get_seed(SimmedPlay *simmed_play) {
  uint64_t seed;
  cpthread_mutex_lock(&simmed_play->mutex);
  seed = prng_next(simmed_play->prng);
  cpthread_mutex_unlock(&simmed_play->mutex);
  return seed;
}

uint64_t simmed_play_peek_seed(SimmedPlay *simmed_play, const uint64_t ahead) {
  cpthread_mutex_lock(&simmed_play->mutex);
  const uint64_t seed = prng_peek(simmed_play->prng, ahead);
  cpthread_mutex_unlock(&simmed_play->mutex);
  return seed;
}

int sim_results_get_number_of_plays(const SimResults *sim_results) {
  return sim_results->num_simmed_plays;
}

int sim_results_get_num_plies(const SimResults *sim_results) {
  return sim_results->num_plies;
}

uint64_t sim_results_get_node_count(const SimResults *sim_results) {
  return atomic_load(&sim_results->node_count);
}

void sim_results_increment_node_count(SimResults *sim_results) {
  atomic_fetch_add(&sim_results->node_count, 1);
}

uint64_t sim_results_get_iteration_count(const SimResults *sim_results) {
  return atomic_load(&sim_results->iteration_count);
}

void sim_results_increment_iteration_count(SimResults *sim_results) {
  atomic_fetch_add(&sim_results->iteration_count, 1);
}

void sim_results_add_iteration_count(SimResults *sim_results,
                                     const uint64_t count) {
  atomic_fetch_add(&sim_results->iteration_count, count);
}

SimmedPlay *sim_results_get_simmed_play(const SimResults *sim_results,
                                        const int index) {
  return sim_results->simmed_plays[index];
}

const Rack *sim_results_get_rack(const SimResults *sim_results) {
  return &(sim_results->rack);
}

const Rack *sim_results_get_known_opp_rack(const SimResults *sim_results) {
  return &(sim_results->known_opp_rack);
}

BAIResult *sim_results_get_bai_result(const SimResults *sim_results) {
  return sim_results->bai_result;
}

double sim_results_get_cutoff(const SimResults *sim_results) {
  return sim_results->cutoff;
}

void sim_results_set_cutoff(SimResults *sim_results, double cutoff) {
  sim_results->cutoff = cutoff;
  for (int i = 0; i < sim_results->num_simmed_plays; i++) {
    sim_results->simmed_plays[i]->cutoff = cutoff;
  }
}

void sim_results_set_utility_w_spread(SimResults *sim_results,
                                      double utility_w_spread) {
  sim_results->utility_w_spread = utility_w_spread;
  for (int i = 0; i < sim_results->num_simmed_plays; i++) {
    sim_results->simmed_plays[i]->utility_w_spread = utility_w_spread;
  }
}

double sim_results_get_utility_w_spread(const SimResults *sim_results) {
  return sim_results->utility_w_spread;
}

uint64_t sim_results_get_num_infer_leaves(const SimResults *sim_results) {
  return sim_results->num_infer_leaves;
}

void sim_results_set_num_infer_leaves(SimResults *sim_results,
                                      uint64_t num_infer_leaves) {
  sim_results->num_infer_leaves = num_infer_leaves;
}

bool sim_results_get_is_exact(const SimResults *sim_results) {
  return sim_results->is_exact;
}

void sim_results_set_is_exact(SimResults *sim_results, bool is_exact) {
  sim_results->is_exact = is_exact;
}

bool sim_results_get_census_rollout(const SimResults *sim_results) {
  return sim_results->census_rollout;
}

void sim_results_set_census_rollout(SimResults *sim_results,
                                    bool census_rollout) {
  sim_results->census_rollout = census_rollout;
}

void simmed_play_sample_record_clear(SimmedPlaySampleRecord *record) {
  record->equity_sample = 0;
  record->leftover = 0;
  record->win_pct = 0.0;
  record->utility = 0.0;
  record->has_utility = false;
  record->num_rollouts = 1;
  record->num_plies = 0;
}

// Assumes the caller holds simmed_play->mutex.
static void simmed_play_apply_ply_while_locked(SimmedPlay *simmed_play,
                                               const int ply_index,
                                               const SimmedPlayPlyRecord *ply) {
  stat_push(simmed_play->ply_infos[ply_index].score_stat,
            equity_to_double(ply->score), 1);
  stat_push(simmed_play->ply_infos[ply_index].bingo_stat,
            (double)(ply->is_bingo), 1);
  simmed_play->ply_infos[ply_index].ply_info_counts[ply->count_type]++;
  simmed_play->ply_infos[ply_index].ply_info_counts[PLY_INFO_COUNT_BINGO] +=
      (uint64_t)ply->is_bingo;
}

// Assumes the caller holds simmed_play->mutex.
static void simmed_play_apply_equity_while_locked(SimmedPlay *simmed_play,
                                                  const Equity equity_sample,
                                                  const Equity leftover) {
  stat_push(simmed_play->equity_stat, equity_to_double(equity_sample), 1);
  stat_push(simmed_play->leftover_stat, equity_to_double(leftover), 1);
  exact_mean_push_scaled(&simmed_play->exact_equity, (int64_t)equity_sample);
}

// Assumes the caller holds simmed_play->mutex.
static void simmed_play_apply_win_pct_while_locked(SimmedPlay *simmed_play,
                                                   const double wpct,
                                                   const int num_rollouts) {
  stat_push(simmed_play->win_pct_stat, wpct, 1);
  simmed_play->num_rollouts += (uint64_t)num_rollouts;
  exact_mean_push_scaled(&simmed_play->exact_win_pct,
                         exact_mean_scale_unit_value(wpct));
}

// Assumes the caller holds simmed_play->mutex.
static void simmed_play_apply_utility_while_locked(SimmedPlay *simmed_play,
                                                   const double utility) {
  stat_push(simmed_play->utility_stat, utility, 1);
  exact_mean_push_scaled(&simmed_play->exact_utility,
                         exact_mean_scale_unit_value(utility));
}

void simmed_play_add_stats_for_ply(SimmedPlay *simmed_play, int ply_index,
                                   const Move *move,
                                   SimmedPlaySampleRecord *record) {
  SimmedPlayPlyRecord ply;
  ply.score = move_get_score(move);
  ply.is_bingo = false;
  switch (move_get_type(move)) {
  case GAME_EVENT_PASS:
    ply.count_type = PLY_INFO_COUNT_PASS;
    break;
  case GAME_EVENT_EXCHANGE:
    ply.count_type = PLY_INFO_COUNT_EXCHANGE;
    break;
  case GAME_EVENT_TILE_PLACEMENT_MOVE:
    ply.count_type = PLY_INFO_COUNT_TILE_PLACEMENT;
    ply.is_bingo = move_get_tiles_played(move) == RACK_SIZE;
    break;
  default:
    log_fatal(
        "encountered unexpected move type %d when adding stats for ply %d",
        move_get_type(move), ply_index);
    return;
  }
  HeatMap *heat_map = simmed_play_get_heat_map(simmed_play, ply_index);
  if (record) {
    if (heat_map) {
      ply.placement = heat_map_placement_from_move(move);
    }
    record->plies[ply_index] = ply;
    record->num_plies = ply_index + 1;
    return;
  }
  cpthread_mutex_lock(&simmed_play->mutex);
  simmed_play_apply_ply_while_locked(simmed_play, ply_index, &ply);
  if (heat_map) {
    heat_map_add_move(heat_map, move);
  }
  cpthread_mutex_unlock(&simmed_play->mutex);
}

void simmed_play_add_equity_stat(SimmedPlay *simmed_play, Equity initial_spread,
                                 Equity spread, Equity leftover,
                                 SimmedPlaySampleRecord *record) {
  const Equity equity_sample = spread - initial_spread + leftover;
  if (record) {
    record->equity_sample = equity_sample;
    record->leftover = leftover;
    return;
  }
  cpthread_mutex_lock(&simmed_play->mutex);
  simmed_play_apply_equity_while_locked(simmed_play, equity_sample, leftover);
  cpthread_mutex_unlock(&simmed_play->mutex);
}

int round_to_nearest_int(double a) {
  return (int)(a + 0.5 - (a < 0)); // truncated to 55
}

void simmed_play_add_utility_stat(SimmedPlay *simmed_play, double utility,
                                  SimmedPlaySampleRecord *record) {
  if (record) {
    record->utility = utility;
    record->has_utility = true;
    return;
  }
  cpthread_mutex_lock(&simmed_play->mutex);
  simmed_play_apply_utility_while_locked(simmed_play, utility);
  cpthread_mutex_unlock(&simmed_play->mutex);
}

double simmed_play_add_win_pct_stat(const WinPct *wp, SimmedPlay *simmed_play,
                                    Equity spread, Equity leftover,
                                    game_end_reason_t game_end_reason,
                                    int bag_tiles, int on_turn_rack_tiles,
                                    int off_turn_rack_tiles, bool plies_are_odd,
                                    SimmedPlaySampleRecord *record) {
  double wpct = 0.0;
  if (game_end_reason != GAME_END_REASON_NONE) {
    // the game ended; use the actual result.
    if (spread == 0) {
      wpct = 0.5;
    } else if (spread > 0) {
      wpct = 1.0;
    }
  } else {
    int spread_plus_leftover =
        round_to_nearest_int(equity_to_double(spread + leftover));
    // for an even-ply sim, it is our opponent's turn at the end of the sim.
    // the table is calculated from our perspective, so flip the spread.
    // i.e. if we are winning by 20 pts at the end of the sim, and our opponent
    // is on turn, we want to look up -20 as the spread, and then flip the win %
    // as well.
    if (!plies_are_odd) {
      spread_plus_leftover = -spread_plus_leftover;
    }
    wpct = (double)win_pct_get(
        wp, spread_plus_leftover, (unsigned int)bag_tiles,
        (unsigned int)on_turn_rack_tiles, (unsigned int)off_turn_rack_tiles);
    if (!plies_are_odd) {
      // see above comment regarding flipping win%
      wpct = 1.0 - wpct;
    }
  }
  if (record) {
    record->win_pct = wpct;
    return wpct;
  }
  cpthread_mutex_lock(&simmed_play->mutex);
  simmed_play_apply_win_pct_while_locked(simmed_play, wpct, 1);
  cpthread_mutex_unlock(&simmed_play->mutex);
  return wpct;
}

void simmed_play_apply_sample_record(SimmedPlay *simmed_play,
                                     const SimmedPlaySampleRecord *record) {
  cpthread_mutex_lock(&simmed_play->mutex);
  for (int ply_index = 0; ply_index < record->num_plies; ply_index++) {
    const SimmedPlayPlyRecord *ply = &record->plies[ply_index];
    simmed_play_apply_ply_while_locked(simmed_play, ply_index, ply);
    HeatMap *heat_map = simmed_play_get_heat_map(simmed_play, ply_index);
    if (heat_map) {
      heat_map_add_placement(heat_map, &ply->placement, ply->is_bingo);
    }
  }
  simmed_play_apply_equity_while_locked(simmed_play, record->equity_sample,
                                        record->leftover);
  simmed_play_apply_win_pct_while_locked(simmed_play, record->win_pct,
                                         record->num_rollouts);
  if (record->has_utility) {
    simmed_play_apply_utility_while_locked(simmed_play, record->utility);
  }
  cpthread_mutex_unlock(&simmed_play->mutex);
}

void sim_results_set_valid_for_current_game_state(SimResults *sim_results,
                                                  bool valid) {
  sim_results->valid_for_current_game_state = valid;
}

bool sim_results_get_valid_for_current_game_state(
    const SimResults *sim_results) {
  return sim_results->valid_for_current_game_state;
}

void sim_results_update_display_simmed_play(const SimResults *sim_results,
                                            const int simmed_play_index) {
  SimmedPlay *simmed_play =
      sim_results_get_simmed_play(sim_results, simmed_play_index);
  SimmedPlay *display_simmed_play =
      sim_results_get_display_simmed_play(sim_results, simmed_play_index);
  const int num_plies = sim_results_get_num_plies(sim_results);
  cpthread_mutex_lock(&simmed_play->mutex);
  simmed_play_copy(display_simmed_play, simmed_play, num_plies);
  cpthread_mutex_unlock(&simmed_play->mutex);
}

// When simming stuck tile endgames, a pass will sim equivalently to the
// best greedy sequence because the sim assumes that after passing the
// greedy sequence will begin, so a pass now versus later makes no
// difference. However, the other player will also do this and pass as well.
// The simmed endgame does not take into account the six pass rule, and so
// the game will end in a six pass. To avoid this, if a pass is tied with
// the best play, prefer to not pass.
static int compare_simmed_plays_pass_tiebreak(const SimmedPlay *play_a,
                                              const SimmedPlay *play_b) {
  const bool play_a_is_pass =
      move_get_type(simmed_play_get_move(play_a)) == GAME_EVENT_PASS;
  const bool play_b_is_pass =
      move_get_type(simmed_play_get_move(play_b)) == GAME_EVENT_PASS;
  if (!play_a_is_pass && play_b_is_pass) {
    return -1;
  }
  if (play_a_is_pass && !play_b_is_pass) {
    return 1;
  }
  return 0;
}

// Where a play's win% puts it when plays are ranked, higher being better:
// within cutoff of 100%, between, or within cutoff of 0%. A play at either end
// with too few samples to trust that ranks below the others there, so that one
// that has won its only sample does not pass a proven one on its equity.
static int simmed_play_win_pct_tier(const SimmedPlay *play,
                                    const double win_pct_mean) {
  const int is_proven =
      play->exact_win_pct.num_samples >= BAI_MIN_PROVEN_SAMPLES ? 1 : 0;
  if (is_win_pct_at_upper_extreme(win_pct_mean, play->cutoff)) {
    return 3 + is_proven;
  }
  if (is_win_pct_at_lower_extreme(win_pct_mean, play->cutoff)) {
    return is_proven;
  }
  return 2;
}

int compare_simmed_plays(const void *a, const void *b) {
  const SimmedPlay *play_a = *(SimmedPlay *const *)a;
  const SimmedPlay *play_b = *(SimmedPlay *const *)b;

  // A dominated play can have the better mean by luck, but is never better.
  const bool is_a_dominated = simmed_play_get_is_dominated(play_a);
  if (is_a_dominated != simmed_play_get_is_dominated(play_b)) {
    return is_a_dominated ? 1 : -1;
  }

  // With a nonzero spread weight, BAI selects the arm with the highest mean
  // blended utility (BU); rank the display the same way so the sort order
  // matches sim_results_get_best_move's choice.
  if (play_a->utility_w_spread > 0.0) {
    const double utility_mean_a = exact_mean_get_unit(&play_a->exact_utility);
    const double utility_mean_b = exact_mean_get_unit(&play_b->exact_utility);
    if (utility_mean_a > utility_mean_b) {
      return -1;
    }
    if (utility_mean_a < utility_mean_b) {
      return 1;
    }
    return compare_simmed_plays_pass_tiebreak(play_a, play_b);
  }

  const double win_pct_mean_a = exact_mean_get_unit(&play_a->exact_win_pct);
  const double win_pct_mean_b = exact_mean_get_unit(&play_b->exact_win_pct);
  const int tier_a = simmed_play_win_pct_tier(play_a, win_pct_mean_a);
  const int tier_b = simmed_play_win_pct_tier(play_b, win_pct_mean_b);
  if (tier_a != tier_b) {
    return tier_b - tier_a;
  }
  if (tier_a != 2 || win_pct_mean_a == win_pct_mean_b) {
    const double equity_mean_a = exact_mean_get_equity(&play_a->exact_equity);
    const double equity_mean_b = exact_mean_get_equity(&play_b->exact_equity);
    // Compare by equity_stat->mean
    if (equity_mean_a > equity_mean_b) {
      return -1;
    }
    if (equity_mean_a < equity_mean_b) {
      return 1;
    }
    return compare_simmed_plays_pass_tiebreak(play_a, play_b);
  }

  return win_pct_mean_a > win_pct_mean_b ? -1 : 1;
}

// The standard error of the play's mean win%. Near 0% and 100% the samples
// alone understate it, down to 0 for a play that has won them all, so there
// it is worked out as if one more sample had gone the other way. One sample
// shows no variance, so it has the most a win% can have.
double simmed_play_get_win_pct_sem(const SimmedPlay *simmed_play) {
  const double sem = stat_get_sem(simmed_play->win_pct_stat);
  const double mean = stat_get_mean(simmed_play->win_pct_stat);
  const double num_samples =
      (double)stat_get_num_samples(simmed_play->win_pct_stat);
  if (num_samples == 1.0) {
    return SIM_RESULTS_MAX_WIN_PCT_STDEV;
  }
  if (num_samples < 1.0 || (mean > SIM_RESULTS_LOW_WIN_PCT &&
                            mean < 1.0 - SIM_RESULTS_LOW_WIN_PCT)) {
    return sem;
  }
  const double distance =
      (mean > 0.5 ? mean : 1.0 - mean) / (num_samples + 1.0);
  return sqrt(sem * sem + distance * distance);
}

bool simmed_play_get_is_dominated(const SimmedPlay *simmed_play) {
  return simmed_play->dominating_play_index != SIM_RESULTS_NOT_DOMINATED;
}

const SimmedPlay *
sim_results_get_dominating_play(const SimResults *sim_results,
                                const SimmedPlay *simmed_play) {
  const SimmedPlay *dominating_play = NULL;
  int play_index = simmed_play->dominating_play_index;
  while (play_index != SIM_RESULTS_NOT_DOMINATED) {
    dominating_play = sim_results_get_simmed_play(sim_results, play_index);
    play_index = dominating_play->dominating_play_index;
  }
  return dominating_play;
}

void sim_results_set_play_is_dominated(const SimResults *sim_results,
                                       const int play_index,
                                       const int dominating_play_index) {
  SimmedPlay *simmed_play =
      sim_results_get_simmed_play(sim_results, play_index);
  cpthread_mutex_lock(&simmed_play->mutex);
  simmed_play->dominating_play_index = dominating_play_index;
  cpthread_mutex_unlock(&simmed_play->mutex);
}

bool simmed_play_get_is_close_to_best(const SimmedPlay *simmed_play) {
  return simmed_play->is_close_to_best;
}

void sim_results_set_play_is_close_to_best(const SimResults *sim_results,
                                           const int play_index,
                                           const bool is_close_to_best) {
  SimmedPlay *simmed_play =
      sim_results_get_simmed_play(sim_results, play_index);
  cpthread_mutex_lock(&simmed_play->mutex);
  simmed_play->is_close_to_best = is_close_to_best;
  cpthread_mutex_unlock(&simmed_play->mutex);
}

// Returns true if the sim results are ready and the display infos have been
// updated and locked
// Returns false otherwise
bool sim_results_lock_and_sort_display_simmed_plays(SimResults *sim_results) {
  cpthread_mutex_lock(&sim_results->display_mutex);
  if (!sim_results->display_simmed_plays) {
    cpthread_mutex_unlock(&sim_results->display_mutex);
    return false;
  }

  int number_of_simmed_plays = sim_results_get_number_of_plays(sim_results);
  for (int i = 0; i < number_of_simmed_plays; i++) {
    sim_results_update_display_simmed_play(sim_results, i);
    sim_results->display_simmed_plays[i]->cutoff = sim_results->cutoff;
    sim_results->display_simmed_plays[i]->utility_w_spread =
        sim_results->utility_w_spread;
  }

  stable_sort(sim_results->display_simmed_plays, number_of_simmed_plays,
              sizeof(SimmedPlay *), compare_simmed_plays);
  return true;
}

void sim_results_unlock_display_infos(SimResults *sim_results) {
  cpthread_mutex_unlock(&sim_results->display_mutex);
}

SimmedPlay *sim_results_get_display_simmed_play(const SimResults *sim_results,
                                                int play_index) {
  return sim_results->display_simmed_plays[play_index];
}

bool sim_results_simmed_plays_are_similar_internal(
    const SimResults *sim_results, SimmedPlay *sp1, SimmedPlay *sp2) {
  if (sp1->similarity_key == 0) {
    sp1->similarity_key = move_get_similarity_key(
        simmed_play_get_move(sp1), sim_results_get_rack(sim_results));
  }
  if (sp2->similarity_key == 0) {
    sp2->similarity_key = move_get_similarity_key(
        simmed_play_get_move(sp2), sim_results_get_rack(sim_results));
  }
  return sp1->similarity_key == sp2->similarity_key;
}

bool sim_results_plays_are_similar(const SimResults *sim_results,
                                   const int sp1_index, const int sp2_index) {
  SimmedPlay *sp1 = sim_results_get_simmed_play(sim_results, sp1_index);
  SimmedPlay *sp2 = sim_results_get_simmed_play(sim_results, sp2_index);
  return sim_results_simmed_plays_are_similar_internal(sim_results, sp1, sp2);
}

// Index of the best play under compare_simmed_plays, which is also the order
// the display is sorted in. With a nonzero spread weight that comparator ranks
// by mean blended utility -- the same quantity BAI maximizes when it picks its
// best arm -- so there is no need to consult the BAI result separately. With a
// ZERO spread weight the sample utility is the raw 0/0.5/1 win outcome, which
// loses its gradient whenever win% saturates (decided games: every arm's mean
// is ~0 or ~1) or ties exactly; the comparator's win%-within-cutoff tiebreak on
// mean equity recovers spread at no win% cost, among the plays with enough
// samples to trust a win% that extreme.
// Not thread safe, assumes the sim is finished.
int sim_results_get_best_move_index(const SimResults *sim_results) {
  const int num_simmed_plays = sim_results_get_number_of_plays(sim_results);
  if (num_simmed_plays == 0) {
    return -1;
  }
  const SimmedPlay *current_best_simmed_play =
      sim_results_get_simmed_play(sim_results, 0);
  int best_play_idx = 0;
  for (int play_idx = 1; play_idx < num_simmed_plays; play_idx++) {
    const SimmedPlay *sp = sim_results_get_simmed_play(sim_results, play_idx);
    if (compare_simmed_plays(&sp, &current_best_simmed_play) < 0) {
      current_best_simmed_play = sp;
      best_play_idx = play_idx;
    }
  }
  return best_play_idx;
}

// Whether every play has a sample. A sim gives each of its plays a sample
// before it ranks any of them, so one that leaves a play without a sample was
// stopped first -- by its time limit, a movegen budget or the user -- and has
// no best play to report: sim_results_get_best_move_index ranks a play the
// sim did not reach as if its mean were zero. Nor are the plays it did reach
// the first ones when it ran on several threads. Each thread takes a run of
// plays of its own and hands its samples in a run at a time, and once a
// thread has seen the stop and handed in its run, the runs the other threads
// are still on are dropped.
// Not thread safe, assumes the sim is finished.
bool sim_results_all_plays_sampled(const SimResults *sim_results) {
  const int num_simmed_plays = sim_results_get_number_of_plays(sim_results);
  for (int play_idx = 0; play_idx < num_simmed_plays; play_idx++) {
    if (simmed_play_get_num_rollouts(
            sim_results_get_simmed_play(sim_results, play_idx)) == 0) {
      return false;
    }
  }
  return true;
}

// Not thread safe, assumes the sim is finished.
const Move *sim_results_get_best_move(const SimResults *sim_results) {
  const int best_play_idx = sim_results_get_best_move_index(sim_results);
  if (best_play_idx < 0) {
    return NULL;
  }
  return simmed_play_get_move(
      sim_results_get_simmed_play(sim_results, best_play_idx));
}

// Mean utility (win%+spread blend in [0, 1]) of the sim's best play, using the
// same best-play selection as sim_results_get_best_move. Not thread safe,
// assumes the sim is finished. Returns 0 if there are no plays.
double sim_results_get_best_move_utility(const SimResults *sim_results) {
  const int best_play_idx = sim_results_get_best_move_index(sim_results);
  if (best_play_idx < 0) {
    return 0.0;
  }
  const SimmedPlay *best_play =
      sim_results_get_simmed_play(sim_results, best_play_idx);
  // utility_stat is only recorded on the utility path (the hot pure-win% path
  // skips it). With a zero spread weight the utility IS the win% -- read it
  // from win_pct_stat rather than the empty utility_stat, which would report 0.
  if (sim_results->utility_w_spread == 0.0) {
    return exact_mean_get_unit(&best_play->exact_win_pct);
  }
  return exact_mean_get_unit(&best_play->exact_utility);
}