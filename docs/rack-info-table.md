# The rack info table: development and retirement

The rack info table (RIT, a `.rit` file per lexicon and leaves, options `-rit`,
`-rit1`, `-rit2` and `-ritmmap`, built with `convert klvwmp2rit`) was an
optional move generation table from April to December 2026. This note records
what it was, how it grew, what it measured at the end, and why it was removed,
so that the idea is not rebuilt without new evidence.

The last commit on `main` that contains it is `cfd2252f`.

## What it was

For every full rack of a letter distribution, the table stored what move
generation otherwise works out from the KLV and the wordmap each time it sees
the rack:

- the leave value of every subset of the rack, packed as 24-bit integers, and
  the best leave of each size;
- the best exchange;
- for each number of tiles played, which word lengths a non-playthrough play
  can make, and the best leave among the subracks that make one;
- for a play through one tile, a mask of the letters some subrack forms a word
  with, and for two or more tiles, per-length masks for 6- and 7-tile plays;
- the rack's bingos, inline.

Move generation looked the rack up once per generation (with a small
per-thread cache) and used the entry in place of the KLV walk, the shadow's
word-existence checks and, for full-rack bingos, the wordmap lookup. A table
caches leave values, so it belonged to a (lexicon, leaves) pair: its name was
`<lexicon>.<leaves>`, or `<lexicon>` for the lexicon's own leaves.

The English table was 1.9 GB on disk (1,885,416,064 bytes, the same for every
English lexicon, since its size follows the distribution), took one to three
minutes of every core and about 2.4 GB of memory to build, and was loaded
whole or memory-mapped.

## Development

| Date (2026) | Change |
|---|---|
| 10–13 April | First version: leave values, best leaves and best exchange, playthrough unions, multi-playthrough masks, inline bingos, 24-bit leaves, `-ritmmap`, a per-thread lookup cache, the `ap_rit` CI shard (#514). |
| 20 April | A per-thread KLV-leaves cache (the "mini-RIT") gives runs without a table most of the leave-lookup saving. |
| 24 July | Leave generation goes without the table: its KLV changes every generation. |
| 5–6 September | Wordmap lookups deferred to record time when the table is loaded, and made free when it is not (#614). |
| 14 September–14 October | The contribute client checks tables against the hash a job pins, builds them as disk and memory allow, and maps them (0.1.2, 0.1.3). |
| 26–28 October | On by default (`auto`) when the machine has room, built on first use and listed in `auto_tables.txt`; a table built from other inputs is refused. |
| 20 December | Measured again and removed. |

## What it was thought to be worth

The help text said "about 17% faster simulation" with a wordmap, and the
contribute client's notes "+17% simmer, +6% static" (`tablebench`, CSW24, four
threads), from the autumn's builds. Since then the KLV-leaves cache, the
subrack enumeration cache and the wordmap's own speedups have taken most of
what the table saved, and the measurements below did not reproduce the figure.

## The measurements

Taken on 20 December 2026 on an Apple M5 Max, with a PGO build of `gui-plan`
plus the open pass-inference and belief PRs, NWL23, the match settings
(`-passinfer true -poolshift exact -pccands 25 -pcplies 4 -isteerracks 250`),
`choose 0 0 20` (a 30-second-game clock, about 1.8 seconds a move) on
positions from a ZeroBerry match. `-rit true` against `-rit false`, each pair
run in both orders. A sim's budget is time, so the measure is sim iterations
per move, paired by position.

| Threads, inference | Positions | RIT run first | RIT run second |
|---|---|---|---|
| 18, MAGPIE's | 45 (31 simmed) | +5.1% (cool machine) | +0.3% |
| 18, belief network (`-ibelief`) | 45 (31 simmed) | +0.3% | −0.5% |
| 1, MAGPIE's | 20 (14 simmed) | +1.4% | −0.3% |

Over both orders at one thread: +0.5% (95% interval −0.1% to +1.2%, 28
pairs). The first 18-thread run was on a cold machine; every later pair is
within about 1%.

MAGPIE's own inference was faster with the table, in every order: 4–5% at 18
threads (time ratios 0.949 and 0.961) and 3.7% at one thread (geometric mean
per position; 1.3% in total time). The belief network's inference does not use
the table. Results do not depend on it: move generation with and without the
table produced identical move lists, as the `ap_rit` CI shard checked on 5,000
game pairs.

Not measured: CSW24 and other lexica, other machines, static-player games, the
endgame and pre-endgame solvers.

## Why it was removed

At steady state it no longer makes sims faster, and an inference 4–5% faster
is a small share of a move. It costs 1.9 GB of disk per English lexicon and
leaves pair, minutes to build on first use, and about 5,000 lines of code: the
table, its builders, the move generator's fast paths, the first-use build,
contribute's pinned builds, and tests.

`.rit` files already on disk are no longer read and can be deleted.
