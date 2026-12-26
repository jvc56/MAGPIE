// The games and game_pairs players that state how PlayChooser plays, which
// small tables a player plays with, and whether its inferences are steered.

#include "contribute_players_test.h"

#include "../src/compat/ctime.h"
#include "../src/def/contribute_defs.h"
#include "../src/def/play_chooser_setting_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/autoplay_results.h"
#include "../src/ent/play_chooser_settings.h"
#include "../src/ent/players_data.h"
#include "../src/ent/thread_control.h"
#include "../src/impl/config.h"
#include "../src/impl/contribute.h"
#include "../src/util/io_util.h"
#include "../src/util/json.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Each player is an object that starts with a test's own members, `extra`,
// each followed by a comma. The first of two members with one name is the one
// read, so these change those of the player they are added to.

// A static player, with room for what a test adds.
#define STATIC_PLAYER(extra)                                                   \
  "{" extra "\"lexicon\": \"CSW21\", \"leaves\": \"CSW21\", "                  \
  "\"recorder_type\": \"best\", \"sort_strategy\": \"equity\", "               \
  "\"num_plies\": 0, \"num_plays\": 100, \"num_plies_recorded\": 2, "          \
  "\"num_plays_recorded\": 5, \"movegens_per_move\": null, "                   \
  "\"movegen_margin\": 5.0, \"endgame_plies\": 0, \"peg_max_bag\": 0}"

#define CHOOSER_MOVEGENS "2000"

// What PlayChooser is told besides its budget, as birdtest states it.
#define CHOOSER_VALUES                                                         \
  "\"win_pct_model\": \"winpct_english\", \"utility_w_winpct\": 1.0, "         \
  "\"utility_w_spread\": 0.3, \"utility_spread_scale\": 100.0, "               \
  "\"inference_margin\": 5.0, "

// One that thinks for a moment, where its plays do not matter.
#define QUICK_CHOOSER_PLAYER(extra)                                            \
  CHOOSER_PLAYER(extra "\"movegens_per_move\": 200, ")

#define CHOOSER_PLAYER(extra)                                                  \
  STATIC_PLAYER(extra "\"play_chooser\": {\"book\": null}, "                   \
                      "\"movegens_per_move\": " CHOOSER_MOVEGENS               \
                      ", " CHOOSER_VALUES)

// A simulating player that infers.
#define SIMMING_PLAYER(extra)                                                  \
  STATIC_PLAYER(                                                               \
      extra "\"num_plies\": 2, \"num_plays\": 3, \"max_iterations\": 20, "     \
            "\"win_pct_model\": \"winpct_english\", \"stopping_pct\": 99.0, "  \
            "\"use_inference\": true, \"time_limit_secs\": 0, "                \
            "\"min_play_iterations\": 5, \"threshold\": \"gk16\", "            \
            "\"sampling_rule\": \"top_two_ids\", \"utility_w_winpct\": 1.0, "  \
            "\"utility_w_spread\": 0.5, \"utility_spread_scale\": 100.0, "     \
            "\"inference_margin\": 5.0, \"sim_finish\": false, "               \
            "\"lamc\": {\"enabled\": false}, "                                 \
            "\"rlamc\": {\"enabled\": false}, ")

#define ALL_TABLES                                                             \
  "\"pat\": \"CSW21\", \"inference_temperatures\": \"CSW21_inftemp\", "        \
  "\"peg_adjust\": \"CSW21_pegadjust\", "

#define STEERED                                                                \
  "\"inference_steer\": {\"enabled\": true, \"racks\": 8, \"rollouts\": 1, "   \
  "\"max_bag\": 1000}, "

#define PIN(role, name)                                                        \
  "{\"role\": \"" role "\", \"name\": \"" name "\", \"sha256\": \"ab\"}"

static const char *const every_table_pinned =
    PIN("pat", "CSW21") ", " PIN("inftemp", "CSW21_inftemp") ", " PIN(
        "pegadjust", "CSW21_pegadjust") ", " PIN("winpct", "winpct_english");

// A run of tasks: a config that lasts from one to the next, as contribute's
// does, and what the run knows of its current claim.
typedef struct TaskRun {
  const char *settings_path;
  Config *parent;
  Config *config;
  ContributeState *state;
  ErrorStack *error_stack;
} TaskRun;

static TaskRun task_run_create(const char *settings_path) {
  TaskRun run = {.settings_path = settings_path,
                 .parent = config_create_default_test(),
                 .error_stack = error_stack_create()};
  FILE *settings = fopen_or_die(settings_path, "w");
  (void)fputs("server https://birdtest.example\n", settings);
  fclose_or_die(settings);
  run.config = config_create_for_contribute(run.parent, run.error_stack);
  assert(error_stack_is_empty(run.error_stack));
  thread_control_set_status(config_get_thread_control(run.config),
                            THREAD_CONTROL_STATUS_STARTED);
  run.state = contribute_state_create(
      settings_path, config_get_thread_control(run.config), run.error_stack);
  assert(error_stack_is_empty(run.error_stack));
  return run;
}

static void task_run_destroy(TaskRun *run) {
  contribute_state_destroy(run->state);
  config_destroy_for_contribute(run->config);
  config_destroy(run->parent);
  error_stack_destroy(run->error_stack);
  (void)remove(run->settings_path);
}

// Has the run's claim pin `files`, the members of expected_data.files.
static void task_run_pin(TaskRun *run, const char *files) {
  char *assignment = get_formatted_string(
      "{\"expected_data\": {\"algorithm\": \"sha256\", \"files\": [%s]}}",
      files);
  contribute_state_set_assignment(run->state,
                                  json_parse(assignment, run->error_stack));
  assert(error_stack_is_empty(run->error_stack));
  free(assignment);
}

// Runs a games task on one thread and returns its result, or NULL if it was
// refused, which must be as the server's error.
static char *task_run_games(TaskRun *run, const char *run_settings,
                            const char *player1, const char *player2) {
  char *text = get_formatted_string(
      "{%s\"job_type\": \"games\", \"variant\": \"classic\", "
      "\"letter_distribution\": \"english\", "
      "\"board_layout\": \"standard15\", \"seed\": \"23\", "
      "\"num_games\": 1, \"capture_positions\": true, "
      "\"capture_first_divergence\": false, \"bingo_bonus\": 50, "
      "\"sim_cutoff\": 0.005, \"autoplay_static_bag\": 0, "
      "\"player1\": %s, \"player2\": %s}",
      run_settings, player1, player2);
  const JsonValue *request = json_parse(text, run->error_stack);
  free(text);
  assert(error_stack_is_empty(run->error_stack));
  char *result = NULL;
  uint64_t movegens = 0;
  assert(config_contribute_execute(run->config, "games", request, 1, run->state,
                                   &result, &movegens, run->error_stack));
  json_destroy(request);
  if (!error_stack_is_empty(run->error_stack)) {
    if (error_stack_top(run->error_stack) !=
        ERROR_STATUS_CONTRIBUTE_SERVER_ERROR) {
      error_stack_print_and_reset(run->error_stack);
      assert(false);
    }
    error_stack_reset(run->error_stack);
    assert(!result);
  }
  return result;
}

static char *task_run_games_or_die(TaskRun *run, const char *run_settings,
                                   const char *player1, const char *player2) {
  char *result = task_run_games(run, run_settings, player1, player2);
  assert(result);
  return result;
}

static const char *task_run_table(const TaskRun *run, players_data_t type,
                                  int player_index) {
  const PlayersData *players_data = config_get_players_data(run->config);
  return players_data_get_data(players_data, type, player_index)
             ? players_data_get_data_name(players_data, type, player_index)
             : NULL;
}

static bool names_match(const char *left, const char *right) {
  return left == NULL ? right == NULL
                      : right != NULL && strings_equal(left, right);
}

// The result of the command line's game of two players with every table and
// `options`, in what task_run_games otherwise states.
static char *play_from_the_command_line(const char *options) {
  char *settings = get_formatted_string(
      "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 best -r2 best "
      "-threads 1 -hr false -maxnumdplays 5 -shplies 2 -pat CSW21 "
      "-inftemps CSW21_inftemp -pegadjust CSW21_pegadjust "
      "-winpct winpct_english -uwin 1.0 -uspreadscale 100 -imargin 5 "
      "-cutoff 0.005 -book false %s",
      options);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(config, "autoplay games,positions 1 -seed 23");
  char *result = string_duplicate(
      autoplay_results_get_json(config_get_autoplay_results(config), false));
  config_destroy(config);
  return result;
}

// A PlayChooser player plays through contribute exactly as the same settings
// play from the command line, and its turns report the searches that chose
// them. Capturing them changes no game, and neither does what the task before
// it loaded.
static void test_play_chooser_plays_as_the_command_line_does(void) {
  TaskRun run = task_run_create("contribute_players_test_chooser.txt");
  task_run_pin(&run, every_table_pinned);
  const char *chooser = CHOOSER_PLAYER(ALL_TABLES);
  char *result = task_run_games_or_die(&run, "", chooser, chooser);

  char *cli_result = play_from_the_command_line(
      "-numplays 100 -uspread 0.3 -pc1 0 -pc2 0 -movebudget " CHOOSER_MOVEGENS);
  assert_strings_equal(result, cli_result);
  free(cli_result);

  const JsonValue *parsed = json_parse(result, run.error_stack);
  assert(error_stack_is_empty(run.error_stack));
  const JsonValue *positions =
      json_object_get(parsed, CONTRIBUTE_KEY_POSITIONS);
  int simulated = 0;
  int solved = 0;
  int inferred = 0;
  for (int position_idx = 0; position_idx < json_array_length(positions);
       position_idx++) {
    const JsonValue *position = json_array_get(positions, position_idx);
    const char *analysis = json_get_string_or_null(position, "analysis");
    assert(json_array_length(json_object_get(position, "moves")) > 0);
    if (strings_equal(analysis, CONTRIBUTE_ANALYSIS_SIM)) {
      simulated++;
    } else if (!strings_equal(analysis, CONTRIBUTE_ANALYSIS_STATIC)) {
      solved++;
    }
    const JsonValue *inference =
        json_object_get(position, CONTRIBUTE_KEY_INFERENCE);
    if (!inference) {
      continue;
    }
    inferred++;
    assert(strings_equal(analysis, CONTRIBUTE_ANALYSIS_SIM));
    // Its temperatures weight the inference: each leave says what share of it
    // it is, and the leaves are in that order.
    const JsonValue *leaves = json_object_get(inference, CONTRIBUTE_KEY_LEAVES);
    double previous = 1.0;
    double total = 0.0;
    for (int leave_idx = 0; leave_idx < json_array_length(leaves);
         leave_idx++) {
      const double share =
          json_get_double(json_array_get(leaves, leave_idx),
                          CONTRIBUTE_KEY_SHARE, run.error_stack);
      assert(error_stack_is_empty(run.error_stack));
      assert(share >= 0.0 && share <= previous);
      previous = share;
      total += share;
    }
    assert(total <= 1.00001);
  }
  printf("PlayChooser task: %d simulated, %d solved, %d inferred of %d turns\n",
         simulated, solved, inferred, json_array_length(positions));
  assert(simulated > 0 && solved > 0 && inferred > 0);

  // Another task in between, and no capture.
  free(task_run_games_or_die(&run, "", STATIC_PLAYER(""), STATIC_PLAYER("")));
  char *uncaptured = task_run_games_or_die(
      &run, "\"capture_positions\": false, ", chooser, chooser);
  const char *captured_positions =
      strstr(result, ", \"" CONTRIBUTE_KEY_POSITIONS "\"");
  if (!captured_positions) {
    captured_positions = strstr(result, ",\"" CONTRIBUTE_KEY_POSITIONS "\"");
  }
  assert(captured_positions);
  assert(!has_substring(uncaptured, CONTRIBUTE_KEY_POSITIONS));
  // All that comes before the positions: what the games came to.
  assert(strncmp(result, uncaptured, (size_t)(captured_positions - result)) ==
         0);
  free(uncaptured);
  json_destroy(parsed);
  free(result);
  task_run_destroy(&run);
}

// A server that sends a PlayChooser player more or less than it plays by, or a
// player that looks like one whose play_chooser was lost, is told so.
static void test_a_play_chooser_player_is_validated(void) {
  TaskRun run = task_run_create("contribute_players_test_refusals.txt");
  task_run_pin(&run, every_table_pinned);
  const char *const refused[] = {
      CHOOSER_PLAYER("\"play_chooser\": true, "),
      CHOOSER_PLAYER("\"play_chooser\": {}, "),
      CHOOSER_PLAYER("\"play_chooser\": {\"book\": 7}, "),
      CHOOSER_PLAYER("\"play_chooser\": {\"book\": \"../CSW21\"}, "),
      CHOOSER_PLAYER("\"play_chooser\": {\"book\": null, \"time\": 1}, "),
      CHOOSER_PLAYER("\"num_plies\": 2, "),
      SIMMING_PLAYER("\"play_chooser\": {\"book\": null}, "),
      CHOOSER_PLAYER("\"endgame_plies\": 2, "),
      CHOOSER_PLAYER("\"peg_max_bag\": 2, "),
      CHOOSER_PLAYER("\"movegens_per_move\": null, "),
      CHOOSER_PLAYER("\"win_pct_model\": null, "),
      CHOOSER_PLAYER("\"utility_w_winpct\": null, "),
      CHOOSER_PLAYER("\"utility_w_spread\": null, "),
      CHOOSER_PLAYER("\"utility_spread_scale\": null, "),
      CHOOSER_PLAYER("\"inference_margin\": null, "),
      CHOOSER_PLAYER("\"max_iterations\": 100, "),
      CHOOSER_PLAYER("\"time_limit_secs\": 1, "),
      CHOOSER_PLAYER("\"use_inference\": true, "),
      CHOOSER_PLAYER("\"lamc\": {\"enabled\": false}, "),
      CHOOSER_PLAYER("\"rlamc\": {\"enabled\": false}, "),
      CHOOSER_PLAYER("\"sim_finish\": true, "),
      CHOOSER_PLAYER("\"opening_book\": \"CSW21\", "),
      CHOOSER_PLAYER(ALL_TABLES STEERED),
      CHOOSER_PLAYER("\"play_chooser\": null, "),
  };
  for (size_t case_idx = 0; case_idx < sizeof(refused) / sizeof(refused[0]);
       case_idx++) {
    if (task_run_games(&run, "", refused[case_idx], STATIC_PLAYER(""))) {
      log_fatal("accepted: %s", refused[case_idx]);
    }
  }
  assert(!task_run_games(&run, "\"threading_mode\": \"pgp\", ",
                         CHOOSER_PLAYER(""), CHOOSER_PLAYER("")));
  // One player may be a PlayChooser and the other not.
  free(task_run_games_or_die(&run, "", STATIC_PLAYER(""),
                             QUICK_CHOOSER_PLAYER("")));
  task_run_destroy(&run);
}

// A win% weight of 0 beside a spread weight means spread alone, as a weight too
// small to count does, and not the default weight.
static void test_a_play_chooser_player_may_value_spread_alone(void) {
  TaskRun run = task_run_create("contribute_players_test_spread_alone.txt");
  task_run_pin(&run, every_table_pinned);
  const char *const weights[] = {
      CHOOSER_PLAYER("\"utility_w_spread\": 1.0, \"utility_w_winpct\": 0, "),
      CHOOSER_PLAYER(
          "\"utility_w_spread\": 1.0, \"utility_w_winpct\": 1e-30, "),
      CHOOSER_PLAYER("\"utility_w_spread\": 1.0, \"utility_w_winpct\": 1.0, "),
  };
  char *results[sizeof(weights) / sizeof(weights[0])];
  for (size_t i = 0; i < sizeof(weights) / sizeof(weights[0]); i++) {
    results[i] = task_run_games_or_die(&run, "", weights[i], weights[i]);
  }
  assert_strings_equal(results[0], results[1]);
  assert(!strings_equal(results[0], results[2]));
  for (size_t i = 0; i < sizeof(weights) / sizeof(weights[0]); i++) {
    free(results[i]);
  }
  task_run_destroy(&run);
}

// How many of a result's pre-endgame and endgame plays have a projected spread
// and how many none, by whether the solve was an endgame's.
static void count_spreads(TaskRun *run, const char *text, int known[2],
                          int unknown[2]) {
  const JsonValue *result = json_parse(text, run->error_stack);
  assert(error_stack_is_empty(run->error_stack));
  const JsonValue *positions = json_object_get(result, "positions");
  for (int pos_idx = 0; pos_idx < json_array_length(positions); pos_idx++) {
    const JsonValue *position = json_array_get(positions, pos_idx);
    const char *analysis = json_get_string_or_null(position, "analysis");
    const int is_endgame =
        strings_equal(analysis, CONTRIBUTE_ANALYSIS_ENDGAME) ? 1 : 0;
    if (!is_endgame && !strings_equal(analysis, CONTRIBUTE_ANALYSIS_PEG)) {
      continue;
    }
    const JsonValue *moves = json_object_get(position, "moves");
    for (int move_idx = 0; move_idx < json_array_length(moves); move_idx++) {
      const JsonValue *move = json_array_get(moves, move_idx);
      assert(json_object_get(move, CONTRIBUTE_KEY_FIDELITY_PLIES));
      if (json_object_get(move, CONTRIBUTE_KEY_MEAN_SPREAD)) {
        known[is_endgame]++;
      } else {
        unknown[is_endgame]++;
      }
    }
  }
  json_destroy(result);
}

// From 240000 movegens a pre-endgame of PlayChooser's ranks plays its last
// stage did not reach on who wins alone. Those have no projected spread and are
// reported without one, and an endgame after it with its own; below, every play
// has one.
static void test_a_spread_no_solve_found_is_not_reported(void) {
  TaskRun run = task_run_create("contribute_players_test_spreads.txt");
  task_run_pin(&run, every_table_pinned);
  const char *const players[] = {
      CHOOSER_PLAYER(ALL_TABLES "\"movegens_per_move\": 239999, "),
      CHOOSER_PLAYER(ALL_TABLES "\"movegens_per_move\": 240000, "),
  };
  for (int i = 0; i < 2; i++) {
    int known[2] = {0, 0};
    int unknown[2] = {0, 0};
    char *text = task_run_games_or_die(
        &run, "\"seed\": \"20\", \"autoplay_static_bag\": 2, ", players[i],
        players[i]);
    count_spreads(&run, text, known, unknown);
    free(text);
    assert(known[0] + unknown[0] > 0);
    assert((unknown[0] > 0) == (i == 1));
    assert(known[1] > 0 && unknown[1] == 0);
  }
  task_run_destroy(&run);
}

// Neither the opening-rack nor the leave_generation player has any of these.
static void test_only_games_players_have_these_settings(void) {
  TaskRun run = task_run_create("contribute_players_test_other_jobs.txt");
  task_run_pin(&run, every_table_pinned);
  static const struct {
    const char *key;
    const char *member;
  } settings[] = {
      {"play_chooser", "\"play_chooser\": {\"book\": null}, "},
      {"pat", "\"pat\": \"CSW21\", "},
      {"inference_temperatures",
       "\"inference_temperatures\": \"CSW21_inftemp\", "},
      {"peg_adjust", "\"peg_adjust\": \"CSW21_pegadjust\", "},
      {"inference_steer", "\"inference_steer\": {\"enabled\": false}, "},
      {NULL, ""},
  };
  const int num_settings = (int)(sizeof(settings) / sizeof(settings[0]));
  const char *const job_types[] = {"opening_rack", "leave_generation"};
  for (int job_type_idx = 0; job_type_idx < 2; job_type_idx++) {
    for (int setting_idx = 0; setting_idx < num_settings; setting_idx++) {
      const char *key = settings[setting_idx].key;
      // Without any of them an opening rack is accepted. A leave task would go
      // on to fetch its leaves.
      if (key == NULL && job_type_idx == 1) {
        continue;
      }
      char *text = get_formatted_string(
          "{\"variant\": \"classic\", \"letter_distribution\": \"english\", "
          "\"board_layout\": \"standard15\", \"seed\": \"7\", "
          "\"bingo_bonus\": 50, \"sim_cutoff\": 0.005, "
          "\"racks\": [\"AEINRST\"], \"forced_racks\": [\"AEINRST\"], "
          "\"num_games\": 1, \"previous_artifact_key\": \"none\", "
          "\"previous_artifact_sha256\": \"none\", \"player\": {%s%s}",
          settings[setting_idx].member, &STATIC_PLAYER("")[1]);
      const JsonValue *request = json_parse(text, run.error_stack);
      free(text);
      assert(error_stack_is_empty(run.error_stack));
      char *result = NULL;
      uint64_t movegens = 0;
      assert(config_contribute_execute(run.config, job_types[job_type_idx],
                                       request, 1, run.state, &result,
                                       &movegens, run.error_stack));
      json_destroy(request);
      char *message = error_stack_get_string_and_reset(run.error_stack);
      if (key == NULL) {
        assert(result);
      } else {
        // Refused for that setting, and not for what else the task lacks.
        char *refusal = get_formatted_string("player with a %s", key);
        assert(!result);
        assert(has_substring(message, refusal));
        free(refusal);
      }
      free(message);
      free(result);
    }
  }
  task_run_destroy(&run);
}

// A player plays with the tables it names, and with no other: not one that
// another player names or an earlier task loaded, and not the one this build
// chooses for its lexicon by itself. Each comes from the claim.
static void test_a_player_has_the_tables_it_names(void) {
  TaskRun run = task_run_create("contribute_players_test_tables.txt");
  const players_data_t types[] = {PLAYERS_DATA_TYPE_PAT,
                                  PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES,
                                  PLAYERS_DATA_TYPE_PEG_ADJUST};
  const char *const names[] = {"CSW21", "CSW21_inftemp", "CSW21_pegadjust"};

  task_run_pin(&run, "");
  char *without_before =
      task_run_games_or_die(&run, "", STATIC_PLAYER(""), STATIC_PLAYER(""));
  for (int type_idx = 0; type_idx < 3; type_idx++) {
    assert(!task_run_table(&run, types[type_idx], 0));
    assert(!task_run_table(&run, types[type_idx], 1));
  }

  // One player's only, then both players', then the other's.
  task_run_pin(&run, every_table_pinned);
  const bool named[][2] = {{true, false}, {true, true}, {false, true}};
  char *with_pat[3];
  for (int case_idx = 0; case_idx < 3; case_idx++) {
    with_pat[case_idx] = task_run_games_or_die(
        &run, "",
        named[case_idx][0] ? STATIC_PLAYER(ALL_TABLES) : STATIC_PLAYER(""),
        named[case_idx][1] ? STATIC_PLAYER(ALL_TABLES) : STATIC_PLAYER(""));
    for (int type_idx = 0; type_idx < 3; type_idx++) {
      for (int player_index = 0; player_index < 2; player_index++) {
        assert(names_match(task_run_table(&run, types[type_idx], player_index),
                           named[case_idx][player_index] ? names[type_idx]
                                                         : NULL));
      }
    }
    // PAT weights change how a static player plays.
    assert(!strings_equal(with_pat[case_idx], without_before));
  }

  // A fresh config plays the same with them, and this one the same without.
  TaskRun fresh = task_run_create("contribute_players_test_fresh.txt");
  task_run_pin(&fresh, every_table_pinned);
  char *fresh_with_pat = task_run_games_or_die(&fresh, "", STATIC_PLAYER(""),
                                               STATIC_PLAYER(ALL_TABLES));
  assert_strings_equal(fresh_with_pat, with_pat[2]);
  free(fresh_with_pat);
  task_run_destroy(&fresh);
  char *without_after =
      task_run_games_or_die(&run, "", STATIC_PLAYER(""), STATIC_PLAYER(""));
  assert_strings_equal(without_before, without_after);
  free(without_after);
  free(without_before);
  for (int case_idx = 0; case_idx < 3; case_idx++) {
    free(with_pat[case_idx]);
  }

  // A name that is no name, or that the claim does not pin. PAT weights need
  // the distribution's win% table pinned as well.
  assert(!task_run_games(&run, "", STATIC_PLAYER("\"pat\": \"../CSW21\", "),
                         STATIC_PLAYER("")));
  assert(!task_run_games(&run, "", STATIC_PLAYER(""),
                         STATIC_PLAYER("\"peg_adjust\": 3, ")));
  assert(!task_run_games(&run, "",
                         STATIC_PLAYER("\"pat\": \"CSW21_super21\", "),
                         STATIC_PLAYER("")));
  task_run_pin(&run, PIN("pat", "CSW21"));
  assert(!task_run_games(&run, "", STATIC_PLAYER("\"pat\": \"CSW21\", "),
                         STATIC_PLAYER("")));
  // And the run goes on without the tables of the tasks it refused.
  free(task_run_games_or_die(&run, "", STATIC_PLAYER(""), STATIC_PLAYER("")));
  for (int type_idx = 0; type_idx < 3; type_idx++) {
    assert(!task_run_table(&run, types[type_idx], 0));
  }
  task_run_destroy(&run);
}

// A simulating player's inferences are steered when it says so, by its own
// settings, and otherwise not, though this build steers by default wherever
// there are temperatures.
static void test_a_player_states_its_steering(void) {
  TaskRun run = task_run_create("contribute_players_test_steering.txt");
  task_run_pin(&run, every_table_pinned);
  char *steered = task_run_games_or_die(
      &run, "", SIMMING_PLAYER(ALL_TABLES STEERED), SIMMING_PLAYER(ALL_TABLES));
  assert(config_get_player_inference_steer_racks(run.config, 0) == 8);
  assert(config_get_player_inference_steer_racks(run.config, 1) == 0);
  char *unsteered = task_run_games_or_die(
      &run, "",
      SIMMING_PLAYER(ALL_TABLES "\"inference_steer\": {\"enabled\": false}, "),
      SIMMING_PLAYER(ALL_TABLES));
  assert(config_get_player_inference_steer_racks(run.config, 0) == 0);
  // It reaches the inferences: the leaves' shares differ.
  assert(!strings_equal(steered, unsteered));
  free(steered);
  free(unsteered);

  const char *const refused[] = {
      SIMMING_PLAYER(ALL_TABLES "\"inference_steer\": true, "),
      SIMMING_PLAYER(ALL_TABLES "\"inference_steer\": {}, "),
      SIMMING_PLAYER(ALL_TABLES "\"inference_steer\": {\"enabled\": true}, "),
      SIMMING_PLAYER(ALL_TABLES
                     "\"inference_steer\": {\"enabled\": true, \"racks\": 7, "
                     "\"rollouts\": 1, \"max_bag\": 20}, "),
      SIMMING_PLAYER(
          ALL_TABLES
          "\"inference_steer\": {\"enabled\": true, \"racks\": 4001, "
          "\"rollouts\": 1, \"max_bag\": 20}, "),
      SIMMING_PLAYER(ALL_TABLES
                     "\"inference_steer\": {\"enabled\": true, \"racks\": 8, "
                     "\"rollouts\": 10001, \"max_bag\": 20}, "),
      SIMMING_PLAYER(ALL_TABLES
                     "\"inference_steer\": {\"enabled\": true, \"racks\": 8, "
                     "\"rollouts\": 1, \"max_bag\": 0}, "),
      SIMMING_PLAYER(ALL_TABLES
                     "\"inference_steer\": {\"enabled\": true, \"racks\": 8, "
                     "\"rollouts\": 1, \"max_bag\": 20, \"plies\": 2}, "),
      // Nothing to steer.
      SIMMING_PLAYER(STEERED),
      SIMMING_PLAYER(ALL_TABLES STEERED "\"use_inference\": false, "),
      STATIC_PLAYER(ALL_TABLES STEERED),
  };
  for (size_t case_idx = 0; case_idx < sizeof(refused) / sizeof(refused[0]);
       case_idx++) {
    if (task_run_games(&run, "", STATIC_PLAYER(""), refused[case_idx])) {
      log_fatal("accepted: %s", refused[case_idx]);
    }
  }
  task_run_destroy(&run);
}

// A simulating player with every table plays through contribute as the same
// settings do from the command line, steered and not. Carry-over and the
// census, which no player states, are off.
static void test_a_simulating_player_plays_as_the_command_line_does(void) {
  TaskRun run = task_run_create("contribute_players_test_simmer.txt");
  task_run_pin(&run, every_table_pinned);
  static const char *const options =
      "-numplays 3 -uspread 0.5 -plies 2 -iterations 20 -scondition 99 "
      "-minplayiterations 5 -tlim 0 -sinfer true -sfinish false "
      "-scensus false -icarry false -eplies1 0 -eplies2 0 %s";
  for (int steered = 0; steered < 2; steered++) {
    const char *player = steered ? SIMMING_PLAYER(ALL_TABLES STEERED)
                                 : SIMMING_PLAYER(ALL_TABLES);
    char *result = task_run_games_or_die(&run, "", player, player);
    char *cli_options = get_formatted_string(
        options, steered ? "-isteer true -isteerracks 8 -isteerrollouts 1 "
                           "-isteerbag 1000"
                         : "-isteer false");
    char *cli_result = play_from_the_command_line(cli_options);
    assert_strings_equal(result, cli_result);
    assert(has_substring(result, "\"" CONTRIBUTE_KEY_SHARE "\""));
    free(cli_result);
    free(cli_options);
    free(result);
  }
  task_run_destroy(&run);
}

// The position of a one-game result at a turn.
static const JsonValue *get_turn(const JsonValue *result, int turn_number) {
  const JsonValue *positions = json_object_get(result, "positions");
  assert(json_array_length(positions) > turn_number);
  return json_array_get(positions, turn_number);
}

// After an exchange a position lists each leave the opponent may have kept
// once, with the value of those tiles, not of the rack it came from. The first
// play of either game here exchanges four, so what was kept is three tiles.
static void test_an_exchanges_leaves_are_each_listed_once(void) {
  TaskRun run = task_run_create("contribute_players_test_exchange.txt");
  task_run_pin(&run, every_table_pinned);
  const char *const players[] = {SIMMING_PLAYER(""),
                                 SIMMING_PLAYER(ALL_TABLES)};
  for (int weighted = 0; weighted < 2; weighted++) {
    char *text = task_run_games_or_die(&run, "\"seed\": \"1\", ",
                                       players[weighted], players[weighted]);
    const JsonValue *result = json_parse(text, run.error_stack);
    free(text);
    const JsonValue *position = get_turn(result, 1);
    const char *previous_move =
        json_get_string_or_null(position, CONTRIBUTE_KEY_PREVIOUS_MOVE);
    assert(has_substring(previous_move, "(exch "));
    assert(string_length(previous_move) == string_length("(exch ABCD)"));
    const JsonValue *inference =
        json_object_get(position, CONTRIBUTE_KEY_INFERENCE);
    const JsonValue *leaves = json_object_get(inference, CONTRIBUTE_KEY_LEAVES);
    const int listed = json_array_length(leaves);
    assert(listed == AUTOPLAY_CAPTURED_INFERENCE_LEAVES);
    const int64_t num_leaves =
        json_get_int(inference, CONTRIBUTE_KEY_NUM_LEAVES, run.error_stack);
    // Fewer than the ways to keep three of the 27 tiles, repeats and all.
    assert(num_leaves > listed && num_leaves < 27 * 28 * 29 / 6);
    int64_t draws = 0;
    double share = 0.0;
    for (int leave_idx = 0; leave_idx < listed; leave_idx++) {
      const JsonValue *leave = json_array_get(leaves, leave_idx);
      const char *tiles = json_get_string_or_null(leave, CONTRIBUTE_KEY_LEAVE);
      assert(string_length(tiles) == 3);
      for (int other_idx = 0; other_idx < leave_idx; other_idx++) {
        assert(!strings_equal(
            tiles, json_get_string_or_null(json_array_get(leaves, other_idx),
                                           CONTRIBUTE_KEY_LEAVE)));
      }
      assert(json_get_double(leave, CONTRIBUTE_KEY_EQUITY, run.error_stack) !=
             0.0);
      draws += json_get_int(leave, CONTRIBUTE_KEY_DRAWS, run.error_stack);
      if (weighted) {
        share += json_get_double(leave, CONTRIBUTE_KEY_SHARE, run.error_stack);
      } else {
        assert(!json_object_get(leave, CONTRIBUTE_KEY_SHARE));
      }
    }
    const int64_t total_draws =
        json_get_int(inference, CONTRIBUTE_KEY_TOTAL_DRAWS, run.error_stack);
    assert(draws < total_draws);
    assert(!weighted || (share > 0.0 && share < 1.0));
    assert(error_stack_is_empty(run.error_stack));
    json_destroy(result);
  }
  task_run_destroy(&run);
}

// A simulating player whose budget its inference spends has nothing left to
// simulate with and plays its static move. What the inference had got to is not
// reported as what the opponent kept. One that finished still is: with most of
// the tiles unseen it generates no moves, so no budget is too small for it.
static void test_an_inference_cut_short_is_not_reported(void) {
  TaskRun run = task_run_create("contribute_players_test_cut_short.txt");
  task_run_pin(&run, every_table_pinned);
  const char *const players[] = {SIMMING_PLAYER(""),
                                 SIMMING_PLAYER("\"movegens_per_move\": 20, ")};
  for (int cut_short = 0; cut_short < 2; cut_short++) {
    char *text =
        task_run_games_or_die(&run, "", players[cut_short], players[cut_short]);
    const JsonValue *result = json_parse(text, run.error_stack);
    free(text);
    assert(json_object_get(get_turn(result, 1), CONTRIBUTE_KEY_INFERENCE));
    const JsonValue *position = get_turn(result, 3);
    assert(json_object_get(position, CONTRIBUTE_KEY_PREVIOUS_MOVE));
    assert((json_object_get(position, CONTRIBUTE_KEY_INFERENCE) == NULL) ==
           (cut_short == 1));
    json_destroy(result);
  }
  task_run_destroy(&run);
}

// A PlayChooser player names a book it plays from if the contributor has it.
// This one does not: the games are those of a player without a book.
static void test_play_chooser_goes_on_without_its_book(void) {
  TaskRun run = task_run_create("contribute_players_test_book.txt");
  task_run_pin(&run, every_table_pinned);
  const char *with_book =
      QUICK_CHOOSER_PLAYER("\"play_chooser\": {\"book\": \"NO_SUCH_BOOK\"}, ");
  char *without = task_run_games_or_die(&run, "", QUICK_CHOOSER_PLAYER(""),
                                        QUICK_CHOOSER_PLAYER(""));
  assert(config_get_play_chooser_settings(run.config, 0)
             ->values[PLAY_CHOOSER_SETTING_PC_BOOK] ==
         PLAY_CHOOSER_SWITCH_FALSE);
  char *missing = task_run_games_or_die(&run, "", with_book, with_book);
  assert(!config_get_opening_book_name(run.config));
  assert_strings_equal(without, missing);
  free(without);
  free(missing);
  // MAGPIE plays one book.
  assert(
      !task_run_games(&run, "", with_book,
                      QUICK_CHOOSER_PLAYER(
                          "\"play_chooser\": {\"book\": \"ANOTHER_BOOK\"}, ")));
  task_run_destroy(&run);
}

// A PlayChooser in the middle of a search stops with its task, and does not
// play on to the end of its budget. On one thread a move of this budget takes
// many times the limit.
static void test_a_play_chooser_task_stops_at_its_time_limit(void) {
  TaskRun run = task_run_create("contribute_players_test_stop.txt");
  task_run_pin(&run, every_table_pinned);
  const char *slow =
      CHOOSER_PLAYER(ALL_TABLES "\"movegens_per_move\": 600000, ");
  ThreadControl *thread_control = config_get_thread_control(run.config);
  Timer timer;
  ctimer_start(&timer);
  ContributeDeadline *deadline = contribute_deadline_start(thread_control, 1.5);
  free(task_run_games(&run, "\"num_games\": 1000, ", slow, slow));
  const double elapsed = ctimer_elapsed_seconds(&timer);
  assert(contribute_deadline_finish(deadline));
  printf(
      "a PlayChooser task stopped at its 1.5 s limit returned after %.2f s\n",
      elapsed);
  assert(elapsed >= 1.5 && elapsed < 10.0);
  assert(thread_control_get_status(thread_control) ==
         THREAD_CONTROL_STATUS_STARTED);
  // The next task plays its game with the searches it asks for.
  char *result = task_run_games_or_die(&run, "", QUICK_CHOOSER_PLAYER(""),
                                       QUICK_CHOOSER_PLAYER(""));
  assert(has_substring(result, CONTRIBUTE_ANALYSIS_SIM));
  free(result);
  task_run_destroy(&run);
}

void test_contribute_players(void) {
  test_a_play_chooser_player_is_validated();
  test_a_play_chooser_player_may_value_spread_alone();
  test_a_spread_no_solve_found_is_not_reported();
  test_only_games_players_have_these_settings();
  test_a_player_has_the_tables_it_names();
  test_a_player_states_its_steering();
  test_a_simulating_player_plays_as_the_command_line_does();
  test_an_exchanges_leaves_are_each_listed_once();
  test_an_inference_cut_short_is_not_reported();
  test_play_chooser_goes_on_without_its_book();
  test_play_chooser_plays_as_the_command_line_does();
  test_a_play_chooser_task_stops_at_its_time_limit();
}
