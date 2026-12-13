#ifndef NESTED_SIM_H
#define NESTED_SIM_H

#include "../ent/sim_args.h"
#include "../util/io_util.h"

typedef struct {
  int draws;
  int inner_iterations;
  int leaf_iterations;
  int width;
} NestedSimOptions;

typedef struct {
  double win_probability;
  double spread;
} NestedSimSample;

// Judge every move on the same draws. The game's off-turn rack specifies
// known tiles. Other sim search settings are replaced by fixed-budget,
// two-ply round robin. Keep the root player's rollout PAT, finish and utility
// settings.
// Returns a caller-owned array indexed by draw * move_count + move_index.
// Free with free(). An error or user interrupt returns NULL, never partial
// rows.
NestedSimSample *nested_simulate(const SimArgs *root,
                                 const NestedSimOptions *options,
                                 ErrorStack *error_stack);

#endif
