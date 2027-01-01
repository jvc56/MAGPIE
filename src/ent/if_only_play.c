#include "if_only_play.h"

#include "../def/board_defs.h"
#include "../def/cross_set_defs.h"
#include "../def/players_data_defs.h"
#include "board.h"
#include "game.h"
#include "if_only_board.h"
#include "if_only_move.h"
#include "letter_distribution.h"
#include "player.h"
#include <assert.h>
#include <stdbool.h>

#ifdef MAGPIE_BIG

// Regenerates the cross sets of the squares at the ends of the word through
// position in lane, a row of the board as it is transposed.
static void gen_cross_sets_beside_word(const Game *game, int lane,
                                       int position) {
  const Board *board = game_get_board(game);
  const int before_word =
      board_get_word_edge(board, lane, position, WORD_DIRECTION_LEFT) - 1;
  const int after_word =
      board_get_word_edge(board, lane, position, WORD_DIRECTION_RIGHT) + 1;
  const int num_cross_indexes =
      game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG) ? 1 : 2;
  for (int cross_index = 0; cross_index < num_cross_indexes; cross_index++) {
    game_gen_cross_set(game, lane, before_word, BOARD_VERTICAL_DIRECTION,
                       cross_index);
    game_gen_cross_set(game, lane, after_word, BOARD_VERTICAL_DIRECTION,
                       cross_index);
  }
}

void if_only_make_swap(IfOnlyMove if_only, const Game *game, int player_index,
                       bool update_cross_sets) {
  const int row = if_only.swap_row;
  const int col = if_only.swap_col;
  Board *board = game_get_board(game);
  assert(board_get_letter(board, row, col) ==
         get_blanked_machine_letter(if_only.swap_given_tile));
  assert(board_get_tile_under_fake_blank(board, row, col) ==
         if_only.swap_taken_tile);
  board_set_letter(board, row, col, if_only.swap_given_tile);
  if_only_swap_on_rack(if_only,
                       player_get_rack(game_get_player(game, player_index)));
  if (update_cross_sets) {
    gen_cross_sets_beside_word(game, row, col);
    board_transpose(board);
    gen_cross_sets_beside_word(game, col, row);
    board_transpose(board);
  }
}

#endif // MAGPIE_BIG
