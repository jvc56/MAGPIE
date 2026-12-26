#include "peg_weights_test.h"

#include "../src/def/equity_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/ent/belief_net.h"
#include "../src/ent/game.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/impl/belief_peg.h"
#include "../src/impl/config.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/peg.h"
#include "../src/str/move_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The solver's unit of bag weight (PEG_BAG_WEIGHT_SCALE in peg.c).
#define PEG_WEIGHTS_TEST_SCALE ((int64_t)1 << 30)

enum {
  // The candidates each solve here scores: the mover's best by equity,
  // which keeps the test quick.
  PEG_WEIGHTS_TEST_CANDS = 8,
  // Racks drawn as the opponent draws them, to check their chances against.
  PEG_WEIGHTS_TEST_DRAWS = 400000,
};

// Two positions with both racks known; the solves below deal the opponent's
// rack with the bag, as the play chooser does.
static const char *const PEG_WEIGHTS_TEST_2BAG =
    "cgp 5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1V3/5N3L1E3/5G2VELDT2/5E3S5/"
    "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/"
    "3QUOIT1PINNER/4RENEGADE2P ACDIOT?/AIIIOSU 431/392 0 -lex CSW24";
static const char *const PEG_WEIGHTS_TEST_3BAG =
    "cgp BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/"
    "S1VOILE2OKA3/T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/"
    "3JUVIE4UTA/INRO3FLENCHES ?ANNOPY/AEGILNS 344/368 0 -lex CSW21";

static double peg_weights_test_choose(int n, int k) {
  double result = 1.0;
  for (int factor = 1; factor <= k; factor++) {
    result = result * (double)(n - k + factor) / (double)factor;
  }
  return result;
}

// The number of labeled ways to deal opp_rack from unseen: every ordered
// draw alike, as the solver weighs them without a chance.
static double peg_weights_test_ways(const uint8_t *opp_rack,
                                    const uint8_t *unseen, int ld_size) {
  double ways = 1.0;
  for (int ml = 0; ml < ld_size; ml++) {
    ways *= peg_weights_test_choose(unseen[ml], opp_rack[ml]);
  }
  return ways;
}

static double peg_weights_test_uniform(const uint8_t *opp_rack,
                                       const uint8_t *unseen, int ld_size,
                                       void *data) {
  (void)data;
  return peg_weights_test_ways(opp_rack, unseen, ld_size);
}

// A belief that tilts toward some letters, and the unseen tiles it was asked
// about.
typedef struct PegWeightsTestTilt {
  uint8_t unseen[MAX_ALPHABET_SIZE];
  int ld_size;
} PegWeightsTestTilt;

static double peg_weights_test_tilt_factor(const uint8_t *opp_rack,
                                           int ld_size) {
  double factor = 1.0;
  for (int ml = 0; ml < ld_size; ml++) {
    factor += (double)(ml % 5) * opp_rack[ml];
  }
  return factor;
}

static double peg_weights_test_tilted(const uint8_t *opp_rack,
                                      const uint8_t *unseen, int ld_size,
                                      void *data) {
  PegWeightsTestTilt *tilt = (PegWeightsTestTilt *)data;
  memcpy(tilt->unseen, unseen, (size_t)ld_size);
  tilt->ld_size = ld_size;
  return peg_weights_test_ways(opp_rack, unseen, ld_size) *
         peg_weights_test_tilt_factor(opp_rack, ld_size);
}

// The mover's PEG_WEIGHTS_TEST_CANDS best plays by equity, best first.
static MoveList *peg_weights_test_cands(const Config *config,
                                        const Move **cands) {
  MoveList *move_list = move_list_create(PEG_WEIGHTS_TEST_CANDS);
  const MoveGenArgs gen_args = {
      .game = config_get_game(config),
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(move_list);
  assert(move_list_get_count(move_list) == PEG_WEIGHTS_TEST_CANDS);
  for (int cand_idx = 0; cand_idx < PEG_WEIGHTS_TEST_CANDS; cand_idx++) {
    cands[cand_idx] = move_list_get_move(move_list, cand_idx);
  }
  return move_list;
}

static void peg_weights_test_solve(const Config *config, int stride,
                                   const int *stage_top_k, int num_stages,
                                   bool greedy_only, bool per_scenario,
                                   PegOppRackChance chance, void *chance_data,
                                   PegResult *result) {
  const Move *cands[PEG_WEIGHTS_TEST_CANDS];
  MoveList *move_list = peg_weights_test_cands(config, cands);
  PegArgs args;
  memset(&args, 0, sizeof(args));
  args.only_moves = cands;
  args.n_only_moves = PEG_WEIGHTS_TEST_CANDS;
  args.game = config_get_game(config);
  args.thread_control = config_get_thread_control(config);
  args.num_threads = 1;
  args.scenario_stride = stride;
  args.stage_top_k = stage_top_k;
  args.num_stages = num_stages;
  args.greedy_seed_only = greedy_only;
  args.include_per_scenario = per_scenario;
  args.opp_rack_chance = chance;
  args.opp_rack_chance_data = chance_data;
  ErrorStack *error_stack = error_stack_create();
  memset(result, 0, sizeof(*result));
  peg_solve(&args, result, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  move_list_destroy(move_list);
  assert(result->opp_rack_weighted == (chance != NULL));
  assert(result->n_top_cands > 0);
}

static bool peg_weights_test_same_move(const Config *config, const Move *a,
                                       const Move *b) {
  const Game *game = config_get_game(config);
  StringBuilder *a_sb = string_builder_create();
  StringBuilder *b_sb = string_builder_create();
  string_builder_add_move(a_sb, game_get_board(game), a, game_get_ld(game),
                          false);
  string_builder_add_move(b_sb, game_get_board(game), b, game_get_ld(game),
                          false);
  const bool same =
      strings_equal(string_builder_peek(a_sb), string_builder_peek(b_sb));
  string_builder_destroy(a_sb);
  string_builder_destroy(b_sb);
  return same;
}

// A chance in proportion to the labeled ways of each rack weighs every
// ordered draw alike: the same ranking, win%s and spreads as no chance at
// all, bit for bit, and counts in units of 2^-30 of a draw. The stride
// samples the same bags, its units scaled alike.
static void peg_weights_test_uniform_identity(const char *cgp, int stride,
                                              const int *stage_top_k,
                                              int num_stages,
                                              bool greedy_only) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  PegResult plain;
  PegResult weighed;
  peg_weights_test_solve(config, stride, stage_top_k, num_stages, greedy_only,
                         false, NULL, NULL, &plain);
  peg_weights_test_solve(config, stride, stage_top_k, num_stages, greedy_only,
                         false, peg_weights_test_uniform, NULL, &weighed);
  assert(plain.n_top_cands == weighed.n_top_cands);
  assert(plain.last_completed_stage == weighed.last_completed_stage);
  for (int cand_idx = 0; cand_idx < plain.n_top_cands; cand_idx++) {
    const PegRankedCand *a = &plain.top_cands[cand_idx];
    const PegRankedCand *b = &weighed.top_cands[cand_idx];
    assert(peg_weights_test_same_move(config, &a->move, &b->move));
    assert(a->win_pct == b->win_pct);
    assert(a->mean_spread == b->mean_spread);
    assert(a->n_scenarios == b->n_scenarios);
    assert(a->weight_sum * PEG_WEIGHTS_TEST_SCALE == b->weight_sum);
    assert(a->win_count * PEG_WEIGHTS_TEST_SCALE == b->win_count);
    assert(a->tie_count * PEG_WEIGHTS_TEST_SCALE == b->tie_count);
  }
  peg_result_destroy(&plain);
  peg_result_destroy(&weighed);
  config_destroy(config);
}

// A tilted chance weighs each ordered draw of a bag by the tilt of the rack it
// leaves: the best candidate's win% and spread from the uniform solve's
// draw-by-draw outcomes, reweighed here, are the weighed solve's.
static void peg_weights_test_reweigh(const char *cgp) {
  Config *config = config_create_or_die("set -threads 1 -s1 score -s2 score");
  load_and_exec_config_or_die(config, cgp);
  const LetterDistribution *ld = game_get_ld(config_get_game(config));
  const int ld_size = ld_get_size(ld);
  PegResult plain;
  peg_weights_test_solve(config, 0, NULL, 0, /*greedy_only=*/true,
                         /*per_scenario=*/true, NULL, NULL, &plain);
  PegWeightsTestTilt tilt;
  memset(&tilt, 0, sizeof(tilt));
  PegResult weighed;
  peg_weights_test_solve(config, 0, NULL, 0, /*greedy_only=*/true,
                         /*per_scenario=*/false, peg_weights_test_tilted, &tilt,
                         &weighed);
  assert(tilt.ld_size == ld_size);
  assert(plain.n_per_scenario > 0);
  double total = 0.0;
  double wins = 0.0;
  double spread = 0.0;
  for (int row_idx = 0; row_idx < plain.n_per_scenario; row_idx++) {
    const PegPerScenario *row = &plain.per_scenario[row_idx];
    uint8_t opp_rack[MAX_ALPHABET_SIZE];
    memcpy(opp_rack, tilt.unseen, (size_t)ld_size);
    MachineLetter mls[MAX_ALPHABET_SIZE];
    const char *parts[2] = {row->drawn, row->remaining};
    for (int part = 0; part < 2; part++) {
      const int count =
          ld_str_to_mls(ld, parts[part], false, mls, (size_t)MAX_ALPHABET_SIZE);
      assert(count >= 0);
      for (int tile_idx = 0; tile_idx < count; tile_idx++) {
        assert(opp_rack[mls[tile_idx]] > 0);
        opp_rack[mls[tile_idx]]--;
      }
    }
    const double weight =
        (double)row->weight * peg_weights_test_tilt_factor(opp_rack, ld_size);
    total += weight;
    if (row->mover_total > 0) {
      wins += weight;
    } else if (row->mover_total == 0) {
      wins += 0.5 * weight;
    }
    spread += weight * (double)row->mover_total;
  }
  const PegRankedCand *found = NULL;
  for (int cand_idx = 0; cand_idx < weighed.n_top_cands; cand_idx++) {
    if (peg_weights_test_same_move(config, &weighed.top_cands[cand_idx].move,
                                   &plain.top_cands[0].move)) {
      found = &weighed.top_cands[cand_idx];
    }
  }
  assert(found != NULL);
  assert(fabs(found->win_pct - wins / total) < 1e-7);
  assert(fabs(found->mean_spread - spread / total) < 1e-5);
  // Every candidate is weighed over the same total.
  for (int cand_idx = 1; cand_idx < weighed.n_top_cands; cand_idx++) {
    assert(weighed.top_cands[cand_idx].weight_sum ==
           weighed.top_cands[0].weight_sum);
  }
  peg_result_destroy(&plain);
  peg_result_destroy(&weighed);
  config_destroy(config);
}

static uint64_t peg_weights_test_next(uint64_t *state) {
  uint64_t x = *state;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  *state = x;
  return x;
}

// The racks of rack_size drawn from unseen, by index (a mixed radix over the
// unseen counts), with their chances under belief_peg.
typedef struct PegWeightsTestRacks {
  BeliefPeg *belief_peg;
  const uint8_t *unseen;
  int64_t radix[BELIEF_TILES];
  uint8_t rack[BELIEF_TILES];
  double *chance;
  double total;
} PegWeightsTestRacks;

static void peg_weights_test_enum_racks(PegWeightsTestRacks *racks, int tile,
                                        int left, int64_t index) {
  if (tile == BELIEF_TILES) {
    if (left == 0) {
      const double chance = belief_peg_opp_rack_chance(
          racks->rack, racks->unseen, BELIEF_TILES, racks->belief_peg);
      assert(chance >= 0.0);
      racks->chance[index] = chance;
      racks->total += chance;
    }
    return;
  }
  for (int count = 0; count <= racks->unseen[tile] && count <= left; count++) {
    racks->rack[tile] = (uint8_t)count;
    peg_weights_test_enum_racks(racks, tile + 1, left - count,
                                index + count * racks->radix[tile]);
  }
  racks->rack[tile] = 0;
}

// The chance of the opponent's rack (belief_peg.h) from a made-up belief over
// the tiles kept: the chances of every rack add up to 1, and agree with racks
// drawn as the opponent draws them: the tiles kept from the belief, the rest
// at random from the unseen tiles left.
static void peg_weights_test_belief_peg(void) {
  // 11 unseen tiles: 7 on the opponent's rack, 4 in the bag. 4 were kept.
  uint8_t unseen[BELIEF_TILES] = {0};
  unseen[0] = 1;  // ?
  unseen[1] = 2;  // A
  unseen[5] = 2;  // E
  unseen[9] = 1;  // I
  unseen[14] = 1; // N
  unseen[18] = 1; // R
  unseen[19] = 1; // S
  unseen[20] = 1; // T
  unseen[26] = 1; // Z
  const int rack_size = 7;
  const int num_kept = 4;
  BeliefNetOutput *output = calloc_or_die(1, sizeof(BeliefNetOutput));
  output->num_mix = 2;
  output->pi_logits[0] = 0.3F;
  output->pi_logits[1] = -0.2F;
  for (int mix = 0; mix < 2; mix++) {
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      for (int count = 0; count <= BELIEF_MAX_KEEP; count++) {
        output->f_keep[mix][tile][count] =
            0.4F * (float)(((mix + 1) * (tile + 3) * (count + 1)) % 7 - 3);
      }
    }
  }
  BeliefDist *kept = malloc_or_die(sizeof(BeliefDist));
  assert(belief_dist_prepare(kept, output, output->f_keep, unseen, num_kept,
                             154.0 / 1024.0));
  BeliefPeg *belief_peg = belief_peg_create(kept);

  PegWeightsTestRacks racks;
  memset(&racks, 0, sizeof(racks));
  racks.belief_peg = belief_peg;
  racks.unseen = unseen;
  int64_t size = 1;
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    racks.radix[tile] = size;
    size *= unseen[tile] + 1;
  }
  racks.chance = calloc_or_die((size_t)size, sizeof(double));
  peg_weights_test_enum_racks(&racks, 0, rack_size, 0);
  assert(fabs(racks.total - 1.0) < 1e-12);

  // Racks drawn as the opponent draws them.
  uint64_t *counts = calloc_or_die((size_t)size, sizeof(uint64_t));
  uint64_t rng = UINT64_C(0x243F6A8885A308D3);
  for (int draw_idx = 0; draw_idx < PEG_WEIGHTS_TEST_DRAWS; draw_idx++) {
    uint8_t rack[BELIEF_TILES];
    belief_dist_sample(kept, &rng, rack);
    uint8_t left[BELIEF_TILES];
    int num_left = 0;
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      left[tile] = (uint8_t)(unseen[tile] - rack[tile]);
      num_left += left[tile];
    }
    for (int drawn = num_kept; drawn < rack_size; drawn++) {
      int pick = (int)(peg_weights_test_next(&rng) % (uint64_t)num_left);
      int tile = 0;
      while (pick >= left[tile]) {
        pick -= left[tile];
        tile++;
      }
      left[tile]--;
      num_left--;
      rack[tile]++;
    }
    int64_t index = 0;
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      index += rack[tile] * racks.radix[tile];
    }
    counts[index]++;
  }
  for (int64_t index = 0; index < size; index++) {
    const double chance = racks.chance[index];
    const double seen = (double)counts[index] / PEG_WEIGHTS_TEST_DRAWS;
    const double sigma =
        sqrt(chance * (1.0 - chance) / PEG_WEIGHTS_TEST_DRAWS) + 1e-9;
    assert(fabs(seen - chance) < 5.0 * sigma);
  }
  // Tiles unseen other than those it was made from cannot be weighed.
  uint8_t other[BELIEF_TILES];
  memcpy(other, unseen, BELIEF_TILES);
  other[2]++;
  uint8_t rack[BELIEF_TILES] = {0};
  rack[1] = 2;
  rack[5] = 2;
  rack[9] = 1;
  rack[14] = 1;
  rack[2] = 1;
  assert(belief_peg_opp_rack_chance(rack, other, BELIEF_TILES, belief_peg) <
         0.0);
  assert(belief_peg->mismatch);
  free(counts);
  free(racks.chance);
  belief_peg_destroy(belief_peg);
  free(kept);
  free(output);
}

// The sets of num_kept tiles drawn from unseen, with their chances under the
// unconditioned and the conditioned distribution, for
// peg_weights_test_belief_require.
typedef struct PegWeightsTestKept {
  const BeliefDist *dist;
  const BeliefDist *required;
  const uint8_t *unseen;
  const uint8_t *known;
  uint8_t kept[BELIEF_TILES];
  double total;
  double total_holding;
  double total_required;
  int num_sets;
} PegWeightsTestKept;

static bool peg_weights_test_holds(const uint8_t *kept, const uint8_t *known) {
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    if (kept[tile] < known[tile]) {
      return false;
    }
  }
  return true;
}

static void peg_weights_test_enum_kept(PegWeightsTestKept *sets, int pass,
                                       int tile, int left) {
  if (tile == BELIEF_TILES) {
    if (left != 0) {
      return;
    }
    const double chance = exp(belief_dist_log_prob(sets->dist, sets->kept));
    const double required =
        exp(belief_dist_log_prob(sets->required, sets->kept));
    const bool holds = peg_weights_test_holds(sets->kept, sets->known);
    if (pass == 0) {
      sets->total += chance;
      sets->total_holding += holds ? chance : 0.0;
      sets->total_required += required;
      sets->num_sets++;
    } else if (holds) {
      // In proportion to the unconditioned chance, among the sets that hold
      // the known tiles.
      assert(fabs(required - chance / sets->total_holding) <
             1e-12 + 1e-9 * required);
    } else {
      assert(required == 0.0);
    }
    return;
  }
  for (int count = 0; count <= sets->unseen[tile] && count <= left; count++) {
    sets->kept[tile] = (uint8_t)count;
    peg_weights_test_enum_kept(sets, pass, tile + 1, left - count);
  }
  sets->kept[tile] = 0;
}

// belief_dist_require, which conditions the belief on tiles known to be kept
// (from a phony taken off): every set of tiles kept that holds them keeps its
// chance in proportion, the others have none; marginals and samples agree;
// and the opponent's racks without them weigh nothing in the pre-endgame.
static void peg_weights_test_belief_require(void) {
  uint8_t unseen[BELIEF_TILES] = {0};
  unseen[0] = 1;  // ?
  unseen[1] = 2;  // A
  unseen[5] = 2;  // E
  unseen[9] = 1;  // I
  unseen[14] = 1; // N
  unseen[18] = 1; // R
  unseen[19] = 1; // S
  unseen[20] = 1; // T
  unseen[26] = 1; // Z
  const int rack_size = 7;
  const int num_kept = 4;
  BeliefNetOutput *output = calloc_or_die(1, sizeof(BeliefNetOutput));
  output->num_mix = 2;
  output->pi_logits[0] = 0.3F;
  output->pi_logits[1] = -0.2F;
  for (int mix = 0; mix < 2; mix++) {
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      for (int count = 0; count <= BELIEF_MAX_KEEP; count++) {
        output->f_keep[mix][tile][count] =
            0.4F * (float)(((mix + 1) * (tile + 3) * (count + 1)) % 7 - 3);
      }
    }
  }
  BeliefDist *kept = malloc_or_die(sizeof(BeliefDist));
  assert(belief_dist_prepare(kept, output, output->f_keep, unseen, num_kept,
                             154.0 / 1024.0));
  BeliefDist *required = malloc_or_die(sizeof(BeliefDist));
  *required = *kept;
  uint8_t known[BELIEF_TILES] = {0};
  known[1] = 1;  // A
  known[20] = 1; // T
  assert(belief_dist_require(required, known));

  PegWeightsTestKept sets;
  memset(&sets, 0, sizeof(sets));
  sets.dist = kept;
  sets.required = required;
  sets.unseen = unseen;
  sets.known = known;
  peg_weights_test_enum_kept(&sets, 0, 0, num_kept);
  assert(fabs(sets.total - 1.0) < 1e-12);
  assert(fabs(sets.total_required - 1.0) < 1e-12);
  assert(sets.total_holding > 0.0 && sets.total_holding < 1.0);
  peg_weights_test_enum_kept(&sets, 1, 0, num_kept);

  // The known tiles are certainly kept.
  double mean[BELIEF_TILES];
  double present[BELIEF_TILES];
  belief_dist_marginals(required, mean, present);
  assert(fabs(present[1] - 1.0) < 1e-12);
  assert(fabs(present[20] - 1.0) < 1e-12);
  uint64_t rng = UINT64_C(0x13198A2E03707344);
  for (int draw_idx = 0; draw_idx < 10000; draw_idx++) {
    uint8_t sample[BELIEF_TILES];
    belief_dist_sample(required, &rng, sample);
    assert(peg_weights_test_holds(sample, known));
  }

  // The opponent's racks: none without the known tiles, and all together 1.
  BeliefPeg *belief_peg = belief_peg_create(required);
  PegWeightsTestRacks racks;
  memset(&racks, 0, sizeof(racks));
  racks.belief_peg = belief_peg;
  racks.unseen = unseen;
  int64_t size = 1;
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    racks.radix[tile] = size;
    size *= unseen[tile] + 1;
  }
  racks.chance = calloc_or_die((size_t)size, sizeof(double));
  peg_weights_test_enum_racks(&racks, 0, rack_size, 0);
  assert(fabs(racks.total - 1.0) < 1e-12);
  for (int64_t index = 0; index < size; index++) {
    int64_t rest = index;
    uint8_t rack[BELIEF_TILES];
    for (int tile = BELIEF_TILES - 1; tile >= 0; tile--) {
      rack[tile] = (uint8_t)(rest / racks.radix[tile]);
      rest %= racks.radix[tile];
    }
    if (!peg_weights_test_holds(rack, known)) {
      assert(racks.chance[index] == 0.0);
    }
  }
  // Five tiles cannot all be among the four kept: nothing is left.
  BeliefDist *impossible = malloc_or_die(sizeof(BeliefDist));
  *impossible = *kept;
  uint8_t too_many[BELIEF_TILES] = {0};
  too_many[1] = 2;
  too_many[5] = 2;
  too_many[26] = 1;
  assert(!belief_dist_require(impossible, too_many));
  free(impossible);
  free(racks.chance);
  belief_peg_destroy(belief_peg);
  free(required);
  free(kept);
  free(output);
}

void test_peg_weights(void) {
  log_set_level(LOG_FATAL);
  peg_weights_test_belief_peg();
  peg_weights_test_belief_require();
  const int one_stage[] = {4};
  peg_weights_test_uniform_identity(PEG_WEIGHTS_TEST_2BAG, 0, NULL, 0,
                                    /*greedy_only=*/true);
  peg_weights_test_uniform_identity(PEG_WEIGHTS_TEST_2BAG, 0, one_stage, 1,
                                    /*greedy_only=*/false);
  peg_weights_test_uniform_identity(PEG_WEIGHTS_TEST_3BAG, 0, NULL, 0,
                                    /*greedy_only=*/true);
  peg_weights_test_uniform_identity(PEG_WEIGHTS_TEST_3BAG, 3, NULL, 0,
                                    /*greedy_only=*/true);
  peg_weights_test_reweigh(PEG_WEIGHTS_TEST_2BAG);
  peg_weights_test_reweigh(PEG_WEIGHTS_TEST_3BAG);
}
