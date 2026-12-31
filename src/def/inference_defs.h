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
// Of a KLV's values, one in this many goes into the name that a play has in
// every process.
#define INFERENCE_CARRY_KEY_LEAVE_STRIDE 997
// The carry-over weight of a rack is a mean over the choices of its tiles,
// which are counted in the bits of a 32-bit number, so a rack of this many
// tiles or more gets no carry-over weight.
#define INFERENCE_CARRY_CHOICE_BITS 32

// Sim steering of a softmax inference (see inference_steer.h).
enum {
  // The racks sampled and the rollouts of each of a rack's plays by default,
  // and the most of each.
  INFERENCE_STEER_DEFAULT_RACKS = 500,
  INFERENCE_STEER_DEFAULT_ROLLOUTS = 60,
  INFERENCE_STEER_MAX_RACKS = 4000,
  INFERENCE_STEER_MAX_ROLLOUTS = 10000,
  // The most tiles in the bag before a play for its inference to be steered
  // by default, and the most the limit can be set to, which no bag reaches.
  INFERENCE_STEER_DEFAULT_MAX_BAG = 20,
  INFERENCE_STEER_MAX_MAX_BAG = 1000,
  // A rack's plays that are rolled out: its best by static equity, and the
  // play made when it is not among them.
  INFERENCE_STEER_TOP_PLAYS = 10,
  INFERENCE_STEER_MAX_PLAYS = INFERENCE_STEER_TOP_PLAYS + 1,
  // The plies played after each play, each the best static play.
  INFERENCE_STEER_PLIES = 2,
  // The plays of a rack that are ranked to find the play made.
  INFERENCE_STEER_MOVE_LIST_CAPACITY = 2000,
  // The fewest racks a model is fitted on.
  INFERENCE_STEER_MIN_RACKS = 8,
  // A pair of tiles gets its own term when this many sampled racks kept it.
  INFERENCE_STEER_MIN_PAIR_RACKS = 2,
};
// Losses above this many points are not modeled: a rack whose static loss is
// above it is left out of the fit and keeps its static loss, and a simulated
// loss above it counts as this.
#define INFERENCE_STEER_LOSS_CLIP 40.0
// The ridge penalties of the fit's intercept, static loss, tile and pair
// terms.
#define INFERENCE_STEER_INTERCEPT_PENALTY 1e-6
#define INFERENCE_STEER_SLOPE_PENALTY 1e-3
#define INFERENCE_STEER_LETTER_PENALTY 10.0
#define INFERENCE_STEER_PAIR_PENALTY 30.0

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