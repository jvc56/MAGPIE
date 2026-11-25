#include "eqnet.h"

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

struct EqNet {
  char *path;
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
  // layer2[unit1][unit2], then the output layer.
  float layer2[EQNET_MAX_HIDDEN][EQNET_MAX_HIDDEN];
  float bias2[EQNET_MAX_HIDDEN];
  float output_weights[EQNET_MAX_HIDDEN];
  float output_bias;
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
            (int)sizes[0] == EQNET_NUM_INPUTS && (int)sizes[3] == 1 &&
            sizes[1] >= 1 && sizes[1] <= EQNET_MAX_HIDDEN && sizes[2] >= 1 &&
            sizes[2] <= EQNET_MAX_HIDDEN;
  float mu[EQNET_NUM_INPUTS];
  float sd[EQNET_NUM_INPUTS];
  float *layer1 = NULL;
  float *layer2 = NULL;
  float bias1[EQNET_MAX_HIDDEN];
  float output_weights[EQNET_MAX_HIDDEN];
  if (ok) {
    eqnet->hidden1 = (int)sizes[1];
    eqnet->hidden2 = (int)sizes[2];
    layer1 = malloc_or_die(sizeof(float) * EQNET_NUM_INPUTS *
                           (size_t)eqnet->hidden1);
    layer2 = malloc_or_die(sizeof(float) * (size_t)eqnet->hidden1 *
                           (size_t)eqnet->hidden2);
    ok =
        eqnet_read_row(&cursor, "mu", mu, EQNET_NUM_INPUTS) &&
        eqnet_read_row(&cursor, "sd", sd, EQNET_NUM_INPUTS) &&
        eqnet_read_row(&cursor, "w", layer1,
                       EQNET_NUM_INPUTS * eqnet->hidden1) &&
        eqnet_read_row(&cursor, "b", bias1, eqnet->hidden1) &&
        eqnet_read_row(&cursor, "w", layer2, eqnet->hidden1 * eqnet->hidden2) &&
        eqnet_read_row(&cursor, "b", eqnet->bias2, eqnet->hidden2) &&
        eqnet_read_row(&cursor, "w", output_weights, eqnet->hidden2) &&
        eqnet_read_row(&cursor, "b", &eqnet->output_bias, 1);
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
    for (int in = 0; in < EQNET_NUM_INPUTS; in++) {
      bias -= mu[in] * EQNET_W(in, unit);
    }
    eqnet->bias1[unit] = bias;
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
  memcpy(eqnet->output_weights, output_weights,
         sizeof(float) * (size_t)eqnet->hidden2);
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
