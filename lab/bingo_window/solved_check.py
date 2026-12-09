#!/usr/bin/env python3
"""Research only (README section F). Checks of trimmed solved-endgame label
files against their feature files, and a summary of the labels.

For each seed: the header says label=solved with a pre-endgame table and no
net, the header's positions= is the number of positions in the file, every
candidate row is followed by its row of deals, and the feature file has the
same positions and candidates in the same order (static equity, score and
tiles played agree). Exits with status 1 on any mismatch.

Usage: solved_check.py <dir> <seed> [<seed> ...]
(files <dir>/low_s<seed>.txt and <dir>/low_s<seed>_f2.txt)
"""
import collections
import re
import statistics
import sys

base, seeds = sys.argv[1], sys.argv[2:]
bag_hist = collections.Counter()
rows_hist = collections.Counter()
kinds = collections.Counter()
added = collections.Counter()
se_by_bag = collections.defaultdict(list)
regret_by_bag = collections.defaultdict(list)
best_is = collections.Counter()
total_pos = total_cand = problems = 0
TOP, OTHER, ADDED = "static's best", "another", "added row"


def problem(text):
    global problems
    problems += 1
    if problems <= 10:
        print("PROBLEM", text)


def close(block, bag):
    """block: (label, static, idx) of a position's candidates."""
    if not block:
        return
    rows_hist[len(block)] += 1
    labels = [row[0] for row in block]
    top = max(range(len(block)), key=lambda i: block[i][1])
    best = max(range(len(block)), key=lambda i: labels[i])
    regret_by_bag[bag].append(labels[best] - labels[top])
    best_is[(bag, TOP if best == top else
             ADDED if block[best][2] >= numplays else OTHER)] += 1


for seed in seeds:
    lab = open(f"{base}/low_s{seed}.txt")
    feat = open(f"{base}/low_s{seed}_f2.txt")
    head, fhead = lab.readline(), feat.readline()
    for name, text in (("label", head), ("feature", fhead)):
        if ("label=solved" not in text or "pegadjust=none" in text
                or "pegadjust=" not in text or "eqnet=0" not in text
                or f"seed={seed} " not in text):
            problem(f"seed {seed}: {name} header: {text.strip()[-90:]}")
    numplays = int(re.search(r"numplays=(\d+)", head).group(1))
    if re.search(r"numplays=(\d+)", fhead).group(1) != str(numplays):
        problem(f"seed {seed}: numplays differs between the two files")
    asked = int(re.search(r"positions=(\d+)", head).group(1))
    flines = feat.readlines()
    fi = seed_pos = 0
    bag, block, want_deals = None, [], None
    for line in lab:
        p = line.split()
        if p[0] == "D":
            if want_deals is None or p[1:3] != want_deals:
                problem(f"seed {seed}: stray D row {p[:3]}")
            want_deals = None
            continue
        if want_deals is not None:
            problem(f"seed {seed}: candidate {want_deals} has no D row")
        if fi >= len(flines):
            problem(f"seed {seed}: the feature file is short")
            break
        f = flines[fi].split()
        fi += 1
        if len(f) != 17:
            problem(f"seed {seed}: feature row of {len(f)} fields")
        if p[0] == "P":
            close(block, bag)
            block = []
            bag = int(p[4])
            bag_hist[bag] += 1
            if int(p[1]) != seed_pos:
                problem(f"seed {seed}: position {p[1]} where {seed_pos} was due")
            seed_pos += 1
            if f[:5] != p[:5]:
                problem(f"seed {seed}: P rows differ: {p[:5]} {f[:5]}")
        else:
            total_cand += 1
            # label:   C pos idx label se win static score tiles klv leave F..
            # feature: C pos static score tiles, then 12 window values
            if f[0] != "C" or f[1] != p[1] or f[2:5] != p[6:9]:
                problem(f"seed {seed}: C rows differ: {p[:9]} {f[:5]}")
            want_deals = p[1:3]
            label, se, static = float(p[3]), float(p[4]), float(p[6])
            score, tiles, idx = int(p[7]), int(p[8]), int(p[2])
            kind = ("place" if score > 0 and tiles > 0 else
                    "exchange" if tiles > 0 else "pass")
            kinds[(bag, kind)] += 1
            if idx >= numplays:
                added[(bag, "leaves a tile" if idx == numplays
                       else "empties the bag")] += 1
            se_by_bag[bag].append(se)
            block.append((label, static, idx))
    if want_deals is not None:
        problem(f"seed {seed}: the last candidate has no D row")
    close(block, bag)
    if fi != len(flines):
        problem(f"seed {seed}: {len(flines) - fi} feature rows left over")
    if seed_pos != asked:
        problem(f"seed {seed}: header says {asked} positions, file has "
                f"{seed_pos}: trim it")
    total_pos += seed_pos
    print(f"seed {seed}: {seed_pos} positions")

print(f"positions {total_pos} candidates {total_cand} problems {problems}")
bags = sorted(bag_hist)
print("positions by bag:", " ".join(f"{b}:{bag_hist[b]}" for b in bags))
print("candidates per position:", dict(sorted(rows_hist.items())))
print("added rows by bag:", {b: {k: added[(b, k)] for k in
                                 ("leaves a tile", "empties the bag")
                                 if added[(b, k)]} for b in bags})
print("move kinds by bag:", {b: {k: kinds[(b, k)] for k in
                                 ("place", "exchange", "pass")
                                 if kinds[(b, k)]} for b in bags})
for b in bags:
    total = sum(best_is[(b, k)] for k in (TOP, OTHER, ADDED))
    print(f" bag {b}: label SE mean {statistics.mean(se_by_bag[b]):.2f}; "
          f"the label's best play is static's best at "
          f"{best_is[(b, TOP)] / total:.1%}, "
          f"the added row at {best_is[(b, ADDED)] / total:.1%}; "
          f"static's best gives up {statistics.mean(regret_by_bag[b]):.2f} "
          f"points by the labels")
print("(Where the deals are sampled, the points given up include the labels' "
      "noise: the best of 12 noisy labels is too high.)")
sys.exit(1 if problems else 0)
