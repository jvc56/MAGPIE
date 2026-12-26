#ifndef PLAY_DOMINANCE_H
#define PLAY_DOMINANCE_H

#include "../ent/game.h"
#include "../ent/move.h"
#include <stdbool.h>

// Whether two plays by the player on turn leave games that go on alike: every
// later play is legal after one exactly when it is legal after the other, and
// scores the same. The one that scores more then ends ahead by exactly that
// much, whatever happens.
//
// It holds when the plays put the same letters on the same squares with the
// same tiles, so that they differ only in which tile is the blank, and no word
// can ever be made across a square where they differ: later words along the
// play use all of its tiles, wherever the blank is. No word can be made when
// neither end of the tiles that cross the play there takes a tile that is
// still to be played (in the bag, on the opponent's rack or kept) and makes a
// word both ways. The answer is only ever wrong by being false: the plays are
// not checked further when a tile fits.
bool play_dominance_same_future(const Game *game, const Move *play_1,
                                const Move *play_2);

#endif
