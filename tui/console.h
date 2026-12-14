#ifndef TUI_CONSOLE_H
#define TUI_CONSOLE_H

#include <stdbool.h>
#include <stddef.h>

// The Console panel's log: the output of console commands (/infer and
// the like), oldest first. It keeps the last TUI_CONSOLE_MAX_LINES
// lines; the renderer wraps long ones to the panel's width.
enum {
  TUI_CONSOLE_MAX_LINES = 400,
  TUI_CONSOLE_LINE_MAX = 240,
  // Most rows the renderer records the lines of, for clicks.
  TUI_CONSOLE_VIEW_MAX_ROWS = 160,
};

typedef enum {
  TUI_CONSOLE_LINE_TEXT,
  // Starts a command's output: which turn and command it is for.
  TUI_CONSOLE_LINE_HEADING,
  // Secondary detail and hints.
  TUI_CONSOLE_LINE_DIM,
} TuiConsoleLineKind;

typedef struct {
  char text[TUI_CONSOLE_LINE_MAX];
  TuiConsoleLineKind kind;
  // The History turn the line links to (choosing the line goes there),
  // or -1.
  int turn_idx;
} TuiConsoleLine;

typedef struct {
  // A ring: line `first` is the oldest of `count`.
  TuiConsoleLine lines[TUI_CONSOLE_MAX_LINES];
  int first;
  int count;
  // How many lines the view is scrolled back from the newest; 0 follows
  // new output.
  int scroll;
  // The selected linked line, or -1; reveal_selected asks the renderer
  // to scroll it into view.
  int selected;
  bool reveal_selected;
  // The line on each row of the panel at the last render (-1 for none),
  // from screen row view_top_row, for clicks. Written by the renderer.
  int view_top_row;
  int view_row_count;
  int view_lines[TUI_CONSOLE_VIEW_MAX_ROWS];
} TuiConsole;

void tui_console_clear(TuiConsole *console);

// Appends `text`, dropping the oldest line when the log is full. A
// newline in `text` starts another line of the same kind. New output
// scrolls the view back to the newest line.
void tui_console_add(TuiConsole *console, TuiConsoleLineKind kind,
                     const char *text);

// tui_console_add for a line that links to History turn `turn_idx`.
void tui_console_add_link(TuiConsole *console, TuiConsoleLineKind kind,
                          const char *text, int turn_idx);

// Replaces the text and kind of the newest line (as a progress line
// updates in place), or adds the line when the log is empty.
void tui_console_set_last(TuiConsole *console, TuiConsoleLineKind kind,
                          const char *text);

// Moves the selection to the next linked line `delta` (1 or -1) lines
// newer (or older), from the newest (or oldest) linked line when none is
// selected. Returns false, leaving it, when there's none that way.
bool tui_console_select_link(TuiConsole *console, int delta);

// The History turn the selected line links to, or -1.
int tui_console_selected_turn(const TuiConsole *console);

// Line `line_idx` of the log, 0 being the oldest; NULL past the end.
const TuiConsoleLine *tui_console_line(const TuiConsole *console, int line_idx);

// Scrolls the view back (positive `delta`) or forward through the log,
// stopping at its oldest and newest lines.
void tui_console_scroll(TuiConsole *console, int delta);

// How many rows `text` takes wrapped to `width` columns (at least 1).
// Columns are counted as UTF-8 code points.
int tui_console_wrapped_rows(const char *text, int width);

// Copies wrapped row `row_idx` of `text` (as tui_console_wrapped_rows
// counts them) into `out`. Rows break after the last space that fits,
// or mid-word when a word is wider than `width`.
void tui_console_wrapped_row(const char *text, int width, int row_idx,
                             char *out, size_t out_size);

#endif
