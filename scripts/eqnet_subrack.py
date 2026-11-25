#!/usr/bin/env python3
"""Research only (lab/eqnet): how much of the equity net's gain needs the
move's placement? Fits nets whose inputs depend only on the position and the
leave (so movegen could fold them into the per-position leave table) and
compares them with the full context net.

Usage: eqnet_subrack.py data.txt [data2.txt ...]
"""
import sys

import numpy as np

import eqnet_fit as f

# CSW24 machine letters: 0 blank, 1..26 A..Z.
SCORES = np.array([0, 1, 3, 3, 2, 1, 4, 2, 4, 1, 8, 5, 1, 3, 1, 1, 3, 10, 1,
                   1, 1, 1, 4, 4, 8, 4, 10], dtype=np.float32)
CLUNKERS = [17, 10, 26, 24, 22, 23]  # Q J Z X V W
VOWELS = f.VOWELS
LETTER_U, LETTER_Q = 21, 17


def main():
    paths = sys.argv[1:]
    pos_rows, cand = f.load(paths)
    d = f.build(pos_rows, cand)
    ctx = d["groups"]["context"]
    leave = d["groups"]["leave"]
    unseen = d["groups"]["unseen"]
    # ctx columns: score tiles klv other bag bag_after margin_after
    # board_after leave_size vowels blanks unseen unseen_vowel_share
    bag, tiles = ctx[:, 4], ctx[:, 1]
    bag_after = bag - tiles
    leave_size = ctx[:, 8]
    vowel_share = ctx[:, 12]
    draws = np.minimum(7 - leave_size, np.maximum(bag, 0))
    extra = np.stack([
        leave @ SCORES,                                  # leave face points
        leave[:, CLUNKERS].sum(1),                       # clunkers kept
        (bag_after < 7).astype(np.float32),              # no exchange next
        ctx[:, 9] + draws * vowel_share,                 # expected vowels
        draws * vowel_share * (1 - vowel_share),         # draw vowel var
        (leave > 1).sum(1).astype(np.float32),           # duplicated letters
        (unseen[:, LETTER_Q] > 0) * leave[:, LETTER_U],  # U kept, Q unseen
        np.minimum(bag, 40),                             # capped bag
    ], 1).astype(np.float32)
    # Inputs that use only the position and the leave: drop score (0) and
    # the PAT/other term (3); the margin after the move needs the score, so
    # keep the margin before it.
    pos_leave = np.stack([ctx[:, 1], ctx[:, 2], ctx[:, 4], ctx[:, 5],
                          ctx[:, 6] - ctx[:, 0], ctx[:, 7], ctx[:, 8],
                          ctx[:, 9], ctx[:, 10], ctx[:, 11], ctx[:, 12]], 1)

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
    base = f.evaluate(pid_te, sim[te], static[te], npos_te)
    late = ctx[te, 4] <= 40
    late_pos = np.zeros(npos_te, bool)
    late_pos[pid_te[late]] = True

    def report(name, pred_te):
        reg = f.evaluate(pid_te, sim[te], static[te] + pred_te, npos_te)
        diff = reg - base
        se = diff.std(ddof=1) / np.sqrt(len(diff))
        print(f"{name:30s} regret {reg.mean():6.3f}  vs static "
              f"{diff.mean():+6.3f} +/- {1.96 * se:.3f}  "
              f"(bag<=40 {diff[late_pos].mean():+6.3f}, "
              f">40 {diff[~late_pos].mean():+6.3f})")

    print(f"positions {d['npos']} test {npos_te} "
          f"(bag<=40: {late_pos.sum()})")
    report("static", np.zeros(te.sum()))
    sets = {
        "context (current net)": ctx,
        "position+leave": pos_leave,
        "position+leave+extra": np.hstack([pos_leave, extra]),
        "position+leave+extra+letters": np.hstack([pos_leave, extra, leave]),
        "context+extra": np.hstack([ctx, extra]),
    }
    for name, x in sets.items():
        x = x.astype(np.float32)
        report(name, f.mlp(x[tr], target[tr], pid_tr, npos_tr, x[te]))


if __name__ == "__main__":
    main()
