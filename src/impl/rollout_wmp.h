#ifndef ROLLOUT_WMP_H
#define ROLLOUT_WMP_H

#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/wmp_filter_view.h"
#include <stdint.h>

// Late in a game few words can still be played, and most racks move generation
// looks up in the wordmap make none of them. A view of the wordmap made from
// the words that can still be played from a sim's position (see
// wmp_filter_view.h) turns those racks away sooner. Move generation finds the
// same plays with it from every position the sim's rollouts can reach: the
// words are found from every tile that is not on the board, whoever holds it.
//
// Makes the view for a sim of candidates from game's position, whose threads
// make at least thread_generations move generations from full racks each.
// Returns NULL when the sim's rollouts should use the wordmap itself, because
// - the words that can be played are not known for certain: outside classic
//   play, for players who do not share one lexicon and one wordmap, or when a
//   candidate is a phony, whose letters could be where no word puts them, or
// - the view would cost more than it saves: with too many tiles in the bag or
//   two blanks unseen, when too many words can be played, or for too short a
//   sim.
//
// game is a copy the caller can lend: its board is changed and put back.
WMPFilterView *rollout_wmp_create_view(const Game *game,
                                       const MoveList *candidates,
                                       uint64_t thread_generations);

#endif
