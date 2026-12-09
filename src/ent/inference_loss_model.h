#ifndef INFERENCE_LOSS_MODEL_H
#define INFERENCE_LOSS_MODEL_H

#include "../def/letter_distribution_defs.h"
#include "../ent/rack.h"
#include <math.h>

// A replacement for the static loss of a rack in a softmax inference of a
// tile placement (see inference_steer.h, which fits it): a linear function of
// the static loss, of the number of each tile kept, and of which pairs of
// tiles were kept. Losses are in points. Read-only during an inference.
typedef struct InferenceLossModel {
  double intercept;
  double slope;
  // A rack whose static loss is above this keeps its static loss.
  double clip;
  double letter[MAX_ALPHABET_SIZE];
  // One term for each distinct unordered pair of tiles kept: pair[first]
  // [second] with first <= second, and first == second for a leave with two
  // or more of that tile.
  double pair[MAX_ALPHABET_SIZE][MAX_ALPHABET_SIZE];
} InferenceLossModel;

// The model's loss, in points and never below 0, of a rack that kept leave
// and whose static loss is static_loss points.
static inline double
inference_loss_model_get_loss(const InferenceLossModel *model,
                              const Rack *leave, int ld_size,
                              double static_loss) {
  if (static_loss > model->clip) {
    return static_loss;
  }
  double loss = model->intercept + (model->slope * static_loss);
  for (int first_ml = 0; first_ml < ld_size; first_ml++) {
    const int first_count = rack_get_letter(leave, first_ml);
    if (first_count == 0) {
      continue;
    }
    loss += model->letter[first_ml] * first_count;
    if (first_count > 1) {
      loss += model->pair[first_ml][first_ml];
    }
    for (int second_ml = first_ml + 1; second_ml < ld_size; second_ml++) {
      if (rack_get_letter(leave, second_ml) > 0) {
        loss += model->pair[first_ml][second_ml];
      }
    }
  }
  return fmax(0.0, loss);
}

#endif
