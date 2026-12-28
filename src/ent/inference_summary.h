#ifndef INFERENCE_SUMMARY_H
#define INFERENCE_SUMMARY_H

#include "../def/letter_distribution_defs.h"
#include "inference_results.h"
#include "klv.h"
#include "letter_distribution.h"
#include "rack.h"
#include <stdbool.h>

// What an inference of a player's last move says about their tiles and about
// the bag it leaves the other player to draw from, in a few measures the
// front ends show beside the inference: the TUI above its candidates, the
// GUI in its Infer tab.

// What an inference says about one group of the opponent's tiles, the ones
// kept or the ones an exchange threw back, against as many tiles drawn at
// random from the tiles unseen to the player on turn.
typedef struct {
  // How many tiles the group has. With none, the rest says nothing.
  int count;
  // Each letter's probability of being among them, at least once:
  // inferred, and for tiles drawn at random.
  double letter_chance[MAX_ALPHABET_SIZE];
  double letter_chance_random[MAX_ALPHABET_SIZE];
  // Their expected value as a leave (points), inferred and random, when
  // has_leave_value: the leaves have no value for a whole rack.
  bool has_leave_value;
  double leave_value;
  double leave_value_random;
  // Their expected total face value and number of vowels, inferred and
  // random.
  double face_value;
  double face_value_random;
  double vowels;
  double vowels_random;
} InferenceTilesSummary;

// The tiles of a bag, by the tile. tiles is how many it holds, 0 when not
// known, in which case the rest says nothing. The rest is each letter's
// share of them, the mean value of a tile as a leave of one (points), its
// mean face value, and the share that are vowels.
typedef struct {
  int tiles;
  double letter_share[MAX_ALPHABET_SIZE];
  double tile_value;
  double tile_face_value;
  double vowel_share;
} BagSummary;

// What an inference of the opponent's last move says about their tiles and
// about the bag it leaves the player on turn to draw from.
typedef struct {
  // How the inference weighed the racks they could have held: by softmax
  // at this temperature in points, or, when it is 0, by keeping those
  // whose best play was within equity_margin points of the play made.
  double temperature;
  double equity_margin;
  // How much the move told the inference about the rack it was made from,
  // in bits (see inference_results_get_divergence_from_draws): 0 when it
  // says nothing, and 1 more each time it halves the draws the inference is
  // in effect left with. Negative when not known.
  double telegraphed_bits;
  // The tiles they kept, and the tiles an exchange threw back. A tile
  // placement throws none back, and an exchange of the whole rack keeps
  // none.
  InferenceTilesSummary kept;
  InferenceTilesSummary thrown;
  // The bag the player on turn draws from: what is unseen to them less
  // the opponent's new rack, so the tiles thrown back are in it and the
  // tiles kept are not.
  BagSummary bag;
  bool valid;
} InferenceSummary;

// Fills `out` for a bag of `bag_tiles` tiles that is a random part of
// `pool`, as the bag is of the tiles unseen to a player who knows nothing
// more of the opponent's rack: each letter's share of the pool, with a
// tile's value as a leave of one from `klv`. `out` has no tiles when the
// pool hasn't that many.
void bag_summary_fill_from_pool(const Rack *pool, int bag_tiles,
                                const LetterDistribution *ld, const KLV *klv,
                                BagSummary *out);

// Fills `out` for a full bag: every tile of `ld`.
void bag_summary_fill_full(const LetterDistribution *ld, const KLV *klv,
                           BagSummary *out);

// Fills `out` from a finished inference: what it says of the tiles the
// player kept and, for an exchange, of the tiles they threw back, each
// against as many tiles drawn at random from the inference's unseen tiles,
// and of the bag that leaves the player on turn to draw from. Leaves are
// valued with `klv`. `out` is not valid when the inference weighed no
// racks.
void inference_summary_fill(InferenceResults *results,
                            const LetterDistribution *ld, const KLV *klv,
                            InferenceSummary *out);

// The letters the inference makes more likely (`sign` 1) or less likely
// (`sign` -1) than a random draw to be among `tiles` (the tiles kept, or
// the tiles thrown back), by how far it moves each one's chance of being
// there, furthest first. Leaves out the letters it hardly moves. Writes at
// most `max_letters` of them to `letters` and returns how many.
int inference_tiles_summary_letters(const InferenceTilesSummary *tiles,
                                    int ld_size, int sign, int max_letters,
                                    MachineLetter *letters);

#endif
