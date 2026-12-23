#include "console.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

void tui_console_clear(TuiConsole *console) {
  console->first = 0;
  console->count = 0;
  console->scroll = 0;
}

static void add_line(TuiConsole *console, TuiConsoleLineKind kind,
                     const char *text, size_t len) {
  int slot = 0;
  if (console->count < TUI_CONSOLE_MAX_LINES) {
    slot = (console->first + console->count) % TUI_CONSOLE_MAX_LINES;
    console->count++;
  } else {
    slot = console->first;
    console->first = (console->first + 1) % TUI_CONSOLE_MAX_LINES;
  }
  TuiConsoleLine *line = &console->lines[slot];
  if (len >= sizeof(line->text)) {
    len = sizeof(line->text) - 1;
  }
  memcpy(line->text, text, len);
  line->text[len] = '\0';
  line->kind = kind;
}

void tui_console_add(TuiConsole *console, TuiConsoleLineKind kind,
                     const char *text) {
  const char *start = text;
  for (;;) {
    const char *newline = strchr(start, '\n');
    if (newline == NULL) {
      add_line(console, kind, start, strlen(start));
      break;
    }
    add_line(console, kind, start, (size_t)(newline - start));
    start = newline + 1;
  }
  console->scroll = 0;
}

const TuiConsoleLine *tui_console_line(const TuiConsole *console,
                                       int line_idx) {
  if (line_idx < 0 || line_idx >= console->count) {
    return NULL;
  }
  return &console->lines[(console->first + line_idx) % TUI_CONSOLE_MAX_LINES];
}

void tui_console_scroll(TuiConsole *console, int delta) {
  int scroll = console->scroll + delta;
  const int max_scroll = console->count > 0 ? console->count - 1 : 0;
  if (scroll > max_scroll) {
    scroll = max_scroll;
  }
  if (scroll < 0) {
    scroll = 0;
  }
  console->scroll = scroll;
}

static bool is_continuation_byte(char ch) {
  return ((unsigned char)ch & 0xC0) == 0x80;
}

// Finds the row of `text` starting at `start`: sets `*row_end` past its
// last byte and returns where the next row starts (the end of `text`
// after the last row).
static const char *next_row(const char *start, int width,
                            const char **row_end) {
  const char *pos = start;
  const char *last_space = NULL;
  int cols = 0;
  while (*pos != '\0' && cols < width) {
    if (*pos == ' ') {
      last_space = pos;
    }
    pos++;
    while (is_continuation_byte(*pos)) {
      pos++;
    }
    cols++;
  }
  if (*pos == '\0') {
    *row_end = pos;
    return pos;
  }
  if (*pos == ' ') {
    *row_end = pos;
    return pos + 1;
  }
  if (last_space != NULL && last_space > start) {
    *row_end = last_space;
    return last_space + 1;
  }
  *row_end = pos;
  return pos;
}

int tui_console_wrapped_rows(const char *text, int width) {
  if (width < 1) {
    return 1;
  }
  int rows = 0;
  const char *start = text;
  do {
    const char *row_end = NULL;
    start = next_row(start, width, &row_end);
    rows++;
  } while (*start != '\0');
  return rows;
}

void tui_console_wrapped_row(const char *text, int width, int row_idx,
                             char *out, size_t out_size) {
  if (out_size == 0) {
    return;
  }
  out[0] = '\0';
  if (width < 1) {
    return;
  }
  const char *start = text;
  for (int idx = 0;; idx++) {
    const char *row_end = NULL;
    const char *next = next_row(start, width, &row_end);
    if (idx == row_idx) {
      (void)snprintf(out, out_size, "%.*s", (int)(row_end - start), start);
      return;
    }
    if (*next == '\0') {
      return;
    }
    start = next;
  }
}
