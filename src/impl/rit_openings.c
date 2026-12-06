#include "rit_openings.h"

#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bit_rack.h"
#include "../ent/board.h"
#include "../ent/board_layout.h"
#include "../ent/game.h"
#include "../ent/klv.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/opening_move.h"
#include "../ent/player.h"
#include "../ent/players_data.h"
#include "../ent/rack.h"
#include "../ent/rack_info_table.h"
#include "../ent/validated_move.h"
#include "../util/fnv.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "gameplay.h"
#include "rack_draw.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OPENINGS_FORMAT "magpie-openings"
#define OPENINGS_EXCHANGE_PREFIX "(exch "
#define OPENINGS_EXCHANGE_SUFFIX ")"

enum {
  OPENINGS_VERSION = 1,
  // Longer than any play of RACK_SIZE tiles in either notation.
  OPENINGS_MAX_PLAY_BYTES = 64,
  // A job id is a UUID; its first 8 characters name it in the label.
  OPENINGS_LABEL_JOB_CHARS = 8,
};

// The header keys the file must state, in the order of
// openings_header_keys.
typedef enum {
  OPENINGS_KEY_FORMAT,
  OPENINGS_KEY_VERSION,
  OPENINGS_KEY_LEXICON,
  OPENINGS_KEY_LETTER_DISTRIBUTION,
  OPENINGS_KEY_LAYOUT,
  OPENINGS_KEY_BINGO_BONUS,
  OPENINGS_KEY_VARIANT,
  OPENINGS_KEY_RACK_SIZE,
  OPENINGS_KEY_RACKS,
  OPENINGS_KEY_RULE,
  OPENINGS_KEY_SOURCE_JOB,
  NUMBER_OF_OPENINGS_KEYS,
} openings_key_t;

static const char *const openings_header_keys[NUMBER_OF_OPENINGS_KEYS] = {
    "format", "version",     "lexicon",   "letter_distribution",
    "layout", "bingo_bonus", "variant",   "rack_size",
    "racks",  "rule",        "source_job"};

// What attaching works through: the file, split into lines in place, and the
// game the plays are checked in.
typedef struct OpeningsReader {
  const char *filename;
  char *contents;
  const char *header[NUMBER_OF_OPENINGS_KEYS];
  // The first play's line and its number, once the header is read.
  char *plays;
  int plays_line_number;
  PlayersData *players_data;
  LetterDistribution *ld;
  BoardLayout *layout;
  Game *game;
} OpeningsReader;

static void openings_push_error(ErrorStack *error_stack,
                                const OpeningsReader *reader, int line_number,
                                const char *message) {
  if (line_number > 0) {
    error_stack_push(error_stack, ERROR_STATUS_CONVERT_MALFORMED_OPENINGS,
                     get_formatted_string("openings file %s, line %d: %s",
                                          reader->filename, line_number,
                                          message));
  } else {
    error_stack_push(error_stack, ERROR_STATUS_CONVERT_MALFORMED_OPENINGS,
                     get_formatted_string("openings file %s: %s",
                                          reader->filename, message));
  }
}

// Ends the line that starts at `line` in place, dropping a carriage return,
// and returns the next line's start, or NULL after the last line.
static char *openings_end_line(char *line) {
  char *newline = strchr(line, '\n');
  char *next = NULL;
  if (newline != NULL) {
    *newline = '\0';
    next = newline + 1;
  }
  const size_t length = strlen(line);
  if (length > 0 && line[length - 1] == '\r') {
    line[length - 1] = '\0';
  }
  return next;
}

static int openings_header_key_index(const char *key, size_t key_length) {
  for (int key_idx = 0; key_idx < NUMBER_OF_OPENINGS_KEYS; key_idx++) {
    const char *name = openings_header_keys[key_idx];
    if (strlen(name) == key_length && strncmp(name, key, key_length) == 0) {
      return key_idx;
    }
  }
  return -1;
}

// Reads the `# key value` lines up to the first play.
static void openings_read_header(OpeningsReader *reader,
                                 ErrorStack *error_stack) {
  char *line = reader->contents;
  int line_number = 1;
  while (line != NULL && line[0] == '#') {
    char *next = openings_end_line(line);
    const char *key = line + 1;
    while (*key == ' ') {
      key++;
    }
    const char *key_end = strchr(key, ' ');
    if (key_end != NULL) {
      const int key_idx =
          openings_header_key_index(key, (size_t)(key_end - key));
      const char *value = key_end;
      while (*value == ' ') {
        value++;
      }
      if (key_idx >= 0 && reader->header[key_idx] == NULL) {
        reader->header[key_idx] = value;
      }
    }
    line = next;
    line_number++;
  }
  reader->plays = line;
  reader->plays_line_number = line_number;
  for (int key_idx = 0; key_idx < NUMBER_OF_OPENINGS_KEYS; key_idx++) {
    if (reader->header[key_idx] == NULL) {
      char *message = get_formatted_string("the header has no '%s'",
                                           openings_header_keys[key_idx]);
      openings_push_error(error_stack, reader, 0, message);
      free(message);
      return;
    }
  }
  if (!strings_equal(reader->header[OPENINGS_KEY_FORMAT], OPENINGS_FORMAT) ||
      string_to_int(reader->header[OPENINGS_KEY_VERSION], error_stack) !=
          OPENINGS_VERSION ||
      !error_stack_is_empty(error_stack)) {
    error_stack_reset(error_stack);
    openings_push_error(error_stack, reader, 0,
                        "not a version 1 magpie-openings file");
    return;
  }
  const int rack_size =
      string_to_int(reader->header[OPENINGS_KEY_RACK_SIZE], error_stack);
  if (!error_stack_is_empty(error_stack) || rack_size != RACK_SIZE) {
    error_stack_reset(error_stack);
    char *message = get_formatted_string(
        "its racks have %s tiles, but this build's have %d",
        reader->header[OPENINGS_KEY_RACK_SIZE], RACK_SIZE);
    openings_push_error(error_stack, reader, 0, message);
    free(message);
  }
}

// Loads the lexicon, letter distribution and layout the header names, and
// makes the game the plays are checked in.
static void openings_create_game(OpeningsReader *reader, const char *data_paths,
                                 ErrorStack *error_stack) {
  const char *lexicon = reader->header[OPENINGS_KEY_LEXICON];
  const game_variant_t variant =
      get_game_variant_type_from_name(reader->header[OPENINGS_KEY_VARIANT]);
  if (variant == GAME_VARIANT_UNKNOWN) {
    openings_push_error(error_stack, reader, 0, "its variant is unknown");
    return;
  }
  const int bingo_bonus =
      string_to_int(reader->header[OPENINGS_KEY_BINGO_BONUS], error_stack);
  if (!error_stack_is_empty(error_stack)) {
    openings_push_error(error_stack, reader, 0, "its bingo bonus is malformed");
    return;
  }
  reader->players_data = players_data_create(false);
  players_data_set(reader->players_data, PLAYERS_DATA_TYPE_KWG, data_paths,
                   lexicon, lexicon, false, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  reader->ld =
      ld_create(data_paths, reader->header[OPENINGS_KEY_LETTER_DISTRIBUTION],
                error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  reader->layout = board_layout_create();
  board_layout_load(reader->layout, data_paths,
                    reader->header[OPENINGS_KEY_LAYOUT], error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const GameArgs game_args = {.players_data = reader->players_data,
                              .board_layout = reader->layout,
                              .ld = reader->ld,
                              .game_variant = variant,
                              .bingo_bonus = bingo_bonus,
                              .seed = 0};
  reader->game = game_create(&game_args);
}

// Writes `play` in the notation move validation reads into `out`: an
// exchange "(exch TILES)" becomes "ex TILES", and a placement is unchanged.
static bool openings_play_to_move_string(const char *play, char *out,
                                         size_t out_bytes) {
  const size_t length = strlen(play);
  const size_t prefix_length = strlen(OPENINGS_EXCHANGE_PREFIX);
  if (length >= out_bytes) {
    return false;
  }
  if (strncmp(play, OPENINGS_EXCHANGE_PREFIX, prefix_length) != 0) {
    memcpy(out, play, length + 1);
    return true;
  }
  if (length <= prefix_length + 1 || play[length - 1] != ')') {
    return false;
  }
  const int tiles_length = (int)(length - prefix_length - 1);
  (void)snprintf(out, out_bytes, "ex %.*s", tiles_length, play + prefix_length);
  return true;
}

// Checks one `rack<TAB>play` line and stores its play in `openings`.
static void openings_read_play(const OpeningsReader *reader,
                               const RackInfoTable *rit, OpeningMove *openings,
                               char *line, int line_number,
                               ErrorStack *error_stack) {
  char *tab = strchr(line, '\t');
  if (tab == NULL || tab == line || tab[1] == '\0' ||
      strchr(tab + 1, '\t') != NULL) {
    openings_push_error(error_stack, reader, line_number,
                        "expected rack<TAB>play");
    return;
  }
  *tab = '\0';
  const char *rack_string = line;
  const char *play = tab + 1;
  char move_string[OPENINGS_MAX_PLAY_BYTES];
  if (!openings_play_to_move_string(play, move_string, sizeof(move_string))) {
    char *message = get_formatted_string("malformed play '%s'", play);
    openings_push_error(error_stack, reader, line_number, message);
    free(message);
    return;
  }
  const Game *game = reader->game;
  return_rack_to_bag(game, 0);
  if (draw_rack_string_from_bag(game, 0, rack_string) != RACK_SIZE) {
    char *message =
        get_formatted_string("'%s' is not a full rack", rack_string);
    openings_push_error(error_stack, reader, line_number, message);
    free(message);
    return;
  }
  ValidatedMoves *validated_moves =
      validated_moves_create(game, 0, move_string, false, false, error_stack);
  OpeningMove opening;
  const bool encoded =
      error_stack_is_empty(error_stack) &&
      validated_moves_get_number_of_moves(validated_moves) == 1 &&
      opening_move_encode(validated_moves_get_move(validated_moves, 0),
                          &opening);
  validated_moves_destroy(validated_moves);
  if (!encoded) {
    char *message = get_formatted_string("'%s' is not a legal play of %s", play,
                                         rack_string);
    openings_push_error(error_stack, reader, line_number, message);
    free(message);
    return;
  }
  const BitRack bit_rack = bit_rack_create_from_rack(
      reader->ld, player_get_rack(game_get_player(game, 0)));
  const RackInfoTableEntry *entry = rack_info_table_lookup(rit, &bit_rack);
  if (entry == NULL) {
    char *message = get_formatted_string(
        "the rack info table has no entry for %s", rack_string);
    openings_push_error(error_stack, reader, line_number, message);
    free(message);
    return;
  }
  OpeningMove *slot = &openings[entry - rit->entries];
  if (opening_move_get_kind(slot) != OPENING_MOVE_KIND_NONE) {
    char *message = get_formatted_string("%s is given twice", rack_string);
    openings_push_error(error_stack, reader, line_number, message);
    free(message);
    return;
  }
  *slot = opening;
}

// Reads every play into `openings` (zeroed, one per table entry), and
// returns how many there were.
static int openings_read_plays(const OpeningsReader *reader,
                               const RackInfoTable *rit, OpeningMove *openings,
                               ErrorStack *error_stack) {
  int num_plays = 0;
  int line_number = reader->plays_line_number;
  char *line = reader->plays;
  while (line != NULL && error_stack_is_empty(error_stack)) {
    char *next = openings_end_line(line);
    if (line[0] == '#') {
      openings_push_error(error_stack, reader, line_number,
                          "a header line after the plays");
    } else if (line[0] != '\0') {
      openings_read_play(reader, rit, openings, line, line_number, error_stack);
      num_plays++;
    } else if (next != NULL) {
      openings_push_error(error_stack, reader, line_number, "an empty line");
    }
    line = next;
    line_number++;
  }
  return num_plays;
}

static uint64_t openings_source_hash(const char *contents) {
  uint64_t hash = FNV_64_OFFSET_BASIS;
  for (const char *byte = contents; *byte != '\0'; byte++) {
    hash = fnv64a_step(hash, (uint64_t)(uint8_t)*byte);
  }
  return hash;
}

uint64_t rit_openings_file_source_hash(const char *openings_filename,
                                       ErrorStack *error_stack) {
  char *contents = get_string_from_file(openings_filename, error_stack);
  const uint64_t hash =
      error_stack_is_empty(error_stack) ? openings_source_hash(contents) : 0;
  free(contents);
  return hash;
}

static void openings_reader_destroy(OpeningsReader *reader) {
  game_destroy(reader->game);
  board_layout_destroy(reader->layout);
  ld_destroy(reader->ld);
  players_data_destroy(reader->players_data);
  free(reader->contents);
}

int rit_openings_attach(RackInfoTable *rit, const char *data_paths,
                        const char *openings_filename,
                        ErrorStack *error_stack) {
  OpeningsReader reader;
  memset(&reader, 0, sizeof(reader));
  reader.filename = openings_filename;
  if (rit->version < RIT_FIRST_VERSION_WITH_INPUTS) {
    openings_push_error(error_stack, &reader, 0,
                        "the rack info table is too old to hold openings; "
                        "rebuild it with 'convert klvwmp2rit'");
    return 0;
  }
  reader.contents = get_string_from_file(openings_filename, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    openings_reader_destroy(&reader);
    return 0;
  }
  RitOpeningsInfo info;
  memset(&info, 0, sizeof(info));
  info.source_hash = openings_source_hash(reader.contents);
  openings_read_header(&reader, error_stack);
  if (error_stack_is_empty(error_stack)) {
    openings_create_game(&reader, data_paths, error_stack);
  }
  if (!error_stack_is_empty(error_stack)) {
    openings_reader_destroy(&reader);
    return 0;
  }
  const KWG *kwg = players_data_get_kwg(reader.players_data, 0);
  info.kwg_hash = kwg_get_hash(kwg);
  if (rit->kwg_hash != 0 && rit->kwg_hash != info.kwg_hash) {
    char *message = get_formatted_string(
        "its plays are words of %s, which the rack info table is not for",
        reader.header[OPENINGS_KEY_LEXICON]);
    openings_push_error(error_stack, &reader, 0, message);
    free(message);
    openings_reader_destroy(&reader);
    return 0;
  }
  OpeningMove *openings = (OpeningMove *)calloc_or_die(
      rit->num_entries > 0 ? rit->num_entries : 1, sizeof(OpeningMove));
  const int num_plays =
      openings_read_plays(&reader, rit, openings, error_stack);
  if (error_stack_is_empty(error_stack)) {
    const int expected =
        string_to_int(reader.header[OPENINGS_KEY_RACKS], error_stack);
    if (!error_stack_is_empty(error_stack) || expected != num_plays) {
      error_stack_reset(error_stack);
      char *message =
          get_formatted_string("the header says %s racks, but it has %d",
                               reader.header[OPENINGS_KEY_RACKS], num_plays);
      openings_push_error(error_stack, &reader, 0, message);
      free(message);
    }
  }
  if (!error_stack_is_empty(error_stack)) {
    free(openings);
    openings_reader_destroy(&reader);
    return 0;
  }
  const Game *game = reader.game;
  info.layout_hash = opening_move_board_layout_hash(game_get_board(game));
  info.bingo_bonus = game_get_bingo_bonus(game);
  info.game_variant = (uint32_t)game_get_variant(game);
  (void)snprintf(info.label, sizeof(info.label), "%s %s %.*s",
                 reader.header[OPENINGS_KEY_LEXICON],
                 reader.header[OPENINGS_KEY_RULE], OPENINGS_LABEL_JOB_CHARS,
                 reader.header[OPENINGS_KEY_SOURCE_JOB]);
  rack_info_table_set_openings(rit, openings, &info);
  openings_reader_destroy(&reader);
  return num_plays;
}

bool rit_openings_match_game(const RackInfoTable *rit, const Game *game,
                             int player_index) {
  if (rit == NULL || !rack_info_table_has_openings(rit)) {
    return false;
  }
  const RitOpeningsInfo *info = rack_info_table_get_openings_info(rit);
  const KWG *kwg = player_get_kwg(game_get_player(game, player_index));
  return kwg != NULL && info->kwg_hash == kwg_get_hash(kwg) &&
         info->layout_hash ==
             opening_move_board_layout_hash(game_get_board(game)) &&
         info->bingo_bonus == game_get_bingo_bonus(game) &&
         info->game_variant == (uint32_t)game_get_variant(game);
}

bool rit_openings_get_move(const RackInfoTable *rit, const Game *game,
                           int player_index, Move *move) {
  if (board_get_tiles_played(game_get_board(game)) != 0) {
    return false;
  }
  const Player *player = game_get_player(game, player_index);
  const Rack *rack = player_get_rack(player);
  if (rack_get_total_letters(rack) != RACK_SIZE) {
    return false;
  }
  const BitRack bit_rack = bit_rack_create_from_rack(game_get_ld(game), rack);
  const RackInfoTableEntry *entry = rack_info_table_lookup(rit, &bit_rack);
  if (entry == NULL) {
    return false;
  }
  const OpeningMove *opening = rack_info_table_get_opening(rit, entry);
  Move decoded;
  if (opening == NULL || !opening_move_decode(opening, &decoded)) {
    return false;
  }
  Rack leave;
  rack_copy(&leave, rack);
  for (int tile_idx = 0; tile_idx < move_get_tiles_played(&decoded);
       tile_idx++) {
    const MachineLetter ml = move_get_tile(&decoded, tile_idx);
    const MachineLetter rack_ml =
        get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml;
    // Only a corrupt file holds a play of tiles the rack lacks.
    if (rack_ml >= rack_get_dist_size(&leave) ||
        rack_get_letter(&leave, rack_ml) == 0) {
      return false;
    }
    rack_take_letter(&leave, rack_ml);
  }
  move_copy(move, &decoded);
  if (move_get_type(move) != GAME_EVENT_PASS) {
    move_set_equity(move,
                    move_get_score(move) +
                        klv_get_leave_value(player_get_klv(player), &leave));
  }
  return true;
}
