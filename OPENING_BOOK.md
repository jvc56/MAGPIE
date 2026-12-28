# Opening book plan

A plan for giving MAGPIE an opening book built from birdtest's opening-rack
simulations. The book is one file, `data/books/<lexicon>.obk`, holding the
pooled sim results of every rack. With it:

- `rgs` (and `sim` and `gs`) on an empty board shows those results at once,
  laid out like a live sim's table;
- autoplay plays the book's best play on turn 0 without generating or
  simulating.

Both read the same pooled results, so they always agree on the best play.

## Status (2026-12-06)

Implemented for CSW24 as stacked PRs. The plan below is kept as written;
this section records where the result differs from it. A smaller "quick"
book for autoplay can come later if the 1.3 GB file proves too big for it.

| PR | Repository, branch | Contents |
|---|---|---|
| A | MAGPIE-DATA `opening-book-tools` | `data/opening_book.py` (pool, validate), its tests, a CI workflow |
| 0 | MAGPIE `opening-book` | this plan |
| 1 | MAGPIE `opening-book-file` | the `.obk` file, `convert pooled2book` |
| 2 | MAGPIE `opening-book-rgs` | `-obook`; `rgs`, `sim` and `gs` show the book on the game's first move |
| 3 | MAGPIE `opening-book-autoplay` | autoplay's `-book`, `-book1`, `-book2`, from the book `-obook` loads |
| 4 | MAGPIE `opening-book-data` | `download_data.sh --book` |

The fixture book of step 3.2 is not in testdata: the tests build their own.

Results:

- **Job settings** (step 0) come from birdtest's job config, which the pooled
  file's header line and the book's settings keep: CSW24 leaves, 5 plies, 100
  plays, 500 to 1,000,000 iterations a play, stopping at 99% (gk16), top-two
  sampling, utility 1.0 x win% + 0.5 x spread / 100, `winpct_english`,
  inference on, bingo bonus 50, `standard15`, classic. The export's sha256 is
  `261461ab...bd49877`.
- **The rule check** (step 2) adopted pooling. Of 246 racks where pooling and
  the vote disagree (every rack with a pooled gap of at least 0.2, then random
  ones), a 400,000-iteration sim of the two plays with the job's settings
  ranked the pooled pick first on 176, the vote's on 67, and 3 were the same
  play. The mean is +0.118 points for pooling (t = 9.9).
- **Ties** go to pooled win%, then static equity, then the move's notation
  (not `compare_moves`), which Python can apply.
- **Passes** are plays: eight CSW24 racks' pooled best is a pass, and the book
  holds one.
- **First move only:** `rgs` uses the book only for the game's first move:
  the board is empty, no turn has been scoreless and neither player has
  scored. After an opening pass or exchange the board is still empty, but
  what that turn implies about the opponent's rack changes the unseen tiles,
  so the book's sims no longer describe the position. Autoplay's `-book`
  likewise plays only on turn 0.
- **Autoplay** (step 6): with `-book false`, CSW24 static autoplay (40,000
  games, seed 7, 4 threads pinned) gives results identical to `main`'s, in
  the same time (median of five runs: 16.57 s, against 16.69 s on `main`).
  With the book, the static player won 50.6% of 93,958 divergent games out of
  100,000 game pairs (+1.15 points a game). That was measured with an
  earlier build that stored only the best plays; reading them from the `.obk`
  gives identical results (20,000 game pairs, seed 11).
- **Names and formats** (exact layouts in `docs/data-formats.md`):
  - The tools are one script, MAGPIE-DATA's `data/opening_book.py`
    (`pool`, `validate`), with `data/test_opening_book.py`.
  - `<LEX>.pooled.jsonl` (7.2 GB, a header line with the job's config, then a
    line per rack) is what MAGPIE reads. `<LEX>.openings.tsv` (55 MB,
    `# key value` header lines, then `rack<TAB>move`) is a readable summary of
    the best plays; MAGPIE does not read it.
  - The `.obk` header is the magic, 20 uint32s and the job's settings JSON. A
    play is 40 bytes and a rack's record 408, so CSW24's book is 1.3 GB (663 MB
    gzipped). The only flag is `NO_CONSENSUS`. `StEq` is the static equity,
    which the book has; the UCGI columns it lacks print `-`.
  - `convert pooled2book <lexicon>` takes names, not paths, and has no
    `-partial`. The tests build their own small fixtures, so testdata is
    unchanged.
- **Publishing** (steps 3 and 7): the book is the `CSW24.obk.gz` asset of the
  MAGPIE-DATA release `book-CSW24-20261206`, which is never marked latest.
  Each data release's `manifest.json` gives it, with its sha256s, under
  CSW24's `book` (MAGPIE-DATA's `lexica.json`), and `data fetch book` and
  `download_data.sh --book` read it there. `data fetch` and plain
  `download_data.sh` leave books out.
- **Still to do:** archive the raw export (3 GB, `~/opening_book_work/raw`)
  before the signed URL expires on 2026-12-10. It is too big for one release
  asset (2 GB), so split it.

## 1. The data

The source is the birdtest export of job
`fa99891d-e24c-4b7e-b329-89d9e5dc335b` (the short link resolves to a signed
S3 URL that expires on 2026-12-10). A copy is kept in
`~/opening_book_work/raw/fa99891d-opening-racks.ndjson.gz`: 3.18 GB gzipped,
about 14 GB of NDJSON. The prototype scripts and their output are in
`~/opening_book_work/prototype/`.

The export holds one JSON record per sim:

| Field | Meaning |
|---|---|
| `rack` | Seven-tile rack, blanks as `?` |
| `moves` | That sim's top 10 plays, ranked by `blended_utility` (every record is sorted by it; 57% are not sorted by win%) |
| `moves[].{move, score, equity, iterations, win_percentage, blended_utility}` | `equity` is the static equity, the same in every sim of the rack |
| `moves[].plies[0..1].{average_score, bingo_percentage}` | Two plies of per-ply statistics |
| `num_moves` | How many plays that sim ranked |
| `consensus` | `{results, top_count, runner_up_count, settled, without_consensus, top_move}`, identical on every record of the rack |
| `task_id`, `submitted_at`, ... | Bookkeeping. `position`, `inference` and the game fields are always null |

The scan of the whole export found the following:

- There are 6,735,009 records covering 3,199,724 racks, which is every
  seven-tile rack the English distribution can deal (blanks included).
  Each rack has exactly `consensus.results` records, each from its own task.
- The lexicon is **CSW24**. Every word in the 439,454 top plays checked is in
  CSW24, while CSW21 and NWL23 each lack some.
- How the sims of a rack relate:
  - **Sim 1** ranks the whole move list (`num_moves` up to the job's
    `num_plays`, 100 in the records sampled).
  - **Sims 2–N** re-rank exactly sim 1's 10 leaders (`num_moves` 10; the
    candidate sets match on all 3,199,724 racks).
  - Sims are added until the leader is 2 votes ahead, up to 10.
- 3,097,506 racks (96.8%) have 2 sims that agree. 102,218 racks (3.2%) have
  3–10 sims. Of those, 4,652 reached 10 sims without a consensus (for
  example 5–5).
- Most contested racks are near-identical plays: blank designations,
  QADi/QuAD, CAPABly/PAyBACk. Some sims stopped at about 504 iterations
  because the plays were judged alike, so their votes are coin flips.

The export does **not** state the job's settings: leaves, plies, `num_plays`,
iteration and stopping settings, utility weights (`blended_utility` differs
from win%/100, so the spread weight is nonzero), win% model, bingo bonus,
layout or MAGPIE version. Step 0 gets them from birdtest.

## 2. Choosing one best play per rack

**Rule: pool every sim of the rack and take the play with the highest pooled
blended utility.**

All the sims rank the same 10 candidates. For each candidate:

```
pooled_iterations = sum over sims of iterations
pooled_X          = sum over sims of (iterations * X) / pooled_iterations
```

Here X is `blended_utility`, `win_percentage`, and each ply's
`average_score` and `bingo_percentage`. A sim's mean over n rollouts, weighted
by n, gives the mean over all rollouts of all sims: the same estimate one sim
running all those iterations would give.

The best play is the one with the largest pooled blended utility, the
criterion the job itself ranked by. Ties go to pooled win%, then static
equity, then MAGPIE's move order (`compare_moves`), so the result is
deterministic. The vote counts (how many sims ranked each play first) are
kept as information and are not used to choose.

Why pooling rather than the alternatives:

- **The consensus vote** throws away the margins and the iteration counts. A
  504-iteration sim counts as much as a 480,000-iteration one, and the 4,652
  no-consensus racks need an arbitrary tiebreak. On the 3,299 racks whose vote
  is tied, the exported `top_move` is the first sim's leader 47% of the time
  and the last sim's 49%, so it follows no rule visible in the data.
- **Sim 1 alone** ignores up to 9 sims. On contested racks its leader differs
  from the pooled leader 51% of the time (52,529 of 102,218).
- **Pooling** uses every rollout, weighs margins, and needs no tiebreak beyond
  exact equality.

How often pooling and voting disagree:

| Racks | Pooled best differs from vote |
|---|---|
| 2 sims (3,097,506) | 671 (0.02%) |
| 3–10 sims (102,218) | 10,562 (10.3%) |
| no consensus (4,652) | 2,269 (49%) |

Across the 11,233 racks where they disagree, the pooled best leads the vote's
pick as follows:

| Quantile | Blended utility (points) | Win% |
|---|---|---|
| Median | 0.01 | 0.00 |
| 90% | 0.11 | 0.12 |
| 99% | 0.25 | 0.30 |
| Max | 0.80 | 0.96 |

The maximum is ADDEHNR, where the vote picks HANDED and the pooled best is
HADDEN. The choice matters for a few hundred racks, and pooling is the rule
that uses the evidence for them.

Each rack also gets two flags for the full book: `NO_CONSENSUS`, and
`POOLED_DIFFERS_FROM_VOTE`. Displays use them to mark racks whose top plays
are statistically close.

The export has no standard errors, so pooling weighs by iterations rather
than by inverse variance. If later opening jobs record per-play standard
deviations (see Later), the pooling can switch to inverse-variance weights
without changing the file formats.

## 3. The opening book

The book is a separate file, `data/books/<lexicon>.obk`, memory-mapped through
`src/compat` and loaded only on request. It is self-contained: it needs no
other precomputed table.

**Index.** Record i is the rack whose multiset rank is i. The rank is the
rack's position in machine-letter lexicographic order over the letter
distribution's tile counts. A table of size (alphabet × (RACK_SIZE + 1))
computes the rank, so the file stores no keys and has no collisions, and a
lookup is O(alphabet).

**Header.** It records what the book was built from and with:

- magic `MAGPIEOB`, format version, header bytes
- `rack_size`, `board_dim`, plies stored (2), moves per rack (10),
  `num_racks` (3,199,724)
- `kwg_hash`; `klv_hash` of the job's leaves; letter distribution, layout,
  bingo bonus, variant
- the job's settings from step 0: plies, `num_plays`, iteration and stopping
  settings, utility weights, win% model, MAGPIE version
- source: job id, export date, pooling rule

**Record per rack** (fixed size):

```
u8  num_sims, top_votes, runner_up_votes, flags
u16 num_moves_ranked (by sim 1)
u8  num_moves_stored, pad
10 x BookMove, by pooled blended utility, best first (index 0 = autoplay's play):
    OpeningMove move           12   kind (none, placement, exchange), row,
                                    col, dir, num_tiles, tiles[7] in board
                                    order (a blank carries the blank flag)
    u32 pooled_iterations       4
    u16 win_pct                 2   units of 100/65535 %
    u16 blended_utility         2   units of 1/65535
    i32 static_equity           4   millipoints
    u16 score                   2
    u8  votes, pad              2   sims that ranked this play first
    2 x { u16 avg_score (0.01 pt), u16 bingo_pct (100/65535 %) }   8
                                   = 36 bytes
```

That is 8 + 360 = 368 bytes per rack, about 1.18 GB uncompressed. The 16-bit
fields keep more precision than the displays print (two decimals). Storing
`float`s instead would take about 1.56 GB. The compressed size is measured
in step 4.

**Display.** When the board is empty, the rack is full, and a matching book
is loaded, `sim`, `gs` and `rgs` (everything that ends in `impl_sim`) do the
following instead of simulating:

- Load the book's plays as the move list, in book order, so `commit 1`,
  `show` and the rest refer to them as after a sim.
- Print the sim table (`Move Lv Sc BU Wp Eq StEq It P1-S P1-BP P2-S P2-BP`),
  with `StEq` and the UCGI SE columns shown as `-` because the export has no
  standard errors, plus a `Vt` (votes) column.
- Print header lines for the book, the sims pooled, the consensus state and
  flags, and "sim 1 ranked N plays; its 10 leaders shown".

`-obook false` or a non-matching book falls through to a live sim. The book
lookup is a pure function of the rack, so `cmd_api` and the TUI get it too.
WASM does not get the book (the file is too large) and simulates live.

## 4. Step-by-step

PRs stay focused: steps 1–3 are MAGPIE-DATA work, and steps 4, 5, 6 and 7
are one MAGPIE PR each.

### Step 0: Pin the source (birdtest)

1. Get job `fa99891d-e24c-4b7e-b329-89d9e5dc335b`'s spec from birdtest: its
   leaves (KLV hash), plies, `num_plays`, iteration and stopping settings,
   cutoff, utility weights, win% model, bingo bonus, layout, variant,
   settlement rule, and the MAGPIE versions its workers ran.
2. Record the export's sha256 next to the spec. Archive the raw export as a
   MAGPIE-DATA release asset (`opening-sims-fa99891d`), since the signed URL
   expires.

### Step 1: Pooling tool (MAGPIE-DATA)

1. Add `opening_book/pool_opening_sims.py`, grown from
   `~/opening_book_work/prototype/{flatten,pool}.py`:
   - Stream the NDJSON export, group a rack's sims with an external sort, and
     apply section 2's rule.
   - Write `CSW24.opening_pooled.jsonl`: one line per rack, sorted by rack,
     holding the votes, flags, `num_moves_ranked`, and the 10 candidates with
     pooled stats, best first.
   - Write `CSW24.opening_best.tsv`: `rack<TAB>move`, in MAGPIE's move
     notation. It is 55 MB, or 12.6 MB gzipped.
   - Run with `python3 -I`, since the export is untrusted data.
2. Add `opening_book/validate_opening_book.py`, which checks:
   - 3,199,724 racks; each rack's record count equals its `results`;
   - later sims' candidates equal sim 1's top 10;
   - static equity is the same across sims;
   - the disagreement counts in section 2 reproduce.
3. Add `test_pool_opening_sims.py`, like `test_xs_codebook.py`, on a
   hand-made export with 2-sim, contested and no-consensus racks plus exact
   ties.
4. Add `opening_book/README.md`, covering the source, the rule and how to
   rebuild.

### Step 2: Check the rule against a deeper sim (MAGPIE + MAGPIE-DATA)

This is not optional, because the rule decides about 11,000 racks' plays.

1. Sample 500 of the 11,233 racks where pooled and vote disagree. Weight the
   sample toward large gaps; include all racks whose gap is ≥ 0.25 points.
2. For each, simulate only the two plays (as a contribute task's
   `candidates` does) with the job's settings and 10 times the job's
   iterations. Use different seeds, and at most 10 threads.
3. Count which rule's pick the deep sim ranks first. Adopt pooling if it
   wins clearly. If not, revisit section 2 before anything is published.
   Stop as soon as the result is clear.

### Step 3: Publish the data (MAGPIE-DATA)

1. The book (step 4 writes it) is too big for the git tarballs, about 1.2 GB
   uncompressed. Publish it as a MAGPIE-DATA GitHub release asset
   (`book-<YYYYMMDD>`, CSW24), with its sha256 in
   `opening_book/manifest.json`. The data tarball does not change.
2. Add a small fixture book to the testdata tarball: about 50 racks covering
   placements, exchanges, blanks, contested and no-consensus racks, and a
   missing rack. Bump the testdata version.

### Step 4: Book file and converter (MAGPIE)

1. Add `src/ent/opening_book.{h,c}`:
   - the header and record structs, as in section 3;
   - the multiset rank;
   - mmap load through `src/compat`, with little-endian reads through
     `src/compat/endian_io.h` where the mapped bytes are not used in place;
   - `opening_book_lookup(book, rack)`;
   - accessors that turn the fixed-point fields back into doubles.
2. Add `convert pooled2book <pooled jsonl> <out .obk>`. It reads the pooled
   JSONL with `src/util/json.h` and validates every play on an empty board
   with `validated_moves_create` (no phonies); a play that is not legal for
   its rack is an error that names the line. It writes records in rank
   order, refusing duplicates or missing racks unless `-partial` is given
   (for the fixture).
3. Build `CSW24.obk` from step 1's output. Check that every record's best
   play equals the best-plays file's play for the rack; this check is a test
   on the fixture too. Publish it (step 3.1).
4. Tests (`test/opening_book_test.c`, registered in `test/test.c`):
   rank/unrank round trip over all racks of a small distribution; load the
   fixture; field precision; a truncated file is refused; reject a book whose
   header does not match the game. Skip under `BOARD_DIM=21` through a
   helper's return value; never delete.
5. Before pushing, run `python3 format.py --write`. Run `./cppcheck.sh`,
   `./tidy.sh`, `python3 check_portability.py` and
   `python3 check_windows_compile.py` at the end.

### Step 5: Show the book in `rgs` (MAGPIE)

1. Add the `-obook <name>` option, which loads `data/books/<name>.obk`
   (`DATA_FILEPATH_TYPE_BOOK` in `src/ent/data_filepaths.h`); `-obook false`
   unloads it. Unset by default.
2. In `impl_sim`, take the book path of section 3 when it applies. The table
   comes from a new `src/str/opening_book_string.c` that reuses
   `sim_string.c`'s grid code, with UCGI output too.
3. Tests: `rgs` on an empty board with the fixture prints the book table and
   loads the move list; a non-full rack, a non-empty board or a mismatched
   book simulates as before.
4. Document `-obook` in the help text and README.

### Step 6: Autoplay plays the book's opening (MAGPIE)

1. Add player options `-book1`, `-book2` and `-book` (both players),
   default `false`. They play from the book `-obook` loads. Carry them
   through `AutoplayArgs`. Audit designated initializers, since a new field
   zero-initializes. A contribute request never sets them (reset to false in
   `config_contribute_reset_player_settings`).
2. In `game_runner_choose_best_move` (`src/impl/autoplay.c`), before the
   `static_until_bag` check, return the book play when all of these hold:
   - `turn_number == 0`;
   - the player has the book on;
   - a book matching the game is loaded;
   - the rack is full;
   - the record's best play is not of kind `NONE`.

   To return it, build the `Move` from the book's `OpeningMove`: the score
   comes from the board scoring that move validation uses, and the equity
   is the score plus the value of the leave it keeps. No move generation,
   no sim. Set `turn_was_book` so stats and the positions recorder can tell
   (new analysis name `"book"`). Leave generation refuses `-book`.
3. Only turn 0 is the context the sims measured. Using the book on an empty
   board after the opponent's opening exchange is a follow-up, to be decided
   by its own game pairs.
4. **Free when off:** the check runs once per game and touches nothing
   movegen uses. Benchmark static autoplay with `-book false` against `main`
   (the control, which must measure ~0) and with `-book true`.
5. **Quality:** run game pairs on CSW24 with every setting the same except
   the book, at most 10 threads, stopping once the result is clear:
   ```
   set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all -numplays 1 -obook CSW24 -book1 true
   autoplay games 100000 -gp true -threads 10 -seed 42
   ```
   Then 2-ply simmers with `-book1 true` against `-book1 false`. Expected
   result: win% at least equal, and turn 0 costs no time. Report both in
   the PR.
6. Document `-book*` in the help text and README.

### Step 7: Download and docs (MAGPIE)

1. Add `./download_data.sh --book` to fetch and verify (sha256) the release
   asset into `data/books/`. A plain run and `data fetch` still skip it, so
   CI and default installs stay small.
2. Add the book to AGENTS.md's setup notes.

### Later

- **Other lexica (NWL23, ...):** run the same opening-rack job on birdtest,
  then steps 1–4 with the lexicon swapped. The formats already carry the
  lexicon.
- **Better source data:** opening jobs that record each play's win% and
  equity standard deviations (new `CapturedPlay` fields and contribute keys).
  They would let pooling use inverse-variance weights and fill in the book's
  `StEq`/SE columns. Recording more than 10 plays in sim 1 would let the book
  show more of its ranking.
- **Book on by default** in autoplay once step 6's game pairs show it is
  at least as strong.

## 5. Decisions

1. **Pooled blended utility as the rule** (section 2): adopted after step 2's
   check.
2. **Hosting the full book:** a GitHub release asset, gzipped.
3. **16-bit fixed-point stats**, not floats.
4. **Turn 0 only** for autoplay's book, for now.
