#include "big_wmp_adapter.h"

#include "../def/board_defs.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "big_wmp.h"
#include "data_filepaths.h"
#include "wmp.h"
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef MAGPIE_BIG

const WMPEntry wmp_entry_may_have_words = {0};

// Counted across every thread that makes a WMP.
static atomic_uint_fast64_t wmps_created = 0;

WMP *wmp_create_from_big_wmp(BigWMP *big_wmp, const char *name) {
  WMP *wmp = calloc_or_die(1, sizeof(WMP));
  wmp->name = name ? string_duplicate(name) : NULL;
  wmp->kwg_hash = big_wmp->kwg_hash;
  wmp->board_dim = BOARD_DIM;
  wmp->instance_id = atomic_fetch_add(&wmps_created, 1) + 1;
  wmp->big_wmp = big_wmp;
  return wmp;
}

WMP *wmp_create(const char *data_paths, const char *wmp_name,
                ErrorStack *error_stack) {
  char *filename = data_filepaths_get_readable_filename(
      data_paths, wmp_name, DATA_FILEPATH_TYPE_WORDMAP, error_stack);
  BigWMP *big_wmp = NULL;
  if (error_stack_is_empty(error_stack)) {
    big_wmp = big_wmp_create_from_file(filename, NULL, error_stack);
  }
  free(filename);
  return big_wmp ? wmp_create_from_big_wmp(big_wmp, wmp_name) : NULL;
}

void wmp_destroy(WMP *wmp) {
  if (!wmp) {
    return;
  }
  free(wmp->name);
  big_wmp_destroy(wmp->big_wmp);
  free(wmp);
}

void wmp_write_to_file(const WMP *wmp, const char *filename,
                       ErrorStack *error_stack) {
  big_wmp_write(wmp->big_wmp, filename, error_stack);
}

#endif // MAGPIE_BIG
