#ifndef BIG_WORDSMOG_ORACLE_TEST_H
#define BIG_WORDSMOG_ORACLE_TEST_H

// Each compares WordSmog move generation with a brute-force generator that
// shares none of its code, and does nothing outside a big build.

// A game and some positions made by hand from each of: the generator that
// reads the alpha word graph, for CSW21; and the wordmap's, for CSW21 and
// OSPS49.
void test_big_wordsmog_oracle(void);

// For running on demand: ten games from the alpha generator alone, which
// checks the brute force, and ten from each lexicon's wordmap.
void test_big_wordsmog_oracle_alpha(void);
void test_big_wordsmog_oracle_long(void);

// For running on demand, on either board: "<lexicon>:<games>:<seed>:<turns per
// full rack with blanks>:<best, dense or openings>:<more settings>", such as
// "OSPS49:5:7:4:dense:-ld polish_super". Dense games fill the board closely,
// and openings are games of one turn. Two lexica joined by a plus sign are one
// for each player.
void test_big_wordsmog_oracle_spec(const char *spec);

#endif
