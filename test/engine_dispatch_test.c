#include "engine_dispatch_test.h"

#include "../src/compat/ctime.h"
#include "../src/def/board_defs.h"
#include "../src/impl/engine_dispatch.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

enum {
  // A sim this test starts finishes or is stopped well before this.
  ENGINE_TEST_POLL_LIMIT = 6000,
};

static const char *const ENGINE_TEST_GAME =
    "#character-encoding UTF-8\n"
    "#lexicon CSW21\n"
    "#player1 alice Alice Liddell\n"
    "#player2 bob Bob\n"
    ">alice: AEINRST 8D RETAINS +66 66\n";

static char *engine_request(MagpieEngine *engine, const char *json) {
  char *reply = magpie_engine_request(engine, json);
  assert(reply);
  return reply;
}

static void assert_reply_has(MagpieEngine *engine, const char *json,
                             const char *expected) {
  char *reply = engine_request(engine, json);
  if (!has_substring(reply, expected)) {
    log_fatal("reply to %s lacks %s: %s", json, expected, reply);
  }
  free(reply);
}

// A JSON request with the game record as its "gcg" field.
static char *request_with_game(const char *before, const char *after) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, before);
  string_builder_add_string(sb, ",\"gcg\":");
  string_builder_add_json_string(sb, ENGINE_TEST_GAME);
  string_builder_add_string(sb, after);
  return string_builder_dump_and_destroy(sb, NULL);
}

// Polls until the analysis finishes, and returns its finished event.
static char *poll_until_finished(MagpieEngine *engine, bool *saw_snapshot) {
  for (int poll_idx = 0; poll_idx < ENGINE_TEST_POLL_LIMIT; poll_idx++) {
    char *events = magpie_engine_poll(engine);
    assert(events[0] == '[');
    if (has_substring(events, "\"event\":\"snapshot\"")) {
      *saw_snapshot = true;
    }
    if (has_substring(events, "\"event\":\"finished\"")) {
      return events;
    }
    free(events);
    ctime_nap(0.05);
  }
  log_fatal("the analysis did not finish");
  return NULL;
}

static void test_engine_requests(MagpieEngine *engine) {
  assert_reply_has(engine, "{\"id\":1,\"type\":\"hello\"}", "\"protocol\":1");
  assert_reply_has(engine, "not json", "\"error\":");
  assert_reply_has(engine, "{\"id\":2,\"type\":\"nothing\"}",
                   "{\"id\":2,\"error\":");
  assert_reply_has(engine, "{\"id\":3,\"type\":\"lexica\"}",
                   "{\"name\":\"CSW21\",\"distribution\":\"english\"");
  assert_reply_has(
      engine, "{\"id\":4,\"type\":\"configure\",\"threads\":2,\"wmp\":\"x\"}",
      "\"error\":");
  assert_reply_has(engine,
                   "{\"id\":4,\"type\":\"configure\",\"threads\":2,"
                   "\"inference\":false}",
                   "{\"id\":4}");

  assert_reply_has(
      engine, "{\"id\":3,\"type\":\"distribution\",\"lexicon\":\"CSW21\"}",
      "{\"letter\":\"?\",\"blank\":\"\",\"count\":2,\"score\":0,"
      "\"vowel\":false},{\"letter\":\"A\",\"blank\":\"a\",\"count\":9,"
      "\"score\":1,\"vowel\":true}");
  assert_reply_has(engine,
                   "{\"id\":3,\"type\":\"distribution\",\"lexicon\":\"../x\"}",
                   "\"error\":");

  char *header = request_with_game("{\"id\":5,\"type\":\"gcgHeader\"",
                                   ",\"fallbackLexicon\":\"NWL23\"}");
  assert_reply_has(engine, header,
                   "\"lexicon\":\"CSW21\",\"lexiconFromHeader\":true");
  assert_reply_has(engine, header,
                   "{\"nickname\":\"alice\",\"name\":\"Alice Liddell\"}");
  free(header);
  assert_reply_has(
      engine,
      "{\"id\":6,\"type\":\"gcgHeader\",\"gcg\":\"#player1 a A\\n\","
      "\"fallbackLexicon\":\"NWL23\"}",
      "\"lexicon\":\"NWL23\",\"lexiconFromHeader\":false");

  char *import = request_with_game(
      "{\"id\":7,\"type\":\"game\",\"action\":\"import\",\"lexicon\":\"CSW21\"",
      "}");
  assert_reply_has(engine, import, "3RETAINS5/");
  free(import);
  char *commit = request_with_game(
      "{\"id\":8,\"type\":\"game\",\"action\":\"commit\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"move\":\"9C OUTSIDE\"",
      "}");
  assert_reply_has(engine, commit, "\"score\":");
  free(commit);
  // A move needs its tiles on the rack: with none given, the record's.
  char *unknown_rack_commit = request_with_game(
      "{\"id\":8,\"type\":\"game\",\"action\":\"commit\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"\",\"move\":\"9C OUTSIDE\"",
      "}");
  assert_reply_has(engine, unknown_rack_commit, "are not on the rack");
  free(unknown_rack_commit);
  assert_reply_has(engine,
                   "{\"id\":9,\"type\":\"game\",\"action\":\"fly\","
                   "\"lexicon\":\"CSW21\",\"gcg\":\"\"}",
                   "\"error\":");

  char *generate = request_with_game(
      "{\"id\":10,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":5",
      "}");
  char *moves = engine_request(engine, generate);
  free(generate);
  assert(has_substring(moves, "\"rack\":\"DEIQUZ?\""));
  assert(has_substring(moves, "\"type\":\"place\""));
  assert(has_substring(moves, "\"tiles\":["));
  int move_count = 0;
  for (const char *cursor = strstr(moves, "\"ucgi\":"); cursor;
       cursor = strstr(cursor + 1, "\"ucgi\":")) {
    move_count++;
  }
  assert(move_count == 5);
  free(moves);
  char *no_rack = request_with_game(
      "{\"id\":11,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"\"",
      "}");
  assert_reply_has(engine, no_rack, "\"error\":");
  free(no_rack);
  char *injected = request_with_game(
      "{\"id\":12,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"ABC -threads 9\"",
      "}");
  assert_reply_has(engine, injected, "\"error\":");
  free(injected);
}

static void test_engine_sim(MagpieEngine *engine) {
  char *events = magpie_engine_poll(engine);
  assert(strings_equal(events, "[]"));
  free(events);

  char *analyze = request_with_game(
      "{\"id\":20,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":200,\"seed\":3",
      "}");
  assert_reply_has(engine, analyze, "{\"id\":20,\"started\":true}");
  // Game requests run beside it.
  char *generate = request_with_game(
      "{\"id\":21,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"AEEGLNR\",\"count\":3",
      "}");
  assert_reply_has(engine, generate, "\"moves\":[{");
  free(generate);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  assert(has_substring(finished, "\"id\":20"));
  assert(has_substring(finished, "\"stopped\":false"));
  assert(has_substring(finished, "\"winPct\":"));
  assert(!has_substring(finished, "\"error\":"));
  free(finished);
  events = magpie_engine_poll(engine);
  assert(strings_equal(events, "[]"));
  free(events);
  // Both the game context (generate) and the analysis handle (the sim)
  // hold CSW21 now.
  assert_reply_has(engine, "{\"id\":25,\"type\":\"loadedLexica\"}",
                   "\"lexica\":[\"CSW21\"]");

  // A time limit that counts the inference: the sim reports how long the
  // inference took, and the two together keep to about the limit.
  char *timed = request_with_game(
      "{\"id\":24,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":100000000,\"seconds\":1,\"seed\":3,\"inference\":true,"
      "\"timeLimitIncludesInference\":true",
      "}");
  assert_reply_has(engine, timed, "\"started\":true");
  free(timed);
  saw_snapshot = false;
  finished = poll_until_finished(engine, &saw_snapshot);
  const char *inference_field = strstr(finished, "\"inferenceSeconds\":");
  const char *seconds_field = strstr(finished, "\"seconds\":");
  if (!inference_field || !seconds_field) {
    log_fatal("a timed sim lacks its times: %s", finished);
  }
  const double inference_seconds =
      strtod(inference_field + strlen("\"inferenceSeconds\":"), NULL);
  const double sim_seconds =
      strtod(seconds_field + strlen("\"seconds\":"), NULL);
  if (inference_seconds + sim_seconds > 1.5) {
    log_fatal("inference %.2f s and sim %.2f s overran a 1 s limit: %s",
              inference_seconds, sim_seconds, finished);
  }
  free(finished);

  // A long sim, stopped.
  char *long_sim = request_with_game(
      "{\"id\":22,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":100000000,\"seed\":3",
      "}");
  assert_reply_has(engine, long_sim, "\"started\":true");
  free(long_sim);
  ctime_nap(0.3);
  assert_reply_has(engine, "{\"id\":23,\"type\":\"stop\"}",
                   "\"stopping\":true");
  saw_snapshot = false;
  finished = poll_until_finished(engine, &saw_snapshot);
  assert(has_substring(finished, "\"id\":22"));
  assert(has_substring(finished, "\"stopped\":true"));
  free(finished);
  assert_reply_has(engine, "{\"id\":24,\"type\":\"stop\"}",
                   "\"stopping\":false");

  // An analyze while one runs stops it and starts once it has finished; a
  // later one replaces a queued one.
  char *first_sim = request_with_game(
      "{\"id\":30,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":100000000,\"seed\":3",
      "}");
  assert_reply_has(engine, first_sim, "\"started\":true");
  free(first_sim);
  char *replaced = request_with_game(
      "{\"id\":31,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":100,\"seed\":4",
      "}");
  assert_reply_has(engine, replaced, "{\"id\":31,\"queued\":true}");
  free(replaced);
  char *queued = request_with_game(
      "{\"id\":32,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":100,\"seed\":5",
      "}");
  assert_reply_has(engine, queued, "{\"id\":32,\"queued\":true}");
  free(queued);
  bool saw_30 = false;
  bool saw_31 = false;
  bool saw_32 = false;
  for (int poll_idx = 0; poll_idx < ENGINE_TEST_POLL_LIMIT && !saw_32;
       poll_idx++) {
    events = magpie_engine_poll(engine);
    if (has_substring(events, "\"event\":\"finished\",\"id\":30,")) {
      assert(has_substring(events, "\"stopped\":true"));
      saw_30 = true;
    }
    if (has_substring(events, "\"event\":\"finished\",\"id\":31,")) {
      saw_31 = true;
    }
    if (has_substring(events, "\"event\":\"finished\",\"id\":32,")) {
      assert(saw_30 && saw_31);
      assert(has_substring(events, "\"winPct\":"));
      saw_32 = true;
    }
    free(events);
    ctime_nap(0.05);
  }
  assert(saw_32);
  // The handle runs the next analysis after a stopped one.
  assert_reply_has(engine, analyze, "\"started\":true");
  free(analyze);
  finished = poll_until_finished(engine, &saw_snapshot);
  assert(has_substring(finished, "\"stopped\":false"));
  free(finished);
}

// Solves the endgame of testdata's success.gcg as request `id`.
static void assert_endgame_solves(MagpieEngine *engine, int id) {
  ErrorStack *errors = error_stack_create();
  char *gcg = get_string_from_file("testdata/gcgs/success.gcg", errors);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);
  // After 22 events the bag is empty, and Tim has ACEHLRT to Josh's F.
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "{\"id\":%d,\"type\":\"analyze\",\"kind\":\"endgame\","
      "\"lexicon\":\"CSW21\",\"eventIndex\":22,\"plies\":4,"
      "\"lines\":3,\"gcg\":",
      id);
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  free(gcg);
  char *analyze = string_builder_dump_and_destroy(sb, NULL);
  char *started = get_formatted_string("{\"id\":%d,\"started\":true}", id);
  assert_reply_has(engine, analyze, started);
  free(started);
  free(analyze);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"kind\":\"endgame\",\"depth\":4,") ||
      !has_substring(finished, "\"status\":\"finished\"") ||
      !has_substring(finished, "\"lines\":[{\"value\":22,") ||
      !has_substring(finished, "\"opponentRack\":\"") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected endgame result: %s", finished);
  }
  free(finished);
}

static void test_engine_endgame(MagpieEngine *engine) {
  assert_endgame_solves(engine, 40);
}

// A phone's engine sets the word map aside for late-game searches (D3) and
// takes it up again after them.
static void test_engine_late_game_wordmap(MagpieEngine *engine) {
  assert_reply_has(engine,
                   "{\"id\":110,\"type\":\"configure\",\"threads\":2,"
                   "\"wmp\":\"true\",\"lateGameWordmap\":false}",
                   "{\"id\":110}");
  assert_endgame_solves(engine, 111);
  char *analyze = request_with_game(
      "{\"id\":112,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
      "\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,"
      "\"numPlays\":5,\"iterations\":50,\"seed\":3",
      "}");
  assert_reply_has(engine, analyze, "{\"id\":112,\"started\":true}");
  free(analyze);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"stopped\":false") ||
      has_substring(finished, "\"error\":")) {
    log_fatal("unexpected sim result: %s", finished);
  }
  free(finished);
  assert_reply_has(engine,
                   "{\"id\":113,\"type\":\"configure\",\"threads\":2,"
                   "\"wmp\":\"auto\",\"lateGameWordmap\":true}",
                   "{\"id\":113}");
}

static void test_engine_peg(MagpieEngine *engine) {
  ErrorStack *errors = error_stack_create();
  char *gcg = get_string_from_file("testdata/gcgs/success.gcg", errors);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);
  // After 21 events one tile is in the bag, and Josh has EMNORST.
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":50,\"type\":\"analyze\",\"kind\":\"peg\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":21,\"seconds\":20,"
          "\"gcg\":");
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  char *gcg_text = gcg;
  char *analyze = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, analyze, "{\"id\":50,\"started\":true}");
  free(analyze);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"kind\":\"peg\",") ||
      !has_substring(finished, "\"done\":true") ||
      !has_substring(finished, "\"plays\":[{\"move\":\"") ||
      !has_substring(finished, "\"winPct\":") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected peg result: %s", finished);
  }
  // The draw outcomes of the best play the solve got to. Under the time
  // limit on a busy or sanitized build, the plays ranked by a deeper pass
  // that it didn't finish can have none.
  const char *move_key = "\"move\":\"";
  bool found_outcomes = false;
  for (const char *move_start = strstr(finished, "\"plays\":[");
       move_start && !found_outcomes;
       move_start = strstr(move_start, move_key)) {
    move_start = strstr(move_start, move_key);
    if (!move_start) {
      break;
    }
    move_start += strlen(move_key);
    const char *move_end = strchr(move_start, '"');
    StringBuilder *query = string_builder_create();
    string_builder_add_string(
        query, "{\"id\":51,\"type\":\"pegOutcomes\",\"move\":\"");
    string_builder_add_bytes(query, move_start,
                             (size_t)(move_end - move_start));
    string_builder_add_string(query, "\"}");
    char *reply = engine_request(engine, string_builder_peek(query));
    found_outcomes = has_substring(reply, "\"outcomes\":{\"depth\":");
    free(reply);
    string_builder_destroy(query);
  }
  if (!found_outcomes) {
    log_fatal("no play has draw outcomes: %s", finished);
  }
  assert_reply_has(engine,
                   "{\"id\":52,\"type\":\"pegOutcomes\",\"move\":\"8A ZZZ\"}",
                   "\"outcomes\":null");
  free(finished);

  // Resumed: the solve carries on from its checkpoint.
  sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":53,\"type\":\"analyze\",\"kind\":\"peg\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":21,\"seconds\":3,"
          "\"resume\":true,\"gcg\":");
  string_builder_add_json_string(sb, gcg_text);
  string_builder_add_char(sb, '}');
  analyze = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, analyze, "{\"id\":53,\"started\":true}");
  free(analyze);
  finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"kind\":\"peg\",") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected resumed peg result: %s", finished);
  }
  free(finished);
  free(gcg_text);
}

static void test_engine_infer(MagpieEngine *engine) {
  ErrorStack *errors = error_stack_create();
  char *gcg = get_string_from_file("testdata/gcgs/success.gcg", errors);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);
  // The first event is Tim's 8D WAITE for 24: infer what he kept.
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":60,\"type\":\"analyze\",\"kind\":\"infer\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":1,\"gcg\":");
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  free(gcg);
  char *analyze = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, analyze, "{\"id\":60,\"started\":true}");
  free(analyze);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"kind\":\"infer\",") ||
      !has_substring(finished, "\"inference\":{\"played\":\"AEITW\","
                               "\"exchanged\":0,\"score\":24,") ||
      !has_substring(finished, "\"leaves\":[{\"leave\":\"") ||
      !has_substring(finished, "\"letters\":[{\"letter\":\"") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected inference: %s", finished);
  }
  free(finished);
}

// The played move stays a candidate to the end of a sim, an endgame and a
// pre-endgame solve, however it ranks.
static void test_engine_played(MagpieEngine *engine) {
  char *sim = request_with_game(
      "{\"id\":70,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":3,"
      "\"iterations\":200,\"seed\":3,\"played\":\"ex DIOU\"",
      "}");
  assert_reply_has(engine, sim, "{\"id\":70,\"started\":true}");
  free(sim);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"type\":\"exchange\"") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("the played exchange was not simmed: %s", finished);
  }
  free(finished);

  // Only the moves given, and moves kept beside the generated ones.
  char *listed = request_with_game(
      "{\"id\":75,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"iterations\":100,\"seed\":3,"
      "\"moves\":[\"ex DIOU\",\"pass\"]",
      "}");
  assert_reply_has(engine, listed, "{\"id\":75,\"started\":true}");
  free(listed);
  finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"type\":\"exchange\"") ||
      !has_substring(finished, "\"type\":\"pass\"") ||
      has_substring(finished, "\"type\":\"place\"")) {
    log_fatal("the sim was not of the moves given: %s", finished);
  }
  free(finished);
  char *kept = request_with_game(
      "{\"id\":76,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"numPlays\":3,"
      "\"iterations\":100,\"seed\":3,\"keep\":[\"pass\"]",
      "}");
  assert_reply_has(engine, kept, "{\"id\":76,\"started\":true}");
  free(kept);
  finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"type\":\"pass\"") ||
      !has_substring(finished, "\"type\":\"place\"")) {
    log_fatal("the kept pass is missing: %s", finished);
  }
  free(finished);
  assert_reply_has(engine,
                   "{\"id\":77,\"type\":\"analyze\",\"kind\":\"sim\","
                   "\"lexicon\":\"CSW21\",\"moves\":[\"pass,ex A\"]}",
                   "Invalid analysis request.");

  char *phony = request_with_game(
      "{\"id\":71,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"played\":\"8A ZZZ\"",
      "}");
  assert_reply_has(engine, phony, "\"error\":");
  free(phony);
  assert_reply_has(engine,
                   "{\"id\":72,\"type\":\"analyze\",\"kind\":\"sim\","
                   "\"lexicon\":\"CSW21\",\"played\":\"8D A;quit\"}",
                   "Invalid analysis request.");

  ErrorStack *errors = error_stack_create();
  char *gcg = get_string_from_file("testdata/gcgs/success.gcg", errors);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":73,\"type\":\"analyze\",\"kind\":\"endgame\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":22,\"plies\":4,"
          "\"lines\":1,\"played\":\"pass\",\"gcg\":");
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  char *endgame = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, endgame, "{\"id\":73,\"started\":true}");
  free(endgame);
  finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"played\":{\"value\":") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("the played move's endgame line is missing: %s", finished);
  }
  free(finished);

  sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":74,\"type\":\"analyze\",\"kind\":\"peg\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":21,\"seconds\":3,"
          "\"played\":\"pass\",\"gcg\":");
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  free(gcg);
  char *peg = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, peg, "{\"id\":74,\"started\":true}");
  free(peg);
  finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"type\":\"pass\"") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("the played pass was not solved: %s", finished);
  }
  free(finished);
}

// The token in a share link reply: {"id":N,"value":"<token>"}.
static char *xs_reply_value(const char *reply) {
  const char *start = strstr(reply, "\"value\":\"");
  if (!start) {
    log_fatal("share link reply has no value: %s", reply);
  }
  start += strlen("\"value\":\"");
  const char *end = strchr(start, '"');
  assert(end);
  StringBuilder *value = string_builder_create();
  string_builder_add_bytes(value, start, (size_t)(end - start));
  return string_builder_dump_and_destroy(value, NULL);
}

// Share links round trip. Profile 0 needs none of the xs/english-v1 files.
static void test_engine_xs(MagpieEngine *engine) {
  const char *cgp = "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 "
                    "AEIOU?Z/DGLM 66/0 0 -lex CSW21";
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, "{\"id\":80,\"type\":\"xs\",\"operation\":"
                                "\"encodePosition\",\"profile\":0,\"text\":");
  string_builder_add_json_string(sb, cgp);
  string_builder_add_char(sb, '}');
  char *request = string_builder_dump_and_destroy(sb, NULL);
  char *reply = engine_request(engine, request);
  free(request);
  char *token = xs_reply_value(reply);
  free(reply);
  sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "{\"id\":81,\"type\":\"xs\",\"operation\":\"decodePosition\","
      "\"text\":\"%s\"}",
      token);
  request = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, request, "3RETAINS5");
  assert_reply_has(engine, request, "AEIOU?Z/");
  free(request);
  free(token);

  sb = string_builder_create();
  string_builder_add_string(sb, "{\"id\":82,\"type\":\"xs\",\"operation\":"
                                "\"encodeGame\",\"profile\":0,\"text\":");
  string_builder_add_json_string(sb, ENGINE_TEST_GAME);
  string_builder_add_char(sb, '}');
  request = string_builder_dump_and_destroy(sb, NULL);
  reply = engine_request(engine, request);
  free(request);
  token = xs_reply_value(reply);
  free(reply);
  sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "{\"id\":83,\"type\":\"xs\",\"operation\":\"decodeGame\","
      "\"text\":\"%s\"}",
      token);
  request = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, request, "8D RETAINS +66 66");
  free(request);
  free(token);

  assert_reply_has(engine,
                   "{\"id\":84,\"type\":\"xs\",\"operation\":"
                   "\"decodeGame\",\"text\":\"not-a-token\"}",
                   "\"error\":");
  assert_reply_has(engine, "{\"id\":85,\"type\":\"xs\",\"operation\":\"zip\"}",
                   "Unknown share link operation.");
}

// Polls until an event of `kind` arrives, failing if the analysis finishes
// first.
static void poll_until_event(MagpieEngine *engine, const char *kind) {
  StringBuilder *wanted = string_builder_create();
  string_builder_add_formatted_string(wanted, "\"event\":\"%s\"", kind);
  for (int poll_idx = 0; poll_idx < ENGINE_TEST_POLL_LIMIT; poll_idx++) {
    char *events = magpie_engine_poll(engine);
    const bool found = has_substring(events, string_builder_peek(wanted));
    if (!found && has_substring(events, "\"event\":\"finished\"")) {
      log_fatal("the analysis finished before %s: %s", kind, events);
    }
    free(events);
    if (found) {
      string_builder_destroy(wanted);
      return;
    }
    ctime_nap(0.05);
  }
  log_fatal("no %s event", kind);
}

// Starts a long analysis, pauses it until every worker has stopped, resumes
// it, and stops it.
static void pause_resume_and_stop(MagpieEngine *engine, const char *analyze) {
  assert_reply_has(engine, analyze, "\"started\":true");
  // Soon after it starts, before even a short solve could end.
  ctime_nap(0.05);
  char *reply =
      engine_request(engine, "{\"id\":90,\"type\":\"pause\",\"paused\":true}");
  if (!has_substring(reply, "\"paused\":true")) {
    bool saw_snapshot = false;
    char *finished = poll_until_finished(engine, &saw_snapshot);
    log_fatal("%s finished before it could pause: %s", analyze, finished);
  }
  free(reply);
  poll_until_event(engine, "paused");
  // Paused, it stays unfinished.
  ctime_nap(0.3);
  char *events = magpie_engine_poll(engine);
  assert(!has_substring(events, "\"event\":\"finished\""));
  free(events);
  assert_reply_has(engine, "{\"id\":91,\"type\":\"pause\",\"paused\":false}",
                   "\"paused\":true");
  poll_until_event(engine, "resumed");
  ctime_nap(0.2);
  assert_reply_has(engine, "{\"id\":92,\"type\":\"stop\"}",
                   "\"stopping\":true");
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"stopped\":true")) {
    log_fatal("a resumed analysis did not stop: %s", finished);
  }
  free(finished);
}

// Every kind of analysis reports a pause once all its threads have stopped.
static void test_engine_pause(MagpieEngine *engine) {
  assert_reply_has(engine, "{\"id\":89,\"type\":\"configure\",\"threads\":4}",
                   "\"id\":89");
  // A sim, its inference first.
  char *sim = request_with_game(
      "{\"id\":93,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":100000000,\"seed\":3,\"inference\":true",
      "}");
  pause_resume_and_stop(engine, sim);
  free(sim);

  // A pre-endgame solve with three tiles in the bag, and a deep endgame.
  const char *const analyses[] = {
      "{\"id\":95,\"type\":\"analyze\",\"kind\":\"peg\","
      "\"lexicon\":\"CSW21\",\"eventIndex\":0,\"seconds\":600,\"gcg\":",
      "{\"id\":94,\"type\":\"analyze\",\"kind\":\"endgame\","
      "\"lexicon\":\"CSW21\",\"eventIndex\":0,\"plies\":25,\"gcg\":",
  };
  const char *const positions[] = {
      "BEDEL10/R1R9U2/O1IT1Q5OM2/W1BIDI4YUM2/N2XI5AT3/E3G4T1R3/S1VOILE2OKA3/"
      "T3T1DISPACED1/9AWE1O1/9Z1s1FA/14R/13GO/13AH/3JUVIE4UTA/INRO3FLENCHES "
      "?ANNOPY/AEGILNS 344/368 0",
      "5LEX1AFFORD/3SNOWIER1Y3/2V8T3/1DO6J1T3/1AG6OKE3/1U7YE3N/1B8T3E/"
      "ERICA2GARTH2V/1I2MIAOW1L3U/PE6AZIONES/OS8n4/L6DINGBATS/I14/COULEE9/"
      "E3HARN7 ADEIIU?/MNPQRT 369/399 0",
  };
  for (size_t analysis_idx = 0;
       analysis_idx < sizeof(analyses) / sizeof(analyses[0]); analysis_idx++) {
    StringBuilder *position = string_builder_create();
    string_builder_add_formatted_string(
        position,
        "#character-encoding UTF-8\n#lexicon CSW21\n#player1 one One\n"
        "#player2 two Two\n#cgp %s lex CSW21;\n",
        positions[analysis_idx]);
    StringBuilder *sb = string_builder_create();
    string_builder_add_string(sb, analyses[analysis_idx]);
    string_builder_add_json_string(sb, string_builder_peek(position));
    string_builder_add_char(sb, '}');
    string_builder_destroy(position);
    char *analyze = string_builder_dump_and_destroy(sb, NULL);
    pause_resume_and_stop(engine, analyze);
    free(analyze);
  }
}

void test_engine_dispatch(void) {
  MagpieEngine *engine = magpie_engine_create(DEFAULT_TEST_DATA_PATH);
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    test_engine_requests(engine);
    test_engine_sim(engine);
    test_engine_endgame(engine);
    test_engine_peg(engine);
    test_engine_infer(engine);
    test_engine_played(engine);
    test_engine_xs(engine);
    test_engine_pause(engine);
    test_engine_late_game_wordmap(engine);
  } else {
    assert_reply_has(engine, "{\"id\":1,\"type\":\"hello\"}", "\"protocol\":1");
  }
  magpie_engine_destroy(engine);
}
