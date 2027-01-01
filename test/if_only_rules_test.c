#include "if_only_rules_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/bonus_square.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/if_only_board.h"
#include "../src/ent/kwg.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/gcg.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/play_chooser.h"
#include "../src/str/move_string.h"
#include "../src/str/rack_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef MAGPIE_BIG

// The rules of If Only and Lonify, tested from the outside in two ways.
//
// - The cases of test/if_only_cases.txt, which were worked out from the rules
//   by hand. Its first comment has the format.
// - Random games. A second, plain implementation of the rules, on boards and
//   racks of characters, judges random turns, legal and illegal, and MAGPIE
//   must agree with it on each: whether it is refused and why, its score, and
//   the position after it. The games are then written as GCGs, and played with
//   commands, and must have the same positions again.

#define RULES_CASES_FILENAME "test/if_only_cases.txt"
#define RULES_SETTINGS                                                         \
  "set -s1 score -s2 score -r1 all -r2 all -numplays 1 -threads 1 "

enum {
  // The cases are on a board of this size.
  RULES_CASES_BOARD_DIM = 15,
  RULES_NUM_POSITION_CASES = 125,
  RULES_NUM_GCG_CASES = 5,
  RULES_NUM_COMMAND_CASES = 19,
  RULES_NUM_LETTERS = 27,

  RULES_PLAYS = 200,
  RULES_MAX_TURNS = 70,
  RULES_NUM_UNPLAYED_TURNS = 3,
  RULES_MAX_SUFFIX = 32,
  RULES_SEED = 30,
  RULES_CLASSIC_GAMES = 6,
  RULES_IF_ONLY_GAMES = 16,
  RULES_TWO_LEXICON_GAMES = 6,
  RULES_LONIFY_GAMES = 4,
  RULES_LONIFY_WMP_GAMES = 16,
};

// ---------------------------------------------------------------------------
// The cases
// ---------------------------------------------------------------------------

static int num_failures = 0;

static void check_strings(const char *name, const char *what,
                          const char *expected, const char *actual) {
  if (!strings_equal(expected, actual)) {
    num_failures++;
    printf("%s: %s\n  expected: %s\n  actual:   %s\n", name, what, expected,
           actual);
  }
}

static void check_ints(const char *name, const char *what, int expected,
                       int actual) {
  if (expected != actual) {
    num_failures++;
    printf("%s: %s: expected %d, got %d\n", name, what, expected, actual);
  }
}

static int parse_int(const char *text) {
  ErrorStack *error_stack = error_stack_create();
  const int value = string_to_int(text, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return value;
}

static const struct {
  const char *kind;
  error_code_t status;
  // Another that fits it, or the same.
  error_code_t other_status;
} rules_kinds[] = {
    {"FLIP_UNDER_50", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_SCORE_TOO_LOW,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_SCORE_TOO_LOW},
    {"TILES_NOT_IN_RACK", ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK,
     ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK},
    {"SUFFIX_MISSING", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
    {"SUFFIX_COUNT", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
    {"SUFFIX_MALFORMED", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
    {"TOO_MANY_FLIPS", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
    {"BOARD_MISMATCH", ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_BOARD_MISMATCH,
     ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_BOARD_MISMATCH},
    {"NOT_IF_ONLY", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_NOT_ALLOWED,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_NOT_ALLOWED},
    {"SWAP_TILE_NOT_IN_RACK", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
    {"SWAP_NOT_FAKE_BLANK", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
    {"SWAP_SQUARE_MALFORMED", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
    {"MISSING_MOVE", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
    {"ONE_SWAP_ONLY", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
    {"DISCONNECTED", ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_DISCONNECTED,
     ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_DISCONNECTED},
    {"PHONY_WORD", ERROR_STATUS_MOVE_VALIDATION_PHONY_WORD_FORMED,
     ERROR_STATUS_MOVE_VALIDATION_PHONY_WORD_FORMED},
    {"EXCHANGE_NOT_ALLOWED",
     ERROR_STATUS_MOVE_VALIDATION_EXCHANGE_INSUFFICIENT_TILES,
     ERROR_STATUS_MOVE_VALIDATION_EXCHANGE_INSUFFICIENT_TILES},
    {"CGP_TAIL", ERROR_STATUS_CGP_PARSE_IF_ONLY_BLANKS,
     ERROR_STATUS_CGP_PARSE_INVALID_NUMBER_OF_BOARD_ROWS},
    {"NOT_IN_BAG", ERROR_STATUS_CGP_PARSE_BOARD_LETTERS_NOT_IN_BAG,
     ERROR_STATUS_CGP_PARSE_RACK_LETTERS_NOT_IN_BAG},
};

static void check_kind(const char *name, const char *kind,
                       error_code_t status) {
  for (size_t idx = 0; idx < sizeof(rules_kinds) / sizeof(rules_kinds[0]);
       idx++) {
    if (strings_equal(rules_kinds[idx].kind, kind)) {
      if (status != rules_kinds[idx].status &&
          status != rules_kinds[idx].other_status) {
        check_ints(name, kind, (int)rules_kinds[idx].status, (int)status);
      }
      return;
    }
  }
  log_fatal("%s: unknown kind %s", name, kind);
}

typedef struct RulesCase {
  char name[128];
  Config *config;
  bool phonies_allowed;
  char *cgp;
  Game *game;
  // From before the last move, which it does not own.
  Game *game_before_move;
  ValidatedMoves *vms;
  char *error_move;
} RulesCase;

static const char *rules_get_word_graph_lexicon(const char *variant) {
  return strings_equal(variant, "lonify") ? "CSW21_alpha" : "CSW21";
}

static Config *rules_create_config(const char *variant, bool use_wmp) {
  char *settings = get_formatted_string(
      RULES_SETTINGS "-lex %s -wmp %s -var %s",
      use_wmp ? "CSW21" : rules_get_word_graph_lexicon(variant),
      use_wmp ? "true" : "false", variant);
  Config *config = config_create_or_die(settings);
  free(settings);
  return config;
}

static error_code_t load_cgp_for_status(Game *game, const char *cgp) {
  ErrorStack *error_stack = error_stack_create();
  game_load_cgp(game, cgp, error_stack);
  const error_code_t status = error_stack_top(error_stack);
  error_stack_destroy(error_stack);
  return status;
}

static ValidatedMoves *validate(const Game *game, const char *move_string,
                                bool allow_phonies, error_code_t *status) {
  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms =
      validated_moves_create(game, game_get_player_on_turn_index(game),
                             move_string, allow_phonies, true, error_stack);
  *status = error_stack_top(error_stack);
  error_stack_destroy(error_stack);
  return vms;
}

static char *get_rack_string(const LetterDistribution *ld, const Rack *rack) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_rack(sb, rack, ld, false);
  return string_builder_dump_and_destroy(sb, NULL);
}

static char *get_board_part(const char *cgp) {
  return cut_off_after_first_char(cgp, ' ');
}

static void check_position(const char *name, const char *what,
                           const char *expected, const Game *game) {
  char *cgp = game_get_cgp(game, false);
  check_strings(name, what, expected, cgp);
  free(cgp);
}

static void case_start_game(RulesCase *rules_case) {
  if (rules_case->game != NULL) {
    return;
  }
  rules_case->game = config_game_create(rules_case->config);
  check_ints(rules_case->name, "status of the cgp", ERROR_STATUS_SUCCESS,
             (int)load_cgp_for_status(rules_case->game, rules_case->cgp));
}

// The value of a line that starts with the word, or NULL.
static const char *get_value(const char *line, const char *word) {
  while (*line == ' ') {
    line++;
  }
  const size_t length = string_length(word);
  if (strncmp(line, word, length) != 0) {
    return NULL;
  }
  if (line[length] == '\0') {
    return line + length;
  }
  return line[length] == ' ' ? line + length + 1 : NULL;
}

static bool case_make_move(RulesCase *rules_case, const char *move_string) {
  case_start_game(rules_case);
  validated_moves_destroy(rules_case->vms);
  error_code_t status;
  rules_case->vms = validate(rules_case->game, move_string,
                             rules_case->phonies_allowed, &status);
  check_ints(rules_case->name, move_string, ERROR_STATUS_SUCCESS, (int)status);
  if (status != ERROR_STATUS_SUCCESS) {
    return false;
  }
  const Move *move = validated_moves_get_move(rules_case->vms, 0);
  game_destroy(rules_case->game_before_move);
  rules_case->game_before_move = game_duplicate(rules_case->game);

  // Undoing it gives back the position, with tiles drawn or not.
  char *before = game_get_cgp(rules_case->game, false);
  Game *unplayed = game_duplicate(rules_case->game);
  game_set_backup_mode(unplayed, BACKUP_MODE_SIMULATION);
  play_move(move, unplayed, NULL);
  game_unplay_last_move(unplayed);
  check_position(rules_case->name, "undone", before, unplayed);
  play_move_without_drawing_tiles(move, unplayed);
  game_unplay_last_move(unplayed);
  check_position(rules_case->name, "undone without drawing", before, unplayed);
  game_destroy(unplayed);
  free(before);

  game_set_backup_mode(rules_case->game, BACKUP_MODE_GCG);
  play_move_without_drawing_tiles(move, rules_case->game);
  game_set_backup_mode(rules_case->game, BACKUP_MODE_OFF);
  return true;
}

static void case_check_leave(const RulesCase *rules_case,
                             const char *expected) {
  Rack leave;
  get_leave_for_move(validated_moves_get_move(rules_case->vms, 0),
                     rules_case->game_before_move, &leave);
  char *leave_string =
      get_rack_string(game_get_ld(rules_case->game_before_move), &leave);
  check_strings(rules_case->name, "leave",
                strings_equal(expected, "-") ? "" : expected, leave_string);
  free(leave_string);
}

static void case_check_final(const RulesCase *rules_case,
                             const char *expected) {
  Game *game = game_duplicate(rules_case->game_before_move);
  play_move(validated_moves_get_move(rules_case->vms, 0), game, NULL);
  char *scores = get_formatted_string(
      "%d/%d", equity_to_int(player_get_score(game_get_player(game, 0))),
      equity_to_int(player_get_score(game_get_player(game, 1))));
  check_strings(rules_case->name, "final", expected, scores);
  check_ints(rules_case->name, "game over", 1, game_over(game) ? 1 : 0);
  free(scores);
  game_destroy(game);
}

static void case_check_error(RulesCase *rules_case, const char *kind) {
  case_start_game(rules_case);
  char *before = game_get_cgp(rules_case->game, false);
  error_code_t status;
  validated_moves_destroy(validate(rules_case->game, rules_case->error_move,
                                   rules_case->phonies_allowed, &status));
  check_kind(rules_case->name, kind, status);
  check_position(rules_case->name, "after an error", before, rules_case->game);
  free(before);
}

static void case_check_writes(const RulesCase *rules_case,
                              const char *expected) {
  check_position(rules_case->name, "writes", expected, rules_case->game);
  char short_cgp[1024];
  game_get_cgp_string(rules_case->game, false, short_cgp, sizeof(short_cgp));
  check_strings(rules_case->name, "writes short", expected, short_cgp);
}

static bool line_has(const char *line, const char *word, const char **value) {
  *value = get_value(line, word);
  return *value != NULL;
}

// Runs a line of a position case. Returns false if the case can't go on.
static bool run_case_line(RulesCase *rules_case, const char *line) {
  const char *value = NULL;
  if (get_value(line, "rule") != NULL || get_value(line, "#") != NULL) {
    return true;
  }
  if (line_has(line, "variant", &value)) {
    rules_case->config = rules_create_config(value, false);
  } else if (line_has(line, "bingo_bonus", &value)) {
    char *command = get_formatted_string("set -bb %s", value);
    load_and_exec_config_or_die(rules_case->config, command);
    free(command);
  } else if (line_has(line, "phonies", &value)) {
    assert(strings_equal(value, "allowed"));
    rules_case->phonies_allowed = true;
  } else if (line_has(line, "cgp", &value)) {
    rules_case->cgp = string_duplicate(value);
  } else if (line_has(line, "load error", &value)) {
    Game *game = config_game_create(rules_case->config);
    check_kind(rules_case->name, value,
               load_cgp_for_status(game, rules_case->cgp));
    game_destroy(game);
  } else if (get_value(line, "load ok") != NULL) {
    case_start_game(rules_case);
  } else if (line_has(line, "writes", &value)) {
    case_check_writes(rules_case, value);
  } else if (line_has(line, "move", &value)) {
    return case_make_move(rules_case, value);
  } else if (line_has(line, "score", &value)) {
    check_ints(rules_case->name, "score", parse_int(value),
               equity_to_int(move_get_score(
                   validated_moves_get_move(rules_case->vms, 0))));
  } else if (line_has(line, "leave", &value)) {
    case_check_leave(rules_case, value);
  } else if (line_has(line, "phony", &value)) {
    check_strings(rules_case->name, "phony", value,
                  validated_moves_is_phony(rules_case->vms, 0) ? "yes" : "no");
  } else if (line_has(line, "after", &value)) {
    check_position(rules_case->name, "after", value, rules_case->game);
  } else if (line_has(line, "board", &value)) {
    char *cgp = game_get_cgp(rules_case->game, false);
    char *board = get_board_part(cgp);
    check_strings(rules_case->name, "board", value, board);
    free(board);
    free(cgp);
  } else if (line_has(line, "scoreless", &value)) {
    check_ints(rules_case->name, "scoreless", parse_int(value),
               game_get_consecutive_scoreless_turns(rules_case->game));
  } else if (line_has(line, "turn", &value)) {
    check_ints(rules_case->name, "turn", parse_int(value),
               game_get_player_on_turn_index(rules_case->game) + 1);
  } else if (get_value(line, "challenge") != NULL) {
    play_chooser_challenge_off(rules_case->game,
                               validated_moves_get_move(rules_case->vms, 0));
  } else if (line_has(line, "final", &value)) {
    case_check_final(rules_case, value);
  } else if (line_has(line, "error", &value)) {
    free(rules_case->error_move);
    rules_case->error_move = string_duplicate(value);
  } else if (line_has(line, "kind", &value)) {
    case_check_error(rules_case, value);
  } else {
    log_fatal("%s: unknown line: %s", rules_case->name, line);
  }
  return true;
}

static void run_position_case(const StringSplitter *lines, int first_line,
                              const char *name) {
  RulesCase rules_case = {0};
  (void)snprintf(rules_case.name, sizeof(rules_case.name), "%s", name);
  for (int line_idx = first_line;; line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    if (strings_equal(line, "end") || !run_case_line(&rules_case, line)) {
      break;
    }
  }
  free(rules_case.error_move);
  free(rules_case.cgp);
  validated_moves_destroy(rules_case.vms);
  game_destroy(rules_case.game_before_move);
  game_destroy(rules_case.game);
  config_destroy(rules_case.config);
}

static char *get_history_gcg(const Config *config) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_gcg(sb, config_get_ld(config),
                         config_get_game_history(config), false);
  return string_builder_dump_and_destroy(sb, NULL);
}

// The lines of a GCG that are events. With no names, they are cut off up to the
// colon. The caller frees it.
static char *get_event_lines(const char *gcg, bool with_names) {
  StringSplitter *lines = split_string_by_newline(gcg, true);
  StringBuilder *sb = string_builder_create();
  for (int idx = 0; idx < string_splitter_get_number_of_items(lines); idx++) {
    const char *line = string_splitter_get_item(lines, idx);
    if (line[0] == '>') {
      string_builder_add_formatted_string(
          sb, "%s\n", with_names ? line : strchr(line, ':'));
    }
  }
  string_splitter_destroy(lines);
  return string_builder_dump_and_destroy(sb, NULL);
}

static void run_gcg_case(const StringSplitter *lines, int first_line,
                         const char *name) {
  StringBuilder *sb = string_builder_create();
  int line_idx = first_line + 1;
  for (;; line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    if (strings_equal(line, "end")) {
      break;
    }
    string_builder_add_formatted_string(sb, "%s\n", line);
  }
  const char *board_after =
      get_value(string_splitter_get_item(lines, line_idx + 1), "board_after");
  Config *config = rules_create_config("classic", false);
  const error_code_t status = test_parse_gcg_string(
      string_builder_peek(sb), config, config_get_game_history(config));
  check_ints(name, "status of the gcg", ERROR_STATUS_SUCCESS, (int)status);
  if (status == ERROR_STATUS_SUCCESS) {
    char *gcg = get_history_gcg(config);
    char *expected = get_event_lines(string_builder_peek(sb), true);
    char *actual = get_event_lines(gcg, true);
    check_strings(name, "events", expected, actual);
    free(actual);
    free(expected);
    free(gcg);
    load_and_exec_config_or_die(config, "goto end");
    char *cgp = game_get_cgp(config_get_game(config), false);
    char *board = get_board_part(cgp);
    check_strings(name, "board", board_after, board);
    free(board);
    free(cgp);
  }
  config_destroy(config);
  string_builder_destroy(sb);
}

// What the last command of each command case gives, which the file says in
// words. The position is after it, or unchanged by an error, and its racks are
// the tiles that the game record knows.
static const struct {
  const char *name;
  const char *position;
  error_code_t status;
  int player_on_turn;
} rules_commands[] = {
    {"cli-swap-and-play",
     "15/15/15/15/15/4F10/4E10/3RETAINS5/4D10/4B10/4A10/4C10/4k10/15/15/Q "
     "/ 80/64 0",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-swap-and-pass",
     "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 Q/ 0/64 1",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-swap-and-exchange",
     "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 / 0/64 1",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-swap-exchange-and-rack",
     "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 / 0/64 1",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-flip",
     "15/15/15/15/15/15/15/3RETAiNS5/15/15/15/15/15/15/15/Q / 64/0 0",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-short-flip-then-challenge",
     "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q ABEF/ 0/64 1",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-swap-phony-then-challenge",
     "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 ABCDEFQ/ 0/64 1",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-two-flips",
     "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AEIJNQT/ 0/0 0",
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS, 0},
    {"cli-sixth-scoreless",
     "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 / 76/153 6",
     ERROR_STATUS_SUCCESS, 0},
    {"cli-end-after-swap-and-phony-off",
     "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 / 76/89 6",
     ERROR_STATUS_SUCCESS, 0},
    {"cli-swap-and-phony-off-sixth",
     "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 ABEFQ/ 76/153 6",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-short-flip-off-sixth",
     "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q ABEF/ 85/153 6",
     ERROR_STATUS_SUCCESS, 1},
    {"cli-phony-off-sixth-after-swap",
     "15/15/15/15/15/15/15/3RETAINS5/15/15/15/15/15/15/15 /HOO 76/153 6",
     ERROR_STATUS_SUCCESS, 0},
    {"cli-previous-undoes-swap",
     "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q "
     "ABCDEFS/GHILOOU 0/64 0",
     ERROR_STATUS_SUCCESS, 0},
    {"cli-swap-alone",
     "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q "
     "ABCDEFS/GHILOOU 0/64 0",
     ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP, 0},
    {"cli-swap-ex-without-tiles",
     "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q "
     "ABCDEFS/GHILOOU 0/64 0",
     ERROR_STATUS_MOVE_VALIDATION_MISSING_FIELDS, 0},
    {"cli-swap-pass-extra",
     "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q "
     "ABCDEFS/GHILOOU 0/64 0",
     ERROR_STATUS_MOVE_VALIDATION_EXCESS_PASS_FIELDS, 0},
    {"cli-swap-play-extra",
     "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q "
     "ABCDEFS/GHILOOU 0/64 0",
     ERROR_STATUS_COMMIT_EXTRANEOUS_ARG, 0},
    {"cli-swap-last",
     "15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q "
     "ABCDEFS/GHILOOU 0/64 0",
     ERROR_STATUS_COMMIT_EXTRANEOUS_ARG, 0},
};

static void run_command_case(const StringSplitter *lines, int first_line,
                             const char *name) {
  Config *config = rules_create_config("ifonly", false);
  error_code_t status = ERROR_STATUS_SUCCESS;
  for (int line_idx = first_line;; line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    if (strings_equal(line, "end")) {
      break;
    }
    const char *command = get_value(line, "run");
    if (command != NULL) {
      // Only the last command of a case can fail.
      check_ints(name, "status before the last command", ERROR_STATUS_SUCCESS,
                 (int)status);
      status = get_config_exec_status(config, command);
    }
  }
  bool found = false;
  for (size_t idx = 0; idx < sizeof(rules_commands) / sizeof(rules_commands[0]);
       idx++) {
    if (strings_equal(name, rules_commands[idx].name)) {
      found = true;
      check_ints(name, "status", (int)rules_commands[idx].status, (int)status);
      check_position(name, "position", rules_commands[idx].position,
                     config_get_game(config));
      check_ints(name, "player on turn", rules_commands[idx].player_on_turn,
                 game_get_player_on_turn_index(config_get_game(config)));
    }
  }
  if (!found) {
    log_fatal("no expectation for command case %s", name);
  }
  config_destroy(config);
}

static void test_rules_cases(void) {
  char *text = get_string_from_file_or_die(RULES_CASES_FILENAME);
  StringSplitter *lines = split_string_by_newline(text, true);
  int num_position_cases = 0;
  int num_gcg_cases = 0;
  int num_command_cases = 0;
  for (int line_idx = 0; line_idx < string_splitter_get_number_of_items(lines);
       line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    if (has_prefix("case ", line)) {
      num_position_cases++;
      run_position_case(lines, line_idx + 1, line + 5);
    } else if (has_prefix("gcg ", line)) {
      num_gcg_cases++;
      run_gcg_case(lines, line_idx + 1, line + 4);
    } else if (has_prefix("cli ", line)) {
      num_command_cases++;
      run_command_case(lines, line_idx + 1, line + 4);
    }
  }
  string_splitter_destroy(lines);
  free(text);
  if (num_failures > 0) {
    log_fatal("%d checks of the If Only cases failed", num_failures);
  }
  assert(num_position_cases == RULES_NUM_POSITION_CASES);
  assert(num_gcg_cases == RULES_NUM_GCG_CASES);
  assert(num_command_cases == RULES_NUM_COMMAND_CASES);
}

// ---------------------------------------------------------------------------
// The rules, on characters
// ---------------------------------------------------------------------------

// A square's letter is '.' for none, and lowercase for a blank. Its tile is the
// one that is there: the letter, '?' for a real blank, or the tile under a fake
// one. A rack counts '?' first and then A to Z.
typedef struct RulesState {
  char letters[BOARD_DIM][BOARD_DIM];
  char tiles[BOARD_DIM][BOARD_DIM];
  int racks[2][RULES_NUM_LETTERS];
  int scores[2];
  int scoreless_turns;
  int player_on_turn;
  bool is_over;
} RulesState;

typedef enum {
  RULES_TURN_PLACEMENT,
  RULES_TURN_EXCHANGE,
  RULES_TURN_PASS,
} rules_turn_t;

typedef struct RulesTurn {
  bool has_swap;
  int swap_row;
  int swap_col;
  rules_turn_t type;
  int row;
  int col;
  bool is_vertical;
  // As it is typed, with '.' or the letter for a square played through.
  char word[BOARD_DIM * 2];
  bool has_suffix;
  char suffix[RULES_MAX_SUFFIX];
  // The tiles that an exchange throws in.
  char exchanged[RACK_SIZE * 2];
} RulesTurn;

// What can be wrong with a turn. The last two are only so when phonies are not
// allowed.
enum {
  RULES_BAD_SWAP = 1,
  RULES_BAD_START = 2,
  RULES_OUT_OF_BOUNDS = 4,
  RULES_BOARD_MISMATCH = 8,
  RULES_INCOMPLETE = 16,
  RULES_DISCONNECTED = 32,
  RULES_TOO_MANY_TILES = 64,
  RULES_BAD_SUFFIX = 128,
  RULES_NOT_IN_RACK = 256,
  RULES_NO_EXCHANGE = 512,
  RULES_PHONY_WORD = 1024,
  RULES_SHORT_FLIP = 2048,
  RULES_MIN_FLIP_SCORE = 50,
  RULES_MAX_SCORELESS_TURNS = 6,
};

typedef struct RulesVerdict {
  int problems;
  int score;
  // The turn as MAGPIE writes it, without its swap.
  char word_with_dots[BOARD_DIM * 2];
  // The tiles that leave the rack.
  int tiles_used[RULES_NUM_LETTERS];
  // After the turn, with no tiles drawn and nothing added for the end.
  RulesState after;
} RulesVerdict;

typedef struct RulesContext {
  const char *variant;
  const char *lexicon;
  // Or classic, to compare with: it has no flips, swaps or suffixes.
  bool is_if_only;
  const LetterDistribution *ld;
  // Of each player.
  const KWG *kwgs[2];
  int bingo_bonus;
  int letter_values[RULES_NUM_LETTERS];
  int distribution[RULES_NUM_LETTERS];
  int word_multipliers[BOARD_DIM][BOARD_DIM];
  int letter_multipliers[BOARD_DIM][BOARD_DIM];
  XoshiroPRNG *prng;
} RulesContext;

static int tile_to_index(char tile) {
  return tile == '?' ? 0 : toupper((unsigned char)tile) - 'A' + 1;
}

static char index_to_tile(int index) {
  return (char)(index == 0 ? '?' : 'A' + index - 1);
}

static bool is_on_board(int row, int col) {
  return row >= 0 && row < BOARD_DIM && col >= 0 && col < BOARD_DIM;
}

static bool has_letter(const RulesState *state, int row, int col) {
  return is_on_board(row, col) && state->letters[row][col] != '.';
}

static bool has_fake_blank(const RulesState *state, int row, int col) {
  return has_letter(state, row, col) &&
         islower((unsigned char)state->letters[row][col]) &&
         state->tiles[row][col] != '?';
}

static int count_tiles(const int *counts) {
  int total = 0;
  for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
    total += counts[idx];
  }
  return total;
}

static bool is_board_empty(const RulesState *state) {
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (has_letter(state, row, col)) {
        return false;
      }
    }
  }
  return true;
}

// The tiles that are neither on the board nor on a rack.
static void get_bag_counts(const RulesContext *context, const RulesState *state,
                           int *counts) {
  for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
    counts[idx] = context->distribution[idx] - state->racks[0][idx] -
                  state->racks[1][idx];
  }
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (has_letter(state, row, col)) {
        counts[tile_to_index(state->tiles[row][col])]--;
      }
    }
  }
}

static int compare_letters(const void *first, const void *second) {
  return *(const char *)first - *(const char *)second;
}

static bool is_word(const RulesContext *context, int player_index,
                    const char *word) {
  const KWG *kwg = context->kwgs[player_index];
  char letters[BOARD_DIM + 1] = {0};
  const int length = (int)string_length(word);
  for (int idx = 0; idx <= length; idx++) {
    letters[idx] = (char)toupper((unsigned char)word[idx]);
  }
  if (strings_equal(context->variant, "lonify")) {
    qsort(letters, (size_t)length, sizeof(char), compare_letters);
  }
  uint32_t node_index = kwg_get_dawg_root_node_index(kwg);
  for (int idx = 0; idx < length - 1; idx++) {
    node_index = kwg_get_next_node_index(
        kwg, node_index, (MachineLetter)tile_to_index(letters[idx]));
    if (node_index == 0) {
      return false;
    }
  }
  return length > 1 &&
         kwg_in_letter_set(kwg,
                           (MachineLetter)tile_to_index(letters[length - 1]),
                           node_index);
}

// The score of the word through (row, col), counting the premium squares of
// the letters that are new, and whether it is a word. 0 for a lone letter.
static int score_word(const RulesContext *context, const RulesState *before,
                      const RulesState *after, int row, int col,
                      bool is_vertical, bool *is_phony) {
  const int row_step = is_vertical ? 1 : 0;
  const int col_step = is_vertical ? 0 : 1;
  while (has_letter(after, row - row_step, col - col_step)) {
    row -= row_step;
    col -= col_step;
  }
  char word[BOARD_DIM + 1] = {0};
  int length = 0;
  int sum = 0;
  int word_multiplier = 1;
  for (; has_letter(after, row, col); row += row_step, col += col_step) {
    const char letter = after->letters[row][col];
    int value = islower((unsigned char)letter)
                    ? 0
                    : context->letter_values[tile_to_index(letter)];
    if (!has_letter(before, row, col)) {
      value *= context->letter_multipliers[row][col];
      word_multiplier *= context->word_multipliers[row][col];
    }
    sum += value;
    word[length++] = letter;
  }
  word[length] = '\0';
  if (length < 2) {
    return 0;
  }
  *is_phony = *is_phony || !is_word(context, before->player_on_turn, word);
  return sum * word_multiplier;
}

static void take_used_tiles(RulesVerdict *verdict) {
  int *rack = verdict->after.racks[verdict->after.player_on_turn];
  for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
    if (verdict->tiles_used[idx] > rack[idx]) {
      verdict->problems |= RULES_NOT_IN_RACK;
    }
    rack[idx] -= verdict->tiles_used[idx];
  }
}

static bool judge_swap(const RulesTurn *turn, RulesState *state) {
  const int row = turn->swap_row;
  const int col = turn->swap_col;
  if (!has_fake_blank(state, row, col)) {
    return false;
  }
  int *rack = state->racks[state->player_on_turn];
  const char real_tile = (char)toupper((unsigned char)state->letters[row][col]);
  if (rack[tile_to_index(real_tile)] == 0) {
    return false;
  }
  rack[tile_to_index(real_tile)]--;
  rack[tile_to_index(state->tiles[row][col])]++;
  state->letters[row][col] = real_tile;
  state->tiles[row][col] = real_tile;
  return true;
}

static bool is_beside_letter(const RulesState *state, int row, int col) {
  return has_letter(state, row - 1, col) || has_letter(state, row + 1, col) ||
         has_letter(state, row, col - 1) || has_letter(state, row, col + 1);
}

// Judges a placement on the board after the swap.
static void judge_placement(const RulesContext *context, const RulesTurn *turn,
                            RulesVerdict *verdict) {
  const RulesState before = verdict->after;
  RulesState *after = &verdict->after;
  const int row_step = turn->is_vertical ? 1 : 0;
  const int col_step = turn->is_vertical ? 0 : 1;
  if (!is_on_board(turn->row, turn->col) ||
      has_letter(&before, turn->row - row_step, turn->col - col_step)) {
    verdict->problems |= RULES_BAD_START;
    return;
  }
  const bool is_first_play = is_board_empty(&before);
  int num_placed = 0;
  int num_blanks = 0;
  int num_flips = 0;
  bool is_connected = false;
  const int length = (int)string_length(turn->word);
  const int suffix_length =
      turn->has_suffix ? (int)string_length(turn->suffix) : 0;
  int row = turn->row;
  int col = turn->col;
  for (int idx = 0; idx < length; idx++, row += row_step, col += col_step) {
    const char letter = turn->word[idx];
    if (!is_on_board(row, col)) {
      verdict->problems |= RULES_OUT_OF_BOUNDS;
      return;
    }
    if (has_letter(&before, row, col)) {
      if (letter != '.' && letter != before.letters[row][col]) {
        verdict->problems |= RULES_BOARD_MISMATCH;
      }
      verdict->word_with_dots[idx] = '.';
      continue;
    }
    assert(letter != '.');
    verdict->word_with_dots[idx] = letter;
    char tile = letter;
    if (islower((unsigned char)letter)) {
      tile = '?';
      if (num_blanks < suffix_length) {
        tile = turn->suffix[num_blanks];
      }
      num_blanks++;
      if (tile != '?' && !isupper((unsigned char)tile)) {
        verdict->problems |= RULES_BAD_SUFFIX;
        tile = '?';
      }
      num_flips += tile == '?' ? 0 : 1;
    }
    verdict->tiles_used[tile_to_index(tile)]++;
    after->letters[row][col] = letter;
    after->tiles[row][col] = tile;
    num_placed++;
    is_connected =
        is_connected || is_beside_letter(&before, row, col) ||
        (is_first_play && row == BOARD_DIM / 2 && col == BOARD_DIM / 2);
  }
  if (has_letter(&before, row, col)) {
    verdict->problems |= RULES_INCOMPLETE;
  }
  if (!is_connected) {
    verdict->problems |= RULES_DISCONNECTED;
  }
  if (num_placed > RACK_SIZE) {
    verdict->problems |= RULES_TOO_MANY_TILES;
  }
  if (context->is_if_only && (num_flips > 1 || suffix_length != num_blanks ||
                              turn->has_suffix != (num_blanks > 0))) {
    verdict->problems |= RULES_BAD_SUFFIX;
  }
  take_used_tiles(verdict);
  if (verdict->problems != 0) {
    return;
  }
  bool is_phony = false;
  int score = score_word(context, &before, after, turn->row, turn->col,
                         turn->is_vertical, &is_phony);
  row = turn->row;
  col = turn->col;
  for (int idx = 0; idx < length; idx++, row += row_step, col += col_step) {
    if (!has_letter(&before, row, col)) {
      score += score_word(context, &before, after, row, col, !turn->is_vertical,
                          &is_phony);
    }
  }
  if (num_placed == RACK_SIZE) {
    score += context->bingo_bonus;
  }
  verdict->score = score;
  if (is_phony) {
    verdict->problems |= RULES_PHONY_WORD;
  }
  if (num_flips > 0 && score < RULES_MIN_FLIP_SCORE) {
    verdict->problems |= RULES_SHORT_FLIP;
  }
}

static bool is_phony_play(const RulesVerdict *verdict) {
  return verdict->problems != 0 &&
         (verdict->problems & ~(RULES_PHONY_WORD | RULES_SHORT_FLIP)) == 0;
}

static bool is_refused(const RulesVerdict *verdict, bool allow_phonies) {
  return verdict->problems != 0 && !(allow_phonies && is_phony_play(verdict));
}

static RulesVerdict judge_turn(const RulesContext *context,
                               const RulesState *state, const RulesTurn *turn) {
  RulesVerdict verdict = {.after = *state};
  RulesState *after = &verdict.after;
  if (turn->has_swap && !judge_swap(turn, after)) {
    verdict.problems = RULES_BAD_SWAP;
    return verdict;
  }
  const int player_index = state->player_on_turn;
  switch (turn->type) {
  case RULES_TURN_PLACEMENT:
    judge_placement(context, turn, &verdict);
    after->scores[player_index] += verdict.score;
    after->scoreless_turns = 0;
    break;
  case RULES_TURN_EXCHANGE: {
    int bag_counts[RULES_NUM_LETTERS];
    get_bag_counts(context, state, bag_counts);
    if (count_tiles(bag_counts) + count_tiles(state->racks[1 - player_index]) <
        2 * RACK_SIZE) {
      verdict.problems |= RULES_NO_EXCHANGE;
    }
    for (const char *tile = turn->exchanged; *tile != '\0'; tile++) {
      verdict.tiles_used[tile_to_index(*tile)]++;
    }
    take_used_tiles(&verdict);
    after->scoreless_turns++;
    break;
  }
  case RULES_TURN_PASS:
    after->scoreless_turns++;
    break;
  }
  after->player_on_turn = 1 - player_index;
  return verdict;
}

// The position after a play is challenged off, from before it: the swap that
// started it stands.
static RulesState take_play_off(const RulesState *before,
                                const RulesTurn *turn) {
  RulesState after = *before;
  if (turn->has_swap) {
    const bool swapped = judge_swap(turn, &after);
    assert(swapped);
  }
  after.scoreless_turns++;
  after.player_on_turn = 1 - before->player_on_turn;
  return after;
}

static int get_rack_value(const RulesContext *context, const int *rack) {
  int value = 0;
  for (int idx = 1; idx < RULES_NUM_LETTERS; idx++) {
    value += rack[idx] * context->letter_values[idx];
  }
  return value;
}

// ---------------------------------------------------------------------------
// Writing it
// ---------------------------------------------------------------------------

static void add_rack(StringBuilder *sb, const int *rack) {
  for (int idx = 1; idx <= RULES_NUM_LETTERS; idx++) {
    const int tile_index = idx % RULES_NUM_LETTERS;
    for (int copy = 0; copy < rack[tile_index]; copy++) {
      string_builder_add_char(sb, index_to_tile(tile_index));
    }
  }
}

static char *write_rack(const int *rack) {
  StringBuilder *sb = string_builder_create();
  add_rack(sb, rack);
  return string_builder_dump_and_destroy(sb, NULL);
}

// As a GCG has it, whose real blanks go first.
static char *write_gcg_rack(const int *rack) {
  char *tiles = write_rack(rack);
  const char *first_blank = strchr(tiles, '?');
  const int num_letters = first_blank == NULL ? 0 : (int)(first_blank - tiles);
  char *gcg_rack =
      get_formatted_string("%s%.*s", tiles + num_letters, num_letters, tiles);
  free(tiles);
  return gcg_rack;
}

static char *write_board(const RulesState *state) {
  StringBuilder *sb = string_builder_create();
  StringBuilder *blanks = string_builder_create();
  bool has_fake = false;
  for (int row = 0; row < BOARD_DIM; row++) {
    if (row > 0) {
      string_builder_add_char(sb, '/');
    }
    int num_empty = 0;
    for (int col = 0; col < BOARD_DIM; col++) {
      const char letter = state->letters[row][col];
      if (letter == '.') {
        num_empty++;
        continue;
      }
      if (num_empty > 0) {
        string_builder_add_int(sb, num_empty);
        num_empty = 0;
      }
      string_builder_add_char(sb, letter);
      if (islower((unsigned char)letter)) {
        string_builder_add_char(blanks, state->tiles[row][col]);
        has_fake = has_fake || state->tiles[row][col] != '?';
      }
    }
    if (num_empty > 0) {
      string_builder_add_int(sb, num_empty);
    }
  }
  if (has_fake) {
    string_builder_add_formatted_string(sb, "/%s", string_builder_peek(blanks));
  }
  string_builder_destroy(blanks);
  return string_builder_dump_and_destroy(sb, NULL);
}

static char *write_cgp(const RulesState *state) {
  char *board = write_board(state);
  char *racks[2] = {write_rack(state->racks[0]), write_rack(state->racks[1])};
  char *cgp = get_formatted_string("%s %s/%s %d/%d %d", board, racks[0],
                                   racks[1], state->scores[0], state->scores[1],
                                   state->scoreless_turns);
  free(racks[1]);
  free(racks[0]);
  free(board);
  return cgp;
}

// A turn as a move string, or as in a GCG, where it is between the rack and the
// score. The word is as it was typed unless word is not NULL.
static char *write_turn(const RulesTurn *turn, const char *word, bool is_gcg) {
  StringBuilder *sb = string_builder_create();
  if (turn->has_swap) {
    string_builder_add_formatted_string(sb, "@%c%d ", 'A' + turn->swap_col,
                                        turn->swap_row + 1);
  }
  switch (turn->type) {
  case RULES_TURN_PLACEMENT:
    if (turn->is_vertical) {
      string_builder_add_formatted_string(sb, "%c%d ", 'A' + turn->col,
                                          turn->row + 1);
    } else {
      string_builder_add_formatted_string(sb, "%d%c ", turn->row + 1,
                                          'A' + turn->col);
    }
    string_builder_add_string(sb, word == NULL ? turn->word : word);
    if (turn->has_suffix) {
      string_builder_add_formatted_string(sb, "/%s", turn->suffix);
    }
    break;
  case RULES_TURN_EXCHANGE:
    string_builder_add_formatted_string(sb, is_gcg ? "-%s" : "ex %s",
                                        turn->exchanged);
    break;
  case RULES_TURN_PASS:
    string_builder_add_string(sb, is_gcg ? "-" : "pass");
    break;
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

// ---------------------------------------------------------------------------
// Random turns
// ---------------------------------------------------------------------------

static int get_random(const RulesContext *context, int limit) {
  return (int)prng_get_random_number(context->prng, (uint64_t)limit);
}

static bool has_chance(const RulesContext *context, int percent) {
  return get_random(context, 100) < percent;
}

// The tiles of a rack in random order. Returns how many there are.
static int shuffle_rack(const RulesContext *context, const int *rack,
                        char *tiles) {
  int num_tiles = 0;
  for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
    for (int copy = 0; copy < rack[idx]; copy++) {
      tiles[num_tiles++] = index_to_tile(idx);
    }
  }
  for (int idx = num_tiles - 1; idx > 0; idx--) {
    const int other_idx = get_random(context, idx + 1);
    const char tile = tiles[idx];
    tiles[idx] = tiles[other_idx];
    tiles[other_idx] = tile;
  }
  return num_tiles;
}

static void set_random_swap(const RulesContext *context,
                            const RulesState *state, RulesTurn *turn) {
  if (!context->is_if_only) {
    return;
  }
  if (has_chance(context, 3)) {
    // A square that most often has no fake blank.
    turn->has_swap = true;
    turn->swap_row = get_random(context, BOARD_DIM);
    turn->swap_col = get_random(context, BOARD_DIM);
    return;
  }
  int num_choices = 0;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (!has_fake_blank(state, row, col)) {
        continue;
      }
      const bool has_real_tile =
          state->racks[state->player_on_turn]
                      [tile_to_index(state->letters[row][col])] > 0;
      if (!has_real_tile && !has_chance(context, 2)) {
        continue;
      }
      num_choices++;
      if (get_random(context, num_choices) == 0) {
        turn->swap_row = row;
        turn->swap_col = col;
      }
    }
  }
  turn->has_swap = num_choices > 0 && has_chance(context, 65);
}

static void add_to_suffix(RulesTurn *turn, char tile) {
  const size_t length = string_length(turn->suffix);
  assert(length + 1 < sizeof(turn->suffix));
  turn->suffix[length] = tile;
  turn->suffix[length + 1] = '\0';
  turn->has_suffix = true;
}

// Random tiles in random squares beside others, which are hardly ever words.
static void set_random_placement(const RulesContext *context,
                                 const RulesState *state, RulesTurn *turn) {
  turn->type = RULES_TURN_PLACEMENT;
  char tiles[RACK_SIZE + 1];
  const int num_on_rack =
      shuffle_rack(context, state->racks[state->player_on_turn], tiles);
  const bool is_first_play = is_board_empty(state);
  int length = 0;
  while (length < 2) {
    int row = BOARD_DIM / 2;
    int col = BOARD_DIM / 2;
    while (!is_first_play && (has_letter(state, row, col) ||
                              !is_beside_letter(state, row, col))) {
      row = get_random(context, BOARD_DIM);
      col = get_random(context, BOARD_DIM);
    }
    turn->is_vertical = has_chance(context, 50);
    const int row_step = turn->is_vertical ? 1 : 0;
    const int col_step = turn->is_vertical ? 0 : 1;
    const int num_to_play = is_first_play && num_on_rack > 1
                                ? 2 + get_random(context, num_on_rack - 1)
                                : 1 + get_random(context, num_on_rack);
    int num_before = get_random(context, num_to_play);
    while (
        is_on_board(row - row_step, col - col_step) &&
        (num_before > 0 || has_letter(state, row - row_step, col - col_step))) {
      row -= row_step;
      col -= col_step;
      num_before -= has_letter(state, row, col) ? 0 : 1;
    }
    turn->row = row;
    turn->col = col;
    turn->has_suffix = false;
    turn->suffix[0] = '\0';
    int num_played = 0;
    int num_flips = 0;
    length = 0;
    for (; is_on_board(row, col) &&
           (num_played < num_to_play || has_letter(state, row, col));
         row += row_step, col += col_step) {
      if (has_letter(state, row, col)) {
        turn->word[length] = state->letters[row][col];
        if (has_chance(context, 50)) {
          turn->word[length] = '.';
        }
        length++;
        continue;
      }
      const char tile = tiles[num_played++];
      const int percent_flipped = num_flips == 0 ? 20 : 1;
      if (tile == '?' ||
          (context->is_if_only && has_chance(context, percent_flipped))) {
        num_flips += tile == '?' ? 0 : 1;
        turn->word[length++] = (char)('a' + get_random(context, 26));
        add_to_suffix(turn, tile);
      } else {
        turn->word[length++] = tile;
      }
    }
    turn->word[length] = '\0';
    if (num_on_rack == 1 && is_first_play) {
      break;
    }
  }
}

// One of MAGPIE's own plays, with one of the rack's tiles upside down most of
// the time. engine_game is the game after the turn's swap.
static bool set_generated_placement(const RulesContext *context,
                                    const RulesState *state,
                                    const Game *engine_game,
                                    MoveList *move_list, RulesTurn *turn) {
  char tiles[RACK_SIZE + 1];
  const int *rack = state->racks[state->player_on_turn];
  const int num_on_rack = shuffle_rack(context, rack, tiles);
  char flipped = '\0';
  if (context->is_if_only && num_on_rack > 0 && tiles[0] != '?' &&
      rack[0] < 2 && has_chance(context, 80)) {
    flipped = tiles[0];
  }
  Game *game = game_duplicate(engine_game);
  if (flipped != '\0') {
    Rack *engine_rack =
        player_get_rack(game_get_player(game, state->player_on_turn));
    rack_take_letter(engine_rack, (MachineLetter)tile_to_index(flipped));
    rack_add_letter(engine_rack, BLANK_MACHINE_LETTER);
  }
  const MoveGenArgs args = {.game = game,
                            .move_list = move_list,
                            .move_record_type = MOVE_RECORD_ALL,
                            .move_sort_type = MOVE_SORT_SCORE,
                            .eq_margin_movegen = 0,
                            .target_equity = EQUITY_MAX_VALUE};
  move_list_reset(move_list);
  generate_moves(&args);
  game_destroy(game);
  const Move *chosen = NULL;
  int num_choices = 0;
  for (int move_idx = 0; move_idx < move_list_get_count(move_list);
       move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
      continue;
    }
    int num_blanks = 0;
    for (int idx = 0; idx < move_get_tiles_length(move); idx++) {
      num_blanks += get_is_blanked(move_get_tile(move, idx)) ? 1 : 0;
    }
    // One that uses the flipped tile and scores enough comes before the rest.
    const int weight =
        flipped != '\0' && num_blanks > rack[0] &&
                equity_to_int(move_get_score(move)) >= RULES_MIN_FLIP_SCORE
            ? 1000
            : 1;
    num_choices += weight;
    if (get_random(context, num_choices) < weight) {
      chosen = move;
    }
  }
  if (chosen == NULL) {
    return false;
  }
  turn->type = RULES_TURN_PLACEMENT;
  turn->row = move_get_row_start(chosen);
  turn->col = move_get_col_start(chosen);
  turn->is_vertical = board_is_dir_vertical(move_get_dir(chosen));
  int num_blanks = 0;
  const int length = move_get_tiles_length(chosen);
  for (int idx = 0; idx < length; idx++) {
    const MachineLetter ml = move_get_tile(chosen, idx);
    if (ml == PLAYED_THROUGH_MARKER) {
      turn->word[idx] = '.';
    } else if (get_is_blanked(ml)) {
      turn->word[idx] = (char)('a' + (int)get_unblanked_machine_letter(ml) - 1);
      num_blanks++;
    } else {
      turn->word[idx] = index_to_tile(ml);
    }
  }
  turn->word[length] = '\0';
  // Which of the blanks is the flipped tile, if they are not all real.
  const bool has_flip = flipped != '\0' && num_blanks > 0 &&
                        (num_blanks > rack[0] || has_chance(context, 50));
  const int flip_idx = has_flip ? get_random(context, num_blanks) : -1;
  for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
    if (blank_idx == flip_idx) {
      add_to_suffix(turn, flipped);
    } else {
      add_to_suffix(turn, '?');
    }
  }
  return true;
}

// Makes a turn one that is most often not legal.
static void spoil_turn(const RulesContext *context, RulesTurn *turn) {
  if (turn->type != RULES_TURN_PLACEMENT) {
    turn->type = RULES_TURN_EXCHANGE;
    turn->exchanged[0] = index_to_tile(get_random(context, RULES_NUM_LETTERS));
    turn->exchanged[1] = '\0';
    return;
  }
  const int length = (int)string_length(turn->word);
  const int idx = get_random(context, length);
  switch (get_random(context, 8)) {
  case 0:
    turn->has_suffix = !turn->has_suffix;
    break;
  case 1:
    add_to_suffix(turn, index_to_tile(get_random(context, RULES_NUM_LETTERS)));
    break;
  case 2:
    if (turn->has_suffix && turn->suffix[0] != '\0') {
      turn->suffix[0] = (char)('a' + get_random(context, 26));
    }
    break;
  case 3:
    if (turn->has_suffix && turn->suffix[0] != '\0') {
      turn->suffix[0] = index_to_tile(get_random(context, RULES_NUM_LETTERS));
    }
    break;
  case 4:
    if (turn->word[idx] != '.') {
      turn->word[idx] = (char)(isupper((unsigned char)turn->word[idx])
                                   ? tolower((unsigned char)turn->word[idx])
                                   : toupper((unsigned char)turn->word[idx]));
    }
    break;
  case 5:
    if (turn->word[idx] != '.') {
      turn->word[idx] = (char)('A' + get_random(context, 26));
    }
    break;
  case 6:
    // One letter is written along the word it makes.
    if (length > 2) {
      turn->word[length - 1] = '\0';
    }
    break;
  default:
    // The word's letters, somewhere else.
    if (strchr(turn->word, '.') == NULL) {
      turn->row = get_random(context, BOARD_DIM);
      turn->col = get_random(context, BOARD_DIM);
    }
    break;
  }
}

static void set_exchange(const RulesContext *context, const RulesState *state,
                         RulesTurn *turn) {
  turn->type = RULES_TURN_EXCHANGE;
  const int num_on_rack = shuffle_rack(
      context, state->racks[state->player_on_turn], turn->exchanged);
  turn->exchanged[1 + get_random(context, num_on_rack)] = '\0';
}

static RulesTurn get_random_turn(const RulesContext *context,
                                 const RulesState *state, const Game *game,
                                 MoveList *move_list) {
  RulesTurn turn = {.type = RULES_TURN_PASS};
  set_random_swap(context, state, &turn);
  RulesState after_swap = *state;
  const bool swap_is_legal = turn.has_swap && judge_swap(&turn, &after_swap);
  // Once there are some scoreless turns, the next most often is one too, so
  // that some games end with them.
  const int choice = get_random(context, state->scoreless_turns < 2 ? 100 : 20);
  if (choice < 6) {
    turn.type = RULES_TURN_PASS;
  } else if (choice < 14) {
    set_exchange(context, &after_swap, &turn);
  } else if (choice < 40) {
    set_random_placement(context, &after_swap, &turn);
  } else if (!turn.has_swap || swap_is_legal) {
    // The board after the swap, from the CGP that the rules give.
    Game *game_after_swap = game_duplicate(game);
    if (turn.has_swap) {
      RulesState loaded = after_swap;
      loaded.player_on_turn = 0;
      memcpy(loaded.racks[0], after_swap.racks[state->player_on_turn],
             sizeof(loaded.racks[0]));
      memcpy(loaded.racks[1], after_swap.racks[1 - state->player_on_turn],
             sizeof(loaded.racks[1]));
      char *cgp = write_cgp(&loaded);
      load_cgp_or_die(game_after_swap, cgp);
      free(cgp);
      after_swap = loaded;
    }
    set_generated_placement(context, &after_swap, game_after_swap, move_list,
                            &turn);
    game_destroy(game_after_swap);
  }
  if (has_chance(context, 12)) {
    spoil_turn(context, &turn);
  }
  if (!context->is_if_only) {
    turn.has_suffix = false;
  }
  return turn;
}

// ---------------------------------------------------------------------------
// Random games
// ---------------------------------------------------------------------------

// A turn, or a play that comes off, of a random game.
typedef struct RulesEvent {
  RulesState before;
  RulesTurn turn;
  int score;
  char word_with_dots[BOARD_DIM * 2];
  bool is_challenge;
  // With the tiles drawn after it, and what the end of the game adds.
  RulesState after;
} RulesEvent;

typedef struct RulesTally {
  int num_turns;
  int num_refused;
  int num_flips;
  int num_swaps;
  int num_swaps_with_placements;
  int num_short_flips;
  int num_challenges;
  int num_challenges_of_swaps;
  int num_unplayed;
  int num_played_out;
  int num_scoreless_endings;
} RulesTally;

static const struct {
  int problem;
  error_code_t status;
} rules_problems[] = {
    {RULES_BAD_SWAP, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
    {RULES_BAD_START, ERROR_STATUS_MOVE_VALIDATION_INVALID_START_COORDS},
    {RULES_OUT_OF_BOUNDS,
     ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OUT_OF_BOUNDS},
    {RULES_BOARD_MISMATCH,
     ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_BOARD_MISMATCH},
    {RULES_INCOMPLETE, ERROR_STATUS_MOVE_VALIDATION_INCOMPLETE_TILE_PLACEMENT},
    {RULES_DISCONNECTED,
     ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_DISCONNECTED},
    {RULES_TOO_MANY_TILES, ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OVERFLOW},
    {RULES_BAD_SUFFIX, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
    {RULES_NOT_IN_RACK, ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK},
    {RULES_NO_EXCHANGE,
     ERROR_STATUS_MOVE_VALIDATION_EXCHANGE_INSUFFICIENT_TILES},
    {RULES_PHONY_WORD, ERROR_STATUS_MOVE_VALIDATION_PHONY_WORD_FORMED},
    {RULES_SHORT_FLIP, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_SCORE_TOO_LOW},
};

static bool status_fits_problems(error_code_t status, int problems) {
  if (problems == 0) {
    return status == ERROR_STATUS_SUCCESS;
  }
  for (size_t idx = 0; idx < sizeof(rules_problems) / sizeof(rules_problems[0]);
       idx++) {
    if (rules_problems[idx].status == status) {
      return (problems & rules_problems[idx].problem) != 0;
    }
  }
  return false;
}

static void fail_at(const char *what, const RulesState *state,
                    const char *move_string) {
  char *cgp = write_cgp(state);
  log_fatal("%s\n  position: %s, player %d on turn\n  move: %s", what, cgp,
            state->player_on_turn + 1, move_string);
  free(cgp);
}

static void check_same(const char *what, const char *expected,
                       const char *actual, const RulesState *state,
                       const char *move_string) {
  if (!strings_equal(expected, actual)) {
    char *message = get_formatted_string("%s\n  expected: %s\n  actual:   %s",
                                         what, expected, actual);
    fail_at(message, state, move_string);
    free(message);
  }
}

// Whether every copy of every square is the same. The extension sets are only
// the same where none is left from a word that has grown since, which nothing
// reads.
static bool have_same_squares(const Game *game, const Game *other,
                              bool check_extension_sets) {
  const Board *board = game_get_board(game);
  const Board *other_board = game_get_board(other);
  const int num_squares =
      (int)(sizeof(board->squares) / sizeof(board->squares[0]));
  for (int idx = 0; idx < num_squares; idx++) {
    const Square *square = &board->squares[idx];
    const Square *other_square = &other_board->squares[idx];
    if (square_get_letter(square) != square_get_letter(other_square) ||
        square_get_tile_letter(square) !=
            square_get_tile_letter(other_square) ||
        square_get_cross_set(square) != square_get_cross_set(other_square) ||
        square_get_cross_score(square) !=
            square_get_cross_score(other_square) ||
        square_get_anchor(square) != square_get_anchor(other_square) ||
        square_get_is_cross_word(square) !=
            square_get_is_cross_word(other_square)) {
      return false;
    }
    if (check_extension_sets &&
        (square_get_left_extension_set(square) !=
             square_get_left_extension_set(other_square) ||
         square_get_right_extension_set(square) !=
             square_get_right_extension_set(other_square))) {
      return false;
    }
  }
  return true;
}

// The game must be the one that the rules give, with the cross sets that it
// has when they are all made again, and when it is loaded from its CGP.
static void check_game(const RulesContext *context, const Game *game,
                       const RulesState *state, const char *move_string) {
  char *expected = write_cgp(state);
  char *actual = game_get_cgp(game, false);
  check_same("position", expected, actual, state, move_string);
  free(actual);
  char short_cgp[4096];
  game_get_cgp_string(game, false, short_cgp, sizeof(short_cgp));
  check_same("position, short", expected, short_cgp, state, move_string);
  if (game_get_player_on_turn_index(game) != state->player_on_turn) {
    fail_at("player on turn", state, move_string);
  }

  int bag_counts[RULES_NUM_LETTERS];
  get_bag_counts(context, state, bag_counts);
  for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
    if (bag_get_letter(game_get_bag(game), (MachineLetter)idx) !=
        bag_counts[idx]) {
      fail_at("tiles in the bag", state, move_string);
    }
  }

  Game *other = game_duplicate(game);
  game_gen_all_cross_sets(other);
  if (!have_same_squares(game, other, true)) {
    fail_at("cross sets are not those made again", state, move_string);
  }
  load_cgp_or_die(other, expected);
  if (!have_same_squares(game, other, false)) {
    fail_at("board is not the one loaded", state, move_string);
  }
  assert_bags_are_equal(game_get_bag(game), game_get_bag(other));
  char *loaded = game_get_cgp(other, false);
  check_same("position when loaded", expected, loaded, state, move_string);
  free(loaded);
  game_destroy(other);
  free(expected);
}

// Takes the racks of the game, once they are checked to be the ones that the
// state's player can have drawn to.
static void copy_drawn_rack(const RulesContext *context, const Game *game,
                            int player_index, RulesState *state,
                            const char *move_string) {
  int bag_counts[RULES_NUM_LETTERS];
  get_bag_counts(context, state, bag_counts);
  int *rack = state->racks[player_index];
  const int num_kept = count_tiles(rack);
  const int num_in_bag = count_tiles(bag_counts);
  const int num_missing = RACK_SIZE - num_kept;
  const int num_drawn = num_missing < num_in_bag ? num_missing : num_in_bag;
  const Rack *engine_rack =
      player_get_rack(game_get_player(game, player_index));
  for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
    const int count = rack_get_letter(engine_rack, (MachineLetter)idx);
    if (count < rack[idx] || count - rack[idx] > bag_counts[idx]) {
      fail_at("rack after the draw", state, move_string);
    }
    rack[idx] = count;
  }
  if (count_tiles(rack) != num_kept + num_drawn) {
    fail_at("number of tiles drawn", state, move_string);
  }
}

static void add_end_of_game(const RulesContext *context, RulesState *state,
                            RulesTally *tally) {
  int bag_counts[RULES_NUM_LETTERS];
  get_bag_counts(context, state, bag_counts);
  const int mover = 1 - state->player_on_turn;
  if (count_tiles(state->racks[mover]) == 0 && count_tiles(bag_counts) == 0) {
    state->scores[mover] +=
        2 * get_rack_value(context, state->racks[1 - mover]);
    state->is_over = true;
    tally->num_played_out++;
  } else if (state->scoreless_turns >= RULES_MAX_SCORELESS_TURNS) {
    for (int player_index = 0; player_index < 2; player_index++) {
      state->scores[player_index] -=
          get_rack_value(context, state->racks[player_index]);
    }
    state->is_over = true;
    tally->num_scoreless_endings++;
  }
}

// The plays of the game must be those of the game when it is loaded.
static void check_generated_plays(const Game *game, const RulesState *state) {
  MoveList *lists[2];
  char *cgp = game_get_cgp(game, false);
  Game *loaded = game_duplicate(game);
  load_cgp_or_die(loaded, cgp);
  game_set_player_on_turn_index(loaded, state->player_on_turn);
  free(cgp);
  for (int list_idx = 0; list_idx < 2; list_idx++) {
    lists[list_idx] = move_list_create(RULES_PLAYS);
    const MoveGenArgs args = {.game = list_idx == 0 ? game : loaded,
                              .move_list = lists[list_idx],
                              .move_record_type = MOVE_RECORD_ALL,
                              .move_sort_type = MOVE_SORT_SCORE,
                              .eq_margin_movegen = 0,
                              .target_equity = EQUITY_MAX_VALUE};
    generate_moves(&args);
    move_list_sort_moves(lists[list_idx]);
  }
  const int num_moves = move_list_get_count(lists[0]);
  bool are_same = num_moves == move_list_get_count(lists[1]);
  for (int move_idx = 0; are_same && move_idx < num_moves; move_idx++) {
    are_same = compare_moves_without_equity(
                   move_list_get_move(lists[0], move_idx),
                   move_list_get_move(lists[1], move_idx), true) == -1;
  }
  if (!are_same) {
    fail_at("plays are not those of the game loaded", state, "gen");
  }
  move_list_destroy(lists[1]);
  move_list_destroy(lists[0]);
  game_destroy(loaded);
}

// Plays the turn and then others, as a sim does, and takes them all back.
static void check_unplays(const RulesContext *context, const Game *start_game,
                          const Move *move, MoveList *best_list,
                          const RulesState *state, const char *move_string) {
  Game *game = game_duplicate(start_game);
  game_set_backup_mode(game, BACKUP_MODE_SIMULATION);
  if (has_chance(context, 50)) {
    game_enable_rollout_board_undo(game);
  }
  int num_played = 0;
  Game *before[RULES_NUM_UNPLAYED_TURNS];
  while (num_played < RULES_NUM_UNPLAYED_TURNS && !game_over(game)) {
    before[num_played] = game_duplicate(game);
    play_move(num_played == 0 ? move : get_top_equity_move(game, best_list),
              game, NULL);
    num_played++;
  }
  while (num_played > 0) {
    num_played--;
    game_unplay_last_move(game);
    char *expected = game_get_cgp(before[num_played], false);
    char *actual = game_get_cgp(game, false);
    check_same("position taken back", expected, actual, state, move_string);
    free(actual);
    free(expected);
    if (!have_same_squares(game, before[num_played], true)) {
      fail_at("board taken back", state, move_string);
    }
    assert_bags_are_equal(game_get_bag(game), game_get_bag(before[num_played]));
    game_destroy(before[num_played]);
  }
  game_destroy(game);
}

// The move must be the one that the rules read, and be written as it is read.
static void check_move(const Game *game, const RulesState *state,
                       const RulesTurn *turn, const RulesVerdict *verdict,
                       const ValidatedMoves *vms, const char *move_string) {
  const Move *move = validated_moves_get_move(vms, 0);
  if (equity_to_int(move_get_score(move)) != verdict->score) {
    char *message =
        get_formatted_string("score: expected %d, got %d", verdict->score,
                             equity_to_int(move_get_score(move)));
    fail_at(message, state, move_string);
    free(message);
  }
  if (validated_moves_is_phony(vms, 0) != is_phony_play(verdict)) {
    fail_at("is a phony", state, move_string);
  }
  Rack leave;
  get_leave_for_move(move, game, &leave);
  // A real blank that is exchanged stays in what get_leave_for_move gives, in
  // every variant.
  if (turn->type != RULES_TURN_EXCHANGE ||
      strchr(turn->exchanged, '?') == NULL) {
    char *expected = write_rack(verdict->after.racks[state->player_on_turn]);
    char *actual = get_rack_string(game_get_ld(game), &leave);
    check_same("leave", expected, actual, state, move_string);
    free(actual);
    free(expected);
  }
  Rack tiles_needed;
  const bool has_tiles = validated_moves_get_rack_tiles(
      game, state->player_on_turn, move_string, &tiles_needed);
  if (has_tiles) {
    Rack rack;
    rack_copy(&rack,
              player_get_rack(game_get_player(game, state->player_on_turn)));
    if (!rack_subtract(&rack, &tiles_needed)) {
      fail_at("tiles needed are not on the rack", state, move_string);
    }
  }

  StringBuilder *sb = string_builder_create();
  string_builder_add_ucgi_move(sb, move, game_get_board(game),
                               game_get_ld(game));
  error_code_t status;
  ValidatedMoves *read_vms =
      validate(game, string_builder_peek(sb), true, &status);
  if (status != ERROR_STATUS_SUCCESS ||
      compare_moves_without_equity(move, validated_moves_get_move(read_vms, 0),
                                   true) != -1) {
    fail_at(string_builder_peek(sb), state, move_string);
  }
  validated_moves_destroy(read_vms);
  string_builder_destroy(sb);
}

static void check_known_tiles(const Game *game, const RulesState *state,
                              const char *move_string) {
  for (int player_index = 0; player_index < 2; player_index++) {
    const Rack *known =
        player_get_known_rack_from_phonies(game_get_player(game, player_index));
    for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
      if (rack_get_dist_size(known) != 0 &&
          rack_get_letter(known, (MachineLetter)idx) >
              state->racks[player_index][idx]) {
        char *message =
            get_formatted_string("player %d has not the %c that is known",
                                 player_index + 1, index_to_tile(idx));
        fail_at(message, state, move_string);
        free(message);
      }
    }
  }
}

// Plays a random game, and writes its events. Returns how many there are.
static int play_random_game(const RulesContext *context, const Config *config,
                            RulesEvent *events, MoveList *move_list,
                            MoveList *best_list, RulesTally *tally) {
  Game *game = config_game_create(config);
  game_seed(game, prng_next(context->prng));
  draw_starting_racks(game);
  RulesState state = {0};
  memset(state.letters, '.', sizeof(state.letters));
  for (int player_index = 0; player_index < 2; player_index++) {
    copy_drawn_rack(context, game, player_index, &state, "the first draw");
  }
  int num_events = 0;
  const int max_tries = RULES_MAX_TURNS * 4;
  for (int try_idx = 0; try_idx < max_tries &&
                        num_events + 1 < RULES_MAX_TURNS && !state.is_over;
       try_idx++) {
    const RulesTurn turn = get_random_turn(context, &state, game, move_list);
    const RulesVerdict verdict = judge_turn(context, &state, &turn);
    char *move_string = write_turn(&turn, NULL, false);

    error_code_t status;
    validated_moves_destroy(validate(game, move_string, false, &status));
    if (!status_fits_problems(status, verdict.problems)) {
      char *message =
          get_formatted_string("error without phonies: %d, for problems %d",
                               (int)status, verdict.problems);
      fail_at(message, &state, move_string);
      free(message);
    }
    ValidatedMoves *vms = validate(game, move_string, true, &status);
    if (!status_fits_problems(
            status, is_refused(&verdict, true) ? verdict.problems : 0)) {
      char *message =
          get_formatted_string("error with phonies: %d, for problems %d",
                               (int)status, verdict.problems);
      fail_at(message, &state, move_string);
      free(message);
    }
    if (is_refused(&verdict, true)) {
      check_game(context, game, &state, move_string);
      tally->num_refused++;
      validated_moves_destroy(vms);
      free(move_string);
      continue;
    }
    check_move(game, &state, &turn, &verdict, vms, move_string);
    const Move *move = validated_moves_get_move(vms, 0);
    if (has_chance(context, 30)) {
      check_unplays(context, game, move, best_list, &state, move_string);
    }

    // Without drawing.
    if (turn.type != RULES_TURN_EXCHANGE) {
      Game *no_draw = game_duplicate(game);
      play_move_without_drawing_tiles(move, no_draw);
      check_game(context, no_draw, &verdict.after, move_string);
      game_destroy(no_draw);
    }

    RulesState after = verdict.after;
    game_set_backup_mode(game, BACKUP_MODE_GCG);
    play_move(move, game, NULL);
    game_set_backup_mode(game, BACKUP_MODE_OFF);
    if (turn.type != RULES_TURN_PASS) {
      copy_drawn_rack(context, game, state.player_on_turn, &after, move_string);
    }
    add_end_of_game(context, &after, tally);
    check_game(context, game, &after, move_string);
    if (game_over(game) != after.is_over) {
      fail_at("game over", &after, move_string);
    }

    if (!after.is_over && has_chance(context, 20)) {
      check_generated_plays(game, &after);
    }

    if (has_chance(context, 8)) {
      // Taken back, for another turn.
      game_unplay_last_move(game);
      check_game(context, game, &state, move_string);
      tally->num_unplayed++;
      validated_moves_destroy(vms);
      free(move_string);
      continue;
    }

    tally->num_turns++;
    tally->num_swaps += turn.has_swap ? 1 : 0;
    tally->num_swaps_with_placements +=
        turn.has_swap && turn.type == RULES_TURN_PLACEMENT ? 1 : 0;
    const bool has_flip =
        turn.has_suffix && strspn(turn.suffix, "?") != strlen(turn.suffix);
    tally->num_flips += has_flip ? 1 : 0;
    tally->num_short_flips +=
        (verdict.problems & RULES_SHORT_FLIP) != 0 ? 1 : 0;
    RulesEvent *event = &events[num_events++];
    *event = (RulesEvent){
        .before = state, .turn = turn, .score = verdict.score, .after = after};
    memcpy(event->word_with_dots, verdict.word_with_dots,
           sizeof(event->word_with_dots));
    // A play that comes off as the sixth scoreless turn is left out: in every
    // variant, the game goes on after it, and the challenge command fails.
    if (is_phony_play(&verdict) &&
        state.scoreless_turns + 1 < RULES_MAX_SCORELESS_TURNS &&
        has_chance(context, 50)) {
      // What an earlier phony told was for the player of the game to keep.
      for (int player_index = 0; player_index < 2; player_index++) {
        rack_reset(player_get_known_rack_from_phonies(
            game_get_player(game, player_index)));
      }
      play_chooser_challenge_off(game, move);
      const RulesState before = state;
      state = take_play_off(&before, &turn);
      check_game(context, game, &state, move_string);
      check_known_tiles(game, &state, move_string);
      event->after.is_over = false;
      tally->num_challenges++;
      tally->num_challenges_of_swaps += turn.has_swap ? 1 : 0;
      events[num_events++] = (RulesEvent){.before = before,
                                          .turn = turn,
                                          .score = verdict.score,
                                          .is_challenge = true,
                                          .after = state};
    } else {
      state = after;
    }
    validated_moves_destroy(vms);
    free(move_string);
  }
  game_destroy(game);
  return num_events;
}

// The lines of the events in a GCG, with what the end of the game adds.
static char *write_events(const RulesContext *context, const RulesEvent *events,
                          int num_events) {
  StringBuilder *sb = string_builder_create();
  for (int idx = 0; idx < num_events; idx++) {
    const RulesEvent *event = &events[idx];
    const int player_index = event->before.player_on_turn;
    char *rack = write_gcg_rack(event->before.racks[player_index]);
    const int score_before = event->before.scores[player_index];
    if (event->is_challenge) {
      string_builder_add_formatted_string(sb, ">p%d: %s -- -%d %d\n",
                                          player_index + 1, rack, event->score,
                                          score_before);
    } else {
      char *turn = write_turn(&event->turn, event->word_with_dots, true);
      string_builder_add_formatted_string(
          sb, ">p%d: %s %s +%d %d\n", player_index + 1, rack, turn,
          event->score, score_before + event->score);
      free(turn);
    }
    free(rack);
  }
  const RulesEvent *last = &events[num_events - 1];
  const RulesState *state = &last->after;
  if (state->is_over && state->scoreless_turns >= RULES_MAX_SCORELESS_TURNS) {
    for (int idx = 0; idx < 2; idx++) {
      const int player_index =
          idx == 0 ? state->player_on_turn : 1 - state->player_on_turn;
      const int value = get_rack_value(context, state->racks[player_index]);
      const int score =
          state->scores[player_index] - (last->is_challenge ? value : 0);
      char *rack = write_gcg_rack(state->racks[player_index]);
      string_builder_add_formatted_string(sb, ">p%d: %s (%s) -%d %d\n",
                                          player_index + 1, rack, rack, value,
                                          score);
      free(rack);
    }
  } else if (state->is_over) {
    const int player_index = last->before.player_on_turn;
    char *rack = write_gcg_rack(state->racks[1 - player_index]);
    string_builder_add_formatted_string(
        sb, ">p%d: (%s) +%d %d\n", player_index + 1, rack,
        2 * get_rack_value(context, state->racks[1 - player_index]),
        state->scores[player_index]);
    free(rack);
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

// Checks the game of the config after an event: its board, scores and scoreless
// turns, and that every tile it shows on a rack is there. The scores of the
// last event have what the end of the game adds, which comes later.
static void check_replayed(const RulesContext *context, const Config *config,
                           const RulesEvent *event, const char *next_rack,
                           const char *text) {
  const Game *game = config_get_game(config);
  RulesState state = event->after;
  const int player_index = event->before.player_on_turn;
  if (!event->is_challenge) {
    state.scores[player_index] =
        event->before.scores[player_index] + event->score;
    state.scores[1 - player_index] = event->before.scores[1 - player_index];
  }
  // After a challenge with this few tiles left, all of them are shown as those
  // of the player whose play came off until the other's rack is entered, in
  // every variant.
  int bag_counts[RULES_NUM_LETTERS];
  get_bag_counts(context, &state, bag_counts);
  const bool takes_all_for_one = event->is_challenge && next_rack == NULL &&
                                 count_tiles(bag_counts) +
                                         count_tiles(state.racks[0]) +
                                         count_tiles(state.racks[1]) <=
                                     RACK_SIZE;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const Rack *rack = player_get_rack(game_get_player(game, player_idx));
    for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
      const int count = rack_get_letter(rack, (MachineLetter)idx);
      if (count > state.racks[player_idx][idx] && !takes_all_for_one) {
        char *cgp = game_get_cgp(game, false);
        char *message =
            get_formatted_string("player %d has not the %c that is shown: %s",
                                 player_idx + 1, index_to_tile(idx), cgp);
        fail_at(message, &event->after, text);
        free(message);
        free(cgp);
      }
      state.racks[player_idx][idx] = count;
    }
  }
  if (next_rack != NULL) {
    char *shown = write_rack(state.racks[state.player_on_turn]);
    check_same("rack of the player on turn", next_rack, shown, &state, text);
    free(shown);
  }
  check_known_tiles(game, &event->after, text);
  check_game(context, game, &state, text);
}

static void check_gcg(const RulesContext *context, Config *config,
                      const RulesEvent *events, int num_events) {
  char *lines = write_events(context, events, num_events);
  char *gcg = get_formatted_string(
      "#character-encoding UTF-8\n#lexicon %s\n#game-type %s\n"
      "#player1 p1 p1\n#player2 p2 p2\n%s",
      context->lexicon, context->variant, lines);
  if (test_parse_gcg_string(gcg, config, config_get_game_history(config)) !=
      ERROR_STATUS_SUCCESS) {
    log_fatal("GCG is refused:\n%s", gcg);
  }
  char *written_gcg = get_history_gcg(config);
  char *written_lines = get_event_lines(written_gcg, true);
  if (!strings_equal(lines, written_lines)) {
    log_fatal("GCG is written as\n%snot as\n%s", written_lines, lines);
  }
  free(written_lines);
  free(written_gcg);
  // From the last to the first, and some of them forward again.
  for (int idx = num_events - 1; idx >= 0; idx--) {
    char *command = get_formatted_string("goto %d", idx + 1);
    load_and_exec_config_or_die(config, command);
    free(command);
    char *next_rack = NULL;
    if (idx + 1 < num_events && !events[idx + 1].is_challenge) {
      const RulesState *next = &events[idx + 1].before;
      next_rack = write_rack(next->racks[next->player_on_turn]);
    }
    check_replayed(context, config, &events[idx], next_rack, gcg);
    free(next_rack);
  }
  load_and_exec_config_or_die(config, "goto end");
  const RulesEvent *last = &events[num_events - 1];
  if (last->after.is_over && !last->is_challenge) {
    for (int player_index = 0; player_index < 2; player_index++) {
      if (equity_to_int(player_get_score(
              game_get_player(config_get_game(config), player_index))) !=
          last->after.scores[player_index]) {
        fail_at("score at the end", &last->after, gcg);
      }
    }
  }
  free(gcg);
  free(lines);
}

static void run_command(Config *config, const char *command, const char *text) {
  const error_code_t status = get_config_exec_status(config, command);
  if (status != ERROR_STATUS_SUCCESS) {
    log_fatal("command '%s' gives error %d in the game\n%s", command,
              (int)status, text);
  }
}

// Whether the game ends with scoreless turns of which a player's last is a play
// that came off. In a classic game, the commands then look for the player's
// rack in their pass before that, which may be of another rack.
static bool ends_after_play_came_off(const RulesEvent *events, int num_events) {
  const RulesState *last = &events[num_events - 1].after;
  bool is_after[2] = {false, false};
  for (int idx = 0; idx < num_events; idx++) {
    is_after[events[idx].before.player_on_turn] = events[idx].is_challenge;
  }
  return last->is_over && last->scoreless_turns >= RULES_MAX_SCORELESS_TURNS &&
         (is_after[0] || is_after[1]);
}

// Plays the game again with commands, some of them taken back and forward.
static void check_commands(const RulesContext *context, Config *config,
                           const RulesEvent *events, int num_events) {
  if (!context->is_if_only && ends_after_play_came_off(events, num_events)) {
    num_events--;
  }
  char *lines = write_events(context, events, num_events);
  run_command(config, "newgame", lines);
  for (int idx = 0; idx < num_events; idx++) {
    const RulesEvent *event = &events[idx];
    const bool is_challenged =
        idx + 1 < num_events && events[idx + 1].is_challenge;
    if (event->is_challenge) {
      run_command(config, "challenge", lines);
    } else {
      const int player_index = event->before.player_on_turn;
      char *rack = write_rack(event->before.racks[player_index]);
      char *command = get_formatted_string("rack %s", rack);
      run_command(config, command, lines);
      free(command);
      free(rack);
      char *turn = write_turn(&event->turn, NULL, false);
      if (event->turn.type == RULES_TURN_EXCHANGE) {
        rack = write_rack(event->after.racks[player_index]);
        command = get_formatted_string("commit %s %s", turn, rack);
        free(rack);
      } else {
        command = get_formatted_string("commit %s", turn);
      }
      run_command(config, command, lines);
      free(command);
      free(turn);
    }
    // The end of the game adds to the scores at once.
    if (!event->after.is_over) {
      check_replayed(context, config, event, NULL, lines);
      if (!is_challenged && has_chance(context, 25)) {
        run_command(config, "previous", lines);
        run_command(config, "next", lines);
        check_replayed(context, config, event, NULL, lines);
      }
    } else if (event->after.scoreless_turns < RULES_MAX_SCORELESS_TURNS) {
      run_command(config, "commit pass", lines);
    }
  }
  char *gcg = get_history_gcg(config);
  char *written = get_event_lines(gcg, false);
  char *expected = get_event_lines(lines, false);
  if (!strings_equal(written, expected)) {
    log_fatal("game played with commands is\n%snot\n%s", written, expected);
  }
  free(expected);
  free(written);
  free(gcg);
  free(lines);
}

// With other_lexicon not NULL, it is the second player's, and the games are not
// played again, as a GCG has one lexicon.
// With use_wmp, MAGPIE plays from a wordmap, and the words that it is checked
// against still come from a word graph.
static void test_random_games(const char *variant, bool use_wmp,
                              const char *other_lexicon, int num_games,
                              uint64_t seed) {
  Config *config = rules_create_config(variant, use_wmp);
  if (other_lexicon != NULL) {
    char *command = get_formatted_string("set -l2 %s", other_lexicon);
    load_and_exec_config_or_die(config, command);
    free(command);
  }
  Config *gcg_config = rules_create_config(variant, use_wmp);
  Config *command_config = rules_create_config(variant, use_wmp);
  Config *words_config = use_wmp ? rules_create_config(variant, false) : NULL;
  Game *game = config_game_create(config);
  Game *words_game =
      config_game_create(words_config != NULL ? words_config : config);
  RulesContext context = {
      .variant = variant,
      .lexicon = use_wmp ? "CSW21" : rules_get_word_graph_lexicon(variant),
      .is_if_only = !strings_equal(variant, "classic"),
      .ld = game_get_ld(game),
      .kwgs = {player_get_kwg(game_get_player(words_game, 0)),
               player_get_kwg(game_get_player(words_game, 1))},
      .bingo_bonus = config_get_bingo_bonus(config),
      .prng = prng_create(seed),
  };
  for (int idx = 0; idx < RULES_NUM_LETTERS; idx++) {
    context.letter_values[idx] =
        equity_to_int(ld_get_score(context.ld, (MachineLetter)idx));
    context.distribution[idx] = ld_get_dist(context.ld, (MachineLetter)idx);
  }
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      const BonusSquare bonus =
          board_get_bonus_square(game_get_board(game), row, col);
      context.word_multipliers[row][col] =
          bonus_square_get_word_multiplier(bonus);
      context.letter_multipliers[row][col] =
          bonus_square_get_letter_multiplier(bonus);
    }
  }
  game_destroy(words_game);
  game_destroy(game);
  MoveList *move_list = move_list_create(RULES_PLAYS);
  MoveList *best_list = move_list_create(1);
  RulesEvent *events = malloc_or_die(sizeof(RulesEvent) * RULES_MAX_TURNS);
  RulesTally tally = {0};
  for (int game_idx = 0; game_idx < num_games; game_idx++) {
    const int num_events = play_random_game(&context, config, events, move_list,
                                            best_list, &tally);
    if (num_events > 0 && other_lexicon == NULL) {
      check_gcg(&context, gcg_config, events, num_events);
      check_commands(&context, command_config, events, num_events);
    }
  }
  printf("%s%s: %d games, %d turns, %d refused, %d flips (%d short), %d swaps "
         "(%d with placements), %d challenged off (%d with swaps), %d taken "
         "back, %d played out, %d ended scoreless\n",
         variant, use_wmp ? " with a wordmap" : "", num_games, tally.num_turns,
         tally.num_refused, tally.num_flips, tally.num_short_flips,
         tally.num_swaps, tally.num_swaps_with_placements, tally.num_challenges,
         tally.num_challenges_of_swaps, tally.num_unplayed,
         tally.num_played_out, tally.num_scoreless_endings);
  if (context.is_if_only) {
    assert(tally.num_flips > tally.num_short_flips);
    assert(tally.num_short_flips > 0 && tally.num_swaps_with_placements > 0);
    assert(tally.num_challenges_of_swaps > 0 && tally.num_unplayed > 0);
  }
  free(events);
  move_list_destroy(best_list);
  move_list_destroy(move_list);
  prng_destroy(context.prng);
  if (words_config != NULL) {
    config_destroy(words_config);
  }
  config_destroy(command_config);
  config_destroy(gcg_config);
  config_destroy(config);
}

void test_if_only_rules(void) {
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == RULES_CASES_BOARD_DIM) {
    test_rules_cases();
  }
  // Classic is the control: what both leave out is so in every variant.
  test_random_games("classic", false, NULL, RULES_CLASSIC_GAMES, RULES_SEED);
  test_random_games("ifonly", false, NULL, RULES_IF_ONLY_GAMES, RULES_SEED);
  test_random_games("ifonly", false, "NWL20", RULES_TWO_LEXICON_GAMES,
                    RULES_SEED);
  test_random_games("lonify", false, NULL, RULES_LONIFY_GAMES, RULES_SEED);
  test_random_games("ifonly", true, NULL, RULES_IF_ONLY_GAMES, RULES_SEED);
  test_random_games("lonify", true, NULL, RULES_LONIFY_WMP_GAMES, RULES_SEED);
}

#else

void test_if_only_rules(void) {}

#endif // MAGPIE_BIG
