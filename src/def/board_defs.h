#ifndef BOARD_DEFS_H
#define BOARD_DEFS_H

#include "bit_defs.h"
#include "rack_defs.h"
#include <stdbool.h>

// This should be defined in the Makefile
// but is conditionally defined here
// as a fallback and so the IDE doesn't
// complain about a missing definition.
#ifndef BOARD_DIM
#define BOARD_DIM 15
#endif

#if BOARD_DIM != 15 && BOARD_DIM != 21
#error "MAGPIE's boards are 15x15 or 21x21: set BOARD_DIM to 15 or 21"
#endif

// In printed board, columns are labeled using A-Z
#define BOARD_NUM_COLUMN_LABELS 26

enum {
  BOARD_HORIZONTAL_DIRECTION = 0,
  BOARD_VERTICAL_DIRECTION = 1,
  DEFAULT_BOARD_DIM = 15,
  DEFAULT_SUPER_BOARD_DIM = 21,
  ANCHOR_HEAP_CAPACITY = BOARD_DIM * BOARD_DIM * RACK_SIZE * RACK_SIZE,
  BITS_PER_BOARD_DIM = BITS_TO_REPRESENT(BOARD_DIM),
  // board_get_square_owner's result for a tile with no recorded player.
  BOARD_OWNER_UNKNOWN = -1
};

#endif