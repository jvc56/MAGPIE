#include "endgame_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/def/config_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/transposition_table.h"
#include "../src/ent/xoshiro.h"
#include "../src/ent/zobrist.h"
#include "../src/impl/config.h"
#include "../src/impl/endgame.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/move_gen_base.h"
#include "../src/str/endgame_string.h"
#include "../src/str/game_string.h"
#include "../src/str/move_string.h"
#include "../src/str/rack_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "path_move_lists_test.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum {
  // How long the lent-helper test waits for the helper to mark a node busy.
  // The helper marks its root as soon as it reaches depth 4, a few
  // milliseconds in; the generous cap only bounds a failing run.
  LENT_HELPER_WATCH_SECONDS = 10,
  // test_fixed_depth_stepping: four and five plies cover both parities.
  FIXED_DEPTH_MIN_PLIES = 4,
  FIXED_DEPTH_MAX_PLIES = 5,
  FIXED_DEPTH_THREADS = 4,
  // The ranked moves test_fixed_depth_stepping asks a multi-PV solve for.
  FIXED_DEPTH_TOP_K = 3,
  // test_threaded_root_values: one solve on one thread, the rest on four.
  THREADED_ROOT_VALUE_SOLVES = 11,
  // Far longer than the solve of test_timed_solve_depths takes.
  TIMED_DEPTHS_SECONDS = 3600,
  // test_keep_one_tile_bound: deep enough to solve both positions to the end
  // of the game.
  KEEP_ONE_TILE_PLIES = 14,
};

// Plenty for the small solves of the fixed-depth tests, and far cheaper to
// allocate per solve than the default share of memory.
#define FIXED_DEPTH_TT_FRACTION_OF_MEM 0.002

// The fixed-depth tests' position: cheap enough at four and five plies to
// solve several times under the sanitizers.
static const char *const FIXED_DEPTH_CGP =
    "cgp "
    "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
    "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
    "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20";
// The same for a position whose opponent is stuck with the Q and the W.
static const char *const FIXED_DEPTH_OPP_STUCK_CGP =
    "cgp OUTREmER4DZO/EPEE3E1MOVIE1/2MAInSTAY2VAN/HEEL3R2FUEL1/7A7/"
    "5CRINGINGS1/4L2N5A1/2AXOIDS3WINY/2BUB8T1/4UH7E1/4LI7R1/3DEN7OK/"
    "2JO1D8A/2OI10F/COTTA9S AIRT/GPQW 469/454 0 -lex CSW21";
// And for one whose player on turn is stuck with the Q.
static const char *const FIXED_DEPTH_MOVER_STUCK_CGP =
    "cgp 7P7/5F1I7/4YU1N7/3GUNKY7/4G5C4/3ZA5L4/3A1TIPULAS3/3BLINI2VOTED/"
    "3A1EF1A1I4/3I1DOWNIEST2/2JOL2HO1ROE1A/2ENe2ID2BRIG/2HEW2REE2M1A/"
    "2U4R1X4V/RESCAlES1O4E ADOQRTT/EMNOT 425/429 0 -lex CSW21";

// Helper: append [Px wins by Y] / [Tie] based on spread delta
static void append_outcome(StringBuilder *sb, const Game *game,
                           int32_t spread_delta) {
  int on_turn = game_get_player_on_turn_index(game);
  int p1 = equity_to_int(player_get_score(game_get_player(game, 0)));
  int p2 = equity_to_int(player_get_score(game_get_player(game, 1)));
  int final_spread = (p1 - p2) + (on_turn == 0 ? spread_delta : -spread_delta);
  if (final_spread > 0) {
    string_builder_add_formatted_string(sb, " [P1 wins by %d]", final_spread);
  } else if (final_spread < 0) {
    string_builder_add_formatted_string(sb, " [P2 wins by %d]", -final_spread);
  } else {
    string_builder_add_string(sb, " [Tie]");
  }
}

// Format a PVLine into a string builder (moves separated by spaces, with
// end-of-game annotations and | between negamax/greedy moves)
static void format_pvline(StringBuilder *sb, const PVLine *pv_line,
                          const Game *game) {
  const LetterDistribution *ld = game_get_ld(game);
  Move move;
  Game *gc = game_duplicate(game);
  for (int i = 0; i < pv_line->num_moves; i++) {
    small_move_to_move(&move, &(pv_line->moves[i]), game_get_board(gc));
    string_builder_add_move(sb, game_get_board(gc), &move, ld, true);
    play_move(&move, gc, NULL);
    if (game_get_game_end_reason(gc) == GAME_END_REASON_STANDARD) {
      int opp_idx = game_get_player_on_turn_index(gc);
      const Rack *opp_rack = player_get_rack(game_get_player(gc, opp_idx));
      int adj = equity_to_int(calculate_end_rack_points(opp_rack, ld));
      string_builder_add_string(sb, " (");
      string_builder_add_rack(sb, opp_rack, ld, false);
      string_builder_add_formatted_string(sb, " +%d)", adj);
    } else if (game_get_game_end_reason(gc) ==
               GAME_END_REASON_CONSECUTIVE_ZEROS) {
      string_builder_add_string(sb, " (6 zeros)");
    }
    if (i < pv_line->num_moves - 1) {
      if (i + 1 == pv_line->negamax_depth && pv_line->negamax_depth > 0) {
        string_builder_add_string(sb, " |");
      }
      string_builder_add_string(sb, " ");
    }
  }
  game_destroy(gc);
}

// Per-ply callback to print PV and ranked root moves during iterative
// deepening
static void print_pv_callback(int depth, int32_t value, const PVLine *pv_line,
                              const Game *game, const PVLine *ranked_pvs,
                              int num_ranked_pvs, void *user_data) {
  const Timer *timer = (const Timer *)user_data;
  double elapsed = ctimer_elapsed_seconds(timer);

  // Print best PV line
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb, "  depth %d: value=%d, time=%.3fs, pv=", depth, value, elapsed);
  format_pvline(sb, pv_line, game);
  append_outcome(sb, game, value);
  printf("%s\n", string_builder_peek(sb));
  string_builder_destroy(sb);

  (void)ranked_pvs;
  (void)num_ranked_pvs;
}

// Per-ply callback that also prints ranked root moves
static void print_pv_and_ranked_callback(int depth, int32_t value,
                                         const PVLine *pv_line,
                                         const Game *game,
                                         const PVLine *ranked_pvs,
                                         int num_ranked_pvs, void *user_data) {
  print_pv_callback(depth, value, pv_line, game, ranked_pvs, num_ranked_pvs,
                    user_data);
  for (int i = 0; i < num_ranked_pvs; i++) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_formatted_string(sb, "    %2d. value=%d, pv=", i + 1,
                                        ranked_pvs[i].score);
    format_pvline(sb, &ranked_pvs[i], game);
    append_outcome(sb, game, ranked_pvs[i].score);
    printf("%s\n", string_builder_peek(sb));
    string_builder_destroy(sb);
  }
}

typedef struct {
  Config *config;
  int timeout;
} TimeoutThreadArgs;

static void *timeout_thread_function(void *arg) {
  const TimeoutThreadArgs *args = (TimeoutThreadArgs *)arg;
  char *endgame_string = endgame_results_get_string(
      config_get_endgame_results(args->config), config_get_game(args->config),
      config_get_game_history(args->config));
  free(endgame_string);
  for (int i = 0; i < args->timeout; i++) {
    ctime_nap(1);
    endgame_string = endgame_results_get_string(
        config_get_endgame_results(args->config), config_get_game(args->config),
        config_get_game_history(args->config));
    printf("%s\n", endgame_string);
    free(endgame_string);
  }
  thread_control_set_status(config_get_thread_control(args->config),
                            THREAD_CONTROL_STATUS_USER_INTERRUPT);
  return NULL;
}

// Pass as test_single_endgame's expected_score to check only the first move.
enum { ENDGAME_TEST_ANY_SCORE = INT32_MIN };

void test_single_endgame(const char *config_settings, const char *cgp,
                         int initial_small_move_arena_size,
                         error_code_t expected_error_code,
                         const int expected_score, const bool is_pass,
                         int timeout) {
  // Load config
  Config *config = config_create_or_die(config_settings);
  load_and_exec_config_or_die(config, cgp);

  // Create solver
  EndgameCtx *endgame_ctx = NULL;

  // Create args
  Game *game = config_get_game(config);
  Timer timer;
  ctimer_start(&timer);
  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = game;
  endgame_args.plies = config_get_endgame_plies(config);
  endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  endgame_args.initial_small_move_arena_size = initial_small_move_arena_size;
  endgame_args.num_threads = 6;
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.enable_pv_display = true;
  endgame_args.num_top_moves = 1;
  endgame_args.per_ply_callback = print_pv_callback;
  endgame_args.per_ply_callback_data = &timer;
  endgame_args.seed = 42;

  if (timeout > 0) {
    endgame_args.num_top_moves = 10;
  }

  // Create results
  EndgameResults *endgame_results = config_get_endgame_results(config);

  // Create error stack
  ErrorStack *error_stack = error_stack_create();

  // Print the game position and ply count
  StringBuilder *game_sb = string_builder_create();
  GameStringOptions *gso = game_string_options_create_default();
  string_builder_add_game(game, NULL, gso, NULL, game_sb);
  printf("\n%s\n", string_builder_peek(game_sb));
  string_builder_destroy(game_sb);
  game_string_options_destroy(gso);

  // Create timeout thread if timeout is nonzero
  cpthread_t timeout_thread_id;
  TimeoutThreadArgs timeout_args = {.config = config, .timeout = timeout};
  if (timeout > 0) {
    cpthread_create(&timeout_thread_id, timeout_thread_function, &timeout_args);
  }

  printf("Solving %d-ply endgame with %d threads...\n", endgame_args.plies,
         endgame_args.num_threads);
  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);

  // Join the timeout thread if it was created
  if (timeout > 0) {
    cpthread_join(timeout_thread_id);
  }

  const error_code_t actual_error_code = error_stack_top(error_stack);
  const bool has_expected_error = actual_error_code == expected_error_code;
  if (!has_expected_error) {
    printf("encountered expected error code in endgame test\nexpected: "
           "%d\nactual:   %d",
           expected_error_code, actual_error_code);
    error_stack_print_and_reset(error_stack);
    assert(0);
  }

  if (actual_error_code == ERROR_STATUS_SUCCESS && timeout == 0) {
    const PVLine *pv_line =
        endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
    assert(expected_score == ENDGAME_TEST_ANY_SCORE ||
           pv_line->score == expected_score);
    assert(small_move_is_pass(&pv_line->moves[0]) == is_pass);
    printf(
        "Endgame solved successfully with expected score %d and is_pass=%d\n",
        expected_score, is_pass);
  }

  char *endgame_string =
      endgame_results_get_string(endgame_results, game, NULL);
  printf("\nFinal Endgame Outputs:\n%s\n", endgame_string);
  free(endgame_string);

  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

void test_vs_joey(void) {
  /*
  This one is kind of tricky! You need to look at least 13 plies deep to
  find the right sequence, even though it is only 7 moves long:

  Best sequence has a spread difference (value) of +55
  Final spread after seq: +14
  Best sequence:
  1) J11 .R (2)
  2)  F2 DI. (19)
  3)  6N .I (11)
  4) (Pass) (0)
  5) 12I E. (4)
  6) (Pass) (0)
  7) H12 FLAM (49)
  */

  test_single_endgame(
      "set -s1 score -s2 score -threads 6 -eplies 13",
      "cgp "
      "AIDER2U7/b1E1E2N1Z5/AWN1T2M1ATT3/LI1COBLE2OW3/OP2U2E2AA3/NE2CUSTARDS1Q1/"
      "ER1OH5I2U1/S2K2FOB1ERGOT/5HEXYLS2I1/4JIN6N1/2GOOP2NAIVEsT/1DIRE10/"
      "2GAY10/15/15 AEFILMR/DIV 371/412 0 -lex NWL20;",
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, ERROR_STATUS_SUCCESS, 55, false,
      0);
}

void test_pass_first(void) {
  // This endgame's first move must be a pass, otherwise Nigel can set up
  // an unblockable ZA. Exact value is -63 (verified at 25-ply with and
  // without heuristics). The optimal PV is 10 moves with 4 passes, so
  // 7-ply relies on greedy playout for the tail, so only the pass is checked
  // there: the tail usually values the position at -60 (in the exact line
  // Nigel builds Z(E) -> (ZE)D -> (ZED)A, and a greedy tail that takes the out
  // bonus goes out first), but which transposition-table entries survive
  // depends on thread timing, and with the small WASM table some runs reach
  // -63 already. 8-ply converges to the exact value.
  const char *cgp =
      "cgp "
      "GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/1E4N3c1BOK/"
      "1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/1S2N5S4/"
      "3PERJURY5/15/15/15 FV/AADIZ 442/388 0 -lex CSW21";
  test_single_endgame("set -s1 score -s2 score -threads 6 -eplies 7", cgp,
                      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
                      ERROR_STATUS_SUCCESS, ENDGAME_TEST_ANY_SCORE, true, 0);
  test_single_endgame("set -s1 score -s2 score -threads 6 -eplies 8", cgp,
                      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
                      ERROR_STATUS_SUCCESS, -63, true, 0);
}

// Drives endgame_add_worker from inside the running solve: the per-ply
// callback fires on the master worker after each completed depth, and injects
// one extra ABDADA worker per ply (up to max_attempts) — modeling a pool that
// lends idle cores mid-search. Each injected worker draws its own MoveGen cache
// slot from get_movegen() (per-pthread), so the injector hands out no slots.
typedef struct WorkerInjector {
  EndgameCtx **solver_ptr; // address of the caller's ctx (set by endgame_solve)
  int max_attempts;        // cap on injection attempts (one per ply)
  int attempts;            // attempts made so far
  int added;               // successful injections
} WorkerInjector;

static void inject_worker_per_ply(int depth, int32_t value,
                                  const PVLine *pv_line, const Game *game,
                                  const PVLine *ranked_pvs, int num_ranked_pvs,
                                  void *user_data) {
  (void)depth;
  (void)value;
  (void)pv_line;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  WorkerInjector *injector = (WorkerInjector *)user_data;
  EndgameCtx *solver = *injector->solver_ptr;
  if (solver == NULL || injector->attempts >= injector->max_attempts) {
    return;
  }
  if (endgame_add_worker(solver)) {
    injector->added++;
  }
  injector->attempts++;
}

// Dynamic worker injection: a solve started with one thread must absorb extra
// ABDADA workers injected mid-search (as cores free up) and still return the
// exact single-threaded value. ABDADA is value-deterministic regardless of
// thread count or when workers join, so the result must equal the known -63.
// Exercised for both endgame_solve (master is a spawned thread) and
// endgame_solve_inline (master runs in the calling thread — the path PEG uses,
// where injected helpers cooperate while the caller's own core keeps solving).
// 8 plies is the shallowest depth that reaches the converged -63 (6 and 7 give
// -60 since greedy leaf playouts take the out bonus), and still injects one
// worker per IDS depth — the value-determinism property is what the test
// checks, not the search depth.
static void run_injection_case(bool use_inline) {
  Config *config =
      config_create_or_die("set -s1 score -s2 score -threads 1 -eplies 8");
  load_and_exec_config_or_die(
      config,
      "cgp "
      "GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/1E4N3c1BOK/"
      "1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/1S2N5S4/"
      "3PERJURY5/15/15/15 FV/AADIZ 442/388 0 -lex CSW21");

  Game *game = config_get_game(config);
  EndgameResults *results = config_get_endgame_results(config);

  EndgameCtx *ctx = NULL;
  // Model a pool lending up to 4 idle cores mid-search (one per ply).
  WorkerInjector injector = {
      .solver_ptr = &ctx, .max_attempts = 4, .attempts = 0, .added = 0};

  EndgameArgs args = {0};
  args.thread_control = config_get_thread_control(config);
  args.game = game;
  args.plies = config_get_endgame_plies(config);
  // Tiny TT (clamps to the 2^24 minimum) instead of the 0.25 default: this
  // small endgame needs almost no TT, and allocating + zeroing a multi-GB
  // table twice (once per case) dominated the test's runtime. The solved value
  // is exact regardless of TT size, so this only affects speed.
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1; // start single-threaded...
  args.max_workers = 5; // ...and allow growth to 1 + 4 injected
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.incremental_movegen = true;
  args.num_top_moves = 1;
  args.seed = 42;
  args.per_ply_callback = inject_worker_per_ply;
  args.per_ply_callback_data = &injector;

  // Solve twice on one context: the second solve lends workers again after
  // the first released (inline) or kept (spawned) its lent ones.
  ErrorStack *error_stack = error_stack_create();
  for (int solve_idx = 0; solve_idx < 2; solve_idx++) {
    injector.attempts = 0;
    injector.added = 0;
    if (use_inline) {
      endgame_solve_inline(&ctx, &args, results);
    } else {
      endgame_solve(&ctx, &args, results, error_stack);
    }
    assert(error_stack_is_empty(error_stack));
    const int32_t value =
        endgame_results_get_pvline(results, ENDGAME_RESULT_BEST)->score;

    printf("dynamic-worker-injection (%s, solve %d): value=%d "
           "workers_added=%d\n",
           use_inline ? "inline" : "spawned", solve_idx + 1, value,
           injector.added);
    assert(value == -63);
    assert(injector.added > 0); // at least one helper joined mid-search
  }

  error_stack_destroy(error_stack);
  endgame_ctx_destroy(ctx);
  config_destroy(config);
}

void test_endgame_dynamic_worker_injection(void) {
  run_injection_case(/*use_inline=*/false);
  run_injection_case(/*use_inline=*/true);
}

typedef struct LentHelperWatch {
  EndgameCtx **solver_ptr; // address of the caller's ctx (set by the solve)
  ThreadControl *thread_control;
  bool lent;          // a helper joined the solve
  bool saw_busy_node; // the helper marked a node in the ABDADA nproc table
} LentHelperWatch;

static bool nproc_table_has_busy_node(const TranspositionTable *tt) {
  for (int nproc_idx = 0; nproc_idx < NPROC_SIZE; nproc_idx++) {
    if (atomic_load_explicit(&tt->nproc[nproc_idx], memory_order_relaxed) > 0) {
      return true;
    }
  }
  return false;
}

// Runs on the main worker after depth 1: lends one helper, then holds the main
// worker here, between depths and outside every node, so the helper searches
// alone. Any node marked busy in the nproc table is therefore the helper's.
// Stops the solve once the watch ends; the test needs nothing more from it.
static void lend_helper_and_watch_abdada(int depth, int32_t value,
                                         const PVLine *pv_line,
                                         const Game *game,
                                         const PVLine *ranked_pvs,
                                         int num_ranked_pvs, void *user_data) {
  (void)depth;
  (void)value;
  (void)pv_line;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  LentHelperWatch *watch = (LentHelperWatch *)user_data;
  EndgameCtx *solver = *watch->solver_ptr;
  if (watch->lent || !endgame_add_worker(solver)) {
    return;
  }
  watch->lent = true;
  const TranspositionTable *tt = endgame_ctx_get_transposition_table(solver);
  const int64_t deadline_ns =
      ctimer_monotonic_ns() + (int64_t)LENT_HELPER_WATCH_SECONDS * 1000000000LL;
  while (!watch->saw_busy_node && ctimer_monotonic_ns() < deadline_ns) {
    watch->saw_busy_node = nproc_table_has_busy_node(tt);
  }
  thread_control_set_status(watch->thread_control,
                            THREAD_CONTROL_STATUS_USER_INTERRUPT);
}

// A helper lent to a single-threaded solve must search as an ABDADA worker.
// endgame_solve_inline (PEG's path) always runs with threads == 1, and lending
// raises only the live worker count, so a helper that read threads alone
// re-searched the main worker's tree in the same order without marking nodes,
// sharing nothing but the TT. Checked for both entry points.
static void run_lent_helper_abdada_case(bool use_inline) {
  Config *config =
      config_create_or_die("set -s1 score -s2 score -threads 1 -eplies 8");
  load_and_exec_config_or_die(
      config,
      "cgp "
      "GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/1E4N3c1BOK/"
      "1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/1S2N5S4/"
      "3PERJURY5/15/15/15 FV/AADIZ 442/388 0 -lex CSW21");
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);

  EndgameCtx *ctx = NULL;
  LentHelperWatch watch = {.solver_ptr = &ctx,
                           .thread_control = thread_control,
                           .lent = false,
                           .saw_busy_node = false};

  EndgameArgs args = {0};
  args.thread_control = thread_control;
  args.game = config_get_game(config);
  // 8 plies stepped by two: the helper (ordinal 1) starts at depth 2, whose
  // root is already deep enough for ABDADA to mark busy.
  args.plies = config_get_endgame_plies(config);
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.max_workers = 2;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.num_top_moves = 1;
  args.seed = 42;
  args.per_ply_callback = lend_helper_and_watch_abdada;
  args.per_ply_callback_data = &watch;

  EndgameResults *results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  if (use_inline) {
    endgame_solve_inline(&ctx, &args, results);
  } else {
    endgame_solve(&ctx, &args, results, error_stack);
  }
  assert(error_stack_is_empty(error_stack));
  printf("lent helper (%s): lent=%d saw_busy_node=%d\n",
         use_inline ? "inline" : "spawned", watch.lent, watch.saw_busy_node);
  assert(watch.lent);
  assert(watch.saw_busy_node);
  // Every node the helper marked was unmarked again when it stopped.
  assert(!nproc_table_has_busy_node(endgame_ctx_get_transposition_table(ctx)));

  error_stack_destroy(error_stack);
  endgame_ctx_destroy(ctx);
  thread_control_destroy(thread_control);
  config_destroy(config);
}

typedef struct LendAroundStop {
  EndgameCtx **solver_ptr; // address of the caller's ctx (set by the solve)
  ThreadControl *thread_control;
  bool offered;          // the callback made its two offers
  bool lent_before_stop; // the running solve took a helper
  bool lent_after_stop;  // the stopped solve took another
} LendAroundStop;

// Runs on the main worker after depth 1, with the injection window open: lends
// one helper, stops the solve, and offers a second, which there is room for.
static void lend_before_and_after_stop(int depth, int32_t value,
                                       const PVLine *pv_line, const Game *game,
                                       const PVLine *ranked_pvs,
                                       int num_ranked_pvs, void *user_data) {
  (void)depth;
  (void)value;
  (void)pv_line;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  LendAroundStop *lend = (LendAroundStop *)user_data;
  if (lend->offered) {
    return;
  }
  lend->offered = true;
  EndgameCtx *solver = *lend->solver_ptr;
  lend->lent_before_stop = endgame_add_worker(solver);
  thread_control_set_status(lend->thread_control,
                            THREAD_CONTROL_STATUS_USER_INTERRUPT);
  lend->lent_after_stop = endgame_add_worker(solver);
}

// A solve that has been told to stop takes no more helpers. Its workers are
// about to leave, so the thread would be started only to be joined, and where
// threads come from a fixed pool (the browser) it may never start at all,
// which leaves the solve waiting for it. Checked for both entry points.
static void run_no_lend_after_stop_case(bool use_inline) {
  Config *config =
      config_create_or_die("set -s1 score -s2 score -threads 1 -eplies 8");
  load_and_exec_config_or_die(
      config,
      "cgp "
      "GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/1E4N3c1BOK/"
      "1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/1S2N5S4/"
      "3PERJURY5/15/15/15 FV/AADIZ 442/388 0 -lex CSW21");
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);

  EndgameCtx *ctx = NULL;
  LendAroundStop lend = {.solver_ptr = &ctx,
                         .thread_control = thread_control,
                         .offered = false,
                         .lent_before_stop = false,
                         .lent_after_stop = false};

  EndgameArgs args = {0};
  args.thread_control = thread_control;
  args.game = config_get_game(config);
  args.plies = config_get_endgame_plies(config);
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  // Room for both helpers offered, so the second is not declined for want of
  // it.
  args.max_workers = 3;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.num_top_moves = 1;
  args.seed = 42;
  args.per_ply_callback = lend_before_and_after_stop;
  args.per_ply_callback_data = &lend;

  EndgameResults *results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  if (use_inline) {
    endgame_solve_inline(&ctx, &args, results);
  } else {
    endgame_solve(&ctx, &args, results, error_stack);
  }
  assert(error_stack_is_empty(error_stack));
  printf("lend around stop (%s): before=%d after=%d\n",
         use_inline ? "inline" : "spawned", lend.lent_before_stop,
         lend.lent_after_stop);
  assert(lend.offered);
  // The first offer shows the solve was taking helpers and had room for more.
  assert(lend.lent_before_stop);
  assert(!lend.lent_after_stop);

  error_stack_destroy(error_stack);
  endgame_ctx_destroy(ctx);
  thread_control_destroy(thread_control);
  config_destroy(config);
}

static void test_no_lend_after_stop(void) {
  run_no_lend_after_stop_case(/*use_inline=*/false);
  run_no_lend_after_stop_case(/*use_inline=*/true);
}

static bool always_stop(const void *stop_data) {
  (void)stop_data;
  return true;
}

// A stop_fn ends a solve as a deadline would, with no depth to report when it
// says so from the start.
static void test_endgame_stop_fn(void) {
  Config *config =
      config_create_or_die("set -s1 score -s2 score -threads 1 -eplies 8");
  load_and_exec_config_or_die(
      config,
      "cgp "
      "GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/1E4N3c1BOK/"
      "1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/1S2N5S4/"
      "3PERJURY5/15/15/15 FV/AADIZ 442/388 0 -lex CSW21");
  EndgameCtx *ctx = NULL;
  EndgameResults *results = config_get_endgame_results(config);
  EndgameArgs args = {0};
  args.thread_control = config_get_thread_control(config);
  args.game = config_get_game(config);
  args.plies = 8;
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.incremental_movegen = true;
  args.num_top_moves = 1;
  args.seed = 42;
  args.stop_fn = always_stop;
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&ctx, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(endgame_results_get_depth(results, ENDGAME_RESULT_BEST) < args.plies);
  error_stack_destroy(error_stack);
  endgame_ctx_destroy(ctx);
  config_destroy(config);
}

static double run_time_limited_endgame(const Config *config, double time_limit,
                                       EndgameResults *results) {
  EndgameCtx *ctx = NULL;
  EndgameArgs args = {0};
  args.thread_control = config_get_thread_control(config);
  args.game = config_get_game(config);
  args.plies = MAX_SEARCH_DEPTH;
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 2;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.incremental_movegen = true;
  args.enable_pv_display = true;
  args.num_top_moves = 1;
  args.seed = 42;
  args.soft_time_limit = time_limit;
  args.hard_time_limit = time_limit;
  Timer timer;
  ctimer_start(&timer);
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&ctx, &args, results, error_stack);
  const double seconds = ctimer_elapsed_seconds(&timer);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  endgame_ctx_destroy(ctx);
  return seconds;
}

// The time limit is the only stop here. Depth 3 of this position takes about
// 28 s on two threads even in an optimized build, so a solve that looks at the
// clock only between depths misses the bound, and a limit too short for any
// depth still returns a move from depth 1.
static void test_endgame_time_limit_stops_depth(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -threads 2");
  load_and_exec_config_or_die(
      config, "cgp "
              "5LEX1AFFORD/3SNOWIER1Y3/2V8T3/1DO6J1T3/1AG6OKE3/1U7YE3N/1B8T3E/"
              "ERICA2GARTH2V/1I2MIAOW1L3U/PE6AZIONES/OS8n4/L6DINGBATS/I14/"
              "COULEE9/E3HARN7 ADEIIU?/MNPQRT 369/399 0 -lex CSW21");
  EndgameResults *results = config_get_endgame_results(config);
  const double time_limits[] = {1.0, 0.000001};
  for (size_t limit_idx = 0;
       limit_idx < sizeof(time_limits) / sizeof(time_limits[0]); limit_idx++) {
    const double seconds =
        run_time_limited_endgame(config, time_limits[limit_idx], results);
    assert(seconds < 15.0);
    assert(endgame_results_get_depth(results, ENDGAME_RESULT_BEST) >= 1);
    assert(
        endgame_results_get_pvline(results, ENDGAME_RESULT_BEST)->num_moves >=
        1);
  }
  config_destroy(config);
}

static void test_lent_helper_runs_abdada(void) {
  run_lent_helper_abdada_case(/*use_inline=*/false);
  run_lent_helper_abdada_case(/*use_inline=*/true);
}

// first_win uses a narrow [-1,+1] window to resolve win/loss/draw cheaply (the
// path pessimistic PEG uses), and caps the depth-0 interrupt fallback to the
// top few root moves. It must agree in SIGN with the exact full-spread solve.
// This position is a converged 63-point loss for the player on turn at 8 plies:
// full-spread must report exactly -63, first_win a loss (strictly negative).
void test_endgame_first_win_sign(void) {
  const char *cgp =
      "cgp "
      "GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/1E4N3c1BOK/"
      "1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/1S2N5S4/"
      "3PERJURY5/15/15/15 FV/AADIZ 442/388 0 -lex CSW21";
  // {first_win, first_win_fallback_moves}: full-spread, then first-win with the
  // default fallback cap, then first-win skipping the fallback entirely (-1).
  // first-win must agree in SIGN with the exact solve regardless of the
  // (adjustable) fallback cap.
  const struct {
    bool first_win;
    int fallback;
  } cases[] = {{false, 0}, {true, 0}, {true, -1}};
  for (size_t ci = 0; ci < sizeof(cases) / sizeof(cases[0]); ci++) {
    Config *config =
        config_create_or_die("set -s1 score -s2 score -threads 1 -eplies 8");
    load_and_exec_config_or_die(config, cgp);
    Game *game = config_get_game(config);
    EndgameResults *results = config_get_endgame_results(config);

    EndgameCtx *ctx = NULL;
    EndgameArgs args = {0};
    args.thread_control = config_get_thread_control(config);
    args.game = game;
    args.plies = config_get_endgame_plies(config);
    args.tt_fraction_of_mem = 0.0001;
    args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
    args.num_threads = 1;
    args.max_workers = 1;
    args.use_heuristics = true;
    args.forced_pass_bypass = true;
    args.num_top_moves = 1;
    args.seed = 42;
    args.first_win = cases[ci].first_win;
    args.first_win_fallback_moves = cases[ci].fallback;

    endgame_solve_inline(&ctx, &args, results);
    const int32_t value =
        endgame_results_get_pvline(results, ENDGAME_RESULT_BEST)->score;
    printf("endgame first_win=%d fallback=%d: value=%d\n", args.first_win,
           args.first_win_fallback_moves, value);
    if (args.first_win) {
      assert(value < 0); // correct loss sign regardless of the fallback cap
    } else {
      assert(value == -63); // exact full-spread value
    }
    endgame_ctx_destroy(ctx);
    config_destroy(config);
  }
}

// Endgames that the player on turn wins, but not with the move of the best
// static estimate: that loses the first, and only ties the others, whose scores
// were adjusted for it.
static const char *const FIRST_MOVE_FAILS_CGPS[] = {
    "cgp 3Q3CADGIEST/FLOURY1AG2FEH1/E2O3NO3LAX/S2TO2NO6/T2AI2OD6/I3NETT"
    "7/E3KAI8/R4VLY7/2DAME9/1JOBED9/1ARBS10/1GIEN10/HES1E4WAIVE1/OR1IsA"
    "TINE5/I14 LNPUWZ?/CMPRRUU 363/386 0 -lex CSW24",
    "cgp 2P4Q7/2U4U1DECAL1/2T3WAE1NIM2/2ZAIDA1G2R3/5EXHORTS3/2HOUF2T2O3"
    "/8I2I3/4JARLs2D3/4I3ET5/4V4EF4/4E4AY4/V1GRRL3B1KUDO/A1OES1GERONIMO"
    "1/INTI5W2EE1/N6PAlAY3 CILNOSS/BEENT 428/423 0 -lex CSW24",
    "cgp 2UNCOWlS2V3/8OUGIYA1/6WEX2R3/11O2U/8ZAGS2N/9FREMIT/8BAO3O/3S3D"
    "ORKY2L/3T2QIS4AD/3I1RIT5T1/2ELVEN6E1/3B3PRUNeLLE/2FE9I1/2EN9E1/2HE"
    "ADMAN1ACARI EIIJOPT/ADEGHOT 390/390 0 -lex CSW24",
};

static int32_t first_win_probe_test_solve(EndgameCtx **ctx,
                                          const Config *config, int plies,
                                          bool first_win_probe,
                                          uint64_t *nodes) {
  EndgameResults *results = config_get_endgame_results(config);
  EndgameArgs args = {0};
  args.thread_control = config_get_thread_control(config);
  args.game = config_get_game(config);
  args.plies = plies;
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.max_workers = 1;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.num_top_moves = 1;
  args.seed = 42;
  args.incremental_movegen = true;
  args.first_win = true;
  args.first_win_probe = first_win_probe;
  if (*ctx != NULL) {
    // Each solve starts with nothing learned from the one before.
    endgame_ctx_clear_transposition_table(*ctx);
  }
  endgame_results_reset(results);
  endgame_solve_inline(ctx, &args, results);
  assert(endgame_results_get_depth(results, ENDGAME_RESULT_BEST) == plies);
  *nodes += endgame_ctx_get_nodes_searched(*ctx);
  // The final spread, from the side of the player on turn.
  const Game *game = config_get_game(config);
  const int player_idx = game_get_player_on_turn_index(game);
  const int32_t lead =
      equity_to_int(player_get_score(game_get_player(game, player_idx)) -
                    player_get_score(game_get_player(game, 1 - player_idx)));
  return lead + endgame_results_get_value(results, ENDGAME_RESULT_BEST);
}

static int32_t sign_of(int32_t value) { return (value > 0) - (value < 0); }

typedef struct FirstWinProbeStats {
  int num_wins;
  int num_losses;
} FirstWinProbeStats;

// A solve that tries the first root move at the full depth before anything
// else (EndgameArgs.first_win_probe) says who wins as one without does, and
// finds a win in fewer nodes.
static void check_first_win_probe(EndgameCtx **ctx, const Config *config,
                                  bool first_move_wins,
                                  FirstWinProbeStats *stats) {
  for (int plies = 2; plies <= 4; plies++) {
    uint64_t nodes[2] = {0};
    const int32_t without = first_win_probe_test_solve(
        ctx, config, plies, /*first_win_probe=*/false, &nodes[0]);
    const int32_t with = first_win_probe_test_solve(
        ctx, config, plies, /*first_win_probe=*/true, &nodes[1]);
    assert(sign_of(with) == sign_of(without));
    // Three plies is the depth of PEG's complete solves by default. A deeper
    // win is usually cheaper with the probe, but not always.
    assert(plies != 3 || with <= 0 || !first_move_wins || nodes[1] < nodes[0]);
    stats->num_wins += with > 0;
    stats->num_losses += with < 0;
  }
}

void test_endgame_first_win_probe(void) {
  static const char *const gcgs[] = {"success_long_game", "success_standard",
                                     "vs_jeremy"};
  Config *config = config_create_or_die("set -s1 equity -s2 equity -threads 1");
  EndgameCtx *ctx = NULL;
  FirstWinProbeStats stats = {0};
  load_and_exec_config_or_die(config, FIXED_DEPTH_CGP);
  check_first_win_probe(&ctx, config, /*first_move_wins=*/false, &stats);
  for (size_t cgp_idx = 0; cgp_idx < sizeof(FIRST_MOVE_FAILS_CGPS) /
                                         sizeof(FIRST_MOVE_FAILS_CGPS[0]);
       cgp_idx++) {
    load_and_exec_config_or_die(config, FIRST_MOVE_FAILS_CGPS[cgp_idx]);
    check_first_win_probe(&ctx, config, /*first_move_wins=*/false, &stats);
  }
  load_and_exec_config_or_die(config, "set -lex CSW21");
  for (size_t gcg_idx = 0; gcg_idx < sizeof(gcgs) / sizeof(gcgs[0]);
       gcg_idx++) {
    char command[200];
    (void)snprintf(command, sizeof(command), "load testdata/gcgs/%s.gcg",
                   gcgs[gcg_idx]);
    load_and_exec_config_or_die(config, command);
    const int num_events =
        game_history_get_num_events(config_get_game_history(config));
    for (int event = 0; event < num_events; event++) {
      (void)snprintf(command, sizeof(command), "goto %d", event);
      load_and_exec_config_or_die(config, command);
      const Game *game = config_get_game(config);
      if (bag_is_empty(game_get_bag(game)) && !game_over(game)) {
        check_first_win_probe(&ctx, config, /*first_move_wins=*/true, &stats);
      }
    }
  }
  assert(stats.num_wins > 0);
  assert(stats.num_losses > 0);
  endgame_ctx_destroy(ctx);
  config_destroy(config);
}

void test_nonempty_bag(void) {
  // The solver should return an error if the bag is not empty.
  test_single_endgame("set -s1 score -s2 score -threads 6 -eplies 4",
                      "cgp " EMPTY_CGP, DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
                      ERROR_STATUS_ENDGAME_BAG_NOT_EMPTY, 0, false, 0);
}

void test_single_pv_display(void) {
  // Solve a multi-PV endgame, then verify that shendgame <n> produces output
  // via string_builder_endgame_single_pv for each valid PV index .
  Config *config =
      config_create_or_die("set -s1 score -s2 score -eplies 4 -etopk 5");
  load_and_exec_config_or_die(
      config, "cgp "
              "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
              "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
              "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20");

  Game *game = config_get_game(config);
  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameCtx *endgame_ctx = NULL;

  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = game;
  endgame_args.plies = config_get_endgame_plies(config);
  endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = 6;
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.enable_pv_display = true;
  endgame_args.num_top_moves = 5;
  endgame_args.seed = 42;

  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
  assert(error_stack_is_empty(error_stack));

  const int num_pvs = endgame_results_get_num_pvs(endgame_results);
  assert(num_pvs > 1);

  const Game *source_game = endgame_results_get_start_game(endgame_results);

  // Each valid 0-indexed PV should produce non-empty output.
  for (int pv_idx = 0; pv_idx < num_pvs; pv_idx++) {
    StringBuilder *sb = string_builder_create();
    string_builder_endgame_single_pv(sb, endgame_results, source_game, NULL,
                                     pv_idx);
    const char *output = string_builder_peek(sb);
    assert(output && output[0] != '\0');
    printf("single_pv display %d/%d:\n%s\n", pv_idx + 1, num_pvs, output);
    string_builder_destroy(sb);
  }

  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

void test_ctx_reuse(void) {
  // Solve the same position multiple times with the same EndgameCtx, varying
  // the thread count each solve to exercise worker-pool growth/reuse and
  // the thread_capacity / worker_ids allocation paths.
  const char *cgp =
      "cgp "
      "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20";

  Config *config = config_create_or_die("set -s1 score -s2 score -eplies 4");
  load_and_exec_config_or_die(config, cgp);

  Game *game = config_get_game(config);
  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameCtx *endgame_ctx = NULL;

  const int thread_counts[] = {1, 3, 6, 2, 1, 4};
  const int num_solves = 6;
  for (int solve_idx = 0; solve_idx < num_solves; solve_idx++) {
    EndgameArgs endgame_args = {0};
    endgame_args.thread_control = config_get_thread_control(config);
    endgame_args.game = game;
    endgame_args.plies = config_get_endgame_plies(config);
    endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
    endgame_args.initial_small_move_arena_size =
        DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
    endgame_args.num_threads = thread_counts[solve_idx];
    endgame_args.use_heuristics = true;
    endgame_args.forced_pass_bypass = true;
    endgame_args.enable_pv_display = true;
    endgame_args.num_top_moves = 1;
    endgame_args.seed = 42;

    printf("ctx reuse solve %d/%d: %d thread(s)\n", solve_idx + 1, num_solves,
           endgame_args.num_threads);
    endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
    assert(error_stack_is_empty(error_stack));

    const PVLine *pv_line =
        endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
    assert(pv_line->score == 11);
    assert(!small_move_is_pass(&pv_line->moves[0]));
  }

  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

static void record_last_depth_callback(int depth, int32_t value,
                                       const PVLine *pv_line, const Game *game,
                                       const PVLine *ranked_pvs,
                                       int num_ranked_pvs, void *user_data) {
  (void)value;
  (void)pv_line;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  *(int *)user_data = depth;
}

static int solve_recording_last_depth(const char *cgp, int plies, int threads,
                                      int *last_callback_depth) {
  Config *config = config_create_or_die("set -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameCtx *endgame_ctx = NULL;
  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = config_get_game(config);
  endgame_args.plies = plies;
  endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = threads;
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.enable_pv_display = true;
  endgame_args.num_top_moves = 1;
  endgame_args.per_ply_callback = record_last_depth_callback;
  endgame_args.per_ply_callback_data = last_callback_depth;
  endgame_args.seed = 42;
  *last_callback_depth = 0;
  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  const int score =
      endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST)->score;
  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
  return score;
}

// A game tree that ends before the requested depth is proven exact at the
// first iteration that reaches only terminal positions; the solver must stop
// there instead of re-searching the same tree to the requested depth. The
// score must match a solve that requests fewer plies (still deep enough to
// reach every game end).
static void test_exhausted_tree_stops_early(void) {
  const char *cgp =
      "cgp "
      "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20";
  const int thread_counts[] = {1, 4};
  for (int i = 0; i < 2; i++) {
    int deep_last_depth;
    int mid_last_depth;
    const int deep_score = solve_recording_last_depth(
        cgp, MAX_SEARCH_DEPTH, thread_counts[i], &deep_last_depth);
    const int mid_score =
        solve_recording_last_depth(cgp, 18, thread_counts[i], &mid_last_depth);
    assert(deep_score == mid_score);
    assert(deep_last_depth < MAX_SEARCH_DEPTH);
  }
}

static void record_depth_mask_callback(int depth, int32_t value,
                                       const PVLine *pv_line, const Game *game,
                                       const PVLine *ranked_pvs,
                                       int num_ranked_pvs, void *user_data) {
  (void)value;
  (void)pv_line;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  *(uint32_t *)user_data |= 1U << depth;
}

// Solves the position loaded in `config` to `plies` with a small transposition
// table, so repeated solves do not each allocate the default share of memory.
// `time_limit` (or none, when 0) is the seconds it may take, `budget` (or none,
// when NULL) is the movegen budget the solve runs under, and `with_callback`
// registers a per-ply callback that records the depths the solve reports. The
// ranked lines of a solve asking for more than one move are left in the
// config's endgame results.
static int solve_fixed_depth_top_k(const Config *config, int plies, int threads,
                                   int num_top_moves, double time_limit,
                                   MovegenBudget *budget, bool with_callback,
                                   uint32_t *depth_mask, uint64_t *nodes) {
  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameCtx *endgame_ctx = NULL;
  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = config_get_game(config);
  endgame_args.plies = plies;
  endgame_args.tt_fraction_of_mem = FIXED_DEPTH_TT_FRACTION_OF_MEM;
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = threads;
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.num_top_moves = num_top_moves;
  endgame_args.soft_time_limit = time_limit;
  endgame_args.hard_time_limit = time_limit;
  if (with_callback) {
    endgame_args.enable_pv_display = true;
    endgame_args.per_ply_callback = record_depth_mask_callback;
    endgame_args.per_ply_callback_data = depth_mask;
  }
  endgame_args.seed = 42;
  *depth_mask = 0;
  MovegenBudget *previous_budget = gen_set_movegen_budget(budget);
  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
  (void)gen_set_movegen_budget(previous_budget);
  assert(error_stack_is_empty(error_stack));
  const int score =
      endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST)->score;
  assert(endgame_results_get_depth(endgame_results, ENDGAME_RESULT_BEST) ==
         plies);
  *nodes = endgame_ctx_get_nodes_searched(endgame_ctx);
  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  return score;
}

static int solve_fixed_depth(const Config *config, int plies, int threads,
                             MovegenBudget *budget, bool with_callback,
                             uint32_t *depth_mask, uint64_t *nodes) {
  return solve_fixed_depth_top_k(config, plies, threads, /*num_top_moves=*/1,
                                 /*time_limit=*/0.0, budget, with_callback,
                                 depth_mask, nodes);
}

// Checks that a stepped solve to FIXED_DEPTH_MAX_PLIES searched the depths in
// depth_mask: 1, 2, 4 and 5, or 1, 3 and 5 when a player holds a stuck tile.
static void assert_stepped_depths(uint32_t depth_mask, bool player_is_stuck) {
  for (int depth = 1; depth <= FIXED_DEPTH_MAX_PLIES; depth++) {
    const bool is_odd = (depth & 1) != 0;
    const bool searched = depth == 1 || depth == FIXED_DEPTH_MAX_PLIES ||
                          is_odd == player_is_stuck;
    assert(((depth_mask & (1U << depth)) != 0) == searched);
  }
}

// A fixed-depth solve with no clock or budget skips depths on the way to its
// target (it searches 1, 2, 4 for four plies; 1, 2, 4, 5 for five). At one
// thread it must return the same score as plain iterative deepening, which a
// movegen budget too large to run out forces, while searching fewer nodes. A
// per-ply callback hears each depth searched: a stepped solve reports 1, 2, 4
// and 5, and a solve under a budget reports every depth. A multi-PV solve steps
// too, and must rank the same values as one that searches every depth. A
// four-thread stepped solve, whose helpers start deeper, must return the same
// score, and with a callback must report the target depth even when a helper
// completes it first.
static void test_fixed_depth_stepping(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score");
  load_and_exec_config_or_die(config, FIXED_DEPTH_CGP);
  uint32_t depth_mask;
  int plain_score = 0;
  for (int plies = FIXED_DEPTH_MIN_PLIES; plies <= FIXED_DEPTH_MAX_PLIES;
       plies++) {
    MovegenBudget unspent_budget;
    movegen_budget_init(&unspent_budget, UINT64_MAX);
    uint64_t plain_nodes;
    uint64_t stepped_nodes;
    plain_score =
        solve_fixed_depth(config, plies, 1, &unspent_budget,
                          /*with_callback=*/false, &depth_mask, &plain_nodes);
    const int stepped_score =
        solve_fixed_depth(config, plies, 1, /*budget=*/NULL,
                          /*with_callback=*/false, &depth_mask, &stepped_nodes);
    assert(stepped_score == plain_score);
    assert(stepped_nodes < plain_nodes);
  }
  uint64_t nodes;
  const int callback_score =
      solve_fixed_depth(config, FIXED_DEPTH_MAX_PLIES, 1, /*budget=*/NULL,
                        /*with_callback=*/true, &depth_mask, &nodes);
  assert(callback_score == plain_score);
  assert_stepped_depths(depth_mask, /*player_is_stuck=*/false);
  MovegenBudget callback_budget;
  movegen_budget_init(&callback_budget, UINT64_MAX);
  const int budget_callback_score =
      solve_fixed_depth(config, FIXED_DEPTH_MAX_PLIES, 1, &callback_budget,
                        /*with_callback=*/true, &depth_mask, &nodes);
  assert(budget_callback_score == plain_score);
  for (int depth = 1; depth <= FIXED_DEPTH_MAX_PLIES; depth++) {
    assert((depth_mask & (1U << depth)) != 0);
  }
  const EndgameResults *endgame_results = config_get_endgame_results(config);
  MovegenBudget top_k_budget;
  movegen_budget_init(&top_k_budget, UINT64_MAX);
  (void)solve_fixed_depth_top_k(config, FIXED_DEPTH_MAX_PLIES, 1,
                                FIXED_DEPTH_TOP_K, /*time_limit=*/0.0,
                                &top_k_budget,
                                /*with_callback=*/true, &depth_mask, &nodes);
  assert(endgame_results_get_num_pvs(endgame_results) == FIXED_DEPTH_TOP_K);
  int32_t every_depth_values[FIXED_DEPTH_TOP_K];
  for (int pv_idx = 0; pv_idx < FIXED_DEPTH_TOP_K; pv_idx++) {
    every_depth_values[pv_idx] =
        endgame_results_get_multi_pvs(endgame_results)[pv_idx].score;
  }
  (void)solve_fixed_depth_top_k(config, FIXED_DEPTH_MAX_PLIES, 1,
                                FIXED_DEPTH_TOP_K, /*time_limit=*/0.0,
                                /*budget=*/NULL,
                                /*with_callback=*/true, &depth_mask, &nodes);
  assert_stepped_depths(depth_mask, /*player_is_stuck=*/false);
  assert(endgame_results_get_num_pvs(endgame_results) == FIXED_DEPTH_TOP_K);
  for (int pv_idx = 0; pv_idx < FIXED_DEPTH_TOP_K; pv_idx++) {
    assert(endgame_results_get_multi_pvs(endgame_results)[pv_idx].score ==
           every_depth_values[pv_idx]);
  }
  const int threaded_score = solve_fixed_depth(
      config, FIXED_DEPTH_MAX_PLIES, FIXED_DEPTH_THREADS, /*budget=*/NULL,
      /*with_callback=*/false, &depth_mask, &nodes);
  assert(threaded_score == plain_score);
  const int threaded_callback_score = solve_fixed_depth(
      config, FIXED_DEPTH_MAX_PLIES, FIXED_DEPTH_THREADS, /*budget=*/NULL,
      /*with_callback=*/true, &depth_mask, &nodes);
  assert(threaded_callback_score == plain_score);
  assert((depth_mask & (1U << FIXED_DEPTH_MAX_PLIES)) != 0);
  const char *const stuck_cgps[] = {FIXED_DEPTH_OPP_STUCK_CGP,
                                    FIXED_DEPTH_MOVER_STUCK_CGP};
  for (int cgp_idx = 0; cgp_idx < 2; cgp_idx++) {
    load_and_exec_config_or_die(config, stuck_cgps[cgp_idx]);
    (void)solve_fixed_depth(config, FIXED_DEPTH_MAX_PLIES, 1, /*budget=*/NULL,
                            /*with_callback=*/true, &depth_mask, &nodes);
    assert_stepped_depths(depth_mask, /*player_is_stuck=*/true);
  }
  config_destroy(config);
}

// A solve under a time limit, here one it can't reach, skips the same depths as
// one without, unless a player holds a stuck tile: then it searches every
// depth, to have the last that finishes in time.
static void test_timed_solve_depths(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score");
  const char *const cgps[] = {FIXED_DEPTH_CGP, FIXED_DEPTH_OPP_STUCK_CGP,
                              FIXED_DEPTH_MOVER_STUCK_CGP};
  for (int cgp_idx = 0; cgp_idx < 3; cgp_idx++) {
    load_and_exec_config_or_die(config, cgps[cgp_idx]);
    uint32_t depth_mask;
    uint64_t nodes;
    const int fixed_score =
        solve_fixed_depth(config, FIXED_DEPTH_MAX_PLIES, 1, /*budget=*/NULL,
                          /*with_callback=*/false, &depth_mask, &nodes);
    const int timed_score = solve_fixed_depth_top_k(
        config, FIXED_DEPTH_MAX_PLIES, 1, /*num_top_moves=*/1,
        TIMED_DEPTHS_SECONDS, /*budget=*/NULL, /*with_callback=*/true,
        &depth_mask, &nodes);
    assert(timed_score == fixed_score);
    if (cgp_idx == 0) {
      assert_stepped_depths(depth_mask, /*player_is_stuck=*/false);
    } else {
      for (int depth = 1; depth <= FIXED_DEPTH_MAX_PLIES; depth++) {
        assert((depth_mask & (1U << depth)) != 0);
      }
    }
  }
  config_destroy(config);
}

// Solves the position loaded in `config` to a fixed depth on one thread under
// a movegen budget with the given limit and returns the generations the solve
// charged to it.
static uint64_t budgeted_fixed_depth_movegens(const Config *config, int plies,
                                              uint64_t budget_limit,
                                              int *score) {
  MovegenBudget budget;
  movegen_budget_init(&budget, budget_limit);
  uint32_t depth_mask;
  uint64_t nodes;
  *score = solve_fixed_depth(config, plies, /*threads=*/1, &budget,
                             /*with_callback=*/false, &depth_mask, &nodes);
  return movegen_budget_get_spent(&budget);
}

// A movegen budget stops a solve at its last completed depth, as a clock does,
// so a fixed-depth solve under one keeps every iteration and generates more
// moves than a stepped solve. A budget whose limit is 0 can never stop the
// solve and leaves it stepping by two.
static void test_fixed_depth_budget_keeps_every_depth(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score");
  load_and_exec_config_or_die(config, FIXED_DEPTH_CGP);
  int stepped_score;
  int budgeted_score;
  const uint64_t stepped_movegens = budgeted_fixed_depth_movegens(
      config, /*plies=*/4, /*budget_limit=*/0, &stepped_score);
  const uint64_t budgeted_movegens = budgeted_fixed_depth_movegens(
      config, /*plies=*/4, /*budget_limit=*/UINT64_MAX, &budgeted_score);
  assert(budgeted_score == stepped_score);
  assert(budgeted_movegens > stepped_movegens);
  config_destroy(config);
}

// A move that leaves one tile on the rack is skipped when its score, the most
// the kept tile can drop for next and the going-out bonus cannot beat alpha.
// These full solves skip most such moves: the first with the opponent stuck
// with the Q and the W, the second with neither side stuck. The bound is
// exact, so the values are those found before it existed, at any thread
// count.
static void test_keep_one_tile_bound(void) {
  const struct {
    const char *cgp;
    int value;
  } cases[] = {
      {FIXED_DEPTH_OPP_STUCK_CGP, 57},
      {"cgp "
       "15/12B2/6INTRADOS1/2RETINUE3A2/10DATO1/9KALIF1/7WAY2E2/VOE3FEM6/"
       "2ZE1VEXILS4/1QIN2HERON4/TANTrUM2BY4/1PEE1GEO7/1I1R3PHATIC2/"
       "1k1I4OWE4/3C1JIAO1GUANO DRSU/DGLLRS 437/397 0 -lex CSW21",
       44},
  };
  const int thread_counts[] = {1, 4};
  for (size_t case_idx = 0; case_idx < sizeof(cases) / sizeof(cases[0]);
       case_idx++) {
    Config *config = config_create_or_die("set -s1 score -s2 score");
    load_and_exec_config_or_die(config, cases[case_idx].cgp);
    for (size_t thread_idx = 0;
         thread_idx < sizeof(thread_counts) / sizeof(thread_counts[0]);
         thread_idx++) {
      uint32_t depth_mask;
      uint64_t nodes;
      const int score = solve_fixed_depth(
          config, KEEP_ONE_TILE_PLIES, thread_counts[thread_idx],
          /*budget=*/NULL,
          /*with_callback=*/false, &depth_mask, &nodes);
      assert(score == cases[case_idx].value);
    }
    config_destroy(config);
  }
}

// Regression for transposition-table bound handling at PV nodes in
// abdada_negamax. Before the fix, a PV node whose window a stored bound had
// closed (alpha >= beta) kept searching: its children ran with inverted
// windows, their beta cutoffs were stored as upper bounds, and a later
// aspiration re-search that trusted one of those bounds published a wrong
// "exact" root value (here 10 with a 4-point one-tile play instead of 8, the
// 2-ply value before greedy leaf playouts took the out bonus; it is now 16).
// The trigger is a nine-thread race that hit roughly 4-6% of depth-2 solves
// of this position before the fix and never at one thread, so this test
// repeats the solve and is on-demand only (egttpvbound).
void test_endgame_tt_pv_bound_repeat(void) {
  const char *cgp =
      "cgp 7F3QINS/7E3E2H/6ORBITED1O/3JAMBU2OM2R/1ROATE1L2FAV1T/"
      "GI5ED1T1OPE/OD6R3WEN/EL5RUNTY2S/1E6N2U3/1Y5AKA1C3/ES1VAgUIsH1C3/"
      "X2I7A3/I2G11/LOOING9/E2A11 ADLRSTZ/EIINPW 451/296 0 -lex CSW24";
  Config *config = config_create_or_die(
      "set -wmp true -s1 equity -s2 equity -threads 9 -eplies 2");
  load_and_exec_config_or_die(config, cgp);

  Game *game = config_get_game(config);
  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameCtx *endgame_ctx = NULL;

  const int num_solves = 400;
  const int expected_score = 16;
  for (int solve_idx = 0; solve_idx < num_solves; solve_idx++) {
    EndgameArgs endgame_args = {0};
    endgame_args.thread_control = config_get_thread_control(config);
    endgame_args.game = game;
    endgame_args.plies = config_get_endgame_plies(config);
    endgame_args.tt_fraction_of_mem = 0.01;
    endgame_args.initial_small_move_arena_size =
        DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
    endgame_args.num_threads = 9;
    endgame_args.use_heuristics = true;
    endgame_args.num_top_moves = 1;
    endgame_args.seed = 42;
    if (endgame_ctx != NULL) {
      endgame_ctx_clear_transposition_table(endgame_ctx);
    }
    endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
    assert(error_stack_is_empty(error_stack));

    const PVLine *pv_line =
        endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
    if (pv_line->score != expected_score) {
      printf("solve %d of %d returned %d, expected %d\n", solve_idx + 1,
             num_solves, (int)pv_line->score, expected_score);
    }
    assert(pv_line->score == expected_score);
  }
  printf("%d nine-thread solves all returned %d\n", num_solves, expected_score);

  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Passes interleaved with plays make positions recur with fewer plies left:
// the moves A, Z, B and pass, Z, A, pass, B reach the same transposition-table
// key, the second with two fewer plies left. (Two scoreless turns in a row end
// an endgame, so the passes cannot simply come in pairs.) Trusting an entry
// stored deeper than the node mixed in a deeper search's value, and which of
// those a solve met depended on what the other threads stored first. Every
// deeper entry a one-thread solve of this position meets is reached through a
// pass; at 18 threads, helpers searching a shallower depth also meet the
// deeper entries other threads stored. At 12 or more threads, 5-ply solves
// of this position returned 83 with 9F (N)A instead of 81 with 2L V(E)E, in
// about 1 of 100 solves on main and in every solve once the starting helpers
// lost their move-ordering jitter. One thread and the search without a
// transposition table both return 81. The trigger is a race, so this test
// repeats the solve and is on-demand only (egpassdepth).
void test_endgame_pass_transposition_depth(void) {
  const char *cgp =
      "cgp 5CORDINER2/1G10E2/1O3RECOURED2/1A1B8I1G/1T1AW5L1S1I/1E1PAX4U1T1P/"
      "ZE2WO1NOSTRILS/I2HEAME2E1L1Y/T4N4T4/IF2JO3Ki4/1O2AN3NU4/FuDGY4AMI3/"
      "ET7R1N3/EH9I3/B9QADIS AAELOUV/V 392/466 0 -lex CSW21";
  Config *config =
      config_create_or_die("set -s1 score -s2 score -threads 18 -eplies 5");
  load_and_exec_config_or_die(config, cgp);

  Game *game = config_get_game(config);
  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameCtx *endgame_ctx = NULL;

  const int num_solves = 100;
  const int expected_score = 81;
  for (int solve_idx = 0; solve_idx < num_solves; solve_idx++) {
    EndgameArgs endgame_args = {0};
    endgame_args.thread_control = config_get_thread_control(config);
    endgame_args.game = game;
    endgame_args.plies = config_get_endgame_plies(config);
    endgame_args.tt_fraction_of_mem = 0.05;
    endgame_args.initial_small_move_arena_size =
        DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
    endgame_args.num_threads = 18;
    endgame_args.use_heuristics = true;
    endgame_args.num_top_moves = 1;
    endgame_args.incremental_movegen = true;
    endgame_args.seed = 42 + (uint64_t)solve_idx;
    if (endgame_ctx != NULL) {
      endgame_ctx_clear_transposition_table(endgame_ctx);
    }
    endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
    assert(error_stack_is_empty(error_stack));

    const PVLine *pv_line =
        endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
    if (pv_line->score != expected_score) {
      printf("solve %d of %d returned %d, expected %d\n", solve_idx + 1,
             num_solves, (int)pv_line->score, expected_score);
    }
    assert(pv_line->score == expected_score);
  }
  printf("%d eighteen-thread solves all returned %d\n", num_solves,
         expected_score);

  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The search's own line can stop short of the depth it solved. A node on the
// line whose window a transposition-table bound narrowed to its value takes
// its best move from a null-window probe that it does not re-search, and the
// probe's line ends at the first node it answers from the TT. Multi-threaded
// solves meet such bounds when a helper stores one, and the displayed line
// then showed a "|" partway through a line the solve had proven to the end of
// the game. This plants such a bound: it solves once, turns the line's entry
// bound_move_idx moves in into a lower bound at the same value, whose move is a
// pass, and solves again. The search's line now stops short, and the
// displayed line must still be searched to the end of the game.
static void assert_display_completes_short_pv(int plies,
                                              bool forced_pass_bypass,
                                              int bound_move_idx,
                                              bool incremental_movegen) {
  // From cross-tables annotated game 35333: the opponent is stuck with the J,
  // and the player on turn plays EEFL one tile at a time.
  const char *cgp =
      "cgp 2GRANTED5L/1XI5ABBOTCY/6FEG2WO1A/6EUOUAE2M/7O2D4/6OI2V1I2/"
      "1AN2MO3O1N2/CH1QUIRT1DuDS2/HIOI2I3T1T2/I2NAPE3R1A2/N3UR4Y1R2/"
      "G2WAI1Z7/4SLEEVEEn3/5L1P7/7STARKENS EEFL/J 419/498 1 -lex CSW21";
  Config *config = config_create_or_die("set -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);

  Game *game = config_get_game(config);
  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameCtx *endgame_ctx = NULL;
  TranspositionTable *tt = transposition_table_create(0.01);

  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = game;
  endgame_args.plies = plies;
  endgame_args.forced_pass_bypass = forced_pass_bypass;
  endgame_args.shared_tt = tt;
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = 1;
  endgame_args.use_heuristics = true;
  endgame_args.incremental_movegen = incremental_movegen;
  endgame_args.enable_pv_display = true;
  endgame_args.num_top_moves = 1;
  endgame_args.seed = 42;

  // 7A E(AN), pass, A6 E(ECHING), pass, A5 L(EECHING), pass, A4 F(LEECHING).
  const int line_length = 7;
  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  const PVLine solved_line = endgame_results_get_multi_pvs(endgame_results)[0];
  assert(solved_line.num_moves == line_length);
  assert(solved_line.negamax_depth == line_length);

  // The player on turn again, after its play and the opponent's pass, or two of
  // each.
  assert(bound_move_idx % 2 == 0);
  const int solving_player = game_get_player_on_turn_index(game);
  Game *line_game = game_duplicate(game);
  for (int move_idx = 0; move_idx < bound_move_idx; move_idx++) {
    Move move;
    small_move_to_move(&move, &solved_line.moves[move_idx],
                       game_get_board(line_game));
    play_move(&move, line_game, NULL);
  }
  const uint64_t node_key = zobrist_calculate_hash(
      tt->zobrist, game_get_board(line_game),
      player_get_rack(game_get_player(line_game, solving_player)),
      player_get_rack(game_get_player(line_game, 1 - solving_player)),
      /*their_turn=*/false, game_get_consecutive_scoreless_turns(line_game));
  game_destroy(line_game);
  const TTEntry line_entry = transposition_table_lookup(tt, node_key);
  assert(ttentry_valid(line_entry));
  SmallMove pass;
  small_move_set_as_pass(&pass);
  const TTEntry planted_bound = {
      .score = ttentry_score(line_entry),
      .flag_and_depth = (uint8_t)((TT_LOWER << 6) + ttentry_depth(line_entry)),
      .tiny_move = pass.tiny_move};
  transposition_table_store(tt, node_key, planted_bound);

  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  const PVLine *search_line =
      endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
  assert(search_line->score == solved_line.score);
  assert(search_line->negamax_depth < line_length);
  const PVLine *display_line = endgame_results_get_multi_pvs(endgame_results);
  assert(display_line->score == solved_line.score);
  assert(display_line->num_moves == line_length);
  assert(display_line->negamax_depth == line_length);
  for (int move_idx = 0; move_idx < line_length; move_idx++) {
    assert(display_line->moves[move_idx].tiny_move ==
           solved_line.moves[move_idx].tiny_move);
  }

  endgame_ctx_destroy(endgame_ctx);
  transposition_table_destroy(tt);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

static void test_display_completes_short_pv(void) {
  assert_display_completes_short_pv(10, /*forced_pass_bypass=*/false,
                                    /*bound_move_idx=*/2,
                                    /*incremental_movegen=*/false);
  // The search from partway down the line cannot derive its move lists from
  // lists the walk down the line never built.
  assert_display_completes_short_pv(10, /*forced_pass_bypass=*/false,
                                    /*bound_move_idx=*/2,
                                    /*incremental_movegen=*/true);
  // With the bypass, the opponent's passes are forced and spend no ply, so
  // four plies search the whole game. A bound two moves later cuts the line
  // after 7A E(AN), pass, A6 E(ECHING), pass, A5 L(EECHING): five moves, but
  // three plies, so the search from there has a ply left. Counting the passes
  // as plies would leave it none.
  assert_display_completes_short_pv(4, /*forced_pass_bypass=*/true,
                                    /*bound_move_idx=*/4,
                                    /*incremental_movegen=*/false);
  assert_display_completes_short_pv(4, /*forced_pass_bypass=*/true,
                                    /*bound_move_idx=*/4,
                                    /*incremental_movegen=*/true);
}

void test_solve_standard(void) {
  // A standard out-in-two endgame.
  test_single_endgame(
      "set -s1 score -s2 score -threads 6 -eplies 4",
      "cgp "
      "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20",
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, ERROR_STATUS_SUCCESS, 11, false,
      0);
  // The same value without the best-reply shortcuts.
  test_single_endgame(
      "set -s1 score -s2 score -threads 6 -eplies 4 -ebestreply false",
      "cgp "
      "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20",
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, ERROR_STATUS_SUCCESS, 11, false,
      0);
}

// Solve `cgp` single-threaded with the incremental move lists off or on, the
// best-reply shortcuts off or on and the static leaf playouts off or on (a
// separate solver per call, so a separate transposition table) and return the
// score and node count through the out-params.
static void solve_for_incremental_check(const char *cgp, bool incremental,
                                        bool best_reply_shortcuts,
                                        bool static_leaf_playouts,
                                        int32_t *score_out,
                                        uint64_t *nodes_out) {
  Config *config =
      config_create_or_die("set -s1 score -s2 score -threads 1 -eplies 5");
  load_and_exec_config_or_die(config, cgp);
  EndgameArgs args = {0};
  args.thread_control = config_get_thread_control(config);
  args.game = config_get_game(config);
  args.plies = config_get_endgame_plies(config);
  args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.incremental_movegen = incremental;
  args.disable_best_reply_shortcuts = !best_reply_shortcuts;
  args.static_leaf_playouts = static_leaf_playouts;
  args.num_top_moves = 1;
  args.seed = 42;
  EndgameCtx *ctx = NULL;
  EndgameResults *results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&ctx, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  *score_out = endgame_results_get_pvline(results, ENDGAME_RESULT_BEST)->score;
  *nodes_out = endgame_ctx_get_nodes_searched(ctx);
  endgame_ctx_destroy(ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// With the best-reply shortcuts on and off, the incremental move lists must be
// invisible to the search of `cgp`: the same score and, single-threaded, the
// same node count as scratch generation. (The shortcuts change the search
// order, and their tie-break could change a leaf value, but these positions'
// scores come out the same either way.) The same holds with the static leaf
// playouts, whose leaves the lists must rank as scratch generation does;
// their solves need not find the expected score, which the default playouts'
// leaf values give.
static void assert_incremental_movegen_identical(const char *cgp,
                                                 int32_t expected_score) {
  for (int variant_idx = 0; variant_idx < 4; variant_idx++) {
    const bool best_reply_shortcuts = variant_idx % 2 == 0;
    const bool static_leaf_playouts = variant_idx >= 2;
    int32_t scratch_score = 0;
    uint64_t scratch_nodes = 0;
    solve_for_incremental_check(cgp, false, best_reply_shortcuts,
                                static_leaf_playouts, &scratch_score,
                                &scratch_nodes);
    int32_t incremental_score = 0;
    uint64_t incremental_nodes = 0;
    solve_for_incremental_check(cgp, true, best_reply_shortcuts,
                                static_leaf_playouts, &incremental_score,
                                &incremental_nodes);
    assert(static_leaf_playouts || scratch_score == expected_score);
    assert(incremental_score == scratch_score);
    assert(incremental_nodes == scratch_nodes);
  }
}

void test_incremental_movegen_identical(void) {
  assert_incremental_movegen_identical(
      "cgp "
      "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20",
      11);

  // A stuck-tile position (JMZ against EIOS): the leaf playouts take the
  // stuck branch, whose full lists and the opponent's stuck fraction the
  // incremental lists then supply instead of scratch generation.
  assert_incremental_movegen_identical(
      "cgp "
      "11CLAG/9BRAAI1/11N3/11D3/10BOW2/10ERA2/6A3A1R2/C2WEDDInGS1P1I/"
      "U1VOX1O3T3N/RHO1E1PERILUNES/FEM1A1T3Y3O/1HINT1I7U/2TO2V2GEED1L/"
      "1AYU2ENTITLES1/QI1N3OAF1KEiR EIOS/JMZ 318/517 0 -lex CSW21",
      60);
}

void test_very_deep(void) {
  // This insane endgame requires 25 plies to solve. We end up winning by 1 pt.
  test_single_endgame(
      "set -s1 score -s2 score -threads 6 -eplies 25",
      "cgp "
      "14C/13QI/12FIE/10VEE1R/9KIT2G/8CIG1IDE/8UTA2AS/7ST1SYPh1/6JA5A1/"
      "5WOLD2BOBA/3PLOT1R1NU1EX/Y1VEIN1NOR1mOA1/UT1AT1N1L2FEH1/"
      "GUR2WIRER5/SNEEZED8 ADENOOO/AHIILMM 353/236 0 -lex CSW21;",
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, ERROR_STATUS_SUCCESS, -116, true,
      0);
}

void test_eldar_v_stick(void) {
  test_single_endgame(
      "set -s1 score -s2 score -threads 6 -eplies 3",
      "cgp "
      "4EXODE6/1DOFF1KERATIN1U/1OHO8YEN/1POOJA1B3MEWS/5SQUINTY2A/4RHINO1e3V/"
      "2B4C2R3E/GOAT1D1E2ZIN1d/1URACILS2E4/1PIG1S4T4/2L2R4T4/2L2A1GENII3/"
      "2A2T1L7/5E1A7/5D1M7 AEEIRUW/V 410/409 0 -lex CSW21;",
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, ERROR_STATUS_SUCCESS, 72, false,
      0);
}

void test_small_arena_realloc(void) {
  test_single_endgame(
      "set -s1 score -s2 score -threads 6 -eplies 4",
      "cgp "
      "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
      "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
      "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20",
      512, ERROR_STATUS_SUCCESS, 11, false, 0);
}

void test_endgame_interrupt(void) {
  test_single_endgame(
      "set -s1 score -s2 score -threads 1 -eplies 25 -etopk 10",
      "cgp "
      "4EXODE6/1DOFF1KERATIN1U/1OHO8YEN/1POOJA1B3MEWS/5SQUINTY2A/4RHINO1e3V/"
      "2B4C2R3E/GOAT1D1E2ZIN1d/1URACILS2E4/1PIG1S4T4/2L2R4T4/2L2A1GENII3/"
      "2A2T1L7/5E1A7/5D1M7 AEEIRUW/V 410/409 0 -lex CSW21;",
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, ERROR_STATUS_SUCCESS, 0, true, 3);
}

void test_kue(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -eplies 7 "
                                        "-ttfraction 0.5");
  load_and_exec_config_or_die(
      config, "cgp "
              "6MOO1VIRLS/1EJECTA6A1/2I2AEON4R1/2BAH6X1N1/2SLID4GIFTS/"
              "4DONG1OR1R1i/7HOURLY1Z/FE4DINT1A2Y/RECLINE2I1N3/"
              "EW1ATAP2E1G3/M10U3/D3PATOOTIE3/15/15/15 "
              "?AEEKSU/BEIQUVW 276/321 0 -lex NWL23;");

  EndgameCtx *endgame_ctx = NULL;
  Game *game = config_get_game(config);
  Timer timer;
  ctimer_start(&timer);

  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = game;
  endgame_args.plies = 7;
  endgame_args.tt_fraction_of_mem = 0.5;
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = 8;
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.incremental_movegen = true;
  endgame_args.num_top_moves = 10;
  endgame_args.per_ply_callback = print_pv_and_ranked_callback;
  endgame_args.per_ply_callback_data = &timer;
  endgame_args.seed = 42;

  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();

  StringBuilder *game_sb = string_builder_create();
  GameStringOptions *gso = game_string_options_create_default();
  string_builder_add_game(game, NULL, gso, NULL, game_sb);
  printf("\n%s\n", string_builder_peek(game_sb));
  string_builder_destroy(game_sb);
  game_string_options_destroy(gso);

  printf("Solving %d-ply endgame with %d threads, top %d moves, "
         "ttfraction=%.1f...\n",
         endgame_args.plies, endgame_args.num_threads,
         endgame_args.num_top_moves, endgame_args.tt_fraction_of_mem);
  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
  assert(error_stack_is_empty(error_stack));

  const PVLine *pv_line =
      endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
  assert(pv_line->score == 56);

  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// QI-relevant 2-lexicon endgame test.
// TWL98 vs CSW24 - TWL98 doesn't have QI, CSW24 does.
// Position from TWL98 vs CSW24 game (seed 1023).
// Player 1 (TWL98) has IQV - has Q and I but can't play QI in TWL98.
// CSW24 player on turn.
#define TWO_LEXICON_CGP                                                        \
  "cgp "                                                                       \
  "DOBIE2ARCSINES/1FANWORT4OX1/7O3FROM/7K3L3/6VEEJAY3/11MOA1/"                 \
  "7PIgWEEDS/5DUI3N2H/5ETUI4TI/3GUP7AL/13NY/4TItHONIA1G1/"                     \
  "7E5L1/4RECRATE2E1/7D1ANGORA BELSTUZ/IQV 373/426 0"

void test_2lex_endgame(dual_lexicon_mode_t mode, int expected_score) {
  Config *config = config_create_or_die(
      "set -l1 TWL98 -l2 CSW24 -wmp false -s1 score -s2 score"
      " -threads 1 -eplies 4");
  load_and_exec_config_or_die(config, TWO_LEXICON_CGP);

  EndgameCtx *solver = NULL;
  Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameResults *results = config_get_endgame_results(config);

  EndgameArgs args = {
      .thread_control = config_get_thread_control(config),
      .game = game,
      .plies = 3,
      .tt_fraction_of_mem = 0.05,
      .initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
      .num_threads = 1,
      .num_top_moves = 1,
      .use_heuristics = false,
      .per_ply_callback = NULL,
      .per_ply_callback_data = NULL,
      .dual_lexicon_mode = mode,
      .seed = 42,
  };

  endgame_solve(&solver, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  const PVLine *pv_line =
      endgame_results_get_pvline(results, ENDGAME_RESULT_BEST);
  assert(pv_line->score == expected_score);

  error_stack_destroy(error_stack);
  endgame_ctx_destroy(solver);
  config_destroy(config);
}

void test_2lex_ignorant(void) {
  test_2lex_endgame(DUAL_LEXICON_MODE_IGNORANT, 96);
}

void test_2lex_informed(void) {
  test_2lex_endgame(DUAL_LEXICON_MODE_INFORMED, 81);
}

// Pos 28 from the 2peg random suite (CSW24). After mover plays 4L (V)IA 19
// in scenario IS (mover drew I,S from bag): bag empty, opp has AIINOOU,
// mover has CDIOST?. The blank gives mover a DISCO(U)nT bingo at 1A through
// the existing U at row 1 col F, scoring 167 + 14 going-out bonus = +181
// value. Opp's only defence is 2B ONIO(N) 10 which creates an "IO" cross
// below 1B and BLOCKS DISCO(U)nT. Discovered while debugging the peg
// greedy d=0 evaluator: a tight -tlim that interrupts IDS in the middle
// of its depth-3 iteration was returning pass-pass at "status: finished"
// even though -plies 3 with adequate time gives the correct answer.
//
// The tests below verify both halves of the response at every search depth:
// (1) from mover's turn (after opp would pass), mover MUST find DISCO(U)nT
// (2) from opp's turn, opp MUST block and the PV ends in mover's bingo.

#define VIA_IS_OPP_TURN_CGP                                                    \
  "cgp 5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1VIA1/5N3L1E3/5G2VELDT2/5E3S5/"          \
  "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/3QUOIT1PINNER/"      \
  "4RENEGADE2P AIINOOU/CDIOST? 392/450 0 -lex CSW24"

#define VIA_IS_MOVER_TURN_CGP                                                  \
  "cgp 5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1VIA1/5N3L1E3/5G2VELDT2/5E3S5/"          \
  "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/3QUOIT1PINNER/"      \
  "4RENEGADE2P CDIOST?/AIINOOU 450/392 0 -lex CSW24"

void test_via_mover_must_bingo_every_depth(void) {
  // Mover (CDIOST?) on turn after VIA + (implicit opp pass). Bag empty.
  // Mover MUST play DISCO(U)nT 167 going out, value +181, at every depth.
  // The bingo terminates the game so depth-1 already suffices; depths 4-6
  // search the same tree but get pruned quickly when the leaf finds the
  // going-out bonus. Test plies 1..3 (deeper plies just confirm the same
  // answer at much higher wall-time cost).
  for (int plies = 1; plies <= 3; plies++) {
    char settings[128];
    (void)snprintf(settings, sizeof(settings),
                   "set -s1 score -s2 score -threads 6 -eplies %d "
                   "-ttfraction 0.05",
                   plies);
    test_single_endgame(settings, VIA_IS_MOVER_TURN_CGP,
                        DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
                        ERROR_STATUS_SUCCESS, 181, false, 0);
  }
}

// Cheap in-suite smoke for the VIA mover-must-bingo regression: a single 1-ply
// solve (1 thread, no PV display) of the mover-on-turn position. The going-out
// DISCO(U)nT bingo terminates the game at depth 1, so this is sub-second and
// safe for run_all; the full plies-1..3 sweep with display stays on-demand
// (viamover).
void test_via_mover_bingo_one_ply(void) {
  Config *config = config_create_or_die(
      "set -s1 score -s2 score -threads 1 -eplies 1 -ttfraction 0.05");
  load_and_exec_config_or_die(config, VIA_IS_MOVER_TURN_CGP);

  EndgameArgs args = {0};
  args.thread_control = config_get_thread_control(config);
  args.game = config_get_game(config);
  args.plies = config_get_endgame_plies(config);
  args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.num_top_moves = 1;
  args.seed = 42;

  EndgameResults *results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  EndgameCtx *ctx = NULL;
  endgame_solve(&ctx, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));

  const PVLine *pv = endgame_results_get_pvline(results, ENDGAME_RESULT_BEST);
  // The mover plays DISCO(U)nT going out, worth 181 with the bonus for playing
  // a rack of 7.
  // NOLINTNEXTLINE(misc-redundant-expression)
  const int bonus = RACK_SIZE == DEFAULT_RACK_SIZE ? DEFAULT_BINGO_BONUS : 0;
  assert(pv->score == 131 + bonus);
  assert(!small_move_is_pass(&pv->moves[0]));

  endgame_ctx_destroy(ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Stress test: post-VIA opp-on-turn position with many randomized short
// time cutoffs. Asserts that even when IDS is interrupted mid-iteration,
// the returned result is "reasonable" — concretely, opp's value must not
// exceed 0 (opp's optimal play LOSES spread in this position; if the
// solver reports opp gains spread, that's the depth-3 IDS glitch).
void test_via_interrupted_reasonable_under_time_pressure(void) {
  // Focus on short tlim (0.05s - 0.8s): bug fires reliably when IDS gets
  // interrupted before depth-3 or depth-4 fully resolves. Earlier sweep
  // with [0.3, 3.0] range hit the glitch ~35% of the time, mostly at the
  // bottom of the range. Tighter range here both repros more often and
  // keeps the test fast.
  const int N_ITERATIONS = 100;
  const double TLIM_MIN = 0.05;
  const double TLIM_MAX = 0.8;
  // Fixed seed for reproducibility across runs.
  uint64_t rng = 0xdeadbeefULL;
  int n_glitched = 0;
  int n_finished = 0;
  int n_interrupted_no_result = 0;
  for (int iter = 0; iter < N_ITERATIONS; iter++) {
    // xorshift for a deterministic pseudo-random tlim in [TLIM_MIN, TLIM_MAX].
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    double frac = (double)(rng & 0xFFFFFFU) / (double)(0x1000000);
    double tlim = TLIM_MIN + frac * (TLIM_MAX - TLIM_MIN);

    Config *config =
        config_create_or_die("set -s1 score -s2 score -threads 6 -eplies 25");
    load_and_exec_config_or_die(config, VIA_IS_OPP_TURN_CGP);

    EndgameCtx *endgame_ctx = NULL;
    Game *game = config_get_game(config);
    EndgameArgs endgame_args = {0};
    endgame_args.thread_control = config_get_thread_control(config);
    endgame_args.game = game;
    endgame_args.plies = 25;
    endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
    endgame_args.initial_small_move_arena_size =
        DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
    endgame_args.num_threads = 6;
    endgame_args.use_heuristics = true;
    endgame_args.forced_pass_bypass = true;
    endgame_args.incremental_movegen = true;
    endgame_args.enable_pv_display = true;
    endgame_args.num_top_moves = 1;
    endgame_args.seed = 42;
    endgame_args.soft_time_limit = tlim;
    endgame_args.hard_time_limit = tlim;
    endgame_args.external_deadline_ns =
        ctimer_monotonic_ns() + (int64_t)(tlim * 1.0e9);

    EndgameResults *endgame_results = config_get_endgame_results(config);
    ErrorStack *error_stack = error_stack_create();
    endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);

    if (!error_stack_is_empty(error_stack)) {
      n_interrupted_no_result++;
      printf("  iter %2d tlim=%.3fs: error during solve (acceptable)\n", iter,
             tlim);
      error_stack_reset(error_stack);
    } else {
      const PVLine *pv =
          endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
      int32_t value = pv->score;
      bool is_pass = small_move_is_pass(&pv->moves[0]);
      int depth =
          endgame_results_get_depth(endgame_results, ENDGAME_RESULT_BEST);
      bool glitched = (value > 0);
      if (glitched) {
        n_glitched++;
      }
      n_finished++;
      // Render the first PV move as a readable string.
      char move_str[64] = {0};
      if (is_pass) {
        (void)snprintf(move_str, sizeof(move_str), "pass");
      } else {
        Move first_move;
        small_move_to_move(&first_move, &pv->moves[0], game_get_board(game));
        StringBuilder *sb = string_builder_create();
        string_builder_add_move(sb, game_get_board(game), &first_move,
                                game_get_ld(game), true);
        (void)snprintf(move_str, sizeof(move_str), "%s",
                       string_builder_peek(sb));
        string_builder_destroy(sb);
      }
      printf("  iter %3d tlim=%.3fs depth=%d move=%-22s value=%+4d %s\n", iter,
             tlim, depth, move_str, value, glitched ? "*** GLITCHED ***" : "");
    }

    error_stack_destroy(error_stack);
    endgame_ctx_destroy(endgame_ctx);
    config_destroy(config);
  }
  printf("VIA-interrupt stress: %d iterations, %d finished, %d errored, "
         "%d glitched (value > 0)\n",
         N_ITERATIONS, n_finished, n_interrupted_no_result, n_glitched);
  // Opp's optimal play in this position LOSES spread (~ -78). Any
  // "finished" result reporting value > 0 is the depth-3 IDS glitch
  // (pass-pass returning value = +2). Tolerate 0 glitches.
  assert(n_glitched == 0);
}

void test_via_opp_must_block_every_depth(void) {
  // Opp (AIINOOU) on turn after mover played VIA. Bag empty, mover holds
  // CDIOST? with the DISCO(U)nT bingo threat at 1A through the U at 1F.
  // Opp's optimal play is 2B ONIO(N) 10 (or equivalent), which puts an O
  // at 2B forming "IO" below 1B and blocking the bingo column. Mover then
  // finds B7 STICc(A)DO 82 bingo instead (blank as c). Value from opp's
  // POV is -78, opp's first move scores 10 and is not pass. Test plies
  // 1..3 (deeper plies confirm the same answer at much higher cost).
  for (int plies = 1; plies <= 3; plies++) {
    char settings[128];
    (void)snprintf(settings, sizeof(settings),
                   "set -s1 score -s2 score -threads 6 -eplies %d "
                   "-ttfraction 0.05",
                   plies);
    test_single_endgame(settings, VIA_IS_OPP_TURN_CGP,
                        DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
                        ERROR_STATUS_SUCCESS, -78, false, 0);
  }
}

// before_search_callback tests
// ---------------------------------------------------------------------------

typedef struct BeforeSearchCaptured {
  int call_count;
  int initial_move_count;
  int initial_spread;
  int solving_player;
  // sortedness check across all received moves: are they in descending static
  // estimate order at the moment the callback fires?
  bool sorted_desc_by_estimate;
} BeforeSearchCaptured;

static void capture_before_search_cb(const Game *game,
                                     const SmallMove *initial_moves,
                                     int initial_move_count, int initial_spread,
                                     int solving_player, void *user_data) {
  (void)game;
  BeforeSearchCaptured *c = (BeforeSearchCaptured *)user_data;
  c->call_count++;
  c->initial_move_count = initial_move_count;
  c->initial_spread = initial_spread;
  c->solving_player = solving_player;
  c->sorted_desc_by_estimate = true;
  for (int i = 1; i < initial_move_count; i++) {
    if (small_move_get_estimated_value(&initial_moves[i]) >
        small_move_get_estimated_value(&initial_moves[i - 1])) {
      c->sorted_desc_by_estimate = false;
      break;
    }
  }
}

// Asserts the new before_search_callback fires exactly once per solve, with
// initial_move_count > 0, sorted descending by estimated_value, and that the
// polled progress atomics show root_moves_total == initial_move_count and
// root_moves_completed == 0 immediately at callback time (so a UI polling
// the atomics can render a coherent d=0 leaderboard from the same snapshot
// the callback delivered).
static atomic_int g_atomic_check_state_total;
static atomic_int g_atomic_check_state_completed;
static atomic_int g_atomic_check_state_depth;
static EndgameCtx **g_atomic_check_ctx_pp;

static void capture_and_poll_before_search_cb(
    const Game *game, const SmallMove *initial_moves, int initial_move_count,
    int initial_spread, int solving_player, void *user_data) {
  capture_before_search_cb(game, initial_moves, initial_move_count,
                           initial_spread, solving_player, user_data);
  // Poll the public progress atomics from inside the callback so we can
  // assert UI-visible state agrees with the callback args at the same
  // moment in time.
  int cur_depth = 0;
  int done = 0;
  int total = 0;
  int dummy_a = 0;
  int dummy_b = 0;
  endgame_ctx_get_progress(*g_atomic_check_ctx_pp, &cur_depth, &done, &total,
                           &dummy_a, &dummy_b);
  atomic_store(&g_atomic_check_state_depth, cur_depth);
  atomic_store(&g_atomic_check_state_completed, done);
  atomic_store(&g_atomic_check_state_total, total);
}

void test_before_search_callback(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score");
  load_and_exec_config_or_die(
      config, "cgp 9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/"
              "8WE2OBI/6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/"
              "FIVE1E5IT1C/5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 "
              "-lex NWL20");

  EndgameCtx *ctx = NULL;
  BeforeSearchCaptured captured = {0};
  atomic_store(&g_atomic_check_state_total, -1);
  atomic_store(&g_atomic_check_state_completed, -1);
  atomic_store(&g_atomic_check_state_depth, -1);
  g_atomic_check_ctx_pp = &ctx;

  EndgameArgs args = {0};
  args.thread_control = config_get_thread_control(config);
  args.game = config_get_game(config);
  args.plies = 3;
  args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 4;
  args.num_top_moves = 1;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.enable_pv_display = true;
  args.seed = 42;
  args.before_search_callback = capture_and_poll_before_search_cb;
  args.before_search_callback_data = &captured;

  EndgameResults *results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&ctx, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));

  assert(captured.call_count == 1);
  assert(captured.initial_move_count > 0);
  assert(captured.solving_player == 0);
  // The callback contract is about sortedness and counts, not move identity:
  // PASS (tiny_move == 0) is a legal root move and qsort has no tie-breaker,
  // so it may legitimately land at slot 0 — don't assert against it.
  assert(captured.sorted_desc_by_estimate);

  // Polled atomics seen from inside the callback must match the callback's
  // own view of the candidate count, with no prior depth started.
  const int polled_total = atomic_load(&g_atomic_check_state_total);
  const int polled_completed = atomic_load(&g_atomic_check_state_completed);
  const int polled_depth = atomic_load(&g_atomic_check_state_depth);
  assert(polled_total == captured.initial_move_count);
  assert(polled_completed == 0);
  assert(polled_depth == 0);

  endgame_ctx_destroy(ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// ---------------------------------------------------------------------------
// On-demand: streaming-progress test
// ---------------------------------------------------------------------------

// Two streaming modes for the on-demand demo. Both share the same
// reader/printer thread; the difference is which signal source the
// reader includes in each frame.
typedef enum {
  // Poll the ply2 atomics that are already exposed by
  // endgame_ctx_get_progress. Adds intra-root sub-progress for the
  // first root move's children.
  STREAM_MODE_POLL_PLY2,
  // Use the per_root_move_callback to track the last root completed.
  // Gives per-root resolution across the whole top level, so the
  // reader can describe live root-by-root completions.
  STREAM_MODE_CALLBACK_PER_ROOT,
} StreamMode;

// Shared state between the main solver thread and the reader/printer thread.
// All cross-thread fields are either atomic_* or guarded by `mutex`.
typedef struct ProgressStream {
  EndgameCtx **ctx_pp;        // populated by endgame_solve when it creates ctx
  StreamMode mode;            // selects which signal the reader prints
  cpthread_mutex_t mutex;     // guards the snapshot fields below
  bool seen_initial;          // before_search_callback has fired
  int last_completed_depth;   // most recent per_ply_callback's depth (0 = none)
  int32_t last_completed_val; // and value
  int initial_move_count;     // from before_search_callback
  // Per-root callback snapshot (mode == STREAM_MODE_CALLBACK_PER_ROOT)
  int last_root_depth;
  int last_root_idx;
  int32_t last_root_value;
  uint64_t last_root_tiny;
  int per_root_calls;
  int64_t solve_start_ns;
  atomic_int should_stop;   // main thread sets to 1 when endgame_solve returns
  int frames_printed;       // bumped by the reader; used so we can verify
                            // the test actually streamed something
  int live_pv_change_count; // distinct live PVs the reader observed
  int live_top_k_change_count; // distinct top-K snapshots observed
  uint64_t last_topk_hash;     // hash of last top-K snapshot seen
} ProgressStream;

static void stream_before_search_cb(const Game *game,
                                    const SmallMove *initial_moves,
                                    int initial_move_count, int initial_spread,
                                    int solving_player, void *user_data) {
  (void)game;
  (void)initial_moves;
  (void)initial_spread;
  (void)solving_player;
  ProgressStream *s = (ProgressStream *)user_data;
  cpthread_mutex_lock(&s->mutex);
  s->seen_initial = true;
  s->initial_move_count = initial_move_count;
  // Start the elapsed-time clock here. Per-iteration setup before this
  // point (TT memset, KWG pruning, worker pool spinup) is bookkeeping
  // the user doesn't care about; only "time spent on actual estimates
  // and search" is interesting to display.
  s->solve_start_ns = ctimer_monotonic_ns();
  cpthread_mutex_unlock(&s->mutex);
}

static void stream_per_ply_cb(int depth, int32_t value,
                              const struct PVLine *pv_line,
                              const struct Game *game,
                              const struct PVLine *ranked_pvs,
                              int num_ranked_pvs, void *user_data) {
  (void)pv_line;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  ProgressStream *s = (ProgressStream *)user_data;
  cpthread_mutex_lock(&s->mutex);
  s->last_completed_depth = depth;
  s->last_completed_val = value;
  cpthread_mutex_unlock(&s->mutex);
}

static void stream_per_root_cb(int depth, int root_index,
                               const struct SmallMove *move, int32_t value,
                               void *user_data) {
  ProgressStream *s = (ProgressStream *)user_data;
  cpthread_mutex_lock(&s->mutex);
  s->last_root_depth = depth;
  s->last_root_idx = root_index;
  s->last_root_value = value;
  s->last_root_tiny = move->tiny_move;
  s->per_root_calls++;
  cpthread_mutex_unlock(&s->mutex);
}

static void *stream_reader_thread(void *arg) {
  ProgressStream *s = (ProgressStream *)arg;
  uint64_t prev_nodes = 0;
  int64_t prev_nodes_ns = 0;
  // Track how often the live PV's content actually changes between
  // poll frames (not just the seqlock seq, the displayed bytes).
  uint64_t last_pv_hash = 0;
  int live_pv_change_count = 0;
  while (!atomic_load(&s->should_stop)) {
    const EndgameCtx *ctx = *s->ctx_pp;
    cpthread_mutex_lock(&s->mutex);
    const bool seen_initial = s->seen_initial;
    const int last_depth = s->last_completed_depth;
    const int32_t last_val = s->last_completed_val;
    const int initial_count = s->initial_move_count;
    const int last_root_depth = s->last_root_depth;
    const int last_root_idx = s->last_root_idx;
    const int32_t last_root_value = s->last_root_value;
    const uint64_t last_root_tiny = s->last_root_tiny;
    const int per_root_calls = s->per_root_calls;
    const int64_t solve_start_ns = s->solve_start_ns;
    cpthread_mutex_unlock(&s->mutex);

    int cur_depth = 0;
    int done = 0;
    int total = 0;
    int ply2_done = 0;
    int ply2_total = 0;
    uint64_t nodes = 0;
    uint64_t line[MAX_SEARCH_DEPTH];
    int line_len = 0;
    uint64_t live_pv[MAX_SEARCH_DEPTH];
    int live_pv_len = 0;
    int32_t live_pv_value = 0;
    EndgameLivePvSnapshot live_top_k[10] = {0};
    int live_top_k_n = 0;
    if (ctx != NULL) {
      endgame_ctx_get_progress(ctx, &cur_depth, &done, &total, &ply2_done,
                               &ply2_total);
    }
    // The worker-array accessors (nodes/current-line/live-PV/top-K) read
    // ctx->workers, which endgame_solve's prepare_workers may free and rebuild
    // when the lexicon changes between solves. Only poll them once this solve's
    // before_search_callback has fired (seen_initial) — by then prepare_workers
    // has finished and the pool is stable for the duration of the search. This
    // mirrors the contract that the accessors are valid only during an active
    // solve.
    if (ctx != NULL && seen_initial) {
      nodes = endgame_ctx_get_nodes_searched(ctx);
      line_len = endgame_ctx_get_current_line(ctx, 0, line, MAX_SEARCH_DEPTH);
      live_pv_len = endgame_ctx_get_live_pv(ctx, 0, live_pv, MAX_SEARCH_DEPTH,
                                            &live_pv_value);
      live_top_k_n = endgame_ctx_get_live_top_k_pvs(ctx, 0, live_top_k, 10);
    }
    // Hash the live PV (length + moves + value) so we can count the
    // number of distinct snapshots seen by the reader. This isn't the
    // engine-side update count — it's "how often a polling display
    // would observe a change."
    uint64_t pv_hash = (uint64_t)live_pv_len * 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < live_pv_len; i++) {
      pv_hash ^=
          live_pv[i] + 0x9E3779B97F4A7C15ULL + (pv_hash << 6) + (pv_hash >> 2);
    }
    pv_hash ^= (uint64_t)(uint32_t)live_pv_value;
    if (pv_hash != last_pv_hash) {
      live_pv_change_count++;
      last_pv_hash = pv_hash;
      s->live_pv_change_count = live_pv_change_count;
    }
    // Hash the multi-PV top-K snapshot (length + each entry's
    // root_tiny + value + continuation) to count how often the
    // observable leaderboard changes between polls.
    uint64_t topk_hash = (uint64_t)live_top_k_n * 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < live_top_k_n; i++) {
      topk_hash ^=
          live_top_k[i].root_tiny + (topk_hash << 6) + (topk_hash >> 2);
      topk_hash ^= (uint64_t)(uint32_t)live_top_k[i].value;
      for (int j = 0; j < live_top_k[i].continuation_len; j++) {
        topk_hash ^= live_top_k[i].continuation_tiny[j] + (topk_hash << 6) +
                     (topk_hash >> 2);
      }
    }
    if (topk_hash != s->last_topk_hash) {
      s->live_top_k_change_count++;
      s->last_topk_hash = topk_hash;
    }
    const int64_t now_ns = ctimer_monotonic_ns();
    double knodes_per_sec = 0.0;
    if (prev_nodes_ns > 0 && now_ns > prev_nodes_ns && nodes >= prev_nodes) {
      knodes_per_sec = (double)(nodes - prev_nodes) /
                       ((double)(now_ns - prev_nodes_ns) / 1.0e6);
    }
    prev_nodes = nodes;
    prev_nodes_ns = now_ns;

    // Common prefix: timing + d=0 status + last completed depth + root
    // counter. Mode-specific suffix appended below.  Pre-d=0 frames have
    // no meaningful elapsed value (the timer is started by the d=0
    // callback to exclude setup overhead like TT allocation).
    char prefix[160];
    if (!seen_initial) {
      (void)snprintf(prefix, sizeof(prefix),
                     "  [    --ms] (waiting for d=0 callback)");
    } else {
      const double elapsed_ms = (double)(now_ns - solve_start_ns) / 1.0e6;
      if (last_depth == 0) {
        (void)snprintf(
            prefix, sizeof(prefix),
            "  [%6.0fms] d=0 published (n=%d) cur_depth=%d searching %d/%d",
            elapsed_ms, initial_count, cur_depth, done, total);
      } else {
        (void)snprintf(prefix, sizeof(prefix),
                       "  [%6.0fms] last_completed=d%d val=%d "
                       "cur_depth=%d searching %d/%d",
                       elapsed_ms, last_depth, last_val, cur_depth, done,
                       total);
      }
    }

    // Format the live current-line as comma-separated tiny_moves.
    char line_str[256];
    int written = 0;
    written += snprintf(line_str + written, sizeof(line_str) - written, "[");
    for (int i = 0; i < line_len && written < (int)sizeof(line_str) - 32; i++) {
      written +=
          snprintf(line_str + written, sizeof(line_str) - written, "%s0x%llx",
                   i == 0 ? "" : ",", (unsigned long long)line[i]);
    }
    (void)snprintf(line_str + written, sizeof(line_str) - written, "]");

    // Always-on signals appended to every frame: nodes/sec (smoothed
    // across the last poll interval) and the live current-line snapshot
    // from worker thread 0. Either alone is enough to prove the engine
    // is alive during a long single-root subtree where no other signal
    // updates.
    char pv_str[256];
    int pv_written = 0;
    pv_written +=
        snprintf(pv_str + pv_written, sizeof(pv_str) - pv_written, "[");
    for (int i = 0; i < live_pv_len && pv_written < (int)sizeof(pv_str) - 32;
         i++) {
      pv_written +=
          snprintf(pv_str + pv_written, sizeof(pv_str) - pv_written, "%s0x%llx",
                   i == 0 ? "" : ",", (unsigned long long)live_pv[i]);
    }
    (void)snprintf(pv_str + pv_written, sizeof(pv_str) - pv_written, "]");

    // Compact "top-K" tail: show first-move tiny + value for each slot,
    // then "+continuation_len" for the longest continuation. Reader
    // verifies the leaderboard fills in as roots complete.
    char topk_str[128];
    int topk_written = 0;
    topk_written +=
        snprintf(topk_str + topk_written, sizeof(topk_str) - topk_written,
                 "%d{", live_top_k_n);
    for (int i = 0;
         i < live_top_k_n && topk_written < (int)sizeof(topk_str) - 32; i++) {
      topk_written +=
          snprintf(topk_str + topk_written, sizeof(topk_str) - topk_written,
                   "%s0x%llx=%d+%d", i == 0 ? "" : ",",
                   (unsigned long long)live_top_k[i].root_tiny,
                   live_top_k[i].value, live_top_k[i].continuation_len);
    }
    (void)snprintf(topk_str + topk_written, sizeof(topk_str) - topk_written,
                   "}");

    if (s->mode == STREAM_MODE_POLL_PLY2) {
      printf("%s | ply2 %d/%d | %.0fk nps | t0_line %s | "
             "live_pv val=%d %s | top_k %s\n",
             prefix, ply2_done, ply2_total, knodes_per_sec, line_str,
             live_pv_value, pv_str, topk_str);
    } else {
      if (per_root_calls == 0) {
        printf("%s | per_root: 0 calls | %.0fk nps | t0_line %s | "
               "live_pv val=%d %s | top_k %s\n",
               prefix, knodes_per_sec, line_str, live_pv_value, pv_str,
               topk_str);
      } else {
        printf("%s | per_root: %d calls, last d%d idx=%d val=%d tiny=0x%llx | "
               "%.0fk nps | t0_line %s | live_pv val=%d %s | top_k %s\n",
               prefix, per_root_calls, last_root_depth, last_root_idx,
               last_root_value, (unsigned long long)last_root_tiny,
               knodes_per_sec, line_str, live_pv_value, pv_str, topk_str);
      }
    }
    (void)fflush(stdout);
    s->frames_printed++;
    ctime_nap(0.016); // ~60fps
  }
  return NULL;
}

void test_endgame_progress_stream(void) {
  // Hand-picked positions tuned so each solve runs for ~1-3 seconds with
  // multiple completed depths visible in the stream.  Don't crank
  // eplies higher: deep searches on a wide root (n>500) blow past 30s
  // per iteration and the test stops being useful as a demo.
  static const struct {
    const char *cgp;
    const char *lex;
    int eplies;
  } positions[] = {
      // Tight 7-tile endgame, ~60-100 root moves, completes through d=5
      // quickly enough to show many depth transitions in the stream.
      {"9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
       "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
       "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0",
       "NWL20", 6},
      // Stuck-tile (Z) position, asymmetric racks, slower per-ply.
      {"GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/"
       "1E4N3c1BOK/1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/"
       "1MOTIVATE1T1S2/1S2N5S4/3PERJURY5/15/15/15 FV/AADIZ 442/388 0",
       "CSW21", 5},
  };
  static const int npos = (int)(sizeof(positions) / sizeof(positions[0]));
  static const StreamMode modes[] = {STREAM_MODE_POLL_PLY2,
                                     STREAM_MODE_CALLBACK_PER_ROOT};
  static const int nmodes = (int)(sizeof(modes) / sizeof(modes[0]));
  static const char *mode_labels[] = {"poll_ply2", "callback_per_root"};

  // Use system time as the RNG seed only for choosing thread counts.
  // (Position and mode are cycled deterministically so the test always
  // exercises every combination.)
  XoshiroPRNG *prng = prng_create((uint64_t)ctime_get_current_time());

  // Allocate the EndgameCtx (and its transposition table) once, outside
  // the iteration loop. Subsequent iterations reuse it, so the
  // ~200ms one-off TT memset doesn't get counted into per-iteration
  // streaming output. The elapsed-time clock in each iteration is
  // started by stream_before_search_cb, so even the first iteration's
  // streaming numbers exclude setup overhead.
  EndgameCtx *ctx = NULL;
  {
    // Warmup: one quick solve with eplies=1 to force ctx + TT allocation.
    // Its stream output is suppressed (no reader thread); we just care
    // about getting the TT on the heap.
    Config *warmup_config = config_create_or_die("set -s1 score -s2 score");
    char warmup_cmd[1024];
    (void)snprintf(warmup_cmd, sizeof(warmup_cmd), "cgp %s -lex %s",
                   positions[0].cgp, positions[0].lex);
    load_and_exec_config_or_die(warmup_config, warmup_cmd);
    EndgameArgs warmup_args = {0};
    warmup_args.thread_control = config_get_thread_control(warmup_config);
    warmup_args.game = config_get_game(warmup_config);
    warmup_args.plies = 1;
    warmup_args.tt_fraction_of_mem =
        config_get_tt_fraction_of_mem(warmup_config);
    warmup_args.initial_small_move_arena_size =
        DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
    warmup_args.num_threads = 1;
    warmup_args.num_top_moves = 1;
    warmup_args.use_heuristics = true;
    warmup_args.forced_pass_bypass = true;
    warmup_args.incremental_movegen = true;
    warmup_args.enable_pv_display = true;
    warmup_args.seed = 1;
    EndgameResults *warmup_results = config_get_endgame_results(warmup_config);
    ErrorStack *warmup_err = error_stack_create();
    endgame_solve(&ctx, &warmup_args, warmup_results, warmup_err);
    assert(error_stack_is_empty(warmup_err));
    error_stack_destroy(warmup_err);
    config_destroy(warmup_config);
    printf("(warmup complete; TT pre-allocated)\n");
  }

  const int total_iterations = npos * nmodes;
  int iter = 0;
  for (int pos_idx = 0; pos_idx < npos; pos_idx++) {
    for (int mode_idx = 0; mode_idx < nmodes; mode_idx++) {
      iter++;
      const int threads = 2 + (int)prng_get_random_number(prng, 5); // 2..6
      const StreamMode mode = modes[mode_idx];

      Config *config = config_create_or_die("set -s1 score -s2 score");
      char cmd[1024];
      (void)snprintf(cmd, sizeof(cmd), "cgp %s -lex %s", positions[pos_idx].cgp,
                     positions[pos_idx].lex);
      load_and_exec_config_or_die(config, cmd);

      printf(
          "\n=== iter %d/%d: pos=%d mode=%s threads=%d plies=%d lex=%s ===\n",
          iter, total_iterations, pos_idx, mode_labels[mode_idx], threads,
          positions[pos_idx].eplies, positions[pos_idx].lex);

      ProgressStream stream = {0};
      cpthread_mutex_init(&stream.mutex);
      atomic_store(&stream.should_stop, 0);
      stream.ctx_pp = &ctx;
      stream.mode = mode;
      // solve_start_ns will be filled in by stream_before_search_cb.

      EndgameArgs args = {0};
      args.thread_control = config_get_thread_control(config);
      args.game = config_get_game(config);
      args.plies = positions[pos_idx].eplies;
      args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
      args.initial_small_move_arena_size =
          DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
      args.num_threads = threads;
      args.num_top_moves = 5;
      args.use_heuristics = true;
      args.forced_pass_bypass = true;
      args.incremental_movegen = true;
      args.enable_pv_display = true;
      args.seed = 42;
      args.before_search_callback = stream_before_search_cb;
      args.before_search_callback_data = &stream;
      args.per_ply_callback = stream_per_ply_cb;
      args.per_ply_callback_data = &stream;
      // Only install the per-root callback when the mode actually wants it,
      // so each mode runs with only its own signal active and the comparison
      // is honest.
      if (mode == STREAM_MODE_CALLBACK_PER_ROOT) {
        args.per_root_move_callback = stream_per_root_cb;
        args.per_root_move_callback_data = &stream;
      }

      // Clear the TT before each timed iteration so each one searches
      // from a cold cache. This costs a 2GB memset (~200ms) on this
      // host but happens BEFORE the reader thread is spawned and before
      // the timer is started by the d=0 callback, so it isn't counted
      // in any displayed elapsed time.
      endgame_ctx_clear_transposition_table(ctx);

      cpthread_t reader;
      cpthread_create(&reader, stream_reader_thread, &stream);

      EndgameResults *results = config_get_endgame_results(config);
      ErrorStack *error_stack = error_stack_create();
      endgame_solve(&ctx, &args, results, error_stack);
      assert(error_stack_is_empty(error_stack));

      atomic_store(&stream.should_stop, 1);
      cpthread_join(reader);

      printf("  [done] frames_printed=%d final_completed_depth=%d "
             "per_root_calls=%d live_pv_changes=%d "
             "live_top_k_changes=%d\n",
             stream.frames_printed, stream.last_completed_depth,
             stream.per_root_calls, stream.live_pv_change_count,
             stream.live_top_k_change_count);
      assert(stream.frames_printed > 0);
      assert(stream.seen_initial);
      if (mode == STREAM_MODE_CALLBACK_PER_ROOT) {
        // Should fire at least once per completed depth.
        assert(stream.per_root_calls >= stream.last_completed_depth);
      }

      error_stack_destroy(error_stack);
      config_destroy(config);
    }
  }
  endgame_ctx_destroy(ctx);
  prng_destroy(prng);
}

// An actual historical move can be much worse than the best root. Its value
// must remain exact even when top-1 searches use an outer aspiration window.
static void test_root_pvs_actual_pass(void) {
  Config *config = config_create_or_die("set -lex CSW24 -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 2ABERRaNT4G/5HE6FE/5OS5CUR/5DI5OMA/1HARPIST4WEN/"
              "5ET2Q3TI/6E1VIVO2A/4JUDY2ABOIL/4I2ERASERS1/1DOWLY8M/"
              "4TaLEGGIO2I/7Z6C/7I3PUNK/7NONTONAL/7E2AX2E AD/EFU 467/497 0");
  Game *game = config_get_game(config);
  Move pass_move;
  move_set_as_pass(&pass_move);
  EndgameArgs args = {
      .game = game,
      .thread_control = config_get_thread_control(config),
      .plies = 10,
      .tt_fraction_of_mem = 0.0001,
      .initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
      .num_threads = 1,
      .num_top_moves = 1,
      .use_heuristics = true,
      .forced_pass_bypass = true,
      .seed = 42,
  };
  EndgameResults *results = endgame_results_create();
  EndgameCtx *solver = NULL;
  ErrorStack *errors = error_stack_create();
  endgame_solve(&solver, &args, results, errors);
  assert(error_stack_is_empty(errors));
  const int32_t best_value =
      endgame_results_get_value(results, ENDGAME_RESULT_BEST);
  args.actual_move = &pass_move;
  endgame_solve(&solver, &args, results, errors);
  assert(error_stack_is_empty(errors));
  assert(endgame_results_get_actual_move_found(results));
  assert(endgame_results_get_value(results, ENDGAME_RESULT_BEST) == best_value);
  const int32_t pass_value =
      endgame_results_get_value(results, ENDGAME_RESULT_ACTUAL);
  assert(pass_value < best_value);
  // Independent child solve: after our pass the opponent owns the move, so
  // negate its net spread change to obtain the exact value of our pass.
  play_move(&pass_move, game, NULL);
  args.actual_move = NULL;
  args.plies--;
  endgame_ctx_destroy(solver);
  solver = NULL;
  endgame_solve(&solver, &args, results, errors);
  assert(error_stack_is_empty(errors));
  assert(pass_value ==
         -endgame_results_get_value(results, ENDGAME_RESULT_BEST));
  endgame_ctx_destroy(solver);
  endgame_results_destroy(results);
  error_stack_destroy(errors);
  config_destroy(config);
}

// A root move's value must be exact whatever the thread count. Threads shared
// an outer window around the best value, which left a worse move with only a
// bound: this pass came out as -6.
static void test_threaded_root_values(void) {
  Config *config = config_create_or_die("set -lex CSW21 -threads 1");
  load_and_exec_config_or_die(
      config, "cgp J6DENCH3/E8U5/R3B4R5/BRAVI2PUDDING1/OE2O4I5/AN2l1C2E5/"
              "1D2O1O1AR5/1ZO1G1QIS6/GIF1YOU1T6/AN3XI1E6/LAT1WO2R6/"
              "L1O4NIEVEFUL/AWK5A6/NYE2PEASAnT3/TERMLIES7 HIMT/EST 480/526 0");
  Move pass_move;
  move_set_as_pass(&pass_move);
  EndgameArgs args = {
      .game = config_get_game(config),
      .thread_control = config_get_thread_control(config),
      .plies = MAX_SEARCH_DEPTH,
      .tt_fraction_of_mem = 0.0001,
      .initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
      .num_top_moves = 1,
      .use_heuristics = true,
      .forced_pass_bypass = true,
      .seed = 42,
      .actual_move = &pass_move,
  };
  EndgameResults *results = endgame_results_create();
  ErrorStack *error_stack = error_stack_create();
  // Whether the threads hit the fault varied, so they solve it several times.
  for (int solve_idx = 0; solve_idx < THREADED_ROOT_VALUE_SOLVES; solve_idx++) {
    args.num_threads = solve_idx == 0 ? 1 : 4;
    EndgameCtx *ctx = NULL;
    endgame_solve(&ctx, &args, results, error_stack);
    assert(error_stack_is_empty(error_stack));
    assert(endgame_results_get_value(results, ENDGAME_RESULT_BEST) == 32);
    assert(endgame_results_get_actual_move_found(results));
    assert(endgame_results_get_value(results, ENDGAME_RESULT_ACTUAL) == -41);
    endgame_ctx_destroy(ctx);
  }
  error_stack_destroy(error_stack);
  endgame_results_destroy(results);
  config_destroy(config);
}

typedef struct StopAfterDepth {
  ThreadControl *thread_control;
  int depth;
} StopAfterDepth;

// Interrupts the solve once iterative deepening completes stop->depth.
static void stop_after_depth_callback(int depth, int32_t value,
                                      const PVLine *pv_line, const Game *game,
                                      const PVLine *ranked_pvs,
                                      int num_ranked_pvs, void *user_data) {
  (void)value;
  (void)pv_line;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  const StopAfterDepth *stop = (const StopAfterDepth *)user_data;
  if (depth >= stop->depth) {
    thread_control_set_status(stop->thread_control,
                              THREAD_CONTROL_STATUS_USER_INTERRUPT);
  }
}

// Whether the line's first move is the one written "15A TOR(E)". Unlike its
// tiny_move code, that is the same at every RACK_SIZE.
static bool pvline_starts_with(const PVLine *pv, const Game *game,
                               const char *expected_move) {
  const Board *board = game_get_board(game);
  Move move;
  small_move_to_move(&move, &pv->moves[0], board);
  StringBuilder *sb = string_builder_create();
  string_builder_add_move(sb, board, &move, game_get_ld(game),
                          /*add_score=*/false);
  const bool is_expected =
      strings_equal(string_builder_peek(sb), expected_move);
  string_builder_destroy(sb);
  return is_expected;
}

// A time-limited solve requests MAX_SEARCH_DEPTH plies and lets the clock stop
// iterative deepening, so its leaves sit far above the requested depth. They
// must still play out to the end of the game, valuing a play that goes out at
// its score plus twice the opponent's rack. When the leaf playout was capped at
// MAX_SEARCH_DEPTH + 1 - plies moves (one), this position's 2-ply answer was a
// move worth -7; three moves are worth +21 (exact values from full-depth
// solves). The solve here stops after depth 2 through the per-ply callback
// instead of a clock, so it is deterministic.
static void test_time_limited_leaf_playout(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -threads 1");
  load_and_exec_config_or_die(
      config, "cgp "
              "W5JOE3V2/O5AMNIONIC1/WRiNKLY5B2/S6QUELLS2/10A4/5fATIGUE1UT/"
              "4POZ3R2NA/3CEBOID1E2GI/3A6A2IT/3P6T2R1/3R6EH1D1/3O7UGS1/"
              "3A7MA2/3T2LIEF1FE2/3E1HINDERS3 INOORTY/ADEEVX 372/532 0 "
              "-lex CSW21;");
  Game *game = config_get_game(config);
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  StopAfterDepth stop = {.thread_control = thread_control, .depth = 2};

  EndgameArgs args = {0};
  args.thread_control = thread_control;
  args.game = game;
  args.plies = MAX_SEARCH_DEPTH;
  // Small enough that every desktop build gets the minimum table size.
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.use_heuristics = true;
  args.num_top_moves = 1;
  args.incremental_movegen = true;
  args.per_ply_callback = stop_after_depth_callback;
  args.per_ply_callback_data = &stop;
  args.seed = 42;

  EndgameCtx *endgame_ctx = NULL;
  EndgameResults *results = endgame_results_create();
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&endgame_ctx, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(endgame_results_get_depth(results, ENDGAME_RESULT_BEST) == 2);

  const PVLine *pv = endgame_results_get_pvline(results, ENDGAME_RESULT_BEST);
  assert(pv->num_moves >= 1);
  // The three moves worth +21. The capped playout chose G5 R(AZO)O, worth -7.
  assert(pvline_starts_with(pv, game, "15A TOR(E)") ||
         pvline_starts_with(pv, game, "J9 TIRO") ||
         pvline_starts_with(pv, game, "15A ROT(E)"));

  endgame_ctx_destroy(endgame_ctx);
  endgame_results_destroy(results);
  error_stack_destroy(error_stack);
  thread_control_destroy(thread_control);
  config_destroy(config);
}

// With the bypass, the stuck opponent's passes spend no ply, so depth 2 here
// searches two of the solving player's moves, and a time-limited solve can
// stop after depth 1. Depth 1's leaves have the opponent on turn. When their
// capped playout's one move was the pass, a leaf was worth the solving
// player's move less twice the tiles it kept, and depth 1 chose 11C S(P)ORTED,
// worth 59, which keeps one tile to go out with. Played out in full, the
// leaves find 12M (D)R(Y), worth 89, as much as any move, which scores turn
// after turn while the opponent holds the Q (exact values from full solves).
static void test_stuck_depth_one_leaf_playout(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -threads 1");
  load_and_exec_config_or_die(
      config, "cgp "
              "7J6A/5BLERT4G/2ODEA1U6N/2FOG2XU1V3A/W2POUF3I3M/H4V1EONS2ZE/"
              "E3NEBEK1I2O1/L2G1A1LACEY1AN/pUERILE3I1D1I/SHRI3TINNIEST/"
              "3P6g1O1R/3T8D1Y/12A2/10CORM1/11WAIT ADEORST/Q 421/345 0 "
              "-lex CSW21;");
  Game *game = config_get_game(config);
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  StopAfterDepth stop = {.thread_control = thread_control, .depth = 1};

  EndgameArgs args = {0};
  args.thread_control = thread_control;
  args.game = game;
  args.plies = MAX_SEARCH_DEPTH;
  // Small enough that every desktop build gets the minimum table size.
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.use_heuristics = true;
  args.num_top_moves = 1;
  args.forced_pass_bypass = true;
  args.incremental_movegen = true;
  args.per_ply_callback = stop_after_depth_callback;
  args.per_ply_callback_data = &stop;
  args.seed = 42;

  EndgameCtx *endgame_ctx = NULL;
  EndgameResults *results = endgame_results_create();
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&endgame_ctx, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(endgame_results_get_depth(results, ENDGAME_RESULT_BEST) == 1);

  const PVLine *pv = endgame_results_get_pvline(results, ENDGAME_RESULT_BEST);
  assert(pv->num_moves >= 1);
  assert(pvline_starts_with(pv, game, "12M (D)R(Y)"));

  endgame_ctx_destroy(endgame_ctx);
  endgame_results_destroy(results);
  error_stack_destroy(error_stack);
  thread_control_destroy(thread_control);
  config_destroy(config);
}

// The opponent's L can't be played, so every playout is a stuck one, and many
// pass through positions an earlier playout reached, where they stop and take
// the rest of that playout's value. The 3-ply value must be the one full
// playouts give, 28 (from a solve before the rest was stored); a rest one
// point off makes it 31.
static void test_stuck_playout_tails(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -threads 1");
  load_and_exec_config_or_die(
      config, "cgp "
              "15/15/15/15/14C/3L5YUAN1A/2JOW1DOYENnE1R/R2PIXIE1HI1WAB/"
              "EF2GUV3T3O/GI5O1FAQIRs/IN1ROOTSIER4/S4KAM2DE3/T1BEE2OPUSCLES/"
              "EMIT1DALI2O1HA/RUNAGATE3D2Z ENNTV/L 406/476 0 -lex CSW21;");
  Game *game = config_get_game(config);
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);

  EndgameArgs args = {0};
  args.thread_control = thread_control;
  args.game = game;
  args.plies = 3;
  // Small enough that every desktop build gets the minimum table size.
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.use_heuristics = true;
  args.num_top_moves = 1;
  args.forced_pass_bypass = true;
  args.incremental_movegen = true;
  args.seed = 42;

  EndgameCtx *endgame_ctx = NULL;
  EndgameResults *results = endgame_results_create();
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&endgame_ctx, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(endgame_results_get_depth(results, ENDGAME_RESULT_BEST) == 3);
  assert(endgame_results_get_value(results, ENDGAME_RESULT_BEST) == 28);

  endgame_ctx_destroy(endgame_ctx);
  endgame_results_destroy(results);
  error_stack_destroy(error_stack);
  thread_control_destroy(thread_control);
  config_destroy(config);
}

typedef struct UnfinishedDepth {
  ThreadControl *thread_control;
  // The depth to cut short.
  int depth;
  // The best root move of the depth before it.
  uint64_t completed_best;
  // The value of the first root move searched at `depth`, then of the first
  // root move to beat it, and how many root moves completed there.
  int32_t first_value;
  int completed;
  uint64_t overtaker;
  int32_t overtaker_value;
} UnfinishedDepth;

static void unfinished_depth_ply_callback(int depth, int32_t value,
                                          const PVLine *pv_line,
                                          const Game *game,
                                          const PVLine *ranked_pvs,
                                          int num_ranked_pvs, void *user_data) {
  (void)value;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  UnfinishedDepth *unfinished = (UnfinishedDepth *)user_data;
  if (depth == unfinished->depth - 1) {
    unfinished->completed_best = pv_line->moves[0].tiny_move;
  }
}

// Interrupts the solve once a root move of unfinished->depth beats the first
// root move searched there.
static void unfinished_depth_root_callback(int depth, int root_index,
                                           const SmallMove *move, int32_t value,
                                           void *user_data) {
  (void)root_index;
  UnfinishedDepth *unfinished = (UnfinishedDepth *)user_data;
  if (depth != unfinished->depth || unfinished->overtaker != 0) {
    return;
  }
  if (unfinished->completed == 0) {
    unfinished->first_value = value;
  } else if (value > unfinished->first_value) {
    unfinished->overtaker = move->tiny_move;
    unfinished->overtaker_value = value;
    thread_control_set_status(unfinished->thread_control,
                              THREAD_CONTROL_STATUS_USER_INTERRUPT);
  }
  unfinished->completed++;
}

// A depth cut short searches the last completed depth's best root move first.
// Here depth 1's best is worth -43 at depth 2, and the third root move
// searched there is worth 10. A solve interrupted right after that move
// returns it, with its value, and still reports depth 1, the depth it
// completed.
static void test_unfinished_depth_best(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -threads 1");
  load_and_exec_config_or_die(
      config, "cgp "
              "1W1VOCAB7/1OBI2GAWK5/SPAR11/E1NEP10/I1D1U6L2S/Z1I1LOAF3E2E/"
              "I1E3MAA2N2E/N1SHOVING2I2T/3Y7e2H/3OM2T3N2E/3IO1JUsTICERS/"
              "3DE2F3Y3/4RUNT7/7E7/1AERODART6 EILLQRT/ADGOUX 320/456 0 "
              "-lex CSW21;");
  Game *game = config_get_game(config);
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  UnfinishedDepth unfinished = {.thread_control = thread_control, .depth = 2};

  EndgameArgs args = {0};
  args.thread_control = thread_control;
  args.game = game;
  args.plies = MAX_SEARCH_DEPTH;
  // Small enough that every desktop build gets the minimum table size.
  args.tt_fraction_of_mem = 0.0001;
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.use_heuristics = true;
  args.num_top_moves = 1;
  args.forced_pass_bypass = true;
  args.incremental_movegen = true;
  args.per_ply_callback = unfinished_depth_ply_callback;
  args.per_ply_callback_data = &unfinished;
  args.per_root_move_callback = unfinished_depth_root_callback;
  args.per_root_move_callback_data = &unfinished;
  args.seed = 42;

  EndgameCtx *endgame_ctx = NULL;
  EndgameResults *results = endgame_results_create();
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&endgame_ctx, &args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(unfinished.overtaker != 0);
  assert(unfinished.completed == 3);
  assert(unfinished.first_value == -43);
  assert(unfinished.overtaker_value == 10);
  assert(unfinished.overtaker != unfinished.completed_best);
  assert(endgame_results_get_depth(results, ENDGAME_RESULT_BEST) == 1);
  const PVLine *pv = endgame_results_get_pvline(results, ENDGAME_RESULT_BEST);
  assert(pv->num_moves >= 1);
  assert(pv->moves[0].tiny_move == unfinished.overtaker);
  assert(endgame_results_get_value(results, ENDGAME_RESULT_BEST) == 10);

  endgame_ctx_destroy(endgame_ctx);
  endgame_results_destroy(results);
  error_stack_destroy(error_stack);
  thread_control_destroy(thread_control);
  config_destroy(config);
}

static void test_endgame_played_move(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -threads 1 -ttfraction 0.0001 -eplies 10 -etopk 1");
  load_and_exec_config_or_die(
      config, "cgp 2ABERRaNT4G/5HE6FE/5OS5CUR/5DI5OMA/1HARPIST4WEN/"
              "5ET2Q3TI/6E1VIVO2A/4JUDY2ABOIL/4I2ERASERS1/1DOWLY8M/"
              "4TaLEGGIO2I/7Z6C/7I3PUNK/7NONTONAL/7E2AX2E AD/EFU 467/497 0");
  assert_config_exec_status(config, "endgame pass", ERROR_STATUS_SUCCESS);
  EndgameResults *results = config_get_endgame_results(config);
  assert(endgame_results_get_actual_move_found(results));
  assert(endgame_results_get_value(results, ENDGAME_RESULT_ACTUAL) <
         endgame_results_get_value(results, ENDGAME_RESULT_BEST));
  char *output =
      endgame_results_get_string(results, config_get_game(config), NULL);
  assert(has_substring(output, "played pass"));
  free(output);
  assert_config_exec_status(config, "endgame 5K DA...", ERROR_STATUS_SUCCESS);
  assert(endgame_results_get_actual_move_found(results));
  assert_config_exec_status(config, "endgame 13H .D", ERROR_STATUS_SUCCESS);
  assert(endgame_results_get_actual_move_found(results));
  const int horizontal_value =
      endgame_results_get_value(results, ENDGAME_RESULT_ACTUAL);
  assert_config_exec_status(config, "endgame I13 D.", ERROR_STATUS_SUCCESS);
  assert(endgame_results_get_actual_move_found(results));
  assert(endgame_results_get_value(results, ENDGAME_RESULT_ACTUAL) ==
         horizontal_value);
  // The requested move belongs to this invocation, not subsequent searches.
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);
  assert(!endgame_results_get_actual_move_found(results));
  assert_config_exec_status(config, "endgame pass,pass",
                            ERROR_STATUS_ENDGAME_INVALID_ACTUAL_MOVE);
  assert(!endgame_results_get_actual_move_found(results));
  assert(!endgame_results_get_valid_for_current_game_state(results));
  config_destroy(config);
}

// "endgame only" ranks only the moves given. The transposition table's root
// entry then holds a value over those moves alone, so the solve leaves no such
// entry for the next solve of the position.
static void test_endgame_only_moves(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -threads 1 -ttfraction 0.0001 -eplies 10 -etopk 1");
  load_and_exec_config_or_die(
      config, "cgp 2ABERRaNT4G/5HE6FE/5OS5CUR/5DI5OMA/1HARPIST4WEN/"
              "5ET2Q3TI/6E1VIVO2A/4JUDY2ABOIL/4I2ERASERS1/1DOWLY8M/"
              "4TaLEGGIO2I/7Z6C/7I3PUNK/7NONTONAL/7E2AX2E AD/EFU 467/497 0");
  const EndgameResults *results = config_get_endgame_results(config);
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);
  const int best_value =
      endgame_results_get_value(results, ENDGAME_RESULT_BEST);
  assert_config_exec_status(config, "endgame pass", ERROR_STATUS_SUCCESS);
  const int pass_value =
      endgame_results_get_value(results, ENDGAME_RESULT_ACTUAL);
  assert(pass_value < best_value);
  assert_config_exec_status(config, "endgame only pass", ERROR_STATUS_SUCCESS);
  assert(endgame_results_get_value(results, ENDGAME_RESULT_BEST) == pass_value);
  const PVLine *pv = endgame_results_get_pvline(results, ENDGAME_RESULT_BEST);
  assert(pv->num_moves >= 1);
  Move first_move;
  small_move_to_move(&first_move, &pv->moves[0],
                     game_get_board(config_get_game(config)));
  assert(move_get_type(&first_move) == GAME_EVENT_PASS);
  assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);
  assert(endgame_results_get_value(results, ENDGAME_RESULT_BEST) == best_value);
  config_destroy(config);
}

typedef struct PauseAfterDepth {
  ThreadControl *control;
  atomic_int depth;
  atomic_bool paused;
} PauseAfterDepth;

static void pause_after_first_depth(int depth, int32_t value,
                                    const PVLine *pv_line, const Game *game,
                                    const PVLine *ranked_pvs,
                                    int num_ranked_pvs, void *user_data) {
  (void)value;
  (void)pv_line;
  (void)game;
  (void)ranked_pvs;
  (void)num_ranked_pvs;
  PauseAfterDepth *pause = user_data;
  assert(depth > atomic_load(&pause->depth));
  atomic_store(&pause->depth, depth);
  if (depth == 1) {
    assert(thread_control_set_paused(pause->control, true));
    atomic_store(&pause->paused, true);
  }
}

static void *resume_endgame_search(void *data) {
  const PauseAfterDepth *pause = data;
  const int64_t deadline = ctimer_monotonic_ns() + INT64_C(10000000000);
  while (!atomic_load(&pause->paused)) {
    assert(ctimer_monotonic_ns() < deadline);
    ctime_nap(0.001);
  }
  ctime_nap(0.05);
  assert(atomic_load(&pause->depth) == 1);
  assert(thread_control_get_status(pause->control) ==
         THREAD_CONTROL_STATUS_STARTED);
  assert(thread_control_set_paused(pause->control, false));
  return NULL;
}

void test_endgame_pause(void) {
  Config *config =
      config_create_or_die("set -s1 score -s2 score -ttfraction 0.001");
  load_and_exec_config_or_die(
      config,
      "cgp "
      "GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/1E4N3c1BOK/"
      "1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/1S2N5S4/"
      "3PERJURY5/15/15/15 FV/AADIZ 442/388 0 -lex CSW24");
  PauseAfterDepth pause = {.control = config_get_thread_control(config)};
  atomic_init(&pause.depth, 0);
  atomic_init(&pause.paused, false);
  thread_control_set_status(pause.control, THREAD_CONTROL_STATUS_STARTED);
  EndgameArgs args = {0};
  args.thread_control = pause.control;
  args.game = config_get_game(config);
  args.plies = 25;
  args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  args.num_threads = 1;
  args.use_heuristics = true;
  args.forced_pass_bypass = true;
  args.enable_pv_display = true;
  args.num_top_moves = 1;
  args.per_ply_callback = pause_after_first_depth;
  args.per_ply_callback_data = &pause;
  args.seed = 42;
  cpthread_t controller;
  cpthread_create(&controller, resume_endgame_search, &pause);
  EndgameCtx *solver = NULL;
  EndgameResults *results = config_get_endgame_results(config);
  ErrorStack *errors = error_stack_create();
  endgame_solve(&solver, &args, results, errors);
  cpthread_join(controller);
  assert(error_stack_is_empty(errors));
  assert(atomic_load(&pause.paused));
  assert(atomic_load(&pause.depth) > 1);
  assert(endgame_results_get_depth(results, ENDGAME_RESULT_BEST) == 25);
  assert(endgame_results_get_value(results, ENDGAME_RESULT_BEST) == -63);
  endgame_ctx_destroy(solver);
  error_stack_destroy(errors);
  config_destroy(config);
}

void test_endgame(void) {
  test_endgame_played_move();
  test_endgame_only_moves();
  test_root_pvs_actual_pass();
  test_threaded_root_values();
  test_before_search_callback();
  test_single_pv_display();
  test_ctx_reuse();
  test_exhausted_tree_stops_early();
  test_fixed_depth_stepping();
  test_timed_solve_depths();
  test_fixed_depth_budget_keeps_every_depth();
  test_keep_one_tile_bound();
  test_display_completes_short_pv();
  test_solve_standard();
  test_incremental_movegen_identical();
  test_path_move_lists();
  test_very_deep();
  test_small_arena_realloc();
  test_pass_first();
  test_nonempty_bag();
  // 2-lexicon endgame tests (TWL98 vs CSW24, QI-relevant)
  test_2lex_ignorant();
  test_2lex_informed();
  test_endgame_interrupt();
  test_time_limited_leaf_playout();
  test_stuck_depth_one_leaf_playout();
  test_stuck_playout_tails();
  test_unfinished_depth_best();
  test_lent_helper_runs_abdada();
  test_no_lend_after_stop();
  test_endgame_stop_fn();
  test_endgame_time_limit_stops_depth();
  // Cheap (sub-second) regression of the VIA mover-must-bingo case. The full
  // VIA depth/stress sweeps (viamover / viaopp / viastress) are on-demand only
  // — viamover re-solves plies 1..3 with display (~14s) and viastress runs 100
  // timed iterations — so they are not invoked here from the run_all suite.
  test_via_mover_bingo_one_ply();
  //  Uncomment out more of these tests once we add more optimizations,
  //  and/or if we can run the endgame tests in release mode.
  // test_vs_joey();
}

void test_monster_q(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -eplies 6 "
                                        "-ttfraction 0.5");
  load_and_exec_config_or_die(config,
                              "cgp "
                              "5LEX1AFFORD/3SNOWIER1Y3/2V8T3/1DO6J1T3/1AG6OKE3/"
                              "1U7YE3N/1B8T3E/ERICA2GARTH2V/1I2MIAOW1L3U/"
                              "PE6AZIONES/OS8n4/L6DINGBATS/I14/COULEE9/"
                              "E3HARN7 "
                              "ADEIIU?/MNPQRT 369/399 0 -lex CSW21;");

  EndgameCtx *endgame_ctx = NULL;
  Game *game = config_get_game(config);
  Timer timer;
  ctimer_start(&timer);

  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = game;
  endgame_args.plies = 6;
  endgame_args.tt_fraction_of_mem = 0.5;
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = 6;
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.incremental_movegen = true;
  endgame_args.enable_pv_display = true;
  endgame_args.num_top_moves = 1;
  endgame_args.per_ply_callback = print_pv_callback;
  endgame_args.per_ply_callback_data = &timer;
  endgame_args.seed = 42;

  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();

  StringBuilder *game_sb = string_builder_create();
  GameStringOptions *gso = game_string_options_create_default();
  string_builder_add_game(game, NULL, gso, NULL, game_sb);
  printf("\n%s\n", string_builder_peek(game_sb));
  string_builder_destroy(game_sb);
  game_string_options_destroy(gso);

  printf("Solving %d-ply endgame with %d threads, ttfraction=%.1f...\n",
         endgame_args.plies, endgame_args.num_threads,
         endgame_args.tt_fraction_of_mem);
  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
  assert(error_stack_is_empty(error_stack));

  endgame_ctx_destroy(endgame_ctx);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

void test_multi_pv(void) {
  // Test multi-PV mode: solve a 4-ply endgame requesting top 5 moves.
  // Verify we get multiple PVs back with values in descending order,
  // and the best PV matches the single-PV result.
  Config *config = config_create_or_die("set -s1 score -s2 score -eplies 4");
  load_and_exec_config_or_die(
      config, "cgp "
              "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
              "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
              "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20");

  // First: solve single-PV to get the reference best value
  EndgameCtx *endgame_ctx = NULL;
  Game *game = config_get_game(config);

  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = game;
  endgame_args.plies = 4;
  endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = 6;
  endgame_args.num_top_moves = 1;
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.incremental_movegen = true;
  endgame_args.per_ply_callback = NULL;
  endgame_args.per_ply_callback_data = NULL;
  endgame_args.seed = 42;

  EndgameResults *endgame_results = endgame_results_create();
  ErrorStack *error_stack = error_stack_create();

  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  const PVLine *single_pv =
      endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
  int32_t single_best_score = single_pv->score;

  endgame_ctx_destroy(endgame_ctx);

  // Now: solve multi-PV with top 5
  // Multi-PV ranked moves are reported via the per-ply callback;
  // the results struct stores only the best PV.
  endgame_ctx = NULL;
  endgame_args.num_top_moves = 5;
  Timer timer;
  ctimer_start(&timer);
  endgame_args.per_ply_callback = print_pv_and_ranked_callback;
  endgame_args.per_ply_callback_data = &timer;

  StringBuilder *game_sb = string_builder_create();
  GameStringOptions *gso = game_string_options_create_default();
  string_builder_add_game(game, NULL, gso, NULL, game_sb);
  printf("\n%s\n", string_builder_peek(game_sb));
  string_builder_destroy(game_sb);
  game_string_options_destroy(gso);

  printf("Solving %d-ply endgame with %d threads, top %d moves...\n",
         endgame_args.plies, endgame_args.num_threads,
         endgame_args.num_top_moves);

  EndgameResults *multi_results = endgame_results_create();
  endgame_solve(&endgame_ctx, &endgame_args, multi_results, error_stack);
  assert(error_stack_is_empty(error_stack));

  // Best PV should match single-PV result
  const PVLine *best_pv =
      endgame_results_get_pvline(multi_results, ENDGAME_RESULT_BEST);
  printf("Single-PV best: %d, Multi-PV best: %d\n", single_best_score,
         best_pv->score);
  assert(best_pv->score == single_best_score);
  assert(best_pv->num_moves >= 1);

  // Test string output
  char *result_str = endgame_results_get_string(multi_results, game, NULL);
  printf("Multi-PV output:\n%s\n", result_str);
  free(result_str);

  endgame_ctx_destroy(endgame_ctx);
  endgame_results_destroy(multi_results);
  endgame_results_destroy(endgame_results);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Regression: multi-PV must never return two lines that share the same first
// move. test_multi_pv checks ordering and counts but not this dedup property,
// so this guards the extract_multi_pvs de-duplication path directly (ported
// from the TUI branch, which originally hit duplicate first moves).
void test_topk_no_duplicates(void) {
  for (int iter = 0; iter < 10; iter++) {
    Config *config = config_create_or_die("set -s1 score -s2 score -eplies 3");
    load_and_exec_config_or_die(
        config, "cgp "
                "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/"
                "8WE2OBI/6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/"
                "FIVE1E5IT1C/5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 "
                "-lex NWL20");

    EndgameCtx *endgame_ctx = NULL;
    EndgameArgs endgame_args = {0};
    endgame_args.thread_control = config_get_thread_control(config);
    endgame_args.game = config_get_game(config);
    endgame_args.plies = 3;
    endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
    endgame_args.initial_small_move_arena_size =
        DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
    endgame_args.num_threads = 2;
    endgame_args.num_top_moves = 5;
    endgame_args.use_heuristics = true;
    endgame_args.forced_pass_bypass = true;
    endgame_args.seed = 42;

    EndgameResults *results = endgame_results_create();
    ErrorStack *error_stack = error_stack_create();
    endgame_solve(&endgame_ctx, &endgame_args, results, error_stack);
    assert(error_stack_is_empty(error_stack));

    const int num_pvs = endgame_results_get_num_pvs(results);
    for (int i = 0; i < num_pvs; i++) {
      const PVLine *pv_i = endgame_results_get_multi_pvline(results, i);
      for (int j = i + 1; j < num_pvs; j++) {
        const PVLine *pv_j = endgame_results_get_multi_pvline(results, j);
        const bool same_first_move =
            pv_i->num_moves > 0 && pv_j->num_moves > 0 &&
            pv_i->moves[0].tiny_move == pv_j->moves[0].tiny_move;
        if (same_first_move) {
          printf("iter=%d PV[%d] and PV[%d] share moves[0].tiny_move 0x%llx\n",
                 iter, i, j, (unsigned long long)pv_i->moves[0].tiny_move);
          assert(0 && "duplicate first move in multi_pvs");
        }
      }
    }

    endgame_ctx_destroy(endgame_ctx);
    endgame_results_destroy(results);
    error_stack_destroy(error_stack);
    config_destroy(config);
  }
}

// Regression: requesting more top moves than MAX_VARIANT_LENGTH once
// overflowed an internal buffer during multi-PV extraction. Smoke test that a
// high -etopk solves cleanly (num_top_moves is clamped to
// MAX_ENDGAME_DISPLAY_PVS internally). Ported from the TUI branch.
void test_topk50_overflow_repro(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score -eplies 4");
  load_and_exec_config_or_die(
      config, "cgp "
              "9A1PIXY/9S1L3/2ToWNLETS1O3/9U1DA1R/3GERANIAL1U1I/9g2T1C/8WE2OBI/"
              "6EMU4ON/6AID3GO1/5HUN4ET1/4ZA1T4ME1/1Q1FAKEY3JOES/FIVE1E5IT1C/"
              "5SPORRAN2A/6ORE2N2D BGIV/DEHILOR 384/389 0 -lex NWL20");

  EndgameCtx *endgame_ctx = NULL;
  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = config_get_game(config);
  endgame_args.plies = 4;
  endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = 1;
  endgame_args.num_top_moves = 50; // > MAX_VARIANT_LENGTH (25)
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.seed = 42;

  EndgameResults *results = endgame_results_create();
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&endgame_ctx, &endgame_args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  printf("topk50 overflow repro: solved cleanly\n");

  endgame_ctx_destroy(endgame_ctx);
  endgame_results_destroy(results);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

void test_endgame_wasm(void) {
  test_endgame_played_move();
  test_solve_standard();
  test_small_arena_realloc();
  test_pass_first();
  test_nonempty_bag();
}

// Regression: an endgame outplay that plays >= 4 of one letter (e.g. all four
// S's from EOSSSS) must not overflow the zobrist rack-hash table.
// play_move_endgame_outplay leaves the mover's rack full (it skips the update
// because the game is ending), so the search's zobrist_add_move must treat the
// post-outplay leftover as empty rather than double-counting the played tiles.
// Otherwise the reconstructed pre-move rack is placed + full = 2*placed, and an
// outplay of four S's makes placeholder[S] = 8, indexing rack_table[S] one past
// its RACK_SIZE+1 row (heap-buffer-overflow under ASan; silent TT-key
// corruption otherwise). Single-threaded and deterministic: the defect is not a
// race and reproduces on the first solve.
void test_endgame_outplay_zobrist_overflow(void) {
  Config *config =
      config_create_or_die("set -lex CSW24 -s1 score -s2 score -eplies 25");
  load_and_exec_config_or_die(
      config,
      "cgp F6ENDEW2G/Y4AUA2TELCO/ROTARY8R/D2MEARING4I/2KITH3OW4/1QIN5XI4/"
      "1U6B1V4/DA1DAUPhINE4/AL1H4Z6/EM1U3J7/3T3E7/APRICATE7/VOE4I7/ELEcTION7/"
      "7G7 BFLNOOR/EOSSSS 442/356 0");

  Game *game = config_get_game(config);
  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = config_get_thread_control(config);
  endgame_args.game = game;
  endgame_args.plies = config_get_endgame_plies(config);
  endgame_args.tt_fraction_of_mem = config_get_tt_fraction_of_mem(config);
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = 1;
  endgame_args.use_heuristics = true;
  endgame_args.forced_pass_bypass = true;
  endgame_args.num_top_moves = 1;
  endgame_args.seed = 42;

  EndgameCtx *endgame_ctx = NULL;
  EndgameResults *endgame_results = config_get_endgame_results(config);
  ErrorStack *error_stack = error_stack_create();

  endgame_solve(&endgame_ctx, &endgame_args, endgame_results, error_stack);

  assert(error_stack_is_empty(error_stack));
  const PVLine *pv =
      endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
  assert(pv != NULL);
  assert(pv->num_moves > 0);

  error_stack_destroy(error_stack);
  endgame_ctx_destroy(endgame_ctx);
  config_destroy(config);
}

enum {
  SHARED_LEXICA_TEST_NUM_CTXS = 2, // one that shares and one that does not
  SHARED_LEXICA_TEST_PLIES = 3,
};

// Solves `game` in both contexts and requires the same search of each. Returns
// the move found.
static SmallMove shared_lexica_test_solve(const Config *config, Game *game,
                                          EndgameCtx **ctxs) {
  int32_t values[SHARED_LEXICA_TEST_NUM_CTXS];
  uint64_t moves[SHARED_LEXICA_TEST_NUM_CTXS];
  uint64_t nodes[SHARED_LEXICA_TEST_NUM_CTXS];
  EndgameResults *results = config_get_endgame_results(config);
  SmallMove best_move = {0};
  for (int ctx_idx = 0; ctx_idx < SHARED_LEXICA_TEST_NUM_CTXS; ctx_idx++) {
    EndgameArgs args = {0};
    args.thread_control = config_get_thread_control(config);
    args.game = game;
    args.plies = SHARED_LEXICA_TEST_PLIES;
    args.tt_fraction_of_mem = 0.0001;
    args.initial_small_move_arena_size = DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
    args.num_threads = 1;
    args.max_workers = 1;
    args.use_heuristics = true;
    args.forced_pass_bypass = true;
    args.num_top_moves = 1;
    args.seed = 42;
    // As PEG's leaves are solved. Lanes' plays are remembered only when move
    // generation is incremental.
    args.static_leaf_playouts = true;
    args.incremental_movegen = true;
    args.solves_share_lexica = ctx_idx == 1;
    if (ctxs[ctx_idx] != NULL) {
      // The table is not what is tested, so neither context gets its help.
      endgame_ctx_clear_transposition_table(ctxs[ctx_idx]);
    }
    endgame_results_reset(results);
    endgame_solve_inline(&ctxs[ctx_idx], &args, results);
    const PVLine *line =
        endgame_results_get_pvline(results, ENDGAME_RESULT_BEST);
    values[ctx_idx] = line->score;
    best_move = line->moves[0];
    moves[ctx_idx] = best_move.tiny_move;
    nodes[ctx_idx] = endgame_ctx_get_nodes_searched(ctxs[ctx_idx]);
  }
  assert(values[0] == values[1]);
  assert(moves[0] == moves[1]);
  assert(nodes[0] == nodes[1]);
  return best_move;
}

// A context whose solves share what they learn of the best plays in a lane
// (EndgameArgs.solves_share_lexica) searches each of a run of related endgames
// exactly as one that starts each afresh. These are the endgames of a
// pre-endgame: the player on turn draws each of the tiles unseen in turn, which
// leaves the opponent another rack, and so another bonus for going out. Each is
// solved again after its best play, with fewer tiles left to prune the lexicon
// to.
void test_endgame_solves_share_lexica(void) {
  const char *const cgps[] = {FIXED_DEPTH_CGP, FIXED_DEPTH_OPP_STUCK_CGP,
                              FIXED_DEPTH_MOVER_STUCK_CGP};
  Config *config = config_create_or_die("set -s1 equity -s2 equity -threads 1");
  for (size_t cgp_idx = 0; cgp_idx < sizeof(cgps) / sizeof(cgps[0]);
       cgp_idx++) {
    load_and_exec_config_or_die(config, cgps[cgp_idx]);
    // Fresh for each position, as their lexica differ.
    EndgameCtx *ctxs[SHARED_LEXICA_TEST_NUM_CTXS] = {NULL};
    const Game *start = config_get_game(config);
    const int on_turn = game_get_player_on_turn_index(start);
    const Rack *start_rack = player_get_rack(game_get_player(start, on_turn));
    const Rack *start_opp_rack =
        player_get_rack(game_get_player(start, 1 - on_turn));
    const int ld_size = ld_get_size(game_get_ld(start));
    // The tile the player on turn drew, to put back among the unseen.
    MachineLetter given_ml = 0;
    while (rack_get_letter(start_rack, given_ml) == 0) {
      given_ml++;
    }
    for (int drawn_ml = 0; drawn_ml < ld_size; drawn_ml++) {
      if (rack_get_letter(start_opp_rack, (MachineLetter)drawn_ml) == 0 &&
          drawn_ml != given_ml) {
        continue;
      }
      Game *game = game_duplicate(start);
      Rack *rack = player_get_rack(game_get_player(game, on_turn));
      Rack *opp_rack = player_get_rack(game_get_player(game, 1 - on_turn));
      rack_take_letter(rack, given_ml);
      rack_add_letter(opp_rack, given_ml);
      rack_take_letter(opp_rack, (MachineLetter)drawn_ml);
      rack_add_letter(rack, (MachineLetter)drawn_ml);
      while (game_get_game_end_reason(game) == GAME_END_REASON_NONE) {
        const SmallMove best_move =
            shared_lexica_test_solve(config, game, ctxs);
        Move move;
        small_move_to_move(&move, &best_move, game_get_board(game));
        play_move(&move, game, NULL);
      }
      game_destroy(game);
    }
    for (int ctx_idx = 0; ctx_idx < SHARED_LEXICA_TEST_NUM_CTXS; ctx_idx++) {
      endgame_ctx_destroy(ctxs[ctx_idx]);
    }
  }
  config_destroy(config);
}
