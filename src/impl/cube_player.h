#ifndef CUBE_PLAYER_H
#define CUBE_PLAYER_H

#include "../ent/cube.h"
#include "../ent/cube_match_strategy.h"
#include "../ent/cube_strategy.h"
#include "../ent/cube_style.h"
#include "../ent/game.h"
#include "../ent/klv.h"
#include "../ent/move.h"
#include "../ent/rack.h"
#include <stdbool.h>
#include <stdint.h>

// A computer player of the doubling cube (see cube.h). It decides whether to
// double before a play and whether to accept a double, and chooses no plays.
//
// With tiles in the bag it follows its style (see cube_style.h), which may
// decide partly by chance. With none left the opponent's rack is known, and so,
// near enough, is the result: it doubles a won game, unless its style never
// doubles, and accepts any double in a game it won't lose.
//
// In a match (see CubeMatch in cube.h) its style may go by the score.

typedef struct CubeDecision {
  // Whether the player doubles, or accepts the double.
  bool is_yes;
  // How often the player does in such a position, from 0 to 1.
  double probability;
  // The doubler's chance of winning, from 0 to 1, as everyone knows it and as
  // the player who decides does. Both are the result, a tie being a half, if it
  // is known.
  double public_win_chance;
  double win_chance;
} CubeDecision;

typedef struct CubePlayer CubePlayer;

// Players made with the same seed decide alike, given the same decisions.
// match_strategy is for the target of the matches the player's games are part
// of, or NULL for games in no match. The player keeps the pointer.
CubePlayer *cube_player_create(const CubeStyle *style,
                               const CubeMatchStrategy *match_strategy,
                               uint64_t seed);
void cube_player_destroy(CubePlayer *cube_player);

// Decides whether the player on turn, who may double (see
// cube_get_double_status), does. game is the same afterwards.
void cube_player_decide_double(CubePlayer *cube_player, Game *game,
                               const Cube *cube, CubeDecision *decision);
// Decides whether the player not on turn accepts the double of the player on
// turn, which must be pending. While there are tiles in the bag it doesn't look
// at the doubler's rack. game is the same afterwards.
void cube_player_decide_accept(CubePlayer *cube_player, Game *game,
                               const Cube *cube, CubeDecision *decision);

// What both decisions would go by, whatever the style, if the player on turn
// could double. game is the same afterwards.
void cube_player_get_chances(const CubePlayer *cube_player, Game *game,
                             CubeChances *chances);

// What the strategy sees of a rack whose best static play is best_move, when
// its player values leaves by klv.
CubeStrategyRack cube_player_get_strategy_rack(const KLV *klv, const Rack *rack,
                                               const Move *best_move);

// Whether no tile is left in the bag, so that the players know each other's
// racks.
bool cube_player_knows_racks(const Game *game);
// The decisions above when the players know each other's racks, given the final
// score of the player on turn, doubler_index, less the opponent's: for a player
// who can work it out better than by playing the best static plays, as those
// above do.
void cube_player_decide_double_from_spread(const CubePlayer *cube_player,
                                           const Cube *cube, int doubler_index,
                                           double doubler_spread,
                                           CubeDecision *decision);
void cube_player_decide_accept_from_spread(double doubler_spread,
                                           CubeDecision *decision);

#endif
