#ifndef TUI_CONSOLE_DATA_H
#define TUI_CONSOLE_DATA_H

#include "game_state.h"

// Writes the loaded lexicon and its word count to the Console, then each
// data file the game loaded with its size. Called once the game state
// is set up, before any other thread uses it.
void tui_console_add_data_report(TuiGameState *state);

#endif
