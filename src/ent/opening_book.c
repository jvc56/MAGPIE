#include "opening_book.h"

#include "../compat/cmap.h"
#include "../compat/endian_io.h"
#include "../def/board_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "data_filepaths.h"
#include "equity.h"
#include "game.h"
#include "kwg.h"
#include "letter_distribution.h"
#include "move.h"
#include "opening_move.h"
#include "player.h"
#include "rack.h"
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct OpeningBook {
  char *name;
  OpeningBookInfo info;
  char *settings;
  CMap map;
  const OpeningBookRecord *records;
};

void opening_book_ranker_init(OpeningBookRanker *ranker,
                              const LetterDistribution *ld) {
  memset(ranker, 0, sizeof(*ranker));
  ranker->dist_size = ld_get_size(ld);
  for (int ml = 0; ml < ranker->dist_size; ml++) {
    ranker->counts[ml] = ld_get_dist(ld, ml);
  }
  ranker->ways[ranker->dist_size][0] = 1;
  for (int ml = ranker->dist_size - 1; ml >= 0; ml--) {
    for (int size = 0; size <= RACK_SIZE; size++) {
      uint64_t ways = 0;
      for (int copies = 0; copies <= ranker->counts[ml] && copies <= size;
           copies++) {
        ways += ranker->ways[ml + 1][size - copies];
      }
      ranker->ways[ml][size] = ways;
    }
  }
}

uint64_t opening_book_ranker_get_num_racks(const OpeningBookRanker *ranker) {
  return ranker->ways[0][RACK_SIZE];
}

bool opening_book_ranker_rank(const OpeningBookRanker *ranker, const Rack *rack,
                              uint32_t *rank) {
  if (rack_get_dist_size(rack) != ranker->dist_size ||
      rack_get_total_letters(rack) != RACK_SIZE) {
    return false;
  }
  uint64_t position = 0;
  int remaining = RACK_SIZE;
  for (int ml = 0; ml < ranker->dist_size; ml++) {
    const int copies = rack_get_letter(rack, ml);
    if (copies > ranker->counts[ml]) {
      return false;
    }
    // The racks that agree on the letters before this one but hold more of
    // it come first: their next tile is this letter, where this rack's is a
    // later one.
    for (int more = copies + 1; more <= ranker->counts[ml] && more <= remaining;
         more++) {
      position += ranker->ways[ml + 1][remaining - more];
    }
    remaining -= copies;
  }
  *rank = (uint32_t)position;
  return true;
}

void opening_book_ranker_unrank(const OpeningBookRanker *ranker, uint32_t rank,
                                Rack *rack) {
  rack_reset(rack);
  uint64_t position = rank;
  int remaining = RACK_SIZE;
  for (int ml = 0; ml < ranker->dist_size && remaining > 0; ml++) {
    int copies =
        ranker->counts[ml] < remaining ? ranker->counts[ml] : remaining;
    while (copies > 0 && position >= ranker->ways[ml + 1][remaining - copies]) {
      position -= ranker->ways[ml + 1][remaining - copies];
      copies--;
    }
    rack_add_letters(rack, (MachineLetter)ml, copies);
    remaining -= copies;
  }
}

static uint16_t book_read_u16(const uint8_t bytes[2]) {
  return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

static uint32_t book_read_u32(const uint8_t bytes[4]) {
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
         ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void book_write_u16(uint8_t bytes[2], uint16_t value) {
  bytes[0] = (uint8_t)(value & 0xFF);
  bytes[1] = (uint8_t)(value >> 8);
}

static void book_write_u32(uint8_t bytes[4], uint32_t value) {
  bytes[0] = (uint8_t)(value & 0xFF);
  bytes[1] = (uint8_t)((value >> 8) & 0xFF);
  bytes[2] = (uint8_t)((value >> 16) & 0xFF);
  bytes[3] = (uint8_t)(value >> 24);
}

int opening_book_record_get_num_moves(const OpeningBookRecord *record) {
  return record->num_moves;
}

int opening_book_record_get_num_sims(const OpeningBookRecord *record) {
  return record->num_sims;
}

int opening_book_record_get_top_votes(const OpeningBookRecord *record) {
  return record->top_votes;
}

int opening_book_record_get_runner_up_votes(const OpeningBookRecord *record) {
  return record->runner_up_votes;
}

bool opening_book_record_has_no_consensus(const OpeningBookRecord *record) {
  return (record->flags & OPENING_BOOK_FLAG_NO_CONSENSUS) != 0;
}

int opening_book_record_get_num_ranked(const OpeningBookRecord *record) {
  return book_read_u16(record->num_ranked);
}

const OpeningBookMove *
opening_book_record_get_move(const OpeningBookRecord *record, int move_index) {
  return &record->moves[move_index];
}

const OpeningMove *
opening_book_move_get_opening(const OpeningBookMove *book_move) {
  return &book_move->move;
}

bool opening_book_move_decode(const OpeningBookMove *book_move,
                              const Rack *rack, Move *move) {
  if (!opening_move_decode(opening_book_move_get_opening(book_move), move)) {
    return false;
  }
  Rack remaining;
  rack_copy(&remaining, rack);
  for (int tile_idx = 0; tile_idx < move_get_tiles_played(move); tile_idx++) {
    const MachineLetter ml = move_get_tile(move, tile_idx);
    const MachineLetter rack_ml =
        get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml;
    if (rack_ml >= rack_get_dist_size(&remaining) ||
        rack_get_letter(&remaining, rack_ml) == 0) {
      return false;
    }
    rack_take_letter(&remaining, rack_ml);
  }
  return true;
}

uint32_t opening_book_move_get_iterations(const OpeningBookMove *book_move) {
  return book_read_u32(book_move->iterations);
}

// A percentage stored in units of 100/65535 %.
static double book_pct_from_fixed(const uint8_t bytes[2]) {
  return 100.0 * book_read_u16(bytes) / OPENING_BOOK_FIXED_MAX;
}

double opening_book_move_get_win_pct(const OpeningBookMove *book_move) {
  return book_pct_from_fixed(book_move->win_pct);
}

double opening_book_move_get_utility(const OpeningBookMove *book_move) {
  return (double)book_read_u16(book_move->utility) / OPENING_BOOK_FIXED_MAX;
}

Equity opening_book_move_get_equity(const OpeningBookMove *book_move) {
  return (Equity)(int32_t)book_read_u32(book_move->equity);
}

double opening_book_move_get_ply_score(const OpeningBookMove *book_move,
                                       int ply_index) {
  return (double)book_read_u16(book_move->plies[ply_index][0]) /
         OPENING_BOOK_SCORE_UNITS;
}

double opening_book_move_get_ply_bingo_pct(const OpeningBookMove *book_move,
                                           int ply_index) {
  return book_pct_from_fixed(book_move->plies[ply_index][1]);
}

int opening_book_move_get_votes(const OpeningBookMove *book_move) {
  return book_move->votes;
}

// Rounds `value`, which is in [0, max], to the nearest unit of max/65535.
static bool book_fixed_from_fraction(double value, double max,
                                     uint16_t *fixed) {
  if (!(value >= 0.0 && value <= max)) {
    return false;
  }
  *fixed = (uint16_t)lround(value / max * OPENING_BOOK_FIXED_MAX);
  return true;
}

bool opening_book_move_set_stats(
    OpeningBookMove *book_move, uint32_t iterations, double win_pct,
    double utility, double equity_points,
    const double ply_scores[OPENING_BOOK_PLIES],
    const double ply_bingo_pcts[OPENING_BOOK_PLIES], int votes) {
  uint16_t win_pct_fixed = 0;
  uint16_t utility_fixed = 0;
  uint16_t ply_fixed[OPENING_BOOK_PLIES][2];
  const double max_score =
      (double)OPENING_BOOK_FIXED_MAX / OPENING_BOOK_SCORE_UNITS;
  const double equity_millis = equity_points * 1000.0;
  if (!book_fixed_from_fraction(win_pct, 100.0, &win_pct_fixed) ||
      !book_fixed_from_fraction(utility, 1.0, &utility_fixed) ||
      !(equity_millis >= (double)INT32_MIN &&
        equity_millis <= (double)INT32_MAX) ||
      votes < 0 || votes > UINT8_MAX) {
    return false;
  }
  for (int ply_idx = 0; ply_idx < OPENING_BOOK_PLIES; ply_idx++) {
    uint16_t score_scaled = 0;
    if (!book_fixed_from_fraction(ply_scores[ply_idx], max_score,
                                  &score_scaled) ||
        !book_fixed_from_fraction(ply_bingo_pcts[ply_idx], 100.0,
                                  &ply_fixed[ply_idx][1])) {
      return false;
    }
    ply_fixed[ply_idx][0] = score_scaled;
  }
  book_write_u32(book_move->iterations, iterations);
  book_write_u16(book_move->win_pct, win_pct_fixed);
  book_write_u16(book_move->utility, utility_fixed);
  book_write_u32(book_move->equity, (uint32_t)(int32_t)lround(equity_millis));
  for (int ply_idx = 0; ply_idx < OPENING_BOOK_PLIES; ply_idx++) {
    book_write_u16(book_move->plies[ply_idx][0], ply_fixed[ply_idx][0]);
    book_write_u16(book_move->plies[ply_idx][1], ply_fixed[ply_idx][1]);
  }
  book_move->votes = (uint8_t)votes;
  return true;
}

static uint32_t book_header_bytes(uint32_t settings_bytes) {
  const uint32_t unpadded = OPENING_BOOK_MAGIC_BYTES +
                            OPENING_BOOK_HEADER_UINT32S * sizeof(uint32_t) +
                            settings_bytes;
  return (unpadded + OPENING_BOOK_HEADER_ALIGNMENT - 1) /
         OPENING_BOOK_HEADER_ALIGNMENT * OPENING_BOOK_HEADER_ALIGNMENT;
}

static void book_split_hash(uint32_t header[OPENING_BOOK_HEADER_UINT32S],
                            int lo_index, uint64_t hash) {
  header[lo_index] = (uint32_t)(hash & 0xFFFFFFFFU);
  header[lo_index + 1] = (uint32_t)(hash >> 32);
}

static uint64_t
book_join_hash(const uint32_t header[OPENING_BOOK_HEADER_UINT32S],
               int lo_index) {
  return (uint64_t)header[lo_index] | ((uint64_t)header[lo_index + 1] << 32);
}

void opening_book_write(const char *filename, const OpeningBookInfo *info,
                        const char *settings, const OpeningBookRecord *records,
                        ErrorStack *error_stack) {
  const size_t settings_length = strlen(settings);
  if (settings_length > UINT32_MAX / 2) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("opening book settings too long: %s", filename));
    return;
  }
  const uint32_t settings_bytes = (uint32_t)settings_length;
  const uint32_t header_bytes = book_header_bytes(settings_bytes);
  uint32_t header[OPENING_BOOK_HEADER_UINT32S];
  memset(header, 0, sizeof(header));
  header[OPENING_BOOK_HEADER_VERSION] = OPENING_BOOK_VERSION;
  header[OPENING_BOOK_HEADER_HEADER_BYTES] = header_bytes;
  header[OPENING_BOOK_HEADER_RACK_SIZE] = RACK_SIZE;
  header[OPENING_BOOK_HEADER_BOARD_DIM] = BOARD_DIM;
  header[OPENING_BOOK_HEADER_PLIES] = OPENING_BOOK_PLIES;
  header[OPENING_BOOK_HEADER_MOVES_PER_RACK] = OPENING_BOOK_MOVES_PER_RACK;
  header[OPENING_BOOK_HEADER_RECORD_BYTES] = OPENING_BOOK_RECORD_BYTES;
  header[OPENING_BOOK_HEADER_NUM_RACKS] = info->num_racks;
  header[OPENING_BOOK_HEADER_NUM_PRESENT] = info->num_present;
  book_split_hash(header, OPENING_BOOK_HEADER_KWG_HASH_LO, info->kwg_hash);
  book_split_hash(header, OPENING_BOOK_HEADER_LAYOUT_HASH_LO,
                  info->layout_hash);
  book_split_hash(header, OPENING_BOOK_HEADER_LD_HASH_LO, info->ld_hash);
  book_split_hash(header, OPENING_BOOK_HEADER_SOURCE_HASH_LO,
                  info->source_hash);
  header[OPENING_BOOK_HEADER_BINGO_BONUS] = (uint32_t)info->bingo_bonus;
  header[OPENING_BOOK_HEADER_GAME_VARIANT] = info->game_variant;
  header[OPENING_BOOK_HEADER_SETTINGS_BYTES] = settings_bytes;
  const size_t pad_bytes =
      header_bytes - OPENING_BOOK_MAGIC_BYTES - sizeof(header) - settings_bytes;
  const uint8_t zeros[OPENING_BOOK_HEADER_ALIGNMENT] = {0};

  FILE *stream = fopen_safe(filename, "wb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const bool written =
      fwrite(OPENING_BOOK_MAGIC, 1, OPENING_BOOK_MAGIC_BYTES, stream) ==
          OPENING_BOOK_MAGIC_BYTES &&
      fwrite_le_uint32s(header, OPENING_BOOK_HEADER_UINT32S, stream) &&
      fwrite(settings, 1, settings_bytes, stream) == settings_bytes &&
      fwrite(zeros, 1, pad_bytes, stream) == pad_bytes &&
      fwrite(records, sizeof(OpeningBookRecord), info->num_racks, stream) ==
          info->num_racks;
  const bool closed = fclose(stream) == 0;
  if (!written || !closed) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("could not write opening book %s", filename));
  }
}

static void book_push_malformed(ErrorStack *error_stack, const char *filename,
                                const char *problem) {
  error_stack_push(
      error_stack, ERROR_STATUS_RW_READ_ERROR,
      get_formatted_string("opening book %s %s", filename, problem));
}

// Reads the header and the settings into `book`.
static void book_read_header(OpeningBook *book, const char *filename,
                             uint32_t *header_bytes, ErrorStack *error_stack) {
  FILE *stream = fopen_safe(filename, "rb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char magic[OPENING_BOOK_MAGIC_BYTES];
  uint32_t header[OPENING_BOOK_HEADER_UINT32S];
  bool complete =
      fread(magic, 1, sizeof(magic), stream) == sizeof(magic) &&
      memcmp(magic, OPENING_BOOK_MAGIC, OPENING_BOOK_MAGIC_BYTES) == 0 &&
      fread_le_uint32s(header, OPENING_BOOK_HEADER_UINT32S, stream);
  if (!complete) {
    fclose_or_die(stream);
    book_push_malformed(error_stack, filename, "is not an opening book");
    return;
  }
  const uint32_t settings_bytes = header[OPENING_BOOK_HEADER_SETTINGS_BYTES];
  if (header[OPENING_BOOK_HEADER_VERSION] != OPENING_BOOK_VERSION ||
      settings_bytes > UINT32_MAX / 2 ||
      header[OPENING_BOOK_HEADER_HEADER_BYTES] !=
          book_header_bytes(settings_bytes) ||
      header[OPENING_BOOK_HEADER_PLIES] != OPENING_BOOK_PLIES ||
      header[OPENING_BOOK_HEADER_MOVES_PER_RACK] !=
          OPENING_BOOK_MOVES_PER_RACK ||
      header[OPENING_BOOK_HEADER_RECORD_BYTES] != OPENING_BOOK_RECORD_BYTES) {
    fclose_or_die(stream);
    book_push_malformed(error_stack, filename,
                        "has a format this build cannot read");
    return;
  }
  if (header[OPENING_BOOK_HEADER_RACK_SIZE] != RACK_SIZE ||
      header[OPENING_BOOK_HEADER_BOARD_DIM] != BOARD_DIM) {
    fclose_or_die(stream);
    char *problem = get_formatted_string(
        "is for racks of %u on a board of %u, but this build plays racks of "
        "%d on a board of %d",
        header[OPENING_BOOK_HEADER_RACK_SIZE],
        header[OPENING_BOOK_HEADER_BOARD_DIM], RACK_SIZE, BOARD_DIM);
    book_push_malformed(error_stack, filename, problem);
    free(problem);
    return;
  }
  book->settings = (char *)malloc_or_die((size_t)settings_bytes + 1);
  complete = fread(book->settings, 1, settings_bytes, stream) == settings_bytes;
  fclose_or_die(stream);
  book->settings[settings_bytes] = '\0';
  if (!complete) {
    book_push_malformed(error_stack, filename, "is truncated");
    return;
  }
  OpeningBookInfo *info = &book->info;
  info->num_racks = header[OPENING_BOOK_HEADER_NUM_RACKS];
  info->num_present = header[OPENING_BOOK_HEADER_NUM_PRESENT];
  info->kwg_hash = book_join_hash(header, OPENING_BOOK_HEADER_KWG_HASH_LO);
  info->layout_hash =
      book_join_hash(header, OPENING_BOOK_HEADER_LAYOUT_HASH_LO);
  info->ld_hash = book_join_hash(header, OPENING_BOOK_HEADER_LD_HASH_LO);
  info->source_hash =
      book_join_hash(header, OPENING_BOOK_HEADER_SOURCE_HASH_LO);
  info->bingo_bonus = (int32_t)header[OPENING_BOOK_HEADER_BINGO_BONUS];
  info->game_variant = header[OPENING_BOOK_HEADER_GAME_VARIANT];
  *header_bytes = header[OPENING_BOOK_HEADER_HEADER_BYTES];
}

void opening_book_destroy(OpeningBook *book) {
  if (book == NULL) {
    return;
  }
  if (book->records != NULL) {
    cmap_close(&book->map);
  }
  free(book->settings);
  free(book->name);
  free(book);
}

OpeningBook *opening_book_create(const char *data_paths, const char *name,
                                 ErrorStack *error_stack) {
  char *filename = data_filepaths_get_readable_filename(
      data_paths, name, DATA_FILEPATH_TYPE_OPENING_BOOK, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  OpeningBook *book = (OpeningBook *)calloc_or_die(1, sizeof(OpeningBook));
  uint32_t header_bytes = 0;
  book_read_header(book, filename, &header_bytes, error_stack);
  CMap map;
  memset(&map, 0, sizeof(map));
  if (error_stack_is_empty(error_stack) && !cmap_open(&map, filename, true)) {
    error_stack_push(error_stack,
                     errno == ENOENT ? ERROR_STATUS_FILEPATH_FILE_NOT_FOUND
                                     : ERROR_STATUS_RW_READ_ERROR,
                     get_formatted_string("could not map opening book %s: %s",
                                          filename, strerror(errno)));
  } else if (error_stack_is_empty(error_stack)) {
    const uint64_t expected_size =
        (uint64_t)header_bytes +
        (uint64_t)book->info.num_racks * OPENING_BOOK_RECORD_BYTES;
    if ((uint64_t)map.size != expected_size) {
      cmap_close(&map);
      book_push_malformed(error_stack, filename,
                          "is truncated or has extra bytes");
    } else {
      book->map = map;
      book->records =
          (const OpeningBookRecord *)((const uint8_t *)map.data + header_bytes);
    }
  }
  free(filename);
  if (!error_stack_is_empty(error_stack)) {
    opening_book_destroy(book);
    return NULL;
  }
  book->name = string_duplicate(name);
  return book;
}

const char *opening_book_get_name(const OpeningBook *book) {
  return book->name;
}

const OpeningBookInfo *opening_book_get_info(const OpeningBook *book) {
  return &book->info;
}

const char *opening_book_get_settings(const OpeningBook *book) {
  return book->settings;
}

bool opening_book_matches_game(const OpeningBook *book, const Game *game,
                               int player_index) {
  const KWG *kwg = player_get_kwg(game_get_player(game, player_index));
  const LetterDistribution *ld = game_get_ld(game);
  OpeningBookRanker ranker;
  opening_book_ranker_init(&ranker, ld);
  const OpeningBookInfo *info = &book->info;
  return kwg != NULL && info->kwg_hash == kwg_get_hash(kwg) &&
         info->ld_hash == ld_get_content_fingerprint(ld) &&
         info->num_racks == opening_book_ranker_get_num_racks(&ranker) &&
         info->layout_hash ==
             opening_move_board_layout_hash(game_get_board(game)) &&
         info->bingo_bonus == game_get_bingo_bonus(game) &&
         info->game_variant == (uint32_t)game_get_variant(game);
}

const OpeningBookRecord *opening_book_get_record(const OpeningBook *book,
                                                 uint32_t rank) {
  if (rank >= book->info.num_racks) {
    return NULL;
  }
  const OpeningBookRecord *record = &book->records[rank];
  if (record->num_moves == 0 ||
      record->num_moves > OPENING_BOOK_MOVES_PER_RACK) {
    return NULL;
  }
  return record;
}

const OpeningBookRecord *opening_book_lookup(const OpeningBook *book,
                                             const LetterDistribution *ld,
                                             const Rack *rack) {
  OpeningBookRanker ranker;
  opening_book_ranker_init(&ranker, ld);
  uint32_t rank = 0;
  if (!opening_book_ranker_rank(&ranker, rack, &rank)) {
    return NULL;
  }
  return opening_book_get_record(book, rank);
}
