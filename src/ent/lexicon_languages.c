#include "lexicon_languages.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../def/letter_distribution_defs.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>

enum {
  // The most lexica imported from word lists that the process knows.
  MAX_REGISTERED_LEXICA = 128,
  // The longest lexicon name registered, with its terminator.
  MAX_REGISTERED_NAME_BYTES = 64,
};

typedef struct RegisteredLexicon {
  char name[MAX_REGISTERED_NAME_BYTES];
  ld_t ld_type;
} RegisteredLexicon;

static RegisteredLexicon registered[MAX_REGISTERED_LEXICA];
static int registered_count = 0;
// Whether any is registered, so a process with none never locks.
static atomic_bool any_registered = false;
static cpthread_mutex_t registered_mutex = CPTHREAD_MUTEX_INITIALIZER;

// The slot holding `lexicon`, or -1. The mutex is held.
static int registered_index(const char *lexicon) {
  for (int lexicon_idx = 0; lexicon_idx < registered_count; lexicon_idx++) {
    if (strcmp(registered[lexicon_idx].name, lexicon) == 0) {
      return lexicon_idx;
    }
  }
  return -1;
}

void lexicon_languages_set(const char *lexicon, ld_t ld_type) {
  if (!lexicon || strlen(lexicon) >= MAX_REGISTERED_NAME_BYTES) {
    return;
  }
  cpthread_mutex_lock(&registered_mutex);
  const int index = registered_index(lexicon);
  if (ld_type == LD_TYPE_UNKNOWN) {
    if (index >= 0) {
      registered[index] = registered[--registered_count];
    }
  } else if (index >= 0) {
    registered[index].ld_type = ld_type;
  } else if (registered_count < MAX_REGISTERED_LEXICA) {
    RegisteredLexicon *entry = &registered[registered_count++];
    memcpy(entry->name, lexicon, strlen(lexicon) + 1);
    entry->ld_type = ld_type;
  }
  atomic_store(&any_registered, registered_count > 0);
  cpthread_mutex_unlock(&registered_mutex);
}

ld_t lexicon_languages_get(const char *lexicon) {
  if (!lexicon || !atomic_load(&any_registered)) {
    return LD_TYPE_UNKNOWN;
  }
  cpthread_mutex_lock(&registered_mutex);
  const int index = registered_index(lexicon);
  const ld_t ld_type = index >= 0 ? registered[index].ld_type : LD_TYPE_UNKNOWN;
  cpthread_mutex_unlock(&registered_mutex);
  return ld_type;
}
