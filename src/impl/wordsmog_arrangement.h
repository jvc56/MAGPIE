#ifndef WORDSMOG_ARRANGEMENT_H
#define WORDSMOG_ARRANGEMENT_H

#include "../def/letter_distribution_defs.h"
#include "../def/wordsmog_defs.h"
#include "../ent/equity.h"
#include <stdbool.h>
#include <stdint.h>

// In WordSmog a play's main word is valid in every order of its tiles, or in
// none, so a play is chosen by arranging tiles on a placement's empty squares:
// each square takes a letter its cross set allows, and the blanks take letters
// that also keep the main word valid. A tile's score counts once for each word
// it is in, so each square has a coefficient, its letter multiplier times the
// main word's multiplier plus its own word multiplier when it has a cross word,
// and the tiles add sum(score * coefficient). Only a big build has these
// functions.

// One empty square of a placement, in board order.
typedef struct WordsmogSquare {
  // The letters allowed here (bit ml), without the blank's bit.
  uint64_t cross_set;
  int coefficient;
  // Added to equity when the tile here is a vowel: the opening move's
  // placement penalty (<= 0), or 0.
  Equity vowel_adjustment;
} WordsmogSquare;

// Letters that the blanks can stand for together: one for each, in any order.
typedef struct WordsmogBlankSet {
  MachineLetter letters[WORDSMOG_MAX_TILES];
} WordsmogBlankSet;

// The tiles to arrange, no more than WORDSMOG_MAX_TILES of them.
typedef struct WordsmogTiles {
  // The distinct natural letters in ascending order, with their counts.
  int num_letters;
  MachineLetter letters[WORDSMOG_MAX_TILES];
  int counts[WORDSMOG_MAX_TILES];
  Equity scores[WORDSMOG_MAX_TILES];
  int num_blanks;
  Equity blank_score;
  // Bit ml is set for vowels, for both natural tiles and blanks' letters.
  uint64_t vowels;

  // Set by wordsmog_tiles_prepare: the natural tiles' scores and
  // every tile's, highest first.
  Equity descending_natural_scores[WORDSMOG_MAX_TILES];
  Equity descending_scores[WORDSMOG_MAX_TILES];

  // Bit ml is set for each letter that a blank can stand for while the main
  // word stays valid. For one blank it says it all, and the caller sets it.
  uint64_t blank_letters;
  // With more blanks, the sets of letters that they can stand for together, set
  // by wordsmog_tiles_set_blank_sets. Not owned. The functions below reorder
  // the sets and the letters in them.
  WordsmogBlankSet *blank_sets;
  int num_blank_sets;
  // The set that is lowest when each is written in ascending order.
  WordsmogBlankSet lowest_blank_set;

  // Built when first needed, with 0 states until then: each multiset of the
  // natural tiles, a state, in mixed radix with a digit for each letter, and
  // its count of each letter. The states with t tiles are
  // states_by_total[state_starts[t] .. state_starts[t + 1] - 1].
  int num_states;
  int strides[WORDSMOG_MAX_TILES];
  uint8_t digits[WORDSMOG_MAX_STATES][WORDSMOG_MAX_TILES];
  // Bit letter_idx is set when the state holds that letter.
  uint8_t present[WORDSMOG_MAX_STATES];
  uint8_t states_by_total[WORDSMOG_MAX_STATES];
  uint16_t state_starts[WORDSMOG_MAX_TILES + 2];
} WordsmogTiles;

typedef struct WordsmogArrangement {
  // The tile on each square, a blank as its blanked letter.
  MachineLetter tiles[WORDSMOG_MAX_TILES];
  // sum(score * coefficient) over the squares.
  Equity score;
  // The sum of the vowel adjustments.
  Equity adjustment;
} WordsmogArrangement;

// To be called once the natural letters, their counts and scores, num_blanks
// and blank_score are set, and before what the blanks can stand for is.
void wordsmog_tiles_prepare(WordsmogTiles *tiles);

// Sets what two or more blanks can stand for. There must be a set, and they
// must stay in place as long as tiles is used.
void wordsmog_tiles_set_blank_sets(WordsmogTiles *tiles,
                                   WordsmogBlankSet *blank_sets,
                                   int num_blank_sets);

// The two bounds need nothing of the blanks but how many there are.

// An upper bound on the score of every arrangement of tiles on the squares:
// the tiles' scores, highest first, times the coefficients, highest first.
Equity wordsmog_score_bound(const WordsmogSquare *squares, int num_squares,
                            const WordsmogTiles *tiles);

// A tighter bound when cross sets keep tiles off squares: score_bound, or the
// sum over the squares of the highest score of a tile the square allows times
// its coefficient, when that is lower. It ignores how many of each tile there
// are, so it is not exact.
Equity wordsmog_cross_set_bound(const WordsmogSquare *squares, int num_squares,
                                const WordsmogTiles *tiles, Equity score_bound);

// Finds the arrangement of tiles on the num_squares squares (as many as there
// are tiles) with the highest score + adjustment, then the highest score, then
// the lowest tiles in board order, a natural tile ranking below any blank, as
// compare_moves ranks plays. Returns false when no arrangement is legal.
bool wordsmog_best_arrangement(const WordsmogSquare *squares, int num_squares,
                               WordsmogTiles *tiles, WordsmogArrangement *best);

// Finds the best of the arrangements that score at least min_score, ranked the
// same way, for tiles and squares whose best arrangement,
// wordsmog_best_arrangement's, scores less. It can only be another one on the
// opening move, where the vowel adjustments can make the best arrangement one
// that scores less than another. It tries every order of the natural tiles.
bool wordsmog_best_arrangement_scoring(const WordsmogSquare *squares,
                                       int num_squares, WordsmogTiles *tiles,
                                       Equity min_score,
                                       WordsmogArrangement *best);

typedef void (*wordsmog_visit_t)(void *context,
                                 const WordsmogArrangement *arrangement);

// Calls visit with each arrangement of tiles on the num_squares squares (as
// many as there are tiles) that scores at least min_score.
void wordsmog_visit_arrangements(const WordsmogSquare *squares, int num_squares,
                                 const WordsmogTiles *tiles, Equity min_score,
                                 wordsmog_visit_t visit, void *context);

#endif
