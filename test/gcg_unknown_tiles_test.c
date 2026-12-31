#include "gcg_unknown_tiles_test.h"

#include "../src/def/game_history_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/leave_rack.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/validated_move.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/gcg.h"
#include "../src/str/game_string.h"
#include "../src/str/move_string.h"
#include "../src/str/rack_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

// Games recorded from photographs know some tiles only by count: an
// opponent's rack shows the tiles played and '_' for the rest, and an
// exchange can be recorded by how many tiles went back ("-5").

// Round 1 of the 2026 California Open as reconstructed from photographs
// (with TRIAD at the 24 the board gives rather than the 23 recorded). Cheryl's
// racks are partly unknown, she exchanges five tiles no one saw, and she
// plays a phony from a partly known rack that is challenged off.
static const char *const PARTLY_KNOWN_GAME =
    "#player1 John John O'Laughlin\n"
    "#player2 Cheryl Cheryl Melvin\n"
    "#lexicon CSW21\n"
    ">John: BCDENOY 8D YCOND +30 30\n"
    ">Cheryl: DEOR___ E8 .ORED +16 16\n"
    ">John: AABERST 7H ABREAST +66 96\n"
    ">Cheryl: CLP____ F6 CL.P +18 34\n"
    ">John: AGMNNOW M3 GOWN.MAN +80 176\n"
    ">Cheryl: AW_____ 8M .AW +26 60\n"
    ">John: AEFHILS 12E .EALFISH +82 258\n"
    ">Cheryl: AERSTTV D1 TRAVEST. +80 140\n"
    ">John: ?AIIOOR 1D .ORII +15 273\n"
    ">Cheryl: GINNNU_ 3G GUNNIN. +12 152\n"
    ">John: ?ADIOPR 10J PIA.O +15 288\n"
    ">Cheryl: EEGIKO_ L1 GI.KO +41 193\n"
    ">Cheryl: EEGIKO_ -- -41 152\n"
    ">John: ?ADRRTU L1 RU.T +14 302\n"
    ">Cheryl: EEGIKO_ 1K G.EEK +30 182\n"
    ">John: ?ADDIRT 13F TRIAD +24 326\n"
    ">Cheryl: IO_____ -5 +0 182\n"
    ">John: ?DHTVXZ 5C V.X +26 352\n"
    ">Cheryl: IQ_____ H6 Q..I +14 196\n"
    ">John: ?DEHOTZ 14B DOETH +48 400\n"
    ">Cheryl: EO_____ 4D .OE +15 211\n"
    ">John: ?IOUUYZ 15A YOU +23 423\n"
    ">Cheryl: EEJ____ 10B JEE. +27 238\n"
    ">John: ?FIMSUZ 15F SqUIZ +46 469\n"
    ">Cheryl: ?ABEILL O1 .IbBLE +14 252\n"
    ">John: EFM 11D F.ME +27 496\n"
    ">John: (AL) +4 500\n";

enum {
  PARTLY_KNOWN_NUM_EVENTS = 27,
  PARTLY_KNOWN_PHONY_EVENT = 11,
  PARTLY_KNOWN_PHONY_RETURNED_EVENT = 12,
  PARTLY_KNOWN_EXCHANGE_EVENT = 16,
};

static const char *const UNKNOWN_TILES_HEADER = "#player1 alice Alice\n"
                                                "#player2 bob Bob\n"
                                                "#lexicon CSW21\n";

// Racks with nothing known, an exchange with no rack recorded, an exchange
// of a whole unknown rack, a play that draws on the unknown tiles and an
// exchange of known tiles from a partly known rack.
static const char *const UNKNOWN_TILES_EVENTS =
    ">alice: _______ 8H QI +22 22\n"
    ">bob:  -2 +0 0\n"
    ">alice: _______ -7 +0 22\n"
    ">bob: EZ_____ I7 Z.T +23 23\n"
    ">alice: AB_____ -AB +0 22\n"
    ">bob: _______ J6 JANE +52 75\n";

static Config *unknown_tiles_config_create(void) {
  return config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 1 "
      "-threads 1");
}

static char *rack_string(const Rack *rack, const LetterDistribution *ld) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_rack(sb, rack, ld, false);
  return string_builder_dump_and_destroy(sb, NULL);
}

static void assert_rack_string(const Rack *rack, const LetterDistribution *ld,
                               const char *expected) {
  char *actual = rack_string(rack, ld);
  assert_strings_equal(actual, expected);
  free(actual);
}

static void assert_event_rack(const GameHistory *game_history, int event_index,
                              const LetterDistribution *ld,
                              const char *expected_known,
                              int expected_num_unknown) {
  const GameEvent *event = game_history_get_event(game_history, event_index);
  assert_rack_string(game_event_get_const_rack(event), ld, expected_known);
  assert(game_event_get_num_unknown_rack_tiles(event) == expected_num_unknown);
}

static const Move *event_move(const GameHistory *game_history,
                              int event_index) {
  return validated_moves_get_move(
      game_event_get_vms(game_history_get_event(game_history, event_index)), 0);
}

// Replays the first num_events events of the history, and checks that the
// replay accounts for every tile: those on the board, on the racks and in
// the bag (which holds the tiles of the racks the record doesn't know).
static void replay_and_count_tiles(GameHistory *game_history, Game *game,
                                   int num_events) {
  ErrorStack *error_stack = error_stack_create();
  game_play_n_events(game_history, game, num_events, false, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    assert(0);
  }
  error_stack_destroy(error_stack);
  const int tiles_off_board =
      bag_get_letters(game_get_bag(game)) +
      rack_get_total_letters(player_get_rack(game_get_player(game, 0))) +
      rack_get_total_letters(player_get_rack(game_get_player(game, 1)));
  assert(tiles_off_board + board_get_tiles_played(game_get_board(game)) ==
         ld_get_total_tiles(game_get_ld(game)));
}

static char *gcg_string(const Config *config, const GameHistory *game_history) {
  StringBuilder *gcg_sb = string_builder_create();
  string_builder_add_gcg(gcg_sb, config_get_ld(config), game_history, false);
  return string_builder_dump_and_destroy(gcg_sb, NULL);
}

// Writes the game out, reads it back and writes it again: both writes are
// the same, and keep every line of the record's events.
static void assert_gcg_round_trip(Config *config, GameHistory *game_history,
                                  const char *events) {
  char *first_write = gcg_string(config, game_history);
  StringSplitter *event_lines = split_string_by_newline(events, true);
  for (int line_idx = 0;
       line_idx < string_splitter_get_number_of_items(event_lines);
       line_idx++) {
    const char *line = string_splitter_get_item(event_lines, line_idx);
    if (line[0] == '>' && !has_substring(first_write, line)) {
      log_fatal("the written GCG lacks '%s':\n%s", line, first_write);
    }
  }
  string_splitter_destroy(event_lines);
  assert(test_parse_gcg_string(first_write, config, game_history) ==
         ERROR_STATUS_SUCCESS);
  char *second_write = gcg_string(config, game_history);
  assert_strings_equal(first_write, second_write);
  free(first_write);
  free(second_write);
}

static void test_partly_known_game(void) {
  Config *config = unknown_tiles_config_create();
  GameHistory *game_history = config_get_game_history(config);
  game_history_reset(game_history);
  assert(test_parse_gcg_string(PARTLY_KNOWN_GAME, config, game_history) ==
         ERROR_STATUS_SUCCESS);
  assert(game_history_get_num_events(game_history) == PARTLY_KNOWN_NUM_EVENTS);
  const LetterDistribution *ld = config_get_ld(config);
  Game *game = config_get_game(config);

  // A rack keeps its known tiles, and counts the unknown ones apart.
  assert_event_rack(game_history, 0, ld, "BCDENOY", 0);
  assert_event_rack(game_history, 1, ld, "DEOR", 3);
  assert_event_rack(game_history, PARTLY_KNOWN_PHONY_EVENT, ld, "EEGIKO", 1);

  // The phony from a partly known rack is taken off.
  const GameEvent *returned =
      game_history_get_event(game_history, PARTLY_KNOWN_PHONY_RETURNED_EVENT);
  assert(game_event_get_type(returned) == GAME_EVENT_PHONY_TILES_RETURNED);
  assert_event_rack(game_history, PARTLY_KNOWN_PHONY_RETURNED_EVENT, ld,
                    "EEGIKO", 1);
  assert(validated_moves_is_phony(game_event_get_vms(game_history_get_event(
                                      game_history, PARTLY_KNOWN_PHONY_EVENT)),
                                  0));

  // The exchange recorded by its count is an exchange of five tiles, none
  // of them known.
  const GameEvent *exchange =
      game_history_get_event(game_history, PARTLY_KNOWN_EXCHANGE_EVENT);
  assert(game_event_get_type(exchange) == GAME_EVENT_EXCHANGE);
  assert_event_rack(game_history, PARTLY_KNOWN_EXCHANGE_EVENT, ld, "IO", 5);
  const Move *exchange_move =
      event_move(game_history, PARTLY_KNOWN_EXCHANGE_EVENT);
  assert(move_is_unknown_exchange(exchange_move));
  assert(move_get_tiles_played(exchange_move) == 5);
  assert(move_get_score(exchange_move) == 0);
  StringBuilder *move_sb = string_builder_create();
  string_builder_add_gcg_move(move_sb, exchange_move, ld,
                              move_get_score(exchange_move));
  assert_strings_equal(string_builder_peek(move_sb), "-5 +0");
  string_builder_clear(move_sb);
  string_builder_add_ucgi_move(move_sb, exchange_move, game_get_board(game),
                               ld);
  assert_strings_equal(string_builder_peek(move_sb), "ex 5");
  string_builder_clear(move_sb);
  string_builder_add_move(move_sb, game_get_board(game), exchange_move, ld,
                          false);
  assert_strings_equal(string_builder_peek(move_sb), "(exch 5)");
  string_builder_destroy(move_sb);

  // Every position of the replay accounts for all the tiles, with the
  // unknown tiles left in the bag rather than dealt as if known.
  for (int num_events = 0; num_events <= PARTLY_KNOWN_NUM_EVENTS;
       num_events++) {
    replay_and_count_tiles(game_history, game, num_events);
  }
  const Player *cheryl = game_get_player(game, 1);
  // Before her first play, Cheryl holds the tiles her rack shows.
  replay_and_count_tiles(game_history, game, 1);
  assert(game_get_player_on_turn_index(game) == 1);
  assert_rack_string(player_get_rack(cheryl), ld, "DEOR");
  // Before and after the exchange: what she held is known only from her
  // rack, then nothing of what she kept and drew is.
  replay_and_count_tiles(game_history, game, PARTLY_KNOWN_EXCHANGE_EVENT);
  assert(game_get_player_on_turn_index(game) == 1);
  assert_rack_string(player_get_rack(cheryl), ld, "IO");
  replay_and_count_tiles(game_history, game, PARTLY_KNOWN_EXCHANGE_EVENT + 1);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(rack_is_empty(player_get_rack(cheryl)));
  assert(equity_to_int(player_get_score(cheryl)) == 182);

  // The game ends with John going out, Cheryl left with AL.
  replay_and_count_tiles(game_history, game, PARTLY_KNOWN_NUM_EVENTS);
  assert(game_over(game));
  assert(equity_to_int(player_get_score(game_get_player(game, 0))) == 500);
  assert(equity_to_int(player_get_score(cheryl)) == 252);

  // The game display shows the count and the unknown tiles.
  ErrorStack *error_stack = error_stack_create();
  game_history_goto(game_history, PARTLY_KNOWN_EXCHANGE_EVENT + 1, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  replay_and_count_tiles(game_history, game, PARTLY_KNOWN_EXCHANGE_EVENT + 1);
  StringBuilder *game_sb = string_builder_create();
  GameStringOptions *game_string_options = game_string_options_create_default();
  string_builder_add_game(game, NULL, game_string_options, game_history,
                          game_sb);
  assert(has_substring(string_builder_peek(game_sb), "(exch 5) IO_____"));
  game_string_options_destroy(game_string_options);
  string_builder_destroy(game_sb);

  assert_gcg_round_trip(config, game_history, PARTLY_KNOWN_GAME);
  config_destroy(config);
}

static void test_unknown_racks_and_counted_exchanges(void) {
  Config *config = unknown_tiles_config_create();
  GameHistory *game_history = config_get_game_history(config);
  const LetterDistribution *ld = config_get_ld(config);
  load_game_history_with_gcg_string(config, UNKNOWN_TILES_HEADER,
                                    UNKNOWN_TILES_EVENTS);
  assert(game_history_get_num_events(game_history) == 6);

  // A rack of unknown tiles alone has nothing known.
  assert_event_rack(game_history, 0, ld, "", RACK_SIZE);
  assert(move_get_tiles_played(event_move(game_history, 0)) == 2);
  // An exchange with no rack recorded, and one of a whole unknown rack.
  assert_event_rack(game_history, 1, ld, "", 0);
  assert(move_is_unknown_exchange(event_move(game_history, 1)));
  assert(move_get_tiles_played(event_move(game_history, 1)) == 2);
  assert(move_is_unknown_exchange(event_move(game_history, 2)));
  assert(move_get_tiles_played(event_move(game_history, 2)) == RACK_SIZE);
  // A play whose T came from the rack's unknown tiles.
  assert_event_rack(game_history, 3, ld, "EZ", 5);
  // An exchange of known tiles from a partly known rack names its tiles.
  assert_event_rack(game_history, 4, ld, "AB", 5);
  assert(!move_is_unknown_exchange(event_move(game_history, 4)));
  assert(move_get_tiles_played(event_move(game_history, 4)) == 2);

  Game *game = config_get_game(config);
  for (int num_events = 0; num_events <= 6; num_events++) {
    replay_and_count_tiles(game_history, game, num_events);
  }
  // Before the play from a partly known rack, Bob holds its known tiles;
  // before the play from an unknown rack, nothing.
  replay_and_count_tiles(game_history, game, 3);
  assert_rack_string(player_get_rack(game_get_player(game, 1)), ld, "EZ");
  replay_and_count_tiles(game_history, game, 5);
  assert(rack_is_empty(player_get_rack(game_get_player(game, 1))));
  replay_and_count_tiles(game_history, game, 6);
  assert(!game_over(game));
  assert(equity_to_int(player_get_score(game_get_player(game, 1))) == 75);

  assert_gcg_round_trip(config, game_history, UNKNOWN_TILES_EVENTS);

  // Moves can be generated for a rack in the position after them.
  load_and_exec_config_or_die(config, "rack AEINRST");
  load_and_exec_config_or_die(config, "gen");
  const MoveList *move_list = config_get_move_list(config);
  assert(move_list_get_count(move_list) > 0);
  config_destroy(config);
}

// Quackle writes the word UNKNOWN as the rack of a challenge bonus whose
// player's tiles it doesn't know: no rack, rather than the tiles KNNNOUW. The
// bag has no W or K for them once the plays below have used them.
static void test_challenge_bonus_with_unknown_rack(void) {
  Config *config = unknown_tiles_config_create();
  GameHistory *game_history = config_get_game_history(config);
  const LetterDistribution *ld = config_get_ld(config);
  load_game_history_with_gcg_string(config, UNKNOWN_TILES_HEADER,
                                    ">alice: KW_____ 8H WOK +20 20\n"
                                    ">alice: UNKNOWN (challenge) +5 25\n"
                                    ">bob: AEINRST -AE +0 0\n");
  assert(game_history_get_num_events(game_history) == 3);
  assert_event_rack(game_history, 1, ld, "", 0);
  Game *game = config_get_game(config);
  for (int num_events = 0; num_events <= 3; num_events++) {
    replay_and_count_tiles(game_history, game, num_events);
  }
  assert(equity_to_int(player_get_score(game_get_player(game, 0))) == 25);
  assert_gcg_round_trip(config, game_history,
                        ">alice: KW_____ 8H WOK +20 20\n"
                        ">alice: UNKNOWN (challenge) +5 25\n"
                        ">bob: AEINRST -AE +0 0\n");
  // With tiles kept from the play, the rack is those: never an empty one,
  // which Quackle reads as the end of the game. The position is as it is
  // without them.
  load_game_history_with_gcg_string(config, UNKNOWN_TILES_HEADER,
                                    ">alice: ADKMOTW 8H WOK +20 20\n"
                                    ">alice:  (challenge) +5 25\n"
                                    ">bob: AEINRST -AE +0 0\n");
  char *cgps[3];
  for (int num_events = 1; num_events <= 3; num_events++) {
    replay_and_count_tiles(game_history, game, num_events);
    cgps[num_events - 1] = game_get_cgp(game, true);
  }
  assert_gcg_round_trip(config, game_history,
                        ">alice: ADMT (challenge) +5 25\n");
  for (int num_events = 1; num_events <= 3; num_events++) {
    replay_and_count_tiles(game_history, game, num_events);
    char *cgp = game_get_cgp(game, true);
    // Right after the bonus the kept tiles are the player's, as a whole rack
    // recorded there is.
    if (num_events != 2) {
      assert_strings_equal(cgp, cgps[num_events - 1]);
    }
    free(cgp);
    free(cgps[num_events - 1]);
  }
  // Their next rack, recorded since, takes the kept tiles' place.
  load_game_history_with_gcg_string(config, UNKNOWN_TILES_HEADER,
                                    ">alice: ADKMOTW 8H WOK +20 20\n"
                                    ">alice: ADMT (challenge) +5 25\n"
                                    ">bob: AEINRST -AE +0 0\n"
                                    ">alice: ADEMTUV -UV +0 25\n");
  assert_gcg_round_trip(config, game_history,
                        ">alice: ADEMTUV (challenge) +5 25\n");
  // The rack is the one the player's next move records, when it does.
  load_game_history_with_gcg_string(config, UNKNOWN_TILES_HEADER,
                                    ">alice: KW_____ 8H WOK +20 20\n"
                                    ">alice: UNKNOWN (challenge) +5 25\n"
                                    ">bob: AEINRST -AE +0 0\n"
                                    ">alice: ABCDEFG -ABC +0 25\n");
  assert_gcg_round_trip(config, game_history,
                        ">alice: ABCDEFG (challenge) +5 25\n");
  config_destroy(config);
}

// Parses the events after UNKNOWN_TILES_HEADER, and returns the errors as
// text, with the code of the last one in status.
static char *parse_unknown_tiles_events(Config *config, const char *events,
                                        error_code_t *status) {
  GameHistory *game_history = config_get_game_history(config);
  game_history_reset(game_history);
  char *gcg = get_formatted_string("%s%s", UNKNOWN_TILES_HEADER, events);
  ErrorStack *error_stack = error_stack_create();
  config_parse_gcg_string(config, gcg, game_history, error_stack);
  *status = error_stack_top(error_stack);
  char *errors = error_stack_get_string_and_reset(error_stack);
  error_stack_destroy(error_stack);
  free(gcg);
  return errors;
}

static void assert_unknown_tiles_error(Config *config, const char *events,
                                       error_code_t expected_status,
                                       const char *expected_text) {
  error_code_t status = ERROR_STATUS_SUCCESS;
  char *errors = parse_unknown_tiles_events(config, events, &status);
  if (status != expected_status || !has_substring(errors, expected_text)) {
    log_fatal("expected error %d with '%s' for:\n%s\nbut got %d: %s",
              expected_status, expected_text, events, status, errors);
  }
  free(errors);
}

static void test_unknown_tiles_errors(void) {
  Config *config = unknown_tiles_config_create();
  // ZO needs two tiles that AB_ lacks, but it has only one unknown tile.
  assert_unknown_tiles_error(config,
                             ">alice: _______ 8H QI +22 22\n"
                             ">bob: AB_ 9G ZO +0 0\n",
                             ERROR_STATUS_GCG_PARSE_UNKNOWN_TILES_EXCEEDED,
                             "uses 2 tiles that AB lacks, but the rack has "
                             "only 1 unknown tiles");
  // A rack with no unknown tiles must hold the tiles played, as always.
  assert_unknown_tiles_error(config,
                             ">alice: _______ 8H QI +22 22\n"
                             ">bob: AB 9G ZO +0 0\n",
                             ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR,
                             "are not on the rack");
  // The unknown tiles are drawn from the tiles not on the board.
  assert_unknown_tiles_error(config,
                             ">alice: _______ 8H QI +22 22\n"
                             ">bob: _______ 9G QI +0 0\n",
                             ERROR_STATUS_GCG_PARSE_RACK_NOT_IN_BAG,
                             "not in bag");
  // An exchange can't throw in more tiles than its rack holds, nor more
  // than a rack does, nor none.
  assert_unknown_tiles_error(config, ">alice: AB_ -5 +0 0\n",
                             ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR,
                             "cannot exchange 5 tiles from a rack of 3 tiles");
  assert_unknown_tiles_error(config, ">alice:  -8 +0 0\n",
                             ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR,
                             "cannot exchange 8 tiles");
  assert_unknown_tiles_error(config, ">alice:  -0 +0 0\n",
                             ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR,
                             "got a numeric value for move tiles");
  // A rack can't hold more tiles than a rack does, known or not.
  assert_unknown_tiles_error(config, ">alice: ABCDEF__ 8H BA +0 0\n",
                             ERROR_STATUS_GCG_PARSE_RACK_MALFORMED,
                             "could not parse move rack");
  // The tiles left at the end score their values, so must be known.
  assert_unknown_tiles_error(config,
                             ">alice: _______ 8H QI +22 22\n"
                             ">alice: (A_) +2 24\n",
                             ERROR_STATUS_GCG_PARSE_RACK_MALFORMED,
                             "could not parse end points rack");
  config_destroy(config);
}

// Inference reads an exchange recorded by its count as any exchange, which
// says only how many tiles went back, and a play from a partly known rack as
// any play.
static void test_unknown_tiles_inference(void) {
  Config *config = unknown_tiles_config_create();
  GameHistory *game_history = config_get_game_history(config);
  game_history_reset(game_history);
  assert(test_parse_gcg_string(PARTLY_KNOWN_GAME, config, game_history) ==
         ERROR_STATUS_SUCCESS);
  const LetterDistribution *ld = config_get_ld(config);
  // Cheryl kept two tiles of the seven when she exchanged five, and three
  // when she played DEOR from DEOR___.
  const int num_events_before_inference[] = {PARTLY_KNOWN_EXCHANGE_EVENT + 1,
                                             2};
  const int inferred_leave_size[] = {RACK_SIZE - 5, RACK_SIZE - 4};
  for (int inference_idx = 0; inference_idx < 2; inference_idx++) {
    char *goto_cmd = get_formatted_string(
        "goto %d", num_events_before_inference[inference_idx]);
    load_and_exec_config_or_die(config, goto_cmd);
    free(goto_cmd);
    load_and_exec_config_or_die(config, "infer");
    const InferenceResults *results = config_get_inference_results(config);
    assert(inference_results_get_valid_for_current_game_state(results));
    const LeaveRackList *leaves =
        inference_results_get_leave_rack_list(results);
    assert(leave_rack_list_get_count(leaves) > 0);
    Rack leave;
    rack_set_dist_size_and_reset(&leave, ld_get_size(ld));
    leave_rack_get_leave(leave_rack_list_get_rack(leaves, 0), &leave);
    assert(rack_get_total_letters(&leave) ==
           inferred_leave_size[inference_idx]);
  }
  config_destroy(config);
}

// The leaves inferred for Cheryl's Q..I, after her count-only exchange, with
// and without carry-over, as text.
static char *get_partly_known_q_leaves(bool inference_carry) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -numplays 50 "
      "-threads 1 -inftemp 2 -ima 20 -isteer false");
  load_and_exec_config_or_die(config, inference_carry ? "set -icarry true"
                                                      : "set -icarry false");
  GameHistory *game_history = config_get_game_history(config);
  game_history_reset(game_history);
  assert(test_parse_gcg_string(PARTLY_KNOWN_GAME, config, game_history) ==
         ERROR_STATUS_SUCCESS);
  char *goto_cmd =
      get_formatted_string("goto %d", PARTLY_KNOWN_EXCHANGE_EVENT + 3);
  load_and_exec_config_or_die(config, goto_cmd);
  free(goto_cmd);
  load_and_exec_config_or_die(config, "infer");
  const InferenceResults *results = config_get_inference_results(config);
  assert(inference_results_get_valid_for_current_game_state(results));
  const LeaveRackList *leaves = inference_results_get_leave_rack_list(results);
  const LetterDistribution *ld = config_get_ld(config);
  StringBuilder *sb = string_builder_create();
  Rack leave;
  rack_set_dist_size_and_reset(&leave, ld_get_size(ld));
  for (int leave_idx = 0; leave_idx < leave_rack_list_get_count(leaves);
       leave_idx++) {
    const LeaveRack *leave_rack = leave_rack_list_get_rack(leaves, leave_idx);
    leave_rack_get_leave(leave_rack, &leave);
    string_builder_add_rack(sb, &leave, ld, false);
    string_builder_add_formatted_string(sb, " %.17g\n",
                                        leave_rack_get_weight(leave_rack));
  }
  config_destroy(config);
  return string_builder_dump_and_destroy(sb, NULL);
}

// A count-only exchange carries over as any exchange does: from the other
// player's side "-5" says what "-ABCDE" says. Cheryl's Q..I follows her
// G.EEK and her -5, with nothing taken back between, so with carry-over its
// inference starts from what the exchange says she kept, and differs.
static void test_unknown_tiles_carry(void) {
  char *without_carry = get_partly_known_q_leaves(false);
  char *with_carry = get_partly_known_q_leaves(true);
  assert(!strings_equal(without_carry, with_carry));
  free(without_carry);
  free(with_carry);
}

// Analysis grades the turns played from a known rack and skips the others,
// as it skips a player not analyzed.
static void test_unknown_tiles_analyze(void) {
  Config *config = config_create_or_die("set -lex CSW21 -plies 0 -threads 1");
  GameHistory *game_history = config_get_game_history(config);
  game_history_reset(game_history);
  assert(test_parse_gcg_string(PARTLY_KNOWN_GAME, config, game_history) ==
         ERROR_STATUS_SUCCESS);
  const char *report_path = "John-vs-Cheryl_report.txt";
  (void)remove(report_path);
  assert_config_exec_status(config, "analyze", ERROR_STATUS_SUCCESS);
  char *report = get_string_from_file_or_die(report_path);
  // John's turns and Cheryl's two from a known rack.
  assert(has_substring(report, "1,John,BCDENOY,8D YCOND,"));
  assert(has_substring(report, "8,Cheryl,AERSTTV,D1 TRAVEST(Y),"));
  assert(has_substring(report, "24,Cheryl,ABEILL?,O1 (K)IbBLE,"));
  assert(!has_substring(report, "E8 (C)ORED"));
  assert(!has_substring(report, "(exch 5)"));
  assert(has_substring(report, "player=0 turns=13 "));
  assert(has_substring(report, "player=1 turns=2 "));
  free(report);
  remove_or_die(report_path);
  config_destroy(config);
}

void test_gcg_unknown_tiles(void) {
  test_partly_known_game();
  test_unknown_racks_and_counted_exchanges();
  test_challenge_bonus_with_unknown_rack();
  test_unknown_tiles_errors();
  test_unknown_tiles_inference();
  test_unknown_tiles_carry();
  test_unknown_tiles_analyze();
}
