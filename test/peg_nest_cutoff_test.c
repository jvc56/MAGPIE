#include "peg_nest_cutoff_test.h"

#include "../src/ent/xoshiro.h"
#include "../src/impl/peg_nest_cutoff.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

enum {
  NEST_CUTOFF_TEST_ROUNDS = 200 * 1000,
  NEST_CUTOFF_TEST_MAX_CANDS = 6,
  NEST_CUTOFF_TEST_MAX_SCENARIOS = 8,
  NEST_CUTOFF_TEST_MAX_WEIGHT = 4,
};

typedef struct NestCutoffTestCand {
  int num_scenarios;
  int64_t weights[NEST_CUTOFF_TEST_MAX_SCENARIOS];
  double values[NEST_CUTOFF_TEST_MAX_SCENARIOS];
  double full_value; // with every scenario counted
  int num_counted;
  bool finished;
  double found_value; // PEG_NEST_CUT_VALUE when it was dropped
  PegNestCutoff cutoff;
} NestCutoffTestCand;

static int nest_cutoff_test_random(XoshiroPRNG *prng, int max) {
  return (int)prng_get_random_number(prng, (uint64_t)max);
}

static void nest_cutoff_test_fill_cand(XoshiroPRNG *prng, PegNestBest *best,
                                       int cand_idx, int losses_in_ten,
                                       NestCutoffTestCand *cand) {
  cand->num_scenarios =
      1 + nest_cutoff_test_random(prng, NEST_CUTOFF_TEST_MAX_SCENARIOS);
  int64_t weight_sum = 0;
  double value_sum = 0.0;
  for (int scenario_idx = 0; scenario_idx < cand->num_scenarios;
       scenario_idx++) {
    const int64_t weight =
        1 + nest_cutoff_test_random(prng, NEST_CUTOFF_TEST_MAX_WEIGHT);
    double value = 1.0;
    if (nest_cutoff_test_random(prng, 10) < losses_in_ten) {
      value = nest_cutoff_test_random(prng, 3) == 0 ? 0.0 : -1.0;
    }
    cand->weights[scenario_idx] = weight;
    cand->values[scenario_idx] = value;
    weight_sum += weight;
    value_sum += (double)weight * value;
  }
  cand->full_value = value_sum / (double)weight_sum;
  cand->num_counted = 0;
  cand->finished = false;
  cand->found_value = PEG_NEST_CUT_VALUE;
  peg_nest_cutoff_init(&cand->cutoff, best, cand_idx, weight_sum);
}

// The first candidate with the highest value, as the nested cascade picks it.
static int nest_cutoff_test_choose(const NestCutoffTestCand *cands,
                                   int num_cands, bool use_full_values) {
  int chosen = 0;
  double chosen_value = 0.0;
  for (int cand_idx = 0; cand_idx < num_cands; cand_idx++) {
    const double value = use_full_values ? cands[cand_idx].full_value
                                         : cands[cand_idx].found_value;
    if (cand_idx == 0 || value > chosen_value) {
      chosen = cand_idx;
      chosen_value = value;
    }
  }
  return chosen;
}

// Values random candidates with and without the cutoff, and requires the same
// choice with the same value. The candidates' scenarios are counted in a random
// interleaving, as threads would, or one candidate after another.
void test_peg_nest_cutoff(void) {
  XoshiroPRNG *prng = prng_create(7);
  int num_dropped_early = 0;
  int num_finished_out_of_order = 0;
  for (int round = 0; round < NEST_CUTOFF_TEST_ROUNDS; round++) {
    const bool in_order = round % 2 == 0;
    const int losses_in_ten = 1 + nest_cutoff_test_random(prng, 6);
    const int num_cands =
        2 + nest_cutoff_test_random(prng, NEST_CUTOFF_TEST_MAX_CANDS - 1);
    PegNestBest best;
    peg_nest_best_init(&best);
    NestCutoffTestCand cands[NEST_CUTOFF_TEST_MAX_CANDS] = {0};
    for (int cand_idx = 0; cand_idx < num_cands; cand_idx++) {
      nest_cutoff_test_fill_cand(prng, &best, cand_idx, losses_in_ten,
                                 &cands[cand_idx]);
    }
    int num_finished = 0;
    while (num_finished < num_cands) {
      int cand_idx = num_finished;
      if (!in_order) {
        cand_idx = nest_cutoff_test_random(prng, num_cands);
      }
      NestCutoffTestCand *cand = &cands[cand_idx];
      if (cand->finished) {
        continue;
      }
      peg_nest_cutoff_add(&cand->cutoff, cand->weights[cand->num_counted],
                          cand->values[cand->num_counted]);
      cand->num_counted++;
      if (peg_nest_cutoff_is_cut(&cand->cutoff)) {
        num_dropped_early += cand->num_counted < cand->num_scenarios;
      } else if (cand->num_counted == cand->num_scenarios) {
        cand->found_value = cand->full_value;
        peg_nest_best_add(&best, cand->found_value, cand_idx);
      } else {
        continue;
      }
      cand->finished = true;
      num_finished_out_of_order += cand_idx != num_finished;
      num_finished++;
    }
    const int expected =
        nest_cutoff_test_choose(cands, num_cands, /*use_full_values=*/true);
    const int chosen =
        nest_cutoff_test_choose(cands, num_cands, /*use_full_values=*/false);
    assert(chosen == expected);
    assert(cands[chosen].found_value == cands[expected].full_value);
  }
  // The rounds must have put the cutoff to use, in both ways.
  assert(num_dropped_early > NEST_CUTOFF_TEST_ROUNDS / 2);
  assert(num_finished_out_of_order > NEST_CUTOFF_TEST_ROUNDS / 2);
  prng_destroy(prng);
}
