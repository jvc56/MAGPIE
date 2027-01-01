#include "wmp_filter_view.h"

#include "../def/bit_rack_defs.h"
#include "../def/board_defs.h"
#include "../def/kwg_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../util/io_util.h"
#include "bit_rack.h"
#include "dictionary_word.h"
#include "wmp.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

// Left out of a big build: see big_wmp_filter_view.c.
#ifndef MAGPIE_BIG

bool wmp_filter_views_are_supported(void) { return true; }

struct WMPFilterView {
  // A copy of the wordmap's struct with another view_id, whose word filters,
  // and blank filters if owns_blank_filters, are the view's. Everything else it
  // points to is the wordmap's.
  WMP wmp;
  bool owns_blank_filters;
};

// Counted across every thread that makes a view.
static atomic_uint_fast64_t wmp_filter_views_created = 0;

// A filter needs no more room than for every entry of the table it guards.
static uint64_t *wmp_filter_view_create_filter(uint32_t num_keys,
                                               uint32_t num_table_entries,
                                               uint32_t *filter_shift) {
  return wmp_filter_create_empty(
      num_keys < num_table_entries ? num_keys : num_table_entries,
      filter_shift);
}

// Adds the keys a lookup can find the word by: its letters, and, with
// adds_blank_keys, its letters with each one in turn a blank. letter_hashes are
// the hashes of the racks of one tile; a rack's hash is the sum of its tiles',
// as wmp_index_hash is linear. The copies of a repeated letter add one key
// again, which changes nothing.
static void wmp_filter_view_add_word(WMPForLength *wfl,
                                     const uint64_t *letter_hashes,
                                     const MachineLetter *word, int length,
                                     bool adds_blank_keys) {
  uint64_t word_hash = 0;
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    word_hash += letter_hashes[word[letter_idx]];
  }
  wmp_filter_add(wfl->word_filter, wfl->word_filter_shift, word_hash);
  if (!adds_blank_keys) {
    return;
  }
  const uint64_t extra_blank_hash =
      word_hash + letter_hashes[BLANK_MACHINE_LETTER];
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    wmp_filter_add(wfl->blank_filter, wfl->blank_filter_shift,
                   extra_blank_hash - letter_hashes[word[letter_idx]]);
  }
}

WMPFilterView *wmp_filter_view_create(const WMP *wmp,
                                      const DictionaryWordList *words,
                                      bool racks_have_blanks) {
  WMPFilterView *view = malloc_or_die(sizeof(WMPFilterView));
  view->wmp = *wmp;
  view->wmp.view_id =
      (uint64_t)atomic_fetch_add(&wmp_filter_views_created, 1) + 1;
  view->owns_blank_filters = racks_have_blanks;

  const int num_words = dictionary_word_list_get_count(words);
  uint32_t num_words_by_length[BOARD_DIM + 1] = {0};
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    num_words_by_length[dictionary_word_get_length(
        dictionary_word_list_get_word(words, word_idx))]++;
  }
  for (int length = MINIMUM_WORD_LENGTH; length <= BOARD_DIM; length++) {
    WMPForLength *wfl = &view->wmp.wfls[length];
    wfl->word_filter = wmp_filter_view_create_filter(
        num_words_by_length[length], wfl->num_word_entries,
        &wfl->word_filter_shift);
    if (racks_have_blanks) {
      wfl->blank_filter = wmp_filter_view_create_filter(
          num_words_by_length[length] * (uint32_t)length,
          wfl->num_blank_entries, &wfl->blank_filter_shift);
    }
  }

  uint64_t letter_hashes[BIT_RACK_MAX_ALPHABET_SIZE];
  for (int ml = 0; ml < BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    BitRack one_tile = bit_rack_create_empty();
    bit_rack_add_letter(&one_tile, (MachineLetter)ml);
    letter_hashes[ml] = wmp_index_hash(&one_tile);
  }
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    const DictionaryWord *word = dictionary_word_list_get_word(words, word_idx);
    const int length = dictionary_word_get_length(word);
    // No play is a word of one letter, and a wordmap has no table of them.
    if (length >= MINIMUM_WORD_LENGTH) {
      wmp_filter_view_add_word(&view->wmp.wfls[length], letter_hashes,
                               dictionary_word_get_word(word), length,
                               racks_have_blanks);
    }
  }
  return view;
}

void wmp_filter_view_destroy(WMPFilterView *view) {
  if (view == NULL) {
    return;
  }
  for (int length = MINIMUM_WORD_LENGTH; length <= BOARD_DIM; length++) {
    free(view->wmp.wfls[length].word_filter);
    if (view->owns_blank_filters) {
      free(view->wmp.wfls[length].blank_filter);
    }
  }
  free(view);
}

const WMP *wmp_filter_view_get_wmp(const WMPFilterView *view) {
  return &view->wmp;
}

#endif // MAGPIE_BIG
