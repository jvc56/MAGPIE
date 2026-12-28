#ifndef LETTER_DISTRIBUTION_DEFS_H
#define LETTER_DISTRIBUTION_DEFS_H

#include <stdint.h>

typedef uint8_t MachineLetter;

typedef enum {
  LD_TYPE_UNKNOWN,
  LD_TYPE_ENGLISH,
  LD_TYPE_GERMAN,
  LD_TYPE_NORWEGIAN,
  LD_TYPE_CATALAN,
  LD_TYPE_POLISH,
  LD_TYPE_DUTCH,
  LD_TYPE_FRENCH,
} ld_t;

enum {
  ALPHABET_EMPTY_SQUARE_MARKER = 0,
  PLAYED_THROUGH_MARKER = 0,
  BLANK_MACHINE_LETTER = 0,
  BLANK_MASK = 0x80,
  UNBLANK_MASK = (0x80 - 1),
  MAX_ALPHABET_SIZE = 50,
  MACHINE_LETTER_MAX_VALUE = (MAX_ALPHABET_SIZE + BLANK_MASK),
  MAX_LETTER_BYTE_LENGTH = 6,
  // The longest human-readable letter in any letter distribution MAGPIE
  // ships (data/letterdistributions): Catalan's L-middot-L digraph, which
  // is 4 bytes (two ASCII letters plus a two-byte U+00B7).
  // MAX_LETTER_BYTE_LENGTH above is the parser's ceiling, not a length any
  // shipped distribution reaches, so buffers sized for the distributions
  // that actually exist use this instead. A distribution with longer
  // letters than this would be truncated by such a buffer, not overflow it
  // -- every letter writer takes a destination size -- but this constant
  // must grow with any distribution added.
  MAX_SHIPPED_LETTER_BYTE_LENGTH = 4,
  ASCII_PLAYED_THROUGH = '.',
  ASCII_BLANK = '?',
};

#define ENGLISH_LETTER_DISTRIBUTION_NAME "english"
#define GERMAN_LETTER_DISTRIBUTION_NAME "german"
#define NORWEGIAN_LETTER_DISTRIBUTION_NAME "norwegian"
#define CATALAN_LETTER_DISTRIBUTION_NAME "catalan"
#define POLISH_LETTER_DISTRIBUTION_NAME "polish"
#define DUTCH_LETTER_DISTRIBUTION_NAME "dutch"
#define FRENCH_LETTER_DISTRIBUTION_NAME "french"
#define SUPER_LETTER_DISTRIBUTION_NAME_EXTENSION "super"

#endif
