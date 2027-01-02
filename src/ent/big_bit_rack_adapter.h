#ifndef BIG_BIT_RACK_ADAPTER_H
#define BIG_BIT_RACK_ADAPTER_H

#include "../def/bit_rack_defs.h"
#include "../def/letter_distribution_defs.h"
#include "big_bit_rack.h"
#include "dictionary_word.h"
#include "letter_distribution.h"
#include "rack.h"
#include <stdbool.h>
#include <stdint.h>

// In a big build a BitRack is a BigBitRack. Included by bit_rack.h, whose own
// type and functions are then left out. Include that, not this.
#ifdef MAGPIE_BIG

typedef BigBitRack BitRack;

static inline bool
bit_rack_is_compatible_with_ld(const LetterDistribution *ld) {
  return big_bit_rack_is_compatible_with_ld(ld);
}

static inline bool bit_rack_type_has_expected_size(void) {
  return sizeof(BitRack) == BIT_RACK_EXPECTED_SIZE_BYTES;
}

static inline BitRack bit_rack_create_empty(void) {
  return big_bit_rack_create_empty();
}

static inline BitRack
bit_rack_create_from_dictionary_word(const DictionaryWord *dictionary_word) {
  return big_bit_rack_create_from_word(
      dictionary_word_get_word(dictionary_word),
      dictionary_word_get_length(dictionary_word));
}

static inline BitRack bit_rack_create_from_rack(const LetterDistribution *ld,
                                                const Rack *rack) {
  (void)ld;
  return big_bit_rack_create_from_rack(rack);
}

static inline MachineLetter bit_rack_get_letter(const BitRack *bit_rack,
                                                MachineLetter ml) {
  return (MachineLetter)big_bit_rack_get_letter(bit_rack, ml);
}

static inline void bit_rack_add_bit_rack(BitRack *bit_rack,
                                         const BitRack *other) {
  big_bit_rack_add_bit_rack(bit_rack, other);
}

static inline bool bit_rack_equals(const BitRack *a, const BitRack *b) {
  return big_bit_rack_equals(a, b);
}

static inline Rack *bit_rack_to_rack(const BitRack *bit_rack) {
  Rack *rack = rack_create(BIT_RACK_MAX_ALPHABET_SIZE);
  for (int ml = 0; ml < BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    rack_add_letters(
        rack, (MachineLetter)ml,
        (int8_t)big_bit_rack_get_letter(bit_rack, (MachineLetter)ml));
  }
  return rack;
}

static inline void bit_rack_set_letter_count(BitRack *bit_rack,
                                             MachineLetter ml, uint8_t count) {
  big_bit_rack_set_letter_count(bit_rack, ml, count);
}

static inline void bit_rack_add_letter(BitRack *bit_rack, MachineLetter ml) {
  big_bit_rack_add_letter(bit_rack, ml);
}

static inline void bit_rack_take_letter(BitRack *bit_rack, MachineLetter ml) {
  big_bit_rack_take_letter(bit_rack, ml);
}

static inline int bit_rack_num_letters(const BitRack *bit_rack) {
  int num_letters = 0;
  for (int ml = 0; ml < BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    num_letters += big_bit_rack_get_letter(bit_rack, (MachineLetter)ml);
  }
  return num_letters;
}

// From the hash's highest bits, the only ones that every letter changes.
// Requires num_buckets to be at most 2^24.
static inline uint32_t bit_rack_get_bucket_index(const BitRack *bit_rack,
                                                 uint32_t num_buckets) {
  const uint64_t hash = big_bit_rack_hash(bit_rack);
  return (uint32_t)(((hash >> 24) * num_buckets) >> 40);
}

#endif // MAGPIE_BIG

#endif
