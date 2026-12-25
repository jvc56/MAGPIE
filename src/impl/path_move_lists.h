#ifndef PATH_MOVE_LISTS_H
#define PATH_MOVE_LISTS_H

#include "../def/board_defs.h"
#include "../def/game_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../ent/board.h"
#include "../ent/move.h"
#include "move_gen.h"
#include <stdbool.h>
#include <stdint.h>

enum {
  // The BOARD_DIM horizontal rows followed by the BOARD_DIM vertical columns,
  // in the order the endgame's MOVE_RECORD_ALL_SMALL generation emits them.
  PATH_MOVE_LISTS_NUM_LANES = 2 * BOARD_DIM,
  // Deepest search path the lists follow: a forced-pass bypass can precede
  // every negamax ply (a bypass never follows another bypass), so at most
  // 2 * plies moves reach a leaf, and a greedy playout of more than one move
  // then pushes up to MAX_SEARCH_DEPTH + 1 - plies more, stopping where the
  // path is full (see negamax_greedy_leaf_playout). The total is at most
  // 2 * MAX_SEARCH_DEPTH + 1; the rest is slack.
  PATH_MOVE_LISTS_MAX_PATH = 2 * MAX_SEARCH_DEPTH + 4,
};

// A multiset of tiles taken from one side's root rack, a bit per tile of that
// rack. The copies of a letter are taken lowest bit first, so each multiset
// has one set, and one multiset holds another exactly when its set does. A
// side draws no tiles during the search, so its racks and the tiles of its
// plays all have one.
typedef uint8_t RackTileSet;

// The numbering of a side's root rack's tiles behind its RackTileSets.
typedef struct RackTileBits {
  // The bits of each machine letter's copies, 0 for a letter not on the rack.
  RackTileSet of_letter[MAX_ALPHABET_SIZE];
  int count;
  // Per bit, its letter and how many copies of the letter have lower bits.
  MachineLetter letters[RACK_SIZE];
  uint8_t copy_idxs[RACK_SIZE];
} RackTileBits;

// The plays of a list that place one multiset of tiles (see
// path_move_lists_penalized_best_play): [begin, end) of by_tiles, by
// descending score. weight is the sum of their tiles' weights and top_score
// the score of the first.
typedef struct PathPlayGroup {
  RackTileSet used;
  int begin;
  int end;
  int weight;
  int top_score;
} PathPlayGroup;

// One materialized list: plays partitioned by lane (lane L spans
// [lane_begin[L], lane_begin[L + 1])), each play's placed tiles alongside as a
// set for the rack filter. The trailing pass of a generation is not
// stored; the consumer appends it.
typedef struct PathListSlot {
  SmallMove *moves;
  RackTileSet *used;
  int count;
  int capacity;
  int lane_begin[PATH_MOVE_LISTS_NUM_LANES + 1];
  // The plays by tiles placed and, among those of as many, by descending
  // score, each as its score above its index in moves: built when first asked
  // for (see path_move_lists_best_play_alone) and dropped when the list is
  // rebuilt. The plays of k tiles are [tiles_begin[k], tiles_begin[k + 1]).
  uint64_t *by_score;
  int by_score_capacity;
  bool by_score_valid;
  int tiles_begin[RACK_SIZE + 2];
  // Whether groups and by_tiles hold this list's plays (dropped when the list
  // is rebuilt), built with the tile weights by_tiles_weights.
  bool by_tiles_valid;
  // The plays by the tiles they place and, among those of the same tiles, by
  // descending score and then list order, each as its score above its index
  // in moves; its second half is scratch.
  uint64_t *by_tiles;
  uint16_t *group_ids;
  int by_tiles_capacity;
  PathPlayGroup *groups;
  int group_count;
  const int *by_tiles_weights;
} PathListSlot;

// The legal-play lists of both sides of an endgame search, maintained
// incrementally along the search path instead of regenerated from scratch at
// every node. A node's list is derived from the same side's list two moves
// up the path:
//
//   - lanes touched by neither intervening move (see the lane-influence
//     derivation in path_move_lists.c) carry over verbatim, filtered by a
//     rack sub-multiset test when the side's own intervening move consumed
//     tiles;
//   - in touched lanes, only the anchors whose plays can reach a square
//     either move changed (see move_lane_hits in path_move_lists.c) are
//     regenerated on the current board (generate_small_moves_in_lanes),
//     which also produces every newly enabled play; the other anchors' plays
//     carry over, filtered the same way. A play spanning no changed square
//     is unaffected, and is generated from the leftmost anchor in its span
//     on both boards, so the two sources are disjoint by construction and
//     merge into generation order by anchor, with no deduplication needed.
//
// The result is identical to a scratch generation, in the same order, so a
// consumer cannot tell the difference. The caller owns the discipline the
// derivation chain relies on: seed both sides' root lists, push every move
// made along the path (and pop it on unmake), and request moves_at only once
// every shallower position of the current path has been materialized the
// same way -- the natural shape of a depth-first search, where each node
// generates before descending. Slots are indexed by path length and
// overwritten freely as sibling subtrees revisit a depth.
// One lane's best plays for the side to move at the leaves under one parent
// (see path_move_lists_best_play): the best that uses the whole rack and the
// best that does not, kept apart because the go-out bonus a whole-rack play
// earns depends on which sibling's opponent rack it ends.
typedef struct LaneBestPlays {
  SmallMove whole_rack;
  SmallMove partial;
  bool has_whole_rack;
  bool has_partial;
} LaneBestPlays;

// The lanes that have a best play of one kind (whole-rack or partial), the
// highest-ranked play's first, ended by PATH_MOVE_LISTS_NUM_LANES, which is in
// no lane mask.
typedef struct LaneOrder {
  uint8_t lanes[PATH_MOVE_LISTS_NUM_LANES + 1];
} LaneOrder;

typedef struct PathMoveLists {
  // The numbering of each side's tiles (side 0 moves first at the root).
  RackTileBits tile_bits[2];
  PathListSlot roots[2];
  PathListSlot slots[PATH_MOVE_LISTS_MAX_PATH];
  // Lane-influence mask and PLAY-ness of the move made at each path index.
  uint64_t masks[PATH_MOVE_LISTS_MAX_PATH];
  bool played[PATH_MOVE_LISTS_MAX_PATH];
  // Per lane, the squares the move made at each path index changed for the
  // plays of that lane (bit c: column c of a row, row c of a column): a play
  // spanning none of them is unaffected by the move.
  uint32_t hits[PATH_MOVE_LISTS_MAX_PATH][PATH_MOVE_LISTS_NUM_LANES];
  int length;
  // Scratch for the lane regeneration: list count after each lane, the
  // squares changed since the parent list, the lane's anchors, and the
  // anchors regenerated.
  int lane_end[PATH_MOVE_LISTS_NUM_LANES];
  uint32_t lane_hits[PATH_MOVE_LISTS_NUM_LANES];
  uint32_t lane_anchors[PATH_MOVE_LISTS_NUM_LANES];
  uint32_t lane_generated[PATH_MOVE_LISTS_NUM_LANES];
  // A fresh stamp for every push (and root seeding), so the path prefix that
  // ends at a move is identified by that move's stamp: a prefix revisited
  // through a new push gets a new one.
  uint64_t stamps[PATH_MOVE_LISTS_MAX_PATH];
  uint64_t root_stamp;
  uint64_t next_stamp;
  // The stamp of the move that reached each slot's position when moves_at
  // last built that slot (see path_move_lists_slot_is_current).
  uint64_t slot_stamps[PATH_MOVE_LISTS_MAX_PATH];
  // Per-lane best plays shared by sibling positions, one cache per path
  // length (so a node and its children keep theirs): at length L they are
  // valid below the prefix stamped sibling_stamp[L], for the lanes in
  // sibling_valid[L]. The orders hold those lanes, so that a leaf finds its
  // best shared play at the first lane its own move left alone.
  LaneBestPlays sibling_lanes[PATH_MOVE_LISTS_MAX_PATH]
                             [PATH_MOVE_LISTS_NUM_LANES];
  LaneOrder sibling_whole_rack_order[PATH_MOVE_LISTS_MAX_PATH];
  LaneOrder sibling_partial_order[PATH_MOVE_LISTS_MAX_PATH];
  uint64_t sibling_valid[PATH_MOVE_LISTS_MAX_PATH];
  uint64_t sibling_stamp[PATH_MOVE_LISTS_MAX_PATH];
} PathMoveLists;

PathMoveLists *path_move_lists_create(void);
void path_move_lists_destroy(PathMoveLists *lists);

// Forget the path; the root lists stay until re-seeded.
void path_move_lists_reset(PathMoveLists *lists);

// Seed side `side`'s list on the root board (side 0 moves first at the root)
// from `move_list`, a MOVE_RECORD_ALL_SMALL generation for `rack`, the side's
// rack there, ending in its pass. The lists tell the side's tiles apart by this
// rack, so every rack it holds later on the path must be part of it.
void path_move_lists_set_root(PathMoveLists *lists, int side, const Rack *rack,
                              const MoveList *move_list);

// Per lane, the squares of `board` that hold a tile or a brick, written to the
// PATH_MOVE_LISTS_NUM_LANES entries of `blocked` (bit c: column c of a row,
// row c of a column).
void path_move_lists_read_blocked(const Board *board, uint32_t *blocked);

// Record `move` as the next move along the path. `blocked` is what
// path_move_lists_read_blocked gives for the board before the move.
void path_move_lists_push(PathMoveLists *lists, const uint32_t *blocked,
                          const Move *move);
void path_move_lists_pop(PathMoveLists *lists);

// The side-to-move's plays at the current path position (length >= 1),
// excluding the pass. `args` describes the MOVE_RECORD_ALL_SMALL generation a
// scratch path would run here; its game supplies the board and rack and its
// move_list is scratch space. The returned pointer is valid until the next
// call at the same or a shallower path length.
int path_move_lists_moves_at(PathMoveLists *lists, const MoveGenArgs *args,
                             const SmallMove **out_moves);

// Stores `move_list`, a MOVE_RECORD_ALL_SMALL generation at the current path
// position (length >= 1) ending in its pass, as that position's list: what
// path_move_lists_moves_at would build there, so later positions can derive
// from it.
void path_move_lists_set_current(PathMoveLists *lists,
                                 const MoveList *move_list);

// Whether the slot of path length `length` (>= 1) holds the list of the
// current path's position there: moves_at has built it since the move that
// reached that position was pushed. A node that searched its children without
// building its own list (best_play only) leaves it stale.
static inline bool path_move_lists_slot_is_current(const PathMoveLists *lists,
                                                   int length) {
  return lists->slot_stamps[length] == lists->stamps[length - 1];
}

// The stamp of the current path's prefix of length `length` (at most
// lists->length): the stamp of the push that ended it, or of the root lists
// for the empty prefix. A prefix reached again through a new push gets a new
// stamp, so a stamp identifies one visit to one position.
static inline uint64_t path_move_lists_prefix_stamp(const PathMoveLists *lists,
                                                    int length) {
  return length == 0 ? lists->root_stamp : lists->stamps[length - 1];
}

// The lanes the last pushed move touched (lists->length >= 1). In each,
// path_move_lists_last_move_hits gives the squares that move changed for the
// lane's plays (see move_lane_hits in path_move_lists.c): a play spanning none
// of them is a play on the board before the move and after it alike.
static inline uint64_t
path_move_lists_last_move_lanes(const PathMoveLists *lists) {
  return lists->masks[lists->length - 1];
}

static inline const uint32_t *
path_move_lists_last_move_hits(const PathMoveLists *lists) {
  return lists->hits[lists->length - 1];
}

// The lanes path_move_lists_moves_at / path_move_lists_best_play would
// regenerate at the current path position (length >= 1): the union of the last
// two pushed moves' lane-influence masks. Zero means nothing is regenerated.
static inline uint64_t
path_move_lists_pending_lanes(const PathMoveLists *lists) {
  uint64_t pending = lists->masks[lists->length - 1];
  if (lists->length >= 2) {
    pending |= lists->masks[lists->length - 2];
  }
  return pending;
}

// The single best play of the list moves_at would return, found without
// materializing that list. Sibling leaves (the same path but for the last
// move) share every lane that last move leaves alone, along with the rack of
// the side to move, so those lanes' best plays are found once per parent and
// kept in sibling_lanes: their plays are scanned in place in the side's list
// two moves up (through the rack sub-multiset filter), except in the lanes that
// move touched, whose anchors that can reach a square it changed are
// regenerated instead, as in moves_at. Their best play is the incumbent that a
// MOVE_RECORD_BEST_SMALL generation over the last move's lanes is shadow-pruned
// against (generate_best_small_move_in_lanes), so most of those lanes' plays
// are never enumerated. A play ranks by score plus the go-out bonus when it
// uses the whole rack, ties going to the larger tiny_move, as in
// MOVE_RECORD_BEST_SMALL. `best_small_args` is the MOVE_RECORD_BEST_SMALL
// generation a scratch path would run here (its best_small_out_bonus is the
// go-out bonus; its move_list is scratch space, large enough for every play of
// the regenerated lanes). Returns false iff the side has no play, where the
// caller plays the pass. Nothing is stored in the slot of the current length,
// so a later call at length + 2 must not rely on it (use moves_at where that
// happens); every shallower slot is read, under the same discipline as
// moves_at.
bool path_move_lists_best_play(PathMoveLists *lists,
                               const MoveGenArgs *best_small_args,
                               SmallMove *out_best);

// path_move_lists_best_play for a position that shares its lanes with no
// sibling (the leaf under a first reply, whose parent searches no other move,
// and every later step of a greedy playout): the same play, found without the
// per-lane bests the siblings would share. Unlike path_move_lists_best_play it
// does not need the side's list two moves up: it reads the nearest list of the
// side to move that is built, up the path (down to its root list), in
// descending score order, stopping at the first of its plays that still
// stands, and the lanes touched by the moves made since that list are
// generated against that play. Nothing is stored in the slot of the current
// length.
bool path_move_lists_best_play_alone(PathMoveLists *lists,
                                     const MoveGenArgs *best_small_args,
                                     SmallMove *out_best);

// The play of the list moves_at would return here that scores highest less a
// penalty for the tiles it places, the first such in the list's order, found
// without building the list. The penalty is the sum of the placed tiles'
// `tile_weights` (by machine letter, a designated blank counting as the
// blank) times `scale`, truncated to an integer. The plays are read from the
// nearest list of the side to move that is built, up the path (down to its
// root list), grouped by the tiles they place: a group whose tiles the rack no
// longer holds is skipped whole, and the others are read by descending score
// up to their first play that stands. The anchors that can reach a square
// changed since that list are regenerated (`args` as for moves_at). Returns
// false iff the side has no play, and otherwise sets *out_best and its
// penalized score *out_adjusted. Nothing is stored in the slot of the current
// length.
bool path_move_lists_penalized_best_play(PathMoveLists *lists,
                                         const MoveGenArgs *args,
                                         const int *tile_weights, float scale,
                                         SmallMove *out_best,
                                         int *out_adjusted);

// The tile types among `wanted` (a bit per machine letter, the blank's bit 0)
// that the plays of one side still standing at the current path position
// place. The side is the one to move there (`side_is_on_turn`) or the other
// one, and `rack` is its rack there. The plays are read from the nearest list
// of that side up the path that is built, down to its root list: one stands
// when the rack still holds its tiles and it spans no square a move made
// since has changed for its lane. `touched` and the PATH_MOVE_LISTS_NUM_LANES
// entries of `hits` get those moves' lanes and squares, so the side's plays
// here are the standing ones and those that
// generate_tiles_played_in_lanes(args, *touched, hits) finds.
uint64_t path_move_lists_standing_tile_types(const PathMoveLists *lists,
                                             bool side_is_on_turn,
                                             const Rack *rack, uint64_t wanted,
                                             uint64_t *touched, uint32_t *hits);

// Per lane, the squares `small_move` would change for the lane's plays if
// played on the board that `blocked` (see path_move_lists_read_blocked)
// describes (see move_lane_hits in path_move_lists.c), written to the
// PATH_MOVE_LISTS_NUM_LANES entries of `hits`: a play spanning none of its
// lane's is a play after the move too, score included. Returns the lanes with
// any.
uint64_t path_move_lists_move_hits(const uint32_t *blocked,
                                   const SmallMove *small_move, uint32_t *hits);

// The best plays of every lane for the side that replies to the side to move,
// on the current board: what path_move_lists_best_play shares among the
// positions one move below this one, found here before any of those moves is
// made (and left for those positions to use). `reply_args` is the
// MOVE_RECORD_BEST_SMALL generation the replying side would run, its game
// holding that side on turn for the length of the call. Returns NULL when the
// replying side's list at its last turn, one move up the path, is not built
// (or a reply would be past the longest path), and the
// PATH_MOVE_LISTS_NUM_LANES lanes otherwise, valid until the next call to
// either function one move below.
const LaneBestPlays *
path_move_lists_reply_lane_bests(PathMoveLists *lists,
                                 const MoveGenArgs *reply_args);

// What path_move_lists_reply_lane_bests returns, found without the lists:
// each lane's best plays among `move_list`, a MOVE_RECORD_ALL_SMALL generation
// for a side holding `side_to_move_tiles` tiles, written to the
// PATH_MOVE_LISTS_NUM_LANES entries of `lanes`.
void path_move_lists_lane_bests_of_list(const MoveList *move_list,
                                        int side_to_move_tiles,
                                        LaneBestPlays *lanes);

#endif
