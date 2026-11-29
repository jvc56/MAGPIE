#include "turn_inference.h"

#include "../src/def/inference_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/equity.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/rack.h"
#include "../src/ent/stats.h"
#include "../src/util/math_util.h"
#include "game_state.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// A letter is listed as over- or underrepresented among the tiles kept, or
// among the tiles thrown back, when the inference moves its chance of being
// there by at least this many bits (see presence_divergence_bits). Measured
// this way a rare letter all but ruled out is listed (a 6.5% chance falling
// to nothing is 0.1 bits), and a large ratio between two small chances
// isn't.
static const double INFERENCE_LETTER_BITS_MIN = 0.02;

bool tui_turn_inference_applies(const TuiGameState *state, int turn_idx) {
  if (turn_idx < 1 || turn_idx >= state->history_count) {
    return false;
  }
  const TuiHistoryEntry *entry = &state->history[turn_idx];
  const TuiHistoryEntry *prev = &state->history[turn_idx - 1];
  if (entry->kind != TUI_HISTORY_ENTRY_MOVE ||
      prev->kind != TUI_HISTORY_ENTRY_MOVE || prev->pending ||
      prev->player_idx == entry->player_idx || prev->challenged_off ||
      prev->cgp_before[0] == '\0' || prev->move_str[0] == '\0' ||
      strcmp(prev->move_str, "pass") == 0) {
    return false;
  }
  // With the bag empty the opponent holds exactly the unseen tiles.
  return !entry->bag_before_known || entry->bag_before > 0;
}

// Sums, over every leave of `remaining` more tiles drawn from `pool`'s
// letters `ml` and up, the leave's value times its number of draws (the
// product of choose(pool count, count) over its letters), adding to
// *value_sum and *weight_sum. `leave` holds the letters chosen so far.
static void sum_random_leave_values(const KLV *klv, const Rack *pool,
                                    int ld_size, MachineLetter ml,
                                    int remaining, double draws, Rack *leave,
                                    double *value_sum, double *weight_sum) {
  if (remaining == 0) {
    *value_sum += draws * equity_to_double(klv_get_leave_value(klv, leave));
    *weight_sum += draws;
    return;
  }
  if (ml >= ld_size) {
    return;
  }
  const int available = rack_get_letter(pool, ml);
  const int most = available < remaining ? available : remaining;
  for (int count = 0; count <= most; count++) {
    if (count > 0) {
      rack_add_letter(leave, ml);
    }
    sum_random_leave_values(
        klv, pool, ld_size, (MachineLetter)(ml + 1), remaining - count,
        draws * (double)choose((uint64_t)available, (uint64_t)count), leave,
        value_sum, weight_sum);
  }
  for (int count = 0; count < most; count++) {
    rack_take_letter(leave, ml);
  }
}

// Writes the expected count of each letter among the inference's tiles of
// `stat_type` (the tiles kept, or the tiles an exchange threw back) to
// `letter_mean`, and returns their sum: how many such tiles there are.
static double get_letter_means(InferenceResults *results,
                               inference_stat_t stat_type, int ld_size,
                               double *letter_mean) {
  Stat *letter_stat = stat_create(false);
  double tiles = 0.0;
  for (int ml = 0; ml < ld_size; ml++) {
    inference_results_set_stat_for_letter(results, stat_type, letter_stat,
                                          (MachineLetter)ml);
    letter_mean[ml] = stat_get_mean(letter_stat);
    tiles += letter_mean[ml];
  }
  stat_destroy(letter_stat);
  return tiles;
}

// Fills `out` for the inference's `count` tiles of `stat_type`, whose
// expected letter counts are `letter_mean`, against `count` tiles of a
// random rack: `known_tiles`, the ones already known to be among them, and
// the rest drawn from the inference's unseen tiles.
static void fill_tiles(InferenceResults *results, inference_stat_t stat_type,
                       const LetterDistribution *ld, const KLV *klv,
                       const Rack *known_tiles, const double *letter_mean,
                       int count, TuiInferenceTiles *out) {
  const Stat *leave_values =
      inference_results_get_equity_values(results, stat_type);
  const double total_weight = stat_get_total_weight(leave_values);
  const Rack *pool = inference_results_get_bag_as_rack(results);
  const int pool_total = rack_get_total_letters(pool);
  if (count <= 0 || pool_total < count || total_weight <= 0.0) {
    return;
  }
  out->count = count;
  const int ld_size = ld_get_size(ld);
  for (int ml = 0; ml < ld_size; ml++) {
    // Rounding can leave a certain letter's weight a hair over the total.
    out->letter_chance[ml] =
        fmin(1.0, inference_results_get_weight_subtotal_sum_with_minimum(
                      results, stat_type, (MachineLetter)ml, 1) /
                      total_weight);
    out->letter_chance_random[ml] = get_probability_for_random_minimum_draw(
        pool, known_tiles, (MachineLetter)ml, 1, RACK_SIZE - count);
    const double letter_mean_random =
        (double)count * (double)rack_get_letter(pool, (MachineLetter)ml) /
        (double)pool_total;
    const double face = equity_to_double(ld_get_score(ld, (MachineLetter)ml));
    out->face_value += letter_mean[ml] * face;
    out->face_value_random += letter_mean_random * face;
    if (ld_get_is_vowel(ld, (MachineLetter)ml)) {
      out->vowels += letter_mean[ml];
      out->vowels_random += letter_mean_random;
    }
  }
  // The leaves have a value for every part of a rack, not for a whole one.
  out->has_leave_value = count < RACK_SIZE;
  if (!out->has_leave_value) {
    return;
  }
  out->leave_value = stat_get_mean(leave_values);
  Rack leave;
  rack_set_dist_size_and_reset(&leave, ld_size);
  double value_sum = 0.0;
  double weight_sum = 0.0;
  sum_random_leave_values(klv, pool, ld_size, 0, count, 1.0, &leave, &value_sum,
                          &weight_sum);
  out->leave_value_random = weight_sum > 0.0 ? value_sum / weight_sum : 0.0;
}

// Sets the measures of `out` from its letter shares: the mean value of a
// tile as a leave of one, its mean face value, and the share of vowels.
static void set_bag_measures(const LetterDistribution *ld, const KLV *klv,
                             TuiBagSummary *out) {
  const int ld_size = ld_get_size(ld);
  Rack tile;
  rack_set_dist_size_and_reset(&tile, ld_size);
  out->tile_value = 0.0;
  out->tile_face_value = 0.0;
  out->vowel_share = 0.0;
  for (int ml = 0; ml < ld_size; ml++) {
    const double share = out->letter_share[ml];
    rack_add_letter(&tile, (MachineLetter)ml);
    out->tile_value +=
        share * equity_to_double(klv_get_leave_value(klv, &tile));
    rack_take_letter(&tile, (MachineLetter)ml);
    out->tile_face_value +=
        share * equity_to_double(ld_get_score(ld, (MachineLetter)ml));
    if (ld_get_is_vowel(ld, (MachineLetter)ml)) {
      out->vowel_share += share;
    }
  }
}

void tui_bag_summary_fill_from_pool(const Rack *pool, int bag_tiles,
                                    const LetterDistribution *ld,
                                    const KLV *klv, TuiBagSummary *out) {
  memset(out, 0, sizeof(*out));
  const int pool_total = rack_get_total_letters(pool);
  if (bag_tiles <= 0 || pool_total < bag_tiles) {
    return;
  }
  const int ld_size = ld_get_size(ld);
  for (int ml = 0; ml < ld_size; ml++) {
    out->letter_share[ml] =
        (double)rack_get_letter(pool, (MachineLetter)ml) / (double)pool_total;
  }
  set_bag_measures(ld, klv, out);
  out->tiles = bag_tiles;
}

void tui_bag_summary_fill_full(const LetterDistribution *ld, const KLV *klv,
                               TuiBagSummary *out) {
  const int ld_size = ld_get_size(ld);
  Rack every_tile;
  rack_set_dist_size_and_reset(&every_tile, ld_size);
  for (int ml = 0; ml < ld_size; ml++) {
    rack_add_letters(&every_tile, (MachineLetter)ml,
                     ld_get_dist(ld, (MachineLetter)ml));
  }
  tui_bag_summary_fill_from_pool(
      &every_tile, rack_get_total_letters(&every_tile), ld, klv, out);
}

// Fills `out` for the bag the player on turn draws from after the move an
// inference was made from, given the expected letter counts of the `kept`
// tiles the opponent kept and of the `thrown` tiles an exchange threw back
// (none for a tile placement).
//
// The inference's unseen tiles are the opponent's rack before the move,
// less its tiles already known, and the bag as it then was. The opponent
// drew from that bag at random. So after a tile placement the bag is a
// random part of the unseen tiles they didn't keep. After an exchange it
// is the tiles thrown back, and a random part of the unseen tiles that
// were not on their rack: they drew before putting the old tiles in.
static void fill_inferred_bag(const InferenceResults *results,
                              const LetterDistribution *ld, const KLV *klv,
                              const double *kept_mean,
                              const double *thrown_mean, int kept, int thrown,
                              TuiBagSummary *out) {
  const Rack *pool = inference_results_get_bag_as_rack(results);
  const Rack *known_tiles =
      inference_results_get_target_known_unplayed_tiles(results);
  const int bag_before = rack_get_total_letters(pool) -
                         (kept + thrown - rack_get_total_letters(known_tiles));
  if (bag_before <= 0) {
    return;
  }
  int drawn = thrown;
  if (thrown == 0) {
    drawn = rack_get_total_letters(
        inference_results_get_target_played_tiles(results));
    if (drawn > bag_before) {
      drawn = bag_before;
    }
  }
  // An exchange puts back as many tiles as it draws.
  const int bag_tiles = bag_before - drawn + thrown;
  if (bag_tiles <= 0) {
    return;
  }
  const double undrawn_share =
      (double)(bag_before - drawn) / (double)bag_before;
  const int ld_size = ld_get_size(ld);
  for (int ml = 0; ml < ld_size; ml++) {
    // Expected count in the bag the opponent drew from: the unseen tiles
    // less those of their rack that were among them.
    const double bag_before_mean =
        (double)rack_get_letter(pool, (MachineLetter)ml) -
        (kept_mean[ml] + thrown_mean[ml] -
         (double)rack_get_letter(known_tiles, (MachineLetter)ml));
    // Rounding can leave a letter that is surely on the rack a hair below
    // none in the bag.
    out->letter_share[ml] =
        fmax(0.0, thrown_mean[ml] + bag_before_mean * undrawn_share) /
        (double)bag_tiles;
  }
  set_bag_measures(ld, klv, out);
  out->tiles = bag_tiles;
}

void tui_inference_summary_fill(InferenceResults *results,
                                const LetterDistribution *ld, const KLV *klv,
                                int target_player_idx, const char *after_move,
                                TuiInferenceSummary *out) {
  memset(out, 0, sizeof(*out));
  const Stat *leave_values =
      inference_results_get_equity_values(results, INFERENCE_TYPE_LEAVE);
  if (stat_get_num_samples(leave_values) == 0 ||
      stat_get_total_weight(leave_values) <= 0.0) {
    return;
  }
  out->target_player_idx = target_player_idx;
  (void)snprintf(out->after_move, sizeof(out->after_move), "%s", after_move);
  out->temperature =
      equity_to_double(inference_results_get_temperature(results));
  out->equity_margin =
      equity_to_double(inference_results_get_equity_margin(results));
  const double divergence =
      inference_results_get_divergence_from_draws(results);
  out->telegraphed_bits = divergence < 0.0 ? -1.0 : divergence / log(2.0);

  const int ld_size = ld_get_size(ld);
  // Every rack the inference weighed keeps the same number of tiles.
  double kept_mean[MAX_ALPHABET_SIZE] = {0.0};
  const int kept = (int)lround(
      get_letter_means(results, INFERENCE_TYPE_LEAVE, ld_size, kept_mean));
  fill_tiles(results, INFERENCE_TYPE_LEAVE, ld, klv,
             inference_results_get_target_known_unplayed_tiles(results),
             kept_mean, kept, &out->kept);
  double thrown_mean[MAX_ALPHABET_SIZE] = {0.0};
  const int exchanged =
      inference_results_get_target_number_of_tiles_exchanged(results);
  if (exchanged > 0) {
    (void)get_letter_means(results, INFERENCE_TYPE_EXCHANGED, ld_size,
                           thrown_mean);
    // Any of the rack's tiles may have been thrown back, so none of them is
    // known to have been.
    Rack no_known_tiles;
    rack_set_dist_size_and_reset(&no_known_tiles, ld_size);
    fill_tiles(results, INFERENCE_TYPE_EXCHANGED, ld, klv, &no_known_tiles,
               thrown_mean, exchanged, &out->thrown);
  }
  if (out->kept.count != kept || out->thrown.count != exchanged ||
      kept + exchanged == 0) {
    return;
  }
  fill_inferred_bag(results, ld, klv, kept_mean, thrown_mean, kept, exchanged,
                    &out->bag);
  out->valid = true;
}

// How far the inference moves a letter's chance of being among a group of
// tiles: the Kullback-Leibler divergence, in bits, of being there with
// probability `inferred` from being there with probability `random`.
static double presence_divergence_bits(double inferred, double random) {
  if (random <= 0.0 || random >= 1.0) {
    return 0.0;
  }
  double nats = 0.0;
  if (inferred > 0.0) {
    nats += inferred * log(inferred / random);
  }
  if (inferred < 1.0) {
    nats += (1.0 - inferred) * log((1.0 - inferred) / (1.0 - random));
  }
  return nats / log(2.0);
}

int tui_inference_tiles_letters(const TuiInferenceTiles *tiles, int ld_size,
                                int sign, int max_letters,
                                MachineLetter *letters) {
  double bits[MAX_ALPHABET_SIZE] = {0.0};
  for (int ml = 0; ml < ld_size; ml++) {
    const double inferred = tiles->letter_chance[ml];
    const double random = tiles->letter_chance_random[ml];
    if (sign * (inferred - random) > 0.0) {
      bits[ml] = presence_divergence_bits(inferred, random);
    }
  }
  int number_of_letters = 0;
  while (number_of_letters < max_letters) {
    int best_ml = -1;
    for (int ml = 0; ml < ld_size; ml++) {
      if (bits[ml] >= INFERENCE_LETTER_BITS_MIN &&
          (best_ml < 0 || bits[ml] > bits[best_ml])) {
        best_ml = ml;
      }
    }
    if (best_ml < 0) {
      break;
    }
    letters[number_of_letters] = (MachineLetter)best_ml;
    number_of_letters++;
    bits[best_ml] = 0.0;
  }
  return number_of_letters;
}

int tui_inference_summary_rows(const TuiInferenceSummary *summary, bool has_bag,
                               int max_rows,
                               bool shown[TUI_NUMBER_OF_INFERENCE_ROWS]) {
  const bool any_kept = summary != NULL && summary->kept.count > 0;
  const bool any_thrown = summary != NULL && summary->thrown.count > 0;
  shown[TUI_INFERENCE_ROW_HEADER] = any_kept || any_thrown;
  shown[TUI_INFERENCE_ROW_KEPT_LETTERS] = any_kept;
  shown[TUI_INFERENCE_ROW_KEPT_MEASURES] = any_kept;
  shown[TUI_INFERENCE_ROW_THROWN_LETTERS] = any_thrown;
  shown[TUI_INFERENCE_ROW_THROWN_MEASURES] = any_thrown;
  shown[TUI_INFERENCE_ROW_BAG] = has_bag;
  int number_of_rows = 0;
  for (int row_idx = 0; row_idx < TUI_NUMBER_OF_INFERENCE_ROWS; row_idx++) {
    number_of_rows += shown[row_idx] ? 1 : 0;
  }
  const tui_inference_row_t rows_to_drop[] = {TUI_INFERENCE_ROW_THROWN_MEASURES,
                                              TUI_INFERENCE_ROW_BAG,
                                              TUI_INFERENCE_ROW_THROWN_LETTERS};
  const int number_of_rows_to_drop =
      (int)(sizeof(rows_to_drop) / sizeof(rows_to_drop[0]));
  for (int drop_idx = 0;
       drop_idx < number_of_rows_to_drop && number_of_rows > max_rows;
       drop_idx++) {
    const tui_inference_row_t row = rows_to_drop[drop_idx];
    // The one row of a turn without an inference, or the one row about the
    // tiles of an exchange that kept none, stays.
    const bool droppable =
        (row == TUI_INFERENCE_ROW_BAG && (any_kept || any_thrown)) ||
        (row == TUI_INFERENCE_ROW_THROWN_LETTERS && any_kept) ||
        row == TUI_INFERENCE_ROW_THROWN_MEASURES;
    if (shown[row] && droppable) {
      shown[row] = false;
      number_of_rows--;
    }
  }
  if (number_of_rows > max_rows) {
    for (int row_idx = 0; row_idx < TUI_NUMBER_OF_INFERENCE_ROWS; row_idx++) {
      shown[row_idx] = false;
    }
    return 0;
  }
  return number_of_rows;
}
