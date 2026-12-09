#include "eqnet.h"

#include "../def/rack_defs.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// The inputs of the weights file, in its order (see eqnet.h).
enum {
  EQNET_IN_SCORE,
  EQNET_IN_TILES,
  EQNET_IN_LEAVE_VALUE,
  EQNET_IN_REST,
  EQNET_IN_BAG,
  EQNET_IN_BAG_AFTER,
  EQNET_IN_MARGIN_AFTER,
  EQNET_IN_BOARD_AFTER,
  EQNET_IN_LEAVE_SIZE,
  EQNET_IN_LEAVE_VOWELS,
  EQNET_IN_LEAVE_BLANKS,
  EQNET_IN_UNSEEN,
  EQNET_IN_UNSEEN_VOWEL_SHARE,
};

// A leave net's inputs: the position's, then the leave's, then the letters.
enum {
  EQNET_LEAVE_IN_BAG,
  EQNET_LEAVE_IN_MARGIN,
  EQNET_LEAVE_IN_BOARD,
  EQNET_LEAVE_IN_UNSEEN,
  EQNET_LEAVE_IN_UNSEEN_VOWEL_SHARE,
  EQNET_LEAVE_IN_CAPPED_BAG,
  EQNET_LEAVE_IN_FIRST_LEAVE,
  EQNET_LEAVE_IN_FIRST_LETTER =
      EQNET_LEAVE_IN_FIRST_LEAVE + EQNET_LEAVE_NUM_LEAVE_INPUTS,
  EQNET_LEAVE_CAPPED_BAG = 40,
};

struct EqNet {
  char *path;
  bool leave_net;
  int hidden1;
  int hidden2;
  // The first layer over the per-move inputs, normalization folded in:
  // move_weights[input][unit].
  float move_weights[EQNET_NUM_MOVE_INPUTS][EQNET_MAX_HIDDEN];
  // The first layer's bias, with every input's mean folded in, and its
  // weights for the position's inputs, normalization folded in.
  float bias1[EQNET_MAX_HIDDEN];
  float bag_weights[EQNET_MAX_HIDDEN];
  float margin_weights[EQNET_MAX_HIDDEN];
  float board_weights[EQNET_MAX_HIDDEN];
  float unseen_weights[EQNET_MAX_HIDDEN];
  float unseen_vowel_share_weights[EQNET_MAX_HIDDEN];
  // A leave net's: the capped bag's weights, the leave inputs' and each
  // letter's.
  float capped_bag_weights[EQNET_MAX_HIDDEN];
  float leave_weights[EQNET_LEAVE_NUM_LEAVE_INPUTS][EQNET_MAX_HIDDEN];
  float letter_weights[EQNET_LEAVE_NUM_LETTERS][EQNET_MAX_HIDDEN];
  // layer2[unit1][unit2], then the output layer.
  float layer2[EQNET_MAX_HIDDEN][EQNET_MAX_HIDDEN];
  float bias2[EQNET_MAX_HIDDEN];
  float output_weights[EQNET_MAX_HIDDEN];
  float output_bias;
  // A rerank net's first layer over all of its inputs, normalization folded
  // in (bias1 holds the folded bias).
  bool rerank_net;
  int num_inputs;
  int rerank_top_k;
  // A two-output rerank net's second output layer, and how many points of
  // spread rank as one point of win probability.
  int num_outputs;
  // The letters' weights for the strong-tiles input, if the file gives them.
  int num_power_weights;
  float power_weights[EQNET_MAX_POWER_WEIGHTS];
  float win_weights[EQNET_MAX_HIDDEN];
  float win_bias;
  double spread_per_win;
  float rerank_weights[EQNET_RERANK_MAX_INPUTS][EQNET_MAX_HIDDEN];
};

// Reads count floats after the row label from *cursor, advancing it.
static bool eqnet_read_row(char **cursor, const char *label, float *dest,
                           int count) {
  while (**cursor == ' ' || **cursor == '\n' || **cursor == '\r') {
    (*cursor)++;
  }
  const size_t label_length = strlen(label);
  if (strncmp(*cursor, label, label_length) != 0 ||
      (*cursor)[label_length] != ' ') {
    return false;
  }
  *cursor += label_length;
  for (int idx = 0; idx < count; idx++) {
    char *end = NULL;
    dest[idx] = strtof(*cursor, &end);
    if (end == *cursor) {
      return false;
    }
    *cursor = end;
  }
  return true;
}

EqNet *eqnet_create(const char *path, ErrorStack *error_stack) {
  char *text = get_string_from_file(path, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(text);
    return NULL;
  }
  EqNet *eqnet = calloc_or_die(1, sizeof(EqNet));
  eqnet->path = string_duplicate(path);
  char *cursor = text;
  float sizes[4];
  bool ok = eqnet_read_row(&cursor, "sizes", sizes, 4) &&
            ((int)sizes[0] == EQNET_NUM_INPUTS ||
             (int)sizes[0] == EQNET_LEAVE_NUM_INPUTS ||
             (int)sizes[0] == EQNET_RERANK_WINDOW_INPUTS ||
             (int)sizes[0] == EQNET_RERANK_HOOK_INPUTS ||
             (int)sizes[0] == EQNET_RERANK_SHIP_INPUTS ||
             (int)sizes[0] == EQNET_RERANK_HOOK2_INPUTS) &&
            ((int)sizes[3] == 1 ||
             ((int)sizes[3] == 2 &&
              ((int)sizes[0] == EQNET_RERANK_WINDOW_INPUTS ||
               (int)sizes[0] == EQNET_RERANK_HOOK_INPUTS ||
               (int)sizes[0] == EQNET_RERANK_SHIP_INPUTS ||
               (int)sizes[0] == EQNET_RERANK_HOOK2_INPUTS))) &&
            sizes[1] >= 1 &&
            sizes[1] <= EQNET_MAX_HIDDEN && sizes[2] >= 1 &&
            sizes[2] <= EQNET_MAX_HIDDEN;
  if (ok && BOARD_DIM > EQNET_RERANK_MAX_BOARD_DIM &&
      (int)sizes[0] != EQNET_NUM_INPUTS &&
      (int)sizes[0] != EQNET_LEAVE_NUM_INPUTS) {
    free(text);
    eqnet_destroy(eqnet);
    error_stack_push(
        error_stack, ERROR_STATUS_EQNET_INVALID_FILE,
        get_formatted_string("the rerank net '%s' needs a board of at most %d "
                             "squares a side; this build's is %d",
                             path, EQNET_RERANK_MAX_BOARD_DIM, BOARD_DIM));
    return NULL;
  }
  float mu[EQNET_RERANK_MAX_INPUTS];
  float sd[EQNET_RERANK_MAX_INPUTS];
  int num_inputs = EQNET_NUM_INPUTS;
  float *layer1 = NULL;
  float *layer2 = NULL;
  float bias1[EQNET_MAX_HIDDEN];
  // The output layer as the file has it: each second-layer unit's weight for
  // every output in turn.
  float output_weights[2 * EQNET_MAX_HIDDEN];
  float output_biases[2] = {0, 0};
  if (ok) {
    eqnet->num_outputs = (int)sizes[3];
    eqnet->spread_per_win = 2;
    const char *spread_per_win_text = getenv("MAGPIE_RERANK_SPREAD_PER_WIN");
    if (spread_per_win_text != NULL && spread_per_win_text[0] != '\0') {
      const double spread_per_win = strtod(spread_per_win_text, NULL);
      if (spread_per_win > 0) {
        eqnet->spread_per_win = spread_per_win;
      }
    }
    eqnet->hidden1 = (int)sizes[1];
    eqnet->hidden2 = (int)sizes[2];
    num_inputs = (int)sizes[0];
    eqnet->leave_net = num_inputs == EQNET_LEAVE_NUM_INPUTS;
    eqnet->rerank_net = num_inputs == EQNET_RERANK_WINDOW_INPUTS ||
                        num_inputs == EQNET_RERANK_HOOK_INPUTS ||
                        num_inputs == EQNET_RERANK_SHIP_INPUTS ||
                        num_inputs == EQNET_RERANK_HOOK2_INPUTS;
    eqnet->num_inputs = num_inputs;
    eqnet->rerank_top_k = EQNET_RERANK_DEFAULT_TOP_K;
    const char *top_k_text = getenv("MAGPIE_RERANK_K");
    if (top_k_text != NULL && top_k_text[0] != '\0') {
      const int top_k = (int)strtol(top_k_text, NULL, 10);
      if (top_k >= 2) {
        eqnet->rerank_top_k = top_k;
      }
    }
    while (*cursor == ' ' || *cursor == '\n' || *cursor == '\r') {
      cursor++;
    }
    if (strncmp(cursor, "power ", 6) == 0) {
      cursor += 5;
      while (eqnet->num_power_weights < EQNET_MAX_POWER_WEIGHTS) {
        char *end = NULL;
        const float weight = strtof(cursor, &end);
        if (end == cursor) {
          break;
        }
        eqnet->power_weights[eqnet->num_power_weights++] = weight;
        cursor = end;
      }
    }
    layer1 = malloc_or_die(sizeof(float) * (size_t)num_inputs *
                           (size_t)eqnet->hidden1);
    layer2 = malloc_or_die(sizeof(float) * (size_t)eqnet->hidden1 *
                           (size_t)eqnet->hidden2);
    ok =
        eqnet_read_row(&cursor, "mu", mu, num_inputs) &&
        eqnet_read_row(&cursor, "sd", sd, num_inputs) &&
        eqnet_read_row(&cursor, "w", layer1, num_inputs * eqnet->hidden1) &&
        eqnet_read_row(&cursor, "b", bias1, eqnet->hidden1) &&
        eqnet_read_row(&cursor, "w", layer2, eqnet->hidden1 * eqnet->hidden2) &&
        eqnet_read_row(&cursor, "b", eqnet->bias2, eqnet->hidden2) &&
        eqnet_read_row(&cursor, "w", output_weights,
                       eqnet->hidden2 * eqnet->num_outputs) &&
        eqnet_read_row(&cursor, "b", output_biases, eqnet->num_outputs);
  }
  free(text);
  if (!ok) {
    free(layer1);
    free(layer2);
    eqnet_destroy(eqnet);
    error_stack_push(
        error_stack, ERROR_STATUS_EQNET_INVALID_FILE,
        get_formatted_string("invalid equity net weights file '%s'", path));
    return NULL;
  }
  const int hidden1 = eqnet->hidden1;
  // Weight of input in for unit, normalized.
#define EQNET_W(in, unit) (layer1[(in) * hidden1 + (unit)] / sd[in])
  for (int unit = 0; unit < hidden1; unit++) {
    float bias = bias1[unit];
    for (int in = 0; in < num_inputs; in++) {
      bias -= mu[in] * EQNET_W(in, unit);
    }
    eqnet->bias1[unit] = bias;
    if (eqnet->rerank_net) {
      for (int in = 0; in < num_inputs; in++) {
        eqnet->rerank_weights[in][unit] = EQNET_W(in, unit);
      }
      continue;
    }
    if (eqnet->leave_net) {
      eqnet->bag_weights[unit] = EQNET_W(EQNET_LEAVE_IN_BAG, unit);
      eqnet->margin_weights[unit] = EQNET_W(EQNET_LEAVE_IN_MARGIN, unit);
      eqnet->board_weights[unit] = EQNET_W(EQNET_LEAVE_IN_BOARD, unit);
      eqnet->unseen_weights[unit] = EQNET_W(EQNET_LEAVE_IN_UNSEEN, unit);
      eqnet->unseen_vowel_share_weights[unit] =
          EQNET_W(EQNET_LEAVE_IN_UNSEEN_VOWEL_SHARE, unit);
      eqnet->capped_bag_weights[unit] =
          EQNET_W(EQNET_LEAVE_IN_CAPPED_BAG, unit);
      for (int in = 0; in < EQNET_LEAVE_NUM_LEAVE_INPUTS; in++) {
        eqnet->leave_weights[in][unit] =
            EQNET_W(EQNET_LEAVE_IN_FIRST_LEAVE + in, unit);
      }
      for (int ml = 0; ml < EQNET_LEAVE_NUM_LETTERS; ml++) {
        eqnet->letter_weights[ml][unit] =
            EQNET_W(EQNET_LEAVE_IN_FIRST_LETTER + ml, unit);
      }
      continue;
    }
    // The margin after the move is the margin before it plus the score; the
    // bag after it is the bag less the tiles played, and the board after it
    // the board plus them.
    eqnet->move_weights[0][unit] =
        EQNET_W(EQNET_IN_SCORE, unit) + EQNET_W(EQNET_IN_MARGIN_AFTER, unit);
    eqnet->move_weights[1][unit] = EQNET_W(EQNET_IN_TILES, unit) -
                                   EQNET_W(EQNET_IN_BAG_AFTER, unit) +
                                   EQNET_W(EQNET_IN_BOARD_AFTER, unit);
    eqnet->move_weights[2][unit] = EQNET_W(EQNET_IN_LEAVE_VALUE, unit);
    eqnet->move_weights[3][unit] = EQNET_W(EQNET_IN_REST, unit);
    eqnet->move_weights[4][unit] = EQNET_W(EQNET_IN_LEAVE_SIZE, unit);
    eqnet->move_weights[5][unit] = EQNET_W(EQNET_IN_LEAVE_VOWELS, unit);
    eqnet->move_weights[6][unit] = EQNET_W(EQNET_IN_LEAVE_BLANKS, unit);
    eqnet->bag_weights[unit] =
        EQNET_W(EQNET_IN_BAG, unit) + EQNET_W(EQNET_IN_BAG_AFTER, unit);
    eqnet->margin_weights[unit] = EQNET_W(EQNET_IN_MARGIN_AFTER, unit);
    eqnet->board_weights[unit] = EQNET_W(EQNET_IN_BOARD_AFTER, unit);
    eqnet->unseen_weights[unit] = EQNET_W(EQNET_IN_UNSEEN, unit);
    eqnet->unseen_vowel_share_weights[unit] =
        EQNET_W(EQNET_IN_UNSEEN_VOWEL_SHARE, unit);
  }
#undef EQNET_W
  for (int unit1 = 0; unit1 < hidden1; unit1++) {
    for (int unit2 = 0; unit2 < eqnet->hidden2; unit2++) {
      eqnet->layer2[unit1][unit2] = layer2[unit1 * eqnet->hidden2 + unit2];
    }
  }
  for (int unit2 = 0; unit2 < eqnet->hidden2; unit2++) {
    eqnet->output_weights[unit2] = output_weights[unit2 * eqnet->num_outputs];
    eqnet->win_weights[unit2] =
        eqnet->num_outputs == 2 ? output_weights[unit2 * 2 + 1] : 0;
  }
  eqnet->output_bias = output_biases[0];
  eqnet->win_bias = output_biases[1];
  free(layer1);
  free(layer2);
  return eqnet;
}

void eqnet_destroy(EqNet *eqnet) {
  if (eqnet == NULL) {
    return;
  }
  free(eqnet->path);
  free(eqnet);
}

const char *eqnet_get_path(const EqNet *eqnet) { return eqnet->path; }

void eqnet_position_prepare(const EqNet *eqnet, EqNetPosition *position,
                            int bag, double margin, int board_tiles,
                            int unseen_tiles, int unseen_vowels) {
  const float vowel_share =
      (float)unseen_vowels / (float)(unseen_tiles > 1 ? unseen_tiles : 1);
  for (int unit = 0; unit < eqnet->hidden1; unit++) {
    position->bias[unit] =
        eqnet->bias1[unit] + (float)bag * eqnet->bag_weights[unit] +
        (float)margin * eqnet->margin_weights[unit] +
        (float)board_tiles * eqnet->board_weights[unit] +
        (float)unseen_tiles * eqnet->unseen_weights[unit] +
        vowel_share * eqnet->unseen_vowel_share_weights[unit];
  }
}

static inline float eqnet_clip(float value) {
  return value < 0.0F ? 0.0F : (value > 1.0F ? 1.0F : value);
}

// The output for a first layer's sums.
static float eqnet_finish(const EqNet *eqnet, const float *hidden1) {
  const int num_hidden2 = eqnet->hidden2;
  float hidden2[EQNET_MAX_HIDDEN];
  for (int unit = 0; unit < num_hidden2; unit++) {
    hidden2[unit] = eqnet->bias2[unit];
  }
  for (int unit1 = 0; unit1 < eqnet->hidden1; unit1++) {
    const float activation = eqnet_clip(hidden1[unit1]);
    const float *weights = eqnet->layer2[unit1];
    for (int unit2 = 0; unit2 < num_hidden2; unit2++) {
      hidden2[unit2] += activation * weights[unit2];
    }
  }
  float output = eqnet->output_bias;
  for (int unit = 0; unit < num_hidden2; unit++) {
    output += eqnet_clip(hidden2[unit]) * eqnet->output_weights[unit];
  }
  return output;
}

bool eqnet_is_leave_net(const EqNet *eqnet) { return eqnet->leave_net; }

void eqnet_leave_position_prepare(const EqNet *eqnet, EqNetPosition *position,
                                  int bag, double margin, int board_tiles,
                                  int unseen_tiles, int unseen_vowels) {
  const float vowel_share =
      (float)unseen_vowels / (float)(unseen_tiles > 1 ? unseen_tiles : 1);
  const int capped_bag =
      bag < EQNET_LEAVE_CAPPED_BAG ? bag : EQNET_LEAVE_CAPPED_BAG;
  for (int unit = 0; unit < eqnet->hidden1; unit++) {
    position->bias[unit] =
        eqnet->bias1[unit] + (float)bag * eqnet->bag_weights[unit] +
        (float)margin * eqnet->margin_weights[unit] +
        (float)board_tiles * eqnet->board_weights[unit] +
        (float)unseen_tiles * eqnet->unseen_weights[unit] +
        vowel_share * eqnet->unseen_vowel_share_weights[unit] +
        (float)capped_bag * eqnet->capped_bag_weights[unit];
  }
}

float eqnet_leave_eval(const EqNet *eqnet, const EqNetPosition *position,
                       const uint8_t *letters, int leave_size, int vowels,
                       int blanks, float leave_value, int bag,
                       float vowel_share) {
  const int tiles_played = RACK_SIZE - leave_size;
  const int draws = tiles_played < bag ? tiles_played : bag;
  int duplicated = 0;
  for (int idx = 1; idx < leave_size; idx++) {
    // letters are in ascending order: count each repeated letter once.
    if (letters[idx] == letters[idx - 1] &&
        (idx == 1 || letters[idx - 2] != letters[idx])) {
      duplicated++;
    }
  }
  const float inputs[EQNET_LEAVE_NUM_LEAVE_INPUTS] = {
      (float)tiles_played,
      leave_value,
      (float)leave_size,
      (float)vowels,
      (float)blanks,
      bag - tiles_played < RACK_SIZE ? 1.0F : 0.0F,
      (float)vowels + (float)draws * vowel_share,
      (float)draws * vowel_share * (1.0F - vowel_share),
      (float)duplicated,
  };
  float hidden1[EQNET_MAX_HIDDEN];
  const int num_hidden1 = eqnet->hidden1;
  for (int unit = 0; unit < num_hidden1; unit++) {
    hidden1[unit] = position->bias[unit];
  }
  for (int in = 0; in < EQNET_LEAVE_NUM_LEAVE_INPUTS; in++) {
    const float value = inputs[in];
    const float *weights = eqnet->leave_weights[in];
    for (int unit = 0; unit < num_hidden1; unit++) {
      hidden1[unit] += value * weights[unit];
    }
  }
  for (int idx = 0; idx < leave_size; idx++) {
    const float *weights = eqnet->letter_weights[letters[idx]];
    for (int unit = 0; unit < num_hidden1; unit++) {
      hidden1[unit] += weights[unit];
    }
  }
  return eqnet_finish(eqnet, hidden1);
}

float eqnet_eval(const EqNet *eqnet, const EqNetPosition *position, float score,
                 int tiles_played, float leave_value, float rest_of_equity,
                 int leave_size, int leave_vowels, int leave_blanks) {
  const float inputs[EQNET_NUM_MOVE_INPUTS] = {score,
                                               (float)tiles_played,
                                               leave_value,
                                               rest_of_equity,
                                               (float)leave_size,
                                               (float)leave_vowels,
                                               (float)leave_blanks};
  float hidden1[EQNET_MAX_HIDDEN];
  const int num_hidden1 = eqnet->hidden1;
  for (int unit = 0; unit < num_hidden1; unit++) {
    hidden1[unit] = position->bias[unit];
  }
  for (int in = 0; in < EQNET_NUM_MOVE_INPUTS; in++) {
    const float value = inputs[in];
    const float *weights = eqnet->move_weights[in];
    for (int unit = 0; unit < num_hidden1; unit++) {
      hidden1[unit] += value * weights[unit];
    }
  }
  const int num_hidden2 = eqnet->hidden2;
  float hidden2[EQNET_MAX_HIDDEN];
  for (int unit = 0; unit < num_hidden2; unit++) {
    hidden2[unit] = eqnet->bias2[unit];
  }
  for (int unit1 = 0; unit1 < num_hidden1; unit1++) {
    const float activation = eqnet_clip(hidden1[unit1]);
    const float *weights = eqnet->layer2[unit1];
    for (int unit2 = 0; unit2 < num_hidden2; unit2++) {
      hidden2[unit2] += activation * weights[unit2];
    }
  }
  float output = eqnet->output_bias;
  for (int unit = 0; unit < num_hidden2; unit++) {
    output += eqnet_clip(hidden2[unit]) * eqnet->output_weights[unit];
  }
  return output;
}

bool eqnet_is_rerank_net(const EqNet *eqnet) { return eqnet->rerank_net; }

int eqnet_get_num_inputs(const EqNet *eqnet) { return eqnet->num_inputs; }

int eqnet_get_rerank_top_k(const EqNet *eqnet) { return eqnet->rerank_top_k; }

void eqnet_set_rerank_top_k(EqNet *eqnet, int top_k) {
  if (top_k >= 2) {
    eqnet->rerank_top_k = top_k;
  }
}

int eqnet_get_num_outputs(const EqNet *eqnet) { return eqnet->num_outputs; }

const float *eqnet_get_power_weights(const EqNet *eqnet, int *count) {
  *count = eqnet->num_power_weights;
  return eqnet->num_power_weights > 0 ? eqnet->power_weights : NULL;
}

double eqnet_rerank_value(const EqNet *eqnet, double equity, float spread,
                          float win) {
  const double spread_value = equity + (double)spread;
  if (eqnet->num_outputs == 2) {
    return (double)win + spread_value / eqnet->spread_per_win;
  }
  return spread_value;
}

float eqnet_rerank_eval(const EqNet *eqnet, const float *inputs) {
  float win;
  return eqnet_rerank_eval_heads(eqnet, inputs, &win);
}

float eqnet_rerank_eval_heads(const EqNet *eqnet, const float *inputs,
                              float *win) {
  const int hidden1 = eqnet->hidden1;
  const int hidden2 = eqnet->hidden2;
  float layer1[EQNET_MAX_HIDDEN];
  memcpy(layer1, eqnet->bias1, sizeof(float) * (size_t)hidden1);
  for (int in = 0; in < eqnet->num_inputs; in++) {
    const float input = inputs[in];
    if (input == 0) {
      continue;
    }
    const float *weights = eqnet->rerank_weights[in];
    for (int unit = 0; unit < hidden1; unit++) {
      layer1[unit] += input * weights[unit];
    }
  }
  float layer2[EQNET_MAX_HIDDEN];
  memcpy(layer2, eqnet->bias2, sizeof(float) * (size_t)hidden2);
  for (int unit1 = 0; unit1 < hidden1; unit1++) {
    float act = layer1[unit1];
    if (act <= 0) {
      continue;
    }
    if (act > 1) {
      act = 1;
    }
    const float *weights = eqnet->layer2[unit1];
    for (int unit2 = 0; unit2 < hidden2; unit2++) {
      layer2[unit2] += act * weights[unit2];
    }
  }
  float output = eqnet->output_bias;
  float win_output = eqnet->win_bias;
  const bool two_outputs = eqnet->num_outputs == 2;
  for (int unit2 = 0; unit2 < hidden2; unit2++) {
    float act = layer2[unit2];
    if (act <= 0) {
      continue;
    }
    if (act > 1) {
      act = 1;
    }
    output += act * eqnet->output_weights[unit2];
    if (two_outputs) {
      win_output += act * eqnet->win_weights[unit2];
    }
  }
  *win = two_outputs ? win_output : 0;
  return output;
}
