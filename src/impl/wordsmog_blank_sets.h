#ifndef WORDSMOG_BLANK_SETS_H
#define WORDSMOG_BLANK_SETS_H

#include "../ent/bit_rack.h"
#include "../ent/kwg.h"
#include "../ent/wmp.h"
#include "wordsmog_arrangement.h"
#include <stdbool.h>

// Finds what the blanks of a WordSmog play can stand for in the wordmap of a
// big build. Included by move_gen_base.h.
#ifdef MAGPIE_BIG

// Room for the last lookup of two blanks or more. One that is filled with zeros
// is empty.
typedef struct WordsmogBlankSets {
  int classes_capacity;
  BigWMPWords *classes;
  int sets_capacity;
  WordsmogBlankSet *sets;
} WordsmogBlankSets;

void wordsmog_blank_sets_destroy(WordsmogBlankSets *blank_sets);

// Sets what the blanks of tiles can stand for, of which there is at least one:
// the letters that make main_word, the tiles and the letters they are played
// through, a word of word_length letters in some order. Returns false when
// there are none. The sets last until the next call.
bool wordsmog_blank_sets_find(WordsmogBlankSets *blank_sets, const WMP *wmp,
                              const BitRack *main_word, int word_length,
                              WordsmogTiles *tiles);

// Does so with a word graph of alphagrams.
bool wordsmog_blank_sets_find_in_graph(WordsmogBlankSets *blank_sets,
                                       const KWG *kwg, int ld_size,
                                       const BitRack *main_word,
                                       WordsmogTiles *tiles);

#endif // MAGPIE_BIG

#endif
