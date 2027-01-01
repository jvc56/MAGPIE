#ifndef MULTIPLIER_DEFS_H
#define MULTIPLIER_DEFS_H

#include "board_defs.h"
#include <stdint.h>

// Holds what one play multiplies a tile by: the word multipliers of all the
// play's new tiles, times the tile's letter multiplier, and the same again for
// the tile's cross word. Board layouts that could pass MAX_TILE_MULTIPLIER are
// refused (see board_layout.c).
//
// Eight bits are enough for the standard 15x15 board, which reaches 56. The
// standard 21x21 board reaches 290.
#if defined(MAGPIE_BIG) || BOARD_DIM == 21
typedef uint16_t tile_multiplier_t;
#define MAX_TILE_MULTIPLIER UINT16_MAX
#else
typedef uint8_t tile_multiplier_t;
#define MAX_TILE_MULTIPLIER UINT8_MAX
#endif

#endif
