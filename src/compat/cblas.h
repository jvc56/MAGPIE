#ifndef COMPAT_CBLAS_H
#define COMPAT_CBLAS_H

// The BLAS of the build, for the belief networks (src/ent/belief_net.c and
// src/ent/observer_net.c). The Makefile defines BELIEF_USE_BLAS where it
// links one: on macOS, Apple's Accelerate. Without it this header declares
// nothing and the networks run their plain C loops, which give the same
// results much more slowly.
// The classic interface, not ACCELERATE_NEW_LAPACK: the new one binds
// cblas_sgemm to a symbol that only macOS 13.3 and later have, and MAGPIEdx
// supports macOS 11, where a missing symbol stops the whole app from launching.
// The networks only call cblas_sgemm with small int sizes, which both
// interfaces handle the same way.
#ifdef BELIEF_USE_BLAS
#include <Accelerate/Accelerate.h>
#endif

#endif
