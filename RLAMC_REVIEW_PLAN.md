# RLAMC review and strength plan

Status: plan only. Nothing here starts until Josh says so.

Branch `lamc-phase1` against `main`: 39 files, about 11,700 added lines,
mostly `src/impl/rlamc.c` (2,241), `src/impl/lamc.c` (1,182),
`src/impl/config.c` (631), `src/impl/random_variable.c` (363),
`src/impl/gp.c` (296), the play features (about 700), `simmer.c` (149) and
the tests (`test/rlamc_test.c` 2,260, `test/lamc_test.c` 1,054).

Why: the depth 0 and depth 1 searches each had a model that ignored its own
rollouts (RLAMC.md logs 78–80) and handed on or chose plays by static
equity, so Nigel's exchange in game 55430 never reached the sim. That kind
of defect passes every test that checks only that the code runs and stays
deterministic. The review looks for more of them.

## Order

1. Adversarial review loop: correctness, missed plays, tests, speed/strength
   trade-offs, and dead or outdated code (parts 1–6).
2. Josh decides which flagged trade-offs, removals and design choices to
   take (part 7).
3. Those changes go in.
4. Strength across bag stages (part 8), on the code that results.

## Part 1. The review loop

Each round:

1. **Review.** Independent reviewers, one per area in part 2, each given
   the code and the question, not earlier conclusions. A finding names a
   file and line, the defect, and a concrete failing case (inputs and the
   wrong result).
2. **Verify adversarially.** Each finding goes to a separate verifier told
   to refute it: read the code, and where possible build a reproduction (a
   failing test or a traced run on a real position). A finding stands only
   if the verifier cannot refute it and, for behaviour claims, the
   reproduction shows it.
3. **Record.** Confirmed findings go in a findings table (new file
   `RLAMC_REVIEW.md`): id, area, severity (bug that changes choices; bug
   that cannot change choices; trade-off; style or CI), evidence, status.
4. **Act.**
   - A confirmed bug: fix it with a regression test that fails before the
     fix, one focused commit each, CI checks run locally (format, clang-tidy,
     cppcheck, portability, circular dependencies on a clean checkout).
   - A trade-off, design choice or removal: flag it for Josh; no change.
5. **Next round:** re-review what changed, plus every area again with fresh
   reviewers. Reviewers get the findings table (confirmed and refuted), so a
   finding already recorded is not raised again unless there is new
   evidence.

**Keep looping until a round ends with zero findings:** every reviewer
reports nothing new that survives verification, in every area and at every
severity. No round limit. A flagged item already recorded and waiting for
Josh does not keep the loop going; it is listed for him. After each round,
a short report: findings by area and severity, what was fixed, what was
flagged.

Execution: the multi-agent Workflow tool (about 8 to 10 agents a round:
reviewers, then verifiers per finding). It needs Josh's explicit go-ahead
to run. Rough cost: a round is several hours of agent time; local runs for
reproductions use at most 10 threads.

## Part 2. Review areas

### A. Correctness (the usual code review)

- Memory and resource ownership on every path, including error paths.
- Threads: data races in the shared caches and statistics, atomic use, and
  determinism (the same choices at 1 and 10 threads, as the docs claim).
- Numerics: the Gaussian process fit (Cholesky, jitter, NaN and infinity),
  the prior line fit (zero variance, one sampled play), standardization of
  constant columns, the variance floors, fixed-point sums.
- Budgets and limits: rollout and time accounting for the depth 0 search,
  refinement and BAI; `-tlim`; `-minplayiterations` overriding `-it` (it
  gave RLAMC's own sim 50,500 rollouts for `-it 8000`, log 77).
- Edge cases: empty bag, bag below 7 (no exchanges), only a pass, fewer
  plays than `-numplays`, a universe of one, plays repeated by `addmoves`
  (seen in the survey), every play scoring the same.
- Caches: decision, finish and rollout cache keys complete (nothing a
  decision depends on left out), collisions, and cached against uncached
  results.
- Config: parsing of the spec and every `-lamc*` option, per-player options,
  defaults matching the docs and help.
- AGENTS.md rules: braces, no `goto`, enums at file scope, const pointers,
  includes, platform code only in `src/compat`, and flag-gated mechanisms
  free when off (the standard sim's path unchanged from `main`, measured).

### B. Missed plays (part 3)

### C. Tests (part 4)

### D. Speed/strength trade-offs (part 5)

### E. Dead, old and outdated code (part 6)

## Part 3. Missed plays

The case to rule out: a user runs RLAMC, their play is not in the list,
they force it in, and it goes to the top.

### 3.1 Every place a play can be lost

The review lists and checks each one:

| Where | Mechanism |
|---|---|
| Move generation | the universe: `-lamcfloor`, `-lamcuniverse` (now every play) |
| Depth 0 search | never sampled (the pool's seeding and acquisition), sampled a few times with bad luck, `-lamcevaluated` capacity full, early stop by stability, refinement's choice of plays near the cut |
| Handoff | `-numplays` (100), `-lamcfinalstatic` (10), selection by predicted mean (`-lamcfinalz`, `-lamcfinalexch`), plays added by the user |
| BAI | pruning by its threshold and cutoff |
| Depth 1 | the same search inside rollouts: `universe` 5,000, 18 plays sampled of every play, `RLAMC_MAX_EVALUATED`; a missed play there plays a worse reply and misjudges the play at depth 0 |
| Surrogate | prior line in static equity (exchanges and setups ranked low), length scale and signal choices, embedding features that cannot tell strong from weak plays apart |

### 3.2 An option like `snoprune` for RLAMC

- **Suspected now (to verify first):** `snoprune` passes BAI the protected
  plays as indices into the sim's move list, but the depth 0 search replaces
  that list with its picks, so with `-lamc` on a protected play may be
  dropped, or an index may point at another play. Plays added with
  `addmoves` are dropped the same way (Nigel's play in the survey, log 77).
- **Proposal:** with `-lamc` on, `snoprune`'s plays are always handed on and
  never pruned, with rollouts like any other play.
- **For Josh:** whether plays a user adds with `addmoves` (or `sim` with
  named plays) should be protected the same way by default. A user who adds
  a play wants it simulated.
- Tests: a protected play the search would not pick ends in the results,
  unpruned, with at least `-minplayiterations` rollouts, at depth 0 with and
  without RLAMC.

### 3.3 Hunting for misses: the forced-play audit

Automate the user's scenario on many positions:

1. Run RLAMC as a user would (the defaults); record its choice C and the
   plays it simulated H.
2. Screen every legal play cheaply: the standard sim over all plays (seconds
   with the tables), plus every exchange and pass.
3. Force in the plays the screen ranks highly that are not in H (top 20 by
   the screen, every exchange within 5 win% of the screen's best, and the
   user-style case: plays from real games).
4. Run RLAMC on C, the forced plays and the top 5 of H, with its depth 0
   search off and every play sampled evenly (as the survey's stage 2).
5. Flag a miss when a forced play beats C by at least 1 win% and 2.5 SE.

Per position the trace build (logs 78–79) then says where the play was lost
(table 3.1). Report the miss rate per bag bin, and every miss by kind
(exchange, low-scoring setup, block, bag-emptying play, other) and by
mechanism.

Position sources:

- Synthetic: positions from static play at bag 4 to 86 (as the strength
  plan), 30 a bin to start.
- Adversarial: positions chosen where the static-equity prior is likeliest
  wrong: bag 7 to 14 with a poor rack (exchanges), racks with a blank or S,
  open bingo lanes the opponent could use (blocks), a bag that the play
  would empty.
- Real: Nigel's survey (3,639 decisions with his full rack), first the
  positions where his play was not in RLAMC's list.

Depth 1 has its own audit: sample depth 1 decisions from real rollouts,
solve each by brute force (every play, many rollouts), and measure the
regret of the 18-play search's choice; report how often it misses a play
far better than its choice.

Target to discuss with Josh: no miss of 2 win% or more beyond noise, and a
miss rate low enough not to matter in practice (say under 1% of positions).

## Part 4. Tests

Map each RLAMC component to its tests, then write what is missing. Enough
to be confident, not every line. Fast tests go in the CI suite; slow ones
on demand.

Unit tests:

- Gaussian process: the likelihood fit (done: a smooth signal below the
  noise), prediction, gradient, bounds, jitter fallback.
- Prior line fit, and standardization of constant and near-constant columns.
- Each play feature on hand-made boards (score, leave, tiles, type, bag
  after, leave shape, duplicates, location, direction, premium reach,
  perimeter).
- Universe: floor and limit; pool seeding (static seeds, farthest-point
  picks); acquisition by upper bound; refinement's cut and pool.
- Candidate selection: static finalists, reserved exchanges, `finalz`,
  every play against sampled plays only, counts below `-numplays`.
- Stopping: rounds, stability, budget and time.
- The spec parser: every key, depth inheritance, limits, errors.

Property tests (planted answers):

- A play built to be best but ranked low by static equity (an exchange,
  a setup) must be handed on and chosen, at depth 0 and depth 1.
- A play protected by `snoprune` survives the search and BAI.

Integration tests:

- Determinism: the same choices at 1 and 4 threads, with and without the
  decision cache.
- Cached against uncached: the decision cache returns the decision it would
  have searched.
- With `-lamc` and `-rlamc` off, a sim matches `main`'s results exactly.

## Part 5. Speed/strength trade-offs

For each value chosen at least partly for speed, the review states what it
trades, the evidence for it (RLAMC.md logs, many measured before the two
fixes, which may change them), and the cost of the stronger option. Flag
for Josh those whose stronger option costs up to about 1.5 times the time
per choice, or more if the evidence suggests a large gain. No changes until
Josh picks.

To review at least:

| Value | Now | Question |
|---|---|---|
| Depth 1 rollouts a play a round, `m` | 4 | 4 beat 8 at equal time, with the collapsed surrogate |
| Depth 1 pool, keep, rounds | 8, 3, 3: 18 plays sampled | enough of every play? |
| Depth 1 plies, `plies` | 0+1 | deeper plies (2, 3) at bag 4–7 |
| Depth 1 opponent rack | redrawn from the unseen tiles | the depth 0 sim infers the rack; depth 1 does not |
| Depth 0 share, `-lamcexplore` | 0.3 | more search, fewer BAI rollouts |
| Depth 0 samples a round, `-lamcshallow` | 4 | noise per play; 8 |
| Depth 0 pool, keep, rounds, stability | 16, 4, 12, 3 | refinement now spends the rest |
| Depth 0 capacity, `-lamcevaluated` | 128 | full at large universes |
| Handoff size, `-numplays` | 100 | and `-lamcfinalstatic` 10 |
| `-lamcfinalz`, `-lamcfinalexch` | 0, 0 | keep uncertain plays and exchanges |
| `-it` | 8,000 | against the CLI minimum of 500 a play |
| Decision cache | on | seeds by key: correlation across rollouts |
| Signal variance and length-scale grids | 9 and 3 or 4 values | finer grids |
| `fin`, `h` | 1, 5 | now the defaults; equal-time check |
| BAI pruning with RLAMC | defaults | whether it prunes on few, noisy rollouts |

## Part 6. Dead, old and outdated code

Development pivoted many times: top-k search to the LAMC search, finishes
off and on, `fin` 0 to 1, `h` 1 to 5, the two-stage sim, control variates,
the reply cache, the moment-estimate surrogate. Each pivot can leave code
that no default reaches, a test or harness for a question already settled,
or a comment or doc that describes the old behaviour. The review finds them
and proposes, for each: remove, keep (with the reason), or update.

What to look for:

- **Unreachable or unused code:** functions, fields, constants and branches
  that nothing calls or no setting reaches (`gcc -Wunused`, cppcheck's
  `unusedFunction` across the whole program, a coverage run of the test
  suite and a default sim to see what never executes).
- **Options for abandoned approaches:** every option tested and found
  neutral or worse. Each costs code, tests, help text and a check on the
  path where it is off. Candidates (log entries in RLAMC.md):

  | Option | Outcome |
  |---|---|
  | `-rlamc lamc=0` (top-k search) with `k`, `margin`, `alloc`, `z`, `share` | superseded by the LAMC search |
  | `finalists`, `stage` (two-stage sim) | not adopted |
  | `cv` (control variate) | rarely changed a choice, 31% more time |
  | `pair`, `cycle`, `dyn`, `step`, `stop`, `switch` | no gain |
  | `maxbag`, `minbag` as a gradual switch-off | not adopted (log 58); `maxbag` may serve the bag limit option |
  | `-lamcreuse` | off for a bug (the bag 12–19 one) |
  | `-lamcproposal ascent`, `-lamckernel se`, `-lamcequitymean false` | phase 1 alternatives |
  | `-lamcfinalz`, `-lamcfinalexch` | off by default; may matter now that the surrogate works |
  | `-sfinishbag` above 0 | never tested |
  | `-apstaticbag` | autoplay only |

  Some may be worth keeping as experiment switches; each needs a reason.
- **Code written for an old default:** for example the finish and rollout
  caches were idle under `fin=0` and are live again under `fin=1`; check
  that what is live is correct and fast, and that what is idle is needed.
- **Stale comments, help text and docs:** anything that still calls
  `h=1,fin=0` the best setting, describes the moment-estimate fit, or
  states old defaults or results; `docs/lamc-plan.md` (1,759 lines, much of
  it phase 1 history) against the code; RLAMC.md's inputs tables and
  "Recommended defaults".
- **Tests and harnesses for settled questions:** on-demand harnesses
  (`rlamccr` variants, `rlamcgt`, `rlamceval`, `rlamcbench`, replay and
  autoplay tests) that still serve the strength plan, and ones that no
  longer do or no longer run.
- **Subpar code left by quick experiments:** duplicated logic between
  `lamc.c` and `rlamc.c` (the fit was one; pool seeding, acquisition and
  standardization may be others), long functions grown by accretion,
  `config.c` additions near its size limits, names that no longer fit what
  the code does.

A removal that should change nothing is checked by identical results: the
same choices on `rlamcbench` and the `lamc`, `rlamc` and `sim` tests before
and after. Nothing is removed until Josh agrees.

## Part 7. Decisions for Josh

After the loop: the flagged trade-offs (part 5), the proposed removals and
updates (part 6), protection of added plays (3.2), the miss-rate target
(3.3), and any bug whose fix changes behaviour enough to need a gate.

## Part 8. Strength across bag stages

Run after the review's changes are in. Copied from RLAMC.md, "Strength
across bag stages: plan (11-26)".

**Question.** At each bag stage, how much win% does RLAMC gain or lose
against the standard sim, and at what time? The earlier table (RLAMC +0.41
win% at bag 4–7, nothing from bag 8 up) used `h=1,fin=0`, the collapsed
surrogates and no inference.

**Arms.**

| Arm | Settings |
|---|---|
| A, standard sim | main's sim: `-lamc false -sfinish false -rlamc off`, `-it 50000` |
| B, RLAMC | the defaults: `-lamc true -sfinish true -rlamc on` (`h=5`, `fin=1`, refine), `-it 8000` |

Both: `-plies 5 -numplays 100 -minplayiterations 10` (as in every gate;
the CLI default of 500 a play gives B 50,500 rollouts, tested in step 6),
CSW24 with its leaves and its WMP, WIT and RIT, inference on, one thread a
position, 10 positions at once.

**Judge.** Continuation regret (`rlamccr`), paired: where A and B choose
differently, both plays are played out from the same 512 continuations
(standard sim continuations at 2 plies and 600 rollouts, endgame at an
empty bag). A position's score is B's win% minus A's; positions where the
choices agree score 0 and count.

**Steps.**

1. **Harness (test code only).**
   - Inference: `rcr_config` forces `-sinfer false`, and generated positions
     carry no game history, so neither arm can infer. Keep the opponent's
     last play when a position is generated and give it to the arms'
     inference (score, tiles played, exchange), as loading a GCG does; add
     `RCR_SINFER`.
   - Opponent's rack: the judge redraws it from the unseen tiles for every
     continuation, ignoring what the last play says about it, so it would
     score an arm down for a correct inference (log 74, REO against AIA).
     A generated position's actual rack is known: judge with it
     (`RCR_ACTUAL_RACK=1`), the bag order still varying by continuation, and
     print the random-rack score beside it.
   - Check on 10 positions that inference runs in both arms and that the
     two judges agree where inference cannot matter.
2. **Bag 4–7 first** (where RLAMC gained before), then 8–11, 12–15, 16–19,
   20–27, 28–40, 41–60 and 61–86. Bag 1–3 is PEG's and is not tested.
   Positions are generated by static play in game ranges no earlier gate
   used (`RCR_FIRST_GAME` 500000 + 10000 per bin).
3. **Batches of 60 positions a bin, stopping when confident:** after each
   batch, stop once the 95% interval excludes 0, or its half-width is under
   0.3 win% (nothing worth having either way), or at 240 positions.
4. **Time.** Per choice on one thread: A about 15–25 s; B about 180–220 s
   (108–136 s before, times about 1.5 for `h=5,fin=1` and 1.1 for refine).
   A 60-position batch: B about 20 min on 10 threads, A 2 min, the judge
   20–40 min, so about 1 h a batch and 8–20 h for every bin.
5. **Report** per bin: positions, how many differ, B − A in win% with SE and
   95% interval, and time per choice for each arm, on a page.
6. **Follow-ups by result.**
   - Where B wins: A at B's time (A's `-it` raised until its time matches),
     to show the gain is not time alone; and B at the CLI default of 500
     rollouts a play.
   - Where B loses, or ties at its cost: ablations on the same positions,
     B at `h=1,fin=0` (the best setting before) and B without the depth 1
     fix (23fe3db5's `rlamc.c`). This also gates the depth 1 change, which
     changes many choices (27% to 67% of depth 1 decisions leave the top
     static play at bag 5) and has not been measured.
   - Real positions: Nigel's annotated games where both racks are recorded,
     the same bins, judged with the actual rack, as a check that positions
     from static play are representative.
   - NWL23 for the bins that decide the recommendation.
7. **Recommendation:** the bag range where RLAMC is worth its time, and so
   the bag limit for the option that switches the sim to RLAMC.

Game pairs are not the measure here: at about 3 minutes a move for B, a
thousand game pairs would take weeks.
