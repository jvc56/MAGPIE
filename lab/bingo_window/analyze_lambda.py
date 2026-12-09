#!/usr/bin/env python3
"""Does the bingo-window net's correction explain the gap between full-game
values and 2-ply sim values?

usage: analyze_lambda.py DIR [bands]

From the leaf-headroom dumps: for each position's oracle moves (static's best
three and the sims' picks) there is a 2-ply sim value (s lines, two seeds), a
full-game value (C lines, 400 playouts with the endgame solved) and the
current net's correction (e lines). Everything is centred within the position.
"""
import glob, math, sys
from collections import defaultdict
run_dir = sys.argv[1]
BANDS = [tuple(int(x) for x in b.split("-")) for b in (sys.argv[2] if len(sys.argv) > 2 else "8-20,21-40,41-86,8-86").split(",")]
LAMBDAS = [0.25, 0.5, 1.0, 2.0]

def tiles_played(move):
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

def cluster(values, clusters):
    n = len(values)
    mean = sum(values) / n
    sums, counts = defaultdict(float), defaultdict(int)
    for v, c in zip(values, clusters):
        sums[c] += v; counts[c] += 1
    g = len(sums)
    return mean, math.sqrt(sum((sums[c] - counts[c] * mean) ** 2 for c in sums) * g / (g - 1) / n**2)

def slope(xs, ys, clusters):
    """Through-the-origin slope of y on x with a game-clustered SE."""
    sxx = sum(x * x for x in xs)
    b = sum(x * y for x, y in zip(xs, ys)) / sxx
    score = defaultdict(float)
    for x, y, c in zip(xs, ys, clusters):
        score[c] += x * (y - b * x)
    g = len(score)
    return b, math.sqrt(sum(v * v for v in score.values()) * g / (g - 1)) / sxx

rows = []
for path in sorted(glob.glob(f"{run_dir}/f_*.txt")):
    fid = path.split("f_")[-1].split(".")[0]
    cur = {}
    for line in open(path, errors="replace"):
        t = line.split()
        if len(t) < 3 or t[0] not in ("P", "s", "C", "e"):
            continue
        try:
            pos = int(t[1])
        except ValueError:
            continue
        rec = cur.setdefault(pos, {"P": None, "s": defaultdict(dict), "C": {}, "e": {}})
        try:
            if t[0] == "P" and len(t) >= 7:
                rec["P"] = dict(game=int(t[2]), bag=int(t[4]), count=int(t[6]))
            elif t[0] == "s" and len(t) >= 7:
                rec["s"][t[2]][" ".join(t[6:])] = float(t[4])
            elif t[0] == "e" and len(t) >= 5:
                rec["e"][" ".join(t[4:])] = (float(t[2]), float(t[3]))
            elif t[0] == "C" and "V" in t and "W" in t:
                v0, w0 = t.index("V"), t.index("W")
                rec["C"][" ".join(t[5:v0])] = [float(x) for x in t[v0 + 1:w0]]
        except ValueError:
            continue
    for pos, rec in cur.items():
        if rec["P"] is None or "simt0" not in rec["s"] or "simt1" not in rec["s"]:
            continue
        moves = [m for m in rec["C"] if m in rec["s"]["simt0"] and m in rec["s"]["simt1"] and m in rec["e"]]
        lens = {len(rec["C"][m]) for m in moves}
        if len(moves) < 2 or len(lens) != 1 or min(lens) < 20 or len(rec["C"]) != rec["P"]["count"]:
            continue
        full = {m: sum(rec["C"][m]) / len(rec["C"][m]) for m in moves}
        sim = {m: (rec["s"]["simt0"][m] + rec["s"]["simt1"][m]) / 2 for m in moves}
        rows.append(dict(cl=(fid, rec["P"]["game"]), bag=rec["P"]["bag"], moves=moves, full=full, sim=sim,
                         sim0=rec["s"]["simt0"], corr={m: rec["e"][m][1] for m in moves},
                         stat={m: rec["e"][m][0] for m in moves}, tiles={m: tiles_played(m) for m in moves}))
print(f"positions: {len(rows)}")
for lo, hi in BANDS:
    sel = [r for r in rows if lo <= r["bag"] <= hi]
    if len(sel) < 20:
        continue
    xs = defaultdict(list); ys = []; cls = []
    for r in sel:
        k = len(r["moves"])
        mean = lambda d: sum(d[m] for m in r["moves"]) / k
        res = {m: r["full"][m] - r["sim"][m] for m in r["moves"]}
        mres, mc, mt, ms = mean(res), mean(r["corr"]), mean(r["tiles"]), mean(r["stat"])
        for m in r["moves"]:
            ys.append(res[m] - mres); cls.append(r["cl"])
            xs["net correction"].append(r["corr"][m] - mc)
            xs["tiles played"].append(r["tiles"][m] - mt)
            xs["static equity"].append(r["stat"][m] - ms)
    vy = sum(y * y for y in ys) / len(ys)
    print(f"bag {lo}-{hi}: {len(sel)} positions, {len(ys)} moves; residual (full-game minus 2-ply, centred) variance {vy:.1f} including playout noise")
    for name in ("net correction", "tiles played", "static equity"):
        x = xs[name]
        if sum(v * v for v in x) == 0:
            continue
        b, se = slope(x, ys, cls)
        vx = sum(v * v for v in x) / len(x)
        print(f"  residual on {name}: slope {b:+.3f} ±{1.96*se:.3f} (sd of {name} within position {math.sqrt(vx):.2f}; explains {b*b*vx:.2f} of the variance)")
    # decision gain: pick among the oracle moves by sim + lambda x correction, valued by full-game means
    base = [r["full"][max(r["moves"], key=lambda m: r["sim"][m])] for r in sel]
    best = [max(r["full"].values()) for r in sel]
    cl = [r["cl"] for r in sel]
    m0, s0 = cluster([b - f for b, f in zip(base, best)], cl)
    print(f"  full-game value of the 2-ply sim's pick minus the best of these moves by full-game mean: {m0:+.3f} ±{1.96*s0:.3f} (the best is a maximum of noisy means, so this overstates the loss)")
    for lam in LAMBDAS:
        picks = [r["full"][max(r["moves"], key=lambda m: r["sim"][m] + lam * r["corr"][m])] for r in sel]
        m, s = cluster([p - b for p, b in zip(picks, base)], cl)
        changed = sum(1 for p, b in zip(picks, base) if p != b)
        print(f"  pick by sim + {lam} x net correction, against sim alone: {m:+.3f} ±{1.96*s:.3f} points per decision ({changed} picks changed)")
    for w in (-0.75, -1.5, -3.0):
        picks = [r["full"][max(r["moves"], key=lambda m: r["sim"][m] - w * r["tiles"][m])] for r in sel]
        m, s = cluster([p - b for p, b in zip(picks, base)], cl)
        print(f"  pick by sim plus {-w} x tiles played, against sim alone: {m:+.3f} ±{1.96*s:.3f} points per decision")
