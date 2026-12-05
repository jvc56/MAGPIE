# RLAMC review: findings

The adversarial review of `lamc-phase1` (plan: RLAMC_REVIEW_PLAN.md). One
row per finding that survived verification; refuted ones are listed per
round so they are not raised again. The loop ends when a round has zero
findings.

From round 10 (11-28, Josh): no mutation testing and no test-gap findings; reviewers read and measure the code for real defects. Round 10 is the last round (Josh, 11-28); its flags join the decisions list.

Kinds: bug that changes choices, bug that cannot change choices, missed-play
risk, test gap, trade-off (for Josh), dead or outdated code (for Josh),
stale doc, style or CI.

## Round 1 (11-27, at a986caa3, 12 threads)

10 area reviewers, then refuting verifiers (3 for bugs that can change
choices and missed-play risks, 1 otherwise): 72 findings, 68 confirmed, 4
refuted. Several reviewers found the same defect; duplicates keep their own
rows and are fixed together. Full findings, cases and votes:
`scratchpad/review/r1.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 1.01 | lamc-search | bug, changes choices | `src/impl/lamc.c:521` | A pool play the time limit cut off before its first sample enters the surrogate as one rollout with a 0% win | fixed 95ef61d0 |
| 1.02 | rlamc-search | bug, changes choices | `src/impl/rlamc.c:1454` | Depth 1 final choice follows a slope fit to noise: with a negative slope it picks the evaluated play with the lowest static equity, often a pass, against its own rollouts | fixed 4939f49a (no direct test: see 1.44) |
| 1.03 | rlamc-rollouts | bug, changes choices | `src/impl/rlamc.c:633` | Depth 1 rollouts that end inside the h plies add a stale leftover leave to the utility | fixed 52eaaf28 |
| 1.04 | sim-integration | bug, changes choices | `src/impl/random_variable.c:760` | -sfinish plays its static finish on stale cross-sets and anchors when the rollout's last ply empties the bag | fixed 84eb2a1e |
| 1.05 | sim-integration | bug, changes choices | `src/impl/config.c:4772` | snoprune with -lamc protects whichever play sits at the old index in LAMC's candidate list; with -lamcfinal smaller than the move list it segfaults | fixed 5761d801 |
| 1.06 | sim-integration | bug, changes choices | `src/impl/lamc.c:1112` | -lamcreuse gives most finalists another play's statistics and move: duplicate plays are simulated and others vanish | fixed 5761d801 |
| 1.07 | sim-integration | bug, changes choices | `src/impl/simmer.c:176` | Two-stage RLAMC (finalists=N) with -lamc true reruns the depth 0 search in stage 2 and throws away stage 1's finalists | fixed 5761d801 |
| 1.08 | gp-features | bug, changes choices | `src/impl/play_feature_equity.c:168` | At an empty bag, a pass's static-equity feature is the KLV value of the full rack, not its endgame equity | fixed 9b037b99 |
| 1.09 | missed-plays | bug, changes choices | `src/impl/lamc.c:438` | When the time limit cuts a depth 0 search round short, plays that got no samples count as sampled plays that lost every game | fixed 95ef61d0 |
| 1.10 | missed-plays | bug, changes choices | `src/impl/simmer.c:309` | With -lamc, snoprune (and analyze's protected actual move) protects whichever candidate sits at the old index | fixed 5761d801 |
| 1.11 | missed-plays | bug, changes choices | `src/impl/lamc.c:1112` | -lamcreuse true duplicates some candidates and drops others, because the handoff list is re-sorted by equity | fixed 5761d801 |
| 1.12 | tests | bug, changes choices | `src/impl/lamc.c:1112` | With -lamcreuse true, the final sim can simulate one candidate twice and drop another | fixed 5761d801 |
| 1.13 | dead-code | bug, changes choices | `src/impl/simmer.c:176` | With -lamc on, the two-stage sim (finalists=N) throws away its first stage and simulates the top N static plays | fixed 5761d801 |
| 1.14 | lamc-search | missed-play risk | `src/impl/lamc.c:1112` | -lamcreuse: finalists are re-sorted by equity, so the sample copy duplicates some plays and drops unevaluated candidates | fixed 5761d801 |
| 1.15 | lamc-search | missed-play risk | `src/impl/lamc.c:1055` | LAMC throws away the sim's move list, so plays added with addmoves are silently not simulated | flagged: protect addmoves plays? (plan 3.2) |
| 1.16 | rlamc-search | missed-play risk | `src/impl/rlamc.c:1610` | With a negative fitted slope, depth 1 acquisition spends rounds 2 and 3 on the plays with the lowest static equity, so the next-best static plays are never sampled | fixed 4939f49a (no direct test: see 1.44) |
| 1.17 | sim-integration | missed-play risk | `src/impl/simmer.c:309` | Plays the user adds with addmoves are discarded by the depth 0 search unless it picks them itself | flagged: protect addmoves plays? (plan 3.2) |
| 1.18 | missed-plays | missed-play risk | `src/impl/simmer.c:304` | With -lamc, plays added with addmoves are dropped unless the search happens to pick them | flagged: protect addmoves plays? (plan 3.2) |
| 1.19 | tests | missed-play risk | `src/impl/simmer.c:300` | No test checks that snoprune and addmoves plays survive the depth-0 search | snoprune tested 5761d801; addmoves flagged |
| 1.20 | docs-style | style/CI | `test/rlamc_test.c:2179` | enum constant declared inside a function body | fixed 58cef261 |
| 1.21 | docs-style | style/CI | `src/impl/gp.c:132` | Single-character and terse variable names in new code | fixed 58cef261 |
| 1.22 | docs-style | style/CI | `src/impl/random_variable.h:44` | Test-only random variable type RANDOM_VARIABLES_TABLE lives in src/ | flagged: keep (precedent NORMAL_PREDETERMINED) or move |
| 1.23 | lamc-search | stale doc | `src/impl/lamc.c:1100` | Two handoff comments no longer match the code | fixed 58cef261 |
| 1.24 | rlamc-search | stale doc | `RLAMC.md:127` | RLAMC.md still gives the depth 1 defaults as h=1, fin=0 and lists a removed constant | fixed in RLAMC.md (11-27) |
| 1.25 | rlamc-search | stale doc | `src/impl/rlamc.c:414` | Two orphaned comments in rlamc.c describe other functions | fixed 58cef261 |
| 1.26 | rlamc-rollouts | stale doc | `src/impl/rlamc.c:651` | An unfinished depth 1 rollout's spread term includes the leftover; the sim's does not, though the docs say they match | doc fixed 58cef261; flagged: score the spread term without the leftover, as the sim does? |
| 1.27 | gp-features | stale doc | `RLAMC.md:115` | -lamclength row still describes the old signal-variance multiples | fixed in RLAMC.md (11-27) |
| 1.28 | gp-features | stale doc | `RLAMC.md:189` | Constants table lists RLAMC_MIN_SIGNAL_VARIANCE (1e-6) as depth 1's signal floor; it was removed | fixed in RLAMC.md (11-27) |
| 1.29 | gp-features | stale doc | `RLAMC.md:119` | 'tiles: tiles placed' does not match the feature for exchanges | fixed in RLAMC.md (11-27) |
| 1.30 | tests | stale doc | `src/impl/lamc.c:1108` | The comment says the finalists are in rank order, but they are sorted by static equity | fixed 58cef261 |
| 1.31 | dead-code | stale doc | `src/impl/rlamc.c:1401` | Duplicated surrogate code in lamc.c and rlamc.c has already drifted; merge it | flagged: merge the two surrogates |
| 1.32 | dead-code | stale doc | `src/impl/rlamc.h:107` | Code comments still call h=1,fin=0 the best setting or describe top-k as the search; several comments sit above the wrong function | fixed 58cef261 |
| 1.33 | dead-code | stale doc | `RLAMC.md:127` | RLAMC.md inputs tables and Recommended defaults state pre-11-26 defaults and removed constants | fixed in RLAMC.md (11-27) |
| 1.34 | docs-style | stale doc | `RLAMC.md:126` | RLAMC.md says `-rlamc on` is fin=0, h=1 and is the best setting; the code defaults to h=5, fin=1 | fixed in RLAMC.md (11-27) |
| 1.35 | docs-style | stale doc | `RLAMC.md:94` | RLAMC.md option tables give the old -lamcmaxbag/-lamcfloor/-lamcuniverse/-lamcrefine/-sfinish defaults | fixed in RLAMC.md (11-27) |
| 1.36 | docs-style | stale doc | `RLAMC.md:115` | RLAMC.md still describes the moment-estimate signal variance and a depth 1 signal floor the code no longer has | fixed in RLAMC.md (11-27) |
| 1.37 | docs-style | stale doc | `src/ent/rlamc_args.h:40` | rlamc_args.h and rlamc.h contradict each other on whether the defaults are the best setting | fixed 58cef261 |
| 1.38 | docs-style | stale doc | `RLAMC.md:67` | Docs say the depth 0 search fits win%, but it fits the sim's utility (win% blended with spread) | fixed 58cef261 |
| 1.39 | docs-style | stale doc | `docs/lamc-plan.md:567` | lamc-plan.md Phase 1 summary describes the old 30-point floor, the 20-tile bag limit and sample reuse as current | fixed a947e9fc |
| 1.40 | docs-style | stale doc | `src/impl/config.c:15225` | Two comments in config.c are left above the wrong functions after the branch inserted code | fixed 58cef261 |
| 1.41 | docs-style | stale doc | `src/impl/rlamc.c:1286` | rlamc_fit's comment sits above rlamc_paired_estimates | fixed 58cef261 |
| 1.42 | docs-style | stale doc | `test/rlamc_test.c:706` | Test comment says `on` is "the best setting, but with finishes", but it also differs in h | fixed 58cef261 |
| 1.43 | lamc-search | test gap | `test/lamc_test.c:441` | The -lamcreuse sim test only compares 1 and 4 threads, so it cannot catch duplicated or dropped candidates | tested 84eb2a1e, 5761d801 |
| 1.44 | rlamc-search | test gap | `test/rlamc_test.c:731` | No test checks that a depth 1 LAMC search chooses by its rollouts; the CI test checks only thread determinism | open: needs a depth 1 planted-answer test |
| 1.45 | rlamc-rollouts | test gap | `test/rlamc_test.c:731` | No CI test reaches an empty bag in a depth 1 rollout, so the finish cache, rollout cache, late-game decision cache and ended-game scoring are untested | tested f7119a49 (1.52: GP bounds; the depth 1 scan against brute force still open) |
| 1.46 | sim-integration | test gap | `test/lamc_test.c:1` | No test covers the sim's handoff from the LAMC search: protected and added plays, the reuse mapping, or a finish from a bag the last ply empties | tested 84eb2a1e, 5761d801 |
| 1.47 | gp-features | test gap | `test/lamc_test.c:340` | Most feature meanings, and the exchange and pass rows, are never checked | pass row tested 9b037b99; other feature values open |
| 1.48 | tests | test gap | `src/impl/rlamc.c:768` | No CI test runs the default RLAMC finish or its two caches (fin=1, -sfinish on) | tested f7119a49 (1.52: GP bounds; the depth 1 scan against brute force still open) |
| 1.49 | tests | test gap | `src/impl/lamc.c:381` | No CI test runs the farthest-point picks of the depth-0 search's first pool | tested f7119a49 |
| 1.50 | tests | test gap | `test/rlamc_test.c:603` | No CI test runs -lamc true with -rlamc on, the setting users run | tested f7119a49 (1.52: GP bounds; the depth 1 scan against brute force still open) |
| 1.51 | tests | test gap | `src/impl/lamc.c:1068` | No CI test reuses a SimCtx across sims with LAMC or RLAMC on (autoplay, repeated sim commands) | tested ece5ae90 (f7119a49's test used the CLI's sim command, which makes a new context each time: 2.09) |
| 1.52 | tests | test gap | `src/impl/rlamc.c:1586` | No test checks that the depth-1 pruned UCB pick and stop test match brute force | GP bounds tested f7119a49; depth 1 scan against brute force tested 2fb35e3b |
| 1.53 | tests | test gap | `test/lamc_test.c:754` | On-demand lamcreplay measures LAMC without refinement, which is on by default | tested f7119a49 (1.52: GP bounds; the depth 1 scan against brute force still open) |
| 1.54 | tests | test gap | `src/impl/play_feature_rack.c:30` | The meanings of most play features are not tested | pass row tested 9b037b99; other feature values open |
| 1.55 | tests | test gap | `src/impl/lamc.c:951` | No test covers LAMC's time budget or the time handed back to the sim | open: timing-dependent, left out of CI |
| 1.56 | tests | test gap | `test/rlamc_test.c:656` | Spec parser checks leave most keys and the universe and two-stage paths untested | open |
| 1.57 | dead-code | test gap | `src/impl/random_variable.c:782` | Untested non-default options: -sfinishbag > 0, -apstaticbag, -lamcfinalz, -lamcfinalexch | flagged: remove or keep and test (part 6) |
| 1.58 | dead-code | test gap | `test/rlamc_test.c:731` | CI rlamc test spends 11 of 13 specs on abandoned options; nothing tests the default combination -lamc true with -rlamc on | user setting added f7119a49; removing abandoned specs flagged |
| 1.59 | tradeoffs | trade-off (Josh) | `src/impl/simmer.c:321` | With the CLI's defaults, BAI after the depth 0 search is pure round robin, about 190 rollouts a play, and the choice changes with the seed | flagged |
| 1.60 | tradeoffs | trade-off (Josh) | `src/ent/rlamc_args.h:47` | Depth 1 at plies 0+1 only: adding ply 2 costs 1.07-1.10 times and shifts every value 7-16 win% and the ranking | flagged |
| 1.61 | tradeoffs | trade-off (Josh) | `src/ent/rlamc_args.h:49` | Depth 1 m=4 rests on a gate run while depth 1's surrogate was collapsed and at h=1; m=6 or rounds=4 cost 1.31 times | flagged |
| 1.62 | tradeoffs | trade-off (Josh) | `src/def/lamc_defs.h:33` | -lamcevaluated 128 is full in every search at bag 5-7, so refinement cannot try new plays; 256 costs nothing measurable | flagged |
| 1.63 | dead-code | dead code (Josh) | `src/impl/rlamc.c:1297` | Rejected depth 1 LAMC variants pair, dyn/step, stop, cycle and switch remain as code, keys and CI specs | flagged; keep switch: six CI tests read value gaps through it (7.05) |
| 1.64 | dead-code | dead code (Josh) | `src/impl/random_variable.c:911` | Depth 0 control variate (cv=k) and the use_rlamc flag threaded through sim_rollout serve a rejected idea | flagged |
| 1.65 | dead-code | dead code (Josh) | `src/impl/simmer.c:310` | -lamcreuse (BAI resumes from the search's samples) is off because it caused the bag 12-19 bug, yet keeps code in four files | flagged |
| 1.66 | dead-code | dead code (Josh) | `src/impl/lamc.c:620` | Phase 1 alternatives (-lamcproposal ascent, -lamckernel se, -lamcequitymean false, -lamcfinalall false) are never exercised; the test variants meant to cover them now repeat the defaults | flagged |
| 1.67 | dead-code | dead code (Josh) | `test/rlamc_test.c:1251` | On-demand harnesses for settled or abandoned questions: rlamcgt/rlamceval, rlamcvar, rlamcpeg/rlamcpegm, lamcreplay | flagged |
| 1.68 | dead-code | dead code (Josh) | `src/impl/gp.h:48` | gp_get_log_marginal_likelihood is unused, and gp_fit_by_likelihood's prior_mean is always 0 | flagged |

Round 1 report (11-27):

- Fixed, each with a regression test that fails before the fix (except
  1.02/1.16): 84eb2a1e (-sfinish stale cross-sets: also changes the
  standard sim), 52eaaf28 (depth 1 leftover), 95ef61d0 (zero-sample
  plays), 5761d801 (protected plays, -lamcreuse mapping, two-stage),
  9b037b99 (pass at an empty bag), 4939f49a (depth 1 slope at least 0).
  Comments and names 58cef261, lamc-plan.md a947e9fc, RLAMC.md updated.
  New tests f7119a49.
- Choice-changing fixes not yet gated: 84eb2a1e, 52eaaf28, 9b037b99 and
  4939f49a change what RLAMC (and, for 84eb2a1e, the standard sim with
  -sfinish) chooses; part 8's strength test runs on top of them.
- Found while writing tests, pre-existing on main: a sim after a position
  in another lexicon differs from a fresh sim of the same position and
  seed, also with LAMC and RLAMC off. (Not context reuse: the CLI's sim
  command makes a new context each time; a reused context across two
  positions in one lexicon gives the fresh result, ece5ae90.)
- Flagged for Josh: 1.15/1.17/1.18 (addmoves protection), 1.22, 1.26,
  1.31, 1.57, 1.58 and the trade-offs and dead code 1.59-1.68.

Refuted in round 1 (not to be raised again without new evidence):

- The depth 0 search's share is 30% of -it, not of the budget BAI really gets: about 11% of the time in a user run (`src/impl/lamc.c:1082`)
- Depth 1 redraws the opponent's rack uniformly, even at the mover's own ply 1 decision where the depth 0 sim has an inference (`src/impl/rlamc.c:865`)
- Top-k depth 1 search (lamc=0) with its race allocation, reply cache (share) and diverse pick is superseded (`src/impl/rlamc.c:985`)
- RANDOM_VARIABLES_TABLE is test-only code in src/ (`src/impl/random_variable.c:1398`)

## Round 2 (11-27, at f7119a49, 12 threads)

Same workflow as round 1, with every round 1 finding given to reviewers as
known: 27 findings, 23 confirmed, 4 refuted. Full findings, cases and
votes: `scratchpad/review/r2.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 2.01 | lamc-search | trade-off | `src/impl/lamc.c:548` | Serial surrogate work dominates the depth 0 search. Under -tlim with standard rollouts it gets about 1/12 of the sim's rollout rate | flagged trade-off |
| 2.02 | rlamc-search | bug, changes choices | `src/impl/rlamc.c:1237` | Top-k share=1 mode values a bag-emptying candidate with h-ply rollouts plus the finish, and every other candidate after one reply, then takes the argmax over both | fixed 7e60afdb |
| 2.03 | sim-integration | bug, changes choices | `src/impl/config.c:13097` | Contribute tasks pick up -sfinish from this build's default (on), so a contributed game's simulating players play differently from main's workers and from the server's spec | fixed f4fb450d |
| 2.04 | gp-features | bug, changes choices | `src/impl/play_feature_registry.c:26` | At depth 0 the bagafter feature counts the opponent's unseen rack as bag tiles, so it is off by 7 and its clamp at 0 never applies | fixed d74dc081 |
| 2.05 | gp-features | missed-play risk | `src/impl/lamc.c:489` | Depth 0 prior slope can still go negative: in a real bag-5 position, 60 of 128 evaluation slots went to plays near the bottom by static equity | fixed 7987f656 |
| 2.06 | gp-features | missed-play risk | `src/impl/lamc.c:253` | The pass never enters the depth 0 search's universe, so with -lamc true it is never simulated | fixed 989aff30 |
| 2.07 | gp-features | bug, changes choices | `src/impl/play_feature_board.c:45` | The premium feature counts the premium square a play covers as one 'the next play can use' | fixed 12228ac6 |
| 2.08 | missed-plays | bug, changes choices | `src/impl/lamc.c:1021` | Refinement aims at the wrong cut: the 100th-best score overall, though 10 places are reserved for the top static plays | fixed 5ca70b79 |
| 2.09 | tests | test gap | `test/rlamc_test.c:704` | test_rlamc_reused_sim_ctx never reuses a SimCtx: the CLI 'sim' command makes a new context for every sim | fixed ece5ae90 (reuse works) |
| 2.10 | tests | test gap | `src/impl/lamc.c:1001` | Turning off the depth 0 refinement passes every CI test | tested 3e06f698 |
| 2.11 | tests | test gap | `test/lamc_test.c:574` | The depth 0 planted test cannot tell the surrogate from its opposite: a negated prior slope, acquisition by lower bound, no standardization or unscaled noise all pass | slope and cut tests 7987f656, 5ca70b79; acquisition direction 5a2e4f8b |
| 2.12 | tests | test gap | `src/impl/lamc.c:833` | No test checks that the top -lamcfinalstatic plays by static equity are always among the candidates | tested 3e06f698 |
| 2.13 | tests | test gap | `src/impl/simmer.c:400` | No test checks the rollout budget BAI gets after the depth 0 search | tested 3e06f698 |
| 2.14 | tests | test gap | `src/impl/rlamc.c:937` | The utility of an unfinished depth 1 rollout is never checked: a flipped leftover sign passes every CI test | test added (52a036fc), mutation-checked |
| 2.15 | tradeoffs | trade-off | `src/ent/rlamc_args.h:51` | Depth 1 h=5 with fin=1 gives BAI 0.5-0.65 of the rollouts that h=1, fin=0 gets under the CLI's 60 s limit, and no equal-time test since the surrogate fix supports it | flagged trade-off |
| 2.16 | dead-code | dead code | `src/impl/simmer.c:218` | Two-stage RLAMC sim (finalists=, stage=) is an abandoned approach with no measured result, yet keeps code in four files and has already caused two bugs | flagged dead code |
| 2.17 | dead-code | dead code | `src/ent/rlamc_args.h:83` | Depth 1 maxbag/minbag gate rollout plies by their own bag; log 58 rejected maxbag, minbag was never tried, and neither can serve the proposed bag-limit option | flagged dead code |
| 2.18 | dead-code | stale doc | `test/rlamc_test.c:920` | rlamcbench by default benchmarks the abandoned top-k search with the reply cache, while RLAMC.md and the review plan treat it as the 30-position suite for checking removals | fixed 3e06f698, RLAMC.md |
| 2.19 | docs-style | stale doc | `RLAMC.md:72` | Three docs still say a depth 1 rollout is scored as the sim scores one, but its spread term includes the leftover | fixed 74da4b50, RLAMC.md |
| 2.20 | docs-style | stale doc | `docs/lamc-plan.md:1152` | lamc-plan 'What to do next' says the final sim resumes from the search's samples and the bag limit is 20 | fixed 74da4b50 |
| 2.21 | docs-style | stale doc | `docs/lamc-plan.md:1729` | Two Future work items in lamc-plan.md are already built | fixed 74da4b50 |
| 2.22 | docs-style | stale doc | `src/ent/rlamc_args.h:72` | rlamc_args.h and rlamc.c describe recursive-search candidates as the top-k search's, though the LAMC search is the default | fixed 74da4b50 |
| 2.23 | docs-style | style | `src/util/dense_linalg.c:7` | Single-letter parameter and loop names remain in the branch's new code after the 1.21 rename | fixed 0fb3089a |

Refuted in round 2 (not to be raised again without new evidence):

- Depth 0 surrogate treats the luck that common seeds share as independent noise. Every once-sampled play moves up or down together with the luck of draws 0-3 (`src/impl/lamc.c:536`)
- sim_protect_plays resizes protected_indices only when the move-list capacity grows, not when the count of protected plays grows (`src/impl/simmer.c:172`)
- With LAMC and RLAMC off, the default sim is not main's: -sfinish defaults to on for every standard sim, autoplay and analyze, and has never been gated without RLAMC (`src/impl/config.c:15081`)
- The leavedups play feature was measured worse and is in no default set or test (`src/impl/play_feature_rack.c:58`)

Round 2 report (11-27):

- Fixed, each with a regression test that fails before the fix: f4fb450d
  (contribute), 7e60afdb (share), d74dc081 (bagafter), 12228ac6 (premium),
  7987f656 (depth 0 slope), 989aff30 (pass in the universe), 5ca70b79
  (refinement cut). ece5ae90 makes the reuse test reuse a context; it
  passes. Docs and comments 74da4b50.
- Choice-changing fixes not yet gated: d74dc081, 12228ac6, 7987f656,
  989aff30 and 5ca70b79 change what LAMC (and, for 12228ac6, depth 1)
  chooses.
- Found while testing: with -numplays at most -lamcfinalstatic (10), every
  candidate place is reserved for the top static plays, so the depth 0
  search cannot change the candidates; since 5ca70b79 refinement then does
  nothing and BAI gets the rest. Flagged: skip the search entirely then?
- Flagged for Josh: 2.01 (surrogate cost under -tlim with standard
  rollouts), 2.15 (h=5/fin=1 not gated at equal time), 2.16 (two-stage),
  2.17 (maxbag/minbag).

## Round 3 (11-27, at 0fb3089a, 10 threads)

Same workflow, with rounds 1 and 2 given as known: 34 findings, 33
confirmed by the verifiers, of which I refuted one more (C04 below) and
merged four duplicates, giving 28 rows. Full findings, cases and votes:
`scratchpad/review/r3.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 3.01 | rlamc-search | bug, changes choices | `src/impl/rlamc.c:2242` | share=1 forces h=1 and fin=0 even on a LAMC level (lamc=1, the default), which never reads share, and overrides an explicit h (reported 3 times) | fixed b619dfbc |
| 3.02 | sim-integration | bug, cannot change choices | `src/impl/analyze.c:1219` | analyze with -lamc true aborts when the player's actual play is outside LAMC's candidates and the sim ranks it last | fixed 85b8966a |
| 3.03 | sim-integration | bug, changes choices | `src/impl/simmer.c:375` | -lamcmaxbag counts the opponent's unseen rack as bag tiles in CLI sims and analyze, but not in autoplay (reported 2 times) | fixed 8eaca840 |
| 3.04 | missed-plays | bug, changes choices | `src/impl/lamc.c:237` | A universe cap (-lamcuniverse, or depth 1's 5,000) still drops the pass: generation pops it off the full heap before the 989aff30 swap can keep it | fixed ff1ecce7 (test covers depth 0; depth 1 by reading) |
| 3.05 | rlamc-rollouts | bug, changes choices | `src/impl/rlamc.c:890` | Depth 1 leftovers leave out the pool shift that the sim's leftovers include | fixed 62e7c02b (no direct test: see 2.14) |
| 3.06 | docs-style | bug, cannot change choices | `src/impl/config.c:15240` | Bad -lamcproposal and -lamckernel values report ERROR_STATUS_LAMC_BAD_FEATURE_SET | fixed 2fecbe32 |
| 3.07 | rlamc-search | bug, changes choices | `src/impl/rlamc.c:1442` | Depth 1 surrogate still collapses onto the static line in about 38% of searches: its noise model ignores common seeds, so likelihood picks the smallest signal variance and the search plays the top static play against its own rollouts | flagged: re-gate pair=1 (or model the shared seeds) at depth 1 |
| 3.08 | lamc-search | missed-play risk | `src/impl/lamc.c:748` | Refinement keeps resampling plays already sampled 40-100 times at the cut, while a play with 4 unlucky rollouts is never resampled | flagged: choose refinement plays by what more samples would change |
| 3.09 | rlamc-rollouts | test gap | `src/impl/rlamc.c:871` | No test checks that a depth 1 rollout redraws the other rack from the decider's unseen tiles, with common seeds across plays | test added (be924770), mutation-checked |
| 3.10 | sim-integration | test gap | `src/impl/config.c:6154` | No CI test checks the per-player autoplay wiring: -lamc1/-lamc2, -rlamc1/-rlamc2, -sfinish1/-sfinish2, -apstaticbag (reported 2 times) | test added (baca4e9d), mutation-checked |
| 3.11 | gp-features | test gap | `src/impl/gp.c:193` | No test checks the GP's log marginal likelihood: dropping its log-determinant term passes the lamc and rlamc suites | test added (9ed86d60), mutation-checked |
| 3.12 | tests | test gap | `src/impl/lamc.c:1136` | No CI test checks that the sim simulates the depth 0 search's candidates: handing on the top static plays instead passes every test | test added (76272d5a), mutation-checked |
| 3.13 | tests | test gap | `src/impl/rlamc.c:623` | The win/loss of a depth 1 rollout that ends the game is never checked: flipping it passes every CI test | test added (52a036fc), mutation-checked |
| 3.14 | tests | test gap | `src/impl/rlamc.h:89` | No test checks which rollout plies use the depth 1 search: searching at plies 1+2 instead of 0+1 passes every CI test | test added (990d2121), mutation-checked |
| 3.15 | tests | test gap | `src/impl/random_variable.c:742` | No CI test pins the standard sim (LAMC and RLAMC off, -sfinish false) to main's results; today it matches main exactly | test added (990d2121), mutation-checked |
| 3.16 | tradeoffs | trade-off | `src/impl/rlamc.c:105` | Depth 1 fits have a 3-value length-scale grid {0.5, 1, 2}, and both ends are chosen far more than the middle. Adding 4x, as depth 0 has, gets picked often and costs no measurable time | flagged trade-off |
| 3.17 | tradeoffs | trade-off | `src/ent/rlamc_args.h:52` | New evidence for 1.61: after the fix, the depth 1 fit finds no signal (the 1e-5 floor) in 52% of fits at bag 7 and 24-27% at bag 5. With m=6 that drops only to 46% and 17%, at 1.26-1.33 times the time | flagged trade-off (adds to 1.61) |
| 3.18 | tradeoffs | trade-off | `RLAMC.md:89` | At part 8's B settings (-it 8000, -numplays 100, -minplayiterations 10) the final choice at a real bag 5 position is a lottery: five seeds chose five different plays | flagged trade-off (part 8 settings) |
| 3.19 | tradeoffs | trade-off | `src/def/lamc_defs.h:30` | -lamcshallow 4 rests on Phase 1 runs where the search stopped early. With refinement, 8 a round costs 0.96 times and halves the serial rounds | flagged trade-off |
| 3.20 | tradeoffs | trade-off | `src/def/lamc_defs.h:54` | -lamcexplore 0.3 was never tested where it binds. Since refinement, the search always spends exactly its share, and the Phase 1 tests ran where it did not | flagged trade-off |
| 3.21 | dead-code | dead code | `src/impl/lamc.c:570` | LamcCtx.fitted is written and never read; its comment describes a gate that does not exist | flagged dead code |
| 3.22 | lamc-search | stale doc | `src/impl/config.c:1576` | -lamcrounds and -lamcstable help say they end the search, but with -lamcrefine on (the default) the search runs on past both | fixed 18fd0a86, RLAMC.md |
| 3.23 | tradeoffs | stale doc | `RLAMC.md:30` | RLAMC.md calls the decision cache 'the main thing keeping it affordable', but at bag 4-7 it answers 1-13% of depth 1 decisions and saves about 5% of the time | fixed in RLAMC.md |
| 3.24 | dead-code | stale doc | `src/impl/rlamc.c:177` | Comments describe the depth 1 embedding as the diverse pick's, and the depth 0 universe without the pass | fixed 18fd0a86 |
| 3.25 | docs-style | stale doc | `RLAMC.md:75` | RLAMC.md says depth 0's prior slope is unconstrained, but 7987f656 floors it at 0 | fixed 18fd0a86, RLAMC.md |
| 3.26 | docs-style | stale doc | `src/impl/lamc.h:34` | Universe docs still say plays within the equity floor, but the pass is now always kept (989aff30) | fixed 18fd0a86, RLAMC.md |
| 3.27 | docs-style | stale doc | `docs/lamc-plan.md:1682` | Committed code and docs cite RLAMC.md (and review finding numbers), which are not in the repository | flagged: commit RLAMC.md (docs/) or cite lamc-plan.md; finding 1.26 reference removed fixed 18fd0a86 |
| 3.28 | docs-style | stale doc | `docs/lamc-plan.md:1584` | lamc-plan's code table lists rlamc_test.c's on-demand tests without rlamcpegm and rlamctrace | fixed 18fd0a86 |

Refuted in round 3 (not to be raised again without new evidence):

- At an empty bag, a depth 1 LAMC search spends m=4 identical rollouts on each play, so it judges 24 plays where 96 distinct rollouts were possible (`src/impl/rlamc.c:1567`; verifiers)
- Shared top-k (lamc=0,share=1): a reply that empties the bag is valued with the replier holding 7 tiles (`src/impl/rlamc.c:1144`; refuted on reading: get_leave_value_for_move takes the reply's tiles off rack_before, so the count is the leave plus the tiles drawn. One verifier refuted it, two did not)

## Round 4 (11-27, at baca4e9d, 10 threads)

Same workflow, with rounds 1 to 3 given as known (132 items, statuses
included): 12 findings, 11 confirmed by the verifiers, 1 refuted. Full
findings, cases and votes: `scratchpad/review/r4.json`. The round took
about 2 hours, most of it reviewers' experiments queued on the CPU lock,
with the forced-play audit (30 positions, no misses; stopped) on the same
cores.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 4.01 | rlamc-search | bug, changes choices | `src/impl/rlamc.c:1894` | Depth 1 surrogate cannot tell apart plays with identical embedding rows (anagrams or blank designations on the same squares), so it ranks them by a hair of static equity, never by their own rollouts. In a user-setting sim, the chosen play had a twin with a better mean in 3.9% of depth 1 searches at bag 4-7; at an empty bag, 15A CLEAT (exact value 0.16) was chosen over 15A ECLAT (0.84) | fixed d1fa3c59 at an empty bag only (dc84fff1, round 5: with tiles in the bag the offsets chose worse plays). Depth 0 has the same blind spot, but BAI then simulates each candidate on its own: not changed |
| 4.02 | rlamc-rollouts | test gap | `src/impl/rlamc.c:855` | No test compares the rollout and finish caches with uncached results: dropping the spread or leave from the rollout key, or the scoreless turns or player on turn from the finish key, passes every rlamc test | test added (67ffb64d), mutation-checked for the spread, scoreless-turn and on-turn terms; the rollout key's leave term cannot change a value (a cached rollout always ends the game, scored without leaves), so no test can catch its removal |
| 4.03 | tests | test gap | `src/impl/rlamc.c:351` | No test checks that a reused sim context clears the depth 1 decision, finish and rollout caches between sims | test added (4493abbb), mutation-checked |
| 4.04 | tests | test gap | `src/impl/lamc.c:1068` | No CI test runs LAMC or RLAMC with inference active: dropping inference from the depth 0 search's rollouts passes every test | test added (d4ddf07e), mutation-checked |
| 4.05 | tradeoffs | trade-off | `src/ent/rlamc_args.h:52` | Depth 1's 96 rollouts a decision get 56% of a 36x search's gain over the top static play at bag 5 and 24% at bag 7; per-play noise, not breadth, is most of the gap. Within 1.5x time only rounds=4 (+1.0, SE 0.6) and m=6 (+1.2, SE 0.5) help, at bag 5 only | flagged trade-off (adds to 1.61, 3.17; gate at depth 0 before adopting) |
| 4.06 | dead-code | dead code | `src/impl/lamc.c:1073` | -lamccycle was never measured; both other bag-cycling switches were measured and dropped | flagged dead code |
| 4.07 | dead-code | dead code | `src/impl/lamc.h:87` | LamcReport's num_universe, num_evaluated, num_rounds and num_finalists are written and never read; its one comment sits above the wrong field | flagged dead code |
| 4.08 | dead-code | dead code | `test/lamc_test.c:74` | Unused harness constants (LAMC_REPLAY_MAX_VARIANTS, LAMC_REPLAY_MAX_BUDGETS, RCR_METHOD_B), and lamcreplay's default variants repeat the default proposal | flagged dead code (with 1.67) |
| 4.09 | docs-style | CI | `src/impl/random_variable.c:17` | clang-tidy: random_variable.c includes klv.h but no longer uses it (since 62e7c02b) | fixed 50ca1d3a |
| 4.10 | docs-style | CI | `test/rlamc_test.c:1238` | clang-tidy: rlamc_test.c uses MachineLetter without including letter_distribution_defs.h (since be924770) | fixed 50ca1d3a |
| 4.11 | docs-style | stale doc | `src/ent/lamc_args.h:19` | LamcArgs comments say max_rounds caps the rounds and stable_rounds stops exploring, but refinement goes on past both | fixed 7ffd42fd |

Refuted in round 4 (not to be raised again without new evidence):

- Depth 2 and deeper searches (multi-level '/' specs) as dead code (`src/impl/rlamc.c:676`; verifiers: reachable from the help's example spec, tested in CI, and idea 19 is open)

## Round 5 (11-27, at d4ddf07e, 10 threads)

Same workflow, with rounds 1 to 4 given as known (144 items). The first
attempt lost all ten reviewers to the account's spend limit and was rerun
whole. 17 findings, 16 confirmed, 1 refuted. Full findings, cases and
votes: `scratchpad/review/r5.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 5.01 | rlamc-search, rlamc-rollouts, gp-features, missed-plays | bug, changes choices | `src/impl/rlamc.c:1438` | The twin offsets of d1fa3c59 (4.01) add each twin's raw deviation, unshrunk and often over seeds its twin did not draw, to a shrunk prediction, so the twin with the luckier few rollouts wins. Four independent measurements at 55430 and 60822 agree: worse choices at every bag from 1 to 7 (for example -2.17 win%, SE 0.15, at 55430; a combined 3.2 SE in a paired truth check), better only at an empty bag (+3.3, SE 0.8; +0.47, SE 0.18) (reported 4 times) | fixed dc84fff1 (offsets only at an empty bag; bag-6 test fails on d1fa3c59). Flagged: a shrunk, common-seed offset might help with tiles in the bag; gate it before adopting |
| 5.02 | lamc-search, sim-integration | bug | `src/impl/lamc.c:1033` | With an explicit -it and a movegen budget (-movebudget, -mb1, -mb2) the search's share cannot fit, the search's rounds take no samples once the budget is spent and refinement never ends: CLI sims and autoplay hang (reported 2 times) | fixed 758d9c31 (both loops end after a round with no samples; test fails before). Flagged: the search can still spend the whole budget and leave BAI none (with -tlim, BAI takes no samples); giving the search only its share of the budget is a design change |
| 5.03 | sim-integration | test gap | `src/impl/simmer.c:396` | No test checks that the sim after a LAMC search draws from seeds other than the search's (SIM_LAMC_SEED_SALT) | test added (b426b321), mutation-checked |
| 5.04 | tests | test gap | `src/impl/random_variable.c:721` | No CI test runs RLAMC with the census steering its rollouts, though the CLI turns the census on by default | test added (26a8da7b): census and RLAMC sims must match; catches a deeper level given the census without its worker. Wrong census plies and candidate offsets change no result (the census checks every anchor against the board played), so no results test can catch them |
| 5.05 | tests | test gap | `src/impl/lamc.c:706` | The depth 0 search's first-pool farthest-point picks and its keep step are unchecked: mutating either passes every lamc test | test added (1b7e501e), mutation-checked (farthest-point picks, keep step) |
| 5.06 | tradeoffs | trade-off | `src/impl/rlamc.c:2016` | The decision cache (dcache=1, the default) seeds each depth 1 search by its key, so every rollout that reaches a key gets the same search error: at 60822 bag 5 with inference, the across-seed variance of a play's win% was 4.0 times what BAI's SE claims (1.2 times with dcache=0). The cache saves 4-8% of the time at bag 5 and 26% at bag 7 with inference | flagged trade-off: dcache=0, or cache only empty-bag decisions (exact there); gate at bag 4-7 |
| 5.07 | gp-features | stale doc | `src/impl/play_feature_equity.c:23` | A pass's KLV value is always 0 with tiles in the bag (the KLV holds no 7-tile leaves), so its equity and leave features tie a bingo's empty leave; the comment and RLAMC.md said otherwise | fixed 656559ea, RLAMC.md (flagged: give the pass a deliberate value?) |
| 5.08 | lamc-search | stale doc | `src/impl/lamc.h:16` | lamc.h and the -lamc help say the search ends when it settles and hands on only its best predicted plays, and describe the first pool as spread over the space; min_distance's comment leaves out refinement (reported 2 times) | fixed 656559ea |
| 5.09 | dead-code | stale doc | `src/impl/rlamc.c:200` | eval_index comment says only a paired search reads it, but rlamc_posterior reads it in every LAMC search since d1fa3c59 | fixed 656559ea |
| 5.10 | dead-code | stale doc | `src/impl/rlamc.h:129` | Spec-key docs describe universe and seeds as top-k diverse-pick settings and leave them off the lamc=1 list | fixed 656559ea |
| 5.11 | docs-style | CI | `test/lamc_test.c:1064` | CI's cppcheck fails: calls with side effects inside assert() in d4ddf07e and 67ffb64d, and a pointer that can be const | fixed 730d574a (cppcheck clean on the changed files) |

Refuted in round 5 (not to be raised again without new evidence):

- On-demand lamcautoplay as dead code because it runs no LAMC by default (`test/lamc_test.c:2040`; verifiers: registered and documented, and its settings come from LAMC_AUTOPLAY_SETTINGS)

## Round 6 (11-28, at 26a8da7b, 12 threads)

Same workflow, with rounds 1 to 5 given as known (156 items). Two attempts
stopped on the account's spend limit and were resumed from the journal.
17 findings, 15 confirmed (13 after merging two duplicates), 2 refuted.
No bug that changes choices. Full findings, cases and votes:
`scratchpad/review/r6.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 6.00 | rlamc-search | stale doc | `test/rlamc_test.c:1588` | The twin tests say they run the user's setting with the finish, but their search ran with finish_endgame=false and was compared with finished reference values | fixed 9a5aee9f (the search finishes; both choices hold, and each test still fails on its defect with the finish on) |
| 6.01 | rlamc-rollouts, docs-style | stale doc | `test/census_rollout_test.c:45` | The census RLAMC test (26a8da7b) describes its searches as top-k searches of 3 and 2 candidates, but both specs run LAMC searches, which read no k (reported 2 times) | fixed 44c1e5cc (comment rewritten, k dropped from the specs) |
| 6.02 | tests | test gap | `src/impl/rlamc.c:1954` | No test checks that depth 1 chooses by the surrogate's posterior rather than by raw rollout means: choosing by raw means passes every test and changes 30 of 40 choices at 60822 | test added (b2ff60e0), mutation-checked |
| 6.03 | tests | test gap | `src/impl/rlamc.c:1867` | Depth 1 first pool's static seeds (seeds=3) are unchecked: seeding only the top static play passes every test and changes 23 of 40 choices | test added (8035730e), mutation-checked |
| 6.04 | tests | test gap | `src/impl/rlamc.c:1487` | Depth 1 noise variance is not checked against its rollouts: a constant 0.1 in place of the pooled variance passes every test and changes 11 of 40 choices | test added (8993b527), mutation-checked |
| 6.05 | tests | test gap | `src/impl/rlamc.c:1699` | Depth 1 acquisition direction is unchecked: proposing by lower confidence bound passes every test | test added (2fb35e3b (also closes 1.52's depth 1 scan check)), mutation-checked |
| 6.06 | tests | test gap | `test/lamc_test.c:1784` | test_lamc_rounds_keep_top_plays (1b7e501e) takes its expected keep from lamc_get_ranked_play itself, so ranking by raw means passes; 11 of 100 candidates change at 55430 | test added (7f026a1d), mutation-checked |
| 6.07 | tests | test gap | `src/impl/lamc.c:769` | Refinement's pool criterion (distance from the cut in posterior standard deviations) is unchecked: dropping the division passes; 10 of 100 candidates change | test added (06f664f5 (leaving reserved plays in the pool cannot be caught: they are well sampled, never nearest the cut in SDs; the test asserts none is refined)), mutation-checked |
| 6.08 | tests | test gap | `src/impl/rlamc.c:1977` | No test checks the depth 1 decision cache key: dropping the spread, the mover or the scoreless turns passes every test | test added (18daa44d (spread, mover and scoreless cases each fail their mutation)), mutation-checked |
| 6.09 | tradeoffs | trade-off | `src/impl/rlamc.c:1841` | At an empty bag a depth 1 decision judges only 18 plays (of a median 300-500), though each play's value is exact after one rollout; in 2-4.5% of these decisions it plays a losing move when another play wins. With m=1, pool=32 at empty-bag decisions only (same 96 rollouts, about 90 plays): regret 0.032 to 0.016 at 60822, 0.029 to 0.0066 at 55430, at about 1.3 times the time per choice. A top-96 static scan is worse than the search | flagged trade-off: m=1 with a larger pool at empty-bag depth 1 decisions; gate at bag 4-7 at equal time |
| 6.10 | dead-code, docs-style | stale doc | `src/impl/rlamc.c:1427` | dc84fff1 cites RLAMC_REVIEW.md, an untracked file, in a code comment and a test comment (reported 2 times) | fixed 9a5aee9f (the measurement stated inline) |
| 6.11 | dead-code | dead code | `src/impl/rlamc.c:862` | The rollout-cache key's candidate-leave term changes no utility (a cached rollout always ends the game, scored without leaves) and its comment said it did. It does split entries that reach one board and rack from different leaves: removing it gave 1.5% more rollout-cache hits at 55430, with an identical sim table | comment fixed 44c1e5cc; flagged: drop the term (a speed change) |
| 6.14 | docs-style | stale doc | `docs/lamc-plan.md:1325` | Open question 9 says the search stops after about 340 rollouts and larger explore shares change nothing, but refinement (on by default) spends the whole share | fixed 44c1e5cc |

Refuted in round 6 (not to be raised again without new evidence):

- Depth 0 fits sit at the 1e-5 signal floor through the first rounds because of shared seeds, so acquisition follows static order and the stability stop ends the main loop at round 4 (`src/impl/lamc.c:1007`; verifiers 2 of 3: the traces show the floor fits, but they do not support the shared-seed cause, and no strong play is shown missed; the depth 0 analogue of 3.07 stays open as a question)
- With -lamc on, a move list built only with addmoves is never simulated (`src/impl/simmer.c:382`; verifiers 2 of 3: already flagged as 1.15/1.17/1.18, awaiting Josh)


## Round 7 (11-28, at 06f664f5, 12 threads)

Same workflow, with rounds 1 to 6 given as known (173 items). 13 findings,
10 confirmed (8 after merging a duplicate), 3 refuted. No bug. Full
findings, cases and votes: `scratchpad/review/r7.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 7.00 | lamc-search, tests | test gap | `src/impl/lamc.c:635` | Depth 0 acquisition direction is untested: proposing by lower bound, or by the mean alone, passes every test; 14 of 100 candidates change at 55430 (2.11's open part; reported 2 times, 7.04 merged) | test added (5a2e4f8b; lower bound and mean alone both fail it), mutation-checked |
| 7.01 | rlamc-search | test gap | `src/impl/rlamc.c:1506` | No test checks that the depth 1 prior line is weighted by each play's precision: an unweighted fit passes every test | test added (9d8635f5), mutation-checked |
| 7.02 | rlamc-rollouts | test gap | `src/impl/rlamc.c:948` | No test catches a depth 1 rollout finishing from stale cross-sets (the depth 1 twin of 1.04): skipping the update on the last horizon ply when the finish follows passes every test, and changes a bag-4 sim's top play (1A PO 73% becomes I2 PO 86%) | test added (358947eb), mutation-checked |
| 7.03 | tests | test gap | `src/impl/lamc.c:842` | Nothing tests that the depth 0 search picks candidates from every play, including never-sampled ones (-lamcfinalall, default on): the evaluated-only path passes every test, and at 55430 changes 60 of 100 candidates and drops three strong exchanges | test added (823bd7e7), mutation-checked |
| 7.05 | dead-code | dead code | `src/ent/rlamc_args.h:95` | switch (switch_margin) is no longer dead: six mutation-checked CI tests read a top-k search's value gaps through it, so 1.63's removal would break them | flagged: keep switch as a test instrument (say so in its comment; perhaps drop it from the -rlamc help); 1.63 updated |
| 7.06 | dead-code | dead code | `src/impl/lamc.c:257` | -lamcfloor serves the abandoned narrow universe; its default of 1000 points, also its maximum, never binds | flagged dead code: remove (-lamcuniverse stays the one cap) |
| 7.07 | dead-code | dead code | `src/impl/rlamc.c:428` | Universe, embedding and first-pool code is duplicated between lamc.c and rlamc.c besides the surrogate (1.31); 3.04 had to be fixed in both, and the standardizations and feature sets have drifted | flagged: merge into shared helpers with 1.31 (and 7.06) |
| 7.08 | docs-style | stale doc | `docs/lamc-plan.md:673` | The stop rule leaves out the surrogate-capacity stop (the usual one at bag 5-7) and misstates the share stop; RLAMC.md's -lamcevaluated row says only that no new plays join | fixed 9aea0cee, RLAMC.md |
| 7.09 | docs-style | stale doc | `RLAMC.md:3` | RLAMC.md's header date was older than its last log entry | fixed in RLAMC.md |

Refuted in round 7 (not to be raised again without new evidence):

- CI's lamc test fails at HEAD in test_lamc_sim_keeps_protected_play(true) (`test/lamc_test.c:1433`; verifiers: the reviewer ran without testdata/, so the test loaded data/'s different CSW21 leaves; with testdata, as in CI, it passes. Mutation testers must link both data and testdata)
- Predictions that drop the prior line's slope pass every test (`src/impl/lamc.c:486`; verifiers: with testdata present the mutation fails the lamc suite)
- Test-only getters in src/ (`src/impl/rlamc.h:180`; verifiers: main exposes functions for tests the same way, e.g. contribute.h, and the structs are opaque)

## Round 8 (11-28, at 9d8635f5, 12 threads)

Same workflow, with rounds 1 to 7 given as known (186 items). 10 findings,
8 confirmed, 2 refuted. One bug that cannot change choices, no bug that
changes them. Full findings, cases and votes: `scratchpad/review/r8.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 8.00 | lamc-search | test gap | `src/impl/lamc.c:583` | Nothing checks the depth 0 fit's length-scale grid: passing only the 1x multiple passes every test, though 33 of 38 fits at 55430 pick another multiple and the change swaps 8 of 100 candidates there (15 at 60822) | test added (88412273: a refit over the four multiples matches the search's predictions; 1x only fails it), mutation-checked |
| 8.01 | gp-features | stale doc | `src/impl/play_feature_equity.h:13` | The header says a pass's equity feature is its rack's leave value; at an empty bag it has been the non-outplay adjustment since 9b037b99 | fixed 172276cc |
| 8.02 | tests | test gap | `src/impl/lamc.c:1091` | No test checks that the depth 0 search rolls out as the sim does: dropping -rlamc, -sfinish or -plies from its args passes every test, so in the user setting it could rank the universe with another value function unnoticed | test added (42384b96: recursive searches run inside the depth 0 search, and its samples change with -rlamc off, -sfinish false, -plies 1), all three mutations checked |
| 8.03 | tests | test gap | `src/impl/lamc.c:1035` | The depth 0 stability stop is untested: never stopping by stability, or always stopping at round 4, passes every test | test added (c082fa6d: the stop comes at round 6, from r-round searches), both mutations checked |
| 8.04 | dead-code | stale doc | `test/rlamc_test.c:2577` | The rename to RLAMC (75eeeb0b) left NcrPosition/NcrShared/NcrWorker and an `NCR_*` env-var pointer, which names variables nothing reads | fixed 517beece (Rcr*, RCR_*) |
| 8.05 | dead-code | bug, cannot change choices | `src/impl/rlamc.c:948` | Depth 1 rollouts update cross-sets after their last ply whenever fin=1, even when the bag still holds tiles and no finish runs; the sim's copy checks the bag after the play | fixed 048a1b86 (the sim's condition, shared as bag_letters_after_play); a high-bag RLAMC sim is identical, 70.31 s to 70.12 s (within noise). The two 40-ply finish caps are left to the 1.31/7.07 merge |
| 8.06 | dead-code | dead code | `src/def/lamc_defs.h:28` | -lamcrounds 12 cannot bind with the defaults: the surrogate fills in round 11. Raising -lamcevaluated to 256 (1.62) would make 12 the binding stop at 148 plays | comment added 172276cc; flagged: raise max_rounds with 1.62's -lamcevaluated if that is gated |
| 8.07 | docs-style | style | `src/impl/rlamc.c:1094` | Terse names pa/pb in rlamc_compare_priorities, wr/sr in a test harness | fixed 517beece |

Refuted in round 8 (not to be raised again without new evidence):

- Depth 1 compares plays on different seed sets (`src/impl/rlamc.c:1642`): a play joining in a later round has seeds 0-3 against a kept play's 0-11, so switches lean toward late joiners when seeds 0-3 were lucky (verifiers, 2 of 3: seed effects have mean zero and the pooled variance includes them; the finder's own pair=1 runs did not choose better. Already part of 3.07)
- New evidence for 1.60 that values settle only at plies 0+1+2+3, so 1.60 should gate 0..3 (`src/ent/rlamc_args.h:50`; verifiers: the finding's own data contradicts the settling claim; the parity effect is 1.60)

## Round 9 (11-28, at 42384b96, 12 threads)

Same workflow, with rounds 1 to 8 given as known (196 items). 9 findings,
all confirmed, none refuted. Two bugs that change choices: one at an empty
bag (fixed, traced), one only with the non-default -lamcfinalz (fixed).
Full findings, cases and votes: `scratchpad/review/r9.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 9.00 | rlamc-search | missed-play risk | `src/impl/rlamc.c:1929` | Depth 1 acquisition fills new pool slots with twins (same embedding row): at 60822, 12.8% of new slots at bag 4-7 went to a twin of another pick that round and 5.6% to a twin of an evaluated play (2.7% and 0.8% at 55430). With tiles in the bag a twin adds no new point and its rollouts cannot separate it (4.01, 5.01) | flagged: at most one play per embedding row per round with tiles in the bag (or a feature that separates anagrams); changes choices, gate at bag 4-7 |
| 9.01 | gp-features | bug, changes choices | `src/impl/rlamc.c:1496` | At an empty bag depth 1 rollouts are exact, but the rollout variance floor (1e-4) counts the differences between exact values as noise, so the final choice by the posterior took a lower-valued play in 7-9% of empty-bag decisions (spread only, never a win against a loss) | fixed e15e8476 (with the bag empty, the final choice goes by the plays' own means; test fails before). Truth check: traced at 55430/21 and 60822/22 (user setting, -it 2000), 17% and 21% of empty-bag decisions changed, each to the best exact value, gaining 0.0017 and 0.0013 utility on average; none can lose |
| 9.02 | missed-plays | bug, changes choices (non-default) | `src/impl/lamc.c:769` | With -lamcfinalz > 0, refinement measures a play's distance from the cut by its mean, though the cut is a selection score (mean + z SD), so it resamples plays already in and neglects the boundary | fixed 36fc1ff9 (distance from the selection score; the default -lamcfinalz 0 is unchanged; the refinement pool test now also runs at z=1 and fails before) |
| 9.03 | tests | test gap | `src/impl/rlamc.c:1555` | No test checks the depth 1 length-scale grid: 1x only passes every test and changes a real sim's table | test added (3ff2f41f: a refit over {0.5, 1, 2} matches the search's predictions; 1x only and no 2x both fail it), mutation-checked |
| 9.04 | dead-code | dead code | `src/impl/rlamc.c:557` | The top-k diverse pick (lamc=0 with universe>0, rlamc_pick_diverse) is run by no test, default or harness, and was never measured; gcov shows it and 2.02's share branch never execute | flagged dead code: remove the diverse pick and the top-k universe branch (or keep with a CI spec, and add a share spec where a candidate empties the bag) |
| 9.05 | dead-code | test gap | `src/impl/rlamc.c:361` | No test reuses a sim context with a two-level spec, so the inner worker's reset (seed and caches) never runs | test added (660360de: a two-level spec at a bag-6 position; deleting the inner reset fails it), mutation-checked |
| 9.06 | docs-style | CI | `src/impl/random_variable.c:8` | clang-tidy: random_variable.c includes game_history_defs.h, unused since 048a1b86 | fixed 87ac0712 |
| 9.07 | docs-style | bug, cannot change choices | `src/impl/random_variable.c:772` | With -sfinish, a game ending on the rollout's last ply kept a stale leftover in its equity, while one ending in the finish had it zeroed, so the same game scored differently by -plies (by default only the equity stat; with -smargin the utility too) | fixed 721f0aae (every ended game scored without leftover under -sfinish; main's behaviour without it kept; test fails before) |
| 9.08 | docs-style | stale doc | `src/impl/config.c:1744` | The -rlamc help lists universe and seeds only for lamc=1, but with lamc=0 a universe makes a diverse pick | fixed ef3cee44 |

## Round 10 (11-28, at 660360de, 12 threads): the last round

Same workflow without the tests area and without mutation testing, with
rounds 1 to 9 given as known (206 items). 10 findings, 7 confirmed (5
distinct), 3 refuted. **No bug.** Full findings, cases and votes:
`scratchpad/review/r10.json`.

| id | area | kind | where | finding | status |
|---|---|---|---|---|---|
| 10.00 | lamc-search | missed-play risk | `src/impl/lamc.c:637` | Depth 0 acquisition spends surrogate slots on twins (same embedding row) of plays already picked or evaluated, the depth 0 version of 9.00: 9.2% of new slots at 55430 and 6.0% at 60822 (user setting, seeds 1-3); the surrogate was full at round 11 in every run, so each such slot is a distinct play never evaluated | flagged: skip twins in depth 0 acquisition, with 9.00; changes choices, gate first |
| 10.01 | rlamc-search, docs-style | stale doc | `src/ent/rlamc_args.h:122` | Docs still say depth 1 plays the best by the surrogate's mean (and that twin offsets choose at an empty bag); since e15e8476 it chooses by exact means at an empty bag (reported 2 times) | fixed 122635f9, RLAMC.md |
| 10.02 | docs-style | CI | `test/rlamc_test.c:2364` | clang-tidy: 3ff2f41f's test uses ptrdiff_t without stddef.h, and its best-multiple index could be -1 | fixed 745ecace |
| 10.03 | docs-style | stale doc | `src/ent/lamc_args.h:66` | Refinement docs still measure distance by the mean; since 36fc1ff9 by the selection score | fixed 122635f9, RLAMC.md |
| 10.04 | docs-style | stale doc | `src/ent/sim_args.h:94` | -sfinish docs omit that a game ending within -plies is now scored without leftover (721f0aae) | fixed 122635f9, RLAMC.md |
| 10.05 | docs-style | stale doc | `RLAMC.md:33` | RLAMC.md gave the decision cache's saving as about 5%; with inference it is 4-8% at bag 5 and 26% at bag 7 (5.06) | fixed in RLAMC.md |

Refuted in round 10:

- Twin offsets are dead since e15e8476 (`src/impl/rlamc.c:1435`, reported 2 times; verifiers: at an empty bag they still steer the keep step, and with `dynamic` or `stop` the leader and the stop test)
- CI's rlamc test fails at HEAD in test_rlamc_lamc_fit_chooses_length_scale (`test/rlamc_test.c:2478`; verifiers: the reviewer ran without testdata; with it, as in CI, it passes)

Also measured, not new: at 55430 (user setting) the depth 0 search handed
on all three of Nigel's strong exchanges; 13H REO at 60822 is never
evaluated, but log 80 found it 12.3 behind the default's choice. In 17-32%
of depth 1 decisions at bag 1-7 the chosen play has 12 samples while
another play on the same 12 seeds has a higher own mean (3.07's mechanism).
A cache check found 0 mismatches over 3,416 decision, 663 finish and
822,485 rollout cache hits at 60822.

## End of the review

Ten rounds. Every open question is in RLAMC_DECISIONS.md. The end-of-loop
checks (full clang-tidy, cppcheck and test suite) are left for Josh.

# Second loop (12-02): the changes since the first

Josh, 12-02: an adversarial review of the changes since the first loop
(63 commits, 745ecace..87e7b93d on lamc-phase1, without the merge from main),
until no high or medium issue is left, then CI. Severity: high, can change
the sim's choices or results, or a crash, undefined behaviour, a data race or
thread-count dependence; medium, a real defect that cannot change choices
(wrong output or help, a leak, a test or harness that checks or measures the
wrong thing, a CI failure); low, the rest. The first loop's rules hold: no
mutation testing, no test-gap findings. Each round: five area reviewers
(the depth 1 search and pre-endgame rule; the sim integration and options;
the depth 0 search; moves and threads; tests and harnesses), then one
refuting verifier for each high or medium finding. Findings and votes:
`~/rlamc_work/review2/`.

## Loop 2, round 1 (12-02, at 87e7b93d)

18 findings, 14 after merging duplicates; 8 high or medium verified: 7
confirmed, 1 refuted (to low). Low findings are recorded without
verification.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.1.1 | rlamc | high | `src/impl/rlamc.c:892` | With 1 tile in the bag a play has at most 8 scenarios, so the pre-endgame screen (every 8th) valued every play on one fixed scenario; the 16 finalists came from huge ties, and in 5 of 36 bag-1 positions the rule chose a play below its own exact best (mean loss 2.1 win% a decision). Also: screen ties did not go to the better static play, as the comment said | fixed: every play valued exactly at bag 1; ties by static order |
| L2.1.2 | lamc | high | `src/impl/lamc.c:930` | A move list of added plays only, with -lamcfinal, read the search's play list at index -1 (heap overflow) | fixed: only plays addmoves listed are subtracted; guard on baseline 0 |
| L2.1.3 | lamc | high | `src/impl/simmer.c:320` | addmoves of a play already listed (or the same play twice) took a place from the depth 0 search: -numplays 15 simulated 14, then 13 | fixed: each added play recorded once, with whether it lengthened the list |
| L2.1.4 | lamc | high | `src/impl/lamc.c:505` | A reused depth 0 context bounded a search by the largest -lamcevaluated it had seen, not the search's own: in autoplay with RLAMC on for one player, the other player's searches evaluated 256 plays, not 128, depending on how games fell to workers | fixed: each search's own limit |
| L2.1.5 | moves | high | `src/ent/validated_move.c:671` | addmoves with the same play twice in one command aborted the program (also on main) | fixed: added once |
| L2.1.6 | moves | medium | `src/ent/validated_move.c:160` | An exchange typed in another tile order was listed twice | fixed: a typed exchange's tiles are sorted as the generator's |
| L2.1.7 | tests | medium | `test/rlamc_test.c:510` | rlamccr's random-rack judge let an opponent who had just exchanged redraw the tiles it threw back (26% of draws in one RCR_POS_FILE case) | fixed: draws as random_variable.c does after an exchange |

Low, recorded (fixed where cheap): the pre-endgame rule dropped the pass
when a position has over 1024 plays (fixed: lamc_keep_pass); an enum
comment in rlamc_args.h described the wrong constants (fixed); the -rlamc
help and RLAMC_LOW_BAG's comment did not mention that peg chooses the reply
at bag 1 (fixed); a pat test comment sat above the wrong function (fixed); a
dead variable in test_rlamc_parse_keys (fixed); rlamccr crashed on a
position file with no usable lines, and mixed RCR_SKIP into pos-file
indices (fixed).

Refuted to low: rlamc_worker_reset kept the pre-endgame cache (the verifier
found no case within a sim; fixed anyway, as the other caches are cleared).

CI at 87e7b93d: cppcheck flagged `rcr_read_play`'s game as a pointer to
const (fixed).

## Loop 2, round 2 (12-02, at 312ac219)

8 findings; 6 high or medium verified, all confirmed.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.2.1 | rlamc | high | `src/impl/rlamc.c:889` | At bag 2 the screen values a play on only 4 to 6 scenarios, and plays with the same draw count share them, so values tie in coarse groups and the 16 finalists missed the exact best in 15 of 100 greedy-game positions (CSW21; NWL20 16 of 98), 2.0 win% a decision, up to 53 | fixed: RLAMC_PEG_FINAL 48 (3 of 100, 0.08 win%, about 1.35 times the rule's work, as the reviewer measured) |
| L2.2.2 | sim | medium | `src/ent/validated_move.c:175` | Round 1's exchange sort ran in the parser GCG loading shares, so loaded exchanges lost their typed order: the gcg unit test aborted (CI) and GCG export wrote -IKO for -KOI | fixed: only plays added to a move list are sorted |
| L2.2.3 | lamc | high | `src/impl/lamc.c:736` | A depth 0 search the time limit stopped before its first round selected candidates from a GP never made (segfault at -tlim 0.0001 on a fresh context) or, on a reused one, from the last position's fit | fixed: such a search hands on nothing, and the sim simulates its own plays |
| L2.2.4 | tests | medium | `test/rlamc_test.c:4387` | rlamctrace scored with fixed utility weights, ignoring RT_SETTINGS | fixed |
| L2.2.5 | tests | medium | `test/rlamc_test.c:989` | rlamcpeg built its config with the unit-test defaults (PAT off), not the program's; RLAMC.md row 116's static ranks came from it | fixed: rcr_cli_config; row 116 annotated |
| L2.2.6 | tests | medium | `test/rlamc_test.c:852` | rlamccr's pos-file mode printed bag plus the unknown opponent rack (14 for a bag of 7) | fixed: the real bag |

Low, recorded: the -sfinish help and SimArgs.finish_endgame said the finish
is by static equity, which with RLAMC on is by search (help fixed);
rlamccr's pos-file mode takes one RCR_LAST_MOVE for every line, and runs
without inference when it is not given.

## Loop 2, round 3 (12-02, at 404f68df)

10 findings; 3 high or medium verified: 1 confirmed, 2 refuted to low. No
high finding.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.3.1 | tests | medium | `test/rlamc_test.c:1108` | rlamccr accepted RCR_ACTUAL_RACK in pos-file mode, where a GCG position does not know the opponent's rack: the actual-rack judge played an opponent with no tiles (100% wins, +196 and +216 spread) | fixed: refused in pos-file mode |

Refuted to low: added plays topped up past -it and -tlim after a LAMC
search (the snoprune protection RLAMC_DECISIONS 3.1 chose); snoprune
matching a typed exchange only in typed order (as on main and at
745ecace).

Low, recorded (fixed where cheap): a trailing '/' in an -rlamc spec added a
copy of the level before it (refused now); the empty-bag constants' comment
gave 96 rollouts for 42 (fixed); RlamcWorker.game_is_current was never read
(removed); RLAMC.md gave RLAMC_PEG_FINAL as 16 (fixed); rlamcpeg printed bag
plus the unknown rack (fixed); RCR_PEG_TOP's doc said the stages halve to 2
(fixed); pos-file mode judges one exchange typed in two orders as two plays.

## Loop 2, round 4 (12-02, at 6bfd0806)

9 findings; 1 high verified and confirmed. Nothing else above low.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.4.1 | tests | high (harness crash) | `test/rlamc_test.c:488` | rlamccr's judge reused arm A's inference settings, which a sim without inference leaves unset: RCR_SINFER=0 (or -sinfer false in RCR_A) with the default RCR_JUDGE_INFER=1 crashed on a NULL thread control | fixed: the combination is refused |

Low, recorded: an -rlamc level of only commas, and integer values of spaces
or past the int range (both gone with the spec parser, row 126); the
analyze report header gives the standard sim's -tlim and
-minplayiterations; the depth 0 search runs when -lamcfinal is at most
-lamcfinalstatic; comments in lamc_test.c, rlamc_args.h and rlamc_test.c
(fixed); pat_test's utility check reads the bag with the unknown rack.

## Loop 2, round 5 (12-02, at b4c18767)

Round 5 reviewed b4c18767, the change from the `-rlamc` spec to plain options, and 88dd150f. 24 findings, 16 after merging; 3 medium verified and confirmed. Nothing high.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.5.1 | rlamc | medium | `src/impl/config.c` (config_load_rlamc_option) | Every refused `-rlamc*` value got one message about the number of values per level, even for one value out of range or a bad word (`-rlamcplies 99`, `-rlamcpeg t`) | fixed: the message names the real reason (the range, true or false, lamc or topk, too many values, no value) |
| L2.5.2 | lamc | medium | `src/impl/config.c` (config_load_rlamc) | A refused command still wrote `-rlamc` and `-rlamcdepth`: after `set -rlamc true -rlamcpool 1` the sim ran RLAMC and the autoplay players did not, until `-rlamc` was given again | fixed: the options load into a copy that is kept only when every value loads |
| L2.5.3 | rlamc | medium (CI) | `src/impl/rlamc.c:858` | cppcheck constParameterPointer: `rlamc_pre_endgame_play`'s game (CI's cppcheck failed on b4c18767) | fixed: const |

Low, fixed: the RLAMC switches now take a prefix of true or false like every other switch; `-rlamcpeg`, read only at the first level, takes one value; RLAMC.md, docs/lamc-plan.md and test comments that still described the spec; rlamccr refused an inferring judge under RCR_CHOOSE, where nothing is judged; rlamcpeg crashed without RPEG_CMDS; contribute dropped an exchange listed again in another tile order without refusing it (the list sorts the tiles as it adds them; 4b502b6c). The empty-value path clang-tidy found in the new loader is refused.

## Loop 2, round 6 (12-02, at 7f06b74e)

11 findings, 10 after merging; 1 medium verified and confirmed. Nothing high.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.6.1 | lamc | medium | `src/impl/config.c` (config_load_lamc) | A refused `-lamcrounds` or `-lamcevaluated` still marked the value as the user's, so every later RLAMC sim's depth 0 search took 12 rounds and 128 plays instead of RLAMC's 24 and 256 (JOSH2, seed 7: the table of an explicit `-lamcrounds 12`) | fixed: the flag is set only when the value loads |

Low, fixed: the `-rlamcsamples` and `-rlamcpool` help now gives their empty-bag values, and the `-rlamcpeg` help the bag-2 screen; an empty comma-separated value is named as missing, not counted as too many; comments the rename split mid-sentence; rlamctrace's doc and header and the tests' "spec" wording; the rlamccr header names RCR_POS_FILE in place of the skip and bag range it ignores; docs/lamc-plan.md's search section names the options (the reply cache marked removed).
Low, not changed: a setting that a command does not give keeps its earlier value at every level, as every other option keeps its value from command to command (design).

## Loop 2, round 7 (12-02, at 1cfff323)

12 findings, 7 after merging; 2 medium verified and confirmed. Nothing high.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.7.1 | sim | medium | `src/impl/config.c` (config_load_data) | L2.6.1 for the per-player options: a refused `-mi1`, `-mi2`, `-tl1` or `-tl2` still marked the value as the player's, so that player's RLAMC autoplay sims kept 500 rollouts or 60 s in place of RLAMC's 50 and 180 s | fixed: each flag is set once both players' values load (checked by a probe of the autoplay args: refused values leave 50 and 180, accepted ones apply) |
| L2.7.2 | tests | medium (harness output) | `test/rlamc_test.c` (rlamccr header) | The header printed "inference on" from RCR_SINFER alone, though an arm's own `-sinfer` overrides it and positions from RCR_POS_FILE without RCR_LAST_MOVE infer nothing; it never gave the random-rack judge's inference | fixed: each arm's and the judge's inference as they run |

Low, fixed: the pre_endgame comment gives the bag-2 screen; the test_rlamc_options comment the rename garbled; RLAMC.md's `-lamctwins` default (true) and the removed `-lamcrefinecap` row; RLAMC.md's cache paragraph names `-rlamcfinish`; rlamctrace's header labels its valuing settings RT_VALUE_H and RT_VALUE_FIN, and the RT_VALUE_FIN doc gives RT_FINISH's effect.

## Loop 2, round 8 (12-02, at afb6ce14)

The reviewers also swept the branch's options for state written before the value is checked (L2.5.2, L2.6.1, L2.7.1). 1 medium verified and confirmed. Nothing high.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.8.1 | sim | medium | `src/impl/config.c` (config_load_rlamc) | A refused `-rlamc` value went on to load `-rlamcdepth`, whose parser saw the earlier error and reported the valid depth as malformed, first: `set -rlamc maybe -rlamcdepth 2` printed "failed to parse integer value for rlamcdepth: 2" | fixed: a refused -rlamc stops the load; tested by the command's status |

Low, fixed: a refused command no longer writes one player's accepted `-tl1` or `-mi1` (both players' values are kept only once both load); the `-rlamcdepth` help says a level searches at the next level's plies; rlamc.h's step 3 needs `-sfinish` as well; the rlamccr header says "not run" for the arms with RCR_POS_FILE and for the judge with RCR_CHOOSE, and that inference needs a known last play.

## Loop 2, round 9 (12-02, at 4ae200d6)

7 findings, 6 after merging; 1 medium verified and confirmed, 2 refuted. Nothing high.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.9.1 | lamc | medium | `src/impl/config.c` (config_load_lamc) | A command refused for a later `-lamc*` option still wrote `-lamcevaluated` or `-lamcrounds` and marked it as the user's: after `set -lamcevaluated 128 -lamcfinal 999` (refused) the RLAMC sims searched 128 plays at depth 0, not 256 (60822: the table of an accepted `-lamcevaluated 128`) | fixed: the LAMC options, -lamc, -lamc1 and -lamc2 load into copies kept only once every value loads; loading stops at the first refused value |

Refuted as outside the review (before 745ecace), and fixed with L2.9.1 anyway: a refused `-lamc*` value made the valid options after it report as malformed. Refuted: an added play the depth 0 search also picks taking one of its places.
Low, fixed: the per-player staging comment; the rlamccr header says "not run" for the arms RCR_CHOOSE skips; rlamccr refuses an RCR_CHOOSE that names no arm and runs at least one thread.

## Loop 2, round 10 (12-03, at af8a24b1)

6 findings, 4 after merging; 3 medium verified and confirmed (two the same defect). Nothing high.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.10.1 | rlamc, lamc | medium | `src/impl/config.c` (config_load_command) | Round 9 staged each group of options on its own, so a command refused by an option of a later group still kept the earlier groups' values: `set -lamcevaluated 128 -lamcrounds 12 -rlamcpool 1` (refused) left the RLAMC sims' depth 0 search at 128 plays and 12 rounds; `set -lamc true -rlamcpool 1` turned LAMC on; `set -rlamcpool 4 -tl1 abc` kept the pool | fixed: config_load_command saves the rollout settings (-lamc*, -rlamc*, -sfinish, the sims' per-play minimum and time limit, shared and per player, and their set flags) and restores them when any option refuses the command |
| L2.10.2 | tests | medium (harness output) | `test/rlamc_test.c` (rlamccr) | With RCR_CHOOSE and RCR_POS_FILE, rlamccr reported and hashed the file's plays as the arm's choices | fixed: the combination is refused |

Loop 2's rounds 5 to 10 kept finding one defect class, state a refused command leaves behind, one group at a time. The rollback in config_load_command covers every option of the rollout settings at once.

## Loop 2, round 11 (12-03, at ded7ce6f)

10 findings, 6 after merging; 1 medium verified and confirmed. Nothing high.

| id | area | severity | where | finding | status |
|---|---|---|---|---|---|
| L2.11.1 | tests | medium | `src/impl/config.c` (ConfigRolloutState) | The rollback left out `-apstaticbag`, which loads with the rollout settings: `set -apstaticbag 3 -tl1 abc` (refused) kept 3, so later autoplay played static moves until the bag held 3 tiles | fixed: in the snapshot, and tested |

Low, fixed: config_load_command's comment moved back above it; lamc_choose_candidates' doc names the time-limit case; play_feature_defs.h no longer mentions gradient steps (removed with the ascent proposal); seven asserts in rlamc_test.c that checked an error stack nothing wrote to; the census rollout test's "spec" names.
