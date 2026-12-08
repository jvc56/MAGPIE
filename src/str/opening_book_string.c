#include "opening_book_string.h"

#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include "../ent/rack.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "move_string.h"
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

enum {
  // Index, move, leave, score, BU, Wp, StEq, It, Vt.
  BOOK_HUMAN_BASE_COLS = 9,
  // Index, move, leave, score, Ig, Wp, WpSE, Eq, EqSE, StEq, It: the sim
  // table's UCGI columns, BU aside.
  BOOK_UCGI_BASE_COLS = 11,
  // Job ids are UUIDs; the first 8 characters name one.
  BOOK_JOB_ID_CHARS = 8,
};

#define BOOK_MISSING "-"

// What the book's settings say about the job, for its header.
static void add_book_header(StringBuilder *sb, const OpeningBook *book,
                            const OpeningBookRecord *record) {
  ErrorStack *error_stack = error_stack_create();
  const JsonValue *settings =
      json_parse(opening_book_get_settings(book), error_stack);
  const JsonValue *job = json_object_get(settings, "job");
  const JsonValue *job_settings = json_object_get(job, "job");
  const JsonValue *players = json_object_get(job, "players");
  const JsonValue *player =
      json_is_array(players) ? json_array_get(players, 0) : NULL;
  const char *title = json_get_string_or_null(job_settings, "title");
  const char *job_id = json_get_string_or_null(job_settings, "id");
  const char *rule = json_get_string_or_null(settings, "rule");
  string_builder_add_formatted_string(
      sb, "Opening book %s: %s (job %.*s), %s\n", opening_book_get_name(book),
      title != NULL ? title : "?", BOOK_JOB_ID_CHARS,
      job_id != NULL ? job_id : "?", rule != NULL ? rule : "?");
  if (player != NULL) {
    string_builder_add_formatted_string(
        sb,
        "Each sim: %d plies, %d plays, %d to %" PRId64
        " iterations a play, stopping at %.0f%%\n",
        json_get_int_or(player, "num_plies", 0),
        json_get_int_or(player, "num_plays", 0),
        json_get_int_or(player, "min_play_iterations", 0),
        json_get_int64_or(player, "max_iterations", 0),
        json_get_double_or(player, "stopping_pct", 0.0));
  }
  json_destroy(settings);
  error_stack_destroy(error_stack);
  string_builder_add_formatted_string(
      sb,
      "%d sims pooled, vote %d-%d%s; the first sim ranked %d plays, of "
      "which the book has the %d leaders\n\n",
      opening_book_record_get_num_sims(record),
      opening_book_record_get_top_votes(record),
      opening_book_record_get_runner_up_votes(record),
      opening_book_record_has_no_consensus(record) ? ", no consensus" : "",
      opening_book_record_get_num_ranked(record),
      opening_book_record_get_num_moves(record));
}

static void add_book_table(StringBuilder *sb, const Game *game,
                           const OpeningBookRecord *record,
                           const MoveList *move_list, int num_display_plays,
                           int num_display_plies, bool use_ucgi_format,
                           bool show_bu) {
  const LetterDistribution *ld = game_get_ld(game);
  const Board *board = game_get_board(game);
  const Rack *rack = move_list_get_rack(move_list);
  const bool display_bu = !use_ucgi_format || show_bu;
  const int num_cols =
      use_ucgi_format
          ? BOOK_UCGI_BASE_COLS + (display_bu ? 1 : 0) + num_display_plies * 3
          : BOOK_HUMAN_BASE_COLS + num_display_plies * 2;
  const int num_rows = num_display_plays + (use_ucgi_format ? 0 : 1);
  StringGrid *sg = string_grid_create(num_rows, num_cols, 1);
  int curr_row = 0;
  if (!use_ucgi_format) {
    const char *headers[BOOK_HUMAN_BASE_COLS] = {"",   "Move", "Lv", "Sc", "BU",
                                                 "Wp", "StEq", "It", "Vt"};
    int curr_col = 0;
    for (int header_idx = 0; header_idx < BOOK_HUMAN_BASE_COLS; header_idx++) {
      string_grid_set_cell(sg, curr_row, curr_col++,
                           string_duplicate(headers[header_idx]));
    }
    for (int ply_idx = 0; ply_idx < num_display_plies; ply_idx++) {
      string_grid_set_cell(sg, curr_row, curr_col++,
                           get_formatted_string("P%d-S", ply_idx + 1));
      string_grid_set_cell(sg, curr_row, curr_col++,
                           get_formatted_string("P%d-BP", ply_idx + 1));
    }
    curr_row++;
  }
  StringBuilder *move_sb = string_builder_create();
  for (int move_idx = 0; move_idx < num_display_plays; move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    const OpeningBookMove *book_move =
        opening_book_record_get_move(record, move_idx);
    int curr_col = 0;
    string_grid_set_cell(sg, curr_row, curr_col++,
                         get_formatted_string("%d:", move_idx + 1));
    string_builder_add_move(move_sb, board, move, ld, false);
    string_grid_set_cell(sg, curr_row, curr_col++,
                         string_builder_dump(move_sb, NULL));
    string_builder_clear(move_sb);
    string_builder_add_move_leave(move_sb, rack, move, ld);
    string_grid_set_cell(sg, curr_row, curr_col++,
                         string_builder_dump(move_sb, NULL));
    string_builder_clear(move_sb);
    string_grid_set_cell(
        sg, curr_row, curr_col++,
        get_formatted_string("%d", equity_to_int(move_get_score(move))));
    if (use_ucgi_format) {
      // Ig: the book does not judge plays alike.
      string_grid_set_cell(sg, curr_row, curr_col++,
                           string_duplicate(BOOK_MISSING));
    }
    if (display_bu) {
      string_grid_set_cell(
          sg, curr_row, curr_col++,
          get_formatted_string(
              "%.2f", opening_book_move_get_utility(book_move) * 100.0));
    }
    string_grid_set_cell(
        sg, curr_row, curr_col++,
        get_formatted_string("%.2f", opening_book_move_get_win_pct(book_move)));
    if (use_ucgi_format) {
      // WpSE, Eq and EqSE.
      for (int missing_idx = 0; missing_idx < 3; missing_idx++) {
        string_grid_set_cell(sg, curr_row, curr_col++,
                             string_duplicate(BOOK_MISSING));
      }
    }
    const double static_equity =
        move_get_type(move) == GAME_EVENT_PASS
            ? EQUITY_PASS_DISPLAY_DOUBLE
            : equity_to_double(opening_book_move_get_equity(book_move));
    string_grid_set_cell(sg, curr_row, curr_col++,
                         get_formatted_string("%.2f", static_equity));
    string_grid_set_cell(
        sg, curr_row, curr_col++,
        get_formatted_string("%" PRIu32,
                             opening_book_move_get_iterations(book_move)));
    if (!use_ucgi_format) {
      string_grid_set_cell(
          sg, curr_row, curr_col++,
          get_formatted_string("%d", opening_book_move_get_votes(book_move)));
    }
    for (int ply_idx = 0; ply_idx < num_display_plies; ply_idx++) {
      string_grid_set_cell(
          sg, curr_row, curr_col++,
          get_formatted_string(
              "%.2f", opening_book_move_get_ply_score(book_move, ply_idx)));
      if (use_ucgi_format) {
        string_grid_set_cell(sg, curr_row, curr_col++,
                             string_duplicate(BOOK_MISSING));
      }
      string_grid_set_cell(
          sg, curr_row, curr_col++,
          get_formatted_string(
              "%.2f", opening_book_move_get_ply_bingo_pct(book_move, ply_idx)));
    }
    curr_row++;
  }
  string_builder_destroy(move_sb);
  string_builder_add_string_grid(sb, sg, false);
  string_grid_destroy(sg);
}

char *opening_book_record_get_string(const Game *game, const OpeningBook *book,
                                     const OpeningBookRecord *record,
                                     const MoveList *move_list,
                                     int max_num_display_plays,
                                     int max_num_display_plies,
                                     bool use_ucgi_format, bool show_bu,
                                     const char *game_board_string) {
  const int num_moves = move_list_get_count(move_list);
  const int num_display_plays =
      num_moves < max_num_display_plays ? num_moves : max_num_display_plays;
  const int num_display_plies = OPENING_BOOK_PLIES < max_num_display_plies
                                    ? OPENING_BOOK_PLIES
                                    : max_num_display_plies;
  StringBuilder *sb = string_builder_create();
  if (!use_ucgi_format) {
    add_book_header(sb, book, record);
  }
  add_book_table(sb, game, record, move_list, num_display_plays,
                 num_display_plies, use_ucgi_format, show_bu);
  if (!use_ucgi_format) {
    string_builder_add_formatted_string(
        sb, "\nShowing %d of %d plays\nShowing %d of %d plies\n",
        num_display_plays, num_moves, num_display_plies, OPENING_BOOK_PLIES);
  }
  char *table = string_builder_dump_and_destroy(sb, NULL);
  if (game_board_string == NULL || use_ucgi_format) {
    return table;
  }
  StringBuilder *with_board = string_builder_create();
  string_builder_add_with_board_interleave(with_board, table,
                                           game_board_string);
  free(table);
  return string_builder_dump_and_destroy(with_board, NULL);
}
