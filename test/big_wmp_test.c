#include "big_wmp_test.h"

#include "../src/compat/cfile.h"
#include "../src/compat/ctime.h"
#include "../src/def/big_wmp_defs.h"
#include "../src/def/bit_rack_defs.h"
#include "../src/def/board_defs.h"
#include "../src/def/kwg_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/wmp_defs.h"
#include "../src/ent/big_bit_rack.h"
#include "../src/ent/big_wmp.h"
#include "../src/ent/bit_rack.h"
#include "../src/ent/dictionary_word.h"
#include "../src/ent/game.h"
#include "../src/ent/kwg.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/wmp.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/big_wmp_maker.h"
#include "../src/impl/config.h"
#include "../src/impl/kwg_maker.h"
#include "../src/impl/wmp_maker.h"
#include "../src/util/io_util.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // More than any lookup in these tests finds.
  BIG_WMP_TEST_MAX_CLASSES = 400000,
  BIG_WMP_TEST_MAX_WORDS = 40000,
  BIG_WMP_TEST_LONG_ALPHABET = BIG_BIT_RACK_MAX_ALPHABET_SIZE,
  // Against the WMP: the blanks it takes, and one word in how many is tried.
  BIG_WMP_TEST_MAX_WMP_BLANKS = 2,
  BIG_WMP_TEST_WORD_PERIOD = 9,
  // The different letters of a random word.
  BIG_WMP_TEST_LETTERS_PER_WORD = 3,
  BIG_WMP_TEST_RANDOM_WORDS = 1500,
  BIG_WMP_TEST_MAX_BLANKS = 6,
  BIG_WMP_TEST_EQUAL_HASH_WORDS = 400,
  BIG_WMP_TEST_EQUAL_HASH_LENGTH = 6,
  BIG_WMP_TEST_MIN_REPEATED_BLANKS = 1,
  BIG_WMP_TEST_MAX_REPEATED_BLANKS = 3,
  // Letter distributions, of which the first few have the same letters.
  BIG_WMP_TEST_NUM_NAMES = 5,
  BIG_WMP_TEST_SAME_LETTERS_NAMES = 3,
  BIG_WMP_TEST_FILE_WORDS = 300,
  BIG_WMP_TEST_FILE_MAX_LENGTH = 6,
};

// Where the parts of a file are.
enum {
  BIG_WMP_FILE_VERSION_OFFSET = BIG_WMP_MAGIC_BYTES,
  BIG_WMP_FILE_NUM_LETTERS_OFFSET = BIG_WMP_FILE_VERSION_OFFSET + 4,
  BIG_WMP_FILE_MAX_WORD_LENGTH_OFFSET = BIG_WMP_FILE_NUM_LETTERS_OFFSET + 4,
  BIG_WMP_FILE_COMPLETE_LENGTH_OFFSET = BIG_WMP_FILE_MAX_WORD_LENGTH_OFFSET + 4,
  BIG_WMP_FILE_LETTERS_OFFSET = BIG_WMP_FILE_COMPLETE_LENGTH_OFFSET + 4,
  // After the word graph's hash.
  BIG_WMP_FILE_LENGTH_1_OFFSET = BIG_WMP_FILE_LETTERS_OFFSET + 8 + 8,
  // No word has one letter, so length 1 is only its five counts.
  BIG_WMP_FILE_LENGTH_2_OFFSET = BIG_WMP_FILE_LENGTH_1_OFFSET + 5 * 4,
  BIG_WMP_FILE_LENGTH_2_SLOTS_OFFSET = BIG_WMP_FILE_LENGTH_2_OFFSET + 5 * 4,
};

// Words of one length, one after another, that can be sorted to compare two
// lookups that find them in different orders.
typedef struct WordSet {
  MachineLetter *letters;
  int num_words;
  int word_length;
} WordSet;

static WordSet word_set_create(void) {
  return (WordSet){
      .letters = malloc_or_die((size_t)BIG_WMP_TEST_MAX_WORDS *
                                   BIG_WMP_MAX_WORD_LENGTH +
                               WMP_WORD_BUFFER_SLACK_BYTES),
  };
}

static void word_set_add(WordSet *word_set, const MachineLetter *letters,
                         int num_words) {
  assert(word_set->num_words + num_words <= BIG_WMP_TEST_MAX_WORDS);
  memcpy(word_set->letters +
             (size_t)word_set->num_words * (size_t)word_set->word_length,
         letters, (size_t)num_words * (size_t)word_set->word_length);
  word_set->num_words += num_words;
}

// qsort takes no context, so there is a comparison for the longest length and
// the words are padded to it.
static int compare_padded_words(const void *a, const void *b) {
  return memcmp(a, b, BIG_WMP_MAX_WORD_LENGTH);
}

static MachineLetter *word_set_get_sorted(const WordSet *word_set) {
  MachineLetter *sorted =
      calloc_or_die((size_t)word_set->num_words + 1, BIG_WMP_MAX_WORD_LENGTH);
  for (int word_idx = 0; word_idx < word_set->num_words; word_idx++) {
    memcpy(sorted + (size_t)word_idx * BIG_WMP_MAX_WORD_LENGTH,
           word_set->letters + (size_t)word_idx * (size_t)word_set->word_length,
           (size_t)word_set->word_length);
  }
  qsort(sorted, (size_t)word_set->num_words, BIG_WMP_MAX_WORD_LENGTH,
        compare_padded_words);
  return sorted;
}

static void assert_word_sets_equal(const WordSet *word_set_1,
                                   const WordSet *word_set_2) {
  assert(word_set_1->num_words == word_set_2->num_words);
  MachineLetter *sorted_1 = word_set_get_sorted(word_set_1);
  MachineLetter *sorted_2 = word_set_get_sorted(word_set_2);
  assert(memcmp(sorted_1, sorted_2,
                (size_t)word_set_1->num_words * BIG_WMP_MAX_WORD_LENGTH) == 0);
  free(sorted_1);
  free(sorted_2);
}

typedef struct BigWMPTest {
  const BigWMP *big_wmp;
  XoshiroPRNG *prng;
  BigWMPWords *classes;
  WordSet found;
  WordSet expected;
  // What the filters say of racks that spell nothing.
  int num_wordless_racks;
  int num_wordless_racks_passed;
} BigWMPTest;

static BigWMPTest *big_wmp_test_create(const BigWMP *big_wmp) {
  BigWMPTest *test = calloc_or_die(1, sizeof(BigWMPTest));
  test->big_wmp = big_wmp;
  test->prng = prng_create(17);
  test->classes = malloc_or_die(BIG_WMP_TEST_MAX_CLASSES * sizeof(BigWMPWords));
  test->found = word_set_create();
  test->expected = word_set_create();
  return test;
}

static void big_wmp_test_destroy(BigWMPTest *test) {
  prng_destroy(test->prng);
  free(test->classes);
  free(test->found.letters);
  free(test->expected.letters);
  free(test);
}

// Looks the rack up in the big wordmap in every way there is, and checks that
// the words found are those in test->expected.
static void assert_lookups_find_expected(BigWMPTest *test,
                                         const BigBitRack *bit_rack,
                                         int word_length) {
  const int num_classes =
      big_wmp_find_words(test->big_wmp, bit_rack, word_length, test->classes,
                         BIG_WMP_TEST_MAX_CLASSES);
  assert(num_classes <= BIG_WMP_TEST_MAX_CLASSES);
  test->found.num_words = 0;
  test->found.word_length = word_length;
  for (int class_idx = 0; class_idx < num_classes; class_idx++) {
    assert(test->classes[class_idx].num_words > 0);
    word_set_add(&test->found, test->classes[class_idx].letters,
                 test->classes[class_idx].num_words);
  }
  assert_word_sets_equal(&test->found, &test->expected);

  // Too little room changes what is written, but not the count.
  BigWMPWords first_class = {0};
  assert(big_wmp_find_words(test->big_wmp, bit_rack, word_length, &first_class,
                            1) == num_classes);
  assert(big_wmp_find_words(test->big_wmp, bit_rack, word_length, NULL, 0) ==
         num_classes);
  if (num_classes > 0) {
    assert(first_class.letters == test->classes[0].letters);
  }

  const bool may_have_words =
      big_wmp_may_have_words(test->big_wmp, bit_rack, word_length);
  assert(may_have_words || num_classes == 0);
  if (num_classes == 0) {
    test->num_wordless_racks++;
    test->num_wordless_racks_passed += may_have_words;
  }

  if (big_bit_rack_get_letter(bit_rack, BLANK_MACHINE_LETTER) == 1) {
    // The letter that each word found has for the blank.
    BigBitRack letters = *bit_rack;
    big_bit_rack_take_letter(&letters, BLANK_MACHINE_LETTER);
    uint64_t expected_letters = 0;
    for (int word_idx = 0; word_idx < test->expected.num_words; word_idx++) {
      const BigBitRack word_bit_rack = big_bit_rack_create_from_word(
          test->expected.letters + (size_t)word_idx * (size_t)word_length,
          word_length);
      for (int ml = 1; ml < test->big_wmp->num_letters; ml++) {
        if (big_bit_rack_get_letter(&word_bit_rack, (MachineLetter)ml) >
            big_bit_rack_get_letter(&letters, (MachineLetter)ml)) {
          expected_letters |= UINT64_C(1) << ml;
        }
      }
    }
    assert(big_wmp_get_completing_letters(test->big_wmp, &letters,
                                          word_length) == expected_letters);
  }
}

// Turns num_blanks different squares of a word into blanks.
static void replace_with_blanks(XoshiroPRNG *prng, MachineLetter *word,
                                int word_length, int num_blanks) {
  int num_replaced = 0;
  while (num_replaced < num_blanks) {
    const uint64_t letter_idx =
        prng_get_random_number(prng, (uint64_t)word_length);
    if (word[letter_idx] != BLANK_MACHINE_LETTER) {
      word[letter_idx] = BLANK_MACHINE_LETTER;
      num_replaced++;
    }
  }
}

static MachineLetter get_random_letter(XoshiroPRNG *prng, int num_letters) {
  return (MachineLetter)(1 + prng_get_random_number(
                                 prng, (uint64_t)(num_letters - 1)));
}

#ifndef MAGPIE_BIG
// ----- against the WMP ------------------------------------------------------

static void assert_same_words_as_wmp(BigWMPTest *test, const WMP *wmp,
                                     const MachineLetter *tiles,
                                     int word_length) {
  BitRack bit_rack = bit_rack_create_empty();
  for (int tile_idx = 0; tile_idx < word_length; tile_idx++) {
    bit_rack_add_letter(&bit_rack, tiles[tile_idx]);
  }
  test->expected.word_length = word_length;
  test->expected.num_words =
      wmp_write_words_to_buffer(wmp, &bit_rack, word_length,
                                test->expected.letters) /
      word_length;
  const BigBitRack big_bit_rack =
      big_bit_rack_create_from_word(tiles, word_length);
  assert_lookups_find_expected(test, &big_bit_rack, word_length);
}

static void test_big_wmp_matches_wmp(void) {
  // The standard tiles on any board: a WMP takes no more than two blanks.
  Config *config =
      config_create_or_die("set -lex CSW21 -ld english -wmp false");
  const LetterDistribution *ld = config_get_ld(config);
  Game *game = config_game_create(config);
  const KWG *kwg = player_get_kwg(game_get_player(game, 0));
  DictionaryWordList *words = dictionary_word_list_create();
  kwg_write_words(kwg, kwg_get_dawg_root_node_index(kwg), words, NULL);
  WMP *wmp = make_wmp_from_words(words, ld, 0);
  ErrorStack *error_stack = error_stack_create();
  BigWMP *big_wmp = make_big_wmp_from_kwg(kwg, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(big_wmp->kwg_hash == kwg_get_hash(kwg));
  BigWMPTest *test = big_wmp_test_create(big_wmp);

  const int num_words = dictionary_word_list_get_count(words);
  int num_big_words = 0;
  for (int length = 1; length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
    num_big_words += (int)big_wmp->lengths[length].num_words;
  }
  assert(num_big_words == num_words);

  MachineLetter tiles[BOARD_DIM];
  for (int word_idx = 0; word_idx < num_words;
       word_idx += BIG_WMP_TEST_WORD_PERIOD) {
    const DictionaryWord *word = dictionary_word_list_get_word(words, word_idx);
    const int length = dictionary_word_get_length(word);
    for (int num_blanks = 0;
         num_blanks <= BIG_WMP_TEST_MAX_WMP_BLANKS && num_blanks <= length;
         num_blanks++) {
      // Racks that spell a word
      memcpy(tiles, dictionary_word_get_word(word), (size_t)length);
      replace_with_blanks(test->prng, tiles, length, num_blanks);
      assert_same_words_as_wmp(test, wmp, tiles, length);
      assert(test->expected.num_words > 0);
      // and racks a tile away from one, which mostly do not.
      if (num_blanks < length) {
        for (int tile_idx = 0; tile_idx < length; tile_idx++) {
          if (tiles[tile_idx] != BLANK_MACHINE_LETTER) {
            tiles[tile_idx] = get_random_letter(test->prng, ld_get_size(ld));
            break;
          }
        }
        assert_same_words_as_wmp(test, wmp, tiles, length);
      }
    }
  }
  // The filters are there to stop such racks.
  assert(test->num_wordless_racks > 10000);
  assert(test->num_wordless_racks_passed * 10 < test->num_wordless_racks);

  big_wmp_test_destroy(test);
  big_wmp_destroy(big_wmp);
  error_stack_destroy(error_stack);
  wmp_destroy(wmp);
  dictionary_word_list_destroy(words);
  game_destroy(game);
  config_destroy(config);
}

#endif // MAGPIE_BIG

// ----- against reading the word list ----------------------------------------

static void assert_same_words_as_list(BigWMPTest *test,
                                      const DictionaryWordList *words,
                                      const MachineLetter *tiles,
                                      int word_length) {
  int tile_counts[BIG_BIT_RACK_MAX_ALPHABET_SIZE] = {0};
  for (int tile_idx = 0; tile_idx < word_length; tile_idx++) {
    tile_counts[tiles[tile_idx]]++;
  }
  test->expected.num_words = 0;
  test->expected.word_length = word_length;
  for (int word_idx = 0; word_idx < dictionary_word_list_get_count(words);
       word_idx++) {
    const DictionaryWord *word = dictionary_word_list_get_word(words, word_idx);
    if (dictionary_word_get_length(word) != word_length) {
      continue;
    }
    int counts_left[BIG_BIT_RACK_MAX_ALPHABET_SIZE];
    memcpy(counts_left, tile_counts, sizeof(counts_left));
    int blanks_needed = 0;
    for (int letter_idx = 0; letter_idx < word_length; letter_idx++) {
      const MachineLetter ml = dictionary_word_get_word(word)[letter_idx];
      if (counts_left[ml] > 0) {
        counts_left[ml]--;
      } else {
        blanks_needed++;
      }
    }
    if (blanks_needed == tile_counts[BLANK_MACHINE_LETTER]) {
      word_set_add(&test->expected, dictionary_word_get_word(word), 1);
    }
  }
  const BigBitRack bit_rack = big_bit_rack_create_from_word(tiles, word_length);
  assert_lookups_find_expected(test, &bit_rack, word_length);
}

// Different random words of num_letters letters. They use few letters each, so
// that many are anagrams and a letter can be in a word many times.
static DictionaryWordList *create_random_words(XoshiroPRNG *prng,
                                               int num_letters, int num_words,
                                               int max_length) {
  DictionaryWordList *words = dictionary_word_list_create();
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    MachineLetter letters[BIG_WMP_TEST_LETTERS_PER_WORD];
    for (int letter_idx = 0; letter_idx < BIG_WMP_TEST_LETTERS_PER_WORD;
         letter_idx++) {
      letters[letter_idx] = get_random_letter(prng, num_letters);
    }
    // Always some with the last letter, whose bit is the highest.
    if (word_idx % 4 == 0) {
      letters[0] = (MachineLetter)(num_letters - 1);
    }
    const int length =
        2 + (int)prng_get_random_number(prng, (uint64_t)(max_length - 1));
    MachineLetter word[MAX_KWG_STRING_LENGTH] = {0};
    for (int letter_idx = 0; letter_idx < length; letter_idx++) {
      word[letter_idx] =
          letters[prng_get_random_number(prng, BIG_WMP_TEST_LETTERS_PER_WORD)];
    }
    dictionary_word_list_add_word(words, word, length);
  }
  // Every square the same letter: the most of one that a word can have.
  MachineLetter repeated[MAX_KWG_STRING_LENGTH];
  memset(repeated, num_letters - 1, sizeof(repeated));
  dictionary_word_list_add_word(words, repeated, max_length);
  DictionaryWordList *unique = dictionary_word_list_create();
  dictionary_word_list_add_sorted_unique(words, unique);
  dictionary_word_list_destroy(words);
  return unique;
}

// Words of an alphabet of num_letters letters, with up to 5 blanks.
static void test_big_wmp_random_words(const LetterDistribution *ld) {
  XoshiroPRNG *prng = prng_create(3);
  DictionaryWordList *words = create_random_words(
      prng, ld_get_size(ld), BIG_WMP_TEST_RANDOM_WORDS, BOARD_DIM);
  ErrorStack *error_stack = error_stack_create();
  BigWMP *big_wmp = make_big_wmp_from_words(words, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(big_wmp->num_letters == ld_get_size(ld));
  BigWMPTest *test = big_wmp_test_create(big_wmp);
  MachineLetter tiles[MAX_KWG_STRING_LENGTH];
  for (int word_idx = 0; word_idx < dictionary_word_list_get_count(words);
       word_idx++) {
    const DictionaryWord *word = dictionary_word_list_get_word(words, word_idx);
    const int length = dictionary_word_get_length(word);
    const int num_blanks = word_idx % (BIG_WMP_TEST_MAX_BLANKS + 1);
    if (num_blanks > length) {
      continue;
    }
    memcpy(tiles, dictionary_word_get_word(word), (size_t)length);
    replace_with_blanks(prng, tiles, length, num_blanks);
    assert_same_words_as_list(test, words, tiles, length);
    assert(test->expected.num_words > 0);
    tiles[prng_get_random_number(prng, (uint64_t)length)] =
        get_random_letter(prng, ld_get_size(ld));
    assert_same_words_as_list(test, words, tiles, length);
  }
  // The word of one letter alone, whose blanks must all be that letter.
  for (int num_blanks = 0; num_blanks <= BIG_WMP_TEST_MAX_BLANKS;
       num_blanks++) {
    memset(tiles, ld_get_size(ld) - 1, sizeof(tiles));
    memset(tiles, BLANK_MACHINE_LETTER, (size_t)num_blanks);
    assert_same_words_as_list(test, words, tiles, BOARD_DIM);
    assert(test->expected.num_words > 0);
  }
  // More of each letter than most words, or any, have.
  for (int ml = 1; ml < ld_get_size(ld); ml++) {
    for (int num_blanks = 0; num_blanks <= BIG_WMP_TEST_MAX_BLANKS;
         num_blanks++) {
      memset(tiles, ml, sizeof(tiles));
      memset(tiles, BLANK_MACHINE_LETTER, (size_t)num_blanks);
      assert_same_words_as_list(test, words, tiles, BOARD_DIM);
    }
  }
  // Nothing but blanks spells every word of its length.
  for (int length = 1; length <= BIG_WMP_TEST_MAX_BLANKS; length++) {
    memset(tiles, BLANK_MACHINE_LETTER, sizeof(tiles));
    assert_same_words_as_list(test, words, tiles, length);
    assert(test->expected.num_words == (int)big_wmp->lengths[length].num_words);
  }
  // No words are this long, nor any at all this short.
  const BigBitRack empty = big_bit_rack_create_empty();
  assert(big_wmp_find_words(big_wmp, &empty, 0, NULL, 0) == 0);
  assert(!big_wmp_may_have_words(big_wmp, &empty, 0));
  assert(!big_wmp_may_have_words(big_wmp, &empty, BIG_WMP_MAX_WORD_LENGTH + 1));
  big_wmp_test_destroy(test);
  big_wmp_destroy(big_wmp);
  error_stack_destroy(error_stack);
  dictionary_word_list_destroy(words);
  prng_destroy(prng);
}

// Classes whose hash checks are the same must still be told apart, by their
// words. That is too rare to wait for, so every slot is given the check of the
// class looked up.
static void test_big_wmp_equal_hash_checks(const LetterDistribution *ld) {
  XoshiroPRNG *prng = prng_create(23);
  DictionaryWordList *words =
      create_random_words(prng, ld_get_size(ld), BIG_WMP_TEST_EQUAL_HASH_WORDS,
                          BIG_WMP_TEST_EQUAL_HASH_LENGTH);
  ErrorStack *error_stack = error_stack_create();
  BigWMP *big_wmp = make_big_wmp_from_words(words, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  BigWMPTest *test = big_wmp_test_create(big_wmp);
  const BigWMPForLength *for_length =
      &big_wmp->lengths[BIG_WMP_TEST_EQUAL_HASH_LENGTH];
  const size_t slots_bytes = for_length->num_slots * sizeof(BigWMPEntry);
  BigWMPEntry *slots = malloc_or_die(slots_bytes);
  memcpy(slots, for_length->slots, slots_bytes);
  for (uint32_t class_idx = 0; class_idx < for_length->num_slots; class_idx++) {
    if (slots[class_idx].num_words == 0) {
      continue;
    }
    for (uint32_t slot_idx = 0; slot_idx < for_length->num_slots; slot_idx++) {
      for_length->slots[slot_idx].hash_check = slots[class_idx].hash_check;
    }
    assert_same_words_as_list(test, words,
                              for_length->word_letters +
                                  (size_t)slots[class_idx].word_start *
                                      BIG_WMP_TEST_EQUAL_HASH_LENGTH,
                              BIG_WMP_TEST_EQUAL_HASH_LENGTH);
    memcpy(for_length->slots, slots, slots_bytes);
  }
  free(slots);
  big_wmp_test_destroy(test);
  big_wmp_destroy(big_wmp);
  error_stack_destroy(error_stack);
  dictionary_word_list_destroy(words);
  prng_destroy(prng);
}

// The filters must pass a rack whose blanks all have to be the same letter. In
// a list this small they pass few others, which would hide it if they did not.
static void test_big_wmp_repeated_blank_letters(const LetterDistribution *ld) {
  MachineLetter tiles[MAX_KWG_STRING_LENGTH];
  memset(tiles, ld_get_size(ld) - 1, sizeof(tiles));
  DictionaryWordList *words = dictionary_word_list_create();
  for (int length = BIG_WMP_TEST_MAX_REPEATED_BLANKS; length <= BOARD_DIM;
       length++) {
    dictionary_word_list_add_word(words, tiles, length);
  }
  ErrorStack *error_stack = error_stack_create();
  BigWMP *big_wmp = make_big_wmp_from_words(words, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  for (int num_blanks = BIG_WMP_TEST_MIN_REPEATED_BLANKS;
       num_blanks <= BIG_WMP_TEST_MAX_REPEATED_BLANKS; num_blanks++) {
    memset(tiles, BLANK_MACHINE_LETTER, (size_t)num_blanks);
    for (int length = BIG_WMP_TEST_MAX_REPEATED_BLANKS; length <= BOARD_DIM;
         length++) {
      const BigBitRack bit_rack = big_bit_rack_create_from_word(tiles, length);
      assert(big_wmp_may_have_words(big_wmp, &bit_rack, length));
      assert(big_wmp_find_words(big_wmp, &bit_rack, length, NULL, 0) == 1);
    }
  }
  big_wmp_destroy(big_wmp);
  error_stack_destroy(error_stack);
  dictionary_word_list_destroy(words);
}

// A wordmap made from a word graph has the words that are too long for this
// build's board, for builds with a larger one. A word list holds a word of one
// letter more than the board.
static void
test_big_wmp_has_words_longer_than_board(const LetterDistribution *ld) {
  MachineLetter word[MAX_KWG_STRING_LENGTH];
  memset(word, 1, sizeof(word));
  const int word_length = MAX_KWG_STRING_LENGTH;
  if (word_length > BIG_WMP_MAX_WORD_LENGTH) {
    return;
  }
  DictionaryWordList *words = dictionary_word_list_create();
  dictionary_word_list_add_word(words, word, 2);
  dictionary_word_list_add_word(words, word, word_length);
  KWG *kwg = make_kwg_from_words_small(words, KWG_MAKER_OUTPUT_DAWG,
                                       KWG_MAKER_MERGE_EXACT);
  ErrorStack *error_stack = error_stack_create();
  BigWMP *big_wmp = make_big_wmp_from_kwg(kwg, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(big_wmp->complete_length == BIG_WMP_MAX_WORD_LENGTH);
  const BigBitRack bit_rack = big_bit_rack_create_from_word(word, word_length);
  assert(big_wmp_find_words(big_wmp, &bit_rack, word_length, NULL, 0) == 1);
  assert(big_wmp->lengths[2].num_words == 1);
  big_wmp_destroy(big_wmp);
  error_stack_destroy(error_stack);
  kwg_destroy(kwg);
  dictionary_word_list_destroy(words);
}

// Words with a letter that the distribution does not have, as when the wrong
// one is named, or with a blank, make no wordmap.
static void test_big_wmp_other_letters(const LetterDistribution *ld) {
  const MachineLetter other_letters[] = {
      BLANK_MACHINE_LETTER, (MachineLetter)ld_get_size(ld), UINT8_MAX >> 2};
  const int num_other_letters =
      (int)(sizeof(other_letters) / sizeof(other_letters[0]));
  ErrorStack *error_stack = error_stack_create();
  for (int case_idx = 0; case_idx < num_other_letters; case_idx++) {
    DictionaryWordList *words = dictionary_word_list_create();
    const MachineLetter good_word[2] = {1, 2};
    const MachineLetter bad_word[3] = {1, other_letters[case_idx], 1};
    dictionary_word_list_add_word(words, good_word, 2);
    dictionary_word_list_add_word(words, bad_word, 3);
    const BigWMP *big_wmp = make_big_wmp_from_words(words, ld, error_stack);
    assert(!big_wmp);
    assert(error_stack_top(error_stack) == ERROR_STATUS_WMP_DIFFERENT_LETTERS);
    error_stack_reset(error_stack);
    // A word graph has no blanks, as 0 ends a list of its nodes.
    if (other_letters[case_idx] != BLANK_MACHINE_LETTER) {
      KWG *kwg = make_kwg_from_words_small(words, KWG_MAKER_OUTPUT_DAWG,
                                           KWG_MAKER_MERGE_EXACT);
      big_wmp = make_big_wmp_from_kwg(kwg, ld, error_stack);
      assert(!big_wmp);
      assert(error_stack_top(error_stack) ==
             ERROR_STATUS_WMP_DIFFERENT_LETTERS);
      error_stack_reset(error_stack);
      kwg_destroy(kwg);
    }
    dictionary_word_list_destroy(words);
  }
  error_stack_destroy(error_stack);
}

static void test_big_wmp_alphabets(void) {
  ErrorStack *error_stack = error_stack_create();
  LetterDistribution *polish =
      ld_create(DEFAULT_TEST_DATA_PATH, "polish", error_stack);
  assert(error_stack_is_empty(error_stack));
#ifndef MAGPIE_BIG
  assert(ld_get_size(polish) > BIT_RACK_MAX_ALPHABET_SIZE);
#endif
  test_big_wmp_random_words(polish);
  test_big_wmp_equal_hash_checks(polish);
  test_big_wmp_repeated_blank_letters(polish);
  test_big_wmp_has_words_longer_than_board(polish);
  test_big_wmp_other_letters(polish);

  // The largest alphabet, and one letter too many. Only the size, the letters
  // and the name are read.
  LetterDistribution long_alphabet = *polish;
  for (int ml = long_alphabet.size; ml < BIG_WMP_TEST_LONG_ALPHABET; ml++) {
    long_alphabet.ld_ml_to_hl[ml][0] = '\0';
  }
  long_alphabet.size = BIG_WMP_TEST_LONG_ALPHABET;
  test_big_wmp_random_words(&long_alphabet);
  long_alphabet.size++;
  DictionaryWordList *no_words = dictionary_word_list_create();
  const BigWMP *too_many_letters =
      make_big_wmp_from_words(no_words, &long_alphabet, error_stack);
  assert(!too_many_letters);
  assert(error_stack_top(error_stack) == ERROR_STATUS_WMP_TOO_MANY_LETTERS);
  error_stack_reset(error_stack);

  dictionary_word_list_destroy(no_words);
  ld_destroy(polish);
  error_stack_destroy(error_stack);
}

// ----- racks ----------------------------------------------------------------

static void test_big_bit_rack(void) {
  // Every letter alone, at every count, next to full neighbours.
  for (int ml = 0; ml < BIG_BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    BigBitRack bit_rack = big_bit_rack_create_empty();
    for (int other_ml = 0; other_ml < BIG_BIT_RACK_MAX_ALPHABET_SIZE;
         other_ml++) {
      big_bit_rack_set_letter_count(&bit_rack, (MachineLetter)other_ml,
                                    BIG_BIT_RACK_MAX_LETTER_COUNT);
    }
    const BigBitRack full = bit_rack;
    for (int count = BIG_BIT_RACK_MAX_LETTER_COUNT; count > 0; count--) {
      assert(big_bit_rack_get_letter(&bit_rack, (MachineLetter)ml) == count);
      big_bit_rack_take_letter(&bit_rack, (MachineLetter)ml);
    }
    assert(big_bit_rack_get_letter(&bit_rack, (MachineLetter)ml) == 0);
    assert(!big_bit_rack_equals(&bit_rack, &full));
    BigBitRack only_ml = big_bit_rack_create_empty();
    for (int count = 0; count < BIG_BIT_RACK_MAX_LETTER_COUNT; count++) {
      big_bit_rack_add_letter(&only_ml, (MachineLetter)ml);
    }
    const uint64_t sum_of_hashes =
        big_bit_rack_hash(&bit_rack) + big_bit_rack_hash(&only_ml);
    big_bit_rack_add_bit_rack(&bit_rack, &only_ml);
    assert(big_bit_rack_equals(&bit_rack, &full));
    assert(big_bit_rack_hash(&bit_rack) == sum_of_hashes);
  }

  Rack rack;
  rack_set_dist_size_and_reset(&rack, BIG_BIT_RACK_MAX_ALPHABET_SIZE);
  rack_add_letter(&rack, BLANK_MACHINE_LETTER);
  rack_add_letter(&rack, BIG_BIT_RACK_MAX_ALPHABET_SIZE - 1);
  rack_add_letter(&rack, BIG_BIT_RACK_MAX_ALPHABET_SIZE - 1);
  const BigBitRack from_rack = big_bit_rack_create_from_rack(&rack);
  const MachineLetter tiles[3] = {BIG_BIT_RACK_MAX_ALPHABET_SIZE - 1,
                                  BLANK_MACHINE_LETTER,
                                  BIG_BIT_RACK_MAX_ALPHABET_SIZE - 1};
  const BigBitRack from_word = big_bit_rack_create_from_word(tiles, 3);
  assert(big_bit_rack_equals(&from_rack, &from_word));
}

// ----- files ----------------------------------------------------------------

static void write_bytes(const char *filename, const uint8_t *bytes,
                        size_t num_bytes) {
  FILE *stream = fopen_or_die(filename, "wb");
  const size_t num_written = fwrite(bytes, 1, num_bytes, stream);
  assert(num_written == num_bytes);
  fclose_or_die(stream);
}

static void assert_file_refused(const char *filename,
                                const LetterDistribution *ld,
                                const uint8_t *bytes, size_t num_bytes,
                                error_code_t expected) {
  write_bytes(filename, bytes, num_bytes);
  ErrorStack *error_stack = error_stack_create();
  const BigWMP *big_wmp = big_wmp_create_from_file(filename, ld, error_stack);
  assert(!big_wmp);
  assert(error_stack_top(error_stack) == expected);
  error_stack_destroy(error_stack);
}

static void assert_big_wmps_equal(const BigWMP *big_wmp_1,
                                  const BigWMP *big_wmp_2) {
  assert(big_wmp_1->num_letters == big_wmp_2->num_letters);
  assert(big_wmp_1->kwg_hash == big_wmp_2->kwg_hash);
  assert(big_wmp_1->letters_fingerprint == big_wmp_2->letters_fingerprint);
  assert(big_wmp_1->complete_length == big_wmp_2->complete_length);
  assert(memcmp(big_wmp_1->letter_hashes, big_wmp_2->letter_hashes,
                sizeof(big_wmp_1->letter_hashes)) == 0);
  for (int length = 0; length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
    const BigWMPForLength *length_1 = &big_wmp_1->lengths[length];
    const BigWMPForLength *length_2 = &big_wmp_2->lengths[length];
    assert(length_1->num_words == length_2->num_words);
    assert(length_1->num_classes == length_2->num_classes);
    assert(length_1->num_slots == length_2->num_slots);
    assert(length_1->num_word_filter_words == length_2->num_word_filter_words);
    assert(length_1->num_one_blank_filter_words ==
           length_2->num_one_blank_filter_words);
    if (length_1->num_words == 0) {
      continue;
    }
    assert(memcmp(length_1->slots, length_2->slots,
                  length_1->num_slots * sizeof(BigWMPEntry)) == 0);
    assert(memcmp(length_1->word_letters, length_2->word_letters,
                  (size_t)length_1->num_words * (size_t)length) == 0);
    assert(memcmp(length_1->word_filter, length_2->word_filter,
                  length_1->num_word_filter_words * sizeof(uint64_t)) == 0);
    assert(memcmp(length_1->one_blank_filter, length_2->one_blank_filter,
                  length_1->num_one_blank_filter_words * sizeof(uint64_t)) ==
           0);
    assert(memcmp(length_1->max_letter_counts, length_2->max_letter_counts,
                  sizeof(length_1->max_letter_counts)) == 0);
    assert(length_1->num_letter_rows == length_2->num_letter_rows);
    const size_t num_row_words = (length_1->num_words + 63) / 64;
    assert(memcmp(length_1->letter_rows, length_2->letter_rows,
                  length_1->num_letter_rows * num_row_words *
                      sizeof(uint64_t)) == 0);
    assert(memcmp(length_1->class_starts, length_2->class_starts,
                  num_row_words * sizeof(uint64_t)) == 0);
  }
}

// Distributions of the same letters can share a file, and others can't, even
// those with as many letters.
static void test_big_wmp_letters_fingerprint(void) {
  // The first three have the letters A to Z. Catalan has as many, not all the
  // same.
  static const char *const names[BIG_WMP_TEST_NUM_NAMES] = {
      "english", "english_super", "french", "catalan", "polish"};
  uint64_t fingerprints[BIG_WMP_TEST_NUM_NAMES];
  ErrorStack *error_stack = error_stack_create();
  for (int name_idx = 0; name_idx < BIG_WMP_TEST_NUM_NAMES; name_idx++) {
    LetterDistribution *ld =
        ld_create(DEFAULT_TEST_DATA_PATH, names[name_idx], error_stack);
    assert(error_stack_is_empty(error_stack));
    fingerprints[name_idx] = big_wmp_get_letters_fingerprint(ld);
    ld_destroy(ld);
    for (int other_idx = 0; other_idx < name_idx; other_idx++) {
      assert((fingerprints[name_idx] == fingerprints[other_idx]) ==
             (name_idx < BIG_WMP_TEST_SAME_LETTERS_NAMES));
    }
  }
  error_stack_destroy(error_stack);
}

static void test_big_wmp_files(void) {
  ErrorStack *error_stack = error_stack_create();
  LetterDistribution *ld =
      ld_create(DEFAULT_TEST_DATA_PATH, "polish", error_stack);
  XoshiroPRNG *prng = prng_create(5);
  DictionaryWordList *words =
      create_random_words(prng, ld_get_size(ld), BIG_WMP_TEST_FILE_WORDS,
                          BIG_WMP_TEST_FILE_MAX_LENGTH);
  BigWMP *big_wmp = make_big_wmp_from_words(words, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  big_wmp->kwg_hash = UINT64_C(0x0123456789ABCDEF);

  char *dir = test_platform_make_temporary_directory("magpie_big_wmp_");
  char *filename = get_formatted_string("%s/words.bwmp", dir);
  big_wmp_write(big_wmp, filename, error_stack);
  assert(error_stack_is_empty(error_stack));
  BigWMP *loaded = big_wmp_create_from_file(filename, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert_big_wmps_equal(big_wmp, loaded);
  big_wmp_destroy(loaded);

  FILE *stream = fopen_or_die(filename, "rb");
  int64_t file_bytes = 0;
  const bool has_size = cfile_stream_size(stream, &file_bytes);
  assert(has_size);
  const size_t num_bytes = (size_t)file_bytes;
  // Room for a byte too many.
  uint8_t *good = calloc_or_die(num_bytes + 1, 1);
  const size_t num_read = fread(good, 1, num_bytes + 1, stream);
  assert(num_read == num_bytes);
  fclose_or_die(stream);
  uint8_t *bad = malloc_or_die(num_bytes + 1);

  // Cut short anywhere, or too long
  for (size_t size = 0; size < num_bytes; size += 1 + size / 16) {
    assert_file_refused(filename, ld, good, size, ERROR_STATUS_RW_READ_ERROR);
  }
  assert_file_refused(filename, ld, good, num_bytes - 1,
                      ERROR_STATUS_RW_READ_ERROR);
  assert_file_refused(filename, ld, good, num_bytes + 1,
                      ERROR_STATUS_RW_READ_ERROR);
  // Another kind of file, or version
  memcpy(bad, good, num_bytes);
  bad[0]++;
  assert_file_refused(filename, ld, bad, num_bytes, ERROR_STATUS_RW_READ_ERROR);
  memcpy(bad, good, num_bytes);
  bad[BIG_WMP_FILE_VERSION_OFFSET]++;
  assert_file_refused(filename, ld, bad, num_bytes,
                      ERROR_STATUS_WMP_UNSUPPORTED_VERSION);
  // Another number of letters, or other letters
  static const int letters_offsets[2] = {BIG_WMP_FILE_NUM_LETTERS_OFFSET,
                                         BIG_WMP_FILE_LETTERS_OFFSET};
  for (int case_idx = 0; case_idx < 2; case_idx++) {
    memcpy(bad, good, num_bytes);
    bad[letters_offsets[case_idx]]++;
    assert_file_refused(filename, ld, bad, num_bytes,
                        ERROR_STATUS_WMP_DIFFERENT_LETTERS);
  }
  // Made with a smaller board, with a larger one, and with an impossible one
  memcpy(bad, good, num_bytes);
  bad[BIG_WMP_FILE_COMPLETE_LENGTH_OFFSET] = BOARD_DIM - 1;
  assert_file_refused(filename, ld, bad, num_bytes,
                      ERROR_STATUS_WMP_INCOMPATIBLE_BOARD_DIM);
  bad[BIG_WMP_FILE_COMPLETE_LENGTH_OFFSET] = BIG_WMP_MAX_WORD_LENGTH;
  write_bytes(filename, bad, num_bytes);
  loaded = big_wmp_create_from_file(filename, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(loaded->complete_length == BIG_WMP_MAX_WORD_LENGTH);
  big_wmp_destroy(loaded);
  bad[BIG_WMP_FILE_COMPLETE_LENGTH_OFFSET] = BIG_WMP_MAX_WORD_LENGTH + 1;
  assert_file_refused(filename, ld, bad, num_bytes, ERROR_STATUS_RW_READ_ERROR);
  // A letter that the alphabet does not have, in the last word
  memcpy(bad, good, num_bytes);
  size_t last_letter_offset = num_bytes - 1;
  for (int length = BIG_WMP_MAX_WORD_LENGTH;
       length > BIG_WMP_TEST_FILE_MAX_LENGTH; length--) {
    // An empty length's counts
    last_letter_offset -= 5 * sizeof(uint32_t);
  }
  bad[last_letter_offset] = (uint8_t)ld_get_size(ld);
  assert_file_refused(filename, ld, bad, num_bytes, ERROR_STATUS_RW_READ_ERROR);
  // A blank there
  bad[last_letter_offset] = BLANK_MACHINE_LETTER;
  assert_file_refused(filename, ld, bad, num_bytes, ERROR_STATUS_RW_READ_ERROR);
  memcpy(bad, good, num_bytes);
  bad[BIG_WMP_FILE_MAX_WORD_LENGTH_OFFSET]++;
  assert_file_refused(filename, ld, bad, num_bytes, ERROR_STATUS_RW_READ_ERROR);
  // Each count of a length wrong, by a little and by a lot
  for (int count_idx = 0; count_idx < 5; count_idx++) {
    for (int byte_idx = 0; byte_idx < 4; byte_idx += 3) {
      memcpy(bad, good, num_bytes);
      bad[BIG_WMP_FILE_LENGTH_2_OFFSET + 4 * count_idx + byte_idx]++;
      assert_file_refused(filename, ld, bad, num_bytes,
                          ERROR_STATUS_RW_READ_ERROR);
    }
  }
  // A full slot whose words are past the last one
  int slot_idx = 0;
  while (big_wmp->lengths[2].slots[slot_idx].num_words == 0) {
    slot_idx++;
  }
  memcpy(bad, good, num_bytes);
  bad[BIG_WMP_FILE_LENGTH_2_SLOTS_OFFSET + slot_idx * (int)sizeof(BigWMPEntry) +
      (int)offsetof(BigWMPEntry, word_start) + 2]++;
  assert_file_refused(filename, ld, bad, num_bytes, ERROR_STATUS_RW_READ_ERROR);

#ifndef MAGPIE_BIG
  // A WMP's loader refuses it too.
  write_bytes(filename, good, num_bytes);
  WMP wmp = {0};
  wmp_load_from_filename(&wmp, "words", filename, error_stack);
  assert(!error_stack_is_empty(error_stack));
  free(wmp.name);
  error_stack_reset(error_stack);
#endif

  // Nowhere to write
  char *no_dir = get_formatted_string("%s/none/words.bwmp", dir);
  big_wmp_write(big_wmp, no_dir, error_stack);
  assert(!error_stack_is_empty(error_stack));

  free(no_dir);
  free(bad);
  free(good);
  test_platform_remove_directory_tree(dir);
  free(filename);
  free(dir);
  big_wmp_destroy(big_wmp);
  dictionary_word_list_destroy(words);
  prng_destroy(prng);
  ld_destroy(ld);
  error_stack_destroy(error_stack);
}

void test_big_wmp(void) {
  test_big_bit_rack();
  test_big_wmp_alphabets();
  test_big_wmp_letters_fingerprint();
  test_big_wmp_files();
#ifndef MAGPIE_BIG
  test_big_wmp_matches_wmp();
#endif
}

// ----- benchmark ------------------------------------------------------------

enum {
  BIG_WMP_BENCH_RACKS = 4000,
  BIG_WMP_BENCH_MAX_BLANKS = 4,
  BIG_WMP_BENCH_WMP_MAX_BLANKS = 2,
  BIG_WMP_BENCH_MAX_PLAYTHROUGH = 5,
  BIG_WMP_BENCH_PASSES = 5,
  BIG_WMP_BENCH_MAX_QUERIES = BIG_WMP_BENCH_RACKS * (1 << RACK_SIZE),
};

typedef struct BigWMPBenchQuery {
  MachineLetter tiles[RACK_SIZE + BIG_WMP_BENCH_MAX_PLAYTHROUGH];
  int length;
} BigWMPBenchQuery;

// The lookups of racks with num_blanks blanks: each rack's subracks that keep
// the blanks, with the letters of part of a word to play through.
static int create_bench_queries(const DictionaryWordList *words,
                                const LetterDistribution *ld, int num_blanks,
                                int num_racks, XoshiroPRNG *prng,
                                BigWMPBenchQuery *queries) {
  MachineLetter tile_bag[MAX_ALPHABET_SIZE * UINT8_MAX];
  int num_tiles = 0;
  for (int ml = 1; ml < ld_get_size(ld); ml++) {
    for (int tile_idx = 0; tile_idx < ld_get_dist(ld, (MachineLetter)ml);
         tile_idx++) {
      tile_bag[num_tiles++] = (MachineLetter)ml;
    }
  }
  int num_queries = 0;
  const int num_letters = RACK_SIZE - num_blanks;
  for (int rack_idx = 0; rack_idx < num_racks; rack_idx++) {
    for (int tile_idx = 0; tile_idx < num_letters; tile_idx++) {
      const int swap_idx =
          tile_idx +
          (int)prng_get_random_number(prng, (uint64_t)(num_tiles - tile_idx));
      const MachineLetter swapped = tile_bag[tile_idx];
      tile_bag[tile_idx] = tile_bag[swap_idx];
      tile_bag[swap_idx] = swapped;
    }
    const DictionaryWord *word = dictionary_word_list_get_word(
        words, (int)prng_get_random_number(
                   prng, (uint64_t)dictionary_word_list_get_count(words)));
    int num_playthrough =
        (int)prng_get_random_number(prng, BIG_WMP_BENCH_MAX_PLAYTHROUGH + 1);
    if (num_playthrough > dictionary_word_get_length(word)) {
      num_playthrough = dictionary_word_get_length(word);
    }
    for (int subset = 0; subset < (1 << num_letters); subset++) {
      BigWMPBenchQuery *query = &queries[num_queries];
      memset(query, 0, sizeof(*query));
      query->length = num_blanks;
      memcpy(query->tiles + num_blanks, dictionary_word_get_word(word),
             (size_t)num_playthrough);
      query->length += num_playthrough;
      for (int tile_idx = 0; tile_idx < num_letters; tile_idx++) {
        if ((subset >> tile_idx) & 1) {
          query->tiles[query->length++] = tile_bag[tile_idx];
        }
      }
      if (query->length >= 2) {
        num_queries++;
      }
    }
  }
  return num_queries;
}

static void bench_lookups(const BigWMP *big_wmp, const WMP *wmp,
                          const DictionaryWordList *words,
                          const LetterDistribution *ld) {
  XoshiroPRNG *prng = prng_create(11);
  BigWMPBenchQuery *queries =
      malloc_or_die(BIG_WMP_BENCH_MAX_QUERIES * sizeof(BigWMPBenchQuery));
  BigBitRack *big_bit_racks =
      malloc_or_die(BIG_WMP_BENCH_MAX_QUERIES * sizeof(BigBitRack));
  BitRack *bit_racks =
      malloc_or_die(BIG_WMP_BENCH_MAX_QUERIES * sizeof(BitRack));
  BigWMPWords *classes =
      malloc_or_die(BIG_WMP_TEST_MAX_CLASSES * sizeof(BigWMPWords));
  MachineLetter *buffer =
      malloc_or_die((size_t)BIG_WMP_TEST_MAX_WORDS * BIG_WMP_MAX_WORD_LENGTH);
  for (int num_blanks = 0; num_blanks <= BIG_WMP_BENCH_MAX_BLANKS;
       num_blanks++) {
    const int num_racks = BIG_WMP_BENCH_RACKS >> num_blanks;
    const int num_queries =
        create_bench_queries(words, ld, num_blanks, num_racks, prng, queries);
    for (int query_idx = 0; query_idx < num_queries; query_idx++) {
      const BigWMPBenchQuery *query = &queries[query_idx];
      big_bit_racks[query_idx] =
          big_bit_rack_create_from_word(query->tiles, query->length);
      bit_racks[query_idx] = bit_rack_create_empty();
      for (int tile_idx = 0; wmp && tile_idx < query->length; tile_idx++) {
        bit_rack_add_letter(&bit_racks[query_idx], query->tiles[tile_idx]);
      }
    }
    const bool use_wmp = wmp && num_blanks <= BIG_WMP_BENCH_WMP_MAX_BLANKS;
    double seconds[3] = {1e9, 1e9, 1e9};
    int64_t num_words[2] = {0};
    int num_passed = 0;
    int num_with_words = 0;
    for (int pass_idx = 0; pass_idx < BIG_WMP_BENCH_PASSES; pass_idx++) {
      Timer timer;
      num_words[0] = 0;
      num_words[1] = 0;
      num_passed = 0;
      num_with_words = 0;
      ctimer_start(&timer);
      for (int query_idx = 0; query_idx < num_queries; query_idx++) {
        const int num_classes = big_wmp_find_words(
            big_wmp, &big_bit_racks[query_idx], queries[query_idx].length,
            classes, BIG_WMP_TEST_MAX_CLASSES);
        for (int class_idx = 0; class_idx < num_classes; class_idx++) {
          num_words[0] += classes[class_idx].num_words;
        }
        num_with_words += num_classes > 0;
      }
      double elapsed = ctimer_elapsed_seconds(&timer);
      seconds[0] = elapsed < seconds[0] ? elapsed : seconds[0];
      ctimer_start(&timer);
      for (int query_idx = 0; query_idx < num_queries; query_idx++) {
        num_passed += big_wmp_may_have_words(big_wmp, &big_bit_racks[query_idx],
                                             queries[query_idx].length);
      }
      elapsed = ctimer_elapsed_seconds(&timer);
      seconds[1] = elapsed < seconds[1] ? elapsed : seconds[1];
      if (use_wmp) {
        ctimer_start(&timer);
        for (int query_idx = 0; query_idx < num_queries; query_idx++) {
#ifndef MAGPIE_BIG
          num_words[1] +=
              wmp_write_words_to_buffer(wmp, &bit_racks[query_idx],
                                        queries[query_idx].length, buffer) /
              queries[query_idx].length;
#endif
        }
        elapsed = ctimer_elapsed_seconds(&timer);
        seconds[2] = elapsed < seconds[2] ? elapsed : seconds[2];
        assert(num_words[0] == num_words[1]);
      }
    }
    const double ns_per_query = 1e9 / num_queries;
    printf("%d blanks: %d lookups, %.1f%% with words, %.1f%% pass the filters; "
           "find %.1f ns, filters alone %.1f ns",
           num_blanks, num_queries, 100.0 * num_with_words / num_queries,
           100.0 * num_passed / num_queries, seconds[0] * ns_per_query,
           seconds[1] * ns_per_query);
    if (use_wmp) {
      printf(", WMP %.1f ns", seconds[2] * ns_per_query);
    }
    printf("\n");
  }
  free(buffer);
  free(classes);
  free(bit_racks);
  free(big_bit_racks);
  free(queries);
  prng_destroy(prng);
}

void test_big_wmp_bench(const char *spec) {
  ErrorStack *error_stack = error_stack_create();
  char *set_command = get_formatted_string("set -lex %s -wmp false", spec);
  Config *config = config_create_or_die(set_command);
  free(set_command);
  const LetterDistribution *ld = config_get_ld(config);
  Game *game = config_game_create(config);
  const KWG *kwg = player_get_kwg(game_get_player(game, 0));
  Timer timer;
  ctimer_start(&timer);
  BigWMP *made = make_big_wmp_from_kwg(kwg, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  printf("%s: %" PRIu64 " bytes in memory, made in %.2f s", spec,
         big_wmp_get_memory_bytes(made), ctimer_elapsed_seconds(&timer));
  char *dir = test_platform_make_temporary_directory("magpie_big_wmp_");
  char *filename = get_formatted_string("%s/bench.bwmp", dir);
  big_wmp_write(made, filename, error_stack);
  assert(error_stack_is_empty(error_stack));
  big_wmp_destroy(made);
  ctimer_start(&timer);
  BigWMP *big_wmp = big_wmp_create_from_file(filename, ld, error_stack);
  assert(error_stack_is_empty(error_stack));
  printf(", loaded in %.3f s\n", ctimer_elapsed_seconds(&timer));
  test_platform_remove_directory_tree(dir);
  free(filename);
  free(dir);

  WMP *wmp = NULL;
#ifndef MAGPIE_BIG
  if (bit_rack_is_compatible_with_ld(ld)) {
    wmp = make_wmp_from_kwg(kwg, ld, 0);
  }
#endif
  DictionaryWordList *words = dictionary_word_list_create();
  kwg_write_words(kwg, kwg_get_dawg_root_node_index(kwg), words, NULL);
  bench_lookups(big_wmp, wmp, words, ld);
  dictionary_word_list_destroy(words);
  wmp_destroy(wmp);
  big_wmp_destroy(big_wmp);
  game_destroy(game);
  config_destroy(config);
  error_stack_destroy(error_stack);
}
