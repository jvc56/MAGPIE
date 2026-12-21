#ifndef COMPAT_CBLAS_H
#define COMPAT_CBLAS_H

// The BLAS of the build, for the belief networks (src/ent/belief_net.c and
// src/ent/observer_net.c). The Makefile defines BELIEF_USE_BLAS where it
// links one: on macOS, Apple's Accelerate. Without it this header declares
// nothing and the networks run their plain C loops (src/compat/nn_kernels.h),
// which give the same results more slowly.
// The classic interface, not ACCELERATE_NEW_LAPACK: the new one binds
// cblas_sgemm to a symbol that only macOS 13.3 and later have, and MAGPIEdx
// supports macOS 11, where a missing symbol stops the whole app from launching.
// The networks only call cblas_sgemm with small int sizes, which both
// interfaces handle the same way.
// COMPAT_CBLAS says which: 1 with the BLAS, 0 without.
#ifdef BELIEF_USE_BLAS
#define COMPAT_CBLAS 1
// Only the Accelerate headers the networks use (its BLAS, and vDSP and
// vForce for the observer's softmax), not its umbrella
// <Accelerate/Accelerate.h>: the umbrella also pulls in vecLib's Sparse
// headers, which in the macOS 26 SDK use __builtin_available(visionOS ...),
// which clang releases other than Apple's (17 and 18, say) reject.
// -framework Accelerate links either way.
#include <vecLib/cblas.h>
#include <vecLib/vDSP.h>
#include <vecLib/vForce.h>
#include <stdbool.h>

// c = alpha * a * b + beta * c, or with b transposed, all row-major, by
// Accelerate's classic cblas_sgemm. Apple marks that deprecated from macOS
// 13.3, so a build that targets 13.3 or later (as a local build without
// MACOSX_DEPLOYMENT_TARGET does: it targets the SDK's own version) warns at
// each call, and -Werror makes that an error. The release builds target
// macOS 11, where the classic interface is the only one, so the warning is
// silenced here, for this call only.
static inline void compat_cblas_sgemm(bool transpose_b, int m, int n, int k,
                                      float alpha, const float *a, int lda,
                                      const float *b, int ldb, float beta,
                                      float *c, int ldc) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
  cblas_sgemm(CblasRowMajor, CblasNoTrans,
              transpose_b ? CblasTrans : CblasNoTrans, m, n, k, alpha, a, lda,
              b, ldb, beta, c, ldc);
#pragma GCC diagnostic pop
}
#else
#define COMPAT_CBLAS 0
#endif

#endif
