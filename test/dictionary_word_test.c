#include "dictionary_word_test.h"

#include "../src/def/kwg_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/ent/dictionary_word.h"
#include "../src/ent/xoshiro.h"
#include "../src/util/io_util.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The order the sort must give, letter by letter: a word comes after its own
// prefixes, and before a longer word whose next letter is the separator, 0.
static int compare_words(const void *left, const void *right) {
  const DictionaryWord *left_word = (const DictionaryWord *)left;
  const DictionaryWord *right_word = (const DictionaryWord *)right;
  for (int letter_idx = 0;; letter_idx++) {
    if (letter_idx == left_word->length || letter_idx == right_word->length) {
      return (int)left_word->length - (int)right_word->length;
    }
    if (left_word->word[letter_idx] != right_word->word[letter_idx]) {
      return (int)left_word->word[letter_idx] -
             (int)right_word->word[letter_idx];
    }
  }
}

// Adds count words of up to max_length letters. Each shares a random part of
// one of a few long stems, so that many agree on more letters than a sort key
// holds, and some are repeated. With few letters more of them are.
static void add_random_words(DictionaryWordList *words, XoshiroPRNG *prng,
                             int count, int max_length, int num_letters) {
  enum { NUM_STEMS = 3 };
  MachineLetter stems[NUM_STEMS][MAX_KWG_STRING_LENGTH];
  for (int stem_idx = 0; stem_idx < NUM_STEMS; stem_idx++) {
    for (int letter_idx = 0; letter_idx < max_length; letter_idx++) {
      stems[stem_idx][letter_idx] =
          (MachineLetter)prng_get_random_number(prng, (uint64_t)num_letters);
    }
  }
  for (int word_idx = 0; word_idx < count; word_idx++) {
    MachineLetter word[MAX_KWG_STRING_LENGTH];
    memcpy(word, stems[prng_get_random_number(prng, NUM_STEMS)], sizeof(word));
    const int length =
        1 + (int)prng_get_random_number(prng, (uint64_t)max_length);
    for (int letter_idx =
             (int)prng_get_random_number(prng, (uint64_t)max_length + 1);
         letter_idx < length; letter_idx++) {
      word[letter_idx] =
          (MachineLetter)prng_get_random_number(prng, (uint64_t)num_letters);
    }
    dictionary_word_list_add_word(words, word, length);
  }
}

static void assert_same_words(const DictionaryWordList *words,
                              const DictionaryWord *expected, int count) {
  assert(dictionary_word_list_get_count(words) == count);
  for (int word_idx = 0; word_idx < count; word_idx++) {
    assert(compare_words(dictionary_word_list_get_word(words, word_idx),
                         &expected[word_idx]) == 0);
  }
}

static DictionaryWord *sorted_copy(const DictionaryWordList *words) {
  const int count = dictionary_word_list_get_count(words);
  DictionaryWord *copy =
      malloc_or_die(sizeof(DictionaryWord) * (size_t)(count + 1));
  for (int word_idx = 0; word_idx < count; word_idx++) {
    copy[word_idx] = *dictionary_word_list_get_word(words, word_idx);
  }
  qsort(copy, (size_t)count, sizeof(DictionaryWord), compare_words);
  return copy;
}

static int remove_repeats(DictionaryWord *sorted_words, int count) {
  int unique_count = 0;
  for (int word_idx = 0; word_idx < count; word_idx++) {
    if (unique_count == 0 || compare_words(&sorted_words[unique_count - 1],
                                           &sorted_words[word_idx]) != 0) {
      sorted_words[unique_count] = sorted_words[word_idx];
      unique_count++;
    }
  }
  return unique_count;
}

static void test_sorts(XoshiroPRNG *prng, int count, int max_length,
                       int num_letters) {
  DictionaryWordList *words = dictionary_word_list_create();
  add_random_words(words, prng, count, max_length, num_letters);
  DictionaryWordList *more_words = dictionary_word_list_create();
  add_random_words(more_words, prng, count / 3, max_length, num_letters);

  DictionaryWord *expected = sorted_copy(words);
  DictionaryWordList *unique = dictionary_word_list_create();
  dictionary_word_list_add_sorted_unique(words, unique);
  dictionary_word_list_sort(words);
  assert_same_words(words, expected, count);
  assert_same_words(unique, expected, remove_repeats(expected, count));
  free(expected);

  // Merged: what sorting both lists together gives.
  DictionaryWordList *more_unique = dictionary_word_list_create();
  dictionary_word_list_add_sorted_unique(more_words, more_unique);
  DictionaryWordList *merged = dictionary_word_list_create();
  dictionary_word_list_add_merged(unique, more_unique, merged);
  for (int word_idx = 0; word_idx < dictionary_word_list_get_count(more_words);
       word_idx++) {
    const DictionaryWord *word =
        dictionary_word_list_get_word(more_words, word_idx);
    dictionary_word_list_add_word(words, dictionary_word_get_word(word),
                                  dictionary_word_get_length(word));
  }
  expected = sorted_copy(words);
  assert_same_words(
      merged, expected,
      remove_repeats(expected, dictionary_word_list_get_count(words)));
  free(expected);

  dictionary_word_list_destroy(merged);
  dictionary_word_list_destroy(more_unique);
  dictionary_word_list_destroy(unique);
  dictionary_word_list_destroy(more_words);
  dictionary_word_list_destroy(words);
}

void test_dictionary_word(void) {
  XoshiroPRNG *prng = prng_create(20261222);
  // Counts on both sides of where the sort changes method.
  static const int counts[] = {0, 1, 2, 3, 24, 25, 200, 2047, 2048, 20000};
  static const int num_letters[] = {1, 2, 27, MAX_ALPHABET_SIZE};
  for (size_t count_idx = 0; count_idx < sizeof(counts) / sizeof(counts[0]);
       count_idx++) {
    for (size_t letters_idx = 0;
         letters_idx < sizeof(num_letters) / sizeof(num_letters[0]);
         letters_idx++) {
      test_sorts(prng, counts[count_idx], MAX_KWG_STRING_LENGTH,
                 num_letters[letters_idx]);
      test_sorts(prng, counts[count_idx], 5, num_letters[letters_idx]);
    }
  }
  prng_destroy(prng);
}
