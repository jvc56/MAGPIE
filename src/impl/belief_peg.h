#ifndef BELIEF_PEG_H
#define BELIEF_PEG_H

#include "../ent/belief_net.h"
#include <stdbool.h>
#include <stdint.h>

// The belief networks' guess at the tiles the opponent kept after their last
// move (belief_sim_infer_kept) as the pre-endgame solver's chance of each rack
// the opponent could hold now (peg.h, PegArgs.opp_rack_chance).
//
// The opponent kept k tiles K after a tile placement and drew the rest of the
// rack they hold now at random from the tiles the mover cannot see, U, less K.
// So the chance that they hold R, of r tiles, is
//
//   P(R) = sum over K within R of k tiles of
//          P_belief(K) * prod_t C(U_t - K_t, R_t - K_t) / C(|U| - k, r - k).
//
// Each set K's chance is computed once and kept.
typedef struct BeliefPeg {
  BeliefDist kept;
  // P_belief(K) by K's index, sum_t K_t * radix[t] (a mixed radix over the
  // unseen counts), once computed; negative until then. NULL until the
  // first rack is asked about.
  double *kept_chance;
  int64_t radix[BELIEF_TILES];
  int64_t size;
  // What the solver asked: racks, and different sets of tiles kept among
  // them, and the seconds the answers took. mismatch: the solver's unseen
  // tiles were not the guess's, or were too many to keep the sets' chances.
  int num_racks;
  int num_kept_sets;
  double seconds;
  bool mismatch;
} BeliefPeg;

// kept is a distribution with at least one tile kept.
BeliefPeg *belief_peg_create(const BeliefDist *kept);
void belief_peg_destroy(BeliefPeg *belief_peg);

// P(R) above for R = opp_rack, a PegOppRackChance: data is the BeliefPeg.
// Negative when unseen is not the set of tiles the guess was made from, or
// the tiles are not the belief's 27.
double belief_peg_opp_rack_chance(const uint8_t *opp_rack,
                                  const uint8_t *unseen, int ld_size,
                                  void *data);

#endif
