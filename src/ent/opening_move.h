#ifndef OPENING_MOVE_H
#define OPENING_MOVE_H

#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "board.h"
#include "equity.h"
#include "move.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

// An opening play stored for a full rack, in a fixed number of bytes: the
// rack info table's openings section holds one per entry, and the opening
// book file one per ranked play. A play on the empty board plays through
// nothing, so its tiles are exactly the tiles it places, in board order.
//
// Every field is a byte (the score is two, little-endian), so a record needs
// no byte swapping and can be read in place from a mapped file.

typedef enum {
  OPENING_MOVE_KIND_NONE = 0,
  OPENING_MOVE_KIND_PLACEMENT = 1,
  OPENING_MOVE_KIND_EXCHANGE = 2,
  // A few racks' sims rank passing first (EIITTTV in CSW24, by a hair).
  OPENING_MOVE_KIND_PASS = 3,
} opening_move_kind_t;

enum {
  // kind, row, col, dir, num_tiles, the tiles, and the two score bytes.
  OPENING_MOVE_UNPADDED_BYTES = 5 + RACK_SIZE + 2,
  // Padded to a multiple of 4; never zero, since C has no empty arrays.
  OPENING_MOVE_PAD_BYTES = 4 - (OPENING_MOVE_UNPADDED_BYTES % 4),
  OPENING_MOVE_BYTES = OPENING_MOVE_UNPADDED_BYTES + OPENING_MOVE_PAD_BYTES,
  OPENING_MOVE_MAX_SCORE = 0xFFFF,
};

typedef struct OpeningMove {
  uint8_t kind;
  uint8_t row;
  uint8_t col;
  uint8_t dir;
  // Tiles placed, or tiles exchanged; 0 for a pass.
  uint8_t num_tiles;
  // Board order for a placement; a blank carries BLANK_MASK on the letter it
  // plays as. An exchange's tiles in the order its Move holds them.
  MachineLetter tiles[RACK_SIZE];
  uint8_t score_bytes[2];
  uint8_t pad[OPENING_MOVE_PAD_BYTES];
} OpeningMove;

static_assert(sizeof(OpeningMove) == OPENING_MOVE_BYTES,
              "OpeningMove must have no compiler padding");

static inline opening_move_kind_t
opening_move_get_kind(const OpeningMove *opening_move) {
  return (opening_move_kind_t)opening_move->kind;
}

static inline int opening_move_get_score(const OpeningMove *opening_move) {
  return (int)opening_move->score_bytes[0] |
         ((int)opening_move->score_bytes[1] << 8);
}

// Fills `opening_move` from a pass, or from a placement or an exchange of at
// most RACK_SIZE tiles that plays through nothing. Returns false, leaving it
// of kind NONE, for anything else (a play through a tile, or a score that
// does not fit in two bytes).
bool opening_move_encode(const Move *move, OpeningMove *opening_move);

// Sets `move` to the Move the record holds, with its score as its equity
// (the caller adds the leave's value; a pass gets EQUITY_PASS_VALUE, as move
// validation gives it), and returns true. Returns false, leaving `move`
// alone, for a record of kind NONE or one no encoding makes (from a corrupt
// file): an unknown kind, a tile count outside 1 to RACK_SIZE, or a
// placement off the board.
bool opening_move_decode(const OpeningMove *opening_move, Move *move);

// Identifies a board's layout by what it holds rather than its name: the
// board size, the start square, and every square's bonus. Plays simmed on
// one layout are used only on a board that hashes the same.
uint64_t opening_move_board_layout_hash(const Board *board);

#endif
