# Deciding which plays a sim can rule out: plan

Status: built and measured, see the [results](#results). "Today" means the code as of
0a975d2fb, before this work.

## The problem

Three user reports about sims ruling out too much or too little:

1. **Similar plays are pruned too eagerly.** On an opening AGGJRUW, 8F JUG was
   ignored (`Ig` = X) after 154 rollouts, 0.27 win% behind 8F GJU, which got
   37,898. They score the same but put the vowel and the hooks on different
   squares, so either could be right.
2. **A dominated play is not pruned.** O1 WEeP is O1 WeEP with the blank on the
   other E, for one point less, on a board where neither E can be scored again.
   It cannot be the best play, but got 18,954 rollouts.
3. **Near-certain wins stop the sim too early.** With `-uspread 0`, a play whose
   first few samples are all wins shows 100% with no error, and the sim stops. In
   a slow recursive sim the user has to guess `-minplayiterations`: too low and
   this happens, too high and the sim takes forever.

Today a play similar to the leader is ruled out with no look at its samples. Two
plays are similar when start square, direction, length, tiles used **and score**
all match (`move_get_similarity_key`). JUG and GJU match. WEeP and WeEP don't,
because their scores differ, so WEeP is sampled like any other contender.

The third report has two causes, both in `src/impl/bai.h`:

- The cutoff stop (step 5 below) compares the leader's plain mean with 100%, no
  matter how few samples are behind it. Even `-cutoff 0` stops at exactly 100%.
- A play whose samples are all wins has no variance, so its error counts as
  almost zero (`MINIMUM_VARIANCE`), and every play below 100% looks beaten.

**The aim** is a minimum of 1 sample per play. Time is then saved by reliably
finding the plays that can't be right, not by the user guessing a minimum.

## The process, step by step

Each step is tagged **NEW**, **CHANGED** or *unchanged*. "The leader" is the
play with the best mean so far.

### Setup

**Step 1. Generate the candidate plays.** *Unchanged.*

**Step 2. Give each play a similarity key.** *Unchanged.* It is computed when first
needed and cached.

**Step 2b. Find the dominated plays.** **NEW:** each play gets the
[dominance test](#the-dominance-test-in-detail) against the others, once, before the sim
starts. Nearly every pair fails its first check, so it takes about 1 ms for 300 plays.

**Step 3. Give every play its minimum samples.** **CHANGED:** the default minimum
becomes 1, down from 500 (50 for recursive sims), and a bag-cycled sim gives every play
one cycle rather than two. Steps 5 and 6b are what make so few samples safe. Dominated plays get theirs too,
so they still appear in the results.

### After each round of samples

**Step 4. Pick the leader:** the play with the highest mean. **CHANGED:** a
dominated play can't be the leader; the next best leads. Between equal means, the play with more samples leads, so one lucky win can't
take the lead from a play that has won hundreds of samples and lost none.

**Step 5. Stop if the result is certain.** **CHANGED:** today the leader's mean
alone decides. Now the samples must show it, at the stopping confidence:

- *Winning:* the leader's true win% is within `-certainmargin` of 100%. No other play
  can then be better by more than that margin. The other plays still in contention that
  have won as often then get 30 samples each, so that step 10 can rank them by spread.
- *Losing:* every play's true win% is within `-certainmargin` of 0%.

**Step 6. Decide which plays are still contenders.** Ask these questions of
every other play, in order. The first "yes" rules the play out. Except
for 6a, that holds only for this round, against this leader.

| | Question | If yes | |
|---|---|---|---|
| 6a | Is it dominated? (from step 2b) | Out for good | **NEW** |
| 6b | Is the leader better than it, at the stopping confidence? | Out: beaten | **CHANGED:** uses [honest error bars](#steps-5-and-6b-in-detail-honest-error-bars) |
| 6c | Is it similar to the leader, is the board **not** empty, do the two share at least 100 samples (`-prunesamples`), **and** do those show it is not better by more than a small margin ε (`-prunemargin`)? | Out: close enough | **CHANGED** |
| | None of these | Still a contender | |

6c is the fix for the first report. Today the question is only "is it similar to
the leader?", and a yes rules the play out with no look at the samples.

**An opening play is never ruled out for being similar.** On an empty board, only
6b can rule it out. 6a will not in practice, since squares around an opening play
are open and so not dead.

"Similar" keeps its current definition. See [similarity](#does-similarity-change).

**Step 7. If no contenders are left, stop.** **CHANGED:** the leader needs 30 samples
first, so that its win% means something even when there was nothing to compare it with.

**Step 8. Otherwise pick a challenger:** the contender that is hardest to tell
from the leader. **CHANGED** in three ways:

- Only contenders from step 6 can be picked. Today a play that is already beaten
  still can be, because this step uses a different statistic from step 6.
- A similar play can now be the challenger. Today it never can.
- For a similar play, "hardest to tell apart" is measured on the samples it
  shares with the leader, where most of the luck cancels, and includes the
  margin ε where 6c applies.

**Step 9. Sample the leader and the challenger, then return to step 4.**
**CHANGED** for a similar challenger only: the round is split so that the two
plays' sample counts even out, because only shared samples cancel luck.

### When the sim ends

**Step 10. Return the play with the best mean.** **CHANGED:** never a dominated
play. With `-uspread 0`, plays within `-cutoff` of 0% or 100% are still ranked by
spread, but only those with at least 30 samples. If the sim stopped at
step 7, a similar play that was ruled out by 6c can be better than the returned one by
at most ε, at the stopping confidence, unless it went out for
[identical results](#details).

**Step 11. Show the results.** **CHANGED:** the `Ig` column shows `X` for every
ignored play: a dominated one, or a similar one ruled out by 6c. Plays that were beaten are not marked, as today. The win% error shown is the one steps 5 and 6b use, so 100% is never shown with an error of 0.

## How this fits the BAI stopping rule

The stopping rule keeps its shape: **stop when every other play is out**. What
changes is what counts as out. Step 6 *is* the stopping rule, applied play by play,
and step 7 is the stop.

**The statistic is the same.** For the leader and one other play:

    Z = gap² / (2 × variance of the gap)
    out when Z > ln((ln N + 1) / δ)

N is the total number of samples and δ is 1% at `-scondition 99`. At 30,000 samples
the play is out when the gap is about 3.7 standard errors.

| Other play | Today | New |
|---|---|---|
| Not similar | Out when Z passes the threshold | Same rule, with honest error bars (6b) |
| Similar | Always out, whatever Z is | Out when Z passes (6b), or when it passes with **gap + ε** in place of the gap (6c) |
| Dominated | Treated like any other play | Out by proof, Z is not used (6a) |

So 6c is the ordinary stopping rule with the leader given a head start of ε. It asks
"is this play at most ε better?" instead of "is this play worse?"

**All the ways a sim can stop:**

| Stop | Today | New |
|---|---|---|
| Every other play is out (step 7) | As above | As above |
| Leader at 0% or 100% (step 5, checked first) | On the mean alone | On the mean and its error |
| Iteration limit, time limit, user | | *Unchanged* |

Nothing but the user or the time limit stops a sim before every play has its minimum
samples, as today.

**What a step 7 stop then tells you:**

- *Today:* the leader beats every play that is not similar to it. Nothing is known
  about the similar ones.
- *New:* the leader beats every play, except that a similar one may be better by up
  to ε. The confidence is per comparison, as today.

**The scheduler** (steps 8 and 9) only decides where samples go. It can't rule a play
out or stop the sim.

## Does similarity change?

**The definition does not. What it does, does.** Two plays are similar when they have
the same start square, direction, length, tiles used and score.

| | Today | New |
|---|---|---|
| Effect on stopping | A similar play is out at once | It is out with a head start of ε, after 100 shared samples |
| Effect on sampling | It is never the challenger | It can be the challenger |
| On an empty board | Same as any other turn | No effect |
| Cost of calling two different plays similar | Unlimited: the better one may never be found | At most ε |

**Should hooks count?** No. The pilot suggests hooks do not say
which similar plays are really close. JUG takes an A or an S behind it and GJU only an
S, wherever they are played. Yet the gap between them is 0.03 win% at 8F, 0.02 at 8G
and 0.53 at 8H. A hook rule would treat all three alike. When a hook matters, the
samples show it, and 6c then keeps both plays in.

That is one pair on one board. The measured loss from choosing the wrong similar play
leaves a hook rule nothing to gain: see the [results](#stage-4-similar-plays), which also
cover the opposite change, giving every play the head start of ε.

## The dominance test in detail

**When it runs.** Once, before the sim's threads start (step 2b). It first ran only for a
play that led or was about to be sampled more, but then which plays were tested depended on
how the threads happened to interleave, and results must not.

**What it compares.** The play with each of the others, going past the first check only
for those that put the same letters on the same squares with the same tiles. On 96 test positions with a blank on the rack (12 boards, 300 candidates each),
there were 6 such pairs on average, a median of 2.5 and at most 77, out of 44,850
possible pairs.

**Why not only against the leader?** Because the play that dominates is often not the
leader. When 12G WITE leads, WEeP must still go out, and it is WeEP that proves it.

Play A dominates play B when all of these hold, checked in order:

1. **Same placement.** Both start on the same square, run in the same direction,
   have the same letter on every square (reading a blank as its letter) and use
   the same tiles from the rack. Only the blank's position differs.
2. **A scores more.** If the scores tie, the plays are interchangeable once check
   3 passes, and the later one in the move list is marked.
3. **Every swapped square is dead.** A swapped square is one where one play has a
   blank and the other a real tile. It is dead when no legal play can ever form
   another word across it.

When all three hold, both boards allow the same later plays for the same scores,
so B always finishes behind A by exactly the score difference. Later words
*along* the play don't matter: they contain all of its squares, blank included,
so they score the same either way.

### Check 3: is a swapped square dead?

First collect the **available tiles**: everything that can still be played, which
is the bag, the opponent's rack and the tiles this play leaves on our own rack.
From the mover's seat, that is every unseen tile plus the leave. The bag alone
would not be enough, because either player can use tiles they already hold.

Then, for each swapped square:

1. Take the line that crosses the play at that square, and the unbroken run of
   tiles on it that contains the square.
2. Find the empty square at each end of the run. Any new word across the swapped
   square must put a tile on at least one of them. An end at the edge of the
   board, or against a blocked square, has none.
3. For each end square, try each available tile, a blank counting as any letter.
   The tile fits only if **both** are true:
   - **Crossing line:** some word covers the run and this tile, fits the tiles
     already on that line, and takes the rest of its letters from the available
     tiles.
   - **Other line:** if the end square touches a tile in the other direction,
     some word covers that tile and this one, under the same conditions.
4. If no tile fits at any end square, the swapped square is dead.

If any swapped square is live, neither play is marked, and both are simmed like any
others. The test may call a dead square live (it does not check
that both words could be made in one play), but never the reverse.

The available tiles only shrink as the game goes on, so a square that is dead now
stays dead. They also make more squares dead: if the only word that fits needs a
V, and both Vs are on the board with no blank left, nothing can be played there.

### Why check 3 is needed

If a swapped square is live, a real tile there can be scored again, by either
player. A blank Z against a real one can be worth far more than the difference
in score, so the lower-scoring play could be the better one.

## Steps 5 and 6b in detail: honest error bars

The sim treats a mean as normally distributed, with the variance its samples
show. That works between about 5% and 95%. Near the ends it fails: a play that
wins 98% of the time often wins its first 20 samples, and the sim then sees 100%
with no error.

Two changes to the variance used in steps 5, 6b and 8:

1. **Near 0% or 100%, allow for the result not seen yet.** For a play below 5% or
   above 95%, work out the variance as if one more sample had gone the other way,
   and add that to the measured one. The extra sample counts more as the threshold
   rises (half of it), so that *n* straight wins show a win% above 1 − *c* only once
   a play that wins 1 − *c* of the time would hardly ever have won them all. The error
   shown to the user counts it once, which is about 1/*n* after *n* straight wins: 5%
   after 20 samples, 1% after 100. When two plays are compared on shared samples, each
   play that is near an end adds its own.
2. **With very few samples, borrow from the other plays.** One sample has no
   variance, and two or three can lie close together by luck. The statistic allows for
   a variance estimated from *n* samples, so that a play with one sample is never ruled
   out and one with a few needs a very large gap. For choosing the challenger, blend in
   the average variance of
   all plays in the sim, counted as a few extra samples.

**Change 1 is smaller when spread is counted,** except in step 5. With a lead or deficit of
about 175 or more every play is near an end, but the plays still show how they differ in
spread. There the extra sample counts once, moves by only what one rollout's win or loss
is worth in it, and is added only where it could change the answer: a loss the leader has not
shown, or a win the other play has not. Without it, a play that is worth more for a rare win
goes out before it has won. The full sample made these sims about twice as long: see the
[results](#lopsided-games-with-spread-counted).

**The Bernoulli alternative.** The report suggests treating samples as weighted
win/loss trials, with variance p(1 − p). This is simpler, and exact when every
sample is a win or a loss. But a MAGPIE sample is usually a win *probability*,
averaged over several rollouts, and varies much less. In the opening pilot,
p(1 − p) is about 500 times the measured variance, so the sim would need about
500 times the samples. Change 1 uses the same idea only where the normal
assumption fails. Both versions are evaluated.

**What a certain result costs.** Showing that a play wins at least 99.5% of the time
takes about 1,400 straight wins at the default confidence; for 99%, about 700. A single
look would need a third fewer, but the sim looks after every round, and uses the
stopping rule's threshold, which allows for that. When winning, only the leader needs
them, not every play, so a round between plays that have won all of their samples is split
evenly between the leader and the challenger. Today's cutoff of 0.005% would take over 100,000, so step 5
gets its own setting, `-certainmargin`, starting at 0.5%.

## The reports, worked through

**O1 WEeP and O1 WeEP.** Available tiles: AACDEEGILNOSTTY unseen, plus IRT kept.

- *Same placement:* yes. The blank is on O3 in WEeP and on O2 in WeEP.
- *Score:* WeEP 47, WEeP 46.
- *Swapped square O2:* its run across row 2 is just the E. The one end square is
  N2. On the crossing line, L?E fits LEE, LIE and LYE. On the other line, N2 sits
  on top of YOOF, and no word contains ?YOOF. No tile fits, so O2 is dead.
- *Swapped square O3:* its run across row 3 is OYE. The one end square is L3, and
  no word fits ?OYE or JA??OYE there. O3 is dead.
- *Result:* WEeP is out for good, and gets only its minimum samples.

**8F JUG while 8F GJU leads.**

- *Dominance:* no blank, so it is never tested.
- *Step 6:* not dominated, and not beaten. It is similar, but the board is empty,
  so 6c does not apply and it stays a contender. Today it would be ruled out here.
- *Steps 8 and 9:* it can be the challenger and get more samples.
- *Later rounds:* only 6b can rule it out. If neither play beats the other, the sim
  runs to its time or iteration limit.
- *On a later turn* the same pair could also be ruled out by 6c, after 100 shared
  samples, if it is shown to be at most ε better.

**A winning position with `-uspread 0` and a minimum of 1.**

- *Step 3:* several plays win their first samples and show 100%.
- *Step 5:* today the sim stops here. Now a few wins are not enough evidence.
- *Step 6b:* the other plays are not beaten, because the leader's error is large.
- *Steps 8 and 9:* sampling goes on until a leader loses a sample and drops back, or
  has enough wins to pass step 5.

## What a pilot showed

CSW24, 2 plies, round robin, equal rollouts per play, repeated over seeds.
"Paired SD" is how much the win% gap varies from seed to seed; "unpaired SE" is
the error computed as if the plays did not share seeds.

| Pair | Seeds | Rollouts per play | Win% gap | Paired SD | Unpaired SE |
|---|---|---|---|---|---|
| O1 WeEP − O1 WEeP | 40 | 4,000 | 0.62 | 0.07 | 0.84 |
| 8F GJU − 8F JUG | 12 | 10,000 | 0.03 | 0.05 | 0.13 |
| 8G GJU − 8G JUG | 12 | 10,000 | 0.02 | 0.06 | 0.13 |
| 8H GJU − 8H JUG | 12 | 10,000 | 0.53 | 0.05 | 0.14 |

Similar plays:

- **"Similar" does not mean "equal".** 8H GJU and 8H JUG are similar but differ by
  half a win%. Today's sim would drop one of them untested if the other led.
- **The reported prune was harmless at 2 plies.** 8F GJU and 8F JUG are a
  near-tie. What was wrong is that the sim never checked.
- **The choice between similar plays is partly luck.** 25 adaptive sims of the
  opening chose GJU 18 times and JUG 7. The ignored play had 154 to 7,910
  rollouts, and exactly the 154 minimum in four of them.
- **Comparing similar plays is cheap when paired.** At the 99% stopping
  threshold, about 650 rollouts per play would reject WEeP and 1,350 would
  reject 8H JUG. Showing that 8F JUG is at most 0.25 win% better than GJU takes
  about 4,200. Proving which is better would take about 360,000, so a rule for "close
  enough" is needed after the opening. These are extrapolations from the table.

Near-certain wins: the WEeP position with the mover 60 points ahead, `-uspread 0`,
15 plays, limit 100,000 rollouts. "Given up" is measured against a reference with
8,000 rollouts per play, whose best play wins 99.4%.

| Minimum | Sims | How they ended | Median rollouts | Mean win% given up |
|---|---|---|---|---|
| 1 | 30 | all at the cutoff, on a false 100% | 90 | 2.1 |
| 50 | 8 | 6 at the limit, 2 at the threshold | 100,002 | 0.0 |
| 500 | 12 | 8 at the limit, 4 at the threshold | 100,002 | 0.0 |

- **The third report is real.** With a minimum of 1, every sim stopped with a leader
  at 100% and an error of 0. The worst gave up 5.4 win%.
- **A minimum of 50 is not always enough.** With the mover 90 points ahead, 15 of 30
  sims at 50 still ended on a leader with an error of 0. Little was lost there,
  because every play wins over 99.6%.
- These are plain 2-ply sims, not recursive ones, and fewer sims finished in the
  time allowed at the higher minimums.

## Details

- **Identical results.** Two plays with the same result on every sample they share, at
  least 100, pass 6c at once, whatever the margin. This is the rule from the
  report. It matters with `-uspread 0`, where samples are often exactly equal, and is
  weaker evidence than the margin: plays that differ by half a win% can agree on their
  first 100 samples.
- **Shared samples** survive a minimum of 1. The *n*th sample of every play uses the
  same deal, so two plays share as many samples as the less-sampled one has.
- **Openings** take longer, because near-ties there are never settled by 6c. The
  reported pair needs about 720,000 rollouts, or 95 CPU-seconds at the pilot's
  speed. A closer pair runs to the limit.
- **`-uspread`** above 0 (the default is 0.5) mostly hides the third problem, because
  spread keeps the leader's value below 100%. The fix applies either way.
- **A count limit** was a possible addition, and was [not needed](#stage-4-similar-plays). The
  report suggested pruning only when there are at least X similar plays. Few
  similar plays cost little to settle, so 6c covers most of that. A large class
  (many anagrams of a bingo) under a short time limit was the case that might have needed
  it: only the best X similar plays by mean would be challengers.
- **Duplicate exchanges and passes** are the same play, not just similar, so all but
  one are ruled out at once, on an empty board too.
- **`-scondition none`** has no confidence level for steps 5, 6b or 6c. Steps 5 and 6c use
  99% there, and 6b never rules a play out. So similar plays are told apart by their
  samples there too, which matters because the TUI's sims run this way: with a minimum of 1,
  the old rule would drop a similar play after one rollout. A sim whose plays are all
  similar still stops once 6c rules out all but one. Dominated plays are still ruled out.
- **Plays the user added** are still topped up at the end (`arm_avoid_prune`),
  even if dominated. They are not marked `X` for being similar, and neither is the play
  ranked first, which can differ from the one that led when the sim stopped.
- **How long a sim is likely to be** decides whether it builds the census (`-scensus auto`)
  and the late-game word map view. That was estimated from the minimum, which a minimum of 1
  made far too low, so neither was built. It is now 30,000 rollouts, or the minimum for
  every play if that is more: see the [results](#speed-and-strength).
- **LAMC** runs the same steps on a subset of plays (`rv_subset_are_similar`), so
  the new checks must map indices the same way.
- **Results must not depend on the thread count.** Every new decision reads only
  committed statistics, when a round folds. The dominance test depends only on the
  position, and runs before the threads start.
- **PEG and the endgame** are unchanged.

## Settings

Values are in percentage points, like `-cutoff`, so 0.1 means 0.1 out of 100.

### At a glance

| Setting | Status | Default before | Default now | Used in | What it does |
|---|---|---|---|---|---|
| `-prunemargin` | **NEW** | | 0.1 | 6c, 8 | ε: how much better a similar play may be and still be ruled out |
| `-prunesamples` | **NEW** | | 100 | 6c | Shared samples needed before 6c can rule a play out |
| `-certainmargin` | **NEW** | | 0.5 | 5 | How close to 0% or 100% counts as certain |
| `-minplayiterations` | **CHANGED** | 500; 50 with `-rlamc on` | 1 | 3 | Rollouts every play gets before any play is ruled out |
| `-cutoff` | **CHANGED** | 0.005 | 0.005 | 10 | Plays this close to 0% or 100% are ranked by spread. It no longer stops the sim |
| `-scondition` | *Unchanged* | 99 | 99 | 5, 6b, 6c | Confidence needed to rule a play out or call the result certain |
| `-threshold` | *Unchanged* | gk16 | gk16 | 6b, 6c | `none` turns 6b off, and leaves 5 and 6c at 99% confidence |
| `-sr` | *Unchanged* | tt | tt | 8, 9 | `rr` samples every play equally, so there is no challenger |
| `-uspread` | *Unchanged* | 0.5 | 0.5 | all | Weight of spread, against 1 for win%, in the value plays are ranked by |
| `-numplays` | *Unchanged* | 300 | 300 | 1 | How many candidate plays there are |
| `-iterations` | *Unchanged* | no real limit | same | stop | Most rollouts in total |
| `-tlim` | *Unchanged* | 60 s; 180 s with `-rlamc on` | same | stop | Time limit |

`snoprune` is a command, not a setting: it keeps the plays you name from being ruled
out in one sim.

The dominance test has no setting. It is a proof, so there is no accuracy to trade.

### New settings

**`-prunemargin`** (0.1)

- *How the default was set:* 0, 0.1, 0.25, 0.5 and 1 were run on the positions with similar
  plays. 0.1 is the largest value that gave up no more than 0 did. Larger values only save
  time.
- *Raise it* when sims spend too long on near-identical plays and you don't mind which
  you get.
- *Lower it* when you are studying the choice between similar plays. At 0, a similar
  play goes out only if it is beaten or gave the same result on every shared sample.
- *Units:* it applies to the value plays are ranked by. With `-uspread 0`, 0.1 is
  0.1 win%. At the default `-uspread 0.5` it is 0.15 win% when spread is equal, or
  about 1 point of spread when win% is equal in a close game.

**`-prunesamples`** (100)

- *How the default was set:* 30, 100 and 300 gave up about the same, and 30 saved almost
  nothing, so it stays at 100, the figure from the report.
- *Raise it* if similar plays marked `X` turn out better in a longer sim. A very large
  value means similar plays are never ruled out for being similar.
- *Lower it* for slow recursive sims, where 100 samples of two plays is a large share of
  the time.
- *Units:* samples, not rollouts. With bag cycling a sample is up to 14 rollouts.

**`-certainmargin`** (0.5)

- *How the default was set:* 0.5 is the smallest value tried that ends sims early in won
  games: see the [results](#the-certain-margin).
- *Raise it* when recursive sims of won games take too long.
- *Lower it* when the last fraction of a win% matters. At 0, step 5 never stops the sim.
- *Cost:* straight wins the leader needs before the sim stops, 30,000 samples in:

  | | `-scondition 95` | 99 | 99.9 |
  |---|---|---|---|
  | `-certainmargin 1` | 540 | 700 | 930 |
  | 0.5 | 1,080 | 1,410 | 1,870 |
  | 0.1 | 5,420 | 7,030 | 9,330 |

- It has no effect in practice unless `-uspread` is 0. Otherwise spread keeps the value
  below 100%, and there is still spread to play for.

### Changed settings

**`-minplayiterations`** (500 or 50, to 1)

- *How the default was set:* 1, 10, 50 and 500 chose equally good plays, and 1 did it with
  the fewest rollouts: see the [results](#stage-5-a-minimum-of-1).
- *Raise it* when you want dependable numbers for every play, not only the best few. It
  should no longer be needed to prevent a false 100%.
- *Units:* rollouts, rounded up to a whole bag cycle, so 1 can mean up to 14.

**`-cutoff`** (stays 0.005)

- Today it has two jobs: stopping the sim (step 5) and, with `-uspread 0`, ranking plays
  near 0% or 100% by spread. Stopping needs a much larger value than ranking, so
  `-certainmargin` takes that over.
- *Raise it* when, among plays that all win, you prefer the one with more spread.

### Existing settings worth knowing

- **`-scondition`** is the main accuracy setting, and applies to every statistical rule
  here. Compared with 99, using 95 needs about 23% fewer samples to rule a play out, and
  99.9 about 33% more. With `none`, step 6b is off, and steps 5 and 6c use 99.
- **`-uspread 0`** makes the sim care only about winning. It is the case where step 5 and
  the error bars near 0% and 100% matter.
- **`-tlim`** matters more on openings, where close similar plays are never settled by 6c.

### Which setting to change

| You want | Change |
|---|---|
| A faster answer, slightly less accurate | Lower `-scondition`, then `-tlim` |
| Never to drop a play for being similar | `-prunesamples` very high |
| To choose between two particular plays | `snoprune` with both |
| Recursive sims of won games to finish sooner | Raise `-certainmargin` |
| Good numbers for every play | Raise `-minplayiterations`, or `-sr rr` |

### What stays a constant

Some numbers make the statistics correct and are not a matter of preference: the 5% and
95% limits for the error bars, the one extra sample, and how much a new play borrows
from the average variance. The error-bar tests set them, and users should not need to.

### Adding them

- Each new setting also gets a version per player (`1` and `2`), as `-scondition` has, so
  that game pairs can compare values directly.
- A saved `settings.txt` does not keep `-minplayiterations`, so everyone gets the new
  default without a change to the file's version.
- Settings can be shortened to an unambiguous prefix. The new names leave `sim` for
  `simulate`, which is why they don't start with `-similar`. `ce` is no longer
  short for the `census` command, since it could also be `-certainmargin`.
- The TUI's sims fill in their own options, and take the same defaults, except that an
  analysis keeps a minimum of 500: it shows the played move's win% with no error.

## Implementation

Everything goes in one pull request, built in stages. Each stage is at least one
commit, passes the tests on its own, and updates this table and the pull request's
description with what was measured. A stage that fails its test in
[what counts as success](#what-counts-as-success) is taken out again, and the result
is recorded here.

| Stage | Contents | Main files | Status |
|---|---|---|---|
| 1. Evaluation | `simprunefreq`, `simpruneref` and `simprune`. No engine change. | `test/sim_prune_test.c` | **Done:** [results](#stage-1-how-often-it-matters) |
| 2. Honest error bars | Steps 5 and 6b, the variance in step 8, the shown error in step 11, `-certainmargin` | `bai.h`, `sim_results.c`, `sim_string.c`, `config.c` | **Done:** [results](#stage-2-honest-error-bars) |
| 3. Dominated plays | Steps 2b, 4, 6a and 10, and their `X` in step 11 | new `src/impl/play_dominance.{c,h}`, `bai.h`, `random_variable.{c,h}`, `sim_results.c`, `sim_string.c` | **Done:** sound, but the case is rare: [results](#stage-3-dominated-plays) |
| 4. Similar plays | Steps 6c, 8, 9 and their `X` in step 11, `-prunemargin`, `-prunesamples` | `bai.h`, `random_variable.{c,h}`, `sim_string.c`, `config.c` | **Done:** [results](#stage-4-similar-plays) |
| 5. Minimum of 1 | The defaults in step 3, and the floor of 2 samples in `simmer.c` | `config.c`, `rlamc_args.h`, `simmer.c`, `tui/bot_worker.c` | **Done:** [results](#stage-5-a-minimum-of-1) |

Stage 5 depends on stage 2.

Steps 4, 5, 6, 8 and 9 are in `src/impl/bai.h`: `bai_update_astar_while_locked`,
`bai_commit_round_while_locked_impl`,
`bai_update_threshold`, `bai_schedule_challenger` and
`bai_schedule_top_two_arms`. Step 10 is `sim_results_get_best_move_index`. Steps
4 and 10 must skip the same plays, or the sim could return a play it had ruled
out. Step 8
uses `bai_paired_z`, which the stopping test already uses.

Stages 2, 4 and 5 each add or change the [settings](#settings) they use. The evaluation
compares values through the settings, and other variants as separate builds.

## Evaluation

### 1. How often it matters

Over positions from static self-play, using the default candidate count, report
the share of positions with a dominated candidate, with a similar pair in the
top 5, and with a similar pair where one is best. If dominated plays turn up
almost only with a blank on the rack, as expected, stage 3 is judged on those
positions. For similar pairs, also report the size of the gap for pairs with the same
hooks and pairs with different hooks.

### 2. Is dominance sound?

- Unit tests: WeEP dominates WEeP; CACHEXI(C) with the blank on either C ties
  (`CACHEXIC_CGP`); a hand-made live square is not dominated; plays with
  different leaves are not dominated. One position is tested twice, with the
  tile its only hook needs available (live) and used up (dead), and again with
  that tile only on the opponent's rack or in our leave (live).
- Movegen check: for every square called dead, generate all plays from many random
  racks drawn from the available tiles, and require that none forms a word across it.
- Property test over random positions with a blank: play out both boards with the
  same later moves and require the final gap to equal the score difference. One
  failure blocks stage 3.

### 3. Are the error bars honest?

- Simulated plays with known win rates of 50%, 90%, 98%, 99.5% and 100%, both as
  win/loss samples and as fractions: the true value must fall outside the stated
  99% error no more than about 1% of the time, at 1, 10, 100 and 1,000 samples.
- Real positions with the mover far ahead and far behind, `-uspread 0`: count sims
  that stop on a false 0% or 100%, against a high-minimum reference. The reference
  must not use the cutoff.
- Compare three versions: today's, p(1 − p) everywhere, and changes 1 and 2.
- Compare `-certainmargin` 0.1, 0.5 and 1.
- Repeat the minimums of 1, 50 and 500 with `-uspread 0` on the close positions too, not
  only where the game is nearly decided.
- Repeat them with many more candidate plays than 15, since the default is 300: that is
  where a minimum of 1 saves the most, and where most good plays can be dropped by luck.
- Repeat on about 10 of these positions with `-rlamc on`, the slow case in the
  report, at minimums of 1, 10 and 50.

### 4. Does it choose better plays?

`simregret` sims fixed positions at a small budget over 8 seeds and scores the
chosen play against a high-budget reference. Changes:

- add about 40 positions: half with a blank, half with a similar pair near the
  top, including the two reported ones;
- report regret within the leader's class separately from total regret;
- add a mode that runs to the stopping threshold and reports rollouts used;
- score differences between plays with paired errors.

| Build | Error bars | Dominated (6a) | Similar (6c) | Count limit | Minimum |
|---|---|---|---|---|---|
| A (main) | | | | | 500 |
| B | yes | | | | 500 |
| C | yes | yes | | | 500 |
| D1, D2, D3 | yes | yes | `-prunemargin` 0.1, 0.25, 0.5 | | 500 |
| D4 | yes | yes | `-prunemargin` 0: exactly equal | | 500 |
| D5 | yes | yes | best ε, same hooks required | | 500 |
| D6 | yes | yes | best ε, for every play | | 500 |
| E1, E2 | yes | yes | best of D | X = 2, 3 | 500 |
| F1, F2, F3 | yes | yes | best of D and E | best of D and E | 1, 10, 50 |

A minimum of 500 would use up a small budget on its own, so A to E run to the
stopping threshold as well as at the small budget, where the minimum is 10. F is
compared at equal time. The D builds use `-prunesamples 100`; the best of them is
repeated at 30 and 300.

Positions, not decisions, are the independent unit. Choose ε and X on half of
the positions and report the result on the other half.

### 5. Does it play worse?

Run `simquality` (sim against static, game pairs, same seeds) for main and the
final build. This is only a check for a serious regression: 200 pairs cannot
detect a change of a fraction of a win%, and the plan does not expect to see one.

### What counts as success

| Change | Ship if |
|---|---|
| Error bars | Error rate as above; no more than 1% of sims stop on a false 0% or 100%; median rollouts to the threshold up by at most 10% between 5% and 95% |
| Dominated plays | No soundness failure; total regret not worse; fewer rollouts to the threshold where a play is dominated |
| Similar plays | Lower regret within the class; total regret not worse; median rollouts to the threshold up by at most 10% |
| Count limit | Better than 6c alone on rollouts, with no more regret |
| Minimum of 1 | Total regret not worse than 500 (50 with `-rlamc on`) in the same time, and no more false stops |
| All | No measurable slowdown on positions with no similar or dominated plays |

If 6c misses its rollout limit in every version, leave it out. If a minimum of 1
fails, use the lowest minimum that passes. Record either result here.

### Run time

Every run is calibrated on a small sample first, kept under an hour, and memory
capped. The pilot cost about 0.13 ms of CPU per 2-ply rollout, so the evaluation
arms are cheap. The reference is the largest run: 60 positions × 15 plays ×
8,000 rollouts is about 16 CPU-minutes at that rate.

## Risks

- **Step 8 spends rollouts on similar plays that today go to others.** At a fixed
  budget that could raise total regret even as regret within the class falls. This
  is the main reason to measure both.
- **2-ply sims may miss what separates similar plays**, such as hooks that
  matter later. Repeat the reported opening at 4 plies before settling ε.
- **6c is checked repeatedly**, so its real error rate is above that of
  a single look. Reusing the stopping test's threshold, which allows for that,
  is meant to cover it; the `bai` tests with known means should confirm it.
- **A minimum of 1 can drop a good play on one bad sample.** Changes 1 and 2 are meant
  to prevent this. Track how often the reference's best play is left with fewer than
  10 samples.
- **Wider error bars make sims longer** where many plays are close to 100%. `-certainmargin`
  is meant to pay for this. If it does not, `-uspread 0` sims of won
  positions will run to their limit.

## Results

All on CSW24 at 2 plies, 15 candidates, 78 positions and 4 seeds, against a reference
of 8,000 rollouts a play. *Lost* is the win% given up against the reference's best play,
in percentage points of the value the sim ranks by, with a 95% interval. *Same class* is
the part lost to picking the wrong one of several similar plays. A *false stop* is a sim
that called its result certain when the reference says otherwise.

### Stage 1: how often it matters

Over 3,633 turns of static self-play:

| | No blank (3,105 turns) | Blank (528 turns) |
|---|---|---|
| Two similar plays in the top 5 | 14.0% | 40.5% |
| A play similar to the best | 3.6% | 19.9% |
| Same letters, blank placed differently, in the top 15 | none | 29.0% |
| … and with different scores | none | 13.4% |

### Stage 2: honest error bars

| Sim | Build | Lost | Same class | Rollouts | False stops |
|---|---|---|---|---|---|
| Minimum 500, to the threshold | main | 0.008 ± 0.005 | 0.003 | 14,230 | 0 of 312 |
| | stage 2 | 0.009 ± 0.006 | 0.003 | 16,110 | 0 of 312 |
| Minimum 50, to the threshold | main | 0.017 ± 0.012 | 0.008 | 9,853 | 3 of 312 |
| | stage 2 | 0.011 ± 0.006 | 0.006 | 13,095 | 0 of 312 |
| Minimum 1, to the threshold | main | 0.094 ± 0.091 | 0.012 | 8,665 | 8 of 312 |
| | stage 2 | 0.014 ± 0.007 | 0.009 | 13,214 | 0 of 312 |
| Minimum 10, 1,500 rollouts | main | 0.110 ± 0.058 | 0.017 | 1,045 | 7 of 312 |
| | stage 2 | 0.116 ± 0.082 | 0.018 | 1,419 | 0 of 312 |

With a minimum of 1, a sim now gives up a seventh of what it did. It costs about as many
rollouts as main does with a minimum of 500. Most of the added rollouts are in the
positions simmed for win% alone where the mover is far ahead: main ended those on a false
100%, or on a true one it had not yet shown.

### Stage 3: dominated plays

**It is sound.** From 8 positions with plays proven to have the same future, 8 games each
were played on from both plays with the same draws and a random play every turn. Every
turn had the same legal plays for the same scores on both boards.

**It is rare.** Over 200 games of random strong plays, with the player handed a blank
whenever the bag had one:

| | Count |
|---|---|
| Turns | 3,986 |
| Pairs with the same letters among the top 300 plays | 16,192 |
| … proven to have the same future | 10, on 6 turns |

Almost any square of a play can still be crossed by some word. The reported play is one
of the few that can't be, because it lies along the edge of the board.

**It changes nothing in the benchmark.** All 1,248 decisions are identical to stage 2's,
rollouts included: no play that mattered at any of the 78 positions is dominated. Where it applies, as with WeEP and WEeP, the sim spends nothing on telling
the two apart.

Testing every pair of plays before the sim takes about 0.01 ms for 15 plays, 0.13 ms for 100
and 1.1 ms for 300, so nothing is cached for it.

### Stage 4: similar plays

All to the stopping threshold, at most 30,000 rollouts:

| Minimum | Build | Lost | Same class | Rollouts |
|---|---|---|---|---|
| 500 | main | 0.008 ± 0.005 | 0.0032 ± 0.0028 | 14,230 |
| | stage 2 | 0.009 ± 0.006 | 0.0031 ± 0.0028 | 16,110 |
| | stage 4 | 0.006 ± 0.006 | 0.0004 ± 0.0004 | 17,427 |
| 1 | main | 0.094 ± 0.091 | 0.0120 ± 0.0080 | 8,665 |
| | stage 2 | 0.014 ± 0.007 | 0.0091 ± 0.0065 | 13,214 |
| | stage 4 | 0.005 ± 0.005 | 0.0006 ± 0.0007 | 14,309 |

Almost nothing is lost to choosing the wrong similar play any more, for 8% more rollouts
than stage 2. No sim stopped on a false certain result.

**The margin**, on the 16 positions with similar plays near the top, at a minimum of 1:

| `-prunemargin` | `-prunesamples` | Lost | Same class | Rollouts |
|---|---|---|---|---|
| 0 | 100 | 0.008 ± 0.010 | 0.0011 | 19,173 |
| **0.1** | **100** | 0.004 ± 0.004 | 0.0011 | 15,230 |
| 0.25 | 100 | 0.015 ± 0.012 | 0.0074 | 12,323 |
| 0.5 | 100 | 0.009 ± 0.006 | 0.0059 | 11,956 |
| 1 | 100 | 0.014 ± 0.010 | 0.0059 | 11,936 |
| 0.25 | 30 | 0.017 ± 0.012 | 0.0096 | 11,969 |
| 0.25 | 300 | 0.014 ± 0.012 | 0.0063 | 13,306 |

The intervals overlap, so this is a cautious choice more than a proven one: 0.1 is the
largest margin that lost no more than 0. These 16 positions are also among the 78 above, so
the margin was not checked on positions it wasn't chosen from. The openings are the same
at every margin, as they should be.

**Not built, because there is nothing left for them to gain:**

- *The count limit.* It would save part of the 8%, and only at positions with many similar
  plays.
- *Requiring the same hooks.* It could only lower the 0.0006 lost within a class.

**Not adopted: the margin for every play.** Without the similarity condition, a sim at a
margin of 0.1 lost the same 0.004 with 13,527 rollouts in place of 14,439 (0.25: 0.006 with
11,400 in place of 13,662). That saves 6%, but any two plays that are close would then stop
the sim early, which is a larger change than the reports ask for.

### Stage 5: a minimum of 1

All three stages before it are in every row. No sim stopped on a false certain result.

| Sim | Minimum | Lost | Rollouts |
|---|---|---|---|
| To the threshold | 1 | 0.005 ± 0.005 | 14,309 |
| | 10 | 0.004 ± 0.003 | 14,401 |
| | 50 | 0.005 ± 0.004 | 14,431 |
| | 500 | 0.006 ± 0.006 | 17,427 |
| The same, `-uspread 0` at every position | 1 | 0.007 ± 0.006 | 15,213 |
| | 50 | 0.005 ± 0.004 | 15,074 |
| | 500 | 0.006 ± 0.005 | 17,894 |
| 100 plays, 16 ordinary positions | 1 | 0.002 ± 0.005 | 28,650 |
| | 50 | 0.002 ± 0.005 | 28,346 |
| | 500 | 0.002 ± 0.005 | 63,281 |
| 100 plays, 16 positions with a blank | 1 | 0.001 ± 0.001 | 25,607 |
| | 50 | 0.001 ± 0.001 | 26,262 |
| | 500 | 0.001 ± 0.001 | 60,947 |

A minimum of 1 chooses as well as 500 and costs less, most of all with many plays: a
minimum of 500 for 100 plays is 50,000 rollouts before any can be ruled out.

**At small budgets** it makes no measurable difference either. This is what a minimum of 1
lost beyond a larger one, over all 78 positions, with the 95% interval of the paired
difference:

| Rollouts | Beyond 10 | Beyond 20 | Beyond 50 |
|---|---|---|---|
| 750 | +0.002 ± 0.020 | +0.009 ± 0.037 | +0.007 ± 0.037 |
| 1,500 | +0.006 ± 0.011 | +0.019 ± 0.036 | +0.006 ± 0.035 |
| 3,000 | +0.009 ± 0.022 | −0.007 ± 0.010 | +0.007 ± 0.015 |
| 6,000 | −0.006 ± 0.011 | +0.001 ± 0.007 | −0.001 ± 0.002 |

**With `-rlamc on`**, at a time limit of 15 seconds, which is about 1,400 to 1,800 rollouts:

| Positions | Minimum | Lost |
|---|---|---|
| 16 ordinary, 100 plays, 1 seed | 1 | 0.22 ± 0.21 |
| | 10 | 0.31 ± 0.25 |
| | 50 | 0.65 ± 0.64 |
| 12 far ahead, 15 plays, 4 seeds | 1 | 0.26 ± 0.23 |
| | 50 | 0.11 ± 0.08 |

The two sets point in opposite directions and neither difference is significant: 1 lost
0.42 ± 0.68 less than 50 on the first, and 0.15 ± 0.17 more on the second. Nearly all of the
second comes from 3 positions with several close plays. The plain sims at the same budget
show no such difference with many more positions, so 1 is the default here too. The limit
was also a twelfth of the default 180 seconds. The reference is made of plain rollouts, which
RLAMC's need not agree with.

### The certain margin

The 20 positions far ahead or behind, with the lead made 40 and 80 points larger still, 4
seeds, `-uspread 0` and at most 30,000 rollouts:

| `-certainmargin` | 40 more: stopped early | Rollouts | 80 more: stopped early | Rollouts |
|---|---|---|---|---|
| 0 or 0.1 | 0 of 48 | 30,000 | 0 of 48 | 30,000 |
| **0.5** | 23 of 48 | 22,719 | 33 of 48 | 18,993 |
| 1 | 32 of 48 | 15,556 | 44 of 48 | 10,751 |
| 2 | 43 of 48 | 11,000 | 48 of 48 | 5,496 |

The rows from 0.5 up were measured again once a round between plays that have won all of
their samples was split evenly. Before, all of it went to the challenger, so every such play
needed as many samples as the leader. That took 3% to 6% more rollouts here, where
few of the 15 plays tie exactly. A model of 300 plays that always win needs about 3,000 samples in
place of 430,000.

That is for the player ahead. **A lost game is not cut short:** every play has to be shown
to lose, which takes about 1,400 samples each, so those sims run to their limit at any of
these margins but the largest. Main stopped as soon as the best play had lost all of its
samples.

At the original positions far ahead, where the best play wins 91% to 99.7% of the time, 0,
0.1 and 0.5 made no difference and 1 saved 6%.

### Lopsided games with spread counted

20 positions with a lead or deficit of at least 175 and at most 30 tiles in the bag, 15
plays, the default `-uspread 0.5`, 3 seeds and at most 40,000 rollouts:

| Engine | Ahead: lost | Rollouts | Behind: lost | Rollouts |
|---|---|---|---|---|
| Main, a minimum of 500 | 0.001 ± 0.001 | 22,450 | 0.000 ± 0.000 | 17,957 |
| The full extra sample | 0.001 ± 0.001 | 39,558 | 0.006 ± 0.009 | 35,411 |
| No extra sample | 0.001 ± 0.001 | 18,875 | 0.005 ± 0.009 | 12,422 |
| **One result of one rollout** | 0.001 ± 0.001 | 23,608 | 0.000 ± 0.000 | 19,219 |

The 30 samples the leader needs added 20 to 90 rollouts a sim, on average, at the ordinary
positions with 15 plays.

### Speed and strength

**Speed.** 8 ordinary positions, 100 plays, 60,000 rollouts each with nothing ruled out, 8
threads, best of 3: 11.6 s for main and 11.6 s now. With a blank on the rack, 12.0 s and
12.2 s. An earlier version of stage 4 was 12% slower. Choosing a challenger had become
slower, and threads with nothing to do predict about 85 rounds at a time while holding the
scheduler's lock. What a round's predictions share is now worked out once.

That run had no stopping threshold, so it missed a cost of the lower minimum: with a
threshold, a sim's length was estimated from its minimum, and default sims no longer built the
census or the late-game word map view. The estimate is now 30,000 rollouts, about the median of
8 default sims on CSW21 (300 plays, 2 plies, 14,000 to over 500,000). At those 8 positions, on 5 threads for
at most 6 seconds, the census came back at 3. With 16 tiles in the bag the sim took 3.1 s in place of
3.6 s, with 21 it got 24% more rollouts in the same time, and with 1 it got 6% fewer. The sims that
stopped by themselves did so after exactly the same rollouts. Forcing the census on
saved 10% to 27% at the 5 positions tried, so it could be used more often still.

**Strength.** 200 game pairs of `simquality` (sim against static, 1,000 rollouts, a minimum
of 10): 237.5 of 400 won now and 236.5 on main, by 34.9 ± 13.8 and 36.9 ± 14.0 points a pair.
As planned, this only rules out a serious regression.
