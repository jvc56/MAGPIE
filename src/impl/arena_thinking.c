#include "arena_thinking.h"

#include "../def/arena_defs.h"
#include "../def/game_history_defs.h"
#include "../ent/alias_method.h"
#include "../ent/board.h"
#include "../ent/encoded_rack.h"
#include "../ent/endgame_results.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/inference_results.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/sim_results.h"
#include "../ent/stats.h"
#include "../str/move_string.h"
#include "../str/rack_string.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "gameplay.h"
#include "peg.h"
#include "play_chooser.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void string_builder_add_arena_move(StringBuilder *sb, const Move *move,
                                   const Board *board,
                                   const LetterDistribution *ld) {
  if (move_get_type(move) == GAME_EVENT_PASS) {
    string_builder_add_string(sb, "pass");
    return;
  }
  // As people write it: "8G S(CAT)TER" or "(exch AB)".
  StringBuilder *text = string_builder_create();
  string_builder_add_move(text, board, move, ld, false);
  const char *written = string_builder_peek(text);
  const char *space = strchr(written, ' ');
  if (!space) {
    string_builder_add_string(sb, "pass");
  } else if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    string_builder_add_formatted_string(
        sb, "ex.%.*s", (int)strcspn(space + 1, ")"), space + 1);
  } else {
    string_builder_add_formatted_string(sb, "%.*s.%.*s", (int)(space - written),
                                        written, (int)strcspn(space + 1, " "),
                                        space + 1);
  }
  string_builder_destroy(text);
}

static void add_move_field(StringBuilder *sb, const char *key, const Move *move,
                           const Game *game, bool *first) {
  StringBuilder *text = string_builder_create();
  string_builder_add_arena_move(text, move, game_get_board(game),
                                game_get_ld(game));
  json_write_string_field(sb, key, string_builder_peek(text), first);
  string_builder_destroy(text);
}

// Starts a play's object, with what holds for it whatever the search.
static void add_play_start(StringBuilder *sb, const Move *move,
                           const Game *game, int play_idx, bool *first) {
  if (play_idx > 0) {
    string_builder_add_char(sb, ',');
  }
  json_write_object_start(sb);
  add_move_field(sb, "move", move, game, first);
  json_write_int_field(sb, "score", equity_to_int(move_get_score(move)), first);
  StringBuilder *leave = string_builder_create();
  string_builder_add_move_leave(leave,
                                player_get_rack(game_get_player(
                                    game, game_get_player_on_turn_index(game))),
                                move, game_get_ld(game));
  if (string_builder_length(leave) > 0) {
    json_write_string_field(sb, "leave", string_builder_peek(leave), first);
  }
  string_builder_destroy(leave);
}

static void add_sim(StringBuilder *sb, SimResults *results, const Game *game,
                    bool *first) {
  json_write_int_field(
      sb, "iters", (int64_t)sim_results_get_iteration_count(results), first);
  if (!sim_results_lock_and_sort_display_simmed_plays(results)) {
    return;
  }
  const int num_plays = sim_results_get_number_of_plays(results);
  json_write_array_start(sb, "moves", first);
  for (int play_idx = 0;
       play_idx < num_plays && play_idx < ARENA_MAX_SHOWN_PLAYS; play_idx++) {
    const SimmedPlay *play =
        sim_results_get_display_simmed_play(results, play_idx);
    const Stat *equity = simmed_play_get_equity_stat(play);
    bool first_field = true;
    add_play_start(sb, simmed_play_get_move(play), game, play_idx,
                   &first_field);
    json_write_double_field(
        sb, "wp", 100 * stat_get_mean(simmed_play_get_win_pct_stat(play)),
        &first_field);
    json_write_double_field(sb, "wpse", 100 * simmed_play_get_win_pct_sem(play),
                            &first_field);
    json_write_double_field(sb, "eq", stat_get_mean(equity), &first_field);
    json_write_double_field(sb, "eqse", stat_get_sem(equity), &first_field);
    json_write_int_field(
        sb, "iters", (int64_t)simmed_play_get_num_rollouts(play), &first_field);
    json_write_object_end(sb);
  }
  json_write_array_end(sb);
  sim_results_unlock_simmed_plays(results);
}

static void add_peg(StringBuilder *sb, const PegResult *result,
                    const Game *game, bool *first) {
  json_write_int_field(sb, "depth", result->last_completed_stage + 1, first);
  json_write_array_start(sb, "moves", first);
  for (int play_idx = 0;
       play_idx < result->n_top_cands && play_idx < ARENA_MAX_SHOWN_PLAYS;
       play_idx++) {
    const PegRankedCand *play = &result->top_cands[play_idx];
    bool first_field = true;
    add_play_start(sb, &play->move, game, play_idx, &first_field);
    json_write_double_field(sb, "wp", 100 * play->win_pct, &first_field);
    if (!play->spread_unknown) {
      json_write_double_field(sb, "spread", play->mean_spread, &first_field);
    }
    json_write_object_end(sb);
  }
  json_write_array_end(sb);
}

static void add_endgame(StringBuilder *sb, const EndgameResults *results,
                        const Game *game, bool *first) {
  const PVLine *line = endgame_results_get_pvline(results, ENDGAME_RESULT_BEST);
  if (!line || line->num_moves == 0) {
    return;
  }
  json_write_int_field(sb, "depth",
                       endgame_results_get_depth(results, ENDGAME_RESULT_BEST),
                       first);
  Game *playout = game_duplicate(game);
  json_write_array_start(sb, "moves", first);
  bool first_field = true;
  Move move;
  small_move_to_move(&move, &line->moves[0], game_get_board(game));
  add_play_start(sb, &move, game, 0, &first_field);
  json_write_double_field(
      sb, "spread", endgame_results_get_value(results, ENDGAME_RESULT_BEST),
      &first_field);
  json_write_array_start(sb, "line", &first_field);
  for (int move_idx = 0; move_idx < line->num_moves; move_idx++) {
    small_move_to_move(&move, &line->moves[move_idx], game_get_board(playout));
    StringBuilder *text = string_builder_create();
    string_builder_add_arena_move(text, &move, game_get_board(playout),
                                  game_get_ld(playout));
    if (move_idx > 0) {
      string_builder_add_char(sb, ',');
    }
    json_write_quoted(sb, string_builder_peek(text));
    string_builder_destroy(text);
    play_move(&move, playout, NULL);
  }
  json_write_array_end(sb);
  json_write_object_end(sb);
  json_write_array_end(sb);
  game_destroy(playout);
}

typedef struct ShownLeave {
  uint32_t item_idx;
  double probability;
} ShownLeave;

// The leaves the opponent most likely kept. The chooser keeps no list of them,
// only the table its sim draws them from. After an exchange a leave is there
// once for each set of tiles thrown back, which is not worth adding up here,
// while the clock runs.
static void add_inference(StringBuilder *sb, const InferenceResults *results,
                          const LetterDistribution *ld, bool *first) {
  const AliasMethod *table = inference_results_get_alias_method(results);
  if (!table || table->num_items == 0 ||
      inference_results_get_target_number_of_tiles_exchanged(results) > 0) {
    return;
  }
  const uint32_t num_items = table->num_items;
  double *shares = calloc_or_die(num_items, sizeof(double));
  for (uint32_t item_idx = 0; item_idx < num_items; item_idx++) {
    const AliasMethodItem *item = &table->items[item_idx];
    shares[item_idx] += item->probability;
    shares[item->alias] += 1 - item->probability;
  }
  ShownLeave shown[ARENA_MAX_SHOWN_LEAVES];
  int num_shown = 0;
  for (uint32_t item_idx = 0; item_idx < num_items; item_idx++) {
    const double probability = shares[item_idx] / num_items;
    if (num_shown == ARENA_MAX_SHOWN_LEAVES &&
        probability <= shown[num_shown - 1].probability) {
      continue;
    }
    int place =
        num_shown < ARENA_MAX_SHOWN_LEAVES ? num_shown++ : num_shown - 1;
    while (place > 0 && shown[place - 1].probability < probability) {
      shown[place] = shown[place - 1];
      place--;
    }
    shown[place] =
        (ShownLeave){.item_idx = item_idx, .probability = probability};
  }
  free(shares);
  Rack leave;
  rack_set_dist_size_and_reset(&leave, ld_get_size(ld));
  rack_decode(&table->items[shown[0].item_idx].rack, &leave);
  if (rack_is_empty(&leave)) {
    return;
  }
  json_write_raw_key(sb, "infer", first);
  bool first_field = true;
  json_write_object_start(sb);
  json_write_int_field(sb, "count", num_items, &first_field);
  json_write_int_field(sb, "kept", rack_get_total_letters(&leave),
                       &first_field);
  json_write_array_start(sb, "leaves", &first_field);
  for (int leave_idx = 0; leave_idx < num_shown; leave_idx++) {
    rack_decode(&table->items[shown[leave_idx].item_idx].rack, &leave);
    StringBuilder *text = string_builder_create();
    string_builder_add_rack(text, &leave, ld, false);
    if (leave_idx > 0) {
      string_builder_add_char(sb, ',');
    }
    bool first_leave_field = true;
    json_write_object_start(sb);
    json_write_string_field(sb, "leave", string_builder_peek(text),
                            &first_leave_field);
    json_write_double_field(sb, "prob", shown[leave_idx].probability,
                            &first_leave_field);
    json_write_object_end(sb);
    string_builder_destroy(text);
  }
  json_write_array_end(sb);
  json_write_object_end(sb);
}

void string_builder_add_arena_thinking(StringBuilder *sb,
                                       const PlayChooser *play_chooser,
                                       const Game *game) {
  const PlayChooserReport *report = play_chooser_get_report(play_chooser);
  const PlayChooserAnalysis analysis = play_chooser_get_analysis(play_chooser);
  bool first = true;
  json_write_object_start(sb);
  const char *mode = "gen";
  if (analysis.sim_results) {
    mode = "sim";
  } else if (analysis.peg_result) {
    mode = "peg";
  } else if (analysis.endgame_results) {
    mode = "endgame";
  } else if (report->used_book) {
    mode = "book";
  }
  json_write_string_field(sb, "mode", mode, &first);
  json_write_int_field(sb, "time", (int64_t)(1000 * report->used_seconds),
                       &first);
  if (analysis.sim_results) {
    add_sim(sb, analysis.sim_results, game, &first);
  } else if (analysis.peg_result) {
    add_peg(sb, analysis.peg_result, game, &first);
  } else if (analysis.endgame_results) {
    add_endgame(sb, analysis.endgame_results, game, &first);
  }
  if (analysis.inference_results) {
    add_inference(sb, analysis.inference_results, game_get_ld(game), &first);
  }
  json_write_object_end(sb);
}
