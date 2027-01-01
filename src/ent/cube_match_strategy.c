#include "cube_match_strategy.h"

#include "../util/io_util.h"
#include "cube.h"
#include "cube_strategy.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The stakes that may be doubled, as powers of two. Doubling a higher one
  // can't matter in a match to CUBE_MATCH_MAX_TARGET.
  CUBE_MATCH_NUM_STAKES = 8,
  CUBE_MATCH_MAX_TURNS = 22,
  // The lead in the model, in typical swings of one turn: the nodes are a
  // quarter of one apart, with a tied game in the middle.
  CUBE_MATCH_NODES_PER_SWING = 4,
  CUBE_MATCH_TIED_NODE = 60,
  CUBE_MATCH_NUM_NODES = 2 * CUBE_MATCH_TIED_NODE + 1,
  // The swings of a turn are two nodes apart.
  CUBE_MATCH_NODES_PER_STEP = 2,
  CUBE_MATCH_MAX_STEP = 8,
  CUBE_MATCH_NUM_STEPS = 2 * CUBE_MATCH_MAX_STEP + 1,
  // Where the cube is: with one of the players, whose index this otherwise is.
  // In the middle, both may use it, and it counts as place 0.
  CUBE_MATCH_NUM_PLACES = 2,
  // Targets whose chances of winning the match are listed.
  CUBE_MATCH_NUM_LISTED_TARGETS = 12,
  CUBE_MATCH_NUM_LISTED_NEEDS = 10,
};

static_assert(1 << CUBE_MATCH_NUM_STAKES > 2 * CUBE_MATCH_MAX_TARGET - 1,
              "doubling a stake beyond the model's could matter");

// The turns left, from the tiles in the bag: those that leave it in a turn, and
// those on the racks that count as if they were in it.
static const double CUBE_MATCH_TILES_PER_TURN = 4.5;
static const int CUBE_MATCH_RACK_TILES = 10;

// A doubler in the model gains next to nothing at some chances near 0 and 1,
// which are then no reason to double or not to.
static const double CUBE_MATCH_MIN_DOUBLE_CHANCE = 0.02;
static const double CUBE_MATCH_MAX_DOUBLE_CHANCE = 0.97;
static const double CUBE_MATCH_MIN_GAIN = 1e-7;
static const double CUBE_MATCH_MIN_ACCEPT_GAIN = 1e-9;
static const double CUBE_MATCH_MIN_MODEL_CHANCE = 1e-4;

// The log odds up to which a double is accepted that no chance makes the other
// player decline.
static const double CUBE_MATCH_ALWAYS_ACCEPT_TO = 9.0;

// The least log odds between doubling and accepting, and the most that the
// distances below the accepting point may be stretched or shrunk.
static const double CUBE_MATCH_MIN_WINDOW = 0.3;
static const double CUBE_MATCH_MAX_STRETCH = 2.0;

// The chance of winning a match to target for a player who needs 1, 2 and so on
// up to target points, from solving the model for all scores together. With the
// cube's limit at 128.
static const double CUBE_MATCH_WIN_CHANCES
    [CUBE_MATCH_NUM_LISTED_TARGETS][CUBE_MATCH_NUM_LISTED_TARGETS] = {
        {0.50000},
        {0.66667, 0.50000},
        {0.75001, 0.63045, 0.50000},
        {0.79993, 0.71074, 0.59983, 0.50000},
        {0.83298, 0.75978, 0.66592, 0.58576, 0.50000},
        {0.85671, 0.79416, 0.71340, 0.64481, 0.57075, 0.50000},
        {0.87459, 0.81989, 0.74915, 0.68939, 0.62415, 0.56229, 0.50000},
        {0.88850, 0.83990, 0.77698, 0.72393, 0.66582, 0.61106, 0.55528,
         0.50000},
        {0.89961, 0.85587, 0.79921, 0.75147, 0.69910, 0.64986, 0.59955, 0.55003,
         0.50000},
        {0.90869, 0.86890, 0.81737, 0.77395, 0.72631, 0.68154, 0.63576, 0.59078,
         0.54525, 0.50000},
        {0.91625, 0.87975, 0.83248, 0.79266, 0.74895, 0.70789, 0.66589, 0.62465,
         0.58289, 0.54150, 0.50000},
        {0.92265, 0.88894, 0.84528, 0.80850, 0.76813, 0.73021, 0.69141, 0.65331,
         0.61474, 0.57653, 0.53822, 0.50000},
};

// In longer matches the chance falls evenly with the points needed, as if this
// many more were needed, but for the last few points: these are what needing 1,
// 2 and so on really counts as.
static const double CUBE_MATCH_EXTRA_NEED = 1.108;
static const double CUBE_MATCH_COUNTED_NEEDS[CUBE_MATCH_NUM_LISTED_NEEDS] = {
    2.0277, 2.9112, 4.0557, 5.0198,  6.0780,
    7.0720, 8.0891, 9.0876, 10.0992, 11.1010};

// The chances between which to double one stake.
typedef struct CubeMatchWindow {
  cube_match_double_t type;
  double double_from;
  double accept_to;
} CubeMatchWindow;

// By the turns left, less 1, and the stake.
typedef struct CubeMatchWindows {
  CubeMatchWindow windows[CUBE_MATCH_MAX_TURNS][CUBE_MATCH_NUM_STAKES];
} CubeMatchWindows;

struct CubeMatchStrategy {
  int target;
  CubeMatchWindows points_windows;
  // Both by the points the doubler needs, from 1 to 2 * target - 1, less 1.
  CubeMatchWindows *match_windows;
  double *win_chances;
};

// What winning and losing each stake is worth to player 0.
typedef struct CubeMatchPayoffs {
  double wins[CUBE_MATCH_NUM_STAKES + 1];
  double losses[CUBE_MATCH_NUM_STAKES + 1];
  // How many of the stakes may be doubled.
  int num_stakes;
} CubeMatchPayoffs;

// What the game is worth to player 0, by the player on turn, the stake, the
// cube's place and the lead.
typedef double cube_match_values_t[2][CUBE_MATCH_NUM_STAKES + 1]
                                  [CUBE_MATCH_NUM_PLACES][CUBE_MATCH_NUM_NODES];

// A game as a random walk of player 0's lead. Before each turn, the player who
// may double does so if that is better, and the other then does what is better
// for them.
typedef struct CubeMatchModel {
  double step_weights[CUBE_MATCH_NUM_STEPS];
  // With as many turns left as have been worked out, and with one more.
  cube_match_values_t values;
  cube_match_values_t next_values;
} CubeMatchModel;

static double cube_match_get_listed_win_chance(const int target,
                                               const int points_needed) {
  if (points_needed <= 0) {
    return 1.0;
  }
  if (points_needed >= 2 * target) {
    return 0.0;
  }
  if (points_needed > target) {
    return 1.0 -
           cube_match_get_listed_win_chance(target, 2 * target - points_needed);
  }
  if (target <= CUBE_MATCH_NUM_LISTED_TARGETS) {
    return CUBE_MATCH_WIN_CHANCES[target - 1][points_needed - 1];
  }
  const double counted_need = points_needed <= CUBE_MATCH_NUM_LISTED_NEEDS
                                  ? CUBE_MATCH_COUNTED_NEEDS[points_needed - 1]
                                  : points_needed + CUBE_MATCH_EXTRA_NEED;
  return 1.0 - counted_need / (2.0 * (target + CUBE_MATCH_EXTRA_NEED));
}

static void cube_match_model_init(CubeMatchModel *model) {
  double total_weight = 0.0;
  for (int step_idx = 0; step_idx < CUBE_MATCH_NUM_STEPS; step_idx++) {
    const double swings =
        (double)((step_idx - CUBE_MATCH_MAX_STEP) * CUBE_MATCH_NODES_PER_STEP) /
        CUBE_MATCH_NODES_PER_SWING;
    model->step_weights[step_idx] = exp(-swings * swings / 2.0);
    total_weight += model->step_weights[step_idx];
  }
  for (int step_idx = 0; step_idx < CUBE_MATCH_NUM_STEPS; step_idx++) {
    model->step_weights[step_idx] /= total_weight;
  }
}

static void cube_match_model_start(CubeMatchModel *model,
                                   const CubeMatchPayoffs *payoffs) {
  for (int mover = 0; mover < 2; mover++) {
    for (int stake_idx = 0; stake_idx <= payoffs->num_stakes; stake_idx++) {
      const double win = payoffs->wins[stake_idx];
      const double loss = payoffs->losses[stake_idx];
      for (int place = 0; place < CUBE_MATCH_NUM_PLACES; place++) {
        for (int node = 0; node < CUBE_MATCH_NUM_NODES; node++) {
          double value = (win + loss) / 2.0;
          if (node != CUBE_MATCH_TIED_NODE) {
            value = node > CUBE_MATCH_TIED_NODE ? win : loss;
          }
          model->values[mover][stake_idx][place][node] = value;
        }
      }
    }
  }
}

// What the game is worth if mover takes a turn without doubling.
static void cube_match_model_play(CubeMatchModel *model, const int mover,
                                  const int stake_idx, const int place) {
  const double *after = model->values[1 - mover][stake_idx][place];
  double *before = model->next_values[mover][stake_idx][place];
  for (int node = 0; node < CUBE_MATCH_NUM_NODES; node++) {
    double value = 0.0;
    for (int step_idx = 0; step_idx < CUBE_MATCH_NUM_STEPS; step_idx++) {
      int next_node =
          node + (step_idx - CUBE_MATCH_MAX_STEP) * CUBE_MATCH_NODES_PER_STEP;
      if (next_node < 0) {
        next_node = 0;
      } else if (next_node >= CUBE_MATCH_NUM_NODES) {
        next_node = CUBE_MATCH_NUM_NODES - 1;
      }
      value += model->step_weights[step_idx] * after[next_node];
    }
    before[node] = value;
  }
}

// The chance of winning with a lead of so many nodes.
static double cube_match_get_model_chance(const int nodes_ahead,
                                          const int turns_left) {
  const double deviations =
      nodes_ahead / (CUBE_MATCH_NODES_PER_SWING * sqrt(turns_left));
  return erfc(-deviations / sqrt(2.0)) / 2.0;
}

// Where a player with a rising chance of winning first gains by something.
typedef struct CubeMatchCrossing {
  bool is_found;
  double min_gain;
  double chance;
  double previous_gain;
  double previous_chance;
} CubeMatchCrossing;

static void cube_match_crossing_add(CubeMatchCrossing *crossing,
                                    const double chance, const double gain) {
  if (!crossing->is_found && gain > crossing->min_gain) {
    crossing->is_found = true;
    crossing->chance = chance;
    if (crossing->previous_gain < 0.0) {
      crossing->chance =
          crossing->previous_chance + (chance - crossing->previous_chance) *
                                          crossing->previous_gain /
                                          (crossing->previous_gain - gain);
    }
  }
  crossing->previous_gain = gain;
  crossing->previous_chance = chance;
}

static double cube_match_get_model_log_odds(const double chance) {
  const double clamped_chance = fmin(fmax(chance, CUBE_MATCH_MIN_MODEL_CHANCE),
                                     1.0 - CUBE_MATCH_MIN_MODEL_CHANCE);
  return log(clamped_chance / (1.0 - clamped_chance));
}

// Lets mover double where that is better. What it is worth after an accepted
// double must be there already.
static void cube_match_model_double(CubeMatchModel *model,
                                    const CubeMatchPayoffs *payoffs,
                                    const int turns_left, const int mover,
                                    const int stake_idx, const int place,
                                    CubeMatchWindow *window) {
  const double sign = mover == 0 ? 1.0 : -1.0;
  const double *wins = mover == 0 ? payoffs->wins : payoffs->losses;
  const double *losses = mover == 0 ? payoffs->losses : payoffs->wins;
  const double *accepted_values =
      model->next_values[mover][stake_idx + 1][1 - mover];
  double *values = model->next_values[mover][stake_idx][place];
  const double declined = wins[stake_idx];
  CubeMatchCrossing double_crossing = {.min_gain = CUBE_MATCH_MIN_GAIN};
  CubeMatchCrossing decline_crossing = {.min_gain = CUBE_MATCH_MIN_ACCEPT_GAIN};
  for (int step = 0; step < CUBE_MATCH_NUM_NODES; step++) {
    const int node = mover == 0 ? step : CUBE_MATCH_NUM_NODES - 1 - step;
    const double accepted = accepted_values[node];
    const double doubled =
        sign * accepted < sign * declined ? accepted : declined;
    const double gain = sign * (doubled - values[node]);
    const double chance =
        cube_match_get_model_chance(step - CUBE_MATCH_TIED_NODE, turns_left);
    cube_match_crossing_add(&double_crossing, chance, gain);
    cube_match_crossing_add(&decline_crossing, chance,
                            sign * (accepted - declined));
    if (gain > 0.0) {
      values[node] = doubled;
    }
  }
  window->double_from = cube_match_get_model_log_odds(double_crossing.chance);
  window->accept_to =
      decline_crossing.is_found
          ? cube_match_get_model_log_odds(decline_crossing.chance)
          : CUBE_MATCH_ALWAYS_ACCEPT_TO;
  const bool gains_nothing =
      sign * (wins[stake_idx + 1] - declined) < CUBE_MATCH_MIN_ACCEPT_GAIN;
  const bool risks_nothing =
      sign * (losses[stake_idx] - losses[stake_idx + 1]) <
      CUBE_MATCH_MIN_ACCEPT_GAIN;
  window->type = CUBE_MATCH_DOUBLE_BY_CHANCE;
  if (gains_nothing || (!risks_nothing && (!double_crossing.is_found ||
                                           double_crossing.chance >
                                               CUBE_MATCH_MAX_DOUBLE_CHANCE))) {
    window->type = CUBE_MATCH_DOUBLE_NEVER;
  } else if (risks_nothing ||
             double_crossing.chance < CUBE_MATCH_MIN_DOUBLE_CHANCE) {
    window->type = CUBE_MATCH_DOUBLE_ALWAYS;
  }
}

// Sets each player's windows as the doubler, and returns what the game is worth
// to player 0 before it, over who goes first.
static double cube_match_model_solve(CubeMatchModel *model,
                                     const CubeMatchPayoffs *payoffs,
                                     CubeMatchWindows *windows[2]) {
  for (int player_index = 0; player_index < 2; player_index++) {
    for (int turn_idx = 0; turn_idx < CUBE_MATCH_MAX_TURNS; turn_idx++) {
      for (int stake_idx = 0; stake_idx < CUBE_MATCH_NUM_STAKES; stake_idx++) {
        windows[player_index]->windows[turn_idx][stake_idx] =
            (CubeMatchWindow){.type = CUBE_MATCH_DOUBLE_NEVER,
                              .accept_to = CUBE_MATCH_ALWAYS_ACCEPT_TO};
      }
    }
  }
  cube_match_model_start(model, payoffs);
  for (int turns_left = 1; turns_left <= CUBE_MATCH_MAX_TURNS; turns_left++) {
    for (int mover = 0; mover < 2; mover++) {
      for (int stake_idx = payoffs->num_stakes; stake_idx >= 0; stake_idx--) {
        const int num_places = stake_idx == 0 ? 1 : CUBE_MATCH_NUM_PLACES;
        for (int place = 0; place < num_places; place++) {
          cube_match_model_play(model, mover, stake_idx, place);
          if (stake_idx < payoffs->num_stakes &&
              (stake_idx == 0 || place == mover)) {
            cube_match_model_double(
                model, payoffs, turns_left, mover, stake_idx, place,
                &windows[mover]->windows[turns_left - 1][stake_idx]);
          }
        }
      }
    }
    memcpy(model->values, model->next_values, sizeof(model->values));
  }
  return (model->values[0][0][0][CUBE_MATCH_TIED_NODE] +
          model->values[1][0][0][CUBE_MATCH_TIED_NODE]) /
         2.0;
}

CubeMatchStrategy *cube_match_strategy_create(const int target,
                                              const int cube_limit) {
  const int num_needs = 2 * target - 1;
  CubeMatchStrategy *match_strategy = malloc_or_die(sizeof(CubeMatchStrategy));
  match_strategy->target = target;
  match_strategy->match_windows =
      malloc_or_die(sizeof(CubeMatchWindows) * (size_t)num_needs);
  match_strategy->win_chances =
      malloc_or_die(sizeof(double) * (size_t)num_needs);
  CubeMatchModel *model = calloc_or_die(1, sizeof(CubeMatchModel));
  cube_match_model_init(model);

  // For points alone, and with the highest limit, as near as the model gets to
  // the games that cube_strategy.h was trained on.
  CubeMatchPayoffs payoffs = {.num_stakes = CUBE_MATCH_NUM_STAKES};
  for (int stake_idx = 0; stake_idx <= CUBE_MATCH_NUM_STAKES; stake_idx++) {
    const double share =
        (double)(1 << stake_idx) / (double)(1 << (CUBE_MATCH_NUM_STAKES + 2));
    payoffs.wins[stake_idx] = 0.5 + share;
    payoffs.losses[stake_idx] = 0.5 - share;
  }
  CubeMatchWindows other_windows;
  (void)cube_match_model_solve(
      model, &payoffs,
      (CubeMatchWindows *[2]){&match_strategy->points_windows, &other_windows});

  payoffs.num_stakes = 0;
  while (payoffs.num_stakes < CUBE_MATCH_NUM_STAKES &&
         (1 << payoffs.num_stakes) < cube_limit) {
    payoffs.num_stakes++;
  }
  for (int points_needed = 1; points_needed <= target; points_needed++) {
    for (int stake_idx = 0; stake_idx <= CUBE_MATCH_NUM_STAKES; stake_idx++) {
      payoffs.wins[stake_idx] = cube_match_get_listed_win_chance(
          target, points_needed - (1 << stake_idx));
      payoffs.losses[stake_idx] = cube_match_get_listed_win_chance(
          target, points_needed + (1 << stake_idx));
    }
    const int need_idx = points_needed - 1;
    const int other_need_idx = num_needs - 1 - need_idx;
    // With the match tied the players have the same windows.
    CubeMatchWindows *other_match_windows =
        other_need_idx == need_idx
            ? &other_windows
            : &match_strategy->match_windows[other_need_idx];
    const double win_chance = cube_match_model_solve(
        model, &payoffs,
        (CubeMatchWindows *[2]){&match_strategy->match_windows[need_idx],
                                other_match_windows});
    match_strategy->win_chances[other_need_idx] = 1.0 - win_chance;
    match_strategy->win_chances[need_idx] = win_chance;
  }
  free(model);
  return match_strategy;
}

void cube_match_strategy_destroy(CubeMatchStrategy *match_strategy) {
  if (match_strategy == NULL) {
    return;
  }
  free(match_strategy->match_windows);
  free(match_strategy->win_chances);
  free(match_strategy);
}

int cube_match_strategy_get_target(const CubeMatchStrategy *match_strategy) {
  return match_strategy->target;
}

double
cube_match_strategy_get_win_chance(const CubeMatchStrategy *match_strategy,
                                   const int points_needed) {
  if (points_needed <= 0) {
    return 1.0;
  }
  if (points_needed >= 2 * match_strategy->target) {
    return 0.0;
  }
  return match_strategy->win_chances[points_needed - 1];
}

void cube_match_strategy_get_double(const CubeMatchStrategy *match_strategy,
                                    const int points_needed,
                                    const int stake_idx, const int bag_letters,
                                    CubeMatchDouble *match_double) {
  *match_double = (CubeMatchDouble){.type = CUBE_MATCH_DOUBLE_NEVER,
                                    .is_redouble = stake_idx > 0,
                                    .bag_letters = bag_letters,
                                    .accept_to = CUBE_MATCH_ALWAYS_ACCEPT_TO};
  if (stake_idx >= CUBE_MATCH_NUM_STAKES) {
    return;
  }
  const double turns_left =
      round((bag_letters + CUBE_MATCH_RACK_TILES) / CUBE_MATCH_TILES_PER_TURN);
  const int turn_idx =
      (int)fmin(fmax(turns_left, 1.0), CUBE_MATCH_MAX_TURNS) - 1;
  const CubeMatchWindow *window =
      &match_strategy->match_windows[points_needed - 1]
           .windows[turn_idx][stake_idx];
  const CubeMatchWindow *points_window =
      &match_strategy->points_windows
           .windows[turn_idx][match_double->is_redouble ? 1 : 0];
  match_double->type = window->type;
  match_double->double_from = window->double_from;
  match_double->accept_to = window->accept_to;
  match_double->points_double_from = points_window->double_from;
  match_double->points_accept_to = points_window->accept_to;
}

double
cube_match_double_get_double_probability(const CubeMatchDouble *match_double,
                                         const double public_win_chance,
                                         const double win_chance) {
  if (match_double->type != CUBE_MATCH_DOUBLE_BY_CHANCE) {
    return match_double->type == CUBE_MATCH_DOUBLE_ALWAYS ? 1.0 : 0.0;
  }
  const double public_log_odds = cube_strategy_get_log_odds(public_win_chance);
  const double rack_log_odds =
      cube_strategy_get_log_odds(win_chance) - public_log_odds;
  // Below the accepting point, distances from it are stretched or shrunk so
  // that the doubling points meet too.
  double distance = public_log_odds - match_double->accept_to;
  if (distance < 0.0) {
    const double window =
        fmax(match_double->accept_to - match_double->double_from,
             CUBE_MATCH_MIN_WINDOW);
    const double points_window =
        match_double->points_accept_to - match_double->points_double_from;
    distance *= fmin(fmax(points_window / window, 1.0 / CUBE_MATCH_MAX_STRETCH),
                     CUBE_MATCH_MAX_STRETCH);
  }
  const double mapped_log_odds = match_double->points_accept_to + distance;
  return cube_strategy_get_double_probability(
      match_double->is_redouble, match_double->bag_letters,
      cube_strategy_get_chance_from_log_odds(mapped_log_odds),
      cube_strategy_get_chance_from_log_odds(mapped_log_odds + rack_log_odds));
}

double
cube_match_double_get_accept_probability(const CubeMatchDouble *match_double,
                                         const double public_win_chance,
                                         const double win_chance) {
  const double log_odds = cube_strategy_get_log_odds(win_chance);
  if (match_double->type == CUBE_MATCH_DOUBLE_ALWAYS) {
    // The double says nothing of the doubler's rack.
    return log_odds < match_double->accept_to ? 1.0 : 0.0;
  }
  if (match_double->accept_to >= CUBE_MATCH_ALWAYS_ACCEPT_TO) {
    return 1.0;
  }
  const double shift = match_double->points_accept_to - match_double->accept_to;
  return cube_strategy_get_accept_probability(
      match_double->is_redouble, match_double->bag_letters,
      cube_strategy_get_chance_from_log_odds(
          cube_strategy_get_log_odds(public_win_chance) + shift),
      cube_strategy_get_chance_from_log_odds(log_odds + shift));
}
