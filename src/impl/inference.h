#ifndef INFERENCE_H
#define INFERENCE_H

#include "../def/inference_defs.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/inference_args.h"
#include "../ent/inference_cube.h"
#include "../ent/inference_results.h"
#include "../ent/rack.h"
#include "../ent/thread_control.h"
#include "../util/io_util.h"
#include <stdbool.h>

typedef struct InferenceCtx InferenceCtx;

void inference_ctx_destroy(InferenceCtx *ctx);
// Whether the context's last inference was steered.
bool inference_ctx_was_steered(const InferenceCtx *ctx);

// Fills event_indexes, which has room for MAX_GAME_EVENTS, with the events of
// args->game_history whose plays an inference of the play at target_event_index
// would infer again first, to bring args->carry up to date (see
// inference_carry.h), oldest first, and returns how many there are. It takes
// args with a game history and a carry-over.
int inference_get_events_to_catch_up(const InferenceArgs *args,
                                     int target_event_index,
                                     int *event_indexes);

// Sets cube_action to what the player of the event at event_index did with the
// doubling cube while they held the rack of its play: nothing in a game without
// a cube, or whose doubles break the rules.
void inference_get_cube_action(const GameHistory *game_history, int event_index,
                               InferenceCubeAction *cube_action);

void infer(InferenceArgs *args, InferenceCtx **ctx, InferenceResults *results,
           ErrorStack *error_stack);
void infer_without_ctx(InferenceArgs *args, InferenceResults *results,
                       ErrorStack *error_stack);

#endif