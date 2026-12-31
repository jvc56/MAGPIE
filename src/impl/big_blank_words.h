#ifndef BIG_BLANK_WORDS_H
#define BIG_BLANK_WORDS_H

#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bit_rack.h"
#include "../ent/wmp.h"
#include "../util/io_util.h"
#include <stdint.h>
#include <string.h>

// The WMPBlankWordCache of a big build, where the words of a rack with blanks
// have no longest length to size a buffer by. Included by wmp_move_gen.h.
#ifdef MAGPIE_BIG

// The words of a position's nonplaythrough subracks with blanks, each under its
// subrack's index. A zero-filled cache is empty.
typedef struct WMPBlankWordCache {
  // One more than where the words of a subrack start, or 0 if they are not
  // known yet.
  uint32_t offsets[1 << RACK_SIZE];
  uint32_t word_counts[1 << RACK_SIZE];
  uint32_t used_bytes;
  uint32_t capacity;
  MachineLetter *words;
  // Room for one lookup's classes.
  int classes_capacity;
  BigWMPWords *classes;
} WMPBlankWordCache;

static inline void wmp_blank_word_cache_reset(WMPBlankWordCache *cache) {
  memset(cache->offsets, 0, sizeof(cache->offsets));
  cache->used_bytes = 0;
}

void wmp_blank_word_cache_destroy(WMPBlankWordCache *cache);

// Looks up the rack's words and copies them after the cache's, one after
// another. They are kept until the next reset if subrack_idx is not negative,
// and otherwise only until the next lookup.
const MachineLetter *
wmp_blank_word_cache_find_words(WMPBlankWordCache *cache, const WMP *wmp,
                                const BitRack *bit_rack, int word_length,
                                int subrack_idx, int *num_words);

static inline const MachineLetter *
wmp_blank_word_cache_get_words(WMPBlankWordCache *cache, const WMP *wmp,
                               const BitRack *bit_rack, int word_length,
                               int subrack_idx, int *num_words) {
  if (subrack_idx >= 0 && cache->offsets[subrack_idx] != 0) {
    *num_words = (int)cache->word_counts[subrack_idx];
    return cache->words + cache->offsets[subrack_idx] - 1;
  }
  return wmp_blank_word_cache_find_words(cache, wmp, bit_rack, word_length,
                                         subrack_idx, num_words);
}

#endif // MAGPIE_BIG

#endif
