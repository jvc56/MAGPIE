#include "board_layout_super_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/cross_set_defs.h"
#include "../src/def/game_defs.h"
#include "../src/ent/board.h"
#include "../src/ent/game.h"
#include "../src/impl/config.h"
#include "../src/util/io_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>

void test_board_layout_error_super(void) {
  // Most of the error enums are tested in the 15 version.
  assert_board_layout_error(DEFAULT_TEST_DATA_PATH, "standard15",
                            ERROR_STATUS_BOARD_LAYOUT_INVALID_NUMBER_OF_ROWS);
}

// The S at the far edge constrains horizontal plays immediately above
// and below it. The previous 16-bit placement mask missed both updates.
static void assert_final_s_cross_sets(const Game *game, int row, int col) {
  const Board *board = game_get_board(game);
  Game *fresh = game_duplicate(game);
  game_gen_all_cross_sets(fresh);
  const Board *expected = game_get_board(fresh);
  for (int neighbor = row - 1; neighbor <= row + 1; neighbor += 2) {
    const int dir = BOARD_HORIZONTAL_DIRECTION;
    assert(board_get_cross_set(expected, neighbor, col, dir, 0) !=
           TRIVIAL_CROSS_SET);
    assert(board_get_cross_set(board, neighbor, col, dir, 0) ==
           board_get_cross_set(expected, neighbor, col, dir, 0));
    assert(board_get_cross_score(board, neighbor, col, dir, 0) ==
           board_get_cross_score(expected, neighbor, col, dir, 0));
  }
  game_destroy(fresh);
}

void test_board_layout_correctness_super(void) {
  // Use the CEL lexicon since it can support words longer than 15
  // which we need to test here.
  Config *config =
      config_create_or_die("set -lex CEL_super -wmp false -s1 equity -s2 "
                           "equity -r1 all -r2 all -numplays 1");
  Game *game = config_game_create(config);

  // Verify the opening play score
  assert_validated_and_generated_moves(game, "IONIZED", "11K", "IONIZED", 104,
                                       false);

  // Verify that the super distribution is being used.
  assert_validated_and_generated_moves(game, "PIZZA??", "11J", "PIZzAZz", 120,
                                       false);

  // The last S is 20 positions past the start of the word. Rollout
  // updates must see it even though only seven tiles are placed.
  load_cgp_or_die(game, ANTHROPOMORPHISATIONS_CGP);
  game_enable_rollout_board_undo(game);
  game_set_backup_mode(game, BACKUP_MODE_SIMULATION);
  const Board *board = game_get_board(game);
  const int row = BOARD_DIM / 2;
  const int last_col = BOARD_DIM - 1;
  assert(
      board_get_anchor(board, row, last_col - 1, BOARD_HORIZONTAL_DIRECTION));
  assert_validated_and_generated_moves(game, "ANTHROS", "11A",
                                       "ANTHRO(POMORPHISATION)S", 155, true);

  assert_final_s_cross_sets(game, row, last_col);
  assert(
      !board_get_anchor(board, row, last_col - 1, BOARD_HORIZONTAL_DIRECTION));
  assert(board_get_anchor(board, row, last_col, BOARD_HORIZONTAL_DIRECTION));
  assert(
      board_get_anchor(board, row - 1, last_col, BOARD_HORIZONTAL_DIRECTION));
  game_unplay_last_move(game);
  for (int neighbor = row - 1; neighbor <= row + 1; neighbor += 2) {
    assert(board_get_cross_set(board, neighbor, last_col,
                               BOARD_HORIZONTAL_DIRECTION,
                               0) == TRIVIAL_CROSS_SET);
    assert(board_get_cross_score(board, neighbor, last_col,
                                 BOARD_HORIZONTAL_DIRECTION, 0) == 0);
  }
  assert(
      board_get_anchor(board, row, last_col - 1, BOARD_HORIZONTAL_DIRECTION));
  assert(!board_get_anchor(board, row, last_col, BOARD_HORIZONTAL_DIRECTION));
  assert(
      !board_get_anchor(board, row - 1, last_col, BOARD_HORIZONTAL_DIRECTION));

  load_and_exec_config_or_die(
      config, "autoplay games 100 -gp false -threads 11 -seed 100");

  game_destroy(game);
  config_destroy(config);
}

void test_board_layout_super(void) {
  test_board_layout_error_super();
  test_board_layout_correctness_super();
}