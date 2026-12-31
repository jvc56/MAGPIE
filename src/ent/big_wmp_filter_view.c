#include "dictionary_word.h"
#include "wmp.h"
#include "wmp_filter_view.h"
#include <stdbool.h>
#include <stddef.h>

// The functions of wmp_filter_view.h in a big build, which has no views.
#ifdef MAGPIE_BIG

bool wmp_filter_views_are_supported(void) { return false; }

WMPFilterView *wmp_filter_view_create(const WMP *wmp,
                                      const DictionaryWordList *words,
                                      bool racks_have_blanks) {
  (void)wmp;
  (void)words;
  (void)racks_have_blanks;
  return NULL;
}

void wmp_filter_view_destroy(WMPFilterView *view) { (void)view; }

const WMP *wmp_filter_view_get_wmp(const WMPFilterView *view) {
  (void)view;
  return NULL;
}

#endif // MAGPIE_BIG
