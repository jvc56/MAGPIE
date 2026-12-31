#include "big_build_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/config_defs.h"
#include "../src/def/wmp_defs.h"
#include "../src/ent/game.h"
#include "../src/ent/player.h"
#include "../src/ent/wmp.h"
#include "../src/impl/config.h"
#include "../src/impl/wmp_maker.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>

#ifdef MAGPIE_BIG

// Writes the wordmap of wmp_lexicon's words to the file that `lexicon` loads
// its own from, and loads `lexicon`.
static void assert_load_with_wordmap_of(const char *dir, const char *lexicon,
                                        const char *wmp_lexicon,
                                        error_code_t expected_status) {
  char *command = get_formatted_string("set -lex %s -wmp false", wmp_lexicon);
  Config *config = config_create_or_die(command);
  free(command);
  Game *game = config_game_create(config);
  WMP *wmp = make_wmp_from_kwg(player_get_kwg(game_get_player(game, 0)),
                               config_get_ld(config), 1);
  char *filename =
      get_formatted_string("%s/lexica/%s" WORDMAP_EXTENSION, dir, lexicon);
  ErrorStack *error_stack = error_stack_create();
  wmp_write_to_file(wmp, filename, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  command = get_formatted_string("set -path %s:%s -lex %s -wmp true", dir,
                                 DEFAULT_TEST_DATA_PATH, lexicon);
  assert_config_exec_status(config, command, expected_status);
  free(command);
  free(filename);
  wmp_destroy(wmp);
  game_destroy(game);
  config_destroy(config);
}

static void test_wordmap_of_other_lexicon(void) {
  char *dir = test_platform_make_temporary_directory("magpie_big_build_");
  char *lexica_dir = get_formatted_string("%s/lexica", dir);
  const int mkdir_result = cfile_mkdir(lexica_dir);
  assert(mkdir_result == 0);
  assert_load_with_wordmap_of(dir, "CSW21", "CSW21", ERROR_STATUS_SUCCESS);
  assert_load_with_wordmap_of(dir, "CSW21", "NWL20",
                              ERROR_STATUS_WMP_OTHER_LEXICON);
  test_platform_remove_directory_tree(dir);
  free(lexica_dir);
  free(dir);
}

static void test_contribute_is_refused(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp false");
  assert_config_exec_status(config, "contribute",
                            ERROR_STATUS_CONTRIBUTE_BIG_BUILD);
  config_destroy(config);
}

#endif // MAGPIE_BIG

static void test_settings_filename(void) {
  const bool has_normal_name =
      strings_equal(DEFAULT_SETTINGS_FILENAME, "settings.txt");
#ifdef MAGPIE_BIG
  assert(!has_normal_name);
#else
  assert(has_normal_name);
#endif
}

void test_big_build(void) {
  test_settings_filename();
#ifdef MAGPIE_BIG
  test_wordmap_of_other_lexicon();
  test_contribute_is_refused();
#endif
}
