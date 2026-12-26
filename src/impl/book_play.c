#include "book_play.h"

#include "../def/game_history_defs.h"
#include "../def/rack_defs.h"
#include "../ent/board.h"
#include "../ent/game.h"
#include "../ent/klv.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "gameplay.h"
#include <stdbool.h>
#include <stddef.h>

bool book_play_get_best(const OpeningBook *book, const Game *game, Move *move) {
  const Player *player =
      game_get_player(game, game_get_player_on_turn_index(game));
  const Rack *rack = player_get_rack(player);
  if (board_get_tiles_played(game_get_board(game)) != 0 ||
      rack_get_total_letters(rack) != RACK_SIZE) {
    return false;
  }
  const OpeningBookRecord *record =
      opening_book_lookup(book, game_get_ld(game), rack);
  if (record == NULL ||
      !opening_book_move_decode(opening_book_record_get_move(record, 0), rack,
                                move)) {
    return false;
  }
  if (move_get_type(move) != GAME_EVENT_PASS) {
    Rack leave;
    get_leave_for_move(move, game, &leave);
    move_set_equity(move,
                    move_get_score(move) +
                        klv_get_leave_value(player_get_klv(player), &leave));
  }
  return true;
}

bool book_play_is_first_turn(const Game *game) {
  return board_get_tiles_played(game_get_board(game)) == 0 &&
         game_get_consecutive_scoreless_turns(game) == 0;
}
