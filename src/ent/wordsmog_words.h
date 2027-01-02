#ifndef WORDSMOG_WORDS_H
#define WORDSMOG_WORDS_H

#include "../def/kwg_defs.h"
#include "../def/letter_distribution_defs.h"
#include "bit_rack.h"
#include "kwg.h"
#include "kwg_alpha.h"
#include "letter_distribution.h"
#include "player.h"
#include "rack.h"
#include "wmp.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The words of WordSmog: any arrangement of a word's letters. In a big build
// they come from a player's wordmap when it has one, which can be any
// lexicon's, and otherwise, as always in the normal build, from a word graph of
// alphagrams, such as CSW21_alpha.

// The wordmap that a player's WordSmog words come from, or NULL if they come
// from its word graph.
static inline const WMP *wordsmog_get_wmp(const Player *player) {
#ifdef MAGPIE_BIG
  return player_get_wmp(player);
#else
  (void)player;
  return NULL;
#endif
}

// The letters that make a word of those on rack, as a cross set without the
// blank's bit, from wmp, or from kwg if it is NULL.
static inline uint64_t wordsmog_get_cross_set(const WMP *wmp, const KWG *kwg,
                                              const LetterDistribution *ld,
                                              const Rack *rack) {
#ifdef MAGPIE_BIG
  if (wmp != NULL) {
    const BitRack bit_rack = bit_rack_create_from_rack(ld, rack);
    return big_wmp_get_completing_letters(wmp->big_wmp, &bit_rack,
                                          rack_get_total_letters(rack) + 1);
  }
#else
  (void)wmp;
  (void)ld;
#endif
  return kwg_compute_alpha_cross_set(kwg, rack);
}

#ifdef MAGPIE_BIG
// Whether the letters, none of them a blank's, make a word of wmp.
static inline bool wordsmog_wmp_has_word(const WMP *wmp,
                                         const MachineLetter *letters,
                                         int num_letters) {
  const BitRack bit_rack = big_bit_rack_create_from_word(letters, num_letters);
  return num_letters >= MINIMUM_WORD_LENGTH &&
         wmp_get_word_entry(wmp, &bit_rack, num_letters) != NULL;
}
#endif

#endif
