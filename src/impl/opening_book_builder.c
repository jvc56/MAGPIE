#include "opening_book_builder.h"

#include "../def/rack_defs.h"
#include "../ent/game.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../ent/opening_book.h"
#include "../ent/opening_move.h"
#include "../ent/player.h"
#include "../util/fnv.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "opening_game.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define POOLED_FORMAT "magpie-pooled-openings"

enum {
  POOLED_VERSION = 1,
};

// What building works through.
typedef struct BookBuilder {
  const char *filename;
  FILE *stream;
  char *line;
  size_t line_capacity;
  int line_number;
  uint64_t source_hash;
  char *settings;
  OpeningGame *opening_game;
  OpeningBookRanker ranker;
  OpeningBookRecord *records;
  OpeningBookInfo info;
} BookBuilder;

static void builder_push_error(ErrorStack *error_stack,
                               const BookBuilder *builder, int line_number,
                               const char *message) {
  if (line_number > 0) {
    error_stack_push(error_stack, ERROR_STATUS_CONVERT_MALFORMED_OPENINGS,
                     get_formatted_string("pooled file %s, line %d: %s",
                                          builder->filename, line_number,
                                          message));
  } else {
    error_stack_push(
        error_stack, ERROR_STATUS_CONVERT_MALFORMED_OPENINGS,
        get_formatted_string("pooled file %s: %s", builder->filename, message));
  }
}

// Reads the next line into builder->line without its line end, adding it to
// the source hash. Returns false at the end of the file.
static bool builder_read_line(BookBuilder *builder) {
  const int64_t length = getline_ignore_carriage_return(
      &builder->line, &builder->line_capacity, builder->stream);
  if (length <= 0) {
    return false;
  }
  if (builder->line[length - 1] == '\n') {
    builder->line[length - 1] = '\0';
  }
  builder->line_number++;
  for (const char *byte = builder->line; *byte != '\0'; byte++) {
    builder->source_hash =
        fnv64a_step(builder->source_hash, (uint64_t)(uint8_t)*byte);
  }
  builder->source_hash = fnv64a_step(builder->source_hash, (uint64_t)'\n');
  return true;
}

// Reads the header line, loads the game it names, and allocates the records.
static void builder_read_header(BookBuilder *builder, const char *data_paths,
                                ErrorStack *error_stack) {
  if (!builder_read_line(builder)) {
    builder_push_error(error_stack, builder, 0, "it is empty");
    return;
  }
  const JsonValue *header = json_parse(builder->line, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    builder_push_error(error_stack, builder, 1, "the header is not JSON");
    return;
  }
  const JsonValue *job = json_object_get(header, "job");
  const JsonValue *job_settings = json_object_get(job, "job");
  const JsonValue *opening_racks = json_object_get(job, "opening_racks");
  const char *format = json_get_string_or_null(header, "format");
  if (format == NULL || !strings_equal(format, POOLED_FORMAT) ||
      json_get_int_or(header, "version", 0) != POOLED_VERSION ||
      job_settings == NULL || opening_racks == NULL) {
    json_destroy(header);
    builder_push_error(error_stack, builder, 1,
                       "not a version 1 magpie-pooled-openings file");
    return;
  }
  const char *lexicon = json_get_string(header, "lexicon", error_stack);
  const char *ld_name =
      json_get_string(job_settings, "letter_distribution", error_stack);
  const char *layout = json_get_string(job_settings, "layout", error_stack);
  const char *variant = json_get_string(job_settings, "variant", error_stack);
  const int64_t bingo_bonus =
      json_get_int(job_settings, "bingo_bonus", error_stack);
  const int64_t rack_size =
      json_get_int(opening_racks, "rack_size", error_stack);
  const int64_t total_racks =
      json_get_int(opening_racks, "total_racks", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    json_destroy(header);
    builder_push_error(error_stack, builder, 1,
                       "the header lacks a setting the book needs");
    return;
  }
  if (rack_size != RACK_SIZE) {
    char *message = get_formatted_string(
        "its racks have %lld tiles, but this build's have %d",
        (long long)rack_size, RACK_SIZE);
    json_destroy(header);
    builder_push_error(error_stack, builder, 1, message);
    free(message);
    return;
  }
  builder->opening_game =
      opening_game_create(data_paths, lexicon, ld_name, layout, variant,
                          (int)bingo_bonus, error_stack);
  json_destroy(header);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  builder->settings = string_duplicate(builder->line);
  const Game *game = opening_game_get_game(builder->opening_game);
  opening_book_ranker_init(&builder->ranker, game_get_ld(game));
  const uint64_t num_racks =
      opening_book_ranker_get_num_racks(&builder->ranker);
  if (num_racks > UINT32_MAX || total_racks < 0 ||
      (uint64_t)total_racks > num_racks) {
    builder_push_error(error_stack, builder, 1,
                       "its total_racks is more than the full racks there are");
    return;
  }
  OpeningBookInfo *info = &builder->info;
  info->num_racks = (uint32_t)num_racks;
  info->num_present = (uint32_t)total_racks;
  info->kwg_hash = kwg_get_hash(player_get_kwg(game_get_player(game, 0)));
  info->layout_hash = opening_move_board_layout_hash(game_get_board(game));
  info->ld_hash = ld_get_content_fingerprint(game_get_ld(game));
  info->bingo_bonus = (int32_t)game_get_bingo_bonus(game);
  info->game_variant = (uint32_t)game_get_variant(game);
  builder->records = (OpeningBookRecord *)calloc_or_die(
      num_racks > 0 ? (size_t)num_racks : 1, sizeof(OpeningBookRecord));
}

// Reads an integer field of a rack line in [min, max].
static bool builder_get_int(const JsonValue *object, const char *key,
                            int64_t min, int64_t max, int64_t *value) {
  double number = 0.0;
  if (!json_number(json_object_get(object, key), &number) ||
      !(number >= (double)min && number <= (double)max) ||
      number != (double)(int64_t)number) {
    return false;
  }
  *value = (int64_t)number;
  return true;
}

// Reads one play of the rack player 0 holds into `book_move`. Returns an
// error message, which the caller frees, or NULL.
static char *builder_read_move(const BookBuilder *builder,
                               const JsonValue *move_json,
                               OpeningBookMove *book_move,
                               ErrorStack *error_stack) {
  const char *play = json_get_string_or_null(move_json, "move");
  if (play == NULL) {
    return string_duplicate("a play has no move");
  }
  if (!opening_game_encode_play(builder->opening_game, play, &book_move->move,
                                error_stack)) {
    error_stack_reset(error_stack);
    return get_formatted_string("'%s' is not a legal play of the rack", play);
  }
  int64_t score = 0;
  int64_t iterations = 0;
  int64_t votes = 0;
  double win_pct = 0.0;
  double utility = 0.0;
  double equity = 0.0;
  const JsonValue *plies = json_object_get(move_json, "plies");
  if (!builder_get_int(move_json, "score", 0, OPENING_MOVE_MAX_SCORE, &score) ||
      !builder_get_int(move_json, "iterations", 1, UINT32_MAX, &iterations) ||
      !builder_get_int(move_json, "votes", 0, UINT8_MAX, &votes) ||
      !json_number(json_object_get(move_json, "win_pct"), &win_pct) ||
      !json_number(json_object_get(move_json, "utility"), &utility) ||
      !json_number(json_object_get(move_json, "equity"), &equity) ||
      !json_is_array(plies) || json_array_length(plies) != OPENING_BOOK_PLIES) {
    return get_formatted_string("'%s' lacks a statistic", play);
  }
  if (score != opening_move_get_score(&book_move->move)) {
    return get_formatted_string("'%s' scores %d, not %lld", play,
                                opening_move_get_score(&book_move->move),
                                (long long)score);
  }
  double ply_scores[OPENING_BOOK_PLIES];
  double ply_bingo_pcts[OPENING_BOOK_PLIES];
  for (int ply_idx = 0; ply_idx < OPENING_BOOK_PLIES; ply_idx++) {
    const JsonValue *ply = json_array_get(plies, ply_idx);
    if (!json_is_array(ply) || json_array_length(ply) != 2 ||
        !json_number(json_array_get(ply, 0), &ply_scores[ply_idx]) ||
        !json_number(json_array_get(ply, 1), &ply_bingo_pcts[ply_idx])) {
      return get_formatted_string("'%s' has a malformed ply", play);
    }
  }
  if (!opening_book_move_set_stats(book_move, (uint32_t)iterations, win_pct,
                                   utility, equity, ply_scores, ply_bingo_pcts,
                                   (int)votes)) {
    return get_formatted_string("'%s' has a statistic out of the book's range",
                                play);
  }
  return NULL;
}

// Reads one rack line into its record. Returns an error message, which the
// caller frees, or NULL.
static char *builder_read_rack(BookBuilder *builder, const JsonValue *rack_json,
                               ErrorStack *error_stack) {
  const char *rack_string = json_get_string_or_null(rack_json, "rack");
  if (rack_string == NULL) {
    return string_duplicate("a line has no rack");
  }
  if (!opening_game_set_rack(builder->opening_game, rack_string)) {
    return get_formatted_string("'%s' is not a full rack", rack_string);
  }
  const Game *game = opening_game_get_game(builder->opening_game);
  uint32_t rank = 0;
  if (!opening_book_ranker_rank(
          &builder->ranker, player_get_rack(game_get_player(game, 0)), &rank)) {
    return get_formatted_string("'%s' is not a full rack", rack_string);
  }
  OpeningBookRecord *record = &builder->records[rank];
  if (record->num_moves != 0) {
    return get_formatted_string("%s is given twice", rack_string);
  }
  const JsonValue *moves = json_object_get(rack_json, "moves");
  const int num_moves = json_is_array(moves) ? json_array_length(moves) : 0;
  int64_t sims = 0;
  int64_t top_votes = 0;
  int64_t runner_up_votes = 0;
  int64_t ranked = 0;
  if (num_moves < 1 || num_moves > OPENING_BOOK_MOVES_PER_RACK ||
      !builder_get_int(rack_json, "sims", 1, UINT8_MAX, &sims) ||
      !builder_get_int(rack_json, "top_votes", 0, UINT8_MAX, &top_votes) ||
      !builder_get_int(rack_json, "runner_up_votes", 0, UINT8_MAX,
                       &runner_up_votes) ||
      !builder_get_int(rack_json, "ranked", 0, UINT16_MAX, &ranked)) {
    return get_formatted_string(
        "%s needs 1 to %d plays and its sims, votes and ranked count",
        rack_string, OPENING_BOOK_MOVES_PER_RACK);
  }
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    char *message = builder_read_move(builder, json_array_get(moves, move_idx),
                                      &record->moves[move_idx], error_stack);
    if (message != NULL) {
      memset(record, 0, sizeof(*record));
      char *with_rack = get_formatted_string("%s: %s", rack_string, message);
      free(message);
      return with_rack;
    }
  }
  record->num_sims = (uint8_t)sims;
  record->top_votes = (uint8_t)top_votes;
  record->runner_up_votes = (uint8_t)runner_up_votes;
  record->flags = json_get_bool_or(rack_json, "no_consensus", false)
                      ? OPENING_BOOK_FLAG_NO_CONSENSUS
                      : 0;
  record->num_ranked[0] = (uint8_t)(ranked & 0xFF);
  record->num_ranked[1] = (uint8_t)(ranked >> 8);
  record->num_moves = (uint8_t)num_moves;
  return NULL;
}

// Reads every rack line. Returns how many there were.
static int builder_read_racks(BookBuilder *builder, ErrorStack *error_stack) {
  int num_racks = 0;
  while (error_stack_is_empty(error_stack) && builder_read_line(builder)) {
    if (builder->line[0] == '\0') {
      continue;
    }
    const JsonValue *rack_json = json_parse(builder->line, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      builder_push_error(error_stack, builder, builder->line_number,
                         "not JSON");
      break;
    }
    char *message = builder_read_rack(builder, rack_json, error_stack);
    json_destroy(rack_json);
    if (message != NULL) {
      builder_push_error(error_stack, builder, builder->line_number, message);
      free(message);
      break;
    }
    num_racks++;
  }
  return num_racks;
}

int opening_book_build(const char *data_paths, const char *pooled_filename,
                       const char *book_filename, ErrorStack *error_stack) {
  BookBuilder builder;
  memset(&builder, 0, sizeof(builder));
  builder.filename = pooled_filename;
  builder.source_hash = FNV_64_OFFSET_BASIS;
  builder.stream = fopen_safe(pooled_filename, "rb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return 0;
  }
  builder_read_header(&builder, data_paths, error_stack);
  int num_racks = 0;
  if (error_stack_is_empty(error_stack)) {
    num_racks = builder_read_racks(&builder, error_stack);
  }
  if (error_stack_is_empty(error_stack) &&
      (uint32_t)num_racks != builder.info.num_present) {
    char *message =
        get_formatted_string("the job has %u racks, but the file has %d",
                             builder.info.num_present, num_racks);
    builder_push_error(error_stack, &builder, 0, message);
    free(message);
  }
  fclose_or_die(builder.stream);
  if (error_stack_is_empty(error_stack)) {
    builder.info.source_hash = builder.source_hash;
    opening_book_write(book_filename, &builder.info, builder.settings,
                       builder.records, error_stack);
  }
  free(builder.records);
  free(builder.settings);
  free(builder.line);
  opening_game_destroy(builder.opening_game);
  return error_stack_is_empty(error_stack) ? num_racks : 0;
}
