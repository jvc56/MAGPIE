#ifndef LEXICON_LANGUAGES_H
#define LEXICON_LANGUAGES_H

#include "../def/letter_distribution_defs.h"

// A lexicon's letter distribution comes from its name's prefix (CSW, RD,
// NSF...: ld_get_type_from_lex_name), which a lexicon imported from a word
// list need not have. Its distribution is registered here instead, for the
// whole process, from the <lexicon>.language file beside its word graph
// (engine_dispatch.c), and a registered lexicon takes it whatever its name.

// Registers `lexicon` (a bare name, no path or extension) as in `ld_type`;
// LD_TYPE_UNKNOWN takes it off. Past the most there can be, it is dropped.
void lexicon_languages_set(const char *lexicon, ld_t ld_type);

// The distribution registered for `lexicon`, or LD_TYPE_UNKNOWN.
ld_t lexicon_languages_get(const char *lexicon);

#endif
