#ifndef GP_H
#define GP_H

#include "../def/lamc_defs.h"
#include <stdbool.h>

// Gaussian process regression for Locally Adaptive Monte Carlo (lamc.h):
// fits observed values at points of a feature space, with a known noise
// variance per point, and predicts the mean and variance elsewhere.

typedef struct GaussianProcess GaussianProcess;

typedef struct GaussianProcessParams {
  gp_kernel_t kernel;
  // Per dimension: 1 / length scale. 0 leaves the dimension out.
  const double *inverse_length_scales;
  double signal_variance;
  // The prior mean, the same everywhere.
  double prior_mean;
} GaussianProcessParams;

GaussianProcess *gp_create(int max_points, int num_dims);
void gp_destroy(GaussianProcess *gp);

// Fits num_points observations: points (num_points x num_dims, row-major),
// their values, and each value's noise variance. The points are copied.
// Adds jitter to the diagonal if the kernel matrix is not numerically
// positive definite, and returns false only if that fails too.
bool gp_fit(GaussianProcess *gp, const GaussianProcessParams *params,
            const double *points, const double *values,
            const double *noise_variances, int num_points);

// Fits as gp_fit does, with the kernel given and a prior mean of 0 (both
// LAMC searches take their prior line off the values first), choosing two
// hyperparameters by log marginal likelihood: the signal variance, among
// fixed values for values on the scale of win percentages (from 0 to 1),
// and a multiple of the length scales of base_inverse_length_scales (one
// per dimension), among the num_length_multiples length_multiples. Returns
// false if no choice fits.
bool gp_fit_by_likelihood(GaussianProcess *gp, gp_kernel_t kernel,
                          const double *base_inverse_length_scales,
                          const double *length_multiples,
                          int num_length_multiples, const double *points,
                          const double *values, const double *noise_variances,
                          int num_points);

// The log marginal likelihood of the last fit's values.
double gp_get_log_marginal_likelihood(const GaussianProcess *gp);

// The posterior mean and variance at point. Either output may be NULL. Uses
// the process's scratch space, so one process predicts on one thread at a
// time.
void gp_predict(GaussianProcess *gp, const double *point, double *mean,
                double *variance);

// Bounds that hold at every point after a fit: the posterior mean is at most
// *mean_bound and the posterior variance at most *variance_bound. The
// kernel's values lie between 0 and the signal variance, so the mean is at
// most the prior mean plus the signal variance times the positive weights.
void gp_get_bounds(const GaussianProcess *gp, double *mean_bound,
                   double *variance_bound);

// The gradient of the posterior mean at point, num_dims values.
void gp_mean_gradient(const GaussianProcess *gp, const double *point,
                      double *gradient);

#endif
