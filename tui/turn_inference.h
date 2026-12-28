#ifndef TUI_TURN_INFERENCE_H
#define TUI_TURN_INFERENCE_H

#include "../src/ent/inference_results.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "game_state.h"
#include <stdbool.h>

// The rows the Analysis panel shows above its candidates, in the order it
// draws them: what the opponent kept or threw back and how much the move
// told; the letters made more and less likely to be among the tiles kept,
// and how those tiles measure against random ones; the same two for the
// tiles an exchange threw back; and how the bag compares with a full one.
// The last is shown on every turn, the others on a turn with an inference.
typedef enum {
  TUI_INFERENCE_ROW_HEADER,
  TUI_INFERENCE_ROW_KEPT_LETTERS,
  TUI_INFERENCE_ROW_KEPT_MEASURES,
  TUI_INFERENCE_ROW_THROWN_LETTERS,
  TUI_INFERENCE_ROW_THROWN_MEASURES,
  TUI_INFERENCE_ROW_BAG,
  TUI_NUMBER_OF_INFERENCE_ROWS,
} tui_inference_row_t;

// Whether History turn `turn_idx` can have an inference of the
// opponent's leave: the turn before it is the opponent's played move
// (not a pass, nor a play that was challenged off) with a saved
// position, and the bag still held tiles at this turn, so the
// opponent's rack wasn't known. Whether that move was a bingo is only
// known once it is validated against its position; the inference runner
// checks that. Caller holds state->mutex.
bool tui_turn_inference_applies(const TuiGameState *state, int turn_idx);

// Fills `out` from a finished inference of the last move of player
// `target_player_idx`, `after_move` (see inference_summary_fill). Leaves
// are valued with `klv`. `out->inferred` is not valid when the inference
// weighed no racks.
void tui_inference_summary_fill(InferenceResults *results,
                                const LetterDistribution *ld, const KLV *klv,
                                int target_player_idx, const char *after_move,
                                TuiInferenceSummary *out);

// Chooses the rows for a panel with room for `max_rows` of them: every row
// `summary` has something for (none when it is NULL, on a turn without an
// inference) and the bag's row when `has_bag`, without, while those are too
// many, the ones the panel can best do without: first the measures of the
// tiles thrown back, then the bag's row, then the letters thrown back,
// unless no tiles were kept. A turn without an inference keeps the bag's
// row. Sets `shown` for each row and returns how many are shown: 0 when
// even those left don't fit.
int tui_inference_summary_rows(const TuiInferenceSummary *summary, bool has_bag,
                               int max_rows,
                               bool shown[TUI_NUMBER_OF_INFERENCE_ROWS]);

#endif
