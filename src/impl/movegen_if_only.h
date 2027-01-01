#ifndef MOVEGEN_IF_ONLY_H
#define MOVEGEN_IF_ONLY_H

#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/if_only_move.h"
#include "move_gen_base.h"
#include <stdbool.h>

// Generation of If Only's flips and swaps (see if_only_move.h), which only a
// big build has. generate_moves makes an If Only game's moves in passes that
// add to one list of plays, or to one best play:
//
// - The position's moves as in any other game, with exchanges and the pass.
// - The plays with a flip. A tile played upside down is a blank, so these are
//   the plays of the rack with one more blank, for each tile that they leave to
//   be the one under it. A play with several blanks is one for each of them
//   that can be the fake one. As the score doesn't depend on which tile is
//   flipped, one search finds the plays of them all.
// - For each swap that the player can make, both of these again, for a copy of
//   the game with the swap made.
//
// Each pass starts from the cutoff the ones before it have set, and the plays
// of a flip pass are also bounded by the score a flip needs.

#ifdef MAGPIE_BIG

// Where a search for swaps is on the board, and the last one found.
typedef struct IfOnlySwapSearch {
  int next_square;
  IfOnlyMove swap;
} IfOnlySwapSearch;

// Frees what gen keeps for If Only.
void if_only_gen_free(MoveGen *gen);

// Start and finish the passes of a generation. The caller records the pass
// after the last, which is not recorded until then.
void if_only_gen_start(MoveGen *gen);
void if_only_gen_finish(MoveGen *gen);

// Records the plays with a flip, if there is a tile to flip, once the rest of
// the position's moves have been. Does nothing if a play has already exceeded
// the recording threshold.
void if_only_record_flips(MoveGen *gen);

// Finds the next swap that the player on turn can make in game, which starts
// from a search filled with zeros. Returns false after the last.
bool if_only_find_swap(const Game *game, IfOnlySwapSearch *search);

// Makes the swap found in a copy of game, which lasts until the next call, and
// has the moves recorded from now on start with it and join those recorded so
// far.
const Game *if_only_gen_make_swap(MoveGen *gen, const Game *game,
                                  const IfOnlySwapSearch *search);

// The bound below which the anchors of the generation's later passes hold no
// play to record, as MoveGenArgs.anchor_equity_cutoff has it: its own, or the
// cutoff that the plays recorded so far have set.
Equity if_only_get_anchor_cutoff(const MoveGen *gen);

// Adds the pass after the swap to the move list.
void if_only_record_swap_pass(MoveGen *gen, const IfOnlySwapSearch *search);

// The shadow of a flip pass: raises the bounds of the anchor being shadowed to
// hold for the plays of the current placement.
void if_only_shadow_record(MoveGen *gen);

#endif

static inline void if_only_gen_destroy(MoveGen *gen) {
#ifdef MAGPIE_BIG
  if_only_gen_free(gen);
#else
  (void)gen;
#endif
}

#endif
