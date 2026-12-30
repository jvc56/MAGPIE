// Cube strategies over recorded games. See prep.py for the data.
// Values are in units of the cube's current value, so the 64 limit is ignored
// in training and applied in play().
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { NPH = 10, NPUB = 15, NPRI = 24, NT = 6, LV = 7, NB = 2 * NPH * NPUB * NPRI, NS = 3 * NB };
static const float EPUB[NPUB + 1] = {0,.1,.2,.3,.4,.5,.55,.6,.65,.7,.75,.8,.85,.9,.95,1.01};
static const float EPRI[NPRI + 1] = {0,.05,.1,.2,.3,.4,.45,.5,.54,.58,.62,.65,.68,.7,.72,.74,.76,.78,.8,.82,.85,.9,.95,.98,1.01};
typedef struct __attribute__((packed)) { uint16_t p, x, y; uint8_t bag, m, fx, fy, qx, qy; } Turn;
typedef struct { int32_t n, s; } GameR;
typedef struct { int32_t mode, feed, mod, pad; float d[NS], a[NS]; } Strat; // mode 1: private only; feed 1: score and tiles only, 2: common p (training)
static uint8_t *PV; static Turn *T; static GameR *G; static int64_t *S; static int ng;
static uint8_t bpub[65536], bpri[65536], bph[256];
static void *rd(const char *fn, size_t *n) { FILE *f = fopen(fn, "rb"); if (!f) { perror(fn); exit(1);} fseek(f, 0, 2); *n = ftell(f); rewind(f); void *p = malloc(*n); if (fread(p, 1, *n, f) != *n) exit(1); fclose(f); return p; }
static void load(const char *pre) {
  char fn[300]; size_t n; snprintf(fn, 300, "%s.turns", pre); T = rd(fn, &n); snprintf(fn, 300, "%s.games", pre); G = rd(fn, &n); ng = n / sizeof(GameR);
  S = malloc(8 * (ng + 1)); S[0] = 0; for (int i = 0; i < ng; i++) S[i + 1] = S[i] + G[i].n;
  // What the other player's score and tiles said a turn ago, when they could have doubled: 0 behind or even, 1 ahead, 2 clearly ahead
  PV = calloc(S[ng], 1); for (int g = 0; g < ng; g++) for (int64_t i = S[g] + 1; i < S[g + 1]; i++) PV[i] = T[i - 1].p > .68 * 65535 ? 2 : T[i - 1].p > .56 * 65535 ? 1 : 0;
  for (int i = 0; i < 65536; i++) { float v = i / 65535.f; int b = 0; while (v >= EPUB[b + 1]) b++; bpub[i] = b; b = 0; while (v >= EPRI[b + 1]) b++; bpri[i] = b; }
  for (int b = 0; b < 256; b++) bph[b] = b == 0 ? 0 : b <= 7 ? 1 : b <= 14 ? 2 : b <= 24 ? 3 : b <= 34 ? 4 : b <= 44 ? 5 : b <= 54 ? 6 : b <= 64 ? 7 : b <= 74 ? 8 : 9;
}
static inline int idx(const Strat *s, const Turn *t, int own, int acc) {
  const uint16_t v = s->feed ? t->p : acc ? t->y : t->x;
  const int base = ((own * NPH + bph[t->bag]) * NPUB + (s->mode == 1 ? 0 : bpub[t->p])) * NPRI + bpri[v];
  if (s->mode != 2) return base; const int64_t k = t - T; return base + NB * (acc ? (k > 0 && t->bag < 80 ? PV[k - 1] : 0) : PV[k]);
}
// The doubling chance after a player's special habit (mod):
// 1 bluff: also doubles with the weakest quarter of racks when the score makes it look plausible
// 2 trap: never doubles with a blank or the strongest quarter of racks before the bag is nearly empty
// 3 slow-play blanks only   4 bluff, any rack in the weakest quarter, half the time
static inline float dq(const Strat *s, const Turn *t, float q) {
  if (!s->mod || !t->bag) return q; const int plaus = t->p > 36044 && t->p < 52428; // 55-80%
  if (s->mod == 1 && plaus && t->qx < 64) return 1; if (s->mod == 4 && plaus && t->qx < 64) return q > .5f ? q : .5f;
  if (s->mod == 2 && t->bag > 7 && ((t->fx >> 3 & 3) || t->qx >= 192)) return 0; if (s->mod == 3 && t->bag > 7 && (t->fx >> 3 & 3)) return 0; return q; }
static void rload(Strat *s, const char *fn) { FILE *f = fopen(fn, "rb"); if (!f || fread(s, sizeof *s, 1, f) != 1) { perror(fn); exit(1);} fclose(f); }
static void rsave(const Strat *s, const char *fn) { FILE *f = fopen(fn, "wb"); fwrite(s, sizeof *s, 1, f); fclose(f); }
// ---- training
typedef struct { const Strat *st[2]; int learn; double eps; int lo, hi; double *rd, *ra, val; } Job; // learn: bit per seat
static void *twork(void *arg) {
  Job *j = arg; memset(j->rd, 0, 8 * NS); memset(j->ra, 0, 8 * NS); j->val = 0;
  for (int g = j->lo; g < j->hi; g++) {
    const int n = G[g].n; const Turn *t = T + S[g]; float d[80][2], a[80][2]; double W[81][3], R[81][3]; int id[80][2], ia[80][2];
    memset(R, 0, sizeof R); R[0][0] = 1; // holders: 0 middle, 1 seat0, 2 seat1
    for (int i = 0; i < n; i++) { const int m = t[i].m;
      for (int o = 0; o < 2; o++) { id[i][o] = idx(j->st[m], t + i, o, 0); ia[i][o] = idx(j->st[1 - m], t + i, o, 1);
        float q = dq(j->st[m], t + i, j->st[m]->d[id[i][o]]), w = j->st[1 - m]->a[ia[i][o]];
        if (t[i].bag) { const float e = j->eps; if (j->learn >> m & 1) q = e + (1 - 2 * e) * q; if (j->learn >> (1 - m) & 1) w = e + (1 - 2 * e) * w; }
        d[i][o] = q; a[i][o] = w; 
        const int h = o ? 1 + m : 0, opp = 2 - m; // the other seat's holder index
        const double r = R[i][h]; R[i + 1][h] += r * (1 - q); R[i + 1][opp] += r * q * w * 2; }
      R[i + 1][2 - m] += R[i][2 - m]; }
    const double fin = G[g].s; W[n][0] = W[n][1] = W[n][2] = fin;
    for (int i = n - 1; i >= 0; i--) { const int m = t[i].m; const double sm = m ? -1 : 1; const int opp = 2 - m; W[i][opp] = W[i + 1][opp];
      for (int o = 0; o < 2; o++) { const int h = o ? 1 + m : 0; const double va = 2 * W[i + 1][opp], vn = W[i + 1][h], vd = a[i][o] * va + (1 - a[i][o]) * sm;
        if (t[i].bag) { if (j->learn >> m & 1) j->rd[id[i][o]] += R[i][h] * sm * (vd - vn);
          if (j->learn >> (1 - m) & 1) j->ra[ia[i][o]] += R[i][h] * d[i][o] * -sm * (va - sm); }
        W[i][h] = d[i][o] * vd + (1 - d[i][o]) * vn; } }
    j->val += W[0][0];
  }
  return NULL;
}
static void endrule(Strat *s, int never) { // bag empty: the result is known
  for (int z = 0; z < 3; z++) for (int o = 0; o < 2; o++) for (int u = 0; u < NPUB; u++) for (int v = 0; v < NPRI; v++) { int k = z * NB + ((o * NPH + 0) * NPUB + u) * NPRI + v; s->d[k] = !never && v == NPRI - 1; s->a[k] = v != NPRI - 1; } }
static double pass(const Strat *s0, const Strat *s1, int learn, double eps, double *rdv, double *rav) {
  Job j[NT]; pthread_t th[NT]; double v = 0; static double buf[NT][2][NS];
  for (int i = 0; i < NT; i++) { j[i] = (Job){{s0, s1}, learn, eps, (int)((int64_t)ng * i / NT), (int)((int64_t)ng * (i + 1) / NT), buf[i][0], buf[i][1], 0}; pthread_create(th + i, 0, twork, j + i); }
  for (int i = 0; i < NT; i++) { pthread_join(th[i], 0); v += j[i].val; for (int k = 0; k < NS; k++) { rdv[k] += j[i].rd[k]; rav[k] += j[i].ra[k]; } }
  return v / ng;
}
static void train(const char *out, int iters, int mode, int feed, const char *opp, const char *init) {
  static Strat s, avg, o; static double qd[NS], qa[NS], rdv[NS], rav[NS], wd[NS], wa[NS], tot; s.mode = avg.mode = mode; s.feed = avg.feed = feed;
  for (int k = 0; k < NS; k++) { int v = k % NPRI; s.d[k] = EPRI[v] >= .7f ? .9 : .1; s.a[k] = EPRI[v] < .76f ? .9 : .1; } endrule(&s, 0);
  if (init) { rload(&s, init); } if (opp) rload(&o, opp);
  for (int it = 1; it <= iters; it++) {
    memset(rdv, 0, sizeof rdv); memset(rav, 0, sizeof rav); double v; const double eps = fmax(.0002, .01 * (1 - 2.0 * it / iters));
    if (opp) v = (pass(&s, &o, 1, eps, rdv, rav) - pass(&o, &s, 2, eps, rdv, rav)) / 2; else v = pass(&s, &s, 3, eps, rdv, rav);
    const double w = it > iters / 2 ? (double)it : 0; tot += w;
    for (int k = 0; k < NS; k++) { if ((k / (NPUB * NPRI)) % NPH == 0) continue;
      wd[k] += w * s.d[k]; wa[k] += w * s.a[k];
      // regret matching+, two actions: q[2] holds each action's clipped regret
      static double q2d[NS], q2a[NS]; double p = s.d[k], r = rdv[k]; qd[k] = fmax(0, qd[k] + r * (1 - p)); q2d[k] = fmax(0, q2d[k] - r * p); double z = qd[k] + q2d[k]; if (z > 0) s.d[k] = qd[k] / z;
      p = s.a[k]; r = rav[k]; qa[k] = fmax(0, qa[k] + r * (1 - p)); q2a[k] = fmax(0, q2a[k] - r * p); z = qa[k] + q2a[k]; if (z > 0) s.a[k] = qa[k] / z; }
    if (it % (iters / 8 ? iters / 8 : 1) == 0) { printf("%s it %d value %+.4f\n", out, it, v); fflush(stdout); }
  }
  for (int k = 0; k < NS; k++) { avg.d[k] = tot ? wd[k] / tot : s.d[k]; avg.a[k] = tot ? wa[k] / tot : s.a[k]; } endrule(&avg, 0); rsave(&avg, out);
}
// ---- play: exact expectations with the limit of 64
typedef struct { double off[NPH], acc[NPH], opp_turn[NPH], stake[LV], stakedec[LV], cash[LV], first, firstacc, re, reacc, pri[NPRI], priacc[NPRI], turn[80], any, sum, sum2, bluff, mixed, off1, lvhit[LV], pub[NPUB], pubacc[NPUB]; } St;
typedef struct { const Strat *a, *b; int lo, hi; St s; } PJ;
static double playg(int g, const Strat *s0, const Strat *s1, St *st, double w) {
  const Strat *st2[2] = {s0, s1}; const int n = G[g].n; const Turn *t = T + S[g]; double P[3][LV] = {{0}}, val = 0; P[0][0] = 1; double none = 1;
  for (int i = 0; i < n; i++) { const int m = t[i].m, ph = bph[t[i].bag], opp = 2 - m; const double sm = m ? -1 : 1; double add[LV] = {0};
    for (int o = 0; o < 2; o++) { const int h = o ? 1 + m : 0; const float q = dq(st2[m], t + i, st2[m]->d[idx(st2[m], t + i, o, 0)]), ac = st2[1 - m]->a[idx(st2[1 - m], t + i, o, 1)];
      for (int l = 0; l < LV; l++) { const double r = P[h][l]; if (r == 0) continue; if (st) st->opp_turn[ph] += w * r; if (l == LV - 1) continue; const double f = r * q; if (f == 0) continue;
        P[h][l] -= f; add[l + 1] += f * ac; const double dec = f * (1 - ac); val += dec * sm * (1 << l);
        if (st) { const double wf = w * f, wa = wf * ac;
          st->off[ph] += wf; st->acc[ph] += wa; if (ph) { st->stakedec[l] += w * dec; st->off1 += wf; if (o) st->re += wf, st->reacc += wa; else st->first += wf, st->firstacc += wa, st->turn[i] += wf;
            st->pri[bpri[t[i].x]] += wf; st->priacc[bpri[t[i].x]] += wa; st->pub[bpub[t[i].p]] += wf; st->pubacc[bpub[t[i].p]] += wa; if (t[i].x < 32768) st->bluff += wf; if (q > .1 && q < .9) st->mixed += wf; } else st->cash[l] += w * dec; } } }
    for (int l = 1; l < LV; l++) P[opp][l] += add[l]; }
  (void)none; for (int h = 0; h < 3; h++) for (int l = 0; l < LV; l++) { val += P[h][l] * G[g].s * (1 << l); if (st) st->stake[l] += w * P[h][l]; }
  return val;
}
static void *pwork(void *arg) { PJ *j = arg; for (int g = j->lo; g < j->hi; g++) { double v = .5 * (playg(g, j->a, j->b, &j->s, .5) - playg(g, j->b, j->a, &j->s, .5)); j->s.sum += v; j->s.sum2 += v * v; } return NULL; }
static St play(const Strat *a, const Strat *b) {
  static PJ j[NT]; pthread_t th[NT]; St r = {0}; for (int i = 0; i < NT; i++) { memset(j + i, 0, sizeof *j); j[i].a = a; j[i].b = b; j[i].lo = (int64_t)ng * i / NT; j[i].hi = (int64_t)ng * (i + 1) / NT; pthread_create(th + i, 0, pwork, j + i); }
  for (int i = 0; i < NT; i++) { pthread_join(th[i], 0); double *x = (double *)&r, *y = (double *)&j[i].s; for (size_t k = 0; k < sizeof(St) / 8; k++) x[k] += y[k]; } return r; }
static void pr(const char *n, const double *v, int k, double z) { printf("  %-10s", n); for (int i = 0; i < k; i++) printf(" %.4f", v[i] / z); printf("\n"); }
// Backward values W[i][holder] for seat 0, in units of the cube.
static void vals(int g, const Strat *s0, const Strat *s1, double W[81][3], double Q[80][2][3]) { // Q: hold, accepted, declined-mix (double) for the mover, + accept prob
  const Strat *st[2] = {s0, s1}; const int n = G[g].n; const Turn *t = T + S[g]; W[n][0] = W[n][1] = W[n][2] = G[g].s;
  for (int i = n - 1; i >= 0; i--) { const int m = t[i].m, opp = 2 - m; const double sm = m ? -1 : 1; W[i][opp] = W[i + 1][opp];
    for (int o = 0; o < 2; o++) { const int h = o ? 1 + m : 0; const double q = dq(st[m], t + i, st[m]->d[idx(st[m], t + i, o, 0)]), a = st[1 - m]->a[idx(st[1 - m], t + i, o, 1)];
      const double vn = W[i + 1][h], va = 2 * W[i + 1][opp], vd = a * va + (1 - a) * sm; Q[i][o][0] = sm * vn; Q[i][o][1] = sm * vd; Q[i][o][2] = a; W[i][h] = q * vd + (1 - q) * vn; } } }
static void cubeval(const Strat *s) { // mover's value at the start of a turn, by where the cube is
  static double A[4][NPUB][5]; double W[81][3], Q[80][2][3], w0[3] = {0};
  for (int g = 0; g < ng; g++) { vals(g, s, s, W, Q); for (int k = 0; k < 3; k++) w0[k] += W[0][k]; const Turn *t = T + S[g];
    for (int i = 0; i < G[g].n; i++) { if (!t[i].bag) continue; const int m = t[i].m, ph = t[i].bag >= 55 ? 0 : t[i].bag >= 25 ? 1 : t[i].bag >= 8 ? 2 : 3; const double sm = m ? -1 : 1; double *a = A[ph][bpub[t[i].p]];
      a[0]++; a[1] += sm * W[i][1 + m]; a[2] += sm * W[i][0]; a[3] += sm * W[i][2 - m]; a[4] += sm * G[g].s; } }
  printf("whole game, first player: owns %.4f middle %.4f opponent owns %.4f\n", w0[1] / ng, w0[0] / ng, w0[2] / ng);
  const char *nm[4] = {"bag 55+", "bag 25-54", "bag 8-24", "bag 1-7"}; for (int p = 0; p < 4; p++) for (int b = 0; b < NPUB; b++) { double *a = A[p][b]; if (a[0] > 2000) printf("%-9s chance %.2f-%.2f n %8.0f own %+.3f middle %+.3f opp %+.3f nocube %+.3f\n", nm[p], EPUB[b], EPUB[b + 1], a[0], a[1] / a[0], a[2] / a[0], a[3] / a[0], a[4] / a[0]); } }
// The value of doubling against holding on, centred cube, by what the doubler really has; a then plays on against b.
static void deviate(const Strat *a, const Strat *b) {
  static double A[5][5][12]; double W[81][3], Q[80][2][3]; const char *pn[5] = {"<45%", "45-55%", "55-65%", "65-75%", "75-85%"}, *hn[5] = {"worst 5%", "rest of weakest half", "stronger half no blank", "blank, no bingo", "bingo to play"};
  for (int g = 0; g < ng; g++) for (int seat = 0; seat < 2; seat++) { vals(g, seat ? b : a, seat ? a : b, W, Q); const Turn *t = T + S[g]; const Strat *st[2] = {seat ? b : a, seat ? a : b}; double r = 1;
    for (int i = 0; i < G[g].n && r > 1e-6; i++) { if (!t[i].bag) break; const int m = t[i].m; const double p = t[i].p / 65535.;
      const double q = dq(st[m], t + i, st[m]->d[idx(st[m], t + i, 0, 0)]);
      if (m == seat && p < .85) { const int c = p < .45 ? 0 : p < .55 ? 1 : p < .65 ? 2 : p < .75 ? 3 : 4; const int h = t[i].fx & 32 ? 4 : t[i].fx >> 3 & 3 ? 3 : t[i].qx < 13 ? 0 : t[i].qx >= 128 ? 2 : 1; double *x = A[c][h];
        double nq = 0, na = 0; if (i + 1 < G[g].n && t[i + 1].bag) { nq = dq(st[1 - m], t + i + 1, st[1 - m]->d[idx(st[1 - m], t + i + 1, 0, 0)]); na = Q[i + 1][0][1]; }
        const double df = Q[i][0][1] - Q[i][0][0]; x[0] += r; x[1] += r * Q[i][0][0]; x[2] += r * Q[i][0][1]; x[3] += r * Q[i][0][2]; x[4] += r * nq; x[5] += r * nq * -na; x[6] += r * q; x[7] += r * t[i].x / 65535.; x[8] += r * df * df; x[9] += r * r; }
      r *= 1 - q; } }
  printf("%-8s %-18s %9s %6s %7s %7s %8s %6s | %6s %8s %7s | %6s\n", "score%", "rack", "n", "real%", "hold", "double", "gain", "se", "accept", "oppdbl", "val", "does");
  for (int c = 0; c < 5; c++) for (int h = 0; h < 5; h++) { double *x = A[c][h], z = x[0]; if (z < 500) continue; double d = (x[2] - x[1]) / z; printf("%-8s %-18s %9.0f %6.3f %+7.3f %+7.3f %+8.3f %6.3f | %6.3f %8.3f %+7.3f | %6.3f\n", pn[c], hn[h], z, x[7] / z, x[1] / z, x[2] / z, d, sqrt((x[8] / z - d * d) * x[9]) / z, x[3] / z, x[4] / z, x[5] / x[4], x[6] / z); } }
// Plays games with sampled decisions: "game seat-of-A points-for-seat0 stake n (turn accepted)*"
static void sample(const Strat *a, const Strat *b, int cnt, int step) { uint64_t z = 88172645463325252ull;
  for (int k = 0; k < cnt; k++) { const int g = k * step; const int sw = k & 1; const Strat *st[2] = {sw ? b : a, sw ? a : b}; const Turn *t = T + S[g]; int h = 0, l = 0, res = G[g].s, no = 0, dt[80], da[80];
    for (int i = 0; i < G[g].n; i++) { const int m = t[i].m; if (h == 2 - m || l == 6) continue; const int o = h != 0;
#define U ((z ^= z << 13, z ^= z >> 7, z ^= z << 17), (z >> 11) * 0x1p-53)
      if (U >= dq(st[m], t + i, st[m]->d[idx(st[m], t + i, o, 0)])) continue; dt[no] = i; da[no] = U < st[1 - m]->a[idx(st[1 - m], t + i, o, 1)]; no++;
      if (!da[no - 1]) { res = m ? -1 : 1; break; } l++; h = 2 - m; }
    printf("%d %d %d %d %d", 1000000 + 3 * g, sw, res * (1 << l), 1 << l, no); for (int i = 0; i < no; i++) printf(" %d %d", dt[i], da[i]); printf("\n"); } }
int main(int c, char **v) { if (!strcmp(v[2], "dumpst")) { load(v[1]); static Strat s; rload(&s, v[3]); FILE *f = fopen(v[4], "wb"); for (int64_t i = 0; i < S[ng]; i++) { uint8_t q[4]; const Turn *t = T + i; for (int o = 0; o < 2; o++) q[o] = lrintf(255 * dq(&s, t, s.d[idx(&s, t, o, 0)])), q[2 + o] = lrintf(255 * s.a[idx(&s, t, o, 1)]); fwrite(q, 4, 1, f); } fclose(f); return 0; }
  if (!strcmp(v[2], "modq")) { load(v[1]); size_t n; uint8_t *q = rd(v[3], &n); static Strat s; s.mod = atoi(v[4]); for (int64_t i = 0; i < S[ng]; i++) for (int o = 0; o < 2; o++) q[4 * i + o] = lrintf(255 * dq(&s, T + i, q[4 * i + o] / 255.f)); FILE *f = fopen(v[5], "wb"); fwrite(q, 1, n, f); fclose(f); return 0; }
  if (c < 3) return 1; load(v[1]); const char *cmd = v[2];
  if (!strcmp(cmd, "train")) train(v[3], atoi(v[4]), atoi(v[5]), atoi(v[6]), c > 7 && strcmp(v[7], "-") ? v[7] : NULL, c > 8 ? v[8] : NULL);
  else if (!strcmp(cmd, "matrix")) { int n = c - 3; Strat *s = malloc(sizeof(Strat) * n); for (int i = 0; i < n; i++) rload(s + i, v[3 + i]);
    for (int i = 0; i < n; i++) { for (int k = i + 1; k < n; k++) { St r = play(s + i, s + k); double m = r.sum / ng; printf("%s %s %+.4f %.4f\n", v[3 + i], v[3 + k], m, sqrt((r.sum2 / ng - m * m) / ng)); } } }
  else if (!strcmp(cmd, "stats")) { static Strat a, b; rload(&a, v[3]); rload(&b, v[4]); St r = play(&a, &b); double z = ng, m = r.sum / ng;
    printf("%s v %s: %+.4f (%.4f)\n", v[3], v[4], m, sqrt((r.sum2 / ng - m * m) / ng));
    double o = r.off1, ac = 0; for (int i = 1; i < NPH; i++) ac += r.acc[i];
    printf("  offers/game %.4f accepted %.4f | first %.4f acc %.4f | re %.4f acc %.4f | private<50%% share %.4f | mixed share %.4f\n", o / z, ac / o, r.first / z, r.firstacc / r.first, r.re / z, r.reacc / r.re, r.bluff / o, r.mixed / o);
    pr("offers/ph", r.off, NPH, z); double q[NPRI]; for (int i = 0; i < NPH; i++) q[i] = r.acc[i] / r.off[i]; pr("acc/ph", q, NPH, 1); for (int i = 0; i < NPH; i++) q[i] = r.off[i] / r.opp_turn[i]; pr("rate/ph", q, NPH, 1);
    double f[LV]; for (int i = 0; i < LV; i++) f[i] = r.stake[i] + r.stakedec[i] + r.cash[i]; pr("stake", f, LV, z); pr(" played", r.stake, LV, z); pr(" declined", r.stakedec, LV, z); pr(" cash", r.cash, LV, z);
    pr("off/priv", r.pri, NPRI, o); for (int i = 0; i < NPRI; i++) q[i] = r.priacc[i] / r.pri[i]; pr("acc/priv", q, NPRI, 1); pr("off/pub", r.pub, NPUB, o); for (int i = 0; i < NPUB; i++) q[i] = r.pubacc[i] / r.pub[i]; pr("acc/pub", q, NPUB, 1); pr("1st/turn", r.turn, 32, r.first); }
  else if (!strcmp(cmd, "sample")) { static Strat a, b; rload(&a, v[3]); rload(&b, v[4]); sample(&a, &b, atoi(v[5]), atoi(v[6])); }
  else if (!strcmp(cmd, "cubeval")) { static Strat s; rload(&s, v[3]); cubeval(&s); }
  else if (!strcmp(cmd, "deviate")) { static Strat a, b; rload(&a, v[3]); rload(&b, v[4]); deviate(&a, &b); }
  else if (!strcmp(cmd, "mod")) { static Strat s; rload(&s, v[3]); if (atoi(v[4]) >= 0) s.mod = atoi(v[4]); if (c > 6) s.feed = atoi(v[6]); if (atoi(v[4]) == -1) for (int k = 0; k < NS; k++) s.d[k] = s.d[k] >= .5f, s.a[k] = s.a[k] >= .5f; rsave(&s, v[5]); }
  return 0;
}
