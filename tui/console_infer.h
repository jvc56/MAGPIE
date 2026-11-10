#ifndef TUI_CONSOLE_INFER_H
#define TUI_CONSOLE_INFER_H

#include "game_state.h"

// Writes History turn `turn_idx`'s inference to the Console: a heading,
// what the opponent kept after which move, how the kept tiles compare
// with a random leave from the unseen tiles, and the most likely
// leaves. Says so when the turn has no inference. Caller holds
// state->mutex.
void tui_console_add_inference(TuiGameState *state, int turn_idx);

#endif
