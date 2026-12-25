#ifndef PAT_FEATURES_H
#define PAT_FEATURES_H

#include "../def/pat_defs.h"
#include "board.h"
#include "equity.h"
#include "kwg.h"
#include "letter_distribution.h"
#include "move.h"
#include "pat.h"
#include "rack.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Feature extraction: the lane walks that measure the opponent's access to
// premium squares, shared by evaluation (pat_eval.h) and training
// (pat_gen.h).

static inline int pat_ctz(uint64_t bits) {
#if defined(__has_builtin) && __has_builtin(__builtin_ctzll)
  return __builtin_ctzll(bits);
#else
  int count = 0;
  while (!(bits & 1)) {
    bits >>= 1;
    count++;
  }
  return count;
#endif
}

// Index of the highest set bit in a nonzero lane mask.
static inline int pat_highest_set_bit(uint32_t bits) {
#if defined(__has_builtin) && __has_builtin(__builtin_clz)
  return 31 - __builtin_clz(bits);
#else
  int index = 0;
  while (bits > 1) {
    bits >>= 1;
    index++;
  }
  return index;
#endif
}

enum {
  PAT_HOOK_SET_CACHE_BITS = 12,
  PAT_HOOK_SET_CACHE_SIZE = 1 << PAT_HOOK_SET_CACHE_BITS,
  // A letter takes six bits of a PATHookSetCache key, which has room for
  // this many and the gap between those before and after the square.
  PAT_HOOK_SET_LETTER_BITS = 6,
  PAT_HOOK_SET_MAX_LETTERS = 9,
};

// The letters that fit a square, by the letters on both sides of it across
// the lane: the cross sets pat_fresh_cross_set resolves on the word graph,
// remembered for as long as the graph is alive and the same. Belongs to one
// thread.
typedef struct PATHookSetCache {
  // NULL when the cache is empty.
  const KWG *kwg;
  bool woadwage;
  // For a single letter just before the square ([1]) or just after it ([0]):
  // the cross set, with bit 0, which none has, set once it is known.
  uint64_t lone_letter_sets[2][MAX_ALPHABET_SIZE];
  struct {
    // Never 0 for an entry in use.
    uint64_t key;
    uint64_t cross_set;
  } entries[PAT_HOOK_SET_CACHE_SIZE];
} PATHookSetCache;

// Overlay describing the candidate move's fresh tiles on top of the
// pre-move board. hook_flex approximates the flexibility of hooks and
// floaters the move itself creates, whose real cross and extension sets do
// not exist yet, unless kwg (hooks) or run_kwg (floater runs) resolves them.
typedef struct PATMoveOverlay {
  const Move *move;
  int row_start;
  int col_start;
  int row_end;
  int col_end;
  bool vertical;
  const uint8_t *hook_flex;
  // Non-NULL when hooks the move creates are to be resolved exactly (see
  // pat_fresh_cross_set); the lane cache goes with it.
  const KWG *kwg;
  const Square *lanes;
  // The hooks on kwg already resolved, or NULL to remember none.
  PATHookSetCache *hook_sets;
  // Non-NULL when floater runs the move places a tile in are to be resolved
  // exactly (see PATWeights.exact_fresh_runs).
  const KWG *run_kwg;
  // Whether the words are woadwage's, which may be two of the lexicon's run
  // together: created hooks are then woadwage cross sets, and fresh runs,
  // like the board's runs in woadwage, extend by any letter.
  bool woadwage;
} PATMoveOverlay;

// Fills unseen_counts (MAX_ALPHABET_SIZE entries) with the tiles neither on
// the board nor on player_rack (NULL: none).
void pat_compute_unseen_counts(const Square *lanes,
                               const LetterDistribution *ld,
                               const Rack *player_rack, uint8_t *unseen_counts);
// Lists premium squares and returns their count. With include_covered the
// arrays must hold BOARD_DIM * BOARD_DIM entries. Otherwise the list is
// limited to PAT_MAX_PREMIUM empty premiums.
int pat_find_premium_squares(const Square *lanes, bool include_covered,
                             uint8_t *premium_rows, uint8_t *premium_cols,
                             uint8_t *premium_classes);
// Lists up to PAT_MAX_DD windows between consecutive word multipliers
// within PAT_DD_MAX_SPAN squares of each other and returns their count.
int pat_find_dd(const Square *lanes, uint8_t *dd_dirs, uint8_t *dd_lanes,
                uint8_t *dd_los, uint8_t *dd_his, uint8_t *dd_tiers);
// The first hook and floater-value features of a premium class's channels.
void pat_class_channel_bases(int premium_class, int *hook_base,
                             int *float_score_base);
// Lists in feature_indexes the features a scan of a unit in unit_group (see
// PAT_NUM_UNIT_GROUPS) can write, and returns how many. Every other feature
// of the unit's row stays zero, so a dot product over the group's features
// alone equals the full one.
int pat_unit_group_features(int unit_group, uint8_t *feature_indexes);

// What a board square offers a scan before any move is laid on it (see
// pat_effective_cross_info), remembered per position so that the many scans
// that walk the same square work it out once.
enum {
  PAT_SQUARE_INFO_KNOWN = 1,
  PAT_SQUARE_INFO_DEAD = 2,
  PAT_SQUARE_INFO_HOOKY = 4,
  PAT_SQUARE_INFO_EXPOSURE_KNOWN = 8,
};
typedef struct PATSquareInfoCache {
  uint8_t states[2][BOARD_DIM][BOARD_DIM];
  // The premium word multiplier the remembered exposure was worked out for.
  uint8_t exposure_multipliers[2][BOARD_DIM][BOARD_DIM];
  int32_t flexes[2][BOARD_DIM][BOARD_DIM];
  int32_t score_exposures[2][BOARD_DIM][BOARD_DIM];
  uint64_t letter_sets[2][BOARD_DIM][BOARD_DIM];
} PATSquareInfoCache;

// Reset whenever the board or unseen tile counts change.
static inline void pat_square_info_cache_reset(PATSquareInfoCache *cache) {
  memset(cache->states, 0, sizeof(cache->states));
}

// Unseen counts are bytes.
enum { PAT_MAX_UNSEEN_PLANES = 8 };

// The unseen counts by bit: bit L of plane k is bit k of the count of letter
// L, so that the unseen tiles of a set are counted a plane at a time.
typedef struct PATUnseenPlanes {
  int num_planes;
  uint64_t planes[PAT_MAX_UNSEEN_PLANES];
} PATUnseenPlanes;

void pat_load_unseen_planes(PATUnseenPlanes *unseen_planes,
                            const uint8_t *unseen_counts);

// What one lane's squares give the walks of its units, so that a unit's
// penalty can be summed from them without filling in a feature row. Bit i of a
// mask is lane square i.
typedef struct PATLane {
  uint32_t tiles;
  // Where a walk ends: bricks, and empty squares no letter fits.
  uint32_t stops;
  // The squares a walk adds something for: tiles, and hooks. values holds a
  // tile's points (0 for a blank) or a hook's flexibility.
  uint32_t items;
  // A window does not resolve the hooks a move creates (see
  // pat_scan_dd_unit), so it has its own stops and hooks.
  uint32_t window_stops;
  uint32_t window_hooks;
  int16_t values[BOARD_DIM];
} PATLane;

// What the walks from triple word squares read besides.
typedef struct PATTripleLane {
  // The empty triple word squares.
  uint32_t triples;
  // The tiles the move places.
  uint32_t fresh;
  MachineLetter letters[BOARD_DIM];
  // Each hook's score exposure (see PAT_FEATURE_HOOK_SCORE_START).
  int32_t exposures[BOARD_DIM];
  // The flexibility of each run of tiles towards a premium below it ([0]) or
  // above it ([1]), at the run's square nearest that premium;
  // PAT_RUN_FLEX_UNKNOWN until pat_get_run_flex works it out.
  int16_t run_flexes[2][BOARD_DIM];
} PATTripleLane;

enum { PAT_RUN_FLEX_UNKNOWN = -1 };

// Reads a lane of the board as it stands, and with triple_lane what the walks
// from its triple word squares need. Exposures are worked out only when
// score_channels says so (see pat_scan_unit).
void pat_load_lane(PATLane *pat_lane, PATTripleLane *triple_lane,
                   const Square *lanes, const LetterDistribution *ld,
                   const uint8_t *unseen_counts,
                   const PATUnseenPlanes *unseen_planes, int dir,
                   int lane_index, bool score_channels);
// The same for the board after a move, from the lane as it stands. Returns
// false, writing neither lane, when the move changes nothing on it. The lane
// the move lies on as it stood, if loaded, saves asking the board about it.
bool pat_load_lane_after_move(
    PATLane *pat_lane, PATTripleLane *triple_lane, const PATLane *lane_before,
    const PATTripleLane *triple_lane_before, const PATLane *move_lane_before,
    const Square *lanes, const LetterDistribution *ld,
    const uint8_t *unseen_counts, const PATUnseenPlanes *unseen_planes, int dir,
    int lane_index, bool score_channels, const PATMoveOverlay *overlay);
// The flexibility of the run of run_length tiles whose square nearest the
// premium is nearest_idx, for a premium below the run (side 1) or above it
// (side -1): how many unseen tiles could extend it towards the premium.
int pat_get_run_flex(PATTripleLane *triple_lane, const Square *lanes,
                     const PATUnseenPlanes *unseen_planes,
                     const PATWeights *pat, int dir, int lane_index,
                     int nearest_idx, int run_length, int side,
                     const PATMoveOverlay *overlay);

// Scans one premium square's walk along dir, or one window, adding its
// features to features; see the definitions for the parameters.
void pat_scan_unit(const Square *lanes, const LetterDistribution *ld,
                   const uint8_t *unseen_counts, const PATWeights *pat,
                   int premium_row, int premium_col, int premium_class, int dir,
                   const PATMoveOverlay *overlay, int32_t *features,
                   int *extent_lo, int *extent_hi, int opponent_rack_size,
                   uint64_t *hook_letters_out, bool score_channels,
                   PATSquareInfoCache *square_cache);
void pat_scan_dd_unit(const Square *lanes, const uint8_t *unseen_counts,
                      int dir, int lane_index, int lo, int hi, int tier,
                      const PATMoveOverlay *overlay, int32_t *features,
                      int *extent_lo, int *extent_hi, int opponent_rack_size,
                      uint64_t *hook_letters_out,
                      PATSquareInfoCache *square_cache);
// The weights' dot product with a feature row, and the clamp that keeps it
// in [EQUITY_MIN_VALUE, 0].
int64_t pat_dot_raw(const PATWeights *pat, const int32_t *features);
Equity pat_clamp_dot(int64_t acc);
Equity pat_dot(const PATWeights *pat, const int32_t *features);
// Extracts the feature vector for the board as it stands (no move overlay),
// for the context baseline and for training on post-move boards. features has
// PAT_NUM_FEATURES elements. pat supplies the per-letter tables the floater
// channels read; NULL zeroes those channels. opponent_rack_size is the tile
// count only; pass RACK_SIZE if unknown.
void pat_extract_features(const Square *lanes, const LetterDistribution *ld,
                          const Rack *player_rack, const PATWeights *pat,
                          int opponent_rack_size, int32_t *features);
// The feature row to regress on when per-unit penalties combine with a gamma
// below one: gamma times every unit plus the remaining (1 - gamma) of the unit
// the current weights rank worst, so its dot product with the weights is the
// combined term. Iterating training generations converges on the fixed point.
// features has PAT_NUM_FEATURES elements.
void pat_extract_features_combined(const Square *lanes,
                                   const LetterDistribution *ld,
                                   const Rack *player_rack,
                                   const PATWeights *pat,
                                   int opponent_rack_size, double *features);

#endif
