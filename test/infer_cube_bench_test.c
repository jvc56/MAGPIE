// How much what a player did with the doubling cube adds to an inference of
// the tiles they kept, measured on the same positions with it and without.
//
//   infcubebench[:GAMES:SEED:THREADS:TEMPERATURE:NOISE:TRUST]
//
// Two static players with MAGPIE's own cube play CSW24 games. Before every
// tile placement that keeps tiles, made with tiles in the bag by a player who
// could have doubled, their opponent infers those tiles three times: without
// the cube, told that the player doubled, and told that they did not. Each
// gives a line with the probability of the tiles really kept, and the line has
// how often the cube player doubles with the real rack, so the two answers can
// be weighed by how often each happens instead of by the one that did. When
// that player had just accepted a double, a fourth inference is told so, and
// no more.
// notes/doubling_cube/inference.py sums up the lines.
//
// TEMPERATURE is the softmax temperature of the inferences in points, or 0 for
// a temperature by bag, as fitted to simming players. With NOISE 1 the players
// do not always play their best static play: they choose by a softmax of
// equities at the temperature by bag, so that a play tells less.

#include "infer_cube_bench_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/alias_method.h"
#include "../src/ent/cube.h"
#include "../src/ent/cube_strategy.h"
#include "../src/ent/cube_style.h"
#include "../src/ent/encoded_rack.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/inference_args.h"
#include "../src/ent/inference_cube.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/inference_temperatures.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/config.h"
#include "../src/impl/cube_player.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/inference.h"
#include "../src/impl/move_gen.h"
#include "../src/util/io_util.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum {
  INFCUBE_MAX_THREADS = 64,
  INFCUBE_MOVE_LIST_CAPACITY = 20000,
  INFCUBE_NUM_KNOTS = 7,
  INFCUBE_NUM_ARMS = 4,
  INFCUBE_CUBE_LIMIT = 64,
};

// The temperatures docs/softmax-inference.md gives for English.
static const int INFCUBE_KNOT_BAGS[INFCUBE_NUM_KNOTS] = {4,  10, 17, 25,
                                                         38, 53, 75};
static const double INFCUBE_KNOT_TEMPERATURES[INFCUBE_NUM_KNOTS] = {
    12, 6, 5, 4, 3, 2, 1.5};

typedef struct InferCubeBench {
  const Config *config;
  uint64_t num_games;
  uint64_t seed;
  double temperature;
  bool noisy;
  double trust;
  InferenceTemperatures *temperatures;
  _Atomic uint64_t next_game;
} InferCubeBench;

typedef struct InferCubeBenchWorker {
  InferCubeBench *bench;
  cpthread_t thread;
  Game *game;
  MoveList *best_move_list;
  MoveList *all_moves_list;
  ThreadControl *thread_control;
  InferenceCtx *inference_ctx;
  InferenceResults *results;
  ErrorStack *error_stack;
  XoshiroPRNG *prng;
  // By doubler, the position of their last accepted double.
  Game *double_positions[2];
} InferCubeBenchWorker;

static double infcube_draw(InferCubeBenchWorker *worker) {
  return ((double)prng_next(worker->prng) + 0.5) / ((double)XOSHIRO_MAX + 1.0);
}

// The best static play, or with noise a play drawn with a probability
// proportional to exp(equity / temperature).
static void infcube_choose_move(InferCubeBenchWorker *worker, Move *chosen) {
  const InferCubeBench *bench = worker->bench;
  const int bag_letters = game_get_real_bag_size(worker->game);
  if (!bench->noisy || bag_letters == 0) {
    move_copy(chosen,
              get_top_equity_move(worker->game, worker->best_move_list));
    return;
  }
  const double temperature = inference_temperatures_get_points(
      bench->temperatures, bag_letters, false);
  const MoveGenArgs args = {.game = worker->game,
                            .move_list = worker->all_moves_list,
                            .move_record_type = MOVE_RECORD_ALL,
                            .move_sort_type = MOVE_SORT_EQUITY,
                            .eq_margin_movegen = 0,
                            .target_equity = EQUITY_MAX_VALUE};
  generate_moves_for_game_override_record_type(&args, MOVE_RECORD_ALL);
  double best_value = -INFINITY;
  const int num_moves = move_list_get_count(worker->all_moves_list);
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = move_list_get_move(worker->all_moves_list, move_idx);
    if (move_get_type(move) == GAME_EVENT_PASS && num_moves > 1) {
      continue;
    }
    // The largest of the values with Gumbel noise is a softmax draw.
    const double value = equity_to_double(move_get_equity(move)) / temperature -
                         log(-log(infcube_draw(worker)));
    if (value > best_value) {
      best_value = value;
      move_copy(chosen, move);
    }
  }
}

// The probability the inference gives the tiles really kept.
static double infcube_get_probability(const InferenceResults *results,
                                      const Rack *kept) {
  const AliasMethod *alias_method = inference_results_get_alias_method(results);
  Rack rack;
  rack_set_dist_size_and_reset(&rack, rack_get_dist_size(kept));
  double probability = 0.0;
  for (uint32_t item_idx = 0; item_idx < alias_method->num_items; item_idx++) {
    const AliasMethodItem *item = &alias_method->items[item_idx];
    rack_decode(&item->rack, &rack);
    if (racks_are_equal(&rack, kept)) {
      probability += item->probability;
    }
    rack_decode(&alias_method->items[item->alias].rack, &rack);
    if (racks_are_equal(&rack, kept)) {
      probability += 1.0 - item->probability;
    }
  }
  return alias_method->num_items == 0 ? 0.0
                                      : probability / alias_method->num_items;
}

static void infcube_observe(InferCubeBenchWorker *worker, const Move *move,
                            const uint64_t game_number, const int turn,
                            const InferenceCubeAction *action,
                            const CubeDecision *double_decision,
                            const CubeDecision *accept_decision) {
  const InferCubeBench *bench = worker->bench;
  const Game *game = worker->game;
  const int ld_size = ld_get_size(game_get_ld(game));
  const int target_index = game_get_player_on_turn_index(game);
  Rack played;
  rack_set_dist_size_and_reset(&played, ld_size);
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    const MachineLetter letter = move_get_tile(move, tile_idx);
    if (letter != PLAYED_THROUGH_MARKER) {
      rack_add_letter(&played,
                      get_is_blanked(letter) ? BLANK_MACHINE_LETTER : letter);
    }
  }
  Rack kept = *player_get_rack(game_get_player(game, target_index));
  rack_subtract_using_floor_zero(&kept, &played);
  if (rack_is_empty(&kept)) {
    return;
  }
  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  Rack observer_rack =
      *player_get_rack(game_get_player(game, 1 - target_index));
  double probabilities[INFCUBE_NUM_ARMS];
  double seconds[INFCUBE_NUM_ARMS];
  for (int arm = 0; arm < INFCUBE_NUM_ARMS; arm++) {
    if (arm == 3 && !action->accepted) {
      probabilities[arm] = 0.0;
      seconds[arm] = 0.0;
      continue;
    }
    InferenceArgs args;
    infer_args_fill(&args, 0, 0, NULL, game, 1, 0, 0, worker->thread_control,
                    false, true, target_index, move_get_score(move), 0, &played,
                    &target_known_rack, &observer_rack);
    args.target_move = move;
    if (bench->temperature > 0) {
      args.temperature = double_to_equity(bench->temperature);
      args.equity_margin = double_to_equity(10000);
    } else {
      args.temperatures[0] = bench->temperatures;
      args.temperatures[1] = bench->temperatures;
    }
    args.cube_trust = arm == 0 ? 0.0 : bench->trust;
    args.cube_action = *action;
    args.cube_action.doubled = arm == 1;
    args.cube_action.accepted = arm == 3;
    args.cube_action.could_double = arm == 1 || arm == 2;
    thread_control_set_status(worker->thread_control,
                              THREAD_CONTROL_STATUS_STARTED);
    Timer timer;
    ctimer_start(&timer);
    infer(&args, &worker->inference_ctx, worker->results, worker->error_stack);
    seconds[arm] = ctimer_elapsed_seconds(&timer);
    if (!error_stack_is_empty(worker->error_stack)) {
      error_stack_print_and_reset(worker->error_stack);
      log_fatal("inference failed");
    }
    probabilities[arm] = infcube_get_probability(worker->results, &kept);
  }
  // How often a player doubles in such a position, over all racks.
  const CubeStrategyRackSpread spread = cube_strategy_get_double_rack_spread(
      action->is_redouble, game_get_real_bag_size(game),
      double_decision->public_win_chance);
  printf("INFCUBE %llu %d %d %d %d %.6f %.6f %.6f %.6f %.9g %.9g %.9g %.6f "
         "%.6f %d %d %.9g %.6f %.6f\n",
         (unsigned long long)game_number, turn, game_get_real_bag_size(game),
         rack_get_total_letters(&kept), action->is_redouble,
         double_decision->public_win_chance, double_decision->win_chance,
         double_decision->probability, accept_decision->probability,
         probabilities[0], probabilities[1], probabilities[2], seconds[0],
         (seconds[1] + seconds[2]) / 2, action->accepted,
         action->accepted_redouble, probabilities[3], seconds[3], spread.mean);
}

static void infcube_play_game(InferCubeBenchWorker *worker,
                              const uint64_t game_number) {
  const uint64_t seed = worker->bench->seed + game_number;
  Game *game = worker->game;
  game_reset(game);
  game_seed(game, seed);
  game_set_starting_player_index(game, (int)(game_number % 2));
  draw_starting_racks(game);
  prng_seed(worker->prng, seed);
  CubePlayer *cube_player =
      cube_player_create(&(CubeStyle){.type = CUBE_STYLE_MIXED}, NULL, seed);
  Cube cube;
  cube_reset(&cube, INFCUBE_CUBE_LIMIT);
  int turn = 0;
  // By doubler, the turn of their last accepted double.
  int double_turns[2] = {-2, -2};
  bool were_redoubles[2] = {false, false};
  while (!game_over(game) && game_get_real_bag_size(game) > 0) {
    const int player_index = game_get_player_on_turn_index(game);
    const InferenceCubeAction action = {
        .could_double =
            cube_get_double_status(&cube, player_index) == CUBE_DOUBLE_ALLOWED,
        .is_redouble = cube.holder_index != CUBE_NO_PLAYER,
        .accepted = double_turns[1 - player_index] == turn - 1,
        .accepted_redouble = were_redoubles[1 - player_index],
        .accepted_position = worker->double_positions[1 - player_index]};
    Move move;
    infcube_choose_move(worker, &move);
    if (action.could_double) {
      CubeDecision double_decision;
      cube_player_decide_double(cube_player, game, &cube, &double_decision);
      CubeDecision accept_decision;
      cube_player_decide_accept(cube_player, game, &cube, &accept_decision);
      if (move_get_type(&move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
        infcube_observe(worker, &move, game_number, turn, &action,
                        &double_decision, &accept_decision);
      }
      if (double_decision.is_yes) {
        if (!accept_decision.is_yes) {
          break;
        }
        double_turns[player_index] = turn;
        were_redoubles[player_index] = action.is_redouble;
        game_copy(worker->double_positions[player_index], game);
        cube_double(&cube, player_index);
        cube_accept(&cube);
        cube_finish_turn(&cube);
      }
    }
    play_move(&move, game, NULL);
    turn++;
  }
  cube_player_destroy(cube_player);
}

static void *infcube_worker(void *uncasted_worker) {
  InferCubeBenchWorker *worker = (InferCubeBenchWorker *)uncasted_worker;
  InferCubeBench *bench = worker->bench;
  while (true) {
    const uint64_t game_number = atomic_fetch_add(&bench->next_game, 1);
    if (game_number >= bench->num_games) {
      return NULL;
    }
    infcube_play_game(worker, game_number);
  }
}

static void infcube_run(InferCubeBench *bench, const int num_threads) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -wmp true -pat auto -pegadjust auto -s1 equity "
      "-s2 equity -r1 best -r2 best -savesettings false -autosavegcg false");
  load_and_exec_config_or_die(config, "new");
  bench->config = config;
  bench->temperatures = inference_temperatures_create_from_knots(
      "bench", INFCUBE_KNOT_BAGS, INFCUBE_KNOT_TEMPERATURES, INFCUBE_NUM_KNOTS,
      false, 0);
  atomic_init(&bench->next_game, 0);
  InferCubeBenchWorker workers[INFCUBE_MAX_THREADS];
  for (int thread_index = 0; thread_index < num_threads; thread_index++) {
    workers[thread_index] = (InferCubeBenchWorker){
        .bench = bench,
        .game = game_duplicate(config_get_game(config)),
        .best_move_list = move_list_create(1),
        .all_moves_list = move_list_create(INFCUBE_MOVE_LIST_CAPACITY),
        .thread_control = thread_control_create(),
        .results = inference_results_create(NULL),
        .error_stack = error_stack_create(),
        .prng = prng_create(0),
        .double_positions = {game_duplicate(config_get_game(config)),
                             game_duplicate(config_get_game(config))}};
    cpthread_create(&workers[thread_index].thread, infcube_worker,
                    &workers[thread_index]);
  }
  for (int thread_index = 0; thread_index < num_threads; thread_index++) {
    InferCubeBenchWorker *worker = &workers[thread_index];
    cpthread_join(worker->thread);
    game_destroy(worker->game);
    move_list_destroy(worker->best_move_list);
    move_list_destroy(worker->all_moves_list);
    thread_control_destroy(worker->thread_control);
    inference_ctx_destroy(worker->inference_ctx);
    inference_results_destroy(worker->results);
    error_stack_destroy(worker->error_stack);
    prng_destroy(worker->prng);
    game_destroy(worker->double_positions[0]);
    game_destroy(worker->double_positions[1]);
  }
  inference_temperatures_destroy(bench->temperatures);
  config_destroy(config);
}

void infer_cube_bench_run_spec(const char *spec) {
  unsigned long long num_games = 0;
  unsigned long long seed = 0;
  int num_threads = 0;
  double temperature = 0;
  int noisy = 0;
  double trust = 0;
  // NOLINTNEXTLINE(cert-err34-c)
  if (sscanf(spec, "%llu:%llu:%d:%lf:%d:%lf", &num_games, &seed, &num_threads,
             &temperature, &noisy, &trust) != 6 ||
      num_threads < 1 || num_threads > INFCUBE_MAX_THREADS) {
    log_fatal("expected infcubebench:GAMES:SEED:THREADS:TEMPERATURE:NOISE:"
              "TRUST");
  }
  InferCubeBench bench = {.num_games = num_games,
                          .seed = seed,
                          .temperature = temperature,
                          .noisy = noisy != 0,
                          .trust = trust};
  infcube_run(&bench, num_threads);
}

void test_infer_cube_bench(void) {
  infer_cube_bench_run_spec("40:1:4:0:0:0.99");
}
