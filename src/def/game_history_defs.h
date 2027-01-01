#ifndef GAME_HISTORY_DEFS_H
#define GAME_HISTORY_DEFS_H

typedef enum {
  GAME_EVENT_UNKNOWN,
  GAME_EVENT_TILE_PLACEMENT_MOVE,
  GAME_EVENT_PHONY_TILES_RETURNED,
  GAME_EVENT_PASS,
  GAME_EVENT_CHALLENGE_BONUS,
  GAME_EVENT_EXCHANGE,
  GAME_EVENT_END_RACK_POINTS,
  GAME_EVENT_TIME_PENALTY,
  GAME_EVENT_END_RACK_PENALTY,
} game_event_t;

enum { MAX_GAME_EVENTS = 200 };

// How a game record writes a rack tile it doesn't know (">Cheryl: DEOR___").
enum { GCG_UNKNOWN_TILE_CHAR = '_' };
// The rack Quackle writes on a challenge bonus when it doesn't know the
// player's tiles.
#define GCG_UNKNOWN_RACK_STRING "UNKNOWN"

// What loading a GCG does with a play whose recorded score differs from the
// score the board gives it. Recorded keeps the recorded score, as the
// players kept it: the totals follow from it, and the event remembers the
// board's score. Strict refuses the GCG.
typedef enum {
  GCG_SCORES_RECORDED,
  GCG_SCORES_STRICT,
} gcg_scores_t;

#define GCG_SCORES_RECORDED_STRING "recorded"
#define GCG_SCORES_STRICT_STRING "strict"

#endif