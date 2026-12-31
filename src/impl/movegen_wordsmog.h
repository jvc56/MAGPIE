#ifndef MOVEGEN_WORDSMOG_H
#define MOVEGEN_WORDSMOG_H

#include "../def/wordsmog_defs.h"
#include "../ent/anchor.h"
#include "../ent/bit_rack.h"
#include "../ent/equity.h"
#include "../ent/kwg.h"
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

#ifdef MAGPIE_BIG
// The plays of one choice of tiles at an anchor's placements.
typedef struct WordsmogPlays {
  // The tiles, and with the letters they are played through.
  const BitRack *subrack;
  const BitRack *main_word;
  // The terms of the equity, but for the leave, that every play of the anchor
  // shares.
  Equity shared_terms;
  // Plays that score less are left out: a placement has the best of its
  // arrangements that score this much.
  Equity min_score;
  // If not NULL, a word graph of alphagrams to look up the blanks' letters in,
  // instead of the wordmap, and whether to record not just the best arrangement
  // of a placement but all of them, as the word graph's search does.
  const KWG *kwg;
  bool records_every_arrangement;
  // Records the play in gen->playthrough_marked, given the leave value in
  // gen->wmp_move_gen.
  void (*record_play)(MoveGen *gen, int start_col, Equity leave_value);
} WordsmogPlays;

// Records the best arrangement of the tiles at each of the anchor's placements,
// once their leave has been set. Returns true once the recording threshold has
// been exceeded.
bool wordsmog_record_arrangements(MoveGen *gen, const Anchor *anchor,
                                  const WordsmogPlays *plays);
#endif

#endif
