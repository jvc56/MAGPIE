#ifndef BIG_WMP_DEFS_H
#define BIG_WMP_DEFS_H

enum {
  // A BigBitRack: 5 bits for each of 48 letters, the blank included. A letter
  // never crosses a word, and no rack or lane holds 32 of one letter, so counts
  // are added and subtracted without carrying into the next letter.
  BIG_BIT_RACK_BITS_PER_LETTER = 5,
  BIG_BIT_RACK_LETTERS_PER_WORD = 12,
  BIG_BIT_RACK_WORDS = 4,
  BIG_BIT_RACK_MAX_ALPHABET_SIZE =
      BIG_BIT_RACK_LETTERS_PER_WORD * BIG_BIT_RACK_WORDS,
  BIG_BIT_RACK_MAX_LETTER_COUNT = (1 << BIG_BIT_RACK_BITS_PER_LETTER) - 1,
};

enum {
  BIG_WMP_VERSION = 1,
  // The longest words a BigWMP holds, whatever BOARD_DIM is, so that a file
  // does not depend on the build that made it.
  BIG_WMP_MAX_WORD_LENGTH = 21,
  // At most this percent of the slots hold an entry.
  BIG_WMP_MAX_FILL_PERCENT = 75,
  BIG_WMP_WORD_FILTER_BITS_PER_CLASS = 16,
  // Counted for every letter of every class. Classes that differ in the letter
  // taken out share a key, so there are more bits than this for each key.
  BIG_WMP_ONE_BLANK_FILTER_BITS_PER_LETTER = 12,
  BIG_WMP_MAGIC_BYTES = 8,
  // The fewest blanks for which words are found by the letters they must have
  // rather than by trying letters for the blanks.
  BIG_WMP_MIN_LETTER_ROW_BLANKS = 3,
};

#define BIG_WMP_MAGIC "MAGPIEBW"

// Odd multipliers for big_bit_rack_hash, one for each word.
#define BIG_BIT_RACK_HASH_MULTIPLIER_0 0x9E3779B97F4A7C15ULL
#define BIG_BIT_RACK_HASH_MULTIPLIER_1 0xC2B2AE3D27D4EB4FULL
#define BIG_BIT_RACK_HASH_MULTIPLIER_2 0x165667B19E3779F9ULL
#define BIG_BIT_RACK_HASH_MULTIPLIER_3 0xD6E8FEB86659FD93ULL

#endif
