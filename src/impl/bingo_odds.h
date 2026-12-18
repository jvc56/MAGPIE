#ifndef BINGO_ODDS_H
#define BINGO_ODDS_H

#include "../ent/board.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include <stdbool.h>
#include <stdint.h>

// The chance that the opponent of the player on turn can bingo, as the
// player on turn sees it: the opponent's rack is RACK_SIZE tiles drawn evenly
// from the tiles the player on turn cannot see (the opponent's rack and the
// bag), and it bingos when some play on the board places all of them. Plays
// are found by the census (census_play_scores_search) over those tiles, so a
// blank can stand for any letter.
//
// The odds are kept by lane (a row in one direction, as the census numbers
// them), so that after a play only the lanes the play changes need searching
// again: bingo_odds_prepare searches the whole board once, and
// bingo_odds_after_play searches only the play's lanes.
//
// When the unseen tiles make at most BINGO_ODDS_MAX_RACKS distinct racks
// (always with one or two tiles in the bag), every rack is counted with its
// chance and the probability is exact. With more, BINGO_ODDS_MAX_RACKS racks
// drawn evenly stand in for them and the probability is an estimate; the
// draw uses a fixed seed, so a position always gets the same estimate.

enum {
  // The most racks the odds count, one bit each in a lane's mask of the
  // racks that can bingo there: every distinct rack the opponent can hold,
  // or a sample of this many when there are more.
  BINGO_ODDS_MAX_RACKS = 64,
};

typedef struct BingoOdds BingoOdds;

BingoOdds *bingo_odds_create(void);
void bingo_odds_destroy(BingoOdds *odds);

// Prepares the odds for game, in which the player on turn is about to play,
// and returns whether they are ready: false when the unseen tiles are fewer
// than RACK_SIZE, when no bingo is possible.
bool bingo_odds_prepare(BingoOdds *odds, const Game *game);

// The opponent's bingo probability on the prepared game's board.
double bingo_odds_base(const BingoOdds *odds);

// The lanes play would change on board, where it has not been played yet:
// the row and column of each tile it places, and the lanes of the first
// empty squares past the runs of tiles through each, whose cross-sets
// change. 0 for an exchange or a pass. Bingos in other lanes stay as they
// are.
uint64_t bingo_odds_changed_lanes(const Board *board, const Move *play);

// A lower bound on the opponent's bingo probability after a play that
// changes the lanes changed: the probability from the bingos of the lanes it
// leaves alone, which it cannot take away.
double bingo_odds_lower_bound(const BingoOdds *odds, uint64_t changed);

// The opponent's bingo probability after a play of the prepared game's
// player on turn that changes the lanes changed. after is the game after the
// play, with the opponent on turn and the same unseen tiles.
double bingo_odds_after_play(const BingoOdds *odds, const Game *after,
                             uint64_t changed);

#endif
