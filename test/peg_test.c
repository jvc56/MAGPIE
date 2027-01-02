#include "peg_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/compat/memory_info.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/peg_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/game.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/validated_move.h"
#include "../src/impl/config.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/move_gen_base.h"
#include "../src/impl/peg.h"
#include "../src/impl/peg_move_gen.h"
#include "../src/str/move_string.h"
#include "../src/str/peg_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Several macondo PEG positions store an empty opponent rack, so MAGPIE loads
// the whole unseen pool into the literal bag (a too-big bag peg_solve rejects).
// Repack the unseen pool deterministically: sort it, keep the `target` smallest
// tiles in the bag, and put the rest in the opponent's rack — a genuine
// N-in-bag position with the SAME unseen pool (peg_solve reconstructs the
// opponent rack per scenario, so the specific split does not change the result,
// but a fixed split keeps a pinned single-scenario slice reproducible).
static void peg_redistribute_bag_to_opp(const Game *game, int mover_idx,
                                        int target) {
  Bag *bag = game_get_bag(game);
  Rack *opp_rack = player_get_rack(game_get_player(game, 1 - mover_idx));
  MachineLetter unseen[MAX_BAG_SIZE];
  const int n = bag_peek_tiles(bag, unseen);
  for (int i = 1; i < n; i++) {
    const MachineLetter key = unseen[i];
    int j = i - 1;
    while (j >= 0 && unseen[j] > key) {
      unseen[j + 1] = unseen[j];
      j--;
    }
    unseen[j + 1] = key;
  }
  bag_set_to_tiles(bag, unseen, target);
  for (int i = target; i < n; i++) {
    rack_add_letter(opp_rack, unseen[i]);
  }
}

// Run peg_solve on `cgp` restricted to a single candidate, and assert the
// published best move is that candidate with a sane win%. When `move_str` is
// non-NULL it is parsed as the candidate (used to force the pass); otherwise
// the single highest-equity generated move is used. A single only_move means
// the halving stages are skipped (they need >= 2 candidates to re-rank), so
// this exercises just the deterministic stage-0 greedy evaluation — fast enough
// for the main suite.
//
// When single_bag_ordering is set, the candidate is evaluated against exactly
// one scenario — the position's actual bag ordering — via
// PegArgs.eval_bag_order (no enumeration), which keeps the 3- and 4-in-bag
// cases cheap.
static void peg_assert_single_cand(const char *name, const char *cgp,
                                   const char *move_str,
                                   bool single_bag_ordering, int max_scenarios,
                                   PegOppModel opp_model, double *out_spread) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);
  const int mover_idx = game_get_player_on_turn_index(game);
  const Board *board = game_get_board(game);
  const LetterDistribution *ld = game_get_ld(game);

  ErrorStack *error_stack = error_stack_create();

  // The candidate: either the parsed move_str (for the pass) or the single
  // highest-equity generated move. Whichever owns it outlives the solve.
  ValidatedMoves *vms = NULL;
  MoveList *gen_ml = NULL;
  const Move *cand = NULL;
  if (move_str != NULL) {
    vms = validated_moves_create(game, mover_idx, move_str,
                                 /*allow_phonies=*/false,
                                 /*allow_playthrough=*/true, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      log_fatal("[%s] failed to parse move '%s'", name, move_str);
    }
    assert(validated_moves_get_number_of_moves(vms) >= 1);
    cand = validated_moves_get_move(vms, 0);
  } else {
    gen_ml = move_list_create(1);
    const MoveGenArgs gen_args = {
        .game = game,
        .move_list = gen_ml,
        .move_record_type = MOVE_RECORD_BEST,
        .move_sort_type = MOVE_SORT_EQUITY,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&gen_args);
    assert(move_list_get_count(gen_ml) >= 1);
    cand = move_list_get_move(gen_ml, 0);
  }
  const Move *only_moves[1] = {cand};

  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 4;
  args.time_budget_seconds = 10.0; // generous cap; a single cand is far quicker
  args.only_moves = only_moves;
  args.n_only_moves = 1;
  args.opp_model = opp_model;

  // Pin the evaluation to a single bag ordering (one scenario) for the 3-/4-in-
  // bag cases, so they stay cheap. The position fixes the bag's multiset, but a
  // CGP load shuffles its order with a time seed, so sort to a deterministic
  // ordering — the test is then fully reproducible run-to-run.
  MachineLetter bag_order[MAX_BAG_SIZE];
  if (single_bag_ordering) {
    const int n_bag = bag_peek_tiles(game_get_bag(game), bag_order);
    for (int i = 1; i < n_bag; i++) {
      const MachineLetter key = bag_order[i];
      int j = i - 1;
      while (j >= 0 && bag_order[j] > key) {
        bag_order[j + 1] = bag_order[j];
        j--;
      }
      bag_order[j + 1] = key;
    }
    args.eval_bag_order = bag_order;
    args.eval_bag_order_len = n_bag;
  }

  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(result.n_top_cands == 1);

  const PegRankedCand *top = &result.top_cands[0];
  assert(top->n_scenarios >= 1);
  if (max_scenarios > 0) {
    assert(top->n_scenarios <= max_scenarios);
  }
  assert(top->win_pct >= 0.0 && top->win_pct <= 1.0);

  // The published best move must be exactly the single candidate we supplied.
  StringBuilder *best_sb = string_builder_create();
  string_builder_add_move(best_sb, board, &result.best_move, ld, false);
  StringBuilder *cand_sb = string_builder_create();
  string_builder_add_move(cand_sb, board, cand, ld, false);
  assert(strings_equal(string_builder_peek(best_sb),
                       string_builder_peek(cand_sb)));

  printf("[%s] cand=%s win=%.4f spread=%+.3f scen=%d\n", name,
         string_builder_peek(cand_sb), top->win_pct, top->mean_spread,
         top->n_scenarios);
  if (out_spread != NULL) {
    *out_spread = top->mean_spread;
  }

  string_builder_destroy(best_sb);
  string_builder_destroy(cand_sb);
  if (vms != NULL) {
    validated_moves_destroy(vms);
  }
  if (gen_ml != NULL) {
    move_list_destroy(gen_ml);
  }
  error_stack_destroy(error_stack);
  peg_result_destroy(&result);
  config_destroy(config);
}

// 1-in-bag, pass candidate. Engineered position where passing is strictly best:
// mover and opp hold the same bingo rack with a Q stranded in the bag, so
// passing forces opp to draw the unplayable Q. peg_solve evaluates the pass
// over all 8 one-tile-in-bag scenarios (win 1.0).
static void test_peg_main_1bag_pass(void) {
  const char *cgp =
      "cgp 7C6D/7H4LAR/7I2P1ALA/7VOGUE1AG/6RERAN2M1/7S1BY2O1/8OY2Id1/"
      "5JEUX3NEW/3C1U2O3A1E/3O1M6N1B/3ZIP2OAK1E2/2TI1sTIFLERS2/2WED5F1T2/"
      "1HIDEOUT7/VEG1N2IDOL4 AEINRST/AEINRST 372/369 0 -lex CSW24";
  peg_assert_single_cand("peg_1bag_pass", cgp, "pass",
                         /*single_bag_ordering=*/false, /*max_scenarios=*/0,
                         PEG_OPP_RATIONAL, /*out_spread=*/NULL);
}

// 2-in-bag, single candidate (highest-equity play) over the full 2-in-bag
// scenario enumeration. macondo "ACIDOTIc" board.
static void test_peg_main_2bag_single(void) {
  const char *cgp =
      "cgp 5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1V3/5N3L1E3/5G2VELDT2/5E3S5/"
      "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/"
      "3QUOIT1PINNER/4RENEGADE2P ACDIOT?/AIIIOSU 431/392 0 -lex CSW24";
  peg_assert_single_cand("peg_2bag_single", cgp, NULL,
                         /*single_bag_ordering=*/false, /*max_scenarios=*/0,
                         PEG_OPP_RATIONAL, /*out_spread=*/NULL);
}

// 3-in-bag, single scenario of a single candidate (a genuine random 3-in-bag
// position with both racks full). eval_bag_order pins the evaluation to the
// position's actual 3-tile bag ordering, so exactly one scenario runs.
static void test_peg_main_3bag_single(void) {
  const char *cgp =
      "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
      "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
      "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21";
  peg_assert_single_cand("peg_3bag_single", cgp, NULL,
                         /*single_bag_ordering=*/true, /*max_scenarios=*/1,
                         PEG_OPP_RATIONAL, /*out_spread=*/NULL);
}

// 4-in-bag, single scenario of a single candidate (a genuine random 4-in-bag
// position with both racks full). As above, eval_bag_order pins the evaluation
// to the position's actual 4-tile bag ordering.
static void test_peg_main_4bag_single(void) {
  const char *cgp =
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24";
  peg_assert_single_cand("peg_4bag_single", cgp, NULL,
                         /*single_bag_ordering=*/true, /*max_scenarios=*/1,
                         PEG_OPP_RATIONAL, /*out_spread=*/NULL);
}

// The greedy playouts of a candidate share their opening plies: its splits
// share the opponent's first reply by the opponent's rack, and one split's bag
// orderings share the mover's answer. Once the bag is empty, both rank by
// static equity, which reads the racks, so sharing holds only where those racks
// are fixed. Each scenario's value from the full enumeration must then equal
// the same scenario solved alone, with nothing shared. The candidate is the
// mover's highest-equity play placing tiles_played tiles, or the pass for 0.
// Every scenario is compared when there are at most max_pinned, else an even
// sample of them.
static void peg_assert_shared_plies_match(const char *name, const char *cgp,
                                          int tiles_played, int max_pinned) {
  Config *config = config_create_or_die("set -threads 2 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  ErrorStack *error_stack = error_stack_create();

  ValidatedMoves *vms = NULL;
  MoveList *gen_ml = NULL;
  const Move *cand = NULL;
  if (tiles_played == 0) {
    vms = validated_moves_create(game, game_get_player_on_turn_index(game),
                                 "pass", /*allow_phonies=*/false,
                                 /*allow_playthrough=*/true, error_stack);
    assert(error_stack_is_empty(error_stack));
    cand = validated_moves_get_move(vms, 0);
  } else {
    gen_ml = move_list_create(10000);
    const MoveGenArgs gen_args = {
        .game = game,
        .move_list = gen_ml,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_EQUITY,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&gen_args);
    for (int move_idx = 0; move_idx < move_list_get_count(gen_ml); move_idx++) {
      const Move *move = move_list_get_move(gen_ml, move_idx);
      if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
          move_get_tiles_played(move) == tiles_played &&
          (cand == NULL || move_get_equity(move) > move_get_equity(cand))) {
        cand = move;
      }
    }
    assert(cand != NULL);
  }
  const Move *only_moves[1] = {cand};

  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 2;
  args.time_budget_seconds = 60.0;
  args.only_moves = only_moves;
  args.n_only_moves = 1;
  args.opp_model = PEG_OPP_RATIONAL;
  args.include_per_scenario = true;
  PegResult enumerated;
  memset(&enumerated, 0, sizeof(enumerated));
  peg_solve(&args, &enumerated, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(enumerated.n_top_cands == 1);
  assert(enumerated.n_per_scenario > 0);

  const int stride =
      enumerated.n_per_scenario > max_pinned
          ? (enumerated.n_per_scenario + max_pinned - 1) / max_pinned
          : 1;
  int compared = 0;
  args.include_per_scenario = false;
  for (int row_idx = 0; row_idx < enumerated.n_per_scenario;
       row_idx += stride) {
    const PegPerScenario *row = &enumerated.per_scenario[row_idx];
    MachineLetter bag_order[MAX_BAG_SIZE];
    const int n_drawn =
        ld_str_to_mls(ld, row->drawn, false, bag_order, MAX_BAG_SIZE);
    assert(n_drawn >= 0);
    const int n_remaining =
        ld_str_to_mls(ld, row->remaining, false, bag_order + n_drawn,
                      (size_t)(MAX_BAG_SIZE - n_drawn));
    assert(n_remaining >= 0);
    args.eval_bag_order = bag_order;
    args.eval_bag_order_len = n_drawn + n_remaining;
    PegResult pinned;
    memset(&pinned, 0, sizeof(pinned));
    peg_solve(&args, &pinned, error_stack);
    assert(error_stack_is_empty(error_stack));
    assert(pinned.n_top_cands == 1);
    assert(pinned.top_cands[0].n_scenarios == 1);
    assert(pinned.top_cands[0].mean_spread == (double)row->mover_total);
    peg_result_destroy(&pinned);
    compared++;
  }
  printf("[%s] scenarios=%d compared=%d\n", name, enumerated.n_per_scenario,
         compared);

  peg_result_destroy(&enumerated);
  if (vms != NULL) {
    validated_moves_destroy(vms);
  }
  if (gen_ml != NULL) {
    move_list_destroy(gen_ml);
  }
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The cases where a shared ply meets an empty bag:
// - 2 in the bag, the mover passes: when the opponent's reply empties the bag,
//   the mover's shared answer ranks by equity, reading the opponent's rack,
//   which every ordering of the split fills with the same tiles;
// - 2 in the bag, a two-tile play empties it: the opponent's cached reply ranks
//   by equity, reading the mover's rack, which the opponent's rack fixes;
// - 3 in the bag, a one-tile play leaves two: as the first, with a draw first.
static void test_peg_greedy_shared_plies_match(void) {
  const char *two_in_bag =
      "cgp 5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1V3/5N3L1E3/5G2VELDT2/5E3S5/"
      "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/"
      "3QUOIT1PINNER/4RENEGADE2P ACDIOT?/AIIIOSU 431/392 0 -lex CSW24";
  const char *three_in_bag =
      "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
      "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
      "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21";
  peg_assert_shared_plies_match("peg_shared_2bag_pass", two_in_bag,
                                /*tiles_played=*/0, /*max_pinned=*/100);
  peg_assert_shared_plies_match("peg_shared_2bag_empties", two_in_bag,
                                /*tiles_played=*/2, /*max_pinned=*/100);
  peg_assert_shared_plies_match("peg_shared_3bag_one_tile", three_in_bag,
                                /*tiles_played=*/1, /*max_pinned=*/100);
}

// A short clock must bound the whole PEG solve, including worker setup and an
// in-flight stage-0 scenario. This 4-in-bag position has enough candidates and
// bag orderings to run well past the budget without the inner cancellation
// checks; the generous wall-clock assertion avoids scheduler flakes while
// still catching unbounded setup or scenario completion.
static void test_peg_short_budget_interrupts(void) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24");
  ErrorStack *error_stack = error_stack_create();
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = config_get_game(config);
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 4;
  args.time_budget_seconds = 0.05;
  args.opp_model = PEG_OPP_RATIONAL;

  Timer timer;
  ctimer_start(&timer);
  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  ctimer_stop(&timer);

  assert(error_stack_is_empty(error_stack));
  assert(ctimer_elapsed_seconds(&timer) < 1.0);
  peg_result_destroy(&result);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

enum {
  // How many candidates the greedy seed scores before it is stopped: fewer
  // than it keeps, so that every one it scored is in its result.
  PEG_STOPPED_SEED_SCORED = 5,
};

// user_data for peg_test_stop_seed_after.
typedef struct PegStoppedSeedContext {
  MovegenBudget *budget;
  int stop_after;
  int num_scored;
  // The candidates scored, in the order they were scored: room for stop_after.
  Move *scored_moves;
} PegStoppedSeedContext;

// Notes the candidate the greedy seed has just scored, and spends the solve's
// movegen budget once it has scored stop_after of them.
static void peg_test_stop_seed_after(int stage_idx, int cand_rank,
                                     const Move *cand, double win_pct,
                                     double mean_spread, int scen_done,
                                     int64_t completed_ns, bool reordered,
                                     void *user_data) {
  (void)cand_rank;
  (void)win_pct;
  (void)mean_spread;
  (void)scen_done;
  (void)completed_ns;
  (void)reordered;
  assert(stage_idx == 0);
  PegStoppedSeedContext *context = user_data;
  assert(context->num_scored < context->stop_after);
  move_copy(&context->scored_moves[context->num_scored], cand);
  context->num_scored++;
  if (context->num_scored == context->stop_after) {
    atomic_store(&context->budget->spent, context->budget->limit);
  }
}

// The top candidate of `result` that is the play `move`, or NULL when it has
// none.
static const PegRankedCand *peg_find_top_cand(const PegResult *result,
                                              const Move *move) {
  for (int cand_idx = 0; cand_idx < result->n_top_cands; cand_idx++) {
    const PegRankedCand *cand = &result->top_cands[cand_idx];
    if (compare_moves_without_equity(&cand->move, move, true) == -1) {
      return cand;
    }
  }
  return NULL;
}

// Runs the greedy seed alone on `game`, on one thread, protecting
// protected_move unless it is NULL, and stops it once it has scored stop_after
// candidates, which it copies to scored_moves in the order it scored them.
// What stops it is the calling thread's movegen budget, which a solve checks
// wherever it checks its deadline, and which the callback spends at that count
// of candidates, whatever generations they took: the seed stops at the same
// candidate on any machine, in any build. Asserts that a seed that has scored
// candidates keeps those, with their results, and no others.
static void peg_solve_stopped_seed(const Game *game,
                                   ThreadControl *thread_control,
                                   const Move *protected_move, int stop_after,
                                   Move *scored_moves, PegResult *result) {
  MovegenBudget budget;
  // A limit the seed's generations cannot reach: the budget is spent by the
  // callback, or here, for a seed that is to score no candidate.
  movegen_budget_init(&budget, UINT32_MAX);
  if (stop_after == 0) {
    atomic_store(&budget.spent, budget.limit);
  }
  PegStoppedSeedContext context = {
      .budget = &budget,
      .stop_after = stop_after,
      .num_scored = 0,
      .scored_moves = scored_moves,
  };
  const Move *protect_moves[1] = {protected_move};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = thread_control;
  args.num_threads = 1;
  args.greedy_seed_only = true;
  if (protected_move != NULL) {
    args.protect_moves = protect_moves;
    args.n_protect_moves = 1;
  }
  args.on_cand_done = peg_test_stop_seed_after;
  args.user_data = &context;

  ErrorStack *error_stack = error_stack_create();
  memset(result, 0, sizeof(*result));
  MovegenBudget *previous = gen_set_movegen_budget(&budget);
  peg_solve(&args, result, error_stack);
  (void)gen_set_movegen_budget(previous);
  assert(error_stack_is_empty(error_stack));
  assert(context.num_scored == stop_after);
  assert(result->last_completed_stage == 0);
  if (stop_after > 0) {
    assert(result->n_top_cands == stop_after);
  }
  for (int scored_idx = 0; scored_idx < stop_after; scored_idx++) {
    const PegRankedCand *kept =
        peg_find_top_cand(result, &scored_moves[scored_idx]);
    assert(kept != NULL);
    assert(kept->win_pct >= 0.0 && kept->win_pct <= 1.0);
    assert(kept->n_scenarios > 0);
  }
  error_stack_destroy(error_stack);
}

// The greedy seed scores any protected candidates first and the others in
// descending order of static equity, so one stopped early, which keeps only
// the candidates it has scored, keeps the highest-equity plays. (Generated
// moves come as a min-heap. That is not ascending order, but its first entry
// is the lowest-equity move, here the pass, and a high-equity move never
// rises toward the front, so a seed that scored the heap as it came and ran
// short of time would choose among mostly weak plays.) Three seeds on this
// candidate-rich 1-in-bag board:
// - stopped after a few candidates, it must have scored the plays of highest
//   equity, best first;
// - stopped before any, it must list the highest-equity plays unscored, best
//   first;
// - stopped after as many with the pass protected, it must have scored the
//   pass and then the plays of highest equity, best first: bringing a
//   protected candidate to the front must leave the others in their order.
static void test_peg_stopped_seed_keeps_top_equity(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  const Game *game = config_get_game(config);
  ThreadControl *thread_control = config_get_thread_control(config);

  // Every play in descending order of equity, as peg_solve lists them.
  MoveList *sorted_moves = move_list_create(PEG_CAND_LIST_CAP);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = sorted_moves,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  peg_generate_all_moves(&gen_args);
  move_list_sort_moves(sorted_moves);
  const int num_moves = move_list_get_count(sorted_moves);
  // The order shows only if some play is left unscored. The pass, which has
  // the lowest equity there is, comes last.
  assert(num_moves > PEG_STOPPED_SEED_SCORED);
  const Move *pass = move_list_get_move(sorted_moves, num_moves - 1);
  assert(move_get_type(pass) == GAME_EVENT_PASS);

  // Stopped after a few candidates.
  Move scored_moves[PEG_STOPPED_SEED_SCORED];
  PegResult scored;
  peg_solve_stopped_seed(game, thread_control, /*protected_move=*/NULL,
                         PEG_STOPPED_SEED_SCORED, scored_moves, &scored);
  for (int scored_idx = 0; scored_idx < PEG_STOPPED_SEED_SCORED; scored_idx++) {
    assert_moves_are_equal(&scored_moves[scored_idx],
                           move_list_get_move(sorted_moves, scored_idx));
  }

  // Stopped before any.
  PegResult unscored;
  peg_solve_stopped_seed(game, thread_control, /*protected_move=*/NULL,
                         /*stop_after=*/0, /*scored_moves=*/NULL, &unscored);
  assert(unscored.n_top_cands >= 1 && unscored.n_top_cands <= num_moves);
  for (int cand_idx = 0; cand_idx < unscored.n_top_cands; cand_idx++) {
    const PegRankedCand *cand = &unscored.top_cands[cand_idx];
    const Move *expected = move_list_get_move(sorted_moves, cand_idx);
    assert(cand->win_pct < 0.0);
    assert(move_get_equity(&cand->move) == move_get_equity(expected));
    assert_moves_are_equal(&cand->move, expected);
  }

  // Stopped after as many, with the pass protected.
  PegResult pass_protected;
  peg_solve_stopped_seed(game, thread_control, pass, PEG_STOPPED_SEED_SCORED,
                         scored_moves, &pass_protected);
  assert_moves_are_equal(&scored_moves[0], pass);
  for (int scored_idx = 1; scored_idx < PEG_STOPPED_SEED_SCORED; scored_idx++) {
    assert_moves_are_equal(&scored_moves[scored_idx],
                           move_list_get_move(sorted_moves, scored_idx - 1));
  }
  printf(
      "[peg_stopped_seed] moves=%d scored=%d unscored=%d pass_protected=%d\n",
      num_moves, scored.n_top_cands, unscored.n_top_cands,
      pass_protected.n_top_cands);

  peg_result_destroy(&pass_protected);
  peg_result_destroy(&unscored);
  peg_result_destroy(&scored);
  move_list_destroy(sorted_moves);
  config_destroy(config);
}

// Opponent modeling: rational vs pessimistic. Uses the 4-in-bag position with a
// single pinned bag ordering; the top candidate leaves the bag non-empty, so
// the opponent still draws and the opponent model actually drives the playout.
// The same candidate is scored under each model (two separate cases); the
// pessimistic mover spread must be <= the rational one — and here it is sharply
// worse — because the pessimistic opponent plays its worst-for-the-mover reply.
static void test_peg_main_opp_models(void) {
  const char *cgp =
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24";
  double rational = 0.0;
  double pessimistic = 0.0;
  peg_assert_single_cand("peg_opp_rational", cgp, NULL,
                         /*single_bag_ordering=*/true, /*max_scenarios=*/1,
                         PEG_OPP_RATIONAL, &rational);
  peg_assert_single_cand("peg_opp_pessimistic", cgp, NULL,
                         /*single_bag_ordering=*/true, /*max_scenarios=*/1,
                         PEG_OPP_PESSIMISTIC, &pessimistic);
  // A pessimistic opponent never helps the mover relative to a rational one.
  assert(pessimistic <= rational + 1e-6);
  printf("[peg_opp_models] rational_spread=%+.3f pessimistic_spread=%+.3f\n",
         rational, pessimistic);
}

// Run a macondo PEG position. move_str != NULL restricts the solve to that
// candidate (only_moves), found by matching its rendered text; move_str2 adds a
// second only-solve candidate (so the halving stages can run, which a lone
// candidate skips). move_str == NULL runs full move generation.
// redistribute_bag > 0 first converts an empty-opponent-rack macondo CGP into a
// genuine N-in-bag position. single_ordering pins the position's (sorted) bag
// as the only scenario — a single (candidate, scenario) slice. expect_best,
// when non-NULL, must be a substring of the published best move's text. The top
// candidate's win/spread are returned via the out params (NULL to ignore).
static void peg_macondo_case(const char *name, const char *cgp,
                             const char *move_str, const char *move_str2,
                             int redistribute_bag, bool single_ordering,
                             PegOppModel opp_model, double time_budget,
                             const char *expect_best, double *out_win,
                             double *out_spread) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);
  const int mover_idx = game_get_player_on_turn_index(game);
  const Board *board = game_get_board(game);
  const LetterDistribution *ld = game_get_ld(game);
  if (redistribute_bag > 0) {
    peg_redistribute_bag_to_opp(game, mover_idx, redistribute_bag);
  }

  ErrorStack *error_stack = error_stack_create();
  MoveList *gen_ml = NULL;
  const Move *only_moves[2];
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 4;
  args.time_budget_seconds = time_budget;
  args.opp_model = opp_model;
  // For a full-movegen solve, a short halving cascade reaches the endgame-leaf
  // verdict on the few real contenders without evaluating the deep stages over
  // dozens of also-rans — plenty for these decisive positions and far faster.
  static const int kShortCascade[] = {4, 2};
  if (move_str == NULL) {
    args.stage_top_k = kShortCascade;
    args.num_stages = 2;
  }
  if (move_str != NULL) {
    // Find the candidate by its rendered text rather than parsing a move
    // string — robust to playthrough/coordinate input quirks (e.g. a move
    // that opens with a played-through tile like "6F (A)X(E)").
    gen_ml = move_list_create(4096);
    const MoveGenArgs gen_args = {
        .game = game,
        .move_list = gen_ml,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_EQUITY,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&gen_args);
    const int n_gen = move_list_get_count(gen_ml);
    const char *targets[2] = {move_str, move_str2};
    const int n_targets = (move_str2 != NULL) ? 2 : 1;
    StringBuilder *msb = string_builder_create();
    for (int t = 0; t < n_targets; t++) {
      const Move *found = NULL;
      for (int i = 0; i < n_gen && found == NULL; i++) {
        const Move *m = move_list_get_move(gen_ml, i);
        string_builder_clear(msb);
        string_builder_add_move(msb, board, m, ld, false);
        if (strings_equal(string_builder_peek(msb), targets[t])) {
          found = m;
        }
      }
      if (found == NULL) {
        log_fatal("[%s] candidate '%s' was not generated", name, targets[t]);
      }
      only_moves[t] = found;
    }
    string_builder_destroy(msb);
    args.only_moves = only_moves;
    args.n_only_moves = n_targets;
  }
  MachineLetter bag_order[MAX_BAG_SIZE];
  if (single_ordering) {
    const int n_bag = bag_peek_tiles(game_get_bag(game), bag_order);
    for (int i = 1; i < n_bag; i++) {
      const MachineLetter key = bag_order[i];
      int j = i - 1;
      while (j >= 0 && bag_order[j] > key) {
        bag_order[j + 1] = bag_order[j];
        j--;
      }
      bag_order[j + 1] = key;
    }
    args.eval_bag_order = bag_order;
    args.eval_bag_order_len = n_bag;
  }

  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(result.n_top_cands >= 1);
  const PegRankedCand *top = &result.top_cands[0];

  StringBuilder *best_sb = string_builder_create();
  string_builder_add_move(best_sb, board, &result.best_move, ld, false);
  const char *best_txt = string_builder_peek(best_sb);
  if (expect_best != NULL && strstr(best_txt, expect_best) == NULL) {
    log_fatal("[%s] best move '%s' does not contain expected '%s'", name,
              best_txt, expect_best);
  }
  printf("[%s] best=%s win=%.4f spread=%+.3f scen=%d\n", name, best_txt,
         top->win_pct, top->mean_spread, top->n_scenarios);
  if (out_win != NULL) {
    *out_win = top->win_pct;
  }
  if (out_spread != NULL) {
    *out_spread = top->mean_spread;
  }

  string_builder_destroy(best_sb);
  if (gen_ml != NULL) {
    move_list_destroy(gen_ml);
  }
  error_stack_destroy(error_stack);
  peg_result_destroy(&result);
  config_destroy(config);
}

// macondo TestStraightforward1PEG: the well-studied 1-in-bag where 13L ONYX
// wins 7.5/8 endgames (ties only when the bag tile is the Y), beating the
// higher-scoring 13L OXY. Only-solve those two candidates (macondo's multi
// `-only-solve` workflow); two candidates let the halving stages evaluate ONYX
// at exact endgame fidelity (a lone only-move would fall back to the greedy
// stage-0 leaf and report ~0.625, not the studied 7.5/8). ONYX empties the
// one-tile bag, so its scenarios are exact endgames and the win matches
// macondo's 7.5/8 = 0.9375 exactly.
static void test_peg_macondo_only_onyx(void) {
  const char *cgp =
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20";
  double win = 0.0;
  // No time limit (budget 0 = unbounded): this case asserts an EXACT endgame
  // value (7.5/8 = 0.9375), which is only produced when the halving stage runs
  // to full fidelity. Any wall-clock cap could truncate the deep stage on a
  // slow (ASAN/instrumented) build and drop the result to the ~0.625
  // greedy-stage-0 fallback. The position is small and deterministic, so the
  // solve terminates on its own (sub-second on a release build).
  peg_macondo_case("peg_macondo_only_onyx", cgp, "13L ONYX", "13L OXY",
                   /*redistribute_bag=*/0, /*single_ordering=*/false,
                   PEG_OPP_RATIONAL, /*time_budget=*/0.0,
                   /*expect_best=*/"13L ONYX", &win, /*out_spread=*/NULL);
  assert(win >= (7.5 / 8.0) - 0.005 && win <= (7.5 / 8.0) + 0.005); // 0.9375
}

// Full PEG solve of `cgp` on `num_threads` workers through a short cascade that
// reaches exact endgame stages, rendered one ranked candidate per line (move,
// win%, spread, tallies, scenarios). Timing is left out so solves compare.
static char *peg_shared_tt_table(const char *cgp, int num_threads) {
  Config *config = config_create_or_die("set -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  const Game *game = config_get_game(config);
  static const int kCascade[] = {8, 4, 2};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = num_threads;
  args.stage_top_k = kCascade;
  args.num_stages = (int)(sizeof(kCascade) / sizeof(kCascade[0]));
  ErrorStack *error_stack = error_stack_create();
  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(result.last_completed_stage == args.num_stages);
  assert(!result.last_stage_partial);
  StringBuilder *table = string_builder_create();
  for (int cand_idx = 0; cand_idx < result.n_top_cands; cand_idx++) {
    const PegRankedCand *cand = &result.top_cands[cand_idx];
    string_builder_add_move(table, game_get_board(game), &cand->move,
                            game_get_ld(game), false);
    string_builder_add_formatted_string(
        table, " %.9f %.9f %lld %lld %lld %d\n", cand->win_pct,
        cand->mean_spread, (long long)cand->weight_sum,
        (long long)cand->win_count, (long long)cand->tie_count,
        cand->n_scenarios);
  }
  char *rendered = string_builder_dump(table, NULL);
  string_builder_destroy(table);
  peg_result_destroy(&result);
  error_stack_destroy(error_stack);
  config_destroy(config);
  return rendered;
}

// Every worker of a solve shares one endgame transposition table, so leaf
// solves running concurrently on different workers read and write the same
// entries. Entries are keyed by the whole endgame position (board, both racks,
// side to move, scoreless turns), so sharing must not change a single value:
// the multi-worker tables match the single-worker one exactly, at 1 and 2
// tiles in the bag.
static void test_peg_shared_endgame_tt_matches_single_worker(void) {
  const char *cgps[] = {
      // macondo TestStraightforward1PEG (1 in the bag).
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20",
      // macondo TestTwoInBagSingleMove (2 in the bag).
      "cgp 1T13/1W3Q9/VERB1U9/1E1OPIUM5C1/1LAWIN1I5O1/1Y3A1E5R1/7V4NO1/"
      "NOTArIZE1C2UN1/6ODAH2LA1/3TAHA2I2LED/2JUT4R2A1O/3G5P4D/3R3BrIEFING/"
      "3I5L4E/3K2DESYNES1M AEFGSTX/EEIOOST 370/341 0 -lex CSW21",
  };
  const int num_cgps = (int)(sizeof(cgps) / sizeof(cgps[0]));
  const int thread_counts[] = {4, 8};
  const int num_thread_counts =
      (int)(sizeof(thread_counts) / sizeof(thread_counts[0]));
  for (int cgp_idx = 0; cgp_idx < num_cgps; cgp_idx++) {
    char *single = peg_shared_tt_table(cgps[cgp_idx], 1);
    for (int count_idx = 0; count_idx < num_thread_counts; count_idx++) {
      char *multi =
          peg_shared_tt_table(cgps[cgp_idx], thread_counts[count_idx]);
      if (!strings_equal(single, multi)) {
        log_fatal("PEG table on %d workers differs from 1 worker:\n%s\nvs\n%s",
                  thread_counts[count_idx], multi, single);
      }
      free(multi);
    }
    free(single);
  }
}

// macondo Test1PEGPass: a French (FRA20) 1-in-bag where passing is best (W-L-D
// 5-2-1). The macondo CGP stores an empty opponent rack, so redistribute to a
// genuine 1-in-bag, then a full solve must rank the pass first.
static void test_peg_macondo_french_pass(void) {
  const char *cgp =
      "cgp 11ONZE/10J2O1/8A1E1DO1/7QUETEE1H/10E1F1U/8ECUMERA/8C1R1TIR/"
      "7WOKS2ET/6DUR6/5G2N1M4/4HALLALiS3/1G1P1P1OM1XI3/VIVONS1BETEL3/"
      "IF1N3AS1RYAL1/ETUDIAIS7 AEINRST/ 301/300 0 -lex FRA20";
  peg_macondo_case("peg_macondo_french_pass", cgp, /*move_str=*/NULL,
                   /*move_str2=*/NULL, /*redistribute_bag=*/1,
                   /*single_ordering=*/false, PEG_OPP_RATIONAL,
                   /*time_budget=*/5.0,
                   /*expect_best=*/"pass", /*out_win=*/NULL,
                   /*out_spread=*/NULL);
}

// macondo TestTwoInBagSingleMove: 2-in-bag, 6F (A)X(E) wins 70/72 = 0.9722 of
// the bag permutations. Scored over the full 2-bag enumeration as the single
// candidate; the win matches macondo's 70/72 exactly.
static void test_peg_macondo_axe(void) {
  const char *cgp =
      "cgp 1T13/1W3Q9/VERB1U9/1E1OPIUM5C1/1LAWIN1I5O1/1Y3A1E5R1/7V4NO1/"
      "NOTArIZE1C2UN1/6ODAH2LA1/3TAHA2I2LED/2JUT4R2A1O/3G5P4D/3R3BrIEFING/"
      "3I5L4E/3K2DESYNES1M AEFGSTX/EEIOOST 370/341 0 -lex CSW21";
  double win = 0.0;
  // No time limit (budget 0 = unbounded): asserts an EXACT value (70/72), only
  // produced when the full 2-bag enumeration runs to fidelity. A wall-clock cap
  // could truncate the deep stage on a slow build and drop the win, failing the
  // assertion. This is a 2-in-bag position (heavier than the 1-in-bag onyx
  // case), so it is the most cap-exposed of the macondo cases. (Measured: the
  // solve completes in ~0.07s on a release build, so the old 5s cap was never
  // actually hit in CI -- it was only latent risk on slow/instrumented builds.)
  peg_macondo_case("peg_macondo_axe", cgp, "6F (A)X(E)", /*move_str2=*/NULL,
                   /*redistribute_bag=*/0, /*single_ordering=*/false,
                   PEG_OPP_RATIONAL, /*time_budget=*/0.0, /*expect_best=*/NULL,
                   &win, /*out_spread=*/NULL);
  assert(win >= (70.0 / 72.0) - 0.005 && win <= (70.0 / 72.0) + 0.005);
}

// macondo manual Position #2: 13M P(AH). A single (candidate, scenario) slice —
// the candidate evaluated against one pinned bag ordering under the pessimistic
// (macondo-style) opponent model.
static void test_peg_macondo_pah_slice(void) {
  const char *cgp =
      "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
      "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
      "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21";
  peg_macondo_case("peg_macondo_pah_slice", cgp, "13M P(AH)",
                   /*move_str2=*/NULL, /*redistribute_bag=*/0,
                   /*single_ordering=*/true, PEG_OPP_PESSIMISTIC,
                   /*time_budget=*/5.0,
                   /*expect_best=*/"P(AH)", /*out_win=*/NULL,
                   /*out_spread=*/NULL);
}

// macondo manual Position #1: 2L P(O)ND. The macondo CGP has an empty opponent
// rack, so redistribute to a genuine 4-in-bag, then evaluate the candidate
// against one pinned bag ordering (a single slice) under the pessimistic model.
static void test_peg_macondo_pond_slice(void) {
  const char *cgp =
      "cgp 12D2/1U10O2/1p10L2/1R1C3KANJIS2/1I1O3A2U4/1G1T3I2I4/1H1E3Z2C1LOO/"
      "1TED3E1BYWORD/2Q4N3AXE1/1RuBIGOS3I3/F1A5WEAVE2/O1T8E3/V1E5LOURY2/"
      "ENSNARL2HM4/A6TEMP4 DEFNNPT/ 394/365 0 -lex NWL20";
  peg_macondo_case("peg_macondo_pond_slice", cgp, "2L P(O)ND",
                   /*move_str2=*/NULL, /*redistribute_bag=*/4,
                   /*single_ordering=*/true, PEG_OPP_PESSIMISTIC,
                   /*time_budget=*/5.0,
                   /*expect_best=*/"P(O)ND", /*out_win=*/NULL,
                   /*out_spread=*/NULL);
}

// True if any of the result's top candidates renders as `text`.
static bool peg_top_cands_contains(const PegResult *result, const Board *board,
                                   const LetterDistribution *ld,
                                   const char *text) {
  StringBuilder *sb = string_builder_create();
  bool found = false;
  for (int i = 0; i < result->n_top_cands && !found; i++) {
    string_builder_clear(sb);
    string_builder_add_move(sb, board, &result->top_cands[i].move, ld, false);
    found = strings_equal(string_builder_peek(sb), text);
  }
  string_builder_destroy(sb);
  return found;
}

// True if no move appears twice in the result's graded ranking.
static bool peg_graded_cands_are_distinct(const PegResult *result) {
  for (int cand_idx = 0; cand_idx < result->n_graded; cand_idx++) {
    for (int other_idx = cand_idx + 1; other_idx < result->n_graded;
         other_idx++) {
      if (compare_moves_without_equity(&result->graded_cands[cand_idx].move,
                                       &result->graded_cands[other_idx].move,
                                       true) == -1) {
        return false;
      }
    }
  }
  return true;
}

// True if each fidelity tier of the graded ranking is in rank order: by
// descending win% with mean spread breaking only exact ties, as peg_solve
// ranks them.
static bool peg_graded_tiers_are_ranked(const PegResult *result) {
  for (int cand_idx = 1; cand_idx < result->n_graded; cand_idx++) {
    if (result->graded_fidelity[cand_idx] !=
        result->graded_fidelity[cand_idx - 1]) {
      continue;
    }
    const PegRankedCand *higher = &result->graded_cands[cand_idx - 1];
    const PegRankedCand *lower = &result->graded_cands[cand_idx];
    if (higher->win_pct < lower->win_pct - 1e-9) {
      return false;
    }
    if (higher->win_pct <= lower->win_pct + 1e-9 &&
        higher->mean_spread < lower->mean_spread) {
      return false;
    }
  }
  return true;
}

enum {
  // How many candidates the stage after the greedy seed keeps.
  PEG_STAGE_ORDER_TOP_K = 4,
  // The candidates and halving stages of the held-leader solves.
  PEG_LEADER_HOLD_CANDS = 3,
  PEG_LEADER_HOLD_STAGES = 2,
};

// user_data for peg_test_note_stage_order.
typedef struct PegStageOrderContext {
  int num_scored;
  // The candidates the first halving stage scored, in the order it scored
  // them: the kept ones and one protected.
  Move scored_moves[PEG_STAGE_ORDER_TOP_K + 1];
} PegStageOrderContext;

// Notes each candidate the first halving stage has scored.
static void peg_test_note_stage_order(int stage_idx, int cand_rank,
                                      const Move *cand, double win_pct,
                                      double mean_spread, int scen_done,
                                      int64_t completed_ns, bool reordered,
                                      void *user_data) {
  (void)cand_rank;
  (void)win_pct;
  (void)mean_spread;
  (void)scen_done;
  (void)completed_ns;
  (void)reordered;
  if (stage_idx != 1) {
    return;
  }
  PegStageOrderContext *context = user_data;
  assert(context->num_scored < PEG_STAGE_ORDER_TOP_K + 1);
  move_copy(&context->scored_moves[context->num_scored], cand);
  context->num_scored++;
}

// A solve whose movegen budget is spent before it has scored a candidate has
// no result to refine: it must report the greedy seed as its last stage and
// list its candidates unscored, best static equity first, as a seed-only
// solve does. (The halving stages used to run anyway, score nothing, and pass
// for complete, so the solve reported its deepest stage with every candidate
// at a 0% win rate over no scenarios.)
static void test_peg_spent_budget_reports_unscored(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  const Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();

  MovegenBudget budget;
  movegen_budget_init(&budget, UINT32_MAX);
  atomic_store(&budget.spent, budget.limit);
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 1;
  PegResult result;
  memset(&result, 0, sizeof(result));
  MovegenBudget *previous = gen_set_movegen_budget(&budget);
  peg_solve(&args, &result, error_stack);
  (void)gen_set_movegen_budget(previous);
  assert(error_stack_is_empty(error_stack));

  assert(result.last_completed_stage == 0);
  assert(result.n_top_cands >= 1);
  for (int cand_idx = 0; cand_idx < result.n_top_cands; cand_idx++) {
    const PegRankedCand *cand = &result.top_cands[cand_idx];
    assert(cand->win_pct < 0.0);
    assert(cand->n_scenarios == 0);
    if (cand_idx > 0) {
      assert(move_get_equity(&cand->move) <=
             move_get_equity(&result.top_cands[cand_idx - 1].move));
    }
  }

  peg_result_destroy(&result);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// A halving stage scores its candidates in the order the stage before ranked
// them, and one cut short keeps only those it scored. A protected candidate
// that the cut would have dropped is scored right after the leader, and
// bringing it forward must leave the others in their ranking: were it swapped
// with another, that one would be scored last and a stage cut short would drop
// it first. On this candidate-rich 1-in-bag board, on one thread, the stage
// after the greedy seed must score the leader, then the pass, protected, and
// then the other kept candidates in the order an unprotected solve scores
// them.
static void test_peg_protected_keeps_stage_order(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  const Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();

  static const int stage_top_k[] = {PEG_STAGE_ORDER_TOP_K};
  PegStageOrderContext plain_context = {.num_scored = 0};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 1;
  args.stage_top_k = stage_top_k;
  args.num_stages = 1;
  args.on_cand_done = peg_test_note_stage_order;
  args.user_data = &plain_context;

  PegResult plain;
  memset(&plain, 0, sizeof(plain));
  peg_solve(&args, &plain, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(plain_context.num_scored == PEG_STAGE_ORDER_TOP_K);

  // The pass does not survive the cut on this board, so protecting it adds a
  // candidate to the stage.
  Move pass;
  move_set_as_pass(&pass);
  for (int scored_idx = 0; scored_idx < PEG_STAGE_ORDER_TOP_K; scored_idx++) {
    assert(move_get_type(&plain_context.scored_moves[scored_idx]) !=
           GAME_EVENT_PASS);
  }

  const Move *protect_moves[1] = {&pass};
  PegStageOrderContext protected_context = {.num_scored = 0};
  args.protect_moves = protect_moves;
  args.n_protect_moves = 1;
  args.user_data = &protected_context;
  PegResult pass_protected;
  memset(&pass_protected, 0, sizeof(pass_protected));
  peg_solve(&args, &pass_protected, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(protected_context.num_scored == PEG_STAGE_ORDER_TOP_K + 1);
  assert_moves_are_equal(&protected_context.scored_moves[0],
                         &plain_context.scored_moves[0]);
  assert(move_get_type(&protected_context.scored_moves[1]) == GAME_EVENT_PASS);
  for (int scored_idx = 1; scored_idx < PEG_STAGE_ORDER_TOP_K; scored_idx++) {
    assert_moves_are_equal(&protected_context.scored_moves[scored_idx + 1],
                           &plain_context.scored_moves[scored_idx]);
  }

  peg_result_destroy(&pass_protected);
  peg_result_destroy(&plain);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

typedef struct PegStageLeaderCutContext {
  ThreadControl *thread_control;
  // The stage's index of the candidate whose first scored scenario stops the
  // solve.
  int stop_at_rank;
  bool interrupted;
} PegStageLeaderCutContext;

// Interrupts the solve once the first halving stage has scored a scenario of
// the candidate at stop_at_rank, leaving that candidate unfinished.
static void peg_test_cut_stage_at_rank(int stage_idx, int cand_rank,
                                       int scenario_idx, int32_t value,
                                       int64_t weight, void *user_data) {
  (void)scenario_idx;
  (void)value;
  (void)weight;
  PegStageLeaderCutContext *context = user_data;
  if (stage_idx == 1 && cand_rank == context->stop_at_rank &&
      !context->interrupted) {
    context->interrupted = true;
    thread_control_set_status(context->thread_control,
                              THREAD_CONTROL_STATUS_USER_INTERRUPT);
  }
}

// A halving stage scores the previous stage's leader first and protected
// stragglers right after it. Two protected stragglers on this 1-in-bag board,
// on one thread, give the first halving stage five candidates; cut after it
// has scored two, it must have scored the leader and one protected play, and
// keep both. (Had it scored the protected plays first, it would have kept
// those two and dropped the leader.)
static void test_peg_partial_stage_keeps_leader(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  const Game *game = config_get_game(config);
  ThreadControl *thread_control = config_get_thread_control(config);
  ErrorStack *error_stack = error_stack_create();

  // The greedy seed's ranking: its leader leads the first halving stage, and
  // its two lowest-ranked plays do not survive a top-4 cut.
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = thread_control;
  args.num_threads = 1;
  args.greedy_seed_only = true;
  PegResult seed;
  memset(&seed, 0, sizeof(seed));
  peg_solve(&args, &seed, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(seed.n_top_cands > PEG_STAGE_ORDER_TOP_K + 2);
  const Move *leader = &seed.top_cands[0].move;
  const Move *protect_moves[2] = {&seed.top_cands[seed.n_top_cands - 2].move,
                                  &seed.top_cands[seed.n_top_cands - 1].move};

  static const int stage_top_k[] = {PEG_STAGE_ORDER_TOP_K};
  PegStageLeaderCutContext context = {
      .thread_control = thread_control,
      .stop_at_rank = 2,
      .interrupted = false,
  };
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = thread_control;
  args.num_threads = 1;
  args.stage_top_k = stage_top_k;
  args.num_stages = 1;
  args.protect_moves = protect_moves;
  args.n_protect_moves = 2;
  args.on_scenario_done = peg_test_cut_stage_at_rank;
  args.user_data = &context;
  PegResult cut;
  memset(&cut, 0, sizeof(cut));
  peg_solve(&args, &cut, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(context.interrupted);
  assert(cut.last_completed_stage == 1);
  assert(cut.last_stage_partial);
  assert(cut.n_top_cands == 2);
  assert(peg_find_top_cand(&cut, leader) != NULL);
  assert(peg_find_top_cand(&cut, protect_moves[0]) != NULL ||
         peg_find_top_cand(&cut, protect_moves[1]) != NULL);

  peg_result_destroy(&cut);
  peg_result_destroy(&seed);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Exercises PegArgs.protect_moves ("pnoprune", like the simmer's snoprune): a
// candidate the cascade's top-K cut would normally drop is force-carried into
// the final ranking when listed as protected. Runs the same short {2}-cascade
// solve twice on a candidate-rich 1-in-bag board — once plain, once protecting
// a move that the plain solve pruned — and asserts the move is absent without
// protection and present with it.
static void test_peg_main_pnoprune(void) {
  const char *cgp =
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20";
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);
  const Board *board = game_get_board(game);
  const LetterDistribution *ld = game_get_ld(game);
  ErrorStack *error_stack = error_stack_create();

  // Every legal play, equity-sorted, to draw a protectable straggler from.
  MoveList *gen_ml = move_list_create(4096);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = gen_ml,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  const int n_gen = move_list_get_count(gen_ml);
  assert(n_gen > 3);

  // Keep only the top 2 candidates each stage, so most plays are pruned.
  static const int stage_top_k[] = {2};
  PegArgs base;
  memset(&base, 0, sizeof(base));
  base.game = game;
  base.thread_control = config_get_thread_control(config);
  base.num_threads = 4;
  base.time_budget_seconds = 10.0;
  base.stage_top_k = stage_top_k;
  base.num_stages = 1;

  // Plain solve (no protection): its top_cands are the un-protected survivors.
  PegResult plain;
  memset(&plain, 0, sizeof(plain));
  peg_solve(&base, &plain, error_stack);
  assert(error_stack_is_empty(error_stack));

  // Pick a generated move that the plain solve pruned (not in its top_cands).
  char weak_text[64] = {0};
  const Move *weak = NULL;
  StringBuilder *sb = string_builder_create();
  for (int i = 0; i < n_gen && weak == NULL; i++) {
    const Move *m = move_list_get_move(gen_ml, i);
    string_builder_clear(sb);
    string_builder_add_move(sb, board, m, ld, false);
    if (!peg_top_cands_contains(&plain, board, ld, string_builder_peek(sb))) {
      weak = m;
      (void)snprintf(weak_text, sizeof(weak_text), "%s",
                     string_builder_peek(sb));
    }
  }
  string_builder_destroy(sb);
  assert(weak != NULL);

  // Same solve, now protecting the pruned move.
  const Move *protect[1] = {weak};
  PegArgs prot = base;
  prot.protect_moves = protect;
  prot.n_protect_moves = 1;
  PegResult protected_result;
  memset(&protected_result, 0, sizeof(protected_result));
  peg_solve(&prot, &protected_result, error_stack);
  assert(error_stack_is_empty(error_stack));

  // Pruned without protection, carried into the final ranking with it.
  assert(!peg_top_cands_contains(&plain, board, ld, weak_text));
  assert(peg_top_cands_contains(&protected_result, board, ld, weak_text));
  printf("[peg_pnoprune] protected '%s' carried: plain n=%d, protected n=%d\n",
         weak_text, plain.n_top_cands, protected_result.n_top_cands);
  assert(protected_result.n_top_cands == stage_top_k[0] + 1);

  // A protected move that already ranks in the top-K must not take one of the
  // K slots: protecting the plain leader still carries K unprotected moves.
  const Move *protect_leader[1] = {&plain.top_cands[0].move};
  PegArgs leader_args = base;
  leader_args.protect_moves = protect_leader;
  leader_args.n_protect_moves = 1;
  PegResult leader_result;
  memset(&leader_result, 0, sizeof(leader_result));
  peg_solve(&leader_args, &leader_result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(leader_result.n_top_cands == stage_top_k[0] + 1);
  peg_result_destroy(&leader_result);

  // With two stages the protected move can rank below the second cut by more
  // than one place. Every candidate that reached the second stage must then be
  // graded exactly once: the protected move must not leave a stale copy in the
  // dropped tail, and the candidate it displaces must not be lost.
  // Protect the lowest-equity play, so it trails the field after both cuts.
  const Move *weakest = move_list_get_move(gen_ml, n_gen - 1);
  StringBuilder *weakest_sb = string_builder_create();
  string_builder_add_move(weakest_sb, board, weakest, ld, false);
  const Move *protect_weakest[1] = {weakest};
  static const int two_stage_top_k[] = {4, 2};
  PegArgs two_stage = prot;
  two_stage.protect_moves = protect_weakest;
  two_stage.stage_top_k = two_stage_top_k;
  two_stage.num_stages = 2;
  PegResult two_stage_result;
  memset(&two_stage_result, 0, sizeof(two_stage_result));
  peg_solve(&two_stage, &two_stage_result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(peg_top_cands_contains(&two_stage_result, board, ld,
                                string_builder_peek(weakest_sb)));
  assert(peg_graded_cands_are_distinct(&two_stage_result));
  assert(peg_graded_tiers_are_ranked(&two_stage_result));
  assert(two_stage_result.n_graded == two_stage_top_k[0] + 1);
  string_builder_destroy(weakest_sb);
  peg_result_destroy(&two_stage_result);

  peg_result_destroy(&plain);
  peg_result_destroy(&protected_result);
  move_list_destroy(gen_ml);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Drives the `peg` CLI command end to end through the config command path
// (load_and_exec_config_or_die), exercising the pegonly positional / -pegpess
// / -pegstride knobs and config_get_peg_result. The onyx board with pegonly
// restricted to ONYX + OXY must publish 13L ONYX (the studied 7.5/8 = 0.9375
// verdict).
static void test_peg_main_cli(void) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  // `only` restricts the candidates to the moves in the second positional:
  // space-free UCGI moves, the period is the in-move separator. It is
  // per-invocation (not persisted), so every `peg` call below repeats it.
  load_and_exec_config_or_die(config, "peg only 13L.ONYX,13L.OXY");

  const Game *game = config_get_game(config);
  const PegResult *result = config_get_peg_result(config);
  assert(result->last_completed_stage >= 0);
  StringBuilder *best = string_builder_create();
  string_builder_add_move(best, game_get_board(game), &result->best_move,
                          game_get_ld(game), false);
  assert(strings_equal(string_builder_peek(best), "13L ONYX"));
  string_builder_destroy(best);
  const double onyx_win = result->best_win;
  assert(onyx_win >= 0.9); // 7.5/8 = 0.9375

  // -pegplies sets the complete solve's endgame depth: end (or 0) searches
  // to the end of the game, and a depth outside 0..PEG_EXHAUSTIVE_PLIES or
  // a word other than end is rejected.
  PegArgs peg_args;
  config_fill_peg_args(config, &peg_args);
  assert(peg_args.exhaustive_plies == 3);
  load_and_exec_config_or_die(config, "set -pegplies end");
  config_fill_peg_args(config, &peg_args);
  assert(peg_args.exhaustive_plies == 0);
  assert(peg_args.nested_emptier_ply_cap == PEG_EXHAUSTIVE_PLIES);
  load_and_exec_config_or_die(config, "set -pegplies 6");
  config_fill_peg_args(config, &peg_args);
  assert(peg_args.exhaustive_plies == 6);
  assert(peg_args.nested_emptier_ply_cap == 6);
  const char *bad_plies[] = {"set -pegplies -1", "set -pegplies 26",
                             "set -pegplies deep"};
  for (int bad_idx = 0; bad_idx < 3; bad_idx++) {
    ErrorStack *plies_errors = error_stack_create();
    config_load_command(config, bad_plies[bad_idx], plies_errors);
    assert(!error_stack_is_empty(plies_errors));
    error_stack_destroy(plies_errors);
  }
  // A 2-ply complete solve runs its one stage at 2 plies.
  load_and_exec_config_or_die(config, "set -pegplies 2");
  load_and_exec_config_or_die(config, "peg only 13L.ONYX,13L.OXY");
  const PegResult *two_ply = config_get_peg_result(config);
  assert(two_ply->last_completed_stage == 1);
  assert(two_ply->n_stage_history == 2);
  assert(two_ply->stage_history[1].fidelity_plies == 2);

  // The -pegpess / -pegstride / -pegtopk knobs parse and run (still restricted
  // to the two pegonly candidates, so this stays fast).
  load_and_exec_config_or_die(config,
                              "set -pegpess true -pegstride 1 -pegtopk 4,2");
  load_and_exec_config_or_die(config, "peg only 13L.ONYX,13L.OXY");
  assert(config_get_peg_result(config)->last_completed_stage >= 0);

  printf("[peg_cli] pegonly best=13L ONYX win=%.4f\n", onyx_win);
  config_destroy(config);
}

// A complete solve with more than one thread solves the seed's best candidate
// first and the rest at once, one per thread, against the best finished so
// far. Its answer must be the one-thread solve's: the same best move with the
// same counts, every other candidate cut below it, and the best's outcomes
// captured.
static void test_peg_complete_threads_match(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config, "cgp 13R1/12MA1/12OB1/11OHIA/11FACE/9Q1LI1R/2VUG1SIDECAR1A/"
              "3PALEO1ERG2D/4BOX2MI3I/6TENANT1ZO/10I2L1/7FOUND1O1/8UNGIRT1/"
              "2NyLONED4Y1/AJEE1KAT3WEST EEHISTY/ 364/387 0 -lex CSW24");
  const char *threads[] = {"1", "4"};
  PegRankedCand best[2];
  for (int run_idx = 0; run_idx < 2; run_idx++) {
    char *command = get_formatted_string(
        "peg only 11C.YITES,11E.YES,12N.OY,14N.YE -pegplies 1 -threads %s",
        threads[run_idx]);
    load_and_exec_config_or_die(config, command);
    free(command);
    const PegResult *result = config_get_peg_result(config);
    assert(result->n_top_cands == 4);
    best[run_idx] = result->top_cands[0];
    assert(!best[run_idx].cut);
    for (int cand_idx = 1; cand_idx < result->n_top_cands; cand_idx++) {
      const PegRankedCand *cand = &result->top_cands[cand_idx];
      assert(cand->cut);
      assert(cand->win_pct < best[run_idx].win_pct);
    }
    assert(result->n_per_scenario > 0);
  }
  const Game *game = config_get_game(config);
  StringBuilder *move_sb = string_builder_create();
  string_builder_add_move(move_sb, game_get_board(game), &best[1].move,
                          game_get_ld(game), false);
  assert(strings_equal(string_builder_peek(move_sb), "11C YITES"));
  string_builder_destroy(move_sb);
  assert(best[0].win_count == best[1].win_count);
  assert(best[0].tie_count == best[1].tie_count);
  assert(best[0].weight_sum == best[1].weight_sum);
  assert(best[0].win_count == 34 && best[0].tie_count == 0);
  config_destroy(config);
}

// With few candidates and several threads the workers run out of queued work
// inside a nested search, and idle ones take over part of its loops. The
// solve's results must be the one-thread solve's.
static void test_peg_nested_lending_matches(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config, "cgp 1T13/1W3Q9/VERB1U9/1E1OPIUM5C1/1LAWIN1I5O1/1Y3A1E5R1/"
              "7V4NO1/NOTArIZE1C2UN1/6ODAH2LA1/3TAHA2I2LED/2JUT4R2A1O/"
              "3G5P4D/3R3BrIEFING/3I5L4E/3K2DESYNES1M AEFGSTX/ 370/341 0 "
              "-lex CSW21");
  const char *threads[] = {"1", "8"};
  PegRankedCand best[2];
  int n_lends[2];
  for (int run_idx = 0; run_idx < 2; run_idx++) {
    char *command = get_formatted_string(
        "peg only 10I.XI,9A.AXE -pegplies 1 -threads %s", threads[run_idx]);
    load_and_exec_config_or_die(config, command);
    free(command);
    const PegResult *result = config_get_peg_result(config);
    best[run_idx] = result->top_cands[0];
    n_lends[run_idx] = result->n_lends;
  }
  printf("[peg_lending] wins=%d lends=%d,%d\n", (int)best[1].win_count,
         n_lends[0], n_lends[1]);
  assert(n_lends[0] == 0);
  assert(n_lends[1] > 0);
  assert(best[0].win_count == best[1].win_count);
  assert(best[0].tie_count == best[1].tie_count);
  assert(best[0].weight_sum == best[1].weight_sum);
  config_destroy(config);
}

// A list that fills grows and generates again, so no play is dropped, however
// small it started: the pass, with the lowest equity here, most of all.
static void test_peg_generate_all_moves(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config, "cgp 13R1/12MA1/12OB1/11OHIA/11FACE/9Q1LI1R/2VUG1SIDECAR1A/"
              "3PALEO1ERG2D/4BOX2MI3I/6TENANT1ZO/10I2L1/7FOUND1O1/8UNGIRT1/"
              "2NyLONED4Y1/AJEE1KAT3WEST EEHISTY/ 364/387 0 -lex CSW24");
  MoveList *full = move_list_create(PEG_CAND_LIST_CAP);
  MoveList *small = move_list_create(1);
  MoveGenArgs gen_args = {
      .game = config_get_game(config),
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = full,
  };
  generate_moves(&gen_args);
  const int num_moves = move_list_get_count(full);
  assert(num_moves > 2);
  gen_args.move_list = small;
  peg_generate_all_moves(&gen_args);
  assert(move_list_get_count(small) == num_moves);
  assert(move_list_get_capacity(small) > num_moves);
  bool has_pass = false;
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    has_pass = has_pass || move_get_type(move_list_get_move(small, move_idx)) ==
                               GAME_EVENT_PASS;
  }
  assert(has_pass);
  move_list_destroy(small);
  move_list_destroy(full);
  config_destroy(config);
}

// Where a solve's table size comes from.
static void test_peg_table_fraction(void) {
  assert(peg_endgame_table_fraction(PEG_TT_FRACTION_NO_TABLE, 13, INT_MAX) ==
         0.0);
  if (search_memory_is_bounded()) {
    return;
  }
  assert(peg_endgame_table_fraction(0.01, 13, INT_MAX) == 0.01);
  assert(peg_endgame_table_fraction(0.6, 1, INT_MAX) == 0.6);
  // Left unset, it follows the workers: one worker gets 5%.
  assert(peg_endgame_table_fraction(0, 1, INT_MAX) == 0.05);
  assert(peg_endgame_table_fraction(0, 13, INT_MAX) == 0.25 / 13 * 8);
}

static void test_peg_without_table(void) {
  Config *config = config_create_or_die("set -threads 2 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config, "cgp 13R1/12MA1/12OB1/11OHIA/11FACE/9Q1LI1R/2VUG1SIDECAR1A/"
              "3PALEO1ERG2D/4BOX2MI3I/6TENANT1ZO/10I2L1/7FOUND1O1/8UNGIRT1/"
              "2NyLONED4Y1/AJEE1KAT3WEST EEHISTY/ 364/387 0 -lex CSW24");
  const char *const fractions[] = {"0", "0.01"};
  for (int run_idx = 0; run_idx < 2; run_idx++) {
    char *command = get_formatted_string(
        "peg only 11C.YITES -pegplies 1 -ttfraction %s", fractions[run_idx]);
    load_and_exec_config_or_die(config, command);
    free(command);
    const PegRankedCand *best = &config_get_peg_result(config)->top_cands[0];
    assert(best->win_count == 34 && best->tie_count == 0);
  }
  config_destroy(config);
}

// A candidate the early cutoff flags on its last draw has solved every
// ordering anyway, so it is solved, not cut, with its exact counts. In g104331
// (1 in the bag, best 14A BRIEF at 2 wins of 8) many plays lose every
// ordering before the bar rises high enough to cut them: they must show 0
// wins and 0 ties of 8, as `peg only` gives them, never a "<=0.0" bound. On one
// thread, where which draw comes last does not depend on the threads' timing.
static void test_peg_cut_on_last_draw_is_solved(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 4CYANiDS4/10PE3/8VLOGS2/10UM3/10TA3/2Q3HOTTY4/2IF1WAB7/L2AROHA6M/"
      "E1OXEN8E/VIDIOTS7I/3N2E2LOIPEN/3G1TITmOUSE1I/6Z7E/6E2WICE2/"
      "3LADRONE2RAJ BEFIKNR/ 322/359 0 -lex CSW24");
  load_and_exec_config_or_die(config, "peg -pegplies 1");
  const PegResult *result = config_get_peg_result(config);
  const Game *game = config_get_game(config);
  int zero_idx = -1;
  for (int cand_idx = 0; cand_idx < result->n_top_cands; cand_idx++) {
    const PegRankedCand *cand = &result->top_cands[cand_idx];
    if (cand->cut) {
      // A cut play's bound is above zero: a zero bound means it lost every
      // ordering, which only a solved play can show.
      assert(cand->win_pct > 0.0);
      continue;
    }
    assert(cand->weight_sum == 8);
    if (cand->win_count == 0 && cand->tie_count == 0 && zero_idx < 0 &&
        move_get_type(&cand->move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
        move_get_tiles_played(&cand->move) ==
            move_get_tiles_length(&cand->move)) {
      zero_idx = cand_idx;
    }
  }
  assert(zero_idx > 0);
  // The same play solved alone, which no cutoff can stop.
  const Move *zero_move = &result->top_cands[zero_idx].move;
  StringBuilder *move_sb = string_builder_create();
  string_builder_add_move(move_sb, game_get_board(game), zero_move,
                          game_get_ld(game), false);
  char *move_text = string_duplicate(string_builder_peek(move_sb));
  string_builder_destroy(move_sb);
  *strchr(move_text, ' ') = '.';
  char *command = get_formatted_string("peg only %s -pegplies 1", move_text);
  load_and_exec_config_or_die(config, command);
  free(command);
  free(move_text);
  result = config_get_peg_result(config);
  assert(result->n_top_cands == 1);
  assert(!result->top_cands[0].cut);
  assert(result->top_cands[0].win_count == 0);
  assert(result->top_cands[0].tie_count == 0);
  assert(result->top_cands[0].weight_sum == 8);
  config_destroy(config);
}

// pegonly moved from the persistent -pegonly option to a positional argument
// on the peg command itself: `-pegonly` as a standalone option must no longer
// parse, and the restriction it applies must not persist to a later `peg`
// call that omits it.
static void test_peg_pegonly_positional_arg(void) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");

  // The old persistent option is gone; it should be an unrecognized arg now.
  ErrorStack *error_stack = error_stack_create();
  config_load_command(config, "set -pegonly 13L.ONYX", error_stack);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  error_stack_destroy(error_stack);

  // A move list in the first position is not a candidate set: the old
  // only-list syntax now fails rather than changing meaning.
  assert_config_exec_status(config, "peg 13L.ONYX,13L.OXY",
                            ERROR_STATUS_PEG_INVALID_CANDIDATE_SET);
  assert_config_exec_status(config, "peg only",
                            ERROR_STATUS_PEG_ONLY_NEEDS_MOVES);
  assert_config_exec_status(config, "peg resume 13L.ONYX",
                            ERROR_STATUS_PEG_RESUME_TAKES_NO_MOVES);

  // Restricted to the two onyx candidates: at most 2 candidates ever enter a
  // halving stage.
  load_and_exec_config_or_die(config, "peg only 13L.ONYX,13L.OXY");
  assert(config_get_peg_result(config)->last_completed_stage >= 0);
  assert(config_get_peg_result(config)->n_graded <= 2);

  // A later `peg` call with no positional argument must not inherit the
  // restriction from the previous call: with the full board's moves in play,
  // many more than 2 candidates enter the halving stages. (Timed, so the
  // quick cascade runs rather than a complete solve.)
  load_and_exec_config_or_die(config, "peg -pegtlim 60");
  assert(config_get_peg_result(config)->last_completed_stage >= 0);
  assert(config_get_peg_result(config)->n_graded > 2);

  config_destroy(config);
}

// A new game drops the previous game's PEG solve.
static void test_peg_new_game_drops_previous_peg(void) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  load_and_exec_config_or_die(config, "peg only 13L.ONYX,13L.OXY");
  assert(config_get_peg_result(config)->last_completed_stage >= 0);

  load_and_exec_config_or_die(config, "newgame");
  assert(config_get_peg_result(config)->last_completed_stage < 0);
  assert_config_exec_status(config, "shpeg", ERROR_STATUS_NO_PEG_TO_SHOW);

  load_and_exec_config_or_die(
      config,
      "cgp 7C6D/7H4LAR/7I2P1ALA/7VOGUE1AG/6RERAN2M1/7S1BY2O1/8OY2Id1/"
      "5JEUX3NEW/3C1U2O3A1E/3O1M6N1B/3ZIP2OAK1E2/2TI1sTIFLERS2/2WED5F1T2/"
      "1HIDEOUT7/VEG1N2IDOL4 AEINRST/AEINRST 372/369 0 -lex CSW24");
  assert_config_exec_status(config, "peg only pass", ERROR_STATUS_SUCCESS);
  assert(config_get_peg_result(config)->last_completed_stage >= 0);

  config_destroy(config);
}

// -pnoprune was removed in favor of peg's second positional, which adds the
// moves it lists to the candidate set and keeps them through every stage, for
// that one solve only.
static void test_peg_protected_moves_positional(void) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  assert_config_exec_status(config, "peg -pnoprune 13L.ONYX",
                            ERROR_STATUS_PEG_NOPRUNE_REMOVED);

  // A pass never empties the bag, so `empty` leaves it out; listed second,
  // it is added and carried to the final stage (timed, so the cascade runs).
  load_and_exec_config_or_die(config, "peg empty pass -pegtlim 60 -pegtopk 2");
  const PegResult *result = config_get_peg_result(config);
  bool pass_ranked = false;
  for (int cand_idx = 0; cand_idx < result->n_top_cands; cand_idx++) {
    pass_ranked =
        pass_ranked ||
        move_get_type(&result->top_cands[cand_idx].move) == GAME_EVENT_PASS;
  }
  assert(pass_ranked);
  config_destroy(config);
}

// Confirms, by generating the full root move list directly (no solve, so this
// stays cheap even though the board's move list is large), that "empties the
// bag" is a genuine, non-trivial restriction on a real 3-in-bag position:
// some generated moves play fewer than 3 tiles and some play 3 or more.
static void test_peg_bag_emptying_move_split(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config, "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
              "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
              "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21");
  const Game *game = config_get_game(config);
  assert(bag_get_letters(game_get_bag(game)) == 3);

  MoveList *move_list = move_list_create(10000);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = move_list,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  generate_moves(&gen_args);

  bool found_short_move = false;
  bool found_bag_emptying_move = false;
  const int num_moves = move_list_get_count(move_list);
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const int tiles_played =
        move_get_tiles_played(move_list_get_move(move_list, move_idx));
    if (tiles_played < 3) {
      found_short_move = true;
    } else {
      found_bag_emptying_move = true;
    }
  }
  assert(found_short_move);
  assert(found_bag_emptying_move);

  move_list_destroy(move_list);
  config_destroy(config);
}

// The pegonly positional argument's case-insensitive "empty" value restricts
// the root candidates to every generated move that would empty the bag. On
// the 1-in-bag onyx board, that is every generated move except pass (0
// tiles played); pass is a genuine generated candidate here (it is exercised
// as such by test_peg_main_pnoprune), so this is a real restriction rather
// than incidentally the full move list.
static void test_peg_pegonly_empty(void) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  assert(bag_get_letters(game_get_bag(config_get_game(config))) == 1);

  // Case-insensitive: mixed case still matches. (Timed, so the quick cascade
  // runs rather than a complete solve.)
  load_and_exec_config_or_die(config, "peg EmptY -pegtlim 60");
  const PegResult *result = config_get_peg_result(config);
  assert(result->last_completed_stage >= 0);
  assert(result->n_top_cands > 0);
  for (int cand_idx = 0; cand_idx < result->n_top_cands; cand_idx++) {
    assert(move_get_tiles_played(&result->top_cands[cand_idx].move) >= 1);
  }
  for (int cand_idx = 0; cand_idx < result->n_graded; cand_idx++) {
    assert(move_get_tiles_played(&result->graded_cands[cand_idx].move) >= 1);
  }

  config_destroy(config);
}

// "empty" with no move that empties the bag is a solver error, not a silent
// empty result: the 1-in-bag forced-pass board's only generated move is
// "pass" (0 tiles played), which never reaches the 1-tile bag threshold.
static void test_peg_pegonly_empty_no_moves(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  const Game *game = config_get_game(config);
  assert(bag_get_letters(game_get_bag(game)) == 1);

  // Empty the mover's rack directly (bypassing the CGP text parser's tile
  // accounting, which would otherwise reject a rack this short): with no
  // tiles to place, the only generated move is pass (0 tiles played), which
  // never reaches the 1-tile bag threshold, so no candidate empties the bag.
  const int mover_idx = game_get_player_on_turn_index(game);
  rack_reset(player_get_rack(game_get_player(game, mover_idx)));

  ErrorStack *error_stack = error_stack_create();
  config_load_command(config, "peg empty", error_stack);
  assert(error_stack_is_empty(error_stack));
  config_execute_command(config, error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PEG_EMPTY_NO_MOVES);
  error_stack_destroy(error_stack);

  config_destroy(config);
}

// ----- bag-emptying-guarantee exception (bag above PEG_MAX_BAG) ------------

// The macondo "pond" board (see test_peg_4bag_pond) with one board tile
// erased (the isolated Q at row 8), so one extra tile falls back into the
// unseen pool: bag_size goes from the board's natural 4 to 5, one past
// PEG_MAX_BAG. Both racks stay full (opp rack is genuinely empty, absorbed
// into the bag), so this is a real, if synthetic, 5-in-bag position; among
// its generated moves, exactly 8 tile placements play all 5 tiles the mover
// holds that also appear in the board's remaining word spots, and no move
// plays more.
#define PEG_5BAG_CGP                                                           \
  "cgp 12D2/1U10O2/1p10L2/1R1C3KANJIS2/1I1O3A2U4/1G1T3I2I4/1H1E3Z2C1LOO/"      \
  "1TED3E1BYWORD/7N3AXE1/1RuBIGOS3I3/F1A5WEAVE2/O1T8E3/V1E5LOURY2/"            \
  "ENSNARL2HM4/A6TEMP4 DEFNNPT/ 394/365 0 -lex NWL20"

// Same board with two more board tiles erased (the isolated V and the Z),
// so bag_size is 7 == RACK_SIZE: the largest bag the guarantee can ever cover.
// At this size the mover's rack (bag >= RACK_SIZE) also makes exchanges
// legal, including a 7-tile "exchange everything" move -- tiles_played == 7
// == bag_size, but an exchange never empties the bag (it returns what it
// drew), so it must not qualify.
#define PEG_7BAG_CGP                                                           \
  "cgp 12D2/1U10O2/1p10L2/1R1C3KANJIS2/1I1O3A2U4/1G1T3I2I4/1H1E6C1LOO/"        \
  "1TED3E1BYWORD/7N3AXE1/1RuBIGOS3I3/F1A5WEAVE2/O1T8E3/2E5LOURY2/"             \
  "ENSNARL2HM4/A6TEMP4 DEFNNPT/ 394/365 0 -lex NWL20"

// Root-generates every move on `cgp`, filters to the tile placements that
// play exactly `tiles_played` tiles, and writes up to `cap` of their Move
// pointers to `out`. Returns the count and hands the owning MoveList back via
// *out_ml (caller destroys after `out` is no longer needed).
static int peg_collect_moves_with_tiles_played(const Game *game,
                                               int tiles_played, int cap,
                                               const Move **out,
                                               MoveList **out_ml) {
  MoveList *move_list = move_list_create(10000);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = move_list,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  generate_moves(&gen_args);
  int n_found = 0;
  const int num_moves = move_list_get_count(move_list);
  for (int move_idx = 0; move_idx < num_moves && n_found < cap; move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
        move_get_tiles_played(move) == tiles_played) {
      out[n_found++] = move;
    }
  }
  *out_ml = move_list;
  return n_found;
}

// A bag above PEG_MAX_BAG (here 5) is accepted when only_moves is restricted
// to moves that all empty it (play >= bag_size tiles): the enumeration only
// ever needs the emptier (bag_remaining == 0) machinery, regardless of how
// large bag_size is above PEG_MAX_BAG.
static void test_peg_bag_emptying_guarantee_only_moves(void) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(config, PEG_5BAG_CGP);
  const Game *game = config_get_game(config);
  assert(bag_get_letters(game_get_bag(game)) ==
         12); // opp_unknown=7 -> bag_size=5

  const Move *only_moves[16];
  MoveList *move_list = NULL;
  const int n_only =
      peg_collect_moves_with_tiles_played(game, 5, 16, only_moves, &move_list);
  assert(n_only > 0);

  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 4;
  // The solve uses up whatever it is given. Its first stage, which is all this
  // needs, takes under a second.
  args.time_budget_seconds = 10.0;
  args.only_moves = only_moves;
  args.n_only_moves = n_only;

  ErrorStack *error_stack = error_stack_create();
  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    char *err = error_stack_get_string_and_reset(error_stack);
    log_fatal("peg_solve unexpectedly rejected a guaranteed-emptying 5-bag "
              "only_moves set: %s",
              err);
  }
  assert(result.n_top_cands > 0);
  for (int cand_idx = 0; cand_idx < result.n_top_cands; cand_idx++) {
    assert(move_get_tiles_played(&result.top_cands[cand_idx].move) >= 5);
    assert(result.top_cands[cand_idx].win_pct >= 0.0 &&
           result.top_cands[cand_idx].win_pct <= 1.0);
  }
  printf(
      "[peg_bag_emptying_only_moves] n_only=%d n_top_cands=%d best_win=%.4f\n",
      n_only, result.n_top_cands, result.best_win);

  peg_result_destroy(&result);
  error_stack_destroy(error_stack);
  move_list_destroy(move_list);
  config_destroy(config);
}

// Above PEG_MAX_BAG, every candidate must leave at most PEG_MAX_BAG tiles in
// the bag. A 1-tile play leaves 4 of this 5-tile bag, so beside an emptier it
// is accepted; a pass leaves all 5, so mixing one in rejects the whole solve.
static void test_peg_bag_emptying_guarantee_rejects_short_move(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(config, PEG_5BAG_CGP);
  const Game *game = config_get_game(config);

  const Move *emptying_moves[16];
  MoveList *emptying_ml = NULL;
  const int n_emptying = peg_collect_moves_with_tiles_played(
      game, 5, 16, emptying_moves, &emptying_ml);
  assert(n_emptying > 0);
  const Move *short_moves[1];
  MoveList *short_ml = NULL;
  const int n_short =
      peg_collect_moves_with_tiles_played(game, 1, 1, short_moves, &short_ml);
  assert(n_short == 1); // a 1-tile play exists and never reaches the 5-bag

  const Move *only_moves[2] = {emptying_moves[0], short_moves[0]};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 1;
  args.only_moves = only_moves;
  args.n_only_moves = 2;
  args.greedy_seed_only = true;

  ErrorStack *error_stack = error_stack_create();
  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  peg_result_destroy(&result);

  Move pass;
  move_set_as_pass(&pass);
  only_moves[1] = &pass;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PEG_BAG_OUT_OF_RANGE);

  error_stack_destroy(error_stack);
  peg_result_destroy(&result);
  move_list_destroy(emptying_ml);
  move_list_destroy(short_ml);
  config_destroy(config);
}

// At bag_size == RACK_SIZE (7), an exchange becomes a legal move (the real
// Scrabble rule requires bag >= RACK_SIZE to exchange) and can play as many
// tiles as a tile placement, but it never empties the bag -- the exchanged
// tiles go back in. only_moves of just the "exchange everything" move must be
// rejected, not silently treated as bag-emptying.
static void test_peg_bag_emptying_guarantee_rejects_exchange(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(config, PEG_7BAG_CGP);
  const Game *game = config_get_game(config);
  assert(bag_get_letters(game_get_bag(game)) ==
         14); // opp_unknown=7 -> bag_size=7

  MoveList *move_list = move_list_create(10000);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = move_list,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  generate_moves(&gen_args);
  const Move *full_exchange = NULL;
  const int num_moves = move_list_get_count(move_list);
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    if (move_get_type(move) == GAME_EVENT_EXCHANGE &&
        move_get_tiles_played(move) == 7) {
      full_exchange = move;
      break;
    }
  }
  assert(full_exchange != NULL); // the "exchange all 7" move must be legal here

  const Move *only_moves[1] = {full_exchange};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 1;
  args.only_moves = only_moves;
  args.n_only_moves = 1;

  ErrorStack *error_stack = error_stack_create();
  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PEG_BAG_OUT_OF_RANGE);

  error_stack_destroy(error_stack);
  peg_result_destroy(&result);
  move_list_destroy(move_list);
  config_destroy(config);
}

// Without only_moves, the guarantee can never hold: the full root move list
// always contains pass (0 tiles played, see gen_record_pass), which never
// empties the bag, so peg_solve rejects immediately rather than generating
// the full list to discover the same thing. config_peg's pegonly "empty"
// keyword is the intended way to actually satisfy the guarantee; see
// test_peg_pegonly_empty_above_max_bag_cli below.
static void test_peg_bag_emptying_guarantee_no_only_moves_rejects(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(config, PEG_5BAG_CGP);
  const Game *game = config_get_game(config);

  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 1;

  ErrorStack *error_stack = error_stack_create();
  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PEG_BAG_OUT_OF_RANGE);

  error_stack_destroy(error_stack);
  peg_result_destroy(&result);
  config_destroy(config);
}

// End-to-end through the peg command's pegonly "empty" positional argument
// (config_generate_peg_bag_emptying_moves): on the same 5-in-bag board, this
// is exactly how a real user reaches the guarantee -- no direct-API only_moves
// construction needed.
static void test_peg_pegonly_empty_above_max_bag_cli(void) {
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(config, PEG_5BAG_CGP);
  assert(bag_get_letters(game_get_bag(config_get_game(config))) == 12);

  // Accepting the bag is the point, not a complete solve, which would use up
  // any limit: the first stage takes under a second.
  load_and_exec_config_or_die(config, "peg empty -pegtlim 10");
  const PegResult *result = config_get_peg_result(config);
  assert(result->last_completed_stage >= 0);
  assert(result->n_top_cands > 0);
  for (int cand_idx = 0; cand_idx < result->n_top_cands; cand_idx++) {
    assert(move_get_tiles_played(&result->top_cands[cand_idx].move) >= 5);
  }
  printf("[peg_empty_above_max_bag] n_top_cands=%d best_win=%.4f\n",
         result->n_top_cands, result->best_win);

  // Every move (a pass among them, which leaves the whole bag) must still
  // reject: not every candidate leaves at most 4 of this 5-tile bag.
  ErrorStack *error_stack = error_stack_create();
  config_load_command(config, "peg all", error_stack);
  assert(error_stack_is_empty(error_stack));
  config_execute_command(config, error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PEG_BAG_OUT_OF_RANGE);
  error_stack_destroy(error_stack);

  config_destroy(config);
}

// End-to-end through "peg empty" at bag_size == RACK_SIZE (7), the same board
// as test_peg_bag_emptying_guarantee_rejects_exchange: movegen's exchange gate
// (raw bag + known opp rack >= 2*RACK_SIZE) is exactly effective bag >= 7, so
// this is the one bag size in the relaxed range where generate_moves actually
// produces an exchange, and this board's only 7-tiles-played move is that
// "exchange everything" move (no tile placement here plays all 7). Before
// config_generate_peg_bag_emptying_moves filtered by peg_move_empties_bag
// (move-type aware) instead of a bare tiles_played >= bag_size check, it kept
// that exchange as the sole only_move, and peg_solve rejected it as
// ERROR_STATUS_PEG_BAG_OUT_OF_RANGE (a confusing error from a command whose
// whole job is to filter to bag-emptying moves). With the fix, the exchange
// is excluded before reaching peg_solve, so config_generate_peg_bag_emptying_
// moves itself correctly reports no move empties the bag.
static void test_peg_pegonly_empty_at_rack_size_cli(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(config, PEG_7BAG_CGP);
  assert(bag_get_letters(game_get_bag(config_get_game(config))) ==
         14); // opp_unknown=7 -> bag_size=7

  ErrorStack *error_stack = error_stack_create();
  config_load_command(config, "peg empty", error_stack);
  assert(error_stack_is_empty(error_stack));
  config_execute_command(config, error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_PEG_EMPTY_NO_MOVES);
  error_stack_destroy(error_stack);

  // An exchange in the move list is rejected when the list is parsed.
  assert_config_exec_status(config, "peg all ex.DEFNNPT",
                            ERROR_STATUS_PEG_EXCHANGE_IN_MOVE_LIST);

  config_destroy(config);
}

#undef PEG_5BAG_CGP
#undef PEG_7BAG_CGP

// ----- progress callbacks + per-scenario detail -----------------------------

// user_data for the progress callbacks: thread-safe event counters, since the
// solver may fire the callbacks concurrently from worker threads.
typedef struct PegCallbackCounters {
  atomic_int stage_starts;
  atomic_int cand_dones;
  atomic_int scenario_dones;
  atomic_int max_stage_seen;
} PegCallbackCounters;

static void peg_test_on_stage_start(int stage_idx, int k_cands, int inner_d,
                                    int emptier_plies, void *user_data) {
  (void)inner_d;
  (void)emptier_plies;
  assert(k_cands >= 1);
  PegCallbackCounters *counters = user_data;
  atomic_fetch_add(&counters->stage_starts, 1);
  int prev = atomic_load(&counters->max_stage_seen);
  while (stage_idx > prev && !atomic_compare_exchange_weak(
                                 &counters->max_stage_seen, &prev, stage_idx)) {
  }
}

static void peg_test_on_cand_done(int stage_idx, int cand_rank,
                                  const Move *cand, double win_pct,
                                  double mean_spread, int scen_done,
                                  int64_t completed_ns, bool reordered,
                                  void *user_data) {
  (void)stage_idx;
  (void)cand_rank;
  (void)mean_spread;
  (void)reordered;
  assert(cand != NULL);
  assert(scen_done >= 1);
  assert(completed_ns > 0);
  assert(win_pct >= 0.0 && win_pct <= 1.0);
  PegCallbackCounters *counters = user_data;
  atomic_fetch_add(&counters->cand_dones, 1);
}

static void peg_test_on_scenario_done(int stage_idx, int cand_rank,
                                      int scenario_idx, int32_t mover_total,
                                      int64_t weight, void *user_data) {
  (void)stage_idx;
  (void)cand_rank;
  (void)scenario_idx;
  (void)mover_total;
  assert(weight > 0);
  PegCallbackCounters *counters = user_data;
  atomic_fetch_add(&counters->scenario_dones, 1);
}

// Exercises the PegArgs progress callbacks (on_stage_start / on_cand_done /
// on_scenario_done) and include_per_scenario on the candidate-rich onyx board
// with a {2}-cascade, so stage 0 and one halving stage both run. Asserts every
// callback fired and the per-scenario breakdown for the best cand is populated.
static void test_peg_main_progress_detail(void) {
  const char *cgp =
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20";
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();

  PegCallbackCounters counters;
  atomic_init(&counters.stage_starts, 0);
  atomic_init(&counters.cand_dones, 0);
  atomic_init(&counters.scenario_dones, 0);
  atomic_init(&counters.max_stage_seen, 0);

  static const int stage_top_k[] = {2};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 4;
  args.time_budget_seconds = 10.0;
  args.stage_top_k = stage_top_k;
  args.num_stages = 1;
  args.include_per_scenario = true;
  args.on_stage_start = peg_test_on_stage_start;
  args.on_cand_done = peg_test_on_cand_done;
  args.on_scenario_done = peg_test_on_scenario_done;
  args.user_data = &counters;

  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));

  // Stage 0 plus at least one halving stage started.
  assert(atomic_load(&counters.stage_starts) >= 2);
  assert(atomic_load(&counters.max_stage_seen) >= 1);
  // Every candidate and every scenario was reported.
  assert(atomic_load(&counters.cand_dones) >= 2);
  assert(atomic_load(&counters.scenario_dones) >= 1);

  // include_per_scenario populated the best cand's per-scenario breakdown.
  assert(result.per_scenario != NULL);
  assert(result.n_per_scenario >= 1);
  int64_t row_weight_sum = 0;
  for (int i = 0; i < result.n_per_scenario; i++) {
    const PegPerScenario *row = &result.per_scenario[i];
    assert(row->scenario_idx == i);
    assert(row->weight > 0);
    // A 1-in-bag board leaves at least one of drawn / remaining non-empty.
    assert(row->drawn[0] != '\0' || row->remaining[0] != '\0');
    row_weight_sum += row->weight;
  }
  assert(row_weight_sum > 0);
  printf("[peg_progress] stages=%d cands=%d scenarios=%d per_scenario=%d\n",
         atomic_load(&counters.stage_starts), atomic_load(&counters.cand_dones),
         atomic_load(&counters.scenario_dones), result.n_per_scenario);

  peg_result_destroy(&result);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

typedef struct PegDiscardStageContext {
  ThreadControl *thread_control;
  int interrupted_stage;
} PegDiscardStageContext;

// Interrupt the second halving stage after its first candidate finishes. The
// solver must discard that one-candidate stage and keep every published result,
// including its captured outcomes, at the preceding fidelity. This takes one
// thread: on more, the second candidate can finish first, completing the stage.
static void peg_test_interrupt_discarded_stage(
    int stage_idx, int cand_rank, const Move *cand, double win_pct,
    double mean_spread, int scen_done, int64_t completed_ns, bool reordered,
    void *user_data) {
  (void)cand;
  (void)win_pct;
  (void)mean_spread;
  (void)scen_done;
  (void)completed_ns;
  (void)reordered;
  if (stage_idx == 2 && cand_rank == 0) {
    PegDiscardStageContext *context = user_data;
    context->interrupted_stage = stage_idx;
    thread_control_set_status(context->thread_control,
                              THREAD_CONTROL_STATUS_USER_INTERRUPT);
  }
}

static void test_peg_discarded_stage_outcomes(void) {
  const char *cgp =
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20";
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);
  ThreadControl *thread_control = config_get_thread_control(config);
  ErrorStack *error_stack = error_stack_create();

  ValidatedMoves *moves = validated_moves_create(
      game, game_get_player_on_turn_index(game), "13L ONYX,13L OXY",
      /*allow_phonies=*/false, /*allow_playthrough=*/true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_get_number_of_moves(moves) == 2);
  const Move *only_moves[2] = {validated_moves_get_move(moves, 0),
                               validated_moves_get_move(moves, 1)};

  PegPoll *poll = peg_poll_create();
  PegDiscardStageContext context = {
      .thread_control = thread_control,
      .interrupted_stage = -1,
  };
  static const int stage_top_k[] = {2, 2};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = thread_control;
  args.num_threads = 1;
  args.time_budget_seconds = 10.0;
  args.stage_top_k = stage_top_k;
  args.num_stages = 2;
  args.only_moves = only_moves;
  args.n_only_moves = 2;
  args.include_per_scenario = true;
  args.poll = poll;
  args.on_cand_done = peg_test_interrupt_discarded_stage;
  args.user_data = &context;

  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));

  assert(context.interrupted_stage == 2);
  assert(result.last_completed_stage == 1);
  assert(result.n_cand_outcomes == 2);
  for (int outcome_idx = 0; outcome_idx < result.n_cand_outcomes;
       outcome_idx++) {
    assert(result.cand_outcomes[outcome_idx].fidelity == 2);
  }

  // The poll went back to stage 1 with the result: its ranking, the finished
  // candidates its solved rows are read from, and its outcomes. The stage it
  // discarded had finished one candidate and published that one's outcomes.
  PegPollSnapshot snapshot;
  peg_poll_read(poll, &snapshot);
  assert(snapshot.stage == 1);
  assert(snapshot.fidelity_plies == 2);
  assert(snapshot.n_entries == 2);
  assert(snapshot.n_solved_rows == 2);
  for (int cand_idx = 0; cand_idx < 2; cand_idx++) {
    assert_moves_are_equal(&snapshot.entries[cand_idx].move,
                           &result.top_cands[cand_idx].move);
    assert_moves_are_equal(&snapshot.solved_rows[cand_idx].move,
                           &result.top_cands[cand_idx].move);
    assert(snapshot.solved_rows[cand_idx].win_count ==
           result.top_cands[cand_idx].win_count);
  }
  PegCandOutcomes *poll_outcomes = NULL;
  int n_poll_outcomes = 0;
  peg_poll_copy_outcomes(poll, &poll_outcomes, &n_poll_outcomes);
  assert(n_poll_outcomes == 2);
  for (int outcome_idx = 0; outcome_idx < n_poll_outcomes; outcome_idx++) {
    assert(poll_outcomes[outcome_idx].fidelity == 2);
  }
  peg_cand_outcomes_destroy_array(poll_outcomes, n_poll_outcomes);

  peg_result_destroy(&result);
  peg_poll_destroy(poll);
  validated_moves_destroy(moves);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// user_data for peg_test_hold_stage_leader.
typedef struct PegLeaderHoldContext {
  ThreadControl *thread_control;
  cpthread_mutex_t mutex;
  cpthread_cond_t cond;
  // Scenarios scored, by halving stage (stage 1 first) and candidate.
  int scored[PEG_LEADER_HOLD_STAGES][PEG_LEADER_HOLD_CANDS];
  // The stage whose leader is held, or 0 to hold none and only count.
  int hold_stage;
  // Scenarios of that stage's other candidates still to score.
  int others_left;
  bool leader_held;
} PegLeaderHoldContext;

// Counts each scenario scored. In hold_stage, the thread that scores the
// leader's first scenario waits here until every scenario of the other
// candidates is scored, then interrupts the solve: its draw has a second
// ordering it now abandons, so the leader is the one candidate left
// unfinished. The others' last scenarios each end a draw, which nothing stops
// after this callback, so they all finish.
static void peg_test_hold_stage_leader(int stage_idx, int cand_rank,
                                       int scenario_idx, int32_t value,
                                       int64_t weight, void *user_data) {
  (void)scenario_idx;
  (void)value;
  (void)weight;
  PegLeaderHoldContext *context = user_data;
  if (stage_idx < 1 || stage_idx > PEG_LEADER_HOLD_STAGES) {
    return;
  }
  cpthread_mutex_lock(&context->mutex);
  context->scored[stage_idx - 1][cand_rank]++;
  if (stage_idx == context->hold_stage) {
    if (cand_rank != 0) {
      context->others_left--;
      if (context->others_left == 0) {
        cpthread_cond_broadcast(&context->cond);
      }
    } else if (!context->leader_held) {
      context->leader_held = true;
      while (context->others_left > 0) {
        cpthread_cond_wait(&context->cond, &context->mutex);
      }
      thread_control_set_status(context->thread_control,
                                THREAD_CONTROL_STATUS_USER_INTERRUPT);
    }
  }
  cpthread_mutex_unlock(&context->mutex);
}

// Solves `args`, whose callback is peg_test_hold_stage_leader on `context`,
// holding hold_stage's leader until the stage's others_left other scenarios are
// scored, which must leave the solve interrupted.
static void peg_test_solve_holding_leader(const PegArgs *args,
                                          PegLeaderHoldContext *context,
                                          int hold_stage, int others_left,
                                          PegResult *result,
                                          ErrorStack *error_stack) {
  thread_control_set_status(context->thread_control,
                            THREAD_CONTROL_STATUS_STARTED);
  context->hold_stage = hold_stage;
  context->others_left = others_left;
  context->leader_held = false;
  memset(result, 0, sizeof(*result));
  peg_solve(args, result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(context->leader_held);
}

// A halving stage cut short with its leader unfinished and two others finished
// is discarded if a halving stage ranked that leader, and kept if only the
// greedy seed did. On one thread the leader always finishes first, so this
// takes two: one is held on the leader while the other finishes the rest (see
// peg_test_hold_stage_leader). Three one-tile plays on a board with three
// different tiles in the bag (A, E and R), with the opponent's rack known, have
// six scenarios each: three draws, and two orderings of the two tiles left in
// the bag.
static void test_peg_cut_stage_needs_ranked_leader(void) {
  Config *config = config_create_or_die("set -threads 2 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config, "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
              "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
              "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/EEGILNS 344/368 0 -lex CSW21");
  const Game *game = config_get_game(config);
  ThreadControl *thread_control = config_get_thread_control(config);
  ErrorStack *error_stack = error_stack_create();
  const Move *only_moves[PEG_LEADER_HOLD_CANDS];
  MoveList *move_list = NULL;
  const int n_only = peg_collect_moves_with_tiles_played(
      game, 1, PEG_LEADER_HOLD_CANDS, only_moves, &move_list);
  assert(n_only == PEG_LEADER_HOLD_CANDS);

  PegLeaderHoldContext context;
  memset(&context, 0, sizeof(context));
  context.thread_control = thread_control;
  cpthread_mutex_init(&context.mutex);
  cpthread_cond_init(&context.cond);
  static const int stage_top_k[] = {PEG_LEADER_HOLD_CANDS,
                                    PEG_LEADER_HOLD_CANDS};
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = thread_control;
  args.num_threads = 2;
  args.opp_rack_known = true;
  args.only_moves = only_moves;
  args.n_only_moves = n_only;
  args.stage_top_k = stage_top_k;
  args.num_stages = PEG_LEADER_HOLD_STAGES;
  args.on_scenario_done = peg_test_hold_stage_leader;
  args.user_data = &context;

  // Uncut, for each stage's scenario counts.
  PegResult full;
  memset(&full, 0, sizeof(full));
  peg_solve(&args, &full, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(full.last_completed_stage == PEG_LEADER_HOLD_STAGES);
  int others[PEG_LEADER_HOLD_STAGES] = {0};
  for (int stage_idx = 0; stage_idx < PEG_LEADER_HOLD_STAGES; stage_idx++) {
    for (int cand_idx = 0; cand_idx < PEG_LEADER_HOLD_CANDS; cand_idx++) {
      assert(context.scored[stage_idx][cand_idx] == 6);
      if (cand_idx > 0) {
        others[stage_idx] += context.scored[stage_idx][cand_idx];
      }
    }
  }

  // The greedy seed's ranking, whose leader leads stage 1, and stage 1's,
  // whose leader leads stage 2.
  args.on_scenario_done = NULL;
  args.greedy_seed_only = true;
  PegResult seed;
  memset(&seed, 0, sizeof(seed));
  peg_solve(&args, &seed, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(seed.n_top_cands == PEG_LEADER_HOLD_CANDS);
  args.greedy_seed_only = false;
  args.num_stages = 1;
  PegResult stage_one;
  memset(&stage_one, 0, sizeof(stage_one));
  peg_solve(&args, &stage_one, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(stage_one.last_completed_stage == 1);
  assert(stage_one.n_top_cands == PEG_LEADER_HOLD_CANDS);
  args.num_stages = PEG_LEADER_HOLD_STAGES;
  args.on_scenario_done = peg_test_hold_stage_leader;

  // Stage 1 cut without the seed's leader: kept, with the two it finished.
  PegResult cut_one;
  peg_test_solve_holding_leader(&args, &context, 1, others[0], &cut_one,
                                error_stack);
  assert(cut_one.last_completed_stage == 1);
  assert(cut_one.last_stage_partial);
  assert(cut_one.n_top_cands == PEG_LEADER_HOLD_CANDS - 1);
  assert(peg_find_top_cand(&cut_one, &seed.top_cands[0].move) == NULL);

  // Stage 2 cut without stage 1's leader: discarded, leaving stage 1's
  // ranking as it was.
  PegResult cut_two;
  peg_test_solve_holding_leader(&args, &context, 2, others[1], &cut_two,
                                error_stack);
  assert(cut_two.last_completed_stage == 1);
  assert(!cut_two.last_stage_partial);
  assert(cut_two.n_top_cands == PEG_LEADER_HOLD_CANDS);
  assert_moves_are_equal(&cut_two.best_move, &stage_one.top_cands[0].move);
  for (int cand_idx = 0; cand_idx < PEG_LEADER_HOLD_CANDS; cand_idx++) {
    assert_moves_are_equal(&cut_two.top_cands[cand_idx].move,
                           &stage_one.top_cands[cand_idx].move);
  }

  peg_result_destroy(&cut_two);
  peg_result_destroy(&cut_one);
  peg_result_destroy(&stage_one);
  peg_result_destroy(&seed);
  peg_result_destroy(&full);
  move_list_destroy(move_list);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

typedef struct PegInterruptedCandidateContext {
  ThreadControl *thread_control;
  int completed_candidates;
  bool interrupted;
} PegInterruptedCandidateContext;

static void peg_test_count_completed_candidates(
    int stage_idx, int cand_rank, const Move *cand, double win_pct,
    double mean_spread, int scen_done, int64_t completed_ns, bool reordered,
    void *user_data) {
  (void)cand_rank;
  (void)cand;
  (void)win_pct;
  (void)mean_spread;
  (void)scen_done;
  (void)completed_ns;
  (void)reordered;
  if (stage_idx == 2) {
    PegInterruptedCandidateContext *context = user_data;
    context->completed_candidates++;
  }
}

static void peg_test_interrupt_partial_candidate(int stage_idx, int cand_rank,
                                                 int scenario_idx,
                                                 int32_t value, int64_t weight,
                                                 void *user_data) {
  (void)cand_rank;
  (void)scenario_idx;
  (void)value;
  (void)weight;
  PegInterruptedCandidateContext *context = user_data;
  if (stage_idx == 2 && context->completed_candidates == 1 &&
      !context->interrupted) {
    context->interrupted = true;
    thread_control_set_status(context->thread_control,
                              THREAD_CONTROL_STATUS_USER_INTERRUPT);
  }
}

// Complete one 3-ply candidate, then interrupt the second after its first
// scenario. A partial candidate must not make the stage look accepted; both
// rankings and captured outcomes must remain at the completed 2-ply stage.
static void peg_test_count_scenarios(int stage_idx, int cand_rank,
                                     int scenario_idx, int32_t value,
                                     int64_t weight, void *user_data) {
  (void)cand_rank;
  (void)scenario_idx;
  (void)value;
  (void)weight;
  int *counts = user_data;
  counts[stage_idx]++;
}

void test_peg_interrupted_candidate_outcomes(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  const Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *moves = validated_moves_create(
      game, game_get_player_on_turn_index(game), "13L ONYX,13L OXY",
      /*allow_phonies=*/false, /*allow_playthrough=*/true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_get_number_of_moves(moves) == 2);
  const Move *only_moves[] = {validated_moves_get_move(moves, 0),
                              validated_moves_get_move(moves, 1)};
  static const int stage_top_k[] = {2, 2};
  PegPoll *poll = peg_poll_create();
  PegInterruptedCandidateContext context = {
      .thread_control = config_get_thread_control(config),
  };
  PegArgs args = {0};
  args.game = game;
  args.thread_control = context.thread_control;
  // One worker makes callback ordering deterministic. No wall-clock timeout:
  // only the callback above can interrupt this test.
  args.num_threads = 1;
  args.stage_top_k = stage_top_k;
  args.num_stages = 2;
  args.only_moves = only_moves;
  args.n_only_moves = 2;
  args.include_per_scenario = true;
  args.poll = poll;
  args.on_cand_done = peg_test_count_completed_candidates;
  args.on_scenario_done = peg_test_interrupt_partial_candidate;
  args.user_data = &context;
  args.checkpoint = peg_checkpoint_create();
  PegResult result = {0};
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(context.interrupted);
  assert(context.completed_candidates == 1);
  assert(result.last_completed_stage == 1);
  assert(result.n_top_cands == 2);
  assert(result.n_cand_outcomes == 2);
  for (int cand_idx = 0; cand_idx < result.n_top_cands; cand_idx++) {
    assert(result.top_cands[cand_idx].weight_sum == 8);
    assert(result.top_cands[cand_idx].n_scenarios == 7);
    const PegCandOutcomes *outcomes = &result.cand_outcomes[cand_idx];
    assert(outcomes->fidelity == 2);
    int64_t captured_weight = 0;
    for (int row_idx = 0; row_idx < outcomes->n_rows; row_idx++) {
      captured_weight += outcomes->rows[row_idx].weight;
    }
    assert(captured_weight == 8);
  }
  assert(result.can_resume);
  peg_result_destroy(&result);
  peg_poll_reset(poll);
  int scenario_counts[3] = {0};
  args.resume = true;
  args.on_cand_done = NULL;
  args.on_scenario_done = peg_test_count_scenarios;
  args.user_data = scenario_counts;
  thread_control_set_status(context.thread_control,
                            THREAD_CONTROL_STATUS_STARTED);
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(!result.can_resume);
  assert(result.last_completed_stage == 2);
  // Stage 0, stage 1, and the completed stage-2 candidate are all reused.
  assert(scenario_counts[0] == 0);
  assert(scenario_counts[1] == 0);
  assert(scenario_counts[2] == 7);
  assert(result.n_cand_outcomes == 2);
  for (int index = 0; index < result.n_cand_outcomes; index++) {
    assert(result.cand_outcomes[index].fidelity == 3);
    assert(result.cand_outcomes[index].rows[0].pv != NULL);
    assert(strlen(result.cand_outcomes[index].rows[0].pv) > 0);
  }
  PegResult fresh = {0};
  args.resume = false;
  memset(scenario_counts, 0, sizeof(scenario_counts));
  peg_poll_reset(poll);
  peg_solve(&args, &fresh, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(scenario_counts[0] > 0 && scenario_counts[1] == 14 &&
         scenario_counts[2] == 14);
  assert(result.n_top_cands == fresh.n_top_cands);
  for (int index = 0; index < result.n_top_cands; index++) {
    assert(result.top_cands[index].win_pct == fresh.top_cands[index].win_pct);
    assert(result.top_cands[index].mean_spread ==
           fresh.top_cands[index].mean_spread);
    assert(result.top_cands[index].weight_sum ==
           fresh.top_cands[index].weight_sum);
  }
  peg_result_destroy(&fresh);
  // A changed search setting invalidates the checkpoint even with resume set.
  args.resume = true;
  args.num_stages = 1;
  memset(scenario_counts, 0, sizeof(scenario_counts));
  peg_poll_reset(poll);
  peg_solve(&args, &fresh, error_stack);
  assert(scenario_counts[0] > 0 && scenario_counts[1] == 14);
  peg_result_destroy(&fresh);
  peg_result_destroy(&result);
  peg_checkpoint_destroy(args.checkpoint);
  peg_poll_destroy(poll);
  validated_moves_destroy(moves);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// A solve stopped by its time limit over and over, and resumed each time,
// chooses as one that never was.
void test_peg_resumed_solve_chooses_the_same(void) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20");
  ErrorStack *error_stack = error_stack_create();
  // The first limit is over before any play is scored.
  static const int stage_top_k[] = {6, 4, 2};
  static const int thread_counts[] = {1, 4};
  for (int count_idx = 0; count_idx < 2; count_idx++) {
    PegArgs args = {0};
    args.game = config_get_game(config);
    args.thread_control = config_get_thread_control(config);
    args.num_threads = thread_counts[count_idx];
    args.stage_top_k = stage_top_k;
    args.num_stages = 3;
    PegResult whole = {0};
    peg_solve(&args, &whole, error_stack);
    assert(error_stack_is_empty(error_stack));
    assert(!whole.can_resume && whole.last_full_stage == 3);
    assert(!whole.last_stage_partial);

    // The limit grows, so that a slow machine gets there too.
    args.checkpoint = peg_checkpoint_create();
    args.time_budget_seconds = 0.001;
    PegResult resumed = {0};
    int num_solves = 1;
    peg_solve(&args, &resumed, error_stack);
    args.resume = true;
    while (resumed.last_full_stage < 3) {
      assert(error_stack_is_empty(error_stack));
      peg_result_destroy(&resumed);
      args.time_budget_seconds *= 1.1;
      peg_solve(&args, &resumed, error_stack);
      num_solves++;
    }
    printf("solved in %d parts\n", num_solves);
    assert(error_stack_is_empty(error_stack));
    assert(num_solves > 1);
    assert(resumed.last_full_stage == 3);
    assert(resumed.last_full_stage_changed_best ==
           whole.last_full_stage_changed_best);
    assert(compare_moves_without_equity(&resumed.best_move, &whole.best_move,
                                        true) == -1);
    assert(resumed.n_top_cands == whole.n_top_cands);
    for (int cand_idx = 0; cand_idx < whole.n_top_cands; cand_idx++) {
      assert(resumed.top_cands[cand_idx].win_pct ==
             whole.top_cands[cand_idx].win_pct);
      assert(resumed.top_cands[cand_idx].mean_spread ==
             whole.top_cands[cand_idx].mean_spread);
    }
    peg_checkpoint_destroy(args.checkpoint);
    peg_result_destroy(&resumed);
    peg_result_destroy(&whole);
  }
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Exercises PegArgs.inner_top_k. On a 2-in-bag board (so non-emptying cands
// leave the opponent tiles to draw, where the model and its cap actually bite),
// solve one candidate pessimistically with the cap off (k=0, the unbounded
// worst-case opponent) and on (k=1, the opponent weighs only its best-equity
// reply). Capping the opponent can only help the mover, so the capped win% must
// be >= the uncapped win%.
static void test_peg_main_inner_top_k(void) {
  const char *cgp =
      "cgp 5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1V3/5N3L1E3/5G2VELDT2/5E3S5/"
      "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/"
      "3QUOIT1PINNER/4RENEGADE2P ACDIOT?/AIIIOSU 431/392 0 -lex CSW24";
  Config *config = config_create_or_die("set -threads 4 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();

  // Pick a one-tile play: with 2 in the bag the mover then draws only one, so
  // the opponent still has a tile to draw and every leaf is non-emptier — the
  // case where the pessimistic model and its inner_top_k cap actually run.
  MoveList *gen_ml = move_list_create(4096);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = gen_ml,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  const int n_gen = move_list_get_count(gen_ml);
  assert(n_gen >= 1);
  const Move *cand = NULL;
  for (int i = 0; i < n_gen; i++) {
    const Move *m = move_list_get_move(gen_ml, i);
    if (move_get_tiles_played(m) == 1) {
      cand = m;
      break;
    }
  }
  assert(cand != NULL);
  const Move *only[1] = {cand};

  PegArgs base;
  memset(&base, 0, sizeof(base));
  base.game = game;
  base.thread_control = config_get_thread_control(config);
  base.num_threads = 4;
  base.time_budget_seconds = 30.0;
  base.opp_model = PEG_OPP_PESSIMISTIC;
  base.only_moves = only;
  base.n_only_moves = 1;

  PegResult uncapped;
  PegResult capped;
  memset(&uncapped, 0, sizeof(uncapped));
  memset(&capped, 0, sizeof(capped));

  base.inner_top_k = 0; // unbounded worst-case opponent
  peg_solve(&base, &uncapped, error_stack);
  assert(error_stack_is_empty(error_stack));

  base.inner_top_k = 1; // opponent weighs only its best-equity reply
  peg_solve(&base, &capped, error_stack);
  assert(error_stack_is_empty(error_stack));

  assert(uncapped.n_top_cands == 1 && capped.n_top_cands == 1);
  const double win_uncapped = uncapped.top_cands[0].win_pct;
  const double win_capped = capped.top_cands[0].win_pct;
  const double spread_uncapped = uncapped.top_cands[0].mean_spread;
  const double spread_capped = capped.top_cands[0].mean_spread;
  // Capping the opponent can only help (or not change) the mover, on both the
  // win bucket and the more sensitive spread.
  assert(win_capped >= win_uncapped - 0.0005);
  assert(spread_capped >= spread_uncapped - 0.0005);
  printf("[peg_inner_top_k] pessimistic win %.4f->%.4f spread %.3f->%.3f "
         "(uncapped->capped k=1)\n",
         win_uncapped, win_capped, spread_uncapped, spread_capped);

  peg_result_destroy(&uncapped);
  peg_result_destroy(&capped);
  move_list_destroy(gen_ml);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

enum {
  NUM_SOLVES = 4,
  NUM_ONLY_MOVES = 2,
};

// A nested opponent that chooses from what it can see makes its choice once
// per rack, shared by the scenarios of a candidate's stage, and one thread
// runs the scenarios of a rack. Making the choice again on every scenario
// (PegArgs.nested_choose_per_scenario) must give the same results, on one
// thread and on several, and the choices made must be one for each rack.
static void test_peg_shared_nested_choices(void) {
  const char *const cgps[] = {
      "cgp 7R7/1P3BROADAxES1/RIOJA2N5U1/1N1U1C1I5B1/1O1GIO1O5AW/"
      "1C1AMMON5HI/1L2PE8T/1E1FARLS6I/1S2V2U6N/3FEZ1R1S4G/1QUEsO1TIT5/"
      "HING3ADO5/6AXEL5/6WEEN5/6ED7 EEKLRTY/ 378/403 0 -lex CSW24",
  };
  const int num_cgps = (int)(sizeof(cgps) / sizeof(cgps[0]));
  const int thread_counts[] = {1, 4};
  Config *config = config_create_or_die(
      "set -lex CSW24 -threads 4 -pegpess false -pegtopk 2 -pegplies 2 "
      "-ttfraction 0.03");
  ErrorStack *error_stack = error_stack_create();
  MoveList *gen_ml = move_list_create(4096);
  for (int cgp_idx = 0; cgp_idx < num_cgps; cgp_idx++) {
    load_and_exec_config_or_die(config, cgps[cgp_idx]);
    // The opponent's nested choice is made only after a play that leaves
    // tiles in the bag: solve the best two that place one tile.
    const MoveGenArgs gen_args = {
        .game = config_get_game(config),
        .move_list = gen_ml,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_EQUITY,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&gen_args);
    move_list_sort_moves(gen_ml);
    const Move *only[NUM_ONLY_MOVES];
    int num_only = 0;
    for (int move_idx = 0;
         move_idx < move_list_get_count(gen_ml) && num_only < NUM_ONLY_MOVES;
         move_idx++) {
      const Move *move = move_list_get_move(gen_ml, move_idx);
      if (move_get_tiles_played(move) == 1) {
        only[num_only++] = move;
      }
    }
    assert(num_only == NUM_ONLY_MOVES);
    PegResult results[NUM_SOLVES];
    for (int solve_idx = 0; solve_idx < NUM_SOLVES; solve_idx++) {
      PegArgs args;
      config_fill_peg_args(config, &args);
      assert(args.nested_enabled && !args.nested_pessimistic);
      args.only_moves = only;
      args.n_only_moves = num_only;
      args.num_threads = thread_counts[solve_idx / 2];
      args.nested_choose_per_scenario = solve_idx % 2 == 1;
      memset(&results[solve_idx], 0, sizeof(PegResult));
      peg_solve(&args, &results[solve_idx], error_stack);
      assert(error_stack_is_empty(error_stack));
    }
    // One choice for each rack the opponent can be left with, for each play:
    // the unseen tiles less any two of them. With the opponent's rack unknown,
    // the unseen tiles are the bag's.
    const Bag *bag = game_get_bag(config_get_game(config));
    const int ld_size = ld_get_size(game_get_ld(config_get_game(config)));
    int tile_types = 0;
    int repeated_tile_types = 0;
    for (int ml = 0; ml < ld_size; ml++) {
      const int number_of_ml = bag_get_letter(bag, (MachineLetter)ml);
      tile_types += number_of_ml >= 1 ? 1 : 0;
      repeated_tile_types += number_of_ml >= 2 ? 1 : 0;
    }
    const int opp_racks =
        ((tile_types * (tile_types - 1)) / 2) + repeated_tile_types;
    assert(opp_racks > 1);
    for (int solve_idx = 0; solve_idx < NUM_SOLVES; solve_idx++) {
      assert(results[solve_idx].n_shared_nested_choices ==
             (solve_idx % 2 == 0 ? NUM_ONLY_MOVES * opp_racks : 0));
    }
    const PegResult *shared = &results[0];
    assert(shared->n_top_cands > 0);
    for (int solve_idx = 1; solve_idx < NUM_SOLVES; solve_idx++) {
      const PegResult *other = &results[solve_idx];
      assert(other->n_top_cands == shared->n_top_cands);
      for (int cand_idx = 0; cand_idx < shared->n_top_cands; cand_idx++) {
        const PegRankedCand *shared_cand = &shared->top_cands[cand_idx];
        const PegRankedCand *other_cand = &other->top_cands[cand_idx];
        assert_moves_are_equal(&shared_cand->move, &other_cand->move);
        assert(other_cand->win_count == shared_cand->win_count);
        assert(other_cand->tie_count == shared_cand->tie_count);
        assert(other_cand->weight_sum == shared_cand->weight_sum);
        assert(other_cand->n_scenarios == shared_cand->n_scenarios);
        assert(
            within_epsilon(other_cand->mean_spread, shared_cand->mean_spread));
      }
    }
    for (int solve_idx = 0; solve_idx < NUM_SOLVES; solve_idx++) {
      peg_result_destroy(&results[solve_idx]);
    }
  }
  move_list_destroy(gen_ml);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// ---------------------------------------------------------------------------
// On-demand deep anchors (test.c keys peg1pb / peg1onyx / peg2axe / peg2acid /
// peg3pah / peg4pond): production peg_solve regression pins on studied boards.
//
// Each runs the cascade (full candidate generation, full scenario enumeration,
// default halving schedule capped by max_stage) with the studied move
// pnoprune-protected (PegArgs.protect_moves) so it is carried to the deepest
// stage and scored even when production ranks another move higher — then pins
// THAT move's win%/spread. These are production's own deep values, not
// macondo's guaranteed-win numbers (production's non-emptier leaves are a
// shallow rational playout); the macondo/GillesB move values are cross-checked
// separately in the fast main-suite macondo cases and in peg_pess_test.
//
// macondo CGPs that store an empty opponent rack load the whole unseen pool
// into the bag; redistribute_bag > 0 first repacks it to an N-in-bag position
// (deterministically: smallest N tiles to the bag, the rest to the opponent).
// ---------------------------------------------------------------------------
static void peg_anchor_protected_move(
    const char *name, const char *cgp, const char *move_str,
    int redistribute_bag, PegOppModel opp_model, int inner_top_k,
    int scenario_stride, int max_stage, double budget_seconds,
    double expected_win, double expected_spread, double win_tol,
    double spread_tol) {
  Config *config = config_create_or_die("set -threads 8 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);
  const int mover_idx = game_get_player_on_turn_index(game);
  const Board *board = game_get_board(game);
  const LetterDistribution *ld = game_get_ld(game);
  ErrorStack *error_stack = error_stack_create();

  if (redistribute_bag > 0) {
    peg_redistribute_bag_to_opp(game, mover_idx, redistribute_bag);
  }

  // Find the studied move by its rendered text rather than parsing a move
  // string — robust to playthrough/coordinate input quirks (e.g. a move that
  // opens with a played-through tile like "6F (A)X(E)"). The Move lives in
  // gen_ml, which outlives the solve below.
  MoveList *gen_ml = move_list_create(4096);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = gen_ml,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  const int n_gen = move_list_get_count(gen_ml);
  const Move *studied = NULL;
  StringBuilder *find_sb = string_builder_create();
  for (int i = 0; i < n_gen && studied == NULL; i++) {
    const Move *m = move_list_get_move(gen_ml, i);
    string_builder_clear(find_sb);
    string_builder_add_move(find_sb, board, m, ld, false);
    if (strings_equal(string_builder_peek(find_sb), move_str)) {
      studied = m;
    }
  }
  string_builder_destroy(find_sb);
  if (studied == NULL) {
    log_fatal("[%s] studied move '%s' not generated on this board", name,
              move_str);
  }
  const Move *protect[1] = {studied};

  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 8;
  args.time_budget_seconds = budget_seconds;
  args.max_stage = max_stage;
  args.opp_model = opp_model;
  args.inner_top_k = inner_top_k;
  args.scenario_stride = scenario_stride;
  args.protect_moves = protect;
  args.n_protect_moves = 1;

  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(result.n_top_cands >= 1);

  // The protected studied move is guaranteed to survive every cut; find it in
  // the ranking and read its evaluated win%/spread.
  StringBuilder *studied_sb = string_builder_create();
  string_builder_add_move(studied_sb, board, studied, ld, false);
  const char *studied_text = string_builder_peek(studied_sb);
  double win = -1.0;
  double spread = 0.0;
  StringBuilder *cand_sb = string_builder_create();
  for (int i = 0; i < result.n_top_cands; i++) {
    string_builder_clear(cand_sb);
    string_builder_add_move(cand_sb, board, &result.top_cands[i].move, ld,
                            false);
    if (strings_equal(string_builder_peek(cand_sb), studied_text)) {
      win = result.top_cands[i].win_pct;
      spread = result.top_cands[i].mean_spread;
      break;
    }
  }
  StringBuilder *best_sb = string_builder_create();
  string_builder_add_move(best_sb, board, &result.best_move, ld, false);
  printf("[%s] %s: win=%.4f spread=%+.3f (field best %s, stage %d, %.1fs)\n",
         name, studied_text, win, spread, string_builder_peek(best_sb),
         result.last_completed_stage, ctimer_elapsed_seconds(&result.timer));
  if (win < 0.0) {
    log_fatal("[%s] protected move '%s' missing from ranking", name,
              studied_text);
  }
  const double win_diff = win - expected_win;
  const double abs_win_diff = win_diff < 0.0 ? -win_diff : win_diff;
  if (abs_win_diff > win_tol) {
    log_fatal("[%s] win %.4f outside tolerance %.4f of expected %.4f", name,
              win, win_tol, expected_win);
  }
  const double spread_diff = spread - expected_spread;
  const double abs_spread_diff = spread_diff < 0.0 ? -spread_diff : spread_diff;
  if (abs_spread_diff > spread_tol) {
    log_fatal("[%s] spread %.3f outside tolerance %.3f of expected %.3f", name,
              spread, spread_tol, expected_spread);
  }

  string_builder_destroy(studied_sb);
  string_builder_destroy(cand_sb);
  string_builder_destroy(best_sb);
  move_list_destroy(gen_ml);
  error_stack_destroy(error_stack);
  peg_result_destroy(&result);
  config_destroy(config);
}

// 1-in-bag: engineered position where passing is strictly best (mover and opp
// both hold the same bingo rack with a Q stranded in the bag; any bingo opens
// an opp counter-bingo, while passing wins every one-tile-bag scenario).
void test_peg_1bag_pass_best(void) {
  const char *cgp =
      "cgp 7C6D/7H4LAR/7I2P1ALA/7VOGUE1AG/6RERAN2M1/7S1BY2O1/8OY2Id1/"
      "5JEUX3NEW/3C1U2O3A1E/3O1M6N1B/3ZIP2OAK1E2/2TI1sTIFLERS2/2WED5F1T2/"
      "1HIDEOUT7/VEG1N2IDOL4 AEINRST/AEINRST 372/369 0 -lex CSW24";
  peg_anchor_protected_move("peg1pb", cgp, "pass", /*redistribute_bag=*/0,
                            PEG_OPP_RATIONAL, /*inner_top_k=*/0,
                            /*scenario_stride=*/1, /*max_stage=*/0,
                            /*budget_seconds=*/120.0, /*expected_win=*/1.0,
                            /*expected_spread=*/51.375, /*win_tol=*/0.005,
                            /*spread_tol=*/8.0);
}

// 1-in-bag: macondo TestStraightforward1PEG board (studied play 13L ONYX,
// 7.5/8 = 0.9375 in macondo); here we pin production's value for ONYX.
void test_peg_1bag_onyx(void) {
  const char *cgp =
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20";
  peg_anchor_protected_move("peg1onyx", cgp, "13L ONYX", /*redistribute_bag=*/0,
                            PEG_OPP_RATIONAL, /*inner_top_k=*/0,
                            /*scenario_stride=*/1, /*max_stage=*/0,
                            /*budget_seconds=*/120.0, /*expected_win=*/0.9375,
                            /*expected_spread=*/8.75, /*win_tol=*/0.005,
                            /*spread_tol=*/5.0);
}

// 2-in-bag: macondo TestTwoInBagSingleMove board (studied play 6F (A)X(E),
// 70/72 = 0.9722 in macondo); pin production's value for (A)X(E).
void test_peg_2bag_axe(void) {
  const char *cgp =
      "cgp 1T13/1W3Q9/VERB1U9/1E1OPIUM5C1/1LAWIN1I5O1/1Y3A1E5R1/7V4NO1/"
      "NOTArIZE1C2UN1/6ODAH2LA1/3TAHA2I2LED/2JUT4R2A1O/3G5P4D/3R3BrIEFING/"
      "3I5L4E/3K2DESYNES1M AEFGSTX/EEIOOST 370/341 0 -lex CSW21";
  peg_anchor_protected_move("peg2axe", cgp, "6F (A)X(E)",
                            /*redistribute_bag=*/0, PEG_OPP_RATIONAL,
                            /*inner_top_k=*/0, /*scenario_stride=*/1,
                            /*max_stage=*/0, /*budget_seconds=*/120.0,
                            /*expected_win=*/0.9722, /*expected_spread=*/37.431,
                            /*win_tol=*/0.005, /*spread_tol=*/8.0);
}

// 2-in-bag: GillesB CSW24 board (studied play C6 ACIDOT(I)c, 72/72 in
// GillesB's solver); pin production's value for ACIDOT(I)c.
void test_peg_2bag_acidotic(void) {
  const char *cgp =
      "cgp 5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1V3/5N3L1E3/5G2VELDT2/5E3S5/"
      "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/"
      "3QUOIT1PINNER/4RENEGADE2P ACDIOT?/AIIIOSU 431/392 0 -lex CSW24";
  peg_anchor_protected_move("peg2acid", cgp, "C6 ACIDOT(I)c",
                            /*redistribute_bag=*/0, PEG_OPP_RATIONAL,
                            /*inner_top_k=*/0, /*scenario_stride=*/1,
                            /*max_stage=*/0, /*budget_seconds=*/120.0,
                            /*expected_win=*/1.0, /*expected_spread=*/112.444,
                            /*win_tol=*/0.005, /*spread_tol=*/10.0);
}

// 3-in-bag: macondo manual position #2 (Tunnicliffe v Brennan, CSW21); studied
// play 13M P(AH). max_stage bounds the 3-bag scenario space.
void test_peg_3bag_pah(void) {
  const char *cgp =
      "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
      "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
      "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21";
  peg_anchor_protected_move("peg3pah", cgp, "13M P(AH)", /*redistribute_bag=*/0,
                            PEG_OPP_RATIONAL, /*inner_top_k=*/0,
                            /*scenario_stride=*/1, /*max_stage=*/2,
                            /*budget_seconds=*/240.0, /*expected_win=*/0.6625,
                            /*expected_spread=*/21.532, /*win_tol=*/0.06,
                            /*spread_tol=*/12.0);
}

// 4-in-bag: macondo manual position #1 (Sokol v Walton); studied play
// 2L P(O)ND. The macondo CGP stores an empty opponent rack, so repack the
// unseen pool to a genuine 4-in-bag position first. max_stage bounds the
// 4-bag scenario space.
void test_peg_4bag_pond(void) {
  const char *cgp =
      "cgp 12D2/1U10O2/1p10L2/1R1C3KANJIS2/1I1O3A2U4/1G1T3I2I4/1H1E3Z2C1LOO/"
      "1TED3E1BYWORD/2Q4N3AXE1/1RuBIGOS3I3/F1A5WEAVE2/O1T8E3/V1E5LOURY2/"
      "ENSNARL2HM4/A6TEMP4 DEFNNPT/ 394/365 0 -lex NWL20";
  peg_anchor_protected_move("peg4pond", cgp, "2L P(O)ND",
                            /*redistribute_bag=*/4, PEG_OPP_RATIONAL,
                            /*inner_top_k=*/0, /*scenario_stride=*/1,
                            /*max_stage=*/2, /*budget_seconds=*/240.0,
                            /*expected_win=*/1.0, /*expected_spread=*/46.892,
                            /*win_tol=*/0.01, /*spread_tol=*/10.0);
}

// 3-in-bag pessimistic variant of peg3pah: same P(AH) candidate scored under
// the worst-case opponent model, but bounded so it stays tractable — the
// opponent weighs only its inner_top_k highest-equity replies, and the bag
// orderings are weight-stratified down to ~1/scenario_stride. Pins production's
// bounded-pessimistic value for P(AH) as a regression anchor.
void test_peg_3bag_pah_pessimistic(void) {
  const char *cgp =
      "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
      "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
      "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21";
  peg_anchor_protected_move("peg3pahpess", cgp, "13M P(AH)",
                            /*redistribute_bag=*/0, PEG_OPP_PESSIMISTIC,
                            /*inner_top_k=*/8, /*scenario_stride=*/7,
                            /*max_stage=*/2, /*budget_seconds=*/300.0,
                            /*expected_win=*/0.1765,
                            /*expected_spread=*/-17.216,
                            /*win_tol=*/0.05, /*spread_tol=*/12.0);
}

// 4-in-bag pessimistic variant of peg4pond: same bounded-pessimistic treatment
// (top-8 opponent replies, ~1/7 bag orderings) on the empty-opp pond board
// (repacked to 4-in-bag). Pins production's bounded-pessimistic value for
// P(O)ND.
void test_peg_4bag_pond_pessimistic(void) {
  const char *cgp =
      "cgp 12D2/1U10O2/1p10L2/1R1C3KANJIS2/1I1O3A2U4/1G1T3I2I4/1H1E3Z2C1LOO/"
      "1TED3E1BYWORD/2Q4N3AXE1/1RuBIGOS3I3/F1A5WEAVE2/O1T8E3/V1E5LOURY2/"
      "ENSNARL2HM4/A6TEMP4 DEFNNPT/ 394/365 0 -lex NWL20";
  peg_anchor_protected_move("peg4pondpess", cgp, "2L P(O)ND",
                            /*redistribute_bag=*/4, PEG_OPP_PESSIMISTIC,
                            /*inner_top_k=*/8, /*scenario_stride=*/7,
                            /*max_stage=*/2, /*budget_seconds=*/240.0,
                            /*expected_win=*/0.9876, /*expected_spread=*/31.082,
                            /*win_tol=*/0.02, /*spread_tol=*/12.0);
}

// Verify that peg_solve accepts a position without returning a
// bag-out-of-range error. The best-equity move is used as the single
// candidate so no expensive move search or multi-stage cascade runs.
static void peg_assert_bag_accepted(const char *name, const char *cgp) {
  Config *config = config_create_or_die("set -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  Game *game = config_get_game(config);

  MoveList *gen_ml = move_list_create(1);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = gen_ml,
      .move_record_type = MOVE_RECORD_BEST,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  assert(move_list_get_count(gen_ml) == 1);
  const Move *only_moves[1] = {move_list_get_move(gen_ml, 0)};

  ErrorStack *error_stack = error_stack_create();
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.game = game;
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 1;
  args.only_moves = only_moves;
  args.n_only_moves = 1;

  PegResult result;
  memset(&result, 0, sizeof(result));
  peg_solve(&args, &result, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    char *err = error_stack_get_string_and_reset(error_stack);
    log_fatal("[%s] peg_solve unexpectedly failed: %s", name, err);
  }
  assert(result.n_top_cands == 1);
  assert(result.top_cands[0].win_pct >= 0.0 &&
         result.top_cands[0].win_pct <= 1.0);
  printf("[%s] accepted: win=%.4f spread=%+.3f\n", name,
         result.top_cands[0].win_pct, result.top_cands[0].mean_spread);

  peg_result_destroy(&result);
  error_stack_destroy(error_stack);
  move_list_destroy(gen_ml);
  config_destroy(config);
}

// Verifies the opp-rack bag adjustment fix for the direct peg_solve API.
// Two variants of the 1-in-bag ONYX position are tested:
//   - Empty opp rack: all opp tiles hidden in the game bag (raw bag = 8,
//     effective = 1 after subtracting the 7 unknown opp tiles).
//   - Partial opp rack (3 tiles): 4 opp tiles hidden in the game bag (raw
//     bag = 5, effective = 1 after subtracting 4 unknown tiles).
// Both should be accepted as 1-in-bag positions; previously both failed with
// a bag-out-of-range error.
static void test_peg_opp_rack_sizes(void) {
  // Empty opp rack: raw bag = 7 (opp) + 1 (real) = 8; effective = 1.
  peg_assert_bag_accepted(
      "peg_opp_empty",
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ 356/378 0 -lex NWL20");
  // Partial opp rack (3 of 7 tiles known): raw bag = 4 (opp) + 1 (real) = 5;
  // effective = 1. Opp originally held ACEISUY; keeping ACE and leaving ISUY
  // as unknown tiles in the bag exercises the (RACK_SIZE - opp_rack_size)
  // subtraction with a non-zero starting count.
  peg_assert_bag_accepted(
      "peg_opp_partial",
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACE 356/378 0 -lex NWL20");
}

// Verifies the opp-rack bag adjustment fix through the CLI command path
// (config / cgp / peg <pegonly>), exercising both the empty and partial
// opp-rack cases on the same 1-in-bag ONYX board.
static void test_peg_opp_rack_sizes_cli(void) {
  Config *config = config_create_or_die("set -s1 score -s2 score");

  // Empty opp rack: the game bag holds all 7 opp tiles plus the 1 real bag
  // tile; peg should subtract the 7 unknown opp tiles and see a 1-in-bag
  // position.
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ 356/378 0 -lex NWL20");
  load_and_exec_config_or_die(config, "peg only 13L.ONYX");
  assert(config_get_peg_result(config)->last_completed_stage >= 0);
  printf("[peg_cli_opp_empty] accepted: win=%.4f\n",
         config_get_peg_result(config)->best_win);

  // Partial opp rack (3 tiles known): the game bag holds 4 unknown opp tiles
  // plus the 1 real bag tile; peg should subtract (RACK_SIZE - 3) = 4 and
  // see a 1-in-bag position.
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACE 356/378 0 -lex NWL20");
  load_and_exec_config_or_die(config, "peg only 13L.ONYX");
  assert(config_get_peg_result(config)->last_completed_stage >= 0);
  printf("[peg_cli_opp_partial] accepted: win=%.4f\n",
         config_get_peg_result(config)->best_win);

  config_destroy(config);
}

// Feed synthetic per-ordering rows to the outcomes-cell renderer and assert the
// compact string. Decouples the rendering from a live solve.
static void assert_outcomes_eq(const PegPerScenario *rows, int n_rows,
                               const char *expected) {
  char *got = peg_build_outcomes_string_rows(rows, n_rows);
  if (strcmp(got, expected) != 0) {
    printf("[peg_outcomes] expected '%s' got '%s'\n", expected, got);
  }
  assert(strcmp(got, expected) == 0);
  free(got);
}

static void test_peg_outcomes_string(void) {
  // A 2-tile play (drawn pair + one bag tile left): the mover draws its two
  // tiles together, so every draw must lead with the 2-tile multiset (DH/A, not
  // D/H/A). Draws with the same total tiles but a different drawn pair stay
  // distinct (DH/R and DR/H, never a merged D/HR). Three wins, three losses, so
  // the shorter (here equal -> win) list is the one shown.
  const PegPerScenario two_tile[] = {
      {.drawn = "DH", .remaining = "A", .weight = 2, .mover_total = 5},
      {.drawn = "DH", .remaining = "R", .weight = 2, .mover_total = 5},
      {.drawn = "DR", .remaining = "H", .weight = 2, .mover_total = 5},
      {.drawn = "DR", .remaining = "A", .weight = 2, .mover_total = -5},
      {.drawn = "FR", .remaining = "A", .weight = 2, .mover_total = -5},
      {.drawn = "FR", .remaining = "D", .weight = 2, .mover_total = -5},
  };
  assert_outcomes_eq(two_tile, 6, "W: DH/Ax2 DH/Rx2 DR/Hx2");

  // A play that draws the whole bag (no remainder): the draw is a bare
  // multiset, no slash.
  const PegPerScenario no_remainder[] = {
      {.drawn = "AD", .remaining = "", .weight = 4, .mover_total = 5},
      {.drawn = "EI", .remaining = "", .weight = 4, .mover_total = -5},
  };
  assert_outcomes_eq(no_remainder, 2, "W: ADx4");

  // A 1-tile draw with a 2-tile bag remainder. When both remainder orderings
  // share a bucket the remainder collapses to a multiset behind the prefix
  // (X/YZ); the weights of its orderings sum into the one token.
  const PegPerScenario rem_multiset[] = {
      {.drawn = "X", .remaining = "YZ", .weight = 3, .mover_total = 5},
      {.drawn = "X", .remaining = "ZY", .weight = 3, .mover_total = 5},
      {.drawn = "X", .remaining = "AB", .weight = 3, .mover_total = -5},
      {.drawn = "X", .remaining = "BA", .weight = 3, .mover_total = -5},
  };
  assert_outcomes_eq(rem_multiset, 4, "W: X/YZx6");

  // Same prefix, but the remainder orderings split across buckets, so the
  // remainder is "/"-segmented behind the drawn prefix (X/Y/Z).
  const PegPerScenario rem_split[] = {
      {.drawn = "X", .remaining = "YZ", .weight = 4, .mover_total = 5},
      {.drawn = "X", .remaining = "ZY", .weight = 4, .mover_total = -5},
  };
  assert_outcomes_eq(rem_split, 2, "W: X/Y/Zx4");

  // A tie draw with no losing draw (the ONYX case from the bug report). The old
  // "shorter list wins" logic picked the empty loss list and rendered a bare
  // "L:". Now wins (the largest list) is left implied and the tie is shown.
  // Because the tie list is the only one shown (losses is empty), "T: E" alone
  // can't say whether the implied majority is wins or losses, so it is named.
  const PegPerScenario tie_no_loss[] = {
      {.drawn = "A", .remaining = "", .weight = 1, .mover_total = 5},
      {.drawn = "B", .remaining = "", .weight = 1, .mover_total = 5},
      {.drawn = "E", .remaining = "", .weight = 1, .mover_total = 0},
  };
  assert_outcomes_eq(tie_no_loss, 3, "T: E, otherwise wins");

  // A tie draw with no winning draw: losses are the largest list, left implied,
  // and the tie is the only list shown, so the implied loss is named.
  const PegPerScenario tie_no_win[] = {
      {.drawn = "P", .remaining = "", .weight = 1, .mover_total = -5},
      {.drawn = "Q", .remaining = "", .weight = 1, .mover_total = -5},
      {.drawn = "X", .remaining = "", .weight = 1, .mover_total = 0},
  };
  assert_outcomes_eq(tie_no_win, 3, "T: X, otherwise loses");

  // All three buckets: the largest list (here losses) is implied; the two
  // shorter lists -- wins and the tie -- are printed comma-separated, in
  // wins/ties/loss order.
  const PegPerScenario win_tie_loss[] = {
      {.drawn = "C", .remaining = "", .weight = 1, .mover_total = 5},
      {.drawn = "U", .remaining = "", .weight = 1, .mover_total = 5},
      {.drawn = "Y", .remaining = "", .weight = 1, .mover_total = 5},
      {.drawn = "D", .remaining = "", .weight = 1, .mover_total = -5},
      {.drawn = "F", .remaining = "", .weight = 1, .mover_total = -5},
      {.drawn = "G", .remaining = "", .weight = 1, .mover_total = -5},
      {.drawn = "H", .remaining = "", .weight = 1, .mover_total = -5},
      {.drawn = "E", .remaining = "", .weight = 1, .mover_total = 0},
  };
  assert_outcomes_eq(win_tie_loss, 8, "W: C U Y, T: E");

  // Ties are the most common result: the tie list is the largest, so it is the
  // one left implied. A tie majority is rare, so it is named explicitly with a
  // trailing ", otherwise ties" after the shorter win / loss lists.
  const PegPerScenario tie_majority[] = {
      {.drawn = "A", .remaining = "", .weight = 1, .mover_total = 5},
      {.drawn = "B", .remaining = "", .weight = 1, .mover_total = -5},
      {.drawn = "C", .remaining = "", .weight = 1, .mover_total = 0},
      {.drawn = "D", .remaining = "", .weight = 1, .mover_total = 0},
      {.drawn = "E", .remaining = "", .weight = 1, .mover_total = 0},
  };
  assert_outcomes_eq(tie_majority, 5, "W: A, L: B, otherwise ties");
}

// The leading candidates of a solve, each with its win%, its mean spread when
// that is known, and a c when it was cut.
static char *solve_and_describe_candidates(Config *config, int max_cands) {
  PegArgs args;
  config_fill_peg_args(config, &args);
  args.time_budget_seconds = 0;
  PegResult result;
  ErrorStack *error_stack = error_stack_create();
  peg_solve(&args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  const Game *game = config_get_game(config);
  StringBuilder *description = string_builder_create();
  for (int cand_idx = 0; cand_idx < result.n_top_cands && cand_idx < max_cands;
       cand_idx++) {
    const PegRankedCand *cand = &result.top_cands[cand_idx];
    if (cand_idx > 0) {
      string_builder_add_string(description, " ");
    }
    string_builder_add_move(description, game_get_board(game), &cand->move,
                            game_get_ld(game), false);
    string_builder_add_formatted_string(description, "=%.4f", cand->win_pct);
    if (!cand->spread_unknown) {
      string_builder_add_formatted_string(description, "/%+.2f",
                                          cand->mean_spread);
    }
    if (cand->cut) {
      string_builder_add_string(description, "c");
    }
  }
  peg_result_destroy(&result);
  return string_builder_dump_and_destroy(description, NULL);
}

// Nested choices stop valuing a play once it cannot be the one chosen: at a
// player's last stage in a complete solve, and among the opponent's replies in
// a staged one. What is chosen, and what it is worth, must not change, so these
// are the results of solves that valued every play in full.
static void test_peg_nested_cutoffs_keep_results(void) {
  static const char *const cgps[] = {
      "7R7/1P3BROADAxES1/RIOJA2N5U1/1N1U1C1I5B1/1O1GIO1O5AW/1C1AMMON5HI/1"
      "L2PE8T/1E1FARLS6I/1S2V2U6N/3FEZ1R1S4G/1QUEsO1TIT5/HING3ADO5/6AXEL5"
      "/6WEEN5/6ED7 EEKLRTY/ADEIITT 378/403 0 -lex CSW24",
      "DOGBANES7/I14/S14/H14/O9A4/UP8B3G/sI1ATAP1FOUER1E/EERY1DADAIsM2N/2"
      "EE1ALAN1I3I/4OWLY2V2KI/1VIEWS3LEFTE1/2THO4U1URN1/9L1GOT1/9Z2N2/10C"
      "ACTI EMOQRRT/DEINORS 372/379 0 -lex CSW24",
      "7U3FE2/7NOWhENCE/6LI3RE1N/6UT3V2D/4ViZIRATE2M/7S1YON1PO/4F2E3T1IS/"
      "3JOBED4SAT/3ALE6T2/4K7AB1/4WO6LI1/4AGA5L2/4YEX5EH1/1GUISE6DO1/QI3D"
      "ROICH2N1 AGMNPRU/AEIIORT 403/442 0 -lex CSW24",
      "14D/13QI/12O1A/12V1B/10KNELL/5PRIMY2R1E/2COOEE5F2/3HEADY1TOEIER/1V"
      "IM3UNAU1T2/4PWNS7/2AGIO2AZOTED1/UNWISE2HAbITAN/2AN1SaLIGOT1D1/7U5O"
      "1/7G7 ACEEIRS/BFJLRRX 255/368 0 -lex CSW24",
  };
  static const struct {
    int cgp_idx;
    bool staged;
    const char *expected;
  } cases[] = {
      {0, false, "A8 YET=0.0000 A8 YER=0.0000 A8 YE=0.0000 M6 KELTY=0.0000"},
      {0, true,
       "A8 YET=0.0000/-1.00 A8 YE=0.0000/-6.00 A8 YER=0.0000/-8.00 A7 "
       "EYER=0.0000/-10.00 K1 T(A)LKY=0.0000/-12.00"},
      {1, false,
       "G1 (E)RM=0.0000 H1 (S)TORM=0.0000 O14 Q(I)=0.0000 H1 (S)MORE=0"
       ".0000"},
      {1, true,
       "H1 (S)TORM=0.0000/-48.00 G1 (E)RM=0.0000/-49.00 H1 (S)MORE=0.0"
       "000/-61.00 H1 (S)MOTE=0.0000/-62.00 G1 (E)MOTE=0.0000/-63.00"},
      {2, false,
       "7G P(E)R=0.0000 F4 R(i)P=0.0000 7G R(E)P=0.0000 F4 P(i)R=0.000"
       "0"},
      {2, true,
       "I1 G(O)PU(R)A=0.0000/-9.00 C13 R(U)N=0.0000/-9.00 L12 AR=0.000"
       "0/-13.00 7G P(E)R=0.0000/-30.00 9C P(ALE)R=0.0000/-31.00"},
      {3, false,
       "15H (G)RAECISE=1.0000 14N (O)E=0.5000c 7L E(F)=0.5000c 7M (F)E"
       "=0.5000c"},
      {3, true,
       "15H (G)RAECISE=1.0000/+2.00 B8 E(V)E=0.0000/-22.00 G5 E(RED)=0"
       ".0000/-53.00 5G EA=0.0000/-83.00 7L E(F)=0.0000/-87.50"},
  };
  for (size_t case_idx = 0; case_idx < sizeof(cases) / sizeof(cases[0]);
       case_idx++) {
    Config *config = config_create_or_die(
        cases[case_idx].staged
            ? "set -lex CSW24 -threads 1 -pegoutcomes false -pegtopk 8,4,2"
            : "set -lex CSW24 -threads 1 -pegoutcomes false");
    char *command =
        get_formatted_string("cgp %s", cgps[cases[case_idx].cgp_idx]);
    load_and_exec_config_or_die(config, command);
    free(command);
    char *description =
        solve_and_describe_candidates(config, cases[case_idx].staged ? 5 : 4);
    assert_strings_equal(description, cases[case_idx].expected);
    free(description);
    config_destroy(config);
  }
}

void test_peg(void) {
  log_set_level(LOG_FATAL);
  test_peg_outcomes_string();
  test_peg_main_1bag_pass();
  test_peg_main_2bag_single();
  test_peg_main_3bag_single();
  test_peg_main_4bag_single();
  test_peg_greedy_shared_plies_match();
  test_peg_short_budget_interrupts();
  test_peg_stopped_seed_keeps_top_equity();
  test_peg_protected_keeps_stage_order();
  test_peg_partial_stage_keeps_leader();
  test_peg_cut_stage_needs_ranked_leader();
  test_peg_spent_budget_reports_unscored();
  test_peg_main_opp_models();
  test_peg_main_pnoprune();
  test_peg_main_progress_detail();
  test_peg_discarded_stage_outcomes();
  test_peg_interrupted_candidate_outcomes();
  test_peg_resumed_solve_chooses_the_same();
  test_peg_main_inner_top_k();
  test_peg_shared_nested_choices();
  // Cases drawn from the macondo codebase + pre-endgame manual.
  test_peg_macondo_only_onyx();
  test_peg_shared_endgame_tt_matches_single_worker();
  test_peg_macondo_french_pass();
  test_peg_macondo_axe();
  test_peg_macondo_pah_slice();
  test_peg_macondo_pond_slice();
  test_peg_main_cli();
  test_peg_complete_threads_match();
  test_peg_nested_lending_matches();
  test_peg_nested_cutoffs_keep_results();
  test_peg_generate_all_moves();
  test_peg_table_fraction();
  test_peg_without_table();
  test_peg_cut_on_last_draw_is_solved();
  test_peg_pegonly_positional_arg();
  test_peg_new_game_drops_previous_peg();
  test_peg_protected_moves_positional();
  test_peg_bag_emptying_move_split();
  test_peg_pegonly_empty();
  test_peg_pegonly_empty_no_moves();
  // Opp-rack bag adjustment fix: empty and partial opp racks.
  test_peg_opp_rack_sizes();
  test_peg_opp_rack_sizes_cli();
  // Bag-emptying-guarantee exception: bag above PEG_MAX_BAG.
  test_peg_bag_emptying_guarantee_only_moves();
  test_peg_bag_emptying_guarantee_rejects_short_move();
  test_peg_bag_emptying_guarantee_rejects_exchange();
  test_peg_bag_emptying_guarantee_no_only_moves_rejects();
  test_peg_pegonly_empty_above_max_bag_cli();
  test_peg_pegonly_empty_at_rack_size_cli();
}
