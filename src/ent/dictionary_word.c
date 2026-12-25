#include "dictionary_word.h"

#include "../def/dictionary_word_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/data_filepaths.h"
#include "../ent/letter_distribution.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

const MachineLetter *
dictionary_word_get_word(const DictionaryWord *dictionary_word) {
  return dictionary_word->word;
}

uint8_t dictionary_word_get_length(const DictionaryWord *dictionary_word) {
  return dictionary_word->length;
}

DictionaryWordList *dictionary_word_list_create(void) {
  return dictionary_word_list_create_with_capacity(
      INITIAL_DICTIONARY_WORD_LIST_CAPACITY);
}

DictionaryWordList *dictionary_word_list_create_with_capacity(int capacity) {
  DictionaryWordList *dictionary_word_list =
      malloc_or_die(sizeof(DictionaryWordList));
  dictionary_word_list->capacity = capacity;
  dictionary_word_list->dictionary_words =
      malloc_or_die(sizeof(DictionaryWord) * dictionary_word_list->capacity);
  dictionary_word_list->count = 0;
  return dictionary_word_list;
}

void dictionary_word_list_clear(DictionaryWordList *dictionary_word_list) {
  dictionary_word_list->count = 0;
}

int dictionary_word_list_get_count(
    const DictionaryWordList *dictionary_word_list) {
  return dictionary_word_list->count;
}

DictionaryWord *
dictionary_word_list_get_word(const DictionaryWordList *dictionary_word_list,
                              int index) {
  return &dictionary_word_list->dictionary_words[index];
}

// Compare two dictionary words lexicographically
static inline int dictionary_word_compare(const DictionaryWord *word_a,
                                          const DictionaryWord *word_b) {
  const int len_a = word_a->length;
  const int len_b = word_b->length;
  const int min_len = len_a < len_b ? len_a : len_b;

  int cmp = memcmp(word_a->word, word_b->word, min_len);
  if (cmp != 0) {
    return cmp;
  }
  return len_a - len_b;
}

// Sorting moves only a small key for each word: the word's index and the next
// WORD_SORT_KEY_LETTERS of its letters, packed so that keys order as the
// letters do. Words that agree on all of them are then sorted by the letters
// after those.
enum {
  WORD_SORT_KEY_LETTERS = 10,
  WORD_SORT_LETTER_BITS = 6,
  WORD_SORT_KEY_BITS = WORD_SORT_KEY_LETTERS * WORD_SORT_LETTER_BITS,
  // A radix pass sorts by one letter of the keys or, for enough words to pay
  // for the counts, by two.
  WORD_SORT_WIDE_DIGIT_BITS = 2 * WORD_SORT_LETTER_BITS,
  WORD_SORT_MIN_WIDE_DIGIT_COUNT = 2048,
  // The most words sorted by insertion.
  WORD_SORT_MAX_INSERTION_COUNT = 24,
};

static_assert(MAX_ALPHABET_SIZE + 1 < (1 << WORD_SORT_LETTER_BITS),
              "a letter, or the end of a word, must fit in its bits of a key");
static_assert(WORD_SORT_KEY_BITS <= 64, "a key's letters must fit in it");

typedef struct WordSortKey {
  uint64_t letters;
  uint32_t word_index;
} WordSortKey;

// The key letters of a word from first_letter on. The end of the word is 0 and
// a letter is one more than its machine letter, so that the end comes before
// the separator, which is 0.
static inline uint64_t word_sort_get_letters(const DictionaryWord *word,
                                             int first_letter) {
  uint64_t letters = 0;
  int shift = WORD_SORT_KEY_BITS;
  for (int letter_idx = first_letter; letter_idx < word->length && shift > 0;
       letter_idx++) {
    shift -= WORD_SORT_LETTER_BITS;
    letters |= (uint64_t)(word->word[letter_idx] + 1) << shift;
  }
  return letters;
}

static void word_sort_keys_by_insertion(WordSortKey *keys, int count) {
  for (int key_idx = 1; key_idx < count; key_idx++) {
    const WordSortKey key = keys[key_idx];
    int hole_idx = key_idx;
    while (hole_idx > 0 && keys[hole_idx - 1].letters > key.letters) {
      keys[hole_idx] = keys[hole_idx - 1];
      hole_idx--;
    }
    keys[hole_idx] = key;
  }
}

// Sorts the keys by their letters, lowest digit first. temp_keys has room for
// as many.
static void word_sort_keys_by_radix(WordSortKey *keys, WordSortKey *temp_keys,
                                    int count) {
  const int digit_bits = count >= WORD_SORT_MIN_WIDE_DIGIT_COUNT
                             ? WORD_SORT_WIDE_DIGIT_BITS
                             : WORD_SORT_LETTER_BITS;
  const int number_of_digits = 1 << digit_bits;
  const uint64_t digit_mask = (uint64_t)number_of_digits - 1;
  int starts[1 << WORD_SORT_WIDE_DIGIT_BITS];
  WordSortKey *source = keys;
  WordSortKey *target = temp_keys;
  for (int shift = 0; shift < WORD_SORT_KEY_BITS; shift += digit_bits) {
    memset(starts, 0, sizeof(int) * (size_t)number_of_digits);
    for (int key_idx = 0; key_idx < count; key_idx++) {
      starts[(source[key_idx].letters >> shift) & digit_mask]++;
    }
    if (starts[(source[0].letters >> shift) & digit_mask] == count) {
      // They all have the same digit: often none is this long.
      continue;
    }
    int start = 0;
    for (int digit = 0; digit < number_of_digits; digit++) {
      const int digit_count = starts[digit];
      starts[digit] = start;
      start += digit_count;
    }
    for (int key_idx = 0; key_idx < count; key_idx++) {
      target[starts[(source[key_idx].letters >> shift) & digit_mask]++] =
          source[key_idx];
    }
    WordSortKey *swap = source;
    source = target;
    target = swap;
  }
  if (source != keys) {
    memcpy(keys, source, sizeof(WordSortKey) * (size_t)count);
  }
}

// Sorts the keys of words that agree on every letter before first_letter, by
// the letters from there on.
static void word_sort_keys(const DictionaryWord *words, WordSortKey *keys,
                           WordSortKey *temp_keys, int count,
                           int first_letter) {
  for (int key_idx = 0; key_idx < count; key_idx++) {
    keys[key_idx].letters =
        word_sort_get_letters(&words[keys[key_idx].word_index], first_letter);
  }
  if (count <= WORD_SORT_MAX_INSERTION_COUNT) {
    word_sort_keys_by_insertion(keys, count);
  } else {
    word_sort_keys_by_radix(keys, temp_keys, count);
  }
  const uint64_t last_letter_mask = (UINT64_C(1) << WORD_SORT_LETTER_BITS) - 1;
  int run_start = 0;
  while (run_start < count) {
    const uint64_t letters = keys[run_start].letters;
    int run_end = run_start + 1;
    while (run_end < count && keys[run_end].letters == letters) {
      run_end++;
    }
    // Words that ended within the key are the same word.
    if (run_end - run_start > 1 && (letters & last_letter_mask) != 0) {
      word_sort_keys(words, keys + run_start, temp_keys, run_end - run_start,
                     first_letter + WORD_SORT_KEY_LETTERS);
      // Only their order was wanted.
      for (int key_idx = run_start; key_idx < run_end; key_idx++) {
        keys[key_idx].letters = letters;
      }
    }
    run_start = run_end;
  }
}

// The keys of the list's words, in the words' order. The caller frees them.
static WordSortKey *
word_sort_keys_create(const DictionaryWordList *dictionary_word_list) {
  const int count = dictionary_word_list->count;
  WordSortKey *keys = malloc_or_die(sizeof(WordSortKey) * (size_t)count);
  WordSortKey *temp_keys = malloc_or_die(sizeof(WordSortKey) * (size_t)count);
  for (int key_idx = 0; key_idx < count; key_idx++) {
    keys[key_idx].word_index = (uint32_t)key_idx;
  }
  word_sort_keys(dictionary_word_list->dictionary_words, keys, temp_keys, count,
                 0);
  free(temp_keys);
  return keys;
}

void dictionary_word_list_sort(DictionaryWordList *dictionary_word_list) {
  const int count = dictionary_word_list->count;
  if (count <= 1) {
    return;
  }
  WordSortKey *keys = word_sort_keys_create(dictionary_word_list);
  DictionaryWord *sorted_words =
      malloc_or_die(sizeof(DictionaryWord) * (size_t)count);
  for (int key_idx = 0; key_idx < count; key_idx++) {
    sorted_words[key_idx] =
        dictionary_word_list->dictionary_words[keys[key_idx].word_index];
  }
  free(keys);
  free(dictionary_word_list->dictionary_words);
  dictionary_word_list->dictionary_words = sorted_words;
  dictionary_word_list->capacity = count;
}

void dictionary_word_list_unique(DictionaryWordList *sorted,
                                 DictionaryWordList *unique) {
  for (int i = 0; i < sorted->count; i++) {
    if (i == 0 ||
        dictionary_word_compare(&sorted->dictionary_words[i],
                                &sorted->dictionary_words[i - 1]) != 0) {
      dictionary_word_list_add_word(unique, sorted->dictionary_words[i].word,
                                    sorted->dictionary_words[i].length);
    }
  }
}

void dictionary_word_list_add_sorted_unique(const DictionaryWordList *words,
                                            DictionaryWordList *unique) {
  const int count = words->count;
  if (count == 0) {
    return;
  }
  WordSortKey *keys = word_sort_keys_create(words);
  const DictionaryWord *previous_word = NULL;
  for (int key_idx = 0; key_idx < count; key_idx++) {
    const DictionaryWord *word =
        &words->dictionary_words[keys[key_idx].word_index];
    if (key_idx == 0 || keys[key_idx].letters != keys[key_idx - 1].letters ||
        dictionary_word_compare(word, previous_word) != 0) {
      dictionary_word_list_add_word(unique, word->word, word->length);
      previous_word = word;
    }
  }
  free(keys);
}

void dictionary_word_list_add_merged(const DictionaryWordList *words_a,
                                     const DictionaryWordList *words_b,
                                     DictionaryWordList *merged) {
  int idx_a = 0;
  int idx_b = 0;
  while (idx_a < words_a->count || idx_b < words_b->count) {
    int order = 0;
    if (idx_a == words_a->count) {
      order = 1;
    } else if (idx_b == words_b->count) {
      order = -1;
    } else {
      order = dictionary_word_compare(&words_a->dictionary_words[idx_a],
                                      &words_b->dictionary_words[idx_b]);
    }
    const DictionaryWord *word = order <= 0 ? &words_a->dictionary_words[idx_a]
                                            : &words_b->dictionary_words[idx_b];
    dictionary_word_list_add_word(merged, word->word, word->length);
    if (order <= 0) {
      idx_a++;
    }
    if (order >= 0) {
      idx_b++;
    }
  }
}

void dictionary_word_list_destroy(DictionaryWordList *dictionary_word_list) {
  free(dictionary_word_list->dictionary_words);
  free(dictionary_word_list);
}

void dictionary_word_list_write_to_file(
    const DictionaryWordList *dictionary_word_list,
    const LetterDistribution *ld, const char *data_paths,
    const char *output_name, ErrorStack *error_stack) {
  char *filename = data_filepaths_get_writable_filename(
      data_paths, output_name, DATA_FILEPATH_TYPE_LEXICON, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  StringBuilder *sb = string_builder_create();
  for (int word_idx = 0; word_idx < dictionary_word_list->count; word_idx++) {
    const DictionaryWord *word =
        &dictionary_word_list->dictionary_words[word_idx];
    for (int letter_idx = 0; letter_idx < word->length; letter_idx++) {
      char *hl = ld_ml_to_hl(ld, word->word[letter_idx]);
      string_builder_add_string(sb, hl);
      free(hl);
    }
    string_builder_add_string(sb, "\n");
  }
  write_string_to_file(filename, "wb", string_builder_peek(sb), error_stack);
  string_builder_destroy(sb);
  free(filename);
}
