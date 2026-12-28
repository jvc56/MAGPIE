#include "nn_kernels.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

// Which instruction sets this build has. The architecture macros are those of
// GCC and Clang, then those of Microsoft's compiler.
#if defined(__aarch64__) || defined(_M_ARM64)
#define NNK_HAVE_NEON 1
#include <arm_neon.h>
#elif defined(__x86_64__) || defined(_M_X64)
#define NNK_HAVE_X86 1
#include <immintrin.h>
#if !defined(__GNUC__) && defined(_MSC_VER)
#include <intrin.h>
#endif
#elif defined(__wasm_simd128__)
// Makefile-wasm compiles this file, and no other, with -msimd128.
#define NNK_HAVE_WASM 1
#include <wasm_simd128.h>
#endif

// Lets one function use AVX2 and FMA in a file compiled for the baseline
// (-march=nehalem in MAGPIE's portable builds). GCC and Clang need to be
// told; Microsoft's compiler accepts any intrinsic anywhere.
#if defined(__GNUC__) || defined(__clang__)
#define NNK_TARGET_AVX2 __attribute__((target("avx2,fma")))
#else
#define NNK_TARGET_AVX2
#endif

// The path is chosen once. Where the compiler has C11 atomics the choice is
// stored in one, so that threads making their first calls together do not
// race; elsewhere it is a plain pointer, and every thread that finds it unset
// stores the same value.
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L &&                \
    !defined(__STDC_NO_ATOMICS__)
#include <stdatomic.h>
#define NNK_ATOMIC _Atomic
#else
#define NNK_ATOMIC
#endif

// Terms of a product taken at a time; sets the size of the strip of b that
// the product keeps on the stack (NNK_KC * 16 floats at most, 24 KB).
enum { NNK_KC = 384 };

// One implementation of every kernel.
typedef struct NnkOps {
  NnkPath path;
  // c[m x n] = a[m x k] * b[k x n] + c, or + first[n] in every row when
  // first is not NULL; see gemm in nn_kernels_impl.h. k is at least 1.
  void (*gemm)(int m, int n, int k, const float *a, ptrdiff_t lda,
               const float *b, ptrdiff_t b_step_k, ptrdiff_t b_step_n, float *c,
               ptrdiff_t c_step_m, ptrdiff_t c_step_n, const float *first);
  // The input of a 3x3 convolution unfolded; see unfold3x3 there.
  void (*unfold3x3)(const float *x, float *out, int ch_in, int height,
                    int width);
  void (*exp)(const float *x, float *y, size_t n);
  void (*silu)(const float *x, float *y, size_t n);
  void (*gelu)(const float *x, float *y, size_t n);
  // The softmax of scale * x, for each row.
  void (*softmax_rows)(float *x, int rows, int n, ptrdiff_t ld, float scale);
  void (*layer_norm)(const float *x, const float *w, const float *b, float *y,
                     int rows, int d);
  void (*group_norm)(float *x, const float *w, const float *b, int groups,
                     int channels, int plane);
} NnkOps;

// ---------------------------------------------------------------- plain C
//
// The path for processors with neither NEON nor SSE2 (WebAssembly, 32-bit
// builds). Its results are those of the loops the networks had before these
// kernels: sums in the same order, libm's expf and erff.

static void portable_gemm(int m, int n, int k, const float *a, ptrdiff_t lda,
                          const float *b, ptrdiff_t b_step_k,
                          ptrdiff_t b_step_n, float *c, ptrdiff_t c_step_m,
                          ptrdiff_t c_step_n, const float *first) {
  if (first != NULL) {
    for (int i = 0; i < m; i++) {
      for (int j = 0; j < n; j++) {
        c[(ptrdiff_t)i * c_step_m + (ptrdiff_t)j * c_step_n] = first[j];
      }
    }
  }
  if (b_step_n != 1 || c_step_n != 1) {
    // b or c is transposed: one value of c at a time.
    for (int i = 0; i < m; i++) {
      const float *arow = a + (ptrdiff_t)i * lda;
      for (int j = 0; j < n; j++) {
        const float *bcol = b + (ptrdiff_t)j * b_step_n;
        float sum = 0.0F;
        for (int p = 0; p < k; p++) {
          sum += arow[p] * bcol[(ptrdiff_t)p * b_step_k];
        }
        c[(ptrdiff_t)i * c_step_m + (ptrdiff_t)j * c_step_n] += sum;
      }
    }
    return;
  }
  for (int i = 0; i < m; i++) {
    const float *arow = a + (ptrdiff_t)i * lda;
    float *row = c + (ptrdiff_t)i * c_step_m;
    // Four terms a pass, so that the row of c is loaded and stored a quarter
    // as often; a compiler can turn the loop over j into vector code.
    int p = 0;
    for (; p + 4 <= k; p += 4) {
      const float a0 = arow[p];
      const float a1 = arow[p + 1];
      const float a2 = arow[p + 2];
      const float a3 = arow[p + 3];
      const float *b0 = b + (ptrdiff_t)p * b_step_k;
      const float *b1 = b0 + b_step_k;
      const float *b2 = b1 + b_step_k;
      const float *b3 = b2 + b_step_k;
      for (int j = 0; j < n; j++) {
        row[j] =
            (((row[j] + a0 * b0[j]) + a1 * b1[j]) + a2 * b2[j]) + a3 * b3[j];
      }
    }
    for (; p < k; p++) {
      const float av = arow[p];
      const float *brow = b + (ptrdiff_t)p * b_step_k;
      for (int j = 0; j < n; j++) {
        row[j] += av * brow[j];
      }
    }
  }
}

static void portable_unfold3x3(const float *x, float *out, int ch_in,
                               int height, int width) {
  const size_t plane = (size_t)height * (size_t)width;
  for (int ch = 0; ch < ch_in; ch++) {
    const float *source = x + (size_t)ch * plane;
    for (int ky = 0; ky < 3; ky++) {
      for (int kx = 0; kx < 3; kx++) {
        float *shifted = out + (size_t)(ch * 9 + ky * 3 + kx) * plane;
        for (int row = 0; row < height; row++) {
          const int from_row = row + ky - 1;
          for (int col = 0; col < width; col++) {
            const int from_col = col + kx - 1;
            shifted[(size_t)row * (size_t)width + col] =
                (from_row < 0 || from_row >= height || from_col < 0 ||
                 from_col >= width)
                    ? 0.0F
                    : source[(size_t)from_row * (size_t)width + from_col];
          }
        }
      }
    }
  }
}

static void portable_exp(const float *x, float *y, size_t n) {
  for (size_t i = 0; i < n; i++) {
    float v = x[i];
    // The limits of nnk_exp, written so that a NaN passes through.
    if (v > 88.0F) {
      v = 88.0F;
    }
    if (v < -87.33654F) {
      v = -87.33654F;
    }
    y[i] = expf(v);
  }
}

static void portable_silu(const float *x, float *y, size_t n) {
  for (size_t i = 0; i < n; i++) {
    y[i] = x[i] / (1.0F + expf(-x[i]));
  }
}

static void portable_gelu(const float *x, float *y, size_t n) {
  for (size_t i = 0; i < n; i++) {
    y[i] = 0.5F * x[i] * (1.0F + erff(x[i] * 0.70710678118654752440F));
  }
}

static void portable_softmax_rows(float *x, int rows, int n, ptrdiff_t ld,
                                  float scale) {
  for (int r = 0; r < rows; r++) {
    float *row = x + (ptrdiff_t)r * ld;
    float top = row[0];
    for (int j = 1; j < n; j++) {
      if (row[j] > top) {
        top = row[j];
      }
    }
    float total = 0.0F;
    for (int j = 0; j < n; j++) {
      row[j] = expf((row[j] - top) * scale);
      total += row[j];
    }
    for (int j = 0; j < n; j++) {
      row[j] /= total;
    }
  }
}

static void portable_layer_norm(const float *x, const float *w, const float *b,
                                float *y, int rows, int d) {
  for (int r = 0; r < rows; r++) {
    const float *xr = x + (size_t)r * (size_t)d;
    float *yr = y + (size_t)r * (size_t)d;
    double mean = 0.0;
    for (int i = 0; i < d; i++) {
      mean += xr[i];
    }
    mean /= d;
    double var = 0.0;
    for (int i = 0; i < d; i++) {
      var += (xr[i] - mean) * (xr[i] - mean);
    }
    const float scale = (float)(1.0 / sqrt(var / d + 1e-5));
    for (int i = 0; i < d; i++) {
      yr[i] = (xr[i] - (float)mean) * scale * w[i] + b[i];
    }
  }
}

static void portable_group_norm(float *x, const float *w, const float *b,
                                int groups, int channels, int plane) {
  const int per_group = channels / groups;
  const size_t count = (size_t)per_group * (size_t)plane;
  for (int g = 0; g < groups; g++) {
    float *base = x + (size_t)g * count;
    double mean = 0.0;
    for (size_t i = 0; i < count; i++) {
      mean += base[i];
    }
    mean /= (double)count;
    double var = 0.0;
    for (size_t i = 0; i < count; i++) {
      var += (base[i] - mean) * (base[i] - mean);
    }
    const float scale = (float)(1.0 / sqrt(var / (double)count + 1e-5));
    for (int ch = 0; ch < per_group; ch++) {
      const float gain = w[g * per_group + ch] * scale;
      const float shift = b[g * per_group + ch];
      float *values = base + (size_t)ch * (size_t)plane;
      for (int i = 0; i < plane; i++) {
        values[i] = (values[i] - (float)mean) * gain + shift;
      }
    }
  }
}

static const NnkOps portable_ops = {
    NNK_PATH_PORTABLE,     portable_gemm,       portable_unfold3x3,
    portable_exp,          portable_silu,       portable_gelu,
    portable_softmax_rows, portable_layer_norm, portable_group_norm,
};

// ---------------------------------------------------------------- vector code
//
// nn_kernels_impl.h holds the kernels, written with the macros defined here:
// the float vector NNK_VF of NNK_VW values, the int32 vector NNK_VI, and
//
//   NNK_VLOAD(p), NNK_VSTORE(p, v)   unaligned load and store
//   NNK_VSET1(x), NNK_VZERO()
//   NNK_VADD, NNK_VSUB, NNK_VMUL, NNK_VDIV
//   NNK_VFMA(acc, a, b)              acc + a * b
//   NNK_VFNMA(acc, a, b)             acc - a * b
//   NNK_VMIN(a, b), NNK_VMAX(a, b)   a NaN in a gives a NaN
//   NNK_VABS(a)
//   NNK_VROUND_I(a)                  to the nearest int32
//   NNK_VI2F(n)                      int32 to float
//   NNK_VPOW2(n)                     2^n as a float, for -126 <= n <= 127
//   NNK_VHSUM(a), NNK_VHMAX(a)       the sum and the largest of the values

#ifdef NNK_HAVE_NEON

#define NNK_FN(name) neon_##name
#define NNK_TARGET
#define NNK_VW 4
// 6 rows by 12 columns: 18 running sums, 3 vectors of b and 6 of a in the
// 32 registers.
#define NNK_NV 3
#define NNK_VF float32x4_t
#define NNK_VI int32x4_t
#define NNK_VLOAD(p) vld1q_f32(p)
#define NNK_VSTORE(p, v) vst1q_f32(p, v)
#define NNK_VSET1(x) vdupq_n_f32(x)
#define NNK_VZERO() vdupq_n_f32(0.0F)
#define NNK_VADD(a, b) vaddq_f32(a, b)
#define NNK_VSUB(a, b) vsubq_f32(a, b)
#define NNK_VMUL(a, b) vmulq_f32(a, b)
#define NNK_VDIV(a, b) vdivq_f32(a, b)
#define NNK_VFMA(acc, a, b) vfmaq_f32(acc, a, b)
#define NNK_VFNMA(acc, a, b) vfmsq_f32(acc, a, b)
#define NNK_VMIN(a, b) vminq_f32(a, b)
#define NNK_VMAX(a, b) vmaxq_f32(a, b)
#define NNK_VABS(a) vabsq_f32(a)
#define NNK_VROUND_I(a) vcvtnq_s32_f32(a)
#define NNK_VI2F(n) vcvtq_f32_s32(n)
#define NNK_VPOW2(n)                                                           \
  vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(n, vdupq_n_s32(127)), 23))
#define NNK_VHSUM(a) vaddvq_f32(a)
#define NNK_VHMAX(a) vmaxvq_f32(a)
// The product's inner loop: four values of row r of a at a time, each
// multiplying a vector of b from its lane of the register.
#define NNK_UK_LANES 4
#define NNK_UK_LOAD_ROW(r, x) const float32x4_t v##r = vld1q_f32(a##r + p);
#define NNK_UK_LOAD_ROW_ONE(r, x)                                              \
  const float32x4_t v##r = vld1q_dup_f32(a##r + p);
#define NNK_UK_VALUE(r)
#define NNK_UK_FMA(acc, b, r, lane) vfmaq_laneq_f32(acc, b, v##r, lane)

#include "nn_kernels_impl.h"

static const NnkOps neon_ops = {
    NNK_PATH_NEON,     neon_gemm,       neon_unfold3x3,
    neon_exp,          neon_silu,       neon_gelu,
    neon_softmax_rows, neon_layer_norm, neon_group_norm,
};

#endif // NNK_HAVE_NEON

#ifdef NNK_HAVE_X86

// SSE2: no fused multiply-add, so a product is rounded before it is added.

static inline float sse2_hsum(__m128 a) {
  const __m128 pairs = _mm_add_ps(a, _mm_movehl_ps(a, a));
  return _mm_cvtss_f32(_mm_add_ss(pairs, _mm_shuffle_ps(pairs, pairs, 1)));
}

static inline float sse2_hmax(__m128 a) {
  const __m128 pairs = _mm_max_ps(a, _mm_movehl_ps(a, a));
  return _mm_cvtss_f32(_mm_max_ss(pairs, _mm_shuffle_ps(pairs, pairs, 1)));
}

#define NNK_FN(name) sse2_##name
#define NNK_TARGET
#define NNK_VW 4
// 6 rows by 8 columns: 12 running sums, 2 vectors of b, the value of a and
// its product fill the 16 registers.
#define NNK_NV 2
#define NNK_VF __m128
#define NNK_VI __m128i
#define NNK_VLOAD(p) _mm_loadu_ps(p)
#define NNK_VSTORE(p, v) _mm_storeu_ps(p, v)
#define NNK_VSET1(x) _mm_set1_ps(x)
#define NNK_VZERO() _mm_setzero_ps()
#define NNK_VADD(a, b) _mm_add_ps(a, b)
#define NNK_VSUB(a, b) _mm_sub_ps(a, b)
#define NNK_VMUL(a, b) _mm_mul_ps(a, b)
#define NNK_VDIV(a, b) _mm_div_ps(a, b)
#define NNK_VFMA(acc, a, b) _mm_add_ps(acc, _mm_mul_ps(a, b))
#define NNK_VFNMA(acc, a, b) _mm_sub_ps(acc, _mm_mul_ps(a, b))
// minps and maxps return their second operand when either is a NaN.
#define NNK_VMIN(a, b) _mm_min_ps(b, a)
#define NNK_VMAX(a, b) _mm_max_ps(b, a)
#define NNK_VABS(a) _mm_andnot_ps(_mm_set1_ps(-0.0F), a)
#define NNK_VROUND_I(a) _mm_cvtps_epi32(a)
#define NNK_VI2F(n) _mm_cvtepi32_ps(n)
#define NNK_VPOW2(n)                                                           \
  _mm_castsi128_ps(_mm_slli_epi32(_mm_add_epi32(n, _mm_set1_epi32(127)), 23))
#define NNK_VHSUM(a) sse2_hsum(a)
#define NNK_VHMAX(a) sse2_hmax(a)
// The product's inner loop: one value of row r of a in every lane.
#define NNK_UK_LANES 1
#define NNK_UK_VALUE(r) const __m128 v##r = _mm_load1_ps(a##r + p);
#define NNK_UK_FMA(acc, b, r, lane) _mm_add_ps(acc, _mm_mul_ps(b, v##r))

#include "nn_kernels_impl.h"

static const NnkOps sse2_ops = {
    NNK_PATH_SSE2,     sse2_gemm,       sse2_unfold3x3,
    sse2_exp,          sse2_silu,       sse2_gelu,
    sse2_softmax_rows, sse2_layer_norm, sse2_group_norm,
};

#undef NNK_FN
#undef NNK_TARGET
#undef NNK_VW
#undef NNK_NV
#undef NNK_VF
#undef NNK_VI
#undef NNK_VLOAD
#undef NNK_VSTORE
#undef NNK_VSET1
#undef NNK_VZERO
#undef NNK_VADD
#undef NNK_VSUB
#undef NNK_VMUL
#undef NNK_VDIV
#undef NNK_VFMA
#undef NNK_VFNMA
#undef NNK_VMIN
#undef NNK_VMAX
#undef NNK_VABS
#undef NNK_VROUND_I
#undef NNK_VI2F
#undef NNK_VPOW2
#undef NNK_VHSUM
#undef NNK_VHMAX
#undef NNK_UK_LANES
#undef NNK_UK_VALUE
#undef NNK_UK_FMA

// AVX2 with FMA: vectors of 8.

NNK_TARGET_AVX2 static inline float avx2_hsum(__m256 a) {
  return sse2_hsum(
      _mm_add_ps(_mm256_castps256_ps128(a), _mm256_extractf128_ps(a, 1)));
}

NNK_TARGET_AVX2 static inline float avx2_hmax(__m256 a) {
  return sse2_hmax(
      _mm_max_ps(_mm256_castps256_ps128(a), _mm256_extractf128_ps(a, 1)));
}

#define NNK_FN(name) avx2_##name
#define NNK_TARGET NNK_TARGET_AVX2
#define NNK_VW 8
// 6 rows by 16 columns: 12 running sums, 2 vectors of b and the value of a
// in 15 of the 16 registers.
#define NNK_NV 2
#define NNK_VF __m256
#define NNK_VI __m256i
#define NNK_VLOAD(p) _mm256_loadu_ps(p)
#define NNK_VSTORE(p, v) _mm256_storeu_ps(p, v)
#define NNK_VSET1(x) _mm256_set1_ps(x)
#define NNK_VZERO() _mm256_setzero_ps()
#define NNK_VADD(a, b) _mm256_add_ps(a, b)
#define NNK_VSUB(a, b) _mm256_sub_ps(a, b)
#define NNK_VMUL(a, b) _mm256_mul_ps(a, b)
#define NNK_VDIV(a, b) _mm256_div_ps(a, b)
#define NNK_VFMA(acc, a, b) _mm256_fmadd_ps(a, b, acc)
#define NNK_VFNMA(acc, a, b) _mm256_fnmadd_ps(a, b, acc)
#define NNK_VMIN(a, b) _mm256_min_ps(b, a)
#define NNK_VMAX(a, b) _mm256_max_ps(b, a)
#define NNK_VABS(a) _mm256_andnot_ps(_mm256_set1_ps(-0.0F), a)
#define NNK_VROUND_I(a) _mm256_cvtps_epi32(a)
#define NNK_VI2F(n) _mm256_cvtepi32_ps(n)
#define NNK_VPOW2(n)                                                           \
  _mm256_castsi256_ps(                                                         \
      _mm256_slli_epi32(_mm256_add_epi32(n, _mm256_set1_epi32(127)), 23))
#define NNK_VHSUM(a) avx2_hsum(a)
#define NNK_VHMAX(a) avx2_hmax(a)
#define NNK_UK_LANES 1
#define NNK_UK_VALUE(r) const __m256 v##r = _mm256_broadcast_ss(a##r + p);
#define NNK_UK_FMA(acc, b, r, lane) _mm256_fmadd_ps(b, v##r, acc)

#include "nn_kernels_impl.h"

static const NnkOps avx2_ops = {
    NNK_PATH_AVX2,     avx2_gemm,       avx2_unfold3x3,
    avx2_exp,          avx2_silu,       avx2_gelu,
    avx2_softmax_rows, avx2_layer_norm, avx2_group_norm,
};

// Whether the processor has AVX2 and FMA and the operating system saves the
// wide registers when it switches threads.
static int cpu_has_avx2_fma(void) {
#if defined(__GNUC__)
  // GCC and Clang, on every operating system (through MinGW on Windows).
  // Their run-time library reads CPUID and XCR0.
  __builtin_cpu_init();
  return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#elif defined(_MSC_VER)
  int info[4];
  __cpuid(info, 0);
  if (info[0] < 7) {
    return 0;
  }
  __cpuid(info, 1);
  const int fma = (info[2] >> 12) & 1;
  const int osxsave = (info[2] >> 27) & 1;
  const int avx = (info[2] >> 28) & 1;
  if (!fma || !osxsave || !avx) {
    return 0;
  }
  // Bits 1 and 2 of XCR0: the system saves the XMM and the YMM registers.
  if ((_xgetbv(0) & 6) != 6) {
    return 0;
  }
  __cpuidex(info, 7, 0);
  return (info[1] >> 5) & 1;
#else
  return 0;
#endif
}

#endif // NNK_HAVE_X86

#ifdef NNK_HAVE_WASM

// WebAssembly's 128-bit vectors, which have no fused multiply-add either: a
// product is rounded before it is added, as with SSE2.

static inline float wasm_hsum(v128_t a) {
  const v128_t pairs = wasm_f32x4_add(a, wasm_i32x4_shuffle(a, a, 2, 3, 2, 3));
  return wasm_f32x4_extract_lane(pairs, 0) + wasm_f32x4_extract_lane(pairs, 1);
}

static inline float wasm_hmax(v128_t a) {
  const v128_t pairs = wasm_f32x4_pmax(a, wasm_i32x4_shuffle(a, a, 2, 3, 2, 3));
  return wasm_f32x4_extract_lane(
      wasm_f32x4_pmax(pairs, wasm_i32x4_shuffle(pairs, pairs, 1, 1, 1, 1)), 0);
}

#define NNK_FN(name) wasm_##name
#define NNK_TARGET
#define NNK_VW 4
// 6 rows by 8 columns, for browsers on x86-64: see the SSE2 path.
#define NNK_NV 2
#define NNK_VF v128_t
#define NNK_VI v128_t
#define NNK_VLOAD(p) wasm_v128_load(p)
#define NNK_VSTORE(p, v) wasm_v128_store(p, v)
#define NNK_VSET1(x) wasm_f32x4_splat(x)
#define NNK_VZERO() wasm_f32x4_const_splat(0.0F)
#define NNK_VADD(a, b) wasm_f32x4_add(a, b)
#define NNK_VSUB(a, b) wasm_f32x4_sub(a, b)
#define NNK_VMUL(a, b) wasm_f32x4_mul(a, b)
#define NNK_VDIV(a, b) wasm_f32x4_div(a, b)
#define NNK_VFMA(acc, a, b) wasm_f32x4_add(acc, wasm_f32x4_mul(a, b))
#define NNK_VFNMA(acc, a, b) wasm_f32x4_sub(acc, wasm_f32x4_mul(a, b))
// The pseudo-minimum and -maximum return their first operand when either is a
// NaN, and are one instruction on x86-64 where the others are several.
#define NNK_VMIN(a, b) wasm_f32x4_pmin(a, b)
#define NNK_VMAX(a, b) wasm_f32x4_pmax(a, b)
#define NNK_VABS(a) wasm_f32x4_abs(a)
#define NNK_VROUND_I(a) wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_nearest(a))
#define NNK_VI2F(n) wasm_f32x4_convert_i32x4(n)
#define NNK_VPOW2(n)                                                           \
  wasm_i32x4_shl(wasm_i32x4_add(n, wasm_i32x4_splat(127)), 23)
#define NNK_VHSUM(a) wasm_hsum(a)
#define NNK_VHMAX(a) wasm_hmax(a)
// The product's inner loop: one value of row r of a in every lane.
#define NNK_UK_LANES 1
#define NNK_UK_VALUE(r) const v128_t v##r = wasm_v128_load32_splat(a##r + p);
#define NNK_UK_FMA(acc, b, r, lane) wasm_f32x4_add(acc, wasm_f32x4_mul(b, v##r))

#include "nn_kernels_impl.h"

static const NnkOps wasm_ops = {
    NNK_PATH_WASM,     wasm_gemm,       wasm_unfold3x3,
    wasm_exp,          wasm_silu,       wasm_gelu,
    wasm_softmax_rows, wasm_layer_norm, wasm_group_norm,
};

#endif // NNK_HAVE_WASM

// ---------------------------------------------------------------- choice

static const NnkOps *ops_of(NnkPath path) {
  switch (path) {
  case NNK_PATH_PORTABLE:
    return &portable_ops;
#ifdef NNK_HAVE_NEON
  case NNK_PATH_NEON:
    return &neon_ops;
#endif
#ifdef NNK_HAVE_X86
  case NNK_PATH_SSE2:
    return &sse2_ops;
  case NNK_PATH_AVX2:
    // cppcheck-suppress knownConditionTrueFalse ; cpu_has_avx2_fma is 0 only
    // for a compiler that is neither GCC, Clang nor MSVC
    return cpu_has_avx2_fma() ? &avx2_ops : NULL;
#endif
#ifdef NNK_HAVE_WASM
  case NNK_PATH_WASM:
    return &wasm_ops;
#endif
  default:
    return NULL;
  }
}

static const NnkOps *NNK_ATOMIC active_ops;

static const NnkOps *ops(void) {
  const NnkOps *chosen = active_ops;
  if (chosen == NULL) {
    // The last path this processor can run is the fastest.
    for (int path = 0; path < NNK_PATH_COUNT; path++) {
      const NnkOps *candidate = ops_of((NnkPath)path);
      if (candidate != NULL) {
        chosen = candidate;
      }
    }
    active_ops = chosen;
  }
  return chosen;
}

NnkPath nnk_path(void) { return ops()->path; }

const char *nnk_path_name(NnkPath path) {
  switch (path) {
  case NNK_PATH_PORTABLE:
    return "portable";
  case NNK_PATH_NEON:
    return "neon";
  case NNK_PATH_SSE2:
    return "sse2";
  case NNK_PATH_AVX2:
    return "avx2";
  case NNK_PATH_WASM:
    return "wasm";
  default:
    return "unknown";
  }
}

int nnk_path_available(NnkPath path) { return ops_of(path) != NULL; }

int nnk_set_path(NnkPath path) {
  const NnkOps *chosen = ops_of(path);
  if (chosen == NULL) {
    return 0;
  }
  active_ops = chosen;
  return 1;
}

// ---------------------------------------------------------------- products

// Sets each of the rows of c to the bias, or to zero.
static void fill_rows(float *c, int ldc, int rows, int n, const float *bias) {
  for (int i = 0; i < rows; i++) {
    float *row = c + (size_t)i * (size_t)ldc;
    if (bias == NULL) {
      memset(row, 0, (size_t)n * sizeof(float));
    } else {
      memcpy(row, bias, (size_t)n * sizeof(float));
    }
  }
}

void nnk_matmul(const float *a, int lda, const float *b, int ldb,
                const float *bias, float *c, int ldc, int m, int k, int n) {
  if (m <= 0 || n <= 0) {
    return;
  }
  if (bias == NULL || k <= 0) {
    fill_rows(c, ldc, m, n, bias);
    if (k > 0) {
      ops()->gemm(m, n, k, a, lda, b, ldb, 1, c, ldc, 1, NULL);
    }
    return;
  }
  // The product starts each row of c from the bias, which saves a pass
  // over c to set it.
  ops()->gemm(m, n, k, a, lda, b, ldb, 1, c, ldc, 1, bias);
}

void nnk_linear(const float *x, const float *wt, const float *bias, float *y,
                int rows, int in, int out) {
  nnk_matmul(x, in, wt, out, bias, y, out, rows, in, out);
}

void nnk_linear_wt(const float *x, const float *w, const float *bias, float *y,
                   int rows, int in, int out) {
  if (rows <= 0 || out <= 0) {
    return;
  }
  fill_rows(y, out, rows, out, bias);
  // y^T = w * x^T: the rows of w, which lie along memory, take the place of
  // a, and x and y are passed transposed.
  if (in > 0) {
    ops()->gemm(out, rows, in, w, in, x, 1, in, y, 1, out, NULL);
  }
}

size_t nnk_conv3x3_work(int ch_in, int height, int width) {
  return (size_t)ch_in * 9 * (size_t)height * (size_t)width;
}

void nnk_conv3x3(const float *x, const float *w, float *y, float *work,
                 int ch_in, int ch_out, int height, int width) {
  const int plane = height * width;
  ops()->unfold3x3(x, work, ch_in, height, width);
  nnk_matmul(w, ch_in * 9, work, plane, NULL, y, plane, ch_out, ch_in * 9,
             plane);
}

// ---------------------------------------------------------------- Winograd
//
// Lavin and Gray's F(2x2, 3x3). A 2x2 square Y of the output depends on the
// 4x4 square d of the (padded) input around it and on a channel pair's 3x3
// weights g:
//
//   Y = A^T [ (G g G^T) * (B^T d B) ] A      (* multiplies value by value)
//
//   B^T = 1  0 -1  0     G = 1    0    0      A^T = 1  1  1  0
//         0  1  1  0         1/2  1/2  1/2          0  1 -1 -1
//         0 -1  1  0         1/2 -1/2  1/2
//         0  1  0 -1         0    0    1
//
// G g G^T is the prepared weight. The input is transformed once for all
// output channels, so the sum over input channels inside the brackets is 16
// products of [ch_out x ch_in] weights by [ch_in x squares] inputs, one for
// each of the 4x4 positions, where the plain method has one product nine
// times as deep over four times as many columns.

// One of the transforms above applied to four values `step` apart.
static void winograd_weight_4(const float *g, int step, float *out,
                              int out_step) {
  const float g0 = g[0];
  const float g1 = g[step];
  const float g2 = g[(ptrdiff_t)2 * step];
  out[0] = g0;
  out[out_step] = 0.5F * (g0 + g1 + g2);
  out[(ptrdiff_t)2 * out_step] = 0.5F * (g0 - g1 + g2);
  out[(ptrdiff_t)3 * out_step] = g2;
}

size_t nnk_winograd_weights(int ch_in, int ch_out) {
  return (size_t)16 * (size_t)ch_in * (size_t)ch_out;
}

void nnk_winograd_prepare(const float *w, float *prepared, int ch_in,
                          int ch_out) {
  const size_t pairs = (size_t)ch_in * (size_t)ch_out;
  for (size_t pair = 0; pair < pairs; pair++) {
    const float *g = w + pair * 9;
    // G g, a column of g at a time, then (G g) G^T, a row at a time.
    float half[12];
    float full[16];
    for (int col = 0; col < 3; col++) {
      winograd_weight_4(g + col, 3, half + col, 3);
    }
    for (int row = 0; row < 4; row++) {
      winograd_weight_4(half + (ptrdiff_t)row * 3, 1, full + (ptrdiff_t)row * 4,
                        1);
    }
    // prepared[position][ch_out][ch_in]: the layout the products read.
    for (int position = 0; position < 16; position++) {
      prepared[(size_t)position * pairs + pair] = full[position];
    }
  }
}

// The squares of side 2 that cover a board of the given side.
static int winograd_tiles(int side) { return (side + 1) / 2; }

size_t nnk_winograd_work(int ch_in, int ch_out, int height, int width) {
  const size_t tiles_high = (size_t)winograd_tiles(height);
  const size_t tiles_wide = (size_t)winograd_tiles(width);
  const size_t tiles = tiles_high * tiles_wide;
  const size_t padded_rows = 2 * tiles_high + 2;
  return 16 * (size_t)ch_in * tiles + 5 * (size_t)ch_out * tiles +
         padded_rows * (2 * tiles_wide + 2) + 4 * padded_rows * tiles_wide;
}

void nnk_winograd_conv3x3(const float *x, const float *prepared, float *y,
                          float *work, int ch_in, int ch_out, int height,
                          int width) {
  const NnkOps *use = ops();
  const int tiles_high = winograd_tiles(height);
  const int tiles_wide = winograd_tiles(width);
  const size_t tiles = (size_t)tiles_high * (size_t)tiles_wide;
  const int padded_rows = 2 * tiles_high + 2;
  const int padded_cols = 2 * tiles_wide + 2;
  const size_t plane = (size_t)height * (size_t)width;
  const size_t values = (size_t)ch_out * tiles;
  float *input = work;                                 // [16][ch_in][tiles]
  float *product = input + 16 * (size_t)ch_in * tiles; // [ch_out][tiles]
  float *output = product + values;                    // [4][ch_out][tiles]
  float *padded = output + 4 * values; // [padded_rows][padded_cols]
  float *across = padded + (size_t)padded_rows * (size_t)padded_cols;
  // across: [4][padded_rows][tiles_wide]

  // B^T d B for every square of every channel. Square (ty, tx) reads rows
  // 2 * ty to 2 * ty + 3 and columns 2 * tx to 2 * tx + 3 of the channel
  // with a border of zeros around it (one row and column before the board,
  // one or two after).
  memset(padded, 0, (size_t)padded_rows * (size_t)padded_cols * sizeof(float));
  const size_t next = (size_t)ch_in * tiles; // from a position to the next
  for (int ch = 0; ch < ch_in; ch++) {
    const float *source = x + (size_t)ch * plane;
    for (int row = 0; row < height; row++) {
      memcpy(padded + (size_t)(row + 1) * (size_t)padded_cols + 1,
             source + (size_t)row * (size_t)width,
             (size_t)width * sizeof(float));
    }
    // d B: each row of the padded channel, taken four columns at a time.
    float *b0 = across;
    float *b1 = b0 + (size_t)padded_rows * (size_t)tiles_wide;
    float *b2 = b1 + (size_t)padded_rows * (size_t)tiles_wide;
    float *b3 = b2 + (size_t)padded_rows * (size_t)tiles_wide;
    for (int row = 0; row < padded_rows; row++) {
      const float *d = padded + (size_t)row * (size_t)padded_cols;
      const size_t to = (size_t)row * (size_t)tiles_wide;
      for (int tx = 0; tx < tiles_wide; tx++) {
        const float *square = d + (ptrdiff_t)2 * tx;
        const float d0 = square[0];
        const float d1 = square[1];
        const float d2 = square[2];
        const float d3 = square[3];
        b0[to + tx] = d0 - d2;
        b1[to + tx] = d1 + d2;
        b2[to + tx] = d2 - d1;
        b3[to + tx] = d1 - d3;
      }
    }
    // B^T (d B): four of those rows at a time, a row of squares to each.
    for (int col = 0; col < 4; col++) {
      const float *from =
          across + (size_t)col * (size_t)padded_rows * (size_t)tiles_wide;
      for (int ty = 0; ty < tiles_high; ty++) {
        const float *d0 = from + (size_t)(2 * ty) * (size_t)tiles_wide;
        const float *d1 = d0 + tiles_wide;
        const float *d2 = d1 + tiles_wide;
        const float *d3 = d2 + tiles_wide;
        float *to = input + ((size_t)col * (size_t)ch_in + (size_t)ch) * tiles +
                    (size_t)ty * (size_t)tiles_wide;
        for (int tx = 0; tx < tiles_wide; tx++) {
          to[tx] = d0[tx] - d2[tx];
          to[4 * next + tx] = d1[tx] + d2[tx];
          to[8 * next + tx] = d2[tx] - d1[tx];
          to[12 * next + tx] = d1[tx] - d3[tx];
        }
      }
    }
  }

  // The 16 products, each added into the squares' four outputs as A^T ... A
  // says: output (i, j) takes position (r, c) with sign at[i][r] * at[j][c].
  static const float at[2][4] = {{1.0F, 1.0F, 1.0F, 0.0F},
                                 {0.0F, 1.0F, -1.0F, -1.0F}};
  memset(output, 0, 4 * values * sizeof(float));
  for (int position = 0; position < 16; position++) {
    memset(product, 0, values * sizeof(float));
    use->gemm(ch_out, (int)tiles, ch_in,
              prepared + (size_t)position * (size_t)ch_out * (size_t)ch_in,
              ch_in, input + (size_t)position * (size_t)ch_in * tiles,
              (ptrdiff_t)tiles, 1, product, (ptrdiff_t)tiles, 1, NULL);
    for (int i = 0; i < 2; i++) {
      for (int j = 0; j < 2; j++) {
        const float sign = at[i][position / 4] * at[j][position % 4];
        float *to = output + (size_t)(i * 2 + j) * values;
        if (sign > 0.0F) {
          for (size_t e = 0; e < values; e++) {
            to[e] += product[e];
          }
        } else if (sign < 0.0F) {
          for (size_t e = 0; e < values; e++) {
            to[e] -= product[e];
          }
        }
      }
    }
  }

  // The squares' outputs to their places on the board; a square that hangs
  // over the edge of an odd-sided board drops what is off it.
  for (int ch = 0; ch < ch_out; ch++) {
    float *target = y + (size_t)ch * plane;
    for (int i = 0; i < 2; i++) {
      for (int j = 0; j < 2; j++) {
        const float *from =
            output +
            ((size_t)(i * 2 + j) * (size_t)ch_out + (size_t)ch) * tiles;
        for (int ty = 0; 2 * ty + i < height; ty++) {
          float *row = target + (size_t)(2 * ty + i) * (size_t)width + j;
          const float *tile_row = from + (size_t)ty * (size_t)tiles_wide;
          for (int tx = 0; 2 * tx + j < width; tx++) {
            row[(ptrdiff_t)2 * tx] = tile_row[tx];
          }
        }
      }
    }
  }
}

// ---------------------------------------------------------------- the rest

void nnk_layer_norm(const float *x, const float *w, const float *b, float *y,
                    int rows, int d) {
  ops()->layer_norm(x, w, b, y, rows, d);
}

void nnk_group_norm(float *x, const float *w, const float *b, int groups,
                    int channels, int plane) {
  ops()->group_norm(x, w, b, groups, channels, plane);
}

void nnk_exp(const float *x, float *y, size_t n) { ops()->exp(x, y, n); }

void nnk_silu(const float *x, float *y, size_t n) { ops()->silu(x, y, n); }

void nnk_gelu(const float *x, float *y, size_t n) { ops()->gelu(x, y, n); }

void nnk_softmax_rows(float *x, int rows, int n, int ld) {
  ops()->softmax_rows(x, rows, n, ld, 1.0F);
}

void nnk_attention(const float *qkv, int n, int d, int heads, float *out,
                   float *scores) {
  const NnkOps *use = ops();
  const int dh = d / heads;
  const ptrdiff_t row = 3 * (ptrdiff_t)d;
  const float scale = 1.0F / sqrtf((float)dh);
  for (int h = 0; h < heads; h++) {
    const ptrdiff_t head = (ptrdiff_t)h * dh; // this head's first column
    const float *queries = qkv + head;
    const float *keys = queries + d;
    const float *values = keys + d;
    // scores = queries * keys^T: the keys are read transposed, each token's
    // key lying along memory.
    memset(scores, 0, (size_t)n * (size_t)n * sizeof(float));
    use->gemm(n, n, dh, queries, row, keys, 1, row, scores, n, 1, NULL);
    use->softmax_rows(scores, n, n, n, scale);
    // This head's columns of out = scores * values.
    for (int i = 0; i < n; i++) {
      memset(out + (size_t)i * (size_t)d + head, 0, (size_t)dh * sizeof(float));
    }
    use->gemm(n, dh, n, scores, n, values, row, 1, out + head, d, 1, NULL);
  }
}
