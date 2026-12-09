#ifndef INFERENCE_STEER_H
#define INFERENCE_STEER_H

#include "../ent/game.h"
#include "../ent/inference_loss_model.h"
#include "../ent/move.h"
#include "../ent/rack.h"
#include "../ent/thread_control.h"
#include <stdint.h>

// Sim steering of a softmax inference.
//
// A softmax inference weighs each rack the target might have held by
// exp(-loss / temperature), where loss is how much static equity the play
// they made gives up against that rack's best static play. A player who
// simulates does not choose by static equity, so the static loss is only a
// stand-in for what the play cost them.
//
// Steering measures that cost for a sample of the racks. For each, a short
// simulation of the rack's best static plays and of the play made gives the
// play's loss by simulation: the best of those plays' mean results less the
// play's own. A ridge regression of that loss on the static loss, the tiles
// kept and the pairs of tiles kept then gives every rack a loss
// (InferenceLossModel), which the inference uses in place of the static one.
//
// Only tile placements that keep some tiles are steered. The fit depends on
// the seed and not on the number of threads, unless a time limit cuts it
// short.

typedef struct InferenceSteerArgs {
  // The position before the target's play, with the target on turn. Its
  // racks are not used.
  const Game *game;
  int target_index;
  // The play, a tile placement.
  const Move *target_move;
  // The tiles of the target's rack that are known: the tiles played and any
  // others the inference takes as known.
  const Rack *target_played_tiles;
  const Rack *target_known_rack;
  // The tiles known to be on the other player's rack, which the target's
  // racks are not drawn from.
  const Rack *nontarget_known_rack;
  // The number of racks sampled, and the number of rollouts of each of a
  // rack's plays.
  int num_racks;
  int num_rollouts;
  int num_threads;
  uint64_t seed;
  // The most time the sampling may take, or 0 for no limit. A fit that runs
  // out of time is made on the racks sampled by then if they are at least
  // half of num_racks, and otherwise not made.
  double time_limit_seconds;
  ThreadControl *thread_control;
} InferenceSteerArgs;

// Fits model to the target's play. Returns the number of racks it was fitted
// on, or 0 when there were too few, the fit failed, it ran out of time or it
// was interrupted: the model must then not be used.
int inference_steer_fit(const InferenceSteerArgs *args,
                        InferenceLossModel *model);

#endif
