#include "big_wmp_maker.h"

#include "../def/big_wmp_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/big_bit_rack.h"
#include "../ent/big_wmp.h"
#include "../ent/dictionary_word.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../util/io_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Words of one length, one after another.
typedef struct BigWMPWordList {
  MachineLetter *letters;
  int num_words;
  int capacity;
} BigWMPWordList;

// The words of each length up to BIG_WMP_MAX_WORD_LENGTH.
typedef struct BigWMPWordLists {
  BigWMPWordList lengths[BIG_WMP_MAX_WORD_LENGTH + 1];
  // The size of the alphabet, and whether any word, which is then left out, has
  // a blank or a letter past its end.
  int num_letters;
  bool has_other_letters;
} BigWMPWordLists;

static void word_lists_add(BigWMPWordLists *word_lists,
                           const MachineLetter *word, int length) {
  assert(length > 0 && length <= BIG_WMP_MAX_WORD_LENGTH);
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    if (word[letter_idx] == BLANK_MACHINE_LETTER ||
        word[letter_idx] >= word_lists->num_letters) {
      word_lists->has_other_letters = true;
      return;
    }
  }
  BigWMPWordList *word_list = &word_lists->lengths[length];
  if (word_list->num_words == word_list->capacity) {
    word_list->capacity = word_list->capacity ? word_list->capacity * 2 : 256;
    word_list->letters = realloc_or_die(
        word_list->letters, (size_t)word_list->capacity * (size_t)length);
  }
  memcpy(word_list->letters + (size_t)word_list->num_words * (size_t)length,
         word, (size_t)length);
  word_list->num_words++;
}

static void word_lists_destroy_contents(BigWMPWordLists *word_lists) {
  for (int length = 0; length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
    free(word_lists->lengths[length].letters);
  }
}

// A word's place in its list, with its tiles to bring anagrams together.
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

// Fills the table of word_length from its words, of which there are some.
static void make_big_wmp_length(BigWMP *big_wmp, int word_length,
                                const BigWMPWordList *word_list) {
  const int num_items = word_list->num_words;
  BigWMPSortItem *items =
      malloc_or_die((size_t)num_items * sizeof(BigWMPSortItem));
  for (int word_idx = 0; word_idx < num_items; word_idx++) {
    items[word_idx] = (BigWMPSortItem){
        .bit_rack = big_bit_rack_create_from_word(
            word_list->letters + (size_t)word_idx * (size_t)word_length,
            word_length),
        .word_idx = word_idx,
    };
  }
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
    memcpy(&for_length->word_letters[(size_t)item_idx * (size_t)word_length],
           word_list->letters +
               (size_t)items[item_idx].word_idx * (size_t)word_length,
           (size_t)word_length);
    if (item_idx + 1 == num_items ||
        sort_item_starts_class(items, item_idx + 1)) {
      big_wmp_add_class(big_wmp, word_length, (uint32_t)class_start,
                        (uint32_t)(item_idx + 1 - class_start));
      class_start = item_idx + 1;
    }
  }
  big_wmp_add_letter_rows(big_wmp, word_length);
  free(items);
}

// Returns NULL and pushes an error if a word has a letter that ld does not,
// which only the words of a lexicon for another distribution do.
static BigWMP *make_big_wmp_from_word_lists(const BigWMPWordLists *word_lists,
                                            const LetterDistribution *ld,
                                            ErrorStack *error_stack) {
  if (word_lists->has_other_letters) {
    error_stack_push(
        error_stack, ERROR_STATUS_WMP_DIFFERENT_LETTERS,
        get_formatted_string("cannot make a big wordmap for letter "
                             "distribution '%s': the lexicon has letters that "
                             "it does not",
                             ld_get_name(ld)));
    return NULL;
  }
  BigWMP *big_wmp = big_wmp_create_empty(ld_get_size(ld),
                                         big_wmp_get_letters_fingerprint(ld));
  for (int length = 1; length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
    if (word_lists->lengths[length].num_words > 0) {
      make_big_wmp_length(big_wmp, length, &word_lists->lengths[length]);
    }
  }
  return big_wmp;
}

static bool ld_is_supported(const LetterDistribution *ld,
                            ErrorStack *error_stack) {
  if (big_bit_rack_is_compatible_with_ld(ld)) {
    return true;
  }
  error_stack_push(
      error_stack, ERROR_STATUS_WMP_TOO_MANY_LETTERS,
      get_formatted_string("cannot make a big wordmap for letter distribution "
                           "'%s': it has %d letters, and at most %d are "
                           "supported",
                           ld_get_name(ld), ld_get_size(ld),
                           BIG_BIT_RACK_MAX_ALPHABET_SIZE));
  return false;
}

BigWMP *make_big_wmp_from_words(const DictionaryWordList *words,
                                const LetterDistribution *ld,
                                ErrorStack *error_stack) {
  if (!ld_is_supported(ld, error_stack)) {
    return NULL;
  }
  BigWMPWordLists word_lists = {.num_letters = ld_get_size(ld)};
  const int num_words = dictionary_word_list_get_count(words);
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    const DictionaryWord *word = dictionary_word_list_get_word(words, word_idx);
    word_lists_add(&word_lists, dictionary_word_get_word(word),
                   dictionary_word_get_length(word));
  }
  BigWMP *big_wmp = make_big_wmp_from_word_lists(&word_lists, ld, error_stack);
  word_lists_destroy_contents(&word_lists);
  return big_wmp;
}

// Adds the words that continue `word`, which has `length` letters, through the
// list of nodes at node_index. kwg_write_words would leave out those longer
// than the board, which a build with a larger one needs.
static void add_words_from_kwg(const KWG *kwg, uint32_t node_index,
                               MachineLetter *word, int length,
                               BigWMPWordLists *word_lists) {
  if (node_index == 0 || length == BIG_WMP_MAX_WORD_LENGTH) {
    return;
  }
  bool is_end = false;
  for (uint32_t list_index = node_index; !is_end; list_index++) {
    const uint32_t node = kwg_node(kwg, list_index);
    word[length] = (MachineLetter)kwg_node_tile(node);
    if (kwg_node_accepts(node)) {
      word_lists_add(word_lists, word, length + 1);
    }
    add_words_from_kwg(kwg, kwg_node_arc_index(node), word, length + 1,
                       word_lists);
    is_end = kwg_node_is_end(node);
  }
}

BigWMP *make_big_wmp_from_kwg(const KWG *kwg, const LetterDistribution *ld,
                              ErrorStack *error_stack) {
  if (!ld_is_supported(ld, error_stack)) {
    return NULL;
  }
  BigWMPWordLists word_lists = {.num_letters = ld_get_size(ld)};
  MachineLetter word[BIG_WMP_MAX_WORD_LENGTH];
  add_words_from_kwg(kwg, kwg_get_dawg_root_node_index(kwg), word, 0,
                     &word_lists);
  BigWMP *big_wmp = make_big_wmp_from_word_lists(&word_lists, ld, error_stack);
  word_lists_destroy_contents(&word_lists);
  if (!big_wmp) {
    return NULL;
  }
  big_wmp->complete_length = BIG_WMP_MAX_WORD_LENGTH;
  big_wmp->kwg_hash = kwg_get_hash(kwg);
  return big_wmp;
}
