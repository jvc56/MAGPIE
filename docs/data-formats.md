# Data formats and conversions

The [README](../README.md#data) describes MAGPIE's data directory. This page
covers building its derived files by hand, and the compact codecs.

`help convert` lists every conversion.

## Rack info tables and rack-equity KLVs

A rack info table is built from a KLV and a wordmap, and stores each full
rack's precomputed leave values. It therefore belongs to a *(lexicon, leaves)*
pair rather than to a lexicon: CSW24 played with `CSW_quackle_leaves` and CSW24
played with its own leaves need different tables. `klvwmp2rit` takes the KLV's
and the wordmap's names separately so the output does not have to borrow one of
theirs:

```
magpie> convert klvwmp2rit CSW24.CSW_quackle_leaves english CSW_quackle_leaves CSW24
```

Both extra names are optional and default to the output's, so the short form
still works where a table really is named after its lexicon:

```
magpie> convert klvwmp2rit CSW24
```

`rackequity2klv` turns a generation's aggregated full-rack results into the KLV
they imply, which is the other half of a leave-generation run when the games
were played somewhere else. It reads `lexica/<name>.csv`, one
`rack,count,equity_sum` row per full rack:

```
magpie> convert rackequity2klv gen1 english
```

Every full rack the distribution draws must appear exactly once. A rack with a
count of zero is not the same as a missing rack — it was enumerated and never
drawn, and contributes a mean of zero at full draw weight, exactly as it does
inside a `leavegen` run — so a file that omits one is refused rather than having
its gaps valued at zero. This is what birdtest's server uses to build each
generation's KLV.

## Opening books

MAGPIE-DATA's `data/opening_book.py` pools a birdtest opening-rack job, which
simulates every full rack on the empty board several times, into two files in
`data/books/`: `<lexicon>.openings.tsv`, the best play of each rack, and
`<lexicon>.pooled.jsonl`, every reported play of each rack with its statistics
pooled over the rack's sims. A play's pooled statistic is the
iteration-weighted mean over the sims, and the best play has the highest pooled
blended utility, the criterion the job ranked by.

`openings2rit` attaches the best plays to a rack info table, as its openings
section, for autoplay's `-book`. `klvwmp2rit` does it on its own when the
openings file is there. The third argument names the openings file, which
defaults to the table's lexicon:

```
magpie> convert openings2rit CSW24
```

`pooled2book` builds the opening book that `-obook` loads,
`books/<lexicon>.obk`, from the pooled file. Every play is checked on an empty
board of the lexicon, letter distribution, layout, bingo bonus and variant the
file names. The book keeps each rack's top ten plays in 408 bytes, indexed by
the rack's rank among all full racks, so CSW24's book is 1.3 GB:

```
magpie> convert pooled2book CSW24
```

The on-demand test `bookrit` checks that every rack's best book play is the
rack info table's opening play (`MAGPIE_BOOK_DATA_PATHS` sets where it looks).

## Lexica from text files

`text2kwg` and `text2wordmap` build a lexicon's KWG and wordmap from
`lexica/<name>.txt`, one uppercase word per line. The words do not need to be in
any particular order: the convert commands sort them before building. That
matters because the DAWG builder requires lexicographic order and does not check
for it, and unordered input silently produces a much larger graph encoding the
same words. The README's [Comparing lexica](../README.md#comparing-lexica)
example uses them.

## Compact position and game codecs

The codecs and word-frequency trainer are C-only and add no build dependencies.
Use `make word_frequencies BUILD=no_pgo_release` to build the training tool.
Use `conv counts2xsw` to create word codebooks, `conv cgp2xsp` / `xsp2cgp` for
positions, and `conv gcg2xsg` / `xsg2gcg` for games. See
[XS codecs](xs-codecs.md) for commands, immutable data installation, wire
formats, and compatibility tests.
