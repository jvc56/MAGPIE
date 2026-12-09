#ifndef LAMC_COMMON_H
#define LAMC_COMMON_H

#include "../def/lamc_defs.h"
#include "../def/move_defs.h"
#include "../def/play_feature_defs.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/play_feature.h"
#include <stdbool.h>

// The parts both LAMC searches share: the depth 0 search (lamc.h) and the
// depth 1 search (rlamc.h, lamc=1). Each search keeps its own state and calls
// these on its own arrays. Where the two had grown apart, the helpers take
// the difference as an argument instead of choosing one (the way columns are
// standardized, whether distances are weighted).

// Generates every play of the player on turn in game into plays, with
// sort_type, and sorts them best first. Returns how many there are.
int lamc_generate_plays(const Game *game, MoveList *plays,
                        move_sort_t sort_type);

// The pass's equity is a sentinel below any play's, so it sorts last. A list
// filled to its capacity drops the play of lowest equity as each play past
// its capacity is generated, and the pass, generated last, is that play, so
// it takes the place of the last play. plays must hold at least one play.
void lamc_keep_pass(MoveList *plays);

// Standardizes count values, stride apart, to mean 0 and standard deviation
// 1 across them (the population's); a column whose standard deviation is
// below LAMC_MIN_COLUMN_STDEV becomes zeros.
void lamc_standardize(double *values, int stride, int count,
                      lamc_standardize_t method);

// The columns the active features take in the play embedding.
int lamc_embedding_num_columns(const bool *features);

// Embeds plays in the play embedding of the active features (see
// play_feature_registry.h), num_columns a row, every continuous column
// standardized across the plays by method. feature_ctx must have been
// initialized for the plays' position.
void lamc_embed_plays(PlayFeatureCtx *feature_ctx, const MoveList *plays,
                      const bool *features, int num_columns,
                      lamc_standardize_t method, double *embedding);

// Each play's static equity, standardized across plays by method, for the
// surrogate's prior mean.
void lamc_static_equity(const PlayFeatureCtx *feature_ctx,
                        const MoveList *plays, lamc_standardize_t method,
                        double *static_equity);

// Picks up to wanted of the count rows (num_columns each) into picks: the
// first num_seeds rows (at least 1), then each time the row farthest from
// those already picked, by squared distance, each column's difference
// multiplied by its column_weights entry if column_weights is not NULL.
// min_distance and picked are count-long scratch. Returns how many it picked.
int lamc_farthest_points(const double *rows, int count, int num_columns,
                         const double *column_weights, int wanted,
                         int num_seeds, double *min_distance, bool *picked,
                         int *picks);
// The same with the seeds given: the first num_seeds picks are seed_rows
// (distinct rows, at least num_seeds of them when count allows), or the first
// rows when seed_rows is NULL.
int lamc_farthest_points_seeded(const double *rows, int count, int num_columns,
                                const double *column_weights, int wanted,
                                const int *seed_rows, int num_seeds,
                                double *min_distance, bool *picked,
                                int *picks);

// Adds one play's samples (their count, sum and sum of squares) to a pooled
// estimate of the rollout variance, and returns their mean (0 without
// samples).
double lamc_pool_samples(double num_samples, double sum, double squares,
                         double *pooled_squares, double *pooled_dof);

// The pooled rollout variance, LAMC_DEFAULT_ROLLOUT_VARIANCE without any
// degrees of freedom, and at least LAMC_MIN_ROLLOUT_VARIANCE.
double lamc_pooled_rollout_variance(double pooled_squares, double pooled_dof);

// The surrogate's prior mean, a line in static equity: fit to the
// num_evaluated values (of the plays evaluated names, whose standardized
// static equity is in static_equity) by least squares weighted by each
// value's precision, 1 / noise. Static equity is evidence of a play's value,
// not against it, so the slope is at least 0: a negative slope, fit to the
// noise of a few samples, would rank the plays lowest by static equity best,
// and the search would sample and choose those. Least squares under that
// constraint gives a flat line at the weighted mean. Leaves the residuals in
// values.
void lamc_fit_prior_line(const double *static_equity, const int *evaluated,
                         const double *noise, int num_evaluated, double *values,
                         double *intercept, double *slope);

#endif
