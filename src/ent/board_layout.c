#include "board_layout.h"

#include "../def/board_defs.h"
#include "../def/multiplier_defs.h"
#include "../def/rack_defs.h"
#include "../util/fileproxy.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "bonus_square.h"
#include "data_filepaths.h"
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct BoardLayout {
  char *name;
  int start_coords[2];
  BonusSquare bonus_squares[BOARD_DIM * BOARD_DIM];
};

int board_layout_get_index(int row, int col) { return row * BOARD_DIM + col; }

BonusSquare board_layout_get_bonus_square(const BoardLayout *bl, int row,
                                          int col) {
  return bl->bonus_squares[board_layout_get_index(row, col)];
}

int board_layout_get_start_coord(const BoardLayout *bl, int index) {
  return bl->start_coords[index];
}

BoardLayout *board_layout_create(void) {
  BoardLayout *bl = calloc_or_die(1, sizeof(BoardLayout));
  return bl;
}

void board_layout_parse_split_start_coords(
    int start_coords[2], const StringSplitter *starting_coords,
    ErrorStack *error_stack) {

  if (string_splitter_get_number_of_items(starting_coords) != 2) {
    error_stack_push(
        error_stack, ERROR_STATUS_BOARD_LAYOUT_MALFORMED_START_COORDS,
        string_duplicate(
            "invalid starting coordinates, expected 2 comma separated values"));
    return;
  }

  for (int i = 0; i < 2; i++) {
    const int lane_start_value = string_to_int(
        string_splitter_get_item(starting_coords, i), error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_push(error_stack,
                       ERROR_STATUS_BOARD_LAYOUT_MALFORMED_START_COORDS,
                       get_formatted_string("invalid starting coordinate '%d'",
                                            lane_start_value));
      return;
    }
    if (lane_start_value < 0 || lane_start_value >= BOARD_DIM) {
      error_stack_push(
          error_stack, ERROR_STATUS_BOARD_LAYOUT_OUT_OF_BOUNDS_START_COORDS,
          get_formatted_string("starting coordinate out of bounds: %d",
                               lane_start_value));
      return;
    }
    start_coords[i] = lane_start_value;
  }
}

// The most that a play of up to RACK_SIZE new tiles can multiply the tile on
// tile_idx by, between the bricks at start_idx - 1 and end_idx. The other new
// tiles go on the squares with the greatest word multipliers.
static uint64_t get_tile_potential(const BonusSquare *line, int start_idx,
                                   int end_idx, int tile_idx) {
  bool is_used[BOARD_DIM] = {false};
  is_used[tile_idx] = true;
  const uint64_t tile_word_multiplier =
      bonus_square_get_word_multiplier(line[tile_idx]);
  const uint64_t letter_multiplier =
      bonus_square_get_letter_multiplier(line[tile_idx]);
  uint64_t word_multiplier = tile_word_multiplier;
  for (int num_tiles = 1; num_tiles < (RACK_SIZE); num_tiles++) {
    int best_idx = tile_idx;
    uint64_t best_multiplier = 1;
    for (int idx = start_idx; idx < end_idx; idx++) {
      const uint64_t multiplier = bonus_square_get_word_multiplier(line[idx]);
      if (!is_used[idx] && multiplier > best_multiplier) {
        best_idx = idx;
        best_multiplier = multiplier;
      }
    }
    is_used[best_idx] = true;
    word_multiplier *= best_multiplier;
  }
  // In the play's word, and in a word that crosses it at the tile.
  return (word_multiplier + tile_word_multiplier) * letter_multiplier;
}

// The most that a play along the line, a row or a column, can multiply a tile
// by.
static uint64_t get_line_potential(const BonusSquare *line) {
  uint64_t potential = 0;
  int start_idx = 0;
  while (start_idx < BOARD_DIM) {
    int end_idx = start_idx;
    while (end_idx < BOARD_DIM && !bonus_square_is_brick(line[end_idx])) {
      end_idx++;
    }
    for (int tile_idx = start_idx; tile_idx < end_idx; tile_idx++) {
      const uint64_t tile_potential =
          get_tile_potential(line, start_idx, end_idx, tile_idx);
      if (tile_potential > potential) {
        potential = tile_potential;
      }
    }
    start_idx = end_idx + 1;
  }
  return potential;
}

static void add_line_name(StringBuilder *sb, bool is_row, int line_idx) {
  if (is_row) {
    string_builder_add_formatted_string(sb, "%d", line_idx + 1);
  } else {
    string_builder_add_char(sb, (char)('A' + line_idx));
  }
}

// Adds the rows, or the columns, that could multiply a tile by more than
// MAX_TILE_MULTIPLIER, each with its potential: "rows 1-3 (2190), row 8 (732)".
static void add_lines_over_limit(StringBuilder *sb,
                                 const BonusSquare *bonus_squares,
                                 bool is_row) {
  uint64_t potentials[BOARD_DIM];
  for (int line_idx = 0; line_idx < BOARD_DIM; line_idx++) {
    BonusSquare line[BOARD_DIM];
    for (int idx = 0; idx < BOARD_DIM; idx++) {
      line[idx] = bonus_squares[is_row ? board_layout_get_index(line_idx, idx)
                                       : board_layout_get_index(idx, line_idx)];
    }
    potentials[line_idx] = get_line_potential(line);
  }
  const char *line_type = is_row ? "row" : "column";
  int first_idx = 0;
  while (first_idx < BOARD_DIM) {
    int last_idx = first_idx;
    while (last_idx + 1 < BOARD_DIM &&
           potentials[last_idx + 1] == potentials[first_idx]) {
      last_idx++;
    }
    if (potentials[first_idx] > MAX_TILE_MULTIPLIER) {
      string_builder_add_formatted_string(
          sb, "%s%s%s ", string_builder_length(sb) > 0 ? ", " : "", line_type,
          first_idx == last_idx ? "" : "s");
      add_line_name(sb, is_row, first_idx);
      if (first_idx != last_idx) {
        string_builder_add_char(sb, '-');
        add_line_name(sb, is_row, last_idx);
      }
      string_builder_add_formatted_string(sb, " (%" PRIu64 ")",
                                          potentials[first_idx]);
    }
    first_idx = last_idx + 1;
  }
}

void board_layout_check_multipliers(const BoardLayout *bl,
                                    ErrorStack *error_stack) {
  StringBuilder *lines = string_builder_create();
  add_lines_over_limit(lines, bl->bonus_squares, true);
  add_lines_over_limit(lines, bl->bonus_squares, false);
  if (string_builder_length(lines) > 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_BOARD_LAYOUT_MULTIPLIER_TOO_LARGE,
        get_formatted_string(
            "one play can multiply a tile by at most %d, but on board layout "
            "'%s' a play of %d tiles could multiply one by more: %s",
            MAX_TILE_MULTIPLIER, bl->name, RACK_SIZE,
            string_builder_peek(lines)));
  }
  string_builder_destroy(lines);
}

// Moves what source holds to bl, unless an error refused it, and destroys
// source.
static void take_if_valid(BoardLayout *bl, BoardLayout *source,
                          const ErrorStack *error_stack) {
  if (error_stack_is_empty(error_stack)) {
    free(bl->name);
    *bl = *source;
    source->name = NULL;
  }
  board_layout_destroy(source);
}

static void parse_split_file(BoardLayout *bl, const char *board_layout_name,
                             const StringSplitter *file_lines,
                             ErrorStack *error_stack) {
  const int number_of_rows = string_splitter_get_number_of_items(file_lines);

  if (number_of_rows != BOARD_DIM + 1) {
    error_stack_push(
        error_stack, ERROR_STATUS_BOARD_LAYOUT_INVALID_NUMBER_OF_ROWS,
        get_formatted_string("invalid number of rows in the board layout file, "
                             "expected the first row to be the starting "
                             "coordinates and the rest to be the board for a "
                             "total of %d rows, got: %d",
                             BOARD_DIM + 1, number_of_rows));
    return;
  }

  StringSplitter *starting_coords =
      split_string(string_splitter_get_item(file_lines, 0), ',', true);

  int tmp_start_coords[2];

  board_layout_parse_split_start_coords(tmp_start_coords, starting_coords,
                                        error_stack);

  string_splitter_destroy(starting_coords);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  BonusSquare tmp_bonus_squares[BOARD_DIM * BOARD_DIM];
  for (int row = 0; row < BOARD_DIM; row++) {
    const char *layout_row = string_splitter_get_item(file_lines, row + 1);
    if (string_length(layout_row) != BOARD_DIM) {
      error_stack_push(error_stack,
                       ERROR_STATUS_BOARD_LAYOUT_INVALID_NUMBER_OF_COLS,
                       get_formatted_string(
                           "board layout has an invalid number of columns: %zu",
                           string_length(layout_row)));
      return;
    }
    for (int col = 0; col < BOARD_DIM; col++) {
      const char bonus_square_char = layout_row[col];
      const int index = board_layout_get_index(row, col);
      const BonusSquare bonus_square =
          bonus_square_from_char(bonus_square_char);
      if (bonus_square_is_invalid(bonus_square)) {
        error_stack_push(
            error_stack, ERROR_STATUS_BOARD_LAYOUT_INVALID_BONUS_SQUARE,
            get_formatted_string("encountered invalid bonus square: %c",
                                 bonus_square_char));
        return;
      }
      tmp_bonus_squares[index] = bonus_square;
    }
  }
  memcpy(bl->bonus_squares, tmp_bonus_squares, sizeof(tmp_bonus_squares));
  memcpy(bl->start_coords, tmp_start_coords, sizeof(tmp_start_coords));
  free(bl->name);
  bl->name = string_duplicate(board_layout_name);
}

void board_layout_parse_split_file(BoardLayout *bl,
                                   const char *board_layout_name,
                                   const StringSplitter *file_lines,
                                   ErrorStack *error_stack) {
  BoardLayout *parsed = board_layout_create();
  parse_split_file(parsed, board_layout_name, file_lines, error_stack);
  if (error_stack_is_empty(error_stack)) {
    board_layout_check_multipliers(parsed, error_stack);
  }
  take_if_valid(bl, parsed, error_stack);
}

void board_layout_load_unchecked(BoardLayout *bl, const char *data_paths,
                                 const char *board_layout_name,
                                 ErrorStack *error_stack) {
  char *layout_filename = data_filepaths_get_readable_filename(
      data_paths, board_layout_name, DATA_FILEPATH_TYPE_LAYOUT, error_stack);
  if (error_stack_is_empty(error_stack)) {
    char *file_contents =
        fileproxy_get_string_from_filename(layout_filename, error_stack);
    if (error_stack_is_empty(error_stack)) {
      StringSplitter *layout_rows =
          split_string_by_newline(file_contents, error_stack);
      if (error_stack_is_empty(error_stack)) {
        parse_split_file(bl, board_layout_name, layout_rows, error_stack);
      }
      string_splitter_destroy(layout_rows);
    }
    free(file_contents);
  }
  free(layout_filename);
}

void board_layout_load(BoardLayout *bl, const char *data_paths,
                       const char *board_layout_name, ErrorStack *error_stack) {
  BoardLayout *loaded = board_layout_create();
  board_layout_load_unchecked(loaded, data_paths, board_layout_name,
                              error_stack);
  if (error_stack_is_empty(error_stack)) {
    board_layout_check_multipliers(loaded, error_stack);
  }
  take_if_valid(bl, loaded, error_stack);
}

char *board_layout_get_default_name(void) {
  return get_formatted_string("standard%d", BOARD_DIM);
}

const char *board_layout_get_name(const BoardLayout *bl) { return bl->name; }

bool board_layout_is_name_default(const char *board_layout_name) {
  char *default_layout_name = board_layout_get_default_name();
  bool is_default = strings_equal(default_layout_name, board_layout_name);
  free(default_layout_name);
  return is_default;
}

BoardLayout *board_layout_create_default(const char *data_paths,
                                         ErrorStack *error_stack) {
  BoardLayout *bl = board_layout_create();
  char *default_layout_name = board_layout_get_default_name();
  board_layout_load(bl, data_paths, default_layout_name, error_stack);
  free(default_layout_name);
  if (!error_stack_is_empty(error_stack)) {
    board_layout_destroy(bl);
    bl = NULL;
  }
  return bl;
}

void board_layout_destroy(BoardLayout *bl) {
  if (!bl) {
    return;
  }
  free(bl->name);
  free(bl);
}