#ifndef BIG_BIT_RACK_H
#define BIG_BIT_RACK_H

#include "../def/big_wmp_defs.h"
#include "../def/board_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "letter_distribution.h"
#include "rack.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

// A multiset of tiles, as a BitRack is, for the alphabets, boards and racks
// that a BitRack's 128 bits are too few for.
typedef struct BigBitRack {
  uint64_t words[BIG_BIT_RACK_WORDS];
} BigBitRack;

static_assert(BOARD_DIM <= BIG_BIT_RACK_MAX_LETTER_COUNT,
              "a BigBitRack counts any letter of a lane");
static_assert(RACK_SIZE <= BIG_BIT_RACK_MAX_LETTER_COUNT,
              "a BigBitRack counts any letter of a rack");

static inline bool
big_bit_rack_is_compatible_with_ld(const LetterDistribution *ld) {
  return ld_get_size(ld) <= BIG_BIT_RACK_MAX_ALPHABET_SIZE;
}

static inline BigBitRack big_bit_rack_create_empty(void) {
  return (BigBitRack){{0}};
}

static inline int big_bit_rack_get_shift(MachineLetter ml) {
  return BIG_BIT_RACK_BITS_PER_LETTER * (ml % BIG_BIT_RACK_LETTERS_PER_WORD);
}

static inline int big_bit_rack_get_letter(const BigBitRack *bit_rack,
                                          MachineLetter ml) {
  return (int)((bit_rack->words[ml / BIG_BIT_RACK_LETTERS_PER_WORD] >>
                big_bit_rack_get_shift(ml)) &
               BIG_BIT_RACK_MAX_LETTER_COUNT);
}

static inline void big_bit_rack_add_letter(BigBitRack *bit_rack,
                                           MachineLetter ml) {
  bit_rack->words[ml / BIG_BIT_RACK_LETTERS_PER_WORD] +=
      UINT64_C(1) << big_bit_rack_get_shift(ml);
}

static inline void big_bit_rack_take_letter(BigBitRack *bit_rack,
                                            MachineLetter ml) {
  bit_rack->words[ml / BIG_BIT_RACK_LETTERS_PER_WORD] -=
      UINT64_C(1) << big_bit_rack_get_shift(ml);
}

static inline void big_bit_rack_set_letter_count(BigBitRack *bit_rack,
                                                 MachineLetter ml, int count) {
  uint64_t *word = &bit_rack->words[ml / BIG_BIT_RACK_LETTERS_PER_WORD];
  const int shift = big_bit_rack_get_shift(ml);
  *word &= ~((uint64_t)BIG_BIT_RACK_MAX_LETTER_COUNT << shift);
  *word |= (uint64_t)count << shift;
}

static inline void big_bit_rack_add_bit_rack(BigBitRack *bit_rack,
                                             const BigBitRack *other) {
  for (int word_idx = 0; word_idx < BIG_BIT_RACK_WORDS; word_idx++) {
    bit_rack->words[word_idx] += other->words[word_idx];
  }
}

static inline bool big_bit_rack_equals(const BigBitRack *bit_rack_1,
                                       const BigBitRack *bit_rack_2) {
  uint64_t difference = 0;
  for (int word_idx = 0; word_idx < BIG_BIT_RACK_WORDS; word_idx++) {
    difference |= bit_rack_1->words[word_idx] ^ bit_rack_2->words[word_idx];
  }
  return difference == 0;
}

// The tiles of a word whose letters are not designated blanks.
static inline BigBitRack
big_bit_rack_create_from_word(const MachineLetter *word, int word_length) {
  BigBitRack bit_rack = big_bit_rack_create_empty();
  for (int letter_idx = 0; letter_idx < word_length; letter_idx++) {
    big_bit_rack_add_letter(&bit_rack, word[letter_idx]);
  }
  return bit_rack;
}

static inline BigBitRack big_bit_rack_create_from_rack(const Rack *rack) {
  const int dist_size = rack_get_dist_size(rack);
  assert(dist_size <= BIG_BIT_RACK_MAX_ALPHABET_SIZE);
  BigBitRack bit_rack = big_bit_rack_create_empty();
  for (int ml = 0; ml < dist_size; ml++) {
    big_bit_rack_set_letter_count(&bit_rack, (MachineLetter)ml,
                                  rack_get_letter(rack, (MachineLetter)ml));
  }
  return bit_rack;
}

// Linear: a rack's hash is the sum of its tiles' hashes, so the hash of a rack
// with a tile more is one addition away.
static inline uint64_t big_bit_rack_hash(const BigBitRack *bit_rack) {
  return bit_rack->words[0] * BIG_BIT_RACK_HASH_MULTIPLIER_0 +
         bit_rack->words[1] * BIG_BIT_RACK_HASH_MULTIPLIER_1 +
         bit_rack->words[2] * BIG_BIT_RACK_HASH_MULTIPLIER_2 +
         bit_rack->words[3] * BIG_BIT_RACK_HASH_MULTIPLIER_3;
}

#endif
