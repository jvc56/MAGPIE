#include "render_console.h"

#include "console.h"
#include "game_state.h"
#include "render_common.h"
#include "render_layout.h"
#include "theme.h"
#include "tui_ui_types.h"
#include <notcurses/notcurses.h>
#include <stdbool.h>
#include <stdio.h>

static ThemeRgb line_fg(const Theme *theme, TuiConsoleLineKind kind) {
  switch (kind) {
  case TUI_CONSOLE_LINE_HEADING:
    return theme->accent_fg;
  case TUI_CONSOLE_LINE_DIM:
    return theme->dim_fg;
  default:
    return theme->fg;
  }
}

// The oldest line in view when the view is scrolled back `scroll` lines
// and holds `rows` rows of `width` columns, filled from the bottom.
static int first_line_in_view(const TuiConsole *console, int scroll, int width,
                              int rows) {
  int line_idx = console->count - 1 - scroll;
  int rows_left = rows;
  while (line_idx > 0) {
    rows_left -= tui_console_wrapped_rows(
        tui_console_line(console, line_idx)->text, width);
    if (rows_left <= 0) {
      return line_idx;
    }
    line_idx--;
  }
  return line_idx < 0 ? 0 : line_idx;
}

// Scrolls the view so the selected line shows, after the selection moved.
static void reveal_selected(TuiConsole *console, int width, int rows) {
  if (!console->reveal_selected || console->selected < 0) {
    console->reveal_selected = false;
    return;
  }
  console->reveal_selected = false;
  if (console->selected > console->count - 1 - console->scroll) {
    console->scroll = console->count - 1 - console->selected;
    return;
  }
  while (console->scroll < console->count - 1 &&
         first_line_in_view(console, console->scroll, width, rows) >
             console->selected) {
    console->scroll++;
  }
}

void render_console_panel(struct ncplane *plane, const Theme *theme,
                          TuiGameState *state, const Layout *L) {
  TuiConsole *console = &state->console;
  console->view_row_count = 0;
  if (!L->has_console) {
    return;
  }
  const int height = L->console_bottom - L->console_top + 1;
  const int width = L->console_right - L->console_left + 1;
  const bool focused = state->focused_panel == TUI_FOCUS_CONSOLE;
  const int text_left = L->console_left + 2;
  const int text_width = width - 4;
  const int first_row = L->console_top + 1;
  const int last_row = L->console_bottom - 1;
  if (text_width >= 1 && last_row >= first_row) {
    reveal_selected(console, text_width, last_row - first_row + 1);
  }
  char title[32];
  if (console->scroll > 0) {
    (void)snprintf(title, sizeof(title), "Console (%d more below)",
                   console->scroll);
  } else {
    (void)snprintf(title, sizeof(title), "Console");
  }
  draw_box_styled(plane, theme, L->console_top, L->console_left, height, width,
                  title, TUI_FOCUS_CONSOLE, focused);
  if (text_width < 1 || last_row < first_row) {
    return;
  }

  int view_rows = last_row - first_row + 1;
  if (view_rows > TUI_CONSOLE_VIEW_MAX_ROWS) {
    view_rows = TUI_CONSOLE_VIEW_MAX_ROWS;
  }
  console->view_top_row = last_row - view_rows + 1;
  console->view_row_count = view_rows;
  for (int row_idx = 0; row_idx < view_rows; row_idx++) {
    console->view_lines[row_idx] = -1;
  }
  // Fill from the bottom up: the newest line not scrolled past, then
  // older ones, each wrapped to the panel.
  int row = last_row;
  char wrapped[TUI_CONSOLE_LINE_MAX];
  for (int line_idx = console->count - 1 - console->scroll;
       line_idx >= 0 && row >= first_row; line_idx--) {
    const TuiConsoleLine *line = tui_console_line(console, line_idx);
    const int rows = tui_console_wrapped_rows(line->text, text_width);
    const bool selected = line_idx == console->selected;
    for (int wrapped_idx = rows - 1; wrapped_idx >= 0 && row >= first_row;
         wrapped_idx--) {
      if (selected) {
        theme_apply_bg(plane, focused ? theme->accent_fg : theme->subtle_bg);
        theme_apply_fg(plane, focused ? theme->bg : theme->fg);
        for (int col = text_left - 1; col <= text_left + text_width; col++) {
          ncplane_putstr_yx(plane, row, col, " ");
        }
      } else {
        theme_apply_bg(plane, theme->bg);
        theme_apply_fg(plane, line_fg(theme, line->kind));
      }
      tui_console_wrapped_row(line->text, text_width, wrapped_idx, wrapped,
                              sizeof(wrapped));
      ncplane_putstr_yx(plane, row, text_left, wrapped);
      if (row >= console->view_top_row) {
        console->view_lines[row - console->view_top_row] = line_idx;
      }
      row--;
    }
  }
  theme_apply_bg(plane, theme->bg);
}
