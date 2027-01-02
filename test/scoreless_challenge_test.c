#include "scoreless_challenge_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/board.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/validated_move.h"
#include "../src/impl/browser_game.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/gcg.h"
#include "../src/impl/play_chooser.h"
#include "../src/impl/rack_draw.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// The players' racks, and what each loses for theirs when nobody goes out.
static const char *const FIRST_RACK = "ABCDEFG";
static const char *const SECOND_RACK = "IIOQUUZ";
static const char *const THIRD_RACK = "EEEILNR";
enum {
  FIRST_PENALTY = 16,
  SECOND_PENALTY = 25,
  THIRD_PENALTY = 7,
  // The phony's own tiles, QZI
  NUM_PHONY_TILES = 3,
  PHONY_TILES_PENALTY = 21,
  CENTER = BOARD_DIM / 2,
  // The position of success_standard with an empty bag: the events before it,
  // the players' scores, and what PROLIXI would score.
  NUM_EMPTY_BAG_EVENTS = 26,
  EMPTY_BAG_OFFENDER_SCORE = 516,
  EMPTY_BAG_CHALLENGER_SCORE = 362,
  EMPTY_BAG_PHONY_SCORE = 16,
};

static Config *create_test_config(void) {
  return config_create_or_die("set -lex CSW21 -wmp false -s1 equity -s2 equity "
                              "-r1 all -r2 all -numplays 1 -threads 1");
}

static void commit_with_rack(Config *config, const char *rack,
                             const char *move) {
  char *rack_command = get_formatted_string("rack %s", rack);
  load_and_exec_config_or_die(config, rack_command);
  free(rack_command);
  char *commit_command = get_formatted_string("commit %s", move);
  load_and_exec_config_or_die(config, commit_command);
  free(commit_command);
}

// The phony QZI across the center square, from the second rack.
static char *get_phony(void) {
  return get_formatted_string("%d%c QZI", CENTER + 1, 'A' + CENTER);
}

static void commit_phony(Config *config) {
  char *phony = get_phony();
  commit_with_rack(config, SECOND_RACK, phony);
  free(phony);
}

static void assert_position(const Config *config, int first_score,
                            int second_score, int num_played_events,
                            int num_events, game_end_reason_t end_reason) {
  const Game *game = config_get_game(config);
  const GameHistory *history = config_get_game_history(config);
  assert(player_get_score(game_get_player(game, 0)) ==
         int_to_equity(first_score));
  assert(player_get_score(game_get_player(game, 1)) ==
         int_to_equity(second_score));
  assert(game_history_get_num_played_events(history) == num_played_events);
  assert(game_history_get_num_events(history) == num_events);
  assert(game_get_game_end_reason(game) == end_reason);
}

static void assert_penalty(const Config *config, int event_index,
                           int player_index, const char *rack, int penalty) {
  const GameEvent *event =
      game_history_get_event(config_get_game_history(config), event_index);
  assert(game_event_get_type(event) == GAME_EVENT_END_RACK_PENALTY);
  assert(game_event_get_player_index(event) == player_index);
  assert(game_event_get_score_adjustment(event) == int_to_equity(-penalty));
  assert_rack_equals_string(config_get_ld(config),
                            game_event_get_const_rack(event), rack);
}

static char *get_record(const Config *config) {
  StringBuilder *record = string_builder_create();
  string_builder_add_gcg(record, config_get_ld(config),
                         config_get_game_history(config), false);
  return string_builder_dump_and_destroy(record, NULL);
}

static void load_record(Config *config, const char *record) {
  ErrorStack *error_stack = error_stack_create();
  config_parse_gcg_string(config, record, config_get_game_history(config),
                          error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("the record didn't load: %s", record);
  }
  error_stack_destroy(error_stack);
}

// The record of the game loads and is written back the same, and each of its
// positions has the same scores and end when stepped to.
static void assert_record_round_trips(const Config *config) {
  char *record = get_record(config);
  Config *reader = create_test_config();
  load_record(reader, record);
  load_and_exec_config_or_die(reader, "goto end");
  char *rewritten = get_record(reader);
  assert_strings_equal(record, rewritten);
  assert_games_are_equal(config_get_game(config), config_get_game(reader),
                         true);
  free(rewritten);
  free(record);
  config_destroy(reader);
}

// Five passes, then a phony that is challenged off.
static void play_to_phony_after_passes(Config *config) {
  for (int pass_idx = 0; pass_idx < MAX_SCORELESS_TURNS - 1; pass_idx++) {
    commit_with_rack(config, pass_idx % 2 == 0 ? FIRST_RACK : SECOND_RACK,
                     "pass");
  }
  commit_phony(config);
}

static void test_challenge_ends_game(void) {
  Config *config = create_test_config();
  play_to_phony_after_passes(config);
  const int phony_score = equity_to_int(
      player_get_score(game_get_player(config_get_game(config), 1)));
  assert(phony_score > 0);
  assert_position(config, 0, phony_score, 6, 6, GAME_END_REASON_NONE);

  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -FIRST_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(game_event_get_type(
             game_history_get_event(config_get_game_history(config), 6)) ==
         GAME_EVENT_PHONY_TILES_RETURNED);
  assert_penalty(config, 7, 0, FIRST_RACK, FIRST_PENALTY);
  assert_penalty(config, 8, 1, SECOND_RACK, SECOND_PENALTY);
  assert(board_get_tiles_played(game_get_board(config_get_game(config))) == 0);
  assert_record_round_trips(config);

  assert_config_exec_status(config, "commit pass",
                            ERROR_STATUS_COMMIT_GAME_OVER);
  assert_config_exec_status(config, "unchallenge",
                            ERROR_STATUS_CHALLENGE_NO_PREVIOUS_CHALLENGE_BONUS);

  // Back to the phony, a step at a time, and forward again.
  load_and_exec_config_or_die(config, "previous");
  assert_position(config, -FIRST_PENALTY, 0, 8, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  load_and_exec_config_or_die(config, "previous");
  assert_position(config, 0, 0, 7, 9, GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_config_exec_status(config, "commit pass",
                            ERROR_STATUS_COMMIT_GAME_OVER);
  assert_config_exec_status(
      config, "unchallenge",
      ERROR_STATUS_CHALLENGE_CANNOT_UNCHALLENGE_PHONY_TILES_RETURNED);
  load_and_exec_config_or_die(config, "previous");
  assert_position(config, 0, phony_score, 6, 9, GAME_END_REASON_NONE);
  load_and_exec_config_or_die(config, "next");
  load_and_exec_config_or_die(config, "next");
  load_and_exec_config_or_die(config, "next");
  assert_position(config, -FIRST_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);

  // The phony can be challenged again, or stand after all.
  load_and_exec_config_or_die(config, "goto 6");
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -FIRST_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  load_and_exec_config_or_die(config, "overtimepenalty Player_1 -10");
  assert_position(config, -FIRST_PENALTY - 10, -SECOND_PENALTY, 10, 10,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_record_round_trips(config);
  load_and_exec_config_or_die(config, "goto 6");
  commit_with_rack(config, FIRST_RACK, "pass");
  assert_position(config, 0, phony_score, 7, 7, GAME_END_REASON_NONE);
  config_destroy(config);
}

// Every scoreless turn can be a phony that came off.
static void test_all_turns_lost(void) {
  Config *config = create_test_config();
  char *first_phony =
      get_formatted_string("%d%c BCDF", CENTER + 1, 'A' + CENTER);
  for (int turn_idx = 0; turn_idx < MAX_SCORELESS_TURNS; turn_idx++) {
    if (turn_idx % 2 == 0) {
      commit_with_rack(config, FIRST_RACK, first_phony);
    } else {
      commit_phony(config);
    }
    assert(game_get_game_end_reason(config_get_game(config)) ==
           GAME_END_REASON_NONE);
    load_and_exec_config_or_die(config, "challenge");
  }
  assert_position(config, -FIRST_PENALTY, -SECOND_PENALTY, 14, 14,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_penalty(config, 12, 0, FIRST_RACK, FIRST_PENALTY);
  assert_penalty(config, 13, 1, SECOND_RACK, SECOND_PENALTY);
  assert_record_round_trips(config);
  free(first_phony);
  config_destroy(config);
}

// A challenger who last exchanged is penalized for the rack they drew, never
// for the one they passed with before.
static void test_challenger_who_exchanged(void) {
  Config *config = create_test_config();
  for (int turn_idx = 0; turn_idx < 2; turn_idx++) {
    commit_with_rack(config, FIRST_RACK, "pass");
    commit_with_rack(config, SECOND_RACK, "pass");
  }
  commit_with_rack(config, FIRST_RACK, "ex ABCDFG");
  commit_phony(config);
  // A rack that isn't known can't be scored: the phony stays for now.
  assert_config_exec_status(config, "challenge",
                            ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND);
  assert(game_history_get_num_events(config_get_game_history(config)) == 6);
  char *rack_command = get_formatted_string("rack %s", THIRD_RACK);
  load_and_exec_config_or_die(config, rack_command);
  free(rack_command);
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -THIRD_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_penalty(config, 7, 0, THIRD_RACK, THIRD_PENALTY);
  assert_record_round_trips(config);

  // The rack can also come with the exchange.
  load_and_exec_config_or_die(config, "goto 4");
  char *exchange = get_formatted_string("ex ABCDFG %s", THIRD_RACK);
  commit_with_rack(config, FIRST_RACK, exchange);
  free(exchange);
  commit_phony(config);
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -THIRD_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);

  // It belongs to that game, not to the next one loaded.
  char *record = get_record(config);
  load_and_exec_config_or_die(config, "goto 4");
  exchange = get_formatted_string("ex ABCDFG %s", THIRD_RACK);
  commit_with_rack(config, FIRST_RACK, exchange);
  free(exchange);
  load_and_exec_config_or_die(config, "new");
  play_to_phony_after_passes(config);
  char *passes = get_record(config);
  load_record(config, record);
  load_and_exec_config_or_die(config, "goto 4");
  exchange = get_formatted_string("ex ABCDFG %s", THIRD_RACK);
  commit_with_rack(config, FIRST_RACK, exchange);
  free(exchange);
  load_record(config, passes);
  load_and_exec_config_or_die(config, "goto end");
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -FIRST_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  free(passes);
  free(record);
  config_destroy(config);
}

// A pass right after a phony came off ends the game with a penalty for the
// phony's rack, not for that of an older pass.
static void test_pass_after_lost_turn(void) {
  Config *config = create_test_config();
  commit_with_rack(config, SECOND_RACK, "pass");
  commit_with_rack(config, FIRST_RACK, "pass");
  commit_with_rack(config, SECOND_RACK, "ex IIOQUUZ");
  commit_with_rack(config, FIRST_RACK, "pass");
  char *phony = get_formatted_string("%d%c LNR", CENTER + 1, 'A' + CENTER);
  commit_with_rack(config, THIRD_RACK, phony);
  load_and_exec_config_or_die(config, "challenge");
  commit_with_rack(config, FIRST_RACK, "pass");
  assert_position(config, -THIRD_PENALTY, -FIRST_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_penalty(config, 7, 0, THIRD_RACK, THIRD_PENALTY);
  assert_penalty(config, 8, 1, FIRST_RACK, FIRST_PENALTY);
  assert_record_round_trips(config);

  // A phony's rack given in part isn't filled up with random tiles: that of the
  // older pass serves.
  load_and_exec_config_or_die(config, "new");
  for (int turn_idx = 0; turn_idx < 2; turn_idx++) {
    commit_with_rack(config, THIRD_RACK, "pass");
    commit_with_rack(config, FIRST_RACK, "pass");
  }
  commit_with_rack(config, "LNR", phony);
  load_and_exec_config_or_die(config, "challenge");
  commit_with_rack(config, FIRST_RACK, "pass");
  assert_penalty(config, 7, 0, THIRD_RACK, THIRD_PENALTY);

  // Nor is it for the phony's rack, once that was exchanged.
  load_and_exec_config_or_die(config, "new");
  for (int turn_idx = 0; turn_idx < 2; turn_idx++) {
    commit_with_rack(config, THIRD_RACK, phony);
    load_and_exec_config_or_die(config, "challenge");
    commit_with_rack(config, FIRST_RACK, "pass");
  }
  commit_with_rack(config, THIRD_RACK, "ex LNR");
  load_and_exec_config_or_die(config, "rack ABCDEFG");
  assert_config_exec_status(config, "commit pass",
                            ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND);
  free(phony);
  config_destroy(config);
}

// A record whose players went on after the sixth scoreless turn still loads,
// and the game goes on in it. One that stops there has ended.
static void test_record_that_went_on(void) {
  Config *config = create_test_config();
  play_to_phony_after_passes(config);
  char *record = get_record(config);
  const int phony_score = equity_to_int(
      player_get_score(game_get_player(config_get_game(config), 1)));
  StringBuilder *text = string_builder_create();
  string_builder_add_formatted_string(text, "%s>Player_2: %s -- -%d 0\n",
                                      record, SECOND_RACK, phony_score);
  char *stopped = string_builder_dump(text, NULL);
  string_builder_add_formatted_string(text, ">Player_1: %s %d%c BADGE +22 22\n",
                                      FIRST_RACK, CENTER + 1, 'A' + CENTER);
  load_record(config, string_builder_peek(text));
  load_and_exec_config_or_die(config, "goto 7");
  assert_position(config, 0, 0, 7, 8, GAME_END_REASON_NONE);
  load_and_exec_config_or_die(config, "next");
  assert(game_get_game_end_reason(config_get_game(config)) ==
         GAME_END_REASON_NONE);
  assert(game_get_consecutive_scoreless_turns(config_get_game(config)) == 0);
  commit_with_rack(config, SECOND_RACK, "pass");
  assert(game_history_get_num_events(config_get_game_history(config)) == 9);
  assert_record_round_trips(config);

  load_record(config, stopped);
  load_and_exec_config_or_die(config, "goto end");
  assert_position(config, -FIRST_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  free(stopped);
  string_builder_destroy(text);
  free(record);
  config_destroy(config);
}

// Loads success_standard up to its empty bag, where HastyBot holds I and
// RightBehindYou OST, with five passes from the racks as given there, and
// HastyBot going out with a phony.
static void load_empty_bag_record(Config *config, const char *offender_rack,
                                  const char *challenger_rack) {
  load_and_exec_config_or_die(config, "load testdata/gcgs/success_standard");
  char *record = get_record(config);
  char *last_turns = strstr(record, ">RightBehindYou: OST D11");
  assert(last_turns);
  *last_turns = '\0';
  StringBuilder *text = string_builder_create();
  string_builder_add_string(text, record);
  free(record);
  for (int pass_idx = 0; pass_idx < MAX_SCORELESS_TURNS - 1; pass_idx++) {
    const bool is_challenger = pass_idx % 2 == 0;
    string_builder_add_formatted_string(
        text, ">%s: %s - +0 %d\n",
        is_challenger ? "RightBehindYou" : "HastyBot",
        is_challenger ? challenger_rack : offender_rack,
        is_challenger ? EMPTY_BAG_CHALLENGER_SCORE : EMPTY_BAG_OFFENDER_SCORE);
  }
  string_builder_add_formatted_string(
      text, ">HastyBot: %s 15H ......I +%d %d\n", offender_rack,
      EMPTY_BAG_PHONY_SCORE, EMPTY_BAG_OFFENDER_SCORE + EMPTY_BAG_PHONY_SCORE);
  load_record(config, string_builder_peek(text));
  string_builder_destroy(text);
  load_and_exec_config_or_die(config, "goto end");
}

static void test_empty_bag(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = create_test_config();
  load_and_exec_config_or_die(config, "load testdata/gcgs/success_standard");
  // The bag is empty: the first player holds I and the second OST.
  load_and_exec_config_or_die(config, "goto 26");
  for (int pass_idx = 0; pass_idx < MAX_SCORELESS_TURNS - 1; pass_idx++) {
    load_and_exec_config_or_die(config, "commit pass");
  }
  const int num_events =
      game_history_get_num_events(config_get_game_history(config));
  // Going out with a phony that comes off is the sixth.
  load_and_exec_config_or_die(config, "commit 15H ......I");
  assert(game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, 515, 359, num_events + 4, num_events + 4,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_record_round_trips(config);
  config_destroy(config);
}

static char *get_empty_board(void) {
  StringBuilder *board = string_builder_create();
  for (int row = 0; row < BOARD_DIM; row++) {
    string_builder_add_formatted_string(board, "%s%d", row ? "/" : "",
                                        BOARD_DIM);
  }
  return string_builder_dump_and_destroy(board, NULL);
}

static void assert_browser_game_ended(char *result) {
  if (!has_substring(result, "\"ended\":true") ||
      !has_substring(result, ">B: IIOQUUZ -- -42 0") ||
      !has_substring(result, ">A: ABCDEFG (ABCDEFG) -16 -16") ||
      !has_substring(result, ">B: IIOQUUZ (IIOQUUZ) -25 -25")) {
    log_fatal("the sixth scoreless turn didn't end the game: %s", result);
  }
  free(result);
}

// The ways a phony comes off in MAGPIEdx's games and records.
static void test_browser_challenges(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  const char *passes = "#lexicon CSW24\n#player1 A Alice\n#player2 B Bob\n"
                       ">A: ABCDEFG - +0 0\n>B: IIOQUUZ - +0 0\n"
                       ">A: ABCDEFG - +0 0\n>B: IIOQUUZ - +0 0\n"
                       ">A: ABCDEFG - +0 0\n";
  char *record = get_formatted_string("%s>B: IIOQUUZ 8H QZI +42 42\n", passes);
  char *board = get_empty_board();
  char *before = get_formatted_string("%s ABCDEFG/IIOQUUZ 0/0 5", board);
  // The offender drew new tiles while the phony was on the board.
  const char *after = "15/15/15/15/15/15/15/7QZI5/15/15/15/15/15/15/15 "
                      "ABCDEFG/EEEIOUU 0/42 0";
  assert_browser_game_ended(browser_game_action(
      passes, "CSW24", 5, "", "8H QZI", "", BROWSER_GAME_LIVE_MOVE, before, 42,
      1, BROWSER_CHALLENGE_SINGLE));
  assert_browser_game_ended(browser_game_action(
      record, "CSW24", 6, "", "", "", BROWSER_GAME_LIVE_CHALLENGE, after, 42, 0,
      BROWSER_CHALLENGE_SINGLE));
  // The racks of that game don't stay behind for the next record.
  assert_browser_game_ended(browser_game_action(
      record, "CSW24", 6, "", "", "", BROWSER_GAME_CHALLENGE, "", 0, 0, 0));
  free(before);
  free(board);
  free(record);
  browser_game_cache_destroy();
}

// MAGPIEdx's records of games in which a rack isn't known.
static void test_browser_unknown_rack(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  const char *passes = "#lexicon CSW24\n#player1 A Alice\n#player2 B Bob\n"
                       ">A: _______ - +0 0\n>B: IIOQUUZ - +0 0\n"
                       ">A: _______ - +0 0\n>B: IIOQUUZ - +0 0\n"
                       ">A: _______ - +0 0\n";
  char *record = get_formatted_string("%s>B: IIOQUUZ 8H QZI +42 42\n", passes);
  char *stopped = get_formatted_string("%s>B: IIOQUUZ -- -42 0\n", record);
  char *went_on = get_formatted_string("%s>A: _______ - +0 0\n", record);
  char *board = get_empty_board();
  char *before = get_formatted_string("%s ABCDEFG/IIOQUUZ 0/0 5", board);
  const char *after = "15/15/15/15/15/15/15/7QZI5/15/15/15/15/15/15/15 "
                      "ABCDEFG/EEEIOUU 0/42 0";

  // The record alone can't say what the challenger loses.
  char *result = browser_game_action(record, "CSW24", 6, "", "", "",
                                     BROWSER_GAME_CHALLENGE, "", 0, 0, 0);
  assert(has_substring(result, "is not fully known"));
  free(result);
  // A record that stops there stays as it is, and a note can be put in it.
  result = browser_game_action(stopped, "CSW24", 7, "", "", "six in a row",
                               BROWSER_GAME_NOTE, "", 0, 0, 0);
  assert(!has_substring(result, "\"error\""));
  assert(has_substring(result, "six in a row"));
  assert(!has_substring(result, ">A: ABCDEFG"));
  free(result);

  // A live game's racks are known, also when later turns are discarded.
  assert_browser_game_ended(browser_game_action(
      record, "CSW24", 6, "", "", "", BROWSER_GAME_LIVE_CHALLENGE, after, 42, 0,
      BROWSER_CHALLENGE_SINGLE));
  assert_browser_game_ended(browser_game_action(
      went_on, "CSW24", 5, "", "8H QZI", "", BROWSER_GAME_LIVE_MOVE, before, 42,
      1, BROWSER_CHALLENGE_SINGLE));
  // So are those of a position under review.
  result = browser_game_action(went_on, "CSW24", 5, "", "pass", "",
                               BROWSER_GAME_COMMIT, before, 42, 1, 0);
  assert(has_substring(result, ">A: ABCDEFG (ABCDEFG) -16 -16"));
  assert(has_substring(result, ">B: IIOQUUZ (IIOQUUZ) -25 -25"));
  free(result);
  free(before);
  free(board);
  free(went_on);
  free(stopped);
  free(record);
  browser_game_cache_destroy();
}

// The play chooser values taking the phony off as the end of the game.
static void test_play_chooser(void) {
  Config *config = create_test_config();
  char *board = get_empty_board();
  char *command = get_formatted_string("cgp %s %s/%s 100/130 5", board,
                                       SECOND_RACK, FIRST_RACK);
  load_and_exec_config_or_die(config, command);
  free(command);
  free(board);
  Game *game = config_get_game(config);
  ErrorStack *error_stack = error_stack_create();
  char *phony = get_phony();
  ValidatedMoves *vms =
      validated_moves_create(game, 0, phony, true, true, error_stack);
  free(phony);
  assert(error_stack_is_empty(error_stack));
  assert(validated_moves_is_phony(vms, 0));
  const Move *phony_move = validated_moves_get_move(vms, 0);
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .enable_challenges = true,
      .challenge_decision_seconds = 1.0,
      .num_threads = 1,
      .seed = 42,
  };
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  ChallengeDecision decision;
  play_chooser_decide_challenge(play_chooser, game, phony_move, &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(decision.move_is_phony);
  // The chooser sees QZI come off but not the other four tiles, which the
  // player whose phony it is loses too: the mean of every draw of them.
  const LetterDistribution *ld = config_get_ld(config);
  double unseen_score = 0.0;
  double num_unseen_tiles = 0.0;
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    unseen_score +=
        ld_get_dist(ld, ml) * equity_to_double(ld_get_score(ld, ml));
    num_unseen_tiles += ld_get_dist(ld, ml);
  }
  unseen_score -= FIRST_PENALTY + PHONY_TILES_PENALTY;
  num_unseen_tiles -= RACK_SIZE + NUM_PHONY_TILES;
  const double expected_spread =
      30 - FIRST_PENALTY + PHONY_TILES_PENALTY +
      (RACK_SIZE - NUM_PHONY_TILES) * unseen_score / num_unseen_tiles;
  assert(within_epsilon(decision.challenge_value, expected_spread));

  // So the value doesn't depend on which tiles those are.
  Game *other_game = game_duplicate(game);
  return_rack_to_bag(other_game, 0);
  Rack other_rack;
  rack_set_dist_size_and_reset(&other_rack, ld_get_size(ld));
  rack_set_to_string(ld, &other_rack, "AEIIQTZ");
  assert(draw_rack_from_bag(other_game, 0, &other_rack));
  play_chooser_decide_challenge(play_chooser, other_game, phony_move, &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(within_epsilon(decision.challenge_value, expected_spread));
  game_destroy(other_game);
  play_chooser_destroy(play_chooser);

  game_set_backup_mode(game, BACKUP_MODE_GCG);
  play_move_without_drawing_tiles(phony_move, game);
  assert(!game_over(game));
  play_chooser_challenge_off(game, phony_move);
  game_set_backup_mode(game, BACKUP_MODE_OFF);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(game_get_player_on_turn_index(game) == 1);

  validated_moves_destroy(vms);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// By command, the advice is the same whatever the seed.
static void test_challenge_advice(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = create_test_config();
  char *board = get_empty_board();
  char *command = get_formatted_string("cgp %s %s/%s 110/100 5", board,
                                       SECOND_RACK, FIRST_RACK);
  free(board);
  for (int seed = 1; seed <= 6; seed++) {
    char *seed_command = get_formatted_string("set -seed %d", seed);
    load_and_exec_config_or_die(config, seed_command);
    free(seed_command);
    load_and_exec_config_or_die(config, command);
    load_and_exec_config_or_die(config, "decidechallenge 8H.QZI 0.2");
    bool should_challenge = false;
    assert(config_get_challenge_decision(config, &should_challenge));
    assert(should_challenge);
  }
  free(command);
  config_destroy(config);
}

static void assert_empty_bag_challenge_refused(Config *config,
                                               const char *expected_advice) {
  ErrorStack *error_stack = error_stack_create();
  config_load_command(config, "challenge", error_stack);
  assert(error_stack_is_empty(error_stack));
  config_execute_command(config, error_stack);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND);
  char *message = error_stack_get_string_and_reset(error_stack);
  assert(strstr(message, expected_advice));
  free(message);
  error_stack_destroy(error_stack);
  // The phony stays.
  assert(game_history_get_num_events(config_get_game_history(config)) ==
         NUM_EMPTY_BAG_EVENTS + MAX_SCORELESS_TURNS);
}

static void assert_empty_bag_challenge_ends_game(Config *config) {
  load_and_exec_config_or_die(config, "challenge");
  const int num_events = NUM_EMPTY_BAG_EVENTS + MAX_SCORELESS_TURNS + 3;
  assert_position(config, EMPTY_BAG_OFFENDER_SCORE - 1,
                  EMPTY_BAG_CHALLENGER_SCORE - 3, num_events, num_events,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_record_round_trips(config);
}

// With an empty bag a rack can be short, and the challenger holds what is left.
// What error 212 says to do works.
static void test_empty_bag_with_wrong_racks(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = create_test_config();
  // The challenger's rack lacks a tile, and the record doesn't say so.
  load_empty_bag_record(config, "I", "OS");
  assert_empty_bag_challenge_ends_game(config);
  load_empty_bag_record(config, "I", "OS");
  load_and_exec_config_or_die(config, "rack OS");
  assert_empty_bag_challenge_refused(config, "not all the tiles left");
  load_and_exec_config_or_die(config, "rack OST");
  assert_empty_bag_challenge_ends_game(config);

  // Only the number of tiles of each rack is known.
  load_empty_bag_record(config, "_", "___");
  load_and_exec_config_or_die(config, "rack OST");
  assert_empty_bag_challenge_ends_game(config);

  // Not even that, so that the phony's rack is the one to set.
  load_empty_bag_record(config, "_______", "_______");
  load_and_exec_config_or_die(config, "rack OST");
  assert_empty_bag_challenge_refused(config, "go back to the turn before");
  load_and_exec_config_or_die(config, "previous");
  load_and_exec_config_or_die(config, "rack I");
  load_and_exec_config_or_die(config, "commit 15H ......I");
  assert_empty_bag_challenge_ends_game(config);
  config_destroy(config);
}

// Five passes, the first player's from a rack the record doesn't know, and a
// phony from the second player's rack as given.
static char *get_unknown_rack_record(const char *challenger_rack,
                                     const char *phony_rack) {
  StringBuilder *record = string_builder_create();
  string_builder_add_string(
      record, "#lexicon CSW21\n#player1 A Alice\n#player2 B Bob\n");
  for (int pass_idx = 0; pass_idx < MAX_SCORELESS_TURNS - 1; pass_idx++) {
    string_builder_add_formatted_string(
        record, ">%s: %s - +0 0\n", pass_idx % 2 == 0 ? "A" : "B",
        pass_idx % 2 == 0 ? challenger_rack : phony_rack);
  }
  string_builder_add_formatted_string(record, ">B: %s %d%c QZI +42 42\n",
                                      phony_rack, CENTER + 1, 'A' + CENTER);
  return string_builder_dump_and_destroy(record, NULL);
}

static void assert_challenge_refused(Config *config) {
  assert_config_exec_status(config, "challenge",
                            ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND);
  assert(game_history_get_num_events(config_get_game_history(config)) ==
         MAX_SCORELESS_TURNS);
  assert(game_get_game_end_reason(config_get_game(config)) ==
         GAME_END_REASON_NONE);
}

// No player is charged for tiles that aren't known to be theirs.
static void test_racks_not_fully_known(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = create_test_config();
  // The challenger's rack: unknown, given in part, and with some tiles unknown.
  const char *challenger_racks[] = {"_______", "EEIN", "EEIN___"};
  for (int rack_idx = 0; rack_idx < 3; rack_idx++) {
    char *record =
        get_unknown_rack_record(challenger_racks[rack_idx], SECOND_RACK);
    load_record(config, record);
    load_and_exec_config_or_die(config, "goto end");
    assert_challenge_refused(config);
    // A part of the rack won't do, and the whole does.
    load_and_exec_config_or_die(config, "rack EEIN");
    assert_challenge_refused(config);
    load_and_exec_config_or_die(config, "rack EEEILNR");
    load_and_exec_config_or_die(config, "challenge");
    assert_position(config, -THIRD_PENALTY, -SECOND_PENALTY, 9, 9,
                    GAME_END_REASON_CONSECUTIVE_ZEROS);
    assert_penalty(config, 7, 0, THIRD_RACK, THIRD_PENALTY);
    assert_record_round_trips(config);

    // A record that stops at the lost turn can be stepped through to its end.
    // It has no penalties until the rack is given.
    char *stopped =
        get_formatted_string("%s>B: %s -- -42 0\n", record, SECOND_RACK);
    load_record(config, stopped);
    load_and_exec_config_or_die(config, "goto end");
    assert_position(config, 0, 0, 7, 7, GAME_END_REASON_CONSECUTIVE_ZEROS);
    load_and_exec_config_or_die(config, "previous");
    assert_position(config, 0, 42, 6, 7, GAME_END_REASON_NONE);
    load_and_exec_config_or_die(config, "next");
    assert_position(config, 0, 0, 7, 7, GAME_END_REASON_CONSECUTIVE_ZEROS);
    load_and_exec_config_or_die(config, "previous");
    load_and_exec_config_or_die(config, "rack EEEILNR");
    load_and_exec_config_or_die(config, "challenge");
    assert_position(config, -THIRD_PENALTY, -SECOND_PENALTY, 9, 9,
                    GAME_END_REASON_CONSECUTIVE_ZEROS);
    free(stopped);
    free(record);
  }

  // The phony's rack: its player is no longer on turn, so the advice is to go
  // back and give it.
  char *record = get_unknown_rack_record(FIRST_RACK, "QZI");
  load_record(config, record);
  free(record);
  load_and_exec_config_or_die(config, "goto end");
  assert_challenge_refused(config);
  load_and_exec_config_or_die(config, "goto 5");
  commit_phony(config);
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -FIRST_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);

  // When the phony's rack is given in part, that of the pass before it serves,
  // but not if it lacks some of those tiles.
  load_and_exec_config_or_die(config, "new");
  play_to_phony_after_passes(config);
  load_and_exec_config_or_die(config, "goto 5");
  commit_with_rack(config, "QZI", "8H QZI");
  load_and_exec_config_or_die(config, "challenge");
  assert_penalty(config, 8, 1, SECOND_RACK, SECOND_PENALTY);
  load_and_exec_config_or_die(config, "goto 5");
  commit_with_rack(config, "QZIS", "8H QZI");
  assert_challenge_refused(config);

  // The challenger's rack is the one set with the rack command, over that of
  // their last pass.
  load_and_exec_config_or_die(config, "goto 5");
  commit_phony(config);
  load_and_exec_config_or_die(config, "rack EEEILNR");
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -THIRD_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_penalty(config, 7, 0, THIRD_RACK, THIRD_PENALTY);

  // An older rack won't do if it lacks the tiles of the phony itself, which the
  // phony's own rack may not show.
  record = get_formatted_string(
      "#lexicon CSW21\n#player1 A Alice\n#player2 B Bob\n"
      ">A: %s - +0 0\n>B: ABCDEEF - +0 0\n>A: %s - +0 0\n"
      ">B: ABCDEEF - +0 0\n>A: %s - +0 0\n>B: EE_____ 8H QZI +42 42\n",
      THIRD_RACK, THIRD_RACK, THIRD_RACK);
  load_record(config, record);
  free(record);
  load_and_exec_config_or_die(config, "goto end");
  assert_challenge_refused(config);
  config_destroy(config);
}

// A rack given with an exchange goes when the exchange is discarded, and stays
// when only later turns are.
static void test_discarded_line(void) {
  Config *config = create_test_config();
  for (int pass_idx = 0; pass_idx < MAX_SCORELESS_TURNS - 1; pass_idx++) {
    commit_with_rack(config, pass_idx % 2 == 0 ? FIRST_RACK : SECOND_RACK,
                     "pass");
  }
  char *play = get_formatted_string("%d%c QAT", CENTER + 1, 'A' + CENTER);
  char *exchange = get_formatted_string("ex ABCDFG %s", THIRD_RACK);
  commit_with_rack(config, "IIOPQAT", play);
  commit_with_rack(config, FIRST_RACK, exchange);
  load_and_exec_config_or_die(config, "goto 5");
  commit_phony(config);
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -FIRST_PENALTY, -SECOND_PENALTY, 9, 9,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_penalty(config, 7, 0, FIRST_RACK, FIRST_PENALTY);

  // A rack set with the rack command for a challenge goes with the lost turn.
  load_and_exec_config_or_die(config, "goto 5");
  commit_phony(config);
  load_and_exec_config_or_die(config, "rack EEEILNR");
  load_and_exec_config_or_die(config, "challenge");
  assert_penalty(config, 7, 0, THIRD_RACK, THIRD_PENALTY);
  load_and_exec_config_or_die(config, "goto 5");
  commit_with_rack(config, SECOND_RACK, "pass");
  assert_penalty(config, 6, 0, FIRST_RACK, FIRST_PENALTY);
  load_and_exec_config_or_die(config, "goto 5");
  commit_phony(config);
  load_and_exec_config_or_die(config, "challenge");
  assert_penalty(config, 7, 0, FIRST_RACK, FIRST_PENALTY);

  // The same when a pass ends the game.
  load_and_exec_config_or_die(config, "goto 5");
  commit_with_rack(config, "IIOPQAT", play);
  commit_with_rack(config, FIRST_RACK, exchange);
  load_and_exec_config_or_die(config, "goto 5");
  commit_with_rack(config, SECOND_RACK, "pass");
  assert_penalty(config, 6, 0, FIRST_RACK, FIRST_PENALTY);
  free(play);

  load_and_exec_config_or_die(config, "goto 4");
  commit_with_rack(config, FIRST_RACK, exchange);
  free(exchange);
  commit_with_rack(config, SECOND_RACK, "pass");
  load_and_exec_config_or_die(config, "goto 5");
  commit_phony(config);
  load_and_exec_config_or_die(config, "challenge");
  assert_penalty(config, 7, 0, THIRD_RACK, THIRD_PENALTY);

  // The final rack of a loaded record belongs to its last turns too.
  load_and_exec_config_or_die(config, "goto 4");
  commit_with_rack(config, FIRST_RACK, "ex ABCDFG");
  commit_with_rack(config, SECOND_RACK, "pass");
  char *record = get_record(config);
  char *with_final_rack =
      get_formatted_string("%s#rack1 %s\n", record, THIRD_RACK);
  free(record);
  load_record(config, with_final_rack);
  free(with_final_rack);
  load_and_exec_config_or_die(config, "goto 4");
  commit_with_rack(config, FIRST_RACK, "ex ABCD");
  commit_phony(config);
  assert_challenge_refused(config);
  config_destroy(config);
}

// The challenger's rack can be set when they have no turn in the record.
static void test_challenger_without_turn(void) {
  Config *config = create_test_config();
  char *board = get_empty_board();
  char *command = get_formatted_string("cgp %s %s/ 0/0 5", board, SECOND_RACK);
  free(board);
  load_and_exec_config_or_die(config, command);
  free(command);
  commit_phony(config);
  assert_config_exec_status(config, "challenge",
                            ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND);
  load_and_exec_config_or_die(config, "rack ABCDEFG");
  load_and_exec_config_or_die(config, "challenge");
  assert_position(config, -SECOND_PENALTY, -FIRST_PENALTY, 4, 4,
                  GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_penalty(config, 2, 1, FIRST_RACK, FIRST_PENALTY);
  assert_penalty(config, 3, 0, SECOND_RACK, SECOND_PENALTY);
  config_destroy(config);
}

void test_scoreless_challenge(void) {
  test_challenge_ends_game();
  test_all_turns_lost();
  test_challenger_who_exchanged();
  test_pass_after_lost_turn();
  test_record_that_went_on();
  test_empty_bag();
  test_empty_bag_with_wrong_racks();
  test_browser_challenges();
  test_browser_unknown_rack();
  test_play_chooser();
  test_challenge_advice();
  test_racks_not_fully_known();
  test_discarded_line();
  test_challenger_without_turn();
}
