# Plan: make PlayChooser as strong as possible

Written 2026-12-24. Nothing in this plan has been built, and none of its strength
tests have been run.

PlayChooser picks a computer player's move. For each move it decides how long to
think and whether to sim or to solve the position. Autoplay uses it for timed games,
and MAGPIEdx uses it when someone plays against MAGPIE.

**Goal:** PlayChooser should use everything MAGPIE knows about the position and the
clock to set everything that affects strength. All tests start from main with
[#1150](https://github.com/jvc56/MAGPIE/pull/1150), so they include its speedups.

**Rule for every change:** if a test does not show that a change helps, today's
behavior stays. The few exceptions are listed under "What ships without a proven
gain".

Terms used below:

- **Thread-second (ts):** one second on one thread. 10 s on 8 threads is 80 ts.
- **Bag:** the tiles really in the bag, not counting a hidden opponent rack.
- **15 x 2:** a sim of 15 plays, 2 plies deep.
- **Census:** a table built before a sim that makes its rollouts faster (`-scensus`).
- **LAMC:** a search that picks which plays a sim should consider.
- **RLAMC:** LAMC used inside the rollouts too, to pick the replies. Much slower.
- **Steering:** a short sim that makes an inference more accurate (`-isteer`).
- **Nesting:** in the pre-endgame solver, looking ahead again after plays that leave
  tiles in the bag.
- **±:** one standard error.

## What is wrong today

| Problem | Evidence |
|---|---|
| **The pre-endgame solver runs cut down.** The `peg` command also looks ahead inside plays that leave tiles in the bag (nesting) and speeds up its early stages (first-win) | #569: nesting gained 3.3 win% a position at bag 3 (60 s) and 4.0 at bag 2 (8 s), several threads, close positions only. On short clocks it may do nothing |
| **Short pre-endgames stop at a quick first pass** | At 60 s on 10 threads, most bag 3-4 solves finished only that pass. A sim might choose better |
| **The bag is miscounted when the opponent's rack is hidden,** as in MAGPIEdx: the count includes their 7 tiles | #1112 found every bag 1-4 move of two matches simmed instead of solved. Fixed only on the GUI branch; autoplay is not affected |
| **Inference has no time limit** | One opening exchange took 16.6 s on a 1 s move |
| **Sims never stop early,** even when one play is clearly best | Code. The time could go to harder moves |
| **The clock is split evenly** over the plays expected to be left; nothing is saved on purpose | Code |
| **Sizes, LAMC and RLAMC were tuned before the census** and with inference off | #1150: with PAT, sims of 2 s gain 33-39% at bag 5-12, 52-82% at 13-30, 24-76% at 31-60 |

## Inputs and outputs

### Inputs: what PlayChooser looks at

| Input | Used today | Planned use |
|---|---|---|
| Total clock left | Split evenly | How much to spend now and how much to save |
| Increment, and the overtime at which the game is lost (MAGPIEdx) | Not used | How much to save, counting time still to come |
| Fixed time a move, instead of a clock | Used as is | Same; no reason to stop early |
| Threads | Sim size | Everything that depends on time, converted separately for each solver if they scale differently |
| Tiles in the bag | Solver, plays left | Also clock split, inference, sim size, LAMC, RLAMC |
| Whether the opponent's rack is known, and any tiles returned after a phony | Skips inference; given to the sim only | Also given to the pre-endgame solver |
| Opponent's last play: type and tiles kept | Infer unless it was a pass | Predict what the inference costs, and skip it if that is too much of the move |
| What earlier inferences carried over | Used, but lost whenever an inference is skipped | Count that loss before skipping |
| How the sim is going: how clear the best play is | Not used | Stop early when a clock is running |
| How fast this position sims | Not used | Set the sim's size, if step 1 shows it transfers better than seconds |
| First turn of the game, and an opening book for the lexicon | Autoplay's `-book` only, off by default | Use the book before any search |
| Move generations left (`-movebudget`) | Stops the search, but decides nothing; #1148 uses it for sim size | Everything that depends on time, alone or with a time limit (see "Budget-only mode") |
| Free memory | Census (#1150) | Same |
| The user's ordinary settings, such as `-rlamc` or `-np1` | Some change PlayChooser, others are ignored | None changes PlayChooser |
| PlayChooser's own settings | None exist | `true`, `false` or `auto` for each output (see "PlayChooser's own settings") |

### Outputs: what PlayChooser sets

| Output | Today (#1150) | Inputs that will decide it | Step |
|---|---|---|---|
| Seconds for this move, and time saved for later | Clock left / plays left | Total clock, bag, threads | 8 |
| Stop early | Never | How clear the best play is, clock running | 8 |
| Opening book | Only if the user turns on autoplay's `-book`, which plays before PlayChooser is asked | First turn, book loaded | 7 |
| Solver: static, sim, pre-endgame, endgame | Pre-endgame at every bag of 1-4 | Bag, ts | 2 |
| Pre-endgame: nesting, and its schedule | Off | Bag, ts | 2 |
| Pre-endgame: first-win early stages | Off | Bag, ts | 2 |
| Pre-endgame: opponent model | Best reply on what they can see; the `peg` command assumes the worst case | Bag, ts | 2 |
| Pre-endgame: which plays to consider | All; the `peg` command only takes those that leave at most 1 tile | Bag, ts | 2 |
| Endgame: settle win or loss first, then spread | Spread only | Ts; only when choosing a move | 2 |
| Inference: on or off, and its time limit | On, no limit | Predicted cost as a share of the move, last play, carry-over | 3 |
| Steering of the inference | On if 20 or fewer tiles were in the bag before the opponent's play | Ts, bag | 3 |
| Search: ordinary or LAMC | Ordinary | Ts, bag | 4 |
| Plays and plies | By ts: 15 x 2, 30 x 4, 60 x 4, 100 x 5 | Ts, bag, and whether LAMC is on | 5 |
| Search: RLAMC | Only if the user turns it on | Ts, bag | 6 |
| LAMC's share of the time | 30% if the user turns LAMC on | Stays at 30% | - |
| Minimum rollouts a play | 30 | Stays at 30 | - |
| Census | #1150's automatic rule | Same rule | - |

### PlayChooser's own settings

PlayChooser makes every choice itself. The user's ordinary settings do not affect
it, whether they are on or off. To control PlayChooser, the user sets one of its own
settings:

| Value | Meaning |
|---|---|
| `auto` (default) | PlayChooser decides, move by move |
| `true` | Used on every move where it can run |
| `false` | Not used |

These are the values MAGPIE's other on-or-off settings with an `auto` take:

| Existing setting | What `auto` does |
|---|---|
| `-wmp` | Uses a word map if the machine has the disk and memory for it |
| `-scensus` | Uses the census for a sim if it fits in memory and saves more time than it takes |
| `-ibelief` (GUI branch) | Uses the belief network where the lexicon and game support it |

Settings that are numbers take a number or `auto`, as `-poolshift` does. Each setting has a form for one
player, such as `-pcrlamc1` and `-pcrlamc2`, so autoplay can compare two versions.

| Output | New setting | Ordinary setting that no longer affects it |
|---|---|---|
| RLAMC | `-pcrlamc` | `-rlamc`, `-rlamc*` |
| LAMC | `-pclamc` | `-lamc`, `-lamc*` |
| LAMC's share of the time | `-pclamcshare` (number) | `-lamcexplore` |
| Inference | `-pcinfer` | `-sinfer` |
| Steering of the inference | `-pcsteer` | `-isteer`, `-isteerbag` |
| Census | `-pccensus` | `-scensus` |
| Plays | `-pcplays` (number) | `-numplays`, `-np1` |
| Plies | `-pcplies` (number) | `-plies`, `-pl1` |
| Minimum rollouts a play | `-pcminrollouts` (number) | `-minplayiterations`, `-mi1` |
| Opening book | `-pcbook` | `-book` |
| Saving time for later | `-pcsave`; `false` is the even split | None |
| Stopping early | `-pcstop` | `-scondition`, `-sc1` |
| Pre-endgame solver instead of a sim | `-pcpeg` | `-pegbag1` |
| Pre-endgame: nesting | `-pcpegnested` | `-pegnested` |
| Pre-endgame: first-win early stages | `-pcpegfirstwin` | None |
| Pre-endgame: worst-case opponent | `-pcpegpess` | `-pegpess` |
| Pre-endgame: consider every play | `-pcpegall` | None |
| Endgame: win or loss first | `-pcwinfirst` | None |
| Endgame depth | `-pceplies` (number) | `-eplies`, `-eplies1` |
| Bag cycling | `-pcbagcycle`; `auto` is always on | `-sbagcycle` |
| Exact finish of rollouts | `-pcfinish`; `auto` is always on | `-sfinish` |

- **Hard limits still hold,** even with `true`: the clock or the fixed time,
  `-movebudget`, `-threads` and free memory. `true` also cannot do the
  impossible, such as solving a pre-endgame with 20 tiles in the bag.
- **Each setting controls only its own output.** With `-pcrlamc false`, PlayChooser
  still decides LAMC by itself.
- **Still shared with ordinary play,** because they describe the player or what
  counts as a good result, not how to search: the lexicon, leaves, PAT, win% and
  spread weights, and the inference margin and temperatures.
- **This changes existing commands.** `-pc1 60000 -rlamc true` no longer gives an
  RLAMC player; `-pc1 60000 -pcrlamc1 true` does. The help and README will say so.
- **In MAGPIEdx** every one is `auto` unless the user changes it there.

### Making it all work in MAGPIEdx

MAGPIEdx plays its moves with the `choose` command, which builds a new PlayChooser
for each move. `choose` and the app are only on the `gui-plan` branch, so the work
is in two parts:

- **On main:** every decision goes inside PlayChooser, not in autoplay. One shared
  function sets PlayChooser up, for autoplay now and for `choose` later.
- **On `gui-plan`:** a companion PR (step 10) brings main in and closes the gaps
  below.

| Feature | In MAGPIEdx today | What is needed |
|---|---|---|
| Solver, nesting, sizes, LAMC, RLAMC, census | Settings from its Simulation panel, or none | `choose` uses the shared setup, so all follow `auto` |
| Opening book | It downloads books, but MAGPIE's own moves never use them | Main: PlayChooser looks in the book itself. `choose` passes it the loaded book |
| Inference limit | An inference also covers earlier plays that were skipped | Count those plays in the predicted cost |
| Belief network | Follows its own switch | Add `-pcbelief`. `auto` uses the network where it fits, since it guesses people better than MAGPIE's own inference does |
| Bag count with the human's rack hidden | Already fixed there (#1112) | Main takes the same fix, so both agree |
| Tiles seen in a phony | Reach the sim only | Main: they also reach the pre-endgame solver |
| Saving time, stopping early | `choose` gets only the time used and the total | Pass the increment, and the overtime at which the game is lost, so that saving time counts them |
| Seconds a move in untimed games | The app picks them by guessing sim, pre-endgame or endgame from the bag | Pass the seconds for each stage, so PlayChooser's own choice gets the right one (see "Untimed games") |
| The panel showing what MAGPIE is doing | Shows the app's guess | `choose` reports what PlayChooser really did: solver, sizes, LAMC, RLAMC, inference, book |
| The user's control | "Deeper rollouts (RLAMC)" switch for MAGPIE's play | Automatic, On or Off for RLAMC, inference, belief network and opening book. The rest stay automatic |

- **In the browser** there are no opening books, and memory may rule out the census.
  Choices based on time follow the browser's speed if step 1 finds a rule that
  transfers.

#### Untimed games

Games in MAGPIEdx are untimed unless the user turns clocks on. PlayChooser already
picks the move there, within time limits from the analysis settings:

| Stage | Limit by default |
|---|---|
| Sim, 15 or more tiles in the bag | 15 s |
| Sim, 5-14 tiles in the bag | 180 s, with RLAMC on |
| Pre-endgame | 10 minutes |
| Endgame | 5 minutes |

- **These limits stay,** and so does the user's control over them. PlayChooser
  decides everything else.
- **Late sims keep the longer limit** whether or not PlayChooser picks RLAMC. Today
  the app gives it only when RLAMC is on, so a sim without RLAMC would drop to 15 s
  and MAGPIE could play worse there than it does now.
- **Saving time and stopping early do nothing,** because there is no clock to save.
  All the other features apply.

### How RLAMC is decided

| Version | Who decides |
|---|---|
| Main today | The user: `-rlamc true` turns it on for every sim |
| #1148 (open, not merged) | PlayChooser, at exactly 5 tiles in the bag with at least 60 ts, unless the user set `-lamc` or `-rlamc` |
| This plan | PlayChooser, from the bag and the time, unless the user sets `-pcrlamc` |

- `auto` starts from #1148's rule, but step 6 has to confirm it. RLAMC's measured
  gain at bag 5 (+0.71 ± 0.21) may have come from the LAMC inside it: LAMC alone
  gained +0.83 ± 0.24 there. The two were never tested side by side.
- **If RLAMC does not beat LAMC at bag 5 in step 6,** `auto` will not pick it on
  moves of ordinary length. `-pcrlamc true` still will.
- At bags 6 and 7, RLAMC showed no gain even with 240 ts, so `auto` does not use it
  above 5 tiles on moves of ordinary length.
- **Very long late sims are separate.** An untimed game in MAGPIEdx gives them 180 s,
  about 2,000 ts on 11 threads, and uses RLAMC. Step 6 tests that too.

### Left alone on purpose

| Setting | Why |
|---|---|
| Win% and spread weights | A preference, not strength |
| PAT in rollouts | Part of the player's evaluation, and on in autoplay |
| Bag cycling, exact finish | `auto` keeps them on. Bag cycling won 50.22% over 169,550 pairs (#764) |
| How rollouts are shared among plays | No better candidate |
| Margin forecast | No gain measured |
| Extra plays from blocking or tempo sources (#745, #917) | No gain measured in classic games, and LAMC already widens the choice |
| Inference temperatures | Already fitted by bag |

### Order of the decisions

1. On the first turn of the game, use the opening book if it has this rack.
2. Decide the seconds for this move from the clock.
3. Pick the solver from the bag and the time, before starting any of them.
4. For a sim: infer, or skip it if the predicted cost does not fit.
5. Pick ordinary, LAMC or RLAMC, then plays and plies, from the time left.
6. Run LAMC's search and build the census.
7. Roll out until the time is up or the answer is clear.

**One shared time limit.** Steering, LAMC and the census each have their own
limit today (25%, 30% and 25% of what is left at the time), and the census figure
is a forecast, not a cap. In the plan, inference may use the share that step 3
picks, not counting steering, which gets its own limit, also from step 3.
Rollouts always keep at least 40% of the move. LAMC, then the census, are cut to
fit. Steps 3 to 6 run with this rule on, so their results include it.

### Budget-only mode

`-movebudget` caps the move generations a player spends on each move in autoplay.
Every search already stops when it is spent. PlayChooser still needs a time limit
today: without a clock (`-pc1 0`) it takes 5 s a move, whatever the budget. On one
thread, that is only about 30,000 generations in a sim.

| Command | Today | Planned |
|---|---|---|
| `-pc1 0 -movebudget N` | 5 s or N generations, whichever ends first | N generations, with no time limit |
| `-pc1 0` | 5 s | Same |
| A clock and `-movebudget N` | Whichever ends first | Same, and both count in every choice |

- **Choices:** PlayChooser converts the generations left to thread-seconds and uses
  its usual rules. With a time limit too, it uses the smaller of the two.
- **Conversion:** sims, pre-endgames and endgames make generations at different
  rates, so each has its own, measured in step 1.
- **Shares:** the limits for inference, steering, LAMC and the census are counted in
  generations when there is no time limit.
- **Why:** the amount of search no longer depends on how fast or busy the computer
  is, which makes autoplay comparisons fairer. Games on several threads still do not
  repeat exactly.
- **Limits:** the budget is for each move, so there is nothing to save for later. The
  rules are tuned with time limits, so the conversion is approximate.
- MAGPIEdx always has a clock or a time limit, so it does not use this mode.

### Stopping early and the census

**Stopping early must not weaken the census.** With MAGPIE's usual stopping
rule on, #1150 counts only a sim's minimum rollouts and would often leave the
census off. PlayChooser has to tell it how many rollouts to expect separately.

## Steps

### How each test works

- **Decision test** (`pcoracle`): every setting picks a play at the same position
  in the same time, and a judge scores the picks. For sims the judge is long
  rollouts. When a setting infers, it uses the tiles the opponent really kept.
- **Positions:** NWL23, on the i7-1250U with 12 threads. The last turns before
  each position are played by a short sim, and each setting is told all of the
  opponent's plays in them, so carry-over is included.
- **What counts as a gain:** at least 2.5 standard errors on positions that did
  not suggest the setting, with at least 10 of them giving a different result.
  This is the rule in `RLAMC.md`. Old logs suggest settings; they never confirm
  them.
- **Ties:** keep the simpler setting, except that a rule based on measured speed
  beats one based on seconds, because it should transfer to other machines.
- **Every result is also given per game:** the gain times how often a player
  meets that kind of move. Bags 5-8 come up about 0.5 times a player a game.
- **Stopping a test early:** it may stop halfway if the answer is clear. A gain
  then needs 3 standard errors, not 2.5.
- **The census must run as it would in one PlayChooser.** The test divides memory
  among all its sims, which turned the census off everywhere in one trial. Each
  run sets this and reports how often the census ran. A run that does not match
  is thrown away.

### 1. Fixes, tools and speed (about 2 hours)

Fixes that need no strength test, each with its own unit test:

- Count the real bag everywhere (port #1112, plus the new bag rules).
- Predict an inference's cost from the last play and the bag. Skip it if that is
  over the limit, which step 3 sets. If the prediction was wrong, stop it at the
  limit, throw it away and sim without it. The limit does not count steering,
  which stops at its own limit and never causes an inference to be thrown away.
- Give the pre-endgame solver only the tiles returned after a phony, on a copy
  of the game with the rest of the opponent's rack put back in the bag. The
  solver's own flag would let it see their whole rack in autoplay. The test
  checks that hidden tiles never change the answer.
- Put the opening book and every other decision inside PlayChooser, and set it up
  through one shared function, so that MAGPIEdx's `choose` can use the same code.
- Take the increment and the overtime at which the game is lost as inputs. Autoplay
  has neither, so it passes none.
- Report what PlayChooser did on each move.
- Add the budget-only mode.
- Add PlayChooser's own settings and stop reading the ordinary ones. One test for
  each checks that `true` and `false` win, and that the ordinary setting changes
  nothing. Update the help and README.

Measurements:

- Rollouts and generations a second by bag, at the sizes in use. Also generations a
  second for the pre-endgame and endgame solvers.
- 1 thread for 8 s against 8 threads for 1 s, for sims, pre-endgame and endgame.
- How far pre-endgames get, and how long endgames take, by bag and ts.
- How often a bag 1-4 position is close, meaning the best play wins 5 to 95%.
- Each move's planned against real time. In an old match at 5 s a side, 101 of
  5,200 games' player clocks ran over, cause unknown.

`pcoracle` also needs the pre-endgame and endgame solvers, and an arm where
PlayChooser decides everything.

### 2. Pre-endgame and endgame (about 8 hours)

| Setting | What it is |
|---|---|
| Today | No nesting, best-reply opponent, every play |
| Nested | Today plus nesting one level deep over 8, 4, then 2 replies, and first-win early stages |
| `peg` command | Its timed settings: as Nested, but with a worst-case opponent and only plays leaving at most 1 tile |
| Sim | A sim in the same time, with inference on and LAMC at 30% |

"Nested" is there because the `peg` command changes several things at once. If
that bundle lost, we could not tell whether nesting was to blame.

| Bag | Time | Settings | Close positions |
|---|---|---|---|
| 1-2 | 4, 16 and 60 ts | All four | 100 a bag |
| 3-4 | 16 and 60 ts | All four | 40 a bag |
| 3-4 | 240 ts | Today, Nested | The same 40 a bag |

- **Time 5 positions a bag first,** judges included, and set the final counts from
  that. The hours above assume the picks differ in about 60% of positions.
- A setting is not dropped at longer times because it did nothing at short ones.
- **Judges.** Each scores only the plays that were picked, against both kinds of
  opponent:

| Bag | Worst-case opponent | Best-reply opponent |
|---|---|---|
| 1 | Complete solve | Complete solve |
| 2 | Complete solve | Nested solve of up to 600 ts |
| 3-4 | Nested solve of up to 1,200 ts | Nested solve of up to 1,200 ts |

- **Every judge is given the tiles the opponent really kept,** as in the sim tests.
  Otherwise the sim would be marked down for inferring correctly.
- Complete solves are not possible in the other cells. At bag 2 the best-reply
  opponent took 43 to 65 times as long, and one solve ran over 95 minutes.
- A gain counts only if it holds against both opponents. Because the judges favor
  nesting, part of the set is also checked with playouts that do not use it.
  Unresolved positions are reported.
- **What this can show:** at bags 3-4, only gains of about 3 win% or more in
  close positions. Nesting gained 3.3 to 4.0 in #569, so this could be borderline.
  If a setting looks better but is not proven, add up to 2 hours of positions. If it
  is still not proven, today's setting stays.
- Report how often a play was dropped unfinished at the time limit.
- **Endgame (1 hour of the 8):** spread only, against win or loss first, at 0.25,
  1, 4 and 16 ts, on the same positions that do not finish in the time. A long
  solve of the position after each pick is the judge, and positions it cannot
  finish are reported. This also gives step 8 its figures for the empty bag.
  Challenge decisions keep exact spreads.
- **Memory:** a bag-4 solve has run out of memory on the test laptop (15 GB). Use small
  tables and fewer positions at once.

### 3. Inference (about 3 hours)

What an inference costs depends mostly on how many tiles the opponent kept. On
one thread, in a small trial:

| Tiles kept | Median | Longest |
|---|---|---|
| 0-2 | 0.01 s or less | 0.03 s |
| 3 | 0.08 s | 0.19 s |
| 4 | 0.12 s | 0.29 s |
| 5 | 0.26 s | 0.54 s |
| Exchange | - | 16.6 s |

With 5 to 20 tiles in the bag, steering adds to this. It uses nearly its whole
limit, 25% of the move, almost every time.

So one on-or-off answer for each time would be wrong: in 0.3 s some inferences are
free and others take the whole move. The test compares limits instead.

| Time | Settings | Positions |
|---|---|---|
| 0.3 and 1 ts | Off; on; skip if predicted over 25% of the move; skip if over 50% | 2,000 each |
| 4 ts | Off; skip if over 50% | 1,500 |
| 1 and 4 ts, bag 5-20 | Skip if over 50%, with and without steering | 1,000 each |

- The first two rows run without steering, so that they measure only the inference.
- **What ships:** inference stays on, skipping one predicted to take over half the
  move. A 25% limit, no inference or no steering has to prove itself first.
- Longer moves are not tested. There an inference is a small part of the move, so
  they use the same 50% limit, with steering as today.
- Bags 5-20 are reported apart from 21 and up.
- Each setting is also applied to the opponent's earlier plays, so what a skip
  loses in carry-over is counted.
- Results are also split by the predicted share of the move.
- Exchanges are about 1 play in 70, too few to judge separately. They are only
  timed.

### 4. LAMC (about 2 hours)

Before the census, LAMC at a 30% share gained this much:

| Bag | 1 ts | 4 ts | 16 ts | 60 ts |
|---|---|---|---|---|
| 5-8 | +0.12 ± 0.07 | **+0.62 ± 0.13** | **+0.46 ± 0.11** | **+0.58 ± 0.23** |
| 9-12 | +0.05 ± 0.05 | +0.05 ± 0.06 | +0.07 ± 0.04 | +0.08 ± 0.07 |
| 13-20 | -0.01 ± 0.02 | +0.06 ± 0.03 | +0.04 ± 0.02 | -0.01 ± 0.03 |

- **Test:** with and without LAMC, with today's sizes. Most of the time goes to bags
  5-8, at 1, 4, 16 and 60 ts. Bags 9-12 get a smaller run at 4 and 16 ts.
- LAMC stays off from bag 13 up. Its gain there is too small to prove in the time
  available.

### 5. Sim size (about 1.5 hours)

This comes after LAMC because the best size may differ with it on: more plays
help an ordinary sim by widening the choice, which LAMC already does. Each row
runs with LAMC wherever step 4 turned it on.

Old logs suggest the bag matters. At 4 s, 30 x 4 against 15 x 2 was +0.48 ± 0.22
at bag 5-12 and -0.01 ± 0.03 at 31-60.

| Bag | Time | Sizes |
|---|---|---|
| 5-12 | 4 ts | 15 x 2, 30 x 4, 100 x 5 |
| 5-12 | 16 ts | 15 x 4, 30 x 4, 100 x 5 |

Everywhere else today's sizes stay: 15 x 2 below 10 ts, 30 x 4 from 10, 60 x 4 from
30 and 100 x 5 from 60.

If the size changes where LAMC is on, LAMC is checked once more at that size.

### 6. RLAMC (about 9.5 hours)

| Bag | Time | Settings | Positions |
|---|---|---|---|
| 5 | 240 ts | The best sim from steps 4 and 5; RLAMC with LAMC inside it, 15 x 4 | 200 |
| 5 | 60 ts | The same two, only if RLAMC wins at 240 ts | 300 |
| 5-14 | 2,000 ts | The same two | 50 |

- Inference is on for both, since that is how PlayChooser would run them. RLAMC's
  inner searches ignore the inferred rack, so its gain may be smaller than before.
- `auto` uses RLAMC at bag 5 from the shortest time at which it wins.
- **What the bag 5 runs can show:** gains of about 0.7 win% a decision or more. Missing a
  smaller one costs under 0.1 win% a game, since a player has 5 tiles in the bag
  about once in 8 games.
- The 60 ts run adds about 2 hours if it is needed.
- **The 2,000 ts run** (about 5.5 hours) stands for late sims in MAGPIEdx's untimed
  games. MAGPIEdx uses RLAMC there today, so that is the behavior that stays: from
  1,500 ts, `auto` uses RLAMC at bags 5-14 unless this run shows the ordinary sim is
  better. With 50 positions it can only show differences of about 0.9 win% or more.
- The cutoff is 1,500 and not 2,000 because 180 s on 11 threads is 1,980 ts, less what
  the inference takes. Slower computers get less. Between 240 and 1,500 ts nothing is
  tested, so there `auto` uses RLAMC only at bag 5, and only if it won at 240.

### 7. Opening book (about half an hour)

- The book's play against the sim's at 1, 4 and 16 ts, on opening racks. CSW24,
  the only lexicon with a book.
- If it is at least as good, PlayChooser uses it on the first turn of the game
  whenever a matching book is loaded, and saves that move's share of the clock.
  A turn after a pass or an exchange does not count: the book was not made for it.

### 8. Clock: stopping early and saving time (about 4.5 hours)

- **Strength against time (1.5 hours).** The same setting plays the same 750
  positions at 1, 4, 16 and 60 ts, judged together. Earlier steps cannot supply
  this, because each compares settings within one time. Step 2 does the same for
  the solvers by using the same positions at every time.
- **Stopping early (1 hour).** Apply each rule to recorded sims, then run the
  best one live to check the census still works. Rules: never stop, MAGPIE's 99%
  rule, and #637's rule. #637's was built for sims far longer than most moves
  here, so it may only matter from about 16 ts. The best one is also judged on moves
  where it stops, against not stopping.
- **Splitting the clock (1 hour).** Play whole clock rules through recorded
  games, using only what is known at each turn, with clocks of 5 s, 25 s, 1, 5 and
  25 minutes a side on 1 and 8 threads. Rules: the even split; more for sims; more
  for the pre-endgame; a small reserve for one hard endgame, with most of what is
  left going to the first endgame move.
- **Long clocks (1 hour).** MAGPIEdx's clocks start at 25 minutes a side, on every
  core but one. That is about 16,500 ts here, or over 1,000 ts a move. Whether
  saving helps there depends on whether hard pre-endgames gain from still more
  time. So: 10 close positions at bags 3-4, comparing the solver's pick after
  1,000 ts with its pick after 3,000. If the picks rarely change, the even split
  stays for long clocks.
- **What to expect:** saving for bags 1-5 looks promising. Saving much for the
  empty bag does not: in seven 60 s games on 10 threads, 10 of 11 such moves took
  under 0.45 s. One thread on a short clock may differ.
- **Unused time is reported for every rule.** The rule of Crab, another
  engine, was tested earlier. It left more of the clock unused than the even split and scored worse.

### 9. Final check (about 8 hours)

This is the only test of everything together, so it is not cut to save time.

This runs on clocks, not fixed times. With a fixed time PlayChooser neither splits
a clock nor stops early, so that test would miss step 8's changes.

- **Clocks:** 1 and 5 minutes a side, one thread.
- **First, each version's clock.** Each one plays through the same recorded games,
  spending its own clock, which shows how much it has left at each stage.
- **Then fresh positions.** Each version starts with the clock it would have there,
  sets its own seconds and decides everything itself. Differing picks are judged.
- **Sampled by stage:** bag 0, 1-4, 5-8 and 9-86, with extra positions at 1-8
  where the changes are. The total adds each stage's gain times how often it
  comes up. Bags 0-4 use step 2's judges.

| Test | Hours | Question |
|---|---|---|
| Finished version against #1150's | 4 | Is the whole PR stronger? |
| New clock split against the even split, only where the seconds differ | 2 | Does saving time help? |
| Game pairs at 5 s a side | 1 | Overruns, unused time, large mistakes |
| Budget-only mode against a time limit, with budgets equal to 4 and 60 ts | 1 | Does it make the same choices, and do its picks score about the same? |

**What ships without a proven gain:**

Everything else follows the 2.5 standard error rule. These do not, and the rules for
them are set now:

- **Inference limit:** skip an inference predicted to take over half the move. The
  rest of the move would be too short for a good sim.
- **Clock split:** the new one, if it is ahead in step 8's replay and at least one
  standard error ahead here. Otherwise the even split. This bar is lower than the
  usual 2.5 because these hours could only prove a gain of about 0.7 to 1.5 win% a
  game, which is more than expected.
- **Early stopping:** on, if step 8 shows its loss is under 0.05 win% per stopped
  move. The time it frees goes to later moves.
- **Opening book:** on, if it is at least as good as the sim. It also saves time.
- **RLAMC in very long late sims:** on from 1,500 ts at bags 5-14, as in MAGPIEdx
  today, unless step 6 shows the ordinary sim is better.
- **Clocks between the tested lengths** use the rule of the nearest one. Clocks
  over 5 minutes on one thread also need step 8's long-clock test to have shown a
  use for more time.

**If the finished version is not ahead of #1150's,** that is reported here and
explained before this PR is marked ready.

### 10. MAGPIEdx (about 1 hour)

Done on `gui-plan` in the companion PR, after step 9:

- Bring main in, and close the gaps listed in "Making it all work in MAGPIEdx".
- **Same choices:** at the same positions, with the same settings and time,
  `choose` and autoplay's PlayChooser must make the same decisions.
- **Every feature reaches the app:** through the app's own interface to the engine,
  one position for each feature checks that `choose` reports using it, and that On
  and Off work.
- **Whole games** at 3 and 25 minutes a side, with and without an increment: no
  overruns, and the reported decisions match the clock.
- **Untimed games:** each stage gets its limit from the settings, and a late sim gets
  the longer one with RLAMC on, off or automatic.
- **Limit:** these check that the features run. They do not measure strength again,
  or against people.

### Total

About 40 hours of computer time, or up to 44 if steps 2 and 6 need their extra runs.
This does not include writing the code, review or CI.

## Review comments on earlier PRs

| Comment | Handled in |
|---|---|
| #1148: RLAMC was not measured with inference, and its inner searches ignore the inferred rack | Step 6 measures it with inference on |
| #1148: `-rlamc*` and `-lamc*` options are ignored without `-rlamc true` | They never affect PlayChooser, and the help says so. `-pcrlamc` and `-pclamc` do |
| #1150: RLAMC's 60 ts cutoff needs measuring again | Step 6 |
| #1150: strength was not measured | Step 9 can add #1150 with the census off as a third version |
| #1136: LAMC silently did nothing on short budgets | Every run reports how often LAMC, inference and the census ran |
| #1136: a size had no result behind it | Every value this PR changes has its own run |
| #1136: size must follow the time and generations left | One shared limit; step 1 measures the rate |
| #1136: a test missed a sim that ignored its budget | Each new output is tested on a real move, not only on its rule |

## Pull requests

- **The main PR** is the one this plan is in. It holds only the plan until the plan
  has been reviewed.
- **It takes over from #1148,** keeping the fixes from #1136's second review and its
  RLAMC rule, with the cutoff step 6 supports. #1148 will be closed, with a reply
  saying where each point went, once work on this plan starts.
- **It stays a draft until step 9 is done.** Each step adds commits, a comment with
  its results (including those that showed no gain), and an updated description.
- **A companion PR** into `gui-plan` carries step 10. It has to be separate, because
  `choose` and MAGPIEdx do not exist on main. It can only be finished once the main
  PR is merged.
- **[#1151](https://github.com/jvc56/MAGPIE/pull/1151)** (draft) changes which plays a
  sim can rule out and when it can stop. If it merges before step 3, the tests start
  from it. If it merges later, step 8's early stopping has to be checked again.

## Not in this PR

| Idea | Why not now |
|---|---|
| Thinking on the opponent's time | Needs a PlayChooser that lives through the game. MAGPIEdx makes a new one each move |
| Measuring the belief network's strength | It exists only on the GUI branch, and the tests here have no human opponents. It guesses people better (+0.38 to +0.62 bits) and MAGPIE worse |
| Weighting the pre-endgame solver by the inference | The solver treats all unseen tiles as equally likely and has no input for this. It could help at bags 1-4, but it is a change to the solver |
| MAGPIEdx's time limit for challenge decisions | It is a fixed 5 s, only spent on phonies |

## Limits

- One lexicon (except the book) and one laptop, with 12 threads.
- The opponent in the tests is MAGPIE. Inference may gain less against people.
- Clocks above about 60 ts a move rest on the pre-endgame runs and on assuming
  sims gain little more.
- Later steps build on earlier ones. Step 9 would show a bad combination but not
  which part caused it.
