#include "pat_eval.h"

#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/pat_defs.h"
#include "../def/rack_defs.h"
#include "board.h"
#include "equity.h"
#include "kwg.h"
#include "letter_distribution.h"
#include "move.h"
#include "pat.h"
#include "pat_features.h"
#include "pat_lexicon.h"
#include "pat_utility.h"
#include "rack.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static_assert(PAT_NUM_FEATURES <= UINT8_MAX + 1,
              "group feature indexes are bytes");

// The weights' product with a unit's feature row, over only the weighted
// features the unit's group can write; the row's other terms are zero.
// A context without walks (see PATEvalContext.has_walks) uses this one.
static Equity pat_dot_unit(const PATEvalContext *pat_eval_ctx, int unit_group,
                           const int32_t *features) {
  const uint8_t *feature_index = pat_eval_ctx->group_feature_index[unit_group];
  const Equity *feature_weight = pat_eval_ctx->group_feature_weight[unit_group];
  const int num_features = pat_eval_ctx->group_num_features[unit_group];
  int64_t acc = 0;
  for (int group_idx = 0; group_idx < num_features; group_idx++) {
    acc +=
        (int64_t)feature_weight[group_idx] * features[feature_index[group_idx]];
  }
  const Equity penalty = pat_clamp_dot(acc);
  assert(penalty == pat_dot(pat_eval_ctx->weights, features));
  return penalty;
}

// The per-row and per-column unit masks are 64-bit.
static_assert(PAT_MASK_WORDS >= 1, "unit masks need at least one word");

// The affected-unit set outgrew one word when the lesser premium squares
// joined the scan, so it is a small fixed bitset. All of these are hot: the
// per-move path builds one and walks its bits.
static inline void pat_mask_clear(uint64_t *mask) {
  for (int word = 0; word < PAT_MASK_WORDS; word++) {
    mask[word] = 0;
  }
}

static inline void pat_mask_set(uint64_t *mask, int unit_index) {
  mask[unit_index / 64] |= (uint64_t)1 << (unit_index % 64);
}

static inline bool pat_mask_test(const uint64_t *mask, int unit_index) {
  return (mask[unit_index / 64] >> (unit_index % 64)) & 1;
}

static inline void pat_mask_or_into(uint64_t *dst, const uint64_t *src) {
  for (int word = 0; word < PAT_MASK_WORDS; word++) {
    dst[word] |= src[word];
  }
}

// Combines the per-unit penalties into the position's defense term. The
// opponent plays one move next turn, so two open lanes are not two separate
// losses: the worst route is charged in full and every other route at
// gamma, which is a convex combination of the minimum and the sum. Gamma 1
// is the plain sum. Being a convex combination of non-positive values the
// result is non-positive, and it is nondecreasing in every unit penalty,
// which is what lets the shadow bound below zero out the units a move can
// reach.
static Equity pat_combine(int64_t worst, int64_t sum, double combine_gamma) {
  double combined =
      (1.0 - combine_gamma) * (double)worst + combine_gamma * (double)sum;
  if (combined > 0.0) {
    combined = 0.0;
  }
  if (combined < (double)EQUITY_MIN_VALUE) {
    combined = (double)EQUITY_MIN_VALUE;
  }
  return (Equity)llround(combined);
}

// The bits of the units in the mask's word that have a baseline penalty.
static inline uint64_t pat_penalized_mask(const PATEvalContext *pat_eval_ctx,
                                          int word) {
  const int num_below = pat_eval_ctx->num_penalized_units - word * 64;
  if (num_below >= 64) {
    return ~(uint64_t)0;
  }
  return num_below > 0 ? ((uint64_t)1 << num_below) - 1 : 0;
}

// The worst baseline penalty among the units not in reached_units, or 0 when
// they have none.
static int64_t pat_worst_unreached_penalty(const PATEvalContext *pat_eval_ctx,
                                           const uint64_t *reached_units) {
  for (int word = 0; word * 64 < pat_eval_ctx->num_penalized_units; word++) {
    const uint64_t unreached = ~reached_units[word];
    // cppcheck follows a caller that reaches no unit of the word.
    // cppcheck-suppress knownConditionTrueFalse
    if (unreached != 0) {
      const int unit_index = word * 64 + pat_ctz(unreached);
      return unit_index < pat_eval_ctx->num_penalized_units
                 ? pat_eval_ctx->unit_penalty[unit_index]
                 : 0;
    }
  }
  return 0;
}

// The baseline penalties of the units not in reached_units, summed. Only the
// reached units are visited, and a move reaches few. Of those, a unit with a
// zero baseline takes nothing from the sum, so it is skipped.
static int64_t pat_unreached_sum(const PATEvalContext *pat_eval_ctx,
                                 const uint64_t *reached_units) {
  int64_t sum = pat_eval_ctx->total_unit_penalty;
  for (int word = 0; word * 64 < pat_eval_ctx->num_penalized_units; word++) {
    uint64_t bits =
        reached_units[word] & pat_penalized_mask(pat_eval_ctx, word);
    while (bits != 0) {
      sum -= pat_eval_ctx->unit_penalty[word * 64 + pat_ctz(bits)];
      bits &= bits - 1;
    }
  }
  return sum;
}

// The moves affecting the units can at best zero out each affected unit's (<=
// 0) baseline contribution; every unaffected unit keeps its baseline exactly.
static Equity pat_units_penalty_bound(const PATEvalContext *pat_eval_ctx,
                                      const uint64_t *affected_units) {
  // A move can at best zero out every unit it reaches, and the combination
  // is nondecreasing in each unit, so combining with those units at zero
  // bounds the term from above. A zeroed unit adds nothing to the sum and
  // can never be the worst, so it simply drops out of both: the sum is the
  // total less the reached baselines, and the worst is the first unit in
  // penalty order the move does not reach.
  return pat_combine(pat_worst_unreached_penalty(pat_eval_ctx, affected_units),
                     pat_unreached_sum(pat_eval_ctx, affected_units),
                     pat_eval_ctx->weights->combine_gamma);
}

// pat_units_penalty_bound, scaled, when the moves affecting reached_units are
// already known to take at most lost_penalty off the sum.
static Equity pat_reached_units_bound(const PATEvalContext *pat_eval_ctx,
                                      const uint64_t *reached_units,
                                      int64_t lost_penalty) {
  return pat_eval_scaled(
      pat_eval_ctx,
      pat_combine(pat_worst_unreached_penalty(pat_eval_ctx, reached_units),
                  pat_eval_ctx->total_unit_penalty - lost_penalty,
                  pat_eval_ctx->weights->combine_gamma));
}

void pat_eval_context_disable(PATEvalContext *pat_eval_ctx) {
  pat_eval_ctx->weights = NULL;
  pat_eval_ctx->utility_row = NULL;
  pat_eval_ctx->utility_bound = 0;
  pat_eval_ctx->utility_non_placement = 0;
}

void pat_eval_context_set_utility(PATEvalContext *pat_eval_ctx, int margin,
                                  int bag) {
  const PATWeights *weights = pat_eval_ctx->weights;
  if (!weights || !weights->utility_table) {
    return;
  }
  pat_eval_ctx->utility_margin = margin;
  pat_eval_ctx->utility_bag = bag;
  pat_eval_ctx->utility_row = weights->utility_table;
  pat_eval_ctx->utility_non_placement =
      weights->utility_table[pat_utility_index(weights, bag, margin)];
  // Every move adds a nonnegative score and draws 0 to RACK_SIZE tiles, so
  // the largest correction any move can get is the largest suffix maximum
  // from the current margin over those bag sizes.
  Equity bound = pat_eval_ctx->utility_non_placement;
  for (int drawn = 0; drawn <= RACK_SIZE; drawn++) {
    const int bag_after = bag > drawn ? bag - drawn : 0;
    const Equity suffix_max =
        weights
            ->utility_suffix_max[pat_utility_index(weights, bag_after, margin)];
    if (suffix_max > bound) {
      bound = suffix_max;
    }
  }
  pat_eval_ctx->utility_bound = bound;
}

// The utility correction for move (see PAT_UTILITY_ADJUST_ROW_PREFIX), 0
// when the context has none.
static inline Equity
pat_eval_utility_adjustment(const PATEvalContext *pat_eval_ctx,
                            const Move *move) {
  if (!pat_eval_ctx->utility_row) {
    return 0;
  }
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return pat_eval_ctx->utility_non_placement;
  }
  const int bag = pat_eval_ctx->utility_bag;
  const int drawn = move_get_tiles_played(move);
  const int bag_after = bag > drawn ? bag - drawn : 0;
  const int margin =
      pat_eval_ctx->utility_margin + equity_to_int(move_get_score(move));
  return pat_eval_ctx->utility_row[pat_utility_index(pat_eval_ctx->weights,
                                                     bag_after, margin)];
}

// Scans a unit into `features`, reporting the span of lane squares that walk
// could read.
static void pat_scan_context_unit(const PATEvalContext *pat_eval_ctx,
                                  const PATUnit *unit,
                                  const PATMoveOverlay *overlay,
                                  int32_t *features, int *extent_lo,
                                  int *extent_hi, uint64_t *hook_letters_out) {
  if (unit->group < PAT_NUM_PREMIUM_CLASSES) {
    const bool horizontal = unit->dir == BOARD_HORIZONTAL_DIRECTION;
    pat_scan_unit(
        pat_eval_ctx->lanes, pat_eval_ctx->ld, pat_eval_ctx->unseen_counts,
        pat_eval_ctx->weights, horizontal ? unit->lane : unit->lo,
        horizontal ? unit->lo : unit->lane, unit->group, unit->dir, overlay,
        features, extent_lo, extent_hi, pat_eval_ctx->opponent_rack_size,
        hook_letters_out, pat_eval_ctx->score_channels,
        (PATSquareInfoCache *)&pat_eval_ctx->square_info);
    return;
  }
  pat_scan_dd_unit(
      pat_eval_ctx->lanes, pat_eval_ctx->unseen_counts, unit->dir, unit->lane,
      unit->lo, unit->hi, unit->group - PAT_NUM_PREMIUM_CLASSES, overlay,
      features, extent_lo, extent_hi, pat_eval_ctx->opponent_rack_size,
      hook_letters_out, (PATSquareInfoCache *)&pat_eval_ctx->square_info);
}

// The most fresh tiles the opponent can play.
static inline int pat_max_reach(const PATEvalContext *pat_eval_ctx) {
  return pat_eval_ctx->opponent_rack_size < RACK_SIZE
             ? pat_eval_ctx->opponent_rack_size
             : RACK_SIZE;
}

// How many empty squares from the premium on, itself included, a walk
// crosses before it stops. At zero reach it still visits adjacent tiles.
static inline int pat_walk_limit(const PATEvalContext *pat_eval_ctx) {
  const int max_reach = pat_max_reach(pat_eval_ctx);
  return max_reach > 0 ? max_reach : 1;
}

// Records a term of the walk from premium_idx that a move across the lane may
// take away when it crosses anywhere from the premium to furthest_idx. Such a
// move changes only the square where it crosses, so the terms of the squares
// nearer the premium, and of those on its other side, stay as they are. It may
// take away the others, and at best puts nothing in their place, since no term
// is positive.
//
// lost_steps holds a lane's losses by the crossing square, as differences from
// the square before; NULL means they are not wanted.
static inline void pat_add_lost_term(int64_t *lost_steps, int premium_idx,
                                     int furthest_idx, int64_t term) {
  if (lost_steps == NULL) {
    return;
  }
  const bool above = furthest_idx > premium_idx;
  lost_steps[above ? premium_idx : furthest_idx] += term;
  lost_steps[(above ? furthest_idx : premium_idx) + 1] -= term;
}

// One side of a premium's walk over pat_lane: the weighted sum of the hooks
// and tiles within reach before the first square that ends the walk, which
// is the score channels' part of the dot product (see pat_scan_unit). Each
// is weighted by the empty squares from the premium up to it. Sets
// *tiles_seen_out to the tiles it passes. See pat_add_lost_term for lost_steps.
static inline int64_t pat_walk_up(const PATLane *pat_lane, int premium_idx,
                                  int limit,
                                  const Equity (*weights)[RACK_SIZE + 1],
                                  int *tiles_seen_out, int64_t *lost_steps) {
  const uint32_t beyond = ~1U << premium_idx;
  const uint32_t stops = pat_lane->stops & beyond;
  // The squares below the lowest stop; all of them without one.
  uint32_t remaining = pat_lane->items & beyond & ((stops & -stops) - 1);
  int64_t penalty = 0;
  int tiles_seen = 0;
  while (remaining != 0) {
    const int position = pat_ctz(remaining);
    const int empties = position - premium_idx - tiles_seen;
    if (empties > limit) {
      break;
    }
    const int is_tile = (int)((pat_lane->tiles >> position) & 1);
    const int64_t term =
        (int64_t)weights[is_tile][empties] * pat_lane->values[position];
    penalty += term;
    pat_add_lost_term(lost_steps, premium_idx, position, term);
    tiles_seen += is_tile;
    remaining &= remaining - 1;
  }
  *tiles_seen_out = tiles_seen;
  return penalty;
}

static inline int64_t pat_walk_down(const PATLane *pat_lane, int premium_idx,
                                    int limit,
                                    const Equity (*weights)[RACK_SIZE + 1],
                                    int *tiles_seen_out, int64_t *lost_steps) {
  const uint32_t beyond = (1U << premium_idx) - 1;
  const uint32_t stops = pat_lane->stops & beyond;
  uint32_t remaining = pat_lane->items & beyond;
  if (stops != 0) {
    // The squares above the highest stop.
    remaining &= ~1U << pat_highest_set_bit(stops);
  }
  int64_t penalty = 0;
  int tiles_seen = 0;
  while (remaining != 0) {
    const int position = pat_highest_set_bit(remaining);
    const int empties = premium_idx - position - tiles_seen;
    if (empties > limit) {
      break;
    }
    const int is_tile = (int)((pat_lane->tiles >> position) & 1);
    const int64_t term =
        (int64_t)weights[is_tile][empties] * pat_lane->values[position];
    penalty += term;
    pat_add_lost_term(lost_steps, premium_idx, position, term);
    tiles_seen += is_tile;
    remaining ^= 1U << position;
  }
  *tiles_seen_out = tiles_seen;
  return penalty;
}

// The penalty of a premium square other than a triple word square, read off
// its lane: the dot product of pat_scan_unit's features. tiles_seen gets the
// tiles the walk passed below the premium and above it.
static inline __attribute__((always_inline)) Equity pat_walk_premium(
    const PATEvalContext *pat_eval_ctx, const PATUnit *unit,
    const PATLane *pat_lane, int *tiles_seen, int64_t *lost_steps) {
  const int premium_idx = unit->lo;
  if ((((pat_lane->tiles | pat_lane->stops) >> premium_idx) & 1) != 0) {
    return 0;
  }
  const Equity(*weights)[RACK_SIZE + 1] =
      pat_eval_ctx->walk_weights[unit->group];
  const int limit = pat_walk_limit(pat_eval_ctx);
  int64_t penalty = 0;
  if (((pat_lane->items >> premium_idx) & 1) != 0) {
    penalty = (int64_t)weights[0][0] * pat_lane->values[premium_idx];
    pat_add_lost_term(lost_steps, premium_idx, premium_idx, penalty);
  }
  penalty += pat_walk_down(pat_lane, premium_idx, limit, weights,
                           &tiles_seen[0], lost_steps);
  penalty += pat_walk_up(pat_lane, premium_idx, limit, weights, &tiles_seen[1],
                         lost_steps);
  return pat_clamp_dot(penalty);
}

// The penalty of a window, read off its lane (see pat_scan_dd_unit).
static inline Equity pat_walk_window(const PATEvalContext *pat_eval_ctx,
                                     const PATUnit *unit,
                                     const PATLane *pat_lane,
                                     int64_t *lost_steps) {
  const uint32_t ends = (1U << unit->lo) | (1U << unit->hi);
  const uint32_t span = (2U << unit->hi) - (1U << unit->lo);
  if (((pat_lane->tiles & ends) | (pat_lane->window_stops & span)) != 0) {
    return 0;
  }
  const uint32_t tiles = pat_lane->tiles & span;
  const int tiles_saved = pat_max_reach(pat_eval_ctx) -
                          (unit->hi - unit->lo + 1 - kwg_bit_count_64(tiles));
  if (tiles_saved < 0 || (tiles | (pat_lane->window_hooks & span)) == 0) {
    return 0;
  }
  const int tier = unit->group - PAT_NUM_PREMIUM_CLASSES;
  const Equity *weights =
      &pat_eval_ctx->weights->weights[PAT_FEATURE_WINDOW_START +
                                      (tier * PAT_WINDOW_FEATURES_PER_TIER)];
  const int64_t penalty =
      (int64_t)weights[tiles != 0 ? 0 : 1] + (int64_t)weights[2] * tiles_saved;
  // A move across any of its squares may close the window.
  pat_add_lost_term(lost_steps, unit->lo, unit->hi, penalty);
  return pat_clamp_dot(penalty);
}

// The lanes a unit's walk reads: a triple word square's needs triple_lane,
// which works out run flexibilities as they are asked for.
typedef struct PATUnitLanes {
  const PATLane *pat_lane;
  PATTripleLane *triple_lane;
  // The move the lanes follow, or NULL for the board as it stands.
  const PATMoveOverlay *overlay;
} PATUnitLanes;

// What the through tables say of the words that reach a triple word square
// through a run of tiles, by the letters of the run (see pat_scan_unit).
static int64_t
pat_run_through_penalty(const PATWeights *pat, const PATTripleLane *triple_lane,
                        int nearest_idx, int run_length, int side, int empties,
                        Equity score_weight, Equity count_weight) {
  const int word_end = side > 0 ? 1 : 0;
  const MachineLetter *letters = triple_lane->letters;
  int through_score = 0;
  int through_count = 0;
  if (pat->run_through) {
    const int key_len = run_length < PAT_RUN_THROUGH_MAX_KEY
                            ? run_length
                            : PAT_RUN_THROUGH_MAX_KEY;
    // The run's far-end letters in word order, which is the lane's: they end
    // at the last square of a run above the premium, and start at the first
    // of one below it.
    const int furthest_idx = nearest_idx + side * (run_length - 1);
    const int key_start = side > 0 ? furthest_idx - key_len + 1 : furthest_idx;
    MachineLetter key[PAT_RUN_THROUGH_MAX_KEY] = {0};
    for (int key_idx = 0; key_idx < key_len; key_idx++) {
      key[key_idx] = get_unblanked_machine_letter(letters[key_start + key_idx]);
    }
    const int word_length = empties + run_length;
    through_score =
        pat_get_run_through_score(pat, word_end, key, key_len, word_length);
    through_count =
        pat_get_run_through_count(pat, word_end, key, key_len, word_length);
  } else {
    const int span = empties + 1;
    if (span >= PAT_MAX_THROUGH_LEN) {
      return 0;
    }
    for (int letter_idx = 0; letter_idx < run_length; letter_idx++) {
      const MachineLetter letter = get_unblanked_machine_letter(
          letters[nearest_idx + side * letter_idx]);
      through_score += pat->signed_through
                           ? pat->through_score_end[word_end][letter][span]
                           : pat->through_score[letter][span];
      through_count += pat->signed_through
                           ? pat->through_count_end[word_end][letter][span]
                           : pat->through_count[letter][span];
    }
  }
  return (int64_t)score_weight * through_score +
         (int64_t)count_weight * through_count;
}

// One side of a triple word square's walk: pat_walk_up and pat_walk_down with
// that class's further channels. side is 1 to walk up the lane, -1 down.
static inline __attribute__((always_inline)) int64_t pat_walk_triple_side(
    const PATEvalContext *pat_eval_ctx, const PATUnit *unit,
    const PATUnitLanes *unit_lanes, int side, bool premium_has_hook,
    int *tiles_seen_out, int64_t *lost_steps) {
  const PATWeights *pat = pat_eval_ctx->weights;
  const Equity *weights = pat->weights;
  const PATLane *pat_lane = unit_lanes->pat_lane;
  PATTripleLane *triple_lane = unit_lanes->triple_lane;
  const Equity(*walk_weights)[RACK_SIZE + 1] =
      pat_eval_ctx->walk_weights[PAT_PREMIUM_TWS];
  const int premium_idx = unit->lo;
  const int max_reach = pat_max_reach(pat_eval_ctx);
  const int limit = pat_walk_limit(pat_eval_ctx);
  const uint32_t beyond =
      side > 0 ? ~1U << premium_idx : (1U << premium_idx) - 1;
  uint32_t remaining =
      (pat_lane->items | pat_lane->stops | triple_lane->triples) & beyond;
  int64_t penalty = 0;
  int tiles_seen = 0;
  bool has_hook = premium_has_hook;
  bool has_floater = false;
  int floater_flex = 0;
  while (remaining != 0) {
    const int position =
        side > 0 ? pat_ctz(remaining) : pat_highest_set_bit(remaining);
    const int empties = (position - premium_idx) * side - tiles_seen;
    if (empties > limit) {
      break;
    }
    if (((pat_lane->tiles >> position) & 1) != 0) {
      int run_length = 0;
      int points = 0;
      for (int idx = position; idx >= 0 && ((pat_lane->tiles >> idx) & 1) != 0;
           idx += side) {
        points += pat_lane->values[idx];
        remaining &= ~(1U << idx);
        run_length++;
      }
      const int run_flex = pat_get_run_flex(
          triple_lane, pat_eval_ctx->lanes, &pat_eval_ctx->unseen_planes, pat,
          unit->dir, unit->lane, position, run_length, side,
          unit_lanes->overlay);
      int64_t term =
          (int64_t)walk_weights[1][empties] * points +
          (int64_t)weights[PAT_FEATURE_FLOAT_FLEX_START + empties - 1] *
              run_flex;
      const Equity score_weight =
          weights[PAT_FEATURE_FLOAT_THROUGH_SCORE_START + empties - 1];
      const Equity count_weight =
          weights[PAT_FEATURE_FLOAT_THROUGH_COUNT_START + empties - 1];
      if (score_weight != 0 || count_weight != 0) {
        term +=
            pat_run_through_penalty(pat, triple_lane, position, run_length,
                                    side, empties, score_weight, count_weight);
      }
      penalty += term;
      // A run is worth what its letters allow, so a move that lengthens it
      // from its far end may take its term away too.
      const int past_run_idx = position + side * run_length;
      const bool run_at_edge = past_run_idx < 0 || past_run_idx == BOARD_DIM;
      pat_add_lost_term(lost_steps, premium_idx,
                        run_at_edge ? past_run_idx - side : past_run_idx, term);
      tiles_seen += run_length;
      has_floater = true;
      floater_flex += run_flex;
      continue;
    }
    if (empties >= max_reach || ((pat_lane->stops >> position) & 1) != 0) {
      break;
    }
    if (((triple_lane->triples >> position) & 1) != 0) {
      // A second empty triple word square within reach.
      int64_t term = 0;
      if (has_floater) {
        term = (int64_t)weights[PAT_FEATURE_TT_FLOATER] * (1 + floater_flex);
      } else if (has_hook) {
        term = weights[PAT_FEATURE_TT_HOOK_ONLY];
      }
      penalty += term;
      pat_add_lost_term(lost_steps, premium_idx, position, term);
      break;
    }
    const int64_t term =
        (int64_t)walk_weights[0][empties] * pat_lane->values[position] +
        (int64_t)weights[PAT_FEATURE_HOOK_SCORE_START + empties] *
            triple_lane->exposures[position];
    penalty += term;
    pat_add_lost_term(lost_steps, premium_idx, position, term);
    has_hook = true;
    remaining &= ~(1U << position);
  }
  *tiles_seen_out = tiles_seen;
  return penalty;
}

// pat_walk_premium for a triple word square.
static inline __attribute__((always_inline)) Equity pat_walk_triple(
    const PATEvalContext *pat_eval_ctx, const PATUnit *unit,
    const PATUnitLanes *unit_lanes, int *tiles_seen, int64_t *lost_steps) {
  const PATLane *pat_lane = unit_lanes->pat_lane;
  const int premium_idx = unit->lo;
  if ((((pat_lane->tiles | pat_lane->stops) >> premium_idx) & 1) != 0) {
    return 0;
  }
  const bool has_hook = ((pat_lane->items >> premium_idx) & 1) != 0;
  int64_t penalty = 0;
  if (has_hook) {
    const Equity *weights = pat_eval_ctx->weights->weights;
    penalty = (int64_t)weights[PAT_FEATURE_HOOK_START] *
                  pat_lane->values[premium_idx] +
              (int64_t)weights[PAT_FEATURE_HOOK_SCORE_START] *
                  unit_lanes->triple_lane->exposures[premium_idx];
    pat_add_lost_term(lost_steps, premium_idx, premium_idx, penalty);
  }
  penalty += pat_walk_triple_side(pat_eval_ctx, unit, unit_lanes, -1, has_hook,
                                  &tiles_seen[0], lost_steps);
  penalty += pat_walk_triple_side(pat_eval_ctx, unit, unit_lanes, 1, has_hook,
                                  &tiles_seen[1], lost_steps);
  return pat_clamp_dot(penalty);
}

// A unit's penalty, read off its lane. lost_steps, NULL for the walks after a
// move, gets what a move across the lane could take off it (see
// pat_add_lost_term) and has BOARD_DIM + 1 entries. This and the walks it
// calls are inlined at both of its uses, so that the walks after a move do not
// test lost_steps.
static inline __attribute__((always_inline)) Equity pat_walk_unit(
    const PATEvalContext *pat_eval_ctx, const PATUnit *unit,
    const PATUnitLanes *unit_lanes, int *tiles_seen, int64_t *lost_steps) {
  if (unit->group == PAT_PREMIUM_TWS) {
    return pat_walk_triple(pat_eval_ctx, unit, unit_lanes, tiles_seen,
                           lost_steps);
  }
  return unit->group < PAT_NUM_PREMIUM_CLASSES
             ? pat_walk_premium(pat_eval_ctx, unit, unit_lanes->pat_lane,
                                tiles_seen, lost_steps)
             : pat_walk_window(pat_eval_ctx, unit, unit_lanes->pat_lane,
                               lost_steps);
}

// Whether any channel a walk from this premium class can write carries a
// nonzero weight and the runtime mask has not excluded the class outright.
// Each class writes only its own hook and floater-value channels; the
// triple word class alone also writes the flexibility, through-table and
// triple-triple channels.
static bool pat_class_is_weighted(const PATWeights *weights, int premium_class,
                                  uint32_t enabled_classes_mask) {
  if (!(enabled_classes_mask & (1U << premium_class))) {
    return false;
  }
  int start = 0;
  int end = 0;
  switch (premium_class) {
  case PAT_PREMIUM_TWS:
    start = PAT_FEATURE_HOOK_START;
    end = PAT_FEATURE_DWS_HOOK_START;
    break;
  case PAT_PREMIUM_DWS:
    start = PAT_FEATURE_DWS_HOOK_START;
    end = PAT_FEATURE_TLS_HOOK_START;
    break;
  case PAT_PREMIUM_TLS:
    start = PAT_FEATURE_TLS_HOOK_START;
    end = PAT_FEATURE_DLS_HOOK_START;
    break;
  case PAT_PREMIUM_DLS:
    start = PAT_FEATURE_DLS_HOOK_START;
    end = PAT_FEATURE_QWS_HOOK_START;
    break;
  case PAT_PREMIUM_QWS:
    start = PAT_FEATURE_QWS_HOOK_START;
    end = PAT_FEATURE_QLS_HOOK_START;
    break;
  case PAT_PREMIUM_QLS:
    start = PAT_FEATURE_QLS_HOOK_START;
    end = PAT_FEATURE_TT_FLOATER;
    break;
  default:
    return true;
  }
  for (int feature_index = start; feature_index < end; feature_index++) {
    if (weights->weights[feature_index] != 0) {
      return true;
    }
  }
  return premium_class == PAT_PREMIUM_TWS &&
         (weights->weights[PAT_FEATURE_TT_FLOATER] != 0 ||
          weights->weights[PAT_FEATURE_TT_HOOK_ONLY] != 0);
}

// Whether any of a window tier's three channels carries a nonzero weight
// and the runtime mask has not excluded windows outright.
static bool pat_tier_is_weighted(const PATWeights *weights, int tier,
                                 uint32_t enabled_classes_mask) {
  if (!(enabled_classes_mask & PAT_CLASS_MASK_WINDOWS)) {
    return false;
  }
  const int start =
      PAT_FEATURE_WINDOW_START + tier * PAT_WINDOW_FEATURES_PER_TIER;
  for (int feature_index = start;
       feature_index < start + PAT_WINDOW_FEATURES_PER_TIER; feature_index++) {
    if (weights->weights[feature_index] != 0) {
      return true;
    }
  }
  return false;
}

// A rollout worker can reuse the geometry across positions. Other callers
// enumerate just the uncovered premiums directly into a temporary layout.
// Pruning skips unweighted units and windows with a covered endpoint. Lists
// each premium's horizontal and vertical walks, then the windows, and returns
// how many units there are.
static int pat_load_units(PATEvalContext *pat_eval_ctx,
                          PATBoardLayout *cached_layout,
                          bool prune_inactive_units,
                          uint32_t enabled_classes_mask, PATUnit *units) {
  PATBoardLayout temporary_layout;
  PATBoardLayout *layout = cached_layout ? cached_layout : &temporary_layout;
  if (!cached_layout || !layout->ready) {
    layout->num_premium = pat_find_premium_squares(
        pat_eval_ctx->lanes, cached_layout != NULL, layout->premium_rows,
        layout->premium_cols, layout->premium_classes);
    layout->num_dd =
        pat_find_dd(pat_eval_ctx->lanes, layout->dd_dirs, layout->dd_lanes,
                    layout->dd_los, layout->dd_his, layout->dd_tiers);
    layout->ready = true;
  }

  int uncovered = 0;
  int kept = 0;
  int num_units = 0;
  for (int premium_idx = 0; premium_idx < layout->num_premium; premium_idx++) {
    const int row = layout->premium_rows[premium_idx];
    const int col = layout->premium_cols[premium_idx];
    if (cached_layout) {
      const Square *lane = board_get_row_cache(pat_eval_ctx->lanes, row,
                                               BOARD_HORIZONTAL_DIRECTION);
      if (square_get_letter(&lane[col]) != ALPHABET_EMPTY_SQUARE_MARKER) {
        continue;
      }
      // Count even unweighted classes towards the training cap.
      if (uncovered == PAT_MAX_PREMIUM) {
        break;
      }
      uncovered++;
    }
    const uint8_t premium_class = layout->premium_classes[premium_idx];
    if (prune_inactive_units &&
        !(pat_eval_ctx->active_classes_mask & (1U << premium_class))) {
      continue;
    }
    pat_eval_ctx->premium_rows[kept] = (uint8_t)row;
    pat_eval_ctx->premium_cols[kept] = (uint8_t)col;
    pat_eval_ctx->premium_classes[kept] = premium_class;
    kept++;
    units[num_units++] = (PATUnit){.dir = BOARD_HORIZONTAL_DIRECTION,
                                   .lane = (uint8_t)row,
                                   .lo = (uint8_t)col,
                                   .hi = (uint8_t)col,
                                   .group = premium_class};
    units[num_units++] = (PATUnit){.dir = BOARD_VERTICAL_DIRECTION,
                                   .lane = (uint8_t)col,
                                   .lo = (uint8_t)row,
                                   .hi = (uint8_t)row,
                                   .group = premium_class};
  }
  pat_eval_ctx->num_premium = kept;

  bool tier_weighted[PAT_WINDOW_TIER_COUNT];
  for (int tier = 0; tier < PAT_WINDOW_TIER_COUNT; tier++) {
    tier_weighted[tier] =
        !prune_inactive_units ||
        pat_tier_is_weighted(pat_eval_ctx->weights, tier, enabled_classes_mask);
  }
  kept = 0;
  for (int dd_idx = 0; dd_idx < layout->num_dd; dd_idx++) {
    if (!tier_weighted[layout->dd_tiers[dd_idx]]) {
      continue;
    }
    // No overlay can uncover an endpoint. Such windows always score zero.
    const Square *lane = board_get_row_cache(
        pat_eval_ctx->lanes, layout->dd_lanes[dd_idx], layout->dd_dirs[dd_idx]);
    const uint8_t window_start = layout->dd_los[dd_idx];
    const uint8_t window_end = layout->dd_his[dd_idx];
    if (prune_inactive_units && (square_get_letter(&lane[window_start]) !=
                                     ALPHABET_EMPTY_SQUARE_MARKER ||
                                 square_get_letter(&lane[window_end]) !=
                                     ALPHABET_EMPTY_SQUARE_MARKER)) {
      continue;
    }
    pat_eval_ctx->dd_dirs[kept] = layout->dd_dirs[dd_idx];
    pat_eval_ctx->dd_lanes[kept] = layout->dd_lanes[dd_idx];
    pat_eval_ctx->dd_los[kept] = window_start;
    pat_eval_ctx->dd_his[kept] = window_end;
    pat_eval_ctx->dd_tiers[kept] = layout->dd_tiers[dd_idx];
    kept++;
    units[num_units++] = (PATUnit){
        .dir = layout->dd_dirs[dd_idx],
        .lane = layout->dd_lanes[dd_idx],
        .lo = window_start,
        .hi = window_end,
        .group = (uint8_t)(PAT_NUM_PREMIUM_CLASSES + layout->dd_tiers[dd_idx])};
  }
  pat_eval_ctx->num_dd = kept;
  return num_units;
}

// The weights each unit group's dot products need (see
// PATEvalContext.group_feature_index).
static void pat_load_group_features(PATEvalContext *pat_eval_ctx) {
  const PATWeights *weights = pat_eval_ctx->weights;
  for (int unit_group = 0; unit_group < PAT_NUM_UNIT_GROUPS; unit_group++) {
    uint8_t group_features[PAT_NUM_FEATURES];
    const int num_group_features =
        pat_unit_group_features(unit_group, group_features);
    int num_weighted = 0;
    for (int group_idx = 0; group_idx < num_group_features; group_idx++) {
      const int feature_index = group_features[group_idx];
      if (weights->weights[feature_index] != 0) {
        pat_eval_ctx->group_feature_index[unit_group][num_weighted] =
            (uint8_t)feature_index;
        pat_eval_ctx->group_feature_weight[unit_group][num_weighted] =
            weights->weights[feature_index];
        num_weighted++;
      }
    }
    pat_eval_ctx->group_num_features[unit_group] = (uint8_t)num_weighted;
  }
}

// The weights and lanes that let the units be walked without filling in a
// feature row (see pat_walk_unit).
static void pat_load_walks(PATEvalContext *pat_eval_ctx, const PATUnit *units,
                           int num_units) {
  const PATWeights *weights = pat_eval_ctx->weights;
  const int max_reach = pat_max_reach(pat_eval_ctx);
  for (int premium_class = 0; premium_class < PAT_NUM_PREMIUM_CLASSES;
       premium_class++) {
    int hook_base = 0;
    int float_score_base = 0;
    pat_class_channel_bases(premium_class, &hook_base, &float_score_base);
    Equity(*walk_weights)[RACK_SIZE + 1] =
        pat_eval_ctx->walk_weights[premium_class];
    walk_weights[0][0] = weights->weights[hook_base];
    walk_weights[1][0] = 0;
    for (int empties = 1; empties <= RACK_SIZE; empties++) {
      walk_weights[0][empties] =
          empties < max_reach ? weights->weights[hook_base + empties] : 0;
      walk_weights[1][empties] =
          weights->weights[float_score_base + empties - 1];
    }
  }
  pat_eval_ctx->lanes_with_units[0] = 0;
  pat_eval_ctx->lanes_with_units[1] = 0;
  pat_eval_ctx->lanes_with_triples[0] = 0;
  pat_eval_ctx->lanes_with_triples[1] = 0;
  for (int unit_index = 0; unit_index < num_units; unit_index++) {
    const PATUnit *unit = &units[unit_index];
    pat_eval_ctx->lanes_with_units[unit->dir] |= 1U << unit->lane;
    if (unit->group == PAT_PREMIUM_TWS) {
      pat_eval_ctx->lanes_with_triples[unit->dir] |= 1U << unit->lane;
    }
  }
  for (int dir = 0; dir < 2; dir++) {
    uint32_t remaining = pat_eval_ctx->lanes_with_units[dir];
    while (remaining != 0) {
      const int lane = pat_ctz(remaining);
      remaining &= remaining - 1;
      const bool has_triples =
          ((pat_eval_ctx->lanes_with_triples[dir] >> lane) & 1) != 0;
      pat_load_lane(&pat_eval_ctx->pat_lanes[dir][lane],
                    has_triples ? &pat_eval_ctx->triple_lanes[dir][lane] : NULL,
                    pat_eval_ctx->lanes, pat_eval_ctx->ld,
                    pat_eval_ctx->unseen_counts, &pat_eval_ctx->unseen_planes,
                    dir, lane, pat_eval_ctx->score_channels);
    }
  }
}

// The span of lane squares a premium's walk over pat_lane could read: on each
// side, up to the first square that ends the walk or the first empty one out
// of reach. A second triple word square ends a triple word square's walk;
// triples is empty for the others.
static void pat_walk_extents(const PATLane *pat_lane, uint32_t triples,
                             int premium_idx, int limit, int tiles_below,
                             int tiles_above, int *extent_lo, int *extent_hi) {
  *extent_lo = premium_idx;
  *extent_hi = premium_idx;
  if ((((pat_lane->tiles | pat_lane->stops) >> premium_idx) & 1) != 0) {
    return;
  }
  const int lowest = premium_idx - limit - tiles_below;
  const int highest = premium_idx + limit + tiles_above;
  const uint32_t stops = pat_lane->stops | triples;
  const uint32_t stops_below = stops & ((1U << premium_idx) - 1);
  const uint32_t stops_above = stops & (~1U << premium_idx);
  const int stop_below =
      stops_below != 0 ? pat_highest_set_bit(stops_below) : 0;
  const int stop_above =
      stops_above != 0 ? pat_ctz(stops_above) : BOARD_DIM - 1;
  *extent_lo = lowest > stop_below ? lowest : stop_below;
  *extent_hi = highest < stop_above ? highest : stop_above;
}

#ifndef NDEBUG
// Whether a walk's penalty, and its extents when given, are the ones a scan
// of the same unit finds.
static bool pat_walk_matches_scan(const PATEvalContext *pat_eval_ctx,
                                  const PATUnit *unit,
                                  const PATMoveOverlay *overlay, Equity penalty,
                                  const int *extent_lo, const int *extent_hi) {
  int32_t features[PAT_NUM_FEATURES] = {0};
  int scan_extent_lo = 0;
  int scan_extent_hi = 0;
  pat_scan_context_unit(pat_eval_ctx, unit, overlay, features, &scan_extent_lo,
                        &scan_extent_hi, NULL);
  return penalty == pat_dot(pat_eval_ctx->weights, features) &&
         (extent_lo == NULL || *extent_lo == scan_extent_lo) &&
         (extent_hi == NULL || *extent_hi == scan_extent_hi);
}
#endif

// Puts the units in the order of PATEvalContext.units and returns how many
// have a penalty.
static int pat_order_units(const Equity *penalties, int num_units,
                           uint16_t *order) {
  int num_penalized = 0;
  for (int unit_index = 0; unit_index < num_units; unit_index++) {
    const Equity penalty = penalties[unit_index];
    if (penalty == 0) {
      continue;
    }
    int order_idx = num_penalized++;
    while (order_idx > 0 && penalties[order[order_idx - 1]] > penalty) {
      order[order_idx] = order[order_idx - 1];
      order_idx--;
    }
    order[order_idx] = (uint16_t)unit_index;
  }
  int order_idx = num_penalized;
  for (int unit_index = 0; unit_index < num_units; unit_index++) {
    if (penalties[unit_index] == 0) {
      order[order_idx++] = (uint16_t)unit_index;
    }
  }
  return num_penalized;
}

static void pat_eval_context_load_units(
    PATEvalContext *pat_eval_ctx, const PATWeights *weights,
    const Square *lanes, const LetterDistribution *ld, const Rack *player_rack,
    bool prune_inactive_units, uint32_t enabled_classes_mask,
    int opponent_rack_size, PATBoardLayout *layout) {
  pat_eval_ctx->weights = weights;
  // Inert until pat_eval_context_set_utility says otherwise.
  pat_eval_ctx->utility_row = NULL;
  pat_eval_ctx->utility_bound = 0;
  pat_eval_ctx->utility_non_placement = 0;
  if (!weights) {
    return;
  }
  pat_eval_ctx->opponent_rack_size = opponent_rack_size;
  pat_square_info_cache_reset(&pat_eval_ctx->square_info);
  // Without a word list until pat_eval_context_set_kwg gives it one.
  pat_eval_ctx->kwg = NULL;
  pat_eval_ctx->hook_sets = NULL;
  pat_eval_ctx->woadwage = false;
  pat_eval_ctx->active_classes_mask = 0;
  for (int premium_class = 0; premium_class < PAT_NUM_PREMIUM_CLASSES;
       premium_class++) {
    if (pat_class_is_weighted(weights, premium_class, enabled_classes_mask)) {
      pat_eval_ctx->active_classes_mask |= 1U << premium_class;
    }
  }
  pat_eval_ctx->ld = ld;
  pat_eval_ctx->lanes = lanes;
  pat_compute_unseen_counts(lanes, ld, player_rack,
                            pat_eval_ctx->unseen_counts);
  pat_load_unseen_planes(&pat_eval_ctx->unseen_planes,
                         pat_eval_ctx->unseen_counts);
  PATUnit listed_units[PAT_MAX_SCAN_UNITS];
  const int num_units =
      pat_load_units(pat_eval_ctx, layout, prune_inactive_units,
                     enabled_classes_mask, listed_units);
  pat_eval_ctx->num_units = num_units;
  static_assert(PAT_MAX_SCAN_UNITS <= PAT_MASK_WORDS * 64,
                "unit masks must cover every scan unit");
  static_assert(PAT_MAX_SCAN_UNITS <= UINT16_MAX,
                "unit order entries must hold every unit index");
  pat_eval_ctx->board_is_empty = true;
  for (int row = 0; row < BOARD_DIM && pat_eval_ctx->board_is_empty; row++) {
    const Square *lane =
        board_get_row_cache(lanes, row, BOARD_HORIZONTAL_DIRECTION);
    for (int col = 0; col < BOARD_DIM; col++) {
      if (square_get_letter(&lane[col]) != ALPHABET_EMPTY_SQUARE_MARKER) {
        pat_eval_ctx->board_is_empty = false;
        break;
      }
    }
  }
  {
    int total_unseen = 0;
    for (int ml = 0; ml < MAX_ALPHABET_SIZE; ml++) {
      total_unseen += pat_eval_ctx->unseen_counts[ml];
    }
    int bag_count = total_unseen - opponent_rack_size;
    if (bag_count < 0) {
      bag_count = 0;
    }
    pat_eval_ctx->term_scale =
        weights->stage_scale[pat_stage_for_bag(bag_count)];
  }
  pat_eval_ctx->score_channels = !prune_inactive_units;
  for (int bin_idx = 0; bin_idx < PAT_HOOK_BIN_COUNT; bin_idx++) {
    if (weights->weights[PAT_FEATURE_HOOK_SCORE_START + bin_idx] != 0) {
      pat_eval_ctx->score_channels = true;
    }
  }
  // Only the leave credit reads the hook letters (see unit_hook_letters).
  const bool has_discount = weights->own_asset_discount > 0.0;
  // Walks leave out the hook letters the leave credit needs.
  const bool has_walks = !has_discount;
  pat_eval_ctx->has_walks = has_walks;
  if (has_walks) {
    pat_load_walks(pat_eval_ctx, listed_units, num_units);
  } else {
    pat_load_group_features(pat_eval_ctx);
  }
  // For the lane bounds, by the units' direction: the most a move in each lane
  // across theirs could take off them, as differences from the lane before.
  int64_t lost_steps[2][BOARD_DIM + 1] = {{0}};
  Equity listed_penalties[PAT_MAX_SCAN_UNITS] = {0};
  uint64_t listed_hook_letters[PAT_MAX_SCAN_UNITS];
  uint8_t extents_lo[PAT_MAX_SCAN_UNITS];
  uint8_t extents_hi[PAT_MAX_SCAN_UNITS];
  int64_t total_unit_penalty = 0;
  for (int listed_idx = 0; listed_idx < num_units; listed_idx++) {
    const PATUnit *unit = &listed_units[listed_idx];
    int extent_lo = unit->lo;
    int extent_hi = unit->hi;
    Equity penalty;
    if (has_walks) {
      const PATUnitLanes unit_lanes = {
          .pat_lane = &pat_eval_ctx->pat_lanes[unit->dir][unit->lane],
          .triple_lane = &pat_eval_ctx->triple_lanes[unit->dir][unit->lane],
          .overlay = NULL};
      int tiles_seen[2] = {0};
      penalty = pat_walk_unit(pat_eval_ctx, unit, &unit_lanes, tiles_seen,
                              lost_steps[unit->dir]);
      if (unit->group < PAT_NUM_PREMIUM_CLASSES) {
        pat_walk_extents(unit_lanes.pat_lane,
                         unit->group == PAT_PREMIUM_TWS
                             ? unit_lanes.triple_lane->triples
                             : 0,
                         unit->lo, pat_walk_limit(pat_eval_ctx), tiles_seen[0],
                         tiles_seen[1], &extent_lo, &extent_hi);
      }
    } else {
      int32_t unit_features[PAT_NUM_FEATURES] = {0};
      listed_hook_letters[listed_idx] = 0;
      pat_scan_context_unit(pat_eval_ctx, unit, NULL, unit_features, &extent_lo,
                            &extent_hi, &listed_hook_letters[listed_idx]);
      penalty = pat_dot_unit(pat_eval_ctx, unit->group, unit_features);
    }
    assert(pat_walk_matches_scan(pat_eval_ctx, unit, NULL, penalty, &extent_lo,
                                 &extent_hi));
    listed_penalties[listed_idx] = penalty;
    extents_lo[listed_idx] = (uint8_t)extent_lo;
    extents_hi[listed_idx] = (uint8_t)extent_hi;
    total_unit_penalty += penalty;
  }
  uint16_t order[PAT_MAX_SCAN_UNITS];
  const int num_penalized = pat_order_units(listed_penalties, num_units, order);
  // A move affects a unit only when it has a tile on or directly beside the
  // lane (perpendicular halo of one) within the span of squares the baseline
  // walk visited: squares beyond the walk's break point are unreachable
  // within the empty-square budget either way. Farther effects (a move
  // extending a distant perpendicular word into a lane square's cross set) are
  // deliberately ignored in the per-move delta.
  //
  // So a unit is affected from consecutive rows and from consecutive columns.
  // Its bit in their masks is flipped at the first and after the last; the
  // masks are then the running totals. A move along the unit's lane or beside
  // it could take all of its penalty, so for the lane bounds beside_steps sums
  // the penalties over those lanes the same way.
  uint64_t row_flips[BOARD_DIM + 1][PAT_MASK_WORDS] = {{0}};
  uint64_t col_flips[BOARD_DIM + 1][PAT_MASK_WORDS] = {{0}};
  int64_t beside_steps[2][BOARD_DIM + 1] = {{0}};
  for (int unit_index = 0; unit_index < num_units; unit_index++) {
    const int listed_idx = order[unit_index];
    const PATUnit *unit = &listed_units[listed_idx];
    const Equity unit_penalty = listed_penalties[listed_idx];
    pat_eval_ctx->units[unit_index] = *unit;
    pat_eval_ctx->unit_penalty[unit_index] = unit_penalty;
    if (has_discount) {
      pat_eval_ctx->unit_hook_letters[unit_index] =
          listed_hook_letters[listed_idx];
    }
    const bool horizontal = unit->dir == BOARD_HORIZONTAL_DIRECTION;
    uint64_t (*halo_flips)[PAT_MASK_WORDS] = horizontal ? row_flips : col_flips;
    uint64_t (*extent_flips)[PAT_MASK_WORDS] =
        horizontal ? col_flips : row_flips;
    const int halo_start = unit->lane > 0 ? unit->lane - 1 : 0;
    const int halo_end =
        unit->lane + 2 < BOARD_DIM ? unit->lane + 2 : BOARD_DIM;
    const int extent_start = extents_lo[listed_idx];
    const int extent_end = extents_hi[listed_idx] + 1;
    const int word = unit_index / 64;
    const uint64_t unit_bit = (uint64_t)1 << (unit_index % 64);
    halo_flips[halo_start][word] ^= unit_bit;
    halo_flips[halo_end][word] ^= unit_bit;
    extent_flips[extent_start][word] ^= unit_bit;
    extent_flips[extent_end][word] ^= unit_bit;
    beside_steps[unit->dir][halo_start] += unit_penalty;
    beside_steps[unit->dir][halo_end] -= unit_penalty;
  }
  for (int word = 0; word < PAT_MASK_WORDS; word++) {
    uint64_t row_units = 0;
    uint64_t col_units = 0;
    for (int lane = 0; lane < BOARD_DIM; lane++) {
      row_units ^= row_flips[lane][word];
      col_units ^= col_flips[lane][word];
      pat_eval_ctx->unit_mask_by_row[lane][word] = row_units;
      pat_eval_ctx->unit_mask_by_col[lane][word] = col_units;
    }
  }
  // Reverse index of unit_hook_letters: bit u of units_by_hook_letter[L] set
  // exactly when unit u's baseline scan found a live hook or floater route
  // admitting letter L. Built once per position so a move's own leave (at
  // most RACK_SIZE distinct letters) can find every unit it could exploit
  // in a handful of ORs, entirely independent of the move's placement.
  if (has_discount) {
    memset(pat_eval_ctx->units_by_hook_letter, 0,
           sizeof(pat_eval_ctx->units_by_hook_letter));
  }
  for (int unit_index = 0; has_discount && unit_index < pat_eval_ctx->num_units;
       unit_index++) {
    uint64_t remaining_letters =
        pat_eval_ctx->unit_hook_letters[unit_index] & ~(uint64_t)1;
    while (remaining_letters) {
      const int machine_letter = pat_ctz(remaining_letters);
      remaining_letters &= remaining_letters - 1;
      pat_mask_set(pat_eval_ctx->units_by_hook_letter[machine_letter],
                   unit_index);
    }
  }
  pat_eval_ctx->num_penalized_units = num_penalized;
  pat_eval_ctx->total_unit_penalty = total_unit_penalty;
  pat_eval_ctx->pre_penalty =
      pat_combine(num_penalized > 0 ? pat_eval_ctx->unit_penalty[0] : 0,
                  total_unit_penalty, weights->combine_gamma);
  // Every move's leave is some subset of the player's starting rack, so the
  // units ANY move from this position could earn leave credit for (see
  // pat_leave_affected_units) are a subset of the units reachable through
  // some letter the player's rack holds right now. lane_penalty_bound is
  // position-level, not move-level, so it cannot know which specific leave
  // a later move will keep; folding this worst case in uniformly keeps it a
  // sound upper bound for every move in the lane rather than only the ones
  // whose leave happens to be empty. Empty whenever the file carries no
  // discount, so that case's bound is identical to before this feature.
  pat_mask_clear(pat_eval_ctx->worst_case_leave_units);
  if (weights->own_asset_discount > 0.0 && player_rack) {
    bool rack_has_blank =
        rack_get_letter(player_rack, BLANK_MACHINE_LETTER) > 0;
    const int dist_size = rack_get_dist_size(player_rack);
    for (int ml = 1; ml < dist_size; ml++) {
      if (rack_get_letter(player_rack, ml) > 0) {
        pat_mask_or_into(pat_eval_ctx->worst_case_leave_units,
                         pat_eval_ctx->units_by_hook_letter[ml]);
      }
    }
    if (rack_has_blank) {
      for (int ml = 1; ml < MAX_ALPHABET_SIZE; ml++) {
        pat_mask_or_into(pat_eval_ctx->worst_case_leave_units,
                         pat_eval_ctx->units_by_hook_letter[ml]);
      }
    }
  }
  if (has_discount) {
    for (int lane = 0; lane < BOARD_DIM; lane++) {
      uint64_t row_bound_units[PAT_MASK_WORDS];
      uint64_t col_bound_units[PAT_MASK_WORDS];
      for (int word = 0; word < PAT_MASK_WORDS; word++) {
        row_bound_units[word] = pat_eval_ctx->unit_mask_by_row[lane][word] |
                                pat_eval_ctx->worst_case_leave_units[word];
        col_bound_units[word] = pat_eval_ctx->unit_mask_by_col[lane][word] |
                                pat_eval_ctx->worst_case_leave_units[word];
      }
      pat_eval_ctx->lane_penalty_bound[BOARD_HORIZONTAL_DIRECTION][lane] =
          pat_eval_scaled(pat_eval_ctx, pat_units_penalty_bound(
                                            pat_eval_ctx, row_bound_units));
      pat_eval_ctx->lane_penalty_bound[BOARD_VERTICAL_DIRECTION][lane] =
          pat_eval_scaled(pat_eval_ctx, pat_units_penalty_bound(
                                            pat_eval_ctx, col_bound_units));
    }
  } else {
    // No leave widens what a lane reaches, so its units are the mask's.
    for (int dir = 0; dir < 2; dir++) {
      uint64_t (*unit_masks)[PAT_MASK_WORDS] =
          dir == BOARD_HORIZONTAL_DIRECTION ? pat_eval_ctx->unit_mask_by_row
                                            : pat_eval_ctx->unit_mask_by_col;
      int64_t lost_penalty = 0;
      for (int lane = 0; lane < BOARD_DIM; lane++) {
        lost_penalty += beside_steps[dir][lane] + lost_steps[1 - dir][lane];
        pat_eval_ctx->lane_penalty_bound[dir][lane] = pat_reached_units_bound(
            pat_eval_ctx, unit_masks[lane], lost_penalty);
      }
    }
  }
}

void pat_eval_context_set_kwg(PATEvalContext *pat_eval_ctx, const KWG *kwg,
                              game_variant_t variant) {
  pat_eval_ctx->kwg = kwg;
  pat_eval_ctx->woadwage = variant == GAME_VARIANT_WOADWAGE;
}

void pat_eval_context_set_hook_sets(PATEvalContext *pat_eval_ctx,
                                    PATHookSetCache *hook_sets) {
  if (hook_sets->kwg != pat_eval_ctx->kwg ||
      hook_sets->woadwage != pat_eval_ctx->woadwage) {
    memset(hook_sets, 0, sizeof(*hook_sets));
    hook_sets->kwg = pat_eval_ctx->kwg;
    hook_sets->woadwage = pat_eval_ctx->woadwage;
  }
  pat_eval_ctx->hook_sets = hook_sets;
}

void pat_eval_context_load(PATEvalContext *pat_eval_ctx,
                           const PATWeights *weights, const Square *lanes,
                           const LetterDistribution *ld,
                           const Rack *player_rack,
                           uint32_t enabled_classes_mask,
                           int opponent_rack_size) {
  pat_require_prepared(weights);
  pat_eval_context_load_units(pat_eval_ctx, weights, lanes, ld, player_rack,
                              true, enabled_classes_mask, opponent_rack_size,
                              NULL);
}

void pat_eval_context_load_board(PATEvalContext *pat_eval_ctx,
                                 PATBoardLayout *layout,
                                 const PATWeights *weights, const Square *lanes,
                                 const LetterDistribution *ld,
                                 uint32_t enabled_classes_mask,
                                 int opponent_rack_size) {
  pat_require_prepared(weights);
  pat_eval_context_load_units(pat_eval_ctx, weights, lanes, ld, NULL, true,
                              enabled_classes_mask, opponent_rack_size, layout);
}

void pat_eval_context_load_all_units(PATEvalContext *pat_eval_ctx,
                                     const PATWeights *weights,
                                     const Square *lanes,
                                     const LetterDistribution *ld,
                                     const Rack *player_rack,
                                     int opponent_rack_size) {
  pat_eval_context_load_units(pat_eval_ctx, weights, lanes, ld, player_rack,
                              false, PAT_CLASS_MASK_ALL, opponent_rack_size,
                              NULL);
}

// Returns the bitset of scan units the move can affect (see the
// unit_mask_by_row comment in the header).
static inline void pat_move_affected_units(const PATEvalContext *pat_eval_ctx,
                                           int row_start, int row_end,
                                           int col_start, int col_end,
                                           uint64_t *affected_units) {
  // Few boards have units in more than the first words.
  for (int word = 0; word < PAT_MASK_WORDS; word++) {
    affected_units[word] = 0;
  }
  for (int word = 0; word * 64 < pat_eval_ctx->num_units; word++) {
    uint64_t row_units = 0;
    uint64_t col_units = 0;
    for (int row = row_start; row <= row_end; row++) {
      row_units |= pat_eval_ctx->unit_mask_by_row[row][word];
    }
    for (int col = col_start; col <= col_end; col++) {
      col_units |= pat_eval_ctx->unit_mask_by_col[col][word];
    }
    affected_units[word] = row_units & col_units;
  }
}

// Bit L (L != BLANK_MACHINE_LETTER) is set when the leave holds at least
// one unblanked tile of machine letter L; *has_blank_out reports whether
// the leave holds a blank, which could stand in for whatever letter a
// hook needs. A NULL leave (a caller with no leave to offer) reports an
// empty mask and no blank, which is exactly "this move's own leave helps
// nothing" -- safe by construction, not a special case below.
static uint64_t pat_leave_letter_mask(const Rack *leave, bool *has_blank_out) {
  *has_blank_out = false;
  uint64_t mask = 0;
  if (!leave) {
    return 0;
  }
  const int dist_size = rack_get_dist_size(leave);
  for (int ml = 0; ml < dist_size; ml++) {
    if (rack_get_letter(leave, ml) == 0) {
      continue;
    }
    if (ml == BLANK_MACHINE_LETTER) {
      *has_blank_out = true;
    } else {
      mask |= (uint64_t)1 << ml;
    }
  }
  return mask;
}

// Every unit reachable through some letter in letter_mask, via the reverse
// index (see units_by_hook_letter); every unit with any live route at all
// when has_blank, since a blank stands in for whatever letter a hook needs.
static void pat_units_from_letter_mask(const PATEvalContext *pat_eval_ctx,
                                       uint64_t letter_mask, bool has_blank,
                                       uint64_t *units_out) {
  pat_mask_clear(units_out);
  uint64_t remaining_letters = letter_mask;
  while (remaining_letters) {
    const int machine_letter = pat_ctz(remaining_letters);
    remaining_letters &= remaining_letters - 1;
    pat_mask_or_into(units_out,
                     pat_eval_ctx->units_by_hook_letter[machine_letter]);
  }
  if (has_blank) {
    for (int machine_letter = 1; machine_letter < MAX_ALPHABET_SIZE;
         machine_letter++) {
      pat_mask_or_into(units_out,
                       pat_eval_ctx->units_by_hook_letter[machine_letter]);
    }
  }
}

// Units the move's own leave could exploit itself (see unit_hook_letters),
// independent of whether its placement geometrically touches them. Empty
// whenever the file carries no discount, so that case matches every
// earlier file's behavior exactly -- byte for byte, not just numerically.
static void pat_leave_affected_units(const PATEvalContext *pat_eval_ctx,
                                     const Rack *leave,
                                     uint64_t *leave_units_out) {
  pat_mask_clear(leave_units_out);
  if (pat_eval_ctx->weights->own_asset_discount <= 0.0) {
    return;
  }
  bool leave_has_blank = false;
  const uint64_t leave_mask = pat_leave_letter_mask(leave, &leave_has_blank);
  pat_units_from_letter_mask(pat_eval_ctx, leave_mask, leave_has_blank,
                             leave_units_out);
}

// Bounds pat_eval_move_penalty(move, leave) without rescanning: the units the
// move can reach and the units its leave could exploit (see
// pat_leave_affected_units) can each move all the way to 0 at best, so both
// sets are zeroed for the bound. A NULL leave uses
// worst_case_leave_units, since assuming no credit would make the bound too
// small.
Equity pat_eval_move_penalty_bound(const PATEvalContext *pat_eval_ctx,
                                   const Move *move, const Rack *leave) {
  if (!pat_eval_ctx || !pat_eval_ctx->weights) {
    return 0;
  }
  // The utility correction is exact and cheap, so the bound carries it
  // as is rather than bounding it.
  const Equity utility = pat_eval_utility_adjustment(pat_eval_ctx, move);
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return pat_eval_scaled(pat_eval_ctx, pat_eval_ctx->pre_penalty) + utility;
  }
  const bool vertical = board_is_dir_vertical(move_get_dir(move));
  const int row_start = move_get_row_start(move);
  const int col_start = move_get_col_start(move);
  const int tiles_length = move_get_tiles_length(move);
  const int row_end = vertical ? row_start + tiles_length - 1 : row_start;
  const int col_end = vertical ? col_start : col_start + tiles_length - 1;
  uint64_t affected_units[PAT_MASK_WORDS];
  pat_move_affected_units(pat_eval_ctx, row_start, row_end, col_start, col_end,
                          affected_units);
  uint64_t leave_units[PAT_MASK_WORDS];
  if (leave) {
    pat_leave_affected_units(pat_eval_ctx, leave, leave_units);
  } else {
    for (int word = 0; word < PAT_MASK_WORDS; word++) {
      leave_units[word] = pat_eval_ctx->worst_case_leave_units[word];
    }
  }
  uint64_t combined_units[PAT_MASK_WORDS];
  for (int word = 0; word < PAT_MASK_WORDS; word++) {
    combined_units[word] = affected_units[word] | leave_units[word];
  }
  return pat_eval_scaled(pat_eval_ctx, pat_units_penalty_bound(
                                           pat_eval_ctx, combined_units)) +
         utility;
}

// The opening adjustment for a move on an empty board (see
// PAT_OPENING_TILES_ROW_PREFIX): a placement's entry for its tile count, and
// the exchange entry for both an exchange and a pass, which leave the board
// empty alike (so the table cannot break a static tie between them). Applies
// to either player while the board is empty; zero once a tile is down.
static inline Equity pat_opening_adjustment(const PATEvalContext *pat_eval_ctx,
                                            const Move *move) {
  if (!pat_eval_ctx->board_is_empty) {
    return 0;
  }
  if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return pat_eval_ctx->weights->opening_tiles[move_get_tiles_played(move)];
  }
  return pat_eval_ctx->weights->opening_exchange;
}

static Equity pat_eval_move_penalty_scaled(const PATEvalContext *pat_eval_ctx,
                                           const Move *move, const Rack *leave,
                                           Equity scaled_floor);

Equity pat_eval_move_penalty_capped(const PATEvalContext *pat_eval_ctx,
                                    const Move *move, const Rack *leave,
                                    Equity floor) {
  if (!pat_eval_ctx || !pat_eval_ctx->weights) {
    return 0;
  }
  // The opening adjustment is <= 0 like everything else here, so every
  // bound on the term stays a bound without knowing about it. The utility
  // correction is not; see pat_eval_utility_bound. Both are exact and
  // cheap, so the floor passes through them to the scaled term.
  const Equity adjustments = pat_opening_adjustment(pat_eval_ctx, move) +
                             pat_eval_utility_adjustment(pat_eval_ctx, move);
  Equity scaled_floor = EQUITY_MIN_VALUE;
  if (floor > EQUITY_MIN_VALUE) {
    int64_t needed = (int64_t)floor - adjustments;
    if (needed < EQUITY_MIN_VALUE) {
      needed = EQUITY_MIN_VALUE;
    } else if (needed > EQUITY_MAX_VALUE) {
      needed = EQUITY_MAX_VALUE;
    }
    scaled_floor = (Equity)needed;
  }
  return pat_eval_move_penalty_scaled(pat_eval_ctx, move, leave, scaled_floor) +
         adjustments;
}

Equity pat_eval_move_penalty(const PATEvalContext *pat_eval_ctx,
                             const Move *move, const Rack *leave) {
  return pat_eval_move_penalty_capped(pat_eval_ctx, move, leave,
                                      EQUITY_MIN_VALUE);
}

// Rescan only the units the move can reach (geometrically, or through
// its own leave) and combine the whole set: the units in neither set
// keep exactly the penalty they were loaded with, so the sum is the
// unreached units' baselines plus each reached unit's new penalty, and
// the worst is the lesser of the reached units' new penalties and the
// first unreached unit in penalty order.
//
// A reached unit not rescanned yet counts as 0, the most the move can
// gain there, so combining what is known bounds the term from above at
// every step: pat_combine is nondecreasing in each unit, and scaling
// keeps the order. The reached units are rescanned worst baseline first,
// which lowers that bound fastest, and the rescans stop once it falls below
// the floor. The sum and the worst do not depend on the order, so a finished
// scan gives the same term either way.

// The scaled term of the overlay's move, for a context whose units are walked
// (see PATEvalContext.has_walks): the exact term, or an upper bound on it below
// scaled_floor.
static Equity pat_eval_walked_term(const PATEvalContext *pat_eval_ctx,
                                   const PATMoveOverlay *overlay,
                                   Equity scaled_floor) {
  uint64_t reached_units[PAT_MASK_WORDS];
  pat_move_affected_units(pat_eval_ctx, overlay->row_start, overlay->row_end,
                          overlay->col_start, overlay->col_end, reached_units);
  const double combine_gamma = pat_eval_ctx->weights->combine_gamma;
  int64_t sum = pat_unreached_sum(pat_eval_ctx, reached_units);
  int64_t worst = pat_worst_unreached_penalty(pat_eval_ctx, reached_units);
  // With every reached unit at 0 (pat_eval_move_penalty_bound's bound).
  Equity term =
      pat_eval_scaled(pat_eval_ctx, pat_combine(worst, sum, combine_gamma));
  if (term < scaled_floor) {
    return term;
  }
  // Only remembered hooks use the move's own lane.
  const PATLane *move_lane_before = NULL;
  if (overlay->hook_sets != NULL) {
    const int move_dir = overlay->vertical ? BOARD_VERTICAL_DIRECTION
                                           : BOARD_HORIZONTAL_DIRECTION;
    const int move_lane =
        overlay->vertical ? overlay->col_start : overlay->row_start;
    if (((pat_eval_ctx->lanes_with_units[move_dir] >> move_lane) & 1) != 0) {
      move_lane_before = &pat_eval_ctx->pat_lanes[move_dir][move_lane];
    }
  }
  // The lanes the move reaches, as they are after it, each worked out when
  // the first of its units needs it, and which of those it changes.
  PATLane lanes_after[2][BOARD_DIM];
  PATTripleLane triple_lanes_after[2][BOARD_DIM];
  uint32_t lanes_after_loaded[2] = {0};
  uint32_t lanes_changed[2] = {0};
  for (int word = 0; word * 64 < pat_eval_ctx->num_units; word++) {
    uint64_t bits = reached_units[word];
    while (bits != 0) {
      const int unit_index = word * 64 + pat_ctz(bits);
      bits &= bits - 1;
      const PATUnit *unit = &pat_eval_ctx->units[unit_index];
      const int dir = unit->dir;
      const int lane = unit->lane;
      const PATUnitLanes unit_lanes = {.pat_lane = &lanes_after[dir][lane],
                                       .triple_lane =
                                           &triple_lanes_after[dir][lane],
                                       .overlay = overlay};
      if (((lanes_after_loaded[dir] >> lane) & 1) == 0) {
        lanes_after_loaded[dir] |= 1U << lane;
        const bool has_triples =
            ((pat_eval_ctx->lanes_with_triples[dir] >> lane) & 1) != 0;
        const bool changed = pat_load_lane_after_move(
            &lanes_after[dir][lane],
            has_triples ? unit_lanes.triple_lane : NULL,
            &pat_eval_ctx->pat_lanes[dir][lane],
            &pat_eval_ctx->triple_lanes[dir][lane], move_lane_before,
            pat_eval_ctx->lanes, pat_eval_ctx->ld, pat_eval_ctx->unseen_counts,
            &pat_eval_ctx->unseen_planes, dir, lane,
            pat_eval_ctx->score_channels, overlay);
        lanes_changed[dir] |= (uint32_t)changed << lane;
      }
      Equity penalty = pat_eval_ctx->unit_penalty[unit_index];
      if (((lanes_changed[dir] >> lane) & 1) != 0) {
        int tiles_seen[2];
        penalty =
            pat_walk_unit(pat_eval_ctx, unit, &unit_lanes, tiles_seen, NULL);
      }
      assert(pat_walk_matches_scan(pat_eval_ctx, unit, overlay, penalty, NULL,
                                   NULL));
      if (penalty == 0) {
        continue;
      }
      sum += penalty;
      if (penalty < worst) {
        worst = penalty;
      }
      term =
          pat_eval_scaled(pat_eval_ctx, pat_combine(worst, sum, combine_gamma));
      if (term < scaled_floor) {
        return term;
      }
    }
  }
  // Movegen skips plays on the strength of the lane's bound.
  assert(term <=
         pat_eval_lane_defense_bound(pat_eval_ctx, move_get_dir(overlay->move),
                                     overlay->vertical ? overlay->col_start
                                                       : overlay->row_start));
  return term;
}

// The same for a context whose weights credit the move's leave (see
// PATWeights.own_asset_discount), which needs the scans' hook letters.
static Equity pat_eval_credited_term(const PATEvalContext *pat_eval_ctx,
                                     const PATMoveOverlay *overlay,
                                     const Rack *leave, Equity scaled_floor) {
  uint64_t affected_units[PAT_MASK_WORDS];
  pat_move_affected_units(pat_eval_ctx, overlay->row_start, overlay->row_end,
                          overlay->col_start, overlay->col_end, affected_units);
  // Units the move's own leave could exploit, whether or not its placement
  // touches them (see unit_hook_letters). This uses the pre-move index, which
  // is right for a unit the move does not touch; a touched unit may have
  // gained or lost hook letters, so it is rechecked below against its overlay
  // rescan.
  const double discount = pat_eval_ctx->weights->own_asset_discount;
  bool leave_has_blank = false;
  const uint64_t leave_mask = pat_leave_letter_mask(leave, &leave_has_blank);
  uint64_t leave_units[PAT_MASK_WORDS];
  pat_leave_affected_units(pat_eval_ctx, leave, leave_units);
  uint64_t combined_units[PAT_MASK_WORDS];
  for (int word = 0; word < PAT_MASK_WORDS; word++) {
    combined_units[word] = affected_units[word] | leave_units[word];
  }
  const double combine_gamma = pat_eval_ctx->weights->combine_gamma;
  int64_t sum = pat_unreached_sum(pat_eval_ctx, combined_units);
  int64_t worst = pat_worst_unreached_penalty(pat_eval_ctx, combined_units);
  // With every reached unit at 0 (pat_eval_move_penalty_bound's bound).
  Equity term =
      pat_eval_scaled(pat_eval_ctx, pat_combine(worst, sum, combine_gamma));
  if (term < scaled_floor) {
    return term;
  }
  for (int word = 0; word * 64 < pat_eval_ctx->num_units; word++) {
    uint64_t bits = combined_units[word];
    while (bits != 0) {
      const int unit_index = word * 64 + pat_ctz(bits);
      bits &= bits - 1;
      Equity penalty;
      bool qualifies_for_credit;
      if (pat_mask_test(affected_units, unit_index)) {
        const PATUnit *unit = &pat_eval_ctx->units[unit_index];
        int32_t overlay_features[PAT_NUM_FEATURES] = {0};
        uint64_t fresh_hook_letters = 0;
        // The same rack the training label was built against: whatever the
        // player holds now, not the leave this move would keep. Training
        // opens its observation after the mover has drawn back to full, so
        // scoring a candidate against its leave would call every hook
        // uncontested in proportion to how many tiles the move played,
        // which is a penalty on bingos and nothing to do with hooks.
        pat_scan_context_unit(pat_eval_ctx, unit, overlay, overlay_features,
                              NULL, NULL, &fresh_hook_letters);
        penalty = pat_dot_unit(pat_eval_ctx, unit->group, overlay_features);
        // The move's own placement can create or destroy this unit's hook
        // letters (a newly hooked square, or covering one that existed at
        // baseline), so eligibility is re-checked against the fresh,
        // overlay-aware scan rather than trusted from the baseline reverse
        // index that built leave_units.
        qualifies_for_credit = leave_has_blank
                                   ? fresh_hook_letters != 0
                                   : (fresh_hook_letters & leave_mask) != 0;
      } else {
        // Reached only through the leave: the move's placement never
        // touched this unit, so its geometry (and hence its hook letters)
        // is exactly what was loaded, and the baseline membership test is
        // still correct.
        penalty = pat_eval_ctx->unit_penalty[unit_index];
        qualifies_for_credit = pat_mask_test(leave_units, unit_index);
      }
      if (qualifies_for_credit) {
        // p <= 0 and discount in [0, 1], so p * (1 - discount) always
        // lands in [p, 0]: the credit can shrink a penalty toward zero
        // but never past it, so no new shadow-pruning bound is needed.
        penalty = (Equity)lround((double)penalty * (1.0 - discount));
      }
      sum += penalty;
      if (penalty < worst) {
        worst = penalty;
      }
      term =
          pat_eval_scaled(pat_eval_ctx, pat_combine(worst, sum, combine_gamma));
      if (term < scaled_floor) {
        return term;
      }
    }
  }
  return term;
}

// The scaled term. Once an upper bound on the term falls below scaled_floor,
// returns that bound instead (see pat_eval_move_penalty_capped);
// EQUITY_MIN_VALUE never stops early, since no combination falls below it.
static Equity pat_eval_move_penalty_scaled(const PATEvalContext *pat_eval_ctx,
                                           const Move *move, const Rack *leave,
                                           Equity scaled_floor) {
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    // Exchanges and passes leave the board unchanged, so their defense term
    // is exactly the position baseline. Including it keeps the comparison
    // against tile placements (whose term is baseline plus delta) fair.
    return pat_eval_scaled(pat_eval_ctx, pat_eval_ctx->pre_penalty);
  }
  const bool vertical = board_is_dir_vertical(move_get_dir(move));
  const int row_start = move_get_row_start(move);
  const int col_start = move_get_col_start(move);
  const int tiles_length = move_get_tiles_length(move);
  const PATWeights *weights = pat_eval_ctx->weights;
  const PATMoveOverlay overlay = {
      .move = move,
      .row_start = row_start,
      .col_start = col_start,
      .row_end = vertical ? row_start + tiles_length - 1 : row_start,
      .col_end = vertical ? col_start : col_start + tiles_length - 1,
      .vertical = vertical,
      .hook_flex = weights->hook_flex,
      .kwg = weights->exact_created_hooks ? pat_eval_ctx->kwg : NULL,
      .lanes = pat_eval_ctx->lanes,
      .hook_sets = pat_eval_ctx->hook_sets,
      .run_kwg = weights->exact_fresh_runs ? pat_eval_ctx->kwg : NULL,
      .woadwage = pat_eval_ctx->woadwage,
  };
  return pat_eval_ctx->has_walks
             ? pat_eval_walked_term(pat_eval_ctx, &overlay, scaled_floor)
             : pat_eval_credited_term(pat_eval_ctx, &overlay, leave,
                                      scaled_floor);
}
