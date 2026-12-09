#ifndef EQNET_H
#define EQNET_H

#include "../def/equity_defs.h"
#include "../util/io_util.h"
#include <stdbool.h>
#include <stdint.h>

// An equity net: a small clipped-ReLU MLP that corrects a move's static
// equity from the move and the position it is made in (see
// scripts/eqnet_train.py, which writes the weights file, and the "context"
// inputs of scripts/eqnet_fit.py). The static player adds its correction,
// clamped at a slack, to each move's equity; movegen prunes against the best
// move less that slack, so it still finds the best move by the clamped value
// (see MoveGen.eqnet).
//
// The net reads 13 inputs: the move's score, tiles played, leave value and
// the rest of its static equity (PAT and other adjustments), the bag before
// and after the move, the mover's margin after it, the tiles on the board
// after it, the leave's size, vowels and blanks, and the unseen tiles' count
// and vowel share. All but 7 are fixed for the position or follow from the
// others, so loading folds them, and the normalization, into a first layer
// over the 7 per-move inputs and a per-position bias.

enum {
  EQNET_NUM_INPUTS = 13,
  EQNET_MAX_HIDDEN = 64,
  // The per-move inputs, in this order: score, tiles played, leave value,
  // the rest of the equity, leave size, leave vowels, leave blanks.
  EQNET_NUM_MOVE_INPUTS = 7,
  // The defaults of -eqnetslack (points) and -eqnetmaxbag.
  EQNET_DEFAULT_SLACK = 5,
  EQNET_DEFAULT_MAX_BAG = 100,
  // A leave net (see eqnet_is_leave_net) reads 42 inputs: 6 for the
  // position, 9 for the leave and the leave's count of each of 27 letters.
  EQNET_LEAVE_NUM_INPUTS = 42,
  EQNET_LEAVE_NUM_LEAVE_INPUTS = 9,
  EQNET_LEAVE_NUM_LETTERS = 27,
  // A rerank net (see eqnet_is_rerank_net) reads the 13 inputs, then 13
  // bingo-window inputs, then, in its larger form, 18 hook inputs.
  EQNET_RERANK_WINDOW_INPUTS = 26,
  EQNET_RERANK_HOOK_INPUTS = 44,
  // The same without the strong-tiles input (the playability change times
  // the unseen blanks and S's): 13 of context, 12 of windows, 18 of hooks.
  // It names no letter, and tested level with the 44-input layout.
  EQNET_RERANK_SHIP_INPUTS = 43,
  // The second window set (fillable counts, both playabilities): 13 context
  // inputs, 20 window inputs, 18 hook inputs.
  EQNET_RERANK_HOOK2_INPUTS = 51,
  // On the empty board the rerank scores more of static's moves: this many
  // at most, within this many points of its best.
  EQNET_RERANK_OPENING_TOP_K = 15,
  EQNET_RERANK_OPENING_WINDOW = 5,
  // What a net with the first window set's 13 window inputs reads: counts of
  // fillable windows and playability by rack (see
  // eqnet_rerank_position_load_set).
  EQNET_RERANK_DEFAULT_WINDOW_SET = 2,
  // The rerank keeps each lane's tiles in 16 bits, so a rerank net does not
  // load on a larger board.
  EQNET_RERANK_MAX_BOARD_DIM = 16,
  EQNET_MAX_POWER_WEIGHTS = 64,
  EQNET_RERANK_MAX_INPUTS = 51,
  // How many of static's best moves a rerank net scores unless
  // MAGPIE_RERANK_K says otherwise.
  EQNET_RERANK_DEFAULT_TOP_K = 15,
};

typedef struct EqNet EqNet;

// The per-position part of the first layer (see eqnet_position_prepare).
typedef struct EqNetPosition {
  float bias[EQNET_MAX_HIDDEN];
} EqNetPosition;

// Reads a weights file written by eqnet_train.py with the context inputs.
EqNet *eqnet_create(const char *path, ErrorStack *error_stack);
void eqnet_destroy(EqNet *eqnet);
const char *eqnet_get_path(const EqNet *eqnet);

// Sets position's first-layer bias for a position with bag tiles in the bag
// before the move, a margin (the mover's score less the opponent's) in
// points, board_tiles on the board, and unseen_tiles unseen by the mover
// (the bag and the opponent's rack) of which unseen_vowels are vowels.
void eqnet_position_prepare(const EqNet *eqnet, EqNetPosition *position,
                            int bag, double margin, int board_tiles,
                            int unseen_tiles, int unseen_vowels);

// The net's correction, in points, for a move in a prepared position: score
// and leave_value in points, rest_of_equity the move's static equity less its
// score and leave value, in points.
float eqnet_eval(const EqNet *eqnet, const EqNetPosition *position, float score,
                 int tiles_played, float leave_value, float rest_of_equity,
                 int leave_size, int leave_vowels, int leave_blanks);

// Research (lab/eqnet): a leave net corrects the leave values of a
// pool-shifted generation from the position and the leave alone, so movegen
// adds its correction to each leave in the leave map once per position, with
// no slack (see scripts/leavenet_train.py for the inputs).
bool eqnet_is_leave_net(const EqNet *eqnet);

// Sets position's first-layer bias for a leave net.
void eqnet_leave_position_prepare(const EqNet *eqnet, EqNetPosition *position,
                                  int bag, double margin, int board_tiles,
                                  int unseen_tiles, int unseen_vowels);

// A leave net's correction, in points, for a leave of leave_size tiles of
// which letters[idx] are the machine letters, keeping vowels vowels and
// blanks blanks, with a KLV value (no shift) of leave_value points, from a
// full rack with bag tiles in the bag and an unseen vowel share of
// vowel_share.
float eqnet_leave_eval(const EqNet *eqnet, const EqNetPosition *position,
                       const uint8_t *letters, int leave_size, int vowels,
                       int blanks, float leave_value, int bag,
                       float vowel_share);

// Research (lab/eqnet): a rerank net scores a few of static's best moves
// after movegen from the 13 inputs plus features of the board after each
// move (see eqnet_rerank.h), with no clamp: the player plays the move with
// the largest static equity plus correction.
bool eqnet_is_rerank_net(const EqNet *eqnet);
int eqnet_get_num_inputs(const EqNet *eqnet);
// How many of static's best moves the net scores.
int eqnet_get_rerank_top_k(const EqNet *eqnet);
// Research (lab/bingo_window): sets it for this net alone, whatever
// MAGPIE_RERANK_K said when the net was loaded. Ignored below 2.
void eqnet_set_rerank_top_k(EqNet *eqnet, int top_k);
// The correction, in points, for the net's inputs in the weights file's
// order, not normalized.
float eqnet_rerank_eval(const EqNet *eqnet, const float *inputs);
// A rerank net may have a second output: the move's win probability in
// percent, known up to a constant for the position. eqnet_rerank_eval_heads
// returns the first output, the spread correction, and sets *win to the
// second, or to 0 for a net with one output.
int eqnet_get_num_outputs(const EqNet *eqnet);
// A rerank net's weights file may have, after its sizes, a row "power" with
// a weight for each letter of the distribution: how strong a tile it is for
// playing a whole rack. The net's strong-tiles input is then the unseen
// tiles' summed weights; without the row it is the unseen blanks and S's.
// Returns NULL if the file has no such row.
const float *eqnet_get_power_weights(const EqNet *eqnet, int *count);
float eqnet_rerank_eval_heads(const EqNet *eqnet, const float *inputs,
                              float *win);
// A candidate's value under a net of num_outputs outputs, from its static
// equity in points and the net's outputs. With one output: equity plus the
// correction. With two: the win output plus that sum divided by the points
// of spread that count as one point of win probability (the environment
// variable MAGPIE_RERANK_SPREAD_PER_WIN, default 2).
double eqnet_rerank_value(const EqNet *eqnet, double equity, float spread,
                          float win);

#endif
