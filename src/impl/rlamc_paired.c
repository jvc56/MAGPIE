#include "rlamc_paired.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/bag.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/inference_results.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include "../ent/xoshiro.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "inference.h"
#include "rack_draw.h"
#include "random_variable.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

enum { MAX_PAIRED_SAMPLES = 1000000 };

typedef struct {
  const SimArgs *root;
  RandomVariables *rollouts;
  const uint64_t *seeds;
  int draws;
  int leaf_samples;
  int index;
  RlamcSample *samples;
} PairedWorker;

static double paired_spread(const Game *game, int player) {
  return equity_to_double(player_get_score(game_get_player(game, player)) -
                          player_get_score(game_get_player(game, 1 - player)));
}

static bool paired_stopped(const PairedWorker *worker) {
  return thread_control_search_checkpoint(worker->root->thread_control) ==
         THREAD_CONTROL_STATUS_USER_INTERRUPT;
}

typedef struct {
  Game *position;
  MoveList *moves;
  SimResults *results;
  RandomVariables *rollouts;
  XoshiroPRNG *random;
} LeafEvaluation;

// Hold both sampled racks fixed after the choice. Draw the rest of the bag
// afresh, independently of the rollout that selected the move. Each sample
// is from the perspective of the player making that choice.
static RlamcSample evaluate_choice(const PairedWorker *worker,
                                   LeafEvaluation *leaf, int move_index,
                                   uint64_t seed) {
  const SimArgs *root = worker->root;
  const int mover = game_get_player_on_turn_index(root->game);
  Game *position = leaf->position;
  Move selected;
  rv_sim_rlamc_leaf(worker->rollouts, worker->index,
                    move_list_get_move(root->move_list, move_index), seed,
                    position, &selected);
  const double spread = paired_spread(position, mover);
  if (game_over(position)) {
    const double win = spread == 0 ? 0.5 : (double)(spread > 0);
    return (RlamcSample){
        win, spread,
        sim_utility_blend(win, double_to_equity(spread), root->utility_w_winpct,
                          root->utility_w_spread, root->utility_spread_scale)};
  }
  const int chooser = game_get_player_on_turn_index(position);
  move_list_reset(leaf->moves);
  move_list_add_move(leaf->moves, &selected);
  const RlamcSettings *settings = &root->rlamc_args.levels[0];
  SimArgs args = *root;
  args.game = position;
  args.move_list = leaf->moves;
  args.known_opp_rack = player_get_rack(game_get_player(position, 1 - chooser));
  args.num_threads = 1;
  args.num_plies = settings->horizon_plies;
  args.finish_endgame = root->finish_endgame && !settings->skip_finish;
  args.rlamc_args.enabled = false;
  args.use_inference = false;
  const RandomVariablesArgs setup = {.type = RANDOM_VARIABLES_SIMMED_PLAYS,
                                     .sim_args = &args,
                                     .sim_results = leaf->results};
  if (leaf->rollouts) {
    rvs_reset(leaf->rollouts, &setup);
  } else {
    leaf->rollouts = rvs_create(&setup);
  }
  // A separate stream from the world shuffle, inference alias sampler
  // and reply searches. Use the same leaf draws across root candidates.
  prng_seed(leaf->random, seed ^ UINT64_C(0x8CB92BA72F3D8DD7));
  const int count =
      bag_is_empty(game_get_bag(position)) ? 1 : worker->leaf_samples;
  double wins = 0;
  double utilities = 0;
  double equity = 0;
  for (int sample = 0; sample < count; sample++) {
    if (paired_stopped(worker)) {
      return (RlamcSample){0};
    }
    SimmedPlaySampleRecord record;
    utilities += rvs_sample_with_seed(
        leaf->rollouts, 0, prng_next(leaf->random), 0, NULL, &record);
    wins += record.win_pct;
    equity += equity_to_double(record.equity_sample);
  }
  const bool our_turn = chooser == mover;
  return (RlamcSample){
      .win_probability = our_turn ? wins / count : 1 - wins / count,
      .spread = spread + (our_turn ? equity : -equity) / count,
      .utility = our_turn ? utilities / count : 1 - utilities / count};
}

static void *paired_worker_run(void *data) {
  const PairedWorker *worker = data;
  const SimArgs *root = worker->root;
  const int count = move_list_get_count(root->move_list);
  const double spread =
      paired_spread(root->game, game_get_player_on_turn_index(root->game));
  LeafEvaluation leaf = {0};
  if (worker->leaf_samples) {
    leaf.position = game_duplicate(root->game);
    leaf.moves = move_list_create(1);
    leaf.results = sim_results_create(root->bai_options.cutoff);
    leaf.random = prng_create(0);
  }
  for (int draw = worker->index;
       draw < worker->draws && !paired_stopped(worker);
       draw += root->num_threads) {
    const uint64_t seed = worker->seeds[draw];
    for (int move_idx = 0; move_idx < count && !paired_stopped(worker);
         move_idx++) {
      RlamcSample *sample = &worker->samples[draw * count + move_idx];
      if (worker->leaf_samples) {
        *sample = evaluate_choice(worker, &leaf, move_idx, seed);
      } else {
        SimmedPlaySampleRecord record;
        sample->utility = rvs_sample_with_seed(worker->rollouts, move_idx, seed,
                                               worker->index, NULL, &record);
        sample->win_probability = record.win_pct;
        sample->spread = spread + equity_to_double(record.equity_sample);
      }
    }
  }
  if (leaf.rollouts) {
    rvs_destroy(leaf.rollouts);
  }
  if (worker->leaf_samples) {
    game_destroy(leaf.position);
    move_list_destroy(leaf.moves);
    sim_results_destroy(leaf.results);
    prng_destroy(leaf.random);
  }
  return NULL;
}

RlamcSample *rlamc_paired_simulate(const SimArgs *root, int draws,
                                   int leaf_samples, ErrorStack *errors) {
  const int count = root->move_list ? move_list_get_count(root->move_list) : 0;
  if (!count) {
    error_stack_push(
        errors, ERROR_STATUS_SIM_NO_MOVES,
        string_duplicate("generate or add moves before comparing them"));
    return NULL;
  }
  if (game_over(root->game)) {
    error_stack_push(errors, ERROR_STATUS_SIM_GAME_OVER,
                     string_duplicate("cannot simulate a completed game"));
    return NULL;
  }
  if (draws < 1 || draws > MAX_PAIRED_SAMPLES / count || leaf_samples < 0 ||
      leaf_samples > RLAMC_MAX_SAMPLES || root->num_threads < 1) {
    error_stack_push(
        errors, ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
        get_formatted_string("rsim paired needs positive draws, at most %d "
                             "draw-move pairs and 0 to %d leaf samples",
                             MAX_PAIRED_SAMPLES, RLAMC_MAX_SAMPLES));
    return NULL;
  }
  if (root->known_opp_rack &&
      !rack_is_drawable(root->game,
                        1 - game_get_player_on_turn_index(root->game),
                        root->known_opp_rack)) {
    error_stack_push(errors, ERROR_STATUS_SIM_OPP_RACK_NOT_IN_BAG,
                     string_duplicate("known opponent rack is unavailable"));
    return NULL;
  }
  SimArgs args = *root;
  args.rlamc_args.enabled = true;
  args.num_threads = root->num_threads < draws ? root->num_threads : draws;
  args.bai_options.parent_worker_thread_index = 0;
  args.print_interval = 0;
  args.use_heat_map = false;
  args.resume_results = false;
  args.use_census_rollout = false;
  args.bag_cycle = false;
  // Keep explicit infer and sim results intact. An experiment that has
  // already inferred this position can supply the same table to both sides.
  InferenceResults *inference = NULL;
  if (args.use_inference && !args.use_precomputed_inference) {
    inference = inference_results_create(NULL);
    infer_without_ctx(&args.inference_args, inference, errors);
    if (!error_stack_is_empty(errors) ||
        inference_results_get_interrupted(inference)) {
      inference_results_destroy(inference);
      return NULL;
    }
    args.inference_results = inference;
  }
  SimResults *results = sim_results_create(args.bai_options.cutoff);
  const RandomVariablesArgs setup = {.type = RANDOM_VARIABLES_SIMMED_PLAYS,
                                     .sim_args = &args,
                                     .sim_results = results};
  RandomVariables *rollouts = rvs_create(&setup);
  uint64_t *seeds = malloc_or_die((size_t)draws * sizeof(*seeds));
  for (int draw = 0; draw < draws; draw++) {
    seeds[draw] = rvs_next_seed(rollouts, 0);
  }
  RlamcSample *samples =
      malloc_or_die((size_t)draws * (size_t)count * sizeof(*samples));
  PairedWorker *workers =
      malloc_or_die((size_t)args.num_threads * sizeof(*workers));
  cpthread_t *threads =
      malloc_or_die((size_t)args.num_threads * sizeof(cpthread_t));
  for (int index = 0; index < args.num_threads; index++) {
    workers[index] = (PairedWorker){.root = &args,
                                    .rollouts = rollouts,
                                    .seeds = seeds,
                                    .draws = draws,
                                    .leaf_samples = leaf_samples,
                                    .index = index,
                                    .samples = samples};
    if (index > 0) {
      cpthread_create(&threads[index], paired_worker_run, &workers[index]);
    }
  }
  paired_worker_run(&workers[0]);
  for (int index = 1; index < args.num_threads; index++) {
    cpthread_join(threads[index]);
  }
  free(threads);
  free(workers);
  free(seeds);
  rvs_destroy(rollouts);
  sim_results_destroy(results);
  if (inference) {
    inference_results_destroy(inference);
  }
  if (thread_control_get_status(root->thread_control) ==
      THREAD_CONTROL_STATUS_USER_INTERRUPT) {
    free(samples);
    return NULL;
  }
  return samples;
}
