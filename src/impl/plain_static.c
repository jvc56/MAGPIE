#include "plain_static.h"

#include "../def/equity_defs.h"
#include "../def/move_defs.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "move_gen.h"
#include <stdbool.h>
#include <stddef.h>

void plain_static_generate(const Game *game, Game *plain_game,
                           MoveList *move_list) {
  game_copy(plain_game, game);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    Player *player = game_get_player(plain_game, player_idx);
    player_set_pat_usage(player, true, 0);
    player_set_pat_board_cache(player, NULL);
    player_set_pool_shift(player, NULL, 0);
    player_set_peg_adjust(player, NULL);
  }
  move_list_reset(move_list);
  const MoveGenArgs gen_args = {
      .game = plain_game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = move_list,
  };
  generate_moves(&gen_args);
}

double plain_static_gap(const MoveList *move_list, const Move *move,
                        bool opening) {
  const int move_count = move_list_get_count(move_list);
  if (move_count == 0) {
    return 0.0;
  }
  // From the first play's equity, as the loop looks at every play.
  Equity best_equity = move_get_equity(move_list_get_move(move_list, 0));
  Equity lowest_equity = best_equity;
  Equity move_equity = best_equity;
  bool move_found = false;
  for (int move_idx = 0; move_idx < move_count; move_idx++) {
    const Move *listed = move_list_get_move(move_list, move_idx);
    const Equity equity = move_get_equity(listed);
    if (equity > best_equity) {
      best_equity = equity;
    }
    if (equity < lowest_equity) {
      lowest_equity = equity;
    }
    if (!move_found &&
        (compare_moves_without_equity(listed, move, true) == -1 ||
         (opening && moves_are_transposed(listed, move)))) {
      move_equity = equity;
      move_found = true;
    }
  }
  if (!move_found) {
    move_equity = lowest_equity;
  }
  return equity_to_double(best_equity - move_equity);
}
