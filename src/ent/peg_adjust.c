#include "peg_adjust.h"

#include "../def/rack_defs.h"
#include "../def/static_eval_defs.h"
#include "../util/fileproxy.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "data_filepaths.h"
#include "equity.h"
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>

struct PegAdjust {
  char *name;
  // One more than the table's last index. The values from there on are 0.
  int number_of_values;
  Equity values[PEG_ADJUST_MAX_VALUES_LENGTH];
  // Research only (lab/eqnet): a turnover value by (tiles in the bag, tiles
  // played), added to a placement's adjustment. NULL without "t" rows.
  Equity (*turnover)[RACK_SIZE + 1];
};

enum { PEG_ADJUST_TURNOVER_BAGS = 128 };

PegAdjust *peg_adjust_create_from_values(const char *name, const Equity *values,
                                         int number_of_values) {
  if (number_of_values < 0 || number_of_values > PEG_ADJUST_MAX_VALUES_LENGTH) {
    log_fatal("a pre-endgame adjustment table has 0 to %d values, not %d",
              PEG_ADJUST_MAX_VALUES_LENGTH, number_of_values);
  }
  PegAdjust *peg_adjust = malloc_or_die(sizeof(PegAdjust));
  peg_adjust->name = string_duplicate(name);
  peg_adjust->number_of_values = number_of_values;
  for (int index = 0; index < PEG_ADJUST_MAX_VALUES_LENGTH; index++) {
    peg_adjust->values[index] = index < number_of_values ? values[index] : 0;
  }
  peg_adjust->turnover = NULL;
  return peg_adjust;
}

void peg_adjust_destroy(PegAdjust *peg_adjust) {
  if (!peg_adjust) {
    return;
  }
  free(peg_adjust->name);
  free(peg_adjust->turnover);
  free(peg_adjust);
}

static void push_row_error(ErrorStack *error_stack, const char *filename,
                           int row_number, const char *reason) {
  error_stack_push(
      error_stack, ERROR_STATUS_PEG_ADJUST_INVALID_ROW,
      get_formatted_string("pre-endgame adjustment file %s, row %d: %s",
                           filename, row_number, reason));
}

// Whether field holds nothing but whitespace, which the number parsers would
// read as 0.
static bool field_is_blank(const char *field) {
  for (; *field != '\0'; field++) {
    if (!isspace((unsigned char)*field)) {
      return false;
    }
  }
  return true;
}

// Reads one "t,bag_low,bag_high,tiles_played,value" row (research only): the
// turnover value, in points, of a placement of tiles_played tiles from a bag
// of bag_low to bag_high tiles.
static void parse_turnover_row(const StringSplitter *fields,
                               const char *filename, int row_number,
                               Equity (*turnover)[RACK_SIZE + 1],
                               ErrorStack *error_stack) {
  if (string_splitter_get_number_of_items(fields) != 5) {
    push_row_error(error_stack, filename, row_number,
                   "expected t,bag_low,bag_high,tiles_played,value");
    return;
  }
  const int bag_low =
      string_to_int(string_splitter_get_item(fields, 1), error_stack);
  const int bag_high =
      string_to_int(string_splitter_get_item(fields, 2), error_stack);
  const int tiles_played =
      string_to_int(string_splitter_get_item(fields, 3), error_stack);
  const double value =
      string_to_double(string_splitter_get_item(fields, 4), error_stack);
  if (!error_stack_is_empty(error_stack) || bag_low < 1 ||
      bag_high < bag_low || bag_high >= PEG_ADJUST_TURNOVER_BAGS ||
      tiles_played < 1 || tiles_played > RACK_SIZE || !isfinite(value) ||
      fabs(value) > PEG_ADJUST_MAX_ABS_VALUE) {
    push_row_error(error_stack, filename, row_number, "invalid turnover row");
    return;
  }
  for (int bag = bag_low; bag <= bag_high; bag++) {
    turnover[bag][tiles_played] = double_to_equity(value);
  }
}

// Reads one "index,value" row into values, marking its index as given and
// raising number_of_values to cover it.
static void parse_row(const char *row, const char *filename, int row_number,
                      Equity values[PEG_ADJUST_MAX_VALUES_LENGTH],
                      bool given[PEG_ADJUST_MAX_VALUES_LENGTH],
                      int *number_of_values, ErrorStack *error_stack) {
  StringSplitter *fields = split_string(row, ',', false);
  if (string_splitter_get_number_of_items(fields) != 2) {
    push_row_error(error_stack, filename, row_number,
                   "expected two fields, an index and a value");
    string_splitter_destroy(fields);
    return;
  }
  if (field_is_blank(string_splitter_get_item(fields, 0)) ||
      field_is_blank(string_splitter_get_item(fields, 1))) {
    push_row_error(error_stack, filename, row_number,
                   "expected two fields, an index and a value");
    string_splitter_destroy(fields);
    return;
  }
  const int index =
      string_to_int(string_splitter_get_item(fields, 0), error_stack);
  if (!error_stack_is_empty(error_stack)) {
    push_row_error(error_stack, filename, row_number, "invalid index");
    string_splitter_destroy(fields);
    return;
  }
  if (index < 0 || index >= PEG_ADJUST_MAX_VALUES_LENGTH) {
    char *reason = get_formatted_string("index must be from 0 to %d",
                                        PEG_ADJUST_MAX_VALUES_LENGTH - 1);
    push_row_error(error_stack, filename, row_number, reason);
    free(reason);
    string_splitter_destroy(fields);
    return;
  }
  const double value =
      string_to_double(string_splitter_get_item(fields, 1), error_stack);
  string_splitter_destroy(fields);
  if (!error_stack_is_empty(error_stack)) {
    push_row_error(error_stack, filename, row_number, "invalid value");
    return;
  }
  if (!isfinite(value) || fabs(value) > PEG_ADJUST_MAX_ABS_VALUE) {
    char *reason = get_formatted_string(
        "value must be a number of points from %g to %g",
        -PEG_ADJUST_MAX_ABS_VALUE, PEG_ADJUST_MAX_ABS_VALUE);
    push_row_error(error_stack, filename, row_number, reason);
    free(reason);
    return;
  }
  if (given[index]) {
    push_row_error(error_stack, filename, row_number, "index given twice");
    return;
  }
  given[index] = true;
  values[index] = double_to_equity(value);
  if (index >= *number_of_values) {
    *number_of_values = index + 1;
  }
}

PegAdjust *peg_adjust_create(const char *data_paths, const char *name,
                             ErrorStack *error_stack) {
  char *filename = data_filepaths_get_readable_filename(
      data_paths, name, DATA_FILEPATH_TYPE_PEG_ADJUST, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(filename);
    return NULL;
  }
  char *contents = fileproxy_get_string_from_filename(filename, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(contents);
    free(filename);
    return NULL;
  }
  Equity values[PEG_ADJUST_MAX_VALUES_LENGTH] = {0};
  bool given[PEG_ADJUST_MAX_VALUES_LENGTH] = {false};
  int number_of_values = 0;
  Equity (*turnover)[RACK_SIZE + 1] = NULL;
  StringSplitter *rows = split_string_by_newline(contents, false);
  const int number_of_rows = string_splitter_get_number_of_items(rows);
  for (int row_idx = 0;
       row_idx < number_of_rows && error_stack_is_empty(error_stack);
       row_idx++) {
    char *row = string_duplicate(string_splitter_get_item(rows, row_idx));
    trim_whitespace(row);
    if (row[0] != '\0' && row[0] != '#') {
      if (row[0] == 't' && row[1] == ',') {
        if (turnover == NULL) {
          turnover = calloc_or_die(PEG_ADJUST_TURNOVER_BAGS, sizeof(*turnover));
        }
        StringSplitter *fields = split_string(row, ',', false);
        parse_turnover_row(fields, filename, row_idx + 1, turnover,
                           error_stack);
        string_splitter_destroy(fields);
      } else {
        parse_row(row, filename, row_idx + 1, values, given, &number_of_values,
                  error_stack);
      }
    }
    free(row);
  }
  string_splitter_destroy(rows);
  free(contents);
  free(filename);
  if (!error_stack_is_empty(error_stack)) {
    free(turnover);
    return NULL;
  }
  PegAdjust *peg_adjust =
      peg_adjust_create_from_values(name, values, number_of_values);
  peg_adjust->turnover = turnover;
  return peg_adjust;
}

const char *peg_adjust_get_name(const PegAdjust *peg_adjust) {
  return peg_adjust->name;
}

int peg_adjust_get_number_of_values(const PegAdjust *peg_adjust) {
  return peg_adjust->number_of_values;
}

Equity peg_adjust_get_value(const PegAdjust *peg_adjust, int index) {
  return peg_adjust->values[index];
}

Equity peg_adjust_get_placement_value(const PegAdjust *peg_adjust,
                                      int number_of_tiles_in_bag,
                                      int tiles_played) {
  if (!peg_adjust || number_of_tiles_in_bag == 0) {
    return 0;
  }
  Equity turnover = 0;
  if (peg_adjust->turnover != NULL &&
      number_of_tiles_in_bag < PEG_ADJUST_TURNOVER_BAGS) {
    turnover = peg_adjust->turnover[number_of_tiles_in_bag][tiles_played];
  }
  const int index = number_of_tiles_in_bag - tiles_played + RACK_SIZE;
  if (index >= peg_adjust->number_of_values) {
    return turnover;
  }
  return peg_adjust->values[index] + turnover;
}

void peg_adjust_fill_by_tiles_played(const PegAdjust *peg_adjust,
                                     int number_of_tiles_in_bag,
                                     Equity by_tiles_played[RACK_SIZE + 1]) {
  by_tiles_played[0] = 0;
  for (int tiles_played = 1; tiles_played <= RACK_SIZE; tiles_played++) {
    by_tiles_played[tiles_played] = peg_adjust_get_placement_value(
        peg_adjust, number_of_tiles_in_bag, tiles_played);
  }
}

int peg_adjust_get_bag_class(const PegAdjust *peg_adjust,
                             int number_of_tiles_in_bag) {
  if (peg_adjust && peg_adjust->turnover != NULL) {
    // A turnover table can differ at every bag.
    return number_of_tiles_in_bag;
  }
  // At least 1, which keeps the empty bag apart from the bags with tiles.
  int number_of_values = 1;
  if (peg_adjust && peg_adjust->number_of_values > number_of_values) {
    number_of_values = peg_adjust->number_of_values;
  }
  return number_of_tiles_in_bag < number_of_values ? number_of_tiles_in_bag
                                                   : number_of_values;
}
