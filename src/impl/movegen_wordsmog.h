#ifndef MOVEGEN_WORDSMOG_H
#define MOVEGEN_WORDSMOG_H

#include "../def/wordsmog_defs.h"
#include "../ent/anchor.h"
#include "move_gen_base.h"
#include "wmp_move_gen.h"
#include "wordsmog_blank_sets.h"
#include <stdbool.h>

// WordSmog generation with the wordmap, which only a big build has. A word is
// valid when its letters are those of a word of the lexicon in some order, so a
// subrack whose letters and the playthrough letters are one forms a valid main
// word in every arrangement. Each of an anchor's start columns gets one play
// for each such subrack: its best arrangement on the placement's empty squares
// (see wordsmog_arrangement.h).

// Frees what WordSmog generation keeps in gen.
static inline void wordsmog_gen_destroy(MoveGen *gen) {
#ifdef MAGPIE_BIG
  wordsmog_blank_sets_destroy(&gen->wordsmog_blank_sets);
#else
  (void)gen;
#endif
}

// Whether a WordSmog generation's plays come from the wordmap.
static inline bool wordsmog_gen_uses_wmp(const MoveGen *gen) {
  // cppcheck-suppress knownConditionTrueFalse
  return WORDSMOG_USES_WMP && wmp_move_gen_is_active(&gen->wmp_move_gen);
}

// Records the plays of the anchor's subrack at subrack_idx, out of those of the
// anchor's size, as wordmap_gen_record_subrack does the classic ones, once it
// has set the subrack's leave value. Returns true once the recording threshold
// has been exceeded.
bool wordsmog_record_subrack(MoveGen *gen, const Anchor *anchor,
                             int subrack_idx, bool lazy,
                             const WMPSubrackBounds *bounds);

#endif
