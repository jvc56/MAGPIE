#include "gcg_scores_test.h"

#include "../src/def/game_history_defs.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/player.h"
#include "../src/impl/config.h"
#include "../src/impl/gcg.h"
#include "../src/str/game_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// Round 1 of the 2026 California Open, to the eighth turn, with John
// O'Laughlin's 13F TRIAD recorded as 23, as it was, where the board gives it
// 24. Cheryl Melvin's phony GI.KO is recorded a point short and taken off
// for what was recorded, and her G.EEK two points over.
const char *const MISSCORED_TEST_GCG = "#lexicon CSW24\n"
                                       "#player1 olaugh olaugh\n"
                                       "#player2 cheryl cheryl\n"
                                       ">olaugh: BCDENOY 8D YCOND +30 30\n"
                                       ">cheryl: DEOR E8 .ORED +16 16\n"
                                       ">olaugh: AABERST 7H ABREAST +66 96\n"
                                       ">cheryl: CLP F6 CL.P +18 34\n"
                                       ">olaugh: AGMNNOW M3 GOWN.MAN +80 176\n"
                                       ">cheryl: AW 8M .AW +26 60\n"
                                       ">olaugh: AEFHILS 12E .EALFISH +82 258\n"
                                       ">cheryl: AERSTTV D1 TRAVEST. +80 140\n"
                                       ">olaugh: ?AIIOOR 1D .ORII +15 273\n"
                                       ">cheryl: GINNNU 3G GUNNIN. +12 152\n"
                                       ">olaugh: ?ADIOPR 10J PIA.O +15 288\n"
                                       ">cheryl: EEGIKO L1 GI.KO +40 192\n"
                                       ">cheryl: EEGIKO -- -40 152\n"
                                       ">olaugh: ?ADRRTU L1 RU.T +14 302\n"
                                       ">cheryl: EEGIKO 1K G.EEK +32 184\n"
                                       ">olaugh: ?ADDIRT 13F TRIAD +23 325\n";

enum {
  GINKO_EVENT_INDEX = 11,
  GINKO_OFF_EVENT_INDEX = 12,
  GEEEK_EVENT_INDEX = 14,
  TRIAD_EVENT_INDEX = 15,
  MISSCORED_TEST_EVENTS = 16,
};

static void assert_misscored(const GameHistory *game_history, int event_index,
                             int recorded, int calculated) {
  const GameEvent *event = game_history_get_event(game_history, event_index);
  assert(game_event_is_misscored(event));
  assert(game_event_get_move_score(event) == int_to_equity(recorded));
  assert(game_event_get_calculated_move_score(event) ==
         int_to_equity(calculated));
}

// The misscored plays are marked, with both scores, and only they are.
static void assert_misscored_events(const GameHistory *game_history) {
  assert(game_history_get_num_events(game_history) == MISSCORED_TEST_EVENTS);
  assert_misscored(game_history, GINKO_EVENT_INDEX, 40, 41);
  assert_misscored(game_history, GEEEK_EVENT_INDEX, 32, 30);
  assert_misscored(game_history, TRIAD_EVENT_INDEX, 23, 24);
  for (int event_idx = 0; event_idx < MISSCORED_TEST_EVENTS; event_idx++) {
    if (event_idx == GINKO_EVENT_INDEX || event_idx == GEEEK_EVENT_INDEX ||
        event_idx == TRIAD_EVENT_INDEX) {
      continue;
    }
    const GameEvent *event = game_history_get_event(game_history, event_idx);
    assert(!game_event_is_misscored(event));
    assert(game_event_get_calculated_move_score(event) ==
           game_event_get_move_score(event));
  }
}

static void assert_scores(const Config *config, int first, int second) {
  const Game *game = config_get_game(config);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(first));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(second));
}

// The parse's error message, with the parse's status checked.
static char *parse_error(Config *config, const char *gcg,
                         error_code_t expected_status) {
  ErrorStack *error_stack = error_stack_create();
  config_parse_gcg_string(config, gcg, config_get_game_history(config),
                          error_stack);
  assert(error_stack_top(error_stack) == expected_status);
  char *message = error_stack_get_string_and_reset(error_stack);
  error_stack_destroy(error_stack);
  return message;
}

static void test_recorded_scores_load(void) {
  Config *config =
      config_create_or_die("set -lex CSW24 -s1 score -s2 score -threads 2");
  assert(config_get_gcg_scores(config) == GCG_SCORES_RECORDED);
  GameHistory *game_history = config_get_game_history(config);
  assert(test_parse_gcg_string(MISSCORED_TEST_GCG, config, game_history) ==
         ERROR_STATUS_SUCCESS);
  assert_misscored_events(game_history);

  // The totals are the recorded ones, the board's scores aside.
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_scores(config, 325, 184);
  assert_config_exec_status(config, "goto 15", ERROR_STATUS_SUCCESS);
  assert_scores(config, 302, 184);
  // The phony counted its recorded 40, and taking it off took 40 back.
  assert_config_exec_status(config, "goto 12", ERROR_STATUS_SUCCESS);
  assert_scores(config, 288, 192);
  assert_config_exec_status(config, "goto 13", ERROR_STATUS_SUCCESS);
  assert_scores(config, 288, 152);
  // Moving about replays the game, validating it again: the marks stay.
  assert_misscored_events(game_history);

  // The game shows the board's score and the recorded one.
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  GameStringOptions *gso = game_string_options_create_default();
  StringBuilder *game_sb = string_builder_create();
  string_builder_add_game(config_get_game(config), NULL, gso, game_history,
                          game_sb);
  assert(has_substring(string_builder_peek(game_sb), "TRIAD 24 (recorded 23)"));
  string_builder_destroy(game_sb);
  game_string_options_destroy(gso);

  // Written back, the GCG keeps the recorded scores, and reads back the same.
  StringBuilder *gcg_sb = string_builder_create();
  string_builder_add_gcg(gcg_sb, config_get_ld(config), game_history, false);
  char *written = string_builder_dump_and_destroy(gcg_sb, NULL);
  assert(has_substring(written, " L1 GI.KO +40 192\n"));
  assert(has_substring(written, " -- -40 152\n"));
  assert(has_substring(written, " 1K G.EEK +32 184\n"));
  assert(has_substring(written, " 13F TRIAD +23 325\n"));
  assert(test_parse_gcg_string(written, config, game_history) ==
         ERROR_STATUS_SUCCESS);
  assert_misscored_events(game_history);
  free(written);

  // The totals still have to follow from the recorded scores.
  char *bad_total = string_duplicate(MISSCORED_TEST_GCG);
  char *triad_total = strstr(bad_total, "TRIAD +23 325");
  assert(triad_total);
  triad_total[strlen("TRIAD +23 32")] = '6';
  char *message = parse_error(config, bad_total,
                              ERROR_STATUS_GCG_PARSE_CUMULATIVE_SCORING_ERROR);
  assert(has_substring(message, "calculated cumulative score (325) does not "
                                "match the cumulative score in the GCG (326)"));
  free(message);
  free(bad_total);
  config_destroy(config);
}

static void test_strict_scores_refuse(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -s1 score -s2 score -threads 2 -gcgscores strict");
  assert(config_get_gcg_scores(config) == GCG_SCORES_STRICT);
  // The first misscored play stops the load: its scores in points.
  char *message = parse_error(config, MISSCORED_TEST_GCG,
                              ERROR_STATUS_GCG_PARSE_MOVE_SCORING_ERROR);
  assert(has_substring(message, "calculated move score (41) does not match "
                                "the move score in the GCG (40) for move: "
                                "L1 GI.KO"));
  free(message);
  assert_config_exec_status(config, "set -gcgscores recorded",
                            ERROR_STATUS_SUCCESS);
  assert(config_get_gcg_scores(config) == GCG_SCORES_RECORDED);
  assert(test_parse_gcg_string(MISSCORED_TEST_GCG, config,
                               config_get_game_history(config)) ==
         ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -gcgscores loose",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);
  config_destroy(config);
}

// Inference reads the last play, TRIAD, at the board's 24: the plays it
// weighs it against are scored by the board.
static void test_misscored_inference(void) {
  Config *config = config_create_or_die(
      "set -lex CSW24 -s1 equity -s2 equity -threads 2 -numplays 20");
  assert(test_parse_gcg_string(MISSCORED_TEST_GCG, config,
                               config_get_game_history(config)) ==
         ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "infer", ERROR_STATUS_SUCCESS);
  assert(inference_results_get_target_score(
             config_get_inference_results(config)) == int_to_equity(24));
  config_destroy(config);
}

// Analysis runs over a game with misscored plays.
static void test_misscored_analyze(void) {
  Config *config = config_create_or_die("set -lex CSW24 -plies 0 -threads 2");
  assert(test_parse_gcg_string(MISSCORED_TEST_GCG, config,
                               config_get_game_history(config)) ==
         ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "analyze", ERROR_STATUS_SUCCESS);
  config_destroy(config);
}

void test_gcg_scores(void) {
  test_recorded_scores_load();
  test_strict_scores_refuse();
  test_misscored_inference();
  test_misscored_analyze();
}
