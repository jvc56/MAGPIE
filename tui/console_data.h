#ifndef TUI_CONSOLE_DATA_H
#define TUI_CONSOLE_DATA_H

#include "../src/ent/letter_distribution.h"
#include "../src/ent/players_data.h"
#include "console.h"

// Writes lexicon `lexicon` and its word count to `console`, then each data
// file of `players_data` that a game with it loaded from `data_paths`, with
// its size, and those of letter distribution `ld`, the default board layout
// and the win% table named `win_pct_name` (NULL when there is none).
void tui_console_add_data_report(TuiConsole *console,
                                 const PlayersData *players_data,
                                 const char *data_paths, const char *lexicon,
                                 const LetterDistribution *ld,
                                 const char *win_pct_name);

#endif
