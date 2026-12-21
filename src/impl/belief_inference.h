// A port of ZeroBerry's (https://github.com/int3/zeroberry, by Jez Ng) belief
// inference, under its MIT License (see src/ent/belief_net.h).
//
// The whole of ZeroBerry's opponent-rack belief inference for one position:
// the inputs MAGPIE builds from a game (src/impl/belief_features.h and
// src/impl/belief_observer_features.h), the observer network
// (observer_net.h) for counterfactual features 4 and 5, the belief network
// (belief_net.h), and the distribution over the tiles the mover kept.
//
// This file is the one place that calls both MAGPIE and the networks
// (src/ent/belief_net.h and src/ent/observer_net.h). belief_sim.h runs it
// for a sim's inference.
//
// A caller that plays through a game keeps a BeliefRecord, as
// belief_features.h describes, and asks for a guess after a move:
//
//   BeliefInference *inference =
//       belief_inference_create(belief_net, observer_net, num_threads);
//   belief_record_reset(&record, game);            at the first position
//   for each move:
//     belief_record_add_move(&record, game, move);  before it is played
//     game_copy(game_before, game);                 if it is to be guessed from
//     play the move
//     if (belief_inference_run(inference, &record, game_before, game,
//                              uniform_weight, &guess)) {
//       belief_dist_marginals(&guess.kept, mean, present);
//       belief_guess_sample(&guess, &rng, count, kept, exchanged);
//     }
//
// The networks are only read, and may be shared between threads. A
// BeliefInference is scratch space, one for each thread that guesses.
#ifndef BELIEF_INFERENCE_H
#define BELIEF_INFERENCE_H

#include "../ent/belief_net.h"
#include "../ent/game.h"
#include "../ent/observer_net.h"
#include "belief_features.h"
#include "belief_observer_features.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct BeliefInference BeliefInference;

// A guess at the tiles the player of the last move kept and, for an
// exchange, at the tiles thrown back.
//
// The guess is a mixture of two worlds, as ZeroBerry samples it: with chance
// uniform_weight the hidden tiles are a uniform draw from the unseen tiles,
// and otherwise they are drawn from the network's distribution. In either
// world the tiles thrown back are drawn after the tiles kept, from the unseen
// tiles less the tiles kept: uniformly in the uniform world, and from the
// network's exchange potentials in the other.
typedef struct BeliefGuess {
  BeliefNetInput input;
  BeliefNetOutput output;
  // Tiles of the mover's rack that stayed on it, and that went into the bag.
  int num_kept;
  int num_exchanged;
  double uniform_weight;
  // The tiles kept, over both worlds: its marginals, log probabilities and
  // samples are those of the guess. Always prepared.
  BeliefDist kept;
  // The tiles kept in the network's world and in the uniform world. Prepared
  // only for an exchange, where the tiles thrown back depend on the world.
  BeliefDist kept_model;
  BeliefDist kept_uniform;
} BeliefGuess;

// observer_net may be NULL: counterfactual features 4 and 5 are then left at
// zero, which is not what the belief network was trained with. num_threads is
// the number of threads the observer network's positions are spread over.
BeliefInference *belief_inference_create(const BeliefNet *belief_net,
                                         const ObserverNet *observer_net,
                                         int num_threads);
void belief_inference_destroy(BeliefInference *inference);
void belief_inference_set_num_threads(BeliefInference *inference,
                                      int num_threads);

// The observer network's inputs of the last call that built them, for
// checking them.
const BeliefObserverFeatures *
belief_inference_get_observer_features(const BeliefInference *inference);

// The observer network's scores of the moves of those inputs, in the order of
// the moves, once belief_inference_fill_observer_counterfactuals or
// belief_inference_run has scored them.
void belief_inference_get_observer_scores(const BeliefInference *inference,
                                          const float **q_wp,
                                          const float **q_sp);

// Fills counterfactual features 4 and 5 of an input that belief_features_fill
// has filled, for the record's last move made from game_before: the regrets,
// in win probability and in spread, of the move played against the best move
// of each counterfactual rack. They stay zero for a move without
// counterfactual racks, for a network with fewer than six counterfactual
// features, and for a rack that does not have the move played. Returns false
// when the observer network could not score the moves (no memory).
bool belief_inference_fill_observer_counterfactuals(BeliefInference *inference,
                                                    const BeliefRecord *record,
                                                    const Game *game_before,
                                                    BeliefNetInput *input);

// The whole inference for the record's last move. game_before is the
// position it was made from, with its mover on turn, and game_after the
// position after it, with the observer on turn holding a rack the game knows
// in full. uniform_weight is the chance of the uniform world (ZeroBerry uses
// 154 / 1024).
//
// Returns false, leaving the guess unusable, when there is nothing to guess
// (see belief_features_fill_position) or the networks could not be run.
// ZeroBerry also guesses only while the bag after the move has at least one
// tile; that is left to the caller (record->bag_size).
bool belief_inference_run(BeliefInference *inference,
                          const BeliefRecord *record, const Game *game_before,
                          const Game *game_after, double uniform_weight,
                          BeliefGuess *guess);

// The distribution over the tiles thrown back given the tiles kept, in the
// network's world or in the uniform world. False when the guess is not of an
// exchange or the tiles kept leave too few unseen tiles.
bool belief_guess_prepare_exchanged(const BeliefGuess *guess,
                                    const uint8_t kept[BELIEF_TILES],
                                    bool uniform_world, BeliefDist *dist);

// Draws `count` worlds: the tiles kept in kept[world * BELIEF_TILES ...] and,
// for an exchange, the tiles thrown back in exchanged[...] (all zero for
// other moves; exchanged may be NULL). `rng` is the caller's state, any
// nonzero seed. Each world is drawn independently; worlds that keep the same
// tiles share the work of preparing their exchange distribution, so drawing
// many at once is faster than one at a time.
void belief_guess_sample(const BeliefGuess *guess, uint64_t *rng, int count,
                         uint8_t *kept, uint8_t *exchanged);

// Exact log probability of the tiles kept and, for an exchange, the tiles
// thrown back (ignored for other moves; may then be NULL). An outcome that
// cannot happen has a log probability of -1e300 or less, as
// belief_dist_log_prob gives it.
double belief_guess_log_prob(const BeliefGuess *guess,
                             const uint8_t kept[BELIEF_TILES],
                             const uint8_t exchanged[BELIEF_TILES]);

#endif
