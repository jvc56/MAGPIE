#ifndef WORD_LOOKUP_H
#define WORD_LOOKUP_H

#include "../def/kwg_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/kwg.h"
#include <stdbool.h>
#include <stdint.h>

// A word of a lexicon and the letters that hook it: a word with a letter put
// before it (front hooks) or after it (back hooks), and whether it stays a
// word without its first letter (inner_front) or its last (inner_back).
// Letters a blank stands for are blanked machine letters.
typedef struct WordLookupEntry {
  MachineLetter letters[MAX_KWG_STRING_LENGTH];
  int length;
  uint64_t front_hooks;
  uint64_t back_hooks;
  bool inner_front;
  bool inner_back;
} WordLookupEntry;

// The words the letters spell, `blanks` blanks among them, in DAWG order
// (machine letter order, shorter words first within a branch): with all of
// them, or with `subanagrams`, with two or more of them. At most
// `max_entries`, `truncated` set when there were more. Each entry's hooks
// are filled in. The number of entries.
int word_lookup_anagrams(const KWG *kwg, const MachineLetter *letters,
                         int letter_count, int blanks, bool subanagrams,
                         WordLookupEntry *entries, int max_entries,
                         bool *truncated);

#endif
