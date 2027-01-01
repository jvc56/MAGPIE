#include "validated_move.h"

#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../def/validated_move_defs.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "bag.h"
#include "board.h"
#include "equity.h"
#include "game.h"
#include "if_only_move.h"
#include "if_only_notation.h"
#include "if_only_play.h"
#include "klv.h"
#include "kwg.h"
#include "letter_distribution.h"
#include "move.h"
#include "pat.h"
#include "pat_eval.h"
#include "peg_adjust.h"
#include "player.h"
#include "pool_shift.h"
#include "rack.h"
#include "static_eval.h"
#include "words.h"
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>

enum { MOVE_MAX_FIELDS = 2 };

typedef struct ValidatedMove {
  Move *move;
  FormedWords *formed_words;
  Rack *leave;
  Equity leave_value;
} ValidatedMove;

struct ValidatedMoves {
  ValidatedMove **moves;
  int number_of_moves;
};

int get_letter_coords(const char c) {
  if (isupper(c)) {
    return c - 'A';
  }
  return c - 'a';
}

// The game's bag also holds the tiles of a rack that is not known, so the
// opponent's missing tiles are counted in it. Mirror move generation: the
// exchange is allowed when the bag and the opponent's rack hold enough tiles
// for both players to have a full rack and leave RACK_SIZE in the real bag.
static bool is_exchange_allowed(const Bag *bag, const Rack *opponent_rack) {
  return bag_get_letters(bag) + rack_get_total_letters(opponent_rack) >=
         RACK_SIZE * 2;
}

void validate_coordinates(const Board *board, Move *move,
                          const char *coords_string, ErrorStack *error_stack) {
  int row_start = 0;
  int col_start = 0;
  size_t coords_string_length = string_length(coords_string);
  bool started_row_parse = false;
  bool started_col_parse = false;
  for (size_t i = 0; i < coords_string_length; i++) {
    char position_char = coords_string[i];
    if (isdigit(position_char)) {
      if (i == 0) {
        move_set_dir(move, BOARD_HORIZONTAL_DIRECTION);
        started_row_parse = true;
      } else if (isalpha(coords_string[i - 1])) {
        if (started_row_parse) {
          error_stack_push(
              error_stack,
              ERROR_STATUS_MOVE_VALIDATION_INVALID_TILE_PLACEMENT_POSITION,
              get_formatted_string("failed to parse move coordinates '%s'",
                                   coords_string));
          return;
        }
        started_row_parse = true;
      }
      // Build the 1-indexed row_start
      row_start = row_start * 10 + (position_char - '0');
    } else if (isalpha(position_char)) {
      if (i == 0) {
        move_set_dir(move, BOARD_VERTICAL_DIRECTION);
        started_col_parse = true;
      } else if (isdigit(coords_string[i - 1])) {
        if (started_col_parse) {
          error_stack_push(
              error_stack,
              ERROR_STATUS_MOVE_VALIDATION_INVALID_TILE_PLACEMENT_POSITION,
              get_formatted_string("failed to parse move coordinates: '%s'",
                                   coords_string));
          return;
        }
        started_col_parse = true;
      }
      col_start = get_letter_coords(position_char);
    } else {
      error_stack_push(
          error_stack,
          ERROR_STATUS_MOVE_VALIDATION_INVALID_TILE_PLACEMENT_POSITION,
          get_formatted_string("failed to parse move coordinates: '%s'",
                               coords_string));
      return;
    }
  }
  // Convert the 1-index row start into 0-indexed row start
  row_start--;

  if (col_start < 0 || col_start >= BOARD_DIM || row_start < 0 ||
      row_start >= BOARD_DIM || !started_row_parse || !started_col_parse) {
    error_stack_push(
        error_stack,
        ERROR_STATUS_MOVE_VALIDATION_INVALID_TILE_PLACEMENT_POSITION,
        get_formatted_string("failed to parse move coordinates: '%s'",
                             coords_string));
    return;
  }

  if ((board_is_dir_vertical(move_get_dir(move)) && row_start > 0 &&
       !board_is_empty_or_bricked(board, row_start - 1, col_start)) ||
      (!board_is_dir_vertical(move_get_dir(move)) && col_start > 0 &&
       !board_is_empty_or_bricked(board, row_start, col_start - 1))) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_INVALID_START_COORDS,
        get_formatted_string(
            "move coordinates are not at the start of the play: %s",
            coords_string));
    return;
  }

  move_set_row_start(move, row_start);
  move_set_col_start(move, col_start);
}

bool play_connects(const Board *board, int row, int col) {
  return !board_are_all_adjacent_squares_empty(board, row, col) ||
         (board_get_tiles_played(board) == 0 &&
          (board_get_anchor(board, row, col, BOARD_HORIZONTAL_DIRECTION) ||
           board_get_anchor(board, row, col, BOARD_VERTICAL_DIRECTION)));
}

void validate_tiles_played_with_mls(const Board *board,
                                    const MachineLetter *machine_letters,
                                    int number_of_machine_letters, Move *move,
                                    Rack *tiles_played_rack,
                                    bool allow_playthrough,
                                    ErrorStack *error_stack) {
  // Set all the tiles and later overwrite them with
  // playthrough markers if it was a tile placement move.
  // For exchanges, PLAYED_THROUGH_MARKER never appears, but
  // BLANK_MACHINE_LETTER == PLAYED_THROUGH_MARKER == 0, so we must not skip
  // ml == 0 in the exchange case. Also unblank any blanked letter (e.g.
  // lowercase 'u') to its uppercase counterpart, since only '?' may denote the
  // blank tile in an exchange (matching the rack_set_to_string_unblanked
  // convention used by impl_set_rack).
  const bool is_exchange = move_get_type(move) == GAME_EVENT_EXCHANGE;
  for (int i = 0; i < number_of_machine_letters; i++) {
    MachineLetter ml = machine_letters[i];
    if (is_exchange && get_is_blanked(ml)) {
      ml = get_unblanked_machine_letter(ml);
    }
    move_set_tile(move, ml, i);
    if (is_exchange || ml != PLAYED_THROUGH_MARKER) {
      if (get_is_blanked(ml)) {
        rack_add_letter(tiles_played_rack, BLANK_MACHINE_LETTER);
      } else {
        rack_add_letter(tiles_played_rack, ml);
      }
    }
  }
  move_set_tiles_length(move, number_of_machine_letters);

  if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    move_set_tiles_played(move, number_of_machine_letters);
  } else { // This is guarantted to be a tiles played event type
    // Calculate tiles played
    int tiles_played = 0;
    int current_row = move_get_row_start(move);
    int current_col = move_get_col_start(move);
    int move_dir = move_get_dir(move);
    bool connected = false;
    for (int i = 0; i < number_of_machine_letters; i++) {
      if (!board_is_position_in_bounds(current_row, current_col)) {
        error_stack_push(
            error_stack,
            ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OUT_OF_BOUNDS,
            string_duplicate("move is out of bounds"));
        return;
      }
      if (board_get_is_brick(board, current_row, current_col)) {
        error_stack_push(
            error_stack, ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OVER_BRICK,
            string_duplicate("move is played over a bricked square"));
        return;
      }
      MachineLetter board_letter =
          board_get_letter(board, current_row, current_col);
      MachineLetter ml = machine_letters[i];
      if (board_letter == ALPHABET_EMPTY_SQUARE_MARKER) {
        move_set_tile(move, ml, i);
        tiles_played++;
        if (!connected && play_connects(board, current_row, current_col)) {
          connected = true;
        }
      } else if (board_letter == ml ||
                 (allow_playthrough && ml == PLAYED_THROUGH_MARKER)) {
        move_set_tile(move, PLAYED_THROUGH_MARKER, i);
        if (ml != PLAYED_THROUGH_MARKER) {
          if (get_is_blanked(board_letter)) {
            rack_take_letter(tiles_played_rack, BLANK_MACHINE_LETTER);
          } else {
            rack_take_letter(tiles_played_rack, board_letter);
          }
        }
      } else {
        error_stack_push(
            error_stack,
            ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_BOARD_MISMATCH,
            string_duplicate("move tiles do not match existing board tiles"));
        return;
      }
      current_row += move_dir;
      current_col += 1 - move_dir;
    }
    if (board_is_position_in_bounds(current_row, current_col) &&
        !board_is_empty_or_bricked(board, current_row, current_col)) {
      error_stack_push(
          error_stack, ERROR_STATUS_MOVE_VALIDATION_INCOMPLETE_TILE_PLACEMENT,
          get_formatted_string("tile placement move is missing connected tiles "
                               "at the end of the play"));
      return;
    }
    if (!connected) {
      error_stack_push(
          error_stack, ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_DISCONNECTED,
          string_duplicate("move tiles are not connected to existing board "
                           "tiles or do not occupy the start square"));
      return;
    }
    if (tiles_played > (RACK_SIZE)) {
      error_stack_push(
          error_stack, ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OVERFLOW,
          get_formatted_string(
              "more tiles played (%d) than can fit in the rack (%d)",
              tiles_played, RACK_SIZE));
      return;
    }
    move_set_tiles_played(move, tiles_played);
  }
}

// Sets the tiles_played_rack
void validate_tiles_played(const LetterDistribution *ld, const Board *board,
                           Move *move, const char *tiles_played,
                           Rack *tiles_played_rack, bool allow_playthrough,
                           ErrorStack *error_stack) {
  size_t machine_letters_size = string_length(tiles_played) + 1;
  MachineLetter *machine_letters =
      malloc_or_die(sizeof(MachineLetter) * machine_letters_size);
  int number_of_machine_letters =
      ld_str_to_mls(ld, tiles_played, allow_playthrough, machine_letters,
                    machine_letters_size);
  if (number_of_machine_letters < 1) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_INVALID_TILES_PLAYED,
        get_formatted_string("failed to parse played tiles: %s", tiles_played));
  } else if (number_of_machine_letters > BOARD_DIM) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OUT_OF_BOUNDS,
        get_formatted_string(
            "played more tiles (%d) than can fit on the board (%d)",
            number_of_machine_letters, BOARD_DIM));
  } else {
    validate_tiles_played_with_mls(
        board, machine_letters, number_of_machine_letters, move,
        tiles_played_rack, allow_playthrough, error_stack);
  }
  free(machine_letters);
}

// Validates the move up to the tiles it takes from the rack, which it sets
// tiles_played_rack to, without checking that the rack holds them. Returns
// the tiles field of the move string, or NULL for a pass or an error.
static const char *
validate_split_move_tiles(const StringSplitter *split_move, const Game *game,
                          ValidatedMove *vm, int player_index,
                          Rack *tiles_played_rack, bool allow_playthrough,
                          ErrorStack *error_stack) {
  // This function handles the following space-delimited move string types:
  //
  // Tile placement (horizontal): 8H HADJI
  // Tile placement (vertical):   H8 HADJI
  // Exchange:                     ex ABC
  // Pass:                         pass

  const LetterDistribution *ld = game_get_ld(game);
  const Board *board = game_get_board(game);
  const Bag *bag = game_get_bag(game);
  int number_of_fields = string_splitter_get_number_of_items(split_move);

  if (number_of_fields > MOVE_MAX_FIELDS) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_EXCESS_FIELDS,
        get_formatted_string("move has %d fields but expected a maximum of %d",
                             number_of_fields, MOVE_MAX_FIELDS));
    return NULL;
  }

  // Validate move position
  const char *move_type_or_coords = string_splitter_get_item(split_move, 0);

  if (is_string_empty_or_whitespace(move_type_or_coords)) {
    error_stack_push(error_stack,
                     ERROR_STATUS_MOVE_VALIDATION_EMPTY_MOVE_TYPE_OR_POSITION,
                     string_duplicate("missing move type or position"));
    return NULL;
  }

  if (strings_iequal(move_type_or_coords, UCGI_PASS_MOVE)) {
    move_set_as_pass(vm->move);
  } else if (strings_iequal(move_type_or_coords, UCGI_EXCHANGE_MOVE)) {
    const Rack *opponent_rack =
        player_get_rack(game_get_player(game, 1 - player_index));
    if (!is_exchange_allowed(bag, opponent_rack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_MOVE_VALIDATION_EXCHANGE_INSUFFICIENT_TILES,
          get_formatted_string(
              "cannot exchange with fewer than %d tiles in the bag",
              RACK_SIZE));
      return NULL;
    }
    // Equity is set later. row_start/col_start/dir are meaningless for an
    // exchange, but move_create leaves them as uninitialized malloc'd
    // memory, and compare_moves_without_equity compares them; zero them so
    // two independently-parsed exchange moves of the same tiles compare
    // equal instead of matching on leftover garbage.
    move_set_type(vm->move, GAME_EVENT_EXCHANGE);
    move_set_score(vm->move, 0);
    move_set_row_start(vm->move, 0);
    move_set_col_start(vm->move, 0);
    move_set_dir(vm->move, 0);
  } else {
    // Score and equity are set later for tile placement moves
    move_set_type(vm->move, GAME_EVENT_TILE_PLACEMENT_MOVE);
    validate_coordinates(board, vm->move, move_type_or_coords, error_stack);
  }

  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  game_event_t move_type = move_get_type(vm->move);

  if (number_of_fields == 1) {
    if (move_type != GAME_EVENT_PASS) {
      error_stack_push(error_stack, ERROR_STATUS_MOVE_VALIDATION_MISSING_FIELDS,
                       string_duplicate("move is missing required fields"));
    }
    return NULL;
  }

  // number_of_fields == 2
  if (move_type == GAME_EVENT_PASS) {
    error_stack_push(error_stack,
                     ERROR_STATUS_MOVE_VALIDATION_EXCESS_PASS_FIELDS,
                     string_duplicate("pass move contains too many fields"));
    return NULL;
  }

  // Validate tiles played or tiles exchanged
  const char *tiles = string_splitter_get_item(split_move, 1);

  if (is_string_empty_or_whitespace(tiles)) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_EMPTY_TILES_PLAYED,
        string_duplicate("move is missing tiles played or tiles exchanged"));
    return NULL;
  }

  if (is_all_digits_or_empty(tiles)) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_NONEXCHANGE_NUMERIC_TILES,
        get_formatted_string("got a numeric value for move tiles: %s", tiles));
    return NULL;
  }

  const char *blanks = if_only_find_blanks(tiles);
  char *placed_tiles = blanks == NULL
                           ? NULL
                           : get_substring(tiles, 0, (int)(blanks - tiles) - 1);
  validate_tiles_played(ld, board, vm->move,
                        placed_tiles == NULL ? tiles : placed_tiles,
                        tiles_played_rack, allow_playthrough, error_stack);
  free(placed_tiles);
  if_only_validate_blanks(game, vm->move, blanks, tiles_played_rack,
                          error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  return tiles;
}

void validate_split_move(const StringSplitter *split_move, const Game *game,
                         ValidatedMove *vm, int player_index,
                         Rack *tiles_played_rack, bool allow_playthrough,
                         ErrorStack *error_stack) {
  const char *tiles = validate_split_move_tiles(split_move, game, vm,
                                                player_index, tiles_played_rack,
                                                allow_playthrough, error_stack);
  if (!tiles) {
    return;
  }

  // Use the current player's rack to validate tiles and compute leave
  const Rack *player_rack =
      player_get_rack(game_get_player(game, player_index));
  vm->leave = rack_duplicate(player_rack);

  if (!rack_subtract(vm->leave, tiles_played_rack)) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK,
        get_formatted_string("tiles played '%s' are not on the rack", tiles));
  } else {
    vm->leave_value = klv_get_leave_value(
        player_get_klv(game_get_player(game, player_index)), vm->leave);
  }
}

// Loads pat_eval_ctx for the moves of player_index in game as the move
// generator values them, or disables it when the player has no weights or
// the board state cannot support the scans. As in the move generator, PAT
// reads the real bag: while it has tiles the opponent's rack is full, whether
// or not the game knows its tiles.
void pat_eval_context_load_for_mover(PATEvalContext *pat_eval_ctx,
                                     const Game *game, int player_index) {
  pat_eval_context_disable(pat_eval_ctx);
  const Player *player = game_get_player(game, player_index);
  const Board *board = game_get_board(game);
  const int real_bag_size = game_get_real_bag_size(game);
  const PATWeights *pat = player_get_pat(player);
  if (!pat || player_get_pat_disabled(player) || real_bag_size <= 0 ||
      board_get_transposed(board) || !board_get_cross_sets_valid(board)) {
    return;
  }
  const Player *opponent = game_get_player(game, 1 - player_index);
  pat_eval_context_load(
      pat_eval_ctx, pat,
      board_get_readonly_lanes(
          board, board_get_cross_set_index(
                     game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG),
                     player_index)),
      game_get_ld(game), player_get_rack(player),
      PAT_CLASS_MASK_ALL & ~player_get_pat_disabled_classes_mask(player),
      RACK_SIZE);
  pat_eval_context_set_kwg(pat_eval_ctx, player_get_kwg(player),
                           game_get_variant(game));
  pat_eval_context_set_utility(
      pat_eval_ctx,
      equity_to_int(player_get_score(player) - player_get_score(opponent)),
      real_bag_size);
}

void validate_move(ValidatedMove *vm, const Game *game, int player_index,
                   const char *move_string, bool allow_playthrough,
                   ErrorStack *error_stack) {
  StringSplitter *split_move = split_string_by_whitespace(move_string, true);
  Rack *tiles_played_rack = rack_create(ld_get_size(game_get_ld(game)));
  validate_split_move(split_move, game, vm, player_index, tiles_played_rack,
                      allow_playthrough, error_stack);
  string_splitter_destroy(split_move);
  rack_destroy(tiles_played_rack);
}

// validated_moves_get_rack_tiles for a move that starts with an If Only swap,
// of a rack from before it.
static bool get_rack_tiles_before_swap(const Game *game, int player_index,
                                       const char *move_string,
                                       Rack *tiles_played_rack) {
  ErrorStack *error_stack = error_stack_create();
  IfOnlyMove swap;
  const char *rest = NULL;
  Game *game_after_swap = if_only_create_game_after_swap(
      game, player_index, move_string, /*needs_rack=*/false, &swap, &rest,
      error_stack);
  error_stack_destroy(error_stack);
  const bool success =
      game_after_swap != NULL &&
      validated_moves_get_rack_tiles(game_after_swap, player_index, rest,
                                     tiles_played_rack);
  if (success) {
    if_only_tiles_before_swap(swap, tiles_played_rack);
  }
  game_destroy(game_after_swap);
  return success;
}

bool validated_moves_get_rack_tiles(const Game *game, int player_index,
                                    const char *move_string,
                                    Rack *tiles_played_rack) {
  rack_set_dist_size_and_reset(tiles_played_rack,
                               ld_get_size(game_get_ld(game)));
  if (player_index != 0 && player_index != 1) {
    return false;
  }
  if (if_only_starts_with_swap(move_string)) {
    return get_rack_tiles_before_swap(game, player_index, move_string,
                                      tiles_played_rack);
  }
  ValidatedMove vm = {
      .move = move_create(), .formed_words = NULL, .leave = NULL};
  StringSplitter *split_move = split_string_by_whitespace(move_string, true);
  ErrorStack *error_stack = error_stack_create();
  validate_split_move_tiles(split_move, game, &vm, player_index,
                            tiles_played_rack, true, error_stack);
  const bool success = error_stack_is_empty(error_stack);
  if (!success) {
    rack_reset(tiles_played_rack);
  }
  error_stack_destroy(error_stack);
  string_splitter_destroy(split_move);
  move_destroy(vm.move);
  return success;
}

void validated_move_load(ValidatedMove *vm, const Game *game, int player_index,
                         const char *move_string, bool allow_phonies,
                         bool allow_playthrough, ErrorStack *error_stack) {

  if (is_string_empty_or_whitespace(move_string)) {
    error_stack_push(error_stack, ERROR_STATUS_MOVE_VALIDATION_EMPTY_MOVE,
                     string_duplicate("expected move to be nonempty"));
    return;
  }
  if (player_index != 0 && player_index != 1) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_INVALID_PLAYER_INDEX,
        get_formatted_string("invalid player index: %d", player_index + 1));
    return;
  }

  validate_move(vm, game, player_index, move_string, allow_playthrough,
                error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  game_event_t move_type = move_get_type(vm->move);
  const LetterDistribution *ld = game_get_ld(game);
  const Player *player = game_get_player(game, player_index);
  const KLV *klv = player_get_klv(player);
  Board *board = game_get_board(game);
  Equity score = 0;

  if (move_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    const KWG *kwg = player_get_kwg(player);
    score = static_eval_get_move_score(
        game_get_ld(game), vm->move, board, game_get_bingo_bonus(game),
        board_get_cross_set_index(
            game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG),
            player_index));

    move_set_score(vm->move, score);

    if (!allow_phonies && move_is_short_flip(vm->move)) {
      error_stack_push(
          error_stack, ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_SCORE_TOO_LOW,
          get_formatted_string("a play with a tile upside down must score at "
                               "least %d: %s",
                               IF_ONLY_MIN_FLIP_SCORE, move_string));
      return;
    }

    vm->formed_words = formed_words_create(board, vm->move);

    formed_words_populate_player_validities(player, kwg, vm->formed_words,
                                            game_get_variant(game));

    if (!allow_phonies) {
      for (int i = 0; i < formed_words_get_num_words(vm->formed_words); i++) {
        if (!formed_words_get_word_valid(vm->formed_words, i)) {
          error_stack_push(
              error_stack, ERROR_STATUS_MOVE_VALIDATION_PHONY_WORD_FORMED,
              get_formatted_string("expected valid play but detected at least "
                                   "one phony for play: %s",
                                   move_string));
          return;
        }
      }
    }
  }

  if (move_type != GAME_EVENT_PASS) {
    if (player_get_move_sort_type(player) == MOVE_SORT_EQUITY) {
      // The PAT context on the stack, so that validated moves get the same
      // equity as movegen-recorded moves.
      const int real_bag_size = game_get_real_bag_size(game);
      PATEvalContext pat_eval_ctx;
      pat_eval_context_load_for_mover(&pat_eval_ctx, game, player_index);
      // The leave's value with its pool shift, as the move generator's is.
      const Rack *opponent_rack =
          player_get_rack(game_get_player(game, 1 - player_index));
      Equity leave_value = 0;
      if (vm->leave && !rack_is_empty(vm->leave)) {
        leave_value = klv_get_leave_value(klv, vm->leave);
      }
      if (vm->leave) {
        leave_value += pool_shift_get_leave_shift(
            player_get_pool_shift_table(player), klv,
            player_get_pool_shift_weight(player), ld, game_get_bag(game),
            opponent_rack, vm->leave,
            rack_get_total_letters(player_get_rack(player)), real_bag_size);
      }
      move_set_equity(
          vm->move,
          static_eval_get_move_equity_with_leave_value(
              ld, vm->move, vm->leave, opponent_rack,
              board_get_opening_move_word_penalties(board),
              board_get_opening_move_letter_penalties(board),
              pat_eval_context_get_active_classes(&pat_eval_ctx), &pat_eval_ctx,
              board_get_tiles_played(board),
              bag_get_letters(game_get_bag(game)), leave_value,
              move_get_type(vm->move) == GAME_EVENT_TILE_PLACEMENT_MOVE
                  ? peg_adjust_get_placement_value(
                        player_get_peg_adjust(player), real_bag_size,
                        move_get_tiles_played(vm->move))
                  : 0));
    } else {
      move_set_equity(vm->move, score);
    }
  } else {
    move_set_equity(vm->move, EQUITY_PASS_VALUE);
  }
}

// validated_move_load for a move that starts with an If Only swap. The rest of
// it is loaded on a copy of the game with the swap made, so that its score and
// leave are the ones from after it.
static void validated_move_load_with_swap(ValidatedMove *vm, const Game *game,
                                          int player_index,
                                          const char *move_string,
                                          bool allow_phonies,
                                          bool allow_playthrough,
                                          ErrorStack *error_stack) {
  IfOnlyMove swap;
  const char *rest = NULL;
  Game *game_after_swap = if_only_create_game_after_swap(
      game, player_index, move_string, /*needs_rack=*/true, &swap, &rest,
      error_stack);
  if (game_after_swap == NULL) {
    return;
  }
  validated_move_load(vm, game_after_swap, player_index, rest, allow_phonies,
                      allow_playthrough, error_stack);
  game_destroy(game_after_swap);
  if (error_stack_is_empty(error_stack)) {
    move_set_if_only(vm->move,
                     if_only_move_with_swap(move_get_if_only(vm->move), swap));
  }
}

ValidatedMove *validated_move_create(const Game *game, int player_index,
                                     const char *move_string,
                                     bool allow_phonies, bool allow_playthrough,
                                     ErrorStack *error_stack) {
  ValidatedMove *vm = malloc_or_die(sizeof(ValidatedMove));
  vm->formed_words = NULL;
  vm->leave = NULL;
  vm->leave_value = 0;
  vm->move = move_create();

  char *trimmed_move_string = string_duplicate(move_string);
  trim_whitespace(trimmed_move_string);

  if (if_only_starts_with_swap(trimmed_move_string) &&
      (player_index == 0 || player_index == 1)) {
    validated_move_load_with_swap(vm, game, player_index, trimmed_move_string,
                                  allow_phonies, allow_playthrough,
                                  error_stack);
  } else {
    validated_move_load(vm, game, player_index, trimmed_move_string,
                        allow_phonies, allow_playthrough, error_stack);
  }

  free(trimmed_move_string);
  return vm;
}

ValidatedMove *validated_move_duplicate(const ValidatedMove *vm_orig) {
  ValidatedMove *vm_dupe = malloc_or_die(sizeof(ValidatedMove));
  if (vm_orig->formed_words) {
    vm_dupe->formed_words = formed_words_duplicate(vm_orig->formed_words);
  } else {
    vm_dupe->formed_words = NULL;
  }
  if (vm_orig->leave) {
    vm_dupe->leave = rack_duplicate(vm_orig->leave);
  } else {
    vm_dupe->leave = NULL;
  }
  if (vm_orig->move) {
    vm_dupe->move = move_create();
    move_copy(vm_dupe->move, vm_orig->move);
  } else {
    vm_dupe->move = NULL;
  }
  vm_dupe->leave_value = vm_orig->leave_value;
  return vm_dupe;
}

void validated_move_destroy(ValidatedMove *vm) {
  if (!vm) {
    return;
  }
  move_destroy(vm->move);
  formed_words_destroy(vm->formed_words);
  rack_destroy(vm->leave);
  free(vm);
}

ValidatedMoves *validated_moves_create(const Game *game, int player_index,
                                       const char *moves_string,
                                       bool allow_phonies,
                                       bool allow_playthrough,
                                       ErrorStack *error_stack) {
  ValidatedMoves *vms = malloc_or_die(sizeof(ValidatedMoves));
  vms->moves = NULL;
  vms->number_of_moves = 0;

  if (is_string_empty_or_whitespace(moves_string)) {
    error_stack_push(error_stack, ERROR_STATUS_MOVE_VALIDATION_EMPTY_MOVE,
                     string_duplicate("expected move to be nonempty"));
  } else {
    StringSplitter *split_moves = split_string(moves_string, ',', true);
    vms->number_of_moves = string_splitter_get_number_of_items(split_moves);

    vms->moves = (ValidatedMove **)malloc_or_die(sizeof(ValidatedMove *) *
                                                 vms->number_of_moves);

    for (int i = 0; i < vms->number_of_moves; i++) {
      vms->moves[i] = validated_move_create(
          game, player_index, string_splitter_get_item(split_moves, i),
          allow_phonies, allow_playthrough, error_stack);
    }

    string_splitter_destroy(split_moves);
  }

  return vms;
}

int validated_moves_get_unknown_exchange_count(const char *move_string) {
  StringSplitter *split_move = split_string_by_whitespace(move_string, true);
  int num_tiles_exchanged = 0;
  // An If Only swap can come first.
  const int exchange_idx = if_only_starts_with_swap(move_string) ? 1 : 0;
  if (string_splitter_get_number_of_items(split_move) == exchange_idx + 2 &&
      strings_iequal(string_splitter_get_item(split_move, exchange_idx),
                     UCGI_EXCHANGE_MOVE)) {
    const char *count_string =
        string_splitter_get_item(split_move, exchange_idx + 1);
    // A count of more than two digits is not a rack's, and is left to
    // validation to refuse along with any other numeric tiles.
    if (count_string[0] != '\0' && string_length(count_string) <= 2 &&
        is_all_digits_or_empty(count_string)) {
      for (const char *digit = count_string; *digit != '\0'; digit++) {
        num_tiles_exchanged = num_tiles_exchanged * 10 + (*digit - '0');
      }
    }
  }
  string_splitter_destroy(split_move);
  return num_tiles_exchanged;
}

ValidatedMoves *validated_moves_create_unknown_exchange(
    const Game *game, int num_tiles_exchanged, ErrorStack *error_stack) {
  ValidatedMoves *vms = malloc_or_die(sizeof(ValidatedMoves));
  vms->number_of_moves = 1;
  vms->moves = (ValidatedMove **)malloc_or_die(sizeof(ValidatedMove *));
  ValidatedMove *vm = malloc_or_die(sizeof(ValidatedMove));
  vm->formed_words = NULL;
  vm->leave = NULL;
  vm->leave_value = 0;
  vm->move = move_create();
  move_set_as_unknown_exchange(vm->move, num_tiles_exchanged);
  vms->moves[0] = vm;
  if (num_tiles_exchanged < 1 || num_tiles_exchanged > RACK_SIZE) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_UNKNOWN_EXCHANGE_COUNT,
        get_formatted_string("cannot exchange %d tiles, which is not from 1 "
                             "to the rack size of %d",
                             num_tiles_exchanged, RACK_SIZE));
    return vms;
  }
  // The racks' tiles that the game does not know are in the bag, so this
  // counts every tile off the board. As for any exchange, the real bag must
  // hold RACK_SIZE tiles once both racks are full.
  const int tiles_off_board =
      bag_get_letters(game_get_bag(game)) +
      rack_get_total_letters(player_get_rack(game_get_player(game, 0))) +
      rack_get_total_letters(player_get_rack(game_get_player(game, 1)));
  if (tiles_off_board < RACK_SIZE * 3) {
    error_stack_push(
        error_stack, ERROR_STATUS_MOVE_VALIDATION_EXCHANGE_INSUFFICIENT_TILES,
        get_formatted_string(
            "cannot exchange with fewer than %d tiles in the bag", RACK_SIZE));
  }
  return vms;
}

ValidatedMoves *validated_moves_create_unknown_exchange_after_swap(
    const Game *game, int player_index, const char *move_string,
    int num_tiles_exchanged, ErrorStack *error_stack) {
  ValidatedMoves *vms = validated_moves_create_unknown_exchange(
      game, num_tiles_exchanged, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return vms;
  }
  IfOnlyMove swap;
  const char *rest = NULL;
  Game *game_after_swap = if_only_create_game_after_swap(
      game, player_index, move_string, /*needs_rack=*/true, &swap, &rest,
      error_stack);
  if (game_after_swap != NULL) {
    Move *move = vms->moves[0]->move;
    move_set_if_only(move,
                     if_only_move_with_swap(move_get_if_only(move), swap));
    game_destroy(game_after_swap);
  }
  return vms;
}

ValidatedMoves *validated_moves_duplicate(const ValidatedMoves *vms_orig) {
  if (!vms_orig) {
    return NULL;
  }
  ValidatedMoves *vms_dupe = malloc_or_die(sizeof(ValidatedMoves));
  vms_dupe->moves = (ValidatedMove **)malloc_or_die(sizeof(ValidatedMove *) *
                                                    vms_orig->number_of_moves);
  vms_dupe->number_of_moves = vms_orig->number_of_moves;
  for (int i = 0; i < vms_orig->number_of_moves; i++) {
    vms_dupe->moves[i] = validated_move_duplicate(vms_orig->moves[i]);
  }
  return vms_dupe;
}

void validated_moves_destroy(ValidatedMoves *vms) {
  if (!vms) {
    return;
  }
  for (int i = 0; i < vms->number_of_moves; i++) {
    validated_move_destroy(vms->moves[i]);
  }
  free(vms->moves);
  free(vms);
}

int validated_moves_get_number_of_moves(const ValidatedMoves *vms) {
  return vms->number_of_moves;
}

const Move *validated_moves_get_move(const ValidatedMoves *vms, int i) {
  return vms->moves[i]->move;
}

const FormedWords *validated_moves_get_formed_words(const ValidatedMoves *vms,
                                                    int i) {
  return vms->moves[i]->formed_words;
}

void validated_moves_sort_exchange_tiles(ValidatedMoves *vms) {
  for (int i = 0; i < vms->number_of_moves; i++) {
    move_sort_exchange_tiles(vms->moves[i]->move);
  }
}

int validated_moves_add_to_sorted_move_list(const ValidatedMoves *vms,
                                            MoveList *ml, bool *new_moves) {
  Move **moves_to_add =
      (Move **)malloc_or_die(sizeof(Move *) * vms->number_of_moves);
  int number_of_moves_to_add = 0;
  for (int i = 0; i < vms->number_of_moves; i++) {
    const Move *move = vms->moves[i]->move;
    // A move given twice is added once: a sorted list refuses duplicates.
    bool is_new = !move_list_move_exists(ml, move);
    for (int added_idx = 0; is_new && added_idx < number_of_moves_to_add;
         added_idx++) {
      is_new = compare_moves_without_equity(moves_to_add[added_idx], move,
                                            true) != -1;
    }
    if (new_moves != NULL) {
      new_moves[i] = is_new;
    }
    if (is_new) {
      moves_to_add[number_of_moves_to_add++] = vms->moves[i]->move;
    }
  }

  int current_capacity = move_list_get_capacity(ml);
  int current_number_of_moves = move_list_get_count(ml);
  int new_capacity = current_number_of_moves + number_of_moves_to_add;
  if (new_capacity > current_capacity) {
    move_list_resize(ml, new_capacity);
  }

  for (int j = 0; j < number_of_moves_to_add; j++) {
    move_list_add_move_to_sorted_list(ml, moves_to_add[j]);
  }

  free(moves_to_add);
  return number_of_moves_to_add;
}

void validated_moves_set_rack_to_played_letters(const ValidatedMoves *vms,
                                                int i, Rack *rack_to_set) {
  if (i < 0 || i >= vms->number_of_moves) {
    log_fatal("attempted to get out of bounds move when setting rack to played "
              "tiles, have %d moves but tried to get move %d",
              vms->number_of_moves, i);
  }
  const Move *move = validated_moves_get_move(vms, i);
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    log_fatal("attempted to get set the rack to played tiles for a non-tile "
              "placement move");
  }
  rack_reset(rack_to_set);
  const int tiles_length = move_get_tiles_length(move);
  for (int j = 0; j < tiles_length; j++) {
    if (move_get_tile(move, j) != PLAYED_THROUGH_MARKER) {
      move_add_tile_to_rack(move, j, rack_to_set);
    }
  }
}

// Returns true if the specified validated move contains
// a phony for the main word and any of the formed words, or an If Only flip
// that scores too little.
bool validated_moves_is_phony(const ValidatedMoves *vms, int vm_index) {
  const Move *move = validated_moves_get_move(vms, vm_index);
  game_event_t move_type = move_get_type(move);
  if (move_type != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return false;
  }
  if (move_is_short_flip(move)) {
    return true;
  }
  const FormedWords *fw = validated_moves_get_formed_words(vms, vm_index);
  int number_of_words = formed_words_get_num_words(fw);
  for (int i = 0; i < number_of_words; i++) {
    if (!formed_words_get_word_valid(fw, i)) {
      return true;
    }
  }
  return false;
}