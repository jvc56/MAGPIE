#include "big_wmp.h"

#include "../compat/cfile.h"
#include "../compat/endian_io.h"
#include "../def/big_wmp_defs.h"
#include "../def/board_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../util/fnv.h"
#include "../util/io_util.h"
#include "big_bit_rack.h"
#include "letter_distribution.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The version, the letters, the longest word there is a table for and the
  // longest that the file's words are complete to.
  BIG_WMP_HEADER_UINT32S = 4,
  // The hashes of the letters and of the word graph.
  BIG_WMP_HEADER_UINT64S = 2,
  // The counts of a BigWMPForLength.
  BIG_WMP_LENGTH_UINT32S = 5,
  BIG_WMP_ENTRY_UINT32S = 3,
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

// Entries are read and written as arrays of uint32_t.
static_assert(sizeof(BigWMPEntry) == BIG_WMP_ENTRY_UINT32S * sizeof(uint32_t),
              "a BigWMPEntry has no padding");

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

// ----- building -------------------------------------------------------------

uint64_t big_wmp_get_letters_fingerprint(const LetterDistribution *ld) {
  uint64_t hash = FNV_64_OFFSET_BASIS;
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    // With the byte that ends each letter, so that no two alphabets run
    // together into the same bytes.
    const char *letter = ld->ld_ml_to_hl[ml];
    const size_t num_bytes = strlen(letter) + 1;
    for (size_t byte_idx = 0; byte_idx < num_bytes; byte_idx++) {
      hash = fnv64a_step(hash, (uint8_t)letter[byte_idx]);
    }
  }
  return hash;
}

BigWMP *big_wmp_create_empty(const LetterDistribution *ld) {
  assert(big_bit_rack_is_compatible_with_ld(ld));
  BigWMP *big_wmp = calloc_or_die(1, sizeof(BigWMP));
  big_wmp->num_letters = ld_get_size(ld);
  big_wmp->letters_fingerprint = big_wmp_get_letters_fingerprint(ld);
  big_wmp->complete_length = BOARD_DIM;
  for (int ml = 0; ml < BIG_BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    BigBitRack one_tile = big_bit_rack_create_empty();
    big_bit_rack_add_letter(&one_tile, (MachineLetter)ml);
    big_wmp->letter_bit_racks[ml] = one_tile;
    big_wmp->letter_hashes[ml] = big_bit_rack_hash(&one_tile);
  }
  return big_wmp;
}

void big_wmp_destroy(BigWMP *big_wmp) {
  if (!big_wmp) {
    return;
  }
  for (int length = 0; length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
    BigWMPForLength *for_length = &big_wmp->lengths[length];
    free(for_length->slots);
    free(for_length->word_letters);
    free(for_length->word_filter);
    free(for_length->one_blank_filter);
    free(for_length->letter_rows);
    free(for_length->class_starts);
  }
  free(big_wmp);
}

static uint32_t big_wmp_get_num_filter_words(uint32_t num_keys,
                                             uint32_t bits_per_key) {
  return (uint32_t)(((uint64_t)num_keys * bits_per_key) /
                    BIG_WMP_FILTER_WORD_BITS) +
         1;
}

// Allocates the arrays that a length's counts call for.
static void big_wmp_allocate_arrays(BigWMPForLength *for_length,
                                    int word_length) {
  for_length->slots = calloc_or_die(for_length->num_slots, sizeof(BigWMPEntry));
  for_length->word_letters =
      malloc_or_die((size_t)for_length->num_words * (size_t)word_length);
  for_length->word_filter =
      calloc_or_die(for_length->num_word_filter_words, sizeof(uint64_t));
  for_length->one_blank_filter =
      calloc_or_die(for_length->num_one_blank_filter_words, sizeof(uint64_t));
}

// Whether hashes can be scaled to indexes of the table and of both filters.
static bool big_wmp_index_count_is_valid(const BigWMPForLength *for_length) {
  const uint32_t counts[3] = {for_length->num_slots,
                              for_length->num_word_filter_words,
                              for_length->num_one_blank_filter_words};
  for (int count_idx = 0; count_idx < 3; count_idx++) {
    if (counts[count_idx] == 0 ||
        counts[count_idx] > (UINT32_C(1) << BIG_WMP_HASH_SHIFT)) {
      return false;
    }
  }
  return true;
}

void big_wmp_allocate_length(BigWMPForLength *for_length, int word_length,
                             uint32_t num_words, uint32_t num_classes,
                             uint32_t num_blankable_letters) {
  if (num_words == 0) {
    return;
  }
  for_length->num_words = num_words;
  for_length->num_classes = num_classes;
  // At least one slot more than the classes, to end the probe of an absent key.
  for_length->num_slots =
      (uint32_t)(((uint64_t)num_classes * 100) / BIG_WMP_MAX_FILL_PERCENT) + 1;
  for_length->num_word_filter_words = big_wmp_get_num_filter_words(
      num_classes, BIG_WMP_WORD_FILTER_BITS_PER_CLASS);
  for_length->num_one_blank_filter_words = big_wmp_get_num_filter_words(
      num_blankable_letters, BIG_WMP_ONE_BLANK_FILTER_BITS_PER_LETTER);
  if (!big_wmp_index_count_is_valid(for_length)) {
    log_fatal("too many words of %d letters for a big wordmap", word_length);
  }
  big_wmp_allocate_arrays(for_length, word_length);
}

static inline uint32_t big_wmp_get_next_slot(const BigWMPForLength *for_length,
                                             uint32_t slot_idx) {
  return slot_idx + 1 == for_length->num_slots ? 0 : slot_idx + 1;
}

static inline const MachineLetter *
big_wmp_get_word(const BigWMPForLength *for_length, int word_length,
                 uint32_t word_idx) {
  return &for_length->word_letters[(size_t)word_idx * (size_t)word_length];
}

void big_wmp_add_class(BigWMP *big_wmp, int word_length, uint32_t word_start,
                       uint32_t num_words) {
  BigWMPForLength *for_length = &big_wmp->lengths[word_length];
  const BigBitRack bit_rack = big_bit_rack_create_from_word(
      big_wmp_get_word(for_length, word_length, word_start), word_length);
  const uint64_t hash = big_bit_rack_hash(&bit_rack);
  uint32_t slot_idx = big_wmp_get_index(hash, for_length->num_slots);
  while (for_length->slots[slot_idx].num_words != 0) {
    slot_idx = big_wmp_get_next_slot(for_length, slot_idx);
  }
  for_length->slots[slot_idx] = (BigWMPEntry){
      .hash_check = big_wmp_get_hash_check(hash),
      .word_start = word_start,
      .num_words = num_words,
  };
  big_wmp_filter_add(for_length->word_filter, for_length->num_word_filter_words,
                     hash);
  for (int ml = 1; ml < big_wmp->num_letters; ml++) {
    if (big_bit_rack_get_letter(&bit_rack, (MachineLetter)ml) > 0) {
      big_wmp_filter_add(for_length->one_blank_filter,
                         for_length->num_one_blank_filter_words,
                         hash - big_wmp->letter_hashes[ml] +
                             big_wmp->letter_hashes[BLANK_MACHINE_LETTER]);
    }
  }
}

// The words of a row, which has a bit for each word of the length.
static inline uint32_t
big_wmp_get_row_words(const BigWMPForLength *for_length) {
  return (for_length->num_words + BIG_WMP_FILTER_WORD_BITS - 1) /
         BIG_WMP_FILTER_WORD_BITS;
}

// The row of the words with at least `count` of ml, which must be no more than
// max_letter_counts has for it.
static inline uint64_t *
big_wmp_get_letter_row(const BigWMPForLength *for_length, int ml, int count) {
  return &for_length->letter_rows[(size_t)(for_length->first_letter_rows[ml] +
                                           (uint32_t)count - 1) *
                                  big_wmp_get_row_words(for_length)];
}

static inline void big_wmp_set_row_bit(uint64_t *row, uint32_t word_idx) {
  row[word_idx / BIG_WMP_FILTER_WORD_BITS] |=
      UINT64_C(1) << (word_idx % BIG_WMP_FILTER_WORD_BITS);
}

void big_wmp_add_letter_rows(BigWMP *big_wmp, int word_length) {
  BigWMPForLength *for_length = &big_wmp->lengths[word_length];
  if (for_length->num_words == 0) {
    return;
  }
  for (uint32_t word_idx = 0; word_idx < for_length->num_words; word_idx++) {
    const MachineLetter *word =
        big_wmp_get_word(for_length, word_length, word_idx);
    uint8_t counts[BIG_BIT_RACK_MAX_ALPHABET_SIZE] = {0};
    for (int letter_idx = 0; letter_idx < word_length; letter_idx++) {
      const MachineLetter ml = word[letter_idx];
      counts[ml]++;
      if (counts[ml] > for_length->max_letter_counts[ml]) {
        for_length->max_letter_counts[ml] = counts[ml];
      }
    }
  }
  for (int ml = 0; ml < big_wmp->num_letters; ml++) {
    for_length->first_letter_rows[ml] = for_length->num_letter_rows;
    for_length->num_letter_rows += for_length->max_letter_counts[ml];
  }
  const size_t num_row_words = big_wmp_get_row_words(for_length);
  for_length->letter_rows = calloc_or_die(
      for_length->num_letter_rows * num_row_words, sizeof(uint64_t));
  for_length->class_starts = calloc_or_die(num_row_words, sizeof(uint64_t));
  for (uint32_t word_idx = 0; word_idx < for_length->num_words; word_idx++) {
    const MachineLetter *word =
        big_wmp_get_word(for_length, word_length, word_idx);
    uint8_t counts[BIG_BIT_RACK_MAX_ALPHABET_SIZE] = {0};
    for (int letter_idx = 0; letter_idx < word_length; letter_idx++) {
      const MachineLetter ml = word[letter_idx];
      counts[ml]++;
      big_wmp_set_row_bit(big_wmp_get_letter_row(for_length, ml, counts[ml]),
                          word_idx);
    }
  }
  for (uint32_t slot_idx = 0; slot_idx < for_length->num_slots; slot_idx++) {
    if (for_length->slots[slot_idx].num_words != 0) {
      big_wmp_set_row_bit(for_length->class_starts,
                          for_length->slots[slot_idx].word_start);
    }
  }
}

// ----- lookups --------------------------------------------------------------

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

static inline int big_wmp_get_lowest_letter(uint64_t letters) {
#if defined(__has_builtin) && __has_builtin(__builtin_ctzll)
  return __builtin_ctzll(letters);
#else
  int ml = 0;
  while ((letters & 1) == 0) {
    letters >>= 1;
    ml++;
  }
  return ml;
#endif
}

typedef struct BigWMPSearch {
  const BigWMP *big_wmp;
  const BigWMPForLength *for_length;
  int word_length;
  BigWMPWords *classes;
  int capacity;
  int num_classes;
} BigWMPSearch;

// Counts a class found, and writes it if there is room.
static inline void big_wmp_search_record(BigWMPSearch *search,
                                         uint32_t word_start, int num_words) {
  if (search->num_classes < search->capacity) {
    search->classes[search->num_classes] = (BigWMPWords){
        .letters = big_wmp_get_word(search->for_length, search->word_length,
                                    word_start),
        .num_words = num_words,
    };
  }
  search->num_classes++;
}

static void big_wmp_search_add_class(BigWMPSearch *search,
                                     const BigBitRack *bit_rack,
                                     uint64_t hash) {
  const BigWMPEntry *entry = big_wmp_get_entry(
      search->big_wmp, search->for_length, search->word_length, bit_rack, hash);
  if (!entry) {
    return;
  }
  big_wmp_search_record(search, entry->word_start, (int)entry->num_words);
}

// Tries the letters from first_ml for one or two blanks, which bit_rack and
// hash leave out. Blanks take their letters in order, so each pair is tried
// once.
static void big_wmp_search_blanks(BigWMPSearch *search,
                                  const BigBitRack *bit_rack, uint64_t hash,
                                  int num_blanks, int first_ml) {
  const BigWMP *big_wmp = search->big_wmp;
  const BigWMPForLength *for_length = search->for_length;
  // Rule out what the filters can before making any racks.
  uint64_t letters =
      num_blanks == 1
          ? big_wmp_filter_get_letters(big_wmp, for_length->word_filter,
                                       for_length->num_word_filter_words, hash,
                                       first_ml)
          : big_wmp_filter_get_letters(
                big_wmp, for_length->one_blank_filter,
                for_length->num_one_blank_filter_words,
                hash + big_wmp->letter_hashes[BLANK_MACHINE_LETTER], first_ml);
  while (letters != 0) {
    const int ml = big_wmp_get_lowest_letter(letters);
    letters &= letters - 1;
    const uint64_t hash_with_letter = hash + big_wmp->letter_hashes[ml];
    BigBitRack bit_rack_with_letter = *bit_rack;
    big_bit_rack_add_bit_rack(&bit_rack_with_letter,
                              &big_wmp->letter_bit_racks[ml]);
    if (num_blanks == 1) {
      big_wmp_search_add_class(search, &bit_rack_with_letter, hash_with_letter);
    } else {
      big_wmp_search_blanks(search, &bit_rack_with_letter, hash_with_letter,
                            num_blanks - 1, ml);
    }
  }
}

// The number of words in the class that starts at word_start.
static inline int big_wmp_get_class_size(const BigWMPForLength *for_length,
                                         uint32_t word_start) {
  uint32_t word_end = word_start + 1;
  while (word_end < for_length->num_words &&
         ((for_length->class_starts[word_end / BIG_WMP_FILTER_WORD_BITS] >>
           (word_end % BIG_WMP_FILTER_WORD_BITS)) &
          1) == 0) {
    word_end++;
  }
  return (int)(word_end - word_start);
}

// Finds the classes whose words have all of the rack's letters. They have as
// many letters as the rack has tiles, so its blanks are the rest. With
// `only_first`, stops at the first.
static void big_wmp_search_letter_rows(BigWMPSearch *search,
                                       const BigBitRack *bit_rack,
                                       bool only_first) {
  const BigWMPForLength *for_length = search->for_length;
  const uint64_t *rows[BIG_WMP_MAX_WORD_LENGTH + 1];
  int num_rows = 0;
  rows[num_rows++] = for_length->class_starts;
  for (int ml = 1; ml < search->big_wmp->num_letters; ml++) {
    const int count = big_bit_rack_get_letter(bit_rack, (MachineLetter)ml);
    if (count > for_length->max_letter_counts[ml]) {
      return;
    }
    if (count > 0) {
      rows[num_rows++] = big_wmp_get_letter_row(for_length, ml, count);
    }
  }
  const uint32_t num_row_words = big_wmp_get_row_words(for_length);
  for (uint32_t row_word_idx = 0; row_word_idx < num_row_words;
       row_word_idx++) {
    uint64_t matches = rows[0][row_word_idx];
    for (int row_idx = 1; row_idx < num_rows; row_idx++) {
      matches &= rows[row_idx][row_word_idx];
    }
    while (matches != 0) {
      const uint32_t word_start = row_word_idx * BIG_WMP_FILTER_WORD_BITS +
                                  (uint32_t)big_wmp_get_lowest_letter(matches);
      matches &= matches - 1;
      big_wmp_search_record(search, word_start,
                            big_wmp_get_class_size(for_length, word_start));
      if (only_first) {
        return;
      }
    }
  }
}

static inline const BigWMPForLength *
big_wmp_get_for_length(const BigWMP *big_wmp, int word_length) {
  if (word_length < 1 || word_length > BIG_WMP_MAX_WORD_LENGTH ||
      big_wmp->lengths[word_length].num_words == 0) {
    return NULL;
  }
  return &big_wmp->lengths[word_length];
}

int big_wmp_find_words(const BigWMP *big_wmp, const BigBitRack *bit_rack,
                       int word_length, BigWMPWords *classes, int capacity) {
  const BigWMPForLength *for_length =
      big_wmp_get_for_length(big_wmp, word_length);
  if (!for_length) {
    return 0;
  }
  BigWMPSearch search = {
      .big_wmp = big_wmp,
      .for_length = for_length,
      .word_length = word_length,
      .classes = classes,
      .capacity = capacity,
      .num_classes = 0,
  };
  const uint64_t hash = big_bit_rack_hash(bit_rack);
  const int num_blanks =
      big_bit_rack_get_letter(bit_rack, BLANK_MACHINE_LETTER);
  if (num_blanks == 0) {
    if (big_wmp_may_be_class(for_length, hash)) {
      big_wmp_search_add_class(&search, bit_rack, hash);
    }
    return search.num_classes;
  }
  if (num_blanks >= BIG_WMP_MIN_LETTER_ROW_BLANKS) {
    big_wmp_search_letter_rows(&search, bit_rack, /*only_first=*/false);
    return search.num_classes;
  }
  if (num_blanks == 1 && !big_wmp_may_be_one_blank_class(for_length, hash)) {
    return 0;
  }
  BigBitRack letters = *bit_rack;
  big_bit_rack_set_letter_count(&letters, BLANK_MACHINE_LETTER, 0);
  big_wmp_search_blanks(&search, &letters, big_bit_rack_hash(&letters),
                        num_blanks, /*first_ml=*/1);
  return search.num_classes;
}

bool big_wmp_may_have_words(const BigWMP *big_wmp, const BigBitRack *bit_rack,
                            int word_length) {
  const BigWMPForLength *for_length =
      big_wmp_get_for_length(big_wmp, word_length);
  if (!for_length) {
    return false;
  }
  const int num_blanks =
      big_bit_rack_get_letter(bit_rack, BLANK_MACHINE_LETTER);
  if (num_blanks >= BIG_WMP_MIN_LETTER_ROW_BLANKS) {
    BigWMPSearch search = {
        .big_wmp = big_wmp,
        .for_length = for_length,
        .word_length = word_length,
    };
    big_wmp_search_letter_rows(&search, bit_rack, /*only_first=*/true);
    return search.num_classes > 0;
  }
  const uint64_t hash = big_bit_rack_hash(bit_rack);
  if (num_blanks == 0) {
    return big_wmp_may_be_class(for_length, hash);
  }
  if (num_blanks == 1) {
    return big_wmp_may_be_one_blank_class(for_length, hash);
  }
  // Try each letter for one of the two blanks.
  const uint64_t *letter_hashes = big_wmp->letter_hashes;
  for (int ml = 1; ml < big_wmp->num_letters; ml++) {
    if (big_wmp_may_be_one_blank_class(
            for_length,
            hash - letter_hashes[BLANK_MACHINE_LETTER] + letter_hashes[ml])) {
      return true;
    }
  }
  return false;
}

uint64_t big_wmp_get_completing_letters(const BigWMP *big_wmp,
                                        const BigBitRack *bit_rack,
                                        int word_length) {
  assert(big_bit_rack_get_letter(bit_rack, BLANK_MACHINE_LETTER) == 0);
  const BigWMPForLength *for_length =
      big_wmp_get_for_length(big_wmp, word_length);
  if (!for_length) {
    return 0;
  }
  const uint64_t hash = big_bit_rack_hash(bit_rack);
  const uint64_t *letter_hashes = big_wmp->letter_hashes;
  if (!big_wmp_may_be_one_blank_class(
          for_length, hash + letter_hashes[BLANK_MACHINE_LETTER])) {
    return 0;
  }
  uint64_t completing_letters = 0;
  uint64_t letters = big_wmp_filter_get_letters(
      big_wmp, for_length->word_filter, for_length->num_word_filter_words, hash,
      /*first_ml=*/1);
  while (letters != 0) {
    const int ml = big_wmp_get_lowest_letter(letters);
    letters &= letters - 1;
    BigBitRack bit_rack_with_letter = *bit_rack;
    big_bit_rack_add_bit_rack(&bit_rack_with_letter,
                              &big_wmp->letter_bit_racks[ml]);
    if (big_wmp_get_entry(big_wmp, for_length, word_length,
                          &bit_rack_with_letter, hash + letter_hashes[ml])) {
      completing_letters |= UINT64_C(1) << ml;
    }
  }
  return completing_letters;
}

// ----- files ----------------------------------------------------------------

// A file is little-endian: BIG_WMP_MAGIC, the version, the number of letters,
// BIG_WMP_MAX_WORD_LENGTH, the length its words are complete to, the hashes of
// the letters and of the word graph, and then for each length
// from 1 the counts of its BigWMPForLength, its slots, its filters and its
// words. The letter rows are made again from the words, which is quick.

static uint64_t big_wmp_get_length_bytes(const BigWMPForLength *for_length,
                                         int word_length) {
  return (uint64_t)for_length->num_slots * sizeof(BigWMPEntry) +
         ((uint64_t)for_length->num_word_filter_words +
          for_length->num_one_blank_filter_words) *
             sizeof(uint64_t) +
         (uint64_t)for_length->num_words * (uint64_t)word_length;
}

uint64_t big_wmp_get_memory_bytes(const BigWMP *big_wmp) {
  uint64_t bytes = sizeof(BigWMP);
  for (int length = 1; length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
    const BigWMPForLength *for_length = &big_wmp->lengths[length];
    // The letter rows and the row of class starts are not in the file.
    bytes += big_wmp_get_length_bytes(for_length, length) +
             ((uint64_t)for_length->num_letter_rows + 1) *
                 big_wmp_get_row_words(for_length) * sizeof(uint64_t);
  }
  return bytes;
}

static bool big_wmp_write_length(const BigWMPForLength *for_length,
                                 int word_length, FILE *stream) {
  const uint32_t counts[BIG_WMP_LENGTH_UINT32S] = {
      for_length->num_words, for_length->num_classes, for_length->num_slots,
      for_length->num_word_filter_words,
      for_length->num_one_blank_filter_words};
  const size_t num_letters =
      (size_t)for_length->num_words * (size_t)word_length;
  return fwrite_le_uint32s(counts, BIG_WMP_LENGTH_UINT32S, stream) &&
         fwrite_le_uint32s(
             (const uint32_t *)for_length->slots,
             (size_t)for_length->num_slots * BIG_WMP_ENTRY_UINT32S, stream) &&
         fwrite_le_uint64s(for_length->word_filter,
                           for_length->num_word_filter_words, stream) &&
         fwrite_le_uint64s(for_length->one_blank_filter,
                           for_length->num_one_blank_filter_words, stream) &&
         (num_letters == 0 ||
          fwrite(for_length->word_letters, sizeof(MachineLetter), num_letters,
                 stream) == num_letters);
}

static bool big_wmp_write_to_stream(const BigWMP *big_wmp, FILE *stream) {
  const uint32_t header[BIG_WMP_HEADER_UINT32S] = {
      BIG_WMP_VERSION, (uint32_t)big_wmp->num_letters, BIG_WMP_MAX_WORD_LENGTH,
      (uint32_t)big_wmp->complete_length};
  const uint64_t hashes[BIG_WMP_HEADER_UINT64S] = {big_wmp->letters_fingerprint,
                                                   big_wmp->kwg_hash};
  bool written = fwrite(BIG_WMP_MAGIC, 1, BIG_WMP_MAGIC_BYTES, stream) ==
                     BIG_WMP_MAGIC_BYTES &&
                 fwrite_le_uint32s(header, BIG_WMP_HEADER_UINT32S, stream) &&
                 fwrite_le_uint64s(hashes, BIG_WMP_HEADER_UINT64S, stream);
  for (int length = 1; written && length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
    written = big_wmp_write_length(&big_wmp->lengths[length], length, stream);
  }
  return written;
}

void big_wmp_write(const BigWMP *big_wmp, const char *filename,
                   ErrorStack *error_stack) {
  // Written beside the final name and renamed into place, so that no reader
  // sees part of a file under its name.
  char *temporary = temporary_sibling(filename);
  FILE *stream = fopen_exclusive_safe(temporary, "wb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(temporary);
    return;
  }
  bool written = big_wmp_write_to_stream(big_wmp, stream);
  // A full disk often shows only here, when the buffered tail is flushed.
  if (fclose(stream) != 0) {
    written = false;
  }
  if (written) {
    rename_into_place(temporary, filename, "big wordmap", error_stack);
  } else {
    (void)remove(temporary);
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("could not write big wordmap: %s", filename));
  }
  free(temporary);
}

// Whether every class's words are among the length's words, some slot is empty
// for a probe to end at, and every letter is one of num_letters and not a
// blank, so that no lookup can read outside the tables or run on for ever.
static bool big_wmp_length_is_valid(const BigWMPForLength *for_length,
                                    int word_length, int num_letters) {
  uint32_t num_classes = 0;
  for (uint32_t slot_idx = 0; slot_idx < for_length->num_slots; slot_idx++) {
    const BigWMPEntry *entry = &for_length->slots[slot_idx];
    if (entry->num_words == 0) {
      continue;
    }
    num_classes++;
    if ((uint64_t)entry->word_start + entry->num_words >
        for_length->num_words) {
      return false;
    }
  }
  if (num_classes != for_length->num_classes ||
      (for_length->num_words != 0 && num_classes >= for_length->num_slots)) {
    return false;
  }
  const size_t num_word_letters =
      (size_t)for_length->num_words * (size_t)word_length;
  MachineLetter lowest_ml = UINT8_MAX;
  MachineLetter highest_ml = 0;
  for (size_t letter_idx = 0; letter_idx < num_word_letters; letter_idx++) {
    const MachineLetter ml = for_length->word_letters[letter_idx];
    lowest_ml = ml < lowest_ml ? ml : lowest_ml;
    highest_ml = ml > highest_ml ? ml : highest_ml;
  }
  return lowest_ml > BLANK_MACHINE_LETTER && highest_ml < num_letters;
}

// Reads a length whose arrays must take no more than *bytes_left, which it
// lowers, so that a corrupt count is found before anything is allocated for it.
static bool big_wmp_read_length(BigWMPForLength *for_length, int word_length,
                                int num_letters, uint64_t *bytes_left,
                                FILE *stream) {
  uint32_t counts[BIG_WMP_LENGTH_UINT32S];
  if (*bytes_left < sizeof(counts) ||
      !fread_le_uint32s(counts, BIG_WMP_LENGTH_UINT32S, stream)) {
    return false;
  }
  *bytes_left -= sizeof(counts);
  for_length->num_words = counts[0];
  for_length->num_classes = counts[1];
  for_length->num_slots = counts[2];
  for_length->num_word_filter_words = counts[3];
  for_length->num_one_blank_filter_words = counts[4];
  const uint64_t bytes = big_wmp_get_length_bytes(for_length, word_length);
  if (for_length->num_words == 0) {
    return bytes == 0 && for_length->num_classes == 0;
  }
  if (bytes > *bytes_left || !big_wmp_index_count_is_valid(for_length)) {
    return false;
  }
  *bytes_left -= bytes;
  big_wmp_allocate_arrays(for_length, word_length);
  const size_t num_word_letters =
      (size_t)for_length->num_words * (size_t)word_length;
  return fread_le_uint32s((uint32_t *)for_length->slots,
                          (size_t)for_length->num_slots * BIG_WMP_ENTRY_UINT32S,
                          stream) &&
         fread_le_uint64s(for_length->word_filter,
                          for_length->num_word_filter_words, stream) &&
         fread_le_uint64s(for_length->one_blank_filter,
                          for_length->num_one_blank_filter_words, stream) &&
         fread(for_length->word_letters, sizeof(MachineLetter),
               num_word_letters, stream) == num_word_letters &&
         big_wmp_length_is_valid(for_length, word_length, num_letters);
}

// Reads the stream's file_bytes bytes. Pushes an error and returns NULL if they
// are not a BigWMP of this version.
static BigWMP *big_wmp_create_from_stream(FILE *stream, uint64_t file_bytes,
                                          const LetterDistribution *ld,
                                          const char *filename,
                                          ErrorStack *error_stack) {
  char magic[BIG_WMP_MAGIC_BYTES];
  uint32_t header[BIG_WMP_HEADER_UINT32S];
  uint64_t hashes[BIG_WMP_HEADER_UINT64S];
  if (fread(magic, 1, BIG_WMP_MAGIC_BYTES, stream) != BIG_WMP_MAGIC_BYTES ||
      memcmp(magic, BIG_WMP_MAGIC, BIG_WMP_MAGIC_BYTES) != 0 ||
      !fread_le_uint32s(header, BIG_WMP_HEADER_UINT32S, stream) ||
      !fread_le_uint64s(hashes, BIG_WMP_HEADER_UINT64S, stream)) {
    error_stack_push(error_stack, ERROR_STATUS_RW_READ_ERROR,
                     get_formatted_string("not a big wordmap: %s", filename));
    return NULL;
  }
  if (header[0] != BIG_WMP_VERSION) {
    error_stack_push(
        error_stack, ERROR_STATUS_WMP_UNSUPPORTED_VERSION,
        get_formatted_string("detected big wordmap version %u but only %d is "
                             "supported: %s",
                             header[0], BIG_WMP_VERSION, filename));
    return NULL;
  }
  if (header[1] != (uint32_t)ld_get_size(ld) ||
      hashes[0] != big_wmp_get_letters_fingerprint(ld)) {
    error_stack_push(
        error_stack, ERROR_STATUS_WMP_DIFFERENT_LETTERS,
        get_formatted_string("big wordmap is for another alphabet than letter "
                             "distribution '%s': %s",
                             ld_get_name(ld), filename));
    return NULL;
  }
  if (header[3] < BOARD_DIM) {
    error_stack_push(
        error_stack, ERROR_STATUS_WMP_INCOMPATIBLE_BOARD_DIM,
        get_formatted_string("big wordmap has words of up to %u letters only, "
                             "from a build with a smaller board than %d: %s",
                             header[3], BOARD_DIM, filename));
    return NULL;
  }
  bool valid = header[2] == BIG_WMP_MAX_WORD_LENGTH &&
               header[3] <= BIG_WMP_MAX_WORD_LENGTH;
  BigWMP *big_wmp = NULL;
  if (valid) {
    big_wmp = big_wmp_create_empty(ld);
    big_wmp->complete_length = (int)header[3];
    big_wmp->kwg_hash = hashes[1];
    uint64_t bytes_left =
        file_bytes - (sizeof(magic) + sizeof(header) + sizeof(hashes));
    for (int length = 1; valid && length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
      valid = big_wmp_read_length(&big_wmp->lengths[length], length,
                                  big_wmp->num_letters, &bytes_left, stream);
    }
    valid = valid && bytes_left == 0;
    for (int length = 1; valid && length <= BIG_WMP_MAX_WORD_LENGTH; length++) {
      big_wmp_add_letter_rows(big_wmp, length);
    }
  }
  if (!valid) {
    big_wmp_destroy(big_wmp);
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("big wordmap truncated or corrupt: %s", filename));
    return NULL;
  }
  return big_wmp;
}

BigWMP *big_wmp_create_from_file(const char *filename,
                                 const LetterDistribution *ld,
                                 ErrorStack *error_stack) {
  FILE *stream = fopen_safe(filename, "rb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  int64_t file_bytes = 0;
  BigWMP *big_wmp = NULL;
  if (cfile_stream_size(stream, &file_bytes)) {
    big_wmp = big_wmp_create_from_stream(stream, (uint64_t)file_bytes, ld,
                                         filename, error_stack);
  } else {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("could not get the size of %s", filename));
  }
  fclose_or_die(stream);
  return big_wmp;
}
