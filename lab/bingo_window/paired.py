#!/usr/bin/env python3
"""Paired comparison of two autoplay game-pair runs made with the same seed.

usage: paired.py DIR LABEL BASE_NAME OTHER_NAME [LABEL BASE_NAME OTHER_NAME ...]

Reads DIR/<name>.out (autoplay with -pfrequency 1, which prints every game's
seed and scores), groups the two games of each pair by seed, and reports
OTHER minus BASE per pair: player 1's spread over the pair's two games and
player 1's win share in percentage points, with 95% intervals.
"""
import math
import re
import sys
from collections import defaultdict

PAT = re.compile(r"Last game: seed (\d+) p1 (-?\d+) p2 (-?\d+)")


def load(path):
    games = defaultdict(list)
    for line in open(path, errors="replace"):
        m = PAT.search(line)
        if m:
            games[m.group(1)].append((int(m.group(2)), int(m.group(3))))
    pairs = {}
    for seed, pair in games.items():
        if len(pair) != 2:
            continue
        spread = sum(a - b for a, b in pair)
        wins = sum(1.0 if a > b else 0.5 if a == b else 0.0 for a, b in pair)
        pairs[seed] = (spread, wins)
    return pairs


def stat(values):
    n = len(values)
    mean = sum(values) / n
    if n < 2:
        return mean, float("nan")
    sd = math.sqrt(sum((v - mean) ** 2 for v in values) / (n - 1))
    return mean, 1.96 * sd / math.sqrt(n)


def main():
    run_dir = sys.argv[1]
    rest = sys.argv[2:]
    for start in range(0, len(rest) - 2, 3):
        label, base_name, other_name = rest[start:start + 3]
        base = load(f"{run_dir}/{base_name}.out")
        other = load(f"{run_dir}/{other_name}.out")
        seeds = sorted(set(base) & set(other))
        if not seeds:
            print(f"{label}: no pairs in common")
            continue
        base_spread, base_half = stat([float(base[s][0]) for s in seeds])
        other_spread, other_half = stat([float(other[s][0]) for s in seeds])
        base_win = 50.0 * sum(base[s][1] for s in seeds) / len(seeds)
        other_win = 50.0 * sum(other[s][1] for s in seeds) / len(seeds)
        diff_spread, diff_spread_half = stat(
            [float(other[s][0] - base[s][0]) for s in seeds])
        diff_win, diff_win_half = stat(
            [50.0 * (other[s][1] - base[s][1]) for s in seeds])
        same = sum(1 for s in seeds if base[s] == other[s])
        print(f"{label}: {len(seeds)} pairs ({same} with identical results); "
              f"base {base_win:.2f}% {base_spread:+.1f} ±{base_half:.1f}; "
              f"other {other_win:.2f}% {other_spread:+.1f} ±{other_half:.1f}; "
              f"other minus base: spread per pair {diff_spread:+.1f} "
              f"±{diff_spread_half:.1f}, win points {diff_win:+.2f} "
              f"±{diff_win_half:.2f}")


if __name__ == "__main__":
    main()
