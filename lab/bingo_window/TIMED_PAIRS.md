# Timed pairs for the candidate-order fix (pull request 1058)

Two builds of main play static equity in game pairs whose timed play starts
with 4 tiles or fewer in the bag (`-apstaticbag 4`), on the same seeds, and
`paired.py` compares them pair by pair. Both arms must run at the same time
on the same machine so they see the same conditions.

## Builds

- **base**: main at `b94dae95`.
- **sort**: the pull request's branch, `fix/peg-root-candidate-order`
  (`3721ffa` or later), which adds one line to `peg_solve`.

In both trees make one extra edit before building, because each timed player
otherwise allocates an endgame table of 0.2 of physical RAM per game: in
`src/impl/play_chooser.c` change `PLAY_CHOOSER_ENDGAME_TT_FRACTION` from
`0.2` to the fraction that gives 256 MiB on the machine (`0.006` on 48 GB,
`0.016` on 16 GB, `0.032` on 8 GB). Then `make magpie BUILD=no_pgo_release`
and link `data` as usual.

Data files, first 16 hex digits of their sha256, as on the machine that made
the first rows:

```
62ca7a84f07429a9  lexica/CSW24.kwg
183096e751f5464b  lexica/CSW24.wmp
1937df3fd5dc1882  lexica/CSW24.klv2
222d37ae5057fa0a  strategy/CSW24.pat
114f1f0a5978a9af  strategy/CSW24_pegadjust.csv
```

## Run

From each tree, at normal priority (not niced), 4 threads an arm, both arms
started together. `CLOCK` is the timed player's clock in milliseconds for
the part of the game it plays, `PAIRS` the number of game pairs:

```
printf '%s\n%s\n' \
  "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 best -r2 best -numplays 1 -threads 4 -savesettings false" \
  "autoplay games $PAIRS -gp true -seed $SEED -hr true -apstaticbag 4 -pc1 $CLOCK -pc2 -1 -otpenalty 0 -otperiod 1 -pfrequency 1" \
  | /usr/bin/time -l ./bin/magpie > $OUT/ev_ARM_$CLOCK.out 2> $OUT/ev_ARM_$CLOCK.err &
```

with `ARM` = `base` in the base tree and `sort` in the other, then `wait` and

```
python3 lab/bingo_window/paired.py $OUT "clock $CLOCK ms" ev_base_$CLOCK ev_sort_$CLOCK
```

Clocks: 13600 is about what a one-minute game leaves at 4 tiles in the bag,
68000 a five-minute game, 339000 a 25-minute game. The games are bound by
the clock, so 200 pairs at 68000 take about 40 minutes on 4 threads an arm
on any machine. Report the `paired.py` line, the two "Mean time used" and
"Overtime games" lines, and each arm's peak memory from its `.err` file.

First row (48 GB machine, 400 pairs, seed 101, clock 13600): base 54.69%
+6.3 ±4.2; sort 56.38% +16.9 ±3.7; sort minus base +10.7 ±3.1 spread per
pair, +1.69 ±0.94 win points; peak memory 10.2 GB an arm.
