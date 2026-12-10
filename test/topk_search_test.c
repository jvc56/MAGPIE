// Research only (lab/bingo_window): topkeval measures the top-K greedy search
// (src/impl/topk_search.h) as an evaluator of positions whose bag has just
// emptied, and checks it against the engine's greedy playouts.
//
// Positions come from static self-play with CSW24 and the settings of the
// simoracle harness's games (each side plays its best static move): one a
// game, the first position with an empty bag and the game not over. At each
// one, for the player on turn:
//   - every evaluator of topk_eval_specs gives its value (the final spread it
//     reaches) and is timed, once: "g" is the greedy playout (a search of
//     width 1) and k<K><D> a search of width K and depth D, with alpha-beta.
//     Each is timed on the game itself straight after the game's static
//     plays, which are played again from the start for each evaluator, so
//     that every one meets the position as a rollout arrives at it rather
//     than with the caches the evaluator before it left (worth as much as a
//     greedy playout);
//   - the same searches without alpha-beta are timed the same way;
//   - unless TOPK_SOLVES=0, three endgame solves give theirs: the solve of
//     the sim's SIM_ENDGAME_ROLLOUT_SOLVE mode (its arguments, one thread, a
//     1 MiB transposition table emptied for each solve, which is timed with
//     the solve) 2 plies deep and TOPK_MID_PLIES deep, and the deep solve:
//     the same solve TOPK_REF_PLIES deep (to the end of the game by default)
//     within a budget of TOPK_REF_BUDGET move generations, with a 64 MiB
//     table of its own, emptied for each solve outside its time. The budget
//     is the same work at every position and on every machine; a solve that
//     spends it returns its deepest finished depth, which is written. The
//     deep solve is exact (the game's minimax value) when it ends within the
//     budget: the solver stops once a search meets no heuristic leaf.
//     analyze_topk.py takes as the reference the deep solve, or the
//     TOPK_MID_PLIES solve where the deep one finished fewer plies than that.
//     Every solve also stops TOPK_SOLVE_SECONDS after it starts, which only a
//     few positions reach (a stuck tile opposite a blank makes even four
//     plies a search of the mover's plays four deep): each solve's finished
//     depth is written, and analyze_topk.py leaves out a solve that was cut.
//
// One line a position is written to TOPK_OUT, after a line that names its
// columns. Times are process CPU time in microseconds (clock()), with the
// clock's own cost a timed interval given in the first line.
//
// Checks, at every position and for the game as it is and for a copy that
// ends after two scoreless turns as the pre-endgame solver's games do
// (game_set_endgame_solving_mode):
//   - a search of width 1, at any depth, returns the value and the first move
//     of the greedy playout the callers play (get_top_equity_move and
//     play_move to the end of the game);
//   - a search of depth 1 is never below that playout's value;
//   - a search with alpha-beta returns the value and the first move of the
//     same search without it;
//   - at the position and at every position of its greedy playout (so with
//     racks of every size), a generation into a list of K moves gives the
//     best K of a generation of every move, in their order, for K of 2, 3, 4
//     and 8, and the first of them is the best-move generation's move;
//   - the game is as it was after every search: the board's squares and
//     counts, the racks, the scores, the turn, the scoreless turns and the
//     end of the game.
// The run dies at its end if any check failed.
//
// Environment: TOPK_OUT (required), TOPK_POSITIONS (500), TOPK_SEED (1),
// TOPK_SOLVES (1), TOPK_REF_PLIES (25), TOPK_REF_BUDGET (1000000; 0 for no
// budget), TOPK_MID_PLIES (4), TOPK_SOLVE_SECONDS (60), TOPK_SET (settings
// appended to the config), TOPK_MAX_SECONDS (0: no limit; no position is
// started once the run is this old), TOPK_SHOW (0: the first this many
// positions are written to stderr as a CGP with the greedy playout's moves).
//
// pegtopkdump writes what the pre-endgame solver finds at positions with 1 to
// 4 tiles in the bag, to compare a run with MAGPIE_PEG_TOPK unset with one
// with it set (to "1,1" the two files must be the same). Positions come from
// the same static self-play, one a game: the first with that few tiles in the
// bag. At each one the candidates are static's best TOPK_PEG_CANDIDATES (24)
// moves and the pass, and three solves are written in full (each candidate's
// win share, mean spread, scenarios and counts): the greedy seed alone, with
// every scenario enumerated; the greedy seed alone under the pessimistic
// opponent, which tries its best two replies; and the cascade's first two
// stages, keeping 4 and then 2. A U line after each solve gives its process
// CPU time in milliseconds (the solve's own on one thread), which is the one
// kind of line that differs between two runs of the same settings.
// Environment: TOPK_OUT, TOPK_POSITIONS (12), TOPK_SEED (1), TOPK_SET,
// TOPK_PEG_THREADS (1), TOPK_PEG_CANDIDATES (24).

#include "topk_search_test.h"

#include "../src/compat/ctime.h"
#include "../src/compat/memory_info.h"
#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/peg_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/transposition_table.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/endgame.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/peg.h"
#include "../src/impl/topk_search.h"
#include "../src/str/move_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
  TOPK_EVAL_MAX_GAME_TURNS = 200,
  // As SIM_FINISH_MAX_PLIES and PEG_PLAYOUT_MAX_PLIES: the most plies of the
  // callers' greedy playouts.
  TOPK_EVAL_GREEDY_MAX_PLIES = 40,
  // The sim's SIM_ENDGAME_ROLLOUT_TT_SIZE_POWER, and the reference's table.
  TOPK_EVAL_SIM_TT_SIZE_POWER = 16,
  TOPK_EVAL_REF_TT_SIZE_POWER = 22,
  TOPK_EVAL_CLOCK_PAIRS = 200000,
  TOPK_EVAL_NUM_FIRST_CHECKS = 4,
  // More than the moves of any position with an empty bag.
  TOPK_EVAL_ALL_MOVES = 100000,
  TOPK_EVAL_MAX_FAILURES_SHOWN = 10,
  // pegtopkdump: the most candidates of a position, so that the greedy seed
  // keeps them all (the cascade's first stage keeps 32), and the solves.
  TOPK_PEG_DUMP_MAX_CANDIDATES = 31,
  TOPK_PEG_DUMP_SOLVES = 3,
};

typedef struct TopkEvalSpec {
  const char *name;
  int width;
  int depth;
  // Whether it is timed and written, or only checked.
  bool in_table;
} TopkEvalSpec;

static const TopkEvalSpec topk_eval_specs[] = {
    {"g", 1, 0, true},    {"k21", 2, 1, true}, {"k31", 3, 1, true},
    {"k41", 4, 1, true},  {"k61", 6, 1, true}, {"k81", 8, 1, true},
    {"k22", 2, 2, true},  {"k32", 3, 2, true}, {"k42", 4, 2, true},
    {"k82", 8, 2, true},  {"k24", 2, 4, true}, {"k34", 3, 4, true},
    {"k44", 4, 4, true},  {"k84", 8, 4, true}, {"k13", 1, 3, false},
    {"k23", 2, 3, false},
};

enum {
  TOPK_EVAL_NUM_SPECS =
      (int)(sizeof(topk_eval_specs) / sizeof(topk_eval_specs[0])),
};

// The widths whose generation is checked against the generation of every
// move.
static const int topk_eval_first_check_widths[TOPK_EVAL_NUM_FIRST_CHECKS] = {
    2, 3, 4, 8};

typedef struct TopkEvalSolver {
  EndgameCtx *ctx;
  EndgameResults *results;
  TranspositionTable *tt;
  ThreadControl *thread_control;
} TopkEvalSolver;

// One search's result at a position.
typedef struct TopkEvalRun {
  Equity value;
  Move first_move;
  double cpu_us;
  uint64_t moves_played;
  uint64_t playouts;
  uint64_t node_generations;
  uint64_t cutoffs;
} TopkEvalRun;

typedef struct TopkEvalFailures {
  long greedy_mismatch;
  long depth1_below_greedy;
  long alpha_beta_mismatch;
  long top_k_mismatch;
  long top_k_positions;
  long not_restored;
  long shown;
} TopkEvalFailures;

static int topk_eval_env_int(const char *name, int fallback) {
  const char *text = getenv(name);
  return text != NULL && text[0] != '\0' ? (int)strtol(text, NULL, 10)
                                         : fallback;
}

static double topk_eval_clock_us(clock_t elapsed) {
  return (double)elapsed * 1e6 / (double)CLOCKS_PER_SEC;
}

static Equity topk_eval_spread(const Game *game, int player_index) {
  return player_get_score(game_get_player(game, player_index)) -
         player_get_score(game_get_player(game, 1 - player_index));
}

static bool topk_eval_same_move(const Move *first, const Move *second) {
  return move_get_equity(first) == move_get_equity(second) &&
         compare_moves_without_equity(first, second, true) == -1;
}

// Whether the two games differ in anything a search plays on: the board's
// squares in full and its counts, the racks, the scores, the turn, the
// scoreless turns, the end of the game and the bag's size.
static bool topk_eval_games_differ(const Game *first, const Game *second) {
  const Board *first_board = game_get_board(first);
  const Board *second_board = game_get_board(second);
  for (int square_idx = 0; square_idx < 2 * 2 * BOARD_DIM * BOARD_DIM;
       square_idx++) {
    const Square *first_square = &first_board->squares[square_idx];
    const Square *second_square = &second_board->squares[square_idx];
    if (first_square->cross_set != second_square->cross_set ||
        first_square->left_extension_set != second_square->left_extension_set ||
        first_square->right_extension_set !=
            second_square->right_extension_set ||
        first_square->cross_score != second_square->cross_score ||
        first_square->letter != second_square->letter ||
        first_square->anchor != second_square->anchor ||
        first_square->is_cross_word != second_square->is_cross_word) {
      return true;
    }
  }
  for (int lane_idx = 0; lane_idx < BOARD_DIM * 2; lane_idx++) {
    if (first_board->number_of_row_anchors[lane_idx] !=
        second_board->number_of_row_anchors[lane_idx]) {
      return true;
    }
  }
  if (first_board->transposed != second_board->transposed ||
      first_board->tiles_played != second_board->tiles_played ||
      first_board->cross_sets_valid != second_board->cross_sets_valid) {
    return true;
  }
  for (int player_index = 0; player_index < 2; player_index++) {
    const Player *first_player = game_get_player(first, player_index);
    const Player *second_player = game_get_player(second, player_index);
    if (player_get_score(first_player) != player_get_score(second_player) ||
        !equal_rack(player_get_rack(first_player),
                    player_get_rack(second_player))) {
      return true;
    }
  }
  return game_get_player_on_turn_index(first) !=
             game_get_player_on_turn_index(second) ||
         game_get_consecutive_scoreless_turns(first) !=
             game_get_consecutive_scoreless_turns(second) ||
         game_get_game_end_reason(first) != game_get_game_end_reason(second) ||
         bag_get_letters(game_get_bag(first)) !=
             bag_get_letters(game_get_bag(second));
}

static void topk_eval_report(TopkEvalFailures *failures, long *counter,
                             int position_idx, const char *rules,
                             const char *what) {
  (*counter)++;
  if (failures->shown < TOPK_EVAL_MAX_FAILURES_SHOWN) {
    failures->shown++;
    (void)fprintf(stderr, "TOPKEVAL check failed at position %d (%s): %s\n",
                  position_idx, rules, what);
  }
}

// The greedy playout as the sim's rollouts and the pre-endgame solver play
// it: each side's best static move, played with play_move, to the end of the
// game, on work, a copy of position, which ends as position does. Returns the
// final spread for the player on turn in position, and its first move.
static Equity topk_eval_greedy_playout(Game *work, const Game *position,
                                       MoveList *move_list, Move *first_move) {
  game_copy(work, position);
  const int player_index = game_get_player_on_turn_index(work);
  int plies_played = 0;
  while (!game_over(work) && plies_played < TOPK_EVAL_GREEDY_MAX_PLIES) {
    const Move *move = get_top_equity_move(work, move_list);
    if (plies_played == 0) {
      move_copy(first_move, move);
    }
    play_move(move, work, NULL);
    plies_played++;
  }
  if (!game_over(work)) {
    log_fatal("topkeval: a greedy playout did not end in %d plies",
              (int)TOPK_EVAL_GREEDY_MAX_PLIES);
  }
  return topk_eval_spread(work, player_index);
}

// TOPK_SHOW: writes position as a CGP and its greedy playout's moves.
static void topk_eval_show(Game *work, const Game *position,
                           MoveList *move_list, int position_idx) {
  char *cgp = game_get_cgp(position, true);
  StringBuilder *line = string_builder_create();
  game_copy(work, position);
  while (!game_over(work)) {
    const Move *move = get_top_equity_move(work, move_list);
    string_builder_add_string(line, " | ");
    string_builder_add_move(line, game_get_board(work), move, game_get_ld(work),
                            false);
    string_builder_add_formatted_string(line, " %d",
                                        equity_to_int(move_get_score(move)));
    play_move(move, work, NULL);
  }
  (void)fprintf(stderr, "TOPKEVAL position %d: %s\n  greedy:%s\n", position_idx,
                cgp, string_builder_peek(line));
  string_builder_destroy(line);
  free(cgp);
}

// Plays game game_idx of seed from its start by each side's best static move
// until the bag is empty. Returns the number of moves played, or -1 when the
// game ended first.
static int topk_eval_play_game(Game *game, uint64_t seed, uint64_t game_idx,
                               MoveList *move_list) {
  game_reset(game);
  game_seed(game, seed * UINT64_C(1000003) + game_idx);
  game_set_starting_player_index(game, (int)(game_idx % 2));
  draw_starting_racks(game);
  int turn = 0;
  while (!game_over(game) && bag_get_letters(game_get_bag(game)) > 0 &&
         turn < TOPK_EVAL_MAX_GAME_TURNS) {
    play_move(get_top_equity_move(game, move_list), game, NULL);
    turn++;
  }
  if (game_over(game) || bag_get_letters(game_get_bag(game)) > 0) {
    return -1;
  }
  return turn;
}

// Runs search on position, timed, and fills run.
static void topk_eval_run(TopkSearch *search, Game *position,
                          TopkEvalRun *run) {
  const TopkSearchCounts before = *topk_search_get_counts(search);
  const clock_t started = clock();
  run->value = topk_search_value(search, position, &run->first_move);
  run->cpu_us = topk_eval_clock_us(clock() - started);
  const TopkSearchCounts *after = topk_search_get_counts(search);
  run->moves_played = after->moves_played - before.moves_played;
  run->playouts = after->playouts - before.playouts;
  run->node_generations = after->node_generations - before.node_generations;
  run->cutoffs = after->cutoffs - before.cutoffs;
}

static void topk_eval_solver_init(TopkEvalSolver *solver, int tt_size_power) {
  // As the sim's table is made: a fraction of the memory budget that comes to
  // between 2^power and 2^(power + 1) entries.
  const double table_fraction =
      1.5 * (double)((uint64_t)TTENTRY_SIZE_BYTES << tt_size_power) /
      (double)get_search_memory_budget_base();
  solver->tt =
      transposition_table_create_with_minimum(table_fraction, tt_size_power);
  solver->results = endgame_results_create();
  solver->thread_control = thread_control_create();
  thread_control_set_status(solver->thread_control,
                            THREAD_CONTROL_STATUS_STARTED);
  solver->ctx = NULL;
}

static void topk_eval_solver_destroy(TopkEvalSolver *solver) {
  endgame_ctx_destroy(solver->ctx);
  endgame_results_destroy(solver->results);
  transposition_table_destroy(solver->tt);
  thread_control_destroy(solver->thread_control);
}

// The endgame solve of the sim's SIM_ENDGAME_ROLLOUT_SOLVE mode
// (sim_rollout_solve_endgame in random_variable.c), plies deep: the final
// spread for the player on turn. The table is emptied first, within the time
// when time_reset. With movegen_budget above 0 the solve stops once it has
// made that many move generations, and in any case max_seconds after it
// starts. depth gets the depth the result is from: the last one finished, or
// plies when the solve finished them all or proved its value. is_exact gets
// whether the value is proven: the solve ended by itself below plies (no
// heuristic leaf was left), or finished a solve asked for MAX_SEARCH_DEPTH.
static int topk_eval_solve(TopkEvalSolver *solver, const Game *game, int plies,
                           uint64_t seed, bool time_reset,
                           uint64_t movegen_budget, int max_seconds,
                           double *cpu_us, int *depth, bool *is_exact) {
  clock_t started = clock();
  transposition_table_reset(solver->tt);
  if (!time_reset) {
    started = clock();
  }
  MovegenBudget budget;
  movegen_budget_init(&budget, movegen_budget);
  if (movegen_budget > 0) {
    (void)gen_set_movegen_budget(&budget);
  }
  EndgameArgs endgame_args;
  endgame_args_fill(
      solver->thread_control, game, /*tt_fraction_of_mem=*/0.0, plies,
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, /*num_threads=*/1,
      /*use_heuristics=*/true, /*num_top_moves=*/1,
      /*per_ply_callback=*/NULL, /*per_ply_callback_data=*/NULL,
      /*before_search_callback=*/NULL, /*before_search_callback_data=*/NULL,
      /*per_root_move_callback=*/NULL, /*per_root_move_callback_data=*/NULL,
      DUAL_LEXICON_MODE_IGNORANT, /*forced_pass_bypass=*/true,
      /*incremental_movegen=*/true, /*disable_best_reply_shortcuts=*/false,
      /*enable_pv_display=*/false, /*soft_time_limit=*/0.0,
      /*hard_time_limit=*/0.0, seed, /*skip_word_pruning=*/false, solver->tt,
      /*max_workers=*/0, /*first_win=*/false, /*first_win_fallback_moves=*/0,
      /*use_initial_window=*/false, /*initial_alpha=*/0, /*initial_beta=*/0,
      ctimer_monotonic_ns() + (int64_t)max_seconds * INT64_C(1000000000),
      /*actual_move=*/NULL, &endgame_args);
  endgame_solve_inline(&solver->ctx, &endgame_args, solver->results);
  *cpu_us = topk_eval_clock_us(clock() - started);
  (void)gen_set_movegen_budget(NULL);
  int last_depth_started;
  int root_moves_completed;
  int root_moves_total;
  int ply2_moves_completed;
  int ply2_moves_total;
  endgame_ctx_get_progress(solver->ctx, &last_depth_started,
                           &root_moves_completed, &root_moves_total,
                           &ply2_moves_completed, &ply2_moves_total);
  // A solve the budget or the deadline cut reports the last depth it
  // finished, which is below plies.
  *depth = endgame_results_get_depth(solver->results, ENDGAME_RESULT_BEST);
  *is_exact = *depth >= plies &&
              (last_depth_started < plies || plies >= MAX_SEARCH_DEPTH);
  return endgame_results_get_spread(solver->results, ENDGAME_RESULT_BEST, game);
}

// Runs search on position, which is a copy of saved, and reports a game that
// is not as it was, which it then makes so.
static void topk_eval_run_restoring(TopkSearch *search, Game *position,
                                    const Game *saved, TopkEvalRun *run,
                                    int position_idx, const char *rules,
                                    const char *name,
                                    TopkEvalFailures *failures) {
  topk_eval_run(search, position, run);
  if (topk_eval_games_differ(position, saved)) {
    topk_eval_report(failures, &failures->not_restored, position_idx, rules,
                     name);
    game_copy(position, saved);
  }
}

// The checks of the top of the file on position, a copy of saved: the
// sampled position, or it as a game that ends after two scoreless turns
// (rules says which). runs and plain_runs hold the searches' results where
// they were already run (the sampled position's timed ones, when have_runs);
// the others are run here.
static void topk_eval_check(Game *position, const Game *saved, Game *work,
                            const char *rules, TopkSearch **pruned,
                            TopkSearch **plain, MoveList *best_list,
                            MoveList *all_list, MoveList **top_lists,
                            const TopkEvalRun *runs,
                            const TopkEvalRun *plain_runs, bool have_runs,
                            int position_idx, TopkEvalFailures *failures) {
  Move greedy_first_move;
  const Equity greedy_value =
      topk_eval_greedy_playout(work, saved, best_list, &greedy_first_move);
  for (int spec_idx = 0; spec_idx < TOPK_EVAL_NUM_SPECS; spec_idx++) {
    const TopkEvalSpec *spec = &topk_eval_specs[spec_idx];
    TopkEvalRun pruned_run;
    TopkEvalRun plain_run;
    if (have_runs && spec->in_table) {
      pruned_run = runs[spec_idx];
      plain_run = plain_runs[spec_idx];
    } else {
      topk_eval_run_restoring(pruned[spec_idx], position, saved, &pruned_run,
                              position_idx, rules, spec->name, failures);
      topk_eval_run_restoring(plain[spec_idx], position, saved, &plain_run,
                              position_idx, rules, spec->name, failures);
    }
    if (pruned_run.value != plain_run.value ||
        !topk_eval_same_move(&pruned_run.first_move, &plain_run.first_move)) {
      topk_eval_report(failures, &failures->alpha_beta_mismatch, position_idx,
                       rules, spec->name);
    }
    if (spec->width == 1 &&
        (pruned_run.value != greedy_value ||
         !topk_eval_same_move(&pruned_run.first_move, &greedy_first_move))) {
      topk_eval_report(failures, &failures->greedy_mismatch, position_idx,
                       rules, spec->name);
    }
    if (spec->depth == 1 && pruned_run.value < greedy_value) {
      topk_eval_report(failures, &failures->depth1_below_greedy, position_idx,
                       rules, spec->name);
    }
  }
  // Along the greedy playout, on work: the best K moves at each position.
  game_copy(work, saved);
  int plies_played = 0;
  while (!game_over(work) && plies_played < TOPK_EVAL_GREEDY_MAX_PLIES) {
    const MoveGenArgs all_args = {.game = work,
                                  .move_list = all_list,
                                  .move_record_type = MOVE_RECORD_ALL,
                                  .move_sort_type = MOVE_SORT_EQUITY,
                                  .override_kwg = NULL,
                                  .eq_margin_movegen = 0,
                                  .target_equity = EQUITY_MAX_VALUE};
    generate_moves(&all_args);
    move_list_sort_moves(all_list);
    const int number_of_moves = move_list_get_count(all_list);
    failures->top_k_positions++;
    for (int check_idx = 0; check_idx < TOPK_EVAL_NUM_FIRST_CHECKS;
         check_idx++) {
      MoveList *top_list = top_lists[check_idx];
      const int width = topk_eval_first_check_widths[check_idx];
      const MoveGenArgs args = {.game = work,
                                .move_list = top_list,
                                .move_record_type = MOVE_RECORD_ALL,
                                .move_sort_type = MOVE_SORT_EQUITY,
                                .override_kwg = NULL,
                                .eq_margin_movegen = 0,
                                .target_equity = EQUITY_MAX_VALUE};
      generate_moves(&args);
      move_list_sort_moves(top_list);
      const int expected = number_of_moves < width ? number_of_moves : width;
      bool same = move_list_get_count(top_list) == expected;
      for (int move_idx = 0; same && move_idx < expected; move_idx++) {
        same = topk_eval_same_move(move_list_get_move(top_list, move_idx),
                                   move_list_get_move(all_list, move_idx));
      }
      if (!same) {
        topk_eval_report(failures, &failures->top_k_mismatch, position_idx,
                         rules, "the best K moves");
      }
    }
    const Move *best_move = get_top_equity_move(work, best_list);
    if (number_of_moves < 1 ||
        !topk_eval_same_move(move_list_get_move(all_list, 0), best_move)) {
      topk_eval_report(failures, &failures->top_k_mismatch, position_idx, rules,
                       "the best move");
    }
    play_move(best_move, work, NULL);
    plies_played++;
  }
}

void test_topk_eval(void) {
  const char *out_path = getenv("TOPK_OUT");
  if (out_path == NULL || out_path[0] == '\0') {
    log_fatal("topkeval: set TOPK_OUT");
  }
  const int positions = topk_eval_env_int("TOPK_POSITIONS", 500);
  const uint64_t seed = (uint64_t)topk_eval_env_int("TOPK_SEED", 1);
  const bool with_solves = topk_eval_env_int("TOPK_SOLVES", 1) != 0;
  const int ref_plies = topk_eval_env_int("TOPK_REF_PLIES", MAX_SEARCH_DEPTH);
  const uint64_t ref_budget =
      (uint64_t)topk_eval_env_int("TOPK_REF_BUDGET", 1000000);
  const int mid_plies = topk_eval_env_int("TOPK_MID_PLIES", 4);
  const int max_seconds = topk_eval_env_int("TOPK_MAX_SECONDS", 0);
  const int solve_seconds = topk_eval_env_int("TOPK_SOLVE_SECONDS", 60);
  const int show = topk_eval_env_int("TOPK_SHOW", 0);
  const char *extra = getenv("TOPK_SET");
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 best -r2 best "
      "-pat auto -numplays 1 -threads 1 -savesettings false -autosavegcg "
      "false %s",
      extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 -lex CSW24;");
  Game *game = config_get_game(config);
  Game *position = game_duplicate(game);
  Game *saved = game_duplicate(game);
  Game *saved_two = game_duplicate(game);
  Game *work = game_duplicate(game);
  MoveList *best_list = move_list_create(1);
  MoveList *all_list = move_list_create(TOPK_EVAL_ALL_MOVES);
  MoveList *top_lists[TOPK_EVAL_NUM_FIRST_CHECKS];
  for (int check_idx = 0; check_idx < TOPK_EVAL_NUM_FIRST_CHECKS; check_idx++) {
    top_lists[check_idx] =
        move_list_create(topk_eval_first_check_widths[check_idx]);
  }
  TopkSearch *pruned[TOPK_EVAL_NUM_SPECS];
  TopkSearch *plain[TOPK_EVAL_NUM_SPECS];
  int table_specs[TOPK_EVAL_NUM_SPECS];
  int num_table_specs = 0;
  for (int spec_idx = 0; spec_idx < TOPK_EVAL_NUM_SPECS; spec_idx++) {
    const TopkEvalSpec *spec = &topk_eval_specs[spec_idx];
    pruned[spec_idx] =
        topk_search_create(spec->width, spec->depth, /*alpha_beta=*/true);
    plain[spec_idx] =
        topk_search_create(spec->width, spec->depth, /*alpha_beta=*/false);
    if (spec->in_table) {
      table_specs[num_table_specs++] = spec_idx;
    }
  }
  TopkEvalSolver sim_solver;
  TopkEvalSolver ref_solver;
  if (with_solves) {
    topk_eval_solver_init(&sim_solver, TOPK_EVAL_SIM_TT_SIZE_POWER);
    topk_eval_solver_init(&ref_solver, TOPK_EVAL_REF_TT_SIZE_POWER);
  }
  // What a timed interval's two readings of the clock add to it.
  clock_t clock_total = 0;
  for (int pair_idx = 0; pair_idx < TOPK_EVAL_CLOCK_PAIRS; pair_idx++) {
    const clock_t started = clock();
    clock_total += clock() - started;
  }
  const double clock_cost_us =
      topk_eval_clock_us(clock_total) / (double)TOPK_EVAL_CLOCK_PAIRS;

  FILE *out = fopen(out_path, "w");
  if (out == NULL) {
    log_fatal("topkeval: cannot open %s", out_path);
  }
  (void)fprintf(out,
                "# topkeval seed %llu solves %d ref_plies %d ref_budget %llu "
                "mid_plies %d solve_seconds %d clock_cost_us %.4f set %s\n",
                (unsigned long long)seed, (int)with_solves, ref_plies,
                (unsigned long long)ref_budget, mid_plies, solve_seconds,
                clock_cost_us, extra != NULL ? extra : "");
  (void)fprintf(out, "H position game turn spread tiles_on_turn "
                     "tiles_off_turn scoreless ref ref_depth ref_exact ref_us "
                     "mid mid_depth mid_us solve2 solve2_depth solve2_us");
  for (int table_idx = 0; table_idx < num_table_specs; table_idx++) {
    const char *name = topk_eval_specs[table_specs[table_idx]].name;
    (void)fprintf(out,
                  " %s_value %s_us %s_moves %s_playouts %s_generations "
                  "%s_cutoffs %s_plain_us %s_plain_moves",
                  name, name, name, name, name, name, name, name);
  }
  (void)fprintf(out, "\n");

  const char *own_rules = "the game's own rules";
  const char *two_rules = "two scoreless turns end the game";
  TopkEvalFailures failures = {0};
  TopkEvalRun runs[TOPK_EVAL_NUM_SPECS];
  TopkEvalRun plain_runs[TOPK_EVAL_NUM_SPECS];
  double spec_us[TOPK_EVAL_NUM_SPECS] = {0};
  long rules_differ = 0;
  int position_idx = 0;
  uint64_t games_played = 0;
  const time_t run_started = time(NULL);
  bool time_up = false;
  for (uint64_t game_idx = 0; position_idx < positions && !time_up;
       game_idx++) {
    const int turn = topk_eval_play_game(game, seed, game_idx, best_list);
    games_played++;
    if (turn < 0) {
      continue;
    }
    if (max_seconds > 0 &&
        difftime(time(NULL), run_started) >= (double)max_seconds) {
      time_up = true;
      break;
    }
    game_copy(position, game);
    game_copy(saved, game);
    const int on_turn = game_get_player_on_turn_index(position);
    if (position_idx < show) {
      topk_eval_show(work, position, best_list, position_idx);
    }

    // The timed searches, with alpha-beta and then without, in an order that
    // rotates with the position: each on the game itself, straight after its
    // static plays are played again.
    for (int order_idx = 0; order_idx < 2 * num_table_specs; order_idx++) {
      const int spec_idx =
          table_specs[(order_idx + position_idx) % num_table_specs];
      const bool with_alpha_beta = order_idx < num_table_specs;
      if (topk_eval_play_game(game, seed, game_idx, best_list) != turn ||
          topk_eval_games_differ(game, saved)) {
        log_fatal("topkeval: game %llu did not replay",
                  (unsigned long long)game_idx);
      }
      topk_eval_run_restoring(
          with_alpha_beta ? pruned[spec_idx] : plain[spec_idx], game, saved,
          with_alpha_beta ? &runs[spec_idx] : &plain_runs[spec_idx],
          position_idx, own_rules, topk_eval_specs[spec_idx].name, &failures);
      if (with_alpha_beta) {
        spec_us[spec_idx] += runs[spec_idx].cpu_us;
      }
    }

    topk_eval_check(position, saved, work, own_rules, pruned, plain, best_list,
                    all_list, top_lists, runs, plain_runs,
                    /*have_runs=*/true, position_idx, &failures);
    // The same position as a game of the pre-endgame solver, which ends
    // after two scoreless turns.
    game_copy(saved_two, saved);
    game_set_endgame_solving_mode(saved_two);
    game_copy(position, saved_two);
    topk_eval_check(position, saved_two, work, two_rules, pruned, plain,
                    best_list, all_list, top_lists, runs, plain_runs,
                    /*have_runs=*/false, position_idx, &failures);
    TopkEvalRun two_run;
    topk_eval_run(pruned[0], position, &two_run);
    if (two_run.value != runs[0].value) {
      rules_differ++;
    }
    game_copy(position, saved);

    int ref_value = 0;
    int ref_depth = 0;
    bool ref_exact = false;
    double ref_us = 0;
    int mid_value = 0;
    int mid_depth = 0;
    bool mid_exact = false;
    double mid_us = 0;
    int solve2_value = 0;
    int solve2_depth = 0;
    bool solve2_exact = false;
    double solve2_us = 0;
    if (with_solves) {
      const uint64_t solve_seed =
          (seed * UINT64_C(7919) + game_idx) * UINT64_C(1009) + 1;
      solve2_value = topk_eval_solve(&sim_solver, position, 2, solve_seed,
                                     /*time_reset=*/true, /*movegen_budget=*/0,
                                     solve_seconds, &solve2_us, &solve2_depth,
                                     &solve2_exact);
      mid_value =
          topk_eval_solve(&sim_solver, position, mid_plies, solve_seed,
                          /*time_reset=*/true, /*movegen_budget=*/0,
                          solve_seconds, &mid_us, &mid_depth, &mid_exact);
      ref_value =
          topk_eval_solve(&ref_solver, position, ref_plies, solve_seed,
                          /*time_reset=*/false, ref_budget, solve_seconds,
                          &ref_us, &ref_depth, &ref_exact);
    }
    (void)fprintf(
        out, "T %d %llu %d %d %d %d %d %d %d %d %.0f %d %d %.0f %d %d %.0f",
        position_idx, (unsigned long long)game_idx, turn,
        equity_to_int(topk_eval_spread(position, on_turn)),
        (int)rack_get_total_letters(
            player_get_rack(game_get_player(position, on_turn))),
        (int)rack_get_total_letters(
            player_get_rack(game_get_player(position, 1 - on_turn))),
        game_get_consecutive_scoreless_turns(position), ref_value, ref_depth,
        (int)ref_exact, ref_us, mid_value, mid_depth, mid_us, solve2_value,
        solve2_depth, solve2_us);
    for (int table_idx = 0; table_idx < num_table_specs; table_idx++) {
      const int spec_idx = table_specs[table_idx];
      const TopkEvalRun *run = &runs[spec_idx];
      (void)fprintf(out, " %d %.0f %llu %llu %llu %llu %.0f %llu",
                    equity_to_int(run->value), run->cpu_us,
                    (unsigned long long)run->moves_played,
                    (unsigned long long)run->playouts,
                    (unsigned long long)run->node_generations,
                    (unsigned long long)run->cutoffs,
                    plain_runs[spec_idx].cpu_us,
                    (unsigned long long)plain_runs[spec_idx].moves_played);
    }
    (void)fprintf(out, "\n");
    (void)fflush(out);
    position_idx++;
  }
  (void)fclose(out);

  (void)fprintf(stderr,
                "TOPKEVAL positions %d from %llu games; clock cost %.3f us an "
                "interval; greedy value differs under two-scoreless-turn "
                "rules at %ld\n",
                position_idx, (unsigned long long)games_played, clock_cost_us,
                rules_differ);
  for (int table_idx = 0; table_idx < num_table_specs; table_idx++) {
    const int spec_idx = table_specs[table_idx];
    (void)fprintf(stderr, "TOPKEVAL %s mean CPU us %.2f\n",
                  topk_eval_specs[spec_idx].name,
                  position_idx > 0 ? spec_us[spec_idx] / (double)position_idx
                                   : 0.0);
  }
  (void)fprintf(
      stderr,
      "TOPKEVAL checks over %d positions, each under both rules, %d searches "
      "with and without alpha-beta: width 1 not the greedy playout %ld; "
      "depth 1 below the greedy playout %ld; alpha-beta not plain negamax "
      "%ld; game not restored %ld; a list of K not the best K of every move, "
      "or its first not the best move, %ld at %ld positions along the greedy "
      "playouts\n",
      position_idx, (int)TOPK_EVAL_NUM_SPECS, failures.greedy_mismatch,
      failures.depth1_below_greedy, failures.alpha_beta_mismatch,
      failures.not_restored, failures.top_k_mismatch, failures.top_k_positions);

  if (with_solves) {
    topk_eval_solver_destroy(&sim_solver);
    topk_eval_solver_destroy(&ref_solver);
  }
  for (int spec_idx = 0; spec_idx < TOPK_EVAL_NUM_SPECS; spec_idx++) {
    topk_search_destroy(pruned[spec_idx]);
    topk_search_destroy(plain[spec_idx]);
  }
  for (int check_idx = 0; check_idx < TOPK_EVAL_NUM_FIRST_CHECKS; check_idx++) {
    move_list_destroy(top_lists[check_idx]);
  }
  move_list_destroy(all_list);
  move_list_destroy(best_list);
  game_destroy(work);
  game_destroy(saved_two);
  game_destroy(saved);
  game_destroy(position);
  config_destroy(config);
  if (failures.greedy_mismatch + failures.depth1_below_greedy +
          failures.alpha_beta_mismatch + failures.top_k_mismatch +
          failures.not_restored >
      0) {
    log_fatal("topkeval: checks failed");
  }
  (void)fprintf(stderr, "TOPKEVAL all checks passed\n");
}

// pegtopkdump: one solve of game over the candidates, written in full.
static void topk_peg_dump_solve(const Game *game, ThreadControl *thread_control,
                                const Move *const *candidates,
                                int num_candidates, int solve_idx,
                                int num_threads, int position_idx, FILE *out) {
  static const int stage_top_k[2] = {4, 2};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = thread_control;
  args.num_threads = num_threads;
  args.only_moves = candidates;
  args.n_only_moves = num_candidates;
  args.opp_model = PEG_OPP_RATIONAL;
  if (solve_idx == 0) {
    args.greedy_seed_only = true;
  } else if (solve_idx == 1) {
    args.greedy_seed_only = true;
    args.opp_model = PEG_OPP_PESSIMISTIC;
    args.inner_top_k = 2;
  } else {
    args.stage_top_k = stage_top_k;
    args.num_stages = 2;
  }
  PegResult result;
  memset(&result, 0, sizeof(result));
  ErrorStack *error_stack = error_stack_create();
  const clock_t started = clock();
  peg_solve(&args, &result, error_stack);
  const double cpu_ms = topk_eval_clock_us(clock() - started) / 1000.0;
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("pegtopkdump: a solve failed");
  }
  (void)fprintf(out, "S %d %d stage %d candidates %d\n", position_idx,
                solve_idx, result.last_completed_stage, result.n_top_cands);
  StringBuilder *move_text = string_builder_create();
  for (int cand_idx = 0; cand_idx < result.n_top_cands; cand_idx++) {
    const PegRankedCand *cand = &result.top_cands[cand_idx];
    string_builder_clear(move_text);
    string_builder_add_move(move_text, game_get_board(game), &cand->move,
                            game_get_ld(game), false);
    (void)fprintf(out, "C %d %d %d %.9f %.6f %d %lld %lld %lld | %s\n",
                  position_idx, solve_idx, cand_idx, cand->win_pct,
                  cand->mean_spread, cand->n_scenarios,
                  (long long)cand->weight_sum, (long long)cand->win_count,
                  (long long)cand->tie_count, string_builder_peek(move_text));
  }
  long scenarios = 0;
  for (int cand_idx = 0; cand_idx < result.n_top_cands; cand_idx++) {
    scenarios += result.top_cands[cand_idx].n_scenarios;
  }
  (void)fprintf(out, "U %d %d cpu_ms %.3f scenarios %ld\n", position_idx,
                solve_idx, cpu_ms, scenarios);
  string_builder_destroy(move_text);
  peg_result_destroy(&result);
  error_stack_destroy(error_stack);
}

void test_topk_peg_dump(void) {
  const char *out_path = getenv("TOPK_OUT");
  if (out_path == NULL || out_path[0] == '\0') {
    log_fatal("pegtopkdump: set TOPK_OUT");
  }
  const int positions = topk_eval_env_int("TOPK_POSITIONS", 12);
  const uint64_t seed = (uint64_t)topk_eval_env_int("TOPK_SEED", 1);
  const int num_threads = topk_eval_env_int("TOPK_PEG_THREADS", 1);
  const int max_candidates = topk_eval_env_int("TOPK_PEG_CANDIDATES", 24);
  if (max_candidates < 2 || max_candidates > TOPK_PEG_DUMP_MAX_CANDIDATES - 1) {
    log_fatal("pegtopkdump: TOPK_PEG_CANDIDATES must be from 2 to %d",
              (int)TOPK_PEG_DUMP_MAX_CANDIDATES - 1);
  }
  const char *extra = getenv("TOPK_SET");
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 best -r2 best "
      "-pat auto -numplays 1 -threads 1 -savesettings false -autosavegcg "
      "false %s",
      extra != NULL ? extra : "");
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 -lex CSW24;");
  Game *game = config_get_game(config);
  Game *position = game_duplicate(game);
  MoveList *best_list = move_list_create(1);
  MoveList *candidate_list = move_list_create(max_candidates);
  FILE *out = fopen(out_path, "w");
  if (out == NULL) {
    log_fatal("pegtopkdump: cannot open %s", out_path);
  }
  const char *topk_text = getenv("MAGPIE_PEG_TOPK");
  (void)fprintf(stderr, "PEGTOPKDUMP MAGPIE_PEG_TOPK %s\n",
                topk_text != NULL && topk_text[0] != '\0' ? topk_text
                                                          : "unset");
  int position_idx = 0;
  long candidates_written = 0;
  for (uint64_t game_idx = 0; position_idx < positions; game_idx++) {
    game_reset(game);
    game_seed(game, seed * UINT64_C(1000003) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    int turn = 0;
    while (!game_over(game) &&
           bag_get_letters(game_get_bag(game)) > PEG_MAX_BAG &&
           turn < TOPK_EVAL_MAX_GAME_TURNS) {
      play_move(get_top_equity_move(game, best_list), game, NULL);
      turn++;
    }
    const int bag_tiles = bag_get_letters(game_get_bag(game));
    if (game_over(game) || bag_tiles < PEG_MIN_BAG || bag_tiles > PEG_MAX_BAG) {
      continue;
    }
    game_copy(position, game);
    const MoveGenArgs gen_args = {.game = position,
                                  .move_list = candidate_list,
                                  .move_record_type = MOVE_RECORD_ALL,
                                  .move_sort_type = MOVE_SORT_EQUITY,
                                  .override_kwg = NULL,
                                  .eq_margin_movegen = 0,
                                  .target_equity = EQUITY_MAX_VALUE};
    generate_moves(&gen_args);
    move_list_sort_moves(candidate_list);
    const Move *candidates[TOPK_PEG_DUMP_MAX_CANDIDATES];
    int num_candidates = 0;
    bool has_pass = false;
    for (int move_idx = 0; move_idx < move_list_get_count(candidate_list);
         move_idx++) {
      const Move *move = move_list_get_move(candidate_list, move_idx);
      has_pass = has_pass || move_get_type(move) == GAME_EVENT_PASS;
      candidates[num_candidates++] = move;
    }
    Move pass;
    move_set_as_pass(&pass);
    if (!has_pass) {
      candidates[num_candidates++] = &pass;
    }
    (void)fprintf(out, "P %d %llu %d bag %d candidates %d\n", position_idx,
                  (unsigned long long)game_idx, turn, bag_tiles,
                  num_candidates);
    for (int solve_idx = 0; solve_idx < TOPK_PEG_DUMP_SOLVES; solve_idx++) {
      topk_peg_dump_solve(position, config_get_thread_control(config),
                          candidates, num_candidates, solve_idx, num_threads,
                          position_idx, out);
      candidates_written += num_candidates;
    }
    (void)fflush(out);
    position_idx++;
  }
  (void)fclose(out);
  (void)fprintf(stderr,
                "PEGTOPKDUMP positions %d, %d solves each, candidates "
                "written %ld\n",
                position_idx, (int)TOPK_PEG_DUMP_SOLVES, candidates_written);
  move_list_destroy(candidate_list);
  move_list_destroy(best_list);
  game_destroy(position);
  config_destroy(config);
}
