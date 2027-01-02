#include "cube_test.h"

#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/ent/cube.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/impl/config.h"
#include "../src/impl/gcg.h"
#include "../src/str/cube_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static void test_cube_rules(void) {
  assert(cube_limit_is_valid(CUBE_LIMIT_OFF));
  assert(cube_limit_is_valid(2));
  assert(cube_limit_is_valid(64));
  assert(cube_limit_is_valid(CUBE_MAX_LIMIT));
  assert(!cube_limit_is_valid(-2));
  assert(!cube_limit_is_valid(1));
  assert(!cube_limit_is_valid(48));
  assert(!cube_limit_is_valid(CUBE_MAX_LIMIT * 2));

  Cube cube;
  cube_reset(&cube, CUBE_LIMIT_OFF);
  assert(!cube_is_used(&cube));
  assert(cube_get_double_status(&cube, 0) == CUBE_DOUBLE_NO_CUBE);

  // Either player may double first.
  cube_reset(&cube, 4);
  assert(cube_is_used(&cube));
  assert(cube_get_double_status(&cube, 0) == CUBE_DOUBLE_ALLOWED);
  assert(cube_get_double_status(&cube, 1) == CUBE_DOUBLE_ALLOWED);
  assert(cube_get_points(&cube, 0, 1) == 1);
  assert(cube_get_points(&cube, 0, -1) == -1);
  assert(cube_get_points(&cube, 0, 0) == 0);

  // An offer doesn't change the stake, and can't be repeated.
  cube_double(&cube, 1);
  assert(cube.value == 1);
  assert(cube_get_offered_value(&cube) == 2);
  assert(cube_get_double_status(&cube, 1) == CUBE_DOUBLE_ALREADY_OFFERED);
  cube_accept(&cube);
  assert(cube.value == 2);
  assert(cube.holder_index == 0);
  assert(cube_get_double_status(&cube, 1) == CUBE_DOUBLE_ALREADY_OFFERED);
  cube_finish_turn(&cube);

  // Only the holder may double next.
  assert(cube_get_double_status(&cube, 0) == CUBE_DOUBLE_ALLOWED);
  assert(cube_get_double_status(&cube, 1) == CUBE_DOUBLE_HELD_BY_OPPONENT);
  assert(cube_get_points(&cube, 1, int_to_equity(100)) == 2);

  // Declining costs the stake before the double, whatever the score.
  cube_double(&cube, 0);
  Cube declined_cube = cube;
  cube_decline(&declined_cube);
  assert(cube_get_points(&declined_cube, 0, int_to_equity(-100)) == 2);
  assert(cube_get_points(&declined_cube, 1, int_to_equity(100)) == -2);

  // The limit stops the next double.
  cube_accept(&cube);
  cube_finish_turn(&cube);
  assert(cube.value == 4);
  assert(cube.holder_index == 1);
  assert(cube_get_double_status(&cube, 1) == CUBE_DOUBLE_AT_LIMIT);
}

static Config *create_cube_config(const char *cube_args) {
  Config *config = config_create_or_die("set -lex CSW21 -s1 score -s2 score "
                                        "-r1 all -r2 all -numplays 15");
  load_and_exec_config_or_die(config, cube_args);
  load_and_exec_config_or_die(config, "newgame");
  return config;
}

static void assert_cube(const Config *config, const int value,
                        const int holder_index, const cube_offer_t offer) {
  Cube cube;
  assert(game_history_get_cube(config_get_game_history(config), &cube));
  assert(cube.value == value);
  assert(cube.holder_index == holder_index);
  assert(cube.offer == offer);
}

static void assert_cube_string(const Config *config, const char *expected) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_cube(sb, config_get_game(config),
                          config_get_game_history(config));
  assert_strings_equal(string_builder_peek(sb), expected);
  string_builder_destroy(sb);
}

static char *get_gcg(const Config *config) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_gcg(sb, config_get_ld(config),
                         config_get_game_history(config), false);
  return string_builder_dump_and_destroy(sb, NULL);
}

// The game's GCG loads into the same doubles, and is then written the same.
static void assert_gcg_round_trip(const Config *config) {
  char *gcg = get_gcg(config);
  Config *loaded_config = config_create_or_die("set -lex CSW21");
  GameHistory *loaded_history = config_get_game_history(loaded_config);
  ErrorStack *error_stack = error_stack_create();
  config_parse_gcg_string(loaded_config, gcg, loaded_history, error_stack);
  error_stack_print_and_reset(error_stack);
  game_history_goto(loaded_history, game_history_get_num_events(loaded_history),
                    error_stack);
  assert(error_stack_is_empty(error_stack));
  char *loaded_gcg = get_gcg(loaded_config);
  assert_strings_equal(loaded_gcg, gcg);
  Cube cube;
  Cube loaded_cube;
  assert(game_history_get_cube(config_get_game_history(config), &cube));
  assert(game_history_get_cube(loaded_history, &loaded_cube));
  assert(cube.limit == loaded_cube.limit);
  assert(cube.value == loaded_cube.value);
  assert(cube.holder_index == loaded_cube.holder_index);
  assert(cube.offer == loaded_cube.offer);
  assert(cube.doubler_index == loaded_cube.doubler_index);
  free(loaded_gcg);
  free(gcg);
  error_stack_destroy(error_stack);
  config_destroy(loaded_config);
}

static void test_cube_off(void) {
  Config *config = create_cube_config("set -cube 0");
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_config_exec_status(config, "accept", ERROR_STATUS_NO_DOUBLE_TO_ANSWER);
  assert_config_exec_status(config, "decline",
                            ERROR_STATUS_NO_DOUBLE_TO_ANSWER);
  assert_config_exec_status(config, "commit 8D RETINAS", ERROR_STATUS_SUCCESS);
  assert_cube_string(config, "");
  char *gcg = get_gcg(config);
  assert(!strstr(gcg, "cube"));
  free(gcg);

  assert_config_exec_status(config, "set -cube 48",
                            ERROR_STATUS_INVALID_CUBE_LIMIT);
  assert_config_exec_status(config, "set -cube 1",
                            ERROR_STATUS_INVALID_CUBE_LIMIT);
  // A game that has started keeps what it has.
  assert_config_exec_status(config, "set -cube 64", ERROR_STATUS_SUCCESS);
  assert(game_history_get_cube_limit(config_get_game_history(config)) ==
         CUBE_LIMIT_OFF);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert(game_history_get_cube_limit(config_get_game_history(config)) == 64);
  config_destroy(config);

  // The game that is open when MAGPIE starts takes the option, also when the
  // same command loads its lexicon, and so does a loaded position.
  config = config_create_or_die("set -lex CSW21 -cube 8");
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_cube(config, 1, CUBE_NO_PLAYER, CUBE_OFFER_PENDING);
  assert_config_exec_status(config, "cgp " EMPTY_CGP, ERROR_STATUS_SUCCESS);
  assert_cube(config, 1, CUBE_NO_PLAYER, CUBE_OFFER_NONE);
  assert(game_history_get_cube_limit(config_get_game_history(config)) == 8);
  assert_config_exec_status(config, "set -cube 0", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  config_destroy(config);
}

static void test_cube_match_rules(void) {
  CubeMatch match = {.target = CUBE_MATCH_OFF, .p0_score = 0};
  assert(cube_match_is_valid(&match));
  assert(cube_match_get_winner(&match) == CUBE_NO_PLAYER);
  match.p0_score = 1;
  assert(!cube_match_is_valid(&match));
  match = (CubeMatch){.target = 5, .p0_score = -3};
  assert(cube_match_is_valid(&match));
  assert(cube_match_get_points_needed(&match, 0) == 8);
  assert(cube_match_get_points_needed(&match, 1) == 2);
  cube_match_add_points(&match, -1);
  assert(match.p0_score == -4);
  assert(cube_match_get_winner(&match) == CUBE_NO_PLAYER);
  cube_match_add_points(&match, 0);
  assert(match.p0_score == -4);
  CubeMatch other_match = match;
  cube_match_add_points(&match, -4);
  assert(match.p0_score == -5);
  assert(cube_match_get_winner(&match) == 1);
  assert(!cube_match_is_valid(&match));
  cube_match_add_points(&other_match, 16);
  assert(other_match.p0_score == 5);
  assert(cube_match_get_winner(&other_match) == 0);
  match = (CubeMatch){.target = CUBE_MATCH_MAX_TARGET + 1, .p0_score = 0};
  assert(!cube_match_is_valid(&match));

  // Nobody may double in the Crawford game, the first before which a player
  // needs 1 point. There is one in a match, though it may end in a tie.
  match = (CubeMatch){.target = 5, .crawford = CUBE_CRAWFORD_AHEAD};
  assert(cube_match_is_valid(&match));
  assert(!cube_match_is_crawford_game(&match));
  cube_match_add_points(&match, -4);
  assert(cube_match_is_crawford_game(&match));
  Cube cube;
  cube_reset(&cube, 64);
  cube.match = match;
  assert(cube_get_double_status(&cube, 0) == CUBE_DOUBLE_IN_CRAWFORD_GAME);
  assert(cube_get_double_status(&cube, 1) == CUBE_DOUBLE_IN_CRAWFORD_GAME);
  cube_match_add_points(&match, 0);
  assert(match.crawford == CUBE_CRAWFORD_PLAYED);
  assert(!cube_match_is_crawford_game(&match));
  cube.match = match;
  assert(cube_get_double_status(&cube, 0) == CUBE_DOUBLE_ALLOWED);
  other_match = match;
  assert(cube_matches_are_equal(&match, &other_match));
  cube_match_restart(&match);
  assert(match.p0_score == 0);
  assert(match.crawford == CUBE_CRAWFORD_AHEAD);
  assert(!cube_matches_are_equal(&match, &other_match));
  match =
      (CubeMatch){.target = CUBE_MATCH_OFF, .crawford = CUBE_CRAWFORD_AHEAD};
  assert(!cube_match_is_valid(&match));
}

static void assert_match(const Config *config, const int target,
                         const int p0_score) {
  const CubeMatch *match =
      game_history_get_cube_match(config_get_game_history(config));
  assert(match->target == target);
  assert(match->p0_score == p0_score);
}

static void test_cube_match_commands(void) {
  // A match needs a cube, and a score needs a match that it doesn't end.
  Config *config = create_cube_config("set -cube 0");
  assert_config_exec_status(config, "set -match 10",
                            ERROR_STATUS_INVALID_CUBE_MATCH);
  assert_config_exec_status(config, "set -cube 64 -matchscore 1",
                            ERROR_STATUS_INVALID_CUBE_MATCH);
  assert_config_exec_status(config, "set -match 101",
                            ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS);
  assert_config_exec_status(config, "set -match 4 -matchscore -4",
                            ERROR_STATUS_INVALID_CUBE_MATCH);
  assert_match(config, CUBE_MATCH_OFF, 0);
  assert_config_exec_status(config, "set -match 4 -matchscore -3",
                            ERROR_STATUS_SUCCESS);
  assert_match(config, 4, -3);
  // Another target starts another match, and the same one doesn't.
  assert_config_exec_status(config, "set -match 4", ERROR_STATUS_SUCCESS);
  assert_match(config, 4, -3);
  assert_config_exec_status(config, "set -match 3", ERROR_STATUS_SUCCESS);
  assert_match(config, 3, 0);
  assert_cube_string(config, "Cube: 1, in the middle (limit 64)\n"
                             "Match to 3: tied\n");

  // A declined double is worth a point.
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "decline", ERROR_STATUS_SUCCESS);
  assert_cube_string(config,
                     "Cube: Player 2 declines the double to 2. Player 1 wins 1 "
                     "point.\nMatch to 3: Player 1 leads by 1\n");
  char *gcg = get_gcg(config);
  assert(strstr(gcg, "#description cube: limit 64, match to 3, score 0\n"));
  free(gcg);
  assert_gcg_round_trip(config);
  // The players take turns to go first, and the score goes with them.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_match(config, 3, -1);
  assert_cube_string(config, "Cube: 1, in the middle (limit 64)\n"
                             "Match to 3: Player 1 leads by 1\n");
  assert_strings_equal(
      game_history_player_get_name(config_get_game_history(config), 0),
      "Player 2");
  // A game that isn't finished doesn't count.
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit 8D RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_match(config, 3, -1);

  // The players change seats, and the score goes with them.
  assert_config_exec_status(config, "switchnames", ERROR_STATUS_SUCCESS);
  assert_match(config, 3, 1);
  assert_config_exec_status(config, "switchnames", ERROR_STATUS_SUCCESS);
  assert_match(config, 3, -1);
  gcg = get_gcg(config);
  assert(strstr(gcg, "#description cube: limit 64, match to 3, score -1\n"));
  free(gcg);
  assert_gcg_round_trip(config);
  // The second player doubles, which wins the match when it is declined at 2.
  assert_config_exec_status(config, "rack BOBWEEZ", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "decline", ERROR_STATUS_SUCCESS);
  Cube cube;
  assert(game_history_get_cube(config_get_game_history(config), &cube));
  assert(cube.match.target == 3);
  assert(cube.match.p0_score == -1);
  StringBuilder *sb = string_builder_create();
  string_builder_add_cube(sb, config_get_game(config),
                          config_get_game_history(config));
  assert(strstr(string_builder_peek(sb), " wins 2 points.\nMatch to 3: "));
  assert(strstr(string_builder_peek(sb), " wins the match.\n"));
  string_builder_destroy(sb);
  assert_gcg_round_trip(config);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_match(config, 3, 0);

  // A game that has started keeps its match, and no cube is no match.
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit 8D RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -match 7 -matchscore 2",
                            ERROR_STATUS_SUCCESS);
  assert_match(config, 3, 0);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_match(config, 7, 2);
  assert_config_exec_status(config, "set -cube 0", ERROR_STATUS_SUCCESS);
  assert_match(config, CUBE_MATCH_OFF, 0);
  config_destroy(config);
}

// Plays a game that the first player wins by 1 point, and starts another.
static void play_declined_double(Config *config) {
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "decline", ERROR_STATUS_SUCCESS);
  assert_gcg_round_trip(config);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
}

static void test_cube_match_crawford_commands(void) {
  Config *config = create_cube_config("set -cube 64");
  assert_config_exec_status(config, "set -crawford on",
                            ERROR_STATUS_INVALID_CUBE_MATCH);
  assert_config_exec_status(config, "set -match 3 -crawford maybe",
                            ERROR_STATUS_INVALID_CUBE_MATCH);
  assert_config_exec_status(config, "set -match 3 -matchstart never",
                            ERROR_STATUS_INVALID_CUBE_MATCH);
  assert_config_exec_status(config, "set -match 3 -matchscore 1 -crawford on",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p1 Ann", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "p2 Bo", ERROR_STATUS_SUCCESS);
  char *gcg = get_gcg(config);
  assert(strstr(gcg, "match to 3, score 1, Crawford game ahead\n"));
  free(gcg);
  play_declined_double(config);

  // Ann needs 1 point, and goes second.
  assert_match(config, 3, -2);
  assert_cube_string(config, "Cube: 1, in the middle (limit 64)\n"
                             "Match to 3: Ann leads by 2\n"
                             "This is the Crawford game: no doubling.\n");
  gcg = get_gcg(config);
  assert(strstr(gcg, "match to 3, score -2, Crawford game\n"));
  free(gcg);
  assert_gcg_round_trip(config);
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_config_exec_status(config, "choosecube",
                            ERROR_STATUS_DOUBLE_NOT_ALLOWED);

  // After it they may double again.
  assert_config_exec_status(config, "set -crawford played",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_match(config, 3, -2);
  gcg = get_gcg(config);
  assert(strstr(gcg, "match to 3, score -2, Crawford game played\n"));
  free(gcg);
  play_declined_double(config);
  assert_match(config, 3, 1);

  // The winner of the match goes second in the next, which has a Crawford game
  // of its own.
  play_declined_double(config);
  assert_match(config, 3, -2);
  play_declined_double(config);
  play_declined_double(config);
  assert_config_exec_status(config, "set -matchscore 2", ERROR_STATUS_SUCCESS);
  play_declined_double(config);
  assert_match(config, 3, 0);
  assert(
      game_history_get_cube_match(config_get_game_history(config))->crawford ==
      CUBE_CRAWFORD_AHEAD);

  // By chance, either player goes first.
  assert_config_exec_status(config, "set -match 100 -matchstart draw -seed 1",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  int num_switches = 0;
  for (int game_idx = 0; game_idx < 40; game_idx++) {
    char *previous_name = string_duplicate(
        game_history_player_get_name(config_get_game_history(config), 0));
    play_declined_double(config);
    if (!strings_equal(
            previous_name,
            game_history_player_get_name(config_get_game_history(config), 0))) {
      num_switches++;
    }
    free(previous_name);
  }
  assert(num_switches > 8);
  assert(num_switches < 32);
  config_destroy(config);

  // Games in no match forget the names, as ever.
  config = create_cube_config("set -cube 64");
  assert_config_exec_status(config, "p1 Ann", ERROR_STATUS_SUCCESS);
  play_declined_double(config);
  assert_strings_equal(
      game_history_player_get_name(config_get_game_history(config), 0),
      "Player 1");
  config_destroy(config);
}

static void test_cube_commands(void) {
  Config *config = create_cube_config("set -cube 8");
  assert_cube_string(config, "Cube: 1, in the middle (limit 8)\n");

  // The first turn begins with a double.
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_NO_DOUBLE_TO_ANSWER);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_cube(config, 1, CUBE_NO_PLAYER, CUBE_OFFER_PENDING);
  assert_cube_string(config, "Cube: Player 1 doubles to 2. Waiting for Player "
                             "2 to accept or decline...\n");
  assert_gcg_round_trip(config);
  // Nothing goes on until it is answered.
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_config_exec_status(config, "commit 8D RETINAS",
                            ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE);
  assert_config_exec_status(config, "tcommit",
                            ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 1, CUBE_OFFER_ACCEPTED);
  assert_cube_string(config, "Cube: 2, accepted and held by Player 2. Player 1 "
                             "to play.\n");
  assert_gcg_round_trip(config);
  assert_config_exec_status(config, "accept", ERROR_STATUS_NO_DOUBLE_TO_ANSWER);
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  // The doubler is still on turn, and still has to play.
  const Game *game = config_get_game(config);
  assert(game_get_player_on_turn_index(game) == 0);
  assert(game_get_consecutive_scoreless_turns(game) == 0);
  assert_config_exec_status(config, "commit 8D RETINAS", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 1, CUBE_OFFER_NONE);
  assert_cube_string(config, "Cube: 2, held by Player 2 (limit 8)\n");
  assert_gcg_round_trip(config);

  // Doubles leave the count of scoreless turns alone, and a pass or an
  // exchange may follow one.
  assert_config_exec_status(config, "rack BOBWEEZ", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  game = config_get_game(config);
  assert(game_get_consecutive_scoreless_turns(game) == 1);
  assert_config_exec_status(config, "rack HIATUSS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BOBWEEZ", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  game = config_get_game(config);
  assert(game_get_consecutive_scoreless_turns(game) == 2);
  assert_config_exec_status(config, "commit ex BB", ERROR_STATUS_SUCCESS);
  game = config_get_game(config);
  assert(game_get_consecutive_scoreless_turns(game) == 3);
  assert_cube(config, 4, 0, CUBE_OFFER_NONE);
  // A user's own note stays, and stays apart from the cube's.
  assert_config_exec_status(config, "note cube: a bold double",
                            ERROR_STATUS_SUCCESS);
  assert_gcg_round_trip(config);
  char *gcg = get_gcg(config);
  assert(strstr(gcg, "#note cube: a bold double\n"
                     "#note cube: doubled to 4, accepted\n"));
  free(gcg);

  // The position the history is at has the cube of that position.
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_cube(config, 1, CUBE_NO_PLAYER, CUBE_OFFER_NONE);
  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 1, CUBE_OFFER_NONE);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_cube(config, 4, 0, CUBE_OFFER_NONE);

  // Declining ends the game.
  assert_config_exec_status(config, "rack HIATUSS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "decline", ERROR_STATUS_SUCCESS);
  assert_cube(config, 4, 0, CUBE_OFFER_DECLINED);
  assert_cube_string(config, "Cube: Player 2 declines the double to 8. Player "
                             "1 wins 4 points.\n");
  assert_gcg_round_trip(config);
  // The record keeps the rack the doubler never played from.
  gcg = get_gcg(config);
  assert(strstr(gcg, "#note cube: Player_1 doubled to 8, declined\n"
                     "#rack1 AHISSTU"));
  free(gcg);
  assert_config_exec_status(config, "commit pass",
                            ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE);
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);

  // The last double belongs to the end of the history. Another turn taken
  // before it does away with it.
  assert_config_exec_status(config, "prev", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 1, CUBE_OFFER_NONE);
  assert_config_exec_status(config, "accept", ERROR_STATUS_NO_DOUBLE_TO_ANSWER);
  assert_config_exec_status(config, "rack BOBWEEZ", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 1, CUBE_OFFER_NONE);
  gcg = get_gcg(config);
  assert(!strstr(gcg, "#rack"));
  free(gcg);
  config_destroy(config);
}

static void test_cube_challenges(void) {
  Config *config = create_cube_config("set -cube 64");
  // A double gives up the challenge of a phony.
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit 8D RETNIAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BOBWEEZ", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "challenge",
                            ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "challenge",
                            ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE);
  assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 0, CUBE_OFFER_NONE);
  assert_config_exec_status(config, "rack HIATUSS", ERROR_STATUS_SUCCESS);

  // A challenge may come before a double, and a play that is challenged off
  // leaves the double its turn began with.
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit 8D RETNIAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "challenge", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 1, CUBE_OFFER_NONE);
  assert_gcg_round_trip(config);
  assert_config_exec_status(config, "rack BOBWEEZ", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit 8F BEZ", ERROR_STATUS_SUCCESS);
  assert_cube(config, 4, 0, CUBE_OFFER_NONE);
  // A challenge of a word on a turn that began with a double keeps it too.
  assert_config_exec_status(config, "challenge 5", ERROR_STATUS_SUCCESS);
  assert_cube(config, 4, 0, CUBE_OFFER_NONE);
  assert_gcg_round_trip(config);
  config_destroy(config);
}

static void assert_began_with_double(const Config *config,
                                     const int event_index,
                                     const bool expected) {
  assert(game_event_get_began_with_double(game_history_get_event(
             config_get_game_history(config), event_index)) == expected);
}

static void start_with_play(Config *config, const char *commit_command) {
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, commit_command, ERROR_STATUS_SUCCESS);
}

static void double_and_accept(Config *config, const char *rack_command) {
  assert_config_exec_status(config, rack_command, ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
}

static void test_cube_challenges_of_words(void) {
  Config *config = create_cube_config("set -cube 64");
  // A double gives up the challenge of a word.
  start_with_play(config, "commit 8D RETINAS");
  double_and_accept(config, "rack BOBWEEZ");
  assert_config_exec_status(config, "challenge",
                            ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE);

  // A player whose challenge failed may still double.
  start_with_play(config, "commit 8D RETINAS");
  assert_config_exec_status(config, "challenge 5", ERROR_STATUS_SUCCESS);
  double_and_accept(config, "rack BOBWEEZ");
  assert_cube(config, 2, 0, CUBE_OFFER_ACCEPTED);
  assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 0, CUBE_OFFER_NONE);
  assert_gcg_round_trip(config);
  config_destroy(config);
}

// Challenges put in, or taken out, at an earlier turn of the game.
static void test_cube_earlier_challenges(void) {
  Config *config = create_cube_config("set -cube 64");
  // Each double stays with its turn, and the last one stays at the end.
  start_with_play(config, "commit 8D RETINAS");
  double_and_accept(config, "rack BOBWEEZ");
  assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack HIATUSS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_began_with_double(config, 1, true);
  assert_config_exec_status(config, "goto 1", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "challenge 5", ERROR_STATUS_SUCCESS);
  assert_cube(config, 1, CUBE_NO_PLAYER, CUBE_OFFER_NONE);
  assert(game_history_get_num_events(config_get_game_history(config)) == 3);
  assert_began_with_double(config, 0, false);
  assert_began_with_double(config, 1, false);
  assert_began_with_double(config, 2, true);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 0, CUBE_OFFER_PENDING);
  assert_gcg_round_trip(config);
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "next", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "unchallenge", ERROR_STATUS_SUCCESS);
  assert(game_history_get_num_events(config_get_game_history(config)) == 2);
  assert_began_with_double(config, 0, false);
  assert_began_with_double(config, 1, true);
  assert_config_exec_status(config, "goto end", ERROR_STATUS_SUCCESS);
  assert_cube(config, 2, 0, CUBE_OFFER_PENDING);
  assert_gcg_round_trip(config);

  // Challenging a phony off drops the turns after it, and their doubles.
  start_with_play(config, "commit 8D RETNIAS");
  double_and_accept(config, "rack BOBWEEZ");
  assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  double_and_accept(config, "rack HIATUSS");
  assert_config_exec_status(config, "goto 1", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "challenge", ERROR_STATUS_SUCCESS);
  assert(game_history_get_num_events(config_get_game_history(config)) == 2);
  assert_began_with_double(config, 0, false);
  assert_began_with_double(config, 1, false);
  assert_cube(config, 1, CUBE_NO_PLAYER, CUBE_OFFER_NONE);
  assert_gcg_round_trip(config);

  // So does another play in place of an earlier one.
  start_with_play(config, "commit 8D RETINAS");
  double_and_accept(config, "rack BOBWEEZ");
  assert_config_exec_status(config, "goto start", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit 8D NASTIER", ERROR_STATUS_SUCCESS);
  assert_began_with_double(config, 0, false);
  assert_cube(config, 1, CUBE_NO_PLAYER, CUBE_OFFER_NONE);
  assert_gcg_round_trip(config);
  config_destroy(config);
}

// Six scoreless turns end a game with the cube at 2 and the first player
// ahead.
static void test_cube_game_end(void) {
  Config *config = create_cube_config("set -cube 64");
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "commit 8D RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack BOBWEEZ", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  for (int turn_idx = 0; turn_idx < MAX_SCORELESS_TURNS; turn_idx++) {
    assert_config_exec_status(config,
                              turn_idx % 2 == 0 ? "rack BOBWEEZ" : "rack AEIOU",
                              ERROR_STATUS_SUCCESS);
    assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  }
  const Game *game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) >
         player_get_score(game_get_player(game, 1)));
  assert_cube_string(config, "Cube: Player 1 wins 2 points.\n");
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_gcg_round_trip(config);
  config_destroy(config);
}

// A phony that comes off as the last scoreless turn ends the game at once, with
// the stake that its turn's double made.
static void test_cube_challenge_ends_game(void) {
  Config *config = create_cube_config("set -cube 64");
  for (int turn_idx = 0; turn_idx < MAX_SCORELESS_TURNS - 1; turn_idx++) {
    assert_config_exec_status(
        config, turn_idx % 2 == 0 ? "rack RETINAS" : "rack BOBWEEZ",
        ERROR_STATUS_SUCCESS);
    assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  }
  double_and_accept(config, "rack BOBWEEZ");
  assert_config_exec_status(config, "commit 8F BWZ", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "challenge", ERROR_STATUS_SUCCESS);
  assert(game_get_game_end_reason(config_get_game(config)) ==
         GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert_cube(config, 2, 0, CUBE_OFFER_NONE);
  // Player 2 loses more for the tiles left.
  assert_cube_string(config, "Cube: Player 1 wins 2 points.\n");
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_gcg_round_trip(config);

  // Back before the challenge, the challenger, who holds the cube, may double
  // instead of it, which drops the end of the game.
  char *goto_command = get_formatted_string("goto %d", MAX_SCORELESS_TURNS);
  assert_config_exec_status(config, goto_command, ERROR_STATUS_SUCCESS);
  free(goto_command);
  assert(game_get_game_end_reason(config_get_game(config)) ==
         GAME_END_REASON_NONE);
  double_and_accept(config, "rack RETINAS");
  assert_cube(config, 4, 1, CUBE_OFFER_ACCEPTED);
  assert_gcg_round_trip(config);
  assert_config_exec_status(config, "commit 9C RETINAS", ERROR_STATUS_SUCCESS);
  assert_cube(config, 4, 1, CUBE_OFFER_NONE);
  assert_gcg_round_trip(config);
  config_destroy(config);
}

// A whole game of the best plays by score, doubled whenever the cube allows
// it up to 8. The play that uses the last tiles leaves only a final pass or
// challenge, which last_command makes.
static void test_cube_whole_game(const char *last_command) {
  Config *config = create_cube_config("set -cube 8 -seed 11");
  // The cube at the start of each turn, before any double.
  Cube cubes_before_turns[MAX_GAME_EVENTS];
  int num_turns = 0;
  int num_doubles = 0;
  while (!game_over(config_get_game(config))) {
    const Game *game = config_get_game(config);
    const int player_on_turn_index = game_get_player_on_turn_index(game);
    if (rack_is_empty(
            player_get_rack(game_get_player(game, player_on_turn_index)))) {
      assert_config_exec_status(config, "rrack", ERROR_STATUS_SUCCESS);
    }
    Cube cube;
    assert(game_history_get_cube(config_get_game_history(config), &cube));
    cubes_before_turns[num_turns] = cube;
    if (cube_get_double_status(&cube, player_on_turn_index) ==
            CUBE_DOUBLE_ALLOWED &&
        num_turns >= 4 * num_doubles) {
      assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
      assert_gcg_round_trip(config);
      assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
      num_doubles++;
      assert_cube(config, 1 << num_doubles, 1 - player_on_turn_index,
                  CUBE_OFFER_ACCEPTED);
    }
    assert_config_exec_status(config, "tcommit", ERROR_STATUS_SUCCESS);
    num_turns++;
  }
  assert(num_doubles == 3);
  const GameHistory *history = config_get_game_history(config);
  assert(game_history_get_waiting_for_final_pass_or_challenge(history));
  Cube cube;
  // Every event so far is a turn.
  for (int turn_idx = 0; turn_idx < num_turns; turn_idx++) {
    assert(game_history_get_cube_before_event(history, turn_idx, &cube));
    assert(cube.limit == cubes_before_turns[turn_idx].limit);
    assert(cube.value == cubes_before_turns[turn_idx].value);
    assert(cube.holder_index == cubes_before_turns[turn_idx].holder_index);
    assert(cube.offer == CUBE_OFFER_NONE);
  }
  assert(game_history_get_cube(history, &cube));
  char *still_open = get_formatted_string(
      "Cube: 8, held by Player %d (limit 8)\n", cube.holder_index + 1);
  assert_cube_string(config, still_open);
  free(still_open);
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_config_exec_status(config, last_command, ERROR_STATUS_SUCCESS);
  assert(!game_history_get_waiting_for_final_pass_or_challenge(
      config_get_game_history(config)));
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  const Game *game = config_get_game(config);
  const bool player_one_wins = player_get_score(game_get_player(game, 0)) >
                               player_get_score(game_get_player(game, 1));
  assert_cube_string(config, player_one_wins
                                 ? "Cube: Player 1 wins 8 points.\n"
                                 : "Cube: Player 2 wins 8 points.\n");
  assert_gcg_round_trip(config);
  config_destroy(config);
}

#define CUBE_GCG_HEADER                                                        \
  "#description Created with MAGPIE\n"                                         \
  "#player1 jo Jo\n"                                                           \
  "#player2 al Al\n"                                                           \
  "#lexicon CSW21\n"

static void assert_gcg_status(const char *gcg, const error_code_t expected) {
  Config *config = config_create_or_die("set -lex CSW21");
  ErrorStack *error_stack = error_stack_create();
  config_parse_gcg_string(config, gcg, config_get_game_history(config),
                          error_stack);
  assert(error_stack_top(error_stack) == expected);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// Nobody may double once a game has ended, and a tie is worth nothing whatever
// the stake.
static void test_cube_tied_game_end(void) {
  Config *config = create_cube_config("set -cube 64");
  double_and_accept(config, "rack RETINAS");
  for (int turn_idx = 0; turn_idx < MAX_SCORELESS_TURNS; turn_idx++) {
    // Each player loses 7 for their tiles.
    assert_config_exec_status(
        config, turn_idx % 2 == 0 ? "rack RETINAS" : "rack AEILNRT",
        ERROR_STATUS_SUCCESS);
    assert_config_exec_status(config, "commit pass", ERROR_STATUS_SUCCESS);
  }
  const Game *game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) ==
         player_get_score(game_get_player(game, 1)));
  assert_cube(config, 2, 1, CUBE_OFFER_NONE);
  assert_cube_string(config, "Cube: the game is tied, for 0 points.\n");
  assert_config_exec_status(config, "double", ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_config_exec_status(config, "choosecube",
                            ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_gcg_round_trip(config);

  // Nor does a record with such a double load, by either player.
  char *gcg = get_gcg(config);
  for (int player_index = 0; player_index < 2; player_index++) {
    char *gcg_with_double = get_formatted_string(
        "%s#note cube: %s doubled to 4\n", gcg,
        game_history_player_get_nickname(config_get_game_history(config),
                                         player_index));
    assert_gcg_status(gcg_with_double, ERROR_STATUS_GCG_PARSE_INVALID_DOUBLE);
    free(gcg_with_double);
  }
  free(gcg);
  config_destroy(config);
}

static void test_cube_gcg_errors(void) {
  // Without a limit line, a note is only a note.
  assert_gcg_status(CUBE_GCG_HEADER ">jo: RETINAS 8D RETINAS +66 66\n"
                                    "#note cube: doubled to 16, accepted\n",
                    ERROR_STATUS_SUCCESS);
  assert_gcg_status("#description cube: limit 64\n" CUBE_GCG_HEADER
                    ">jo: RETINAS 8D RETINAS +66 66\n"
                    "#note cube: doubled to 2, accepted\n"
                    "#note cube: al doubled to 4, declined\n",
                    ERROR_STATUS_SUCCESS);
  assert_gcg_status("#description cube: limit 48\n" CUBE_GCG_HEADER
                    ">jo: RETINAS 8D RETINAS +66 66\n",
                    ERROR_STATUS_INVALID_CUBE_LIMIT);
  assert_gcg_status("#description cube: limit 64, match to 5, score 5\n",
                    ERROR_STATUS_INVALID_CUBE_MATCH);
  assert_gcg_status("#description cube: limit 64, match to 0, score 1\n",
                    ERROR_STATUS_INVALID_CUBE_MATCH);
  // A double in the Crawford game. A line whose score doesn't fit that game is
  // only a description.
  assert_gcg_status("#description cube: limit 64, match to 5, score 3, "
                    "Crawford game\n" CUBE_GCG_HEADER
                    ">jo: RETINAS 8D RETINAS +66 66\n"
                    "#note cube: doubled to 2, accepted\n",
                    ERROR_STATUS_SUCCESS);
  assert_gcg_status("#description cube: limit 64, match to 5, score 4, "
                    "Crawford game\n" CUBE_GCG_HEADER
                    ">jo: RETINAS 8D RETINAS +66 66\n"
                    "#note cube: doubled to 2, accepted\n",
                    ERROR_STATUS_GCG_PARSE_INVALID_DOUBLE);
  // A value that skips one, a double by the player who isn't on turn, one by
  // the player who doesn't hold the cube, and one past the limit.
  assert_gcg_status("#description cube: limit 64\n" CUBE_GCG_HEADER
                    ">jo: RETINAS 8D RETINAS +66 66\n"
                    "#note cube: doubled to 4, accepted\n",
                    ERROR_STATUS_GCG_PARSE_INVALID_DOUBLE);
  assert_gcg_status("#description cube: limit 64\n" CUBE_GCG_HEADER
                    ">jo: RETINAS 8D RETINAS +66 66\n"
                    "#note cube: jo doubled to 2, declined\n",
                    ERROR_STATUS_GCG_PARSE_INVALID_DOUBLE);
  assert_gcg_status("#description cube: limit 64\n" CUBE_GCG_HEADER
                    ">jo: RETINAS 8D RETINAS +66 66\n"
                    "#note cube: doubled to 2, accepted\n"
                    ">al: BOBWEEZ - +0 0\n"
                    "#note cube: jo doubled to 4\n",
                    ERROR_STATUS_GCG_PARSE_INVALID_DOUBLE);
  assert_gcg_status("#description cube: limit 2\n" CUBE_GCG_HEADER
                    ">jo: RETINAS 8D RETINAS +66 66\n"
                    "#note cube: doubled to 2, accepted\n"
                    "#note cube: al doubled to 4, declined\n",
                    ERROR_STATUS_GCG_PARSE_INVALID_DOUBLE);
}

void test_cube(void) {
  test_cube_rules();
  test_cube_match_rules();
  test_cube_match_commands();
  test_cube_match_crawford_commands();
  test_cube_off();
  test_cube_commands();
  test_cube_challenges();
  test_cube_challenges_of_words();
  test_cube_earlier_challenges();
  test_cube_game_end();
  test_cube_tied_game_end();
  test_cube_challenge_ends_game();
  test_cube_whole_game("commit pass");
  test_cube_whole_game("challenge 5");
  test_cube_gcg_errors();
}
