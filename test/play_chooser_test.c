#include "play_chooser_test.h"

#include "../src/compat/ctime.h"
#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/inference_defs.h"
#include "../src/def/lamc_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/peg_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_timer.h"
#include "../src/ent/inference_args.h"
#include "../src/ent/inference_cube.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/lamc_args.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/win_pct.h"
#include "../src/impl/config.h"
#include "../src/impl/endgame.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/inference.h"
#include "../src/impl/lamc.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/move_gen_base.h"
#include "../src/impl/peg.h"
#include "../src/impl/play_chooser.h"
#include "../src/impl/rack_draw.h"
#include "../src/impl/random_variable.h"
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

enum {
  // Doublings of a 10 ms budget, up to nearly three hours.
  SIM_SIZE_NUM_DOUBLINGS = 20,
  // The tiles in the bag where the sizes are asked for, and threads enough to
  // pay for more than the smallest sim in a fraction of a second.
  SIM_SIZE_BAG = 50,
  SIM_SIZE_MANY_THREADS = 40,
  // The candidates of the sims a movegen budget cuts short, the seeds of
  // those that sample several candidates, and the threads of the one that
  // runs on several (see test_starved_sim_plays_top_static_candidate).
  STARVED_SIM_NUM_CANDIDATES = 15,
  STARVED_SIM_NUM_SEEDS = 8,
  STARVED_SIM_NUM_THREADS = 4,
  // A movegen budget for the move that lets a sim of two plies sample every
  // one of those candidates several times.
  SAMPLED_SIM_MOVEGEN_BUDGET = 200,
  // The plays chosen both by choose and as autoplay does.
  COMPARED_CHOICES = 6,
};

static void test_game_timer(void) {
  GameTimer game_timer;
  game_timer_reset(&game_timer, 0.0);
  assert(game_timer_is_untimed(&game_timer));
  assert(!game_timer_is_expired(&game_timer, 0));
  assert(game_timer_get_seconds_remaining(&game_timer, 0) > 1000000.0);

  game_timer_reset(&game_timer, 60.0);
  assert(!game_timer_is_untimed(&game_timer));
  game_timer_start_turn(&game_timer, 0);
  ctime_nap(0.02);
  game_timer_end_turn(&game_timer);
  assert(game_timer_get_seconds_used(&game_timer, 0) > 0.0);
  assert(game_timer_get_seconds_used(&game_timer, 1) == 0.0);
  assert(game_timer_get_seconds_remaining(&game_timer, 0) < 60.0);
  assert(game_timer_get_seconds_remaining(&game_timer, 1) == 60.0);
  assert(!game_timer_is_expired(&game_timer, 0));

  // Starting a new turn ends the previous one.
  game_timer_start_turn(&game_timer, 1);
  ctime_nap(0.02);
  game_timer_start_turn(&game_timer, 0);
  assert(game_timer_get_seconds_used(&game_timer, 1) > 0.0);
  game_timer_end_turn(&game_timer);

  game_timer_reset(&game_timer, 0.01);
  game_timer_start_turn(&game_timer, 0);
  ctime_nap(0.02);
  game_timer_end_turn(&game_timer);
  assert(game_timer_is_expired(&game_timer, 0));
  assert(!game_timer_is_expired(&game_timer, 1));
  assert(game_timer_get_overtime_seconds(&game_timer, 0) > 0.0);
  assert(game_timer_get_overtime_seconds(&game_timer, 1) == 0.0);

  game_timer_reset_for_players(&game_timer, 0.01, 0.0);
  assert(!game_timer_is_untimed(&game_timer));
  assert(!game_timer_player_is_untimed(&game_timer, 0));
  assert(game_timer_player_is_untimed(&game_timer, 1));
  assert(game_timer_get_seconds_remaining(&game_timer, 0) == 0.01);
  assert(isinf(game_timer_get_seconds_remaining(&game_timer, 1)));
}

static void test_play_chooser_clock_budget(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 "
              "AEINRST/DEILNOR 0/0 0 -lex CSW21;");
  const Game *game = config_get_game(config);
  const int player_on_turn_index = game_get_player_on_turn_index(game);
  GameTimer game_timer;
  game_timer_reset(&game_timer, 1.0);
  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .game_timer = &game_timer,
      .overtime_period_seconds = 60.0,
  };

  // The main clock is split across the estimated remaining plays, with a
  // reserve rather than a forced minimum that can overspend the clock.
  const double initial_budget =
      play_chooser_get_seconds_for_move(&strategy, game);
  assert(initial_budget >= 0.05 && initial_budget < 0.1);

  // An increment is shared out for every play left but the last. No play may
  // spend one still to come.
  strategy.increment_seconds = 0.2;
  const double increment_budget =
      play_chooser_get_seconds_for_move(&strategy, game);
  assert(increment_budget > initial_budget + 0.15);
  assert(increment_budget < initial_budget + 0.2);
  strategy.increment_seconds = 60.0;
  const double capped_budget =
      play_chooser_get_seconds_for_move(&strategy, game);
  assert(capped_budget > 0.8 && capped_budget < 1.0);
  strategy.increment_seconds = 0.0;

  // Once flag fall starts the first penalty period, its remaining paid-for
  // time can be budgeted. Near the next boundary, search stops so static move
  // generation has enough reserve not to start another penalty period.
  GameTimer first_overtime_timer = game_timer;
  first_overtime_timer.seconds_used[player_on_turn_index] = 1.0;
  strategy.game_timer = &first_overtime_timer;
  assert(play_chooser_get_seconds_for_move(&strategy, game) > 1.0);
  GameTimer next_period_boundary_timer = game_timer;
  next_period_boundary_timer.seconds_used[player_on_turn_index] = 60.9;
  strategy.game_timer = &next_period_boundary_timer;
  assert(play_chooser_get_seconds_for_move(&strategy, game) == 0.0);

  // If another period has already started, budget within that period rather
  // than continuing an unbounded overrun.
  GameTimer second_overtime_timer = game_timer;
  second_overtime_timer.seconds_used[player_on_turn_index] = 61.001;
  strategy.game_timer = &second_overtime_timer;
  assert(play_chooser_get_seconds_for_move(&strategy, game) > 1.0);

  // Callers without an overtime policy fall back to static after flag fall.
  strategy.overtime_period_seconds = 0.0;
  assert(play_chooser_get_seconds_for_move(&strategy, game) == 0.0);

  // An explicit per-move budget remains independent of the game clock.
  strategy.fixed_seconds_per_move = 0.125;
  assert(play_chooser_get_seconds_for_move(&strategy, game) == 0.125);
  config_destroy(config);
}

static bool is_near(double value, double expected) {
  return fabs(value - expected) < 1e-9;
}

// The clock rules move time between moves, and let a hard one take a part of
// what is set aside for later ones.
static void test_clock_rules(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  // 86 tiles in the bag, so 13 plays each: this sim, nine more with over 12
  // tiles left, one late one, and two endgame plays.
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 "
              "AEINRST/DEILNOR 0/0 0 -lex CSW21;");
  const Game *game = config_get_game(config);
  assert(game_get_real_bag_size(game) == 86);
  GameTimer game_timer;
  game_timer_reset(&game_timer, 1300.0);
  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .game_timer = &game_timer,
      .overtime_period_seconds = 60.0,
  };
  const PlayChooserMoveTime even = play_chooser_get_move_time(&strategy, game);
  assert(even.on_clock && even.overrun_seconds == 0.0);
  assert(even.seconds > 99.9 && even.seconds <= 100.0);

  // A late sim with a larger share leaves the others less.
  strategy.clock_rules.late_sim_weight = 1.5;
  PlayChooserMoveTime move_time = play_chooser_get_move_time(&strategy, game);
  assert(is_near(move_time.seconds, even.seconds * 13.0 / 13.5));
  strategy.clock_rules.late_sim_weight = 0.0;

  // A sim may run on to twice its slice, and never past 60 thread-seconds.
  strategy.clock_rules.overrun_slices = 2.0;
  move_time = play_chooser_get_move_time(&strategy, game);
  assert(move_time.seconds == even.seconds && move_time.overrun_seconds == 0.0);
  game_timer_reset(&game_timer, 130.0);
  move_time = play_chooser_get_move_time(&strategy, game);
  assert(move_time.seconds > 9.9 && move_time.seconds <= 10.0);
  assert(is_near(move_time.overrun_seconds, move_time.seconds));
  // It takes at most a quarter of what the ten later sims have.
  strategy.clock_rules.overrun_slices = 5.0;
  move_time = play_chooser_get_move_time(&strategy, game);
  assert(is_near(move_time.overrun_seconds, move_time.seconds * 2.5));
  strategy.num_threads = 4;
  move_time = play_chooser_get_move_time(&strategy, game);
  assert(is_near(move_time.overrun_seconds, 15.0 - move_time.seconds));
  strategy.num_threads = 1;

  // Not in overtime, nor without a clock.
  game_timer.seconds_used[0] = 131.0;
  game_timer.seconds_used[1] = 131.0;
  move_time = play_chooser_get_move_time(&strategy, game);
  assert(move_time.seconds > 1.0 && move_time.overrun_seconds == 0.0);
  strategy.fixed_seconds_per_move = 3.0;
  move_time = play_chooser_get_move_time(&strategy, game);
  assert(move_time.seconds == 3.0 && !move_time.on_clock);
  assert(move_time.overrun_seconds == 0.0);
  strategy.fixed_seconds_per_move = 0.0;
  game_timer_reset(&game_timer, 0.0);
  move_time = play_chooser_get_move_time(&strategy, game);
  assert(move_time.seconds == 5.0 && !move_time.on_clock);
  assert(move_time.overrun_seconds == 0.0);
  config_destroy(config);
}

static PlayChooserSimSize get_sim_size(const PlayChooserStrategy *strategy,
                                       double budget_seconds,
                                       const MovegenBudget *movegen_budget) {
  const double thread_seconds = play_chooser_get_sim_thread_seconds(
      strategy, SIM_SIZE_BAG, budget_seconds, movegen_budget);
  return play_chooser_plan_sim(strategy, SIM_SIZE_BAG, thread_seconds,
                               thread_seconds, /*choosing_play=*/true)
      .size;
}

static PlayChooserSimSize
get_timed_sim_size(const PlayChooserStrategy *strategy, double budget_seconds) {
  return get_sim_size(strategy, budget_seconds, /*movegen_budget=*/NULL);
}

// A sim's plays and plies grow with the search its budget pays for: its seconds
// times its threads. What the strategy sets holds at every budget.
static void test_sim_size_scales_with_budget(void) {
  PlayChooserStrategy strategy = {.num_threads = 1};
  PlayChooserSimSize previous = get_timed_sim_size(&strategy, 0.01);
  assert(previous.max_candidates > 1);
  assert(previous.plies >= 2);
  const PlayChooserSimSize smallest = previous;
  double budget_seconds = 0.01;
  for (int doubling_idx = 0; doubling_idx < SIM_SIZE_NUM_DOUBLINGS;
       doubling_idx++) {
    budget_seconds *= 2.0;
    strategy.num_threads = 1;
    const PlayChooserSimSize size =
        get_timed_sim_size(&strategy, budget_seconds);
    assert(size.max_candidates >= previous.max_candidates);
    assert(size.plies >= previous.plies);
    // Half the time on twice the threads pays for the same search.
    strategy.num_threads = 2;
    const PlayChooserSimSize threaded_size =
        get_timed_sim_size(&strategy, budget_seconds / 2.0);
    assert(threaded_size.max_candidates == size.max_candidates);
    assert(threaded_size.plies == size.plies);
    previous = size;
  }
  assert(previous.max_candidates > smallest.max_candidates);
  assert(previous.plies > smallest.plies);

  // No time limit pays for the largest sim, and no thread count means one.
  strategy.num_threads = 0;
  const PlayChooserSimSize untimed = get_timed_sim_size(&strategy, 0.0);
  assert(untimed.max_candidates == previous.max_candidates);
  assert(untimed.plies == previous.plies);

  // An RLAMC sim does not grow.
  strategy.sim_rlamc_args.enabled = true;
  const PlayChooserSimSize rlamc_size = get_timed_sim_size(&strategy, 0.01);
  const PlayChooserSimSize long_rlamc_size =
      get_timed_sim_size(&strategy, 10000.0);
  assert(rlamc_size.max_candidates == 15 && rlamc_size.plies == 4);
  assert(long_rlamc_size.max_candidates == 15 && long_rlamc_size.plies == 4);
  strategy.sim_rlamc_args.enabled = false;

  // The time a LAMC search takes does not count towards the sim's size.
  // Every size leaves the search places to fill beside the static plays it
  // always keeps, without which it would not search at all.
  lamc_args_set_defaults(&strategy.sim_lamc_args);
  strategy.sim_lamc_args.explore_share = 0.5;
  budget_seconds = 0.01;
  for (int doubling_idx = 0; doubling_idx < SIM_SIZE_NUM_DOUBLINGS;
       doubling_idx++) {
    strategy.sim_lamc_args.enabled = false;
    const PlayChooserSimSize size =
        get_timed_sim_size(&strategy, budget_seconds);
    budget_seconds *= 2.0;
    strategy.sim_lamc_args.enabled = true;
    const PlayChooserSimSize lamc_size =
        get_timed_sim_size(&strategy, budget_seconds);
    assert(lamc_size.max_candidates == size.max_candidates);
    assert(lamc_size.plies == size.plies);
    assert(
        lamc_num_handed_on(&strategy.sim_lamc_args, lamc_size.max_candidates) >
        strategy.sim_lamc_args.static_finalists);
  }

  // Past its bag limit LAMC does not search, and the sim has all its time.
  strategy.sim_lamc_args.max_bag = SIM_SIZE_BAG - 1;
  const PlayChooserSimSize past_limit_size =
      get_timed_sim_size(&strategy, 11.0);
  strategy.sim_lamc_args.enabled = false;
  const PlayChooserSimSize no_lamc_size = get_timed_sim_size(&strategy, 11.0);
  assert(past_limit_size.max_candidates == no_lamc_size.max_candidates);
  assert(past_limit_size.plies == no_lamc_size.plies);
  strategy.sim_lamc_args.enabled = true;
  strategy.sim_lamc_args.max_bag = SIM_SIZE_BAG;
  assert(get_timed_sim_size(&strategy, 11.0).max_candidates <
         no_lamc_size.max_candidates);
  strategy.sim_lamc_args.enabled = false;

  // A budget of move generations limits the size, whatever the time, by the
  // generations it has left.
  MovegenBudget movegen_budget;
  movegen_budget_init(&movegen_budget, 15000);
  assert(get_sim_size(&strategy, 10000.0, &movegen_budget).max_candidates ==
         smallest.max_candidates);
  assert(get_sim_size(&strategy, 0.0, &movegen_budget).plies == smallest.plies);
  movegen_budget_init(&movegen_budget, 10000000);
  assert(get_sim_size(&strategy, 0.0, &movegen_budget).max_candidates ==
         untimed.max_candidates);
  assert(get_sim_size(&strategy, 0.01, &movegen_budget).max_candidates ==
         smallest.max_candidates);
  atomic_store(&movegen_budget.spent, 9999000);
  assert(get_sim_size(&strategy, 0.0, &movegen_budget).max_candidates ==
         smallest.max_candidates);

  strategy.sim_plies = 3;
  assert(get_timed_sim_size(&strategy, 0.01).plies == 3);
  assert(get_timed_sim_size(&strategy, 0.01).max_candidates ==
         smallest.max_candidates);
  assert(get_timed_sim_size(&strategy, 10000.0).plies == 3);
  strategy.sim_max_candidates = 7;
  assert(get_timed_sim_size(&strategy, 0.01).max_candidates == 7);
  assert(get_timed_sim_size(&strategy, 10000.0).max_candidates == 7);
}

// LAMC's search takes its share of what the inference left of the slice, cut so
// that the rollouts keep 40% of the slice, and is left out if it is then under
// 10% of it. The branches of a challenge decision go without LAMC and RLAMC.
static void test_sim_plan_shares_the_slice(void) {
  PlayChooserStrategy strategy = {.num_threads = 1};
  strategy.sim_lamc_args.enabled = true;
  strategy.sim_lamc_args.explore_share = 0.3;
  strategy.sim_lamc_args.max_bag = SIM_SIZE_BAG;
  // None is at the 10% itself, where rounding would decide.
  const double left[] = {10.0, 6.0, 5.5, 5.1, 4.9, 1.0};
  const double shares[] = {0.3, 0.3, 1.5 / 5.5, 1.1 / 5.1, 0.0, 0.0};
  for (size_t left_idx = 0; left_idx < sizeof(left) / sizeof(left[0]);
       left_idx++) {
    const PlayChooserSimPlan plan =
        play_chooser_plan_sim(&strategy, SIM_SIZE_BAG, 10.0, left[left_idx],
                              /*choosing_play=*/true);
    assert(is_near(plan.lamc_share, shares[left_idx]));
    assert(!plan.use_rlamc && plan.min_play_iterations == 30);
  }
  // On auto LAMC searches at bags 5 to 8, from 2 thread-seconds left.
  strategy.sim_lamc_args.enabled = false;
  strategy.sim_lamc_auto = true;
  strategy.sim_lamc_args.max_bag = LAMC_DEFAULT_MAX_BAG;
  static const struct {
    int bag_letters;
    double left;
    double share;
  } auto_cases[] = {
      {4, 10.0, 0.0}, {5, 10.0, 0.3}, {8, 10.0, 0.3},     {9, 10.0, 0.0},
      {5, 1.99, 0.0}, {5, 2.0, 0.3},  {5, INFINITY, 0.3}, {9, INFINITY, 0.0},
  };
  for (size_t case_idx = 0;
       case_idx < sizeof(auto_cases) / sizeof(auto_cases[0]); case_idx++) {
    const double case_left = auto_cases[case_idx].left;
    const int case_bag = auto_cases[case_idx].bag_letters;
    assert(is_near(play_chooser_plan_sim(&strategy, case_bag, case_left,
                                         case_left, /*choosing_play=*/true)
                       .lamc_share,
                   auto_cases[case_idx].share));
    assert(is_near(play_chooser_plan_sim(&strategy, case_bag, case_left,
                                         case_left, /*choosing_play=*/false)
                       .lamc_share,
                   0.0));
  }
  strategy.sim_lamc_args.enabled = true;
  strategy.sim_lamc_auto = false;
  strategy.sim_lamc_args.max_bag = SIM_SIZE_BAG;
  // With 13 to 30 tiles in the bag a sim looks four plies deep from 2
  // thread-seconds, unless it values a branch of a challenge decision.
  strategy.sim_lamc_args.enabled = false;
  // NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding)
  static const struct {
    int bag_letters;
    double seconds;
    bool choosing_play;
    int plays;
    int plies;
  } size_cases[] = {
      {12, 4.0, true, 15, 2},  {13, 4.0, true, 15, 4}, {30, 4.0, true, 15, 4},
      {31, 4.0, true, 15, 2},  {20, 1.9, true, 15, 2}, {20, 2.0, true, 15, 4},
      {20, 4.0, false, 15, 2}, {20, 9.9, true, 15, 4}, {20, 10.0, true, 30, 4},
  };
  for (size_t case_idx = 0;
       case_idx < sizeof(size_cases) / sizeof(size_cases[0]); case_idx++) {
    const double seconds = size_cases[case_idx].seconds;
    const PlayChooserSimPlan plan = play_chooser_plan_sim(
        &strategy, size_cases[case_idx].bag_letters, seconds, seconds,
        size_cases[case_idx].choosing_play);
    assert(plan.size.max_candidates == size_cases[case_idx].plays);
    assert(plan.size.plies == size_cases[case_idx].plies);
  }
  strategy.sim_lamc_args.enabled = true;
  // A small share that was not cut is kept.
  strategy.sim_lamc_args.explore_share = 0.05;
  assert(is_near(play_chooser_plan_sim(&strategy, SIM_SIZE_BAG, 10.0, 10.0,
                                       /*choosing_play=*/true)
                     .lamc_share,
                 0.05));
  strategy.sim_lamc_args.explore_share = 0.3;
  assert(is_near(play_chooser_plan_sim(&strategy, SIM_SIZE_BAG, INFINITY,
                                       INFINITY, /*choosing_play=*/true)
                     .lamc_share,
                 0.3));
  assert(is_near(play_chooser_plan_sim(&strategy, SIM_SIZE_BAG + 1, 10.0, 10.0,
                                       /*choosing_play=*/true)
                     .lamc_share,
                 0.0));

  strategy.sim_rlamc_args.enabled = true;
  const PlayChooserSimPlan rlamc_plan = play_chooser_plan_sim(
      &strategy, SIM_SIZE_BAG, 10.0, 10.0, /*choosing_play=*/true);
  assert(rlamc_plan.use_rlamc && rlamc_plan.min_play_iterations == 15);
  const PlayChooserSimPlan branch_plan = play_chooser_plan_sim(
      &strategy, SIM_SIZE_BAG, 10.0, 10.0, /*choosing_play=*/false);
  assert(!branch_plan.use_rlamc && is_near(branch_plan.lamc_share, 0.0));
  assert(branch_plan.min_play_iterations == 30);
  assert(branch_plan.size.max_candidates == 30 && branch_plan.size.plies == 4);
  strategy.sim_min_play_iterations = 7;
  assert(play_chooser_plan_sim(&strategy, SIM_SIZE_BAG, 10.0, 10.0,
                               /*choosing_play=*/true)
             .min_play_iterations == 7);
}

// A share of a movegen budget is spent on its own, and then counts against the
// whole.
static void test_movegen_budget_share(void) {
  MovegenBudget whole;
  movegen_budget_init(&whole, 100);
  MovegenBudgetShare share;
  // Without a budget there is nothing to share.
  gen_start_movegen_budget_share(&share, 10);
  assert(gen_get_movegen_budget() == NULL);
  gen_end_movegen_budget_share(&share);

  (void)gen_set_movegen_budget(&whole);
  gen_start_movegen_budget_share(&share, 30);
  assert(gen_get_movegen_budget() == &share.budget);
  assert(movegen_budget_get_left(gen_get_movegen_budget()) == 30);
  atomic_store(&share.budget.spent, 31);
  assert(gen_movegen_budget_spent());
  gen_end_movegen_budget_share(&share);
  assert(gen_get_movegen_budget() == &whole);
  assert(!gen_movegen_budget_spent());
  assert(movegen_budget_get_left(&whole) == 69);
  // A share is never more than what is left, nor unlimited when that is none.
  gen_start_movegen_budget_share(&share, 1000);
  assert(movegen_budget_get_left(gen_get_movegen_budget()) == 69);
  gen_end_movegen_budget_share(&share);
  atomic_store(&whole.spent, 100);
  gen_start_movegen_budget_share(&share, 1000);
  assert(share.budget.limit == 1);
  gen_end_movegen_budget_share(&share);
  // A limit of 0 leaves the whole budget in place.
  gen_start_movegen_budget_share(&share, 0);
  assert(gen_get_movegen_budget() == &whole);
  gen_end_movegen_budget_share(&share);
  (void)gen_set_movegen_budget(NULL);
  movegen_budget_init(&whole, 0);
  assert(movegen_budget_get_left(&whole) == UINT64_MAX);
}

// The chooser's sims take the size its budget gives them.
static void test_sim_uses_size_of_budget(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 "
              "AEINRST/ 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .win_pcts = win_pcts,
      .num_threads = 1,
      .fixed_seconds_per_move = 0.05,
      .seed = 1,
  };
  const PlayChooserSimSize smallest = get_timed_sim_size(&strategy, 0.05);
  for (int case_idx = 0; case_idx < 4; case_idx++) {
    MovegenBudget movegen_budget;
    movegen_budget_init(&movegen_budget, 15000);
    PlayChooserSimSize expected = smallest;
    if (case_idx == 1) {
      // The chooser's own settings replace the budget's.
      strategy.sim_max_candidates = 4;
      strategy.sim_plies = 3;
      expected = (PlayChooserSimSize){.max_candidates = 4, .plies = 3};
    } else if (case_idx == 2) {
      // Many threads pay for a larger sim in a short time.
      strategy.sim_max_candidates = 0;
      strategy.sim_plies = 0;
      strategy.num_threads = SIM_SIZE_MANY_THREADS;
      strategy.fixed_seconds_per_move = 0.3;
      expected = get_timed_sim_size(&strategy, 0.3);
      assert(expected.max_candidates > smallest.max_candidates);
      assert(expected.plies > smallest.plies);
    } else if (case_idx == 3) {
      // A small budget of move generations does not.
      (void)gen_set_movegen_budget(&movegen_budget);
    }
    PlayChooser *play_chooser = play_chooser_create(&strategy);
    Move move;
    play_chooser_choose_move(play_chooser, game, &move, error_stack);
    (void)gen_set_movegen_budget(NULL);
    assert(error_stack_is_empty(error_stack));
    const SimResults *sim_results = play_chooser_get_sim_results(play_chooser);
    assert(sim_results_get_number_of_plays(sim_results) ==
           expected.max_candidates);
    assert(sim_results_get_num_plies(sim_results) == expected.plies);
    play_chooser_destroy(play_chooser);
  }
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The chooser's sims take its census setting: true steers them, auto only when
// their time pays for the build, and unset leaves the census out.
static void test_sim_census_setting(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 "
              "AEINRST/ 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .win_pcts = win_pcts,
      .num_threads = 1,
      .fixed_seconds_per_move = 0.01,
      .pat_rollout_disabled = true,
      .sim_max_candidates = 2,
      .seed = 1,
  };
  for (int setting = 0; setting < 3; setting++) {
    strategy.sim_use_census_rollout = setting > 0;
    strategy.sim_census_rollout_auto = setting == 2;
    PlayChooser *play_chooser = play_chooser_create(&strategy);
    Move move;
    play_chooser_choose_move(play_chooser, game, &move, error_stack);
    assert(error_stack_is_empty(error_stack));
    const SimResults *sim_results = play_chooser_get_sim_results(play_chooser);
    assert(sim_results_get_number_of_plays(sim_results) == 2);
    // A hundredth of a second does not pay for a table of an opening's racks.
    assert(sim_results_get_census_rollout(sim_results) == (setting == 1));
    play_chooser_destroy(play_chooser);
  }
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Fills in player_index's strategy after the options in settings are set.
static PlayChooserStrategy
strategy_with_options(Config *config, const char *options, int player_index) {
  char *command = get_formatted_string("set %s", options);
  load_and_exec_config_or_die(config, command);
  free(command);
  PlayChooserStrategy strategy;
  config_fill_player_play_chooser_strategy(config, player_index, &strategy);
  return strategy;
}

enum {
  // The generations of the moves below that have no time limit.
  REPORT_MOVEGENS = 13400,
  PEG_REPORT_MOVEGENS = 100000,
  // Enough for a pre-endgame with little in the bag to nest.
  NESTING_MOVEGENS = 260000,
  // Enough to steer an inference by 100 racks and 2 rollouts, in a quarter.
  STEER_MOVEGENS = 30000,
  ENDGAME_REPORT_MOVEGENS = 16000,
};

// Chooses a play by strategy within a budget of move generations, 0 for none,
// and returns what the chooser reports. The generations it made go to spent,
// if that is not NULL.
static PlayChooserReport choose_and_report(const PlayChooserStrategy *strategy,
                                           Game *game, uint64_t movegen_limit,
                                           Move *move, uint64_t *spent) {
  ErrorStack *error_stack = error_stack_create();
  PlayChooser *play_chooser = play_chooser_create(strategy);
  MovegenBudget movegen_budget;
  movegen_budget_init(&movegen_budget, movegen_limit);
  (void)gen_set_movegen_budget(movegen_limit > 0 ? &movegen_budget : NULL);
  play_chooser_choose_move(play_chooser, game, move, error_stack);
  (void)gen_set_movegen_budget(NULL);
  assert(error_stack_is_empty(error_stack));
  if (spent != NULL) {
    *spent = movegen_budget_get_spent(&movegen_budget);
  }
  const PlayChooserReport report = *play_chooser_get_report(play_chooser);
  play_chooser_destroy(play_chooser);
  error_stack_destroy(error_stack);
  return report;
}

// Chooses a play with clock_rules on a clock of seconds a side.
static PlayChooserReport
choose_on_clock(PlayChooserStrategy *strategy, Game *game, double seconds,
                const PlayChooserClockRules *clock_rules, Move *move) {
  GameTimer game_timer;
  game_timer_reset(&game_timer, seconds);
  strategy->game_timer = &game_timer;
  strategy->clock_rules = *clock_rules;
  const PlayChooserReport report =
      choose_and_report(strategy, game, 0, move, NULL);
  assert(!report.fell_back);
  strategy->game_timer = NULL;
  return report;
}

// On a clock, a sim may stop once the other plays are out, and run on while the
// choice is hard, but not in a decided game.
static void test_sims_by_clock_rules(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  PlayChooserStrategy strategy =
      strategy_with_options(config, "-pccensus false", 0);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  strategy.num_threads = 1;
  strategy.win_pcts = win_pcts;
  // A sim is hard until every play has a few rollouts. Many of them, or a
  // census, could take a slow build past its slice.
  strategy.sim_min_play_iterations = 50;
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "AEINRST/DEGUUVW 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  Move move;
  PlayChooserReport report = choose_on_clock(
      &strategy, game, 12.0, &(PlayChooserClockRules){0}, &move);
  assert(!report.sim_stopped_early && !report.ran_on);
  assert(report.used_seconds >= report.planned_seconds);

  // With so wide a margin, no play can matter.
  report = choose_on_clock(
      &strategy, game, 600.0,
      &(PlayChooserClockRules){.stop_early = true, .stop_margin = 0.5}, &move);
  assert(report.sim_stopped_early && !report.ran_on);
  assert(report.used_seconds < report.planned_seconds / 2.0);

  // Nor is the choice hard if the margin is wider than any difference, or once
  // any lead is enough.
  PlayChooserClockRules clock_rules = {
      .overrun_slices = 2.0, .sim_hard_z = 1000.0, .stop_margin = 100.0};
  report = choose_on_clock(&strategy, game, 24.0, &clock_rules, &move);
  assert(report.overrun_seconds > 0.0 && !report.ran_on);
  clock_rules.stop_margin = 0.0;
  clock_rules.sim_hard_z = 0.0;
  report = choose_on_clock(&strategy, game, 12.0, &clock_rules, &move);
  assert(report.overrun_seconds > 0.0 && !report.ran_on);

  // It is until every play has its first rollouts.
  strategy.sim_min_play_iterations = 100000;
  report = choose_on_clock(&strategy, game, 6.0, &clock_rules, &move);
  assert(report.ran_on && !report.sim_decided_game);
  assert(report.used_seconds > report.planned_seconds);

  strategy.sim_min_play_iterations = 0;

  // A game this far apart is decided. Its sims never run on.
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "AEIOUUV/DEGUUVW 0/600 0 -lex CSW21;");
  game = config_get_game(config);
  clock_rules.sim_hard_z = 1000.0;
  report = choose_on_clock(&strategy, game, 12.0, &clock_rules, &move);
  assert(report.sim_decided_game && !report.ran_on);
  win_pct_destroy(win_pcts);
  config_destroy(config);
}

// The chooser reports how each sim searched. Without a clock, a budget of move
// generations is the only limit, and LAMC's search keeps to its share of it.
static void test_report_of_sims(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "AEINRST/DEGUUVW 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  PlayChooserStrategy strategy =
      strategy_with_options(config, "-pccensus false", 0);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  GameTimer game_timer;
  game_timer_reset(&game_timer, 0.0);
  strategy.game_timer = &game_timer;
  strategy.num_threads = 1;
  strategy.win_pcts = win_pcts;
  assert(play_chooser_get_seconds_for_move(&strategy, game) == 5.0);

  Move move;
  uint64_t spent = 0;
  PlayChooserReport report =
      choose_and_report(&strategy, game, REPORT_MOVEGENS, &move, &spent);
  assert(report.eval == PLAY_CHOOSER_EVAL_SIM && !report.fell_back);
  assert(isinf(report.planned_seconds) && report.used_seconds > 0.0);
  assert(spent >= REPORT_MOVEGENS && spent < REPORT_MOVEGENS * 11 / 10);
  assert(report.sim_plays == 15 && report.sim_plies == 2);
  assert(report.sim_rollouts > 0 && is_near(report.sim_thread_seconds, 2.0));
  assert(!report.used_lamc && !report.used_rlamc && !report.used_census);
  assert(!report.inferred && !report.inference_skipped);
  const uint64_t ordinary_rollouts = report.sim_rollouts;

  strategy = strategy_with_options(config, "-pclamc true -pccensus true", 0);
  strategy.num_threads = 1;
  strategy.win_pcts = win_pcts;
  strategy.game_timer = &game_timer;
  report = choose_and_report(&strategy, game, REPORT_MOVEGENS, &move, &spent);
  printf("rollouts: %llu without LAMC, %llu after it\n",
         (unsigned long long)ordinary_rollouts,
         (unsigned long long)report.sim_rollouts);
  assert(report.used_lamc && report.lamc_seconds > 0.0);
  assert(report.used_census && !report.used_rlamc);
  assert(spent >= REPORT_MOVEGENS && spent < REPORT_MOVEGENS * 11 / 10);
  // The search takes 30% of the budget, and may run a round past it.
  assert(report.sim_rollouts * 2 > ordinary_rollouts);

  strategy = strategy_with_options(
      config, "-pcrlamc true -pclamc false -pccensus false", 0);
  strategy.num_threads = 1;
  strategy.win_pcts = win_pcts;
  strategy.game_timer = &game_timer;
  report = choose_and_report(&strategy, game, REPORT_MOVEGENS, &move, &spent);
  assert(report.used_rlamc && !report.used_lamc);
  assert(report.sim_plays == 15 && report.sim_plies == 4);

  // With time to spend, the plan is the time.
  strategy = strategy_with_options(config, "-pcrlamc auto -pclamc auto", 0);
  strategy.fixed_seconds_per_move = 0.1;
  strategy.win_pcts = win_pcts;
  report = choose_and_report(&strategy, game, 0, &move, NULL);
  assert(is_near(report.planned_seconds, 0.1) && report.used_seconds >= 0.1);

  // With six tiles in the bag auto uses LAMC, from 2 thread-seconds.
  load_and_exec_config_or_die(
      config,
      "cgp 8ACICULA/11E3/8KRAIT2/11B3/10MA3/9QI4/I6WEASAND1/R6OXIMS3/"
      "O6L1DO4/N6V2V4/I3HUGE2E4/ZEDS3R2DEWY1/E1OuABAINS5/1PENGO1N1HOPER1/"
      "JO5E4FEU ELORTTU/FLNRTTY 364/311 0 -lex CSW21;");
  game = config_get_game(config);
  strategy = strategy_with_options(config, "", 0);
  strategy.num_threads = 1;
  strategy.win_pcts = win_pcts;
  strategy.fixed_seconds_per_move = 2.1;
  report = choose_and_report(&strategy, game, 0, &move, NULL);
  assert(report.eval == PLAY_CHOOSER_EVAL_SIM);
  assert(report.used_lamc && !report.used_rlamc);
  strategy.fixed_seconds_per_move = 0.5;
  report = choose_and_report(&strategy, game, 0, &move, NULL);
  assert(report.eval == PLAY_CHOOSER_EVAL_SIM && !report.used_lamc);

  // So late a sim stops early only if told to, even with so wide a margin.
  strategy.fixed_seconds_per_move = 0.0;
  PlayChooserClockRules clock_rules = {.stop_early = true, .stop_margin = 0.5};
  report = choose_on_clock(&strategy, game, 2.0, &clock_rules, &move);
  assert(report.eval == PLAY_CHOOSER_EVAL_SIM && !report.sim_stopped_early);
  assert(report.used_seconds >= report.planned_seconds);
  clock_rules.late_sims_stop = true;
  report = choose_on_clock(&strategy, game, 20.0, &clock_rules, &move);
  assert(report.eval == PLAY_CHOOSER_EVAL_SIM && report.sim_stopped_early);
  assert(report.used_seconds < report.planned_seconds);
  win_pct_destroy(win_pcts);
  config_destroy(config);
}

static const char *const PEG_OPTIONS_CGP =
    "cgp 1T13/1W3Q9/VERB1U9/1E1OPIUM5C1/1LAWIN1I5O1/1Y3A1E5R1/7V4NO1/"
    "NOTArIZE1C2UN1/6ODAH2LA1/3TAHA2I2LED/2JUT4R2A1O/3G5P4D/3R3BrIEFING/"
    "3I5L4E/3K2DESYNES1M AEFGSTX/EEIOOST 370/341 0 -lex CSW21;";

static const char *const PEG_FOUR_IN_BAG_CGP =
    "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
    "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
    "12NaM/12ATE/13ST/14H AIIIIOO/CDEEPPS 361/397 0 -lex CSW24;";

// The chooser reports how far its pre-endgame solves got, and each option of
// the solver reaches it: on one thread the same budget of generations gives the
// same solve, and each option another.
static void test_report_of_pre_endgames(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(config, PEG_OPTIONS_CGP);
  Game *game = config_get_game(config);
  assert(peg_compute_bag_size(game) == 2);
  static const char *const options[] = {
      "-pcpegnested auto", "-pcpegnested true", "-pcpegfirstwin true",
      "-pcpegpess true",   "-pcpegall false",
  };
  PlayChooserReport reports[5];
  uint64_t completions[5];
  GameTimer game_timer;
  game_timer_reset(&game_timer, 0.0);
  for (int option_idx = 0; option_idx < 5; option_idx++) {
    load_and_exec_config_or_die(
        config, "set -pcpegnested auto -pcpegfirstwin auto -pcpegpess auto "
                "-pcpegall auto");
    PlayChooserStrategy strategy =
        strategy_with_options(config, options[option_idx], 0);
    strategy.num_threads = 1;
    strategy.game_timer = &game_timer;
    Move move;
    uint64_t spent = 0;
    play_chooser_benchmark_reset();
    reports[option_idx] =
        choose_and_report(&strategy, game, PEG_REPORT_MOVEGENS, &move, &spent);
    PlayChooserBenchmarkStats stats;
    play_chooser_benchmark_get(&stats);
    play_chooser_benchmark_stop();
    completions[option_idx] = stats.peg_candidate_completions;
    const PlayChooserReport *report = &reports[option_idx];
    assert(spent >= PEG_REPORT_MOVEGENS);
    assert(report->eval == PLAY_CHOOSER_EVAL_PEG && !report->fell_back);
    assert(isinf(report->planned_seconds));
    assert(report->peg_win_pct > 0.0 && report->peg_win_pct <= 1.0);
    assert(report->peg_candidates >= 2);
    if (option_idx == 0) {
      // The quick first pass and one stage, with the next cut short.
      assert(report->peg_stages >= 1);
      continue;
    }
    assert(report->peg_stages != reports[0].peg_stages ||
           report->peg_candidates != reports[0].peg_candidates ||
           completions[option_idx] != completions[0]);
  }
  config_destroy(config);
}

// On auto a pre-endgame nests, with first-win early stages, given little in the
// bag and enough time. Each setting controls only its own.
static void test_pre_endgame_nests_on_auto(void) {
  for (int bag_letters = PEG_MIN_BAG; bag_letters <= PEG_MAX_BAG;
       bag_letters++) {
    const double least_seconds = bag_letters <= 2 ? 2.0 : 120.0;
    assert(!play_chooser_nesting_helps(bag_letters, 0.99 * least_seconds));
    assert(play_chooser_nesting_helps(bag_letters, least_seconds));
    assert(play_chooser_nesting_helps(bag_letters, INFINITY));
  }
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  // NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding)
  static const struct {
    const char *cgp;
    const char *options;
    int bag_letters;
    uint64_t movegens;
    bool nested;
    bool first_win;
  } cases[] = {
      {PEG_OPTIONS_CGP, "-pcpegnested auto -pcpegfirstwin auto", 2,
       NESTING_MOVEGENS, true, true},
      {PEG_OPTIONS_CGP, "-pcpegnested false -pcpegfirstwin auto", 2,
       NESTING_MOVEGENS, false, true},
      {PEG_OPTIONS_CGP, "-pcpegnested auto -pcpegfirstwin false", 2,
       NESTING_MOVEGENS, true, false},
      {PEG_OPTIONS_CGP, "-pcpegnested auto -pcpegfirstwin auto", 2,
       PEG_REPORT_MOVEGENS, false, false},
      {PEG_FOUR_IN_BAG_CGP, "-pcpegnested auto -pcpegfirstwin auto", 4,
       NESTING_MOVEGENS, false, false},
  };
  GameTimer game_timer;
  game_timer_reset(&game_timer, 0.0);
  for (size_t case_idx = 0; case_idx < sizeof(cases) / sizeof(cases[0]);
       case_idx++) {
    load_and_exec_config_or_die(config, cases[case_idx].cgp);
    Game *game = config_get_game(config);
    assert(peg_compute_bag_size(game) == cases[case_idx].bag_letters);
    PlayChooserStrategy strategy =
        strategy_with_options(config, cases[case_idx].options, 0);
    strategy.num_threads = 1;
    strategy.game_timer = &game_timer;
    Move move;
    const PlayChooserReport report = choose_and_report(
        &strategy, game, cases[case_idx].movegens, &move, NULL);
    assert(report.eval == PLAY_CHOOSER_EVAL_PEG && !report.fell_back);
    assert(report.peg_nested == cases[case_idx].nested);
    assert(report.peg_first_win == cases[case_idx].first_win);
  }
  config_destroy(config);
}

// A pre-endgame solve that finished no stage in its slice runs on.
static void test_pre_endgame_runs_on(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(config, PEG_OPTIONS_CGP);
  Game *game = config_get_game(config);
  PlayChooserStrategy strategy =
      strategy_with_options(config, "-pcpegnested true", 0);
  strategy.num_threads = 1;
  Move move;
  PlayChooserReport report =
      choose_on_clock(&strategy, game, 2.0, &(PlayChooserClockRules){0}, &move);
  assert(report.eval == PLAY_CHOOSER_EVAL_PEG && !report.ran_on);
  assert(report.overrun_seconds == 0.0);
  report =
      choose_on_clock(&strategy, game, 2.0,
                      &(PlayChooserClockRules){.overrun_slices = 3.0}, &move);
  assert(report.eval == PLAY_CHOOSER_EVAL_PEG && report.ran_on);
  // A quarter of what is set aside for the endgame.
  assert(is_near(report.overrun_seconds, report.planned_seconds / 4.0));
  assert(report.used_seconds >=
         report.planned_seconds + report.overrun_seconds);
  config_destroy(config);
}

// The results of an endgame solve note whether the deepest one put another play
// first.
static void test_endgame_best_play_changed(void) {
  EndgameResults *results = endgame_results_create();
  assert(!endgame_results_get_best_play_changed(results));
  PVLine first_line = {.num_moves = 1};
  first_line.moves[0].tiny_move = 1;
  PVLine second_line = {.num_moves = 1};
  second_line.moves[0].tiny_move = 2;
  endgame_results_set_best_pvline(results, &first_line, 10, 1);
  assert(!endgame_results_get_best_play_changed(results));
  endgame_results_set_best_pvline(results, &second_line, 12, 2);
  assert(endgame_results_get_best_play_changed(results));
  // One of the same depth is not taken.
  endgame_results_set_best_pvline(results, &first_line, 14, 2);
  assert(endgame_results_get_best_play_changed(results));
  endgame_results_set_best_pvline(results, &second_line, 11, 3);
  assert(!endgame_results_get_best_play_changed(results));
  // A better play found on the way to the next depth.
  endgame_results_replace_best_pvline(results, &first_line, 13, 3);
  assert(endgame_results_get_best_play_changed(results));
  endgame_results_reset(results);
  assert(!endgame_results_get_best_play_changed(results));
  endgame_results_destroy(results);
}

// Where no play leaves as few tiles as -pcpegall false asks for, the solver
// considers them all.
static void test_peg_all_plays_where_none_leaves_few(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(config, PEG_FOUR_IN_BAG_CGP);
  Game *game = config_get_game(config);
  assert(peg_compute_bag_size(game) == 4);
  PlayChooserStrategy strategy =
      strategy_with_options(config, "-pcpegall false", 0);
  strategy.num_threads = 1;
  GameTimer game_timer;
  game_timer_reset(&game_timer, 0.0);
  strategy.game_timer = &game_timer;
  Move move;
  const PlayChooserReport report =
      choose_and_report(&strategy, game, PEG_REPORT_MOVEGENS, &move, NULL);
  assert(report.eval == PLAY_CHOOSER_EVAL_PEG && !report.fell_back);
  assert(move_get_tiles_played(&move) <= 2);
  config_destroy(config);
}

// How a strategy searches, by the fields PlayChooser's own settings control.
static void assert_same_search(const PlayChooserStrategy *left,
                               const PlayChooserStrategy *right) {
  assert(left->pre_endgame_eval == right->pre_endgame_eval);
  assert(left->endgame_eval == right->endgame_eval);
  assert(left->endgame_plies == right->endgame_plies);
  assert(left->peg_scenario_stride == right->peg_scenario_stride);
  assert(left->peg_nested == right->peg_nested);
  assert(left->peg_first_win == right->peg_first_win);
  assert(left->peg_nested_auto == right->peg_nested_auto);
  assert(left->peg_first_win_auto == right->peg_first_win_auto);
  assert(left->peg_pessimistic == right->peg_pessimistic);
  assert(left->peg_limit_tiles_left == right->peg_limit_tiles_left);
  assert(left->endgame_win_first == right->endgame_win_first);
  assert(left->sim_plies == right->sim_plies);
  assert(left->sim_max_candidates == right->sim_max_candidates);
  assert(left->sim_min_play_iterations == right->sim_min_play_iterations);
  assert(left->sim_bag_cycle == right->sim_bag_cycle);
  assert(left->sim_finish_endgame == right->sim_finish_endgame);
  assert(left->sim_use_census_rollout == right->sim_use_census_rollout);
  assert(left->sim_census_rollout_auto == right->sim_census_rollout_auto);
  assert(left->use_book == right->use_book);
  assert(left->clock_rules.stop_early == right->clock_rules.stop_early);
  assert(left->clock_rules.late_sims_stop == right->clock_rules.late_sims_stop);
  assert(left->clock_rules.stop_margin == right->clock_rules.stop_margin);
  assert(left->clock_rules.overrun_slices == right->clock_rules.overrun_slices);
  assert(left->clock_rules.late_sim_weight ==
         right->clock_rules.late_sim_weight);
  assert(left->sim_use_inference == right->sim_use_inference);
  assert(left->sim_inference_auto == right->sim_inference_auto);
  assert(left->sim_inference_carry == right->sim_inference_carry);
  assert(left->sim_inference_args.steer_racks ==
         right->sim_inference_args.steer_racks);
  assert(left->sim_inference_args.steer_rollouts ==
         right->sim_inference_args.steer_rollouts);
  assert(left->sim_inference_args.steer_max_bag ==
         right->sim_inference_args.steer_max_bag);
  assert(left->sim_lamc_args.enabled == right->sim_lamc_args.enabled);
  assert(left->sim_lamc_auto == right->sim_lamc_auto);
  assert(left->sim_lamc_args.explore_share ==
         right->sim_lamc_args.explore_share);
  assert(left->sim_lamc_args.max_bag == right->sim_lamc_args.max_bag);
  assert(left->sim_lamc_args.max_rounds == right->sim_lamc_args.max_rounds);
  assert(left->sim_rlamc_args.enabled == right->sim_rlamc_args.enabled);
}

// PlayChooser searches by its own settings, each of which holds whether it is
// true, false or a number, and by no ordinary one.
static void test_own_settings(void) {
  Config *config = config_create_or_die("set -lex CSW21 -threads 1");
  const PlayChooserStrategy automatic = strategy_with_options(config, "", 0);
  assert(automatic.pre_endgame_eval == PLAY_CHOOSER_EVAL_PEG);
  assert(automatic.endgame_eval == PLAY_CHOOSER_EVAL_ENDGAME);
  assert(automatic.endgame_plies == 0 && automatic.sim_plies == 0);
  assert(automatic.sim_max_candidates == 0);
  assert(automatic.sim_min_play_iterations == 0);
  assert(automatic.sim_bag_cycle && automatic.sim_finish_endgame);
  assert(automatic.sim_use_inference && automatic.sim_inference_carry);
  assert(automatic.sim_inference_auto);
  assert(automatic.sim_inference_args.steer_racks > 0);
  assert(automatic.sim_inference_args.steer_max_bag == 20);
  assert(automatic.sim_use_census_rollout && automatic.sim_census_rollout_auto);
  assert(!automatic.sim_lamc_args.enabled && !automatic.sim_rlamc_args.enabled);
  assert(automatic.sim_lamc_auto);
  assert(!automatic.peg_nested && !automatic.peg_first_win);
  assert(automatic.peg_nested_auto && automatic.peg_first_win_auto);
  assert(!automatic.peg_pessimistic && !automatic.peg_limit_tiles_left);
  assert(!automatic.endgame_win_first);
  assert(automatic.clock_rules.stop_early);
  assert(!automatic.clock_rules.late_sims_stop);
  assert(automatic.clock_rules.stop_margin == 0.0025);
  assert(automatic.clock_rules.overrun_slices == 0.0);
  assert(automatic.clock_rules.late_sim_weight == 0.0);

  // Each ordinary option, away from its default, leaves the search as it was.
  static const char *const ordinary_options[] = {
      "-rlamc true",      "-lamc true",
      "-lamcexplore 0.6", "-lamcrounds 3",
      "-sinfer false",    "-icarry false",
      "-isteer false",    "-isteerbag 3",
      "-isteerracks 20",  "-isteerrollouts 2",
      "-scensus false",   "-numplays 3",
      "-np1 4",           "-plies 7",
      "-pl1 6",           "-minplayiterations 9",
      "-mi1 11",          "-eplies 3",
      "-eplies1 2",       "-pegstride 5",
      "-sbagcycle false", "-sfinish false",
      "-book true",       "-pegnested false",
      "-scondition 95",   "-threshold none",
      "-pegpess true",    "-pegbag1 0",
  };
  const int num_ordinary =
      (int)(sizeof(ordinary_options) / sizeof(ordinary_options[0]));
  for (int option_idx = 0; option_idx < num_ordinary; option_idx++) {
    const PlayChooserStrategy strategy =
        strategy_with_options(config, ordinary_options[option_idx], 0);
    assert_same_search(&strategy, &automatic);
  }

  // The ordinary options above are all still set, and PlayChooser's own win.
  PlayChooserStrategy on = strategy_with_options(
      config,
      "-pcrlamc true -pclamc true -pcinfer true -pcsteer true -pccensus true "
      "-pcpeg true -pcbagcycle true -pcfinish true -pcbook true "
      "-pcpegnested true -pcpegfirstwin true -pcpegpess true -pcpegall true "
      "-pcwinfirst true -pcstop true -pcoverrun true -pcsave true",
      0);
  assert(on.clock_rules.stop_early && on.clock_rules.late_sims_stop);
  assert(on.clock_rules.overrun_slices > 1.0);
  assert(on.clock_rules.sim_hard_z > 0.0);
  assert(on.clock_rules.late_sim_weight > 1.0);
  assert(on.sim_rlamc_args.enabled && on.sim_lamc_args.enabled);
  assert(!on.sim_lamc_auto);
  assert(on.sim_use_inference && on.sim_inference_args.steer_racks > 0);
  assert(!on.sim_inference_auto);
  assert(on.sim_inference_args.steer_max_bag > 86);
  assert(on.sim_use_census_rollout && !on.sim_census_rollout_auto);
  assert(on.pre_endgame_eval == PLAY_CHOOSER_EVAL_PEG);
  assert(on.sim_bag_cycle && on.sim_finish_endgame && on.use_book);
  assert(on.peg_nested && on.peg_first_win && on.peg_pessimistic);
  assert(!on.peg_nested_auto && !on.peg_first_win_auto);
  assert(!on.peg_limit_tiles_left && on.endgame_win_first);
  PlayChooserStrategy off = strategy_with_options(
      config,
      "-pcrlamc false -pclamc false -pcinfer false -pcsteer false "
      "-pccensus false -pcpeg false -pcbagcycle false -pcfinish false "
      "-pcbook false -pcpegnested false -pcpegfirstwin false "
      "-pcpegpess false -pcpegall false -pcwinfirst false "
      "-pcstop false -pcoverrun false -pcsave false",
      0);
  assert(!off.clock_rules.stop_early && !off.clock_rules.late_sims_stop);
  assert(off.clock_rules.overrun_slices == 0.0);
  assert(off.clock_rules.late_sim_weight == 0.0);
  assert(!off.sim_rlamc_args.enabled && !off.sim_lamc_args.enabled);
  assert(!off.sim_lamc_auto);
  assert(!off.sim_use_inference && off.sim_inference_args.steer_racks == 0);
  assert(!off.sim_use_census_rollout && !off.sim_census_rollout_auto);
  assert(off.pre_endgame_eval == PLAY_CHOOSER_EVAL_SIM);
  assert(!off.sim_bag_cycle && !off.sim_finish_endgame && !off.use_book);
  assert(!off.peg_nested && !off.peg_first_win && !off.peg_pessimistic);
  assert(!off.peg_nested_auto && !off.peg_first_win_auto);
  assert(off.peg_limit_tiles_left && !off.endgame_win_first);
  const PlayChooserStrategy numbers = strategy_with_options(
      config,
      "-pclamcshare 0.45 -pcplays 12 -pcplies 6 -pcminrollouts 40 "
      "-pceplies 5 -pcstopmargin 0.5",
      0);
  assert(is_near(numbers.clock_rules.stop_margin, 0.005));
  assert(numbers.sim_lamc_args.explore_share == 0.45);
  assert(numbers.sim_max_candidates == 12 && numbers.sim_plies == 6);
  assert(numbers.sim_min_play_iterations == 40 && numbers.endgame_plies == 5);

  // RLAMC brings LAMC, unless the player turned that off.
  strategy_with_options(config, "-pcrlamc true -pclamc auto", 0);
  const PlayChooserStrategy rlamc = strategy_with_options(config, "", 0);
  assert(rlamc.sim_rlamc_args.enabled && rlamc.sim_lamc_args.enabled);
  assert(!rlamc.sim_lamc_auto);
  const PlayChooserStrategy only_rlamc =
      strategy_with_options(config, "-pclamc false", 0);
  assert(only_rlamc.sim_rlamc_args.enabled);
  assert(!only_rlamc.sim_lamc_args.enabled);

  // A player's own form sets that player alone, over the form for both.
  const PlayChooserStrategy second =
      strategy_with_options(config, "-pcplies 3 -pcplies2 9", 1);
  const PlayChooserStrategy first = strategy_with_options(config, "", 0);
  assert(first.sim_plies == 3 && second.sim_plies == 9);

  // Auto undoes all of it.
  const PlayChooserStrategy again = strategy_with_options(
      config,
      "-pcrlamc auto -pclamc auto -pclamcshare auto -pcinfer auto "
      "-pcsteer auto -pccensus auto -pcplays auto -pcplies auto "
      "-pcminrollouts auto -pcpeg auto -pceplies auto -pcbagcycle auto "
      "-pcfinish auto -pcbook auto -pcpegnested auto -pcpegfirstwin auto "
      "-pcpegpess auto -pcpegall auto -pcwinfirst auto -pcstop auto "
      "-pcstopmargin auto -pcoverrun auto -pcsave auto",
      0);
  assert_same_search(&again, &automatic);

  // A refused value changes neither player.
  assert_config_exec_status(config, "set -pcplies 4 -pcplies2 99",
                            ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS);
  assert_config_exec_status(config, "set -pcrlamc maybe",
                            ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG);
  const PlayChooserStrategy refused = strategy_with_options(config, "", 0);
  assert_same_search(&refused, &automatic);

  // They are saved for each player, as they were given.
  load_and_exec_config_or_die(
      config, "set -pcrlamc2 false -pcplays1 25 -pclamcshare1 0.25");
  StringBuilder *saved = string_builder_create();
  config_add_saved_settings_to_string_builder(config, saved);
  assert(has_substring(string_builder_peek(saved), " -pcrlamc1 auto"));
  assert(has_substring(string_builder_peek(saved), " -pcrlamc2 false"));
  assert(has_substring(string_builder_peek(saved), " -pcplays1 25"));
  assert(has_substring(string_builder_peek(saved), " -pclamcshare1 0.25"));
  string_builder_destroy(saved);
  config_destroy(config);
}

static void drain_bag(const Game *game) {
  Bag *bag = game_get_bag(game);
  while (!bag_is_empty(bag)) {
    bag_draw_random_letter(bag, 0);
  }
}

// An explicit sub-second endgame budget must reach the solver even when the
// game clock has expired. Static play scores 13 with QA(T); a two-ply search
// spends A and E for 6 instead, denying the opponent's immediate Z(AT)I
// outplay. The search stops at two plies, a few milliseconds here, so half a
// second leaves room for a busy machine without slowing an idle one.
void test_play_chooser_fixed_short_budget(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7AT6/15/15/15/15/15/15/15 "
              "AEQ/IZ 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  drain_bag(game);
  GameTimer game_timer;
  game_timer_reset(&game_timer, 1.0);
  game_timer.seconds_used[game_get_player_on_turn_index(game)] = 1.0;
  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .endgame_plies = 2,
      .game_timer = &game_timer,
      .num_threads = 1,
  };
  ErrorStack *error_stack = error_stack_create();
  PlayChooser *clock_chooser = play_chooser_create(&strategy);
  Move static_move;
  play_chooser_choose_move(clock_chooser, game, &static_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(move_get_tiles_played(&static_move) == 2);
  assert_move_score(&static_move, 13);
  play_chooser_destroy(clock_chooser);

  strategy.fixed_seconds_per_move = 0.5;
  PlayChooser *fixed_chooser = play_chooser_create(&strategy);
  Move searched_move;
  play_chooser_choose_move(fixed_chooser, game, &searched_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(move_get_tiles_played(&searched_move) == 2);
  assert_move_score(&searched_move, 6);
  play_chooser_destroy(fixed_chooser);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The opponent holds AABDDET, whose only bingo is the triple-triple
// 1H DEADB(E)AT for 185 through the lane's E (AABDDET has no 7-letter
// words and DEADBEAT is its only 8-letter word with E placeable on the
// board, so that one lane span is provably the opponent's only bingo).
// Instead of playing it, the
// opponent tries the phony DEADB(E)TA through the same lane with the
// same tiles. The chooser should challenge the phony off (keeping it
// would let the opponent go out with 185), learn the opponent's full
// rack from the empty bag, and then kill the bingo span with its own
// play.
//
// The block must be informed by the rack knowledge, not just reflexive:
// the chooser's rack is CCH, and the board has an MM pocket at I15 that
// only hooks H, M, or U — letters the opponent does not hold (the V at
// F14 breaks the row-14 runway over the pocket). The chooser's pocket
// play (CH down to the H15 triple word square, making (H)MM for 51) and
// every lane play available to the chooser (HE, EH, CHE, ECH through
// the lane's E) consume the chooser's only H, so blocking forfeits the
// pocket points. A chooser that believes the opponent holds a junk rack
// provably spends its H at the pocket and leaves the bingo alive; only
// the chooser that knows the opponent kept AABDDET sacrifices the
// pocket to block. Because AABDDET has no 7-letter words and no
// 8-letter words with C, H, M, or V, any chooser tile in the lane span
// denies every bingo — including replays through the chooser's own
// tiles.
static void test_challenge_off_blocks_bingo(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 12E2/12J2/12Q2/12V2/15/15/15/15/15/15/15/15/15/5V9/8MM5 "
              "AABDDET/CCH 300/300 0 -lex CSW21;");
  Game *game = config_get_game(config);
  drain_bag(game);
  assert(game_get_player_on_turn_index(game) == 0);

  // Sanity check: the opponent's triple-triple bingo is playable.
  {
    Game *pre_move_game = game_duplicate(game);
    MoveList *move_list = move_list_create(1);
    const Move *opp_best = get_top_equity_move(pre_move_game, move_list);
    assert(equity_to_int(move_get_score(opp_best)) == 185);
    assert(move_get_tiles_played(opp_best) == 7);
    move_list_destroy(move_list);
    game_destroy(pre_move_game);
  }

  // The opponent announces the phony instead.
  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms =
      validated_moves_create(game, 0, "1H DEADB.TA", true, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_is_phony(vms, 0));
  const Move *phony_move = validated_moves_get_move(vms, 0);

  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .fixed_seconds_per_move = 5.0,
      .enable_challenges = true,
      .challenge_decision_seconds = 4.0,
      .num_threads = 2,
      .seed = 42,
  };
  PlayChooser *play_chooser = play_chooser_create(&strategy);

  // The kept phony is an outplay, so the keep branch is exact (game
  // over) without a solve and the challenge branch is settled by the
  // decider's null-window resolve against that exact value; its reported
  // challenge_value is the proven bound rather than an exact spread.
  ChallengeDecision decision;
  play_chooser_decide_challenge(play_chooser, game, phony_move, &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(decision.move_is_phony);
  assert(decision.should_challenge);
  assert(decision.challenge_value > decision.keep_value);

  // Apply the challenge to the live game.
  game_set_backup_mode(game, BACKUP_MODE_GCG);
  play_move_without_drawing_tiles(phony_move, game);
  play_chooser_challenge_off(game, phony_move);
  game_set_backup_mode(game, BACKUP_MODE_OFF);
  assert(game_get_player_on_turn_index(game) == 1);

  // With the bag empty, the challenged-off play reveals the opponent's
  // entire rack.
  const LetterDistribution *ld = game_get_ld(game);
  assert_rack_equals_string(
      ld, player_get_known_rack_from_phonies(game_get_player(game, 0)),
      "AABDDET");

  // Counterfactual: a chooser that does not know the opponent kept
  // AABDDET (here, one that believes they hold inert junk) spends its H
  // at the MM pocket instead of blocking, leaving the bingo alive.
  {
    Game *naive_game = game_duplicate(game);
    Rack junk_rack;
    rack_set_dist_size_and_reset(&junk_rack, ld_get_size(ld));
    rack_set_to_string(ld, &junk_rack, "DLLNNOO");
    rack_copy(player_get_rack(game_get_player(naive_game, 0)), &junk_rack);
    rack_reset(
        player_get_known_rack_from_phonies(game_get_player(naive_game, 0)));

    PlayChooser *naive_play_chooser = play_chooser_create(&strategy);
    Move naive_move;
    play_chooser_choose_move(naive_play_chooser, naive_game, &naive_move,
                             error_stack);
    assert(error_stack_is_empty(error_stack));
    // The naive move is at the pocket, not in the lane.
    assert(move_get_row_start(&naive_move) != 0);

    // Played against the opponent's real rack, the naive move leaves the
    // triple-triple available.
    Game *real_game_copy = game_duplicate(game);
    play_move(&naive_move, real_game_copy, NULL);
    MoveList *naive_move_list = move_list_create(1);
    const Move *opp_best_after_naive =
        get_top_equity_move(real_game_copy, naive_move_list);
    assert(equity_to_int(move_get_score(opp_best_after_naive)) == 185);
    assert(move_get_tiles_played(opp_best_after_naive) == 7);
    move_list_destroy(naive_move_list);
    game_destroy(real_game_copy);
    play_chooser_destroy(naive_play_chooser);
    game_destroy(naive_game);
  }

  // The informed chooser gives up the pocket points to block the
  // triple-triple lane with its only H.
  Move our_move;
  play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(move_get_type(&our_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  assert(move_get_row_start(&our_move) == 0);
  play_move(&our_move, game, NULL);

  // The opponent's bingo is gone.
  assert(game_get_player_on_turn_index(game) == 0);
  MoveList *move_list = move_list_create(1);
  const Move *opp_best = get_top_equity_move(game, move_list);
  assert(equity_to_int(move_get_score(opp_best)) < 100);
  assert(move_get_tiles_played(opp_best) < 7);
  move_list_destroy(move_list);

  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The opponent plays the low-scoring phony (M1) EV(L) for 6 points, but
// the E it places at M1 opens a triple-triple lane: the chooser holds
// AINRRST and can play 1H TRAIN(E)RS through it for 131. Challenging the
// phony off would close the lane, so the chooser should keep the phony
// on the board and take the triple-triple.
static void test_keep_phony_for_triple_triple(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/10FOLD1/15/15/15/15/15/15/15/15/15/15/15/15 "
              "DEGUUVW/AINRRST 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  assert(game_get_player_on_turn_index(game) == 0);

  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms =
      validated_moves_create(game, 0, "M1 EV.", true, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_is_phony(vms, 0));
  const Move *phony_move = validated_moves_get_move(vms, 0);
  assert(equity_to_int(move_get_score(phony_move)) == 6);

  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .enable_challenges = true,
      .challenge_decision_seconds = 2.0,
      .num_threads = 1,
      .seed = 42,
  };
  PlayChooser *play_chooser = play_chooser_create(&strategy);

  ChallengeDecision decision;
  play_chooser_decide_challenge(play_chooser, game, phony_move, &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(decision.move_is_phony);
  assert(!decision.should_challenge);
  assert(decision.keep_value > decision.challenge_value);

  // The chooser declines to challenge: the phony stands and the opponent
  // replenishes their rack.
  play_move_without_drawing_tiles(phony_move, game);
  draw_to_full_rack(game, 0);
  assert(game_get_player_on_turn_index(game) == 1);

  // The chooser takes the triple-triple through the kept phony.
  Move our_move;
  play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(move_get_type(&our_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  assert(equity_to_int(move_get_score(&our_move)) == 131);
  assert(move_get_row_start(&our_move) == 0);
  assert(move_get_col_start(&our_move) == 7);
  assert(move_get_tiles_played(&our_move) == 7);

  // A simming chooser budgeting its time from a game timer finds the
  // same triple-triple.
  GameTimer game_timer;
  game_timer_reset(&game_timer, 24.0);
  game_timer_start_turn(&game_timer, 1);
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  const PlayChooserStrategy sim_strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .sim_plies = 2,
      .sim_max_candidates = 5,
      .game_timer = &game_timer,
      .win_pcts = win_pcts,
      .num_threads = 2,
      .seed = 42,
  };
  PlayChooser *sim_play_chooser = play_chooser_create(&sim_strategy);
  Move sim_move;
  play_chooser_choose_move(sim_play_chooser, game, &sim_move, error_stack);
  game_timer_end_turn(&game_timer);
  assert(error_stack_is_empty(error_stack));
  assert(equity_to_int(move_get_score(&sim_move)) == 131);
  assert(game_timer_get_seconds_used(&game_timer, 1) > 0.0);
  play_chooser_destroy(sim_play_chooser);
  win_pct_destroy(win_pcts);

  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

enum { CHOSE, INFERRED, NOT_TOLD, NUM_CHOOSERS };

// A chooser that takes over a game underway is told of the opponent's earlier
// play and infers from it without choosing. It then sims as one that chose a
// play that turn, and not as one that was never told.
static void test_infer_without_choosing(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "DEGUUVW/AEINRST 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  game_seed(game, 42);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  PlayChooserStrategy strategy =
      strategy_with_options(config, "-pcsteer false -pccensus false", 0);
  strategy.num_threads = 1;
  // Only inferences with a temperature carry over.
  strategy.sim_inference_args.equity_margin = int_to_equity(20);
  strategy.sim_inference_args.temperature = int_to_equity(2);
  strategy.win_pcts = win_pcts;
  GameTimer game_timer;
  game_timer_reset(&game_timer, 0.0);
  strategy.game_timer = &game_timer;
  PlayChooser *choosers[NUM_CHOOSERS];
  for (int idx = 0; idx < NUM_CHOOSERS; idx++) {
    choosers[idx] = play_chooser_create(&strategy);
  }
  MoveList *move_list = move_list_create(1);
  Game *game_before_move = game_duplicate(game);
  Move previous_move;
  Move move;
  double utilities[NUM_CHOOSERS];
  uint64_t rollouts[NUM_CHOOSERS];
  for (int turn_idx = 0; turn_idx < 3; turn_idx++) {
    game_copy(game_before_move, game);
    move_copy(&previous_move, get_top_equity_move(game, move_list));
    assert(move_get_type(&previous_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
    play_move(&previous_move, game, NULL);
    if (turn_idx == 1) {
      continue;
    }
    for (int idx = 0; idx < NUM_CHOOSERS; idx++) {
      if (turn_idx == 0 && idx == NOT_TOLD) {
        continue;
      }
      play_chooser_set_previous_move(choosers[idx], game_before_move,
                                     &previous_move);
      MovegenBudget movegen_budget;
      movegen_budget_init(&movegen_budget, REPORT_MOVEGENS);
      (void)gen_set_movegen_budget(&movegen_budget);
      if (turn_idx == 0 && idx == INFERRED) {
        play_chooser_infer_without_choosing(choosers[idx], game, error_stack);
      } else {
        play_chooser_choose_move(choosers[idx], game, &move, error_stack);
      }
      (void)gen_set_movegen_budget(NULL);
      assert(error_stack_is_empty(error_stack));
      const PlayChooserReport *report = play_chooser_get_report(choosers[idx]);
      assert(report->inferred && report->inference_seconds > 0.0);
      assert((report->sim_rollouts == 0) == (turn_idx == 0 && idx == INFERRED));
      if (turn_idx == 0) {
        continue;
      }
      const SimResults *results = play_chooser_get_sim_results(choosers[idx]);
      rollouts[idx] = sim_results_get_iteration_count(results);
      utilities[idx] = 0.0;
      for (int play_idx = 0;
           play_idx < sim_results_get_number_of_plays(results); play_idx++) {
        utilities[idx] += stat_get_mean(simmed_play_get_utility_stat(
            sim_results_get_simmed_play(results, play_idx)));
      }
    }
  }
  assert(rollouts[CHOSE] == rollouts[INFERRED]);
  assert(utilities[CHOSE] == utilities[INFERRED]);
  assert(utilities[CHOSE] != utilities[NOT_TOLD]);
  for (int idx = 0; idx < NUM_CHOOSERS; idx++) {
    play_chooser_destroy(choosers[idx]);
  }
  game_destroy(game_before_move);
  move_list_destroy(move_list);
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The mean utility of the plays the chooser sims after the opponent's play,
// which their action with the cube came before.
static double
get_utility_after_cube_action(const PlayChooserStrategy *strategy, Game *game,
                              const Game *game_before_move,
                              const Move *previous_move,
                              const InferenceCubeAction *cube_action) {
  PlayChooser *play_chooser = play_chooser_create(strategy);
  play_chooser_set_previous_move(play_chooser, game_before_move, previous_move);
  play_chooser_set_previous_cube_action(play_chooser, cube_action);
  MovegenBudget movegen_budget;
  movegen_budget_init(&movegen_budget, REPORT_MOVEGENS);
  (void)gen_set_movegen_budget(&movegen_budget);
  ErrorStack *error_stack = error_stack_create();
  Move move;
  play_chooser_choose_move(play_chooser, game, &move, error_stack);
  (void)gen_set_movegen_budget(NULL);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  assert(play_chooser_get_report(play_chooser)->inferred);
  const SimResults *results = play_chooser_get_sim_results(play_chooser);
  double utility = 0.0;
  for (int play_idx = 0; play_idx < sim_results_get_number_of_plays(results);
       play_idx++) {
    utility += stat_get_mean(simmed_play_get_utility_stat(
        sim_results_get_simmed_play(results, play_idx)));
  }
  play_chooser_destroy(play_chooser);
  return utility;
}

// A chooser that trusts what the opponent did with the cube sims against other
// racks when it is told, and one that does not trust it sims the same.
static void test_sim_inference_from_cube(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "DEGUUVW/AEINRST 0/0 0 -lex CSW21;");
  PlayChooserStrategy strategy = strategy_with_options(
      config, "-pcsteer false -pccensus false -icube 0.5 -icube1 0.25", 1);
  assert(strategy.sim_inference_args.cube_trust == 0.5);
  strategy = strategy_with_options(config, "-icube1 1", 0);
  assert(strategy.sim_inference_args.cube_trust == 1.0);
  Game *game = config_get_game(config);
  game_seed(game, 42);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  strategy.num_threads = 1;
  strategy.sim_inference_args.equity_margin = int_to_equity(20);
  strategy.sim_inference_args.temperature = int_to_equity(4);
  strategy.win_pcts = win_pcts;
  GameTimer game_timer;
  game_timer_reset(&game_timer, 0.0);
  strategy.game_timer = &game_timer;
  Game *game_before_move = game_duplicate(game);
  MoveList *move_list = move_list_create(1);
  Move previous_move;
  move_copy(&previous_move, get_top_equity_move(game, move_list));
  assert(move_get_type(&previous_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  play_move(&previous_move, game, NULL);

  const InferenceCubeAction no_action = {0};
  const InferenceCubeAction doubled = {.could_double = true, .doubled = true};
  const double utility = get_utility_after_cube_action(
      &strategy, game, game_before_move, &previous_move, &no_action);
  const double utility_after_double = get_utility_after_cube_action(
      &strategy, game, game_before_move, &previous_move, &doubled);
  assert(utility != utility_after_double);
  strategy.sim_inference_args.cube_trust = 0.0;
  const double utility_without_trust = get_utility_after_cube_action(
      &strategy, game, game_before_move, &previous_move, &doubled);
  assert(utility == utility_without_trust);
  game_destroy(game_before_move);
  move_list_destroy(move_list);
  win_pct_destroy(win_pcts);
  config_destroy(config);
}

// A simming chooser told of the opponent's play infers the tiles they kept
// before it sims, and one not told of it, or told of a pass, does not.
static void test_sim_inference(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "AEINRST/DEGUUVW 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  // Fix the draws: with some, the best play of a later turn is an exchange,
  // which gives the chooser nothing to infer from.
  game_seed(game, 42);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));

  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .sim_plies = 2,
      .sim_max_candidates = 5,
      .fixed_seconds_per_move = 0.2,
      .win_pcts = win_pcts,
      .num_threads = 1,
      .sim_use_inference = true,
      .sim_inference_carry = true,
      .sim_inference_share = INFINITY,
      .seed = 42,
  };
  infer_args_fill(&strategy.sim_inference_args, 0, int_to_equity(20), NULL,
                  NULL, 1, 0, 0, NULL, false, true, 0, 0, 0, NULL, NULL, NULL);
  strategy.sim_inference_args.temperature = int_to_equity(2);
  // Steered by a small simulation, whatever the bag.
  strategy.sim_inference_args.steer_racks = 20;
  strategy.sim_inference_args.steer_rollouts = 2;
  strategy.sim_inference_args.steer_max_bag = INFERENCE_STEER_MAX_MAX_BAG;
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  play_chooser_benchmark_reset();
  PlayChooserBenchmarkStats stats;
  MoveList *move_list = move_list_create(1);
  Game *game_before_move = game_duplicate(game);
  Move previous_move;
  Move our_move;

  // Two plays of the first player, each inferred from by the second player's
  // chooser. The second inference carries over from the first.
  for (int turn_idx = 0; turn_idx < 4; turn_idx++) {
    game_copy(game_before_move, game);
    move_copy(&previous_move, get_top_equity_move(game, move_list));
    assert(move_get_type(&previous_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
    play_move(&previous_move, game, NULL);
    if (turn_idx % 2 == 1) {
      continue;
    }
    play_chooser_set_previous_move(play_chooser, game_before_move,
                                   &previous_move);
    play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
    assert(error_stack_is_empty(error_stack));
    play_chooser_benchmark_get(&stats);
    assert(stats.sim_inferences == (uint64_t)(turn_idx / 2 + 1));
    assert(stats.sim_calls == stats.sim_inferences);
  }

  // Not told of the opponent's play, the chooser sims without inferring.
  play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  play_chooser_benchmark_get(&stats);
  assert(stats.sim_inferences == 2);
  assert(stats.sim_calls == 3);

  // A pass gives nothing to infer from.
  game_copy(game_before_move, game);
  move_set_as_pass(&previous_move);
  play_chooser_set_previous_move(play_chooser, game_before_move,
                                 &previous_move);
  play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  play_chooser_benchmark_get(&stats);
  assert(stats.sim_inferences == 2);
  assert(stats.sim_calls == 4);

  // Nor does a play without the position it was made in.
  move_copy(&previous_move, get_top_equity_move(game_before_move, move_list));
  play_chooser_set_previous_move(play_chooser, NULL, &previous_move);
  play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  play_chooser_benchmark_get(&stats);
  assert(stats.sim_inferences == 2);
  assert(stats.sim_calls == 5);

  // A chooser told of a new game infers from its plays as a new chooser
  // does.
  play_chooser_start_new_game(play_chooser);
  game_copy(game_before_move, game);
  move_copy(&previous_move, get_top_equity_move(game, move_list));
  assert(move_get_type(&previous_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  play_move(&previous_move, game, NULL);
  play_chooser_set_previous_move(play_chooser, game_before_move,
                                 &previous_move);
  play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  play_chooser_benchmark_get(&stats);
  assert(stats.sim_inferences == 3);
  assert(stats.sim_calls == 6);

  // Held to a share of the move, steering runs only if it can finish: not the
  // usual 500 racks, which would use up its quarter of the budget for nothing,
  // nor 100 racks whose rollouts fit only in part: out of generations, a
  // steering cut short is thrown away.
  // A play that keeps no tiles is not steered.
  game_copy(game_before_move, game);
  move_copy(&previous_move, get_top_equity_move(game_before_move, move_list));
  while (move_get_tiles_played(&previous_move) == (RACK_SIZE)) {
    play_move(&previous_move, game_before_move, NULL);
    move_copy(&previous_move, get_top_equity_move(game_before_move, move_list));
  }
  assert(move_get_type(&previous_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  const struct {
    int racks;
    int rollouts;
    bool steers;
  } limited_cases[] = {
      {INFERENCE_STEER_DEFAULT_RACKS, INFERENCE_STEER_DEFAULT_ROLLOUTS, false},
      {100, 4, false},
      {100, 2, true},
  };
  for (size_t case_idx = 0;
       case_idx < sizeof(limited_cases) / sizeof(limited_cases[0]);
       case_idx++) {
    const bool steers = limited_cases[case_idx].steers;
    PlayChooserStrategy limited_strategy = strategy;
    limited_strategy.sim_inference_share = 0.0;
    limited_strategy.fixed_seconds_per_move = 0.0;
    limited_strategy.sim_inference_args.steer_racks =
        limited_cases[case_idx].racks;
    limited_strategy.sim_inference_args.steer_rollouts =
        limited_cases[case_idx].rollouts;
    PlayChooser *limited_chooser = play_chooser_create(&limited_strategy);
    play_chooser_set_previous_move(limited_chooser, game_before_move,
                                   &previous_move);
    Game *game_after_move = game_duplicate(game_before_move);
    play_move(&previous_move, game_after_move, NULL);
    MovegenBudget budget;
    movegen_budget_init(&budget, STEER_MOVEGENS);
    (void)gen_set_movegen_budget(&budget);
    play_chooser_choose_move(limited_chooser, game_after_move, &our_move,
                             error_stack);
    (void)gen_set_movegen_budget(NULL);
    assert(error_stack_is_empty(error_stack));
    MovegenBudget whole_budget;
    movegen_budget_init(&whole_budget, STEER_MOVEGENS);
    const PlayChooserReport *report = play_chooser_get_report(limited_chooser);
    assert(report->inferred);
    assert(report->steered == steers);
    const double whole_thread_seconds = play_chooser_get_sim_thread_seconds(
        &limited_strategy, game_get_real_bag_size(game_after_move), 0.0,
        &whole_budget);
    assert(steers || report->sim_thread_seconds > 0.95 * whole_thread_seconds);
    game_destroy(game_after_move);
    play_chooser_destroy(limited_chooser);
  }

  play_chooser_benchmark_stop();
  game_destroy(game_before_move);
  move_list_destroy(move_list);
  play_chooser_destroy(play_chooser);
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Has a simming chooser choose the play of the player on turn under a movegen
// budget for the move of `limit` generations, of which `spent` are gone
// before it starts, stores the play in chosen and returns the number of
// samples its sim took. What stops the sim is the budget, which each of its
// threads checks after every sample, and never the chooser's clock: on one
// thread it stops at the same sample on any machine, in any build.
static int choose_move_within_budget(const PlayChooserStrategy *strategy,
                                     Game *game, uint64_t limit, uint64_t spent,
                                     Move *chosen) {
  PlayChooser *play_chooser = play_chooser_create(strategy);
  ErrorStack *error_stack = error_stack_create();
  MovegenBudget budget;
  movegen_budget_init(&budget, limit);
  atomic_store(&budget.spent, spent);
  play_chooser_benchmark_reset();
  MovegenBudget *previous = gen_set_movegen_budget(&budget);
  play_chooser_choose_move(play_chooser, game, chosen, error_stack);
  (void)gen_set_movegen_budget(previous);
  PlayChooserBenchmarkStats stats;
  play_chooser_benchmark_get(&stats);
  play_chooser_benchmark_stop();
  assert(error_stack_is_empty(error_stack));
  // The chooser ran its sim: the play is not that of a chooser with no time
  // to simulate, which generates its top static play anew.
  assert(stats.sim_calls == 1);
  assert(stats.static_moves == 0);
  const uint64_t rollouts_per_sample =
      strategy->sim_bag_cycle ? (uint64_t)rv_sim_bag_cycle_rotations(game) : 1;
  assert(stats.sim_iterations % rollouts_per_sample == 0);
  error_stack_destroy(error_stack);
  play_chooser_destroy(play_chooser);
  return (int)(stats.sim_iterations / rollouts_per_sample);
}

// Checks that a simming chooser whose movegen budget stops its sim before
// every candidate has a sample (see choose_move_within_budget) plays the
// first of sorted_candidates, its candidates in descending order of static
// equity. Returns the number of candidates the sim sampled.
static int assert_starved_sim_plays_top_static_candidate(
    const PlayChooserStrategy *strategy, Game *game,
    const MoveList *sorted_candidates, uint64_t limit, uint64_t spent) {
  Move chosen;
  // A sim's first samples are one to a candidate, so it has sampled as many
  // candidates as it took samples.
  const int num_sampled =
      choose_move_within_budget(strategy, game, limit, spent, &chosen);
  assert(num_sampled < move_list_get_count(sorted_candidates));
  assert(compare_moves_without_equity(
             &chosen, move_list_get_move(sorted_candidates, 0), true) == -1);
  return num_sampled;
}

// The chooser's stats count the sims the census steered: those of a chooser
// told to use it, and not one of a fifth of a second that is left to decide,
// which is too short to pay for the census.
static void test_sim_census_rollout(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(config, "cgp " JOSH2_CGP);
  Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  Move move;
  // Off, on and auto, with the sims the census steers.
  const bool census_settings[3][2] = {
      {false, false}, {true, false}, {true, true}};
  const uint64_t expected_rollouts[3] = {0, 1, 0};
  for (int setting_idx = 0; setting_idx < 3; setting_idx++) {
    const PlayChooserStrategy strategy = {
        .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
        .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
        .sim_plies = 2,
        .sim_max_candidates = 5,
        .fixed_seconds_per_move = 0.2,
        .win_pcts = win_pcts,
        .num_threads = 1,
        .sim_use_census_rollout = census_settings[setting_idx][0],
        .sim_census_rollout_auto = census_settings[setting_idx][1],
        .seed = 42,
    };
    PlayChooser *play_chooser = play_chooser_create(&strategy);
    play_chooser_benchmark_reset();
    play_chooser_choose_move(play_chooser, game, &move, error_stack);
    assert(error_stack_is_empty(error_stack));
    PlayChooserBenchmarkStats stats;
    play_chooser_benchmark_get(&stats);
    assert(stats.sim_calls == 1);
    assert(stats.sim_census_rollouts == expected_rollouts[setting_idx]);
    play_chooser_destroy(play_chooser);
  }
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// A chooser whose movegen budget for the move stops its sim before every
// candidate has a sample plays the best static candidate: the sim has not
// chosen among its candidates, and the first play of the chooser's move list
// stands in for its choice.
//
// Such a chooser used to play poorly, for two reasons. Generated moves come
// as a min-heap, the worst candidate kept first, and the sim gives its
// candidates their first samples in the order of the list: simmed in that
// order, the chooser chose among its worst candidates, and played the very
// worst when it had no sample at all. And with the list best first, it still
// chose among the few candidates it had sampled, which on several threads
// need not be the best static ones.
//
// The chooser's list and its sim's results are its own, so all this test sees
// of the list's order is its first play, which is all that the play of a sim
// cut short depends on. test_sim_starved_plays_top_static_play (sim_test.c)
// checks the whole list of autoplay's simulating player and which of its
// plays a sim samples, and says why the numbers of candidates sampled are
// asserted only as relations.
static void test_starved_sim_plays_top_static_candidate(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "DEGUUVW/AEINRST 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  // The chooser's candidates in descending order of static equity.
  MoveList *sorted_candidates = move_list_create(STARVED_SIM_NUM_CANDIDATES);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = sorted_candidates,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(sorted_candidates);
  assert(move_list_get_count(sorted_candidates) == STARVED_SIM_NUM_CANDIDATES);
  // The order is only visible when the best candidate is not also the worst.
  assert(move_get_equity(move_list_get_move(sorted_candidates, 0)) >
         move_get_equity(move_list_get_move(sorted_candidates,
                                            STARVED_SIM_NUM_CANDIDATES - 1)));

  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .sim_plies = 2,
      .sim_max_candidates = STARVED_SIM_NUM_CANDIDATES,
      // Far longer than the sims below take: their budgets stop them.
      .fixed_seconds_per_move = 3600.0,
      .win_pcts = win_pcts,
      .num_threads = 1,
      .sim_bag_cycle = true,
      .seed = 42,
  };

  // A budget already spent, as when the chooser's inference took all of it:
  // the sim samples nothing.
  const int num_sampled_spent = assert_starved_sim_plays_top_static_candidate(
      &strategy, game, sorted_candidates, 1, 1);
  assert(num_sampled_spent == 0);

  // A budget the first bag-cycled sample spends.
  const int num_sampled_cycled = assert_starved_sim_plays_top_static_candidate(
      &strategy, game, sorted_candidates, 1, 0);
  assert(num_sampled_cycled > 0);

  // The same budget with single-rollout samples, which gets through several
  // candidates. The play is the best static candidate whatever their samples
  // say, here under several seeds, so that under some of them the samples
  // favor another candidate.
  strategy.sim_bag_cycle = false;
  int num_sampled_plain = 0;
  for (int seed_idx = 0; seed_idx < STARVED_SIM_NUM_SEEDS; seed_idx++) {
    strategy.seed = 42 + (uint64_t)seed_idx;
    num_sampled_plain = assert_starved_sim_plays_top_static_candidate(
        &strategy, game, sorted_candidates, 1, 0);
    assert(num_sampled_plain > 1);
  }

  // A budget that lets the sim sample every candidate several times: the sim
  // chooses, and under at least one of the seeds its play is not the best
  // static candidate. The first play of the list stands in only for a sim
  // that could not choose.
  bool sim_chose_another_candidate = false;
  for (int seed_idx = 0; seed_idx < STARVED_SIM_NUM_SEEDS; seed_idx++) {
    strategy.seed = 42 + (uint64_t)seed_idx;
    Move chosen;
    const int num_samples = choose_move_within_budget(
        &strategy, game, SAMPLED_SIM_MOVEGEN_BUDGET, 0, &chosen);
    // On one thread a sim samples its candidates in turn.
    assert(num_samples >= STARVED_SIM_NUM_CANDIDATES);
    if (compare_moves_without_equity(
            &chosen, move_list_get_move(sorted_candidates, 0), true) != -1) {
      sim_chose_another_candidate = true;
    }
  }
  assert(sim_chose_another_candidate);

  // On several threads: each thread takes a run of candidates of its own and
  // stops after its first bag-cycled sample, and the samples of the first
  // thread to stop are the only ones kept. They may be of any thread's
  // candidates, or there may be none. The play is the best static candidate
  // all the same.
  strategy.sim_bag_cycle = true;
  strategy.seed = 42;
  strategy.num_threads = STARVED_SIM_NUM_THREADS;
  const int num_sampled_threaded =
      assert_starved_sim_plays_top_static_candidate(&strategy, game,
                                                    sorted_candidates, 1, 0);
  printf("[playchooser_starved_sim] candidates=%d sampled: %d with a spent "
         "budget, %d bag-cycled, %d not, %d bag-cycled on %d threads\n",
         STARVED_SIM_NUM_CANDIDATES, num_sampled_spent, num_sampled_cycled,
         num_sampled_plain, num_sampled_threaded, STARVED_SIM_NUM_THREADS);

  move_list_destroy(sorted_candidates);
  win_pct_destroy(win_pcts);
  config_destroy(config);
}

// Shared board core for the endgame challenge tests below: a sealed
// V(M)V / Y cluster. The only live square is G4, directly above the M of
// the vertical MY: any tile there forms ?(MY) vertically, and no such
// three-letter word exists, so a play at G4 is always a phony. The Vs at
// F5/H5 seal every other hook (no two-letter word starts or ends with V,
// and ?V?/VMV patterns have no fits for the racks involved).
static const char *const SEALED_CLUSTER_ROWS =
    "15/15/15/15/5VMV7/6Y8/15/15/15/15/15/15/15/15/15";

// The verdicts below come from the solves, not from the clock: every solve
// stops at a depth these one- and two-tile endgames finish well within, and
// the time limits are far beyond it. Under a budget a busy machine can spend
// before a solve is done (setting it up counts), the decision challenges by
// default, which is not what these tests are about.
static const PlayChooserStrategy ENDGAME_CHALLENGE_STRATEGY = {
    .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
    .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
    .endgame_plies = 8,
    .fixed_seconds_per_move = 60.0,
    .enable_challenges = true,
    .challenge_decision_seconds = 60.0,
    .num_threads = 2,
    .seed = 42,
};

static const char *
challenge_order_name(play_chooser_challenge_order_t challenge_order) {
  switch (challenge_order) {
  case PLAY_CHOOSER_CHALLENGE_ORDER_CONCURRENT:
    return "concurrent";
  case PLAY_CHOOSER_CHALLENGE_ORDER_KEEP_FIRST:
    return "keep first";
  case PLAY_CHOOSER_CHALLENGE_ORDER_CHALLENGE_FIRST:
    return "challenge first";
  }
  return "unknown order";
}

// Asserts a challenge verdict. A wrong one is printed first, with how the
// decision was reached, so a failure says which path it took. A tie
// challenges, and a branch resolved by a null window reports a bound, so a
// challenge verdict only needs the challenge value to be at least the keep
// value.
static void assert_challenge_verdict(const char *context,
                                     const ChallengeDecision *decision,
                                     bool should_challenge) {
  const bool values_agree =
      should_challenge ? decision->challenge_value >= decision->keep_value
                       : decision->keep_value > decision->challenge_value;
  if (!decision->move_is_phony ||
      decision->should_challenge != should_challenge || !values_agree) {
    (void)fprintf(stderr,
                  "%s: expected to %s, got phony=%d challenge=%d "
                  "keep_value=%.1f challenge_value=%.1f keep_exact=%d "
                  "keep_valid=%d challenge_exact=%d challenge_valid=%d "
                  "resolve_completed=%d\n",
                  context, should_challenge ? "challenge" : "keep",
                  (int)decision->move_is_phony, (int)decision->should_challenge,
                  decision->keep_value, decision->challenge_value,
                  (int)decision->keep_exact, (int)decision->keep_valid,
                  (int)decision->challenge_exact,
                  (int)decision->challenge_valid,
                  (int)decision->resolve_completed);
  }
  assert(decision->move_is_phony);
  assert(decision->should_challenge == should_challenge);
  assert(values_agree);
}

// An endgame verdict on a phony must not depend on which branch finishes
// first, on the thread count, or on the score. The outcome of an endgame is
// set by the board and the racks, so shifting the score shifts both
// branches' values alike. Decides the phony every way: each branch solved
// first, both concurrently, with one and two threads, and with the
// chooser's score moved up and down by 100.
static void assert_endgame_challenge_verdict_every_way(const Game *game,
                                                       const Move *phony_move,
                                                       bool should_challenge) {
  static const play_chooser_challenge_order_t challenge_orders[] = {
      PLAY_CHOOSER_CHALLENGE_ORDER_CONCURRENT,
      PLAY_CHOOSER_CHALLENGE_ORDER_KEEP_FIRST,
      PLAY_CHOOSER_CHALLENGE_ORDER_CHALLENGE_FIRST,
  };
  static const int thread_counts[] = {1, 2};
  static const int score_shifts[] = {0, 100, -100};
  const int num_challenge_orders =
      (int)(sizeof(challenge_orders) / sizeof(challenge_orders[0]));
  const int num_thread_counts =
      (int)(sizeof(thread_counts) / sizeof(thread_counts[0]));
  const int num_score_shifts =
      (int)(sizeof(score_shifts) / sizeof(score_shifts[0]));
  ErrorStack *error_stack = error_stack_create();
  for (int order_idx = 0; order_idx < num_challenge_orders; order_idx++) {
    for (int thread_idx = 0; thread_idx < num_thread_counts; thread_idx++) {
      PlayChooserStrategy strategy = ENDGAME_CHALLENGE_STRATEGY;
      strategy.challenge_order = challenge_orders[order_idx];
      strategy.num_threads = thread_counts[thread_idx];
      // One chooser for every score: its transposition table holds values
      // relative to the current spread, so the shifted positions share it.
      PlayChooser *play_chooser = play_chooser_create(&strategy);
      for (int shift_idx = 0; shift_idx < num_score_shifts; shift_idx++) {
        Game *shifted_game = game_duplicate(game);
        // The chooser is the player not on turn: the phony is the opponent's.
        const int chooser_index =
            1 - game_get_player_on_turn_index(shifted_game);
        player_add_to_score(game_get_player(shifted_game, chooser_index),
                            int_to_equity(score_shifts[shift_idx]));
        ChallengeDecision decision;
        play_chooser_decide_challenge(play_chooser, shifted_game, phony_move,
                                      &decision, error_stack);
        assert(error_stack_is_empty(error_stack));
        char *context = get_formatted_string(
            "%s, %d thread(s), chooser's score %+d",
            challenge_order_name(challenge_orders[order_idx]),
            thread_counts[thread_idx], score_shifts[shift_idx]);
        assert_challenge_verdict(context, &decision, should_challenge);
        free(context);
        game_destroy(shifted_game);
      }
      play_chooser_destroy(play_chooser);
    }
  }
  error_stack_destroy(error_stack);
}

// Endgame keep: the chooser holds TRANQ, and the only way to ever play
// the Q is through the opponent's phony. The opponent plays G4 I(MY) —
// IMY is not a word — but the I turns the dead G4 column into R(IMY),
// the chooser's unique TRANQ placement (3F TRANQ with the R making
// RIMY). Rack knowledge is free here (the bag is empty), so the only
// reason to decline the challenge is the board: challenging the I off
// leaves the chooser provably stuck with the Q (and everything else)
// while the opponent eats a smaller rack penalty. The chooser keeps the
// phony and goes out through it.
static void test_endgame_keep_phony_for_only_q_play(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  char *cgp_command = get_formatted_string(
      "cgp %s IFFGWWY/TRANQ 300/300 0 -lex CSW21;", SEALED_CLUSTER_ROWS);
  load_and_exec_config_or_die(config, cgp_command);
  free(cgp_command);
  Game *game = config_get_game(config);
  drain_bag(game);
  assert(game_get_player_on_turn_index(game) == 0);

  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms =
      validated_moves_create(game, 0, "G4 I..", true, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_is_phony(vms, 0));
  const Move *phony_move = validated_moves_get_move(vms, 0);
  assert(equity_to_int(move_get_score(phony_move)) == 8);
  assert_endgame_challenge_verdict_every_way(game, phony_move, false);

  PlayChooser *play_chooser = play_chooser_create(&ENDGAME_CHALLENGE_STRATEGY);
  ChallengeDecision decision;
  play_chooser_decide_challenge(play_chooser, game, phony_move, &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert_challenge_verdict("keep for the only Q play", &decision, false);

  // Counterfactual: had the chooser challenged the I off, its best play
  // would be a small dump (ARMY or VANT-class plays through the cluster)
  // — it can never go out, because the Q has no spot without the
  // opponent's I.
  {
    Game *challenged_game = game_duplicate(game);
    game_set_backup_mode(challenged_game, BACKUP_MODE_GCG);
    play_move_without_drawing_tiles(phony_move, challenged_game);
    play_chooser_challenge_off(challenged_game, phony_move);
    game_set_backup_mode(challenged_game, BACKUP_MODE_OFF);
    assert(game_get_player_on_turn_index(challenged_game) == 1);
    MoveList *move_list = move_list_create(1);
    const Move *our_best = get_top_equity_move(challenged_game, move_list);
    assert(move_get_tiles_played(our_best) < 5);
    move_list_destroy(move_list);
    game_destroy(challenged_game);
  }

  // The phony stands; the chooser goes out through it: 3F TRANQ, playing
  // all five tiles with the R making R(IMY).
  play_move_without_drawing_tiles(phony_move, game);
  assert(game_get_player_on_turn_index(game) == 1);
  Move our_move;
  play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(move_get_type(&our_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  assert(move_get_tiles_played(&our_move) == 5);
  assert(move_get_row_start(&our_move) == 2);
  assert(move_get_col_start(&our_move) == 5);

  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Endgame challenge, the typical case: the opponent's phony G4 Z(MY)
// scores 17 and dumps their otherwise unplayable Z. Challenging it off
// denies the points, strands the Z (and the rest of ZFFWW — none of it
// plays anywhere), and lets the chooser go out with H5 (V)AT, collecting
// double the opponent's full 26-point rack instead of just their
// post-phony leftovers.
static void test_endgame_challenge_off_phony(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  char *cgp_command = get_formatted_string(
      "cgp %s ZFFWW/AT 300/300 0 -lex CSW21;", SEALED_CLUSTER_ROWS);
  load_and_exec_config_or_die(config, cgp_command);
  free(cgp_command);
  Game *game = config_get_game(config);
  drain_bag(game);
  assert(game_get_player_on_turn_index(game) == 0);

  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms =
      validated_moves_create(game, 0, "G4 Z..", true, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_is_phony(vms, 0));
  const Move *phony_move = validated_moves_get_move(vms, 0);
  assert(equity_to_int(move_get_score(phony_move)) == 17);
  assert_endgame_challenge_verdict_every_way(game, phony_move, true);

  PlayChooser *play_chooser = play_chooser_create(&ENDGAME_CHALLENGE_STRATEGY);
  ChallengeDecision decision;
  play_chooser_decide_challenge(play_chooser, game, phony_move, &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert_challenge_verdict("challenge off the phony", &decision, true);

  // Apply the challenge; the chooser goes out with (V)AT against the
  // opponent's stranded 26-point rack.
  game_set_backup_mode(game, BACKUP_MODE_GCG);
  play_move_without_drawing_tiles(phony_move, game);
  play_chooser_challenge_off(game, phony_move);
  game_set_backup_mode(game, BACKUP_MODE_OFF);
  assert(game_get_player_on_turn_index(game) == 1);
  Move our_move;
  play_chooser_choose_move(play_chooser, game, &our_move, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(move_get_type(&our_move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  assert(move_get_tiles_played(&our_move) == 2);

  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Endgame keep, to deny a better replay: same phony G4 Z(MY) for 17, but
// this board also has an A at H2 under the H1 triple word square. With
// the Z back in hand the opponent's ZC plays H1 C(A)Z for 42 — and goes
// out, doubling the chooser's stuck QC on top. The chooser's QC is dead
// wood (no Q or C plays anywhere) so it cannot occupy H1 first.
// Challenging the phony off hands the tiles back for that sequence;
// keeping it entombs the Z in the 17-point phony and leaves the lone C
// stranded. The chooser eats the 17.
static void test_endgame_keep_phony_to_deny_better_replay(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/7A7/15/15/5VMV7/6Y8/15/15/15/15/15/15/15/15/15 "
              "ZC/QC 300/300 0 -lex CSW21;");
  const Game *game = config_get_game(config);
  drain_bag(game);
  assert(game_get_player_on_turn_index(game) == 0);

  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms =
      validated_moves_create(game, 0, "G4 Z..", true, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_is_phony(vms, 0));
  const Move *phony_move = validated_moves_get_move(vms, 0);
  assert(equity_to_int(move_get_score(phony_move)) == 17);
  assert_endgame_challenge_verdict_every_way(game, phony_move, false);

  PlayChooser *play_chooser = play_chooser_create(&ENDGAME_CHALLENGE_STRATEGY);
  ChallengeDecision decision;
  play_chooser_decide_challenge(play_chooser, game, phony_move, &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert_challenge_verdict("keep to deny a better replay", &decision, false);

  // Sanity check the threat the chooser is avoiding: if the phony were
  // challenged off, the opponent's best reply would be the 42-point
  // H1 C(A)Z outplay.
  {
    Game *challenged_game = game_duplicate(game);
    game_set_backup_mode(challenged_game, BACKUP_MODE_GCG);
    play_move_without_drawing_tiles(phony_move, challenged_game);
    play_chooser_challenge_off(challenged_game, phony_move);
    game_set_backup_mode(challenged_game, BACKUP_MODE_OFF);
    game_set_player_on_turn_index(challenged_game, 0);
    MoveList *move_list = move_list_create(1);
    const Move *opp_best = get_top_equity_move(challenged_game, move_list);
    assert(equity_to_int(move_get_score(opp_best)) == 42);
    assert(move_get_tiles_played(opp_best) == 2);
    move_list_destroy(move_list);
    game_destroy(challenged_game);
  }

  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Solve game to the full requested plies with a single thread, optionally
// with a fixed [window_alpha, window_beta] search window, and return the
// reported value. The window is in final-spread units, and the reported
// value is the change from the current spread.
static int32_t solve_endgame_with_window(Game *game, EndgameCtx **endgame_ctx,
                                         EndgameResults *endgame_results,
                                         bool use_window, int32_t window_alpha,
                                         int32_t window_beta) {
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  EndgameArgs endgame_args = {0};
  endgame_args.thread_control = thread_control;
  endgame_args.game = game;
  endgame_args.tt_fraction_of_mem = 0.1;
  endgame_args.plies = MAX_VARIANT_LENGTH;
  endgame_args.initial_small_move_arena_size =
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE;
  endgame_args.num_threads = 1;
  endgame_args.use_heuristics = true;
  endgame_args.num_top_moves = 1;
  endgame_args.seed = 42;
  endgame_args.use_initial_window = use_window;
  endgame_args.initial_alpha = window_alpha;
  endgame_args.initial_beta = window_beta;
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(endgame_ctx, &endgame_args, endgame_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  thread_control_destroy(thread_control);
  assert(endgame_results_get_depth(endgame_results, ENDGAME_RESULT_BEST) ==
         MAX_VARIANT_LENGTH);
  return (int32_t)endgame_results_get_value(endgame_results,
                                            ENDGAME_RESULT_BEST);
}

// Verify the fixed-window solve semantics that the challenge decider's
// null-window resolve relies on: against the exact final spread F of a
// position, a [F, F+1] window must fail low (the position does not beat
// F) and a [F-1, F] window must fail high (it does beat F-1). The decider
// puts the window around the other branch's final spread, so the window
// must be in final-spread units: with the player on turn behind by 50, F
// is the reported value minus 50.
static void check_endgame_initial_window(const char *scores,
                                         int32_t on_turn_spread) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  char *cgp_command = get_formatted_string(
      "cgp 15/7A7/15/15/5VMV7/6Y8/15/15/15/15/15/15/15/15/15 ZC/QC %s 0 "
      "-lex CSW21;",
      scores);
  load_and_exec_config_or_die(config, cgp_command);
  free(cgp_command);
  Game *game = config_get_game(config);
  drain_bag(game);

  EndgameCtx *endgame_ctx = endgame_ctx_create();
  EndgameResults *endgame_results = endgame_results_create();
  const int32_t exact_value = solve_endgame_with_window(
      game, &endgame_ctx, endgame_results, false, 0, 0);
  const int32_t final_spread = on_turn_spread + exact_value;
  const int32_t at_value =
      solve_endgame_with_window(game, &endgame_ctx, endgame_results, true,
                                final_spread, final_spread + 1);
  assert(at_value <= exact_value);
  const int32_t below_value =
      solve_endgame_with_window(game, &endgame_ctx, endgame_results, true,
                                final_spread - 1, final_spread);
  assert(below_value >= exact_value);

  endgame_results_destroy(endgame_results);
  endgame_ctx_destroy(endgame_ctx);
  config_destroy(config);
}

static void test_endgame_initial_window(void) {
  check_endgame_initial_window("300/300", 0);
  check_endgame_initial_window("250/300", -50);
}

// The chooser reports whether an endgame was solved. Finding out who wins
// first proves this one won long before a solve for spread ends, and the play
// chosen then wins.
static void test_report_of_endgames(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  // The player on turn is 41 behind and wins by 14 at best.
  load_and_exec_config_or_die(
      config,
      "cgp AIDER2U7/b1E1E2N1Z5/AWN1T2M1ATT3/LI1COBLE2OW3/OP2U2E2AA3/"
      "NE2CUSTARDS1Q1/ER1OH5I2U1/S2K2FOB1ERGOT/5HEXYLS2I1/4JIN6N1/"
      "2GOOP2NAIVEsT/1DIRE10/2GAY10/15/15 AEFILMR/DIV 371/412 0 -lex NWL20;");
  Game *game = config_get_game(config);
  GameTimer game_timer;
  game_timer_reset(&game_timer, 0.0);
  for (int win_first = 0; win_first <= 1; win_first++) {
    PlayChooserStrategy strategy = strategy_with_options(
        config, win_first ? "-pcwinfirst true" : "-pcwinfirst false", 0);
    strategy.num_threads = 1;
    strategy.game_timer = &game_timer;
    Move move;
    const PlayChooserReport report =
        choose_and_report(&strategy, game, ENDGAME_REPORT_MOVEGENS, &move,
                          /*spent=*/NULL);
    assert(report.eval == PLAY_CHOOSER_EVAL_ENDGAME && !report.fell_back);
    assert(report.endgame_depth >= 1 && !report.endgame_solved);
    assert(report.endgame_won_first == (win_first == 1));
    if (win_first == 0) {
      continue;
    }
    Game *game_after = game_duplicate(game);
    play_move(&move, game_after, NULL);
    EndgameCtx *endgame_ctx = endgame_ctx_create();
    EndgameResults *endgame_results = endgame_results_create();
    const int32_t opponent_value = solve_endgame_with_window(
        game_after, &endgame_ctx, endgame_results, true, -1, 1);
    const int32_t opponent_spread =
        equity_to_int(player_get_score(game_get_player(game_after, 1)) -
                      player_get_score(game_get_player(game_after, 0)));
    assert(opponent_spread + opponent_value < 0);
    endgame_results_destroy(endgame_results);
    endgame_ctx_destroy(endgame_ctx);
    game_destroy(game_after);
  }

  // On a clock, a solve may run on for as long as it was given, if its best
  // play changed at the last depth.
  int num_ran_on = 0;
  for (int clock_idx = 0; clock_idx < 6; clock_idx++) {
    PlayChooserStrategy strategy =
        strategy_with_options(config, "-pcwinfirst false", 0);
    strategy.num_threads = 1;
    Move move;
    const PlayChooserReport report =
        choose_on_clock(&strategy, game, 0.8 + 0.4 * (double)clock_idx,
                        &(PlayChooserClockRules){.overrun_slices = 2.0}, &move);
    assert(report.eval == PLAY_CHOOSER_EVAL_ENDGAME);
    assert(report.overrun_seconds > 0.0 && report.endgame_depth >= 1);
    assert(report.used_seconds <
           report.planned_seconds + report.overrun_seconds + 1.0);
    num_ran_on += report.ran_on ? 1 : 0;
  }
  printf("%d of 6 endgame solves ran on\n", num_ran_on);

  // One small enough to finish gives the same score either way.
  load_and_exec_config_or_die(
      config, "cgp 15/7A7/15/15/5VMV7/6Y8/15/15/15/15/15/15/15/15/15 ZC/QC "
              "300/300 0 -lex CSW21;");
  game = config_get_game(config);
  drain_bag(game);
  Equity scores[2];
  for (int win_first = 0; win_first <= 1; win_first++) {
    PlayChooserStrategy strategy = strategy_with_options(
        config, win_first ? "-pcwinfirst true" : "-pcwinfirst false", 0);
    strategy.num_threads = 1;
    strategy.fixed_seconds_per_move = 60.0;
    Move move;
    const PlayChooserReport report =
        choose_and_report(&strategy, game, 0, &move, /*spent=*/NULL);
    assert(report.endgame_solved);
    scores[win_first] = move_get_score(&move);
  }
  assert(scores[0] == scores[1]);
  config_destroy(config);
}

// Pre-endgame challenge decisions driven by the PEG solver. In a real
// 4-in-bag CSW24 position the chooser (DEIINOS, ahead by 36) faces a
// phony hook on BEATY announced by the opponent (ACEINOP). With
// pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG the chooser values the keep
// branch (phony stands, opponent draws) and the challenge branch (phony
// off, opponent loses the turn) by the score+win utility. A detected phony
// is challenged by default; the chooser keeps it only when keeping is
// strictly better. A one-tile hook leaves the bag non-empty in both
// branches, so this is a genuine pre-endgame-vs-pre-endgame decision solved
// by PEG, not a fall-through to the endgame.
//
// The branch valuation uses PEG's greedy seed (stage 0): it ranks the full
// candidate field over every bag-draw scenario with a deterministic playout
// and no open-ended deep endgame solves, so the value is bounded and
// machine-independent once the seed completes (the generous decision budget
// guarantees that) rather than depending on how many refinement stages a
// wall-clock budget happened to finish.
//
// The branch value is the simmer's score+win utility (sim_utility_blend):
// win% blended with a sigmoid of the mean spread, so margin matters and
// equal-win% branches are separated by score. With utility_w_spread > 0 a
// certain-win branch is discounted below 1.0 by its finite margin (see the
// CBEATY keep-branch assertion below), which is exactly what pure win% could
// not express.
//
// The same position yields opposite verdicts depending on the phony:
//   - OBEATY: challenging it off (denying the opponent the points and the
//     turn) raises the chooser's utility, so the chooser challenges.
//   - CBEATY: keeping it locks in the opponent's weak play and the chooser
//     wins nearly for certain, whereas challenging would hand the opponent a
//     do-over with its strong ACEINOP rack, so the chooser declines.
static void test_peg_challenge_decision_case(
    const PlayChooserStrategy *strategy, const Game *game,
    const char *phony_str, bool expect_challenge, ChallengeDecision *decision) {
  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms =
      validated_moves_create(game, 0, phony_str, true, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_is_phony(vms, 0));
  const Move *phony = validated_moves_get_move(vms, 0);

  PlayChooser *play_chooser = play_chooser_create(strategy);
  play_chooser_decide_challenge(play_chooser, game, phony, decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(decision->move_is_phony);
  // PEG branch values are score+win utilities in [0, 1].
  assert(decision->keep_value >= 0.0 && decision->keep_value <= 1.0);
  assert(decision->challenge_value >= 0.0 && decision->challenge_value <= 1.0);
  // A detected phony is challenged by default: the chooser keeps it only with
  // two valid branch evaluations where keeping is strictly better. For these
  // cases (both branches valid, or the degenerate both-invalid 0/0) the verdict
  // therefore matches challenge_value >= keep_value.
  assert(decision->should_challenge ==
         (decision->challenge_value >= decision->keep_value));
  assert(decision->should_challenge == expect_challenge);
  if (expect_challenge) {
    assert(decision->challenge_value >= decision->keep_value);
  } else {
    assert(decision->keep_value > decision->challenge_value);
  }

  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  error_stack_destroy(error_stack);
}

static void test_peg_challenge_decision(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config,
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24;");
  const Game *game = config_get_game(config);
  // Pre-endgame regime: the opponent (ACEINOP) is on turn with four tiles
  // in the bag, so play_chooser keeps the PEG evaluation (it only falls
  // back to SIM/STATIC above PEG_MAX_BAG).
  assert(game_get_player_on_turn_index(game) == 0);
  assert(bag_get_letters(game_get_bag(game)) == 4);

  // The budget is a generous ceiling, not a target: the greedy seed completes
  // the full-field enumeration well under it (no deep endgame solves to run
  // long), so the utilities reach their bounded, deterministic values and the
  // verdicts do not depend on machine speed. Several threads just reach that
  // completion sooner; the completed utility is thread-count independent.
  // utility_w_spread > 0 turns on the sigmoid-of-spread term.
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .fixed_seconds_per_move = 40.0,
      .enable_challenges = true,
      .challenge_decision_seconds = 40.0,
      .num_threads = 8,
      .utility_w_winpct = 1.0,
      .utility_w_spread = 1.0,
      .utility_spread_scale = 100.0,
      .seed = 42,
  };

  ChallengeDecision o_decision;
  test_peg_challenge_decision_case(&strategy, game, "2A O.....",
                                   /*expect_challenge=*/true, &o_decision);

  ChallengeDecision c_decision;
  test_peg_challenge_decision_case(&strategy, game, "2A C.....",
                                   /*expect_challenge=*/false, &c_decision);
  // The kept CBEATY is a near-certain win for the chooser, but the score+win
  // utility discounts it below 1.0 for its finite margin -- pure win% would
  // report exactly 1.0 and lose that information. This is the spread tiebreak
  // in action, and it stays above the challenge branch's utility so the
  // verdict is still "don't challenge".
  assert(c_decision.keep_value < 1.0);
  assert(c_decision.keep_value > c_decision.challenge_value);

  // Severe-budget degenerate case: the deadline is blown before the greedy
  // seed finishes any candidate, so both arms fall back to 0.0. A detected
  // phony must still be taken off -- a 0/0 no-information tie challenges rather
  // than gifting the opponent an unchallenged invalid play. (CBEATY, which the
  // full-budget analysis above chose to keep, is challenged here: with no time
  // to find the strategic reason to keep it, the default wins.)
  PlayChooserStrategy severe = strategy;
  severe.fixed_seconds_per_move = 1e-6;
  severe.challenge_decision_seconds = 1e-6;
  ChallengeDecision degenerate;
  test_peg_challenge_decision_case(&severe, game, "2A C.....",
                                   /*expect_challenge=*/true, &degenerate);
  assert(degenerate.keep_value == 0.0 && degenerate.challenge_value == 0.0);
  assert(degenerate.should_challenge);

  config_destroy(config);
}

// The chooser picks PEG by the bag PEG solves (peg_compute_bag_size), not by
// the game's bag. With the opponent's rack unknown, as after loading a game
// or setting the rack of the player on turn, the game's bag also holds the
// opponent's RACK_SIZE tiles: here 11 tiles, of which 4 are really in the
// bag. The chooser used to count all 11, so it simmed a position its
// strategy solves with PEG.
static void test_peg_by_real_bag(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .fixed_seconds_per_move = 1.0,
      .win_pcts = win_pcts,
      .num_threads = 2,
      .utility_w_winpct = 1.0,
      .seed = 42,
  };
  // The same tiles as test_peg_challenge_decision's position, without the
  // opponent's rack, and with both racks.
  const char *const positions[] = {
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/ 361/397 0 -lex CSW24;",
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24;",
  };
  const int game_bags[] = {4 + RACK_SIZE, 4};
  for (int position_idx = 0; position_idx < 2; position_idx++) {
    load_and_exec_config_or_die(config, positions[position_idx]);
    Game *game = config_get_game(config);
    assert(bag_get_letters(game_get_bag(game)) == game_bags[position_idx]);
    assert(peg_compute_bag_size(game) == 4);
    PlayChooser *play_chooser = play_chooser_create(&strategy);
    play_chooser_benchmark_reset();
    Move chosen;
    play_chooser_choose_move(play_chooser, game, &chosen, error_stack);
    assert(error_stack_is_empty(error_stack));
    PlayChooserBenchmarkStats stats;
    play_chooser_benchmark_get(&stats);
    play_chooser_benchmark_stop();
    assert(stats.peg_calls == 1);
    assert(stats.sim_calls == 0);
    play_chooser_destroy(play_chooser);
  }
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// One stage-combination challenge case: the keep branch (bag B-T, the opponent
// draws its T replacements) and the challenge branch (bag B, no draw) are each
// valued by the method for their own stage and projected onto the shared [0, 1]
// utility. Verifies the per-branch routing runs end to end and both branch
// values land on that comparable scale. game_before_move keeps ownership.
static void assert_stage_combo_case(const PlayChooserStrategy *strategy,
                                    const Game *game_before_move,
                                    const char *phony_str, bool utility_scale) {
  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms = validated_moves_create(game_before_move, 0, phony_str,
                                               true, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_is_phony(vms, 0));
  const Move *phony = validated_moves_get_move(vms, 0);

  PlayChooser *play_chooser = play_chooser_create(strategy);
  ChallengeDecision decision;
  play_chooser_decide_challenge(play_chooser, game_before_move, phony,
                                &decision, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(decision.move_is_phony);
  assert(isfinite(decision.keep_value) && isfinite(decision.challenge_value));
  // A sim/PEG/endgame-valued branch reports the score+win utility in [0, 1]; a
  // both-endgame decision keeps its exact-spread scale (its higher-spread
  // verdict equals the higher-utility one, so the branches stay comparable).
  if (utility_scale) {
    assert(decision.keep_value >= 0.0 && decision.keep_value <= 1.0);
    assert(decision.challenge_value >= 0.0 && decision.challenge_value <= 1.0);
  }

  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  error_stack_destroy(error_stack);
}

// Exercises all six keep/challenge game-stage combinations of a challenge
// decision (challenge/keep): SIM/SIM, SIM/PEG, SIM/EG, PEG/PEG, PEG/EG, EG/EG.
// The challenge branch keeps the pre-move bag; the keep branch draws the
// phony's tiles, so it is always at the same or a later stage. Each branch must
// be valued by the method for its own bag size, all on the shared utility
// scale.
static void test_challenge_stage_combinations(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));

  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .enable_challenges = true,
      .challenge_decision_seconds = 2.0,
      .num_threads = 2,
      .win_pcts = win_pcts,
      .utility_w_winpct = 1.0,
      .utility_w_spread = 1.0,
      .utility_spread_scale = 100.0,
      .seed = 42,
  };

  // SIM/SIM: the SEALED_CLUSTER board leaves a full (~82-tile) bag, so both
  // branches (keep bag ~81, challenge bag ~82) are sims. "G4 I.." is a 1-tile
  // phony. A real bag keeps the game state consistent for the sim's rollouts.
  {
    char *cgp = get_formatted_string(
        "cgp %s IFFGWWY/AEILNOT 300/300 0 -lex CSW21;", SEALED_CLUSTER_ROWS);
    load_and_exec_config_or_die(config, cgp);
    free(cgp);
    const Game *game = config_get_game(config);
    assert(bag_get_letters(game_get_bag(game)) > PEG_MAX_BAG + 1);
    assert(game_get_player_on_turn_index(game) == 0);
    assert_stage_combo_case(&strategy, game, "G4 I..", /*utility_scale=*/true);
  }

  // PEG/PEG: a real 4-in-the-bag position with a 1-tile hook phony -- the keep
  // branch draws one (bag 3, PEG) and the challenge branch keeps its bag 4
  // (PEG). (Same fixture as test_peg_challenge_decision.)
  {
    load_and_exec_config_or_die(
        config,
        "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
        "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
        "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24;");
    const Game *game = config_get_game(config);
    assert(bag_get_letters(game_get_bag(game)) == 4);
    assert_stage_combo_case(&strategy, game, "2A O.....",
                            /*utility_scale=*/true);
  }

  // SIM/PEG: the same real fixture with one fewer tile on the mover's rack, so
  // the bag is 5: the keep branch draws one (bag 4, PEG) and the challenge
  // branch keeps its bag 5 (sim).
  {
    load_and_exec_config_or_die(
        config,
        "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
        "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
        "12NaM/12ATE/13ST/14H ACEINO/DEIINOS 361/397 0 -lex CSW24;");
    const Game *game = config_get_game(config);
    assert(bag_get_letters(game_get_bag(game)) == 5);
    assert_stage_combo_case(&strategy, game, "2A O.....",
                            /*utility_scale=*/true);
  }

  // SIM/EG: same real bag-5 fixture, but the phony 1H (W)CANOE* plays five
  // tiles that hook the row-1 W into the non-word WCANOE (no cross-words). The
  // keep branch draws five and empties the bag (endgame); the challenge branch
  // keeps its bag 5 (sim). Exercises the single-branch endgame -> utility
  // projection.
  {
    load_and_exec_config_or_die(
        config,
        "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
        "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
        "12NaM/12ATE/13ST/14H ACEINO/DEIINOS 361/397 0 -lex CSW24;");
    const Game *game = config_get_game(config);
    assert(bag_get_letters(game_get_bag(game)) == 5);
    assert_stage_combo_case(&strategy, game, "1H .CANOE",
                            /*utility_scale=*/true);
  }

  // PEG/EG: the real bag-4 fixture with the four-tile phony 1H (W)CANO* (hooks
  // the row-1 W into the non-word WCANO). The keep branch draws four and
  // empties the bag (endgame); the challenge branch keeps its bag 4 (PEG).
  {
    load_and_exec_config_or_die(
        config,
        "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
        "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
        "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24;");
    const Game *game = config_get_game(config);
    assert(bag_get_letters(game_get_bag(game)) == 4);
    assert_stage_combo_case(&strategy, game, "1H .CANO",
                            /*utility_scale=*/true);
  }

  // EG/EG: drain the bag (both branches at bag 0 -- consistent, since an
  // endgame draws no tiles). Endgame eval on both.
  {
    char *cgp = get_formatted_string(
        "cgp %s IFFGWWY/AEILNOT 300/300 0 -lex CSW21;", SEALED_CLUSTER_ROWS);
    load_and_exec_config_or_die(config, cgp);
    free(cgp);
    const Game *game = config_get_game(config);
    drain_bag(game);
    assert(bag_get_letters(game_get_bag(game)) == 0);
    assert_stage_combo_case(&strategy, game, "G4 I..", /*utility_scale=*/false);
  }

  // EG/EG single-threaded: the decider solves the two branches sequentially
  // rather than spawning a second solver thread (thread-budget respected).
  {
    char *cgp = get_formatted_string(
        "cgp %s IFFGWWY/AEILNOT 300/300 0 -lex CSW21;", SEALED_CLUSTER_ROWS);
    load_and_exec_config_or_die(config, cgp);
    free(cgp);
    const Game *game = config_get_game(config);
    drain_bag(game);
    PlayChooserStrategy single_thread_strategy = strategy;
    single_thread_strategy.num_threads = 1;
    assert_stage_combo_case(&single_thread_strategy, game, "G4 I..",
                            /*utility_scale=*/false);
  }

  // SIM/SIM with a zero spread weight (pure win%): the simmer skips the
  // utility_stat on this path, so the SIM branch must read the win% directly.
  // The SEALED_CLUSTER position is roughly even, so both branch win%s sit well
  // inside (0, 1) -- a strictly-positive check catches a regression to the
  // empty-utility_stat 0.0 sentinel, which the [0, 1] range check would not.
  {
    PlayChooserStrategy pure_winpct_strategy = strategy;
    pure_winpct_strategy.utility_w_spread = 0.0;
    char *cgp = get_formatted_string(
        "cgp %s IFFGWWY/AEILNOT 300/300 0 -lex CSW21;", SEALED_CLUSTER_ROWS);
    load_and_exec_config_or_die(config, cgp);
    free(cgp);
    const Game *game = config_get_game(config);
    ValidatedMoves *vms =
        validated_moves_create(game, 0, "G4 I..", true, true, error_stack);
    assert(error_stack_is_empty(error_stack));
    const Move *phony = validated_moves_get_move(vms, 0);
    PlayChooser *play_chooser = play_chooser_create(&pure_winpct_strategy);
    ChallengeDecision decision;
    play_chooser_decide_challenge(play_chooser, game, phony, &decision,
                                  error_stack);
    assert(error_stack_is_empty(error_stack));
    assert(decision.keep_value > 0.0 && decision.keep_value < 1.0);
    assert(decision.challenge_value > 0.0 && decision.challenge_value < 1.0);
    play_chooser_destroy(play_chooser);
    validated_moves_destroy(vms);
  }

  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

enum {
  // Enough for the solver to finish several stages at one tile in the bag.
  KNOWN_RACK_MOVEGEN_LIMIT = 60000,
  KNOWN_RACK_NUM_DEALS = 3,
};

// Moves one tile between the opponent's rack and the bag, so that the bag's
// one tile is the deal_idx'th kind of unseen tile that is not known.
static void deal_hidden_tiles(const Game *game, const Rack *known_rack,
                              int deal_idx) {
  return_rack_to_bag(game, 1);
  assert(draw_rack_from_bag(game, 1, known_rack));
  Bag *bag = game_get_bag(game);
  int kinds_left = deal_idx;
  int kept_ml = -1;
  const int ld_size = ld_get_size(game_get_ld(game));
  for (int ml = 0; ml < ld_size && kept_ml < 0; ml++) {
    if (bag_get_letter(bag, ml) > 0 && kinds_left-- == 0) {
      kept_ml = ml;
    }
  }
  assert(kept_ml >= 0);
  Rack *rack = player_get_rack(game_get_player(game, 1));
  for (int ml = 0; ml < ld_size; ml++) {
    while (bag_get_letter(bag, ml) > (ml == kept_ml ? 1 : 0)) {
      assert(bag_draw_letter(bag, (MachineLetter)ml, 1));
      rack_add_letter(rack, (MachineLetter)ml);
    }
  }
  assert(bag_get_letters(bag) == 1);
  assert(rack_get_total_letters(rack) == RACK_SIZE);
}

// The tiles returned after a phony reach the pre-endgame solver, and the rest
// of the opponent's rack, which autoplay deals for real, never does.
static void test_peg_knows_only_returned_tiles(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config,
      "cgp 15/3Q7U3/3U2TAURINE2/1CHANSONS2W3/2AI6JO3/DIRL1PO3IN3/E1D2EF3V4/"
      "F1I2p1TRAIK3/O1L2T4E4/ABy1PIT2BRIG2/ME1MOZELLE5/1GRADE1O1NOH3/"
      "WE3R1V7/AT5E7/G6D7 ENOSTXY/ACEISUY 356/378 0 -lex NWL20;");
  Game *game = config_get_game(config);
  assert(peg_compute_bag_size(game) == 1);
  ErrorStack *error_stack = error_stack_create();
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .fixed_seconds_per_move = 600.0,
      .num_threads = 1,
      .utility_w_winpct = 1.0,
      .seed = 42,
  };
  Rack *known_rack =
      player_get_known_rack_from_phonies(game_get_player(game, 1));
  uint64_t scenarios[2] = {0};
  uint64_t candidates[2] = {0};
  for (int is_known = 0; is_known < 2; is_known++) {
    rack_reset(known_rack);
    if (is_known) {
      // Two of the opponent's tiles, whichever they are.
      const Rack *rack = player_get_rack(game_get_player(game, 1));
      for (int ml = 0; rack_get_total_letters(known_rack) < 2; ml++) {
        if (rack_get_letter(rack, ml) > 0) {
          rack_add_letter(known_rack, (MachineLetter)ml);
        }
      }
    }
    Move first_move;
    for (int deal_idx = 0; deal_idx < KNOWN_RACK_NUM_DEALS; deal_idx++) {
      deal_hidden_tiles(game, known_rack, deal_idx);
      PlayChooser *play_chooser = play_chooser_create(&strategy);
      // A budget of generations, not time, makes the solves alike.
      MovegenBudget budget = {.limit = KNOWN_RACK_MOVEGEN_LIMIT};
      (void)gen_set_movegen_budget(&budget);
      play_chooser_benchmark_reset();
      Move move;
      play_chooser_choose_move(play_chooser, game, &move, error_stack);
      (void)gen_set_movegen_budget(NULL);
      assert(error_stack_is_empty(error_stack));
      PlayChooserBenchmarkStats stats;
      play_chooser_benchmark_get(&stats);
      play_chooser_benchmark_stop();
      assert(stats.peg_calls == 1 && stats.fallback_moves == 0);
      if (deal_idx == 0) {
        move_copy(&first_move, &move);
        scenarios[is_known] = stats.peg_final_scenarios;
        candidates[is_known] = stats.peg_final_candidates;
      } else {
        assert(compare_moves_without_equity(&first_move, &move, true) == -1);
        assert(stats.peg_final_scenarios == scenarios[is_known]);
        assert(stats.peg_final_candidates == candidates[is_known]);
      }
      play_chooser_destroy(play_chooser);
    }
  }
  // Each play is solved over fewer deals of the unseen tiles once two of them
  // are known.
  assert(scenarios[1] * candidates[0] < scenarios[0] * candidates[1]);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// An inference that runs out of its share of the move generations has only the
// leaves that come first in the alphabet: the chooser throws it away, as it
// does one that runs out of time.
static void test_sim_inference_out_of_movegens(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 best -r2 best -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0");
  Game *game = config_get_game(config);
  game_seed(game, 42);
  draw_starting_racks(game);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  // The first play that keeps three tiles. Every leave of so few costs a move
  // generation.
  MoveList *move_list = move_list_create(1);
  Game *game_before_move = game_duplicate(game);
  Move previous_move;
  do {
    assert(!game_over(game));
    game_copy(game_before_move, game);
    move_copy(&previous_move, get_top_equity_move(game, move_list));
    play_move(&previous_move, game, NULL);
  } while (move_get_type(&previous_move) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
           move_get_tiles_played(&previous_move) != (RACK_SIZE)-3);
  assert(game_get_real_bag_size(game) > 40);

  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .sim_plies = 2,
      .sim_max_candidates = 5,
      .win_pcts = win_pcts,
      .num_threads = 1,
      .sim_use_inference = true,
      .keep_analysis = true,
      .seed = 42,
  };
  infer_args_fill(&strategy.sim_inference_args, 0, int_to_equity(20), NULL,
                  NULL, 1, 0, 0, NULL, false, true, 0, 0, 0, NULL, NULL, NULL);
  strategy.sim_inference_args.temperature = int_to_equity(2);
  // The least budget it tries the inference on, which is not enough for all of
  // it, and one that is.
  uint64_t limit = 1000;
  for (int is_enough = 0; is_enough < 2;) {
    PlayChooser *play_chooser = play_chooser_create(&strategy);
    play_chooser_set_previous_move(play_chooser, game_before_move,
                                   &previous_move);
    MovegenBudget budget;
    movegen_budget_init(&budget, limit);
    (void)gen_set_movegen_budget(&budget);
    Move move;
    play_chooser_choose_move(play_chooser, game, &move, error_stack);
    (void)gen_set_movegen_budget(NULL);
    assert(error_stack_is_empty(error_stack));
    const PlayChooserReport *report = play_chooser_get_report(play_chooser);
    if (report->inference_skipped) {
      limit += 250;
      assert(limit < 20000);
    } else {
      assert(report->inferred == is_enough);
      assert(report->inference_stopped == !is_enough);
      // It simulates either way, and reports only an inference it drew from.
      const PlayChooserAnalysis analysis =
          play_chooser_get_analysis(play_chooser);
      assert(analysis.sim_results != NULL);
      assert((analysis.inference_results != NULL) == is_enough);
      limit = 100000;
      is_enough++;
    }
    play_chooser_destroy(play_chooser);
  }
  game_destroy(game_before_move);
  move_list_destroy(move_list);
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// An inference expected to take more of the move than its share is skipped, and
// one that turns out to is stopped and thrown away. The sim then goes without.
static void test_sim_inference_limit(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1");
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 "
              "AEINRST/DEGUUVW 0/0 0 -lex CSW21;");
  Game *game = config_get_game(config);
  game_seed(game, 42);
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  Move short_play;
  Move exchange;
  MoveList *move_list = move_list_create(1);
  Game *game_before_move = game_duplicate(game);
  move_copy(&short_play, get_top_equity_move(game, move_list));
  move_copy(&exchange, &short_play);
  move_set_type(&exchange, GAME_EVENT_EXCHANGE);
  // A play that kept more tiles takes longer, an exchange longest, and any less
  // with fewer tiles in the bag.
  Move long_play;
  move_copy(&long_play, &short_play);
  move_set_tiles_played(&long_play, 6);
  move_set_tiles_played(&short_play, 2);
  double previous_seconds = 0.0;
  for (int bag_letters = 0; bag_letters <= 90; bag_letters += 10) {
    const double seconds =
        play_chooser_predict_inference_seconds(&short_play, bag_letters, 1);
    assert(seconds >= previous_seconds);
    assert(seconds >=
           play_chooser_predict_inference_seconds(&long_play, bag_letters, 1));
    const double exchange_seconds =
        play_chooser_predict_inference_seconds(&exchange, bag_letters, 1);
    assert(exchange_seconds > seconds);
    assert(play_chooser_predict_inference_seconds(&exchange, bag_letters, 4) *
               4 ==
           exchange_seconds);
    previous_seconds = seconds;
  }
  move_copy(&short_play, get_top_equity_move(game, move_list));
  play_move(&short_play, game, NULL);

  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .sim_plies = 2,
      .sim_max_candidates = 5,
      .fixed_seconds_per_move = 0.2,
      .win_pcts = win_pcts,
      .num_threads = 1,
      .sim_use_inference = true,
      .sim_inference_carry = true,
      .seed = 42,
  };
  infer_args_fill(&strategy.sim_inference_args, 0, int_to_equity(20), NULL,
                  NULL, 1, 0, 0, NULL, false, true, 0, 0, 0, NULL, NULL, NULL);
  strategy.sim_inference_args.temperature = int_to_equity(2);
  const double predicted = play_chooser_predict_inference_seconds(
      &short_play, game_get_real_bag_size(game), 1);
  // Its share too small for the prediction; large enough; and no limit.
  const double shares[] = {predicted / 0.2 * 0.5, 1.0, INFINITY};
  for (int share_idx = 0; share_idx < 3; share_idx++) {
    strategy.sim_inference_share = shares[share_idx];
    PlayChooser *play_chooser = play_chooser_create(&strategy);
    play_chooser_benchmark_reset();
    play_chooser_set_previous_move(play_chooser, game_before_move, &short_play);
    Move move;
    play_chooser_choose_move(play_chooser, game, &move, error_stack);
    assert(error_stack_is_empty(error_stack));
    PlayChooserBenchmarkStats stats;
    play_chooser_benchmark_get(&stats);
    play_chooser_benchmark_stop();
    assert(stats.sim_calls == 1);
    assert(stats.sim_inferences == (share_idx == 0 ? 0 : 1));
    play_chooser_destroy(play_chooser);
  }

  // On auto a move of 1 thread-second does not infer, and a shorter one does.
  assert(play_chooser_inference_helps(0.49));
  assert(!play_chooser_inference_helps(0.5));
  assert(!play_chooser_inference_helps(1.99));
  assert(play_chooser_inference_helps(2.0));
  assert(play_chooser_inference_helps(INFINITY));
  static const struct {
    double seconds;
    bool is_auto;
    uint64_t inferences;
  } auto_cases[] = {{0.2, true, 1}, {1.0, true, 0}, {1.0, false, 1}};
  strategy.sim_inference_share = 1.0;
  for (int case_idx = 0; case_idx < 3; case_idx++) {
    strategy.fixed_seconds_per_move = auto_cases[case_idx].seconds;
    strategy.sim_inference_auto = auto_cases[case_idx].is_auto;
    PlayChooser *play_chooser = play_chooser_create(&strategy);
    play_chooser_benchmark_reset();
    play_chooser_set_previous_move(play_chooser, game_before_move, &short_play);
    Move move;
    play_chooser_choose_move(play_chooser, game, &move, error_stack);
    assert(error_stack_is_empty(error_stack));
    PlayChooserBenchmarkStats stats;
    play_chooser_benchmark_get(&stats);
    play_chooser_benchmark_stop();
    assert(stats.sim_calls == 1);
    assert(stats.sim_inferences == auto_cases[case_idx].inferences);
    play_chooser_destroy(play_chooser);
  }

  // A wrong prediction: this inference stops as soon as it starts.
  InferenceArgs args = strategy.sim_inference_args;
  Rack target_played_tiles;
  Rack target_known_rack;
  Rack nontarget_known_rack;
  const int ld_size = ld_get_size(game_get_ld(game));
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(&short_play);
       tile_idx++) {
    const MachineLetter ml = move_get_tile(&short_play, tile_idx);
    if (ml != PLAYED_THROUGH_MARKER) {
      rack_add_letter(&target_played_tiles,
                      get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml);
    }
  }
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  infer_args_fill(&args, 0, int_to_equity(20), NULL, game_before_move, 2, 0, 0,
                  thread_control, false, true, 0, move_get_score(&short_play),
                  0, &target_played_tiles, &target_known_rack,
                  &nontarget_known_rack);
  args.temperature = int_to_equity(2);
  InferenceResults *results = inference_results_create(NULL);
  InferenceCtx *ctx = NULL;
  args.time_limit_seconds = 1e-9;
  infer(&args, &ctx, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(inference_results_get_interrupted(results));
  // The same context then infers in full.
  args.time_limit_seconds = 0;
  infer(&args, &ctx, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(!inference_results_get_interrupted(results));
  inference_ctx_destroy(ctx);
  inference_results_destroy(results);
  thread_control_destroy(thread_control);
  game_destroy(game_before_move);
  move_list_destroy(move_list);
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The choose command chooses as a play chooser does in autoplay: by its own
// settings, with each kind of search's seconds, or on a clock.
static void test_choose_command(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -s1 equity -s2 equity -r1 all -r2 all -threads 1 "
      "-rlamc true -lamc true -sinfer false -numplays 3 -pcbelief false");
  // A sim and a pre-endgame.
  const char *const positions[] = {
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AEINRST/ 0/0 0 "
      "-lex CSW24;",
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24;",
  };
  const play_chooser_eval_t evals[] = {PLAY_CHOOSER_EVAL_SIM,
                                       PLAY_CHOOSER_EVAL_PEG};
  const double seconds[] = {0.4, 0.5};
  for (int position_idx = 0; position_idx < 2; position_idx++) {
    load_and_exec_config_or_die(config, positions[position_idx]);
    load_and_exec_config_or_die(config, "choose 0.4,0.5,0.3");
    assert(config_get_chosen_move(config) != NULL);
    assert(within_epsilon(config_get_chosen_move_seconds(config),
                          seconds[position_idx]));
    const PlayChooserReport *report = config_get_choose_report(config);
    assert(report->eval == evals[position_idx]);
    // The analysis settings' RLAMC and number of plays do not count.
    assert(!report->used_rlamc);
    assert(position_idx > 0 || report->sim_plays > 3);
  }
  load_and_exec_config_or_die(config, positions[0]);
  load_and_exec_config_or_die(config, "set -pcrlamc true");
  load_and_exec_config_or_die(config, "choose 0.4");
  assert(config_get_choose_report(config)->used_rlamc);
  load_and_exec_config_or_die(config, "set -pcrlamc auto");

  // An increment gives a move more of the same clock.
  load_and_exec_config_or_die(config, "choose 0 0 5");
  const double without_increment = config_get_chosen_move_seconds(config);
  load_and_exec_config_or_die(config, "choose 0 0 5 1");
  assert(without_increment > 0.0 &&
         config_get_chosen_move_seconds(config) > without_increment + 0.5);

  assert_config_exec_status(
      config, "choose 1,2",
      ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES);
  assert_config_exec_status(config, "choose 1,x,2",
                            ERROR_STATUS_STRING_TO_DOUBLE_CONVERSION_FAILED);
  config_destroy(config);
}

// At the same position with the same time, choose decides as the play chooser
// of an autoplay game does: the search, its size and what it runs with. Their
// plays can differ, since how far a search gets in that time does.
static void test_choose_decides_as_autoplay(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-threads 1 -pcbelief false");
  // A sim with a full bag, one with LAMC with 7 tiles in it, and a pre-endgame
  // with 1, which nests.
  const char *const positions[] = {
      "cgp 15/15/15/15/15/15/15/7FOLD4/15/15/15/15/15/15/15 AEINRST/ 0/14 0 "
      "-lex CSW24;",
      "cgp 11BUND/10OI2R/8JOMON1O/8U1ET2V/8RAGA2E/8ALA4/9I2G2/2Q3ZA1ADVECT/"
      "2u2KAMIS2L2/1AALIIS2EW1IT1/UNION4DE1DO1/P1C7F1iN1/P1H7T1TI1/E11YEW/"
      "R12RE EEIRSSU/ 371/255 0 -lex CSW24;",
      "cgp 3V3W6L/1BEATY1U5GI/2XU3S4FEN/3TA2H4LOY/2GEN1DUCAT1AD1/"
      "2O1I1I2WRITE1/2V1M1ZOAEA4/3JAGER2DRILL/2BOtONE5O1/1FERER7Q1/4S8U1/"
      "12NaM/12ATE/13ST/14H ACEINOP/DEIINOS 361/397 0 -lex CSW24;",
  };
  for (int choice_idx = 0; choice_idx < COMPARED_CHOICES; choice_idx++) {
    load_and_exec_config_or_die(config, positions[choice_idx / 2]);
    // With a limit of its own, then on a clock.
    const bool on_clock = choice_idx % 2 == 1;
    load_and_exec_config_or_die(config,
                                on_clock ? "choose 0 50 60" : "choose 2.5");
    const PlayChooserReport chosen = *config_get_choose_report(config);

    Game *game = config_get_game(config);
    PlayChooserStrategy strategy = strategy_with_options(
        config, "-pcbelief false", game_get_player_on_turn_index(game));
    strategy.num_threads = 1;
    strategy.win_pcts = config_get_win_pcts(config);
    GameTimer game_timer;
    game_timer_reset(&game_timer, 10.0);
    if (on_clock) {
      strategy.game_timer = &game_timer;
    } else {
      strategy.fixed_seconds_per_move = 2.5;
    }
    Move move;
    const PlayChooserReport played =
        choose_and_report(&strategy, game, 0, &move, NULL);
    assert(chosen.eval == played.eval && !chosen.fell_back &&
           !played.fell_back);
    // The clock runs a little before either budgets from it.
    assert(fabs(chosen.planned_seconds - played.planned_seconds) < 0.1);
    assert(chosen.sim_plays == played.sim_plays &&
           chosen.sim_plies == played.sim_plies);
    assert(chosen.used_lamc == played.used_lamc &&
           chosen.used_rlamc == played.used_rlamc);
    assert(chosen.peg_nested == played.peg_nested);
  }
  config_destroy(config);
}

void test_play_chooser(void) {
  test_game_timer();
  test_play_chooser_clock_budget();
  test_clock_rules();
  test_sim_size_scales_with_budget();
  test_sim_plan_shares_the_slice();
  test_movegen_budget_share();
  test_sim_uses_size_of_budget();
  test_sim_census_setting();
  test_own_settings();
  test_report_of_sims();
  test_sims_by_clock_rules();
  test_report_of_pre_endgames();
  test_pre_endgame_nests_on_auto();
  test_pre_endgame_runs_on();
  test_endgame_best_play_changed();
  test_peg_all_plays_where_none_leaves_few();
  test_play_chooser_fixed_short_budget();
  test_sim_inference();
  test_sim_census_rollout();
  test_choose_command();
  test_choose_decides_as_autoplay();
  test_infer_without_choosing();
  test_sim_inference_from_cube();
  test_sim_inference_limit();
  test_sim_inference_out_of_movegens();
  test_peg_by_real_bag();
  test_peg_knows_only_returned_tiles();
  test_starved_sim_plays_top_static_candidate();
  test_keep_phony_for_triple_triple();
  test_challenge_off_blocks_bingo();
  test_endgame_keep_phony_for_only_q_play();
  test_endgame_challenge_off_phony();
  test_endgame_keep_phony_to_deny_better_replay();
  test_endgame_initial_window();
  test_report_of_endgames();
  test_peg_challenge_decision();
  test_challenge_stage_combinations();
}
