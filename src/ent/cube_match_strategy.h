#ifndef CUBE_MATCH_STRATEGY_H
#define CUBE_MATCH_STRATEGY_H

#include "cube.h"
#include <stdbool.h>

// How the score of a match (see CubeMatch in cube.h) changes when to double the
// cube and when to accept.
//
// Near the end of a match points aren't worth the same to both players. One who
// needs 1 point gains nothing from a higher stake and must not double, while
// the other, who loses the match with any loss, risks nothing and doubles at
// once.
//
// A simple model of the rest of the game, in which nobody has hidden tiles,
// gives the chances of winning between which to double, both at the match score
// and for points alone. cube_strategy.h is then asked about the chance that
// lies between the second pair as the real one does between the first, so that
// its bluffs stay. notes/doubling_cube has the method and how it was measured.

typedef struct CubeMatchStrategy CubeMatchStrategy;

// For every score of the match, whose target must not be CUBE_MATCH_OFF. It
// takes a few milliseconds for each point of the target, or twice that if the
// match has a Crawford game. It never changes afterwards, so threads may share
// it.
CubeMatchStrategy *cube_match_strategy_create(const CubeMatch *match,
                                              int cube_limit);
void cube_match_strategy_destroy(CubeMatchStrategy *match_strategy);

// Whether the strategy is for matches with the target and the Crawford game of
// match, whatever its score.
bool cube_match_strategy_is_for(const CubeMatchStrategy *match_strategy,
                                const CubeMatch *match);

// player_index's chance of winning the match, before a game between equal
// players.
double
cube_match_strategy_get_win_chance(const CubeMatchStrategy *match_strategy,
                                   const CubeMatch *match, int player_index);

typedef enum {
  CUBE_MATCH_DOUBLE_BY_CHANCE,
  // The doubler gains nothing from a higher stake.
  CUBE_MATCH_DOUBLE_NEVER,
  // The doubler risks nothing by a higher stake.
  CUBE_MATCH_DOUBLE_ALWAYS,
} cube_match_double_t;

// What the match score says of doubling one stake.
typedef struct CubeMatchDouble {
  cube_match_double_t type;
  bool is_redouble;
  int bag_letters;
  // In log odds of the doubler's chance of winning: the lowest to double with,
  // and the highest to accept at, in the match and for points alone. The model
  // knows no hidden tiles, so they are only compared with each other.
  double double_from;
  double accept_to;
  double points_double_from;
  double points_accept_to;
} CubeMatchDouble;

// For doubler_index in a game at the score of match, before doubling the stake
// 1 << stake_idx, with bag_letters tiles in the bag.
void cube_match_strategy_get_double(const CubeMatchStrategy *match_strategy,
                                    const CubeMatch *match, int doubler_index,
                                    int stake_idx, int bag_letters,
                                    CubeMatchDouble *match_double);

// How often to double, and how often to accept, as in cube_strategy.h.
double
cube_match_double_get_double_probability(const CubeMatchDouble *match_double,
                                         double public_win_chance,
                                         double win_chance);
double
cube_match_double_get_accept_probability(const CubeMatchDouble *match_double,
                                         double public_win_chance,
                                         double win_chance);

#endif
