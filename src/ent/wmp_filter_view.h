#ifndef WMP_FILTER_VIEW_H
#define WMP_FILTER_VIEW_H

#include "dictionary_word.h"
#include "wmp.h"
#include <stdbool.h>

// A view of a wordmap for move generation that needs only some of its words.
//
// A lookup reads a wordmap's tables only when the miss filter lets the rack
// through (see WMPForLength.word_filter), so a view shares the tables and has
// filters of its own, which hold only the keys of the words it is made from.
// Racks that make none of those words are nearly all turned away at the filter,
// even when they make other words. A rack that is let through finds all of its
// words, so generation with a view finds every play whose words the view was
// made from, and may find others.
//
// The filters of racks with two blanks stay the wordmap's: they hold many keys
// a word, and turn away little more when made from fewer words.
typedef struct WMPFilterView WMPFilterView;

// Whether this build has views. A big build does not, and makes none.
bool wmp_filter_views_are_supported(void);

// Makes a view of wmp from words, each of them a word of wmp. racks_have_blanks
// is whether any rack looked up in the view holds a blank: without one the view
// also shares the filters of racks with one blank.
//
// The view keeps pointers into wmp, which must outlive every use of it.
WMPFilterView *wmp_filter_view_create(const WMP *wmp,
                                      const DictionaryWordList *words,
                                      bool racks_have_blanks);
// Frees what the view owns, and nothing of the wordmap it was made from, which
// may already be gone.
void wmp_filter_view_destroy(WMPFilterView *view);

// The view as a wordmap, for lookups alone. The view owns it: it must never be
// passed to wmp_destroy, which would free the tables it shares.
const WMP *wmp_filter_view_get_wmp(const WMPFilterView *view);

#endif
