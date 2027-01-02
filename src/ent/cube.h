#ifndef CUBE_H
#define CUBE_H

#include "equity.h"
#include <stdbool.h>

// A backgammon doubling cube, for games scored as plus or minus the cube's
// value instead of by who won or by how much.
//
// The game starts with the cube at 1 and in the middle, where either player
// may use it. A player on turn may double before playing. The other player
// then accepts, and holds the cube, or declines, and loses the value the cube
// had before the double. Once a player holds the cube only that player may
// double. The doubler of an accepted double still has a turn to take.
//
// The cube knows nothing of the board, the clocks or the scoreless turns: a
// double is no turn, and never changes any of them.

enum {
  // The cube's limit in games that don't use one.
  CUBE_LIMIT_OFF = 0,
  CUBE_MIN_LIMIT = 2,
  CUBE_MAX_LIMIT = 1 << 20,
  // Neither player.
  CUBE_NO_PLAYER = -1,
  // The target of games that aren't part of a match.
  CUBE_MATCH_OFF = 0,
  CUBE_MATCH_MAX_TARGET = 100,
};

// Whether a match has a Crawford game, as in backgammon: the first game before
// which a player needs only 1 point has no doubling. Otherwise the other, who
// loses the match with any loss, could double at once for nothing.
typedef enum {
  CUBE_CRAWFORD_OFF,
  // The Crawford game is still to come, or is the next one.
  CUBE_CRAWFORD_AHEAD,
  CUBE_CRAWFORD_PLAYED,
} cube_crawford_t;

// A match of games with the cube. Its one score starts at 0 and moves by each
// game's points, up for player 0 and down for player 1. Player 0 wins the match
// when it reaches target, and player 1 when it reaches -target.
typedef struct CubeMatch {
  // From 1 to CUBE_MATCH_MAX_TARGET, or CUBE_MATCH_OFF without a match.
  int target;
  int p0_score;
  cube_crawford_t crawford;
} CubeMatch;

// Who goes first in the games of a match after its first game.
typedef enum {
  // The player who went second in the game before.
  CUBE_MATCH_START_ALTERNATE,
  // Either, by chance.
  CUBE_MATCH_START_DRAW,
} cube_match_start_t;

typedef enum {
  CUBE_OFFER_NONE,
  // The player on turn has doubled, and the other has yet to answer.
  CUBE_OFFER_PENDING,
  // The double was accepted, and the doubler has yet to play.
  CUBE_OFFER_ACCEPTED,
  // The double was declined, which ended the game.
  CUBE_OFFER_DECLINED,
} cube_offer_t;

typedef struct Cube {
  // The highest value a double may reach, or CUBE_LIMIT_OFF without a cube.
  int limit;
  // The game's stake. A double raises it only once it is accepted.
  int value;
  // The player who holds the cube, or CUBE_NO_PLAYER for the middle.
  int holder_index;
  cube_offer_t offer;
  // Who made the offer, or CUBE_NO_PLAYER without one.
  int doubler_index;
  // The match the game is part of, with its score before the game.
  CubeMatch match;
} Cube;

typedef enum {
  CUBE_DOUBLE_ALLOWED,
  CUBE_DOUBLE_NO_CUBE,
  // An earlier double of this turn is pending, accepted or declined.
  CUBE_DOUBLE_ALREADY_OFFERED,
  CUBE_DOUBLE_HELD_BY_OPPONENT,
  CUBE_DOUBLE_AT_LIMIT,
  CUBE_DOUBLE_IN_CRAWFORD_GAME,
} cube_double_status_t;

// Whether limit is CUBE_LIMIT_OFF, or a power of two from CUBE_MIN_LIMIT to
// CUBE_MAX_LIMIT.
bool cube_limit_is_valid(int limit);

// Sets the cube up for a game that is part of no match.
void cube_reset(Cube *cube, int limit);
bool cube_is_used(const Cube *cube);

// Whether player_index, who must be on turn, may double, and if not why.
cube_double_status_t cube_get_double_status(const Cube *cube, int player_index);

// Doubles. The status must be CUBE_DOUBLE_ALLOWED.
void cube_double(Cube *cube, int player_index);
// Answer a pending double.
void cube_accept(Cube *cube);
void cube_decline(Cube *cube);
// Ends the turn that an accepted double began: the doubler has played.
void cube_finish_turn(Cube *cube);

// The value a pending double offers.
int cube_get_offered_value(const Cube *cube);

// What the finished game is worth to player_index: the cube's value, negative
// for a loss, and 0 for a tie. A declined double decides the game whatever the
// score. Otherwise spread, the player's final score less the opponent's, does.
int cube_get_points(const Cube *cube, int player_index, Equity spread);

// Whether the match is off with a score of 0 and no Crawford game, or has a
// target in range that neither player has reached.
bool cube_match_is_valid(const CubeMatch *match);
bool cube_matches_are_equal(const CubeMatch *match1, const CubeMatch *match2);
// Whether the next game is the Crawford game.
bool cube_match_is_crawford_game(const CubeMatch *match);
// Goes back to the start of the match.
void cube_match_restart(CubeMatch *match);
// How many points player_index needs to win the match.
int cube_match_get_points_needed(const CubeMatch *match, int player_index);
// Counts a game worth p0_points to player 0, which may be a tie. The score
// stops at the target.
void cube_match_add_points(CubeMatch *match, int p0_points);
// The player who has won the match, or CUBE_NO_PLAYER while it goes on.
int cube_match_get_winner(const CubeMatch *match);

#endif
