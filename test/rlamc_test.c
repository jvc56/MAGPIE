// Recursive rollouts (Phase 2 of docs/lamc-plan.md): the CI test, and the
// continuation regret harness that compares sim settings on late positions.
//
// Continuation regret (on demand, rlamccr). For each of a set of positions,
// two to four sim settings, the arms A and B (and C and D), each choose a
// play. Where they all choose the same play, the position adds nothing and
// costs nothing more. Where they differ, each distinct play chosen is played
// out to the end of the game many times, on common random numbers:
// continuation c orders the bag (and, for the random-rack judge, draws the
// opponent's rack from the unseen tiles) from one seed, for every play, and
// from then on a fixed continuation engine plays both sides, a sim while the
// bag has tiles and the endgame solver once it is empty. Arm Y's gain over
// arm X in the position is the mean result of Y's play less X's, in wins (a
// tie is half a win) and in spread. Positions are the independent units of
// the summary.
//
// The continuation engine stands in for good play after the choice: none of
// the arms, so none is favored by its own model of the future.
//
// The arms infer the opponent's rack, as the CLI does, from the opponent's
// last play: a generated position keeps the position before it, and that
// play, which the arms' sims read as they read a loaded game's last play.
// The opponent's actual rack is known in a generated position, so with
// RCR_ACTUAL_RACK the judge also plays every continuation with that rack
// (the bag order still varying by continuation), and both judges are
// reported: the random-rack judge would score an arm down for a correct
// inference.
//
// Settings come from the environment:
//   RCR_POSITIONS   positions (default 200)
//   RCR_SKIP        positions of the generated set to skip first, so that
//                   batches [RCR_SKIP, RCR_SKIP + RCR_POSITIONS) of one set
//                   can be run apart and combined; seeds and printed indices
//                   are the set's (default 0)
//   RCR_FIRST_GAME  games to skip, for a fresh set of positions (default 0)
//   RCR_MIN_BAG     fewest tiles in the bag of a position (default 1)
//   RCR_MAX_BAG     most tiles in the bag of a position (default 20)
//   RCR_LEX         lexicon (default CSW21)
//   RCR_BASE        settings every arm takes
//   RCR_A, RCR_B    each one's settings, after RCR_BASE
//   RCR_C, RCR_D    a third and a fourth arm, when set (D only with C)
//   RCR_SINFER      0: the arms do not infer (default 1, as the CLI); an
//                   arm's own -sinfer overrides it
//   RCR_JUDGE_INFER 0: the random-rack judge draws the opponent's rack
//                   evenly from the unseen tiles (default 1: from the leaves
//                   inferred from the opponent's last play, as the sim draws
//                   them)
//   RCR_ACTUAL_RACK 1: judge with the opponent's actual rack as well
//                   (generated positions only: a GCG position in
//                   RCR_POS_FILE may not know that rack)
//   RCR_CONT        the continuation engine's sim settings (it never infers)
//   RCR_CONTS       continuations per disagreement (default 32)
//   RCR_POS_FILE    judge given plays at given positions instead: one a line,
//                   tab-separated, a GCG path, the turn, and each arm's play
//                   in the addmoves notation; no arm chooses
//   RCR_LAST_MOVE   with RCR_POS_FILE, the opponent's play before the turn,
//                   for the judge's inference
//   RCR_EG_PLIES    the continuation's endgame depth (default 4)
//   RCR_PEG_BAG     the largest bag the continuation solves as a pre-endgame
//                   (default 0: never)
//   RCR_PEG_NESTED  0: its pre-endgame solves take no nested lookahead
//                   (default 1, as the CLI)
//   RCR_PEG_TOP     if 2 or more, its pre-endgame stages take this many
//                   plays, then half as many, rounded down, while 2 or more
//                   (8: 8, 4, 2; 6: 6, 3; default: the CLI's)
//   RCR_THREADS     positions solved at once, one thread each (default 10)
//   RCR_DUMP        1: print each position: the opponent's last play and
//                   actual rack, and the CGP, the opponent's rack unseen
//   RCR_ONLY        only these positions, by index, comma-separated
//   RCR_SHOW        the number of the sim's top plays to print per choice
//   RCR_TABLES      the lexical tables every config loads (default
//                   RCR_DEFAULT_TABLES: the rack info table, mapped so
//                   processes share it; every config loads the wordmap
//                   besides); a lexicon without a RIT, such as CSW21, needs
//                   "-rit false"
//   RCR_CHOOSE      A, B, C or D: only that arm chooses, nothing is played
//                   out, and the summary has a hash of its choices, for
//                   timing and for checking that a speedup is exact (not
//                   with RCR_POS_FILE, whose plays no arm chooses)
// Each position prints a line for people (RCR pos) and one for the batch
// summaries (RCRP, see rcr_print_position); the summary gives every pair's
// gain, by judge, with its standard error and 95% interval, and each arm's
// time per choice.

#include "rlamc_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/lamc_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/alias_method.h"
#include "../src/ent/autoplay_solver_settings.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/cross_set_cache.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/inference_args.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/inference_temperatures.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/rlamc_args.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/transposition_table.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/win_pct.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/autoplay.h"
#include "../src/impl/autoplay_solvers.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/gp.h"
#include "../src/impl/inference.h"
#include "../src/impl/lamc.h"
#include "../src/impl/lamc_common.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/rlamc.h"
#include "../src/impl/simmer.h"
#include "../src/str/move_string.h"
#include "../src/str/rack_string.h"
#include "../src/str/sim_string.h"
#include "../src/util/fnv.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The most distinct plays the on-demand trace tallies.
  RT_MAX_DISTINCT = 2048,
  RCR_MAX_THREADS = 64,
  RCR_MOVE_STRING_SIZE = 64,
  // The methods: the arms A to D (0 to 3), compared, and the continuation
  // engine.
  RCR_MAX_ARMS = 4,
  RCR_METHOD_A = 0,
  RCR_METHOD_CONT = RCR_MAX_ARMS,
  RCR_NUM_METHODS = RCR_MAX_ARMS + 1,
  // The judges of a continuation: the opponent's rack drawn again from the
  // unseen tiles, and the opponent's actual rack (RCR_ACTUAL_RACK).
  RCR_JUDGE_RANDOM = 0,
  RCR_JUDGE_ACTUAL = 1,
  RCR_NUM_JUDGES = 2,
  RCR_MAX_TURNS = 200,
  // The most plays a reference depth 1 rollout makes, its candidate's
  // included, before it finishes the game.
  RLAMC_TEST_MAX_ROLLOUT_PLAYS = 24,
  // The most plays a reference finish makes.
  RLAMC_TEST_FINISH_MAX_PLIES = 40,
  // The seeds the redraw check below searches with.
  RLAMC_TEST_REDRAW_SEEDS = 8,
  // The plays the pinned sims below simulate.
  RLAMC_TEST_PINNED_PLAYS = 4,
  // The sims of the reused context check: a fresh context's, and those of
  // contexts reused from two earlier sims.
  RLAMC_TEST_REUSE_RUNS = 3,
  // The seeds the depth 1 LAMC search checks search with.
  RLAMC_TEST_LAMC_SEEDS = 8,
  // The rounds the depth 1 LAMC search check of its proposals runs up to.
  RLAMC_TEST_UCB_ROUNDS = 4,
  // The empty-bag positions of the depth 1 rollout value checks.
  RLAMC_TEST_EMPTY_BAG_CGPS = 2,
  // The length scale multiples a depth 1 LAMC fit chooses among.
  RLAMC_TEST_LENGTH_MULTIPLES = 3,
};

// The relative slack a brute-force farthest pick allows a near tie, whose
// distances another order of sums can round otherwise.
static const double RLAMC_TEST_DISTANCE_TOLERANCE = 1e-9;

// The rollout variance a depth 1 LAMC search assumes before any play has two
// rollouts (LAMC_DEFAULT_ROLLOUT_VARIANCE in lamc_defs.h), how far from it the
// pooled variance of the noise check must be for the check to tell the two
// apart, and the relative slack of each noise variance.
static const double RLAMC_TEST_ASSUMED_VARIANCE = 0.1;
static const double RLAMC_TEST_VARIANCE_GAP = 0.01;
static const double RLAMC_TEST_NOISE_TOLERANCE = 1e-9;

// The relative slack of a depth 1 LAMC search's prior line refit here, and
// how far apart two lines' intercepts or slopes must be to differ.
static const double RLAMC_TEST_LINE_TOLERANCE = 1e-9;
static const double RLAMC_TEST_LINE_GAP = 1e-6;

// The length scale of a depth 1 LAMC search's fit, in standard deviations of
// each embedding column (RLAMC_LENGTH_SCALE in rlamc.c), the multiples of it
// each fit chooses among (rlamc_length_multiples), how near a refit's means
// must be to the search's, and how far a fit held to 1 times the length
// scale must predict from the search's to differ.
static const double RLAMC_TEST_LENGTH_SCALE = 1.5;
static const double rlamc_test_length_multiples[RLAMC_TEST_LENGTH_MULTIPLES] = {
    0.5, 1.0, 2.0};
static const double RLAMC_TEST_REFIT_TOLERANCE = 1e-9;
static const double RLAMC_TEST_REFIT_GAP = 1e-4;

// How near a depth 1 search's value must be to the value it is checked
// against.
static const double RLAMC_TEST_GAP_TOLERANCE = 1e-9;

// How far apart two positions' values must be for a value cached from one
// and used in the other to show.
static const double RLAMC_TEST_STALE_GAP = 1e-4;

// The fingerprint of test_rlamc_standard_sim_pinned's standard sim.
static const uint64_t RLAMC_TEST_STANDARD_SIM_FINGERPRINT =
    0x187589a2ebe737a0ULL;

// The share of memory the continuations' endgame table takes.
static const double RCR_TT_FRACTION = 0.04;

static uint64_t rcr_mix(uint64_t value) {
  value += 0x9E3779B97F4A7C15ULL;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31);
}

static int rcr_env_int(const char *name, const int fallback) {
  const char *value = getenv(name);
  return value ? (int)strtol(value, NULL, 10) : fallback;
}

static const char *rcr_env_string(const char *name, const char *fallback) {
  const char *value = getenv(name);
  return value ? value : fallback;
}

#define RCR_DEFAULT_TABLES "-rit true -ritmmap true"

// A config that starts from the command line program's defaults (as
// exec.c makes it: auto tables, and each lexicon's own PAT weights,
// pre-endgame adjustments, outplay check and inference temperatures), not
// the tests' (config_create_default_test turns PAT off, infers with no
// margin and sets other test defaults), with cmd applied. The on demand
// harnesses measure what a user of the program gets.
static Config *rcr_cli_config(const char *cmd) {
  ErrorStack *error_stack = error_stack_create();
  const ConfigArgs args = {.data_paths = DEFAULT_TEST_DATA_PATH,
                           .use_wmp = true,
                           .auto_tables = true};
  Config *config = config_create(&args, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  load_and_exec_config_or_die(config, cmd);
  return config;
}

// The RLAMC settings the options give (-rlamc and the -rlamc* options), which
// must load.
static RlamcArgs rlamc_test_args_of(const char *options) {
  char *command =
      get_formatted_string("set -savesettings false -hr false %s", options);
  Config *config = config_create_or_die(command);
  free(command);
  const RlamcArgs args = *config_get_rlamc_args(config);
  config_destroy(config);
  return args;
}

static const char *rcr_tables(void) {
  return rcr_env_string("RCR_TABLES", RCR_DEFAULT_TABLES);
}

typedef struct RcrPosition {
  Game *game;
  // The position before the opponent's last play, and that play, which the
  // arms' inference reads as it reads a loaded game's last play; has_last is
  // false for a position at the first turn.
  Game *prev_game;
  Move last_move;
  bool has_last;
  int bag;
  Move chosen[RCR_MAX_ARMS];
  char chosen_string[RCR_MAX_ARMS][RCR_MOVE_STRING_SIZE];
  double seconds[RCR_MAX_ARMS];
  // The opponent's leaves each arm's sim inferred (0 without inference).
  uint64_t infer_leaves[RCR_MAX_ARMS];
  // Each arm's play, as an index into the position's distinct plays.
  int play_of_arm[RCR_MAX_ARMS];
  int num_plays;
  // Each distinct play's mean result over the continuations, by judge, for
  // the player on turn: wins (a tie is half a win) and spread. Only set
  // when the arms differ.
  double win[RCR_NUM_JUDGES][RCR_MAX_ARMS];
  double spread[RCR_NUM_JUDGES][RCR_MAX_ARMS];
  // B's result less A's: its standard error over the continuations, by
  // judge.
  double win_diff_se[RCR_NUM_JUDGES];
  double spread_diff_se[RCR_NUM_JUDGES];
} RcrPosition;

typedef struct RcrShared {
  RcrPosition *positions;
  int num_positions;
  // The index of positions[0] in the generated set (RCR_SKIP).
  int first_index;
  int num_arms;
  int num_judges;
  int num_threads;
  int num_conts;
  int eg_plies;
  int peg_bag;
  bool peg_nested;
  int peg_top;
  SimArgs base_args[RCR_NUM_METHODS];
  int num_plays[RCR_NUM_METHODS];
  TranspositionTable *tt;
  // RCR_ONLY with a comma before and after, or NULL for every position.
  char *only;
  // RCR_SHOW: the sim's top plays to print after each choice (0: none).
  int show;
  // RCR_CHOOSE: the one arm that chooses, or -1 for every arm.
  int choose_only;
  // RCR_POS_FILE: the positions and every arm's play are given, and no arm
  // chooses.
  bool fixed_plays;
  // RCR_JUDGE_INFER: whether the random-rack judge draws the opponent's rack
  // from the inference of its last play.
  bool judge_infers;
  atomic_int next_position;
} RcrShared;

typedef struct RcrWorker {
  RcrShared *shared;
  int worker_idx;
  Game *game;
  MoveList *lists[RCR_NUM_METHODS];
  SimCtx *ctxs[RCR_NUM_METHODS];
  SimResults *results[RCR_NUM_METHODS];
  InferenceResults *inference_results;
  Rack target_played_tiles;
  Rack target_known_rack;
  Rack nontarget_known_rack;
  AutoplaySolverCtx *solver;
  AutoplaySolverSettings solver_settings;
  // Each continuation's results, by judge and distinct play, at
  // [(judge * RCR_MAX_ARMS + play) * num_conts + cont].
  double *cont_wins;
  double *cont_spreads;
  ErrorStack *error_stack;
  // RCR_JUDGE_INFER: the inference the random-rack judge draws the
  // opponent's rack from, for the position being judged.
  InferenceCtx *judge_infer_ctx;
  InferenceResults *judge_inference;
  XoshiroPRNG *judge_prng;
  bool judge_inferred;
} RcrWorker;

// Points sim_args's inference at the opponent's last play before position,
// as autoplay does for the play before each turn: the position before it,
// its score, the tiles it placed or the number it exchanged, and the rack of
// the player on turn, which the opponent cannot have. Inference is off for
// a position with no last play or a pass before it.
static void rcr_set_inference(RcrWorker *worker, const RcrPosition *position,
                              SimArgs *sim_args) {
  sim_args->inference_results = worker->inference_results;
  if (!sim_args->use_inference) {
    return;
  }
  const Move *last = &position->last_move;
  if (!position->has_last || move_get_type(last) == GAME_EVENT_PASS) {
    sim_args->use_inference = false;
    return;
  }
  rack_reset(&worker->target_played_tiles);
  if (move_get_type(last) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(last); tile_idx++) {
      const MachineLetter ml = move_get_tile(last, tile_idx);
      if (ml == PLAYED_THROUGH_MARKER) {
        continue;
      }
      rack_add_letter(&worker->target_played_tiles,
                      get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml);
    }
  }
  const int mover = game_get_player_on_turn_index(position->game);
  rack_copy(&worker->nontarget_known_rack,
            player_get_rack(game_get_player(position->game, mover)));
  rack_reset(&worker->target_known_rack);
  InferenceArgs *infer_args = &sim_args->inference_args;
  const Equity temperature = infer_args->temperature;
  const InferenceTemperatures *temperatures[2] = {infer_args->temperatures[0],
                                                  infer_args->temperatures[1]};
  infer_args_fill(
      infer_args, 0, infer_args->equity_margin, NULL, position->prev_game, 1,
      worker->worker_idx, infer_args->print_interval,
      infer_args->thread_control, false, true, 1 - mover, move_get_score(last),
      move_get_type(last) == GAME_EVENT_EXCHANGE ? move_get_tiles_played(last)
                                                 : 0,
      &worker->target_played_tiles, &worker->target_known_rack,
      &worker->nontarget_known_rack);
  infer_args->temperature = temperature;
  infer_args->temperatures[0] = temperatures[0];
  infer_args->temperatures[1] = temperatures[1];
  if (move_get_type(last) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    infer_args->target_move = last;
  }
}

// The play method chooses in the worker's game, copied into out. An arm
// (any method but the continuation engine) chooses in position, with its
// last play for inference; *infer_leaves is then the number of the
// opponent's leaves its sim inferred.
static void rcr_choose(RcrWorker *worker, const int method, const uint64_t seed,
                       const RcrPosition *position, Move *out,
                       uint64_t *infer_leaves) {
  RcrShared *shared = worker->shared;
  SimArgs sim_args = shared->base_args[method];
  sim_args.game = worker->game;
  sim_args.move_list = worker->lists[method];
  sim_args.num_threads = 1;
  sim_args.bai_options.num_threads = 1;
  sim_args.bai_options.parent_worker_thread_index = worker->worker_idx;
  sim_args.seed = seed;
  sim_args.inference_results = worker->inference_results;
  if (position != NULL) {
    rcr_set_inference(worker, position, &sim_args);
  } else {
    sim_args.use_inference = false;
  }
  bool simulated = false;
  const Move *move = get_top_simming_move(
      worker->game, worker->lists[method], &sim_args, &worker->ctxs[method],
      worker->results[method], &simulated, worker->error_stack);
  if (!error_stack_is_empty(worker->error_stack)) {
    error_stack_print_and_reset(worker->error_stack);
    log_fatal("RLAMC continuation regret: a sim failed");
  }
  if (infer_leaves != NULL) {
    *infer_leaves =
        simulated && sim_args.use_inference
            ? sim_results_get_num_infer_leaves(worker->results[method])
            : 0;
  }
  move_copy(out, move);
}

// Plays the worker's game to its end with the continuation engine. Returns
// the result for player mover: 1 for a win, 0.5 for a tie, 0 for a loss; and
// the final spread for mover in *spread.
static double rcr_play_out(RcrWorker *worker, const int mover,
                           const uint64_t seed, double *spread) {
  Game *game = worker->game;
  Move move;
  for (int turn = 0; turn < RCR_MAX_TURNS && !game_over(game); turn++) {
    if (worker->shared->eg_plies > 0 &&
        autoplay_solver_applies(&worker->solver_settings, game)) {
      const Move *solved = autoplay_solver_solve(
          worker->solver, &worker->solver_settings, game, worker->shared->tt, 1,
          rcr_mix(seed + 7919ULL * (uint64_t)turn) | 1ULL, NULL, false,
          worker->error_stack);
      if (solved == NULL || !error_stack_is_empty(worker->error_stack)) {
        error_stack_print_and_reset(worker->error_stack);
        log_fatal("RLAMC continuation regret: an endgame solve failed");
      } else {
        move_copy(&move, solved);
      }
    } else {
      rcr_choose(worker, RCR_METHOD_CONT,
                 rcr_mix(seed + 104729ULL * (uint64_t)turn), NULL, &move, NULL);
    }
    play_move(&move, game, NULL);
  }
  const Equity final_spread =
      player_get_score(game_get_player(game, mover)) -
      player_get_score(game_get_player(game, 1 - mover));
  *spread = equity_to_double(final_spread);
  if (final_spread > 0) {
    return 1.0;
  }
  return final_spread == 0 ? 0.5 : 0.0;
}

// Infers the opponent's rack from its last play before position, as the
// arms' sims do, into the worker's judge inference; judge_inferred says
// whether the judge then draws from it.
static void rcr_judge_infer(RcrWorker *worker, const RcrPosition *position) {
  worker->judge_inferred = false;
  if (!worker->shared->judge_infers) {
    return;
  }
  SimArgs sim_args = worker->shared->base_args[RCR_METHOD_A];
  sim_args.use_inference = true;
  rcr_set_inference(worker, position, &sim_args);
  if (!sim_args.use_inference) {
    return;
  }
  infer(&sim_args.inference_args, &worker->judge_infer_ctx,
        worker->judge_inference, worker->error_stack);
  if (!error_stack_is_empty(worker->error_stack)) {
    error_stack_print_and_reset(worker->error_stack);
    log_fatal("RLAMC continuation regret: the judge's inference failed");
  }
  worker->judge_inferred = true;
}

// Draws the opponent's rack in game for a continuation: a leave drawn from
// the judge's inference when there is one, as the sim draws it, filled from
// the bag shuffled by cont_seed (after an exchange, without the tiles thrown
// back, as random_variable.c does); otherwise a rack from the unseen tiles.
static void rcr_draw_opponent(RcrWorker *worker, Game *game, const int other,
                              const uint64_t cont_seed) {
  return_rack_to_bag(game, other);
  game_seed(game, cont_seed);
  if (worker->judge_inferred) {
    prng_seed(worker->judge_prng, cont_seed ^ UINT64_C(0xD1B54A32D192ED03));
    AliasMethod *alias_method =
        inference_results_get_alias_method(worker->judge_inference);
    const int dist_size = ld_get_size(game_get_ld(game));
    Rack inferred;
    rack_set_dist_size_and_reset(&inferred, dist_size);
    if (alias_method_has_exchanged_racks(alias_method)) {
      Rack exchanged;
      rack_set_dist_size_and_reset(&exchanged, dist_size);
      if (alias_method_sample_exchange(alias_method, worker->judge_prng,
                                       &inferred, &exchanged)) {
        set_random_rack_after_exchange(game, other, &inferred, &exchanged);
        return;
      }
    } else if (alias_method_sample(alias_method, worker->judge_prng,
                                   &inferred)) {
      set_random_rack(game, other, &inferred);
      return;
    }
  }
  draw_to_full_rack(game, other);
}

// The index of a continuation's result in a worker's arrays.
static size_t rcr_cont_slot(const RcrShared *shared, const int judge,
                            const int play_idx, const int cont_idx) {
  return ((size_t)(judge * RCR_MAX_ARMS + play_idx) *
          (size_t)shared->num_conts) +
         (size_t)cont_idx;
}

// Plays each of the position's distinct plays out from the same
// continuations, for each judge: continuation c orders the bag from one
// seed for every play, and the random judge draws the opponent's rack from
// the unseen tiles by it as well, while the actual judge keeps the
// opponent's actual rack.
static void rcr_evaluate(RcrWorker *worker, RcrPosition *position,
                         const uint64_t pos_seed) {
  const RcrShared *shared = worker->shared;
  const int mover = game_get_player_on_turn_index(position->game);
  const int other = 1 - mover;
  int distinct[RCR_MAX_ARMS] = {0};
  for (int arm = 0; arm < shared->num_arms; arm++) {
    distinct[position->play_of_arm[arm]] = arm;
  }
  rcr_judge_infer(worker, position);
  for (int judge = 0; judge < shared->num_judges; judge++) {
    for (int cont_idx = 0; cont_idx < shared->num_conts; cont_idx++) {
      const uint64_t cont_seed = rcr_mix(pos_seed ^ (0x51ED27ULL + cont_idx));
      for (int play_idx = 0; play_idx < position->num_plays; play_idx++) {
        game_copy(worker->game, position->game);
        if (judge == RCR_JUDGE_RANDOM) {
          // The opponent's rack, as the mover sees it: drawn from the
          // unseen tiles, by the inference of its last play by default.
          rcr_draw_opponent(worker, worker->game, other, cont_seed);
        } else {
          game_seed(worker->game, cont_seed);
        }
        play_move(&position->chosen[distinct[play_idx]], worker->game, NULL);
        const size_t slot = rcr_cont_slot(shared, judge, play_idx, cont_idx);
        worker->cont_wins[slot] =
            rcr_play_out(worker, mover, cont_seed, &worker->cont_spreads[slot]);
      }
    }
    const double count = (double)shared->num_conts;
    for (int play_idx = 0; play_idx < position->num_plays; play_idx++) {
      double win_sum = 0.0;
      double spread_sum = 0.0;
      for (int cont_idx = 0; cont_idx < shared->num_conts; cont_idx++) {
        const size_t slot = rcr_cont_slot(shared, judge, play_idx, cont_idx);
        win_sum += worker->cont_wins[slot];
        spread_sum += worker->cont_spreads[slot];
      }
      position->win[judge][play_idx] = win_sum / count;
      position->spread[judge][play_idx] = spread_sum / count;
    }
    // B's result less A's, continuation by continuation.
    const int play_a = position->play_of_arm[0];
    const int play_b = position->play_of_arm[1];
    double win_sum = 0.0;
    double win_sum_sq = 0.0;
    double spread_sum = 0.0;
    double spread_sum_sq = 0.0;
    for (int cont_idx = 0; cont_idx < shared->num_conts; cont_idx++) {
      const size_t slot_a = rcr_cont_slot(shared, judge, play_a, cont_idx);
      const size_t slot_b = rcr_cont_slot(shared, judge, play_b, cont_idx);
      const double win_diff =
          worker->cont_wins[slot_b] - worker->cont_wins[slot_a];
      const double spread_diff =
          worker->cont_spreads[slot_b] - worker->cont_spreads[slot_a];
      win_sum += win_diff;
      win_sum_sq += win_diff * win_diff;
      spread_sum += spread_diff;
      spread_sum_sq += spread_diff * spread_diff;
    }
    const double win_var =
        (win_sum_sq - win_sum * win_sum / count) / (count - 1);
    const double spread_var =
        (spread_sum_sq - spread_sum * spread_sum / count) / (count - 1);
    position->win_diff_se[judge] = sqrt(fmax(win_var, 0.0) / count);
    position->spread_diff_se[judge] = sqrt(fmax(spread_var, 0.0) / count);
  }
}

// Arm second's result less arm first's in position, by judge: 0 where they
// chose the same play.
static double rcr_pair_diff(const RcrPosition *position, const int judge,
                            const int first, const int second,
                            const bool spread) {
  const int play_first = position->play_of_arm[first];
  const int play_second = position->play_of_arm[second];
  if (play_first == play_second) {
    return 0.0;
  }
  const double (*values)[RCR_MAX_ARMS] =
      spread ? position->spread : position->win;
  return values[judge][play_second] - values[judge][play_first];
}

// Prints position's line for the batch summaries (rcr_combine.py):
//   RCRP <index> <bag> <arms> <judges> then, for each arm,
//   <arm> <seconds> <inferred leaves> <win> <spread> for each judge, random
//   first, and its play with '_' for ' '
// a win and spread of nan where every arm chose the same play, so nothing
// was played out.
static void rcr_print_position(const RcrShared *shared,
                               const RcrPosition *position, const int pos_idx) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(sb, "RCRP %d %d %d %d", pos_idx,
                                      position->bag, shared->num_arms,
                                      shared->num_judges);
  for (int arm = 0; arm < shared->num_arms; arm++) {
    string_builder_add_formatted_string(
        sb, " %c %.3f %llu", 'A' + arm, position->seconds[arm],
        (unsigned long long)position->infer_leaves[arm]);
    for (int judge = 0; judge < shared->num_judges; judge++) {
      if (position->num_plays > 1) {
        const int play_idx = position->play_of_arm[arm];
        string_builder_add_formatted_string(sb, " %.6f %.4f",
                                            position->win[judge][play_idx],
                                            position->spread[judge][play_idx]);
      } else {
        string_builder_add_string(sb, " nan nan");
      }
    }
    char play[RCR_MOVE_STRING_SIZE];
    (void)snprintf(play, sizeof(play), "%s", position->chosen_string[arm]);
    for (int char_idx = 0; play[char_idx] != '\0'; char_idx++) {
      if (play[char_idx] == ' ') {
        play[char_idx] = '_';
      }
    }
    string_builder_add_formatted_string(sb, " %s", play);
  }
  printf("%s\n", string_builder_peek(sb));
  string_builder_destroy(sb);
}

static void *rcr_worker_run(void *data) {
  RcrWorker *worker = (RcrWorker *)data;
  RcrShared *shared = worker->shared;
  while (true) {
    const int local_idx = atomic_fetch_add(&shared->next_position, 1);
    if (local_idx >= shared->num_positions) {
      break;
    }
    RcrPosition *position = &shared->positions[local_idx];
    // The position's index in the generated set, which its seeds and output
    // use, so that a batch gives what the whole set gives for its positions.
    const int pos_idx = shared->first_index + local_idx;
    if (shared->only != NULL) {
      char *delimited = get_formatted_string(",%d,", pos_idx);
      const bool listed = has_substring(shared->only, delimited);
      free(delimited);
      if (!listed) {
        continue;
      }
    }
    const uint64_t pos_seed = rcr_mix(1000003ULL * (uint64_t)(pos_idx + 1));
    for (int arm = 0; arm < shared->num_arms && !shared->fixed_plays; arm++) {
      if (shared->choose_only >= 0 && arm != shared->choose_only) {
        continue;
      }
      game_copy(worker->game, position->game);
      // The opponent's rack is unknown to the arms, as at the command line.
      return_rack_to_bag(worker->game,
                         1 - game_get_player_on_turn_index(worker->game));
      const double start = ((double)ctimer_monotonic_ns() / 1e9);
      rcr_choose(worker, arm, pos_seed, position, &position->chosen[arm],
                 &position->infer_leaves[arm]);
      position->seconds[arm] = ((double)ctimer_monotonic_ns() / 1e9) - start;
      if (shared->show > 0) {
        char *table = sim_results_get_string(worker->game, worker->results[arm],
                                             shared->show, 1, -1, -1, NULL, 0,
                                             false, false, false, NULL);
        printf("RCR show pos %d method %c\n%s", pos_idx, 'A' + arm, table);
        free(table);
      }
      StringBuilder *sb = string_builder_create();
      string_builder_add_move(sb, game_get_board(position->game),
                              &position->chosen[arm],
                              game_get_ld(position->game), false);
      (void)snprintf(position->chosen_string[arm], RCR_MOVE_STRING_SIZE, "%s",
                     string_builder_peek(sb));
      string_builder_destroy(sb);
    }
    if (shared->choose_only >= 0) {
      const int arm = shared->choose_only;
      printf("RCR pos %d bag %d %c %s (%.2fs, %llu inferred leaves)\n", pos_idx,
             position->bag, 'A' + arm, position->chosen_string[arm],
             position->seconds[arm],
             (unsigned long long)position->infer_leaves[arm]);
      (void)fflush(stdout);
      continue;
    }
    position->num_plays = 0;
    for (int arm = 0; arm < shared->num_arms; arm++) {
      position->play_of_arm[arm] = -1;
      for (int earlier = 0; earlier < arm; earlier++) {
        if (compare_moves_without_equity(&position->chosen[earlier],
                                         &position->chosen[arm], true) == -1) {
          position->play_of_arm[arm] = position->play_of_arm[earlier];
          break;
        }
      }
      if (position->play_of_arm[arm] < 0) {
        position->play_of_arm[arm] = position->num_plays++;
      }
    }
    for (int judge = 0; judge < RCR_NUM_JUDGES; judge++) {
      position->win_diff_se[judge] = 0.0;
      position->spread_diff_se[judge] = 0.0;
    }
    if (position->num_plays > 1) {
      rcr_evaluate(worker, position, pos_seed);
    }
    StringBuilder *sb = string_builder_create();
    string_builder_add_formatted_string(sb, "RCR pos %d bag %d", pos_idx,
                                        position->bag);
    for (int arm = 0; arm < shared->num_arms; arm++) {
      string_builder_add_formatted_string(
          sb, " %c %s (%.2fs, %llu inferred)", 'A' + arm,
          position->chosen_string[arm], position->seconds[arm],
          (unsigned long long)position->infer_leaves[arm]);
    }
    for (int judge = 0; judge < shared->num_judges; judge++) {
      string_builder_add_formatted_string(
          sb, " | %s B-A win %+.4f (%.4f) spread %+.2f (%.2f)",
          judge == RCR_JUDGE_RANDOM ? "random rack" : "actual rack",
          rcr_pair_diff(position, judge, 0, 1, false),
          position->win_diff_se[judge],
          rcr_pair_diff(position, judge, 0, 1, true),
          position->spread_diff_se[judge]);
    }
    printf("%s\n", string_builder_peek(sb));
    string_builder_destroy(sb);
    rcr_print_position(shared, position, pos_idx);
    (void)fflush(stdout);
  }
  return NULL;
}

// The play text names for the player on turn in game, or dies.
static void rcr_read_play(const Game *game, const char *text,
                          ErrorStack *error_stack, Move *out) {
  ValidatedMoves *vms =
      validated_moves_create(game, game_get_player_on_turn_index(game), text,
                             false, true, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("RLAMC continuation regret: cannot read play '%s'", text);
  }
  move_copy(out, validated_moves_get_move(vms, 0));
  validated_moves_destroy(vms);
}

// Positions from RCR_POS_FILE, one a line of tab-separated fields: a GCG
// path, the turn to go to, and a play for each arm (in the addmoves
// notation). last_play, if not empty, is the opponent's play just before
// the turn, which the judge's inference reads.
static int rcr_load_positions(Config *config, const char *path,
                              const char *last_play, const int num_arms,
                              RcrPosition *positions, const int max_positions) {
  FILE *file = fopen_or_die(path, "r");
  char line[2048];
  int made = 0;
  ErrorStack *error_stack = error_stack_create();
  while (made < max_positions && fgets(line, sizeof(line), file) != NULL) {
    line[strcspn(line, "\r\n")] = '\0';
    char *fields[2 + RCR_MAX_ARMS] = {NULL};
    int num_fields = 0;
    char *rest = line;
    while (num_fields < 2 + num_arms) {
      fields[num_fields++] = rest;
      char *tab = strchr(rest, '\t');
      if (tab == NULL) {
        break;
      }
      *tab = '\0';
      rest = tab + 1;
    }
    if (num_fields < 2 + num_arms || num_fields < 2) {
      continue;
    }
    char *load = get_formatted_string("load %s", fields[0]);
    load_and_exec_config_or_die(config, load);
    free(load);
    const int turn = string_to_int(fields[1], error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_print_and_reset(error_stack);
      log_fatal("RLAMC continuation regret: bad turn '%s' in %s", fields[1],
                path);
    }
    RcrPosition *position = &positions[made];
    memset(position, 0, sizeof(*position));
    position->has_last = last_play[0] != '\0' && turn > 0;
    if (position->has_last) {
      char *go_before = get_formatted_string("goto %d", turn - 1);
      load_and_exec_config_or_die(config, go_before);
      free(go_before);
      position->prev_game = game_duplicate(config_get_game(config));
      rcr_read_play(position->prev_game, last_play, error_stack,
                    &position->last_move);
    } else {
      position->prev_game = NULL;
    }
    char *go = get_formatted_string("goto %d", turn);
    load_and_exec_config_or_die(config, go);
    free(go);
    Game *game = game_duplicate(config_get_game(config));
    for (int arm = 0; arm < num_arms; arm++) {
      rcr_read_play(game, fields[2 + arm], error_stack, &position->chosen[arm]);
      StringBuilder *sb = string_builder_create();
      string_builder_add_move(sb, game_get_board(game), &position->chosen[arm],
                              game_get_ld(game), false);
      (void)snprintf(position->chosen_string[arm], RCR_MOVE_STRING_SIZE, "%s",
                     string_builder_peek(sb));
      string_builder_destroy(sb);
    }
    position->game = game;
    // The real bag: a GCG position may not know the opponent's rack.
    position->bag = game_get_real_bag_size(game);
    made++;
  }
  error_stack_destroy(error_stack);
  fclose_or_die(file);
  return made;
}

// Positions from games of top static equity plays, each stopped once the bag
// holds at most a target that varies between min_bag and max_bag. Each
// keeps the position before the opponent's last play, and that play.
static int rcr_make_positions(const Game *base, RcrPosition *positions,
                              const int num_positions, const int min_bag,
                              const int max_bag, const uint64_t first_game) {
  MoveList *move_list = move_list_create(1);
  int made = 0;
  for (uint64_t game_idx = first_game + 1; made < num_positions; game_idx++) {
    Game *game = game_duplicate(base);
    game_reset(game);
    game_seed(game, 7919ULL * game_idx + 17);
    draw_starting_racks(game);
    Game *prev_game = game_duplicate(game);
    Move last_move;
    bool has_last = false;
    const int bag_target =
        min_bag + (int)(rcr_mix(game_idx) % (uint64_t)(max_bag - min_bag + 1));
    bool usable = true;
    while (usable && bag_get_letters(game_get_bag(game)) > bag_target) {
      game_copy(prev_game, game);
      move_copy(&last_move, get_top_equity_move(game, move_list));
      play_move(&last_move, game, NULL);
      has_last = true;
      usable = !game_over(game);
    }
    const int bag = bag_get_letters(game_get_bag(game));
    if (!usable || bag < min_bag) {
      game_destroy(prev_game);
      game_destroy(game);
      continue;
    }
    positions[made].game = game;
    positions[made].prev_game = prev_game;
    positions[made].last_move = last_move;
    positions[made].has_last = has_last;
    positions[made].bag = bag;
    made++;
  }
  move_list_destroy(move_list);
  return made;
}

// A config of settings, which infers with_inference unless settings say
// otherwise, as an arm's may (for example "-sinfer false").
static Config *rcr_config(const char *lexicon, const char *settings,
                          const bool with_inference) {
  const char *sinfer = "";
  if (!has_substring(settings, "-sinfer ")) {
    sinfer = with_inference ? "-sinfer true" : "-sinfer false";
  }
  char *full = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -savesettings false -autosave false -hr false %s %s %s",
      lexicon, sinfer, rcr_tables(), settings);
  Config *config = rcr_cli_config(full);
  free(full);
  // Without options: EMPTY_CGP names CSW21, which would replace the lexicon.
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return config;
}

static void rcr_mean_se(const double *values, const int count, double *mean,
                        double *se) {
  double sum = 0.0;
  double sum_sq = 0.0;
  for (int value_idx = 0; value_idx < count; value_idx++) {
    sum += values[value_idx];
    sum_sq += values[value_idx] * values[value_idx];
  }
  *mean = count > 0 ? sum / count : 0.0;
  const double var = count > 1 ? (sum_sq - sum * (*mean)) / (count - 1) : 0.0;
  *se = count > 0 ? sqrt(fmax(var, 0.0) / count) : 0.0;
}

// Prints every pair of arms' regret over the positions in shared, by judge:
// the later arm's result less the earlier's, in win% and spread, with
// standard errors and 95% intervals, and the positions where they differ.
static void rcr_print_pairs(const RcrShared *shared, const int *counted,
                            const int num_counted) {
  double *win_diffs = malloc_or_die(sizeof(double) * (num_counted + 1));
  double *spread_diffs = malloc_or_die(sizeof(double) * (num_counted + 1));
  for (int judge = 0; judge < shared->num_judges; judge++) {
    for (int first = 0; first < shared->num_arms; first++) {
      for (int second = first + 1; second < shared->num_arms; second++) {
        int differ = 0;
        for (int counted_idx = 0; counted_idx < num_counted; counted_idx++) {
          const RcrPosition *position =
              &shared->positions[counted[counted_idx]];
          win_diffs[counted_idx] =
              100.0 * rcr_pair_diff(position, judge, first, second, false);
          spread_diffs[counted_idx] =
              rcr_pair_diff(position, judge, first, second, true);
          differ +=
              position->play_of_arm[first] != position->play_of_arm[second] ? 1
                                                                            : 0;
        }
        double win_mean;
        double win_se;
        double spread_mean;
        double spread_se;
        rcr_mean_se(win_diffs, num_counted, &win_mean, &win_se);
        rcr_mean_se(spread_diffs, num_counted, &spread_mean, &spread_se);
        printf("RCR pair %c - %c (%s rack): %d of %d differ; win%% %+.3f "
               "(SE %.3f, 95%% %+.3f to %+.3f), spread %+.3f (SE %.3f, 95%% "
               "%+.3f to %+.3f)\n",
               'A' + second, 'A' + first,
               judge == RCR_JUDGE_RANDOM ? "random" : "actual", differ,
               num_counted, win_mean, win_se, win_mean - 1.96 * win_se,
               win_mean + 1.96 * win_se, spread_mean, spread_se,
               spread_mean - 1.96 * spread_se, spread_mean + 1.96 * spread_se);
      }
    }
  }
  free(win_diffs);
  free(spread_diffs);
}

// On demand (rlamcpeg): the pre-endgame rule's value of each of the top
// RPEG_TOP plays by static equity (default 20), and its choice, at the
// position the CLI commands in RPEG_CMDS leave, separated by '|' (the first
// creates the config), with the RLAMC options RPEG_RLAMC (default
// -rlamcpeg true).
void test_rlamc_peg_values(void) {
  const char *commands = rcr_env_string("RPEG_CMDS", "");
  const int top = rcr_env_int("RPEG_TOP", 20);
  char *copy = string_duplicate(commands);
  Config *config = NULL;
  char *rest = copy;
  while (rest != NULL && rest[0] != '\0') {
    char *bar = strchr(rest, '|');
    if (bar != NULL) {
      *bar = '\0';
    }
    if (config == NULL) {
      // The command line program's defaults, as the other harnesses use.
      config = rcr_cli_config(rest);
    } else {
      load_and_exec_config_or_die(config, rest);
    }
    if (config_get_game(config) != NULL) {
      const Game *state = config_get_game(config);
      printf(
          "RPEG after '%s': bag %d, on turn %d, racks %d and %d\n", rest,
          game_get_real_bag_size(state), game_get_player_on_turn_index(state),
          rack_get_total_letters(player_get_rack(game_get_player(state, 0))),
          rack_get_total_letters(player_get_rack(game_get_player(state, 1))));
    }
    rest = bar != NULL ? bar + 1 : NULL;
  }
  free(copy);
  if (config == NULL || config_get_game(config) == NULL) {
    log_fatal("rlamcpeg: RPEG_CMDS must set up a game");
  }
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  RlamcArgs args;
  args = rlamc_test_args_of(rcr_env_string("RPEG_RLAMC", "-rlamcpeg true"));
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("rlamcpeg: bad setup");
  }
  error_stack_destroy(error_stack);
  Game *game = config_get_game(config);
  // A position from a GCG may not know the other rack; the rule's values
  // depend only on the tiles the player on turn can't see.
  draw_to_full_rack(game, 1 - game_get_player_on_turn_index(game));
  const RlamcEval eval = {
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = config_get_utility_w_winpct(config),
      .utility_w_spread = config_get_utility_w_spread(config),
      .utility_spread_scale = config_get_utility_spread_scale(config),
      .finish_endgame = true,
  };
  CrossSetCache *cross_set_cache = cross_set_cache_create(16);
  RlamcWorker *worker = rlamc_worker_create(game, cross_set_cache);
  rlamc_worker_reset(worker, 1);
  MoveList *list = move_list_create(top);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(list);
  for (int play_idx = 0; play_idx < move_list_get_count(list); play_idx++) {
    const Move *play = move_list_get_move(list, play_idx);
    const double value = rlamc_pre_endgame_value(worker, &eval, game, play);
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(game), play, game_get_ld(game),
                            false);
    const bool is_pass = move_get_type(play) == GAME_EVENT_PASS;
    printf("RPEG %2d %-20s tiles %d score %3d equity %7.2f value %.4f\n",
           play_idx + 1, string_builder_peek(sb),
           is_pass ? 0 : move_get_tiles_played(play),
           equity_to_int(move_get_score(play)),
           is_pass ? 0.0 : equity_to_double(move_get_equity(play)), value);
    string_builder_destroy(sb);
  }
  const Move *chosen = rlamc_pre_endgame_play(worker, &args, &eval, game, -1);
  if (chosen != NULL) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(game), chosen, game_get_ld(game),
                            false);
    printf("RPEG chosen %s\n", string_builder_peek(sb));
    string_builder_destroy(sb);
  }
  move_list_destroy(list);
  rlamc_worker_destroy(worker);
  cross_set_cache_destroy(cross_set_cache);
  config_destroy(config);
}

void test_rlamc_cr(void) {
  log_set_level(LOG_FATAL);
  const int num_positions = rcr_env_int("RCR_POSITIONS", 200);
  const int skip = rcr_env_int("RCR_SKIP", 0);
  const int min_bag = rcr_env_int("RCR_MIN_BAG", 1);
  const int max_bag = rcr_env_int("RCR_MAX_BAG", 20);
  int num_threads = rcr_env_int("RCR_THREADS", 10);
  if (num_threads < 1) {
    num_threads = 1;
  }
  if (num_threads > RCR_MAX_THREADS) {
    num_threads = RCR_MAX_THREADS;
  }
  const char *lexicon = rcr_env_string("RCR_LEX", "CSW21");
  const char *base = rcr_env_string(
      "RCR_BASE",
      "-plies 2 -numplays 10 -scond none -tlim 0 -minplayiterations 10");
  const bool arms_infer = rcr_env_int("RCR_SINFER", 1) != 0;
  const char *method_settings[RCR_NUM_METHODS] = {
      rcr_env_string("RCR_A", "-it 1000"),
      rcr_env_string("RCR_B", "-it 1000 -rlamc true"),
      rcr_env_string("RCR_C", ""),
      rcr_env_string("RCR_D", ""),
      rcr_env_string("RCR_CONT",
                     "-plies 2 -numplays 8 -it 300 -scond none "
                     "-tlim 0 -minplayiterations 10 -sbagcycle false"),
  };

  RcrShared shared;
  memset(&shared, 0, sizeof(shared));
  // C and D are arms when set and not empty.
  shared.num_arms = 2;
  if (method_settings[2][0] != '\0') {
    shared.num_arms = method_settings[3][0] != '\0' ? 4 : 3;
  }
  shared.num_judges = rcr_env_int("RCR_ACTUAL_RACK", 0) != 0 ? 2 : 1;
  shared.judge_infers = rcr_env_int("RCR_JUDGE_INFER", 1) != 0;
  shared.num_threads = num_threads;
  shared.num_conts = rcr_env_int("RCR_CONTS", 32);
  shared.eg_plies = rcr_env_int("RCR_EG_PLIES", 4);
  shared.peg_bag = rcr_env_int("RCR_PEG_BAG", 0);
  shared.peg_nested = rcr_env_int("RCR_PEG_NESTED", 1) != 0;
  shared.peg_top = rcr_env_int("RCR_PEG_TOP", 0);
  Config *configs[RCR_NUM_METHODS] = {NULL};
  for (int method = 0; method < RCR_NUM_METHODS; method++) {
    if (method != RCR_METHOD_CONT && method >= shared.num_arms) {
      continue;
    }
    // The continuation engine plays games with no history to infer from.
    char *settings =
        method == RCR_METHOD_CONT
            ? string_duplicate(method_settings[method])
            : get_formatted_string("%s %s", base, method_settings[method]);
    configs[method] =
        rcr_config(lexicon, settings, arms_infer && method != RCR_METHOD_CONT);
    free(settings);
    thread_control_set_status(config_get_thread_control(configs[method]),
                              THREAD_CONTROL_STATUS_STARTED);
    config_fill_sim_args(configs[method], NULL, NULL, NULL, NULL,
                         &shared.base_args[method]);
    shared.num_plays[method] = shared.base_args[method].num_plays;
  }
  shared.tt = transposition_table_create(RCR_TT_FRACTION);
  const char *pos_file = rcr_env_string("RCR_POS_FILE", "");
  shared.fixed_plays = pos_file[0] != '\0';
  if (shared.fixed_plays) {
    shared.first_index = 0;
    shared.positions = calloc_or_die(num_positions, sizeof(RcrPosition));
    shared.num_positions = rcr_load_positions(
        configs[RCR_METHOD_CONT], pos_file, rcr_env_string("RCR_LAST_MOVE", ""),
        shared.num_arms, shared.positions, num_positions);
  } else {
    // The first skip positions of the set are made and dropped, so that
    // batches of one set can be run apart (RCR_SKIP).
    RcrPosition *generated =
        calloc_or_die(skip + num_positions, sizeof(RcrPosition));
    const int num_generated = rcr_make_positions(
        config_get_game(configs[RCR_METHOD_A]), generated, skip + num_positions,
        min_bag, max_bag, (uint64_t)rcr_env_int("RCR_FIRST_GAME", 0));
    for (int pos_idx = 0; pos_idx < skip; pos_idx++) {
      game_destroy(generated[pos_idx].game);
      game_destroy(generated[pos_idx].prev_game);
    }
    shared.first_index = skip;
    shared.num_positions = num_generated - skip;
    shared.positions = calloc_or_die(num_positions, sizeof(RcrPosition));
    memcpy(shared.positions, generated + skip,
           sizeof(RcrPosition) * shared.num_positions);
    free(generated);
  }
  if (shared.fixed_plays && shared.num_judges > 1) {
    log_fatal("RLAMC continuation regret: RCR_ACTUAL_RACK needs generated "
              "positions; a GCG position may not know the opponent's rack");
  }
  if (shared.num_positions <= 0) {
    log_fatal(
        "RLAMC continuation regret: no positions (RCR_POS_FILE lines need "
        "a GCG path, a turn and a play for each arm, tab-separated)");
  }
  const char *only = rcr_env_string("RCR_ONLY", "");
  shared.only = only[0] != '\0' ? get_formatted_string(",%s,", only) : NULL;
  shared.show = rcr_env_int("RCR_SHOW", 0);
  const char *choose = rcr_env_string("RCR_CHOOSE", "");
  shared.choose_only = -1;
  if (choose[0] != '\0') {
    if (choose[0] < 'A' || choose[0] >= 'A' + shared.num_arms ||
        choose[1] != '\0') {
      log_fatal("RLAMC continuation regret: RCR_CHOOSE names an arm, A to "
                "%c, not %s",
                'A' + shared.num_arms - 1, choose);
    }
    shared.choose_only = choose[0] - 'A';
    // The plays of RCR_POS_FILE are the file's: no arm chooses there.
    if (shared.fixed_plays) {
      log_fatal("RLAMC continuation regret: RCR_CHOOSE times an arm's "
                "choices, and with RCR_POS_FILE no arm chooses");
    }
  }
  // The judge's inference reuses arm A's inference settings, which a sim
  // without inference leaves unset. With RCR_CHOOSE nothing is judged.
  if (shared.choose_only < 0 && shared.judge_infers &&
      !shared.base_args[RCR_METHOD_A].use_inference) {
    log_fatal("RLAMC continuation regret: RCR_JUDGE_INFER needs the arms to "
              "infer; set RCR_JUDGE_INFER=0 with RCR_SINFER=0 or -sinfer "
              "false");
  }
  if (rcr_env_int("RCR_DUMP", 0) != 0) {
    for (int local_idx = 0; local_idx < shared.num_positions; local_idx++) {
      const RcrPosition *position = &shared.positions[local_idx];
      Game *copy = game_duplicate(position->game);
      const int other = 1 - game_get_player_on_turn_index(copy);
      // The opponent's last play and actual rack, then the position as the
      // player on turn sees it.
      StringBuilder *sb = string_builder_create();
      if (position->has_last) {
        string_builder_add_move(sb, game_get_board(position->prev_game),
                                &position->last_move, game_get_ld(copy), false);
      } else {
        string_builder_add_string(sb, "none");
      }
      string_builder_add_string(sb, " | ");
      string_builder_add_rack(sb, player_get_rack(game_get_player(copy, other)),
                              game_get_ld(copy), false);
      return_rack_to_bag(copy, other);
      char *cgp = game_get_cgp(copy, true);
      printf("RCR cgp %d bag %d last %s | %s\n", shared.first_index + local_idx,
             position->bag, string_builder_peek(sb), cgp);
      string_builder_destroy(sb);
      free(cgp);
      game_destroy(copy);
    }
  }
  atomic_init(&shared.next_position, 0);
  // Positions from RCR_POS_FILE ignore the skip and the bag range.
  char *source = shared.fixed_plays
                     ? get_formatted_string("from %s", pos_file)
                     : get_formatted_string("from %d, bag %d to %d", skip,
                                            min_bag, max_bag);
  // Inference as each arm ends up with it (an arm's own -sinfer overrides
  // RCR_SINFER), and the random-rack judge's, where a position's last play
  // is known (not at turn 0 or after a pass). With RCR_POS_FILE no arm
  // chooses, and without RCR_LAST_MOVE nothing infers; with RCR_CHOOSE
  // nothing is judged.
  const bool no_last_play =
      shared.fixed_plays && rcr_env_string("RCR_LAST_MOVE", "")[0] == '\0';
  StringBuilder *inference = string_builder_create();
  for (int arm = 0; arm < shared.num_arms; arm++) {
    const char *state = "off";
    if (shared.fixed_plays ||
        (shared.choose_only >= 0 && arm != shared.choose_only)) {
      state = "not run";
    } else if (shared.base_args[arm].use_inference) {
      state = "on";
    }
    string_builder_add_formatted_string(inference, "%s%c %s",
                                        arm > 0 ? ", " : "", 'A' + arm, state);
  }
  const char *judge_state = "off";
  if (shared.choose_only >= 0) {
    judge_state = "not run";
  } else if (shared.judge_infers && !no_last_play) {
    judge_state = "on";
  }
  string_builder_add_formatted_string(inference, ", random-rack judge %s",
                                      judge_state);
  printf("RCR: %d positions %s, %d continuations, %d threads, %d arms, "
         "inference: %s; judges: random rack%s\n"
         "RCR base: %s\n",
         shared.num_positions, source, shared.num_conts, num_threads,
         shared.num_arms, string_builder_peek(inference),
         shared.num_judges > 1 ? ", actual rack" : "", base);
  string_builder_destroy(inference);
  free(source);
  for (int arm = 0; arm < shared.num_arms; arm++) {
    printf("RCR %c: %s\n", 'A' + arm, method_settings[arm]);
  }
  printf("RCR cont: %s\n", method_settings[RCR_METHOD_CONT]);
  (void)fflush(stdout);
  rlamc_totals_reset();

  const LetterDistribution *ld =
      game_get_ld(config_get_game(configs[RCR_METHOD_A]));
  RcrWorker *workers = calloc_or_die(num_threads, sizeof(RcrWorker));
  cpthread_t *threads = malloc_or_die(sizeof(cpthread_t) * num_threads);
  const size_t cont_values =
      (size_t)RCR_NUM_JUDGES * RCR_MAX_ARMS * (size_t)shared.num_conts;
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    RcrWorker *worker = &workers[worker_idx];
    worker->shared = &shared;
    worker->worker_idx = worker_idx;
    worker->game = game_duplicate(shared.positions[0].game);
    for (int method = 0; method < RCR_NUM_METHODS; method++) {
      if (configs[method] == NULL) {
        continue;
      }
      worker->lists[method] = move_list_create(shared.num_plays[method]);
      worker->ctxs[method] = NULL;
      worker->results[method] = sim_results_create(0.0);
    }
    worker->inference_results = inference_results_create(NULL);
    rack_set_dist_size_and_reset(&worker->target_played_tiles, ld_get_size(ld));
    rack_set_dist_size_and_reset(&worker->target_known_rack, ld_get_size(ld));
    rack_set_dist_size_and_reset(&worker->nontarget_known_rack,
                                 ld_get_size(ld));
    worker->cont_wins = malloc_or_die(sizeof(double) * (cont_values + 1));
    worker->cont_spreads = malloc_or_die(sizeof(double) * (cont_values + 1));
    worker->solver = autoplay_solver_ctx_create();
    autoplay_solver_settings_set_defaults(&worker->solver_settings);
    worker->solver_settings.endgame_plies = shared.eg_plies;
    worker->solver_settings.peg_max_bag = shared.peg_bag;
    worker->solver_settings.peg_nested = shared.peg_nested;
    if (shared.peg_top >= 2) {
      int stage_count = 0;
      for (int top_k = shared.peg_top;
           top_k >= 2 && stage_count < AUTOPLAY_SOLVER_MAX_PEG_STAGES;
           top_k /= 2) {
        worker->solver_settings.peg_stage_top_k[stage_count++] = top_k;
      }
      worker->solver_settings.peg_num_stages = stage_count;
    }
    worker->error_stack = error_stack_create();
    worker->judge_infer_ctx = NULL;
    worker->judge_inference = inference_results_create(NULL);
    worker->judge_prng = prng_create(1);
    cpthread_create(&threads[worker_idx], rcr_worker_run, worker);
  }
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    cpthread_join(threads[worker_idx]);
  }

  // The positions that ran: all of them, or RCR_ONLY's.
  int *counted = malloc_or_die(sizeof(int) * (shared.num_positions + 1));
  int num_counted = 0;
  for (int local_idx = 0; local_idx < shared.num_positions; local_idx++) {
    bool listed = true;
    if (shared.only != NULL) {
      char *delimited =
          get_formatted_string(",%d,", shared.first_index + local_idx);
      listed = has_substring(shared.only, delimited);
      free(delimited);
    }
    if (listed) {
      counted[num_counted++] = local_idx;
    }
  }

  if (shared.choose_only >= 0) {
    // A hash of the choices, by position, so that two builds' choices
    // compare at a glance.
    uint64_t hash = 0;
    double total_seconds = 0.0;
    for (int counted_idx = 0; counted_idx < num_counted; counted_idx++) {
      const int local_idx = counted[counted_idx];
      const RcrPosition *position = &shared.positions[local_idx];
      const char *chosen = position->chosen_string[shared.choose_only];
      uint64_t value = (uint64_t)shared.first_index + (uint64_t)local_idx;
      for (int char_idx = 0; chosen[char_idx] != '\0'; char_idx++) {
        value = rcr_mix(value ^ (uint64_t)(unsigned char)chosen[char_idx]);
      }
      hash = rcr_mix(hash ^ value);
      total_seconds += position->seconds[shared.choose_only];
    }
    const RlamcTotals choose_totals = rlamc_get_totals();
    printf("RCR choose summary: %d positions, hash %016llx, %.3f s per "
           "choice, RLAMC searches %llu, samples %llu, decision hits %llu, "
           "finishes %llu, finish hits %llu, static rollouts %llu, rollout "
           "hits %llu\n",
           num_counted, (unsigned long long)hash,
           num_counted > 0 ? total_seconds / num_counted : 0.0,
           (unsigned long long)choose_totals.searches,
           (unsigned long long)choose_totals.samples,
           (unsigned long long)choose_totals.decision_hits,
           (unsigned long long)choose_totals.finishes,
           (unsigned long long)choose_totals.finish_hits,
           (unsigned long long)choose_totals.static_rollouts,
           (unsigned long long)choose_totals.rollout_hits);
    (void)fflush(stdout);
  } else {
    int all_agree = 0;
    printf("RCR summary: %d positions\n", num_counted);
    for (int arm = 0; arm < shared.num_arms; arm++) {
      double seconds = 0.0;
      for (int counted_idx = 0; counted_idx < num_counted; counted_idx++) {
        seconds += shared.positions[counted[counted_idx]].seconds[arm];
      }
      printf("RCR %c seconds per choice: %.3f\n", 'A' + arm,
             num_counted > 0 ? seconds / num_counted : 0.0);
    }
    for (int counted_idx = 0; counted_idx < num_counted; counted_idx++) {
      all_agree +=
          shared.positions[counted[counted_idx]].num_plays == 1 ? 1 : 0;
    }
    printf("RCR every arm agrees at %d of %d positions\n", all_agree,
           num_counted);
    rcr_print_pairs(&shared, counted, num_counted);
    const RlamcTotals totals = rlamc_get_totals();
    printf("RCR RLAMC searches %llu, samples %llu, candidates %.2f each, "
           "switched %.1f%%\n",
           (unsigned long long)totals.searches,
           (unsigned long long)totals.samples,
           totals.searches > 0
               ? (double)totals.candidates / (double)totals.searches
               : 0.0,
           totals.searches > 0
               ? 100.0 * (double)totals.switched / (double)totals.searches
               : 0.0);
    (void)fflush(stdout);
  }

  free(counted);
  free(shared.only);
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    RcrWorker *worker = &workers[worker_idx];
    game_destroy(worker->game);
    for (int method = 0; method < RCR_NUM_METHODS; method++) {
      if (configs[method] == NULL) {
        continue;
      }
      move_list_destroy(worker->lists[method]);
      sim_ctx_destroy(worker->ctxs[method]);
      sim_results_destroy(worker->results[method]);
    }
    inference_results_destroy(worker->inference_results);
    inference_results_destroy(worker->judge_inference);
    inference_ctx_destroy(worker->judge_infer_ctx);
    prng_destroy(worker->judge_prng);
    free(worker->cont_wins);
    free(worker->cont_spreads);
    autoplay_solver_ctx_destroy(worker->solver);
    error_stack_destroy(worker->error_stack);
  }
  free(workers);
  free(threads);
  for (int local_idx = 0; local_idx < shared.num_positions; local_idx++) {
    game_destroy(shared.positions[local_idx].game);
    game_destroy(shared.positions[local_idx].prev_game);
  }
  free(shared.positions);
  transposition_table_destroy(shared.tt);
  for (int method = 0; method < RCR_NUM_METHODS; method++) {
    config_destroy(configs[method]);
  }
}

// A fingerprint of a recursive sim's results, of cgp (a cgp command) with
// extra settings, which give its iterations, its totals in *totals_out if
// not NULL.
static uint64_t rlamc_test_sim_of(const int num_threads, const char *cgp,
                                  const char *extra, const char *rlamc,
                                  RlamcTotals *totals_out) {
  char *settings = get_formatted_string(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 5 -plies 3 -threads %d "
      "-minplayiterations 10 -scond none -tlim 0 -seed 42 -sinfer false "
      "-savesettings false -hr false %s %s",
      num_threads, extra, rlamc);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(config, cgp);
  load_and_exec_config_or_die(config, "gen");
  rlamc_totals_reset();
  load_and_exec_config_or_die(config, "sim");
  const RlamcTotals totals = rlamc_get_totals();
  const SimResults *sim_results = config_get_sim_results(config);
  uint64_t hash = FNV_64_OFFSET_BASIS;
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  assert(num_plays == 5);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    const double mean = simmed_play_get_exact_win_pct_mean(simmed_play);
    if (getenv("RLAMC_TEST_DEBUG")) {
      (void)fprintf(stderr, "NTD %d threads play %d mean %.17g n %llu\n",
                    num_threads, play_idx, mean,
                    (unsigned long long)stat_get_num_samples(
                        simmed_play_get_equity_stat(simmed_play)));
    }
    uint64_t bits;
    memcpy(&bits, &mean, sizeof(bits));
    hash = fnv64a_step(hash, bits);
    hash = fnv64a_step(
        hash, stat_get_num_samples(simmed_play_get_equity_stat(simmed_play)));
  }
  if (getenv("RLAMC_TEST_DEBUG")) {
    (void)fprintf(stderr,
                  "NTD %d threads searches %llu samples %llu switched %llu\n",
                  num_threads, (unsigned long long)totals.searches,
                  (unsigned long long)totals.samples,
                  (unsigned long long)totals.switched);
  }
  // The totals are not part of the fingerprint: with several threads, BAI
  // can take samples it then discards, whose searches count too.
  if (strings_equal(rlamc, "-rlamc false")) {
    assert(totals.searches == 0);
  } else {
    assert(totals.searches > 0);
    assert(totals.samples > 0);
  }
  if (totals_out) {
    *totals_out = totals;
  }
  config_destroy(config);
  return hash;
}

// The settings users run, -lamc true with -rlamc true, at 4 in the bag, where
// depth 1 rollouts finish the game and the finish, rollout and decision
// caches are in use: the same results at 1 and 4 threads, whose workers fill
// their caches differently, so a cache that returned a value other than the
// one it stands for would show.
static void test_rlamc_late_game_caches(void) {
  const char *cgp =
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24";
  const char *extra = "-lamc true -lamcpool 8 -lamcfinalstatic 2 -sfinish true "
                      "-iterations 300";
  // With the defaults (-rlamchorizon 5), depth 1 games end inside the horizon,
  // from rollouts the rollout cache holds; with -rlamchorizon 1 they finish,
  // from the finish cache.
  const char *const option_sets[] = {"-rlamc true",
                                     "-rlamc true -rlamchorizon 1"};
  for (int options_idx = 0; options_idx < 2; options_idx++) {
    RlamcTotals totals;
    const uint64_t one =
        rlamc_test_sim_of(1, cgp, extra, option_sets[options_idx], &totals);
    if (options_idx == 0) {
      assert(totals.static_rollouts > 0 && totals.rollout_hits > 0);
      assert(totals.decision_hits > 0);
    } else {
      assert(totals.finishes > 0 && totals.finish_hits > 0);
    }
    const uint64_t several =
        rlamc_test_sim_of(4, cgp, extra, option_sets[options_idx], NULL);
    assert(one == several);
  }
}

// A reused sim context must give what a fresh one gives: the LAMC and RLAMC
// state it carries is reset. The context is passed to the sim directly, since
// the CLI's sim command makes a new one each time. Before the sim compared,
// a sim of second (a cgp command) with the RLAMC options rlamc and the
// iterations given, the reused context sims another position, or the same
// position with another seed and spread weight. A sim of the same position
// shares the compared sim's depth 1 positions, so the decision cache would
// hand on decisions searched with the other seed, and the finish and rollout
// caches utilities scored with the other weight, but for their reset
// (rlamc_worker_reset). With inner, rlamc has two levels, whose inner level
// must be searched.
static void rlamc_test_reused_sim_ctx_with(const char *second,
                                           const char *rlamc,
                                           const int iterations,
                                           const bool inner) {
  char *settings = get_formatted_string(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all -numplays 5 "
      "-plies 3 -threads 4 -iterations %d -minplayiterations 10 -scond none "
      "-tlim 0 -seed 42 -sinfer false -savesettings false -hr false -lamc "
      "true -lamcpool 8 -lamcfinalstatic 2 -sfinish true %s",
      iterations, rlamc);
  const char *first = "cgp " JOSH2_CGP;
  // Per run, the position the context sims first and any settings it sims
  // it with; the first run's context is fresh.
  const char *const earlier_positions[RLAMC_TEST_REUSE_RUNS] = {NULL, first,
                                                                second};
  const char *const earlier_settings[RLAMC_TEST_REUSE_RUNS] = {
      NULL, NULL, "set -seed 7 -uspread 0"};
  uint64_t hashes[RLAMC_TEST_REUSE_RUNS];
  for (int run_idx = 0; run_idx < RLAMC_TEST_REUSE_RUNS; run_idx++) {
    Config *config = config_create_or_die(settings);
    ErrorStack *error_stack = error_stack_create();
    SimCtx *sim_ctx = NULL;
    SimResults *sim_results = config_get_sim_results(config);
    if (earlier_positions[run_idx] != NULL) {
      load_and_exec_config_or_die(config, earlier_positions[run_idx]);
      load_and_exec_config_or_die(config, "gen");
      if (earlier_settings[run_idx] != NULL) {
        load_and_exec_config_or_die(config, earlier_settings[run_idx]);
      }
      config_simulate(config, &sim_ctx, NULL, sim_results, NULL, 0,
                      error_stack);
      assert(error_stack_is_empty(error_stack));
      assert(sim_ctx != NULL);
      load_and_exec_config_or_die(config, "set -uspread 0.5");
    }
    load_and_exec_config_or_die(config, second);
    load_and_exec_config_or_die(config, "gen");
    // Every command advances the seed; all sims start from the same one.
    load_and_exec_config_or_die(config, "set -seed 42");
    rlamc_totals_reset();
    config_simulate(config, &sim_ctx, NULL, sim_results, NULL, 0, error_stack);
    assert(error_stack_is_empty(error_stack));
    if (run_idx == 0) {
      // The sim finds decisions and rollouts in its caches.
      const RlamcTotals totals = rlamc_get_totals();
      if (getenv("RLAMC_TEST_DEBUG")) {
        (void)fprintf(stderr,
                      "REUSE %s inner searches %llu decision hits %llu "
                      "rollouts %llu/%llu finishes %llu/%llu\n",
                      rlamc, (unsigned long long)totals.inner_searches,
                      (unsigned long long)totals.decision_hits,
                      (unsigned long long)totals.rollout_hits,
                      (unsigned long long)totals.static_rollouts,
                      (unsigned long long)totals.finish_hits,
                      (unsigned long long)totals.finishes);
      }
      assert(totals.decision_hits > 0);
      assert(totals.rollout_hits > 0);
      if (inner) {
        assert(totals.inner_searches > 0);
        assert(totals.finish_hits > 0);
      }
    }
    uint64_t hash = FNV_64_OFFSET_BASIS;
    const int num_plays = sim_results_get_number_of_plays(sim_results);
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      const SimmedPlay *simmed_play =
          sim_results_get_simmed_play(sim_results, play_idx);
      const double mean = simmed_play_get_exact_win_pct_mean(simmed_play);
      uint64_t bits;
      memcpy(&bits, &mean, sizeof(bits));
      hash = fnv64a_step(hash, bits);
      hash = fnv64a_step(
          hash, stat_get_num_samples(simmed_play_get_equity_stat(simmed_play)));
    }
    hashes[run_idx] = hash;
    sim_ctx_destroy(sim_ctx);
    error_stack_destroy(error_stack);
    config_destroy(config);
  }
  for (int run_idx = 1; run_idx < RLAMC_TEST_REUSE_RUNS; run_idx++) {
    assert(hashes[run_idx] == hashes[0]);
  }
  free(settings);
}

// A recursive sim of success_long_game.gcg after its first 19 events, where
// Josh (EGILNTX) answers Ather's J2 .UD and infers what Ather kept
// (-sinfer true), with rlamc's settings and num_threads threads: a
// fingerprint of its results, and its totals in *totals_out.
static uint64_t rlamc_test_inferring_sim_of(const int num_threads,
                                            const char *rlamc,
                                            RlamcTotals *totals_out) {
  char *settings = get_formatted_string(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 4 -plies 2 -threads %d -minplayiterations 6 -scond none "
      "-iterations 24 -tlim 0 -seed 42 -sinfer true -ima 20 -lamc false "
      "-rlamcpeg false -rlamchorizon 1 "
      "-savesettings false -hr false -rlamc true %s",
      num_threads, rlamc);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(config,
                              "load testdata/gcgs/success_long_game.gcg");
  load_and_exec_config_or_die(config, "goto 19");
  load_and_exec_config_or_die(config, "gen");
  rlamc_totals_reset();
  load_and_exec_config_or_die(config, "sim");
  *totals_out = rlamc_get_totals();
  const SimResults *sim_results = config_get_sim_results(config);
  uint64_t hash = FNV_64_OFFSET_BASIS;
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  assert(num_plays == 4);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    const double mean = simmed_play_get_exact_win_pct_mean(simmed_play);
    uint64_t bits;
    memcpy(&bits, &mean, sizeof(bits));
    hash = fnv64a_step(hash, bits);
  }
  config_destroy(config);
  return hash;
}

// -rlamcinfer: the searches of the sim's player on turn draw the opponent's
// rack from the sim's inference, the same on any number of threads; without
// it, none does.
static void test_rlamc_infer_other(void) {
  RlamcTotals totals;
  const uint64_t off =
      rlamc_test_inferring_sim_of(1, "-rlamcinfer false", &totals);
  assert(totals.searches > 0);
  assert(totals.inferred_draws == 0 && totals.inferred_fallbacks == 0);

  const uint64_t on =
      rlamc_test_inferring_sim_of(1, "-rlamcinfer true", &totals);
  assert(totals.inferred_draws > 0);
  // Most draws fit the unseen tiles.
  assert(totals.inferred_draws > totals.inferred_fallbacks);
  assert(on != off);

  RlamcTotals threaded_totals;
  const uint64_t threaded =
      rlamc_test_inferring_sim_of(3, "-rlamcinfer true", &threaded_totals);
  assert(threaded == on);
  assert(threaded_totals.inferred_draws > 0);
}

static void test_rlamc_reused_sim_ctx(void) {
  rlamc_test_reused_sim_ctx_with(
      "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
      "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
      "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21",
      "-rlamc true", 150, false);
  // Two levels: the inner level, a top-2 search at the reply of each depth 1
  // rollout, runs on a worker of its own (worker->inner), with its own sim
  // seed and decision, finish and rollout caches, which the reset must reach
  // too. Its decisions are cached and searched from seeds drawn from the
  // sim's. At this bag-6 position (RLAMC_TEST_BAG6_CGP's, under CSW21, the
  // lexicon of the context's other sims) the bag still holds tiles at most
  // inner searches, so their seeds matter, and stale inner state changes the
  // sim.
  rlamc_test_reused_sim_ctx_with(
      "cgp VIRGA2O3V3/4BARITONES2/2J4D3GO2/2UMMA1I2HAW2/2D1aL1AG1ON3/"
      "2Y1C3OHO4/4A3PEER3/4BARFI1YE3/4R3K2P3/4EXIT2QUIZ1/4r4WIT1OF/"
      "8LOSE1NU/9E1D1EN/13S1/15 ACEINRS/AEELNTT 326/382 0 -lex CSW21",
      "-rlamc true -rlamcdepth 2 -rlamcplies 0 -rlamcsearch lamc,topk -rlamck "
      "6,2 -rlamcsamples 4,2 -rlamchorizon 1",
      50, true);
}

// A fingerprint of the config's sim results: every play's exact win% and
// equity means and sample count.
static uint64_t rlamc_test_sim_results_hash(const Config *config) {
  const SimResults *sim_results = config_get_sim_results(config);
  uint64_t hash = FNV_64_OFFSET_BASIS;
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  assert(num_plays > 1);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    const double means[2] = {
        simmed_play_get_exact_win_pct_mean(simmed_play),
        stat_get_mean(simmed_play_get_equity_stat(simmed_play))};
    for (int mean_idx = 0; mean_idx < 2; mean_idx++) {
      uint64_t bits;
      memcpy(&bits, &means[mean_idx], sizeof(bits));
      hash = fnv64a_step(hash, bits);
    }
    hash = fnv64a_step(
        hash, stat_get_num_samples(simmed_play_get_equity_stat(simmed_play)));
  }
  return hash;
}

// A fingerprint of a recursive sim of cgp, whose bag is empty, with every
// play's exact win% and equity means and sample count.
static uint64_t rlamc_test_empty_bag_sim(const char *cgp, const char *rlamc) {
  char *settings = get_formatted_string(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 40 -plies 2 -threads 1 -iterations 1000 "
      "-minplayiterations 1 -scond none -tlim 0 -seed 7 -sinfer false "
      "-sfinish true -lamc false -savesettings false -hr false %s",
      rlamc);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(config, cgp);
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "sim");
  const uint64_t hash = rlamc_test_sim_results_hash(config);
  config_destroy(config);
  return hash;
}

// The recursive searches a sim of cgp makes with the RLAMC options rlamc.
static uint64_t rlamc_test_searches_of(const char *cgp, const char *rlamc) {
  rlamc_totals_reset();
  (void)rlamc_test_empty_bag_sim(cgp, rlamc);
  return rlamc_get_totals().searches;
}

// Once a rollout's bag holds RLAMC_LOW_BAG tiles or fewer, the first level
// searches every ply and the finish, whatever plies it names: at an empty bag
// a sim searching only ply 0 searches as often as one searching plies 0 to 2.
static void test_rlamc_low_bag(void) {
  const char *const cgp =
      "cgp 9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20";
  const uint64_t reply_only = rlamc_test_searches_of(
      cgp, "-rlamc true -rlamcplies 0 -rlamcsearch lamc");
  assert(reply_only > 0);
  assert(rlamc_test_searches_of(
             cgp, "-rlamc true -rlamcplies 2 -rlamcsearch lamc") == reply_only);
}

// Plays a game of top static plays from seed's racks until the bag holds 1
// or 2 tiles, in config's game; false if a play empties it from more.
static bool rlamc_test_play_to_small_bag(Config *config, const uint64_t seed) {
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  Game *game = config_get_game(config);
  game_seed(game, seed);
  draw_starting_racks(game);
  MoveList *move_list = move_list_create(1);
  while (bag_get_letters(game_get_bag(game)) > 2 && !game_over(game)) {
    play_move(get_top_equity_move(game, move_list), game, NULL);
  }
  move_list_destroy(move_list);
  const int bag = bag_get_letters(game_get_bag(game));
  return !game_over(game) && bag >= 1 && bag <= 2;
}

// The pre-endgame rule: it plays only when on, with 1 to RLAMC_PEG_BAG tiles
// in the bag, and only at a rollout's ply 0; it chooses one of the position's
// plays; and it never sees the other rack: dealing the unseen tiles
// differently between the bag and that rack changes neither the values nor
// the choice.
static void test_rlamc_pre_endgame_play(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  const RlamcEval eval = {
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = 1.0,
      .utility_w_spread = 0.5,
      .utility_spread_scale = 100.0,
      .finish_endgame = true,
  };
  RlamcArgs args;
  args = rlamc_test_args_of("-rlamc true");
  RlamcArgs off;
  off = rlamc_test_args_of("-rlamc true -rlamcpeg false");
  error_stack_destroy(error_stack);
  int tested = 0;
  for (uint64_t seed = 1; tested < 2 && seed < 50; seed++) {
    if (!rlamc_test_play_to_small_bag(config, seed)) {
      continue;
    }
    tested++;
    Game *game = config_get_game(config);
    CrossSetCache *cache = cross_set_cache_create(16);
    RlamcWorker *worker = rlamc_worker_create(game, cache);
    assert(rlamc_pre_endgame_play(worker, &off, &eval, game, -1) == NULL);
    assert(rlamc_pre_endgame_play(worker, &args, &eval, game, 1) == NULL);
    Move chosen;
    move_copy(&chosen, rlamc_pre_endgame_play(worker, &args, &eval, game, 0));
    MoveList *list = move_list_create(1024);
    const MoveGenArgs gen_args = {
        .game = game,
        .move_list = list,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_EQUITY,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&gen_args);
    move_list_sort_moves(list);
    const int count = move_list_get_count(list);
    // The chosen play, and the top 4 by static equity.
    int checked[5];
    int num_checked = 0;
    for (int play_idx = 0; play_idx < count; play_idx++) {
      if (play_idx < 4 ||
          compare_moves_without_equity(move_list_get_move(list, play_idx),
                                       &chosen, true) == -1) {
        checked[num_checked++] = play_idx;
      }
    }
    assert(num_checked == 4 || num_checked == 5);
    double values[5];
    for (int check_idx = 0; check_idx < num_checked; check_idx++) {
      values[check_idx] = rlamc_pre_endgame_value(
          worker, &eval, game, move_list_get_move(list, checked[check_idx]));
    }
    // Swap a tile of the bag with a different one of the other rack.
    const int other = 1 - game_get_player_on_turn_index(game);
    Rack *other_rack = player_get_rack(game_get_player(game, other));
    Bag *bag = game_get_bag(game);
    MachineLetter bag_tiles[2];
    const int bag_count = bag_peek_tiles(bag, bag_tiles);
    int swap_ml = -1;
    for (int ml = 0; ml < rack_get_dist_size(other_rack); ml++) {
      if (rack_get_letter(other_rack, ml) > 0 && ml != bag_tiles[0]) {
        swap_ml = ml;
        break;
      }
    }
    assert(swap_ml >= 0);
    rack_take_letter(other_rack, (MachineLetter)swap_ml);
    rack_add_letter(other_rack, bag_tiles[0]);
    bag_tiles[0] = (MachineLetter)swap_ml;
    bag_set_to_tiles(bag, bag_tiles, bag_count);
    for (int check_idx = 0; check_idx < num_checked; check_idx++) {
      assert(rlamc_pre_endgame_value(
                 worker, &eval, game,
                 move_list_get_move(list, checked[check_idx])) ==
             values[check_idx]);
    }
    // A fresh worker, so that the choice is made again, not cached.
    RlamcWorker *fresh = rlamc_worker_create(game, cache);
    assert(compare_moves_without_equity(
               rlamc_pre_endgame_play(fresh, &args, &eval, game, -1), &chosen,
               true) == -1);
    rlamc_worker_destroy(fresh);
    move_list_destroy(list);
    rlamc_worker_destroy(worker);
    cross_set_cache_destroy(cache);
  }
  assert(tested == 2);
  config_destroy(config);
}

// Check the choice against full playouts at a given spread in a greedy
// CSW21 game with one or two tiles left in the bag.
static bool rlamc_test_peg_picks_best(Config *config, const uint64_t seed,
                                      const int bag, const int spread) {
  const RlamcEval eval = {
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = 1.0,
      .utility_w_spread = 0.0,
      .utility_spread_scale = 100.0,
      .finish_endgame = true,
  };
  const RlamcArgs args = rlamc_test_args_of("-rlamc true");
  assert(rlamc_test_play_to_small_bag(config, seed));
  const Game *game = config_get_game(config);
  assert(bag_get_letters(game_get_bag(game)) == bag);
  const int mover = game_get_player_on_turn_index(game);
  player_set_score(game_get_player(game, 1 - mover), int_to_equity(300));
  player_set_score(game_get_player(game, mover), int_to_equity(300 + spread));
  CrossSetCache *cache = cross_set_cache_create(16);
  RlamcWorker *worker = rlamc_worker_create(game, cache);
  Move chosen;
  move_copy(&chosen, rlamc_pre_endgame_play(worker, &args, &eval, game, 0));
  MoveList *list = move_list_create(1024);
  // The tie check needs the rule's candidate order, including the pass
  // in the last slot even when the list reaches capacity.
  lamc_generate_plays(game, list, MOVE_SORT_EQUITY);
  lamc_keep_pass(list);
  double best = -INFINITY;
  double chosen_value = NAN;
  for (int play_idx = 0; play_idx < move_list_get_count(list); play_idx++) {
    const Move *play = move_list_get_move(list, play_idx);
    const double value = rlamc_pre_endgame_value(worker, &eval, game, play);
    best = fmax(best, value);
    if (compare_moves_without_equity(play, &chosen, true) == -1) {
      chosen_value = value;
    }
    // A full win also wins every screened scenario. The first full win
    // in static order wins the tie if it makes the finalist cut. In these
    // screened cases fewer than 48 perfect screen scores precede it.
    if (value == 1.0) {
      break;
    }
  }
  move_list_destroy(list);
  rlamc_worker_destroy(worker);
  cross_set_cache_destroy(cache);
  return chosen_value == best;
}

// The pre-endgame rule's choice is its own exact best where its screen used
// to miss it. With 1 tile in the bag it skips screening. A play
// has at most one scenario per unseen letter there, so the screen saw one
// and often left the best play out of its finalists (at the first two
// seeds it chose G2 ASEA at 37.5% over C11 (E)AU at 62.5%, and 12K ODIUM at
// 87.5% over 1N MI at 100%). With 2, its 48 finalists hold the best play at
// seed 315, which the 16 it had left out: it chose N8 (I)N at 44.4%, below
// all four bingos, 12G RECL(E)ANS at 97.2% the best.
static void test_rlamc_pre_endgame_play_finalists(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  const uint64_t bag_one_seeds[] = {70, 80, 107, 133};
  for (size_t seed_idx = 0;
       seed_idx < sizeof(bag_one_seeds) / sizeof(bag_one_seeds[0]);
       seed_idx++) {
    const uint64_t seed = bag_one_seeds[seed_idx];
    assert(
        rlamc_test_peg_picks_best(config, seed, 1, (int)(seed % 7) * 5 - 15));
  }
  assert(rlamc_test_peg_picks_best(config, 315, 2, -15));
  // Seed 8's third play wins the screen at +45 but only 8/9 of the full
  // weight. The 29th is the first to win every scenario.
  assert(rlamc_test_peg_picks_best(config, 8, 2, 45));
  config_destroy(config);
}

// Nigel Richards's position from cross-tables game 55430, turn 21: he holds
// AEELLNT, 53 ahead, with 7 tiles in the bag, so B6 ALLEE leaves 2 there.
// The second position is the same with one of the unseen tiles, an S, put
// on the board at O15, leaving 6 in the bag.
#define RLAMC_TEST_NIGEL_BOARD                                                 \
  "VIRGA2O3V3/4BARITONES2/2J4D3GO2/2UMMA1I2HAW2/2D1a2AG1ON3/2Y1C3OHO4/"        \
  "4A3PEER3/4BARFI1YE3/4R3K2P3/4EXIT2QUIZ1/4r4WIT1OF/8LOSE1NU/9E1D1EN/13S1/"
#define RLAMC_TEST_NIGEL_RACKS " AEELLNT/ 379/326 0 -lex NWL20"

// The recursive searches and a fingerprint of the results of a sim of cgp
// (a cgp command) over B6 ALLEE and B6 ANELE, which both leave 2 tiles in
// the bag of RLAMC_TEST_NIGEL_BOARD's position, with the RLAMC options.
static uint64_t rlamc_test_nigel_sim(const char *cgp, const char *rlamc,
                                     uint64_t *searches) {
  char *settings = get_formatted_string(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all -plies 3 "
      "-threads 1 -iterations 100 -minplayiterations 10 -scond none -tlim 0 "
      "-seed 42 -sinfer false -lamc false -savesettings false -hr false "
      "%s",
      rlamc);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(config, cgp);
  load_and_exec_config_or_die(config, "addmoves B6 ALLEE,B6 ANELE");
  rlamc_totals_reset();
  load_and_exec_config_or_die(config, "sim");
  *searches = rlamc_get_totals().searches;
  const SimResults *sim_results = config_get_sim_results(config);
  uint64_t hash = FNV_64_OFFSET_BASIS;
  for (int play_idx = 0;
       play_idx < sim_results_get_number_of_plays(sim_results); play_idx++) {
    const double mean = simmed_play_get_exact_win_pct_mean(
        sim_results_get_simmed_play(sim_results, play_idx));
    uint64_t bits;
    memcpy(&bits, &mean, sizeof(bits));
    hash = fnv64a_step(hash, bits);
  }
  config_destroy(config);
  return hash;
}

// The pre-endgame rule is on by default, but a sim uses it only when its
// bag holds RLAMC_PEG_MIN_ROOT_BAG tiles or more at the start. With 7 in
// the bag, where the reply to either play comes with 2 in the bag, the rule
// takes the place of some of the reply's searches, and -rlamcpeg false changes
// the results; with 6, it changes nothing.
static void test_rlamc_pre_endgame_root_bag(void) {
  const char *const cgps[2] = {
      "cgp " RLAMC_TEST_NIGEL_BOARD "15" RLAMC_TEST_NIGEL_RACKS,
      "cgp " RLAMC_TEST_NIGEL_BOARD "14S" RLAMC_TEST_NIGEL_RACKS};
  const char *const rlamc_options =
      "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 2 -rlamcsamples 1 "
      "-rlamchorizon 1 -rlamccache false";
  const char *const rlamc_options_off =
      "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 2 -rlamcsamples 1 "
      "-rlamchorizon 1 -rlamccache false -rlamcpeg false";
  for (int cgp_idx = 0; cgp_idx < 2; cgp_idx++) {
    uint64_t on_searches = 0;
    uint64_t off_searches = 0;
    const uint64_t on =
        rlamc_test_nigel_sim(cgps[cgp_idx], rlamc_options, &on_searches);
    const uint64_t off =
        rlamc_test_nigel_sim(cgps[cgp_idx], rlamc_options_off, &off_searches);
    if (cgp_idx == 0) {
      assert(on_searches < off_searches);
      assert(on != off);
    } else {
      assert(on_searches == off_searches);
      assert(on == off);
    }
  }
}

// With an empty bag, a depth 1 rollout that plays its horizon to the end of
// the game and one that goes straight to its finish play the same static
// plays, so they reach the same final spread and must score alike: an
// ended game's utility is its final spread, with no leftover leave.
static void test_rlamc_ended_rollout_scored_as_finish(void) {
  const char *const cgps[] = {
      "cgp 9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20",
      "cgp AIDER2U7/b1E1E2N1Z5/AWN1T2M1ATT3/LI1COBLE2OW3/OP2U2E2AA3/"
      "NE2CUSTARDS1Q1/ER1OH5I2U1/S2K2FOB1ERGOT/5HEXYLS2I1/4JIN6N1/"
      "2GOOP2NAIVEsT/1DIRE10/2GAY10/15/15 AEFILMR/DIV 371/412 0 -lex NWL20",
      "cgp GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/"
      "1E4N3c1BOK/1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/"
      "1S2N5S4/3PERJURY5/15/15/15 FV/AADIZ 442/388 0 -lex CSW21",
  };
  for (int cgp_idx = 0; cgp_idx < 3; cgp_idx++) {
    const uint64_t finished = rlamc_test_empty_bag_sim(
        cgps[cgp_idx], "-rlamc true -rlamcplies 1 -rlamcsearch lamc "
                       "-rlamchorizon 0 -rlamcfinish true");
    const uint64_t ended = rlamc_test_empty_bag_sim(
        cgps[cgp_idx], "-rlamc true -rlamcplies 1 -rlamcsearch lamc "
                       "-rlamchorizon 16 -rlamcfinish false");
    if (getenv("RLAMC_TEST_DEBUG")) {
      (void)fprintf(stderr, "ENDED %d %llx %llx\n", cgp_idx,
                    (unsigned long long)finished, (unsigned long long)ended);
    }
    assert(finished == ended);
  }
}

// Whether the options are refused.
static bool rlamc_test_options_rejected(const char *options) {
  Config *config = config_create_or_die("set -savesettings false -hr false");
  char *command = get_formatted_string("set %s", options);
  const bool rejected =
      get_config_exec_status(config, command) != ERROR_STATUS_SUCCESS;
  free(command);
  config_destroy(config);
  return rejected;
}

// An integer RLAMC option and its range.
typedef struct RlamcTestIntOption {
  const char *name;
  int min;
  int max;
} RlamcTestIntOption;

// The RLAMC options: -rlamc's default (off) and the settings' defaults; each
// integer option at both ends of its range, and past them; the switches and
// -rlamcsearch; -rlamc1 and -rlamc2, which default to -rlamc; values per
// level with -rlamcdepth, a level without its own taking the level before
// it's; and the spec -rlamc took until 12-02, and removed options,
// refused.
static void test_rlamc_options(void) {
  const RlamcArgs off = rlamc_test_args_of("");
  assert(!off.enabled && off.depth == 1);
  const RlamcArgs on = rlamc_test_args_of("-rlamc true");
  const RlamcSettings *level = &on.levels[0];
  assert(on.enabled && on.depth == 1);
  assert(level->last_ply == RLAMC_DEFAULT_LAST_PLY);
  assert(level->num_candidates == RLAMC_DEFAULT_CANDIDATES);
  assert(level->num_samples == RLAMC_DEFAULT_SAMPLES);
  assert(level->horizon_plies == RLAMC_DEFAULT_PLIES);
  assert(level->margin == RLAMC_DEFAULT_MARGIN);
  assert(level->decision_cache && level->pre_endgame && level->lamc_search);
  assert(level->pool_size == RLAMC_DEFAULT_POOL_SIZE);
  assert(level->rounds == RLAMC_DEFAULT_ROUNDS && !level->skip_finish);
  assert(level->bingo_seeds == RLAMC_DEFAULT_BINGO_SEEDS);
  assert(level->bingo_bag == RLAMC_DEFAULT_BINGO_BAG);
  assert(level->split_rollouts == RLAMC_DEFAULT_SPLIT_ROLLOUTS);

  const RlamcTestIntOption int_options[] = {
      {"rlamcplies", 0, RLAMC_MAX_PLY_INDEX},
      {"rlamck", 1, RLAMC_MAX_CANDIDATES},
      {"rlamcsamples", 1, RLAMC_MAX_SAMPLES},
      {"rlamchorizon", 0, RLAMC_MAX_PLIES},
      {"rlamcmargin", 0, RLAMC_MAX_MARGIN},
      {"rlamcpool", 2, RLAMC_MAX_POOL_SIZE},
      {"rlamcrounds", 1, RLAMC_MAX_ROUNDS},
      {"rlamcdepth", 1, RLAMC_MAX_DEPTH},
      {"rlamcbingo", 0, RLAMC_MAX_BINGO_SEEDS},
      {"rlamcbingobag", 1, RLAMC_MAX_BINGO_BAG}};
  for (int option_idx = 0;
       option_idx < (int)(sizeof(int_options) / sizeof(int_options[0]));
       option_idx++) {
    const RlamcTestIntOption *option = &int_options[option_idx];
    for (int end_idx = 0; end_idx < 2; end_idx++) {
      const int value = end_idx == 0 ? option->min : option->max;
      char *options = get_formatted_string("-%s %d", option->name, value);
      const RlamcArgs args = rlamc_test_args_of(options);
      free(options);
      const RlamcSettings *settings = &args.levels[0];
      const int values[] = {settings->last_ply,    settings->num_candidates,
                            settings->num_samples, settings->horizon_plies,
                            settings->margin,      settings->pool_size,
                            settings->rounds,      args.depth,
                            settings->bingo_seeds, settings->bingo_bag};
      assert(values[option_idx] == value);
      char *past = get_formatted_string("-%s %d", option->name,
                                        end_idx == 0 ? option->min - 1
                                                     : option->max + 1);
      assert(rlamc_test_options_rejected(past));
      free(past);
    }
    char *word = get_formatted_string("-%s x", option->name);
    assert(rlamc_test_options_rejected(word));
    free(word);
  }

  assert(!rlamc_test_args_of("-rlamcpeg false").levels[0].pre_endgame);
  assert(!rlamc_test_args_of("-rlamccache false").levels[0].decision_cache);
  assert(rlamc_test_args_of("-rlamcfinish false").levels[0].skip_finish);
  assert(rlamc_test_args_of("-rlamcsplits true").levels[0].split_rollouts);
  assert(!rlamc_test_args_of("-rlamcsplits false").levels[0].split_rollouts);
  assert(!level->infer_other);
  assert(rlamc_test_args_of("-rlamcinfer true").levels[0].infer_other);
  assert(!rlamc_test_args_of("-rlamcinfer false").levels[0].infer_other);
  assert(rlamc_test_options_rejected("-rlamcinfer 1"));
  assert(rlamc_test_options_rejected("-rlamcsplits 1"));
  assert(!rlamc_test_args_of("-rlamcsearch topk").levels[0].lamc_search);
  assert(rlamc_test_options_rejected("-rlamcsearch top"));
  assert(rlamc_test_options_rejected("-rlamcpeg 1"));
  // The switches take what every other switch does: a prefix of true or
  // false.
  assert(!rlamc_test_args_of("-rlamccache f").levels[0].decision_cache);
  assert(rlamc_test_args_of("-rlamcpeg TR").levels[0].pre_endgame);
  assert(rlamc_test_options_rejected("-rlamcplies 1,"));

  // Values per level: each level not given one takes the level before it's.
  const RlamcArgs two = rlamc_test_args_of(
      "-rlamcdepth 3 -rlamcplies 1,0 -rlamcsearch lamc,topk -rlamck 6,2 "
      "-rlamcsamples 4");
  assert(two.depth == 3);
  assert(two.levels[0].last_ply == 1 && two.levels[1].last_ply == 0 &&
         two.levels[2].last_ply == 0);
  assert(two.levels[0].lamc_search && !two.levels[1].lamc_search &&
         !two.levels[2].lamc_search);
  assert(two.levels[1].num_candidates == 2 && two.levels[2].num_samples == 4);
  // More values than levels are refused.
  assert(rlamc_test_options_rejected("-rlamcplies 1,0"));
  assert(rlamc_test_options_rejected("-rlamcdepth 2 -rlamcplies 1,0,0"));
  // A refused -rlamc is the only error: a valid -rlamcdepth after it is not
  // reported as malformed.
  Config *bad_switch =
      config_create_or_die("set -savesettings false -hr false");
  assert(get_config_exec_status(bad_switch, "set -rlamc maybe -rlamcdepth 2") ==
         ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG);
  config_destroy(bad_switch);
  // -rlamcpeg acts at the first level only, so it takes one value.
  assert(rlamc_test_options_rejected("-rlamcdepth 2 -rlamcpeg true,false"));

  Config *config = config_create_or_die(
      "set -savesettings false -hr false -rlamc true -rlamc2 false");
  assert(config_get_player_sim_rlamc(config, 0));
  assert(!config_get_player_sim_rlamc(config, 1));
  load_and_exec_config_or_die(config, "set -rlamcplies 2");
  assert(config_get_player_sim_rlamc(config, 0));
  assert(!config_get_player_sim_rlamc(config, 1));
  load_and_exec_config_or_die(config, "set -rlamc false -rlamc1 true");
  assert(config_get_player_sim_rlamc(config, 0));
  assert(!config_get_player_sim_rlamc(config, 1));
  // A refused command changes none of the settings: neither its -rlamc,
  // whose sim and players would then disagree, nor its -rlamcdepth.
  assert(get_config_exec_status(config, "set -rlamc true -rlamcpool 1") !=
         ERROR_STATUS_SUCCESS);
  assert(get_config_exec_status(
             config, "set -rlamcdepth 2 -rlamcplies 1,0 -rlamcsearch top") !=
         ERROR_STATUS_SUCCESS);
  assert(get_config_exec_status(config, "set -rlamc2 true -rlamc1 maybe") !=
         ERROR_STATUS_SUCCESS);
  load_and_exec_config_or_die(config, "set -rlamcsamples 3");
  assert(!config_get_sim_rlamc(config));
  assert(config_get_player_sim_rlamc(config, 0));
  assert(!config_get_player_sim_rlamc(config, 1));
  const RlamcArgs *kept = config_get_rlamc_args(config);
  assert(kept->depth == 1 && kept->levels[1].last_ply == 2 &&
         kept->levels[0].num_samples == 3);
  config_destroy(config);

  const char *const refused[] = {"-rlamc on", "-rlamc plies=1", "-rlamc off",
                                 "-rlamckeep 3", "-rlamcuniverse 2"};
  for (int refused_idx = 0;
       refused_idx < (int)(sizeof(refused) / sizeof(refused[0]));
       refused_idx++) {
    assert(rlamc_test_options_rejected(refused[refused_idx]));
  }
}

// A top-2 recursive search of one position, for the depth 1 rollout checks
// below. Its candidates are the two plays of highest static equity, and with
// one sample each, each candidate's mean (rlamc_get_candidate_mean) is the
// value of its one rollout.
typedef struct RlamcTestGapProbe {
  Config *config;
  // The config's game.
  const Game *game;
  RlamcEval eval;
  RlamcArgs args;
  CrossSetCache *cross_set_cache;
  RlamcWorker *worker;
  Move top_two[2];
} RlamcTestGapProbe;

// The two plays of highest static equity of the player on turn in game, in
// the order a top-2 recursive search takes them as its candidates.
static void rlamc_test_top_two(const Game *game, Move *top_two) {
  MoveList *move_list = move_list_create(2);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(move_list);
  assert(move_list_get_count(move_list) == 2);
  move_copy(&top_two[0], move_list_get_move(move_list, 0));
  move_copy(&top_two[1], move_list_get_move(move_list, 1));
  move_list_destroy(move_list);
}

// A probe of the position of cgp (a cgp command), with the config settings
// extra, whose search has the RLAMC options given. With pass_first, the
// player on turn in cgp passes first, and the probe's position is the other
// player's turn. Rollouts are scored with the sim's default win% table and a
// spread weight, so both terms of the utility count.
static void rlamc_test_gap_probe_create_with(RlamcTestGapProbe *probe,
                                             const char *extra, const char *cgp,
                                             const char *rlamc_options,
                                             const bool pass_first) {
  char *settings = get_formatted_string(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all -threads 1 "
      "-savesettings false -hr false %s",
      extra);
  probe->config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(probe->config, cgp);
  Game *game = config_get_game(probe->config);
  if (pass_first) {
    Move pass;
    move_set_as_pass(&pass);
    play_move(&pass, game, NULL);
  }
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(probe->config, error_stack);
  assert(error_stack_is_empty(error_stack));
  probe->args = rlamc_test_args_of(rlamc_options);
  error_stack_destroy(error_stack);
  probe->game = game;
  probe->eval = (RlamcEval){
      .win_pcts = config_get_win_pcts(probe->config),
      .utility_w_winpct = 1.0,
      .utility_w_spread = 0.5,
      .utility_spread_scale = 100.0,
      .finish_endgame = true,
  };
  probe->cross_set_cache = cross_set_cache_create(16);
  probe->worker = rlamc_worker_create(probe->game, probe->cross_set_cache);
  rlamc_worker_reset(probe->worker, 12345);
  rlamc_test_top_two(probe->game, probe->top_two);
}

// A probe of the position of cgp (a cgp command), whose top-2 search has the
// horizon and finish setting given.
static void rlamc_test_gap_probe_create(RlamcTestGapProbe *probe,
                                        const char *cgp, const int horizon,
                                        const bool finish) {
  char *rlamc_options = get_formatted_string(
      "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 2 -rlamcsamples 1 "
      "-rlamchorizon %d -rlamcmargin 1000 -rlamcfinish %s -rlamccache false",
      horizon, finish ? "true" : "false");
  rlamc_test_gap_probe_create_with(probe, "", cgp, rlamc_options, false);
  free(rlamc_options);
}

static void rlamc_test_gap_probe_destroy(RlamcTestGapProbe *probe) {
  rlamc_worker_destroy(probe->worker);
  cross_set_cache_destroy(probe->cross_set_cache);
  config_destroy(probe->config);
}

// The gap between the second and first candidates' rollout values in the
// probe's search with seed.
static double rlamc_test_gap(RlamcTestGapProbe *probe, const uint64_t seed) {
  rlamc_choose_move(probe->worker, &probe->args, &probe->eval, probe->game,
                    seed, NULL);
  return rlamc_get_candidate_mean(probe->worker, 1) -
         rlamc_get_candidate_mean(probe->worker, 0);
}

// Whether, in the probe's search with seed, the second candidate's rollout
// value less the first's is expected, to within RLAMC_TEST_GAP_TOLERANCE.
static bool rlamc_test_gap_is(RlamcTestGapProbe *probe, const uint64_t seed,
                              const double expected) {
  return fabs(rlamc_test_gap(probe, seed) - expected) <=
         RLAMC_TEST_GAP_TOLERANCE;
}

// The values a search of the probe's position (with its options' search) gives
// its plays: for a top-k search each candidate's mean, by candidate; for a
// LAMC search each evaluated play's own mean, by play.
typedef struct RlamcTestValues {
  int count;
  int plays[RLAMC_MAX_EVALUATED];
  double values[RLAMC_MAX_EVALUATED];
} RlamcTestValues;

// The values of a search of the probe's position with seed on a new worker,
// in values. With warm, the worker first searches warm's position, with the
// same seed, which fills its finish and rollout caches.
static void rlamc_test_search_values(RlamcTestGapProbe *probe,
                                     const RlamcTestGapProbe *warm,
                                     const uint64_t seed,
                                     RlamcTestValues *values) {
  RlamcWorker *worker =
      rlamc_worker_create(probe->game, probe->cross_set_cache);
  rlamc_worker_reset(worker, 12345);
  if (warm != NULL) {
    rlamc_choose_move(worker, &warm->args, &warm->eval, warm->game, seed, NULL);
  }
  rlamc_choose_move(worker, &probe->args, &probe->eval, probe->game, seed,
                    NULL);
  if (probe->args.levels[0].lamc_search) {
    values->count = rlamc_get_num_evaluated(worker);
    for (int eval_idx = 0; eval_idx < values->count; eval_idx++) {
      const int play_idx = rlamc_get_evaluated(worker, eval_idx);
      int count = 0;
      double sum = 0.0;
      double squares = 0.0;
      rlamc_get_play_samples(worker, play_idx, &count, &sum, &squares);
      assert(count > 0);
      values->plays[eval_idx] = play_idx;
      values->values[eval_idx] = sum / count;
    }
  } else {
    values->count = 2;
    for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
      values->plays[cand_idx] = cand_idx;
      values->values[cand_idx] = rlamc_get_candidate_mean(worker, cand_idx);
    }
  }
  rlamc_worker_destroy(worker);
}

// The largest difference between two searches' values of the same plays,
// which must be the same plays in the same order.
static double rlamc_test_values_differ(const RlamcTestValues *first,
                                       const RlamcTestValues *second) {
  assert(first->count == second->count && first->count > 0);
  double most = 0.0;
  for (int value_idx = 0; value_idx < first->count; value_idx++) {
    assert(first->plays[value_idx] == second->plays[value_idx]);
    most =
        fmax(most, fabs(first->values[value_idx] - second->values[value_idx]));
  }
  return most;
}

// The utility for the player on turn in base (the mover) of a depth 1
// rollout of candidate, computed here as the sim scores its own rollouts,
// with nothing from rlamc.c. The other player's rack is other_rack, drawn
// from the bag, when it is not NULL. The rollout plays the candidate, then
// horizon top static plays, then with finish and an empty bag top static
// plays to the end of the game. A game that ends is scored by its result
// and final spread for the mover. One that does not is scored by the win%
// table at the spread plus the leaves the last two plays keep, each with
// the sign of the player who keeps it, looked up from the view of the
// player on turn and turned to the mover's, blended with the spread alone.
// Sets *final_spread to the mover's spread where the rollout stops
// and *ended to whether the game ended.
static double rlamc_test_rollout_value(const Game *base, const RlamcEval *eval,
                                       const Move *candidate, const int horizon,
                                       const bool finish,
                                       const Rack *other_rack,
                                       Equity *final_spread, bool *ended) {
  Game *game = game_duplicate(base);
  const int mover = game_get_player_on_turn_index(game);
  if (other_rack != NULL) {
    set_random_rack(game, 1 - mover, other_rack);
  }
  MoveList *move_list = move_list_create(1);
  Equity leaves[RLAMC_TEST_MAX_ROLLOUT_PLAYS];
  int players[RLAMC_TEST_MAX_ROLLOUT_PLAYS];
  int num_plays = 0;
  leaves[num_plays] = get_leftover_value_for_move(game, mover, candidate);
  players[num_plays++] = mover;
  play_move(candidate, game, NULL);
  for (int ply = 0; ply < horizon && !game_over(game); ply++) {
    const int on_turn = game_get_player_on_turn_index(game);
    const Move *play = get_top_equity_move(game, move_list);
    leaves[num_plays] = get_leftover_value_for_move(game, on_turn, play);
    players[num_plays++] = on_turn;
    play_move(play, game, NULL);
  }
  if (finish && bag_get_letters(game_get_bag(game)) == 0) {
    for (int ply = 0; ply < RLAMC_TEST_FINISH_MAX_PLIES && !game_over(game);
         ply++) {
      play_move(get_top_equity_move(game, move_list), game, NULL);
    }
  }
  const Equity spread = player_get_score(game_get_player(game, mover)) -
                        player_get_score(game_get_player(game, 1 - mover));
  double value = 0.0;
  *ended = game_over(game);
  if (*ended) {
    double win_pct = 0.5;
    if (spread != 0) {
      win_pct = spread > 0 ? 1.0 : 0.0;
    }
    value =
        sim_utility_blend(win_pct, spread, eval->utility_w_winpct,
                          eval->utility_w_spread, eval->utility_spread_scale);
  } else {
    Equity leftover = 0;
    for (int play_idx = num_plays >= 2 ? num_plays - 2 : 0;
         play_idx < num_plays; play_idx++) {
      leftover +=
          players[play_idx] == mover ? leaves[play_idx] : -leaves[play_idx];
    }
    const int on_turn = game_get_player_on_turn_index(game);
    const Equity on_turn_spread =
        on_turn == mover ? spread + leftover : -(spread + leftover);
    double win_pct = (double)win_pct_get(
        eval->win_pcts, (int)lround(equity_to_double(on_turn_spread)),
        (unsigned int)bag_get_letters(game_get_bag(game)),
        (unsigned int)rack_get_total_letters(
            player_get_rack(game_get_player(game, on_turn))),
        (unsigned int)rack_get_total_letters(
            player_get_rack(game_get_player(game, 1 - on_turn))));
    if (on_turn != mover) {
      win_pct = 1.0 - win_pct;
    }
    value =
        sim_utility_blend(win_pct, spread, eval->utility_w_winpct,
                          eval->utility_w_spread, eval->utility_spread_scale);
  }
  *final_spread = spread;
  move_list_destroy(move_list);
  game_destroy(game);
  return value;
}

// The gap between the probe's second and first candidates' reference
// rollout values (rlamc_test_rollout_value), with the other player's rack
// other_rack if it is not NULL. Asserts that both rollouts end the game, or
// that neither does, as ended says, and gives their final spreads in
// final_spreads if it is not NULL.
static double rlamc_test_reference_gap(const RlamcTestGapProbe *probe,
                                       const Rack *other_rack, const bool ended,
                                       Equity *final_spreads) {
  const RlamcSettings *level = &probe->args.levels[0];
  double values[2];
  for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
    Equity spread = 0;
    bool game_ended = false;
    values[cand_idx] = rlamc_test_rollout_value(
        probe->game, &probe->eval, &probe->top_two[cand_idx],
        level->horizon_plies, !level->skip_finish, other_rack, &spread,
        &game_ended);
    assert(game_ended == ended);
    if (final_spreads != NULL) {
      final_spreads[cand_idx] = spread;
    }
  }
  return values[1] - values[0];
}

// Positions with an empty bag whose depth 1 rollouts of the top two plays
// by static equity do not end the game within two plies after the
// candidate.
static const char *const rlamc_test_empty_bag_cgps[RLAMC_TEST_EMPTY_BAG_CGPS] =
    {
        "cgp 14C/13QI/12FIE/10VEE1R/9KIT2G/8CIG1IDE/8UTA2AS/7ST1SYPh1/6JA5A1/"
        "5WOLD2BOBA/3PLOT1R1NU1EX/Y1VEIN1NOR1mOA1/UT1AT1N1L2FEH1/GUR2WIRER5/"
        "SNEEZED8 ADENOOO/AHIILMM 353/236 0 -lex CSW21",
        "cgp 15/15/15/15/14C/3L5YUAN1A/2JOW1DOYENnE1R/R2PIXIE1HI1WAB/"
        "EF2GUV3T3O/GI5O1FAQIRs/IN1ROOTSIER4/S4KAM2DE3/T1BEE2OPUSCLES/"
        "EMIT1DALI2O1HA/RUNAGATE3D2Z ENNTV/L 406/476 0 -lex CSW21",
};

// The value of a depth 1 rollout that stops at its horizon (-rlamcfinish
// false), from an empty bag so that no draw is random: the win% table at the
// spread plus the leaves the last two plays keep, each with the sign of the
// player who keeps it, looked up from the view of the player on turn and turned
// to the mover's. With -rlamchorizon 1 the rollout stops with the mover on
// turn, with -rlamchorizon 2 with the other player on turn. Checked against
// rlamc_test_rollout_value.
static void test_rlamc_unfinished_rollout_values(void) {
  for (int cgp_idx = 0; cgp_idx < RLAMC_TEST_EMPTY_BAG_CGPS; cgp_idx++) {
    for (int horizon = 1; horizon <= 2; horizon++) {
      RlamcTestGapProbe probe;
      rlamc_test_gap_probe_create(&probe, rlamc_test_empty_bag_cgps[cgp_idx],
                                  horizon, false);
      assert(bag_get_letters(game_get_bag(probe.game)) == 0);
      const double gap = rlamc_test_reference_gap(&probe, NULL, false, NULL);
      assert(rlamc_test_gap_is(&probe, 1, gap));
      rlamc_test_gap_probe_destroy(&probe);
    }
  }
}

// The value of a depth 1 rollout that ends the game: its result for the
// mover, a win as 1 and a loss as 0, blended with its final spread, whether
// the game ends in its finish (-rlamchorizon 0 -rlamcfinish true) or inside its
// horizon (-rlamchorizon 16 -rlamcfinish false). From an empty bag, where the
// mover's top static play wins the game played out and the second loses it, so
// a result scored from the wrong side would show. Checked against
// rlamc_test_rollout_value.
static void test_rlamc_ended_rollout_values(void) {
  const char *cgp =
      "cgp 9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20";
  const int horizons[2] = {0, 16};
  const bool finishes[2] = {true, false};
  for (int setting_idx = 0; setting_idx < 2; setting_idx++) {
    RlamcTestGapProbe probe;
    rlamc_test_gap_probe_create(&probe, cgp, horizons[setting_idx],
                                finishes[setting_idx]);
    assert(bag_get_letters(game_get_bag(probe.game)) == 0);
    Equity final_spreads[2];
    const double gap =
        rlamc_test_reference_gap(&probe, NULL, true, final_spreads);
    assert(final_spreads[0] != 0 && final_spreads[1] != 0);
    assert((final_spreads[0] > 0) != (final_spreads[1] > 0));
    assert(rlamc_test_gap_is(&probe, 1, gap));
    rlamc_test_gap_probe_destroy(&probe);
  }
}

// The positions of the cache checks below, all with an empty bag: a board
// and the racks on it (the spread check's), a board, racks and scores (the
// scoreless check's), and a board alone (the seats check's).
#define RLAMC_TEST_SPREAD_BOARD                                                \
  "cgp 9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"       \
  "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"             \
  "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR"
#define RLAMC_TEST_SCORELESS_BOARD                                             \
  "cgp 2BE3T6E/1CAMPHOR5UM/2I1OAKEN4NE/2Z4B5IN/2E1C1FLOGS2OD/3RAX1I2EARN1/"    \
  "2VAV1UNAWARE2/3HYING4FEW/8PITOT1I/5J3TOE2E/4GAmIEST3L/5I8D/5L8e/"           \
  "1OLEOS8R/TRAD8QIS DY/UU 355/363"
#define RLAMC_TEST_SEATS_BOARD                                                 \
  "cgp 7T3BOON/7R3U3/2R4O3N3/QUAG1L1O1Y1G3/2N1DITZ1IFS3/2C2M3PI4/"             \
  "1sH2A4B4/1PO2CLOVERY3/1Es2I4A4/1L1G1N4T4/1A1OWE4E4/DE1XI5SH3/"              \
  "AA2L1FUR2A3/UNVEINED3D3/T5MOSK1JETE"

// Whether the game ends when, from base, the player on turn plays candidate
// and then the players make horizon top static plays.
static bool rlamc_test_ends_in_horizon(const Game *base, const Move *candidate,
                                       const int horizon) {
  Game *game = game_duplicate(base);
  MoveList *move_list = move_list_create(1);
  play_move(candidate, game, NULL);
  for (int ply = 0; ply < horizon && !game_over(game); ply++) {
    play_move(get_top_equity_move(game, move_list), game, NULL);
  }
  const bool ended = game_over(game);
  move_list_destroy(move_list);
  game_destroy(game);
  return ended;
}

// A depth 1 rollout that finishes the game (-rlamcfinish true) from an empty
// bag plays its last horizon ply with the cross-sets updated, as every other
// ply: the finish that follows generates its plays on the board that ply
// leaves. With -rlamchorizon 1 and -rlamchorizon 2, where neither candidate's
// rollout ends the game inside its horizon, so the finish runs after the last
// horizon ply. Checked against rlamc_test_rollout_value, which plays every ply
// with its cross-sets updated; a finish from the cross-sets of the board before
// the last horizon ply would miss plays that board allows or make plays it does
// not, and change the values.
static void test_rlamc_finish_after_horizon_values(void) {
  for (int cgp_idx = 0; cgp_idx < RLAMC_TEST_EMPTY_BAG_CGPS; cgp_idx++) {
    for (int horizon = 1; horizon <= 2; horizon++) {
      RlamcTestGapProbe probe;
      rlamc_test_gap_probe_create(&probe, rlamc_test_empty_bag_cgps[cgp_idx],
                                  horizon, true);
      assert(bag_get_letters(game_get_bag(probe.game)) == 0);
      for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
        const bool ends_early = rlamc_test_ends_in_horizon(
            probe.game, &probe.top_two[cand_idx], horizon);
        assert(!ends_early);
      }
      const double gap = rlamc_test_reference_gap(&probe, NULL, true, NULL);
      const bool gap_matches = rlamc_test_gap_is(&probe, 1, gap);
      if (getenv("RLAMC_TEST_DEBUG")) {
        (void)fprintf(stderr, "STALE cgp %d h=%d gap %g matches %d\n", cgp_idx,
                      horizon, gap, gap_matches);
      }
      assert(gap_matches);
      rlamc_test_gap_probe_destroy(&probe);
    }
  }
}

// One check of the depth 1 finish and rollout caches (see
// test_rlamc_caches_match_fresh): the position of cgp, with the config
// settings extra and the RLAMC options, searched on a worker that first
// searched the position of warm_cgp, must give its plays the values that a
// new worker gives, while the warm position's own values differ. With a
// pass flag, the player on turn in that cgp passes first.
static void rlamc_test_cache_matches_fresh(const char *extra,
                                           const char *warm_cgp,
                                           const bool warm_pass,
                                           const char *cgp, const bool pass,
                                           const char *rlamc_options) {
  RlamcTestGapProbe warm;
  RlamcTestGapProbe probe;
  rlamc_test_gap_probe_create_with(&warm, extra, warm_cgp, rlamc_options,
                                   warm_pass);
  rlamc_test_gap_probe_create_with(&probe, extra, cgp, rlamc_options, pass);
  // Both positions have the same board and the same rack on turn, so each
  // candidate leaves the same board and racks in both.
  for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
    assert(compare_moves_without_equity(&warm.top_two[cand_idx],
                                        &probe.top_two[cand_idx], true) == -1);
  }
  RlamcTestValues fresh;
  RlamcTestValues warm_fresh;
  RlamcTestValues after_warm;
  rlamc_test_search_values(&probe, NULL, 1, &fresh);
  rlamc_test_search_values(&warm, NULL, 1, &warm_fresh);
  rlamc_test_search_values(&probe, &warm, 1, &after_warm);
  const double positions_differ = rlamc_test_values_differ(&fresh, &warm_fresh);
  const double after_differs = rlamc_test_values_differ(&fresh, &after_warm);
  if (getenv("RLAMC_TEST_DEBUG")) {
    (void)fprintf(stderr, "CACHE positions differ %.17g after warm %.17g\n",
                  positions_differ, after_differs);
  }
  assert(positions_differ > RLAMC_TEST_STALE_GAP);
  assert(after_differs <= RLAMC_TEST_GAP_TOLERANCE);
  rlamc_test_gap_probe_destroy(&probe);
  rlamc_test_gap_probe_destroy(&warm);
}

// A depth 1 finish from an empty bag, and the rest of a rollout from one,
// are cached by keys that must hold everything their values depend on: a
// cached value must be the one the search would compute again. Each case
// searches a position on a new worker, and on a worker that first searched
// a position whose finishes and rollouts have the same keys, but for the
// one term the case is about. Their values differ, so a key without that
// term would hand the second search the first one's values.
//   - The mover's spread, in the rollout key: the same position with the
//     mover 200 points further ahead, from where the mover's second play no
//     longer loses (a finish's points are kept apart from the scores, so the
//     finish key leaves the spread out).
//   - The scoreless turns, in the finish key and the rollout key built on
//     it: the same position after 4 scoreless turns, where the other player
//     cannot play, so that a LAMC search's pass, its last candidate, ends the
//     game after the other player's pass instead of giving the mover another
//     turn.
//   - The player on turn, in the finish key: the players use different
//     lexicons, and the position comes with the players' seats swapped (the
//     player in the second seat passes first, then moves with the first
//     position's mover's rack), so that each finish is played by the other
//     lexicon.
static void test_rlamc_caches_match_fresh(void) {
  const char *spread_board = RLAMC_TEST_SPREAD_BOARD;
  const char *top_two_options =
      "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 2 -rlamcsamples 1 "
      "-rlamchorizon 5 -rlamcmargin 1000 -rlamcfinish true -rlamccache false";
  char *spread_warm =
      get_formatted_string("%s 584/389 0 -lex NWL20", spread_board);
  char *spread_cgp =
      get_formatted_string("%s 384/389 0 -lex NWL20", spread_board);
  rlamc_test_cache_matches_fresh("", spread_warm, false, spread_cgp, false,
                                 top_two_options);
  free(spread_warm);
  free(spread_cgp);

  const char *scoreless_board = RLAMC_TEST_SCORELESS_BOARD;
  char *scoreless_warm =
      get_formatted_string("%s 0 -lex NWL20", scoreless_board);
  char *scoreless_cgp =
      get_formatted_string("%s 4 -lex NWL20", scoreless_board);
  rlamc_test_cache_matches_fresh(
      "", scoreless_warm, false, scoreless_cgp, false,
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamcsamples 1 "
      "-rlamchorizon 5 -rlamcpool 2 -rlamcrounds 1 -rlamccache false");
  free(scoreless_warm);
  free(scoreless_cgp);

  const char *seats_board = RLAMC_TEST_SEATS_BOARD;
  char *seats_warm =
      get_formatted_string("%s AEEIIIW/AERRST 439/506 0", seats_board);
  char *seats_cgp =
      get_formatted_string("%s AERRST/AEEIIIW 506/439 0", seats_board);
  rlamc_test_cache_matches_fresh(
      "-l1 CSW21 -l2 NWL20", seats_warm, false, seats_cgp, true,
      "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 2 -rlamcsamples 1 "
      "-rlamchorizon 0 -rlamcmargin 1000 -rlamcfinish true -rlamccache false");
  free(seats_warm);
  free(seats_cgp);
}

// One check of the decision cache (see
// test_rlamc_decision_cache_matches_fresh): the position of cgp, with the
// config settings extra and the RLAMC options, which caches decisions,
// searched on a worker that first searched the position of warm_cgp, must
// miss the cache, whose key would otherwise hand it warm_cgp's play, and
// choose as on a new worker. Searched twice on one worker, it is found in
// the cache the second time. With a pass flag, the player on turn in that
// cgp passes first.
static void rlamc_test_decision_cache_matches_fresh(
    const char *extra, const char *warm_cgp, const bool warm_pass,
    const char *cgp, const bool pass, const char *rlamc_options) {
  RlamcTestGapProbe warm;
  RlamcTestGapProbe probe;
  rlamc_test_gap_probe_create_with(&warm, extra, warm_cgp, rlamc_options,
                                   warm_pass);
  rlamc_test_gap_probe_create_with(&probe, extra, cgp, rlamc_options, pass);
  assert(probe.args.levels[0].decision_cache);
  // The same board and rack on turn, and so the same candidates.
  for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
    assert(compare_moves_without_equity(&warm.top_two[cand_idx],
                                        &probe.top_two[cand_idx], true) == -1);
  }
  RlamcWorker *fresh_worker =
      rlamc_worker_create(probe.game, probe.cross_set_cache);
  rlamc_worker_reset(fresh_worker, 12345);
  Move fresh;
  move_copy(&fresh, rlamc_choose_move(fresh_worker, &probe.args, &probe.eval,
                                      probe.game, 1, NULL));
  rlamc_worker_destroy(fresh_worker);
  RlamcWorker *worker = rlamc_worker_create(probe.game, probe.cross_set_cache);
  rlamc_worker_reset(worker, 12345);
  rlamc_choose_move(worker, &warm.args, &warm.eval, warm.game, 1, NULL);
  rlamc_totals_reset();
  const Move *after_warm =
      rlamc_choose_move(worker, &probe.args, &probe.eval, probe.game, 1, NULL);
  assert(compare_moves_without_equity(after_warm, &fresh, true) == -1);
  assert(rlamc_get_totals().decision_hits == 0);
  const Move *again =
      rlamc_choose_move(worker, &probe.args, &probe.eval, probe.game, 1, NULL);
  assert(compare_moves_without_equity(again, &fresh, true) == -1);
  assert(rlamc_get_totals().decision_hits == 1);
  rlamc_worker_destroy(worker);
  rlamc_test_gap_probe_destroy(&probe);
  rlamc_test_gap_probe_destroy(&warm);
}

// A depth 1 search with the decision cache (-rlamccache true) hands back the
// play cached under the key of its position: its board, the rack on turn, the
// player on turn, the spread and the scoreless turns. A cached play must be
// the one the search would choose again. Each case searches a position on a
// new worker, and on a worker that first searched a position that differs
// from it in one term of the key alone, and chooses another play: so a key
// without that term would hand the second search the first one's play. The
// positions are the cache checks' above (test_rlamc_caches_match_fresh):
//   - the spread: the mover 200 points further ahead;
//   - the scoreless turns: 4 of them, so that the other player's pass after
//     the mover's ends the game;
//   - the player on turn: the same position with the seats swapped, the
//     players on different lexicons, one scoreless turn in each (the
//     second seat's player passes first).
static void test_rlamc_decision_cache_matches_fresh(void) {
  const char *top_two_options =
      "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 2 -rlamcsamples 1 "
      "-rlamchorizon 5 -rlamcmargin 1000 -rlamcfinish true -rlamccache true";
  char *spread_warm =
      get_formatted_string("%s 584/389 0 -lex NWL20", RLAMC_TEST_SPREAD_BOARD);
  char *spread_cgp =
      get_formatted_string("%s 384/389 0 -lex NWL20", RLAMC_TEST_SPREAD_BOARD);
  rlamc_test_decision_cache_matches_fresh("", spread_warm, false, spread_cgp,
                                          false, top_two_options);
  free(spread_warm);
  free(spread_cgp);

  char *scoreless_warm =
      get_formatted_string("%s 0 -lex NWL20", RLAMC_TEST_SCORELESS_BOARD);
  char *scoreless_cgp =
      get_formatted_string("%s 4 -lex NWL20", RLAMC_TEST_SCORELESS_BOARD);
  rlamc_test_decision_cache_matches_fresh(
      "", scoreless_warm, false, scoreless_cgp, false,
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamcsamples 1 "
      "-rlamchorizon 5 -rlamcpool 2 -rlamcrounds 1 -rlamccache true");
  free(scoreless_warm);
  free(scoreless_cgp);

  char *seats_warm = get_formatted_string("%s AEEIIIW/AERRST 439/506 1",
                                          RLAMC_TEST_SEATS_BOARD);
  char *seats_cgp = get_formatted_string("%s AERRST/AEEIIIW 506/439 0",
                                         RLAMC_TEST_SEATS_BOARD);
  rlamc_test_decision_cache_matches_fresh(
      "-l1 CSW21 -l2 NWL20", seats_warm, false, seats_cgp, true,
      "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 2 -rlamcsamples 1 "
      "-rlamchorizon 0 -rlamcmargin 1000 -rlamcfinish true -rlamccache true");
  free(seats_warm);
  free(seats_cgp);
}

// A depth 1 rollout draws the other player's rack again from the tiles the
// mover cannot see, shuffled by the sample's seed, so the search never uses
// the other player's real rack, and every candidate's n-th rollout draws the
// same rack (common random numbers). With one tile in the bag, the other
// player's rack is one of the eight unseen tiles less one, so each sample's
// gap between the two candidates must be the gap of one rack the reference
// computes for both, and the same rack whatever the other player really
// holds: the position with that rack unknown, and with two different racks
// known, choose alike.
static void test_rlamc_rollouts_redraw_other_rack(void) {
  const char *board =
      "15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7";
  const char *const racks[3] = {"ENOSTXY/", "ENOSTXY/ACEISUY",
                                "ENOSTXY/AACEISU"};
  RlamcTestGapProbe probes[3];
  for (int probe_idx = 0; probe_idx < 3; probe_idx++) {
    char *cgp = get_formatted_string("cgp %s %s 356/378 0 -lex NWL20", board,
                                     racks[probe_idx]);
    rlamc_test_gap_probe_create(&probes[probe_idx], cgp, 1, false);
    free(cgp);
    assert(game_get_real_bag_size(probes[probe_idx].game) == 1);
    for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
      assert(compare_moves_without_equity(&probes[probe_idx].top_two[cand_idx],
                                          &probes[0].top_two[cand_idx],
                                          true) == -1);
    }
  }
  // The racks the other player can be dealt, from the unknown position's
  // bag, which holds every unseen tile, and the reference gap of each.
  const Bag *bag = game_get_bag(probes[0].game);
  assert(bag_get_letters(bag) == RACK_SIZE + 1);
  const int dist_size = ld_get_size(game_get_ld(probes[0].game));
  Rack unseen;
  rack_set_dist_size_and_reset(&unseen, dist_size);
  for (int ml = 0; ml < dist_size; ml++) {
    rack_add_letters(&unseen, (MachineLetter)ml,
                     bag_get_letter(bag, (MachineLetter)ml));
  }
  double gaps[RACK_SIZE + 1];
  int num_racks = 0;
  for (int ml = 0; ml < dist_size; ml++) {
    if (rack_get_letter(&unseen, (MachineLetter)ml) == 0) {
      continue;
    }
    Rack other_rack;
    rack_copy(&other_rack, &unseen);
    rack_take_letter(&other_rack, (MachineLetter)ml);
    gaps[num_racks++] =
        rlamc_test_reference_gap(&probes[0], &other_rack, false, NULL);
  }
  for (uint64_t seed = 1; seed <= RLAMC_TEST_REDRAW_SEEDS; seed++) {
    uint32_t matches[3] = {0, 0, 0};
    for (int probe_idx = 0; probe_idx < 3; probe_idx++) {
      for (int rack_idx = 0; rack_idx < num_racks; rack_idx++) {
        if (rlamc_test_gap_is(&probes[probe_idx], seed, gaps[rack_idx])) {
          matches[probe_idx] |= 1U << rack_idx;
        }
      }
    }
    assert(matches[0] != 0);
    assert(matches[1] == matches[0]);
    assert(matches[2] == matches[0]);
  }
  for (int probe_idx = 0; probe_idx < 3; probe_idx++) {
    rlamc_test_gap_probe_destroy(&probes[probe_idx]);
  }
}

// A sim of JOSH2_CGP with the RLAMC options rlamc, LAMC and the finish off,
// whose samples are taken round robin, so that every play's j-th rollout has
// the same seed in every such sim. For each rollout ply, a fingerprint of
// every play's statistics of that ply (its plays' scores and bingos) in
// ply_hashes, and a fingerprint of every play's results (its samples, mean
// win% and mean equity) in *results_hash. Plays are taken in the gen list's
// order, and every mean is rounded, so that the fingerprints do not depend
// on the last bits of floating point sums. The recursive totals are in
// *totals.
static void rlamc_test_sim_fingerprints(const char *rlamc, uint64_t *ply_hashes,
                                        uint64_t *results_hash,
                                        RlamcTotals *totals) {
  char *settings = get_formatted_string(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays %d -plies 2 -threads 1 -iterations 200 "
      "-minplayiterations 10 -sr rr -scond none -tlim 0 -seed 42 "
      "-sinfer false -lamc false -sfinish false -savesettings false -hr "
      "false %s",
      RLAMC_TEST_PINNED_PLAYS, rlamc);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(config, "cgp " JOSH2_CGP);
  load_and_exec_config_or_die(config, "gen");
  const MoveList *gen_list = config_get_move_list(config);
  assert(move_list_get_count(gen_list) == RLAMC_TEST_PINNED_PLAYS);
  Move gen_plays[RLAMC_TEST_PINNED_PLAYS];
  for (int play_idx = 0; play_idx < RLAMC_TEST_PINNED_PLAYS; play_idx++) {
    move_copy(&gen_plays[play_idx], move_list_get_move(gen_list, play_idx));
  }
  rlamc_totals_reset();
  load_and_exec_config_or_die(config, "sim");
  *totals = rlamc_get_totals();
  const SimResults *sim_results = config_get_sim_results(config);
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  assert(num_plays == RLAMC_TEST_PINNED_PLAYS);
  const SimmedPlay *simmed_plays[RLAMC_TEST_PINNED_PLAYS];
  for (int gen_idx = 0; gen_idx < RLAMC_TEST_PINNED_PLAYS; gen_idx++) {
    simmed_plays[gen_idx] = NULL;
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      const SimmedPlay *simmed_play =
          sim_results_get_simmed_play(sim_results, play_idx);
      if (compare_moves_without_equity(simmed_play_get_move(simmed_play),
                                       &gen_plays[gen_idx], true) == -1) {
        simmed_plays[gen_idx] = simmed_play;
      }
    }
    assert(simmed_plays[gen_idx] != NULL);
  }
  for (int ply = 0; ply < 2; ply++) {
    uint64_t hash = FNV_64_OFFSET_BASIS;
    for (int gen_idx = 0; gen_idx < RLAMC_TEST_PINNED_PLAYS; gen_idx++) {
      const Stat *stats[2] = {
          simmed_play_get_score_stat(simmed_plays[gen_idx], ply),
          simmed_play_get_bingo_stat(simmed_plays[gen_idx], ply)};
      for (int stat_idx = 0; stat_idx < 2; stat_idx++) {
        const uint64_t count = stat_get_num_samples(stats[stat_idx]);
        hash = fnv64a_step(hash, count);
        hash =
            fnv64a_step(hash, (uint64_t)llround(stat_get_mean(stats[stat_idx]) *
                                                (double)count));
      }
    }
    ply_hashes[ply] = hash;
  }
  uint64_t hash = FNV_64_OFFSET_BASIS;
  for (int gen_idx = 0; gen_idx < RLAMC_TEST_PINNED_PLAYS; gen_idx++) {
    const SimmedPlay *simmed_play = simmed_plays[gen_idx];
    const Stat *equity_stat = simmed_play_get_equity_stat(simmed_play);
    hash = fnv64a_step(hash, stat_get_num_samples(equity_stat));
    hash = fnv64a_step(
        hash, (uint64_t)llround(
                  simmed_play_get_exact_win_pct_mean(simmed_play) * 1e6));
    hash =
        fnv64a_step(hash, (uint64_t)llround(stat_get_mean(equity_stat) * 1e3));
  }
  *results_hash = hash;
  config_destroy(config);
}

// The play a depth 1 search of the user's setting (RLAMC "on", decision
// cache off) chooses from the position cgp, as "<square> <word>". The
// caller frees it.
static char *rlamc_test_lamc_choice(const char *cgp, RlamcEval *eval,
                                    Config **config_out) {
  Config *config = config_create_or_die(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all -threads 1 "
      "-savesettings false -hr false");
  load_and_exec_config_or_die(config, cgp);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  RlamcArgs args;
  args = rlamc_test_args_of("-rlamc true -rlamccache false");
  error_stack_destroy(error_stack);
  // The user's setting: a LAMC search whose rollouts play 5 plies, then
  // finish (with -sfinish, the default), as rlamc_test_play_value values
  // them.
  assert(args.levels[0].lamc_search);
  assert(args.levels[0].horizon_plies == 5);
  assert(!args.levels[0].skip_finish);
  const Game *game = config_get_game(config);
  *eval = (RlamcEval){
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = 1.0,
      .utility_w_spread = 0.5,
      .utility_spread_scale = 100.0,
      .finish_endgame = true,
  };
  CrossSetCache *cross_set_cache = cross_set_cache_create(16);
  RlamcWorker *worker = rlamc_worker_create(game, cross_set_cache);
  rlamc_worker_reset(worker, 12345);
  const Move *chosen = rlamc_choose_move(worker, &args, eval, game, 1, NULL);
  StringBuilder *sb = string_builder_create();
  string_builder_add_move(sb, game_get_board(game), chosen, game_get_ld(game),
                          false);
  char *choice = string_builder_dump(sb, NULL);
  string_builder_destroy(sb);
  rlamc_worker_destroy(worker);
  cross_set_cache_destroy(cross_set_cache);
  *config_out = config;
  return choice;
}

// The value of a depth 1 rollout (-rlamchorizon 5, finished) of the play
// move_string in the game of config, by rlamc_test_rollout_value.
static double rlamc_test_play_value(Config *config, const RlamcEval *eval,
                                    const char *move_string) {
  const Game *game = config_get_game(config);
  load_and_exec_config_or_die(config, "gen -numplays 1000");
  const MoveList *move_list = config_get_move_list(config);
  StringBuilder *sb = string_builder_create();
  double value = NAN;
  for (int play_idx = 0; play_idx < move_list_get_count(move_list);
       play_idx++) {
    const Move *move = move_list_get_move(move_list, play_idx);
    string_builder_clear(sb);
    string_builder_add_move(sb, game_get_board(game), move, game_get_ld(game),
                            false);
    if (strcmp(string_builder_peek(sb), move_string) == 0) {
      Equity spread = 0;
      bool ended = false;
      value = rlamc_test_rollout_value(game, eval, move, 5, true, NULL, &spread,
                                       &ended);
      break;
    }
  }
  string_builder_destroy(sb);
  assert(!isnan(value));
  return value;
}

// Plays with the same embedding row, such as anagrams on the same squares,
// are one point to the depth 1 search's Gaussian process, which predicts
// the same residual for each. The search must still choose between them by
// their own rollouts. At this empty-bag position (from a depth 1 rollout of
// NWL23 game 55430 at turn 21), 15A CLEAT and 15A ECLAT cover the same
// squares with the same score and leave. ECLAT's rollouts, which an empty bag
// makes exact, are worth far more than CLEAT's, and the search evaluates
// both; a search that ranked them by the shared prediction and a hair of
// static equity chose CLEAT.
static void test_rlamc_twins_chosen_by_own_rollouts(void) {
  RlamcEval eval;
  Config *config = NULL;
  char *choice = rlamc_test_lamc_choice(
      "cgp VIRGA2O3V3/4BARITONES2/2J4DE2GO2/2UMMA1I2HAW2/2D1a2AG1ON3/"
      "2Y1C3OHO4/4A3PEER3/4BARFI1YE3/4R3K2P3/4EXIT2QUIZ1/4r4WIT1OF/"
      "8LOSE1NU/9E1D1EN/3LITTERS3S1/15 ACELLNT/ADEINU 386/396 0 -lex NWL23;",
      &eval, &config);
  assert(bag_get_letters(game_get_bag(config_get_game(config))) == 0);
  const double eclat_value = rlamc_test_play_value(config, &eval, "15A ECLAT");
  const double cleat_value = rlamc_test_play_value(config, &eval, "15A CLEAT");
  assert(eclat_value > cleat_value + 0.1);
  assert(strcmp(choice, "15A ECLAT") == 0);
  free(choice);
  config_destroy(config);
}

// With the bag empty, the other rack is known and a depth 1 rollout is one
// deterministic game, so each evaluated play's mean is its exact value, and
// the search chooses by those values. At this empty-bag position (from a
// depth 1 rollout of NWL23 game 55430 at turn 21) the values of the plays
// that lose differ only in spread, by less than the surrogate's rollout
// variance floor; choosing by the surrogate's posterior, which shrinks them
// toward the static line, took a play worth 0.0088 less than the best.
static void test_rlamc_empty_bag_chosen_by_exact_values(void) {
  Config *config = config_create_or_die(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all -threads 1 "
      "-savesettings false -hr false");
  load_and_exec_config_or_die(
      config, "cgp VIRGA2O3V3/I3BARITONES2/N1J4DAN1GO2/C1UMMA1I2HAW2/"
              "A1D1aL1AG1ON3/2Y1C3OHO4/4A3PEER3/4BARFI1YE3/4R3K2P3/"
              "4EXIT2QUIZ1/4r4WIT1OF/8LOSE1NU/9E1D1EN/13S1/15 "
              "DELRSTU/EEEILTT 339/392 0 -lex NWL23;");
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  RlamcArgs args;
  args = rlamc_test_args_of("-rlamc true -rlamccache false");
  error_stack_destroy(error_stack);
  assert(args.levels[0].lamc_search);
  const Game *game = config_get_game(config);
  assert(bag_get_letters(game_get_bag(game)) == 0);
  const RlamcEval eval = {
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = 1.0,
      .utility_w_spread = 0.5,
      .utility_spread_scale = 100.0,
      .finish_endgame = true,
  };
  CrossSetCache *cross_set_cache = cross_set_cache_create(16);
  RlamcWorker *worker = rlamc_worker_create(game, cross_set_cache);
  rlamc_worker_reset(worker, 12345);
  const Move *chosen = rlamc_choose_move(worker, &args, &eval, game, 1, NULL);
  const MoveList *plays = rlamc_get_plays(worker);
  double best_value = -INFINITY;
  double chosen_value = NAN;
  for (int eval_idx = 0; eval_idx < rlamc_get_num_evaluated(worker);
       eval_idx++) {
    const int play_idx = rlamc_get_evaluated(worker, eval_idx);
    int count = 0;
    double sum = 0.0;
    double squares = 0.0;
    rlamc_get_play_samples(worker, play_idx, &count, &sum, &squares);
    assert(count > 0);
    const double value = sum / count;
    // Every rollout of the play is the same game.
    assert(fabs(squares / count - value * value) < 1e-12);
    best_value = fmax(best_value, value);
    if (compare_moves_without_equity(move_list_get_move(plays, play_idx),
                                     chosen, true) == -1) {
      chosen_value = value;
    }
  }
  assert(!isnan(chosen_value));
  assert(chosen_value == best_value);

  // Reuse this worker with the previous fit still pending. A forced pass
  // must report no evaluated plays from the previous search.
  load_and_exec_config_or_die(
      config,
      "cgp 2GRANTED5L/1XI5ABBOTCY/6FEG2WO1A/6EUOUAE2M/7O2D4/"
      "6OI2V1I2/1AN2MO3O1N2/CH1QUIRT1DuDS2/HIOI2I3T1T2/3NAPE3R1A2/"
      "4UR4Y1R2/3WAI1Z7/4SLEEVEEn3/5L1P7/7STARKENS J/EEFGILN 498/389 0");
  const Move *forced =
      rlamc_choose_move(worker, &args, &eval, config_get_game(config), 2, NULL);
  assert(move_get_type(forced) == GAME_EVENT_PASS);
  assert(move_list_get_count(rlamc_get_plays(worker)) == 1);
  assert(rlamc_get_num_evaluated(worker) == 0);
  rlamc_worker_destroy(worker);
  cross_set_cache_destroy(cross_set_cache);
  config_destroy(config);
}

// CSW24 game 60822 at turn 22, bag 5, with the opponent's rack unknown.
#define RLAMC_TEST_60822_CGP                                                   \
  "CUMIN1OXO6/W4TRUEING3/MANATIS4L3/3J6NA3/2DIRT3GODS2/2U5DIV1T2/"             \
  "2E3Q3A1A2/6IFF1T1R2/2POA2LI1E1K2/1ZA1BYGONEs1E2/2HOYA1BA3R2/"               \
  "3DEEV1L1WUS2/15/15/15 CEINORS/ 344/376 0 -lex CSW24;"

// A bag-6 position from a depth 1 rollout of NWL23 game 55430 at turn 21.
#define RLAMC_TEST_BAG6_CGP                                                    \
  "VIRGA2O3V3/4BARITONES2/2J4D3GO2/2UMMA1I2HAW2/2D1aL1AG1ON3/2Y1C3OHO4/"       \
  "4A3PEER3/4BARFI1YE3/4R3K2P3/4EXIT2QUIZ1/4r4WIT1OF/8LOSE1NU/9E1D1EN/13S1/"   \
  "15 ACEINRS/AEELNTT 326/382 0 -lex NWL23;"

// With tiles in the bag, plays at one embedding row are ranked as every
// other play is, by the surrogate alone: a twin's mean is then a few noisy
// rollouts, and moving its posterior by them chose worse plays at every bag
// from 1 to 7 (at 55430, by 2.17 win%, SE 0.15). At this bag-6 position
// (from a depth 1 rollout of NWL23 game 55430 at turn 21) the search
// evaluates B6 ARSENIC and an anagram of it on the same squares, and moving
// ARSENIC's posterior by its own few rollouts made the search choose it
// over H12 CAIN.
static void test_rlamc_noisy_twins_ranked_by_surrogate(void) {
  RlamcEval eval;
  Config *config = NULL;
  char *choice =
      rlamc_test_lamc_choice("cgp " RLAMC_TEST_BAG6_CGP, &eval, &config);
  assert(bag_get_letters(game_get_bag(config_get_game(config))) == 6);
  assert(strcmp(choice, "H12 CAIN") == 0);
  free(choice);
  config_destroy(config);
}

// Whether a depth 1 LAMC search at the position of cgp (a cgp command), with
// the options rlamc_options, evaluates one of the num_plays plays named in
// plays, and the play it chooses in *chosen, which the caller frees.
static bool rlamc_test_samples_any(const char *cgp, const char *rlamc_options,
                                   const char *const *plays,
                                   const int num_plays, char **chosen) {
  RlamcTestGapProbe probe;
  rlamc_test_gap_probe_create_with(&probe, "", cgp, rlamc_options, false);
  const Move *choice = rlamc_choose_move(probe.worker, &probe.args, &probe.eval,
                                         probe.game, 1, NULL);
  const Board *board = game_get_board(probe.game);
  const LetterDistribution *ld = game_get_ld(probe.game);
  StringBuilder *sb = string_builder_create();
  string_builder_add_move(sb, board, choice, ld, false);
  *chosen = string_duplicate(string_builder_peek(sb));
  const MoveList *generated = rlamc_get_plays(probe.worker);
  bool sampled = false;
  for (int eval_idx = 0; eval_idx < rlamc_get_num_evaluated(probe.worker);
       eval_idx++) {
    string_builder_clear(sb);
    string_builder_add_move(
        sb, board,
        move_list_get_move(generated,
                           rlamc_get_evaluated(probe.worker, eval_idx)),
        ld, false);
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      if (strcmp(string_builder_peek(sb), plays[play_idx]) == 0) {
        sampled = true;
      }
    }
  }
  string_builder_destroy(sb);
  rlamc_test_gap_probe_destroy(&probe);
  return sampled;
}

// Whether a depth 1 LAMC search at ANNO51701_AFTER_AND_CGP, which has one
// tile in the bag, with the options rlamc_options, evaluates a play that
// stops every bingo of the opponent's, and the play it chooses in *chosen,
// which the caller frees.
static bool rlamc_test_samples_block(const char *rlamc_options, char **chosen) {
  const char *const blocks[] = {"M14 ET", "M14 EE", "M14 EA", "M14 EN"};
  return rlamc_test_samples_any(
      "cgp " ANNO51701_AFTER_AND_CGP, rlamc_options, blocks,
      (int)(sizeof(blocks) / sizeof(blocks[0])), chosen);
}

// With one tile in the bag, the first pool of the depth 1 search holds the
// plays that leave the opponent the lowest chance to bingo. At
// ANNO51701_AFTER_AND_CGP only M14 ET, EE, EA and EN stop all six of the
// opponent's eight bingoing racks; they score 5 and rank 283rd to 348th of
// 398 by static equity. At seed 1 the search with them chooses M14 EN, and
// a search without them never samples one and passes.
static void test_rlamc_bingo_seeds(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  char *with_seeds = NULL;
  const bool sampled_with_seeds =
      rlamc_test_samples_block("-rlamc true -rlamccache false", &with_seeds);
  assert(sampled_with_seeds);
  assert(strcmp(with_seeds, "M14 EN") == 0);
  free(with_seeds);
  char *without_seeds = NULL;
  const bool sampled_without_seeds = rlamc_test_samples_block(
      "-rlamc true -rlamccache false -rlamcbingo 0", &without_seeds);
  assert(!sampled_without_seeds);
  assert(strcmp(without_seeds, "pass") == 0);
  free(without_seeds);
}

// -rlamcbingobag sets the most tiles in the bag at which the bingo seeds
// apply. At ANNO51701_AFTER_AND_BAG2_CGP, with two tiles in the bag, the
// play of lowest bingo chance after 14G HANGE(D) is M14 EA, 161st of 229 by
// static equity: the search tries it with -rlamcbingobag 2 and, at seed 1,
// chooses M14 AG, which also leaves 4 of 36 racks a bingo. By default, which
// seeds at one tile only, it never tries M14 EA and passes.
static void test_rlamc_bingo_bag(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  const char *const seed[] = {"M14 EA"};
  char *chosen = NULL;
  const bool sampled_at_two = rlamc_test_samples_any(
      "cgp " ANNO51701_AFTER_AND_BAG2_CGP,
      "-rlamc true -rlamccache false -rlamcbingobag 2", seed, 1, &chosen);
  assert(sampled_at_two);
  assert(strcmp(chosen, "M14 AG") == 0);
  free(chosen);
  const bool sampled_at_one =
      rlamc_test_samples_any("cgp " ANNO51701_AFTER_AND_BAG2_CGP,
                             "-rlamc true -rlamccache false", seed, 1, &chosen);
  assert(!sampled_at_one);
  assert(strcmp(chosen, "pass") == 0);
  free(chosen);
}

// -rlamcsplits: with one tile in the bag, the depth 1 search plays each play
// once for each of the 8 ways the tiles the player on turn cannot see can lie
// between the bag and the other rack. At MALTA24_AFTER_GOD_CGP, by the
// pre-endgame rule, 18 of Will's 394 plays win in every split, among them 2H
// (O)VERT, while the top static play, 14B J(A) for 36, and the plays near it
// lose 2 of the 8: the other rack bingos. The search's random rollouts, 4 a
// play a round, often miss those 2, and at seed 1 it chooses F2 V(A)MP, which
// loses them too; with the splits it chooses 2H (O)VERT.
static void test_rlamc_split_rollouts(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  const char *const block[] = {"2H (O)VERT"};
  char *chosen = NULL;
  const bool sampled_with_splits = rlamc_test_samples_any(
      "cgp " MALTA24_AFTER_GOD_CGP, "-rlamc true -rlamcsplits true", block, 1,
      &chosen);
  assert(sampled_with_splits);
  assert(strcmp(chosen, "2H (O)VERT") == 0);
  free(chosen);
  (void)rlamc_test_samples_any("cgp " MALTA24_AFTER_GOD_CGP,
                               "-rlamc true -rlamcsplits false", block, 1,
                               &chosen);
  assert(strcmp(chosen, "F2 V(A)MP") == 0);
  free(chosen);
}

static void rlamc_test_check_empty_fit(const RlamcTestGapProbe *probe);

// The plays a depth 1 LAMC search of 60822's position with the options
// rlamc_options evaluates, and the most rollouts it gives one, at seed 1; with
// empty_bag, of the position after static plays from it, the other player's
// rack drawn, empty the bag. The plays the player on turn has there are in
// *num_plays.
static int rlamc_test_evaluated_plays(const char *rlamc_options,
                                      const bool empty_bag, int *most_rollouts,
                                      int *num_plays) {
  RlamcTestGapProbe probe;
  rlamc_test_gap_probe_create_with(&probe, "", "cgp " RLAMC_TEST_60822_CGP,
                                   rlamc_options, false);
  Game *game = config_get_game(probe.config);
  if (empty_bag) {
    game_seed(game, 7);
    draw_to_full_rack(game, 1 - game_get_player_on_turn_index(game));
    MoveList *move_list = move_list_create(1);
    while (bag_get_letters(game_get_bag(game)) > 0) {
      play_move(get_top_equity_move(game, move_list), game, NULL);
    }
    move_list_destroy(move_list);
    assert(!game_over(game));
  }
  rlamc_choose_move(probe.worker, &probe.args, &probe.eval, game, 1, NULL);
  *num_plays = move_list_get_count(rlamc_get_plays(probe.worker));
  const int num_evaluated = rlamc_get_num_evaluated(probe.worker);
  if (empty_bag) {
    rlamc_test_check_empty_fit(&probe);
  }
  *most_rollouts = 0;
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    int count = 0;
    double sum = 0.0;
    double squares = 0.0;
    rlamc_get_play_samples(probe.worker,
                           rlamc_get_evaluated(probe.worker, eval_idx), &count,
                           &sum, &squares);
    if (count > *most_rollouts) {
      *most_rollouts = count;
    }
  }
  rlamc_test_gap_probe_destroy(&probe);
  return num_evaluated;
}

// At an empty bag, RLAMC_EMPTY_BAG_SAMPLES and RLAMC_EMPTY_BAG_POOL_SIZE take
// the place of m and pool: the three rounds evaluate 16 plays, then 13 new
// ones each (keep 3), 42 plays, none given more than one rollout a round,
// whatever m and pool are. With tiles in the bag, m and pool hold: the
// default pool of 8 and 5 new plays a round, at most 18.
static void test_rlamc_lamc_empty_bag_pool(void) {
  int most_rollouts = 0;
  int num_plays = 0;
  const int empty = rlamc_test_evaluated_plays(
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamccache false", true,
      &most_rollouts, &num_plays);
  assert(num_plays > 42 && empty == 42 && most_rollouts <= 3);
  const int one_round =
      rlamc_test_evaluated_plays("-rlamc true -rlamcplies 0 -rlamcsearch lamc "
                                 "-rlamcrounds 1 -rlamccache false",
                                 true, &most_rollouts, &num_plays);
  assert(one_round == RLAMC_EMPTY_BAG_POOL_SIZE && most_rollouts == 1);
  const int other_settings = rlamc_test_evaluated_plays(
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamcsamples 6 -rlamcpool "
      "4 -rlamccache false",
      true, &most_rollouts, &num_plays);
  assert(other_settings == 42 && most_rollouts <= 3);
  const int tiles = rlamc_test_evaluated_plays(
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamccache false", false,
      &most_rollouts, &num_plays);
  assert(tiles <= 18 && most_rollouts > 3);
}

// A probe for a depth 1 LAMC search (-rlamcsearch lamc) of the position of cgp
// (a cgp command) with the RLAMC options given, on the probe's worker. The
// caller destroys the probe.
static void rlamc_test_lamc_probe_create(RlamcTestGapProbe *probe,
                                         const char *cgp,
                                         const char *rlamc_options) {
  rlamc_test_gap_probe_create_with(probe, "", cgp, rlamc_options, false);
  assert(probe->args.levels[0].lamc_search);
  assert(!probe->args.levels[0].decision_cache);
}

// The evaluated play of the probe's last LAMC search with the best value: by
// the surrogate's posterior mean, or with raw by the mean of its own
// rollouts.
static int rlamc_test_lamc_best(RlamcTestGapProbe *probe, const bool raw) {
  int best = -1;
  double best_value = -INFINITY;
  for (int eval_idx = 0; eval_idx < rlamc_get_num_evaluated(probe->worker);
       eval_idx++) {
    const int play_idx = rlamc_get_evaluated(probe->worker, eval_idx);
    double value = 0.0;
    if (raw) {
      int count = 0;
      double sum = 0.0;
      double squares = 0.0;
      rlamc_get_play_samples(probe->worker, play_idx, &count, &sum, &squares);
      assert(count > 0);
      value = sum / count;
    } else {
      rlamc_get_posterior(probe->worker, play_idx, &value, NULL);
    }
    if (value > best_value) {
      best_value = value;
      best = play_idx;
    }
  }
  return best;
}

// A depth 1 LAMC search chooses by its surrogate: the evaluated play of best
// posterior mean, not the play whose own few
// rollouts ran best. The surrogate's shrinkage is what keeps a play with a
// few lucky rollouts from winning. At this bag-6 position the surrogate
// chooses plays other than the top static one at some seeds, and the two
// rankings choose different plays at most seeds; at every seed the search
// chooses the surrogate's.
static void test_rlamc_lamc_chooses_by_posterior(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(
      &probe, "cgp " RLAMC_TEST_BAG6_CGP,
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamccache false");
  int raw_differs = 0;
  int switches = 0;
  for (uint64_t seed = 1; seed <= RLAMC_TEST_LAMC_SEEDS; seed++) {
    const Move *chosen = rlamc_choose_move(probe.worker, &probe.args,
                                           &probe.eval, probe.game, seed, NULL);
    const MoveList *plays = rlamc_get_plays(probe.worker);
    const int posterior_best = rlamc_test_lamc_best(&probe, false);
    const int raw_best = rlamc_test_lamc_best(&probe, true);
    if (getenv("RLAMC_TEST_DEBUG")) {
      (void)fprintf(stderr, "POSTERIOR seed %d posterior %d raw %d\n",
                    (int)seed, posterior_best, raw_best);
    }
    assert(compare_moves_without_equity(
               chosen, move_list_get_move(plays, posterior_best), true) == -1);
    raw_differs += raw_best != posterior_best ? 1 : 0;
    switches += posterior_best != 0 ? 1 : 0;
  }
  assert(raw_differs > RLAMC_TEST_LAMC_SEEDS / 2);
  assert(switches > 0);
  rlamc_test_gap_probe_destroy(&probe);
}

// The first pool of a depth 1 LAMC search: the top RLAMC_STATIC_SEEDS plays by
// static equity, then plays chosen one at a time as far as possible in the
// play embedding from those chosen before, so that the first fit sees plays
// unlike the top static ones. After one round the evaluated plays are that
// pool, in the order it was chosen. Each farthest pick is checked by brute
// force over the search's embedding: it is at least as far from the plays
// chosen before it as any play not yet chosen.
static void test_rlamc_lamc_first_pool_spreads(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(&probe, "cgp " JOSH2_CGP,
                               "-rlamc true -rlamcplies 0 -rlamcsearch lamc "
                               "-rlamcrounds 1 -rlamccache false");
  const int pool_size = probe.args.levels[0].pool_size;
  const int num_seeds = RLAMC_STATIC_SEEDS;
  assert(num_seeds > 1 && num_seeds < pool_size);
  rlamc_choose_move(probe.worker, &probe.args, &probe.eval, probe.game, 1,
                    NULL);
  const MoveList *plays = rlamc_get_plays(probe.worker);
  const int num_plays = move_list_get_count(plays);
  assert(num_plays > pool_size);
  assert(rlamc_get_num_evaluated(probe.worker) == pool_size);
  // The seeds: the plays best by static equity, which the search numbers
  // first.
  for (int seed_idx = 0; seed_idx < num_seeds; seed_idx++) {
    assert(rlamc_get_evaluated(probe.worker, seed_idx) == seed_idx);
    for (int play_idx = num_seeds; play_idx < num_plays; play_idx++) {
      assert(move_get_equity(move_list_get_move(plays, seed_idx)) >=
             move_get_equity(move_list_get_move(plays, play_idx)));
    }
  }
  const int num_columns = rlamc_get_num_columns(probe.worker);
  assert(num_columns > 0);
  bool *is_chosen = calloc_or_die((size_t)num_plays, sizeof(bool));
  double *min_distance = malloc_or_die(sizeof(double) * (size_t)num_plays);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    min_distance[play_idx] = INFINITY;
  }
  for (int pick = 0; pick < pool_size; pick++) {
    const int chosen = rlamc_get_evaluated(probe.worker, pick);
    assert(!is_chosen[chosen]);
    if (pick >= num_seeds) {
      double farthest = -1.0;
      for (int play_idx = 0; play_idx < num_plays; play_idx++) {
        if (!is_chosen[play_idx] && min_distance[play_idx] > farthest) {
          farthest = min_distance[play_idx];
        }
      }
      assert(min_distance[chosen] > 0.0);
      assert(min_distance[chosen] >=
             farthest - RLAMC_TEST_DISTANCE_TOLERANCE * (1.0 + farthest));
    }
    is_chosen[chosen] = true;
    const double *chosen_row = rlamc_get_embedding_row(probe.worker, chosen);
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      const double *row = rlamc_get_embedding_row(probe.worker, play_idx);
      double distance = 0.0;
      for (int column = 0; column < num_columns; column++) {
        const double diff = row[column] - chosen_row[column];
        distance += diff * diff;
      }
      if (distance < min_distance[play_idx]) {
        min_distance[play_idx] = distance;
      }
    }
  }
  free(min_distance);
  free(is_chosen);
  rlamc_test_gap_probe_destroy(&probe);
}

// A depth 1 LAMC search's fit takes each evaluated play's noise variance to
// be the rollout variance pooled over the evaluated plays (each play's
// sample variance, weighted by its degrees of freedom) over the play's
// rollouts. That estimate sets how far the surrogate follows the rollouts
// rather than the line in static equity. Here it is recomputed from each
// play's rollouts, and it is far from the variance assumed before any play
// has two rollouts.
static void test_rlamc_lamc_noise_is_pooled_variance(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(
      &probe, "cgp " JOSH2_CGP,
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamccache false");
  assert(probe.args.levels[0].num_samples > 1);
  for (uint64_t seed = 1; seed <= RLAMC_TEST_LAMC_SEEDS; seed++) {
    rlamc_choose_move(probe.worker, &probe.args, &probe.eval, probe.game, seed,
                      NULL);
    const int num_evaluated = rlamc_get_num_evaluated(probe.worker);
    double pooled_squares = 0.0;
    double pooled_dof = 0.0;
    for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
      int count = 0;
      double sum = 0.0;
      double squares = 0.0;
      rlamc_get_play_samples(probe.worker,
                             rlamc_get_evaluated(probe.worker, eval_idx),
                             &count, &sum, &squares);
      if (count > 1) {
        const double mean = sum / count;
        const double variance =
            (squares - count * mean * mean) / (double)(count - 1);
        pooled_squares += (variance > 0.0 ? variance : 0.0) * (count - 1);
        pooled_dof += count - 1;
      }
    }
    assert(pooled_dof > 0.0);
    const double rollout_variance = pooled_squares / pooled_dof;
    if (getenv("RLAMC_TEST_DEBUG")) {
      (void)fprintf(stderr, "POOLED seed %d variance %g\n", (int)seed,
                    rollout_variance);
    }
    assert(fabs(rollout_variance - RLAMC_TEST_ASSUMED_VARIANCE) >
           RLAMC_TEST_VARIANCE_GAP);
    for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
      int count = 0;
      double sum = 0.0;
      double squares = 0.0;
      rlamc_get_play_samples(probe.worker,
                             rlamc_get_evaluated(probe.worker, eval_idx),
                             &count, &sum, &squares);
      const double expected = rollout_variance / count;
      const double noise = rlamc_get_noise(probe.worker, eval_idx);
      assert(fabs(noise - expected) <= RLAMC_TEST_NOISE_TOLERANCE * expected);
    }
  }
  rlamc_test_gap_probe_destroy(&probe);
}

// The count plays of the probe's last LAMC search not marked in is_evaluated
// with the highest bound, the surrogate's posterior mean plus beta standard
// deviations, highest first, in top_plays. Ties go to the play first by
// static equity.
static void rlamc_test_top_bounds(RlamcTestGapProbe *probe,
                                  const bool *is_evaluated, const double beta,
                                  const int count, int *top_plays) {
  const int num_plays = move_list_get_count(rlamc_get_plays(probe->worker));
  double *bounds = malloc_or_die(sizeof(double) * (size_t)num_plays);
  bool *is_taken = malloc_or_die(sizeof(bool) * (size_t)num_plays);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    is_taken[play_idx] = is_evaluated[play_idx];
    bounds[play_idx] = -INFINITY;
    if (is_evaluated[play_idx]) {
      continue;
    }
    double mean = 0.0;
    double variance = 0.0;
    rlamc_get_posterior(probe->worker, play_idx, &mean, &variance);
    bounds[play_idx] = mean + beta * sqrt(variance > 0.0 ? variance : 0.0);
  }
  for (int rank = 0; rank < count; rank++) {
    int best = -1;
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      if (!is_taken[play_idx] &&
          (best < 0 || bounds[play_idx] > bounds[best])) {
        best = play_idx;
      }
    }
    assert(best >= 0);
    top_plays[rank] = best;
    is_taken[best] = true;
  }
  free(is_taken);
  free(bounds);
}

// The prior line of the probe's last LAMC search, fit here to the evaluated
// plays' means by least squares, each weighted by its precision (1 over the
// noise variance of the fit) with weighted, or all alike without, and with
// the slope held at 0 or above, as rlamc_fit holds it.
static void rlamc_test_fit_prior_line(const RlamcTestGapProbe *probe,
                                      const bool weighted, double *intercept,
                                      double *slope) {
  const int num_evaluated = rlamc_get_num_evaluated(probe->worker);
  double weight_sum = 0.0;
  double equity_sum = 0.0;
  double value_sum = 0.0;
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    const int play_idx = rlamc_get_evaluated(probe->worker, eval_idx);
    int count = 0;
    double sum = 0.0;
    double squares = 0.0;
    rlamc_get_play_samples(probe->worker, play_idx, &count, &sum, &squares);
    assert(count > 0);
    const double weight =
        weighted ? 1.0 / rlamc_get_noise(probe->worker, eval_idx) : 1.0;
    weight_sum += weight;
    equity_sum += weight * rlamc_get_static_equity(probe->worker, play_idx);
    value_sum += weight * sum / count;
  }
  const double equity_mean = equity_sum / weight_sum;
  const double value_mean = value_sum / weight_sum;
  double covariance = 0.0;
  double equity_variance = 0.0;
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    const int play_idx = rlamc_get_evaluated(probe->worker, eval_idx);
    int count = 0;
    double sum = 0.0;
    double squares = 0.0;
    rlamc_get_play_samples(probe->worker, play_idx, &count, &sum, &squares);
    const double weight =
        weighted ? 1.0 / rlamc_get_noise(probe->worker, eval_idx) : 1.0;
    const double equity_diff =
        rlamc_get_static_equity(probe->worker, play_idx) - equity_mean;
    covariance += weight * equity_diff * (sum / count - value_mean);
    equity_variance += weight * equity_diff * equity_diff;
  }
  *slope = equity_variance > 0.0 && covariance > 0.0
               ? covariance / equity_variance
               : 0.0;
  *intercept = value_mean - *slope * equity_mean;
}

// A depth 1 LAMC search's prior mean is a line in static equity, fit to the
// evaluated plays' means by least squares weighted by each mean's precision,
// so that a play kept and sampled in every round counts for more than one
// first sampled in the last. After the search's rounds the evaluated plays'
// rollout counts differ; at each seed the line is fit here from the
// worker's samples and noise and compared with the search's. At some seeds
// the line fit with every play weighted alike differs from it.
static void test_rlamc_lamc_prior_line_weighted(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(
      &probe, "cgp " JOSH2_CGP,
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamccache false");
  assert(probe.args.levels[0].rounds > 1);
  int unweighted_differs = 0;
  for (uint64_t seed = 1; seed <= RLAMC_TEST_LAMC_SEEDS; seed++) {
    rlamc_choose_move(probe.worker, &probe.args, &probe.eval, probe.game, seed,
                      NULL);
    const int num_evaluated = rlamc_get_num_evaluated(probe.worker);
    int fewest = 0;
    int most = 0;
    for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
      int count = 0;
      double sum = 0.0;
      double squares = 0.0;
      rlamc_get_play_samples(probe.worker,
                             rlamc_get_evaluated(probe.worker, eval_idx),
                             &count, &sum, &squares);
      fewest = eval_idx == 0 || count < fewest ? count : fewest;
      most = count > most ? count : most;
    }
    assert(fewest < most);
    double fitted_intercept = 0.0;
    double fitted_slope = 0.0;
    rlamc_get_prior_line(probe.worker, &fitted_intercept, &fitted_slope);
    double intercept = 0.0;
    double slope = 0.0;
    rlamc_test_fit_prior_line(&probe, true, &intercept, &slope);
    assert(fabs(intercept - fitted_intercept) <=
           RLAMC_TEST_LINE_TOLERANCE * (1.0 + fabs(intercept)));
    assert(fabs(slope - fitted_slope) <=
           RLAMC_TEST_LINE_TOLERANCE * (1.0 + fabs(slope)));
    double unweighted_intercept = 0.0;
    double unweighted_slope = 0.0;
    rlamc_test_fit_prior_line(&probe, false, &unweighted_intercept,
                              &unweighted_slope);
    if (getenv("RLAMC_TEST_DEBUG")) {
      (void)fprintf(stderr,
                    "WLS seed %d counts %d-%d line %g %g unweighted %g %g\n",
                    (int)seed, fewest, most, intercept, slope,
                    unweighted_intercept, unweighted_slope);
    }
    if (fabs(unweighted_intercept - intercept) > RLAMC_TEST_LINE_GAP ||
        fabs(unweighted_slope - slope) > RLAMC_TEST_LINE_GAP) {
      unweighted_differs++;
    }
  }
  assert(unweighted_differs > 0);
  rlamc_test_gap_probe_destroy(&probe);
}

// The surrogate of the probe's last LAMC search refit here by gp.h, from the
// worker's own data: each evaluated play's mean less the search's prior line,
// with the search's noise variances, at the play's embedding row, by a
// Gaussian process whose length scale is chosen among the num_multiples
// multiples by marginal likelihood. Writes the refit's mean at every play to
// means and returns the fit's log marginal likelihood.
static double rlamc_test_refit(const RlamcTestGapProbe *probe,
                               const double *multiples, const int num_multiples,
                               double *means) {
  const RlamcWorker *worker = probe->worker;
  const int num_plays = move_list_get_count(rlamc_get_plays(worker));
  const int num_columns = rlamc_get_num_columns(worker);
  const int num_evaluated = rlamc_get_num_evaluated(worker);
  double intercept = 0.0;
  double slope = 0.0;
  rlamc_get_prior_line(worker, &intercept, &slope);
  double *points = malloc_or_die(sizeof(double) * (size_t)num_evaluated *
                                 (size_t)num_columns);
  double *values = malloc_or_die(sizeof(double) * (size_t)num_evaluated);
  double *noise = malloc_or_die(sizeof(double) * (size_t)num_evaluated);
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    const int play_idx = rlamc_get_evaluated(worker, eval_idx);
    int count = 0;
    double sum = 0.0;
    double squares = 0.0;
    rlamc_get_play_samples(worker, play_idx, &count, &sum, &squares);
    assert(count > 0);
    values[eval_idx] =
        sum / count -
        (intercept + slope * rlamc_get_static_equity(worker, play_idx));
    noise[eval_idx] = rlamc_get_noise(worker, eval_idx);
    memcpy(points + (ptrdiff_t)eval_idx * num_columns,
           rlamc_get_embedding_row(worker, play_idx),
           sizeof(double) * (size_t)num_columns);
  }
  double *inverse_length_scales =
      malloc_or_die(sizeof(double) * (size_t)num_columns);
  for (int column = 0; column < num_columns; column++) {
    inverse_length_scales[column] = 1.0 / RLAMC_TEST_LENGTH_SCALE;
  }
  GaussianProcess *gp = gp_create(num_evaluated, num_columns);
  const bool fitted = gp_fit_by_likelihood(
      gp, GP_KERNEL_MATERN52, inverse_length_scales, multiples, num_multiples,
      points, values, noise, num_evaluated);
  assert(fitted);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    double residual = 0.0;
    gp_predict(gp, rlamc_get_embedding_row(worker, play_idx), &residual, NULL);
    means[play_idx] = intercept +
                      slope * rlamc_get_static_equity(worker, play_idx) +
                      residual;
  }
  const double log_likelihood = gp_get_log_marginal_likelihood(gp);
  gp_destroy(gp);
  free(inverse_length_scales);
  free(noise);
  free(values);
  free(points);
  return log_likelihood;
}

// The largest difference over the plays the probe's last LAMC search never
// sampled between means and the search's posterior means.
static double rlamc_test_unsampled_gap(const RlamcTestGapProbe *probe,
                                       const double *means) {
  const int num_plays = move_list_get_count(rlamc_get_plays(probe->worker));
  double largest = 0.0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    int count = 0;
    double sum = 0.0;
    double squares = 0.0;
    rlamc_get_play_samples(probe->worker, play_idx, &count, &sum, &squares);
    if (count > 0) {
      continue;
    }
    double mean = 0.0;
    rlamc_get_posterior(probe->worker, play_idx, &mean, NULL);
    const double gap = fabs(means[play_idx] - mean);
    largest = gap > largest ? gap : largest;
  }
  return largest;
}

// Even when the decision used exact values, inspection must return the
// final round's posterior. Unsampled plays have no twin offset.
static void rlamc_test_check_empty_fit(const RlamcTestGapProbe *probe) {
  const int num_plays = move_list_get_count(rlamc_get_plays(probe->worker));
  assert(num_plays > rlamc_get_num_evaluated(probe->worker));
  double *means = malloc_or_die(sizeof(double) * (size_t)num_plays);
  (void)rlamc_test_refit(probe, rlamc_test_length_multiples,
                         RLAMC_TEST_LENGTH_MULTIPLES, means);
  assert(rlamc_test_unsampled_gap(probe, means) < RLAMC_TEST_REFIT_TOLERANCE);
  free(means);
}

// Each depth 1 LAMC fit chooses its length scale among multiples of the
// configured one by marginal likelihood, as Phase 1's fit does. At each seed
// the search's surrogate is refit here from the worker's own data by gp.h
// directly, over the three multiples, and the search's posterior means at
// the plays it never sampled match the refit's. At this late position (bag
// 3) the best multiple alone by likelihood is 2 at most seeds and 0.5 at
// another, so a grid without either could not choose as the search does,
// and at some of them a fit held to 1 times the length scale predicts the
// unsampled plays otherwise.
static void test_rlamc_lamc_fit_chooses_length_scale(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(
      &probe,
      "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
      "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
      "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21",
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamccache false");
  assert(bag_get_letters(game_get_bag(probe.game)) == 3);
  int best_counts[RLAMC_TEST_LENGTH_MULTIPLES] = {0};
  int configured_differs = 0;
  for (uint64_t seed = 1; seed <= RLAMC_TEST_LAMC_SEEDS; seed++) {
    rlamc_choose_move(probe.worker, &probe.args, &probe.eval, probe.game, seed,
                      NULL);
    const int num_plays = move_list_get_count(rlamc_get_plays(probe.worker));
    assert(num_plays > rlamc_get_num_evaluated(probe.worker));
    double *means = malloc_or_die(sizeof(double) * (size_t)num_plays);
    (void)rlamc_test_refit(&probe, rlamc_test_length_multiples,
                           RLAMC_TEST_LENGTH_MULTIPLES, means);
    const double refit_gap = rlamc_test_unsampled_gap(&probe, means);
    int best_multiple = -1;
    double best_likelihood = -INFINITY;
    double configured_gap = 0.0;
    for (int multiple_idx = 0; multiple_idx < RLAMC_TEST_LENGTH_MULTIPLES;
         multiple_idx++) {
      const double likelihood = rlamc_test_refit(
          &probe, rlamc_test_length_multiples + multiple_idx, 1, means);
      if (likelihood > best_likelihood) {
        best_likelihood = likelihood;
        best_multiple = multiple_idx;
      }
      if (rlamc_test_length_multiples[multiple_idx] == 1.0) {
        configured_gap = rlamc_test_unsampled_gap(&probe, means);
      }
    }
    free(means);
    assert(best_multiple >= 0);
    if (getenv("RLAMC_TEST_DEBUG")) {
      (void)fprintf(stderr,
                    "LENGTH seed %d refit gap %g best multiple %g gap at 1 "
                    "%g\n",
                    (int)seed, refit_gap,
                    rlamc_test_length_multiples[best_multiple], configured_gap);
    }
    assert(refit_gap < RLAMC_TEST_REFIT_TOLERANCE);
    best_counts[best_multiple]++;
    if (rlamc_test_length_multiples[best_multiple] != 1.0 &&
        configured_gap > RLAMC_TEST_REFIT_GAP) {
      configured_differs++;
    }
  }
  for (int multiple_idx = 0; multiple_idx < RLAMC_TEST_LENGTH_MULTIPLES;
       multiple_idx++) {
    if (rlamc_test_length_multiples[multiple_idx] != 1.0) {
      assert(best_counts[multiple_idx] > 0);
    }
  }
  assert(configured_differs > 0);
  rlamc_test_gap_probe_destroy(&probe);
}

// After a round, a depth 1 LAMC search keeps its RLAMC_KEEP best evaluated
// plays by the surrogate's mean and fills the rest of the next pool with the
// unevaluated plays of highest upper confidence bound (the surrogate's mean
// plus RLAMC_UCB_BETA standard deviations), highest first. The state after r
// rounds is an r-round search's; the plays an (r+1)-round search with the
// same seed keeps and adds are checked against a brute-force ranking of
// every play by that state, which also checks the scan that skips plays
// whose bound cannot reach the pool. After the first round the surrogate is
// often nearly flat, its deviation the same at every play, so later rounds
// are checked too: at some of them, ranking by the lower bound (the mean
// less RLAMC_UCB_BETA deviations) would add other plays.
static void test_rlamc_lamc_rounds_propose_by_upper_bound(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(
      &probe, "cgp " JOSH2_CGP,
      "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamccache false");
  const RlamcSettings *level = &probe.args.levels[0];
  const int pool_size = level->pool_size;
  const int keep = RLAMC_KEEP;
  const int num_new = pool_size - keep;
  const int samples_each = level->num_samples;
  assert(keep > 0 && num_new > 0);
  int bounds_differ = 0;
  int *first_evaluated = malloc_or_die(sizeof(int) * RLAMC_MAX_EVALUATED);
  int *first_counts = malloc_or_die(sizeof(int) * RLAMC_MAX_EVALUATED);
  double *means = malloc_or_die(sizeof(double) * RLAMC_MAX_EVALUATED);
  bool *kept = malloc_or_die(sizeof(bool) * RLAMC_MAX_EVALUATED);
  for (uint64_t seed = 1; seed <= RLAMC_TEST_LAMC_SEEDS; seed++) {
    for (int rounds = 1; rounds < RLAMC_TEST_UCB_ROUNDS; rounds++) {
      probe.args.levels[0].rounds = rounds;
      rlamc_choose_move(probe.worker, &probe.args, &probe.eval, probe.game,
                        seed, NULL);
      const int num_plays = move_list_get_count(rlamc_get_plays(probe.worker));
      const int num_evaluated = rlamc_get_num_evaluated(probe.worker);
      assert(num_evaluated == pool_size + (rounds - 1) * num_new);
      assert(num_evaluated + num_new <= RLAMC_MAX_EVALUATED);
      bool *is_evaluated = calloc_or_die((size_t)num_plays, sizeof(bool));
      for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
        const int play_idx = rlamc_get_evaluated(probe.worker, eval_idx);
        first_evaluated[eval_idx] = play_idx;
        is_evaluated[play_idx] = true;
        double sum = 0.0;
        double squares = 0.0;
        rlamc_get_play_samples(probe.worker, play_idx, &first_counts[eval_idx],
                               &sum, &squares);
        rlamc_get_posterior(probe.worker, play_idx, &means[eval_idx], NULL);
        kept[eval_idx] = false;
      }
      // The RLAMC_KEEP best evaluated plays by the surrogate's mean.
      for (int kept_idx = 0; kept_idx < keep; kept_idx++) {
        int best = -1;
        for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
          if (!kept[eval_idx] && (best < 0 || means[eval_idx] > means[best])) {
            best = eval_idx;
          }
        }
        kept[best] = true;
      }
      // The num_new unevaluated plays of highest upper confidence bound,
      // highest first, and of highest lower bound, which a search that
      // proposed by the wrong side of the bound would take.
      int expected_new[RLAMC_MAX_POOL_SIZE];
      rlamc_test_top_bounds(&probe, is_evaluated, RLAMC_UCB_BETA, num_new,
                            expected_new);
      int lower_new[RLAMC_MAX_POOL_SIZE];
      rlamc_test_top_bounds(&probe, is_evaluated, -RLAMC_UCB_BETA, num_new,
                            lower_new);
      free(is_evaluated);
      for (int new_idx = 0; new_idx < num_new; new_idx++) {
        if (lower_new[new_idx] != expected_new[new_idx]) {
          bounds_differ++;
          break;
        }
      }

      // The search with one round more: the same rounds, then that one.
      probe.args.levels[0].rounds = rounds + 1;
      rlamc_choose_move(probe.worker, &probe.args, &probe.eval, probe.game,
                        seed, NULL);
      assert(rlamc_get_num_evaluated(probe.worker) == num_evaluated + num_new);
      for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
        assert(rlamc_get_evaluated(probe.worker, eval_idx) ==
               first_evaluated[eval_idx]);
        int count = 0;
        double sum = 0.0;
        double squares = 0.0;
        rlamc_get_play_samples(probe.worker, first_evaluated[eval_idx], &count,
                               &sum, &squares);
        assert(count ==
               first_counts[eval_idx] + (kept[eval_idx] ? samples_each : 0));
      }
      for (int new_idx = 0; new_idx < num_new; new_idx++) {
        assert(rlamc_get_evaluated(probe.worker, num_evaluated + new_idx) ==
               expected_new[new_idx]);
      }
    }
  }
  free(kept);
  free(means);
  free(first_counts);
  free(first_evaluated);
  if (getenv("RLAMC_TEST_DEBUG")) {
    (void)fprintf(stderr, "BOUNDS differ at %d rounds\n", bounds_differ);
  }
  assert(bounds_differ > 0);
  rlamc_test_gap_probe_destroy(&probe);
}

// A recursive search chooses the play at rollout plies 0 to
// -rlamcplies (-rlamcplies 0 for the reply to the play simulated, -rlamcplies 1
// for that and the play after it), and at no other: with the search at ply 0,
// every play's statistics of ply 0 are not the standard sim's; with it at plies
// 0 and 1, those of ply 0 are the ply 0 search's, and those of ply 1 are not.
static void test_rlamc_searches_named_plies(void) {
  uint64_t standard[2];
  uint64_t first[2];
  uint64_t second[2];
  uint64_t results_hash;
  RlamcTotals totals;
  rlamc_test_sim_fingerprints("-rlamc false", standard, &results_hash, &totals);
  assert(totals.searches == 0);
  rlamc_test_sim_fingerprints(
      "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 3 -rlamcsamples 2 "
      "-rlamchorizon 1 -rlamccache false",
      first, &results_hash, &totals);
  assert(first[0] != standard[0]);
  assert(totals.switched > 0);
  rlamc_test_sim_fingerprints(
      "-rlamc true -rlamcplies 1 -rlamcsearch topk -rlamck 3 -rlamcsamples 2 "
      "-rlamchorizon 1 -rlamccache false",
      second, &results_hash, &totals);
  assert(second[0] == first[0]);
  assert(second[1] != first[1]);
  assert(totals.switched > 0);
}

// The standard sim, with LAMC and recursive rollouts off and no finish,
// pinned to its results (rlamc_test_sim_fingerprints, whose rounding keeps
// the fingerprint the same across compilers and builds). Its rollout loop
// (sim_rollout) also serves both options, so a change for them that moved
// the standard sim's results would show here. The fingerprint was taken at
// lamc-phase1's 18fd0a86, not from main, which could not be built where it
// was taken. A review found the standard sim of the branch at 0fb3089a to
// match main's (b83487f9) exactly: every play, win%, equity, SE and per-ply
// statistic of a 3000-iteration sim of a CSW24 position. Change the
// fingerprint only in a commit that explains why the standard sim's results
// change.
static void test_rlamc_standard_sim_pinned(void) {
  uint64_t ply_hashes[2];
  uint64_t results_hash;
  RlamcTotals totals;
  rlamc_test_sim_fingerprints("-rlamc false", ply_hashes, &results_hash,
                              &totals);
  uint64_t hash = fnv64a_step(results_hash, ply_hashes[0]);
  hash = fnv64a_step(hash, ply_hashes[1]);
  if (getenv("RLAMC_TEST_DEBUG")) {
    (void)fprintf(stderr, "PINNED %llx\n", (unsigned long long)hash);
  }
  assert(hash == RLAMC_TEST_STANDARD_SIM_FINGERPRINT);
}

// What an autoplay run's searches did: LAMC searches and their rollouts,
// recursive searches and their finishes from an empty bag.
typedef struct RlamcTestAutoplayTotals {
  uint64_t lamc_searches;
  uint64_t lamc_rollouts;
  uint64_t rlamc_searches;
  uint64_t rlamc_finishes;
} RlamcTestAutoplayTotals;

// One game pair of autoplay with the players' settings players, both players
// simming once the bag holds at most 7 tiles and playing static equity's
// best before then. Every turn plays static equity's best
// (autoplay_set_bench_static_move), so every run plays the same games
// whatever the sims find.
static RlamcTestAutoplayTotals rlamc_test_autoplay(const char *players) {
  char *settings = get_formatted_string(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -pl1 2 -pl2 2 -numplays 3 -minplayiterations 5 -scond "
      "none -tlim 0 -sinfer false -apstaticbag 7 -lamcpool 8 -lamcmaxbag 100 "
      "-lamcfinalstatic 1 "
      "-savesettings false -autosavegcg false -hr false %s",
      players);
  Config *config = config_create_or_die(settings);
  free(settings);
  lamc_totals_reset();
  rlamc_totals_reset();
  autoplay_set_bench_static_move(true);
  load_and_exec_config_or_die(config, "autoplay games 1 -gp true -seed 5");
  autoplay_set_bench_static_move(false);
  const LamcTotals lamc_totals = lamc_get_totals();
  const RlamcTotals rlamc_totals = rlamc_get_totals();
  config_destroy(config);
  const RlamcTestAutoplayTotals totals = {
      .lamc_searches = lamc_totals.searches,
      .lamc_rollouts = lamc_totals.explore_rollouts,
      .rlamc_searches = rlamc_totals.searches,
      .rlamc_finishes = rlamc_totals.finishes,
  };
  return totals;
}

// Every game-pair result for LAMC and recursive rollouts rests on each
// player's settings (-lamc1/-lamc2, -rlamc1/-rlamc2, -sfinish1/-sfinish2,
// with the -rlamc* settings they share)
// reaching that player's sims, and only them, though both players' sims
// share one context. One player has every option on and the other every
// option off, and both sim, in games that are the same in every run (see
// rlamc_test_autoplay). The searches happen, the recursive ones finish games
// (which they do only with the finish on), and they happen on the turns of
// the player with the options on alone: changing the other player's
// iterations, which would change the searches of its turns, changes none.
static void test_rlamc_autoplay_player_settings(void) {
  const char *settings = "-rlamcplies 0 -rlamcsearch topk -rlamck 2 "
                         "-rlamcsamples 1 -rlamchorizon 1 -rlamccache false";
  for (int on_idx = 0; on_idx < 2; on_idx++) {
    const int off_idx = 1 - on_idx;
    RlamcTestAutoplayTotals totals[2];
    for (int run_idx = 0; run_idx < 2; run_idx++) {
      char *players = get_formatted_string(
          "%s -lamc%d true -rlamc%d true -sfinish%d true -i%d 40 "
          "-lamc%d false -rlamc%d false -sfinish%d false -i%d %d",
          settings, on_idx + 1, on_idx + 1, on_idx + 1, on_idx + 1, off_idx + 1,
          off_idx + 1, off_idx + 1, off_idx + 1, run_idx == 0 ? 40 : 70);
      totals[run_idx] = rlamc_test_autoplay(players);
      free(players);
    }
    assert(totals[0].lamc_searches > 0);
    assert(totals[0].lamc_rollouts > 0);
    assert(totals[0].rlamc_searches > 0);
    assert(totals[0].rlamc_finishes > 0);
    assert(totals[1].lamc_searches == totals[0].lamc_searches);
    assert(totals[1].lamc_rollouts == totals[0].lamc_rollouts);
    assert(totals[1].rlamc_searches == totals[0].rlamc_searches);
    assert(totals[1].rlamc_finishes == totals[0].rlamc_finishes);
  }
}

// A config with the settings given and none of the test defaults
// (config_create_default_test sets the per-play minimum).
static Config *rlamc_test_plain_config(const char *settings) {
  ErrorStack *error_stack = error_stack_create();
  const ConfigArgs args = {.data_paths = DEFAULT_TEST_DATA_PATH,
                           .settings_filename = DEFAULT_TEST_SETTINGS_FILENAME,
                           .use_wmp = true};
  Config *config = config_create(&args, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  char *command = get_formatted_string(
      "set -lex CSW21 -wmp true -savesettings false -hr false %s", settings);
  load_and_exec_config_or_die(config, command);
  free(command);
  return config;
}

// The per-play minimum and time limit of a sim of JOSH2_CGP with the
// settings given.
static void rlamc_test_sim_defaults(const char *settings,
                                    uint64_t *sample_minimum,
                                    double *time_limit_seconds) {
  Config *config = rlamc_test_plain_config(settings);
  load_and_exec_config_or_die(config, "cgp " JOSH2_CGP);
  load_and_exec_config_or_die(config, "gen");
  SimArgs sim_args;
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &sim_args);
  *sample_minimum = sim_args.bai_options.sample_minimum;
  *time_limit_seconds = sim_args.bai_options.time_limit_seconds;
  config_destroy(config);
}

// With RLAMC on, a sim takes RLAMC's own per-play minimum and time limit for
// the values the user has not set; a value the user sets wins, also when it
// is the standard sim's, but a value refused is not; and with RLAMC off the
// sim keeps the standard defaults.
static void test_rlamc_sim_defaults(void) {
  uint64_t standard_minimum = 0;
  double standard_time_limit = 0.0;
  rlamc_test_sim_defaults("-rlamc false", &standard_minimum,
                          &standard_time_limit);
  assert(standard_minimum == 500 && standard_time_limit == 60.0);
  uint64_t sample_minimum = 0;
  double time_limit = 0.0;
  rlamc_test_sim_defaults("-rlamc true", &sample_minimum, &time_limit);
  assert(sample_minimum == RLAMC_DEFAULT_SIM_MIN_PLAY_ITERATIONS);
  assert(time_limit == RLAMC_DEFAULT_SIM_TIME_LIMIT_SECONDS);
  rlamc_test_sim_defaults("-rlamc true -minplayiterations 20", &sample_minimum,
                          &time_limit);
  assert(sample_minimum == 20);
  assert(time_limit == RLAMC_DEFAULT_SIM_TIME_LIMIT_SECONDS);
  rlamc_test_sim_defaults("-rlamc true -tlim 60 -minplayiterations 500",
                          &sample_minimum, &time_limit);
  assert(sample_minimum == 500 && time_limit == 60.0);
  rlamc_test_sim_defaults("-rlamc false -minplayiterations 20 -tlim 30",
                          &sample_minimum, &time_limit);
  assert(sample_minimum == 20 && time_limit == 30.0);
  // A value set by an earlier command stays the user's.
  Config *config = rlamc_test_plain_config("-tlim 45");
  load_and_exec_config_or_die(config, "set -rlamc true");
  load_and_exec_config_or_die(config, "cgp " JOSH2_CGP);
  load_and_exec_config_or_die(config, "gen");
  SimArgs sim_args;
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &sim_args);
  assert(sim_args.bai_options.time_limit_seconds == 45.0);
  assert(sim_args.bai_options.sample_minimum ==
         RLAMC_DEFAULT_SIM_MIN_PLAY_ITERATIONS);
  config_destroy(config);
  // A refused value is not the user's: the depth 0 search keeps RLAMC's
  // rounds and plays.
  config = rlamc_test_plain_config("-rlamc true");
  assert(get_config_exec_status(config, "set -lamcrounds 0") !=
         ERROR_STATUS_SUCCESS);
  assert(get_config_exec_status(config, "set -lamcevaluated 1") !=
         ERROR_STATUS_SUCCESS);
  // Nor is a value given in a command refused for another option.
  assert(
      get_config_exec_status(config, "set -lamcevaluated 128 -lamcfinal 999") !=
      ERROR_STATUS_SUCCESS);
  assert(get_config_exec_status(config, "set -lamcrounds 12 -lamcstable 0") !=
         ERROR_STATUS_SUCCESS);
  // The refused value is the error reported, not a valid one after it.
  assert(get_config_exec_status(config, "set -lamcpool 1 -lamckeep 4") ==
         ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS);
  // Nor one in a command an option of another group refuses: a refused
  // command changes none of the rollout settings.
  const bool lamc_before = config_get_sim_lamc(config);
  assert(get_config_exec_status(
             config, "set -lamcevaluated 128 -lamcrounds 12 -rlamcpool 1") !=
         ERROR_STATUS_SUCCESS);
  assert(get_config_exec_status(config, "set -lamcrounds 12 -tl1 abc") !=
         ERROR_STATUS_SUCCESS);
  assert(get_config_exec_status(config, "set -lamc true -rlamcpool 1") !=
         ERROR_STATUS_SUCCESS);
  assert(get_config_exec_status(config, "set -rlamcpool 4 -tl1 abc") !=
         ERROR_STATUS_SUCCESS);
  const int static_bag_before = config_get_autoplay_static_bag(config);
  assert(get_config_exec_status(config, "set -apstaticbag 3 -tl1 abc") !=
         ERROR_STATUS_SUCCESS);
  assert(config_get_autoplay_static_bag(config) == static_bag_before);
  assert(config_get_sim_lamc(config) == lamc_before);
  assert(config_get_rlamc_args(config)->levels[0].pool_size ==
         RLAMC_DEFAULT_POOL_SIZE);
  load_and_exec_config_or_die(config, "cgp " JOSH2_CGP);
  load_and_exec_config_or_die(config, "gen");
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &sim_args);
  assert(sim_args.lamc_args.max_rounds == RLAMC_DEFAULT_LAMC_MAX_ROUNDS);
  assert(sim_args.lamc_args.max_evaluated == RLAMC_DEFAULT_LAMC_MAX_EVALUATED);
  assert(sim_args.lamc_args.num_finalists == 0);
  assert(sim_args.lamc_args.max_finalists == RLAMC_DEFAULT_LAMC_MAX_FINALISTS);
  config_destroy(config);
  // RLAMC caps the plays handed on where -lamcfinal is not set; the user's
  // -lamcfinal always stands; with RLAMC off nothing is capped.
  const char *final_settings[] = {"-rlamc true -numplays 100",
                                  "-rlamc true -numplays 100 -lamcfinal 40",
                                  "-rlamc false -numplays 100"};
  const int final_expected[] = {0, 40, 0};
  const int max_expected[] = {RLAMC_DEFAULT_LAMC_MAX_FINALISTS, 0, 0};
  for (int setting_idx = 0; setting_idx < 3; setting_idx++) {
    config = rlamc_test_plain_config(final_settings[setting_idx]);
    load_and_exec_config_or_die(config, "cgp " JOSH2_CGP);
    load_and_exec_config_or_die(config, "gen");
    config_fill_sim_args(config, NULL, NULL, NULL, NULL, &sim_args);
    assert(sim_args.lamc_args.num_finalists == final_expected[setting_idx]);
    assert(sim_args.lamc_args.max_finalists == max_expected[setting_idx]);
    config_destroy(config);
  }
}

// What the rlamc_test_command_sim run saw.
typedef struct RlamcTestCommandRun {
  uint64_t hash;
  // The recursive searches of the command's sim, and of a sim after it.
  uint64_t searches;
  uint64_t later_sim_searches;
  // Whether -rlamc is on after the command.
  bool rlamc_on_after;
} RlamcTestCommandRun;

// Runs command (sim or rsimulate) at a bag-6 position with -rlamc set to rlamc,
// then a sim.
static RlamcTestCommandRun rlamc_test_command_sim(const char *rlamc,
                                                  const char *command) {
  char *settings = get_formatted_string(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 4 -plies 2 -threads 1 -iterations 40 "
      "-minplayiterations 1 -scond none -tlim 0 -seed 7 -sinfer false "
      "-sfinish true -lamc false -savesettings false -hr false %s",
      rlamc);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      config, "cgp VIRGA2O3V3/4BARITONES2/2J4D3GO2/2UMMA1I2HAW2/2D1aL1AG1ON3/"
              "2Y1C3OHO4/4A3PEER3/4BARFI1YE3/4R3K2P3/4EXIT2QUIZ1/4r4WIT1OF/"
              "8LOSE1NU/9E1D1EN/13S1/15 ACEINRS/AEELNTT 326/382 0 -lex CSW21");
  load_and_exec_config_or_die(config, "gen");
  RlamcTestCommandRun run;
  rlamc_totals_reset();
  load_and_exec_config_or_die(config, command);
  run.searches = rlamc_get_totals().searches;
  run.hash = rlamc_test_sim_results_hash(config);
  run.rlamc_on_after = config_get_sim_rlamc(config);
  rlamc_totals_reset();
  load_and_exec_config_or_die(config, "sim");
  run.later_sim_searches = rlamc_get_totals().searches;
  config_destroy(config);
  return run;
}

// The rsimulate command (rs for short) simulates as sim does with -rlamc true,
// with the -rlamc* settings, and leaves -rlamc as it was.
static void test_rlamc_command(void) {
  const RlamcTestCommandRun command_run =
      rlamc_test_command_sim("-rlamc false", "rsimulate");
  const RlamcTestCommandRun sim_run =
      rlamc_test_command_sim("-rlamc true", "sim");
  assert(command_run.searches > 0);
  assert(command_run.hash == sim_run.hash);
  assert(command_run.searches == sim_run.searches);
  assert(!command_run.rlamc_on_after);
  assert(command_run.later_sim_searches == 0);
  assert(sim_run.rlamc_on_after);
  assert(sim_run.later_sim_searches > 0);

  const char *settings = "-rlamc true -rlamcplies 0 -rlamcsearch topk "
                         "-rlamck 2 -rlamcsamples 2 -rlamchorizon 1";
  const RlamcTestCommandRun settings_command_run =
      rlamc_test_command_sim(settings, "rs");
  const RlamcTestCommandRun settings_sim_run =
      rlamc_test_command_sim(settings, "sim");
  assert(settings_command_run.searches > 0);
  assert(settings_command_run.hash == settings_sim_run.hash);
  assert(settings_command_run.hash != command_run.hash);
  assert(settings_command_run.rlamc_on_after);
  assert(settings_command_run.later_sim_searches > 0);
}

void test_rlamc(void) {
  test_rlamc_options();
  test_rlamc_sim_defaults();
  test_rlamc_command();
  test_rlamc_ended_rollout_scored_as_finish();
  test_rlamc_low_bag();
  test_rlamc_bingo_seeds();
  test_rlamc_bingo_bag();
  test_rlamc_split_rollouts();
  test_rlamc_infer_other();
  test_rlamc_pre_endgame_play();
  test_rlamc_pre_endgame_play_finalists();
  test_rlamc_pre_endgame_root_bag();
  test_rlamc_late_game_caches();
  test_rlamc_reused_sim_ctx();
  test_rlamc_unfinished_rollout_values();
  test_rlamc_ended_rollout_values();
  test_rlamc_finish_after_horizon_values();
  test_rlamc_rollouts_redraw_other_rack();
  test_rlamc_caches_match_fresh();
  test_rlamc_decision_cache_matches_fresh();
  test_rlamc_twins_chosen_by_own_rollouts();
  test_rlamc_empty_bag_chosen_by_exact_values();
  test_rlamc_noisy_twins_ranked_by_surrogate();
  test_rlamc_lamc_chooses_by_posterior();
  test_rlamc_lamc_first_pool_spreads();
  test_rlamc_lamc_noise_is_pooled_variance();
  test_rlamc_lamc_rounds_propose_by_upper_bound();
  test_rlamc_lamc_prior_line_weighted();
  test_rlamc_lamc_fit_chooses_length_scale();
  test_rlamc_lamc_empty_bag_pool();
  test_rlamc_searches_named_plies();
  test_rlamc_standard_sim_pinned();
  test_rlamc_autoplay_player_settings();
  // Each set of options gives the same results at 1 and 4 threads: without the
  // depth 0 search, and on the path users run, -lamc true with -sfinish, where
  // the depth 0 search's own rollouts make depth 1 decisions.
  const char *const lamc_off = "-lamc false -iterations 300";
  const char *const lamc_on =
      "-lamc true -lamcpool 8 -lamcfinalstatic 2 -sfinish true -iterations 150";
  const char *const option_sets[][2] = {
      {lamc_off, "-rlamc false"},
      {lamc_off, "-rlamc true"},
      {lamc_off, "-rlamc true -rlamcplies 0 -rlamcsearch topk -rlamck 4 "
                 "-rlamcsamples 3 -rlamchorizon 1 -rlamccache false"},
      {lamc_off, "-rlamc true -rlamcplies 1 -rlamcsearch topk -rlamck 3 "
                 "-rlamcsamples 2 -rlamchorizon 2 -rlamccache false"},
      {lamc_off, "-rlamc true -rlamcplies 1 -rlamcsearch topk -rlamck 4 "
                 "-rlamcsamples 3 -rlamccache true"},
      {lamc_off, "-rlamc true -rlamcplies 0 -rlamcsearch lamc -rlamcsamples 2 "
                 "-rlamcpool 5 -rlamcrounds 3 -rlamccache false"},
      {lamc_off,
       "-rlamc true -rlamcdepth 2 -rlamcplies 0 -rlamcsearch topk -rlamck 3,2 "
       "-rlamcsamples 2,1 -rlamchorizon 1 -rlamccache false,true"},
      {lamc_off,
       "-rlamc true -rlamcdepth 2 -rlamcplies 0 -rlamcsearch lamc,topk -rlamck "
       "6,2 -rlamcsamples 2 -rlamcpool 4 -rlamcrounds 2 -rlamccache true"},
      // The user's defaults, at fewer iterations: the depth 0 search's first
      // round and BAI's minimum.
      {"-lamc true -lamcpool 8 -lamcfinalstatic 2 -sfinish true -iterations 60",
       "-rlamc true"},
      {lamc_on, "-rlamc true -rlamchorizon 1 -rlamcfinish false"},
      {lamc_on, "-rlamc true -rlamcdepth 2 -rlamcplies 0 -rlamcsamples 2,1 "
                "-rlamcpool 4,2 -rlamcrounds 2,1"}};
  for (int options_idx = 0;
       options_idx < (int)(sizeof(option_sets) / sizeof(option_sets[0]));
       options_idx++) {
    const uint64_t one =
        rlamc_test_sim_of(1, "cgp " JOSH2_CGP, option_sets[options_idx][0],
                          option_sets[options_idx][1], NULL);
    const uint64_t several =
        rlamc_test_sim_of(4, "cgp " JOSH2_CGP, option_sets[options_idx][0],
                          option_sets[options_idx][1], NULL);
    assert(one == several);
  }
}

// On demand (rlamcbench): one sim of RB_CGP with RB_SETTINGS, timed, with
// the recursive totals.
void test_rlamc_bench(void) {
  const char *cgp = rcr_env_string(
      "RB_CGP", "15/15/10T4/10AD3/10MO3/5ZEK2EW3/6MITT1N3/7DOWLY3/8POI4/"
                "3ALBUGoS5/15/15/15/15/15 CGILLRS/ 98/167 0");
  const char *settings = rcr_env_string(
      "RB_SETTINGS", "-numplays 10 -plies 2 -threads 2 -iterations 3000 "
                     "-minplayiterations 10 -scond none -tlim 0 -seed 42 "
                     "-lamc true -sfinish true -rlamc true");
  char *full = get_formatted_string(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-sinfer false -savesettings false -hr false %s",
      settings);
  Config *config = rcr_cli_config(full);
  free(full);
  char *load = get_formatted_string("cgp %s", cgp);
  load_and_exec_config_or_die(config, load);
  free(load);
  const int bag = rcr_env_int("RB_BAG", 0);
  if (bag > 0) {
    // A position from a game of static plays, with bag tiles in the bag.
    RcrPosition position;
    rcr_make_positions(config_get_game(config), &position, 1, bag, bag,
                       (uint64_t)rcr_env_int("RB_GAME", 0));
    // The opponent's rack is unknown to the sim.
    return_rack_to_bag(position.game,
                       1 - game_get_player_on_turn_index(position.game));
    char *position_cgp = game_get_cgp(position.game, true);
    game_destroy(position.game);
    game_destroy(position.prev_game);
    load = get_formatted_string("cgp %s", position_cgp);
    printf("RB position: %s\n", position_cgp);
    free(position_cgp);
    load_and_exec_config_or_die(config, load);
    free(load);
  }
  load_and_exec_config_or_die(config, "gen");
  rlamc_totals_reset();
  const double start = (double)ctimer_monotonic_ns() / 1e9;
  load_and_exec_config_or_die(config, "sim");
  const double seconds = (double)ctimer_monotonic_ns() / 1e9 - start;
  const RlamcTotals totals = rlamc_get_totals();
  const SimResults *sim_results = config_get_sim_results(config);
  printf(
      "RB %.3f s, %llu rollouts, RLAMC searches %llu, candidates %.2f, "
      "switched %.1f%%, samples %llu, decision hits %llu, inner searches %llu, "
      "finishes %llu (hits %llu), static rollouts %llu (hits %llu)\n",
      seconds, (unsigned long long)sim_results_get_iteration_count(sim_results),
      (unsigned long long)totals.searches,
      totals.searches ? (double)totals.candidates / (double)totals.searches
                      : 0.0,
      totals.searches
          ? 100.0 * (double)totals.switched / (double)totals.searches
          : 0.0,
      (unsigned long long)totals.samples,
      (unsigned long long)totals.decision_hits,
      (unsigned long long)totals.inner_searches,
      (unsigned long long)totals.finishes,
      (unsigned long long)totals.finish_hits,
      (unsigned long long)totals.static_rollouts,
      (unsigned long long)totals.rollout_hits);
  config_destroy(config);
}

// On demand (rlamctrace): what a depth 1 search chooses, and what its
// choices are worth. Each sample is a position: either the position RT_CGP
// with the rack of its player on turn drawn again from the unseen tiles for
// each sample, or one line of the file RT_CGPS, with its racks as given. The
// recursive search of RT_RLAMC (with RT_SETTINGS for the sim's scoring)
// chooses a play in each, which RT_VALUE_N depth 1 rollouts then value: the
// rollouts the search makes (rlamc_test_rollout_value), with its other
// player's rack drawn again from the unseen tiles and the bag shuffled by a
// seed of the sample and the rollout alone. So two runs with different
// option sets value their choices on the same luck, and a run's results do not
// depend on RT_THREADS: each sample searches from a reset worker.
//
// Settings come from the environment:
//   RT_CGP       the position, one sample a drawn rack
//   RT_CGPS      instead of RT_CGP: a file of positions, one CGP a line
//                (with options such as -lex, and an optional ';' at the end),
//                each one sample; they must share a lexicon
//   RT_SAMPLES   samples (default 200; with RT_CGPS, every line by default)
//   RT_RLAMC     the search's options (default -rlamc true -rlamcplies 0)
//   RT_SETTINGS  the config's settings, which the sim's scoring reads
//   RT_FINISH    0: the search's rollouts never finish (default 1, -sfinish)
//   RT_VALUE_N   rollouts that value each chosen play (default 0: none)
//   RT_VALUE_H   the valuing rollouts' static plies after the play (default:
//                RT_RLAMC's -rlamchorizon at the first level)
//   RT_VALUE_FIN 0 or 1: whether the valuing rollouts finish from an empty
//                bag (default: as RT_RLAMC's -rlamcfinish at the first level,
//                and 0 with RT_FINISH 0)
//   RT_THREADS   samples searched at once, one thread each (default 1)
//   RCR_LEX, RCR_TABLES as for rlamccr
// Prints, for each sample as it is done,
//   RTS <sample> <static rank> <mean value> <SE> <seconds> <play>
// with the chosen play's rank among the player's plays by static equity (0
// is the top static play), the mean and standard error of its valuing
// rollouts' utility, and the search's wall time on its thread; then each
// distinct play chosen, how often, and its mean static rank.

typedef struct RtSample {
  // RT_CGPS: the sample's position; NULL for a rack drawn in RT_CGP's.
  Game *game;
  int rank;
  double value_mean;
  double value_se;
  double seconds;
  char play[RCR_MOVE_STRING_SIZE];
} RtSample;

typedef struct RtShared {
  // RT_CGP's position, or NULL with RT_CGPS.
  const Game *base;
  RtSample *samples;
  int num_samples;
  RlamcArgs args;
  RlamcEval eval;
  int value_rollouts;
  int value_horizon;
  bool value_finish;
  atomic_int next_sample;
} RtShared;

typedef struct RtWorker {
  RtShared *shared;
  Game *game;
  Game *value_game;
  CrossSetCache *cross_set_cache;
  RlamcWorker *rlamc_worker;
  MoveList *all;
} RtWorker;

// The seed of valuing rollout rollout_idx of sample sample_idx, the same for
// every set of options.
static uint64_t rt_value_seed(const int sample_idx, const int rollout_idx) {
  return rcr_mix(rcr_mix(0x7A1E5EEDULL + (uint64_t)sample_idx) ^
                 (uint64_t)rollout_idx);
}

// The rank of play among the plays of game's player on turn by static
// equity, or -1 if it is not among the list's.
static int rt_static_rank(Game *game, MoveList *all, const Move *play) {
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = all,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(all);
  for (int move_idx = 0; move_idx < move_list_get_count(all); move_idx++) {
    if (compare_moves_without_equity(move_list_get_move(all, move_idx), play,
                                     true) == -1) {
      return move_idx;
    }
  }
  return -1;
}

// Values play in the worker's game by the shared number of depth 1
// rollouts, into the sample's value mean and standard error.
static void rt_value_play(RtWorker *worker, const int sample_idx,
                          const Move *play, RtSample *sample) {
  const RtShared *shared = worker->shared;
  const int other = 1 - game_get_player_on_turn_index(worker->game);
  double sum = 0.0;
  double sum_sq = 0.0;
  for (int rollout_idx = 0; rollout_idx < shared->value_rollouts;
       rollout_idx++) {
    game_copy(worker->value_game, worker->game);
    return_rack_to_bag(worker->value_game, other);
    game_seed(worker->value_game, rt_value_seed(sample_idx, rollout_idx));
    draw_to_full_rack(worker->value_game, other);
    Equity final_spread = 0;
    bool ended = false;
    const double value = rlamc_test_rollout_value(
        worker->value_game, &shared->eval, play, shared->value_horizon,
        shared->value_finish, NULL, &final_spread, &ended);
    sum += value;
    sum_sq += value * value;
  }
  const double count = (double)shared->value_rollouts;
  sample->value_mean = NAN;
  sample->value_se = NAN;
  if (shared->value_rollouts > 0) {
    sample->value_mean = sum / count;
    const double var = shared->value_rollouts > 1
                           ? (sum_sq - sum * sample->value_mean) / (count - 1)
                           : 0.0;
    sample->value_se = sqrt(fmax(var, 0.0) / count);
  }
}

static void *rt_worker_run(void *data) {
  RtWorker *worker = (RtWorker *)data;
  RtShared *shared = worker->shared;
  while (true) {
    const int sample_idx = atomic_fetch_add(&shared->next_sample, 1);
    if (sample_idx >= shared->num_samples) {
      break;
    }
    RtSample *sample = &shared->samples[sample_idx];
    if (sample->game != NULL) {
      game_copy(worker->game, sample->game);
    } else {
      const int mover = game_get_player_on_turn_index(shared->base);
      game_copy(worker->game, shared->base);
      return_rack_to_bag(worker->game, mover);
      game_seed(worker->game, rcr_mix(777 + (uint64_t)sample_idx));
      draw_to_full_rack(worker->game, mover);
    }
    // A fresh worker for every sample: its caches then never carry one
    // sample's searches into another's, whichever thread runs them.
    rlamc_worker_reset(worker->rlamc_worker, 12345);
    const int64_t start_ns = ctimer_monotonic_ns();
    Move chosen;
    move_copy(&chosen,
              rlamc_choose_move(worker->rlamc_worker, &shared->args,
                                &shared->eval, worker->game,
                                rcr_mix(31 + (uint64_t)sample_idx), NULL));
    sample->seconds = (double)(ctimer_monotonic_ns() - start_ns) / 1e9;
    sample->rank = rt_static_rank(worker->game, worker->all, &chosen);
    rt_value_play(worker, sample_idx, &chosen, sample);
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(worker->game), &chosen,
                            game_get_ld(worker->game), false);
    (void)snprintf(sample->play, RCR_MOVE_STRING_SIZE, "%s",
                   string_builder_peek(sb));
    string_builder_destroy(sb);
    printf("RTS %d %d %.6f %.6f %.3f %s\n", sample_idx, sample->rank,
           sample->value_mean, sample->value_se, sample->seconds, sample->play);
    (void)fflush(stdout);
  }
  return NULL;
}

// The positions of the file cgps_path, one a line, each loaded into config
// and copied into a sample; returns how many, at most max_samples (all of
// them when max_samples is negative).
static RtSample *rt_load_cgps(Config *config, const char *cgps_path,
                              const int max_samples, int *num_samples) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = get_string_from_file(cgps_path, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("cannot read RT_CGPS %s", cgps_path);
  }
  error_stack_destroy(error_stack);
  StringSplitter *lines = split_string_by_newline(contents, true);
  free(contents);
  const int num_lines = string_splitter_get_number_of_items(lines);
  const int count =
      max_samples >= 0 && max_samples < num_lines ? max_samples : num_lines;
  RtSample *samples = calloc_or_die(count > 0 ? count : 1, sizeof(RtSample));
  for (int line_idx = 0; line_idx < count; line_idx++) {
    char *line = string_duplicate(string_splitter_get_item(lines, line_idx));
    trim_whitespace(line);
    const size_t length = strlen(line);
    if (length > 0 && line[length - 1] == ';') {
      line[length - 1] = '\0';
    }
    char *load = get_formatted_string("cgp %s", line);
    load_and_exec_config_or_die(config, load);
    free(load);
    free(line);
    samples[line_idx].game = game_duplicate(config_get_game(config));
  }
  string_splitter_destroy(lines);
  *num_samples = count;
  return samples;
}

void test_rlamc_trace(void) {
  log_set_level(LOG_FATAL);
  const char *cgp = getenv("RT_CGP");
  const char *cgps_path = getenv("RT_CGPS");
  if (cgp == NULL && cgps_path == NULL) {
    log_fatal("RT_CGP or RT_CGPS is required");
  }
  char *settings = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -savesettings false -hr false %s %s",
      rcr_env_string("RCR_LEX", "CSW24"), rcr_tables(),
      rcr_env_string("RT_SETTINGS", ""));
  Config *config = rcr_cli_config(settings);
  free(settings);
  RtShared shared;
  memset(&shared, 0, sizeof(shared));
  if (cgps_path != NULL) {
    shared.samples = rt_load_cgps(
        config, cgps_path, rcr_env_int("RT_SAMPLES", -1), &shared.num_samples);
  } else {
    char *load = get_formatted_string("cgp %s", cgp);
    load_and_exec_config_or_die(config, load);
    free(load);
    shared.base = config_get_game(config);
    shared.num_samples = rcr_env_int("RT_SAMPLES", 200);
    shared.samples = calloc_or_die(
        shared.num_samples > 0 ? shared.num_samples : 1, sizeof(RtSample));
  }
  if (shared.num_samples <= 0) {
    log_fatal("rlamctrace: no samples");
  }
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  const char *rlamc_options =
      rcr_env_string("RT_RLAMC", "-rlamc true -rlamcplies 0");
  shared.args = rlamc_test_args_of(rlamc_options);
  error_stack_destroy(error_stack);
  shared.eval = (RlamcEval){
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = config_get_utility_w_winpct(config),
      .utility_w_spread = config_get_utility_w_spread(config),
      .utility_spread_scale = config_get_utility_spread_scale(config),
      .finish_endgame = rcr_env_int("RT_FINISH", 1) != 0,
  };
  const RlamcSettings *level = &shared.args.levels[0];
  shared.value_rollouts = rcr_env_int("RT_VALUE_N", 0);
  shared.value_horizon = rcr_env_int("RT_VALUE_H", level->horizon_plies);
  shared.value_finish =
      rcr_env_int("RT_VALUE_FIN",
                  shared.eval.finish_endgame && !level->skip_finish ? 1 : 0) !=
      0;
  int num_threads = rcr_env_int("RT_THREADS", 1);
  if (num_threads > RCR_MAX_THREADS) {
    num_threads = RCR_MAX_THREADS;
  }
  if (num_threads < 1) {
    num_threads = 1;
  }
  atomic_init(&shared.next_sample, 0);
  printf("RT options %s, %d samples (%s), %d threads; valuing: %d rollouts, "
         "RT_VALUE_H %d, RT_VALUE_FIN %d; time: wall, one thread a "
         "sample\n",
         rlamc_options, shared.num_samples,
         cgps_path != NULL ? "RT_CGPS" : "RT_CGP", num_threads,
         shared.value_rollouts, shared.value_horizon,
         shared.value_finish ? 1 : 0);
  (void)fflush(stdout);
  const Game *first =
      shared.base != NULL ? shared.base : shared.samples[0].game;
  rlamc_totals_reset();
  const int64_t start_ns = ctimer_monotonic_ns();
  RtWorker *workers = calloc_or_die(num_threads, sizeof(RtWorker));
  cpthread_t *threads = malloc_or_die(sizeof(cpthread_t) * num_threads);
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    RtWorker *worker = &workers[worker_idx];
    worker->shared = &shared;
    worker->game = game_duplicate(first);
    worker->value_game = game_duplicate(first);
    worker->cross_set_cache = cross_set_cache_create(16);
    worker->rlamc_worker =
        rlamc_worker_create(worker->game, worker->cross_set_cache);
    worker->all = move_list_create(5000);
    cpthread_create(&threads[worker_idx], rt_worker_run, worker);
  }
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    cpthread_join(threads[worker_idx]);
  }
  const double seconds = (double)(ctimer_monotonic_ns() - start_ns) / 1e9;

  char *names[RT_MAX_DISTINCT];
  int counts[RT_MAX_DISTINCT];
  int rank_sums[RT_MAX_DISTINCT];
  int num_distinct = 0;
  int top_static = 0;
  double search_seconds = 0.0;
  for (int sample_idx = 0; sample_idx < shared.num_samples; sample_idx++) {
    const RtSample *sample = &shared.samples[sample_idx];
    top_static += sample->rank == 0 ? 1 : 0;
    search_seconds += sample->seconds;
    int found = -1;
    for (int distinct_idx = 0; distinct_idx < num_distinct; distinct_idx++) {
      if (strings_equal(names[distinct_idx], sample->play)) {
        found = distinct_idx;
        break;
      }
    }
    if (found < 0 && num_distinct < RT_MAX_DISTINCT) {
      found = num_distinct++;
      names[found] = string_duplicate(sample->play);
      counts[found] = 0;
      rank_sums[found] = 0;
    }
    if (found >= 0) {
      counts[found]++;
      rank_sums[found] += sample->rank;
    }
  }
  const RlamcTotals totals = rlamc_get_totals();
  printf("RT %d samples, %d distinct plays, top static play chosen %d times\n",
         shared.num_samples, num_distinct, top_static);
  printf("RT %.3f s in all, %.3f s per search (wall, one thread), searches "
         "%llu (inner %llu), rollouts %llu, decision hits %llu\n",
         seconds, search_seconds / shared.num_samples,
         (unsigned long long)totals.searches,
         (unsigned long long)totals.inner_searches,
         (unsigned long long)totals.samples,
         (unsigned long long)totals.decision_hits);
  for (int distinct_idx = 0; distinct_idx < num_distinct; distinct_idx++) {
    printf("RT play %-20s chosen %4d mean static rank %.1f\n",
           names[distinct_idx], counts[distinct_idx],
           (double)rank_sums[distinct_idx] / counts[distinct_idx]);
    free(names[distinct_idx]);
  }
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    RtWorker *worker = &workers[worker_idx];
    move_list_destroy(worker->all);
    rlamc_worker_destroy(worker->rlamc_worker);
    cross_set_cache_destroy(worker->cross_set_cache);
    game_destroy(worker->value_game);
    game_destroy(worker->game);
  }
  free(workers);
  free(threads);
  for (int sample_idx = 0; sample_idx < shared.num_samples; sample_idx++) {
    game_destroy(shared.samples[sample_idx].game);
  }
  free(shared.samples);
  config_destroy(config);
}

// On demand (rlamcpool): every play a depth 1 search at RP_CGP evaluates, with
// its rollouts' count and mean, for seeds 1 to RP_SEEDS, under RP_RLAMC.
void test_rlamc_pool(void) {
  log_set_level(LOG_FATAL);
  const char *cgp = getenv("RP_CGP");
  if (cgp == NULL) {
    log_fatal("RP_CGP is required");
  }
  char *settings = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -savesettings false -hr false %s",
      rcr_env_string("RCR_LEX", "CSW24"), rcr_tables());
  Config *config = rcr_cli_config(settings);
  free(settings);
  char *load = get_formatted_string("cgp %s", cgp);
  load_and_exec_config_or_die(config, load);
  free(load);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  const char *rlamc_options =
      rcr_env_string("RP_RLAMC", "-rlamc true -rlamcplies 0");
  RlamcArgs args = rlamc_test_args_of(rlamc_options);
  const RlamcEval eval = {
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = config_get_utility_w_winpct(config),
      .utility_w_spread = config_get_utility_w_spread(config),
      .utility_spread_scale = config_get_utility_spread_scale(config),
      .finish_endgame = true,
  };
  Game *game = game_duplicate(config_get_game(config));
  CrossSetCache *cross_set_cache = cross_set_cache_create(16);
  RlamcWorker *worker = rlamc_worker_create(game, cross_set_cache);
  const int num_seeds = rcr_env_int("RP_SEEDS", 1);
  StringBuilder *sb = string_builder_create();
  const Board *board = game_get_board(game);
  const LetterDistribution *ld = game_get_ld(game);
  for (int seed_idx = 1; seed_idx <= num_seeds; seed_idx++) {
    rlamc_worker_reset(worker, 12345);
    const Move *choice =
        rlamc_choose_move(worker, &args, &eval, game, (uint64_t)seed_idx, NULL);
    string_builder_clear(sb);
    string_builder_add_move(sb, board, choice, ld, false);
    printf("RP seed %d chose %s\n", seed_idx, string_builder_peek(sb));
    const MoveList *plays = rlamc_get_plays(worker);
    for (int eval_idx = 0; eval_idx < rlamc_get_num_evaluated(worker);
         eval_idx++) {
      const int play_idx = rlamc_get_evaluated(worker, eval_idx);
      int count = 0;
      double sum = 0.0;
      double squares = 0.0;
      rlamc_get_play_samples(worker, play_idx, &count, &sum, &squares);
      string_builder_clear(sb);
      string_builder_add_move(sb, board, move_list_get_move(plays, play_idx),
                              ld, false);
      printf("RP %d %-20s n %3d mean %.4f steq %.3f\n", seed_idx,
             string_builder_peek(sb), count, count > 0 ? sum / count : 0.0,
             rlamc_get_static_equity(worker, play_idx));
    }
    (void)fflush(stdout);
  }
  string_builder_destroy(sb);
  rlamc_worker_destroy(worker);
  cross_set_cache_destroy(cross_set_cache);
  game_destroy(game);
  config_destroy(config);
}

// On demand (rlamcd1): at D1_POSITIONS generated positions with D1_BAG tiles
// in the bag (from game D1_FIRST_GAME), or at the one position the
// '|'-separated commands of D1_CMDS leave, the depth 1 search's choice under
// each of the '|'-separated RLAMC option sets of D1_ARMS, D1_TRIALS times
// with different seeds, valued by the pre-endgame rule (exact at bag 1, over
// every split of the unseen tiles, with static playouts), against the
// rule's best play: the regret, in win probability.
enum { D1_MAX_ARMS = 6, D1_MAX_PLAYS = 1024 };
static bool d1_same_move(const Move *a, const Move *b) {
  if (move_get_type(a) != move_get_type(b) ||
      move_get_tiles_length(a) != move_get_tiles_length(b)) {
    return false;
  }
  if (move_get_type(a) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
      (move_get_row_start(a) != move_get_row_start(b) ||
       move_get_col_start(a) != move_get_col_start(b) ||
       move_get_dir(a) != move_get_dir(b))) {
    return false;
  }
  for (int idx = 0; idx < move_get_tiles_length(a); idx++) {
    if (move_get_tile(a, idx) != move_get_tile(b, idx)) {
      return false;
    }
  }
  return true;
}
void test_rlamc_d1(void) {
  log_set_level(LOG_FATAL);
  const int num_positions = rcr_env_int("D1_POSITIONS", 50);
  const int bag = rcr_env_int("D1_BAG", 1);
  const int trials = rcr_env_int("D1_TRIALS", 2);
  const char *arms_env = rcr_env_string("D1_ARMS", "-rlamc true");
  char *arms_copy = string_duplicate(arms_env);
  char *arm_options[D1_MAX_ARMS];
  int num_arms = 0;
  char *rest = arms_copy;
  while (rest != NULL && num_arms < D1_MAX_ARMS) {
    char *bar = strchr(rest, '|');
    if (bar != NULL) {
      *bar = '\0';
    }
    arm_options[num_arms++] = rest;
    rest = bar != NULL ? bar + 1 : NULL;
  }
  Config *config =
      rcr_config(rcr_env_string("RCR_LEX", "CSW24"), "-rlamc true", false);
  RcrPosition *positions = calloc_or_die(num_positions, sizeof(RcrPosition));
  const char *d1_cmds = rcr_env_string("D1_CMDS", "");
  int made = 0;
  if (d1_cmds[0] != '\0') {
    char *cmd_copy = string_duplicate(d1_cmds);
    char *cmd_rest = cmd_copy;
    while (cmd_rest != NULL && cmd_rest[0] != '\0') {
      char *bar = strchr(cmd_rest, '|');
      if (bar != NULL) {
        *bar = '\0';
      }
      load_and_exec_config_or_die(config, cmd_rest);
      cmd_rest = bar != NULL ? bar + 1 : NULL;
    }
    free(cmd_copy);
    const Game *loaded = config_get_game(config);
    draw_to_full_rack(loaded, 1 - game_get_player_on_turn_index(loaded));
    positions[0].game = game_duplicate(loaded);
    positions[0].prev_game = game_duplicate(loaded);
    made = 1;
  } else {
    made = rcr_make_positions(config_get_game(config), positions, num_positions,
                              bag, bag,
                              (uint64_t)rcr_env_int("D1_FIRST_GAME", 800000));
  }
  const RlamcEval eval = {
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = config_get_utility_w_winpct(config),
      .utility_w_spread = config_get_utility_w_spread(config),
      .utility_spread_scale = config_get_utility_spread_scale(config),
      .finish_endgame = true,
  };
  RlamcArgs args[D1_MAX_ARMS];
  for (int arm = 0; arm < num_arms; arm++) {
    args[arm] = rlamc_test_args_of(arm_options[arm]);
  }
  double regret_sum[D1_MAX_ARMS] = {0};
  double regret_sq[D1_MAX_ARMS] = {0};
  double seconds_sum[D1_MAX_ARMS] = {0};
  int found[D1_MAX_ARMS] = {0};
  int count = 0;
  double *values = malloc_or_die(sizeof(double) * D1_MAX_PLAYS);
  MoveList *list = move_list_create(D1_MAX_PLAYS);
  for (int pos_idx = 0; pos_idx < made; pos_idx++) {
    const Game *game = positions[pos_idx].game;
    CrossSetCache *cache = cross_set_cache_create(16);
    RlamcWorker *worker = rlamc_worker_create(game, cache);
    rlamc_worker_reset(worker, 1);
    move_list_reset(list);
    const int num_plays = lamc_generate_plays(game, list, MOVE_SORT_EQUITY);
    double best = -1.0;
    int best_rank = -1;
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      values[play_idx] = rlamc_pre_endgame_value(
          worker, &eval, game, move_list_get_move(list, play_idx));
      if (values[play_idx] > best + 1e-12) {
        best = values[play_idx];
        best_rank = play_idx + 1;
      }
    }
    {
      StringBuilder *best_sb = string_builder_create();
      string_builder_add_move(best_sb, game_get_board(game),
                              move_list_get_move(list, best_rank - 1),
                              game_get_ld(game), false);
      printf("D1 pos %d plays %d best %.4f best_rank %d top_static %.4f "
             "best_play %s\n",
             pos_idx, num_plays, best, best_rank, values[0],
             string_builder_peek(best_sb));
      string_builder_destroy(best_sb);
    }
    for (int arm = 0; arm < num_arms; arm++) {
      for (int trial = 0; trial < trials; trial++) {
        rlamc_worker_reset(worker, 1000 + (uint64_t)trial);
        const int64_t start_ns = ctimer_monotonic_ns();
        Move chosen;
        move_copy(&chosen,
                  rlamc_choose_move(worker, &args[arm], &eval, game,
                                    77 + (uint64_t)trial * 7919, NULL));
        seconds_sum[arm] += (double)(ctimer_monotonic_ns() - start_ns) / 1e9;
        const double value =
            rlamc_pre_endgame_value(worker, &eval, game, &chosen);
        int rank = -1;
        for (int play_idx = 0; play_idx < num_plays; play_idx++) {
          if (d1_same_move(&chosen, move_list_get_move(list, play_idx))) {
            rank = play_idx + 1;
            break;
          }
        }
        const double regret = best - value;
        regret_sum[arm] += regret;
        regret_sq[arm] += regret * regret;
        found[arm] += regret < 1e-9 ? 1 : 0;
        StringBuilder *sb = string_builder_create();
        string_builder_add_move(sb, game_get_board(game), &chosen,
                                game_get_ld(game), false);
        printf("D1   arm %d trial %d %-18s rank %3d value %.4f regret %.4f\n",
               arm, trial, string_builder_peek(sb), rank, value, regret);
        string_builder_destroy(sb);
      }
    }
    count += trials;
    rlamc_worker_destroy(worker);
    cross_set_cache_destroy(cache);
    (void)fflush(stdout);
  }
  for (int arm = 0; arm < num_arms; arm++) {
    const double mean = regret_sum[arm] / count;
    const double var =
        count > 1 ? (regret_sq[arm] - regret_sum[arm] * mean) / (count - 1)
                  : 0.0;
    printf("D1 SUMMARY arm %d [%s]: decisions %d, mean regret %.4f (SE %.4f), "
           "best found %d, %.3f s a decision\n",
           arm, arm_options[arm], count, mean, sqrt(fmax(var, 0.0) / count),
           found[arm], seconds_sum[arm] / count);
  }
  free(values);
  move_list_destroy(list);
  for (int pos_idx = 0; pos_idx < made; pos_idx++) {
    game_destroy(positions[pos_idx].game);
    game_destroy(positions[pos_idx].prev_game);
  }
  free(positions);
  free(arms_copy);
  config_destroy(config);
}
