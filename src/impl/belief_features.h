// A port of ZeroBerry's (https://github.com/int3/zeroberry, by Jez Ng)
// belief network inputs: it follows ZeroBerry's Python (MIT License; see
// src/ent/belief_net.h) and was written with reference to its C engine
// adapter (csrc/, GPL-3.0-or-later), which builds the same inputs from MAGPIE.

#ifndef BELIEF_FEATURES_H
#define BELIEF_FEATURES_H

#include "../def/game_history_defs.h"
#include "../ent/belief_net.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include <stdbool.h>
#include <stdint.h>

// The inputs of ZeroBerry's opponent-rack belief network (belief_net.h),
// built from a game.
//
// The network guesses the tiles a player kept after a move, from what the
// other player, the observer, can see once the move is made. Everything here
// is public to the observer: the board, the observer's own rack, the scores,
// the moves made, and how many tiles are in the bag and on each rack. A
// player's rack is never read to build the inputs of a guess at it.
//
// A caller that plays through a game keeps a BeliefRecord:
//
//   belief_record_reset(&record, game);            at the first position
//   for each move:
//     belief_record_add_move(&record, game, move);  before it is played
//     (keep a copy of game if this move is to be guessed from)
//     play the move
//     belief_features_fill(features, &record, game_copy, game, hist_len,
//                          cf_dim, &input);
//
// belief_features_fill is only needed for the moves to guess from; the record
// needs every move of both players.

enum {
  BELIEF_BOARD_DIM = 15,
  // The first four counterfactual features come from move generation. A
  // network with more reads the rest from elsewhere; they are left at zero.
  BELIEF_MOVEGEN_CF = 4,
};

// What everyone at the table knows about a move.
typedef struct BeliefMove {
  int player_index;
  // GAME_EVENT_TILE_PLACEMENT_MOVE, GAME_EVENT_EXCHANGE or GAME_EVENT_PASS.
  game_event_t move_type;
  // Tiles placed or exchanged; 0 for a pass.
  int tiles_played;
  // In points.
  int score;
  // Tiles in the bag before the move.
  int bag_before;
  // Tiles of the mover's rack that stayed on it: what the network guesses.
  int num_kept;
  // Tiles of the mover's rack that went into the bag.
  int num_exchanged;
  // The tiles a placement took from the rack, by tile type, a blank as
  // tile 0 whatever it was played as.
  uint8_t placed[BELIEF_TILES];
  // The squares a placement filled, by row then column.
  uint8_t squares[BELIEF_SQUARES];
  // A placement as the move generator writes it, for finding it among the
  // moves of another rack: its first square, its direction (0 across, 1
  // down), the squares it spans and, for each of them, the letter put there
  // (1 to 26, or 0 for a square played through) and whether a blank was
  // played as it.
  int row;
  int col;
  int dir;
  int tiles_length;
  uint8_t tiles[BELIEF_BOARD_DIM];
  uint8_t tile_is_blank[BELIEF_BOARD_DIM];
} BeliefMove;

// The public record of a game so far.
typedef struct BeliefRecord {
  // Moves made: placements, exchanges and passes of both players.
  int num_moves;
  // Tiles in the bag and on each player's rack, counted from the moves, so
  // that they do not depend on which racks the caller's game knows.
  int bag_size;
  int rack_sizes[2];
  // The most recent move; meaningful once num_moves is above zero.
  BeliefMove last_move;
  // Each player's own moves as rows of network inputs, most recent first.
  float history[2][BELIEF_MAX_HIST][BELIEF_HIST_FEATS];
} BeliefRecord;

// Scratch space for the counterfactual move generation. Not shared between
// threads.
typedef struct BeliefFeatures BeliefFeatures;

BeliefFeatures *belief_features_create(void);
void belief_features_destroy(BeliefFeatures *features);

// Whether the network's fixed sizes are those of the game: a 15 by 15 board,
// racks of 7 and 27 tile types.
bool belief_features_supports_game(const Game *game);

// Starts a record at the position of game, from which every later move is
// added. Both racks are taken as full while the tiles off the board can fill
// them, as they are in a game played from its start; otherwise their sizes
// are the game's.
void belief_record_reset(BeliefRecord *record, const Game *game);

// Adds a move to the record. game is the position the move is made from, with
// the mover on turn; only its scores and player on turn are read. Call it
// before the move is played, for every placement, exchange and pass.
void belief_record_add_move(BeliefRecord *record, const Game *game,
                            const Move *move);

// Fills every input but the counterfactual features, which are zeroed, for a
// guess at what the player of the record's last move kept. game_after is the
// position after that move, with the observer on turn holding a rack the game
// knows in full. hist_len is the network's (belief_net_hist_len).
//
// Returns false, leaving the input unusable, when there is nothing to guess:
// no move in the record, a game the network does not fit, the mover on turn,
// a move that kept and exchanged no tiles, or unseen tiles that do not add up
// to the record's bag and rack (an observer's rack known only in part).
bool belief_features_fill_position(const BeliefRecord *record,
                                   const Game *game_after, int hist_len,
                                   BeliefNetInput *input);

// Fills the counterfactual features of an input that
// belief_features_fill_position has filled (its unseen tiles are read).
// game_before is the position the record's last move was made from, with its
// mover on turn; its board and lexicon are read, and not the mover's rack.
// cf_dim is the network's (belief_net_cf_dim): feature `feature_idx` of tile
// type `tile` is input->cf[tile * cf_dim + feature_idx].
//
// For a placement of 1 to 6 tiles, each tile type the observer cannot see is
// added in turn to the tiles placed, and every placement of that rack on the
// board before the move is generated. The features are, for that tile type:
//   0: how far the best score is above the score of the move
//   1: how many more tiles the longest play places
//   2: how many plays score more than the move
//   3: whether a move of 6 tiles had a play of all 7
// Other moves leave every feature zero.
void belief_features_fill_counterfactuals(BeliefFeatures *features,
                                          const BeliefRecord *record,
                                          const Game *game_before, int cf_dim,
                                          BeliefNetInput *input);

// Both of the above.
bool belief_features_fill(BeliefFeatures *features, const BeliefRecord *record,
                          const Game *game_before, const Game *game_after,
                          int hist_len, int cf_dim, BeliefNetInput *input);

#endif
