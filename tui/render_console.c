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

void render_console_panel(struct ncplane *plane, const Theme *theme,
                          const TuiGameState *state, const Layout *L) {
  if (!L->has_console) {
    return;
  }
  const TuiConsole *console = &state->console;
  const int height = L->console_bottom - L->console_top + 1;
  const int width = L->console_right - L->console_left + 1;
  char title[32];
  if (console->scroll > 0) {
    (void)snprintf(title, sizeof(title), "Console (%d more below)",
                   console->scroll);
  } else {
    (void)snprintf(title, sizeof(title), "Console");
  }
  draw_box_styled(plane, theme, L->console_top, L->console_left, height, width,
                  title, TUI_FOCUS_CONSOLE,
                  state->focused_panel == TUI_FOCUS_CONSOLE);

  const int text_left = L->console_left + 2;
  const int text_width = width - 4;
  const int first_row = L->console_top + 1;
  const int last_row = L->console_bottom - 1;
  if (text_width < 1 || last_row < first_row) {
    return;
  }
  theme_apply_bg(plane, theme->bg);
  if (console->count == 0) {
    theme_apply_fg(plane, theme->dim_fg);
    const char *hint =
        "/infer shows what the opponent kept on the selected turn";
    char hint_row[TUI_CONSOLE_LINE_MAX];
    const int hint_rows = tui_console_wrapped_rows(hint, text_width);
    for (int row_idx = 0;
         row_idx < hint_rows && first_row + row_idx <= last_row; row_idx++) {
      tui_console_wrapped_row(hint, text_width, row_idx, hint_row,
                              sizeof(hint_row));
      ncplane_putstr_yx(plane, first_row + row_idx, text_left, hint_row);
    }
    return;
  }
  // Fill from the bottom up: the newest line not scrolled past, then
  // older ones, each wrapped to the panel.
  int row = last_row;
  char wrapped[TUI_CONSOLE_LINE_MAX];
  for (int line_idx = console->count - 1 - console->scroll;
       line_idx >= 0 && row >= first_row; line_idx--) {
    const TuiConsoleLine *line = tui_console_line(console, line_idx);
    const int rows = tui_console_wrapped_rows(line->text, text_width);
    theme_apply_fg(plane, line_fg(theme, line->kind));
    for (int wrapped_idx = rows - 1; wrapped_idx >= 0 && row >= first_row;
         wrapped_idx--) {
      tui_console_wrapped_row(line->text, text_width, wrapped_idx, wrapped,
                              sizeof(wrapped));
      ncplane_putstr_yx(plane, row, text_left, wrapped);
      row--;
    }
  }
}
