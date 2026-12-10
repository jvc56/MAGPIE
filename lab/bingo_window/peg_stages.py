#!/usr/bin/env python3
"""How far the timed player's pre-endgame solves got (README section J).

usage: peg_stages.py DIR NAME [NAME ...]

Reads DIR/<NAME>.stages, the file an autoplay run wrote with
MAGPIE_PEG_STAGE_LOG (src/impl/play_chooser.c): one line a solve, with the
tiles in the bag, whether the solve was asked for the greedy seed alone, the
deepest stage its result comes from (0 is the greedy seed), whether the budget
cut that stage short, the candidates of the result, the solve's budget and the
time it took, in seconds.

For each name and number of tiles in the bag, over the solves that chose a
move (those asked for more than the greedy seed): the solves, the share whose
result comes from a stage after the seed, the mean deepest stage, the share
whose deepest stage the budget cut short, and the mean budget and time. A
solve whose result is the seed's has only greedy or top-K values, from as many
candidates as the budget reached.
"""
import sys
from collections import defaultdict


def load(path):
    by_bag = defaultdict(list)
    for line in open(path):
        fields = line.split()
        if len(fields) != 7:
            continue
        bag, greedy_only, stage, partial = (int(field) for field in fields[:4])
        if greedy_only:
            continue
        by_bag[bag].append((stage, partial, float(fields[5]), float(fields[6])))
    return by_bag


def describe(label, solves):
    count = len(solves)
    past_seed = sum(1 for solve in solves if solve[0] >= 1)
    return (f"{label}: {count} solves, past the seed {100 * past_seed / count:.1f}%, "
            f"mean deepest stage {sum(solve[0] for solve in solves) / count:.2f}, "
            f"cut in it {100 * sum(solve[1] for solve in solves) / count:.1f}%, "
            f"budget {sum(solve[2] for solve in solves) / count:.2f} s, "
            f"took {sum(solve[3] for solve in solves) / count:.2f} s")


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    run_dir = sys.argv[1]
    for name in sys.argv[2:]:
        by_bag = load(f"{run_dir}/{name}.stages")
        if not by_bag:
            print(f"{name}: no solves")
            continue
        for bag in sorted(by_bag, reverse=True):
            print(describe(f"{name} bag {bag}", by_bag[bag]))
        print(describe(f"{name} all", [solve for solves in by_bag.values()
                                       for solve in solves]))


if __name__ == "__main__":
    main()
