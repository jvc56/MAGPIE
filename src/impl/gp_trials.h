#ifndef GP_TRIALS_H
#define GP_TRIALS_H

#include <stdbool.h>

// The signal variances gp_fit_by_likelihood chooses among: standard
// deviations from 0.3 to 32 percentage points about the prior mean, for
// values on the scale of win percentages. They are fixed values, not
// multiples of an estimate from the data: the residuals' variance less the
// noise comes out negative when the samples are few and noisy, such as a
// few rollouts a play that each play the game out and score 0 or 1, and a
// fit on multiples of its floor left every prediction on the prior mean.
// The smallest values still let a fit fall back on the prior mean when the
// samples show nothing beyond it.
static const double gp_signal_variances[] = {1e-5, 3e-5, 1e-4, 3e-4, 1e-3,
                                             3e-3, 1e-2, 3e-2, 1e-1};

enum {
  GP_NUM_SIGNAL_VARIANCES =
      sizeof(gp_signal_variances) / sizeof(gp_signal_variances[0]),
};

// Lengths are visited in order. On a tie the original signal-major search
// preferred the lower signal index, then the first length for that signal.
// The initial best_signal_idx of -1 also keeps a tied -INFINITY from winning.
static inline bool gp_trial_is_better(const double likelihood,
                                      const int signal_idx,
                                      const double best_likelihood,
                                      const int best_signal_idx) {
  return likelihood > best_likelihood ||
         (likelihood == best_likelihood && signal_idx < best_signal_idx);
}

#endif
