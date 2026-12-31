#include "cube_replay.h"

#include "../util/io_util.h"
#include "cube.h"
#include "cube_style.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

enum {
  CUBE_REPLAY_INITIAL_TURN_CAPACITY = 64,
  // Where the cube is: with player 0, with player 1 or in the middle.
  CUBE_REPLAY_IN_THE_MIDDLE = 2,
  CUBE_REPLAY_NUM_PLACES = 3,
};

// How often one style doubles or accepts on a turn, first for a double from the
// middle and then for a redouble.
typedef struct CubeReplayOdds {
  double double_probabilities[2];
  double accept_probabilities[2];
} CubeReplayOdds;

typedef struct CubeReplayTurn {
  int player_index;
  CubeReplayOdds odds[CUBE_STYLE_LIST_CAPACITY];
} CubeReplayTurn;

static_assert(1 << (CUBE_REPLAY_NUM_STAKES - 1) == CUBE_MAX_LIMIT,
              "every stake needs a place");

struct CubeReplay {
  CubeStyleList style_list;
  CubeReplayTurn *turns;
  int num_turns;
  int turn_capacity;
};

CubeReplay *cube_replay_create(const CubeStyleList *style_list) {
  CubeReplay *cube_replay = malloc_or_die(sizeof(CubeReplay));
  cube_replay->style_list = *style_list;
  cube_replay->num_turns = 0;
  cube_replay->turn_capacity = CUBE_REPLAY_INITIAL_TURN_CAPACITY;
  cube_replay->turns =
      malloc_or_die(sizeof(CubeReplayTurn) * CUBE_REPLAY_INITIAL_TURN_CAPACITY);
  return cube_replay;
}

void cube_replay_destroy(CubeReplay *cube_replay) {
  if (cube_replay == NULL) {
    return;
  }
  free(cube_replay->turns);
  free(cube_replay);
}

void cube_replay_reset(CubeReplay *cube_replay) { cube_replay->num_turns = 0; }

void cube_replay_add_turn(CubeReplay *cube_replay, const int player_index,
                          const CubeChances *chances) {
  if (cube_replay->num_turns == cube_replay->turn_capacity) {
    cube_replay->turn_capacity *= 2;
    cube_replay->turns = realloc_or_die(cube_replay->turns,
                                        sizeof(CubeReplayTurn) *
                                            (size_t)cube_replay->turn_capacity);
  }
  CubeReplayTurn *turn = &cube_replay->turns[cube_replay->num_turns++];
  turn->player_index = player_index;
  for (int style_idx = 0; style_idx < cube_replay->style_list.num_styles;
       style_idx++) {
    const CubeStyle *style = &cube_replay->style_list.styles[style_idx];
    CubeReplayOdds *odds = &turn->odds[style_idx];
    for (int is_redouble = 0; is_redouble < 2; is_redouble++) {
      odds->double_probabilities[is_redouble] =
          cube_style_get_double_probability(style, is_redouble != 0, chances);
      odds->accept_probabilities[is_redouble] =
          cube_style_get_accept_probability(style, is_redouble != 0, chances);
    }
  }
}

void cube_replay_get_outcome(const CubeReplay *cube_replay,
                             const int cube_limit, const int style_indices[2],
                             const double p0_spread,
                             CubeReplayOutcome *outcome) {
  memset(outcome, 0, sizeof(CubeReplayOutcome));
  // The chance that the game is still going with each stake, by its logarithm,
  // and place of the cube.
  double chances[CUBE_REPLAY_NUM_STAKES][CUBE_REPLAY_NUM_PLACES] = {{0.0}};
  chances[0][CUBE_REPLAY_IN_THE_MIDDLE] = 1.0;
  int max_stake_idx = 0;
  while ((1 << max_stake_idx) < cube_limit) {
    max_stake_idx++;
  }
  for (int turn_idx = 0; turn_idx < cube_replay->num_turns; turn_idx++) {
    const CubeReplayTurn *turn = &cube_replay->turns[turn_idx];
    const int doubler_index = turn->player_index;
    const int answerer_index = 1 - doubler_index;
    const CubeReplayOdds *doubler_odds =
        &turn->odds[style_indices[doubler_index]];
    const CubeReplayOdds *answerer_odds =
        &turn->odds[style_indices[answerer_index]];
    for (int stake_idx = 0; stake_idx < max_stake_idx; stake_idx++) {
      const int is_redouble = stake_idx > 0 ? 1 : 0;
      double *chance =
          &chances[stake_idx]
                  [is_redouble ? doubler_index : CUBE_REPLAY_IN_THE_MIDDLE];
      const double doubled =
          *chance * doubler_odds->double_probabilities[is_redouble];
      if (doubled == 0.0) {
        continue;
      }
      const double accepted =
          doubled * answerer_odds->accept_probabilities[is_redouble];
      const double declined = doubled - accepted;
      *chance -= doubled;
      chances[stake_idx + 1][answerer_index] += accepted;
      const double stake = (double)(1 << stake_idx);
      outcome->num_doubles[doubler_index] += doubled;
      outcome->num_accepted[doubler_index] += accepted;
      outcome->declined += declined;
      outcome->stakes[stake_idx] += declined;
      outcome->p0_points +=
          doubler_index == 0 ? declined * stake : -declined * stake;
    }
  }
  for (int stake_idx = 0; stake_idx <= max_stake_idx; stake_idx++) {
    double finished = 0.0;
    for (int place = 0; place < CUBE_REPLAY_NUM_PLACES; place++) {
      finished += chances[stake_idx][place];
    }
    const double stake = (double)(1 << stake_idx);
    outcome->stakes[stake_idx] += finished;
    if (p0_spread != 0.0) {
      outcome->p0_points +=
          p0_spread > 0.0 ? finished * stake : -finished * stake;
    }
  }
}
