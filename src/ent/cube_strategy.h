#ifndef CUBE_STRATEGY_H
#define CUBE_STRATEGY_H

#include <stdbool.h>

// When to double the cube (see cube.h) and when to accept a double: a mixed
// strategy, which doubles and accepts with a probability, so that a double or
// the lack of one doesn't give the rack away.
//
// It sees the score, the tiles in the bag and the player's own rack, and
// neither earlier turns nor how the opponent plays. It was trained against
// itself on games of static players of CSW24 on the standard board, so for
// other games it is only an estimate. notes/doubling_cube has its training and
// its results.

// What the strategy sees of a player's rack: the best static play it has in the
// position, which for the player not on turn is the one it would have if it
// were their turn.
typedef struct CubeStrategyRack {
  // The best play's score and the value of what it leaves, in points.
  double score;
  double leave_value;
  // Whether the best play uses a full rack.
  bool is_bingo;
  int num_blanks;
} CubeStrategyRack;

// What a rack with no play but a pass counts as leaving, in points, as in
// training. Its score is 0.
#define CUBE_STRATEGY_PASS_LEAVE_VALUE (-30.0)

// The doubler's chance of winning, from 0 to 1, before their play. doubler_lead
// is their score less the opponent's and bag_letters, at least 1, the tiles in
// the bag. These are what everyone knows, what a doubler with doubler_rack
// knows, and what an opponent with opponent_rack does.
double cube_strategy_get_public_win_chance(double doubler_lead,
                                           int bag_letters);
double
cube_strategy_get_doubler_win_chance(double doubler_lead, int bag_letters,
                                     const CubeStrategyRack *doubler_rack);
double
cube_strategy_get_win_chance_against(double doubler_lead, int bag_letters,
                                     const CubeStrategyRack *opponent_rack);

// The log odds of a chance of winning, which is first moved away from 0 and 1 a
// little, and the chance of log odds.
double cube_strategy_get_log_odds(double win_chance);
double cube_strategy_get_chance_from_log_odds(double log_odds);

// How often to double, and how often to accept, from the doubler's chance of
// winning as everyone knows it and as the player who decides does. is_redouble:
// the doubler holds the cube, which is otherwise in the middle.
double cube_strategy_get_double_probability(bool is_redouble, int bag_letters,
                                            double public_win_chance,
                                            double win_chance);
double cube_strategy_get_accept_probability(bool is_redouble, int bag_letters,
                                            double public_win_chance,
                                            double win_chance);

// The mean and the standard deviation of the probability of a double, or of
// accepting one, over the racks the player who decides may hold, roughly.
typedef struct CubeStrategyRackSpread {
  double mean;
  double standard_deviation;
} CubeStrategyRackSpread;

CubeStrategyRackSpread
cube_strategy_get_double_rack_spread(bool is_redouble, int bag_letters,
                                     double public_win_chance);
CubeStrategyRackSpread
cube_strategy_get_accept_rack_spread(bool is_redouble, int bag_letters,
                                     double public_win_chance);

#endif
