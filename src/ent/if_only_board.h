#ifndef IF_ONLY_BOARD_H
#define IF_ONLY_BOARD_H

#include "../def/letter_distribution_defs.h"
#include "board.h"

// If Only's fake blanks on the board (see if_only_move.h). A square with one
// has the letter it stands for, blanked, as a blank does, and the tile under it
// besides, in a byte that is padding in the normal build. The functions ask
// about no fake blanks there, and compile to nothing.

// The tile under the square's fake blank, or 0 if it has none.
static inline MachineLetter
square_get_tile_under_fake_blank(const Square *square) {
#ifdef MAGPIE_BIG
  return square->tile_under_fake_blank;
#else
  (void)square;
  return 0;
#endif
}

// The square's letter as the tile on it has it, for counting which tiles are on
// the board: the letter itself, blanked for a real blank, but for a fake blank
// the tile under it.
static inline MachineLetter square_get_tile_letter(const Square *square) {
  const MachineLetter tile = square_get_tile_under_fake_blank(square);
  return tile != 0 ? tile : square_get_letter(square);
}

// square_get_tile_letter for the square at (row, col).
static inline MachineLetter board_get_tile_letter(const Board *board, int row,
                                                  int col) {
  return square_get_tile_letter(
      board_get_readonly_square(board, row, col, 0, 0));
}

// The tile under the fake blank at (row, col), or 0 if it has none.
static inline MachineLetter board_get_tile_under_fake_blank(const Board *board,
                                                            int row, int col) {
  return square_get_tile_under_fake_blank(
      board_get_readonly_square(board, row, col, 0, 0));
}

// Makes the blank at (row, col) a fake one with tile under it. Setting a
// square's letter makes it not one again.
static inline void board_set_fake_blank(Board *board, int row, int col,
                                        MachineLetter tile) {
#ifdef MAGPIE_BIG
  for (int cross_index = 0; cross_index < 2; cross_index++) {
    for (int dir = 0; dir < 2; dir++) {
      board_get_writable_square(board, row, col, dir, cross_index)
          ->tile_under_fake_blank = tile;
    }
  }
#else
  (void)board;
  (void)row;
  (void)col;
  (void)tile;
#endif
}

#endif
