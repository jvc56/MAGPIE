# RLAMC: recursive LAMC

*Last updated 2026-11-30. Branch `lamc-phase1` (PR #956). This file
replaces the earlier progress report and step 2 plan. Commits before the
rename to RLAMC (`-rlamc`, `rlamc.c`, `rlamccr`) use an older name for it.*

## What RLAMC is

The standard sim values a candidate play by rollouts. It plays the
candidate, then a few plies in which each player takes its top play by
static equity, and scores the result. Late in the game the top static play
is often the wrong one, so those rollouts misjudge the candidate.

RLAMC makes the rollout policy a search of its own:

- **Depth 0** is the position being simmed. A LAMC search (Phase 1 of
  `docs/lamc-plan.md`) looks at every legal play. It embeds the plays,
  fits a Gaussian process over the embedding whose prior is linear in
  static equity, and runs rounds that keep the best plays and acquire new
  ones by upper confidence bound. It hands the most promising plays to
  BAI, which simulates them.
- **Depth 1** runs inside each depth 0 rollout. At the plies named (by
  default the opponent's reply and the mover's next play, plies 0 and 1),
  the player on turn chooses its play by a small LAMC search of its own.
  That search's rollouts redraw the other player's rack from the tiles the
  player on turn cannot see, so it decides with the information that player
  really has. Its candidates are compared on common random numbers.

More depths are possible (up to 4, with `-rlamcdepth`), but depth
1 is where it pays. The **decision cache** keys a depth 1 decision by
board, rack, spread and scoreless turns, and seeds it from that key, so a
repeated decision is free. It matters at bag 1-3 (73% of decisions hit at
bag 3); at bag 4-7, RLAMC's range, only 1-13% hit. It saves about 5% of
the time without inference (review 3.23), and with inference 4-8% at bag 5
and 26% at bag 7 (review 5.06). The
**finish and rollout caches** cover depth 1 rollouts that play on to the end
of the game from an empty bag. The default, `-rlamcfinish true`, plays
those, so the two caches are in use; with `-rlamcfinish false` they sit
idle.

With `-sfinish` (on by default), a rollout whose bag empties plays on to the end of the
game and counts the result. Results are the same on any number of threads.

**Where it helps.** Against the standard sim at 50,000 rollouts, RLAMC is
ahead at bag 4–7 (+0.41 win% per position, SE 0.20, 180 positions) at
about 10 times the time per choice. From bag 8 up it gains nothing at 5 to 8
times the time. Bag 1–3 is handled by PEG, not RLAMC. These numbers were
measured (log 57) with `h=1,fin=0`, before the surrogate fix of logs 78–80;
the plan below measures the current defaults again.

## Inputs

Written for a reader who knows main's code but not this branch's. On main a
sim takes the top `-numplays` plays by static equity, BAI spreads `-it`
rollouts across them, each rollout plays the candidate and then `-plies` top
static plays, and the result is scored with the win% table at the spread plus
the leaves kept by the last two plays (the leftover), blended into a utility
by `-uwin`, `-uspread` and `-uspreadscale`. All of that is unchanged except
the scoring of rollouts that empty the bag: `-sfinish` is on by default, so
a standard sim's rollout whose bag is empty at its last ply plays on to the
end of the game and is scored by the game's result (see `-sfinish` below).
Everything below is new on the branch except `-it`, `-plies`, `-numplays` and
`-sbagcycle`, which are described only for how they interact with the new
inputs.

The "Best setting" columns give the best value measured. For `h` and `fin`
that was measured with `h=1,fin=0` before the surrogate fix (logs 78–80);
the defaults `h=5` (Josh's choice, log 81) and `fin=1` (logs 77 and 80) have not
been gated since.

### Terms

| Term | What it is and what it does |
|---|---|
| Depth 0, 1, 2 | Depth 0 is the position the sim is run on. Depth 1 is a decision made inside one of its rollouts: at a rollout ply up to `-rlamcplies`, the player on turn (the *decider*) does not take its top static play but chooses by a search of its own. Depth 2 is a decision inside a depth 1 rollout, and so on |
| Depth 1 rollout | Judges one of the decider's plays in four steps. (1) Redraw: the other player's rack goes back to the bag, the bag is shuffled from the rollout's seed, and the other player draws a new rack, so the other rack comes from exactly the tiles the decider cannot see (no peeking at the depth 0 rollout's actual rack). (2) Play: the decider plays the play being judged. (3) Reply: `h` more plies follow, top static plays or a depth 2 search where a deeper level names the ply. (4) Score: the result is scored for the decider with the sim's utility weights, as the sim scores a rollout: the win% table at the spread plus the last two leaves, blended with the spread alone (since 11-29; before, depth 1 blended with spread plus leaves). An ended game is scored by its result and final spread, as the sim scores one. With `-sfinish` and `fin=1`, one whose bag is empty first plays on to the end of the game |
| Common random numbers | In one depth 1 decision the n-th rollout of every play uses the same seed, so every play meets the same opponent racks and comparisons between plays cancel most of the luck |
| Play embedding | Each legal play as a vector of features (`-lamcfeatures`: score, leave value, tiles played and so on). Continuous features are standardized across the position's plays (minus the mean, divided by the standard deviation); categorical ones, such as move type, are one-hot. Two plays are close when their vectors are close |
| Surrogate | A Gaussian process regression over the embedding: from the mean values of the plays sampled so far it predicts a mean and a standard deviation for every play, sampled or not. Prior: its prior mean is a straight line in static equity, fit by least squares weighted by each sampled mean's precision; the process models what the line misses, so an unsampled play far from every sampled one is predicted by its static equity, and one near sampled plays borrows their deviation from the line. At both depths the line's slope is at least 0: a negative fitted slope is set to 0, which leaves a flat line at the weighted mean (depth 0 since 7987f656). A pass's static equity is its rack's leave value by the KLV, which is 0 with tiles in the bag (the rack is full and the KLV holds leaves of at most 6 tiles, so the pass ties a bingo's empty leave, and its leave feature is 0 too); with the bag empty it is valued as move generation values a play that does not go out: −2 times the rack's face value, minus 10. Noise: each sampled mean's noise is the pooled rollout variance divided by its samples. Fit: each fit picks, by marginal likelihood (`gp_fit_by_likelihood` in `gp.c`, shared by both depths), a length scale (how far in feature space a sample's information reaches) among multiples of a base scale, and a signal variance (how far values may stray from the line) among nine fixed values from 1e-5 to 0.1 (`gp_signal_variances`). Twins: plays with the same embedding row (anagrams or blank designations on the same squares) are one point to the process, which predicts the same for each; at depth 1 each such play's mean is moved by how far its own value lies from the precision-weighted value of the plays at its row, which steers the keep step and acquisition, but only at an empty bag, where rollouts are exact (d1fa3c59, dc84fff1); the final choice there goes by the plays' own exact means (e15e8476): with tiles in the bag the unshrunk offsets rewarded the twin with luckier rollouts and chose worse plays (review 5.01). At depth 0 BAI simulates each candidate afterwards, so twins are left as they are |
| Rounds and pools | A LAMC search gives each play of a pool a few rollouts, fits the surrogate, keeps the best few plays by predicted mean, fills the rest of the pool with the unsampled plays of highest upper confidence bound (predicted mean plus `beta` standard deviations), and repeats. A sampled play keeps its samples for the rest of the search |
| Values | Both depths value plays by the sim's utility: win% blended with spread by `-uwin` and `-uspread` (default weights 1 and 0.5) |

### Command-line options

| Option | What it is and what it does | Default | Best setting |
|---|---|---|---|
| `-rlamc true\|false` | Turns RLAMC on for every sim, with the `-rlamc*` settings below (until 12-02 it took a spec, `-rlamc on` or `key=value` settings). The sim reads it for every sim it runs, including autoplay and the depth 0 search's rollouts; `rsimulate` turns it on for one sim | false | |
| `-rlamc1`, `-rlamc2` | `-rlamc` for one player in autoplay; the `-rlamc*` settings are shared | `-rlamc`'s value | |
| `-sfinish true\|false` | On main a rollout always stops after `-plies` plies. With `-sfinish`, a rollout whose bag is empty at its last ply keeps playing top static plays until the game ends, at most 40 more plies (`SIM_FINISH_MAX_PLIES`), and is scored by the real result: win% 1, 0.5 or 0, the spread part of the utility from the final spread, and no leftover leaves. A game that ends within the rollout's plies is also scored without leftover leaves (721f0aae). A game the 40 plies do not end is scored as usual from where it stopped. Why: with an empty bag the real outcome is cheap to reach, and the win% table and leave values are poor guides by then. It applies to depth 0 rollouts, and to depth 1 rollouts unless their spec says `fin=0` | `true` | `true` |
| `-sfinish1`, `-sfinish2` | `-sfinish` for one player in autoplay | `-sfinish`'s value | |
| `-apstaticbag N` | Autoplay only: while the bag holds more than N tiles, both players play their top static equity play without simulating (checked before the player's play chooser). It makes RLAMC autoplay affordable: games reach the late game quickly, and the sim's cost is spent where RLAMC matters. Both players play statically until then, so game pairs stay paired | 0 (off) | |
| `-it N` (main) | Depth 0 rollouts. Shared: with `-lamc`, the depth 0 search spends up to `-lamcexplore` of them and BAI gets the rest | the sim's | 8,000 (about 100 s per choice on one thread at bag 4–7) |
| `-minplayiterations N` (main) | BAI's per-play minimum before it leaves round robin. With `-rlamc` on and the value not set by the user, 50 instead of the standard sim's 500 (decision 2.8, 11-29): with RLAMC's slow rollouts 500 a play kept BAI in round robin for the whole minute. A value the user sets wins | 500; 50 with `-rlamc` on | 50 |
| `-tlim S` (main) | The sim's time limit. With `-rlamc` on and the value not set by the user, 180 s instead of 60 s (decision 2.8). `-it` keeps the standard sim's default, no cap | 60; 180 with `-rlamc` on | 180 |
| `-plies N` (main) | Plies of a depth 0 rollout. `-rlamcplies` searches only plies below it | the sim's | 5 |
| `-numplays N` (main) | Plays the sim keeps. With `-lamc`, how many plays the depth 0 search hands BAI, unless `-lamcfinal` says otherwise; if the position has no more plays than this, the search is skipped | the sim's | 100 |
| `-sbagcycle` (main) | Bag cycling, for depth 0 rollouts only. The depth 0 search's own rollouts and depth 1 never cycle | `true` | either (no measurable effect) |

The harness runs above also used `-scond none -tlim 0 -minplayiterations 10`.

### The depth 0 search (`-lamc*`)

Defaults are in `src/def/lamc_defs.h`.

| Option | What it is and what it does | Default | Best setting |
|---|---|---|---|
| `-lamc true\|false` | Turns on the depth 0 LAMC search. When it runs: the bag must hold 1 to `-lamcmaxbag` tiles; it then runs before BAI and replaces the sim's candidate list (normally the top `-numplays` plays by static equity) with the plays it picks. Its rollouts are the sim's own, with every sim setting, given round-robin to each round's pool. Afterwards BAI simulates the picks with what is left: rollouts, `-it` minus the search's but at least the picks times `-minplayiterations`; time, `-tlim` minus the search's but at least 0.01 s (`SIM_LAMC_MIN_TIME_LEFT`). BAI starts from zero with a different seed (the sim's seed XOR `SIM_LAMC_SEED_SALT`); the search's own samples only choose the plays. Plays the sim protects from pruning (those `snoprune` names, and `analyze`'s actual play) are always handed on to BAI after the search, added if the search left them out, and never pruned; so are plays added with `addmoves`, on top of the plays the search hands on | `false` | `true` |
| `-lamc1`, `-lamc2` | `-lamc` for one player in autoplay | `-lamc`'s value | |
| `-lamcmaxbag N` | The search runs only when the bag holds at most N tiles (the real bag, not counting an unknown opponent rack, since review 3.03), never with an empty bag; 1000 or more means always. Phase 1's replays had suggested 20 (gains at 20 tiles or fewer, nothing or losses above), with a narrower search; the search over every play was found best at any bag | 1000 (always) | 1000 (always) |
| `-lamcuniverse N` | The most plays the search considers: the move list holds the best N by static equity. 100000 is every legal play | 100000 (every play) | 100000 (every play) |
| `-lamcpool N` | Plays sampled in each round | 16 | 16 |
| `-lamcseed N` | How the first pool is chosen: its first N plays are the top N by static equity; the rest come by farthest-point sampling over the embedding (each next play the one farthest from every play chosen so far, distances scaled by the length scale), so the pool covers the space instead of crowding around the static favourites | 12 | 12 |
| `-lamcshallow N` | Samples each pool play gets per round. With bag cycling, one sample is a full cycle of rotations | 4 | 4 |
| `-lamckeep K` | After each round's fit, the K sampled plays with the best predicted mean stay in the next pool; the other slots go to the unsampled plays of highest upper confidence bound (`-lamcbeta`) | 4 | 4 |
| `-lamcrounds N` | The most rounds before refinement; with `-lamcrefine` the search then refines until its share is spent | 12 | 12 |
| `-lamcstable N` | The rounds stop once the top `-lamckeep` plays by predicted mean stay the same set for N rounds in a row; with `-lamcrefine` the search then refines until its share is spent | 3 | 3 |
| `-lamcexplore S` | The search's share of `-it` and `-tlim`. It stops before a round when less than half a round's cost is left of its rollout share, and a round never takes more than what is left (a round cut short gives every pool play as many samples as fit), so BAI always keeps the rest | 0.3 | 0.3 |
| `-lamcevaluated N` | The most distinct plays one search samples, the surrogate's capacity. Once it is full the rounds end, and refinement (which resamples evaluated plays) takes over | 128 | 128 |
| `-lamcfinal N` | How many plays the search hands BAI; 0 means `-numplays` | 0 | 0 |
| `-lamcfinalstatic N` | The handoff always includes the top N plays by static equity, so the plays a sim without LAMC would have simulated first stay in; it is filled with the best plays by predicted mean. With `-numplays` at most N every place is reserved, so the search is skipped and the sim runs as with `-lamc false` | 10 | 10 |
| `-lamcrefine true\|false` | Once the search's rounds end (round limit, stability stop or surrogate capacity) with rollouts left in its `-lamcexplore` share, it spends them in more rounds of `-lamcshallow` rollouts for the `-lamcpool` plays whose predicted means are fewest standard deviations from the cut (the predicted mean of the last play that would be handed on). A play not yet sampled joins only while the surrogate has room. Without it the search typically spends a few hundred of the thousands of rollouts it may use, at 4 rollouts a play, so a play's place in or out of the handoff turns on a handful of rollouts, and strong plays that static equity ranks low, such as exchanges, are missed (log 78). It costs about 10% more time per choice (log 79); on by default since log 80, not gated | `true` | `true` (not gated) |
| `-lamctwins true\|false` (Phase B screen 1.3; on since the bag 4-7 head-to-head) | Each round's new plays take at most one play per embedding row (the best by static equity) and none at a sampled play's row; twins left out keep the shared prediction. Refinement is unchanged. At 60822 (bag 5, `-it 3000`, no refinement), 14 of the 112 plays the rounds added were twins without it, none with it | `true` | |
| `-lamcbeta B` | Weight of the standard deviation in the upper confidence bound. Higher favours plays the surrogate is unsure of; lower favours plays it already predicts well | 1.0 | 1.0 |
| `-lamclength L` | Base length scale, in standard deviations of each feature column. Each fit takes the pair of highest marginal likelihood from 0.5, 1, 2 or 4 times L (`LAMC_NUM_LENGTH_SCALE_MULTIPLES`) and nine fixed signal variances from 1e-5 to 0.1 (`gp_signal_variances` in `gp.c`) | 1.5 | 1.5 |
| `-lamcfeatures <list>` | The embedding's features. `score`: points scored. `leave`: the leave's value from the KLV. `equity`: static equity (a pass's as in Surrogate, above), left out by default because the prior already uses it. `tiles`: tiles placed, or tiles exchanged for an exchange. `type`: one-hot, placement, exchange or pass. `bagafter`: tiles left in the bag after the play, counted from the real bag (without the tiles of an unknown opponent rack), and 0 for a play that empties it. `leaveshape`: vowels, consonants and blanks in the leave. `leavedups`: duplicate letters in the leave. `location`: mean row and mean column of the placed tiles (the board's center for an exchange or pass). `direction`: one-hot, horizontal or vertical. `premium`: open triple-word and double-word squares in reach, counted separately, where in reach means in the same row or column as a placed tile, within 7 squares, leaving out the premium squares the play covers. `perimeter`: empty squares next to the placed tiles, a measure of how much the play opens the board. Depth 1 always uses the default set | `score,leave,tiles,type,bagafter,leaveshape,location,direction,premium,perimeter` | the default |

### The `-rlamc` options

`-rlamc true` turns RLAMC on; each setting is an option of its own, shared by
both players (`-rlamc1` and `-rlamc2` turn it on per player). `-rlamcdepth N`
(1 to 4, default 1) sets the levels of recursive search: a level's recursive
rollouts choose plays at its plies by a search of the next level. Each
setting takes one value per level, comma-separated, and a level without one
takes the level before it's, so a single value sets every level. For example
`-rlamcdepth 2 -rlamcplies 1,0 -rlamcsearch lamc,topk -rlamck 6,2` searches
plies 0 and 1 of the sim's rollouts by LAMC, and the reply in each of those
searches' rollouts by the top 2 static plays. More values than levels are
refused. Until 12-02 `-rlamc` took a spec of `key=value` settings with `/`
between levels, which is refused now (row 126). The fields are in
`src/ent/rlamc_args.h` (`RlamcSettings`, a level's settings, and
`RlamcArgs`); they load in `config_load_rlamc` in `src/impl/config.c`.

For users: `-rlamcplies`, `-rlamcpeg` and `-rlamccache`. The rest are for
development.

| Option | Was | Field | What it is and what it does | Default |
|---|---|---|---|---|
| `-rlamcdepth N` | levels joined by `/` | `depth` | Levels of recursive search; every setting below takes a value per level. A third level gained +0.13 (SE 0.09) at bag 2 for 2.8 times the cost, and was not adopted | 1 |
| `-rlamcplies N` | `plies` | `last_ply` | The last rollout ply searched, from ply 0, the opponent's reply; ply 1 is the mover's next play, and so on. 0 to 31. Once a rollout's bag holds `RLAMC_LOW_BAG` (1) tiles or fewer, every ply and the finish are searched, for both players. 2 was the default from 11-30 to 12-02 (the bag 4-7 head-to-head of 11-29/11-30: +0.12, SE 0.22, and +0.76, SE 0.46, in two batches of 60 at equal time) | 1 |
| `-rlamcpeg true\|false` | `peg` | `pre_endgame` | With 1 or 2 tiles in the bag, the reply to the candidate (rollout ply 0) is the play with the best mean win% over every way the unseen tiles could lie between the bag and the other rack, each played out by static plays (every play exact at bag 1; at bag 2 a screen and 48 finalists); the player never sees the other rack. Only in sims that start with `RLAMC_PEG_MIN_ROOT_BAG` (7) or more tiles in the bag. On AEELLNT the default sim then exchanges (rows 114-125) | true |
| `-rlamccache true\|false` | `dcache` | `decision_cache` | The decision cache: a decision is a function of the board, the decider's rack, which player decides, the spread and the scoreless turns; its rollouts are seeded from that key and the sim's seed, so a decision met again is identical and read from the cache (16,384 slots per thread). It saves 4-8% of the time at bag 5 and 26% at bag 7, but rollouts that reach the same key share one search's error (at 60822 a play's win% varied 4.0 times the claimed standard error, 1.2 without the cache) | true |
| `-rlamcsearch lamc\|topk` | `lamc` | `lamc_search` | lamc: a LAMC search over every legal play, a first pool of `-rlamcpool` plays (`RLAMC_STATIC_SEEDS` by static equity, the rest farthest-point picks), `-rlamcrounds` rounds of `-rlamcsamples` rollouts each, keeping `RLAMC_KEEP` between rounds and adding plays of highest upper confidence bound; the best by predicted mean (at an empty bag by own mean, then exact; 1 rollout a play and a pool of 16 there). topk: the best `-rlamck` plays by static equity within `-rlamcmargin` points, `-rlamcsamples` rounds of one rollout each, the highest mean; the tests' cheap, exact baseline | lamc |
| `-rlamcsamples N` | `m` | `num_samples` | Rollouts each play gets per round (LAMC), or rounds (top-k). 4 beat 8 (+1.06, SE 0.39, at bag 4-7); 2 was worse (-0.41) | 4 |
| `-rlamchorizon N` | `h` | `horizon_plies` | Static plies a recursive rollout plays after the judged play. 5 is Josh's choice (log 81), not gated since the surrogate fix | 5 |
| `-rlamcfinish true\|false` | `fin` | `skip_finish` (negated) | With `-sfinish`, whether recursive rollouts play the game out from an empty bag. Not gated since the surrogate fix | true |
| `-rlamcpool N` | `pool` | `pool_size` | LAMC: plays in each round's pool. Set by hand | 8 |
| `-rlamcrounds N` | `rounds` | `rounds` | LAMC: rounds; all run. Set by hand; 2 had no effect | 3 |
| `-rlamck N` | `k` | `num_candidates` | Top-k: the most candidates. Set by hand | 6 |
| `-rlamcmargin N` | `margin` | `margin` | Top-k: candidates within this many points of static equity of the best. Set by hand | 30 |

Dropped settings: `pair`, `twin`, `ls4`, `dcache=2`, `dyn`, `step`, `stop`, `cycle` (11-29); `minbag`, `lowbag`, `eg`, `egply` and the `peg` tuning keys (row 121); `alloc`, `z`, `share`, `keep`, `seeds`, `beta`, `ebm`, `ebpool` (row 122, the last five now constants); `switch` and `universe` (row 123).

### Still to tune

Settings and constants set by hand, or last measured under conditions that
no longer hold. Each is a candidate for a head-to-head at equal time
(continuation regret with the PEG judge, bag 4-7 first, where RLAMC pays).

| Setting | Now | Why it is open | Evidence so far |
|---|---|---|---|
| `-rlamchorizon`, `-rlamcfinish` | 5, true | Chosen without a test (Josh, logs 77 and 81). The last measurements predate the surrogate fix and favoured `h=1,fin=0` | Before the fix: `fin=0` +0.66 (SE 0.25) at bag 8-19 at equal time; `h=2` no better than `h=1`. After it, two of Nigel's positions were mixed |
| `-rlamcsamples`, `-rlamcrounds`, `-rlamcpool` | 4, 3, 8 | The search's budget (96 rollouts over 18 plays), set by hand. `m=4` beat 8 before the surrogate fix | Single-decision screens: `rounds=4` +0.91 (SE 0.56) at bag 5 and +0.29 (0.24) at bag 7 at 1.3x; `m=6` +1.09 (0.53) and +0.05 at 1.4-1.7x. Never run head-to-head |
| `-rlamcplies` | 1 (2 until 12-02) | Small, noisy gains for 2 over 1 at bag 4-7; on AEELLNT 1 is closer to the PEG judge | Bag 4-7: +0.28 win% (SE 0.66), +2.1 spread (1.1) at 1.18x. AEELLNT: `0+1` 10.3, `0+1+2` 15.9 |
| `-rlamccache` | true | Saves time but makes the sim's standard errors too small where rollouts share decisions | Variance 4.0x the claimed against 1.2x without it, at 60822. Caching only empty-bag decisions was a wash in the stack |
| `-rlamcpeg` | true, in sims starting with 7 or more in the bag | On by default with little evidence beyond AEELLNT; costly at bag 4-6, where it is off | AEELLNT: the default sim moves from ALLEE to exch EELLNT (row 125); 0 of 12 choices changed at bag 7-8 (1.15x), 1 of 12 at bag 4-7 (3.3x). `RLAMC_PEG_MIN_ROOT_BAG` (7) itself is untested beyond those two batches |
| `RLAMC_KEEP`, `RLAMC_STATIC_SEEDS` | 3, 3 | Set by hand, scaled down from depth 0 | `seeds=8` made no difference |
| `RLAMC_UCB_BETA` | 1.0 | Never tuned at depth 1; it picks which plays join the pool, not the choice | Depth 0's beta 1 and 2 did alike |
| `RLAMC_EMPTY_BAG_SAMPLES`, `RLAMC_EMPTY_BAG_POOL_SIZE` | 1, 16 | Exact at the decision level, a wash in the head-to-head | +2.5 win% (SE 0.9) a decision on 171 empty-bag positions; +0.06 (0.26) head-to-head at 2x the time, with `dcache=2`. A pool of 32 looks at 90 plays at about 6.8x a decision |
| `RLAMC_LENGTH_SCALE` | 1.5 | Set by hand; each fit chooses 0.5, 1 or 2 times it | Choosing 4 times as well (`ls4`) was picked at 2 of 64 seeds of one position |
| `RLAMC_LOW_BAG` | 1 | Josh's choice to stop exploitation near the end | 1 to 4 and 7 the same on AEELLNT; level with `0+1+2` at bag 4-7 at 1.11x its time |
| `RLAMC_PEG_SCREEN`, `RLAMC_PEG_FINAL` | 8, 48 (bag 2; every play exact at bag 1) | Measured on one position and six racks, then 100 greedy-game positions (16 finalists missed the exact best in 15, 48 in 3; RLAMC_REVIEW.md L2.2.1) | 8/16 and 4/8 both 0.84-0.85 on AEELLNT; 8/16 missed slightly on 2 of the 6 racks |
| Depth 0 with RLAMC: `-lamcevaluated`, `-lamcrounds`, `-minplayiterations`, `-tlim` | 256, 24, 50, 180 s | Chosen in screens with RLAMC's rollouts, not head-to-head on their own | 256 plays handed on the best play at 77 of 80 positions against 75; 50 lets BAI leave round robin |

### Constants

Compile-time values; changing one needs a rebuild. An `-rlamc*` value beyond
one of the `RLAMC_MAX_*` limits is refused with an error.

| Constant | Value | What it is and what it does |
|---|---|---|
| `RLAMC_MAX_DEPTH` | 4 | The largest `-rlamcdepth` |
| `RLAMC_MAX_PLY_INDEX` | 31 | The largest `-rlamcplies`; plies at or past it never search |
| `RLAMC_MAX_CANDIDATES` | 64 | The largest `-rlamck` |
| `RLAMC_MAX_MARGIN` | 1000 | The largest `-rlamcmargin` |
| `RLAMC_MAX_SAMPLES` | 4096 | The largest `-rlamcsamples` |
| `RLAMC_MAX_PLIES` | 16 | The largest `-rlamchorizon` |
| `RLAMC_MAX_UNIVERSE` | 5000 | The LAMC search's play list: every play in practice |
| `RLAMC_MAX_POOL_SIZE` | 64 | The largest `-rlamcpool` |
| `RLAMC_MAX_ROUNDS` | 32 | The largest `-rlamcrounds` |
| `RLAMC_MAX_EVALUATED` | 256 | Most distinct plays one depth 1 LAMC search can sample, the surrogate's capacity; the defaults sample 18 |
| `RLAMC_MAX_COLUMNS` | 64 | Most embedding columns a depth 1 search holds; the default features use 17, and exceeding it is a fatal error |
| `RLAMC_DEFAULT_LAST_PLY` | 1 | Default of `-rlamcplies`: plies 0 and 1 |
| `RLAMC_DEFAULT_CANDIDATES`, `_SAMPLES`, `_PLIES`, `_MARGIN` | 6, 4, 5, 30 | Defaults of `-rlamck`, `-rlamcsamples`, `-rlamchorizon`, `-rlamcmargin`. `-rlamcsearch` defaults to lamc and `-rlamccache`, `-rlamcfinish` and `-rlamcpeg` to true in `rlamc_settings_set_defaults` |
| `RLAMC_DEFAULT_POOL_SIZE`, `_ROUNDS` | 8, 3 | Defaults of `-rlamcpool` and `-rlamcrounds` |
| `RLAMC_KEEP`, `RLAMC_STATIC_SEEDS` | 3, 3 | The LAMC search's plays kept between rounds, and the plays of its first pool taken by static equity (the keys `keep` and `seeds` until 12-02) |
| `RLAMC_UCB_BETA` | 1.0 | The weight of the standard deviation in the upper confidence bound that picks new pool plays (the key `beta` until 12-02) |
| `RLAMC_EMPTY_BAG_SAMPLES`, `RLAMC_EMPTY_BAG_POOL_SIZE` | 1, 16 | At an empty bag the LAMC search's rollouts a play a round and pool, in place of `m` and `pool`: 42 plays for 96 rollouts (the keys `ebm` and `ebpool` until 12-02) |
| `RLAMC_LOW_BAG` | 1 | Once a rollout's bag holds this many tiles or fewer, the first depth searches every ply and the finish for both players (the key `lowbag` until 12-02) |
| `RLAMC_PEG_BAG`, `RLAMC_PEG_MIN_ROOT_BAG`, `RLAMC_PEG_MAX_CANDIDATES`, `RLAMC_PEG_SCREEN`, `RLAMC_PEG_FINAL`, `RLAMC_PEG_CACHE_BITS` | 2, 7, 1024, 8, 48, 14 | The pre-endgame rule (`peg`): the bags it plays at (1 to 2), the fewest tiles a sim's bag must hold at the start for it to play at all, its move list's capacity (every play), its screen (every play on every 8th scenario, then the best 16 on all), and its cache of chosen plays |
| `RLAMC_CACHE_BITS` | 14 | The decision cache's 2^14 slots per thread, one per key, overwritten on a miss |
| `RLAMC_FINISH_CACHE_BITS`, `RLAMC_ROLLOUT_CACHE_BITS` | 16, 16 | Log2 of the entries of two caches that serve only depth 1 rollouts that play to the end (`fin=1` with `-sfinish`, the defaults); idle with `fin=0`, they matter most at bag 1–3. Finish cache: a static finish from an empty bag depends only on the board, the rack on turn, which player is on turn and the scoreless turns, so it keeps the points each player scored. Rollout cache: a whole depth 1 rollout from an empty bag whose plays are all static depends only on that, the mover's spread and the leave value of the play judged, so it keeps the rollout's utility |
| `RLAMC_FINISH_MAX_PLIES`, `RLAMC_FINISH_PLY` | 40, 1000 | The most static plies a depth 1 finish plays, and the ply number it reports to the census rollout code; 1000 is past any ply the census serves, so the census does not steer those plies |
| `RLAMC_LENGTH_SCALE` | 1.5 | Depth 1's base length scale, in standard deviations of each embedding column, the counterpart of `-lamclength`; each fit picks among 0.5, 1 and 2 times it (`rlamc_length_multiples`), where depth 0 picks among 0.5, 1, 2 and 4 times `-lamclength` |
| `LAMC_MIN_ROLLOUT_VARIANCE`, `LAMC_DEFAULT_ROLLOUT_VARIANCE` (`lamc_defs.h`) | 1e-4, 0.1 | Both depths' surrogates: the floor on rollout variance, and the rollout variance assumed before any play has two samples |
| `GP_NUM_SIGNAL_VARIANCES` | 9 | Both depths' fits choose the signal variance by marginal likelihood among these fixed values, `gp_signal_variances` in `gp.c`: 1e-5, 3e-5, 1e-4, 3e-4, 1e-3, 3e-3, 0.01, 0.03 and 0.1 (standard deviations of 0.3 to 32 win% points; logs 79 and 80) |
| `LAMC_MIN_COLUMN_STDEV` (`lamc_defs.h`) | 1e-9 | Both depths: an embedding column (or static equity) whose standard deviation across the plays is below this is set to zero. Depth 0 standardizes in two passes, depth 1 in one (`lamc_standardize_t`); not yet unified |
| `RLAMC_BOUND_SLACK` | 1e-9 | Relative slack in a shortcut that skips unsampled plays whose upper confidence bound cannot make the pool, allowing for rounding in sums taken in a different order |
| `SIM_FINISH_MAX_PLIES` | 40 | The most plies a depth 0 finish (`-sfinish`) plays |
| `SIM_LAMC_SEED_SALT` | `0x9E3779B97F4A7C15` | XORed into the sim's seed for BAI after a depth 0 search, so BAI's rollouts are independent of the search's |
| `SIM_LAMC_MIN_TIME_LEFT` | 0.01 s | The least time BAI is left after a depth 0 search |
| `LAMC_MAX_POOL_SIZE`, `_KEEP`, `_SHALLOW_SAMPLES`, `_ROUNDS`, `_UNIVERSE`, `_EVALUATED`, `_BAG` | 256, 64, 1000, 1000, 100000, 2048, 1000 | The depth 0 search's limits on `-lamcpool`, `-lamckeep`, `-lamcshallow`, `-lamcrounds`, `-lamcuniverse`, `-lamcevaluated` and `-lamcmaxbag` (where 1000 means always) |
| `LAMC_UNLIMITED_SAMPLES` | 10^9 | An `-it` above this counts as no limit for the depth 0 search's share |
| `PLAY_FEATURE_PREMIUM_REACH` | 7 (`RACK_SIZE`) | How far along a row or column the `premium` feature looks for premium squares |

## Recommended defaults

### One setting for every bag from 4 up

`-lamc true -rlamc true` (written `-rlamc on` before 12-02), at 8,000 depth 0 rollouts. The other `-lamc*`
options and `-sfinish` now default to the recommended values
(`-lamcmaxbag 1000 -lamcuniverse 100000 -lamcrefine true
-sfinish true`), so only `-lamc` and `-rlamc`, off by default, need setting.
`-rlamc true` takes the defaults of the table above
(the empty-bag pool of 16 since 11-30, f3138f1b, a constant since 12-02;
plies 0 to 2 from 11-30 to 12-02), and with it on `-lamcevaluated` and `-lamcrounds`
default to 256 and 24 and `-lamctwins` is on; see "Strength across bag
stages: results" below. The paragraph that follows predates that. The best setting
measured, on 11-24, was `h=1,fin=0`, but that was before the surrogate fix
(logs 78–80); `fin=1` (logs 77 and 80), `h=5` (Josh's choice, log 81) and
`-lamcrefine` on (log 80) have not been gated since. The plan below
measures them.

Every change was tested at bag 4–7 and at bag 8–19 (log entries 7–56). None
had a different winner at the two stages, so there is no case for settings
by stage:

| Change | Bag 4–7 | Bag 8–19 |
|---|---|---|
| `m=4` instead of 8, time to depth 0 | +1.06 (SE 0.39) | +0.44 (SE 0.26) |
| `fin=0`, time to depth 0 | +0.25 (SE 0.14), and faster | +0.66 (SE 0.25) |
| `m=2` | −0.41 (SE 0.43) | |
| 4 times the information per depth 1 decision | +0.04 (SE 0.13) | −0.05 (SE 0.13) |

These were neutral wherever they were tested: `rounds=2`, `stop=1`,
`plies=0`, `h=2`, `cycle=1`, `cv=8`, `switch=0.02`, `seeds=8`, BAI over 40
plays, `-plies 10`, depth 0 without finishes, `pair=1`, `dyn=1`, and
`-poolshift 1`.

### When to use RLAMC instead of the standard sim

**Proposal: RLAMC when the bag holds 4 to 7 tiles, the standard sim from 8
up, PEG at 1 to 3.** Evidence (log 57 and 58):

| Bag | Positions | RLAMC − standard sim, win% (SE) | Time per choice, RLAMC vs standard sim |
|---|---|---|---|
| 4–7 | 180 | **+0.41 (0.20)** | 108 s vs 11 s |
| 8–11 | 60 | −0.29 (0.24) | 136 s vs 16 s |
| 12–15 | 60 | +0.12 (0.15) | 117 s vs 19 s |
| 16–19 | 60 | +0.06 (0.29) | 112 s vs 22 s |
| 20–27 | 60 | −0.58 (0.37) | 109 s vs 22 s |
| 28–40 | 60 | +0.07 (0.43) | 115 s vs 21 s |

- **A gradual switch-off buys nothing.** Depth 1 gated by the rollout's own
  bag (`maxbag=7`) is no different from the standard sim at bag 8–11 (+0.12,
  SE 0.18) and 12–15 (+0.02, SE 0.16), at 3 to 8 times its time. At the
  boundary neither side is measurably better, so a sharp cutoff there costs
  no strength.
- **The standard sim's closeness does not predict the gain.** At bag 4–7
  the large wins (+5 to +15 win%) came where the standard sim's top two
  plays were 0.2 to 6 win% apart. There it is confident and wrong, because
  its rollouts stop short of the end of the game. Skipping close decisions
  would discard those wins. Only a gap of 8 or more never changed the choice
  (9% of positions), which could save about 9% of the time.
- **Implementation:** one option for the most tiles in the bag at which the
  sim uses RLAMC (default 7), checked where the sim picks its path, so the
  path with RLAMC off is unchanged.
- **Not yet known:** whether bag 4–7 still gains under a short time limit.
  The gain is about 2.1 SE; another 180 positions would settle it.

## Strength across bag stages: plan (11-26)

**Question.** Since the table above was measured, the search fixes
(608bc453: both searches choose their signal variance by likelihood,
`-lamcrefine` on) and new defaults (`-sfinish` on, the LAMC search over
every play, `h=5`, `fin=1`) are in, and inference is on in the CLI. At each
bag stage, how much win% does RLAMC gain or lose against the standard sim,
and at what time? The table above used `h=1,fin=0`, the collapsed
surrogates and no inference, so it no longer answers this.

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
(standard sim continuations at 2 plies and 600 rollouts, endgame at an empty
bag). A position's score is B's win% minus A's; positions where the choices
agree score 0 and count.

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
   the bag limit for the option that switches the sim to RLAMC (proposed
   above at 7).

Game pairs are not the measure here: at about 3 minutes a move for B, a
thousand game pairs would take weeks.

## Strength across bag stages: results (11-30)

Part 8's measure, run as planned above with Josh's changes: continuation
regret with a random-rack judge (the stopping rule) and an actual-rack
judge (about three times as noisy, reported only), batches of 60
positions, a stage stopping once its 95% interval excludes 0 or lies within
±0.6 win%, or at 180 positions, and the next stage running only if the one
before was decisive. A is the standard sim (`-it 50000
-minplayiterations 10 -lamc false -sfinish false -rlamc off`).

| Bag | Positions | RLAMC | RLAMC − A, win% (SE), 95% | Seconds per choice, RLAMC vs A |
|---|---|---|---|---|
| 4–7 | 180 | the defaults before 11-30, `-it 25000` | **+0.75 (0.34)**, +0.08 to +1.43 | 507 vs 14 |
| 8–11 | 180 | the final RLAMC, `-it 20000` | +0.21 (0.17), −0.11 to +0.54 | 1,188 vs 20 |
| 12–15, 16–20 | not run | | bag 8–11 was not decisive | |

The final RLAMC is the defaults of 11-30 (plies 0 to 2, `-lamcevaluated 256
-lamcrounds 24`, `-lamctwins`) without pool 16, which joined after bag
8–11 started; RLAMC reaches an empty bag only at the low end of 8–11. At
bag 4–7 the final settings were measured against the older defaults
instead: C2 (the same settings without `-lamctwins`) was +0.12 (0.22) and
+0.76 (0.46) against them in two batches at equal time (logs 99 and 100).

So RLAMC is worth its time at bag 4–7 and is not shown to be stronger from
bag 8. That backs the proposal above: RLAMC at 4–7, the standard sim from 8.

## Status and history

**Goal.** RLAMC should beat the standard sim (MAGPIE) decisively,
then become fast enough to win at equal time.

**Order of work** (set by Josh on 11-21):

1. **Prove RLAMC clearly stronger than the standard sim**, over many
   positions, against PEG and by continuation regret. Single positions
   (such as Nigel's exchange) are set aside for now.
2. **Make it faster, unconditionally,** whatever its equal-time result. The
   learned rack similarity (plan sections 2d and 2e) belongs to this step:
   it should give more information per rollout, so a search becomes
   confident, and stops, sooner. Each change is judged by the rollouts and
   seconds needed for the same decision quality.
3. **CI checks** (cppcheck, clang-tidy, BOARD_DIM=21, Windows) at the very
   end.

**Step 1: the bag 12–19 loss was a bug, now fixed.** Josh's rule: RLAMC
runs sims inside sims, so with enough time it cannot be weaker than the standard
sim; a loss means too little time or a bug. Here it was a bug, in the
Phase 1 root search over every play, not in RLAMC (details below).
Fixed in a45fd0a4; every run that used the root search is being redone.
With the fix, RLAMC is clearly stronger at bag 4–7 (+0.84 win%
points per position, about 2.9 SE) and slightly ahead at bag 8–20 (+0.21,
about 1.8 SE), and ahead of finishing alone at bag 2 against PEG (+0.43,
about 2.5 SE, and +0.38 against 4x the rollouts). At bag 12–19, 4x the
rollouts does not change the picture: no difference (below). Step 1 is
done; step 2 (faster and stronger) started 11-23 01:45. Plan:
this file (step 2 plan).

**New rule (Josh, 11-23):** each part takes only as long as it needs to
reach its conclusion confidently, no more. Runs stop as soon as the
answer is clear (stopping rules in the plan).

**Bag 12–19 at 4x rollouts: no difference; stopped at 34 of 120.** The
standard sim vs the depth 0 search over every play plus recursive LAMC,
both at 40,000 rollouts, true CSW24 with WMP, WIT and RIT, continuation
regret (256 continuations):

| Positions | Chose differently | Win% points per position (SE) | 95% interval |
|---|---|---|---|
| 34 | 9 | −0.07 (0.13) | −0.33 to +0.19 |

- A gain above about 0.2 points is ruled out, which is what the run was
  to settle, so it was stopped under the new rule instead of spending
  7.5 more hours narrowing "no difference". At 10,000 rollouts (CSW21)
  bag 12–15 was −0.11 (0.15) and 16–19 +0.32 (0.22): consistent.
- Recursive LAMC took about 2,300 s of one thread per position, the
  standard sim about 18 s: about 125 times as long. Closing that is step 2.

The midgame run (bag 30–80) is set aside.

**Lost run (Sat).** The bag-2 PEG run crashed at 18:41 after 215 of 500
positions: two settings chose 14F QiN and 14F QiNS, and the harness matched
listed plays by substring, so QiN was never sent to PEG. Fixed in
3e0b5825; the rerun reuses the cached verdicts.

**Lexicon: every harness run so far was CSW21, not CSW24.** Found 11-22
at 22:40. The harness loaded an empty board whose CGP carries `-lex
CSW21`, which replaced the lexicon each config was given. So the runs below
labeled CSW24 played and were judged (PEG and continuations alike) in CSW21.
Both sides of every comparison used the same lexicon, so the conclusions
stand; only the label was wrong. Fixed in bd2dc29b, which also loads the
WIT and RIT in every harness config. The bag 12–19 run at 4x was restarted
in true CSW24 (it had done 22 of 120 positions in CSW21).

## Step 2: faster and stronger (started 11-23 01:45)

Plan and full log: this file (step 2 plan). Terms: depth 0 is the
position being simmed (LAMC picks the plays BAI simulates); depth 1 is the
LAMC run that picks each of the next two plays inside a depth 0 rollout.

**Benchmark:** 10 positions each at bag 2, 4–7, 8–19 (CSW24, 3,000
rollouts); a hash of the choices checks that a speedup is exact. Baseline:
69.7 / 134.3 / 146.2 s per choice (one thread each). The opponent's reply
inside depth 1 rollouts is over half the time; the fixed cost of a depth 1
decision (all-plays generation, GP, features) about 28%.

**Exact speedups so far** (same choices on all 30 positions; pinned A/B
timing):

| Change | Time |
|---|---|
| GP: predict only plays that can be picked (a bound prunes the rest) | −10.7% |
| PGO trained on recursive LAMC work (clang-18) | −7.2% |
| Premium-access feature by bit masks | −2.4% |
| Stop checks scan only plays that can pass (matters only with `stop`) | small |
| Finish cache: the static playout to the end from an empty bag, by position | −25% at bag 2, −13% at 4–7, −2% at 8–19 |
| Rollout cache: a rollout that is all static plays from an empty bag, by position (every sample of such a play is the same) | a further −44% at bag 2, −13% at 4–7, −3% at 8–19 |
| **Together** | **about −23% at bag 8–19, about −40% at bag 4–7, about −65% at bag 2** |

**Built, off by default, being tested for strength at equal time:**
- `pair=1` (F2): model the luck that common seeds share, so the GP sees
  much less noise.
- `dyn=1,step=s` (F1, Josh's idea): plays enter and leave the pool after
  every few rollouts instead of fixed rounds; a clearly beaten play leaves
  at once and the best untried play takes its place.
**Approximate changes kept:**

| Change | Result (bag 4–7, head to head) |
|---|---|
| F7: depth 1 decisions take 4 samples per pool play instead of 8 (96 rollouts, not 192); the saved time goes to depth 0 (5,400 rollouts, not 3,000) | **+1.06 win% (SE 0.39), CI +0.29 to +1.83**, 139 positions, and 8% less time |
| The same at bag 8–19 | **+0.44 (SE 0.26)**, CI −0.08 to +0.96, 92 positions, and 5% less time |

New best setting: `-it 5400 ... -rlamc plies=0+1,lamc=1,dcache=1,m=4`.

**Tried at equal time and dropped** (bag 4–7, head to head; each changed
the result at fewer than 10 of 60 positions, none ahead):

| Change | B − A (SE) |
|---|---|
| F2 `pair=1`: model the luck common seeds share | −0.16 (0.21) |
| F1 `dyn=1,pair=1`: pools that change after every 2 rollouts (Josh's idea) | −0.16 (0.25) |
| m=2 at depth 1, 9,000 rollouts at depth 0 | −0.41 (0.43) |
| Early stop at depth 1 (`stop=1`, 27% faster), 7,400 rollouts | +0.03 (0.26) |
| Depth 1 at rollout ply 0 only, 8,500 rollouts | −0.35 (0.40) |
| BAI over 40 candidates instead of 100 | −0.18 (0.21) |

With 4 rollouts a play per round, a depth 1 pool is already short-lived,
which leaves dynamic pools little to add. Only more depth 0 rollouts have
helped so far, so exact speedups of depth 1 should turn straight into
strength.

Bag cycling at depth 0 (`-sbagcycle`): results differ at only 6 of 60
positions, −0.10 (0.16); dropped. Bag cycling at depth 1 (`cycle=1`, same
cost): +0.07 (0.11) over 363 positions, 95% −0.15 to +0.29; left off.

**Depth 1 without static finishes (`fin=0`)** is stronger at equal time.
The finishes are 42% of a choice at bag 8–19, and skipping them buys 8,500
depth 0 rollouts there in the time of 5,400: **+0.66 win% (SE 0.25), 95%
+0.16 to +1.16**, 91 positions. At bag 4–7, 6,800 rollouts with `fin=0`
against 5,400: +0.25 (0.14) over 400 positions, in 0.85 of the time. **New
best: `m=4,fin=0` at 8,000 depth 0 rollouts.**

Dropped since: depth 1 `rounds=2` and depth 0 `-plies 10` (results differ at
fewer than 10 of 60 positions).

**Control variate at depth 0 (`cv=k`).** A recursive depth 0 rollout and a
static rollout of the same play from the same seed mostly agree: their
correlation is 0.90 to 0.999 at bag 8–19 and 0.56 to 0.85 at bag 4–7. So each
sample now counts the recursive result minus its static twin plus the mean of
k cheap static rollouts: the same expected value with a fraction of the
noise. With k = 8 that is roughly 2.5 to 5 times the information per rollout
at bag 8–19 for 31% more time. At equal time (6,100 vs 8,000 rollouts),
though, results differ at only 9 of 61 positions (−0.05, SE 0.15): less
noise at depth 0 rarely changes the choice. Dropped (the code stays, off).
Also dropped, each with results differing at fewer than 10 of 60
positions: depth 0 without static finishes, the first depth 1 pool by static
equity only (`seeds=8`), and a switch margin at depth 1 (`switch=0.02`). Depth 1
horizon `h=2`: +0.13 (0.27) over 200 positions at bag 4–7, even with 22% more
time.

**Today's changes together.** At equal time on the same binary, the current
best (m=4, `fin=0`, 8,000 depth 0 rollouts) against this morning's best (m=8,
finishes at depth 1, 3,000 rollouts) at bag 8–19: **+1.84 win% (SE 0.72),
95% +0.43 to +3.24**, 50 positions. The exact speedups (finish and rollout
caches, PGO and others) come on top of this.

**Running:** olaugh's pool shift (`-poolshift 1`) with main merged in (in a
scratch worktree; same choices and speed without it): +0.63 (0.25) over 103
positions at bag 8–19, but it takes 1.19 times as long; at equal time (6,750
vs 8,000 rollouts) it is −0.18 (0.18) over 82 positions. Dropped.

`fin=0` at bag 1–3, where it was not tested before (there the caches make
finishes cheaper, so they get 11,700 rollouts to `fin=0`'s 8,000): results
differ at only 4 of 70 positions, so `fin=0` stays at every bag. A depth 2
search at bag 1–3 costs 8 to 11 times as much; not pursued.

**Where this leaves step 2.** Less noise rarely changes the choice at either
depth (`cv=8` at depth 0, `rounds=2` at depth 1), so rack similarity, another
way to cut noise, is unlikely to help. The gains came from what depth 1 plays
and how its rollouts are scored (m=4, `fin=0`). The last eleven changes were
too rare to matter or gained nothing, so the knobs at bag 1–19 look used up.

**CI checks (11-24).**

| Check | Status |
|---|---|
| clang-format (`format.py`) | clean |
| cppcheck 2.17.1 | passes |
| clang-tidy 18.1.8 | passes, after fixing 65 warnings (includes, widening, padding, a help function over the size limit) |
| circular dependencies | passes (a local run also scans cppcheck's own build tree, `cppcheck_dir/`, which has a `json.h` and `config.h`; CI's checkout has none) |
| portability | passes |
| Windows cross-compile (x86_64, aarch64) | 255 of 255 files |
| `config` test | passes, after adding the recursive, finish and static-bag options to the help index and shortening four help summaries |
| unit tests, no-PGO release, BOARD_DIM 15 and 21 | pass |
| unit tests, sanitize, BOARD_DIM 15 | one failure, `peg_test.c:776` (`test_peg_main_pnoprune`), only in the full suite run in one process: `peg` alone passes, as do `rlamc` + `peg` and `lamc` + `peg`, and **main's full sanitize suite fails the same way**, so it is not this branch's. CI runs the suite in shards, which may be why it passes there |
| wasm tests (emsdk latest in Docker) | pass |

All pushed through e5a1657e.

**Found on the way:** an assertion failure in the endgame solver's lane
shadow cache (#891), which the continuation engine uses: a cached lane's
anchors differ from a fresh shadow of the lane, so the cache key misses
some input. Builds without assertions use the cached anchors silently.
Pre-existing on main; reported.

## Results that answer step 1

### Settled: recursive rollouts beat finishing alone at bag 2 (top-k recursive)

500 positions, CSW21 (see above), 5 plies, 30 candidates, 3,000 rollouts, judged by PEG.
Recursive rollouts (opponent's reply and our next move chosen by a top-6
recursive search, plies 0+1, decision cache) plus finishing rollouts, vs
finishing alone:

- **+0.62 points of win% per position (SE 0.16, about 3.9 SE).**
- The two chose differently in 199 positions: recursive was better in 48,
  worse in 14, equal in 137.
- Example: with the Q on the rack, finish-only plays MAES (exact win 0%);
  recursive dumps the Q with QI (26%).

### RLAMC at bag 2, against PEG: ahead of finishing alone

500 positions, CSW21 (see above), 5 plies, 30 candidates, judged by PEG. Every setting
is compared with **setting 0, two-level RLAMC** (`-rlamc
plies=0+1,lamc=1,dcache=1`, `-sfinish`, 3,000 rollouts). Positive means the
setting did better than setting 0. Win% points per position; seconds per
choice on one thread, from the last 134 positions:

| Setting | Per position (SE) | Better / worse | Seconds |
|---|---|---|---|
| 0: two-level RLAMC, 3,000 rollouts | 0 | | 17.9 |
| 1: + third level, top-3, m=2 | +0.03 (0.07) | 20 / 19 | 20.3 |
| 2: + third level, LAMC (pool 4, keep 2, 2 rounds, m=2) | +0.13 (0.09) | 24 / 12 | 49.5 |
| 3: two-level, 12,000 rollouts | +0.06 (0.06) | 11 / 5 | 25.9 |
| 4: finish only, no recursion, 3,000 | **−0.43 (0.17)** | 25 / 41 | 0.56 |
| 5: finish only, no recursion, 12,000 | **−0.38 (0.16)** | 27 / 38 | 2.2 |
| 6: Phase 1 root search over every play + RLAMC (fixed) | −0.03 (0.09) | 19 / 24 | 32.7 |
| 7: `stop=1` (early stop) | −0.03 (0.06) | 8 / 8 | 15.6 |

- **RLAMC beats finishing alone by 0.43 points per position (about
  2.5 SE), and still by 0.38 (about 2.4 SE) when finishing alone gets 4x
  the rollouts.**
- A third level of LAMC may add a little (+0.13, about 1.4 SE), at 2.8x the
  time; a third level of top-3 adds nothing.
- 4x the rollouts for RLAMC adds little at bag 2: 3,000 is about
  enough there.
- The root search over every play, with the fix, neither helps nor hurts
  at bag 2 (with the bug it was −0.06 on the first 215 positions).
- `stop=1` costs nothing measurable here (−0.03, SE 0.06) and saves 13% of
  the time.
- Run in two parts: positions 0–365, then 366–499 resumed with
  `RPEGM_FROM` after a stop to free memory. One position's PEG solve took
  about 2.5 hours; the rest took seconds to minutes each.

### The bug: the root search's sample reuse

The Phase 1 root search explores every play with a few rollouts each, keeps
the 100 that look best, and hands them to the final sim. With
`-lamcreuse` (on until now) the sim's results for those plays started from
the search's samples, but BAI, which decides which play to sample next,
started its own statistics from zero. The final choice is the best mean in
the sim's results. So a play whose few search samples were lucky (which is
why the search kept it) could be set aside by BAI after a few poor samples
of its own, and still be chosen on its mixed mean.

Exact replays of the regret run's choices showed it:

| Position | Chosen | Its rollouts and win% | The standard sim's play, in the same sim |
|---|---|---|---|
| 11, bag 15 | 12E ARRAS | 16, 44.6% | 12C vARROAS: 580, 36.8% |
| 51, bag 11 | 14D DEV | 16, 41.7% | 14B HOVED: 1,393, 35.0% |

With reuse off, of the 8 worst positions, 6 chose as the standard sim
does and 2 chose differently and better (+12.5 points each on a short
check). The fix turns reuse off by default. Starting BAI from the search's
samples (the plan's unbuilt `-lamcbaistart`) would keep their information
and is a step 2 candidate.

Every result below that used the root search is affected: bag 4–7 and
8–20, and setting 6 of the PEG run (all redone). Runs without it are not.

### Continuation regret, bag 4–7, fixed: RLAMC clearly ahead

200 positions, CSW21 (see above), 5 plies, 10,000 rollouts. Finishing rollouts alone
vs the root search over every play plus two-level RLAMC (`-sfinish`),
with the reuse fix:

| Bag | Positions | Win% points per position (SE) | Better / worse |
|---|---|---|---|
| 4 | 70 | +0.64 (0.34) | 7 / 1 |
| 5 | 60 | +1.27 (0.62) | 6 / 0 |
| 6 | 52 | +0.56 (0.60) | 5 / 1 |
| 7 | 18 | +1.05 (1.28) | 2 / 1 |
| All | 200 | **+0.84 (0.29)** | 40 / 20 |

- About 2.9 SE. Per-bag better / worse counts only positions where the
  difference exceeds 2 SE of its own continuations (20 / 3 in all); the
  total row counts every position by sign, as the other tables do.
- Spread +1.87 points per position (SE 0.54), about 3.5 SE.
- The two chose differently in 98 positions (49%): +1.72 win% points per
  differing position.
- Before the fix: +0.62 (SE 0.34), 34 / 26. The fix helped here too.
- Cost per choice, one thread: 408 s against 2.2 s (184x).

### Continuation regret, bag 8–20, fixed: RLAMC slightly ahead

200 positions, CSW21 (see above), 5 plies, 100 candidates, 10,000 rollouts. The
standard sim vs the root search over every play plus two-level RLAMC
(`-sfinish`), with the reuse fix:

| Bag | Positions | Win% points per position (SE) | Better / worse |
|---|---|---|---|
| 8–11 | 78 | +0.44 (0.22) | 10 / 3 |
| 12–15 | 70 | −0.11 (0.15) | 7 / 10 |
| 16–19 | 50 | +0.32 (0.22) | 9 / 7 |
| All | 200 | **+0.21 (0.12)** | 26 / 21 |

- Before the fix the same run gave −1.02 (SE 0.31). Replaced here.
- The two chose differently in 68 positions (34%). Spread +0.27 (SE 0.38).
- Cost per choice, one thread: 575 s against 3.9 s (148x).
- A lead of about 1.8 SE: not yet "clearly stronger". The 4x-rollouts run
  at bag 12–19 is the next test.

### Bag 12–19 diagnostics (standard sim vs each part alone)

| B | Positions | Win% points per position (SE) | Better / worse |
|---|---|---|---|
| Root search alone, with the bug | 120 | **−2.09 (0.52)** | 8 / 28 |
| Root search alone, fixed | 120 | −0.17 (0.14) | 15 / 16 |
| RLAMC alone, 100 candidates | 118 of 120 | +0.04 (0.07) | 8 / 7 |

With the fix, neither part loses at bag 12–19, and neither is yet clearly
stronger: at 10,000 rollouts both mostly choose the standard sim's play
(RLAMC differed in 22 of 118 positions), and the differences are
small. By Josh's rule, this calls for more time for RLAMC, not a
verdict; a run with more rollouts follows the queue.

### Before the fix (to be replaced)

- **Bag 4–7,** 200 positions, finish-only vs root search + RLAMC:
  +0.62 points per position (SE 0.34), better 34 / worse 26. Cost per
  choice: 405 s against 2.4 s. Replaced above.
- **Bag 8–20,** 200 positions, standard sim vs the same: −1.02 points per
  position (SE 0.31); −0.06 at bag 8–12 and −1.99 (SE 0.48) at bag 13–20.
  Cost per choice: 566 s against 3.8 s.

### Earlier, with top-k recursive search (superseded)

The first late-game runs (CSW21, 2-ply sims, 10 candidates) found no gain
from recursive rollouts with 8 or more tiles in the bag. Those runs restricted
both the root candidates and the recursive replies to the top few plays by
static equity. That conclusion does not apply to RLAMC, which
searches every legal play; the runs above retest it.

Recursive (k=6, m=16) vs standard, 20,000 rollouts, continuation regret, 300
positions in all:

| Bag | Win per position (SE) |
|---|---|
| 1–3 | +0.013 (0.010) |
| 4–7 | +0.004 (0.003) |
| 8–20 | about 0 |

Recursive search did lower spread regret by about 15% throughout.

## What is built and not built


**Not built:** the learned rack similarity of plan sections 2d and 2e
(`rackembedgen`, the factorization into a rack embedding, antithetic
opponent racks, sharing across similar racks in the search's model).
Built and tested from the same family: stratified opponent racks (bag
cycling, depth 1 `cycle=1`, log 24 and 29: no gain) and a control variate
at depth 0 (`cv=k`, log 38 and 39: rarely changes a choice).

**Rack similarity tested and dropped (11-24, plan log 53–55).** Sharing
results across racks can at most make each depth 1 decision better
informed. Giving depth 1 four times the information per decision, for free,
gained nothing: bag 4–7 +0.04 win% (SE 0.13, 60 positions), bag 8–19 −0.05
(SE 0.13, 80 positions). Logging 117,000 depth 1 decisions showed a play's
value beyond its static equity carries over to a rack one tile away with
correlation 0.32 (bag 8–19) to 0.53 (bag 4–7), about equally whichever tile
differs, so a learned rack embedding would add little over counting tiles.
The prototype and `rackembedgen` were not built.

**Defaults and on/off (11-24, plan log 57).** Against the standard sim at
50,000 rollouts, the current best gains only at bag 4–7: +0.41 win% (SE
0.20, 180 positions), at about 10 times the time. Bag 8–40 shows no gain
(about −0.13 over 300 positions) at 5 to 8 times the time. Every setting
tested at bag 4–7 and 8–19 had the same winner at both, so one setting
serves every bag ≥ 4; bag 1–3 is PEG's. The standard sim's closeness (its
top-two gap) does not predict where RLAMC helps. The per-ply gate
`maxbag=7`, which runs depth 1 only at rollout plies with at most 7 tiles in
the bag, holds even with the standard sim at bag 8–11 (+0.12, SE 0.18) and
12–15 (+0.02, SE 0.16) but still costs 3 to 8 times its time there, so it
buys nothing (plan log 58). Proposed default: RLAMC on at root bag
4–7, the standard sim above.

## Step 2 plan, ideas and log

*Written 2026-11-22. Starts once the bag 12–19 run at 4x rollouts finishes
(due about 05:00 Mon 11-23). Results go to this file; this
file holds the plan, the idea list, and the log of iterations.*

### Goal

Get the same decision quality or better from RLAMC in less time,
then turn the time saved into strength. The end state is RLAMC that
beats the standard sim at equal time.

- **Faster:** the same choices, or choices as good as before, in fewer seconds.
- **Stronger:** better choices in the same seconds.

The two are tracked apart, as AGENTS.md asks. A change is one or the other,
never both untested.

### Where the time goes now

Measured with callgrind at bag 2, plus the regret runs:

| Part | Share or cost |
|---|---|
| Rollouts, mostly move generation | 93% of an RLAMC search |
| Gaussian process | 3% |
| Play embedding | 1.5% |
| One recursive search | about 25 ms: 90 µs per rollout, plus 7.8 ms fixed |

Seconds per choice, one thread:

| Bag | RLAMC | Baseline |
|---|---|---|
| 2 | 17.9 s | 0.56 s (finishing alone) |
| 4–7 | 408 s | 2.2 s (finishing alone) |
| 8–20 | 575 s | 3.9 s (standard sim) |

At bag 4–7, 2.7 million recursive searches made 520 million rollouts for 200
choices. Inside a recursive search, 45% of decisions switched away from the
top static play.

So the time is mostly in three places, and each is a lever:

1. **The rollouts themselves.** These are move generations, so cheaper
   generations help.
2. **How many rollouts a recursive decision needs.** Stopping sooner,
   reducing variance, and the rack similarity all cut this number.
3. **How many recursive decisions are made at all.** Caching, sharing, and
   skipping easy decisions all cut this number.

### The loop

Each iteration has five steps:

1. **Idea.** Pick the next idea from the list below, by expected gain per
   day of work. Write down the hypothesis and the number it should move.
2. **Measure first.** Profile the current build on the benchmark, unless
   the last profile still applies. The idea must target a part that is
   actually large.
3. **Build it behind an option, off by default.** When off, it must cost
   nothing; check that with the off-state timing.
4. **Test.** There are two kinds of change:
   - **Exact speedups** must give the same choices. Check that the
     benchmark's choices, rollouts and recursive decisions are identical, then
     compare time on interleaved runs.
   - **Approximate changes** must be judged by quality. Use the quality
     gates below, comparing at equal time against the current best setting.
5. **Keep or drop.** A kept change becomes the new baseline and gets
   committed. Each result goes in the log at the end of this file and in
   the progress report. A dropped idea stays in the log with its numbers,
   so it is not retried blind. Then repeat.

Rules:

- One change per iteration.
- Short runs come first; a long quality run is earned by a short one that
  looks good.
- Every run stops once its answer is clear (stopping rules below).
- Overnight, run the slowest quality gate on the day's kept changes
  together, under the same stopping rules.
- Keep runs to 10 threads (fewer when Josh says so), and push about every
  6 hours.

### Instruments

#### Harnesses

- `rlamccr`: continuation regret. Where two settings differ, both plays are
  played to the end many times on common random numbers by a fixed engine.
- `rlamctrace`: what a recursive search chooses over sampled racks, with
  timing.
- `rlamcbench`: one sim of one position, timed, with the recursive totals.
- Removed (11-29, settled or abandoned questions): `rlamcgt` / `rlamceval`
  (they skipped positions where a method chose outside the static top 10),
  `rlamcvar` (rack similarity, concluded against), `rlamcpeg` / `rlamcpegm`
  (bag 2, PEG's territory) and `lamcreplay` (Phase 1 replays).


#### Benchmark: the 30-position suite

The suite is the on-demand test `rlamccr` with `RCR_CHOOSE=B` (log 2,
bac7b271), with `RCR_B` set to the setting under test (by default
`-it 1000 -rlamc true`). The on-demand test `rlamcbench` is different: it times one
sim of one position (`RB_CGP`, `RB_SETTINGS`, by default the user setting
`-lamc true -sfinish true -rlamc true`) and prints the recursive totals.
The suite's fixed set of 30 positions:

| Bag | Positions |
|---|---|
| 2 | 10 |
| 4–7 | 10 |
| 8–19 | 10 |

- It reports seconds per choice, rollouts, recursive decisions, cache hits,
  and a hash of the choices.
- It runs on one thread for profiling and on 10 for timing.
- Target: 15 to 30 minutes on 10 threads.

#### Profiling

Profile the optimized build (`BUILD=no_pgo_release`, which carries debug
information).

- **callgrind** works now.
- **perf** works as of 11-22 (`perf_event_paranoid` 1; `ptrace_scope` 0,
  so gdb can attach to running jobs too).
- **The CPU is hybrid** (i7-1250U):

  | CPUs | Kind | Top clock |
  |---|---|---|
  | 0–3 | Performance cores (2 cores, 2 threads each) | 4.7 GHz |
  | 4–11 | Efficiency cores | 3.5 GHz |

  - A thread's speed depends on where it lands. Single-thread timings must
    be pinned (`taskset -c`) to one kind of core, always the same one.
    Comparisons between builds must interleave on the same core.
  - Counters are per kind (`cpu_core/cycles/`, `cpu_atom/cycles/`).
  - 10-thread runs mix the kinds, so they are for throughput, not
    comparisons.

**First perf sample**, taken 11-22 on the bag 12–19 run (10 threads, 5 s):

| Function | Share of cycles |
|---|---|
| `gen_record_scoring_plays_eager` | 25.5% |
| `shadow_play_right` | 11.1% |
| `shadow_play_for_anchor` | 10.1% |
| `shadow_record_wmp` | 8.8% |
| `wmp_get_word_entry` | 7.9% |
| `wmp_entry_write_words_to_buffer` | 6.7% |
| `record_wmp_play` | 3.7% |
| GP (`gp_kernel` + `gp_predict`) | 3.0% |

- Move generation is about 90% of cycles.
- `_eager` is the path taken without a rack info table. The cause was not
  memory: the harness was in CSW21 by mistake (an `EMPTY_CGP` with `-lex
  CSW21`), and CSW21 has no RIT. Fixed in bd2dc29b.

#### Quality gates, cheapest first

1. **PEG at bag 2, 500 positions.**
   - The verdict cache holds 916 solved plays, so a rerun pays mostly
     for the choosing.
   - Those verdicts are CSW21's, and the cache key does not include the
     lexicon. Run gate 1 either with `RCR_LEX=CSW21
     RCR_TABLES="-rit false -wit false"`, which reuses the cache and the
     baseline above, or in CSW24 with a new `RPEG_CACHE` file and a new
     baseline. Decide at the first use: CSW21 is cheaper; CSW24 is the
     lexicon that matters.
   - It answers whether the change matches the current best on positions
     PEG can solve exactly.
   - The current best is two-level RLAMC at 3,000 rollouts:
     +0.43 (SE 0.17) over finishing alone.
2. **Continuation regret at bag 4–7, 200 positions, against finishing
   alone.**
   - Current: +0.84 (SE 0.29).
   - Takes about 5 hours at the current speed, and less as it speeds up.
3. **Continuation regret at bag 8–19, 200 positions, against the standard
   sim.**
   - Current: +0.21 (SE 0.12).
   - Overnight only.

A faster setting is accepted when it is not worse than the current best
at gate 1, then at gate 2. A stronger setting must be better at equal time.

#### Stopping rules: only as long as needed (Josh, 11-23)

Every test stops as soon as its answer is clear; the position counts above
are caps, not targets.

- **Compare head to head.** Run the change against the current best
  directly (`RCR_A` = current best, `RCR_B` = the change), not each
  against an old baseline. Most positions then choose the same play and
  add no noise, so answers come several times sooner.
- **Look as results arrive,** every 10 positions after the first 20.
  Because of the repeated looks, a decision needs 2.5 SE, not 2.
- **Stop and keep** when the change is ahead by 2.5 SE, or, for a change
  that is faster, when the 95% interval's lower end is above −0.2 win%
  points per position (not worse by more than 0.2).
- **Stop and drop** when it is behind by 2.5 SE, or when the upper end
  is below +0.2 for a change that is only meant to be stronger (it cannot
  be worth it).
- **No stop before 10 positions differ in result** (a nonzero win
  difference). With fewer, the SE is degenerate: F2's first look, at 20
  positions with one nonzero, read as "cannot gain 0.2". A change whose
  results differ at fewer than 10 of 60 positions stops there as too rare
  to matter (dropped if meant to be stronger, kept if faster).
- **Stop at the cap** otherwise, and log it as unresolved.
- **Exact speedups** need no quality run at all: identical choices on the
  benchmark, then timing.
- **Timing** stops when the 95% interval of the time difference, over
  interleaved pinned runs, is within ±1% or clearly beyond it; usually
  3 to 5 pairs.
- **Benchmarks and profiles** run once per change, at the smallest size
  that ranks the hot spots stably.

### Ideas

Each idea is tagged with what it changes and how sure I am of it.

#### A. Cheaper rollouts, the same choices (exact)

1. **Use every table the machine has.** *Done (log 1): only 3–4%.*
   - Check that recursive rollouts load the RIT and the WIT, and say so in
     the harness output.
   - These tables are chosen automatically by available memory. While
     the PEG job held 6 GB, Josh's MAGPIE skipped even the wordmap, so
     ours may have skipped the RIT.
   - Force them on where they fit; the RIT is 1.9 GB per process.
   - *Exact, likely large, an hour.*
2. **PGO on the recursive workload.**
   - `make release` trains on static autoplay. Add a `pgo_rlamc`
     training run (rlamcbench at bag 4–7) and compare.
   - Also try the 64-byte function alignment (#892).
   - *Exact, 5–15%, half a day.*
3. **Census steering in recursive rollouts (olaugh's #945, `-scensus`).**
   - It found the same plays 1.25 to 2 times faster in sims, at rollout
     plies 0–3.
   - The recursive worker already has a census hook (`rlamc_worker_set_census`).
   - Questions: is it on in our runs (no), does it help the top level,
     and is building a census for a recursive search's own position worth
     it at our rollout counts?
   - *Exact, maybe 1.2–1.5x, a day.*
4. **Greedy reply cache by rack (olaugh's #822).**
   - Within one recursive search, every rollout starts from the same board
     after the candidate. The opponent's first reply depends only on its
     rack, and at small bags racks repeat a lot.
   - Keep a small per-worker open-addressed table, keyed by (board hash,
     rack), holding the best play. `share=1` does part of this for
     replies; extend it to every greedy rollout ply that the next draw
     does not change.
   - #822 cut PEG greedy playouts by 26–44%.
   - *Exact, likely 20–40% at bag ≤7, a day.*
5. **Incremental best plays across a rollout (olaugh's #819, #1001, #952).**
   - Within a rollout, a play changes few lanes. Keep each lane's best
     plays for the side's rack and regenerate only the lanes the last
     move touched.
   - The endgame has this as `path_move_lists_best_play`. Rollouts use
     `get_top_equity_move_with_carry`; check how much carry they already
     get, and whether the lane shadow cache is on for them.
   - Racks change between a side's turns, since it draws tiles, so the
     gain is smaller than in the endgame. Measure first.
   - *Exact, uncertain, 1–2 days.*
6. **Fixed cost per recursive search (7.8 ms, about 30% of a 25 ms search).**
   - Generate all plays once per position.
   - Reuse the embedding of plays on a board already embedded.
   - Allocate the GP's matrices once per worker.
   - Update the Cholesky factor by one row instead of refactoring.
   - Pick farthest points from cached distances.
   - Profile first to see which of these dominate.
   - *Exact, 10–25%, a day.*
7. **Shared decision cache across threads (in the spirit of #831).**
   - The decision cache is per worker; a lockless table shared by all
     workers would multiply its hits.
   - Decisions are seeded from their key, so results stay the same on
     any number of threads.
   - Bound its size, which also fixes the 6 GB growth seen in the PEG run.
   - *Exact, uncertain, a day.*
8. **Greedy endgame playouts with incremental lists (olaugh's #1001)** for
   the `-sfinish` endgames, plus a cheaper finish when the bag empties
   inside a recursive search.
   - *Exact, small to medium, half a day.*

#### B. Fewer rollouts per decision (approximate; judged by quality at equal time)

9. **Early stop, tuned.**
   - `stop=1` cost nothing measurable at bag 2 and saved 13%.
   - Try `stop=0.5` and `stop=0.75`.
   - Try a stop at the root as well as in recursive searches.
   - Try successive halving in place of fixed rounds.
   - *Approximate, 10–40%, a day plus runs.*
10. **Rack similarity, plan 2d and 2e.**
    - Learn a rack embedding (`rackembedgen`), so nearby racks share
      information in the GP's kernel. A rollout then informs the values of
      similar racks, not only its own.
    - Stratified and antithetic opponent racks, so a few draws cover the
      pool evenly.
    - Expected to need fewer rollouts for the same confidence, so searches
      stop sooner with idea 9.
    - *Approximate, potentially the largest gain, 3–4 days.*
11. **Control variates.**
    - A rollout's value correlates with cheap quantities: the static
      equity of the replies, the rack leave, the tiles drawn.
    - Subtract a fitted multiple of each, with mean known from the pool.
      This lowers variance at almost no cost.
    - Common random numbers already help across plays. This helps within
      one play.
    - *Approximate in what it estimates, but unbiased; medium gain, a day.*
12. **Seed BAI from the root search's samples (`-lamcbaistart`).**
    - This is the proper fix of the reuse bug. The final sim starts from
      what the search learned, without the mixed-mean error.
    - *Approximate, saves the root's re-sampling, a day.*

#### C. Fewer recursive decisions (approximate)

13. **Recurse only on close decisions.**
    - Where the static gap between the best two plays is large, or a cheap
      first round shows one play clearly ahead, play it without a full
      recursive search.
    - 55% of recursive decisions kept the top static play. Many of those may
      be detectable for a few rollouts.
    - Tune the threshold against PEG.
    - *Approximate, possibly 2x, a day.*
14. **Spend by level and ply.**
    - Choose rollouts per recursive decision by the ply's effect on the
      result: less on the deeper ply, more on the opponent's reply.
    - Test whether `plies=0` alone (only the opponent's reply recursive) loses
      quality at equal time.
    - *Approximate, a day plus runs.*
15. **Reuse decisions across nearby states.**
    - The decision cache keys on board, rack, spread and turn. Two states
      differing only by spread, inside a band, could share a decision.
    - *Approximate, small, half a day.*

#### D. Stronger at the same cost

16. **Better rollout leaves.**
    - The pool-shifted exact leave values (olaugh's #1005–#1008,
      `PoolLeaves`) give rollout plays close-to-exact leaves for the
      sim's pool, at about the cost of a KLV read.
    - Board-only PAT in rollouts (#986), cached by board.
    - Both make the base policy stronger, and every recursive level inherits
      the gain.
    - *Approximate, uncertain sign; test at gate 1 and 2, a day each.*
17. **Better rollout ends.** Score unfinished rollouts with the win%
    tables or a pre-endgame value, instead of spread plus leave. That means
    less noise per rollout, and better ranking near the end.
18. **Opponent racks weighted by inference** in recursive searches. Draws
    should follow what the opponent's last play says about its rack, as
    the root sim can.
    - *Started* (`-rlamcinfer`, off by default): when the sim's player on
      turn decides, depth 1 rollouts draw the opponent's kept tiles from the
      sim's own inference (the belief networks' with `-ibelief`), less the
      tiles the opponent has played in the rollout since, and fill the rest
      from the unseen tiles. An exchange by the opponent in the rollout ends
      it. It does not weigh what the opponent's reply in the rollout says
      about their rack, and the opponent's own decisions still draw the
      mover's rack from the unseen tiles; inferring the mover's leave from
      the candidate, one network inference a candidate, is the next step.
      Not yet gated.
19. **Third level only where it pays.** A third LAMC level was +0.13
    (SE 0.09) at bag 2 at 2.8 times the cost. Once A and B make it
    cheaper, retest it, and use it only for close decisions (idea 13).
19a. **Tune the depth 1 constants, which were never tuned.** Pool 8,
    keep 3, 3 rounds, 8 rollouts a play, 3 static seeds, beta 1 and the
    length scale were set by hand when depth 1 was built, scaled down from
    depth 0. Depth 0's own constants were tuned weakly, in a different
    setting (CSW21, 2-ply rollouts, 1,000–3,000 rollouts, the top 100
    plays, no recursion). Sweep the depth 1 constants one at a time, at
    equal time, on gate 2 then gate 3, starting with the split of 192
    rollouts between plays and rollouts per play (pool and m), the number
    of spread-out plays in the first pool (seeds), and rounds. Also
    unknown: whether depth 1 at ply 0 alone is as good as at plies 0 and
    1, and per-feature ablation at depth 1 (its feature set is hardcoded;
    make it an option first).

#### E. Not yet explored

20. **Move generation that knows the pool.** In a recursive search the
    unseen pool is fixed, so per-pool precomputation applies: the racks a
    pool can give, their WMP entries, best-leave bounds, and per-rack top
    plays on the board. This would be a cache built once per board and
    pool, reused across many rollouts.
21. **Batch rollouts by rack.** Order a search's rollouts so that the same
    rack on the same board is generated once for many candidates. Common
    random numbers already give every candidate the same racks.
22. **Approximate move generation at deep plies.** At the last recursive ply,
    use a cheaper generator (top plays per anchor from the census, no
    exhaustive search), judged by quality.
23. **A learned value for a recursive decision.** Train a small model,
    from logged recursive searches, that predicts the recursive choice's value
    from features. Use it as the GP's prior mean in place of static
    equity, so searches start nearer the answer.
24. **GPU or SIMD batches** of the GP and embedding math, only if
    profiling shows they grow after A.

#### F. Changes to the LAMC algorithm itself

Josh's idea (F1) and others of the same kind. Each is behind an option,
judged at equal time on gates 2 and 3, mostly at depth 1, where the time
goes; the ones that work there are then tried at depth 0.

F1. **Dynamic pools instead of fixed rounds (Josh).** Today every play in
    a pool gets the same rollouts, then the whole pool is replaced. Instead,
    give rollouts one at a time; drop a play as soon as it is clearly
    beaten, and fill its slot at once with the next play by acquisition.
    Variants, simplest first:
    - racing: drop a play when its paired difference from the leader
      (same seeds, so much less noise than separate means) is more than z
      standard errors behind; the top-k search already has this (`alloc=
      race`) and LAMC does not;
    - drop by the model: when its upper bound falls below the leader's
      lower bound, which also lets a play be dropped by what similar plays
      showed;
    - no pools at all: each next rollout goes to the play, evaluated or
      not, that a best-arm rule picks (top-two Thompson sampling on the
      model, as BAI does for arms), with the model refit every few
      rollouts.

F2. **Model the shared luck of common seeds.** Every play's n-th rollout
    uses the same opponent rack, so part of each result is the seed's luck,
    shared by all plays. The model treats it as independent noise. Remove
    it: fit a per-seed effect (or subtract each seed's mean across plays)
    and model each play relative to it. Paired comparisons in the top-k
    race showed how much smaller this noise is; the model should see it
    too. Could cut the rollouts a decision needs substantially.

F3. **An acquisition rule for picking the best, not for optimizing.** UCB
    finds high values; the search needs to know which play is best. Try
    probability of being best, knowledge gradient, or top-two Thompson
    sampling on the model.

F4. **First pool by plausibility.** 5 of depth 1's first 8 plays are spread
    out with no regard to quality. Try fewer spread plays, or spread only
    over plays the prior gives a real chance, or none, letting the
    acquisition explore.

F5. **Fixed or carried-over model settings.** Each fit tries 9
    combinations of length scale and signal on at most 18 points, which
    cannot tell them apart well, and costs time. Learn fixed values (or
    per-feature length scales) offline from many searches, or carry the
    previous search's choice over within a sim. Faster, maybe stronger.

F6. **A better prior than a line in static equity.** Add terms (bag
    after, tiles played, the leave), or a prior learned offline from
    recorded searches. The prior was the one change that made the model
    useful at depth 0, so it is the most likely place for more.

F7. **How much depth 1 should spend at all.** 192 rollouts per decision
    against more depth 0 rollouts: try 48, 96, 192, 384 at equal time. A
    rollout policy needs a sensible play, not the best one.

F8. **Evidence to leave static's best.** Tune `switch` (the margin a play
    must beat static's top play by), as a cheap guard against noise.

F9. **Merge depth 0's two steps.** At depth 0, the candidates are chosen
    by LAMC and then BAI starts over. With F1's dynamic pools, BAI's arms
    could enter and leave by the model's acquisition in one process, so
    no rollouts are thrown away between the steps (the reuse bug showed
    the naive version of this goes wrong; this does it inside BAI).

F10. **Horizon of a depth 1 rollout.** Today: the play, the top static
    reply, then score (or finish when the bag is nearly empty). Try 0 and
    2 static plies, and scoring with the leave of both sides.

### Order to start

The first week, roughly:

1. **The benchmark suite and profile.** Half a day. perf is enabled.
2. **The cheap exact checks:** idea 1 (tables), then idea 2 (PGO on
   recursive work).
3. **The exact speedups the profile ranks highest,** most likely 4 (reply
   cache), 6 (fixed cost), 3 (census) and 7 (shared cache).
4. **Early stop tuning and close-decision recursion** (9, 13). These are
   the cheap approximate gains.
5. **Rack similarity and control variates** (10, 11). These are the big
   approximate gains, done together with 9 as Josh asked.
6. **Algorithm changes** (F), with the depth 1 constant sweeps (19a):
   F7 first (a constant sweep, no code), then F1 racing and F2 together
   (they share the paired-difference statistics), then F5, F4, F3.
7. **Strength ideas** (16–19, F6) on top of the faster build.

The order will change with what the profile shows.

### Log

| # | Date | Idea | Exact? | Result | Kept? |
|---|---|---|---|---|---|
| 0 | 11-22 | perf sample of the bag 12–19 run | — | movegen about 90%; RIT not loaded (`_eager` path) | — |
| 1 | 11-22 | WIT and RIT in every harness config (idea 1), plus the CSW21 fix | yes: same choices and continuations | one bag-17 choice, core 8, two interleaved rounds: no tables 29.35 s and 29.17 s; WIT + RIT 28.39 s and 28.35 s (−3.1%); RIT alone 28.19 s and 27.94 s (−3.8%) | yes, the harness default (`RCR_TABLES`) |
| 2 | 11-23 | Benchmark suite and profile. `RCR_CHOOSE=B` in `rlamccr` (bac7b271): 10 positions each at bag 2, 4–7, 8–19, CSW24, the current best setting at 3,000 rollouts, choices hashed; scripts `bench.sh`, `abtime.sh` (pinned A/B on CPUs 0 and 2, swapped each round) | — | Baseline, 10 threads: 69.7 s per choice at bag 2, 134.3 s at 4–7, 146.2 s at 8–19; 22–27 ms per depth 1 decision (192 rollouts). A rerun gives the same hash. Profile (perf, LBR call stacks): the opponent's reply inside depth 1 rollouts is over half of all cycles (it already uses the shared best-move carry with lane skipping); the fixed cost per depth 1 decision is about 28%: all-plays generation 10%, GP 11% (mostly predicting every play for UCB), embedding 6% | — |
| 3 | 11-23 | Depth 1: predict only plays that can be acquired (a GP bound: estimate + uncertainty ≤ prior + fixed excess; scan by prior, stop early); kept plays' means once per round (f07ffeed) | yes: same three hashes | pinned bag 8–19 choice, 3 rounds: ratio 0.887, 0.906, 0.888: **−10.7%** | yes |
| 4 | 11-23 | PGO trained on recursive LAMC work (idea 2): clang-18 `test_pgo_use`, profile from 9 fresh positions (bag 2, 4–7, 8–19) at 1,000 rollouts | yes: same three hashes | pinned, against gcc v22: ratio 0.920, 0.940, 0.924: **−7.2%**; suite 63.8 / 116.1 / 122.8 s per choice. Training takes 24 min (shared counters on 3 threads per process; use one thread per process next time) | yes, for harness runs; production `make release` still trains on static autoplay |
| 5 | 11-23 | Premium access feature by per-square bit masks (1c1231c8) | yes: identical values (CI check), same hash | ratio 0.970, 0.987, 0.971: **−2.4%** | yes |
| 6 | 11-23 | F2 `pair=1` (474d6ccd) and F1 `dyn=1,step=s` (db81d44a), off by default; CI `rlamc` test covers both (thread-count independence) | off path exact (same decisions and hash) | quality runs queued after F7 | — |
| 7 | 11-23 | F7: depth 1 m=4 at 5,400 rollouts vs m=8 at 3,000 (meant as equal time), bag 4–7, head to head, 128 continuations | approximate | **B − A +1.06 win% (SE 0.39), 95% CI +0.29 to +1.83, 139 positions (66 differ); B also used 8% less time** (131.7 s vs 143.7 s per choice). Run 1 crashed at 39 positions on an assertion in the endgame solver's lane shadow cache (#891, `lane_shadow_assert_entry_is_shadow`, move_gen.c:4120, reached from `pick_first_reply_before_list`): the continuation engine, not recursive LAMC; reproduced under gdb, reported to Josh. Resumed with an assertion-free build | **yes: new best is `m=4`, depth 0 at 5,400** |
| 8 | 11-23 | Timing of F2 and F1 on the new best (m=4), bag 4–7 position 0, 1,000 rollouts, pinned, 2 rounds each; profile of the live m=4 run (perf, 60 s, LBR stacks) | — | `pair=1` costs nothing (ratio 0.995, 1.014); `dyn=1,pair=1` +7% (1.063, 1.079); `dyn=1` alone +10% (1.085, 1.108; it refits after every step). Same choice in every run. Profile: rollouts are 81% of cycles, nearly all the opponent's reply generation (shadow 40%, which the carry's lane skipping already trims); the depth 1 fixed cost is down to about 18%, the GP to about 4%. The next gains are fewer rollouts per decision, not cheaper fixed work | gate runs F2 (5,400 vs 5,400) and F1 dyn+pair (5,400 vs 5,050) started, fresh positions (game 50000), 5 threads each |
| 9 | 11-23 | F2 `pair=1` on the new best, 5,400 vs 5,400 rollouts (it costs nothing), bag 4–7, game 50000, head to head | approximate | results differ at only 7 of 60 positions (12 choices differ); B − A −0.16 (SE 0.21). Common seeds already cancel most shared luck in the GP's comparisons, so modelling it changes little | **no** (code stays, off) |
| 10 | 11-23 | F7b: depth 1 m=2 vs m=4. Pinned timing at 1,000 rollouts, 2 positions: ratio 0.599, 0.618, 0.586, 0.603, so equal time is 9,000 vs 5,400 | approximate | running (CPUs 0–4) | — |
| 11 | 11-23 | F1 `dyn=1,pair=1` on the new best, 5,400 vs 5,050 rollouts (equal time), bag 4–7, game 50000 | approximate | results differ at only 9 of 60 positions (22 choices differ); B − A −0.16 (SE 0.25), most of it one position (30), as in F2. With m=4 a round is already short (4 rollouts per play), so dynamic pools add little | **no** (code stays, off) |
| 12 | 11-23 | Stop checks (`stop=z`) scan plays by prior with the GP bound, as acquisition does (4beaff35) | yes: same hash at stop=1 | 56.2 vs 58.4 s per choice (unpinned, 5 positions); matters only with stop on | yes |
| 13 | 11-23 | Depth 1 early stop `stop=1` on the new best: stops 41% of decisions, 24% fewer rollouts, 27% less time, same 5 choices at 1,000 rollouts. Gate: 5,400 vs 7,400 rollouts (equal time) | approximate | running (CPUs 5–9) | — |
| 14 | 11-23 | F7b: depth 1 m=2 vs m=4, 9,000 vs 5,400 rollouts (equal time), bag 4–7, game 50000 | approximate | results differ at only 9 of 60 positions (21 choices differ); B − A −0.41 (SE 0.43). The gain from F7 does not continue past m=4 | **no** |
| 15 | 11-23 | Depth 1 at rollout ply 0 only (`plies=0`) vs 0+1: 0.635 of the time (5 positions, 1,000 rollouts), so 8,500 vs 5,400 | approximate | running (CPUs 0–4) | — |
| 16 | 11-23 | Depth 1 early stop `stop=1` on the new best, 7,400 vs 5,400 rollouts (equal time), bag 4–7, game 50000 | approximate | results differ at only 7 of 60 positions (17 choices differ); B − A +0.03 (SE 0.26) | **no** (the time it saves buys nothing at depth 0 either) |
| 17 | 11-23 | F7 at bag 8–19: old best (m=8, 3,000) vs m=4 at 5,400, game 60000 | approximate | running (CPUs 5–9) | — |
| 18 | 11-23 | Depth 1 at rollout ply 0 only (`plies=0`), 8,500 vs 5,400 rollouts (equal time), bag 4–7, game 50000 | approximate | results differ at only 9 of 60 positions (27 choices differ); B − A −0.35 (SE 0.40) | **no** |
| 19 | 11-23 | Carry of 8,192 buckets instead of 1,024 (exact) | yes: same hash | 33.9 and 34.5 s vs 33.6 and 33.1 s per choice (5 positions, 5 threads): no faster; the carry's size is not a limit | **no** |
| 20 | 11-23 | F10 horizon `h=2` at depth 1 | — | same hash and about the same time at bag 4–7: rollouts there finish the game after the reply anyway (`-sfinish`). Matters only at larger bags | not tested further |
| 21 | 11-23 | Depth 0: BAI gets 40 candidates, not 100 (each takes `-minplayiterations 10`, so about 600 more rollouts go to contenders), 5,400 both | approximate | running (CPUs 0–4) | — |
| 22 | 11-23 | Depth 0 BAI over 40 candidates instead of 100, 5,400 both, bag 4–7, game 50000 | approximate | results differ at only 7 of 60 positions (17 choices differ); B − A −0.18 (SE 0.21) | **no** |
| 23 | 11-23 | F7 at bag 8–19 (old best m=8 at 3,000 vs m=4 at 5,400), games 60000 and 70000 | approximate | **B − A +0.44 (SE 0.26), 95% −0.08 to +0.96, 92 positions (32 nonzero)**; B 5% faster (182 vs 191 s per choice) | **yes: m=4 holds across bags** |
| 24 | 11-23 | Bag cycling (stratified opponent racks: each cycle of R rotations starts every unseen letter on the opponent's rack once). Depth 0: the sim's `-sbagcycle true` (off by default). Depth 1: new `cycle=1` (b8e91732), same cost, off path exact (same hash) | approximate | both running, 5,400 vs 5,400, bag 4–7, game 50000 | — |
| 25 | 11-23 | Depth 0 `-sbagcycle true` vs false, 5,400 both, bag 4–7, game 50000 | approximate | results differ at only 6 of 60 positions; B − A −0.10 (SE 0.16) | **no** |
| 26 | 11-23 | Where depth 1 time goes at bag 4–7: without `-sfinish` a choice takes 18.0 s instead of 34.6 s, so the static playouts to the end after a depth 1 rollout's reply are about half the time | — | — | — |
| 27 | 11-23 | **Finish cache** (9eaca258): a finish from an empty bag depends only on the board, the rack on turn, the player on turn and the scoreless turns, so each worker keeps both players' points by that key (2^16 entries; 2^18 and 2^20 find no more; keeping every position a finish passes through finds no more either) | yes: same hashes at bag 2, 4–7, 8–19 | finishes found 76% / 41% / 6%; time per choice **−25% / −13% / −2%** at bag 2 / 4–7 / 8–19 (5 positions, 1,000 rollouts); pinned, one bag 4–7 position: 0.927, 0.957, 0.924 | **yes** |
| 28 | 11-23 | **Rollout cache** (25cf18ee): when a depth 1 candidate leaves the bag empty and every play after it is static, the rest of the rollout is a function of the position after the candidate, the spread and the candidate's leave; each worker keeps those rollouts' utilities. 88% of depth 1 rollouts at bag 4–7 are such (every sample of such a play is the same), 53% found. Also: the finish and rollout caches are now cleared between sims | yes: same hashes at bag 2, 4–7, 8–19 | on top of the finish cache: **−44% / −13% / −3%** per choice at bag 2 / 4–7 / 8–19 (5 positions, 1,000 rollouts); pinned, one bag 4–7 position: 0.916, 0.945, 0.909 | **yes** |
| 29 | 11-23 | Depth 1 `cycle=1` vs off, 5,400 both (same cost: 149.0 vs 149.9 s per choice), bag 4–7, games 50000 and 80000 | approximate | 363 positions, 102 differ, 58 nonzero: B − A +0.07 (SE 0.11), 95% −0.15 to +0.29. Not worse, and at most a small gain; settling ±0.2 would take about 3 times as many positions, which the decision is not worth | **no** (code stays, off) |
| 30 | 11-23 | Profile of the best (v31) at bag 8–19, 10 positions: move generation and shadowing about 70%. Without `-sfinish` a choice takes 19.1 s instead of 32.8 s, so static finishes from an empty bag are 42% of the time there, almost all in depth 1 rollouts (1.02M finishes, 0.7% found in the finish cache) | — | — | — |
| 31 | 11-23 | New `fin=0` (c314df5c): a depth's rollouts skip the static finish and score the position after their plies, as rollouts without `-sfinish` do. Off path exact (same hash). Time with cores swapped: 0.680, 0.588 at bag 8–19; 0.873, 0.717 at 4–7, so equal time is 8,500 (8–19) and 6,800 (4–7) vs 5,400 | approximate | both running, games 90000 (8–19) and 100000 (4–7) | — |
| 32 | 11-23 | `fin=0` at bag 8–19, 8,500 vs 5,400 rollouts (equal time), game 90000 | approximate | **B − A +0.66 win% (SE 0.25), 95% +0.16 to +1.16, 91 positions (23 nonzero)**. Bag 4–7 (6,800 vs 5,400, game 100000): +0.28 (SE 0.15) at 110 positions, still running, with a second run from game 110000 on the freed CPUs | **yes at bag 8–19**; bag 4–7 pending |
| 33 | 11-23 | `fin=0` at bag 4–7, 6,800 vs 5,400, games 100000 and 110000 | approximate | 400 positions (72 nonzero): B − A +0.25 (SE 0.14), 95% −0.03 to +0.53; B also took only 0.85 of A's time (113 vs 133 s, 84 vs 98 s per choice), so it is faster and not worse | **yes: new best is `m=4,fin=0` at 8,000 depth 0 rollouts** (about the old best's time at bag 4–7, less at 8–19). Pushed through c314df5c |
| 34 | 11-23 | Depth 1 horizon `h=2` (candidate, reply, and the mover's next play) with `fin=0`: without the finish, `h` now sets how far depth 1 looks. Time (cores swapped): 2.34, 1.54 at bag 8–19; 1.54, 1.19 at 4–7, so equal time is about 4,200 (8–19) and 5,900 (4–7) vs 8,000. Gate at bag 4–7 only, where it costs least, game 120000 | approximate | 200 positions (39 nonzero): B − A +0.13 (SE 0.27), 95% −0.39 to +0.65, and B used 1.22 times A's time (136 vs 112 s per choice) | **no** |
| 35 | 11-23 | Depth 1 `rounds=2` (64 rollouts a decision instead of 96): cheaper depth 1 decisions buy depth 0 rollouts. Time (same cores, in turn): 0.912 at bag 8–19, 0.644 at 4–7. Bag 4–7, 12,000 vs 8,000, game 130000 | approximate | results differ at only 5 of 63 positions; B − A −0.07 (SE 0.19) | **no** |
| 36 | 11-23 | Profile of the new best (LBR stacks, bag 8–19): depth 1 rollouts 58%, the rest of a depth 1 decision about 40% (generating every play about 15%, embedding 10.6%, farthest points 3.3%, GP fit and prediction 3.5%, sorting 2%). Tried: filling the pool from the bounds in one scan instead of one scan a play (exact, same hashes): ratio 0.990, 1.005, 0.993, 1.001, no gain (the profile's 4% on that loop was misattributed); reverted | exact | no gain | **no** |
| 37 | 11-23 | Depth 0 `-plies 10` instead of 5: depth 0 plies past 1 are static and nearly free now (2% more time at bag 8–19). Bag 8–19, 7,850 vs 8,000, game 140000 | approximate | results differ at only 5 of 62 positions; B − A −0.28 (SE 0.14) | **no** |
| 38 | 11-23 | Control variate at depth 0 (rack similarity work): how well does a recursive depth 0 sample Y track a static sample X of the same play from the same seed? Scratch build (not committed), pooled within-play correlation, 6 positions per bag range, LAMC exploration and BAI separately | — | **bag 8–19: ρ 0.90 to 0.999 (Var(Y − X) is 0.2% to 19% of Var(Y)); bag 4–7: ρ 0.56 to 0.85 (31% to 87%)**. The recursive and static rollouts mostly agree, so Y − X is far less noisy than Y | build it |
| 39 | 11-23 | **`cv=k`** (66f2d70c): each depth 0 sample is Y − X + mean(X_1..X_k), the X_j static samples from seeds of their own; same mean as Y, variance Var(Y − X) + Var(X)/k. Applies to the equity, leftover, win% and utility the sim records, in LAMC exploration and BAI alike. Off path exact (same hashes at bag 8–19 and 4–7); CI test checks `cv=3` thread-count independence. Time with `cv=8`: 1.31 at bag 8–19, 1.11 at 4–7 (5 positions). Expected: 2.5 to 5 times the information per depth 0 rollout at bag 8–19. Gate at bag 8–19, 6,100 vs 8,000, games 150000 and 160000 | approximate | results differ at only 9 of 61 positions; B − A −0.05 (SE 0.15). The noise of depth 0 estimates is not what limits choices at bag 8–19; `fin=0`'s gain came from scoring depth 1 rollouts differently, not from more of them | **no** (code stays, off) |
| 40 | 11-23 | Depth 0 without static finishes (`-sfinish false`), as `fin=0` did for depth 1: same 8,000 rollouts (depth 0 is 1–2% of the time). Bag 8–19 (game 170000) and 4–7 (game 180000) | approximate | results differ at only 5 of 60 positions at bag 8–19 (+0.26, SE 0.20) and 2 of 61 at 4–7 (−0.51, SE 0.48) | **no** |
| 41 | 11-23 | F4, first depth 1 pool by static equity only (`seeds=8`, no spread-out plays) vs 3 seeds and 5 spread, 8,000 both, bag 4–7, game 190000 | approximate | results differ at only 4 of 61 positions; B − A −0.13 (SE 0.09) | **no** |
| 42 | 11-23 | Pinned timing of `cv`'s off path (v34 against v32, bag 8–19): 0.992, 1.007, 0.991, 1.006, same hash | exact | free when off | `cv` stays, off |
| 43 | 11-23 | Idea 16, pool shift (`-poolshift 1`): the `rlamccr` harness gave every method A's players, so B's pool shift never applied; with that fixed (scratch), still the same choices and counts, because this branch's move generation skips the pool shift for the small record types rollouts use. Main's #1005–#1009 bring it to rollouts; testing needs a merge of main and hooking depth 1 to it | — | not testable on this branch as is | deferred |
| 44 | 11-23 | F8: depth 1 `switch=0.02` (a play must beat static's best by 2% utility), 8,000 both, bag 8–19, game 200000 | approximate | results differ at only 5 of 61 positions; B − A 0.00 (SE 0.10) | **no** |
| 45 | 11-23 | Idea 16, pool shift, on a scratch merge of main (#1005–#1010; two conflicts in random_variable.c, resolved: depth 1 plays plus main's leftover values). Merged build: same choices as before (same hash). A table applies only to the leaves it was built from, and the positions' games carry A's leaves, so the shift goes on A: A = best + `-poolshift 1`, B = best (read with the sign flipped). `-poolshift exact` needs a CSW24 rack value table this data lacks. Bag 8–19, 8,000 both, game 210000 | approximate | **pool shift ahead: +0.63 win% (SE 0.25), 95% +0.14 to +1.11, 103 positions (18 nonzero)**, but at 1.19 times the time (145.7 vs 122.8 s per choice) | equal-time run next |
| 46 | 11-23 | Merged build against v34, pinned, bag 8–19: 0.995, 1.003, 0.991, 1.006, same hash: the merge of main costs nothing | exact | — | — |
| 47 | 11-23 | Today's algorithm changes at equal time: this morning's best (m=8, finishes at depth 1) against the current best (m=4, `fin=0`) on the same binary. Per 1,000 rollouts: 51.3 vs 19.2 s at bag 8–19, 37.0 vs 17.9 s at 4–7, so equal time at bag 8–19 is 3,000 vs 8,000. Bag 8–19, game 220000 | approximate | **B − A +1.84 win% (SE 0.72), 95% +0.43 to +3.24, 50 positions (37 differ, 23 nonzero)** | today's changes hold together |
| 48 | 11-24 | Pool shift at equal time: A = best + `-poolshift 1` at 6,750 rollouts, B = best at 8,000, bag 8–19, games 240000 and 250000 (merged build) | approximate | same time (ratio 0.999); pool shift − best −0.18 (SE 0.18), 95% −0.53 to +0.17, 82 positions: its gain came from the extra time | **no** (main not merged for it) |
| 49 | 11-24 | `fin=0` was tested only at bag 4–19. At bag 1–3 the caches make finishes cheap: 6.5 s per choice with them, 9.6 s with `fin=0` (10 positions, 1,000 rollouts). Gate: A = best (`fin=0`) at 8,000, B = finishes at 11,700 (equal time), bag 1–3, games 260000 and 270000 | approximate | results differ at only 4 of 70 positions; B − A −0.72 (SE 0.81) | **no**: `fin=0` at every bag |
| 50 | 11-24 | Idea 19, depth 2 at bag 1–3: 10 positions at 1,000 rollouts take 108 s per choice (76 s with finishes at depth 2) against 9.5 s, 8 to 11 times the cost; at equal time depth 0 would get about 1,000 rollouts | — | not worth a gate | **no** |
| 51 | 11-24 | Where this leaves things: less noise changes choices rarely at either depth (`cv=8` at depth 0, `rounds=2` at depth 1), so rack similarity, another way to cut noise, is unlikely to help; the gains came from what depth 1 plays and how its rollouts are scored (m=4, `fin=0`). The knob space looks exhausted at bag 1–19: the last eleven changes were too rare to matter or no gain. CI checks started | — | — | — |
| 52 | 11-24 | Merge of main (through #1013) into `lamc-phase1`: conflicts in `random_variable.c` (depth 1 plays plus main's leftover values) and `config.c` (both new help functions kept). `config`, `rlamc`, `lamc`, `sim` pass; same choices as v37 (same hash at bag 8–19, 4–7 and 2); full release suite passes. Commit 7b3fb188, pushed | exact | — | yes |
| 53 | 11-24 | Rack similarity, plan step 2 (scratch build, not committed): every uncached depth 1 decision logged (10 positions, best setting, 8,000 rollouts). A play's residual = its mean minus the decision's fit on static equity. For the same play in two decisions on the same board, the correlation of residuals by how many tiles the racks differ: bag 8–19: 0.99 (same rack), 0.32, 0.23, 0.18, 0.15, 0.12; bag 4–7: 0.97, 0.53, 0.44, 0.40, 0.30. A kernel average of the other racks' residuals explains 4% of residual variance at bag 8–19 (38% of evaluated plays have a near rack; R² 0.18 among them) and 25% at bag 4–7 (60%; R² 0.44). By kind of 1-tile swap the correlation is flat (0.25–0.36 at 8–19, 0.50–0.58 at 4–7) except the blank (about 0.2): little for a learned rack distance to gain over tile counts | — | sharing has room at bag 4–7, little at 8–19; learned embedding unpromising | — |
| 54 | 11-24 | Rack similarity step 1, upper bound: best against depth 1 at 4 times the information per decision (`m=8,rounds=6`: 33 plays evaluated instead of 18, twice the rollouts each), same 8,000 depth 0 rollouts, not equal time. Bag 4–7, game 280000 (CPUs 0–4); bag 8–19, games 290000 and 300000 (CPUs 5–9 and 0–4) | approximate | **bag 4–7: results differ at only 7 of 60 positions (16 choices differ); B − A +0.04 (SE 0.13), 95% −0.21 to +0.29.** Four times the information per depth 1 decision changes almost nothing there, so sharing across racks, which at best adds some of that information, cannot help at bag 4–7, where step 2 found the most room for it. **Bag 8–19 (both game ranges): results differ at 11 of 80 positions (17 choices differ); B − A −0.05 (SE 0.13), 95% −0.30 to +0.19: cannot gain 0.2** | **no** at both |
| 55 | 11-24 | Rack similarity concluded. Step 1 bounds what any sharing across racks could add, learned or not: four times the information per depth 1 decision (more plays evaluated and twice the rollouts each) gains nothing at bag 4–7 or 8–19, even unpriced. Step 2 also found little for a learned distance to gain over tile counts. So steps 3–5 (prototype, gate, `rackembedgen`) are not built. The same bound covers anything that only makes depth 1's search find its best play more surely, such as F3 (acquisition rule) and F6 (a better prior) at depth 1: they would need a different reason to help, such as a cheaper depth 1 at equal quality | — | — | **no** |
| 56 | 11-24 | GitHub CI on the merge: everything passed except clang-tidy, with two warnings the merge caused in `config.c` (`config_load_data` at 819 statements, over 800; `struct Config` padding 37 bytes). The rollout search loads moved into `config_load_rollout_search`, and the branch's Config fields reordered (padding 29 bytes). clang-tidy on `config.c` clean; `config`, `rlamc`, `sim` pass. Commit 5af940cf, pushed | exact | — | yes |
| 57 | 11-24 | Defaults and on/off (Josh's question). The current best (`-it 8000 -sfinish true`, LAMC root search, `-rlamc plies=0+1,lamc=1,dcache=1,m=4,fin=0`) against the standard sim at 50,000 rollouts, by bag bin, continuation regret (128 continuations), games 310000 to 370000, with the standard sim's top three printed to test whether its closeness predicts gains. Bag 1–3 left out (PEG's) | approximate | **bag 4–7: +0.41 win% (SE 0.20), 180 positions (69 differ, 37 nonzero), about 2.1 SE**, at 108 s per choice against 11 s. No gain anywhere above: 8–11 −0.29 (0.24), 12–15 +0.12 (0.15), 16–19 +0.06 (0.29), 20–27 −0.58 (0.37), 28–40 +0.07 (0.43), 60 positions each, at 110 to 136 s against 16 to 22 s; bag 8–40 together about −0.13. The standard sim's top-two win% gap does not predict the gain at bag 4–7: the large wins (+5 to +15 win%) come at gaps of 0.2 to 6, where the standard sim is confident and wrong (its rollouts stop short of the end), so gating on its closeness would discard them; only gap ≥ 8 (9% of positions) never differs. A 20–27 rerun on the same games reproduced the first run exactly | one setting at every bag ≥ 4; RLAMC only where rollouts reach a near-empty bag. Next: the per-ply gate `maxbag=7` at bag 8–15 (games 400000, 410000) |
| 58 | 11-24 | Per-ply gate `maxbag=7` (depth 1 decisions only at rollout plies with at most 7 tiles in the bag) on the current best, against the standard sim at 50,000 rollouts, bag 8–11 (game 400000) and 12–15 (game 410000), 60 positions each | approximate | 8–11: +0.12 (SE 0.18), 15 differ, at 118 s per choice against 16 s (full recursive 136 s); 12–15: +0.02 (0.16), 19 differ, at 62 s against 20 s (full recursive 117 s). Neither better nor worse than the standard sim, like full recursive at those bags, at 3 to 8 times its time. The gate halves the cost at bag 12–15 but saves little at 8–11, where most plies 0 and 1 already reach bag 7 | **no** as a default: a smooth switch-off buys no strength where no setting beats the standard sim; RLAMC by root bag 4–7 instead |
| 59 | 11-24 | Renamed to RLAMC everywhere in the code (75eeeb0b): `-rlamc`, `rlamc.c`, `RlamcArgs`, tests `rlamc` and `rlamccr` (environment `RCR_*`), field `horizon_plies` (key `h`). PEG's own lookahead keeps its name. The progress report and the step 2 plan merged into this file | — | `rlamc`, `config`, `sim` tests pass; clang-format, clang-tidy (changed files), circular dependencies and portability clean | — |
| 60 | 11-24 | Spec defaults set to the best setting (Josh): `plies=0+1,lamc=1,dcache=1,m=4,fin=0`, so `-rlamc on` is the best setting. Specs that meant a top-k search now say `lamc=0` (tests, on-demand defaults, help example); the CI test adds `on` and keeps the uncached path with `dcache=0`. The docs' third-level example had never been a top-3 search: a deeper level inherits `lamc=1` (the runs themselves said `lamc=0`) | — | `rlamc`, `config`, `sim` pass | yes |
| 61 | 11-25 | Cross-tables game 55430 (Nigel, AEELLNT, bag 7, NWL23): a shareable comparison page. Found on the way: the repo's `settings.txt` sets `-k1 CSW21 -k2 CSW21`, and loading an NWL game keeps those leaves (English lexica are compatible, so leaves persist), so the first runs used CSW21 leaves; every later run sets `-k1`/`-k2` and `-savesettings false`. With NWL23 leaves, on a fixed list of 13 plays: standard sim B6 ALLEE 84.1 (exch all seven 82.8, 2nd); RLAMC exch all seven 84.6; RLAMC with `fin=1` exch all seven 86.9, Nigel's exch EELLT 85.6 (2nd; 80.2 with `fin=0`). Standard sim with 20 plies: no change (96.6% of 5-ply rollouts already end the game). Over all 313 legal plays the standard sim still picks ALLEE, but 5 of its top 15 are exchanges ranked 132nd–166th by static equity | — | the depth 0 search hands BAI the exchanges on 1 seed of 3: it stops after 4–11 rounds having used about 200–700 of the 24,000 rollouts it may use, at 4 a play, so 4 unlucky rollouts cut exch all seven (34% against about 85% true) | led to 62 |
| 62 | 11-25 | Fixes for the depth 0 search (3d1bd8c2), off by default: `-lamcrefine`, `-lamcfinalz`, `-lamcfinalexch`. On game 55430, 80,000 rollouts, three seeds: `-lamcrefine` alone puts both exchanges in the handoff on every seed and RLAMC picks exch all seven on every seed (84.1–84.5); `-lamcfinalz 1` and `-lamcfinalexch 3` change nothing there. Cost: 1.15–1.35 times the time at 12 threads and about 1.3 times on one thread (search rollouts spread over many plays get fewer decision-cache hits than BAI's) | approximate | gate at bag 4–7, all three on, at equal time (A 10,400 rollouts, B 8,000; per choice B 224 s, A 235 s), games 420000: results differ at only 6 of 60 positions, B − A +0.12 (SE 0.17), 95% −0.20 to +0.45. Most of these positions have 4–6 tiles in the bag, where exchanges are illegal, so the failure the fixes address rarely arises | kept, off by default; judged next on real positions (Nigel survey) |
| 63 | 11-25 | Nigel survey (Josh): his 508 annotated games on cross-tables (anno.php?p=6003), 437 in lexica MAGPIE has (CSW07/12/15/21/24, TWL98/06, NWL23; CSW19, WOW24, TWL15 and NWL18 games skipped), 3,639 decisions with his full rack and bag ≥ 5. Stage 1: the standard sim over every legal play, 200,000 rollouts, newest game first, lexicon and leaves set explicitly. MAGPIE's `load <id>` builds the wrong URL for 4-digit game ids (directory is id/100, not the first three digits); the survey loads local GCGs | — | running | — |
| 64 | 11-25 | Nigel survey, stage 1 check: the standard sim over all of a position's plays (up to 1,000 arms, 200,000 rollouts) can abandon a play after a few unlucky rollouts. Game 60869, Nigel's C6 KHET: 27 rollouts, 37.5%, ranked 29th; simulated with only the sim's top choice, or over all plays from another seed, it is the best play (43.8%). Of Nigel's plays the screen ranked 3rd or lower, 32% had fewer than 1,000 rollouts. So stage 1 only screens: a deviation counts once a focused standard sim (the screen's top 8 plus Nigel's play, 200,000 rollouts) confirms it, and only confirmed ones go to RLAMC. Deviation: Nigel's play 3rd or lower and at least 1.5 win% points behind the sim's choice | — | screen, then confirm | — |
| 65 | 11-25 | Fix 4: `fin=1` against `fin=0` at bag 4–7 (B `fin=1` 8,000 rollouts, A `fin=0` 10,000), games 430000 | approximate | results differ at only 8 of 60 positions; B − A +0.35 (SE 0.34), 95% −0.31 to +1.02; and B still took 1.15 times A's time (495 vs 428 s per choice), so 8,000 against 10,000 was not equal time | **no**: `fin=0` stays the default |
| 66 | 11-25 | Nigel survey, method fixes. (a) The confirming standard sim (9 plays, BAI) also abandoned plays: game 60870, Nigel's O8 DWAM got 48.7% there and 62.8% head to head with the sim's choice; now half of every stage 2 budget is spread evenly over the plays (`-minplayiterations`), each play's rollouts are recorded, and a deviation needs a gap of at least 1.5 win% and 2.5 SE. (b) Many annotators are Nigel's opponents: in 71 of 420 games under half of Nigel's racks are full, and his full racks there are reconstructed from his later plays, with the kept tiles guessed (game 60719, ACKNRRT before TR(A)CK, annotated by his opponent: the three kept tiles are not knowable). Stage 2 skips games where under 80% of his racks before the bag empties are full (78 games). (c) The sims use inference on the opponent's last play (`-sinfer` is on by default), as Nigel would; on 60870/7 it widens the gap from 1.5 to 3.0 | — | stage 2 restarted on these rules, late positions (bag ≤ 20) first; `fin=1` runs only at bag ≤ 15 | — |
| 67 | 11-25 | Nigel survey, first confirmed deviations (stage 2 with every play sampled): 8 positions, Nigel 1.7 to 4.4 win% behind the standard sim's choice on a fixed list (its top 8 plus his play); 6 at bag 30–74, one at 19, one at 7. RLAMC leaves every gap within 0.4 of the standard sim's except game 60870/15 (bag 19, OB(V)E(R)T: 1.7 → 3.6, against him). Rollout depth on the same lists (standard sim, 100,000 rollouts, plies 2 / 5 / 10): one moves toward him all the way (60870/13, bag 30, AVISE against VITAE: gap 5.0 / 2.3 / his play first, 1.1 ahead at 10 plies, while static equity at 10 plies still favours VITAE), two halve (2.0 → 0.9, 1.8 → 0.8), the rest stay; none moves clearly away | — | a lead: does the 5-ply horizon misjudge mid-game positions? | led to 68 |
| 68 | 11-25 | Standard sim `-plies 10` against `-plies 5` at bag 20–35, CSW24, continuation regret; first batch A 30,000 / B 17,000 rollouts (B took 0.87 of A's time, game 440000), second A 30,000 / B 19,500 (B 1.10, game 450000) | approximate | **240 positions (60 differ, 45 nonzero): B − A −0.14 (SE 0.10), 95% −0.34 to +0.07: cannot gain 0.2.** The AVISE case is not a general horizon bias | **no** |
| 69 | 11-25 | Nigel as the judge at bag 5–7: at each of his decisions in reliably recorded games, each method's own decision as the harness makes it (standard sim 50,000 rollouts over the top 100 plays; RLAMC best setting, 8,000 rollouts with the LAMC search over every play), deduped (some games are on cross-tables twice) | — | **62 positions: the standard sim picks Nigel's play at 27 (44%), RLAMC at 21 (34%); of the 21 where they differ, Nigel sides with the standard sim 6 times and RLAMC 0 (two-sided p 0.03).** In the six, RLAMC's finalists have 300–2,000 rollouts each (SE 0.6–1.5 win%) against 10,000–20,000 for the standard sim's leaders, and twice (both under 6% to win) its depth 0 search dropped Nigel's play after 12 and 44 rollouts with no wins | noise or modelling? Final in 70 |
| 70 | 11-25 | Nigel agreement at bag 5–7, final (114 positions) with ablations, each at 8,000 rollouts unless named: standard sim at 50,000 (std) and 8,000 (std8k); the LAMC root search with standard rollouts (lamcroot); RLAMC with depth 1 only at the opponent's reply (rlp0); RLAMC best (rlamc); RLAMC with `fin=1` (rlfin1) | — | Agree with Nigel: std 40%, std8k 42%, lamcroot 46%, rlp0 39%, rlamc 34%, rlfin1 30%. Pairs (only A / only B): std–std8k 2/4, std–lamcroot 2/8, lamcroot–rlp0 9/1, std–rlamc 12/5, std8k–rlfin1 17/3. Rollout count is not it (std ≈ std8k) and the root search is not it (it agrees with him more); the drop comes from depth 1 at the opponent's reply, more so with finishes | agreement with Nigel is not strength: judged in 71–72 |
| 71 | 11-25 | Nigel's clean win% gaps (Josh's question): per position a fixed list (Nigel's play, std's choice, rlamc's choice), each play sampled evenly, scored by the standard sim (30,000 rollouts) and by RLAMC (24,000), all 114 positions | — | **Nigel − the method's own choice, scored by that method: standard sim −2.05 win% (SE 0.45), RLAMC −1.98 (SE 0.43)**; median 0; within 0.5 at 70% of positions; more than 5 behind at 13–17 positions. The two largest checked against the records are real and self-consistent: game 13148 (CSW12, both racks recorded, cross-tables' running totals put FEH on Nigel), EEFHLOR at bag 6, 15 behind: 9C FEH 29 with 2F HEREOF 50 on the board (HA, ET, RE, WO, OF), and his opponent took the lane next turn with 2F FE; game 17087, BEFINOR 72 behind at bag 5: N5 BONFIRE leads by 1, empties the bag and opens the O column, where his opponent (holding both blanks and the J) replied O4 JAseY 93. Cross-scored: each method prefers its own choice (rlamc's choice − std's: −0.42, SE 0.15, scored by std; +0.31, SE 0.17, scored by RLAMC) | the scorer's bias, not the choice, decides the cross-scores; a neutral judge in 72 |
| 72 | 11-25 | Continuation judge (`rlamccr` on given positions and plays, 512 continuations, standard sim continuations at 2 plies and 600 rollouts) on the bag 5–7 positions where the plays differ, every lexicon with its own leaves and tables | — | **RLAMC's choice − the standard sim's: +0.39 win% (SE 0.53), 21 positions (6 better, 7 worse). RLAMC's choice − Nigel's play: +1.31 (SE 0.87), 29 positions (13 better, 8 worse)**; the largest are +20 and +14 | no evidence that Nigel sees something RLAMC misses at bag 5–7; the agreement gap in 70 does not show up as lost equity |
| 73 | 11-25 | Nigel survey, the 20 positions where he trails a method's choice by more than 5 win% (19 distinct: 60680/22 and 60822/22 are one position recorded twice), checked against the records: every one is on Nigel's own line and the tiles he kept are on his next rack; opponents' racks are 82–100% full (transcribed games, not reconstructions). WMP, WIT and RIT built for CSW07, CSW12, CSW15 (WMP from the KWG), WIT and RIT for CSW21, TWL06, NWL23 (RIT 2.6–5 min and 2.3 GB each to build; same sim output with and without on CSW15, 3.2 times the speed) | — | records sound | — |
| 74 | 11-25 | The 19 positions judged by continuation (512 each), Nigel's play against each method's choice, twice: the opponent's rack drawn from the unseen tiles, and the opponent's actual rack from the record (new optional fifth field in the scratch harness's position file). The judge's random rack has no inference while the sims infer the opponent's rack from his last play (`-sinfer`, the CLI default): game 60680, REO against AIA, the judge with a random rack favours REO by 33 win%, with Adam's actual rack (OLERET?, who then bingoed in REO's lane) AIA by 21 | — | **Method's choice − Nigel's play: the method's own sim +11.7 (SE 1.4, standard sim, 17 positions) and +10.2 (SE 1.4, RLAMC, 19); the judge, random rack +4.1 (SE 3.3) and +3.5 (SE 2.8); actual rack +3.3 (SE 3.7) and +5.7 (SE 2.8).** Some gaps are real misses (FIRIE/IGNITE, FOUET/TOGUE, TRAIL/LORD: 11–23 win% by the judge), some the sims' misjudgments (DEIL/MAK even, ANI/FA 14 for Nigel with a random rack). Single positions with the actual rack swing −30 to +43 (one rack) and mean something only on average. No difference between the methods | the sims overstate the large gaps about threefold; nothing here argues for a change to RLAMC. Open question: every RLAMC gate ran with `-sinfer false`, while the CLI default is on, and RLAMC has never been tested with inference |
| 75 | 11-25 | Merge of main through #1024 (c027e831, pushed): out-play check for the static player at bag 1–6 (#1021), pass inference (#999), best-play generation changes (#1023, #1024) and others; `rlamc`, `lamc`, `config`, `sim` pass. The local data predated five in-place rebuilds of the pinned data-20260925 release: every lexicon's leaves (`.klv2`) differed, and the inference temperatures (`<LEX>_inftemp.csv`, #1011) and out-play check weights (`<LEX>_outcheck.csv`) were missing. `data/` updated to the release (replaced files kept in `data/backup_before_release_20261125`), WIT built for TWL98, and the RITs of CSW07/12/15/21/24, TWL98, TWL06 and NWL23 rebuilt from the new leaves. **Every earlier result in this file used the older leaves, without inference temperatures or the out-play check** | — | — | — |
| 76 | 11-25 | Nigel survey rerun (Josh): the 113 distinct bag 5–7 positions, the standard sim and RLAMC both with inference (`-sinfer true`), each game's lexicon and leaves, all tables. Per position each method's own sim (standard: top 500 plays, 50,000 rollouts; RLAMC: `-it 8000 -sfinish true`, LAMC search over every play, `-rlamc on`; MAGPIE's default `-minplayiterations 500` overrides `-it`, so its 100 plays plus Nigel's got 500 rollouts each, 50,500 in all; the losses come from the short list only), then both methods on one short list (the top 5 of both plus Nigel's play, sampled evenly; 30,000 and 24,000 rollouts). Win % saved = Nigel's loss under the standard sim minus under RLAMC. Played-through tiles written without parentheses in a GCG (4627/19, 13G WEB) are matched as wildcards | — | **113 positions: Nigel behind the method's choice, standard sim 2.31 win%, RLAMC 1.91; win % saved +0.40 (SE 0.28).** RLAMC saves more than 0.5 at 25 positions, costs more than 0.5 at 14, within 0.5 at 74; the two methods' stage 2 choices agree at 73. Largest saved: 18165/25 L6 ANI +15.0 (both choose 14A (R)AID; the standard sim puts ANI 32.4 behind, RLAMC 17.3), 60822/22 13H REO +11.8 (RLAMC chooses REO), 2839/18 3I IGA(P)O +9.9. Largest cost: 49019/16 3B ROMAN(ZA) −7.5 (RLAMC prefers K2 AA), 13148/19 9C FEH −7.3, 30270/20 A5 ENZYM −6.9. Where the choices agree (73): +0.47 (SE 0.30), from how the two value Nigel's play; where they differ (40): +0.28 (SE 0.57), with more of the total size (sum of absolute saved 91 against 63). Overall under 1.5 SE from 0 | no evidence with inference that RLAMC judges Nigel's bag 5–7 plays differently on average; page: https://claude.ai/artifact/9Hg6i8w4MEtSeejvwHkTgj; scripts and results in `~/rlamc_survey_backup` |
| 77 | 11-26 | Josh's defaults commit 71b24067 pulled (`-sfinish` on, the LAMC search over every play, RLAMC `h=2,fin=1`) and main merged through #1032 (b433dc50, pushed; `rlamc`, `lamc`, `config`, `sim` pass). Two of Nigel's positions, 55430/21 (AEELLNT, exch EELLT, bag 7, NWL23 as the record says) and 60822/22 (CEINORS, 13H REO, bag 5, CSW24), under the standard sim (no LAMC, no finish) and RLAMC `h=1/2` × `fin=0/1`, with inference, 10 threads; each setting's own sim, then all five on one short list (top 5 of each plus Nigel's play, half the rollouts even; 30,000 / 24,000). Found on the way: MAGPIE's default `-minplayiterations 500` overrides `-it 8000` in RLAMC's own sim (100 plays: 50,500 rollouts), as it did in the survey's (76) | — | **Nigel behind each setting's choice, std / h1fin0 / h1fin1 / h2fin0 / h2fin1: 55430: 10.8 / 6.6 / 1.6 / 1.4 / 1.1** (the standard sim and h1fin0 choose B6 ALLEE; fin=1 or h=2 put the exchanges first or within 1 of it, and h1fin1 and h2fin1 choose an exchange); **60822: 11.9 / 0.0 / 5.6 / 7.2 / 8.7** (h1fin0 chooses REO; the others (A)I(A), CERO, (J)O, all within about 2 of each other, SE 0.6–1.6). Short-list time: 24, 34, 39, 42 s for the four RLAMC settings at 10 threads | two positions only, pulling in opposite directions on h and fin; page: https://claude.ai/artifact/Nu4s6Esj3Pk7zXw61hoFC4 |
| 78 | 11-26 | Why no RLAMC setting's own sim kept Nigel's exch EELLT at 55430/21 (Josh's question). Scratch trace of the depth 0 search (worktree, not committed), new defaults (`h=2,fin=1`), 8,000 rollouts, seeds 1–3. **The surrogate collapses:** the signal variance is a moment estimate (residual variance minus noise) and comes out negative, so it is floored at 1e-6 and the grid tries only multiples of that; every play's predicted standard deviation is 0.1%, predictions are the line in static equity, and the handoff of 101 plays is exactly the top 101 by static equity (EELLT is #162, EELLNT #179, AEELLNT #197; AEELLNT won 0.87 of its 4 rollouts, ALLEE 0.75, and was dropped). With `-sfinish` at bag 7 most rollouts end the game, so a rollout is 0 or 1 (variance about 0.1) and 4 rollouts a play carry a standard error of about 16 win%, which swamps a signal of about 3. The search also stops after 256–672 of its 2,400 rollouts, its top 4 (the top static plays) being stable | approximate | Handoff of the three exchanges, 3 seeds: current: none; `-lamcrefine` alone: none (still collapsed; it refines near a static cut); signal variance by marginal likelihood over an absolute grid (1e-5 to 3e-2) alone: none (the fit chooses sd about 3%, the exchanges sit at the cut, 4 rollouts cannot lift them; one seed still collapses); **both: all three handed on, every seed** (13–41 plays from outside the static top 101). 60822/22 (bag 5) does not collapse (sd 3–15%); REO is static #103 and is handed on at 1 seed of 3 under every variant | proposed: signal variance by likelihood over an absolute grid plus `-lamcrefine` on, gated at equal time at bag 4–7 (log 62 found nothing for `-lamcrefine` when the surrogate was collapsed) |
| 79 | 11-26 | The fix from 78 on the branch (23fe3db5): the depth 0 search chooses its signal variance among fixed values, 1e-5 to 0.1, by marginal likelihood. `lamc`, `rlamc`, `sim`, `config` pass; clang-tidy and cppcheck clean on `lamc.c`. 55430/21, RLAMC's own sim (new defaults, 8,000 rollouts, CLI minimum of 500 a play): without `-lamcrefine` the handoff now holds four exchanges but not the three Nigel-class ones; with it, every strong exchange: AEELLNT 2nd (87.6, SE 1.5), ELLNT 3rd, EELLNT 4th, EELLT 6th (86.2), behind B6 ALLEE 89.1. Time of `-lamcrefine` at bag 4–7 (`rlamcbench`, CSW21, `-rlamc on` (h=2, fin=1), `-it 8000`, 10 threads; `RB_GAME` 1–6 give 3 distinct positions a bag, consecutive pairs being equal) | approximate | **Harness (`-minplayiterations 10`, the same 8,000 rollouts in all): 1.10 times the time per choice overall; bag 4: 1.09, 5: 1.22, 6: 1.03, 7: 1.09; single positions 0.98–1.28.** The search then spends its whole 30% share, so BAI gets about 5,600 rollouts instead of 7,500. **CLI default (`-minplayiterations 500`, 50,000 rollouts): 1.06 (1.02–1.14), one position a bag** | `-lamcrefine` costs about 10%; on by default since 80 (Josh) |
| 80 | 11-26 | 608bc453 (pushed): `gp_fit_by_likelihood` in `gp.c` chooses a fit's signal variance among fixed values (1e-5 to 0.1) and a length-scale multiple by likelihood; the depth 0 search and RLAMC's depth 1 search both call it. Depth 1 had the same flaw: its moment estimate was floored in 32% of fits at bag 5, 74% at bag 12, 96% at bag 7 (a decided position, rollout variance at its floor) (`rlamcbench`, CSW21, `-rlamc on`). With the fix, depth 1 decisions that leave the top static play rise from 27% to 67% at bag 5 and 13% to 27% at bag 12 (`-lamc false`). `-lamcrefine` on by default. New unit test (`lamc`): a smooth signal below the noise. `lamc`, `rlamc`, `sim`, `config` pass; clang-tidy, cppcheck, portability, clean-checkout cycle check clean. Two positions rerun (page Nu4s6Esj3Pk7zXw61hoFC4) with a sixth setting, h=5 fin=1, every column and each sim's time | approximate | **Nigel behind each setting's choice on the short list, std / h1fin0 / h1fin1 / h2fin0 / h2fin1 / h5fin1: 55430: 10.9 / 5.8 / 1.5 / 0.9 / 0.5 / 1.7** (every RLAMC setting but h1fin0 chooses exch EELLNT); **60822: 12.9 / 0.0 / 5.8 / 7.5 / 11.4 / 12.3** (h1fin0 REO, h1fin1 CERO, the rest (J)O). Nigel's EELLT is in 4 of 5 RLAMC own sims (before: 0 of 4); h2fin0 kept 8 exchanges but none of the three strong ones. Time per position, own sim + short list at 10 threads: 55430: 85, 120, 156, 150, 147 s; 60822: 141, 183, 203, 199, 199 s; h=5 costs no more than h=2 with fin=1 | the depth 1 change alters RLAMC's choices a lot and is not gated; a gate at bag 4–7 against 79's code is next |
| 81 | 11-26 | `h=5` by default (Josh), a986caa3, pushed; `rlamc`, `lamc`, `config`, `sim` pass. Plan for RLAMC against the standard sim at every bag stage written (section before Status and history) | — | — | awaiting go-ahead |
| 82 | 11-26 | Review started (Josh): RLAMC_REVIEW_PLAN.md executed; findings in RLAMC_REVIEW.md. Round 1: 10 area reviewers and refuting verifiers (workflow); forced-play audit on 48 of Nigel's positions (6 per bag bin, 4–86). 10 threads, cores 0–9, one shared lock for every run | — | stopped before results (Josh): rack similarity first | — |
| 83 | 11-26 | Rack similarity revisited (Josh). Its rejection (54–55) rested on the upper bound: 4 times the information per depth 1 decision gained nothing. But the depth 1 surrogate was then collapsed (78–80), predictions sat on the static line whatever the samples, so more information could not show. Redo at a986caa3: A = defaults (`-rlamc on`: h=5, fin=1; refine on), B = `-rlamc m=8,rounds=6` (33 plays evaluated, twice the rollouts each), both `-lamc true -sfinish true -it 8000 -numplays 100 -minplayiterations 10`, CSW24, 128 continuations; bag 4–7 (games 600000) then 8–19 (610000), 60 positions each. Bag 4–7, 60 positions (22 differ): B − A win +0.57% (SE 0.48), spread +1.7 (SE 1.1), 3.2 times A's time per choice. Bag 8–19, stopped at 28 positions (7 differ): win +0.17% (SE 0.29). Even with the surrogate working, 4 times the information per depth 1 decision buys no clear gain, and that gain is measured before any charge for B's 3.2 times the time; sharing across racks could recover only part of it | approximate | no gain shown | rack similarity stays out; back to the review plan |
| 84 | 11-27 | Review round 1 (RLAMC_REVIEW.md): 68 findings confirmed, 4 refuted. Fixed, each with a test that fails before the fix: `-sfinish` finished on stale cross-sets when the last rollout ply emptied the bag (84eb2a1e; also the standard sim, bags about 10-30); depth 1 rollouts ending inside h added a stale leftover (52eaaf28; about 1 in 10 late depth 1 decisions changed); zero-sample plays counted as 0% wins at depth 0 (95ef61d0); snoprune/analyze protection and `-lamcreuse` mapping broken after the depth 0 search, two-stage reran the search (5761d801); a pass's equity feature at an empty bag used the KLV (9b037b99); depth 1's prior slope could go negative and pick the lowest static plays (4939f49a, now at least 0). Comments 58cef261, lamc-plan.md a947e9fc, tests f7119a49. Pushed. Forced-play audit at a986caa3: 0 misses in 32 positions (bag 4-40); restarted at HEAD | approximate | fixes not gated | round 2 running; part 8's strength test runs on top of these fixes |
| 85 | 11-27 | Review round 2 (RLAMC_REVIEW.md), at f7119a49: 23 findings confirmed, 4 refuted. Fixed, each with a test that fails before the fix: contribute tasks took this build's `-sfinish` (on) and a contributor's `-lamc`/`-rlamc`, now off as on main's workers (f4fb450d); a share=1 top-k level rolled bag-emptying candidates out h=5 with the finish against one-reply estimates, now h=1 without finish (7e60afdb); depth 0 `bagafter` counted the unknown opponent rack as bag, 7 too high (d74dc081); `premium` counted the premium squares a play covers (12228ac6, depth 0 and depth 1); depth 0's prior slope could go negative, as depth 1's did (7987f656); the pass never entered the depth 0 universe (989aff30); refinement aimed at the count-th score overall though 10 places are reserved for static plays (5ca70b79). The reuse test now really reuses one SimCtx, and passes (ece5ae90). Docs and comments 74da4b50. Flagged: depth 0 surrogate cost under `-tlim` with standard rollouts (about 1/12 of BAI's rollout rate in the search), h=5/fin=1 not gated at equal time, two-stage and maxbag/minbag dead code | approximate | fixes not gated | tests 3e06f698 and renames 0fb3089a; full suite, tidy, cppcheck, format, circular deps and portability pass; pushed. Round 3 running at 0fb3089a (10 threads); part 8 runs on top of these fixes |
| 86 | 11-27 | Review round 3 (RLAMC_REVIEW.md), at 0fb3089a: 28 findings after merging duplicates, 2 refuted. Fixed, each with a test that fails before the fix: share=1 also forced h=1/fin=0 on LAMC levels, which ignore share, a regression from 7e60afdb (b619dfbc); `analyze` with `-lamc true` aborted when the actual play was outside the candidates and ranked last (85b8966a); `-lamcmaxbag` counted the unknown opponent rack, 7 off at the command line (8eaca840); a universe cap (`-lamcuniverse`, depth 1's 5,000) still dropped the pass (ff1ecce7); bad `-lamcproposal`/`-lamckernel` reported the feature-set status (2fecbe32). Depth 1 leftovers now include the pool shift as the sim's do, no change with `-poolshift` off (62e7c02b, no direct test: see 2.14). Docs 18fd0a86. Flagged: the depth 1 noise model ignores common seeds, so 36-40% of depth 1 fits collapse onto the static line and play the top static play against their own rollouts (3.07: re-gate pair=1); refinement resamples settled plays at the cut and never a play with 4 unlucky rollouts (3.08); trade-offs 3.16-3.20 (depth 1 length-scale grid, m, part 8's B settings a lottery at bag 5, -lamcshallow, -lamcexplore); LamcCtx.fitted dead; committed code cites the untracked RLAMC.md (3.27) | approximate | fixes not gated | lamc, rlamc, analyze pass; pushed. Test gaps 3.09-3.15 and 2.14 in progress; then round 4 |
| 87 | 11-27 | Round 3 test gaps closed, tests only, each shown to fail on a mutation of the code it covers: the GP log marginal likelihood against a direct computation, and a fit on pure noise staying at the prior (3.11, 9ed86d60); the sim simulates the depth 0 search's candidates (3.12, 76272d5a); depth 1 rollout values, unfinished and game-ending, against the test's own computation, through the switch margin of a top-2 search (2.14, 3.13, 52a036fc); depth 1 rollouts redraw the other rack on common seeds whether it is known or not (3.09, be924770); the search runs only at the named rollout plies, and the standard sim is pinned to a fingerprint (3.14, 3.15, 990d2121); autoplay gives each player its own -lamc, -rlamc and -sfinish (3.10, baca4e9d) | n/a | tests only | lamc 12 s, rlamc 74 s pass; pushed. Round 4 next |
| 88 | 11-27 | Review round 4 (RLAMC_REVIEW.md), at baca4e9d: 11 confirmed, 1 refuted. Fixed: the depth 1 surrogate could not tell apart plays with the same embedding row (anagrams on the same squares) and ranked them by a hair of static equity, not their own rollouts; at an empty bag 15A CLEAT (exact 0.16) was chosen over 15A ECLAT (0.84), and in a user-setting sim a twin of the chosen play had a better mean in 3.9% of depth 1 searches at bag 4-7. Twin offsets now move each such play's mean by its own value against its row's; searches without twins are unchanged (d1fa3c59, test fails before the fix). Two clang-tidy include errors from 62e7c02b and be924770 (50ca1d3a); LamcArgs round comments (7ffd42fd). Flagged: depth 1's per-decision budget is far from saturated but each affordable step buys little (4.05: rounds=4 +1.0, m=6 +1.2 per decision at bag 5 only, to gate at depth 0); dead code -lamccycle, four unread LamcReport fields, unused test constants. Forced-play audit stopped at 30 positions, no misses | approximate | twin fix not gated | rlamc 25 s, lamc 3 s pass; pushed. Test gaps 4.02-4.04 closed, tests only (67ffb64d cached finishes and rollouts match a fresh worker's, 4493abbb a reused context clears its caches, d4ddf07e LAMC with inference); rlamc 21 s, lamc 3 s; pushed. Round 5 next |
| 89 | 11-27 | Review round 5 (RLAMC_REVIEW.md), at d4ddf07e (first attempt lost to the spend limit, rerun): 16 confirmed, 1 refuted. **The twin offsets of d1fa3c59 were a mistake outside an empty bag**: four reviewers measured independently that with tiles in the bag they chose worse depth 1 plays (55430 bag 1-7: -2.17 win%, SE 0.15; paired truth check -0.49 and -0.26 per decision, 3.2 SE combined), better only at an empty bag; the offsets now apply only there (dc84fff1, test fails on d1fa3c59). My round 4 check measured only the empty-bag case and twin choices judged by the same noisy means: next time a fix that changes choices gets a paired truth check at bag 4-7 before it is committed. Fixed: a movegen budget hung LAMC's refinement (758d9c31); cppcheck failures in round 4's tests (730d574a); docs (656559ea). Flagged: the decision cache makes BAI's SE about 2x too small at bag 5 with inference (5.06; dcache=0 or empty-bag-only caching, to gate); the search can spend a player's whole movegen budget | approximate | dc84fff1 restores pre-d1fa3c59 ranking at bag 1-7 | lamc, rlamc, movebudget pass; pushed. Test gaps 5.03-5.05 closed, tests only (b426b321 BAI's seeds differ from the search's, 1b7e501e first pool and keep step, 26a8da7b RLAMC with the census); lamc, rlamc, censusrollout, movebudget pass; pushed. Round 6 next |
| 90 | 11-28 | Review round 6 (RLAMC_REVIEW.md), at 26a8da7b, 12 threads (resumed twice after the spend limit): 15 confirmed (13 distinct), 2 refuted, **no bug that changes choices**. Fixed: the twin tests now run the depth 1 search with the finish, as users do; both choices hold and each test still fails on its defect (9a5aee9f); docs (census test specs, the rollout key's leave term, lamc-plan open question 9) and a code citation of the untracked review file (44c1e5cc). Seven test gaps, each a mutation that passes every test and changes choices: depth 1 posterior vs raw means, first-pool static seeds, pooled noise, UCB direction, decision cache key; depth 0 keep ranking, refinement pool criterion. Flagged: **at empty-bag depth 1 decisions, m=1 with pool 32 (about 90 exact plays for the same 96 rollouts) cut regret 0.032 to 0.016 (60822) and 0.029 to 0.0066 (55430) at about 1.3x the time; to gate at bag 4-7** (6.09); the rollout key's leave term only costs cache hits (6.11) | approximate | no choice changes committed | censusrollout, rlamc pass; pushed. Test gaps 6.02-6.08 closed, tests only (b2ff60e0, 8035730e, 8993b527, 2fb35e3b, 18daa44d, 7f026a1d, 06f664f5; test-only getters in lamc/rlamc), each mutation-checked; lamc, rlamc pass; pushed. Round 7 next |
| 91 | 11-28 | Review round 7 (RLAMC_REVIEW.md), at 06f664f5, 12 threads: 10 confirmed (8 distinct), 3 refuted, **no bug**. Four test gaps, each a mutation that passes every test: depth 0 acquisition direction (2.11's open part); depth 1 prior line's precision weights; a depth 1 finish after a horizon ply on stale cross-sets (the twin of 1.04; changes a bag-4 sim's top play); depth 0 candidates from never-sampled plays (-lamcfinalall; 60 of 100 change at 55430). Flagged: keep `switch` as a test instrument (six tests read value gaps through it), remove `-lamcfloor` (never binds), merge the universe, embedding and first-pool code of the two depths with 1.31. Docs: the rounds also end when the surrogate is full (9aea0cee). A refuted report of a failing lamc test came from a run without testdata/ | approximate | none | test gaps closed, tests only (5a2e4f8b, 358947eb, 823bd7e7, 9d8635f5), each mutation-checked; lamc, rlamc pass; pushed. Round 8 next |
| 92 | 11-28 | Review round 8 (RLAMC_REVIEW.md), at 9d8635f5, 12 threads: 8 confirmed, 2 refuted, **no bug that changes choices**. Fixed: depth 1 rollouts skipped the last ply's cross-set update only with the finish off; they now use the sim's bag test, shared as bag_letters_after_play (identical results, within-noise time; 048a1b86); the pass equity header, a note that -lamcrounds 12 cannot bind at -lamcevaluated 128 (172276cc); leftover Ncr names and terse locals (517beece). Three test gaps, each a mutation that passes every test: the depth 0 length-scale grid (1x only swaps 8-15 of 100 candidates), the depth 0 search rolling out as the sim does (-rlamc, -sfinish, -plies), the stability stop. Flagged: raise -lamcrounds with 1.62's -lamcevaluated 256. Refuted: depth 1 seed-set bias (part of 3.07), new 1.60 evidence. | tests 88412273, c082fa6d, 42384b96, each mutation-checked |
| 93 | 11-28 | Review round 9 (RLAMC_REVIEW.md), at 42384b96, 12 threads: 9 confirmed, 0 refuted. **Fixed, changes choices:** at an empty bag depth 1 now chooses by the plays' exact values (e15e8476): the rollout variance floor made the posterior pick a lower-valued play in 17-21% of empty-bag decisions at 55430/21 and 60822/22, each fixed to the best exact value (spread only, 0.0013-0.0017 utility). With -lamcfinalz > 0 refinement measures distance from the selection score (36fc1ff9; default unchanged). Also fixed: -sfinish scores every ended game without leftover (721f0aae; the equity stat, and the utility with -smargin), an unused include (87ac0712), the -rlamc help (ef3cee44). Test gaps: the depth 1 length-scale grid, a two-level reused context. Flagged: one play per embedding row in depth 1 acquisition with tiles in the bag (twins take 3-18% of new slots), remove the top-k diverse pick | tests 3ff2f41f, 660360de, each mutation-checked |
| 94 | 11-28 | Review round 10, the last (Josh): no mutation testing or test-gap findings from this round on. At 660360de: 7 confirmed (5 distinct), 3 refuted, **no bug**. Fixed: a clang-tidy include and index in 3ff2f41f's test (745ecace); docs for e15e8476, 36fc1ff9 and 721f0aae (122635f9); the decision cache's saving here. Flagged: twins take 6-9% of depth 0's new surrogate slots (the depth 0 version of 9.00). Every open question is now in RLAMC_DECISIONS.md; the end-of-loop CI checks are left for Josh | — | review ended | decisions to Josh |
| 95 | 11-29 | Phase A of Josh's decisions (RLAMC_DECISIONS.md), at 1043db38. Removed every rejected or untested option and harness (894071bf..e0d85e91, 14 commits, -3,300 lines; identical results at 8 CLI fingerprints, both rlamcbench tables and the suites). Merged the two searches' duplicated code into lamc_common.c (identical). Behaviour changes: the depth 0 search keeps to its rollout share (top 5 unchanged at the fingerprints); it is skipped when every handed-on place is reserved; addmoves plays are always simulated; depth 1 scores unfinished rollouts as the sim does (1.7; chosen play and top 3 unchanged at the fingerprints that change); RLAMC-only sim defaults: -minplayiterations 50 and -tlim 180 unless set, no -it cap. Tests for every play feature and every -rlamc key. Committed files cite docs/lamc-plan.md, not RLAMC.md | — | done | Phase B: screens, then bag 4-7 run |
| 96 | 11-29 | Phase B screens at 1b8581be (bag 4-7). **Depth 0 handoff**, 80 generated CSW24 positions (games from 400000), standard rollouts as a proxy: reference = standard sim of up to 500 plays at 2M rollouts; each variant's 100 handed-on plays at -it 25000 scored by the reference's best play handed on. Default search: best handed on at 75/80, mean loss 0.165 win% (static top 100: 68/80, 0.260). Paired gain over the default: -lamcevaluated 256 -lamcrounds 24 +0.10 (SE 0.07, better at 2, worse at 0); -lamctwins +0.03 (0.03); -lamcrefinecap 24 +0.03, 40 0; -lamcshallow 8 +0.02 (0.08); -lamcexplore 0.2 and 0.5: the same good plays handed on (0). **Depth 1 decisions**, rlamctrace, 120 racks, each choice valued by 1500 common depth 1 rollouts, gain x100 at 60822 (bag 5) / 55430 (bag 7): pair=1 +0.40 (0.34) / -0.09 (0.33); ls4=1 +0.02 / +0.01; twin=1 +0.41 (0.27) / +0.01; pair+twin +0.98 (0.43) / +0.03; rounds=4 +0.91 (0.56) / +0.29 (0.24) at 1.3-1.7x; m=6 +1.09 (0.53) / +0.05 at 1.4-1.7x; pair+m=6 +1.78 (0.59) / +0.26 (0.30). Empty bag, 171 NWL23 positions, exact values: ebm=1,ebpool=32 +5.9 (1.4) at 6.8x the decision's time; ebpool=16 +2.5 (0.9) at 2.1x. Dropped: ls4, -lamctwins, -lamcrefinecap, -lamcshallow 8, -lamcexplore changes | — | screened | stack arm: pair, twin, eb, dcache=2, plies=0+1+2, -lamcevaluated 256 |
| 97 | 11-29 | Bag 4-7 head-to-head, batch 0 (positions 0-59, CSW24 games from 500000, inference on, 512 continuations, 12 threads). A standard sim -it 50000; B RLAMC defaults -it 25000; C the stack (pair, twin, ebm=1 ebpool=16, dcache=2, plies=0+1+2, -lamcevaluated 256 -lamcrounds 24) at -it 11800; D = C + rounds=4 at -it 7700 (dropped by Josh after this batch). Equal time held: B 462 s, C 465 s a choice (A 12.5 s). Random-rack judge, win% x100: B-A +0.66 (0.69); C-A +0.21 (0.72); C-B -0.45 (0.38); D-B -0.58 (0.30); D-C -0.12 (0.36). Actual-rack judge: B-A +0.79 (1.32); C-B -0.77 (0.50). Every arm agrees at 30 of 60. Stopping rule (both C-B and B-A exclude 0 or within ±0.6) not met | — | running | batch 1 (A, B, C) |
| 98 | 11-29 | Bag 4-7 head-to-head, batches 0-1 combined (120 positions; arm D left out). Equal time held: B 510 s, C 528 s a choice (A 13 s). Random-rack judge, win% x100: **B-A +1.03 (0.51), 95% +0.04 to +2.03**: RLAMC beats the standard sim at bag 4-7 and B-A meets the stopping rule; C-A +0.40 (0.48); C-B -0.63 (0.34), 95% -1.29 to +0.03, not met but C is not better. Actual-rack judge: B-A +0.24 (0.99), C-B -0.65 (0.83). Every arm agrees at 58 of 120. Per Josh, C is split: C1 = B + pair, twin, ebm=1 ebpool=16, dcache=2 (how depth 1 chooses); C2 = B + plies=0+1+2, -lamcevaluated 256 -lamcrounds 24 (where and how much it searches), each at equal time to B, in batch 2 with A and B | — | split | time C1, C2; batch 2 (A, B, C1, C2) |
| 99 | 11-29 | Bag 4-7 split, batch 2 (positions 120-179): B RLAMC defaults -it 25000; C1 = B + pair, twin, ebm=1 ebpool=16, dcache=2 at -it 12900; C2 = B + plies=0+1+2, -lamcevaluated 256 -lamcrounds 24 at -it 20000 (timing at 25k on 12 positions: B 325 s, C1 628 s, C2 406 s). Equal time held: B 499, C1 490, C2 478 s a choice. Random-rack judge, win% x100: C1-B -0.29 (0.19), 95% -0.66 to +0.09; C2-B +0.12 (0.22), -0.31 to +0.56; C2-C1 +0.41 (0.27). Both meet the ±0.6 rule at 60 positions: C1 is not better (out), C2 no worse and ahead (in). **B-A over all 180 positions: +0.75 (0.34), 95% +0.08 to +1.43; spread +1.39 (0.62)**; actual-rack judge +0.27 (0.68). C1 split further on top of C2: C2a = C2 + pair, twin; C2b = C2 + ebm=1 ebpool=16, dcache=2, against B and C2 | — | C2 in, C1 out | time C2a, C2b; batch 3 (B, C2, C2a, C2b) |
| 100 | 11-30 | Bag 4-7 split of C1 on top of C2, batch 3 (positions 180-239): R = RLAMC defaults -it 25000; C2 -it 20000; C2a = C2 + pair, twin at -it 18800; C2b = C2 + ebm=1 ebpool=16, dcache=2 at -it 12700 (timing at 25k: R 325, C2 406, C2a 432, C2b 641 s). Equal time held: 488 / 498 / 530 / 478 s a choice. Random-rack judge, win% x100: C2-R +0.76 (0.46) (with batch 2, about +0.24 (0.20)); C2a-C2 -0.04 (0.03), only 5 of 60 choices differ; C2b-C2 +0.06 (0.26), 95% -0.44 to +0.57. Actual-rack: C2a-C2 -0.60 (0.47); C2b-C2 +1.31 (1.08). Both meet the ±0.6 rule. pair+twin: no effect, out. eb16+dcache=2: a wash on top of C2 at twice the time, and with C1's -0.29 (0.19) in batch 2 the pooled estimate leans negative (about -0.17 (0.15)): out (agent's call). **Final RLAMC: defaults + plies=0+1+2 + -lamcevaluated 256 -lamcrounds 24 + -lamctwins (1.3)**, at -it 20000 for part 8 | — | final config | part 8, bag 8-11 |
| 101 | 11-30 | Part 8, bag 8-11, batch 0 (positions 0-59, CSW24 games from 500000): A standard sim -it 50000 against the final RLAMC (-it 20000, plies=0+1+2, -lamcevaluated 256 -lamcrounds 24, -lamctwins). RLAMC took 1,065 s a choice (A 19 s), twice its time at bag 4-7. Random-rack judge: RLAMC-A +0.16 win% (0.31), 95% -0.45 to +0.77; spread -0.84 (0.68). Actual-rack: -0.33 (0.87). Both arms agree at 44 of 60. Not decisive | — | done | batch 1 |
| 102 | 11-30 | Cleanup, pushed (2f50da11..f3138f1b). Removed the losing options: -lamcrefinecap, dcache=2 (reverts), and the depth 1 keys twin, ls4 and pair (-399 lines; default results identical at the 8 CLI fingerprints). Fixed an unused parameter the dev build stopped on (since 78a900b8). New defaults: RLAMC plies=0+1+2, ebm=1 ebpool=16 (ebpool=32 and ebm=0,ebpool=0 still available); with RLAMC on and unset, -lamcevaluated 256 and -lamcrounds 24 (standard -lamc keeps 128/12: time measured only with RLAMC); -lamctwins on for every LAMC search. Tests updated for the defaults; rlamc, lamc and sim pass; dev build compiles | — | done | part 8 bag 8-11 batch 2 |
| 103 | 11-30 | Part 8, bag 8-11, batches 1-2 (positions 60-179), same arms as row 101. RLAMC took 1,191 and 1,217 s a choice (A 19 and 23 s). Random-rack judge, win% x100: batch 1 +0.45 (0.33), batch 2 +0.03 (0.22). All 180 positions: RLAMC-A +0.21 (SE 0.17), 95% -0.11 to +0.54; spread +0.18 (0.39); actual-rack +0.46 (0.57). The arms agree at 127 of 180. Not decisive, so by Josh's rule part 8 ends here: bag 12-15 and 16-20 do not run. RLAMC is at most slightly ahead at bag 8-11, at about 57 times the standard sim's time | — | done | final notes |
| 104 | 11-30 | Merged #1041 (the `rsimulate` command) into the branch (fast-forward, beea6329). CI fixed and passing at de3c059b: four help summaries over 100 characters, `config_load_data` over 800 statements (board display options moved to a helper), `Simmer` padding, widening casts in `lamc_test.c`. PR #956 title and description rewritten. Nigel's two positions (55430/21 AEELLNT, NWL23; 60822/22 REO, CSW24) under `sim` and `rsimulate` at every default (lexicon and leaves set; Nigel's play added; 12 threads; release build) | — | **AEELLNT:** both choose B6 ALLEE (86.3 / 86.5); exch EELLT 75.9 / 76.6 (10th / 7th by win%). **REO:** sim chooses 7K (A)I(A) 68.4, REO 3rd 62.5; RLAMC chooses 13I ECO 44.5, REO 2nd 43.8 (SE 0.2 each). RLAMC rates REO's position about 24 win% lower. Times: sim 0.7 / 1.1 s, RLAMC 36 / 157 s. `rsimulate` leaves `-lamc` off, so neither sim saw plays outside the static top 100 except Nigel's | page: https://claude.ai/artifact/2rRtSCNRXD9MQ3bjesHaQf | — |
| 105 | 11-30 | Why the exchanges left the top at 55430/21 AEELLNT (Josh's question). Same setup as 104, varying one thing at a time | — | (1) **Candidate list:** the defaults sim the top 100 plays by static equity and `rsimulate` leaves `-lamc` off, so the strong exchanges (static #160-200) were never simmed. With `-numplays 500` (all 313 plays) the standard sim has 7 exchanges in its top 10 (ALLEE 87.0, exch AEELLNT 81.8), as on 11-26. (2) **Ply 2:** RLAMC over all plays: `plies=0+1+2` (default since f3138f1b): ALLEE 84.9, best exchange ELLNT 77.7 (3 exchanges in the top 10); `plies=0+1`: exch AEELLNT 87.8, EELLNT 87.2, EELLT 86.8 (8 in the top 10); `ebm=0,ebpool=0` changes neither (85.0 / 79.4; 86.9 / 86.4). Searching ply 2 (the opponent's second play) costs the exchanges about 10 win% and ALLEE about 2. Side finding: the generated exch EELLT has static equity 0.77 and the same play from `addmoves` -1.91, and both are simmed | — | which valuation is right is open: a continuation judge on this position would say | — |
| 106 | 11-30 | Josh: `-numplays` default 300 (a6e73ac9); the addmoves bug fixed (fbc2ab81: validation left out PAT's utility correction, so an exchange typed with addmoves got another equity and was listed twice; move_list_move_exists now ignores equity; both bugs also on main); the RLAMC harnesses start from the CLI's defaults (4fc56a12: they had the unit tests' settings, PAT off, no census, no pre-endgame adjustments or outplay check, inference with no margin, so every earlier rlamccr result, part 8 included, was measured in a configuration users do not run). AEELLNT (55430/21) judged by continuation (scratch harness: a position file of given plays, 4,092 continuations each, CLI defaults, opponent racks from the CLI's inference of J11 (WO)E 6) | — | **Judge: ALLEE 85.9%; exch EELLNT +1.4 (SE 0.6), AEELLNT +0.1 (0.6), EELLT -0.7 (0.9).** Without inference ALLEE led by 3.3-5.1. Ply ablation (8 plays, 2,000 rollouts each, CLI): mean distance from the judge 0+1 1.0, 1 1.5, 0 3.0, 0+1+2+3 3.6, 0+1+2+3+4 4.9, 0+1+2 8.0, standard sim 8.0. Mechanism (240 sampled rollouts a play, opponent's ply 2 static vs searched): after an exchange the searched ply 2 costs Nigel about 5 win% by the neutral judge (real: blocks, passes, keeps a bingo) and about 11 in RLAMC's static continuation (the rest exploits Nigel's static reply); after ALLEE 0 and -0.4 (the game is decided by ply 2) | page: https://claude.ai/artifact/9ddwx2CWFis27q6AZNUV1r | design decision open: A keep 0+1+2, B back to 0+1, C deeper, D even endgame; a bag 4-7 head-to-head under CLI defaults would settle it |
| 107 | 11-30 | main merged into lamc-phase1 (95361e20: #1033-#1040, among them #1036 removing the out-play check and #1038 removing the WIT; the harness's -wit default dropped, 7bed63cb; full suite passes). New branch rlamc-lowbag: first-level keys minbag=k (search only while the bag holds more than k), lowbag=k (search every ply and the finish once the bag holds k or fewer), eg=k (with the bag empty, both players' static plays in the sim's and RLAMC's rollouts are the best of k top static plays after the opponent's best static answer); rlamccr's random-rack judge draws from the inference (RCR_JUDGE_INFER, default on). AEELLNT fixed list (8 plays, 2,000 rollouts each, CLI defaults), distance from the inference judge | — | 0+1 1.0; 0+1+2 8.0; 0+1+2,minbag=1 2.7 and 0+1,minbag=1 2.3 (depth no longer matters, half the time); minbag=2 8.1 (RLAMC almost off after an exchange, like the standard sim); lowbag=1 or 2 4.6 at both depths (0+1 and 0+1+2 identical: every low-bag ply searched), still about 4.6 against the exchanges, so the searches' own static rollouts or RLAMC's empty-bag search remain biased | — | eg under test; 60-position bag 4-7 batch running (arms 0+1, 0+1+2, 0+1+2 minbag=1, 0+1+2 lowbag=1) |
| 108 | 11-30 | rlamc-lowbag: eg=8 (2-ply greedy at an empty bag, both players, sim and RLAMC rollouts) on the AEELLNT fixed list, alone and with minbag=1 and lowbag=1 (2 cores) | — | Distance from the judge: 0+1+2,eg=8 5.0 (from 8.0); 0+1,eg=8 0.7; 0+1+2,minbag=1,eg=8 1.9; 0+1+2,lowbag=1,eg=8 2.1 and 0+1,lowbag=1,eg=8 1.8 (from 4.6: depth no longer matters). eg costs 6-9 times the time of the same setting without it (a full move generation, 8 game copies and 8 replies at every empty-bag static play in RLAMC's rollouts) | — | needs a cheaper eg (fewer candidates, only in the searches' rollouts, or cached by position) before a strength test |
| 109 | 12-01 | rlamc-lowbag (860c3a12) bag 4-7 batch: 60 positions (CSW24 autoplay games from 500000), CLI defaults, `-plies 5 -it 20000 -lamc true -sfinish true`, 10 threads; judged by rlamccr's random-rack judge with inference, 512 continuations. Arms: A 0+1, B 0+1+2, C 0+1+2,minbag=1, D 0+1+2,lowbag=1 | — | Win% minus A (SE): B +0.28 (0.66), C +0.18 (0.52), D +0.28 (0.66); spread: B +2.1 (1.1), C −0.3 (1.1), D +2.1 (1.0). D and B differ at 9 of 60 positions and are level (0.00, SE 0.05). Seconds per choice: A 686, B 809 (1.18x), C 394 (0.57x), D 900 (1.31x). Every arm agrees at 26 of 60 | At bag 4-7 no fix is measurably worse than 0+1 or than 0+1+2: the exploitation lives at bag 0-2 and costs nothing measurable here. minbag=1 keeps the strength at 0.57x the time of 0+1 | minbag=1 is the cheapest fix that passes "deeper is never worse" on AEELLNT (2.7 vs 2.3) and is level at bag 4-7; next: the cheaper eg, then an equal-time head-to-head |
| 110 | 12-01 | Josh chose lowbag; no bag 4-7 head-to-head at equal time | — | RLAMC's default becomes `plies=0+1+2,lowbag=1` (RLAMC_DEFAULT_LOW_BAG; `lowbag=-1` and `minbag=-1` now parse, meaning never and any bag). rlamc and config tests updated and passing | — | minbag and eg stay as keys, off by default |
| 111 | 12-01 | AEELLNT fixed list (as rows 104-108, 6 cores each): higher lowbag, and a cheaper eg | — | lowbag 1, 2, 3, 4 and 7 with 0+1+2: 4.62, 4.65, 4.64, 4.64, 4.64 from the judge (after an exchange the bag is nearly always empty by ply 3, which lowbag=1 covers; what is left is in the searches' own rollouts). eg=8 uncached 342 s, cached by position 353 s with identical values (positions rarely repeat: the cache was dropped). New key egply=k: eg only at the first k static plies after the searched play in the searches' rollouts, the rest and the finish static. With 0+1+2,lowbag=1: no eg 4.62 (66 s); eg=8 2.14 (342 s); eg=4 2.11 (266 s); eg=2,egply=1 3.54 (126 s); eg=3,egply=1 2.81 (139 s); eg=4,egply=1 2.06 (150 s); eg=4,egply=2 2.17 (180 s); eg=8,egply=1 2.38 (199 s). 0+1,lowbag=1,eg=4,egply=1: 1.97 (142 s); 0+1 alone 1.05 (59 s) | With lowbag=1,eg=4,egply=1, 0+1+2 and 0+1 agree (2.06 and 1.97): deeper is no longer worse here. Single runs; differences under about 0.4 are noise | eg=4,egply=1 is the cheap eg; next, its cost and value at bag 4-7 |
| 112 | 12-01 | Josh asked why 0+1+2 is still worse than 0+1 on AEELLNT and whether the judge is right. (1) Noise floor: seeds 7, 11, 13, 17 on the fixed list. (2) eg cost at bag 4-7 without a judge: 15 positions, `-plies 5 -it 20000 -lamc true -sfinish true`, 10 threads, A 0+1+2,lowbag=1 against B A plus eg=4,egply=1 | — | (1) 0+1 (lowbag=-1): 1.05, 1.14, 0.92, 1.14, with the exchanges about 0.9 above the judge. 0+1+2,lowbag=1,eg=4,egply=1: 2.06, 1.68, 1.52, 2.64 (mean about 2.0), with the exchanges about 2.0 below it. The gap is real, and the two miss in opposite directions. (2) A 889 s a choice, B 1,550 s (1.74x); 3 of 15 choices differ | Whether 0+1 is closer depends on the judge, whose continuations are 2-ply sims with static rollouts at bag 1-3, the zone the dispute is about. eg=4,egply=1 costs 1.74x at bag 4-7 | A stronger judge (PEG at bag 1-2) on AEELLNT; the default PEG settings were over 90x the old judge, so cheaper PEG settings are being timed |
| 113 | 12-01 | A stronger judge on AEELLNT (twelve copies, 2,400 continuations, 12 threads, 2 h 4 min): the continuation players run PEG at bag 1-2 (no nested lookahead, halving from the top 8; at the CLI defaults PEG was over 90x the old judge, about 15x with these), the 3-ply endgame at bag 0, 2-ply sims otherwise. Harness knobs RCR_PEG_BAG, RCR_PEG_NESTED, RCR_PEG_TOP, RCR_JTRACE (scratch worktree) | — | Win%: ALLEE 74.9 (old judge 85.9); AEELLNT 85.8, EELLNT 87.5, EELLT 85.9 (about as before). Minus ALLEE: +10.9 (1.1), +12.6 (0.6), +11.0 (1.0); every copy has ALLEE 5 to 16 below. Traced 240 ALLEE continuations under both judges: 84.6% against 75.4%, 40 wins became losses and 19 losses wins. After ALLEE the bag holds 2 with the opponent to move, and PEG fishes for an out-bingo, e.g. ADEELTT plays 8K (YE)TT 7 (old judge: 3H (D)E 7), draws to ADEEILS and goes out with 14D AEDILES 73 (a win by 85 becomes a loss by 10). The PEG player reasons over the unseen tiles (opp_rack_known false). Distances against this judge: 0+1 10.3 (seeds 10.1-10.6); 0+1+2,lowbag=1,eg=4,egply=1 12.8-13.9; 0+1,minbag=1 13.5; 0+1+2,minbag=1 13.9; 0+1+2,lowbag=1 15.9; 0+1+2 19.3; standard sim 19.2 | Nigel was right: the exchanges beat ALLEE by about 11. Every sim setting misses most of it, because none of them plays bag 1-2 the way PEG does; the order of the settings is unchanged, so 0+1 being closest is not an artefact of the old judge, but all of them are about 10 or more off | Ask Josh: bag 4-7 batch with this judge is about 15x the old judge's cost; whether to put a PEG-like player at bag 1-2 into the rollouts |
| 114 | 12-01 | Josh: build PEG-like play at bag 1-2 inside the rollouts. The scratchpad was cleared mid-afternoon: the judge's position-file mode and PEG options (never committed), the scripts and outputs were lost and rebuilt from the transcript, now in test/rlamc_test.c (RCR_POS_FILE, RCR_LAST_MOVE, RCR_PEG_BAG, RCR_PEG_NESTED, RCR_PEG_TOP, RCR_PEG_SIDE, RCR_RULE) and ~/rlamc_work | — | The rebuilt old judge on AEELLNT (1,200 continuations): ALLEE 88.1%, exchanges minus ALLEE -0.9, +0.5, -1.2 (old run +0.1, +1.4, -0.7): it agrees within noise | — | — |
| 115 | 12-01 | Which side's PEG play makes ALLEE lose (PEG judge, ALLEE against exch EELLNT, 1,200 continuations each) | — | PEG for neither: ALLEE 88.1%, EELLNT +0.5 (1.0); mover only: 90.7%, -1.7 (1.0); opponent only: 73.0%, +14.3 (1.3); both: 74.9%, +12.6 (0.6). PEG's play for the opponent's ADEELTT right after ALLEE (bag 2) is 8K (YE)TT, winning 16.7% for it (the 2-ply sim plays 3H (D)E) | The whole effect is the opponent's bag 1-2 play after ALLEE: fishing for an out-bingo | Build the rule for it |
| 116 | 12-01 | The pre-endgame rule, key peg=k (off by default): with 1 to k tiles in the bag, the sim's rollouts play the play with the best mean over every way the unseen tiles could lie between the bag and the other rack, each played out greedily (static, with the eg rule over pegeg plays at an empty bag); never sees the other rack; cached by board, rack and scores. Judged as the opponent's player in the PEG judge (opponent side only, 1,200 continuations) | — | ALLEE / EELLNT minus ALLEE: rule pegk=8 88.6% / +0.2; pegk=64 86.4% / +2.2; pegk=64 with a static defender, win% ranking (pegwin=1) or both: 86.3-86.5% / +2.2-2.5; every play (pegk=1024): 73.9% / +14.1 (1.4). PEG greedy stage only: 74.4% / +13.5; PEG greedy plus one 2-ply stage of 2: 73.5% / +13.8. Diagnostic (rlamcpeg) on six opponent racks: the best plays are one- and two-tile fishing plays ranked 14th to 322nd by static equity (with the unit-test defaults, PAT off; 12-02: rlamcpeg now starts from the program's); the top 8 static plays win 0-11% for the opponent, its best 14-39% | Breadth is everything: the greedy evaluation is enough (PEG's endgame stages add little), the defender and the utility do not matter. Screens by leave value, by the union of equity and leave lists, by bingo-prone leaves, and by the best play per leave all miss the best play on some racks; scoring every play costs about 0.9 s a bag-2 decision | A cheaper screen |
| 117 | 12-01 | The rule in the sim, AEELLNT fixed list, 6 cores, distance from the PEG judge (exchanges minus ALLEE +10.9, +12.6, +11.0) | — | 0+1 alone 10.32 (46 s). Rule at every ply: pegk=8 11.66 (160 s), 32 12.86 (902 s), 64 13.01 (1,388 s). Every play, only at ply 0 (pegply=1, the reply to the candidate): 0+1 1.08 (1,338 s; ALLEE 74.2%), 0+1+2,lowbag=1 4.64 (1,301 s). Choosing the plays by a LAMC search over the play features (peglamc=1, Josh's suggestion): pool 8 8.77 (114 s), pool 16 7.87 (184 s); on the six racks it found the best play 1 and 3 times of 6. Scenario screen (every play valued on every pegscreen-th scenario, the best pegfinal exactly): 4 and 8 0.85 (359 s), 8 and 16 0.84 (253 s); on the six racks 4/8 loses nothing at about 0.15 s a decision | With the rule at ply 0 and the scenario screen, 0+1 is 0.84 from the PEG judge (from 10.3) at 5.5x the time | Bag 4-7 batch judged by the PEG judge |
| 118 | 12-02 | Bag 4-7 batch, PEG judge (RCR_EG_PLIES=3, RCR_PEG_BAG=2, nested off, top 8), CSW24, 384 continuations, 12 threads, `-plies 5 -it 20000 -lamc true -sfinish true`. A 0+1+2,lowbag=1; B A plus peg=2,pegk=1024,pegscreen=8,pegfinal=16,pegeg=0,pegwin=1,pegply=1; C 0+1,lowbag=-1 plus the same peg. Stopped at 12 of 60 positions (10.7 h) | — | B differs from A on 1 of 12 (M12 QU(I)T for QU(I)N, spread -1.4 (0.8), win 0). C differs on 5 of 12: win -9.4, -10.2, +2.3, 0, +5.7, spread -9.5, -5.0, +3.3, -21.8, -4.1 (per position over the 12: about -1.0% win, -3.1 spread). Seconds a choice, summed: A 11,189, B 37,188 (3.3x; 1.0x to 8.5x a position), C 31,196 (2.8x). The costly positions are at bag 4-6, where many candidates leave 1-2 in the bag at once; the opponent's rack differs each iteration, so the cache rarely hits | C is worse and no cheaper: dropping ply 2 for the rule is out. At bag 4-6 the rule costs about 3x at a fixed iteration count | The cost where the rule is meant to act: bag 7-8 |
| 119 | 12-02 | Bag 7-8 batch, the same judge and settings, arms A and B only. Stopped at 12 of 36 positions (1.6 h) | — | B differs from A on 0 of 12. Seconds a choice, summed: A 14,894, B 17,090 (1.15x; 0.97x to 1.81x a position) | At bag 7-8 the rule costs about 15% and rarely changes a choice | B's settings (0+1+2 with the scenario screen) on AEELLNT |
| 120 | 12-02 | B's settings on AEELLNT (fixed list, 6 cores, seed 7, PEG judge): 0+1+2,lowbag=1 plus peg=2,pegk=1024,pegscreen=8,pegfinal=16,pegeg=0,pegwin=1, with pegply=1 and pegply=2 | — | pegply=1: 6.00 (296 s), exchanges minus ALLEE +4.7, +6.8, +5.0, ALLEE 75.3% and sixth of eight. pegply=2: 7.91 (312 s). For comparison: 0+1+2,lowbag=1 without the rule 15.9 (66 s, row 111); with the rule over every play 4.64 (1,301 s); 0+1 with the rule and the screen 0.84 (253 s) | With the rule the default sim ranks all five exchanges above ALLEE, as the judge does, at 4.5x its time here; 0+1 gets closer but is worse at bag 4-7 (row 118). The rule on our own next play (pegply=2) does not help | Recommendation to Josh |
| 121 | 12-02 | Josh: peg off by default; review every key and constant the branch adds, then "Implement all of your recommendations" | — | Dropped: minbag, lowbag (now the constant RLAMC_LOW_BAG = 1), eg, egply and the greedy endgame rule, pegk, pegscreen, pegfinal, pegply, pegeg, pegwin, peglamc, pegpool, pegrounds, and the harness's RCR_RULE and RCR_PEG_SIDE. peg is now 0/1 with constants RLAMC_PEG_BAG 2, RLAMC_PEG_MAX_CANDIDATES 1024, RLAMC_PEG_SCREEN 8, RLAMC_PEG_FINAL 16, win% alone, rollout ply 0 only. Check: `plies=0+1+2,peg=1` on the AEELLNT fixed list reproduces row 120's pegply=1 run exactly (distance 6.00, every line identical). The sanitize suite's rlamc test found a signed overflow in the top-k search's margin floor when a pass is the only play (reachable since the lowbag finish searches); fixed, no choice changes. rlamc and config tests pass | The branch adds one key, peg, off by default, and the fixed lowbag | Update PR #1042 |
| 122 | 12-02 | Josh: make constants of the keys a user will not change, and keep a list of what is still to tune (branch rlamc-constants, stacked on rlamc-lowbag) | — | Constants: keep (RLAMC_KEEP 3), seeds (RLAMC_STATIC_SEEDS 3), beta (RLAMC_UCB_BETA 1.0), ebm and ebpool (RLAMC_EMPTY_BAG_SAMPLES 1, RLAMC_EMPTY_BAG_POOL_SIZE 16). Removed with their code: alloc and z (the top-k race allocation) and share (the top-k reply cache), with RLAMC_RACE_MIN_ROUNDS, RLAMC_CACHE_PROBES, RLAMC_MAX_POOL and the totals' cache hits and misses. Kept, against the first recommendation: switch, which about ten tests use to read the gap between a search's values (as RLAMC_DECISIONS.md 4.1 had found), and universe, which the cache tests' scoreless cases use for a two-play LAMC search. The -rlamc help names plies, peg and dcache for users and the rest for development. Keys go from 21 to 13. Check: plies=0+1+2,peg=1 on the AEELLNT fixed list matches row 121's run line for line; rlamc (sanitize, no UBSAN reports) and config pass | Choices unchanged by construction; the section "Still to tune" lists every setting and constant still to measure, with its evidence | — |
| 123 | 12-02 | Josh: drop switch and universe, set the default back to plies 0 and 1, write plies as the last ply searched (1 for 0+1, 2 for 0+1+2), and merge the RLAMC branches into lamc-phase1 | — | plies=N searches rollout plies 0 to N (field last_ply, default RLAMC_DEFAULT_LAST_PLY 1); the '+' form is refused. switch and universe removed. The tests that read value gaps by bisecting on switch now read the top-k search's candidate means (rlamc_get_candidate_mean); the cache tests compare every evaluated play's value fresh and after a warm search, and the decision cache test checks hits; the scoreless cases search every play instead of a two-play universe (positions' values differ by 0.80, 0.69 and 0.011; after a warm search, 0). The spec parser no longer reads an empty value as 0 ("h=" was h=0). rlamc (sanitize, no UBSAN reports), config, lamc, censusrollout, sim and contribute pass | Keys: plies, peg, dcache, and for development m, h, fin, pool, rounds, lamc, k, margin | — |
| 124 | 12-02 | Josh asked for an artifact of the standard sim and the default RLAMC sim on AEELLNT (55430 turn 21, NWL23): d81ba79c, optimized, 12 threads, CLI defaults; `gen`, `sim`; RLAMC arm `-lamc true -rlamc on` (plies=1) | — | Standard: B6 ALLEE 87.64%, exch AEELLNT 80.61 (2nd), EELLNT 77.30, EELLT 77.30; stopped on its statistical threshold after 2.05 s, 151,376 rollouts. RLAMC: ALLEE 84.96, AEELLNT 83.35 (2nd), EELLNT 82.94, EELLT 77.17; 180 s limit, 36,834 rollouts. An earlier run of each had ALLEE ahead of the best judged exchange by 5.7 and 4.3. PEG judge: the exchanges +10.9 to +12.6 | Both sims choose ALLEE; RLAMC is closer to the judge than the standard sim but still on the wrong side. Page: claude.ai/artifact/TEFEX4hxPXQ86zz7kxBrqC (private); data and page in ~/rlamc_work/artifact | — |
| 125 | 12-02 | Josh asked why the exchanges did worse than in the 12-01 plies 0+1 runs, then chose peg on by default for sims whose bag holds 7 or more at the start. Fixed list (8 plays, 16,000 rollouts, seed 7, 4 cores): the 12-01 build 0+1,lowbag=-1, 0+1,lowbag=1, and today's plies=1 | — | Exchanges minus ALLEE (AEELLNT, EELLNT, EELLT): lowbag=-1 +0.5, +1.2, +1.8 (ALLEE 5th of 8); lowbag=1 -5.2, -2.9, -4.6 (ALLEE 1st), identical line for line to today's plies=1; plies=1,peg=1 +4.6, +6.9, +5.2 (ALLEE 6th; 197 s on 12 threads). New: peg=1 by default, and a sim turns it off when its real bag holds fewer than RLAMC_PEG_MIN_ROOT_BAG (7) tiles at the start (simmer_set_rlamc). Test: on this position peg=0 changes the results and the searches with 7 in the bag, and nothing with 6 (an S moved onto the board). Full sim, CLI defaults, 12 threads, `-lamc true -rlamc on`: exch EELLNT first at 83.77%, EELLT 4th 82.36, AEELLNT 10th 79.96, ALLEE 15th 77.37; 25,620 rollouts in 180 s (36,834 without peg). Standard sim (rerun): ALLEE 88.61, AEELLNT 81.08, EELLNT 79.50, EELLT 78.60 | The low-bag rule, not plies, took the exchanges below ALLEE in today's runs. With peg on, the default RLAMC sim exchanges, about half the judge's margin. The page is regenerated (row 124's link) | — |
| 126 | 12-02 | Josh: make RLAMC plain options instead of a spec, keeping the deeper levels | — | -rlamc takes true or false (the spec is refused), -rlamc1 and -rlamc2 set it per player, -rlamcdepth N (1 to RLAMC_MAX_DEPTH 4) sets the levels of recursive search, and each setting is an option: -rlamcplies, -rlamcpeg, -rlamccache, -rlamcsamples, -rlamchorizon, -rlamcfinish, -rlamcpool, -rlamcrounds, -rlamcsearch lamc or topk, -rlamck, -rlamcmargin. Each takes one value per level, comma-separated (a level without a value takes the previous one; more values than -rlamcdepth levels are refused). RlamcLevel is renamed RlamcSettings; the spec parser is removed; config_get_rlamc_args returns the settings. Check, AEELLNT fixed list, the spec build (88dd150f) against the options build: identical for the default, for plies=2,m=6,peg=0,h=3 and for the two-level plies=1,h=3/plies=0,lamc=0,k=2,m=2. config, rlamc (sanitize), lamc, censusrollout, contribute, sim and analyze pass | Choices unchanged by construction | — |
