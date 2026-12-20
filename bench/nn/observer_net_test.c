// Checks the C observer network against values captured from PyTorch, checks
// counterfactual features 4 and 5 against the captured feature array, and
// times a call.
// usage: observer_net_test <weights.bin> <fixtures.bin> [stride]
// With a stride of s, only every s-th captured call is used.
#include "../../src/ent/observer_net.h"
#include "../../src/compat/nn_kernels.h"
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { SLOTS = 27, CF_DIM = 6, TIMED_CALLS = 24 };

// One captured call: up to 27 positions (one for each tile type the opponent
// might have held besides the tiles played) and all of their moves.
typedef struct Call {
  int tiles_played, actual_score;
  int row, col, dir, tiles_length;  // the move played
  uint8_t tiles[15], tile_is_blank[15];
  int32_t *live;                    // tile type of each position
  int32_t offsets[SLOTS + 1];       // moves of tile type c: [offsets[c], offsets[c + 1])
  ObserverPositions pos;
  ObserverMoves mv;
  float *q_wp, *q_sp;               // PyTorch's scores
  int32_t matched[SLOTS];           // index of the move played among each type's moves
  float feats[SLOTS * CF_DIM];      // what compute_counterfactual_27 returned
} Call;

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

static void *read_array(size_t size, FILE *f) {
  void *data = malloc(size > 0 ? size : 1);
  if (data == NULL) {
    fprintf(stderr, "out of memory\n");
    exit(1);
  }
  must_read(data, size, f);
  return data;
}

// Reads the next call, or passes over it when `keep` is false.
static void read_call(Call *c, FILE *f, int keep) {
  int32_t head[8];
  must_read(head, sizeof(head), f);
  const size_t b = (size_t)head[0];
  const size_t t = (size_t)head[1];
  if (!keep) {
    const size_t rest = 30 + 4 * b + sizeof(c->offsets) + b * (225 + 225 + 1800 + 1800 + 450 + 27 + 27 + 24) +
                        t * (4 + 6 + 30 + 4 + 27 + 1 + 8) + sizeof(c->matched) + sizeof(c->feats);
    if (fseek(f, (long)rest, SEEK_CUR) != 0) {
      fprintf(stderr, "fixtures file is cut short\n");
      exit(1);
    }
    return;
  }
  c->pos.count = head[0];
  c->mv.count = head[1];
  c->tiles_played = head[2];
  c->actual_score = head[3];
  c->row = head[4];
  c->col = head[5];
  c->dir = head[6];
  c->tiles_length = head[7];
  must_read(c->tiles, 15, f);
  must_read(c->tile_is_blank, 15, f);
  c->live = read_array(4 * b, f);
  must_read(c->offsets, sizeof(c->offsets), f);
  c->pos.board_tiles = read_array(b * 225, f);
  c->pos.board_is_blank = read_array(b * 225, f);
  c->pos.cross_sets = read_array(4 * b * 450, f);
  c->pos.cross_scores = read_array(4 * b * 450, f);
  c->pos.anchors = read_array(b * 450, f);
  c->pos.my_rack = read_array(b * 27, f);
  c->pos.unseen_counts = read_array(b * 27, f);
  c->pos.scalars = read_array(4 * b * 6, f);
  c->mv.position = read_array(4 * t, f);
  c->mv.move_type = read_array(t, f);
  c->mv.row = read_array(t, f);
  c->mv.col = read_array(t, f);
  c->mv.dir = read_array(t, f);
  c->mv.tiles_length = read_array(t, f);
  c->mv.tiles_played = read_array(t, f);
  c->mv.tiles = read_array(t * 15, f);
  c->mv.tile_is_blank = read_array(t * 15, f);
  c->mv.score = read_array(4 * t, f);
  c->mv.leave_counts = read_array(t * 27, f);
  c->mv.is_bingo = read_array(t, f);
  c->q_wp = read_array(4 * t, f);
  c->q_sp = read_array(4 * t, f);
  must_read(c->matched, sizeof(c->matched), f);
  must_read(c->feats, sizeof(c->feats), f);
}

static int compare_ints(const void *a, const void *b) {
  return *(const int *)a - *(const int *)b;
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
    fprintf(stderr, "usage: %s <weights.bin> <fixtures.bin> [stride]\n", argv[0]);
    return 2;
  }
  const char *error = NULL;
  double t0 = now();
  ObserverNet *net = observer_net_load(argv[1], &error);
  if (net == NULL) {
    fprintf(stderr, "load failed: %s\n", error);
    return 1;
  }
  printf("loaded in %.1f ms\n", 1e3 * (now() - t0));
  FILE *f = fopen(argv[2], "rb");
  if (f == NULL) {
    fprintf(stderr, "cannot open fixtures\n");
    return 1;
  }
  int captured = 0;
  must_read(&captured, 4, f);
  const int stride = argc > 3 && atoi(argv[3]) > 1 ? atoi(argv[3]) : 1;
  const int n = (captured + stride - 1) / stride;
  Call *calls = calloc((size_t)n, sizeof(Call));
  int max_moves = 1;
  long total_moves = 0, total_positions = 0;
  int *move_counts = calloc((size_t)n, sizeof(int));
  for (int k = 0; k < captured; k++) {
    const int i = k / stride;
    read_call(&calls[i], f, k % stride == 0);
    if (k % stride != 0) {
      continue;
    }
    move_counts[i] = calls[i].mv.count;
    total_moves += calls[i].mv.count;
    total_positions += calls[i].pos.count;
    if (calls[i].mv.count > max_moves) {
      max_moves = calls[i].mv.count;
    }
  }
  fclose(f);
  qsort(move_counts, (size_t)n, sizeof(int), compare_ints);
  float *wp = malloc(sizeof(float) * (size_t)max_moves);
  float *sp = malloc(sizeof(float) * (size_t)max_moves);

  // The network against PyTorch, the search for the move played, and
  // features 4 and 5, first from PyTorch's scores and then from this
  // network's own.
  const double tolerance = 1e-4;
  double worst_wp = 0, worst_sp = 0, sum_wp = 0, sum_sp = 0, largest_sp = 0;
  long over_wp = 0, over_sp = 0;
  int racks = 0, found = 0, wrong_index = 0, inexact = 0;
  double worst_f4 = 0, worst_f5 = 0;
  // A spread of the calls is timed: each whole, and again with no moves,
  // which leaves the encoding of its positions.
  const int timing_stride = n > TIMED_CALLS ? n / TIMED_CALLS : 1;
  double call_s = 0, encode_s = 0;
  long timed = 0, timed_positions = 0, timed_moves = 0;
  for (int i = 0; i < n; i++) {
    const Call *c = &calls[i];
    t0 = now();
    if (!observer_net_score(net, &c->pos, &c->mv, wp, sp)) {
      fprintf(stderr, "call %d could not be scored\n", i);
      return 1;
    }
    if (i % timing_stride == 0) {
      call_s += now() - t0;
      ObserverMoves none = c->mv;
      none.count = 0;
      t0 = now();
      observer_net_score(net, &c->pos, &none, NULL, NULL);
      encode_s += now() - t0;
      timed++;
      timed_positions += c->pos.count;
      timed_moves += c->mv.count;
    }
    for (int m = 0; m < c->mv.count; m++) {
      const double dw = fabs((double)wp[m] - c->q_wp[m]);
      const double ds = fabs((double)sp[m] - c->q_sp[m]);
      sum_wp += dw;
      sum_sp += ds;
      // Written so that a score that is not a number counts as over.
      if (!(dw <= tolerance)) {
        over_wp++;
      }
      if (!(ds <= tolerance)) {
        over_sp++;
      }
      if (dw > worst_wp) {
        worst_wp = dw;
      }
      if (ds > worst_sp) {
        worst_sp = ds;
      }
      if (fabs(c->q_sp[m]) > largest_sp) {
        largest_sp = fabs(c->q_sp[m]);
      }
    }
    // A tile type with no position (none unseen) keeps features of zero.
    uint8_t is_live[SLOTS] = {0};
    for (int b = 0; b < c->pos.count; b++) {
      is_live[c->live[b]] = 1;
    }
    for (int t = 0; t < SLOTS; t++) {
      const int lo = c->offsets[t], hi = c->offsets[t + 1];
      int played = -1;
      if (is_live[t] && hi > lo) {
        played = observer_find_placement(&c->mv, lo, hi, c->row, c->col, c->dir, c->tiles_length, c->tiles,
                                         c->tile_is_blank);
        racks++;
        found += played >= 0;
      }
      if (played != c->matched[t]) {
        wrong_index++;
      }
      float f4, f5;
      observer_regret_features(c->q_wp + lo, c->q_sp + lo, hi - lo, played, &f4, &f5);
      if (f4 != c->feats[t * CF_DIM + 4] || f5 != c->feats[t * CF_DIM + 5]) {
        inexact++;
      }
      observer_regret_features(wp + lo, sp + lo, hi - lo, played, &f4, &f5);
      const double d4 = fabs((double)f4 - c->feats[t * CF_DIM + 4]);
      const double d5 = fabs((double)f5 - c->feats[t * CF_DIM + 5]);
      if (!(d4 <= worst_f4)) {
        worst_f4 = d4;
      }
      if (!(d5 <= worst_f5)) {
        worst_f5 = d5;
      }
    }
  }
  printf("network against PyTorch on %d of %d captured calls, %ld positions, %ld moves:\n", n, captured,
         total_positions, total_moves);
  printf("  q_wp: largest difference %.2e, mean %.2e, %ld moves over %.0e\n", worst_wp, sum_wp / total_moves, over_wp,
         tolerance);
  printf("  q_sp: largest difference %.2e, mean %.2e, %ld moves over %.0e (in points; the largest spread is %.1f, "
         "where float32 values are %.1e apart)\n",
         worst_sp, sum_sp / total_moves, over_sp, tolerance, largest_sp,
         (double)(nextafterf((float)largest_sp, INFINITY) - (float)largest_sp));
  printf("move played: found for %d of %d racks; %d of %d indices differ from the captured ones\n", found, racks,
         wrong_index, n * SLOTS);
  printf("features 4 and 5 from PyTorch's scores: %d of %d rows differ from the captured features (must be 0)\n",
         inexact, n * SLOTS);
  printf("features 4 and 5 from this network's scores: largest difference %.2e (win probability), %.2e (spread)\n",
         worst_f4, worst_f5);
  const int passed = over_wp == 0 && over_sp == 0 && wrong_index == 0 && inexact == 0 && worst_f4 <= tolerance &&
                     worst_f5 <= tolerance;
  printf("%s\n", passed ? "PASS" : "FAIL");

  printf("time per call, over %ld calls of %.1f positions and %.0f moves on average: %.1f ms, of which %.1f ms "
         "encodes the positions (%.2f ms each) and %.1f ms scores the moves (%.2f us each)\n",
         timed, (double)timed_positions / timed, (double)timed_moves / timed, 1e3 * call_s / timed,
         1e3 * encode_s / timed, 1e3 * encode_s / timed_positions, 1e3 * (call_s - encode_s) / timed,
         1e6 * (call_s - encode_s) / timed_moves);
  printf("the calls checked have %.1f positions and %.0f moves on average; median %d moves, largest %d\n",
         (double)total_positions / n, (double)total_moves / n, move_counts[n / 2], move_counts[n - 1]);
  free(wp);
  free(sp);
  free(move_counts);
  free(calls);
  observer_net_free(net);
  return passed ? 0 : 1;
}
