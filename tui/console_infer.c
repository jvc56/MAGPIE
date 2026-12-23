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
#include "turn_inference.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // Leaves listed in the summary, most likely first.
  CONSOLE_INFER_TOP_LEAVES = 10,
  // Letters listed as more and as less likely than at random.
  CONSOLE_INFER_MAX_LETTERS = 4,
};

// Writes the letters the inference makes more likely (`sign` 1) or less
// likely (-1) than a random draw to be among `tiles`, furthest first, each
// with the change in its chance of being there: "S +31%  E +12%".
static void letter_changes(const LetterDistribution *ld,
                           const TuiInferenceTiles *tiles, int sign, char *out,
                           size_t out_size) {
  out[0] = '\0';
  size_t used = 0;
  MachineLetter letters[CONSOLE_INFER_MAX_LETTERS];
  const int letter_count = tui_inference_tiles_letters(
      tiles, ld_get_size(ld), sign, CONSOLE_INFER_MAX_LETTERS, letters);
  for (int letter_idx = 0; letter_idx < letter_count; letter_idx++) {
    const MachineLetter ml = letters[letter_idx];
    const double change =
        100.0 * (tiles->letter_chance[ml] - tiles->letter_chance_random[ml]);
    char *letter = ld_ml_to_hl(ld, ml);
    const int written = snprintf(out + used, out_size - used, "%s%s %+.0f%%",
                                 used > 0 ? "  " : "", letter, change);
    free(letter);
    if (written < 0 || (size_t)written >= out_size - used) {
      out[used] = '\0';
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
  // A leave's share is its weight among those of every rack the
  // inference weighed, as in the engine's own inference report, where an
  // exchange's leaves are counted among whole racks.
  const bool exchange =
      inference_results_get_target_number_of_tiles_exchanged(results) > 0;
  const double total_weight =
      stat_get_total_weight(inference_results_get_equity_values(
          results, exchange ? INFERENCE_TYPE_RACK : INFERENCE_TYPE_LEAVE));
  if (total_weight <= 0.0) {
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
    const double pct = 100.0 * leave_rack_get_weight(leave_rack) / total_weight;
    (void)snprintf(line, sizeof(line), "%3d. %-8s %5.1f%%", leave_idx + 1,
                   string_builder_peek(sb)[0] != '\0' ? string_builder_peek(sb)
                                                      : "(none)",
                   pct);
    add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  }
  string_builder_destroy(sb);
}

// How `tiles` (the tiles kept, or the tiles thrown back, as `label` says)
// compare with as many drawn at random from the unseen tiles: their value
// as a leave, their face value and their vowels, then the letters made
// more and less likely to be among them.
static void add_tiles(TuiGameState *state, const TuiInferenceTiles *tiles,
                      const char *label) {
  if (tiles->count <= 0) {
    return;
  }
  char line[TUI_CONSOLE_LINE_MAX];
  (void)snprintf(line, sizeof(line), "%-14s%6s   random", "", label);
  add_line(state, TUI_CONSOLE_LINE_DIM, line);
  if (tiles->has_leave_value) {
    (void)snprintf(line, sizeof(line), "leave value   %+6.1f   %+6.1f",
                   tiles->leave_value, tiles->leave_value_random);
    add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  }
  (void)snprintf(line, sizeof(line), "tile points   %6.1f   %6.1f",
                 tiles->face_value, tiles->face_value_random);
  add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  (void)snprintf(line, sizeof(line), "vowels        %6.1f   %6.1f",
                 tiles->vowels, tiles->vowels_random);
  add_line(state, TUI_CONSOLE_LINE_TEXT, line);

  char changes[96];
  letter_changes(state->ld, tiles, 1, changes, sizeof(changes));
  if (changes[0] != '\0') {
    (void)snprintf(line, sizeof(line), "more likely %s: %s", label, changes);
    add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  }
  letter_changes(state->ld, tiles, -1, changes, sizeof(changes));
  if (changes[0] != '\0') {
    (void)snprintf(line, sizeof(line), "less likely %s: %s", label, changes);
    add_line(state, TUI_CONSOLE_LINE_TEXT, line);
  }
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
             "No inference: there is no play by the opponent before this "
             "turn to infer from, or it used every tile they were known to "
             "hold (a bingo, or a record listing only the tiles played).");
    return;
  }

  const int target = summary->target_player_idx;
  const char *name =
      target >= 0 && target < 2 && state->player_names[target][0] != '\0'
          ? state->player_names[target]
          : "The opponent";
  if (summary->kept.count > 0) {
    (void)snprintf(line, sizeof(line), "%s kept %d after %s", name,
                   summary->kept.count, summary->after_move);
  } else {
    (void)snprintf(line, sizeof(line), "%s threw back %d after %s", name,
                   summary->thrown.count, summary->after_move);
  }
  add_line(state, TUI_CONSOLE_LINE_TEXT, line);

  // How much the move told, and how the racks were weighed, as the
  // Analysis panel's header has them.
  char weighing[48];
  if (summary->temperature > 0.0) {
    (void)snprintf(weighing, sizeof(weighing), "temperature %.1f",
                   summary->temperature);
  } else {
    (void)snprintf(weighing, sizeof(weighing), "margin %g",
                   summary->equity_margin);
  }
  if (summary->telegraphed_bits >= 0.0) {
    (void)snprintf(line, sizeof(line), "telegraphed %.1f bits \xc2\xb7 %s",
                   summary->telegraphed_bits, weighing);
  } else {
    (void)snprintf(line, sizeof(line), "%s", weighing);
  }
  add_line(state, TUI_CONSOLE_LINE_DIM, line);

  add_tiles(state, &summary->kept, "kept");
  add_tiles(state, &summary->thrown, "thrown");

  add_top_leaves(state, entry->inference);
}
