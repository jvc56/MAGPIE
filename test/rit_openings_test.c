#include "rit_openings_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/board.h"
#include "../src/ent/board_layout.h"
#include "../src/ent/conversion_results.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/opening_move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/rack_info_table.h"
#include "../src/ent/validated_move.h"
#include "../src/impl/config.h"
#include "../src/impl/convert.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/rit_openings.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "opening_fixture.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void assert_openings_equal(const RackInfoTable *expected,
                                  const RackInfoTable *actual) {
  assert(rack_info_table_has_openings(actual));
  assert(actual->num_entries == expected->num_entries);
  assert(memcmp(actual->openings, expected->openings,
                (size_t)expected->num_entries * sizeof(OpeningMove)) == 0);
  const RitOpeningsInfo *want = rack_info_table_get_openings_info(expected);
  const RitOpeningsInfo *got = rack_info_table_get_openings_info(actual);
  assert(got->kwg_hash == want->kwg_hash);
  assert(got->layout_hash == want->layout_hash);
  assert(got->source_hash == want->source_hash);
  assert(got->bingo_bonus == want->bingo_bonus);
  assert(got->game_variant == want->game_variant);
  assert(strings_equal(got->label, want->label));
}

// Every rack's stored play is the play the file names, as move validation
// reads it, with the score as validation computes it.
static void assert_plays_match_fixture(const RackInfoTable *rit,
                                       const Game *game) {
  const Board *board = game_get_board(game);
  const Player *player = game_get_player(game, 0);
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    opening_fixture_draw_rack(game, opening_fixture_racks[rack_idx]);
    Move move;
    const bool found = rit_openings_get_move(rit, game, 0, &move);
    assert(found);
    char *move_string = opening_fixture_move_string(board, rack_idx);
    ErrorStack *error_stack = error_stack_create();
    ValidatedMoves *expected =
        validated_moves_create(game, 0, move_string, false, false, error_stack);
    assert(error_stack_is_empty(error_stack));
    const Move *expected_move = validated_moves_get_move(expected, 0);
    assert(compare_moves_without_equity(&move, expected_move, true) == -1);
    Rack leave;
    rack_copy(&leave, player_get_rack(player));
    Rack played;
    rack_set_dist_size_and_reset(&played, rack_get_dist_size(&leave));
    const char *tiles = opening_fixture_words[rack_idx] != NULL
                            ? opening_fixture_words[rack_idx]
                            : "BBB";
    if (tiles[0] == '\0') {
      assert(move_get_type(&move) == GAME_EVENT_PASS);
      assert(move_get_equity(&move) == EQUITY_PASS_VALUE);
    } else {
      const int num_played =
          rack_set_to_string(game_get_ld(game), &played, tiles);
      assert(num_played == (int)strlen(tiles));
      const bool subtracted = rack_subtract(&leave, &played);
      assert(subtracted);
      assert(move_get_equity(&move) ==
             move_get_score(expected_move) +
                 klv_get_leave_value(player_get_klv(player), &leave));
    }
    validated_moves_destroy(expected);
    error_stack_destroy(error_stack);
    free(move_string);
  }
}

static void test_attach_write_and_load(const OpeningsDir *openings_dir,
                                       const Game *game, RackInfoTable *rit) {
  const Board *board = game_get_board(game);
  ErrorStack *error_stack = error_stack_create();

  // The table without openings, for the byte comparison below.
  char *plain_filename =
      opening_fixture_rit_filename(openings_dir, "CSW21_ab.plain");
  rack_info_table_write_to_file(rit, plain_filename, error_stack);
  assert(error_stack_is_empty(error_stack));

  char *contents =
      opening_fixture_openings(board, OPENING_FIXTURE_RACKS, "classic",
                               OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  opening_fixture_write_file(openings_dir->openings_filename, contents);
  free(contents);
  const int attached =
      rit_openings_attach(rit, openings_dir->data_paths,
                          openings_dir->openings_filename, error_stack);
  assert(attached == OPENING_FIXTURE_RACKS);
  assert(error_stack_is_empty(error_stack));
  assert(rack_info_table_has_openings(rit));
  assert(strings_equal(rack_info_table_get_openings_info(rit)->label,
                       "CSW21_ab pooled-blended-utility 01234567"));
  assert(rit_openings_match_game(rit, game, 0));
  assert(rit_openings_match_game(rit, game, 1));
  assert_plays_match_fixture(rit, game);

  // Attaching the same file again changes nothing.
  const uint64_t source_hash =
      rack_info_table_get_openings_info(rit)->source_hash;
  const int reattached =
      rit_openings_attach(rit, openings_dir->data_paths,
                          openings_dir->openings_filename, error_stack);
  assert(reattached == OPENING_FIXTURE_RACKS);
  assert(rack_info_table_get_openings_info(rit)->source_hash == source_hash);

  // Written, then read and mapped.
  char *book_filename =
      opening_fixture_rit_filename(openings_dir, "CSW21_ab.book");
  rack_info_table_write_to_file(rit, book_filename, error_stack);
  assert(error_stack_is_empty(error_stack));
  for (int mapped = 0; mapped <= 1; mapped++) {
    RackInfoTable *loaded = rack_info_table_create(
        openings_dir->data_paths, "CSW21_ab.book", mapped == 1, error_stack);
    assert(error_stack_is_empty(error_stack));
    assert_openings_equal(rit, loaded);
    assert(rit_openings_match_game(loaded, game, 0));
    assert_plays_match_fixture(loaded, game);
    rack_info_table_destroy(loaded);
    RackInfoTable *plain = rack_info_table_create(
        openings_dir->data_paths, "CSW21_ab.plain", mapped == 1, error_stack);
    assert(error_stack_is_empty(error_stack));
    assert(!rack_info_table_has_openings(plain));
    assert(!rit_openings_match_game(plain, game, 0));
    rack_info_table_destroy(plain);
  }

  // The section only follows the table: a loader that predates it reads
  // exactly the bytes of the table without it.
  size_t plain_size = 0;
  size_t book_size = 0;
  uint8_t *plain_bytes =
      opening_fixture_read_bytes(plain_filename, &plain_size);
  uint8_t *book_bytes = opening_fixture_read_bytes(book_filename, &book_size);
  assert(book_size == plain_size + RIT_OPENINGS_HEADER_BYTES +
                          (size_t)rit->num_entries * OPENING_MOVE_BYTES);
  assert(memcmp(plain_bytes, book_bytes, plain_size) == 0);

  // A section cut short, or with a wrong magic, is refused either way.
  char *broken_filename =
      opening_fixture_rit_filename(openings_dir, "CSW21_ab.broken");
  const size_t cuts[] = {1, OPENING_MOVE_BYTES,
                         book_size - plain_size - RIT_OPENINGS_HEADER_BYTES / 2,
                         book_size - plain_size - 1};
  for (size_t cut_idx = 0; cut_idx < sizeof(cuts) / sizeof(cuts[0]);
       cut_idx++) {
    opening_fixture_write_bytes(broken_filename, book_bytes,
                                book_size - cuts[cut_idx]);
    for (int mapped = 0; mapped <= 1; mapped++) {
      const RackInfoTable *broken =
          rack_info_table_create(openings_dir->data_paths, "CSW21_ab.broken",
                                 mapped == 1, error_stack);
      assert(broken == NULL);
      assert(error_stack_top(error_stack) == ERROR_STATUS_RW_READ_ERROR);
      error_stack_reset(error_stack);
    }
  }
  book_bytes[plain_size] ^= 0xFF;
  opening_fixture_write_bytes(broken_filename, book_bytes, book_size);
  for (int mapped = 0; mapped <= 1; mapped++) {
    const RackInfoTable *broken = rack_info_table_create(
        openings_dir->data_paths, "CSW21_ab.broken", mapped == 1, error_stack);
    assert(broken == NULL);
    assert(error_stack_top(error_stack) == ERROR_STATUS_RW_READ_ERROR);
    error_stack_reset(error_stack);
  }

  free(plain_bytes);
  free(book_bytes);
  free(broken_filename);
  free(book_filename);
  free(plain_filename);
  rack_info_table_set_openings(rit, NULL, NULL);
  error_stack_destroy(error_stack);
}

// The plays are not used where the board is not empty or the rack not full.
static void test_get_move_only_on_turn_zero(const OpeningsDir *openings_dir,
                                            const Config *config,
                                            RackInfoTable *rit) {
  Game *game = config_game_create(config);
  ErrorStack *error_stack = error_stack_create();
  char *contents = opening_fixture_openings(
      game_get_board(game), OPENING_FIXTURE_RACKS, "classic",
      OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  opening_fixture_write_file(openings_dir->openings_filename, contents);
  free(contents);
  rit_openings_attach(rit, openings_dir->data_paths,
                      openings_dir->openings_filename, error_stack);
  assert(error_stack_is_empty(error_stack));

  Move move;
  opening_fixture_draw_rack(game, "AAAAAA");
  const bool found_for_short_rack = rit_openings_get_move(rit, game, 0, &move);
  assert(!found_for_short_rack);
  opening_fixture_draw_rack(game, "AAAAAAA");
  const bool found_for_full_rack = rit_openings_get_move(rit, game, 0, &move);
  assert(found_for_full_rack);
  Rack leave;
  rack_set_dist_size_and_reset(&leave, ld_get_size(game_get_ld(game)));
  play_move(&move, game, &leave);
  opening_fixture_draw_rack(game, "AAAAAAB");
  const bool found_after_a_play = rit_openings_get_move(rit, game, 0, &move);
  assert(!found_after_a_play);

  rack_info_table_set_openings(rit, NULL, NULL);
  error_stack_destroy(error_stack);
  game_destroy(game);
}

// Expects attaching `contents` to `rit` to fail without changing it.
static void assert_attach_fails(RackInfoTable *rit,
                                const OpeningsDir *openings_dir,
                                const char *contents) {
  opening_fixture_write_file(openings_dir->openings_filename, contents);
  ErrorStack *error_stack = error_stack_create();
  const int attached =
      rit_openings_attach(rit, openings_dir->data_paths,
                          openings_dir->openings_filename, error_stack);
  assert(attached == 0);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_CONVERT_MALFORMED_OPENINGS);
  assert(!rack_info_table_has_openings(rit));
  error_stack_destroy(error_stack);
}

static void test_attach_refuses_bad_files(const OpeningsDir *openings_dir,
                                          const Game *game,
                                          RackInfoTable *rit) {
  const Board *board = game_get_board(game);
  char *square = opening_fixture_start_square(board);

  // A phony, a play off the start square, tiles not on the rack, and an
  // exchange of tiles not on the rack.
  char *phony = get_formatted_string("ABBBBBB\t%s BB", square);
  char *off_start = string_duplicate("AAAAAAA\t1A AA");
  char *not_on_rack = get_formatted_string("AAAAAAA\t%s BAA", square);
  const char *bad_exchange = "AAAAAAA\t(exch B)";
  const char *bad_lines[] = {phony,
                             off_start,
                             not_on_rack,
                             bad_exchange,
                             "AAAAAAA (exch AA)",
                             "AAAAAA\t(exch AA)",
                             "AAAAAAA\t(exch AA",
                             "AAAAAAA\t(Pass)",
                             "AAAAAAA\t\t(exch AA)"};
  for (size_t line_idx = 0; line_idx < sizeof(bad_lines) / sizeof(bad_lines[0]);
       line_idx++) {
    char *contents = opening_fixture_openings(
        board, OPENING_FIXTURE_RACKS, "classic", 0, bad_lines[line_idx], NULL);
    assert_attach_fails(rit, openings_dir, contents);
    free(contents);
  }
  // An empty line, and a header line, among the plays.
  const char *misplaced_lines[] = {"", "# racks 8"};
  for (size_t line_idx = 0; line_idx < 2; line_idx++) {
    char *contents =
        opening_fixture_openings(board, OPENING_FIXTURE_RACKS - 1, "classic", 3,
                                 misplaced_lines[line_idx], NULL);
    assert_attach_fails(rit, openings_dir, contents);
    free(contents);
  }

  // A rack given twice, a count the header gets wrong, a header without the
  // variant or with an unknown one, and another format.
  char *twice = get_formatted_string("AAAAAAA\t%s AA\n", square);
  char *contents =
      opening_fixture_openings(board, OPENING_FIXTURE_RACKS + 1, "classic",
                               OPENING_FIXTURE_NO_OVERRIDE, NULL, twice);
  assert_attach_fails(rit, openings_dir, contents);
  free(contents);
  contents =
      opening_fixture_openings(board, OPENING_FIXTURE_RACKS - 1, "classic",
                               OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  assert_attach_fails(rit, openings_dir, contents);
  free(contents);
  contents = opening_fixture_openings(board, OPENING_FIXTURE_RACKS, NULL,
                                      OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  assert_attach_fails(rit, openings_dir, contents);
  free(contents);
  contents =
      opening_fixture_openings(board, OPENING_FIXTURE_RACKS, "nosuchvariant",
                               OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  assert_attach_fails(rit, openings_dir, contents);
  free(contents);
  contents = opening_fixture_openings(board, OPENING_FIXTURE_RACKS, "classic",
                                      OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  char *other_format = string_duplicate(contents);
  // "magpie-openings" becomes "magpie-openingz".
  strstr(other_format, "openings")[7] = 'z';
  assert_attach_fails(rit, openings_dir, other_format);
  free(other_format);

  // A table for another lexicon, and one too old for the section.
  rit->kwg_hash ^= 1;
  assert_attach_fails(rit, openings_dir, contents);
  rit->kwg_hash ^= 1;
  const uint8_t version = rit->version;
  rit->version = RIT_FIRST_VERSION_WITH_INPUTS - 1;
  assert_attach_fails(rit, openings_dir, contents);
  rit->version = version;

  // The good file still attaches.
  opening_fixture_write_file(openings_dir->openings_filename, contents);
  ErrorStack *error_stack = error_stack_create();
  const int attached =
      rit_openings_attach(rit, openings_dir->data_paths,
                          openings_dir->openings_filename, error_stack);
  assert(attached == OPENING_FIXTURE_RACKS);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  free(contents);

  free(twice);
  free(phony);
  free(off_start);
  free(not_on_rack);
  free(square);
  rack_info_table_set_openings(rit, NULL, NULL);
}

// A game with another bingo bonus, variant or board does not use the plays.
static void test_match_game(const OpeningsDir *openings_dir, const Game *game,
                            RackInfoTable *rit) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = opening_fixture_openings(
      game_get_board(game), OPENING_FIXTURE_RACKS, "classic",
      OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  opening_fixture_write_file(openings_dir->openings_filename, contents);
  free(contents);
  rit_openings_attach(rit, openings_dir->data_paths,
                      openings_dir->openings_filename, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(rit_openings_match_game(rit, game, 0));

  // Another bingo bonus, variant or board.
  const char *other_settings[] = {"-bb 40", "-var wordsmog",
                                  "-bdn asymmetric15"};
  for (size_t game_idx = 0;
       game_idx < sizeof(other_settings) / sizeof(other_settings[0]);
       game_idx++) {
    if (BOARD_DIM != 15 && strstr(other_settings[game_idx], "15") != NULL) {
      continue;
    }
    Config *other_config =
        opening_fixture_config_create(openings_dir, other_settings[game_idx]);
    Game *other_game = config_game_create(other_config);
    assert(!rit_openings_match_game(rit, other_game, 0));
    game_destroy(other_game);
    config_destroy(other_config);
  }
  // Another lexicon.
  char *command = get_formatted_string(
      "set -path %s -lex NWL20 -ld english_ab -k1 NWL20 -k2 NWL20",
      openings_dir->data_paths);
  Config *other_config = config_create_or_die(command);
  free(command);
  Game *other_game = config_game_create(other_config);
  assert(!rit_openings_match_game(rit, other_game, 0));
  game_destroy(other_game);
  config_destroy(other_config);

  rack_info_table_set_openings(rit, NULL, NULL);
  error_stack_destroy(error_stack);
}

static void convert_or_die(const ConversionArgs *args,
                           ConversionResults *results) {
  ErrorStack *error_stack = error_stack_create();
  convert(args, results, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    assert(0);
  }
  error_stack_destroy(error_stack);
}

static bool table_has_openings(const OpeningsDir *openings_dir,
                               const char *name) {
  ErrorStack *error_stack = error_stack_create();
  RackInfoTable *rit =
      rack_info_table_create(openings_dir->data_paths, name, true, error_stack);
  assert(error_stack_is_empty(error_stack));
  const bool has_openings = rack_info_table_has_openings(rit);
  rack_info_table_destroy(rit);
  error_stack_destroy(error_stack);
  return has_openings;
}

// klvwmp2rit attaches the lexicon's openings file when there is one, unless
// told not to, and openings2rit attaches it to a table that exists.
static void test_convert(const OpeningsDir *openings_dir, const Game *game) {
  char *contents = opening_fixture_openings(
      game_get_board(game), OPENING_FIXTURE_RACKS, "classic",
      OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  opening_fixture_write_file(openings_dir->openings_filename, contents);
  free(contents);
  ConversionResults *results = conversion_results_create();
  ConversionArgs args = {.conversion_type_string = "klvwmp2rit",
                         .data_paths = openings_dir->data_paths,
                         .input_and_output_name = "CSW21_ab.book2",
                         .ld_name = "english_ab",
                         .klv_name = "CSW21_ab",
                         .wmp_name = "CSW21_ab",
                         .num_threads = 1,
                         .skip_openings = true};
  convert_or_die(&args, results);
  assert(!table_has_openings(openings_dir, "CSW21_ab.book2"));

  // openings2rit, by default from the openings of the table's lexicon.
  const ConversionArgs attach_args = {.conversion_type_string = "openings2rit",
                                      .data_paths = openings_dir->data_paths,
                                      .input_and_output_name =
                                          "CSW21_ab.book2"};
  convert_or_die(&attach_args, results);
  assert(strstr(conversion_results_get_report(results),
                "attached 8 openings") != NULL);
  assert(table_has_openings(openings_dir, "CSW21_ab.book2"));
  convert_or_die(&attach_args, results);
  assert(strstr(conversion_results_get_report(results), "already holds") !=
         NULL);

  // An openings file that is not there is an error.
  const ConversionArgs missing_args = {.conversion_type_string = "openings2rit",
                                       .data_paths = openings_dir->data_paths,
                                       .input_and_output_name =
                                           "CSW21_ab.book2",
                                       .ld_name = "NOSUCHBOOK"};
  ErrorStack *error_stack = error_stack_create();
  convert(&missing_args, results, error_stack);
  assert(!error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  // A table built while the file is there has its plays.
  args.input_and_output_name = "CSW21_ab.built";
  args.skip_openings = false;
  convert_or_die(&args, results);
  assert(table_has_openings(openings_dir, "CSW21_ab.built"));

  conversion_results_destroy(results);
}

// Runs `command`, returning what it printed. The caller frees.
static char *exec_capturing_output(Config *config, const char *command) {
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

// The move of each printed turn `turn`, in the order played: with
// -printboards, a turn is "=== Game G, Turn T ===", the board, and the move
// on its last line. Returns how many there were, at most `capacity`.
static int printed_moves_of_turn(const char *output, int turn, char **moves,
                                 int capacity) {
  char *suffix = get_formatted_string(", Turn %d ===", turn);
  StringSplitter *lines = split_string_by_newline(output, true);
  const int num_lines = string_splitter_get_number_of_items(lines);
  int num_moves = 0;
  bool in_turn = false;
  const char *last_line = NULL;
  for (int line_idx = 0; line_idx <= num_lines; line_idx++) {
    const char *line =
        line_idx < num_lines ? string_splitter_get_item(lines, line_idx) : NULL;
    const bool header = line == NULL || has_prefix("=== Game ", line);
    if (header && in_turn && last_line != NULL) {
      assert(num_moves < capacity);
      moves[num_moves++] = string_duplicate(last_line);
    }
    if (header) {
      in_turn = line != NULL && strstr(line, suffix) != NULL;
      last_line = NULL;
    } else if (line[0] != '\0' && !has_prefix("loaded config", line) &&
               !has_prefix("seed:", line)) {
      last_line = line;
    }
  }
  string_splitter_destroy(lines);
  free(suffix);
  return num_moves;
}

enum { BOOK_GAMES = 6 };

// Autoplay plays the book on a game's first turn only: with a book of
// passes, every game's first move is a pass, and the second player, on the
// still empty board, plays its own move.
static void test_autoplay_plays_the_book(const OpeningsDir *openings_dir) {
  char *layout = board_layout_get_default_name();
  StringBuilder *book = string_builder_create();
  string_builder_add_formatted_string(
      book,
      "# format magpie-openings\n# version 1\n# lexicon CSW21_ab\n"
      "# letter_distribution english_ab\n# layout %s\n# bingo_bonus 50\n"
      "# variant classic\n# rack_size %d\n# racks %d\n"
      "# rule pooled-blended-utility\n# source_job passes\n",
      layout, RACK_SIZE, OPENING_FIXTURE_RACKS);
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    string_builder_add_formatted_string(book, "%s\tpass\n",
                                        opening_fixture_racks[rack_idx]);
  }
  free(layout);
  char *contents = string_builder_dump_and_destroy(book, NULL);
  opening_fixture_write_file(openings_dir->openings_filename, contents);
  free(contents);
  // The table config loads for CSW21_ab and its leaves, with the passes.
  ConversionResults *results = conversion_results_create();
  ConversionArgs args = {.conversion_type_string = "klvwmp2rit",
                         .data_paths = openings_dir->data_paths,
                         .input_and_output_name = "CSW21_ab.CSW21_ab",
                         .ld_name = "english_ab",
                         .klv_name = "CSW21_ab",
                         .wmp_name = "CSW21_ab",
                         .num_threads = 1};
  convert_or_die(&args, results);
  assert(table_has_openings(openings_dir, "CSW21_ab.CSW21_ab"));

  const char *settings = "-wmp true -rit true -s1 equity -s2 equity -r1 all "
                         "-r2 all -numplays 1 -threads 1 -gp false "
                         "-printboards true";
  for (int with_book = 0; with_book <= 1; with_book++) {
    char *extra = get_formatted_string("%s -book %s", settings,
                                       with_book ? "true" : "false");
    Config *config = opening_fixture_config_create(openings_dir, extra);
    free(extra);
    char *command =
        get_formatted_string("autoplay games %d -seed 11", BOOK_GAMES);
    char *output = exec_capturing_output(config, command);
    free(command);
    char *first_moves[BOOK_GAMES];
    char *second_moves[BOOK_GAMES];
    assert(printed_moves_of_turn(output, 1, first_moves, BOOK_GAMES) ==
           BOOK_GAMES);
    const int num_second =
        printed_moves_of_turn(output, 2, second_moves, BOOK_GAMES);
    assert(num_second == BOOK_GAMES);
    for (int game_idx = 0; game_idx < BOOK_GAMES; game_idx++) {
      assert(strings_equal(first_moves[game_idx], "pass") == (with_book == 1));
      assert(!strings_equal(second_moves[game_idx], "pass"));
      free(first_moves[game_idx]);
      free(second_moves[game_idx]);
    }
    free(output);
    config_destroy(config);
  }

  // A table without openings, or none at all, is refused.
  args.skip_openings = true;
  convert_or_die(&args, results);
  const char *refusals[] = {"-wmp true -rit true -book1 true",
                            "-wmp true -rit false -book2 true"};
  for (size_t refusal_idx = 0; refusal_idx < 2; refusal_idx++) {
    Config *config =
        opening_fixture_config_create(openings_dir, refusals[refusal_idx]);
    assert_config_exec_status(config, "autoplay games 1 -threads 1",
                              ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);
    config_destroy(config);
  }
  conversion_results_destroy(results);
}

void test_rit_openings(void) {
  OpeningsDir openings_dir;
  openings_dir_create(&openings_dir);
  Config *config = opening_fixture_config_create(&openings_dir, "");
  Game *game = config_game_create(config);
  RackInfoTable *rit = opening_fixture_make_table(&openings_dir, game);
  test_attach_write_and_load(&openings_dir, game, rit);
  test_get_move_only_on_turn_zero(&openings_dir, config, rit);
  test_attach_refuses_bad_files(&openings_dir, game, rit);
  test_match_game(&openings_dir, game, rit);
  test_convert(&openings_dir, game);
  test_autoplay_plays_the_book(&openings_dir);
  rack_info_table_destroy(rit);
  game_destroy(game);
  config_destroy(config);
  openings_dir_destroy(&openings_dir);
}
