# Sim spread weight: 0.5 against 0.1, head to head

Question (2026-12-15): MAGPIE's default spread weight in the sim's blended
utility (`-uspread`) is 0.5; macondo's is 0.1, and zigcore's DECISIONS.md
reports that 0.5 gives up about 4× more win % than 0.1 for a little more
equity. Should MAGPIE's default move to 0.1?

The July sweep that chose 0.5 (branch `sigmoid-utility-sweep-v2`,
`notes/sigmoid_utility_sweep.md`) played each weight against pure win%
(`-uspread 0`), never 0.5 against 0.1. This plays them against each other.

## Method

Autoplay game pairs (`-gp true`), CSW24 with the wordmap, both players
simming every move: P1 `-uspread1 0.5`, P2 `-uspread2 0.1`, both
`-uwin 1 -uspreadscale 100`. 15 plays, `-mi 10`, no stopping condition or
time limit (an iteration cap per move), one thread a game (`-mtmode pgp`,
10 games at a time). Sim inference off (`-sinfer false`): with it on, a
game costs about 100 times as much, and the weight acts on the rollouts
either way. Each arm ran in chunks with seeds of their own, so the spread
per pair has a batch-means standard error.

- Arm 1: 2 plies, 1000 iterations a move, 20 chunks of 300 pairs
  (seeds 100–119).
- Arm 2: 4 plies, 4000 iterations a move, 12 chunks of 100 pairs
  (seeds 200–211).

```
./bin/magpie autoplay games 300 -gp true -seed 100 -pl1 2 -pl2 2 -i1 1000 -i2 1000 \
  -lex CSW24 -wmp true -sinfer false -s1 equity -s2 equity -r1 all -r2 all \
  -np1 15 -np2 15 -mi1 10 -mi2 10 -sc1 none -sc2 none -tl1 0 -tl2 0 \
  -uspread1 0.5 -uspread2 0.1 -threads 10 -mtmode pgp
```

Wins count the games where a pair's two games diverged (in a pair that
didn't, each side wins one). A no_pgo_release build took 1.4 h for arm 1
and 2.4 h for arm 2 on 10 threads.

## Results

| Arm | Games | 0.5's share of decisive games | Spread per pair for 0.5 | Average score 0.5 / 0.1 |
|---|---|---|---|---|
| 2 plies, 1000 iterations | 12,000 | 50.13% ± 0.48 (5489–5460, 39 ties) | +2.65 ± 1.02 | 452.1 / 450.9 |
| 4 plies, 4000 iterations | 2,400 | 49.56% ± 1.11 (1008–1026, 10 ties) | +2.93 ± 1.72 | 449.4 / 448.1 |

(± one standard error.)

Neither arm shows 0.5 losing games to 0.1: pooled, 0.5 took 6497 decisive
games to 0.1's 6486 (50.04%). A 1-point win-rate cost would be about two
standard errors in arm 1, and is not there. 0.5 scores slightly more, about
3 points a pair (2.6 standard errors in arm 1), as the July sweep found
against pure win%.

## Decision

Keep `-uspread 0.5`. The win cost reported for macondo's setting doesn't
appear in MAGPIE's sims, and 0.5 keeps its small spread gain.

Not tested: sims with inference on, and sims under a time limit rather than
an iteration cap.
