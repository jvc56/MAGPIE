#!/usr/bin/env python3
"""Research only (lab/eqnet): trains eqnet_fit.py's MLP on every position
of the given eqnetdata files, with one feature set, and saves its weights for
the eqnetgames test.

Usage: eqnet_train.py --set=context --save=weights.txt data.txt [...]
"""
import sys

import numpy as np

import eqnet_fit as f

SETS = {
    "context": ["context"],
    "context+leave+unseen": ["context", "leave", "unseen"],
    "hook": ["context", "hook"],
}


def main():
    feature_set = "context"
    save = None
    paths = []
    for arg in sys.argv[1:]:
        if arg.startswith("--set="):
            feature_set = arg.split("=", 1)[1]
        elif arg.startswith("--save="):
            save = arg.split("=", 1)[1]
        else:
            paths.append(arg)
    pos_rows, cand = f.load(paths)
    d = f.build(pos_rows, cand)
    x = np.hstack([d["groups"][part] for part in SETS[feature_set]])
    x = x.astype(np.float32)
    target = d["sim"] - d["static"]
    pred = f.mlp(x, target, d["pid"], d["npos"], x, save=save)
    print(f"trained {feature_set} on {d['npos']} positions, "
          f"{len(target)} candidates; prediction sd {pred.std():.3f}")


if __name__ == "__main__":
    main()
