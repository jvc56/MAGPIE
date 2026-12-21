#ifndef INFERENCE_H
#define INFERENCE_H

#include <stdbool.h>
#include "../def/inference_defs.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/inference_args.h"
#include "../ent/inference_results.h"
#include "../ent/rack.h"
#include "../ent/thread_control.h"
#include "../util/io_util.h"

typedef struct InferenceCtx InferenceCtx;

void inference_ctx_destroy(InferenceCtx *ctx);
// Whether the context's last inference used a sim-steered loss model (see
// inference_steer.h). False for a NULL context.
bool inference_ctx_was_steered(const InferenceCtx *ctx);

void infer(InferenceArgs *args, InferenceCtx **ctx, InferenceResults *results,
           ErrorStack *error_stack);
void infer_without_ctx(InferenceArgs *args, InferenceResults *results,
                       ErrorStack *error_stack);

#endif