#ifndef BROWSER_GAME_H
#define BROWSER_GAME_H

#include "config.h"

typedef enum {
  BROWSER_GAME_IMPORT,
  BROWSER_GAME_COMMIT,
  BROWSER_GAME_NOTE,
  BROWSER_GAME_CHALLENGE,
  BROWSER_GAME_DEAL,
  BROWSER_GAME_LIVE_MOVE,
  BROWSER_GAME_LIVE_CHALLENGE,
  // A live move whose phony stays on the board: the opponent chose not to
  // challenge it. A valid move plays as BROWSER_GAME_LIVE_MOVE.
  BROWSER_GAME_LIVE_MOVE_UNCHALLENGED,
} BrowserGameAction;

typedef enum {
  BROWSER_CHALLENGE_VOID,
  BROWSER_CHALLENGE_SINGLE,
  BROWSER_CHALLENGE_DOUBLE,
  BROWSER_CHALLENGE_FIVE_PER_PLAY,
  BROWSER_CHALLENGE_TEN_PER_PLAY,
  BROWSER_CHALLENGE_FIVE_PER_WORD,
  BROWSER_CHALLENGE_TEN_PER_WORD,
} BrowserChallengeRule;

char *browser_game_action(const char *text, const char *lexicon,
                          int event_index, const char *rack, const char *move,
                          const char *note, BrowserGameAction action,
                          const char *current_cgp, unsigned int seed,
                          int current_player, int challenge_rule);
char *browser_game_import_gcg(const char *text, const char *lexicon);
void browser_game_cache_destroy(void);

// A game context of its own, for the GUI's engine: game actions as above, on
// its own configuration with its own data paths, for any lexicon in the data
// and racks in any letter distribution. browser_game_action uses one
// process-wide context limited to the wasm page's lexica.
typedef struct BrowserGameContext BrowserGameContext;
BrowserGameContext *browser_game_context_create(const char *data_paths);
void browser_game_context_destroy(BrowserGameContext *context);
char *browser_game_context_action(BrowserGameContext *context, const char *text,
                                  const char *lexicon, int event_index,
                                  const char *rack, const char *move,
                                  const char *note, BrowserGameAction action,
                                  const char *current_cgp, unsigned int seed,
                                  int current_player, int challenge_rule);
// The configuration of the last action, positioned at the end of the game it
// loaded (NULL before the first). Commands run on it, as static move
// generation does, use its game history and lexicon.
Config *browser_game_context_get_config(const BrowserGameContext *context);
const char *browser_game_context_get_lexicon(const BrowserGameContext *context);
#endif
