#include "nested_sim.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../def/bai_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/bag.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include "../ent/xoshiro.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "gameplay.h"
#include "simmer.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

enum {
  NESTED_REPLIES = 2,
  NESTED_PLIES = 2,
  NESTED_MAX_WIDTH = 1024,
  NESTED_MAX_SAMPLES = 1000000,
};

typedef struct {
  uint64_t world;
  uint64_t choice[NESTED_REPLIES + 1];
  uint64_t leaf;
} NestedSeeds;

typedef struct {
  const SimArgs *root;
  const NestedSimOptions *options;
  int index;
  int stride;
  const NestedSeeds *seeds;
  NestedSimSample *samples;
  ErrorStack *errors;
} NestedWorker;

typedef struct {
  Game *truth;
  Game *view;
  MoveList *moves;
  SimArgs sim;
  SimResults *results;
  SimCtx *ctx;
} NestedSearch;

static bool nested_stopped(const NestedWorker *worker) {
  if (!error_stack_is_empty(worker->errors)) {
    return true;
  }
  return thread_control_search_checkpoint(worker->root->thread_control) ==
         THREAD_CONTROL_STATUS_USER_INTERRUPT;
}

// Search on a private copy. Only the final valuation (after selection) may
// use the sampled opponent rack while the bag still has tiles.
static void nested_prepare(NestedSearch *search, bool valuation, uint64_t seed,
                           int iterations) {
  game_copy(search->view, search->truth);
  const int opponent = 1 - game_get_player_on_turn_index(search->view);
  if (!valuation && !bag_is_empty(game_get_bag(search->view))) {
    return_rack_to_bag(search->view, opponent);
  }
  search->sim.known_opp_rack =
      player_get_rack(game_get_player(search->view, opponent));
  search->sim.seed = seed;
  search->sim.bai_options.sample_limit = (uint64_t)iterations;
}

static void nested_branch(const NestedWorker *worker, NestedSearch *search,
                          const NestedSeeds *seeds, const Move *candidate,
                          NestedSimSample *sample) {
  Game *truth = search->truth;
  const int mover = game_get_player_on_turn_index(truth);
  play_move(candidate, truth, NULL);
  for (int ply = 0; ply <= NESTED_REPLIES; ply++) {
    const double spread =
        equity_to_double(player_get_score(game_get_player(truth, mover)) -
                         player_get_score(game_get_player(truth, 1 - mover)));
    if (game_over(truth)) {
      sample->spread = spread;
      sample->win_probability = spread == 0 ? 0.5 : (double)(spread > 0);
      return;
    }

    nested_prepare(search, false, seeds->choice[ply],
                   worker->options->inner_iterations);
    bool simulated;
    const Move *choice = get_top_simming_move(
        search->view, search->moves, &search->sim, &search->ctx,
        search->results, &simulated, worker->errors);
    if (nested_stopped(worker)) {
      return;
    }
    if (ply < NESTED_REPLIES) {
      play_move(choice, truth, NULL);
      continue;
    }

    // Reusing the winning search's estimate would select for favorable
    // noise. Score just that move with fresh randomness and both racks.
    Move selected;
    move_copy(&selected, choice);
    nested_prepare(search, true, seeds->leaf, worker->options->leaf_iterations);
    move_list_reset(search->moves);
    move_list_add_move(search->moves, &selected);
    simulate(&search->sim, &search->ctx, search->results, worker->errors);
    if (nested_stopped(worker)) {
      return;
    }
    const SimmedPlay *leaf = sim_results_get_simmed_play(search->results, 0);
    const double win = simmed_play_get_exact_win_pct_mean(leaf);
    const double equity = simmed_play_get_exact_equity_mean(leaf);
    const bool our_turn = game_get_player_on_turn_index(truth) == mover;
    sample->win_probability = our_turn ? win : 1.0 - win;
    sample->spread = spread + (our_turn ? equity : -equity);
  }
}

static void *nested_worker_run(void *data) {
  NestedWorker *worker = data;
  const SimArgs *root = worker->root;
  const int width = worker->options->width;
  const int count = move_list_get_count(root->move_list);
  Game *world = game_duplicate(root->game);
  NestedSearch search = {
      .truth = game_duplicate(root->game),
      .view = game_duplicate(root->game),
      .moves = move_list_create(width),
      .results = sim_results_create(root->bai_options.cutoff),
  };
  // Inner searches never fan out or inherit pruning, inference or a clock.
  sim_args_fill(NESTED_PLIES, search.moves, width, NULL, root->win_pcts, NULL,
                root->thread_control, search.view, false, false, 1, 0, 0, 0, 0,
                0, 1, 0, BAI_THRESHOLD_NONE, 0, BAI_SAMPLING_RULE_ROUND_ROBIN,
                root->bai_options.cutoff, root->utility_w_winpct,
                root->utility_w_spread, root->utility_spread_scale,
                root->use_margin_forecast, NULL, &search.sim);
  search.sim.bai_options.parent_worker_thread_index = worker->index;
  search.sim.finish_endgame = root->finish_endgame;
  search.sim.pat_rollout_disabled = root->pat_rollout_disabled;
  search.sim.pat_rollout_disabled_classes_mask =
      root->pat_rollout_disabled_classes_mask;
  search.sim.pat_rollout_exact = root->pat_rollout_exact;
  for (int draw = worker->index;
       draw < worker->options->draws && !nested_stopped(worker);
       draw += worker->stride) {
    const NestedSeeds *seeds = &worker->seeds[draw];
    game_copy(world, root->game);
    game_seed(world, seeds->world);
    draw_to_full_rack(world, 1 - game_get_player_on_turn_index(world));
    for (int idx = 0; idx < count && !nested_stopped(worker); idx++) {
      game_copy(search.truth, world);
      nested_branch(worker, &search, seeds,
                    move_list_get_move(root->move_list, idx),
                    &worker->samples[(draw * count) + idx]);
    }
  }
  sim_ctx_destroy(search.ctx);
  sim_results_destroy(search.results);
  move_list_destroy(search.moves);
  game_destroy(search.view);
  game_destroy(search.truth);
  game_destroy(world);
  return NULL;
}

NestedSimSample *nested_simulate(const SimArgs *root,
                                 const NestedSimOptions *options,
                                 ErrorStack *error_stack) {
  const int count = root->move_list ? move_list_get_count(root->move_list) : 0;
  if (count == 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_SIM_NO_MOVES,
        string_duplicate(
            "nested simulation needs moves from generate or addmoves"));
    return NULL;
  }
  if (game_over(root->game)) {
    error_stack_push(error_stack, ERROR_STATUS_SIM_GAME_OVER,
                     string_duplicate("cannot simulate a completed game"));
    return NULL;
  }
  if (options->draws < 1 || options->draws > NESTED_MAX_SAMPLES / count ||
      options->width < 1 || options->width > NESTED_MAX_WIDTH ||
      options->inner_iterations < options->width ||
      options->leaf_iterations < 1 || root->num_threads < 1) {
    error_stack_push(error_stack,
                     ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                     get_formatted_string(
                         "nsim needs positive budgets, width <= %d, inner "
                         "iterations >= width and at most %d draw-move pairs",
                         NESTED_MAX_WIDTH, NESTED_MAX_SAMPLES));
    return NULL;
  }

  // Generate streams in draw order, independent of worker scheduling,
  // candidate order, and branches that terminate early.
  NestedSeeds *seeds = malloc_or_die(sizeof(*seeds) * (size_t)options->draws);
  XoshiroPRNG *prng = prng_create(root->seed);
  for (int draw = 0; draw < options->draws; draw++) {
    seeds[draw].world = prng_next(prng);
    for (int ply = 0; ply <= NESTED_REPLIES; ply++) {
      seeds[draw].choice[ply] = prng_next(prng);
    }
    seeds[draw].leaf = prng_next(prng);
  }
  prng_destroy(prng);
  NestedSimSample *samples =
      malloc_or_die(sizeof(*samples) * (size_t)count * (size_t)options->draws);
  // The worker and its single BAI thread each hold a movegen slot.
  // Leave room for the command thread when running asynchronously.
  const int max_workers = (MAX_THREADS - 1) / 2;
  const int requested =
      root->num_threads < options->draws ? root->num_threads : options->draws;
  const int threads = requested < max_workers ? requested : max_workers;
  NestedWorker *workers = malloc_or_die(sizeof(*workers) * (size_t)threads);
  cpthread_t *ids = malloc_or_die(sizeof(*ids) * (size_t)threads);
  for (int idx = 0; idx < threads; idx++) {
    workers[idx] = (NestedWorker){
        .root = root,
        .options = options,
        .index = idx,
        .stride = threads,
        .seeds = seeds,
        .samples = samples,
        .errors = error_stack_create(),
    };
    if (idx > 0) {
      cpthread_create(&ids[idx], nested_worker_run, &workers[idx]);
    }
  }
  nested_worker_run(&workers[0]);
  for (int idx = 0; idx < threads; idx++) {
    if (idx > 0) {
      cpthread_join(ids[idx]);
    }
    ErrorStack *errors = workers[idx].errors;
    if (!error_stack_is_empty(errors)) {
      const error_code_t code = error_stack_top(errors);
      error_stack_push(error_stack, code,
                       error_stack_get_string_and_reset(errors));
    }
    error_stack_destroy(errors);
  }
  free(ids);
  free(workers);
  free(seeds);
  if (!error_stack_is_empty(error_stack) ||
      thread_control_get_status(root->thread_control) ==
          THREAD_CONTROL_STATUS_USER_INTERRUPT) {
    free(samples);
    return NULL;
  }
  return samples;
}
