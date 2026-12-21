// Ported to C from ZeroBerry (https://github.com/int3/zeroberry), by Jez Ng:
// the observer Q network of its Python (zeroberry/), and the weights it reads,
// which are ZeroBerry's trained checkpoints. Both are under ZeroBerry's MIT
// License; its notice is in belief_net.h.
//
// ZeroBerry's belief observer Q network (ZeroBerryQNet), in C.
//
// The belief network's counterfactual features 4 and 5 ask, for each rack the
// opponent might have held: how far does the move actually played fall below
// the best move for that rack, in win probability and in spread? This network
// answers it. It reads a batch of positions and every legal move of each, and
// gives each move a win probability and an expected final spread.
//
// This file reproduces NeuralQPolicy._score_csr_tensors_with_probs as the
// belief policy configures it: float32, no transpose averaging, win
// probability = P(win) + P(draw) / 2 and spread in points. The positions and
// the moves are built by the caller.
#ifndef OBSERVER_NET_H
#define OBSERVER_NET_H

#include <stdint.h>

enum {
  OBSERVER_SQUARES = 225,
  OBSERVER_TILES = 27,      // blank, then A to Z
  OBSERVER_MOVE_TILES = 15, // squares a move can span
  OBSERVER_SCALARS = 6,
  OBSERVER_MOVE_PLACEMENT = 0,
  OBSERVER_MOVE_EXCHANGE = 1,
  OBSERVER_MOVE_PASS = 2,
};

typedef struct ObserverNet ObserverNet;

// `count` positions, each seen by the player to move. Squares are in row
// order (row * 15 + column). Where an array has a last dimension of 2, index 0
// is for a play across and index 1 for a play down, as MAGPIE's board keeps
// them.
typedef struct ObserverPositions {
  int count;
  const uint8_t *board_tiles;    // [count][225] 0 empty, 1 to 26 a letter
  const uint8_t *board_is_blank; // [count][225] 1 where the tile is a blank
  // [count][225][2] The letters a play in that direction may put on the
  // square, given the tiles beside it in the other direction: bit 1 to 26 for
  // A to Z, and bit 0 set when any letter is. 0 on an occupied square.
  const int32_t *cross_sets;
  // [count][225][2] The points of those tiles beside it; 0 on an occupied
  // square.
  const int32_t *cross_scores;
  const uint8_t *anchors;       // [count][225][2] MAGPIE's anchor flags
  const uint8_t *my_rack;       // [count][27] the mover's rack
  const uint8_t *unseen_counts; // [count][27] tiles the mover cannot see
  // [count][6]: mover's score, opponent's score, tiles in the bag, tiles on
  // the opponent's rack, scoreless turns in a row, turns played so far.
  const int32_t *scalars;
} ObserverPositions;

// `count` moves, in any order. Each names its position by index.
typedef struct ObserverMoves {
  int count;
  const int32_t *position;     // [count] index into the positions
  const uint8_t *move_type;    // [count] OBSERVER_MOVE_*
  const uint8_t *row;          // [count] first square; 0 unless a placement
  const uint8_t *col;          // [count]
  const uint8_t *dir;          // [count] 0 across, 1 down
  const uint8_t *tiles_length; // [count] squares spanned, or tiles exchanged
  const uint8_t *tiles_played; // [count] tiles leaving the rack
  // [count][15] Placement: the letter put on each square, 0 for a square
  // played through. Exchange: the tiles, a blank being 0.
  const uint8_t *tiles;
  const uint8_t *tile_is_blank; // [count][15] 1 where that tile is a blank
  const int32_t *score;         // [count] points
  const uint8_t *leave_counts;  // [count][27] the rack left after the move
  const uint8_t *is_bingo;      // [count] 1 for a placement of seven tiles
} ObserverMoves;

// Returns NULL and sets *error (a static string) when the file cannot be used.
ObserverNet *observer_net_load(const char *path, const char **error);
void observer_net_free(ObserverNet *net);

// Scores every move: q_wp[i] is the win probability after move i and q_sp[i]
// the expected final spread in points, both for the player to move. Each
// array holds moves->count values. Returns 0 when memory runs out or a move
// names a position that is not there.
int observer_net_score(const ObserverNet *net, const ObserverPositions *pos,
                       const ObserverMoves *moves, float *q_wp, float *q_sp);

// The index, counted from `first`, of the placement in moves [first, last)
// that is the move played: same start, direction, length, letters and blanks.
// Returns -1 when there is none.
int observer_find_placement(const ObserverMoves *moves, int first, int last,
                            int row, int col, int dir, int tiles_length,
                            const uint8_t *tiles, const uint8_t *tile_is_blank);

// Counterfactual features 4 and 5 for one rack, from the scores of its
// `count` moves and the index `played` of the move actually played:
//   wp_regret = best q_wp - q_wp[played], limited to 0..1
//   sp_regret = (best q_sp - q_sp[played]) / 50, limited to 0..3
void observer_regret_features(const float *q_wp, const float *q_sp, int count,
                              int played, float *wp_regret, float *sp_regret);

#endif
