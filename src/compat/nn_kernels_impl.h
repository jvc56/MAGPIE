// The kernels of nn_kernels.c, written once for every vector instruction set.
//
// nn_kernels.c includes this file once for each instruction set it builds
// (NEON, or SSE2 and AVX2), having defined:
//
//   NNK_FN(name)     the name of this copy of a function
//   NNK_TARGET       the attribute that lets a function use the set
//   NNK_VW           floats in a vector
//   NNK_NV           vectors of columns the product's inner loop works on
//   NNK_VF, NNK_VI   the float and int32 vector types
//   NNK_V...         the operations on them, listed in nn_kernels.c
//   NNK_UK_...       how the product's inner loop reads the left matrix,
//                    explained there and under "products" below
//
// It has no include guard on purpose, and no code of its own outside
// functions.

#define NNK_NR (NNK_NV * NNK_VW)

// ---------------------------------------------------------------- products
//
// The product c += a * b is built the way BLAS libraries build it, around an
// inner loop that computes a block of 6 x NNK_NR values of c at once. The
// block's values stay in registers for the whole loop over k, each step
// taking NNK_NR values of one row of b and one value from each of 6 rows of
// a. That is 6 * NNK_NV multiply-adds for a few loads and no stores, against
// a load and a store for each multiply-add in the plain loop, and enough
// independent running sums to keep every multiplier of the processor busy.
//
// The rows of a are read where they are. The values of b are first copied
// into a strip that holds, for each k, exactly the NNK_NR columns in use, so
// that the loop reads memory in order and from the first-level cache whatever
// the layout of b.
//
// The inner loop is spelled out with macros, one running sum to a variable,
// so that the compiler has no choice but to keep them in registers. Each
// macro below is applied to the rows of the block by NNK_UK_ROWS_4 or _6.

#define NNK_UK_ROWS_4(M, x) M(0, x) M(1, x) M(2, x) M(3, x)
#define NNK_UK_ROWS_6(M, x) NNK_UK_ROWS_4(M, x) M(4, x) M(5, x)

#define NNK_UK_PTR(r, x) const float *a##r = rows[r];

// The running sums of row r, for 1, 2 or 3 vectors of columns.
#define NNK_UK_ZERO_1(r, x) NNK_VF c##r##0 = NNK_VZERO();
#define NNK_UK_ZERO_2(r, x) NNK_UK_ZERO_1(r, x) NNK_VF c##r##1 = NNK_VZERO();
#define NNK_UK_ZERO_3(r, x) NNK_UK_ZERO_2(r, x) NNK_VF c##r##2 = NNK_VZERO();

// One row of b.
#define NNK_UK_LOAD_B_1                                                        \
  const NNK_VF b0 = NNK_VLOAD(b);                                              \
  b += NNK_VW;
#define NNK_UK_LOAD_B_2                                                        \
  const NNK_VF b0 = NNK_VLOAD(b);                                              \
  const NNK_VF b1 = NNK_VLOAD(b + NNK_VW);                                     \
  b += (size_t)2 * NNK_VW;
#define NNK_UK_LOAD_B_3                                                        \
  const NNK_VF b0 = NNK_VLOAD(b);                                              \
  const NNK_VF b1 = NNK_VLOAD(b + NNK_VW);                                     \
  const NNK_VF b2 = NNK_VLOAD(b + (size_t)2 * NNK_VW);                         \
  b += (size_t)3 * NNK_VW;

// Adds that row of b, times row r's value of a, to row r's sums.
#define NNK_UK_TERM_1(r, lane)                                                 \
  {                                                                            \
    NNK_UK_VALUE(r)                                                            \
    c##r##0 = NNK_UK_FMA(c##r##0, b0, r, lane);                                \
  }
// The same into row r's second sum, for the narrow block (see below).
#define NNK_UK_TERM_1_SECOND(r, lane)                                          \
  {                                                                            \
    NNK_UK_VALUE(r)                                                            \
    c##r##1 = NNK_UK_FMA(c##r##1, b0, r, lane);                                \
  }
#define NNK_UK_TERM_2(r, lane)                                                 \
  {                                                                            \
    NNK_UK_VALUE(r)                                                            \
    c##r##0 = NNK_UK_FMA(c##r##0, b0, r, lane);                                \
    c##r##1 = NNK_UK_FMA(c##r##1, b1, r, lane);                                \
  }
#define NNK_UK_TERM_3(r, lane)                                                 \
  {                                                                            \
    NNK_UK_VALUE(r)                                                            \
    c##r##0 = NNK_UK_FMA(c##r##0, b0, r, lane);                                \
    c##r##1 = NNK_UK_FMA(c##r##1, b1, r, lane);                                \
    c##r##2 = NNK_UK_FMA(c##r##2, b2, r, lane);                                \
  }

// Adds row r's sums to c (ADD), or sets c to them plus `first`, the value
// every row of c starts from (SET).
#define NNK_UK_AT(r, v) ((r) * ldc + (ptrdiff_t)(v) * NNK_VW)
#define NNK_UK_ADD(r, v)                                                       \
  NNK_VSTORE(c + NNK_UK_AT(r, v),                                              \
             NNK_VADD(NNK_VLOAD(c + NNK_UK_AT(r, v)), c##r##v));
#define NNK_UK_SET(r, v)                                                       \
  NNK_VSTORE(c + NNK_UK_AT(r, v),                                              \
             NNK_VADD(NNK_VLOAD(first + (ptrdiff_t)(v) * NNK_VW), c##r##v));
#define NNK_UK_ADD_1(r, x) NNK_UK_ADD(r, 0)
#define NNK_UK_ADD_2(r, x) NNK_UK_ADD_1(r, x) NNK_UK_ADD(r, 1)
#define NNK_UK_ADD_3(r, x) NNK_UK_ADD_2(r, x) NNK_UK_ADD(r, 2)
#define NNK_UK_SET_1(r, x) NNK_UK_SET(r, 0)
#define NNK_UK_SET_2(r, x) NNK_UK_SET_1(r, x) NNK_UK_SET(r, 1)
#define NNK_UK_SET_3(r, x) NNK_UK_SET_2(r, x) NNK_UK_SET(r, 2)
// For the narrow block, whose two sums are of the same columns.
#define NNK_UK_ADD_1_SPLIT(r, x)                                               \
  NNK_VSTORE(c + (r) * ldc,                                                    \
             NNK_VADD(NNK_VLOAD(c + (r) * ldc), NNK_VADD(c##r##0, c##r##1)));
#define NNK_UK_SET_1_SPLIT(r, x)                                               \
  NNK_VSTORE(c + (r) * ldc,                                                    \
             NNK_VADD(NNK_VLOAD(first), NNK_VADD(c##r##0, c##r##1)));

// The loop over k. With NNK_UK_LANES of 4 (NEON), four values of each row of
// a are loaded as one vector and each of its lanes multiplies a row of b,
// which costs nothing more than multiplying by a whole vector; what is left
// of k goes one term at a time. Odd lanes may use another macro than even
// ones, which the narrow block uses to keep two sums for each row: with one,
// it would have too few sums in flight to keep the multipliers busy. With
// NNK_UK_LANES of 1 (x86), each value of a is loaded into every lane of a
// vector as it is used.
#if NNK_UK_LANES == 4
#define NNK_UK_LOOP(ROWS, TERM, TERM_ODD, LOAD_B)                              \
  for (; p + 4 <= k; p += 4) {                                                 \
    ROWS(NNK_UK_LOAD_ROW, 0) { LOAD_B ROWS(TERM, 0) }                          \
    {                                                                          \
      LOAD_B ROWS(TERM_ODD, 1)                                                 \
    }                                                                          \
    {                                                                          \
      LOAD_B ROWS(TERM, 2)                                                     \
    }                                                                          \
    {                                                                          \
      LOAD_B ROWS(TERM_ODD, 3)                                                 \
    }                                                                          \
  }                                                                            \
  for (; p < k; p++) {                                                         \
    ROWS(NNK_UK_LOAD_ROW_ONE, 0)                                               \
    LOAD_B ROWS(TERM, 0)                                                       \
  }
#else
#define NNK_UK_LOOP(ROWS, TERM, TERM_ODD, LOAD_B)                              \
  for (; p < k; p++) {                                                         \
    LOAD_B ROWS(TERM, 0)                                                       \
  }
#endif

// c[rows x columns] = a * b over k terms, plus c itself or, when `first` is
// given, plus `first` in every row: for the rows and the vectors of columns
// of the macros given. rows[r] is row r of a; b is a strip, [k][columns];
// the rows of c are ldc apart.
#define NNK_DEFINE_BLOCK(name, ROWS, ZERO, TERM, TERM_ODD, ADD, SET, LOAD_B)   \
  NNK_TARGET static void NNK_FN(name)(int k, const float *const *rows,         \
                                      const float *b, float *c, ptrdiff_t ldc, \
                                      const float *first) {                    \
    ROWS(NNK_UK_PTR, 0)                                                        \
    ROWS(ZERO, 0)                                                              \
    int p = 0;                                                                 \
    NNK_UK_LOOP(ROWS, TERM, TERM_ODD, LOAD_B)                                  \
    if (first != NULL) {                                                       \
      ROWS(SET, 0)                                                             \
    } else {                                                                   \
      ROWS(ADD, 0)                                                             \
    }                                                                          \
  }

// Blocks of 6 rows, and of 4 for the last rows of a matrix; NNK_NR columns,
// and NNK_VW for its last columns.
// (These are long once the macros are expanded, by design.)
// NOLINTBEGIN(google-readability-function-size,hicpp-function-size,readability-function-size)
#if NNK_NV == 3
NNK_DEFINE_BLOCK(block_6_wide, NNK_UK_ROWS_6, NNK_UK_ZERO_3, NNK_UK_TERM_3,
                 NNK_UK_TERM_3, NNK_UK_ADD_3, NNK_UK_SET_3, NNK_UK_LOAD_B_3)
NNK_DEFINE_BLOCK(block_4_wide, NNK_UK_ROWS_4, NNK_UK_ZERO_3, NNK_UK_TERM_3,
                 NNK_UK_TERM_3, NNK_UK_ADD_3, NNK_UK_SET_3, NNK_UK_LOAD_B_3)
#elif NNK_NV == 2
NNK_DEFINE_BLOCK(block_6_wide, NNK_UK_ROWS_6, NNK_UK_ZERO_2, NNK_UK_TERM_2,
                 NNK_UK_TERM_2, NNK_UK_ADD_2, NNK_UK_SET_2, NNK_UK_LOAD_B_2)
NNK_DEFINE_BLOCK(block_4_wide, NNK_UK_ROWS_4, NNK_UK_ZERO_2, NNK_UK_TERM_2,
                 NNK_UK_TERM_2, NNK_UK_ADD_2, NNK_UK_SET_2, NNK_UK_LOAD_B_2)
#else
#error "NNK_NV must be 2 or 3"
#endif
NNK_DEFINE_BLOCK(block_6_narrow, NNK_UK_ROWS_6, NNK_UK_ZERO_2, NNK_UK_TERM_1,
                 NNK_UK_TERM_1_SECOND, NNK_UK_ADD_1_SPLIT, NNK_UK_SET_1_SPLIT,
                 NNK_UK_LOAD_B_1)
NNK_DEFINE_BLOCK(block_4_narrow, NNK_UK_ROWS_4, NNK_UK_ZERO_2, NNK_UK_TERM_1,
                 NNK_UK_TERM_1_SECOND, NNK_UK_ADD_1_SPLIT, NNK_UK_SET_1_SPLIT,
                 NNK_UK_LOAD_B_1)
// NOLINTEND(google-readability-function-size,hicpp-function-size,readability-function-size)

// Runs the block of the given size.
NNK_TARGET static inline void NNK_FN(block)(int block_rows, int width, int k,
                                            const float *const *rows,
                                            const float *b, float *c,
                                            ptrdiff_t ldc, const float *first) {
  if (block_rows == 6) {
    if (width == NNK_NR) {
      NNK_FN(block_6_wide)(k, rows, b, c, ldc, first);
    } else {
      NNK_FN(block_6_narrow)(k, rows, b, c, ldc, first);
    }
  } else {
    if (width == NNK_NR) {
      NNK_FN(block_4_wide)(k, rows, b, c, ldc, first);
    } else {
      NNK_FN(block_4_narrow)(k, rows, b, c, ldc, first);
    }
  }
}

// Copies `cols` columns of k rows of b into a strip `width` wide, with zeros
// in the columns past the last.
NNK_TARGET static inline void
NNK_FN(fill_strip)(float *strip, int width, int cols, int k, const float *b,
                   ptrdiff_t b_step_k, ptrdiff_t b_step_n) {
  // The usual cases: whole vectors, a row at a time. (Spelled out, because
  // a loop over the vectors would be compiled into a call to memcpy for
  // each row.)
  if (b_step_n == 1 && cols == NNK_NR) {
    for (int p = 0; p < k; p++) {
      NNK_VSTORE(strip, NNK_VLOAD(b));
      NNK_VSTORE(strip + NNK_VW, NNK_VLOAD(b + NNK_VW));
#if NNK_NV == 3
      NNK_VSTORE(strip + (size_t)2 * NNK_VW, NNK_VLOAD(b + (size_t)2 * NNK_VW));
#endif
      strip += width;
      b += b_step_k;
    }
    return;
  }
  if (b_step_n == 1 && cols == NNK_VW && width == NNK_VW) {
    for (int p = 0; p < k; p++) {
      NNK_VSTORE(strip, NNK_VLOAD(b));
      strip += NNK_VW;
      b += b_step_k;
    }
    return;
  }
  if (cols < width) {
    memset(strip, 0, (size_t)k * (size_t)width * sizeof(float));
  }
  // A column at a time, which reads along memory when b is transposed.
  for (int j = 0; j < cols; j++) {
    const float *from = b + (ptrdiff_t)j * b_step_n;
    float *to = strip + j;
    for (int p = 0; p < k; p++) {
      to[(size_t)p * (size_t)width] = from[(ptrdiff_t)p * b_step_k];
    }
  }
}

// c[m x n] = a[m x k] * b[k x n] + c, or + first[n] in every row when first
// is given (c is then written without being read). k is at least 1.
//   a: rows lda apart.
//   b: element (p, j) is b[p * b_step_k + j * b_step_n].
//   c: element (i, j) is c[i * c_step_m + j * c_step_n].
// The steps let a caller pass b or c transposed.
NNK_TARGET static void NNK_FN(gemm)(int m, int n, int k, const float *a,
                                    ptrdiff_t lda, const float *b,
                                    ptrdiff_t b_step_k, ptrdiff_t b_step_n,
                                    float *c, ptrdiff_t c_step_m,
                                    ptrdiff_t c_step_n, const float *first) {
  float strip[NNK_KC * NNK_NR];
  float block[6 * NNK_NR];
  const float *rows[6];
  // k is taken NNK_KC terms at a time so that the strip has a fixed size.
  for (int k0 = 0; k0 < k; k0 += NNK_KC) {
    const int kc = k - k0 < NNK_KC ? k - k0 : NNK_KC;
    // Only the first terms start from `first`; the rest add to them.
    const float *start = k0 == 0 ? first : NULL;
    int j0 = 0;
    while (j0 < n) {
      // Full-width strips, the last one padded with zeros unless a single
      // vector of columns covers what is left. (A narrow block has too few
      // running sums to keep the multipliers busy, so it only pays then.)
      const int left = n - j0;
      const int width = left <= NNK_VW ? NNK_VW : NNK_NR;
      const int cols = left < width ? left : width;
      NNK_FN(fill_strip)(strip, width, cols, kc,
                         b + (ptrdiff_t)k0 * b_step_k +
                             (ptrdiff_t)j0 * b_step_n,
                         b_step_k, b_step_n);
      const int whole_width = cols == width && c_step_n == 1;
      int i0 = 0;
      while (i0 < m) {
        // Blocks of 6 rows, ending with blocks of 4 where those waste less:
        // 8 rows left are 4 and 4, 7 are 4 and 3.
        const int rows_left = m - i0;
        const int block_rows =
            rows_left <= 4 || rows_left == 7 || rows_left == 8 ? 4 : 6;
        const int rows_here = rows_left < block_rows ? rows_left : block_rows;
        // A block past the last row reads that row again and drops the result.
        for (int r = 0; r < block_rows; r++) {
          const int row = i0 + (r < rows_here ? r : rows_here - 1);
          rows[r] = a + (ptrdiff_t)row * lda + k0;
        }
        float *target = c + (ptrdiff_t)i0 * c_step_m + (ptrdiff_t)j0 * c_step_n;
        if (whole_width && rows_here == block_rows) {
          NNK_FN(block)(block_rows, width, kc, rows, strip, target, c_step_m,
                        start == NULL ? NULL : start + j0);
        } else {
          // An edge of c, or c transposed: through a block of its own.
          memset(block, 0, sizeof(block));
          NNK_FN(block)(block_rows, width, kc, rows, strip, block, width, NULL);
          for (int r = 0; r < rows_here; r++) {
            float *to = target + (ptrdiff_t)r * c_step_m;
            for (int j = 0; j < cols; j++) {
              const float value = block[r * width + j];
              if (start == NULL) {
                to[(ptrdiff_t)j * c_step_n] += value;
              } else {
                to[(ptrdiff_t)j * c_step_n] = start[j0 + j] + value;
              }
            }
          }
        }
        i0 += rows_here;
      }
      j0 += cols;
    }
  }
}

// Copies n floats. For the short runs of unfold3x3, where a call to memcpy
// would cost more than the copy; the last vector may overlap the one before.
NNK_TARGET static inline void NNK_FN(copy)(float *to, const float *from,
                                           int n) {
  if (n < NNK_VW) {
    for (int i = 0; i < n; i++) {
      to[i] = from[i];
    }
    return;
  }
  int i = 0;
  for (; i + NNK_VW <= n; i += NNK_VW) {
    NNK_VSTORE(to + i, NNK_VLOAD(from + i));
  }
  if (i < n) {
    NNK_VSTORE(to + n - NNK_VW, NNK_VLOAD(from + n - NNK_VW));
  }
}

// Unfolds x[ch_in][height * width] for a 3x3 convolution with padding 1:
// row (ch, ky, kx) of out[ch_in * 9][height * width] holds, for every
// square, the value of channel ch one step away in direction (ky - 1,
// kx - 1), or zero off the edge. The convolution is then the product of the
// weights and out.
NNK_TARGET static void NNK_FN(unfold3x3)(const float *x, float *out, int ch_in,
                                         int height, int width) {
  const size_t plane = (size_t)height * (size_t)width;
  for (int ch = 0; ch < ch_in; ch++) {
    const float *source = x + (size_t)ch * plane;
    for (int ky = 0; ky < 3; ky++) {
      for (int kx = 0; kx < 3; kx++) {
        float *shifted = out + (size_t)(ch * 9 + ky * 3 + kx) * plane;
        // The columns of each row that have a square to copy from.
        const int first = kx == 0 ? 1 : 0;
        const int last = kx == 2 ? width - 1 : width;
        for (int row = 0; row < height; row++) {
          float *to = shifted + (size_t)row * (size_t)width;
          const int from_row = row + ky - 1;
          if (from_row < 0 || from_row >= height || last <= first) {
            memset(to, 0, (size_t)width * sizeof(float));
            continue;
          }
          to[0] = 0.0F;
          to[width - 1] = 0.0F;
          NNK_FN(copy)(to + first,
                       source + (size_t)from_row * (size_t)width + first + kx -
                           1,
                       last - first);
        }
      }
    }
  }
}

#undef NNK_UK_ROWS_4
#undef NNK_UK_ROWS_6
#undef NNK_UK_PTR
#undef NNK_UK_ZERO_1
#undef NNK_UK_ZERO_2
#undef NNK_UK_ZERO_3
#undef NNK_UK_LOAD_B_1
#undef NNK_UK_LOAD_B_2
#undef NNK_UK_LOAD_B_3
#undef NNK_UK_TERM_1
#undef NNK_UK_TERM_1_SECOND
#undef NNK_UK_TERM_2
#undef NNK_UK_TERM_3
#undef NNK_UK_AT
#undef NNK_UK_ADD
#undef NNK_UK_SET
#undef NNK_UK_ADD_1
#undef NNK_UK_ADD_2
#undef NNK_UK_ADD_3
#undef NNK_UK_SET_1
#undef NNK_UK_SET_2
#undef NNK_UK_SET_3
#undef NNK_UK_ADD_1_SPLIT
#undef NNK_UK_SET_1_SPLIT
#undef NNK_UK_LOOP
#undef NNK_DEFINE_BLOCK

// ---------------------------------------------------------------- exponential

// exp(x) for a vector, after Cephes' expf: x = n * ln 2 + r with |r| <=
// ln 2 / 2, exp(r) by a polynomial, and the result scaled by 2^n. The
// argument is limited so that 2^n is an ordinary float, which is why the
// result is never zero or infinite. A NaN stays a NaN.
NNK_TARGET static inline NNK_VF NNK_FN(exp_vector)(NNK_VF x) {
  x = NNK_VMIN(x, NNK_VSET1(88.0F));
  x = NNK_VMAX(x, NNK_VSET1(-87.33654F));
  const NNK_VI n = NNK_VROUND_I(NNK_VMUL(x, NNK_VSET1(1.44269504088896341F)));
  const NNK_VF nf = NNK_VI2F(n);
  // ln 2 in two parts, the first with few enough bits that n times it is
  // exact, so that r keeps its accuracy with or without a fused multiply.
  NNK_VF r = NNK_VFNMA(x, nf, NNK_VSET1(0.693359375F));
  r = NNK_VFNMA(r, nf, NNK_VSET1(-2.12194440e-4F));
  NNK_VF poly = NNK_VSET1(1.9875691500e-4F);
  poly = NNK_VFMA(NNK_VSET1(1.3981999507e-3F), poly, r);
  poly = NNK_VFMA(NNK_VSET1(8.3334519073e-3F), poly, r);
  poly = NNK_VFMA(NNK_VSET1(4.1665795894e-2F), poly, r);
  poly = NNK_VFMA(NNK_VSET1(1.6666665459e-1F), poly, r);
  poly = NNK_VFMA(NNK_VSET1(5.0000001201e-1F), poly, r);
  const NNK_VF value =
      NNK_VFMA(NNK_VADD(r, NNK_VSET1(1.0F)), poly, NNK_VMUL(r, r));
  return NNK_VMUL(value, NNK_VPOW2(n));
}

// SiLU(x) = x / (1 + exp(-x)). Below -87 the result is under 1.5e-36 and is
// held there, because the exponential stops growing where its own argument
// is limited.
NNK_TARGET static inline NNK_VF NNK_FN(silu_vector)(NNK_VF x) {
  x = NNK_VMAX(x, NNK_VSET1(-87.0F));
  const NNK_VF e = NNK_FN(exp_vector)(NNK_VSUB(NNK_VZERO(), x));
  return NNK_VDIV(x, NNK_VADD(e, NNK_VSET1(1.0F)));
}

// GELU(x) = x * Phi(x) = max(x, 0) - |x| * Phi(-|x|). The tail Phi(-a) is
// exp(-a * a / 2) * t * Q(t) with t = 1 / (1 + c * a), the form of
// Abramowitz and Stegun 7.1.26 for erfc, with a polynomial Q fitted (by
// kernels_work/tools/fit_gelu.py) so that the largest error of GELU itself is
// 3.3e-9 before rounding. Written this way no large values cancel, so the
// result is accurate for negative x as well.
NNK_TARGET static inline NNK_VF NNK_FN(gelu_vector)(NNK_VF x) {
  // Past 12.5 the tail is under 1e-35 and is held there: the result is x or
  // nothing either way, and no subnormal values arise.
  const NNK_VF a = NNK_VMIN(NNK_VABS(x), NNK_VSET1(12.5F));
  const NNK_VF t =
      NNK_VDIV(NNK_VSET1(1.0F), NNK_VFMA(NNK_VSET1(1.0F), a, NNK_VSET1(0.28F)));
  const NNK_VF e =
      NNK_FN(exp_vector)(NNK_VMUL(NNK_VMUL(a, a), NNK_VSET1(-0.5F)));
  NNK_VF q = NNK_VSET1(-1.0755477795e-01F);
  q = NNK_VFMA(NNK_VSET1(3.9698957018e-01F), q, t);
  q = NNK_VFMA(NNK_VSET1(-2.4851732930e-01F), q, t);
  q = NNK_VFMA(NNK_VSET1(2.7818189731e-01F), q, t);
  q = NNK_VFMA(NNK_VSET1(6.3791612523e-02F), q, t);
  q = NNK_VFMA(NNK_VSET1(1.1710897859e-01F), q, t);
  const NNK_VF tail = NNK_VMUL(NNK_VMUL(e, t), q);
  return NNK_VFNMA(NNK_VMAX(x, NNK_VZERO()), a, tail);
}

// Applies one of the functions above to n values. What is left after the
// whole vectors goes through a padded vector, so that every value is computed
// by the same instructions wherever it is.
#define NNK_DEFINE_MAP(name, vector_fn)                                        \
  NNK_TARGET static void NNK_FN(name)(const float *x, float *y, size_t n) {    \
    size_t i = 0;                                                              \
    for (; i + NNK_VW <= n; i += NNK_VW) {                                     \
      NNK_VSTORE(y + i, NNK_FN(vector_fn)(NNK_VLOAD(x + i)));                  \
    }                                                                          \
    if (i < n) {                                                               \
      float rest[NNK_VW] = {0};                                                \
      memcpy(rest, x + i, (n - i) * sizeof(float));                            \
      NNK_VSTORE(rest, NNK_FN(vector_fn)(NNK_VLOAD(rest)));                    \
      memcpy(y + i, rest, (n - i) * sizeof(float));                            \
    }                                                                          \
  }

NNK_DEFINE_MAP(exp, exp_vector)
NNK_DEFINE_MAP(silu, silu_vector)
NNK_DEFINE_MAP(gelu, gelu_vector)

#undef NNK_DEFINE_MAP

// The softmax of scale * x for each row, scale > 0: exp(scale * (x - max))
// over its sum.
NNK_TARGET static void NNK_FN(softmax_rows)(float *x, int rows, int n,
                                            ptrdiff_t ld, float scale_x) {
  const NNK_VF scales_x = NNK_VSET1(scale_x);
  for (int r = 0; r < rows; r++) {
    float *row = x + (ptrdiff_t)r * ld;
    int j = 0;
    float top = row[0];
    if (n >= NNK_VW) {
      NNK_VF tops = NNK_VLOAD(row);
      for (j = NNK_VW; j + NNK_VW <= n; j += NNK_VW) {
        tops = NNK_VMAX(tops, NNK_VLOAD(row + j));
      }
      top = NNK_VHMAX(tops);
    }
    for (; j < n; j++) {
      if (row[j] > top) {
        top = row[j];
      }
    }
    const NNK_VF shift = NNK_VSET1(top);
    // What is left after the whole vectors: for a row of at least one
    // vector, the row's last vector, worked out before the loop overwrites
    // its first values and stored after it; it gives those values what the
    // loop gave them.
    const int whole = n - n % NNK_VW;
    NNK_VF last = NNK_VZERO();
    if (whole < n && n >= NNK_VW) {
      last = NNK_FN(exp_vector)(
          NNK_VMUL(NNK_VSUB(NNK_VLOAD(row + n - NNK_VW), shift), scales_x));
    }
    NNK_VF sums = NNK_VZERO();
    for (j = 0; j < whole; j += NNK_VW) {
      const NNK_VF e = NNK_FN(exp_vector)(
          NNK_VMUL(NNK_VSUB(NNK_VLOAD(row + j), shift), scales_x));
      NNK_VSTORE(row + j, e);
      sums = NNK_VADD(sums, e);
    }
    float total = NNK_VHSUM(sums);
    if (whole < n) {
      if (n >= NNK_VW) {
        NNK_VSTORE(row + n - NNK_VW, last);
      } else {
        float rest[NNK_VW] = {0};
        memcpy(rest, row, (size_t)n * sizeof(float));
        NNK_VSTORE(rest, NNK_FN(exp_vector)(NNK_VMUL(
                             NNK_VSUB(NNK_VLOAD(rest), shift), scales_x)));
        memcpy(row, rest, (size_t)n * sizeof(float));
      }
      for (j = whole; j < n; j++) {
        total += row[j];
      }
    }
    const float scale = 1.0F / total;
    const NNK_VF scales = NNK_VSET1(scale);
    for (j = 0; j + NNK_VW <= n; j += NNK_VW) {
      NNK_VSTORE(row + j, NNK_VMUL(NNK_VLOAD(row + j), scales));
    }
    for (; j < n; j++) {
      row[j] *= scale;
    }
  }
}

// ---------------------------------------------------------------- norms

// The sum of n values and, given their mean, of their squared distances from
// it. Four running sums each, which is both faster than one and more
// accurate, as each adds up a quarter of the values.
NNK_TARGET static inline float NNK_FN(sum)(const float *x, size_t n) {
  NNK_VF s0 = NNK_VZERO();
  NNK_VF s1 = NNK_VZERO();
  NNK_VF s2 = NNK_VZERO();
  NNK_VF s3 = NNK_VZERO();
  size_t i = 0;
  for (; i + (size_t)4 * NNK_VW <= n; i += (size_t)4 * NNK_VW) {
    s0 = NNK_VADD(s0, NNK_VLOAD(x + i));
    s1 = NNK_VADD(s1, NNK_VLOAD(x + i + NNK_VW));
    s2 = NNK_VADD(s2, NNK_VLOAD(x + i + (size_t)2 * NNK_VW));
    s3 = NNK_VADD(s3, NNK_VLOAD(x + i + (size_t)3 * NNK_VW));
  }
  for (; i + NNK_VW <= n; i += NNK_VW) {
    s0 = NNK_VADD(s0, NNK_VLOAD(x + i));
  }
  float total = NNK_VHSUM(NNK_VADD(NNK_VADD(s0, s1), NNK_VADD(s2, s3)));
  for (; i < n; i++) {
    total += x[i];
  }
  return total;
}

NNK_TARGET static inline float NNK_FN(sum_squares)(const float *x, size_t n,
                                                   float mean) {
  const NNK_VF means = NNK_VSET1(mean);
  NNK_VF s0 = NNK_VZERO();
  NNK_VF s1 = NNK_VZERO();
  NNK_VF s2 = NNK_VZERO();
  NNK_VF s3 = NNK_VZERO();
  size_t i = 0;
  for (; i + (size_t)4 * NNK_VW <= n; i += (size_t)4 * NNK_VW) {
    const NNK_VF d0 = NNK_VSUB(NNK_VLOAD(x + i), means);
    const NNK_VF d1 = NNK_VSUB(NNK_VLOAD(x + i + NNK_VW), means);
    const NNK_VF d2 = NNK_VSUB(NNK_VLOAD(x + i + (size_t)2 * NNK_VW), means);
    const NNK_VF d3 = NNK_VSUB(NNK_VLOAD(x + i + (size_t)3 * NNK_VW), means);
    s0 = NNK_VFMA(s0, d0, d0);
    s1 = NNK_VFMA(s1, d1, d1);
    s2 = NNK_VFMA(s2, d2, d2);
    s3 = NNK_VFMA(s3, d3, d3);
  }
  for (; i + NNK_VW <= n; i += NNK_VW) {
    const NNK_VF d0 = NNK_VSUB(NNK_VLOAD(x + i), means);
    s0 = NNK_VFMA(s0, d0, d0);
  }
  float total = NNK_VHSUM(NNK_VADD(NNK_VADD(s0, s1), NNK_VADD(s2, s3)));
  for (; i < n; i++) {
    total += (x[i] - mean) * (x[i] - mean);
  }
  return total;
}

// y = (x - mean) * gain + shift over n values, with a gain and a shift for
// each value (gains, shifts) or one for all of them (gains and shifts NULL).
NNK_TARGET static inline void NNK_FN(rescale)(const float *x, float *y,
                                              size_t n, float mean, float gain,
                                              float shift, const float *gains,
                                              const float *shifts) {
  const NNK_VF means = NNK_VSET1(mean);
  const NNK_VF gain_all = NNK_VSET1(gain);
  const NNK_VF shift_all = NNK_VSET1(shift);
  size_t i = 0;
  if (gains != NULL) {
    for (; i + NNK_VW <= n; i += NNK_VW) {
      const NNK_VF scaled =
          NNK_VMUL(NNK_VSUB(NNK_VLOAD(x + i), means), gain_all);
      NNK_VSTORE(y + i,
                 NNK_VFMA(NNK_VLOAD(shifts + i), scaled, NNK_VLOAD(gains + i)));
    }
    for (; i < n; i++) {
      y[i] = (x[i] - mean) * gain * gains[i] + shifts[i];
    }
    return;
  }
  for (; i + NNK_VW <= n; i += NNK_VW) {
    NNK_VSTORE(y + i, NNK_VFMA(shift_all, NNK_VSUB(NNK_VLOAD(x + i), means),
                               gain_all));
  }
  for (; i < n; i++) {
    y[i] = (x[i] - mean) * gain + shift;
  }
}

NNK_TARGET static void NNK_FN(layer_norm)(const float *x, const float *w,
                                          const float *b, float *y, int rows,
                                          int d) {
  for (int r = 0; r < rows; r++) {
    const float *xr = x + (size_t)r * (size_t)d;
    const float mean = NNK_FN(sum)(xr, (size_t)d) / (float)d;
    const float var = NNK_FN(sum_squares)(xr, (size_t)d, mean) / (float)d;
    const float scale = (float)(1.0 / sqrt((double)var + 1e-5));
    NNK_FN(rescale)(xr, y + (size_t)r * (size_t)d, (size_t)d, mean, scale, 0.0F,
                    w, b);
  }
}

NNK_TARGET static void NNK_FN(group_norm)(float *x, const float *w,
                                          const float *b, int groups,
                                          int channels, int plane) {
  const int per_group = channels / groups;
  const size_t count = (size_t)per_group * (size_t)plane;
  for (int g = 0; g < groups; g++) {
    float *base = x + (size_t)g * count;
    const float mean = NNK_FN(sum)(base, count) / (float)count;
    const float var = NNK_FN(sum_squares)(base, count, mean) / (float)count;
    const float scale = (float)(1.0 / sqrt((double)var + 1e-5));
    for (int ch = 0; ch < per_group; ch++) {
      float *values = base + (size_t)ch * (size_t)plane;
      NNK_FN(rescale)(values, values, (size_t)plane, mean,
                      w[g * per_group + ch] * scale, b[g * per_group + ch],
                      NULL, NULL);
    }
  }
}

#undef NNK_NR
