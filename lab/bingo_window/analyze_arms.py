#!/usr/bin/env python3
"""Late-game sim arms (README section I), scored by the full-game referee.

usage: analyze_arms.py DIR [bands, default 8-11,12-14,15-20,8-20]

Per position the dump has, for simt0, simt1 and each arm <name>0, every
candidate's value (s lines), the pick (K lines: index into the referee's
moves) and, for every move picked by anyone plus static's best three, the
referee's playouts (C lines: V = spread change per playout, W = win, common
seeds across a position's moves). Every arm used simt0's seed.

Reports, per arm and bag band, with 95% intervals clustered by game:
  differs   share of positions where the arm's pick is not simt0's
  gain      referee value of the arm's pick minus simt0's, per decision over
            all positions (0 where the picks agree), spread and win points
  accuracy  how well the sim's values track the referee's between a
            position's scored moves: mean over moves of the product of two
            residuals (referee half A minus sim, referee half B minus sim, both
            centred within the position). The referee's noise drops out; the
            sim's own sampling noise does not, so only moves with at least
            ARMS_MIN_SAMPLES (300) samples in both this sim and simt0 count.
            Lower is better. Descriptive only: the referee plays the base's
            own continuation policy, so arms that change the policy are
            judged against the base's target.
            "vs simt0" is the paired difference (negative = the arm tracks
            the referee better).
  slope     residual (referee mean minus sim, centred) per tile played; the
            base sim undervalues tiles played late, a horizon fix shrinks it
"""
import glob
import math
import sys
from collections import defaultdict

run_dir = sys.argv[1]
BANDS = [tuple(int(x) for x in b.split("-"))
         for b in (sys.argv[2] if len(sys.argv) > 2 else "8-11,12-14,15-20,8-20").split(",")]
BASE = __import__("os").environ.get("ARMS_BASE", "simt0")


def tiles_played(move):
    t = move.split()
    if move.startswith("(exch"):
        # An exchange does not run the bag down.
        return 0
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


def cluster(values, clusters):
    n = len(values)
    if n == 0:
        return float("nan"), float("nan")
    mean = sum(values) / n
    sums, counts = defaultdict(float), defaultdict(int)
    for v, c in zip(values, clusters):
        sums[c] += v
        counts[c] += 1
    g = len(sums)
    if g < 2:
        return mean, float("nan")
    var = sum((sums[c] - counts[c] * mean) ** 2 for c in sums) * g / (g - 1) / n**2
    return mean, math.sqrt(var)


def slope(xs, ys, clusters):
    sxx = sum(x * x for x in xs)
    if sxx == 0:
        return float("nan"), float("nan")
    b = sum(x * y for x, y in zip(xs, ys)) / sxx
    score = defaultdict(float)
    for x, y, c in zip(xs, ys, clusters):
        score[c] += x * (y - b * x)
    g = len(score)
    return b, math.sqrt(sum(v * v for v in score.values()) * g / (g - 1)) / sxx


def fmt(m, s, digits=3):
    return f"{m:+.{digits}f} ±{1.96 * s:.{digits}f}"


positions = []
arms = set()
for path in sorted(glob.glob(f"{run_dir}/f_*.txt")):
    fid = path.rsplit("/", 1)[-1]
    cur = {}
    for line in open(path, errors="replace"):
        t = line.split()
        if len(t) < 3 or t[0] not in ("P", "K", "C", "s"):
            continue
        try:
            pos = int(t[1])
        except ValueError:
            continue
        rec = cur.setdefault(pos, {"P": None, "K": {}, "C": {}, "s": defaultdict(dict),
                                   "n": defaultdict(dict)})
        try:
            if t[0] == "P" and len(t) >= 7:
                rec["P"] = dict(game=int(t[2]), bag=int(t[4]), count=int(t[6]))
            elif t[0] == "K" and len(t) >= 4:
                rec["K"][t[2]] = int(t[3])
            elif t[0] == "s" and len(t) >= 7:
                rec["s"][t[2]][" ".join(t[6:])] = float(t[4])
                rec["n"][t[2]][" ".join(t[6:])] = int(t[3])
            elif t[0] == "C" and "V" in t and "W" in t:
                v0, w0 = t.index("V"), t.index("W")
                rec["C"][int(t[2])] = (" ".join(t[5:v0]),
                                       [float(x) for x in t[v0 + 1:w0]],
                                       [float(x) for x in t[w0 + 1:]])
        except ValueError:
            continue
    for pos, rec in cur.items():
        if rec["P"] is None or BASE not in rec["K"]:
            continue
        count = rec["P"]["count"]
        if count > 1:
            lens = {len(c[1]) for c in rec["C"].values()} | {len(c[2]) for c in rec["C"].values()}
            if len(rec["C"]) != count or len(lens) != 1 or min(lens) < 20:
                continue
        rec["cl"] = (fid, rec["P"]["game"])
        positions.append(rec)
        arms.update(k for k in rec["K"] if k not in ("static", "static_t", "static_tn"))

arm_list = sorted(a for a in arms if a != BASE)
print(f"positions: {len(positions)}; arms: {', '.join(arm_list)}")


def value(rec, idx, which):
    if rec["P"]["count"] <= 1:
        return 0.0
    _, v, w = rec["C"][idx]
    return sum(v) / len(v) if which == "spread" else 100.0 * sum(w) / len(w)


MIN_SAMPLES = int(__import__("os").environ.get("ARMS_MIN_SAMPLES", "300"))


def accuracy(rec, arm):
    """Per-position mean of rA*rB over the scored moves, and the per-move
    residuals (full referee mean minus sim, centred) with tiles played."""
    if rec["P"]["count"] <= 1 or arm not in rec["s"]:
        return None
    moves = []
    for idx, (move, v, _) in rec["C"].items():
        if (move in rec["s"][arm] and rec["n"][arm].get(move, 0) >= MIN_SAMPLES
                and rec["n"][BASE].get(move, 0) >= MIN_SAMPLES):
            moves.append((move, v))
    if len(moves) < 2:
        return None
    n = min(len(v) for _, v in moves)
    sim = [rec["s"][arm][m] for m, _ in moves]
    ha = [sum(v[j] for j in range(0, n, 2)) / len(range(0, n, 2)) for _, v in moves]
    hb = [sum(v[j] for j in range(1, n, 2)) / len(range(1, n, 2)) for _, v in moves]
    full = [sum(v[:n]) / n for _, v in moves]
    k = len(moves)
    c = lambda xs: [x - sum(xs) / k for x in xs]
    ra = [a - s for a, s in zip(c(ha), c(sim))]
    rb = [b - s for b, s in zip(c(hb), c(sim))]
    rf = [f - s for f, s in zip(c(full), c(sim))]
    tp = c([tiles_played(m) for m, _ in moves])
    return sum(a * b for a, b in zip(ra, rb)) / k, rf, tp


for lo, hi in BANDS:
    sel = [r for r in positions if lo <= r["P"]["bag"] <= hi]
    if not sel:
        continue
    cl = [r["cl"] for r in sel]
    print(f"\n===== bag {lo}-{hi}: {len(sel)} positions, {len(set(cl))} games =====")
    print(f"{'arm':10s} {'differs %':>14s} {'gain spread':>18s} {'gain win pts':>18s} {'accuracy':>16s} {'vs simt0':>18s} {'slope/tile':>16s}")
    base_acc = {}
    for i, r in enumerate(sel):
        a = accuracy(r, BASE)
        if a is not None:
            base_acc[i] = a
    for arm in ["simt1"] + [a for a in arm_list if a != "simt1"] + [BASE]:
        rows = [(i, r) for i, r in enumerate(sel) if arm in r["K"]]
        if not rows:
            continue
        rcl = [r["cl"] for _, r in rows]
        dif = [1.0 if r["K"][arm] != r["K"][BASE] else 0.0 for _, r in rows]
        gs = [value(r, r["K"][arm], "spread") - value(r, r["K"][BASE], "spread") for _, r in rows]
        gw = [value(r, r["K"][arm], "win") - value(r, r["K"][BASE], "win") for _, r in rows]
        md, sd = cluster(dif, rcl)
        mgs, sgs = cluster(gs, rcl)
        mgw, sgw = cluster(gw, rcl)
        acc, accd, acl, dcl, xs, ys, scl = [], [], [], [], [], [], []
        for i, r in rows:
            a = accuracy(r, arm)
            if a is None:
                continue
            acc.append(a[0])
            acl.append(r["cl"])
            if i in base_acc:
                accd.append(a[0] - base_acc[i][0])
                dcl.append(r["cl"])
            xs.extend(a[2])
            ys.extend(a[1])
            scl.extend([r["cl"]] * len(a[1]))
        ma, sa = cluster(acc, acl)
        mad, sad = cluster(accd, dcl) if accd else (float("nan"), float("nan"))
        b, sb = slope(xs, ys, scl)
        label = arm + (" (noise)" if arm == "simt1" else " (base)" if arm == BASE else "")
        print(f"{label:10s} {100*md:6.1f} ±{196*sd:4.1f}   {fmt(mgs, sgs):>18s} {fmt(mgw, sgw):>18s} {fmt(ma, sa, 2):>16s} {fmt(mad, sad, 2):>18s} {fmt(b, sb, 2):>16s}")
