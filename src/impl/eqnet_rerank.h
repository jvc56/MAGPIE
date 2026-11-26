#ifndef EQNET_RERANK_H
#define EQNET_RERANK_H

#include "../def/board_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/eqnet.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/move_undo.h"
#include <stdbool.h>
#include <stdint.h>

// Research only (lab/eqnet): a static player's rerank net. Movegen collects
// a few of static's best moves; each is scored by a net that reads the move,
// the position and features of the board after the move (bingo windows and
// hooks; test/eqnet_features.c is the reference definition of both), and the
// player plays the move with the largest static equity plus the net's
// correction.
//
// The features of a move are computed by playing it on the game with
// play_move_incremental and reading only what changed: the squares the undo
// record saved (hooks) and the lanes those squares lie in (bingo windows),
// against per-lane values computed once for the position.

enum {
  EQNET_RERANK_BINGO_FEATURES = 6,
  // With the second window set (see eqnet_bingo_features2 in
  // test/eqnet_features.c), six more per lane: fillable seven-tile and
  // eight-letter windows, whether the lane has one, and their playability by
  // rack, alone and times the word multiplier.
  EQNET_RERANK_LANE_FEATURES = 12,
  EQNET_RERANK_HOOK_FEATURES = 18,
  EQNET_RERANK_MAX_UNSEEN = 128,
};

typedef struct EqRerankPosition {
  const LetterDistribution *ld;
  // The mover's unseen tiles: the bag and the opponent's rack.
  int unseen[MAX_ALPHABET_SIZE];
  int unseen_total;
  int unseen_vowels;
  // Unseen blanks and S's.
  double power;
  // The bits of a cross set that are letters, and each letter's score in
  // points.
  uint64_t letters_mask;
  double tile_scores[MAX_ALPHABET_SIZE];
  int bag_tiles;
  int board_tiles;
  double margin;
  bool hook_inputs;
  // Whether the net reads the second window set, and for it the chance
  // that a rack drawn from the unseen tiles holds one of a given number of
  // them.
  bool window2;
  double rack_holds[EQNET_RERANK_MAX_UNSEEN];
  // Each lane's bingo-window features before the move, by direction and
  // row or column, and their totals.
  double lane_features[2][BOARD_DIM][EQNET_RERANK_LANE_FEATURES];
  // By direction and lane, the squares that hold tiles (bit = position
  // along the lane).
  uint16_t lane_tiles[2][BOARD_DIM];
  double before[EQNET_RERANK_LANE_FEATURES];
} EqRerankPosition;

// Loads the position of the player on turn.
void eqnet_rerank_position_load(EqRerankPosition *position, const Game *game,
                                bool hook_inputs);
// The same for a net of num_inputs inputs (see eqnet.h).
void eqnet_rerank_position_load_for(EqRerankPosition *position,
                                    const Game *game, int num_inputs);

// Fills the net's inputs for move, in the weights file's order. Plays the
// move on game and takes it back, through undo.
void eqnet_rerank_move_inputs(const EqRerankPosition *position, Game *game,
                              const Move *move, MoveUndo *undo, float *inputs);

// The move the player on turn plays with a rerank net: the best by static
// equity plus the net's correction of the moves static ranks highest, at
// most as many as candidates holds, and, when window is positive, only those
// within window of static's best (of the exchanges, only the best). The
// move returned is in move_list or candidates.
const Move *eqnet_rerank_top_move(Game *game, const EqNet *eqnet,
                                  Equity window, MoveList *move_list,
                                  MoveList *candidates, MoveUndo *undo);

#endif
