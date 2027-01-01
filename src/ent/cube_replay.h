#ifndef CUBE_REPLAY_H
#define CUBE_REPLAY_H

#include "cube.h"
#include "cube_match_strategy.h"
#include "cube_style.h"
#include <stdbool.h>

// What players of the doubling cube would have made of one game.
//
// The cube doesn't change the plays of players who choose them without it. So
// the game is played out once, without a cube, and every pair of cube players
// is then given the same turns. Their decisions aren't drawn: every way they
// could go is followed, weighed by how often it happens, so that no luck is
// added to the game's own.

// The powers of two up to CUBE_MAX_LIMIT.
enum { CUBE_REPLAY_NUM_STAKES = 21 };

// What to expect of a game. Player indices are the game's.
typedef struct CubeReplayOutcome {
  // Player 0's points.
  double p0_points;
  // In a match, player 0's chance of winning it after the game.
  double p0_match_win_chance;
  // The doubles each player makes, and has accepted.
  double num_doubles[2];
  double num_accepted[2];
  // The chance that it ends with a declined double.
  double declined;
  // The chance of each final stake, by its logarithm.
  double stakes[CUBE_REPLAY_NUM_STAKES];
} CubeReplayOutcome;

// One game's turns.
typedef struct CubeReplay CubeReplay;

// Every game is at the score of match. match_strategy is for its target, or
// NULL if the games are part of no match; the replay keeps the pointer.
CubeReplay *cube_replay_create(const CubeStyleList *style_list,
                               const CubeMatch *match,
                               const CubeMatchStrategy *match_strategy);
void cube_replay_destroy(CubeReplay *cube_replay);
// Forgets the turns, for another game.
void cube_replay_reset(CubeReplay *cube_replay);
// Adds the next turn, on which player_index may double if the cube lets them.
// The chances are those before their play.
void cube_replay_add_turn(CubeReplay *cube_replay, int player_index,
                          const CubeChances *chances);
// style_indices are the players' styles, in the list the replay was created
// with. p0_spread is player 0's final score less player 1's.
void cube_replay_get_outcome(const CubeReplay *cube_replay, int cube_limit,
                             const int style_indices[2], double p0_spread,
                             CubeReplayOutcome *outcome);

#endif
