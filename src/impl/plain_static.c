#include "plain_static.h"

#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/static_eval.h"
#include "gameplay.h"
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

// The plain static equity of a move by the player on turn in plain_game, as
// generation gives it, and of a pass, which generation gives none: no score,
// and the whole rack kept.
static Equity plain_static_get_equity(const Game *plain_game,
                                      const Move *move) {
  const int player_index = game_get_player_on_turn_index(plain_game);
  const Board *board = game_get_board(plain_game);
  Rack leave;
  get_leave_for_move(move, plain_game, &leave);
  if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
    // get_leave_for_move keeps a blank thrown in, whose letter also marks a
    // tile played through.
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
      if (move_get_tile(move, tile_idx) == BLANK_MACHINE_LETTER) {
        rack_take_letter(&leave, BLANK_MACHINE_LETTER);
      }
    }
  }
  return static_eval_get_move_equity(
      game_get_ld(plain_game),
      player_get_klv(game_get_player(plain_game, player_index)), move, &leave,
      player_get_rack(game_get_player(plain_game, 1 - player_index)),
      board_get_opening_move_word_penalties(board),
      board_get_opening_move_letter_penalties(board),
      /*pat_active_classes=*/0, /*pat_eval_ctx=*/NULL,
      board_get_tiles_played(board), bag_get_letters(game_get_bag(plain_game)),
      /*peg_adjustment=*/0);
}

double plain_static_gap(const Game *plain_game, const MoveList *move_list,
                        const Move *move, bool opening) {
  const int move_count = move_list_get_count(move_list);
  Equity best_equity = EQUITY_MIN_VALUE;
  Equity move_equity = EQUITY_MIN_VALUE;
  bool has_best = false;
  bool move_found = false;
  for (int move_idx = 0; move_idx < move_count; move_idx++) {
    const Move *listed = move_list_get_move(move_list, move_idx);
    if (move_get_type(listed) == GAME_EVENT_PASS) {
      // Its equity is a sentinel, EQUITY_PASS_VALUE.
      continue;
    }
    const Equity equity = move_get_equity(listed);
    if (equity > best_equity) {
      best_equity = equity;
    }
    has_best = true;
    if (!move_found &&
        (compare_moves_without_equity(listed, move, true) == -1 ||
         (opening && moves_are_transposed(listed, move)))) {
      move_equity = equity;
      move_found = true;
    }
  }
  if (!has_best) {
    return 0.0;
  }
  if (!move_found) {
    move_equity = plain_static_get_equity(plain_game, move);
  }
  return move_equity < best_equity ? equity_to_double(best_equity - move_equity)
                                   : 0.0;
}
