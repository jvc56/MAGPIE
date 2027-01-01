#ifndef IF_ONLY_MOVE_H
#define IF_ONLY_MOVE_H

#include "../def/letter_distribution_defs.h"
#include <stdbool.h>
#include <stdint.h>

// If Only is a rule that a game variant can add to its words (see
// game_variant_is_if_only). Its variants are played in a big build only.
//
// - A placement may play one tile of the rack upside down as a fake blank, if
//   it scores at least IF_ONLY_MIN_FLIP_SCORE, bingo bonus included. This is a
//   flip. A real blank can't be flipped, and a tile can be flipped to stand for
//   its own letter. A fake blank scores nothing, like a blank, and which tile
//   is under it is public.
// - Before their move, a player may make one swap, and no more: they give the
//   real tile of a fake blank's letter, not a real blank, which stays on the
//   square face up, and take the tile that was under the fake blank, which they
//   can use at once. Once the opponent has played out, the pass that accepts
//   their play can't start with a swap.
//
// This is what a Move holds besides a move of any other game. All zeros is a
// move without a flip or a swap: neither tile can be the blank, which is 0. A
// Move has none of it in the normal build, where move_get_if_only gives the
// zeros and the compiler drops the code that asks.
typedef struct IfOnlyMove {
  // The real tile played upside down, or 0 for no flip, and its index in the
  // move's tiles, where it is the letter it stands for, blanked, as a blank is.
  MachineLetter flipped_tile;
  uint8_t flipped_index;
  // The real tile taken from under a fake blank before the move, or 0 for no
  // swap, the real tile given for it, and the square.
  MachineLetter swap_taken_tile;
  MachineLetter swap_given_tile;
  uint8_t swap_row;
  uint8_t swap_col;
  // Whether the move is of an If Only game, whose notation says for each blank
  // a placement plays whether it is a real one. No part of which move it is.
  bool names_blanks;
} IfOnlyMove;

enum { IF_ONLY_MIN_FLIP_SCORE = 50 };

static inline bool if_only_move_has_flip(IfOnlyMove if_only) {
  return if_only.flipped_tile != 0;
}

static inline bool if_only_move_has_swap(IfOnlyMove if_only) {
  return if_only.swap_taken_tile != 0;
}

// The flip and blanks of a move with the swap that starts it added.
static inline IfOnlyMove if_only_move_with_swap(IfOnlyMove if_only,
                                                IfOnlyMove swap) {
  swap.flipped_tile = if_only.flipped_tile;
  swap.flipped_index = if_only.flipped_index;
  swap.names_blanks = if_only.names_blanks;
  return swap;
}

// Orders two moves that differ only in their flip or swap: 1 if the first goes
// before the second, 0 if after, and -1 if they are the same move.
static inline int if_only_move_compare(IfOnlyMove first, IfOnlyMove second) {
  const uint8_t first_fields[] = {first.swap_taken_tile, first.swap_given_tile,
                                  first.swap_row,        first.swap_col,
                                  first.flipped_index,   first.flipped_tile};
  const uint8_t second_fields[] = {
      second.swap_taken_tile, second.swap_given_tile, second.swap_row,
      second.swap_col,        second.flipped_index,   second.flipped_tile};
  const int num_fields = (int)sizeof(first_fields);
  for (int field_idx = 0; field_idx < num_fields; field_idx++) {
    if (first_fields[field_idx] != second_fields[field_idx]) {
      return first_fields[field_idx] < second_fields[field_idx];
    }
  }
  return -1;
}

// Mixes a flip, which stands for flipped_letter, and a swap into key. The
// result is not 0.
static inline uint64_t if_only_move_hash(IfOnlyMove if_only,
                                         MachineLetter flipped_letter,
                                         uint64_t key) {
  key ^= (uint64_t)if_only.swap_taken_tile |
         (uint64_t)if_only.swap_given_tile << 8 |
         (uint64_t)if_only.swap_row << 16 | (uint64_t)if_only.swap_col << 24 |
         (uint64_t)if_only.flipped_index << 32 |
         (uint64_t)if_only.flipped_tile << 40 | (uint64_t)flipped_letter << 48;
  key = (key ^ (key >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
  key = (key ^ (key >> 27)) * UINT64_C(0x94D049BB133111EB);
  return (key ^ (key >> 31)) | 1;
}

#endif
