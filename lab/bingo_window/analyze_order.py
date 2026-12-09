#!/usr/bin/env python3
"""Candidate ordering: is static + net a better way to pick which plays a sim gets?

usage: analyze_order.py DIR

Each position has up to 30 candidates (static's best) with two 100k-iteration
2-ply sims on different seeds (simt0, simt1: s lines), and each candidate's
static equity and net correction (e lines). A sim limited to N candidates is
emulated by taking the best of the N by one seed's values and valuing that
play with the other seed's, both ways.
"""
import glob
import math
import sys
from collections import defaultdict

run_dir = sys.argv[1]
NS = [1, 2, 3, 5, 8, 10, 12, 15, 20]
BANDS = [(8, 14), (15, 21), (22, 30), (8, 30)]


def cluster_mean(values, clusters):
    n = len(values)
    if n == 0:
        return float("nan"), float("nan")
    mean = sum(values) / n
    sums, counts = defaultdict(float), defaultdict(int)
    for value, cluster in zip(values, clusters):
        sums[cluster] += value
        counts[cluster] += 1
    g = len(sums)
    if g < 2:
        return mean, float("nan")
    var = sum((sums[c] - counts[c] * mean) ** 2 for c in sums) * g / (g - 1) / n**2
    return mean, math.sqrt(var)


positions = {}
for path in sorted(glob.glob(f"{run_dir}/f_*.txt")):
    file_id = path.split("f_")[-1].split(".")[0]
    cur = {}
    for line in open(path, errors="replace"):
        t = line.split()
        if len(t) < 3 or t[0] not in ("s", "e", "P"):
            continue
        try:
            pos = int(t[1])
        except ValueError:
            continue
        rec = cur.setdefault(pos, {"s": defaultdict(dict), "e": {}, "P": None})
        try:
            if t[0] == "s" and len(t) >= 7:
                rec["s"][t[2]][" ".join(t[6:])] = (int(t[3]), float(t[4]), float(t[5]) * 100.0)
            elif t[0] == "e" and len(t) >= 5:
                rec["e"][" ".join(t[4:])] = (float(t[2]), float(t[3]))
            elif t[0] == "P" and len(t) >= 7:
                rec["P"] = dict(game=int(t[2]), bag=int(t[4]))
        except ValueError:
            continue
    for pos, rec in cur.items():
        if rec["P"] is not None and "simt0" in rec["s"] and "simt1" in rec["s"]:
            moves = set(rec["e"]) & set(rec["s"]["simt0"]) & set(rec["s"]["simt1"])
            if len(moves) >= 2:
                rec["moves"] = moves
                positions[(file_id, pos)] = rec

print(f"positions: {len(positions)}; mean candidates {sum(len(r['moves']) for r in positions.values())/max(1,len(positions)):.1f}")


def orderings(rec):
    moves = list(rec["moves"])
    eq = {m: rec["e"][m][0] for m in moves}
    corr = {m: rec["e"][m][1] for m in moves}
    by_static = sorted(moves, key=lambda m: -eq[m])
    by_net = sorted(moves, key=lambda m: -(eq[m] + corr[m]))
    by_half = sorted(moves, key=lambda m: -(eq[m] + 0.5 * corr[m]))
    # the shipped static player: the net reranks static's best 3 within 3 points
    top = [m for m in by_static[:3] if eq[by_static[0]] - eq[m] <= 3.0]
    ship_head = sorted(top, key=lambda m: -(eq[m] + corr[m]))
    by_ship = ship_head + [m for m in by_static if m not in ship_head]
    # the net's top 15 by static, reordered (its training range)
    head15 = sorted(by_static[:15], key=lambda m: -(eq[m] + corr[m]))
    by_net15 = head15 + by_static[15:]
    return {"static": by_static, "net": by_net, "net x0.5": by_half, "ship (top 3 within 3)": by_ship, "net within static's 15": by_net15}


def emulated_value(rec, subset, which):
    """Best of subset by one seed, valued by the other; averaged both ways."""
    idx = 1 if which == "eq" else 2
    total = 0.0
    for a, b in (("simt0", "simt1"), ("simt1", "simt0")):
        pick = max(subset, key=lambda m: rec["s"][a][m][idx])
        total += rec["s"][b][pick][idx]
    return total / 2


for lo, hi in BANDS:
    keys = [k for k, r in positions.items() if lo <= r["P"]["bag"] <= hi]
    if not keys:
        continue
    clusters = [(k[0], positions[k]["P"]["game"]) for k in keys]
    print(f"\n===== bag {lo}-{hi}: {len(keys)} positions, {len(set(clusters))} games =====")
    ords = {k: orderings(positions[k]) for k in keys}
    for which, unit in (("eq", "equity pts"), ("win", "win pts")):
        print(f"  [{unit}] N: loss of static's top N vs all candidates | gain of each ordering over static's top N")
        for n in NS:
            base, full = [], []
            for k in keys:
                rec = positions[k]
                full.append(emulated_value(rec, list(rec["moves"]), which))
                base.append(emulated_value(rec, ords[k]["static"][:n], which))
            loss = [b - f for b, f in zip(base, full)]
            mL, sL = cluster_mean(loss, clusters)
            row = f"   N={n:2d}: static loss {mL:+.3f} ±{1.96*sL:.3f} |"
            for name in ("net", "net x0.5", "net within static's 15", "ship (top 3 within 3)"):
                if name.startswith("ship") and n > 2:
                    continue
                vals = [emulated_value(positions[k], ords[k][name][:n], which) - b for k, b in zip(keys, base)]
                m, se = cluster_mean(vals, clusters)
                row += f" {name}: {m:+.3f} ±{1.96*se:.3f} |"
            print(row)
    # how often the pooled best play is outside the top N
    print("  share of positions whose best play by the two sims' pooled win% is outside the top N:")
    for n in (3, 5, 8, 10, 15):
        out = {}
        for name in ("static", "net", "net within static's 15"):
            vals = []
            for k in keys:
                rec = positions[k]
                best = max(rec["moves"], key=lambda m: rec["s"]["simt0"][m][2] * rec["s"]["simt0"][m][0] + rec["s"]["simt1"][m][2] * rec["s"]["simt1"][m][0])
                vals.append(0.0 if best in ords[k][name][:n] else 1.0)
            out[name] = cluster_mean(vals, clusters)
        print(f"   N={n:2d}: " + "; ".join(f"{name} {100*m:.1f}% ±{196*se:.1f}" for name, (m, se) in out.items()))
