#!/usr/bin/env python3
"""Plays PlayChooser's clock rules through recorded games (needs numpy).

At each turn of a game the clock is split as play_chooser_split_clock splits it.
What the time then buys is looked up at a position recorded by `magpie_test
pcoracle` whose bag is like the turn's:

  --games      turns of whole games (PCO_GAMES)
  --sims       sims recorded with record= at 1, 4, 16 and 60 thread-seconds
  --solves     pre-endgames with the plays picked by PCO_AT's times, arms named
               today and nested
  --endgames   endgames at several times, arm named spread

The recorded positions are split in two halves. One chooses the rule, by its mean
over two clocks, and the other scores it. Losses are per player and game, against
the even split with no early stops.
"""

import argparse
import collections
import dataclasses
import itertools
import math
import sys

import numpy as np

from summarize_pcoracle import Position, parse_fields

METRICS = ("jwin", "jvalue", "jspread")
SLICES = (1.0, 4.0, 16.0, 60.0)
# Looks a slice, and in the longest recording of three slices.
LOOKS = 20
LAST = 3 * LOOKS
MARGINS = 3
CUTOFFS = (0.5, 1.0, 1.5, 2.0, 3.0)
LATE_SIM_MAX_BAG = 12
PEG_MAX_BAG = 4
SIM_BAGS = ((5, 8), (9, 12), (13, 30), (31, 60), (61, 86))
NESTING_SECONDS = {1: 2.0, 2: 2.0, 3: 120.0, 4: 120.0}
STOPS = ("never", "worse", "0.1", "0.25", "#637")
# The margin each stopping choice judges a move settled by.
STOP_MARGINS = {"never": 1, "worse": 0, "0.1": 1, "0.25": 2, "#637": 1}
SPLITS = {
    "even": (1.0, 1.0, 0.0),
    "sims 1.25": (1.25, 1.0, 0.0),
    "sims 1.5": (1.5, 1.0, 0.0),
    "pre-endgames 1.25": (1.0, 1.25, 0.0),
    "pre-endgames 1.5": (1.0, 1.5, 0.0),
    "endgame 5%": (1.0, 1.0, 0.05),
}
DECIDED = {
    "same": (False, 1.0),
    "margin 0.25": (True, 1.0),
    "half slice": (False, 0.5),
    "both": (True, 0.5),
}


@dataclasses.dataclass(frozen=True)
class Rule:
    stop: str = "never"
    decided: str = "same"
    slices: float = 1.0
    late_cutoff: int = 1
    cutoff: int = 1
    split: str = "even"
    # Sims stop early only with this many tiles in the bag or more.
    stop_min_bag: int = 0

    def __str__(self):
        runs = (
            f"up to {self.slices:g} slices, hard under {CUTOFFS[self.late_cutoff]:g}"
            f" at bags 5-12 and {CUTOFFS[self.cutoff]:g} above"
            if self.slices > 1
            else "never runs on"
        )
        stop = self.stop
        if self.stop_min_bag > 0:
            stop += f" from {self.stop_min_bag} tiles in the bag"
        return f"stop {stop}; decided {self.decided}; {runs}; split {self.split}"


EVEN = Rule()


@dataclasses.dataclass(frozen=True)
class Clock:
    name: str
    seconds: float
    threads: int = 1
    increment: float = 0.0
    # What a thread-second on this many threads is worth of one on one.
    worth: float = 1.0


CLOCKS = (
    Clock("1 min", 60),
    Clock("5 min", 300),
    Clock("5 s", 5),
    Clock("25 s", 25),
    Clock("25 min", 1500),
    Clock("1 min + 3 s a move", 60, increment=3.0),
    Clock("5 s x 8", 5, 8, worth=0.5),
    Clock("25 s x 8", 25, 8, worth=0.5),
    Clock("1 min x 8", 60, 8, worth=0.5),
    Clock("5 min x 8", 300, 8, worth=0.5),
    Clock("25 min x 8", 1500, 8, worth=0.5),
)
CHOOSING_CLOCKS = CLOCKS[:2]


def read_lines(paths, start):
    for path in paths:
        with open(path, encoding="utf-8") as log:
            for line in log:
                if line.startswith(start):
                    yield line


def value_of(position, play, metric, judges=None):
    """The judges' mean value of a play, or 0 if no other play was made."""
    if not position.judges:
        return 0.0
    names = judges or list(position.judges)
    values = [float(position.judges[name][play][metric]) for name in names]
    return sum(values) / len(values)


class Sims:
    """What each recorded sim would have played, and shown, at each look."""

    def __init__(self, lines):
        records = []
        for line in lines:
            traces = {}
            for section in line.strip().split(" | "):
                fields = parse_fields(section)
                if "trace" in fields:
                    traces[float(fields["ts"])] = fields
            if len(traces) == len(SLICES):
                records.append((Position(line), traces))
        count = len(records)
        shape = (count, len(SLICES), LAST + 1)
        self.bag = np.array([position.bag for position, _ in records], int)
        self.decided = np.zeros(count, bool)
        self.value = {metric: np.zeros(shape) for metric in METRICS}
        settled = np.zeros((MARGINS + 1,) + shape, bool)
        lead = np.zeros((MARGINS,) + shape)
        for row, (position, traces) in enumerate(records):
            delta_idx = 1 if position.bag <= LATE_SIM_MAX_BAG else 0
            log_delta = math.log((0.01, 0.001)[delta_idx])
            for column, slice_seconds in enumerate(SLICES):
                trace = traces[slice_seconds]
                self.decided[row] = trace["decided"] == "1"
                looks = np.array(
                    [
                        [float(number) for number in look.split(",")]
                        for look in trace["checks"].split(";")
                    ]
                )
                movegens = max(
                    (
                        float(fields["movegens"])
                        for (_, ts, _), fields in position.choices.items()
                        if ts == slice_seconds
                    ),
                    default=0.0,
                )
                times = np.minimum(
                    np.ceil(looks[:, 0] / slice_seconds * LOOKS - 1e-6), LAST
                ).astype(int)
                at = np.searchsorted(times, np.arange(LAST + 1), side="right") - 1
                seen = at >= 0
                at = np.maximum(at, 0)
                plays = looks[:, 2].astype(int)
                for metric in METRICS:
                    by_play = {
                        play: value_of(position, play, metric) for play in set(plays)
                    }
                    self.value[metric][row, column] = np.array(
                        [by_play[play] for play in plays]
                    )[at]
                threshold = looks[:, 3] - log_delta
                for margin in range(MARGINS):
                    settled[margin, row, column] = seen & (
                        (looks[:, 4 + margin] > threshold)[at]
                    )
                    lead[margin, row, column] = np.where(
                        seen, looks[:, 7 + 2 * margin + delta_idx][at], 0.0
                    )
                same = np.append(False, plays[1:] == plays[:-1])
                spent = movegens * looks[:, 1] / looks[-1, 1]
                settled[MARGINS, row, column] = seen & (
                    (same & (spent >= 1e5) & (looks[:, 13] > 2.576))[at]
                )
        # What only holds for a position is taken off: the last play at 60.
        for metric in METRICS:
            self.value[metric] -= self.value[metric][:, -1:, LOOKS:LOOKS + 1]
        self.first_settled = np.where(
            settled.any(axis=-1), settled.argmax(axis=-1), LAST + 1
        )
        # The first look from each on at which a sim is no longer hard.
        self.relents = np.zeros((MARGINS, len(CUTOFFS)) + shape, int)
        for margin, cutoff in itertools.product(range(MARGINS), range(len(CUTOFFS))):
            relents = settled[margin] | (lead[margin] >= CUTOFFS[cutoff])
            until = np.full(shape[:2], LAST)
            for look in range(LAST, -1, -1):
                until = np.where(relents[..., look], look, until)
                self.relents[margin, cutoff, ..., look] = until

    def play(self, rows, seconds, overrun, rule):
        """(seconds used, losses by metric) of sims with this many a move."""
        bag = self.bag[rows]
        wide = DECIDED[rule.decided][0] & self.decided[rows]
        margin = np.where(wide, 2, STOP_MARGINS[rule.stop])
        logs = np.interp(np.log(seconds), np.log(SLICES), np.arange(len(SLICES)))
        low = np.floor(logs).astype(int)
        high = np.minimum(low + 1, len(SLICES) - 1)
        used = np.zeros(len(rows))
        losses = {metric: np.zeros(len(rows)) for metric in METRICS}
        # A slice shorter than the shortest is the start of it.
        end = np.where(
            seconds < SLICES[0], np.maximum(np.floor(seconds * LOOKS), 1), LOOKS
        ).astype(int)
        most = np.minimum(np.floor(end * (1 + overrun / seconds) + 1e-9), LAST).astype(
            int
        )
        cutoffs = np.where(
            bag <= LATE_SIM_MAX_BAG, rule.late_cutoff, rule.cutoff
        )
        for column, weight in ((low, 1 - (logs - low)), (high, logs - low)):
            until = np.where(
                overrun > 0,
                np.minimum(self.relents[margin, cutoffs, rows, column, end], most),
                end,
            )
            if rule.stop != "never":
                kind = MARGINS if rule.stop == "#637" else margin
                until = np.where(
                    bag >= rule.stop_min_bag,
                    np.minimum(until, self.first_settled[kind, rows, column]),
                    until,
                )
            until = np.maximum(until, 1)
            used += weight * until / end * seconds
            for metric in METRICS:
                losses[metric] -= weight * self.value[metric][rows, column, until]
        return used, losses


class Solves:
    """What pre-endgame or endgame solves would have picked at each time."""

    def __init__(self, positions, arms, judges, close):
        self.bag = np.array([position.bag for position in positions], int)
        count = len(positions)
        self.close = np.array([close.get(position.bag, 1.0) for position in positions])
        self.times = sorted(
            {ts for p in positions for (arm, ts, _) in p.choices if arm in arms}
        )
        shape = (count, len(arms), len(self.times))
        plays = np.zeros(shape, int)
        self.value = {metric: np.zeros(shape) for metric in METRICS}
        self.took = np.full(shape[:2], np.inf)
        for row, position in enumerate(positions):
            names = judges(position) if position.judges else None
            for arm_idx, arm in enumerate(arms):
                last = None
                for time_idx, ts in enumerate(self.times):
                    fields = position.choices.get((arm, ts, 0.0))
                    if fields is not None:
                        last = int(fields["play"])
                        used = float(fields.get("used", ts))
                        # One that ended by itself would have at any longer time.
                        if "used" in fields and used < 0.98 * ts:
                            self.took[row, arm_idx] = min(self.took[row, arm_idx], used)
                    if last is None:
                        known = [
                            (other, int(position.choices[(name, other, _)]["play"]))
                            for (name, other, _) in position.choices
                            if name == arm
                        ]
                        last = min(known)[1]
                    plays[row, arm_idx, time_idx] = last
                    for metric in METRICS:
                        value = value_of(position, last, metric, names)
                        self.value[metric][row, arm_idx, time_idx] = (
                            0.0 if math.isnan(value) else value
                        )
        for metric in METRICS:
            self.value[metric] -= self.value[metric][:, -1:, -1:]
        self.plays = plays

    def play(self, rows, seconds, overrun, arm):
        """As Sims.play. A solve is hard if its pick differs from that at half
        its time, which stands in for a last stage that changed it."""

        def look(at):
            return np.maximum(
                np.searchsorted(self.times, at * (1 + 1e-9), side="right") - 1, 0
            )

        now = look(seconds)
        hard = self.plays[rows, arm, now] != self.plays[rows, arm, look(seconds / 2)]
        total = np.where(hard, seconds + overrun, seconds)
        then = look(total)
        used = np.minimum(total, self.took[rows, arm])
        return used, {
            metric: -self.close[rows] * self.value[metric][rows, arm, then]
            for metric in METRICS
        }


def estimated_plays(tiles):
    return np.maximum((tiles + 7) // 8, 1)


def slice_weight(bag, late_sim, pre_endgame):
    return np.where(
        (bag > LATE_SIM_MAX_BAG) | (bag <= 0),
        1.0,
        np.where(bag > PEG_MAX_BAG, late_sim, pre_endgame),
    )


def split_clock(bag, racks, left, clock, rule):
    """(slice, most to run on) in seconds, as play_chooser_get_move_time."""
    late_sim, pre_endgame, endgame = SPLITS[rule.split]
    plays = estimated_plays(bag + racks)
    spendable = left - 0.05 - 0.002 * plays
    kept = np.where(bag > 0, np.minimum(endgame * clock.seconds, spendable / 2), 0.0)
    split = spendable - kept
    weight = slice_weight(bag, late_sim, pre_endgame)
    total = weight.astype(float)
    later_sims = np.zeros(len(bag))
    for play in range(1, int(plays.max())):
        later_bag = np.maximum(bag - 8 * play, 0)
        later = np.where(play < plays, slice_weight(later_bag, late_sim, pre_endgame), 0)
        total = total + later
        later_sims += np.where(later_bag > PEG_MAX_BAG, later, 0)
    seconds = np.minimum(
        split, (split + clock.increment * (plays - 1)) * weight / total
    )
    if endgame > 0:
        seconds = np.where((bag == 0) & (plays > 1), 0.75 * spendable, seconds)
    seconds = np.where(seconds >= 0.05, seconds, 0.0)
    is_sim = bag > PEG_MAX_BAG
    later_seconds = np.where(is_sim, split * later_sims / total, spendable)
    overrun = np.minimum(
        (rule.slices - 1) * seconds,
        0.25 * np.minimum(later_seconds, spendable - seconds),
    )
    overrun = np.where(
        is_sim, np.minimum(overrun, 60 / clock.threads - seconds), overrun
    )
    return seconds, np.maximum(np.where(seconds > 0, overrun, 0.0), 0.0)


class Replay:
    def __init__(self, turns, sims, solves, endgames, half, draws, seed):
        generator = np.random.default_rng(seed)
        # Every sequence is one player's turns in one game, several times over.
        sequences = [turns[key] for key in sorted(turns) for _ in range(draws)]
        self.count = len(sequences)
        length = max(len(sequence) for sequence in sequences)
        self.bag = np.full((self.count, length), -1)
        self.racks = np.zeros((self.count, length), int)
        self.row = np.zeros((self.count, length), int)
        self.kind = np.zeros((self.count, length), int)
        self.decided = np.zeros((self.count, length), bool)
        self.sims, self.solves, self.endgames = sims, solves, endgames
        pools = {}
        for low, high in SIM_BAGS:
            for decided in (False, True):
                pool = [
                    row
                    for row in range(half, len(sims.bag), 2)
                    if low <= sims.bag[row] <= high and sims.decided[row] == decided
                ]
                if len(pool) < 5:
                    pool = [
                        row
                        for row in range(half, len(sims.bag), 2)
                        if low <= sims.bag[row] <= high
                    ]
                pools[(low, decided)] = pool
        for bag in range(1, PEG_MAX_BAG + 1):
            pools[bag] = [
                row for row in range(half, len(solves.bag), 2) if solves.bag[row] == bag
            ]
        pools[0] = list(range(half, len(endgames.bag), 2))
        for row, sequence in enumerate(sequences):
            in_endgame = False
            for column, (bag, racks, decided) in enumerate(sequence):
                self.bag[row, column] = bag
                self.racks[row, column] = racks
                self.decided[row, column] = decided
                if bag > PEG_MAX_BAG:
                    low = next(low for low, high in SIM_BAGS if low <= bag <= high)
                    pool, kind = pools[(low, decided)], 1
                elif bag > 0:
                    pool, kind = pools[bag], 2
                else:
                    # Later endgame moves have little left to solve.
                    pool, kind = pools[0], 4 if in_endgame else 3
                    in_endgame = True
                self.row[row, column] = pool[generator.integers(len(pool))]
                self.kind[row, column] = kind
        self.strata = {}

    def run(self, rule, clock):
        """Losses by metric, a list of (kind, recorded position, loss) arrays, the
        mean time left at the end, and points lost in decided games."""
        left = np.full(self.count, float(clock.seconds))
        parts = []
        points = np.zeros(self.count)
        speed = clock.threads * clock.worth
        for column in range(self.bag.shape[1]):
            live = self.bag[:, column] >= 0
            if not live.any():
                break
            bag = np.maximum(self.bag[:, column], 0)
            seconds, overrun = split_clock(bag, self.racks[:, column], left, clock, rule)
            used = np.zeros(self.count)
            for kind in (1, 2, 3, 4):
                chosen = np.flatnonzero(live & (self.kind[:, column] == kind))
                if not len(chosen):
                    continue
                rows = self.row[chosen, column]
                slices = seconds[chosen]
                extra = overrun[chosen]
                if kind == 1:
                    decided = self.decided[chosen, column]
                    share = np.where(decided, DECIDED[rule.decided][1], 1.0)
                    slices = slices * share
                    extra = np.where(decided, 0.0, extra)
                thread_seconds = np.maximum(slices * speed, 1e-3)
                extra = extra * speed
                if kind == 1:
                    spent, losses = self.sims.play(rows, thread_seconds, extra, rule)
                elif kind == 2:
                    arm = (
                        thread_seconds
                        >= np.array([0] + [NESTING_SECONDS[b] for b in (1, 2, 3, 4)])[
                            bag[chosen]
                        ]
                    ).astype(int)
                    spent, losses = self.solves.play(rows, thread_seconds, extra, arm)
                else:
                    spent, losses = self.endgames.play(rows, thread_seconds, extra, 0)
                    if kind == 4:
                        spent = 0.1 * spent
                        losses = {metric: 0 * loss for metric, loss in losses.items()}
                used[chosen] = spent / speed
                parts.append((min(kind, 3), rows, losses))
                points[chosen] += np.where(
                    self.decided[chosen, column], losses["jspread"], 0.0
                )
            left = np.where(live, left - used + clock.increment, left)
        return parts, float(left.mean()), points

    def compare(self, rule, base, clock, metric="jwin"):
        """(mean loss of rule over base, its standard error) a player and game."""
        return self.compare_runs(self.run(rule, clock), self.run(base, clock), metric)

    def compare_runs(self, run, base_run, metric="jwin"):
        by_position = collections.defaultdict(lambda: None)
        sizes = {1: len(self.sims.bag), 2: len(self.solves.bag), 3: len(self.endgames.bag)}
        for sign, parts in ((1, run[0]), (-1, base_run[0])):
            for kind, rows, losses in parts:
                if by_position[kind] is None:
                    by_position[kind] = np.zeros(sizes[kind])
                np.add.at(by_position[kind], rows, sign * losses[metric])
        total = sum(values.sum() for values in by_position.values()) / self.count
        variance = 0.0
        for kind, values in by_position.items():
            rows = np.unique(np.concatenate([p[1] for p in run[0] if p[0] == kind]))
            drawn = values[rows] / self.count
            variance += len(rows) * drawn.var(ddof=1) if len(rows) > 1 else 0.0
        return total, math.sqrt(variance)


def choose(replay, rules, clocks, most_points=1.0):
    """The rules, best first, by their mean loss over the clocks."""
    base = {clock.name: replay.run(EVEN, clock) for clock in clocks}
    results = []
    for rule in rules:
        losses, points = [], []
        for clock in clocks:
            run = replay.run(rule, clock)
            losses.append(replay.compare_runs(run, base[clock.name])[0])
            points.append(float((run[2] - base[clock.name][2]).mean()))
        results.append((sum(losses) / len(losses), max(points), rule))
    allowed = [result for result in results if result[1] <= most_points]
    return sorted(allowed, key=lambda result: result[0])


def search(replay):
    """The best clock rule and the best stopping choice with the even split."""
    rules = [
        Rule(stop, decided, slices, cutoff, cutoff, split)
        for stop in STOPS
        for decided in DECIDED
        for slices, cutoff in [(1.0, 1)]
        + list(itertools.product((2.0, 3.0), range(len(CUTOFFS))))
        for split in SPLITS
    ]
    ranked = choose(replay, rules, CHOOSING_CLOCKS)
    best = ranked[0][2]
    if best.slices > 1:
        # Then each group of bags gets the cutoff that suits it.
        ranked = choose(
            replay,
            [
                dataclasses.replace(best, late_cutoff=late, cutoff=early)
                for late, early in itertools.product(range(len(CUTOFFS)), repeat=2)
            ],
            CHOOSING_CLOCKS,
        ) + ranked
        best = ranked[0][2]
    stops = choose(
        replay,
        [Rule(stop, decided) for stop in STOPS[1:] for decided in DECIDED],
        CHOOSING_CLOCKS,
    )
    return best, stops[0][2], ranked, stops


def has_short_times(position, arm):
    """Whether the arm's picks are known from 1 thread-second up."""
    return any(name == arm and ts <= 1 for name, ts, _ in position.choices)


def read_turns(lines):
    turns = collections.defaultdict(list)
    for line in lines:
        fields = {key: int(value) for key, value in parse_fields(line).items()}
        turns[(fields["game"], fields["player"])].append(
            (fields["bag"], fields["racks"], fields["decided"] == 1)
        )
    return turns


def report_scores(replay, rules, clocks):
    for clock in clocks:
        base = replay.run(EVEN, clock)
        print(f"{clock.name}: even split leaves {base[1]:.1f} s unused")
        for name, rule in rules:
            run = replay.run(rule, clock)
            cells = []
            for metric, scale, unit in (
                ("jwin", 100, "win%"),
                ("jvalue", 100, "value"),
                ("jspread", 1, "points"),
            ):
                mean, error = replay.compare_runs(run, base, metric)
                cells.append(f"{-scale * mean:+.3f} +- {scale * error:.3f} {unit}")
            decided = float((run[2] - base[2]).mean())
            print(
                f"  {name:12} "
                + ", ".join(cells)
                + f", {-decided:+.2f} points in decided games, {run[1]:.1f} s unused"
            )


def fake_sims(count, generator):
    """Sims whose choice is worth more the longer they run, and that settle at a
    known look."""
    lines = []
    for index in range(count):
        bag = 5 + index % 82
        settles = 5 + index % 50
        text = f"PCO index={index} bag={bag}"
        for ts in SLICES:
            looks = []
            for look in range(1, (LOOKS if ts == 60 else LAST) + 1):
                play = 0 if ts * look / LOOKS < 2 + generator.random() * 0.01 else 1
                z = 9.0 if look >= settles else 0.0
                lead = 9.0 if look >= settles else 0.7
                looks.append(
                    f"{ts * look / LOOKS},{look * 10},{play},1.0,{z},{z},{z}"
                    + f",{lead}" * 6
                    + ",3.0"
                )
            text += (
                f" | arm=a ts={ts} prior=0 play=1 movegens=1000"
                f" | trace=a ts={ts} decided={int(index % 7 == 0)} checks={';'.join(looks)}"
            )
        text += "".join(
            f" | judge=sim play={play} known=1 jwin={0.5 + 0.01 * play}"
            f" jvalue={0.5 + 0.01 * play} jspread={play}"
            for play in (0, 1)
        )
        lines.append(text)
    return Sims(lines)


def selftest():
    generator = np.random.default_rng(1)
    sims = fake_sims(820, generator)
    rows = np.arange(820)
    none = np.zeros(820)
    # Play 1, worth 0.01 more, is found after 2 thread-seconds.
    for seconds, loss in ((0.5, 0.01), (1.0, 0.01), (4.0, 0.0), (60.0, 0.0), (200.0, 0.0)):
        used, losses = sims.play(rows, np.full(820, seconds), none, EVEN)
        assert np.allclose(losses["jwin"], loss, atol=1e-9), (seconds, losses["jwin"])
        assert np.all(used <= seconds + 1e-9) and np.all(used > 0.9 * seconds)
    # Between two slices a move is a mixture of them, by the logarithm.
    _, losses = sims.play(rows, np.full(820, 2.0), none, EVEN)
    assert np.allclose(losses["jwin"], 0.005)
    # Stopping: as soon as a sim is settled, and never after the slice's end.
    used, _ = sims.play(rows, np.full(820, 4.0), none, Rule(stop="0.1"))
    settles = 5 + rows % 50
    assert np.allclose(used, np.minimum(settles, LOOKS) * 0.2)
    # Or only with enough tiles in the bag.
    used, _ = sims.play(
        rows, np.full(820, 4.0), none, Rule(stop="0.1", stop_min_bag=13)
    )
    stops = np.where(sims.bag >= 13, np.minimum(settles, LOOKS), LOOKS)
    assert np.allclose(used, stops * 0.2)
    # Running on: only the sims not yet settled, until they are or to the cap.
    on = Rule(slices=2.0)
    used, _ = sims.play(rows, np.full(820, 4.0), np.full(820, 4.0), on)
    assert np.allclose(used, np.clip(settles, LOOKS, 2 * LOOKS) * 0.2)
    # A sim that leads by more than the cutoff is not hard.
    used, _ = sims.play(
        rows, np.full(820, 4.0), np.full(820, 4.0), Rule(slices=2.0, late_cutoff=0, cutoff=0)
    )
    assert np.allclose(used, 4.0)
    # The split: seven plays left share the clock evenly, or the late sims and
    # pre-endgame get their weights.
    clock = Clock("test", 60)
    bag, racks = np.array([40]), np.array([14])
    seconds, overrun = split_clock(bag, racks, np.array([60.0]), clock, EVEN)
    spendable = 60 - 0.05 - 0.002 * 7
    assert np.allclose(seconds, spendable / 7) and np.allclose(overrun, 0)
    # Later bags are 32, 24, 16, 8, 0 and 0, so 4.5 of the weight of 7.5 is
    # later sims'. A quarter of their time is more than another slice.
    weighted = Rule(split="sims 1.5", slices=2.0)
    seconds, overrun = split_clock(bag, racks, np.array([60.0]), clock, weighted)
    assert np.allclose(seconds, spendable / 7.5)
    assert np.allclose(overrun, seconds)
    tripled = dataclasses.replace(weighted, slices=3.0)
    _, overrun = split_clock(bag, racks, np.array([60.0]), clock, tripled)
    assert np.allclose(overrun, 0.25 * spendable * 4.5 / 7.5)
    print("selftest passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--games", nargs="+", default=[])
    parser.add_argument("--sims", nargs="+", default=[])
    parser.add_argument("--solves", nargs="+", default=[])
    parser.add_argument("--endgames", nargs="+", default=[])
    parser.add_argument("--draws", type=int, default=4)
    parser.add_argument("--choosing-half", type=int, default=0, choices=(0, 1))
    parser.add_argument(
        "--stop-min-bag",
        type=int,
        default=0,
        help="score the chosen rules with early stops only at this bag and up",
    )
    parser.add_argument("--selftest", action="store_true")
    options = parser.parse_args()
    if options.selftest:
        selftest()
        return
    turns = read_turns(read_lines(options.games, "PCOTURN"))
    sims = Sims(read_lines(options.sims, "PCO index="))
    skipped = collections.Counter(
        int(parse_fields(line)["bag"]) for line in read_lines(options.solves, "PCOSKIP")
    )
    solve_positions = [
        position
        for position in map(Position, read_lines(options.solves, "PCO index="))
        if all(has_short_times(position, arm) for arm in ("today", "nested"))
    ]
    counts = collections.Counter(position.bag for position in solve_positions)
    close = {bag: counts[bag] / (counts[bag] + skipped[bag]) for bag in counts}
    solves = Solves(
        solve_positions,
        ("today", "nested"),
        lambda position: ["solve"] if position.bag == 1 else ["solve", "playout"],
        close,
    )
    endgames = Solves(
        [Position(line) for line in read_lines(options.endgames, "PCO index=")],
        ("spread",),
        lambda position: list(position.judges),
        {},
    )
    if not (len(sims.bag) and len(solves.bag) and len(endgames.bag) and turns):
        sys.exit("needs --games, --sims, --solves and --endgames")
    print(
        f"{len(turns)} players' games, {len(sims.bag)} sims ({sims.decided.sum()}"
        f" decided), {len(solves.bag)} pre-endgames, {len(endgames.bag)} endgames;"
        f" close by bag: {', '.join(f'{b}: {close[b]:.2f}' for b in sorted(close))}"
    )
    halves = [
        Replay(turns, sims, solves, endgames, half, options.draws, 7 + half)
        for half in (options.choosing_half, 1 - options.choosing_half)
    ]
    best, best_stop, ranked, stops = search(halves[0])
    print("Best rules on the choosing half (win% gained a game):")
    for loss, points, rule in ranked[:10]:
        print(f"  {-100 * loss:+.3f}  {-points:+.2f} points in decided games  {rule}")
    print("Best stopping choices with the even split:")
    for loss, points, rule in stops[:5]:
        print(f"  {-100 * loss:+.3f}  {-points:+.2f} points in decided games  {rule}")
    best, best_stop = (
        dataclasses.replace(rule, stop_min_bag=options.stop_min_bag)
        for rule in (best, best_stop)
    )
    print("On the scoring half, against the even split:")
    report_scores(halves[1], (("clock rule", best), ("only stops", best_stop)), CLOCKS)


if __name__ == "__main__":
    main()
