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

static WMP *wrap_big_wmp(BigWMP *big_wmp, const LetterDistribution *ld) {
  if (!big_wmp) {
    return NULL;
  }
  WMP *wmp = wmp_create_from_big_wmp(big_wmp, NULL);
  wmp->ld_fingerprint = ld_get_content_fingerprint(ld);
  return wmp;
}

static void exit_if_no_wmp(const WMP *wmp, ErrorStack *error_stack) {
  if (!wmp) {
    error_stack_print_and_reset(error_stack);
    log_fatal("could not make a wordmap");
  }
}

WMP *make_wmp_from_words_or_error(const DictionaryWordList *words,
                                  const LetterDistribution *ld, int num_threads,
                                  ErrorStack *error_stack) {
  (void)num_threads;
  return wrap_big_wmp(make_big_wmp_from_words(words, ld, error_stack), ld);
}

WMP *make_wmp_from_kwg_or_error(const KWG *kwg, const LetterDistribution *ld,
                                int num_threads, WMPBuildProgress *progress,
                                ErrorStack *error_stack) {
  (void)num_threads;
  wmp_build_progress_set_stage(progress, WMP_BUILD_WORDS, 1);
  return wrap_big_wmp(make_big_wmp_from_kwg(kwg, ld, error_stack), ld);
}

WMP *make_wmp_from_words(const DictionaryWordList *words,
                         const LetterDistribution *ld, int num_threads) {
  ErrorStack *error_stack = error_stack_create();
  WMP *wmp = make_wmp_from_words_or_error(words, ld, num_threads, error_stack);
  exit_if_no_wmp(wmp, error_stack);
  error_stack_destroy(error_stack);
  return wmp;
}

WMP *make_wmp_from_kwg_with_progress(const KWG *kwg,
                                     const LetterDistribution *ld,
                                     int num_threads,
                                     WMPBuildProgress *progress) {
  ErrorStack *error_stack = error_stack_create();
  WMP *wmp =
      make_wmp_from_kwg_or_error(kwg, ld, num_threads, progress, error_stack);
  exit_if_no_wmp(wmp, error_stack);
  error_stack_destroy(error_stack);
  return wmp;
}

WMP *make_wmp_from_kwg(const KWG *kwg, const LetterDistribution *ld,
                       int num_threads) {
  return make_wmp_from_kwg_with_progress(kwg, ld, num_threads, NULL);
}

#endif // MAGPIE_BIG
