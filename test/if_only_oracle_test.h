#ifndef IF_ONLY_ORACLE_TEST_H
#define IF_ONLY_ORACLE_TEST_H

// Compares the turns that generate_moves lists in If Only and Lonify with a
// brute force that works from the rules alone. These do nothing outside a big
// build.

// Checks of the brute force itself, and then positions made by hand and some
// games of each variant, with a word graph and with a wordmap.
void test_if_only_oracle(void);

// For running on demand: the checks of the brute force alone, which need no
// generator of flips and swaps, and many more games.
void test_if_only_oracle_self(void);
void test_if_only_oracle_long(void);

// For running on demand, on either board: "<ifonly or lonify>:<lexicon>:<true
// or false, for a wordmap>:<games>:<seed>:<most blanks in a random rack>:<more
// settings>", such as "ifonly:CSW21:true:5:7:2:-bb 40". Two lexica joined by a
// plus sign are one for each player. Lonify's words without a wordmap are those
// of a lexicon of alphagrams, such as CSW21_alpha. "judge_ifonly" and
// "judge_lonify" check the brute force alone, and "classic" and "wordsmog"
// compare turns without flips and swaps.
void test_if_only_oracle_spec(const char *spec);

#endif
