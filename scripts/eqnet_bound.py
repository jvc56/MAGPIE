#!/usr/bin/env python3
"""Research only (lab/eqnet): how tight an upper bound on the context net's
correction is, which is what shadow pruning would add to its anchor bounds.

Per position, against the largest correction the net gives any candidate:
  global    the output bias plus the positive last-layer weights (hidden
            units are clipped to [0, 1]); one constant for every position
  interval  interval propagation through the net with the position's own
            inputs fixed (bag, unseen counts) and each per-move input over
            its range in the position (score 0 to the largest candidate
            score, tiles 0 to the rack, leave size, vowels and blanks 0 to
            the rack's, leave value and PAT term over the candidates' range)
  quantile  a lossy bound: the 95th/99th percentile of the largest
            correction, by bag range

The ranges taken from the candidates are narrower than a shadow bound's would
be over all moves, so 'interval' is optimistic about tightness.

Usage: eqnet_bound.py weights.txt data.txt
"""
import sys

import numpy as np

import eqnet_fit as f


def load_net(path):
    rows = {}
    layers = []
    with open(path) as handle:
        for line in handle:
            parts = line.split()
            if parts[0] in ("w", "b"):
                layers.append((parts[0], np.array(parts[1:], dtype=float)))
            else:
                rows[parts[0]] = np.array(parts[1:], dtype=float)
    sizes = rows["sizes"].astype(int)
    weights = []
    for idx in range(len(sizes) - 1):
        w = layers[2 * idx][1].reshape(sizes[idx], sizes[idx + 1])
        b = layers[2 * idx + 1][1]
        weights.append((w, b))
    return rows["mu"], rows["sd"], weights


def forward(x, mu, sd, weights):
    a = (x - mu) / sd
    for idx, (w, b) in enumerate(weights):
        a = a @ w + b
        if idx < len(weights) - 1:
            a = np.clip(a, 0, 1)
    return a[..., 0]


def interval(lo, hi, mu, sd, weights):
    lo = (lo - mu) / sd
    hi = (hi - mu) / sd
    for idx, (w, b) in enumerate(weights):
        center = (lo + hi) / 2 @ w + b
        radius = (hi - lo) / 2 @ np.abs(w)
        lo, hi = center - radius, center + radius
        if idx < len(weights) - 1:
            lo, hi = np.clip(lo, 0, 1), np.clip(hi, 0, 1)
    return hi[..., 0]


def main():
    mu, sd, weights = load_net(sys.argv[1])
    pos_rows, cand = f.load(sys.argv[2:])
    d = f.build(pos_rows, cand)
    x = d["groups"]["context"].astype(float)
    pid, npos = d["pid"], d["npos"]
    keys = sorted({c[0] for c in cand})
    corr = forward(x, mu, sd, weights)
    last_w, last_b = weights[-1]
    global_bound = last_b[0] + np.maximum(last_w[:, 0], 0).sum()

    r_max = np.full(npos, -np.inf)
    np.maximum.at(r_max, pid, corr)
    lo = np.full((npos, x.shape[1]), np.inf)
    hi = np.full((npos, x.shape[1]), -np.inf)
    np.minimum.at(lo, pid, x)
    np.maximum.at(hi, pid, x)
    rack = np.stack([pos_rows[k]["rack"] for k in keys])
    rack_size = rack.sum(1)
    rack_vowels = rack[:, f.VOWELS].sum(1)
    bag = np.array([pos_rows[k]["bag"] for k in keys], dtype=float)
    margin = np.array([pos_rows[k]["margin"] for k in keys])
    board = np.array([pos_rows[k]["board"] for k in keys], dtype=float)
    max_score = hi[:, 0]
    max_tiles = np.minimum(rack_size, 7)
    lo[:, 0], hi[:, 0] = 0, max_score
    lo[:, 1], hi[:, 1] = 0, max_tiles
    lo[:, 5], hi[:, 5] = bag - max_tiles, bag
    lo[:, 6], hi[:, 6] = margin, margin + max_score
    lo[:, 7], hi[:, 7] = board, board + max_tiles
    lo[:, 8], hi[:, 8] = rack_size - max_tiles, rack_size
    lo[:, 9], hi[:, 9] = 0, rack_vowels
    lo[:, 10], hi[:, 10] = 0, rack[:, 0]
    ibp = interval(lo, hi, mu, sd, weights)

    print(f"positions {npos}; global bound {global_bound:.2f} pts")
    print("bag      n    best correction   global slack   interval slack"
          "   p95 / p99 of best (lossy)")
    print("               mean   p90         median          median  p90")
    for lo_bag, hi_bag in ((8, 21), (22, 35), (36, 50), (51, 65), (66, 100)):
        m = (bag >= lo_bag) & (bag <= hi_bag)
        if not m.any():
            continue
        slack_g = global_bound - r_max[m]
        slack_i = ibp[m] - r_max[m]
        print(f"{lo_bag:3d}-{hi_bag:3d} {m.sum():5d}  {r_max[m].mean():6.2f} "
              f"{np.quantile(r_max[m], 0.9):6.2f}      {np.median(slack_g):6.2f}"
              f"          {np.median(slack_i):6.2f} "
              f"{np.quantile(slack_i, 0.9):5.2f}      "
              f"{np.quantile(r_max[m], 0.95):5.2f} / "
              f"{np.quantile(r_max[m], 0.99):5.2f}")
    print(f"interval >= best everywhere: {(ibp >= r_max - 1e-9).all()}")


if __name__ == "__main__":
    main()
