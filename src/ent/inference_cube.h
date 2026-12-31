#ifndef INFERENCE_CUBE_H
#define INFERENCE_CUBE_H

#include "cube_strategy.h"
#include "game.h"
#include <stdbool.h>

// What the target of an inference did with the doubling cube while they held
// the rack of the play that is inferred. The default, all zero, says nothing
// about it.
typedef struct InferenceCubeAction {
  // At the start of the turn of the play: whether the rules let the target
  // double, whether they did, and whether they held the cube before that,
  // which was otherwise in the middle. A double was accepted, as the game went
  // on.
  bool could_double;
  bool doubled;
  bool is_redouble;
  // On the turn before: whether the target accepted a double, whether the
  // doubler held the cube before that, and the position it was made in, before
  // the doubler's play. With a game history the inference finds that position
  // itself, from the event of the doubler's turn. Borrowed.
  bool accepted;
  bool accepted_redouble;
  const Game *accepted_position;
  int accepted_event_index;
} InferenceCubeAction;

typedef enum {
  INFERENCE_CUBE_DOUBLED,
  INFERENCE_CUBE_DID_NOT_DOUBLE,
  INFERENCE_CUBE_ACCEPTED,
} inference_cube_decision_t;

// How likely a rack makes one decision of the target's in a softmax inference:
// a mixture of MAGPIE's own cube strategy, which goes by the rack, and of a
// player who decides alike with any rack. trust is the strategy's share, so
// that no rack is ruled out by a strategy the target may not follow. Read-only
// during an inference.
typedef struct InferenceCubeModel {
  inference_cube_decision_t decision;
  bool is_redouble;
  // The doubler's lead in points and chance of winning as everyone knows it,
  // and the tiles in the bag.
  double doubler_lead;
  double public_win_chance;
  int bag_letters;
  double trust;
  // How often a player who doesn't go by the rack doubles, or accepts.
  double base_rate;
} InferenceCubeModel;

// Sets up the model of a decision in a position with at least one tile in the
// bag. Returns false when the decision says nothing: trust is 0, or in this
// position the strategy decides about alike with any rack.
bool inference_cube_model_fill(InferenceCubeModel *model,
                               inference_cube_decision_t decision,
                               bool is_redouble, double doubler_lead,
                               int bag_letters, double trust);

// The probability of the decision with target_rack: for a double, its best
// play in the position, and for an answer to one, the best play it would have
// if it were the target's turn.
double inference_cube_model_get_likelihood(const InferenceCubeModel *model,
                                           const CubeStrategyRack *target_rack);

#endif
