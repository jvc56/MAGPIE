#include "opening_fixture.h"

#include "../src/compat/cfile.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/board.h"
#include "../src/ent/board_layout.h"
#include "../src/ent/conversion_results.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/kwg.h"
#include "../src/ent/player.h"
#include "../src/ent/rack_info_table.h"
#include "../src/ent/wmp.h"
#include "../src/impl/config.h"
#include "../src/impl/convert.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/rack_draw.h"
#include "../src/impl/rack_info_table_maker.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const opening_fixture_racks[OPENING_FIXTURE_RACKS] = {
    "AAAAAAA", "AAAAAAB", "AAAAABB", "AAAABBB",
    "AAABBBB", "AABBBBB", "ABBBBBB", "BBBBBBB"};

// The word each rack plays, or NULL for the exchange of three B's, or "" for
// a pass.
const char *const opening_fixture_words[OPENING_FIXTURE_RACKS] = {
    "AA", "BAA", "ABA", "BABA", "BABA", "", "AB", NULL};

// "8H" on the standard 15x15 board: the start square, across.
char *opening_fixture_start_square(const Board *board) {
  return get_formatted_string("%d%c", board_get_start_coord(board, 0) + 1,
                              'A' + board_get_start_coord(board, 1));
}

// The rack's play as an openings file writes it.
char *opening_fixture_play(const Board *board, int rack_idx) {
  if (opening_fixture_words[rack_idx] == NULL) {
    return string_duplicate("(exch BBB)");
  }
  if (opening_fixture_words[rack_idx][0] == '\0') {
    return string_duplicate("pass");
  }
  char *square = opening_fixture_start_square(board);
  char *play =
      get_formatted_string("%s %s", square, opening_fixture_words[rack_idx]);
  free(square);
  return play;
}

// The rack's play as move validation reads it.
char *opening_fixture_move_string(const Board *board, int rack_idx) {
  if (opening_fixture_words[rack_idx] == NULL) {
    return string_duplicate("ex BBB");
  }
  return opening_fixture_play(board, rack_idx);
}

// An openings file for the fixture. `override_idx`'s line, unless it is
// OPENING_FIXTURE_NO_OVERRIDE, is `override_line` instead (nothing when that is
// NULL); `extra` follows the plays; `variant` NULL leaves out the variant.
char *opening_fixture_openings(const Board *board, int header_racks,
                               const char *variant, int override_idx,
                               const char *override_line, const char *extra) {
  char *layout = board_layout_get_default_name();
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "# format magpie-openings\n# version 1\n# lexicon CSW21_ab\n"
      "# letter_distribution english_ab\n# layout %s\n# bingo_bonus 50\n",
      layout);
  if (variant != NULL) {
    string_builder_add_formatted_string(sb, "# variant %s\n", variant);
  }
  string_builder_add_formatted_string(
      sb,
      "# rack_size %d\n# racks %d\n# rule pooled-blended-utility\n"
      "# source_job 0123456789abcdef\n# source_title an unread key\n",
      RACK_SIZE, header_racks);
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    if (rack_idx == override_idx) {
      if (override_line != NULL) {
        string_builder_add_formatted_string(sb, "%s\n", override_line);
      }
      continue;
    }
    char *play = opening_fixture_play(board, rack_idx);
    string_builder_add_formatted_string(sb, "%s\t%s\n",
                                        opening_fixture_racks[rack_idx], play);
    free(play);
  }
  if (extra != NULL) {
    string_builder_add_string(sb, extra);
  }
  free(layout);
  return string_builder_dump_and_destroy(sb, NULL);
}

void opening_fixture_write_file(const char *filename, const char *contents) {
  ErrorStack *error_stack = error_stack_create();
  write_string_to_file(filename, "wb", contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
}

// The whole file, and its size in `size`.
uint8_t *opening_fixture_read_bytes(const char *filename, size_t *size) {
  FILE *stream = fopen_or_die(filename, "rb");
  long length = -1;
  if (fseek(stream, 0, SEEK_END) == 0) {
    length = ftell(stream);
  }
  const bool rewound = length >= 0 && fseek(stream, 0, SEEK_SET) == 0;
  const size_t byte_count = length >= 0 ? (size_t)length : 0;
  uint8_t *bytes = malloc_or_die(byte_count + 1);
  const bool read =
      rewound && fread(bytes, 1, byte_count, stream) == byte_count;
  const bool closed = fclose(stream) == 0;
  assert(read && closed);
  *size = byte_count;
  return bytes;
}

void opening_fixture_write_bytes(const char *filename, const uint8_t *bytes,
                                 size_t size) {
  FILE *stream = fopen_or_die(filename, "wb");
  const bool written = fwrite(bytes, 1, size, stream) == size;
  const bool closed = fclose(stream) == 0;
  assert(written && closed);
}

void openings_dir_create(OpeningsDir *openings_dir) {
  openings_dir->dir =
      test_platform_make_temporary_directory("magpie_rit_openings");
  char *lexica = get_formatted_string("%s/lexica", openings_dir->dir);
  char *books = get_formatted_string("%s/books", openings_dir->dir);
  const bool made = cfile_mkdir(lexica) == 0 && cfile_mkdir(books) == 0;
  assert(made);
  free(lexica);
  free(books);
  openings_dir->data_paths =
      get_formatted_string("%s:%s", openings_dir->dir, DEFAULT_TEST_DATA_PATH);
  openings_dir->openings_filename =
      get_formatted_string("%s/books/CSW21_ab.openings.tsv", openings_dir->dir);
  const ConversionArgs args = {.conversion_type_string = "dawg2wordmap",
                               .data_paths = openings_dir->data_paths,
                               .input_and_output_name = "CSW21_ab",
                               .ld_name = "english_ab",
                               .num_threads = 1};
  ConversionResults *results = conversion_results_create();
  ErrorStack *error_stack = error_stack_create();
  convert(&args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  conversion_results_destroy(results);
}

// A config for CSW21_ab on english_ab, with `extra` settings.
Config *opening_fixture_config_create(const OpeningsDir *openings_dir,
                                      const char *extra) {
  char *command = get_formatted_string(
      "set -path %s -lex CSW21_ab -ld english_ab -k1 CSW21_ab -k2 CSW21_ab %s",
      openings_dir->data_paths, extra);
  Config *config = config_create_or_die(command);
  free(command);
  return config;
}

void openings_dir_destroy(OpeningsDir *openings_dir) {
  test_platform_remove_directory_tree(openings_dir->dir);
  free(openings_dir->dir);
  free(openings_dir->data_paths);
  free(openings_dir->openings_filename);
}

char *opening_fixture_rit_filename(const OpeningsDir *openings_dir,
                                   const char *name) {
  return get_formatted_string("%s/lexica/%s.rit", openings_dir->dir, name);
}

// The english_ab table for CSW21_ab and its leaves, without openings.
RackInfoTable *opening_fixture_make_table(const OpeningsDir *openings_dir,
                                          const Game *game) {
  const Player *player = game_get_player(game, 0);
  WMP *wmp = wmp_create_or_die(openings_dir->data_paths, "CSW21_ab");
  RackInfoTable *rit = make_rack_info_table(player_get_klv(player), wmp,
                                            game_get_ld(game), 1, 1);
  wmp_destroy(wmp);
  rit->kwg_hash = kwg_get_hash(player_get_kwg(player));
  rit->klv_hash = klv_get_hash(player_get_klv(player));
  assert(rit->version >= RIT_FIRST_VERSION_WITH_INPUTS);
  assert(!rack_info_table_has_openings(rit));
  return rit;
}

void opening_fixture_draw_rack(const Game *game, const char *rack_string) {
  return_rack_to_bag(game, 0);
  const int drawn = draw_rack_string_from_bag(game, 0, rack_string);
  assert(drawn == (int)strlen(rack_string));
}

char *opening_fixture_exec(Config *config, const char *command) {
  FILE *captured = tmpfile();
  assert(captured != NULL);
  io_set_stream_out(captured);
  load_and_exec_config_or_die(config, command);
  io_reset_stream_out();
  const bool rewound = fseek(captured, 0, SEEK_SET) == 0;
  assert(rewound);
  ErrorStack *error_stack = error_stack_create();
  // Reads the stream and closes it.
  char *output =
      get_string_from_file_handle(captured, "(captured)", error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return output;
}
