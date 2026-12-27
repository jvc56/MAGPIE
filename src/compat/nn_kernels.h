// Small neural-network kernels in portable C, for the belief network
// (belief_net.c) and its observer network (observer_net.c).
//
// Every kernel has a plain C version that runs anywhere, and versions written
// with compiler intrinsics for the processors MAGPIE ships on:
//
//   arm64    NEON, which every arm64 processor has
//   x86-64   SSE2, which every x86-64 processor has, and AVX2 with FMA, used
//            when the processor and the operating system support them
//   wasm     128-bit SIMD, which a build has when it is compiled for it
//
// The version is chosen the first time a kernel runs. Nothing here allocates
// memory, keeps state between calls (beyond that choice) or needs a library
// other than libm, so the kernels may be called from any number of threads.
//
// Matrices are float32 and stored by rows. Unless a kernel says otherwise its
// output must not overlap its inputs.
#ifndef NN_KERNELS_H
#define NN_KERNELS_H

#include <stddef.h>

// ---------------------------------------------------------------- code paths

typedef enum {
  NNK_PATH_PORTABLE, // plain C, libm's expf and erff
  NNK_PATH_NEON,     // arm64
  NNK_PATH_SSE2,     // x86-64 baseline
  NNK_PATH_AVX2,     // x86-64 with AVX2 and FMA
  NNK_PATH_WASM,     // WebAssembly built with -msimd128
  NNK_PATH_COUNT,
} NnkPath;

// The path in use: the fastest this processor can run, unless nnk_set_path
// chose another.
NnkPath nnk_path(void);
const char *nnk_path_name(NnkPath path);
// Whether this build has the path and this processor can run it.
int nnk_path_available(NnkPath path);
// Switches every later call to the given path, for tests and timings. Returns
// 0 and changes nothing when the path is not available. Not meant to be
// called while other threads are running kernels.
int nnk_set_path(NnkPath path);

// ---------------------------------------------------------------- products

// c[m x n] = a[m x k] * b[k x n] + bias[n]. Each matrix has its own distance
// between rows (lda >= k, ldb >= n, ldc >= n). bias may be NULL.
void nnk_matmul(const float *a, int lda, const float *b, int ldb,
                const float *bias, float *c, int ldc, int m, int k, int n);

// y[rows x out] = x[rows x in] * wt + bias[out], where wt[in x out] is the
// transpose of the weight as PyTorch stores it. bias may be NULL.
void nnk_linear(const float *x, const float *wt, const float *bias, float *y,
                int rows, int in, int out);

// y[rows x out] = x[rows x in] * w^T + bias[out], where w[out x in] is the
// weight as PyTorch stores it. bias may be NULL. This is the better choice
// when there are few rows; with many, transpose the weight once and use
// nnk_linear.
void nnk_linear_wt(const float *x, const float *w, const float *bias, float *y,
                   int rows, int in, int out);

// 3x3 convolution with padding 1, stride 1 and no bias.
// x[ch_in][height * width], w[ch_out][ch_in][3][3], y[ch_out][height * width].
// work needs nnk_conv3x3_work(ch_in, height, width) floats.
size_t nnk_conv3x3_work(int ch_in, int height, int width);
void nnk_conv3x3(const float *x, const float *w, float *y, float *work,
                 int ch_in, int ch_out, int height, int width);

// The same convolution by Winograd's method, which works on 2x2 squares of
// the output at a time and needs 16 multiplications for each where the plain
// method needs 36: a little under half the work for an odd-sided board. Its
// rounding differs slightly more from the exact sum than the plain method's
// does (the test measures both).
//
// The weights are transformed once, when a network is loaded, into
// nnk_winograd_weights(ch_in, ch_out) floats; nnk_winograd_conv3x3 takes
// those in place of w, and nnk_winograd_work(...) floats of work space.
size_t nnk_winograd_weights(int ch_in, int ch_out);
void nnk_winograd_prepare(const float *w, float *prepared, int ch_in,
                          int ch_out);
size_t nnk_winograd_work(int ch_in, int ch_out, int height, int width);
void nnk_winograd_conv3x3(const float *x, const float *prepared, float *y,
                          float *work, int ch_in, int ch_out, int height,
                          int width);

// ---------------------------------------------------------------- norms

// Layer normalisation of each row: y = (x - mean) / sqrt(var + 1e-5) * w + b,
// with the mean and the variance taken over the row's d values. y may be x.
void nnk_layer_norm(const float *x, const float *w, const float *b, float *y,
                    int rows, int d);

// Group normalisation in place, with eps = 1e-5. x[channels][plane]; each
// group is channels / groups consecutive channels; w and b hold one gain and
// one shift for each channel.
void nnk_group_norm(float *x, const float *w, const float *b, int groups,
                    int channels, int plane);

// ---------------------------------------------------------------- activations
//
// Each works on n values and y may be x. Off the portable path they use their
// own exponential, within a few units in the last place of libm's (the test
// measures it), and give the same result for a value wherever it sits in the
// array.

// y = exp(x). The argument is limited to [-87.3, 88.0] first, so the result
// is never zero, subnormal or infinite.
void nnk_exp(const float *x, float *y, size_t n);

// y = x * sigmoid(x) = x / (1 + exp(-x)).
void nnk_silu(const float *x, float *y, size_t n);

// y = x * Phi(x) = 0.5 * x * (1 + erf(x / sqrt(2))), the exact GELU (not the
// tanh approximation).
void nnk_gelu(const float *x, float *y, size_t n);

// Turns each row of x[rows][n], rows ld apart, into exp(x - max) / sum: the
// softmax of the row. In place.
void nnk_softmax_rows(float *x, int rows, int n, int ld);

// ---------------------------------------------------------------- attention

// Multi-head self-attention over n tokens of width d, given the tokens after
// the layer's input projection: row i of qkv[n][3 * d] holds token i's
// queries for every head, then its keys, then its values, each head taking
// d / heads of them. For each head, out = softmax(q * k^T / sqrt(d / heads))
// * v, in that head's columns of out[n][d]. The output projection is left to
// the caller. scores is work space of n * n floats.
void nnk_attention(const float *qkv, int n, int d, int heads, float *out,
                   float *scores);

#endif
