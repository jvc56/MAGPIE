#!/usr/bin/env python3
"""Leaf headroom: how far do full-game values and 2-ply sim values disagree
between a position's best candidates?

usage: analyze_horizon.py DIR [bands, e.g. 8-20,21-40,41-86,8-86]

Each position has two 2-ply sims (simt0, simt1: s lines, equity = spread
change plus leaves) and, for static's best three plays and the sims' picks,
full-game playouts by static plays with the endgame solved (C lines, V =
spread change at the end of the game, common seeds across a position's moves).
"""
import glob, math, sys
from collections import defaultdict
run_dir = sys.argv[1]
BANDS = [tuple(int(x) for x in b.split("-")) for b in (sys.argv[2] if len(sys.argv) > 2 else "8-20,21-40,41-86,8-86").split(",")]

def cluster_mean(values, clusters):
    n = len(values)
    if n == 0:
        return float("nan"), float("nan")
    mean = sum(values) / n
    sums, counts = defaultdict(float), defaultdict(int)
    for v, c in zip(values, clusters):
        sums[c] += v; counts[c] += 1
    g = len(sums)
    if g < 2:
        return mean, float("nan")
    return mean, math.sqrt(sum((sums[c] - counts[c] * mean) ** 2 for c in sums) * g / (g - 1) / n**2)

rows = []
for path in sorted(glob.glob(f"{run_dir}/f_*.txt")):
    fid = path.split("f_")[-1].split(".")[0]
    cur = {}
    for line in open(path, errors="replace"):
        t = line.split()
        if len(t) < 3 or t[0] not in ("P", "s", "C"):
            continue
        try:
            pos = int(t[1])
        except ValueError:
            continue
        rec = cur.setdefault(pos, {"P": None, "s": defaultdict(dict), "C": {}})
        try:
            if t[0] == "P" and len(t) >= 7:
                rec["P"] = dict(game=int(t[2]), bag=int(t[4]), count=int(t[6]))
            elif t[0] == "s" and len(t) >= 7:
                rec["s"][t[2]][" ".join(t[6:])] = float(t[4])
            elif t[0] == "C" and "V" in t and "W" in t:
                v0, w0 = t.index("V"), t.index("W")
                rec["C"][" ".join(t[5:v0])] = [float(x) for x in t[v0 + 1:w0]]
        except ValueError:
            continue
    for pos, rec in cur.items():
        if rec["P"] is None or "simt0" not in rec["s"] or "simt1" not in rec["s"]:
            continue
        moves = [m for m in rec["C"] if m in rec["s"]["simt0"] and m in rec["s"]["simt1"]]
        lens = {len(rec["C"][m]) for m in moves}
        if len(moves) < 2 or len(lens) != 1 or min(lens) < 20 or len(rec["C"]) != rec["P"]["count"]:
            continue
        n = min(lens)
        half = lambda m, a: sum(rec["C"][m][j] for j in range(a, n, 2)) / len(range(a, n, 2))
        sim = lambda m, seed: rec["s"][f"simt{seed}"][m]
        ranked = sorted(moves, key=lambda m: -(sim(m, 0) + sim(m, 1)))
        i1, i2 = ranked[0], ranked[1]
        gap_sim = [sim(i1, s) - sim(i2, s) for s in (0, 1)]
        gap_full = [half(i1, a) - half(i2, a) for a in (0, 1)]
        h = [gap_full[0] - gap_sim[0], gap_full[1] - gap_sim[1]]
        # regret of the 2-ply sim's choice under full-game values, split halves
        regret = 0.0
        for seed, a in ((0, 0), (1, 1)):
            pick_sim = max(moves, key=lambda m: sim(m, seed))
            pick_full = max(moves, key=lambda m: half(m, a))
            regret += (half(pick_sim, 1 - a) - half(pick_full, 1 - a)) / 2
        rows.append(((fid, rec["P"]["game"]), rec["P"]["bag"], h[0] * h[1], (h[0] + h[1]) / 2,
                     (gap_sim[0] + gap_sim[1]) / 2, gap_full[0] * gap_full[1], gap_sim[0] * gap_sim[1], regret, len(moves)))
print(f"positions: {len(rows)}")
for lo, hi in BANDS:
    sel = [r for r in rows if lo <= r[1] <= hi]
    if not sel:
        continue
    cl = [r[0] for r in sel]
    mp, sp = cluster_mean([r[2] for r in sel], cl)
    mh, sh = cluster_mean([r[3] for r in sel], cl)
    mf, sf = cluster_mean([r[5] for r in sel], cl)
    ms, ss = cluster_mean([r[6] for r in sel], cl)
    mr, sr = cluster_mean([r[7] for r in sel], cl)
    gaps = [r[4] for r in sel]
    h0 = sum(1 for g in gaps if g < 1.0) / len(gaps) / 1.0
    sd = math.sqrt(max(mp, 0.0))
    print(f"bag {lo}-{hi}: {len(sel)} positions, {sum(r[8] for r in sel)/len(sel):.1f} moves each")
    print(f"  horizon error between the sim's top two (full-game gap minus 2-ply gap), points: mean {mh:+.3f} ±{1.96*sh:.3f}; variance net of noise {mp:+.3f} ±{1.96*sp:.3f} (sd {sd:.2f})")
    print(f"  for scale, variance of the gap itself: full-game {mf:+.2f} ±{1.96*sf:.2f}; 2-ply sim {ms:+.2f} ±{1.96*ss:.2f}; top-two gap density at 0 = {h0:.3f}/pt")
    print(f"  most a perfect leaf term could gain = quarter x density x variance = {0.25*h0*max(mp,0):.3f} points per decision (upper {0.25*h0*max(mp+1.96*sp,0):.3f})")
    print(f"  regret of the 2-ply sim's pick under full-game values, among these moves: {mr:+.3f} ±{1.96*sr:.3f} points per decision")
