#include "bingo_split.h"

#include "../ent/rack_value_table.h"
#include "../util/io_util.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// What bingos add to a turn's expected best play on a board, fitted to the
// board's window totals over census boards, and its mean over them.
#define BINGO_SPLIT_FIT_CONSTANT 2.5733
#define BINGO_SPLIT_FIT_SEVENS 1.1257
#define BINGO_SPLIT_FIT_EIGHTS (-0.0331)
#define BINGO_SPLIT_FIT_MULTIPLIER 0.0946
#define BINGO_SPLIT_FIT_MEAN 5.26
#define BINGO_SPLIT_MAX_WEIGHT 3.0

enum {
  BINGO_SPLIT_DEFAULT_TOP_K = 15,
  BINGO_SPLIT_DEFAULT_WINDOW = 5,
};

#define BINGO_SPLIT_TREND_CONSTANT 3.5604
#define BINGO_SPLIT_TREND_BAG 0.04908

static RackValueTable *bingo_split_values = NULL;
static RackValueTable *bingo_split_slopes[2] = {NULL, NULL};
static bool bingo_split_lags[2] = {false, false};
static bool bingo_split_revalues[2] = {false, false};
static double bingo_split_lambda = 1.0;
static int bingo_split_top_k = BINGO_SPLIT_DEFAULT_TOP_K;
static double bingo_split_window = BINGO_SPLIT_DEFAULT_WINDOW;
static bool bingo_split_loaded = false;

static const char *bingo_split_env(const char *name) {
  const char *value = getenv(name);
  return value != NULL && value[0] != '\0' ? value : NULL;
}

void bingo_split_init(const char *data_paths, ErrorStack *error_stack) {
  if (bingo_split_loaded) {
    return;
  }
  bingo_split_loaded = true;
  const char *name = bingo_split_env("MAGPIE_SPLIT_NOB");
  const char *sens = bingo_split_env("MAGPIE_SPLIT_SENS");
  if (name == NULL && sens == NULL) {
    return;
  }
  if (sens != NULL) {
    char closed_name[256];
    char open_name[256];
    snprintf(closed_name, sizeof(closed_name), "%s_sens_closed", sens);
    snprintf(open_name, sizeof(open_name), "%s_sens_open", sens);
    bingo_split_slopes[0] =
        rack_value_table_create(data_paths, closed_name, false, error_stack);
    if (bingo_split_slopes[0] == NULL) {
      return;
    }
    bingo_split_slopes[1] =
        rack_value_table_create(data_paths, open_name, false, error_stack);
    if (bingo_split_slopes[1] == NULL) {
      return;
    }
  } else {
    bingo_split_values =
        rack_value_table_create(data_paths, name, false, error_stack);
    if (bingo_split_values == NULL) {
      return;
    }
  }
  const char *lag = bingo_split_env("MAGPIE_SPLIT_LAG");
  const char *post = bingo_split_env("MAGPIE_SPLIT_POST");
  for (int player_index = 0; player_index < 2; player_index++) {
    const char digit = (char)('0' + player_index);
    bingo_split_lags[player_index] = lag != NULL && strchr(lag, digit) != NULL;
    bingo_split_revalues[player_index] =
        post != NULL && strchr(post, digit) != NULL;
  }
  const char *lambda = bingo_split_env("MAGPIE_SPLIT_LAMBDA");
  if (lambda != NULL) {
    bingo_split_lambda = strtod(lambda, NULL);
  }
  const char *top_k = bingo_split_env("MAGPIE_SPLIT_K");
  if (top_k != NULL) {
    bingo_split_top_k = (int)strtol(top_k, NULL, 10);
  }
  const char *window = bingo_split_env("MAGPIE_SPLIT_WINDOW");
  if (window != NULL) {
    bingo_split_window = strtod(window, NULL);
  }
}

const RackValueTable *bingo_split_get_no_bingo_values(void) {
  return bingo_split_values;
}

bool bingo_split_player_lags(int player_index) {
  return bingo_split_lags[player_index];
}

bool bingo_split_player_revalues(int player_index) {
  return bingo_split_revalues[player_index];
}

const RackValueTable *bingo_split_get_slopes(bool open) {
  return bingo_split_slopes[open ? 1 : 0];
}

double bingo_split_get_lambda(void) { return bingo_split_lambda; }

double bingo_split_openness_of(double playable_sevens, double playable_eights,
                               double playable_times_multiplier,
                               int bag_tiles) {
  return BINGO_SPLIT_FIT_CONSTANT + BINGO_SPLIT_FIT_SEVENS * playable_sevens +
         BINGO_SPLIT_FIT_EIGHTS * playable_eights +
         BINGO_SPLIT_FIT_MULTIPLIER * playable_times_multiplier -
         (BINGO_SPLIT_TREND_CONSTANT +
          BINGO_SPLIT_TREND_BAG * (double)bag_tiles);
}

int bingo_split_get_top_k(void) { return bingo_split_top_k; }

double bingo_split_get_window(void) { return bingo_split_window; }

double bingo_split_weight_of(double playable_sevens, double playable_eights,
                             double playable_times_multiplier) {
  const double fitted =
      BINGO_SPLIT_FIT_CONSTANT + BINGO_SPLIT_FIT_SEVENS * playable_sevens +
      BINGO_SPLIT_FIT_EIGHTS * playable_eights +
      BINGO_SPLIT_FIT_MULTIPLIER * playable_times_multiplier;
  double weight =
      1.0 + bingo_split_lambda * (fitted / BINGO_SPLIT_FIT_MEAN - 1.0);
  if (weight < 0.0) {
    weight = 0.0;
  }
  if (weight > BINGO_SPLIT_MAX_WEIGHT) {
    weight = BINGO_SPLIT_MAX_WEIGHT;
  }
  return weight;
}

double bingo_split_weight(const double *lane_totals) {
  return bingo_split_weight_of(lane_totals[1], lane_totals[3], lane_totals[5]);
}
