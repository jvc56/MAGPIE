#include "engine_dispatch_test.h"

#include "../src/compat/cfile.h"
#include "../src/compat/ctime.h"
#include "../src/def/board_defs.h"
#include "../src/def/cmd_api_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/lexicon_languages.h"
#include "../src/impl/engine_dispatch.h"
#include "../src/util/io_util.h"
#include "../src/util/json.h"
#include "../src/util/string_util.h"
#include "gcg_scores_test.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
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
// The JSON string value that follows the first `key` (which ends with its
// opening quote).
static char *json_string_after(const char *json, const char *key) {
  const char *start = strstr(json, key);
  if (!start) {
    log_fatal("no %s in %s", key, json);
    return NULL;
  }
  const int value_start = (int)(start - json + strlen(key));
  const char *end = strchr(json + value_start, '"');
  return get_substring(json, value_start, (int)(end - json));
}

// The number that follows the first `key` in `json`.
static double json_number_after(const char *json, const char *key) {
  const char *start = strstr(json, key);
  if (!start) {
    log_fatal("no %s in %s", key, json);
    return 0;
  }
  return strtod(start + strlen(key), NULL);
}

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

  // A GCG from where `load` takes one: here, a file.
  assert_reply_has(engine,
                   "{\"id\":6,\"type\":\"fetchGcg\",\"source\":"
                   "\"testdata/gcgs/success_six_pass.gcg\"}",
                   "#player1 Marlon_Hill Marlon Hill");
  assert_reply_has(engine, "{\"id\":6,\"type\":\"fetchGcg\"}",
                   "{\"id\":6,\"error\":");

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
  // Every move the rack has, more than a list shows, to find one's rank.
  char *every_move = request_with_game(
      "{\"id\":13,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":100000",
      "}");
  moves = engine_request(engine, every_move);
  free(every_move);
  move_count = 0;
  for (const char *cursor = strstr(moves, "\"ucgi\":"); cursor;
       cursor = strstr(cursor + 1, "\"ucgi\":")) {
    move_count++;
  }
  assert(move_count > 1000);
  free(moves);
  // A typed move, phony or not, comes back with the phonies it forms.
  char *typed_phony = request_with_game(
      "{\"id\":15,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":5,"
      "\"move\":\"8D RETAINSQ\"",
      "}");
  moves = engine_request(engine, typed_phony);
  free(typed_phony);
  if (!has_substring(moves, "\"typed\":{") ||
      !has_substring(moves, "\"phonies\":[\"RETAINSQ\"]")) {
    log_fatal("the typed phony is missing: %s", moves);
  }
  free(moves);
  char *typed_word = request_with_game(
      "{\"id\":16,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":5,"
      "\"move\":\"G7 ZA\"",
      "}");
  moves = engine_request(engine, typed_word);
  free(typed_word);
  if (!has_substring(moves, "\"phonies\":[]")) {
    log_fatal("a typed word is listed as phony: %s", moves);
  }
  free(moves);
  char *typed_wrong = request_with_game(
      "{\"id\":17,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":5,"
      "\"move\":\"8D XYZZY\"",
      "}");
  assert_reply_has(engine, typed_wrong, "\"typedError\":");
  free(typed_wrong);
  char *too_many = request_with_game(
      "{\"id\":14,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":100001",
      "}");
  assert_reply_has(engine, too_many, "\"error\":");
  free(too_many);
  // The opponent's threats after the first move: three, best first, each
  // scored, and no leave, as they are the opponent's.
  char *threats =
      request_with_game("{\"id\":18,\"type\":\"threats\",\"lexicon\":\"CSW21\","
                        "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":3",
                        "}");
  moves = engine_request(engine, threats);
  free(threats);
  move_count = 0;
  for (const char *cursor = strstr(moves, "\"ucgi\":"); cursor;
       cursor = strstr(cursor + 1, "\"ucgi\":")) {
    move_count++;
  }
  if (move_count != 3 || !has_substring(moves, "\"leave\":\"\"") ||
      !has_substring(moves, "\"type\":\"place\"")) {
    log_fatal("unexpected threats: %s", moves);
  }
  free(moves);
  // The threats after a play of the player on turn's, on the board with it.
  char *after =
      request_with_game("{\"id\":19,\"type\":\"threats\",\"lexicon\":\"CSW21\","
                        "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":100,"
                        "\"move\":\"G7 ZA\"",
                        "}");
  moves = engine_request(engine, after);
  if (!has_substring(moves, "\"after\":{") ||
      !has_substring(moves, "\"type\":\"place\"")) {
    log_fatal("unexpected threats after a play: %s", moves);
  }
  free(moves);
  free(after);
  char *not_a_move =
      request_with_game("{\"id\":20,\"type\":\"threats\",\"lexicon\":\"CSW21\","
                        "\"eventIndex\":1,\"rack\":\"QUIZ?ED\",\"count\":3,"
                        "\"move\":\"8D XYZZY\"",
                        "}");
  assert_reply_has(engine, not_a_move, "\"error\":");
  free(not_a_move);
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

// Whether the parts of a move's static equity the GUI shows apart, its
// leave's value (with its pool shift, if any) and its PAT adjustment, add up
// with its score to its equity, as they do past the opening while the bag
// has tiles enough for no pre-endgame adjustment, and whether its raw
// equity is its score and leave value. Notes whether either part is not 0.
static bool equity_parts_add_up(const JsonValue *move, bool *some_leave_value,
                                bool *some_pat) {
  ErrorStack *error_stack = error_stack_create();
  const double score = json_get_double(move, "score", error_stack);
  const double equity = json_get_double(move, "equity", error_stack);
  const double leave_value = json_get_double(move, "leaveValue", error_stack);
  const double pat = json_get_double(move, "pat", error_stack);
  const double raw_equity = json_get_double(move, "rawEquity", error_stack);
  // With no pool shift, the raw equity is the score and the leave value.
  const bool adds_up = error_stack_is_empty(error_stack) &&
                       fabs(score + leave_value + pat - equity) <= 0.0015 &&
                       fabs(score + leave_value - raw_equity) <= 0.0015;
  error_stack_destroy(error_stack);
  *some_leave_value = *some_leave_value || leave_value != 0;
  *some_pat = *some_pat || pat != 0;
  return adds_up;
}

// The parts of the moves' static equity that the Moves list shows apart, for
// each move generated and for a typed one: in the midgame they and the score
// add up to the equity, and some leave and some PAT adjustment are worth
// something. The engine's game has no pool shift to set (the GUI sets
// none), so the leave values are the leaves' own. In the endgame, where the
// endgame adjustment takes their place, there are none.
static void test_engine_equity_parts(MagpieEngine *engine) {
  char *generate = request_with_game(
      "{\"id\":120,\"type\":\"generate\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"count\":100,"
      "\"move\":\"9C OUTSIDE\"",
      "}");
  char *reply = engine_request(engine, generate);
  free(generate);
  ErrorStack *error_stack = error_stack_create();
  const JsonValue *parsed = json_parse(reply, error_stack);
  assert(error_stack_is_empty(error_stack));
  const JsonValue *moves = json_object_get(parsed, "moves");
  const int count = json_array_length(moves);
  bool some_leave_value = false;
  bool some_pat = false;
  for (int move_idx = 0; move_idx < count; move_idx++) {
    if (!equity_parts_add_up(json_array_get(moves, move_idx), &some_leave_value,
                             &some_pat)) {
      log_fatal("expected the score, leave value and PAT of move %d to add "
                "up to its equity: %s",
                move_idx, reply);
    }
  }
  if (count != 100 || !some_leave_value || !some_pat) {
    log_fatal("expected 100 moves with leave values and PAT: %s", reply);
  }
  const JsonValue *typed = json_object_get(parsed, "typed");
  if (!typed || !equity_parts_add_up(typed, &some_leave_value, &some_pat)) {
    log_fatal("expected the typed move's parts to add up: %s", reply);
  }
  json_destroy(parsed);
  error_stack_destroy(error_stack);
  free(reply);

  error_stack = error_stack_create();
  char *gcg = get_string_from_file("testdata/gcgs/success.gcg", error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  // After 22 events the bag is empty, and Tim has ACEHLRT.
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":121,\"type\":\"generate\",\"lexicon\":\"CSW21\","
          "\"eventIndex\":22,\"rack\":\"ACEHLRT\",\"count\":20,\"gcg\":");
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  free(gcg);
  char *endgame = string_builder_dump_and_destroy(sb, NULL);
  reply = engine_request(engine, endgame);
  free(endgame);
  if (!has_substring(reply, "\"moves\":[{") ||
      has_substring(reply, "\"leaveValue\":") ||
      has_substring(reply, "\"pat\":") ||
      has_substring(reply, "\"rawEquity\":")) {
    log_fatal("expected endgame moves without leave values or PAT: %s", reply);
  }
  free(reply);
}

static void test_engine_sim(MagpieEngine *engine) {
  char *events = magpie_engine_poll(engine);
  assert(strings_equal(events, "[]"));
  free(events);

  char *analyze = request_with_game(
      "{\"id\":20,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":200,\"seed\":3,\"heatMap\":true",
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
  // A finished sim gives each play's gap from the best play by plain static
  // equity, which grades a play that sims best though it looked worse.
  assert(has_substring(finished, "\"plainStaticGap\":"));
  assert(!has_substring(finished, "\"error\":"));
  // The sim kept its plays' heat maps: the top play's, two plies of them.
  char *top_ucgi = json_string_after(finished, "\"ucgi\":\"");
  char *heat_map_request = get_formatted_string(
      "{\"id\":19,\"type\":\"heatMap\",\"move\":\"%s\"}", top_ucgi);
  char *heat_map_dim =
      get_formatted_string("\"heatMap\":{\"dim\":%d,\"rollouts\":", BOARD_DIM);
  assert_reply_has(engine, heat_map_request, heat_map_dim);
  assert_reply_has(engine, heat_map_request, "]},{\"moves\":");
  free(heat_map_dim);
  // A move the sim has no play for has none.
  assert_reply_has(engine, "{\"id\":18,\"type\":\"heatMap\",\"move\":\"pass\"}",
                   "\"heatMap\":null");
  free(finished);
  events = magpie_engine_poll(engine);
  assert(strings_equal(events, "[]"));
  free(events);
  // Both the game context (generate) and the analysis handle (the sim)
  // hold CSW21 now.
  assert_reply_has(engine, "{\"id\":25,\"type\":\"loadedLexica\"}",
                   "\"lexica\":[\"CSW21\"]");

  // A time limit that counts the inference: the sim reports how long the
  // inference took, and its seconds, which run from the request and so
  // count the inference, keep to about the limit.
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
  const double inference_seconds =
      json_number_after(finished, "\"inferenceSeconds\":");
  const double sim_seconds = json_number_after(finished, "\"seconds\":");
  if (sim_seconds > 1.5 || inference_seconds > sim_seconds) {
    log_fatal("inference %.2f s within %.2f s overran a 1 s limit: %s",
              inference_seconds, sim_seconds, finished);
  }
  // The sim carries the inference it drew from, for the Infer tab: the
  // bingo before this turn played AEINRST. An inference the limit cut short
  // has none to show.
  if (inference_seconds < 0.9 &&
      !has_substring(finished, "\"inference\":{\"played\":\"AEINRST\",")) {
    log_fatal("a sim that inferred lacks its inference: %s", finished);
  }
  // Each play carries its rollouts' plies: a 2-ply sim, two of them.
  const char *plies_field = strstr(finished, "\"plies\":[{\"score\":");
  if (!plies_field || !strstr(plies_field, "},{\"score\":")) {
    log_fatal("a 2-ply sim's play lacks its plies: %s", finished);
  }
  free(finished);
  // A sim not asked for heat maps keeps none.
  assert_reply_has(engine, heat_map_request, "\"heatMap\":null");
  free(heat_map_request);
  free(top_ucgi);

  // Settings an analysis may carry: only those allowed for its kind, with
  // plain values. These are MAGPIE's defaults, which later sims keep.
  char *with_options = request_with_game(
      "{\"id\":26,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":200,\"seed\":3,\"options\":{\"scondition\":\"99\","
      "\"sbagcycle\":\"true\",\"sfinish\":\"true\","
      "\"lamc\":\"false\",\"imargin\":\"5\","
      // RLAMC's settings take a value per level, comma-separated.
      "\"rlamc\":\"false\",\"rlamcdepth\":\"2\",\"rlamcplies\":\"1,0\"}",
      "}");
  assert_reply_has(engine, with_options, "\"started\":true");
  free(with_options);
  saw_snapshot = false;
  finished = poll_until_finished(engine, &saw_snapshot);
  assert(has_substring(finished, "\"id\":26"));
  assert(!has_substring(finished, "\"error\":"));
  free(finished);
  const char *refused_options[] = {
      // Not an analysis setting, one for another kind, and a value that
      // isn't plain.
      "{\"threads\":\"9\"}",
      "{\"pegplies\":\"2\"}",
      "{\"imargin\":\"5 -threads 9\"}",
      "{\"rlamcplies\":\"1;0\"}",
      "{\"imargin\":5}",
      "[\"imargin\"]",
  };
  for (size_t option_idx = 0;
       option_idx < sizeof(refused_options) / sizeof(refused_options[0]);
       option_idx++) {
    char *before = get_formatted_string(
        "{\"id\":27,\"type\":\"analyze\",\"kind\":\"sim\","
        "\"lexicon\":\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\","
        "\"plies\":2,\"numPlays\":5,\"iterations\":200,\"seed\":3,"
        "\"options\":%s",
        refused_options[option_idx]);
    char *refused = request_with_game(before, "}");
    assert_reply_has(engine, refused, "\"error\":");
    free(refused);
    free(before);
  }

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
      !has_substring(finished, "\"elapsed\":") ||
      // Each finished line's first move's gap from the best play by plain
      // static equity, which marks a brilliancy.
      !has_substring(finished, "\"plainStaticGap\":") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected endgame result: %s", finished);
  }
  // The three lines asked for, each solved: none is provisional once done,
  // and each was valued by the search to its full depth.
  int line_count = 0;
  int full_depth_count = 0;
  for (const char *line = strstr(finished, "\"exact\":"); line;
       line = strstr(line + 1, "\"exact\":")) {
    line_count++;
    const char *depth = strstr(line, ",\"depth\":");
    if (depth && strncmp(depth, ",\"depth\":4,", 11) == 0) {
      full_depth_count++;
    }
  }
  if (full_depth_count != 3) {
    log_fatal("expected each endgame line at depth 4: %s", finished);
  }
  if (line_count != 3 || has_substring(finished, "\"provisional\"")) {
    log_fatal("expected three solved endgame lines: %s", finished);
  }
  free(finished);
}

// The opponent's tiles a sim deals them, typed in place of those the record
// knows from their phonies: tiles that are unseen run, others are refused.
// The inference a finished sim's event reports it took, failing when it
// reports none.
static double sim_inference_seconds(const char *finished) {
  const char *inference_field = strstr(finished, "\"inferenceSeconds\":");
  if (!inference_field) {
    log_fatal("a sim that infers lacks its inference time: %s", finished);
    return 0;
  }
  return strtod(inference_field + strlen("\"inferenceSeconds\":"), NULL);
}

// Runs a sim of the test game's second turn, with the given settings after
// the position's, and returns its finished event.
static char *run_inferring_sim(MagpieEngine *engine, const char *settings) {
  char *before = get_formatted_string(
      "{\"id\":26,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
      "\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"seed\":3,"
      "\"inference\":true,%s",
      settings);
  char *analyze = request_with_game(before, "}");
  free(before);
  assert_reply_has(engine, analyze, "\"started\":true");
  free(analyze);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"stopped\":false") ||
      has_substring(finished, "\"error\":")) {
    log_fatal("an inferring sim failed: %s", finished);
  }
  return finished;
}

// A sim run again with other settings of its own draws from the last sim's
// inference rather than inferring again, and says it took no time; one with
// other inference settings infers again. So does one after other analyses, of
// an explicit infer, and of a sim stopped once it had inferred; a note typed
// since, or a move made at the turn, makes no difference.
static void test_engine_sim_reuses_inference(MagpieEngine *engine) {
  // A margin of its own, which no test before this inferred with.
  char *first =
      run_inferring_sim(engine, "\"plies\":2,\"numPlays\":5,\"iterations\":100,"
                                "\"options\":{\"imargin\":\"2\"}");
  if (sim_inference_seconds(first) <= 0.0) {
    log_fatal("the first sim inferred in no time: %s", first);
  }
  free(first);
  char *again =
      run_inferring_sim(engine, "\"plies\":1,\"numPlays\":3,\"iterations\":60,"
                                "\"options\":{\"imargin\":\"2\"}");
  if (sim_inference_seconds(again) != 0.0 ||
      !has_substring(again, "\"inference\":{\"played\":\"AEINRST\",")) {
    log_fatal("a sim run again didn't draw from the last inference: %s", again);
  }
  free(again);
  char *other_margin =
      run_inferring_sim(engine, "\"plies\":1,\"numPlays\":3,\"iterations\":60,"
                                "\"options\":{\"imargin\":\"3\"}");
  if (sim_inference_seconds(other_margin) <= 0.0) {
    log_fatal("a sim with another inference margin didn't infer: %s",
              other_margin);
  }
  free(other_margin);
  // The first sim's inference is still there.
  char *first_again =
      run_inferring_sim(engine, "\"plies\":1,\"numPlays\":3,\"iterations\":60,"
                                "\"options\":{\"imargin\":\"2\"}");
  if (sim_inference_seconds(first_again) != 0.0 ||
      !has_substring(first_again, "\"inference\":{\"played\":\"AEINRST\",")) {
    log_fatal("a sim didn't draw from an earlier inference: %s", first_again);
  }
  free(first_again);
  // An explicit infer leaves the sims' inferences, and a sim draws from its
  // own.
  char *infer_request =
      request_with_game("{\"id\":27,\"type\":\"analyze\",\"kind\":\"infer\","
                        "\"lexicon\":\"CSW21\",\"eventIndex\":1,"
                        "\"rack\":\"DEIOSTU\","
                        "\"options\":{\"imargin\":\"4\"}",
                        "}");
  assert_reply_has(engine, infer_request, "\"started\":true");
  free(infer_request);
  bool saw_snapshot = false;
  free(poll_until_finished(engine, &saw_snapshot));
  char *after_infer =
      run_inferring_sim(engine, "\"plies\":1,\"numPlays\":3,\"iterations\":60,"
                                "\"options\":{\"imargin\":\"3\"}");
  if (sim_inference_seconds(after_infer) != 0.0) {
    log_fatal("a sim after an infer inferred again: %s", after_infer);
  }
  free(after_infer);
  char *from_infer =
      run_inferring_sim(engine, "\"plies\":1,\"numPlays\":3,\"iterations\":60,"
                                "\"options\":{\"imargin\":\"4\"}");
  if (sim_inference_seconds(from_infer) != 0.0 ||
      !has_substring(from_infer, "\"inference\":{\"played\":\"AEINRST\",")) {
    log_fatal("a sim didn't draw from an explicit inference: %s", from_infer);
  }
  free(from_infer);
}

// A sim restarted while it runs draws from the inference it had made, also
// with a note typed and a move made at the turn since.
static void test_engine_sim_restart_reuses_inference(MagpieEngine *engine) {
  const char *const events[] = {
      ">Ann: AEINRST 8D RETAINS +66 66\\n",
      ">Ann: AEINRST 8D RETAINS +66 66\\n#note hm\\n"
      ">Bo: DEIOSTU 9C DUO +20 20\\n",
  };
  for (int start_idx = 0; start_idx < 2; start_idx++) {
    char *analyze = get_formatted_string(
        "{\"id\":%d,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
        "\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,"
        "\"numPlays\":5,\"iterations\":%d,\"seed\":3,\"inference\":true,"
        "\"options\":{\"imargin\":\"6\"},"
        "\"gcg\":\"#lexicon CSW21\\n#player1 Ann Ann\\n#player2 Bo Bo\\n%s\"}",
        300 + start_idx, start_idx == 0 ? 100000000 : 100, events[start_idx]);
    if (start_idx == 0) {
      assert_reply_has(engine, analyze, "\"started\":true");
      bool sampling = false;
      for (int poll_idx = 0; poll_idx < ENGINE_TEST_POLL_LIMIT && !sampling;
           poll_idx++) {
        char *polled = magpie_engine_poll(engine);
        sampling = has_substring(polled, "\"inferenceSeconds\":");
        free(polled);
        ctime_nap(0.02);
      }
      assert(sampling);
    } else {
      char *reply = magpie_engine_request(engine, analyze);
      free(reply);
    }
    free(analyze);
  }
  bool saw_snapshot = false;
  // The sim stopped for the new one, then the new one.
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"event\":\"finished\",\"id\":301")) {
    free(finished);
    finished = poll_until_finished(engine, &saw_snapshot);
  }
  if (sim_inference_seconds(finished) != 0.0 ||
      !has_substring(finished, "\"inference\":{\"played\":\"AEINRST\",")) {
    log_fatal("a sim restarted inferred again: %s", finished);
  }
  free(finished);
}

// While a sim infers, its snapshots list the plays it is to simulate, with no
// iterations yet, and don't say the inference has ended.
static void test_engine_sim_lists_plays_while_inferring(MagpieEngine *engine) {
  // The opponent exchanged one tile, and the engine weighs every six they
  // could have kept itself (no belief network), which takes it seconds where
  // snapshots come every 0.2. Five kept from a play took a fast computer less
  // than that. The sim is stopped once it has listed its plays.
  const char *analyze =
      "{\"id\":28,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
      "\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,"
      "\"numPlays\":5,\"iterations\":100,\"seed\":3,\"inference\":true,"
      "\"options\":{\"imargin\":\"30\",\"ibelief\":\"false\"},"
      "\"gcg\":\"#lexicon CSW21\\n#player1 Ann Ann\\n#player2 Bo Bo\\n"
      ">Ann: AEGIOOW -O +0 0\\n\"}";
  assert_reply_has(engine, analyze, "\"started\":true");
  bool saw_plays = false;
  bool finished = false;
  for (int poll_idx = 0; poll_idx < ENGINE_TEST_POLL_LIMIT; poll_idx++) {
    char *events = magpie_engine_poll(engine);
    const bool inferring = has_substring(events, "\"event\":\"snapshot\"") &&
                           !has_substring(events, "\"inferenceSeconds\":");
    if (inferring && has_substring(events, "\"rollouts\":0")) {
      assert(has_substring(events, "\"iterations\":0"));
      assert(has_substring(events, "\"winPct\":0.000000"));
      saw_plays = true;
    }
    finished = has_substring(events, "\"event\":\"finished\"");
    free(events);
    if (saw_plays || finished) {
      break;
    }
    ctime_nap(0.02);
  }
  if (!finished) {
    assert_reply_has(engine, "{\"id\":29,\"type\":\"stop\"}", "{\"id\":29");
    bool saw_snapshot = false;
    free(poll_until_finished(engine, &saw_snapshot));
  }
  if (!saw_plays) {
    log_fatal("a sim that infers first listed no plays while it did");
  }
}

static void test_engine_opponent_rack(MagpieEngine *engine) {
  char *known = request_with_game(
      "{\"id\":40,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":200,\"seed\":3,\"opponentRack\":\"EQ\"",
      "}");
  assert_reply_has(engine, known, "{\"id\":40,\"started\":true}");
  free(known);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  assert(has_substring(finished, "\"id\":40"));
  assert(has_substring(finished, "\"winPct\":"));
  assert(!has_substring(finished, "\"error\":"));
  free(finished);
  // CSW21 has one Z.
  char *unseen = request_with_game(
      "{\"id\":41,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":200,\"seed\":3,\"opponentRack\":\"ZZ\"",
      "}");
  assert_reply_has(engine, unseen, "aren't all unseen");
  free(unseen);
  // More tiles than a rack holds, though all unseen.
  char *too_many = request_with_game(
      "{\"id\":43,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":200,\"seed\":3,\"opponentRack\":\"EEEEEEEEEE\"",
      "}");
  assert_reply_has(engine, too_many, "a rack holds");
  free(too_many);
  // A word map is built only for a lexicon in the data folder.
  assert_reply_has(engine,
                   "{\"id\":44,\"type\":\"buildWordmap\",\"lexicon\":\"../x\"}",
                   "needs a lexicon");
  // An empty rack deals the opponent none known.
  char *none = request_with_game(
      "{\"id\":42,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,\"numPlays\":5,"
      "\"iterations\":200,\"seed\":3,\"opponentRack\":\"\"",
      "}");
  assert_reply_has(engine, none, "{\"id\":42,\"started\":true}");
  free(none);
  finished = poll_until_finished(engine, &saw_snapshot);
  assert(has_substring(finished, "\"id\":42"));
  assert(!has_substring(finished, "\"error\":"));
  free(finished);
}

// The sim equity of the first play of type `type` ("place" or "pass") in a
// finished sim's plays.
static double sim_equity_of_type(const char *finished, const char *type) {
  char *field = get_formatted_string("\"type\":\"%s\"", type);
  const char *play = strstr(finished, field);
  free(field);
  const char *equity = play ? strstr(play, "\"simEquity\":") : NULL;
  if (!equity) {
    log_fatal("no %s play's sim equity in %s", type, finished);
    return 0;
  }
  return strtod(equity + strlen("\"simEquity\":"), NULL);
}

// Sims 9C OUTSIDE and a pass, round robin with each play's least rollouts
// half the limit, so both have the same rollouts,
// with the adjustments given (JSON, or empty for none), and returns the
// finished event.
static char *sim_outside_and_pass(MagpieEngine *engine,
                                  const char *adjustments) {
  char *before = get_formatted_string(
      "{\"id\":45,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
      "\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,"
      "\"numPlays\":2,\"iterations\":400,\"seed\":7,\"moves\":[\"9C "
      "OUTSIDE\",\"pass\"],\"options\":{\"sr\":\"rr\","
      "\"minplayiterations\":\"200\"}%s",
      adjustments);
  char *analyze = request_with_game(before, "}");
  assert_reply_has(engine, analyze, "{\"id\":45,\"started\":true}");
  free(analyze);
  free(before);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (has_substring(finished, "\"error\":")) {
    log_fatal("unexpected sim result: %s", finished);
  }
  return finished;
}

// A sim's plays simmed with a challenge bonus score that much more in every
// rollout, and a play challenged off is rolled out as a pass.
static void test_engine_sim_adjustments(MagpieEngine *engine) {
  char *plain = sim_outside_and_pass(engine, "");
  const double plain_outside = sim_equity_of_type(plain, "place");
  const double plain_pass = sim_equity_of_type(plain, "pass");
  free(plain);
  char *bonus = sim_outside_and_pass(
      engine, ",\"adjustments\":[{\"move\":\"9C OUTSIDE\",\"bonus\":50}]");
  const double bonus_outside = sim_equity_of_type(bonus, "place");
  free(bonus);
  if (fabs(bonus_outside - plain_outside - 50.0) > 0.01) {
    log_fatal("a 50-point bonus took OUTSIDE from %.3f to %.3f", plain_outside,
              bonus_outside);
  }
  char *off =
      sim_outside_and_pass(engine, ",\"adjustments\":[{\"move\":\"9C OUTSIDE\","
                                   "\"challengedOff\":true}]");
  const double off_outside = sim_equity_of_type(off, "place");
  free(off);
  if (fabs(off_outside - plain_pass) > 0.01) {
    log_fatal("OUTSIDE challenged off simmed %.3f, the pass %.3f", off_outside,
              plain_pass);
  }
  // With RLAMC, the opponent's searches deal the player the tiles shown. A
  // small search, to keep the test quick.
  char *searched = request_with_game(
      "{\"id\":48,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
      "\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,"
      "\"numPlays\":2,\"iterations\":4,\"seed\":7,\"moves\":[\"9C "
      "OUTSIDE\",\"pass\"],\"options\":{\"rlamc\":\"true\","
      "\"minplayiterations\":\"1\",\"rlamcsearch\":\"topk\",\"rlamck\":"
      "\"2\",\"rlamcsamples\":\"1\",\"rlamchorizon\":\"1\","
      "\"rlamcfinish\":\"false\"},"
      "\"adjustments\":[{\"move\":\"9C OUTSIDE\",\"challengedOff\":true}]",
      "}");
  assert_reply_has(engine, searched, "{\"id\":48,\"started\":true}");
  free(searched);
  bool searched_snapshot = false;
  char *searched_finished = poll_until_finished(engine, &searched_snapshot);
  if (has_substring(searched_finished, "\"error\":")) {
    log_fatal("unexpected RLAMC sim result: %s", searched_finished);
  }
  free(searched_finished);
  // A move that isn't a play here is refused.
  char *invalid = request_with_game(
      "{\"id\":46,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
      "\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,"
      "\"numPlays\":2,\"iterations\":10,\"seed\":7,\"moves\":[\"9C "
      "OUTSIDE\"],\"adjustments\":[{\"move\":\"9C OUTSIDE\","
      "\"bonus\":-5}]",
      "}");
  assert_reply_has(engine, invalid, "\"error\":");
  free(invalid);
  // Back to MAGPIE's defaults, which later sims keep.
  char *defaults = request_with_game(
      "{\"id\":47,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
      "\"CSW21\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,"
      "\"numPlays\":2,\"iterations\":10,\"seed\":7,\"options\":{"
      "\"sr\":\"tt\",\"minplayiterations\":\"500\",\"rlamc\":\"false\","
      "\"rlamcsearch\":\"lamc\",\"rlamck\":\"6\",\"rlamcsamples\":\"4\","
      "\"rlamchorizon\":\"5\",\"rlamcfinish\":\"true\"}",
      "}");
  assert_reply_has(engine, defaults, "{\"id\":47,\"started\":true}");
  free(defaults);
  bool saw_snapshot = false;
  free(poll_until_finished(engine, &saw_snapshot));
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
      // As a finished sim's plays, each play's plain static gap.
      !has_substring(finished, "\"plainStaticGap\":") ||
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

// The California Open 2026's round 11 through event 21, with one tile in the
// bag: olaugh has CEEGILO to play, 433 to evans's 315, and the 8 tiles unseen
// to him are evans's AACDILT and the H.
static const char *const ENGINE_TEST_LIEGE_GAME =
    "#character-encoding UTF-8\n"
    "#player1 olaugh olaugh\n"
    "#player2 evans evans\n"
    "#lexicon CSW24\n"
    ">olaugh: ?BENRRV 8G VERB +18 18\n"
    ">evans: AIITTUW H4 WAIT. +12 12\n"
    ">olaugh: ?EELNRS K5 fRESNEL +84 102\n"
    ">evans: EISSTTU 10F SUETI.ST +62 74\n"
    ">olaugh: AEENPRV L1 PARVE +27 129\n"
    ">evans: AEFIIIO 3J FI.IE +16 90\n"
    ">olaugh: BENNUWZ M5 WUZ +30 159\n"
    ">evans: AILMOPU 1K O.IUM +27 117\n"
    ">olaugh: BEGMNNR N6 MENG +34 193\n"
    ">evans: AHLNNPY O6 PLY +58 175\n"
    ">olaugh: BENORST 4B BESTRO.N +76 269\n"
    ">olaugh: ?AEIOTU (challenge) +5 274\n"
    ">evans: ADGHNNO 11E HONDA +27 202\n"
    ">olaugh: ?AEIOTU E2 OU.AsITE +64 338\n"
    ">evans: EGJNRRT 2B REJ.N +28 230\n"
    ">olaugh: DLNOOQY 3A DOY +31 369\n"
    ">evans: AADGKRT 2N KA +30 260\n"
    ">olaugh: EILNOQX 12D QIN +32 401\n"
    ">evans: AADFGRT 8A DRAF. +39 299\n"
    ">olaugh: EGILOOX 1F OXO +32 433\n"
    ">evans: AAACGHT 9C GA. +16 315\n";

// A draw's own endgame (startCgp), solved exactly. A first-win solve proves
// only who wins each draw: after 13C LIEGE, where olaugh draws the H and evans
// holds AACDILT, its line was two passes, ending about +156. Solved exactly
// from the draw's position, evans plays 10B CAD 23 and olaugh goes out with
// 12H HOC 26, for olaugh +165.
static void test_engine_peg_draw_solves_exactly(MagpieEngine *engine) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":130,\"type\":\"analyze\",\"kind\":\"peg\","
          "\"lexicon\":\"CSW24\",\"eventIndex\":21,\"rack\":\"CEEGILO\","
          "\"seconds\":0,\"moves\":[\"13C LIEGE\"],\"spread\":false,"
          "\"options\":{\"ttfraction\":\"0.02\",\"pegplies\":\"3\"},"
          "\"gcg\":");
  string_builder_add_json_string(sb, ENGINE_TEST_LIEGE_GAME);
  string_builder_add_char(sb, '}');
  char *analyze = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, analyze, "{\"id\":130,\"started\":true}");
  free(analyze);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"kind\":\"peg\",") ||
      !has_substring(finished, "\"done\":true") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected peg result: %s", finished);
  }
  free(finished);
  char *outcomes = engine_request(
      engine, "{\"id\":131,\"type\":\"pegOutcomes\",\"move\":\"13C LIEGE\"}");
  // Each draw empties the bag, so each has its endgame's position: one for
  // each of the 7 kinds of tile (the two A's are one draw).
  int start_count = 0;
  for (const char *start = strstr(outcomes, "\"startCgp\":"); start;
       start = strstr(start + 1, "\"startCgp\":")) {
    start_count++;
  }
  const char *h_draw = strstr(outcomes, "{\"drawn\":\"H\"");
  if (start_count != 7 || !h_draw) {
    log_fatal("expected 7 draws with their positions: %s", outcomes);
  }
  // olaugh's 469 to evans's 315, evans to move, with AACDILT to his CHO.
  if (!has_substring(h_draw,
                     "\"startSpread\":154,\"startMoverToMove\":false")) {
    log_fatal("unexpected start of the H draw: %s", h_draw);
  }
  char *cgp = json_string_after(h_draw, "\"startCgp\":\"");
  free(outcomes);
  if (!has_substring(cgp, " AACDILT/CHO 315/469 ")) {
    log_fatal("unexpected position of the H draw: %s", cgp);
  }
  sb = string_builder_create();
  string_builder_add_string(sb, "{\"id\":132,\"type\":\"solveLine\","
                                "\"lexicon\":\"CSW24\",\"seconds\":60,"
                                "\"cgp\":");
  string_builder_add_json_string(sb, cgp);
  string_builder_add_char(sb, '}');
  free(cgp);
  char *solve = string_builder_dump_and_destroy(sb, NULL);
  char *solved = engine_request(engine, solve);
  free(solve);
  // From evans's side: 11 more behind, -165 in all.
  if (!has_substring(solved, "\"status\":\"finished\"") ||
      !has_substring(solved, "\"lines\":[{\"value\":-11,") ||
      !has_substring(solved, "\"move\":\"10B CAD\"") ||
      !has_substring(solved, "\"move\":\"12H HOC\"")) {
    log_fatal("unexpected exact solve of the H draw: %s", solved);
  }
  free(solved);
}

// Cross-tables game 61242 through event 19, with one tile in the bag: Josh has
// AAADFIL to play, 385 to Austin's 377.
static const char *const ENGINE_TEST_FAD_GAME =
    "#character-encoding UTF-8\n"
    "#player1 Austin Austin\n"
    "#player2 Josh Josh\n"
    "#lexicon CSW24\n"
    ">Austin: ABEEPRU 8C UPBEAR +26 26\n"
    ">Josh: EHHINOV 7G HOH +28 28\n"
    ">Austin: ?EGINPR 9G PERvING +79 105\n"
    ">Josh: DEINNTV M3 VENDIN. +26 54\n"
    ">Austin: IJLMNQY K6 JIM.NY +36 141\n"
    ">Josh: AIIRTTZ L4 ZA +46 100\n"
    ">Austin: ELOOQWY E8 .LOWY +26 167\n"
    ">Josh: EIIRTTU 8K .I.ER +27 127\n"
    ">Austin: EEIOQST C7 Q.OTE +25 192\n"
    ">Josh: IOORTTU F10 ROUT +20 147\n"
    ">Austin: EGIORSW 13F .WIG +14 206\n"
    ">Josh: CDIINOT O1 INDICTO. +86 233\n"
    ">Austin: EORRSST 14H SORTERS +73 279\n"
    ">Josh: ?AAEINS B9 pAESANI +73 306\n"
    ">Austin: EELLMUV A11 VELUM +58 337\n"
    ">Josh: ACEEFIX H12 F..C +39 345\n"
    ">Austin: EELOTTU 15L TETE +22 359\n"
    ">Josh: AADEEIX D12 AXED +40 385\n"
    ">Austin: ABGKLOU 4K O..K. +18 377\n";

// A play solved below the top plays a snapshot lists keeps its solved result,
// not the quick first pass's. Greedy playouts say 3I FAD wins 5 of the 8 draws,
// among the best plays, and its endgames that it wins 2 and ties 1, below more
// than PEG_POLL_MAX_ENTRIES others.
static void test_engine_peg_lists_solved_results(MagpieEngine *engine) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":140,\"type\":\"analyze\",\"kind\":\"peg\","
          "\"lexicon\":\"CSW24\",\"eventIndex\":19,\"seconds\":0,"
          "\"rack\":\"AAADFIL\","
          "\"options\":{\"ttfraction\":\"0.02\",\"pegplies\":\"3\"},"
          "\"gcg\":");
  string_builder_add_json_string(sb, ENGINE_TEST_FAD_GAME);
  string_builder_add_char(sb, '}');
  char *analyze = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, analyze, "{\"id\":140,\"started\":true}");
  free(analyze);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  const char *fad = strstr(finished, "\"move\":\"3I FAD\"");
  // Every play was solved, so none is left at the first pass's depth, 0.
  if (!has_substring(finished, "\"done\":true") || !fad ||
      strstr(fad + 1, "\"move\":\"3I FAD\"") ||
      has_substring(finished, "\"depth\":0")) {
    log_fatal("unexpected peg result: %s", finished);
  }
  free(finished);
}

// The draw orders a finished pre-endgame solve's first play was solved
// over: its wins, ties and losses.
static int peg_first_play_draw_orders(const char *finished) {
  const char *plays = strstr(finished, "\"plays\":[");
  const char *wins = plays ? strstr(plays, "\"wins\":") : NULL;
  const char *ties = wins ? strstr(wins, "\"ties\":") : NULL;
  const char *losses = ties ? strstr(ties, "\"losses\":") : NULL;
  if (!losses) {
    log_fatal("no draw orders in the peg result: %s", finished);
    return 0;
  }
  return (int)(strtol(wins + strlen("\"wins\":"), NULL, 10) +
               strtol(ties + strlen("\"ties\":"), NULL, 10) +
               strtol(losses + strlen("\"losses\":"), NULL, 10));
}

// Solves success.gcg's pre-endgame after 21 events, passing, with the tiles
// typed as Tim's (opponentRack), and returns the draw orders it was solved
// over.
static int peg_pass_draw_orders(MagpieEngine *engine, const char *gcg, int id,
                                const char *opponent_rack) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "{\"id\":%d,\"type\":\"analyze\",\"kind\":\"peg\","
      "\"lexicon\":\"CSW21\",\"eventIndex\":21,\"seconds\":0,"
      "\"moves\":[\"pass\"],\"opponentRack\":\"%s\","
      "\"options\":{\"ttfraction\":\"0.02\"},\"gcg\":",
      id, opponent_rack);
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  char *analyze = string_builder_dump_and_destroy(sb, NULL);
  char *started = get_formatted_string("{\"id\":%d,\"started\":true}", id);
  assert_reply_has(engine, analyze, started);
  free(started);
  free(analyze);
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"kind\":\"peg\",") ||
      !has_substring(finished, "\"done\":true") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected peg result: %s", finished);
  }
  const int draw_orders = peg_first_play_draw_orders(finished);
  free(finished);
  return draw_orders;
}

// Tiles typed as the opponent's that leave others unknown: the solve deals
// the opponent the rest in every way the unseen tiles allow, the same every
// time, rather than a full rack drawn at random once.
static void test_engine_peg_partial_opponent_rack(MagpieEngine *engine) {
  ErrorStack *errors = error_stack_create();
  char *gcg = get_string_from_file("testdata/gcgs/success.gcg", errors);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);
  // After 21 events Josh has EMNORST, and the 8 tiles unseen to him are
  // Tim's ACEHLRT and the one in the bag. With Tim's A and C known, any of
  // the other 6 can be the one in the bag.
  const int first = peg_pass_draw_orders(engine, gcg, 120, "AC");
  const int second = peg_pass_draw_orders(engine, gcg, 121, "AC");
  if (first != 6 || second != 6) {
    log_fatal("expected 6 draw orders each time, got %d and %d", first, second);
  }
  // Every one of Tim's tiles known: only the bag's tile is left to draw.
  const int known = peg_pass_draw_orders(engine, gcg, 122, "ACEHLRT");
  if (known != 1) {
    log_fatal("expected 1 draw order with Tim's rack known, got %d", known);
  }
  free(gcg);
}

// Runs `request`, which starts with id `id`, to its finished event.
static char *run_to_finished(MagpieEngine *engine, const char *request,
                             int id) {
  char *started = get_formatted_string("{\"id\":%d,\"started\":true}", id);
  assert_reply_has(engine, request, started);
  free(started);
  bool saw_snapshot = false;
  return poll_until_finished(engine, &saw_snapshot);
}

static void test_engine_infer(MagpieEngine *engine) {
  ErrorStack *errors = error_stack_create();
  char *gcg = get_string_from_file("testdata/gcgs/success.gcg", errors);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);
  // The first event is Tim's 8D WAITE for 24: infer what he kept, without the
  // belief networks a data directory may have.
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":60,\"type\":\"analyze\",\"kind\":\"infer\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":1,"
          "\"options\":{\"ibelief\":\"false\"},\"gcg\":");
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
  // Its summary, as the TUI shows it: WAITE kept two of Tim's tiles, which
  // have a leave value, with each letter's chance of being among them from
  // the blank on, threw none back, and left a bag to compare with a full one.
  if (!has_substring(finished, "\"summary\":{\"temperature\":") ||
      !has_substring(finished, "\"telegraphedBits\":") ||
      !has_substring(finished, "\"kept\":{\"count\":2,\"letters\":["
                               "{\"letter\":\"?\",") ||
      !has_substring(finished, "\"leaveValue\":") ||
      !has_substring(finished, "\"leaveValueRandom\":") ||
      !has_substring(finished, "\"vowelsRandom\":") ||
      has_substring(finished, "\"thrown\":") ||
      !has_substring(finished, "\"bag\":{\"tiles\":") ||
      !has_substring(finished, "\"fullBag\":{\"tiles\":100,")) {
    log_fatal("unexpected inference summary: %s", finished);
  }
  // MAGPIE's own inference, with nothing known of the rack.
  if (!has_substring(finished, "\"source\":\"magpie\",\"known\":\"\",") ||
      has_substring(finished, "\"fallback\":")) {
    log_fatal("unexpected inference source: %s", finished);
  }
  free(finished);

  // With -ibelief, a lexicon without belief networks is inferred as without
  // it, and the inference says why; turned off again, it says nothing of them.
  // A data directory may have the lexicon's networks, which then infer.
  const bool has_networks =
      cfile_access("data/lexica/CSW21.belief", CFILE_ACCESS_EXISTS);
  for (int belief_on = 1; belief_on >= 0; belief_on--) {
    sb = string_builder_create();
    string_builder_add_formatted_string(
        sb,
        "{\"id\":%d,\"type\":\"analyze\",\"kind\":\"infer\","
        "\"lexicon\":\"CSW21\",\"eventIndex\":1,"
        "\"options\":{\"ibelief\":\"%s\"},\"gcg\":",
        62 - belief_on, belief_on ? "true" : "false");
    errors = error_stack_create();
    gcg = get_string_from_file("testdata/gcgs/success.gcg", errors);
    assert(error_stack_is_empty(errors));
    error_stack_destroy(errors);
    string_builder_add_json_string(sb, gcg);
    string_builder_add_char(sb, '}');
    free(gcg);
    analyze = string_builder_dump_and_destroy(sb, NULL);
    finished = run_to_finished(engine, analyze, 62 - belief_on);
    free(analyze);
    if (!has_substring(finished, "\"inference\":{\"played\":\"AEITW\","
                                 "\"exchanged\":0,\"score\":24,") ||
        !has_substring(finished, "\"leaves\":[{\"leave\":\"") ||
        has_substring(finished,
                      "\"fallback\":\"no belief networks for "
                      "CSW21\",") != (belief_on == 1 && !has_networks) ||
        has_substring(finished, "\"source\":\"magpie\",") !=
            (belief_on == 0 || !has_networks)) {
      log_fatal("unexpected inference without belief networks: %s", finished);
    }
    free(finished);
  }
}

// The first position of success.gcg, Tim on turn with `rack`, and an
// analyze request of `kind` there with `fields` after its event index.
static char *first_turn_request(int id, const char *kind, const char *rack,
                                const char *fields) {
  ErrorStack *errors = error_stack_create();
  char *gcg = get_string_from_file("testdata/gcgs/success.gcg", errors);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "{\"id\":%d,\"type\":\"analyze\",\"kind\":\"%s\","
      "\"lexicon\":\"CSW21\",\"eventIndex\":0,\"rack\":\"%s\",%s,"
      "\"gcg\":",
      id, kind, rack, fields);
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  free(gcg);
  return string_builder_dump_and_destroy(sb, NULL);
}

// A record that knows some tiles only by count, as one reconstructed from
// photographs: racks with unknown tiles ('_') and exchanges of a count of
// tiles, one with no rack recorded at all.
static const char *const ENGINE_UNKNOWN_TILES_GAME =
    "#character-encoding UTF-8\n"
    "#lexicon CSW21\n"
    "#player1 alice Alice\n"
    "#player2 bob Bob\n"
    ">alice: _______ 8H QI +22 22\n"
    ">bob:  -2 +0 0\n"
    ">alice: _______ -7 +0 22\n"
    ">bob: EZ_____ I7 Z.T +23 23\n"
    ">alice: AB_____ -AB +0 22\n"
    ">bob: _______ J6 JANE +52 75\n";

// The GUI opens a record with unknown tiles: the record it gets back keeps
// them, its positions show only the tiles known, and an exchange of a count
// of tiles infers what was kept, as any exchange does.
static void test_engine_unknown_tiles(MagpieEngine *engine) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, "{\"id\":70,\"type\":\"game\",\"action\":"
                                "\"import\",\"lexicon\":\"CSW21\",\"gcg\":");
  string_builder_add_json_string(sb, ENGINE_UNKNOWN_TILES_GAME);
  string_builder_add_char(sb, '}');
  char *import = string_builder_dump_and_destroy(sb, NULL);
  char *reply = engine_request(engine, import);
  free(import);
  const char *positions = strstr(reply, "\"positions\":[");
  if (has_substring(reply, "\"error\":") ||
      !has_substring(reply, ">bob:  -2 +0 0\\u000a") ||
      !has_substring(reply, ">alice: _______ -7 +0 22\\u000a") ||
      !has_substring(reply, ">bob: EZ_____ I7 Z.T +23 23\\u000a") ||
      !positions || strchr(positions, '_')) {
    log_fatal("unexpected import of unknown tiles: %s", reply);
  }
  free(reply);

  sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":71,\"type\":\"analyze\",\"kind\":\"infer\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":2,\"gcg\":");
  string_builder_add_json_string(sb, ENGINE_UNKNOWN_TILES_GAME);
  string_builder_add_char(sb, '}');
  char *infer_request = string_builder_dump_and_destroy(sb, NULL);
  char *finished = run_to_finished(engine, infer_request, 71);
  free(infer_request);
  if (!has_substring(finished, "\"inference\":{\"played\":\"\","
                               "\"exchanged\":2,\"score\":0,") ||
      !has_substring(finished, "\"leaves\":[{\"leave\":\"") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected inference of a counted exchange: %s", finished);
  }
  free(finished);
}

// The play chooser's play for the player on turn, and its verdict on a
// play announced: none for a valid play, which it never challenges.
static void test_engine_choose_and_challenge(MagpieEngine *engine) {
  char *choose = first_turn_request(64, "choose", "AEIRSTW", "\"seconds\":1");
  char *finished = run_to_finished(engine, choose, 64);
  free(choose);
  if (!has_substring(finished, "\"kind\":\"choose\",") ||
      !has_substring(finished, "\"chosen\":{\"move\":\"") ||
      !has_substring(finished, "\"budget\":") ||
      !has_substring(finished, "\"report\":{\"search\":\"sim\",") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("unexpected chosen play: %s", finished);
  }
  free(finished);
  char *valid = first_turn_request(65, "challenge", "AEIRSTW",
                                   "\"move\":\"8d WAITER\",\"seconds\":1");
  finished = run_to_finished(engine, valid, 65);
  free(valid);
  if (!has_substring(finished, "\"kind\":\"challenge\",") ||
      !has_substring(finished, "\"phony\":false,\"challenge\":false")) {
    log_fatal("a valid play was taken for a phony: %s", finished);
  }
  free(finished);
  char *phony = first_turn_request(66, "challenge", "AEIRSTW",
                                   "\"move\":\"8d TWAIE\",\"seconds\":1");
  finished = run_to_finished(engine, phony, 66);
  free(phony);
  if (!has_substring(finished, "\"phony\":true,\"challenge\":")) {
    log_fatal("a phony wasn't found: %s", finished);
  }
  free(finished);
  // Knowing its own rack, the challenger weighs the phony: one that wastes
  // both blanks stands, and one that scores a bingo comes off.
  char *stands = first_turn_request(
      67, "challenge", "??AEINS",
      "\"move\":\"8g vvS\",\"opponentRack\":\"AEINRST\",\"seconds\":2");
  finished = run_to_finished(engine, stands, 67);
  free(stands);
  if (!has_substring(finished, "\"phony\":true,\"challenge\":false")) {
    log_fatal("a phony worth keeping was challenged: %s", finished);
  }
  free(finished);
  char *comes_off =
      first_turn_request(68, "challenge", "AEIRSTZ",
                         "\"move\":\"8b ZIRTAES\",\"opponentRack\":\"CDLNOUV\","
                         "\"clockUsed\":140,\"clockTotal\":180");
  finished = run_to_finished(engine, comes_off, 68);
  free(comes_off);
  if (!has_substring(finished, "\"phony\":true,\"challenge\":true")) {
    log_fatal("a phony that gains nothing was let stand: %s", finished);
  }
  free(finished);
  // With its clock all but out, it spends none of it weighing one.
  char *no_time =
      first_turn_request(69, "challenge", "??AEINS",
                         "\"move\":\"8g vvS\",\"opponentRack\":\"AEINRST\","
                         "\"clockUsed\":179.9,\"clockTotal\":180");
  finished = run_to_finished(engine, no_time, 69);
  free(no_time);
  if (!has_substring(finished, "\"phony\":true,\"challenge\":true")) {
    log_fatal("a phony was weighed with no time to: %s", finished);
  }
  free(finished);
}

// How many times needle occurs in haystack, not overlapping.
static int count_substring(const char *haystack, const char *needle) {
  int count = 0;
  const size_t needle_length = strlen(needle);
  for (const char *found = strstr(haystack, needle); found;
       found = strstr(found + needle_length, needle)) {
    count++;
  }
  return count;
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
  // Round robin, with no pruning or stopping early: each move gets the
  // same share of the iterations, as a sim to a number a play does.
  char *even = request_with_game(
      "{\"id\":78,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"iterations\":300,\"seed\":3,"
      "\"moves\":[\"ex DIOU\",\"pass\",\"ex U\"],"
      "\"keep\":[\"ex DIOU\",\"pass\",\"ex U\"],"
      "\"options\":{\"sr\":\"rr\",\"scondition\":\"none\","
      "\"minplayiterations\":\"1\"}",
      "}");
  assert_reply_has(engine, even, "{\"id\":78,\"started\":true}");
  free(even);
  finished = poll_until_finished(engine, &saw_snapshot);
  // Threads finishing their last iterations may take a play a few past.
  int even_plays = 0;
  for (const char *cursor = strstr(finished, "\"rollouts\":"); cursor;
       cursor = strstr(cursor + 1, "\"rollouts\":")) {
    const long rollouts = strtol(cursor + strlen("\"rollouts\":"), NULL, 10);
    if (rollouts >= 100 && rollouts <= 140) {
      even_plays++;
    }
  }
  if (even_plays != 3) {
    log_fatal("round robin did not share the iterations evenly: %s", finished);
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
  char *peg = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, peg, "{\"id\":74,\"started\":true}");
  free(peg);
  finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"type\":\"pass\"") ||
      !has_substring(finished, "\"valid\":true")) {
    log_fatal("the played pass was not solved: %s", finished);
  }
  free(finished);

  // An endgame or PEG solve over moves ranks only those.
  sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":75,\"type\":\"analyze\",\"kind\":\"endgame\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":22,\"plies\":4,"
          "\"lines\":5,\"moves\":[\"pass\"],\"gcg\":");
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  endgame = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, endgame, "{\"id\":75,\"started\":true}");
  free(endgame);
  finished = poll_until_finished(engine, &saw_snapshot);
  if (count_substring(finished, "{\"value\":") != 1 ||
      !has_substring(finished, "\"type\":\"pass\"")) {
    log_fatal("the endgame did not solve only the pass: %s", finished);
  }
  free(finished);

  sb = string_builder_create();
  string_builder_add_string(
      sb, "{\"id\":76,\"type\":\"analyze\",\"kind\":\"peg\","
          "\"lexicon\":\"CSW21\",\"eventIndex\":21,\"seconds\":3,"
          "\"moves\":[\"pass\"],\"gcg\":");
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  free(gcg);
  peg = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, peg, "{\"id\":76,\"started\":true}");
  free(peg);
  finished = poll_until_finished(engine, &saw_snapshot);
  if (count_substring(finished, "\"type\":\"") != 1 ||
      !has_substring(finished, "\"type\":\"pass\"")) {
    log_fatal("the PEG did not solve only the pass: %s", finished);
  }
  free(finished);
}

// The token in a share link reply: {"id":N,"value":"<token>"}.
static char *xs_reply_value(const char *reply) {
  const char *start = strstr(reply, "\"value\":\"");
  if (!start) {
    log_fatal("share link reply has no value: %s", reply);
    return NULL;
  }
  start += strlen("\"value\":\"");
  const char *end = strchr(start, '"');
  assert(end);
  StringBuilder *value = string_builder_create();
  string_builder_add_bytes(value, start, (size_t)(end - start));
  return string_builder_dump_and_destroy(value, NULL);
}

// A GCG imported as the GUI imports one, with plays whose recorded scores
// aren't the board's: the record keeps the recorded scores, and each such
// play's position carries the board's score.
static void test_engine_misscored_import(MagpieEngine *engine) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, "{\"id\":41,\"type\":\"game\",\"action\":"
                                "\"import\",\"lexicon\":\"CSW24\",\"gcg\":");
  string_builder_add_json_string(sb, MISSCORED_TEST_GCG);
  string_builder_add_char(sb, '}');
  char *request = string_builder_dump_and_destroy(sb, NULL);
  char *reply = engine_request(engine, request);
  free(request);
  if (has_substring(reply, "\"error\":") ||
      !has_substring(reply, "13F TRIAD +23 325") ||
      !has_substring(reply, "L1 GI.KO +40 192") ||
      !has_substring(reply, "-- -40 152")) {
    log_fatal("the misscored game did not import as recorded: %s", reply);
  }
  // Three plays are misscored, each marked on its own position: the last
  // is TRIAD's, the game's last.
  int marks = 0;
  for (const char *mark = strstr(reply, "\"boardScore\":"); mark;
       mark = strstr(mark + 1, "\"boardScore\":")) {
    marks++;
  }
  assert(marks == 3);
  assert(has_substring(reply, "\"phonies\":\"GINKO\",\"boardScore\":41}"));
  assert(has_substring(reply, "\"boardScore\":30}"));
  const char *last_position = strstr(reply, "\"cgp\":");
  for (const char *next = last_position; next;
       next = strstr(next + 1, "\"cgp\":")) {
    last_position = next;
  }
  assert(last_position);
  assert(has_substring(last_position, "\"boardScore\":24}"));
  assert(has_substring(last_position, " 184/325 "));
  free(reply);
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

// The moves of a generate request with the engine's pool shift set to
// pool_shift first.
static char *moves_with_pool_shift(MagpieEngine *engine, const char *pool_shift,
                                   const char *generate) {
  char *configure = get_formatted_string(
      "{\"id\":120,\"type\":\"configure\",\"poolShift\":\"%s\"}", pool_shift);
  assert_reply_has(engine, configure, "{\"id\":120}");
  free(configure);
  return engine_request(engine, generate);
}

// Sims with the engine's pool shift, which finish without an error.
static void assert_sim_finishes(MagpieEngine *engine, const char *analyze) {
  assert_reply_has(engine, analyze, "\"started\":true}");
  bool saw_snapshot = false;
  char *finished = poll_until_finished(engine, &saw_snapshot);
  if (!has_substring(finished, "\"stopped\":false") ||
      has_substring(finished, "\"error\":")) {
    log_fatal("unexpected sim result: %s", finished);
  }
  free(finished);
}

// A generate request for the second turn of a game in lexicon, after the
// RETAINS ENGINE_TEST_GAME opens with (79 tiles in the bag).
static char *second_turn_generate(const char *lexicon) {
  return get_formatted_string(
      "{\"id\":123,\"type\":\"generate\",\"lexicon\":\"%s\","
      "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"count\":10,\"gcg\":"
      "\"#character-encoding UTF-8\\n#lexicon %s\\n#player1 a A\\n"
      "#player2 b B\\n>a: AEINRST 8D RETAINS +66 66\\n\"}",
      lexicon, lexicon);
}

// The moves of `generate` with the pool shift off, linear at 1.2 and exact,
// and whether the exact leave values are what they are expected to be: their
// own, or the linear shift's in their place.
static void assert_pool_shifted_moves(MagpieEngine *engine,
                                      const char *generate, bool exact_values) {
  char *off = moves_with_pool_shift(engine, "0", generate);
  char *linear = moves_with_pool_shift(engine, "1.2", generate);
  char *exact = moves_with_pool_shift(engine, "exact", generate);
  if (!has_substring(exact, "\"equity\":") || strings_equal(off, linear) ||
      strings_equal(off, exact) ||
      strings_equal(linear, exact) != !exact_values) {
    log_fatal("expected %s from the exact leave values, off, linear and exact "
              "moves:\n%s\n%s\n%s",
              exact_values ? "their own values" : "the linear shift", off,
              linear, exact);
  }
  free(off);
  free(linear);
  free(exact);
}

static int compare_strings(const void *left, const void *right) {
  return strcmp(*(const char *const *)left, *(const char *const *)right);
}

// Whether the moves in both of two lists of "move raw" lines have the same
// raw equity in each, and some are in both.
static void assert_shared_raw_equities_agree(const char *first,
                                             const char *second) {
  int shared = 0;
  StringSplitter *lines = split_string_by_newline(first, true);
  for (int line_idx = 0; line_idx < string_splitter_get_number_of_items(lines);
       line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    const char *raw = strrchr(line, ' ');
    char *move = get_substring(line, 0, (int)(raw - line) + 1);
    const char *found = strstr(second, move);
    if (found == NULL) {
      free(move);
      continue;
    }
    shared++;
    if (strncmp(found, line, strlen(line)) != 0) {
      log_fatal("expected the same raw equity whatever the pool shift:\n%s\n%s",
                first, second);
    }
    free(move);
  }
  string_splitter_destroy(lines);
  if (shared == 0) {
    log_fatal("expected moves in both lists:\n%s\n%s", first, second);
  }
}

// The parts of each move's static equity the GUI shows apart, with the pool
// shift: its leave's value with the shift ("leaveValue") and its PAT
// adjustment. With 79 tiles in the bag and the board past its opening,
// nothing else counts, so they and the score add up to the equity. The raw
// equity ("rawEquity") is the score and the leave's own value, without the
// shift: the score and the leave value with no shift, and something else for
// some move with one. Returns each move's raw equity, one "move raw" line
// each, sorted.
static char *assert_moves_have_equity_parts(MagpieEngine *engine,
                                            const char *pool_shift,
                                            const char *generate,
                                            bool shifted) {
  char *reply = moves_with_pool_shift(engine, pool_shift, generate);
  ErrorStack *error_stack = error_stack_create();
  const JsonValue *parsed = json_parse(reply, error_stack);
  const JsonValue *moves = json_object_get(parsed, "moves");
  const int count = json_array_length(moves);
  bool some_leave_value = false;
  bool some_raw_apart = false;
  char **raw_lines = malloc_or_die(sizeof(char *) * (size_t)(count + 1));
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const JsonValue *move = json_array_get(moves, move_idx);
    const char *text = json_get_string(move, "move", error_stack);
    const double score = json_get_double(move, "score", error_stack);
    const double equity = json_get_double(move, "equity", error_stack);
    const double leave_value = json_get_double(move, "leaveValue", error_stack);
    const double pat = json_get_double(move, "pat", error_stack);
    const double raw = json_get_double(move, "rawEquity", error_stack);
    if (!error_stack_is_empty(error_stack) ||
        fabs(score + leave_value + pat - equity) > 0.0015) {
      log_fatal("expected the score, leave value and PAT to add up to the "
                "equity with pool shift %s: %s",
                pool_shift, reply);
    }
    const bool raw_apart = fabs(score + leave_value - raw) > 0.0015;
    if (!shifted && raw_apart) {
      log_fatal("expected the raw equity to be the score and leave value "
                "without a pool shift: %s",
                reply);
    }
    some_leave_value = some_leave_value || leave_value != 0;
    some_raw_apart = some_raw_apart || raw_apart;
    raw_lines[move_idx] = get_formatted_string("%s %.3f", text, raw);
  }
  if (count == 0 || !some_leave_value || (shifted && !some_raw_apart)) {
    log_fatal("expected moves with leave values, and with pool shift %s a raw "
              "equity apart from the shifted one: %s",
              pool_shift, reply);
  }
  qsort(raw_lines, (size_t)count, sizeof(char *), compare_strings);
  StringBuilder *raw_sb = string_builder_create();
  for (int move_idx = 0; move_idx < count; move_idx++) {
    string_builder_add_formatted_string(raw_sb, "%s\n", raw_lines[move_idx]);
    free(raw_lines[move_idx]);
  }
  free(raw_lines);
  json_destroy(parsed);
  error_stack_destroy(error_stack);
  free(reply);
  return string_builder_dump_and_destroy(raw_sb, NULL);
}

// The pool shift the GUI configures: the exact leave values change the moves'
// equities from the linear shift's and from none. Leaves without a rack value
// table (OSPS49's), or with one made for other leaves (the test data's CSW21
// leaves, which come before the data's), play with the linear shift at 1.2 in
// their place, in static move generation and in analyses alike, rather than
// fail.
static void test_engine_pool_shift(MagpieEngine *engine) {
  assert_reply_has(engine,
                   "{\"id\":121,\"type\":\"configure\","
                   "\"poolShift\":\"most\"}",
                   "Invalid engine settings.");
  assert_reply_has(engine,
                   "{\"id\":122,\"type\":\"configure\","
                   "\"poolShift\":\"11\"}",
                   "Invalid engine settings.");
  char *generate = second_turn_generate("CSW24");
  assert_pool_shifted_moves(engine, generate, true);
  // The raw equities of the moves listed both ways agree, whatever the shift.
  char *raw_off = assert_moves_have_equity_parts(engine, "0", generate, false);
  char *raw_linear =
      assert_moves_have_equity_parts(engine, "1.2", generate, true);
  char *raw_exact =
      assert_moves_have_equity_parts(engine, "exact", generate, true);
  assert_shared_raw_equities_agree(raw_off, raw_linear);
  assert_shared_raw_equities_agree(raw_off, raw_exact);
  free(raw_off);
  free(raw_linear);
  free(raw_exact);
  free(generate);
  generate = second_turn_generate("CSW21");
  assert_pool_shifted_moves(engine, generate, false);
  free(generate);
  assert_pool_shifted_moves(
      engine,
      "{\"id\":124,\"type\":\"generate\",\"lexicon\":\"OSPS49\","
      "\"eventIndex\":0,\"rack\":\"AEIKNOR\",\"count\":10,\"gcg\":"
      "\"#character-encoding UTF-8\\n#lexicon OSPS49\\n#player1 a A\\n"
      "#player2 b B\\n\"}",
      false);
  // The engine's pool shift is "exact" now: a sim builds the exact leaves of
  // its pool, or plays with the linear shift without a rack value table.
  assert_sim_finishes(
      engine,
      "{\"id\":125,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
      "\"CSW24\",\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"plies\":2,"
      "\"numPlays\":5,\"iterations\":50,\"seed\":3,\"inference\":false,"
      "\"gcg\":\"#character-encoding UTF-8\\n#lexicon CSW24\\n"
      "#player1 a A\\n#player2 b B\\n>a: AEINRST 8D RETAINS +66 66\\n\"}");
  assert_sim_finishes(
      engine, "{\"id\":126,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":"
              "\"OSPS49\",\"eventIndex\":0,\"rack\":\"AEIKNOR\",\"plies\":2,"
              "\"numPlays\":5,\"iterations\":50,\"seed\":3,\"inference\":false,"
              "\"gcg\":\"#character-encoding UTF-8\\n#lexicon OSPS49\\n"
              "#player1 a A\\n#player2 b B\\n\"}");
  assert_reply_has(engine,
                   "{\"id\":127,\"type\":\"configure\","
                   "\"poolShift\":\"0\"}",
                   "{\"id\":127}");
}

// A command line runs on a handle of its own, at once or in the background,
// and its output comes back as the command line prints it.
static void test_engine_command(MagpieEngine *engine) {
  assert_reply_has(engine,
                   "{\"id\":1,\"type\":\"command\",\"line\":\"set -lex "
                   "CSW21 -numplays 3\"}",
                   "\"output\":");
  assert_reply_has(engine,
                   "{\"id\":2,\"type\":\"command\",\"line\":\"cgp "
                   "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AEINRST/ 0/0 "
                   "0\"}",
                   "\"output\":");
  assert_reply_has(engine,
                   "{\"id\":3,\"type\":\"command\",\"line\":\"nosuchcommand\"}",
                   "\"error\":");
  assert_reply_has(engine,
                   "{\"id\":4,\"type\":\"command\",\"line\":\"gen\","
                   "\"background\":true}",
                   "\"started\":true");
  char *status = NULL;
  for (int poll_idx = 0; poll_idx < ENGINE_TEST_POLL_LIMIT; poll_idx++) {
    status = engine_request(engine, "{\"id\":5,\"type\":\"commandStatus\"}");
    if (has_substring(status, "\"running\":false")) {
      break;
    }
    free(status);
    status = NULL;
    ctime_nap(0.05);
  }
  if (!status || !has_substring(status, "ANESTRI") ||
      has_substring(status, "\"error\"")) {
    log_fatal("the command's status lacks its moves: %s",
              status ? status : "(none)");
  }
  free(status);
  assert_reply_has(engine, "{\"id\":6,\"type\":\"commandStop\"}", "{\"id\":6}");
  // The GUI's own game is untouched: a hello still answers.
  assert_reply_has(engine, "{\"id\":7,\"type\":\"hello\"}", "\"protocol\":1");
}

// A word list imported as a lexicon (importLexicon): its words, a word a
// line with anything after the first dropped, become a lexicon in English
// that lists, plays its words and its words alone, and keeps its language
// for another engine on the same data.
static void test_engine_import_lexicon(void) {
  char *directory = test_platform_make_temporary_directory("import_lexicon");
  char *data_paths =
      get_formatted_string("%s:%s", directory, DEFAULT_TEST_DATA_PATH);
  char *list_path = get_formatted_string("%s/words.txt", directory);
  ErrorStack *errors = error_stack_create();
  write_string_to_file(list_path, "w",
                       "# a comment\nzax a sword\n\nQI\tdefinition\nAA\n",
                       errors);
  assert(error_stack_is_empty(errors));
  MagpieEngine *engine = magpie_engine_create(data_paths);
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, "{\"id\":1,\"type\":\"importLexicon\","
                                "\"name\":\"MYWORDS\",\"distribution\":"
                                "\"english\",\"leaves\":\"CSW21\",\"source\":");
  string_builder_add_json_string(sb, list_path);
  string_builder_add_string(sb, "}");
  char *import = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, import, "\"words\":3");
  // With the full racks' values of its leaves, for the exact leave values.
  char *rvt_path = get_formatted_string("%s/lexica/MYWORDS.rvt", directory);
  if (!cfile_access(rvt_path, CFILE_ACCESS_READ)) {
    log_fatal("the import wrote no %s", rvt_path);
  }
  free(rvt_path);
  // Again: the name is taken.
  assert_reply_has(engine, import, "already a lexicon named MYWORDS");
  free(import);
  // Leaves of another language are refused.
  assert_reply_has(engine,
                   "{\"id\":2,\"type\":\"importLexicon\",\"name\":"
                   "\"OTHER\",\"distribution\":\"german\",\"leaves\":"
                   "\"CSW21\",\"source\":\"/nowhere\"}",
                   "for another language");
  magpie_engine_destroy(engine);
  lexicon_languages_set("MYWORDS", LD_TYPE_UNKNOWN);
  // A new engine finds its language from the data alone.
  engine = magpie_engine_create(data_paths);
  assert_reply_has(engine, "{\"id\":3,\"type\":\"lexica\"}",
                   "\"name\":\"MYWORDS\",\"distribution\":\"english\"");
  char *generate = get_formatted_string(
      "{\"id\":4,\"type\":\"generate\",\"lexicon\":\"MYWORDS\","
      "\"eventIndex\":0,\"rack\":\"AAQIZXE\",\"count\":100,\"gcg\":"
      "\"#character-encoding UTF-8\\n#lexicon MYWORDS\\n#player1 a A\\n"
      "#player2 b B\\n\"}");
  char *moves = engine_request(engine, generate);
  free(generate);
  if (!has_substring(moves, "ZAX") || !has_substring(moves, "QI") ||
      has_substring(moves, "AXE")) {
    log_fatal("the imported lexicon plays other words: %s", moves);
  }
  free(moves);
  magpie_engine_destroy(engine);
  lexicon_languages_set("MYWORDS", LD_TYPE_UNKNOWN);
  error_stack_destroy(errors);
  test_platform_remove_directory_tree(directory);
  free(list_path);
  free(data_paths);
  free(directory);
}

// Sims the two ways to play OON at 13C with a blank for an O, neither of which
// can be crossed there, and returns the finished event. OoN scores 22 and oON
// 21, before any adjustments.
static char *sim_blank_oons(MagpieEngine *engine, const char *adjustments) {
  const char *gcg =
      "#character-encoding UTF-8\n#player1 A A\n#player2 B B\n"
      ">A: JOWERND - +0 0\n>B: YUSIIRA -IUY +0 0\n"
      ">A: JOWERND 8D JOWED +48 48\n>B: ASPIRE? H1 dISPREA. +89 89\n"
      ">A: AEFRNGY 2C AREFY.NG +77 125\n>B: VAPRAXY D1 X.AY +44 133\n"
      ">A: DDEEMNO 9C DOMED +36 161\n>B: APRVESS B2 RAV +44 177\n"
      ">A: HEBINRV 7E VEN. +27 188\n>B: EPSSOII 10B PIES +34 211\n"
      ">A: ABHIQTR 11A QAT +20 208\n>B: FOISTTU A11 .UOIF +54 265\n"
      ">A: HEABLIR 3B .H. +22 230\n>B: TWITITS 12C TWIT +19 284\n"
      ">A: ABEILRC E4 AB +13 243\n>B: CULRITS 15A .RUICT +12 296\n"
      ">A: CEILRNT 4H .ENCIL +20 263\n>B: LGSNNL? L3 N.LL +4 300\n"
      ">A: AEIIUTR M2 TE.IA +18 281\n";
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "{\"id\":46,\"type\":\"analyze\",\"kind\":\"sim\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":19,\"rack\":\"GINOOS?\",\"plies\":2,\"numPlays\":2,"
      "\"iterations\":200,\"seed\":7,\"moves\":[\"13C oON\",\"13C OoN\"]%s,"
      "\"gcg\":",
      adjustments);
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  char *analyze = string_builder_dump_and_destroy(sb, NULL);
  assert_reply_has(engine, analyze, "{\"id\":46,\"started\":true}");
  free(analyze);
  bool saw_snapshot = false;
  return poll_until_finished(engine, &saw_snapshot);
}

// A sim says which play makes another not worth simming, by what each scores
// with its challenge bonus.
static void test_engine_sim_dominated(MagpieEngine *engine) {
  char *finished = sim_blank_oons(engine, "");
  char *best = json_string_after(finished, "\"ucgi\":\"");
  char *dominating = json_string_after(finished, "\"dominatedBy\":\"");
  assert_strings_equal(dominating, best);
  assert(has_substring(finished, "\"move\":\"13C OoN\""));
  assert(json_number_after(finished, "\"score\":") == 22);
  free(dominating);
  free(best);
  free(finished);

  const char *oon_bonus =
      ",\"adjustments\":[{\"move\":\"13C oON\",\"bonus\":5}]";
  finished = sim_blank_oons(engine, oon_bonus);
  best = json_string_after(finished, "\"ucgi\":\"");
  dominating = json_string_after(finished, "\"dominatedBy\":\"");
  assert_strings_equal(dominating, best);
  assert(json_number_after(finished, "\"score\":") == 21);
  free(dominating);
  free(best);
  free(finished);

  // Challenged off, it is a pass.
  const char *off =
      ",\"adjustments\":[{\"move\":\"13C OoN\",\"challengedOff\":true}]";
  finished = sim_blank_oons(engine, off);
  assert(has_substring(finished, "\"winPct\":"));
  assert(!has_substring(finished, "\"dominatedBy\":"));
  free(finished);
}

// A GCG with `settings` (whole lines) before its players and `events` after.
static char *capabilities_gcg(const char *settings, const char *events) {
  return get_formatted_string("#character-encoding UTF-8\n%s"
                              "#player1 alice Alice\n#player2 bob Bob\n%s",
                              settings, events);
}

// A request with `fields` and the GCG.
static char *capabilities_request(const char *fields, const char *gcg) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(sb, "{\"id\":200,%s,\"gcg\":", fields);
  string_builder_add_json_string(sb, gcg);
  string_builder_add_char(sb, '}');
  return string_builder_dump_and_destroy(sb, NULL);
}

// A GCG's header gives the variant and the board that the file names, whether
// or not this engine plays them, and no board for the standard 15x15 one.
static void test_engine_header_rules(MagpieEngine *engine) {
  static const struct {
    const char *settings;
    const char *events;
    const char *rules;
  } cases[] = {
      {"", "", "\"variant\":\"classic\"}"},
      {"#game-type classic\n#board-layout CrosswordGame\n", "",
       "\"variant\":\"classic\"}"},
      {"#game-type WordSmog\n#board-layout standard15\n", "",
       "\"variant\":\"wordsmog\"}"},
      {"#game-type woadwage\r\n", "", "\"variant\":\"woadwage\"}"},
      {"#game-type Some New One\n", "", "\"variant\":\"some new one\"}"},
      {"#board-layout SuperCrosswordGame\n", "",
       "\"variant\":\"classic\",\"board\":{\"name\":\"standard21\","
       "\"dim\":21}}"},
      {"#game-type wordsmog\n#board-layout standard21\n", "",
       "\"variant\":\"wordsmog\",\"board\":{\"name\":\"standard21\","
       "\"dim\":21}}"},
      {"#board-layout asymmetric15\n", "",
       "\"variant\":\"classic\",\"board\":{\"name\":\"asymmetric15\","
       "\"dim\":15}}"},
      // No layout of that name is here, or could be.
      {"#board-layout nowhere\n", "",
       "\"variant\":\"classic\",\"board\":{\"name\":\"nowhere\"}}"},
      {"#board-layout ../layouts/asymmetric15\n", "",
       "\"variant\":\"classic\",\"board\":{\"name\":"
       "\"../layouts/asymmetric15\"}}"},
      // A setting's text in another line is no setting, and one after other
      // text is, as when the GCG is opened.
      {"#title On #game-type wordsmog\n",
       ">alice: AEINRST - +0 0\n#note #board-layout standard21\n",
       "\"variant\":\"classic\"}"},
      {"\xef\xbb\xbf#game-type wordsmog\n", "", "\"variant\":\"wordsmog\"}"},
  };
  for (size_t case_idx = 0; case_idx < sizeof(cases) / sizeof(cases[0]);
       case_idx++) {
    char *gcg =
        capabilities_gcg(cases[case_idx].settings, cases[case_idx].events);
    char *request = capabilities_request(
        "\"type\":\"gcgHeader\",\"fallbackLexicon\":\"CSW21\"", gcg);
    assert_reply_has(engine, request, cases[case_idx].rules);
    assert_reply_has(engine, request,
                     "\"lexicon\":\"CSW21\",\"lexiconFromHeader\":false");
    free(request);
    free(gcg);
  }
  assert_reply_has(engine, "{\"id\":200,\"type\":\"gcgHeader\"}",
                   "\"variant\":\"classic\"}");
}

// The reply to importing a game with these settings.
static char *import_with_settings(MagpieEngine *engine, const char *settings) {
  char *gcg = capabilities_gcg(settings, "");
  char *request = capabilities_request(
      "\"type\":\"game\",\"action\":\"import\",\"lexicon\":\"CSW21\"", gcg);
  char *reply = engine_request(engine, request);
  free(request);
  free(gcg);
  return reply;
}

// A game's board is sent unless it is the standard 15x15 one, also when it is
// this build's default.
static void test_engine_sends_board(MagpieEngine *engine) {
  // NOLINTNEXTLINE(misc-redundant-expression)
  const bool is_default_dim = BOARD_DIM == DEFAULT_BOARD_DIM;
  const char *const standard_15 = "#board-layout CrosswordGame\n";
  const char *const standard_21 = "#board-layout SuperCrosswordGame\n";
  const char *const default_settings[] = {"", is_default_dim ? standard_15
                                                             : standard_21};
  for (int settings_idx = 0; settings_idx < 2; settings_idx++) {
    char *reply = import_with_settings(engine, default_settings[settings_idx]);
    assert(!has_substring(reply, "\"error\":"));
    if (is_default_dim) {
      assert(!has_substring(reply, "\"layout\":"));
    } else {
      assert(has_substring(
          reply, "\"layout\":{\"name\":\"standard21\",\"start\":[10,10],"
                 "\"rows\":["));
    }
    free(reply);
  }
  // A board of another size still fails to open, as does a variant that this
  // engine doesn't know.
  char *other_size =
      import_with_settings(engine, is_default_dim ? standard_21 : standard_15);
  assert(has_substring(other_size, "\"error\":"));
  free(other_size);
  char *unknown_variant =
      import_with_settings(engine, "#game-type Some New One\n");
  assert(has_substring(unknown_variant, "unrecognized game variant"));
  free(unknown_variant);
}

// A GCG of `variant` that starts with these racks, tiles_in_bag tiles in the
// bag, and the others on the board in a block that leaves room to play beside
// it. They make no words, which an analysis doesn't mind.
static char *late_game_gcg(const char *variant, const char *lexicon,
                           const char *const racks[2], int tiles_in_bag) {
  ErrorStack *errors = error_stack_create();
  char *ld_name = ld_get_default_name_from_lexicon_name(lexicon, errors);
  LetterDistribution *ld = ld_create(DEFAULT_TEST_DATA_PATH, ld_name, errors);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);
  StringBuilder *tiles = string_builder_create();
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    // A blank on the board is some letter's.
    char letter = 'e';
    if (ml != BLANK_MACHINE_LETTER) {
      letter = (char)('A' + ml - 1);
    }
    int num_left = ld_get_dist(ld, ml);
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      for (const char *tile = racks[player_idx]; *tile; tile++) {
        num_left -= *tile == letter ? 1 : 0;
      }
    }
    for (int tile_idx = 0; tile_idx < num_left; tile_idx++) {
      string_builder_add_char(tiles, letter);
    }
  }
  ld_destroy(ld);
  free(ld_name);
  // The step takes the sorted tiles in a mixed order, each once, as it is prime
  // and doesn't divide their number.
  const int step = 37;
  const int num_tiles = (int)string_builder_length(tiles);
  assert(num_tiles % step != 0);
  const int num_on_board = num_tiles - tiles_in_bag;
  const int block_width = BOARD_DIM * 3 / 5;
  const int first_row =
      (BOARD_DIM - (num_on_board + block_width - 1) / block_width) / 2;
  StringBuilder *cgp = string_builder_create();
  int num_placed = 0;
  for (int row = 0; row < BOARD_DIM; row++) {
    int num_in_row = 0;
    while (row >= first_row && num_in_row < block_width &&
           num_placed < num_on_board) {
      string_builder_add_char(
          cgp, string_builder_peek(tiles)[num_placed * step % num_tiles]);
      num_placed++;
      num_in_row++;
    }
    string_builder_add_formatted_string(cgp, "%d%s", BOARD_DIM - num_in_row,
                                        row + 1 < BOARD_DIM ? "/" : "");
  }
  assert(num_placed == num_on_board);
  char *settings = get_formatted_string(
      "#lexicon %s\n#game-type %s\n#cgp %s %s/%s 0/0 0\n", lexicon, variant,
      string_builder_peek(cgp), racks[0], racks[1]);
  char *gcg = capabilities_gcg(settings, "");
  free(settings);
  string_builder_destroy(cgp);
  string_builder_destroy(tiles);
  return gcg;
}

// Whether the engine runs an analysis (or threats) on a game of the variant,
// rather than refuse it.
static bool engine_runs_analysis(MagpieEngine *engine, const char *variant,
                                 const char *lexicon, const char *analysis) {
  // RETAIN across the middle of the board.
  char *opening = get_formatted_string("%d%c RETAIN", (BOARD_DIM / 2) + 1,
                                       (char)('A' + (BOARD_DIM / 2) - 4));
  char *challenge_fields = get_formatted_string(
      "\"eventIndex\":0,\"rack\":\"AEINRT\",\"seconds\":1,\"move\":\"%s\"",
      opening);
  char *gcg = NULL;
  const char *fields = NULL;
  if (strings_equal(analysis, "endgame")) {
    // Neither rack has a play, so that the solve is over at once.
    const char *const racks[2] = {"V", "V"};
    gcg = late_game_gcg(variant, lexicon, racks, 0);
    fields = "\"eventIndex\":0,\"plies\":1,\"lines\":1,\"seconds\":5";
  } else if (strings_equal(analysis, "peg")) {
    const char *const racks[2] = {"AEINRST", "DEILOTU"};
    gcg = late_game_gcg(variant, lexicon, racks, 1);
    fields = "\"eventIndex\":0,\"seconds\":2";
  } else {
    char *settings =
        get_formatted_string("#lexicon %s\n#game-type %s\n", lexicon, variant);
    char *event = get_formatted_string(">alice: AEINRT %s +14 14\n", opening);
    gcg = capabilities_gcg(settings, event);
    free(event);
    free(settings);
    fields = "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"iterations\":20,"
             "\"plies\":1,\"numPlays\":2,\"count\":5,\"inference\":false,"
             "\"options\":{}";
    if (strings_equal(analysis, "infer")) {
      fields = "\"eventIndex\":1,\"options\":{\"ibelief\":\"false\"}";
    } else if (strings_equal(analysis, "choose")) {
      fields = "\"eventIndex\":1,\"rack\":\"DEIOSTU\",\"seconds\":1";
    } else if (strings_equal(analysis, "challenge")) {
      fields = challenge_fields;
    }
  }
  char *all_fields =
      strings_equal(analysis, "threats")
          ? get_formatted_string("\"type\":\"threats\",\"lexicon\":\"%s\",%s",
                                 lexicon, fields)
          : get_formatted_string("\"type\":\"analyze\",\"kind\":\"%s\","
                                 "\"lexicon\":\"%s\",%s",
                                 analysis, lexicon, fields);
  char *request = capabilities_request(all_fields, gcg);
  free(all_fields);
  free(challenge_fields);
  free(opening);
  free(gcg);
  char *reply = engine_request(engine, request);
  free(request);
  if (!strings_equal(analysis, "threats") &&
      has_substring(reply, "\"started\":true")) {
    free(reply);
    bool saw_snapshot = false;
    reply = poll_until_finished(engine, &saw_snapshot);
  }
  const bool runs = !has_substring(reply, "\"error\":");
  free(reply);
  return runs;
}

// hello lists, for each variant, just the analyses that the engine runs on its
// games.
static void test_engine_hello_variants(MagpieEngine *engine) {
  char *hello = engine_request(engine, "{\"id\":200,\"type\":\"hello\"}");
  ErrorStack *errors = error_stack_create();
  const JsonValue *parsed = json_parse(hello, errors);
  assert(error_stack_is_empty(errors));
  assert(json_get_int(parsed, "protocol", errors) == 1);
  assert(json_get_int(parsed, "boardDim", errors) == BOARD_DIM);
  assert(json_get_int(parsed, "rackSize", errors) == RACK_SIZE);
  assert(error_stack_is_empty(errors));
  error_stack_destroy(errors);

  const char *const analyses[] = {"sim",    "endgame",   "peg",    "infer",
                                  "choose", "challenge", "threats"};
  const int num_analyses = (int)(sizeof(analyses) / sizeof(analyses[0]));
  const char *const first_variants[] = {"classic", "wordsmog", "woadwage"};
  const JsonValue *variants = json_object_get(parsed, "variants");
  const int num_variants = json_array_length(variants);
  assert(num_variants >= 3);
  for (int variant_idx = 0; variant_idx < num_variants; variant_idx++) {
    const JsonValue *variant = json_array_get(variants, variant_idx);
    const char *name = json_get_string_or_null(variant, "name");
    assert(name);
    if (variant_idx < 3) {
      assert_strings_equal(name, first_variants[variant_idx]);
    }
    // WordSmog's words come from a lexicon of alphagrams.
    const char *needs = json_get_string_or_null(variant, "needs");
    const bool needs_alphagrams = needs && strings_equal(needs, "alphagrams");
    assert(needs_alphagrams == strings_equal(name, "wordsmog"));
    const JsonValue *listed = json_object_get(variant, "analyses");
    int num_found = 0;
    for (int analysis_idx = 0; analysis_idx < num_analyses; analysis_idx++) {
      bool is_listed = false;
      for (int listed_idx = 0; listed_idx < json_array_length(listed);
           listed_idx++) {
        is_listed = is_listed ||
                    strings_equal(json_array_get_string(listed, listed_idx),
                                  analyses[analysis_idx]);
      }
      num_found += is_listed ? 1 : 0;
      const bool runs = engine_runs_analysis(
          engine, name, needs_alphagrams ? "CSW21_alpha" : "CSW21",
          analyses[analysis_idx]);
      if (runs != is_listed) {
        log_fatal("hello %s %s for %s, but the engine %s it",
                  is_listed ? "lists" : "doesn't list", analyses[analysis_idx],
                  name, runs ? "runs" : "refuses");
      }
    }
    // Nothing is listed that this test doesn't know.
    assert(num_found == json_array_length(listed));
  }
  json_destroy(parsed);
  free(hello);
}

// What the engine says of itself and of a game file, at any board size.
void test_engine_capabilities(void) {
  MagpieEngine *engine = magpie_engine_create(DEFAULT_TEST_DATA_PATH);
  assert_reply_has(engine, "{\"id\":200,\"type\":\"configure\",\"threads\":2}",
                   "{\"id\":200}");
  test_engine_header_rules(engine);
  test_engine_sends_board(engine);
  test_engine_hello_variants(engine);
  magpie_engine_destroy(engine);
}

void test_engine_dispatch(void) {
  MagpieEngine *engine = magpie_engine_create(DEFAULT_TEST_DATA_PATH);
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    test_engine_requests(engine);
    test_engine_equity_parts(engine);
    test_engine_sim(engine);
    test_engine_sim_reuses_inference(engine);
    test_engine_sim_restart_reuses_inference(engine);
    test_engine_sim_lists_plays_while_inferring(engine);
    test_engine_opponent_rack(engine);
    test_engine_sim_adjustments(engine);
    test_engine_sim_dominated(engine);
    test_engine_endgame(engine);
    test_engine_peg(engine);
    test_engine_peg_partial_opponent_rack(engine);
    test_engine_peg_draw_solves_exactly(engine);
    test_engine_peg_lists_solved_results(engine);
    test_engine_infer(engine);
    test_engine_choose_and_challenge(engine);
    test_engine_unknown_tiles(engine);
    test_engine_played(engine);
    test_engine_xs(engine);
    test_engine_misscored_import(engine);
    test_engine_pause(engine);
    test_engine_late_game_wordmap(engine);
    test_engine_pool_shift(engine);
    test_engine_command(engine);
    test_engine_import_lexicon();
  } else {
    assert_reply_has(engine, "{\"id\":1,\"type\":\"hello\"}", "\"protocol\":1");
  }
  magpie_engine_destroy(engine);
}
