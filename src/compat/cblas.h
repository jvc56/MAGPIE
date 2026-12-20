#ifndef COMPAT_CBLAS_H
#define COMPAT_CBLAS_H

// The BLAS of the build, for the belief networks (src/ent/belief_net.c and
// src/ent/observer_net.c). The Makefile defines BELIEF_USE_BLAS where it
// links one: on macOS, Apple's Accelerate. Without it this header declares
// nothing and the networks run their plain C loops, which give the same
// results much more slowly.
#ifdef BELIEF_USE_BLAS
#define ACCELERATE_NEW_LAPACK
#include <Accelerate/Accelerate.h>
#endif

#endif
