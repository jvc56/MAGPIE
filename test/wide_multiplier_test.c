#include "wide_multiplier_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/board.h"
#include "../src/ent/board_layout.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>

enum {
  WIDE_MULTIPLIER_NUM_GAMES = 20,
  WIDE_MULTIPLIER_MAX_MOVES = 200000,
  // Eight quadruple words multiply to more than 16 bits hold.
  WIDE_MULTIPLIER_MAX_QUADRUPLED = 7,
};

// Gives the game a board whose every square is the bonus square.
static void fill_board_with(Game *game, char bonus_square) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(sb, "%d,%d", BOARD_DIM / 2,
                                      BOARD_DIM / 2);
  for (int row = 0; row < BOARD_DIM; row++) {
    string_builder_add_char(sb, '\n');
    for (int col = 0; col < BOARD_DIM; col++) {
      string_builder_add_char(sb, bonus_square);
    }
  }
  char *text = string_builder_dump_and_destroy(sb, NULL);
  StringSplitter *lines = split_string_by_newline(text, false);
  free(text);
  ErrorStack *error_stack = error_stack_create();
  BoardLayout *layout = board_layout_create();
  board_layout_parse_split_file(layout, "wide", lines, error_stack);
  assert(error_stack_is_empty(error_stack));
  board_apply_layout(layout, game_get_board(game));
  board_layout_destroy(layout);
  error_stack_destroy(error_stack);
  string_splitter_destroy(lines);
  game_reset(game);
}

static void generate(const Game *game, move_record_t record_type,
                     MoveList *move_list) {
  const MoveGenArgs args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = record_type,
      .move_sort_type = MOVE_SORT_SCORE,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&args);
}

// The best play, whose search skips the anchors with low bounds, scores as much
// as the best of all the plays, whose search skips none.
static void assert_best_scores_most(const char *data, char bonus_square) {
  char *command = get_formatted_string("set %s -s1 score -s2 score", data);
  Config *config = config_create_or_die(command);
  free(command);
  Game *game = config_game_create(config);
  fill_board_with(game, bonus_square);
  MoveList *best = move_list_create(1);
  MoveList *all = move_list_create(WIDE_MULTIPLIER_MAX_MOVES);
  for (int game_idx = 0; game_idx < WIDE_MULTIPLIER_NUM_GAMES; game_idx++) {
    game_reset(game);
    game_seed(game, (uint64_t)game_idx);
    draw_starting_racks(game);
    for (int turn = 0; !game_over(game); turn++) {
      generate(game, MOVE_RECORD_BEST, best);
      generate(game, MOVE_RECORD_ALL, all);
      Equity best_score = EQUITY_MIN_VALUE;
      for (int move_idx = 0; move_idx < move_list_get_count(all); move_idx++) {
        const Equity score = move_get_score(move_list_get_move(all, move_idx));
        if (score > best_score) {
          best_score = score;
        }
      }
      const Move *move = move_list_get_move(best, 0);
      if (move_get_score(move) != best_score) {
        log_fatal("with %s, on a board of '%c', the best play of turn %d of "
                  "game %d scored %d, not %d",
                  data, bonus_square, turn, game_idx,
                  equity_to_int(move_get_score(move)),
                  equity_to_int(best_score));
      }
      play_move(move, game, NULL);
      // Scores this large would add up to more than an Equity holds.
      for (int player_idx = 0; player_idx < 2; player_idx++) {
        player_set_score(game_get_player(game, player_idx), 0);
      }
    }
  }
  move_list_destroy(all);
  move_list_destroy(best);
  game_destroy(game);
  config_destroy(config);
}

static void test_data(const char *data) {
  assert_best_scores_most(data, '=');
  if (RACK_SIZE <= WIDE_MULTIPLIER_MAX_QUADRUPLED) {
    assert_best_scores_most(data, '~');
  }
}

// On boards with many premium squares, one play's word multipliers multiply to
// more than 255.
void test_wide_multiplier(void) {
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    test_data("-lex CSW21 -wmp true");
    test_data("-lex CSW21 -wmp false");
  } else {
    test_data("-lex CEL_super -wmp false");
  }
}
