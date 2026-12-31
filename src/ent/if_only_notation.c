#include "if_only_notation.h"

#include "../def/board_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "bag.h"
#include "board.h"
#include "game.h"
#include "if_only_board.h"
#include "if_only_move.h"
#include "if_only_play.h"
#include "letter_distribution.h"
#include "move.h"
#include "player.h"
#include "rack.h"
#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef MAGPIE_BIG

// The bytes that separate the fields of a move string.
static const char if_only_whitespace[] = " \t\n\v\f\r";

// Reads a square written as a position is: a column letter and a row number, in
// either order.
static bool parse_square(const char *text, size_t length, int *row, int *col) {
  if (length < 2) {
    return false;
  }
  const bool column_is_first = isalpha((unsigned char)text[0]) != 0;
  const unsigned char column = column_is_first
                                   ? (unsigned char)text[0]
                                   : (unsigned char)text[length - 1];
  const char *digits = column_is_first ? text + 1 : text;
  if (!isalpha(column)) {
    return false;
  }
  int row_number = 0;
  for (size_t digit_idx = 0; digit_idx < length - 1; digit_idx++) {
    if (!isdigit((unsigned char)digits[digit_idx]) || row_number > BOARD_DIM) {
      return false;
    }
    row_number = row_number * 10 + (digits[digit_idx] - '0');
  }
  *row = row_number - 1;
  *col = toupper(column) - 'A';
  return board_is_position_in_bounds(*row, *col);
}

Game *if_only_create_game_after_swap(const Game *game, int player_index,
                                     const char *move_string, bool needs_rack,
                                     IfOnlyMove *swap, const char **rest,
                                     ErrorStack *error_stack) {
  const char *square = move_string + 1;
  const size_t square_length = strcspn(square, if_only_whitespace);
  *rest = square + square_length;
  *rest += strspn(*rest, if_only_whitespace);
  if (!game_is_if_only(game)) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_NOT_ALLOWED,
        get_formatted_string("only If Only games have swaps: %s", move_string));
    return NULL;
  }
  int row = 0;
  int col = 0;
  if (!parse_square(square, square_length, &row, &col)) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
        get_formatted_string("the move does not start with a square of the "
                             "board to swap: %s",
                             move_string));
    return NULL;
  }
  if (**rest == '\0' || if_only_starts_with_swap(*rest)) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
        get_formatted_string("a turn is at most one swap and then a play, an "
                             "exchange or a pass: %s",
                             move_string));
    return NULL;
  }
  const Board *board = game_get_board(game);
  const MachineLetter tile = board_get_tile_under_fake_blank(board, row, col);
  if (tile == 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
        get_formatted_string("there is no fake blank on the square to swap: %s",
                             move_string));
    return NULL;
  }
  *swap = (IfOnlyMove){.swap_taken_tile = tile,
                       .swap_given_tile = get_unblanked_machine_letter(
                           board_get_letter(board, row, col)),
                       .swap_row = (uint8_t)row,
                       .swap_col = (uint8_t)col};
  const bool rack_has_tile =
      rack_get_letter(player_get_rack(game_get_player(game, player_index)),
                      swap->swap_given_tile) > 0;
  if (needs_rack && !rack_has_tile) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
        get_formatted_string("the rack does not have the tile that the fake "
                             "blank stands for: %s",
                             move_string));
    return NULL;
  }
  Game *game_after_swap = game_duplicate(game);
  if (!rack_has_tile) {
    rack_add_letter(
        player_get_rack(game_get_player(game_after_swap, player_index)),
        swap->swap_given_tile);
  }
  if_only_play_swap(*swap, game_after_swap, player_index,
                    /*update_cross_sets=*/true);
  return game_after_swap;
}

// Sets move's flip from the entries of the blanks it plays, which are at
// blank_indexes in its tiles.
static void set_flip(const LetterDistribution *ld, Move *move,
                     const int *blank_indexes, int num_blanks,
                     const char *blanks, Rack *tiles_played_rack,
                     ErrorStack *error_stack) {
  MachineLetter entries[BOARD_DIM];
  if (num_blanks == 0 ||
      ld_str_to_mls(ld, blanks, false, entries, BOARD_DIM) != num_blanks) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS,
        get_formatted_string("the play has %d blanks, and needs that many "
                             "tiles after its slash and not '%s'",
                             num_blanks, blanks));
    return;
  }
  IfOnlyMove if_only = move_get_if_only(move);
  for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
    const MachineLetter tile = entries[blank_idx];
    if (tile == BLANK_MACHINE_LETTER) {
      continue;
    }
    if (if_only_move_has_flip(if_only) || get_is_blanked(tile)) {
      error_stack_push(
          error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS,
          get_formatted_string("a play can have at most one tile upside down, "
                               "written in uppercase, and not '%s'",
                               blanks));
      return;
    }
    if_only.flipped_tile = tile;
    if_only.flipped_index = (uint8_t)blank_indexes[blank_idx];
    rack_take_letter(tiles_played_rack, BLANK_MACHINE_LETTER);
    rack_add_letter(tiles_played_rack, tile);
  }
  move_set_if_only(move, if_only);
}

const char *if_only_find_blanks(const char *tiles) {
  const char *slash = strchr(tiles, '/');
  return slash == NULL ? NULL : slash + 1;
}

void if_only_validate_blanks(const Game *game, Move *move, const char *blanks,
                             Rack *tiles_played_rack, ErrorStack *error_stack) {
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      !game_is_if_only(game)) {
    if (blanks != NULL) {
      error_stack_push(
          error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_NOT_ALLOWED,
          get_formatted_string("only the plays of If Only games have a slash "
                               "and then their blanks: %s",
                               blanks));
    }
    return;
  }
  move_set_if_only(move, (IfOnlyMove){.names_blanks = true});
  int blank_indexes[BOARD_DIM];
  int num_blanks = 0;
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    if (get_is_blanked(move_get_tile(move, tile_idx))) {
      blank_indexes[num_blanks++] = tile_idx;
    }
  }
  if (blanks != NULL) {
    set_flip(game_get_ld(game), move, blank_indexes, num_blanks, blanks,
             tiles_played_rack, error_stack);
  } else if (num_blanks > 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS,
        string_duplicate("a play with a blank needs a slash and, for each "
                         "blank, ? or the tile played upside down as it, such "
                         "as 8D RETAiNS/?"));
  }
}

// Reads the entries of the blanks on a CGP's board into tiles, with room for
// one on each square, and returns how many there are, or -1 with an error.
static int parse_cgp_blanks(const Game *game, const char *blanks,
                            MachineLetter *tiles, ErrorStack *error_stack) {
  const int num_entries = ld_str_to_mls(game_get_ld(game), blanks, false, tiles,
                                        (size_t)BOARD_DIM * BOARD_DIM);
  bool is_valid = num_entries > 0;
  for (int entry_idx = 0; entry_idx < num_entries; entry_idx++) {
    is_valid = is_valid && !get_is_blanked(tiles[entry_idx]);
  }
  if (!is_valid) {
    error_stack_push(
        error_stack, ERROR_STATUS_CGP_PARSE_IF_ONLY_BLANKS,
        get_formatted_string("the blanks after the cgp board's last slash are "
                             "not each ? or an uppercase tile: %s",
                             blanks));
    return -1;
  }
  return num_entries;
}

void if_only_trade_cgp_blanks(const Game *game, const char *blanks,
                              ErrorStack *error_stack) {
  MachineLetter tiles[BOARD_DIM * BOARD_DIM];
  const int num_entries = parse_cgp_blanks(game, blanks, tiles, error_stack);
  Bag *bag = game_get_bag(game);
  for (int entry_idx = 0; entry_idx < num_entries; entry_idx++) {
    if (tiles[entry_idx] == BLANK_MACHINE_LETTER) {
      continue;
    }
    if (!bag_draw_letter(bag, tiles[entry_idx], 0)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CGP_PARSE_BOARD_LETTERS_NOT_IN_BAG,
          get_formatted_string("cgp has more of a tile under its fake blanks "
                               "than is available in the distribution: %s",
                               blanks));
      return;
    }
    bag_add_letter(bag, BLANK_MACHINE_LETTER, 0);
  }
}

void if_only_place_cgp_blanks(const Game *game, const char *blanks,
                              ErrorStack *error_stack) {
  MachineLetter tiles[BOARD_DIM * BOARD_DIM];
  const int num_entries = parse_cgp_blanks(game, blanks, tiles, error_stack);
  Board *board = game_get_board(game);
  int num_blanks = 0;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (!get_is_blanked(board_get_letter(board, row, col))) {
        continue;
      }
      if (num_blanks < num_entries) {
        // A real blank's entry is 0, which marks no fake one.
        board_set_fake_blank(board, row, col, tiles[num_blanks]);
      }
      num_blanks++;
    }
  }
  if (num_blanks != num_entries) {
    error_stack_push(
        error_stack, ERROR_STATUS_CGP_PARSE_IF_ONLY_BLANKS,
        get_formatted_string("the cgp board has %d blanks, but %d after its "
                             "last slash: %s",
                             num_blanks, num_entries, blanks));
  }
}

#endif // MAGPIE_BIG
