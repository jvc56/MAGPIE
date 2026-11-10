#include "console_infer.h"

#include "../src/def/inference_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/leave_rack.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/rack.h"
#include "../src/ent/stats.h"
#include "../src/str/rack_string.h"
#include "../src/util/string_util.h"
#include "console.h"
#include "game_state.h"
#include "render_common.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // Leaves listed in the summary, most likely first.
  CONSOLE_INFER_TOP_LEAVES = 10,
  // Letters listed as more and as less likely than at random.
  CONSOLE_INFER_MAX_LETTERS = 4,
};

// A letter is listed as more or less likely than at random when its
// expected count on the leave differs by at least this much.
static const double CONSOLE_INFER_LETTER_DELTA_MIN = 0.1;

// Writes the letters whose expected count on the kept leave is most
// above (`sign` 1) or below (-1) a random leave's, as "S +0.6 E +0.3".
static void letter_deltas(const LetterDistribution *ld,
                          const TuiInferenceSummary *summary, int sign,
                          char *out, size_t out_size) {
  out[0] = '\0';
  size_t used = 0;
  const int ld_size = ld_get_size(ld);
  bool listed[MAX_ALPHABET_SIZE] = {false};
  for (int listed_count = 0; listed_count < CONSOLE_INFER_MAX_LETTERS;
       listed_count++) {
    int best_ml = -1;
    double best_delta = CONSOLE_INFER_LETTER_DELTA_MIN;
    for (int ml = 0; ml < ld_size && ml < MAX_ALPHABET_SIZE; ml++) {
      const double delta =
          sign * (summary->letter_mean[ml] - summary->letter_random[ml]);
      if (!listed[ml] && delta >= best_delta) {
        best_ml = ml;
        best_delta = delta;
      }
    }
    if (best_ml < 0) {
      break;
    }
    listed[best_ml] = true;
    char *letter = ld_ml_to_hl(ld, (MachineLetter)best_ml);
    const int written =
        snprintf(out + used, out_size - used, "%s%s %+.1f",
                 used > 0 ? "  " : "", letter, sign * best_delta);
    free(letter);
    if (written < 0 || (size_t)written >= out_size - used) {
      break;
    }
    used += (size_t)written;
  }
}

static void add_line(TuiGameState *state, TuiConsoleLineKind kind,
                     const char *text) {
  tui_console_add(&state->console, kind, text);
}

// The most likely leaves, with the share of the inferred racks that
// kept each.
static void add_top_leaves(TuiGameState *state, InferenceResults *results) {
  const LeaveRackList *leaves = inference_results_get_leave_rack_list(results);
  const int leave_count =
      leaves != NULL ? leave_rack_list_get_count(leaves) : 0;
  if (leave_count == 0) {
    return;
  }
  // An exchange's leaves are counted among whole racks, as the engine's
  // own inference report does.
  const bool exchange =
      inference_results_get_target_number_of_tiles_exchanged(results) > 0;
  const uint64_t total_draws =
      stat_get_num_samples(inference_results_get_equity_values(
          results, exchange ? INFERENCE_TYPE_RACK : INFERENCE_TYPE_LEAVE));
  if (total_draws == 0) {
    return;
  }
  add_line(state, TUI_CONSOLE_LINE_DIM, "Most likely leaves:");
  const int ld_size = ld_get_size(state->ld);
  StringBuilder *sb = string_builder_create();
  const int shown = leave_count < CONSOLE_INFER_TOP_LEAVES
                        ? leave_count
                        : CONSOLE_INFER_TOP_LEAVES;
  char line[TUI_CONSOLE_LINE_MAX];
  for (int leave_idx = 0; leave_idx < shown; leave_idx++) {
    const LeaveRack *leave_rack = leave_rack_list_get_rack(leaves, leave_idx);
    Rack leave;
    rack_set_dist_size_and_reset(&leave, ld_size);
    leave_rack_get_leave(leave_rack, &leave);
    string_builder_clear(sb);
    string_builder_add_rack(sb, &leave, state->ld, false);
    const double pct =
        100.0 * (double)leave_rack_get_draws(leave_rack) / (double)total_draws;
    (void)snprintf(line, sizeof(line), "%3d. %-8s %5.1f%%", leave_idx + 1,
                   string_builder_peek(sb)[0] != '\0' ? string_builder_peek(sb)
                                                      : "(none)",
                   pct);
    add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  }
  string_builder_destroy(sb);
}

void tui_console_add_inference(TuiGameState *state, int turn_idx) {
  char line[TUI_CONSOLE_LINE_MAX];
  (void)snprintf(line, sizeof(line), "Turn %d \xc2\xb7 /infer", turn_idx + 1);
  add_line(state, TUI_CONSOLE_LINE_HEADING, line);
  if (turn_idx < 0 || turn_idx >= state->history_count) {
    return;
  }
  TuiHistoryEntry *entry = &state->history[turn_idx];
  const TuiInferenceSummary *summary = &entry->inference_summary;
  if (entry->inference == NULL || !summary->valid) {
    add_line(state, TUI_CONSOLE_LINE_TEXT,
             "No inference: the opponent's play before this turn opened the "
             "game or used every tile they were known to hold (a bingo, or "
             "a record listing only the tiles played).");
    return;
  }

  char racks[16];
  format_count_compact(summary->racks, racks, sizeof(racks));
  const int target = summary->target_player_idx;
  const char *name =
      target >= 0 && target < 2 && state->player_names[target][0] != '\0'
          ? state->player_names[target]
          : "The opponent";
  (void)snprintf(line, sizeof(line),
                 "%s kept %d after %s \xc2\xb7 %s racks fit", name,
                 summary->kept, summary->after_move, racks);
  add_line(state, TUI_CONSOLE_LINE_TEXT, line);

  add_line(state, TUI_CONSOLE_LINE_DIM, "                kept   random");
  (void)snprintf(line, sizeof(line), "leave value   %+6.1f   %+6.1f",
                 summary->leave_value, summary->leave_value_random);
  add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  (void)snprintf(line, sizeof(line), "tile points   %6.1f   %6.1f",
                 summary->face_value, summary->face_value_random);
  add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  (void)snprintf(line, sizeof(line), "vowels        %6.1f   %6.1f",
                 summary->vowels, summary->vowels_random);
  add_line(state, TUI_CONSOLE_LINE_TEXT, line);

  char deltas[96];
  letter_deltas(state->ld, summary, 1, deltas, sizeof(deltas));
  if (deltas[0] != '\0') {
    (void)snprintf(line, sizeof(line), "more than random: %s", deltas);
    add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  }
  letter_deltas(state->ld, summary, -1, deltas, sizeof(deltas));
  if (deltas[0] != '\0') {
    (void)snprintf(line, sizeof(line), "fewer than random: %s", deltas);
    add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  }

  add_top_leaves(state, entry->inference);
}
