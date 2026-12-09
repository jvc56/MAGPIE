#!/usr/bin/env python3
"""Static + net (gate lowered) against static, scored by the nested-sim oracle.
usage: analyze_low.py DIR [bands, e.g. 1-3,4-7,1-7]"""
import glob, math, sys
from collections import defaultdict
run_dir = sys.argv[1]
BANDS = [tuple(int(x) for x in b.split("-")) for b in (sys.argv[2] if len(sys.argv) > 2 else "1-1,2-3,4-7,1-7").split(",")]
A, B = "static_t", "static_tn"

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
        if len(t) < 3 or t[0] not in ("P", "K", "C"):
            continue
        try:
            pos = int(t[1])
        except ValueError:
            continue
        rec = cur.setdefault(pos, {"P": None, "K": {}, "C": {}})
        try:
            if t[0] == "P" and len(t) >= 7:
                rec["P"] = dict(game=int(t[2]), bag=int(t[4]), count=int(t[6]))
            elif t[0] == "K" and len(t) >= 4:
                rec["K"][t[2]] = int(t[3])
            elif t[0] == "C" and "V" in t and "W" in t:
                v0, w0 = t.index("V"), t.index("W")
                rec["C"][int(t[2])] = ([float(x) for x in t[v0 + 1:w0]], [float(x) for x in t[w0 + 1:]])
        except ValueError:
            continue
    for pos, rec in cur.items():
        if rec["P"] is None or A not in rec["K"] or B not in rec["K"]:
            continue
        count = rec["P"]["count"]
        if count > 1:
            lens = {len(c[1]) for c in rec["C"].values()}
            if len(rec["C"]) != count or len(lens) != 1 or min(lens) == 0:
                continue
            ia, ib = rec["K"][A], rec["K"][B]
            if ia == ib:
                dw = dv = 0.0; differ = 0
            else:
                va, wa = rec["C"][ia]; vb, wb = rec["C"][ib]
                m = min(len(wa), len(wb))
                dw = 100.0 * sum(wb[j] - wa[j] for j in range(m)) / m
                dv = sum(vb[j] - va[j] for j in range(m)) / m
                differ = 1
        else:
            dw = dv = 0.0; differ = 0
        rows.append(((fid, rec["P"]["game"]), rec["P"]["bag"], differ, dw, dv))
print(f"positions: {len(rows)}")
for lo, hi in BANDS:
    sel = [r for r in rows if lo <= r[1] <= hi]
    if not sel:
        continue
    cl = [r[0] for r in sel]
    md, sd = cluster_mean([float(r[2]) for r in sel], cl)
    mw, sw = cluster_mean([r[3] for r in sel], cl)
    mv, sv = cluster_mean([r[4] for r in sel], cl)
    nz = [r for r in sel if r[2]]
    better = sum(1 for r in nz if r[3] > 0)
    print(f"bag {lo}-{hi}: {len(sel)} positions; net overrules static in {100*md:.1f}% ±{196*sd:.1f}; net minus static per decision: win {mw:+.3f} ±{1.96*sw:.3f} pts, spread {mv:+.3f} ±{1.96*sv:.3f} pts; when it overrules: better by win in {better} of {len(nz)}, mean {sum(r[3] for r in nz)/max(1,len(nz)):+.2f} win pts, {sum(r[4] for r in nz)/max(1,len(nz)):+.2f} spread")
