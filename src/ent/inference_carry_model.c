#include "inference_carry_model.h"

#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../util/dense_linalg.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "equity.h"
#include "inference_carry_slot.h"
#include "klv.h"
#include "kwg.h"
#include "xoshiro.h"
#include <inttypes.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // A digit has 64 values, of which this many to either side of zero.
  CARRY_MODEL_LEVELS = 31,
  // A leave has at most this many terms: its tiles, its pairs, its value.
  CARRY_MODEL_MAX_FEATURES =
      (RACK_SIZE) + (((RACK_SIZE) * ((RACK_SIZE)-1)) / 2) + 1,
  // The fit takes a sample of about this many leaves, or all if there are
  // fewer. More makes no difference to speak of.
  CARRY_MODEL_SAMPLE_SIZE = 4096,
  CARRY_MODEL_MAX_STEPS = 10,
  CARRY_MODEL_MAX_HALVINGS = 12,
  CARRY_MODEL_NUM_FIELDS = 10,
};

// The share of the sample drawn by the table's own weights. The rest is by the
// draws alone, for the leaves that the play speaks against.
#define CARRY_MODEL_POSTERIOR_SHARE 0.7
// Keeps the terms of tiles that the table rules out finite.
#define CARRY_MODEL_RIDGE 1e-4
// A step expected to gain less than this, in nats, is not worth its time.
#define CARRY_MODEL_MIN_GAIN 1e-4
#define CARRY_MODEL_MAX_TERM 8.0
#define CARRY_MODEL_MAX_NUMBER 1e4

static const char *const CARRY_MODEL_HEADER = "carry1";
static const char *const HEX_DIGITS = "0123456789abcdef";
static const char *const CARRY_MODEL_DIGITS =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

// A leave of the walk below, with its tiles in ascending order.
typedef struct CarryModelLeave {
  uint32_t index;
  const MachineLetter *tiles;
  double draws;
} CarryModelLeave;

typedef void (*carry_model_visit_t)(const CarryModelLeave *leave, void *data);

// A walk of the KLV's leaves of tiles_kept tiles that the pool has, which
// finds the index of each on the way.
typedef struct CarryModelWalk {
  const KLV *klv;
  int tiles_kept;
  int pool[MAX_ALPHABET_SIZE];
  MachineLetter tiles[RACK_SIZE];
  carry_model_visit_t visit;
  void *data;
} CarryModelWalk;

static void walk_leaves_from(CarryModelWalk *walk, uint32_t node_index,
                             uint32_t word_index, int num_tiles, int num_same,
                             double draws) {
  const KLV *klv = walk->klv;
  const KWG *kwg = klv_get_kwg(klv);
  while (node_index != 0) {
    const uint32_t node = kwg_node(kwg, node_index);
    const MachineLetter ml = (MachineLetter)kwg_node_tile(node);
    if (ml < MAX_ALPHABET_SIZE && walk->pool[ml] > 0) {
      const int same =
          num_tiles > 0 && walk->tiles[num_tiles - 1] == ml ? num_same + 1 : 1;
      const double tile_draws = draws * walk->pool[ml] / same;
      walk->tiles[num_tiles] = ml;
      if (num_tiles + 1 < walk->tiles_kept) {
        walk->pool[ml]--;
        walk_leaves_from(walk, kwg_node_arc_index(node), word_index + 1,
                         num_tiles + 1, same, tile_draws);
        walk->pool[ml]++;
      } else if (kwg_node_accepts(node)) {
        const CarryModelLeave leave = {
            .index = word_index, .tiles = walk->tiles, .draws = tile_draws};
        walk->visit(&leave, walk->data);
      }
    }
    if (kwg_node_is_end(node)) {
      return;
    }
    word_index +=
        klv->word_counts[node_index] - klv->word_counts[node_index + 1];
    node_index++;
  }
}

static void walk_leaves(const KLV *klv, int tiles_kept, const int *pool,
                        int ld_size, carry_model_visit_t visit, void *data) {
  CarryModelWalk walk = {
      .klv = klv, .tiles_kept = tiles_kept, .visit = visit, .data = data};
  memcpy(walk.pool, pool, sizeof(int) * (size_t)ld_size);
  walk_leaves_from(&walk, klv_get_root_node_index(klv), 0, 0, 0, 1.0);
}

static double get_leave_points(const KLV *klv, uint32_t leave_index) {
  return equity_to_double(klv_get_indexed_leave_value(klv, leave_index));
}

// The logarithm of the model's weight.
static double get_log_weight(const InferenceCarryModel *model, const KLV *klv,
                             const CarryModelLeave *leave) {
  int tile_levels = 0;
  int pair_levels = 0;
  for (int second = 0; second < model->tiles_kept; second++) {
    const MachineLetter ml = leave->tiles[second];
    tile_levels += model->tile[ml];
    for (int first = 0; first < second; first++) {
      pair_levels += model->pair[leave->tiles[first]][ml];
    }
  }
  return model->intercept + (model->tile_step * tile_levels) +
         (model->pair_step * pair_levels) +
         (model->leave_value * get_leave_points(klv, leave->index));
}

typedef struct FillData {
  const InferenceCarryModel *model;
  const KLV *klv;
  InferenceCarrySlot *table;
  // Of the model's weights over the ways to draw them.
  double total_weight;
  double total_draws;
} FillData;

static void fill_leave(const CarryModelLeave *leave, void *data) {
  const FillData *fill = (const FillData *)data;
  inference_carry_slot_store(
      &fill->table[leave->index],
      (float)exp(get_log_weight(fill->model, fill->klv, leave)));
}

void inference_carry_model_fill(const InferenceCarryModel *model,
                                const KLV *klv, InferenceCarrySlot *table) {
  FillData fill = {.model = model, .klv = klv, .table = table};
  walk_leaves(klv, model->tiles_kept, model->pool, model->ld_size, fill_leave,
              &fill);
}

static void total_leave(const CarryModelLeave *leave, void *data) {
  FillData *fill = (FillData *)data;
  fill->total_weight +=
      leave->draws * exp(get_log_weight(fill->model, fill->klv, leave));
  fill->total_draws += leave->draws;
}

// The fit

typedef struct CarrySampleLeave {
  // What the leave stands for in the sample of the table's leaves, and in that
  // of the ways to draw them.
  double posterior;
  double prior;
  int num_features;
  int features[CARRY_MODEL_MAX_FEATURES];
  double values[CARRY_MODEL_MAX_FEATURES];
} CarrySampleLeave;

typedef struct CarryFit {
  const InferenceCarrySlot *table;
  const KLV *klv;
  int tiles_kept;
  XoshiroPRNG *prng;
  int num_leaves;
  double total_posterior;
  double total_prior;
  CarrySampleLeave *leaves;
  int num_sampled;
  double sampled_posterior;
  int capacity;
  // The features are the terms of the tiles in the pool, then those of their
  // pairs, and then the leave's value.
  int num_pool_tiles;
  int num_features;
  MachineLetter pool_tiles[MAX_ALPHABET_SIZE];
  int pool_tile_indexes[MAX_ALPHABET_SIZE];
  double *terms;
} CarryFit;

// first <= second, both indexes of tiles in the pool.
static int get_pair_feature(const CarryFit *fit, int first, int second) {
  return fit->num_pool_tiles + (first * fit->num_pool_tiles) -
         ((first * (first - 1)) / 2) + (second - first);
}

static void count_leave(const CarryModelLeave *leave, void *data) {
  CarryFit *fit = (CarryFit *)data;
  fit->num_leaves++;
  fit->total_posterior += leave->draws * (double)inference_carry_slot_load(
                                             &fit->table[leave->index]);
  fit->total_prior += leave->draws;
}

static void add_feature(CarrySampleLeave *sampled, int feature, double value) {
  for (int idx = 0; idx < sampled->num_features; idx++) {
    if (sampled->features[idx] == feature) {
      sampled->values[idx] += value;
      return;
    }
  }
  sampled->features[sampled->num_features] = feature;
  sampled->values[sampled->num_features++] = value;
}

static void sample_leave(const CarryModelLeave *leave, void *data) {
  CarryFit *fit = (CarryFit *)data;
  double posterior =
      leave->draws *
      (double)inference_carry_slot_load(&fit->table[leave->index]) /
      fit->total_posterior;
  double prior = leave->draws / fit->total_prior;
  if (fit->num_leaves > CARRY_MODEL_SAMPLE_SIZE) {
    const double chance =
        CARRY_MODEL_SAMPLE_SIZE * ((CARRY_MODEL_POSTERIOR_SHARE * posterior) +
                                   ((1 - CARRY_MODEL_POSTERIOR_SHARE) * prior));
    if (chance < 1) {
      const double drawn =
          (double)prng_get_random_number(fit->prng, UINT32_MAX) / UINT32_MAX;
      if (drawn >= chance) {
        return;
      }
      posterior /= chance;
      prior /= chance;
    }
  }
  if (fit->num_sampled == fit->capacity) {
    fit->capacity *= 2;
    fit->leaves = realloc_or_die(fit->leaves, sizeof(CarrySampleLeave) *
                                                  (size_t)fit->capacity);
  }
  CarrySampleLeave *sampled = &fit->leaves[fit->num_sampled++];
  sampled->posterior = posterior;
  sampled->prior = prior;
  fit->sampled_posterior += posterior;
  sampled->num_features = 0;
  for (int second = 0; second < fit->tiles_kept; second++) {
    const int second_index = fit->pool_tile_indexes[leave->tiles[second]];
    add_feature(sampled, second_index, 1);
    for (int first = 0; first < second; first++) {
      add_feature(sampled,
                  get_pair_feature(fit,
                                   fit->pool_tile_indexes[leave->tiles[first]],
                                   second_index),
                  1);
    }
  }
  // As the value of a leave of points, not of thousandths, its square is of
  // the size of the other features'.
  add_feature(sampled, fit->num_features - 1,
              get_leave_points(fit->klv, leave->index));
}

static double get_sampled_log_weight(const CarrySampleLeave *leave,
                                     const double *terms) {
  double log_weight = 0;
  for (int idx = 0; idx < leave->num_features; idx++) {
    log_weight += terms[leave->features[idx]] * leave->values[idx];
  }
  return log_weight;
}

// How far the terms' leaves are from the table's, less a constant, with the
// ridge. Writes the terms' share for each leave to shares.
static double get_divergence(const CarryFit *fit, const double *terms,
                             const double *means, double *shares) {
  double total = 0;
  for (int leave_idx = 0; leave_idx < fit->num_sampled; leave_idx++) {
    const CarrySampleLeave *leave = &fit->leaves[leave_idx];
    shares[leave_idx] =
        leave->prior * exp(get_sampled_log_weight(leave, terms));
    total += shares[leave_idx];
  }
  double divergence = log(total);
  for (int leave_idx = 0; leave_idx < fit->num_sampled; leave_idx++) {
    shares[leave_idx] /= total;
  }
  for (int feature = 0; feature < fit->num_features; feature++) {
    divergence += terms[feature] *
                  ((CARRY_MODEL_RIDGE / 2 * terms[feature]) - means[feature]);
  }
  return divergence;
}

// Writes the gradient of the gain, and the lower triangle of the matrix of the
// second derivatives of the loss: the features' covariance under shares.
static void get_derivatives(const CarryFit *fit, const double *means,
                            const double *shares, double *gradient,
                            double *hessian) {
  const int dim = fit->num_features;
  double *share_means = calloc_or_die((size_t)dim, sizeof(double));
  memset(hessian, 0, sizeof(double) * (size_t)dim * (size_t)dim);
  for (int leave_idx = 0; leave_idx < fit->num_sampled; leave_idx++) {
    const CarrySampleLeave *leave = &fit->leaves[leave_idx];
    for (int row_idx = 0; row_idx < leave->num_features; row_idx++) {
      const int row = leave->features[row_idx];
      const double weighted = shares[leave_idx] * leave->values[row_idx];
      share_means[row] += weighted;
      double *hessian_row = &hessian[(ptrdiff_t)row * dim];
      for (int col_idx = 0; col_idx < leave->num_features; col_idx++) {
        hessian_row[leave->features[col_idx]] +=
            weighted * leave->values[col_idx];
      }
    }
  }
  for (int row = 0; row < dim; row++) {
    double *hessian_row = &hessian[(ptrdiff_t)row * dim];
    for (int col = 0; col <= row; col++) {
      hessian_row[col] -= share_means[row] * share_means[col];
    }
    hessian_row[row] += CARRY_MODEL_RIDGE;
    gradient[row] =
        means[row] - share_means[row] - (CARRY_MODEL_RIDGE * fit->terms[row]);
  }
  free(share_means);
}

// Newton's method. The loss is convex, so a step that is halved until it gains
// something always gets there.
static void fit_terms(CarryFit *fit) {
  const size_t dim = (size_t)fit->num_features;
  double *means = calloc_or_die(dim, sizeof(double));
  for (int leave_idx = 0; leave_idx < fit->num_sampled; leave_idx++) {
    const CarrySampleLeave *leave = &fit->leaves[leave_idx];
    for (int idx = 0; idx < leave->num_features; idx++) {
      means[leave->features[idx]] += leave->posterior * leave->values[idx];
    }
  }
  // What a sample stands for comes to about 1, and the terms are far off unless
  // it is 1.
  for (size_t feature = 0; feature < dim; feature++) {
    means[feature] /= fit->sampled_posterior;
  }
  double *shares = malloc_or_die(sizeof(double) * (size_t)fit->num_sampled);
  double *step = malloc_or_die(sizeof(double) * dim);
  double *gradient = malloc_or_die(sizeof(double) * dim);
  double *next_terms = malloc_or_die(sizeof(double) * dim);
  double *hessian = malloc_or_die(sizeof(double) * dim * dim);
  double divergence = get_divergence(fit, fit->terms, means, shares);
  bool is_improving = true;
  for (int step_idx = 0; step_idx < CARRY_MODEL_MAX_STEPS && is_improving;
       step_idx++) {
    get_derivatives(fit, means, shares, gradient, hessian);
    if (!dense_cholesky(hessian, (int)dim)) {
      break;
    }
    dense_forward_solve(hessian, (int)dim, gradient, step);
    dense_backward_solve(hessian, (int)dim, step, step);
    double slope = 0;
    for (size_t feature = 0; feature < dim; feature++) {
      slope += step[feature] * gradient[feature];
    }
    is_improving = false;
    if (slope / 2 < CARRY_MODEL_MIN_GAIN) {
      break;
    }
    double length = 1;
    for (int halving = 0; halving < CARRY_MODEL_MAX_HALVINGS && !is_improving;
         halving++) {
      for (size_t feature = 0; feature < dim; feature++) {
        next_terms[feature] = fit->terms[feature] + (length * step[feature]);
      }
      const double next_divergence =
          get_divergence(fit, next_terms, means, shares);
      if (next_divergence <= divergence - (1e-4 * length * slope)) {
        divergence = next_divergence;
        memcpy(fit->terms, next_terms, sizeof(double) * dim);
        is_improving = true;
      }
      length /= 2;
    }
  }
  free(hessian);
  free(next_terms);
  free(gradient);
  free(step);
  free(shares);
  free(means);
}

// The step at which the largest of the terms is CARRY_MODEL_LEVELS of them.
static double get_step(const double *terms, int num_terms) {
  double largest = 0;
  for (int idx = 0; idx < num_terms; idx++) {
    largest = fmax(largest, fabs(terms[idx]));
  }
  return fmin(largest, CARRY_MODEL_MAX_TERM) / CARRY_MODEL_LEVELS;
}

static int get_level(double term, double step) {
  if (step <= 0) {
    return 0;
  }
  const long level = lround(term / step);
  if (level > CARRY_MODEL_LEVELS) {
    return CARRY_MODEL_LEVELS;
  }
  return level < -CARRY_MODEL_LEVELS ? -CARRY_MODEL_LEVELS : (int)level;
}

static void set_model_terms(const CarryFit *fit, InferenceCarryModel *model) {
  const int num_tiles = fit->num_pool_tiles;
  const int value_feature = fit->num_features - 1;
  model->leave_value = fit->terms[value_feature];
  model->tile_step = get_step(fit->terms, num_tiles);
  model->pair_step =
      get_step(&fit->terms[num_tiles], value_feature - num_tiles);
  for (int first = 0; first < num_tiles; first++) {
    const MachineLetter first_ml = fit->pool_tiles[first];
    model->tile[first_ml] = get_level(fit->terms[first], model->tile_step);
    for (int second = first; second < num_tiles; second++) {
      model->pair[first_ml][fit->pool_tiles[second]] = get_level(
          fit->terms[get_pair_feature(fit, first, second)], model->pair_step);
    }
  }
}

bool inference_carry_model_fit(const InferenceCarrySlot *table, const KLV *klv,
                               int tiles_kept, const int *pool, int ld_size,
                               uint64_t shared_key,
                               InferenceCarryModel *model) {
  if (tiles_kept <= 0 || tiles_kept >= (RACK_SIZE)) {
    return false;
  }
  *model = (InferenceCarryModel){
      .shared_key = shared_key, .tiles_kept = tiles_kept, .ld_size = ld_size};
  memcpy(model->pool, pool, sizeof(int) * (size_t)ld_size);
  CarryFit fit = {.table = table, .klv = klv, .tiles_kept = tiles_kept};
  walk_leaves(klv, tiles_kept, pool, ld_size, count_leave, &fit);
  if (!(fit.total_posterior > 0)) {
    return false;
  }
  for (int ml = 0; ml < ld_size; ml++) {
    if (pool[ml] > 0) {
      fit.pool_tile_indexes[ml] = fit.num_pool_tiles;
      fit.pool_tiles[fit.num_pool_tiles++] = (MachineLetter)ml;
    }
  }
  fit.num_features = fit.num_pool_tiles +
                     ((fit.num_pool_tiles * (fit.num_pool_tiles + 1)) / 2) + 1;
  fit.capacity = CARRY_MODEL_SAMPLE_SIZE;
  fit.leaves = malloc_or_die(sizeof(CarrySampleLeave) * (size_t)fit.capacity);
  fit.terms = calloc_or_die((size_t)fit.num_features, sizeof(double));
  fit.prng = prng_create(shared_key);
  walk_leaves(klv, tiles_kept, pool, ld_size, sample_leave, &fit);
  prng_destroy(fit.prng);
  if (fit.sampled_posterior > 0) {
    fit_terms(&fit);
  }
  set_model_terms(&fit, model);
  free(fit.terms);
  free(fit.leaves);
  FillData totals = {.model = model, .klv = klv};
  walk_leaves(klv, tiles_kept, pool, ld_size, total_leave, &totals);
  model->intercept = -log(totals.total_weight / totals.total_draws);
  return isfinite(model->intercept) != 0;
}

// Text

static void add_digit(StringBuilder *sb, int value) {
  string_builder_add_char(sb, CARRY_MODEL_DIGITS[value]);
}

static bool has_pair(const InferenceCarryModel *model, int first, int second) {
  return model->pool[first] > (first == second ? 1 : 0) &&
         model->pool[second] > 0;
}

void string_builder_add_inference_carry_model(
    StringBuilder *sb, const InferenceCarryModel *model) {
  string_builder_add_formatted_string(
      sb, "%s %016" PRIx64 " %d %.6g %.6g %.6g %.6g ", CARRY_MODEL_HEADER,
      model->shared_key, model->tiles_kept, model->intercept,
      model->leave_value, model->tile_step, model->pair_step);
  for (int ml = 0; ml < model->ld_size; ml++) {
    add_digit(sb, model->pool[ml]);
  }
  string_builder_add_char(sb, ' ');
  for (int ml = 0; ml < model->ld_size; ml++) {
    if (model->pool[ml] > 0) {
      add_digit(sb, model->tile[ml] + CARRY_MODEL_LEVELS);
    }
  }
  string_builder_add_char(sb, ' ');
  for (int first = 0; first < model->ld_size; first++) {
    for (int second = first; second < model->ld_size; second++) {
      if (has_pair(model, first, second)) {
        add_digit(sb, model->pair[first][second] + CARRY_MODEL_LEVELS);
      }
    }
  }
}

static int get_digit(char c) {
  const char *digit = c == '\0' ? NULL : strchr(CARRY_MODEL_DIGITS, c);
  return digit ? (int)(digit - CARRY_MODEL_DIGITS) : -1;
}

// Whether the digit is one of a term, which it reads.
static bool read_level(char c, int *level) {
  *level = get_digit(c) - CARRY_MODEL_LEVELS;
  return *level >= -CARRY_MODEL_LEVELS && *level <= CARRY_MODEL_LEVELS;
}

static bool read_number(const char *text, double limit, double *number) {
  ErrorStack *error_stack = error_stack_create();
  *number = string_to_double(text, error_stack);
  const bool is_number = error_stack_is_empty(error_stack);
  error_stack_destroy(error_stack);
  return is_number && isfinite(*number) && fabs(*number) <= limit;
}

static bool read_key(const char *text, uint64_t *key) {
  *key = 0;
  int length = 0;
  for (; text[length] != '\0'; length++) {
    const char *digit = strchr(HEX_DIGITS, text[length]);
    if (!digit || length == 16) {
      return false;
    }
    *key = (*key << 4) | (uint64_t)(digit - HEX_DIGITS);
  }
  return length == 16;
}

static bool read_terms(const char *tiles, const char *pairs,
                       InferenceCarryModel *model) {
  for (int first = 0; first < model->ld_size; first++) {
    if (model->pool[first] > 0 && !read_level(*tiles++, &model->tile[first])) {
      return false;
    }
    for (int second = first; second < model->ld_size; second++) {
      if (has_pair(model, first, second) &&
          !read_level(*pairs++, &model->pair[first][second])) {
        return false;
      }
    }
  }
  return *tiles == '\0' && *pairs == '\0';
}

static bool read_fields(const StringSplitter *fields,
                        InferenceCarryModel *model) {
  if (string_splitter_get_number_of_items(fields) != CARRY_MODEL_NUM_FIELDS ||
      !strings_equal(string_splitter_get_item(fields, 0), CARRY_MODEL_HEADER)) {
    return false;
  }
  const char *tiles_kept = string_splitter_get_item(fields, 2);
  const char *pool = string_splitter_get_item(fields, 7);
  if (strlen(tiles_kept) != 1 || strlen(pool) != (size_t)model->ld_size) {
    return false;
  }
  model->tiles_kept = tiles_kept[0] - '0';
  for (int ml = 0; ml < model->ld_size; ml++) {
    model->pool[ml] = get_digit(pool[ml]);
    if (model->pool[ml] < 0) {
      return false;
    }
  }
  return model->tiles_kept > 0 && model->tiles_kept < (RACK_SIZE) &&
         read_key(string_splitter_get_item(fields, 1), &model->shared_key) &&
         read_number(string_splitter_get_item(fields, 3),
                     CARRY_MODEL_MAX_NUMBER, &model->intercept) &&
         read_number(string_splitter_get_item(fields, 4),
                     CARRY_MODEL_MAX_NUMBER, &model->leave_value) &&
         read_number(string_splitter_get_item(fields, 5), CARRY_MODEL_MAX_TERM,
                     &model->tile_step) &&
         read_number(string_splitter_get_item(fields, 6), CARRY_MODEL_MAX_TERM,
                     &model->pair_step) &&
         read_terms(string_splitter_get_item(fields, 8),
                    string_splitter_get_item(fields, 9), model);
}

bool inference_carry_model_parse(const char *text, int ld_size,
                                 InferenceCarryModel *model) {
  *model = (InferenceCarryModel){.ld_size = ld_size};
  StringSplitter *fields = split_string(text, ' ', false);
  const bool is_read = read_fields(fields, model);
  string_splitter_destroy(fields);
  return is_read;
}
