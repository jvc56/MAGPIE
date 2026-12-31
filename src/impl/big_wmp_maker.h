#ifndef BIG_WMP_MAKER_H
#define BIG_WMP_MAKER_H

#include "../ent/big_wmp.h"
#include "../ent/dictionary_word.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../util/io_util.h"

// The words must differ from each other, but may be in any order. Returns NULL
// and pushes an error if ld has too many letters.
BigWMP *make_big_wmp_from_words(const DictionaryWordList *words,
                                const LetterDistribution *ld,
                                ErrorStack *error_stack);
BigWMP *make_big_wmp_from_kwg(const KWG *kwg, const LetterDistribution *ld,
                              ErrorStack *error_stack);

#endif
