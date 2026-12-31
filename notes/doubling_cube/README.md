# Doubling cube experiment, 2026-12-30

Where the numbers for the computer cube player come from (`src/ent/cube_strategy.c`
and `src/def/cube_strategy_defs.h`). This is research code: it isn't built, linted
or tested with MAGPIE. The plan is in `docs/doubling-cube-plan.md`.

The cube never affects which moves are played here. That is what makes it cheap:
1.4 million games are recorded once, and any two cube strategies are then compared
over the same games, with no luck from the cube decisions themselves.

## What was found

Points a game for the strategy, `strategy.tab`, over 466,667 games it was not
trained on, both seats:

| Opponent | Edge | Standard error |
| --- | --- | --- |
| Textbook: uses its rack, ignores what a double says | +0.023 | 0.001 |
| Uses only the score and the tiles left | +0.111 | 0.001 |
| Doubles at 85%, declines above 62% | +0.114 | 0.001 |
| Never doubles, declines above 76% | +0.249 | 0.001 |
| Never doubles, accepts like the strategy (`-cubeplayer never`) | +0.240 | 0.001 |
| Best opponent trained only to beat it | -0.022 | 0.001 |

Playing itself: 65% of first doubles and 52% of redoubles are accepted, and games
end with a stake of 1, 2, 4, 8 and 16 in 35, 53, 10, 1.8 and 0.3% of cases.

Live `autoplay` agrees: +0.239 (0.002) over 70,000 pairs against `-cubeplayer never`,
and the same stakes in 100,000 games of the strategy against itself.

From the version before this one, trained on games without PAT and the pre-endgame
adjustments: at a roughly even position early in the game, in units of the stake,
the player on turn is worth +0.22 owning the cube, +0.07 with it in the middle,
-0.12 with the opponent owning it, and +0.04 with no cube at all.

Two lessons:

- The first strategy looked unbeatable because the opponent trained against it saw
  the game through the same bins. One that didn't won 0.077 points a game. So judge
  a strategy by an opponent built differently, on games neither was trained on. The
  tables are now interpolated, so that there are no bin edges to exploit.
- Settings change how often doubles are accepted. Without PAT and the pre-endgame
  adjustments, live games ended at a stake of 1 in 33% of cases and not 35%.
  MAGPIE saves its settings from run to run, so set them, with
  `-savesettings false`, before comparing.

## What it says of the rack

`-icube` makes rack inference use what the opponent did with the cube
(`docs/softmax-inference.md`). The test `infcubebench` measures what that adds, in
bits of extra weight on the tiles really kept, over the plays that keep tiles with
tiles left in the bag. MAGPIE's own strategy doubles and accepts, and the trust is
0.99:

| What the player did | Bits | Standard error | Times a game |
| --- | --- | --- | --- |
| Doubled, first time | +0.49 | 0.08 | 0.26 |
| Redoubled | +0.80 | 0.29 | 0.08 |
| Could have doubled and didn't | +0.013 | 0.002 | 7.8 |
| Had just accepted a first double | +0.30 | 0.06 | 0.39 |
| Had just accepted a redouble | +0.45 | 0.13 | 0.08 |

That is about 0.30 bits a game from doubles made and not made, and 0.15 from
accepting. Only accepted doubles are counted, as a game ends when one is declined.

- 420 CSW24 games between static players who choose by a softmax of equities, so
  that their plays tell less; the 414 with such a play are counted. The inferences
  use the English temperatures by bag. With players who always make the best static
  play, or a temperature of 0.5, the figures are about the same: +0.46 and +0.42 for
  a double.
- Every inference is made with and without the cube, and told both that the
  player doubled and that they didn't. Each is weighed by how often the strategy
  does that with the real rack, which needs far fewer games.
- The gain is what MAGPIE gets against itself. Against others it depends on the
  trust; `inference.py` works that out for four kinds of doubler from the same lines.
  A first version of it took the mean over the inferred racks for the base rate,
  which made low trusts look better than they are. Now the test prints the rate.
- In play: 2,000 mirrored pairs of CSW24 games between 2-ply players (150 rollouts,
  8 plays, softmax inferences with carry-over, no steering), trust 1 against 0. The
  one who trusts won +0.019 points a game (standard error 0.039). Telling a gain of
  0.01 from none would take about 120,000 pairs, a day and a half or more on an M2.

## Assumptions

- Both players make the best static play (CSW24, with the tables MAGPIE loads by
  default), and move the same with or without a cube.
- With the bag empty, both are taken to know who will win.
- A strategy sees the score, the tiles in the bag, its own rack and who holds the
  cube. It doesn't remember earlier turns. The opponent trained to beat it does,
  which is worth about 0.01 of its 0.022.
- Training ignores the limit of 64. The matches don't.

## Running it

Everything is written to `data/`.

1. `cube_record_test.c` goes in `test/` with `test_cube_record` and
   `test_cube_replay` added to `test/test.c`. It records the games into
   `data/g_0.bin` to `data/g_6.bin`, in about 10 minutes on an M2:
   `REC_PREFIX=data/g REC_COUNT=200000 REC_FIRST=1000000 REC_THREADS=7`.
2. `python3 prep.py data/g data` fits the winning chances to two thirds of the
   games and writes `data/fit.npz`, `data/train.*` and `data/test.*`: from the score
   and tiles (p), with the best play and blanks of the player on turn added (x), and
   with those of the other player added instead (y).
3. `solve data/train train data/strategy.tab 1500` trains the strategy by regret
   matching, and `solve data/test dump data/strategy.tab data/strategy.test.q` writes
   its decision on every turn. Likewise for `data/train`.
4. `python3 export.py data/fit.npz data/strategy.tab 4 ../../src/def/cube_strategy_defs.h`
   writes the C tables. Then run `format.py --write`.
5. `attack.sh strategy 1 0xFF`, then `attack.sh strategy 2 0xFFFF data/start.g` from a
   copy of the first result, trains boosted trees to beat it.
6. `stats4` compares decision files: `matrix`, `stats`, `deviate` (what a double is
   worth by what the doubler really has) and `cubeval`. `dump4` trains and writes the
   simpler opponents, with `tabs.py` for the fixed ones.

The C files compile alone: `clang -O3 -march=native -o solve solve.c -lm`.
`test_cube_replay` plays sampled games through the real `double`, `accept` and
`decline` commands. 400 games gave the same points both ways.

For the inferences, `make magpie_test BUILD=release`, then
`bin/magpie_test infcubebench:420:5000:7:0:1:0.99 | grep INFCUBE > lines.txt` and
`python3 inference.py lines.txt`.
