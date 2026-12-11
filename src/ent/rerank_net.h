#ifndef RERANK_NET_H
#define RERANK_NET_H

#include "../util/io_util.h"

// A rerank net: a small network that corrects the static equity of a move
// from numbers describing the move, the position and the board after the
// move. A player that has one scores a few of the best moves by static equity
// and plays the move whose equity plus correction is largest.
//
// The net has two hidden layers of clipped units (an activation is its sum
// held to the range 0 to 1) and one output, the correction in points.
//
// The weights file is text, one row a line, each a label and then numbers
// separated by spaces, in this order:
//
//   sizes  <inputs> <first hidden units> <second hidden units> 1
//   power  one weight for each letter of the distribution (optional row)
//   mu     each input's mean
//   sd     each input's standard deviation, greater than 0
//   w      the first layer's weights, each input's for every unit in turn
//   b      the first layer's biases
//   w      the second layer's weights, each first unit's for every second
//          unit in turn
//   b      the second layer's biases
//   w      the output's weight for each second unit
//   b      the output's bias
//
// An input enters the first layer less its mean and divided by its standard
// deviation; loading folds both into the layer, so rerank_net_eval takes the
// inputs as they are.

enum {
  RERANK_NET_MAX_INPUTS = 64,
  RERANK_NET_MAX_HIDDEN = 64,
  RERANK_NET_MAX_POWER_WEIGHTS = 64,
};

typedef struct RerankNet RerankNet;

// Reads the weights file <data path>/strategy/<name>.txt. Returns NULL with
// an error on the stack if the file cannot be read or is not a weights file
// as described above.
RerankNet *rerank_net_create(const char *data_paths, const char *name,
                             ErrorStack *error_stack);
// The same for the weights file at path, whose net has no name.
RerankNet *rerank_net_create_from_file(const char *path,
                                       ErrorStack *error_stack);
void rerank_net_destroy(RerankNet *rerank_net);

// The name the net was created by, or NULL if it was created from a file.
const char *rerank_net_get_name(const RerankNet *rerank_net);

int rerank_net_get_num_inputs(const RerankNet *rerank_net);

// The weights of the file's power row, by machine letter: how strong a tile
// each letter is for playing a whole rack. Sets *count to how many the row
// has. Returns NULL, with a count of 0, if the file has no such row.
const float *rerank_net_get_power_weights(const RerankNet *rerank_net,
                                          int *count);

// The correction in points for the net's inputs, in the weights file's order
// and not normalized.
float rerank_net_eval(const RerankNet *rerank_net, const float *inputs);

#endif
