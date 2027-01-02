#include "wordsmog_blank_sets.h"

#include "../def/bit_rack_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/big_wmp.h"
#include "../ent/bit_rack.h"
#include "../ent/wmp.h"
#include "../util/io_util.h"
#include "wordsmog_arrangement.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef MAGPIE_BIG

enum { WORDSMOG_BLANK_SETS_INITIAL_CAPACITY = 256 };

void wordsmog_blank_sets_destroy(WordsmogBlankSets *blank_sets) {
  free(blank_sets->classes);
  free(blank_sets->sets);
  memset(blank_sets, 0, sizeof(*blank_sets));
}

// Finds the classes of the words that main_word spells. Returns how many there
// are.
static int find_classes(WordsmogBlankSets *blank_sets, const WMP *wmp,
                        const BitRack *main_word, int word_length) {
  if (blank_sets->classes_capacity == 0) {
    blank_sets->classes_capacity = WORDSMOG_BLANK_SETS_INITIAL_CAPACITY;
    blank_sets->classes = malloc_or_die((size_t)blank_sets->classes_capacity *
                                        sizeof(BigWMPWords));
  }
  int num_classes =
      big_wmp_find_words(wmp->big_wmp, main_word, word_length,
                         blank_sets->classes, blank_sets->classes_capacity);
  if (num_classes > blank_sets->classes_capacity) {
    blank_sets->classes_capacity = num_classes;
    blank_sets->classes = realloc_or_die(
        blank_sets->classes, (size_t)num_classes * sizeof(BigWMPWords));
    num_classes =
        big_wmp_find_words(wmp->big_wmp, main_word, word_length,
                           blank_sets->classes, blank_sets->classes_capacity);
  }
  return num_classes;
}

bool wordsmog_blank_sets_find(WordsmogBlankSets *blank_sets, const WMP *wmp,
                              const BitRack *main_word, int word_length,
                              WordsmogTiles *tiles) {
  if (tiles->num_blanks == 1) {
    BitRack other_letters = *main_word;
    bit_rack_take_letter(&other_letters, BLANK_MACHINE_LETTER);
    tiles->blank_letters = big_wmp_get_completing_letters(
        wmp->big_wmp, &other_letters, word_length);
    return tiles->blank_letters != 0;
  }
  const int num_classes = find_classes(blank_sets, wmp, main_word, word_length);
  if (num_classes == 0) {
    return false;
  }
  if (num_classes > blank_sets->sets_capacity) {
    blank_sets->sets_capacity = blank_sets->classes_capacity;
    blank_sets->sets =
        realloc_or_die(blank_sets->sets, (size_t)blank_sets->sets_capacity *
                                             sizeof(WordsmogBlankSet));
  }
  uint8_t counts[BIT_RACK_MAX_ALPHABET_SIZE] = {0};
  for (int ml = 1; ml < BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    counts[ml] = bit_rack_get_letter(main_word, (MachineLetter)ml);
  }
  for (int class_idx = 0; class_idx < num_classes; class_idx++) {
    // The letters of the class's words that main_word does not have.
    const MachineLetter *word = blank_sets->classes[class_idx].letters;
    WordsmogBlankSet *set = &blank_sets->sets[class_idx];
    uint8_t counts_left[BIT_RACK_MAX_ALPHABET_SIZE];
    memcpy(counts_left, counts, sizeof(counts));
    int num_blanks = 0;
    for (int letter_idx = 0; letter_idx < word_length; letter_idx++) {
      const MachineLetter ml = word[letter_idx];
      if (counts_left[ml] > 0) {
        counts_left[ml]--;
      } else {
        set->letters[num_blanks++] = ml;
      }
    }
    assert(num_blanks == tiles->num_blanks);
  }
  wordsmog_tiles_set_blank_sets(tiles, blank_sets->sets, num_classes);
  return true;
}

#endif // MAGPIE_BIG
