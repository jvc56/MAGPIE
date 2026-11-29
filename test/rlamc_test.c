// Recursive rollouts (Phase 2 of docs/lamc-plan.md): the CI test, and the
// continuation regret harness that compares sim settings on late positions.
//
// Continuation regret (on demand, rlamccr). For each of a set of positions,
// two sim settings, A and B, each choose a play. Where they choose the same
// play, the position adds nothing and costs nothing more. Where they differ,
// both plays are played out to the end of the game many times, on common
// random numbers: continuation c draws the opponent's rack and orders the bag
// from one seed, for both plays, and from then on a fixed continuation engine
// plays both sides, a sim while the bag has tiles and the endgame solver once
// it is empty. A's regret against B in the position is the mean result of B's
// play less A's, in wins (a tie is half a win) and in spread. Positions are
// the independent units of the summary.
//
// The continuation engine stands in for good play after the choice: neither
// A nor B, so neither is favored by its own model of the future.
//
// Settings come from the environment:
//   RCR_POSITIONS   positions (default 200)
//   RCR_FIRST_GAME  games to skip, for a fresh set of positions (default 0)
//   RCR_MIN_BAG     fewest tiles in the bag of a position (default 1)
//   RCR_MAX_BAG     most tiles in the bag of a position (default 20)
//   RCR_LEX         lexicon (default CSW21)
//   RCR_BASE        settings both A and B take
//   RCR_A, RCR_B    each one's settings, after RCR_BASE
//   RCR_CONT        the continuation engine's sim settings
//   RCR_CONTS       continuations per disagreement (default 32)
//   RCR_EG_PLIES    the continuation's endgame depth (default 4)
//   RCR_THREADS     positions solved at once, one thread each (default 10)
//   RCR_DUMP        1: print each position's CGP, the opponent's rack unseen
//   RCR_ONLY        only these positions, by index, comma-separated
//   RCR_SHOW        the number of the sim's top plays to print per choice
//   RCR_TABLES      the lexical tables every config loads (default
//                   RCR_DEFAULT_TABLES: the word info and rack info tables,
//                   the RIT mapped so processes share it; every config
//                   loads the wordmap besides); a
//                   lexicon without a WIT or RIT, such as CSW21, needs
//                   "-rit false -wit false"
//   RCR_CHOOSE      A or B: only that method chooses, nothing is played
//                   out, and the summary has a hash of its choices, for
//                   timing and for checking that a speedup is exact
//   RPEGM_FROM      rlamcpegm: the first position to choose and solve, to
//                   resume a run (default 0); positions keep their indices

#include "rlamc_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/def/equity_defs.h"
#include "../src/def/lamc_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/autoplay_solver_settings.h"
#include "../src/ent/bag.h"
#include "../src/ent/cross_set_cache.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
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
#include "../src/ent/win_pct.h"
#include "../src/impl/autoplay.h"
#include "../src/impl/autoplay_solvers.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/gp.h"
#include "../src/impl/lamc.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/peg.h"
#include "../src/impl/random_variable.h"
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
  RCR_NUM_METHODS = 3,
  RCR_METHOD_A = 0,
  RCR_METHOD_B = 1,
  RCR_METHOD_CONT = 2,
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
  // The most halvings of the interval a switch threshold is searched in.
  RLAMC_TEST_THRESHOLD_STEPS = 200,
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
// rollouts (RLAMC_DEFAULT_ROLLOUT_VARIANCE in rlamc.c), how far from it the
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

// How near the gap between two depth 1 candidates' values a switch margin
// must be to find it.
static const double RLAMC_TEST_GAP_TOLERANCE = 1e-9;

// The switch thresholds searched for lie within this of 0.
static const double RLAMC_TEST_MARGIN_BOUND = 16.0;

// How far apart two positions' switch thresholds must be for a value cached
// from one and used in the other to show.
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

#define RCR_DEFAULT_TABLES "-wit true -rit true -ritmmap true"

static const char *rcr_tables(void) {
  return rcr_env_string("RCR_TABLES", RCR_DEFAULT_TABLES);
}

typedef struct RcrPosition {
  Game *game;
  int bag;
  Move chosen[2];
  char chosen_string[2][RCR_MOVE_STRING_SIZE];
  double seconds[2];
  bool differ;
  // B's result less A's, over the continuations.
  double win_diff;
  double win_diff_se;
  double spread_diff;
  double spread_diff_se;
} RcrPosition;

typedef struct RcrShared {
  RcrPosition *positions;
  int num_positions;
  int num_threads;
  int num_conts;
  int eg_plies;
  SimArgs base_args[RCR_NUM_METHODS];
  int num_plays[RCR_NUM_METHODS];
  TranspositionTable *tt;
  // RCR_ONLY with a comma before and after, or NULL for every position.
  char *only;
  // RCR_SHOW: the sim's top plays to print after each choice (0: none).
  int show;
  // RCR_CHOOSE: the one method that chooses, or -1 for both.
  int choose_only;
  atomic_int next_position;
  atomic_int done;
} RcrShared;

typedef struct RcrWorker {
  RcrShared *shared;
  int worker_idx;
  Game *game;
  MoveList *lists[RCR_NUM_METHODS];
  SimCtx *ctxs[RCR_NUM_METHODS];
  SimResults *results[RCR_NUM_METHODS];
  AutoplaySolverCtx *solver;
  AutoplaySolverSettings solver_settings;
  ErrorStack *error_stack;
} RcrWorker;

// The play method chooses in the worker's game, copied into out.
static void rcr_choose(RcrWorker *worker, const int method, const uint64_t seed,
                       Move *out) {
  RcrShared *shared = worker->shared;
  SimArgs sim_args = shared->base_args[method];
  sim_args.game = worker->game;
  sim_args.move_list = worker->lists[method];
  sim_args.num_threads = 1;
  sim_args.bai_options.num_threads = 1;
  sim_args.bai_options.parent_worker_thread_index = worker->worker_idx;
  sim_args.seed = seed;
  bool simulated = false;
  const Move *move = get_top_simming_move(
      worker->game, worker->lists[method], &sim_args, &worker->ctxs[method],
      worker->results[method], &simulated, worker->error_stack);
  if (!error_stack_is_empty(worker->error_stack)) {
    error_stack_print_and_reset(worker->error_stack);
    log_fatal("RLAMC continuation regret: a sim failed");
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
    if (bag_get_letters(game_get_bag(game)) == 0 &&
        worker->shared->eg_plies > 0) {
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
                 rcr_mix(seed + 104729ULL * (uint64_t)turn), &move);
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

static void rcr_evaluate(RcrWorker *worker, RcrPosition *position,
                         const uint64_t pos_seed) {
  const RcrShared *shared = worker->shared;
  const int mover = game_get_player_on_turn_index(position->game);
  const int other = 1 - mover;
  double win_sum = 0.0;
  double win_sum_sq = 0.0;
  double spread_sum = 0.0;
  double spread_sum_sq = 0.0;
  for (int cont_idx = 0; cont_idx < shared->num_conts; cont_idx++) {
    const uint64_t cont_seed = rcr_mix(pos_seed ^ (0x51ED27ULL + cont_idx));
    double wins[2];
    double spreads[2];
    for (int branch = 0; branch < 2; branch++) {
      game_copy(worker->game, position->game);
      // The opponent's rack, as the mover sees it: drawn from the unseen
      // tiles.
      return_rack_to_bag(worker->game, other);
      game_seed(worker->game, cont_seed);
      draw_to_full_rack(worker->game, other);
      play_move(&position->chosen[branch], worker->game, NULL);
      wins[branch] = rcr_play_out(worker, mover, cont_seed, &spreads[branch]);
    }
    const double win_diff = wins[1] - wins[0];
    const double spread_diff = spreads[1] - spreads[0];
    win_sum += win_diff;
    win_sum_sq += win_diff * win_diff;
    spread_sum += spread_diff;
    spread_sum_sq += spread_diff * spread_diff;
  }
  const double count = (double)shared->num_conts;
  position->win_diff = win_sum / count;
  position->spread_diff = spread_sum / count;
  const double win_var =
      (win_sum_sq - win_sum * position->win_diff) / (count - 1);
  const double spread_var =
      (spread_sum_sq - spread_sum * position->spread_diff) / (count - 1);
  position->win_diff_se = sqrt(fmax(win_var, 0.0) / count);
  position->spread_diff_se = sqrt(fmax(spread_var, 0.0) / count);
}

static void *rcr_worker_run(void *data) {
  RcrWorker *worker = (RcrWorker *)data;
  RcrShared *shared = worker->shared;
  while (true) {
    const int pos_idx = atomic_fetch_add(&shared->next_position, 1);
    if (pos_idx >= shared->num_positions) {
      break;
    }
    RcrPosition *position = &shared->positions[pos_idx];
    if (shared->only != NULL) {
      char *delimited = get_formatted_string(",%d,", pos_idx);
      const bool listed = has_substring(shared->only, delimited);
      free(delimited);
      if (!listed) {
        continue;
      }
    }
    const uint64_t pos_seed = rcr_mix(1000003ULL * (uint64_t)(pos_idx + 1));
    for (int method = 0; method < 2; method++) {
      if (shared->choose_only >= 0 && method != shared->choose_only) {
        continue;
      }
      game_copy(worker->game, position->game);
      const double start = ((double)ctimer_monotonic_ns() / 1e9);
      rcr_choose(worker, method, pos_seed, &position->chosen[method]);
      position->seconds[method] = ((double)ctimer_monotonic_ns() / 1e9) - start;
      if (shared->show > 0) {
        char *table = sim_results_get_string(
            worker->game, worker->results[method], shared->show, 1, -1, -1,
            NULL, 0, false, false, false, NULL);
        printf("RCR show pos %d method %c\n%s", pos_idx, 'A' + method, table);
        free(table);
      }
      StringBuilder *sb = string_builder_create();
      string_builder_add_move(sb, game_get_board(position->game),
                              &position->chosen[method],
                              game_get_ld(position->game), false);
      (void)snprintf(position->chosen_string[method], RCR_MOVE_STRING_SIZE,
                     "%s", string_builder_peek(sb));
      string_builder_destroy(sb);
    }
    if (shared->choose_only >= 0) {
      const int method = shared->choose_only;
      printf("RCR pos %d bag %d %c %s (%.2fs)\n", pos_idx, position->bag,
             'A' + method, position->chosen_string[method],
             position->seconds[method]);
      (void)fflush(stdout);
      continue;
    }
    position->differ =
        compare_moves_without_equity(&position->chosen[0], &position->chosen[1],
                                     true) != -1;
    if (position->differ) {
      rcr_evaluate(worker, position, pos_seed);
    } else {
      position->win_diff = 0.0;
      position->win_diff_se = 0.0;
      position->spread_diff = 0.0;
      position->spread_diff_se = 0.0;
    }
    printf("RCR pos %d bag %d A %s (%.2fs) B %s (%.2fs) win %+.4f (%.4f) "
           "spread %+.2f (%.2f)\n",
           pos_idx, position->bag, position->chosen_string[0],
           position->seconds[0], position->chosen_string[1],
           position->seconds[1], position->win_diff, position->win_diff_se,
           position->spread_diff, position->spread_diff_se);
    (void)fflush(stdout);
  }
  return NULL;
}

// Positions from games of top static equity plays, each stopped once the bag
// holds at most a target that varies between min_bag and max_bag.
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
    const int bag_target =
        min_bag + (int)(rcr_mix(game_idx) % (uint64_t)(max_bag - min_bag + 1));
    bool usable = true;
    while (usable && bag_get_letters(game_get_bag(game)) > bag_target) {
      play_move(get_top_equity_move(game, move_list), game, NULL);
      usable = !game_over(game);
    }
    const int bag = bag_get_letters(game_get_bag(game));
    if (!usable || bag < min_bag) {
      game_destroy(game);
      continue;
    }
    positions[made].game = game;
    positions[made].bag = bag;
    made++;
  }
  move_list_destroy(move_list);
  return made;
}

static Config *rcr_config(const char *lexicon, const char *settings) {
  char *full = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -savesettings false -hr false -sinfer false %s %s",
      lexicon, rcr_tables(), settings);
  Config *config = config_create_or_die(full);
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

void test_rlamc_cr(void) {
  log_set_level(LOG_FATAL);
  const int num_positions = rcr_env_int("RCR_POSITIONS", 200);
  const int min_bag = rcr_env_int("RCR_MIN_BAG", 1);
  const int max_bag = rcr_env_int("RCR_MAX_BAG", 20);
  int num_threads = rcr_env_int("RCR_THREADS", 10);
  if (num_threads > RCR_MAX_THREADS) {
    num_threads = RCR_MAX_THREADS;
  }
  const char *lexicon = rcr_env_string("RCR_LEX", "CSW21");
  const char *base = rcr_env_string(
      "RCR_BASE",
      "-plies 2 -numplays 10 -scond none -tlim 0 -minplayiterations 10");
  const char *method_settings[RCR_NUM_METHODS] = {
      rcr_env_string("RCR_A", "-it 1000"),
      rcr_env_string("RCR_B", "-it 1000 -rlamc on"),
      rcr_env_string("RCR_CONT",
                     "-plies 2 -numplays 8 -it 300 -scond none "
                     "-tlim 0 -minplayiterations 10 -sbagcycle false"),
  };

  RcrShared shared;
  memset(&shared, 0, sizeof(shared));
  shared.num_threads = num_threads;
  shared.num_conts = rcr_env_int("RCR_CONTS", 32);
  shared.eg_plies = rcr_env_int("RCR_EG_PLIES", 4);
  Config *configs[RCR_NUM_METHODS];
  for (int method = 0; method < RCR_NUM_METHODS; method++) {
    char *settings =
        method == RCR_METHOD_CONT
            ? string_duplicate(method_settings[method])
            : get_formatted_string("%s %s", base, method_settings[method]);
    configs[method] = rcr_config(lexicon, settings);
    free(settings);
    thread_control_set_status(config_get_thread_control(configs[method]),
                              THREAD_CONTROL_STATUS_STARTED);
    config_fill_sim_args(configs[method], NULL, NULL, NULL, NULL,
                         &shared.base_args[method]);
    shared.num_plays[method] = shared.base_args[method].num_plays;
  }
  shared.tt = transposition_table_create(RCR_TT_FRACTION);
  shared.positions = calloc_or_die(num_positions, sizeof(RcrPosition));
  shared.num_positions = rcr_make_positions(
      config_get_game(configs[RCR_METHOD_A]), shared.positions, num_positions,
      min_bag, max_bag, (uint64_t)rcr_env_int("RCR_FIRST_GAME", 0));
  const char *only = rcr_env_string("RCR_ONLY", "");
  shared.only = only[0] != '\0' ? get_formatted_string(",%s,", only) : NULL;
  shared.show = rcr_env_int("RCR_SHOW", 0);
  const char *choose = rcr_env_string("RCR_CHOOSE", "");
  shared.choose_only = -1;
  if (choose[0] == 'A' || choose[0] == 'B') {
    shared.choose_only = choose[0] - 'A';
  }
  if (rcr_env_int("RCR_DUMP", 0) != 0) {
    for (int pos_idx = 0; pos_idx < shared.num_positions; pos_idx++) {
      Game *copy = game_duplicate(shared.positions[pos_idx].game);
      return_rack_to_bag(copy, 1 - game_get_player_on_turn_index(copy));
      char *cgp = game_get_cgp(copy, true);
      printf("RCR cgp %d bag %d %s\n", pos_idx, shared.positions[pos_idx].bag,
             cgp);
      free(cgp);
      game_destroy(copy);
    }
  }
  atomic_init(&shared.next_position, 0);
  atomic_init(&shared.done, 0);
  printf("RCR: %d positions, bag %d to %d, %d continuations, %d threads\n"
         "RCR base: %s\nRCR A: %s\nRCR B: %s\nRCR cont: %s\n",
         shared.num_positions, min_bag, max_bag, shared.num_conts, num_threads,
         base, method_settings[0], method_settings[1], method_settings[2]);
  (void)fflush(stdout);
  rlamc_totals_reset();

  RcrWorker *workers = calloc_or_die(num_threads, sizeof(RcrWorker));
  cpthread_t *threads = malloc_or_die(sizeof(cpthread_t) * num_threads);
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    RcrWorker *worker = &workers[worker_idx];
    worker->shared = &shared;
    worker->worker_idx = worker_idx;
    worker->game = game_duplicate(shared.positions[0].game);
    for (int method = 0; method < RCR_NUM_METHODS; method++) {
      worker->lists[method] = move_list_create(shared.num_plays[method]);
      worker->ctxs[method] = NULL;
      worker->results[method] = sim_results_create(0.0);
    }
    worker->solver = autoplay_solver_ctx_create();
    autoplay_solver_settings_set_defaults(&worker->solver_settings);
    worker->solver_settings.endgame_plies = shared.eg_plies;
    worker->solver_settings.peg_max_bag = 0;
    worker->error_stack = error_stack_create();
    cpthread_create(&threads[worker_idx], rcr_worker_run, worker);
  }
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    cpthread_join(threads[worker_idx]);
  }

  if (shared.choose_only >= 0) {
    // A hash of the choices, by position, so that two builds' choices
    // compare at a glance.
    uint64_t hash = 0;
    double total_seconds = 0.0;
    for (int pos_idx = 0; pos_idx < shared.num_positions; pos_idx++) {
      const RcrPosition *position = &shared.positions[pos_idx];
      const char *chosen = position->chosen_string[shared.choose_only];
      uint64_t value = (uint64_t)pos_idx;
      for (int char_idx = 0; chosen[char_idx] != '\0'; char_idx++) {
        value = rcr_mix(value ^ (uint64_t)(unsigned char)chosen[char_idx]);
      }
      hash = rcr_mix(hash ^ value);
      total_seconds += position->seconds[shared.choose_only];
    }
    const RlamcTotals choose_totals = rlamc_get_totals();
    printf("RCR choose summary: %d positions, hash %016llx, %.3f s per "
           "choice, RLAMC searches %llu, samples %llu, decision hits %llu, "
           "stopped %llu, finishes %llu, finish hits %llu, static rollouts "
           "%llu, rollout hits %llu\n",
           shared.num_positions, (unsigned long long)hash,
           total_seconds / shared.num_positions,
           (unsigned long long)choose_totals.searches,
           (unsigned long long)choose_totals.samples,
           (unsigned long long)choose_totals.decision_hits,
           (unsigned long long)choose_totals.stopped,
           (unsigned long long)choose_totals.finishes,
           (unsigned long long)choose_totals.finish_hits,
           (unsigned long long)choose_totals.static_rollouts,
           (unsigned long long)choose_totals.rollout_hits);
    (void)fflush(stdout);
  }

  // B's regret against A is A's mean result less B's: positive favors A.
  double *win_diffs = malloc_or_die(sizeof(double) * shared.num_positions);
  double *spread_diffs = malloc_or_die(sizeof(double) * shared.num_positions);
  double seconds[2] = {0.0, 0.0};
  int differ = 0;
  for (int pos_idx = 0; pos_idx < shared.num_positions; pos_idx++) {
    const RcrPosition *position = &shared.positions[pos_idx];
    win_diffs[pos_idx] = position->win_diff;
    spread_diffs[pos_idx] = position->spread_diff;
    differ += position->differ ? 1 : 0;
    seconds[0] += position->seconds[0];
    seconds[1] += position->seconds[1];
  }
  double win_mean;
  double win_se;
  double spread_mean;
  double spread_se;
  rcr_mean_se(win_diffs, shared.num_positions, &win_mean, &win_se);
  rcr_mean_se(spread_diffs, shared.num_positions, &spread_mean, &spread_se);
  const RlamcTotals totals = rlamc_get_totals();
  printf(
      "RCR summary: %d positions, %d differ (%.1f%%)\n"
      "RCR B - A per position: win %+.5f (SE %.5f), spread %+.3f (SE "
      "%.3f)\n"
      "RCR per differing position: win %+.4f, spread %+.2f\n"
      "RCR seconds per choice: A %.3f, B %.3f\n"
      "RCR RLAMC searches %llu, samples %llu, candidates %.2f each, "
      "switched %.1f%%\n",
      shared.num_positions, differ,
      100.0 * differ / (double)shared.num_positions, win_mean, win_se,
      spread_mean, spread_se,
      differ > 0 ? win_mean * shared.num_positions / differ : 0.0,
      differ > 0 ? spread_mean * shared.num_positions / differ : 0.0,
      seconds[0] / shared.num_positions, seconds[1] / shared.num_positions,
      (unsigned long long)totals.searches, (unsigned long long)totals.samples,
      totals.searches > 0 ? (double)totals.candidates / (double)totals.searches
                          : 0.0,
      totals.searches > 0
          ? 100.0 * (double)totals.switched / (double)totals.searches
          : 0.0);
  (void)fflush(stdout);

  free(win_diffs);
  free(spread_diffs);
  free(shared.only);
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    RcrWorker *worker = &workers[worker_idx];
    game_destroy(worker->game);
    for (int method = 0; method < RCR_NUM_METHODS; method++) {
      move_list_destroy(worker->lists[method]);
      sim_ctx_destroy(worker->ctxs[method]);
      sim_results_destroy(worker->results[method]);
    }
    autoplay_solver_ctx_destroy(worker->solver);
    error_stack_destroy(worker->error_stack);
  }
  free(workers);
  free(threads);
  for (int pos_idx = 0; pos_idx < shared.num_positions; pos_idx++) {
    game_destroy(shared.positions[pos_idx].game);
  }
  free(shared.positions);
  transposition_table_destroy(shared.tt);
  for (int method = 0; method < RCR_NUM_METHODS; method++) {
    config_destroy(configs[method]);
  }
}

// A fingerprint of a recursive sim's results, of cgp (a cgp command) with
// extra settings, its totals in *totals_out if not NULL.
static uint64_t rlamc_test_sim_of(const int num_threads, const char *cgp,
                                  const char *extra, const char *rlamc,
                                  RlamcTotals *totals_out) {
  char *settings = get_formatted_string(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 5 -plies 3 -threads %d -iterations 300 "
      "-minplayiterations 10 -scond none -tlim 0 -seed 42 -sinfer false "
      "-savesettings false -hr false %s -rlamc %s",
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
  if (strings_equal(rlamc, "off")) {
    assert(totals.searches == 0);
  } else {
    assert(totals.searches > 0);
    assert(totals.samples + totals.cache_misses > 0);
  }
  if (totals_out) {
    *totals_out = totals;
  }
  config_destroy(config);
  return hash;
}

// A fingerprint of a recursive sim of JOSH2_CGP.
static uint64_t rlamc_test_sim(const int num_threads, const char *rlamc) {
  return rlamc_test_sim_of(num_threads, "cgp " JOSH2_CGP, "-lamc false", rlamc,
                           NULL);
}

// The settings users run, -lamc true with -rlamc on, at 4 in the bag, where
// depth 1 rollouts finish the game and the finish, rollout and decision
// caches are in use: the same results at 1 and 4 threads, whose workers fill
// their caches differently, so a cache that returned a value other than the
// one it stands for would show.
static void test_rlamc_late_game_caches(void) {
  const char *cgp =
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24";
  const char *extra = "-lamc true -lamcpool 8 -sfinish true";
  // With the defaults (h=5), depth 1 games end inside the horizon, from
  // rollouts the rollout cache holds; with h=1 they finish, from the finish
  // cache.
  const char *const specs[] = {"on", "h=1"};
  for (int spec_idx = 0; spec_idx < 2; spec_idx++) {
    RlamcTotals totals;
    const uint64_t one =
        rlamc_test_sim_of(1, cgp, extra, specs[spec_idx], &totals);
    if (spec_idx == 0) {
      assert(totals.static_rollouts > 0 && totals.rollout_hits > 0);
      assert(totals.decision_hits > 0);
    } else {
      assert(totals.finishes > 0 && totals.finish_hits > 0);
    }
    const uint64_t several =
        rlamc_test_sim_of(4, cgp, extra, specs[spec_idx], NULL);
    assert(one == several);
  }
}

// A reused sim context must give what a fresh one gives: the LAMC and RLAMC
// state it carries is reset. The context is passed to the sim directly, since
// the CLI's sim command makes a new one each time. Before the sim compared,
// a sim of second (a cgp command) with the recursive spec rlamc and the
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
      "true -lamcpool 8 -sfinish true -rlamc %s",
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

static void test_rlamc_reused_sim_ctx(void) {
  rlamc_test_reused_sim_ctx_with(
      "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
      "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
      "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21",
      "on", 150, false);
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
      "plies=0,h=1/plies=0,lamc=0,k=2,m=2", 50, true);
}

// A fingerprint of a recursive sim of cgp, whose bag is empty, with every
// play's exact win% and equity means and sample count.
static uint64_t rlamc_test_empty_bag_sim(const char *cgp, const char *rlamc) {
  char *settings = get_formatted_string(
      "set -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 40 -plies 2 -threads 1 -iterations 1000 "
      "-minplayiterations 1 -scond none -tlim 0 -seed 7 -sinfer false "
      "-sfinish true -lamc false -savesettings false -hr false -rlamc %s",
      rlamc);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(config, cgp);
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "sim");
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
  config_destroy(config);
  return hash;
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
    const uint64_t finished =
        rlamc_test_empty_bag_sim(cgps[cgp_idx], "plies=0+1,lamc=1,h=0,fin=1");
    const uint64_t ended =
        rlamc_test_empty_bag_sim(cgps[cgp_idx], "plies=0+1,lamc=1,h=16,fin=0");
    if (getenv("RLAMC_TEST_DEBUG")) {
      (void)fprintf(stderr, "ENDED %d %llx %llx\n", cgp_idx,
                    (unsigned long long)finished, (unsigned long long)ended);
    }
    assert(finished == ended);
  }
}

static void test_rlamc_parse(void) {
  RlamcArgs args;
  ErrorStack *error_stack = error_stack_create();
  rlamc_args_parse("plies=0+2,k=4,m=3,h=2,margin=12,maxbag=20,minbag=1,"
                   "alloc=race,z=1.5,switch=0.01",
                   &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.enabled);
  assert(args.depth == 1);
  assert(args.levels[0].plies_mask == 5U);
  assert(args.levels[0].num_candidates == 4);
  assert(args.levels[0].num_samples == 3);
  assert(args.levels[0].horizon_plies == 2);
  assert(args.levels[0].margin == 12);
  assert(args.levels[0].max_bag == 20);
  assert(args.levels[0].min_bag == 1);
  assert(args.levels[0].alloc == RLAMC_ALLOC_RACE);
  assert(args.levels[0].race_z == 1.5);
  assert(args.levels[0].switch_margin == 0.01);
  // Levels: each starts from the one before it.
  rlamc_args_parse("plies=0+1,lamc=1,m=6/plies=0,m=2,finalists=5", &args,
                   error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.depth == 2);
  assert(args.finalists == 5);
  assert(args.levels[0].plies_mask == 3U);
  assert(args.levels[0].num_samples == 6);
  assert(args.levels[1].plies_mask == 1U);
  assert(args.levels[1].num_samples == 2);
  assert(args.levels[1].lamc_search);
  assert(!args.levels[0].paired);
  assert(args.control_samples == 0);
  rlamc_args_parse("plies=0,lamc=1,cv=8", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.control_samples == 8);
  rlamc_args_parse("plies=0,lamc=1,pair=1", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.levels[0].paired);
  assert(!args.levels[0].dynamic);
  rlamc_args_parse("plies=0,lamc=1,dyn=1,step=3", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.levels[0].dynamic && args.levels[0].step == 3);
  assert(!args.levels[0].bag_cycle);
  rlamc_args_parse("plies=0,lamc=1,cycle=1", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.levels[0].bag_cycle);
  assert(!args.levels[0].skip_finish);
  rlamc_args_parse("plies=0,lamc=1,fin=0", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.levels[0].skip_finish);
  // Defaults: plies=0+1, lamc=1, dcache=1, m=4, h=5, fin=1.
  rlamc_args_parse("on", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.enabled && args.depth == 1);
  assert(args.levels[0].plies_mask == 3U);
  assert(args.levels[0].lamc_search);
  assert(args.levels[0].decision_cache);
  assert(args.levels[0].num_samples == 4);
  assert(args.levels[0].horizon_plies == 5);
  assert(!args.levels[0].skip_finish);
  // A shared search values every candidate after one reply, so its rollouts
  // of a candidate that empties the bag stop there too.
  rlamc_args_parse("plies=0+1,lamc=0,k=5,m=4,share=1", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.levels[0].share);
  assert(args.levels[0].horizon_plies == 1);
  assert(args.levels[0].skip_finish);
  // A LAMC search ignores share, so its rollouts keep their horizon and
  // finish.
  rlamc_args_parse("share=1,h=5", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(args.levels[0].lamc_search);
  assert(args.levels[0].horizon_plies == 5);
  assert(!args.levels[0].skip_finish);
  rlamc_args_parse("off", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(!args.enabled);
  const char *const bad[] = {
      "k=0",     "plies=",  "m=x",         "alloc=fast",          "q=1",
      "k",       "k=2/k=0", "share=1/k=2", "m=1/m=1/m=1/m=1/m=1", "pair=2",
      "cycle=2", "fin=2",   "cv=65"};
  for (int bad_idx = 0; bad_idx < 13; bad_idx++) {
    rlamc_args_parse(bad[bad_idx], &args, error_stack);
    assert(error_stack_top(error_stack) == ERROR_STATUS_RLAMC_BAD_SPEC);
    error_stack_reset(error_stack);
  }
  error_stack_destroy(error_stack);
}

// A top-2 recursive search of one position, for the depth 1 rollout checks
// below. Its candidates are the two plays of highest static equity, and with
// one sample each, it chooses the second when the second's rollout value
// less the first's exceeds the switch margin: setting the margin on either
// side of a value reveals whether the gap between the two rollouts is that
// value.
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
// extra, whose search has the recursive spec given. With pass_first, the
// player on turn in cgp passes first, and the probe's position is the other
// player's turn. Rollouts are scored with the sim's default win% table and a
// spread weight, so both terms of the utility count.
static void rlamc_test_gap_probe_create_with(RlamcTestGapProbe *probe,
                                             const char *extra, const char *cgp,
                                             const char *spec,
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
  rlamc_args_parse(spec, &probe->args, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  probe->game = game;
  probe->eval = (RlamcEval){
      .win_pcts = config_get_win_pcts(probe->config),
      .utility_w_winpct = 1.0,
      .utility_w_spread = 0.5,
      .utility_spread_scale = 100.0,
      .finish_endgame = true,
      .finish_max_bag = 0,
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
  char *spec = get_formatted_string(
      "plies=0,lamc=0,k=2,m=1,h=%d,margin=1000,fin=%d,dcache=0", horizon,
      finish ? 1 : 0);
  rlamc_test_gap_probe_create_with(probe, "", cgp, spec, false);
  free(spec);
}

static void rlamc_test_gap_probe_destroy(RlamcTestGapProbe *probe) {
  rlamc_worker_destroy(probe->worker);
  cross_set_cache_destroy(probe->cross_set_cache);
  config_destroy(probe->config);
}

// Whether the probe's search with seed chooses its second candidate, with
// the switch margin switch_margin.
static bool rlamc_test_picks_second(RlamcTestGapProbe *probe,
                                    const uint64_t seed,
                                    const double switch_margin) {
  probe->args.levels[0].switch_margin = switch_margin;
  const Move *chosen = rlamc_choose_move(probe->worker, &probe->args,
                                         &probe->eval, probe->game, seed, NULL);
  if (compare_moves_without_equity(chosen, &probe->top_two[1], true) == -1) {
    return true;
  }
  assert(compare_moves_without_equity(chosen, &probe->top_two[0], true) == -1);
  return false;
}

// Whether, in the probe's search with seed, the second candidate's rollout
// value less the first's is expected, to within RLAMC_TEST_GAP_TOLERANCE.
static bool rlamc_test_gap_is(RlamcTestGapProbe *probe, const uint64_t seed,
                              const double expected) {
  return rlamc_test_picks_second(probe, seed,
                                 expected - RLAMC_TEST_GAP_TOLERANCE) &&
         !rlamc_test_picks_second(probe, seed,
                                  expected + RLAMC_TEST_GAP_TOLERANCE);
}

// Whether a search of the probe's position with seed and the switch margin
// switch_margin, on a new worker, keeps its first candidate, the top play by
// static equity. With warm, the worker first searches warm's position, with
// the same seed, which fills its finish and rollout caches.
static bool rlamc_test_keeps_first(RlamcTestGapProbe *probe,
                                   const RlamcTestGapProbe *warm,
                                   const uint64_t seed,
                                   const double switch_margin) {
  RlamcWorker *worker =
      rlamc_worker_create(probe->game, probe->cross_set_cache);
  rlamc_worker_reset(worker, 12345);
  if (warm != NULL) {
    rlamc_choose_move(worker, &warm->args, &warm->eval, warm->game, seed, NULL);
  }
  probe->args.levels[0].switch_margin = switch_margin;
  const Move *chosen = rlamc_choose_move(worker, &probe->args, &probe->eval,
                                         probe->game, seed, NULL);
  const bool keeps_first =
      compare_moves_without_equity(chosen, &probe->top_two[0], true) == -1;
  rlamc_worker_destroy(worker);
  return keeps_first;
}

// The switch margin from which a search of the probe's position (see
// rlamc_test_keeps_first) keeps its first candidate: how much more its best
// other candidate is worth to the search than the first.
static double rlamc_test_switch_threshold(RlamcTestGapProbe *probe,
                                          const RlamcTestGapProbe *warm,
                                          const uint64_t seed) {
  double low = -RLAMC_TEST_MARGIN_BOUND;
  double high = RLAMC_TEST_MARGIN_BOUND;
  const bool keeps_at_low = rlamc_test_keeps_first(probe, warm, seed, low);
  const bool keeps_at_high = rlamc_test_keeps_first(probe, warm, seed, high);
  assert(!keeps_at_low);
  assert(keeps_at_high);
  for (int step = 0; step < RLAMC_TEST_THRESHOLD_STEPS; step++) {
    const double middle = 0.5 * (low + high);
    if (middle <= low || middle >= high) {
      break;
    }
    if (rlamc_test_keeps_first(probe, warm, seed, middle)) {
      high = middle;
    } else {
      low = middle;
    }
  }
  return high;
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
// player on turn and turned to the mover's, blended with that spread plus
// leaves. Sets *final_spread to the mover's spread where the rollout stops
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
        sim_utility_blend(win_pct, spread + leftover, eval->utility_w_winpct,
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
  const RlamcLevel *level = &probe->args.levels[0];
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

// The value of a depth 1 rollout that stops at its horizon (fin=0), from an
// empty bag so that no draw is random: the win% table at the spread plus the
// leaves the last two plays keep, each with the sign of the player who keeps
// it, looked up from the view of the player on turn and turned to the
// mover's. With h=1 the rollout stops with the mover on turn, with h=2 with
// the other player on turn. Checked against rlamc_test_rollout_value.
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
// the game ends in its finish (h=0,fin=1) or inside its horizon (h=16,fin=0).
// From an empty bag, where the mover's top static play wins the game played
// out and the second loses it, so a result scored from the wrong side would
// show. Checked against rlamc_test_rollout_value.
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

// A depth 1 rollout that finishes the game (fin=1) from an empty bag plays
// its last horizon ply with the cross-sets updated, as every other ply: the
// finish that follows generates its plays on the board that ply leaves.
// With h=1 and h=2, where neither candidate's rollout ends the game inside
// its horizon, so the finish runs after the last horizon ply. Checked
// against rlamc_test_rollout_value, which plays every ply with its
// cross-sets updated; a finish from the cross-sets of the board before the
// last horizon ply would miss plays that board allows or make plays it
// does not, and change the values.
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
// settings extra and the recursive spec, searched on a worker that first
// searched the position of warm_cgp, must give the switch threshold that a
// new worker gives, while the warm position's own threshold differs. With
// a pass flag, the player on turn in that cgp passes first.
static void rlamc_test_cache_matches_fresh(const char *extra,
                                           const char *warm_cgp,
                                           const bool warm_pass,
                                           const char *cgp, const bool pass,
                                           const char *spec) {
  RlamcTestGapProbe warm;
  RlamcTestGapProbe probe;
  rlamc_test_gap_probe_create_with(&warm, extra, warm_cgp, spec, warm_pass);
  rlamc_test_gap_probe_create_with(&probe, extra, cgp, spec, pass);
  // Both positions have the same board and the same rack on turn, so each
  // candidate leaves the same board and racks in both.
  for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
    assert(compare_moves_without_equity(&warm.top_two[cand_idx],
                                        &probe.top_two[cand_idx], true) == -1);
  }
  const double fresh = rlamc_test_switch_threshold(&probe, NULL, 1);
  const double warm_fresh = rlamc_test_switch_threshold(&warm, NULL, 1);
  if (getenv("RLAMC_TEST_DEBUG")) {
    (void)fprintf(stderr, "CACHE fresh %.17g warm position %.17g\n", fresh,
                  warm_fresh);
  }
  assert(fabs(fresh - warm_fresh) > RLAMC_TEST_STALE_GAP);
  const bool keeps_below = rlamc_test_keeps_first(
      &probe, &warm, 1, fresh - RLAMC_TEST_GAP_TOLERANCE);
  const bool keeps_above = rlamc_test_keeps_first(
      &probe, &warm, 1, fresh + RLAMC_TEST_GAP_TOLERANCE);
  assert(!keeps_below);
  assert(keeps_above);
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
// The rollout key's last term, the candidate's leave value, has no case: a
// rollout from an empty bag with the finish on plays the game to its end,
// and an ended game is scored without leaves, so that term changes no value.
static void test_rlamc_caches_match_fresh(void) {
  const char *spread_board = RLAMC_TEST_SPREAD_BOARD;
  const char *top_two_spec =
      "plies=0,lamc=0,k=2,m=1,h=5,margin=1000,fin=1,dcache=0";
  char *spread_warm =
      get_formatted_string("%s 584/389 0 -lex NWL20", spread_board);
  char *spread_cgp =
      get_formatted_string("%s 384/389 0 -lex NWL20", spread_board);
  rlamc_test_cache_matches_fresh("", spread_warm, false, spread_cgp, false,
                                 top_two_spec);
  free(spread_warm);
  free(spread_cgp);

  const char *scoreless_board = RLAMC_TEST_SCORELESS_BOARD;
  char *scoreless_warm =
      get_formatted_string("%s 0 -lex NWL20", scoreless_board);
  char *scoreless_cgp =
      get_formatted_string("%s 4 -lex NWL20", scoreless_board);
  rlamc_test_cache_matches_fresh(
      "", scoreless_warm, false, scoreless_cgp, false,
      "plies=0,lamc=1,universe=2,pool=2,rounds=1,m=1,h=5,dcache=0");
  free(scoreless_warm);
  free(scoreless_cgp);

  const char *seats_board = RLAMC_TEST_SEATS_BOARD;
  char *seats_warm =
      get_formatted_string("%s AEEIIIW/AERRST 439/506 0", seats_board);
  char *seats_cgp =
      get_formatted_string("%s AERRST/AEEIIIW 506/439 0", seats_board);
  rlamc_test_cache_matches_fresh(
      "-l1 CSW21 -l2 NWL20", seats_warm, false, seats_cgp, true,
      "plies=0,lamc=0,k=2,m=1,h=0,margin=1000,fin=1,dcache=0");
  free(seats_warm);
  free(seats_cgp);
}

// One check of the decision cache (see
// test_rlamc_decision_cache_matches_fresh): the positions of cgp and warm_cgp,
// with the config settings extra and the recursive spec, which caches
// decisions, choose differently at a switch margin between their switch
// thresholds; with that margin, the position of cgp, searched on a worker that
// first searched the position of warm_cgp, must choose as on a new worker.
// Searched twice on one worker, it is found in the cache the second time. With
// a pass flag, the player on turn in that cgp passes first.
static void
rlamc_test_decision_cache_matches_fresh(const char *extra, const char *warm_cgp,
                                        const bool warm_pass, const char *cgp,
                                        const bool pass, const char *spec) {
  RlamcTestGapProbe warm;
  RlamcTestGapProbe probe;
  rlamc_test_gap_probe_create_with(&warm, extra, warm_cgp, spec, warm_pass);
  rlamc_test_gap_probe_create_with(&probe, extra, cgp, spec, pass);
  assert(probe.args.levels[0].decision_cache);
  // The same board and rack on turn, and so the same candidates.
  for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
    assert(compare_moves_without_equity(&warm.top_two[cand_idx],
                                        &probe.top_two[cand_idx], true) == -1);
  }
  const double fresh = rlamc_test_switch_threshold(&probe, NULL, 1);
  const double warm_fresh = rlamc_test_switch_threshold(&warm, NULL, 1);
  if (getenv("RLAMC_TEST_DEBUG")) {
    (void)fprintf(stderr, "DECISION fresh %.17g warm position %.17g\n", fresh,
                  warm_fresh);
  }
  assert(fabs(fresh - warm_fresh) > RLAMC_TEST_STALE_GAP);
  const double switch_margin = 0.5 * (fresh + warm_fresh);
  const bool keeps_fresh =
      rlamc_test_keeps_first(&probe, NULL, 1, switch_margin);
  const bool warm_keeps_fresh =
      rlamc_test_keeps_first(&warm, NULL, 1, switch_margin);
  assert(keeps_fresh != warm_keeps_fresh);
  warm.args.levels[0].switch_margin = switch_margin;
  rlamc_totals_reset();
  const bool keeps_after_warm =
      rlamc_test_keeps_first(&probe, &warm, 1, switch_margin);
  assert(keeps_after_warm == keeps_fresh);
  assert(rlamc_get_totals().decision_hits == 0);
  const bool keeps_again =
      rlamc_test_keeps_first(&probe, &probe, 1, switch_margin);
  assert(keeps_again == keeps_fresh);
  assert(rlamc_get_totals().decision_hits == 1);
  rlamc_test_gap_probe_destroy(&probe);
  rlamc_test_gap_probe_destroy(&warm);
}

// A depth 1 search with the decision cache (dcache=1) hands back the play
// cached under the key of its position: its board, the rack on turn, the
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
  const char *top_two_spec =
      "plies=0,lamc=0,k=2,m=1,h=5,margin=1000,fin=1,dcache=1";
  char *spread_warm =
      get_formatted_string("%s 584/389 0 -lex NWL20", RLAMC_TEST_SPREAD_BOARD);
  char *spread_cgp =
      get_formatted_string("%s 384/389 0 -lex NWL20", RLAMC_TEST_SPREAD_BOARD);
  rlamc_test_decision_cache_matches_fresh("", spread_warm, false, spread_cgp,
                                          false, top_two_spec);
  free(spread_warm);
  free(spread_cgp);

  char *scoreless_warm =
      get_formatted_string("%s 0 -lex NWL20", RLAMC_TEST_SCORELESS_BOARD);
  char *scoreless_cgp =
      get_formatted_string("%s 4 -lex NWL20", RLAMC_TEST_SCORELESS_BOARD);
  rlamc_test_decision_cache_matches_fresh(
      "", scoreless_warm, false, scoreless_cgp, false,
      "plies=0,lamc=1,universe=2,pool=2,rounds=1,m=1,h=5,dcache=1");
  free(scoreless_warm);
  free(scoreless_cgp);

  char *seats_warm = get_formatted_string("%s AEEIIIW/AERRST 439/506 1",
                                          RLAMC_TEST_SEATS_BOARD);
  char *seats_cgp = get_formatted_string("%s AERRST/AEEIIIW 506/439 0",
                                         RLAMC_TEST_SEATS_BOARD);
  rlamc_test_decision_cache_matches_fresh(
      "-l1 CSW21 -l2 NWL20", seats_warm, false, seats_cgp, true,
      "plies=0,lamc=0,k=2,m=1,h=0,margin=1000,fin=1,dcache=1");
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

// A sim of JOSH2_CGP with the recursive spec rlamc, LAMC and the finish off,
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
      "false -rlamc %s",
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
  rlamc_args_parse("dcache=0", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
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
      .finish_max_bag = 0,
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

// The value of a depth 1 rollout (h=5, finished) of the play move_string
// in the game of config, by rlamc_test_rollout_value.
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
  rlamc_args_parse("dcache=0", &args, error_stack);
  assert(error_stack_is_empty(error_stack));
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
      .finish_max_bag = 0,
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
  rlamc_worker_destroy(worker);
  cross_set_cache_destroy(cross_set_cache);
  config_destroy(config);
}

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

// A probe for a depth 1 LAMC search (lamc=1) of the position of cgp (a cgp
// command) with the recursive spec given, on the probe's worker. The caller
// destroys the probe.
static void rlamc_test_lamc_probe_create(RlamcTestGapProbe *probe,
                                         const char *cgp, const char *spec) {
  rlamc_test_gap_probe_create_with(probe, "", cgp, spec, false);
  assert(probe->args.levels[0].lamc_search);
  assert(!probe->args.levels[0].paired);
  assert(!probe->args.levels[0].dynamic);
  assert(!probe->args.levels[0].decision_cache);
}

// The evaluated play of the probe's last LAMC search with the best value
// less the switch margin, which every play but the top static one (play 0)
// gives up: by the surrogate's posterior mean, or with raw by the mean of its
// own rollouts.
static int rlamc_test_lamc_best(RlamcTestGapProbe *probe, const bool raw) {
  const double switch_margin = probe->args.levels[0].switch_margin;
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
    if (play_idx != 0) {
      value -= switch_margin;
    }
    if (value > best_value) {
      best_value = value;
      best = play_idx;
    }
  }
  return best;
}

// A depth 1 LAMC search chooses by its surrogate: the evaluated play of best
// posterior mean, less the switch margin, not the play whose own few
// rollouts ran best. The surrogate's shrinkage is what keeps a play with a
// few lucky rollouts from winning. At this bag-6 position the surrogate
// chooses plays other than the top static one at some seeds, and the two
// rankings choose different plays at most seeds; at every seed the search
// chooses the surrogate's.
static void test_rlamc_lamc_chooses_by_posterior(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(&probe, "cgp " RLAMC_TEST_BAG6_CGP,
                               "plies=0,lamc=1,switch=0.002,dcache=0");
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

// The first pool of a depth 1 LAMC search: the top static_seeds plays by
// static equity, then plays chosen one at a time as far as possible in the
// play embedding from those chosen before, so that the first fit sees plays
// unlike the top static ones. After one round the evaluated plays are that
// pool, in the order it was chosen. Each farthest pick is checked by brute
// force over the search's embedding: it is at least as far from the plays
// chosen before it as any play not yet chosen.
static void test_rlamc_lamc_first_pool_spreads(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(&probe, "cgp " JOSH2_CGP,
                               "plies=0,lamc=1,rounds=1,dcache=0");
  const int pool_size = probe.args.levels[0].pool_size;
  const int num_seeds = probe.args.levels[0].static_seeds;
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
  rlamc_test_lamc_probe_create(&probe, "cgp " JOSH2_CGP,
                               "plies=0,lamc=1,dcache=0");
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
  rlamc_test_lamc_probe_create(&probe, "cgp " JOSH2_CGP,
                               "plies=0,lamc=1,dcache=0");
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
      gp, GP_KERNEL_MATERN52, 0.0, inverse_length_scales, multiples,
      num_multiples, points, values, noise, num_evaluated);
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
      "plies=0,lamc=1,dcache=0");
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

// After a round, a depth 1 LAMC search keeps its keep best evaluated plays by
// the surrogate's mean and fills the rest of the next pool with the
// unevaluated plays of highest upper confidence bound (the surrogate's mean
// plus ucb_beta standard deviations), highest first. The state after r
// rounds is an r-round search's; the plays an (r+1)-round search with the
// same seed keeps and adds are checked against a brute-force ranking of
// every play by that state, which also checks the scan that skips plays
// whose bound cannot reach the pool. After the first round the surrogate is
// often nearly flat, its deviation the same at every play, so later rounds
// are checked too: at some of them, ranking by the lower bound (the mean
// less ucb_beta deviations) would add other plays.
static void test_rlamc_lamc_rounds_propose_by_upper_bound(void) {
  RlamcTestGapProbe probe;
  rlamc_test_lamc_probe_create(&probe, "cgp " JOSH2_CGP,
                               "plies=0,lamc=1,dcache=0");
  const RlamcLevel *level = &probe.args.levels[0];
  const int pool_size = level->pool_size;
  const int keep = level->keep;
  const int num_new = pool_size - keep;
  const int samples_each = level->num_samples;
  assert(keep > 0 && num_new > 0 && level->ucb_beta > 0.0);
  assert(level->stop_z == 0.0);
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
      // The keep best evaluated plays by the surrogate's mean.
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
      rlamc_test_top_bounds(&probe, is_evaluated, level->ucb_beta, num_new,
                            expected_new);
      int lower_new[RLAMC_MAX_POOL_SIZE];
      rlamc_test_top_bounds(&probe, is_evaluated, -level->ucb_beta, num_new,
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

// A recursive search chooses the play at the rollout plies its spec names
// (plies=0 for the reply to the play simulated, plies=1 for the play after
// it), and at no other: with the search at ply 1, every play's statistics
// of ply 0 are the standard sim's, and those of ply 1 are not; with it at
// ply 0, those of ply 0 are not.
static void test_rlamc_searches_named_plies(void) {
  uint64_t standard[2];
  uint64_t first[2];
  uint64_t second[2];
  uint64_t results_hash;
  RlamcTotals totals;
  rlamc_test_sim_fingerprints("off", standard, &results_hash, &totals);
  assert(totals.searches == 0);
  rlamc_test_sim_fingerprints("plies=0,lamc=0,k=3,m=2,h=1,dcache=0", first,
                              &results_hash, &totals);
  assert(first[0] != standard[0]);
  assert(totals.switched > 0);
  rlamc_test_sim_fingerprints("plies=1,lamc=0,k=3,m=2,h=1,dcache=0", second,
                              &results_hash, &totals);
  assert(second[0] == standard[0]);
  assert(second[1] != standard[1]);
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
  rlamc_test_sim_fingerprints("off", ply_hashes, &results_hash, &totals);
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
// player's settings (-lamc1/-lamc2, -rlamc1/-rlamc2, -sfinish1/-sfinish2)
// reaching that player's sims, and only them, though both players' sims
// share one context. One player has every option on and the other every
// option off, and both sim, in games that are the same in every run (see
// rlamc_test_autoplay). The searches happen, the recursive ones finish games
// (which they do only with the finish on), and they happen on the turns of
// the player with the options on alone: changing the other player's
// iterations, which would change the searches of its turns, changes none.
static void test_rlamc_autoplay_player_settings(void) {
  const char *spec = "plies=0,lamc=0,k=2,m=1,h=1,dcache=0";
  for (int on_idx = 0; on_idx < 2; on_idx++) {
    const int off_idx = 1 - on_idx;
    RlamcTestAutoplayTotals totals[2];
    for (int run_idx = 0; run_idx < 2; run_idx++) {
      char *players = get_formatted_string(
          "-lamc%d true -rlamc%d %s -sfinish%d true -i%d 40 "
          "-lamc%d false -rlamc%d off -sfinish%d false -i%d %d",
          on_idx + 1, on_idx + 1, spec, on_idx + 1, on_idx + 1, off_idx + 1,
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

void test_rlamc(void) {
  test_rlamc_parse();
  test_rlamc_ended_rollout_scored_as_finish();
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
  test_rlamc_searches_named_plies();
  test_rlamc_standard_sim_pinned();
  test_rlamc_autoplay_player_settings();
  const char *const specs[] = {
      "off",
      "on",
      "plies=0,lamc=0,k=4,m=3,h=1,dcache=0",
      "plies=0+1,lamc=0,k=3,m=2,h=2,alloc=race,z=1,dcache=0",
      "plies=0+1,lamc=0,k=5,m=4,share=1,dcache=0",
      "plies=0+1,lamc=0,k=4,m=3,dcache=1",
      "plies=0,lamc=1,pool=5,keep=2,rounds=3,m=2,stop=1,dcache=0",
      "plies=0,lamc=0,k=3,m=2,h=1,dcache=0/plies=0,k=2,m=1,dcache=1",
      "plies=0,lamc=1,pool=4,keep=2,rounds=2,m=2,dcache=1/plies=0,lamc=0,k=2",
      "plies=0,lamc=1,pool=5,keep=2,rounds=3,m=2,pair=1,dcache=0",
      "plies=0,lamc=1,pool=5,rounds=3,m=2,dyn=1,step=1,pair=1,dcache=0",
      "plies=0,lamc=1,pool=5,keep=2,rounds=3,m=2,cycle=1,dcache=0",
      "plies=0,lamc=1,pool=5,keep=2,rounds=3,m=2,fin=0,cv=3,dcache=0"};
  for (int spec_idx = 0; spec_idx < 13; spec_idx++) {
    const uint64_t one = rlamc_test_sim(1, specs[spec_idx]);
    const uint64_t several = rlamc_test_sim(4, specs[spec_idx]);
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
                     "-lamc true -sfinish true -rlamc on");
  char *full = get_formatted_string(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-sinfer false -savesettings false -hr false %s",
      settings);
  Config *config = config_create_or_die(full);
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
      "switched %.1f%%, samples %llu, cache hits %llu misses %llu "
      "(%.1f%% hit), decision hits %llu, inner searches %llu, stopped %llu, "
      "finishes %llu (hits %llu), static rollouts %llu (hits %llu)\n",
      seconds, (unsigned long long)sim_results_get_iteration_count(sim_results),
      (unsigned long long)totals.searches,
      totals.searches ? (double)totals.candidates / (double)totals.searches
                      : 0.0,
      totals.searches
          ? 100.0 * (double)totals.switched / (double)totals.searches
          : 0.0,
      (unsigned long long)totals.samples, (unsigned long long)totals.cache_hits,
      (unsigned long long)totals.cache_misses,
      (totals.cache_hits + totals.cache_misses) > 0
          ? 100.0 * (double)totals.cache_hits /
                (double)(totals.cache_hits + totals.cache_misses)
          : 0.0,
      (unsigned long long)totals.decision_hits,
      (unsigned long long)totals.inner_searches,
      (unsigned long long)totals.stopped, (unsigned long long)totals.finishes,
      (unsigned long long)totals.finish_hits,
      (unsigned long long)totals.static_rollouts,
      (unsigned long long)totals.rollout_hits);
  config_destroy(config);
}

// Ground truth tables (on demand: rlamcgt, rlamceval).
//
// rlamcgt writes a table of positions and, for each, the continuation value
// of each of its top plays by static equity: RGT_CANDS plays, each played out
// RCR_CONTS times by the continuation engine on the same continuation seeds,
// so that the plays' values are compared on common random numbers.
// rlamceval then scores sim settings against the table without playing
// anything out: each settings' play in each position is looked up, and its
// regret is the best value in the position less its own. A play outside the
// table is counted, not scored.
//
// Settings (and RCR_* as above for positions and the continuation engine):
//   RGT_FILE     the table (default rlamc_gt.txt)
//   RGT_CANDS    plays valued per position (default 10)
//   RE_METHODS   |-separated sim settings to score, each after RCR_BASE

enum {
  RGT_MAX_CANDS = 64,
  RGT_MAX_CONTS = 1024,
  RGT_LINE_SIZE = 65536,
};

typedef struct GtPosition {
  Game *game;
  int bag;
  int pos_id;
  int num_cands;
  Move cands[RGT_MAX_CANDS];
  // num_cands x num_conts results for the mover.
  double *wins;
  double *spreads;
} GtPosition;

typedef struct GtShared {
  GtPosition *positions;
  int num_positions;
  int num_cands;
  int num_conts;
  FILE *out;
  cpthread_mutex_t out_mutex;
  atomic_int next_position;
} GtShared;

// The top num_cands plays of game by static equity, best first.
static int gt_candidates(const Game *game, const int num_cands, Move *out) {
  MoveList *move_list = move_list_create(num_cands);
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
  const int count = move_list_get_count(move_list);
  for (int move_idx = 0; move_idx < count; move_idx++) {
    move_copy(&out[move_idx], move_list_get_move(move_list, move_idx));
  }
  move_list_destroy(move_list);
  return count;
}

static uint64_t gt_cont_seed(const int pos_id, const int cont_idx) {
  return rcr_mix(rcr_mix(0x6A09E667ULL + (uint64_t)pos_id) ^
                 (0x51ED27ULL + (uint64_t)cont_idx));
}

// Plays candidate cand_idx of position out num_conts times.
static void gt_value_candidate(RcrWorker *worker, GtPosition *position,
                               const int cand_idx, const int num_conts) {
  const int mover = game_get_player_on_turn_index(position->game);
  const int other = 1 - mover;
  for (int cont_idx = 0; cont_idx < num_conts; cont_idx++) {
    const uint64_t cont_seed = gt_cont_seed(position->pos_id, cont_idx);
    game_copy(worker->game, position->game);
    return_rack_to_bag(worker->game, other);
    game_seed(worker->game, cont_seed);
    draw_to_full_rack(worker->game, other);
    play_move(&position->cands[cand_idx], worker->game, NULL);
    double spread;
    const double win = rcr_play_out(worker, mover, cont_seed, &spread);
    position->wins[cand_idx * num_conts + cont_idx] = win;
    position->spreads[cand_idx * num_conts + cont_idx] = spread;
  }
}

static void gt_write_position(GtShared *shared, const GtPosition *position) {
  // The opponent's rack is not part of the position: the sims and the
  // continuations draw it from the unseen tiles.
  Game *copy = game_duplicate(position->game);
  return_rack_to_bag(copy, 1 - game_get_player_on_turn_index(copy));
  char *cgp = game_get_cgp(copy, true);
  game_destroy(copy);
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb, "GTPOS %d %d %d %d %s\n", position->pos_id, position->bag,
      position->num_cands, shared->num_conts, cgp);
  free(cgp);
  for (int cand_idx = 0; cand_idx < position->num_cands; cand_idx++) {
    string_builder_add_formatted_string(sb, "GTCAND %d %d", position->pos_id,
                                        cand_idx);
    for (int cont_idx = 0; cont_idx < shared->num_conts; cont_idx++) {
      string_builder_add_formatted_string(
          sb, " %g:%g", position->wins[cand_idx * shared->num_conts + cont_idx],
          position->spreads[cand_idx * shared->num_conts + cont_idx]);
    }
    string_builder_add_string(sb, "\n");
  }
  cpthread_mutex_lock(&shared->out_mutex);
  (void)fputs(string_builder_peek(sb), shared->out);
  (void)fflush(shared->out);
  cpthread_mutex_unlock(&shared->out_mutex);
  string_builder_destroy(sb);
}

typedef struct GtWorkerArgs {
  RcrWorker *worker;
  GtShared *gt;
} GtWorkerArgs;

static void *gt_worker_run(void *data) {
  const GtWorkerArgs *args = (const GtWorkerArgs *)data;
  GtShared *gt = args->gt;
  while (true) {
    const int pos_idx = atomic_fetch_add(&gt->next_position, 1);
    if (pos_idx >= gt->num_positions) {
      break;
    }
    GtPosition *position = &gt->positions[pos_idx];
    position->num_cands =
        gt_candidates(position->game, gt->num_cands, position->cands);
    position->wins =
        malloc_or_die(sizeof(double) * position->num_cands * gt->num_conts);
    position->spreads =
        malloc_or_die(sizeof(double) * position->num_cands * gt->num_conts);
    for (int cand_idx = 0; cand_idx < position->num_cands; cand_idx++) {
      gt_value_candidate(args->worker, position, cand_idx, gt->num_conts);
    }
    gt_write_position(gt, position);
    printf("RGT position %d (bag %d) done\n", position->pos_id, position->bag);
    (void)fflush(stdout);
  }
  return NULL;
}

// The workers, each with its own game, lists and sim contexts for settings
// base_args, and endgame solving at eg_plies.
static RcrWorker *rcr_workers_create(RcrShared *shared, const Game *game,
                                     const int num_threads) {
  RcrWorker *workers = calloc_or_die(num_threads, sizeof(RcrWorker));
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    RcrWorker *worker = &workers[worker_idx];
    worker->shared = shared;
    worker->worker_idx = worker_idx;
    worker->game = game_duplicate(game);
    for (int method = 0; method < RCR_NUM_METHODS; method++) {
      worker->lists[method] = move_list_create(shared->num_plays[method]);
      worker->ctxs[method] = NULL;
      worker->results[method] = sim_results_create(0.0);
    }
    worker->solver = autoplay_solver_ctx_create();
    autoplay_solver_settings_set_defaults(&worker->solver_settings);
    worker->solver_settings.endgame_plies = shared->eg_plies;
    worker->solver_settings.peg_max_bag = 0;
    worker->error_stack = error_stack_create();
  }
  return workers;
}

static void rcr_workers_destroy(RcrWorker *workers, const int num_threads) {
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    RcrWorker *worker = &workers[worker_idx];
    game_destroy(worker->game);
    for (int method = 0; method < RCR_NUM_METHODS; method++) {
      move_list_destroy(worker->lists[method]);
      sim_ctx_destroy(worker->ctxs[method]);
      sim_results_destroy(worker->results[method]);
    }
    autoplay_solver_ctx_destroy(worker->solver);
    error_stack_destroy(worker->error_stack);
  }
  free(workers);
}

void test_rlamc_gt(void) {
  log_set_level(LOG_FATAL);
  const int num_positions = rcr_env_int("RCR_POSITIONS", 200);
  const int min_bag = rcr_env_int("RCR_MIN_BAG", 1);
  const int max_bag = rcr_env_int("RCR_MAX_BAG", 20);
  int num_threads = rcr_env_int("RCR_THREADS", 10);
  if (num_threads > RCR_MAX_THREADS) {
    num_threads = RCR_MAX_THREADS;
  }
  const char *lexicon = rcr_env_string("RCR_LEX", "CSW21");
  const char *cont_settings = rcr_env_string(
      "RCR_CONT", "-plies 2 -numplays 8 -it 300 -scond none -tlim 0 "
                  "-minplayiterations 10 -sbagcycle false");
  RcrShared shared;
  memset(&shared, 0, sizeof(shared));
  shared.num_threads = num_threads;
  shared.eg_plies = rcr_env_int("RCR_EG_PLIES", 4);
  Config *config = rcr_config(lexicon, cont_settings);
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  for (int method = 0; method < RCR_NUM_METHODS; method++) {
    config_fill_sim_args(config, NULL, NULL, NULL, NULL,
                         &shared.base_args[method]);
    shared.num_plays[method] = shared.base_args[method].num_plays;
  }
  shared.tt = transposition_table_create(RCR_TT_FRACTION);

  GtShared gt;
  memset(&gt, 0, sizeof(gt));
  gt.num_cands = rcr_env_int("RGT_CANDS", 10);
  gt.num_conts = rcr_env_int("RCR_CONTS", 32);
  assert(gt.num_cands <= RGT_MAX_CANDS && gt.num_conts <= RGT_MAX_CONTS);
  RcrPosition *made = calloc_or_die(num_positions, sizeof(RcrPosition));
  const int first_game = rcr_env_int("RCR_FIRST_GAME", 0);
  gt.num_positions =
      rcr_make_positions(config_get_game(config), made, num_positions, min_bag,
                         max_bag, (uint64_t)first_game);
  gt.positions = calloc_or_die(gt.num_positions, sizeof(GtPosition));
  for (int pos_idx = 0; pos_idx < gt.num_positions; pos_idx++) {
    gt.positions[pos_idx].game = made[pos_idx].game;
    gt.positions[pos_idx].bag = made[pos_idx].bag;
    gt.positions[pos_idx].pos_id = first_game * 1000 + pos_idx;
  }
  free(made);
  const char *file = rcr_env_string("RGT_FILE", "rlamc_gt.txt");
  gt.out = fopen_or_die(file, "a");
  cpthread_mutex_init(&gt.out_mutex);
  atomic_init(&gt.next_position, 0);
  printf("RGT: %d positions, bag %d to %d, %d plays, %d continuations, %d "
         "threads, to %s\nRGT cont: %s\n",
         gt.num_positions, min_bag, max_bag, gt.num_cands, gt.num_conts,
         num_threads, file, cont_settings);
  (void)fflush(stdout);
  RcrWorker *workers =
      rcr_workers_create(&shared, gt.positions[0].game, num_threads);
  GtWorkerArgs *worker_args = malloc_or_die(sizeof(GtWorkerArgs) * num_threads);
  cpthread_t *threads = malloc_or_die(sizeof(cpthread_t) * num_threads);
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    worker_args[worker_idx].worker = &workers[worker_idx];
    worker_args[worker_idx].gt = &gt;
    cpthread_create(&threads[worker_idx], gt_worker_run,
                    &worker_args[worker_idx]);
  }
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    cpthread_join(threads[worker_idx]);
  }
  (void)fclose(gt.out);
  rcr_workers_destroy(workers, num_threads);
  free(worker_args);
  free(threads);
  for (int pos_idx = 0; pos_idx < gt.num_positions; pos_idx++) {
    game_destroy(gt.positions[pos_idx].game);
    free(gt.positions[pos_idx].wins);
    free(gt.positions[pos_idx].spreads);
  }
  free(gt.positions);
  transposition_table_destroy(shared.tt);
  config_destroy(config);
}

// The evaluation of sim settings against a table.

typedef struct EvalShared {
  GtPosition *positions;
  int num_positions;
  int num_conts;
  int num_methods;
  // num_methods x num_positions: the index of the play chosen, or -1 when
  // it is outside the table.
  int *chosen;
  double *seconds;
  int method;
  atomic_int next_position;
} EvalShared;

typedef struct EvalWorkerArgs {
  RcrWorker *worker;
  EvalShared *eval;
} EvalWorkerArgs;

static void *eval_worker_run(void *data) {
  const EvalWorkerArgs *args = (const EvalWorkerArgs *)data;
  EvalShared *eval = args->eval;
  RcrWorker *worker = args->worker;
  while (true) {
    const int pos_idx = atomic_fetch_add(&eval->next_position, 1);
    if (pos_idx >= eval->num_positions) {
      break;
    }
    const GtPosition *position = &eval->positions[pos_idx];
    game_copy(worker->game, position->game);
    Move chosen;
    const double start = (double)ctimer_monotonic_ns() / 1e9;
    rcr_choose(worker, RCR_METHOD_A,
               rcr_mix(0x243F6A88ULL + (uint64_t)position->pos_id), &chosen);
    eval->seconds[eval->method * eval->num_positions + pos_idx] =
        (double)ctimer_monotonic_ns() / 1e9 - start;
    int index = -1;
    for (int cand_idx = 0; cand_idx < position->num_cands; cand_idx++) {
      if (compare_moves_without_equity(&chosen, &position->cands[cand_idx],
                                       true) == -1) {
        index = cand_idx;
        break;
      }
    }
    eval->chosen[eval->method * eval->num_positions + pos_idx] = index;
  }
  return NULL;
}

static double gt_mean(const GtPosition *position, const int num_conts,
                      const int cand_idx, const bool spread) {
  const double *values = spread ? position->spreads : position->wins;
  double sum = 0.0;
  for (int cont_idx = 0; cont_idx < num_conts; cont_idx++) {
    sum += values[cand_idx * num_conts + cont_idx];
  }
  return sum / num_conts;
}

// Loads the table in file, whose positions are in the lexicon of config's
// game.
static int gt_load(const char *file, Config *config, GtPosition **out,
                   int *num_conts) {
  FILE *in = fopen_or_die(file, "r");
  char *line = malloc_or_die(RGT_LINE_SIZE);
  int capacity = 64;
  int count = 0;
  GtPosition *positions = calloc_or_die(capacity, sizeof(GtPosition));
  GtPosition *current = NULL;
  while (fgets(line, RGT_LINE_SIZE, in)) {
    if (strncmp(line, "GTPOS ", 6) == 0) {
      int pos_id = 0;
      int bag = 0;
      int cands = 0;
      int conts = 0;
      int consumed = 0;
      // NOLINTNEXTLINE(cert-err34-c)
      if (sscanf(line, "GTPOS %d %d %d %d %n", &pos_id, &bag, &cands, &conts,
                 &consumed) != 4) {
        log_fatal("bad table line: %s", line);
      }
      char *cgp = line + consumed;
      cgp[strcspn(cgp, "\n")] = '\0';
      char *load = get_formatted_string("cgp %s", cgp);
      load_and_exec_config_or_die(config, load);
      free(load);
      if (count == capacity) {
        capacity *= 2;
        positions = realloc_or_die(positions, sizeof(GtPosition) * capacity);
      }
      current = &positions[count++];
      memset(current, 0, sizeof(GtPosition));
      current->game = game_duplicate(config_get_game(config));
      current->bag = bag;
      current->pos_id = pos_id;
      current->num_cands = gt_candidates(current->game, cands, current->cands);
      assert(current->num_cands == cands);
      *num_conts = conts;
      current->wins = malloc_or_die(sizeof(double) * cands * conts);
      current->spreads = malloc_or_die(sizeof(double) * cands * conts);
    } else if (strncmp(line, "GTCAND ", 7) == 0) {
      int pos_id = 0;
      int cand_idx = 0;
      int consumed = 0;
      // NOLINTNEXTLINE(cert-err34-c)
      if (sscanf(line, "GTCAND %d %d%n", &pos_id, &cand_idx, &consumed) != 2 ||
          current == NULL || pos_id != current->pos_id) {
        log_fatal("bad table line: %s", line);
      }
      const char *cursor = line + consumed;
      for (int cont_idx = 0; cont_idx < *num_conts; cont_idx++) {
        double win = 0;
        double spread = 0;
        int used = 0;
        // NOLINTNEXTLINE(cert-err34-c)
        if (sscanf(cursor, " %lf:%lf%n", &win, &spread, &used) != 2) {
          log_fatal("bad table line: %s", line);
        }
        cursor += used;
        current->wins[cand_idx * *num_conts + cont_idx] = win;
        current->spreads[cand_idx * *num_conts + cont_idx] = spread;
      }
    }
  }
  free(line);
  (void)fclose(in);
  *out = positions;
  return count;
}

// The mean of candidate cand_idx's results over the continuations of one
// half: even (half 0) or odd (half 1).
static double gt_half_mean(const GtPosition *position, const int num_conts,
                           const int cand_idx, const int half) {
  double sum = 0.0;
  int count = 0;
  for (int cont_idx = half; cont_idx < num_conts; cont_idx += 2) {
    sum += position->wins[cand_idx * num_conts + cont_idx];
    count++;
  }
  return count > 0 ? sum / count : 0.0;
}

// Regret of cand_idx against an oracle that picks the best play on one half
// of the continuations and is scored on the other, averaged over both
// splits: free of the bias of taking the best of noisy means.
static double gt_oracle_regret(const GtPosition *position, const int num_conts,
                               const int cand_idx) {
  double regret = 0.0;
  for (int half = 0; half < 2; half++) {
    int best = 0;
    for (int other = 1; other < position->num_cands; other++) {
      if (gt_half_mean(position, num_conts, other, half) >
          gt_half_mean(position, num_conts, best, half)) {
        best = other;
      }
    }
    regret += gt_half_mean(position, num_conts, best, 1 - half) -
              gt_half_mean(position, num_conts, cand_idx, 1 - half);
  }
  return regret / 2.0;
}

void test_rlamc_eval(void) {
  log_set_level(LOG_FATAL);
  int num_threads = rcr_env_int("RCR_THREADS", 10);
  if (num_threads > RCR_MAX_THREADS) {
    num_threads = RCR_MAX_THREADS;
  }
  const char *lexicon = rcr_env_string("RCR_LEX", "CSW21");
  const char *base =
      rcr_env_string("RCR_BASE", "-plies 2 -numplays 10 -scond none -tlim 0 "
                                 "-minplayiterations 10");
  StringSplitter *methods = split_string(
      rcr_env_string("RE_METHODS", "-it 1000|-it 1000 -rlamc plies=0"), '|',
      false);
  const int num_methods = string_splitter_get_number_of_items(methods);
  Config *loader = rcr_config(lexicon, "");
  EvalShared eval;
  memset(&eval, 0, sizeof(eval));
  eval.num_positions = gt_load(rcr_env_string("RGT_FILE", "rlamc_gt.txt"),
                               loader, &eval.positions, &eval.num_conts);
  eval.num_methods = num_methods;
  eval.chosen = malloc_or_die(sizeof(int) * num_methods * eval.num_positions);
  eval.seconds =
      malloc_or_die(sizeof(double) * num_methods * eval.num_positions);
  printf("RE: %d positions, %d continuations each, %d threads\nRE base: %s\n",
         eval.num_positions, eval.num_conts, num_threads, base);
  for (int method = 0; method < num_methods; method++) {
    char *settings = get_formatted_string(
        "%s %s", base, string_splitter_get_item(methods, method));
    Config *config = rcr_config(lexicon, settings);
    free(settings);
    thread_control_set_status(config_get_thread_control(config),
                              THREAD_CONTROL_STATUS_STARTED);
    RcrShared shared;
    memset(&shared, 0, sizeof(shared));
    for (int slot = 0; slot < RCR_NUM_METHODS; slot++) {
      config_fill_sim_args(config, NULL, NULL, NULL, NULL,
                           &shared.base_args[slot]);
      shared.num_plays[slot] = shared.base_args[slot].num_plays;
    }
    RcrWorker *workers =
        rcr_workers_create(&shared, eval.positions[0].game, num_threads);
    EvalWorkerArgs *worker_args =
        malloc_or_die(sizeof(EvalWorkerArgs) * num_threads);
    cpthread_t *threads = malloc_or_die(sizeof(cpthread_t) * num_threads);
    eval.method = method;
    atomic_init(&eval.next_position, 0);
    rlamc_totals_reset();
    for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
      worker_args[worker_idx].worker = &workers[worker_idx];
      worker_args[worker_idx].eval = &eval;
      cpthread_create(&threads[worker_idx], eval_worker_run,
                      &worker_args[worker_idx]);
    }
    for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
      cpthread_join(threads[worker_idx]);
    }
    rcr_workers_destroy(workers, num_threads);
    free(worker_args);
    free(threads);
    config_destroy(config);

    // Regret against the table's best, and the difference from method 0 in
    // the positions both chose inside the table.
    double win_regret[2] = {0, 0};
    double spread_regret[2] = {0, 0};
    double diff[2] = {0, 0};
    double oracle_regret[2] = {0, 0};
    double spread_diff[2] = {0, 0};
    double group_regret[4] = {0, 0, 0, 0};
    int group_count[4] = {0, 0, 0, 0};
    double seconds = 0.0;
    int inside = 0;
    int differ = 0;
    for (int pos_idx = 0; pos_idx < eval.num_positions; pos_idx++) {
      const GtPosition *position = &eval.positions[pos_idx];
      seconds += eval.seconds[method * eval.num_positions + pos_idx];
      const int index = eval.chosen[method * eval.num_positions + pos_idx];
      const int base_index = eval.chosen[pos_idx];
      if (index < 0 || base_index < 0) {
        continue;
      }
      inside++;
      double best_win = -1e9;
      double best_spread = -1e9;
      for (int cand_idx = 0; cand_idx < position->num_cands; cand_idx++) {
        best_win =
            fmax(best_win, gt_mean(position, eval.num_conts, cand_idx, false));
        best_spread = fmax(best_spread,
                           gt_mean(position, eval.num_conts, cand_idx, true));
      }
      const double win_regret_one =
          best_win - gt_mean(position, eval.num_conts, index, false);
      const double spread_regret_one =
          best_spread - gt_mean(position, eval.num_conts, index, true);
      win_regret[0] += win_regret_one;
      win_regret[1] += win_regret_one * win_regret_one;
      spread_regret[0] += spread_regret_one;
      spread_regret[1] += spread_regret_one * spread_regret_one;
      const double oracle = gt_oracle_regret(position, eval.num_conts, index);
      oracle_regret[0] += oracle;
      oracle_regret[1] += oracle * oracle;
      int group = 3;
      if (position->bag <= 3) {
        group = 0;
      } else if (position->bag <= 7) {
        group = 1;
      } else if (position->bag <= 12) {
        group = 2;
      }
      group_regret[group] += oracle;
      group_count[group]++;
      const double win_delta =
          gt_mean(position, eval.num_conts, index, false) -
          gt_mean(position, eval.num_conts, base_index, false);
      diff[0] += win_delta;
      diff[1] += win_delta * win_delta;
      const double spread_delta =
          gt_mean(position, eval.num_conts, index, true) -
          gt_mean(position, eval.num_conts, base_index, true);
      spread_diff[0] += spread_delta;
      spread_diff[1] += spread_delta * spread_delta;
      if (getenv("RE_CHOICES")) {
        printf("RE choice %d %d %d %d\n", method, position->pos_id,
               position->bag, index);
      }
      differ += index != base_index ? 1 : 0;
    }
    const double num_inside = inside > 0 ? inside : 1;
    const double wr_mean = win_regret[0] / num_inside;
    const double sr_mean = spread_regret[0] / num_inside;
    const double d_mean = diff[0] / num_inside;
    const RlamcTotals totals = rlamc_get_totals();
    printf("RE method %d [%s]: regret win %.5f (SE %.5f) spread %.3f (SE "
           "%.3f); vs method 0 win %+.5f (SE %.5f), %d differ; %d of %d "
           "inside; %.3f s each; RLAMC switched %.1f%%\n",
           method, string_splitter_get_item(methods, method), wr_mean,
           sqrt(fmax(win_regret[1] / num_inside - wr_mean * wr_mean, 0) /
                num_inside),
           sr_mean,
           sqrt(fmax(spread_regret[1] / num_inside - sr_mean * sr_mean, 0) /
                num_inside),
           d_mean,
           sqrt(fmax(diff[1] / num_inside - d_mean * d_mean, 0) / num_inside),
           differ, inside, eval.num_positions, seconds / eval.num_positions,
           totals.searches
               ? 100.0 * (double)totals.switched / (double)totals.searches
               : 0.0);
    const double sd_mean = spread_diff[0] / num_inside;
    printf("RE method %d vs method 0 spread %+.3f (SE %.3f)\n", method, sd_mean,
           sqrt(fmax(spread_diff[1] / num_inside - sd_mean * sd_mean, 0) /
                num_inside));
    const double or_mean = oracle_regret[0] / num_inside;
    printf(
        "RE method %d oracle regret %.5f (SE %.5f); by bag 1-3 %.4f (%d), "
        "4-7 %.4f (%d), 8-12 %.4f (%d), 13+ %.4f (%d)\n",
        method, or_mean,
        sqrt(fmax(oracle_regret[1] / num_inside - or_mean * or_mean, 0) /
             num_inside),
        group_count[0] ? group_regret[0] / group_count[0] : 0.0, group_count[0],
        group_count[1] ? group_regret[1] / group_count[1] : 0.0, group_count[1],
        group_count[2] ? group_regret[2] / group_count[2] : 0.0, group_count[2],
        group_count[3] ? group_regret[3] / group_count[3] : 0.0,
        group_count[3]);
    (void)fflush(stdout);
  }
  string_splitter_destroy(methods);
  for (int pos_idx = 0; pos_idx < eval.num_positions; pos_idx++) {
    game_destroy(eval.positions[pos_idx].game);
    free(eval.positions[pos_idx].wins);
    free(eval.positions[pos_idx].spreads);
  }
  free(eval.positions);
  free(eval.chosen);
  free(eval.seconds);
  config_destroy(loader);
}

// On demand (rlamcvar): rollout data for studying what explains a
// rollout's outcome. For each position of the table RGT_FILE and each of its
// plays, RV_SEEDS rollouts on the seeds every play shares, each written as a
// line: the position, the play, the seed's index, the rollout's utility, the
// opponent's rack the seed drew, and the mover's rack after the play's draw.
// Sim settings come from RCR_BASE; the output goes to RV_FILE.

typedef struct VarShared {
  GtPosition *positions;
  int num_positions;
  int num_seeds;
  SimArgs base_args;
  FILE *out;
  cpthread_mutex_t out_mutex;
  atomic_int next_position;
} VarShared;

typedef struct VarWorkerArgs {
  VarShared *var;
  int worker_idx;
} VarWorkerArgs;

static void var_add_rack(StringBuilder *sb, const Game *game,
                         const int player_index) {
  const Rack *rack = player_get_rack(game_get_player(game, player_index));
  if (rack_is_empty(rack)) {
    string_builder_add_string(sb, "-");
  } else {
    string_builder_add_rack(sb, rack, game_get_ld(game), false);
  }
}

static void *var_worker_run(void *data) {
  const VarWorkerArgs *args = (const VarWorkerArgs *)data;
  VarShared *var = args->var;
  SimResults *sim_results = sim_results_create(0.0);
  RandomVariables *rvs = NULL;
  while (true) {
    const int pos_idx = atomic_fetch_add(&var->next_position, 1);
    if (pos_idx >= var->num_positions) {
      break;
    }
    const GtPosition *position = &var->positions[pos_idx];
    MoveList *move_list = move_list_create(position->num_cands);
    const MoveGenArgs gen_args = {
        .game = position->game,
        .move_list = move_list,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_EQUITY,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&gen_args);
    move_list_sort_moves(move_list);
    SimArgs sim_args = var->base_args;
    sim_args.game = position->game;
    sim_args.move_list = move_list;
    sim_args.num_plays = move_list_get_count(move_list);
    sim_args.num_threads = 1;
    sim_args.bai_options.num_threads = 1;
    sim_args.bai_options.parent_worker_thread_index = args->worker_idx;
    sim_args.seed = rcr_mix(0x13198A2EULL + (uint64_t)position->pos_id);
    const RandomVariablesArgs rvs_args = {
        .type = RANDOM_VARIABLES_SIMMED_PLAYS,
        .sim_args = &sim_args,
        .sim_results = sim_results,
    };
    if (rvs) {
      rvs_reset(rvs, &rvs_args);
    } else {
      rvs = rvs_create(&rvs_args);
    }
    const int mover = game_get_player_on_turn_index(position->game);
    Game *copy = game_duplicate(position->game);
    StringBuilder *sb = string_builder_create();
    for (int seed_idx = 0; seed_idx < var->num_seeds; seed_idx++) {
      const uint64_t seed =
          rcr_mix(rcr_mix((uint64_t)position->pos_id) + (uint64_t)seed_idx);
      for (int cand_idx = 0; cand_idx < move_list_get_count(move_list);
           cand_idx++) {
        const double utility = rvs_sample_with_seed(
            rvs, (uint64_t)cand_idx, seed, args->worker_idx, NULL, NULL);
        // The racks the rollout drew, drawn again the same way.
        game_copy(copy, position->game);
        return_rack_to_bag(copy, 1 - mover);
        game_seed(copy, seed);
        draw_to_full_rack(copy, 1 - mover);
        string_builder_add_formatted_string(sb, "RV %d %d %d %.6f ",
                                            position->pos_id, cand_idx,
                                            seed_idx, utility);
        var_add_rack(sb, copy, 1 - mover);
        string_builder_add_string(sb, " ");
        play_move(move_list_get_move(move_list, cand_idx), copy, NULL);
        var_add_rack(sb, copy, mover);
        string_builder_add_string(sb, "\n");
      }
    }
    cpthread_mutex_lock(&var->out_mutex);
    (void)fputs(string_builder_peek(sb), var->out);
    (void)fflush(var->out);
    cpthread_mutex_unlock(&var->out_mutex);
    string_builder_destroy(sb);
    game_destroy(copy);
    move_list_destroy(move_list);
  }
  rvs_destroy(rvs);
  sim_results_destroy(sim_results);
  return NULL;
}

void test_rlamc_var(void) {
  log_set_level(LOG_FATAL);
  int num_threads = rcr_env_int("RCR_THREADS", 10);
  if (num_threads > RCR_MAX_THREADS) {
    num_threads = RCR_MAX_THREADS;
  }
  const char *lexicon = rcr_env_string("RCR_LEX", "CSW21");
  const char *base =
      rcr_env_string("RCR_BASE", "-plies 2 -numplays 10 -scond none -tlim 0 "
                                 "-minplayiterations 10 -sbagcycle false");
  Config *config = rcr_config(lexicon, base);
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_STARTED);
  VarShared var;
  memset(&var, 0, sizeof(var));
  int num_conts = 0;
  var.num_positions = gt_load(rcr_env_string("RGT_FILE", "rlamc_gt.txt"),
                              config, &var.positions, &num_conts);
  const int num_loaded = var.num_positions;
  const int limit = rcr_env_int("RV_POSITIONS", var.num_positions);
  if (limit < var.num_positions) {
    var.num_positions = limit;
  }
  var.num_seeds = rcr_env_int("RV_SEEDS", 200);
  config_fill_sim_args(config, NULL, NULL, NULL, NULL, &var.base_args);
  var.out = fopen_or_die(rcr_env_string("RV_FILE", "rlamc_var.txt"), "w");
  cpthread_mutex_init(&var.out_mutex);
  atomic_init(&var.next_position, 0);
  VarWorkerArgs *worker_args =
      malloc_or_die(sizeof(VarWorkerArgs) * num_threads);
  cpthread_t *threads = malloc_or_die(sizeof(cpthread_t) * num_threads);
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    worker_args[worker_idx].var = &var;
    worker_args[worker_idx].worker_idx = worker_idx;
    cpthread_create(&threads[worker_idx], var_worker_run,
                    &worker_args[worker_idx]);
  }
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    cpthread_join(threads[worker_idx]);
  }
  (void)fclose(var.out);
  free(worker_args);
  free(threads);
  for (int pos_idx = 0; pos_idx < num_loaded; pos_idx++) {
    game_destroy(var.positions[pos_idx].game);
    free(var.positions[pos_idx].wins);
    free(var.positions[pos_idx].spreads);
  }
  free(var.positions);
  config_destroy(config);
}

typedef struct RlamcPegChoiceArgs {
  RcrWorker *worker;
} RlamcPegChoiceArgs;

// Each worker: the plays A and B choose in the positions it takes.
static void *rpeg_choose_run(void *data) {
  RcrWorker *worker = ((RlamcPegChoiceArgs *)data)->worker;
  RcrShared *shared = worker->shared;
  while (true) {
    const int pos_idx = atomic_fetch_add(&shared->next_position, 1);
    if (pos_idx >= shared->num_positions) {
      break;
    }
    RcrPosition *position = &shared->positions[pos_idx];
    const uint64_t pos_seed = rcr_mix(1000003ULL * (uint64_t)(pos_idx + 1));
    for (int method = 0; method < 2; method++) {
      game_copy(worker->game, position->game);
      const double start = (double)ctimer_monotonic_ns() / 1e9;
      rcr_choose(worker, method, pos_seed, &position->chosen[method]);
      position->seconds[method] = (double)ctimer_monotonic_ns() / 1e9 - start;
      StringBuilder *sb = string_builder_create();
      string_builder_add_move(sb, game_get_board(position->game),
                              &position->chosen[method],
                              game_get_ld(position->game), false);
      (void)snprintf(position->chosen_string[method], RCR_MOVE_STRING_SIZE,
                     "%s", string_builder_peek(sb));
      string_builder_destroy(sb);
    }
  }
  return NULL;
}

// On demand (rlamcpeg): sim settings A and B against the pre-endgame solver.
// Positions with RCR_MIN_BAG to RCR_MAX_BAG tiles in the bag (default 2) from
// games of static plays; A and B choose plays as in rlamccr, on one thread
// each. Where they differ, PEG solves just the two plays (peg only), from the
// mover's view of the unseen tiles, on RCR_THREADS threads, with
// RPEG_SETTINGS (for example -pegpess false for the rational opponent), and
// the difference of their exact win percentages is B's gain over A.
void test_rlamc_peg(void) {
  log_set_level(LOG_FATAL);
  const int num_positions = rcr_env_int("RCR_POSITIONS", 100);
  const int min_bag = rcr_env_int("RCR_MIN_BAG", 2);
  const int max_bag = rcr_env_int("RCR_MAX_BAG", 2);
  int num_threads = rcr_env_int("RCR_THREADS", 10);
  if (num_threads > RCR_MAX_THREADS) {
    num_threads = RCR_MAX_THREADS;
  }
  const char *lexicon = rcr_env_string("RCR_LEX", "CSW24");
  const char *base =
      rcr_env_string("RCR_BASE", "-plies 2 -numplays 10 -scond none -tlim 0 "
                                 "-minplayiterations 10");
  const char *method_settings[2] = {
      rcr_env_string("RCR_A", "-it 1000"),
      rcr_env_string("RCR_B", "-it 1000 -sfinish true"),
  };
  RcrShared shared;
  memset(&shared, 0, sizeof(shared));
  shared.num_threads = num_threads;
  Config *configs[2];
  for (int method = 0; method < 2; method++) {
    char *settings =
        get_formatted_string("%s %s", base, method_settings[method]);
    configs[method] = rcr_config(lexicon, settings);
    free(settings);
    thread_control_set_status(config_get_thread_control(configs[method]),
                              THREAD_CONTROL_STATUS_STARTED);
    config_fill_sim_args(configs[method], NULL, NULL, NULL, NULL,
                         &shared.base_args[method]);
    shared.num_plays[method] = shared.base_args[method].num_plays;
  }
  shared.base_args[RCR_METHOD_CONT] = shared.base_args[RCR_METHOD_A];
  shared.num_plays[RCR_METHOD_CONT] = shared.num_plays[RCR_METHOD_A];
  shared.positions = calloc_or_die(num_positions, sizeof(RcrPosition));
  shared.num_positions = rcr_make_positions(
      config_get_game(configs[0]), shared.positions, num_positions, min_bag,
      max_bag, (uint64_t)rcr_env_int("RCR_FIRST_GAME", 0));
  printf("RPEG: %d positions, bag %d to %d\nRPEG base: %s\nRPEG A: %s\nRPEG "
         "B: %s\n",
         shared.num_positions, min_bag, max_bag, base, method_settings[0],
         method_settings[1]);
  (void)fflush(stdout);

  // The choices, on one thread each.
  RcrWorker *workers =
      rcr_workers_create(&shared, shared.positions[0].game, num_threads);
  atomic_init(&shared.next_position, 0);
  RlamcPegChoiceArgs *choice_args =
      malloc_or_die(sizeof(RlamcPegChoiceArgs) * num_threads);
  cpthread_t *threads = malloc_or_die(sizeof(cpthread_t) * num_threads);
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    choice_args[worker_idx].worker = &workers[worker_idx];
    cpthread_create(&threads[worker_idx], rpeg_choose_run,
                    &choice_args[worker_idx]);
  }
  for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
    cpthread_join(threads[worker_idx]);
  }
  rcr_workers_destroy(workers, num_threads);
  free(choice_args);
  free(threads);

  // PEG on the positions where they differ.
  char *peg_settings = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all -threads "
      "%d -savesettings false -hr false %s %s",
      lexicon, num_threads, rcr_tables(), rcr_env_string("RPEG_SETTINGS", ""));
  Config *peg_config = config_create_or_die(peg_settings);
  free(peg_settings);
  load_and_exec_config_or_die(peg_config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  double sum = 0.0;
  double sum_sq = 0.0;
  int differ = 0;
  for (int pos_idx = 0; pos_idx < shared.num_positions; pos_idx++) {
    RcrPosition *position = &shared.positions[pos_idx];
    position->differ =
        compare_moves_without_equity(&position->chosen[0], &position->chosen[1],
                                     true) != -1;
    if (!position->differ) {
      continue;
    }
    differ++;
    Game *copy = game_duplicate(position->game);
    return_rack_to_bag(copy, 1 - game_get_player_on_turn_index(copy));
    char *cgp = game_get_cgp(copy, true);
    game_destroy(copy);
    char *load = get_formatted_string("cgp %s", cgp);
    free(cgp);
    load_and_exec_config_or_die(peg_config, load);
    free(load);
    StringBuilder *sb = string_builder_create();
    string_builder_add_string(sb, "peg only ");
    for (int method = 0; method < 2; method++) {
      if (method > 0) {
        string_builder_add_string(sb, ",");
      }
      // peg only takes plays as position.word.
      StringBuilder *move_sb = string_builder_create();
      string_builder_add_ucgi_move(move_sb, &position->chosen[method],
                                   game_get_board(position->game),
                                   game_get_ld(position->game));
      char *move = string_builder_dump_and_destroy(move_sb, NULL);
      for (char *cursor = move; *cursor != '\0'; cursor++) {
        if (*cursor == ' ') {
          *cursor = '.';
        }
      }
      string_builder_add_string(sb, move);
      free(move);
    }
    const double start = (double)ctimer_monotonic_ns() / 1e9;
    load_and_exec_config_or_die(peg_config, string_builder_peek(sb));
    const double seconds = (double)ctimer_monotonic_ns() / 1e9 - start;
    const PegResult *result = config_get_peg_result(peg_config);
    double wins[2] = {-1.0, -1.0};
    for (int cand_idx = 0; cand_idx < result->n_top_cands; cand_idx++) {
      for (int method = 0; method < 2; method++) {
        if (compare_moves_without_equity(&result->top_cands[cand_idx].move,
                                         &position->chosen[method],
                                         true) == -1) {
          wins[method] = result->top_cands[cand_idx].win_pct;
        }
      }
    }
    if (wins[0] < 0 || wins[1] < 0) {
      log_fatal("peg did not solve both plays: %s", string_builder_peek(sb));
    }
    position->win_diff = wins[1] - wins[0];
    sum += position->win_diff;
    sum_sq += position->win_diff * position->win_diff;
    printf("RPEG pos %d bag %d A %s %.4f B %s %.4f diff %+.4f (%.1fs; %s)\n",
           pos_idx, position->bag, position->chosen_string[0], wins[0],
           position->chosen_string[1], wins[1], position->win_diff, seconds,
           string_builder_peek(sb));
    (void)fflush(stdout);
    string_builder_destroy(sb);
  }
  const double position_count = shared.num_positions;
  const double mean = sum / position_count;
  double seconds[2] = {0.0, 0.0};
  for (int pos_idx = 0; pos_idx < shared.num_positions; pos_idx++) {
    seconds[0] += shared.positions[pos_idx].seconds[0];
    seconds[1] += shared.positions[pos_idx].seconds[1];
  }
  printf(
      "RPEG summary: %d positions, %d differ; B - A win per position "
      "%+.5f (SE %.5f); sim seconds per position A %.3f, B %.3f\n",
      shared.num_positions, differ, mean,
      sqrt(fmax(sum_sq / position_count - mean * mean, 0.0) / position_count),
      seconds[0] / position_count, seconds[1] / position_count);
  for (int pos_idx = 0; pos_idx < shared.num_positions; pos_idx++) {
    game_destroy(shared.positions[pos_idx].game);
  }
  free(shared.positions);
  config_destroy(peg_config);
  for (int method = 0; method < 2; method++) {
    config_destroy(configs[method]);
  }
}

// On demand (rlamcpegm): several sim settings against the pre-endgame
// solver at once, with a cache of its verdicts. RPEG_METHODS holds the
// settings, |-separated, each after RCR_BASE; each is compared with the
// first. In each position, PEG solves together every play some setting chose
// that the cache (RPEG_CACHE, a file it reads and appends to) lacks. A
// verdict is cached by the position, the play and RPEG_SETTINGS.

typedef struct PegmShared {
  RcrPosition *positions;
  int num_positions;
  // RPEGM_FROM: positions before it are neither chosen nor solved.
  int first_position;
  int method;
  // methods x positions.
  Move *chosen;
  double *seconds;
  atomic_int next_position;
} PegmShared;

typedef struct PegmWorkerArgs {
  RcrWorker *worker;
  PegmShared *pegm;
} PegmWorkerArgs;

static void *pegm_choose_run(void *data) {
  const PegmWorkerArgs *args = (const PegmWorkerArgs *)data;
  PegmShared *pegm = args->pegm;
  RcrWorker *worker = args->worker;
  while (true) {
    const int pos_idx = atomic_fetch_add(&pegm->next_position, 1);
    if (pos_idx >= pegm->num_positions) {
      break;
    }
    const RcrPosition *position = &pegm->positions[pos_idx];
    game_copy(worker->game, position->game);
    const double start = (double)ctimer_monotonic_ns() / 1e9;
    rcr_choose(worker, RCR_METHOD_A,
               rcr_mix(1000003ULL * (uint64_t)(pos_idx + 1)),
               &pegm->chosen[pegm->method * pegm->num_positions + pos_idx]);
    pegm->seconds[pegm->method * pegm->num_positions + pos_idx] =
        (double)ctimer_monotonic_ns() / 1e9 - start;
  }
  return NULL;
}

// A play as peg only takes it: position.word.
static char *pegm_move_string(const Game *game, const Move *move) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_ucgi_move(sb, move, game_get_board(game),
                               game_get_ld(game));
  char *string = string_builder_dump_and_destroy(sb, NULL);
  for (char *cursor = string; *cursor != '\0'; cursor++) {
    if (*cursor == ' ') {
      *cursor = '.';
    }
  }
  return string;
}

typedef struct PegmCache {
  uint64_t *keys;
  double *wins;
  int count;
  int capacity;
} PegmCache;

static uint64_t pegm_key(const char *cgp, const char *move,
                         const char *settings) {
  uint64_t hash = FNV_64_OFFSET_BASIS;
  for (const char *parts[3] = {cgp, move, settings}, **part = parts;
       part < parts + 3; part++) {
    for (const char *cursor = *part; *cursor != '\0'; cursor++) {
      hash = fnv64a_step(hash, (uint64_t)(unsigned char)*cursor);
    }
    hash = fnv64a_step(hash, (uint64_t)'|');
  }
  return hash;
}

static bool pegm_cache_find(const PegmCache *cache, const uint64_t key,
                            double *win) {
  for (int entry_idx = 0; entry_idx < cache->count; entry_idx++) {
    if (cache->keys[entry_idx] == key) {
      *win = cache->wins[entry_idx];
      return true;
    }
  }
  return false;
}

static void pegm_cache_add(PegmCache *cache, const uint64_t key,
                           const double win) {
  if (cache->count == cache->capacity) {
    cache->capacity = cache->capacity > 0 ? cache->capacity * 2 : 256;
    cache->keys =
        realloc_or_die(cache->keys, sizeof(uint64_t) * cache->capacity);
    cache->wins = realloc_or_die(cache->wins, sizeof(double) * cache->capacity);
  }
  cache->keys[cache->count] = key;
  cache->wins[cache->count] = win;
  cache->count++;
}

void test_rlamc_pegm(void) {
  log_set_level(LOG_FATAL);
  const int num_positions = rcr_env_int("RCR_POSITIONS", 100);
  const int min_bag = rcr_env_int("RCR_MIN_BAG", 2);
  const int max_bag = rcr_env_int("RCR_MAX_BAG", 2);
  int num_threads = rcr_env_int("RCR_THREADS", 10);
  if (num_threads > RCR_MAX_THREADS) {
    num_threads = RCR_MAX_THREADS;
  }
  const char *lexicon = rcr_env_string("RCR_LEX", "CSW24");
  const char *base =
      rcr_env_string("RCR_BASE", "-plies 5 -numplays 30 -scond none -tlim 0 "
                                 "-minplayiterations 10 -it 3000");
  const char *peg_extra = rcr_env_string("RPEG_SETTINGS", "");
  StringSplitter *methods = split_string(
      rcr_env_string("RPEG_METHODS", "-sfinish true|-sfinish true -rlamc "
                                     "plies=0+1,lamc=0,k=6,m=8,dcache=1"),
      '|', false);
  const int num_methods = string_splitter_get_number_of_items(methods);

  Config *base_config = rcr_config(lexicon, base);
  PegmShared pegm;
  memset(&pegm, 0, sizeof(pegm));
  pegm.positions = calloc_or_die(num_positions, sizeof(RcrPosition));
  pegm.num_positions = rcr_make_positions(
      config_get_game(base_config), pegm.positions, num_positions, min_bag,
      max_bag, (uint64_t)rcr_env_int("RCR_FIRST_GAME", 0));
  pegm.first_position = rcr_env_int("RPEGM_FROM", 0);
  if (pegm.first_position < 0 || pegm.first_position >= pegm.num_positions) {
    log_fatal("RPEGM_FROM %d is not a position index below %d",
              pegm.first_position, pegm.num_positions);
  }
  pegm.chosen = malloc_or_die(sizeof(Move) * num_methods * pegm.num_positions);
  pegm.seconds =
      malloc_or_die(sizeof(double) * num_methods * pegm.num_positions);
  printf("RPEGM: %d positions, bag %d to %d, %d settings, PEG settings '%s'\n"
         "RPEGM base: %s\n",
         pegm.num_positions, min_bag, max_bag, num_methods, peg_extra, base);
  for (int method = 0; method < num_methods; method++) {
    char *settings = get_formatted_string(
        "%s %s", base, string_splitter_get_item(methods, method));
    Config *config = rcr_config(lexicon, settings);
    free(settings);
    thread_control_set_status(config_get_thread_control(config),
                              THREAD_CONTROL_STATUS_STARTED);
    RcrShared shared;
    memset(&shared, 0, sizeof(shared));
    for (int slot = 0; slot < RCR_NUM_METHODS; slot++) {
      config_fill_sim_args(config, NULL, NULL, NULL, NULL,
                           &shared.base_args[slot]);
      shared.num_plays[slot] = shared.base_args[slot].num_plays;
    }
    RcrWorker *workers =
        rcr_workers_create(&shared, pegm.positions[0].game, num_threads);
    PegmWorkerArgs *worker_args =
        malloc_or_die(sizeof(PegmWorkerArgs) * num_threads);
    cpthread_t *threads = malloc_or_die(sizeof(cpthread_t) * num_threads);
    pegm.method = method;
    atomic_init(&pegm.next_position, pegm.first_position);
    for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
      worker_args[worker_idx].worker = &workers[worker_idx];
      worker_args[worker_idx].pegm = &pegm;
      cpthread_create(&threads[worker_idx], pegm_choose_run,
                      &worker_args[worker_idx]);
    }
    for (int worker_idx = 0; worker_idx < num_threads; worker_idx++) {
      cpthread_join(threads[worker_idx]);
    }
    rcr_workers_destroy(workers, num_threads);
    free(worker_args);
    free(threads);
    config_destroy(config);
    printf("RPEGM chose with setting %d\n", method);
    (void)fflush(stdout);
  }

  // The cache.
  PegmCache cache;
  memset(&cache, 0, sizeof(cache));
  const char *cache_file = rcr_env_string("RPEG_CACHE", "rlamc_peg_cache.txt");
  // The cache may not exist yet.
  // NOLINTNEXTLINE(android-cloexec-fopen)
  FILE *cache_in = fopen(cache_file, "r");
  if (cache_in != NULL) {
    unsigned long long key = 0;
    double win = 0;
    // NOLINTNEXTLINE(cert-err34-c)
    while (fscanf(cache_in, "PEGC %llx %lf\n", &key, &win) == 2) {
      pegm_cache_add(&cache, (uint64_t)key, win);
    }
    (void)fclose(cache_in);
  }
  FILE *cache_out = fopen_or_die(cache_file, "a");

  char *peg_settings = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all -threads "
      "%d -savesettings false -hr false %s %s",
      lexicon, num_threads, rcr_tables(), peg_extra);
  Config *peg_config = config_create_or_die(peg_settings);
  free(peg_settings);
  load_and_exec_config_or_die(peg_config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  double *wins = malloc_or_die(sizeof(double) * num_methods);
  double *diff_sum = calloc_or_die(num_methods, sizeof(double));
  double *diff_sum_sq = calloc_or_die(num_methods, sizeof(double));
  int *differ = calloc_or_die(num_methods, sizeof(int));
  int solved = 0;
  for (int pos_idx = pegm.first_position; pos_idx < pegm.num_positions;
       pos_idx++) {
    const RcrPosition *position = &pegm.positions[pos_idx];
    const Move *base_move = &pegm.chosen[pos_idx];
    bool any_differ = false;
    for (int method = 1; method < num_methods; method++) {
      if (compare_moves_without_equity(
              &pegm.chosen[method * pegm.num_positions + pos_idx], base_move,
              true) != -1) {
        any_differ = true;
      }
    }
    if (!any_differ) {
      continue;
    }
    Game *copy = game_duplicate(position->game);
    return_rack_to_bag(copy, 1 - game_get_player_on_turn_index(copy));
    char *cgp = game_get_cgp(copy, true);
    game_destroy(copy);
    // The plays to solve: those not cached.
    StringBuilder *only = string_builder_create();
    // The plays listed so far, each between commas, so that a play is
    // matched whole: 14f.QiN is not 14f.QiNS.
    StringBuilder *listed = string_builder_create();
    string_builder_add_string(listed, ",");
    int num_to_solve = 0;
    for (int method = 0; method < num_methods; method++) {
      char *move = pegm_move_string(
          position->game, &pegm.chosen[method * pegm.num_positions + pos_idx]);
      char *delimited = get_formatted_string(",%s,", move);
      double win = 0;
      if (!pegm_cache_find(&cache, pegm_key(cgp, move, peg_extra), &win) &&
          !has_substring(string_builder_peek(listed), delimited)) {
        string_builder_add_formatted_string(only, "%s%s",
                                            num_to_solve > 0 ? "," : "", move);
        string_builder_add_formatted_string(listed, "%s,", move);
        num_to_solve++;
      }
      free(delimited);
      free(move);
    }
    string_builder_destroy(listed);
    if (num_to_solve > 0) {
      char *load = get_formatted_string("cgp %s", cgp);
      load_and_exec_config_or_die(peg_config, load);
      free(load);
      char *command =
          get_formatted_string("peg only %s", string_builder_peek(only));
      load_and_exec_config_or_die(peg_config, command);
      free(command);
      solved++;
      const PegResult *result = config_get_peg_result(peg_config);
      // Each solved play is cached under the string of the chosen play it
      // is, matched by the move itself: PEG may write a play otherwise.
      for (int cand_idx = 0; cand_idx < result->n_top_cands; cand_idx++) {
        for (int method = 0; method < num_methods; method++) {
          const Move *chosen =
              &pegm.chosen[method * pegm.num_positions + pos_idx];
          if (compare_moves_without_equity(&result->top_cands[cand_idx].move,
                                           chosen, true) != -1) {
            continue;
          }
          char *move = pegm_move_string(position->game, chosen);
          const uint64_t key = pegm_key(cgp, move, peg_extra);
          double cached = 0;
          if (!pegm_cache_find(&cache, key, &cached)) {
            pegm_cache_add(&cache, key, result->top_cands[cand_idx].win_pct);
            (void)fprintf(cache_out, "PEGC %llx %.6f\n",
                          (unsigned long long)key,
                          result->top_cands[cand_idx].win_pct);
          }
          free(move);
        }
      }
      (void)fflush(cache_out);
    }
    string_builder_destroy(only);
    for (int method = 0; method < num_methods; method++) {
      char *move = pegm_move_string(
          position->game, &pegm.chosen[method * pegm.num_positions + pos_idx]);
      if (!pegm_cache_find(&cache, pegm_key(cgp, move, peg_extra),
                           &wins[method])) {
        log_fatal("peg did not solve %s", move);
      }
      free(move);
    }
    for (int method = 1; method < num_methods; method++) {
      const double diff = wins[method] - wins[0];
      diff_sum[method] += diff;
      diff_sum_sq[method] += diff * diff;
      differ[method] += compare_moves_without_equity(
                            &pegm.chosen[method * pegm.num_positions + pos_idx],
                            base_move, true) != -1
                            ? 1
                            : 0;
      if (diff != 0.0) {
        char *base_string = pegm_move_string(position->game, base_move);
        char *move_string = pegm_move_string(
            position->game,
            &pegm.chosen[method * pegm.num_positions + pos_idx]);
        printf("RPEGM pos %d bag %d setting %d diff %+.4f: %s %.4f -> %s "
               "%.4f | %s\n",
               pos_idx, position->bag, method, diff, base_string, wins[0],
               move_string, wins[method], cgp);
        free(base_string);
        free(move_string);
      }
    }
    free(cgp);
  }
  (void)fclose(cache_out);
  const double position_count = pegm.num_positions - pegm.first_position;
  for (int method = 0; method < num_methods; method++) {
    double seconds = 0.0;
    for (int pos_idx = pegm.first_position; pos_idx < pegm.num_positions;
         pos_idx++) {
      seconds += pegm.seconds[method * pegm.num_positions + pos_idx];
    }
    const double mean = diff_sum[method] / position_count;
    printf("RPEGM setting %d [%s]: vs setting 0 win %+.5f (SE %.5f) per "
           "position, %d differ; sim %.3f s per position\n",
           method, string_splitter_get_item(methods, method), mean,
           sqrt(fmax(diff_sum_sq[method] / position_count - mean * mean, 0.0) /
                position_count),
           differ[method], seconds / position_count);
  }
  printf("RPEGM: %d positions solved, cache %d entries\n", solved, cache.count);
  free(wins);
  free(diff_sum);
  free(diff_sum_sq);
  free(differ);
  free(cache.keys);
  free(cache.wins);
  free(pegm.chosen);
  free(pegm.seconds);
  for (int pos_idx = 0; pos_idx < pegm.num_positions; pos_idx++) {
    game_destroy(pegm.positions[pos_idx].game);
  }
  free(pegm.positions);
  string_splitter_destroy(methods);
  config_destroy(peg_config);
  config_destroy(base_config);
}

// On demand (rlamctrace): what a recursive search chooses. In the position
// RT_CGP (its player on turn's rack is drawn), RT_SAMPLES racks are drawn
// for the player on turn from the unseen tiles, and the recursive search of
// RT_SPEC (with RT_SETTINGS for the sim's scoring) chooses a play for each.
// Prints each distinct play chosen, how often, and its rank among the
// player's plays by static equity for the racks it was chosen with.
void test_rlamc_trace(void) {
  log_set_level(LOG_FATAL);
  const char *cgp = getenv("RT_CGP");
  if (cgp == NULL) {
    log_fatal("RT_CGP is required");
  }
  char *settings = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -savesettings false -hr false %s %s",
      rcr_env_string("RCR_LEX", "CSW24"), rcr_tables(),
      rcr_env_string("RT_SETTINGS", ""));
  Config *config = config_create_or_die(settings);
  free(settings);
  char *load = get_formatted_string("cgp %s", cgp);
  load_and_exec_config_or_die(config, load);
  free(load);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  RlamcArgs args;
  rlamc_args_parse(rcr_env_string("RT_SPEC", "plies=0,lamc=1"), &args,
                   error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  const RlamcEval eval = {
      .win_pcts = config_get_win_pcts(config),
      .utility_w_winpct = 1.0,
      .utility_w_spread = 0.5,
      .utility_spread_scale = 100.0,
      .finish_endgame = rcr_env_int("RT_FINISH", 1) != 0,
      .finish_max_bag = 0,
  };
  const Game *base = config_get_game(config);
  Game *game = game_duplicate(base);
  CrossSetCache *cross_set_cache = cross_set_cache_create(16);
  RlamcWorker *worker = rlamc_worker_create(game, cross_set_cache);
  rlamc_worker_reset(worker, 12345);
  MoveList *all = move_list_create(5000);
  const int num_samples = rcr_env_int("RT_SAMPLES", 200);
  char *names[RT_MAX_DISTINCT];
  int counts[RT_MAX_DISTINCT];
  int rank_sums[RT_MAX_DISTINCT];
  int num_distinct = 0;
  int top_static = 0;
  const int mover = game_get_player_on_turn_index(base);
  rlamc_totals_reset();
  const int64_t start_ns = ctimer_monotonic_ns();
  for (int sample = 0; sample < num_samples; sample++) {
    game_copy(game, base);
    return_rack_to_bag(game, mover);
    game_seed(game, rcr_mix(777 + (uint64_t)sample));
    draw_to_full_rack(game, mover);
    Move chosen;
    move_copy(&chosen, rlamc_choose_move(worker, &args, &eval, game,
                                         rcr_mix(31 + (uint64_t)sample), NULL));
    // Its rank by static equity.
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
    int rank = -1;
    for (int move_idx = 0; move_idx < move_list_get_count(all); move_idx++) {
      if (compare_moves_without_equity(move_list_get_move(all, move_idx),
                                       &chosen, true) == -1) {
        rank = move_idx;
        break;
      }
    }
    top_static += rank == 0 ? 1 : 0;
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(game), &chosen,
                            game_get_ld(game), false);
    const char *name = string_builder_peek(sb);
    int found = -1;
    for (int distinct_idx = 0; distinct_idx < num_distinct; distinct_idx++) {
      if (strings_equal(names[distinct_idx], name)) {
        found = distinct_idx;
        break;
      }
    }
    if (found < 0 && num_distinct < RT_MAX_DISTINCT) {
      found = num_distinct++;
      names[found] = string_duplicate(name);
      counts[found] = 0;
      rank_sums[found] = 0;
    }
    if (found >= 0) {
      counts[found]++;
      rank_sums[found] += rank;
    }
    string_builder_destroy(sb);
  }
  const double seconds = (double)(ctimer_monotonic_ns() - start_ns) / 1e9;
  const RlamcTotals totals = rlamc_get_totals();
  printf("RT %d racks, %d distinct plays, top static play chosen %d times\n",
         num_samples, num_distinct, top_static);
  printf("RT %.3f s, searches %llu (inner %llu), rollouts %llu, stopped "
         "%llu, decision hits %llu\n",
         seconds, (unsigned long long)totals.searches,
         (unsigned long long)totals.inner_searches,
         (unsigned long long)totals.samples, (unsigned long long)totals.stopped,
         (unsigned long long)totals.decision_hits);
  for (int distinct_idx = 0; distinct_idx < num_distinct; distinct_idx++) {
    printf("RT play %-20s chosen %4d mean static rank %.1f\n",
           names[distinct_idx], counts[distinct_idx],
           (double)rank_sums[distinct_idx] / counts[distinct_idx]);
    free(names[distinct_idx]);
  }
  move_list_destroy(all);
  rlamc_worker_destroy(worker);
  cross_set_cache_destroy(cross_set_cache);
  game_destroy(game);
  config_destroy(config);
}
