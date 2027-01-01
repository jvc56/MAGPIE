#include "board_layout_files.h"

#include "../compat/cpath.h"
#include "../def/board_defs.h"
#include "../ent/board_layout.h"
#include "../ent/bonus_square.h"
#include "../ent/data_filepaths.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "data_fetch.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void board_layout_write_json_fields(StringBuilder *sb,
                                    const BoardLayout *layout, bool *first) {
  json_write_string_field(sb, "name", board_layout_get_name(layout), first);
  json_write_raw_key(sb, "start", first);
  string_builder_add_formatted_string(sb, "[%d,%d]",
                                      board_layout_get_start_coord(layout, 0),
                                      board_layout_get_start_coord(layout, 1));
  json_write_array_start(sb, "rows", first);
  for (int row = 0; row < BOARD_DIM; row++) {
    char squares[BOARD_DIM + 1];
    for (int col = 0; col < BOARD_DIM; col++) {
      squares[col] =
          bonus_square_to_char(board_layout_get_bonus_square(layout, row, col));
    }
    squares[BOARD_DIM] = '\0';
    if (row > 0) {
      string_builder_add_char(sb, ',');
    }
    json_write_quoted(sb, squares);
  }
  json_write_array_end(sb);
}

bool board_layout_is_built_in(const char *name) {
  // The last two are the names a GCG gives the first two.
  const char *const built_in[] = {"standard15", "standard21", "CrosswordGame",
                                  "SuperCrosswordGame"};
  for (size_t name_idx = 0; name_idx < sizeof(built_in) / sizeof(built_in[0]);
       name_idx++) {
    if (strings_iequal(name, built_in[name_idx])) {
      return true;
    }
  }
  return false;
}

// The layout's name: its file's, without the folder or extension.
static char *board_layout_name_from_path(const char *path) {
  const char *name = path;
  for (const char *cursor = path; *cursor; cursor++) {
    if (*cursor == '/' || *cursor == '\\') {
      name = cursor + 1;
    }
  }
  char *result = string_duplicate(name);
  char *dot = strrchr(result, '.');
  if (dot) {
    *dot = '\0';
  }
  return result;
}

void board_layout_write_json_list(StringBuilder *sb, const char *data_paths) {
  ErrorStack *errors = error_stack_create();
  StringList *paths = data_filepaths_get_all_data_path_names(
      data_paths, DATA_FILEPATH_TYPE_LAYOUT, errors);
  // No layouts at all is an empty list.
  error_stack_reset(errors);
  string_builder_add_char(sb, '[');
  const int count = paths ? string_list_get_count(paths) : 0;
  char **names = calloc_or_die((size_t)count + 1, sizeof(char *));
  int num_names = 0;
  for (int path_idx = 0; path_idx < count; path_idx++) {
    char *name =
        board_layout_name_from_path(string_list_get_string(paths, path_idx));
    // A name in two data folders is the first one's, as loading it finds it.
    bool listed = !data_filepaths_is_safe_name(name);
    for (int name_idx = 0; name_idx < num_names && !listed; name_idx++) {
      listed = strings_equal(names[name_idx], name);
    }
    BoardLayout *layout = board_layout_create();
    if (!listed) {
      board_layout_load_unchecked(layout, data_paths, name, errors);
    }
    if (listed || !error_stack_is_empty(errors)) {
      error_stack_reset(errors);
      free(name);
    } else {
      if (num_names > 0) {
        string_builder_add_char(sb, ',');
      }
      names[num_names++] = name;
      bool first = true;
      json_write_object_start(sb);
      board_layout_write_json_fields(sb, layout, &first);
      json_write_raw_key(sb, "builtIn", &first);
      string_builder_add_string(sb, board_layout_is_built_in(name) ? "true"
                                                                   : "false");
      board_layout_check_multipliers(layout, errors);
      if (!error_stack_is_empty(errors)) {
        char *problem = error_stack_get_string_and_reset(errors);
        json_write_string_field(sb, "problem", problem, &first);
        free(problem);
      }
      json_write_object_end(sb);
    }
    board_layout_destroy(layout);
  }
  string_builder_add_char(sb, ']');
  for (int name_idx = 0; name_idx < num_names; name_idx++) {
    free(names[name_idx]);
  }
  free(names);
  string_list_destroy(paths);
  error_stack_destroy(errors);
}

static bool board_layout_is_open(const BoardLayout *layout, int row, int col) {
  return row >= 0 && row < BOARD_DIM && col >= 0 && col < BOARD_DIM &&
         !bonus_square_is_brick(
             board_layout_get_bonus_square(layout, row, col));
}

// Whether a word can be played on the start square: it isn't a brick, nor
// walled in by bricks and the board's edge.
static bool board_layout_can_be_started(const BoardLayout *layout) {
  const int row = board_layout_get_start_coord(layout, 0);
  const int col = board_layout_get_start_coord(layout, 1);
  return board_layout_is_open(layout, row, col) &&
         (board_layout_is_open(layout, row - 1, col) ||
          board_layout_is_open(layout, row + 1, col) ||
          board_layout_is_open(layout, row, col - 1) ||
          board_layout_is_open(layout, row, col + 1));
}

static bool board_layout_check_own_name(const char *name,
                                        ErrorStack *error_stack) {
  // A dot would be taken for the file's extension.
  if (!data_filepaths_is_safe_name(name) || strchr(name, '.') ||
      string_length(name) > BOARD_LAYOUT_MAX_NAME_LENGTH) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
        get_formatted_string("A board layout's name is letters, digits, - and "
                             "_, at most %d of them.",
                             BOARD_LAYOUT_MAX_NAME_LENGTH));
    return false;
  }
  if (board_layout_is_built_in(name)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
        get_formatted_string("%s is MAGPIE's own board layout. Give yours "
                             "another name.",
                             name));
    return false;
  }
  return true;
}

void board_layout_save(const char *data_paths, const char *name,
                       const char *text, ErrorStack *error_stack) {
  if (!board_layout_check_own_name(name, error_stack)) {
    return;
  }
  BoardLayout *layout = board_layout_create();
  StringSplitter *lines = split_string_by_newline(text, true);
  board_layout_parse_split_file(layout, name, lines, error_stack);
  string_splitter_destroy(lines);
  if (error_stack_is_empty(error_stack) &&
      !board_layout_can_be_started(layout)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
        string_duplicate("The first word has nowhere to go: the start square "
                         "can't be a brick, and needs an open square beside "
                         "it."));
  }
  board_layout_destroy(layout);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char *data_dir = cpath_list_first(data_paths);
  char *folder = get_formatted_string("%s/layouts", data_dir);
  if (!data_fetch_make_directories(folder)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
                     get_formatted_string("Couldn't create %s.", folder));
  }
  free(folder);
  if (error_stack_is_empty(error_stack)) {
    char *path = data_filepaths_get_writable_filename(
        data_dir, name, DATA_FILEPATH_TYPE_LAYOUT, error_stack);
    if (error_stack_is_empty(error_stack)) {
      write_string_to_file(path, "w", text, error_stack);
    }
    free(path);
  }
  free(data_dir);
}

void board_layout_delete(const char *data_paths, const char *name,
                         ErrorStack *error_stack) {
  if (!board_layout_check_own_name(name, error_stack)) {
    return;
  }
  char *data_dir = cpath_list_first(data_paths);
  char *path = data_filepaths_get_writable_filename(
      data_dir, name, DATA_FILEPATH_TYPE_LAYOUT, error_stack);
  if (error_stack_is_empty(error_stack) && remove(path) != 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
        get_formatted_string("Couldn't delete the board layout %s.", name));
  }
  free(path);
  free(data_dir);
}
