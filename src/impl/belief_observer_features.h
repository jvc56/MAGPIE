// A port of ZeroBerry's (https://github.com/int3/zeroberry, by Jez Ng)
// observer network inputs: it follows ZeroBerry's Python (MIT License; see
// src/ent/belief_net.h) and was written with reference to its C engine
// adapter (csrc/, GPL-3.0-or-later), which builds the same inputs from MAGPIE.

#ifndef BELIEF_OBSERVER_FEATURES_H
#define BELIEF_OBSERVER_FEATURES_H

#include "../ent/belief_net.h"
#include "../ent/game.h"
#include "../ent/observer_net.h"
#include "belief_features.h"
#include <stdbool.h>
#include <stdint.h>

// The inputs of the belief network's observer network (observer_net.h),
// built from a game.
//
// Counterfactual features 4 and 5 of the belief network ask, for each tile
// type the observer cannot see: had the mover held the tiles placed and one
// tile of that type, how far below that rack's best move is the move played,
// in win probability and in spread? The observer network scores every move of
// each of those racks. Here its positions and moves are built: the position
// before the move, with the mover on turn holding each rack in turn, and every
// placement, exchange and pass that rack has there.
//
// Like belief_features, this reads only what the observer can see: the board
// before the move, the scores, the tiles placed, and the observer's own rack.
// The mover's real rack is put back in the bag before anything is read.
//
// Nothing here calls the networks, so this file needs none of their code.

enum {
  // The counterfactual features the observer network gives.
  BELIEF_CF_WIN_REGRET = 4,
  BELIEF_CF_SPREAD_REGRET = 5,
  BELIEF_OBSERVER_CF = 6,
};

// The positions and moves of one move's counterfactual racks, and the scratch
// space to build them. Not shared between threads.
typedef struct BeliefObserverFeatures BeliefObserverFeatures;

BeliefObserverFeatures *belief_observer_features_create(void);
void belief_observer_features_destroy(BeliefObserverFeatures *features);

// Builds the positions and moves for a guess at what the player of the
// record's last move kept. input is one that belief_features_fill_position
// has filled for that guess: its unseen tiles say which racks to try and its
// my_rack is the observer's rack. game_before is the position the move was
// made from, with its mover on turn; its board, scores, scoreless turns and
// lexicon are read, and neither rack.
//
// Returns the number of positions: one for each tile type the observer cannot
// see, in ascending order of tile type. Returns 0, with nothing built, for a
// move that has no counterfactual racks (anything but a placement of 1 to 6
// tiles), for a game the network does not fit, and for tiles that cannot be
// drawn (an input that does not belong to this record and game).
int belief_observer_features_build(BeliefObserverFeatures *features,
                                   const BeliefRecord *record,
                                   const Game *game_before,
                                   const BeliefNetInput *input);

// What the last build made, as observer_net_score reads it. The moves of a
// position are together, in position order. The pointers are valid until the
// next build.
const ObserverPositions *
belief_observer_features_get_positions(const BeliefObserverFeatures *features);
const ObserverMoves *
belief_observer_features_get_moves(const BeliefObserverFeatures *features);

// The tile type added to the tiles placed to make the rack of a position.
int belief_observer_features_get_tile(const BeliefObserverFeatures *features,
                                      int position_idx);

// The index of the first move of a position; with position_idx the number of
// positions, the number of moves.
int belief_observer_features_get_first_move(
    const BeliefObserverFeatures *features, int position_idx);

// The move actually played, as an index among the moves of a position
// (counted from the position's first move), or -1 when that rack does not
// have it.
int belief_observer_features_get_played_move(
    const BeliefObserverFeatures *features, int position_idx);

// How many positions found the move played only by the square and letter of
// its one tile, because the record's move and the move generator name a play
// of one tile by different directions.
int belief_observer_features_get_num_renamed(
    const BeliefObserverFeatures *features);

#endif
