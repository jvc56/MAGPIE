#ifndef RLAMC_PAIRED_H
#define RLAMC_PAIRED_H

#include "../ent/sim_args.h"
#include "../util/io_util.h"

typedef struct {
  double win_probability;
  double spread;
  double utility;
} RlamcSample;

// Fixed draws over the entire move list, in input order. With leaf_samples
// zero these are ordinary RLAMC rollouts. Otherwise fix the move at the
// first level's last_ply and average fresh continuations from that position.
// As with simulate(), pass inference args or a precomputed result when
// requesting inference. The caller owns the returned array indexed
// by draw * move_count + move_index. Errors and interruption return NULL.
RlamcSample *rlamc_paired_simulate(const SimArgs *root, int draws,
                                   int leaf_samples, ErrorStack *errors);
#endif
