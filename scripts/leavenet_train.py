#!/usr/bin/env python3
"""Research only (lab/eqnet): fit and save a leave net, a correction to the
leave values of a pool-shifted generation that depends only on the position
and the leave, so movegen adds it to the leave table once per position.

The inputs, in the weights file's order (src/ent/leave_net.h mirrors them):
  position: bag, margin, board tiles, unseen tiles, unseen vowel share,
            bag capped at 40
  leave:    tiles played, KLV leave value (no shift), leave size, vowels, blanks,
            no exchange next turn (bag after < 7), expected vowels after the
            draw, the draw's vowel variance, letters kept more than once
  letters:  the leave's count of each machine letter (27, CSW24)

Usage: leavenet_train.py [--save=weights.txt] [--hidden=32] data.txt ...
"""
import sys

import numpy as np

import eqnet_fit as f

NUM_LETTERS = 27


def features(d):
    ctx = d["groups"]["context"]
    leave = d["groups"]["leave"][:, :NUM_LETTERS]
    # ctx: score tiles klv other bag bag_after margin_after board_after
    #      leave_size vowels blanks unseen unseen_vowel_share
    score, tiles, klv = ctx[:, 0], ctx[:, 1], ctx[:, 2]
    bag = ctx[:, 4]
    leave_size, vowels, blanks = ctx[:, 8], ctx[:, 9], ctx[:, 10]
    share = ctx[:, 12]
    draws = np.minimum(7 - leave_size, bag)
    cols = [
        bag, ctx[:, 6] - score, ctx[:, 7] - tiles, ctx[:, 11], share,
        np.minimum(bag, 40),
        tiles, klv, leave_size, vowels, blanks,
        (bag - tiles < 7).astype(np.float32),
        vowels + draws * share,
        draws * share * (1 - share),
        (leave > 1).sum(1).astype(np.float32),
    ]
    return np.hstack([np.stack(cols, 1), leave]).astype(np.float32)


def main():
    save, hidden, hidden2, paths = None, 32, None, []
    for arg in sys.argv[1:]:
        if arg.startswith("--save="):
            save = arg.split("=", 1)[1]
        elif arg.startswith("--hidden="):
            hidden = int(arg.split("=", 1)[1])
        elif arg.startswith("--hidden2="):
            hidden2 = int(arg.split("=", 1)[1])
        else:
            paths.append(arg)
    if hidden2 is None:
        hidden2 = hidden
    pos_rows, cand = f.load(paths)
    d = f.build(pos_rows, cand)
    x = features(d)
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
    pred = f.mlp(x[tr], target[tr], pid_tr, npos_tr, x[te],
                 hidden=(hidden, hidden2))
    reg = f.evaluate(pid_te, sim[te], static[te] + pred, npos_te)
    diff = reg - base
    print(f"inputs {x.shape[1]} hidden {hidden}x{hidden2}: held-out regret "
          f"{reg.mean():.3f} vs static {base.mean():.3f}: "
          f"{diff.mean():+.3f} +/- {1.96 * diff.std(ddof=1) / np.sqrt(len(diff)):.3f}")
    if save:
        pid_all, npos_all = remap(np.ones(len(pid), bool))
        f.mlp(x, target, pid_all, npos_all, x[:1], hidden=(hidden, hidden2),
              save=save)
        print(f"saved {save} from all {npos_all} positions")


if __name__ == "__main__":
    main()
