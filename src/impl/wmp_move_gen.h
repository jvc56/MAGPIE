#ifndef WMP_MOVEGEN_H
#define WMP_MOVEGEN_H

#include "big_blank_words.h" // IWYU pragma: export

#include "../def/bit_rack_defs.h"
#include "../def/kwg_defs.h"
#include "../def/move_defs.h"
#include "../def/wmp_defs.h"
#include "../ent/anchor.h"
#include "../ent/bit_rack.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/leave_map.h"
#include "../ent/wmp.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  MAX_POSSIBLE_PLAYTHROUGH_BLOCKS = ((BOARD_DIM / 2) + 1),
  // The leave check of wmp_move_gen_get_leave_kept_subracks works on this
  // many subracks at a time. It is the number of bytes in a 64-bit word, not
  // RACK_SIZE + 1: the check writes one result byte per subrack and gathers a
  // word of them into mask bits with one multiplication.
  WMP_LEAVE_KEPT_GROUP_SIZE = 8,
  // Block count zero also occupies a row in the anchor table.
  MAX_WMP_MOVE_GEN_ANCHORS =
      ((RACK_SIZE + 1) * (MAX_POSSIBLE_PLAYTHROUGH_BLOCKS + 1)),
  WMP_ANCHOR_MASK_WORDS = (MAX_WMP_MOVE_GEN_ANCHORS + 63) / 64,
  // Subracks covered by one candidate mask. A RACK_SIZE of 8 has up to 70
  // subracks of one size, so callers take them in chunks of this many.
  WMP_MOVE_GEN_SUBRACKS_PER_MASK = 64,
  WMP_BLANK_WORD_CACHE_BYTES = 16 * 1024,
  // The multipliers of a WMPTileBound.
  WMP_TILE_BOUND_MULTIPLIERS = 3,
};

// Nonplaythrough subracks have stable indices for one position. Keep their
// expanded blank words until the next position instead of copying them into
// scratch for every anchor. An offset of zero means absent; stored offsets
// are one-based so the first expansion can start at byte zero.
#ifndef MAGPIE_BIG
typedef struct WMPBlankWordCache {
  uint16_t offsets[1 << RACK_SIZE];
  uint16_t word_counts[1 << RACK_SIZE];
  int used_bytes;
  MachineLetter words[WMP_BLANK_WORD_CACHE_BYTES];
} WMPBlankWordCache;

static_assert(WMP_BLANK_WORD_CACHE_BYTES <= UINT16_MAX,
              "Blank word cache offsets must fit in uint16_t");
static_assert(WMP_BLANK_WORD_CACHE_BYTES >=
                  WMP_RESULT_BUFFER_SIZE + WMP_WORD_BUFFER_SLACK_BYTES,
              "Blank word cache must hold a complete expansion with slack");

static inline void wmp_blank_word_cache_reset(WMPBlankWordCache *cache) {
  memset(cache->offsets, 0, sizeof(cache->offsets));
  cache->used_bytes = 0;
}

static inline void wmp_blank_word_cache_destroy(WMPBlankWordCache *cache) {
  (void)cache;
}
#endif

// Bounds the scores of an anchor's plays by the tiles they play. Every play of
// the anchor with tiles whose scores, highest first, are t[0], t[1], ... has
//
//   score <= fixed_score + multipliers[0] * t[0] + multipliers[1] * t[1]
//                        + multipliers[2] * (t[2] + t[3] + ...)
//
// The shadow finds a bound for each placement of the anchor from the rack's
// best tiles: what its squares score whatever is played there, and the best
// tiles on the squares that multiply most. With the tiles of one play in their
// place, sorted the same way, it bounds that play. This takes the largest fixed
// score and the largest of each multiplier over the anchor's placements, and
// charges the third multiplier, no smaller than those after it, for every tile
// past the second: few placements have more than two squares that multiply.
//
// A tile the shadow restricted to one square is in the fixed score. It is also
// among the play's tiles here, which only raises the bound.
typedef struct WMPTileBound {
  Equity fixed_score;
  int32_t multipliers[WMP_TILE_BOUND_MULTIPLIERS];
} WMPTileBound;

// The scores of a subrack's tiles, with a blank scoring zero.
typedef struct SubrackTileScores {
  Equity highest;
  Equity second;
  Equity sum;
} SubrackTileScores;

// The tile scores with count more tiles that score letter_score each.
static inline SubrackTileScores
subrack_tile_scores_add(SubrackTileScores scores, Equity letter_score,
                        int count) {
  for (int tile_idx = 0; tile_idx < count; tile_idx++) {
    if (letter_score > scores.highest) {
      scores.second = scores.highest;
      scores.highest = letter_score;
    } else if (letter_score > scores.second) {
      scores.second = letter_score;
    }
    scores.sum += letter_score;
  }
  return scores;
}

// The tile scores of two subracks together.
static inline SubrackTileScores
subrack_tile_scores_merge(SubrackTileScores left, SubrackTileScores right) {
  const Equity sum = left.sum + right.sum;
  SubrackTileScores merged = subrack_tile_scores_add(left, right.highest, 1);
  merged = subrack_tile_scores_add(merged, right.second, 1);
  merged.sum = sum;
  return merged;
}

typedef struct SubrackInfo {
  BitRack subrack;
  const WMPEntry *wmp_entry;
} SubrackInfo;

// A nonplaythrough subrack's wmp_entry has three states: unresolved (this
// sentinel), a resolved miss (NULL), or a resolved entry. A pool-shifted
// generation writes the sentinel for the subracks it sets, which the eager
// existence check then resolves. The object lives in move_gen.c; only its
// address matters.
extern const WMPEntry wmp_entry_unresolved_sentinel;
#define WMP_ENTRY_UNRESOLVED (&wmp_entry_unresolved_sentinel)

// NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding)
typedef struct WMPMoveGen {
  const WMP *wmp;
  BitRack player_bit_rack;
  int full_rack_size;

  // Tiles already played on board
  BitRack playthrough_bit_rack;
  int num_tiles_played_through;
  // Copies of above to reset after finishing shadow_play_right
  BitRack playthrough_bit_rack_copy;
  int num_tiles_played_through_copy;

  SubrackInfo nonplaythrough_infos[1 << RACK_SIZE];
  // The nonplaythrough subracks' leave values and tile scores (see
  // SubrackTileScores), indexed as nonplaythrough_infos is. They are apart from
  // it, each in an array of its own, for the leave check of
  // wmp_move_gen_get_leave_kept_subracks, which reads them in whole groups and
  // so past the last subrack.
  Equity
      nonplaythrough_leave_values[(1 << RACK_SIZE) + WMP_LEAVE_KEPT_GROUP_SIZE];
  Equity nonplaythrough_tile_score_sums[(1 << RACK_SIZE) +
                                        WMP_LEAVE_KEPT_GROUP_SIZE];
  Equity nonplaythrough_highest_tile_scores[(1 << RACK_SIZE) +
                                            WMP_LEAVE_KEPT_GROUP_SIZE];
  Equity nonplaythrough_second_tile_scores[(1 << RACK_SIZE) +
                                           WMP_LEAVE_KEPT_GROUP_SIZE];
  SubrackInfo playthrough_infos[1 << RACK_SIZE];
  Equity nonplaythrough_best_leave_values[RACK_SIZE + 1];
  bool nonplaythrough_has_word_of_length[RACK_SIZE + 1];
  uint8_t count_by_size[RACK_SIZE + 1];

  Anchor anchors[MAX_WMP_MOVE_GEN_ANCHORS];
  // Bit i marks anchor slot i as touched since the last reset. Typical
  // shadow_play_for_anchor calls touch <=8 of 64 slots. Walking set bits keeps
  // both reset and emission sparse while preserving the full scan's ascending
  // slot order (and therefore deterministic tie order).
  uint64_t touched_anchor_masks[WMP_ANCHOR_MASK_WORDS];
  // Each anchor slot's tile bound, and those of the anchors emitted to the
  // heap, indexed by the anchor's insertion_idx.
  WMPTileBound anchor_tile_bounds[MAX_WMP_MOVE_GEN_ANCHORS];
  WMPTileBound heap_tile_bounds[ANCHOR_HEAP_CAPACITY];
  // The scores of the rack's tiles, for the subracks' tile scores.
  const LetterDistribution *ld;
  int playthrough_blocks;
  int playthrough_blocks_copy;

  // Room for the longest result and the writers' slack.
  MachineLetter buffer[WMP_RESULT_BUFFER_SIZE + WMP_WORD_BUFFER_SLACK_BYTES];
  // Points at the current subrack's contiguous word list: directly into the
  // WMP's storage for blankless subracks (zero copy), or into the position
  // cache or scratch buffer when blank designation assembled the words.
  const MachineLetter *words;
  int tiles_to_play;
  int word_length;
  int num_words;
  Equity leave_value;
  // Absolute row positions occupied by this anchor's playthrough tiles.
  // Collected during the same block scan as playthrough_bit_rack.
  uint32_t playthrough_positions;
  // When the caller has an active per-rack cache, lazily resolved
  // nonplaythrough WMP entries are written through to it for the next
  // occurrence of the rack. The cache stores the same three-state pointers.
  const WMPEntry **nonplaythrough_wmp_entry_cache;
} WMPMoveGen;

static inline int wmp_move_gen_get_lowest_set_bit(uint64_t bits) {
#if defined(__has_builtin) && __has_builtin(__builtin_ctzll)
  return __builtin_ctzll(bits);
#else
  int bit = 0;
  while ((bits & 1ULL) == 0) {
    bits >>= 1;
    bit++;
  }
  return bit;
#endif
}

static inline void wmp_move_gen_reset_anchor_slot(WMPMoveGen *wmp_move_gen,
                                                  int slot_idx) {
  wmp_move_gen->anchors[slot_idx].highest_possible_equity = EQUITY_MIN_VALUE;
  wmp_move_gen->anchors[slot_idx].highest_possible_score = EQUITY_MIN_VALUE;
  wmp_move_gen->anchors[slot_idx].rightmost_start_col = 0;
  wmp_move_gen->anchors[slot_idx].leftmost_start_col = BOARD_DIM - 1;
  wmp_move_gen->anchors[slot_idx].tiles_to_play = 0;
  wmp_move_gen->anchor_tile_bounds[slot_idx] =
      (WMPTileBound){.fixed_score = EQUITY_MIN_VALUE};
}

static inline void wmp_move_gen_reset_anchors(WMPMoveGen *wmp_move_gen) {
  for (int word_idx = 0; word_idx < WMP_ANCHOR_MASK_WORDS; word_idx++) {
    uint64_t touched = wmp_move_gen->touched_anchor_masks[word_idx];
    while (touched != 0) {
      wmp_move_gen_reset_anchor_slot(
          wmp_move_gen,
          word_idx * 64 + wmp_move_gen_get_lowest_set_bit(touched));
      touched &= touched - 1;
    }
    wmp_move_gen->touched_anchor_masks[word_idx] = 0;
  }
}

static inline void wmp_move_gen_init(WMPMoveGen *wmp_move_gen,
                                     const LetterDistribution *ld,
                                     const Rack *player_rack, const WMP *wmp) {
  wmp_move_gen->wmp = wmp;
  wmp_move_gen->ld = ld;
  wmp_move_gen->nonplaythrough_wmp_entry_cache = NULL;
  if (wmp == NULL || player_rack == NULL || ld == NULL) {
    return;
  }
  wmp_move_gen->player_bit_rack = bit_rack_create_from_rack(ld, player_rack);
  wmp_move_gen->full_rack_size = rack_get_total_letters(player_rack);
  // This whole module is sized off RACK_SIZE: count_by_size,
  // nonplaythrough_has_word_of_length, nonplaythrough_best_leave_values and
  // subracks_combination_offsets all have RACK_SIZE + 1 entries, and
  // nonplaythrough_infos holds 1 << RACK_SIZE. An over-full rack would index
  // past all of them, so assert the precondition once here rather than
  // rediscovering it at each use.
  assert(wmp_move_gen->full_rack_size <= RACK_SIZE);
  memset(wmp_move_gen->nonplaythrough_has_word_of_length, false,
         sizeof(wmp_move_gen->nonplaythrough_has_word_of_length));
  // One-time full anchor slot initialization. wmp_move_gen_reset_anchors()
  // is a sparse reset keyed on the touched-anchor masks; untouched
  // slots retain their prior default values rather than being reset. The
  // calloc-zero defaults for highest_possible_equity and leftmost_start_col
  // differ from the expected-on-first-touch sentinels (EQUITY_MIN_VALUE and
  // BOARD_DIM-1 respectively), so we must seed them once here before the
  // sparse-reset protocol takes over.
  for (int i = 0; i < MAX_WMP_MOVE_GEN_ANCHORS; i++) {
    wmp_move_gen_reset_anchor_slot(wmp_move_gen, i);
  }
  memset(wmp_move_gen->touched_anchor_masks, 0,
         sizeof(wmp_move_gen->touched_anchor_masks));
}

static inline bool wmp_move_gen_is_active(const WMPMoveGen *wmp_move_gen) {
  return wmp_move_gen->wmp != NULL;
}

static const uint8_t subracks_combination_offsets[] = {
    BIT_RACK_COMBINATION_OFFSETS};

static inline uint8_t subracks_get_combination_offset(int size) {
  return subracks_combination_offsets[size];
}

static inline void
wmp_move_gen_set_subrack_tile_scores(WMPMoveGen *wmp_move_gen, int subrack_idx,
                                     const SubrackTileScores *tile_scores) {
  wmp_move_gen->nonplaythrough_tile_score_sums[subrack_idx] = tile_scores->sum;
  wmp_move_gen->nonplaythrough_highest_tile_scores[subrack_idx] =
      tile_scores->highest;
  wmp_move_gen->nonplaythrough_second_tile_scores[subrack_idx] =
      tile_scores->second;
}

// Walk only the occupied rack letters. Rescanning every BitRack alphabet lane
// at each recursion level is unnecessary when there are at most RACK_SIZE
// occupied letters.
static inline void wmp_move_gen_enumerate_compact_nonplaythrough_subracks(
    WMPMoveGen *wmp_move_gen, BitRack *current,
    const MachineLetter *rack_letters, const uint8_t *rack_letter_counts,
    const Equity *rack_letter_scores, int num_rack_letters, int rack_letter_idx,
    int count, SubrackTileScores tile_scores, LeaveMap *leave_map) {
  if (rack_letter_idx >= num_rack_letters) {
    const int insert_index = subracks_get_combination_offset(count) +
                             wmp_move_gen->count_by_size[count];
    SubrackInfo *subrack_info =
        wmp_move_gen->nonplaythrough_infos + insert_index;
    subrack_info->subrack = *current;
    wmp_move_gen->nonplaythrough_leave_values[insert_index] =
        leave_map_get_current_value(leave_map);
    wmp_move_gen_set_subrack_tile_scores(wmp_move_gen, insert_index,
                                         &tile_scores);
    wmp_move_gen->count_by_size[count]++;
    return;
  }

  const MachineLetter ml = rack_letters[rack_letter_idx];
  const int max_num_this = rack_letter_counts[rack_letter_idx];
  const Equity letter_score = rack_letter_scores[rack_letter_idx];
  for (int i = 0; i < max_num_this; i++) {
    wmp_move_gen_enumerate_compact_nonplaythrough_subracks(
        wmp_move_gen, current, rack_letters, rack_letter_counts,
        rack_letter_scores, num_rack_letters, rack_letter_idx + 1, count + i,
        subrack_tile_scores_add(tile_scores, letter_score, i), leave_map);
    bit_rack_add_letter(current, ml);
    leave_map_complement_add_letter(leave_map, ml, i);
  }
  wmp_move_gen_enumerate_compact_nonplaythrough_subracks(
      wmp_move_gen, current, rack_letters, rack_letter_counts,
      rack_letter_scores, num_rack_letters, rack_letter_idx + 1,
      count + max_num_this,
      subrack_tile_scores_add(tile_scores, letter_score, max_num_this),
      leave_map);
  for (int i = max_num_this - 1; i >= 0; i--) {
    bit_rack_take_letter(current, ml);
    leave_map_complement_take_letter(leave_map, ml, i);
  }
}

static inline void
wmp_move_gen_enumerate_nonplaythrough_subracks(WMPMoveGen *wmp_move_gen,
                                               LeaveMap *leave_map) {
  MachineLetter rack_letters[RACK_SIZE] = {0};
  uint8_t rack_letter_counts[RACK_SIZE] = {0};
  Equity rack_letter_scores[RACK_SIZE] = {0};
  int num_rack_letters = 0;
  for (int ml = BLANK_MACHINE_LETTER; ml < BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    const int count = bit_rack_get_letter(&wmp_move_gen->player_bit_rack, ml);
    if (count > 0) {
      assert(num_rack_letters < RACK_SIZE);
      rack_letters[num_rack_letters] = (MachineLetter)ml;
      rack_letter_counts[num_rack_letters] = (uint8_t)count;
      rack_letter_scores[num_rack_letters] =
          ld_get_score(wmp_move_gen->ld, (MachineLetter)ml);
      num_rack_letters++;
    }
  }
  BitRack empty = bit_rack_create_empty();
  wmp_move_gen_enumerate_compact_nonplaythrough_subracks(
      wmp_move_gen, &empty, rack_letters, rack_letter_counts,
      rack_letter_scores, num_rack_letters, 0, 0, (SubrackTileScores){0},
      leave_map);
}

static inline void
wmp_move_gen_playthrough_metadata_init(WMPMoveGen *wmp_move_gen,
                                       const Anchor *anchor) {
  wmp_move_gen->word_length = anchor->word_length;
  wmp_move_gen->num_tiles_played_through =
      anchor->word_length - anchor->tiles_to_play;
  wmp_move_gen->tiles_to_play = anchor->tiles_to_play;
}

static inline bool
wmp_move_gen_check_playthrough_full_rack_existence(WMPMoveGen *wmp_move_gen) {
  // Not necessarily a bingo (RACK_SIZE) as this could be in an endgame
  // position, but only one combination is possible, and the leave is empty.
  const int size = wmp_move_gen->full_rack_size;
  const int idx = subracks_get_combination_offset(size);
  SubrackInfo *playthrough_info = &wmp_move_gen->playthrough_infos[idx];
  playthrough_info->subrack = wmp_move_gen->player_bit_rack;
  bit_rack_add_bit_rack(&playthrough_info->subrack,
                        &wmp_move_gen->playthrough_bit_rack);
  const int word_size = size + wmp_move_gen->num_tiles_played_through;
  playthrough_info->wmp_entry = wmp_get_word_entry(
      wmp_move_gen->wmp, &playthrough_info->subrack, word_size);
  return playthrough_info->wmp_entry != NULL;
}

// When wmp_entries_precomputed is true the caller has already populated
// subrack_info->wmp_entry for each canonical subrack of this size, so the
// wmp_get_word_entry hash lookup is skipped. The per-subrack NULL check,
// has_word_of_length update, and leave-max update still run against the
// cached pointers and cached leave values.
static inline void
wmp_move_gen_check_nonplaythroughs_of_size(WMPMoveGen *wmp_move_gen, int size,
                                           bool check_leaves,
                                           bool wmp_entries_precomputed) {
  const int leave_size = wmp_move_gen->full_rack_size - size;
  wmp_move_gen->nonplaythrough_best_leave_values[leave_size] =
      check_leaves ? EQUITY_MIN_VALUE : 0;
  const int offset = subracks_get_combination_offset(size);
  const int count = wmp_move_gen->count_by_size[size];
  for (int idx_for_size = 0; idx_for_size < count; idx_for_size++) {
    SubrackInfo *subrack_info =
        &wmp_move_gen->nonplaythrough_infos[offset + idx_for_size];
    if (!wmp_entries_precomputed) {
      subrack_info->wmp_entry =
          wmp_get_word_entry(wmp_move_gen->wmp, &subrack_info->subrack, size);
    } else {
      // Entries restored from the subrack cache were resolved by the eager
      // walk that stored them.
      assert(subrack_info->wmp_entry != WMP_ENTRY_UNRESOLVED);
    }
    if (subrack_info->wmp_entry == NULL) {
      continue;
    }
    wmp_move_gen->nonplaythrough_has_word_of_length[size] = true;
    if (!check_leaves) {
      continue;
    }
    const Equity leave_value =
        wmp_move_gen->nonplaythrough_leave_values[offset + idx_for_size];
    if (leave_value >
        wmp_move_gen->nonplaythrough_best_leave_values[leave_size]) {
      wmp_move_gen->nonplaythrough_best_leave_values[leave_size] = leave_value;
    }
  }
}

// If subracks_precomputed is true the caller has already populated
// nonplaythrough_infos and count_by_size (e.g. from a per-thread rack
// cache), so we skip the enumerate_nonplaythrough_subracks step.
// If wmp_entries_precomputed is true the caller has also restored
// subrack_info->wmp_entry values, so the per-subrack wmp_get_word_entry
// hash lookup is skipped inside the size walk.
static inline void wmp_move_gen_check_nonplaythrough_existence(
    WMPMoveGen *wmp_move_gen, bool check_leaves, LeaveMap *leave_map,
    bool subracks_precomputed, bool wmp_entries_precomputed) {
  leave_map_set_current_index(leave_map,
                              (1 << wmp_move_gen->full_rack_size) - 1);
  if (!subracks_precomputed) {
    memset(wmp_move_gen->count_by_size, 0, sizeof(wmp_move_gen->count_by_size));
    wmp_move_gen_enumerate_nonplaythrough_subracks(wmp_move_gen, leave_map);
  }
  for (int size = MINIMUM_WORD_LENGTH; size <= wmp_move_gen->full_rack_size;
       size++) {
    wmp_move_gen_check_nonplaythroughs_of_size(wmp_move_gen, size, check_leaves,
                                               wmp_entries_precomputed);
  }
}

static inline bool wmp_move_gen_nonplaythrough_word_of_length_exists(
    const WMPMoveGen *wmp_move_gen, int word_length) {
  return wmp_move_gen->nonplaythrough_has_word_of_length[word_length];
}

static inline const Equity *wmp_move_gen_get_nonplaythrough_best_leave_values(
    const WMPMoveGen *wmp_move_gen) {
  return wmp_move_gen->nonplaythrough_best_leave_values;
}

static inline void wmp_move_gen_add_playthrough_letter(WMPMoveGen *wmp_move_gen,
                                                       MachineLetter ml) {
  bit_rack_add_letter(&wmp_move_gen->playthrough_bit_rack, ml);
  wmp_move_gen->num_tiles_played_through++;
}

static inline void
wmp_move_gen_increment_playthrough_blocks(WMPMoveGen *wmp_move_gen) {
  assert(wmp_move_gen->playthrough_blocks < MAX_POSSIBLE_PLAYTHROUGH_BLOCKS);
  wmp_move_gen->playthrough_blocks++;
}

static inline void
wmp_move_gen_save_playthrough_state(WMPMoveGen *wmp_move_gen) {
  wmp_move_gen->playthrough_bit_rack_copy = wmp_move_gen->playthrough_bit_rack;
  wmp_move_gen->num_tiles_played_through_copy =
      wmp_move_gen->num_tiles_played_through;
  wmp_move_gen->playthrough_blocks_copy = wmp_move_gen->playthrough_blocks;
}

static inline void
wmp_move_gen_restore_playthrough_state(WMPMoveGen *wmp_move_gen) {
  wmp_move_gen->playthrough_bit_rack = wmp_move_gen->playthrough_bit_rack_copy;
  wmp_move_gen->num_tiles_played_through =
      wmp_move_gen->num_tiles_played_through_copy;
  wmp_move_gen->playthrough_blocks = wmp_move_gen->playthrough_blocks_copy;
}

static inline bool
wmp_move_gen_has_playthrough(const WMPMoveGen *wmp_move_gen) {
  return wmp_move_gen->num_tiles_played_through > 0;
}

static inline void wmp_move_gen_reset_playthrough(WMPMoveGen *wmp_move_gen) {
  wmp_move_gen->playthrough_bit_rack = bit_rack_create_empty();
  wmp_move_gen->num_tiles_played_through = 0;
  wmp_move_gen->playthrough_blocks = 0;
}

static inline int wmp_move_gen_anchor_index(int playthrough_blocks,
                                            int tiles_played) {
  return playthrough_blocks * (RACK_SIZE + 1) + tiles_played;
}

static inline Anchor *wmp_move_gen_get_anchor(WMPMoveGen *wmp_move_gen,
                                              int playthrough_blocks,
                                              int tiles_played) {

  return &wmp_move_gen->anchors[wmp_move_gen_anchor_index(playthrough_blocks,
                                                          tiles_played)];
}

static inline void wmp_move_gen_maybe_update_anchor(WMPMoveGen *wmp_move_gen,
                                                    int tiles_played,
                                                    int word_length,
                                                    int start_col, Equity score,
                                                    Equity equity) {
  assert(start_col >= 0 && start_col < BOARD_DIM);
  const int slot_idx =
      wmp_move_gen_anchor_index(wmp_move_gen->playthrough_blocks, tiles_played);
  Anchor *anchor = &wmp_move_gen->anchors[slot_idx];
  // Marking the slot touched is idempotent, so it is done on every update:
  // testing for the first touch instead mispredicted.
  wmp_move_gen->touched_anchor_masks[slot_idx / 64] |= 1ULL << (slot_idx % 64);
  anchor->tiles_to_play = tiles_played;
  anchor->playthrough_blocks = wmp_move_gen->playthrough_blocks;
  anchor->word_length = word_length;
  // Unconditional stores of the extremes let these compile to selects.
  anchor->leftmost_start_col = start_col < anchor->leftmost_start_col
                                   ? start_col
                                   : anchor->leftmost_start_col;
  anchor->rightmost_start_col = start_col > anchor->rightmost_start_col
                                    ? start_col
                                    : anchor->rightmost_start_col;
  anchor->highest_possible_equity = equity > anchor->highest_possible_equity
                                        ? equity
                                        : anchor->highest_possible_equity;
  anchor->highest_possible_score = score > anchor->highest_possible_score
                                       ? score
                                       : anchor->highest_possible_score;
}

// Widens the tile bound of the anchor slot of the current playthrough to hold
// for a placement of tiles_played tiles, whose squares score fixed_score
// whatever is played on them and multiply its tiles by descending_multipliers.
static inline void
wmp_move_gen_update_anchor_tile_bound(WMPMoveGen *wmp_move_gen,
                                      int tiles_played, Equity fixed_score,
                                      const uint16_t *descending_multipliers) {
  WMPTileBound *tile_bound =
      &wmp_move_gen->anchor_tile_bounds[wmp_move_gen_anchor_index(
          wmp_move_gen->playthrough_blocks, tiles_played)];
  tile_bound->fixed_score = fixed_score > tile_bound->fixed_score
                                ? fixed_score
                                : tile_bound->fixed_score;
  for (int mul_idx = 0; mul_idx < WMP_TILE_BOUND_MULTIPLIERS; mul_idx++) {
    const int32_t multiplier = descending_multipliers[mul_idx];
    tile_bound->multipliers[mul_idx] =
        multiplier > tile_bound->multipliers[mul_idx]
            ? multiplier
            : tile_bound->multipliers[mul_idx];
  }
}

static inline void wmp_move_gen_set_playthrough_bit_rack(
    WMPMoveGen *wmp_move_gen, const Anchor *anchor, const Square *row_cache) {
  wmp_move_gen_reset_playthrough(wmp_move_gen);
  wmp_move_gen->playthrough_positions = 0;
  if (anchor->playthrough_blocks == 0) {
    assert(anchor->word_length == anchor->tiles_to_play);
    return;
  }
  // Every placement of this anchor plays through the same board letters.
  // Stop at the last one, even when the word ends in several empty squares.
  const int expected = anchor->word_length - anchor->tiles_to_play;
  assert(expected > 0);
#ifndef NDEBUG
  int blocks_found = 0;
#endif
  for (int col = anchor->rightmost_start_col; col < BOARD_DIM; col++) {
    const MachineLetter ml = row_cache[col].letter;
    if (ml == ALPHABET_EMPTY_SQUARE_MARKER) {
      continue;
    }
#ifndef NDEBUG
    if (col == anchor->rightmost_start_col ||
        row_cache[col - 1].letter == ALPHABET_EMPTY_SQUARE_MARKER) {
      blocks_found++;
    }
#endif
    wmp_move_gen_add_playthrough_letter(wmp_move_gen,
                                        get_unblanked_machine_letter(ml));
    wmp_move_gen->playthrough_positions |= 1U << col;
    if (wmp_move_gen->num_tiles_played_through == expected) {
      // A short tile count could otherwise stop inside the final block.
      assert(col + 1 == BOARD_DIM ||
             row_cache[col + 1].letter == ALPHABET_EMPTY_SQUARE_MARKER);
      break;
    }
  }
  assert(wmp_move_gen->num_tiles_played_through == expected);
  assert(blocks_found == anchor->playthrough_blocks);
}

static inline int
wmp_move_gen_get_num_subrack_combinations(const WMPMoveGen *wmp_move_gen) {
  return wmp_move_gen->count_by_size[wmp_move_gen->tiles_to_play];
}

static inline const BitRack *
wmp_move_gen_get_nonplaythrough_subrack(const WMPMoveGen *wmp_move_gen,
                                        int idx_for_size) {
  const int offset =
      subracks_get_combination_offset(wmp_move_gen->tiles_to_play);
  return &wmp_move_gen->nonplaythrough_infos[offset + idx_for_size].subrack;
}

// An anchor's bounds on the scores of a subrack's plays, each with the terms of
// the equity all its plays share added: the anchor's score bound, and its tile
// bound (see WMPTileBound) as a sum over the tile scores kept for a subrack.
// The bound is
//
//   fixed_score + highest_weight * highest + second_weight * second
//               + sum_weight * sum
typedef struct WMPSubrackBounds {
  int64_t anchor_score;
  int64_t fixed_score;
  int32_t highest_weight;
  int32_t second_weight;
  int32_t sum_weight;
} WMPSubrackBounds;

static inline WMPSubrackBounds
wmp_move_gen_get_subrack_bounds(const WMPMoveGen *wmp_move_gen,
                                const Anchor *anchor, Equity shared_terms) {
  const WMPTileBound *tile_bound =
      &wmp_move_gen->heap_tile_bounds[anchor->insertion_idx];
  const int32_t *multipliers = tile_bound->multipliers;
  return (WMPSubrackBounds){
      .anchor_score = (int64_t)anchor->highest_possible_score + shared_terms,
      .fixed_score = (int64_t)tile_bound->fixed_score + shared_terms,
      .highest_weight = multipliers[0] - multipliers[2],
      .second_weight = multipliers[1] - multipliers[2],
      .sum_weight = multipliers[2]};
}

// 1 when the leave of the nonplaythrough subrack at subrack_idx plus each of
// its score bounds reaches leave_cutoff, else 0.
static inline __attribute__((always_inline)) uint64_t
wmp_move_gen_subrack_leave_kept(const WMPMoveGen *wmp_move_gen, int subrack_idx,
                                const WMPSubrackBounds *bounds,
                                int64_t leave_cutoff) {
  const int64_t tile_bound =
      bounds->fixed_score +
      (int64_t)bounds->highest_weight *
          wmp_move_gen->nonplaythrough_highest_tile_scores[subrack_idx] +
      (int64_t)bounds->second_weight *
          wmp_move_gen->nonplaythrough_second_tile_scores[subrack_idx] +
      (int64_t)bounds->sum_weight *
          wmp_move_gen->nonplaythrough_tile_score_sums[subrack_idx];
  const int64_t score_bound =
      tile_bound < bounds->anchor_score ? tile_bound : bounds->anchor_score;
  return (uint64_t)(wmp_move_gen->nonplaythrough_leave_values[subrack_idx] +
                        score_bound >=
                    leave_cutoff);
}

// What a subrack's leave must reach for a score bound to reach leave_cutoff. A
// threshold below every Equity keeps every subrack either way. One above every
// Equity would drop them all and may keep one here, which is safe.
static inline int32_t wmp_move_gen_leave_threshold(int64_t leave_cutoff,
                                                   int64_t score_bound) {
  const int64_t threshold = leave_cutoff - score_bound;
  if (threshold < INT32_MIN) {
    return INT32_MIN;
  }
  return threshold > INT32_MAX ? INT32_MAX : (int32_t)threshold;
}

// Bit i of the result is wmp_move_gen_subrack_leave_kept for the subrack at
// offset + i, of count, for a cutoff an equity can reach.
//
// Each score bound gives a threshold for the leave plus the bound's terms in
// the subrack's own tiles. The thresholds are found once, and the subracks are
// then compared in groups with no dependence between them, which the compiler
// turns into vector compares. Each result is a byte, and a multiplication
// gathers a group's bytes into bits.
static inline __attribute__((always_inline)) uint64_t
wmp_move_gen_get_leave_kept_subracks(const WMPMoveGen *wmp_move_gen, int offset,
                                     int count, const WMPSubrackBounds *bounds,
                                     int64_t leave_cutoff) {
  const int32_t anchor_threshold =
      wmp_move_gen_leave_threshold(leave_cutoff, bounds->anchor_score);
  const int32_t tile_threshold =
      wmp_move_gen_leave_threshold(leave_cutoff, bounds->fixed_score);
  const int32_t highest_weight = bounds->highest_weight;
  const int32_t second_weight = bounds->second_weight;
  const int32_t sum_weight = bounds->sum_weight;
  const Equity *leave_values =
      &wmp_move_gen->nonplaythrough_leave_values[offset];
  const Equity *highest_tile_scores =
      &wmp_move_gen->nonplaythrough_highest_tile_scores[offset];
  const Equity *second_tile_scores =
      &wmp_move_gen->nonplaythrough_second_tile_scores[offset];
  const Equity *tile_score_sums =
      &wmp_move_gen->nonplaythrough_tile_score_sums[offset];
  uint8_t kept_bytes[WMP_MOVE_GEN_SUBRACKS_PER_MASK];
  const int padded_count = (count + WMP_LEAVE_KEPT_GROUP_SIZE - 1) &
                           ~(WMP_LEAVE_KEPT_GROUP_SIZE - 1);
  for (int i = 0; i < padded_count; i++) {
    const int32_t leave_and_tiles =
        leave_values[i] + highest_weight * highest_tile_scores[i] +
        second_weight * second_tile_scores[i] + sum_weight * tile_score_sums[i];
    kept_bytes[i] = (uint8_t)(leave_values[i] >= anchor_threshold) &
                    (uint8_t)(leave_and_tiles >= tile_threshold);
  }
  uint64_t leave_kept = 0;
  for (int i = 0; i < padded_count; i += WMP_LEAVE_KEPT_GROUP_SIZE) {
    uint64_t group;
    memcpy(&group, &kept_bytes[i], sizeof(group));
    // Byte k of the group, 0 or 1, lands on bit 56 + k of the product.
    leave_kept |= ((group * 0x0102040810204080ULL) >> 56) << i;
  }
  return count == WMP_MOVE_GEN_SUBRACKS_PER_MASK
             ? leave_kept
             : leave_kept & (((uint64_t)1 << count) - 1);
}

// Bit i of the result marks subrack first_idx + i of the current anchor's size
// as a candidate that might record a play. The leave check runs first when
// prune_by_leave is set. The caller must ensure the cutoff cannot fall.
//
// For playthroughs, this prepares the combined keys for subracks that pass
// the leave check. Only call wmp_move_gen_get_subrack_words for set bits in
// this anchor's mask. Skipped slots can still hold an earlier anchor's keys.
//
// The filter tests those combined keys and any unresolved nonplaythrough
// keys that pass the leave check. It always accepts keys with blanks.
// Resolved nonplaythroughs use their cached entry and skip the filter.
//
// Bits in *filter_misses mark unresolved nonplaythroughs rejected by the
// filter. The caller records these misses with wmp_move_gen_resolve_filter_miss
// as it reaches them in the walk.
static inline __attribute__((always_inline)) uint64_t
wmp_move_gen_get_candidate_subracks(WMPMoveGen *wmp_move_gen, int first_idx,
                                    int count, bool lazy, bool prune_by_leave,
                                    const WMPSubrackBounds *bounds,
                                    Equity cutoff, uint64_t *filter_misses) {
  assert(count <= WMP_MOVE_GEN_SUBRACKS_PER_MASK);
  const int offset =
      subracks_get_combination_offset(wmp_move_gen->tiles_to_play) + first_idx;
  const bool is_playthrough =
      wmp_move_gen->word_length > wmp_move_gen->tiles_to_play;
  const SubrackInfo *nonplaythrough_infos =
      &wmp_move_gen->nonplaythrough_infos[offset];
  // With no prune every subrack passes, whatever its leave value holds.
  const uint64_t all_subracks = count == WMP_MOVE_GEN_SUBRACKS_PER_MASK
                                    ? ~(uint64_t)0
                                    : ((uint64_t)1 << count) - 1;
  const uint64_t leave_kept =
      prune_by_leave ? wmp_move_gen_get_leave_kept_subracks(
                           wmp_move_gen, offset, count, bounds, cutoff)
                     : all_subracks;
  uint64_t candidates = 0;
  if (!lazy && !is_playthrough) {
    for (int bit_idx = 0; bit_idx < count; bit_idx++) {
      candidates |= (uint64_t)(nonplaythrough_infos[bit_idx].wmp_entry != NULL)
                    << bit_idx;
    }
    *filter_misses = 0;
    return candidates & leave_kept;
  }
  const WMPForLength *wfl =
      wmp_get_for_length(wmp_move_gen->wmp, wmp_move_gen->word_length);
  // A playthrough anchor's lookup decides alone, so every subrack kept is
  // looked up. On the lazy nonplaythrough path, only the unresolved ones are,
  // and a resolved one is a candidate when its entry is not NULL.
  uint64_t looked_up = leave_kept;
  if (!is_playthrough) {
    looked_up = 0;
    for (uint64_t remaining = leave_kept; remaining != 0;
         remaining &= remaining - 1) {
      const int bit_idx = wmp_move_gen_get_lowest_set_bit(remaining);
      const WMPEntry *entry = nonplaythrough_infos[bit_idx].wmp_entry;
      looked_up |= (uint64_t)(entry == WMP_ENTRY_UNRESOLVED) << bit_idx;
      candidates |= (uint64_t)(entry != NULL && entry != WMP_ENTRY_UNRESOLVED)
                    << bit_idx;
    }
  }
  uint64_t may_have_words_mask = 0;
  for (uint64_t remaining = looked_up; remaining != 0;
       remaining &= remaining - 1) {
    const int bit_idx = wmp_move_gen_get_lowest_set_bit(remaining);
    // Form the playthrough key only for subracks that survived the leave
    // cutoff. Keep it for the word lookup if the filter accepts the key.
    const BitRack *subrack = &nonplaythrough_infos[bit_idx].subrack;
    if (is_playthrough) {
      BitRack *combined =
          &wmp_move_gen->playthrough_infos[offset + bit_idx].subrack;
      *combined = *subrack;
      bit_rack_add_bit_rack(combined, &wmp_move_gen->playthrough_bit_rack);
      subrack = combined;
    }
    // Test the filter unconditionally so its loads can overlap.
    const uint64_t has_blank =
        (uint64_t)(bit_rack_get_letter(subrack, BLANK_MACHINE_LETTER) != 0);
    may_have_words_mask |=
        (has_blank | (uint64_t)wfl_blankless_rack_may_have_words(wfl, subrack))
        << bit_idx;
  }
  *filter_misses = is_playthrough ? 0 : looked_up & ~may_have_words_mask;
  return candidates | may_have_words_mask;
}

// Stores the NULL that looking up this lazy nonplaythrough subrack would
// store, given that the filter rejected it, in the subrack and in the rack's
// cache.
static inline void wmp_move_gen_resolve_filter_miss(WMPMoveGen *wmp_move_gen,
                                                    int idx_for_size) {
  const int subrack_idx =
      subracks_get_combination_offset(wmp_move_gen->tiles_to_play) +
      idx_for_size;
  SubrackInfo *subrack_info = &wmp_move_gen->nonplaythrough_infos[subrack_idx];
  assert(subrack_info->wmp_entry == WMP_ENTRY_UNRESOLVED);
  assert(wmp_get_word_entry(wmp_move_gen->wmp, &subrack_info->subrack,
                            wmp_move_gen->word_length) == NULL);
  subrack_info->wmp_entry = NULL;
  if (wmp_move_gen->nonplaythrough_wmp_entry_cache != NULL) {
    wmp_move_gen->nonplaythrough_wmp_entry_cache[subrack_idx] = NULL;
  }
}

// The candidate subrack at subrack_idx of nonplaythrough_infos, or of
// playthrough_infos if the anchor plays through tiles, with its word entry
// looked up if it was not yet. The entry is NULL if it has no words.
static inline __attribute__((always_inline)) SubrackInfo *
wmp_move_gen_look_up_subrack(WMPMoveGen *wmp_move_gen, int subrack_idx,
                             bool lazy) {
  const bool is_playthrough =
      wmp_move_gen->word_length > wmp_move_gen->tiles_to_play;
  SubrackInfo *subrack_info =
      is_playthrough ? &wmp_move_gen->playthrough_infos[subrack_idx]
                     : &wmp_move_gen->nonplaythrough_infos[subrack_idx];
  if (is_playthrough) {
    subrack_info->wmp_entry = wmp_get_word_entry(
        wmp_move_gen->wmp, &subrack_info->subrack, wmp_move_gen->word_length);
  } else if (lazy && subrack_info->wmp_entry == WMP_ENTRY_UNRESOLVED) {
    subrack_info->wmp_entry = wmp_get_word_entry(
        wmp_move_gen->wmp, &subrack_info->subrack, wmp_move_gen->word_length);
    if (wmp_move_gen->nonplaythrough_wmp_entry_cache != NULL) {
      wmp_move_gen->nonplaythrough_wmp_entry_cache[subrack_idx] =
          subrack_info->wmp_entry;
    }
  }
  return subrack_info;
}

// Called once per candidate subrack from the hottest loop in wordmap_gen.
// clang inlines it there while it has a single caller; a second caller
// anywhere in that translation unit flips the cost model and turns the loop
// into a call per subrack (measured: about -5% sim throughput). Pin it.
static inline __attribute__((always_inline)) bool
wmp_move_gen_get_subrack_words(WMPMoveGen *wmp_move_gen, int idx_for_size,
                               bool lazy, WMPBlankWordCache *blank_cache) {
  const int offset =
      subracks_get_combination_offset(wmp_move_gen->tiles_to_play);
  const int subrack_idx = offset + idx_for_size;
  const bool is_playthrough =
      wmp_move_gen->word_length > wmp_move_gen->tiles_to_play;
  const SubrackInfo *subrack_info =
      wmp_move_gen_look_up_subrack(wmp_move_gen, subrack_idx, lazy);

  if (subrack_info->wmp_entry == NULL) {
    return false;
  }

  assert(wmp_move_gen->word_length >= MINIMUM_WORD_LENGTH);
  assert(wmp_move_gen->word_length <= BOARD_DIM);

  if (bit_rack_get_letter(&subrack_info->subrack, BLANK_MACHINE_LETTER) == 0) {
    // Blankless: point directly at the WMP's contiguous word storage
    // instead of copying the words into the buffer.
    wmp_move_gen->words = wmp_entry_get_blankless_words(
        subrack_info->wmp_entry,
        wmp_get_for_length(wmp_move_gen->wmp, wmp_move_gen->word_length),
        wmp_move_gen->word_length, &wmp_move_gen->num_words);
    assert(wmp_move_gen->num_words > 0);
    return true;
  }

#ifdef MAGPIE_BIG
  wmp_move_gen->words = wmp_blank_word_cache_get_words(
      blank_cache, wmp_move_gen->wmp, &subrack_info->subrack,
      wmp_move_gen->word_length, is_playthrough ? -1 : subrack_idx,
      &wmp_move_gen->num_words);
  return wmp_move_gen->num_words > 0;
#else
  if (!is_playthrough && blank_cache->offsets[subrack_idx] != 0) {
    wmp_move_gen->words =
        blank_cache->words + blank_cache->offsets[subrack_idx] - 1;
    wmp_move_gen->num_words = blank_cache->word_counts[subrack_idx];
    return true;
  }
  // A playthrough's key also includes board letters, so its canonical rack
  // index alone cannot identify its words. Keep those expansions in scratch.
  // Reserve the maximum write, including inline-copy slack, before choosing
  // the cache buffer. Running out of space never changes the generated words.
  const bool cache_words =
      !is_playthrough &&
      blank_cache->used_bytes <= WMP_BLANK_WORD_CACHE_BYTES -
                                     WMP_RESULT_BUFFER_SIZE -
                                     WMP_WORD_BUFFER_SLACK_BYTES;
  MachineLetter *buffer = cache_words
                              ? blank_cache->words + blank_cache->used_bytes
                              : wmp_move_gen->buffer;
  const int result_bytes = wmp_entry_write_words_to_buffer(
      subrack_info->wmp_entry, wmp_move_gen->wmp, &subrack_info->subrack,
      wmp_move_gen->word_length, buffer);
  assert(result_bytes > 0);
  assert(result_bytes % wmp_move_gen->word_length == 0);
  wmp_move_gen->num_words = result_bytes / wmp_move_gen->word_length;
  wmp_move_gen->words = buffer;
  if (cache_words) {
    blank_cache->offsets[subrack_idx] = (uint16_t)(blank_cache->used_bytes + 1);
    blank_cache->word_counts[subrack_idx] = (uint16_t)wmp_move_gen->num_words;
    blank_cache->used_bytes += result_bytes;
  }
  return true;
#endif
}

static inline void wmp_move_gen_add_anchors(WMPMoveGen *wmp_move_gen, int row,
                                            int col, int last_anchor_col,
                                            int dir,
                                            Equity inference_cutoff_equity,
                                            AnchorHeap *anchor_heap) {
  for (int word_idx = 0; word_idx < WMP_ANCHOR_MASK_WORDS; word_idx++) {
    uint64_t touched = wmp_move_gen->touched_anchor_masks[word_idx];
    while (touched != 0) {
      const int slot_idx =
          word_idx * 64 + wmp_move_gen_get_lowest_set_bit(touched);
      const Anchor *anchor = &wmp_move_gen->anchors[slot_idx];

      // Skip subanchors whose highest possible equity is below the cutoff
      // threshold. This is safe when cutoff_equity is fixed (as in inference
      // with stop_on_threshold).
      if (inference_cutoff_equity == EQUITY_MAX_VALUE ||
          anchor->highest_possible_equity >= inference_cutoff_equity) {
        assert(anchor->word_length >= MINIMUM_WORD_LENGTH);
        assert(anchor->word_length <= wmp_move_gen->wmp->board_dim);
        wmp_move_gen->heap_tile_bounds[anchor_heap->insertions] =
            wmp_move_gen->anchor_tile_bounds[slot_idx];
        anchor_heap_add_unheaped_wmp_anchor(
            anchor_heap, row, col, last_anchor_col, anchor->leftmost_start_col,
            anchor->rightmost_start_col, dir, anchor->highest_possible_equity,
            anchor->highest_possible_score, anchor->tiles_to_play,
            anchor->playthrough_blocks, anchor->word_length);
      }
      wmp_move_gen_reset_anchor_slot(wmp_move_gen, slot_idx);
      touched &= touched - 1;
    }
    // Emitting resets every touched slot, so the next anchor's reset finds
    // nothing to walk.
    wmp_move_gen->touched_anchor_masks[word_idx] = 0;
  }
}

static inline const MachineLetter *
wmp_move_gen_get_word(const WMPMoveGen *wmp_move_gen, int word_idx) {
  return wmp_move_gen->words + word_idx * wmp_move_gen->word_length;
}

static inline Equity
wmp_move_gen_get_leave_value(const WMPMoveGen *wmp_move_gen, int subrack_idx) {
  const int offset =
      subracks_get_combination_offset(wmp_move_gen->tiles_to_play);
  return wmp_move_gen->nonplaythrough_leave_values[offset + subrack_idx];
}
#endif
