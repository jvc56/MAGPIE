#include "board_layout_files_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/cmd_api_defs.h"
#include "../src/def/multiplier_defs.h"
#include "../src/impl/engine_dispatch.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_platform.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

// Bricks at 8A and 8O, a quadruple word at the start and a quadruple letter
// beside it, and an off-center start: the squares the app's editor paints.
enum {
  LAYOUT_TEST_ROW = 7,
  LAYOUT_TEST_START_COL = 6,
};

// The layout file's text, with `start_square` on the start.
static char *layout_text(const char *start, char start_square) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, start);
  for (int row = 0; row < BOARD_DIM; row++) {
    string_builder_add_char(sb, '\n');
    for (int col = 0; col < BOARD_DIM; col++) {
      char square = ' ';
      if (row == LAYOUT_TEST_ROW && (col == 0 || col == BOARD_DIM - 1)) {
        square = '#';
      } else if (row == LAYOUT_TEST_ROW && col == LAYOUT_TEST_START_COL) {
        square = start_square;
      } else if (row == LAYOUT_TEST_ROW && col == LAYOUT_TEST_START_COL + 1) {
        square = '^';
      }
      string_builder_add_char(sb, square);
    }
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

static char *get_board_of(char square) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, "7, 7");
  for (int row = 0; row < BOARD_DIM; row++) {
    string_builder_add_char(sb, '\n');
    for (int col = 0; col < BOARD_DIM; col++) {
      string_builder_add_char(sb, square);
    }
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

static char *save_request(const char *name, const char *text) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, "{\"id\":1,\"type\":\"saveLayout\",\"name\":");
  string_builder_add_json_string(sb, name);
  string_builder_add_string(sb, ",\"text\":");
  string_builder_add_json_string(sb, text);
  string_builder_add_char(sb, '}');
  return string_builder_dump_and_destroy(sb, NULL);
}

static void assert_reply(MagpieEngine *engine, const char *request,
                         const char *text, bool has) {
  char *reply = magpie_engine_request(engine, request);
  if (has_substring(reply, text) != has) {
    log_fatal("the reply to %s %s %s: %s", request, has ? "lacks" : "has", text,
              reply);
  }
  free(reply);
}

static void assert_save(MagpieEngine *engine, const char *name,
                        const char *text, const char *expected) {
  char *request = save_request(name, text);
  assert_reply(engine, request, expected, true);
  free(request);
}

// Commits 8G QI on the layout `name` (or none), whose Q is on the start.
static char *commit_request(const char *name) {
  char *pragma = name ? get_formatted_string("#board-layout %s\\n", name)
                      : string_duplicate("");
  char *request = get_formatted_string(
      "{\"id\":2,\"type\":\"game\",\"action\":\"commit\",\"lexicon\":\"CSW21\","
      "\"eventIndex\":0,\"rack\":\"QIAAAAA\",\"move\":\"8G QI\",\"gcg\":"
      "\"#character-encoding UTF-8\\n#lexicon CSW21\\n%s#player1 a A\\n"
      "#player2 b B\\n\"}",
      pragma);
  free(pragma);
  return request;
}

void test_board_layout_files(void) {
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM != DEFAULT_BOARD_DIM) {
    return;
  }
  char *folder = test_platform_make_temporary_directory("magpie_layouts_");
  char *data_paths = get_formatted_string("%s:data:testdata", folder);
  MagpieEngine *engine = magpie_engine_create(data_paths);
  const char *list = "{\"id\":3,\"type\":\"layouts\"}";
  assert_reply(engine, list, "\"name\":\"standard15\",\"start\":[7,7]", true);
  assert_reply(engine, list, "\"builtIn\":true", true);
  assert_reply(engine, list, "\"name\":\"mine\"", false);
  // For another board size.
  assert_reply(engine, list, "standard21", false);

  char *quadruple_word = layout_text("7, 6", '~');
  assert_save(engine, "mine", quadruple_word, "{\"id\":1}");
  assert_reply(engine, list, "\"name\":\"mine\",\"start\":[7,6]", true);
  assert_reply(engine, list, "\"#     ~^      #\"", true);

  // Q on the quadruple word and I on the quadruple letter: (10 + 4) * 4.
  char *on_mine = commit_request("mine");
  char *on_standard = commit_request(NULL);
  assert_reply(engine, on_mine, "\"score\":56", true);
  assert_reply(engine, on_mine, "\"layout\":{\"name\":\"mine\"", true);
  assert_reply(engine, on_mine, "#board-layout mine", true);
  // A game that names none is on the standard board, whatever came before.
  assert_reply(engine, on_standard, "\"score\":22", true);
  assert_reply(engine, on_standard, "\"layout\"", false);

  // Opening a game on another board than the last keeps what its GCG says.
  const char *open_on_mine =
      "{\"id\":5,\"type\":\"game\",\"action\":\"import\",\"lexicon\":\"CSW21\","
      "\"gcg\":\"#character-encoding UTF-8\\n#lexicon CSW21\\n"
      "#board-layout mine\\n#player1 ann Ann Lee\\n#player2 bob Bob Ray\\n"
      ">ann: AAAAAIQ 8G QI +56 56\\n\"}";
  assert_reply(engine, on_standard, "\"score\":22", true);
  assert_reply(engine, open_on_mine, "Ann Lee", true);
  assert_reply(engine, on_standard, "\"score\":22", true);
  assert_reply(engine, open_on_mine, "#board-layout mine", true);
  assert_reply(engine, on_standard, "\"score\":22", true);
  assert_reply(engine, open_on_mine, "unrecognized player", false);

  // Edited, the games on it take it as it now is.
  assert_reply(engine, on_mine, "\"score\":56", true);
  char *no_bonus = layout_text("7, 6", ' ');
  assert_save(engine, "mine", no_bonus, "{\"id\":1}");
  assert_reply(engine, on_mine, "\"score\":14", true);

  // The names and layouts that can't be saved leave what was there.
  assert_save(engine, "standard15", no_bonus, "MAGPIE's own");
  assert_save(engine, "CrosswordGame", no_bonus, "MAGPIE's own");
  assert_save(engine, "../mine", no_bonus, "letters, digits");
  assert_save(engine, "mine.txt", no_bonus, "letters, digits");
  assert_save(engine, "", no_bonus, "letters, digits");
  assert_save(engine, "mine", "7, 7\nshort", "\"error\":");
  // Saved by a MAGPIE that took it, a layout that multiplies a tile by too much
  // is listed with the reason, and can be replaced or deleted.
  if (MAX_TILE_MULTIPLIER == UINT8_MAX) {
    char *quadruple_words = get_board_of('~');
    const char *reason = ": rows 1-15 (";
    assert_save(engine, "mine", quadruple_words, reason);
    assert_reply(engine, list, "\"problem\"", false);
    char *path = get_formatted_string("%s/layouts/old.txt", folder);
    ErrorStack *error_stack = error_stack_create();
    write_string_to_file(path, "w", quadruple_words, error_stack);
    assert(error_stack_is_empty(error_stack));
    error_stack_destroy(error_stack);
    free(path);
    free(quadruple_words);
    assert_reply(engine, list, "\"name\":\"old\"", true);
    assert_reply(engine, list, reason, true);
    char *on_old = commit_request("old");
    assert_reply(engine, on_old, reason, true);
    free(on_old);
    assert_save(engine, "old", no_bonus, "{\"id\":1}");
    assert_reply(engine, list, "\"problem\"", false);
    assert_reply(engine,
                 "{\"id\":4,\"type\":\"deleteLayout\",\"name\":\"old\"}",
                 "\"error\"", false);
  }
  char *bricked_start = layout_text("7, 6", '#');
  assert_save(engine, "mine", bricked_start, "start square");
  assert_reply(engine, on_mine, "\"score\":14", true);

  const char *delete_request =
      "{\"id\":4,\"type\":\"deleteLayout\",\"name\":\"mine\"}";
  assert_reply(engine, delete_request, "{\"id\":4}", true);
  assert_reply(engine, delete_request, "\"error\":", true);
  assert_reply(engine, list, "\"name\":\"mine\"", false);
  assert_reply(engine, on_mine, "\"error\":", true);
  assert_reply(engine, on_standard, "\"score\":22", true);
  assert_reply(engine,
               "{\"id\":4,\"type\":\"deleteLayout\",\"name\":\"standard15\"}",
               "MAGPIE's own", true);

  free(bricked_start);
  free(no_bonus);
  free(on_standard);
  free(on_mine);
  free(quadruple_word);
  magpie_engine_destroy(engine);
  test_platform_remove_directory_tree(folder);
  free(data_paths);
  free(folder);
}
