#include "task_watch_test.h"

#include "../src/def/contribute_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/thread_control.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/task_watch.h"
#include "../src/util/io_util.h"
#include "../src/util/json.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define WATCHED_PLAYER(recorder)                                               \
  "{\"lexicon\": \"CSW21\", \"leaves\": \"CSW21\", "                           \
  "\"recorder_type\": \"" recorder "\", \"sort_strategy\": \"equity\", "       \
  "\"num_plies\": 0, \"num_plays\": 100, \"num_plies_recorded\": 2, "          \
  "\"num_plays_recorded\": 10, \"movegens_per_move\": null, "                  \
  "\"movegen_margin\": 5.0, "                                                  \
  "\"use_wordmap\": false, \"use_rit\": false, \"use_wit\": false, "           \
  "\"endgame_plies\": 0, \"peg_max_bag\": 0}"

// A small budget: the game is what's looked at, not how well it is played.
#define WATCHED_PLAY_CHOOSER                                                   \
  "{\"lexicon\": \"CSW21\", \"leaves\": \"CSW21\", "                           \
  "\"win_pct_model\": \"winpct_english\", \"utility_w_winpct\": 1.0, "         \
  "\"utility_w_spread\": 0.3, \"utility_spread_scale\": 100.0, "               \
  "\"inference_margin\": 5.0, "                                                \
  "\"recorder_type\": \"best\", \"sort_strategy\": \"equity\", "               \
  "\"num_plies\": 0, \"num_plays\": 100, \"num_plies_recorded\": 2, "          \
  "\"num_plays_recorded\": 5, \"movegens_per_move\": 200, "                    \
  "\"movegen_margin\": 5.0, "                                                  \
  "\"use_wordmap\": false, \"use_rit\": false, \"use_wit\": false, "           \
  "\"endgame_plies\": 0, \"peg_max_bag\": 0, "                                 \
  "\"play_chooser\": {\"book\": null}}"

#define WATCHED_GAMES(job_type, num_games)                                     \
  "{\"job_type\": \"" job_type "\", \"variant\": \"classic\", "                \
  "\"letter_distribution\": \"english\", "                                     \
  "\"board_layout\": \"standard15\", \"seed\": \"23\", "                       \
  "\"num_games\": " num_games ", \"capture_positions\": true, "                \
  "\"capture_first_divergence\": false, \"bingo_bonus\": 50, "                 \
  "\"sim_cutoff\": 0.005, \"autoplay_static_bag\": 0, "                        \
  "\"player1\": " WATCHED_PLAYER("best") ", "                                  \
                                         "\"player2\": " WATCHED_PLAYER(       \
                                             "best") "}"

enum {
  // Moves enough to be partway through a game, and to end any game.
  WATCHED_SOME_MOVES = 4,
  WATCHED_ALL_MOVES = 1000,
};

// Runs a task as contribute does, watched by `watch` (NULL for no one), and
// returns its result.
static char *run_task(TaskWatch *watch, const char *job_type,
                      const char *request_json, int threads) {
  Config *config = config_create_default_test();
  config_set_contribute_run(config, watch, NULL);
  ErrorStack *error_stack = error_stack_create();
  Config *task_config = config_create_for_contribute(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  thread_control_set_status(config_get_thread_control(task_config),
                            THREAD_CONTROL_STATUS_STARTED);
  const JsonValue *request = json_parse(request_json, error_stack);
  assert(error_stack_is_empty(error_stack));
  if (watch) {
    task_watch_start_task(watch, 3, "a job", job_type);
  }
  char *result = NULL;
  uint64_t movegens = 0;
  assert(config_contribute_execute(task_config, job_type, request, threads,
                                   NULL, &result, &movegens, error_stack));
  assert(error_stack_is_empty(error_stack));
  assert(result);
  json_destroy(request);
  error_stack_destroy(error_stack);
  config_destroy_for_contribute(task_config);
  config_destroy(config);
  return result;
}

static const JsonValue *watch_state(TaskWatch *watch) {
  StringBuilder *sb = string_builder_create();
  bool first = true;
  json_write_object_start(sb);
  task_watch_add_json(watch, sb, &first);
  json_write_object_end(sb);
  ErrorStack *error_stack = error_stack_create();
  const JsonValue *state = json_parse(string_builder_peek(sb), error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  string_builder_destroy(sb);
  return state;
}

// The GCG reads back as a whole game, whose own scoring agrees with the score
// written on its last line.
static void assert_gcg_is_a_finished_game(Config *config, const char *gcg) {
  ErrorStack *error_stack = error_stack_create();
  GameHistory *history = config_get_game_history(config);
  config_parse_gcg_string(config, gcg, history, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    assert(false);
  }
  const int num_events = game_history_get_num_events(history);
  assert(num_events > 10);
  ErrorStack *play_errors = error_stack_create();
  Game *game = config_get_game(config);
  game_play_n_events_validating_scores(history, game, num_events,
                                       GCG_SCORES_STRICT, play_errors);
  assert(error_stack_is_empty(play_errors));
  error_stack_destroy(play_errors);
  assert(game_over(game));
  // The last line's player and total: ">p2: (EE) +4 401".
  const char *last_line = strrchr(gcg, '>');
  const char *last_space = strrchr(gcg, ' ');
  assert(last_line && last_space && last_space > last_line);
  const char *nickname = last_line[2] == '1' ? "p1" : "p2";
  const int seat =
      strings_equal(game_history_player_get_nickname(history, 0), nickname) ? 0
                                                                            : 1;
  assert(equity_to_int(player_get_score(game_get_player(game, seat))) ==
         string_to_int(last_space + 1, error_stack));
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
}

static void assert_follows_games(const char *job_type, const char *request,
                                 int num_games, int threads) {
  TaskWatch *watch = task_watch_create();
  // Nothing is recorded until it is asked for.
  char *unwatched = run_task(NULL, job_type, request, threads);
  char *unasked = run_task(watch, job_type, request, threads);
  const JsonValue *state = watch_state(watch);
  assert(!json_object_get(state, "follow"));
  const JsonValue *task = json_object_get(state, "task");
  assert(strings_equal(json_get_string_or_null(task, "name"), "a job"));
  assert(strings_equal(json_get_string_or_null(task, "type"), job_type));
  assert(!json_get_bool_or(task, "oneAtATime", true));
  json_destroy(state);

  task_watch_want_next(watch, 0);
  char *watched = run_task(watch, job_type, request, threads);
  // Watching changes nothing the task computes. With several threads the
  // positions' order is still the games'.
  if (threads == 1) {
    assert_strings_equal(unwatched, unasked);
    assert_strings_equal(unwatched, watched);
  }
  state = watch_state(watch);
  const JsonValue *follow = json_object_get(state, "follow");
  assert(follow);
  assert(json_get_bool_or(follow, "over", false));
  assert(json_get_int64_or(follow, "id", 0) == 1);
  assert(json_get_int64_or(follow, "task", 0) == 3);
  const JsonValue *games = json_object_get(follow, "games");
  assert(json_array_length(games) == num_games);
  Config *config = config_create_default_test();
  bool player1_started = false;
  for (int game_idx = 0; game_idx < num_games; game_idx++) {
    const JsonValue *game = json_array_get(games, game_idx);
    assert(json_get_bool_or(game, "over", false));
    const char *gcg = json_get_string_or_null(game, "gcg");
    assert(has_substring(gcg, "#lexicon CSW21"));
    // Either player starts, and the other one starts a pair's second game.
    const bool player1_starts = has_substring(gcg, "#player1 p1 P1 static");
    assert(player1_starts || has_substring(gcg, "#player1 p2 P2 static"));
    assert(game_idx == 0 || player1_starts != player1_started);
    player1_started = player1_starts;
    assert_gcg_is_a_finished_game(config, gcg);
  }
  config_destroy(config);
  json_destroy(state);

  // Asked for what follows something else than the last game followed, it
  // keeps that one; asked for what follows it, the next is another game.
  task_watch_want_next(watch, 0);
  char *kept = run_task(watch, job_type, request, threads);
  state = watch_state(watch);
  assert(json_get_int64_or(json_object_get(state, "follow"), "id", 0) == 1);
  json_destroy(state);
  free(kept);
  task_watch_want_next(watch, 1);
  char *again = run_task(watch, job_type, request, threads);
  state = watch_state(watch);
  assert(json_get_int64_or(json_object_get(state, "follow"), "id", 0) == 2);
  json_destroy(state);
  // Between tasks there is no task, and the last game stays to be seen.
  task_watch_end_task(watch, 7);
  state = watch_state(watch);
  assert(!json_object_get(state, "task"));
  assert(json_object_get(state, "follow"));
  assert(json_get_int64_or(state, "completed", 0) == 7);
  json_destroy(state);
  free(unwatched);
  free(unasked);
  free(watched);
  free(again);
  task_watch_destroy(watch);
}

static void test_an_opening_rack_is_followed(void) {
  const char *request =
      "{\"job_type\": \"opening_rack\", \"variant\": \"classic\", "
      "\"letter_distribution\": \"english\", "
      "\"board_layout\": \"standard15\", \"seed\": \"7\", "
      "\"bingo_bonus\": 50, \"sim_cutoff\": 0.005, "
      "\"racks\": [\"AEINRST\", \"QI\"], "
      "\"player\": " WATCHED_PLAYER("all") "}";
  TaskWatch *watch = task_watch_create();
  char *unwatched = run_task(NULL, "opening_rack", request, 1);
  task_watch_want_next(watch, 0);
  char *watched = run_task(watch, "opening_rack", request, 1);
  assert_strings_equal(unwatched, watched);
  const JsonValue *state = watch_state(watch);
  const JsonValue *follow = json_object_get(state, "follow");
  assert(json_get_bool_or(follow, "over", false));
  assert(strings_equal(json_get_string_or_null(follow, "rack"), "AEINRST"));
  assert(json_get_int64_or(follow, "index", -1) == 0);
  assert(json_get_int64_or(follow, "count", 0) == 2);
  assert(
      has_substring(json_get_string_or_null(follow, "gcg"), "#rack1 AEINRST"));
  const JsonValue *moves = json_object_get(follow, "moves");
  assert(json_array_length(moves) == CONTRIBUTE_WATCHED_PLAYS);
  // They are the result's own first plays.
  ErrorStack *error_stack = error_stack_create();
  const JsonValue *result = json_parse(watched, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  const JsonValue *result_moves = json_object_get(
      json_array_get(json_object_get(result, CONTRIBUTE_KEY_RACKS), 0),
      CONTRIBUTE_KEY_MOVES);
  for (int move_idx = 0; move_idx < CONTRIBUTE_WATCHED_PLAYS; move_idx++) {
    assert_strings_equal(
        json_get_string_or_null(json_array_get(moves, move_idx), "move"),
        json_get_string_or_null(json_array_get(result_moves, move_idx),
                                "move"));
  }
  json_destroy(result);
  json_destroy(state);
  free(unwatched);
  free(watched);
  task_watch_destroy(watch);
}

// A game's players are told as they play: PlayChooser, whose own number of
// plies is 0, isn't taken for a static player.
static void test_a_play_chooser_is_told_from_a_static_player(void) {
  const char *request =
      "{\"job_type\": \"games\", \"variant\": \"classic\", "
      "\"letter_distribution\": \"english\", "
      "\"board_layout\": \"standard15\", \"seed\": \"23\", "
      "\"num_games\": 1, \"capture_positions\": true, "
      "\"capture_first_divergence\": false, \"bingo_bonus\": 50, "
      "\"sim_cutoff\": 0.005, \"autoplay_static_bag\": 0, "
      "\"player1\": " WATCHED_PLAY_CHOOSER ", "
      "\"player2\": " WATCHED_PLAYER("best") "}";
  TaskWatch *watch = task_watch_create();
  task_watch_want_next(watch, 0);
  char *result = run_task(watch, "games", request, 1);
  const JsonValue *state = watch_state(watch);
  const JsonValue *games =
      json_object_get(json_object_get(state, "follow"), "games");
  assert(json_array_length(games) == 1);
  assert(json_get_bool_or(json_object_get(state, "task"), "oneAtATime", false));
  const char *gcg = json_get_string_or_null(json_array_get(games, 0), "gcg");
  assert(has_substring(gcg, " p1 P1 PlayChooser\n"));
  assert(has_substring(gcg, " p2 P2 static\n"));
  Config *config = config_create_default_test();
  assert_gcg_is_a_finished_game(config, gcg);
  config_destroy(config);
  json_destroy(state);
  free(result);
  task_watch_destroy(watch);
}

// Plays up to max_moves more moves of a game as autoplay does, telling the
// watch of each, and returns the number of the turn it got to.
static int play_watched_moves(TaskWatch *watch, Game *game, MoveList *move_list,
                              uint64_t game_number, int pair_game_number,
                              int turn_number, int max_moves) {
  for (int move_idx = 0; move_idx < max_moves && !game_over(game); move_idx++) {
    const Move *move = get_top_equity_move(game, move_list);
    task_watch_observe_move(watch, 0, game, move, NULL, game_number,
                            pair_game_number, turn_number);
    play_move(move, game, NULL);
    turn_number++;
  }
  return turn_number;
}

static void start_watched_game(Game *game, uint64_t seed) {
  game_reset(game);
  game_seed(game, seed);
  draw_starting_racks(game);
}

static void start_watched_task(TaskWatch *watch, bool one_at_a_time) {
  task_watch_start_task(watch, 3, "a job", "games");
  task_watch_set_rules(watch, "CSW21", "standard15", "english", "classic",
                       "PlayChooser", "PlayChooser", one_at_a_time);
}

static int count_moves(const char *gcg) {
  int num_moves = 0;
  for (const char *line = strchr(gcg, '>'); line;
       line = strchr(line + 1, '>')) {
    num_moves++;
  }
  return num_moves;
}

// What is followed is this work, with this many games, the first of them
// this far along (any number of moves for a negative one).
static void assert_followed(TaskWatch *watch, int64_t id, bool over,
                            int num_games, int num_moves) {
  const JsonValue *state = watch_state(watch);
  const JsonValue *follow = json_object_get(state, "follow");
  assert(follow);
  assert(json_get_int64_or(follow, "id", 0) == id);
  assert(json_get_int64_or(follow, "task", 0) == 3);
  assert(json_get_bool_or(follow, "over", !over) == over);
  const JsonValue *games = json_object_get(follow, "games");
  assert(json_array_length(games) == num_games);
  if (num_moves >= 0) {
    assert(count_moves(json_get_string_or_null(json_array_get(games, 0),
                                               "gcg")) == num_moves);
  }
  json_destroy(state);
}

static void assert_nothing_followed(TaskWatch *watch) {
  const JsonValue *state = watch_state(watch);
  assert(!json_object_get(state, "follow"));
  json_destroy(state);
}

// Asked for partway through, a game played on its own is followed from its
// first move; one of many at a time is not, and the next to start is.
static void test_the_game_being_played_is_followed(void) {
  Config *config = config_create_default_test();
  load_and_exec_config_or_die(
      config, "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 best "
              "-r2 best -numplays 1");
  load_and_exec_config_or_die(config, "new");
  Game *game = game_duplicate(config_get_game(config));
  Game *second_game = game_duplicate(game);
  MoveList *move_list = move_list_create(1);
  TaskWatch *watch = task_watch_create();

  start_watched_task(watch, true);
  start_watched_game(game, 1);
  int turn =
      play_watched_moves(watch, game, move_list, 0, 0, 0, WATCHED_SOME_MOVES);
  assert_nothing_followed(watch);
  task_watch_want_next(watch, 0);
  assert_followed(watch, 1, false, 1, WATCHED_SOME_MOVES);
  // It goes on as it is played, to its end, and stays while the next is.
  turn = play_watched_moves(watch, game, move_list, 0, 0, turn, 1);
  assert_followed(watch, 1, false, 1, WATCHED_SOME_MOVES + 1);
  play_watched_moves(watch, game, move_list, 0, 0, turn, WATCHED_ALL_MOVES);
  assert(game_over(game));
  assert_followed(watch, 1, true, 1, -1);
  const JsonValue *state = watch_state(watch);
  assert_gcg_is_a_finished_game(
      config,
      json_get_string_or_null(
          json_array_get(
              json_object_get(json_object_get(state, "follow"), "games"), 0),
          "gcg"));
  json_destroy(state);
  start_watched_game(game, 2);
  turn =
      play_watched_moves(watch, game, move_list, 1, 0, 0, WATCHED_SOME_MOVES);
  assert_followed(watch, 1, true, 1, -1);
  // Done with an older one than was followed last, nothing changes.
  task_watch_want_next(watch, 0);
  assert_followed(watch, 1, true, 1, -1);
  task_watch_want_next(watch, 1);
  assert_followed(watch, 2, false, 1, WATCHED_SOME_MOVES);
  play_watched_moves(watch, game, move_list, 1, 0, turn, WATCHED_ALL_MOVES);

  // A game over before it was asked for isn't followed: the next to start is.
  start_watched_game(game, 3);
  play_watched_moves(watch, game, move_list, 2, 0, 0, WATCHED_ALL_MOVES);
  task_watch_want_next(watch, 2);
  assert_followed(watch, 2, true, 1, -1);
  start_watched_game(game, 4);
  play_watched_moves(watch, game, move_list, 3, 0, 0, 1);
  assert_followed(watch, 3, false, 1, 1);
  // Cut short, it is over, and the game after it is recorded too.
  start_watched_game(game, 5);
  play_watched_moves(watch, game, move_list, 4, 0, 0, WATCHED_SOME_MOVES);
  assert_followed(watch, 3, true, 1, 1);
  task_watch_want_next(watch, 3);
  assert_followed(watch, 4, false, 1, WATCHED_SOME_MOVES);

  // A pair is followed with both its games.
  start_watched_game(game, 6);
  start_watched_game(second_game, 6);
  const int first_turn =
      play_watched_moves(watch, game, move_list, 5, 1, 0, WATCHED_SOME_MOVES);
  const int second_turn =
      play_watched_moves(watch, second_game, move_list, 5, 2, 0, 1);
  task_watch_want_next(watch, 4);
  assert_followed(watch, 5, false, 2, WATCHED_SOME_MOVES);
  play_watched_moves(watch, game, move_list, 5, 1, first_turn,
                     WATCHED_ALL_MOVES);
  assert_followed(watch, 5, false, 2, -1);
  play_watched_moves(watch, second_game, move_list, 5, 2, second_turn,
                     WATCHED_ALL_MOVES);
  assert_followed(watch, 5, true, 2, -1);

  // A game its task ended before it was asked for goes with the task.
  start_watched_game(game, 7);
  play_watched_moves(watch, game, move_list, 6, 0, 0, WATCHED_SOME_MOVES);
  task_watch_end_task(watch, 1);
  task_watch_want_next(watch, 5);
  assert_followed(watch, 5, true, 2, -1);
  task_watch_destroy(watch);

  // Many at a time, only the next to start is followed.
  watch = task_watch_create();
  start_watched_task(watch, false);
  start_watched_game(game, 8);
  turn =
      play_watched_moves(watch, game, move_list, 0, 0, 0, WATCHED_SOME_MOVES);
  task_watch_want_next(watch, 0);
  play_watched_moves(watch, game, move_list, 0, 0, turn, 1);
  assert_nothing_followed(watch);
  start_watched_game(game, 9);
  play_watched_moves(watch, game, move_list, 1, 0, 0, 1);
  assert_followed(watch, 1, false, 1, 1);
  task_watch_destroy(watch);

  move_list_destroy(move_list);
  game_destroy(second_game);
  game_destroy(game);
  config_destroy(config);
}

void test_task_watch(void) {
  assert_follows_games("games", WATCHED_GAMES("games", "4"), 1, 1);
  assert_follows_games("game_pairs", WATCHED_GAMES("game_pairs", "3"), 2, 1);
  assert_follows_games("games", WATCHED_GAMES("games", "20"), 1, 3);
  assert_follows_games("game_pairs", WATCHED_GAMES("game_pairs", "9"), 2, 3);
  test_an_opening_rack_is_followed();
  test_a_play_chooser_is_told_from_a_static_player();
  test_the_game_being_played_is_followed();
}
