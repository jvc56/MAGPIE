// Match play to +-n. State: a = points player A needs, b = points B needs, a + b = 2n. A is either seat.
// match N GAMES TRAIN STRATEGY.tab ITERS OUTER: prints the model's chance of winning the match at each score (model
// equities), and then, per score, the chance with the strategies trained for that score (T), and what playing for points
// (money) and the method of src/ent/cube_match_strategy.c (map) lose against them. With ITERS 0, only the model's.
// With CRAWFORD=1 in the environment, the later lines are for a match whose Crawford game is still to come: the first
// game in which a player needs 1 point, which has no doubling. They leave out needing 1.
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ST 4
enum { NBG = 13, NP = 8 * ST + 1, NR = 9 * ST / 2 + 1, NB = NBG * NP * NR, NT = 7, NL = 7 };
static const float BGN[NBG] = {1, 3, 5, 7, 10, 14, 20, 28, 38, 50, 62, 74, 87};
typedef struct __attribute__((packed)) { uint16_t p, x, y; uint8_t bag, m, fx, fy, qx, qy; } Turn;
typedef struct { int32_t n, s; } GameR;
static Turn *T; static GameR *G; static int64_t *S; static int ng; static float LO[65536]; static uint8_t bgi[256]; static float bgf[256];
static float MT[4][NB]; // money tables: double centred, double owned, accept first, accept redouble
static void *rd(const char *fn, size_t *n, size_t max) { FILE *f = fopen(fn, "rb"); if (!f) { perror(fn); exit(1); } fseek(f, 0, 2); *n = ftell(f); if (max && *n > max) *n = max; rewind(f); void *p = malloc(*n); if (fread(p, 1, *n, f) != *n) exit(1); fclose(f); return p; }
static void load(const char *pre, int max) { char fn[300]; size_t n; snprintf(fn, 300, "%s.games", pre); G = rd(fn, &n, 8 * (size_t)max); ng = n / 8; S = malloc(8 * (ng + 1)); S[0] = 0; for (int i = 0; i < ng; i++) S[i + 1] = S[i] + G[i].n;
  snprintf(fn, 300, "%s.turns", pre); T = rd(fn, &n, sizeof(Turn) * S[ng]);
  for (int i = 0; i < 65536; i++) { double v = fmin(fmax(i / 65535., .0005), .9995); LO[i] = log(v / (1 - v)); }
  for (int b = 0; b < 256; b++) { float v = b < 1 ? 1 : b > 87 ? 87 : b; int k = 0; while (k < NBG - 2 && v >= BGN[k + 1]) k++; bgi[b] = k; bgf[b] = (v - BGN[k]) / (BGN[k + 1] - BGN[k]); } }
typedef struct { int i[8]; float w[8]; } Nd;
static inline void node(int bag, float lp, float lv, Nd *o) { float a = (lp + 4) * ST, r = (lv - lp + 2.25f) * ST; a = a < 0 ? 0 : a > NP - 1.001f ? NP - 1.001f : a; r = r < 0 ? 0 : r > NR - 1.001f ? NR - 1.001f : r;
  const int ai = a, ri = r, b = bgi[bag]; const float af = a - ai, rf = r - ri, bf = bgf[bag]; int k = 0;
  for (int x = 0; x < 2; x++) for (int y = 0; y < 2; y++) for (int z = 0; z < 2; z++, k++) { o->i[k] = ((b + x) * NP + ai + y) * NR + ri + z; o->w[k] = (x ? bf : 1 - bf) * (y ? af : 1 - af) * (z ? rf : 1 - rf); } }
static inline float ev(const float *t, const Nd *n) { float s = 0; for (int k = 0; k < 8; k++) s += n->w[k] * t[n->i[k]]; return s; }
// ---- match equities: E[a] = chance that the player who needs a wins; the other needs 2n - a
static int N2; static double E[512]; // 0..N2
static double eq(int need) { return need <= 0 ? 1 : need >= N2 ? 0 : E[need]; }
// one seat's policy at one score. kind 0: money. 1: window map. 2: tables
typedef struct { int kind, a; float (*d)[NB], (*c)[NB]; double ld[NL], lc[NL], lt[NL], lu[NL]; int nodbl[NL], all[NL]; void *w; } Pol; // ld, lc: window when this player doubles at level L. lu, lt: when the other does
static double SLOPE = 2; static double lg(double p) { p = fmin(fmax(p, 1e-4), 1 - 1e-4); return log(p / (1 - p)); }

// ---- model: the lead is a random walk of unit steps, nothing hidden, K turns left. Gives the doubling and cash points by turns left.
enum { K = 22, NZ = 121, NW = 17 }; static double TPT = 4.5, DZ = .25; static int MONEY = 0;
static double phi(double z) { return .5 * erfc(-z / M_SQRT2); }
typedef struct { float ld[K + 1][NL], lc[K + 1][NL]; double e; double out[2][NL + 1]; } Win; // for the player who doubles
static double util(int a, double pts) { return MONEY ? .5 + pts / 1024 : eq(a - (int)pts); }
// windows for A (needs a) in w[0] and B in w[1]; *e is A's equity at the start, over who goes first
static void model(int a, Win w[2]) { const int nl = MONEY ? NL - 1 : NL - 1; static _Thread_local double V[2][NL + 1][2][NZ], U[2][NL + 1][2][NZ]; double wt[NW], tw = 0; for (int i = 0; i < NW; i++) wt[i] = exp(-.5 * pow((i - NW / 2) * .5, 2)), tw += wt[i]; for (int i = 0; i < NW; i++) wt[i] /= tw;
  for (int m = 0; m < 2; m++) for (int L = 0; L <= nl; L++) for (int h = 0; h < 2; h++) for (int z = 0; z < NZ; z++) V[m][L][h][z] = z > NZ / 2 ? util(a, 1 << L) : z < NZ / 2 ? util(a, -(1 << L)) : .5 * (util(a, 1 << L) + util(a, -(1 << L)));
  for (int k = 1; k <= K; k++) { for (int m = 0; m < 2; m++) { // m moves with k turns left; then 1 - m
      static _Thread_local double C[NL + 1][2][NZ]; for (int L = 0; L <= nl; L++) for (int h = 0; h < 2; h++) for (int z = 0; z < NZ; z++) { double v = 0; for (int i = 0; i < NW; i++) { int y = z + (i - NW / 2) * 2; y = y < 0 ? 0 : y >= NZ ? NZ - 1 : y; v += wt[i] * V[1 - m][L][h][y]; } C[L][h][z] = v; }
      for (int L = nl; L >= 0; L--) for (int h = 0; h < 2; h++) { if (L == nl || (L && h != m)) { memcpy(U[m][L][h], C[L][h], sizeof C[L][h]); continue; }
        const double sg = m ? -1 : 1, dr = util(a, m ? -(1 << L) : 1 << L); double pd = -1, pc = 2, last = 0, lastc = 0; 
        for (int y = 0; y < NZ; y++) { const int z = m ? NZ - 1 - y : y; const double ac = U[m][L + 1][1 - m][z], vd = sg * ac < sg * dr ? ac : dr, vn = C[L][h][z], f = sg * (vd - vn), g = sg * (ac - dr); U[m][L][h][z] = f > 0 ? vd : vn;
          const double p = phi((y - NZ / 2) * DZ / sqrt(k)), pp = phi((y - 1 - NZ / 2) * DZ / sqrt(k)); if (pd < 0 && f > 1e-7) pd = y && last < 0 ? pp + (p - pp) * (last / (last - f)) : p; if (pc > 1 && g > 1e-9) pc = y && lastc < 0 ? pp + (p - pp) * (lastc / (lastc - g)) : p; last = f; lastc = g; }
        if (L == 0 || h == m) { const double sl = util(a, m ? 1 << L : -(1 << L)) - util(a, m ? 2 << L : -(2 << L)), sw = util(a, m ? -(2 << L) : 2 << L) - dr; w[m].ld[k][L] = sg * sw < 1e-9 ? 99 : sg * sl < 1e-9 ? -99 : pd < 0 || pd > .97 ? 99 : pd < .02 ? -99 : lg(pd); w[m].lc[k][L] = pc > 1 ? 9 : lg(pc); } } }
    memcpy(V, U, sizeof V); }
  w[0].e = .5 * (V[0][0][0][NZ / 2] + V[1][0][0][NZ / 2]); }
static Win MW[2];
static void mkpol(Pol *P, int kind, int a) { P->kind = kind; P->a = a; if (kind == 1) { Win *w = malloc(2 * sizeof(Win)); model(a, w); P->w = w; for (int L = 0; L < NL; L++) P->nodbl[L] = w[0].ld[12][L] > 50, P->all[L] = w[0].ld[12][L] < -50, P->lc[L] = w[0].lc[12][L], P->lt[L] = w[1].lc[12][L]; } }
static inline int kof(int bag) { int k = lrintf((bag + 10) / TPT); return k < 1 ? 1 : k > K ? K : k; }
static double MINW = .3; static inline float mapl(float l, const Win *w, int k, int L) { const double c0 = MW[0].lc[k][L > 0], d0 = MW[0].ld[k][L > 0], c = w->lc[k][L]; double d = w->ld[k][L]; if (d > c - MINW) d = c - MINW; double sl = (c0 - d0) / (c - d); if (sl > SLOPE) sl = SLOPE; if (sl < 1 / SLOPE) sl = 1 / SLOPE; return l > c ? l - c + c0 : c0 + (l - c) * sl; }
static inline void dbl(const Pol *P, const Turn *t, int nl, float *q, Nd *nd) { const float lp = LO[t->p], lx = LO[t->x]; if (P->kind != 1) node(t->bag, lp, lx, nd);
  for (int L = 0; L < nl; L++) { if (P->kind == 2) q[L] = ev(P->d[L], nd); else if (P->kind == 0) q[L] = ev(MT[L > 0], nd); else { const Win *pw = P->w; const int k = kof(t->bag); if (pw->ld[k][L] > 50) q[L] = 0; else if (pw->ld[k][L] < -50) q[L] = 1; else { Nd o; const float z = mapl(lp, pw, k, L); node(t->bag, z, z + lx - lp, &o); q[L] = ev(MT[L > 0], &o); } } } }
static inline void acc(const Pol *P, const Turn *t, int nl, float *w, Nd *na) { const float lp = LO[t->p], ly = LO[t->y]; if (P->kind != 1) node(t->bag, lp, ly, na);
  for (int L = 0; L < nl; L++) { if (P->kind == 2) w[L] = ev(P->c[L], na); else if (P->kind == 0) w[L] = ev(MT[2 + (L > 0)], na); else { Nd o; const Win *pw = P->w; const int k = kof(t->bag); if (pw[1].ld[k][L] < -50) { w[L] = ly < pw[1].lc[k][L]; continue; } const double s = MW[0].lc[k][L > 0] - pw[1].lc[k][L]; node(t->bag, lp + s, ly + s, &o); w[L] = ev(MT[2 + (L > 0)], &o); } } }
typedef struct { const Pol *A, *B; double eps; int lo, hi; float *rda, *raa, *rdb, *rab; double v; int nl; } Job;
// value to A. Seat s: A is player s. Levels: stake 1 << L; L = nl is the last, with no more doubles.
static void *work(void *arg) { Job *j = arg; j->v = 0; const int nl = j->nl, a = j->A->a; double win[NL + 1], los[NL + 1]; for (int L = 0; L <= nl; L++) win[L] = eq(a - (1 << L)), los[L] = eq(a + (1 << L));
  if (j->rda) { memset(j->rda, 0, 4 * NB * nl); memset(j->raa, 0, 4 * NB * nl); memset(j->rdb, 0, 4 * NB * nl); memset(j->rab, 0, 4 * NB * nl); } static _Thread_local Nd nd[81], na[81];
  for (int g = j->lo; g < j->hi; g++) for (int seat = 0; seat < 2; seat++) { const int n = G[g].n; const Turn *t = T + S[g]; static _Thread_local float q[81][NL], w[81][NL]; static _Thread_local double R[82][NL + 1][2]; // place 0: middle (level 0) or A; 1: B
    memset(R, 0, sizeof(double) * (n + 1) * (NL + 1) * 2); R[0][0][0] = 1; const int sg = seat ? -G[g].s : G[g].s;
    for (int i = 0; i < n; i++) { const int me = t[i].m == seat; if (!t[i].bag) { const float y = t[i].x > 64000, z = t[i].y <= 64000; for (int L = 0; L < nl; L++) q[i][L] = y, w[i][L] = z; } else { dbl(me ? j->A : j->B, t + i, nl, q[i], nd + i); acc(me ? j->B : j->A, t + i, nl, w[i], na + i); if (j->eps > 0) for (int L = 0; L < nl; L++) q[i][L] = j->eps + (1 - 2 * j->eps) * q[i][L], w[i][L] = j->eps + (1 - 2 * j->eps) * w[i][L]; }
      for (int L = 0; L <= nl; L++) for (int h = 0; h < 2; h++) { const double r = R[i][L][h]; if (r == 0) continue; if (L < nl && (L == 0 || h == !me)) { R[i + 1][L][h] += r * (1 - q[i][L]); R[i + 1][L + 1][me] += r * q[i][L] * w[i][L]; } else R[i + 1][L][h] += r; } }
    double W[NL + 1][2]; for (int L = 0; L <= nl; L++) W[L][0] = W[L][1] = sg > 0 ? win[L] : sg < 0 ? los[L] : eq(a);
    for (int i = n - 1; i >= 0; i--) { const int me = t[i].m == seat, h1 = !me; for (int L = 0; L < nl; L++) { const int h = L ? h1 : 0; const double dr = me ? win[L] : los[L], va = W[L + 1][me], vd = w[i][L] * va + (1 - w[i][L]) * dr, vn = W[L][h];
        if (j->rda && t[i].bag) { const double sm = me ? 1 : -1, z = R[i][L][h] * sm * (vd - vn), y = R[i][L][h] * q[i][L] * -sm * (va - dr); float *pd = (me ? j->rda : j->rdb) + L * NB, *pa = (me ? j->rab : j->raa) + L * NB; for (int k = 0; k < 8; k++) pd[nd[i].i[k]] += z * nd[i].w[k], pa[na[i].i[k]] += y * na[i].w[k]; }
        W[L][h] = q[i][L] * vd + (1 - q[i][L]) * vn; } }
    j->v += W[0][0]; }
  return 0; }
static int levels(int a) { const int b = N2 - a; int L = 0; while (L < NL - 1 && ((1 << L) < a || (1 << L) < b)) L++; return L; }
static float *buf[NT][4];
static double run(const Pol *A, const Pol *B, double eps, int part, int parts, int grad) { Job j[NT]; pthread_t th[NT]; const int64_t lo = (int64_t)ng * part / parts, hi = (int64_t)ng * (part + 1) / parts; double v = 0; const int nl = levels(A->a);
  for (int i = 0; i < NT; i++) { j[i] = (Job){A, B, eps, lo + (hi - lo) * i / NT, lo + (hi - lo) * (i + 1) / NT, grad ? buf[i][0] : 0, buf[i][1], buf[i][2], buf[i][3], 0, nl}; pthread_create(th + i, 0, work, j + i); } for (int i = 0; i < NT; i++) pthread_join(th[i], 0), v += j[i].v; return v / (2 * (hi - lo)); }
typedef struct { float d[2][NL][NB], c[2][NL][NB]; } Tabs; // [0] the player who needs a, [1] the other
static void init(Tabs *t, int a) { Pol P[2]; mkpol(P, 1, a); mkpol(P + 1, 1, N2 - a); for (int z = 0; z < 2; z++) for (int L = 0; L < NL; L++) for (int b = 0; b < NBG; b++) for (int i = 0; i < NP; i++) for (int r = 0; r < NR; r++) { const float l = (float)i / ST - 4, x = l + (float)r / ST - 2.25f; const int k = (b * NP + i) * NR + r; t->d[z][L][k] = P[z].nodbl[L] ? .02 : P[z].all[L] ? .98 : x > P[z].lc[L] - .4 ? .9 : .1; t->c[z][L][k] = x < P[z].lt[L] ? .9 : .1; } }
// trains both players at score a against each other. fix: 0 none, 1 only B's side learns (best response to A = PA)
static double train(int a, int iters, Tabs *s, Tabs *avg, const Pol *PA) { const int nl = levels(a); static float q[2][2][2][NL][NB]; memset(q, 0, sizeof q); memset(avg, 0, sizeof *avg); double tot = 0; Pol A = {2, a, s->d[0], s->c[0]}, B = {2, N2 - a, s->d[1], s->c[1]}; if (PA) A = *PA;
  for (int it = 1; it <= iters; it++) { const double eps = PA ? 0 : fmax(.003, .02 * (1 - 3.0 * it / iters)); run(&A, &B, eps, it & 15, 16, 1); const double wt = it > iters / 2 ? it : 0, disc = 1 - 1.5 / (it + 1); tot += wt;
    for (int z = PA ? 1 : 0; z < 2; z++) for (int y = 0; y < 2; y++) for (int L = 0; L < nl; L++) { float *p = y ? s->c[z][L] : s->d[z][L], *m = y ? avg->c[z][L] : avg->d[z][L], *u = q[z][y][0][L], *v = q[z][y][1][L]; for (int k = 0; k < NB; k++) { double r = 0; for (int i = 0; i < NT; i++) r += buf[i][z * 2 + y][L * NB + k]; m[k] += wt * p[k]; u[k] = fmax(0, u[k] * disc + r * (1 - p[k])); v[k] = fmax(0, v[k] * disc - r * p[k]); if (u[k] + v[k] > 0) p[k] = u[k] / (u[k] + v[k]); } } }
  for (int z = 0; z < 2; z++) for (int y = 0; y < 2; y++) for (int L = 0; L < nl; L++) { float *m = y ? avg->c[z][L] : avg->d[z][L]; for (int k = 0; k < NB; k++) m[k] /= tot; } return 0; }
static int A0 = 1; // the least points needed of the scores to solve
// The Crawford game is even, and the cube is back after it.
static void crawford(void) { A0 = 2; E[1] = (1 + E[2]) / 2; E[N2 - 1] = 1 - E[1]; }
int main(int c, char **v) { const int n = atoi(v[1]); load(v[3], atoi(v[2])); size_t z; float *m = rd(v[4], &z, 0); memcpy(MT, m, sizeof MT); const int iters = atoi(v[5]), outer = atoi(v[6]); SLOPE = c > 7 ? atof(v[7]) : 2; if (c > 8) TPT = atof(v[8]); if (c > 9) MINW = atof(v[9]); N2 = 2 * n; MONEY = 1; model(n, MW); MONEY = 0; printf("money windows by turns left"); for (int k = 1; k <= K; k += 3) printf(" %d: %.2f-%.2f/%.2f-%.2f", k, 1/(1+exp(-MW[0].ld[k][0])), 1/(1+exp(-MW[0].lc[k][0])), 1/(1+exp(-MW[0].ld[k][1])), 1/(1+exp(-MW[0].lc[k][1]))); puts(""); for (int i = 0; i < NT; i++) for (int k = 0; k < 4; k++) buf[i][k] = malloc(4 * NB * NL);
  for (int a = 0; a <= N2; a++) E[a] = 1 - (double)a / N2; E[n] = .5; static Tabs *s, *avg; s = malloc(sizeof(Tabs) * (n + 1)); avg = malloc(sizeof(Tabs) * (n + 1));
  for (int k = 0; k < 300; k++) for (int a = 1; a < n; a++) { Win w[2]; model(a, w); E[a] = w[0].e; E[N2 - a] = 1 - E[a]; }
  printf("model equities:"); for (int a = 1; a <= n; a++) printf(" %.5f", E[a]); puts("");
  if (getenv("CRAWFORD") && n > 2) { static double live[512]; memcpy(live, E, sizeof live); crawford(); for (int k = 0; k < 300; k++) for (int a = 2; a < n; a++) { Win w[2]; model(a, w); E[a] = w[0].e; E[N2 - a] = 1 - E[a]; }
    printf("model equities before the Crawford game:"); for (int a = 1; a <= n; a++) printf(" %.5f", E[a]); puts(""); fflush(stdout); if (!iters) return 0;
    memcpy(E, live, sizeof live); for (int k = 0; k < 60; k++) for (int a = 1; a < n; a++) { Pol A, B; mkpol(&A, 1, a); mkpol(&B, 1, N2 - a); E[a] = run(&A, &B, 0, k & 63, 64, 0); E[N2 - a] = 1 - E[a]; } crawford(); } if (getenv("KEEP")) goto skip;
  for (int k = 0; k < 60; k++) for (int a = A0; a < n; a++) { Pol A, B; mkpol(&A, 1, a); mkpol(&B, 1, N2 - a); E[a] = run(&A, &B, 0, k & 63, 64, 0); E[N2 - a] = 1 - E[a]; }
skip: printf("window map's equities:"); for (int a = 1; a <= n; a++) printf(" %.4f", E[a]); puts(""); fflush(stdout);
  for (int a = A0; a <= n && iters; a++) init(s + a, a);
  for (int o = 0; o < outer && iters; o++) { for (int a = A0; a <= n; a++) train(a, iters, s + a, avg + a, 0); for (int k = 0; k < 30; k++) for (int a = A0; a < n; a++) { Pol A = {2, a, avg[a].d[0], avg[a].c[0]}, B = {2, N2 - a, avg[a].d[1], avg[a].c[1]}; E[a] = run(&A, &B, 0, k & 31, 32, 0); E[N2 - a] = 1 - E[a]; } 
    printf("trained equities %d:", o); for (int a = 1; a <= n; a++) printf(" %.4f", E[a]); puts(""); fflush(stdout); }
  if (getenv("SHOW")) { int sa = atoi(getenv("SHOW")), z = atoi(getenv("SEAT")), L = atoi(getenv("LEV")); for (int y = 0; y < 2; y++) for (int b = 2; b < NBG; b += 5) { printf("%s, bag %g, rows public p of the doubler, columns own-rack shift -1.25..1.25\n", y ? "accept" : "double", BGN[b]); for (int i = 6; i < NP - 4; i += 2) { const int zz = y ? 1 - z : z; printf("%.2f ", 1 / (1 + exp(4 - (double)i / ST))); for (int r = 4; r < 15; r++) printf(" %.2f", (y ? avg[sa].c[zz][L] : avg[sa].d[zz][L])[(b * NP + i) * NR + r]); puts(""); } } }
  for (int a = A0; a <= n && iters; a++) { Pol A = {2, a, avg[a].d[0], avg[a].c[0]}, B = {2, N2 - a, avg[a].d[1], avg[a].c[1]}, W0, W1, M0, M1; mkpol(&W0, 1, a); mkpol(&W1, 1, N2 - a); mkpol(&M0, 0, a); mkpol(&M1, 0, N2 - a); const double t = run(&A, &B, 0, 0, 1, 0);
    printf("needs %2d v %2d  T %.4f  loses, needing a: money %+.4f map %+.4f   needing b: money %+.4f map %+.4f   map v money %+.4f %+.4f\n", a, N2 - a, t, run(&M0, &B, 0, 0, 1, 0) - t, run(&W0, &B, 0, 0, 1, 0) - t, t - run(&A, &M1, 0, 0, 1, 0), t - run(&A, &W1, 0, 0, 1, 0), run(&W0, &M1, 0, 0, 1, 0) - t, t - run(&M0, &W1, 0, 0, 1, 0)); fflush(stdout); }
  return 0; }
