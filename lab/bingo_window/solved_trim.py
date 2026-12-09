#!/usr/bin/env python3
"""Research only (README section F). Trim the label file of a stopped
eqnetdata process to its complete positions.

The process writes a position's rows (P, then C and D for each candidate),
flushes them, and only then writes that position's "eqnetdata: position" line
to its log. So the log's count of those lines is the number of positions
written in full; anything after them in the label file is cut, and the
header's positions= is set to the count. Trimming twice changes nothing.
Stop the process first.

Prints "<seed> <count>". Usage: solved_trim.py <dir> <seed>
(files <dir>/low_s<seed>.txt and <dir>/low_s<seed>.log)
"""
import os
import re
import sys

base, seed = sys.argv[1], sys.argv[2]
txt, log = f"{base}/low_s{seed}.txt", f"{base}/low_s{seed}.log"
done = sum(1 for line in open(log, errors="replace")
           if line.startswith("eqnetdata: position "))
out_lines, kept, trimmed = [], set(), 0
with open(txt) as handle:
    header = handle.readline()
    assert header.startswith("S ") and header.endswith("\n"), header[:80]
    for line in handle:
        if not line.endswith("\n"):
            trimmed += 1
            continue
        p = line.split(" ", 2)
        if p[0] in ("P", "C", "D") and int(p[1]) < done:
            out_lines.append(line)
            if p[0] == "P":
                kept.add(int(p[1]))
        else:
            trimmed += 1
assert kept == set(range(done)), (len(kept), done)
asked = int(re.search(r"positions=(\d+)", header).group(1))
if done != asked or trimmed:
    header = re.sub(r"positions=\d+", f"positions={done}", header, count=1)
    with open(txt + ".tmp", "w") as out:
        out.write(header)
        out.writelines(out_lines)
    os.replace(txt + ".tmp", txt)
print(seed, done, f"asked={asked} trimmed_lines={trimmed}", file=sys.stderr)
print(seed, done)
