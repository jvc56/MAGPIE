#!/usr/bin/env python3
"""Do the bingo-window net's inputs explain "full-game value minus 2-ply sim value"?

usage: horizon_fit.py [SNAP_DIR FEAT_DIR] [--quick]

Joins the replayed feature files (x/y lines: the net's 44 inputs per move) to
the leaf-headroom snapshot (s, k, K, P, C lines) by (file, position, move
text). For the scored moves of a position (those with C lines), the target is
r = mean of the 400 full-game V values - mean of the two sims' equity, centred
within the position. Inputs are centred within the position too.

1. signal available: variance of centred r net of playout and sim noise
2. ridge (and a small MLP) with 5 folds by game: out-of-fold variance explained
   net of noise, as a share of the signal
3. decision gain: pick by sim + out-of-fold prediction against sim alone
4. what carries the signal at 8-20 tiles
"""
import os
import sys

for _v in ("OPENBLAS_NUM_THREADS", "VECLIB_MAXIMUM_THREADS", "OMP_NUM_THREADS", "MKL_NUM_THREADS"):
    os.environ.setdefault(_v, "3")
import glob
import json
import math
import re
import time
from collections import Counter, defaultdict

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
QUICK = "--quick" in sys.argv
SNAP = ARGS[0] if len(ARGS) > 0 else os.path.join(HERE, "snap")
FEAT = ARGS[1] if len(ARGS) > 1 else os.path.join(HERE, "feat")
T0 = time.time()

BANDS = [("8-14", 8, 14), ("15-20", 15, 20), ("8-20", 8, 20), ("21-40", 21, 40), ("41-86", 41, 86), ("all", 8, 86)]
NFOLD = 5
REPEATS = 1 if QUICK else 3
NBOOT = 2000
LAMS = [1e-3, 1e-2, 0.03, 0.1, 0.3, 1.0, 3.0, 10.0, 30.0, 100.0, 1000.0]
CTX_NAMES = ["score", "tiles played", "leave value", "rest of static equity", "bag", "bag after", "margin+score",
             "board tiles after", "leave size", "leave vowels", "leave blanks", "unseen", "unseen vowel share"]
WIN_NAMES = ["d fillable 7-windows", "d 7-playability by rack", "d fillable 8-windows", "d 8-playability by rack",
             "d lanes with fillable window", "d playability x word mult",
             "after fillable 7-windows", "after 7-playability by rack", "after fillable 8-windows",
             "after 8-playability by rack", "after lanes with fillable window", "after playability x word mult"]
HOOK_NAMES = ["hook squares changed", "unseen admitted before", "unseen admitted after", "unseen points admitted after",
              "unseen x (letter mult-1)", "unseen on word-mult squares", "squares opened", "squares closed",
              "leave tiles admitted after", "leave tiles on premium", "squares only leave can use",
              "squares only unseen can use", "unseen points x word mult", "sum best one-tile score (unseen)",
              "sum one-tile scores (unseen)", "max one-tile score (unseen)", "max one-tile score (leave)",
              "sum one-tile scores (leave)"]
IN_NAMES = CTX_NAMES + WIN_NAMES + ["strong tiles (0)"] + HOOK_NAMES


def log(*a):
    print(*a, flush=True)


def norm(move):
    return " ".join(move.split())


def tiles_from_text(move):
    t = move.split()
    if move.startswith("(exch"):
        return len(t[1].rstrip(")")) if len(t) > 1 else 0
    if len(t) < 2:
        return 0
    n, inside = 0, False
    for ch in t[1]:
        if ch == "(":
            inside = True
        elif ch == ")":
            inside = False
        elif not inside and ch.isalpha():
            n += 1
    return n


# ---------------------------------------------------------------- load + join
def load():
    rows = []
    st = Counter()
    for path in sorted(glob.glob(os.path.join(SNAP, "f_*.txt")), key=lambda p: int(re.search(r"f_(\d+)\.txt$", p).group(1))):
        fid = int(re.search(r"f_(\d+)\.txt$", path).group(1))
        snap = {}

        def rec_of(pos):
            r = snap.get(pos)
            if r is None:
                r = snap[pos] = {"P": None, "s": defaultdict(dict), "k": {}, "K": {}, "C": [], "e": {}}
            return r

        with open(path, errors="replace") as fh:
            for line in fh:
                tag = line[:2]
                if tag == "C ":
                    t = line.split()
                    v0 = len(t) - 802
                    if v0 < 6 or t[v0] != "V" or t[v0 + 401] != "W":
                        st["C line malformed"] += 1
                        continue
                    rec_of(int(t[1]))["C"].append((int(t[2]), float(t[3]), float(t[4]), " ".join(t[5:v0]),
                                                   np.array(t[v0 + 1:v0 + 401], dtype=np.float64),
                                                   np.array(t[v0 + 402:], dtype=np.float64)))
                elif tag == "s ":
                    t = line.split(None, 6)
                    rec_of(int(t[1]))["s"][t[2]][norm(t[6])] = (int(t[3]), float(t[4]), float(t[5]))
                elif tag == "e ":
                    t = line.split(None, 4)
                    rec_of(int(t[1]))["e"][norm(t[4])] = (float(t[2]), float(t[3]))
                elif tag == "k ":
                    t = line.split(None, 3)
                    rec_of(int(t[1]))["k"][t[2]] = norm(t[3])
                elif tag == "K ":
                    t = line.split()
                    rec_of(int(t[1]))["K"][t[2]] = int(t[3])
                elif tag == "P ":
                    t = line.split()
                    rec_of(int(t[1]))["P"] = dict(game=int(t[2]), turn=int(t[3]), bag=int(t[4]), margin=int(t[5]), count=int(t[6]))
        feat, qs = {}, {}
        with open(os.path.join(FEAT, f"f_{fid}.txt")) as fh:
            for line in fh:
                if line[0] == "q":
                    t = line.split()
                    qs[int(t[1])] = np.array(t[2:], dtype=np.float64)
                elif line[0] in "xy":
                    left, move = line.rstrip("\n").split(" | ", 1)
                    t = left.split()
                    key = (int(t[1]), norm(move))
                    if key in feat:
                        st["feature line duplicated"] += 1
                    inp = np.array(t[7:], dtype=np.float64)
                    assert len(inp) == 44, len(inp)
                    feat[key] = (t[0], int(t[2]), float(t[3]), int(t[4]), float(t[5]), float(t[6]), inp)
        for pos in sorted(snap):
            rec = snap[pos]
            st["positions in snapshot"] += 1
            P = rec["P"]
            if P is None or "simt0" not in rec["s"] or "simt1" not in rec["s"] or pos not in qs:
                st["position dropped: incomplete"] += 1
                continue
            if len(rec["C"]) != P["count"]:
                st["position dropped: C count differs from P"] += 1
                continue
            q = qs[pos]
            if int(q[0]) != P["bag"] or int(q[1]) != P["margin"]:
                st["position dropped: q line bag/margin differ"] += 1
                continue
            got = []
            for (cidx, cscore, cstat, cmove, V, W) in rec["C"]:
                st["scored moves in snapshot"] += 1
                f = feat.get((pos, cmove))
                if f is None:
                    st["scored move dropped: no feature line"] += 1
                    continue
                tag, is_scored, fscore, ftiles, fstat, fcorr, inp = f
                s0 = rec["s"]["simt0"].get(cmove)
                s1 = rec["s"]["simt1"].get(cmove)
                if s0 is None or s1 is None:
                    st["scored move dropped: no sim value (y line)"] += 1
                    continue
                # checks that the row is the right move
                bad = []
                if is_scored != 1:
                    bad.append("is_scored")
                if abs(fscore - cscore) > 1e-9 or abs(inp[0] - cscore) > 1e-6:
                    bad.append("score")
                # the C line's static equity is 0.000 for a sim's pick outside static's best three: informational only
                if cidx < 3 and abs(fstat - cstat) > 0.0015:
                    st["note: C line static equity differs from the e line (static's best three)"] += 1
                if cidx >= 3 and cstat != 0.0:
                    st["note: C line static equity not 0 for a sim-only pick"] += 1
                if ftiles != tiles_from_text(cmove) or abs(inp[1] - ftiles) > 1e-6:
                    bad.append("tiles")
                if abs(inp[4] - P["bag"]) > 1e-6 or abs(inp[6] - (P["margin"] + cscore)) > 1e-6:
                    bad.append("bag/margin")
                e = rec["e"].get(cmove)
                if e is None or abs(e[0] - fstat) > 0.0011 or abs(e[1] - fcorr) > 0.00011:
                    bad.append("e line")
                if bad:
                    st["scored move dropped: check failed " + ",".join(bad)] += 1
                    continue
                got.append(dict(fid=fid, posn=pos, game=P["game"], turn=P["turn"], bag=P["bag"], margin=P["margin"],
                                cidx=cidx, score=cscore, stat=fstat, corr=fcorr, tiles=ftiles, inp=inp, q=q, V=V, W=W,
                                s0=s0[1], s1=s1[1], n0=s0[0], n1=s1[0], exch=cmove.startswith("(exch"),
                                pick0=(rec["k"].get("simt0") == cmove), pick1=(rec["k"].get("simt1") == cmove),
                                move=cmove))
            if len(got) < 2:
                st["position dropped: fewer than 2 scored moves"] += 1
                continue
            st["positions used"] += 1
            st["scored moves used"] += len(got)
            st[f"positions with {len(got)} scored moves"] += 1
            rows.extend(got)
    return rows, st


def make_D(rows):
    D = {}
    N = len(rows)
    keys = [(r["fid"], r["posn"]) for r in rows]
    pos = np.zeros(N, dtype=np.int64)
    p = -1
    last = None
    for i, k in enumerate(keys):
        if k != last:
            p += 1
            last = k
        pos[i] = p
    games = sorted({(r["fid"], r["game"]) for r in rows})
    gidx = {g: i for i, g in enumerate(games)}
    D["pos"] = pos
    D["game"] = np.array([gidx[(r["fid"], r["game"])] for r in rows])
    D["G"] = len(games)
    for name in ("bag", "cidx", "score", "stat", "corr", "tiles", "s0", "s1", "n0", "n1", "turn", "margin", "fid"):
        D[name] = np.array([r[name] for r in rows], dtype=np.float64)
    for name in ("exch", "pick0", "pick1"):
        D[name] = np.array([r[name] for r in rows], dtype=bool)
    D["inp"] = np.vstack([r["inp"] for r in rows])
    D["q"] = np.vstack([r["q"] for r in rows])
    D["V"] = np.vstack([r["V"] for r in rows])
    D["W"] = np.vstack([r["W"] for r in rows])
    D["move"] = np.array([r["move"] for r in rows], dtype=object)
    return finish(D)


def finish(D):
    pos = D["pos"]
    N = len(pos)
    start = np.concatenate([[0], np.nonzero(np.diff(pos))[0] + 1])
    D["start"] = start
    D["cnt"] = np.diff(np.concatenate([start, [N]])).astype(np.float64)
    D["P"] = len(start)
    D["pos"] = np.repeat(np.arange(D["P"]), D["cnt"].astype(int))
    D["pbag"] = D["bag"][start]
    D["pgame"] = D["game"][start]
    D["sbar"] = (D["s0"] + D["s1"]) / 2
    D["vbar"] = D["V"].mean(1)
    kmax = int(D["cnt"].max())
    idx = np.full((D["P"], kmax), -1, dtype=np.int64)
    for j in range(kmax):
        ok = D["cnt"] > j
        idx[ok, j] = start[ok] + j
    D["idxmat"] = idx
    return D


def subset(D, mask):
    """Rows in mask, keeping only positions that still have 2 or more rows."""
    keepcount = np.bincount(D["pos"][mask], minlength=D["P"])
    mask = mask & (keepcount[D["pos"]] >= 2)
    E = {"G": D["G"]}
    for k, v in D.items():
        if isinstance(v, np.ndarray) and len(v) == len(D["pos"]) and k not in ("start",):
            E[k] = v[mask]
    return finish(E)


def centre(D, M):
    M = np.asarray(M, dtype=np.float64)
    if M.ndim == 1:
        return M - (np.add.reduceat(M, D["start"]) / D["cnt"])[D["pos"]]
    return M - (np.add.reduceat(M, D["start"], axis=0) / D["cnt"][:, None])[D["pos"]]


# ---------------------------------------------------------------- signal
def signal_rows(D, nsplit=40, seed=11):
    """Per row: centred residual, and its square net of noise two ways.
    sigU: rc^2 minus the playout noise (variance of the 400 centred playout values / 400) minus the sim noise
          ((s0c - s1c)^2 / 4). Equal to the average over ALL pairs of distinct playouts x the two sim seeds.
    sigH: product of two independent estimates, (half A of the playouts - sim seed 0) x (half B - sim seed 1),
          averaged with the other pairing and over nsplit random halvings.
    sigH1: the same with the single halving first 200 / last 200."""
    Vc = centre(D, D["V"])
    n = Vc.shape[1]
    s0c, s1c = centre(D, D["s0"]), centre(D, D["s1"])
    rc = Vc.mean(1) - (s0c + s1c) / 2
    pn = Vc.var(1, ddof=1) / n
    sn = (s0c - s1c) ** 2 / 4
    sigU = rc ** 2 - pn - sn
    rng = np.random.default_rng(seed)
    sigH = np.zeros(len(rc))
    for _ in range(nsplit):
        perm = rng.permutation(n)
        va, vb = Vc[:, perm[:n // 2]].mean(1), Vc[:, perm[n // 2:]].mean(1)
        sigH += ((va - s0c) * (vb - s1c) + (va - s1c) * (vb - s0c)) / 2
    sigH /= nsplit
    va, vb = Vc[:, :n // 2].mean(1), Vc[:, n // 2:].mean(1)
    sigH1 = ((va - s0c) * (vb - s1c) + (va - s1c) * (vb - s0c)) / 2
    return dict(rc=rc, sigU=sigU, sigH=sigH, sigH1=sigH1, pn=pn, sn=sn, Vc=Vc)


class Boot:
    def __init__(self, G, seed=5):
        rng = np.random.default_rng(seed)
        self.W = rng.multinomial(G, np.full(G, 1.0 / G), size=NBOOT).astype(np.float64)
        self.G = G

    def gsum(self, D, x, mask):
        return np.bincount(D["game"][mask], weights=x[mask], minlength=self.G)

    def ratio(self, D, num, den, mask):
        """sum(num)/sum(den) over rows in mask, with a game-bootstrap 95% interval."""
        a, b = self.gsum(D, num, mask), self.gsum(D, den, mask)
        est = a.sum() / b.sum() if b.sum() != 0 else float("nan")
        with np.errstate(divide="ignore", invalid="ignore"):
            bs = (self.W @ a) / (self.W @ b)
        lo, hi = np.nanpercentile(bs, [2.5, 97.5])
        return est, lo, hi


def band_mask(D, lo, hi):
    return (D["bag"] >= lo) & (D["bag"] <= hi)


def cluster_mean(values, clusters):
    """Mean with a game-clustered standard error."""
    n = len(values)
    if n == 0:
        return float("nan"), float("nan")
    mean = values.mean()
    u, inv = np.unique(clusters, return_inverse=True)
    g = len(u)
    if g < 2:
        return mean, float("nan")
    s = np.bincount(inv, weights=values - mean)
    return mean, math.sqrt((s ** 2).sum() * g / (g - 1)) / n


# ---------------------------------------------------------------- features
def raw_groups(X):
    return X[:, 0:13], X[:, 13:25], X[:, 26:44]


def tb_feats(D, X):
    """Functions of tiles played and bag only."""
    tiles = X[:, 1]
    bag = X[:, 4]
    late = (bag <= 20).astype(float)
    l14 = (bag <= 14).astype(float)
    after = np.where(D["exch"], bag, bag - tiles)
    cols = [tiles, np.maximum(0.0, 7 - after)] + [(after == k).astype(float) for k in range(1, 7)]
    C = centre(D, np.column_stack(cols))
    tc = C[:, 0]
    return np.column_stack([tc, late * tc, l14 * tc, C[:, 1:]])


def build(D, name, X=None):
    X = D["inp"] if X is None else X
    ctx, win, hook = raw_groups(X)
    late = (D["bag"] <= 20).astype(float)[:, None]
    c = lambda M: centre(D, M)
    if name == "a tiles played":
        return c(X[:, 1:2])
    if name == "b net correction (fitted slope)":
        return c(D["corr"][:, None])
    if name == "c context (13)":
        return c(ctx)
    if name == "d window (12)":
        return c(win)
    if name == "e hook (18)":
        return c(hook)
    if name == "f all 43":
        return c(np.hstack([ctx, win, hook]))
    if name == "g all 43 + late x (window, tiles)":
        return np.hstack([c(np.hstack([ctx, win, hook])), late * c(np.hstack([win, X[:, 1:2]]))])
    if name == "h tiles+bag only (10)":
        return tb_feats(D, X)
    if name == "i tiles+bag + context + late x context":
        cc = c(ctx)
        return np.hstack([tb_feats(D, X), cc, late * cc])
    if name == "j i + window + hook + late x (window, hook)":
        cc, cw, ch = c(ctx), c(win), c(hook)
        return np.hstack([tb_feats(D, X), cc, late * cc, cw, ch, late * cw, late * ch])
    if name == "k window + hook (30)":
        return c(np.hstack([win, hook]))
    raise KeyError(name)


MODELS = ["a tiles played", "b net correction (fitted slope)", "c context (13)", "d window (12)", "e hook (18)",
          "k window + hook (30)", "f all 43", "g all 43 + late x (window, tiles)", "h tiles+bag only (10)",
          "i tiles+bag + context + late x context", "j i + window + hook + late x (window, hook)"]


# ---------------------------------------------------------------- ridge
def ridge_path(Xtr, ytr):
    n = len(ytr)
    G = Xtr.T @ Xtr / n
    c = Xtr.T @ ytr / n
    w, U = np.linalg.eigh(G)
    w = np.maximum(w, 0)
    Uc = U.T @ c
    return [U @ (Uc / (w + lam)) for lam in LAMS]


def ridge_fit(F, y, train, game, rng):
    """Standardize on train rows, choose lambda by 4 inner folds by game, refit. Returns (scale, beta, lambda)."""
    Xtr = F[train]
    scale = np.sqrt((Xtr ** 2).mean(0))
    scale[scale < 1e-9] = np.inf
    Xtr = Xtr / scale
    ytr = y[train]
    gtr = game[train]
    ug = np.unique(gtr)
    inner = dict(zip(ug, rng.permutation(len(ug)) % 4))
    f_in = np.array([inner[g] for g in gtr])
    sse = np.zeros(len(LAMS))
    for j in range(4):
        tr, va = f_in != j, f_in == j
        for li, b in enumerate(ridge_path(Xtr[tr], ytr[tr])):
            sse[li] += ((ytr[va] - Xtr[va] @ b) ** 2).sum()
    li = int(np.argmin(sse))
    beta = ridge_path(Xtr, ytr)[li]
    return scale, beta, LAMS[li]


def fold_of_rows(D, seed):
    rng = np.random.default_rng(seed)
    gf = rng.permutation(D["G"]) % NFOLD
    return gf[D["game"]]


def ridge_oof(D, F, y, fold, regime, seed):
    """Out-of-fold predictions. regime: 'pooled' = one fit on all bags; 'separate' = one fit on bag<=20, one on bag>20."""
    pred = np.zeros(len(y))
    lams = []
    rng = np.random.default_rng(1000 + seed)
    parts = [np.ones(len(y), bool)] if regime == "pooled" else [D["bag"] <= 20, D["bag"] > 20]
    for part in parts:
        for f in range(NFOLD):
            train, test = part & (fold != f), part & (fold == f)
            scale, beta, lam = ridge_fit(F, y, train, D["game"], rng)
            pred[test] = (F[test] / scale) @ beta
            lams.append(lam)
    return pred, lams


# ---------------------------------------------------------------- MLP (nonlinear check)
def mlp_train(Xtr, ytr, ptr, Xva, yva, pva, seed, hidden=16, epochs=600, lr=0.01, wd=3e-3):
    rng = np.random.default_rng(seed)
    d = Xtr.shape[1]
    W1 = rng.normal(0, 1 / math.sqrt(d), (d, hidden))
    b1 = np.zeros(hidden)
    w2 = rng.normal(0, 0.1 / math.sqrt(hidden), hidden)
    params = [W1, b1, w2]
    m = [np.zeros_like(p) for p in params]
    v = [np.zeros_like(p) for p in params]
    ctr = np.bincount(ptr).astype(float)
    cva = np.bincount(pva).astype(float)
    N = len(ytr)

    def fwd(X, p, cnt, prm):
        H = np.tanh(X @ prm[0] + prm[1])
        o = H @ prm[2]
        return H, o - (np.bincount(p, weights=o, minlength=len(cnt)) / cnt)[p]

    best = (float("inf"), [p.copy() for p in params], 0)
    for ep in range(1, epochs + 1):
        H, oc = fwd(Xtr, ptr, ctr, params)
        g = 2 * (oc - ytr) / N
        gH = np.outer(g, params[2]) * (1 - H ** 2)
        grads = [Xtr.T @ gH + 2 * wd * params[0], gH.sum(0), H.T @ g + 2 * wd * params[2]]
        for i in range(3):
            m[i] = 0.9 * m[i] + 0.1 * grads[i]
            v[i] = 0.999 * v[i] + 0.001 * grads[i] ** 2
            params[i] = params[i] - lr * (m[i] / (1 - 0.9 ** ep)) / (np.sqrt(v[i] / (1 - 0.999 ** ep)) + 1e-8)
        if ep % 10 == 0:
            _, ov = fwd(Xva, pva, cva, params)
            lv = ((ov - yva) ** 2).mean()
            if lv < best[0]:
                best = (lv, [p.copy() for p in params], ep)
    return best


def relabel(p):
    return np.unique(p, return_inverse=True)[1]


def mlp_oof(D, Xraw, y, fold, seeds=(1, 2, 3), part=None):
    pred = np.zeros(len(y))
    part = np.ones(len(y), bool) if part is None else part
    eps = []
    for f in range(NFOLD):
        train, test = part & (fold != f), part & (fold == f)
        mu, sd = Xraw[train].mean(0), Xraw[train].std(0)
        sd[sd < 1e-9] = np.inf
        Z = (Xraw - mu) / sd
        out = np.zeros(test.sum())
        for s in seeds:
            rng = np.random.default_rng(77 * s + f)
            ug = np.unique(D["game"][train])
            vg = set(ug[rng.permutation(len(ug))[: max(1, len(ug) // 5)]])
            isva = np.array([g in vg for g in D["game"]])
            tr, va = train & ~isva, train & isva
            lv, prm, ep = mlp_train(Z[tr], y[tr], relabel(D["pos"][tr]), Z[va], y[va], relabel(D["pos"][va]), seed=s * 100 + f)
            eps.append(ep)
            H = np.tanh(Z[test] @ prm[0] + prm[1])
            out += H @ prm[2]
        pred[test] = out / len(seeds)
    return centre(D, pred), eps


# ---------------------------------------------------------------- decisions
def pick_rows(D, score):
    idx = D["idxmat"]
    sc = np.where(idx >= 0, score[np.maximum(idx, 0)], -np.inf)
    return idx[np.arange(D["P"]), np.argmax(sc, axis=1)]


def decision_gain(D, pred, w):
    base = pick_rows(D, D["sbar"])
    pick = pick_rows(D, D["sbar"] + w * pred)
    return D["vbar"][pick] - D["vbar"][base], pick != base


# ---------------------------------------------------------------- main
def fmt_ci(est, lo, hi, d=2):
    return f"{est:+.{d}f} [{lo:+.{d}f}, {hi:+.{d}f}]"


def main():
    out = {}
    rows, st = load()
    log("== join ==")
    for k in sorted(st):
        log(f"  {k}: {st[k]}")
    D = make_D(rows)
    N, P = len(D["pos"]), D["P"]
    log(f"  rows {N}, positions {P}, games {D['G']}  ({time.time() - T0:.0f}s)")
    boot = Boot(D["G"])
    sig = signal_rows(D)
    rc = sig["rc"]
    ones = np.ones(N)

    # ---- 1. data and signal
    log("\n== 1. data, and signal available (points squared per scored move; centred within position) ==")
    out["data"] = {}
    out["signal"] = {}
    for name, lo, hi in BANDS:
        mk = band_mask(D, lo, hi)
        pm = (D["pbag"] >= lo) & (D["pbag"] <= hi)
        npos, nmov = int(pm.sum()), int(mk.sum())
        ngame = len(np.unique(D["game"][mk]))
        raw = boot.ratio(D, rc ** 2, ones, mk)
        sU = boot.ratio(D, sig["sigU"], ones, mk)
        sH = boot.ratio(D, sig["sigH"], ones, mk)
        sH1 = boot.ratio(D, sig["sigH1"], ones, mk)
        pn = sig["pn"][mk].mean()
        sn = sig["sn"][mk].mean()
        # df-corrected within-position variance: sum / (moves - positions)
        dfc = sig["sigU"][mk].sum() / (nmov - npos)
        out["data"][name] = dict(positions=npos, moves=nmov, games=ngame, moves_per_position=nmov / npos)
        out["signal"][name] = dict(raw=raw[0], playout_noise=pn, sim_noise=sn, sigU=sU, sigH=sH, sigH1=sH1, df_corrected=dfc)
        log(f"  bag {name:>5}: {npos:4d} positions, {nmov:4d} moves ({nmov / npos:.2f}/pos), {ngame:3d} games | raw {raw[0]:6.2f}"
            f" = playout noise {pn:5.2f} + sim noise {sn:5.2f} + signal {sU[0]:5.2f} [{sU[1]:.2f}, {sU[2]:.2f}]"
            f" | split halves x sim seeds {sH[0]:5.2f} [{sH[1]:.2f}, {sH[2]:.2f}] (single first/last halving {sH1[0]:5.2f})"
            f" | per degree of freedom {dfc:5.2f}")

    # subsets that test the selection of scored moves
    log("\n  selection checks (signal, all-pairs estimate):")
    D3 = subset(D, D["cidx"] < 3)
    s3 = signal_rows(D3, nsplit=4)
    b3 = Boot(D3["G"])
    # the sims' top two among the scored moves, by the mean of the two sims
    order = np.zeros(N, bool)
    top = pick_rows(D, D["sbar"])
    order[top] = True
    sb2 = D["sbar"].copy()
    sb2[top] = -np.inf
    order[pick_rows(D, sb2)] = True
    D2 = subset(D, order)
    s2 = signal_rows(D2, nsplit=4)
    out["signal_static3"] = {}
    out["signal_simtop2"] = {}
    for name, lo, hi in BANDS:
        m3, m2 = band_mask(D3, lo, hi), band_mask(D2, lo, hi)
        a = b3.ratio(D3, s3["sigU"], np.ones(len(m3)), m3)
        b = boot.ratio(D2, s2["sigU"], np.ones(len(m2)), m2)
        # variance of the difference between the sims' top two = 4 x per-move centred mean square
        out["signal_static3"][name] = a
        out["signal_simtop2"][name] = b
        log(f"  bag {name:>5}: static's best three only {a[0]:5.2f} [{a[1]:.2f}, {a[2]:.2f}] ({int(m3.sum())} moves)"
            f" | the sims' top two only {b[0]:5.2f} [{b[1]:.2f}, {b[2]:.2f}] per move"
            f" = {4 * b[0]:5.2f} as the variance of their difference ({int(m2.sum()) // 2} positions)")
    # sample-count diagnostic: adaptive sampling biases a little-sampled arm's mean
    lmin = centre(D, np.log(np.minimum(D["n0"], D["n1"])))
    for name, lo, hi in BANDS:
        mk = band_mask(D, lo, hi)
        b = (lmin[mk] * rc[mk]).sum() / (lmin[mk] ** 2).sum()
        log(f"  bag {name:>5}: slope of residual on log(min sim samples), within position: {b:+.2f} points per e-fold"
            f" (explains {b * b * (lmin[mk] ** 2).mean():.2f})")
    # share of scored moves that are only there as a sim pick
    log(f"  scored moves that are static's best three: {(D['cidx'] < 3).mean():.3f}; a sim's pick: {(D['pick0'] | D['pick1']).mean():.3f};"
        f" positions where the mean-of-sims pick is among static's best three: {(D['cidx'][top] < 3).mean():.3f}")

    # ---- 2+3. models
    log(f"\n== 2. out-of-fold variance explained, {NFOLD} folds by game, {REPEATS} fold assignment(s) averaged ==")
    preds = {}  # (model, regime) -> list of predictions per repeat
    lam_used = {}
    folds = [fold_of_rows(D, 100 + r) for r in range(REPEATS)]
    for mname in MODELS:
        F = build(D, mname)
        for regime in ("pooled", "separate"):
            pl = []
            ll = []
            for r in range(REPEATS):
                p, lams = ridge_oof(D, F, rc, folds[r], regime, r)
                pl.append(centre(D, p))
                ll += lams
            preds[(mname, regime)] = pl
            lam_used[(mname, regime)] = ll
        log(f"  fitted {mname} ({F.shape[1]} columns)  ({time.time() - T0:.0f}s)")
    # the net's correction as it is (coefficient 1), no fitting
    cc = centre(D, D["corr"])
    preds[("b0 net correction as is (coefficient 1)", "pooled")] = [cc] * REPEATS
    preds[("b0 net correction as is (coefficient 1)", "separate")] = [cc] * REPEATS
    # fixed 1.5 x tiles played at 8-20 only (tonight's number, not fitted here)
    tp = centre(D, D["tiles"]) * np.where(D["bag"] <= 20, 1.5, 0.0)
    preds[("a0 1.5 x tiles played at bag<=20 (fixed)", "pooled")] = [tp] * REPEATS
    preds[("a0 1.5 x tiles played at bag<=20 (fixed)", "separate")] = [tp] * REPEATS

    # MLP nonlinear check: raw inputs (not centred), output centred within position
    if not QUICK:
        ctx, win, hook = raw_groups(D["inp"])
        after = np.where(D["exch"], D["bag"], D["bag"] - D["tiles"])
        sets = {"m1 MLP tiles, bag, bag after (3 inputs)": np.column_stack([D["tiles"], D["bag"], after]),
                "m2 MLP context (13)": ctx,
                "m3 MLP all 43": np.hstack([ctx, win, hook])}
        for mname, Xr in sets.items():
            p, eps = mlp_oof(D, Xr, rc, folds[0])
            preds[(mname, "pooled")] = [p]
            late = D["bag"] <= 20
            pl, _ = mlp_oof(D, Xr, rc, folds[0], part=late)
            pe, _ = mlp_oof(D, Xr, rc, folds[0], part=~late)
            preds[(mname, "separate")] = [centre(D, np.where(late, pl, pe))]
            log(f"  fitted {mname} (epochs kept: median {int(np.median(eps))})  ({time.time() - T0:.0f}s)")

    names = ["a0 1.5 x tiles played at bag<=20 (fixed)", "a tiles played", "b0 net correction as is (coefficient 1)"] + MODELS[1:]
    names += [k[0] for k in preds if k[0].startswith("m") and k[1] == "pooled"]
    out["explained"] = {}
    out["gain"] = {}
    expl_rows = {}
    for regime in ("pooled", "separate"):
        log(f"\n  -- fit: {regime} --  explained variance net of noise, points squared per move [95% by game bootstrap], and as a share of the signal")
        for mname in names:
            pl = preds[(mname, regime)]
            ex = np.mean([2 * rc * p - p ** 2 for p in pl], axis=0)
            expl_rows[(mname, regime)] = ex
            line = f"  {mname:<46}"
            for name, lo, hi in BANDS:
                mk = band_mask(D, lo, hi)
                a = boot.ratio(D, ex, ones, mk)
                s = boot.ratio(D, ex, sig["sigU"], mk)
                out["explained"][f"{regime}|{mname}|{name}"] = dict(points2=a, share=s)
                line += f" | {name}: {a[0]:+.2f} [{a[1]:+.2f},{a[2]:+.2f}] = {100 * s[0]:+.0f}% [{100 * s[1]:+.0f},{100 * s[2]:+.0f}]"
            log(line)
    log("\n  ridge penalties chosen (median over folds), pooled / separate: " +
        "; ".join(f"{m.split()[0]} {np.median(lam_used[(m, 'pooled')]):g}/{np.median(lam_used[(m, 'separate')]):g}" for m in MODELS))

    # paired increments: what windows and hooks add
    log("\n  -- increments in explained variance (points squared per move), paired game bootstrap --")
    pairs = [("f all 43", "c context (13)"), ("g all 43 + late x (window, tiles)", "c context (13)"),
             ("j i + window + hook + late x (window, hook)", "i tiles+bag + context + late x context"),
             ("i tiles+bag + context + late x context", "h tiles+bag only (10)"),
             ("h tiles+bag only (10)", "a tiles played"),
             ("c context (13)", "a tiles played")]
    if not QUICK:
        pairs += [("m3 MLP all 43", "m2 MLP context (13)"), ("m2 MLP context (13)", "m1 MLP tiles, bag, bag after (3 inputs)")]
    out["increments"] = {}
    for regime in ("pooled", "separate"):
        for big, small in pairs:
            d = expl_rows[(big, regime)] - expl_rows[(small, regime)]
            line = f"  [{regime}] ({big.split()[0]}) minus ({small.split()[0]}): "
            for name, lo, hi in BANDS:
                mk = band_mask(D, lo, hi)
                a = boot.ratio(D, d, ones, mk)
                s = boot.ratio(D, d, sig["sigU"], mk)
                out["increments"][f"{regime}|{big}|{small}|{name}"] = dict(points2=a, share=s)
                line += f" {name}: {a[0]:+.2f} [{a[1]:+.2f},{a[2]:+.2f}] ({100 * s[0]:+.0f}%);"
            log(line)

    # ---- 3. decisions
    log("\n== 3. decision gain: pick among the scored moves by mean of the two sims + w x out-of-fold prediction, against the sims alone;")
    log("      both valued by the 400-playout full-game mean; points per decision, mean +/- 1.96 game-clustered SE (picks changed) ==")
    for regime in ("pooled", "separate"):
        for w in (1.0, 0.5):
            log(f"\n  -- fit: {regime}, weight {w} --")
            for mname in names:
                pl = preds[(mname, regime)]
                res = [decision_gain(D, p, w) for p in pl]
                gain = np.mean([g for g, _ in res], axis=0)
                chg = np.mean([c for _, c in res], axis=0)
                line = f"  {mname:<46}"
                for name, lo, hi in BANDS:
                    pm = (D["pbag"] >= lo) & (D["pbag"] <= hi)
                    mean, se = cluster_mean(gain[pm], D["pgame"][pm])
                    out["gain"][f"{regime}|{w}|{mname}|{name}"] = dict(mean=mean, ci=1.96 * se, changed=float(chg[pm].sum()), positions=int(pm.sum()))
                    line += f" | {name}: {mean:+.2f} +/-{1.96 * se:.2f} ({chg[pm].sum():.0f})"
                log(line)
    # paired: what windows and hooks add to the decision
    log("\n  -- paired decision-gain differences (points per decision, +/- 1.96 game-clustered SE) --")
    out["gain_increments"] = {}
    for regime in ("pooled", "separate"):
        for w in (1.0, 0.5):
            for big, small in pairs[:3] + [("j i + window + hook + late x (window, hook)", "h tiles+bag only (10)")]:
                gb = np.mean([decision_gain(D, p, w)[0] for p in preds[(big, regime)]], axis=0)
                gs = np.mean([decision_gain(D, p, w)[0] for p in preds[(small, regime)]], axis=0)
                line = f"  [{regime}, weight {w}] ({big.split()[0]}) minus ({small.split()[0]}):"
                for name, lo, hi in BANDS:
                    pm = (D["pbag"] >= lo) & (D["pbag"] <= hi)
                    mean, se = cluster_mean((gb - gs)[pm], D["pgame"][pm])
                    out["gain_increments"][f"{regime}|{w}|{big}|{small}|{name}"] = dict(mean=mean, ci=1.96 * se)
                    line += f" {name}: {mean:+.2f} +/-{1.96 * se:.2f};"
                log(line)
    # references: how much is there to gain?
    log("\n  references:")
    Vc = sig["Vc"]
    n = Vc.shape[1]
    rng = np.random.default_rng(3)
    ref_gain = np.zeros(P)
    eb_gain = np.zeros(P)
    base = pick_rows(D, D["sbar"])
    # shrinkage of a 200-playout residual towards 0: signal / (signal + its noise), by exclusive bag band
    kappa = np.zeros(N)
    kap = {}
    for name, lo, hi in (("8-14", 8, 14), ("15-20", 15, 20), ("21-40", 21, 40), ("41-86", 41, 86)):
        mk = band_mask(D, lo, hi)
        s_ = max(sig["sigU"][mk].mean(), 0.0)
        kap[name] = s_ / (s_ + 2 * sig["pn"][mk].mean() + sig["sn"][mk].mean())
        kappa[mk] = kap[name]
    K = 40
    sbc = centre(D, D["sbar"])
    for _ in range(K):
        perm = rng.permutation(n)
        va, vb = D["V"][:, perm[:n // 2]].mean(1), D["V"][:, perm[n // 2:]].mean(1)
        pk = pick_rows(D, va)
        ref_gain += (vb[pk] - vb[base]) / K
        pk = pick_rows(D, D["sbar"] + kappa * (centre(D, va) - sbc))
        eb_gain += (vb[pk] - vb[base]) / K
    log("  shrinkage used for the noisy-oracle reference: " + ", ".join(f"{k} {v:.2f}" for k, v in kap.items()))
    best = pick_rows(D, D["vbar"])
    stat_pick = pick_rows(D, D["stat"])
    out["reference"] = {}
    for name, lo, hi in BANDS:
        pm = (D["pbag"] >= lo) & (D["pbag"] <= hi)
        a = cluster_mean(ref_gain[pm], D["pgame"][pm])
        b = cluster_mean((D["vbar"][best] - D["vbar"][base])[pm], D["pgame"][pm])
        c = cluster_mean((D["vbar"][stat_pick] - D["vbar"][base])[pm], D["pgame"][pm])
        e = cluster_mean(eb_gain[pm], D["pgame"][pm])
        out["reference"][name] = dict(half_pick=a, max_noisy=b, static=c, shrunk_half=e)
        log(f"  bag {name:>5}: noisy oracle (sims + shrunk residual from 200 playouts, valued on the other 200; a floor for a perfect leaf term): {e[0]:+.2f} +/-{1.96 * e[1]:.2f}"
            f" | pick by 200 playouts alone, valued on the other 200: {a[0]:+.2f} +/-{1.96 * a[1]:.2f}"
            f" | best by the 400-playout mean (a maximum of noisy means, overstated): {b[0]:+.2f} | static's pick: {c[0]:+.2f} +/-{1.96 * c[1]:.2f}")

    # ---- 4. what carries the signal at 8-20
    log("\n== 4. what carries the signal at 8-20 tiles ==")
    late = D["bag"] <= 20
    tc = centre(D, D["tiles"])
    X43 = centre(D, D["inp"])
    sig_late = sig["sigU"][late].sum()
    log("  one input at a time, within position, bag 8-20: slope x within-position sd (points per sd), game-clustered t,")
    log("  share of the signal alone, and the same after removing tiles played from both sides")
    uni = []
    for j in range(44):
        x = X43[late, j]
        if j == 25 or (x ** 2).sum() < 1e-9:
            continue
        y = rc[late]
        g = D["game"][late]

        def slope(x, y):
            sxx = (x ** 2).sum()
            b = (x * y).sum() / sxx
            sc = np.bincount(g, weights=x * (y - b * x))
            ng = (np.bincount(g) > 0).sum()
            se = math.sqrt((sc ** 2).sum() * ng / (ng - 1)) / sxx
            return b, se, b * b * sxx
        b, se, ev = slope(x, y)
        t1 = tc[late]
        xr = x - t1 * (x * t1).sum() / (t1 ** 2).sum()
        yr = y - t1 * (y * t1).sum() / (t1 ** 2).sum()
        if (xr ** 2).sum() > 1e-6 * (x ** 2).sum():
            b2, se2, ev2 = slope(xr, yr)
        else:
            b2, se2, ev2 = 0.0, float("inf"), 0.0
        uni.append((j, IN_NAMES[j], b * math.sqrt((x ** 2).mean()), b / se, ev / sig_late, b2 / se2, ev2 / sig_late,
                    np.corrcoef(x, t1)[0, 1]))
    out["univariate_8_20"] = [dict(index=u[0], name=u[1], points_per_sd=u[2], t=u[3], share=u[4], t_after_tiles=u[5],
                                   share_after_tiles=u[6], corr_with_tiles=u[7]) for u in uni]
    for u in sorted(uni, key=lambda u: -abs(u[3])):
        log(f"   {u[0]:2d} {u[1]:<34} {u[2]:+.2f} pts/sd, t {u[3]:+5.1f}, alone {100 * u[4]:5.1f}% | after tiles played: t {u[5]:+5.1f}, {100 * u[6]:5.1f}% | corr with tiles played {u[7]:+.2f}")

    # group permutation importance, out of fold, on the centred design columns
    log("\n  permutation importance, out of fold, bag 8-20 (fit on bag<=20): drop in explained variance (points squared per move)")
    log("  when a group's centred columns are shuffled among the test fold's late moves (20 shuffles), as a share of the signal")
    base_groups = {"tiles and bag (tiles played, bag after, board tiles after, leave size)": [1, 4, 5, 7, 8],
                   "score and margin": [0, 6], "leave value and rest of static equity": [2, 3],
                   "leave vowels, leave blanks": [9, 10, 11, 12]}

    def cols_for(mname):
        if mname == "f all 43":
            g = {k: list(v) for k, v in base_groups.items()}
            g["windows (12)"] = list(range(13, 25))
            g["hooks (18)"] = list(range(25, 43))
        else:  # j: TB 0-9, ctx 10-22, late x ctx 23-35, win 36-47, hook 48-65, late x win 66-77, late x hook 78-95
            g = {k: [10 + c for c in v] + [23 + c for c in v] for k, v in base_groups.items()}
            first = next(iter(g))
            g[first] = list(range(0, 10)) + g[first]
            g["windows (12)"] = list(range(36, 48)) + list(range(66, 78))
            g["hooks (18)"] = list(range(48, 66)) + list(range(78, 96))
        g["windows + hooks (30)"] = g["windows (12)"] + g["hooks (18)"]
        g["everything but tiles and bag"] = [c for k, v in g.items() if k != next(iter(g)) and "+" not in k for c in v]
        return g

    out["permutation_8_20"] = {}
    for mname in ("f all 43", "j i + window + hook + late x (window, hook)"):
        fold = folds[0]
        rng = np.random.default_rng(9)
        F = build(D, mname)
        groups = cols_for(mname)
        drops = {g: np.zeros(N) for g in groups}
        basee = np.zeros(N)
        frng = np.random.default_rng(1000)
        for f in range(NFOLD):
            train, test = late & (fold != f), late & (fold == f)
            scale, beta, lam = ridge_fit(F, rc, train, D["game"], frng)
            p0 = centre(D, np.where(test, (F / scale) @ beta, 0.0))
            basee[test] = (2 * rc * p0 - p0 ** 2)[test]
            ti = np.nonzero(test)[0]
            for gname, cols in groups.items():
                acc = np.zeros(N)
                for _ in range(20):
                    Fp = F.copy()
                    Fp[np.ix_(ti, cols)] = F[np.ix_(ti[rng.permutation(len(ti))], cols)]
                    pp = centre(D, np.where(test, (Fp / scale) @ beta, 0.0))
                    acc[test] += (2 * rc * pp - pp ** 2)[test] / 20
                drops[gname][test] = basee[test] - acc[test]
        log(f"  model ({mname}), late-only fit: explained {basee[late].mean():+.2f} = {100 * basee[late].sum() / sig_late:+.0f}% of the signal")
        for gname in groups:
            a = boot.ratio(D, drops[gname], ones, late)
            out["permutation_8_20"][f"{mname}|{gname}"] = dict(points2=a, share=a[0] * late.sum() / sig_late)
            log(f"     {gname:<74} {a[0]:+.2f} [{a[1]:+.2f},{a[2]:+.2f}] = {100 * a[0] * late.sum() / sig_late:+.0f}%")

    # coefficients of the late-only tiles+bag model and the all-43 ridge fitted on every late row
    log("\n  coefficients, fit on all bag<=20 rows (points per within-position sd of the input; ridge penalty by inner folds):")
    for mname, cn in (("h tiles+bag only (10)", ["tiles played", "tiles x late", "tiles x (bag<=14)", "max(0,7-bag after)"] + [f"bag after = {k}" for k in range(1, 7)]),
                      ("f all 43", CTX_NAMES + WIN_NAMES + HOOK_NAMES)):
        F = build(D, mname)
        scale, beta, lam = ridge_fit(F, rc, late, D["game"], np.random.default_rng(4))
        order = np.argsort(-np.abs(beta))
        log(f"   ({mname}) penalty {lam:g}: " + "; ".join(f"{cn[i]} {beta[i]:+.2f}" for i in order[:14] if np.isfinite(scale[i])))
        out.setdefault("coefficients_8_20", {})[mname] = {cn[i]: float(beta[i]) for i in order if np.isfinite(scale[i])}

    for lo, hi in ((21, 40), (41, 86)):
        mk = band_mask(D, lo, hi)
        F = build(D, "f all 43")
        scale, beta, lam = ridge_fit(F, rc, mk, D["game"], np.random.default_rng(4))
        cn = CTX_NAMES + WIN_NAMES + HOOK_NAMES
        order = np.argsort(-np.abs(beta))
        log(f"   (f all 43, fit on bag {lo}-{hi}) penalty {lam:g}: " + "; ".join(f"{cn[i]} {beta[i]:+.2f}" for i in order[:10] if np.isfinite(scale[i])))
    # the residual by tiles played and by bag after, at 8-20 (centred within position)
    log("\n  mean centred residual by tiles played, bag 8-20 (moves; mean; game-clustered SE):")
    for k in range(0, 8):
        mk = late & (D["tiles"] == k)
        if mk.sum() >= 10:
            mean, se = cluster_mean(rc[mk], D["game"][mk])
            log(f"     {k} tiles: {int(mk.sum()):4d} moves, {mean:+.2f} +/-{1.96 * se:.2f}")
    after = np.where(D["exch"], D["bag"], D["bag"] - D["tiles"])
    log("  mean centred residual by bag after the move, bag 8-20:")
    for lo, hi in ((1, 1), (2, 3), (4, 6), (7, 7), (8, 10), (11, 14), (15, 20)):
        mk = late & (after >= lo) & (after <= hi)
        if mk.sum() >= 10:
            mean, se = cluster_mean(rc[mk], D["game"][mk])
            log(f"     bag after {lo}-{hi}: {int(mk.sum()):4d} moves, {mean:+.2f} +/-{1.96 * se:.2f}")

    # ---- selection check: refit on static's best three only
    log("\n== selection check: the same fits on static's best three only (chosen by static equity, not by a sim) ==")
    r3 = s3["rc"]
    fold3 = fold_of_rows(D3, 100)
    one3 = np.ones(len(r3))
    out["static3_explained"] = {}
    for mname in ("a tiles played", "h tiles+bag only (10)", "c context (13)", "k window + hook (30)", "f all 43",
                  "i tiles+bag + context + late x context", "j i + window + hook + late x (window, hook)"):
        F = build(D3, mname)
        for regime in ("pooled", "separate"):
            p, _ = ridge_oof(D3, F, r3, fold3, regime, 0)
            p = centre(D3, p)
            ex = 2 * r3 * p - p ** 2
            line = f"  [{regime:>8}] {mname:<46}"
            for name, lo, hi in BANDS:
                mk = band_mask(D3, lo, hi)
                s = b3.ratio(D3, ex, s3["sigU"], mk)
                a = b3.ratio(D3, ex, one3, mk)
                out["static3_explained"][f"{regime}|{mname}|{name}"] = dict(points2=a, share=s)
                line += f" | {name}: {a[0]:+.2f} = {100 * s[0]:+.0f}% [{100 * s[1]:+.0f},{100 * s[2]:+.0f}]"
            log(line)

    with open(os.path.join(HERE, "horizon_fit_results.json"), "w") as fh:
        json.dump(out, fh, indent=1, default=lambda o: o.tolist() if isinstance(o, np.ndarray) else float(o))
    log(f"\ndone in {time.time() - T0:.0f}s")


if __name__ == "__main__":
    main()
