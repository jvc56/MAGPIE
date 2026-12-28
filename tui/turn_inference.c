#include "turn_inference.h"

#include "../src/ent/inference_results.h"
#include "../src/ent/inference_summary.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "game_state.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

bool tui_turn_inference_applies(const TuiGameState *state, int turn_idx) {
  if (turn_idx < 1 || turn_idx >= state->history_count) {
    return false;
  }
  const TuiHistoryEntry *entry = &state->history[turn_idx];
  const TuiHistoryEntry *prev = &state->history[turn_idx - 1];
  if (entry->kind != TUI_HISTORY_ENTRY_MOVE ||
      prev->kind != TUI_HISTORY_ENTRY_MOVE || prev->pending ||
      prev->player_idx == entry->player_idx || prev->challenged_off ||
      prev->cgp_before[0] == '\0' || prev->move_str[0] == '\0' ||
      strcmp(prev->move_str, "pass") == 0) {
    return false;
  }
  // With the bag empty the opponent holds exactly the unseen tiles.
  return !entry->bag_before_known || entry->bag_before > 0;
}

void tui_inference_summary_fill(InferenceResults *results,
                                const LetterDistribution *ld, const KLV *klv,
                                int target_player_idx, const char *after_move,
                                TuiInferenceSummary *out) {
  memset(out, 0, sizeof(*out));
  out->target_player_idx = target_player_idx;
  (void)snprintf(out->after_move, sizeof(out->after_move), "%s", after_move);
  inference_summary_fill(results, ld, klv, &out->inferred);
}

int tui_inference_summary_rows(const TuiInferenceSummary *summary, bool has_bag,
                               int max_rows,
                               bool shown[TUI_NUMBER_OF_INFERENCE_ROWS]) {
  const bool any_kept = summary != NULL && summary->inferred.kept.count > 0;
  const bool any_thrown = summary != NULL && summary->inferred.thrown.count > 0;
  shown[TUI_INFERENCE_ROW_HEADER] = any_kept || any_thrown;
  shown[TUI_INFERENCE_ROW_KEPT_LETTERS] = any_kept;
  shown[TUI_INFERENCE_ROW_KEPT_MEASURES] = any_kept;
  shown[TUI_INFERENCE_ROW_THROWN_LETTERS] = any_thrown;
  shown[TUI_INFERENCE_ROW_THROWN_MEASURES] = any_thrown;
  shown[TUI_INFERENCE_ROW_BAG] = has_bag;
  int number_of_rows = 0;
  for (int row_idx = 0; row_idx < TUI_NUMBER_OF_INFERENCE_ROWS; row_idx++) {
    number_of_rows += shown[row_idx] ? 1 : 0;
  }
  const tui_inference_row_t rows_to_drop[] = {TUI_INFERENCE_ROW_THROWN_MEASURES,
                                              TUI_INFERENCE_ROW_BAG,
                                              TUI_INFERENCE_ROW_THROWN_LETTERS};
  const int number_of_rows_to_drop =
      (int)(sizeof(rows_to_drop) / sizeof(rows_to_drop[0]));
  for (int drop_idx = 0;
       drop_idx < number_of_rows_to_drop && number_of_rows > max_rows;
       drop_idx++) {
    const tui_inference_row_t row = rows_to_drop[drop_idx];
    // The one row of a turn without an inference, or the one row about the
    // tiles of an exchange that kept none, stays.
    const bool droppable =
        (row == TUI_INFERENCE_ROW_BAG && (any_kept || any_thrown)) ||
        (row == TUI_INFERENCE_ROW_THROWN_LETTERS && any_kept) ||
        row == TUI_INFERENCE_ROW_THROWN_MEASURES;
    if (shown[row] && droppable) {
      shown[row] = false;
      number_of_rows--;
    }
  }
  if (number_of_rows > max_rows) {
    for (int row_idx = 0; row_idx < TUI_NUMBER_OF_INFERENCE_ROWS; row_idx++) {
      shown[row_idx] = false;
    }
    return 0;
  }
  return number_of_rows;
}
