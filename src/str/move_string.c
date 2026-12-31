#include "move_string.h"

#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/if_only_move.h"
#include "../ent/if_only_play.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/rack.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "if_only_string.h"
#include "letter_distribution_string.h"
#include "rack_string.h"
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void string_builder_add_move_description(StringBuilder *move_string_builder,
                                         const Move *move,
                                         const LetterDistribution *ld) {
  string_builder_add_if_only_swap(move_string_builder, move_get_if_only(move),
                                  false);
  if (move_get_type(move) != GAME_EVENT_PASS) {
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      if (board_is_dir_vertical(move_get_dir(move))) {
        string_builder_add_formatted_string(move_string_builder, "%c%d ",
                                            move_get_col_start(move) + 'A',
                                            move_get_row_start(move) + 1);
      } else {
        string_builder_add_formatted_string(move_string_builder, "%d%c ",
                                            move_get_row_start(move) + 1,
                                            move_get_col_start(move) + 'A');
      }
    } else if (move_is_unknown_exchange(move)) {
      string_builder_add_formatted_string(move_string_builder, "(Exch %d)",
                                          move_get_tiles_played(move));
      return;
    } else {
      string_builder_add_string(move_string_builder, "(Exch ");
    }

    int number_of_tiles_to_print = move_get_tiles_length(move);

    for (int i = 0; i < number_of_tiles_to_print; i++) {
      MachineLetter letter = move_get_tile(move, i);
      if (letter == PLAYED_THROUGH_MARKER &&
          move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
        string_builder_add_char(move_string_builder, ASCII_PLAYED_THROUGH);
      } else {
        string_builder_add_user_visible_letter(move_string_builder, ld, letter);
      }
    }
    string_builder_add_if_only_blanks(move_string_builder, move, ld);
    if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
      string_builder_add_string(move_string_builder, ")");
    }
  } else {
    string_builder_add_string(move_string_builder, "(Pass)");
  }
}

void string_builder_add_move(StringBuilder *string_builder, const Board *board,
                             const Move *move, const LetterDistribution *ld,
                             bool add_score) {
  string_builder_add_if_only_swap(string_builder, move_get_if_only(move),
                                  false);
  if (move_get_type(move) == GAME_EVENT_PASS) {
    string_builder_add_string(string_builder, "pass");
    return;
  }

  if (move_is_unknown_exchange(move)) {
    string_builder_add_formatted_string(string_builder, "(exch %d)",
                                        move_get_tiles_played(move));
    return;
  }

  if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    string_builder_add_string(string_builder, "(exch ");
    for (int i = 0; i < move_get_tiles_played(move); i++) {
      string_builder_add_user_visible_letter(string_builder, ld,
                                             move_get_tile(move, i));
    }
    string_builder_add_string(string_builder, ")");
    return;
  }

  if (board_is_dir_vertical(move_get_dir(move))) {
    string_builder_add_char(string_builder,
                            (char)(move_get_col_start(move) + 'A'));
    string_builder_add_int(string_builder, move_get_row_start(move) + 1);
  } else {
    string_builder_add_int(string_builder, move_get_row_start(move) + 1);
    string_builder_add_char(string_builder,
                            (char)(move_get_col_start(move) + 'A'));
  }

  string_builder_add_spaces(string_builder, 1);
  int current_row = move_get_row_start(move);
  int current_col = move_get_col_start(move);
  for (int i = 0; i < move_get_tiles_length(move); i++) {
    MachineLetter tile = move_get_tile(move, i);
    MachineLetter print_tile = tile;
    if (tile == PLAYED_THROUGH_MARKER) {
      if (board) {
        print_tile = if_only_get_letter_after_swap(move, board, current_row,
                                                   current_col);
      }
      if (i == 0 && board) {
        string_builder_add_string(string_builder, "(");
      }
    }

    if (tile == PLAYED_THROUGH_MARKER && !board) {
      string_builder_add_string(string_builder, ".");
    } else {
      string_builder_add_user_visible_letter(string_builder, ld, print_tile);
    }

    if (board && (tile == PLAYED_THROUGH_MARKER) &&
        (i == move_get_tiles_length(move) - 1 ||
         move_get_tile(move, i + 1) != PLAYED_THROUGH_MARKER)) {
      string_builder_add_string(string_builder, ")");
    }

    if (board && (tile != PLAYED_THROUGH_MARKER) &&
        (i + 1 < move_get_tiles_length(move)) &&
        move_get_tile(move, i + 1) == PLAYED_THROUGH_MARKER) {
      string_builder_add_string(string_builder, "(");
    }

    if (board_is_dir_vertical(move_get_dir(move))) {
      current_row++;
    } else {
      current_col++;
    }
  }
  string_builder_add_if_only_blanks(string_builder, move, ld);
  if (board && add_score) {
    string_builder_add_spaces(string_builder, 1);
    string_builder_add_int(string_builder, equity_to_int(move_get_score(move)));
  }
}

void move_get_string(const Move *move, const Board *board,
                     const LetterDistribution *ld, bool add_score, char *dest,
                     size_t dest_size) {
  size_t pos = 0;
  const IfOnlyMove if_only = move_get_if_only(move);
  if (if_only.names_blanks || if_only_move_has_swap(if_only)) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, board, move, ld, add_score);
    pos = append_bounded(dest, dest_size, pos, string_builder_peek(sb));
    dest[pos] = '\0';
    string_builder_destroy(sb);
    return;
  }
  if (move_get_type(move) == GAME_EVENT_PASS) {
    pos = append_bounded(dest, dest_size, pos, "pass");
    dest[pos] = '\0';
    return;
  }

  if (move_is_unknown_exchange(move)) {
    char count_str[16];
    snprintf_or_die(count_str, sizeof(count_str), "(exch %d)",
                    move_get_tiles_played(move));
    pos = append_bounded(dest, dest_size, pos, count_str);
    dest[pos] = '\0';
    return;
  }

  if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    pos = append_bounded(dest, dest_size, pos, "(exch ");
    for (int i = 0; i < move_get_tiles_played(move); i++) {
      char *hl = ld_ml_to_hl(ld, move_get_tile(move, i));
      pos = append_bounded(dest, dest_size, pos, hl);
      free(hl);
    }
    pos = append_bounded(dest, dest_size, pos, ")");
    dest[pos] = '\0';
    return;
  }

  char position[16];
  if (board_is_dir_vertical(move_get_dir(move))) {
    snprintf_or_die(position, sizeof(position), "%c%d",
                    (char)(move_get_col_start(move) + 'A'),
                    move_get_row_start(move) + 1);
  } else {
    snprintf_or_die(position, sizeof(position), "%d%c",
                    move_get_row_start(move) + 1,
                    (char)(move_get_col_start(move) + 'A'));
  }
  pos = append_bounded(dest, dest_size, pos, position);
  pos = append_bounded(dest, dest_size, pos, " ");

  int current_row = move_get_row_start(move);
  int current_col = move_get_col_start(move);
  for (int i = 0; i < move_get_tiles_length(move); i++) {
    MachineLetter tile = move_get_tile(move, i);
    MachineLetter print_tile = tile;
    if (tile == PLAYED_THROUGH_MARKER) {
      if (board) {
        print_tile = board_get_letter(board, current_row, current_col);
      }
      if (i == 0 && board) {
        pos = append_bounded(dest, dest_size, pos, "(");
      }
    }

    if (tile == PLAYED_THROUGH_MARKER && !board) {
      pos = append_bounded(dest, dest_size, pos, ".");
    } else {
      char *hl = ld_ml_to_hl(ld, print_tile);
      pos = append_bounded(dest, dest_size, pos, hl);
      free(hl);
    }

    if (board && (tile == PLAYED_THROUGH_MARKER) &&
        (i == move_get_tiles_length(move) - 1 ||
         move_get_tile(move, i + 1) != PLAYED_THROUGH_MARKER)) {
      pos = append_bounded(dest, dest_size, pos, ")");
    }

    if (board && (tile != PLAYED_THROUGH_MARKER) &&
        (i + 1 < move_get_tiles_length(move)) &&
        move_get_tile(move, i + 1) == PLAYED_THROUGH_MARKER) {
      pos = append_bounded(dest, dest_size, pos, "(");
    }

    if (board_is_dir_vertical(move_get_dir(move))) {
      current_row++;
    } else {
      current_col++;
    }
  }
  if (board && add_score) {
    char score_str[16];
    snprintf_or_die(score_str, sizeof(score_str), " %d",
                    equity_to_int(move_get_score(move)));
    pos = append_bounded(dest, dest_size, pos, score_str);
  }
  dest[pos] = '\0';
}

void string_builder_add_ucgi_move(StringBuilder *move_string_builder,
                                  const Move *move, const Board *board,
                                  const LetterDistribution *ld) {
  string_builder_add_if_only_swap(move_string_builder, move_get_if_only(move),
                                  true);
  if (move_get_type(move) != GAME_EVENT_PASS) {
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      if (board_is_dir_vertical(move_get_dir(move))) {
        string_builder_add_formatted_string(move_string_builder, "%c%d ",
                                            move_get_col_start(move) + 'a',
                                            move_get_row_start(move) + 1);
      } else {
        string_builder_add_formatted_string(move_string_builder, "%d%c ",
                                            move_get_row_start(move) + 1,
                                            move_get_col_start(move) + 'a');
      }
    } else if (move_is_unknown_exchange(move)) {
      // The count alone, as the game record gives it.
      string_builder_add_formatted_string(move_string_builder, "ex %d",
                                          move_get_tiles_played(move));
      return;
    } else {
      string_builder_add_string(move_string_builder, "ex ");
    }

    int number_of_tiles_to_print = move_get_tiles_length(move);

    int ri = 0;
    int ci = 0;
    if (board_is_dir_vertical(move_get_dir(move))) {
      ri = 1;
    } else {
      ci = 1;
    }

    for (int i = 0; i < number_of_tiles_to_print; i++) {
      MachineLetter letter = move_get_tile(move, i);
      if (letter == PLAYED_THROUGH_MARKER &&
          move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
        int r = move_get_row_start(move) + (ri * i);
        int c = move_get_col_start(move) + (ci * i);
        letter = if_only_get_letter_after_swap(move, board, r, c);
      }
      string_builder_add_user_visible_letter(move_string_builder, ld, letter);
    }
    string_builder_add_if_only_blanks(move_string_builder, move, ld);
  } else {
    string_builder_add_string(move_string_builder, "pass");
  }
}

// Add the move and a score for it to the string builder: the move's own, or
// another recorded for it
void string_builder_add_gcg_move(StringBuilder *move_string_builder,
                                 const Move *move, const LetterDistribution *ld,
                                 Equity score) {
  const game_event_t move_type = move_get_type(move);
  string_builder_add_if_only_swap(move_string_builder, move_get_if_only(move),
                                  false);
  switch (move_type) {
  case GAME_EVENT_PASS:
    string_builder_add_char(move_string_builder, '-');
    break;
  case GAME_EVENT_EXCHANGE:;
    string_builder_add_char(move_string_builder, '-');
    const int num_tiles_played = move_get_tiles_played(move);
    if (move_is_unknown_exchange(move)) {
      // The tiles aren't known: the count alone ("-5").
      string_builder_add_int(move_string_builder, num_tiles_played);
      break;
    }
    for (int i = 0; i < num_tiles_played; i++) {
      string_builder_add_user_visible_letter(move_string_builder, ld,
                                             move_get_tile(move, i));
    }
    break;
  case GAME_EVENT_TILE_PLACEMENT_MOVE:;
    if (board_is_dir_vertical(move_get_dir(move))) {
      string_builder_add_formatted_string(move_string_builder, "%c%d",
                                          move_get_col_start(move) + 'A',
                                          move_get_row_start(move) + 1);
    } else {
      string_builder_add_formatted_string(move_string_builder, "%d%c",
                                          move_get_row_start(move) + 1,
                                          move_get_col_start(move) + 'A');
    }
    string_builder_add_char(move_string_builder, ' ');
    const int tiles_length = move_get_tiles_length(move);
    for (int i = 0; i < tiles_length; i++) {
      MachineLetter letter = move_get_tile(move, i);
      if (letter == PLAYED_THROUGH_MARKER) {
        string_builder_add_char(move_string_builder, ASCII_PLAYED_THROUGH);
      } else {
        string_builder_add_user_visible_letter(move_string_builder, ld, letter);
      }
    }
    string_builder_add_if_only_blanks(move_string_builder, move, ld);
    break;
  default:
    log_fatal("encountered unexpected move type while building move string: %d",
              move_type);
    break;
  }
  string_builder_add_formatted_string(move_string_builder, " +%d",
                                      equity_to_int(score));
}

void string_builder_add_move_leave(StringBuilder *sb, const Rack *rack,
                                   const Move *move,
                                   const LetterDistribution *ld) {
  Rack leave = *rack;
  if_only_swap_on_rack(move_get_if_only(move), &leave);
  const int move_tiles_length = move_get_tiles_length(move);
  for (int i = 0; i < move_tiles_length; i++) {
    if (move_get_tile(move, i) != PLAYED_THROUGH_MARKER) {
      move_take_tile_from_rack(move, i, &leave);
    }
  }
  string_builder_add_rack(sb, &leave, ld, false);
}

// Board can be null
bool move_matches_filters(const Move *move, int filter_row, int filter_col,
                          const MachineLetter *prefix_mls, int prefix_len,
                          bool exclude_tile_placement_moves,
                          const Board *board) {
  const game_event_t move_type = move_get_type(move);
  if (exclude_tile_placement_moves &&
      move_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return false;
  }
  const bool is_exchange = move_type == GAME_EVENT_EXCHANGE;
  if ((filter_row >= 0 &&
       (move_get_row_start(move) != filter_row || is_exchange)) ||
      (filter_col >= 0 &&
       (move_get_col_start(move) != filter_col || is_exchange))) {
    return false;
  }
  if (!board) {
    return true;
  }
  if (prefix_len > 0) {
    int prefix_idx = 0;
    bool is_vert = board_is_dir_vertical(move_get_dir(move));
    int row = move_get_row_start(move);
    int col = move_get_col_start(move);
    const int tiles_length = move_get_tiles_length(move);
    for (int i = 0; i < tiles_length && prefix_idx < prefix_len; i++) {
      MachineLetter tile = move_get_tile(move, i);
      if (tile == PLAYED_THROUGH_MARKER) {
        tile = board_get_letter(board, row, col);
      }
      if (get_unblanked_machine_letter(tile) !=
          get_unblanked_machine_letter(prefix_mls[prefix_idx])) {
        return false;
      }
      prefix_idx++;
      if (is_vert) {
        row++;
      } else {
        col++;
      }
    }
    if (prefix_idx < prefix_len) {
      return false;
    }
  }
  return true;
}

// Board can be null
void string_builder_add_move_list(
    StringBuilder *string_builder, const MoveList *move_list,
    const Board *board, const LetterDistribution *ld, int max_num_display_plays,
    int filter_row, int filter_col, const MachineLetter *prefix_mls,
    int prefix_len, bool exclude_tile_placement_moves, bool use_ucgi_format,
    bool show_leave_and_equity, const char *game_board_string) {
  const bool has_filter = filter_row >= 0 || filter_col >= 0 ||
                          prefix_len > 0 || exclude_tile_placement_moves;
  const int num_moves = move_list_get_count(move_list);

  int num_moves_to_display;
  if (has_filter) {
    num_moves_to_display = 0;
    for (int i = 0; i < num_moves; i++) {
      if (move_matches_filters(move_list_get_move(move_list, i), filter_row,
                               filter_col, prefix_mls, prefix_len,
                               exclude_tile_placement_moves, board)) {
        num_moves_to_display++;
      }
    }
  } else {
    num_moves_to_display = num_moves;
    if (num_moves_to_display > max_num_display_plays) {
      num_moves_to_display = max_num_display_plays;
    }
  }

  // Use +1 for the header
  int num_rows = num_moves_to_display;
  if (!use_ucgi_format) {
    num_rows += 1;
  }
  const int num_cols = show_leave_and_equity ? 5 : 3;
  StringGrid *string_grid = string_grid_create(num_rows, num_cols, 1);

  int curr_row = 0;
  int curr_col = 0;
  if (!use_ucgi_format) {
    string_grid_set_cell(string_grid, curr_row, curr_col++,
                         string_duplicate(""));
    string_grid_set_cell(string_grid, curr_row, curr_col++,
                         string_duplicate("Move"));
    if (show_leave_and_equity) {
      string_grid_set_cell(string_grid, curr_row, curr_col++,
                           string_duplicate("Lv"));
    }
    string_grid_set_cell(string_grid, curr_row, curr_col++,
                         string_duplicate("Sc"));
    if (show_leave_and_equity) {
      string_grid_set_cell(string_grid, curr_row, curr_col++,
                           string_duplicate("StEq"));
    }
    curr_row++;
  }

  StringBuilder *tmp_sb = string_builder_create();
  const Rack *rack = move_list_get_rack(move_list);
  const uint16_t rack_dist_size = rack_get_dist_size(rack);
  int display_count = 0;
  for (int i = 0; i < num_moves && display_count < num_moves_to_display; i++) {
    const Move *move = move_list_get_move(move_list, i);
    if (has_filter && !move_matches_filters(
                          move, filter_row, filter_col, prefix_mls, prefix_len,
                          exclude_tile_placement_moves, board)) {
      continue;
    }
    display_count++;
    curr_col = 0;

    string_grid_set_cell(string_grid, curr_row, curr_col++,
                         get_formatted_string("%d: ", i + 1));

    if (board) {
      string_builder_add_move(tmp_sb, board, move, ld, false);
    } else {
      string_builder_add_move_description(tmp_sb, move, ld);
    }
    string_grid_set_cell(string_grid, curr_row, curr_col++,
                         string_builder_dump(tmp_sb, NULL));
    string_builder_clear(tmp_sb);

    // The rack from which the move is made should always
    // be set, but in case it isn't, skip leave display
    if (show_leave_and_equity) {
      if (rack_dist_size > 0) {
        string_builder_add_move_leave(tmp_sb, rack, move, ld);
        string_grid_set_cell(string_grid, curr_row, curr_col,
                             string_builder_dump(tmp_sb, NULL));
        string_builder_clear(tmp_sb);
      }
      curr_col++;
    }

    string_grid_set_cell(
        string_grid, curr_row, curr_col++,
        get_formatted_string("%d", equity_to_int(move_get_score(move))));

    if (show_leave_and_equity) {
      double move_equity;
      if (move_get_type(move) == GAME_EVENT_PASS) {
        move_equity = EQUITY_PASS_DISPLAY_DOUBLE;
      } else {
        move_equity = equity_to_double(move_get_equity(move));
      }
      string_grid_set_cell(string_grid, curr_row, curr_col++,
                           get_formatted_string("%.2f", move_equity));
    }

    curr_row++;
  }
  if (game_board_string) {
    StringBuilder *temp_sb = string_builder_create();
    string_builder_add_string_grid(temp_sb, string_grid, false);
    string_builder_add_formatted_string(temp_sb, "\nShowing %d of %d plays\n",
                                        num_moves_to_display, num_moves);
    char *moves_str = string_builder_dump_and_destroy(temp_sb, NULL);
    string_builder_add_with_board_interleave(string_builder, moves_str,
                                             game_board_string);
    free(moves_str);
  } else {
    string_builder_add_string_grid(string_builder, string_grid, false);
    string_builder_add_formatted_string(string_builder,
                                        "\nShowing %d of %d plays\n",
                                        num_moves_to_display, num_moves);
  }
  string_grid_destroy(string_grid);
  string_builder_destroy(tmp_sb);
}

char *move_list_get_string(const MoveList *move_list, const Board *board,
                           const LetterDistribution *ld,
                           int max_num_display_plays, int filter_row,
                           int filter_col, const MachineLetter *prefix_mls,
                           int prefix_len, bool exclude_tile_placement_moves,
                           bool use_ucgi_format, bool show_leave_and_equity,
                           const char *game_board_string) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_move_list(sb, move_list, board, ld, max_num_display_plays,
                               filter_row, filter_col, prefix_mls, prefix_len,
                               exclude_tile_placement_moves, use_ucgi_format,
                               show_leave_and_equity, game_board_string);
  char *move_list_string = string_builder_dump_and_destroy(sb, NULL);
  return move_list_string;
}