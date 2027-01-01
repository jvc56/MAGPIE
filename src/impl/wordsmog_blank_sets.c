#include "wordsmog_blank_sets.h"

#include "../def/bit_rack_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/big_wmp.h"
#include "../ent/bit_rack.h"
#include "../ent/kwg.h"
#include "../ent/kwg_alpha.h"
#include "../ent/rack.h"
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

// A search of a word graph for the sets of letters that complete a rack.
typedef struct GraphSearch {
  WordsmogBlankSets *blank_sets;
  const KWG *kwg;
  // The word's letters, with those of the blanks before the next.
  Rack rack;
  int num_blanks;
  WordsmogBlankSet set;
  int num_sets;
} GraphSearch;

// Adds the sets whose letters from blank_idx on are first_ml or later ones, in
// ascending order.
static void find_sets_in_graph(GraphSearch *search, int blank_idx,
                               int first_ml) {
  if (blank_idx < search->num_blanks - 1) {
    for (int ml = first_ml; ml < rack_get_dist_size(&search->rack); ml++) {
      rack_add_letter(&search->rack, (MachineLetter)ml);
      search->set.letters[blank_idx] = (MachineLetter)ml;
      find_sets_in_graph(search, blank_idx + 1, ml);
      rack_take_letter(&search->rack, (MachineLetter)ml);
    }
    return;
  }
  const uint64_t completing =
      kwg_compute_alpha_cross_set(search->kwg, &search->rack);
  WordsmogBlankSets *blank_sets = search->blank_sets;
  for (int ml = first_ml; ml < rack_get_dist_size(&search->rack); ml++) {
    if (((completing >> ml) & 1U) == 0) {
      continue;
    }
    if (search->num_sets == blank_sets->sets_capacity) {
      blank_sets->sets_capacity = blank_sets->sets_capacity == 0
                                      ? WORDSMOG_BLANK_SETS_INITIAL_CAPACITY
                                      : 2 * blank_sets->sets_capacity;
      blank_sets->sets =
          realloc_or_die(blank_sets->sets, (size_t)blank_sets->sets_capacity *
                                               sizeof(WordsmogBlankSet));
    }
    search->set.letters[blank_idx] = (MachineLetter)ml;
    blank_sets->sets[search->num_sets++] = search->set;
  }
}

bool wordsmog_blank_sets_find_in_graph(WordsmogBlankSets *blank_sets,
                                       const KWG *kwg, int ld_size,
                                       const BitRack *main_word,
                                       WordsmogTiles *tiles) {
  GraphSearch search = {
      .blank_sets = blank_sets, .kwg = kwg, .num_blanks = tiles->num_blanks};
  rack_set_dist_size_and_reset(&search.rack, ld_size);
  for (int ml = 1; ml < ld_size; ml++) {
    rack_add_letters(&search.rack, (MachineLetter)ml,
                     bit_rack_get_letter(main_word, (MachineLetter)ml));
  }
  if (tiles->num_blanks == 1) {
    tiles->blank_letters =
        kwg_compute_alpha_cross_set(kwg, &search.rack) & ~(uint64_t)1;
    return tiles->blank_letters != 0;
  }
  find_sets_in_graph(&search, 0, 1);
  if (search.num_sets == 0) {
    return false;
  }
  wordsmog_tiles_set_blank_sets(tiles, blank_sets->sets, search.num_sets);
  return true;
}

#endif // MAGPIE_BIG
