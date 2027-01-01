#include "tile_multiplier_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/multiplier_defs.h"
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
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  TILE_MULTIPLIER_NUM_GAMES = 20,
  TILE_MULTIPLIER_MAX_MOVES = 200000,
  // The rack size that the expected potentials are worked out for.
  TILE_MULTIPLIER_RACK_SIZE = 7,
};

typedef char Squares[BOARD_DIM][BOARD_DIM];

static void fill_squares(Squares squares, char square) {
  memset(squares, square, sizeof(Squares));
}

static BoardLayout *parse_squares(Squares squares, ErrorStack *error_stack) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(sb, "%d,%d", BOARD_DIM / 2,
                                      BOARD_DIM / 2);
  for (int row = 0; row < BOARD_DIM; row++) {
    string_builder_add_char(sb, '\n');
    for (int col = 0; col < BOARD_DIM; col++) {
      string_builder_add_char(sb, squares[row][col]);
    }
  }
  char *text = string_builder_dump_and_destroy(sb, NULL);
  StringSplitter *lines = split_string_by_newline(text, false);
  free(text);
  BoardLayout *layout = board_layout_create();
  board_layout_parse_split_file(layout, "mine", lines, error_stack);
  string_splitter_destroy(lines);
  return layout;
}

// Asserts that the layout is refused for the lines given, or accepted if they
// are NULL.
static void assert_refused(Squares squares, const char *lines) {
  ErrorStack *error_stack = error_stack_create();
  BoardLayout *layout = parse_squares(squares, error_stack);
  board_layout_destroy(layout);
  if (!lines) {
    assert(error_stack_is_empty(error_stack));
  } else {
    assert(error_stack_top(error_stack) ==
           ERROR_STATUS_BOARD_LAYOUT_MULTIPLIER_TOO_LARGE);
    char *expected = get_formatted_string(
        "one play can multiply a tile by at most 255, but on board layout "
        "'mine' a play of 7 tiles could multiply one by more: %s",
        lines);
    char *message = error_stack_get_string_and_reset(error_stack);
    if (!has_substring(message, expected)) {
      log_fatal("expected \"%s\", got \"%s\"", expected, message);
    }
    free(message);
    free(expected);
  }
  error_stack_destroy(error_stack);
}

static void test_refused_layouts(void) {
  Squares squares;
  // Seven triple words, and the three of a crossing word: 3^7 + 3.
  fill_squares(squares, '=');
  assert_refused(squares, "rows 1-15 (2190), columns A-O (2190)");
  // Six triple words in row 3: 3^6 + 3.
  fill_squares(squares, ' ');
  for (int col = 0; col < 12; col += 2) {
    squares[2][col] = '=';
  }
  assert_refused(squares, "row 3 (732)");
  // No word crosses a brick, so these are three and three.
  squares[2][5] = '#';
  assert_refused(squares, NULL);
  // Five in column H: 3^5 + 3, within the limit.
  fill_squares(squares, ' ');
  for (int row = 0; row < 5; row++) {
    squares[row][7] = '=';
  }
  assert_refused(squares, NULL);
  // With a double letter, 3^5 * 2 + 2.
  squares[9][7] = '\'';
  assert_refused(squares, "column H (488)");
  // Four quadruple words in two rows that touch and one that doesn't, and a
  // double word in the last: 4^4 + 4, and 4^4 * 2 + 4.
  fill_squares(squares, ' ');
  for (int col = 0; col < 4; col++) {
    squares[0][col] = '~';
    squares[1][col + 4] = '~';
    squares[14][col + 8] = '~';
  }
  squares[14][0] = '-';
  assert_refused(squares, "rows 1-2 (260), row 15 (516)");
}

// The best play, whose search skips the anchors with low bounds, scores as much
// as the best of all the plays, whose search skips none.
static void assert_best_scores_most(const char *data, Squares squares) {
  char *command = get_formatted_string("set %s -s1 score -s2 score", data);
  Config *config = config_create_or_die(command);
  free(command);
  Game *game = config_game_create(config);
  ErrorStack *error_stack = error_stack_create();
  BoardLayout *layout = parse_squares(squares, error_stack);
  assert(error_stack_is_empty(error_stack));
  board_apply_layout(layout, game_get_board(game));
  board_layout_destroy(layout);
  error_stack_destroy(error_stack);
  MoveList *best = move_list_create(1);
  MoveList *all = move_list_create(TILE_MULTIPLIER_MAX_MOVES);
  MoveGenArgs args = {
      .game = game,
      .move_sort_type = MOVE_SORT_SCORE,
      .target_equity = EQUITY_MAX_VALUE,
  };
  for (int game_idx = 0; game_idx < TILE_MULTIPLIER_NUM_GAMES; game_idx++) {
    game_reset(game);
    game_seed(game, (uint64_t)game_idx);
    draw_starting_racks(game);
    for (int turn = 0; !game_over(game); turn++) {
      args.move_list = all;
      args.move_record_type = MOVE_RECORD_ALL;
      generate_moves(&args);
      args.move_list = best;
      args.move_record_type = MOVE_RECORD_BEST;
      generate_moves(&args);
      Equity best_score = EQUITY_MIN_VALUE;
      for (int move_idx = 0; move_idx < move_list_get_count(all); move_idx++) {
        const Equity score = move_get_score(move_list_get_move(all, move_idx));
        if (score > best_score) {
          best_score = score;
        }
      }
      const Move *move = move_list_get_move(best, 0);
      if (move_get_score(move) != best_score) {
        log_fatal("with %s, the best play of turn %d of game %d scored %d, not "
                  "%d",
                  data, turn, game_idx, equity_to_int(move_get_score(move)),
                  equity_to_int(best_score));
      }
      play_move(move, game, NULL);
      // Scores this large could add up to more than an Equity holds.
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

static void test_largest_multipliers(void) {
  Squares squares;
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    // Five triple words in every row and column: 3^5 + 3.
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        squares[row][col] = (row + col) % 3 == 0 ? '=' : ' ';
      }
    }
    assert_best_scores_most("-lex CSW21 -wmp true", squares);
    assert_best_scores_most("-lex CSW21 -wmp false", squares);
  } else {
    fill_squares(squares, '=');
    assert_best_scores_most("-lex CEL_super -wmp false", squares);
    fill_squares(squares, '~');
    assert_best_scores_most("-lex CEL_super -wmp false", squares);
  }
}

void test_tile_multiplier(void) {
  if (RACK_SIZE != TILE_MULTIPLIER_RACK_SIZE) {
    return;
  }
  if (MAX_TILE_MULTIPLIER == UINT8_MAX) {
    test_refused_layouts();
  }
  test_largest_multipliers();
}
