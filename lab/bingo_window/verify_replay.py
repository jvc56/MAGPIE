#!/usr/bin/env python3
"""Checks a replay's feature files (README section G) against the snapshot of
the leaf-headroom dumps they were replayed from.

usage: verify_replay.py SNAP_DIR FEATURE_DIR [VERIFIED_DIR] [--weights FILE]

For every position of SNAP_DIR/f_*.txt, the same-named feature file must have
  - a q line whose bag and margin are the P line's;
  - one x line for each e line, in the same order, with the same move, the
    same static equity to three decimals and the same net correction to four;
  - an x or y line with is_scored 1 for exactly the moves of the C lines
    that have playout values, with the C line's score.
It also checks each x and y line against itself: the number of inputs the h
line gives, and inputs 0 (score), 1 (tiles played), 4 (bag) and 5 (bag after
the move) against the line's own columns and the q line. With --weights (the
net's weights file; needs numpy), it also evaluates the net on each line's
inputs and compares the result with the line's correction, to 0.001.

Prints the counts by file and in total and exits 1 if anything fails. With
VERIFIED_DIR, writes there each feature file with only the positions that
verify.
"""
import glob, os, sys
from collections import defaultdict

args = sys.argv[1:]
weights_path = None
if "--weights" in args:
    at = args.index("--weights")
    weights_path = args[at + 1]
    del args[at:at + 2]
snap_dir, feature_dir = args[0], args[1]
verified_dir = args[2] if len(args) > 2 else None
if verified_dir:
    os.makedirs(verified_dir, exist_ok=True)


def load_net(path):
    """The rerank net as eqnet.c evaluates it: inputs normalized by mu and sd,
    two hidden layers clipped to [0, 1], the first output."""
    import numpy as np
    rows = {}
    order = []
    with open(path) as source:
        for line in source:
            t = line.split()
            if t:
                order.append(t[0])
                rows.setdefault(t[0], []).append(np.array([float(v) for v in t[1:]]))
    num_inputs, hidden1, hidden2, outputs = (int(v) for v in rows["sizes"][0])
    w1 = rows["w"][0].reshape(num_inputs, hidden1)
    w2 = rows["w"][1].reshape(hidden1, hidden2)
    w3 = rows["w"][2].reshape(hidden2, outputs)[:, 0]
    b1, b2, b3 = rows["b"][0], rows["b"][1], rows["b"][2][0]
    mu, sd = rows["mu"][0], rows["sd"][0]

    def evaluate(inputs):
        layer1 = np.clip(((np.array(inputs) - mu) / sd) @ w1 + b1, 0, 1)
        layer2 = np.clip(layer1 @ w2 + b2, 0, 1)
        return float(layer2 @ w3 + b3)
    return evaluate


net = load_net(weights_path) if weights_path else None


def read_snapshot(path):
    positions = defaultdict(lambda: {"e": [], "C": {}, "P": None})
    with open(path, errors="replace") as source:
        for line in source:
            line = line.rstrip("\n")
            if line.startswith("e "):
                _, pos, equity, correction, move = line.split(" ", 4)
                positions[int(pos)]["e"].append((equity, correction, move))
            elif line.startswith("P "):
                t = line.split()
                positions[int(t[1])]["P"] = (int(t[2]), int(t[3]), int(t[4]), int(t[5]), int(t[6]))
            elif line.startswith("C "):
                head = line.split(" V ", 1)
                _, pos, _, score, _, move = head[0].split(" ", 5)
                if len(head) > 1:
                    positions[int(pos)]["C"][move] = int(score)
    return positions


def read_features(path):
    positions = defaultdict(lambda: {"q": None, "x": [], "y": [], "lines": []})
    header = None
    with open(path) as source:
        for line in source:
            if line.startswith("h "):
                header = line
                continue
            t = line.rstrip("\n").split(" ")
            position = positions[int(t[1])]
            position["lines"].append(line)
            if t[0] == "q":
                position["q"] = t
            else:
                bar = t.index("|")
                position[t[0]].append((t[:bar], " ".join(t[bar + 1:])))
    return header, positions


totals = defaultdict(int)
failed = False
for snap_path in sorted(glob.glob(os.path.join(snap_dir, "f_*.txt"))):
    name = os.path.basename(snap_path)
    feature_path = os.path.join(feature_dir, name)
    snapshot = read_snapshot(snap_path)
    counts = defaultdict(int)
    if not os.path.exists(feature_path):
        print(f"{name}: no feature file")
        failed = True
        continue
    header, features = read_features(feature_path)
    num_inputs = int(header.split()[2])
    verified_lines = [header]
    for pos in sorted(snapshot):
        snap = snapshot[pos]
        counts["positions"] += 1
        feat = features.get(pos)
        if feat is None or feat["q"] is None:
            counts["positions not replayed"] += 1
            continue
        game, turn, bag, margin, count = snap["P"]
        q = feat["q"]
        ok = True
        if int(q[2]) != bag or int(q[3]) != margin:
            counts["positions with another bag or margin"] += 1
            ok = False
        if len(q) != 6 + 12:
            counts["q lines of the wrong length"] += 1
            ok = False
        if len(feat["x"]) != len(snap["e"]):
            counts["positions with missing x lines"] += 1
            ok = False
        scored_seen = set()
        for kind in ("x", "y"):
            for idx, (cols, move) in enumerate(feat[kind]):
                is_scored, score, tiles = int(cols[2]), int(cols[3]), int(cols[4])
                inputs = [float(v) for v in cols[7:]]
                counts[f"{kind} lines"] += 1
                line_ok = True
                if kind == "x" and idx < len(snap["e"]):
                    equity, correction, e_move = snap["e"][idx]
                    counts["e-line moves compared"] += 1
                    if move != e_move:
                        counts["moves differ"] += 1
                        line_ok = False
                    if f"{float(cols[5]):.3f}" != f"{float(equity):.3f}":
                        counts["static equities differ"] += 1
                        line_ok = False
                    if f"{float(cols[6]):.4f}" != f"{float(correction):.4f}":
                        counts["net corrections differ"] += 1
                        line_ok = False
                    if line_ok:
                        counts["e-line moves equal"] += 1
                if is_scored != (1 if move in snap["C"] else 0):
                    counts["is_scored wrong"] += 1
                    line_ok = False
                if is_scored and move in snap["C"]:
                    scored_seen.add(move)
                    if snap["C"][move] != score:
                        counts["scores differ from the C line"] += 1
                        line_ok = False
                if (len(inputs) != num_inputs or inputs[0] != score or inputs[1] != tiles
                        or inputs[4] != bag or inputs[5] != bag - tiles):
                    counts["inputs inconsistent"] += 1
                    line_ok = False
                if net is not None and move != "pass":
                    counts["corrections recomputed from the inputs"] += 1
                    if abs(net(inputs) - float(cols[6])) > 0.001:
                        counts["recomputed corrections differ"] += 1
                        line_ok = False
                ok = ok and line_ok
        counts["scored moves"] += len(snap["C"])
        counts["scored moves with a feature line"] += len(scored_seen)
        if scored_seen != set(snap["C"]):
            counts["positions with a scored move without a line"] += 1
            ok = False
        if ok:
            counts["positions verified"] += 1
            verified_lines.extend(feat["lines"])
        else:
            counts["positions NOT verified"] += 1
    extra = set(features) - set(snapshot)
    if extra:
        counts["feature positions not in the snapshot"] += len(extra)
    if verified_dir:
        with open(os.path.join(verified_dir, name), "w") as out:
            out.writelines(verified_lines)
    print(f"{name}: " + ", ".join(f"{key} {value}" for key, value in counts.items()))
    for key, value in counts.items():
        totals[key] += value
    if counts["positions verified"] != counts["positions"] or extra:
        failed = True
print("TOTAL: " + ", ".join(f"{key} {value}" for key, value in totals.items()))
print("FAILED" if failed else "ALL VERIFIED")
sys.exit(1 if failed else 0)
