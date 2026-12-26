#!/usr/bin/env python3
"""Turns the output of `magpie_test pcoracle` into gains with standard errors.

Every arm is compared with a base arm at each position: the judge's value of the
arm's play less that of the base's, or 0 where they chose the same play. The
positions are the independent units, so where several times are taken together
(--pool) each position's gains are averaged first.

    summarize_pcoracle.py --base today --ts 16 --bags 1-2,3-4 run*.log
    summarize_pcoracle.py --base today --pool 240,600 --metric win run*.log
    summarize_pcoracle.py --selftest

A gain of an arm over the base passes when it is at least --bar standard errors
and at least --changed positions gave a different result.
"""

import argparse
import collections
import math
import random
import re
import sys


# The judges of a pre-endgame test (--preendgame): a complete solve decides alone
# with one tile in the bag, and two judges count equally above that.
PREENDGAME = "preendgame"


def parse_fields(text):
    return dict(field.split("=", 1) for field in text.split() if "=" in field)


class Position:
    def __init__(self, line):
        sections = line.strip().split(" | ")
        self.fields = parse_fields(sections[0])
        self.index = int(self.fields["index"])
        self.bag = int(self.fields["bag"])
        # (arm, thread-seconds, prior) -> fields; judge -> play -> fields.
        self.choices = {}
        self.judges = collections.defaultdict(dict)
        # What recorded sims would have picked by their stopping rule (PCO_STOPS).
        self.stops = []
        for section in sections[1:]:
            fields = parse_fields(section)
            if "judge" in fields:
                self.judges[fields["judge"]][int(fields["play"])] = fields
            elif "stop" in fields:
                self.stops.append(fields)
            elif "arm" in fields:
                key = (fields["arm"], float(fields["ts"]), float(fields["prior"]))
                self.choices[key] = fields

    def inference_share(self, ts):
        """The share of a move of ts that the inference was predicted to take."""
        predicted = [
            float(fields.get("predicted", 0))
            for (_, choice_ts, _), fields in self.choices.items()
            if choice_ts == ts
        ]
        return max(predicted, default=0.0) / ts

    def gain(self, arm, base, ts, metric, judges, base_ts=None):
        """The mean over the judges of the arm's gain, or None if unknown."""
        chosen = self.choices.get((arm, ts, 0.0))
        reference = self.choices.get((base, base_ts or ts, 0.0))
        if chosen is None or reference is None:
            return None
        if chosen["play"] == reference["play"]:
            return 0.0
        if judges == PREENDGAME:
            judges = ["solve"] if self.bag == 1 else ["solve", "playout"]
        present = [name for name in judges or self.judges if name in self.judges]
        if not present:
            return None
        gains = []
        for name in present:
            values = self.judges[name]
            play = values[int(chosen["play"])]
            other = values[int(reference["play"])]
            if play["known"] != "1" or other["known"] != "1":
                return None
            gains.append(float(play[metric]) - float(other[metric]))
        mean = sum(gains) / len(gains)
        return None if math.isnan(mean) else mean


def read_positions(paths):
    positions = {}
    skipped = []
    for path in paths:
        with open(path, encoding="utf-8") as log:
            for line in log:
                if line.startswith("PCO index="):
                    position = Position(line)
                    if position.index in positions:
                        sys.exit(f"{path}: position {position.index} twice")
                    positions[position.index] = position
                elif line.startswith("PCOSKIP"):
                    skipped.append(int(parse_fields(line)["bag"]))
    return list(positions.values()), skipped


Result = collections.namedtuple("Result", "mean error positions changed unknown")


def summarize(gains):
    known = [gain for gain in gains if gain is not None]
    count = len(known)
    if count < 2:
        return Result(math.nan, math.nan, count, 0, len(gains) - count)
    mean = sum(known) / count
    variance = sum((gain - mean) ** 2 for gain in known) / (count - 1)
    changed = sum(1 for gain in known if gain != 0.0)
    return Result(
        mean, math.sqrt(variance / count), count, changed, len(gains) - count
    )


def pooled_gain(position, arm, base, times, metric, judges):
    gains = [position.gain(arm, base, ts, metric, judges) for ts in times]
    known = [gain for gain in gains if gain is not None]
    return sum(known) / len(known) if known else None


def compare(positions, arm, base, times, metric, judges):
    applicable = [
        position
        for position in positions
        if any((arm, ts, 0.0) in position.choices for ts in times)
    ]
    return summarize(
        [
            pooled_gain(position, arm, base, times, metric, judges)
            for position in applicable
        ]
    )


def verdict(result, bar, changed):
    if result.positions < 2 or not result.error > 0:
        return ""
    ratio = result.mean / result.error
    if ratio >= bar and result.changed >= changed:
        return "GAIN"
    if ratio <= -bar and result.changed >= changed:
        return "LOSS"
    return ""


def format_result(result, bar, changed):
    ratio = result.mean / result.error if result.error else 0.0
    return (
        f"{100 * result.mean:+7.3f} +- {100 * result.error:.3f}  "
        f"{ratio:+5.1f} se  n={result.positions} changed={result.changed}"
        + (f" unknown={result.unknown}" if result.unknown else "")
        + f"  {verdict(result, bar, changed)}"
    )


def parse_ranges(text):
    ranges = []
    for part in text.split(","):
        ends = part.split("-")
        ranges.append((int(ends[0]), int(ends[-1])))
    return ranges


def split_by_share(positions, times, edges):
    """(label, positions) for the predicted shares between each pair of edges."""
    ends = [float(edge) for edge in edges.split(",")] if edges else []
    if not ends:
        return [("", positions)]
    # Where several times are taken together the shortest sets the share.
    shares = [(position.inference_share(min(times)), position) for position in positions]
    lows = [-math.inf] + ends
    highs = ends + [math.inf]
    return [
        (
            f"share {max(low, 0):g}-{high:g} ",
            [position for share, position in shares if low < share <= high],
        )
        for low, high in zip(lows, highs)
    ]


def most_likely_share(changed, count, confidence=0.95):
    """The largest share that gives this few changes with a chance over 5%."""
    low, high = 0.0, 1.0
    for _ in range(60):
        share = (low + high) / 2
        chance = sum(
            math.comb(count, k) * share**k * (1 - share) ** (count - k)
            for k in range(changed + 1)
        )
        low, high = (share, high) if chance > 1 - confidence else (low, share)
    return high


def stopped_loss(positions, stop, metric, change_cost):
    """(stops, changed picks, mean loss a stop, its error, the most it may be):
    the upper end of the one-sided 95% range, or with under 10 changes the most
    often that picks could change times change_cost."""
    losses = []
    changed = 0
    for position in positions:
        for fields in position.stops:
            # One at the last look, as the slice ends, saves nothing.
            if (
                fields["stop"] != stop
                or not 0 < float(fields["at"]) < 0.975 * float(fields["ts"])
            ):
                continue
            final = position.choices[(fields["by"], float(fields["ts"]), 0.0)]["play"]
            loss = 0.0
            if final != fields["play"]:
                changed += 1
                values = position.judges["sim"]
                loss = float(values[int(final)][metric]) - float(
                    values[int(fields["play"])][metric]
                )
            losses.append(loss)
    result = summarize(losses)
    if changed < 10:
        most = most_likely_share(changed, max(len(losses), 1)) * change_cost
    else:
        most = result.mean + 1.645 * result.error
    return len(losses), changed, result.mean, result.error, most


def report_stops(positions, options):
    metric = {"win": "jwin", "value": "jvalue", "spread": "jspread"}[options.metric]
    costs = [float(cost) / 100 for cost in options.stopped.split(",")]
    for stop in sorted({fields["stop"] for p in positions for fields in p.stops}):
        for (low, high), cost in zip(parse_ranges(options.bags or "5-12,13-86"), costs):
            chosen = [p for p in positions if low <= p.bag <= high]
            count, changed, mean, error, most = stopped_loss(chosen, stop, metric, cost)
            print(
                f"stop {stop} bag {low}-{high}: {count} of {len(chosen)} stopped,"
                f" {changed} picks changed, {100 * mean:.4f} +- {100 * error:.4f}"
                f" lost a stop, at most {100 * most:.4f}"
            )


def count_turns(paths, stages):
    """How often a side has a turn in each range of bags in a game (PCO_GAMES).
    With an empty bag only its first turn counts, as only that was judged."""
    sides = set()
    counts = [0] * len(stages)
    with_empty_bag = set()
    for path in paths:
        with open(path, encoding="utf-8") as log:
            for line in log:
                if not line.startswith("PCOTURN"):
                    continue
                fields = parse_fields(line)
                side = (fields["game"], fields["player"])
                sides.add(side)
                bag = int(fields["bag"])
                if bag == 0:
                    if side in with_empty_bag:
                        continue
                    with_empty_bag.add(side)
                for stage, (low, high) in enumerate(stages):
                    counts[stage] += low <= bag <= high
    return [count / len(sides) for count in counts]


def total_gain(parts):
    """The gain a side and game, from (turns a game, share of the positions that
    were close, how many were looked at, Result among the close ones)."""
    mean = 0.0
    variance = 0.0
    for turns, share, looked_at, result in parts:
        mean += turns * share * result.mean
        variance += turns**2 * (
            (share * result.error) ** 2
            + result.mean**2 * share * (1 - share) / looked_at
        )
    return mean, math.sqrt(variance)


def report_total(positions, skipped_bags, options):
    """A whole game's gain: each stage's gain a turn times its turns a game."""
    stages = parse_ranges(options.bags or "0,1-4,5-8,9-86")
    turns = count_turns(options.turns.split(","), stages)
    metric = {"win": "jwin", "value": "jvalue", "spread": "jspread"}[options.metric]
    keys = {(arm, ts) for p in positions for (arm, ts, prior) in p.choices if prior == 0}
    times = sorted({ts for _, ts in keys})
    if options.ts or options.pool:
        times = [float(ts) for ts in (options.ts or options.pool).split(",")]
    groups = [[ts] for ts in times] + ([times] if len(times) > 1 else [])
    for arm in sorted({arm for arm, _ in keys} - {options.base}):
        for group in groups:
            if not any((arm, ts) in keys for ts in group):
                continue
            parts = []
            for turns_a_game, (low, high) in zip(turns, stages):
                chosen = [p for p in positions if low <= p.bag <= high]
                judges = PREENDGAME if 1 <= low and high <= 4 else None
                result = compare(chosen, arm, options.base, group, metric, judges)
                if result.positions < 2:
                    sys.exit(f"no positions of {arm} at bags {low}-{high}")
                skipped = sum(low <= bag <= high for bag in skipped_bags)
                looked_at = len(chosen) + skipped
                parts.append((turns_a_game, len(chosen) / looked_at, looked_at, result))
                print(
                    f"  bag {low}-{high}: {turns_a_game:.2f} turns a game,"
                    f" {100 * parts[-1][1]:.0f}% close, "
                    + format_result(result, options.bar, options.changed)
                )
            mean, error = total_gain(parts)
            print(
                f"{arm} at {' and '.join(f'{ts:g}' for ts in group)}:"
                f" {100 * mean:+.3f} +- {100 * error:.3f} a side and game,"
                f" {mean / error if error else 0:+.1f} se"
            )


def report(positions, options):
    judges = options.judges.split(",") if options.judges else None
    if options.preendgame:
        judges = PREENDGAME
    arms = []
    times = set()
    judge_names = set()
    for position in positions:
        judge_names.update(position.judges)
        for arm, ts, prior in position.choices:
            if prior == 0.0:
                times.add(ts)
                if arm not in arms:
                    arms.append(arm)
    if options.base not in arms:
        sys.exit(f"no arm named {options.base}; there are {', '.join(arms)}")
    wanted = [float(ts) for ts in options.ts.split(",")] if options.ts else sorted(times)
    groups = [(f"{ts:g} ts", [ts]) for ts in wanted]
    if options.pool:
        pool = [float(ts) for ts in options.pool.split(",")]
        groups = [(" and ".join(f"{ts:g}" for ts in pool) + " ts", pool)]
    metric = {"win": "jwin", "value": "jvalue", "spread": "jspread"}[options.metric]
    bags = parse_ranges(options.bags) if options.bags else [(0, 100)]
    for low, high in bags:
        in_bags = [p for p in positions if low <= p.bag <= high]
        for share_label, chosen, label, group in (
            (share_label, chosen, label, group)
            for label, group in groups
            for share_label, chosen in split_by_share(in_bags, group, options.shares)
        ):
            for arm in arms:
                if arm == options.base:
                    continue
                result = compare(chosen, arm, options.base, group, metric, judges)
                if result.positions + result.unknown == 0:
                    continue
                print(
                    f"bag {low}-{high}  {share_label}{label:14} {arm:24} "
                    + format_result(result, options.bar, options.changed)
                )
                if options.each_judge:
                    for name in sorted(judge_names):
                        single = compare(
                            chosen, arm, options.base, group, metric, [name]
                        )
                        print(
                            f"    {name:10} "
                            + format_result(single, options.bar, options.changed)
                        )


def selftest():
    """Made-up results with known answers."""
    generator = random.Random(1)
    lines = []
    for index in range(4000):
        # arm b makes another play in half of the positions, worth 0.04 more on
        # average by one judge and 0.02 by the other; arm c always plays as a.
        differs = index % 2 == 0
        gain = 0.04 + generator.gauss(0, 0.2)
        lines.append(
            f"PCO index={index} bag={index % 4 + 1} cgp=x"
            " | arm=a ts=4 prior=0 play=0 eval=sim | arm=a ts=16 prior=0 play=0"
            f" | arm=b ts=4 prior=0 play={int(differs)} | arm=b ts=16 prior=0 play=0"
            " | arm=c ts=4 prior=0 play=0"
            + (
                f" | judge=x play=0 known=1 jwin=0.5 jvalue=nan"
                f" | judge=x play=1 known=1 jwin={0.5 + gain} jvalue=nan"
                f" | judge=y play=0 known=1 jwin=0.5 jvalue=0.5"
                f" | judge=y play=1 known=1 jwin={0.52 + gain - 0.04} jvalue=0.6"
                if differs
                else ""
            )
        )
    positions = [Position(line) for line in lines]
    both = compare(positions, "b", "a", [4.0], "jwin", None)
    # Half of the positions gain 0.03 with a deviation of 0.2.
    expected_error = math.sqrt((0.5 * (0.04 + 0.0009) - 0.015**2) / 4000)
    assert abs(both.mean - 0.015) < 3 * expected_error, both
    assert abs(both.error / expected_error - 1) < 0.1, (both, expected_error)
    assert both.positions == 4000 and both.changed == 2000
    only_x = compare(positions, "b", "a", [4.0], "jwin", ["x"])
    only_y = compare(positions, "b", "a", [4.0], "jwin", ["y"])
    assert abs(only_x.mean - only_y.mean - 0.01) < 1e-9
    # With one tile in the bag only the solve counts, and above that both do.
    solved = [
        Position(line.replace("judge=x", "judge=solve").replace("judge=y", "judge=playout"))
        for line in lines
    ]
    for bag, names in ((1, ["solve"]), (3, ["solve", "playout"])):
        at_bag = [position for position in solved if position.bag == bag]
        assert compare(at_bag, "b", "a", [4.0], "jwin", PREENDGAME) == compare(
            at_bag, "b", "a", [4.0], "jwin", names
        )
    # Taken with a time at which nothing changes, the gain halves, and so does
    # its error: the positions are still the units.
    pooled = compare(positions, "b", "a", [4.0, 16.0], "jwin", None)
    assert abs(pooled.mean - both.mean / 2) < 1e-12
    assert abs(pooled.error - both.error / 2) < 1e-12
    same = compare(positions, "c", "a", [4.0], "jwin", None)
    assert same.mean == 0 and same.changed == 0 and verdict(same, 2.5, 10) == ""
    # A judge that does not know a metric leaves the position out.
    unknown = compare(positions, "b", "a", [4.0], "jvalue", ["x"])
    assert unknown.unknown == 2000 and unknown.positions == 2000
    assert verdict(both, 2.5, 10) == "GAIN"
    assert verdict(Result(0.1, 0.01, 100, 9, 0), 2.5, 10) == ""
    assert verdict(Result(-0.1, 0.01, 100, 10, 0), 2.5, 10) == "LOSS"
    inferring = [
        Position(f"PCO index={index} bag=9 | arm=a ts=4 prior=0 play=0 predicted={index}")
        for index in range(5)
    ]
    assert [
        [position.index for position in chosen]
        for _, chosen in split_by_share(inferring, [4.0], "0.25,0.5")
    ] == [[0, 1], [2], [3, 4]]
    # No change in 300 stops: at most 1% change. One of two sims stops, and
    # every second stop costs 0.02.
    assert abs(most_likely_share(0, 300) - 0.00994) < 1e-4
    stopping = [
        Position(
            f"PCO index={index} bag=9 | arm=a ts=4 prior=0 play=0"
            f" | stop=10 by=a ts=4 decided=0 at={index % 2} play={index % 4 // 2}"
            " | judge=sim play=0 known=1 jwin=0.5 | judge=sim play=1 known=1 jwin=0.48"
        )
        for index in range(400)
    ]
    count, changed, mean, error, most = stopped_loss(stopping, "10", "jwin", 0.01)
    assert (count, changed) == (200, 100) and abs(mean - 0.01) < 1e-12
    assert abs(error - 0.01 / math.sqrt(199)) < 1e-9 and most > mean
    # Two stages: 2 turns that gain 0.01 where close, half the time, and 10
    # turns that gain 0.002.
    mean, error = total_gain(
        [
            (2.0, 0.5, 100, Result(0.01, 0.004, 50, 20, 0)),
            (10.0, 1.0, 100, Result(0.002, 0.001, 100, 20, 0)),
        ]
    )
    assert abs(mean - 0.03) < 1e-12
    assert abs(error - math.sqrt(0.004**2 + 0.001**2 + 0.01**2)) < 1e-12
    assert parse_ranges("1-2,5") == [(1, 2), (5, 5)]
    assert not re.search("nan", format_result(both, 2.5, 10))
    print("selftest passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("logs", nargs="*")
    parser.add_argument("--base", default="today")
    parser.add_argument("--metric", default="value", choices=["win", "value", "spread"])
    parser.add_argument("--judges", help="average these only (default: all)")
    parser.add_argument(
        "--preendgame",
        action="store_true",
        help="judge bag 1 by the solve alone, and more by the solve and playouts",
    )
    parser.add_argument("--each-judge", action="store_true")
    parser.add_argument("--ts", help="these thread-seconds only")
    parser.add_argument("--pool", help="average each position over these")
    parser.add_argument("--bags", help="such as 1-2,3-4")
    parser.add_argument(
        "--shares",
        help="split by the share of the move the inference was predicted to take,"
        " at these edges, such as 0.25,0.5",
    )
    parser.add_argument(
        "--turns",
        help="logs of whole games (PCO_GAMES), separated by commas: gives the gain"
        " a side and game, from each stage's gain and how often it comes up",
    )
    parser.add_argument(
        "--stopped",
        help="the loss a stop by the stopping rule (PCO_STOPS); give the mean cost of a"
        " changed pick in points of 100 for each range of bags, such as 0.3,0.2",
    )
    parser.add_argument("--bar", type=float, default=2.5)
    parser.add_argument("--changed", type=int, default=10)
    parser.add_argument("--selftest", action="store_true")
    options = parser.parse_args()
    if options.selftest:
        selftest()
        return
    positions, skipped = read_positions(options.logs)
    print(f"{len(positions)} positions, {len(skipped)} skipped as not close")
    if options.stopped:
        report_stops(positions, options)
        return
    if options.turns:
        report_total(positions, skipped, options)
        return
    report(positions, options)


if __name__ == "__main__":
    main()
