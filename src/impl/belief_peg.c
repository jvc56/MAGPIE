#include "belief_peg.h"

#include "../compat/ctime.h"
#include "../ent/belief_net.h"
#include "../util/io_util.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The most sets of tiles kept (the product over tile types of one more
  // than the unseen count) whose chances are kept: 2^14 is the most for the
  // 14 tiles a pre-endgame with 7 in the bag can have unseen.
  BELIEF_PEG_MAX_SETS = 1 << 16,
};

BeliefPeg *belief_peg_create(const BeliefDist *kept) {
  BeliefPeg *belief_peg = calloc_or_die(1, sizeof(BeliefPeg));
  belief_peg->kept = *kept;
  return belief_peg;
}

void belief_peg_destroy(BeliefPeg *belief_peg) {
  if (belief_peg == NULL) {
    return;
  }
  free(belief_peg->kept_chance);
  free(belief_peg);
}

// C(n, k) as a double; exact for the small counts of a rack.
static double belief_peg_choose(int n, int k) {
  if (k < 0 || k > n) {
    return 0.0;
  }
  double result = 1.0;
  for (int factor = 1; factor <= k; factor++) {
    result = result * (double)(n - k + factor) / (double)factor;
  }
  return result;
}

// The sum of P(R) over the sets of tiles kept within the rack, tile type by
// tile type.
typedef struct BeliefPegSum {
  BeliefPeg *belief_peg;
  const uint8_t *opp_rack;
  const uint8_t *unseen;
  uint8_t kept[BELIEF_TILES];
  double total;
} BeliefPegSum;

static double belief_peg_kept_chance(BeliefPegSum *sum, int64_t index) {
  BeliefPeg *belief_peg = sum->belief_peg;
  if (belief_peg->kept_chance[index] < 0.0) {
    belief_peg->kept_chance[index] =
        exp(belief_dist_log_prob(&belief_peg->kept, sum->kept));
    belief_peg->num_kept_sets++;
  }
  return belief_peg->kept_chance[index];
}

// fill is the product over the tile types before `tile` of the ways to draw
// the rest of the rack, C(U_t - K_t, R_t - K_t).
static void belief_peg_sum_kept(BeliefPegSum *sum, int tile, int left,
                                int64_t index, double fill) {
  if (tile == BELIEF_TILES) {
    if (left == 0) {
      sum->total += belief_peg_kept_chance(sum, index) * fill;
    }
    return;
  }
  const int on_rack = sum->opp_rack[tile];
  const int unseen = sum->unseen[tile];
  const int most = on_rack < left ? on_rack : left;
  for (int count = 0; count <= most; count++) {
    sum->kept[tile] = (uint8_t)count;
    belief_peg_sum_kept(sum, tile + 1, left - count,
                        index + count * sum->belief_peg->radix[tile],
                        fill *
                            belief_peg_choose(unseen - count, on_rack - count));
  }
  sum->kept[tile] = 0;
}

// belief_peg_opp_rack_chance, untimed.
static double belief_peg_rack_chance(BeliefPeg *belief_peg,
                                     const uint8_t *opp_rack,
                                     const uint8_t *unseen, int ld_size) {
  if (ld_size != BELIEF_TILES ||
      memcmp(unseen, belief_peg->kept.unseen, BELIEF_TILES) != 0) {
    belief_peg->mismatch = true;
    return -1.0;
  }
  if (belief_peg->kept_chance == NULL) {
    int64_t size = 1;
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      belief_peg->radix[tile] = size;
      size *= unseen[tile] + 1;
      // More unseen tiles than a pre-endgame has (see BELIEF_PEG_MAX_SETS).
      if (size > BELIEF_PEG_MAX_SETS) {
        belief_peg->mismatch = true;
        return -1.0;
      }
    }
    belief_peg->size = size;
    belief_peg->kept_chance = malloc_or_die((size_t)size * sizeof(double));
    for (int64_t index = 0; index < size; index++) {
      belief_peg->kept_chance[index] = -1.0;
    }
  }
  belief_peg->num_racks++;
  int rack_size = 0;
  int unseen_size = 0;
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    rack_size += opp_rack[tile];
    unseen_size += unseen[tile];
  }
  const int num_kept = belief_peg->kept.keep;
  if (rack_size < num_kept) {
    return 0.0;
  }
  BeliefPegSum sum;
  memset(&sum, 0, sizeof(sum));
  sum.belief_peg = belief_peg;
  sum.opp_rack = opp_rack;
  sum.unseen = unseen;
  belief_peg_sum_kept(&sum, 0, num_kept, 0, 1.0);
  return sum.total /
         belief_peg_choose(unseen_size - num_kept, rack_size - num_kept);
}

double belief_peg_opp_rack_chance(const uint8_t *opp_rack,
                                  const uint8_t *unseen, int ld_size,
                                  void *data) {
  BeliefPeg *belief_peg = (BeliefPeg *)data;
  const int64_t start_ns = ctimer_monotonic_ns();
  const double chance =
      belief_peg_rack_chance(belief_peg, opp_rack, unseen, ld_size);
  belief_peg->seconds += (double)(ctimer_monotonic_ns() - start_ns) / 1.0e9;
  return chance;
}
