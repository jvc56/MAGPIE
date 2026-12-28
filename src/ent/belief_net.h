// Ported to C from ZeroBerry (https://github.com/int3/zeroberry), by Jez Ng:
// the belief network of its Python (zeroberry/), and the weights it reads,
// which are ZeroBerry's trained checkpoints. Both are under ZeroBerry's MIT
// License, whose notice follows. MAGPIE's own changes are under MAGPIE's
// license.
//
// MIT License
//
// Copyright (c) 2026 Jez Ng
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to
// deal in the Software without restriction, including without limitation the
// rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
// sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
// FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
// IN THE SOFTWARE.
//
// ZeroBerry's opponent-rack belief network, in C.
//
// The network reads a position after the opponent's move (public information
// only) and gives a distribution over the tiles the opponent kept: a mixture
// of count models over the 27 tile types, normalised exactly by a small
// dynamic program so that every outcome is a legal draw from the unseen tiles.
//
// This file is the network and the distribution. The features it reads
// (the history of opponent moves and the per-tile counterfactual features)
// are built by the caller.
#ifndef BELIEF_NET_H
#define BELIEF_NET_H

#include <stdint.h>

enum {
  BELIEF_SQUARES = 225,
  BELIEF_TILES = 27, // blank, then A to Z
  BELIEF_MAX_KEEP = 7,
  BELIEF_SCALARS = 12,
  BELIEF_HIST_FEATS = 36,
  BELIEF_MAX_HIST = 16,
  BELIEF_MAX_CF = 8,
  BELIEF_MAX_MIX = 8, // mixture components, the uniform one included
};

typedef struct BeliefNet BeliefNet;

typedef struct BeliefNetInput {
  uint8_t board_tiles[BELIEF_SQUARES]; // 0 empty, 1 to 26 a letter
  uint8_t board_is_blank[BELIEF_SQUARES];
  uint8_t last_placed[BELIEF_SQUARES]; // squares the opponent's move filled
  uint8_t unseen[BELIEF_TILES];        // tiles the observer cannot see
  uint8_t my_rack[BELIEF_TILES];       // the observer's rack
  float scalars[BELIEF_SCALARS];
  float hist[BELIEF_MAX_HIST * BELIEF_HIST_FEATS]; // most recent first
  float cf[BELIEF_TILES * BELIEF_MAX_CF];          // [tile][cf_dim]
} BeliefNetInput;

// Log-potentials of the mixture. Component 0 is the uniform draw when the
// network has one (its potentials are zero).
typedef struct BeliefNetOutput {
  int num_mix;
  float pi_logits[BELIEF_MAX_MIX];
  float f_keep[BELIEF_MAX_MIX][BELIEF_TILES][BELIEF_MAX_KEEP + 1];
  float f_exch[BELIEF_MAX_MIX][BELIEF_TILES][BELIEF_MAX_KEEP + 1];
} BeliefNetOutput;

// Returns NULL and sets *error (a static string) when the file cannot be used.
BeliefNet *belief_net_load(const char *path, const char **error);
void belief_net_free(BeliefNet *net);
int belief_net_hist_len(const BeliefNet *net);
int belief_net_cf_dim(const BeliefNet *net);

void belief_net_forward(const BeliefNet *net, const BeliefNetInput *in,
                        BeliefNetOutput *out);

// The distribution over `keep` tiles drawn from `unseen`, for one set of
// potentials (f_keep or f_exch) of `out`, mixed with a uniform draw of weight
// `uniform_weight` as a hedge. Prepared once, then queried or sampled.
typedef struct BeliefDist {
  int keep;
  int num_mix;
  uint8_t unseen[BELIEF_TILES];
  double pi[BELIEF_MAX_MIX]; // with the hedge folded into the uniform part
  // w[m][t][c]: log C(unseen_t, c) + potential, or -inf when c is too many.
  double w[BELIEF_MAX_MIX][BELIEF_TILES][BELIEF_MAX_KEEP + 1];
  // prefix[m][t][j]: log of the total weight of tile types 0..t-1 holding j.
  double prefix[BELIEF_MAX_MIX][BELIEF_TILES + 1][BELIEF_MAX_KEEP + 1];
} BeliefDist;

// False when `keep` tiles cannot be drawn from `unseen`.
int belief_dist_prepare(
    BeliefDist *dist, const BeliefNetOutput *out,
    const float f[BELIEF_MAX_MIX][BELIEF_TILES][BELIEF_MAX_KEEP + 1],
    const uint8_t unseen[BELIEF_TILES], int keep, double uniform_weight);

// Conditions a prepared distribution on its outcome holding at least
// at_least[t] tiles of each type t: outcomes with fewer have no chance, and
// the rest keep their chances in proportion. Exact: each component's
// potentials rule out the smaller counts and its weight is scaled by the
// chance it gave the outcomes that remain. Returns false, leaving the
// distribution unusable, when no outcome holds the tiles.
int belief_dist_require(BeliefDist *dist, const uint8_t at_least[BELIEF_TILES]);

// Exact expected count of each tile type among the kept tiles, and the exact
// chance that it is there at least once.
void belief_dist_marginals(const BeliefDist *dist, double mean[BELIEF_TILES],
                           double present[BELIEF_TILES]);

// Exact log probability of one set of kept tiles.
double belief_dist_log_prob(const BeliefDist *dist,
                            const uint8_t counts[BELIEF_TILES]);

// Draws one set of kept tiles. `rng` is the caller's state, any nonzero seed.
void belief_dist_sample(const BeliefDist *dist, uint64_t *rng,
                        uint8_t counts[BELIEF_TILES]);

#endif
