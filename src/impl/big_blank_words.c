#include "big_blank_words.h"

#include "../def/letter_distribution_defs.h"
#include "../ent/big_wmp.h"
#include "../ent/bit_rack.h"
#include "../ent/wmp.h"
#include "../util/io_util.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef MAGPIE_BIG

enum {
  BIG_BLANK_WORDS_INITIAL_CLASSES = 256,
  BIG_BLANK_WORDS_INITIAL_BYTES = 16 * 1024,
};

void wmp_blank_word_cache_destroy(WMPBlankWordCache *cache) {
  free(cache->words);
  free(cache->classes);
  memset(cache, 0, sizeof(*cache));
}

static int find_classes(WMPBlankWordCache *cache, const WMP *wmp,
                        const BitRack *bit_rack, int word_length) {
  if (cache->classes_capacity == 0) {
    cache->classes_capacity = BIG_BLANK_WORDS_INITIAL_CLASSES;
    cache->classes =
        malloc_or_die((size_t)cache->classes_capacity * sizeof(BigWMPWords));
  }
  int num_classes = big_wmp_find_words(wmp->big_wmp, bit_rack, word_length,
                                       cache->classes, cache->classes_capacity);
  if (num_classes > cache->classes_capacity) {
    cache->classes_capacity = num_classes;
    cache->classes = realloc_or_die(cache->classes,
                                    (size_t)num_classes * sizeof(BigWMPWords));
    num_classes = big_wmp_find_words(wmp->big_wmp, bit_rack, word_length,
                                     cache->classes, cache->classes_capacity);
  }
  return num_classes;
}

const MachineLetter *
wmp_blank_word_cache_find_words(WMPBlankWordCache *cache, const WMP *wmp,
                                const BitRack *bit_rack, int word_length,
                                int subrack_idx, int *num_words) {
  const int num_classes = find_classes(cache, wmp, bit_rack, word_length);
  *num_words = 0;
  for (int class_idx = 0; class_idx < num_classes; class_idx++) {
    *num_words += cache->classes[class_idx].num_words;
  }
  const uint32_t num_bytes = (uint32_t)(*num_words * word_length);
  if (cache->used_bytes + num_bytes > cache->capacity || !cache->words) {
    const uint32_t needed_bytes = cache->used_bytes + num_bytes;
    uint32_t capacity =
        cache->capacity ? cache->capacity : BIG_BLANK_WORDS_INITIAL_BYTES;
    while (capacity < needed_bytes) {
      capacity *= 2;
    }
    cache->words = realloc_or_die(cache->words, capacity);
    cache->capacity = capacity;
  }
  MachineLetter *words = cache->words + cache->used_bytes;
  size_t num_copied = 0;
  for (int class_idx = 0; class_idx < num_classes; class_idx++) {
    const size_t class_bytes =
        (size_t)cache->classes[class_idx].num_words * (size_t)word_length;
    memcpy(words + num_copied, cache->classes[class_idx].letters, class_bytes);
    num_copied += class_bytes;
  }
  if (subrack_idx >= 0) {
    cache->offsets[subrack_idx] = cache->used_bytes + 1;
    cache->word_counts[subrack_idx] = (uint32_t)*num_words;
    cache->used_bytes += num_bytes;
  }
  return words;
}

#endif // MAGPIE_BIG
