#!/usr/bin/env python3
"""Snapshot leaf-headroom dump files (README section E) for the replay
(section G): copy each f_*.txt, cut back to its last complete position.

usage: snap_cut.py SRC_DIR DST_DIR

A position is complete when its P line and all "count" C lines are there, each
C line of a scored position (count > 1) with "V" and "W" lists of the same
length as every other in the file. Whatever follows the last complete
position (a partial position's k, e, s, P, K or C lines) is dropped. The
source files may still be growing: each is read once, and only that prefix is
used. Nothing is written to SRC_DIR.
"""
import glob, os, sys

src_dir, dst_dir = sys.argv[1], sys.argv[2]
os.makedirs(dst_dir, exist_ok=True)


def cut(data):
    """Returns (bytes to keep, positions kept, samples per C line)."""
    keep = 0
    positions = 0
    samples = None
    expected_pos = 0
    pending = None  # [position, count, C lines seen]
    offset = 0
    for line in data.splitlines(keepends=True):
        offset += len(line)
        if not line.endswith(b"\n"):
            break
        tokens = line.split()
        if not tokens:
            continue
        kind = tokens[0]
        if kind == b"P":
            if len(tokens) != 7 or int(tokens[1]) != expected_pos:
                break
            pending = [expected_pos, int(tokens[6]), 0]
        elif kind == b"C":
            if pending is None or int(tokens[1]) != pending[0] or int(tokens[2]) != pending[2]:
                break
            if pending[1] > 1:
                if b"V" not in tokens or b"W" not in tokens:
                    break
                v_at, w_at = tokens.index(b"V"), tokens.index(b"W")
                num_values, num_wins = w_at - v_at - 1, len(tokens) - w_at - 1
                if samples is None and num_values == num_wins:
                    samples = num_values
                if num_values != samples or num_wins != samples:
                    break
            pending[2] += 1
            if pending[2] == pending[1]:
                keep = offset
                positions += 1
                expected_pos += 1
                pending = None
        elif kind in (b"k", b"e", b"s", b"K"):
            if int(tokens[1]) != expected_pos:
                break
        else:
            break
    return keep, positions, samples


total = 0
for path in sorted(glob.glob(os.path.join(src_dir, "f_*.txt"))):
    with open(path, "rb") as source:
        data = source.read()
    keep, positions, samples = cut(data)
    name = os.path.basename(path)
    with open(os.path.join(dst_dir, name), "wb") as out:
        out.write(data[:keep])
    total += positions
    print(f"{name}: {positions} complete positions, {samples} samples a move, "
          f"kept {keep} of {len(data)} bytes")
print(f"total {total} positions")
