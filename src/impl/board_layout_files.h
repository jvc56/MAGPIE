#ifndef BOARD_LAYOUT_FILES_H
#define BOARD_LAYOUT_FILES_H

// Board layouts for the GUI (engine_dispatch.c): the layouts in the data
// folders as JSON, and the user's own, saved to and deleted from the first
// of them, where `-bdn <name>` and a GCG's #board-layout find them too.

#include "../ent/board_layout.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include <stdbool.h>

enum {
  // The longest name of a layout saved here.
  BOARD_LAYOUT_MAX_NAME_LENGTH = 40,
};

// Writes `layout`'s fields into the JSON object being written: "name",
// "start" as [row, column], and "rows", a string of BOARD_DIM characters for
// each, as a layout file has them (bonus_square.h).
void board_layout_write_json_fields(StringBuilder *sb,
                                    const BoardLayout *layout, bool *first);

// Whether `name` is a layout of MAGPIE's own, which nothing here changes.
bool board_layout_is_built_in(const char *name);

// Writes a JSON array of the layouts found in `data_paths`, by name, each
// with its fields and "builtIn". A file that can't be read, or that is for
// another board size, is left out.
void board_layout_write_json_list(StringBuilder *sb, const char *data_paths);

// Saves `text`, a layout file's contents, as `name` in the first of
// `data_paths`, in place of any there. Nothing is written unless the name can
// be used, the text reads as a layout, and a game can be started on it.
void board_layout_save(const char *data_paths, const char *name,
                       const char *text, ErrorStack *error_stack);

// Deletes the layout `name` from the first of `data_paths`.
void board_layout_delete(const char *data_paths, const char *name,
                         ErrorStack *error_stack);

#endif
