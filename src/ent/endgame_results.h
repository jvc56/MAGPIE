#ifndef ENDGAME_RESULTS_H
#define ENDGAME_RESULTS_H

#include "../def/thread_control_defs.h"
#include "../ent/transposition_table.h"
#include "game.h"
#include "move.h"
#include <stdatomic.h>

// We don't expect an endgame length to ever be larger than this value.
enum { MAX_VARIANT_LENGTH = 25 };

// The most lines of a running solve's ranking the results keep.
enum { MAX_RANKED_PVS = 10 };

typedef enum {
  ENDGAME_RESULT_BEST,
  ENDGAME_RESULT_DISPLAY,
  // The caller-specified "actual move" (EndgameArgs.actual_move), computed in
  // the same solve as ENDGAME_RESULT_BEST. Only valid when
  // endgame_results_get_actual_move_found returns true.
  ENDGAME_RESULT_ACTUAL,
} endgame_result_t;

typedef enum {
  ENDGAME_RESULT_STATUS_NONE,
  ENDGAME_RESULT_STATUS_FINISHED,
  ENDGAME_RESULT_STATUS_INTERRUPTED,
} endgame_result_status_t;

typedef struct PVLine {
  SmallMove moves[MAX_VARIANT_LENGTH];
  Game *game;
  int32_t score;
  int num_moves;
  // Number of moves from exact search. The rest are a greedy playout past the
  // search depth, moves read from the transposition table where a time limit or
  // interrupt left the line unsearched, or, in the best line as the search of
  // several threads leaves it, moves that are not proven to be the best.
  int negamax_depth;
} PVLine;

typedef struct EndgameResults EndgameResults;

EndgameResults *endgame_results_create(void);
EndgameResults *
endgame_results_duplicate(const EndgameResults *endgame_results);
void endgame_results_destroy(EndgameResults *endgame_results);
void endgame_results_reset(EndgameResults *endgame_results);
bool endgame_results_get_valid_for_current_game_state(
    const EndgameResults *endgame_results);
void endgame_results_set_valid_for_current_game_state(
    EndgameResults *endgame_results, bool valid);
const PVLine *endgame_results_get_pvline(const EndgameResults *endgame_results,
                                         endgame_result_t result_type);
int endgame_results_get_value(const EndgameResults *endgame_results,
                              endgame_result_t result_type);
int endgame_results_get_spread(const EndgameResults *endgame_results,
                               endgame_result_t result_type, const Game *game);
int endgame_results_get_depth(const EndgameResults *endgame_results,
                              endgame_result_t result_type);
// Whether the deepest result put another play first than the one before it did.
// NOT THREAD SAFE: Caller must ensure synchronization
bool endgame_results_get_best_play_changed(
    const EndgameResults *endgame_results);
double
endgame_results_get_seconds_elapsed(const EndgameResults *endgame_results);
double endgame_results_get_timer_elapsed_seconds(
    const EndgameResults *endgame_results);
void endgame_results_lock(EndgameResults *endgame_results,
                          endgame_result_t type);
void endgame_results_unlock(EndgameResults *endgame_results,
                            endgame_result_t type);
void endgame_results_update_display_data(EndgameResults *endgame_results);
void endgame_results_set_best_pvline(EndgameResults *endgame_results,
                                     const PVLine *pv_line, int value,
                                     int depth);
// Like endgame_results_set_best_pvline, but also replaces a result of the
// same depth when value is higher. Lets several workers each offer the best
// line they found at one depth.
void endgame_results_offer_best_pvline(EndgameResults *endgame_results,
                                       const PVLine *pv_line, int value,
                                       int depth);
// Replaces the best line when the result held is of depth `depth`, and keeps
// that depth. A line from a deeper search that did not finish replaces only
// the result of the depth it was meant to improve on.
void endgame_results_replace_best_pvline(EndgameResults *endgame_results,
                                         const PVLine *pv_line, int value,
                                         int depth);
// Records the exact value found for EndgameArgs.actual_move, alongside the
// best move, from the same solve. Called at most once per solve (after all
// workers join), so unlike endgame_results_set_best_pvline this has no
// depth-guard against concurrent/older writers.
void endgame_results_set_actual_pvline(EndgameResults *endgame_results,
                                       const PVLine *pv_line, int value,
                                       int depth);
bool endgame_results_get_actual_move_found(
    const EndgameResults *endgame_results);
void endgame_results_set_start_game(EndgameResults *endgame_results,
                                    const Game *game);
const Game *
endgame_results_get_start_game(const EndgameResults *endgame_results);
// Rebuilds the start game snapshot against game_args. Its players borrow
// lexical data, which a configuration change can free.
void endgame_results_update_start_game(EndgameResults *endgame_results,
                                       const GameArgs *game_args);
void endgame_results_stop_ctimer(EndgameResults *endgame_results);
endgame_result_status_t
endgame_results_get_status(const EndgameResults *endgame_results);
void endgame_results_set_status(EndgameResults *endgame_results,
                                endgame_result_status_t status);
// Ensure the multi-PV array has room for at least n entries (reallocs if
// needed). Callers write directly via endgame_results_get_multi_pvs.
void endgame_results_ensure_pvs_capacity(EndgameResults *endgame_results,
                                         int n);
// Return a writable pointer to the multi-PV array.
PVLine *endgame_results_get_multi_pvs(const EndgameResults *endgame_results);
void endgame_results_set_num_pvs(EndgameResults *endgame_results, int num_pvs);

// While a solve of several lines runs: its ranking at the last depth its main
// worker completed, best first (at most MAX_RANKED_PVS lines), and that
// depth. The setter locks BEST; a reader holds BEST. Reset clears it.
void endgame_results_set_ranked_pvlines(EndgameResults *endgame_results,
                                        const PVLine *lines, int count,
                                        int depth);
int endgame_results_get_num_ranked_pvs(const EndgameResults *endgame_results);
const PVLine *
endgame_results_get_ranked_pvline(const EndgameResults *endgame_results,
                                  int idx);
int endgame_results_get_ranked_depth(const EndgameResults *endgame_results);
int endgame_results_get_num_pvs(const EndgameResults *endgame_results);
const PVLine *
endgame_results_get_multi_pvline(const EndgameResults *endgame_results,
                                 int idx);
void endgame_results_set_pvline_extend_args(EndgameResults *endgame_results,
                                            TranspositionTable *tt,
                                            int solving_player, int max_depth);
TranspositionTable *
endgame_results_get_tt(const EndgameResults *endgame_results);
int endgame_results_get_solving_player(const EndgameResults *endgame_results);
int endgame_results_get_max_depth(const EndgameResults *endgame_results);
// Prepare the shared ext_game for PV extension: creates it via game_duplicate
// on first call, then resets it via game_copy on subsequent calls. Always sets
// endgame solving mode. Returns the ready-to-use game.
Game *endgame_results_prepare_ext_game(EndgameResults *endgame_results,
                                       const Game *source_game);

#endif
