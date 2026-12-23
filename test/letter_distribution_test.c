#include "letter_distribution_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/ent/data_filepaths.h"
#include "../src/ent/equity.h"
#include "../src/ent/letter_distribution.h"
#include "../src/impl/config.h"
#include "../src/util/io_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

void test_ld_score_order(void) {
  Config *config = config_create_or_die(
      "set -lex NWL20 -s1 score -s2 score -r1 all -r2 all -numplays 1");
  const LetterDistribution *ld = config_get_ld(config);
  int ld_size = ld_get_size(ld);

  Equity previous_score = 100000;
  for (int i = 0; i < ld_size; i++) {
    int score_order_index = ld_get_score_order(ld, i);
    assert(ld_get_score(ld, score_order_index) <= previous_score);
    previous_score = ld_get_score(ld, score_order_index);
  }
  config_destroy(config);
}

void test_ld_str_to_mls(void) {
  Config *nwl_config = config_create_or_die(
      "set -lex NWL20 -s1 score -s2 score -r1 all -r2 all -numplays 1");
  // Test case insensitive letter distribution loading
  load_and_exec_config_or_die(nwl_config, "set -ld EnGlIsH");
  const LetterDistribution *english_ld = config_get_ld(nwl_config);

  Config *disc_config = config_create_or_die(
      "set -lex DISC2 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  const LetterDistribution *catalan_ld = config_get_ld(disc_config);

  Config *osps_config =
      config_create_or_die("set -lex OSPS49 -wmp false -s1 equity -s2 equity "
                           "-r1 all -r2 all -numplays 1");
  const LetterDistribution *polish_ld = config_get_ld(osps_config);

  MachineLetter mls[4];
  int num_mls = ld_str_to_mls(english_ld, "??", false, mls, 4);
  assert(num_mls == 2);
  assert(mls[0] == 0);
  assert(mls[1] == 0);

  // english:
  MachineLetter emls[20];
  num_mls = ld_str_to_mls(english_ld, "ABZ", false, emls, 20);
  assert(num_mls == 3);
  assert(emls[0] == 1);
  assert(emls[1] == 2);
  assert(emls[2] == 26);

  // catalan:
  MachineLetter cmls[20];
  num_mls = ld_str_to_mls(catalan_ld, "A[l·l]O[QU]IMI[qu]ES", false, cmls, 20);
  assert(num_mls == 10);
  assert(cmls[0] == 1);
  assert(cmls[1] == get_blanked_machine_letter(13));
  assert(cmls[2] == 17);
  assert(cmls[3] == 19);
  assert(cmls[4] == 10);
  assert(cmls[5] == 14);
  assert(cmls[6] == 10);
  assert(cmls[7] == get_blanked_machine_letter(19));
  assert(cmls[8] == 6);
  assert(cmls[9] == 21);

  // Test consecutive multichar letters
  MachineLetter cmls2[20];
  num_mls =
      ld_str_to_mls(catalan_ld, "[L·L]ES[QU][qu]A[QU][qu]", false, cmls2, 20);
  assert(num_mls == 8);
  assert(cmls2[0] == 13);
  assert(cmls2[1] == 6);
  assert(cmls2[2] == 21);
  assert(cmls2[3] == 19);
  assert(cmls2[4] == get_blanked_machine_letter(19));
  assert(cmls2[5] == 1);
  assert(cmls2[6] == 19);
  assert(cmls2[7] == get_blanked_machine_letter(19));

  // Polish
  MachineLetter pmls[20];
  num_mls = ld_str_to_mls(polish_ld, "FGÓIŁHAŃ", false, pmls, 20);
  assert(num_mls == 8);
  assert(pmls[0] == 9);
  assert(pmls[1] == 10);
  assert(pmls[2] == 21);
  assert(pmls[3] == 12);
  assert(pmls[4] == 16);
  assert(pmls[5] == 11);
  assert(pmls[6] == 1);
  assert(pmls[7] == 19);

  num_mls = ld_str_to_mls(polish_ld, "ŻŚŻGÓI", false, pmls, 20);
  assert(num_mls == 6);
  assert(pmls[0] == 32);
  assert(pmls[1] == 25);
  assert(pmls[2] == 32);
  assert(pmls[3] == 10);
  assert(pmls[4] == 21);
  assert(pmls[5] == 12);

  MachineLetter imls[40];

  // Ensure allowing playthrough tiles works
  assert(ld_str_to_mls(english_ld, ".BDEF", true, imls, 40) == 5);
  assert(ld_str_to_mls(english_ld, ".B.D.E.F..", true, imls, 40) == 10);

  // Ensure invalid racks return -1
  // Invalid multichar strings
  assert(ld_str_to_mls(polish_ld, "ŻŚ[Ż]GÓI", true, imls, 40) == -1);
  assert(ld_str_to_mls(polish_ld, "Ż[ŚŻ]GÓI", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "A[ES]A", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "ABCD[ABCEFGH]EGD", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "[", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "]", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "[]", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "ABC[DE", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "ABCD]E", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "ABC[D]E", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "[L·L[QU]]ES", true, imls, 40) == -1);
  assert(ld_str_to_mls(catalan_ld, "[L·L]ES[QU][qu][]A[QU][qu]", true, imls,
                       40) == -1);
  assert(ld_str_to_mls(catalan_ld, "[L·L]ES[QU][qu]A[QU][qu", true, imls, 40) ==
         -1);

  // Invalid letters
  assert(ld_str_to_mls(english_ld, "2", true, imls, 40) == -1);
  assert(ld_str_to_mls(english_ld, "ABC9EFG", true, imls, 40) == -1);

  // Play through not allowed
  assert(ld_str_to_mls(english_ld, "AB.F", false, imls, 40) == -1);
  assert(ld_str_to_mls(english_ld, "BEHF.", false, imls, 40) == -1);
  assert(ld_str_to_mls(english_ld, ".BDEF", false, imls, 40) == -1);

  config_destroy(nwl_config);
  config_destroy(osps_config);
  config_destroy(disc_config);
}

void test_fast_str_to_mls(void) {
  Config *nwl_config = config_create_or_die(
      "set -lex NWL20 -s1 score -s2 score -r1 all -r2 all -numplays 1");
  load_and_exec_config_or_die(nwl_config, "set -ld EnGlIsH");
  const LetterDistribution *english_ld = config_get_ld(nwl_config);

  Config *disc_config = config_create_or_die(
      "set -lex DISC2 -s1 equity -s2 equity -r1 all -r2 all -numplays 1");
  const LetterDistribution *catalan_ld = config_get_ld(disc_config);

  Config *osps_config =
      config_create_or_die("set -lex OSPS49 -wmp false -s1 equity -s2 equity "
                           "-r1 all -r2 all -numplays 1");
  const LetterDistribution *polish_ld = config_get_ld(osps_config);

  // Initialize fast converters
  FastStringConverter fc_english;
  FastStringConverter fc_catalan;
  FastStringConverter fc_polish;
  fast_converter_init(&fc_english, english_ld);
  fast_converter_init(&fc_catalan, catalan_ld);
  fast_converter_init(&fc_polish, polish_ld);

  // Verify ASCII lookup table is populated correctly for English
  // A=1, B=2, ..., Z=26, ?=0
  assert(fc_english.ascii_to_ml['A'] == 1);
  assert(fc_english.ascii_to_ml['B'] == 2);
  assert(fc_english.ascii_to_ml['Z'] == 26);
  assert(fc_english.ascii_to_ml['?'] == 0);
  // Lowercase should map to blanked letters
  assert(fc_english.ascii_to_ml['a'] == get_blanked_machine_letter(1));
  assert(fc_english.ascii_to_ml['z'] == get_blanked_machine_letter(26));
  // Invalid characters should be INVALID_LETTER
  assert(fc_english.ascii_to_ml['1'] == INVALID_LETTER);
  assert(fc_english.ascii_to_ml['@'] == INVALID_LETTER);

  MachineLetter mls[4];
  MachineLetter mls_slow[4];
  int num_mls = fast_str_to_mls(&fc_english, "??", false, mls, 4);
  int num_mls_slow = ld_str_to_mls(english_ld, "??", false, mls_slow, 4);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 2);
  assert(mls[0] == mls_slow[0]);
  assert(mls[1] == mls_slow[1]);

  // English words - compare fast vs slow
  MachineLetter emls[20];
  MachineLetter emls_slow[20];
  num_mls = fast_str_to_mls(&fc_english, "ABZ", false, emls, 20);
  num_mls_slow = ld_str_to_mls(english_ld, "ABZ", false, emls_slow, 20);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 3);
  for (int ml_idx = 0; ml_idx < num_mls; ml_idx++) {
    assert(emls[ml_idx] == emls_slow[ml_idx]);
  }

  // Test blanked letters (lowercase)
  num_mls = fast_str_to_mls(&fc_english, "AbZ", false, emls, 20);
  num_mls_slow = ld_str_to_mls(english_ld, "AbZ", false, emls_slow, 20);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 3);
  for (int ml_idx = 0; ml_idx < num_mls; ml_idx++) {
    assert(emls[ml_idx] == emls_slow[ml_idx]);
  }

  // Catalan with multichar letters - fast path falls back to slow for non-ASCII
  MachineLetter cmls[20];
  MachineLetter cmls_slow[20];
  num_mls =
      fast_str_to_mls(&fc_catalan, "A[l·l]O[QU]IMI[qu]ES", false, cmls, 20);
  num_mls_slow =
      ld_str_to_mls(catalan_ld, "A[l·l]O[QU]IMI[qu]ES", false, cmls_slow, 20);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 10);
  for (int ml_idx = 0; ml_idx < num_mls; ml_idx++) {
    assert(cmls[ml_idx] == cmls_slow[ml_idx]);
  }

  // Test consecutive multichar letters
  MachineLetter cmls2[20];
  MachineLetter cmls2_slow[20];
  num_mls = fast_str_to_mls(&fc_catalan, "[L·L]ES[QU][qu]A[QU][qu]", false,
                            cmls2, 20);
  num_mls_slow = ld_str_to_mls(catalan_ld, "[L·L]ES[QU][qu]A[QU][qu]", false,
                               cmls2_slow, 20);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 8);
  for (int ml_idx = 0; ml_idx < num_mls; ml_idx++) {
    assert(cmls2[ml_idx] == cmls2_slow[ml_idx]);
  }

  // Polish with UTF-8 characters
  MachineLetter pmls[20];
  MachineLetter pmls_slow[20];
  num_mls = fast_str_to_mls(&fc_polish, "FGÓIŁHAŃ", false, pmls, 20);
  num_mls_slow = ld_str_to_mls(polish_ld, "FGÓIŁHAŃ", false, pmls_slow, 20);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 8);
  for (int ml_idx = 0; ml_idx < num_mls; ml_idx++) {
    assert(pmls[ml_idx] == pmls_slow[ml_idx]);
  }

  num_mls = fast_str_to_mls(&fc_polish, "ŻŚŻGÓI", false, pmls, 20);
  num_mls_slow = ld_str_to_mls(polish_ld, "ŻŚŻGÓI", false, pmls_slow, 20);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 6);
  for (int ml_idx = 0; ml_idx < num_mls; ml_idx++) {
    assert(pmls[ml_idx] == pmls_slow[ml_idx]);
  }

  MachineLetter imls[40];
  MachineLetter imls_slow[40];

  // Playthrough tiles
  num_mls = fast_str_to_mls(&fc_english, ".BDEF", true, imls, 40);
  num_mls_slow = ld_str_to_mls(english_ld, ".BDEF", true, imls_slow, 40);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 5);

  num_mls = fast_str_to_mls(&fc_english, ".B.D.E.F..", true, imls, 40);
  num_mls_slow = ld_str_to_mls(english_ld, ".B.D.E.F..", true, imls_slow, 40);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 10);

  num_mls = fast_str_to_mls(&fc_english, ".BDEF", true, imls, 40);
  num_mls_slow = ld_str_to_mls(english_ld, ".BDEF", true, imls_slow, 40);
  assert(num_mls == num_mls_slow);
  assert(num_mls == 5);

  // Invalid multichar strings - should return -1
  assert(fast_str_to_mls(&fc_polish, "ŻŚ[Ż]GÓI", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_polish, "Ż[ŚŻ]GÓI", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "A[ES]A", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "ABCD[ABCEFGH]EGD", true, imls, 40) ==
         -1);
  assert(fast_str_to_mls(&fc_catalan, "[", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "]", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "[]", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "ABC[DE", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "ABCD]E", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "ABC[D]E", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "[L·L[QU]]ES", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "[L·L]ES[QU][qu][]A[QU][qu]", true, imls,
                         40) == -1);
  assert(fast_str_to_mls(&fc_catalan, "[L·L]ES[QU][qu]A[QU][qu", true, imls,
                         40) == -1);

  // Invalid letters
  assert(fast_str_to_mls(&fc_english, "2", true, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_english, "ABC9EFG", true, imls, 40) == -1);

  // Play through not allowed
  assert(fast_str_to_mls(&fc_english, "AB.F", false, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_english, "BEHF.", false, imls, 40) == -1);
  assert(fast_str_to_mls(&fc_english, ".BDEF", false, imls, 40) == -1);

  config_destroy(nwl_config);
  config_destroy(osps_config);
  config_destroy(disc_config);
}

// Every per-letter array has room for MAX_ALPHABET_SIZE letters. A file with
// more rows was loaded without complaint and written past all of them (from
// `createdata klv`, on a distribution a birdtest server builds from); it is
// refused, before any row is read.
static void test_a_distribution_past_the_alphabet_limit_is_refused(void) {
  const char *data_path = DEFAULT_TEST_DATA_PATH;
  ErrorStack *error_stack = error_stack_create();
  char *path = data_filepaths_get_writable_filename(
      data_path, "toomanyletters", DATA_FILEPATH_TYPE_LD, error_stack);
  assert(error_stack_is_empty(error_stack));
  FILE *stream = cfile_open(path, "we", false);
  assert(stream);
  for (int i = 0; i <= MAX_ALPHABET_SIZE; i++) {
    (void)fprintf(stream, "%c,%c,1,1,0\n", 'A' + i % 26, 'a' + i % 26);
  }
  (void)fclose(stream);

  const LetterDistribution *ld =
      ld_create(data_path, "toomanyletters", error_stack);
  // Removed before asserting, so a failure does not leave it in testdata.
  delete_file(path);
  free(path);
  assert(ld == NULL);
  assert(error_stack_top(error_stack) == ERROR_STATUS_LD_INVALID_ROW);

  error_stack_destroy(error_stack);
}

// A distribution row MAGPIE cannot hold is refused: a count past a byte (256
// read as none; a negative one sized the bag wrong and wrote past it), and a
// letter past its buffer (copied without its terminator, into the next
// row's).
static void test_a_row_past_what_magpie_holds_is_refused(void) {
  const char *data_path = DEFAULT_TEST_DATA_PATH;
  const char *rows[] = {"A,a,256,1,1\nB,b,1,1,0\n", "A,a,-1,1,1\nB,b,1,1,0\n",
                        "ABCDEF,abcdef,1,1,1\nB,b,1,1,0\n",
                        "A,a,1,1,1,AAAAAA,a\nB,b,1,1,0,B,b\n"};
  for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
    ErrorStack *error_stack = error_stack_create();
    char *path = data_filepaths_get_writable_filename(
        data_path, "rowpastlimit", DATA_FILEPATH_TYPE_LD, error_stack);
    assert(error_stack_is_empty(error_stack));
    FILE *stream = cfile_open(path, "we", false);
    assert(stream);
    (void)fputs(rows[i], stream);
    (void)fclose(stream);
    const LetterDistribution *ld =
        ld_create(data_path, "rowpastlimit", error_stack);
    delete_file(path);
    free(path);
    assert(ld == NULL);
    assert(error_stack_top(error_stack) == ERROR_STATUS_LD_INVALID_ROW);
    error_stack_destroy(error_stack);
  }
}

// Each combined British and American list is English, as its two parts are,
// whatever the case of its name.
static void test_combined_lexicon_names_are_english(void) {
  const char *const lexicon_names[] = {"SOWPODS91", "SOWPODS99", "sowpods95",
                                       "OSW3", "OSPD2"};
  const int number_of_names = sizeof(lexicon_names) / sizeof(lexicon_names[0]);
  for (int name_idx = 0; name_idx < number_of_names; name_idx++) {
    ErrorStack *error_stack = error_stack_create();
    assert(ld_get_type_from_lex_name(lexicon_names[name_idx], error_stack) ==
           LD_TYPE_ENGLISH);
    assert(error_stack_is_empty(error_stack));
    error_stack_destroy(error_stack);
  }
}

void test_ld(void) {
  test_combined_lexicon_names_are_english();
  test_ld_score_order();
  test_a_row_past_what_magpie_holds_is_refused();
  test_a_distribution_past_the_alphabet_limit_is_refused();
  test_ld_str_to_mls();
  test_fast_str_to_mls();
}