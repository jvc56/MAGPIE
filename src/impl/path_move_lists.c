#include "path_move_lists.h"

#include "../def/board_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/rack_defs.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../util/io_util.h"
#include "move_gen.h"
#include "move_gen_base.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static_assert(PATH_MOVE_LISTS_NUM_LANES <= 64,
              "lane masks are 64-bit; BOARD_DIM must be at most 32");
static_assert(RACK_SIZE <= 8, "a RackTileSet has a bit per tile of a rack");
static_assert(RACK_SIZE <= SMALL_MOVE_MAX_TILES,
              "a small move holds every tile of a rack");

enum {
  PATH_MOVE_LISTS_INITIAL_CAPACITY = 1024,
  // slot_order_by_score counts scores below this into a bucket each.
  PATH_MOVE_LISTS_SCORE_BUCKETS = 512,
  // A list's plays come from one rack, so they place at most this many
  // different multisets of tiles.
  PATH_MOVE_LISTS_MAX_GROUPS = 1 << RACK_SIZE,
};

// Every square of a lane.
static const uint32_t LANE_SQUARES =
    BOARD_DIM >= 32 ? ~(uint32_t)0 : ((uint32_t)1 << BOARD_DIM) - 1;

static void rack_tile_bits_init(RackTileBits *tile_bits, const Rack *rack) {
  memset(tile_bits, 0, sizeof(*tile_bits));
  const int dist_size = rack_get_dist_size(rack);
  for (int ml = 0; ml < dist_size; ml++) {
    const int number_of_ml = rack_get_letter(rack, (MachineLetter)ml);
    for (int copy_idx = 0; copy_idx < number_of_ml; copy_idx++) {
      const int bit = tile_bits->count++;
      assert(bit < RACK_SIZE);
      tile_bits->of_letter[ml] |= (RackTileSet)(1U << bit);
      tile_bits->letters[bit] = (MachineLetter)ml;
      tile_bits->copy_idxs[bit] = (uint8_t)copy_idx;
    }
  }
}

static RackTileSet rack_tile_set(const RackTileBits *tile_bits,
                                 const Rack *rack) {
  unsigned int tiles = 0;
  for (int bit = 0; bit < tile_bits->count; bit++) {
    const unsigned int held = rack_get_letter(rack, tile_bits->letters[bit]) >
                              tile_bits->copy_idxs[bit];
    tiles |= held << bit;
  }
  return (RackTileSet)tiles;
}

// The rack tiles a small move places: a blank-designated tile counts as a
// blank.
static inline RackTileSet small_move_tile_set(const RackTileBits *tile_bits,
                                              const SmallMove *small_move) {
  unsigned int tiles = 0;
  const int tiles_played = small_move_get_tiles_played(small_move);
  for (int tile_idx = 0; tile_idx < tiles_played; tile_idx++) {
    const MachineLetter ml = small_move_tile_is_blank(small_move, tile_idx)
                                 ? BLANK_MACHINE_LETTER
                                 : small_move_get_tile(small_move, tile_idx);
    // The letter's copies not taken yet, of which the lowest is taken.
    const unsigned int copies = tile_bits->of_letter[ml] & ~tiles;
    assert(copies != 0);
    tiles |= copies & (0U - copies);
  }
  return (RackTileSet)tiles;
}

static inline bool rack_tile_set_holds(RackTileSet avail, RackTileSet used) {
  return (used & ~(unsigned int)avail) == 0;
}

// The lane of a small move in the generation order: horizontal plays live in
// their row's lane, vertical plays in their column's lane after all rows.
// tiny_move keeps the true board coordinates of the first square (bits 6-10
// the row, bits 1-5 the column) for both directions.
static inline int lane_of_small_move(const SmallMove *small_move) {
  return small_move_is_vertical(small_move)
             ? BOARD_DIM + small_move_get_col_start(small_move)
             : small_move_get_row_start(small_move);
}

// The squares of a lane, and those next to them along it.
static inline uint32_t with_neighbours(uint32_t squares) {
  return (squares | (squares << 1) | (squares >> 1)) & LANE_SQUARES;
}

// Adds the square at `position` of `lane` to the hits.
static inline void add_hit(uint32_t *hits, uint64_t *touched, int lane,
                           int position) {
  hits[lane] |= UINT32_C(1) << position;
  *touched |= (uint64_t)1 << lane;
}

// Adds the hits of the walks both ways along a lane from the squares from
// `lowest` to `highest`: each ends on the first square not in `blocked`, if
// the lane has one, a hit at `position` of the lane that crosses it there,
// `cross_lanes` being the first of those.
static inline void add_walk_end_hits(uint32_t *hits, uint64_t *touched,
                                     uint32_t blocked, int lowest, int highest,
                                     int cross_lanes, int position) {
  const uint32_t open = ~blocked & LANE_SQUARES;
  const uint32_t open_below = open & ((UINT32_C(1) << lowest) - 1);
  const uint32_t open_above = open & ~((UINT32_C(2) << highest) - 1);
  if (open_below != 0) {
    add_hit(hits, touched, cross_lanes + highest_set_bit_index(open_below),
            position);
  }
  if (open_above != 0) {
    add_hit(hits, touched, cross_lanes + lowest_set_bit_index(open_above),
            position);
  }
}

// Per lane, the squares whose change can affect a play of that lane when a
// move's tiles land on the squares `placed` of `lane`, written to `hits`;
// returns the lanes with any -- the lane-touch set. `blocked` holds, per lane,
// the squares with a tile or a brick before the move.
//
// Derivation: a placed cell p affects exactly (a) plays whose span holds p or
// ends next to p in p's row or column, where the word now runs into p, and
// (b) plays placing a tile on the first empty cell reached from p in each of
// the four directions by walking through pre-existing tiles -- in-line, that
// cell's plays run through p's run and so end next to p or hold it; across,
// the cell whose cross-word p's run rewrites, which a play of the lane through
// that cell fills. So p and its two neighbours are hits in p's row and
// column, and each walk's end cell a hit in the lane across the walk.
// Every newly enabled play spans a hit too, since it must play through p or
// place on such a cell. A play spanning no hit keeps its squares, its ends,
// its cross-words and its anchors, so it carries over verbatim, score
// included.
//
// Along the move, a walk that meets another of its tiles ends on a square that
// is a hit already, so only the walks off its two ends are left.
static uint64_t move_lane_hits(const uint32_t *blocked, int lane,
                               uint32_t placed, uint32_t *hits) {
  memset(hits, 0, PATH_MOVE_LISTS_NUM_LANES * sizeof(uint32_t));
  if (placed == 0) {
    return 0;
  }
  // The first of the lanes that run along the move, and of those across it.
  const int along = lane < BOARD_DIM ? 0 : BOARD_DIM;
  const int across = BOARD_DIM - along;
  const int line = lane - along;
  const uint32_t line_hits = with_neighbours(UINT32_C(1) << line);
  uint64_t touched = ((uint64_t)1 << lane) | ((uint64_t)placed << across);
  hits[lane] = with_neighbours(placed);
  for (uint32_t rest = placed; rest != 0; rest &= rest - 1) {
    const int position = lowest_set_bit_index(rest);
    hits[across + position] = line_hits;
    add_walk_end_hits(hits, &touched, blocked[across + position], line, line,
                      along, position);
  }
  add_walk_end_hits(hits, &touched, blocked[lane], lowest_set_bit_index(placed),
                    highest_set_bit_index(placed), across, line);
  return touched;
}

// The `length` lane positions from `start` on.
static inline uint32_t lane_span(int start, int length) {
  const uint32_t squares =
      length >= 32 ? ~(uint32_t)0 : ((uint32_t)1 << length) - 1;
  return squares << start;
}

// The lane positions a small move spans, through tiles included.
static inline uint32_t small_move_span(const SmallMove *small_move) {
  return lane_span(small_move_is_vertical(small_move)
                       ? small_move_get_row_start(small_move)
                       : small_move_get_col_start(small_move),
                   small_move_get_play_length(small_move));
}

// The anchor a play is generated from: the leftmost anchor in its span, the
// lowest bit of span & anchors, which a legal play always has.
static inline int span_anchor(uint32_t span, uint32_t anchors) {
  uint32_t spanned_anchors = span & anchors;
  assert(spanned_anchors != 0);
#if defined(__has_builtin) && __has_builtin(__builtin_ctz)
  return __builtin_ctz(spanned_anchors);
#else
  int index = 0;
  while ((spanned_anchors & 1U) == 0) {
    spanned_anchors >>= 1U;
    index++;
  }
  return index;
#endif
}

static void slot_reserve(PathListSlot *slot, int needed) {
  if (slot->capacity >= needed) {
    return;
  }
  int capacity = slot->capacity;
  if (capacity < PATH_MOVE_LISTS_INITIAL_CAPACITY) {
    capacity = PATH_MOVE_LISTS_INITIAL_CAPACITY;
  }
  while (capacity < needed) {
    capacity *= 2;
  }
  slot->moves =
      realloc_or_die(slot->moves, (size_t)capacity * sizeof(SmallMove));
  slot->used =
      realloc_or_die(slot->used, (size_t)capacity * sizeof(RackTileSet));
  slot->capacity = capacity;
}

// The end of a list being built, held apart from its PathListSlot so the
// compiler keeps it in registers. A store of a play may alias the slot's int
// fields, so appending through the slot reloads its count and arrays after
// every play.
typedef struct SlotWriter {
  SmallMove *moves;
  RackTileSet *used;
  int count;
} SlotWriter;

static inline void writer_append(SlotWriter *writer,
                                 const SmallMove *small_move,
                                 RackTileSet used) {
  writer->moves[writer->count] = *small_move;
  writer->used[writer->count] = used;
  writer->count++;
}

// Rebuild `slot` from `move_list`, a full generation in lane order ending in
// its pass, which is dropped.
static void slot_fill_from_move_list(PathListSlot *slot,
                                     const RackTileBits *tile_bits,
                                     const MoveList *move_list) {
  int count = move_list->count;
  assert(count > 0 && small_move_is_pass(move_list->small_moves[count - 1]));
  count--;
  slot_reserve(slot, count);
  SlotWriter writer = {slot->moves, slot->used, 0};
  int lane = 0;
  slot->lane_begin[0] = 0;
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const SmallMove *small_move = move_list->small_moves[move_idx];
    const int move_lane = lane_of_small_move(small_move);
    assert(move_lane >= lane);
    while (lane < move_lane) {
      slot->lane_begin[++lane] = move_idx;
    }
    writer_append(&writer, small_move,
                  small_move_tile_set(tile_bits, small_move));
  }
  slot->count = writer.count;
  slot->by_score_valid = false;
  slot->by_tiles_valid = false;
  while (lane < PATH_MOVE_LISTS_NUM_LANES) {
    slot->lane_begin[++lane] = count;
  }
}

// Where a lane's merge stands after appending regenerated plays: the list's
// count, and the index and anchor of the next regenerated play (BOARD_DIM past
// the last).
typedef struct RegenFlush {
  int count;
  int regen_idx;
  int regen_anchor;
} RegenFlush;

// Appends the regenerated plays of `move_list` from `regen_idx`, whose anchor
// is below `anchor`, up to the first whose anchor is not, to the list `moves`
// and `used` of `count` plays. It runs once per run of regenerated plays, and
// is out of line for slot_merge_lane's loop over the parent's plays: inlined
// there, it left GCC too few registers, and the loop kept its pointers on the
// stack. It takes the list's arrays and count, not its SlotWriter, so that the
// writer stays in registers (see SlotWriter).
static __attribute__((noinline)) RegenFlush append_regenerated_below(
    SmallMove *moves, RackTileSet *used, int count, const MoveList *move_list,
    int regen_idx, int regen_end, int anchor, uint32_t anchors,
    const RackTileBits *tile_bits) {
  int regen_anchor;
  do {
    const SmallMove *regenerated = move_list->small_moves[regen_idx];
    moves[count] = *regenerated;
    used[count] = small_move_tile_set(tile_bits, regenerated);
    count++;
    regen_idx++;
    regen_anchor =
        regen_idx < regen_end
            ? span_anchor(small_move_span(move_list->small_moves[regen_idx]),
                          anchors)
            : BOARD_DIM;
  } while (regen_anchor < anchor);
  return (RegenFlush){count, regen_idx, regen_anchor};
}

// Appends lane `lane` of `out`: `parent`'s plays that span no square in `hit`
// and whose anchors (among `anchors`) are not in `generated`, filtered
// against `avail` iff `filter`, merged by anchor with the regenerated plays
// [regen_begin, regen_end) of `move_list`. Both sources list their plays by
// ascending anchor, so the merge is in generation order.
static void slot_merge_lane(SlotWriter *out, const PathListSlot *parent,
                            int lane, uint32_t hit, uint32_t anchors,
                            uint32_t generated, bool filter, RackTileSet avail,
                            const RackTileBits *tile_bits,
                            const MoveList *move_list, int regen_begin,
                            int regen_end) {
  int regen_idx = regen_begin;
  if (generated != anchors) {
    // The anchor of the next regenerated play, BOARD_DIM past the last.
    int regen_anchor =
        regen_idx < regen_end
            ? span_anchor(small_move_span(move_list->small_moves[regen_idx]),
                          anchors)
            : BOARD_DIM;
    const SmallMove *parent_moves = parent->moves;
    const RackTileSet *parent_used = parent->used;
    const int lane_end = parent->lane_begin[lane + 1];
    for (int move_idx = parent->lane_begin[lane]; move_idx < lane_end;
         move_idx++) {
      const SmallMove *small_move = &parent_moves[move_idx];
      const uint32_t span = small_move_span(small_move);
      if ((span & hit) != 0) {
        continue;
      }
      const int anchor = span_anchor(span, anchors);
      // The regenerated plays before this anchor go first even if this play
      // is dropped: the next play kept has an anchor no smaller, so the order
      // is the same.
      if (regen_anchor < anchor) {
        const RegenFlush flush = append_regenerated_below(
            out->moves, out->used, out->count, move_list, regen_idx, regen_end,
            anchor, anchors, tile_bits);
        out->count = flush.count;
        regen_idx = flush.regen_idx;
        regen_anchor = flush.regen_anchor;
      }
      // Without a branch, as slot_rebuild filters: the play is written to the
      // next free slot, which the reservation holds, and kept by counting it.
      const int keep =
          (((generated >> anchor) & 1) == 0) &
          ((!filter) | rack_tile_set_holds(avail, parent_used[move_idx]));
      out->moves[out->count] = *small_move;
      out->used[out->count] = parent_used[move_idx];
      out->count += keep;
    }
  }
  for (; regen_idx < regen_end; regen_idx++) {
    const SmallMove *regenerated = move_list->small_moves[regen_idx];
    writer_append(out, regenerated,
                  small_move_tile_set(tile_bits, regenerated));
  }
}

// Derive `out` from `parent`: the `touched` lanes merge `parent`'s plays with
// `move_list`'s, whose lane L occupies [lane_end[L - 1], lane_end[L])
// (0 for L == 0), by `lists`'s lane scratch (see slot_merge_lane); the rest
// carry over from `parent`. Filtered against `avail` iff `filter`.
static void slot_rebuild(PathListSlot *out, const PathListSlot *parent,
                         uint64_t touched, bool filter, RackTileSet avail,
                         const RackTileBits *tile_bits,
                         const MoveList *move_list,
                         const PathMoveLists *lists) {
  slot_reserve(out, parent->count + move_list->count);
  SlotWriter writer = {out->moves, out->used, 0};
  const SmallMove *parent_moves = parent->moves;
  const RackTileSet *parent_used = parent->used;
  int regen_begin = 0;
  for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
    out->lane_begin[lane] = writer.count;
    const int begin = parent->lane_begin[lane];
    const int end = parent->lane_begin[lane + 1];
    if ((touched >> lane) & 1) {
      slot_merge_lane(&writer, parent, lane, lists->lane_hits[lane],
                      lists->lane_anchors[lane], lists->lane_generated[lane],
                      filter, avail, tile_bits, move_list, regen_begin,
                      lists->lane_end[lane]);
      regen_begin = lists->lane_end[lane];
    } else if (filter) {
      // Without a branch: every play is written to the next free slot, which
      // the reservation holds, and kept by counting it.
      for (int move_idx = begin; move_idx < end; move_idx++) {
        writer.moves[writer.count] = parent_moves[move_idx];
        writer.used[writer.count] = parent_used[move_idx];
        writer.count +=
            rack_tile_set_holds(avail, parent_used[move_idx]) ? 1 : 0;
      }
    } else if (end > begin) {
      memcpy(writer.moves + writer.count, parent_moves + begin,
             (size_t)(end - begin) * sizeof(SmallMove));
      memcpy(writer.used + writer.count, parent_used + begin,
             (size_t)(end - begin) * sizeof(RackTileSet));
      writer.count += end - begin;
    }
  }
  out->count = writer.count;
  out->by_score_valid = false;
  out->by_tiles_valid = false;
  out->lane_begin[PATH_MOVE_LISTS_NUM_LANES] = writer.count;
}

// Builds slot->by_score: a counting sort by score, then a stable split by
// tiles placed.
static void slot_order_by_score(PathListSlot *slot) {
  if (slot->by_score_capacity < slot->capacity) {
    // The second half is the sort's scratch.
    slot->by_score = realloc_or_die(slot->by_score, 2 * (size_t)slot->capacity *
                                                        sizeof(uint64_t));
    slot->by_score_capacity = slot->capacity;
  }
  const int count = slot->count;
  const SmallMove *moves = slot->moves;
  uint64_t *by_score = slot->by_score;
  // A slot that never held a play has no buffer, and NULL + 0 is undefined.
  uint64_t *scratch =
      by_score == NULL ? NULL : by_score + slot->by_score_capacity;
  int score_begin[PATH_MOVE_LISTS_SCORE_BUCKETS + 1] = {0};
  int next[RACK_SIZE + 2] = {0};
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const int score = small_move_get_score(&moves[move_idx]);
    // Descending: the highest score takes the first bucket.
    const int bucket = score >= PATH_MOVE_LISTS_SCORE_BUCKETS
                           ? 0
                           : PATH_MOVE_LISTS_SCORE_BUCKETS - 1 - score;
    score_begin[bucket + 1]++;
    next[small_move_get_tiles_played(&moves[move_idx]) + 1]++;
  }
  for (int bucket = 1; bucket <= PATH_MOVE_LISTS_SCORE_BUCKETS; bucket++) {
    score_begin[bucket] += score_begin[bucket - 1];
  }
  slot->tiles_begin[0] = 0;
  for (int tiles = 1; tiles <= RACK_SIZE + 1; tiles++) {
    next[tiles] += next[tiles - 1];
    slot->tiles_begin[tiles] = next[tiles];
  }
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const int score = small_move_get_score(&moves[move_idx]);
    const int bucket = score >= PATH_MOVE_LISTS_SCORE_BUCKETS
                           ? 0
                           : PATH_MOVE_LISTS_SCORE_BUCKETS - 1 - score;
    scratch[score_begin[bucket]++] =
        ((uint64_t)score << 32) | (uint64_t)(uint32_t)move_idx;
  }
  // The plays at or above the last bucket's score share its first bucket:
  // put them in order among themselves. There are none in an endgame.
  const int overflow = score_begin[0];
  for (int key_idx = 1; key_idx < overflow; key_idx++) {
    const uint64_t key = scratch[key_idx];
    int place = key_idx;
    while (place > 0 && scratch[place - 1] < key) {
      scratch[place] = scratch[place - 1];
      place--;
    }
    scratch[place] = key;
  }
  for (int key_idx = 0; key_idx < count; key_idx++) {
    const uint64_t key = scratch[key_idx];
    by_score[next[small_move_get_tiles_played(&moves[(uint32_t)key])]++] = key;
  }
  slot->by_score_valid = true;
}

// The sum of `tile_weights` over the tiles counted in `used`.
static int rack_tile_set_weight(const RackTileBits *tile_bits, RackTileSet used,
                                const int *tile_weights) {
  int weight = 0;
  for (int bit = 0; bit < tile_bits->count; bit++) {
    if (((used >> bit) & 1) != 0) {
      weight += tile_weights[tile_bits->letters[bit]];
    }
  }
  return weight;
}

// The sum of `tile_weights` over the tiles a small move places, a designated
// blank counting as the blank.
static inline int small_move_weight(const SmallMove *small_move,
                                    const int *tile_weights) {
  int weight = 0;
  for (int tile_idx = 0; tile_idx < SMALL_MOVE_MAX_TILES; tile_idx++) {
    const MachineLetter tile = small_move_get_tile(small_move, tile_idx);
    if (tile == 0) {
      break;
    }
    weight += tile_weights[small_move_tile_is_blank(small_move, tile_idx)
                               ? BLANK_MACHINE_LETTER
                               : tile];
  }
  return weight;
}

// Builds slot->groups and slot->by_tiles: the plays grouped by the tiles they
// place, the groups in the order the list first shows them, and each group's
// plays by descending score and then list order.
static void slot_group_by_tiles(PathListSlot *slot,
                                const RackTileBits *tile_bits,
                                const int *tile_weights) {
  if (slot->by_tiles_capacity < slot->capacity) {
    slot->by_tiles = realloc_or_die(slot->by_tiles, 2 * (size_t)slot->capacity *
                                                        sizeof(uint64_t));
    slot->group_ids = realloc_or_die(slot->group_ids,
                                     (size_t)slot->capacity * sizeof(uint16_t));
    slot->by_tiles_capacity = slot->capacity;
  }
  if (slot->groups == NULL) {
    slot->groups =
        malloc_or_die(PATH_MOVE_LISTS_MAX_GROUPS * sizeof(PathPlayGroup));
  }
  const int count = slot->count;
  const SmallMove *moves = slot->moves;
  const RackTileSet *used = slot->used;
  uint64_t *by_tiles = slot->by_tiles;
  // A slot that never held a play has no buffer, and NULL + 0 is undefined.
  uint64_t *scratch =
      by_tiles == NULL ? NULL : by_tiles + slot->by_tiles_capacity;
  uint16_t *group_ids = slot->group_ids;
  PathPlayGroup *groups = slot->groups;
  // The group of each set of tiles, or -1.
  int16_t table[PATH_MOVE_LISTS_MAX_GROUPS];
  memset(table, -1, sizeof(table));
  int score_begin[PATH_MOVE_LISTS_SCORE_BUCKETS + 1] = {0};
  int group_count = 0;
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const RackTileSet tiles = used[move_idx];
    if (table[tiles] < 0) {
      table[tiles] = (int16_t)group_count;
      groups[group_count].used = tiles;
      groups[group_count].end = 0;
      group_count++;
    }
    const int group_idx = table[tiles];
    group_ids[move_idx] = (uint16_t)group_idx;
    // The group's size, until the groups are laid out below.
    groups[group_idx].end++;
    const int score = small_move_get_score(&moves[move_idx]);
    const int bucket = score >= PATH_MOVE_LISTS_SCORE_BUCKETS
                           ? 0
                           : PATH_MOVE_LISTS_SCORE_BUCKETS - 1 - score;
    score_begin[bucket + 1]++;
  }
  for (int bucket = 1; bucket <= PATH_MOVE_LISTS_SCORE_BUCKETS; bucket++) {
    score_begin[bucket] += score_begin[bucket - 1];
  }
  const int overflow = score_begin[1];
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const int score = small_move_get_score(&moves[move_idx]);
    const int bucket = score >= PATH_MOVE_LISTS_SCORE_BUCKETS
                           ? 0
                           : PATH_MOVE_LISTS_SCORE_BUCKETS - 1 - score;
    scratch[score_begin[bucket]++] =
        ((uint64_t)score << 32) | (uint64_t)(uint32_t)move_idx;
  }
  // The plays at or above the last bucket's score share its first bucket, in
  // list order: put them by descending score, keeping that order among equal
  // scores. There are none in an endgame.
  for (int key_idx = 1; key_idx < overflow; key_idx++) {
    const uint64_t key = scratch[key_idx];
    int place = key_idx;
    while (place > 0 && (scratch[place - 1] >> 32) < (key >> 32)) {
      scratch[place] = scratch[place - 1];
      place--;
    }
    scratch[place] = key;
  }
  int next[PATH_MOVE_LISTS_MAX_GROUPS];
  int group_begin = 0;
  for (int group_idx = 0; group_idx < group_count; group_idx++) {
    PathPlayGroup *group = &groups[group_idx];
    next[group_idx] = group_begin;
    group->begin = group_begin;
    group_begin += group->end;
    group->end = group_begin;
    group->weight = rack_tile_set_weight(tile_bits, group->used, tile_weights);
  }
  for (int key_idx = 0; key_idx < count; key_idx++) {
    const uint64_t key = scratch[key_idx];
    by_tiles[next[group_ids[(uint32_t)key]]++] = key;
  }
  for (int group_idx = 0; group_idx < group_count; group_idx++) {
    groups[group_idx].top_score =
        (int)(by_tiles[groups[group_idx].begin] >> 32);
  }
  slot->group_count = group_count;
  slot->by_tiles_weights = tile_weights;
  slot->by_tiles_valid = true;
}

PathMoveLists *path_move_lists_create(void) {
  PathMoveLists *lists = calloc_or_die(1, sizeof(PathMoveLists));
  return lists;
}

static void slot_free(PathListSlot *slot) {
  free(slot->moves);
  free(slot->used);
  free(slot->by_score);
  free(slot->by_tiles);
  free(slot->group_ids);
  free(slot->groups);
}

void path_move_lists_destroy(PathMoveLists *lists) {
  if (!lists) {
    return;
  }
  slot_free(&lists->roots[0]);
  slot_free(&lists->roots[1]);
  for (int slot_idx = 0; slot_idx < PATH_MOVE_LISTS_MAX_PATH; slot_idx++) {
    slot_free(&lists->slots[slot_idx]);
  }
  free(lists);
}

void path_move_lists_reset(PathMoveLists *lists) { lists->length = 0; }

void path_move_lists_set_root(PathMoveLists *lists, int side, const Rack *rack,
                              const MoveList *move_list) {
  rack_tile_bits_init(&lists->tile_bits[side], rack);
  slot_fill_from_move_list(&lists->roots[side], &lists->tile_bits[side],
                           move_list);
  lists->root_stamp = ++lists->next_stamp;
}

void path_move_lists_set_current(PathMoveLists *lists,
                                 const MoveList *move_list) {
  assert(lists->length >= 1);
  slot_fill_from_move_list(&lists->slots[lists->length],
                           &lists->tile_bits[lists->length & 1], move_list);
  lists->slot_stamps[lists->length] = lists->stamps[lists->length - 1];
}

void path_move_lists_read_blocked(const Board *board, uint32_t *blocked) {
  memset(blocked, 0, PATH_MOVE_LISTS_NUM_LANES * sizeof(uint32_t));
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (board_is_nonempty_or_bricked(board, row, col)) {
        blocked[row] |= UINT32_C(1) << col;
        blocked[BOARD_DIM + col] |= UINT32_C(1) << row;
      }
    }
  }
}

uint64_t path_move_lists_move_hits(const uint32_t *blocked,
                                   const SmallMove *small_move,
                                   uint32_t *hits) {
  if (small_move_is_pass(small_move)) {
    return move_lane_hits(blocked, 0, 0, hits);
  }
  const int lane = lane_of_small_move(small_move);
  return move_lane_hits(blocked, lane,
                        small_move_span(small_move) & ~blocked[lane], hits);
}

void path_move_lists_push(PathMoveLists *lists, const uint32_t *blocked,
                          const Move *move) {
  assert(lists->length < PATH_MOVE_LISTS_MAX_PATH);
  const bool played = move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE;
  int lane = 0;
  uint32_t placed = 0;
  if (played) {
    const bool vertical = board_is_dir_vertical(move_get_dir(move));
    const int row = move_get_row_start(move);
    const int col = move_get_col_start(move);
    lane = vertical ? BOARD_DIM + col : row;
    placed = lane_span(vertical ? row : col, move_get_tiles_length(move)) &
             ~blocked[lane];
  }
  lists->masks[lists->length] =
      move_lane_hits(blocked, lane, placed, lists->hits[lists->length]);
  lists->played[lists->length] = played;
  lists->stamps[lists->length] = ++lists->next_stamp;
  lists->length++;
}

void path_move_lists_pop(PathMoveLists *lists) {
  assert(lists->length > 0);
  lists->length--;
}

int path_move_lists_moves_at(PathMoveLists *lists, const MoveGenArgs *args,
                             const SmallMove **out_moves) {
  const int length = lists->length;
  assert(length >= 1);
  // The parent is the same side's list two moves up; at lengths 1 and 2 that
  // is a root list.
  assert(length <= 2 || path_move_lists_slot_is_current(lists, length - 2));
  const PathListSlot *parent =
      length <= 2 ? &lists->roots[2 - length] : &lists->slots[length - 2];
  uint64_t touched = lists->masks[length - 1];
  bool filter = false;
  if (length >= 2) {
    touched |= lists->masks[length - 2];
    filter = lists->played[length - 2];
  }
  if (touched != 0) {
    for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
      lists->lane_hits[lane] = lists->hits[length - 1][lane];
      if (length >= 2) {
        lists->lane_hits[lane] |= lists->hits[length - 2][lane];
      }
    }
    generate_small_moves_in_lanes(args, touched, lists->lane_hits,
                                  lists->lane_end, lists->lane_anchors,
                                  lists->lane_generated);
  } else {
    // Two passes: nothing to regenerate, and the scratch list is unused.
    memset(lists->lane_end, 0, sizeof(lists->lane_end));
  }
  const Game *game = args->game;
  const Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  const RackTileBits *tile_bits = &lists->tile_bits[length & 1];
  const RackTileSet avail = rack_tile_set(tile_bits, rack);
  PathListSlot *out = &lists->slots[length];
  slot_rebuild(out, parent, touched, filter, avail, tile_bits, args->move_list,
               lists);
  lists->slot_stamps[length] = lists->stamps[length - 1];
  *out_moves = out->moves;
  return out->count;
}

// The nearest list of the side to move that is built, up the path from the
// current position: sets *first_move to the first move played since it was
// (0 for the side's root list).
static PathListSlot *nearest_built_list(PathMoveLists *lists, int *first_move) {
  const int length = lists->length;
  int source = length - 2;
  while (source >= 1 && !path_move_lists_slot_is_current(lists, source)) {
    source -= 2;
  }
  if (source >= 1) {
    *first_move = source;
    return &lists->slots[source];
  }
  *first_move = 0;
  return &lists->roots[length & 1];
}

bool path_move_lists_penalized_best_play(PathMoveLists *lists,
                                         const MoveGenArgs *args,
                                         const int *tile_weights, float scale,
                                         SmallMove *out_best,
                                         int *out_adjusted) {
  const int length = lists->length;
  assert(length >= 1);
  int first_move;
  PathListSlot *slot = nearest_built_list(lists, &first_move);
  uint64_t touched = 0;
  memset(lists->lane_hits, 0, sizeof(lists->lane_hits));
  for (int move_idx = first_move; move_idx < length; move_idx++) {
    if (lists->masks[move_idx] == 0) {
      continue;
    }
    touched |= lists->masks[move_idx];
    for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
      lists->lane_hits[lane] |= lists->hits[move_idx][lane];
    }
  }
  // The best regenerated play: the first of the highest penalized score, in
  // the generation's order.
  const SmallMove *regen_best = NULL;
  int regen_adjusted = 0;
  int regen_lane = 0;
  if (touched != 0) {
    generate_small_moves_in_lanes(args, touched, lists->lane_hits,
                                  lists->lane_end, lists->lane_anchors,
                                  lists->lane_generated);
    const MoveList *move_list = args->move_list;
    for (uint64_t lanes = touched; lanes != 0; lanes &= lanes - 1) {
      const int lane = __builtin_ctzll(lanes);
      const int regen_end = lists->lane_end[lane];
      for (int regen_idx = lane == 0 ? 0 : lists->lane_end[lane - 1];
           regen_idx < regen_end; regen_idx++) {
        const SmallMove *regenerated = move_list->small_moves[regen_idx];
        const int adjusted =
            (int)small_move_get_score(regenerated) -
            (int)((float)small_move_weight(regenerated, tile_weights) * scale);
        if (regen_best == NULL || adjusted > regen_adjusted) {
          regen_best = regenerated;
          regen_adjusted = adjusted;
          regen_lane = lane;
        }
      }
    }
  }
  const RackTileBits *tile_bits = &lists->tile_bits[length & 1];
  if (!slot->by_tiles_valid || slot->by_tiles_weights != tile_weights) {
    slot_group_by_tiles(slot, tile_bits, tile_weights);
  }
  const Game *game = args->game;
  const Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  const RackTileSet avail = rack_tile_set(tile_bits, rack);
  const SmallMove *moves = slot->moves;
  const uint64_t *by_tiles = slot->by_tiles;
  // The best play of the list that stands: of the highest penalized score,
  // and the first such in the list.
  int source_idx = -1;
  int source_adjusted = 0;
  const int group_count = slot->group_count;
  for (int group_idx = 0; group_idx < group_count; group_idx++) {
    const PathPlayGroup *group = &slot->groups[group_idx];
    if (!rack_tile_set_holds(avail, group->used)) {
      continue;
    }
    const int penalty = (int)((float)group->weight * scale);
    for (int key_idx = group->begin; key_idx < group->end; key_idx++) {
      const uint64_t key = by_tiles[key_idx];
      const int adjusted = (int)(key >> 32) - penalty;
      const int move_idx = (int)(uint32_t)key;
      // The group's plays from here on score no more, and those that score
      // the same come later in the list: once one cannot be the pick, none
      // can. A regenerated play of the same penalized score may still come
      // after this one.
      if ((regen_best != NULL && adjusted < regen_adjusted) ||
          (source_idx >= 0 &&
           (adjusted < source_adjusted ||
            (adjusted == source_adjusted && move_idx > source_idx)))) {
        break;
      }
      const SmallMove *small_move = &moves[move_idx];
      const int lane = lane_of_small_move(small_move);
      if (((touched >> lane) & 1) != 0) {
        const uint32_t span = small_move_span(small_move);
        const uint32_t anchors = lists->lane_anchors[lane];
        const uint32_t generated = lists->lane_generated[lane];
        if ((span & lists->lane_hits[lane]) != 0 || generated == anchors ||
            ((generated >> span_anchor(span, anchors)) & 1) != 0) {
          continue;
        }
      }
      source_idx = move_idx;
      source_adjusted = adjusted;
      break;
    }
  }
  if (source_idx < 0 && regen_best == NULL) {
    return false;
  }
  bool source_wins;
  if (source_idx < 0) {
    source_wins = false;
  } else if (regen_best == NULL || source_adjusted != regen_adjusted) {
    // The scan keeps no play below the best regenerated one.
    assert(regen_best == NULL || source_adjusted > regen_adjusted);
    source_wins = true;
  } else {
    // The same penalized score: the play that comes first in the list
    // moves_at would build, by lane and then by anchor, which a play that
    // stands never shares with a regenerated one.
    const SmallMove *source_play = &moves[source_idx];
    const int source_lane = lane_of_small_move(source_play);
    if (source_lane != regen_lane) {
      source_wins = source_lane < regen_lane;
    } else {
      const uint32_t anchors = lists->lane_anchors[regen_lane];
      source_wins = span_anchor(small_move_span(source_play), anchors) <
                    span_anchor(small_move_span(regen_best), anchors);
    }
  }
  if (source_wins) {
    *out_best = moves[source_idx];
    *out_adjusted = source_adjusted;
  } else {
    *out_best = *regen_best;
    *out_adjusted = regen_adjusted;
  }
  return true;
}

uint64_t path_move_lists_standing_tile_types(const PathMoveLists *lists,
                                             bool side_is_on_turn,
                                             const Rack *rack, uint64_t wanted,
                                             uint64_t *touched,
                                             uint32_t *hits) {
  const int length = lists->length;
  // The side is on turn at every second position up from here.
  const int nearest = side_is_on_turn ? length : length - 1;
  int source = nearest;
  while (source >= 1 && !path_move_lists_slot_is_current(lists, source)) {
    source -= 2;
  }
  const PathListSlot *slot =
      source >= 1 ? &lists->slots[source] : &lists->roots[nearest & 1];
  const int first_move = source >= 1 ? source : 0;
  *touched = 0;
  memset(hits, 0, PATH_MOVE_LISTS_NUM_LANES * sizeof(uint32_t));
  for (int move_idx = first_move; move_idx < length; move_idx++) {
    if (lists->masks[move_idx] == 0) {
      continue;
    }
    *touched |= lists->masks[move_idx];
    for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
      hits[lane] |= lists->hits[move_idx][lane];
    }
  }
  // The side's tiles of the wanted types not found yet, to pick out the plays
  // that place one.
  const RackTileBits *tile_bits = &lists->tile_bits[nearest & 1];
  RackTileSet wanted_tiles = 0;
  for (int bit = 0; bit < tile_bits->count; bit++) {
    if (((wanted >> tile_bits->letters[bit]) & 1) != 0) {
      wanted_tiles |= (RackTileSet)(1U << bit);
    }
  }
  const RackTileSet avail = rack_tile_set(tile_bits, rack);
  uint64_t found = 0;
  for (int move_idx = 0; move_idx < slot->count && wanted_tiles != 0;
       move_idx++) {
    const RackTileSet used = slot->used[move_idx];
    if ((used & wanted_tiles) == 0 || !rack_tile_set_holds(avail, used)) {
      continue;
    }
    const SmallMove *small_move = &slot->moves[move_idx];
    if ((small_move_span(small_move) & hits[lane_of_small_move(small_move)]) !=
        0) {
      continue;
    }
    for (int bit = 0; bit < tile_bits->count; bit++) {
      if ((((used & wanted_tiles) >> bit) & 1) != 0) {
        const MachineLetter ml = tile_bits->letters[bit];
        found |= (uint64_t)1 << ml;
        wanted_tiles &= (RackTileSet)~tile_bits->of_letter[ml];
      }
    }
  }
  return found;
}

// The running argmax of path_move_lists_best_play. A play outranks the current
// best when its adjusted score is higher, or equal with a larger tiny_move.
typedef struct BestScan {
  int best_adjusted;
  uint64_t best_tiny_move;
  const SmallMove *best_play;
  int go_out_bonus;
  int side_to_move_tiles;
} BestScan;

// How a face-weighted scan values the tiles a play places
// (MOVE_RECORD_BEST_SMALL_FACE): `weight` times their face values, which are
// `tile_values` by machine letter.
typedef struct FaceRanking {
  int weight;
  int tile_values[MAX_ALPHABET_SIZE];
} FaceRanking;

static void face_ranking_init(FaceRanking *ranking,
                              const MoveGenArgs *best_small_args) {
  const LetterDistribution *ld = game_get_ld(best_small_args->game);
  const int dist_size = ld_get_size(ld);
  ranking->weight = best_small_args->best_small_face_weight;
  for (int ml = 0; ml < dist_size; ml++) {
    ranking->tile_values[ml] =
        equity_to_int(ld_get_score(ld, (MachineLetter)ml));
  }
}

// What the face ranking adds to the score of a small move: the weight times
// the face value of the rack tiles it places, a designated blank counting as
// the blank.
static inline int face_ranking_bonus(const FaceRanking *ranking,
                                     const SmallMove *small_move) {
  int face_value = 0;
  const int tiles_played = small_move_get_tiles_played(small_move);
  for (int tile_idx = 0; tile_idx < tiles_played; tile_idx++) {
    const MachineLetter ml = small_move_tile_is_blank(small_move, tile_idx)
                                 ? BLANK_MACHINE_LETTER
                                 : small_move_get_tile(small_move, tile_idx);
    face_value += ranking->tile_values[ml];
  }
  return ranking->weight * face_value;
}

// Marks the stamp of sibling lanes filled by the face ranking, whose best
// partial plays are not the ones the plain ranking keeps. Stamps count up
// from zero and never reach it.
#define FACE_RANKED_SIBLING_STAMP (UINT64_C(1) << 63)

static inline void best_scan_consider(BestScan *scan,
                                      const SmallMove *small_move) {
  int adjusted = small_move_get_score(small_move);
  if (small_move_get_tiles_played(small_move) == scan->side_to_move_tiles) {
    adjusted += scan->go_out_bonus;
  }
  if (adjusted > scan->best_adjusted ||
      (adjusted == scan->best_adjusted &&
       small_move->tiny_move > scan->best_tiny_move)) {
    scan->best_adjusted = adjusted;
    scan->best_tiny_move = small_move->tiny_move;
    scan->best_play = small_move;
  }
}

// best_scan_consider by the face ranking.
static inline void best_scan_consider_face(BestScan *scan,
                                           const SmallMove *small_move,
                                           const FaceRanking *ranking) {
  int adjusted = small_move_get_score(small_move) +
                 face_ranking_bonus(ranking, small_move);
  if (small_move_get_tiles_played(small_move) == scan->side_to_move_tiles) {
    adjusted += scan->go_out_bonus;
  }
  if (adjusted > scan->best_adjusted ||
      (adjusted == scan->best_adjusted &&
       small_move->tiny_move > scan->best_tiny_move)) {
    scan->best_adjusted = adjusted;
    scan->best_tiny_move = small_move->tiny_move;
    scan->best_play = small_move;
  }
}

// best_scan_consider by the plain ranking, or by the face ranking when
// `ranking` is not NULL. Inlined into callers that pass a constant.
static inline __attribute__((always_inline)) void
best_scan_consider_ranked(BestScan *scan, const SmallMove *small_move,
                          const FaceRanking *ranking) {
  if (ranking == NULL) {
    best_scan_consider(scan, small_move);
  } else {
    best_scan_consider_face(scan, small_move, ranking);
  }
}

// Every lane, rows then columns.
static inline uint64_t all_lanes_mask(void) {
  return PATH_MOVE_LISTS_NUM_LANES >= 64
             ? ~(uint64_t)0
             : ((uint64_t)1 << PATH_MOVE_LISTS_NUM_LANES) - 1;
}

// Keeps `small_move` if it is its lane's best whole-rack or best partial play
// by score, ties going to the larger tiny_move.
static inline void lane_best_consider(LaneBestPlays *best,
                                      const SmallMove *small_move,
                                      int side_to_move_tiles) {
  const bool whole_rack =
      small_move_get_tiles_played(small_move) == side_to_move_tiles;
  SmallMove *kept = whole_rack ? &best->whole_rack : &best->partial;
  bool *has_kept = whole_rack ? &best->has_whole_rack : &best->has_partial;
  if (!*has_kept ||
      small_move_get_score(small_move) > small_move_get_score(kept) ||
      (small_move_get_score(small_move) == small_move_get_score(kept) &&
       small_move->tiny_move > kept->tiny_move)) {
    *kept = *small_move;
    *has_kept = true;
  }
}

// lane_best_consider by the face ranking. Whole-rack plays all place the same
// tiles, so only the partial plays' order differs from the plain one.
static inline void lane_best_consider_face(LaneBestPlays *best,
                                           const SmallMove *small_move,
                                           int side_to_move_tiles,
                                           const FaceRanking *ranking) {
  if (small_move_get_tiles_played(small_move) == side_to_move_tiles) {
    lane_best_consider(best, small_move, side_to_move_tiles);
    return;
  }
  const int move_value = small_move_get_score(small_move) +
                         face_ranking_bonus(ranking, small_move);
  if (best->has_partial) {
    const int kept_value = small_move_get_score(&best->partial) +
                           face_ranking_bonus(ranking, &best->partial);
    if (move_value < kept_value ||
        (move_value == kept_value &&
         small_move->tiny_move <= best->partial.tiny_move)) {
      return;
    }
  }
  best->partial = *small_move;
  best->has_partial = true;
}

// lane_best_consider by the plain ranking, or by the face ranking when
// `ranking` is not NULL. Inlined into callers that pass a constant.
static inline __attribute__((always_inline)) void
lane_best_consider_ranked(LaneBestPlays *best, const SmallMove *small_move,
                          int side_to_move_tiles, const FaceRanking *ranking) {
  if (ranking == NULL) {
    lane_best_consider(best, small_move, side_to_move_tiles);
  } else {
    lane_best_consider_face(best, small_move, side_to_move_tiles, ranking);
  }
}

static inline const SmallMove *lane_best_play(const LaneBestPlays *best,
                                              bool whole_rack) {
  return whole_rack ? &best->whole_rack : &best->partial;
}

// Inserts `lane`, whose best play of the order's kind is in `bests`, before
// the first lane of `order` whose play it outranks: by the plain ranking, or by
// the face ranking when `ranking` is not NULL, ties going to the larger
// tiny_move.
static inline __attribute__((always_inline)) void
lane_order_insert(LaneOrder *order, const LaneBestPlays *bests, int lane,
                  bool whole_rack, const FaceRanking *ranking) {
  const SmallMove *play = lane_best_play(&bests[lane], whole_rack);
  const int value = small_move_get_score(play) +
                    (ranking == NULL ? 0 : face_ranking_bonus(ranking, play));
  int order_idx = 0;
  for (; order->lanes[order_idx] != PATH_MOVE_LISTS_NUM_LANES; order_idx++) {
    const SmallMove *other =
        lane_best_play(&bests[order->lanes[order_idx]], whole_rack);
    const int other_value =
        small_move_get_score(other) +
        (ranking == NULL ? 0 : face_ranking_bonus(ranking, other));
    if (value > other_value ||
        (value == other_value && play->tiny_move > other->tiny_move)) {
      break;
    }
  }
  // Move the rest up one place, the end mark last.
  uint8_t moved = (uint8_t)lane;
  while (moved != PATH_MOVE_LISTS_NUM_LANES) {
    const uint8_t next = order->lanes[order_idx];
    order->lanes[order_idx++] = moved;
    moved = next;
  }
  order->lanes[order_idx] = PATH_MOVE_LISTS_NUM_LANES;
}

// The first lane of `order` that is not in `skipped`, or
// PATH_MOVE_LISTS_NUM_LANES when there is none.
static inline int lane_order_first(const LaneOrder *order, uint64_t skipped) {
  int order_idx = 0;
  while (((skipped >> order->lanes[order_idx]) & 1) != 0) {
    order_idx++;
  }
  return order->lanes[order_idx];
}

// Empties the sibling lanes of path length `length` unless they were filled
// below the prefix stamped `prefix_stamp`.
static inline void sibling_lanes_start(PathMoveLists *lists, int length,
                                       uint64_t prefix_stamp) {
  // A set root or a push gives every prefix a stamp above 0, so the first use
  // of a length always empties it.
  assert(prefix_stamp != 0);
  if (lists->sibling_stamp[length] != prefix_stamp) {
    lists->sibling_stamp[length] = prefix_stamp;
    lists->sibling_valid[length] = 0;
    lists->sibling_whole_rack_order[length].lanes[0] =
        PATH_MOVE_LISTS_NUM_LANES;
    lists->sibling_partial_order[length].lanes[0] = PATH_MOVE_LISTS_NUM_LANES;
  }
}

// Finds the sibling-shared best plays of the lanes in `missing`, none of which
// the current leaf's own move touched, so they stand as they did after the
// side's own previous move. Lanes that move also left alone carry over from
// the side's list two moves up; in the others, only the anchors that can reach
// a square the move changed are regenerated on the current board, and the
// other anchors' plays carry over too.
//
// The lanes' bests are by the plain ranking, or by the face ranking when
// `ranking` is not NULL; each caller below passes a constant, so that each
// gets its own copy without the other's work.
static inline __attribute__((always_inline)) void
fill_sibling_lanes_ranked(PathMoveLists *lists,
                          const MoveGenArgs *best_small_args, uint64_t missing,
                          int side_to_move_tiles, const FaceRanking *ranking) {
  const int length = lists->length;
  const uint64_t previous_move = length >= 2 ? lists->masks[length - 2] : 0;
  const uint64_t regenerated = missing & previous_move;
  for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
    if (((missing >> lane) & 1) != 0) {
      lists->sibling_lanes[length][lane].has_whole_rack = false;
      lists->sibling_lanes[length][lane].has_partial = false;
      lists->lane_hits[lane] = 0;
      lists->lane_generated[lane] = 0;
      lists->lane_anchors[lane] = 0;
    }
  }
  if (regenerated != 0) {
    for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
      lists->lane_hits[lane] = lists->hits[length - 2][lane];
    }
    MoveGenArgs all_small_args = *best_small_args;
    all_small_args.move_record_type = MOVE_RECORD_ALL_SMALL;
    generate_small_moves_in_lanes(&all_small_args, regenerated,
                                  lists->lane_hits, lists->lane_end,
                                  lists->lane_anchors, lists->lane_generated);
    const MoveList *move_list = best_small_args->move_list;
    int begin = 0;
    for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
      const int end = lists->lane_end[lane];
      if (((regenerated >> lane) & 1) != 0) {
        for (int move_idx = begin; move_idx < end; move_idx++) {
          lane_best_consider_ranked(&lists->sibling_lanes[length][lane],
                                    move_list->small_moves[move_idx],
                                    side_to_move_tiles, ranking);
        }
      }
      begin = end;
    }
  }
  const PathListSlot *parent =
      length <= 2 ? &lists->roots[2 - length] : &lists->slots[length - 2];
  const SmallMove *parent_moves = parent->moves;
  const RackTileSet *parent_used = parent->used;
  // The rack test drops no play when the side's previous move was a pass, so
  // it is made in every case.
  const Game *game = best_small_args->game;
  const RackTileSet avail =
      rack_tile_set(&lists->tile_bits[length & 1],
                    player_get_rack(game_get_player(
                        game, game_get_player_on_turn_index(game))));
  for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
    if (((missing >> lane) & 1) == 0) {
      continue;
    }
    // A lane the move left alone has no hits, so all of its plays carry.
    const uint32_t hit = lists->lane_hits[lane];
    const uint32_t anchors = lists->lane_anchors[lane];
    const uint32_t generated = lists->lane_generated[lane];
    if (hit != 0 && generated == anchors) {
      continue;
    }
    LaneBestPlays *best = &lists->sibling_lanes[length][lane];
    // The best partial play carried over and its value. A play is compared
    // with it before the costlier tests of whether the play stands.
    const SmallMove *partial = NULL;
    int partial_value = INT32_MIN;
    const int lane_end = parent->lane_begin[lane + 1];
    for (int move_idx = parent->lane_begin[lane]; move_idx < lane_end;
         move_idx++) {
      const SmallMove *small_move = &parent_moves[move_idx];
      const RackTileSet used = parent_used[move_idx];
      const int value =
          small_move_get_score(small_move) +
          (ranking == NULL ? 0 : face_ranking_bonus(ranking, small_move));
      if (((value < partial_value) & (used != avail)) ||
          !rack_tile_set_holds(avail, used)) {
        continue;
      }
      if (hit != 0) {
        const uint32_t span = small_move_span(small_move);
        if ((span & hit) != 0 ||
            ((generated >> span_anchor(span, anchors)) & 1) != 0) {
          continue;
        }
      }
      if (used == avail) {
        lane_best_consider_ranked(best, small_move, side_to_move_tiles,
                                  ranking);
      } else if (partial == NULL || value > partial_value ||
                 small_move->tiny_move > partial->tiny_move) {
        partial = small_move;
        partial_value = value;
      }
    }
    if (partial != NULL) {
      lane_best_consider_ranked(best, partial, side_to_move_tiles, ranking);
    }
  }
  const LaneBestPlays *bests = lists->sibling_lanes[length];
  LaneOrder *whole_rack_order = &lists->sibling_whole_rack_order[length];
  LaneOrder *partial_order = &lists->sibling_partial_order[length];
  for (uint64_t lanes = missing; lanes != 0; lanes &= lanes - 1) {
    const int lane = __builtin_ctzll(lanes);
    if (bests[lane].has_whole_rack) {
      lane_order_insert(whole_rack_order, bests, lane, true, ranking);
    }
    if (bests[lane].has_partial) {
      lane_order_insert(partial_order, bests, lane, false, ranking);
    }
  }
}

static void fill_sibling_lanes(PathMoveLists *lists,
                               const MoveGenArgs *best_small_args,
                               uint64_t missing, int side_to_move_tiles) {
  fill_sibling_lanes_ranked(lists, best_small_args, missing, side_to_move_tiles,
                            NULL);
}

static __attribute__((noinline)) void
fill_sibling_lanes_face(PathMoveLists *lists,
                        const MoveGenArgs *best_small_args, uint64_t missing,
                        int side_to_move_tiles, const FaceRanking *ranking) {
  fill_sibling_lanes_ranked(lists, best_small_args, missing, side_to_move_tiles,
                            ranking);
}

const LaneBestPlays *
path_move_lists_reply_lane_bests(PathMoveLists *lists,
                                 const MoveGenArgs *reply_args) {
  // The replying side's positions are one move down the path.
  const int length = lists->length + 1;
  if (length >= PATH_MOVE_LISTS_MAX_PATH ||
      (length > 2 && !path_move_lists_slot_is_current(lists, length - 2))) {
    return NULL;
  }
  const Game *game = reply_args->game;
  const int side_to_move_tiles = rack_get_total_letters(player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game))));
  const bool face_ranked =
      reply_args->move_record_type == MOVE_RECORD_BEST_SMALL_FACE;
  const uint64_t prefix_stamp =
      (length >= 2 ? lists->stamps[length - 2] : lists->root_stamp) |
      (face_ranked ? FACE_RANKED_SIBLING_STAMP : 0);
  sibling_lanes_start(lists, length, prefix_stamp);
  const uint64_t missing = all_lanes_mask() & ~lists->sibling_valid[length];
  if (missing != 0) {
    // No move is made yet, so no lane is that move's own: fill them all as a
    // position one move down would fill the lanes its move left alone.
    lists->length = length;
    if (face_ranked) {
      FaceRanking ranking;
      face_ranking_init(&ranking, reply_args);
      fill_sibling_lanes_face(lists, reply_args, missing, side_to_move_tiles,
                              &ranking);
    } else {
      fill_sibling_lanes(lists, reply_args, missing, side_to_move_tiles);
    }
    lists->length = length - 1;
    lists->sibling_valid[length] |= missing;
  }
  return lists->sibling_lanes[length];
}

void path_move_lists_lane_bests_of_list(const MoveList *move_list,
                                        int side_to_move_tiles,
                                        LaneBestPlays *lanes) {
  for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
    lanes[lane].has_whole_rack = false;
    lanes[lane].has_partial = false;
  }
  for (int move_idx = 0; move_idx < move_list->count; move_idx++) {
    const SmallMove *small_move = move_list->small_moves[move_idx];
    if (small_move_is_pass(small_move)) {
      continue;
    }
    lane_best_consider(&lanes[lane_of_small_move(small_move)], small_move,
                       side_to_move_tiles);
  }
}

// path_move_lists_best_play by the plain ranking, or by the face ranking when
// `ranking` is not NULL; each caller below passes a constant, so that each
// gets its own copy without the other's work.
static inline __attribute__((always_inline)) bool
best_play_ranked(PathMoveLists *lists, const MoveGenArgs *best_small_args,
                 SmallMove *out_best, const FaceRanking *ranking) {
  const int length = lists->length;
  assert(length >= 1);
  assert(length <= 2 || path_move_lists_slot_is_current(lists, length - 2));
  assert(best_small_args->best_small_canonical_ties);
  const Game *game = best_small_args->game;
  const int side_to_move_tiles = rack_get_total_letters(player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game))));
  // The prefix shared by this leaf's siblings ends with the side's own
  // previous move (or at the root).
  const uint64_t prefix_stamp =
      (length >= 2 ? lists->stamps[length - 2] : lists->root_stamp) |
      (ranking == NULL ? 0 : FACE_RANKED_SIBLING_STAMP);
  sibling_lanes_start(lists, length, prefix_stamp);
  const uint64_t own_lanes = lists->masks[length - 1];
  const uint64_t shared_lanes = all_lanes_mask() & ~own_lanes;
  const uint64_t missing = shared_lanes & ~lists->sibling_valid[length];
  if (missing != 0) {
    if (ranking == NULL) {
      fill_sibling_lanes(lists, best_small_args, missing, side_to_move_tiles);
    } else {
      fill_sibling_lanes_face(lists, best_small_args, missing,
                              side_to_move_tiles, ranking);
    }
    lists->sibling_valid[length] |= missing;
  }

  BestScan scan = {
      .best_adjusted = INT32_MIN,
      .best_tiny_move = 0,
      .best_play = NULL,
      .go_out_bonus = equity_to_int(best_small_args->best_small_out_bonus),
      .side_to_move_tiles = side_to_move_tiles,
  };
  // Every lane outside own_lanes is valid now, so the first such lane of each
  // order holds the shared lanes' best play of its kind.
  const LaneBestPlays *bests = lists->sibling_lanes[length];
  const int whole_rack_lane =
      lane_order_first(&lists->sibling_whole_rack_order[length], own_lanes);
  if (whole_rack_lane != PATH_MOVE_LISTS_NUM_LANES) {
    best_scan_consider_ranked(&scan, &bests[whole_rack_lane].whole_rack,
                              ranking);
  }
  const int partial_lane =
      lane_order_first(&lists->sibling_partial_order[length], own_lanes);
  if (partial_lane != PATH_MOVE_LISTS_NUM_LANES) {
    best_scan_consider_ranked(&scan, &bests[partial_lane].partial, ranking);
  }
  if (own_lanes == 0) {
    if (scan.best_play == NULL) {
      return false;
    }
    *out_best = *scan.best_play;
    return true;
  }
  // The shared lanes' best is the incumbent the own lanes' anchors are pruned
  // against.
  if (!generate_best_small_move_in_lanes(
          best_small_args, own_lanes, scan.best_play,
          scan.best_play == NULL ? 0 : int_to_equity(scan.best_adjusted))) {
    return false;
  }
  *out_best = *best_small_args->move_list->small_moves[0];
  return true;
}

static __attribute__((noinline)) bool
best_play_face(PathMoveLists *lists, const MoveGenArgs *best_small_args,
               SmallMove *out_best) {
  FaceRanking ranking;
  face_ranking_init(&ranking, best_small_args);
  return best_play_ranked(lists, best_small_args, out_best, &ranking);
}

bool path_move_lists_best_play(PathMoveLists *lists,
                               const MoveGenArgs *best_small_args,
                               SmallMove *out_best) {
  assert(move_record_type_is_best_small(best_small_args->move_record_type));
  if (best_small_args->move_record_type == MOVE_RECORD_BEST_SMALL_FACE) {
    return best_play_face(lists, best_small_args, out_best);
  }
  return best_play_ranked(lists, best_small_args, out_best, NULL);
}

// path_move_lists_best_play_alone by the plain ranking, or by the face
// ranking when `ranking` is not NULL, as best_play_ranked is. With it,
// face_bounds[k] is the most the ranking adds to the score of a play of k
// tiles.
static inline __attribute__((always_inline)) bool
best_play_alone_ranked(PathMoveLists *lists, const MoveGenArgs *best_small_args,
                       SmallMove *out_best, const FaceRanking *ranking,
                       const int *face_bounds) {
  const int length = lists->length;
  assert(length >= 1);
  assert(best_small_args->best_small_canonical_ties);
  int first_move;
  PathListSlot *source = nearest_built_list(lists, &first_move);
  if (!source->by_score_valid) {
    slot_order_by_score(source);
  }
  // The lanes the moves made since that list touched, and the squares they
  // changed there. The side's own moves among them, every second one back
  // from the last but one, took the tiles they placed from its rack.
  uint64_t touched = 0;
  bool filter = false;
  memset(lists->lane_hits, 0, sizeof(lists->lane_hits));
  for (int move_idx = first_move; move_idx < length; move_idx++) {
    if (((length - move_idx) & 1) == 0 && lists->played[move_idx]) {
      filter = true;
    }
    if (lists->masks[move_idx] == 0) {
      continue;
    }
    touched |= lists->masks[move_idx];
    for (int lane = 0; lane < PATH_MOVE_LISTS_NUM_LANES; lane++) {
      lists->lane_hits[lane] |= lists->hits[move_idx][lane];
    }
  }
  const Game *game = best_small_args->game;
  const Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  const int side_to_move_tiles = rack_get_total_letters(rack);
  const RackTileBits *tile_bits = &lists->tile_bits[length & 1];
  const RackTileSet avail = rack_tile_set(tile_bits, rack);
  BestScan scan = {
      .best_adjusted = INT32_MIN,
      .best_tiny_move = 0,
      .best_play = NULL,
      .go_out_bonus = equity_to_int(best_small_args->best_small_out_bonus),
      .side_to_move_tiles = side_to_move_tiles,
  };
  // A play of more tiles than the rack holds cannot stand. Within a tile
  // count the plays descend by score, so once one stands, only its ties are
  // left to look at; by the face ranking, only the plays within the count's
  // face bound of it.
  const int most_tiles =
      side_to_move_tiles < RACK_SIZE ? side_to_move_tiles : RACK_SIZE;
  for (int tiles = most_tiles; tiles >= 1; tiles--) {
    const int bonus = (tiles == side_to_move_tiles ? scan.go_out_bonus : 0) +
                      (ranking == NULL ? 0 : face_bounds[tiles]);
    const int end = source->tiles_begin[tiles + 1];
    for (int key_idx = source->tiles_begin[tiles]; key_idx < end; key_idx++) {
      const uint64_t key = source->by_score[key_idx];
      if ((int)(key >> 32) + bonus < scan.best_adjusted) {
        break;
      }
      const uint32_t move_idx = (uint32_t)key;
      if (filter && !rack_tile_set_holds(avail, source->used[move_idx])) {
        continue;
      }
      const SmallMove *small_move = &source->moves[move_idx];
      if ((small_move_span(small_move) &
           lists->lane_hits[lane_of_small_move(small_move)]) != 0) {
        continue;
      }
      best_scan_consider_ranked(&scan, small_move, ranking);
    }
  }
  if (touched == 0) {
    if (scan.best_play == NULL) {
      return false;
    }
    *out_best = *scan.best_play;
    return true;
  }
  if (!generate_best_small_move_in_lanes(
          best_small_args, touched, scan.best_play,
          scan.best_play == NULL ? 0 : int_to_equity(scan.best_adjusted))) {
    return false;
  }
  *out_best = *best_small_args->move_list->small_moves[0];
  return true;
}

static __attribute__((noinline)) bool
best_play_alone_face(PathMoveLists *lists, const MoveGenArgs *best_small_args,
                     SmallMove *out_best) {
  // Zeroed first: the loop below reads the tile values by the rack's letters,
  // which the analyzer cannot match to the ones face_ranking_init fills.
  FaceRanking ranking = {0};
  face_ranking_init(&ranking, best_small_args);
  // The rack's face values in descending order, for the most that any k of
  // its tiles are worth.
  const Game *game = best_small_args->game;
  const Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  const int dist_size = rack_get_dist_size(rack);
  int rack_values[RACK_SIZE];
  int num_rack_values = 0;
  for (int ml = 0; ml < dist_size; ml++) {
    const int number_of_ml = rack_get_letter(rack, (MachineLetter)ml);
    for (int copy_idx = 0;
         copy_idx < number_of_ml && num_rack_values < RACK_SIZE; copy_idx++) {
      int insert_idx = num_rack_values;
      while (insert_idx > 0 &&
             rack_values[insert_idx - 1] < ranking.tile_values[ml]) {
        rack_values[insert_idx] = rack_values[insert_idx - 1];
        insert_idx--;
      }
      rack_values[insert_idx] = ranking.tile_values[ml];
      num_rack_values++;
    }
  }
  int face_bounds[RACK_SIZE + 1] = {0};
  for (int tiles = 1; tiles <= RACK_SIZE; tiles++) {
    face_bounds[tiles] =
        face_bounds[tiles - 1] + (tiles <= num_rack_values
                                      ? ranking.weight * rack_values[tiles - 1]
                                      : 0);
  }
  return best_play_alone_ranked(lists, best_small_args, out_best, &ranking,
                                face_bounds);
}

bool path_move_lists_best_play_alone(PathMoveLists *lists,
                                     const MoveGenArgs *best_small_args,
                                     SmallMove *out_best) {
  assert(move_record_type_is_best_small(best_small_args->move_record_type));
  if (best_small_args->move_record_type == MOVE_RECORD_BEST_SMALL_FACE) {
    return best_play_alone_face(lists, best_small_args, out_best);
  }
  return best_play_alone_ranked(lists, best_small_args, out_best, NULL, NULL);
}
