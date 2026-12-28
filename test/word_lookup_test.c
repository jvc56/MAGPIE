#include "word_lookup_test.h"

#include "../src/def/cmd_api_defs.h"
#include "../src/impl/engine_dispatch.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>

static void assert_words_reply(MagpieEngine *engine, const char *letters,
                               const char *mode, const char *expected,
                               bool present) {
  char *request = get_formatted_string(
      "{\"id\":7,\"type\":\"words\",\"lexicon\":\"CSW21\",\"letters\":\"%s\","
      "\"mode\":\"%s\"}",
      letters, mode);
  char *reply = magpie_engine_request(engine, request);
  assert(reply);
  if (has_substring(reply, expected) != present) {
    log_fatal("the reply to %s %s %s: %s", request, present ? "lacks" : "has",
              expected, reply);
  }
  free(reply);
  free(request);
}

void test_word_lookup(void) {
  MagpieEngine *engine = magpie_engine_create(DEFAULT_TEST_DATA_PATH);
  // Each word with its hooks and inner hooks.
  assert_words_reply(engine, "CARE", "anagrams",
                     "{\"word\":\"CARE\",\"length\":4,"
                     "\"frontHooks\":[\"S\"],"
                     "\"backHooks\":[\"D\",\"R\",\"S\",\"T\",\"X\"],"
                     "\"innerFront\":true,\"innerBack\":true}",
                     true);
  assert_words_reply(engine, "CAER", "anagrams", "{\"word\":\"RACE\"", true);
  assert_words_reply(engine, "IQ", "anagrams",
                     "{\"word\":\"QI\",\"length\":2,\"frontHooks\":[],"
                     "\"backHooks\":[\"N\",\"S\"],\"innerFront\":false,"
                     "\"innerBack\":false}",
                     true);
  // The letters themselves aren't checked as a word.
  assert_words_reply(engine, "CARE", "anagrams", "\"valid\"", false);
  // Anagrams use every letter, in DAWG order.
  assert_words_reply(engine, "AEINRST", "anagrams", "\"word\":\"RETAINS\"",
                     true);
  assert_words_reply(engine, "AEINRST", "anagrams", "\"word\":\"STEARIN\"",
                     true);
  assert_words_reply(engine, "AEINRST", "anagrams", "\"word\":\"STAIN\"",
                     false);
  // Subanagrams also use fewer, two or more.
  assert_words_reply(engine, "AEINRST", "subanagrams", "\"word\":\"STAIN\"",
                     true);
  assert_words_reply(engine, "CAT", "subanagrams", "\"word\":\"AT\"", true);
  // A blank's letter is lower case.
  assert_words_reply(engine, "QI?", "anagrams", "\"word\":\"QIs\"", true);
  // No words.
  assert_words_reply(engine, "QQ", "anagrams", "\"words\":[]", true);
  // Letters the lexicon lacks, and too many.
  assert_words_reply(engine, "QI1", "anagrams", "\"error\"", true);
  assert_words_reply(engine, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "anagrams",
                     "\"error\"", true);
  assert_words_reply(engine, "QI", "build", "\"error\"", true);
  // Many blanks stop at the most words a reply lists.
  assert_words_reply(engine, "??????", "subanagrams", "\"truncated\":true",
                     true);
  magpie_engine_destroy(engine);
}
