// Smooth cube strategies: probabilities are interpolated between nodes of (tiles in bag, log-odds of the public chance p,
// log-odds of the own-rack chance less that of p), so there are no bin edges to exploit.
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef ST
#define ST 4
#endif
enum { NBG = 13, NP = 8 * ST + 1, NR = 9 * ST / 2 + 1, NT = 7, NB = NBG * NP * NR, NS = 2 * NB };
static const float BGN[NBG] = {1, 3, 5, 7, 10, 14, 20, 28, 38, 50, 62, 74, 87};
typedef struct __attribute__((packed)) { uint16_t p, x, y; uint8_t bag, m, fx, fy, qx, qy; } Turn;
typedef struct { int32_t n, s; } GameR;
typedef struct { float d[NS], a[NS]; } Tab;
static Turn *T; static GameR *G; static int64_t *S; static int ng; static float LO[65536]; static uint8_t bgi[256]; static float bgf[256];
static void *rd(const char *fn, size_t *n) { FILE *f = fopen(fn, "rb"); if (!f) { perror(fn); exit(1); } fseek(f, 0, 2); *n = ftell(f); rewind(f); void *p = malloc(*n); if (fread(p, 1, *n, f) != *n) exit(1); fclose(f); return p; }
static void load(const char *pre) { char fn[300]; size_t n; snprintf(fn, 300, "%s.turns", pre); T = rd(fn, &n); snprintf(fn, 300, "%s.games", pre); G = rd(fn, &n); ng = n / 8; S = malloc(8 * (ng + 1)); S[0] = 0; for (int i = 0; i < ng; i++) S[i + 1] = S[i] + G[i].n;
  for (int i = 0; i < 65536; i++) { double v = fmin(fmax(i / 65535., .0005), .9995); LO[i] = log(v / (1 - v)); }
  for (int b = 0; b < 256; b++) { float v = b < 1 ? 1 : b > 87 ? 87 : b; int k = 0; while (k < NBG - 2 && v >= BGN[k + 1]) k++; bgi[b] = k; bgf[b] = (v - BGN[k]) / (BGN[k + 1] - BGN[k]); } }
typedef struct { int i[8]; float w[8]; } Nd;
static inline void node(const Turn *t, uint16_t v, Nd *o) {
  float a = (LO[t->p] + 4) * ST, r = (LO[v] - LO[t->p] + 2.25f) * ST; a = a < 0 ? 0 : a > NP - 1.001f ? NP - 1.001f : a; r = r < 0 ? 0 : r > NR - 1.001f ? NR - 1.001f : r;
  const int ai = a, ri = r, b = bgi[t->bag]; const float af = a - ai, rf = r - ri, bf = bgf[t->bag]; int k = 0;
  for (int x = 0; x < 2; x++) for (int y = 0; y < 2; y++) for (int z = 0; z < 2; z++, k++) { o->i[k] = ((b + x) * NP + ai + y) * NR + ri + z; o->w[k] = (x ? bf : 1 - bf) * (y ? af : 1 - af) * (z ? rf : 1 - rf); } }
static inline float ev(const float *t, const Nd *n) { float s = 0; for (int k = 0; k < 8; k++) s += n->w[k] * t[n->i[k]]; return s; }
// ---- training: self-play, optionally sharing the opponent seat with fixed policies (per-turn files)
typedef struct { const Tab *s; double eps; int lo, hi; float *rd, *ra; double val; const uint8_t *fx; int seat; } Job;
static void *twork(void *arg) { Job *j = arg; memset(j->rd, 0, 4 * NS); memset(j->ra, 0, 4 * NS); j->val = 0; Nd nd[80], na[80];
  for (int g = j->lo; g < j->hi; g++) { const int n = G[g].n; const Turn *t = T + S[g]; double W[81][3], R[81][3]; float d[80][2], a[80][2]; memset(R, 0, sizeof R); R[0][0] = 1;
    for (int i = 0; i < n; i++) { const int m = t[i].m, opp = 2 - m; const uint8_t *q4 = j->fx ? j->fx + 4 * (S[g] + i) : 0;
      if (t[i].bag) { node(t + i, t[i].x, nd + i); node(t + i, t[i].y, na + i); }
      for (int o = 0; o < 2; o++) { float q, w; if (!t[i].bag) { q = t[i].x > 64000; w = t[i].y <= 64000; } else { const float e = j->eps;
          q = q4 && m != j->seat ? q4[o] / 255.f : e + (1 - 2 * e) * ev(j->s->d + o * NB, nd + i); w = q4 && m == j->seat ? q4[2 + o] / 255.f : e + (1 - 2 * e) * ev(j->s->a + o * NB, na + i); }
        d[i][o] = q; a[i][o] = w; const int h = o ? 1 + m : 0; const double r = R[i][h]; R[i + 1][h] += r * (1 - q); R[i + 1][opp] += r * q * w * 2; }
      R[i + 1][opp] += R[i][opp]; }
    W[n][0] = W[n][1] = W[n][2] = G[g].s;
    for (int i = n - 1; i >= 0; i--) { const int m = t[i].m, opp = 2 - m; const double sm = m ? -1 : 1; W[i][opp] = W[i + 1][opp];
      for (int o = 0; o < 2; o++) { const int h = o ? 1 + m : 0; const double va = 2 * W[i + 1][opp], vn = W[i + 1][h], vd = a[i][o] * va + (1 - a[i][o]) * sm;
        if (t[i].bag) { if (!j->fx || m == j->seat) { const float z = R[i][h] * sm * (vd - vn); for (int k = 0; k < 8; k++) j->rd[o * NB + nd[i].i[k]] += z * nd[i].w[k]; }
          if (!j->fx || m != j->seat) { const float z = R[i][h] * d[i][o] * -sm * (va - sm); for (int k = 0; k < 8; k++) j->ra[o * NB + na[i].i[k]] += z * na[i].w[k]; } }
        W[i][h] = d[i][o] * vd + (1 - d[i][o]) * vn; } }
    j->val += j->fx && j->seat ? -W[0][0] : W[0][0]; }
  return 0; }
static double pass(const Tab *s, double eps, const uint8_t *fx, int seat, int part, double mix, double *rdv, double *rav) { // part: which of 4 slices of the games
  static float buf[NT][2][NS]; Job j[NT]; pthread_t th[NT]; double v = 0; const int64_t a = (int64_t)ng * part / 4, b = (int64_t)ng * (part + 1) / 4;
  for (int i = 0; i < NT; i++) { j[i] = (Job){s, eps, a + (b - a) * i / NT, a + (b - a) * (i + 1) / NT, buf[i][0], buf[i][1], 0, fx, seat}; pthread_create(th + i, 0, twork, j + i); }
  for (int i = 0; i < NT; i++) { pthread_join(th[i], 0); v += j[i].val; for (int k = 0; k < NS; k++) rdv[k] += mix * j[i].rd[k], rav[k] += mix * j[i].ra[k]; } return v / (b - a); }
static void train(const char *out, int iters, const char *init, double mix, int nf, char **fs) {
  static Tab s, avg; static double q[4][NS], w[2][NS], rdv[NS], rav[NS], tot; static uint8_t *F[8]; size_t n; for (int i = 0; i < nf; i++) F[i] = rd(fs[i], &n);
  for (int b = 0; b < NBG; b++) for (int a = 0; a < NP; a++) for (int r = 0; r < NR; r++) for (int o = 0; o < 2; o++) { const float l = (float)a / ST - 4 + (float)r / ST - 2.25f; const int k = o * NB + (b * NP + a) * NR + r; s.d[k] = l > .9 ? .9 : .1; s.a[k] = l < 1.2 ? .9 : .1; }
  if (init && strcmp(init, "-")) { void *p = rd(init, &n); memcpy(&s, p, sizeof s); }
  for (int it = 1; it <= iters; it++) { memset(rdv, 0, sizeof rdv); memset(rav, 0, sizeof rav); const double eps = fmax(.003, .02 * (1 - 3.0 * it / iters)); double v = pass(&s, eps, 0, 0, it & 3, 1, rdv, rav), vf = 0;
    if (nf) { const int f = it % nf; vf = pass(&s, eps, F[f], 0, (it >> 2) & 3, mix, rdv, rav) + pass(&s, eps, F[f], 1, (it >> 2) & 3, mix, rdv, rav); }
    const double wt = it > iters / 2 ? it : 0, disc = 1 - 1.5 / (it + 1); tot += wt;
    for (int k = 0; k < NS; k++) for (int z = 0; z < 2; z++) { float *pp = z ? s.a + k : s.d + k; w[z][k] += wt * *pp; const double r = z ? rav[k] : rdv[k], p = *pp; double *a = q[2 * z] + k, *b = q[2 * z + 1] + k; *a = fmax(0, *a * disc + r * (1 - p)); *b = fmax(0, *b * disc - r * p); if (*a + *b > 0) *pp = *a / (*a + *b); }
    if (it % (iters / 4) == 0) { printf("%s it %d value %+.4f v fixed %+.4f\n", out, it, v, vf / 2); fflush(stdout); } }
  for (int k = 0; k < NS; k++) avg.d[k] = w[0][k] / tot, avg.a[k] = w[1][k] / tot; FILE *f = fopen(out, "wb"); fwrite(&avg, sizeof avg, 1, f); fclose(f); }
// ---- per-turn policy files: 4 bytes a turn: double centred, double own cube, accept centred, accept redouble
static void dump(const char *in, const char *out) { size_t n; Tab *s = rd(in, &n); uint8_t *Q = malloc(4 * S[ng]); for (int64_t i = 0; i < S[ng]; i++) { Nd a, b; if (!T[i].bag) { Q[4 * i] = Q[4 * i + 1] = T[i].x > 64000 ? 255 : 0; Q[4 * i + 2] = Q[4 * i + 3] = T[i].y > 64000 ? 0 : 255; continue; }
    node(T + i, T[i].x, &a); node(T + i, T[i].y, &b); for (int o = 0; o < 2; o++) Q[4 * i + o] = lrintf(255 * ev(s->d + o * NB, &a)), Q[4 * i + 2 + o] = lrintf(255 * ev(s->a + o * NB, &b)); } FILE *f = fopen(out, "wb"); fwrite(Q, 4, S[ng], f); fclose(f); }
int main(int c, char **v) { load(v[1]); if (!strcmp(v[2], "train")) train(v[3], atoi(v[4]), c > 5 ? v[5] : 0, c > 6 ? atof(v[6]) : 0, c > 7 ? c - 7 : 0, v + 7); else if (!strcmp(v[2], "dump")) dump(v[3], v[4]); return 0; }
