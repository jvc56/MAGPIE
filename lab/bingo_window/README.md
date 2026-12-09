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
