#include "rerank_net_test.h"

#include "../src/ent/rerank_net.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_platform.h"
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>

// A net of two inputs, two first units and two second units, small enough to
// work its outputs out by hand. With z0 = (x0 - 1) / 2 and z1 = (x1 - 2) / 4:
//   first units:  0.25 + z0 + 2 * z1   and  0.5 - z0 + 0.5 * z1
//   second units: 0.25 + 0.5 * a0 - a1 and  -0.5 + a0 + 2 * a1
//   output:       0.125 + 2 * c0 - 4 * c1
// where a and c are the units' sums held to the range 0 to 1.
#define RERANK_NET_TEST_SIZES "sizes 2 2 2 1\n"
#define RERANK_NET_TEST_POWER "power 0.5 0 2\n"
#define RERANK_NET_TEST_MEANS "mu 1 2\n"
#define RERANK_NET_TEST_DEVIATIONS "sd 2 4\n"
#define RERANK_NET_TEST_LAYERS                                                 \
  "w 1 -1 2 0.5\nb 0.25 0.5\nw 0.5 1 -1 2\nb 0.25 -0.5\nw 2 -4\nb 0.125\n"
#define RERANK_NET_TEST_NET                                                    \
  RERANK_NET_TEST_SIZES RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS       \
      RERANK_NET_TEST_LAYERS

// Writes contents to path and loads it as a rerank net, which is returned;
// NULL if the load failed, with *status set to the error on top of the stack.
static RerankNet *load_rerank_net_contents(const char *path,
                                           const char *contents,
                                           error_code_t *status) {
  ErrorStack *error_stack = error_stack_create();
  write_string_to_file(path, "w", contents, error_stack);
  assert(error_stack_is_empty(error_stack));
  RerankNet *rerank_net = rerank_net_create(path, error_stack);
  *status = error_stack_top(error_stack);
  assert((rerank_net == NULL) == !error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return rerank_net;
}

static void assert_rerank_net_output(const RerankNet *rerank_net, float input0,
                                     float input1, float expected) {
  const float inputs[2] = {input0, input1};
  assert(fabsf(rerank_net_eval(rerank_net, inputs) - expected) < 1e-6F);
}

// The loaded net gives the outputs worked out by hand: with a first unit
// held at 1 and the other at 0, with every input 0 (so only the folded
// means act), and at the inputs' means (so only the biases act).
static void test_rerank_net_eval(const char *path) {
  error_code_t status;
  RerankNet *rerank_net =
      load_rerank_net_contents(path, RERANK_NET_TEST_NET, &status);
  assert(rerank_net != NULL);
  assert(rerank_net_get_num_inputs(rerank_net) == 2);
  int num_power_weights = -1;
  assert(rerank_net_get_power_weights(rerank_net, &num_power_weights) == NULL);
  assert(num_power_weights == 0);
  // First units 1.25 and -0.5, held to 1 and 0; second units 0.75 and 0.5.
  assert_rerank_net_output(rerank_net, 3, 2, -0.375F);
  // First units -1.25 and 0.75, held to 0 and 0.75; second units -0.5 and
  // 1, held to 0 and 1.
  assert_rerank_net_output(rerank_net, 0, 0, -3.875F);
  // First units 0.25 and 0.5; second units -0.125 and 0.75, held to 0 and
  // 0.75.
  assert_rerank_net_output(rerank_net, 1, 2, -2.875F);
  rerank_net_destroy(rerank_net);
}

// A power row is read whole, and leaves the net's outputs as they were.
static void test_rerank_net_power_weights(const char *path) {
  error_code_t status;
  RerankNet *rerank_net = load_rerank_net_contents(
      path,
      RERANK_NET_TEST_SIZES RERANK_NET_TEST_POWER RERANK_NET_TEST_MEANS
          RERANK_NET_TEST_DEVIATIONS RERANK_NET_TEST_LAYERS,
      &status);
  assert(rerank_net != NULL);
  int num_power_weights = 0;
  const float *power_weights =
      rerank_net_get_power_weights(rerank_net, &num_power_weights);
  assert(num_power_weights == 3);
  assert(power_weights != NULL);
  assert(power_weights[0] == 0.5F);
  assert(power_weights[1] == 0.0F);
  assert(power_weights[2] == 2.0F);
  assert_rerank_net_output(rerank_net, 3, 2, -0.375F);
  rerank_net_destroy(rerank_net);
}

// A file that is not a whole weights file is refused, whatever is wrong
// with it.
static void test_rerank_net_rejections(const char *path) {
  const char *const invalid_contents[] = {
      // Empty, and not a weights file at all.
      "",
      "not a weights file\n",
      // Sizes: two outputs, no inputs, more inputs or units than the net has
      // room for, and a size that is not a whole number.
      "sizes 2 2 2 2\n" RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS
          RERANK_NET_TEST_LAYERS,
      "sizes 0 2 2 1\n" RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS
          RERANK_NET_TEST_LAYERS,
      "sizes 65 2 2 1\n" RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS
          RERANK_NET_TEST_LAYERS,
      "sizes 2 65 2 1\n" RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS
          RERANK_NET_TEST_LAYERS,
      "sizes 2 2.5 2 1\n" RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS
          RERANK_NET_TEST_LAYERS,
      // The rows out of order, and a row left out.
      RERANK_NET_TEST_SIZES RERANK_NET_TEST_DEVIATIONS RERANK_NET_TEST_MEANS
          RERANK_NET_TEST_LAYERS,
      RERANK_NET_TEST_SIZES RERANK_NET_TEST_MEANS RERANK_NET_TEST_LAYERS,
      // A row one number short, and a row one number long.
      RERANK_NET_TEST_SIZES
      "mu 1\n" RERANK_NET_TEST_DEVIATIONS RERANK_NET_TEST_LAYERS,
      RERANK_NET_TEST_SIZES
      "mu 1 2 3\n" RERANK_NET_TEST_DEVIATIONS RERANK_NET_TEST_LAYERS,
      // A standard deviation of 0, and a number that is not finite.
      RERANK_NET_TEST_SIZES RERANK_NET_TEST_MEANS
      "sd 2 0\n" RERANK_NET_TEST_LAYERS,
      RERANK_NET_TEST_SIZES
      "mu 1 nan\n" RERANK_NET_TEST_DEVIATIONS RERANK_NET_TEST_LAYERS,
      // A power row with no weights.
      RERANK_NET_TEST_SIZES
      "power \n" RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS
          RERANK_NET_TEST_LAYERS,
      // The last row missing, and text after it.
      RERANK_NET_TEST_SIZES RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS
      "w 1 -1 2 0.5\nb 0.25 0.5\nw 0.5 1 -1 2\nb 0.25 -0.5\nw 2 -4\n",
      RERANK_NET_TEST_NET "b 1\n",
  };
  for (size_t case_idx = 0;
       case_idx < sizeof(invalid_contents) / sizeof(invalid_contents[0]);
       case_idx++) {
    error_code_t status;
    const RerankNet *rerank_net =
        load_rerank_net_contents(path, invalid_contents[case_idx], &status);
    assert(rerank_net == NULL);
    assert(status == ERROR_STATUS_RERANK_NET_INVALID_FILE);
  }
  // The valid file ends in a newline; without it, and with blank lines
  // after it, it still loads.
  error_code_t status;
  RerankNet *rerank_net = load_rerank_net_contents(
      path,
      RERANK_NET_TEST_SIZES RERANK_NET_TEST_MEANS RERANK_NET_TEST_DEVIATIONS
      "w 1 -1 2 0.5\nb 0.25 0.5\nw 0.5 1 -1 2\nb 0.25 -0.5\nw 2 -4\nb 0.125",
      &status);
  assert(rerank_net != NULL);
  rerank_net_destroy(rerank_net);
  rerank_net =
      load_rerank_net_contents(path, RERANK_NET_TEST_NET "\n\n", &status);
  assert(rerank_net != NULL);
  rerank_net_destroy(rerank_net);
}

// A file that cannot be read gives an error and no net.
static void test_rerank_net_missing_file(const char *directory) {
  char *path = get_formatted_string("%s/no_such_net.txt", directory);
  ErrorStack *error_stack = error_stack_create();
  const RerankNet *rerank_net = rerank_net_create(path, error_stack);
  assert(rerank_net == NULL);
  assert(!error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  free(path);
}

void test_rerank_net(void) {
  char *directory = test_platform_make_temporary_directory("magpie_rerank_");
  char *path = get_formatted_string("%s/net.txt", directory);
  test_rerank_net_eval(path);
  test_rerank_net_power_weights(path);
  test_rerank_net_rejections(path);
  test_rerank_net_missing_file(directory);
  free(path);
  test_platform_remove_directory_tree(directory);
  free(directory);
}
