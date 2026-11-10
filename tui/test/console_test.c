// Tests for tui/console: the Console panel's log and its line wrapping.

#include "console_test.h"

#include "../console.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(bool ok, const char *what) {
  if (!ok) {
    (void)fprintf(stderr, "FAIL: console: %s\n", what);
    failures++;
  }
}

static void check_int(int got, int want, const char *what) {
  if (got != want) {
    (void)fprintf(stderr, "FAIL: console: %s: got %d, want %d\n", what, got,
                  want);
    failures++;
  }
}

static void check_str(const char *got, const char *want, const char *what) {
  if (strcmp(got, want) != 0) {
    (void)fprintf(stderr, "FAIL: console: %s: got \"%s\", want \"%s\"\n", what,
                  got, want);
    failures++;
  }
}

static TuiConsole console;

static void test_log(void) {
  tui_console_clear(&console);
  tui_console_add(&console, TUI_CONSOLE_LINE_HEADING, "Turn 2 · /infer");
  tui_console_add(&console, TUI_CONSOLE_LINE_TEXT, "one\ntwo");
  check_int(console.count, 3, "a newline adds a line");
  check_str(tui_console_line(&console, 0)->text, "Turn 2 · /infer",
            "oldest line");
  check(tui_console_line(&console, 0)->kind == TUI_CONSOLE_LINE_HEADING,
        "heading kind");
  check_str(tui_console_line(&console, 2)->text, "two", "newest line");
  tui_console_set_last(&console, TUI_CONSOLE_LINE_DIM, "2 of 12");
  check_int(console.count, 3, "set_last replaces the newest line");
  check_str(tui_console_line(&console, 2)->text, "2 of 12", "replaced text");
  tui_console_set_last(&console, TUI_CONSOLE_LINE_TEXT, "two");
  check(tui_console_line(&console, 2)->kind == TUI_CONSOLE_LINE_TEXT,
        "a split line keeps its kind");
  check(tui_console_line(&console, 3) == NULL, "past the end");

  tui_console_scroll(&console, 10);
  check_int(console.scroll, 2, "scrolls back no further than the oldest line");
  tui_console_scroll(&console, -1);
  check_int(console.scroll, 1, "scrolls forward");
  tui_console_add(&console, TUI_CONSOLE_LINE_TEXT, "three");
  check_int(console.scroll, 0, "new output follows the newest line");

  tui_console_clear(&console);
  char text[16];
  for (int line_idx = 0; line_idx < TUI_CONSOLE_MAX_LINES + 5; line_idx++) {
    (void)snprintf(text, sizeof(text), "%d", line_idx);
    tui_console_add(&console, TUI_CONSOLE_LINE_TEXT, text);
  }
  check_int(console.count, TUI_CONSOLE_MAX_LINES, "a full log keeps its size");
  check_str(tui_console_line(&console, 0)->text, "5", "drops the oldest lines");
  (void)snprintf(text, sizeof(text), "%d", TUI_CONSOLE_MAX_LINES + 4);
  check_str(tui_console_line(&console, TUI_CONSOLE_MAX_LINES - 1)->text, text,
            "keeps the newest line");
}

static void test_wrap(void) {
  char row[64];
  const char *text = "most likely leaves after 8D GRAZE";
  check_int(tui_console_wrapped_rows(text, 12), 3, "wraps at spaces");
  tui_console_wrapped_row(text, 12, 0, row, sizeof(row));
  check_str(row, "most likely", "first row");
  tui_console_wrapped_row(text, 12, 1, row, sizeof(row));
  check_str(row, "leaves after", "a row filling the width");
  tui_console_wrapped_row(text, 12, 2, row, sizeof(row));
  check_str(row, "8D GRAZE", "last row");

  check_int(tui_console_wrapped_rows("ABCDEFGHIJ", 4), 3,
            "breaks a word wider than the panel");
  tui_console_wrapped_row("ABCDEFGHIJ", 4, 1, row, sizeof(row));
  check_str(row, "EFGH", "a mid-word row");

  check_int(tui_console_wrapped_rows("", 10), 1, "an empty line is one row");
  check_int(tui_console_wrapped_rows("a · b · c", 5), 2,
            "counts a multibyte character as one column");
  tui_console_wrapped_row("a · b · c", 5, 0, row, sizeof(row));
  check_str(row, "a · b", "keeps a multibyte character whole");
}

static void test_links(void) {
  tui_console_clear(&console);
  check_int(tui_console_selected_turn(&console), -1, "nothing selected");
  tui_console_add(&console, TUI_CONSOLE_LINE_HEADING, "Your mistakes");
  tui_console_add_link(&console, TUI_CONSOLE_LINE_TEXT, "Turn 4", 3);
  tui_console_add(&console, TUI_CONSOLE_LINE_DIM, "between");
  tui_console_add_link(&console, TUI_CONSOLE_LINE_TEXT, "Turn 10", 9);
  check(tui_console_select_link(&console, 1),
        "Down with nothing selected selects the oldest link");
  check_int(tui_console_selected_turn(&console), 3, "oldest link");
  check(tui_console_select_link(&console, 1), "Down skips unlinked lines");
  check_int(tui_console_selected_turn(&console), 9, "newer link");
  check(!tui_console_select_link(&console, 1), "nothing newer than turn 10");
  check_int(tui_console_selected_turn(&console), 9, "selection stays");
  check(tui_console_select_link(&console, -1), "Up selects older");
  check_int(tui_console_selected_turn(&console), 3, "back to turn 4");
  console.selected = -1;
  check(tui_console_select_link(&console, -1),
        "Up with nothing selected selects the newest link");
  check_int(tui_console_selected_turn(&console), 9, "newest link");

  // When the oldest lines go, the selection follows its line.
  tui_console_clear(&console);
  tui_console_add_link(&console, TUI_CONSOLE_LINE_TEXT, "Turn 1", 0);
  tui_console_add_link(&console, TUI_CONSOLE_LINE_TEXT, "Turn 2", 1);
  check(tui_console_select_link(&console, -1), "selects turn 2");
  for (int line_idx = 0; line_idx < TUI_CONSOLE_MAX_LINES - 2; line_idx++) {
    tui_console_add(&console, TUI_CONSOLE_LINE_TEXT, "filler");
  }
  tui_console_add(&console, TUI_CONSOLE_LINE_TEXT, "drops turn 1");
  check_int(tui_console_selected_turn(&console), 1,
            "the selection follows its line");
  tui_console_add(&console, TUI_CONSOLE_LINE_TEXT, "drops turn 2");
  check_int(tui_console_selected_turn(&console), -1,
            "a dropped line is no longer selected");
}

int test_console(void) {
  failures = 0;
  test_log();
  test_links();
  test_wrap();
  if (failures == 0) {
    (void)printf("console: all tests passed\n");
  }
  return failures;
}
