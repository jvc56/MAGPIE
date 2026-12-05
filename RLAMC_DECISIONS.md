# RLAMC review: decisions for Josh

Every open question from the ten-round review of `lamc-phase1`, in one
place. Each item is written to be read on its own: a short background, the
issue, the evidence, and a recommendation that says whether more testing
is needed before acting. Review IDs (for example 3.07) point at
RLAMC_REVIEW.md for the full record. Written at 122635f9 (11-28); each
section now ends with its outcome where one exists (branch HEAD 1b8581be).

## Decisions taken (Josh, 11-29)

- 1.7: match the sim, with no strength test.
- 2.3: keep `h=5` and the finish; raise the time limit for RLAMC instead.
- 2.8: separate defaults when `-rlamc` is on: a 180-second time limit, a
  per-play minimum of 50, no rollout cap.
- 3.3: not a problem; no further tests.
- 5.2: move the evidence into `docs/lamc-plan.md` and cite that.
- Everything else: as recommended below.
- Strength tests: about 25,000 RLAMC rollouts a choice (about 60 seconds'
  worth), 12 positions at a time, batches of 60 positions up to 180, with
  as many tests combined as possible: screens first, then one run at bag
  4-7 (standard sim, RLAMC with the new defaults, and the new defaults plus
  every change that passes its screen), then part 8 for 8-11, 12-15 and
  16-20. Not above 20.
- Bag 4-7 head-to-head (11-29), running at 1b8581be: arm A the standard
  sim (50,000 rollouts), arm B RLAMC with the new defaults (25,000), arm C
  the new defaults plus every change that passed its screen or was set to
  go straight in (1.1, 1.2, 1.4 at pool 16, 1.5, 2.2, 2.4), at 11,800
  rollouts so that it takes the same time per choice as B. Arm D (C plus
  `rounds=4`, for 2.1) dropped by Josh after batch 0 to save time. Stopping
  rule (Josh widened it from ±0.3): a bag stops at the end of a 60-position
  batch when, on the random-rack judge, both C - B and B - A have a 95%
  interval that excludes 0 or lies within ±0.6 win%, or at 180 positions.
  The actual-rack judge is reported alongside but is about four times as
  noisy, so it does not decide when to stop (agent's choice).
- 1.3 (Josh, 11-29): add `-lamctwins` (depth 0 rounds skip twins). It goes
  in after the bag 4-7 head-to-head, so that no running work is lost: part 8's
  RLAMC arm uses it, and it becomes the default when the losing options are
  removed. 1.6 and 2.5 stay out (Josh); 2.6 stays out.
- Part 8 (Josh, 11-29): run the bag stages in order (8-11, then 12-15, then
  16-20) and go on to the next stage only if the previous one was decisive,
  taken to mean its 95% interval for RLAMC - standard excludes 0 (either
  way) within 180 positions. An interval that stays across 0, even a narrow
  one, ends part 8 there.
- Bag 4-7 outcome (11-30). RLAMC beats the standard sim: +0.75 win%
  (SE 0.34) over 180 positions. Of the stack, only C2 goes in: depth 1 at
  ply 2 as well (2.2) and depth 0 at 256 plays with 24 rounds (2.4). Out:
  `pair` and `twin` (1.1, 1.2), which changed 5 of 60 choices and gained
  nothing; the empty-bag pool 16 and `dcache=2` (1.4, 1.5), a wash on top of
  C2 at twice the time (agent's call; see those sections). The final RLAMC
  for part 8 is the defaults plus C2 plus `-lamctwins` (1.3).
- 1.4 (Josh, 11-30): keep pool 16. RLAMC's default becomes `ebm=1,ebpool=16`
  (without `dcache=2`, which stays out), and the `ebm` and `ebpool` keys stay
  so that a user can choose pool 32 (`-rlamc ebm=1,ebpool=32`) or the old
  search (`ebm=0,ebpool=0`). So that no running work is lost, part 8's bag
  8-11 stage finishes without it (depth 1 searches at plies 0-2 reach an
  empty bag only at the low end of that range), and it joins from bag 12-15
  if that stage runs. It becomes the default in the end-of-run cleanup.
- Part 8 outcome (11-30). Bag 8-11, 180 positions, the final RLAMC (without
  pool 16) against the standard sim: +0.21 win% (SE 0.17), 95% -0.11 to
  +0.54, at 1,188 s a choice against 20 s. The interval crosses 0, so by
  Josh's rule bag 12-15 and 16-20 did not run. RLAMC is shown to be worth
  its time at bag 4-7 only (RLAMC.md, "Strength across bag stages:
  results").
- Exploitation at a nearly empty bag (Josh, 12-01). With `plies=0+1+2` a
  searched play near the end of the bag could be aimed at the static reply
  that follows it (RLAMC.md rows 104-109; PR #1042). Josh chose `lowbag`:
  RLAMC's default becomes `plies=0+1+2,lowbag=1`, so once a rollout's bag
  holds 1 tile or none, every ply and the finish are searched for both
  players. The bag 4-7 batch (60 positions) found it level with `0+1+2` and
  `0+1`, at 1.31 times the time of `0+1`. No head-to-head at equal time
  (Josh).
- The pre-endgame rule and the keys of PR #1042 (Josh, 12-02). After the
  rule's batches (RLAMC.md rows 114-120), Josh reviewed every key and
  constant the branch adds and took each recommendation:
  - `lowbag` becomes the constant `RLAMC_LOW_BAG` = 1 (values 1 to 4 and 7
    measured the same); it can no longer be turned off.
  - `minbag`, `eg` and `egply` are dropped, with the greedy endgame rule:
    `minbag` was not chosen, and `eg` gained little against the PEG judge
    (15.9 to about 13.3) at 1.74 times the time at bag 4-7.
  - `peg` stays, as `peg=1`, off by default: with 1 or 2 tiles in the bag
    the reply to the candidate (rollout ply 0 only) is the play of best
    mean win% over every way the unseen tiles could lie, each played out by
    static plays. On AEELLNT it brings `0+1+2` from 15.9 to 6.0 from the
    PEG judge; it costs about 1.15 times the time at bag 7-8 and 3.3 times
    at bag 4-6, and changed 1 of 24 batch choices.
  - Its tuning becomes constants: every play (`RLAMC_PEG_MAX_CANDIDATES`,
    the list's capacity), screened on every 8th scenario with the best 16
    valued exactly (`RLAMC_PEG_SCREEN`, `RLAMC_PEG_FINAL`), bag 1-2
    (`RLAMC_PEG_BAG`), win% alone. `pegk`, `pegscreen`, `pegfinal`,
    `pegply`, `pegeg` and `pegwin` are dropped, and `peglamc`, `pegpool`
    and `pegrounds` with the LAMC screen, which missed the best play.
  - The judge harness drops `RCR_RULE` and `RCR_PEG_SIDE`; `RCR_POS_FILE`,
    `RCR_LAST_MOVE`, `RCR_PEG_BAG`, `RCR_PEG_NESTED`, `RCR_PEG_TOP` and the
    `rlamcpeg` diagnostic stay.
- Fewer keys (Josh, 12-02; branch `rlamc-constants`, stacked on #1042).
  Settings a user will not change become constants: `keep`, `seeds`,
  `beta`, `ebm` and `ebpool`. The top-k race (`alloc`, `z`) and reply
  cache (`share`), never adopted, are removed with their code. `switch` and
  `universe` stay as keys because the tests read value gaps and run
  two-play searches with them. The `-rlamc` help presents `plies`, `peg`
  and `dcache` to users and the rest as development settings. RLAMC.md,
  "Still to tune", lists every setting and constant still to measure.
- Plies and the last two development keys (Josh, 12-02). `plies=N` now
  means rollout plies 0 to N (`0+1` is `1`), and the default is back to
  plies 0 and 1 (`plies=1`), Josh's choice. `switch` and `universe` are
  removed; the tests read candidate values directly. The RLAMC branches
  (#1042, #1043 and this) are merged into `lamc-phase1`.
- `peg` on by default where the sim starts with 7 or more tiles in the
  bag (Josh, 12-02). The 12-01 runs where plies 0 and 1 rated the exchanges
  above ALLEE had the low-bag rule off; with it on, as it now always is,
  they fall 4 to 7 points (RLAMC.md row 125). With `peg` the default sim
  chooses exch EELLNT on AEELLNT. The gate keeps the rule out of bag 4-6,
  where it cost 3.3 times the time; at bag 7-8 it cost 1.15 times and
  changed no choice in 12 positions. Not gated by a strength test beyond
  those batches.

Words used throughout:

- **Depth 0 search** (`-lamc`): at the position being simmed, it picks which
  plays (100 by default) the sim simulates. It samples a few rollouts for a
  subset of the plays and fits a model that predicts every play's value.
- **Depth 1 search** (`-rlamc`): inside each of the sim's rollouts (which
  play `-plies 5` plies after the candidate), at the plies the `plies` key
  names (by default `0+1`: the opponent's reply and the mover's next play),
  the player on turn chooses a move by a small LAMC search instead of
  playing the top static play. The other plies are static. The search
  judges 18 plays with 96 short rollouts of its own; each of those plays
  the judged play, then `h` (5) static plies, then plays on to the end of
  the game if the bag is empty. So `plies` says where in the sim's rollout
  a search happens, and `h` says how long the search's own rollouts are.
- **Surrogate**: the model both searches fit, a Gaussian process. Its baseline
  is a straight line in static equity, and each sampled play pulls its
  neighbours (plays with similar features) toward its own rollouts.
- **BAI**: the sim's allocator, which spends the rollouts left after the depth
  0 search on the 100 handed-on plays and picks the winner.
- **Head-to-head test**: before a change goes in, run the current version
  and the changed version on the same positions with 4-7 tiles in the bag
  (where RLAMC is meant to help), with the same random seeds, and compare
  which one chose better plays, by playing each chosen play out many times.
  The change goes in only if it is no worse.
- **At equal time**: in a head-to-head test of a change that makes RLAMC
  slower, the current version gets extra rollouts until both take the same
  time per choice, so the change has to win on quality, not on time spent.

## Index

| # | Item | Recommendation | More testing? | Outcome (11-29) |
|---|---|---|---|---|
| 1.1 | Depth 1 surrogate collapses onto static equity | Try `pair=1` | Yes, head-to-head test | Out (no effect in head-to-head) |
| 1.2 | Twins take depth 1's search slots | Skip twins | Yes, head-to-head test | Out (no effect in head-to-head) |
| 1.3 | Twins take depth 0's search slots | Skip twins | Yes, head-to-head test (with 1.2) | Added by Josh after bag 4-7 (part 8 uses it) |
| 1.4 | Empty-bag depth 1 decisions look at too few plays | Wider search there | Yes, head-to-head test at equal time | Pool 16 kept as default (Josh); keys kept for 32 |
| 1.5 | Decision cache freezes depth 1's noise | Cache only empty-bag decisions | Yes, head-to-head test | Out (with 1.4) |
| 1.6 | Refinement resamples settled plays | Choose by what samples could change | Yes, head-to-head test (lower priority) | Dropped after screen |
| 1.7 | Depth 1 scores the leftover differently from the sim | Match the sim | Yes, head-to-head test | Done (Josh) |
| 1.8 | Shrunk twin offsets with tiles in the bag | Drop the idea | No | Dropped |
| 1.9 | A pass's value in the surrogate | Leave as is | No | Left as is |
| 2.1 | Depth 1 rollouts a play and rounds | Try `rounds=4`, `m=6` | Yes, head-to-head test at equal time | Not tested (arm D dropped) |
| 2.2 | Depth 1 searches at plies 0 and 1 only | Try adding ply 2 | Yes, head-to-head test | In (C2) |
| 2.3 | Depth 1 horizon `h=5` with finish | Re-check against cheaper settings | Yes, head-to-head test at equal time | Kept; time limit raised (2.8) |
| 2.4 | Depth 0 surrogate capacity 128 | Try 256 with more rounds | Yes, head-to-head test (low priority) | In (C2) |
| 2.5 | Depth 1 length-scale grid | Add 4x | Yes, in the next depth 1 head-to-head test | Dropped after screen |
| 2.6 | Depth 0 samples a round (4) | Try 8 | Yes, head-to-head test | Dropped after screen |
| 2.7 | Depth 0 share of the rollouts (0.3) | Try 0.2 and 0.5 | Yes, head-to-head test | Dropped after screen |
| 2.8 | The sim's defaults leave RLAMC's final choice to luck | Separate defaults for RLAMC | Yes, head-to-head test | Done (Josh) |
| 2.9 | The depth 0 search can spend BAI's budget | Cap it at its share | Light check | Done |
| 2.10 | Depth 0 search under a time limit with standard rollouts | Leave for now | No | Left as is |
| 2.11 | A dead term in a cache key | Drop it | No (identical results) | Done |
| 3.1 | `addmoves` plays dropped with `-lamc` on | Protect them | A test only | Done |
| 3.2 | Depth 0 search runs when it cannot help | Skip it | No | Done |
| 3.3 | Target for missed plays | Set a target, run the audit | Yes | Not a problem (Josh) |
| 4.1-4.13 | Removals of dead code and options | Remove (details per item) | No (identical results) | Done |
| 5.1 | Duplicated code between the two searches | Merge | No (identical results) | Done |
| 5.2 | Code cites RLAMC.md, which is not committed | Commit it or cite lamc-plan | No | Done (Josh) |
| 5.3 | A test-only type in `src/` | Keep | No | Kept |
| 6.1-6.4 | Tests left open | Write 6.1 and 6.4, drop 6.2 and 6.3 | n/a | 6.1 and 6.4 written; 6.2 and 6.3 dropped |
| 7.1 | Fixes already in that changed choices | Keep them | Part 8 measures them | Kept; part 8 measures them |
| 8.1-8.3 | Part 8 (strength by bag) | Decide its settings and order | n/a | Bag 4-7 decisive (+0.75); bag 8-11 not (+0.21, 95% -0.11 to +0.54), so part 8 ended there |

## 1. Changes to how the searches choose

Each of these changes which plays RLAMC simulates or chooses, so each needs
a head-to-head test before it goes in.

### 1.1 The depth 1 surrogate often collapses onto static equity (3.07)

**Background.** Inside rollouts, a depth 1 search samples a few plays
(18, 4 rollouts each per round) and fits a surrogate that is meant to say
which play is best. It gives every play's n-th rollout the same random seed
(the same opponent rack and draws), so that plays are compared on equal
luck. The surrogate decides how far a play may stray from the static-equity
line by weighing the spread of the plays' results against the noise it
expects in each play's mean.

**The issue.** The surrogate treats each play's noise as if the plays had
independent luck. With shared seeds most of that luck cancels between
plays, so the real differences between plays look small next to the noise
the model assumes. The model then concludes that plays do not differ from
the static line, predicts the static line for every play, and the search
plays the top static play whatever its rollouts said.

**Evidence.** At 55430 and 60822 under the user setting, about 38% of
depth 1 searches collapsed this way (all predictions within 0.3 win% of the
line), and the collapsed searches chose the top static play 83-87% of the
time. Round 10 found that in 17-32% of depth 1 decisions at bag 1-7 the
chosen play had another play on the same 12 seeds with a higher mean. A
setting that already models the shared seeds exists, `pair=1`. It was
rejected on 11-23, but that was while the surrogate was broken in another
way (logs 78-80), so the old result says nothing now. Measured since, on
single depth 1 decisions at 60822: `pair=1` gained +0.5 utility points a
decision (SE 0.3) at no extra time.

**Recommendation.** Further testing required: a head-to-head test of
`pair=1` against the current default. If it helps, adopt it. If it does not, accept the
collapse as a known limit. This is the largest open question about the
depth 1 search.

**Phase B outcome (11-29).** In the stack. `pair=1` +0.40 (0.34) at bag 5,
-0.09 (0.33) at bag 7; with `twin=1` +0.98 (0.43) / +0.03. It is tested as
part of arm C (the stack) in the bag 4-7 head-to-head, at equal time with
plain RLAMC; results to come. Depth 1 screen: rlamctrace at 60822 (bag 5)
and 55430 (bag 7), 120 racks each, every choice valued by 1,500 common
depth 1 rollouts; gains are in win% x100 of the mover, SE in brackets. Two
positions only, so a gain specific to other positions would be missed.

**Head-to-head outcome (11-30).** Out after the bag 4-7 split. With
`twin=1`, on top of C2 at equal time: -0.04 win% (SE 0.03) over 60
positions; only 5 of 60 choices differed. No effect worth its 6% time.

### 1.2 Twins take the depth 1 search's slots (9.00)

**Background.** The surrogate knows a play only by its features (where it
goes, its score, its leave value, and so on). Anagrams placed on the same
squares, or the same word with the blank as a different letter, have
identical features: "twins". The model sees them as one point and predicts
the same value for both. Each depth 1 search has 18 play slots in all.

**The issue.** When the search picks new plays to sample, it often picks
two twins in the same round, or a twin of a play it has already sampled.
With tiles in the bag that teaches the model nothing new, and it uses a
slot that a different play could have had.

**Evidence.** At 60822, bag 4-7: 12.8% of new slots went to a twin of
another play picked that round, and 5.6% to a twin of an already sampled
play. At 55430 it was 2.7% and 0.8%. Example: 13H LET and 13H TEL picked
together.

**Recommendation.** Further testing required. With tiles in the bag, let
each round pick at most one play per feature row, the best by static
equity. Twins left out keep the shared prediction. The change is a few
lines; test it head to head together with 1.3 (the same change at depth
0), because it
changes which plays get sampled.

**Phase B outcome (11-29).** In the stack. `twin=1` +0.41 (0.27) at bag 5,
+0.01 at bag 7; with `pair=1` +0.98 (0.43) / +0.03. It is tested as part of
arm C (the stack) in the bag 4-7 head-to-head, at equal time with plain
RLAMC; results to come. Depth 1 screen: rlamctrace at 60822 (bag 5) and
55430 (bag 7), 120 racks each, every choice valued by 1,500 common depth 1
rollouts; gains are in win% x100 of the mover, SE in brackets. Two
positions only, so a gain specific to other positions would be missed.

**Head-to-head outcome (11-30).** Out after the bag 4-7 split, with 1.1
(the two were tested together): -0.04 (0.03), only 5 of 60 choices
differed.

### 1.3 Twins take the depth 0 search's slots (10.00)

**Background.** The depth 0 search can sample at most 128 different plays
(`-lamcevaluated`); at bag 5-7 it reaches that limit at round 11 of every
search, and after that it can only resample plays it already has. Twins
(plays with identical features, such as anagrams on the same squares) are
one point to the surrogate.

**The issue.** Same as 1.2: the depth 0 search spends some of its 128 slots
on twins of plays it already picked, so fewer distinct plays are ever
sampled. A twin left out is not lost: it gets the shared prediction and can
still be handed to the sim. What is lost is the distinct play its slot
would have reached.

**Evidence.** User setting, three seeds: 9.2% of new slots at 55430 and
6.0% at 60822 went to twins.

**Recommendation.** Further testing required: test it head to head
together with 1.2. The effect
is modest; raising the 128 cap (2.4) would do more.

**Phase B outcome (11-29).** Dropped. `-lamctwins` +0.03 (0.03), better at
1 of 80 positions, worse at 0: one position's worth of gain, within noise.
Depth 1's `twin=1` (1.2) stays in. Depth 0 screen: standard rollouts stood
in for RLAMC ones (which cost 79 times as much). On 80 bag 4-7 CSW24
positions, each variant's 100 handed-on plays were scored by whether they
include the best play of a 2M-rollout reference sim. The default already
hands on that play at 75 of 80 positions (mean loss 0.165 win%), so no
depth 0 option can gain more than 0.165 in this screen.

**Decision (Josh, 11-29).** Added despite the screen dropping it: it costs
no time, no position got worse, and sampling a second twin teaches the
surrogate nothing a second sample of the first would not. It goes in after
the bag 4-7 head-to-head so no running work is lost: part 8's RLAMC arm
uses it, and it becomes the default when the losing options are removed.
As a depth 0 option, the default changes every `-lamc` sim, not just RLAMC.

### 1.4 Depth 1 decisions at an empty bag look at too few plays (6.09)

**Background.** Once the bag is empty, the opponent's rack is known, so a
depth 1 rollout always plays out the same way: one rollout gives a play's
exact value (within the rollout's own model). The depth 1 search still
runs its usual shape: 18 plays, 4 rollouts each per round, 96 rollouts in
all, with the 3 repeats free thanks to a cache.

**The issue.** At an empty bag, the only source of error is which plays get
looked at, and 18 plays out of a typical 300-500 is few. Static equity is a
poor guide at that stage: the exactly best play's median static rank was
41.

**Evidence.** In 2-4.5% of these decisions the search played a losing move
when another play would have won. Spending the same 96 rollouts on about
90 different plays (one rollout each, a pool of 32) halved the average
loss per decision (0.032 to 0.016 utility at 60822; 0.029 to 0.0066 at
55430), at about 1.3 times the time per choice. Simply taking the top 96
plays by static equity was worse than the current search. Since e15e8476 the
final choice at an empty bag goes by the exact values, which makes a wider
search more useful.

**Recommendation.** Further testing required: a head-to-head test at
equal time (the extra 30% has to pay for itself), and try a cheaper middle step
(one rollout each, pool 16) alongside.

**Phase B outcome (11-29).** Pool 16 is in the stack; pool 32 is not in the
head-to-head, **against Josh's choice of testing both** (the agent's call,
open to override). Exact values on 171 NWL23 empty-bag positions:
`ebm=1,ebpool=32` +5.9 (1.4) at 6.8x the decision's time; `ebpool=16` +2.5
(0.9) at 2.1x. Whole arm at bag 4-7 and 25,000 rollouts: pool 32 took 1,174
s a choice, pool 16 686 s, plain RLAMC 325 s. At equal time pool 32 would
run on about 6,900 rollouts (25,000 x 325 / 1,174; earlier given wrongly as 3,600) against pool 16's 11,800, for a setting used
only once the bag is empty. Pool 32 can be added as its own arm if wanted.
It is tested as part of arm C (the stack) in the bag 4-7 head-to-head, at
equal time with plain RLAMC; results to come.

**Head-to-head outcome (11-30).** Out after the bag 4-7 split (agent's
call). Pool 16 with `dcache=2`, on top of C2 at equal time (12,700 rollouts
against C2's 20,000): +0.06 win% (SE 0.26), 95% -0.44 to +0.57, a wash at
twice the time. In batch 2, C1 (these two plus `pair` and `twin`, without
C2) lost to plain RLAMC by -0.29 (0.19); pooled, the two lean negative
(about -0.17 (0.15)). The empty-bag gain it showed at exact values does not
pay for the rollouts it costs at bag 4-7.

**Decision (Josh, 11-30).** Keep pool 16 as RLAMC's default, without
`dcache=2`, and keep the `ebm` and `ebpool` keys so that users can choose
pool 32. Pool 16 alone was not tested in a head-to-head; together with
`dcache=2` it was no worse than C2 at equal time (+0.06, SE 0.26).

### 1.5 The decision cache freezes depth 1's noise (5.06)

**Background.** A depth 1 decision depends on the board, the decider's
rack, the score and the scoreless-turn count. The decision cache stores
decisions under that key so a repeated decision is free. To make a cached
decision the same as a fresh one, each search is seeded from its key, so
every rollout that reaches the same key gets the same decision, including
the same mistakes.

**The issue.** The sim estimates each play's value by averaging many
rollouts, and expects the noise to shrink as rollouts are added. When many
rollouts of a play reach the same few keys (common with inference, which
limits the opponent's likely racks), they share one search's error, which
never averages out. The sim's reported standard error then understates the
real uncertainty.

**Evidence.** At 60822, bag 5, with inference: across ten seeds, a play's
win% varied 4.0 times as much (in variance) as the sim's SE claimed with
the cache on, and 1.2 times with it off. The cache saves 4-8% of the time
at bag 5 and 26% at bag 7 (with inference).

**Options.** (a) Turn the cache off. (b) Cache only decisions with an empty
bag, where the search has no randomness, so caching adds no shared error.
That keeps most of its value where it pays.

**Recommendation.** Further testing required: a head-to-head test of option
(b) against the cache as it is.

**Phase B outcome (11-29).** In the stack without a screen, as the approved
plan set (`dcache=2`). It is tested as part of arm C (the stack) in the bag
4-7 head-to-head, at equal time with plain RLAMC; results to come.

**Head-to-head outcome (11-30).** Out after the bag 4-7 split, with 1.4
(tested together): see 1.4.

### 1.6 Depth 0 refinement resamples settled plays (3.08)

**Background.** After its main rounds, the depth 0 search spends the rest
of its rollouts on "refinement": it resamples the plays nearest the cut for
the 100 handed-on places, to settle which side of the cut they fall on.

**The issue.** It picks plays by how close they sit to the cut (in standard
deviations), not by how much more rollouts could change their standing. A
play right at the cut is picked round after round however many samples it
has, while a play sampled 4 times with bad luck, about one standard
deviation below the cut, is never picked again.

**Evidence.** At 60822 (three seeds), 44-59% of the search's rollouts went
to 18-21 plays that already had 40-100 samples. Nigel's 13H REO had 4
unlucky samples in two seeds and was never resampled or handed on; in the
seed where it got 28 samples it was handed on.

**Recommendation.** Further testing required: choose refinement plays by
how much more samples would change their place (or cap samples per play),
and test it head to head. Lower priority than 1.1-1.5.

**Phase B outcome (11-29).** Dropped. `-lamcrefinecap 24` +0.03 (the same
one position as 1.3), `40` 0: no gain within noise. Depth 0 screen:
standard rollouts stood in for RLAMC ones (which cost 79 times as much). On
80 bag 4-7 CSW24 positions, each variant's 100 handed-on plays were scored
by whether they include the best play of a 2M-rollout reference sim. The
default already hands on that play at 75 of 80 positions (mean loss 0.165
win%), so no depth 0 option can gain more than 0.165 in this screen.

**Decision (Josh, 11-29).** Stays out.

### 1.7 Depth 1 scores unfinished rollouts differently from the sim (1.26)

**Background.** A rollout that has not reached the end of the game is
scored by a blend of win% (looked up from a table, using the spread plus
the value of the tiles each player keeps, the "leftover") and the spread.
The sim's own rollouts use spread alone in the spread part of the blend.

**The issue.** Depth 1 rollouts add the leftover to the spread part as well,
so depth 1 values plays slightly differently from the sim. This has been
there since the first commit and looks unintended. The docs now describe
the difference.

**Evidence.** At 55430 (bag 18), scoring depth 1 rollouts exactly as the
sim does changed the chosen play in 0.8% of depth 1 decisions.

**Recommendation.** Further testing required: match the sim for
consistency, and test the change head to head in the same run as the
others.

### 1.8 Twin offsets with tiles in the bag (5.01)

**Background.** Because twins (plays with identical features) get the same
prediction, the review added "twin offsets": each twin's prediction is
moved by how far its own rollouts sit from its twins'. With tiles in the
bag this rewarded whichever twin had luckier rollouts and chose worse plays
at every bag from 1 to 7 (for example -2.17 win%, SE 0.15, at 55430), so
the offsets are now used only at an empty bag, where rollouts are exact.

**The issue.** Whether to try a gentler version with tiles in the bag
(offsets shrunk toward zero as the model shrinks everything else).

**Recommendation.** No further testing; drop the idea. 1.2 and 1.3 deal
with twins more cheaply.

### 1.9 A pass's value in the surrogate (5.07)

**Background.** The surrogate's baseline for each play is its static
equity: score plus the value of the tiles kept. A pass keeps all 7 tiles.

**The issue.** The leave table holds values only for 1-6 tiles, so with
tiles in the bag a pass's leave value, and its static equity, come out as
0. That ties it with a bingo's empty leave, which is not a deliberate
choice.

**Recommendation.** No change and no testing. The pass is always among the
plays the search considers, and it gets sampled on its own rollouts, so a
strong pass is not lost to the baseline.

## 2. Default values (trade-offs)

### 2.1 Depth 1 rollouts per play and rounds (1.61, 3.17, 4.05)

**Background.** Each depth 1 decision runs 3 rounds of a pool of 8 plays
with 4 rollouts each (`m=4`): 96 rollouts over 18 distinct plays. These
searches take nearly all of an RLAMC sim's time, so more depth 1 rollouts
cost time almost one for one.

**The issue.** `m=4` was chosen in a test run while the depth 1 model was
broken (logs 78-80) and with a 1-ply horizon, so that evidence no longer
applies. With today's 5-ply rollouts that usually play to the end, 4
rollouts are very noisy.

**Evidence.** Measured on single depth 1 decisions at 60822 (bag 5), gain
over the default per decision (about win% points): 4 rounds +1.0 (SE 0.6)
at 1.3 times the time; `m=6` +1.2 (SE 0.5) at 1.47 times; a 36-times-larger
search +7.0. At bag 7 the gains were much smaller (4 rounds +0.3). A test
of a much bigger setting (log 83, 3.2 times the time) gained +0.57 (SE
0.48) at bag 4-7 once it reached the root choice, so decision-level gains
shrink a lot on the way to the actual choice.

**Recommendation.** Further testing required: head-to-head tests of
`rounds=4` and of `m=6` against the current default, at equal time, after 1.1 (pairing changes
the noise these settings fight).

**Phase B outcome (11-29).** Not tested; defaults stay. `rounds=4` +0.91
(0.56) at bag 5, +0.29 (0.24) at bag 7; `m=6` +1.09 (0.53) / +0.05; both at
1.4-1.7x the time; `pair=1` with `m=6` +1.78 (0.59) / +0.26 (0.30). The
agent gave 2.1 one arm, D (`rounds=4`, which did better at bag 7), and left
`m=6` out; the two screened about the same. Josh then dropped arm D after
batch 0 to save time (it took about a quarter of every position's search
time). Depth 1 screen: rlamctrace at 60822 (bag 5) and 55430 (bag 7), 120
racks each, every choice valued by 1,500 common depth 1 rollouts; gains are
in win% x100 of the mover, SE in brackets. Two positions only, so a gain
specific to other positions would be missed.

### 2.2 Depth 1 searches at plies 0 and 1 only (1.60)

**Background.** Two different settings are easy to confuse here. The
sim's rollout of a candidate play goes `-plies 5` plies past it. The
`plies` key of `-rlamc` says at which of those plies the player on turn
picks a move with a depth 1 search; by default `0+1`, the opponent's reply
(ply 0) and the mover's next play (ply 1). Plies 2-4 are top static plays.
Separately, each depth 1 search judges its plays with its own short
rollouts, `h=5` static plies long. This item is about `plies`, not `h`.

**The issue.** The mover gets a search at ply 1, but the opponent's next
play (ply 2) is static, so the mover's choice is answered by a weaker
opponent, which may flatter the plays being simmed.

**Evidence.** Adding ply 2 (`plies=0+1+2`) adds a third depth 1 search to
each of the sim's rollouts, so one might expect about 1.5 times the time.
At 60822 (bag 5) and 55430 (bag 7) it measured only 1.07-1.10 times,
because with so few tiles the bag is usually empty, or the game over, by
ply 2, and a depth 1 search at an empty bag is cheap: its rollouts all play
out the same way and are cached, and the same decision recurs often and
comes from the decision cache. At larger bags, where tiles remain at ply 2,
it would cost more, possibly close to 1.5 times; that was not measured.
The extra search lowered every play's value by 7-16 win% and reordered the
top plays (at 60822, Nigel's REO rose to 3rd). Only `plies=0` against
`0+1` was ever compared, and that was before the model fix.

**Recommendation.** Further testing required: a head-to-head test of
`plies=0+1+2` against the current default with 4-7 tiles in the bag (part
8's follow-ups are a natural place). If it helps there, measure its cost at
larger bags before using it beyond bag 7.

**Phase B outcome (11-29).** In the stack without a screen, as the approved
plan set (`plies=0+1+2`). It is tested as part of arm C (the stack) in the
bag 4-7 head-to-head, at equal time with plain RLAMC; results to come.

**Head-to-head outcome (11-30).** In. Tested with 2.4 as C2: +0.12 (0.22)
and +0.76 (0.46) against plain RLAMC at equal time in two batches of 60,
about +0.24 (0.20) pooled.

### 2.3 Depth 1 horizon of 5 plies with the finish (2.15)

**Background.** Each depth 1 rollout plays 5 static plies after the play
being judged (`h=5`) and, once the bag is empty, plays on to the end of the
game (`fin=1`). The cheaper earlier best was 1 ply and no finish.

**The issue.** The longer rollouts make each depth 1 decision dearer, so
under the CLI's 60-second limit the sim gets fewer rollouts at the root.
The defaults were never tested head to head at equal time since the
model fix.

**Evidence.** Under the CLI's 60 s limit, `h=1, fin=0` got 1.55 times the
root rollouts at bag 5 and about 2 times at bag 7. At bag 5 the cost comes
from the horizon, not the finish (`h=2` with the finish costs the same as
`h=5`).

**Recommendation.** Further testing required: head-to-head tests of
`h=5, fin=1` against `h=2, fin=1` and `h=1, fin=0`, at equal time (part 8
already plans to rerun RLAMC with `h=1, fin=0` for comparison). If no setting beats the
cheaper ones clearly, take the cheaper one.

### 2.4 Depth 0 surrogate capacity of 128 plays (1.62, 8.06)

**Background.** The depth 0 search can sample at most 128 different plays
(`-lamcevaluated`); the rest are judged by the model alone. Its round limit
(`-lamcrounds 12`) never binds today, because the 128 slots fill in round
11.

**The issue.** At bag 5-7 every search fills its 128 slots, after which no
new play is ever sampled; 59-81% of plays are never sampled at all.

**Evidence.** 256 slots cost nothing measurable at 55430 and changed one
handed-on play. It would not have brought Nigel's REO in at 60822. With 256
slots, the round limit of 12 would become the stop (at 148 plays), so it
would have to rise too.

**Recommendation.** Further testing required, low priority: a head-to-head
test of 256 (with the round limit raised) against 128. Check the cost at larger bags, where the model's
fitting time grows with the number of sampled plays.

**Phase B outcome (11-29).** In the stack. `-lamcevaluated 256 -lamcrounds
24` +0.10 (0.07), better at 2 of 80 positions, worse at 0. It is tested as
part of arm C (the stack) in the bag 4-7 head-to-head, at equal time with
plain RLAMC; results to come. Depth 0 screen: standard rollouts stood in
for RLAMC ones (which cost 79 times as much). On 80 bag 4-7 CSW24
positions, each variant's 100 handed-on plays were scored by whether they
include the best play of a 2M-rollout reference sim. The default already
hands on that play at 75 of 80 positions (mean loss 0.165 win%), so no
depth 0 option can gain more than 0.165 in this screen.

**Head-to-head outcome (11-30).** In, with 2.2 as C2: see 2.2.

### 2.5 Depth 1 length-scale grid (3.16)

**Background.** The surrogate's "length scale" sets how far one sampled
play's result carries to plays with similar features. Each fit picks it
from a short list: depth 1 from 0.5, 1 and 2 times a base value; depth 0
also offers 4 times.

**The issue.** Depth 1's fits pick the largest value (2x) far more often
than the middle, which suggests the best value often lies beyond the list.

**Evidence.** At 60822, 2x won 45-46% of fits; with 4x offered, 4x won 25%.
No measurable time cost (30.6 s against 30.2 s a choice).

**Recommendation.** Add 4x for depth 1. It costs nothing, but it changes
choices, so further testing is required: include it in the next depth 1
head-to-head test rather than adopting it alone.

**Phase B outcome (11-29).** Dropped. `ls4=1` +0.02 at bag 5, +0.01 at bag
7: no change in choices worth a head-to-head slot. Depth 1 screen:
rlamctrace at 60822 (bag 5) and 55430 (bag 7), 120 racks each, every choice
valued by 1,500 common depth 1 rollouts; gains are in win% x100 of the
mover, SE in brackets. Two positions only, so a gain specific to other
positions would be missed.

**Decision (Josh, 11-29).** Stays out.

### 2.6 Depth 0 rollouts per play per round, 4 (3.19)

**Background.** Each depth 0 round samples 16 plays with 4 rollouts each
(`-lamcshallow 4`), then refits the model before the next round. The fit
runs on one thread while the others wait.

**The issue.** 4 was chosen in early runs where the search stopped long
before spending its rollouts. Now it always spends them, so more rollouts
a round means fewer, less noisy rounds.

**Evidence.** `-lamcshallow 8` took 0.96 times the time at 60822 (half as
many rounds for the same rollouts). Nigel's REO was handed on in 3 of 5
seeds against 2 of 5, which is not evidence of a gain.

**Recommendation.** Further testing required: include 8 in a depth 0
head-to-head test. Without one, leave 4.

**Phase B outcome (11-29).** Dropped. `-lamcshallow 8` +0.02 (0.08): within
noise. Depth 0 screen: standard rollouts stood in for RLAMC ones (which
cost 79 times as much). On 80 bag 4-7 CSW24 positions, each variant's 100
handed-on plays were scored by whether they include the best play of a
2M-rollout reference sim. The default already hands on that play at 75 of
80 positions (mean loss 0.165 win%), so no depth 0 option can gain more
than 0.165 in this screen.

### 2.7 Depth 0 share of the rollouts, 0.3 (3.20)

**Background.** The depth 0 search may use 30% of the sim's rollouts
(`-lamcexplore 0.3`); BAI gets the rest to pick among the 100 handed-on
plays.

**The issue.** 0.3 was never tested where it matters: since refinement was
added, the search always spends exactly its share.

**Evidence.** 0.5 cost 1.0-1.05 times the time and changed nothing visible
at 55430. Given 2.8 (BAI's choice is already noisy), giving the search more
would make the final choice noisier.

**Recommendation.** Further testing required: in a depth 0 head-to-head
test, try 0.2 as well as 0.5. No change without one.

**Phase B outcome (11-29).** Dropped. `-lamcexplore 0.2` and `0.5` both 0:
they handed on the same good plays as the default. Depth 0 screen: standard
rollouts stood in for RLAMC ones (which cost 79 times as much). On 80 bag
4-7 CSW24 positions, each variant's 100 handed-on plays were scored by
whether they include the best play of a 2M-rollout reference sim. The
default already hands on that play at 75 of 80 positions (mean loss 0.165
win%), so no depth 0 option can gain more than 0.165 in this screen.

### 2.8 Separate sim defaults for RLAMC (1.59, 3.18)

**Background.** The sim's defaults were set for the standard sim, which is
fast. They include a 60-second time limit and a minimum of 500 rollouts for
every play (`-minplayiterations 500`) before BAI starts choosing where to
spend rollouts; until every play has its 500, BAI deals rollouts out evenly
(round robin). With 100 plays that minimum is 50,000 rollouts, which the
standard sim reaches easily. RLAMC is many times slower per rollout, so it
gets about 18,000-28,000 rollouts in the same minute.

**The issue.** With RLAMC on, the sim never finishes the round-robin phase
inside 60 seconds: every play gets about the same 160-290 rollouts, BAI
never concentrates on the leaders, and the sim plays the best of 100 noisy
averages. The choice is then mostly luck among the top ten or so plays.
Part 8's planned settings for RLAMC (`-it 8000 -minplayiterations 10`)
have the same problem from the other side: BAI gets only about 56 rollouts
a play.

**Evidence.** At 60822 (bag 5) with the CLI's defaults, three seeds chose
three different plays, each on about 190 rollouts (SE 3.3-3.9 win%). With
`-minplayiterations 50` and `-it 25000`, still under the 60-second limit,
BAI left round robin early and spent most rollouts on the leaders: both
seeds chose the same play (4D (J)O) on about 1,700 rollouts, 3.4-4.0 win%
clear of the next. At part 8's planned settings, five seeds chose five
different plays.

**Proposal.** Give RLAMC its own sim defaults, used whenever `-rlamc` is on
and the user has not set the value, so the standard sim keeps today's
defaults unchanged:

- `-minplayiterations`: 50 instead of 500, so round robin ends after about
  5,000 rollouts and BAI spends the rest of the minute on the leaders.
- `-it`: no rollout cap, as now, so the time limit ends the sim and RLAMC
  uses the whole minute.
- `-numplays` (100), the time limit (60 s) and the depth 0 search's share
  (30%): unchanged for now. Handing on 40 plays instead of 100 is an
  alternative to test alongside, if the per-play minimum alone does not
  settle the choices.

A value the user sets explicitly always wins, so anyone can still run
RLAMC with the standard sim's values.

**Recommendation.** Adopt separate RLAMC defaults; this needs a design
decision from you (the values above) and then testing:

1. A head-to-head test of RLAMC with the proposed defaults against RLAMC
   with today's defaults, both under the 60-second limit (so they take
   the same time), with 4-7 tiles in the bag.
2. Alongside it, a cheap check of how often the choice changes with the
   seed, for both, at a few positions; the proposed defaults should change
   it much less often.
3. Part 8 then runs RLAMC with these defaults, so it measures what users
   get. Part 8 needs repeatable runs, so it should replace the time limit
   with a fixed `-it` equal to what RLAMC reaches in about 60 seconds, and
   use the new per-play minimum of 50.

### 2.9 The depth 0 search can spend BAI's whole budget (5.02)

**Background.** The depth 0 search is meant to use its share (30%) of the
sim's rollouts. A bug where it looped forever under a move-generation
budget is fixed (758d9c31).

**The issue.** It can still use the whole rollout budget and leave BAI
nothing (with a time limit, BAI then takes no samples).

**Recommendation.** Cap the search at its share of the budget. Light
check: it should change nothing in normal runs, so confirm identical
results at the defaults and add a test for the capped case.

### 2.10 Depth 0 search under a time limit with standard rollouts (2.01)

**Background.** Each depth 0 round refits the model on one thread (36 fits
of up to 128 plays) while the other threads wait.

**The issue.** With standard (non-RLAMC) rollouts, which are fast, the
serial fitting dominates, so under a time limit the search gets about 1/12
of the rollouts its time share should buy. With RLAMC rollouts, which are
slow, the overhead is minor.

**Recommendation.** No action and no testing for now; it matters only for
`-lamc` with standard rollouts under a time limit. If that use matters
later, refit less often or run rollouts while fitting.

### 2.11 A dead term in the rollout cache key (6.11)

**Background.** At an empty bag, depth 1 caches whole rollouts under a key
made of the position and score.

**The issue.** The key also includes the judged play's leave value, which
the position already determines. It changes no result but splits some
entries.

**Evidence.** Dropping it gave 1.5% more cache hits at 55430 with an
identical sim table.

**Recommendation.** Drop it. No testing beyond confirming identical
results.

## 3. What users see

### 3.1 Plays added with `addmoves` are dropped when `-lamc` is on (1.15, 1.17, 1.18, 1.19)

**Background.** A user can add plays to the sim's list with `addmoves` (or
protect them from pruning with `snoprune`). With `-lamc` on, the depth 0
search replaces the sim's list with its own 100 picks.

**The issue.** An added play survives only if the search happens to pick
it, and nothing tells the user it was dropped. (Plays protected with
`snoprune` are kept since 5761d801.) This happened in the survey: Nigel's
exchange at 55430 and REO at 60822, added by hand, were not in the results.

**Recommendation.** Protect added plays the same way: always hand them to
BAI and never prune them. This does not need a head-to-head test (it only
honours an explicit request), only a test that an added play the search
would not pick ends up in the results.

### 3.2 The depth 0 search runs when it cannot change anything (round 2 observation)

**Background.** The first 10 of the handed-on places (`-lamcfinalstatic`)
always go to the top 10 plays by static equity.

**The issue.** With `-numplays` at most 10, every place is reserved, so the
search cannot change which plays are simulated; it only spends rollouts.

**Recommendation.** Skip the search in that case. No testing needed beyond
a check that the sim then matches `-lamc false`.

### 3.3 A target for missed plays (plan part 3.3)

**Background.** The worry the review set out to rule out: a user runs
RLAMC, forces in a play it did not simulate, and that play wins. The
"forced-play audit" automates this: run RLAMC, force in plays a cheap
screen ranks highly, and flag a miss when a forced play beats RLAMC's
choice by at least 1 win% and 2.5 SE. It ran on 30 positions in round 4
with no misses, then was stopped.

**Recommendation.** Further testing required. Set the target (suggested:
no miss of 2 win% or more beyond noise, and misses in under 1% of
positions), and run the audit alongside part 8 on more positions,
including adversarial ones (poor racks at bag 7-14 where exchanges matter,
blocking plays, bag-emptying plays).

## 4. Removals

Code for options that were measured and dropped, or never used. Each costs
code, help text and tests, and must be kept correct whenever the searches
change. For every removal the check is the same, and no strength testing is
needed: the `lamc`, `rlamc` and `sim` tests and `rlamcbench` must give
identical results before and after.

### 4.1 Rejected depth 1 variants: pair, dyn, step, stop, cycle (1.63, 7.05)

Each was tested head to head and lost or tied (logs 9, 11, 16,
29, 44); all are off by
default, and they take 5 of the CI test's 13 settings. About 300 lines.
**Recommendation:** remove `dyn`, `step`, `stop` and `cycle` now. Keep
`pair` until 1.1 is decided. Keep `switch` (a margin before the depth 1
search may leave the top static play): six CI tests use it to read the
search's value gaps.

### 4.2 Depth 0 control variate (`cv`) (1.64)

A variance-reduction idea for depth 0 rollouts: it rarely changed a choice
(-0.05, SE 0.15) at 31% more time (log 39). It adds a parameter to the
sim's main rollout function. About 75 lines. **Recommendation:** remove.

### 4.3 `-lamcreuse` (1.65)

Let BAI start from the depth 0 search's samples instead of afresh. It
caused the bag 12-19 failure (the sim picked a play on a few lucky search
samples) and was turned off. Code in four files. **Recommendation:**
remove.

### 4.4 The two-stage RLAMC sim (`finalists=`, `stage=`) (2.16)

An early approach (simulate many plays cheaply, then the finalists with
RLAMC) that was never measured and caused two bugs. About 160 lines.
**Recommendation:** remove.

### 4.5 Depth 1 `maxbag` and `minbag` (2.17)

Limit depth 1 searches to rollout plies whose bag is in a range. `maxbag`
was tested as a gradual switch-off and rejected (log 58); `minbag` was
never tried. Neither can serve the planned option that switches RLAMC on
by the root position's bag, which belongs in the sim itself.
**Recommendation:** remove.

### 4.6 Early depth 0 alternatives (1.66)

`-lamcproposal ascent`, `-lamckernel se`, `-lamcequitymean false`,
`-lamcfinalall false`: early-phase choices that lost to today's defaults
(lamc-plan.md). No test runs them; the test variants meant to cover them
now repeat the defaults. About 120 lines. **Recommendation:** remove.

### 4.7 Untested options: `-lamcfinalz`, `-lamcfinalexch`, `-sfinishbag`, `-apstaticbag` (1.57)

`-lamcfinalz` and `-lamcfinalexch` (keep uncertain plays and exchanges in
the handoff) changed nothing in their one test (log 62). `-sfinishbag`
above 0 (finish rollouts with a few tiles still in the bag) was never run.
`-apstaticbag` (autoplay plays statically until the bag is small) is used
for affordable RLAMC autoplay and has a test. **Recommendation:** remove
`-lamcfinalz` and `-lamcfinalexch`; remove `-sfinishbag` (keep finishing at
an empty bag only); keep `-apstaticbag`.

### 4.8 `-lamccycle` (4.06)

Bag cycling for the depth 0 search's rollouts. Never measured; both other
bag-cycling switches were measured and dropped. **Recommendation:**
remove.

### 4.9 `-lamcfloor` (7.06)

Limits the depth 0 search to plays within N points of the best. Left from
an early narrow search; its default of 1000 points is also its maximum and
never binds. **Recommendation:** remove; `-lamcuniverse` stays as the one
cap.

### 4.10 The top-k diverse pick (9.04)

In the old top-k depth 1 search (`lamc=0`), `universe=N` swapped the top k
static plays for a spread-out pick. No test, default or harness runs it,
and it was never measured. **Recommendation:** remove it. Keep plain top-k
(`lamc=0`): CI tests use it as a baseline.

### 4.11 On-demand harnesses for settled questions (1.67, 4.08)

`rlamcgt`/`rlamceval` (they skip any position where a method picks a play
outside the static top 10, so they cannot score the plays LAMC exists to
find), `rlamcvar` (the rack-similarity study, concluded against),
`rlamcpeg`/`rlamcpegm` (RLAMC against PEG at bag 2, which is PEG's
territory), `lamcreplay` (early-phase replays), and their unused constants.
About 1,300 lines of test code. **Recommendation:** remove, keeping
`rlamccr` (part 8's judge), `rlamcbench` and `rlamctrace`.

### 4.12 CI settings for abandoned options (1.58)

11 of the CI `rlamc` test's 13 settings exercise options above.
**Recommendation:** trim them with the removals and replace them with
variants of the setting users run.

### 4.13 Unused code (1.68, 3.21, 4.07)

An unused GP function (`gp_get_log_marginal_likelihood`), an argument
always passed as 0 (`prior_mean`), a field never read (`LamcCtx.fitted`),
and four report fields never read (`LamcReport`). **Recommendation:**
remove.

## 5. Code structure

### 5.1 Duplicated code between the two searches (1.31, 7.07)

**Background.** The depth 0 search (`lamc.c`) and the depth 1 search
(`rlamc.c`) each have their own copy of the play list, the feature
standardization, the first-pool pick and the surrogate fit.

**The issue.** The copies have drifted (for example, depth 0 offers a 4x
length scale and depth 1 does not; they standardize features differently),
and bugs have had to be found and fixed twice (the model defect of logs
78-80, and the pass dropped at a full play list in 3.04).

**Recommendation.** Merge them into shared helpers after the removals in
section 4, which shrink both. No strength testing: check identical results,
except where a drift is resolved on purpose (such as the length-scale grid,
2.5), which then needs a head-to-head test.

### 5.2 Code and docs cite RLAMC.md, which is not committed (3.27)

**The issue.** Nine places on the branch (code comments and
`docs/lamc-plan.md`) point readers to RLAMC.md for the evidence behind the
defaults, but RLAMC.md is untracked, so anyone reading the PR or main finds
nothing there.

**Recommendation.** Commit RLAMC.md under `docs/`, or move what the
comments rely on into `docs/lamc-plan.md` and cite that. No testing.

### 5.3 A test-only random-variable type lives in `src/` (1.22)

**The issue.** `RANDOM_VARIABLES_TABLE`, which replays recorded samples, is
used only by tests but lives in `src/` (about 55 lines). AGENTS.md says
test-only code belongs in `test/`; main has the same pattern
(`RANDOM_VARIABLES_NORMAL_PREDETERMINED`).

**Recommendation.** Keep it, following main's precedent. No testing.

## 6. Tests left open

The review stopped hunting test gaps (no more mutation testing) in round
10. These were open when it stopped.

### 6.1 Play feature values (1.47, 1.54)

Most play features (the inputs both surrogates use) are never checked
against their meaning; only the pass's is. Two feature bugs (2.04, 2.07)
passed every test. **Recommendation:** write these tests.

### 6.2 A planted-answer test of a whole depth 1 search (1.44)

**Recommendation:** drop. Later tests check its parts (choice by the
model, the baseline line, noise, acquisition, length scale, the empty-bag
choice).

**Phase B outcome (11-29).** Dropped, as recommended.

### 6.3 The depth 0 search's time budget (1.55)

**Recommendation:** drop: it depends on timing, which makes a poor CI
test.

**Phase B outcome (11-29).** Dropped, as recommended.

### 6.4 The `-rlamc` spec parser (1.56)

Most keys are not checked. **Recommendation:** write it after the removals
in section 4, for the keys that remain.

**Outcome (12-02).** The spec is gone. Josh chose plain options: `-rlamc
true|false` (and `-rlamc1`, `-rlamc2` per player), `-rlamcdepth N` for the
levels of recursive search, and one option per setting (`-rlamcplies`,
`-rlamcpeg`, `-rlamccache`, `-rlamcsamples`, `-rlamchorizon`,
`-rlamcfinish`, `-rlamcpool`, `-rlamcrounds`, `-rlamcsearch`, `-rlamck`,
`-rlamcmargin`), each taking comma-separated values per level. The config
loader checks every value's range, and `test_rlamc_options` tests them.

## 7. Fixes already in that changed choices

### 7.1 Keep them; part 8 measures them together

**Background.** The review fixed about 17 bugs that changed which plays
RLAMC simulates or chooses, each with a test that fails before the fix.
From round 5 on, each such fix was also tested head to head against the
old behaviour; the earlier ones were not.

- Rounds 1-2, not tested head to head: 84eb2a1e (the finish used stale board data; this
  one also affects the standard sim with `-sfinish`), 52eaaf28, 9b037b99,
  4939f49a, d74dc081, 12228ac6, 7987f656, 989aff30, 5ca70b79.
- Rounds 3-4, not tested head to head: b619dfbc, 8eaca840, ff1ecce7, 62e7c02b.
- Rounds 5-9, tested head to head: dc84fff1 (twin offsets only at an empty bag),
  e15e8476 (empty-bag choice by exact values), 36fc1ff9 (only with
  `-lamcfinalz`), 721f0aae (`-sfinish` equity display; the default choice
  is unchanged).

**Recommendation.** Keep them all: each corrects a defect. No separate
testing; part 8 runs on top of them.

## 8. What comes next

### 8.1 Order

The plan's order: you decide on this page, the chosen changes go in, then
part 8 (RLAMC against the standard sim at each bag range, judged by
playing each method's choice out from the same 512 continuations; about 1
hour per 60-position batch and 8-20 hours for every bag range).

### 8.2 When the head-to-head tests run

**Question.** Run the head-to-head tests in sections 1 and 2 before part
8, or as follow-ups on part 8's positions? **Recommendation:** decide
RLAMC's defaults (2.8) first, run part 8 with 4-7 tiles in the bag, then
run the head-to-head tests as follow-ups on the same positions, so they
share one set of judged positions.

**Outcome (11-30).** The head-to-head ran first, at bag 4-7, and set the
defaults; part 8 then ran on the final RLAMC. Bag 4-7: +0.75 win% (SE
0.34) for RLAMC (the defaults before 11-30) over the standard sim. Bag
8-11: +0.21 (SE 0.17), 95% -0.11 to +0.54, not decisive, so part 8 ended
there and bag 12-15 and 16-20 were not run.

### 8.3 End-of-loop checks

The full clang-tidy, cppcheck and test-suite runs are left for you; only
per-fix checks were run (format.py, the affected suites, cppcheck on the
changed files).
