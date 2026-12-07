#ifndef INFERENCE_DEFS_H
#define INFERENCE_DEFS_H

// Minimum leave size for enabling cutoff optimization on exchanges.
// Benchmarks show cutoff optimization hurts performance for exchanges
// with leave size >= this threshold (i.e., small exchanges). The
// optimization never changes which racks are inferred, only how fast.
#define INFERENCE_CUTOFF_MIN_EXCHANGE_LEAVE_SIZE 3

// Use per-rack move generation for one to three unknown tiles and census
// play scores for four or more. On the NWL23 single-worker benchmark census
// is 2.46x faster at four tiles, but 2.24x slower at three. See
// docs/static-temperature-validation-20261103.md for the measured workload.
#define INFERENCE_CENSUS_MIN_TILES_TO_INFER 4

// The positions of the walk over possible leaves that a worker claims at a
// time when the census values them: each takes about a microsecond, so
// claiming one at a time would have the workers contend for the counter.
#define INFERENCE_CENSUS_CLAIM_SIZE 64

// The splits of a rack the census path ranks at a time: enough for their
// lookups to overlap, few enough that a rack it stops at early pays little
// for the splits after (see CensusRackSplitter).
#define INFERENCE_CENSUS_SPLIT_BATCH 8

// The most multisets a census lattice may hold for an inference to build its
// play scores, one Equity each: English (27 letters, 7 tiles) has 5,379,616.
#define INFERENCE_CENSUS_MAX_LATTICE_SIZE (1U << 24)

// An inference temperature table (see inference_temperatures.h) has at most
// this many bag knots, each temperature a number of points above 0 and at
// most INFERENCE_TEMPERATURES_MAX_VALUE.
#define INFERENCE_TEMPERATURES_MAX_KNOTS 64
#define INFERENCE_TEMPERATURES_MAX_VALUE 100000.0
// With a temperature table, inference admits every rack whose best play
// beats the observed play by at most this many points: effectively all.
#define INFERENCE_TEMPERATURES_EQUITY_MARGIN 10000

// Carry-over between a player's turns (see inference_carry.h): each rack's
// carry-over weight has this fraction of the carried table's largest weight
// added to it, so that the earlier turn alone rules no rack out.
#define INFERENCE_CARRY_FLOOR_FRACTION 0.001
// The carry-over weight of a rack is a mean over the choices of its tiles,
// which are counted in the bits of a 32-bit number, so a rack of this many
// tiles or more gets no carry-over weight.
#define INFERENCE_CARRY_CHOICE_BITS 32

typedef enum {
  INFERENCE_TYPE_LEAVE,
  INFERENCE_TYPE_EXCHANGED,
  INFERENCE_TYPE_RACK,
  NUMBER_OF_INFER_TYPES,
} inference_stat_t;

typedef enum {
  INFERENCE_SUBTOTAL_DRAW,
  INFERENCE_SUBTOTAL_LEAVE,
  NUMBER_OF_INFERENCE_SUBTOTALS,
} inference_subtotal_t;

#endif