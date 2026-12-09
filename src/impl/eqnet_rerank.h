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
  // Whether the second six lane features are computed, and for them the
  // chance that a rack drawn from the unseen tiles holds one of a given
  // number of them.
  bool window2;
  // Whether the net's inputs are the second window set's 20 (see eqnet.h);
  // otherwise the lane features its six window columns read.
  bool layout2;
  int columns[EQNET_RERANK_BINGO_FEATURES];
  // Whether the first layout ends its window inputs with the strong-tiles
  // input; the 43-input layout leaves it out.
  bool power_input;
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
// The same, choosing what a net with the first set's 13 window inputs
// reads. window_set 0: counts of every window, playability by share of
// unseen tiles. 1: counts of fillable windows only, so that a window with a
// square that admits no tile adds to no input. 2: fillable counts and
// playability by rack.
void eqnet_rerank_position_load_set(EqRerankPosition *position,
                                    const Game *game, int num_inputs,
                                    int window_set);
// Replaces the position's count of strong unseen tiles (blanks and S's) by
// the unseen tiles' summed weights, one weight for each of the first count
// letters.
void eqnet_rerank_position_set_power(EqRerankPosition *position,
                                     const float *weights, int count);
// The window set of eqnet: EQNET_RERANK_DEFAULT_WINDOW_SET, unless its path
// contains the text of the research environment variable
// MAGPIE_RERANK_COUNT_ALL (set 0, for nets trained on counts of every
// window) or MAGPIE_RERANK_LIVE (set 1).
int eqnet_rerank_window_set(const EqNet *eqnet);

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

// Research (lab/eqnet), for searches that read the net's correction of single
// moves (RLAMC's search prior, SimArgs.rerank_prior). The rerank net of the
// player on turn in game where the rerank acts: the player has a rerank net,
// and the bag holds more than RACK_SIZE tiles and at most the player's max
// bag. Otherwise NULL.
const EqNet *eqnet_rerank_acting_net(const Game *game);
// Research: the fewest tiles in the bag at which a player's net acts is one
// more than this: RACK_SIZE, or what MAGPIE_RERANK_MIN_BAG1 (player 1) or
// MAGPIE_RERANK_MIN_BAG2 (player 2) says.
int eqnet_rerank_min_bag(int player_index);
// Research (lab/bingo_window): makes eqnet_rerank_min_bag return min_bag for
// both players, whatever the environment says, until it is set to a negative
// number. Set between sims, not while one runs.
void eqnet_rerank_set_min_bag_override(int min_bag);
// Loads into position what eqnet's corrections of the moves of the player on
// turn in game read: once for a position, then
// eqnet_rerank_position_move_correction for each move.
void eqnet_rerank_correction_load(EqRerankPosition *position, const Game *game,
                                  const EqNet *eqnet);
// The net's correction of move in points, to add to its static equity: the
// net's first (spread) output. 0 for a pass. An exchange is scored as the
// rerank scores one, with the board as it stands. Plays the move on game and
// takes it back, through undo.
double eqnet_rerank_position_move_correction(const EqRerankPosition *position,
                                             Game *game, const EqNet *eqnet,
                                             const Move *move, MoveUndo *undo);
// The same for one move, loading the position: 0 where
// eqnet_rerank_acting_net(game) is not eqnet.
double eqnet_rerank_move_correction(Game *game, const EqNet *eqnet,
                                    const Move *move, MoveUndo *undo);

// Research (lab/eqnet), the bingo split (bingo_split.h). The weight of the
// board as it stands for the player on turn.
double eqnet_rerank_split_board_weight(const Game *game);
// The openness of the board as it stands (bingo_split_openness_of).
double eqnet_rerank_split_board_openness(const Game *game);
// The move the player on turn plays when the best few moves by static
// equity, at most as many as candidates holds and within window of the best,
// are revalued with the weight of the board after each.
const Move *eqnet_rerank_split_top_move(Game *game, Equity window,
                                        MoveList *move_list,
                                        MoveList *candidates, MoveUndo *undo);

#endif
