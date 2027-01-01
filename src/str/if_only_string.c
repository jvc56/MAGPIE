#include "if_only_string.h"

#include "../def/board_defs.h"
#include "../def/game_history_defs.h"
#include "../ent/board.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/if_only_board.h"
#include "../ent/if_only_event.h"
#include "../ent/if_only_move.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../util/string_util.h"
#include "letter_distribution_string.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef MAGPIE_BIG

void string_builder_add_if_only_swap(StringBuilder *sb, IfOnlyMove if_only,
                                     bool is_ucgi) {
  if (if_only_move_has_swap(if_only)) {
    string_builder_add_formatted_string(
        sb, "@%c%d ", if_only.swap_col + (is_ucgi ? 'a' : 'A'),
        if_only.swap_row + 1);
  }
}

void string_builder_add_if_only_event_swap(StringBuilder *sb,
                                           const GameEvent *event) {
  string_builder_add_if_only_swap(sb, game_event_get_if_only(event), false);
}

void string_builder_add_if_only_blanks(StringBuilder *sb, const Move *move,
                                       const LetterDistribution *ld) {
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      !move_get_if_only(move).names_blanks) {
    return;
  }
  bool has_slash = false;
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    if (!get_is_blanked(move_get_tile(move, tile_idx))) {
      continue;
    }
    if (!has_slash) {
      string_builder_add_char(sb, '/');
      has_slash = true;
    }
    string_builder_add_user_visible_letter(sb, ld,
                                           move_get_rack_tile(move, tile_idx));
  }
}

static bool board_has_fake_blank(const Board *board) {
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (board_get_tile_under_fake_blank(board, row, col) != 0) {
        return true;
      }
    }
  }
  return false;
}

void string_builder_add_if_only_board_blanks(StringBuilder *sb,
                                             const Game *game) {
  const Board *board = game_get_board(game);
  if (!board_has_fake_blank(board)) {
    return;
  }
  string_builder_add_char(sb, '/');
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (get_is_blanked(board_get_letter(board, row, col))) {
        // No tile under a real blank is 0, the blank.
        string_builder_add_user_visible_letter(
            sb, game_get_ld(game),
            board_get_tile_under_fake_blank(board, row, col));
      }
    }
  }
}

size_t append_if_only_board_blanks(char *dest, size_t dest_size, size_t pos,
                                   const Game *game) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_if_only_board_blanks(sb, game);
  const size_t end =
      append_bounded(dest, dest_size, pos, string_builder_peek(sb));
  string_builder_destroy(sb);
  return end;
}

#endif // MAGPIE_BIG
