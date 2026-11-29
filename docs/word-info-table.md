# The word info table: development and retirement

The word info table (WIT, a `.wit` file beside each lexicon, options `-wit`,
`-wit1` and `-wit2`) was an optional move generation table from June to
November 2026. This note records what it was, how it grew, what it measured
at the end, and why it was removed, so that the idea is not rebuilt without
new evidence.

The last commit on `main` that contains it is `e6ecfbbb`.

## What it was

For every word of the lexicon, taken as a block of tiles already on the
board, the table stored one row of letter masks: entry `i` was the set of
letters that appear outside the block in some word `i` letters longer that
contains it. A trie per block length found the row.

The board kept a pointer to the row of every block, updated with the cross
sets. Move generation used the rows in three places, all of them only when
the wordmap was generating:

- **Wordmap anchors.** The masks of an anchor's playthrough blocks were
  intersected into the letters a play there could place. An anchor the rack
  could not fill from those letters was skipped, and so were single subracks
  holding a letter outside them.
- **Shadow, rightward.** A shadow that placed a tile and reached a block
  stopped when the tile could not be in any long enough word containing the
  block.
- **Shadow, word lengths.** From September, "position length" rows gave, for
  a block and its offset in the word, the word lengths that exist. Shadow
  dropped the lengths that do not.

A second structure, the word-plus-floater (WPF) masks, extended the first use
to anchors with two or more blocks: for a block and one other tile at a given
offset, the letters still possible elsewhere.

The CSW24 table was about 130 MB on disk and was built on each machine from
the `.kwg` in a few seconds.

## Development

| Date (2026) | Change |
|---|---|
| 14 June | First version: per-block letter masks, the board's row cache, the wordmap anchor prune (`7f5b94ae`). |
| 22–28 July | Subrack-level pruning; cache and undo fixes; guards for short shadow anchors. |
| 4–6 September | Cache invalidation when boards or lexical data change; the table refuses a KWG it was not built from; a CI sweep of generation with the table against generation without (#610, #616). |
| 7–10 September | Word-plus-floater masks and their C builder; positional word-length masks in shadow; file version 4; automatic upgrade of older files (#682). |
| 1–14 October | The contribute client loads the table a job pins and builds it as disk and memory allow. |
| 11–16 October | Progress reporting for builds (#770); the browser build stops building it (#829); position lengths stored in the file, version 5 (#749). |
| 26 October | On by default (`auto`) with the wordmap and the rack info table when the machine has room, built on first use. |
| 11 November | A loaded table had been switching off the endgame's lane shadow cache; fixed (#952). |
| 28 November | Measured again and removed. |

## What it was thought to be worth

The help text and the contribute client's notes carried figures from the
autumn: about 9% faster simulation beside a wordmap, nothing without one, and
36% for the rack info table beside it against 17% alone. Those were measured
on the builds of that time, on other machines and positions, and the
November measurements below did not reproduce them. What changed in between
was not traced.

## What it measured at retirement

Measured on 28 November 2026 on `main` at `e6ecfbbb`, CSW24, one thread, on
an Apple M4. Results were identical with and without the table in every
comparison; only time differed.

**Simulation** (15 plays, 2 plies, 4,000 iterations, three early-game
positions, best of four runs). Time with the table off, relative to on:

| Position | No pool shift | Exact leave values |
|---|---|---|
| Seven words on the board | 1.000 | 0.990 |
| Empty board | 1.008 | 0.997 |
| One word on the board | 0.937 | 0.939 |

Neutral on two positions and 6% slower with the table on the third. One cost
is structural: a rollout restores its board from the squares it changed, but
with table rows on the board it had to copy the whole board instead.

**Static-player games** (wordmap and rack info table on, 30,000 games a
reading, five interleaved rounds): 936.1 µs per game with the table and
937.6 µs without, a difference of 0.2% inside a round-to-round spread of
about 3%. A first single reading had shown 1.5%; it did not hold up. Without
the rack info table, one reading gave 987.5 µs with and without the table.
After the removal the same games took 939.4 µs.

**Endgame solver.** No effect: over 200 random endgames at 4 plies the total
was 109.65 s with the table and 109.64 s without. The solver generates from a
pruned word list, which turns the wordmap off, and every use of the table
needed the wordmap. A game with a pruned list also cached no rows.

**Endgame and pre-endgame solvers with the table fed in.** In a lab build the
rows were kept through the solve and the shadow stop was added to the
endgame's own shadow routine. Two forms were tried: the full-lexicon table
(valid for a pruned list, since its masks are supersets) and a table built
from the solve's pruned word list (about 0.5 ms to build at the median).

| | Full-lexicon table | Table from the pruned list |
|---|---|---|
| Endgames, 200 positions: time | 1.063x | 1.070x |
| Endgames: shadow checks that stopped a search | 0.06% of 30 million | 1.1% |
| Pre-endgame, 1 in the bag, 59 positions: time | 1.050x | 1.067x |

Both were slower in every group examined (stuck tiles or none, long solves
or short, full racks, few tiles), with the same values and node counts. The
stop rarely fires because the letter it tests has already passed the board's
extension sets, which require it to sit next to the block in some word of
the pruned list; the table adds only a minimum word length. Keeping the rows
current on every move cost more than the stops saved.

Not measured: more than one thread, late midgame boards in simulation, and
lexica other than CSW24.

## Why it was removed

- It no longer made simulation faster, which is where most move generation
  time goes, and it made one of three positions slower.
- It could not help the endgame or pre-endgame solvers, as shipped or fed in.
- It made no measurable difference to the static player.
- Against that stood a 130 MB file per lexicon, a first-use build, a parallel
  cache on the board, three options, a file format with three versions, and
  the invalidation rules that came with all of it.

## What the removal leaves behind

- **Options.** `-wit`, `-wit1` and `-wit2` no longer exist. A saved settings
  file that names them still loads.
- **Files.** `.wit` files are no longer read or built. Existing ones can be
  deleted.
- **Conversions.** `convert kwg2wit`, `kwg2witifneeded` and `kwg2witv4` are
  gone.
- **Builders.** `builders` still prints `wit_builder_version`, at 1, the
  value it last had. birdtest's server requires the field and files the
  tables it already built under `wit-1`. The field can go once the server no
  longer reads it.
- **Contribute.** A job may still state `use_wit` for a player or pin a file
  with the role `wit`. The client accepts both and ignores them, so workers
  on this version keep serving a server that has not caught up. Moves are the
  same either way. A server that builds its reference tables with this
  version must stop asking for the table first.

## If the idea comes back

The useful question is not whether a mask can rule a letter out, but whether
it rules out something the cross sets, the extension sets, the wordmap's miss
filter and the rack info table's playthrough masks have not already ruled
out, at less than the cost of keeping it current. Count how often a new check
fires on checks that reach it before timing anything, and time whole
simulations and solves, not move generation alone.
