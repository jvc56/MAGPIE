#!/usr/bin/env python3
"""Top-K greedy search as an end-of-game evaluator (README section J).

usage: analyze_topk.py FILE... [--close N]

FILE is an output of ./bin/magpie_test topkeval (test/topk_search_test.c): one
T line a position whose bag has just emptied, with the value (final spread for
the player on turn) and CPU time of each evaluator and of the solves.
Positions are matched across files by seed and game, so a run with
TOPK_SOLVES=0 (searches only, a few milliseconds a position) can add or
replace the searches of a run with the solves, on the same seeds: the solves
are then read from the one and every search from the other.

The reference is the deep solve (to the end of the game within a budget of
move generations): the game's minimax value where the solve ended within the
budget, and elsewhere the value of the deepest depth it finished, or the
mid-ply solve's value where that depth is below mid plies, so that no
reference is shallower than mid plies.

For each evaluator, over all positions of all files:
  MAE       mean absolute error of its value against the reference, points,
            with its standard error
  bias      mean error (value minus reference)
  vs greedy the paired difference of absolute errors, evaluator minus greedy,
            with its standard error (negative = closer to the reference)
  sign      share of the positions where the reference says win or loss (not
            0) at which the evaluator's value has the reference's sign, with
            its standard error; a value of 0 there counts as wrong
  close     the same over the positions the reference puts within N points of
            a tie (default 30)
  exact     share of positions where it has the reference's value
  us        mean CPU microseconds an evaluation, less the clock's own cost,
            with its standard error, and its ratio to greedy's
  moves     moves it played an evaluation (searches only)
The solves are "solve2" (the sim's SIM_ENDGAME_ROLLOUT_SOLVE mode, 2 plies)
and "solve<mid>" (the same, mid plies deep).

Then the same table over the positions whose reference the solver proved
exact and over the others, the cost of the searches without alpha-beta, and
the reference's own depth and cost.
"""
import math
import sys


def mean_se(values):
    count = len(values)
    if count == 0:
        return float("nan"), float("nan")
    mean = sum(values) / count
    if count < 2:
        return mean, float("nan")
    variance = sum((value - mean) ** 2 for value in values) / (count - 1)
    return mean, math.sqrt(variance / count)


def share_se(hits, count):
    if count == 0:
        return float("nan"), float("nan")
    share = hits / count
    return share, math.sqrt(share * (1 - share) / count)


def sign(value):
    return (value > 0) - (value < 0)


args = sys.argv[1:]
close_margin = 30
if "--close" in args:
    at = args.index("--close")
    close_margin = int(args[at + 1])
    del args[at:at + 2]
if not args:
    sys.exit(__doc__)

SOLVE_COLUMNS = ("ref", "ref_depth", "ref_exact", "ref_us", "mid", "mid_depth",
                 "mid_us", "solve2", "solve2_depth", "solve2_us")
POSITION_COLUMNS = ("game", "turn", "spread", "tiles_on_turn", "tiles_off_turn",
                    "scoreless")
merged = {}
ref_plies = None
ref_budget = None
mid_plies = None
for path in args:
    columns = None
    for line in open(path):
        fields = line.split()
        if not fields:
            continue
        if fields[0] == "#":
            seed = int(fields[fields.index("seed") + 1])
            has_solves = int(fields[fields.index("solves") + 1]) != 0
            clock_cost = float(fields[fields.index("clock_cost_us") + 1])
            if has_solves:
                ref_plies = int(fields[fields.index("ref_plies") + 1])
                ref_budget = int(fields[fields.index("ref_budget") + 1])
                mid_plies = int(fields[fields.index("mid_plies") + 1])
        elif fields[0] == "H":
            columns = fields[1:]
        elif fields[0] == "T" and len(fields) == len(columns) + 1:
            values = dict(zip(columns, (float(field) for field in fields[1:])))
            row = merged.setdefault((seed, int(values["game"])), {})
            for name in POSITION_COLUMNS:
                if name in row and row[name] != values[name]:
                    sys.exit(f"{path}: seed {seed} game {int(values['game'])} "
                             f"is another position than in an earlier file")
                row[name] = values[name]
            if has_solves:
                # A run without TOPK_SOLVE_SECONDS wrote no depths for these
                # two: its solves had no deadline and finished.
                values.setdefault("mid_depth", mid_plies)
                values.setdefault("solve2_depth", 2)
                for name in SOLVE_COLUMNS:
                    row[name] = values[name]
                row["solve_clock_cost"] = clock_cost
                row["mid_cut"] = values["mid_depth"] < mid_plies
                row["solve2_cut"] = values["solve2_depth"] < 2
            # A file without solves gives the searches; one with them only
            # where no such file has.
            if not has_solves or "search_clock_cost" not in row:
                for name, value in values.items():
                    if (name not in SOLVE_COLUMNS and name not in POSITION_COLUMNS
                            and name != "mid_exact"):
                        row[name] = value
                row["search_clock_cost"] = clock_cost
                row["searches_from_solve_run"] = has_solves

complete = [row for row in merged.values() if "ref" in row and "g_value" in row]
if not complete:
    sys.exit("no positions with both the solves and the searches")
rows = []
fallbacks = 0
dropped = 0
for row in complete:
    row["deep"] = row["ref"]
    if not row["ref_exact"] and row["ref_depth"] < mid_plies:
        # The budget ran out below mid plies: the mid-ply solve is the
        # deeper one, unless it was cut too, which leaves no reference mid
        # plies deep.
        if row["mid_cut"]:
            dropped += 1
            continue
        row["ref"] = row["mid"]
        row["ref_depth"] = mid_plies
        fallbacks += 1
    rows.append(row)
searches = [name[:-len("_value")] for name in rows[0] if name.endswith("_value")]
mid_name = f"solve{mid_plies}"
evaluators = searches + ["solve2", mid_name]


def value_of(row, name):
    if name == "solve2":
        return row["solve2"]
    if name == mid_name:
        return row["mid"]
    return row[name + "_value"]


def cost_of(row, name):
    if name == "solve2":
        return row["solve2_us"] - row["solve_clock_cost"]
    if name == mid_name:
        return row["mid_us"] - row["solve_clock_cost"]
    return row[name + "_us"] - row["search_clock_cost"]


def table(all_subset, title):
    subset = all_subset
    print(f"\n{title}: {len(subset)} positions")
    print(f"{'evaluator':10s} {'MAE':>14s} {'bias':>7s} {'vs greedy':>16s} "
          f"{'sign %':>14s} {'close %':>14s} {'exact %':>8s} {'us':>16s} "
          f"{'x greedy':>9s} {'moves':>7s}")
    decided = [row for row in subset if row["ref"] != 0]
    close = [row for row in decided if abs(row["ref"]) <= close_margin]
    greedy_cost, _ = mean_se([cost_of(row, "g") for row in subset])
    for name in evaluators:
        # A solve that its deadline cut is not that solve.
        cut_key = {"solve2": "solve2_cut", mid_name: "mid_cut"}.get(name)
        subset = [row for row in all_subset if cut_key is None or not row[cut_key]]
        decided = [row for row in subset if row["ref"] != 0]
        close = [row for row in decided if abs(row["ref"]) <= close_margin]
        errors = [abs(value_of(row, name) - row["ref"]) for row in subset]
        mae, mae_se = mean_se(errors)
        bias = sum(value_of(row, name) - row["ref"] for row in subset) / len(subset)
        paired, paired_se = mean_se([
            abs(value_of(row, name) - row["ref"]) - abs(row["g_value"] - row["ref"])
            for row in subset])
        sign_share, sign_se = share_se(
            sum(1 for row in decided
                if sign(value_of(row, name)) == sign(row["ref"])), len(decided))
        close_share, close_se = share_se(
            sum(1 for row in close
                if sign(value_of(row, name)) == sign(row["ref"])), len(close))
        exact = sum(1 for error in errors if error == 0) / len(errors)
        cost, cost_se = mean_se([cost_of(row, name) for row in subset])
        moves = ""
        if name in searches:
            moves = "%.1f" % (sum(row[name + "_moves"] for row in subset) / len(subset))
        print(f"{name:10s} {mae:7.3f} +-{mae_se:5.3f} {bias:+7.2f} "
              f"{paired:+8.3f} +-{paired_se:5.3f} "
              f"{100 * sign_share:7.2f} +-{100 * sign_se:4.2f} "
              f"{100 * close_share:7.2f} +-{100 * close_se:4.2f} {100 * exact:8.1f} "
              f"{cost:9.1f} +-{cost_se:5.1f} {cost / greedy_cost:9.2f} {moves:>7s}")
    decided = [row for row in all_subset if row["ref"] != 0]
    close = [row for row in decided if abs(row["ref"]) <= close_margin]
    print(f"  positions where the reference says win or loss: {len(decided)}; "
          f"of those within {close_margin} points of a tie: {len(close)}; "
          f"solves cut by their deadline and left out of their rows: "
          f"solve2 {sum(1 for row in all_subset if row['solve2_cut'])}, "
          f"{mid_name} {sum(1 for row in all_subset if row['mid_cut'])}")


print(f"files {len(args)}, positions {len(rows)} (searches timed in the run "
      f"with the solves at {sum(1 for row in rows if row['searches_from_solve_run'])}), "
      f"reference: endgame solve "
      f"{ref_plies} plies deep within {ref_budget} move generations, or the "
      f"{mid_plies}-ply solve where that finished fewer than {mid_plies} plies "
      f"({fallbacks} positions); left out for want of either: {dropped}")
proven = [row for row in rows if row["ref_exact"]]
unproven = [row for row in rows if not row["ref_exact"]]
table(rows, "All positions")
table(proven, "Positions whose reference is proven exact (the deep solve "
      "ended within its budget)")
table(unproven, "Positions whose reference is not proven (the budget ran out)")

print("\nSearches with and without alpha-beta (same values and first moves, "
      "checked by topkeval):")
print(f"{'search':10s} {'us':>10s} {'plain us':>10s} {'moves':>8s} {'plain moves':>12s} "
      f"{'playouts':>9s} {'cutoffs':>8s}")
for name in searches:
    count = len(rows)
    print(f"{name:10s} {sum(cost_of(row, name) for row in rows) / count:10.1f} "
          f"{sum(row[name + '_plain_us'] - row['search_clock_cost'] for row in rows) / count:10.1f} "
          f"{sum(row[name + '_moves'] for row in rows) / count:8.2f} "
          f"{sum(row[name + '_plain_moves'] for row in rows) / count:12.2f} "
          f"{sum(row[name + '_playouts'] for row in rows) / count:9.2f} "
          f"{sum(row[name + '_cutoffs'] for row in rows) / count:8.2f}")

ref_cost, ref_cost_se = mean_se([row["ref_us"] for row in rows])
depths = {}
for row in unproven:
    depths[int(row["ref_depth"])] = depths.get(int(row["ref_depth"]), 0) + 1
print(f"\nDeep solve: {ref_cost / 1000:.1f} +-{ref_cost_se / 1000:.1f} ms a position "
      f"(max {max(row['ref_us'] for row in rows) / 1e6:.1f} s); proven exact at "
      f"{len(proven)} of {len(rows)} ({100 * len(proven) / len(rows):.1f}%)")
print("  depth of the reference where not proven: " + ", ".join(
    f"{depth} plies: {count}" for depth, count in sorted(depths.items())))
print(f"  the {mid_plies}-ply solve has the reference's value at "
      f"{sum(1 for row in rows if row['mid'] == row['ref'])} positions, the deep "
      f"solve's own value at {sum(1 for row in rows if row['mid'] == row['deep'])}")
tiles = {}
for row in rows:
    key = (int(row["tiles_on_turn"]), int(row["tiles_off_turn"]))
    tiles[key] = tiles.get(key, 0) + 1
print("  tiles (on turn, off turn): " + ", ".join(
    f"{key[0]}v{key[1]}: {count}" for key, count in sorted(tiles.items())))
print(f"  greedy playout: {sum(row['g_moves'] for row in rows) / len(rows):.2f} moves a position; "
      f"mean |reference - spread now| "
      f"{sum(abs(row['ref'] - row['spread']) for row in rows) / len(rows):.1f} points")
