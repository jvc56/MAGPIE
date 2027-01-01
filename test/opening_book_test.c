#include "opening_book_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/board_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/board.h"
#include "../src/ent/board_layout.h"
#include "../src/ent/conversion_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/opening_book.h"
#include "../src/ent/opening_move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/validated_move.h"
#include "../src/impl/config.h"
#include "../src/impl/contribute.h"
#include "../src/impl/convert.h"
#include "../src/impl/opening_book_builder.h"
#include "../src/util/io_util.h"
#include "../src/util/json.h"
#include "../src/util/string_util.h"
#include "opening_fixture.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The pooled fixture gives each english_ab rack two plays: the openings
// fixture's play first, then a pass (or, for the rack whose best play is a
// pass, an exchange of one B), with statistics made up from the rack and
// play indexes.
enum {
  FIXTURE_MOVES = 2,
  // Every full rack of the english distribution, which has two blanks.
  ENGLISH_FULL_RACKS = 3199724,
};

#define POOLED_HEADER_FORMAT                                                   \
  "{\"format\":\"magpie-pooled-openings\",\"version\":1,"                      \
  "\"lexicon\":\"CSW21_ab\",\"rule\":\"pooled-blended-utility\","              \
  "\"source_export_sha256\":\"00\",\"job\":{\"job\":{"                         \
  "\"letter_distribution\":\"english_ab\",\"layout\":\"%s\","                  \
  "\"variant\":\"classic\",\"bingo_bonus\":50,\"title\":\"fixture\"},"         \
  "\"opening_racks\":{\"rack_size\":%d,\"total_racks\":%d},"                   \
  "\"players\":[{\"num_plies\":5}]}}"

typedef struct FixtureStats {
  uint32_t iterations;
  double win_pct;
  double utility;
  double equity;
  double ply_scores[OPENING_BOOK_PLIES];
  double ply_bingo_pcts[OPENING_BOOK_PLIES];
  int votes;
} FixtureStats;

static FixtureStats fixture_stats(int rack_idx, int move_idx, bool is_pass) {
  FixtureStats stats;
  stats.iterations = 1000 + 37 * (uint32_t)rack_idx + (uint32_t)move_idx;
  stats.win_pct = 40.0 + rack_idx * 1.234567 - move_idx * 3.3;
  stats.utility = 0.4 + rack_idx * 0.0123457 - move_idx * 0.05;
  stats.equity = is_pass ? -1000.0 : 10.125 + rack_idx - move_idx * 2.5;
  stats.ply_scores[0] = 20.0 + rack_idx * 0.333;
  stats.ply_scores[1] = 30.25 + rack_idx;
  stats.ply_bingo_pcts[0] = 5.5 + rack_idx;
  stats.ply_bingo_pcts[1] = 12.0 + rack_idx * 0.77;
  stats.votes = move_idx == 0 ? 2 : 0;
  return stats;
}

// The rack's play `move_idx` as the pooled file writes it.
static char *fixture_book_play(const Board *board, int rack_idx, int move_idx) {
  if (move_idx == 0) {
    return opening_fixture_play(board, rack_idx);
  }
  if (opening_fixture_words[rack_idx] != NULL &&
      opening_fixture_words[rack_idx][0] == '\0') {
    return string_duplicate("(exch B)");
  }
  return string_duplicate("pass");
}

// The same play as move validation reads it.
static char *fixture_book_move_string(const Board *board, int rack_idx,
                                      int move_idx) {
  char *play = fixture_book_play(board, rack_idx, move_idx);
  if (strings_equal(play, "(exch B)")) {
    free(play);
    return string_duplicate("ex B");
  }
  if (move_idx == 0) {
    free(play);
    return opening_fixture_move_string(board, rack_idx);
  }
  return play;
}

// Sets `move` to the rack's play `move_idx`, validated in `game`.
static void fixture_book_move(const Game *game, int rack_idx, int move_idx,
                              Move *move) {
  opening_fixture_draw_rack(game, opening_fixture_racks[rack_idx]);
  char *move_string =
      fixture_book_move_string(game_get_board(game), rack_idx, move_idx);
  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *validated =
      validated_moves_create(game, 0, move_string, false, false, error_stack);
  assert(error_stack_is_empty(error_stack));
  move_copy(move, validated_moves_get_move(validated, 0));
  validated_moves_destroy(validated);
  error_stack_destroy(error_stack);
  free(move_string);
}

static char *fixture_rack_line(const Game *game, int rack_idx) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "{\"rack\":\"%s\",\"sims\":2,\"top_votes\":2,\"runner_up_votes\":0,"
      "\"no_consensus\":%s,\"vote_top\":\"x\",\"ranked\":%d,\"moves\":[",
      opening_fixture_racks[rack_idx], rack_idx == 3 ? "true" : "false",
      20 + rack_idx);
  for (int move_idx = 0; move_idx < FIXTURE_MOVES; move_idx++) {
    Move move;
    fixture_book_move(game, rack_idx, move_idx, &move);
    const bool is_pass = move_get_type(&move) == GAME_EVENT_PASS;
    const FixtureStats stats = fixture_stats(rack_idx, move_idx, is_pass);
    char *play = fixture_book_play(game_get_board(game), rack_idx, move_idx);
    string_builder_add_formatted_string(
        sb,
        "%s{\"move\":\"%s\",\"score\":%d,\"equity\":%.3f,\"iterations\":%u,"
        "\"win_pct\":%.9f,\"utility\":%.9f,\"votes\":%d,"
        "\"plies\":[[%.9f,%.9f],[%.9f,%.9f]]}",
        move_idx > 0 ? "," : "", play, equity_to_int(move_get_score(&move)),
        stats.equity, stats.iterations, stats.win_pct, stats.utility,
        stats.votes, stats.ply_scores[0], stats.ply_bingo_pcts[0],
        stats.ply_scores[1], stats.ply_bingo_pcts[1]);
    free(play);
  }
  string_builder_add_string(sb, "]}");
  return string_builder_dump_and_destroy(sb, NULL);
}

// A pooled file for the fixture: the header with `total_racks`, then every
// rack but `skip_idx` (OPENING_FIXTURE_NO_OVERRIDE skips none), then
// `extra`.
static char *pooled_fixture(const Game *game, int total_racks, int skip_idx,
                            const char *extra) {
  char *layout = board_layout_get_default_name();
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(sb, POOLED_HEADER_FORMAT "\n", layout,
                                      RACK_SIZE, total_racks);
  free(layout);
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    if (rack_idx == skip_idx) {
      continue;
    }
    char *line = fixture_rack_line(game, rack_idx);
    string_builder_add_formatted_string(sb, "%s\n", line);
    free(line);
  }
  if (extra != NULL) {
    string_builder_add_string(sb, extra);
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

static char *pooled_filename(const OpeningsDir *openings_dir) {
  return get_formatted_string("%s/books/CSW21_ab.pooled.jsonl",
                              openings_dir->dir);
}

static char *book_filename(const OpeningsDir *openings_dir) {
  return get_formatted_string("%s/books/CSW21_ab.obk", openings_dir->dir);
}

static int build_book(const OpeningsDir *openings_dir, const char *contents,
                      ErrorStack *error_stack) {
  char *pooled = pooled_filename(openings_dir);
  char *book = book_filename(openings_dir);
  opening_fixture_write_file(pooled, contents);
  (void)remove(book);
  const int num_racks =
      opening_book_build(openings_dir->data_paths, pooled, book, error_stack);
  free(book);
  free(pooled);
  return num_racks;
}

static OpeningBook *load_book(const OpeningsDir *openings_dir) {
  ErrorStack *error_stack = error_stack_create();
  OpeningBook *book =
      opening_book_create(openings_dir->data_paths, "CSW21_ab", error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(book != NULL);
  error_stack_destroy(error_stack);
  return book;
}

// Within half of a stored unit, give or take the rounding of decimal input.
static bool within(double actual, double expected, double half_unit) {
  return fabs(actual - expected) <= half_unit * (1.0 + 1e-6);
}

// Every rank's rack ranks back to it, so ranking is a bijection between the
// full racks and their ranks.
static void assert_ranks_round_trip(const char *ld_name, uint64_t num_racks) {
  ErrorStack *error_stack = error_stack_create();
  LetterDistribution *ld =
      ld_create(DEFAULT_TEST_DATA_PATH, ld_name, error_stack);
  assert(error_stack_is_empty(error_stack));
  OpeningBookRanker ranker;
  opening_book_ranker_init(&ranker, ld);
  assert(opening_book_ranker_get_num_racks(&ranker) == num_racks);
  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_get_size(ld));
  for (uint32_t rank = 0; rank < num_racks; rank++) {
    opening_book_ranker_unrank(&ranker, rank, &rack);
    uint32_t ranked = UINT32_MAX;
    const bool is_full = opening_book_ranker_rank(&ranker, &rack, &ranked);
    assert(is_full);
    assert(ranked == rank);
  }
  ld_destroy(ld);
  error_stack_destroy(error_stack);
}

static void test_ranker(void) {
  // english_ab's racks rank in order of their tiles: AAAAAAA first.
  assert_ranks_round_trip("english_ab", OPENING_FIXTURE_RACKS);
  if (RACK_SIZE == 7) {
    assert_ranks_round_trip("english", ENGLISH_FULL_RACKS);
  }
  ErrorStack *error_stack = error_stack_create();
  LetterDistribution *ld =
      ld_create(DEFAULT_TEST_DATA_PATH, "english_ab", error_stack);
  assert(error_stack_is_empty(error_stack));
  OpeningBookRanker ranker;
  opening_book_ranker_init(&ranker, ld);
  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_get_size(ld));
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    rack_set_to_string(ld, &rack, opening_fixture_racks[rack_idx]);
    uint32_t rank = UINT32_MAX;
    const bool is_full = opening_book_ranker_rank(&ranker, &rack, &rank);
    assert(is_full);
    assert(rank == (uint32_t)rack_idx);
  }
  // A short rack, and one with more of a letter than the bag holds.
  rack_set_to_string(ld, &rack, "AABB");
  uint32_t rank = 0;
  const bool short_rack_ranks = opening_book_ranker_rank(&ranker, &rack, &rank);
  assert(!short_rack_ranks);
  rack_reset(&rack);
  rack_add_letters(&rack, ld_hl_to_ml(ld, "B"),
                   ld_get_dist(ld, ld_hl_to_ml(ld, "B")) + 1);
  rack_add_letters(&rack, ld_hl_to_ml(ld, "A"),
                   RACK_SIZE - rack_get_total_letters(&rack));
  if (rack_get_total_letters(&rack) == RACK_SIZE) {
    const bool too_many_ranks = opening_book_ranker_rank(&ranker, &rack, &rank);
    assert(!too_many_ranks);
  }
  ld_destroy(ld);
  error_stack_destroy(error_stack);
}

// Every record holds what the fixture wrote, to the precision of its
// fields.
static void assert_book_matches_fixture(const OpeningBook *book,
                                        const Game *game, int skip_idx) {
  const double pct_unit = 100.0 / OPENING_BOOK_FIXED_MAX;
  const double utility_unit = 1.0 / OPENING_BOOK_FIXED_MAX;
  const double score_unit = 1.0 / OPENING_BOOK_SCORE_UNITS;
  const LetterDistribution *ld = game_get_ld(game);
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    opening_fixture_draw_rack(game, opening_fixture_racks[rack_idx]);
    const OpeningBookRecord *record = opening_book_lookup(
        book, ld, player_get_rack(game_get_player(game, 0)));
    if (rack_idx == skip_idx) {
      assert(record == NULL);
      continue;
    }
    assert(record != NULL);
    assert(opening_book_record_get_num_moves(record) == FIXTURE_MOVES);
    assert(opening_book_record_get_num_sims(record) == 2);
    assert(opening_book_record_get_top_votes(record) == 2);
    assert(opening_book_record_get_runner_up_votes(record) == 0);
    assert(opening_book_record_has_no_consensus(record) == (rack_idx == 3));
    assert(opening_book_record_get_num_ranked(record) == 20 + rack_idx);
    for (int move_idx = 0; move_idx < FIXTURE_MOVES; move_idx++) {
      Move expected;
      fixture_book_move(game, rack_idx, move_idx, &expected);
      const OpeningBookMove *book_move =
          opening_book_record_get_move(record, move_idx);
      Move decoded;
      const bool decodes = opening_move_decode(
          opening_book_move_get_opening(book_move), &decoded);
      assert(decodes);
      assert(compare_moves_without_equity(&decoded, &expected, true) == -1);
      const bool is_pass = move_get_type(&expected) == GAME_EVENT_PASS;
      const FixtureStats stats = fixture_stats(rack_idx, move_idx, is_pass);
      assert(opening_book_move_get_iterations(book_move) == stats.iterations);
      assert(within(opening_book_move_get_win_pct(book_move), stats.win_pct,
                    pct_unit / 2));
      assert(within(opening_book_move_get_utility(book_move), stats.utility,
                    utility_unit / 2));
      assert(opening_book_move_get_equity(book_move) ==
             double_to_equity(stats.equity));
      for (int ply_idx = 0; ply_idx < OPENING_BOOK_PLIES; ply_idx++) {
        assert(within(opening_book_move_get_ply_score(book_move, ply_idx),
                      stats.ply_scores[ply_idx], score_unit / 2));
        assert(within(opening_book_move_get_ply_bingo_pct(book_move, ply_idx),
                      stats.ply_bingo_pcts[ply_idx], pct_unit / 2));
      }
      assert(opening_book_move_get_votes(book_move) == stats.votes);
    }
  }
}

static void test_build_and_load(const OpeningsDir *openings_dir,
                                const Game *game) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = pooled_fixture(game, OPENING_FIXTURE_RACKS,
                                  OPENING_FIXTURE_NO_OVERRIDE, NULL);
  const int built = build_book(openings_dir, contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(built == OPENING_FIXTURE_RACKS);

  OpeningBook *book = load_book(openings_dir);
  const OpeningBookInfo *info = opening_book_get_info(book);
  assert(info->num_racks == OPENING_FIXTURE_RACKS);
  assert(info->num_present == OPENING_FIXTURE_RACKS);
  assert(info->bingo_bonus == game_get_bingo_bonus(game));
  assert(info->source_hash != 0);
  assert(strings_equal(opening_book_get_name(book), "CSW21_ab"));
  // The settings are the header line.
  const char *newline = strchr(contents, '\n');
  assert(newline != NULL);
  assert(strlen(opening_book_get_settings(book)) ==
         (size_t)(newline - contents));
  assert(strncmp(opening_book_get_settings(book), contents,
                 (size_t)(newline - contents)) == 0);
  assert(opening_book_matches_game(book, game, 0));
  assert(opening_book_matches_game(book, game, 1));
  assert_book_matches_fixture(book, game, OPENING_FIXTURE_NO_OVERRIDE);
  assert(opening_book_get_record(book, OPENING_FIXTURE_RACKS) == NULL);
  opening_book_destroy(book);
  free(contents);

  // A job that left out a rack: its record has no plays.
  contents = pooled_fixture(game, OPENING_FIXTURE_RACKS - 1, 4, NULL);
  const int built_without_one = build_book(openings_dir, contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(built_without_one == OPENING_FIXTURE_RACKS - 1);
  free(contents);
  book = load_book(openings_dir);
  assert(opening_book_get_info(book)->num_present == OPENING_FIXTURE_RACKS - 1);
  assert_book_matches_fixture(book, game, 4);
  opening_book_destroy(book);
  error_stack_destroy(error_stack);
}

static void assert_build_fails(const OpeningsDir *openings_dir,
                               const char *contents) {
  ErrorStack *error_stack = error_stack_create();
  const int built = build_book(openings_dir, contents, error_stack);
  assert(built == 0);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_CONVERT_MALFORMED_OPENINGS);
  char *book = book_filename(openings_dir);
  assert(!cfile_access(book, CFILE_ACCESS_EXISTS));
  free(book);
  error_stack_destroy(error_stack);
}

// The fixture with the first occurrence of `from` in rack `rack_idx`'s line
// replaced by `to`.
static char *pooled_with_edit(const Game *game, int rack_idx, const char *from,
                              const char *to) {
  char *line = fixture_rack_line(game, rack_idx);
  const char *found = strstr(line, from);
  assert(found != NULL);
  char *edited = get_formatted_string("%.*s%s%s\n", (int)(found - line), line,
                                      to, found + strlen(from));
  char *contents =
      pooled_fixture(game, OPENING_FIXTURE_RACKS, rack_idx, edited);
  free(edited);
  free(line);
  return contents;
}

static void test_build_refuses_bad_files(const OpeningsDir *openings_dir,
                                         const Game *game) {
  // A rack given twice.
  char *line = fixture_rack_line(game, 2);
  char *twice = get_formatted_string("%s\n", line);
  free(line);
  char *contents = pooled_fixture(game, OPENING_FIXTURE_RACKS, 1, twice);
  free(twice);
  assert_build_fails(openings_dir, contents);
  free(contents);

  // More or fewer racks than the job's total.
  contents = pooled_fixture(game, OPENING_FIXTURE_RACKS, 1, NULL);
  assert_build_fails(openings_dir, contents);
  free(contents);
  contents = pooled_fixture(game, OPENING_FIXTURE_RACKS - 1,
                            OPENING_FIXTURE_NO_OVERRIDE, NULL);
  assert_build_fails(openings_dir, contents);
  free(contents);

  // A play that is not a word, a wrong score, a statistic out of range, a
  // rack that is not full, and a line that is not JSON.
  char *square = opening_fixture_start_square(game_get_board(game));
  char *play = get_formatted_string("\"%s AA\"", square);
  char *phony = get_formatted_string("\"%s BB\"", square);
  contents = pooled_with_edit(game, 0, play, phony);
  assert_build_fails(openings_dir, contents);
  free(contents);
  free(phony);
  free(play);
  free(square);
  contents = pooled_with_edit(game, 0, "\"score\":", "\"score\":1");
  assert_build_fails(openings_dir, contents);
  free(contents);
  contents = pooled_with_edit(game, 0, "\"win_pct\":", "\"win_pct\":1");
  assert_build_fails(openings_dir, contents);
  free(contents);
  contents = pooled_with_edit(game, 0, "\"utility\":", "\"utility\":-");
  assert_build_fails(openings_dir, contents);
  free(contents);
  contents = pooled_with_edit(game, 0, "\"AAAAAAA\"", "\"AAAAAA\"");
  assert_build_fails(openings_dir, contents);
  free(contents);
  contents = pooled_fixture(game, OPENING_FIXTURE_RACKS, 1, "{\"rack\":\n");
  assert_build_fails(openings_dir, contents);
  free(contents);

  // Another format.
  contents = pooled_fixture(game, OPENING_FIXTURE_RACKS,
                            OPENING_FIXTURE_NO_OVERRIDE, NULL);
  char *format = strstr(contents, "magpie-pooled-openings");
  assert(format != NULL);
  format[0] = 'n';
  assert_build_fails(openings_dir, contents);
  free(contents);
}

static void assert_load_fails(const OpeningsDir *openings_dir,
                              const uint8_t *bytes, size_t size) {
  char *book = book_filename(openings_dir);
  opening_fixture_write_bytes(book, bytes, size);
  free(book);
  ErrorStack *error_stack = error_stack_create();
  const OpeningBook *loaded =
      opening_book_create(openings_dir->data_paths, "CSW21_ab", error_stack);
  assert(loaded == NULL);
  assert(!error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
}

static void test_load_refuses_bad_books(const OpeningsDir *openings_dir,
                                        const Game *game) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = pooled_fixture(game, OPENING_FIXTURE_RACKS,
                                  OPENING_FIXTURE_NO_OVERRIDE, NULL);
  build_book(openings_dir, contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  free(contents);
  char *book = book_filename(openings_dir);
  size_t size = 0;
  uint8_t *bytes = opening_fixture_read_bytes(book, &size);
  free(book);
  assert(size > (size_t)OPENING_FIXTURE_RACKS * OPENING_BOOK_RECORD_BYTES);

  // Truncated, one byte too many, and another magic.
  assert_load_fails(openings_dir, bytes, size - 1);
  uint8_t *longer = malloc_or_die(size + 1);
  memcpy(longer, bytes, size);
  longer[size] = 0;
  assert_load_fails(openings_dir, longer, size + 1);
  free(longer);
  bytes[0] = 'X';
  assert_load_fails(openings_dir, bytes, size);
  free(bytes);
  error_stack_destroy(error_stack);
}

static void test_match_game(const OpeningsDir *openings_dir, const Game *game) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = pooled_fixture(game, OPENING_FIXTURE_RACKS,
                                  OPENING_FIXTURE_NO_OVERRIDE, NULL);
  build_book(openings_dir, contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  free(contents);
  OpeningBook *book = load_book(openings_dir);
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
    assert(!opening_book_matches_game(book, other_game, 0));
    game_destroy(other_game);
    config_destroy(other_config);
  }
  // Another lexicon, and another letter distribution.
  const char *other_setups[] = {"-lex NWL20 -ld english_ab -k1 NWL20 -k2 NWL20",
                                "-lex CSW21 -ld english -k1 CSW21 -k2 CSW21"};
  for (size_t setup_idx = 0;
       setup_idx < sizeof(other_setups) / sizeof(other_setups[0]);
       setup_idx++) {
    char *command = get_formatted_string(
        "set -path %s %s", openings_dir->data_paths, other_setups[setup_idx]);
    Config *other_config = config_create_or_die(command);
    free(command);
    Game *other_game = config_game_create(other_config);
    assert(!opening_book_matches_game(book, other_game, 0));
    game_destroy(other_game);
    config_destroy(other_config);
  }
  opening_book_destroy(book);
  error_stack_destroy(error_stack);
}

static void test_convert(const OpeningsDir *openings_dir, const Game *game) {
  char *contents = pooled_fixture(game, OPENING_FIXTURE_RACKS,
                                  OPENING_FIXTURE_NO_OVERRIDE, NULL);
  char *pooled = pooled_filename(openings_dir);
  opening_fixture_write_file(pooled, contents);
  free(pooled);
  free(contents);
  char *book = book_filename(openings_dir);
  (void)remove(book);
  free(book);
  const ConversionArgs args = {.conversion_type_string = "pooled2book",
                               .data_paths = openings_dir->data_paths,
                               .input_and_output_name = "CSW21_ab",
                               .num_threads = 1};
  ConversionResults *results = conversion_results_create();
  ErrorStack *error_stack = error_stack_create();
  convert(&args, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(strstr(conversion_results_get_report(results),
                "wrote the opening book") != NULL);
  conversion_results_destroy(results);
  OpeningBook *loaded = load_book(openings_dir);
  assert_book_matches_fixture(loaded, game, OPENING_FIXTURE_NO_OVERRIDE);
  opening_book_destroy(loaded);

  // No pooled file of that name.
  const ConversionArgs missing = {.conversion_type_string = "pooled2book",
                                  .data_paths = openings_dir->data_paths,
                                  .input_and_output_name = "CSW21_none",
                                  .num_threads = 1};
  results = conversion_results_create();
  convert(&missing, results, error_stack);
  assert(error_stack_top(error_stack) == ERROR_STATUS_FILEPATH_FILE_NOT_FOUND);
  error_stack_reset(error_stack);
  conversion_results_destroy(results);
  error_stack_destroy(error_stack);
}

// The config's move list is rack `rack_idx`'s record: its plays in its
// order, with its static equities.
static void assert_move_list_is_record(const Config *config, const Game *game,
                                       int rack_idx) {
  const MoveList *move_list = config_get_move_list(config);
  assert(move_list_get_count(move_list) == FIXTURE_MOVES);
  for (int move_idx = 0; move_idx < FIXTURE_MOVES; move_idx++) {
    Move expected;
    fixture_book_move(game, rack_idx, move_idx, &expected);
    const Move *move = move_list_get_move(move_list, move_idx);
    assert(compare_moves_without_equity(move, &expected, true) == -1);
    if (move_get_type(&expected) != GAME_EVENT_PASS) {
      const FixtureStats stats = fixture_stats(rack_idx, move_idx, false);
      assert(move_get_equity(move) == double_to_equity(stats.equity));
    }
  }
}

static bool shows_book(Config *config, const char *command) {
  char *output = opening_fixture_exec(config, command);
  const bool shown = strstr(output, "Opening book CSW21_ab") != NULL;
  free(output);
  return shown;
}

static void test_rgs_shows_the_book(const OpeningsDir *openings_dir,
                                    const Game *game) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = pooled_fixture(game, OPENING_FIXTURE_RACKS,
                                  OPENING_FIXTURE_NO_OVERRIDE, NULL);
  build_book(openings_dir, contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  free(contents);
  error_stack_destroy(error_stack);
  // A short sim, for the positions the book does not cover.
  Config *config = opening_fixture_config_create(
      openings_dir, "-obook CSW21_ab -hr true -plies 1 -iterations 40 "
                    "-winpct winpct_english "
                    "-minplayiterations 10 -threads 1");
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    char *command =
        get_formatted_string("rgs %s", opening_fixture_racks[rack_idx]);
    assert(shows_book(config, command));
    assert_move_list_is_record(config, game, rack_idx);
    free(command);
  }

  // UCGI rows have the sim table's columns, with a dash for what the book
  // lacks.
  load_and_exec_config_or_die(config, "set -hr false");
  char *output = opening_fixture_exec(config, "rgs AAAABBB");
  assert(strstr(output, "Opening book") == NULL);
  assert(strstr(output, "1:") != NULL);
  assert(strstr(output, " - ") != NULL);
  free(output);
  assert_move_list_is_record(config, game, 3);
  load_and_exec_config_or_die(config, "set -hr true");

  // A known opponent rack, a rack that is not full, and a board with tiles
  // on it are simulated.
  assert(!shows_book(config, "rgs AAAABBB AB"));
  assert(!shows_book(config, "rgs AAB"));
  load_and_exec_config_or_die(config, "rgs AAAABBB");
  load_and_exec_config_or_die(config, "commit 1");
  assert(board_get_tiles_played(game_get_board(config_get_game(config))) ==
         (int)strlen(opening_fixture_words[3]));
  assert(!shows_book(config, "rgs AAAABBB"));

  // Only the game's first move: after an opening pass or exchange the board
  // is still empty, but the second player's move is simulated, even with no
  // opponent rack known ("-").
  load_and_exec_config_or_die(config, "newgame");
  assert(shows_book(config, "rgs AAAABBB"));
  load_and_exec_config_or_die(config, "commit pass");
  assert(board_get_tiles_played(game_get_board(config_get_game(config))) == 0);
  assert(!shows_book(config, "rgs AAAABBB -"));
  load_and_exec_config_or_die(config, "newgame");
  assert(shows_book(config, "rgs AAAABBB"));
  load_and_exec_config_or_die(config, "commit ex AB");
  assert(board_get_tiles_played(game_get_board(config_get_game(config))) == 0);
  assert(!shows_book(config, "rgs AAAABBB -"));

  // A book made for another bingo bonus is not used.
  load_and_exec_config_or_die(config, "set -bb 40");
  load_and_exec_config_or_die(config, "newgame");
  assert(!shows_book(config, "rgs AAAABBB"));
  load_and_exec_config_or_die(config, "set -bb 50");
  load_and_exec_config_or_die(config, "newgame");
  assert(shows_book(config, "rgs AAAABBB"));

  // -sbook false simulates the first move with the book still loaded.
  load_and_exec_config_or_die(config, "set -sbook false");
  load_and_exec_config_or_die(config, "newgame");
  assert(!shows_book(config, "rgs AAAABBB"));
  load_and_exec_config_or_die(config, "set -sbook true");
  assert(shows_book(config, "rgs AAAABBB"));

  // Unloaded, and a book that is not there.
  load_and_exec_config_or_die(config, "set -obook false");
  assert(!shows_book(config, "rgs AAAABBB"));
  assert_config_exec_status(config, "set -obook CSW21_none",
                            ERROR_STATUS_FILEPATH_FILE_NOT_FOUND);
  // A book data fetch can download says how, when it is not installed.
  ErrorStack *missing = error_stack_create();
  config_load_command(config, "set -obook CSW24", missing);
  if (!error_stack_is_empty(missing)) {
    assert(error_stack_top(missing) == ERROR_STATUS_FILEPATH_FILE_NOT_FOUND);
    char *message = error_stack_get_string_and_reset(missing);
    assert(strstr(message, "'data fetch book CSW24' downloads it"));
    free(message);
  }
  error_stack_destroy(missing);
  config_destroy(config);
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

// A pooled file in which every rack's only play is a pass.
static char *pooled_passes(void) {
  char *layout = board_layout_get_default_name();
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(sb, POOLED_HEADER_FORMAT "\n", layout,
                                      RACK_SIZE, OPENING_FIXTURE_RACKS);
  free(layout);
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    string_builder_add_formatted_string(
        sb,
        "{\"rack\":\"%s\",\"sims\":2,\"top_votes\":2,\"runner_up_votes\":0,"
        "\"no_consensus\":false,\"vote_top\":\"pass\",\"ranked\":1,"
        "\"moves\":[{\"move\":\"pass\",\"score\":0,\"equity\":-1000.000,"
        "\"iterations\":1000,\"win_pct\":50.0,\"utility\":0.5,\"votes\":2,"
        "\"plies\":[[20.0,5.0],[30.0,10.0]]}]}\n",
        opening_fixture_racks[rack_idx]);
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

enum { BOOK_GAMES = 6 };

// Autoplay plays the book on a game's first turn only: with a book of
// passes, every game's first move is a pass, and the second player, on the
// still empty board, plays its own move.
static void test_autoplay_plays_the_book(const OpeningsDir *openings_dir) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = pooled_passes();
  build_book(openings_dir, contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  free(contents);
  error_stack_destroy(error_stack);

  const char *settings = "-obook CSW21_ab -s1 equity -s2 equity -r1 all "
                         "-r2 all -numplays 1 -threads 1 -gp false "
                         "-printboards true";
  for (int with_book = 0; with_book <= 1; with_book++) {
    char *extra = get_formatted_string("%s -book %s", settings,
                                       with_book ? "true" : "false");
    Config *config = opening_fixture_config_create(openings_dir, extra);
    free(extra);
    char *command =
        get_formatted_string("autoplay games %d -seed 11", BOOK_GAMES);
    char *output = opening_fixture_exec(config, command);
    free(command);
    char *first_moves[BOOK_GAMES];
    char *second_moves[BOOK_GAMES];
    assert(printed_moves_of_turn(output, 1, first_moves, BOOK_GAMES) ==
           BOOK_GAMES);
    assert(printed_moves_of_turn(output, 2, second_moves, BOOK_GAMES) ==
           BOOK_GAMES);
    for (int game_idx = 0; game_idx < BOOK_GAMES; game_idx++) {
      assert(strings_equal(first_moves[game_idx], "pass") == (with_book == 1));
      assert(!strings_equal(second_moves[game_idx], "pass"));
      free(first_moves[game_idx]);
      free(second_moves[game_idx]);
    }
    free(output);
    config_destroy(config);
  }

  // No book loaded, or a book made for another bingo bonus, is refused.
  const char *refusals[] = {"-book1 true",
                            "-obook CSW21_ab -bb 40 -book2 true"};
  for (size_t refusal_idx = 0; refusal_idx < 2; refusal_idx++) {
    Config *config =
        opening_fixture_config_create(openings_dir, refusals[refusal_idx]);
    assert_config_exec_status(config, "autoplay games 1 -threads 1",
                              ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);
    config_destroy(config);
  }
}

// A PlayChooser plays the book by its own setting, not by -book, and only on
// the first turn of a game: the second player, after a pass, plays its own
// move on the still empty board. A book made for another game is not played.
// The book is test_autoplay_plays_the_book's.
static void test_play_chooser_plays_the_book(const OpeningsDir *openings_dir) {
  // A chooser whose clock runs out may play on for the rest of an overtime
  // period, which is a minute by default.
  const char *settings =
      "-obook CSW21_ab -s1 equity -s2 equity -r1 all -r2 all -numplays 1 "
      "-threads 1 -gp false -printboards true -pc1 1 -pc2 1 -otperiod 1000 "
      "-winpct winpct_english";
  const char *book_settings[] = {"",
                                 "-pcbook true",
                                 "-book true -pcbook false",
                                 "-pcbook true -pcbook1 false -pcbook2 false",
                                 "-bb 40",
                                 "-pcbook true -bb 40"};
  const bool plays_book[] = {true, true, false, false, false, false};
  for (size_t setting_idx = 0;
       setting_idx < sizeof(plays_book) / sizeof(plays_book[0]);
       setting_idx++) {
    char *extra =
        get_formatted_string("%s %s", settings, book_settings[setting_idx]);
    Config *config = opening_fixture_config_create(openings_dir, extra);
    free(extra);
    char *command =
        get_formatted_string("autoplay games %d -seed 11", BOOK_GAMES);
    char *output = opening_fixture_exec(config, command);
    free(command);
    char *first_moves[BOOK_GAMES];
    char *second_moves[BOOK_GAMES];
    assert(printed_moves_of_turn(output, 1, first_moves, BOOK_GAMES) ==
           BOOK_GAMES);
    assert(printed_moves_of_turn(output, 2, second_moves, BOOK_GAMES) ==
           BOOK_GAMES);
    for (int game_idx = 0; game_idx < BOOK_GAMES; game_idx++) {
      assert(strings_equal(first_moves[game_idx], "pass") ==
             plays_book[setting_idx]);
      assert(!strings_equal(second_moves[game_idx], "pass"));
      free(first_moves[game_idx]);
      free(second_moves[game_idx]);
    }
    free(output);
    config_destroy(config);
  }
}

// The players of a contribute games request, each opening with `book1` or
// `book2` (NULL for none), as its opening_book or as the book of its
// play_chooser.
static JsonValue *book_players_of(bool play_choosers, const char *book1,
                                  const char *book2) {
  char *p1 = book1 ? get_formatted_string("\"%s\"", book1) : NULL;
  char *p2 = book2 ? get_formatted_string("\"%s\"", book2) : NULL;
  char *text = get_formatted_string(
      play_choosers ? "{\"player1\": {\"play_chooser\": {\"book\": %s}}, "
                      "\"player2\": {\"play_chooser\": {\"book\": %s}}}"
                    : "{\"player1\": {\"opening_book\": %s}, "
                      "\"player2\": {\"opening_book\": %s}}",
      p1 ? p1 : "null", p2 ? p2 : "null");
  free(p1);
  free(p2);
  ErrorStack *error_stack = error_stack_create();
  JsonValue *players = json_parse(text, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  free(text);
  return players;
}

static JsonValue *book_players(const char *book1, const char *book2) {
  return book_players_of(/*play_choosers=*/false, book1, book2);
}

// The result of applying a games request's books to `config` with `players`,
// under a claim pinning the book `pinned` (NULL for none).
static error_code_t apply_books(Config *config, ContributeState *state,
                                const JsonValue *players, const char *pinned) {
  ErrorStack *error_stack = error_stack_create();
  char *assignment =
      pinned ? get_formatted_string(
                   "{\"expected_data\": {\"algorithm\": \"sha256\", "
                   "\"files\": [{\"role\": \"book\", \"name\": \"%s\", "
                   "\"sha256\": \"ab\"}]}}",
                   pinned)
             : string_duplicate("{\"expected_data\": {\"files\": []}}");
  contribute_state_set_assignment(state, json_parse(assignment, error_stack));
  assert(error_stack_is_empty(error_stack));
  free(assignment);
  config_contribute_apply_opening_books(
      config, json_object_get(players, "player1"),
      json_object_get(players, "player2"), state, error_stack);
  const error_code_t status = error_stack_top(error_stack);
  error_stack_destroy(error_stack);
  return status;
}

// A contribute games task's players open with the book its request names,
// which its claim pins: the book is loaded and played on each game's first
// turn by the players that name it. Two books, a book the claim does not pin,
// and a name that is not one are refused; no book leaves none loaded.
static void
test_contribute_opens_with_the_book(const OpeningsDir *openings_dir) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = pooled_passes();
  build_book(openings_dir, contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  free(contents);

  const char *settings_path = "opening_book_test_contribute.txt";
  opening_fixture_write_file(settings_path,
                             "server https://birdtest.example\n");
  ThreadControl *thread_control = thread_control_create();
  ContributeState *state =
      contribute_state_create(settings_path, thread_control, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  Config *config = opening_fixture_config_create(
      openings_dir, "-s1 equity -s2 equity -r1 all -r2 all -numplays 1 "
                    "-threads 1 -gp false -printboards true");
  const JsonValue *both = book_players("CSW21_ab", "CSW21_ab");
  assert(apply_books(config, state, both, "CSW21_ab") == ERROR_STATUS_SUCCESS);
  assert(strings_equal(config_get_opening_book_name(config), "CSW21_ab"));
  assert(config_get_player_use_book(config, 0));
  assert(config_get_player_use_book(config, 1));
  char *command =
      get_formatted_string("autoplay games %d -seed 11", BOOK_GAMES);
  char *output = opening_fixture_exec(config, command);
  free(command);
  char *first_moves[BOOK_GAMES];
  assert(printed_moves_of_turn(output, 1, first_moves, BOOK_GAMES) ==
         BOOK_GAMES);
  for (int game_idx = 0; game_idx < BOOK_GAMES; game_idx++) {
    assert(strings_equal(first_moves[game_idx], "pass"));
    free(first_moves[game_idx]);
  }
  free(output);

  const JsonValue *one = book_players(NULL, "CSW21_ab");
  assert(apply_books(config, state, one, "CSW21_ab") == ERROR_STATUS_SUCCESS);
  assert(!config_get_player_use_book(config, 0));
  assert(config_get_player_use_book(config, 1));

  const JsonValue *none = book_players(NULL, NULL);
  assert(apply_books(config, state, none, NULL) == ERROR_STATUS_SUCCESS);
  assert(!config_get_player_use_book(config, 0));
  assert(!config_get_player_use_book(config, 1));

  // Refused, and nothing changed: a book the claim does not pin, two books,
  // and a name that would leave the data directory.
  const JsonValue *two = book_players("CSW21_ab", "CSW21_none");
  const JsonValue *unsafe = book_players("../CSW21_ab", NULL);
  assert(apply_books(config, state, both, NULL) ==
         ERROR_STATUS_CONTRIBUTE_SERVER_ERROR);
  assert(apply_books(config, state, both, "CSW21_none") ==
         ERROR_STATUS_CONTRIBUTE_SERVER_ERROR);
  assert(apply_books(config, state, two, "CSW21_ab") ==
         ERROR_STATUS_CONTRIBUTE_SERVER_ERROR);
  assert(apply_books(config, state, unsafe, "../CSW21_ab") ==
         ERROR_STATUS_CONTRIBUTE_SERVER_ERROR);
  assert(!config_get_player_use_book(config, 0));
  // A pinned book this machine does not have fails to load.
  const JsonValue *missing = book_players("CSW21_none", NULL);
  assert(apply_books(config, state, missing, "CSW21_none") !=
         ERROR_STATUS_SUCCESS);
  assert(!config_get_player_use_book(config, 0));

  // PlayChooser's book is the one this machine has, which the claim need not
  // pin. Players that name it open with it; those that say they have none
  // simulate, though the book is still loaded.
  config_destroy(config);
  config = opening_fixture_config_create(
      openings_dir, "-s1 equity -s2 equity -r1 all -r2 all -numplays 1 "
                    "-threads 1 -gp false -printboards true -pc1 1 -pc2 1 "
                    "-otperiod 1000 -winpct winpct_english");
  for (int named = 1; named >= 0; named--) {
    const JsonValue *choosers = book_players_of(
        /*play_choosers=*/true, named ? "CSW21_ab" : NULL,
        named ? "CSW21_ab" : NULL);
    assert(apply_books(config, state, choosers, NULL) == ERROR_STATUS_SUCCESS);
    assert(!config_get_player_use_book(config, 0));
    command = get_formatted_string("autoplay games %d -seed 11", BOOK_GAMES);
    output = opening_fixture_exec(config, command);
    free(command);
    assert(printed_moves_of_turn(output, 1, first_moves, BOOK_GAMES) ==
           BOOK_GAMES);
    for (int game_idx = 0; game_idx < BOOK_GAMES; game_idx++) {
      assert(strings_equal(first_moves[game_idx], "pass") == (named == 1));
      free(first_moves[game_idx]);
    }
    free(output);
    json_destroy(choosers);
  }

  json_destroy(both);
  json_destroy(one);
  json_destroy(none);
  json_destroy(two);
  json_destroy(unsafe);
  json_destroy(missing);
  config_destroy(config);
  contribute_state_destroy(state);
  thread_control_destroy(thread_control);
  (void)remove(settings_path);
}

void test_opening_book(void) {
  test_ranker();
  OpeningsDir openings_dir;
  openings_dir_create(&openings_dir);
  Config *config = opening_fixture_config_create(&openings_dir, "");
  Game *game = config_game_create(config);
  test_build_and_load(&openings_dir, game);
  test_build_refuses_bad_files(&openings_dir, game);
  test_load_refuses_bad_books(&openings_dir, game);
  test_match_game(&openings_dir, game);
  test_convert(&openings_dir, game);
  test_rgs_shows_the_book(&openings_dir, game);
  test_autoplay_plays_the_book(&openings_dir);
  test_play_chooser_plays_the_book(&openings_dir);
  test_contribute_opens_with_the_book(&openings_dir);
  game_destroy(game);
  config_destroy(config);
  openings_dir_destroy(&openings_dir);
}
