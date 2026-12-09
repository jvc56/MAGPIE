#include "lamc_common.h"

#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/lamc_defs.h"
#include "../def/move_defs.h"
#include "../def/play_feature_defs.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/play_feature.h"
#include "move_gen.h"
#include "play_feature_registry.h"
#include <math.h>
#include <stdbool.h>
#include <stddef.h>

int lamc_generate_plays(const Game *game, MoveList *plays,
                        const move_sort_t sort_type) {
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = plays,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = sort_type,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(plays);
  return move_list_get_count(plays);
}

void lamc_keep_pass(MoveList *plays) {
  const int count = move_list_get_count(plays);
  const Move *last = move_list_get_move(plays, count - 1);
  if (move_get_type(last) != GAME_EVENT_PASS) {
    move_set_as_pass(plays->moves[count - 1]);
  }
}

void lamc_standardize(double *values, const int stride, const int count,
                      const lamc_standardize_t method) {
  double mean = 0.0;
  double stdev = 0.0;
  if (method == LAMC_STANDARDIZE_TWO_PASS) {
    double sum = 0.0;
    for (int value_idx = 0; value_idx < count; value_idx++) {
      sum += values[(ptrdiff_t)value_idx * stride];
    }
    mean = sum / count;
    double squares = 0.0;
    for (int value_idx = 0; value_idx < count; value_idx++) {
      const double diff = values[(ptrdiff_t)value_idx * stride] - mean;
      squares += diff * diff;
    }
    stdev = sqrt(squares / count);
  } else {
    double sum = 0.0;
    double squares = 0.0;
    for (int value_idx = 0; value_idx < count; value_idx++) {
      const double value = values[(ptrdiff_t)value_idx * stride];
      sum += value;
      squares += value * value;
    }
    mean = sum / count;
    const double variance = squares / count - mean * mean;
    stdev = variance > 0.0 ? sqrt(variance) : 0.0;
  }
  for (int value_idx = 0; value_idx < count; value_idx++) {
    double *value = values + (ptrdiff_t)value_idx * stride;
    *value = stdev < LAMC_MIN_COLUMN_STDEV ? 0.0 : (*value - mean) / stdev;
  }
}

int lamc_embedding_num_columns(const bool *features) {
  int num_columns = 0;
  for (int feature_idx = 0; feature_idx < NUMBER_OF_PLAY_FEATURES;
       feature_idx++) {
    if (features[feature_idx]) {
      num_columns += play_feature_get_num_columns((play_feature_t)feature_idx);
    }
  }
  return num_columns;
}

void lamc_embed_plays(PlayFeatureCtx *feature_ctx, const MoveList *plays,
                      const bool *features, const int num_columns,
                      const lamc_standardize_t method, double *embedding) {
  const int count = move_list_get_count(plays);
  int column = 0;
  for (int feature_idx = 0; feature_idx < NUMBER_OF_PLAY_FEATURES;
       feature_idx++) {
    if (!features[feature_idx]) {
      continue;
    }
    const play_feature_t feature = (play_feature_t)feature_idx;
    play_feature_prepare(feature, feature_ctx);
    play_feature_extract(feature, feature_ctx, plays, num_columns,
                         embedding + column);
    const int feature_columns = play_feature_get_num_columns(feature);
    if (play_feature_get_kind(feature) == PLAY_FEATURE_KIND_CONTINUOUS) {
      for (int offset = 0; offset < feature_columns; offset++) {
        lamc_standardize(embedding + column + offset, num_columns, count,
                         method);
      }
    }
    column += feature_columns;
  }
}

void lamc_static_equity(const PlayFeatureCtx *feature_ctx,
                        const MoveList *plays, const lamc_standardize_t method,
                        double *static_equity) {
  play_feature_extract(PLAY_FEATURE_EQUITY, feature_ctx, plays, 1,
                       static_equity);
  lamc_standardize(static_equity, 1, move_list_get_count(plays), method);
}

// The squared distance between two rows, each column's difference weighted
// by column_weights unless it is NULL.
static double lamc_distance_squared(const double *first_row,
                                    const double *second_row,
                                    const int num_columns,
                                    const double *column_weights) {
  double distance = 0.0;
  for (int column = 0; column < num_columns; column++) {
    double diff = first_row[column] - second_row[column];
    if (column_weights != NULL) {
      diff *= column_weights[column];
    }
    distance += diff * diff;
  }
  return distance;
}

int lamc_farthest_points(const double *rows, const int count,
                         const int num_columns, const double *column_weights,
                         const int wanted, int num_seeds, double *min_distance,
                         bool *picked, int *picks) {
  return lamc_farthest_points_seeded(rows, count, num_columns, column_weights,
                                     wanted, NULL, num_seeds, min_distance,
                                     picked, picks);
}

int lamc_farthest_points_seeded(const double *rows, const int count,
                                const int num_columns,
                                const double *column_weights, const int wanted,
                                const int *seed_rows, int num_seeds,
                                double *min_distance, bool *picked,
                                int *picks) {
  if (num_seeds < 1) {
    num_seeds = 1;
  }
  for (int row_idx = 0; row_idx < count; row_idx++) {
    min_distance[row_idx] = INFINITY;
    picked[row_idx] = false;
  }
  int num_picks = 0;
  for (int pick_idx = 0; pick_idx < wanted && pick_idx < count; pick_idx++) {
    int chosen = seed_rows != NULL && pick_idx < num_seeds ? seed_rows[pick_idx]
                                                           : pick_idx;
    if (pick_idx >= num_seeds) {
      double farthest = -1.0;
      for (int row_idx = 0; row_idx < count; row_idx++) {
        if (!picked[row_idx] && min_distance[row_idx] > farthest) {
          farthest = min_distance[row_idx];
          chosen = row_idx;
        }
      }
    }
    picked[chosen] = true;
    picks[num_picks++] = chosen;
    const double *chosen_row = rows + (ptrdiff_t)chosen * num_columns;
    for (int row_idx = 0; row_idx < count; row_idx++) {
      const double distance =
          lamc_distance_squared(rows + (ptrdiff_t)row_idx * num_columns,
                                chosen_row, num_columns, column_weights);
      if (distance < min_distance[row_idx]) {
        min_distance[row_idx] = distance;
      }
    }
  }
  return num_picks;
}

double lamc_pool_samples(const double num_samples, const double sum,
                         const double squares, double *pooled_squares,
                         double *pooled_dof) {
  const double mean = num_samples > 0 ? sum / num_samples : 0.0;
  if (num_samples > 1) {
    const double variance =
        (squares / num_samples - mean * mean) * num_samples / (num_samples - 1);
    *pooled_squares += (variance > 0 ? variance : 0.0) * (num_samples - 1);
    *pooled_dof += num_samples - 1;
  }
  return mean;
}

double lamc_pooled_rollout_variance(const double pooled_squares,
                                    const double pooled_dof) {
  const double variance = pooled_dof > 0 ? pooled_squares / pooled_dof
                                         : LAMC_DEFAULT_ROLLOUT_VARIANCE;
  return variance < LAMC_MIN_ROLLOUT_VARIANCE ? LAMC_MIN_ROLLOUT_VARIANCE
                                              : variance;
}

void lamc_fit_prior_line(const double *static_equity, const int *evaluated,
                         const double *noise, const int num_evaluated,
                         double *values, double *intercept, double *slope) {
  double weight_sum = 0.0;
  double equity_sum = 0.0;
  double value_sum = 0.0;
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    const double weight = 1.0 / noise[eval_idx];
    weight_sum += weight;
    equity_sum += weight * static_equity[evaluated[eval_idx]];
    value_sum += weight * values[eval_idx];
  }
  // No play is evaluated only when a time limit ran out before the first
  // sample: the line is then 0, as the surrogate's prior is.
  const double equity_mean = weight_sum > 0.0 ? equity_sum / weight_sum : 0.0;
  const double value_mean = weight_sum > 0.0 ? value_sum / weight_sum : 0.0;
  double covariance = 0.0;
  double variance = 0.0;
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    const double weight = 1.0 / noise[eval_idx];
    const double equity_diff = static_equity[evaluated[eval_idx]] - equity_mean;
    covariance += weight * equity_diff * (values[eval_idx] - value_mean);
    variance += weight * equity_diff * equity_diff;
  }
  *slope = variance > 0.0 && covariance > 0.0 ? covariance / variance : 0.0;
  *intercept = value_mean - *slope * equity_mean;
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    values[eval_idx] -=
        *intercept + *slope * static_equity[evaluated[eval_idx]];
  }
}
