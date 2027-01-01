#ifndef MOVE_GEN_BASE_H
#define MOVE_GEN_BASE_H

// The move generator's state, and the helpers that read the lane being
// searched and record the plays found there. move_gen.c generates classic
// plays with them, and the variant generators it dispatches to use them too.

#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/rack_defs.h"
#include "../ent/anchor.h"
#include "../ent/bit_rack.h"
#include "../ent/board.h"
#include "../ent/bonus_square.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/if_only_move.h"
#include "../ent/klv.h"
#include "../ent/kwg.h"
#include "../ent/lane_shadow_cache.h"
#include "../ent/leave_map.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/pat_board_cache.h"
#include "../ent/pat_eval.h"
#include "../ent/pool_shift.h"
#include "../ent/rack.h"
#include "../ent/static_eval.h"
#include "../util/io_util.h"
#include "wmp_move_gen.h"
#include "wordsmog_blank_sets.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

// Per-thread cache of KLV walk results (leave_values[128] and
// best_leaves[8]) keyed by player_bit_rack, computed on demand on cache
// miss and reused on recurring racks in the sim rollouts, so the per-rack
// KLV/KWG descent is skipped once the rack has been seen. Direct-mapped.
#ifndef MOVEGEN_KLV_LEAVES_CACHE_SIZE
#define MOVEGEN_KLV_LEAVES_CACHE_SIZE 256
#endif

// The exchange of a rack with the greatest leave value.
typedef struct BestExchange {
  Equity leave_value;
  // The leave's index in the leave map.
  int map_index;
  // Whether another exchange's leave has the same value.
  bool is_tied;
} BestExchange;

typedef struct KlvLeavesCacheEntry {
  BitRack key;
  bool valid;
  // Per-subset (128-slot) leave_values, same layout as leave_map.leave_values.
  Equity leave_values[1 << RACK_SIZE];
  // Per-leave-size max leave across canonical subsets.
  Equity best_leaves[RACK_SIZE + 1];
  BestExchange best_exchange;
} KlvLeavesCacheEntry;

// Size of the per-thread cache of
// wmp_move_gen_enumerate_nonplaythrough_subracks results. Keyed by
// player_bit_rack. The enumeration output is a function of the rack alone, so
// caching it saves 5-20% of sim time when the same rack recurs across rollouts
// (typical in MCTS-style sims). Direct-mapped.
#ifndef MOVEGEN_SUBRACK_CACHE_SIZE
#define MOVEGEN_SUBRACK_CACHE_SIZE 64
#endif

// Number of subrack slots stored per rack. Matches (1 << RACK_SIZE) which
// is the total number of multi-subset combinations of a RACK_SIZE-tile rack.
#define MOVEGEN_SUBRACK_CACHE_ENTRIES (1 << RACK_SIZE)

typedef struct SubrackEnumCacheEntry {
  BitRack key;
  bool valid;
  // Flat array indexed by subracks_get_combination_offset(size) + idx_for_size.
  BitRack subracks[MOVEGEN_SUBRACK_CACHE_ENTRIES];
  Equity leave_values[MOVEGEN_SUBRACK_CACHE_ENTRIES];
  Equity tile_score_sums[MOVEGEN_SUBRACK_CACHE_ENTRIES];
  Equity highest_tile_scores[MOVEGEN_SUBRACK_CACHE_ENTRIES];
  Equity second_tile_scores[MOVEGEN_SUBRACK_CACHE_ENTRIES];
  // Lazily populated wmp_entry pointers per subrack, also rack-determined:
  // WMP_ENTRY_UNRESOLVED, a resolved miss (NULL), or a resolved entry.
  // Invalidated when the WMP pointer changes.
  const WMPEntry *wmp_entries[MOVEGEN_SUBRACK_CACHE_ENTRIES];
  uint8_t count_by_size[RACK_SIZE + 1];
} SubrackEnumCacheEntry;

typedef struct UnrestrictedMultiplier {
  uint8_t multiplier;
  uint8_t column;
} UnrestrictedMultiplier;

// A player's movegen budget for one move (-movebudget, -mb1, -mb2): the move
// generations it may spend choosing it -- its inference, simulation and
// solving together. Set on the thread that chooses the move
// (gen_set_movegen_budget), and by each thread that thread starts for the
// move's search, so every generation any of them makes is charged to it.
// Charged a batch at a time, so a move may run a batch per thread past its
// limit before its search sees it spent; a limit of 0 is never spent.
typedef struct MovegenBudget {
  uint64_t limit;
  _Atomic uint64_t spent;
} MovegenBudget;

#ifdef MAGPIE_BIG
// What a generation of an If Only game's plays holds besides (see
// movegen_if_only.h).
typedef struct IfOnlyGen {
  bool is_if_only;
  // Whether loading a position keeps the plays recorded so far, to add those of
  // the position after a swap, and whether recording the pass is put off.
  bool keeps_plays;
  bool puts_off_pass;
  // Whether the plays searched for are those with a flip.
  bool is_flip_pass;
  // Whether a flip pass looks up its words in a word graph of alphagrams, as
  // it would in the wordmap that there isn't.
  bool uses_alphagrams;
  // The swap made before the position, and while a play is recorded, its flip.
  IfOnlyMove move;
  // Whether what a flip pass's plays are worth depends on their leaves by more
  // than the leave value.
  bool pat_reads_leaves;
  // The rack's tiles in the order of the leave map's bits, the bits of those
  // that are the same as the tile below, and how many of the lowest are blanks.
  MachineLetter tiles[RACK_SIZE];
  int num_tiles;
  int repeated_tiles;
  int num_real_blanks;
  // A flip pass with the wordmap has a subrack for each choice of the rack's
  // tiles that leaves one to flip, with a blank added for that one. They are
  // where the WMPMoveGen has its nonplaythrough subracks, indexed by how many
  // tiles they have without the blank. This is by that index: the tiles that
  // are left, the flipped one included, as an index of the leave map, and the
  // one whose flip is the best.
  bool has_subracks[RACK_SIZE + 1];
  uint16_t kept_tiles[1 << RACK_SIZE];
  MachineLetter best_flipped_tiles[1 << RACK_SIZE];
  // The index of the subrack whose plays are being recorded.
  int subrack_idx;
  // For the nonplaythrough plays of each number of tiles, whether it is known
  // yet if any subrack makes a word, whether one does, and then the part of
  // their bound that is not the score.
  bool knows_length[RACK_SIZE + 1];
  bool has_word_of_length[RACK_SIZE + 1];
  Equity nonplaythrough_equities[RACK_SIZE + 1];
  // Room for a copy of the game with a swap made, or NULL, and the fingerprint
  // of the letter distribution whose bag it has room for.
  Game *game_after_swap;
  uint64_t game_after_swap_ld_fingerprint;
} IfOnlyGen;
#endif

typedef struct MoveGen {
  // Move generations made on this MoveGen: generate_moves and
  // generate_small_moves_in_lanes calls, by whichever thread holds it. Never
  // reset; see gen_get_movegen_count.
  uint64_t movegen_count;
  // Generations not yet charged to the running command's movegen limit
  // (gen_start_movegen_limit): charged a batch at a time, so the hot path
  // stays a local increment.
  uint64_t limit_uncharged;
  // The move this thread is searching for, if it has a movegen budget, and
  // generations not yet charged to it.
  MovegenBudget *movegen_budget;
  uint64_t budget_uncharged;
  // Owned by this MoveGen struct
  int current_row_index;
  int current_anchor_col;
  uint64_t anchor_left_extension_set;
  uint64_t anchor_right_extension_set;

  int last_anchor_col;
  int dir;
  int max_tiles_to_play;
  // The most max_tiles_to_play of the anchors the small shadow has added since
  // gen_search_lane_above_cutoff cleared it.
  int lane_max_tiles_to_play;
  int tiles_played;
  int first_played_tile_col;
  int number_of_plays;
  int move_sort_type;
  move_record_t move_record_type;
  int number_of_tiles_in_bag;
  // Whether a subrack's leave may take part in the bound that decides if the
  // subrack can still beat the cutoff: only when the bag is not empty and
  // the sort is by equity.
  bool wmp_prune_subracks_by_leave;
  int player_index;
  Equity bingo_bonus;
  // MOVE_RECORD_BEST_SMALL only: added to the ranking value (not the recorded
  // score) of a play of best_small_out_rack_size tiles, i.e. one that uses the
  // whole rack.
  Equity best_small_out_bonus;
  int best_small_out_rack_size;
  // MoveGenArgs.best_small_face_weight for MOVE_RECORD_BEST_SMALL_FACE, and 0
  // for every other record type.
  int best_small_face_weight;
  // The most that a play of each number of tiles adds to its score in its
  // ranking value: best_small_out_bonus for the whole rack, and with a face
  // weight, the weight times the face value of that many of the rack's
  // highest tiles.
  Equity best_small_bound_bonuses[RACK_SIZE + 1];
  bool kwgs_are_shared;
  bool is_wordsmog;
  Rack player_rack;
  Rack player_rack_shadow_right_copy;
  // Using to save the player's full rack
  // for shadow playing and then is later
  // used for alpha generation
  Rack full_player_rack;
  Rack bingo_alpha_rack;
  Rack bingo_alpha_rack_shadow_right_copy;
  Rack opponent_rack;
  Rack leave;
  // In the padding before board_lanes, so no field before it moves.
  bool is_woadwage;
  // Read-only view into the board's lanes for the current cross index;
  // refreshed by gen_load_position each call.
  // Direct views into the board (not copies): board_lanes points at all lane
  // squares for the cross index, row_squares at the current row/dir within it.
  // Square grew large enough that copying a row per anchor cost more than the
  // locality it bought, so move generation reads the board in place.
  const Square *board_lanes;
  const Square *row_squares;
  uint8_t row_number_of_anchors_cache[(BOARD_DIM) * 2];
  Equity opening_move_word_penalties[(BOARD_DIM) * 2];
  Equity opening_move_letter_penalties[(BOARD_DIM) * 2];
  // PAT evaluation state; disabled (weights NULL) unless the player
  // has PAT weights loaded and the record/sort types use static equity.
  PATEvalContext pat_eval_ctx;
  // The context in use: pat_eval_ctx, or with board-only PAT (see
  // pat_board_cache.h) the player's cached context for the board.
  PATEvalContext *pat_ctx;
  // With board-only PAT, where a move's term depends only on the board and
  // the move: the cache of exact terms and the board's key in it. NULL when
  // terms are not cached.
  PATBoardCacheTerm *pat_terms;
  uint64_t pat_term_key;
  // pat_eval_lane_penalty_bound for the lane the shadow phase is on, folded
  // into every shadow equity bound recorded from it (zero when disabled).
  Equity pat_lane_penalty_bound;
  int board_number_of_tiles_played;
  int cross_index;
  Move best_move_and_current_move[2];
  int best_move_index;
  Equity current_anchor_highest_possible_score;
  // Updated every time a play is recorded
  Equity cutoff_equity_or_score;
  // This field is only used for the MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST
  // record type
  Equity best_move_equity_or_score;
  Equity eq_margin_movegen;

  // Inference cutoff fields
  Equity target_equity_cutoff;
  Equity anchor_equity_cutoff;
  bool stop_on_threshold;
  // By lane, the anchor columns whose plays this generation does not search,
  // or NULL (MoveGenArgs.skip_anchor_cols).
  const uint32_t *skip_anchor_cols;
  // MoveGenArgs.anchor_equity_caps, or NULL.
  const Equity *anchor_equity_caps;
  // With caps, a lane whose every unskipped anchor has one is not shadowed
  // until its bound, the largest cap plus the lane's bound on the PAT term,
  // is at least every heaped anchor's; a best move above the bound first
  // leaves it unshadowed.
  uint64_t deferred_lanes;
  Equity deferred_lane_bounds[2 * BOARD_DIM];
  bool threshold_exceeded;

  MachineLetter strip[(MOVE_MAX_TILES)];
  MachineLetter exchange_strip[(MOVE_MAX_TILES)];
  // MOVE_RECORD_TILES_PLAYED mode fields:
  // Bitvector of machine letters that appear in any valid move.
  // Bit i is set if machine letter i is playable.
  uint64_t tiles_played_bv;
  // Bitvector of machine letters on the rack (target for early exit).
  // Generation stops when (tiles_played_bv & target_tiles_bv) ==
  // target_tiles_bv.
  uint64_t target_tiles_bv;
  LeaveMap leave_map;
  BitRack player_bit_rack;
  // Shadow plays
  int current_left_col;
  int current_right_col;

  // Used to calculate the maximum score for an anchor. We don't know which
  // tiles will go in which unrestricted squares, so effective multipliers are
  // kept in descending order. The cross-word components need no ordering; they
  // are retained only to rebuild the effective list when the main-word
  // multiplier changes.
  UnrestrictedMultiplier unrestricted_multipliers[WORD_ALIGNING_RACK_SIZE];
  uint16_t descending_effective_letter_multipliers[WORD_ALIGNING_RACK_SIZE];
  uint8_t num_unrestricted_multipliers;
  uint8_t last_word_multiplier;

  // Rightward exploration can reorder the effective array. The append-only
  // backup entries need only their count restored, so they need no copy.
  uint16_t desc_eff_letter_muls_copy[WORD_ALIGNING_RACK_SIZE];

  // Since shadow does not have backtracking besides when switching from going
  // right back to going left, it is convenient to store these parameters here
  // rather than using function arguments for them.

  // This is a sum of already-played crosswords and tiles restricted to a known
  // empty square (times a letter or word multiplier). It's a part of the score
  // not affected by the overall mainword multiplier.
  Equity shadow_perpendicular_additional_score;

  // This is a sum of both the playthrough tiles and tiles restricted to a known
  // empty square (times their letter multiplier). It will be multiplied by
  // shadow_word_multiplier as part of computing score shadow_record.
  Equity shadow_mainword_restricted_score;

  // Product of word multipliers used by newly played tiles.
  int shadow_word_multiplier;

  Equity highest_shadow_equity;
  Equity highest_shadow_score;
  int number_of_letters_on_rack;
  const KWG *kwg;
  const KLV *klv;
  // Snapshot of klv->mutation_counter captured at the last gen_load_position
  // call. If the KLV's leave_values have been mutated in place since then
  // (including between leavegen generations), leave-derived caches must be
  // invalidated even though the KLV pointer is unchanged.
  uint64_t klv_mutation_counter_at_load;
  // The KLV's instance id and the WMP's instance fingerprint captured at the
  // last gen_load_position call. The MoveGen cache is pooled per thread and
  // outlives the Configs the engine creates and destroys; when a Config is
  // freed and another loaded, the allocator can hand the new KLV/WMP the freed
  // one's struct address (ABA). A KLV/WMP pointer (or lexicon name) comparison
  // reads "unchanged" and keeps stale leave_values / dangling wmp_entry
  // pointers cached. The KLV's id is unique to each load (the allocator can
  // reuse its arrays' addresses as well, see klv_next_instance_id); the WMP's
  // fingerprint hashes the internal array addresses and entry counts.
  uint64_t klv_instance_id_at_load;
  uint64_t wmp_instance_fp_at_load;
  // Cache of wmp_move_gen_enumerate_nonplaythrough_subracks output
  // (purely rack-determined). Hit rate tracks rack-repeat rate in sims.
  SubrackEnumCacheEntry subrack_cache[MOVEGEN_SUBRACK_CACHE_SIZE];
  // Per-thread cached leave_values and best_leaves per full rack.
  // Populated from the KLV walk (gen_look_up_leaves) on first touch
  // for each rack; reused on subsequent movegen calls when the same rack
  // recurs, to amortize the KLV descent cost across the rollout.
  // Invalidated when the KLV pointer or its mutation_counter changes.
  KlvLeavesCacheEntry klv_leaves_cache[MOVEGEN_KLV_LEAVES_CACHE_SIZE];
  const Board *board;
  LetterDistribution ld;
  // Whether ld fits a BitRack: <= BIT_RACK_MAX_ALPHABET_SIZE machine letters
  // (4-bit letter index) and <= 15 of any one letter, blanks included (4-bit
  // per-letter count) -- see bit_rack_is_compatible_with_ld. The KLV-leaves
  // cache and the WMP both key on a BitRack, so both are disabled when this
  // is false. Set in gen_load_position.
  bool bit_rack_compatible;
  MoveList *move_list;
  AnchorHeap anchor_heap;
  Equity tile_scores[MACHINE_LETTER_MAX_VALUE];
  Equity full_rack_descending_tile_scores[WORD_ALIGNING_RACK_SIZE];
  Equity descending_tile_scores[WORD_ALIGNING_RACK_SIZE];
  Equity descending_tile_scores_copy[WORD_ALIGNING_RACK_SIZE];
  WMPMoveGen wmp_move_gen;
  uint64_t rack_cross_set;
  bool target_word_full_rack_existence[RACK_SIZE + 1];

  Equity best_leaves[RACK_SIZE + 1];

  MachineLetter playthrough_marked[BOARD_DIM];

  // MOVE_RECORD_BEST_SMALL only: see MoveGenArgs.best_small_canonical_ties.
  // After the hot fields above so their offsets stay stable.
  bool best_small_canonical_ties;
  // MOVE_RECORD_BEST_SMALL only: see MoveGenArgs.lane_shadow_cache. NULL when
  // the generation shadows every lane itself.
  LaneShadowCache *lane_shadow_cache;
  // WMP-only storage at the end keeps every existing hot field's offset.
  // Reset/touch it only for active WMP positions whose rack has a blank.
  WMPBlankWordCache blank_word_cache;
  // MOVE_SORT_EQUITY only: the non-score part of shadow's equity bound, by
  // tiles played, set once per generation (see gen_set_shadow_equities). The
  // nonplaythrough table, with the WMP's tighter best leaves, is set only
  // while the WMP is active and the bag is not empty.
  Equity shadow_equity_by_tiles_played[RACK_SIZE + 1];
  Equity shadow_nonplaythrough_equity_by_tiles_played[RACK_SIZE + 1];
  // With a lane_shadow_cache: the key of each lane this generation shadowed
  // (see shadow_lanes_small_cached), rows and then columns.
  uint64_t lane_shadow_keys[2 * BOARD_DIM];
  // The pre-endgame adjustment of a tile placement, by tiles played, set once
  // per generation from the player's table and the bag (see peg_adjust.h);
  // all 0 when the player has no table. Last, so that every field above keeps
  // its offset.
  Equity peg_adjust_by_tiles_played[RACK_SIZE + 1];
  // The pool shift table of a generation whose leave values are pool-shifted
  // (see pool_shift.h), set once per generation; NULL for any other, which
  // reads none of the pool shift fields below.
  const PoolShiftTable *pool_shift_table;
  // The value of the empty leave, set once per generation: its pool shift in
  // a pool-shifted generation, and 0 in any other.
  Equity empty_leave_value;
  // Raised whenever the subrack cache is invalidated: see
  // pool_shift_subrack_epochs.
  uint64_t subrack_cache_epoch;
  // The census supplies the shifts it has just gathered for the same rack
  // and pool. Other shifted generations prepare their own here.
  PoolShiftRack own_pool_shift;
  const PoolShiftRack *rack_shift;
  // By leave size, the largest shift of the rack's leaves of that size.
  Equity pool_shift_max_by_leave_size[RACK_SIZE + 1];
  // A pool-shifted generation stores its subrack cache entry with the entry's
  // valid flag off, since the leave values in it carry that generation's
  // shift and no other generation may read them, and writes
  // subrack_cache_epoch + 1 here. A pool-shifted generation takes such an
  // entry while the epoch is the same, and recomputes its leave values.
  uint64_t pool_shift_subrack_epochs[MOVEGEN_SUBRACK_CACHE_SIZE];
#ifdef MAGPIE_BIG
  // What the blanks of a WordSmog play can stand for.
  WordsmogBlankSets wordsmog_blank_sets;
  IfOnlyGen if_only;
#endif
} MoveGen;

// The If Only state that the shared code asks about (see IfOnlyGen). In the
// normal build the answers are constants, and the code that asks compiles to
// nothing.

// Whether the game of the generation has If Only's fake blanks and swaps.
static inline bool gen_is_if_only(const MoveGen *gen) {
#ifdef MAGPIE_BIG
  return gen->if_only.is_if_only;
#else
  (void)gen;
  return false;
#endif
}

static inline void gen_set_is_if_only(MoveGen *gen, const Game *game) {
#ifdef MAGPIE_BIG
  gen->if_only.is_if_only = game_is_if_only(game);
#else
  (void)gen;
  (void)game;
#endif
}

static inline bool gen_keeps_plays(const MoveGen *gen) {
#ifdef MAGPIE_BIG
  return gen->if_only.keeps_plays;
#else
  (void)gen;
  return false;
#endif
}

static inline bool gen_puts_off_pass(const MoveGen *gen) {
#ifdef MAGPIE_BIG
  return gen->if_only.puts_off_pass;
#else
  (void)gen;
  return false;
#endif
}

// The most tiles that a play can have: the rack's, which has a blank too many
// for the shadow of an If Only flip pass.
static inline int gen_get_most_tiles_to_play(const MoveGen *gen) {
  const int num_tiles = rack_get_total_letters(&gen->player_rack);
#ifdef MAGPIE_BIG
  return num_tiles - (gen->if_only.is_flip_pass ? 1 : 0);
#else
  return num_tiles;
#endif
}

// Gives a move that is being recorded the generation's swap and flip, if it has
// them, and has the notation of an If Only game's placement name its blanks.
static inline void gen_set_move_if_only(const MoveGen *gen, Move *move) {
#ifdef MAGPIE_BIG
  if (gen->if_only.is_if_only) {
    IfOnlyMove if_only = gen->if_only.move;
    if_only.names_blanks =
        move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE;
    move_set_if_only(move, if_only);
  }
#else
  (void)gen;
  (void)move;
#endif
}

// Cache getter functions

static inline MachineLetter gen_cache_get_letter(const MoveGen *gen, int col) {
  return square_get_letter(&gen->row_squares[col]);
}

static inline bool gen_cache_get_is_anchor(const MoveGen *gen, int col) {
  return square_get_anchor(&gen->row_squares[col]);
}

static inline int gen_cache_is_empty(const MoveGen *gen, int col) {
  return gen_cache_get_letter(gen, col) == ALPHABET_EMPTY_SQUARE_MARKER;
}

static inline bool gen_cache_get_is_cross_word(const MoveGen *gen, int col) {
  return square_get_is_cross_word(&gen->row_squares[col]);
}

static inline BonusSquare gen_cache_get_bonus_square(const MoveGen *gen,
                                                     int col) {
  return square_get_bonus_square(&gen->row_squares[col]);
}

static inline uint64_t gen_cache_get_cross_set(const MoveGen *gen, int col) {
  return square_get_cross_set(&gen->row_squares[col]);
}

static inline Equity gen_cache_get_cross_score(const MoveGen *gen, int col) {
  return square_get_cross_score(&gen->row_squares[col]);
}

static inline uint64_t gen_cache_get_left_extension_set(const MoveGen *gen,
                                                        int col) {
  return square_get_left_extension_set(&gen->row_squares[col]);
}

static inline uint64_t gen_cache_get_right_extension_set(const MoveGen *gen,
                                                         int col) {
  return square_get_right_extension_set(&gen->row_squares[col]);
}

// A move's pre-endgame adjustment. Only tile placements get one: an exchange
// leaves the bag as it is (see peg_adjust.h).
static inline Equity gen_get_peg_adjustment(const MoveGen *gen,
                                            const Move *move) {
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return 0;
  }
  return gen->peg_adjust_by_tiles_played[move_get_tiles_played(move)];
}

static inline Equity gen_get_static_equity(const MoveGen *gen,
                                           const Move *move) {
  return static_eval_get_move_equity_with_leave_value(
      &gen->ld, move, &gen->player_rack, &gen->opponent_rack,
      gen->opening_move_word_penalties, gen->opening_move_letter_penalties,
      pat_eval_context_get_active_classes(gen->pat_ctx), gen->pat_ctx,
      gen->board_number_of_tiles_played, gen->number_of_tiles_in_bag,
      leave_map_get_current_value(&gen->leave_map),
      gen_get_peg_adjustment(gen, move));
}

// Best-move recording computes the PAT term lazily: a candidate whose
// equity without it, plus an upper bound on the term, is already strictly
// below the best move's full equity cannot become the best move, so the
// per-move lane rescans run only while the candidate can still contend
// (see gen_pat_contender_equity). The stored equity of a skipped candidate
// is an overestimate used only in a comparison it strictly loses.
static inline bool gen_pat_is_active(const MoveGen *gen) {
  return gen->pat_ctx->weights != NULL;
}

// Static equity without the PAT term. Passes the mover's real active PAT
// classes, so this and gen_get_static_equity differ only by that term.
static inline Equity gen_get_static_equity_without_pat(const MoveGen *gen,
                                                       const Move *move) {
  return static_eval_get_move_equity_with_leave_value(
      &gen->ld, move, &gen->player_rack, &gen->opponent_rack,
      gen->opening_move_word_penalties, gen->opening_move_letter_penalties,
      pat_eval_context_get_active_classes(gen->pat_ctx), NULL,
      gen->board_number_of_tiles_played, gen->number_of_tiles_in_bag,
      leave_map_get_current_value(&gen->leave_map),
      gen_get_peg_adjustment(gen, move));
}

static inline const Move *gen_get_readonly_best_move(const MoveGen *gen) {
  return &gen->best_move_and_current_move[gen->best_move_index];
}

// The equity a best-move candidate is recorded with when PAT is active: its
// equity without the term plus the term, which is exact unless the
// candidate cannot reach the best move's equity. Then it is an overestimate
// that still strictly loses the compare (see pat_eval_move_penalty_capped).
static inline Equity gen_pat_contender_equity(const MoveGen *gen,
                                              const Move *move,
                                              const Rack *leave,
                                              Equity equity_without_pat) {
  const Equity best_equity = move_get_equity(gen_get_readonly_best_move(gen));
  Equity floor = EQUITY_MIN_VALUE;
  if (best_equity != EQUITY_INITIAL_VALUE) {
    // The smallest term with which the candidate still reaches the best.
    int64_t needed = (int64_t)best_equity - equity_without_pat;
    if (needed < EQUITY_MIN_VALUE) {
      needed = EQUITY_MIN_VALUE;
    } else if (needed > EQUITY_MAX_VALUE) {
      needed = EQUITY_MAX_VALUE;
    }
    floor = (Equity)needed;
  }
  if (gen->pat_terms == NULL) {
    return equity_without_pat +
           pat_eval_move_penalty_capped(gen->pat_ctx, move, leave, floor);
  }
  // The move's type is in the key: an exchange is recorded at row 0, column
  // 0, across (see record_exchange), and a play of the same tiles can start
  // there.
  uint64_t key =
      (gen->pat_term_key ^ ((uint64_t)move_get_row_start(move) |
                            ((uint64_t)move_get_col_start(move) << 8) |
                            ((uint64_t)move_get_dir(move) << 16) |
                            ((uint64_t)move_get_tiles_length(move) << 24) |
                            ((uint64_t)move_get_type(move) << 32))) *
      PAT_BOARD_CACHE_KEY_MULTIPLIER;
  const int tiles_length = move_get_tiles_length(move);
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    key = (key ^ move_get_tile(move, tile_idx)) * PAT_BOARD_CACHE_KEY_PRIME;
    key ^= key >> 31;
  }
  if (key == 0) {
    key = 1;
  }
  PATBoardCacheTerm *entry =
      &gen->pat_terms[key & (PAT_BOARD_CACHE_NUM_TERMS - 1)];
  if (entry->key == key) {
    return equity_without_pat + entry->term;
  }
  const Equity term =
      pat_eval_move_penalty_capped(gen->pat_ctx, move, leave, floor);
  // A term at or above the floor is exact; one below it is only a bound.
  if (term >= floor) {
    entry->key = key;
    entry->term = term;
  }
  return equity_without_pat + term;
}

// The PAT bound, utility correction included, for a WMP anchor's plays:
// the lane's bound on the defense term, and the largest correction a play
// of tiles_to_play tiles scoring at most highest_possible_score can get
// (see pat_eval_utility_bound_for_play). The position-wide correction bound
// assumes the highest-scoring play of any length, which almost no anchor
// can make. Zero when the term is off.
static inline Equity gen_wmp_anchor_pat_bound(const MoveGen *gen, int dir,
                                              int lane, const Anchor *anchor) {
  if (!gen_pat_is_active(gen)) {
    return 0;
  }
  return pat_eval_lane_defense_bound(gen->pat_ctx, dir, lane) +
         pat_eval_utility_bound_for_play(gen->pat_ctx, anchor->tiles_to_play,
                                         anchor->highest_possible_score);
}

static inline Move *gen_get_best_move(MoveGen *gen) {
  return &gen->best_move_and_current_move[gen->best_move_index];
}

static inline Move *gen_get_current_move(MoveGen *gen) {
  return &gen->best_move_and_current_move[gen->best_move_index ^ 1];
}

static inline void gen_switch_best_move_and_current_move(MoveGen *gen) {
  gen->best_move_index ^= 1;
}

static inline void set_play_for_record(Move *move, game_event_t move_type,
                                       int leftstrip, int rightstrip,
                                       Equity score, int start_row,
                                       int start_col, int tiles_played, int dir,
                                       MachineLetter strip[]) {
  move_set_all_except_equity(move, strip, leftstrip, rightstrip, score,
                             start_row, start_col, tiles_played, dir,
                             move_type);
  if (board_is_dir_vertical(dir)) {
    move_set_row_start(move, start_col);
    move_set_col_start(move, start_row);
  }
}

static inline Equity get_move_equity_for_sort_type(const MoveGen *gen,
                                                   const Move *move,
                                                   Equity score) {
  switch (gen->move_sort_type) {
  case MOVE_SORT_EQUITY:
    return gen_get_static_equity(gen, move);
  case MOVE_SORT_SCORE:
    return score;
  default:
    // TODO(olaugh): make move_sort_type an enum and remove default case
    log_fatal("unhandled move sort type: %d", gen->move_sort_type);
  }
#if defined(__has_builtin) && __has_builtin(__builtin_unreachable)
  __builtin_unreachable();
#else
  return score;
#endif
}

static inline void set_small_play_for_record(SmallMove *move,
                                             game_event_t move_type,
                                             int leftstrip, int rightstrip,
                                             Equity score, int start_row,
                                             int start_col, int tiles_played,
                                             int dir, MachineLetter strip[]) {

  small_move_set_all(move, strip, leftstrip, rightstrip, score, start_row,
                     start_col, tiles_played, board_is_dir_vertical(dir),
                     move_type);
}

static inline Equity gen_get_cutoff_equity_or_score(const MoveGen *gen) {
  return gen->cutoff_equity_or_score;
}

// The cutoff never falls between resets: the WMP subrack mask in wordmap_gen
// drops a subrack whose leave bound is below the cutoff when it builds the
// mask, and relies on the cutoff still being at least that high when the walk
// reaches the subrack.
static inline void gen_update_cutoff_equity_or_score(MoveGen *gen) {
  const Equity previous_cutoff = gen->cutoff_equity_or_score;
  switch (gen->move_record_type) {
  case MOVE_RECORD_ALL:
  case MOVE_RECORD_ALL_SMALL:
  case MOVE_RECORD_TILES_PLAYED:
    log_fatal("gen_get_cutoff_equity_or_score called with "
              "MOVE_RECORD_ALL or "
              "MOVE_RECORD_ALL_SMALL");
#if defined(__has_builtin) && __has_builtin(__builtin_unreachable)
    __builtin_unreachable();
#else
    return;
#endif
  case MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST:
    gen->cutoff_equity_or_score =
        gen->best_move_equity_or_score - gen->eq_margin_movegen;
    break;
  case MOVE_RECORD_BEST:;
    const Move *move = gen_get_readonly_best_move(gen);
    gen->cutoff_equity_or_score = (gen->move_sort_type == MOVE_SORT_EQUITY)
                                      ? move_get_equity(move)
                                      : move_get_score(move);
    break;
  case MOVE_RECORD_BEST_SMALL:
  case MOVE_RECORD_BEST_SMALL_FACE:
    // No Move object; best_move_equity_or_score is already the best score.
    gen->cutoff_equity_or_score = gen->best_move_equity_or_score;
    break;
  }
  assert(gen->cutoff_equity_or_score >= previous_cutoff);
  // previous_cutoff is read only by the assert above (compiled out in
  // release).
  (void)previous_cutoff;
}

// MOVE_RECORD_ALL: inserts the spare move. A full list keeps a play only when
// compare_moves ranks it above the list's worst (the heap's root), which a
// play worth less than the worst never is, so from then on the worst's
// equity is the cutoff; it only rises. A list with room for every play never
// fills, and keeps no cutoff.
static inline void gen_insert_spare_move_all(MoveGen *gen,
                                             Equity move_equity_or_score) {
  move_list_insert_spare_move(gen->move_list, move_equity_or_score);
  if (move_list_get_count(gen->move_list) ==
      move_list_get_capacity(gen->move_list)) {
    gen->cutoff_equity_or_score = move_list_peek_equity(gen->move_list);
  }
}

static inline void
gen_insert_spare_move_within_x_equity_of_best(MoveGen *gen,
                                              Equity move_equity_or_score) {
  if (gen->best_move_equity_or_score == EQUITY_INITIAL_VALUE) {
    gen->best_move_equity_or_score = move_equity_or_score;
    gen_update_cutoff_equity_or_score(gen);
    move_list_insert_spare_move(gen->move_list, move_equity_or_score);
    return;
  }
  Equity cutoff_equity_or_score = gen_get_cutoff_equity_or_score(gen);
  if (move_equity_or_score < cutoff_equity_or_score) {
    return;
  }
  move_list_insert_spare_move(gen->move_list, move_equity_or_score);
  if (move_equity_or_score > gen->best_move_equity_or_score) {
    // The current move is better than the best move, so update the best move to
    // the current move
    gen->best_move_equity_or_score = move_equity_or_score;
    // Update the cutoff now that the best possible equity or score has improved
    gen_update_cutoff_equity_or_score(gen);
    cutoff_equity_or_score = gen_get_cutoff_equity_or_score(gen);
    while (move_list_get_count(gen->move_list) > 0 &&
           move_list_peek_equity(gen->move_list) < cutoff_equity_or_score) {
      move_list_pop_move(gen->move_list);
    }
  }
}

// Records a play for MOVE_RECORD_BEST_SMALL_FACE: as MOVE_RECORD_BEST_SMALL
// does in update_best_move_or_insert_into_movelist, with the play's ranking
// value also counting the face value of the tiles it places. Kept out of
// line so that the other record types' recording is compiled as it is without
// it. Not inline, which GCC refuses with noinline; unused, since not every file
// that includes this header records plays.
static __attribute__((noinline, unused)) void
record_best_small_face_play(MoveGen *gen, int leftstrip, int rightstrip,
                            game_event_t move_type, Equity score, int start_row,
                            int start_col, int tiles_played, int dir,
                            MachineLetter strip[]) {
  SmallMove *spare_play = small_move_list_get_spare_move(gen->move_list);
  set_small_play_for_record(spare_play, move_type, leftstrip, rightstrip, score,
                            start_row, start_col, tiles_played, dir, strip);
  Equity placed_face_value = 0;
  for (int strip_idx = leftstrip; strip_idx <= rightstrip; strip_idx++) {
    const MachineLetter placed = strip[strip_idx];
    if (placed != PLAYED_THROUGH_MARKER && !get_is_blanked(placed)) {
      placed_face_value += ld_get_score(&gen->ld, placed);
    }
  }
  Equity ranking_value =
      score + gen->best_small_face_weight * placed_face_value;
  if (tiles_played == gen->best_small_out_rack_size) {
    ranking_value += gen->best_small_out_bonus;
  }
  if (ranking_value > gen->best_move_equity_or_score ||
      (ranking_value == gen->best_move_equity_or_score &&
       gen->best_small_canonical_ties &&
       spare_play->tiny_move > gen->move_list->small_moves[0]->tiny_move)) {
    gen->best_move_equity_or_score = ranking_value;
    SmallMove *previous_best = gen->move_list->small_moves[0];
    gen->move_list->small_moves[0] = gen->move_list->spare_small_move;
    gen->move_list->spare_small_move = previous_best;
    gen->move_list->count = 1;
    gen_update_cutoff_equity_or_score(gen);
  }
  if (gen->stop_on_threshold && ranking_value > gen->target_equity_cutoff) {
    gen->threshold_exceeded = true;
  }
}

static inline void update_best_move_or_insert_into_movelist(
    MoveGen *gen, int leftstrip, int rightstrip, game_event_t move_type,
    Equity score, int start_row, int start_col, int tiles_played, int dir,
    MachineLetter strip[]) {
  bool need_to_update_best_move_equity_or_score = false;
  Equity move_equity_or_score = 0;
  switch (gen->move_record_type) {
  case MOVE_RECORD_ALL:
  case MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST:;
    Move *move = move_list_get_spare_move(gen->move_list);
    set_play_for_record(move, move_type, leftstrip, rightstrip, score,
                        start_row, start_col, tiles_played, dir, strip);
    gen_set_move_if_only(gen, move);
    move_equity_or_score = get_move_equity_for_sort_type(gen, move, score);
    if (gen->move_record_type == MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST) {
      // This updates the cutoff move internally so no update will be pending
      // afterward.
      gen_insert_spare_move_within_x_equity_of_best(gen, move_equity_or_score);
    } else {
      gen_insert_spare_move_all(gen, move_equity_or_score);
    }
    break;
  case MOVE_RECORD_BEST:;
    Move *current_move = gen_get_current_move(gen);
    set_play_for_record(current_move, move_type, leftstrip, rightstrip, score,
                        start_row, start_col, tiles_played, dir, strip);
    gen_set_move_if_only(gen, current_move);
    if (gen->move_sort_type == MOVE_SORT_EQUITY && gen_pat_is_active(gen) &&
        !gen->stop_on_threshold) {
      const Equity equity_without_pat =
          gen_get_static_equity_without_pat(gen, current_move);
      move_equity_or_score = gen_pat_contender_equity(
          gen, current_move, &gen->player_rack, equity_without_pat);
    } else {
      move_equity_or_score =
          get_move_equity_for_sort_type(gen, current_move, score);
    }
    move_set_equity(current_move, move_equity_or_score);
    // A best move carried in from an earlier generation (see
    // gen_seed_carried_best_move) is found again; only a better move
    // replaces it.
    if (compare_moves(current_move, gen_get_readonly_best_move(gen), true) ==
        1) {
      need_to_update_best_move_equity_or_score = true;
      gen_switch_best_move_and_current_move(gen);
    }
    break;
  case MOVE_RECORD_ALL_SMALL:;
    SmallMove *small_move = small_move_list_get_spare_move(gen->move_list);
    set_small_play_for_record(small_move, move_type, leftstrip, rightstrip,
                              score, start_row, start_col, tiles_played, dir,
                              strip);
    // small_move doesn't use equity.
    move_list_insert_spare_small_move(gen->move_list);
    break;
  case MOVE_RECORD_TILES_PLAYED:
    // Only record which tile types from the rack appear in valid moves.
    for (int i = leftstrip; i <= rightstrip; i++) {
      MachineLetter tile = strip[i];
      if (tile == PLAYED_THROUGH_MARKER) {
        continue;
      }
      uint8_t ml_val = get_is_blanked(tile) ? 0 : tile;
      // NOLINTNEXTLINE(clang-analyzer-core.BitwiseShift)
      gen->tiles_played_bv |= ((uint64_t)1 << ml_val);
    }
    // Early exit when all rack tile types have been seen
    if ((gen->tiles_played_bv & gen->target_tiles_bv) == gen->target_tiles_bv) {
      gen->threshold_exceeded = true;
    }
    break;
  case MOVE_RECORD_BEST_SMALL:;
    SmallMove *best_sm = small_move_list_get_spare_move(gen->move_list);
    set_small_play_for_record(best_sm, move_type, leftstrip, rightstrip, score,
                              start_row, start_col, tiles_played, dir, strip);
    move_equity_or_score = score;
    if (tiles_played == gen->best_small_out_rack_size) {
      move_equity_or_score += gen->best_small_out_bonus;
    }
    // With canonical ties, equal values go to the larger tiny_move, so the
    // winner does not depend on the order in which anchors are searched. A tie
    // leaves the cutoff unchanged, and the shadow pruning is strict (bound <
    // cutoff), so an equal-valued rival is never pruned. Otherwise the first
    // play found keeps the tie.
    if (move_equity_or_score > gen->best_move_equity_or_score ||
        (move_equity_or_score == gen->best_move_equity_or_score &&
         gen->best_small_canonical_ties &&
         best_sm->tiny_move > gen->move_list->small_moves[0]->tiny_move)) {
      need_to_update_best_move_equity_or_score = true;
      gen->best_move_equity_or_score = move_equity_or_score;
      // Swap spare_small_move into small_moves[0].
      SmallMove *swap = gen->move_list->small_moves[0];
      gen->move_list->small_moves[0] = gen->move_list->spare_small_move;
      gen->move_list->spare_small_move = swap;
      gen->move_list->count = 1;
    }
    break;
  case MOVE_RECORD_BEST_SMALL_FACE:
    record_best_small_face_play(gen, leftstrip, rightstrip, move_type, score,
                                start_row, start_col, tiles_played, dir, strip);
    return;
  }

  if (need_to_update_best_move_equity_or_score) {
    gen_update_cutoff_equity_or_score(gen);
  }

  if (gen->stop_on_threshold &&
      move_equity_or_score > gen->target_equity_cutoff) {
    gen->threshold_exceeded = true;
  }
}

#ifdef MAGPIE_BIG
// Records the plays that the word graph's search has on gen->strip in a flip
// pass. Defined in movegen_if_only.c.
void if_only_record_graph_play(MoveGen *gen, int leftstrip, int rightstrip,
                               Equity score);
#endif

static inline void record_tile_placement_move(MoveGen *gen, int leftstrip,
                                              int rightstrip,
                                              int main_word_score,
                                              int word_multiplier,
                                              Equity cross_score) {
  const int start_row = gen->current_row_index;
  const int start_col = leftstrip;
  const int tiles_played = gen->tiles_played;

  Equity bingo_bonus = 0;
  if (tiles_played == RACK_SIZE) {
    bingo_bonus = gen->bingo_bonus;
  }

  const Equity score =
      main_word_score * word_multiplier + cross_score + bingo_bonus;

#ifdef MAGPIE_BIG
  if (gen->if_only.is_flip_pass) {
    if_only_record_graph_play(gen, leftstrip, rightstrip, score);
    return;
  }
#endif

  update_best_move_or_insert_into_movelist(
      gen, leftstrip, rightstrip, GAME_EVENT_TILE_PLACEMENT_MOVE, score,
      start_row, start_col, tiles_played, gen->dir, gen->strip);
}

static inline bool better_play_has_been_found(const MoveGen *gen,
                                              Equity highest_possible_value) {
  switch (gen->move_record_type) {
  case MOVE_RECORD_ALL_SMALL:
  case MOVE_RECORD_TILES_PLAYED:
    return false;
    break;
  case MOVE_RECORD_ALL:
    // The cutoff stays EQUITY_INITIAL_VALUE until the list is full (see
    // gen_insert_spare_move_all).
    break;
  case MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST:
    if (gen->best_move_equity_or_score == EQUITY_INITIAL_VALUE) {
      return false;
    }
    break;
  case MOVE_RECORD_BEST_SMALL:
  case MOVE_RECORD_BEST_SMALL_FACE:
  case MOVE_RECORD_BEST:
    break;
  }
  Equity cutoff = gen_get_cutoff_equity_or_score(gen);
  if (cutoff == EQUITY_MAX_VALUE) {
    return false;
  }
  return highest_possible_value < cutoff;
}

// Index of the lowest set bit of a nonzero bitset, following
// get_single_bit_index's guarded-intrinsic pattern. Undefined for zero, so
// callers loop on `bitset != 0`.
static inline int lowest_set_bit_index(uint32_t bitset) {
#if defined(__has_builtin) && __has_builtin(__builtin_ctz)
  return __builtin_ctz(bitset);
#else
  int index = 0;
  while ((bitset & 1U) == 0) {
    bitset >>= 1U;
    index++;
  }
  return index;
#endif
}

// lowest_set_bit_index for a 64-bit bitset.
static inline int lowest_set_bit_index_64(uint64_t bitset) {
#if defined(__has_builtin) && __has_builtin(__builtin_ctzll)
  return __builtin_ctzll(bitset);
#else
  int index = 0;
  while ((bitset & 1U) == 0) {
    bitset >>= 1U;
    index++;
  }
  return index;
#endif
}

// Index of the highest set bit of a nonzero bitset, following
// lowest_set_bit_index's guarded-intrinsic pattern.
static inline int highest_set_bit_index(uint32_t bitset) {
#if defined(__has_builtin) && __has_builtin(__builtin_clz)
  return 31 - __builtin_clz(bitset);
#else
  int index = 31;
  while ((bitset & ((uint32_t)1 << index)) == 0) {
    index--;
  }
  return index;
#endif
}

static inline int lane_bit_count(uint32_t squares) {
#if defined(__has_builtin) && __has_builtin(__builtin_popcount)
  return __builtin_popcount(squares);
#else
  int count = 0;
  while (squares != 0) {
    squares &= squares - 1;
    count++;
  }
  return count;
#endif
}

// Does any play from this anchor have enough rack tiles to reach a hit?
// Only the nearest hit on each side matters. Every farther hit needs at
// least the same empty squares and must cross the same blocked squares.
// Include both endpoints when counting the rack tiles needed.
static inline bool anchor_reaches_hit(uint32_t empty, uint32_t blocked,
                                      uint32_t hit, uint32_t anchor_bit,
                                      int limit, int rack_tiles) {
  if ((anchor_bit & blocked) != 0) {
    return false;
  }
  if ((anchor_bit & hit) != 0) {
    return true;
  }
  const uint32_t left_of_anchor = anchor_bit - 1;
  const uint32_t right_hits = hit & ~left_of_anchor;
  if (right_hits != 0) {
    // All bits up through the lowest set bit, starting at the anchor.
    const uint32_t span = (right_hits ^ (right_hits - 1)) & ~left_of_anchor;
    if ((span & blocked) == 0 && lane_bit_count(span & empty) <= rack_tiles) {
      return true;
    }
  }
  const uint32_t left_hits = hit & left_of_anchor;
  if (left_hits != 0) {
    const int nearest = highest_set_bit_index(left_hits);
    const uint32_t span = (anchor_bit << 1) - (UINT32_C(1) << nearest);
    return nearest > limit && (span & blocked) == 0 &&
           lane_bit_count(span & empty) <= rack_tiles;
  }
  return false;
}

static inline bool play_is_nonempty_and_nonduplicate(int tiles_played,
                                                     bool is_unique) {
  return (tiles_played > 1) || ((tiles_played == 1) && is_unique);
}

// With the bag empty, a WMP play is priced by the tiles it leaves and not by a
// leave value: sets gen->leave to the rack without the anchor's subrack at
// subrack_idx, and the leave value to 0.
static inline __attribute__((always_inline)) void
gen_set_empty_bag_leave(MoveGen *gen, const Anchor *anchor, int subrack_idx) {
  WMPMoveGen *wgen = &gen->wmp_move_gen;
  wgen->leave_value = 0;
  for (int ml = 0; ml < ld_get_size(&gen->ld); ml++) {
    const int leave_num_ml =
        rack_get_letter(&gen->player_rack, ml) -
        bit_rack_get_letter(
            wmp_move_gen_get_nonplaythrough_subrack(wgen, subrack_idx), ml);
    rack_set_letter(&gen->leave, ml, leave_num_ml);
  }
  rack_set_total_letters(&gen->leave,
                         rack_get_total_letters(&gen->player_rack) -
                             anchor->tiles_to_play);
}

// The bits of the columns from leftmost to rightmost.
static inline uint32_t wordmap_gen_col_range(int leftmost_col,
                                             int rightmost_col) {
  return (((uint32_t)2 << rightmost_col) - 1U) &
         ~(((uint32_t)1 << leftmost_col) - 1U);
}

// For each letter, the board columns of this anchor's words where the letter
// may go: the column of a tile it matches, or an empty square whose cross set
// holds it. Bit col of letter_cols[ml] is set when ml fits at col.
//
// Most squares away from the tiles allow every letter, so the columns that do
// are found first and given to every letter at once; only the restricted
// columns are walked letter by letter.
static inline void wordmap_gen_load_letter_cols(
    const MoveGen *gen, int leftmost_start_col, int rightmost_start_col,
    int word_length, uint32_t playthrough_positions, uint32_t *letter_cols) {
  const int last_col = rightmost_start_col + word_length - 1;
  assert(last_col < BOARD_DIM);
  const uint64_t letter_universe =
      (((uint64_t)1 << ld_get_size(&gen->ld)) - 1) & ~(uint64_t)1;
  uint64_t col_letters[BOARD_DIM];
  uint32_t open_cols = 0;
  for (int col = leftmost_start_col; col <= last_col; col++) {
    const uint64_t board_letter_mask = (uint64_t)1
                                       << (get_unblanked_machine_letter(
                                               gen_cache_get_letter(gen, col)) &
                                           (MachineLetter)63);
    const uint64_t letters = (((playthrough_positions >> col) & 1U) != 0
                                  ? board_letter_mask
                                  : gen_cache_get_cross_set(gen, col)) &
                             letter_universe;
    col_letters[col] = letters;
    open_cols |= (uint32_t)(letters == letter_universe) << col;
  }
  uint32_t restricted_cols =
      wordmap_gen_col_range(leftmost_start_col, last_col) & ~open_cols;
  for (int ml = 0; ml < BIT_RACK_MAX_ALPHABET_SIZE; ml++) {
    letter_cols[ml] = open_cols;
  }
  while (restricted_cols != 0) {
    const int col = lowest_set_bit_index(restricted_cols);
    restricted_cols &= restricted_cols - 1;
    uint64_t letters = col_letters[col];
    while (letters != 0) {
      letter_cols[wmp_move_gen_get_lowest_set_bit(letters)] |= 1U << col;
      letters &= letters - 1;
    }
  }
}

// The start columns, out of those in start_cols, where the word fits the
// board: its letters match the tiles it plays through and are in the cross
// sets of the squares it fills. Bit start_col of the result is set when it
// fits there.
//
// Every start column is tested at once and every letter is tested, with no
// branch on the board. Most words fit nowhere, and loops over the start
// columns and letters that left at the first letter that did not fit
// mispredicted their exits for nearly every word; the one branch on this
// result is almost always not taken.
static inline __attribute__((always_inline)) uint32_t wordmap_gen_word_fit_cols(
    const uint32_t *letter_cols, const MachineLetter *word, int word_length,
    uint32_t start_cols) {
  for (int letter_idx = 0; letter_idx < word_length; letter_idx++) {
    start_cols &= letter_cols[word[letter_idx]] >> letter_idx;
  }
  return start_cols;
}

// Writes a word that fits at start_col into playthrough_marked, with the
// marker in place of each tile played through.
static inline void wordmap_gen_mark_word(MoveGen *gen,
                                         const MachineLetter *word,
                                         int word_length, int start_col,
                                         uint32_t playthrough_positions) {
  for (int letter_idx = 0; letter_idx < word_length; letter_idx++) {
    const bool is_playthrough =
        ((playthrough_positions >> (start_col + letter_idx)) & 1U) != 0;
    gen->playthrough_marked[letter_idx] =
        is_playthrough ? PLAYED_THROUGH_MARKER : word[letter_idx];
  }
}

// The score of the word in playthrough_marked played at start_col.
static inline __attribute__((always_inline)) Equity
wmp_play_score(const MoveGen *gen, int start_col) {
  const WMPMoveGen *wgen = &gen->wmp_move_gen;
  const Equity bingo_bonus =
      gen->max_tiles_to_play == RACK_SIZE ? gen->bingo_bonus : 0;
  Equity played_score_total = 0;
  Equity playthrough_score_total = 0;
  // from already played letters hooked
  Equity hooked_cross_total = 0;
  // from newly played tiles counting both ways due to crossing
  Equity played_cross_total = 0;
  int word_multiplier = 1;
  for (int letter_idx = 0; letter_idx < wgen->word_length; letter_idx++) {
    const int board_col = letter_idx + start_col;
    MachineLetter ml = gen->playthrough_marked[letter_idx];
    if (ml != PLAYED_THROUGH_MARKER) {
      const Equity tile_score = gen->tile_scores[ml];
      const BonusSquare bonus_square =
          gen_cache_get_bonus_square(gen, board_col);
      const int this_word_multiplier =
          bonus_square_get_word_multiplier(bonus_square);
      const Equity hooked_cross_score =
          gen_cache_get_cross_score(gen, board_col) * this_word_multiplier;
      hooked_cross_total += hooked_cross_score;
      const int is_cross_word =
          gen_cache_get_is_cross_word(gen, board_col) ? 1 : 0;
      const int letter_multiplier =
          bonus_square_get_letter_multiplier(bonus_square);
      played_cross_total +=
          is_cross_word * tile_score * this_word_multiplier * letter_multiplier;
      played_score_total += tile_score * letter_multiplier;
      word_multiplier *= this_word_multiplier;
    } else {
      ml = gen_cache_get_letter(gen, board_col);
      playthrough_score_total += gen->tile_scores[ml];
    }
  }
  return (played_score_total + playthrough_score_total) * word_multiplier +
         hooked_cross_total + played_cross_total + bingo_bonus;
}

// Records the WMP play of the tiles in gen->playthrough_marked at start_col of
// the current lane, whose leave value is leave_value. Defined in move_gen.c, as
// the functions below are.
void record_wmp_play(MoveGen *gen, int start_col, Equity leave_value);
#ifdef MAGPIE_BIG
// Does so for a play whose score is known.
void record_wmp_play_with_score(MoveGen *gen, int start_col, Equity score,
                                Equity leave_value);
#endif

// Finds the anchors and heaps them by the bounds on their plays.
void gen_shadow(MoveGen *gen);

// The word graph's searches of an anchor's plays, from the anchor's square, in
// the words' own order and in any order of their letters.
void recursive_gen(MoveGen *gen, int col, uint32_t node_index, int leftstrip,
                   int rightstrip, bool unique_play, int main_word_score,
                   int word_multiplier, Equity cross_score);
void recursive_gen_alpha(MoveGen *gen, int col, int leftstrip, int rightstrip,
                         bool unique_play, Equity main_word_score,
                         int word_multiplier, Equity cross_score);

#endif
