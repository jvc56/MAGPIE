// Checks every kernel of nn_kernels.c against a straightforward reference in
// double precision, on random sizes and on the sizes the two networks use,
// for each code path this machine can run; and optionally times them.
//
// usage: nn_kernels_test [--exhaustive] [--bench] [path ...]
//   --exhaustive  checks exp, SiLU and GELU on every float32 value rather
//                 than on one value in 251 (about a minute for each path)
//   --bench       also prints timings
//   path          portable, neon, sse2 or avx2; all available by default
#include "nn_kernels.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
  SWEEP_STEP = 251,   // bit patterns skipped between the values of a sweep
  SWEEP_BATCH = 4096, // values handed to a kernel at a time
  BOARD = 15,
};

static int failures;

static void check(int ok, const char *what) {
  if (!ok) {
    failures++;
    printf("    FAILED: %s\n", what);
  }
}

// ---------------------------------------------------------------- helpers

static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;

static uint32_t rng_next(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 7;
  rng_state ^= rng_state << 17;
  return (uint32_t)(rng_state >> 32);
}

// Uniform in [-1, 1).
static float rng_float(void) {
  return (float)(rng_next() >> 8) * (2.0F / 16777216.0F) - 1.0F;
}

static int rng_int(int low, int high) {
  return low + (int)(rng_next() % (uint32_t)(high - low + 1));
}

// An array of `count` floats with `scale` times random values in it.
static float *random_array(size_t count, float scale) {
  float *values = malloc((count > 0 ? count : 1) * sizeof(float));
  if (values == NULL) {
    fprintf(stderr, "out of memory\n");
    exit(1);
  }
  for (size_t i = 0; i < count; i++) {
    values[i] = scale * rng_float();
  }
  return values;
}

static double seconds(void) { return (double)clock() / (double)CLOCKS_PER_SEC; }

// ---------------------------------------------------------------- products

// A marker for memory a kernel must leave alone.
static const float UNTOUCHED = -12345.0F;

// Checks nnk_matmul on one size. The matrices have rows further apart than
// they are wide by the given pads. Returns the largest error, as a fraction
// of the sum of the sizes of the terms of that value.
static double check_matmul(int m, int k, int n, int pad_a, int pad_b, int pad_c,
                           int with_bias) {
  const int lda = k + pad_a, ldb = n + pad_b, ldc = n + pad_c;
  float *a = random_array((size_t)m * lda, 1.0F);
  float *b = random_array((size_t)k * ldb, 1.0F);
  float *bias = random_array((size_t)n, 1.0F);
  float *c = malloc((size_t)m * ldc * sizeof(float));
  for (int i = 0; i < m * ldc; i++) {
    c[i] = UNTOUCHED;
  }
  nnk_matmul(a, lda, b, ldb, with_bias ? bias : NULL, c, ldc, m, k, n);
  double worst = 0.0;
  int clobbered = 0;
  for (int i = 0; i < m; i++) {
    for (int j = 0; j < ldc; j++) {
      const float got = c[(size_t)i * ldc + j];
      if (j >= n) {
        clobbered += got != UNTOUCHED;
        continue;
      }
      double want = with_bias ? bias[j] : 0.0;
      double size = fabs(want) + 1e-30;
      for (int p = 0; p < k; p++) {
        const double term =
            (double)a[(size_t)i * lda + p] * b[(size_t)p * ldb + j];
        want += term;
        size += fabs(term);
      }
      const double error = fabs(got - want) / size;
      if (!(error <= worst)) {
        worst = error;
      }
    }
  }
  check(clobbered == 0, "matmul wrote between the rows of c");
  free(a);
  free(b);
  free(bias);
  free(c);
  return worst;
}

// The same for nnk_linear (transposed = 0) and nnk_linear_wt (1).
static double check_linear(int rows, int in, int out, int transposed,
                           int with_bias) {
  float *x = random_array((size_t)rows * in, 1.0F);
  float *w = random_array((size_t)in * out, 1.0F);
  float *bias = random_array((size_t)out, 1.0F);
  float *y = malloc((size_t)rows * out * sizeof(float));
  if (transposed) {
    nnk_linear_wt(x, w, with_bias ? bias : NULL, y, rows, in, out);
  } else {
    nnk_linear(x, w, with_bias ? bias : NULL, y, rows, in, out);
  }
  double worst = 0.0;
  for (int r = 0; r < rows; r++) {
    for (int o = 0; o < out; o++) {
      double want = with_bias ? bias[o] : 0.0;
      double size = fabs(want) + 1e-30;
      for (int i = 0; i < in; i++) {
        const float weight =
            transposed ? w[(size_t)o * in + i] : w[(size_t)i * out + o];
        const double term = (double)x[(size_t)r * in + i] * weight;
        want += term;
        size += fabs(term);
      }
      const double error = fabs(y[(size_t)r * out + o] - want) / size;
      if (!(error <= worst)) {
        worst = error;
      }
    }
  }
  free(x);
  free(w);
  free(bias);
  free(y);
  return worst;
}

// Checks nnk_conv3x3 (winograd = 0) or nnk_winograd_conv3x3 (1).
static double check_conv(int ch_in, int ch_out, int height, int width,
                         int winograd) {
  const int plane = height * width;
  float *x = random_array((size_t)ch_in * plane, 1.0F);
  float *w = random_array((size_t)ch_out * ch_in * 9, 1.0F);
  float *y = malloc((size_t)ch_out * plane * sizeof(float));
  float *work;
  if (winograd) {
    float *prepared =
        malloc(nnk_winograd_weights(ch_in, ch_out) * sizeof(float));
    work =
        malloc(nnk_winograd_work(ch_in, ch_out, height, width) * sizeof(float));
    nnk_winograd_prepare(w, prepared, ch_in, ch_out);
    nnk_winograd_conv3x3(x, prepared, y, work, ch_in, ch_out, height, width);
    free(prepared);
  } else {
    work = malloc(nnk_conv3x3_work(ch_in, height, width) * sizeof(float));
    nnk_conv3x3(x, w, y, work, ch_in, ch_out, height, width);
  }
  double worst = 0.0;
  for (int o = 0; o < ch_out; o++) {
    for (int row = 0; row < height; row++) {
      for (int col = 0; col < width; col++) {
        double want = 0.0;
        double size = 1e-30;
        for (int c = 0; c < ch_in; c++) {
          for (int ky = 0; ky < 3; ky++) {
            for (int kx = 0; kx < 3; kx++) {
              const int from_row = row + ky - 1, from_col = col + kx - 1;
              if (from_row < 0 || from_row >= height || from_col < 0 ||
                  from_col >= width) {
                continue;
              }
              const double term =
                  (double)w[((size_t)o * ch_in + c) * 9 + ky * 3 + kx] *
                  x[(size_t)c * plane + from_row * width + from_col];
              want += term;
              size += fabs(term);
            }
          }
        }
        const double error =
            fabs(y[(size_t)o * plane + row * width + col] - want) / size;
        if (!(error <= worst)) {
          worst = error;
        }
      }
    }
  }
  free(x);
  free(w);
  free(y);
  free(work);
  return worst;
}

static void test_products(void) {
  // Random sizes, small enough to hit every edge of the blocks often.
  double worst = 0.0;
  for (int trial = 0; trial < 3000; trial++) {
    const double error =
        check_matmul(rng_int(1, 40), rng_int(1, 70), rng_int(1, 60),
                     rng_int(0, 3), rng_int(0, 3), rng_int(0, 3), trial % 2);
    worst = error > worst ? error : worst;
  }
  // More terms than the product takes at a time.
  for (int trial = 0; trial < 20; trial++) {
    const double error = check_matmul(rng_int(1, 20), rng_int(380, 1200),
                                      rng_int(1, 40), 1, 2, 3, trial % 2);
    worst = error > worst ? error : worst;
  }
  // The networks' sizes: {m, k, n, pad_a, pad_b, pad_c}.
  static const int sizes[][6] = {
      {253, 192, 576, 0, 0, 0},    // observer: queries, keys and values; fc1
      {253, 192, 192, 0, 0, 0},    // observer: attention output
      {253, 576, 192, 0, 0, 0},    // observer: fc2
      {253, 32, 253, 0, 0, 0},     // observer: attention scores of one head
      {253, 253, 32, 0, 544, 160}, // observer: attention applied to values
      {225, 62, 192, 0, 0, 0},     // observer: square features
      {27, 7, 192, 0, 0, 0},       // observer: tile features
      {1, 10, 192, 0, 0, 0},       // observer: game state
      {1, 192, 256, 0, 0, 0},      // observer: game state for the scorer
      {225, 192, 64, 0, 0, 0},     // observer: squares for the scorer
      {512, 297, 256, 0, 0, 0},    // observer: move scorer, first layer
      {512, 256, 256, 0, 0, 0},    // observer: move scorer, second layer
      {512, 256, 3, 0, 0, 1},      // observer: win, draw, loss
      {512, 256, 1, 0, 0, 3},      // observer: spread
      {512, 27, 128, 0, 0, 169},   // observer: leave
      {1350, 32, 64, 0, 0, 0},     // observer: square and letter products
      {128, 1152, 225, 0, 0, 0},   // belief: convolution
      {128, 306, 225, 0, 0, 0},    // belief: first convolution
  };
  for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
    const int *z = sizes[s];
    const double error = check_matmul(z[0], z[1], z[2], z[3], z[4], z[5], 1);
    worst = error > worst ? error : worst;
  }
  printf("  matmul: largest error %.2e of the size of a value's terms\n",
         worst);
  check(worst < 2e-6, "matmul differs from the reference");

  worst = 0.0;
  for (int trial = 0; trial < 1000; trial++) {
    const double error =
        check_linear(rng_int(1, 30), rng_int(1, 60), rng_int(1, 50), trial % 2,
                     (trial / 2) % 2);
    worst = error > worst ? error : worst;
  }
  // The belief network's sizes: {rows, in, out}.
  static const int linear_sizes[][3] = {
      {12, 36, 192},  {12, 192, 192}, {12, 192, 576}, {12, 192, 384},
      {12, 384, 192}, {1, 652, 192},  {1, 192, 192},  {27, 235, 192},
      {27, 192, 576}, {27, 576, 192}, {27, 192, 192}, {1, 192, 5},
      {27, 192, 32},
  };
  for (size_t s = 0; s < sizeof(linear_sizes) / sizeof(linear_sizes[0]); s++) {
    const int *z = linear_sizes[s];
    for (int transposed = 0; transposed < 2; transposed++) {
      const double error = check_linear(z[0], z[1], z[2], transposed, 1);
      worst = error > worst ? error : worst;
    }
  }
  printf("  linear, linear_wt: largest error %.2e\n", worst);
  check(worst < 2e-6, "linear differs from the reference");

  for (int winograd = 0; winograd < 2; winograd++) {
    worst = 0.0;
    for (int trial = 0; trial < 60; trial++) {
      const double error = check_conv(rng_int(1, 9), rng_int(1, 20),
                                      rng_int(1, 9), rng_int(1, 9), winograd);
      worst = error > worst ? error : worst;
    }
    const double stem = check_conv(34, 128, BOARD, BOARD, winograd);
    const double tower = check_conv(128, 128, BOARD, BOARD, winograd);
    worst = stem > worst ? stem : worst;
    worst = tower > worst ? tower : worst;
    printf("  %s: largest error %.2e\n",
           winograd ? "winograd_conv3x3" : "conv3x3", worst);
    check(worst < (winograd ? 4e-6 : 2e-6),
          "conv3x3 differs from the reference");
  }
}

// ---------------------------------------------------------------- norms

static double check_layer_norm(int rows, int d, int in_place) {
  float *x = random_array((size_t)rows * d, 3.0F);
  float *w = random_array((size_t)d, 1.0F);
  float *b = random_array((size_t)d, 1.0F);
  float *y = malloc((size_t)rows * d * sizeof(float));
  // Each row gets its own offset and spread.
  for (int r = 0; r < rows; r++) {
    const float offset = 2.0F * rng_float(),
                spread = 0.25F + 2.0F * fabsf(rng_float());
    for (int i = 0; i < d; i++) {
      x[(size_t)r * d + i] = offset + spread * x[(size_t)r * d + i];
    }
  }
  double *want = malloc((size_t)rows * d * sizeof(double));
  for (int r = 0; r < rows; r++) {
    double mean = 0.0, var = 0.0;
    for (int i = 0; i < d; i++) {
      mean += x[(size_t)r * d + i];
    }
    mean /= d;
    for (int i = 0; i < d; i++) {
      var += (x[(size_t)r * d + i] - mean) * (x[(size_t)r * d + i] - mean);
    }
    for (int i = 0; i < d; i++) {
      want[(size_t)r * d + i] =
          (x[(size_t)r * d + i] - mean) / sqrt(var / d + 1e-5) * w[i] + b[i];
    }
  }
  if (in_place) {
    nnk_layer_norm(x, w, b, x, rows, d);
  } else {
    nnk_layer_norm(x, w, b, y, rows, d);
  }
  const float *got = in_place ? x : y;
  double worst = 0.0;
  for (int i = 0; i < rows * d; i++) {
    const double error = fabs(got[i] - want[i]);
    if (!(error <= worst)) {
      worst = error;
    }
  }
  free(x);
  free(w);
  free(b);
  free(y);
  free(want);
  return worst;
}

static double check_group_norm(int groups, int channels, int plane) {
  const int total = channels * plane;
  float *x = random_array((size_t)total, 2.0F);
  float *w = random_array((size_t)channels, 1.0F);
  float *b = random_array((size_t)channels, 1.0F);
  for (int i = 0; i < total; i++) {
    x[i] += 0.7F * (float)(i / plane % 3);
  }
  double *want = malloc((size_t)total * sizeof(double));
  const int count = channels / groups * plane;
  for (int g = 0; g < groups; g++) {
    double mean = 0.0, var = 0.0;
    for (int i = 0; i < count; i++) {
      mean += x[g * count + i];
    }
    mean /= count;
    for (int i = 0; i < count; i++) {
      var += (x[g * count + i] - mean) * (x[g * count + i] - mean);
    }
    for (int i = 0; i < count; i++) {
      const int ch = (g * count + i) / plane;
      want[g * count + i] =
          (x[g * count + i] - mean) / sqrt(var / count + 1e-5) * w[ch] + b[ch];
    }
  }
  nnk_group_norm(x, w, b, groups, channels, plane);
  double worst = 0.0;
  for (int i = 0; i < total; i++) {
    const double error = fabs(x[i] - want[i]);
    if (!(error <= worst)) {
      worst = error;
    }
  }
  free(x);
  free(w);
  free(b);
  free(want);
  return worst;
}

static void test_norms(void) {
  double worst = 0.0;
  for (int trial = 0; trial < 300; trial++) {
    const double error =
        check_layer_norm(rng_int(1, 6), rng_int(1, 70), trial % 2);
    worst = error > worst ? error : worst;
  }
  const double trunk = check_layer_norm(253, 192, 0);
  const double scorer = check_layer_norm(512, 256, 1);
  worst = trunk > worst ? trunk : worst;
  worst = scorer > worst ? scorer : worst;
  printf("  layer_norm: largest error %.2e (values of size about 1)\n", worst);
  check(worst < 5e-6, "layer_norm differs from the reference");

  worst = 0.0;
  for (int trial = 0; trial < 100; trial++) {
    const int groups = rng_int(1, 4);
    const double error =
        check_group_norm(groups, groups * rng_int(1, 5), rng_int(1, 40));
    worst = error > worst ? error : worst;
  }
  const double tower = check_group_norm(8, 128, BOARD * BOARD);
  worst = tower > worst ? tower : worst;
  printf("  group_norm: largest error %.2e (values of size about 1)\n", worst);
  check(worst < 5e-6, "group_norm differs from the reference");
}

// ---------------------------------------------------------------- activations

typedef void (*MapKernel)(const float *x, float *y, size_t n);
typedef double (*MapReference)(double x);

static double exp_reference(double x) {
  // nnk_exp limits its argument.
  if (x > 88.0) {
    x = 88.0;
  }
  if (x < (double)-87.33654F) {
    x = (double)-87.33654F;
  }
  return exp(x);
}

static double silu_reference(double x) { return x / (1.0 + exp(-x)); }

static double gelu_reference(double x) {
  return 0.5 * x * erfc(-x * 0.70710678118654752440);
}

// What the networks compute today, in float32 with libm.
static double exp_libm(float x) { return (double)expf(x); }
static double silu_libm(float x) { return (double)(x / (1.0F + expf(-x))); }
static double gelu_libm(float x) {
  return (double)(0.5F * x * (1.0F + erff(x * 0.70710678118654752440F)));
}

// How far a kernel is from the exact value over a sweep. An error is
// measured against the larger of the exact value and 1 ("scaled"), which is
// the absolute error for the small values an activation mostly returns and
// the relative error for large ones; exp is measured relative to its value.
typedef struct MapErrors {
  double scaled, at_scaled;     // largest |kernel - exact| / max(|exact|, 1)
  double relative, at_relative; // largest |kernel - exact| / |exact|
  double from_libm, at_libm;    // the same as scaled, against libm's float32
  double libm_scaled;           // libm's float32 formula against exact
  double libm_relative;
  long count;
} MapErrors;

// Sweeps a kernel over the float32 values in [low, high], one in `step`.
static MapErrors sweep_map(MapKernel kernel, MapReference reference,
                           double (*libm)(float), float low, float high,
                           uint32_t step) {
  MapErrors errors = {0};
  float x[SWEEP_BATCH], y[SWEEP_BATCH];
  // Positive values in order of their bits, then negative ones.
  for (int sign = 0; sign < 2; sign++) {
    uint32_t bits = sign ? 0x80000000u : 0u;
    const uint32_t end = sign ? 0xFF800000u : 0x7F800000u; // infinity
    while (bits < end) {
      int filled = 0;
      while (filled < SWEEP_BATCH && bits < end) {
        float value;
        memcpy(&value, &bits, sizeof(value));
        if (value >= low && value <= high) {
          x[filled++] = value;
        }
        if (end - bits <= step) {
          bits = end;
        } else {
          bits += step;
        }
      }
      kernel(x, y, (size_t)filled);
      for (int i = 0; i < filled; i++) {
        const double exact = reference((double)x[i]);
        const double from_float = libm(x[i]);
        const double size = fabs(exact) > 1.0 ? fabs(exact) : 1.0;
        const double scaled = fabs(y[i] - exact) / size;
        // Relative error only where the exact value is an ordinary float.
        const int ordinary = fabs(exact) > 1.2e-38;
        const double relative =
            ordinary ? fabs(y[i] - exact) / fabs(exact) : 0.0;
        if (!(scaled <= errors.scaled)) {
          errors.scaled = scaled;
          errors.at_scaled = x[i];
        }
        if (!(relative <= errors.relative)) {
          errors.relative = relative;
          errors.at_relative = x[i];
        }
        if (!(fabs(y[i] - from_float) / size <= errors.from_libm)) {
          errors.from_libm = fabs(y[i] - from_float) / size;
          errors.at_libm = x[i];
        }
        if (fabs(from_float - exact) / size > errors.libm_scaled) {
          errors.libm_scaled = fabs(from_float - exact) / size;
        }
        if (ordinary &&
            fabs(from_float - exact) / fabs(exact) > errors.libm_relative) {
          errors.libm_relative = fabs(from_float - exact) / fabs(exact);
        }
        errors.count++;
      }
    }
  }
  return errors;
}

// 2^-24, half the distance between float32 values just above 1.
static const double HALF_STEP = 5.960464477539063e-08;

static void print_relative(const char *name, const char *range, MapErrors e) {
  printf(
      "  %s on %s (%ld values): largest relative error %.2e (%.2f half-steps "
      "of float32) at %.5g; libm's expf %.2e\n",
      name, range, e.count, e.relative, e.relative / HALF_STEP, e.at_relative,
      e.libm_relative);
}

static void print_scaled(const char *name, const char *range, MapErrors e) {
  printf(
      "  %s on %s (%ld values): largest error %.2e at %.5g; the float32 "
      "formula with libm has %.2e; the two differ by at most %.2e, at %.5g\n",
      name, range, e.count, e.scaled, e.at_scaled, e.libm_scaled, e.from_libm,
      e.at_libm);
}

// The same value must give the same result wherever it is in the array, and
// a kernel must work in place and leave what follows its output alone.
static void check_map_layout(MapKernel kernel, const char *name) {
  char what[96];
  float x[41], y[42], alone[41];
  for (int i = 0; i < 41; i++) {
    x[i] = 6.0F * rng_float();
    kernel(&x[i], &alone[i], 1);
  }
  for (int n = 0; n <= 41; n++) {
    for (int i = 0; i < 42; i++) {
      y[i] = UNTOUCHED;
    }
    kernel(x, y, (size_t)n);
    int same = y[n] == UNTOUCHED;
    for (int i = 0; i < n; i++) {
      same = same && memcmp(&y[i], &alone[i], sizeof(float)) == 0;
    }
    if (!same) {
      snprintf(what, sizeof(what), "%s of %d values differs from one at a time",
               name, n);
      check(0, what);
    }
  }
  memcpy(y, x, sizeof(x));
  kernel(y, y, 41);
  snprintf(what, sizeof(what), "%s in place", name);
  check(memcmp(y, alone, sizeof(alone)) == 0, what);
  const float special[4] = {NAN, 0.0F, -0.0F, 1.0F};
  float out[4];
  kernel(special, out, 4);
  snprintf(what, sizeof(what), "%s of NaN is not NaN", name);
  check(isnan(out[0]) && !isnan(out[1]) && !isnan(out[2]) && !isnan(out[3]),
        what);
}

static void test_activations(int exhaustive) {
  const uint32_t step = exhaustive ? 1 : SWEEP_STEP;
  // exp: everywhere, where the result is limited to [1.2e-38, 1.7e38].
  MapErrors e =
      sweep_map(nnk_exp, exp_reference, exp_libm, -87.33654F, 88.0F, step);
  print_relative("exp", "[-87.3, 88]", e);
  check(e.relative < 2.4e-7, "exp is off by more than 4 half-steps");
  e = sweep_map(nnk_exp, exp_reference, exp_libm, -INFINITY, INFINITY,
                step * 16);
  check(e.relative < 2.4e-7, "exp outside its limits");
  check_map_layout(nnk_exp, "exp");

  // SiLU and GELU over every finite float. Errors are against the larger of
  // the exact value and 1 (see MapErrors).
  e = sweep_map(nnk_silu, silu_reference, silu_libm, -3.4e38F, 3.4e38F, step);
  print_scaled("silu", "all finite values", e);
  check(e.scaled < 2.4e-7, "silu differs from the reference");
  check_map_layout(nnk_silu, "silu");

  e = sweep_map(nnk_gelu, gelu_reference, gelu_libm, -3.4e38F, 3.4e38F, step);
  print_scaled("gelu", "all finite values", e);
  check(e.scaled < 2.4e-7, "gelu differs from the reference");
  check_map_layout(nnk_gelu, "gelu");

  // Softmax: rows of every length the vector code treats differently.
  static const int lengths[] = {1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 27, 253};
  double worst = 0.0, worst_total = 0.0;
  for (size_t l = 0; l < sizeof(lengths) / sizeof(lengths[0]); l++) {
    const int n = lengths[l], rows = 9, ld = n + 3;
    float *x = random_array((size_t)rows * ld, 8.0F);
    float *before = malloc((size_t)rows * ld * sizeof(float));
    memcpy(before, x, (size_t)rows * ld * sizeof(float));
    nnk_softmax_rows(x, rows, n, ld);
    for (int r = 0; r < rows; r++) {
      const float *in = before + (size_t)r * ld;
      double top = in[0], total = 0.0, got_total = 0.0;
      for (int j = 1; j < n; j++) {
        top = in[j] > top ? in[j] : top;
      }
      for (int j = 0; j < n; j++) {
        total += exp(in[j] - top);
      }
      for (int j = 0; j < n; j++) {
        const double error =
            fabs(x[(size_t)r * ld + j] - exp(in[j] - top) / total);
        worst = error > worst ? error : worst;
        got_total += x[(size_t)r * ld + j];
      }
      worst_total = fabs(got_total - 1.0) > worst_total ? fabs(got_total - 1.0)
                                                        : worst_total;
      for (int j = n; j < ld; j++) {
        check(x[(size_t)r * ld + j] == in[j], "softmax wrote between rows");
      }
    }
    free(x);
    free(before);
  }
  printf("  softmax_rows: largest error %.2e; rows sum to 1 within %.2e\n",
         worst, worst_total);
  check(worst < 3e-7 && worst_total < 2e-6,
        "softmax differs from the reference");
}

// ---------------------------------------------------------------- attention

static double check_attention(int n, int d, int heads) {
  const int dh = d / heads;
  float *qkv = random_array((size_t)n * 3 * d, 1.5F);
  float *out = malloc((size_t)n * d * sizeof(float));
  float *scores = malloc((size_t)n * n * sizeof(float));
  double *weights = malloc((size_t)n * sizeof(double));
  nnk_attention(qkv, n, d, heads, out, scores);
  double worst = 0.0;
  for (int h = 0; h < heads; h++) {
    for (int i = 0; i < n; i++) {
      const float *q = qkv + (size_t)i * 3 * d + h * dh;
      double top = -INFINITY, total = 0.0;
      for (int j = 0; j < n; j++) {
        const float *k = qkv + (size_t)j * 3 * d + d + h * dh;
        double dot = 0.0;
        for (int e = 0; e < dh; e++) {
          dot += (double)q[e] * k[e];
        }
        weights[j] = dot / sqrt((double)dh);
        top = weights[j] > top ? weights[j] : top;
      }
      for (int j = 0; j < n; j++) {
        weights[j] = exp(weights[j] - top);
        total += weights[j];
      }
      for (int e = 0; e < dh; e++) {
        double want = 0.0;
        for (int j = 0; j < n; j++) {
          want +=
              weights[j] / total * qkv[(size_t)j * 3 * d + 2 * d + h * dh + e];
        }
        const double error = fabs(out[(size_t)i * d + h * dh + e] - want);
        if (!(error <= worst)) {
          worst = error;
        }
      }
    }
  }
  free(qkv);
  free(out);
  free(scores);
  free(weights);
  return worst;
}

static void test_attention(void) {
  double worst = 0.0;
  for (int trial = 0; trial < 200; trial++) {
    const int heads = rng_int(1, 4);
    const double error =
        check_attention(rng_int(1, 30), heads * rng_int(1, 20), heads);
    worst = error > worst ? error : worst;
  }
  // The belief network's history and tile layers, and the observer's trunk.
  const double history = check_attention(12, 192, 6);
  const double tiles = check_attention(27, 192, 6);
  const double trunk = check_attention(253, 192, 6);
  worst = history > worst ? history : worst;
  worst = tiles > worst ? tiles : worst;
  worst = trunk > worst ? trunk : worst;
  printf("  attention: largest error %.2e (values of size about 1)\n", worst);
  check(worst < 5e-6, "attention differs from the reference");
}

// ---------------------------------------------------------------- timings

// Runs a product of the given size for about a fifth of a second and prints
// its rate.
static void bench_matmul(const char *what, int m, int k, int n) {
  float *a = random_array((size_t)m * k, 1.0F);
  float *b = random_array((size_t)k * n, 1.0F);
  float *c = malloc((size_t)m * n * sizeof(float));
  long runs = 0;
  const double start = seconds();
  double elapsed = 0.0;
  while (elapsed < 0.2) {
    nnk_matmul(a, k, b, n, NULL, c, n, m, k, n);
    runs++;
    elapsed = seconds() - start;
  }
  printf("    %-44s %4d x %4d x %4d: %8.1F us, %6.1F billion multiply-adds a "
         "second\n",
         what, m, k, n, 1e6 * elapsed / (double)runs,
         (double)runs * m * k * n / elapsed * 1e-9);
  free(a);
  free(b);
  free(c);
}

static void bench_map(const char *what, MapKernel kernel) {
  const size_t n = 253 * 576;
  float *x = random_array(n, 4.0F);
  float *y = malloc(n * sizeof(float));
  long runs = 0;
  const double start = seconds();
  double elapsed = 0.0;
  while (elapsed < 0.2) {
    kernel(x, y, n);
    runs++;
    elapsed = seconds() - start;
  }
  printf("    %-44s %.2f ns a value\n", what,
         1e9 * elapsed / ((double)runs * (double)n));
  free(x);
  free(y);
}

static void bench(void) {
  bench_matmul("observer: queries, keys, values; fc1", 253, 192, 576);
  bench_matmul("observer: fc2", 253, 576, 192);
  bench_matmul("observer: attention output", 253, 192, 192);
  bench_matmul("observer: attention scores, one head", 253, 32, 253);
  bench_matmul("observer: attention applied, one head", 253, 253, 32);
  bench_matmul("observer: move scorer, first layer", 512, 297, 256);
  bench_matmul("belief: convolution as a product", 128, 1152, 225);
  {
    float *x = random_array((size_t)128 * 225, 1.0F);
    float *w = random_array((size_t)128 * 128 * 9, 1.0F);
    float *y = malloc((size_t)128 * 225 * sizeof(float));
    float *work = malloc(nnk_conv3x3_work(128, BOARD, BOARD) * sizeof(float));
    long runs = 0;
    const double start = seconds();
    double elapsed = 0.0;
    while (elapsed < 0.2) {
      nnk_conv3x3(x, w, y, work, 128, 128, BOARD, BOARD);
      runs++;
      elapsed = seconds() - start;
    }
    printf("    %-44s %8.1F us, %6.1F billion multiply-adds a second\n",
           "belief: conv3x3, 128 to 128 channels", 1e6 * elapsed / (double)runs,
           (double)runs * 128 * 1152 * 225 / elapsed * 1e-9);
    float *prepared = malloc(nnk_winograd_weights(128, 128) * sizeof(float));
    float *more =
        malloc(nnk_winograd_work(128, 128, BOARD, BOARD) * sizeof(float));
    nnk_winograd_prepare(w, prepared, 128, 128);
    runs = 0;
    const double start2 = seconds();
    elapsed = 0.0;
    while (elapsed < 0.2) {
      nnk_winograd_conv3x3(x, prepared, y, more, 128, 128, BOARD, BOARD);
      runs++;
      elapsed = seconds() - start2;
    }
    printf("    %-44s %8.1F us\n", "belief: the same by Winograd's method",
           1e6 * elapsed / (double)runs);
    free(prepared);
    free(more);
    free(x);
    free(w);
    free(y);
    free(work);
  }
  bench_map("exp", nnk_exp);
  bench_map("silu", nnk_silu);
  bench_map("gelu", nnk_gelu);
  {
    float *x = random_array((size_t)253 * 192, 1.0F);
    float *w = random_array(192, 1.0F);
    float *y = malloc((size_t)253 * 192 * sizeof(float));
    long runs = 0;
    const double start = seconds();
    double elapsed = 0.0;
    while (elapsed < 0.2) {
      nnk_layer_norm(x, w, w, y, 253, 192);
      runs++;
      elapsed = seconds() - start;
    }
    printf("    %-44s %.2f ns a value\n", "layer_norm, 253 rows of 192",
           1e9 * elapsed / ((double)runs * 253 * 192));
    runs = 0;
    const double start2 = seconds();
    elapsed = 0.0;
    float *attn = random_array((size_t)253 * 253, 4.0F);
    while (elapsed < 0.2) {
      nnk_softmax_rows(attn, 253, 253, 253);
      runs++;
      elapsed = seconds() - start2;
    }
    printf("    %-44s %.2f ns a value\n", "softmax_rows, 253 rows of 253",
           1e9 * elapsed / ((double)runs * 253 * 253));
    free(attn);
    free(x);
    free(w);
    free(y);
  }
}

int main(int argc, char **argv) {
  int exhaustive = 0, timings = 0, named = 0;
  int wanted[NNK_PATH_COUNT] = {0};
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--exhaustive") == 0) {
      exhaustive = 1;
      continue;
    }
    if (strcmp(argv[i], "--bench") == 0) {
      timings = 1;
      continue;
    }
    int known = 0;
    for (int path = 0; path < NNK_PATH_COUNT; path++) {
      if (strcmp(argv[i], nnk_path_name((NnkPath)path)) == 0) {
        wanted[path] = 1;
        named = 1;
        known = 1;
      }
    }
    if (!known) {
      fprintf(stderr, "usage: %s [--exhaustive] [--bench] [path ...]\n",
              argv[0]);
      return 2;
    }
  }
  printf("path chosen for this processor: %s\n", nnk_path_name(nnk_path()));
  int tested = 0;
  for (int path = 0; path < NNK_PATH_COUNT; path++) {
    if (named && !wanted[path]) {
      continue;
    }
    if (!nnk_set_path((NnkPath)path)) {
      if (named) {
        printf("%s: not available on this machine\n",
               nnk_path_name((NnkPath)path));
        failures++;
      }
      continue;
    }
    printf("%s:\n", nnk_path_name(nnk_path()));
    rng_state = 0x9E3779B97F4A7C15ULL;
    test_products();
    test_norms();
    test_attention();
    test_activations(exhaustive);
    if (timings) {
      bench();
    }
    tested++;
  }
  printf("%s: %d paths tested, %d checks failed\n",
         failures == 0 ? "PASS" : "FAIL", tested, failures);
  return failures == 0 ? 0 : 1;
}
