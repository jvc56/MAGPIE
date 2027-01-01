#ifndef BIG_WMP_ADAPTER_H
#define BIG_WMP_ADAPTER_H

#include "../def/letter_distribution_defs.h"
#include "../util/io_util.h"
#include "big_wmp.h"
#include "bit_rack.h"
#include "data_filepaths.h"
#include "kwg.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

// In a big build a WMP is a BigWMP. Included by wmp.h, whose own types and
// functions are then left out. Include that, not this.
#ifdef MAGPIE_BIG

typedef BigWMPEntry WMPEntry;
typedef BigWMPForLength WMPForLength;

typedef struct WMP {
  char *name;
  uint64_t kwg_hash;
  uint64_t ld_fingerprint;
  int board_dim;
  // A number that no other WMP of the process has had.
  uint64_t instance_id;
  BigWMP *big_wmp;
} WMP;

// Takes ownership of big_wmp, and copies name, which may be NULL.
WMP *wmp_create_from_big_wmp(BigWMP *big_wmp, const char *name);
WMP *wmp_create(const char *data_paths, const char *wmp_name,
                ErrorStack *error_stack);
void wmp_destroy(WMP *wmp);
void wmp_write_to_file(const WMP *wmp, const char *filename,
                       ErrorStack *error_stack);

static inline const char *wmp_get_name(const WMP *wmp) { return wmp->name; }

// Whether the words are those of the word graph. A wordmap made from a list of
// words does not know of one, and is taken to match.
static inline bool wmp_matches_kwg(const WMP *wmp, const KWG *kwg) {
  return wmp->kwg_hash == 0 || wmp->kwg_hash == kwg_get_hash(kwg);
}

static inline uint64_t wmp_get_instance_fingerprint(const WMP *wmp) {
  return wmp->instance_id;
}

static inline const WMPForLength *wmp_get_for_length(const WMP *wmp,
                                                     int word_length) {
  return &wmp->big_wmp->lengths[word_length];
}

static inline bool wfl_blankless_rack_may_have_words(const WMPForLength *wfl,
                                                     const BitRack *bit_rack) {
  return wfl->num_words != 0 &&
         big_wmp_may_be_class(wfl, big_bit_rack_hash(bit_rack));
}

// What wmp_get_word_entry returns for a rack with a blank that may have words.
// It says nothing of which, or whether it does.
extern const WMPEntry wmp_entry_may_have_words;

// The entry of a rack without blanks, or NULL if it has no words. For a rack
// with blanks, NULL if the filters say that it has no words.
static inline const WMPEntry *
wmp_get_word_entry(const WMP *wmp, const BitRack *bit_rack, int word_length) {
  if (big_bit_rack_get_letter(bit_rack, BLANK_MACHINE_LETTER) > 0) {
    return big_wmp_may_have_words(wmp->big_wmp, bit_rack, word_length)
               ? &wmp_entry_may_have_words
               : NULL;
  }
  const WMPForLength *wfl = wmp_get_for_length(wmp, word_length);
  if (wfl->num_words == 0) {
    return NULL;
  }
  const uint64_t hash = big_bit_rack_hash(bit_rack);
  return big_wmp_may_be_class(wfl, hash)
             ? big_wmp_get_entry(wmp->big_wmp, wfl, word_length, bit_rack, hash)
             : NULL;
}

static inline const MachineLetter *
wmp_entry_get_blankless_words(const WMPEntry *entry, const WMPForLength *wfl,
                              int word_length, int *num_words) {
  *num_words = (int)entry->num_words;
  return big_wmp_get_word(wfl, word_length, entry->word_start);
}

#endif // MAGPIE_BIG

#endif
