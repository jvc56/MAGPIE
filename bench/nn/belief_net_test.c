// Checks the C belief network against values captured from PyTorch, checks
// the distribution against itself, and times each step.
// usage: belief_net_test <weights.bin> <fixtures.bin>
#include "../../src/ent/belief_net.h"
#include "../../src/compat/nn_kernels.h"
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct Case {
  BeliefNetInput in;
  float pi[5], f_keep[5 * 27 * 8], f_exch[5 * 27 * 8];
  int keep, exch;
  float mean[27], has[27];
} Case;

static double now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void must_read(void *dst, size_t size, FILE *f) {
  if (fread(dst, 1, size, f) != size) {
    fprintf(stderr, "fixtures file is cut short\n");
    exit(1);
  }
}

static double enumerate(const BeliefDist *dist, uint8_t counts[27], int t, int left) {
  if (t == 27) {
    return left == 0 ? exp(belief_dist_log_prob(dist, counts)) : 0.0;
  }
  double total = 0.0;
  for (int c = 0; c <= left && c <= dist->unseen[t]; c++) {
    counts[t] = (uint8_t)c;
    total += enumerate(dist, counts, t + 1, left - c);
  }
  counts[t] = 0;
  return total;
}

int main(int argc, char **argv) {
  // NNK_PATH (portable, neon, sse2 or avx2) picks the kernels' code path.
  const char *want_path = getenv("NNK_PATH");
  if (want_path != NULL) {
    int found = 0;
    for (int p = 0; p < (int)NNK_PATH_COUNT; p++) {
      if (strcmp(want_path, nnk_path_name((NnkPath)p)) == 0) {
        found = 1;
        if (!nnk_set_path((NnkPath)p)) {
          fprintf(stderr, "kernel path %s is not available on this CPU\n", want_path);
          return 3;
        }
      }
    }
    if (!found) {
      fprintf(stderr, "unknown kernel path %s\n", want_path);
      return 2;
    }
  }
#if defined(__x86_64__) || defined(_M_X64)
  // NNK_FTZ=1 flushes denormal results and inputs to zero (MXCSR FTZ and
  // DAZ), to see whether denormals slow the networks on this CPU.
  if (getenv("NNK_FTZ") != NULL) {
    _mm_setcsr(_mm_getcsr() | 0x8040);
  }
#endif
  printf("kernel path: %s%s\n", nnk_path_name(nnk_path()),
         getenv("NNK_FTZ") != NULL ? ", denormals flushed" : "");
  if (argc < 3) {
    fprintf(stderr, "usage: %s <weights.bin> <fixtures.bin>\n", argv[0]);
    return 2;
  }
  const char *error = NULL;
  double t0 = now();
  BeliefNet *net = belief_net_load(argv[1], &error);
  if (net == NULL) {
    fprintf(stderr, "load failed: %s\n", error);
    return 1;
  }
  printf("loaded in %.1f ms; history %d, counterfactual features %d\n", 1e3 * (now() - t0),
         belief_net_hist_len(net), belief_net_cf_dim(net));
  FILE *f = fopen(argv[2], "rb");
  if (f == NULL) {
    fprintf(stderr, "cannot open fixtures\n");
    return 1;
  }
  int n = 0;
  must_read(&n, 4, f);
  Case *cases = calloc((size_t)n, sizeof(Case));
  const int hl = belief_net_hist_len(net), cf = belief_net_cf_dim(net);
  for (int i = 0; i < n; i++) {
    Case *c = &cases[i];
    must_read(c->in.board_tiles, 225, f);
    must_read(c->in.board_is_blank, 225, f);
    must_read(c->in.last_placed, 225, f);
    must_read(c->in.unseen, 27, f);
    must_read(c->in.my_rack, 27, f);
    must_read(c->in.scalars, 4 * 12, f);
    must_read(c->in.hist, 4 * (size_t)hl * 36, f);
    must_read(c->in.cf, 4 * 27 * (size_t)cf, f);
    must_read(c->pi, 4 * 5, f);
    must_read(c->f_keep, 4 * 1080, f);
    must_read(c->f_exch, 4 * 1080, f);
    must_read(&c->keep, 4, f);
    must_read(&c->exch, 4, f);
    must_read(c->mean, 4 * 27, f);
    must_read(c->has, 4 * 27, f);
  }
  fclose(f);

  BeliefNetOutput *outs = calloc((size_t)n, sizeof(BeliefNetOutput));
  double worst_pi = 0, worst_keep = 0, worst_exch = 0, largest = 0;
  for (int i = 0; i < n; i++) {
    belief_net_forward(net, &cases[i].in, &outs[i]);
    for (int m = 0; m < 5; m++) {
      double d = fabs(outs[i].pi_logits[m] - cases[i].pi[m]);
      if (d > worst_pi) worst_pi = d;
      for (int t = 0; t < 27; t++) {
        for (int c = 0; c < 8; c++) {
          const float want = cases[i].f_keep[(m * 27 + t) * 8 + c];
          d = fabs(outs[i].f_keep[m][t][c] - want);
          if (d > worst_keep) worst_keep = d;
          if (fabs(want) > largest) largest = fabs(want);
          d = fabs(outs[i].f_exch[m][t][c] - cases[i].f_exch[(m * 27 + t) * 8 + c]);
          if (d > worst_exch) worst_exch = d;
        }
      }
    }
  }
  printf("network against PyTorch on %d positions: largest difference in mixture logits %.2e, "
         "keep potentials %.2e, exchange potentials %.2e (largest potential %.1f)\n",
         n, worst_pi, worst_keep, worst_exch, largest);

  // Exact marginals against the means of PyTorch's 1,024 sampled racks.
  const double hedge = 154.0 / 1024.0;
  double sum_abs = 0, sum_z2 = 0, worst = 0;
  int cells = 0, zcells = 0;
  BeliefDist dist;
  for (int i = 0; i < n; i++) {
    if (!belief_dist_prepare(&dist, &outs[i], outs[i].f_keep, cases[i].in.unseen, cases[i].keep, hedge)) {
      printf("case %d cannot be prepared\n", i);
      continue;
    }
    double mean[27], present[27];
    belief_dist_marginals(&dist, mean, present);
    double total = 0;
    for (int t = 0; t < 27; t++) {
      total += mean[t];
      const double d = fabs(present[t] - cases[i].has[t]);
      sum_abs += d;
      cells++;
      if (d > worst) worst = d;
      if (present[t] > 0.02 && present[t] < 0.98) {
        const double se = sqrt(present[t] * (1 - present[t]) / 1024.0);
        sum_z2 += (d / se) * (d / se);
        zcells++;
      }
    }
    if (fabs(total - cases[i].keep) > 1e-6) {
      printf("case %d: expected counts sum to %.6f, not %d\n", i, total, cases[i].keep);
    }
  }
  printf("exact chance of each letter against PyTorch's sampled racks: mean difference %.4f, largest %.4f, "
         "root-mean-square z %.2f over %d cells (about 1 means only sampling noise)\n",
         sum_abs / cells, worst, sqrt(sum_z2 / zcells), zcells);

  // The sampler against the exact marginals, and the probabilities' total.
  double worst_sample = 0, worst_total = 0;
  int totals = 0;
  uint64_t rng = 0x9E3779B97F4A7C15ULL;
  for (int i = 0; i < n && i < 40; i++) {
    belief_dist_prepare(&dist, &outs[i], outs[i].f_keep, cases[i].in.unseen, cases[i].keep, hedge);
    double mean[27], present[27], seen[27] = {0};
    belief_dist_marginals(&dist, mean, present);
    const int draws = 200000;
    uint8_t counts[27];
    for (int s = 0; s < draws; s++) {
      belief_dist_sample(&dist, &rng, counts);
      for (int t = 0; t < 27; t++) seen[t] += counts[t] > 0;
    }
    for (int t = 0; t < 27; t++) {
      const double d = fabs(seen[t] / draws - present[t]);
      if (d > worst_sample) worst_sample = d;
    }
    if (cases[i].keep <= 3) {
      memset(counts, 0, 27);
      const double total = enumerate(&dist, counts, 0, cases[i].keep);
      if (fabs(total - 1.0) > worst_total) worst_total = fabs(total - 1.0);
      totals++;
    }
  }
  printf("sampler against exact marginals (200,000 draws, 40 positions): largest difference %.4f; "
         "probabilities of all outcomes sum to 1 within %.1e (%d positions)\n",
         worst_sample, worst_total, totals);

  // Timing.
  const int rounds = 5;
  t0 = now();
  for (int r = 0; r < rounds; r++) {
    for (int i = 0; i < n; i++) belief_net_forward(net, &cases[i].in, &outs[i]);
  }
  const double forward_ms = 1e3 * (now() - t0) / (rounds * n);
  t0 = now();
  for (int r = 0; r < 20; r++) {
    for (int i = 0; i < n; i++) {
      double mean[27], present[27];
      belief_dist_prepare(&dist, &outs[i], outs[i].f_keep, cases[i].in.unseen, cases[i].keep, hedge);
      belief_dist_marginals(&dist, mean, present);
    }
  }
  const double dist_us = 1e6 * (now() - t0) / (20 * n);
  t0 = now();
  uint8_t counts[27];
  for (int i = 0; i < n; i++) {
    belief_dist_prepare(&dist, &outs[i], outs[i].f_keep, cases[i].in.unseen, cases[i].keep, hedge);
    for (int s = 0; s < 1024; s++) belief_dist_sample(&dist, &rng, counts);
  }
  const double sample_us = 1e6 * (now() - t0) / n;
  printf("time per position: network %.2f ms, exact distribution and marginals %.1f us, drawing 1,024 racks %.1f us\n",
         forward_ms, dist_us, sample_us);
  free(outs);
  free(cases);
  belief_net_free(net);
  return 0;
}
