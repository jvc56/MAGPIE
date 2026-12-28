#include "endgame_results.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/ctime.h"
#include "../ent/equity.h"
#include "../ent/player.h"
#include "../ent/transposition_table.h"
#include "../util/io_util.h"
#include "game.h"
#include <stdatomic.h>
#include <stdlib.h>

typedef struct PVData {
  PVLine pv_line;
  int value;
  int depth;
  cpthread_mutex_t mutex;
} PVData;

struct EndgameResults {
  PVData best_pv_data;
  PVData display_pv_data;
  PVData actual_pv_data;
  bool actual_move_found;
  bool best_play_changed;
  bool valid_for_current_game_state;
  Timer timer;
  double seconds_elapsed;
  // Snapshot of the game state when the endgame solve began; used by
  // shendgame to decode the PV even if config->game has since changed (e.g.
  // after newgame).
  Game *start_game;
  // Top-K PVs from the most recent completed solve.  The array is grown with
  // realloc_or_die as needed and freed only on destroy (reset keeps it).
  PVLine *multi_pvs;
  _Atomic int num_pvs;
  int multi_pvs_capacity;
  // A running solve's ranking at its last completed depth; under
  // best_pv_data.mutex.
  PVLine ranked_pvs[MAX_RANKED_PVS];
  int num_ranked_pvs;
  int ranked_depth;
  // Arguments forwarded to pvline_extend_from_tt for PV display extension.
  TranspositionTable *tt;
  int solving_player;
  int max_depth;
  // Reusable game copy for PV extension (avoid repeated game_duplicate).
  Game *ext_game;
  endgame_result_status_t status;
};

EndgameResults *endgame_results_create(void) {
  EndgameResults *endgame_results = malloc_or_die(sizeof(EndgameResults));
  endgame_results->best_pv_data.depth = -1;
  endgame_results->best_pv_data.pv_line.num_moves = 0;
  endgame_results->display_pv_data.depth = -1;
  endgame_results->display_pv_data.value = 0;
  endgame_results->display_pv_data.pv_line.num_moves = 0;
  endgame_results->actual_pv_data.depth = -1;
  endgame_results->actual_pv_data.value = 0;
  endgame_results->actual_pv_data.pv_line.num_moves = 0;
  endgame_results->actual_move_found = false;
  endgame_results->best_play_changed = false;
  cpthread_mutex_init(&endgame_results->best_pv_data.mutex);
  cpthread_mutex_init(&endgame_results->display_pv_data.mutex);
  cpthread_mutex_init(&endgame_results->actual_pv_data.mutex);
  endgame_results->valid_for_current_game_state = false;
  ctimer_reset(&endgame_results->timer);
  endgame_results->seconds_elapsed = 0;
  endgame_results->start_game = NULL;
  endgame_results->multi_pvs = NULL;
  endgame_results->num_pvs = 0;
  endgame_results->multi_pvs_capacity = 0;
  endgame_results->num_ranked_pvs = 0;
  endgame_results->ranked_depth = 0;
  endgame_results->tt = NULL;
  endgame_results->solving_player = 0;
  endgame_results->max_depth = 0;
  endgame_results->ext_game = NULL;
  endgame_results->status = ENDGAME_RESULT_STATUS_NONE;
  return endgame_results;
}

// A full, independent deep copy. Every PVLine.game field is cleared
// rather than copied: it's a borrowed scratch Game (e.g. worker->game_copy
// during an active solve, see endgame.c) that's only dereferenced while a
// solve is in progress and immediately overwritten by
// endgame_results_prepare_ext_game before use (see
// string_builder_endgame_single_pv_with_lock's num_pvs==0 branch in
// endgame_string.c); a finished/duplicated PVLine's own .game is never
// read, but copying its (likely already-freed) value would still be an
// unnecessary dangling pointer to carry around, so it's cleared instead.
// start_game/ext_game (the results' own owned Game snapshots) and tt (a
// borrowed, never-owned reference, same as the original) are handled
// separately below.
EndgameResults *
endgame_results_duplicate(const EndgameResults *endgame_results) {
  if (!endgame_results) {
    return NULL;
  }
  EndgameResults *new_er = malloc_or_die(sizeof(EndgameResults));

  new_er->best_pv_data.pv_line = endgame_results->best_pv_data.pv_line;
  new_er->best_pv_data.pv_line.game = NULL;
  new_er->best_pv_data.value = endgame_results->best_pv_data.value;
  new_er->best_pv_data.depth = endgame_results->best_pv_data.depth;
  cpthread_mutex_init(&new_er->best_pv_data.mutex);

  new_er->display_pv_data.pv_line = endgame_results->display_pv_data.pv_line;
  new_er->display_pv_data.pv_line.game = NULL;
  new_er->display_pv_data.value = endgame_results->display_pv_data.value;
  new_er->display_pv_data.depth = endgame_results->display_pv_data.depth;
  cpthread_mutex_init(&new_er->display_pv_data.mutex);

  new_er->actual_pv_data.pv_line = endgame_results->actual_pv_data.pv_line;
  new_er->actual_pv_data.pv_line.game = NULL;
  new_er->actual_pv_data.value = endgame_results->actual_pv_data.value;
  new_er->actual_pv_data.depth = endgame_results->actual_pv_data.depth;
  cpthread_mutex_init(&new_er->actual_pv_data.mutex);

  new_er->actual_move_found = endgame_results->actual_move_found;
  new_er->best_play_changed = endgame_results->best_play_changed;
  new_er->valid_for_current_game_state =
      endgame_results->valid_for_current_game_state;
  new_er->timer = endgame_results->timer;
  new_er->seconds_elapsed = endgame_results->seconds_elapsed;
  new_er->start_game = endgame_results->start_game
                           ? game_duplicate(endgame_results->start_game)
                           : NULL;

  const int num_pvs = atomic_load(&endgame_results->num_pvs);
  atomic_init(&new_er->num_pvs, num_pvs);
  new_er->multi_pvs_capacity = num_pvs;
  new_er->multi_pvs = NULL;
  if (num_pvs > 0) {
    new_er->multi_pvs = malloc_or_die(sizeof(PVLine) * (size_t)num_pvs);
    for (int i = 0; i < num_pvs; i++) {
      new_er->multi_pvs[i] = endgame_results->multi_pvs[i];
      new_er->multi_pvs[i].game = NULL;
    }
  }

  new_er->num_ranked_pvs = endgame_results->num_ranked_pvs;
  new_er->ranked_depth = endgame_results->ranked_depth;
  for (int i = 0; i < endgame_results->num_ranked_pvs; i++) {
    new_er->ranked_pvs[i] = endgame_results->ranked_pvs[i];
    new_er->ranked_pvs[i].game = NULL;
  }

  new_er->tt = endgame_results->tt;
  new_er->solving_player = endgame_results->solving_player;
  new_er->max_depth = endgame_results->max_depth;
  // A reusable scratch buffer for PV extension, not part of the result
  // itself; lazily (re)created via endgame_results_prepare_ext_game.
  new_er->ext_game = NULL;
  new_er->status = endgame_results->status;
  return new_er;
}

void endgame_results_destroy(EndgameResults *endgame_results) {
  if (!endgame_results) {
    return;
  }
  game_destroy(endgame_results->start_game);
  game_destroy(endgame_results->ext_game);
  free(endgame_results->multi_pvs);
  free(endgame_results);
}

// NOT THREAD SAFE: Caller must ensure synchronization.
// Hold DISPLAY when shared with a status reader; PV publishers lock below.
void endgame_results_reset(EndgameResults *endgame_results) {
  endgame_results_lock(endgame_results, ENDGAME_RESULT_BEST);
  endgame_results_lock(endgame_results, ENDGAME_RESULT_ACTUAL);
  endgame_results->best_pv_data.depth = -1;
  endgame_results->best_pv_data.pv_line.num_moves = 0;
  endgame_results->display_pv_data.depth = -1;
  endgame_results->display_pv_data.pv_line.num_moves = 0;
  endgame_results->actual_pv_data.depth = -1;
  endgame_results->actual_pv_data.pv_line.num_moves = 0;
  endgame_results->actual_move_found = false;
  endgame_results->best_play_changed = false;
  endgame_results->valid_for_current_game_state = false;
  ctimer_start(&endgame_results->timer);
  game_destroy(endgame_results->start_game);
  endgame_results->start_game = NULL;
  // Keep multi_pvs buffer alive for reuse; just reset the count.
  endgame_results->num_pvs = 0;
  endgame_results->num_ranked_pvs = 0;
  endgame_results->ranked_depth = 0;
  endgame_results->tt = NULL;
  endgame_results->solving_player = 0;
  endgame_results->max_depth = 0;
  endgame_results->status = ENDGAME_RESULT_STATUS_NONE;
  endgame_results_unlock(endgame_results, ENDGAME_RESULT_ACTUAL);
  endgame_results_unlock(endgame_results, ENDGAME_RESULT_BEST);
}

bool endgame_results_get_valid_for_current_game_state(
    const EndgameResults *endgame_results) {
  return endgame_results->valid_for_current_game_state;
}

void endgame_results_set_valid_for_current_game_state(
    EndgameResults *endgame_results, bool valid) {
  endgame_results->valid_for_current_game_state = valid;
}

// NOT THREAD SAFE: Caller must ensure synchronization
const PVLine *endgame_results_get_pvline(const EndgameResults *endgame_results,
                                         endgame_result_t result_type) {
  const PVLine *pv_line = NULL;
  switch (result_type) {
  case ENDGAME_RESULT_BEST:
    pv_line = &endgame_results->best_pv_data.pv_line;
    break;
  case ENDGAME_RESULT_DISPLAY:
    pv_line = &endgame_results->display_pv_data.pv_line;
    break;
  case ENDGAME_RESULT_ACTUAL:
    pv_line = &endgame_results->actual_pv_data.pv_line;
    break;
  }
  return pv_line;
}

// NOT THREAD SAFE: Caller must ensure synchronization
int endgame_results_get_value(const EndgameResults *endgame_results,
                              endgame_result_t result_type) {
  int value;
  switch (result_type) {
  case ENDGAME_RESULT_BEST:
    value = endgame_results->best_pv_data.value;
    break;
  case ENDGAME_RESULT_DISPLAY:
    value = endgame_results->display_pv_data.value;
    break;
  case ENDGAME_RESULT_ACTUAL:
    value = endgame_results->actual_pv_data.value;
    break;
  }
  return value;
}

int endgame_results_get_spread(const EndgameResults *endgame_results,
                               endgame_result_t result_type, const Game *game) {
  int value;
  switch (result_type) {
  case ENDGAME_RESULT_BEST:
    value = endgame_results->best_pv_data.value;
    break;
  case ENDGAME_RESULT_DISPLAY:
    value = endgame_results->display_pv_data.value;
    break;
  case ENDGAME_RESULT_ACTUAL:
    value = endgame_results->actual_pv_data.value;
    break;
  }
  const int p0_score =
      equity_to_int(player_get_score(game_get_player(game, 0)));
  const int p1_score =
      equity_to_int(player_get_score(game_get_player(game, 1)));
  const int initial_on_turn_spread = (endgame_results->solving_player == 0)
                                         ? p0_score - p1_score
                                         : p1_score - p0_score;
  return initial_on_turn_spread + value;
}

// NOT THREAD SAFE: Caller must ensure synchronization
int endgame_results_get_depth(const EndgameResults *endgame_results,
                              endgame_result_t result_type) {
  int depth;
  switch (result_type) {
  case ENDGAME_RESULT_BEST:
    depth = endgame_results->best_pv_data.depth;
    break;
  case ENDGAME_RESULT_DISPLAY:
    depth = endgame_results->display_pv_data.depth;
    break;
  case ENDGAME_RESULT_ACTUAL:
    depth = endgame_results->actual_pv_data.depth;
    break;
  }
  return depth;
}

// NOT THREAD SAFE: Caller must ensure synchronization
bool endgame_results_get_best_play_changed(
    const EndgameResults *endgame_results) {
  return endgame_results->best_play_changed;
}

double
endgame_results_get_seconds_elapsed(const EndgameResults *endgame_results) {
  return endgame_results->seconds_elapsed;
}

// Live read of the solve timer. Unlike seconds_elapsed, which is only
// refreshed by endgame_results_update_display_data (i.e. only when someone
// renders status), this always reflects the real elapsed time: while the
// timer runs it reads the clock, and after endgame_results_stop_ctimer it
// returns the total time the solve took. Callers that must not overrun a
// wall-clock budget need this, not the cached value.
double endgame_results_get_timer_elapsed_seconds(
    const EndgameResults *endgame_results) {
  return ctimer_elapsed_seconds(&endgame_results->timer);
}

void endgame_results_lock(EndgameResults *endgame_results,
                          endgame_result_t result_type) {
  switch (result_type) {
  case ENDGAME_RESULT_BEST:
    cpthread_mutex_lock(&endgame_results->best_pv_data.mutex);
    break;
  case ENDGAME_RESULT_DISPLAY:
    cpthread_mutex_lock(&endgame_results->display_pv_data.mutex);
    break;
  case ENDGAME_RESULT_ACTUAL:
    cpthread_mutex_lock(&endgame_results->actual_pv_data.mutex);
    break;
  }
}

void endgame_results_unlock(EndgameResults *endgame_results,
                            endgame_result_t result_type) {
  switch (result_type) {
  case ENDGAME_RESULT_BEST:
    cpthread_mutex_unlock(&endgame_results->best_pv_data.mutex);
    break;
  case ENDGAME_RESULT_DISPLAY:
    cpthread_mutex_unlock(&endgame_results->display_pv_data.mutex);
    break;
  case ENDGAME_RESULT_ACTUAL:
    cpthread_mutex_unlock(&endgame_results->actual_pv_data.mutex);
    break;
  }
}

void endgame_results_update_display_data(EndgameResults *endgame_results) {
  endgame_results->display_pv_data.pv_line =
      endgame_results->best_pv_data.pv_line;
  endgame_results->display_pv_data.value = endgame_results->best_pv_data.value;
  endgame_results->display_pv_data.depth = endgame_results->best_pv_data.depth;
  endgame_results->seconds_elapsed =
      ctimer_elapsed_seconds(&endgame_results->timer);
}

static bool pv_lines_start_differently(const PVLine *pv_line,
                                       const PVLine *other_pv_line) {
  return pv_line->num_moves > 0 && other_pv_line->num_moves > 0 &&
         pv_line->moves[0].tiny_move != other_pv_line->moves[0].tiny_move;
}

// Holds the BEST lock. Takes a result deeper than the one held, or a better one
// found on the way to the next depth.
static void endgame_results_take_best_pvline(EndgameResults *endgame_results,
                                             const PVLine *pv_line, int value,
                                             int depth) {
  PVData *best_pv_data = &endgame_results->best_pv_data;
  const bool changed =
      pv_lines_start_differently(pv_line, &best_pv_data->pv_line);
  if (changed || depth > best_pv_data->depth) {
    endgame_results->best_play_changed = changed;
  }
  best_pv_data->depth = depth;
  best_pv_data->value = value;
  best_pv_data->pv_line = *pv_line;
}

void endgame_results_set_best_pvline(EndgameResults *endgame_results,
                                     const PVLine *pv_line, int value,
                                     int depth) {
  endgame_results_lock(endgame_results, ENDGAME_RESULT_BEST);
  if (depth > endgame_results->best_pv_data.depth) {
    endgame_results_take_best_pvline(endgame_results, pv_line, value, depth);
  }
  endgame_results_unlock(endgame_results, ENDGAME_RESULT_BEST);
}

void endgame_results_replace_best_pvline(EndgameResults *endgame_results,
                                         const PVLine *pv_line, int value,
                                         int depth) {
  endgame_results_lock(endgame_results, ENDGAME_RESULT_BEST);
  if (depth == endgame_results->best_pv_data.depth) {
    endgame_results_take_best_pvline(endgame_results, pv_line, value, depth);
  }
  endgame_results_unlock(endgame_results, ENDGAME_RESULT_BEST);
}

void endgame_results_offer_best_pvline(EndgameResults *endgame_results,
                                       const PVLine *pv_line, int value,
                                       int depth) {
  endgame_results_lock(endgame_results, ENDGAME_RESULT_BEST);
  if (depth > endgame_results->best_pv_data.depth ||
      (depth == endgame_results->best_pv_data.depth &&
       value > endgame_results->best_pv_data.value)) {
    endgame_results_take_best_pvline(endgame_results, pv_line, value, depth);
  }
  endgame_results_unlock(endgame_results, ENDGAME_RESULT_BEST);
}

void endgame_results_set_actual_pvline(EndgameResults *endgame_results,
                                       const PVLine *pv_line, int value,
                                       int depth) {
  endgame_results_lock(endgame_results, ENDGAME_RESULT_ACTUAL);
  endgame_results->actual_pv_data.depth = depth;
  endgame_results->actual_pv_data.value = value;
  endgame_results->actual_pv_data.pv_line = *pv_line;
  endgame_results->actual_move_found = true;
  endgame_results_unlock(endgame_results, ENDGAME_RESULT_ACTUAL);
}

bool endgame_results_get_actual_move_found(
    const EndgameResults *endgame_results) {
  return endgame_results->actual_move_found;
}

void endgame_results_set_start_game(EndgameResults *endgame_results,
                                    const Game *game) {
  game_destroy(endgame_results->start_game);
  endgame_results->start_game = game_duplicate(game);
}

const Game *
endgame_results_get_start_game(const EndgameResults *endgame_results) {
  return endgame_results->start_game;
}

void endgame_results_update_start_game(EndgameResults *endgame_results,
                                       const GameArgs *game_args) {
  endgame_results_lock(endgame_results, ENDGAME_RESULT_DISPLAY);
  if (endgame_results->start_game) {
    game_update(endgame_results->start_game, game_args);
  }
  endgame_results_unlock(endgame_results, ENDGAME_RESULT_DISPLAY);
}

void endgame_results_stop_ctimer(EndgameResults *endgame_results) {
  ctimer_stop(&endgame_results->timer);
}

// NOT THREAD SAFE: Caller must ensure synchronization
void endgame_results_ensure_pvs_capacity(EndgameResults *endgame_results,
                                         int n) {
  if (n > endgame_results->multi_pvs_capacity) {
    endgame_results->multi_pvs =
        realloc_or_die(endgame_results->multi_pvs, n * sizeof(PVLine));
    endgame_results->multi_pvs_capacity = n;
  }
}

void endgame_results_set_ranked_pvlines(EndgameResults *endgame_results,
                                        const PVLine *lines, int count,
                                        int depth) {
  if (count > MAX_RANKED_PVS) {
    count = MAX_RANKED_PVS;
  }
  endgame_results_lock(endgame_results, ENDGAME_RESULT_BEST);
  for (int line_idx = 0; line_idx < count; line_idx++) {
    endgame_results->ranked_pvs[line_idx] = lines[line_idx];
    endgame_results->ranked_pvs[line_idx].game = NULL;
  }
  endgame_results->num_ranked_pvs = count;
  endgame_results->ranked_depth = depth;
  endgame_results_unlock(endgame_results, ENDGAME_RESULT_BEST);
}

int endgame_results_get_num_ranked_pvs(const EndgameResults *endgame_results) {
  return endgame_results->num_ranked_pvs;
}

const PVLine *
endgame_results_get_ranked_pvline(const EndgameResults *endgame_results,
                                  int idx) {
  return &endgame_results->ranked_pvs[idx];
}

int endgame_results_get_ranked_depth(const EndgameResults *endgame_results) {
  return endgame_results->ranked_depth;
}

PVLine *endgame_results_get_multi_pvs(const EndgameResults *endgame_results) {
  return endgame_results->multi_pvs;
}

void endgame_results_set_num_pvs(EndgameResults *endgame_results, int num_pvs) {
  atomic_store(&endgame_results->num_pvs, num_pvs);
}

int endgame_results_get_num_pvs(const EndgameResults *endgame_results) {
  return atomic_load(&endgame_results->num_pvs);
}

const PVLine *
endgame_results_get_multi_pvline(const EndgameResults *endgame_results,
                                 int idx) {
  return &endgame_results->multi_pvs[idx];
}

void endgame_results_set_pvline_extend_args(EndgameResults *endgame_results,
                                            TranspositionTable *tt,
                                            int solving_player, int max_depth) {
  endgame_results->tt = tt;
  endgame_results->solving_player = solving_player;
  endgame_results->max_depth = max_depth;
}

TranspositionTable *
endgame_results_get_tt(const EndgameResults *endgame_results) {
  return endgame_results->tt;
}

int endgame_results_get_solving_player(const EndgameResults *endgame_results) {
  return endgame_results->solving_player;
}

int endgame_results_get_max_depth(const EndgameResults *endgame_results) {
  return endgame_results->max_depth;
}

endgame_result_status_t
endgame_results_get_status(const EndgameResults *endgame_results) {
  return endgame_results->status;
}

void endgame_results_set_status(EndgameResults *endgame_results,
                                endgame_result_status_t status) {
  endgame_results->status = status;
}

Game *endgame_results_prepare_ext_game(EndgameResults *endgame_results,
                                       const Game *source_game) {
  if (!endgame_results->ext_game) {
    endgame_results->ext_game = game_duplicate(source_game);
  } else {
    game_copy(endgame_results->ext_game, source_game);
  }
  game_set_endgame_solving_mode(endgame_results->ext_game);
  return endgame_results->ext_game;
}
