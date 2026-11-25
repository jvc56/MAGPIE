#!/usr/bin/env python3
"""Research only (lab/eqnet): hand-built placement terms on top of static
equity (PAT and pool shift on) and on top of the equity net. Each term is a
fixed formula; a ridge fit on centered residuals gives its weight, and
held-out regret against the sim's best says whether it helps.

Usage: eqnet_placement.py data.txt (written with the B group)
"""
import sys

import numpy as np

import eqnet_fit as f

BLANK, LETTER_S = 0, 19


def main():
    pos_rows, cand = f.load(sys.argv[1:])
    d = f.build(pos_rows, cand)
    ctx, bingo = d["groups"]["context"], d["groups"]["bingo"]
    unseen = d["groups"]["unseen"]
    score, tiles, klv, other = ctx[:, 0], ctx[:, 1], ctx[:, 2], ctx[:, 3]
    bag = ctx[:, 4]
    bag_after = bag - tiles
    shift = bingo[:, 0]
    before, after = bingo[:, 1:7], bingo[:, 7:13]
    delta = after - before
    pat = other - shift
    power = unseen[:, BLANK] + unseen[:, LETTER_S]
    open_bag = (bag_after >= 7).astype(np.float32)
    terms = {
        # PAT by the bag after the move.
        "pat*bag_after/bag": pat * bag_after / np.maximum(bag, 1),
        "pat*[bag_after<7]": pat * (bag_after < 7),
        "pat*[bag_after<14]": pat * (bag_after < 14),
        "pat*tiles": pat * tiles,
        # Bingo windows opened (+) or closed (-) by the move.
        "d 7-windows": delta[:, 0],
        "d 7-playability": delta[:, 1],
        "d 8-windows": delta[:, 2],
        "d 8-playability": delta[:, 3],
        "d lanes": delta[:, 4],
        "d playability*wordmult": delta[:, 5],
        "d playability*power": (delta[:, 1] + delta[:, 3]) * power,
        "d playability*open bag": (delta[:, 1] + delta[:, 3]) * open_bag,
        "after lanes==0": (after[:, 4] == 0).astype(np.float32),
        "after lanes<=2": (after[:, 4] <= 2).astype(np.float32),
    }
    groups = {
        "pat by bag_after": [k for k in terms if k.startswith("pat")],
        "bingo windows": [k for k in terms if not k.startswith("pat")],
    }
    groups["both"] = list(terms)

    pid, sim, static = d["pid"], d["sim"], d["static"]
    target = sim - static
    games = np.unique(d["game"])
    rng = np.random.default_rng(1)
    test_games = set(rng.choice(games, size=len(games) // 5, replace=False))
    te = np.array([g in test_games for g in d["game"]])
    tr = ~te

    def remap(mask):
        uniq, new = np.unique(pid[mask], return_inverse=True)
        return new, len(uniq)

    pid_tr, npos_tr = remap(tr)
    pid_te, npos_te = remap(te)
    y_tr = f.center(target[tr], pid_tr, npos_tr)
    base = f.evaluate(pid_te, sim[te], static[te], npos_te)
    print(f"positions {d['npos']} test {npos_te}  static regret "
          f"{base.mean():.3f}  PAT term mean {pat.mean():.2f}")

    def report(name, pred_te, ref=base):
        reg = f.evaluate(pid_te, sim[te], static[te] + pred_te, npos_te)
        diff = reg - ref
        se = diff.std(ddof=1) / np.sqrt(len(diff))
        print(f"{name:34s} regret {reg.mean():6.3f}  vs ref "
              f"{diff.mean():+6.3f} +/- {1.96 * se:.3f}")
        return reg

    def ridge_fit(x, lam=10.0, show=None):
        xc_tr = f.center_cols(x[tr], pid_tr, npos_tr)
        xc_te = f.center_cols(x[te], pid_te, npos_te)
        mu, sd = xc_tr.mean(0), xc_tr.std(0) + 1e-6
        a = (xc_tr - mu) / sd
        w = np.linalg.solve(a.T @ a + lam * np.eye(a.shape[1]), a.T @ y_tr)
        if show:
            for name, weight, scale in zip(show, w, sd):
                print(f"    {name:28s} {weight / scale:+.4f} per unit")
        return ((xc_te - mu) / sd) @ w

    print("-- linear terms on static")
    for gname, keys in groups.items():
        x = np.stack([terms[k] for k in keys], 1).astype(np.float32)
        report(gname, ridge_fit(x, show=keys if gname != "both" else None))
    print("-- the net, then the net plus the terms as inputs")
    net = f.mlp(ctx[tr], target[tr], pid_tr, npos_tr, ctx[te])
    net_reg = report("context net", net)
    for gname, keys in groups.items():
        x = np.hstack([ctx, np.stack([terms[k] for k in keys], 1)]).astype(
            np.float32)
        report(f"net + {gname} (vs net)",
               f.mlp(x[tr], target[tr], pid_tr, npos_tr, x[te]), net_reg)


if __name__ == "__main__":
    main()
