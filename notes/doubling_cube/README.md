# Doubling cube experiment, 2026-12-30

Where the numbers for the first mixed cube strategy come from. This is research
code: it isn't built, linted or tested with MAGPIE. The plan is in
`docs/doubling-cube-plan.md`.

The cube never affects which moves are played here. That is what makes it cheap:
1.4 million games are recorded once, and any two cube strategies are then compared
over the same games, with no luck from the cube decisions themselves.

## What was found

Points a game for the mixed strategy, `eq3.tab`, over 466,667 games it was not
trained on, both seats:

| Opponent | Edge | Standard error |
| --- | --- | --- |
| Textbook: uses its rack, ignores what a double says | +0.024 | 0.001 |
| Uses only the score and the tiles left | +0.105 | 0.001 |
| Doubles at 85%, declines above 62% | +0.119 | 0.001 |
| Never doubles | +0.251 | 0.001 |
| Best opponent trained only to beat it | -0.024 | 0.001 |

Playing itself: 66% of first doubles and 54% of redoubles are accepted, and games
end with a stake of 1, 2, 4, 8 and 16 in 34, 54, 10, 1.8 and 0.3% of cases.

At a roughly even position early in the game, in units of the stake, the player on
turn is worth +0.22 owning the cube, +0.07 with it in the middle, -0.12 with the
opponent owning it, and +0.04 with no cube at all.

The first strategy looked unbeatable because the opponent trained against it saw
the game through the same bins. One that didn't won 0.077 points a game. So judge a
strategy by an opponent built differently, on games neither was trained on.

## Assumptions

- Both players make the best static play (CSW24), and move the same with or without
  a cube.
- With the bag empty, both are taken to know who will win.
- A strategy sees the score, the tiles in the bag, its own rack and who holds the
  cube. It doesn't remember earlier turns. An opponent that does gets about 0.01 of
  the 0.024 from it.
- Training ignores the limit of 64. The matches don't.

## Running it

1. `cube_record_test.c` goes in `test/` with `test_cube_record` and
   `test_cube_replay` added to `test/test.c`. It records the games into
   `d/g_0.bin` to `d/g_6.bin`:
   `REC_PREFIX=d/g REC_COUNT=200000 REC_FIRST=1000000 REC_THREADS=7`.
2. `python3 prep3.py . 0` fits the winning chances to two thirds of the games and
   writes `n/train.*` and `n/test.*`: from the score and tiles (p), with the best
   play and blanks of the player on turn added (x), and with those of the other
   player added instead (y).
3. `solve3 n/train train n/eq3.tab 1500` trains the strategy by regret matching, and
   `solve3 n/test dump n/eq3.tab n/eq3.test.q` writes its decision on every turn.
   Likewise for `n/train`.
4. `attack.sh eq3 1 0xFF`, then `attack.sh eq3 2 0xFFFF n/start.g` from a copy of the
   first result, trains boosted trees to beat it.
5. `stats4` compares decision files: `matrix`, `stats`, `deviate` (what a double is
   worth by what the doubler really has) and `cubeval`. `dump4` trains and writes the
   simpler opponents, with `tabs.py` for the fixed ones.

The C files compile alone: `clang -O3 -march=native -o solve3 solve3.c -lm`.
`test_cube_replay` plays sampled games through the real `double`, `accept` and
`decline` commands. 400 games gave the same points both ways.
