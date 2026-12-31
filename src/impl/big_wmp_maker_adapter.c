#include "../def/wmp_defs.h"
#include "../ent/big_wmp.h"
#include "../ent/dictionary_word.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../ent/wmp.h"
#include "../util/io_util.h"
#include "big_wmp_maker.h"
#include "wmp_maker.h"
#include <stddef.h>

#ifdef MAGPIE_BIG

// The makers of wmp_maker.h, which leaves its own out of a big build. A build
// takes about a second, so it uses one thread and can't be cancelled midway.

static WMP *wrap_big_wmp(BigWMP *big_wmp, ErrorStack *error_stack) {
  if (!big_wmp) {
    error_stack_print_and_reset(error_stack);
    log_fatal("could not make a wordmap");
  }
  error_stack_destroy(error_stack);
  return wmp_create_from_big_wmp(big_wmp, NULL);
}

WMP *make_wmp_from_words(const DictionaryWordList *words,
                         const LetterDistribution *ld, int num_threads) {
  (void)num_threads;
  ErrorStack *error_stack = error_stack_create();
  BigWMP *big_wmp = make_big_wmp_from_words(words, ld, error_stack);
  return wrap_big_wmp(big_wmp, error_stack);
}

WMP *make_wmp_from_kwg_with_progress(const KWG *kwg,
                                     const LetterDistribution *ld,
                                     int num_threads,
                                     WMPBuildProgress *progress) {
  (void)num_threads;
  wmp_build_progress_set_stage(progress, WMP_BUILD_WORDS, 1);
  ErrorStack *error_stack = error_stack_create();
  BigWMP *big_wmp = make_big_wmp_from_kwg(kwg, ld, error_stack);
  return wrap_big_wmp(big_wmp, error_stack);
}

WMP *make_wmp_from_kwg(const KWG *kwg, const LetterDistribution *ld,
                       int num_threads) {
  return make_wmp_from_kwg_with_progress(kwg, ld, num_threads, NULL);
}

#endif // MAGPIE_BIG
