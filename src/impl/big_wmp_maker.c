#include "big_wmp_maker.h"

#include "../def/big_wmp_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/big_bit_rack.h"
#include "../ent/big_wmp.h"
#include "../ent/dictionary_word.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../util/io_util.h"
#include "kwg_maker.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// A word's place in the list, with its tiles to bring anagrams together.
typedef struct BigWMPSortItem {
  BigBitRack bit_rack;
  int word_idx;
} BigWMPSortItem;

// Anagrams next to each other, in the list's order.
static int compare_big_wmp_sort_items(const void *a, const void *b) {
  const BigWMPSortItem *item_a = (const BigWMPSortItem *)a;
  const BigWMPSortItem *item_b = (const BigWMPSortItem *)b;
  for (int word_idx = 0; word_idx < BIG_BIT_RACK_WORDS; word_idx++) {
    const uint64_t word_a = item_a->bit_rack.words[word_idx];
    const uint64_t word_b = item_b->bit_rack.words[word_idx];
    if (word_a != word_b) {
      return word_a < word_b ? -1 : 1;
    }
  }
  return (item_a->word_idx > item_b->word_idx) -
         (item_a->word_idx < item_b->word_idx);
}

static int get_num_different_letters(const BigBitRack *bit_rack,
                                     int num_letters) {
  int num_different_letters = 0;
  for (int ml = 0; ml < num_letters; ml++) {
    num_different_letters +=
        big_bit_rack_get_letter(bit_rack, (MachineLetter)ml) > 0;
  }
  return num_different_letters;
}

static bool sort_item_starts_class(const BigWMPSortItem *items, int item_idx) {
  return item_idx == 0 || !big_bit_rack_equals(&items[item_idx - 1].bit_rack,
                                               &items[item_idx].bit_rack);
}

// Fills the table of word_length from its num_items words, which it sorts.
static void make_big_wmp_length(BigWMP *big_wmp, int word_length,
                                const DictionaryWordList *words,
                                BigWMPSortItem *items, int num_items) {
  qsort(items, (size_t)num_items, sizeof(BigWMPSortItem),
        compare_big_wmp_sort_items);
  uint32_t num_classes = 0;
  uint32_t num_blankable_letters = 0;
  for (int item_idx = 0; item_idx < num_items; item_idx++) {
    if (sort_item_starts_class(items, item_idx)) {
      num_classes++;
      num_blankable_letters += (uint32_t)get_num_different_letters(
          &items[item_idx].bit_rack, big_wmp->num_letters);
    }
  }
  BigWMPForLength *for_length = &big_wmp->lengths[word_length];
  big_wmp_allocate_length(for_length, word_length, (uint32_t)num_items,
                          num_classes, num_blankable_letters);
  int class_start = 0;
  for (int item_idx = 0; item_idx < num_items; item_idx++) {
    const DictionaryWord *word =
        dictionary_word_list_get_word(words, items[item_idx].word_idx);
    memcpy(&for_length->word_letters[(size_t)item_idx * (size_t)word_length],
           dictionary_word_get_word(word), (size_t)word_length);
    if (item_idx + 1 == num_items ||
        sort_item_starts_class(items, item_idx + 1)) {
      big_wmp_add_class(big_wmp, word_length, (uint32_t)class_start,
                        (uint32_t)(item_idx + 1 - class_start));
      class_start = item_idx + 1;
    }
  }
  big_wmp_add_letter_rows(big_wmp, word_length);
}

BigWMP *make_big_wmp_from_words(const DictionaryWordList *words,
                                const LetterDistribution *ld,
                                ErrorStack *error_stack) {
  if (!big_bit_rack_is_compatible_with_ld(ld)) {
    error_stack_push(
        error_stack, ERROR_STATUS_WMP_TOO_MANY_LETTERS,
        get_formatted_string("cannot make a big wordmap for letter "
                             "distribution '%s': it has %d letters, and at "
                             "most %d are supported",
                             ld_get_name(ld), ld_get_size(ld),
                             BIG_BIT_RACK_MAX_ALPHABET_SIZE));
    return NULL;
  }
  BigWMP *big_wmp = big_wmp_create_empty(ld);
  const int num_words = dictionary_word_list_get_count(words);
  int num_words_by_length[BIG_WMP_MAX_WORD_LENGTH + 1] = {0};
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    const int length = dictionary_word_get_length(
        dictionary_word_list_get_word(words, word_idx));
    assert(length > 0 && length <= BIG_WMP_MAX_WORD_LENGTH);
    num_words_by_length[length]++;
  }
  for (int length = 1; length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
    if (num_words_by_length[length] == 0) {
      continue;
    }
    BigWMPSortItem *items = malloc_or_die((size_t)num_words_by_length[length] *
                                          sizeof(BigWMPSortItem));
    int num_items = 0;
    for (int word_idx = 0; word_idx < num_words; word_idx++) {
      const DictionaryWord *word =
          dictionary_word_list_get_word(words, word_idx);
      if (dictionary_word_get_length(word) == length) {
        items[num_items++] = (BigWMPSortItem){
            .bit_rack = big_bit_rack_create_from_word(
                dictionary_word_get_word(word), length),
            .word_idx = word_idx,
        };
      }
    }
    make_big_wmp_length(big_wmp, length, words, items, num_items);
    free(items);
  }
  return big_wmp;
}

BigWMP *make_big_wmp_from_kwg(const KWG *kwg, const LetterDistribution *ld,
                              ErrorStack *error_stack) {
  DictionaryWordList *words = dictionary_word_list_create();
  kwg_write_words(kwg, kwg_get_dawg_root_node_index(kwg), words, NULL);
  BigWMP *big_wmp = make_big_wmp_from_words(words, ld, error_stack);
  dictionary_word_list_destroy(words);
  if (big_wmp) {
    big_wmp->kwg_hash = kwg_get_hash(kwg);
  }
  return big_wmp;
}
