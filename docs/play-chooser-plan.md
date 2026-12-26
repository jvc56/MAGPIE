# Plan: make PlayChooser as strong as possible

Written 2026-12-24.

## Status

**In progress** since 2026-12-24, when the owner of the PR gave the go-ahead. To go on with it,
read all of this file first, then start from
[Guide for whoever builds this](#guide-for-whoever-builds-this).

| Step | State | Result |
|---|---|---|
| 1. Fixes, tools and speed | Done | Fixes and tools in. [What was measured](#what-step-1-measured). Steering could not finish on moves under about 100 ts and took a quarter of them; it now runs only if it can |
| 2. Pre-endgame and endgame | Done | [What was measured](#what-step-2-measured). Nesting and first-win early stages are on: at bags 1-2 from 2 ts (+0.94 ± 0.30 win% in close positions, 3.1 standard errors) and at bags 3-4 from 120 ts (+1.49 ± 0.53, 2.8). No sims at bags 1-4 (never better, and 4.0 ± 1.0 worse at bags 1-2). Endgames keep solving for spread |
| 3. Inference | Done | [What was measured](#what-step-3-measured). Off for slices of 0.5 to 2 ts (+0.048 ± 0.019 win%, 2.6 standard errors). On everywhere else, skipped if predicted to take over half the slice: nothing beat that at 0.3 or 4 ts |
| 4. LAMC | Done | [What was measured](#what-step-4-measured). On at bags 5-8 from 2 ts left after inferring: +0.257 ± 0.083 win% over 4, 16 and 60 ts, 3.1 standard errors. Off below 2 ts (+0.35 ± 0.22 at 1 ts, 1.6) and at other bags |
| 5. Sim size | Done | [What was measured](#what-step-5-measured). At bags 13-30, 15 x 4 replaces 15 x 2 from 2 to 10 ts (+0.142 ± 0.037 win%, 3.8 standard errors). Every other size stays; at bags 5-12 and 4 ts, 30 x 4 just missed the bar of 3 (+0.199 ± 0.069, 2.9) |
| 6. RLAMC | Done | [What was measured](#what-step-6-measured). `auto` leaves RLAMC off on every clock: at bag 5 with 240 ts it was 1.087 ± 0.177 win% behind the LAMC sim. The judge scores plays the way that sim does, so the size of the loss is not to be trusted |
| 7. Opening book | Done | On whenever a matching book is loaded. No runs, by the owner's decision |
| 8. Clock | Done | [What was measured](#what-step-8-measured). The even split stays, and sims now stop early with 13 or more tiles in the bag: +0.245 ± 0.066 win% a game in the replay, 3.7 standard errors, for at most 0.0015 win% lost a stop. Running on and saving time for late sims gained nothing and stay off |
| 9. Final check | Done | [What was measured](#what-step-9-measured). The finished version is 0.410 ± 0.131 win% a side and game ahead of today's at 1 and 5 minutes a side, 3.1 standard errors. It never ran over at 5 s a side, where main did on a fifth of its clocks. A budget of generations chooses as a time limit does |
| 10. MAGPIEdx | Done, in a draft PR into `gui-plan` | [What was checked](#what-step-10-checked). `choose` decides as autoplay does, the app's four controls reach it, and four whole games at 3 and 25 minutes a side had no overruns |

Update this table in the same commit as each step's work, with the numbers that decided it.

## What this is for

PlayChooser picks a computer player's move. For each move it decides how long to
think and whether to sim or to solve the position. Autoplay uses it for timed games,
and MAGPIEdx uses it when someone plays against MAGPIE.

**Goal:** PlayChooser should use everything MAGPIE knows about the position and the
clock to set everything that affects strength.

**Starting point:** main at 68652cbb9, called "today" below. It has
[#1150](https://github.com/jvc56/MAGPIE/pull/1150), which made PlayChooser's sims
faster, and [#1151](https://github.com/jvc56/MAGPIE/pull/1151), which changed which plays
a sim can rule out and when it can stop. All tests are run on it.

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
- **Slice:** the time PlayChooser plans to spend on a move.
- **Decided game:** one where the score and the tiles left make every play a near-certain
  win, or every play a near-certain loss.
- **±:** one standard error.

## What is wrong today

| Problem | Evidence |
|---|---|
| **The pre-endgame solver runs cut down.** The `peg` command also looks ahead inside plays that leave tiles in the bag (nesting) and speeds up its early stages (first-win) | #569: nesting gained 3.3 win% a position at bag 3 (60 s) and 4.0 at bag 2 (8 s), several threads, close positions only. On short clocks it may do nothing |
| **Short pre-endgames stop at a quick first pass** | At 60 s on 10 threads, most bag 3-4 solves finished only that pass. A sim might choose better |
| **The bag is miscounted when the opponent's rack is hidden,** as in MAGPIEdx: the count includes their 7 tiles | #1112 found every bag 1-4 move of two matches simmed instead of solved. Fixed only on the GUI branch; autoplay is not affected |
| **Inference has no time limit** | One opening exchange took 16.6 s on a 1 s move |
| **Sims almost never stop early,** even when one play is clearly best | PlayChooser turns the stopping rule off. Since #1151 a sim still ends if every other play is dominated, or similar to the best one and shown to be close to it, or if the result is certain. All three are rare |
| **A hard move gets no more time than an easy one** | Code. Every sim ends at its slice |
| **The clock is split evenly** over the plays expected to be left; nothing is saved on purpose | Code |
| **The score plays no part** in how long to think | Code. In a decided game a sim runs to its limit to separate plays by a few points of spread |
| **Sizes, LAMC and RLAMC were tuned before the census and #1151,** with inference off | #1150: with PAT, sims of 2 s gain 33-39% at bag 5-12, 52-82% at 13-30, 24-76% at 31-60. #1151: similar plays now get rollouts too |

## Inputs and outputs

### Inputs: what PlayChooser looks at

| Input | Used today | Planned use |
|---|---|---|
| Total clock left | Split evenly | How much to spend now and how much to save |
| Increment (MAGPIEdx) | Not used | Added to the clock when it is split, once for every play left but the last |
| Overtime | Only once the clock has run out | Same. The plan never counts on it, because it costs points |
| Fixed time a move, instead of a clock | Used as is | Same; no reason to stop early |
| Threads | Sim size | Everything that depends on time, converted separately for each solver if they scale differently |
| Score | Only inside the sims and solvers | How soon a sim may stop, and how large a slice the move gets |
| Tiles in the bag | Solver, plays left | Also clock split, inference, sim size, LAMC, RLAMC |
| Whether the opponent's rack is known, and any tiles returned after a phony | Skips inference; given to the sim only | Also given to the pre-endgame solver |
| Opponent's last play: type and tiles kept | Infer unless it was a pass | Predict what the inference costs, and skip it if that is too much of the move |
| What earlier inferences carried over | Used, but lost whenever an inference is skipped | Count that loss before skipping |
| How the sim is going: how clear the best play is, and how much better any other could still be | Almost not used (see "What is wrong today") | Stop early, or run past the slice, when a clock is running |
| How fast this position sims | Not used | Set the sim's size, if step 1 shows it transfers better than seconds |
| First turn of the game, and an opening book for the lexicon | Autoplay's `-book` only, off by default | Use the book before any search |
| Move generations left (`-movebudget`) | Stops the search, but decides nothing; #1148 uses it for sim size | Everything that depends on time, alone or with a time limit (see "Budget-only mode") |
| Free memory | Census (#1150) | Same |
| The user's ordinary settings, such as `-rlamc` or `-np1` | Some change PlayChooser, others are ignored | None changes PlayChooser |
| PlayChooser's own settings | None exist | `true`, `false` or `auto` for each output (see "PlayChooser's own settings") |

### Outputs: what PlayChooser sets

| Output | Today (#1150) | Inputs that will decide it | Step |
|---|---|---|---|
| Slice: seconds for this move, and time saved for later | Clock left / plays left; kept in step 8 | Total clock, bag | 8 |
| Stop early | Almost never; since step 8 on a clock with 13 or more tiles in the bag | How clear the best play is, how much better another could be, bag, clock running | 8 |
| Run past the slice, and how far | Never; kept in step 8 | How likely more time is to change the pick, time set aside for later moves | 8 |
| Opening book | Only if the user turns on autoplay's `-book`, which plays before PlayChooser is asked | First turn, book loaded | 7 |
| Solver: static, sim, pre-endgame, endgame | Pre-endgame at every bag of 1-4 | Bag, ts | 2 |
| Pre-endgame: nesting, and its schedule | Off; since step 2 on from 2 ts at bags 1-2 and 120 ts at 3-4 | Bag, ts | 2 |
| Pre-endgame: first-win early stages | Off; since step 2 on with nesting | Bag, ts | 2 |
| Pre-endgame: opponent model | Best reply on what they can see; the `peg` command assumes the worst case | Bag, ts | 2 |
| Pre-endgame: which plays to consider | All; the `peg` command only takes those that leave at most 1 tile | Bag, ts | 2 |
| Endgame: settle win or loss first, then spread | Spread only | Ts; only when choosing a move | 2 |
| Inference: on or off, and its time limit | On, no limit; since step 3 off from 0.5 to 2 ts and otherwise held to half the slice | Ts, predicted cost as a share of the move, last play, carry-over | 3 |
| Steering of the inference | On if 20 or fewer tiles were in the bag before the opponent's play | Bag, and whether it can finish in its share of the move: about 100 ts or more | 1 |
| Search: ordinary or LAMC | Ordinary; since step 4 LAMC at bags 5-8 from 2 ts | Ts, bag | 4 |
| Plays and plies | By ts: 15 x 2, 30 x 4, 60 x 4, 100 x 5; since step 5 also 15 x 4 at bags 13-30 from 2 to 10 ts | Ts, bag | 5 |
| Search: RLAMC | Only if the user turns it on | Never on a clock (step 6); in an untimed game, what MAGPIEdx asks for | 6 |
| LAMC's share of the time | 30% if the user turns LAMC on | Stays at 30% | - |
| Minimum rollouts a play | 30 | Stays at 30; 15 with RLAMC, as #1148 measured. #1151's new default of 1 is for ordinary sims | - |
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
| Stopping early | `-pcstop` | `-scondition`, `-sc1`, `-threshold` |
| How much better another play may still be when a sim stops | `-pcstopmargin` (number) | `-prunemargin` |
| Running past the slice | `-pcoverrun` | None |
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
- **Fixed at their defaults** in PlayChooser, whatever the user sets: #1151's
  `-certainmargin`, `-prunesamples` and `-cutoff`, the pre-endgame's `-pegstride`, and how
  many racks and rollouts steering uses.
- **Challenge decisions keep today's searches.** To decide on a challenge, PlayChooser
  values two positions with different bags and compares them. Both use the ordinary sim and
  the pre-endgame solver's quick first pass, with no LAMC, RLAMC, early stop or running on.
  A rule based on the bag could otherwise treat the two differently.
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
| Belief network, in sims and in the pre-endgame solver | Follows its own switch | Add `-pcbelief`, for both. `auto` uses the network where it fits, since it guesses people better than MAGPIE's own inference does |
| Bag count with the human's rack hidden | Already fixed there (#1112) | Main takes the same fix, so both agree |
| Tiles seen in a phony | Reach the sim, and the pre-endgame solver through the belief network | Main: they reach the solver without the network too. Where the network is on, it stays in charge |
| Saving time, stopping early, running past the slice | `choose` gets only the time used and the total | Pass the increment, so that the split counts it |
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
| Sim, 12 or more tiles in the bag | 15 s |
| Sim, 5-11 tiles in the bag | 180 s, with RLAMC on |
| Pre-endgame | 10 minutes |
| Endgame | 5 minutes |

- **These limits stay,** and so does the user's control over them. PlayChooser
  decides everything else.
- **Late sims keep the longer limit** whether or not PlayChooser picks RLAMC. Today
  the app gives it only when RLAMC is on, so a sim without RLAMC would drop to 15 s
  and MAGPIE could play worse there than it does now.
- **Saving time, stopping early and running past the slice do nothing,** because there
  is no clock to save. The limits above are never exceeded. All the other features
  apply.

### How RLAMC is decided

| Version | Who decides |
|---|---|
| Main today | The user: `-rlamc true` turns it on for every sim |
| #1148 (open, not merged) | PlayChooser, at exactly 5 tiles in the bag with at least 60 ts, unless the user set `-lamc` or `-rlamc` |
| This plan | PlayChooser, from the bag and the time, unless the user sets `-pcrlamc` |

- **On a clock, `auto` never picks RLAMC.** `-pcrlamc true` still does. RLAMC's gain at bag 5
  in #1148 (+0.71 ± 0.21) was over a sim without LAMC, and LAMC alone gained +0.83 ± 0.24
  there. Side by side in step 6, RLAMC did not beat the LAMC sim.
- At bags 6 and 7, RLAMC showed no gain even with 240 ts, so `auto` does not use it
  above 5 tiles on a clock.
- **Late sims in MAGPIEdx's untimed games are separate.** They get 180 s and RLAMC, at 11
  tiles in the bag or fewer unless the user changes that. `choose` passes this on, and
  `auto` follows it. It applies only to untimed games, however long a clock is (see step 6).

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
2. Decide the slice for this move from the clock, the bag and the score, and the most it
   may run to.
3. Pick the solver from the bag and the time, before starting any of them.
4. For a sim: infer, or skip it if the predicted cost does not fit.
5. Pick ordinary, LAMC or RLAMC, then plays and plies, from what is left of the slice.
6. Run LAMC's search and build the census.
7. Roll out until nothing left to learn matters, or the slice is over. A hard move may
   go on past its slice, up to its limit.

**One shared time limit.** Steering, LAMC and the census each have their own
limit today (25%, 30% and 25% of what is left at the time), and the census figure
is a forecast, not a cap. In the plan:

| Part | Limit |
|---|---|
| Inference and steering together | 50% of the slice, which step 3 left as it was. Steering is cut first |
| LAMC | 30% of what is left, cut so that the rollouts keep 40% of the slice. Skipped if it would get under 10% |
| Census | Today's quarter of the sim's own time. It counts as part of the rollouts' 40%, because it speeds them up |

**Which time each choice goes by.** LAMC and RLAMC are turned on or off by the time left after
the inference, because that is all that is known then. The sim's size goes by the time left
after LAMC too, as today. Steps 4 to 6 record both, and their results are applied that way.
Time past the slice never counts, and goes only to more rollouts. Steps 3 to 6 run with
these rules on, so their results include them.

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
- **Limits:** the budget is for each move, so there is nothing to save for later, and no
  move runs past its budget. The
  rules are tuned with time limits, so the conversion is approximate.
- MAGPIEdx always has a clock or a time limit, so it does not use this mode.

### When a sim stops, and when it runs on

Only for moves on a clock. With a fixed time, a budget alone or an untimed game, a sim
runs to its limit as it does today.

This is what step 8 set out to test. Only stopping early came out of it, at bags 13-86 and
the margin of 0.25. See [what step 8 measured](#what-step-8-measured).

**It stops early** when every other play is out. A play is out if, at the stopping
confidence, the sim shows either of these:

- **It is worse** than the best play. This is MAGPIE's usual rule, as #1151 left it.
- **It can't be better by enough to matter.** #1151 has this test for similar plays, with
  a margin of 0.1. Here it applies to every play. #1151 tried that for ordinary sims: it
  saved 6% of the rollouts at 0.1 and 17% at 0.25, with no loss that showed. It was left
  out there because saving time was not the aim. On a clock it is.

#1151's limits on that test stay: at least 100 shared samples, and never on an empty board.
A sample can be 14 rollouts, so in sims of about 1 ts, and on the first turn, this part will
rarely stop anything.

**The score sets the margin.** In a decided game all the plays tie on win%, and only spread
is left to gain. Waiting for one to be clearly best could take the whole slice every time,
so a larger margin and a smaller slice are tried there. PlayChooser calls a game decided
when its win% table, given the score and the tiles left, puts all of the 15 best static plays
under 1%, or all of them over 99%.

**What a margin is worth.** It is in the value sims rank by, which mixes win% and spread. At
the default weights, 0.1 is 0.15 win%, or in spread about 1 point in a close game and 3 points
at a lead of 200. So the margin has to stay small in decided games too, and step 8 counts
the points they lose.

**It runs past the slice** when the move is hard. How hard is measured at the end of the
slice by how clearly the best play leads its closest rival on the samples they share,
the same figure the stopping rule uses. The move is hard if that is under a cutoff. Step
8 sets one for bags 5-12 and one for 13-86: the ones that score best on the half of its
positions that chooses the rule. A sim running on stops as soon as it is settled or no
longer hard. A move the stopping rule calls settled is never hard, even at bags where
sims may not stop early, and neither is a move in a decided game.

- **The cap** is 2 or 3 slices, whichever step 8 supports. A sim may take at most a
  quarter of the time set aside for later sims, and nothing from the pre-endgame's or
  the endgame's. A solver may take at most a quarter of all that is set aside. The clock
  itself, without overtime, is a hard limit.
- **Why:** time saved is worth nothing unless a later move uses it. #637's time manager
  ended its games with 28 s unspent on average, against 21 s for the even split (72 game
  pairs, in the notes on its branch).
- **Solvers:** the pre-endgame solver may run on under the same cap if its last finished
  stage changed the best play, or none finished. The endgame solver does the same with its
  depths. The pre-endgame solver's time limit can't be moved while it runs, so it is
  resumed from its checkpoint. Weighted by the belief network it can't be resumed, so
  there it never runs on.

**The census must know how long to expect the sim to be.** With a stopping rule on, MAGPIE
now assumes 30,000 rollouts, or as many as fit in the time if that is fewer. Before #1151
it counted only the minimum. That is still too low for PlayChooser from about 3 ts up, and
could leave the census off where it pays. So PlayChooser passes its own figure: all the
rollouts that fit in the slice. Step 8 first tried half of them, since such sims usually stop
early. The census then ran in 54 of 112 sims, against 85 without stopping, and the sims that
went without included the hard ones that never stop.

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
- **Errors are worked out by position.** Where one result covers several times, or several
  stops in one position, each position's results are averaged first. Results at the
  same position go up and down together, so counting them separately would make the error
  look too small.
- **Ties:** keep the simpler setting, except that a rule based on measured speed
  beats one based on seconds, because it should transfer to other machines.
- **Every result is also given per game:** the gain times how often a player
  meets that kind of move. Bags 5-8 come up about 0.5 times a player a game.
- **Stopping a test early:** it may stop halfway if the answer is clear. A gain
  then needs 3 standard errors, not 2.5.
- **The census must run as it would in one PlayChooser.** Counting every sim of the test at
  once divides the memory among them, which turned the census off everywhere in one trial.
  So each arm says it is the only one (`sim_census_rollout_sims_at_once` of 1), and few
  enough positions run at once for all their censuses to fit. Each run reports how
  often the census ran. A run in which it was refused for lack of memory is thrown away.
- **Long runs are split** into parts of under an hour that can be resumed, each under a
  memory cap. The laptop has run out of memory in earlier work.

### 1. Fixes, tools and speed (about 2 hours)

Fixes that need no strength test, each with its own unit test:

- Count the real bag everywhere (port #1112, plus the new bag rules).
- Predict an inference's cost from the last play and the bag. Skip it if that is
  over the limit, which step 3 sets. If the prediction was wrong, stop it at the
  limit, throw it away and sim without it. Steering gets the smaller of
  25% of the slice and what the inference left of the shared limit. Running out of
  steering time never causes an inference to be thrown away.
- Give the pre-endgame solver only the tiles returned after a phony, on a copy
  of the game with the rest of the opponent's rack put back in the bag. The
  solver's own flag would let it see their whole rack in autoplay. The test
  checks that hidden tiles never change the answer.
- Put the opening book and every other decision inside PlayChooser, and set it up
  through one shared function, so that MAGPIEdx's `choose` can use the same code.
- Take the increment as an input. Autoplay has none, so it passes none.
- Report what PlayChooser did on each move.
- Add the budget-only mode.
- Let a sim stop on a margin for every play, and take a soft and a hard time limit. Let the
  pre-endgame solver be resumed for more time, with a test that it then chooses as one
  uninterrupted solve does. All of it was off until step 8.
- Add PlayChooser's own settings and stop reading the ordinary ones. One test for
  each checks that `true` and `false` win, and that the ordinary setting changes
  nothing. Update the help and README.

Measurements:

- Rollouts and generations a second by bag, at the sizes in use. Also generations a
  second for the pre-endgame and endgame solvers.
- How long an inference takes, by tiles kept, size of exchange, bag and threads. The
  prediction of its cost is fitted to this before step 3.
- 1 thread for 8 s against 8 threads for 1 s, for sims, pre-endgame and endgame.
- How far pre-endgames get, and how long endgames take, by bag and ts.
- How often a bag 1-4 position is close, meaning the best play wins 5 to 95%.
- Each move's planned against real time. In an old match at 5 s a side, 101 of
  5,200 games' player clocks ran over, cause unknown.

`pcoracle` also needs the pre-endgame and endgame solvers, and an arm where
PlayChooser decides everything.

#### What step 1 measured

On the i7-1250U with 12 threads busy, one position a thread, at commit `2e3dc55c`; sims and
exchanges at `c7106297`.

**A thread-second here is a slow one.** One thread with the machine to itself made 3 to 4
times as many rollouts a second as each of 12 did (about 16,000 against 3,700 to 5,500
at 15 x 2). So a real game on one thread gets the search of 3 to 4 times its seconds in these
tests, and settings that go by thread-seconds may change over later there than they should.

**Sims.** Medians over 120 positions. The census is why late sims are quicker.

| Bag | 15 x 2, rollouts a ts | 100 x 5 | Generations a ts, 15 x 2 | 100 x 5 |
|---|---|---|---|---|
| 1-4 | 5,200 | 5,100 | 15,900 | 14,900 |
| 5-12 | 4,300 | 2,600 | 14,500 | 12,200 |
| 13-30 | 5,500 | 1,200 | 12,000 | 7,200 |
| 31-60 | 4,900 | 1,300 | 10,000 | 6,600 |
| 61-86 | 3,700 | 1,300 | 7,400 | 6,700 |

The endgame solver makes about 150,000 a ts, and the pre-endgame solver 15,000 to 130,000: the
fewer tiles in the bag and the longer it runs, the more of them are in endgames.
PlayChooser took 6,000 everywhere; for sims it now goes by the bag.

**Inference.** Median ts without steering, on 2,962 plays and 48 exchanges. What it costs
depends on the bag as much as on the tiles kept, so the prediction now uses both.

| Bag | Kept 2 | Kept 3 | Kept 4 | Kept 5 | Exchange |
|---|---|---|---|---|---|
| 12 | 0.01 | 0.03 | 0.03 | 0.02 | 0.09 |
| 30 | 0.02 | 0.12 | 0.10 | 0.18 | 0.7 |
| 60 | 0.02 | 0.17 | 0.20 | 0.43 | 6.3 |
| 86 | 0.01 | 0.08 | 0.23 | 0.71 | 16 |

**Steering** samples 500 racks and keeps nothing with fewer than half of them. Half took about
25 ts. It may take a quarter of a move, so on any move under about 100 ts at 20 tiles or fewer
it used up its quarter and was thrown away. PlayChooser now starts it only if it can finish.

**8 threads for 1 s against 1 for 8 s:** half the rollouts (0.38 to 0.57 of them), 0.47 to
0.64 of a pre-endgame's generations. Endgames and inferences finished about 4 times as fast.

**Pre-endgames** get less far than was assumed. How many of today's solves had finished the
quick first pass, and at least one stage of endgames:

| Bag | Positions | 4 ts | 16 ts | 60 ts |
|---|---|---|---|---|
| 1 | 9 | 7, 1 | 9, 5 | 9, 8 |
| 2 | 20 | 11, 0 | 19, 2 | 20, 15 |
| 3 | 14 | 1, 0 | 6, 1 | 10, 4 |
| 4 | 5 | 0, 0 | 0, 0 | 2, 0 |

**Endgames:** 32 of 60 solved within 0.25 ts, 41 within 1, 52 within 4 and 54 within 16.

**Close positions** (the best play wins 5 to 95%): 17% at bag 1, 30% at 2, 39% at 3 and 40% at 4.

**Planned against real time:** within 0.05 s on every move, except for an inference that has
no limit, as today's, which ran up to 2.5 s over on 0.05 s moves. Overruns in whole games
are left to step 9's games at 5 s a side.

**Against the starting commit:** with today's settings, no inference and no census, six games
on a budget of 9,000 generations a move came out the same to the last point.

### 2. Pre-endgame and endgame (about 11.5 hours)

| Setting | What it is |
|---|---|
| Today | No nesting, best-reply opponent, every play |
| Nested | Today plus nesting one level deep over 8, 4, then 2 replies, and first-win early stages. As in the `peg` command, nested choices are scored on the actual racks (`nested_score_actual`), with its default strides |
| `peg` command | Its timed settings: as Nested, but with a worst-case opponent and only plays leaving at most 1 tile |
| Sim | A sim in the same time, with inference on and LAMC at 30% |

"Nested" is there because the `peg` command changes several things at once. If
that bundle lost, we could not tell whether nesting was to blame.

| Bag | Time | Settings | Close positions |
|---|---|---|---|
| 1-2 | 4, 16 and 60 ts | All four | 100 a bag |
| 3-4 | 16 and 60 ts | All four | 40 a bag |
| 3-4 | 240 and 600 ts | Today, Nested | The same 40 a bag |

- **600 ts is where #569 measured 3.3 win% at bag 3** (60 s on 8 to 10 threads). It also saw a
  gain at 240 ts. Long and untimed games give a move more than either. The 600 ts runs take
  about 2.2 hours, on a few threads a position rather than one, because 12 long solves at
  once would not fit in memory.
- **One solve covers every time.** The time limit is only a deadline to the pre-endgame solver
  and does not change what it does before then. So each setting solves a position once, at
  the longest time in its row, and its picks at the shorter times are read off on the way.
  That saves about 1.5 hours. The timing below also stops a few solves early, to check that
  they give the picks read off. A sim is run at each time, because its size depends on it.
- **Time 5 positions a bag first,** both judges included, and set the final counts from
  that. The hours above assume the picks differ in about 60 to 70% of positions.
- **What decides on nesting.** Two tests, named in advance: Nested against Today, averaged
  over 240 and 600 ts at bags 3 and 4 together, and over 16 and 60 ts at bags 1 and 2
  together. Each needs 2.5 standard errors. If one passes, nesting is on at those bags, along
  with first-win early stages, from 120 ts up, or from 8 ts at bags 1 and 2. At a shorter
  time both are on too if they are at least 1 standard error ahead there and at every time
  between.
- **The `peg` command's settings and Sim** replace the other two only around a time at which
  they beat both by 3 standard errors, because the best of several rivals looks better
  than it is. The results at 4, 16 and 60 ts cover 2 to 8, 8 to 30 and 30 to 120 ts. Longer
  than that is between Today and Nested. Shorter stays as today.
- **Each solve also records its best play as it goes,** as it would stand if stopped
  there: at 0.4, 1, 2, 4, 8, 23, 29 and 35 ts, besides the times in the table. A partly
  finished stage counts only where the solver itself would have kept it. Step 8 needs
  these, because a 1 minute clock gives a move only about 4.6 ts, and a 5 minute one about
  23. The extra times decide nothing in this step. Only plays not judged already are
  added. If the timing above shows that the full judges cost too much for them, playouts
  alone judge them, and step 8 then compares all the picks at that position by playouts
  alone.
- **Two judges count, equally.** Each scores only the plays that were picked:

  | Judge | How it works | Which setting it may favor |
  |---|---|---|
  | Solve | The best-reply solver. At bag 1, a complete solve. At bag 2, nested, up to 600 ts. At bags 3-4, nested, up to 2,400 ts | Nested, which shares its assumptions |
  | Playouts | 200 deals of the unseen tiles, the same ones for every play. Both sides choose by a very short sim of what they can see until the bag is empty, then the endgame is solved | Sim, which plans the same way |

- **At bags 2-4, a gain counts** if the average of the two judges passes its bar and neither
  judge alone puts the setting more than 1 standard error behind. At bag 1 the complete
  solve decides alone. Where bags 1 and 2 are taken together, bag 1 counts by its complete
  solve and bag 2 by the average, and the second condition looks at bag 2 only.
- **The worst-case opponent is reported, but cannot veto a setting.** It assumes an opponent
  who always finds the reply that hurts most, which real ones do not. It is a complete
  solve at bags 1 and 2, and a nested solve of up to 300 ts at 3 and 4.
- **Every judge is given the tiles the opponent really kept,** as in the sim tests.
  Otherwise the sim would be marked down for inferring correctly.
- Complete best-reply solves are not possible above bag 1. At bag 2 that opponent took 43
  to 65 times as long as the worst-case one, and one solve ran over 95 minutes.
- Positions that a judge could not settle are reported.
- **What this can show:** at bags 3-4, only gains of about 3 win% or more in
  close positions, as the average of both judges. Nesting gained 3.3 to 4.0 in #569, but by
  a nested judge alone. If playouts see less, the average may fall short.
  If a setting looks better but is not proven, add up to 2 hours of positions. If it
  is still not proven, today's setting stays. The owner decided, at 65 of the 80 positions,
  to add them only if Nested is close to its bar at 80. That was set then as 2 standard
  errors or more.
- Report how often a play was dropped unfinished at the time limit.
- **Endgame (1 hour of the 11.5):** spread only, against win or loss first, at 0.25,
  1, 4 and 16 ts, on the same positions that do not finish in the time. A long
  solve of the position after each pick is the judge, and positions it cannot
  finish are reported. What decides is the value sims rank by, which counts both win% and
  spread, by 2.5 standard errors at each time. The four results cover up to 0.5 ts, 0.5 to
  2, 2 to 8, and 8 up. This also gives step 8 its figures for the empty bag.
  Challenge decisions keep exact spreads.
- **Memory:** a bag-4 solve has run out of memory on the test laptop (15 GB). Use small
  tables and fewer positions at once.

#### What step 2 measured

On the i7-1250U with 12 threads busy, one position a thread, at commit `f8ee7f60`. Win% in
close positions, with standard errors.

**Nesting and first-win early stages, against today's:**

| Bag | Time | Positions | Gain | Standard errors | Changed |
|---|---|---|---|---|---|
| 1-2 | 1 ts | 200 | +0.95 ± 0.47 | 2.0 | 8 |
| 1-2 | 2 ts | 200 | +0.74 ± 0.36 | 2.1 | 9 |
| 1-2 | 4 ts | 200 | +0.72 ± 0.41 | 1.7 | 11 |
| **1-2** | **16 and 60 ts** | **200** | **+0.94 ± 0.30** | **3.1** | **37** |
| 3-4 | 16 ts | 80 | +0.27 ± 0.19 | 1.5 | 5 |
| 3-4 | 60 ts | 80 | +0.15 ± 0.34 | 0.5 | 12 |
| 3-4 | 240 ts | 116 | +1.24 ± 0.54 | 2.3 | 44 |
| 3-4 | 600 ts | 116 | +1.75 ± 0.56 | 3.1 | 50 |
| **3-4** | **240 and 600 ts** | **116** | **+1.49 ± 0.53** | **2.8** | **51** |

- **Bags 1-2** pass, so both are on from 8 ts, and 4 ts is far enough ahead to take in 2 to 8.
  8 of the positions at bag 1 had a complete solve that did not finish. Without
  them the gain is +0.72 ± 0.26, or 2.8 standard errors.
- **Bags 3-4** pass, so both are on from 120 ts. 60 ts is not 1 standard error ahead, so shorter
  moves stay as they were. At 80 positions the gain was +1.26 ± 0.60, or 2.1, so 36 were
  added. Adding positions only after a promising result makes a chance pass a little more
  likely than 2.8 suggests. The 36 alone gave +2.01 ± 1.05.
- **The judges agree at bags 3-4:** +1.67 ± 0.51 by the solve and +1.32 ± 0.58 by playouts. The
  worst-case opponent gave +1.62 ± 0.66. Most of the gain is at bag 3: +2.46 ± 0.97, against
  +0.52 ± 0.37 at bag 4.
- **Per game** this is worth about 0.05 win% at bags 1-2 and 0.15 at 3-4, taking each bag size
  to come up 0.125 times a player a game, as at 5-8.
- **At 600 ts most nested solves were still in a stage** when the time ran out: 44 of 58 at bag 3
  and 48 of 58 at bag 4, against 13 and 12 of today's.

**The other two, against today's:**

| Bag | Time | `peg` command | Sim |
|---|---|---|---|
| 1-2 | 4 ts | +0.29 ± 0.47 | -2.95 ± 0.94 |
| 1-2 | 16 ts | +0.68 ± 0.47 | -3.76 ± 1.01 |
| 1-2 | 60 ts | +0.10 ± 0.44 | -4.33 ± 1.02 |
| 3-4 | 16 ts | -0.40 ± 0.60 | -0.29 ± 0.41 |
| 3-4 | 60 ts | -1.41 ± 0.77 | -1.25 ± 0.39 |

Neither comes near the 3 standard errors it needed, so pre-endgames are always solved, over
every play and against a best-reply opponent.

**Endgames, win or loss first against spread only,** on those of 1,000 positions that did not
finish in the time:

| Time | Positions | Spread | Value, in standard errors |
|---|---|---|---|
| 0.25 ts | 556 | -1.47 ± 0.21 | -7.0 |
| 1 ts | 414 | -2.04 ± 0.30 | -6.6 |
| 4 ts | 279 | -2.50 ± 0.41 | -5.8 |
| 16 ts | 165 | -2.73 ± 0.56 | -4.6 |

It never changed who won and lost points, so endgames keep solving for spread. The judge did not
finish at 4 positions, which changes nothing here.

**Picks read off a longer solve** matched 281 of 288 solves really stopped at 4 or 16 ts. Two
solves stopped at the same time differ about as often, 6 in 288.

**Memory:** 8 and 12 bag-3 positions at once ran out at a cap of 10 GB. One position took 0.7
to 1 GB as a rule and up to 2.5 GB, late in its playouts. One process a position, at most 10 at
once, stayed within 15 GB. #1158 later traced most of the memory to the solver's cache of pruned
word graphs, which had no limit in bytes, and removed it with the same results. It was merged on
2026-12-26 and is in this branch; steps 1-8 ran without it.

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

With 5 to 20 tiles in the bag, steering added to this: its whole limit, 25% of the move,
almost every time. [Step 1](#what-step-1-measured) found why, and measured the times again by
bag. The two share one limit from now on.

So one on-or-off answer for each time would be wrong: in 0.3 s some inferences are
free and others take the whole move. The test compares limits instead.

| Time | Settings | Positions |
|---|---|---|
| 0.3 and 1 ts | Off; on; skip if predicted over 25% of the move; skip if over 50% | 2,000 each |
| 4 ts | Off; skip if over 50% | 1,500 |

- **Steering is not tested.** A row for it at 1 and 4 ts was dropped after step 1: it cannot
  finish on moves that short, so with and without are the same but for the time it wasted.
- **What ships:** inference stays on, skipping one predicted to take over half the
  move. A 25% limit or no inference has to prove itself against that first. Today's
  "on" is not held to the move's time, so it can win by using more. If it does, that is
  reported, and the limit stays.
- Each of these is decided separately at each time. The results on inference cover up to
  0.5 ts, 0.5 to 2, and 2 up.
- Longer moves are not tested. There an inference is a small part of the move, so
  they use the result at 4 ts.
- Bags 5-20 are reported apart from 21 and up.
- Each setting is also applied to the opponent's earlier plays, so what a skip
  loses in carry-over is counted.
- Results are also split by the predicted share of the move.
- Exchanges are about 1 play in 70, too few to judge separately. They are only
  timed.

#### What step 3 measured

On the i7-1250U with 12 threads busy, one position a thread, at commit `90a0a6e7`. Win% a
decision against skipping an inference predicted to take over 50% of the slice, with standard
errors. 3,500 positions in 1.4 hours, at bags 5-86.

| Time | Setting | Gain | Standard errors | Changed |
|---|---|---|---|---|
| 0.3 ts | Off | +0.034 ± 0.027 | 1.3 | 462 of 2,000 |
| 0.3 ts | Skip over 25% | +0.048 ± 0.029 | 1.6 | 454 |
| 0.3 ts | On, no limit | +0.026 ± 0.026 | 1.0 | 401 |
| **1 ts** | **Off** | **+0.048 ± 0.019** | **2.6** | **394 of 2,000** |
| 1 ts | Skip over 25% | +0.013 ± 0.022 | 0.6 | 408 |
| 1 ts | On, no limit | +0.010 ± 0.019 | 0.5 | 418 |
| 4 ts | Off | -0.009 ± 0.015 | -0.6 | 123 of 1,500 |

- **From 0.5 to 2 ts inference is off.** That passed by the rule set beforehand, though only
  just, and as one of five comparisons. With five, chance alone gives a pass about 3% of the
  time. The gain is ahead in each of the four parts of the run, but it is small.
- **Elsewhere nothing beat the 50% limit,** so it stays. It is odd for inference to be on
  below 0.5 ts and off just above, and the data does not show that the two differ: at 0.3
  ts off was ahead too, by 1.3. The times were to be decided separately, so they are.
- **No limit did not win anywhere,** so there is no case for lifting it.
- **By bag,** at 1 ts off gained +0.054 ± 0.019 at bags 21-86 and +0.023 ± 0.060 at 5-20.
- **By predicted share,** no split says more than the whole. Where the prediction is over 50%, off
  and both limits all skip that move, and still differed by up to 1.6 standard errors.
- **How often it ran under the 50% limit:** on 74% of moves at 0.3 ts, 94% at 1 ts and 99% at 4 ts.
  It was started, then stopped at the limit and wasted, on 5%, 2% and under 0.1%.
- `-pcinfer true` still infers at any time, within the limit.

### 4. LAMC (about 2.5 hours)

Before the census, LAMC at a 30% share gained this much:

| Bag | 1 ts | 4 ts | 16 ts | 60 ts |
|---|---|---|---|---|
| 5-8 | +0.12 ± 0.07 | **+0.62 ± 0.13** | **+0.46 ± 0.11** | **+0.58 ± 0.23** |
| 9-12 | +0.05 ± 0.05 | +0.05 ± 0.06 | +0.07 ± 0.04 | +0.08 ± 0.07 |
| 13-20 | -0.01 ± 0.02 | +0.06 ± 0.03 | +0.04 ± 0.02 | -0.01 ± 0.03 |

- **Test:** with and without LAMC at bags 5-8, on 300 positions at 1, 4 and 16 ts and 400 at
  60 ts, which include the same 300.
- **Both sides use the same size,** so that only LAMC differs. Its 30% share takes time from
  the sim, which at 60 ts would drop from 100 x 5 to 60 x 4. The table above has that flaw.

  | Time | Size on both sides |
  |---|---|
  | 1 and 4 ts | 15 x 2 |
  | 16 ts | 30 x 4 |
  | 60 ts | 60 x 4 |

- **What decides:** the average gain over 4, 16 and 60 ts, by 2.5 standard errors. LAMC is
  then on from 2 ts up, except around a time at which it is more than 1 standard error
  behind. The 1 ts result covers 0.5 to 2 ts and needs 2.5 standard errors of its own. One
  time alone could not prove a gain of the size seen before: at 60 ts it takes about 0.6.
- **At 60 ts a third setting runs too:** no LAMC, at today's 100 x 5. LAMC may not be behind
  it. If it is, LAMC stays off from 30 ts up.
- **LAMC stays off from bag 9 up.** Its gains there were 0.05 to 0.08 at bags 9-12 and less
  above, too small to prove in the time available.
- Above 60 ts nothing is tested here. Step 6 runs its ordinary sim at 240 ts with LAMC on if
  it is on at 60.

#### What step 4 measured

On the i7-1250U with 12 threads busy, one position a thread, at commit `622dac56`. Win% a
decision against the same sim without LAMC, with standard errors. 400 positions in 2.2 hours.

| Time | Setting | Gain | Standard errors | Changed |
|---|---|---|---|---|
| **4, 16 and 60 ts together** | **LAMC** | **+0.257 ± 0.083** | **3.1** | **98 of 400** |
| 1 ts | LAMC | +0.348 ± 0.215 | 1.6 | 97 of 300 |
| 4 ts | LAMC | +0.491 ± 0.172 | 2.9 | 60 of 300 |
| 16 ts | LAMC | +0.350 ± 0.152 | 2.3 | 51 of 300 |
| 60 ts | LAMC | +0.106 ± 0.060 | 1.8 | 42 of 400 |
| 60 ts | 100 x 5 without LAMC | +0.062 ± 0.034 | 1.8 | 34 of 400 |

- **LAMC is on at bags 5-8 from 2 ts,** counting the time left after inferring. It was ahead
  at each time, so no time is left out.
- **At 60 ts it is not behind 100 x 5 without LAMC:** +0.044 ± 0.060 against it.
- **Below 2 ts it stays off.** The gain at 1 ts was as large as at 16, but at 1.6 standard
  errors it is short of the 2.5 it needed.
- **The gain at 60 ts is well under the 0.58 ± 0.23 from before the census.** That is not a
  contradiction, as the old figure is only 2 standard errors from the new one.
- **Above 60 ts it is on without a test.** From about 86 ts it then runs with 100 x 5, a pairing
  that nothing here measured.
- `-pclamc true` still uses LAMC at any time and bag, and `-pcrlamc true` still brings it.

### 5. Sim size (about 2.5 hours)

This comes after LAMC because the best size may differ with it on: more plays
help an ordinary sim by widening the choice, which LAMC already does. Each row
runs with LAMC wherever step 4 turned it on.

Old results leave open whether plays or plies matter, and where:

- In #1136's fresh checks 15 x 4 did as well as 30 x 4 and 60 x 4, so the gain there came from
  the plies.
- At 4 s, 30 x 4 against 15 x 2 was +0.48 ± 0.22 at bag 5-12 and -0.01 ± 0.03 at 31-60.

| Bag | Time | Sizes | Positions |
|---|---|---|---|
| 5-12 | 4 and 16 ts | 15 x 2, 15 x 4, 15 x 6, 30 x 4 | 500 at each time |
| 13-30 | 4 and 16 ts | The same four | 500 at each time |

- **Plies:** 15 x 2, 15 x 4 and 15 x 6 differ in nothing else.
- **Plays:** 15 x 4 and 30 x 4 differ in nothing else.
- **Bags 13-30 are included** because the census speeds sims up most there, so deeper ones may
  now pay.
- **A size replaces today's only if it beats it:** 15 x 2 at 4 ts, 30 x 4 at 16 ts. The best
  of three rivals looks better than it is, so it needs 3 standard errors here, not 2.5.
- **What this can show:** gains of about 0.3 win% a decision at bags 5-12, and 0.1 at 13-30.
- The result at 4 ts is used from 2 to 10 ts, and the one at 16 ts from 10 to 30, going by
  the time left for the sim itself.

Everywhere else today's sizes stay: 15 x 2 below 10 ts, 30 x 4 from 10, 60 x 4 from
30 and 100 x 5 from 60.

If the size changes where LAMC is on, LAMC is checked once more at that size, which adds up
to half an hour. LAMC stays on with the new size unless it is more than 1 standard error
behind. If it is, LAMC is off around that time and the new size stays.

#### What step 5 measured

On the i7-1250U with 12 threads busy, one position a thread, at commit `115f08af`. Win% a
decision against today's size, with standard errors. 1,000 positions in 2 hours, with LAMC on
at bags 5-8. A size needed 3 standard errors to replace today's.

| Bag | Time | Today's | Rival | Gain | Standard errors | Changed |
|---|---|---|---|---|---|---|
| 5-12 | 4 ts | 15 x 2 | 15 x 4 | +0.115 ± 0.069 | 1.7 | 144 of 500 |
| 5-12 | 4 ts | 15 x 2 | 15 x 6 | +0.096 ± 0.062 | 1.5 | 129 |
| 5-12 | 4 ts | 15 x 2 | 30 x 4 | +0.199 ± 0.069 | 2.9 | 160 |
| **13-30** | **4 ts** | **15 x 2** | **15 x 4** | **+0.142 ± 0.037** | **3.8** | **100** |
| 13-30 | 4 ts | 15 x 2 | 15 x 6 | +0.052 ± 0.048 | 1.1 | 152 |
| 13-30 | 4 ts | 15 x 2 | 30 x 4 | +0.125 ± 0.052 | 2.4 | 139 |
| 5-12 | 16 ts | 30 x 4 | 15 x 2 | -0.198 ± 0.065 | -3.1 | 136 |
| 5-12 | 16 ts | 30 x 4 | 15 x 4 | -0.085 ± 0.044 | -1.9 | 61 |
| 5-12 | 16 ts | 30 x 4 | 15 x 6 | -0.153 ± 0.049 | -3.1 | 69 |
| 13-30 | 16 ts | 30 x 4 | 15 x 2 | -0.213 ± 0.044 | -4.8 | 97 |
| 13-30 | 16 ts | 30 x 4 | 15 x 4 | -0.051 ± 0.032 | -1.6 | 51 |
| 13-30 | 16 ts | 30 x 4 | 15 x 6 | -0.069 ± 0.031 | -2.2 | 86 |

- **At bags 13-30, 15 x 4 is used from 2 to 10 ts,** counting the time left for the sim itself.
- **At bags 5-12, 15 x 2 stays at 4 ts, by a hair.** 30 x 4 was ahead by 2.9 standard errors,
  under the 3 set beforehand, and no more positions were added after seeing that. Four
  plies probably do help there too: it is the first thing to test again.
- **30 x 4 stays at 16 ts.** Nothing beat it, and it beat 15 x 2 clearly at both bags.
- **Six plies did not beat four anywhere,** though the census makes deep sims cheaper.
- **The branches of a challenge decision keep 15 x 2,** since their bags differ and a size that
  depends on the bag would make their values incomparable.
- **LAMC was not checked again,** as no size changed where it is on.

### 6. RLAMC (about 4 hours)

| Bag | Time | Settings | Positions |
|---|---|---|---|
| 5 | 240 ts | The best sim from steps 4 and 5; RLAMC with LAMC inside it, 15 x 4 | 300 |
| 5 | 60 ts | The same two, only if RLAMC wins at 240 ts | 300 |

- Inference is on for both, since that is how PlayChooser would run them. RLAMC's
  inner searches ignore the inferred rack, so its gain may be smaller than before.
- `auto` uses RLAMC at bag 5 from the shortest time at which it wins, and at no other bag on a
  clock.
- **What these runs can show:** gains of about 0.6 win% a decision or more. Missing a
  smaller one costs under 0.1 win% a game, since a player has 5 tiles in the bag
  about once in 8 games.
- The 60 ts run adds about 1 hour if it is needed.
- **Late sims in MAGPIEdx's untimed games are not tested,** so they keep RLAMC, as today: at 11
  tiles in the bag or fewer, with 180 s. A test of 50 positions at 2,000 ts would take 5.5
  hours and show only differences of about 0.9 win% or more, so it was unlikely to change
  this. Step 2's 600 ts runs use that time instead.
- **What is known about them** is in `RLAMC.md`. RLAMC gained 0.75 ± 0.34 at bags 4-7, and
  0.21 ± 0.17 at 8-11, which is not proof. It had 507 and 1,188 s a choice there, and the
  ordinary sim 14 and 20 s. The two were never compared at an equal time that long.

#### What step 6 measured

300 positions with 5 tiles in the bag, 240 ts a move, inference on for both. Each move ran on
one thread.

| | LAMC sim | RLAMC |
|---|---|---|
| Size | 100 x 5 | 15 x 4 |
| Rollouts a move (median) | 624,526 | 6,526 |
| **Gain over the LAMC sim** | | **-1.087 ± 0.177 win% a move, -6.1 standard errors** |
| Picks that differed: better, worse | | 26, 112 of 138 |

- **`auto` leaves RLAMC off on every clock,** by the rule set beforehand. The 60 ts test was only
  to run if RLAMC won here, so it was skipped. No default changed.
- **The size of the loss is not to be trusted.** The judge is an ordinary sim, so it scores
  plays the way the LAMC sim picks them. Where RLAMC sees something ordinary rollouts miss,
  this judge counts that against it.
- **The judge is not the whole story.** #1148 used the same kind and found RLAMC 0.71 ± 0.21
  ahead. There the ordinary sim had no LAMC and nobody inferred.
- **Few rollouts may be part of it.** The loss was 1.82 ± 0.46 in the quarter of positions with
  the fewest RLAMC rollouts and 0.29 ± 0.13 in the quarter with the most. Those positions also
  differ in other ways, so this is only a hint.
- **No fault was found in the runs:** both sides inferred at all 300 positions, kept to their
  time and finished.
- **This casts some doubt on RLAMC in MAGPIEdx's untimed late sims,** which also infer. They get
  more time and were not tested, so they stay as they are. A fair test needs a judge that
  does not share the ordinary sim's rollouts, such as games played on from each pick.

### 7. Opening book (no runs)

- **The book is taken to be right.** The owner decided on 2026-12-25 not to compare its plays
  with the sim's.
- PlayChooser uses it on the first turn of the game whenever a matching book is loaded and
  has the rack, whatever the time, and saves that move's share of the clock. Only CSW24 has a
  book.
- A turn after a pass or an exchange does not count: the book was not made for it.

### 8. Clock: stopping early, running on and saving time (about 4 hours)

These three are tested together, because each depends on the others. Time saved by stopping
early is worth only what later moves gain from it.

- **Recorded sims (2.5 hours).** The same setting plays the same 750 positions, 300 of them
  at bags 5-12, with slices of 1, 4, 16 and 60 ts. The first three run on to 3 times their
  slice. Each sim records its best play and how close the others are as it goes, and one
  judge scores every play that was ever best. This gives strength against time, and what
  any rule for stopping or running on would have picked. Step 2 does the same for the
  solvers by using the same positions at every time.
- **Whole clock rules (half an hour).** Play each combination below through recorded games,
  using only what is known at each turn, with clocks of 5 s, 25 s, 1, 5 and 25 minutes a
  side on 1 and 8 threads, and one with an increment. The positions above and step 2's are
  split in two: one half gives the figures that choose the rule, and the other half the
  figures that score it, with its standard error.

  | Part | Choices |
  |---|---|
  | Stopping | Never; when the rest are shown to be worse; also when they can't be better by more than 0.1, or 0.25; [#637's rule](#637s-stopping-rule) |
  | Decided games | As the others; or a margin of 0.25; or half a slice; or both |
  | Running on | Never; up to 2 slices; up to 3 |
  | Split | Even; 1.25 or 1.5 times as much for sims at bags 5-12; the same for the pre-endgame; or 5% of the clock kept for one hard endgame, with three quarters of what is left at the first endgame move going to that move |

- **The score** is the win% lost over the whole game. Win% can't see what is lost in decided
  games, so points and the value sims rank by are reported too, and a rule may not lose more
  than 1 point a game on average in decided games.
- **Three rules come out of this:** the best one, called the clock rule below; the even
  split as today; and the even split with the stopping choice that scores best with it, other
  than never. If the live check below rules out a stopping choice at some bags, it is turned
  off there. The rules are then scored again on the scoring half, and those are the rules
  and scores step 9 uses.
- **One rule for every clock.** It is chosen by its average over the 1 and 5 minute clocks on
  one thread, which are also step 9's. The others show whether it does harm elsewhere:
  if it is more than 1 standard error behind the even split on one of them, that clock keeps
  the even split. So do shorter ones, if it was shorter than the two that chose the rule, or
  longer ones, if it was longer, going by thread-seconds.
  Harm on the clock with an increment counts only for clocks with one.
- **Live check of stopping (1 hour).** Run sims on fresh positions, a third each at 1, 4 and
  16 ts, until the stopping choice has stopped 300 at bags 5-12 and 300 at 13-86. Each
  sim notes its pick where stopping would end it, then runs its slice out, so one sim gives
  both picks. If the clock rule and the even split use different stopping choices, the same
  sims check both, and each needs its own stops. If the hour gives fewer than 300, those there
  are must do: the limit below gets stricter by itself. Changed picks are judged by 20,000
  rollouts a play. Also check that the census still runs as often.
- **How stopping passes:** the loss per stopped move must be shown to be under 0.02 win%:
  the upper end of its one-sided 95% range, not the average. There are about 9 stops a
  game, so that is at most about 0.2 win% a game before counting what the freed time gains.
- **If fewer than 10 picks change,** the average is too rough for that. The limit is then the
  most often that picks could change, at 95% confidence, times the average cost of a
  changed pick at those bags in all the recorded sims, with changes for the better counted
  as no cost. With no change in 300 stops, that passes if a change costs under 2 win%. With 3,
  under 0.8.
- **The live check uses its whole hour,** not just 300 stops. This was settled on 2026-12-26 before
  any live result was seen. In the recorded sims a changed pick costs 5.69 win% at bags 5-12 and
  2.02 at 13-86, counting every look at which a pick differed from that at the slice's end. At
  that cost, 300 stops at bags 5-12 could not pass even with no change: it takes 850, or 1,350
  with one change. So 2,880 positions are run at bags 5-12 and 1,710 at 13-86, a third at each time.
- **The live check was run again with the real rule,** settled on 2026-12-26 before its results.
  The first run asked sims that sample every play when the rule would have ended them. A sim
  under the rule stops sampling plays that are out, so it settles sooner and stops more often.
  In the second run each sim samples by the rule, notes its first stop and runs on. It has the
  same limit and 1,710 fresh positions at bags 13-86. Bags 5-12 had failed already.
- **That run just missed, and one more batch was added.** 7 of 1,094 stops changed the pick. The
  loss measured was 0.0004 ± 0.0006 a stop, but with fewer than 10 changes the limit below
  applies, and it gave 0.0242. So another 1,710 positions are run, which should bring 10
  changes. The rules below then judge all 3,420 together, and nothing more is added
  whatever they show.
- **Bags 5-12 are stricter,** because mistakes cost more there. A sim needs 99.9% confidence
  to stop, not 99%, and the stops there must pass on their own. If they do not, sims never
  stop early at those bags.
- **Limits of what was recorded:** sims are not recorded past 60 ts, so from slices of
  20 ts, the longest a sim runs on is to 60 ts, or not at all from 60 ts up.
- **Long clocks (1 hour, only if the clock rule passes step 9).** Without it, long clocks
  keep the even split anyway, so this test would decide nothing. MAGPIEdx's clocks start
  at 25 minutes a side, on every core but one. That is about 16,500 ts here, or over 1,000
  ts a move. Whether saving helps there depends on whether hard pre-endgames gain from
  still more time. So: 16 of step 2's close positions at bags 3-4, comparing the solver's
  pick after 600 ts, which step 2 has, with its pick after 2,400. If at most 2 picks
  change, long clocks keep the even split. If more do, playouts judge those picks, and
  long clocks get the clock rule only if the later picks are at least 1 standard error
  ahead.
- **What to expect:** saving for bags 1-5 looks promising. Saving much for the
  empty bag does not: in seven 60 s games on 10 threads, 10 of 11 such moves took
  under 0.45 s. One thread on a short clock may differ.
- **Unused time is reported for every rule,** because it shows whether saved time was used.
  Two earlier rules left more unused than the even split: #637's, and that of Crab, another
  engine, which also scored worse.

#### What step 8 measured

**The whole rules, by the replay.** Each figure is on the half of the positions that did not
choose the rules, averaged over the 1 and 5 minute clocks on one thread. The recordings are 500
games and 750 sims, with step 2's solves.

| Against today's even split | Win% a game | Standard errors | Points |
|---|---|---|---|
| **Even split, stopping at 0.25 from bag 13 up** | **+0.245 ± 0.066** | **3.7** | +0.24 ± 0.08 |
| The same, stopping at every bag | +0.260 ± 0.069 | 3.8 | +0.25 ± 0.09 |
| Best clock rule: also up to 3 slices, 1.5 times as much for late sims, half a slice in decided games | +0.205 ± 0.182 | 1.1 | +0.28 ± 0.29 |
| That rule against stopping alone | -0.040 ± 0.148 | -0.3 | +0.04 ± 0.26 |

- **The even split stays.** Running on and saving time gained nothing over stopping alone. To
  ship, the clock rule needed 2 standard errors with step 9's first test added. That test would
  have had to show about +1.3 win% a game, a chance of about 1%, so it was not run.
- **At 5 s a side the clock rule was 4.3 ± 1.0 win% a game behind,** because running on left
  later moves almost no time.
- **Stopping did no harm on any of the 11 clocks:** from +0.05 win% a game at 5 s a
  side to +0.41 at 1 minute with 3 s a move.
- **The time saved is only partly used.** At 5 minutes a side 84 s are left over, against 41 s.
- **Late sims could never have run on.** A sim may only take time from later sims, and from 12
  tiles in the bag there are none.
- **What lost was removed:** the settings for decided games, the pre-endgame's share, the
  endgame's share, and a cutoff of its own for late sims. `-pcsave` and `-pcoverrun` keep the
  best values found and stay off.

**The live check of stopping, at 0.25:**

| Bag | Rule | Stops | Picks changed | Loss a stop, win% | At most | Limit |
|---|---|---|---|---|---|---|
| 5-12 | Asked of sims that sample every play | 1,274 of 2,880 | 4 | 0.0002 ± 0.0002 | 0.0408 | 0.02, missed |
| 13-86 | The same | 921 of 1,710 | 3 | 0.0005 ± 0.0003 | 0.0170 | 0.02, met |
| **13-86** | **The real one** | **2,148 of 3,420** | **20** | **0.0007 ± 0.0005** | **0.0015** | **0.02, met** |

- **Sims never stop early at bags 5-12,** by the rule set beforehand. The loss measured was tiny,
  but too few picks changed to trust it. Leaving it off costs about 0.015 win% a game.
- **The last row is what counts at bags 13-86.** Its first half alone, 1,094 stops with 7 changes,
  gave 0.0242 and missed. One more batch of the same size was added, as noted above.
- **Stops at 1, 4 and 16 ts:** 36%, 72% and 81% of sims.
- **The census runs as often as before:** in 88 of 112 sims on a 1 minute clock, against 85.

### 9. Final check (about 9 hours)

This is the only test of everything together, so it is not cut to save time.

This runs on clocks, not fixed times. With a fixed time PlayChooser neither splits
a clock, stops early nor runs on, so that test would miss step 8's changes.

- **Clocks:** 1 and 5 minutes a side, one thread.
- **First, each version's clock.** Each one plays through the same recorded games,
  spending its own clock, which shows how much it has left at each stage.
- **Then fresh positions.** Each version starts with the clock it would have there,
  sets its own seconds and decides everything itself. Differing picks are judged.
- **Sampled by stage:** bag 0, 1-4, 5-8 and 9-86, with extra positions at 1-8
  where the changes are. The total adds each stage's gain times how often it
  comes up. Bags 0-4 use step 2's judges, with solves of up to 600 ts.

| Test | Hours | Question |
|---|---|---|
| 1. The clock rule against today's even split with no early stops, all else the same, only where the time spent differs. **Dropped after step 8** | 3 | Do stopping, running on and saving time help together? |
| 2. Finished version against today's | 4 | Is the whole PR stronger? |
| Game pairs at 5 s a side, several games at once | 1 | Unused time, large mistakes, and overruns. On another machine, step 4's version overran more often than main in 120 such games (50 times against 35), by about half a second each. The finished version must not overrun more often than today's; if it does, find out why and fix it before the PR is ready |
| Budget-only mode against a time limit, with budgets equal to 4 and 60 ts | 1 | Does it make the same choices, and do its picks score about the same? |

The first test was to settle which clock rule ships. [Step 8](#what-step-8-measured) left it
about a 1% chance of passing, so it was dropped. The finished version has the even split with
early stops.

**Size of the second test,** set before it ran: 24 games for the clocks, then 1,200 positions at
bags 9-86, 200 at 5-8, 100 close ones at 1-4 and 200 at 0. Each is played by both versions on
both clocks.

**What ships without a proven gain:**

Everything else follows the 2.5 standard error rule. These do not, and the rules for
them are set now:

- **Inference limit:** skip an inference predicted to take over half the move. The
  rest of the move would be too short for a good sim.
- **Clock rule** (stopping, running on and the split together): on, if it is at least 2
  standard errors ahead when this test and the scoring half of step 8's replay are combined,
  each weighted by its precision. It is one verdict, from the 1 and 5 minute
  clocks together. That can show a gain of about 1 win% a game. The real gain is probably
  smaller, so the even split may well stay.
- **Early stopping** needs a loss per stopped move under 0.02 win% in step 8, at bags 5-12 and
  at 13-86 separately. If the clock rule fails, stopping is used with the even split, but
  only if that pair is at least level with today's in the scoring half of the replay.
- **Nesting at shorter times** than its main tests: on where it is 1 standard error ahead.
- **LAMC above 60 ts:** on if it is on at 60 ts. Not tested.
- **Opening book:** on at every time, as [step 7](#7-opening-book-no-runs) says. It also
  saves time.
- **RLAMC in late sims of untimed games:** on, as in MAGPIEdx today. Not tested at that
  time.
- **Clocks step 9 does not test** follow its verdict, except where step 8's replay showed
  harm. Clocks over 5 minutes on one thread, or the same in thread-seconds, also need step
  8's long-clock test to have shown a use for more time.

**If the finished version is not ahead of today's,** that is reported here and
explained before this PR is marked ready.

#### What step 9 measured

**The finished version is ahead of today's by 0.410 ± 0.131 win% a side and game,** 3.1 standard
errors, over both clocks together. That is with an equal opponent, on one thread.

| Bag | Turns a game | Positions | 1 minute, win% a turn | 5 minutes, win% a turn |
|---|---|---|---|---|
| 0 | 0.94 | 200 | 0, no pick changed | 0, no pick changed |
| 1-4 | 0.67, of them 27% close | 100 close | +0.52 ± 0.26 | +0.54 ± 0.55 |
| 5-8 | 0.50 | 200 | +0.24 ± 0.15 | +0.42 ± 0.12 |
| 9-86 | 9.21 | 1,200 | +0.012 ± 0.015 | +0.020 ± 0.014 |
| **A side and game** | | | **+0.325 ± 0.167** | **+0.496 ± 0.175** |

- **"No pick changed" at bag 0 counts win%.** Three of 200 picks differed by a point or two.
- **Points a side and game:** +0.16 ± 0.30, no clear difference.
- **Large mistakes:** the finished version's pick was over 5 win% worse than today's 6 times, and
  over 5 win% better 37 times.
- **Clock:** in 24 games at each clock, neither version ran over. The finished one had more left:
  15.5 s against 7.3 at 1 minute, and 101 s against 41 at 5 minutes.

**Game pairs at 5 s a side,** NWL23, 10 games at once:

| Version | Sides | Overran | Overtime in all |
|---|---|---|---|
| **Finished** | 800 | **0** | 0 |
| Today's settings in this branch | 260 | 0 | 0 |
| main at f5b3fa955, its own build | 280 | 58 | 511 s |

- **Head to head** the finished version won 139 of 260 games against today's settings, with 1
  tie. That is too few to say more than that it is not worse by much.
- **It used 4.4 of its 5 s.** main used more than 6 because it ran over.
- **The overruns reported from another machine did not show here.** Step 4's version, the one that
  ran over there, did not in 120 games with 10 at once, nor in 120 with 20 at once on 12
  threads. The finished one did not either in 240 sides with 12 at once, 240 with 20 at once, or
  180 with CSW24. So nothing was changed for it, and that machine would have to say whether it
  still happens there.

**A budget of generations against a time limit:** the same positions at bags 5-86, played with a
time limit, with the same limit again, and with the generations that PlayChooser counts for it.

| Budget | Positions | Same pick as the time limit | The time limit again | Win% against the time limit |
|---|---|---|---|---|
| 4 ts | 269 | 91% | 87% | +0.02 ± 0.05 |
| 60 ts | 48 | 98% | 98% | -0.19 ± 0.19, from one pick |

- **They choose alike.** The budget agreed with the time limit as often as a second run of it did.
  The one pick that differed at 60 ts differed in that second run too.
- **They don't take the same time.** The budget's moves took 1.19 times as long as the time limit's
  at 4 ts and 1.04 times at 60, at the median. Single moves took from half to 7 times as long, so a
  budget is no substitute for a clock.
- The runs were planned at 600 and 108 positions and stopped at 269 and 48, once that was clear.
- **Pre-endgames:** the conversion is only used to decide on nesting. The solves logged in this
  step made 100,000 to 180,000 generations a second at bags 1-2, and step 2's long ones 64,000 to
  112,000 at bags 3-4, against the 120,000 it assumes. Short solves at bags 3-4 make far fewer, so
  a small budget takes longer there than its thread-seconds say.

### 10. MAGPIEdx (about 1 hour)

Done on `gui-plan` in the companion PR, after step 9:

- Bring main in, and close the gaps listed in "Making it all work in MAGPIEdx".
- **#1158 comes in with main.** Without it, nesting fills a cache that can outgrow the browser's
  1 GB.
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

#### What step 10 checked

The branch is `play-chooser-magpiedx`. All of this ran on one machine, through the desktop app's
interface to the engine. The app itself was not opened, and nothing ran in a browser.

**Whole games,** MAGPIE against itself in real time, CSW24, 5 threads a game, one game each:

| Minutes a side | Increment | Least left at any time | Left at the end |
|---|---|---|---|
| 3 | none | 50.6 s | 64.7 s and 50.6 s |
| 3 | 3 s | 49.6 s | 82.7 s and 55.5 s |
| 25 | none | 715 s | 973 s and 715 s |
| 25 | 10 s | 761 s | 781 s and 995 s |

- **The reported decisions match the clock and the bag:** the opening book first, early stopping
  only from 13 tiles up, LAMC at bags 5-8, nesting in the pre-endgames, and no search more than
  0.3 s past its budget.
- **The time goes to the late moves.** At 25 minutes most sims with 13 or more tiles in the bag
  stopped within 15 s, and those with 5-12 took 6 to 9 minutes. About half the clock was unused at
  the end. Step 8 measured this rule against an even split at 1 and 5 minutes, not at 25.
- **Same choices:** at three positions, by a fixed time and on a clock, `choose` and autoplay's
  PlayChooser give the same time and pick the same search, size and methods.
- **Every control reaches the engine:** the contract tests check the report with RLAMC, inference,
  the belief network and the opening book on and off, each stage's own time limit, and the
  increment.

### Total

About 40 hours of computer time, or up to 44.5 if steps 2, 5 and 6 need their extra runs and
the clock rule passes, which adds step 8's long-clock test.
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
- **#716** is open and adds `-pcplies` and `-pccands`, which overlap with `-pcplies` and
  `-pcplays` here. What happens to it is the owner's choice and is not decided. Leave it as
  it is, and ask before merging this PR.
- **[#1151](https://github.com/jvc56/MAGPIE/pull/1151)** is merged, and this branch has it.
  Step 8's early stopping is built on its rules for which plays a sim can rule out.

## Not in this PR

| Idea | Why not now |
|---|---|
| Thinking on the opponent's time | Needs a PlayChooser that lives through the game. MAGPIEdx makes a new one each move |
| Measuring the belief network's strength | It exists only on the GUI branch, and the tests here have no human opponents. It guesses people better (+0.38 to +0.62 bits) and MAGPIE worse |
| Weighting the pre-endgame solver by MAGPIE's own inference | On main the solver treats all unseen tiles as equally likely and has no input for this. The GUI branch has one, used only with the belief network. It could help at bags 1-4, but its strength would need its own test |
| MAGPIEdx's time limit for challenge decisions | It is a fixed 5 s, only spent on phonies |

## Guide for whoever builds this

This section holds what the rest of the plan takes for granted. `AGENTS.md` has the
project's rules for building, style and CI.

### Settled, not to be reopened

- **Everything stays in this one PR,** apart from the companion for `gui-plan`.
- **The full set of tests is wanted,** at about 40 hours. Shorter versions were offered and
  turned down.
- **A review's items 1 to 7** ([comment](https://github.com/jvc56/MAGPIE/pull/1152#issuecomment-8046269606))
  are built into steps 2, 4, 5 and 8. Its item 8, splitting the PR, was declined.
- **The bars and rules in each step** were set before any result. Change one only before that
  step's results are seen, and say so here.

### First moves

1. Check out `play-chooser-decisions`, in a worktree of its own. If git says another worktree
   has it, use that one or remove it first. Merge main if it has moved.
   If that changes sims, solvers or inference, note the new commit under "Starting point".
2. Fetch the data (see "Data" below).
3. Close #1148 with a reply saying where each of its points went (see "Pull requests"). Keep
   its branch, because step 1 takes code from it.
4. Do step 1 in the order below, a commit or more for each line, with tests.
5. Work through the steps in order. Each one's settings feed the next.

### Order inside step 1

Each line works on its own and changes no choice PlayChooser makes unless it says so. Each
adds PlayChooser's own settings for what it builds, with their tests.

1. One function that fills in a `PlayChooserStrategy`, used by autoplay.
2. PlayChooser's own settings for what it can already do. Ordinary ones stop counting.
   **Changes choices** for commands that set those.
3. The fixes for the bag, phony tiles and the inference limit. **The inference limit changes
   choices.** The other two can't show in autoplay, which always deals the real rack and has
   no challenged phonies, so only their unit tests see them.
4. The opening book, moved inside, with `-pcbook` off until step 7. **Changes choices** for
   `-pc1` with `-book true`, which now needs `-pcbook true`.
5. From #1148: sizes that follow the generations left, and LAMC's share taken off only where
   LAMC searches. **Changes choices** with `-movebudget` or LAMC.
6. The shared time limit, and the RLAMC sim from #1148. **Changes choices** with LAMC or RLAMC
   on.
7. The options step 2 compares: nesting, first-win early stages, the opponent model, the limit
   on tiles left, and win or loss first in the endgame. All off.
8. Budget-only mode, and the increment as an input. **Changes choices** for `-pc1 0` with
   `-movebudget`, which loses its 5 s limit.
9. The report of what PlayChooser did.
10. Soft and hard limits, the margin for every play, resuming a pre-endgame, and the clock
    rules of step 8. All off.
11. The test tools, then the measurements.

### Where the code is

| What | Where |
|---|---|
| Choosing a move, from start to end | `play_chooser_choose_move_for_game` in `src/impl/play_chooser.c` |
| Even split | `play_chooser_get_seconds_for_move`, `play_chooser_estimated_plays_remaining` |
| Solver by bag | `play_chooser_get_eval_for_phase` |
| Sim, inference and steering | `play_chooser_run_sim`, `play_chooser_infer_previous_move`, `PLAY_CHOOSER_STEER_BUDGET_FRACTION` |
| Sim sizes | `PLAY_CHOOSER_SIM_LEVELS`, `play_chooser_get_sim_size` |
| Pre-endgame and endgame calls | `play_chooser_run_peg`, `play_chooser_run_endgame` |
| Challenge decisions, which keep today's searches | `play_chooser_decide_challenge`, `play_chooser_evaluate_position` |
| Every PlayChooser input | `PlayChooserStrategy` in `src/impl/play_chooser.h` |
| Filling it in for autoplay | the `play_chooser_strategies` loop in `src/impl/config.c`; threads from `num_worker_threads_per_sim` there; the clock, overtime and seed in `game_runner_create_play_choosers` in `src/impl/autoplay.c` |
| A setting with a form for each player | follow `-poolshift`, `-poolshift1` and `-poolshift2` in `src/impl/config.c`, and add the help and the save to `settings.txt` |
| When a sim stops | `bai_update_threshold`, `bai_find_arm_is_contender`, `bai_arm_is_close_to_astar` (the margin for similar plays) and `bai_paired_z_with_head_start` in `src/impl/bai.h`; `BAIPruneOptions` in `src/def/bai_defs.h` |
| Expected rollouts, for the census | `simmer_expected_rollouts` in `src/impl/random_variable.c` |
| Pre-endgame options | `PegArgs` in `src/impl/peg.h`. The `peg` command's own values, which "Nested" copies, are in the last `peg_args_fill` call before `config_peg` in `src/impl/config.c`, with `PEG_NESTED_DEFAULT_CAND_CAPS` |
| Real bag count | `peg_compute_bag_size` in `src/impl/peg.h` |
| Opening book in autoplay | `game_runner->books` in `src/impl/autoplay.c`; `opening_book_matches_game` and `opening_book_lookup` in `src/ent/opening_book.h` |
| Counters a test can read | `play_chooser_benchmark_get`. They count for the whole process, so they can't say what one arm did. The report from step 1 can |
| Unit tests | `playchooser` and `playchooserfixed`, in `test/play_chooser_test.c` |

### What to take from other branches

| From | Take | Leave |
|---|---|---|
| `835c95662` on `gui-plan` (#1112) | Only the use of `peg_compute_bag_size` in `play_chooser_get_eval_for_phase` and in `play_chooser_run_peg`, and the test `test_peg_by_real_bag`. With the first alone, PlayChooser would pick the solver, be refused by it, and play a static move | The rest of that large commit |
| `f19352120` on `play-chooser-rlamc` (#1148) | All of it: sizes by generations left, LAMC's share, and the test with 40 threads and with 15,000 generations | |
| `63da2d0ba` on the same branch | The RLAMC sim: 15 x 4, 15 rollouts a play, and LAMC's and RLAMC's defaults (`play_chooser_set_own_rlamc_args`) | Turning it on by itself at 60 ts, which step 6 decides, and `sim_search_fixed`, which `-pcrlamc` replaces |
| `timemanager-spend-down` (#637) | The stopping rule below, as an idea | The code |

`f19352120` merges cleanly with this branch as of 2026-12-24. `63da2d0ba` conflicts only in
`test/play_chooser_test.c`.

#### #637's stopping rule

A sim stops at the first check at which all three hold: it has made at least 100,000 move
generations, its best play was the same at the last two checks, and no other play is within
the two-sided 99% range of the best. Checks came every 256 rollouts. It is described under
"Rule of Zero" in `notes/TIME_MANAGER.md` on its branch.

### Test tools to build

`pcoracle` (`test/play_chooser_oracle_test.c`, on demand) is the base. Today its arms set
only plays, plies and minimum rollouts, all on one thread, with bags of 5 to 86, static play
before each position and no inference. It needs:

- **Arms that set any field of `PlayChooserStrategy`,** and one where PlayChooser decides
  everything.
- **Fields that only tests set,** for what has no setting of its own: the share of the move an
  inference may take, an inference not held to the move's time, the split, how far a sim
  may run on, the decided-game rule, #637's rule, and the sizes of the endgame and
  pre-endgame tables. The endgame's table is fixed at 20% of memory for each PlayChooser
  now, and the pre-endgame solver makes its own.
- **A `today` preset** of those fields, which chooses as 68652cbb9 does: its table of sizes,
  no limit on inference, and its shares for steering and LAMC. Check it against a build of
  that commit before step 2. Steps 2 to 9 all compare with it.
- **The settings a real player has.** Fill arms in with step 1's shared function, so that they
  have the census, and create the config with `.auto_pool_shift = true`, as the command line
  does. `pcoracle` has neither today.
- **Bags 0 to 86,** with the pre-endgame and endgame solvers, and several threads an arm.
- **Positions with a past:** the last 4 turns played by a sim, and each arm told all of the
  opponent's plays in them. PlayChooser can be told only one play before it chooses, so
  add a call that makes an arm's inference at each earlier turn, under that arm's limit.
- **The ordinary judge must know the tiles kept.** `pco_judge` passes no known rack today. Its
  `known_opp_rack` is the place.
- **The two judges of step 2,** the worst-case one, and the endgame one. They score only the
  plays picked (`only_moves`), with `early_cutoff` off, because it leaves a bound in place of
  a value.
- **Recording:** the best play and how close the others are as a search goes on.
- **One line a position,** with everything needed to work out the result again: position,
  bag, spread, and for each arm its play, value, time planned and used, time left for the
  sim, rollouts, and whether LAMC, RLAMC, the inference, steering and the census ran.
- **A script** in `scripts/` that turns those lines into gains, errors by position and the
  step's verdict, and that replays clock rules for step 8. Test it on made-up results with a
  known answer before using it.

**Details the steps leave open.** These are defaults. The pilots may change them, before the
results they affect are seen.

| Detail | Value |
|---|---|
| The sims that play the 4 turns before a position | 15 x 2, 1,000 rollouts |
| Rollouts a play for the ordinary judge | 3,000, to the end of the game, on shared draws; 20,000 where step 8 says so |
| A close pre-endgame | The best play wins 5 to 95% by the solver's quick first pass over the 32 best static plays, on every 7th ordering of the tiles at bags 3-4, so that no setting under test picks the positions. The full pass took minutes at bag 4 |
| The very short sim inside step 2's playouts | 15 x 2, 300 rollouts |
| The endgame at the end of those playouts | Exact spread, up to 0.25 ts, then the best depth finished |
| The nested solves used as judges | One level deep over 8, 8, then 8 replies, #569's judge |
| The long solve that judges endgames | Up to 120 ts a pick, with one table for all the picks at a position |
| Win or loss first, then spread, in the endgame | Up to a third of the time finds out whether the position is won. If it is, the rest looks for the winning play with the most spread, and the first winning play stands if that does not finish. If it is lost, tied or not settled, the rest is an ordinary spread solve |
| Checks while recording a sim | 20 a slice, evenly spaced |
| Recorded games, for step 8's replay and for how often each kind of move comes up | 500 games of sims of 15 x 2 and 1,000 rollouts against themselves |
| Positions for each step | Its own range, so that no step reuses another's by accident: `PCO_FIRST` starts at 100,000 times the step number. Extra runs carry on from where the first ended |

### Running the tests

- **Build:** `make magpie_test BUILD=no_pgo_release -j 2`. Use the same binary for all the
  arms of a comparison, and note its commit.
- **Data:** `./download_data.sh`, then `./convert_lexica.sh`. `NWL23.wmp` must exist, because
  without it sims are much slower. A
  worktree has no `data/` or `testdata/` of its own; link both to the main checkout's before
  running the script.
- **A sim run,** as it works today:

  ```bash
  PCO_ARMS=15:2,30:4 PCO_BUDGET=4 PCO_MIN_BAG=5 PCO_MAX_BAG=12 \
    PCO_FIRST=500000 PCO_POSITIONS=500 PCO_JUDGE=3000 PCO_SECONDS=3000 \
    ./bin/magpie_test pcoracle > step5-bag5-12-4ts-part1.txt
  ```

- **Under an hour a part.** `PCO_SECONDS` stops new positions from starting. Go on from the
  first position not done. Before each long run, time a few positions and work out how long
  the rest will take.
- **Memory:** the laptop has 15 GB, with an editor open. Check `free -g`, then cap the run
  well below what is available, so that only the test dies:
  `systemd-run --user --scope -p MemoryMax=5G -p MemorySwapMax=0 <command>`. Run one heavy job
  at a time. If 12 positions at once do not fit, lower `PCO_THREADS`.
- **Nothing else running:** times are part of the result. Don't build or test during a run.
- **Logs:** keep every raw log outside `/tmp`, and say in the step's comment which commit made
  it. Earlier figures here can't be checked because their logs were lost.

### Finishing a step

1. Work out the verdict with the step's own rule, and set the default it decides.
2. Update the status table above, and the sections the result changes.
3. Run the tests named above. The owner asked for no cppcheck, clang-tidy or `format.py` in
   this work.
4. Push, post a comment on the PR with the results, those that showed no gain included, and
   update the PR's description.
5. Go on to the next step. Stop for the owner only if a result breaks an assumption that
   later steps rest on, or if step 9 does not come out ahead.
6. After step 9, mark this PR ready. Step 10 starts by merging this branch into the
   companion's, and can be built and checked that way. The companion waits for the owner to
   merge this PR.

### MAGPIEdx, for step 10

On `gui-plan`: `impl_choose` and `config_fill_play_chooser_strategy` in `src/impl/config.c`
are the `choose` command. The app builds its request in `gui/src/play.rs`
(`AnalysisRequest::Choose`), where it also guesses the search and fakes the increment by
raising the clock's total. Its limits and settings are in `gui/src/state.rs`. Changing what a
saved setting means needs a new `SETTINGS_VERSION` there.

## Limits

- One lexicon (except the book) and one laptop, with 12 threads.
- The opponent in the tests is MAGPIE. Inference may gain less against people.
- Clocks above about 60 ts a move rest on the pre-endgame runs and on assuming
  sims gain little more.
- RLAMC in the late sims of untimed games was never measured against an ordinary sim given
  the same time.
- Some figures come from local logs that are not published: the 16.6 s exchange, the
  overruns at 5 s a side, the empty-bag times in step 8, and the tables in steps 3 and 4.
- Later steps build on earlier ones. Step 9 would show a bad combination but not
  which part caused it.
