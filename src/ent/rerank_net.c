#include "rerank_net.h"

#include "../util/io_util.h"
#include "../util/string_util.h"
#include "data_filepaths.h"
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The numbers of the sizes row.
  RERANK_NET_NUM_SIZES = 4,
};

struct RerankNet {
  char *name;
  int num_inputs;
  int num_hidden1;
  int num_hidden2;
  int num_power_weights;
  float power_weights[RERANK_NET_MAX_POWER_WEIGHTS];
  // The first layer with the inputs' normalization folded in:
  // layer1_weights[input][first unit].
  float layer1_weights[RERANK_NET_MAX_INPUTS][RERANK_NET_MAX_HIDDEN];
  float layer1_biases[RERANK_NET_MAX_HIDDEN];
  // layer2_weights[first unit][second unit].
  float layer2_weights[RERANK_NET_MAX_HIDDEN][RERANK_NET_MAX_HIDDEN];
  float layer2_biases[RERANK_NET_MAX_HIDDEN];
  float output_weights[RERANK_NET_MAX_HIDDEN];
  float output_bias;
};

static const char *rerank_net_skip_whitespace(const char *cursor) {
  while (*cursor == ' ' || *cursor == '\t' || *cursor == '\n' ||
         *cursor == '\r') {
    cursor++;
  }
  return cursor;
}

// Whether the next row of *cursor has this label. If it has, moves *cursor
// past the label.
static bool rerank_net_read_label(const char **cursor, const char *label) {
  const char *row = rerank_net_skip_whitespace(*cursor);
  const size_t label_length = strlen(label);
  if (strncmp(row, label, label_length) != 0 || row[label_length] != ' ') {
    return false;
  }
  *cursor = row + label_length;
  return true;
}

// Reads one finite number from *cursor, moving it past the number.
static bool rerank_net_read_number(const char **cursor, float *number) {
  char *end = NULL;
  const float value = strtof(*cursor, &end);
  if (end == *cursor || !isfinite(value)) {
    return false;
  }
  *number = value;
  *cursor = end;
  return true;
}

// Reads a row of count numbers with this label from *cursor, moving it past
// the row.
static bool rerank_net_read_row(const char **cursor, const char *label,
                                float *numbers, int count) {
  if (!rerank_net_read_label(cursor, label)) {
    return false;
  }
  for (int number_idx = 0; number_idx < count; number_idx++) {
    if (!rerank_net_read_number(cursor, &numbers[number_idx])) {
      return false;
    }
  }
  return true;
}

// Reads the sizes row into the net. False unless every size is a whole
// number the net has room for and there is one output.
static bool rerank_net_read_sizes(RerankNet *rerank_net, const char **cursor) {
  float sizes[RERANK_NET_NUM_SIZES];
  if (!rerank_net_read_row(cursor, "sizes", sizes, RERANK_NET_NUM_SIZES)) {
    return false;
  }
  const float max_sizes[RERANK_NET_NUM_SIZES] = {
      RERANK_NET_MAX_INPUTS, RERANK_NET_MAX_HIDDEN, RERANK_NET_MAX_HIDDEN, 1};
  for (int size_idx = 0; size_idx < RERANK_NET_NUM_SIZES; size_idx++) {
    if (sizes[size_idx] < 1 || sizes[size_idx] > max_sizes[size_idx] ||
        sizes[size_idx] != floorf(sizes[size_idx])) {
      return false;
    }
  }
  rerank_net->num_inputs = (int)sizes[0];
  rerank_net->num_hidden1 = (int)sizes[1];
  rerank_net->num_hidden2 = (int)sizes[2];
  return true;
}

// Reads the power row, if the next row is one: as many numbers as it has,
// which must be at least one and no more than the net has room for.
static bool rerank_net_read_power_weights(RerankNet *rerank_net,
                                          const char **cursor) {
  rerank_net->num_power_weights = 0;
  if (!rerank_net_read_label(cursor, "power")) {
    return true;
  }
  float weight;
  while (rerank_net_read_number(cursor, &weight)) {
    if (rerank_net->num_power_weights == RERANK_NET_MAX_POWER_WEIGHTS) {
      return false;
    }
    rerank_net->power_weights[rerank_net->num_power_weights] = weight;
    rerank_net->num_power_weights++;
  }
  return rerank_net->num_power_weights > 0;
}

// Reads the rows after the sizes into the net. layer1 and layer2 are scratch
// for the two layers' weights as the file has them, with room for the largest
// net.
static bool rerank_net_read_layers(RerankNet *rerank_net, const char **cursor,
                                   float *layer1, float *layer2) {
  const int num_inputs = rerank_net->num_inputs;
  const int num_hidden1 = rerank_net->num_hidden1;
  const int num_hidden2 = rerank_net->num_hidden2;
  float means[RERANK_NET_MAX_INPUTS];
  float deviations[RERANK_NET_MAX_INPUTS];
  float layer1_biases[RERANK_NET_MAX_HIDDEN];
  if (!rerank_net_read_power_weights(rerank_net, cursor) ||
      !rerank_net_read_row(cursor, "mu", means, num_inputs) ||
      !rerank_net_read_row(cursor, "sd", deviations, num_inputs) ||
      !rerank_net_read_row(cursor, "w", layer1, num_inputs * num_hidden1) ||
      !rerank_net_read_row(cursor, "b", layer1_biases, num_hidden1) ||
      !rerank_net_read_row(cursor, "w", layer2, num_hidden1 * num_hidden2) ||
      !rerank_net_read_row(cursor, "b", rerank_net->layer2_biases,
                           num_hidden2) ||
      !rerank_net_read_row(cursor, "w", rerank_net->output_weights,
                           num_hidden2) ||
      !rerank_net_read_row(cursor, "b", &rerank_net->output_bias, 1)) {
    return false;
  }
  // Nothing but whitespace may follow the last row.
  if (*rerank_net_skip_whitespace(*cursor) != '\0') {
    return false;
  }
  for (int input_idx = 0; input_idx < num_inputs; input_idx++) {
    if (deviations[input_idx] <= 0) {
      return false;
    }
  }
  // (input - mean) / deviation * weight is input * (weight / deviation) less
  // mean * (weight / deviation), which goes into the bias.
  for (int unit1_idx = 0; unit1_idx < num_hidden1; unit1_idx++) {
    float bias = layer1_biases[unit1_idx];
    for (int input_idx = 0; input_idx < num_inputs; input_idx++) {
      const float weight =
          layer1[input_idx * num_hidden1 + unit1_idx] / deviations[input_idx];
      rerank_net->layer1_weights[input_idx][unit1_idx] = weight;
      bias -= means[input_idx] * weight;
    }
    rerank_net->layer1_biases[unit1_idx] = bias;
    for (int unit2_idx = 0; unit2_idx < num_hidden2; unit2_idx++) {
      rerank_net->layer2_weights[unit1_idx][unit2_idx] =
          layer2[unit1_idx * num_hidden2 + unit2_idx];
    }
  }
  return true;
}

RerankNet *rerank_net_create_from_file(const char *path,
                                       ErrorStack *error_stack) {
  char *text = get_string_from_file(path, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(text);
    return NULL;
  }
  RerankNet *rerank_net = calloc_or_die(1, sizeof(RerankNet));
  float *layer1 = malloc_or_die(sizeof(float) * RERANK_NET_MAX_INPUTS *
                                RERANK_NET_MAX_HIDDEN);
  float *layer2 = malloc_or_die(sizeof(float) * RERANK_NET_MAX_HIDDEN *
                                RERANK_NET_MAX_HIDDEN);
  const char *cursor = text;
  const bool valid =
      rerank_net_read_sizes(rerank_net, &cursor) &&
      rerank_net_read_layers(rerank_net, &cursor, layer1, layer2);
  free(layer1);
  free(layer2);
  free(text);
  if (!valid) {
    rerank_net_destroy(rerank_net);
    error_stack_push(
        error_stack, ERROR_STATUS_RERANK_NET_INVALID_FILE,
        get_formatted_string("invalid rerank net weights file '%s'", path));
    return NULL;
  }
  return rerank_net;
}

RerankNet *rerank_net_create(const char *data_paths, const char *name,
                             ErrorStack *error_stack) {
  char *path = data_filepaths_get_readable_filename(
      data_paths, name, DATA_FILEPATH_TYPE_RERANK_NET, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(path);
    return NULL;
  }
  RerankNet *rerank_net = rerank_net_create_from_file(path, error_stack);
  free(path);
  if (rerank_net != NULL) {
    rerank_net->name = string_duplicate(name);
  }
  return rerank_net;
}

void rerank_net_destroy(RerankNet *rerank_net) {
  if (rerank_net == NULL) {
    return;
  }
  free(rerank_net->name);
  free(rerank_net);
}

const char *rerank_net_get_name(const RerankNet *rerank_net) {
  return rerank_net->name;
}

int rerank_net_get_num_inputs(const RerankNet *rerank_net) {
  return rerank_net->num_inputs;
}

const float *rerank_net_get_power_weights(const RerankNet *rerank_net,
                                          int *count) {
  *count = rerank_net->num_power_weights;
  return rerank_net->num_power_weights > 0 ? rerank_net->power_weights : NULL;
}

static inline float rerank_net_clip(float sum) {
  if (sum <= 0) {
    return 0;
  }
  return sum > 1 ? 1 : sum;
}

float rerank_net_eval(const RerankNet *rerank_net, const float *inputs) {
  const int num_hidden1 = rerank_net->num_hidden1;
  const int num_hidden2 = rerank_net->num_hidden2;
  float hidden1[RERANK_NET_MAX_HIDDEN];
  memcpy(hidden1, rerank_net->layer1_biases,
         sizeof(float) * (size_t)num_hidden1);
  for (int input_idx = 0; input_idx < rerank_net->num_inputs; input_idx++) {
    const float input = inputs[input_idx];
    // Many inputs are counts that are often 0.
    if (input == 0) {
      continue;
    }
    const float *weights = rerank_net->layer1_weights[input_idx];
    for (int unit1_idx = 0; unit1_idx < num_hidden1; unit1_idx++) {
      hidden1[unit1_idx] += input * weights[unit1_idx];
    }
  }
  float hidden2[RERANK_NET_MAX_HIDDEN];
  memcpy(hidden2, rerank_net->layer2_biases,
         sizeof(float) * (size_t)num_hidden2);
  for (int unit1_idx = 0; unit1_idx < num_hidden1; unit1_idx++) {
    const float activation = rerank_net_clip(hidden1[unit1_idx]);
    if (activation == 0) {
      continue;
    }
    const float *weights = rerank_net->layer2_weights[unit1_idx];
    for (int unit2_idx = 0; unit2_idx < num_hidden2; unit2_idx++) {
      hidden2[unit2_idx] += activation * weights[unit2_idx];
    }
  }
  float output = rerank_net->output_bias;
  for (int unit2_idx = 0; unit2_idx < num_hidden2; unit2_idx++) {
    output += rerank_net_clip(hidden2[unit2_idx]) *
              rerank_net->output_weights[unit2_idx];
  }
  return output;
}
