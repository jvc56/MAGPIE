#include "arena_client_test.h"

#include "../src/impl/arena_client.h"
#include "../src/util/io_util.h"
#include "../src/util/json.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static void assert_bad_settings(const char *text) {
  ErrorStack *error_stack = error_stack_create();
  assert(arena_settings_parse(text, "a file", error_stack) == NULL);
  assert(error_stack_top(error_stack) == ERROR_STATUS_ARENA_SETTINGS);
  error_stack_destroy(error_stack);
}

static void test_arena_settings(void) {
  ErrorStack *error_stack = error_stack_create();
  ArenaSettings *settings = arena_settings_parse(
      "# where\nserver https://arena.example\napikey  abc \r\n\nversion 2\n"
      "worker w1\nlexica NWL23,CSW24\nvariants classic,wordsmog\n"
      "thinking false\nmachine false\n",
      "a file", error_stack);
  assert(error_stack_is_empty(error_stack));
  assert_strings_equal(settings->server_url, "https://arena.example");
  assert_strings_equal(settings->api_key, "abc");
  assert_strings_equal(settings->version, "2");
  assert_strings_equal(settings->worker, "w1");
  assert_strings_equal(settings->lexica, "NWL23,CSW24");
  assert_strings_equal(settings->variants, "classic,wordsmog");
  assert(!settings->shows_thinking);
  assert(!settings->shows_machine);
  arena_settings_destroy(settings);

  settings = arena_settings_parse("server http://127.0.0.1:8080\napikey k\n",
                                  "a file", error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(!settings->version && !settings->worker && !settings->lexica);
  assert_strings_equal(settings->variants, "classic");
  assert(settings->shows_thinking);
  assert(settings->shows_machine);
  arena_settings_destroy(settings);
  error_stack_destroy(error_stack);

  assert_bad_settings("");
  assert_bad_settings("server https://arena.example\n");
  assert_bad_settings("apikey k\n");
  assert_bad_settings("server https://arena.example\napikey k\nspeed 3\n");
  assert_bad_settings("server https://arena.example\napikey k\nthinking 3\n");
  assert_bad_settings("server https://arena.example\napikey k l\n");
  // The key would go out unencrypted.
  assert_bad_settings("server http://arena.example\napikey k\n");
  assert_bad_settings("server http://127.0.0.1.example\napikey k\n");
  assert_bad_settings("server http://localhost:80@example\napikey k\n");
}

static void test_arena_plain_names(void) {
  assert(arena_is_plain_name("CSW24"));
  assert(arena_is_plain_name("a-b_c+d.e"));
  assert(!arena_is_plain_name(NULL));
  assert(!arena_is_plain_name(""));
  assert(!arena_is_plain_name("../x"));
  assert(!arena_is_plain_name("a/b"));
  assert(!arena_is_plain_name("a b"));
}

#define ARENA_TEST_RULES                                                       \
  "\"rules\":{\"variant\":\"classic\",\"lexicon\":\"NWL23\",\"letters\":"      \
  "\"english\",\"layout\":\"standard15\",\"challenge\":\"double\"},"

static void assert_gcg(const char *view_json, int num_events,
                       const char *expected_lines) {
  ErrorStack *error_stack = error_stack_create();
  JsonValue *view = json_parse(view_json, error_stack);
  assert(error_stack_is_empty(error_stack));
  char *gcg = arena_write_gcg(view, num_events, error_stack);
  assert(error_stack_is_empty(error_stack));
  const char *lines = strstr(gcg, "#tile-distribution english\n");
  assert(lines);
  assert_strings_equal(lines + strlen("#tile-distribution english\n"),
                       expected_lines);
  free(gcg);
  json_destroy(view);
  error_stack_destroy(error_stack);
}

static void test_arena_gcg(void) {
  // Seat 1 asks: it sees its own racks, and of its opponent's only how many
  // tiles there are.
  const char *view =
      "{" ARENA_TEST_RULES
      "\"seat\":1,\"in_bag\":77,\"tiles\":[7,7],\"events\":["
      "{\"seat\":0,\"type\":\"move\",\"move\":\"8D.TINGE\",\"score\":14,"
      "\"total\":14},"
      "{\"seat\":1,\"type\":\"move\",\"move\":\"9C.QXv\",\"rack\":\"AEQXV?I\","
      "\"score\":40,\"total\":40},"
      "{\"seat\":0,\"type\":\"challenge\",\"success\":true,\"invalid\":"
      "[\"QXV\"],\"total\":0},"
      "{\"seat\":0,\"type\":\"move\",\"move\":\"ex.3\",\"score\":0,"
      "\"total\":14},"
      "{\"seat\":1,\"type\":\"move\",\"move\":\"F6.VI(N)E\",\"rack\":"
      "\"AEQXV?I\",\"score\":7,\"total\":7},"
      "{\"seat\":0,\"type\":\"challenge\",\"success\":false,\"bonus\":0,"
      "\"turn_lost\":true,\"total\":14},"
      "{\"seat\":1,\"type\":\"move\",\"move\":\"pass\",\"rack\":\"AQX?RST\","
      "\"score\":0,\"total\":7}]}";
  // 77 in the bag, 14 on the racks and 8 on the board: a bag of 85 at first.
  assert_gcg(view, 7,
             ">p1: _______ 8D TINGE +14 14\n"
             ">p2: AEQXV?I 9C QXv +40 40\n"
             ">p2: AEQXV?I -- -40 0\n"
             ">p1: _______ -3 +0 14\n"
             ">p2: AEQXV?I F6 VI.E +7 7\n"
             ">p1: _______ - +0 14\n"
             ">p2: AQX?RST - +0 7\n");
  assert_gcg(view, 1, ">p1: _______ 8D TINGE +14 14\n");
  assert_gcg(view, 0, "");

  // Seat 0 played its last tiles, with one tile for seat 1 to draw before.
  assert_gcg("{" ARENA_TEST_RULES
             "\"seat\":1,\"in_bag\":0,\"tiles\":[5,4],\"events\":["
             "{\"seat\":1,\"type\":\"move\",\"move\":\"8G.CAT\",\"rack\":"
             "\"CATSDOG\",\"score\":10,\"total\":10},"
             "{\"seat\":0,\"type\":\"challenge\",\"success\":false,\"bonus\":5,"
             "\"turn_lost\":false,\"total\":15},"
             "{\"seat\":0,\"type\":\"move\",\"move\":\"9H.AB\",\"score\":6,"
             "\"total\":6}]}",
             3,
             ">p2: CATSDOG 8G CAT +10 10\n"
             ">p2: ____ (challenge) +5 15\n"
             ">p1: _______ 9H AB +6 6\n");

  // Tiles of several letters are one tile each.
  assert_gcg(
      "{" ARENA_TEST_RULES
      "\"seat\":0,\"in_bag\":80,\"tiles\":[7,7],\"events\":["
      "{\"seat\":0,\"type\":\"move\",\"move\":\"8G.[CH]A([RR]\xC3\x91)O\""
      ",\"rack\":\"[CH]AO\",\"score\":9,\"total\":9}]}",
      1, ">p1: [CH]AO 8G [CH]A..O +9 9\n");

  // A name with more than a name in it goes no further.
  ErrorStack *error_stack = error_stack_create();
  JsonValue *bad = json_parse(
      "{\"rules\":{\"variant\":\"classic\",\"letters\":\"english\\n#x\","
      "\"layout\":\"standard15\"},\"events\":[]}",
      error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(arena_write_gcg(bad, 0, error_stack) == NULL);
  assert(error_stack_top(error_stack) == ERROR_STATUS_ARENA_SERVER_ERROR);
  json_destroy(bad);
  error_stack_destroy(error_stack);
}

void test_arena_client(void) {
  test_arena_settings();
  test_arena_plain_names();
  test_arena_gcg();
}
