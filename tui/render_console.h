#ifndef TUI_RENDER_CONSOLE_H
#define TUI_RENDER_CONSOLE_H

#include "game_state.h"
#include "render_layout.h"
#include "theme.h"
#include <notcurses/notcurses.h>

// The [6] Console panel: the newest lines of state->console at the
// bottom, wrapped to the panel, scrolled back by state->console.scroll,
// the selected line highlighted. Scrolls a newly selected line into view
// and records which line is on each row, for clicks.
void render_console_panel(struct ncplane *plane, const Theme *theme,
                          TuiGameState *state, const Layout *L);

#endif
