#ifndef WORDSMOG_DEFS_H
#define WORDSMOG_DEFS_H

// What the names of lexicons of alphagrams end in: each word's letters in
// alphabetical order, for WordSmog without a wordmap.
#define WORDSMOG_ALPHAGRAM_LEXICON_SUFFIX "_alpha"

enum {
#ifdef MAGPIE_BIG
  // Whether WordSmog takes its words from the players' wordmaps, when they have
  // them. The normal build always takes them from a word graph of alphagrams,
  // such as CSW21_alpha.
  WORDSMOG_USES_WMP = 1,
#else
  WORDSMOG_USES_WMP = 0,
#endif
  // The most tiles in a play, for any RACK_SIZE.
  WORDSMOG_MAX_TILES = 8,
  // The multisets of a play's natural tiles, at most: a set for each choice of
  // tiles, when every tile differs.
  WORDSMOG_MAX_STATES = 1 << WORDSMOG_MAX_TILES,
};

#endif
