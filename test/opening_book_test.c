#include "opening_book_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/board_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bit_rack.h"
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
#include "../src/ent/rack_info_table.h"
#include "../src/ent/validated_move.h"
#include "../src/impl/config.h"
#include "../src/impl/convert.h"
#include "../src/impl/opening_book_builder.h"
#include "../src/impl/rit_openings.h"
#include "../src/util/io_util.h"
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

// Each record's best play is the play the rack info table's openings section
// holds for the rack, byte for byte.
static void test_best_plays_match_the_rit(const OpeningsDir *openings_dir,
                                          const Game *game) {
  ErrorStack *error_stack = error_stack_create();
  char *contents = pooled_fixture(game, OPENING_FIXTURE_RACKS,
                                  OPENING_FIXTURE_NO_OVERRIDE, NULL);
  build_book(openings_dir, contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  free(contents);
  contents = opening_fixture_openings(game_get_board(game),
                                      OPENING_FIXTURE_RACKS, "classic",
                                      OPENING_FIXTURE_NO_OVERRIDE, NULL, NULL);
  opening_fixture_write_file(openings_dir->openings_filename, contents);
  free(contents);
  RackInfoTable *rit = opening_fixture_make_table(openings_dir, game);
  rit_openings_attach(rit, openings_dir->data_paths,
                      openings_dir->openings_filename, error_stack);
  assert(error_stack_is_empty(error_stack));
  OpeningBook *book = load_book(openings_dir);
  const LetterDistribution *ld = game_get_ld(game);
  for (int rack_idx = 0; rack_idx < OPENING_FIXTURE_RACKS; rack_idx++) {
    opening_fixture_draw_rack(game, opening_fixture_racks[rack_idx]);
    const Rack *rack = player_get_rack(game_get_player(game, 0));
    const BitRack bit_rack = bit_rack_create_from_rack(ld, rack);
    const RackInfoTableEntry *entry = rack_info_table_lookup(rit, &bit_rack);
    assert(entry != NULL);
    const OpeningBookRecord *record = opening_book_lookup(book, ld, rack);
    assert(record != NULL);
    assert(memcmp(rack_info_table_get_opening(rit, entry),
                  opening_book_move_get_opening(
                      opening_book_record_get_move(record, 0)),
                  sizeof(OpeningMove)) == 0);
  }
  opening_book_destroy(book);
  rack_info_table_destroy(rit);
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

  // Unloaded, and a book that is not there.
  load_and_exec_config_or_die(config, "set -obook false");
  assert(!shows_book(config, "rgs AAAABBB"));
  assert_config_exec_status(config, "set -obook CSW21_none",
                            ERROR_STATUS_FILEPATH_FILE_NOT_FOUND);
  config_destroy(config);
}

// On demand: every rack of the CSW24 book (books/CSW24.obk) has the best
// play the CSW24 rack info table's openings section holds, byte for byte,
// and a rack without a record has no opening there. The data paths are
// MAGPIE_BOOK_DATA_PATHS, or the test data's.
void test_opening_book_matches_rit(void) {
  const char *env_paths = getenv("MAGPIE_BOOK_DATA_PATHS");
  const char *data_paths =
      env_paths != NULL ? env_paths : DEFAULT_TEST_DATA_PATH;
  ErrorStack *error_stack = error_stack_create();
  OpeningBook *book = opening_book_create(data_paths, "CSW24", error_stack);
  assert(error_stack_is_empty(error_stack));
  RackInfoTable *rit =
      rack_info_table_create(data_paths, "CSW24", true, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(rack_info_table_has_openings(rit));
  LetterDistribution *ld = ld_create(data_paths, "english", error_stack);
  assert(error_stack_is_empty(error_stack));
  OpeningBookRanker ranker;
  opening_book_ranker_init(&ranker, ld);
  const uint32_t num_racks = opening_book_get_info(book)->num_racks;
  assert(opening_book_ranker_get_num_racks(&ranker) == num_racks);
  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_get_size(ld));
  uint32_t num_compared = 0;
  for (uint32_t rank = 0; rank < num_racks; rank++) {
    opening_book_ranker_unrank(&ranker, rank, &rack);
    const BitRack bit_rack = bit_rack_create_from_rack(ld, &rack);
    const RackInfoTableEntry *entry = rack_info_table_lookup(rit, &bit_rack);
    assert(entry != NULL);
    const OpeningMove *opening = rack_info_table_get_opening(rit, entry);
    const OpeningBookRecord *record = opening_book_get_record(book, rank);
    if (record == NULL) {
      assert(opening == NULL);
      continue;
    }
    assert(opening != NULL);
    assert(memcmp(opening,
                  opening_book_move_get_opening(
                      opening_book_record_get_move(record, 0)),
                  sizeof(OpeningMove)) == 0);
    num_compared++;
  }
  assert(num_compared == opening_book_get_info(book)->num_present);
  printf("the best plays of all %u racks of the book match the rack info "
         "table's\n",
         num_compared);
  ld_destroy(ld);
  rack_info_table_destroy(rit);
  opening_book_destroy(book);
  error_stack_destroy(error_stack);
}

void test_opening_book(void) {
  test_ranker();
  OpeningsDir openings_dir;
  openings_dir_create(&openings_dir);
  Config *config = opening_fixture_config_create(&openings_dir, "");
  Game *game = config_game_create(config);
  test_build_and_load(&openings_dir, game);
  test_best_plays_match_the_rit(&openings_dir, game);
  test_build_refuses_bad_files(&openings_dir, game);
  test_load_refuses_bad_books(&openings_dir, game);
  test_match_game(&openings_dir, game);
  test_convert(&openings_dir, game);
  test_rgs_shows_the_book(&openings_dir, game);
  game_destroy(game);
  config_destroy(config);
  openings_dir_destroy(&openings_dir);
}
