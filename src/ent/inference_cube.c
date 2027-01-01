#include "inference_cube.h"

#include "cube_strategy.h"
#include <math.h>
#include <stdbool.h>

// The most trust in the strategy. It never doubles with some racks and always
// with others, so full trust could rule out every rack.
static const double INFERENCE_CUBE_MAX_TRUST = 0.99;

// The base rate stays this far from never and always.
static const double INFERENCE_CUBE_MIN_BASE_RATE = 0.05;

// Where the strategy's probability varies less than this from rack to rack, a
// decision says next to nothing.
static const double INFERENCE_CUBE_MIN_DEVIATION = 0.01;

bool inference_cube_model_fill(InferenceCubeModel *model,
                               const inference_cube_decision_t decision,
                               const bool is_redouble,
                               const double doubler_lead, const int bag_letters,
                               const double trust) {
  if (trust <= 0.0) {
    return false;
  }
  const double public_win_chance =
      cube_strategy_get_public_win_chance(doubler_lead, bag_letters);
  const CubeStrategyRackSpread spread =
      decision == INFERENCE_CUBE_ACCEPTED
          ? cube_strategy_get_accept_rack_spread(is_redouble, bag_letters,
                                                 public_win_chance)
          : cube_strategy_get_double_rack_spread(is_redouble, bag_letters,
                                                 public_win_chance);
  if (spread.standard_deviation < INFERENCE_CUBE_MIN_DEVIATION) {
    return false;
  }
  *model = (InferenceCubeModel){
      .decision = decision,
      .is_redouble = is_redouble,
      .doubler_lead = doubler_lead,
      .public_win_chance = public_win_chance,
      .bag_letters = bag_letters,
      .trust = fmin(trust, INFERENCE_CUBE_MAX_TRUST),
      .base_rate = fmin(fmax(spread.mean, INFERENCE_CUBE_MIN_BASE_RATE),
                        1.0 - INFERENCE_CUBE_MIN_BASE_RATE)};
  return true;
}

double
inference_cube_model_get_likelihood(const InferenceCubeModel *model,
                                    const CubeStrategyRack *target_rack) {
  double strategy_probability;
  if (model->decision == INFERENCE_CUBE_ACCEPTED) {
    strategy_probability = cube_strategy_get_accept_probability(
        model->is_redouble, model->bag_letters, model->public_win_chance,
        cube_strategy_get_win_chance_against(model->doubler_lead,
                                             model->bag_letters, target_rack));
  } else {
    strategy_probability = cube_strategy_get_double_probability(
        model->is_redouble, model->bag_letters, model->public_win_chance,
        cube_strategy_get_doubler_win_chance(model->doubler_lead,
                                             model->bag_letters, target_rack));
  }
  // Of a double, or of accepting one.
  const double probability = model->trust * strategy_probability +
                             (1.0 - model->trust) * model->base_rate;
  return model->decision == INFERENCE_CUBE_DID_NOT_DOUBLE ? 1.0 - probability
                                                          : probability;
}
