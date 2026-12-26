#ifndef RERANK_H
#define RERANK_H

#include "../def/board_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/move_undo.h"
#include "../ent/rerank_net.h"
#include <stdbool.h>
#include <stdint.h>

// The choice of a move with a rerank net (see rerank_net.h): the best few
// moves by static equity are each scored by the net, and the move with the
// largest static equity plus correction is the one played.
//
// The net reads RERANK_NUM_INPUTS numbers for a move:
//
//   13 of context: the move's score, tiles played, leave value and the rest
//   of its static equity; the bag before and after the move; the mover's
//   margin after it; the tiles on the board after it; the leave's size,
//   vowels and blanks; the unseen tiles and the share of them that are
//   vowels.
//
//   13 of bingo windows. A window is a stretch of one row or column where a
//   whole rack could go down: seven empty squares in a row, at least one of
//   them beside a tile, or eight squares of which exactly one holds a tile;
//   in both cases with no tile just before or after it. A window counts only
//   if the unseen tiles can fill its squares. Each lane (row or column) has
//   six features: its windows of seven squares and of eight, each as a count
//   and as a sum of the chance that a rack of the unseen tiles fits; whether
//   it has a window at all; and that chance times the window's word
//   multiplier, summed. The inputs are the six features summed over the
//   board, as the move's change to them and as their value after it, and the
//   change in the two sums of chances times the strength of the unseen tiles
//   (the net's power weights).
//
//   18 of hooks: sums and maxima over the empty squares whose cross set the
//   move changed, counting the unseen tiles and the tiles of the leave that
//   fit there before and after, and the points they would score.
//
// The cross sets read are those of the first cross index, so the players
// must share a lexicon.
//
// A move's features are computed by putting its tiles on the board and
// reading only what changed: the squares the undo record saved (hooks) and
// the lanes those squares lie in (windows), against per-lane values computed
// once for the position.

enum {
  RERANK_NUM_INPUTS = 44,
  RERANK_LANE_FEATURES = 6,
  RERANK_HOOK_FEATURES = 18,
  // The size of the table of RerankPosition.rack_holds.
  RERANK_RACK_HOLDS_TABLE_SIZE = 128,
  // The room rerank_top_move needs in its list of candidates.
  RERANK_CANDIDATES_CAPACITY = 256,
};

// What the inputs of every move of one position share.
typedef struct RerankPosition {
  const LetterDistribution *ld;
  // The mover's unseen tiles: the bag and the opponent's rack.
  int unseen[MAX_ALPHABET_SIZE];
  int unseen_total;
  int unseen_vowels;
  // The unseen tiles' summed power weights; 0 for a net without them.
  double power;
  // The bits of a cross set that are letters, and each letter's score in
  // points.
  uint64_t letters_mask;
  double tile_scores[MAX_ALPHABET_SIZE];
  int bag_tiles;
  int board_tiles;
  // The mover's score less the opponent's, in points.
  double margin;
  // The chance that a rack drawn from the unseen tiles holds at least one of
  // a given number of them, for numbers below the table's size.
  double rack_holds[RERANK_RACK_HOLDS_TABLE_SIZE];
  // Each lane's features before the move, by direction and row or column,
  // and their totals.
  double lane_features[2][BOARD_DIM][RERANK_LANE_FEATURES];
  double features_before[RERANK_LANE_FEATURES];
  // By direction and lane, the squares that hold tiles (bit = position
  // along the lane).
  uint32_t lane_tiles[2][BOARD_DIM];
} RerankPosition;

// Whether a net's inputs are the ones this module computes.
bool rerank_net_is_supported(const RerankNet *rerank_net);

// Loads the position of the player on turn for the moves of a net that
// rerank_net_is_supported.
void rerank_position_load(RerankPosition *position, const Game *game,
                          const RerankNet *rerank_net);

// Fills the net's RERANK_NUM_INPUTS inputs for a move of the player on turn,
// in the weights file's order. Puts a tile placement's tiles on game's board
// and takes them off again, through undo.
void rerank_move_inputs(const RerankPosition *position, const Game *game,
                        const Move *move, MoveUndo *undo, float *inputs);

// The move the player on turn plays with a rerank net that
// rerank_net_is_supported: of the best moves by static equity, the one with
// the largest static equity plus the net's correction, and of equals the
// better by static equity. The moves scored are those within window of the
// best, and of the exchanges among them only the best, at most max_moves
// in all. candidates must have room for RERANK_CANDIDATES_CAPACITY moves; on
// return its first move is the best by static equity, and the move returned
// is one of its moves.
const Move *rerank_top_move(Game *game, const RerankNet *rerank_net,
                            Equity window, int max_moves, MoveList *candidates,
                            MoveUndo *undo);

#endif
