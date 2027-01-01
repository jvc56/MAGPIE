#ifndef BIG_WMP_H
#define BIG_WMP_H

#include "../def/big_wmp_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../util/io_util.h"
#include "big_bit_rack.h"
#include "letter_distribution.h"
#include <stdbool.h>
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

// A hash of which letter each machine letter is. Distributions that differ only
// in their tiles, such as english and english_super, have the same one, and can
// share a file.
uint64_t big_wmp_get_letters_fingerprint(const LetterDistribution *ld);
// A BigWMP with no words, for big_wmp_maker to fill.
BigWMP *big_wmp_create_empty(const LetterDistribution *ld);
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
// Returns NULL and pushes an error if the file is not a BigWMP, is for other
// letters than ld's, or was made by a build with a smaller board.
BigWMP *big_wmp_create_from_file(const char *filename,
                                 const LetterDistribution *ld,
                                 ErrorStack *error_stack);

#endif
