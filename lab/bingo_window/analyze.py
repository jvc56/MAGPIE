#!/usr/bin/env python3
"""Frames analysis of simoracle dumps.

usage: analyze.py DIR [ARM_B_PREFIX]   (ARM_B_PREFIX default simn; A is simt)

Per position the dump holds, for each sim, every candidate's mean equity and
win probability (s lines) and the sim's pick (k lines). A = static rollouts
(simt0, simt1), B = the variant (simn0, simn1), same seeds.
"""
import glob
import math
import sys
from collections import defaultdict

run_dir = sys.argv[1]
B = sys.argv[2] if len(sys.argv) > 2 else "simn"
A = sys.argv[3] if len(sys.argv) > 3 else "simt"
BANDS = [(8, 14), (15, 21), (22, 30), (8, 30)]
if len(sys.argv) > 4:
    BANDS = [tuple(int(x) for x in band.split("-")) for band in sys.argv[4].split(",")]


def cluster_mean(values, clusters):
    """Mean of values and a standard error clustered by cluster id."""
    n = len(values)
    if n == 0:
        return float("nan"), float("nan")
    mean = sum(values) / n
    sums = defaultdict(float)
    counts = defaultdict(int)
    for value, cluster in zip(values, clusters):
        sums[cluster] += value
        counts[cluster] += 1
    g = len(sums)
    if g < 2:
        return mean, float("nan")
    var = sum((sums[c] - counts[c] * mean) ** 2 for c in sums) * g / (g - 1) / n**2
    return mean, math.sqrt(var)


def fmt(mean, se, scale=1.0, digits=3):
    return f"{mean*scale:+.{digits}f} ±{1.96*se*scale:.{digits}f}"


positions = {}
for path in sorted(glob.glob(f"{run_dir}/f_*.txt")):
    file_id = path.split("f_")[-1].split(".")[0]
    cur = {}
    for line in open(path, errors="replace"):
        t = line.split()
        if not t:
            continue
        tag = t[0]
        if tag in ("s", "k", "P", "K", "C") and len(t) >= 2:
            try:
                pos = int(t[1])
            except ValueError:
                continue
            rec = cur.setdefault(pos, {"s": defaultdict(dict), "k": {}, "K": {}, "C": {}, "P": None})
            if tag == "s" and len(t) >= 7:
                rec["s"][t[2]][" ".join(t[6:])] = (int(t[3]), float(t[4]), float(t[5]))
            elif tag == "k" and len(t) >= 4:
                rec["k"][t[2]] = " ".join(t[3:])
            elif tag == "P" and len(t) >= 7:
                rec["P"] = dict(game=int(t[2]), turn=int(t[3]), bag=int(t[4]), margin=int(t[5]), count=int(t[6]))
            elif tag == "K" and len(t) >= 4:
                rec["K"][t[2]] = int(t[3])
            elif tag == "C":
                idx = int(t[2])
                if "V" in t and "W" in t:
                    v0, w0 = t.index("V"), t.index("W")
                    try:
                        vals = [float(x) for x in t[v0 + 1 : w0]]
                        wins = [float(x) for x in t[w0 + 1 :]]
                    except ValueError:
                        vals, wins = [], []
                    rec["C"][idx] = (" ".join(t[5:v0]), vals, wins)
                else:
                    rec["C"][idx] = (" ".join(t[5:]), [], [])
    for pos, rec in cur.items():
        if rec["P"] is None:
            continue
        positions[(file_id, pos)] = rec

names4 = [A + "0", A + "1", B + "0", B + "1"]
usable = {}
dropped_incomplete = 0
for key, rec in positions.items():
    if not all(n in rec["s"] and n in rec["k"] for n in names4):
        continue
    count = rec["P"]["count"]
    if count > 1:
        ok = len(rec["C"]) == count
        if ok:
            lens = {len(c[2]) for c in rec["C"].values()}
            ok = len(lens) == 1 and min(lens) > 0
        if not ok:
            dropped_incomplete += 1
            continue
    usable[key] = rec

print(f"positions with P line: {len(positions)}; usable: {len(usable)}; dropped (oracle incomplete): {dropped_incomplete}")


def val(rec, name, move, which):
    entry = rec["s"][name].get(move)
    if entry is None:
        return None
    return entry[1] if which == "eq" else entry[2] * 100.0


def pooled(rec, arm, move, which):
    num = den = 0.0
    for seed in (0, 1):
        entry = rec["s"][arm + str(seed)].get(move)
        if entry is None:
            return None
        num += entry[0] * (entry[1] if which == "eq" else entry[2] * 100.0)
        den += entry[0]
    return num / den


for lo, hi in BANDS:
    keys = [k for k, r in usable.items() if lo <= r["P"]["bag"] <= hi]
    n = len(keys)
    if n == 0:
        continue
    clusters = [(k[0], usable[k]["P"]["game"]) for k in keys]
    print(f"\n===== bag {lo}-{hi}: {n} positions, {len(set(clusters))} games =====")
    # disagreement rates
    def rate(n1, n2):
        vals = [1.0 if usable[k]["k"][n1] != usable[k]["k"][n2] else 0.0 for k in keys]
        return cluster_mean(vals, clusters)
    for label, n1, n2 in [
        ("A seed0 vs A seed1 (noise)", A + "0", A + "1"),
        ("B seed0 vs B seed1 (noise)", B + "0", B + "1"),
        ("A vs B, same seed 0", A + "0", B + "0"),
        ("A vs B, same seed 1", A + "1", B + "1"),
        ("A seed0 vs B seed1", A + "0", B + "1"),
    ]:
        m, se = rate(n1, n2)
        print(f"  picks differ, {label:28s}: {100*m:5.2f}% ±{196*se:.2f}")
    # split-seed frame gains
    for which, unit in (("win", "win pts"), ("eq", "equity pts")):
        gA, gB, missing = [], [], 0
        for k in keys:
            rec = usable[k]
            a_gain = b_gain = 0.0
            ok = True
            for seed in (0, 1):
                other = 1 - seed
                pa, pb = rec["k"][A + str(seed)], rec["k"][B + str(seed)]
                if pa == pb:
                    continue
                vals = [val(rec, A + str(other), pb, which), val(rec, A + str(other), pa, which),
                        val(rec, B + str(other), pb, which), val(rec, B + str(other), pa, which)]
                if any(v is None for v in vals):
                    ok = False
                    break
                a_gain += (vals[0] - vals[1]) / 2
                b_gain += (vals[2] - vals[3]) / 2
            if not ok:
                missing += 1
                a_gain = b_gain = 0.0
            gA.append(a_gain)
            gB.append(b_gain)
        mA, sA = cluster_mean(gA, clusters)
        mB, sB = cluster_mean(gB, clusters)
        mid = [(x + y) / 2 for x, y in zip(gA, gB)]
        mM, sM = cluster_mean(mid, clusters)
        print(f"  split-seed gain of B's pick over A's, per decision ({unit}): in A's frame {fmt(mA, sA)}; in B's frame {fmt(mB, sB)}; mean of frames {fmt(mM, sM)}" + (f"  [{missing} missing]" if missing else ""))
    # differential shift between the top two candidates (cross-seed product)
    for which, unit in (("win", "win pts"), ("eq", "equity pts")):
        prods, gaps, means, squares = [], [], [], []
        for k in keys:
            rec = usable[k]
            moves = set(rec["s"][names4[0]])
            for nm in names4[1:]:
                moves &= set(rec["s"][nm])
            if len(moves) < 2:
                continue
            score = {}
            for mv in moves:
                score[mv] = (pooled(rec, A, mv, which) + pooled(rec, B, mv, which)) / 2
            ranked = sorted(moves, key=lambda mv: -score[mv])
            i1, i2 = ranked[0], ranked[1]
            d = []
            for seed in (0, 1):
                d.append((val(rec, B + str(seed), i1, which) - val(rec, B + str(seed), i2, which))
                         - (val(rec, A + str(seed), i1, which) - val(rec, A + str(seed), i2, which)))
            prods.append(d[0] * d[1])
            squares.append((d[0] * d[0] + d[1] * d[1]) / 2)
            means.append((d[0] + d[1]) / 2)
            gaps.append(score[i1] - score[i2])
        if not prods:
            continue
        cl = clusters[: len(prods)]
        mP, sP = cluster_mean(prods, cl)
        mD, sD = cluster_mean(means, cl)
        mS, sS = cluster_mean(squares, cl)
        sig2 = max(mP, 0.0)
        # one-sided density of the top-two gap at zero
        gaps_sorted = sorted(gaps)
        width = 0.5 if which == "win" else 0.5
        h0 = sum(1 for g in gaps if g < width) / len(gaps) / width
        bound = 0.25 * h0 * sig2
        bound_hi = 0.25 * h0 * max(mP + 1.96 * sP, 0.0)
        print(f"  top-two differential shift B-A ({unit}): mean {fmt(mD, sD)}; signal variance {mP:+.4f} ±{1.96*sP:.4f} (sd {math.sqrt(sig2):.3f}); gap density at 0 = {h0:.3f}/pt; max gain if all of it is right = {bound:.4f} (upper {bound_hi:.4f}) {unit}/decision; same-seed mean square {mS:.4f} ±{1.96*sS:.4f}")
    # oracle on positions where A0 and B0 differ
    for which, col in (("win pts", 2), ("spread pts", 1)):
        contrib, evaluated = [], 0
        for k in keys:
            rec = usable[k]
            if rec["P"]["count"] > 1 and (A + "0") in rec["K"] and (B + "0") in rec["K"] and rec["K"][A + "0"] != rec["K"][B + "0"]:
                ca, cb = rec["C"][rec["K"][A + "0"]], rec["C"][rec["K"][B + "0"]]
                xa, xb = ca[col], cb[col]
                m = min(len(xa), len(xb))
                diff = sum(xb[j] - xa[j] for j in range(m)) / m
                contrib.append(diff * (100.0 if col == 2 else 1.0))
                evaluated += 1
            else:
                contrib.append(0.0)
        m, se = cluster_mean(contrib, clusters)
        nz = [c for c in contrib if c != 0.0]
        better = sum(1 for c in nz if c > 0)
        print(f"  oracle (nested sims to the end), B0's pick minus A0's, per decision ({which}): {fmt(m, se)}; scored {evaluated} positions, B better in {better}, worse in {len(nz)-better}")
    # short-budget arms, valued in the two 100k frames
    if all((nm + "0") in usable[keys[0]]["k"] for nm in ("sims", "simr", "simq")):
        for which, unit in (("win", "win pts"), ("eq", "equity pts")):
            out = {}
            for frame_name, arm in (("A", A), ("B", B)):
                rows = defaultdict(list)
                for k in keys:
                    rec = usable[k]
                    acc = {"iter_cost": 0.0, "eq_clock": 0.0, "eq_iter": 0.0, "regret_s": 0.0}
                    cnt = 0
                    best = None
                    for mv in rec["s"][arm + "0"]:
                        v = pooled(rec, arm, mv, which)
                        if v is not None and (best is None or v > best):
                            best = v
                    for seed in range(8):
                        ks, kr, kq = rec["k"].get(f"sims{seed}"), rec["k"].get(f"simr{seed}"), rec["k"].get(f"simq{seed}")
                        if ks is None or kr is None or kq is None:
                            break
                        vs, vr, vq = pooled(rec, arm, ks, which), pooled(rec, arm, kr, which), pooled(rec, arm, kq, which)
                        if vs is None or vr is None or vq is None:
                            continue
                        acc["iter_cost"] += vr - vs
                        acc["eq_clock"] += vq - vs
                        acc["eq_iter"] += vq - vr
                        acc["regret_s"] += vs - best
                        cnt += 1
                    for name in acc:
                        rows[name].append(acc[name] / cnt if cnt else 0.0)
                out[frame_name] = rows
            for name, label in (("regret_s", "static 5000-iteration pick minus the frame's best"),
                                ("iter_cost", "static at 4100 minus static at 5000 iterations"),
                                ("eq_iter", "net at 4100 minus static at 4100 (equal iterations)"),
                                ("eq_clock", "net at 4100 minus static at 5000 (equal clock)")):
                mA, sA = cluster_mean(out["A"][name], clusters)
                mB, sB = cluster_mean(out["B"][name], clusters)
                print(f"  short budget, {label} ({unit}): A frame {fmt(mA, sA)}; B frame {fmt(mB, sB)}")
