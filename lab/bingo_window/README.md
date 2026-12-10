# Bingo-window net in sims: research runs

Research only. This branch is lab/eqnet merged onto main (65b4ad3d), plus:

- `test/sim_oracle_test.c` (`./bin/magpie_test simoracle`): dumps every
  candidate's value from each player sim (`EQNET_DUMP=1`), short-budget arms,
  RLAMC arms (`EQNET_RLAMC=1`), a configurable candidate count
  (`EQNET_NUMPLAYS`), and each candidate's static equity and net correction
  (`e` lines).
- `SimArgs.rerank_rollout`: a plain sim's rollout plies chosen by static
  equity plus the net. `SimArgs.rerank_prior`: the net's correction added to
  the static equity that RLAMC's inner searches read.
- `MAGPIE_RERANK_MIN_BAG1` / `MAGPIE_RERANK_MIN_BAG2`: the net acts with more
  than this many tiles in the bag (7 when unset).
- `SimArgs.rerank_reply_only`: with `rerank_rollout`, the net chooses only
  the reply to the simulated play. `EQNET_ARMS`: late-game variants of the
  sim (section I), with counts of what their rollouts did.
- `gn_open_x.txt`: the 43-input net. `analyze.py`, `analyze_order.py`: the
  analyses.

Build: `make magpie_test BUILD=no_pgo_release` (and `make magpie
BUILD=no_pgo_release`). `data/` and `testdata/` as for main, with CSW24 and
its `.wmp`.

Every command below is one process on one core; start one per core with a
different `EQNET_SEED` and `EQNET_OUT`. Output is flushed per position, so a
run can be stopped at any time.

## A. Net in plain sim rollouts, scored by the nested-sim oracle

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=300 EQNET_STRIDE=1 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=30 EQNET_END_BAG=100 EQNET_ORACLE_STATIC=0 \
EQNET_ROLLOUT_NET=1 EQNET_DUMP=1 EQNET_SKIP_OWN=1 EQNET_ORACLE_PAIR=1 \
EQNET_SHORT_ITERATIONS=5000 EQNET_SHORT_REDUCED=4100 EQNET_SHORT_SEEDS=4 \
EQNET_PLAYER_ITERATIONS=100000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Analysis: `python3 lab/bingo_window/analyze.py $OUT`

## B. Net as the ordering of a sim's candidates

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=1 EQNET_STRIDE=1 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=30 EQNET_END_BAG=100 EQNET_ORACLE_STATIC=0 \
EQNET_ROLLOUT_NET=0 EQNET_DUMP=1 EQNET_SKIP_OWN=1 EQNET_ORACLE_PAIR=1 \
EQNET_NUMPLAYS=30 EQNET_PLAYER_ITERATIONS=100000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Analysis: `python3 lab/bingo_window/analyze_order.py $OUT`

## C. The net below 8 tiles in the bag (static game pairs)

Both players have the net; player 1's acts from fewer tiles.

```
printf 'set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 best -r2 best -numplays 1 -poolshift exact -threads 8 -savesettings false -eqnetslack 3 -eqnet1 lab/bingo_window/gn_open_x.txt -eqnet2 lab/bingo_window/gn_open_x.txt\nautoplay games 30000 -gp true -seed 777\n' \
  | MAGPIE_RERANK_K=3 MAGPIE_RERANK_MIN_BAG1=0 MAGPIE_RERANK_MIN_BAG2=7 ./bin/magpie
```

## D. Neon's rollout-policy kill test: short sims, full-game referee

Sims at 1,000 iterations with static rollouts (simt) and net rollouts (simn),
same seeds; where their picks differ, each pick gets 300 playouts to the end
of the game by static plays with the endgame solved 2 plies deep
(`EQNET_ORACLE_PLIES=0`). Run each seed twice: once with `EQNET_ORACLE_NET=0`
(static referee) into one directory and once with `EQNET_ORACLE_NET=1` (the
referee's static plies chosen by the net) into another. The positions and
picks are the same in both.

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=300 EQNET_STRIDE=2 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=86 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=0 EQNET_ORACLE_NET=$REFEREE_NET EQNET_ROLLOUT_NET=1 \
EQNET_DUMP=1 EQNET_SKIP_OWN=1 EQNET_ORACLE_PAIR=1 \
EQNET_PLAYER_ITERATIONS=1000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Analysis: `python3 lab/bingo_window/analyze.py $OUT simn simt 8-20,21-40,41-86,8-86`

## E. Leaf headroom: full-game values against 2-ply sim values

Two 100,000-iteration 2-ply sims per position, and 400 full-game playouts
(static plays, endgame solved) of static's best three plays and the sims'
picks.

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=400 EQNET_STRIDE=3 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=86 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=1 EQNET_ORACLE_ALWAYS=1 EQNET_ROLLOUT_NET=0 \
EQNET_DUMP=1 EQNET_SKIP_OWN=1 EQNET_PLAYER_ITERATIONS=100000 \
EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Analysis: `python3 lab/bingo_window/analyze_horizon.py $OUT`

## F. Pre-endgame labels with solved endgames

Labels for the net at 1 to 7 tiles in the bag: `./bin/magpie_test eqnetdata`
with `EQNET_LABEL_SOLVED=1` (`test/eqnet_data_test.c`). The candidates are
static's best 12 plays, static with the pre-endgame table, and one more where
it is not among them: the best play that leaves a tile in the bag, or the
best that empties it. Each candidate is played out on the same 32 deals of
the unseen tiles: the opponent redraws, both players play their top static
play (table on) while the bag holds tiles, and the endgame is then solved 2
plies deep. With 1 or 2 tiles in the bag every deal is played instead (8 and
72). The label is the mover's mean change in spread.

A position takes about 5 CPU-seconds on average (some take 45) and a process
holds about 0.65 GB. A process takes about 20 s to start.

Setup on a helper machine: this commit, `make magpie_test
BUILD=no_pgo_release`, and `data/` as for main with CSW24, its `.wmp` and
the pre-endgame table. The table must be the shipped one:
`shasum -a 256 data/strategy/CSW24_pegadjust.csv` gives
`114f1f0a5978a9afcc4db64ced77ebdb99c88082f3e77b9069f747f1fd7b2c30`.

Run everything from the repository root and from bash (zsh does not split a
variable that holds several words). `$OUT` is an existing directory for the
output.

Seeds: every process on every machine has its own `EQNET_SEED`, never 0.
9201 to 9210 are in use on the M5. The M4 uses 9301 + k and the M2 uses
9401 + k, with k = 0, 1, 2, ... for its processes, one process per core.

### Check the machine first (about a minute)

The first 10 positions of seed 9201 must come out as on the M5:

```
EQNET_OUT=$OUT/ref.txt EQNET_POSITIONS=10 EQNET_SAMPLES=32 EQNET_NUMPLAYS=12 \
EQNET_SEED=9201 EQNET_MIN_BAG=1 EQNET_MAX_BAG=7 EQNET_STRIDE=1 \
EQNET_LABEL_SOLVED=1 \
EQNET_SET="-poolshift exact -pegadjust CSW24_pegadjust -threads 1 -path ./data" \
./bin/magpie_test eqnetdata > $OUT/ref.log 2>&1
grep "^[PC] " $OUT/ref.txt | cut -d" " -f1-9 \
  | diff - lab/bingo_window/solved_ref_s9201.txt && echo same
```

If they differ, the build or the data is not the same as on the M5: find out
why before starting the run.

### Labels

One process on one core, with its `$SEED`:

```
EQNET_OUT=$OUT/low_s$SEED.txt EQNET_POSITIONS=100000 EQNET_SAMPLES=32 \
EQNET_NUMPLAYS=12 EQNET_SEED=$SEED EQNET_MIN_BAG=1 EQNET_MAX_BAG=7 \
EQNET_STRIDE=1 EQNET_LABEL_SOLVED=1 \
EQNET_SET="-poolshift exact -pegadjust CSW24_pegadjust -threads 1 -path ./data" \
nice -n 3 ./bin/magpie_test eqnetdata > $OUT/low_s$SEED.log 2>&1 &
```

The first line of `$OUT/low_s$SEED.txt` must say `numplays=12`, the seed, and
`label=solved endgame_plies=2 exact_max_bag=2 pegadjust=CSW24_pegadjust
eqnet=0`. A run without `-pegadjust CSW24_pegadjust` stops at once. The log
gets one `eqnetdata: position` line per finished position. Stop a process
with `kill`; it never finishes by itself.

`solved_labels.sh` starts these for a run of seeds and kills them at a
deadline (local time), for example 10 processes on the M4 and 8 on the M2:

```
nohup bash lab/bingo_window/solved_labels.sh $OUT 9301 10 "2026-12-09 07:00" > /dev/null 2>&1 &
nohup bash lab/bingo_window/solved_labels.sh $OUT 9401 8 "2026-12-09 07:00" > /dev/null 2>&1 &
```

To stop earlier: `touch $OUT/STOP`. Progress:
`grep -c "eqnetdata: position" $OUT/low_s*.log`.

### Features, after the label processes have stopped

A stopped process leaves a file that ends in the middle of a position.
`solved_trim.py` cuts it back to the positions its log says were written in
full and prints the seed and that count, `$COUNT`. The feature pass replays
the same games on the same machine and writes the same rows:

```
python3 lab/bingo_window/solved_trim.py $OUT $SEED
EQNET_OUT=$OUT/low_s${SEED}_f2.txt EQNET_POSITIONS=$COUNT EQNET_SAMPLES=32 \
EQNET_NUMPLAYS=12 EQNET_SEED=$SEED EQNET_MIN_BAG=1 EQNET_MAX_BAG=7 \
EQNET_STRIDE=1 EQNET_LABEL_SOLVED=1 EQNET_FEATURES_ONLY=1 \
EQNET_SET="-poolshift exact -pegadjust CSW24_pegadjust -threads 1 -path ./data" \
./bin/magpie_test eqnetdata > $OUT/low_s${SEED}_f2.log 2>&1
python3 lab/bingo_window/solved_check.py $OUT $SEED
```

It takes about 2 s per 100 positions. `EQNET_LABEL_SOLVED=1`, `EQNET_NUMPLAYS`
and `EQNET_SET` must be those of the label run, or the rows do not match.
`solved_check.py` compares the two files row by row and must end with
`problems 0`.

All of a directory's seeds at once (trim, features, check):

```
bash lab/bingo_window/solved_features.sh $OUT
```

Send back `low_s<seed>.txt` and `low_s<seed>_f2.txt` for every seed.

### The files

`low_s<seed>.txt` has the rows of the sim labels (`P` for a position, `C`
for a candidate). Counting the `C` as field 1, these fields of a `C` row
differ from a sim label's: 3 is static's rank of the play (12 = the added
play that leaves a tile in the bag, 13 = the added play that empties it), 4
the label, 5 its standard error (0 where every deal was played), 6 the share
of deals won, a tie counting half, and 7 static equity with the table (a pass
has the sentinel -2147483.646). After each `C` row comes `D <position>
<rank>` and one number per deal: the mover's change in spread in that deal,
the same deals in the same order for every candidate of a position.

## G. Recomputing the net's inputs for scored positions

The section E files hold the net's correction for each of a sim's candidates
(`e` lines), not the inputs behind it. `EQNET_REPLAY` replays the same games
from a section E file and writes the inputs: it plays the turns that were not
sampled as the run did (the same sim, the same seed), and at each sampled
position runs no long sim and no playouts but reads the position's lines from
the file, finds its moves among the generated moves by their text, writes
feature lines and plays the move the run played (simt0's pick, its `k` line).
About 0.26 CPU-seconds a position (one core a file), so minutes for a night
of section E output. It needs this commit's `test/sim_oracle_test.c`; build
with `make magpie_test BUILD=no_pgo_release`.

1. Snapshot the dumps, cut back to complete positions (safe while the section
   E run is still writing; it only reads `$OUT`):

```
python3 lab/bingo_window/snap_cut.py $OUT $SNAP
```

2. Replay each file. `$SEED` is the `EQNET_SEED` of the run that wrote
   `f_$K.txt`; every other setting is section E's, with `EQNET_REPLAY` added
   and `EQNET_OUT` pointing at the new file. A wrong seed or setting is
   caught at once: the replay stops with "SIMORACLE replay diverged".

```
mkdir -p $FEAT
MAGPIE_RERANK_K=3 EQNET_REPLAY=$SNAP/f_$K.txt EQNET_OUT=$FEAT/f_$K.txt \
EQNET_POSITIONS=100000 \
EQNET_SAMPLES=400 EQNET_STRIDE=3 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=86 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=1 EQNET_ORACLE_ALWAYS=1 EQNET_ROLLOUT_NET=0 \
EQNET_DUMP=1 EQNET_SKIP_OWN=1 EQNET_PLAYER_ITERATIONS=100000 \
EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $FEAT/f_$K.log 2>&1 &
```

   The last line of `$FEAT/f_$K.log` must read "SIMORACLE replay complete"
   with every "differs" and "not found" count 0.

3. Verify against the snapshot, from the files alone (bag and margin against
   the `P` line; each `x` line's move, static equity to three decimals and
   correction to four against its `e` line; with `--weights`, the net
   evaluated in Python on the written inputs against the correction):

```
python3 lab/bingo_window/verify_replay.py $SNAP $FEAT \
  --weights lab/bingo_window/gn_open_x.txt
```

   It must end with "ALL VERIFIED". A third directory argument writes the
   feature files with only the positions that verify.

Send back `$SNAP` and `$FEAT` together: position numbers restart in each
file, and a feature file's positions are its snapshot file's.

### Lines of a feature file

Position numbers are the snapshot file's. Fields are separated by one space.

- `h inputs <N> lanes 12 pick simt0 weights <file>`: once, first.
- `q <pos> <bag> <margin> <tiles on board> <unseen total> <12 lane totals>`:
  one a position. Bag and the mover's margin are the `P` line's; unseen is
  the bag plus the opponent's rack. The lane totals are the board's
  bingo-window features before the move (`EqRerankPosition.before`), summed
  over the 30 lanes:
  0 seven-tile windows; 1 their playability by share; 2 eight-letter windows;
  3 their playability by share; 4 lanes with a window; 5 playability by share
  times the window's word multiplier, both lengths; 6 fillable seven-tile
  windows; 7 fillable eight-letter windows; 8 lanes with a fillable window;
  9 seven-tile playability by rack; 10 eight-letter playability by rack;
  11 playability by rack times the word multiplier, both lengths.
  A seven-tile window is seven empty squares in a lane, at least one beside a
  tile of a neighbouring lane, with no tile just before or after; an
  eight-letter window is eight squares with exactly one tile, likewise.
  Playability by share is the product over the window's empty squares of the
  share of the unseen tiles its cross set admits; by rack, the product over
  its constrained squares of the chance that seven tiles drawn from the
  unseen hold one the square admits. Fillable: seven or more tiles unseen,
  playability above 0, and distinct unseen tiles fit its constrained squares.
- `x <pos> <is_scored> <score> <tiles played> <static equity> <net correction> <N inputs> | <move>`:
  one for each `e` line, in the `e` lines' order (the sim's 15 candidates).
  `is_scored` is 1 when the move has a `C` line with playouts. Static equity
  (with the table `EQNET_TABLE`) and the correction are printed as the `e`
  line prints them. The move is everything after `| `.
- `y ...`: the same columns, for a scored move that is not among the sim's
  candidates and so has no `e` line (2 of 7,329 scored moves here); its
  static equity and correction have nothing in the dump to be checked
  against.

The inputs are the net's own, in the weights file's order, before the net
normalizes them. `gn_open_x.txt` is stored in the 44-input layout with a
`power` row of zeros, which makes input 25 always 0: the "43 inputs" are the
other 43. By index:

- 0 score; 1 tiles played (tiles exchanged, for an exchange); 2 leave value;
  3 the rest of the static equity (equity less score and leave value); 4 bag;
  5 bag less tiles played; 6 margin plus score; 7 tiles on the board plus
  tiles played; 8 leave size; 9 leave vowels; 10 leave blanks; 11 unseen
  tiles; 12 share of vowels among the unseen. (5 and 7 count an exchange's
  tiles too: that is how the net was trained.)
- 13-18 the change the move makes to six lane totals, and 19-24 the same six
  totals after the move, in this order: fillable seven-tile windows (`q`
  total 6), seven-tile playability by rack (9), fillable eight-letter windows
  (7), eight-letter playability by rack (10), lanes with a fillable window
  (8), playability by rack times word multiplier (11). An exchange or a pass
  has changes of 0 and the `q` line's totals.
- 25 the strong-tiles input: 0 with this file.
- 26-43 the hook inputs, each `log(1 + sum)` over the empty squares whose
  cross set the move changed (all 0 for an exchange): 26 such squares; 27
  unseen tiles the squares admitted before; 28 unseen tiles they admit after;
  29 points of the unseen tiles admitted after; 30 unseen admitted after
  times (letter multiplier - 1); 31 unseen admitted after on word-multiplier
  squares; 32 squares opened (none admitted before, some after); 33 squares
  closed; 34 leave tiles admitted after; 35 leave tiles admitted on premium
  squares; 36 squares only the leave can use; 37 squares only the unseen
  can use; 38 unseen points times word multiplier on premium squares; 39 the
  sum over squares of the best one-tile score an unseen tile makes there; 40
  the sum over unseen tiles of the score each makes on each square; 41 the
  largest such score of an unseen tile on any square; 42 the same for a tile
  of the leave; 43 the sum for the leave's tiles (as 40).

## H. Leaf headroom with the referee on the pre-endgame table

Section E's referee played its full-game playouts with the players' own
table (none in this harness) while the sims used `EQNET_TABLE`. That
mismatch made up about 40% of the gap at 8-20 tiles. `EQNET_ORACLE_TABLE=1`
has the referee play with `EQNET_TABLE` too. Section E's command with that
added, at 8 to 30 tiles:

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=400 EQNET_STRIDE=2 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=30 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=1 EQNET_ORACLE_ALWAYS=1 EQNET_ORACLE_TABLE=1 \
EQNET_ROLLOUT_NET=0 EQNET_DUMP=1 EQNET_SKIP_OWN=1 \
EQNET_PLAYER_ITERATIONS=100000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Analysis: `python3 lab/bingo_window/analyze_horizon.py $OUT 8-14,15-20,8-20,21-30`
and `python3 lab/bingo_window/analyze_lambda.py $OUT 8-14,15-20,8-20,21-30`.
Section G's replay then recomputes the net's inputs for these positions
(with `EQNET_STRIDE=2 EQNET_MAX_BAG=30`, as the run had).

## I. Late-game sim arms

Variants of the 2-ply sim at 8 to 20 tiles, each run at every sampled
position with simt0's seed (the same draws), dumped in full and scored by
section H's referee. `EQNET_ARMS` is a comma-separated list of:

| arm | what it changes in the simt sim |
| --- | --- |
| `fin` | `SimArgs.finish_endgame` on: a rollout whose bag is empty at its horizon plays on to the end of the game by static equity |
| `nofin` | `finish_endgame` off |
| `mf` | `SimArgs.use_margin_forecast` on |
| `finmf` | `fin` and `mf` |
| `p4` | 4 rollout plies instead of 2 |
| `p4fin` | `p4` and `fin` |
| `peg` | `SimArgs.rerank_rollout` with the low-bag net `EQNET_PEG_WEIGHTS` on both players: the best `EQNET_PEG_K` (12) moves within `EQNET_PEG_SLACK` (12) points, at 1 to 7 tiles in the bag |
| `peg1` | `peg` with `SimArgs.rerank_reply_only`: the net chooses only the reply to the simulated play (rollout ply 0); later plies are static |
| `pegfin` | `peg` and `fin` |
| `peg1fin` | `peg1` and `fin` |
| `mid` | `rerank_rollout` with the net `EQNET_WEIGHTS`, as simn (best `MAGPIE_RERANK_K` within 3, above 7 tiles) |
| `eg0` | `SimArgs.endgame_rollout` greedy: as soon as a rollout's bag is empty (after the simulated play or any rollout ply) with the game not over, it stops its plies and plays to the end of the game by both players' best static plays, scored by the final spread (no leftover leaves; a win is a final spread above 0, a tie half) |
| `eg2` | the same, but by a 2-ply endgame solve from where the bag emptied (the referee's solver and arguments, `endgame_rollout_plies` 2, one thread, its own 1 MiB transposition table emptied for each solve), scored by the solved final spread |
| `egk<K><D>` | the same, but by a top-K greedy search from where the bag emptied (section J): `endgame_rollout` TOPK, `endgame_rollout_width` K, `endgame_rollout_plies` D, one digit each (`egk31`, `egk81`, `egk82`), scored by the search's final spread. `egk1<D>` is `eg0` |

An arm may be written `<name>@<iterations>` (for example `eg2@5000`): its
simulation runs that many iterations instead of `EQNET_PLAYER_ITERATIONS`,
and its summary line says so (`sims N at <iterations> iterations`). A rollout
whose bag does not empty within its plies ends at its horizon in the `eg`
arms as in simt. With the finish on (the default) and static rollouts, `eg0`
plays the same plays as simt and writes s and k lines byte-identical to
simt0's: the finish already plays an empty-bag horizon out by static equity,
and a game that ends within the plies is already scored by its final spread.
Only the per-ply statistics differ, which no line prints. So `eg0@N` is simt
at N iterations, the matched control for `eg2@N`. The solve's value is a
2-ply negamax whose leaves play out greedily to the end of the game, as the
referee's. `eg2` costs about 8 to 40 ms a solve, depending on the position
(about 20 ms on average); at 8 to 20 tiles 70 to 85% of a 4-ply sim's
rollouts solve, which makes an iteration about 90 times simt's.

An arm changes nothing else. In particular `finish_endgame` is the config's
except in the `fin` and `nofin` arms, and **the config's default is on**
(`-sfinish`): the simt sims of sections A to H finished their empty-bag
rollouts. So with `EQNET_SET="-poolshift exact"` the arms `fin`, `finmf`,
`p4fin`, `pegfin` and `peg1fin` repeat simt0, `mf`, `p4`, `peg` and `peg1`
exactly, and `nofin` is the arm that differs. The command below turns the
finish off for the base instead (`-sfinish false`), so that simt is the plain
2-ply sim, `fin0` is the sim of the earlier sections, and every arm is
distinct. The first `SIMORACLE simt settings` line on stderr says what the
base ran with.

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=400 EQNET_STRIDE=1 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=20 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=1 EQNET_ORACLE_ALWAYS=1 EQNET_ORACLE_TABLE=1 \
EQNET_ROLLOUT_NET=0 EQNET_DUMP=1 EQNET_SKIP_OWN=1 \
EQNET_PLAYER_ITERATIONS=30000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt \
EQNET_PEG_WEIGHTS=$LOWNET/gn_peg_W1_all_0_shrink050.txt \
EQNET_PEG_K=12 EQNET_PEG_SLACK=12 \
EQNET_ARMS=fin,mf,finmf,p4,p4fin,peg,peg1,pegfin,peg1fin \
EQNET_SET="-poolshift exact -sfinish false" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

`EQNET_PEG_SLACK` must be 1 or more: the rerank reads a slack of 0 as no
window at all (the best `EQNET_PEG_K` moves whatever their equity), so the
harness refuses it. The per-arm summary is written only when the run ends
normally: give a run its length with `EQNET_MAX_SECONDS=<n>` (no position is
started once the run is n seconds old) rather than killing it.

With the base as in the earlier sections, the distinct arms are
`EQNET_ARMS=nofin,mf,p4,peg,peg1 EQNET_SET="-poolshift exact"`. The unshrunk
low-bag net `gn_peg_W1_all_0.txt` is meant for `EQNET_PEG_K=3
EQNET_PEG_SLACK=3`.

Output: each arm writes `s` lines and a `k` line named `<arm>0`, and a `K`
line for its pick, which the referee scores with the others. simt0 and simt1
are byte-identical to a run without `EQNET_ARMS`. The low-bag net's number of
moves is set on the net (`eqnet_set_rerank_top_k`), not by `MAGPIE_RERANK_K`,
and it acts from 1 tile through `eqnet_rerank_set_min_bag_override`, both for
the arm's sim only; the players have no net and the override is off again
before the next sim.

The summary on stderr has one `SIMORACLE arm <name>` line for simt and for
each arm: sims, iterations, CPU-seconds, how often the pick is not simt0's,
and what the rollouts did (`SimRolloutCounts`, counted per sim worker):
rollouts, those whose game ended within the plies, those that reached the
horizon with an empty bag, those the finish played on, plies played, and for
each ply how often a net was asked (the player on turn has a net and the bag
is within its gates) and how often it chose another move than the best
static one; for the `eg` arms, the end-of-game rollouts, those whose bag
emptied before the horizon, the greedy plies, and the solves with their CPU
time. `SIMORACLE CPU-seconds` gives the player sims' and the referee's
totals and per position.

### Running section I on a helper machine

Use a 4-ply base (`EQNET_PLIES=4`) with the engine's default finish
(`-sfinish` on). 4 plies beat 2 at common time controls, so gains are
counted over a 4-ply sim:

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=400 EQNET_STRIDE=1 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=20 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=1 EQNET_ORACLE_ALWAYS=1 EQNET_ORACLE_TABLE=1 \
EQNET_ROLLOUT_NET=0 EQNET_DUMP=1 EQNET_SKIP_OWN=1 \
EQNET_PLAYER_ITERATIONS=30000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt \
EQNET_PEG_WEIGHTS=lab/bingo_window/gn_peg_W1_all_0_shrink050.txt \
EQNET_PEG_K=12 EQNET_PEG_SLACK=12 EQNET_PLIES=4 \
EQNET_ARMS=nofin,mf,peg,peg1,mid EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

About 55 CPU-seconds a position. Analysis:
`python3 lab/bingo_window/analyze_arms.py $OUT`.

### The end-of-game arms with a deeper referee

eg2 solves endgames 2 plies deep, exactly as the default referee does, so
score it with a deeper referee endgame (`EQNET_ENDGAME_PLIES=4`, about 7
times the referee's cost) and only where the picks differ:

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=200 EQNET_STRIDE=1 EQNET_SIM_SEEDS=1 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=14 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=0 EQNET_ORACLE_TABLE=1 EQNET_ENDGAME_PLIES=4 \
EQNET_ROLLOUT_NET=0 EQNET_DUMP=1 EQNET_SKIP_OWN=1 \
EQNET_PLAYER_ITERATIONS=30000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt EQNET_PLIES=4 \
EQNET_ARMS=eg0@2500,eg2@2500 EQNET_MAX_SECONDS=$SECONDS_LEFT \
EQNET_SET="-poolshift exact" ./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Analysis: `ARMS_BASE=eg00 python3 lab/bingo_window/analyze_arms.py $OUT 8-11,12-14,8-14`
compares eg2 with greedy end-of-game rollouts at the same 2,500 iterations;
the default base (simt0, 30,000 iterations) shows what the iteration cut
costs.

### A second referee for the net arms (`EQNET_REF2`)

The referee plays on with the base sim's own rollout policy (static plays
with the table), so an arm that changes that policy, as `peg` and `peg1` do,
can only tie or lose under it. `EQNET_REF2=1` adds a second referee whose
continuation is the low-bag net's. After each scored move's `C` line comes
`R <pos> <idx> V <values> W <wins>`: `EQNET_SAMPLES` more playouts on the C
line's seeds (the same redraw of the opponent's rack, the same bag order) in
which every static ply with 1 to 7 tiles in the bag is the low-bag net's
choice for the player on turn (`EQNET_PEG_WEIGHTS`, best `EQNET_PEG_K` within
`EQNET_PEG_SLACK`, chosen as in the peg arms' rollouts). Plies with 8 or more
tiles in the bag and the endgame solve are referee 1's. Referee 2's solves
have their own transposition table, which adds 256 MiB to a process, so that
every other line is byte-identical with and without `EQNET_REF2`. After a
position's last `R` line, `N <pos> <asked> <changed> <playouts changed>`
counts the plies at which the net was asked, those at which it chose another
move than static's best, and the playouts with such a ply. The
`SIMORACLE referee 2` line on stderr gives the totals, referee 2's
CPU-seconds, and the playouts with no changed ply whose value is not referee
1's (0 unless the two transposition tables make a solve differ).
`SIMORACLE CPU-seconds` still gives referee 1's alone.

The helper command above at 5 to 14 tiles with the peg arms:

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=100 EQNET_STRIDE=1 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=5 EQNET_MAX_BAG=14 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=1 EQNET_ORACLE_ALWAYS=1 EQNET_ORACLE_TABLE=1 \
EQNET_ROLLOUT_NET=0 EQNET_DUMP=1 EQNET_SKIP_OWN=1 \
EQNET_PLAYER_ITERATIONS=30000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt \
EQNET_PEG_WEIGHTS=lab/bingo_window/gn_peg_W1_all_0_shrink050.txt \
EQNET_PEG_K=12 EQNET_PEG_SLACK=12 EQNET_PLIES=4 \
EQNET_ARMS=peg,peg1 EQNET_REF2=1 EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Analysis: `python3 lab/bingo_window/analyze_arms.py $OUT 5-7,8-11,12-14,5-14`
then also prints, for each band, each arm's gains under referee 1 and
referee 2 side by side and the worse of the two. `snap_cut.py` does not know
the `R` and `N` lines.

A pilot of 10 positions (seeds 7801 and 7802, 5 each) took about 41
CPU-seconds a position: 21 for the player sims, 9.0 for referee 1 and 8.9 for
referee 2 (25 ms a playout for each referee, but 2.4 against 15.7 seconds a
position between the two seeds, as the endgames' cost varies). Referee 2's
net was asked at 7,032 plies and chose another move than static's best at
1,671 (24%); 1,429 of its 3,600 playouts (40%) had such a ply, and the other
2,171 all had referee 1's values.

### Running the two-referee peg run on a helper machine

Only positions where some pick differs are scored (the second base seed,
simt1, is the placebo), with 200 playouts under each referee:

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=200 EQNET_STRIDE=1 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=5 EQNET_MAX_BAG=14 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=0 EQNET_ORACLE_TABLE=1 EQNET_ROLLOUT_NET=0 \
EQNET_DUMP=1 EQNET_SKIP_OWN=1 EQNET_PLAYER_ITERATIONS=30000 \
EQNET_TABLE=CSW24_pegadjust EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt \
EQNET_PEG_WEIGHTS=lab/bingo_window/gn_peg_W1_all_0_shrink050.txt \
EQNET_PEG_K=12 EQNET_PEG_SLACK=12 EQNET_PLIES=4 EQNET_ARMS=peg,peg1 \
EQNET_REF2=1 EQNET_MAX_SECONDS=$SECONDS_LEFT EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

About 950 MB a process (referee 2 has its own endgame table). Analysis:
`python3 lab/bingo_window/analyze_arms.py $OUT 5-7,8-11,12-14,5-14`; read
the referee table under each band (gains under referee 1, referee 2 and the
worse of the two).

### The search-based referee run

The two referees above each play a fixed policy late in the game (static, or
the low-bag net), and each favours the sim whose rollouts play the same way.
A third referee plays neither: a nested sim chooses every move of a playout
while tiles remain in the bag (`EQNET_ORACLE_PLIES=8`; the nested sims are
the config's own, here 4 plies and 1000 iterations over 15 plays), and the
endgame is then solved. Same arms and positions as the two-referee run, with
128 playouts a move and no `EQNET_REF2`:

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=128 EQNET_STRIDE=1 EQNET_SIM_SEEDS=2 EQNET_SEED=$SEED \
EQNET_MIN_BAG=5 EQNET_MAX_BAG=14 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=8 \
EQNET_ORACLE_STATIC=0 EQNET_ORACLE_TABLE=1 EQNET_ROLLOUT_NET=0 \
EQNET_DUMP=1 EQNET_SKIP_OWN=1 EQNET_PLAYER_ITERATIONS=30000 \
EQNET_TABLE=CSW24_pegadjust EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt \
EQNET_PEG_WEIGHTS=lab/bingo_window/gn_peg_W1_all_0_shrink050.txt \
EQNET_PEG_K=12 EQNET_PEG_SLACK=12 EQNET_PLIES=4 EQNET_ARMS=peg,peg1 \
EQNET_MAX_SECONDS=$SECONDS_LEFT EQNET_SET="-poolshift exact" \
./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Pilot (18 positions, 10 moves scored): about 20 CPU-seconds a position for
the sims and 13 for the referee (24 a scored move, 0.2 a playout). Analysis:
`python3 lab/bingo_window/analyze_arms.py $OUT 5-7,8-11,12-14,5-14`. The
nested sims' rollouts are static, so if this referee leans at all it leans
toward the base.

## J. Top-K greedy search at the end of the game

`src/impl/topk_search.{h,c}`: an evaluator of a position whose bag is empty,
between the greedy playout and an endgame solve. At each of the first D plies
the side to move tries its K best moves by static equity (the pass is one of
them when the side has fewer than K tile placements), below that both sides
play their best static move to the end of the game, and the value is the
negamax of the final spreads. K = 1 is the greedy playout. A side with K or
more placements never tries a pass in the searched plies, as a greedy side
never passes with a placement to play. A separate check of 2,071 exact solves
of positions of at most 8 tiles found a pass best at 82, every one with no
placement to play, so the rule lost nothing there. A node's K moves are one
generation into a list of K moves, sorted; the greedy plies use the best-move
generation of the engine's greedy playouts. The search plays on the caller's
game and takes every move back (the endgame solver's `play_move_incremental`
and `unplay_move_incremental`), so the game ends by the game's own rules:
after two scoreless turns in the pre-endgame solver's games, six elsewhere.
Alpha-beta is on; it changes neither value nor first move. A search object
holds its move lists and undo records and belongs to one worker thread.

Where it runs:

- Sim rollouts: `SimArgs.endgame_rollout = SIM_ENDGAME_ROLLOUT_TOPK` with
  `endgame_rollout_width` (K) and `endgame_rollout_plies` (D). Harness arms
  `egk<K><D>` (section I), with eg0's counters: the summary's "solves" are
  the searches and "greedy plies" the moves they played.
- Pre-endgame solver: `MAGPIE_PEG_TOPK="K,D"` (K from 1 to 16, D from 0 to
  8), read once a solve. Every greedy playout then stops at its first ply
  with an empty bag and takes the search's value from there. The plies before
  it stay greedy and shared as before; the orderings of one split that reach
  the mover's answer with an empty bag share the search's value. Unset,
  nothing changes. Three limits:
  - The shared value needs a candidate that leaves 2 or more tiles in the
    bag. The `peg` command's default candidates leave at most 1 and never
    reuse a value; the play chooser's and `peg all`'s do.
  - Under the pessimistic opponent model only the trial rollouts search. The
    line the playout itself plays stays the mover's best static move against
    the opponent's worst reply, after the bag empties too, so its value is no
    longer bound to be at most the rational playout's when K is above 1. The
    play chooser uses the rational model.
  - A search runs to its end: a stop or a deadline is seen before and after
    it. That is under a millisecond at the widths measured here; a separate
    check timed one search of a long endgame at 27 ms with `16,8`.
- `src/impl/play_chooser.c` here has `PLAY_CHOOSER_ENDGAME_TT_FRACTION` at
  0.006 (main: 0.2), a 256 MiB endgame table a chooser, so that several timed
  autoplay games fit in memory. Research only. Every arm of the timed pairs
  below has it, so they compare like with like, but their results are not
  comparable with a build at 0.2.
- `MAGPIE_PEG_STAGE_LOG=<file>` (also `play_chooser.c`, research only)
  appends one line to the file for each pre-endgame solve a chooser runs:
  tiles in the bag, whether it was asked for the greedy seed alone, the
  deepest stage its result comes from (0 is the seed), whether the budget cut
  that stage short, the candidates of the result, the budget and the time
  taken in seconds. `lab/bingo_window/peg_stages.py` sums a run's file by
  tiles in the bag. Unset, nothing is written.

### Checks

```
TOPK_OUT=$OUT/check.txt TOPK_POSITIONS=1000 TOPK_SEED=$SEED TOPK_SOLVES=0 \
./bin/magpie_test topkeval
```

At every position (static self-play, the first position of a game with an
empty bag), for the game as it is and as a game that ends after two scoreless
turns: a search of width 1 returns the value and first move of the greedy
playout that `get_top_equity_move` and `play_move` play; a search of depth 1
is never below it; alpha-beta returns plain negamax's value and first move;
the game is as it was after every search; and at the position and every
position of its greedy playout, a generation into a list of K moves gives the
best K of a generation of every move, in order (K of 2, 3, 4 and 8), the
first of them the best-move generation's move. It ends with "TOPKEVAL all
checks passed" or dies. Passed at 3,180 positions (seeds 101 to 106), 15 or
16 searches each with and without alpha-beta; at 1,200 more (seed 201) with
the lists compared at 6,250 positions along the playouts; and at 150 under
the address and undefined-behaviour sanitizers.

In the sims, `egk1<D>` writes eg0's lines byte for byte (and eg0 simt0's):
`EQNET_ARMS=eg0,egk11,egk14,egk18,egk10` at 1 to 14 tiles, 60 positions at
2,500 iterations, 146,710 end-of-game rollouts an arm.

In the pre-endgame solver:

```
TOPK_OUT=$OUT/dump_unset.txt TOPK_POSITIONS=28 TOPK_SEED=7 \
./bin/magpie_test pegtopkdump
MAGPIE_PEG_TOPK=1,1 TOPK_OUT=$OUT/dump_11.txt TOPK_POSITIONS=28 TOPK_SEED=7 \
./bin/magpie_test pegtopkdump
grep -v "^U" $OUT/dump_unset.txt | shasum; grep -v "^U" $OUT/dump_11.txt | shasum
```

writes, at positions with 1 to 4 tiles in the bag, every candidate's win
share, spread and counts from three solves (greedy seed, pessimistic seed,
two cascade stages): the same with `1,1` and `1,4` as unset (1,456 candidate
lines in the first run), different with `2,2`. A later run of 14 positions
of seed 7 gave the same 728 candidate lines with the switch unset, with
`1,1`, and from the build before with this test added (37125627 and the
candidate sort); `2,2` changed 600 of them and `4,1` 615.
`MAGPIE_PEG_TOPK=2,2 ./bin/magpie_test pegshared` runs the main suite's check
that scenarios have the same values with and without their shared plies,
which covers the shared search value. `./bin/magpie_test peg` passes with the
switch unset and at `1,1`, with the results of the build before.

### Accuracy and cost

```
TOPK_OUT=$OUT/acc_s$SEED.txt TOPK_POSITIONS=600 TOPK_SEED=$SEED \
TOPK_REF_BUDGET=4000000 ./bin/magpie_test topkeval > $OUT/acc_s$SEED.log 2>&1 &
python3 lab/bingo_window/analyze_topk.py $OUT/acc_s*.txt
```

About 2.2 CPU-seconds a position, nearly all of it the solves. 2,494
positions where the bag has just emptied (static self-play, CSW24, seeds 101
to 106), value for the player on turn in final spread. Reference: an endgame
solve to the end of the game within 4,000,000 move generations (1.8 s a
position), proven exact at 2,075 positions (83%); at the others the value
the solver held when the budget stopped it, reported at the deepest depth it
finished (5 to 11 plies at 240, 4 plies at 154), or the complete 4-ply solve
where it finished fewer than 4 (25). The held value is that depth's, or that
of a root move the depth the budget cut had already proved better
(`adopt_unfinished_depth_best` in `endgame.c`): at 5 of the 154 it is 2 to 6
points above the complete 4-ply solve's. Sign: the share of the 2,485
positions the reference calls a win or a loss where the evaluator's value has
that sign. CPU microseconds are one evaluation straight after the game's
static plays, as a rollout arrives at the position. Standard errors follow
the +-.

| evaluator | mean abs error | mean error | sign right % | CPU us | x greedy |
| --- | --- | --- | --- | --- | --- |
| greedy (K=1) | 7.92 +-0.25 | -6.38 | 96.78 +-0.35 | 58.8 +-1.0 | 1 |
| K=2 D=1 | 5.87 +-0.21 | -3.75 | 97.87 +-0.29 | 88.9 +-1.3 | 1.5 |
| K=3 D=1 | 5.06 +-0.19 | -2.63 | 98.27 +-0.26 | 114.4 +-1.6 | 1.9 |
| K=4 D=1 | 4.68 +-0.18 | -1.92 | 98.31 +-0.26 | 140.1 +-1.9 | 2.4 |
| K=6 D=1 | 4.17 +-0.17 | -0.91 | 98.35 +-0.26 | 193.0 +-2.7 | 3.3 |
| K=8 D=1 | 3.92 +-0.16 | -0.26 | 98.39 +-0.25 | 241.8 +-3.4 | 4.1 |
| K=2 D=2 | 5.80 +-0.21 | -4.44 | 97.99 +-0.28 | 101.3 +-1.5 | 1.7 |
| K=3 D=2 | 4.89 +-0.19 | -3.62 | 98.43 +-0.25 | 149.5 +-2.2 | 2.5 |
| K=4 D=2 | 4.36 +-0.18 | -3.19 | 98.51 +-0.24 | 200.7 +-2.9 | 3.4 |
| K=8 D=2 | 3.15 +-0.15 | -2.20 | 98.67 +-0.23 | 437.0 +-6.6 | 7.4 |
| K=2 D=4 | 5.71 +-0.21 | -4.28 | 98.11 +-0.27 | 109.4 +-1.7 | 1.9 |
| K=3 D=4 | 4.78 +-0.19 | -3.45 | 98.47 +-0.25 | 178.1 +-2.8 | 3.0 |
| K=4 D=4 | 4.26 +-0.18 | -2.99 | 98.55 +-0.24 | 266.2 +-4.5 | 4.5 |
| K=8 D=4 | 2.97 +-0.14 | -1.96 | 98.79 +-0.22 | 841.8 +-17.4 | 14 |
| 2-ply solve (the sim's SOLVE mode) | 1.73 +-0.07 | -1.66 | 99.36 +-0.16 | 24,130 +-837 | 410 |
| 4-ply solve (the same, 4 plies) | 0.11 +-0.02 | -0.08 | 99.96 +-0.04 | 280,318 +-27,003 | 4,766 |

Width is what buys accuracy, and depth buys more the wider the search. In
paired differences of absolute error, a second move at depth 1 takes off 2.05
+-0.14 points. A second ply takes off 0.07 +-0.05 at K=2, 0.17 +-0.06 at
K=3, 0.32 +-0.07 at K=4 and 0.77 +-0.09 at K=8, and plies 3 and 4 another
0.09 to 0.18 (+-0.03). Going from 1 ply to 4 thus removes 3%, 6% and 9% of
the depth-1 error at K of 2, 3 and 4, and 24% at K=8 (3.92, 3.15, 2.97 at D
of 1, 2, 4). Greedy undervalues the player on turn by 6.4 points on average;
depth 1 searches only that player's first move, which takes the error out of
the mean (K=8: -0.26) but not out of the positions. The widest searches here
close about 60% of greedy's error at 7 to 14 times its cost; the 2-ply solve
closes 78% at 410 times. On the positions proven exact alone the rows are the
same within their errors (greedy 7.87, K=8 D=2 3.07, 2-ply solve 1.67, 4-ply
solve 0.08).

The machine was under other load throughout (load average 12 to 38 on 18
cores), so the microseconds are high; their ratios are the measurement.
Seed 102 stops at 114 positions: its next (a stuck tile opposite a blank)
had no 4-ply solve after 30 minutes. `TOPK_SOLVE_SECONDS` (60) now stops such
a solve and the analysis leaves it out; none of the later 780 positions
reached it.

### Speeds

Sims, the helper command below at 10 positions (seed 6001, 8 to 14 tiles, 98%
of rollouts go to the end of the game), iterations per CPU-second: eg0 9,570;
egk21 8,160; egk31 7,170; egk22 7,700; egk24 7,480; egk41 6,500; egk32 6,470;
egk34 5,910; egk42 5,470; egk61 5,450; egk81 4,750; egk82 3,300; egk84 2,120;
eg2 92.

Pre-endgame solver, greedy seed (every scenario) of static's best 30 moves
and the pass at 11 positions with 2 to 4 tiles in the bag, process CPU:
unset 29.9 us a scenario, `2,2` 39.9 (1.33 times), `3,2` 55.9 (1.87), `8,1`
96.8 (3.24). The peg command with `-pegtlim 5 -threads 1` at three positions
(unknown opponent rack), candidates the seed scored in the 5 seconds: 2 in the
bag 6,600 unset, 3,570 at `2,2`, 2,280 at `3,2`, 1,400 at `8,1`; 3 in the
bag 672, 459, 334, 188; 4 in the bag all 173 in 3.1 s unset, 167, 102 and 64
of them in 5 s.

Both were run again with `4,1`, the settings side by side. The greedy seed at
the same 11 positions: unset 28.0 us a scenario, `2,2` 37.5 (1.34 times),
`4,1` 50.0 (1.79). And `1,1`, whose values are unset's, 25.8 against unset's
30.3 in a run of the two (0.85 times; 0.83 at 4 tiles in the bag). The timed
peg command, the median of three repetitions: 2 in the bag 7,444 unset, 3,721
at `2,2`, 3,046 at `4,1`; 3 in the bag 764, 492, 347; 4 in the bag all 173 in
3.0 s unset and in 4.7 s at `2,2`, 108 of them in 5 s at `4,1`. By
candidates scored a second `4,1` gets 0.35 to 0.54 of unset's and `2,2` 0.49
to 0.71, a steeper cost than the 1.79 and 1.34 times of the seed over
static's best 30 moves. A separate check with every candidate, as the play
chooser solves (`peg all`), and a 3-second limit agrees: 3 in the bag 358
unset, 248 at `2,2`, 198 at `4,1`; 4 in the bag 209, 160, 115. So of the
three settings of the timed pairs below, `4,1` is the dearest in the solver.

### Launch commands

The sim arms, as "The end-of-game arms with a deeper referee" with eg0 at
the same iterations as the control:

```
MAGPIE_RERANK_K=3 EQNET_OUT=$OUT/f_$K.txt EQNET_POSITIONS=100000 \
EQNET_SAMPLES=200 EQNET_STRIDE=1 EQNET_SIM_SEEDS=1 EQNET_SEED=$SEED \
EQNET_MIN_BAG=8 EQNET_MAX_BAG=14 EQNET_END_BAG=100 EQNET_ORACLE_PLIES=0 \
EQNET_ORACLE_STATIC=0 EQNET_ORACLE_TABLE=1 EQNET_ENDGAME_PLIES=4 \
EQNET_ROLLOUT_NET=0 EQNET_DUMP=1 EQNET_SKIP_OWN=1 \
EQNET_PLAYER_ITERATIONS=30000 EQNET_TABLE=CSW24_pegadjust \
EQNET_WEIGHTS=lab/bingo_window/gn_open_x.txt EQNET_PLIES=4 \
EQNET_ARMS=eg0@2500,egk31@2500,egk81@2500,egk82@2500 \
EQNET_MAX_SECONDS=$SECONDS_LEFT \
EQNET_SET="-poolshift exact" ./bin/magpie_test simoracle > $OUT/f_$K.log 2>&1 &
```

Analysis: `ARMS_BASE=eg00 python3 lab/bingo_window/analyze_arms.py $OUT
8-11,12-14,8-14`. The arms are compared at equal iterations; at equal time
egk31, egk81 and egk82 get 0.75, 0.50 and 0.34 of eg0's (0.77, 0.51 and 0.35
over the 34 positions of the pilot below).

Size the run by the referee and its tail, not by the sims. A pilot of this
command (4 processes, seeds 6401 to 6404, `EQNET_MAX_SECONDS=600`, load
average 25 to 32 on 18 cores) started 54 positions and completed 52. The
referee scores only the positions where the picks differ, 16 of the 54. In
the two processes that ended by themselves (34 positions) the sims took 7.9
CPU-seconds a position and the referee 25: 10 in one and 66 in the other, 39
a scored move. The other two were each 19 minutes into the 200 playouts of
one move when they were stopped, 13 minutes after the limit. All four used
3,500 CPU-seconds, 67 a completed position, and made 44 positions a
process-hour.

The tail is the referee's endgames: it solves them 4 plies deep with no
deadline, and a few moves take most of its time. The earlier run of this
referee with the arms eg0 and eg2 (section I's command: 18 processes for 5.3
hours on the same machine) took 32 to 179 CPU-seconds a position for the
referee in the 11 processes that ended by themselves (77 overall, 101 a
scored move). Six of the other seven had written nothing for between 18
minutes and 3.3 hours when those 11 ended: each was still on one position,
and none had failed. That run made 18 positions a process-hour with sims of
48 CPU-seconds a position; with this command's 8 that would be about 26.

`EQNET_MAX_SECONDS` only keeps a process from starting a position: the one
under way is finished, however long it takes. So give it less than the time
there is, and stop the processes that are still running when the time is up.
They write no summary line, but `analyze_arms.py` reads the complete
positions of their files (all 52 here). Do not size a run from a few
positions: 2 gave 3.3 CPU-seconds a position for the sims and 8.8 for the
referee. CPU-seconds also rise with the machine's load: the base sim made
6,000 iterations a CPU-second in the pilot and 15,000 on a quieter machine.

Timed pre-endgame pairs: the timed player against static equity from 4 tiles
in the bag, the same seeds in every arm. Run them as
`lab/bingo_window/TIMED_PAIRS.md` runs its two builds: the arms started
together, at normal priority, so that they meet the same machine. That file
and `paired.py` are in the research branch from 9eace631 on, which this
section's tree (cut from 37125627) lacks: until the two are one branch, set
`PAIRED` to that commit's copy. Here the arms are one build and differ only
in the environment. There are four: the switch unset, unset a second time,
`2,2` and `4,1`. The second unset arm is the noise floor. The solves are
limited by the clock, so two runs of one arm on the same seeds differ (in a
2-pair check two unset runs differed in 1 game of 4), and a difference
between arms is read against the difference between those two.

```
PAIRED=lab/bingo_window/paired.py
RUN='set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 best -r2 best -numplays 1 -threads 2 -savesettings false
autoplay games 200 -gp true -seed 42 -hr true -apstaticbag 4 -pc1 13600 -pc2 -1 -otpenalty 0 -otperiod 1 -pfrequency 1'
rm -f $OUT/ev_*_13600.stages
echo "$RUN" | MAGPIE_PEG_STAGE_LOG=$OUT/ev_unset_13600.stages \
  /usr/bin/time -l ./bin/magpie \
  > $OUT/ev_unset_13600.out 2> $OUT/ev_unset_13600.err &
echo "$RUN" | MAGPIE_PEG_STAGE_LOG=$OUT/ev_unset2_13600.stages \
  /usr/bin/time -l ./bin/magpie \
  > $OUT/ev_unset2_13600.out 2> $OUT/ev_unset2_13600.err &
echo "$RUN" | MAGPIE_PEG_TOPK=2,2 MAGPIE_PEG_STAGE_LOG=$OUT/ev_k22_13600.stages \
  /usr/bin/time -l ./bin/magpie \
  > $OUT/ev_k22_13600.out 2> $OUT/ev_k22_13600.err &
echo "$RUN" | MAGPIE_PEG_TOPK=4,1 MAGPIE_PEG_STAGE_LOG=$OUT/ev_k41_13600.stages \
  /usr/bin/time -l ./bin/magpie \
  > $OUT/ev_k41_13600.out 2> $OUT/ev_k41_13600.err &
wait
python3 $PAIRED $OUT \
  "unset again against unset (noise floor), clock 13600 ms" ev_unset_13600 ev_unset2_13600 \
  "2,2 against unset, clock 13600 ms" ev_unset_13600 ev_k22_13600 \
  "4,1 against unset, clock 13600 ms" ev_unset_13600 ev_k41_13600
python3 lab/bingo_window/peg_stages.py $OUT \
  ev_unset_13600 ev_unset2_13600 ev_k22_13600 ev_k41_13600
```

The stage files are appended to, hence the `rm`. Four arms at 2 threads are
8 threads, the load of TIMED_PAIRS.md's two arms at 4. The games are bound by
the clock: 4 pairs took 25 seconds an arm in a check, so 200 take 20 to 35
minutes. An arm at 2 threads holds 3.1 to 3.3 GB, and 2.1 GB more for each
solve that is past its seed at once (the solver's own endgame table, 2^27
entries on a 48 GB machine): at most 7.5 GB an arm and 30 GB for the four.

Read the stage lines before the pairs. A solve whose result is the seed's
chose its move by greedy or top-K values alone, from as many candidates as
its budget reached. One that got past the seed chose among the seed's
survivors by solved endgames, and there the switch decides only which
candidates survive and how the plays that leave tiles in the bag are valued.
The seed costs more a candidate with the switch set (see Speeds), so fewer
solves may get past it. The pairs therefore measure the switch's whole effect
at this clock, values and cost together, not the effect of better values
alone. A longer clock (TIMED_PAIRS.md's 68000 or 339000) gives the seed more
room.

The command was checked at 4 pairs, niced on a busy machine, two arms at a
time: no overtime, 5.4 to 5.8 s of the 13.6 s clock used a game, 5.2 GB an
arm. All 4 pairs were identical between the two unset arms, 3 between `2,2`
and unset, 2 between `4,1` and unset. Each stage file had 7 solves, with
budgets of 4.5 s at 3 tiles in the bag and 6.8 s at 2 and 1, all used in
full. The 4 solves at 1 tile got past the seed in every arm and the one at 2
tiles in none; of the 2 at 3 tiles, one did in both unset arms and at `2,2`
and neither at `4,1`. That is too few to read, and a niced solve gets less
done than one at normal priority.
