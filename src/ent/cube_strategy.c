#include "cube_strategy.h"

#include "../def/cube_strategy_defs.h"
#include <math.h>
#include <stdbool.h>
#include <stddef.h>

// Where a value lies between two neighbours of a table: at index and the next,
// share of the way to the next.
typedef struct CubeStrategySpot {
  int index;
  double share;
} CubeStrategySpot;

// How far a rack typically moves the log odds of the public chance, over all
// bags. In the games the strategy was trained on it is from 0.4 with a full bag
// to 1.1 with a few tiles left.
static const double CUBE_STRATEGY_RACK_DEVIATION = 0.6;

// The spot of a bag among the rising sizes a table has entries for. Bags beyond
// either end are at that end.
static CubeStrategySpot cube_strategy_find_bag(const int *bags,
                                               const int num_bags,
                                               const int bag_letters) {
  int index = 0;
  while (index < num_bags - 2 && bag_letters >= bags[index + 1]) {
    index++;
  }
  const double share = (double)(bag_letters - bags[index]) /
                       (double)(bags[index + 1] - bags[index]);
  return (CubeStrategySpot){.index = index,
                            .share = fmin(fmax(share, 0.0), 1.0)};
}

// The spot of steps, a number of steps from the first of num_nodes.
static CubeStrategySpot cube_strategy_find_node(const double steps,
                                                const int num_nodes) {
  const double clamped_steps = fmin(fmax(steps, 0.0), num_nodes - 1);
  const int index = (int)fmin(floor(clamped_steps), num_nodes - 2);
  return (CubeStrategySpot){.index = index, .share = clamped_steps - index};
}

static double cube_strategy_mix(const double below, const double above,
                                const double share) {
  return below + share * (above - below);
}

// The chance whose log odds are the sum of the features by their weights, which
// depend on the bag. weights has a row of num_features for each of
// CUBE_WIN_CHANCE_BAGS.
static double cube_strategy_get_win_chance(const double *features,
                                           const int num_features,
                                           const double *weights,
                                           const int bag_letters) {
  const CubeStrategySpot bag = cube_strategy_find_bag(
      CUBE_WIN_CHANCE_BAGS, CUBE_WIN_CHANCE_NUM_BAGS, bag_letters);
  const double *weights_below =
      weights + (ptrdiff_t)bag.index * (ptrdiff_t)num_features;
  const double *weights_above = weights_below + num_features;
  double log_odds = 0.0;
  for (int feature_idx = 0; feature_idx < num_features; feature_idx++) {
    log_odds += features[feature_idx] *
                cube_strategy_mix(weights_below[feature_idx],
                                  weights_above[feature_idx], bag.share);
  }
  return 1.0 / (1.0 + exp(-log_odds));
}

static double get_cube(const double value) { return value * value * value; }

// The features are in hundreds of points, and cubes are divided by 10, as they
// were when the weights were fitted (notes/doubling_cube/prep.py).
enum { CUBE_STRATEGY_POINTS_PER_UNIT = 100, CUBE_STRATEGY_CUBE_DIVISOR = 10 };

double cube_strategy_get_public_win_chance(const double doubler_lead,
                                           const int bag_letters) {
  const double lead = doubler_lead / CUBE_STRATEGY_POINTS_PER_UNIT;
  const double features[CUBE_WIN_CHANCE_NUM_PUBLIC_FEATURES] = {
      1.0, lead, get_cube(lead) / CUBE_STRATEGY_CUBE_DIVISOR};
  return cube_strategy_get_win_chance(
      features, CUBE_WIN_CHANCE_NUM_PUBLIC_FEATURES,
      &CUBE_WIN_CHANCE_PUBLIC_WEIGHTS[0][0], bag_letters);
}

double
cube_strategy_get_doubler_win_chance(const double doubler_lead,
                                     const int bag_letters,
                                     const CubeStrategyRack *doubler_rack) {
  const double lead = doubler_lead / CUBE_STRATEGY_POINTS_PER_UNIT;
  const double score = doubler_rack->score / CUBE_STRATEGY_POINTS_PER_UNIT;
  const double leave_value =
      doubler_rack->leave_value / CUBE_STRATEGY_POINTS_PER_UNIT;
  const bool has_blank = doubler_rack->num_blanks > 0;
  const double features[CUBE_WIN_CHANCE_NUM_DOUBLER_FEATURES] = {
      1.0,
      lead,
      get_cube(lead) / CUBE_STRATEGY_CUBE_DIVISOR,
      score,
      leave_value,
      score * score,
      get_cube(lead + score) / CUBE_STRATEGY_CUBE_DIVISOR,
      leave_value * fabs(leave_value),
      has_blank ? 1.0 : 0.0,
      doubler_rack->num_blanks > 1 ? 1.0 : 0.0,
      doubler_rack->is_bingo ? 1.0 : 0.0,
      has_blank ? lead : 0.0};
  return cube_strategy_get_win_chance(
      features, CUBE_WIN_CHANCE_NUM_DOUBLER_FEATURES,
      &CUBE_WIN_CHANCE_DOUBLER_WEIGHTS[0][0], bag_letters);
}

double
cube_strategy_get_win_chance_against(const double doubler_lead,
                                     const int bag_letters,
                                     const CubeStrategyRack *opponent_rack) {
  const double lead = doubler_lead / CUBE_STRATEGY_POINTS_PER_UNIT;
  const double equity = (opponent_rack->score + opponent_rack->leave_value) /
                        CUBE_STRATEGY_POINTS_PER_UNIT;
  const bool has_blank = opponent_rack->num_blanks > 0;
  const double features[CUBE_WIN_CHANCE_NUM_OPPONENT_FEATURES] = {
      1.0,
      lead,
      get_cube(lead) / CUBE_STRATEGY_CUBE_DIVISOR,
      equity,
      equity * equity,
      get_cube(lead - equity) / CUBE_STRATEGY_CUBE_DIVISOR,
      has_blank ? 1.0 : 0.0,
      opponent_rack->num_blanks > 1 ? 1.0 : 0.0,
      opponent_rack->is_bingo ? 1.0 : 0.0,
      has_blank ? lead : 0.0};
  return cube_strategy_get_win_chance(
      features, CUBE_WIN_CHANCE_NUM_OPPONENT_FEATURES,
      &CUBE_WIN_CHANCE_OPPONENT_WEIGHTS[0][0], bag_letters);
}

double cube_strategy_get_log_odds(const double win_chance) {
  const double clamped_win_chance =
      fmin(fmax(win_chance, CUBE_STRATEGY_MIN_WIN_CHANCE),
           1.0 - CUBE_STRATEGY_MIN_WIN_CHANCE);
  return log(clamped_win_chance / (1.0 - clamped_win_chance));
}

double cube_strategy_get_chance_from_log_odds(const double log_odds) {
  return 1.0 / (1.0 + exp(-log_odds));
}

// The probability a character of the tables stands for: 0-9, A-Z and then a-z,
// from never to always.
static double cube_strategy_decode(const char code) {
  int level = 0;
  if (code <= '9') {
    level = code - '0';
  } else if (code <= 'Z') {
    level = code - 'A' + 10;
  } else {
    level = code - 'a' + 36;
  }
  return (double)level / CUBE_STRATEGY_MAX_LEVEL;
}

// The probability a table gives, between its entries for the bag, for the log
// odds of the public chance, and for how far the player's rack moves them.
static double cube_strategy_get_probability(const cube_strategy_table_t table,
                                            const int bag_letters,
                                            const double public_win_chance,
                                            const double win_chance) {
  const double public_log_odds = cube_strategy_get_log_odds(public_win_chance);
  const double rack_log_odds =
      cube_strategy_get_log_odds(win_chance) - public_log_odds;
  const CubeStrategySpot spots[] = {
      cube_strategy_find_bag(CUBE_STRATEGY_BAGS, CUBE_STRATEGY_NUM_BAGS,
                             bag_letters),
      cube_strategy_find_node((public_log_odds + CUBE_STRATEGY_PUBLIC_RANGE) *
                                  CUBE_STRATEGY_STEPS_PER_UNIT,
                              CUBE_STRATEGY_NUM_PUBLIC_NODES),
      cube_strategy_find_node((rack_log_odds + CUBE_STRATEGY_RACK_RANGE) *
                                  CUBE_STRATEGY_STEPS_PER_UNIT,
                              CUBE_STRATEGY_NUM_RACK_NODES)};
  double probability = 0.0;
  for (int bag_step = 0; bag_step < 2; bag_step++) {
    for (int public_step = 0; public_step < 2; public_step++) {
      for (int rack_step = 0; rack_step < 2; rack_step++) {
        const double weight =
            (bag_step == 1 ? spots[0].share : 1.0 - spots[0].share) *
            (public_step == 1 ? spots[1].share : 1.0 - spots[1].share) *
            (rack_step == 1 ? spots[2].share : 1.0 - spots[2].share);
        probability +=
            weight * cube_strategy_decode(
                         CUBE_STRATEGY_TABLES[table][spots[0].index + bag_step]
                                             [spots[1].index + public_step]
                                             [spots[2].index + rack_step]);
      }
    }
  }
  // The weights add up to 1 only up to rounding.
  return fmin(probability, 1.0);
}

double cube_strategy_get_double_probability(const bool is_redouble,
                                            const int bag_letters,
                                            const double public_win_chance,
                                            const double win_chance) {
  return cube_strategy_get_probability(
      is_redouble ? CUBE_STRATEGY_REDOUBLE : CUBE_STRATEGY_FIRST_DOUBLE,
      bag_letters, public_win_chance, win_chance);
}

double cube_strategy_get_accept_probability(const bool is_redouble,
                                            const int bag_letters,
                                            const double public_win_chance,
                                            const double win_chance) {
  return cube_strategy_get_probability(
      is_redouble ? CUBE_STRATEGY_ACCEPT_REDOUBLE
                  : CUBE_STRATEGY_ACCEPT_FIRST_DOUBLE,
      bag_letters, public_win_chance, win_chance);
}

static CubeStrategyRackSpread
cube_strategy_get_rack_spread(const cube_strategy_table_t table,
                              const int bag_letters,
                              const double public_win_chance) {
  const double public_log_odds = cube_strategy_get_log_odds(public_win_chance);
  double total_weight = 0.0;
  double sum = 0.0;
  double sum_of_squares = 0.0;
  for (int node = 0; node < CUBE_STRATEGY_NUM_RACK_NODES; node++) {
    const double rack_log_odds =
        (double)node / CUBE_STRATEGY_STEPS_PER_UNIT - CUBE_STRATEGY_RACK_RANGE;
    const double deviations = rack_log_odds / CUBE_STRATEGY_RACK_DEVIATION;
    const double weight = exp(-deviations * deviations / 2.0);
    const double win_chance =
        1.0 / (1.0 + exp(-(public_log_odds + rack_log_odds)));
    const double probability = cube_strategy_get_probability(
        table, bag_letters, public_win_chance, win_chance);
    total_weight += weight;
    sum += weight * probability;
    sum_of_squares += weight * probability * probability;
  }
  const double mean = sum / total_weight;
  return (CubeStrategyRackSpread){
      .mean = mean,
      .standard_deviation =
          sqrt(fmax(sum_of_squares / total_weight - mean * mean, 0.0))};
}

CubeStrategyRackSpread
cube_strategy_get_double_rack_spread(const bool is_redouble,
                                     const int bag_letters,
                                     const double public_win_chance) {
  return cube_strategy_get_rack_spread(is_redouble ? CUBE_STRATEGY_REDOUBLE
                                                   : CUBE_STRATEGY_FIRST_DOUBLE,
                                       bag_letters, public_win_chance);
}

CubeStrategyRackSpread
cube_strategy_get_accept_rack_spread(const bool is_redouble,
                                     const int bag_letters,
                                     const double public_win_chance) {
  return cube_strategy_get_rack_spread(is_redouble
                                           ? CUBE_STRATEGY_ACCEPT_REDOUBLE
                                           : CUBE_STRATEGY_ACCEPT_FIRST_DOUBLE,
                                       bag_letters, public_win_chance);
}
