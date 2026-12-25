#include "bai_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/def/bai_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bai_result.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/bai.h"
#include "../src/impl/bai_logger.h"
#include "../src/impl/random_variable.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include <assert.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  NUM_UNIQUE_MEANS = 10000,
  // How long a test waits on a thread before calling it hung. The work takes
  // seconds, but the sanitizer builds and Wine run it many times slower, so
  // this catches a hang, never a slow machine.
  HANG_TIMEOUT_SECONDS = 600,
  // test_bai_paired_z: three arms, two with more common ordinals than the
  // paired statistics keep and one with fewer.
  PAIRED_TEST_ARMS = 3,
  PAIRED_TEST_LONG = BAI_PAIRED_MAX_ORDINALS + 100,
  PAIRED_TEST_SHORT = 600,
  // test_bai_paired_z_correlated: two arms sharing nearly all their luck,
  // with more samples each than the paired statistics keep, and the seeds it
  // searches for data that makes a mixed estimate negative.
  PAIRED_CORRELATED_SAMPLES = BAI_PAIRED_MAX_ORDINALS + 608,
  PAIRED_CORRELATED_MAX_SEEDS = 64,
};

static const int sampling_rules[3] = {
    BAI_SAMPLING_RULE_ROUND_ROBIN,
    BAI_SAMPLING_RULE_TOP_TWO_IDS,
};

static const int num_sampling_rules = sizeof(sampling_rules) / sizeof(int);

static const int strategies[][3] = {
    {BAI_SAMPLING_RULE_TOP_TWO_IDS, BAI_THRESHOLD_GK16},
};
static const int num_strategies_entries =
    sizeof(strategies) / sizeof(strategies[0]);

void bai_wrapper(BAIOptions *bai_options, RandomVariables *rvs,
                 ThreadControl *thread_control, BAILogger *bai_logger,
                 BAIResult *bai_result) {
  bai_options->parent_worker_thread_index = 0;
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  bai(bai_options, rvs, thread_control, bai_logger, bai_result);
}

void test_bai_top_two(int num_threads) {
  // The winning arm's spread is kept small so that the initial phase shows it
  // to be the best.
  const double means_and_vars[] = {0.1, 1, 0.9, 0.05};
  const int num_rvs = (sizeof(means_and_vars)) / (sizeof(double) * 2);
  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = num_rvs,
      .means_and_vars = means_and_vars,
      .seed = 10,
  };
  RandomVariables *rvs = rvs_create(&rv_args);

  BAIOptions bai_options = {
      .sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS,
      .threshold = BAI_THRESHOLD_GK16,
      .delta = 0.05,
      .sample_minimum = 50,
      .sample_limit = 200,
      .time_limit_seconds = 0,
      .num_threads = num_threads,
  };

  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  bai_wrapper(&bai_options, rvs, thread_control, NULL, bai_result);
  assert(bai_result_get_status(bai_result) == BAI_RESULT_STATUS_THRESHOLD);
  assert(bai_result_get_best_arm(bai_result) == 1);
  thread_control_destroy(thread_control);
  bai_result_destroy(bai_result);
  rvs_destroy(rvs);
}

void test_bai_sample_limit(int num_threads) {
  const double means_and_vars[] = {0.1, 1, 0.5, 1, 0.2, 1};
  const uint64_t num_rvs = (sizeof(means_and_vars)) / (sizeof(double) * 2);
  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = num_rvs,
      .means_and_vars = means_and_vars,
      .seed = 10,
  };
  RandomVariables *rvs = rvs_create(&rv_args);

  BAIOptions bai_options = {
      .threshold = BAI_THRESHOLD_NONE,
      .delta = 0.05,
      .sample_minimum = 37,
      .sample_limit = 200,
      .time_limit_seconds = 0,
      .num_threads = num_threads,
  };
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  for (int i = 0; i < num_sampling_rules; i++) {
    bai_options.sampling_rule = sampling_rules[i];
    rvs_reset(rvs, &rv_args);
    bai_wrapper(&bai_options, rvs, thread_control, NULL, bai_result);
    assert(bai_result_get_status(bai_result) == BAI_RESULT_STATUS_SAMPLE_LIMIT);
    assert(bai_result_get_best_arm(bai_result) == 1);
    uint64_t expected_num_samples = bai_options.sample_limit;
    if (expected_num_samples < num_rvs * bai_options.sample_minimum) {
      expected_num_samples = num_rvs * bai_options.sample_minimum;
    }
    assert(rvs_get_total_samples(rvs) == expected_num_samples);
    assert(bai_result_get_num_samples(bai_result) == expected_num_samples);
  }
  thread_control_destroy(thread_control);
  // The timer should stop once the BAI has finished.
  const double bai_time_elapsed = bai_result_get_elapsed_seconds(bai_result);
  ctime_nap(0.2);
  assert(bai_time_elapsed == bai_result_get_elapsed_seconds(bai_result));
  bai_result_destroy(bai_result);
  rvs_destroy(rvs);
}

void test_bai_certain_result_helper(int num_threads,
                                    const double *means_and_vars,
                                    const uint64_t num_rvs) {
  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = num_rvs,
      .means_and_vars = means_and_vars,
      .seed = 10,
  };
  RandomVariables *rvs = rvs_create(&rv_args);

  BAIOptions bai_options = {
      .threshold = BAI_THRESHOLD_NONE,
      .delta = 0.05,
      .sample_minimum = 37,
      .sample_limit = 2000,
      .time_limit_seconds = 0,
      .num_threads = num_threads,
      .prune_options = {.certain_margin = 0.1},
  };
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  for (int i = 0; i < num_sampling_rules; i++) {
    bai_options.sampling_rule = sampling_rules[i];
    rvs_reset(rvs, &rv_args);
    bai_wrapper(&bai_options, rvs, thread_control, NULL, bai_result);
    assert(bai_result_get_status(bai_result) ==
           BAI_RESULT_STATUS_WIN_PCT_CUTOFF);
    assert(bai_result_get_best_arm(bai_result) == 1);
    // The result is certain as soon as the initial phase has folded, so the
    // results hold exactly the initial phase. With several threads,
    // later rounds may already be in flight when that fold runs; they are
    // computed but discarded, so only the committed count is exact.
    const uint64_t expected_num_samples = num_rvs * bai_options.sample_minimum;
    assert(bai_result_get_num_samples(bai_result) == expected_num_samples);
    assert(rvs_get_total_samples(rvs) >= expected_num_samples);
    if (num_threads == 1) {
      assert(rvs_get_total_samples(rvs) == expected_num_samples);
    }
  }
  thread_control_destroy(thread_control);
  // The timer should stop once the BAI has finished.
  const double bai_time_elapsed = bai_result_get_elapsed_seconds(bai_result);
  ctime_nap(0.2);
  assert(bai_time_elapsed == bai_result_get_elapsed_seconds(bai_result));
  bai_result_destroy(bai_result);
  rvs_destroy(rvs);
}

void test_bai_certain_result(int num_threads) {
  const double means_and_vars1[] = {0.2, 1, 1, 0.001, 0.3, 1};
  const uint64_t num_rvs1 = (sizeof(means_and_vars1)) / (sizeof(double) * 2);
  test_bai_certain_result_helper(num_threads, means_and_vars1, num_rvs1);

  const double means_and_vars2[] = {
      0, 0.0000001, 0.00001, 0.000001, 0, 0.0000001,
  };
  const uint64_t num_rvs2 = (sizeof(means_and_vars2)) / (sizeof(double) * 2);
  test_bai_certain_result_helper(num_threads, means_and_vars2, num_rvs2);
}

enum {
  BAI_SIM_TABLE_SAMPLES = 6000,
  BAI_SIM_TABLE_RUNS = 200,
  // Enough that BAI_SIM_TABLE_SAMPLES would not show each of them to win.
  BAI_MANY_WINNING_ARMS = 15,
  // For test_bai_similar_arms_that_differ_later.
  BAI_LATE_ARMS = 2,
  // For test_bai_paired_z_equal_samples.
  BAI_EQUAL_SAMPLES = BAI_MIN_PROVEN_SAMPLES - 1,
  // For test_bai_paired_z_rare_difference.
  BAI_RARE_SAMPLES = 200,
  BAI_RARE_INTERVAL = 100,
  BAI_LATE_SAME = 100,
  BAI_LATE_SAMPLES = 500,
};

static double test_uniform_draw(XoshiroPRNG *prng) {
  return (double)prng_next(prng) / (double)UINT64_MAX;
}

// Runs bai() on arms that win with the given probabilities, sharing most of
// their luck as a sim's plays do, from one sample an arm. Counts the runs that
// ended with each status, and those that ended early on an arm other than the
// first.
typedef struct SimTable {
  const double *win_probs;
  int num_arms;
  // How much of an arm's luck is the same as the others'.
  double shared_luck;
  bool arms_are_similar;
  // The spread's weight against 1 for the win%, and each arm's spread as a
  // value in [0, 1], which varies by up to spread_noise either way. NULL for
  // samples that are only won or lost.
  double spread_weight;
  const double *spreads;
  double spread_noise;
  BAIPruneOptions prune_options;
} SimTable;

typedef struct SimTableCounts {
  int num_certain;
  int num_threshold;
  int num_wrong_threshold;
} SimTableCounts;

static SimTableCounts run_sim_tables(const SimTable *table) {
  const int num_arms = table->num_arms;
  double *samples =
      malloc_or_die(sizeof(double) * num_arms * BAI_SIM_TABLE_SAMPLES);
  XoshiroPRNG *prng = prng_create(7);
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  SimTableCounts counts = {0};
  for (int run_idx = 0; run_idx < BAI_SIM_TABLE_RUNS; run_idx++) {
    for (int sample_idx = 0; sample_idx < BAI_SIM_TABLE_SAMPLES; sample_idx++) {
      const double shared_luck = test_uniform_draw(prng);
      for (int arm_idx = 0; arm_idx < num_arms; arm_idx++) {
        const double luck = test_uniform_draw(prng) < table->shared_luck
                                ? shared_luck
                                : test_uniform_draw(prng);
        double sample = luck < table->win_probs[arm_idx] ? 1.0 : 0.0;
        if (table->spreads != NULL) {
          const double spread =
              table->spreads[arm_idx] +
              table->spread_noise * (2.0 * test_uniform_draw(prng) - 1.0);
          sample = (sample + table->spread_weight * spread) /
                   (1.0 + table->spread_weight);
        }
        samples[arm_idx * BAI_SIM_TABLE_SAMPLES + sample_idx] = sample;
      }
    }
    const RandomVariablesArgs rv_args = {
        .type = RANDOM_VARIABLES_TABLE,
        .num_rvs = (uint64_t)num_arms,
        .samples = samples,
        .num_samples = BAI_SIM_TABLE_SAMPLES,
        .table_is_sim = true,
        .table_spread_weight = table->spread_weight,
        .table_arms_are_similar = table->arms_are_similar,
    };
    RandomVariables *rvs = rvs_create(&rv_args);
    BAIOptions bai_options = {
        .sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS,
        .threshold = BAI_THRESHOLD_GK16,
        .delta = 0.01,
        .sample_minimum = 1,
        .sample_limit = BAI_SIM_TABLE_SAMPLES,
        .num_threads = 1,
        .prune_options = table->prune_options,
    };
    bai_wrapper(&bai_options, rvs, thread_control, NULL, bai_result);
    const bai_result_status_t status = bai_result_get_status(bai_result);
    if (status == BAI_RESULT_STATUS_WIN_PCT_CUTOFF) {
      counts.num_certain++;
    } else if (status == BAI_RESULT_STATUS_THRESHOLD) {
      counts.num_threshold++;
      if (bai_result_get_best_arm(bai_result) != 0) {
        counts.num_wrong_threshold++;
      }
    }
    rvs_destroy(rvs);
  }
  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
  prng_destroy(prng);
  free(samples);
  return counts;
}

// With one sample a play to start from, a sim must not take a play that has
// won all it has for a certain winner, nor rule out a better one, however near
// 100% they are.
static void test_bai_near_certain_wins(void) {
  // The first play is the best by one to ten points of win%.
  const double win_probs[][3] = {
      {0.55, 0.45, 0.45},  {0.90, 0.85, 0.80}, {0.98, 0.95, 0.95},
      {0.995, 0.98, 0.97}, {0.05, 0.02, 0.01},
  };
  const int num_cases = sizeof(win_probs) / sizeof(win_probs[0]);
  for (int case_idx = 0; case_idx < num_cases; case_idx++) {
    const SimTable table = {.win_probs = win_probs[case_idx],
                            .num_arms = 3,
                            .shared_luck = 0.8,
                            .prune_options = bai_prune_options_default()};
    const SimTableCounts counts = run_sim_tables(&table);
    // None of these is within the margin of 0% or 100%, except that 0.995 is
    // on the edge of it.
    assert(counts.num_certain <= BAI_SIM_TABLE_RUNS / 50);
    // The threshold allows one wrong result in a hundred.
    assert(counts.num_wrong_threshold <= BAI_SIM_TABLE_RUNS / 50);
    // The plays differ by enough to be told apart in the samples there are.
    assert(counts.num_threshold > BAI_SIM_TABLE_RUNS / 2);
  }
  // Plays that always win, or always lose, end the sim with samples to spare.
  const double all_win[] = {1.0, 1.0, 0.9};
  const double all_lose[] = {0.0, 0.0, 0.0};
  SimTable table = {.win_probs = all_win,
                    .num_arms = 3,
                    .shared_luck = 0.8,
                    .prune_options = bai_prune_options_default()};
  assert(run_sim_tables(&table).num_certain == BAI_SIM_TABLE_RUNS);
  table.win_probs = all_lose;
  assert(run_sim_tables(&table).num_certain == BAI_SIM_TABLE_RUNS);
  // However many plays always win, only the best has to be shown to.
  double many_win[BAI_MANY_WINNING_ARMS];
  for (int arm_idx = 0; arm_idx < BAI_MANY_WINNING_ARMS; arm_idx++) {
    many_win[arm_idx] = 1.0;
  }
  table.win_probs = many_win;
  table.num_arms = BAI_MANY_WINNING_ARMS;
  assert(run_sim_tables(&table).num_certain == BAI_SIM_TABLE_RUNS);
  // The first play loses by more but wins now and then, which is worth more. It
  // is not ruled out on its spread before it has had the time to.
  const double rare_wins[] = {0.02, 0.0};
  const double spreads[] = {0.10, 0.12};
  table.win_probs = rare_wins;
  table.num_arms = 2;
  table.spread_weight = 0.5;
  table.spreads = spreads;
  table.spread_noise = 0.03;
  const SimTableCounts rare_win_counts = run_sim_tables(&table);
  assert(rare_win_counts.num_wrong_threshold <= BAI_SIM_TABLE_RUNS / 50);
  table.spread_weight = 0.0;
  table.spreads = NULL;
  // A margin of 0 never ends it.
  table.win_probs = all_win;
  table.num_arms = 2;
  table.prune_options.certain_margin = 0.0;
  assert(run_sim_tables(&table).num_certain == 0);
}

// A similar arm is ruled out only when it is close to the best, or worse.
static void test_bai_similar_arms(void) {
  // The better of two similar arms is found if it is better by more than the
  // margin, whichever led when the test began.
  const double different[] = {0.55, 0.52};
  SimTable table = {.win_probs = different,
                    .num_arms = 2,
                    .shared_luck = 0.95,
                    .arms_are_similar = true,
                    .prune_options = bai_prune_options_default()};
  SimTableCounts counts = run_sim_tables(&table);
  assert(counts.num_threshold > BAI_SIM_TABLE_RUNS / 2);
  assert(counts.num_wrong_threshold <= BAI_SIM_TABLE_RUNS / 50);

  // Arms that are nearly the same are not told apart, but the sim ends.
  const double close[] = {0.55, 0.549};
  table.win_probs = close;
  table.shared_luck = 0.999;
  table.prune_options.similar_margin = 0.01;
  counts = run_sim_tables(&table);
  assert(counts.num_threshold > BAI_SIM_TABLE_RUNS / 2);

  // They are if every sample is the same, even with no margin.
  const double identical[] = {0.55, 0.55};
  table.win_probs = identical;
  table.shared_luck = 1.0;
  table.prune_options.similar_margin = 0.0;
  assert(run_sim_tables(&table).num_threshold == BAI_SIM_TABLE_RUNS);

  // That takes the arms being similar. Otherwise they are told apart only by
  // the one wrong result in a hundred that the threshold allows, when one arm
  // has more samples than the other.
  table.arms_are_similar = false;
  assert(run_sim_tables(&table).num_threshold <= BAI_SIM_TABLE_RUNS / 50);

  // Or a margin that goes for all arms. It takes one that is not better by
  // more.
  table.prune_options.margin_for_all = true;
  assert(run_sim_tables(&table).num_threshold == BAI_SIM_TABLE_RUNS);
  table.win_probs = close;
  table.shared_luck = 0.999;
  table.prune_options.similar_margin = 0.01;
  counts = run_sim_tables(&table);
  assert(counts.num_threshold > BAI_SIM_TABLE_RUNS / 2);
  table.win_probs = different;
  table.shared_luck = 0.95;
  counts = run_sim_tables(&table);
  assert(counts.num_wrong_threshold <= BAI_SIM_TABLE_RUNS / 50);
}

// Two similar arms whose samples begin to differ only after enough of them to
// rule one out: that takes all they share to be the same.
static void test_bai_similar_arms_that_differ_later(void) {
  double samples[BAI_LATE_ARMS * BAI_LATE_SAMPLES];
  for (int arm_idx = 0; arm_idx < BAI_LATE_ARMS; arm_idx++) {
    for (int sample_idx = 0; sample_idx < BAI_LATE_SAMPLES; sample_idx++) {
      samples[arm_idx * BAI_LATE_SAMPLES + sample_idx] =
          sample_idx >= BAI_LATE_SAME && sample_idx % 10 == arm_idx ? 0.0 : 1.0;
    }
  }
  const RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_TABLE,
      .num_rvs = BAI_LATE_ARMS,
      .samples = samples,
      .num_samples = BAI_LATE_SAMPLES,
      .table_is_sim = true,
      .table_arms_are_similar = true,
  };
  RandomVariables *rvs = rvs_create(&rv_args);
  BAIOptions bai_options = {
      .sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS,
      .threshold = BAI_THRESHOLD_GK16,
      .delta = 0.01,
      .sample_minimum = BAI_LATE_SAMPLES / 2,
      .sample_limit = (uint64_t)BAI_LATE_ARMS * BAI_LATE_SAMPLES,
      .num_threads = 1,
      .prune_options = {.similar_samples = BAI_LATE_SAME},
  };
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  bai_wrapper(&bai_options, rvs, thread_control, NULL, bai_result);
  assert(bai_result_get_status(bai_result) == BAI_RESULT_STATUS_SAMPLE_LIMIT);
  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
  rvs_destroy(rvs);
}

typedef struct BAITestArgs {
  BAIOptions *options;
  RandomVariables *rvs;
  ThreadControl *thread_control;
  BAIResult *result;
  cpthread_mutex_t *mutex;
  cpthread_cond_t *cond;
  int *done;
} BAITestArgs;

void *bai_thread_func(void *arg) {
  BAITestArgs *args = (BAITestArgs *)arg;
  bai_wrapper(args->options, args->rvs, args->thread_control, NULL,
              args->result);

  cpthread_mutex_lock(args->mutex);
  *(args->done) = 1;
  cpthread_cond_signal(args->cond);
  cpthread_mutex_unlock(args->mutex);

  return NULL;
}

void test_bai_time_limit(int num_threads) {
  const double means_and_vars[] = {0.1, 1, 0.5, 1, 0.2, 1};
  const int num_rvs = (sizeof(means_and_vars)) / (sizeof(double) * 2);
  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = num_rvs,
      .means_and_vars = means_and_vars,
      .seed = 10,
  };
  RandomVariables *rvs = rvs_create(&rv_args);

  BAIOptions bai_options = {
      .sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS,
      .threshold = BAI_THRESHOLD_NONE,
      .delta = 0.01,
      .sample_minimum = 50,
      .sample_limit = 100000000,
      .time_limit_seconds = 2,
      .num_threads = num_threads,
  };

  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  int done = 0;

  cpthread_mutex_t mutex;
  cpthread_mutex_init(&mutex);
  cpthread_cond_t cond;
  cpthread_cond_init(&cond);

  BAITestArgs args = {.options = &bai_options,
                      .rvs = rvs,
                      .thread_control = thread_control,
                      .result = bai_result,
                      .mutex = &mutex,
                      .cond = &cond,
                      .done = &done};

  cpthread_t thread;
  cpthread_create(&thread, bai_thread_func, &args);
  cpthread_cond_timedwait_loop(&cond, &mutex, HANG_TIMEOUT_SECONDS, &done);
  cpthread_join(thread);

  assert(bai_result_get_status(bai_result) == BAI_RESULT_STATUS_TIMEOUT);

  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
  rvs_destroy(rvs);
}

// Runs bai() on two arms whose means are gap apart, with the given time limit
// and overrun. Returns the seconds it took.
static double run_overrun(const double gap, const double time_limit_seconds,
                          const BAIOverrunOptions *overrun,
                          const int num_threads, BAIResult *bai_result) {
  const double means_and_vars[] = {0.4 + gap, 0.01, 0.4, 0.01};
  const RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = 2,
      .means_and_vars = means_and_vars,
      .seed = 10,
  };
  RandomVariables *rvs = rvs_create(&rv_args);
  BAIOptions bai_options = {
      .sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS,
      .threshold = BAI_THRESHOLD_NONE,
      .delta = 1.0,
      .sample_minimum = 50,
      .sample_limit = UINT64_MAX / 2,
      .time_limit_seconds = time_limit_seconds,
      .overrun = *overrun,
      .num_threads = num_threads,
  };
  ThreadControl *thread_control = thread_control_create();
  bai_wrapper(&bai_options, rvs, thread_control, NULL, bai_result);
  thread_control_destroy(thread_control);
  rvs_destroy(rvs);
  assert(bai_result_get_status(bai_result) == BAI_RESULT_STATUS_TIMEOUT);
  return bai_result_get_elapsed_seconds(bai_result);
}

// A sim whose choice is hard at its time limit runs on until it is not, or to
// the end of the overrun.
static void test_bai_overrun(const int num_threads) {
  BAIResult *bai_result = bai_result_create();
  // Arms that are nearly the same stay hard to tell apart.
  BAIOverrunOptions overrun = {
      .seconds = 0.2, .hard_z = 1000.0, .delta = 1e-300, .margin = 0.0};
  assert(run_overrun(1e-4, 0.1, &overrun, num_threads, bai_result) >= 0.3);
  assert(bai_result_get_ran_past_limit(bai_result));
  // Any lead is enough.
  overrun.seconds = 60.0;
  overrun.hard_z = 0.0;
  assert(run_overrun(1e-4, 0.1, &overrun, num_threads, bai_result) < 30.0);
  assert(!bai_result_get_ran_past_limit(bai_result));
  // One arm is soon shown to be better, well before the limit or, when the
  // limit comes with the first samples, soon after it.
  overrun.hard_z = 1000.0;
  overrun.delta = 0.01;
  assert(run_overrun(0.2, 0.1, &overrun, num_threads, bai_result) < 30.0);
  assert(!bai_result_get_ran_past_limit(bai_result));
  assert(run_overrun(0.2, 1e-9, &overrun, num_threads, bai_result) < 30.0);
  assert(bai_result_get_ran_past_limit(bai_result));
  // Without an overrun, the limit holds for a hard choice.
  overrun.seconds = 0.0;
  overrun.delta = 1e-300;
  assert(run_overrun(1e-4, 0.1, &overrun, num_threads, bai_result) >= 0.1);
  assert(!bai_result_get_ran_past_limit(bai_result));
  bai_result_destroy(bai_result);
}

// A round-robin claim holds a batch of slots. Once the clock has run out, a
// worker stops after the slot it is on instead of running the rest of the
// batch past the deadline. Drives the scheduler single-threaded, so it does
// not depend on timing.
void test_bai_claim_stops_within_one_sample(void) {
  const double means_and_vars[] = {0.1, 1, 0.5, 1, 0.2, 1};
  const int num_rvs = (sizeof(means_and_vars)) / (sizeof(double) * 2);
  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = num_rvs,
      .means_and_vars = means_and_vars,
      .seed = 10,
  };
  RandomVariables *rvs = rvs_create(&rv_args);
  BAIOptions bai_options = {
      .sampling_rule = BAI_SAMPLING_RULE_ROUND_ROBIN,
      .threshold = BAI_THRESHOLD_NONE,
      .delta = 0.01,
      .sample_minimum = 50,
      .sample_limit = 1000,
      .num_threads = 1,
  };
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  bai_result_reset(bai_result, 0);
  BAISyncData *sync_data =
      bai_sync_data_create(bai_result, thread_control, num_rvs);
  sync_data->record_size = rvs_get_sample_record_size(rvs);
  BAISampleArgs sample_args =
      bai_sample_args_create(sync_data, rvs, &bai_options);
  bai_sync_data_start_schedule(&sample_args, bai_options.sample_minimum);
  const BAIWorkerArgs worker_args = {
      .sync_data = sync_data,
      .rvs = rvs,
      .bai_options = &bai_options,
      .thread_index = 0,
  };
  BAIWorkerSchedStats worker_stats;
  memset(&worker_stats, 0, sizeof(worker_stats));
  double sample_values[BAI_SCHEDULE_ROUND_ROBIN_CLAIM_BATCH];

  // With no time limit the whole claim is sampled.
  BAIClaim claim;
  bool claimed = bai_schedule_claim_while_locked(sync_data, &claim);
  assert(claimed);
  assert(claim.num_slots == BAI_SCHEDULE_ROUND_ROBIN_CLAIM_BATCH);
  bool abandoned = false;
  int num_sampled = bai_worker_sample_claim(&worker_stats, &worker_args, &claim,
                                            sample_values, &abandoned);
  assert(num_sampled == claim.num_slots);
  assert(!abandoned);

  // Once the clock has run out, only the slot already started is sampled.
  bai_result_reset(bai_result, 1e-9);
  ctime_nap(0.01);
  claimed = bai_schedule_claim_while_locked(sync_data, &claim);
  assert(claimed);
  assert(claim.num_slots == BAI_SCHEDULE_ROUND_ROBIN_CLAIM_BATCH);
  (void)claimed;
  num_sampled = bai_worker_sample_claim(&worker_stats, &worker_args, &claim,
                                        sample_values, &abandoned);
  assert(num_sampled == 1);
  assert(abandoned);
  (void)num_sampled;

  bai_sync_data_destroy(sync_data);
  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
  rvs_destroy(rvs);
}

void test_bai_interrupt(int num_threads) {
  const double means_and_vars[] = {0.1, 1, 0.5, 1, 0.2, 1, 0.25, 1};
  const int num_rvs = (sizeof(means_and_vars)) / (sizeof(double) * 2);
  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = num_rvs,
      .means_and_vars = means_and_vars,
      .seed = 10,
  };
  RandomVariables *rvs = rvs_create(&rv_args);

  BAIOptions bai_options = {
      .sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS,
      .threshold = BAI_THRESHOLD_NONE,
      .delta = 0.01,
      .sample_minimum = 50,
      .sample_limit = 100000000,
      .time_limit_seconds = 20,
      .num_threads = num_threads,
  };

  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  int done = 0;

  cpthread_mutex_t mutex;
  cpthread_mutex_init(&mutex);
  cpthread_cond_t cond;
  cpthread_cond_init(&cond);

  BAITestArgs args = {.options = &bai_options,
                      .rvs = rvs,
                      .thread_control = thread_control,
                      .result = bai_result,
                      .mutex = &mutex,
                      .cond = &cond,
                      .done = &done};

  cpthread_t thread;
  cpthread_create(&thread, bai_thread_func, &args);
  ctime_nap(2.0);
  thread_control_set_status(thread_control,
                            THREAD_CONTROL_STATUS_USER_INTERRUPT);
  cpthread_cond_timedwait_loop(&cond, &mutex, HANG_TIMEOUT_SECONDS, &done);
  cpthread_join(thread);

  assert(bai_result_get_status(bai_result) == BAI_RESULT_STATUS_USER_INTERRUPT);

  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
  rvs_destroy(rvs);
}

// A sim cut short by the clock or an interrupt folds every sample that has
// finished, even when no round is complete, and discards any that finish
// later. Drives the scheduler single-threaded, so it does not depend on
// timing.
void test_bai_abandon_folds_finished_samples(void) {
  const double means_and_vars[] = {0.1, 1, 0.5, 1, 0.2, 1};
  const int num_rvs = (sizeof(means_and_vars)) / (sizeof(double) * 2);
  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = num_rvs,
      .means_and_vars = means_and_vars,
      .seed = 10,
  };
  RandomVariables *rvs = rvs_create(&rv_args);
  BAIOptions bai_options = {
      .sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS,
      .threshold = BAI_THRESHOLD_NONE,
      .delta = 0.01,
      .sample_minimum = 50,
      .sample_limit = 1000,
      .num_threads = 1,
  };
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  bai_result_reset(bai_result, 0);
  BAISyncData *sync_data =
      bai_sync_data_create(bai_result, thread_control, num_rvs);
  sync_data->record_size = rvs_get_sample_record_size(rvs);
  BAISampleArgs sample_args =
      bai_sample_args_create(sync_data, rvs, &bai_options);
  bai_sync_data_start_schedule(&sample_args, bai_options.sample_minimum);

  // Claim a batch of the first round and finish only some of it; the rest
  // stays in flight, so the round is incomplete and nothing has folded.
  BAIClaim claim;
  const bool claimed = bai_schedule_claim_while_locked(sync_data, &claim);
  assert(claimed);
  (void)claimed;
  assert(claim.round_number == 0);
  assert(claim.num_slots > 3);
  const int num_finished = 3;
  const BAIRound *round = &sync_data->rounds[0];
  for (int slot = 0; slot < num_finished; slot++) {
    const double sample =
        rvs_sample_with_seed(rvs, (uint64_t)round->arm_indices[slot],
                             round->seeds[slot], 0, NULL, NULL);
    bai_schedule_complete_while_locked(&sample_args, 0, slot, sample);
  }
  assert(sync_data->num_total_samples_completed == 0);
  assert(sync_data->astar_index == -1);

  bai_abandon_rounds_while_locked(&sample_args);
  assert(sync_data->stopped);
  assert(sync_data->num_total_samples_completed == (uint64_t)num_finished);
  // The first round is round-robin, so each arm got one of the samples.
  for (int arm_index = 0; arm_index < num_rvs; arm_index++) {
    assert(sync_data->arm_data[arm_index].num_samples == 1);
  }
  assert(sync_data->astar_index >= 0 && sync_data->astar_index < num_rvs);

  // A sample finishing after the abandon is discarded, and a second abandon
  // changes nothing.
  bai_schedule_complete_while_locked(&sample_args, 0, num_finished, 0.5);
  bai_abandon_rounds_while_locked(&sample_args);
  assert(sync_data->num_total_samples_completed == (uint64_t)num_finished);

  bai_sync_data_destroy(sync_data);
  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
  rvs_destroy(rvs);
}

// A sample of arm_index at ordinal: a share of luck common to every arm at
// that ordinal, as a sim's shared seed gives, plus the arm's own noise.
static double paired_test_sample(const double *common_luck, XoshiroPRNG *prng,
                                 const int arm_index, const uint64_t ordinal) {
  const double own_noise = (double)prng_next(prng) / (double)UINT64_MAX;
  return 0.4 + 0.05 * arm_index + 0.3 * common_luck[ordinal] + 0.1 * own_noise;
}

// Folds arm_index's next sample as a round fold would: into the arm's
// accumulators, then into the paired statistics at its ordinal.
static void paired_test_fold(BAISyncData *sync_data, const int arm_index,
                             const double value, double *values_by_ordinal) {
  BAIArmDatum *arm_datum = &sync_data->arm_data[arm_index];
  const uint64_t ordinal = arm_datum->num_samples;
  values_by_ordinal[ordinal] = value;
  bai_accumulate_sample(arm_datum, value);
  bai_arm_datum_recompute_mean_and_var(arm_datum);
  bai_paired_record_while_locked(sync_data, arm_index, ordinal, value);
}

// The paired Z computed directly from the samples, for comparison.
static double paired_test_expected_z(const BAISyncData *sync_data,
                                     const double *const *values,
                                     const int astar_index,
                                     const int arm_index) {
  const BAIArmDatum *astar_datum = &sync_data->arm_data[astar_index];
  const BAIArmDatum *arm_datum = &sync_data->arm_data[arm_index];
  const uint64_t common = astar_datum->num_samples < arm_datum->num_samples
                              ? astar_datum->num_samples
                              : arm_datum->num_samples;
  const uint64_t num_pairs =
      common < BAI_PAIRED_MAX_ORDINALS ? common : BAI_PAIRED_MAX_ORDINALS;
  double astar_sum = 0.0;
  double arm_sum = 0.0;
  double astar_squares = 0.0;
  double arm_squares = 0.0;
  double cross_sum = 0.0;
  for (uint64_t ordinal = 0; ordinal < num_pairs; ordinal++) {
    const double astar_value = values[astar_index][ordinal];
    const double arm_value = values[arm_index][ordinal];
    astar_sum += astar_value;
    arm_sum += arm_value;
    astar_squares += astar_value * astar_value;
    arm_squares += arm_value * arm_value;
    cross_sum += astar_value * arm_value;
  }
  // Every moment comes from the same ordinals.
  const double pairs = (double)num_pairs;
  const double astar_mean = astar_sum / pairs;
  const double arm_mean = arm_sum / pairs;
  const double astar_var = astar_squares / pairs - astar_mean * astar_mean;
  const double arm_var = arm_squares / pairs - arm_mean * arm_mean;
  const double covariance = cross_sum / pairs - astar_mean * arm_mean;
  const double astar_n = (double)astar_datum->num_samples;
  const double arm_n = (double)arm_datum->num_samples;
  const double variance = astar_var / astar_n + arm_var / arm_n -
                          2.0 * covariance * (double)common / (astar_n * arm_n);
  const double gap = astar_datum->mean - arm_datum->mean;
  return gap * gap / (2.0 * variance);
}

// bai_paired_z against a direct computation, for arms whose samples share
// luck at each ordinal. Arm 1 commits all of its samples after the others,
// so its products are added when it commits second, and arms 0 and 2 have
// more common ordinals than the statistics keep.
void test_bai_paired_z(void) {
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  BAISyncData *sync_data =
      bai_sync_data_create(bai_result, thread_control, PAIRED_TEST_ARMS);
  bai_sync_data_enable_paired(sync_data);
  XoshiroPRNG *prng = prng_create(42);
  double *common_luck = malloc_or_die(sizeof(double) * PAIRED_TEST_LONG);
  for (int ordinal = 0; ordinal < PAIRED_TEST_LONG; ordinal++) {
    common_luck[ordinal] = (double)prng_next(prng) / (double)UINT64_MAX;
  }
  double *values[PAIRED_TEST_ARMS];
  for (int arm_index = 0; arm_index < PAIRED_TEST_ARMS; arm_index++) {
    values[arm_index] = malloc_or_die(sizeof(double) * PAIRED_TEST_LONG);
  }
  for (uint64_t ordinal = 0; ordinal < PAIRED_TEST_LONG; ordinal++) {
    for (int arm_index = 0; arm_index < PAIRED_TEST_ARMS; arm_index += 2) {
      paired_test_fold(
          sync_data, arm_index,
          paired_test_sample(common_luck, prng, arm_index, ordinal),
          values[arm_index]);
    }
  }
  for (uint64_t ordinal = 0; ordinal < PAIRED_TEST_SHORT; ordinal++) {
    paired_test_fold(sync_data, 1,
                     paired_test_sample(common_luck, prng, 1, ordinal),
                     values[1]);
  }
  const int pairs[][2] = {{2, 0}, {2, 1}, {1, 0}};
  for (int pair_idx = 0; pair_idx < 3; pair_idx++) {
    const int astar_index = pairs[pair_idx][0];
    const int arm_index = pairs[pair_idx][1];
    const double paired_z = bai_paired_z(sync_data, astar_index, arm_index);
    const double expected_z = paired_test_expected_z(
        sync_data, (const double *const *)values, astar_index, arm_index);
    assert(fabs(paired_z - expected_z) <= 1e-6 * expected_z);
    // The shared luck cancels from the difference, so the paired statistic
    // separates the arms more than the independent one does.
    const BAIArmDatum *astar_datum = &sync_data->arm_data[astar_index];
    const BAIArmDatum *arm_datum = &sync_data->arm_data[arm_index];
    assert(paired_z > 2.0 * bai_arm_z_with_counts(
                                astar_datum, (double)astar_datum->num_samples,
                                arm_datum, (double)arm_datum->num_samples));
    (void)paired_z;
    (void)expected_z;
  }
  for (int arm_index = 0; arm_index < PAIRED_TEST_ARMS; arm_index++) {
    free(values[arm_index]);
  }
  free(common_luck);
  prng_destroy(prng);
  bai_sync_data_destroy(sync_data);
  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
}

// Samples that are all equal have no variance, though the rounding of their
// sums can leave a trace of one. Two or three of them are never enough to rule
// an arm out.
static void test_bai_paired_z_equal_samples(void) {
  const double values[] = {0.0, 1.0 / 3.0, 0.5, 2.0 / 3.0, 0.1, 0.7, 1.0};
  const int num_values = sizeof(values) / sizeof(values[0]);
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  double folded[BAI_EQUAL_SAMPLES];
  for (int astar_idx = 0; astar_idx < num_values; astar_idx++) {
    for (int arm_idx = 0; arm_idx < num_values; arm_idx++) {
      for (int num_samples = 2; num_samples <= BAI_EQUAL_SAMPLES;
           num_samples++) {
        BAISyncData *sync_data =
            bai_sync_data_create(bai_result, thread_control, 2);
        bai_sync_data_enable_paired(sync_data);
        sync_data->unit_samples = true;
        for (int sample_idx = 0; sample_idx < num_samples; sample_idx++) {
          paired_test_fold(sync_data, 0, values[astar_idx], folded);
          paired_test_fold(sync_data, 1, values[arm_idx], folded);
        }
        sync_data->num_total_samples_completed = 2 * (uint64_t)num_samples;
        // Other arms' samples give the variance to go by.
        sync_data->arm_data[0].var = 0.1;
        sync_data->arm_data[1].var = 0.1;
        const double paired_z = bai_paired_z(sync_data, 0, 1);
        const double unpaired_z =
            bai_unpaired_z(sync_data, &sync_data->arm_data[0], num_samples,
                           &sync_data->arm_data[1], num_samples);
        assert(paired_z == unpaired_z);
        bai_sync_data_destroy(sync_data);
      }
    }
  }
  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
}

// Two plays that differ in few samples, and by little, are shown to be close
// by the samples they share, however small the variance of their difference.
static void test_bai_paired_z_rare_difference(void) {
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  BAISyncData *sync_data = bai_sync_data_create(bai_result, thread_control, 2);
  bai_sync_data_enable_paired(sync_data);
  sync_data->unit_samples = true;
  XoshiroPRNG *prng = prng_create(11);
  double folded[BAI_RARE_SAMPLES];
  for (int sample_idx = 0; sample_idx < BAI_RARE_SAMPLES; sample_idx++) {
    const double value = 0.3 + 0.4 * test_uniform_draw(prng);
    const double difference =
        sample_idx % BAI_RARE_INTERVAL == BAI_RARE_INTERVAL / 2 ? 2e-4 : 0.0;
    paired_test_fold(sync_data, 0, value + difference, folded);
    paired_test_fold(sync_data, 1, value, folded);
  }
  sync_data->num_total_samples_completed = 2 * (uint64_t)BAI_RARE_SAMPLES;
  bai_update_variances_while_locked(sync_data, 0.01);
  // Not better by a tenth of a percentage point, the default margin.
  const double close_z = bai_paired_z_with_head_start(sync_data, 0, 1, 0.001);
  assert(close_z > sync_data->z_threshold);
  prng_destroy(prng);
  bai_sync_data_destroy(sync_data);
  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
}

// Two arms that share nearly all of their luck, with more samples each than
// the paired statistics keep, and a true gap of 0.00002, far too small to
// resolve. Taking the variances from every sample and the covariance from
// only the first BAI_PAIRED_MAX_ORDINALS can make the variance of the
// difference negative here, which once read as near certainty and stopped
// the sim on whichever arm happened to lead. The seeds are searched for data
// that does that, so the test is known to exercise it; on that data the
// paired statistic must match the direct computation and stay below the
// stopping threshold. Then, with too few pairs to estimate anything, it must
// fall back to the independent statistic.
void test_bai_paired_z_correlated(void) {
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  double *values[2];
  for (int arm_index = 0; arm_index < 2; arm_index++) {
    values[arm_index] =
        malloc_or_die(sizeof(double) * PAIRED_CORRELATED_SAMPLES);
  }
  bool found = false;
  for (uint64_t seed = 1; seed <= PAIRED_CORRELATED_MAX_SEEDS && !found;
       seed++) {
    BAISyncData *sync_data =
        bai_sync_data_create(bai_result, thread_control, 2);
    bai_sync_data_enable_paired(sync_data);
    XoshiroPRNG *prng = prng_create(seed);
    for (int ordinal = 0; ordinal < PAIRED_CORRELATED_SAMPLES; ordinal++) {
      const double shared_luck = (double)prng_next(prng) / (double)UINT64_MAX;
      for (int arm_index = 0; arm_index < 2; arm_index++) {
        const double own_noise = (double)prng_next(prng) / (double)UINT64_MAX;
        const double value = 0.2 + 0.3 * shared_luck + 0.01 * own_noise +
                             (arm_index == 0 ? 0.00002 : 0.0);
        paired_test_fold(sync_data, arm_index, value, values[arm_index]);
      }
    }
    prng_destroy(prng);
    // The mixed estimate: variances from every sample, the covariance from
    // the ordinals the paired statistics keep.
    double sums[2] = {0.0, 0.0};
    double cross_sum = 0.0;
    for (int ordinal = 0; ordinal < BAI_PAIRED_MAX_ORDINALS; ordinal++) {
      sums[0] += values[0][ordinal];
      sums[1] += values[1][ordinal];
      cross_sum += values[0][ordinal] * values[1][ordinal];
    }
    const double pairs = (double)BAI_PAIRED_MAX_ORDINALS;
    const double prefix_covariance =
        cross_sum / pairs - (sums[0] / pairs) * (sums[1] / pairs);
    const double num_samples = (double)PAIRED_CORRELATED_SAMPLES;
    const double mixed_variance =
        (sync_data->arm_data[0].var + sync_data->arm_data[1].var -
         2.0 * prefix_covariance) /
        num_samples;
    if (mixed_variance < 0.0) {
      found = true;
      const int astar_index =
          sync_data->arm_data[0].mean >= sync_data->arm_data[1].mean ? 0 : 1;
      const int arm_index = 1 - astar_index;
      const double paired_z = bai_paired_z(sync_data, astar_index, arm_index);
      const double expected_z = paired_test_expected_z(
          sync_data, (const double *const *)values, astar_index, arm_index);
      const double stopping_threshold =
          log((log(2.0 * num_samples) + 1.0) / 0.01);
      assert(fabs(paired_z - expected_z) <= 1e-6 * expected_z + 1e-9);
      assert(paired_z < stopping_threshold);
      (void)paired_z;
      (void)expected_z;
      (void)stopping_threshold;
    }
    bai_sync_data_destroy(sync_data);
  }
  assert(found);
  (void)found;

  BAISyncData *sync_data = bai_sync_data_create(bai_result, thread_control, 2);
  bai_sync_data_enable_paired(sync_data);
  paired_test_fold(sync_data, 0, 0.6, values[0]);
  paired_test_fold(sync_data, 1, 0.4, values[1]);
  const BAIArmDatum *astar_datum = &sync_data->arm_data[0];
  const BAIArmDatum *arm_datum = &sync_data->arm_data[1];
  assert(bai_paired_z(sync_data, 0, 1) ==
         bai_arm_z_with_counts(astar_datum, 1.0, arm_datum, 1.0));
  (void)astar_datum;
  (void)arm_datum;
  bai_sync_data_destroy(sync_data);

  for (int arm_index = 0; arm_index < 2; arm_index++) {
    free(values[arm_index]);
  }
  bai_result_destroy(bai_result);
  thread_control_destroy(thread_control);
}

// Assumes rv_args are normal predetermined
// Assumes rng_args are uniform
void write_bai_input(const double delta, const RandomVariablesArgs *rv_args,
                     const RandomVariablesArgs *rng_args) {
  FILE *file = fopen_or_die("normal_data.txt", "w");
  fprintf_or_die(file, "%0.20f\n", delta);
  fprintf_or_die(file, "%" PRIu64 "\n", rv_args->num_rvs);
  for (uint64_t i = 0; i < rv_args->num_rvs; i++) {
    fprintf_or_die(file, "%0.20f,%0.20f\n", rv_args->means_and_vars[i * 2],
                   rv_args->means_and_vars[i * 2 + 1]);
  }
  fprintf_or_die(file, "%" PRIu64 "\n", rv_args->num_samples);
  for (uint64_t i = 0; i < rv_args->num_samples; i++) {
    fprintf_or_die(file, "%0.20f\n", rv_args->samples[i]);
  }
  RandomVariables *rng = rvs_create(rng_args);
  for (uint64_t i = 0; i < rv_args->num_samples; i++) {
    fprintf_or_die(file, "%0.20f\n", rvs_sample(rng, 0, 0, NULL));
  }
  rvs_destroy(rng);
  fclose_or_die(file);
}

void test_bai_similarity(int num_threads) {
  const int num_samples = 1000;
  double *samples = (double *)malloc_or_die(num_samples * sizeof(double));
  for (int i = 0; i < num_samples; i++) {
    samples[i] = 0.5;
  }
  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL_PREDETERMINED,
      .num_samples = num_samples,
      .samples = samples,
  };
  BAIOptions bai_options = {
      .delta = 0.01,
      .sample_minimum = 50,
      .sample_limit = num_samples,
      .time_limit_seconds = 0,
      .num_threads = num_threads,
  };

  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();

  for (int max_classes = 1; max_classes <= 3; max_classes++) {
    for (int num_rvs = 2; num_rvs <= 10; num_rvs++) {
      double *means_and_vars =
          (double *)malloc_or_die((size_t)num_rvs * 2 * sizeof(double));
      for (int i = 0; i < num_rvs; i++) {
        means_and_vars[(ptrdiff_t)(i * 2)] =
            0.03 * (max_classes - (i % max_classes));
        means_and_vars[(ptrdiff_t)(i * 2 + 1)] =
            0.05 * (max_classes - (i % max_classes));
      }
      rv_args.num_rvs = num_rvs;
      rv_args.means_and_vars = means_and_vars;
      for (int i = 0; i < num_strategies_entries; i++) {
        RandomVariables *rvs = rvs_create(&rv_args);
        BAILogger *bai_logger = NULL;
        bai_options.sampling_rule = strategies[i][0];
        bai_options.threshold = strategies[i][1];
        bai_wrapper(&bai_options, rvs, thread_control, bai_logger, bai_result);
        bai_logger_flush(bai_logger);
        bai_logger_destroy(bai_logger);
        assert(bai_result_get_best_arm(bai_result) % max_classes == 0);
        assert(bai_result_get_status(bai_result) ==
               BAI_RESULT_STATUS_THRESHOLD);
        rvs_destroy(rvs);
      }
      free(means_and_vars);
    }
  }
  bai_result_destroy(bai_result);
  free(samples);
  thread_control_destroy(thread_control);
}

void test_bai_from_seed(const char *bai_seed) {
  ErrorStack *error_stack = error_stack_create();
  const uint64_t seed = string_to_uint64(bai_seed, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("invalid seed: %s\n", bai_seed);
  }
  error_stack_destroy(error_stack);
  printf("running bai comparison with seed %s\n", bai_seed);

  XoshiroPRNG *prng = prng_create(seed);

  const uint64_t num_rvs =
      prng_get_random_number(prng, (uint64_t)20) + (uint64_t)2;
  const uint64_t rv_seed = prng_get_random_number(prng, UINT64_MAX);
  // Formerly the seed of BAI's coin; still drawn so that a given BAI_SEED
  // keeps producing the same means.
  prng_get_random_number(prng, UINT64_MAX);

  double *means_and_vars = malloc_or_die(num_rvs * 2 * sizeof(double));
  int means_map[NUM_UNIQUE_MEANS];
  for (int i = 0; i < NUM_UNIQUE_MEANS; i++) {
    means_map[i] = 0;
  }
  for (uint64_t i = 0; i < num_rvs * 2; i++) {
    double value;
    if (i % 2 == 1) {
      value = (double)(prng_get_random_number(prng, 10) + 1);
    } else {
      int mean_int = (int)prng_get_random_number(prng, NUM_UNIQUE_MEANS);
      while (means_map[mean_int] != 0) {
        mean_int = (int)prng_get_random_number(prng, NUM_UNIQUE_MEANS);
      }
      means_map[mean_int] = 1;
      value = (mean_int - (double)(NUM_UNIQUE_MEANS) / 2.0) / 100.0;
    }
    means_and_vars[i] = value;
  }

  prng_destroy(prng);

  RandomVariablesArgs rv_args = {
      .type = RANDOM_VARIABLES_NORMAL,
      .num_rvs = num_rvs,
      .seed = rv_seed,
      .means_and_vars = means_and_vars,
  };
  RandomVariables *rvs = rvs_create(&rv_args);

  BAIOptions bai_options = {
      .sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS,
      .threshold = BAI_THRESHOLD_GK16,
      .delta = 0.01,
      .sample_minimum = 50,
      .sample_limit = 100000,
      .time_limit_seconds = 0,
      .num_threads = 1,
  };
  ThreadControl *thread_control = thread_control_create();
  BAIResult *bai_result = bai_result_create();
  BAILogger *bai_logger = bai_logger_create("bai_log.txt");

  bai_wrapper(&bai_options, rvs, thread_control, bai_logger, bai_result);

  bai_logger_log_int(bai_logger, "result",
                     bai_result_get_best_arm(bai_result) + 1);
  bai_logger_flush(bai_logger);

  bai_result_destroy(bai_result);
  bai_logger_destroy(bai_logger);
  thread_control_destroy(thread_control);
  rvs_destroy(rvs);
  free(means_and_vars);
}

// A round holds BAI_SCHEDULE_ROUND_SIZE draws' worth of samples, to the
// nearest sample and at least one.
void test_bai_round_size(void) {
  assert(bai_round_size(0) == BAI_SCHEDULE_ROUND_SIZE);
  assert(bai_round_size(1) == BAI_SCHEDULE_ROUND_SIZE);
  assert(bai_round_size(2) == BAI_SCHEDULE_ROUND_SIZE / 2);
  assert(bai_round_size(12) == 3);
  assert(bai_round_size(14) == 2);
  assert(bai_round_size((uint64_t)2 * BAI_SCHEDULE_ROUND_SIZE) == 1);
  assert(bai_round_size(1000) == 1);
}

void test_bai(void) {
  const char *bai_seed = getenv("BAI_SEED");
  if (bai_seed) {
    test_bai_from_seed(bai_seed);
  } else {
    test_bai_abandon_folds_finished_samples();
    test_bai_claim_stops_within_one_sample();
    test_bai_round_size();
    test_bai_paired_z();
    test_bai_paired_z_correlated();
    test_bai_paired_z_equal_samples();
    test_bai_paired_z_rare_difference();
    test_bai_near_certain_wins();
    test_bai_similar_arms();
    test_bai_similar_arms_that_differ_later();
    const int num_threads[] = {1, 11};
    const int num_thread_tests = sizeof(num_threads) / sizeof(int);
    for (int i = 0; i < num_thread_tests; i++) {
      const int num_threads_i = num_threads[i];
      test_bai_sample_limit(num_threads_i);
      test_bai_certain_result(num_threads_i);
      test_bai_time_limit(num_threads_i);
      test_bai_overrun(num_threads_i);
      test_bai_interrupt(num_threads_i);
      test_bai_top_two(num_threads_i);
      test_bai_similarity(num_threads_i);
    }
  }
}
