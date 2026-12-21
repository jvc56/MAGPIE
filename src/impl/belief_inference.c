#include "belief_inference.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../ent/belief_net.h"
#include "../ent/game.h"
#include "../ent/observer_net.h"
#include "../util/io_util.h"
#include "belief_features.h"
#include "belief_observer_features.h"
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  BELIEF_INFERENCE_MAX_THREADS = 64,
  BELIEF_INFERENCE_INITIAL_SCORES = 16384,
  // The bytes worlds are grouped by: which world it is, then the tiles kept.
  BELIEF_WORLD_KEY_BYTES = 1 + BELIEF_TILES,
};

// The log probability of an outcome that cannot happen, as belief_net.c has
// it.
static const double BELIEF_GUESS_IMPOSSIBLE = -1e300;

struct BeliefInference {
  const BeliefNet *belief_net;
  const ObserverNet *observer_net;
  int num_threads;
  BeliefFeatures *features;
  BeliefObserverFeatures *observer_features;
  // The observer network's scores of the moves, and as many zeros: the
  // position index of every move when one position is scored by itself.
  int score_capacity;
  float *q_wp;
  float *q_sp;
  int32_t *zero_positions;
};

BeliefInference *belief_inference_create(const BeliefNet *belief_net,
                                         const ObserverNet *observer_net,
                                         int num_threads) {
  BeliefInference *inference = calloc_or_die(1, sizeof(BeliefInference));
  inference->belief_net = belief_net;
  inference->observer_net = observer_net;
  inference->features = belief_features_create();
  inference->observer_features = belief_observer_features_create();
  belief_inference_set_num_threads(inference, num_threads);
  return inference;
}

void belief_inference_destroy(BeliefInference *inference) {
  if (!inference) {
    return;
  }
  belief_features_destroy(inference->features);
  belief_observer_features_destroy(inference->observer_features);
  free(inference->q_wp);
  free(inference->q_sp);
  free(inference->zero_positions);
  free(inference);
}

void belief_inference_set_num_threads(BeliefInference *inference,
                                      int num_threads) {
  if (num_threads < 1) {
    num_threads = 1;
  }
  if (num_threads > BELIEF_INFERENCE_MAX_THREADS) {
    num_threads = BELIEF_INFERENCE_MAX_THREADS;
  }
  inference->num_threads = num_threads;
}

const BeliefObserverFeatures *
belief_inference_get_observer_features(const BeliefInference *inference) {
  return inference->observer_features;
}

void belief_inference_get_observer_scores(const BeliefInference *inference,
                                          const float **q_wp,
                                          const float **q_sp) {
  *q_wp = inference->q_wp;
  *q_sp = inference->q_sp;
}

static void belief_inference_reserve_scores(BeliefInference *inference,
                                            int num_moves) {
  if (num_moves <= inference->score_capacity) {
    return;
  }
  int capacity = inference->score_capacity > 0
                     ? inference->score_capacity
                     : BELIEF_INFERENCE_INITIAL_SCORES;
  while (capacity < num_moves) {
    capacity *= 2;
  }
  free(inference->zero_positions);
  inference->q_wp =
      realloc_or_die(inference->q_wp, sizeof(float) * (size_t)capacity);
  inference->q_sp =
      realloc_or_die(inference->q_sp, sizeof(float) * (size_t)capacity);
  inference->zero_positions = calloc_or_die((size_t)capacity, sizeof(int32_t));
  inference->score_capacity = capacity;
}

// The positions are independent, so each is scored by itself, by whichever
// thread is free next: those with the most moves first, since they take the
// longest.
typedef struct BeliefObserverJob {
  const BeliefInference *inference;
  int num_positions;
  int order[BELIEF_TILES];
  atomic_int next;
  atomic_int failed;
} BeliefObserverJob;

static void *belief_observer_worker(void *arg) {
  BeliefObserverJob *job = arg;
  const BeliefInference *inference = job->inference;
  const BeliefObserverFeatures *features = inference->observer_features;
  const ObserverPositions *all_positions =
      belief_observer_features_get_positions(features);
  const ObserverMoves *all_moves = belief_observer_features_get_moves(features);
  const size_t dir_count = (size_t)OBSERVER_SQUARES * 2;
  while (true) {
    const int order_idx = atomic_fetch_add(&job->next, 1);
    if (order_idx >= job->num_positions) {
      break;
    }
    const size_t position_idx = (size_t)job->order[order_idx];
    const size_t first = (size_t)belief_observer_features_get_first_move(
        features, (int)position_idx);
    const int count = belief_observer_features_get_first_move(
                          features, (int)position_idx + 1) -
                      (int)first;
    const ObserverPositions positions = {
        .count = 1,
        .board_tiles =
            all_positions->board_tiles + position_idx * OBSERVER_SQUARES,
        .board_is_blank =
            all_positions->board_is_blank + position_idx * OBSERVER_SQUARES,
        .cross_sets = all_positions->cross_sets + position_idx * dir_count,
        .cross_scores = all_positions->cross_scores + position_idx * dir_count,
        .anchors = all_positions->anchors + position_idx * dir_count,
        .my_rack = all_positions->my_rack + position_idx * OBSERVER_TILES,
        .unseen_counts =
            all_positions->unseen_counts + position_idx * OBSERVER_TILES,
        .scalars = all_positions->scalars + position_idx * OBSERVER_SCALARS,
    };
    const ObserverMoves moves = {
        .count = count,
        .position = inference->zero_positions,
        .move_type = all_moves->move_type + first,
        .row = all_moves->row + first,
        .col = all_moves->col + first,
        .dir = all_moves->dir + first,
        .tiles_length = all_moves->tiles_length + first,
        .tiles_played = all_moves->tiles_played + first,
        .tiles = all_moves->tiles + first * OBSERVER_MOVE_TILES,
        .tile_is_blank = all_moves->tile_is_blank + first * OBSERVER_MOVE_TILES,
        .score = all_moves->score + first,
        .leave_counts = all_moves->leave_counts + first * OBSERVER_TILES,
        .is_bingo = all_moves->is_bingo + first,
    };
    if (!observer_net_score(inference->observer_net, &positions, &moves,
                            inference->q_wp + first, inference->q_sp + first)) {
      atomic_store(&job->failed, 1);
    }
  }
  return NULL;
}

// Scores every move of the built positions into q_wp and q_sp.
static bool belief_inference_score_observer(BeliefInference *inference) {
  const BeliefObserverFeatures *features = inference->observer_features;
  const ObserverPositions *positions =
      belief_observer_features_get_positions(features);
  const ObserverMoves *moves = belief_observer_features_get_moves(features);
  belief_inference_reserve_scores(inference, moves->count);
  int num_threads = inference->num_threads;
  if (num_threads > positions->count) {
    num_threads = positions->count;
  }
  if (num_threads <= 1) {
    return observer_net_score(inference->observer_net, positions, moves,
                              inference->q_wp, inference->q_sp) != 0;
  }
  BeliefObserverJob job;
  job.inference = inference;
  job.num_positions = positions->count;
  atomic_init(&job.next, 0);
  atomic_init(&job.failed, 0);
  for (int position_idx = 0; position_idx < positions->count; position_idx++) {
    // An insertion sort by the number of moves, the most first.
    const int count =
        belief_observer_features_get_first_move(features, position_idx + 1) -
        belief_observer_features_get_first_move(features, position_idx);
    int order_idx = position_idx;
    while (order_idx > 0) {
      const int other = job.order[order_idx - 1];
      const int other_count =
          belief_observer_features_get_first_move(features, other + 1) -
          belief_observer_features_get_first_move(features, other);
      if (other_count >= count) {
        break;
      }
      job.order[order_idx] = other;
      order_idx--;
    }
    job.order[order_idx] = position_idx;
  }
  cpthread_t threads[BELIEF_INFERENCE_MAX_THREADS];
  for (int thread_idx = 1; thread_idx < num_threads; thread_idx++) {
    cpthread_create(&threads[thread_idx], belief_observer_worker, &job);
  }
  belief_observer_worker(&job);
  for (int thread_idx = 1; thread_idx < num_threads; thread_idx++) {
    cpthread_join(threads[thread_idx]);
  }
  return atomic_load(&job.failed) == 0;
}

bool belief_inference_fill_observer_counterfactuals(BeliefInference *inference,
                                                    const BeliefRecord *record,
                                                    const Game *game_before,
                                                    BeliefNetInput *input) {
  const int cf_dim = belief_net_cf_dim(inference->belief_net);
  if (cf_dim < BELIEF_OBSERVER_CF || cf_dim > BELIEF_MAX_CF ||
      inference->observer_net == NULL) {
    return true;
  }
  BeliefObserverFeatures *features = inference->observer_features;
  const int num_positions =
      belief_observer_features_build(features, record, game_before, input);
  if (num_positions == 0) {
    return true;
  }
  if (!belief_inference_score_observer(inference)) {
    return false;
  }
  for (int position_idx = 0; position_idx < num_positions; position_idx++) {
    const int first =
        belief_observer_features_get_first_move(features, position_idx);
    const int count =
        belief_observer_features_get_first_move(features, position_idx + 1) -
        first;
    float *tile_cf = input->cf + (size_t)belief_observer_features_get_tile(
                                     features, position_idx) *
                                     cf_dim;
    observer_regret_features(
        inference->q_wp + first, inference->q_sp + first, count,
        belief_observer_features_get_played_move(features, position_idx),
        &tile_cf[BELIEF_CF_WIN_REGRET], &tile_cf[BELIEF_CF_SPREAD_REGRET]);
  }
  return true;
}

bool belief_inference_run(BeliefInference *inference,
                          const BeliefRecord *record, const Game *game_before,
                          const Game *game_after, double uniform_weight,
                          BeliefGuess *guess) {
  const BeliefNet *net = inference->belief_net;
  if (!belief_features_fill(inference->features, record, game_before,
                            game_after, belief_net_hist_len(net),
                            belief_net_cf_dim(net), &guess->input)) {
    return false;
  }
  if (!belief_inference_fill_observer_counterfactuals(
          inference, record, game_before, &guess->input)) {
    return false;
  }
  belief_net_forward(net, &guess->input, &guess->output);
  if (uniform_weight < 0.0) {
    uniform_weight = 0.0;
  }
  if (uniform_weight > 1.0) {
    uniform_weight = 1.0;
  }
  guess->num_kept = record->last_move.num_kept;
  guess->num_exchanged = record->last_move.num_exchanged;
  guess->uniform_weight = uniform_weight;
  if (!belief_dist_prepare(&guess->kept, &guess->output, guess->output.f_keep,
                           guess->input.unseen, guess->num_kept,
                           uniform_weight)) {
    return false;
  }
  if (guess->num_exchanged > 0) {
    return belief_dist_prepare(&guess->kept_model, &guess->output,
                               guess->output.f_keep, guess->input.unseen,
                               guess->num_kept, 0.0) &&
           belief_dist_prepare(&guess->kept_uniform, &guess->output,
                               guess->output.f_keep, guess->input.unseen,
                               guess->num_kept, 1.0);
  }
  return true;
}

bool belief_guess_prepare_exchanged(const BeliefGuess *guess,
                                    const uint8_t kept[BELIEF_TILES],
                                    bool uniform_world, BeliefDist *dist) {
  if (guess->num_exchanged <= 0) {
    return false;
  }
  uint8_t left[BELIEF_TILES];
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    if (kept[tile] > guess->input.unseen[tile]) {
      return false;
    }
    left[tile] = (uint8_t)(guess->input.unseen[tile] - kept[tile]);
  }
  return belief_dist_prepare(dist, &guess->output, guess->output.f_exch, left,
                             guess->num_exchanged,
                             uniform_world ? 1.0 : 0.0) != 0;
}

// The same generator as belief_dist_sample's, for the choice of world.
static double belief_guess_next_unit(uint64_t *state) {
  uint64_t value = *state;
  value ^= value << 13;
  value ^= value >> 7;
  value ^= value << 17;
  *state = value;
  return (double)(value >> 11) * (1.0 / 9007199254740992.0);
}

typedef struct BeliefWorldKey {
  uint8_t bytes[BELIEF_WORLD_KEY_BYTES];
  int world_idx;
} BeliefWorldKey;

static int belief_world_key_compare(const void *left, const void *right) {
  return memcmp(((const BeliefWorldKey *)left)->bytes,
                ((const BeliefWorldKey *)right)->bytes, BELIEF_WORLD_KEY_BYTES);
}

void belief_guess_sample(const BeliefGuess *guess, uint64_t *rng, int count,
                         uint8_t *kept, uint8_t *exchanged) {
  if (count <= 0) {
    return;
  }
  if (exchanged != NULL) {
    memset(exchanged, 0, (size_t)count * BELIEF_TILES);
  }
  if (guess->num_exchanged <= 0) {
    for (int world_idx = 0; world_idx < count; world_idx++) {
      belief_dist_sample(&guess->kept, rng,
                         kept + (size_t)world_idx * BELIEF_TILES);
    }
    return;
  }
  BeliefWorldKey *keys = malloc_or_die(sizeof(BeliefWorldKey) * (size_t)count);
  for (int world_idx = 0; world_idx < count; world_idx++) {
    const bool uniform_world =
        belief_guess_next_unit(rng) < guess->uniform_weight;
    uint8_t *world_kept = kept + (size_t)world_idx * BELIEF_TILES;
    belief_dist_sample(uniform_world ? &guess->kept_uniform
                                     : &guess->kept_model,
                       rng, world_kept);
    keys[world_idx].bytes[0] = uniform_world ? 1 : 0;
    memcpy(keys[world_idx].bytes + 1, world_kept, BELIEF_TILES);
    keys[world_idx].world_idx = world_idx;
  }
  if (exchanged == NULL) {
    free(keys);
    return;
  }
  // Worlds of the same kind that keep the same tiles draw from one
  // distribution.
  qsort(keys, (size_t)count, sizeof(BeliefWorldKey), belief_world_key_compare);
  BeliefDist *dist = malloc_or_die(sizeof(BeliefDist));
  bool prepared = false;
  for (int key_idx = 0; key_idx < count; key_idx++) {
    const BeliefWorldKey *key = &keys[key_idx];
    if (key_idx == 0 ||
        belief_world_key_compare(key, &keys[key_idx - 1]) != 0) {
      prepared = belief_guess_prepare_exchanged(guess, key->bytes + 1,
                                                key->bytes[0] != 0, dist);
    }
    if (prepared) {
      belief_dist_sample(dist, rng,
                         exchanged + (size_t)key->world_idx * BELIEF_TILES);
    }
  }
  free(dist);
  free(keys);
}

double belief_guess_log_prob(const BeliefGuess *guess,
                             const uint8_t kept[BELIEF_TILES],
                             const uint8_t exchanged[BELIEF_TILES]) {
  if (guess->num_exchanged <= 0) {
    return belief_dist_log_prob(&guess->kept, kept);
  }
  BeliefDist *dist = malloc_or_die(sizeof(BeliefDist));
  double world_log_prob[2] = {BELIEF_GUESS_IMPOSSIBLE, BELIEF_GUESS_IMPOSSIBLE};
  for (int uniform_world = 0; uniform_world < 2; uniform_world++) {
    const double weight =
        uniform_world ? guess->uniform_weight : 1.0 - guess->uniform_weight;
    if (weight <= 0.0 || !belief_guess_prepare_exchanged(
                             guess, kept, uniform_world != 0, dist)) {
      continue;
    }
    world_log_prob[uniform_world] =
        log(weight) +
        belief_dist_log_prob(
            uniform_world ? &guess->kept_uniform : &guess->kept_model, kept) +
        belief_dist_log_prob(dist, exchanged);
  }
  free(dist);
  const double top = world_log_prob[0] > world_log_prob[1] ? world_log_prob[0]
                                                           : world_log_prob[1];
  if (top <= BELIEF_GUESS_IMPOSSIBLE / 2) {
    return BELIEF_GUESS_IMPOSSIBLE;
  }
  return top + log(exp(world_log_prob[0] - top) + exp(world_log_prob[1] - top));
}
