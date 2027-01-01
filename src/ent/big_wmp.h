#ifndef BIG_WMP_H
#define BIG_WMP_H

#include "../def/big_wmp_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../util/io_util.h"
#include "big_bit_rack.h"
#include "letter_distribution.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Finds the words that a multiset of tiles spells, as a WMP does, for alphabets
// of up to 48 letters, words of up to 21 letters and any number of blanks.
//
// A WMP keeps an entry for every rack with one or two blanks that spells a
// word. For Polish those are 96% of 2.5 GB. A BigWMP keeps only the words,
// grouped into classes of anagrams, and tries each letter for a blank. Two
// filters make most of the wrong ones cheap: one of the classes, and one of the
// classes with any one tile replaced by a blank. A filter may pass a rack that
// spells nothing, but never stops one that spells a word, and what passes is
// checked against the words themselves, so lookups are exact.
//
// Trying letters takes too long for three blanks or more. Those words are found
// the other way around, by the letters they must have: a row of bits for each
// letter and count says which words have at least that many of it, and the
// words in the rows of all the rack's letters are the ones that it spells.

// A slot of the open-addressed table of a length's classes.
typedef struct BigWMPEntry {
  // Half of the mixed hash. The other half chooses the slot.
  uint32_t hash_check;
  // The first of the class's words, which are consecutive.
  uint32_t word_start;
  // 0 if the slot is empty.
  uint32_t num_words;
} BigWMPEntry;

typedef struct BigWMPForLength {
  uint32_t num_words;
  uint32_t num_classes;
  uint32_t num_slots;
  uint32_t num_word_filter_words;
  uint32_t num_one_blank_filter_words;
  BigWMPEntry *slots;
  MachineLetter *word_letters;
  uint64_t *word_filter;
  uint64_t *one_blank_filter;
  // The most of each letter that a word has, and the rows before that letter's
  // first, which is of the words with at least one of it.
  uint8_t max_letter_counts[BIG_BIT_RACK_MAX_ALPHABET_SIZE];
  uint32_t first_letter_rows[BIG_BIT_RACK_MAX_ALPHABET_SIZE];
  uint32_t num_letter_rows;
  // Rows of a bit for each word, and one of the words that start a class.
  uint64_t *letter_rows;
  uint64_t *class_starts;
} BigWMPForLength;

typedef struct BigWMP {
  int num_letters;
  // big_wmp_get_letters_fingerprint of the letter distribution.
  uint64_t letters_fingerprint;
  // It has all of the lexicon's words of up to this length. One made from a
  // word graph has them all, and one made from a list of words, which can't
  // hold longer words than the board, those of up to BOARD_DIM letters.
  int complete_length;
  // The hash of the word graph the words came from, or 0.
  uint64_t kwg_hash;
  // One tile of each letter, and what it adds to big_bit_rack_hash.
  BigBitRack letter_bit_racks[BIG_BIT_RACK_MAX_ALPHABET_SIZE];
  uint64_t letter_hashes[BIG_BIT_RACK_MAX_ALPHABET_SIZE];
  BigWMPForLength lengths[BIG_WMP_MAX_WORD_LENGTH + 1];
} BigWMP;

// Words that are anagrams of each other: num_words words of the length looked
// up, one after another.
typedef struct BigWMPWords {
  const MachineLetter *letters;
  int num_words;
} BigWMPWords;

enum {
  BIG_WMP_FILTER_WORD_BITS = 64,
  // The bits of a hash that are scaled to an index, and those of the fraction
  // below it. A count of up to 2^BIG_WMP_HASH_SHIFT can't overflow the product.
  BIG_WMP_HASH_SHIFT = 24,
  BIG_WMP_INDEX_SHIFT = 64 - BIG_WMP_HASH_SHIFT,
  BIG_WMP_FILTER_BIT_INDEX_BITS = 6,
  BIG_WMP_FILTER_FIRST_SHIFT =
      BIG_WMP_INDEX_SHIFT - BIG_WMP_FILTER_BIT_INDEX_BITS,
  BIG_WMP_FILTER_SECOND_SHIFT =
      BIG_WMP_FILTER_FIRST_SHIFT - BIG_WMP_FILTER_BIT_INDEX_BITS,
};

// ----- hashing --------------------------------------------------------------

// big_bit_rack_hash is linear, so its low bits depend on few letters. An index
// and the bits of a filter word come from its high bits, which depend on all of
// them: scaling them by the count gives the index in the high part of the
// product, and a fraction, whose highest bits are the next best mixed, in the
// low part.

static inline uint64_t big_wmp_scale_hash(uint64_t hash, uint32_t count) {
  return (hash >> BIG_WMP_HASH_SHIFT) * count;
}

// An index below `count`.
static inline uint32_t big_wmp_get_index(uint64_t hash, uint32_t count) {
  return (uint32_t)(big_wmp_scale_hash(hash, count) >> BIG_WMP_INDEX_SHIFT);
}

static inline uint32_t big_wmp_get_hash_check(uint64_t hash) {
  return (uint32_t)(hash ^ (hash >> 32));
}

static inline uint64_t big_wmp_get_filter_bits(uint64_t scaled_hash) {
  return (UINT64_C(1) << ((scaled_hash >> BIG_WMP_FILTER_FIRST_SHIFT) &
                          (BIG_WMP_FILTER_WORD_BITS - 1))) |
         (UINT64_C(1) << ((scaled_hash >> BIG_WMP_FILTER_SECOND_SHIFT) &
                          (BIG_WMP_FILTER_WORD_BITS - 1)));
}

static inline void
big_wmp_filter_add(uint64_t *filter, uint32_t num_filter_words, uint64_t hash) {
  const uint64_t scaled_hash = big_wmp_scale_hash(hash, num_filter_words);
  filter[scaled_hash >> BIG_WMP_INDEX_SHIFT] |=
      big_wmp_get_filter_bits(scaled_hash);
}

static inline bool big_wmp_filter_may_contain(const uint64_t *filter,
                                              uint32_t num_filter_words,
                                              uint64_t hash) {
  const uint64_t scaled_hash = big_wmp_scale_hash(hash, num_filter_words);
  const uint64_t bits = big_wmp_get_filter_bits(scaled_hash);
  return (filter[scaled_hash >> BIG_WMP_INDEX_SHIFT] & bits) == bits;
}

// The letters from first_ml for which the filter may contain the hash with one
// of them added, as a set with a bit for each. Without a branch on each letter,
// as which of them pass can't be predicted.
static inline uint64_t big_wmp_filter_get_letters(const BigWMP *big_wmp,
                                                  const uint64_t *filter,
                                                  uint32_t num_filter_words,
                                                  uint64_t hash, int first_ml) {
  uint64_t letters = 0;
  for (int ml = first_ml; ml < big_wmp->num_letters; ml++) {
    letters |= (uint64_t)big_wmp_filter_may_contain(
                   filter, num_filter_words, hash + big_wmp->letter_hashes[ml])
               << ml;
  }
  return letters;
}

// ----- parts of the lookups below ----------------------------------------

static inline uint32_t big_wmp_get_next_slot(const BigWMPForLength *for_length,
                                             uint32_t slot_idx) {
  return slot_idx + 1 == for_length->num_slots ? 0 : slot_idx + 1;
}

static inline const MachineLetter *
big_wmp_get_word(const BigWMPForLength *for_length, int word_length,
                 uint32_t word_idx) {
  return &for_length->word_letters[(size_t)word_idx * (size_t)word_length];
}

static inline bool big_wmp_may_be_class(const BigWMPForLength *for_length,
                                        uint64_t hash) {
  return big_wmp_filter_may_contain(for_length->word_filter,
                                    for_length->num_word_filter_words, hash);
}

// Whether a rack with one blank may spell a word, by its hash.
static inline bool
big_wmp_may_be_one_blank_class(const BigWMPForLength *for_length,
                               uint64_t hash) {
  return big_wmp_filter_may_contain(for_length->one_blank_filter,
                                    for_length->num_one_blank_filter_words,
                                    hash);
}

// Whether the word is made of exactly these tiles, none of them blank.
static inline bool big_wmp_word_has_tiles(const BigWMP *big_wmp,
                                          const MachineLetter *word,
                                          int word_length,
                                          const BigBitRack *bit_rack) {
  BigBitRack word_bit_rack = big_wmp->letter_bit_racks[word[0]];
  for (int letter_idx = 1; letter_idx < word_length; letter_idx++) {
    big_bit_rack_add_bit_rack(&word_bit_rack,
                              &big_wmp->letter_bit_racks[word[letter_idx]]);
  }
  return big_bit_rack_equals(&word_bit_rack, bit_rack);
}

// The entry of the class of exactly these tiles, none of them blank, or NULL.
// Worth calling only for a hash that big_wmp_may_be_class passes.
static inline const BigWMPEntry *
big_wmp_get_entry(const BigWMP *big_wmp, const BigWMPForLength *for_length,
                  int word_length, const BigBitRack *bit_rack, uint64_t hash) {
  const uint32_t hash_check = big_wmp_get_hash_check(hash);
  uint32_t slot_idx = big_wmp_get_index(hash, for_length->num_slots);
  while (for_length->slots[slot_idx].num_words != 0) {
    const BigWMPEntry *entry = &for_length->slots[slot_idx];
    if (entry->hash_check == hash_check &&
        big_wmp_word_has_tiles(
            big_wmp,
            big_wmp_get_word(for_length, word_length, entry->word_start),
            word_length, bit_rack)) {
      return entry;
    }
    slot_idx = big_wmp_get_next_slot(for_length, slot_idx);
  }
  return NULL;
}

static inline const BigWMPForLength *
big_wmp_get_for_length(const BigWMP *big_wmp, int word_length) {
  if (word_length < 1 || word_length > BIG_WMP_MAX_WORD_LENGTH ||
      big_wmp->lengths[word_length].num_words == 0) {
    return NULL;
  }
  return &big_wmp->lengths[word_length];
}

// ----- interface ----------------------------------------------------------

// A hash of which letter each machine letter is. Distributions that differ only
// in their tiles, such as english and english_super, have the same one, and can
// share a file.
uint64_t big_wmp_get_letters_fingerprint(const LetterDistribution *ld);
// A BigWMP with no words, for big_wmp_maker to fill.
BigWMP *big_wmp_create_empty(int num_letters, uint64_t letters_fingerprint);
void big_wmp_destroy(BigWMP *big_wmp);

// Allocates a length's empty table and filters for its numbers of words,
// classes and letters that a blank can replace, counted for each class.
void big_wmp_allocate_length(BigWMPForLength *for_length, int word_length,
                             uint32_t num_words, uint32_t num_classes,
                             uint32_t num_blankable_letters);
// Adds the class of the word at word_start, whose words word_letters must
// already hold.
void big_wmp_add_class(BigWMP *big_wmp, int word_length, uint32_t word_start,
                       uint32_t num_words);

// Fills a length's letter rows, once all its classes are added.
void big_wmp_add_letter_rows(BigWMP *big_wmp, int word_length);

// The lookups below take a rack of word_length tiles.

// Finds the words that the rack spells, with its blanks as any letters. Writes
// up to `capacity` classes to `classes` and returns how many there are, which
// may be more. No class is found twice.
int big_wmp_find_words(const BigWMP *big_wmp, const BigBitRack *bit_rack,
                       int word_length, BigWMPWords *classes, int capacity);
// Whether the rack may spell a word. False means that it does not. Much faster
// than finding the words.
bool big_wmp_may_have_words(const BigWMP *big_wmp, const BigBitRack *bit_rack,
                            int word_length);
// The letters that a rack of word_length - 1 tiles, none of them blank, needs
// for a word, as a set with a bit for each machine letter.
uint64_t big_wmp_get_completing_letters(const BigWMP *big_wmp,
                                        const BigBitRack *bit_rack,
                                        int word_length);

uint64_t big_wmp_get_memory_bytes(const BigWMP *big_wmp);

void big_wmp_write(const BigWMP *big_wmp, const char *filename,
                   ErrorStack *error_stack);
// Returns NULL and pushes an error if the file is not a BigWMP, was made by a
// build with a smaller board, or is for other letters than ld's. With no ld,
// the caller must compare the letters or the word graph's hash itself.
BigWMP *big_wmp_create_from_file(const char *filename,
                                 const LetterDistribution *ld,
                                 ErrorStack *error_stack);

#endif
