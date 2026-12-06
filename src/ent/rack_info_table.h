#ifndef RACK_INFO_TABLE_H
#define RACK_INFO_TABLE_H

#include "../compat/cfile.h"
#include "../compat/cmap.h"
#include "../compat/endian_conv.h"
#include "../def/bit_rack_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bit_rack.h"
#include "../ent/equity.h"
#include "../util/fileproxy.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "data_filepaths.h"
#include "opening_move.h"
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// A RackInfoTable maps full-rack BitRacks to per-rack data computed ahead of
// time. The table is keyed by BitRack (the multiset of tiles forming a full
// rack) and uses the same bucket-chaining hash table layout as the WordMap.
//
// Each entry stores leave values for every 2^RACK_SIZE subset of the rack,
// indexed by the LeaveMap bitmask (empty at index 0, full rack at index
// (1 << RACK_SIZE) - 1).
//
// Each entry also stores a fixed-size array `playthrough_union[leave_size]`
// indexed by leave_size in [0, RACK_SIZE]. Each uint32 is a union bitmask:
//
//   playthrough_union[leave_size] = bitmask of letters L such that there
//       exists some canonical (RACK_SIZE - leave_size)-tile subrack S of
//       the full rack for which (S + {L}) anagrams to a valid word of
//       length (RACK_SIZE - leave_size + 1).
//
// This is the OR-reduction of per-canonical-subrack "can a word of this
// length exist with one additional letter" checks. Shadow consumes it with
// a count of tiles_played, which maps to leave_size = RACK_SIZE -
// tiles_played, without needing to know which specific subrack is being
// played.
//
// The coverage interval [playthrough_min_played_size, RACK_SIZE] controls
// which leave_sizes are populated by the build. Uncovered entries stay at
// 0; consumers must check rack_info_table_has_playthrough_coverage() before
// trusting a zero result.
//
// Each entry also stores `nonplaythrough_has_word_of_length` (a uint8 bitmask
// indexed by word_length in [0, RACK_SIZE]) and
// `nonplaythrough_best_leave_values[leave_size]` (one Equity per leave_size
// in [0, RACK_SIZE]). These cache the result of the per-movegen warmup
// wmp_move_gen_check_nonplaythrough_existence used to precompute (a) which
// word lengths have SOME canonical size-k subrack of the rack that already
// forms a valid k-letter word and (b) the best KLV leave value among those
// subracks, so shadow can early-exit nonplaythrough anchors without running
// that warmup loop over all C(RACK_SIZE, k) canonical subracks per rack per
// movegen call.
//
// Together these are a superset of Other Claude's proposed "best leave per
// subset-size" field (#4 from his list) restricted to leaves reachable via
// an actual no-playthrough word -- which is exactly the quantity shadow
// compares against `gen->best_leaves` for nonplaythrough equity math.
//
// Finally each entry also stores two multi-playthrough bitvecs, one for
// each tiles_played value in {6, 7}, indexed by word length and bit-
// per-letter:
//
//   multi_pt_tp{6,7}_bitvec[length_idx]
//
// The bitvec for tp=N covers word lengths [N+1, BOARD_DIM]. Bit L of slot
// k is set iff there exists some word of length (N+1+k) whose multiset
// equals (some N-tile subrack of this rack) + {L} + (word_length - N - 1)
// other letters.
//
// Shadow uses these to prune multi-playthrough anchors before the existing
// wmp hash-walk fallback (or, for the tp=6 case that previously had no
// check at all, as the only word-existence check). Loading the single
// uint32 for the target word length and testing each playthrough letter's
// bit is much cheaper than the wmp_get_word_entry-based fallback.
//
// The tp=7 bitvec is consumed in the full-rack bingo case (tiles_played
// == RACK_SIZE) as a pre-filter ahead of the existing wmp walk. The tp=6
// bitvec is consumed in the partial-rack multi-playthrough case
// (tiles_played == RACK_SIZE - 1) which had no shadow-time check at all
// before this. tp=5 was measured and dropped: its prune rate (4.7%) is
// roughly a fifth of tp=6's (23.4%) and didn't cover its file-size cost.
//
// Both bitvecs are only populated for racks with zero blanks; blank
// racks leave them at 0 and the consumer skips the check for them,
// falling through to whatever the prior path was.
//
// Indexing the array by word length (rather than by letter) keeps the
// inner check loop O(num_playthrough_tiles) of register-only
// `(length_bitvec >> ml) & 1` tests after a single uint32 load.

enum {
  RACK_INFO_TABLE_LEAVES_PER_ENTRY = (1 << RACK_SIZE),
  RACK_INFO_TABLE_LEAVES_PACKED_BYTES = (RACK_INFO_TABLE_LEAVES_PER_ENTRY * 3),
  RACK_INFO_TABLE_LEAVE_SIGN_BIT = (1 << 23),
  RACK_INFO_TABLE_LEAVE_MIN = -(1 << 23),
  RACK_INFO_TABLE_LEAVE_MAX = (1 << 23) - 1,
  RACK_INFO_TABLE_UNIONS_PER_ENTRY = (RACK_SIZE + 1),
  RACK_INFO_TABLE_NONPLAYTHROUGH_BEST_LEAVES_PER_ENTRY = (RACK_SIZE + 1),
  RACK_INFO_TABLE_BEST_LEAVES_PER_ENTRY = (RACK_SIZE + 1),
  RACK_INFO_TABLE_BITRACK_BYTES = BIT_RACK_EXPECTED_SIZE_BYTES,
  // Multi-playthrough bitvec ranges. For tp=N, the bitvec covers word
  // lengths [N + 1, BOARD_DIM] (slot 0 = single-pt, slot 1+ = multi-pt).
  // Slot 0 is technically redundant with playthrough_union for the
  // num_pt=1 case but we keep it for layout uniformity.
  RIT_MULTI_PT_TP7_MIN_WORD_LENGTH = RACK_SIZE + 1,
  RIT_MULTI_PT_TP7_NUM_WORD_LENGTHS = 8,
  RIT_MULTI_PT_TP7_MAX_WORD_LENGTH =
      RIT_MULTI_PT_TP7_MIN_WORD_LENGTH + RIT_MULTI_PT_TP7_NUM_WORD_LENGTHS - 1,
  RIT_MULTI_PT_TP6_MIN_WORD_LENGTH = (RACK_SIZE - 1) + 1,
  RIT_MULTI_PT_TP6_NUM_WORD_LENGTHS = 9,
  RIT_MULTI_PT_TP6_MAX_WORD_LENGTH =
      RIT_MULTI_PT_TP6_MIN_WORD_LENGTH + RIT_MULTI_PT_TP6_NUM_WORD_LENGTHS - 1,
  // Bump RIT_VERSION whenever the on-disk layout changes incompatibly.
  RIT_VERSION = 13,
  RIT_EARLIEST_SUPPORTED_VERSION = 11,
  // From this version a table ends with what it was built from (kwg_hash,
  // klv_hash). The table before it is laid out as in version 12, and a
  // loader that predates the trailer reads the table and ignores it.
  RIT_FIRST_VERSION_WITH_INPUTS = 13,
  RIT_MAX_INLINE_BINGO_WORDS = 1,
  // The optional openings section after the inputs trailer (see "Openings
  // section" below): "ROPN" as little-endian bytes, its own version, and the
  // fixed size of its label.
  RIT_OPENINGS_MAGIC = 0x4E504F52,
  RIT_OPENINGS_VERSION = 1,
  RIT_OPENINGS_LABEL_BYTES = 64,
  // magic, version, num_entries, record_bytes, kwg_hash (2), layout_hash (2),
  // source_hash (2), bingo_bonus, game_variant, rack_size, label_bytes.
  RIT_OPENINGS_HEADER_UINT32S = 15,
  RIT_OPENINGS_HEADER_BYTES =
      RIT_OPENINGS_HEADER_UINT32S * 4 + RIT_OPENINGS_LABEL_BYTES,
};

// What an openings section was built for and from. The plays are words of
// the lexicon whose word graph hashes to kwg_hash, simmed on a board whose
// layout hashes to layout_hash (opening_move_board_layout_hash) with this
// bingo bonus and game variant: a game that differs in any of them must not
// use them. source_hash identifies the openings file they came from, so
// attaching the same file again changes nothing.
typedef struct RitOpeningsInfo {
  uint64_t kwg_hash;
  uint64_t layout_hash;
  uint64_t source_hash;
  Equity bingo_bonus;
  uint32_t game_variant;
  // NUL-terminated, for display ("CSW24 pooled-blended-utility <job>").
  char label[RIT_OPENINGS_LABEL_BYTES];
} RitOpeningsInfo;

typedef struct RackInfoTableEntry {
  // Leave values packed as 24-bit signed little-endian integers.
  // Unpacked to 32-bit Equity in a batch at load time.
  uint8_t leaves_packed[RACK_INFO_TABLE_LEAVES_PACKED_BYTES];
  uint32_t playthrough_union[RACK_INFO_TABLE_UNIONS_PER_ENTRY];
  Equity nonplaythrough_best_leave_values
      [RACK_INFO_TABLE_NONPLAYTHROUGH_BEST_LEAVES_PER_ENTRY];
  // Per-leave-size maximum leave value across all canonical subsets.
  // best_leaves[leave_size] = max over all C(RACK_SIZE, leave_size)
  // canonical subsets of the leave value for that subset. Used to skip
  // the 2^RACK_SIZE exchange enumeration walk when only best_leaves
  // bounds are needed (no exchange recording).
  Equity best_leaves[RACK_INFO_TABLE_BEST_LEAVES_PER_ENTRY];
  uint32_t multi_pt_tp7_bitvec[RIT_MULTI_PT_TP7_NUM_WORD_LENGTHS];
  uint32_t multi_pt_tp6_bitvec[RIT_MULTI_PT_TP6_NUM_WORD_LENGTHS];
  uint8_t nonplaythrough_has_word_of_length_bitmask;
  // Inline bingo words (nonplaythrough only). Up to RIT_MAX_INLINE_BINGO_WORDS
  // words of RACK_SIZE letters stored directly. num_bingo_words = 0 means no
  // inline bingos (>RIT_MAX_INLINE_BINGO_WORDS anagrams — fall back to WMP).
  uint8_t num_bingo_words;
  MachineLetter bingo_words[RIT_MAX_INLINE_BINGO_WORDS][RACK_SIZE];
  // Best exchange move across all leave sizes, tiebroken by compare_moves.
  MachineLetter best_exchange_strip[RACK_SIZE];
  uint8_t best_exchange_tiles_exchanged;
  uint8_t pad[3];
  uint8_t bit_rack_bytes[RACK_INFO_TABLE_BITRACK_BYTES];
} RackInfoTableEntry;

typedef struct RackInfoTable {
  char *name;
  uint8_t version;
  uint8_t rack_size;
  // Coverage lower bound for playthrough_union. Played sizes in
  // [playthrough_min_played_size, RACK_SIZE] have their corresponding
  // playthrough_union[leave_size] slot populated; other slots stay at 0.
  // Setting min > RACK_SIZE means "no coverage at all".
  uint8_t playthrough_min_played_size;
  uint32_t num_buckets;
  uint32_t num_entries;
  uint32_t *bucket_starts;
  RackInfoTableEntry *entries;
  // mmap state: when is_mmapped is true, bucket_starts and entries point
  // into the mapped region and must not be free'd individually.
  bool is_mmapped;
  CMap map;
  // Which load this is: unique for the life of the process, never 0 (see
  // rack_info_table_next_instance_id).
  uint64_t instance_id;
  // What the table was built from, 0 where not recorded (before version 13):
  // kwg_get_hash of its lexicon's KWG and klv_get_hash of its leaves. A table
  // built from another lexicon or other leaves holds other words and leave
  // values, and is not loaded for these (players_data_rit_matches_inputs).
  uint64_t kwg_hash;
  uint64_t klv_hash;
  // The best opening play of each entry's rack, parallel to entries, or NULL
  // when the table has no openings section. It points into the mapped file,
  // or at owned_openings, which the table frees.
  const OpeningMove *openings;
  OpeningMove *owned_openings;
  RitOpeningsInfo openings_info;
} RackInfoTable;

// A number no other table this process creates or loads will have, never 0.
// MoveGen caches pointers into a table's entries across move generations, and
// its per-thread instances outlive the Config that owned the table, so it has
// to tell a replaced table from the one it cached. Neither the struct's address
// nor its data's can: a freed table's struct address goes to the next one the
// allocator hands out, and an unmapped table's region is where the kernel often
// maps the next one of the same size.
uint64_t rack_info_table_next_instance_id(void);

static inline uint64_t
rack_info_table_get_instance_id(const RackInfoTable *rit) {
  return rit->instance_id;
}

// Unpack all 128 packed 24-bit leave values to 32-bit Equity in a batch.
// Sign-extends from bit 23. Designed to be auto-vectorized.
static inline void
rack_info_table_entry_unpack_leaves(const RackInfoTableEntry *entry,
                                    Equity *dest) {
  const uint8_t *src = entry->leaves_packed;
  for (int i = 0; i < RACK_INFO_TABLE_LEAVES_PER_ENTRY; i++) {
    const int offset = i * 3;
    int32_t val = (int32_t)src[offset] | ((int32_t)src[offset + 1] << 8) |
                  ((int32_t)src[offset + 2] << 16);
    // Sign extend from bit 23 (branchless).
    val =
        (val ^ RACK_INFO_TABLE_LEAVE_SIGN_BIT) - RACK_INFO_TABLE_LEAVE_SIGN_BIT;
    dest[i] = (Equity)val;
  }
}

// Pack a single 32-bit Equity to 3 bytes in the packed leaves array.
static inline void rack_info_table_entry_pack_leave(RackInfoTableEntry *entry,
                                                    int index, Equity value) {
  const int offset = index * 3;
  const uint32_t uval = (uint32_t)value;
  entry->leaves_packed[offset] = (uint8_t)(uval & 0xFF);
  entry->leaves_packed[offset + 1] = (uint8_t)((uval >> 8) & 0xFF);
  entry->leaves_packed[offset + 2] = (uint8_t)((uval >> 16) & 0xFF);
}

static inline const char *rack_info_table_get_name(const RackInfoTable *rit) {
  return rit->name;
}

static inline uint8_t
rack_info_table_get_playthrough_min_played_size(const RackInfoTable *rit) {
  return rit->playthrough_min_played_size;
}

// True if the given played_size falls within the RIT's coverage interval,
// i.e. playthrough_union[RACK_SIZE - played_size] is populated for the
// current rack.
static inline bool
rack_info_table_has_playthrough_coverage(const RackInfoTable *rit,
                                         int played_size) {
  if (played_size < 0 || played_size > RACK_SIZE) {
    return false;
  }
  return played_size >= (int)rit->playthrough_min_played_size;
}

static inline BitRack
rack_info_table_entry_read_bit_rack(const RackInfoTableEntry *entry) {
#if IS_LITTLE_ENDIAN
  BitRack bit_rack;
  memcpy(&bit_rack, entry->bit_rack_bytes, RACK_INFO_TABLE_BITRACK_BYTES);
  return bit_rack;
#else
  uint64_t low, high;
  memcpy(&low, entry->bit_rack_bytes, 8);
  memcpy(&high, entry->bit_rack_bytes + 8, 8);
  low = le64toh(low);
  high = le64toh(high);
  return (BitRack){.low = low, .high = high};
#endif
}

static inline void
rack_info_table_entry_write_bit_rack(RackInfoTableEntry *entry,
                                     const BitRack *bit_rack) {
#if IS_LITTLE_ENDIAN
  memcpy(entry->bit_rack_bytes, bit_rack, RACK_INFO_TABLE_BITRACK_BYTES);
#else
  uint64_t low = bit_rack_get_low_64(bit_rack);
  uint64_t high = bit_rack_get_high_64(bit_rack);
  low = htole64(low);
  high = htole64(high);
  memcpy(entry->bit_rack_bytes, &low, 8);
  memcpy(entry->bit_rack_bytes + 8, &high, 8);
#endif
}

// Look up the entry for a full rack. Returns NULL if not found.
static inline const RackInfoTableEntry *
rack_info_table_lookup(const RackInfoTable *rit, const BitRack *bit_rack) {
  const uint32_t bucket_idx =
      bit_rack_get_bucket_index(bit_rack, rit->num_buckets);
  const uint32_t start = rit->bucket_starts[bucket_idx];
  const uint32_t end = rit->bucket_starts[bucket_idx + 1];
  for (uint32_t entry_idx = start; entry_idx < end; entry_idx++) {
    const RackInfoTableEntry *entry = &rit->entries[entry_idx];
    const BitRack entry_bit_rack = rack_info_table_entry_read_bit_rack(entry);
    if (bit_rack_equals(&entry_bit_rack, bit_rack)) {
      return entry;
    }
  }
  return NULL;
}

static inline bool rack_info_table_has_openings(const RackInfoTable *rit) {
  return rit->openings != NULL;
}

static inline const RitOpeningsInfo *
rack_info_table_get_openings_info(const RackInfoTable *rit) {
  return &rit->openings_info;
}

// The best opening play of the rack `entry` (an entry of this table) holds,
// or NULL when the table has no openings or none for this rack.
static inline const OpeningMove *
rack_info_table_get_opening(const RackInfoTable *rit,
                            const RackInfoTableEntry *entry) {
  if (rit->openings == NULL) {
    return NULL;
  }
  const OpeningMove *opening = &rit->openings[entry - rit->entries];
  return opening_move_get_kind(opening) == OPENING_MOVE_KIND_NONE ? NULL
                                                                  : opening;
}

// Replaces the table's openings with `openings` (num_entries records, which
// the table takes ownership of), or removes them when it is NULL.
static inline void rack_info_table_set_openings(RackInfoTable *rit,
                                                OpeningMove *openings,
                                                const RitOpeningsInfo *info) {
  free(rit->owned_openings);
  rit->owned_openings = openings;
  rit->openings = openings;
  if (info != NULL) {
    rit->openings_info = *info;
  } else {
    memset(&rit->openings_info, 0, sizeof(rit->openings_info));
  }
}

// Bitmask of machine letters L such that, for at least one canonical
// (RACK_SIZE - leave_size)-tile subrack S of the full rack represented by
// `entry`, S + {L} anagrams to a valid word of length
// (RACK_SIZE - leave_size + 1). Returns 0 if leave_size is out of range.
// Callers should separately verify via
// rack_info_table_has_playthrough_coverage() that the table actually has data
// for the corresponding played_size -- a 0 value here alone can't distinguish
// "no letter works" from "we didn't build coverage for this size".
static inline uint32_t
rack_info_table_entry_get_playthrough_union(const RackInfoTableEntry *entry,
                                            int leave_size) {
  if (leave_size < 0 || leave_size > RACK_SIZE) {
    return 0;
  }
  return entry->playthrough_union[leave_size];
}

// Returns true if there is at least one canonical size-`word_length` subrack
// of this rack that forms a valid `word_length`-letter word on its own (no
// playthrough). Shadow uses this to skip anchors whose tiles_played size
// could never produce a nonplaythrough word for this rack.
static inline bool rack_info_table_entry_has_nonplaythrough_word_of_length(
    const RackInfoTableEntry *entry, int word_length) {
  if (word_length < 0 || word_length > RACK_SIZE) {
    return false;
  }
  return ((entry->nonplaythrough_has_word_of_length_bitmask >> word_length) &
          1U) != 0U;
}

// Returns the max KLV leave value among canonical (RACK_SIZE - leave_size)-
// tile subracks of this rack that form a valid (RACK_SIZE - leave_size)-
// letter word on their own (no playthrough). Returns EQUITY_INITIAL_VALUE if
// no such subrack exists for this leave_size. Shadow uses this as the best
// possible leave for a nonplaythrough play of size (RACK_SIZE - leave_size).
static inline Equity rack_info_table_entry_get_nonplaythrough_best_leave_value(
    const RackInfoTableEntry *entry, int leave_size) {
  if (leave_size < 0 || leave_size > RACK_SIZE) {
    return EQUITY_INITIAL_VALUE;
  }
  return entry->nonplaythrough_best_leave_values[leave_size];
}

// Returns the precomputed best_leaves array for this rack entry. Each
// best_leaves[leave_size] is the maximum leave value across all canonical
// C(RACK_SIZE, leave_size) subsets of the rack, for leave_size in
// [0, RACK_SIZE].
static inline const Equity *
rack_info_table_entry_get_best_leaves(const RackInfoTableEntry *entry) {
  return entry->best_leaves;
}

// Returns the inline bingo words and count. Returns 0 if not available
// (>RIT_MAX_INLINE_BINGO_WORDS anagrams, or no bingo exists).
static inline int
rack_info_table_entry_get_bingo_words(const RackInfoTableEntry *entry,
                                      const MachineLetter **words_out) {
  *words_out = entry->bingo_words[0];
  return entry->num_bingo_words;
}

// Returns the precomputed best exchange strip and its length.
static inline const MachineLetter *
rack_info_table_entry_get_best_exchange_strip(const RackInfoTableEntry *entry,
                                              int *tiles_exchanged) {
  *tiles_exchanged = entry->best_exchange_tiles_exchanged;
  return entry->best_exchange_strip;
}

// Returns the tp=N multi-playthrough bitvec uint32 for `word_length`. Bit
// L of the returned value is set iff there exists some word of `word_length`
// letters whose multiset equals (some N-tile subrack of this rack) + {L} +
// (word_length - N - 1) other letters. Returns 0 for out-of-range
// word_length (which reads as "no letter works" but the caller should not
// prune on 0 without first checking that the rack is blankless -- see the
// header comment on RackInfoTableEntry).
static inline uint32_t
rack_info_table_entry_get_multi_pt_tp7_bitvec(const RackInfoTableEntry *entry,
                                              int word_length) {
  if (word_length < RIT_MULTI_PT_TP7_MIN_WORD_LENGTH ||
      word_length > RIT_MULTI_PT_TP7_MAX_WORD_LENGTH) {
    return 0;
  }
  return entry
      ->multi_pt_tp7_bitvec[word_length - RIT_MULTI_PT_TP7_MIN_WORD_LENGTH];
}

static inline uint32_t
rack_info_table_entry_get_multi_pt_tp6_bitvec(const RackInfoTableEntry *entry,
                                              int word_length) {
  if (word_length < RIT_MULTI_PT_TP6_MIN_WORD_LENGTH ||
      word_length > RIT_MULTI_PT_TP6_MAX_WORD_LENGTH) {
    return 0;
  }
  return entry
      ->multi_pt_tp6_bitvec[word_length - RIT_MULTI_PT_TP6_MIN_WORD_LENGTH];
}

static inline void rack_info_table_destroy(RackInfoTable *rit) {
  if (!rit) {
    return;
  }
  free(rit->name);
  free(rit->owned_openings);
  if (rit->is_mmapped) {
    cmap_close(&rit->map);
  } else {
    free(rit->bucket_starts);
    free(rit->entries);
  }
  free(rit);
}

// ============================================================================
// File I/O
// ============================================================================
//
// On-disk layout (all integers little-endian):
//   1 byte:  version (RIT_VERSION)
//   1 byte:  rack_size (matches RACK_SIZE)
//   1 byte:  playthrough_min_played_size
//   1 byte:  zero padding (keeps the following u32 aligned)
//   4 bytes: num_buckets
//   4 bytes: num_entries
//   (num_buckets + 1) * 4 bytes: bucket_starts
//   num_entries entries, each sizeof(RackInfoTableEntry) bytes:
//     (1 << RACK_SIZE) * 3 bytes: leaves_packed (24-bit signed LE)
//     (RACK_SIZE + 1) * 4 bytes: playthrough_union (uint32_t)
//     (RACK_SIZE + 1) * 4 bytes: nonplaythrough_best_leave_values (Equity)
//     (RACK_SIZE + 1) * 4 bytes: best_leaves (Equity, per-leave-size max)
//     RIT_MULTI_PT_TP7_NUM_WORD_LENGTHS * 4 bytes: multi_pt_tp7_bitvec
//                                                  (uint32 per word length)
//     RIT_MULTI_PT_TP6_NUM_WORD_LENGTHS * 4 bytes: multi_pt_tp6_bitvec
//     1 byte: nonplaythrough_has_word_of_length_bitmask
//     1 byte: num_bingo_words
//     RIT_MAX_INLINE_BINGO_WORDS * RACK_SIZE bytes: bingo_words
//     RACK_SIZE bytes: best_exchange_strip (MachineLetter per tile)
//     1 byte: best_exchange_tiles_exchanged
//     3 bytes: pad
//     16 bytes: bit_rack_bytes (full BitRack for collision check)

// Each writer returns whether every byte went out, rather than ending the
// process as fwrite_or_die did: a contributor's disk filling during the 1.9 GB
// write is a table to skip, not a worker to lose (birdtest KL-51).
static inline bool rit_fwrite(const void *ptr, size_t size, size_t nmemb,
                              FILE *stream) {
  return fwrite(ptr, size, nmemb, stream) == nmemb;
}

static inline bool rit_write_uint32(uint32_t value, FILE *stream) {
  const uint32_t le = htole32(value);
  return rit_fwrite(&le, sizeof(le), 1, stream);
}

static inline bool rit_write_uint32s(const uint32_t *values, size_t n,
                                     FILE *stream) {
#if IS_LITTLE_ENDIAN
  return rit_fwrite(values, sizeof(uint32_t), n, stream);
#else
  for (size_t i = 0; i < n; i++) {
    const uint32_t le = htole32(values[i]);
    if (!rit_fwrite(&le, sizeof(uint32_t), 1, stream)) {
      return false;
    }
  }
  return true;
#endif
}

// The inputs trailer (RIT_FIRST_VERSION_WITH_INPUTS): kwg_hash, then
// klv_hash, each as two little-endian uint32s, low half first.
enum { RIT_INPUTS_UINT32S = 4 };

static inline bool rit_write_inputs(const RackInfoTable *rit, FILE *stream) {
  const uint32_t halves[RIT_INPUTS_UINT32S] = {
      (uint32_t)rit->kwg_hash, (uint32_t)(rit->kwg_hash >> 32),
      (uint32_t)rit->klv_hash, (uint32_t)(rit->klv_hash >> 32)};
  return rit_write_uint32s(halves, RIT_INPUTS_UINT32S, stream);
}

static inline void rit_set_inputs_from_halves(RackInfoTable *rit,
                                              const uint32_t *halves) {
  rit->kwg_hash = (uint64_t)halves[0] | ((uint64_t)halves[1] << 32);
  rit->klv_hash = (uint64_t)halves[2] | ((uint64_t)halves[3] << 32);
}

// The openings section (optional). It follows the inputs trailer, so only a
// table of version RIT_FIRST_VERSION_WITH_INPUTS or later has one, and it
// needs no version of its own: a loader that predates it reads up to the
// trailer and ignores what follows.
//   RIT_OPENINGS_HEADER_UINT32S little-endian uint32s: RIT_OPENINGS_MAGIC,
//     RIT_OPENINGS_VERSION, num_entries (the table's), record_bytes
//     (OPENING_MOVE_BYTES), kwg_hash low/high, layout_hash low/high,
//     source_hash low/high, bingo_bonus (Equity), game_variant, rack_size,
//     label_bytes (RIT_OPENINGS_LABEL_BYTES)
//   RIT_OPENINGS_LABEL_BYTES bytes: the label, NUL padded
//   num_entries OpeningMove records, in entry order
static inline void rit_openings_header_fill(const RackInfoTable *rit,
                                            uint32_t *header) {
  const RitOpeningsInfo *info = &rit->openings_info;
  const uint32_t values[RIT_OPENINGS_HEADER_UINT32S] = {
      RIT_OPENINGS_MAGIC,
      RIT_OPENINGS_VERSION,
      rit->num_entries,
      OPENING_MOVE_BYTES,
      (uint32_t)info->kwg_hash,
      (uint32_t)(info->kwg_hash >> 32),
      (uint32_t)info->layout_hash,
      (uint32_t)(info->layout_hash >> 32),
      (uint32_t)info->source_hash,
      (uint32_t)(info->source_hash >> 32),
      (uint32_t)info->bingo_bonus,
      info->game_variant,
      RACK_SIZE,
      RIT_OPENINGS_LABEL_BYTES};
  memcpy(header, values, sizeof(values));
}

static inline bool rit_write_openings(const RackInfoTable *rit, FILE *stream) {
  uint32_t header[RIT_OPENINGS_HEADER_UINT32S];
  rit_openings_header_fill(rit, header);
  char label[RIT_OPENINGS_LABEL_BYTES];
  memset(label, 0, sizeof(label));
  memcpy(label, rit->openings_info.label, sizeof(label) - 1);
  return rit_write_uint32s(header, RIT_OPENINGS_HEADER_UINT32S, stream) &&
         rit_fwrite(label, sizeof(char), sizeof(label), stream) &&
         rit_fwrite(rit->openings, OPENING_MOVE_BYTES, rit->num_entries,
                    stream);
}

// Checks a section header (host-endian values) and label against the table,
// filling openings_info. Returns false, with an error pushed, for a section
// this build cannot use.
static inline bool rit_parse_openings_header(RackInfoTable *rit,
                                             const uint32_t *header,
                                             const char *label,
                                             const char *filename,
                                             ErrorStack *error_stack) {
  if (header[0] != RIT_OPENINGS_MAGIC || header[1] != RIT_OPENINGS_VERSION ||
      header[2] != rit->num_entries || header[3] != OPENING_MOVE_BYTES ||
      header[12] != RACK_SIZE || header[13] != RIT_OPENINGS_LABEL_BYTES) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("rit file has an unreadable openings section: %s",
                             filename));
    return false;
  }
  RitOpeningsInfo *info = &rit->openings_info;
  info->kwg_hash = (uint64_t)header[4] | ((uint64_t)header[5] << 32);
  info->layout_hash = (uint64_t)header[6] | ((uint64_t)header[7] << 32);
  info->source_hash = (uint64_t)header[8] | ((uint64_t)header[9] << 32);
  info->bingo_bonus = (Equity)header[10];
  info->game_variant = header[11];
  memcpy(info->label, label, RIT_OPENINGS_LABEL_BYTES);
  info->label[RIT_OPENINGS_LABEL_BYTES - 1] = '\0';
  return true;
}

// Reads the openings section that takes up the stream's last
// `trailing_bytes` bytes, if any. A table with trailing bytes that are not a
// whole section is refused.
static inline void rit_read_openings_from_stream(RackInfoTable *rit,
                                                 FILE *stream,
                                                 uint64_t trailing_bytes,
                                                 const char *filename,
                                                 ErrorStack *error_stack) {
  if (trailing_bytes == 0) {
    return;
  }
  const uint64_t section_bytes =
      RIT_OPENINGS_HEADER_BYTES +
      (uint64_t)rit->num_entries * (uint64_t)OPENING_MOVE_BYTES;
  uint32_t header[RIT_OPENINGS_HEADER_UINT32S];
  char label[RIT_OPENINGS_LABEL_BYTES];
  if (trailing_bytes != section_bytes ||
      fread(header, sizeof(uint32_t), RIT_OPENINGS_HEADER_UINT32S, stream) !=
          RIT_OPENINGS_HEADER_UINT32S ||
      fread(label, sizeof(char), sizeof(label), stream) != sizeof(label)) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("rit file has a truncated openings section: %s",
                             filename));
    return;
  }
  for (int header_idx = 0; header_idx < RIT_OPENINGS_HEADER_UINT32S;
       header_idx++) {
    header[header_idx] = le32toh(header[header_idx]);
  }
  if (!rit_parse_openings_header(rit, header, label, filename, error_stack)) {
    return;
  }
  OpeningMove *openings = (OpeningMove *)malloc_or_die(
      (size_t)rit->num_entries * sizeof(OpeningMove));
  if (fread(openings, sizeof(OpeningMove), rit->num_entries, stream) !=
      rit->num_entries) {
    free(openings);
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("rit file has a truncated openings section: %s",
                             filename));
    return;
  }
  rit->owned_openings = openings;
  rit->openings = openings;
}

static inline bool rit_write_entries(const RackInfoTableEntry *entries,
                                     uint32_t n, FILE *stream) {
#if IS_LITTLE_ENDIAN
  return rit_fwrite(entries, sizeof(RackInfoTableEntry), n, stream);
#else
  bool ok = true;
  for (uint32_t i = 0; ok && i < n; i++) {
    const RackInfoTableEntry *entry = &entries[i];
    // Packed 24-bit leaves are stored as raw bytes — no endian swap.
    ok = ok && rit_fwrite(entry->leaves_packed, sizeof(uint8_t),
                          RACK_INFO_TABLE_LEAVES_PACKED_BYTES, stream);
    for (int union_idx = 0; ok && union_idx < RACK_INFO_TABLE_UNIONS_PER_ENTRY;
         union_idx++) {
      ok = rit_write_uint32(entry->playthrough_union[union_idx], stream);
    }
    for (int leave_idx = 0;
         ok && leave_idx < RACK_INFO_TABLE_NONPLAYTHROUGH_BEST_LEAVES_PER_ENTRY;
         leave_idx++) {
      ok = rit_write_uint32(
          (uint32_t)entry->nonplaythrough_best_leave_values[leave_idx], stream);
    }
    for (int bl_idx = 0; ok && bl_idx < RACK_INFO_TABLE_BEST_LEAVES_PER_ENTRY;
         bl_idx++) {
      ok = rit_write_uint32((uint32_t)entry->best_leaves[bl_idx], stream);
    }
    for (int len_idx = 0; ok && len_idx < RIT_MULTI_PT_TP7_NUM_WORD_LENGTHS;
         len_idx++) {
      ok = rit_write_uint32(entry->multi_pt_tp7_bitvec[len_idx], stream);
    }
    for (int len_idx = 0; ok && len_idx < RIT_MULTI_PT_TP6_NUM_WORD_LENGTHS;
         len_idx++) {
      ok = rit_write_uint32(entry->multi_pt_tp6_bitvec[len_idx], stream);
    }
    ok = ok &&
         rit_fwrite(&entry->nonplaythrough_has_word_of_length_bitmask,
                    sizeof(uint8_t), 1, stream) &&
         rit_fwrite(&entry->num_bingo_words, sizeof(uint8_t), 1, stream) &&
         rit_fwrite(entry->bingo_words, sizeof(MachineLetter),
                    RIT_MAX_INLINE_BINGO_WORDS * RACK_SIZE, stream) &&
         rit_fwrite(entry->best_exchange_strip, sizeof(MachineLetter),
                    RACK_SIZE, stream) &&
         rit_fwrite(&entry->best_exchange_tiles_exchanged, sizeof(uint8_t), 1,
                    stream) &&
         rit_fwrite(entry->pad, sizeof(uint8_t), sizeof(entry->pad), stream) &&
         rit_fwrite(entry->bit_rack_bytes, sizeof(uint8_t),
                    RACK_INFO_TABLE_BITRACK_BYTES, stream);
  }
  return ok;
#endif
}

static inline void rack_info_table_write_to_file(const RackInfoTable *rit,
                                                 const char *filename,
                                                 ErrorStack *error_stack) {
  // Written beside the final name and renamed into place: a table is 1.9 GB
  // and minutes to write, and a contributor's second process (or a loader
  // hashing it) must never see a half-written one under the real name.
  char *temporary = temporary_sibling(filename);
  FILE *stream = fopen_exclusive_safe(temporary, "wb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(temporary);
    return;
  }
  const uint8_t header[4] = {rit->version, rit->rack_size,
                             rit->playthrough_min_played_size, 0};
  errno = 0;
  bool written = rit_fwrite(header, sizeof(uint8_t), sizeof(header), stream) &&
                 rit_write_uint32(rit->num_buckets, stream) &&
                 rit_write_uint32(rit->num_entries, stream) &&
                 rit_write_uint32s(rit->bucket_starts,
                                   (size_t)rit->num_buckets + 1, stream) &&
                 rit_write_entries(rit->entries, rit->num_entries, stream) &&
                 (rit->version < RIT_FIRST_VERSION_WITH_INPUTS ||
                  rit_write_inputs(rit, stream)) &&
                 (rit->openings == NULL ||
                  (rit->version >= RIT_FIRST_VERSION_WITH_INPUTS &&
                   rit_write_openings(rit, stream)));
  int error_number = written ? 0 : errno;
  // A full disk often shows only here, when the buffered tail is flushed.
  if (fclose(stream) != 0) {
    if (written) {
      error_number = errno;
    }
    written = false;
  }
  if (!written) {
    // The partial table goes now, not an hour from now (temporary_sibling's
    // sweep): it holds the space whose lack stopped the write.
    (void)remove(temporary);
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("could not write rack info table %s: %s", filename,
                             error_number != 0 ? strerror(error_number)
                                               : "unknown I/O failure"));
    free(temporary);
    return;
  }
  rename_into_place(temporary, filename, "rack info table", error_stack);
  free(temporary);
}

static inline void rit_read_uint32_or_die(uint32_t *out, FILE *stream) {
  if (fread(out, sizeof(uint32_t), 1, stream) != 1) {
    log_fatal("could not read uint32 from rit stream");
  }
  *out = le32toh(*out);
}

static inline void rit_read_uint32s_or_die(uint32_t *out, size_t n,
                                           FILE *stream) {
  if (fread(out, sizeof(uint32_t), n, stream) != n) {
    log_fatal("could not read uint32s from rit stream");
  }
#if !IS_LITTLE_ENDIAN
  for (size_t i = 0; i < n; i++) {
    out[i] = le32toh(out[i]);
  }
#endif
}

static inline void rit_read_entries_or_die(RackInfoTableEntry *entries,
                                           uint32_t n, FILE *stream) {
  if (fread(entries, sizeof(RackInfoTableEntry), n, stream) != n) {
    log_fatal("could not read entries from rit stream");
  }
#if !IS_LITTLE_ENDIAN
  for (uint32_t i = 0; i < n; i++) {
    // leaves_packed are raw bytes — no endian swap needed.
    for (int union_idx = 0; union_idx < RACK_INFO_TABLE_UNIONS_PER_ENTRY;
         union_idx++) {
      entries[i].playthrough_union[union_idx] =
          le32toh(entries[i].playthrough_union[union_idx]);
    }
    for (int leave_idx = 0;
         leave_idx < RACK_INFO_TABLE_NONPLAYTHROUGH_BEST_LEAVES_PER_ENTRY;
         leave_idx++) {
      entries[i].nonplaythrough_best_leave_values[leave_idx] = (Equity)le32toh(
          (uint32_t)entries[i].nonplaythrough_best_leave_values[leave_idx]);
    }
    for (int bl_idx = 0; bl_idx < RACK_INFO_TABLE_BEST_LEAVES_PER_ENTRY;
         bl_idx++) {
      entries[i].best_leaves[bl_idx] =
          (Equity)le32toh((uint32_t)entries[i].best_leaves[bl_idx]);
    }
    for (int len_idx = 0; len_idx < RIT_MULTI_PT_TP7_NUM_WORD_LENGTHS;
         len_idx++) {
      entries[i].multi_pt_tp7_bitvec[len_idx] =
          le32toh(entries[i].multi_pt_tp7_bitvec[len_idx]);
    }
    for (int len_idx = 0; len_idx < RIT_MULTI_PT_TP6_NUM_WORD_LENGTHS;
         len_idx++) {
      entries[i].multi_pt_tp6_bitvec[len_idx] =
          le32toh(entries[i].multi_pt_tp6_bitvec[len_idx]);
    }
    // bit_rack_bytes are already stored little-endian
    // nonplaythrough_has_word_of_length_bitmask is a single byte, no swap
  }
#endif
}

static inline void rack_info_table_load_from_stream(RackInfoTable *rit,
                                                    FILE *stream,
                                                    const char *filename,
                                                    ErrorStack *error_stack) {
  // Too short for a header reads as version 0, which no table has.
  uint8_t version = 0;
  if (fread(&version, sizeof(version), 1, stream) != 1) {
    version = 0;
  }
  if (version < RIT_EARLIEST_SUPPORTED_VERSION) {
    error_stack_push(
        error_stack, ERROR_STATUS_WMP_UNSUPPORTED_VERSION,
        get_formatted_string(
            "detected rit version %d but only %d or greater is supported: %s\n",
            version, RIT_EARLIEST_SUPPORTED_VERSION, filename));
    return;
  }
  rit->version = version;

  uint8_t rack_size = 0;
  if (fread(&rack_size, sizeof(rack_size), 1, stream) != 1) {
    rack_size = 0;
  }
  if (rack_size != RACK_SIZE) {
    error_stack_push(error_stack, ERROR_STATUS_WMP_INCOMPATIBLE_BOARD_DIM,
                     get_formatted_string(
                         "rit rack size %d does not match build rack size %d: "
                         "%s\n",
                         rack_size, RACK_SIZE, filename));
    return;
  }
  rit->rack_size = rack_size;

  // The rest of the header, then a size check before anything is allocated: a
  // truncated file's counts can ask for any amount.
  uint8_t min_played = 0;
  uint8_t padding = 0;
  uint32_t counts[2] = {0, 0};
  CFileIdentity identity;
  // What follows the inputs trailer: an openings section, or nothing.
  uint64_t trailing_bytes = 0;
  bool complete = fread(&min_played, sizeof(min_played), 1, stream) == 1 &&
                  fread(&padding, sizeof(padding), 1, stream) == 1 &&
                  fread(counts, sizeof(uint32_t), 2, stream) == 2;
  if (complete && cfile_identity(filename, &identity)) {
    const uint64_t header_bytes = 4 * sizeof(uint8_t) + 2 * sizeof(uint32_t);
    const uint64_t input_bytes = version >= RIT_FIRST_VERSION_WITH_INPUTS
                                     ? RIT_INPUTS_UINT32S * sizeof(uint32_t)
                                     : 0;
    const uint64_t needed =
        header_bytes + ((uint64_t)le32toh(counts[0]) + 1) * sizeof(uint32_t) +
        (uint64_t)le32toh(counts[1]) * sizeof(RackInfoTableEntry) + input_bytes;
    complete = needed <= (uint64_t)identity.size;
    if (complete) {
      trailing_bytes = (uint64_t)identity.size - needed;
    }
  }
  if (!complete) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("rit file is incomplete: %s\n", filename));
    return;
  }
  rit->playthrough_min_played_size = min_played;
  rit->num_buckets = le32toh(counts[0]);
  rit->num_entries = le32toh(counts[1]);

  rit->bucket_starts = (uint32_t *)malloc_or_die(
      ((size_t)rit->num_buckets + 1) * sizeof(uint32_t));
  rit_read_uint32s_or_die(rit->bucket_starts, (size_t)rit->num_buckets + 1,
                          stream);

  rit->entries = (RackInfoTableEntry *)malloc_or_die(
      (size_t)rit->num_entries * sizeof(RackInfoTableEntry));
  rit_read_entries_or_die(rit->entries, rit->num_entries, stream);

  if (version >= RIT_FIRST_VERSION_WITH_INPUTS) {
    uint32_t halves[RIT_INPUTS_UINT32S];
    rit_read_uint32s_or_die(halves, RIT_INPUTS_UINT32S, stream);
    rit_set_inputs_from_halves(rit, halves);
    rit_read_openings_from_stream(rit, stream, trailing_bytes, filename,
                                  error_stack);
  }
}

static inline void rack_info_table_load(RackInfoTable *rit, const char *name,
                                        const char *filename,
                                        ErrorStack *error_stack) {
  FILE *stream = stream_from_filename(filename, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  rack_info_table_load_from_stream(rit, stream, filename, error_stack);
  fclose_or_die(stream);
  if (error_stack_is_empty(error_stack)) {
    rit->name = string_duplicate(name);
  }
}

// mmap-based load (little-endian only). Points bucket_starts and entries
// directly into the mapped file, eliminating the fread startup cost.
static inline void rack_info_table_load_mmap(RackInfoTable *rit,
                                             const char *name,
                                             const char *filename,
                                             ErrorStack *error_stack) {
#if !IS_LITTLE_ENDIAN
  (void)rit;
  (void)name;
  error_stack_push(
      error_stack, ERROR_STATUS_RW_READ_ERROR,
      get_formatted_string(
          "mmap mode is not supported on big-endian architectures: %s",
          filename));
  return;
#else
  CMap map;
  // Lookups are hash-indexed (random), so readahead would only waste I/O.
  if (!cmap_open(&map, filename, true)) {
    error_stack_push(error_stack,
                     errno == ENOENT ? ERROR_STATUS_FILEPATH_FILE_NOT_FOUND
                                     : ERROR_STATUS_RW_READ_ERROR,
                     get_formatted_string("could not map rit file %s: %s",
                                          filename, strerror(errno)));
    return;
  }
  const size_t file_size = map.size;

  if (file_size < 12) {
    cmap_close(&map);
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("rit file too small for header: %s", filename));
    return;
  }

  const uint8_t *data = (const uint8_t *)map.data;

  // Parse the 12-byte header.
  uint8_t version = data[0];
  if (version < RIT_EARLIEST_SUPPORTED_VERSION) {
    cmap_close(&map);
    error_stack_push(
        error_stack, ERROR_STATUS_WMP_UNSUPPORTED_VERSION,
        get_formatted_string(
            "detected rit version %d but only %d or greater is supported: %s\n",
            version, RIT_EARLIEST_SUPPORTED_VERSION, filename));
    return;
  }
  rit->version = version;

  uint8_t rack_size = data[1];
  if (rack_size != RACK_SIZE) {
    cmap_close(&map);
    error_stack_push(error_stack, ERROR_STATUS_WMP_INCOMPATIBLE_BOARD_DIM,
                     get_formatted_string(
                         "rit rack size %d does not match build rack size %d: "
                         "%s\n",
                         rack_size, RACK_SIZE, filename));
    return;
  }
  rit->rack_size = rack_size;
  rit->playthrough_min_played_size = data[2];
  // data[3] is padding

  memcpy(&rit->num_buckets, data + 4, sizeof(uint32_t));
  memcpy(&rit->num_entries, data + 8, sizeof(uint32_t));

  // Bounds-check each section against the remaining mapped region. Use
  // division against the available space so corrupt num_buckets/num_entries
  // values cannot overflow the size_t multiplication.
  const size_t bucket_starts_offset = 12;
  const size_t num_bucket_start_slots = (size_t)rit->num_buckets + 1;
  if (num_bucket_start_slots >
      (file_size - bucket_starts_offset) / sizeof(uint32_t)) {
    cmap_close(&map);
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("rit file truncated or corrupt: %s", filename));
    return;
  }
  const size_t bucket_starts_size = num_bucket_start_slots * sizeof(uint32_t);
  const size_t entries_offset = bucket_starts_offset + bucket_starts_size;
  if ((size_t)rit->num_entries >
      (file_size - entries_offset) / sizeof(RackInfoTableEntry)) {
    cmap_close(&map);
    error_stack_push(
        error_stack, ERROR_STATUS_RW_READ_ERROR,
        get_formatted_string("rit file truncated or corrupt: %s", filename));
    return;
  }

  if (version >= RIT_FIRST_VERSION_WITH_INPUTS) {
    const size_t inputs_offset =
        entries_offset + (size_t)rit->num_entries * sizeof(RackInfoTableEntry);
    const size_t inputs_size = RIT_INPUTS_UINT32S * sizeof(uint32_t);
    if (file_size - inputs_offset < inputs_size) {
      cmap_close(&map);
      error_stack_push(
          error_stack, ERROR_STATUS_RW_READ_ERROR,
          get_formatted_string("rit file truncated or corrupt: %s", filename));
      return;
    }
    // Mapping is little-endian only, so the halves are read as they lie.
    uint32_t halves[RIT_INPUTS_UINT32S];
    memcpy(halves, data + inputs_offset, inputs_size);
    rit_set_inputs_from_halves(rit, halves);
    const size_t openings_offset = inputs_offset + inputs_size;
    const size_t trailing_bytes = file_size - openings_offset;
    if (trailing_bytes > 0) {
      const size_t section_bytes =
          RIT_OPENINGS_HEADER_BYTES +
          (size_t)rit->num_entries * (size_t)OPENING_MOVE_BYTES;
      uint32_t header[RIT_OPENINGS_HEADER_UINT32S];
      if (trailing_bytes != section_bytes) {
        cmap_close(&map);
        error_stack_push(
            error_stack, ERROR_STATUS_RW_READ_ERROR,
            get_formatted_string(
                "rit file has a truncated openings section: %s", filename));
        return;
      }
      memcpy(header, data + openings_offset, sizeof(header));
      if (!rit_parse_openings_header(
              rit, header,
              (const char *)(data + openings_offset + sizeof(header)), filename,
              error_stack)) {
        cmap_close(&map);
        return;
      }
      // OpeningMove is all bytes, so the records are used where they lie.
      rit->openings = (const OpeningMove *)(data + openings_offset +
                                            RIT_OPENINGS_HEADER_BYTES);
    }
  }

  // Set only now: a table refused above is destroyed as one that is not
  // mapped, which frees these pointers.
  rit->bucket_starts = (uint32_t *)(data + bucket_starts_offset);
  rit->entries = (RackInfoTableEntry *)(data + entries_offset);
  rit->is_mmapped = true;
  rit->map = map;
  rit->name = string_duplicate(name);
#endif
}

static inline RackInfoTable *rack_info_table_create(const char *data_paths,
                                                    const char *rit_name,
                                                    bool use_mmap,
                                                    ErrorStack *error_stack) {
  char *rit_filename = data_filepaths_get_readable_filename(
      data_paths, rit_name, DATA_FILEPATH_TYPE_RACK_INFO_TABLE, error_stack);
  RackInfoTable *rit = NULL;
  if (error_stack_is_empty(error_stack)) {
    rit = (RackInfoTable *)calloc_or_die(1, sizeof(RackInfoTable));
    rit->instance_id = rack_info_table_next_instance_id();
    if (use_mmap) {
      rack_info_table_load_mmap(rit, rit_name, rit_filename, error_stack);
    } else {
      rack_info_table_load(rit, rit_name, rit_filename, error_stack);
    }
  }
  free(rit_filename);
  if (!error_stack_is_empty(error_stack)) {
    rack_info_table_destroy(rit);
    rit = NULL;
  }
  return rit;
}

#endif
