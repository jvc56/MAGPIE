#include "big_build_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/bit_rack_defs.h"
#include "../src/def/config_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/wmp_defs.h"
#include "../src/ent/bit_rack.h"
#include "../src/ent/conversion_results.h"
#include "../src/ent/game.h"
#include "../src/ent/player.h"
#include "../src/ent/wmp.h"
#include "../src/impl/cmd_api.h"
#include "../src/impl/cmd_api_wmp.h"
#include "../src/impl/config.h"
#include "../src/impl/convert.h"
#include "../src/impl/wmp_maker.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef MAGPIE_BIG

enum {
  BIG_BUILD_TEST_NUM_BUCKETS = 1 << 12,
};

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

// Making a wordmap with the letter distribution of another alphabet is an
// error, which leaves no file.
static void test_convert_with_other_letters(void) {
  char *dir = test_platform_make_temporary_directory("magpie_big_build_");
  char *lexica_dir = get_formatted_string("%s/lexica", dir);
  const int mkdir_result = cfile_mkdir(lexica_dir);
  assert(mkdir_result == 0);
  char *data_paths = get_formatted_string("%s:%s", dir, DEFAULT_TEST_DATA_PATH);
  char *filename =
      get_formatted_string("%s/OSPS49" WORDMAP_EXTENSION, lexica_dir);
  ConversionArgs args = {
      .conversion_type_string = "dawg2wordmap",
      .data_paths = data_paths,
      .input_and_output_name = "OSPS49",
      .ld_name = "english",
      .num_threads = 1,
  };
  ConversionResults *conversion_results = conversion_results_create();
  ErrorStack *error_stack = error_stack_create();
  convert(&args, conversion_results, error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_WMP_DIFFERENT_LETTERS);
  assert(!cfile_access(filename, CFILE_ACCESS_EXISTS));
  error_stack_reset(error_stack);
  args.ld_name = "polish";
  convert(&args, conversion_results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(cfile_access(filename, CFILE_ACCESS_EXISTS));
  error_stack_destroy(error_stack);
  conversion_results_destroy(conversion_results);
  free(filename);
  free(data_paths);
  test_platform_remove_directory_tree(dir);
  free(lexica_dir);
  free(dir);
}

// A wordmap knows the letter distribution it was made with, and is installed
// only with that one.
static void test_install_with_other_letter_distribution(void) {
  Magpie *mp = magpie_create(DEFAULT_TEST_DATA_PATH);
  cmd_exit_code status =
      magpie_run_sync(mp, "set -lex CSW21 -ld english -wmp false");
  assert(status == MAGPIE_SUCCESS);
  WMP *wmp = cmd_api_build_wmp(mp, 1, NULL);
  assert(wmp);
  status = magpie_run_sync(mp, "set -ld english_super");
  assert(status == MAGPIE_SUCCESS);
  bool installed = cmd_api_install_wmp(mp, wmp);
  assert(!installed);
  assert(magpie_has_error(mp));
  free(magpie_get_and_clear_error(mp));
  status = magpie_run_sync(mp, "set -ld english");
  assert(status == MAGPIE_SUCCESS);
  installed = cmd_api_install_wmp(mp, wmp);
  assert(installed);
  magpie_destroy(mp);
}

// Every letter moves a rack to another bucket, those of the highest bits of
// each word of a BitRack too.
static void test_bucket_index_uses_every_letter(void) {
  const BitRack empty = bit_rack_create_empty();
  const uint32_t empty_bucket =
      bit_rack_get_bucket_index(&empty, BIG_BUILD_TEST_NUM_BUCKETS);
  for (int ml = 0; ml < BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    BitRack bit_rack = bit_rack_create_empty();
    bit_rack_add_letter(&bit_rack, (MachineLetter)ml);
    const uint32_t bucket =
        bit_rack_get_bucket_index(&bit_rack, BIG_BUILD_TEST_NUM_BUCKETS);
    assert(bucket < BIG_BUILD_TEST_NUM_BUCKETS);
    assert(bucket != empty_bucket);
  }
}

#endif // MAGPIE_BIG

// The files that a data directory holds for the normal build and for big ones.
static void test_filenames(void) {
  const bool has_normal_settings =
      strings_equal(DEFAULT_SETTINGS_FILENAME, "settings.txt");
  const bool has_normal_manifest =
      strings_equal(AUTO_TABLE_MANIFEST_FILENAME, "auto_tables.txt");
#ifdef MAGPIE_BIG
  assert(!has_normal_settings);
  assert(!has_normal_manifest);
#else
  assert(has_normal_settings);
  assert(has_normal_manifest);
#endif
}

void test_big_build(void) {
  test_filenames();
#ifdef MAGPIE_BIG
  test_wordmap_of_other_lexicon();
  test_contribute_is_refused();
  test_convert_with_other_letters();
  test_install_with_other_letter_distribution();
  test_bucket_index_uses_every_letter();
#endif
}
