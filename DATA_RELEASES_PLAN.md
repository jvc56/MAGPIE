# Data releases: new lexicon editions without a MAGPIE update

## Goal

A new edition of a lexicon family MAGPIE already knows (CSW27, NWL26, RD30,
FRA25…) reaches users when it is published in MAGPIE-DATA, with no new
MAGPIE or MAGPIEdx release.

- **CLI users** get it by running `magpie data fetch` again.
- **MAGPIEdx desktop users** see it in the Lexicons window and download it there.
- **Web users** see it once the site is redeployed by hand.

A new family (a new name prefix) or a new language still needs an engine
change and a release. That is out of scope.

## Decisions

| Question | Decision |
|---|---|
| Where data comes from | MAGPIE-DATA GitHub releases, tagged `data-YYYYMMDD` |
| Which release | GitHub's latest release, through `https://github.com/jvc56/MAGPIE-DATA/releases/latest/download/manifest.json`. This address isn't rate limited as the API is. |
| Book releases | Never "latest": created with `gh release create --latest=false`. Each data release's manifest points to its books by tag. |
| Changing a release | Not possible: immutable releases are turned on for MAGPIE-DATA, so a tag's files never change. |
| Lexicons already downloaded | On desktop, updated only when the user clicks Update. Nothing updates by itself. (The web keeps no lexicon files between visits, so it uses what was last deployed.) |
| Web | Redeployed by hand after a data release (Actions ▸ Deploy web) |
| Development and CI | Pinned to one release tag, since tests depend on exact data |
| Trust | The manifest's hashes are trusted because the manifest comes over HTTPS from MAGPIE-DATA, and immutable releases mean a published release can't be changed. Signing the manifest is not part of this plan. |

## What a release holds

Tag `data-YYYYMMDD`. A rebuild on the same day is `data-YYYYMMDD-2`, never a
replaced release. Its assets:

| Asset | Used by | Notes |
|---|---|---|
| `manifest.json` | everyone | described below |
| `data-YYYYMMDD.tgz` | CLI, `download_data.sh`, CI | One file. The 40 MB chunks were only there because git limits files to 100 MB, and a release file can be up to 2 GiB. Today's tarball is about 345 MB. |
| each file of `data/`, one asset per file | MAGPIEdx desktop, web packaging | Asset names can't contain `/`, so a file's asset name is its path with `/` replaced by `__` (`lexica__CSW27.kwg`, `strategy__winpct_english.csv`). That keeps every name unique. |

Opening books stay in their own `book-<LEXICON>-<date>` releases, which are
never marked latest.

Definitions stay out of the release. They live in MAGPIE-DATA's top-level
`defs/`, not in `data/`, and the GUI keeps downloading them from the main
branch (`DEFINITIONS_FILES` in `gui/src/definitions.rs`).

### `manifest.json`

This extends today's `DataManifest` (`api/magpie-types/src/data.rs`). The
current `version` and `commit` fields give way to `format` and `tag`.

```json
{
  "format": 1,
  "tag": "data-20270115",
  "baseUrl": "https://github.com/jvc56/MAGPIE-DATA/releases/download/data-20270115",
  "tarball": { "source": "data-20270115.tgz", "sha256": "…", "bytes": 362000000 },
  "common": [
    { "path": "layouts/standard15.txt", "source": "layouts__standard15.txt", "sha256": "…", "bytes": 244 }
  ],
  "distributions": {
    "english": [ { "path": "letterdistributions/english.csv", "source": "letterdistributions__english.csv", "sha256": "…", "bytes": 273 } ]
  },
  "lexica": [
    {
      "name": "CSW27",
      "distribution": "english",
      "current": true,
      "definitions": "CSW27",
      "files": [ { "path": "lexica/CSW27.kwg", "source": "lexica__CSW27.kwg", "sha256": "…", "bytes": 0 } ],
      "book": {
        "tag": "book-CSW27-20270201",
        "source": "CSW27.obk.gz",
        "gzSha256": "…",
        "sha256": "…",
        "bytes": 1300000000
      }
    }
  ]
}
```

- **`format`** is a whole number, bumped only when older MAGPIEs can't read the
  data. A new edition never bumps it. A build that receives a format it
  doesn't know keeps the data it has and says a newer MAGPIE is needed for
  newer data.
- **`current`** replaces `CURRENT_LEXICA` (`gui/src/lexicons.rs`): the
  lexicon is listed with the current editions rather than under "Older
  lexica". The current editions are shown in manifest order, which replaces
  the order of `CURRENT_LEXICA`.
- **Word map sizes stay out of the release.** Releases hold no word maps,
  since clients build their own. The size in the build note stays an
  estimate in the client: `WORDMAP_MB` keeps the measured sizes, and a
  lexicon it doesn't list takes the size of the newest listed edition of
  its family (the same name without its number). For example, CSW27 takes
  CSW24's 179 MB.

  Editions of a family differ by a few percent: CSW07 to CSW24 range from
  170 to 179 MB, and NWL20 and NWL23 are 123 and 128 MB. The word graph's
  size doesn't predict the word map's: their ratio runs from 25 (OSW) to 74
  (DISC2). A lexicon with no edition in the table still gets "a few hundred
  MB". Re-measure the table when convenient; that's not needed for users.
- **`definitions`** replaces `DEFINED_LEXICA`'s list of which lexica have
  definitions (`gui/src/definitions.rs`).
  It names the `defs/<name>.tsv` file to use, and nothing more: the file is
  on main, which can change after the release, so a size or hash here could
  go stale. The "about 18 MB" the Lexicons window shows before the download
  stays an estimate in the client, as word map sizes do: `DEFINED_LEXICA`
  keeps the sizes it has, and a definitions file it doesn't list takes the
  size of the newest listed edition of its family.
  Without it, the fallbacks that exist today apply (an older CSW edition uses
  CSW24's definitions).
- **`book`** replaces `OPENING_BOOKS` in `gui/src/lexicons.rs`,
  `data_fetch_books` in `src/impl/data_fetch.c`, and `OPENING_BOOKS` in
  `download_data.sh`.
- The description ("Collins Scrabble Words 2027") still comes from the name,
  as `lexicons::description` already does for CSW, NWL, TWL and WOW, and the
  letter distribution still comes from the name's prefix in the engine
  (`ld_get_type_from_lex_name`). Neither needs a manifest field.

## Steps

Each step is one focused PR. Step 1 changes nothing users see, because it
republishes today's data as the first release.

### 1. MAGPIE-DATA: the release workflow

- Move `gui/scripts/make_data_manifest.py` into MAGPIE-DATA. It writes the
  manifest from the repo's own files, so it no longer downloads them.
- Add a workflow, run by hand with a tag, that:
  1. builds `data-YYYYMMDD.tgz` from `data/`, as the versioned tarballs are
     built now;
  2. uploads every file of `data/` as its own asset;
  3. writes `manifest.json` and uploads it last, so a release whose upload
     failed partway has no manifest and can't be read;
  4. publishes the release as latest.
- Add the per-lexicon fields (`current`, `definitions`, `book`) to a small
  file in MAGPIE-DATA, `lexica.json`, which the workflow reads. A new edition
  is published by adding its files and its line in `lexica.json`, and
  setting `current` off for the edition it replaces.
- Turn on immutable releases in the repository's settings.
- Edit `book-CSW24-20261206` so it isn't marked latest.
- Publish today's data (the `data-20260925` tarball's contents) as the first
  release.

### 2. CLI: `magpie data fetch` reads the latest release

`src/impl/data_fetch.c`, `data_fetch.h`, `exec.c`:

- **`data fetch`:**
  - downloads `releases/latest/download/manifest.json` and checks its `format`;
  - downloads the tarball (`baseUrl` + `tarball.source`), checking its size and
    SHA-256 against the manifest;
  - unpacks it as now;
  - writes the tag to `.data-version`.

  When `.data-version` already holds that tag, it says the data is current
  and downloads nothing.
- **Streamed to disk.** The tarball is about 345 MB and arrives in one piece,
  so it's written to disk as it downloads, as books already are
  (`data_fetch_book`), never held in memory. Progress is reported every 10%,
  as for books.
- **`data fetch -release <tag>`** fetches that release's manifest
  (`releases/download/<tag>/manifest.json`) instead of the latest.
- **`data fetch book`** reads its books from the manifest: each lexicon's
  `book`, downloaded from `releases/download/<book.tag>/<book.source>`.
- **Removed:**
  - `DATA_FETCH_VERSION`, `DATA_FETCH_COMMIT`, `DATA_FETCH_DEFAULT_BASE_URL`;
  - the `data_fetch_chunks` and `data_fetch_books` tables.

  Added: `DATA_FETCH_FORMAT` (1), the one format this build reads.
- **A lexicon that isn't there.** When `set -lex CSW27` finds no such
  lexicon in a data directory that `data fetch` filled, the error adds: "Run
  `magpie data fetch` to get the latest lexica."
- **Tests** (`test/data_fetch_test.c`) run against a local manifest and
  tarball through the existing base URL argument, covering:
  - a manifest with an unknown format, which is refused and leaves the data
    as it was;
  - a tarball whose hash doesn't match the manifest, which is refused;
  - a directory already at the manifest's tag, which downloads nothing.

  Nothing in the unit tests reaches the network.

### 3. Development and CI: one pinned tag

- Add `data-release.txt` at the repo root, holding one tag (`data-20260925`
  at first).
- `download_data.sh` reads it and fetches that release's tarball and books,
  checked against that release's manifest. `MAGPIE_DATA_RELEASE=latest
  ./download_data.sh` fetches the latest instead.
- **CI:**
  - the data cache keys (`downloaded-data-files-N`, `windows-data-files-N`,
    `downloaded-data-files-wasm-N`, in every workflow that has them) become
    keys made from the tag in `data-release.txt`;
  - the `run-tests.yml` check that `DATA_FETCH_COMMIT` matches
    `DATA_COMMIT`, and that the two `OPENING_BOOKS` lists match, is removed,
    since nothing is pinned twice any more.
- **AGENTS.md:** "Taking a MAGPIE-DATA rebuild" becomes: set the tag in
  `data-release.txt`.
- **Test data** (`TESTDATA_VERSION`) stays as it is.

### 4. MAGPIEdx desktop: the manifest is read at run time

- **Where the manifest comes from:**
  - The app keeps the last manifest it fetched as `manifest.json` in its
    user data folder.
  - It fetches the latest manifest:
    - at startup, at most once a day;
    - when the Lexicons window opens, at most once an hour.

    It does this through the engine's HTTP, as the release check does
    (`release_check_run` in `src/impl/engine_dispatch.c`), through a new
    `fetchManifest` request.
  - A manifest is kept only if its `format` is one the app reads and every
    entry parses.
  - The manifest built into the app (`include_str!` of
    `gui/data-manifest.json`, now a copy of a release's manifest) is used
    when there is no fetched one: on a first run offline, or when fetching
    fails.
- **What reads it:** `lexicons::manifest()` returns the fetched manifest when
  there is one, else the built-in one. Its callers stay as they are, apart
  from the lists below:
  - `CURRENT_LEXICA` and `current_and_older` use the `current` flags;
  - `wordmap_size_text` falls back to the newest edition of the family in
    `WORDMAP_MB`, as described under the manifest;
  - `definitions_source` uses `definitions`, and `DEFINED_LEXICA` keeps
    only the size estimates;
  - `OPENING_BOOKS` and `opening_book` use `book`.
- **What was installed from which release.** A download writes the
  manifest entries of the files it installed into `installed.json` in the
  user data folder: each file's path and SHA-256, and the release tag. Files
  aren't hashed at startup.
- **Update, only on a click:**
  - A downloaded lexicon whose files differ from the current manifest
    (different SHA-256 for a path in `installed.json`) shows "Update
    available" in its row of the Lexicons window, with an Update button.
  - Update downloads only the files that changed.
  - Nothing is downloaded until the user clicks.
  - A lexicon that's in use keeps running on its old files until the download
    finishes, as a first download already works.
  - A changed word graph makes the word map out of date. Build word maps
    automatically, or + Word map, already rebuilds it.
  - The same applies to a book whose `sha256` changed.
- **A new edition** appears in the Lexicons window as soon as the fetched
  manifest lists it, with + Download as for any lexicon not yet downloaded.
  A game in it is possible once it's downloaded, as now.
- **Packaging:** `gui/scripts/package_desktop.py` bundles the data of the
  release in `data-release.txt`, so a new install works offline. Bundled
  lexicons are updated through the user data folder like any other.
- **Tests:**
  - a fetched manifest replaces the built-in one;
  - a manifest with an unknown format, or one that doesn't parse, is ignored;
  - the lexicon list and its current and older split follow `current`;
  - `installed.json` against a changed manifest marks exactly the changed
    lexicons for update.

### 5. Web: redeployed by hand

- `gui/scripts/package_web_data.py` packages the latest release's manifest
  and files (or `-release <tag>`) instead of the built-in manifest. The site
  serves its own copy of the data, since its cross-origin headers (COEP)
  likely keep the browser from reading GitHub's release files directly.
- After publishing a data release, deploy the web by hand: Actions ▸ Deploy
  web ▸ Run workflow, with a new version. The workflow is otherwise as it
  is.
- **Per browser:** the web app keeps no lexicon files between visits. The
  worker (`api/web-worker/engine-worker.js`) fetches them from the site in
  each session, and keeps only word maps in IndexedDB, by their word
  graph's SHA-256. So after a redeploy, the next page load uses the new
  files, and a changed word graph builds a new word map. Update on a click
  is a desktop feature only.
- **Browser cache:** the worker requests each file with its SHA-256 in the
  URL (`lexica/CSW27.kwg?sha256=…`), so a copy of an older file in the
  browser's HTTP cache is never used after a redeploy.

## Publishing a new edition, once this is done

1. Add the edition's files to MAGPIE-DATA (`lexica/CSW27.kwg`, `.klv2`, and
   its tables), its line in `lexica.json`, and `current: false` on the edition
   it replaces. Merge.
2. Run the release workflow with tag `data-YYYYMMDD`.
3. If it has a book, publish it as `book-CSW27-<date>` with
   `--latest=false`. The book can come in a later data release.
4. Deploy the web by hand.
5. Whenever convenient (not needed for users): update `data-release.txt` in
   MAGPIE so development and CI use the new data, and refresh the built-in
   `gui/data-manifest.json` from the release.

From step 2:
- `magpie data fetch` gets the new tarball;
- MAGPIEdx lists CSW27 within a day, or at once when the Lexicons window
  opens;
- desktop users with older files downloaded see Update when the files
  changed.

From step 4, the web lists CSW27 on the next page load.

## Edge cases

| Case | Behavior |
|---|---|
| Offline | The CLI says it can't reach MAGPIE-DATA and leaves the data as it is. MAGPIEdx uses its saved manifest, else the built-in one. |
| A manifest with a format this build doesn't read | Refused. The CLI says a newer MAGPIE is needed for this data. MAGPIEdx keeps its saved manifest and says so once in the Lexicons window. |
| A download cut short | As now: each file and the tarball are written in one step after their hash checks, so what was there stays. |
| A release mid-upload | It has no `manifest.json` yet, so `latest/download/manifest.json` either still points at the previous release or returns 404, which counts as offline. |
| A lexicon dropped from a newer manifest | It stays on disk and usable. It's listed as downloaded, with no Update or Download. |
| A book release marked latest by mistake | `latest/download/manifest.json` returns 404, which counts as offline. Fix it by marking the data release latest again. |

## Out of scope

- New families (a new name prefix) and new languages: engine changes, as now.
- Signing the manifest.
- Deploying the web automatically.
- Share links' frozen files (`xs/english-v1`), which stay pinned on purpose.
- Test data (`testdata/`), which stays pinned.
