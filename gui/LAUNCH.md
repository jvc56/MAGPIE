# Launching MAGPIEdx

How to take MAGPIEdx from this branch to its first public release, with a
beta round first so testers can try the real installers before everyone
else gets them.

Steps marked **⏸ Pause** are where you stop and check things by hand
before going on. The examples use **0.3.0** for the first beta, which is
the version `main` has now, and `jvc56/MAGPIE-beta` for the betas'
repository.

---

## What goes live, and where

| Piece | Where people get it | Published by | When |
| --- | --- | --- | --- |
| Web app | https://magpiedx.birdtest.org | **Deploy web** workflow, run by hand from main with a new `web-vX.Y.Z` tag | Whenever you run it, independent of releases |
| Betas | https://github.com/jvc56/MAGPIE-beta/releases, a repository of their own | You, from files the release workflows built ([step 3](#3-build-and-publish-the-first-beta)) | When you publish one |
| Desktop app (installers) | The GitHub release `vX.Y.Z` | `scripts/release.py`; the **Release GUI** workflow adds the installers | Within minutes of the release, if its builds passed |
| Command line | The same GitHub release `vX.Y.Z` | `scripts/release.py`, with the **Release Windows/macOS/Linux** workflows | When you let the script publish ([step 6](#6-the-real-release)), an hour or two after starting it |
| Download page | https://jvc56.github.io/MAGPIE/ | **Download page** workflow, on any push to main that changes the page | Reads the releases live: never needs redeploying for a release |

The download page is [gui/download/index.html](download/index.html). It
finds the newest release with MAGPIEdx's installers when it loads, picks
the right one for the visitor's computer, and has install steps for each
system. Below that it offers the MAGPIE command line from the newest
release that has it. To see it before a release has installers, run
`python3 gui/download/preview.py --open`: it shows the page with sample
releases, and a bar for picking the visitor's system and the release
situation.

The first browser version of MAGPIE (`wasmentry/`) stays up at
https://magpie.birdtest.org, beside the new web app. The launch changes
nothing there; it is [retired later](#worth-doing-later).

## How the beta works

**Betas are published in a repository of their own**, `jvc56/MAGPIE-beta`,
which holds nothing but beta releases. This repository gets no release and
no version tag until the real one. That matters for two reasons:

- **Nobody stumbles on a beta.** A GitHub pre-release here would not be
  hidden: it would be the first entry on the Releases page, which is where
  the README sends people to install MAGPIE, and GitHub can email it to
  everyone watching the repository's releases. A draft release is hidden,
  but testers couldn't download it either.
- **The release notes cover everything since the last real release.**
  `scripts/release.py` lists the pull requests since the newest `vX.Y.Z`
  tag or release in this repository. With a beta tagged here, that would
  be the beta, and the notes would leave out everything the beta had.

So **never push a `vX.Y.Z` tag by hand.** Pushing one makes the release
workflows publish a pre-release here, for everyone to see.

The rest follows from that:

- **The beta's files are the release workflows' own.** Run by hand, without
  a tag, they build, test and smoke-test every installer as they do for a
  release, then keep the files for you instead of publishing them.
- **Each beta has its own version number**, exactly three numbers (no
  `-beta.1`), set by `MAGPIE_VERSION` in `src/impl/config.c`. A fix after
  beta 0.3.0 ships as beta 0.3.1, and so on. A tester's bug report then
  says which build they have, and birdtest can tell the builds apart.
- **The real release is newer than every beta** (0.3.2 after betas 0.3.0
  and 0.3.1). MAGPIEdx's update check only looks at this repository's
  releases, and only offers a newer version, so this is what gets testers
  off the beta.

---

## 0. Before you start (once)

- [ ] **`gui-plan` has everything**: #1162 (merged on 27 December), the
  commits not pushed yet, and this version of this guide (the one before
  had betas as pre-releases here).
- [ ] **CI is green on the launch PR** (#1090, `gui-plan` into main),
  including **Test GUI** and **Deploy web**'s pull-request run (it builds
  and tests the web app without deploying it). On 26 December it failed on
  C and Rust formatting, clang-tidy, cppcheck, and `belief_features.c` not
  compiling under GCC's sanitizer build. main's own CI was failing too, on
  formatting, clang-tidy and cppcheck. `scripts/release.py` checks main's
  CI and formatting before it releases, so clear both.
- [ ] **All four release workflows pass on `gui-plan`.** The pull request
  doesn't run them, and it has no macOS tests of the command line, so a
  failure would otherwise first show in step 3. Run `ci` first, and once
  its `windows-data` job is done, the four:

  ```bash
  gh workflow run run-tests.yml --ref gui-plan
  # once windows-data has passed:
  for workflow in gui windows macos linux; do
    gh workflow run release-$workflow.yml --ref gui-plan
  done
  ```

  `windows-data` saves the test data that Release Windows and Release macOS
  need. Without it their tests stop at "Failed to restore cache entry", and
  rerunning them doesn't help until it has run on the same branch or on
  main.
- [ ] **The betas' repository exists.** Create it once:

  ```bash
  gh repo create jvc56/MAGPIE-beta --public --add-readme \
    --description "Beta builds of MAGPIE, for testers"
  ```

  It has to be public for testers to download from it, so it shows on your
  profile and in GitHub's search. Give it a README that says these are test
  builds, and links to https://github.com/jvc56/MAGPIE/releases/latest for
  everyone else. Leave its Issues on: that's where testers report problems.
- [ ] **The download page's `?beta` address reads that repository.** It
  now looks for pre-releases in this one, and there won't be any. With
  `?beta`, `gui/download/index.html` should take betas from
  `jvc56/MAGPIE-beta`'s releases and ignore this one's pre-releases, with
  "Report a problem" going to that repository's issues. `preview.py` and
  the comment in `download-page.yml` describe the old way too. Without
  this change, everything below still works, but testers use the beta
  repository's own page and can't try the download page.
- [ ] **Cloudflare is set up for the web app.** The Pages project exists
  (named by the repository variable `CLOUDFLARE_PAGES_PROJECT`, or
  `magpiedx`), and the repository has the secrets `CLOUDFLARE_API_TOKEN`
  and `CLOUDFLARE_ACCOUNT_ID` (Settings ▸ Secrets and variables ▸ Actions).
  On 26 December neither secret was there.
- [ ] **Whoever runs birdtest.org's DNS is ready** to add a record for
  magpiedx.birdtest.org in step 2. magpie.birdtest.org's record stays as
  it is.
- [x] **GitHub Pages is on for the download page:** Settings ▸ Pages ▸
  Build and deployment ▸ Source: **GitHub Actions**.
- [x] **Immutable releases are off** (Settings ▸ General ▸ Releases). The
  Release GUI workflow adds its installers to a release after it's
  published, which immutable releases forbid.
- [ ] **The data the app ships with is the release you want.**
  `data-release.txt` names a MAGPIE-DATA release, and
  `gui/data-manifest.json` must be that release's `manifest.json`. The
  desktop installers carry that data, and the web app uses MAGPIE-DATA's
  latest release. Both are `data-20261226` now.
- [ ] **The download sizes people are told are right.** `data-20261226` is
  446 MB. The first-run question (`src/impl/exec.c`), `data fetch`'s help
  (`src/impl/config.c`), the README, `scripts/release.py`'s notes, the
  macOS installer's last page (`macos/resources/conclusion.html`) and the
  download page still say 195, 340 or 345 MB.
- [ ] **Beta testers are lined up**, ideally covering Windows (x64, and
  ARM if anyone has one), macOS (Apple silicon and Intel) and Linux
  (Ubuntu or Debian).

## 1. Merge the launch PR

Merge #1090 into main once CI passes, **with a merge commit, not a
squash**:

```bash
gh pr merge 1090 --merge
```

GitHub builds the release notes' list from the pull requests whose commits
are on main. A merge commit keeps the pull requests that were merged into
`gui-plan`, about 30 of them; a squash would leave one line for all of
MAGPIEdx.

Then keep the `gui-plan` branch until the release is out: step 6 uses it to
check the notes.

What follows by itself:

- The **Download page** workflow publishes the page at
  https://jvc56.github.io/MAGPIE/. Until a release has installers, it says
  no version of MAGPIEdx has been released yet. Its links to the web app
  work once step 2 is done. Only this repository's list of deployments leads
  there yet.
- **`ci` runs on main**, and so do the four release workflows, without
  publishing. If those fail with "Failed to restore cache entry", rerun
  them once `ci`'s `windows-data` job has passed.
- Nothing else goes live: the web app and the releases each wait for you.

## 2. Put the web app live

The web app deploys to its Cloudflare Pages project, where you check it at
the project's own address before giving it its own,
magpiedx.birdtest.org. Anyone with the address can use it from then on, but
nothing points people there until [step 7](#7-announce). It comes before
the beta because the desktop app's share links open there.

1. **Optionally, check the build before deploying.** Every **Deploy web**
   run on a pull request that passes uploads the site it built as the `web-site`
   artifact (kept 7 days). Serve it locally with the headers the engine
   needs:

   ```bash
   gh run download <run id> -n web-site -D /tmp/magpiedx-site
   python3 gui/e2e/serve.py --directory /tmp/magpiedx-site
   # then open http://localhost:8767
   ```

2. **Deploy:** Actions ▸ **Deploy web** ▸ Run workflow, on **main**, with a
   version never used before, such as `web-v0.1.0`. It builds, runs the
   browser tests, deploys to Cloudflare Pages, and tags the commit.
3. **Look it over at https://magpiedx.pages.dev** (the project's name, if
   you gave it another): it loads, and a sim runs.
4. **Point magpiedx.birdtest.org at it.** In Cloudflare, open the Pages
   project ▸ **Custom domains** ▸ **Set up a custom domain**, and add
   `magpiedx.birdtest.org`. Whoever runs birdtest.org's DNS then adds a
   CNAME record for `magpiedx`, to `magpiedx.pages.dev`. Cloudflare shows
   the domain as **Active** once it sees it. Leave magpie.birdtest.org's
   record alone.

### ⏸ Pause: check the web app

At https://magpiedx.birdtest.org, in Chrome, Firefox and Safari, and on
a phone:

- [ ] It loads, and the engine works: Moves lists plays, a sim runs and
  gets faster with threads (a missing cross-origin header shows as a very
  slow sim or a reload on first visit).
- [ ] The lexica download from Lexicons…, and CSW24 and NWL23 work.
- [ ] A game loads from the Load box (a Woogles or cross-tables id), and a
  GCG opens with Open GCG….
- [ ] Analyze game runs and grades a few turns.
- [ ] Share makes a link to magpiedx.birdtest.org, and the link opens the
  position in a new window.
- [ ] Another language (Settings ▸ Appearance ▸ Language) shows the app in
  it, and English comes back.
- [ ] Reloading keeps the game and the settings.
- [ ] Help ▸ Using MAGPIEdx opens, and its links work.
- [ ] https://magpie.birdtest.org still opens the first browser version,
  and one of its share links still opens there.

A web fix doesn't wait for anything: merge it to main and run Deploy web
again with the next version (`web-v0.1.1`). If a deploy breaks the site,
Cloudflare's Pages project ▸ **Deployments** can roll back to the one
before while you fix it.

## 3. Build and publish the first beta

main is already at 0.3.0, so the first beta needs no version bump. Start
once main's `ci` has passed. Run everything from your MAGPIE checkout.

1. **Put the commit on a branch of its own**, so that every workflow builds
   the same commit however main moves, and start the four workflows on it:

   ```bash
   version=0.3.0
   git fetch origin main
   git show origin/main:src/impl/config.c | grep 'define MAGPIE_VERSION'   # must say $version
   git rev-parse origin/main   # the commit, for the testers' notes
   git push origin origin/main:refs/heads/beta/$version
   for workflow in gui windows macos linux; do
     gh workflow run release-$workflow.yml --ref beta/$version
   done
   ```

2. **Wait for all four to pass.** They usually take under an hour.
   Follow them with:

   ```bash
   gh run list --branch beta/$version --event workflow_dispatch
   ```

   If one fails, open its run, and rerun the failed jobs if the failure
   looks like a fluke (a download timing out, say). For "Failed to restore
   cache entry", run `gh workflow run run-tests.yml --ref main`, wait for its
   `windows-data` job, and then rerun. A failure in the code needs a fix
   on main and the next version: go to
   [step 5](#5-fix-and-publish-the-next-beta).
3. **Download what they built:**

   ```bash
   beta=/tmp/magpie-beta-$version
   for workflow in gui windows macos linux; do
     run=$(gh run list -R jvc56/MAGPIE --workflow release-$workflow.yml \
       --branch beta/$version --event workflow_dispatch --status success \
       --limit 1 --json databaseId --jq '.[0].databaseId')
     [ -n "$run" ] || { echo "release-$workflow has not passed"; break; }
     gh run download "$run" -R jvc56/MAGPIE -D $beta/$workflow
   done
   find $beta -name "magpiedx-$version-*" -o -name "magpie-$version-*" | sort
   ```

   The last command must list **17 files**: the app's five installers, each
   with its `.sha256`, and the command line's seven. With any other
   number, don't publish.
4. **Write the testers' notes** in `$beta/notes.md`: what to try, how to
   install it (link to the steps under Installing on
   https://jvc56.github.io/MAGPIE/, for the "Run anyway" and "Open Anyway"
   warnings), where to report problems (the beta repository's issues), and
   the commit it was built from.
5. **Publish it in the betas' repository:**

   ```bash
   gh release create v$version -R jvc56/MAGPIE-beta \
     --title "MAGPIE $version beta" --notes-file $beta/notes.md \
     $(find $beta -name "magpiedx-$version-*" -o -name "magpie-$version-*")
   ```

   The `-R jvc56/MAGPIE-beta` is what keeps it out of this repository.

### ⏸ Pause: check the installers and the download page

**This repository:**

- [ ] https://github.com/jvc56/MAGPIE/releases shows nothing new: v0.2.0 is
  still the first entry, and still **Latest**.

**The download page:**

- [ ] https://jvc56.github.io/MAGPIE/ still says no version of MAGPIEdx has
  been released, and offers the command line's v0.2.0.
- [ ] If the page reads the betas' repository:
  https://jvc56.github.io/MAGPIE/?beta shows **Beta: version 0.3.0**,
  offers the right installer for the computer you open it on, and lists
  all five installers with their sizes and checksums.
- [ ] It looks right on a phone (it points to the web app) and in dark
  mode.

**The installers**, ideally on each system (testers can cover what you
can't):

- [ ] **Windows:** the setup runs after **More info ▸ Run anyway**, MAGPIE
  Dioxus appears in the Start menu, and it opens.
- [ ] **macOS:** the `.dmg` opens, MAGPIE drags into Applications, and it
  opens after **Privacy & Security ▸ Open Anyway**. Try both Apple silicon
  and Intel if you can.
- [ ] **Linux:** `sudo apt install ./magpiedx-0.3.0-linux-x86_64.deb`
  installs it, and MAGPIE opens from the applications menu.
- [ ] On each: CSW24 and NWL23 work offline straight away, another lexicon
  downloads, a sim and an endgame run, Analyze game finishes, and Help ▸
  Using MAGPIEdx opens.
- [ ] A game against MAGPIE plays, with a clock and with a phony to
  challenge, and its clock still runs out after switching to another tab
  and back (#1162).
- [ ] Contribute to birdtest… (in the MAGPIEdx menu, or File on a Mac)
  starts, and Follow on the board
  shows the game being played.
- [ ] MAGPIEdx ▸ Check for updates… says it's the latest version (it only
  looks at this repository's releases).
- [ ] Uninstalling works: Windows' Installed apps, deleting MAGPIE from
  Applications, or `sudo apt remove magpiedx`.
- [ ] **The command line** runs on each system you can try, and offers to
  download its data on first run.

When you're happy, **send the testers
https://jvc56.github.io/MAGPIE/?beta**, or
https://github.com/jvc56/MAGPIE-beta/releases/latest if the page doesn't
read the betas' repository yet. Tell them:

- report problems in the beta repository's issues, with the version from
  About MAGPIE (in the Help menu, or the MAGPIEdx menu on a Mac);
- MAGPIEdx won't tell them about a new beta, so you will. It will offer
  the real release, but the command line has no such check, so its testers
  have to download the release themselves;
- contributing to birdtest from a beta counts: the results go to the real
  server.

## 4. Run the beta

Collect reports, fix on main, and decide which fixes have to be in the
release. Small web fixes can go out at once (step 2's redeploy); the
installers wait for the next beta.

If a fix changes what a birdtest task computes, note why above
`MAGPIE_VERSION` in `src/impl/config.c`. **Don't raise birdtest's minimum
version to a beta's**, neither `MIN_MAGPIE_VERSION` nor the minimum of a job
that normal contributors work on: it tells everyone below it to update, to a
version this repository doesn't have yet. Raise it after step 6.

## 5. Fix and publish the next beta

1. **Bump the version on main.** In the pull request with the last fix, or
   one of its own, change `#define MAGPIE_VERSION "0.3.0"` in
   `src/impl/config.c` to `"0.3.1"`, and merge it once CI passes.
2. **Repeat [step 3](#3-build-and-publish-the-first-beta)** with
   `version=0.3.1`, and its pause for what the fixes touched.
3. **Tell the testers.** The `?beta` page and the beta repository's
   `releases/latest` both move to the new beta by themselves, so the link
   stays the same.

Repeat until a beta is good.

## 6. The real release

`scripts/release.py` makes the real release from main. The beta isn't
promoted: the release is built again, from a commit that should differ from
the last beta's only in its version.

1. **Check what has landed since the last beta:**

   ```bash
   git fetch origin
   git log --oneline origin/beta/0.3.1..origin/main
   ```

   Anything here is something no tester has tried. Either publish another
   beta with it, or be sure you're happy to ship it. Hold other merges to
   main until the script has merged its version bump.
2. **List everything since v0.2.0**, to check the notes against:

   ```bash
   gh api repos/jvc56/MAGPIE/releases/generate-notes --jq .body \
     -f tag_name=v0.3.2 -f target_commitish=main -f previous_tag_name=v0.2.0
   git log --first-parent --no-merges --format='%h %s' v0.2.0..origin/gui-plan \
     | grep -v '(#'
   ```

   The first command lists the pull requests, and is what the script writes
   the notes from. It publishes nothing. The second lists what was committed
   to `gui-plan` without a pull request, which the script only knows as
   #1090. Some of it matters to people who only use the command line, so
   pick out what the notes should say.
3. **Run the script with a version newer than the last beta's:**

   ```bash
   python3 scripts/release.py --version 0.3.2
   ```

   Give it the version. Left to itself it takes the one main has, the last
   beta's, and testers with that beta would never be offered the release.
4. **Check the notes before accepting them.** They should say they cover
   the changes since **v0.2.0**: the Full Changelog link at the end of
   What's new must read `v0.2.0...v0.3.2`. Compare them with the two lists,
   and ask for these changes:

   - a **MAGPIEdx** section first, above What's new, that says what it is
     and links to https://jvc56.github.io/MAGPIE/ for the app and
     https://magpiedx.birdtest.org for the web version. The script's own
     Downloads section lists only the command line's files;
   - whatever is missing from the lists, above all what changed for the
     command line and the engine;
   - nothing about betas: most readers never saw one.

   The download page shows these notes up to the **Downloads** heading.
5. **Let it run until the tag is pushed.** It opens the version's pull
   request, merges it once CI passes, and pushes the tag. The release stays
   a draft that only you can see. When it prints "Waiting for the release
   workflows", **press Ctrl-C**: the builds carry on without it. It would
   otherwise publish as soon as the command line's files are there, which can
   be before you know whether the app's installers were built.
6. **Wait for Release GUI**, usually about half an hour:

   ```bash
   gh run list --branch v0.3.2 --workflow release-gui.yml
   gh run view <run id>
   ```

   Every job but `publish` has to pass. `publish` waits for the release, for
   up to about five and a half hours. If a job failed on a fluke, rerun it
   (`gh run rerun <run id> --failed`); for a missing cache entry, do as in
   step 3. If the code is at fault, go to
   [the next section](#if-the-release-cant-be-built-or-turns-out-broken).
7. **Run the script again to publish:**

   ```bash
   python3 scripts/release.py --version 0.3.2
   ```

   It picks up where it stopped, waits for the command line's workflows,
   and publishes the release. Release GUI then adds the installers, normally
   within minutes. If its `publish` job had stopped waiting, rerun it. If
   it failed while uploading, first delete the `magpiedx-…` files it did
   add to the release.

### If the release can't be built, or turns out broken

A tag never moves, so a problem in the code needs a new version. Take the
old one away first. The order matters: a workflow still running for a
deleted tag would publish a pre-release here, or add its old installers.

1. Stop the script (Ctrl-C) if it's running, and everything still running
   for the tag:

   ```bash
   gh run list --branch v0.3.2 --json databaseId,status \
     --jq '.[] | select(.status != "completed") | .databaseId' \
     | xargs -r -n 1 gh run cancel
   gh run list --branch v0.3.2   # repeat until every run is completed
   ```

2. Save the notes, and look that `notes.md` has them:

   ```bash
   gh release view v0.3.2 --json body --jq .body > notes.md
   ```

3. Delete the release and its tag:

   ```bash
   gh release delete v0.3.2 --yes --cleanup-tag
   git tag -d v0.3.2   # "not found" is fine
   ```

   If the script stopped before pushing the tag, an error about the missing
   tag is fine too. Then also close the version's pull request if it's still
   open: `gh pr close release/v0.3.2 --delete-branch`.
4. Check that https://github.com/jvc56/MAGPIE/releases shows v0.2.0 as
   **Latest** and nothing newer, and that the tag is gone:

   ```bash
   git ls-remote --tags origin v0.3.2   # must print nothing
   ```

   If it's still there, delete it with
   `git push origin :refs/tags/v0.3.2`: the script would count from it.
5. Fix main, change 0.3.2 to 0.3.3 in `notes.md`, add the fix if anyone
   could have downloaded 0.3.2, and start again:

   ```bash
   python3 scripts/release.py --version 0.3.3 --notes-file notes.md
   ```

   Then carry on from item 5 of the list above, with the same pause: Ctrl-C
   once the tag is pushed, wait for Release GUI, and run the script again
   (without `--notes-file`) to publish.

With v0.3.2's tag gone, the script counts from v0.2.0 again. Anyone who
installed 0.3.2 is offered 0.3.3.

### ⏸ Pause: check the launch

- [ ] GitHub shows v0.3.2 as **Latest**, with all five installers and their
  `.sha256` files, and the command line's seven files.
- [ ] Its notes cover everything since v0.2.0, with MAGPIEdx first.
- [ ] https://jvc56.github.io/MAGPIE/ (no `?beta`) offers the new release
  and shows its notes, and `?beta` says there is no beta right now.
- [ ] A beta install's MAGPIEdx ▸ Check for updates… offers v0.3.2, and
  updating to it works.
- [ ] A fresh install from the download page works on at least one
  computer.

If something here is broken, go back to
[taking the release away](#if-the-release-cant-be-built-or-turns-out-broken)
before announcing it.

## 7. Announce

- Link the download page and the web app from the README: its
  **Browser** badge and "In the browser" section point at
  magpie.birdtest.org, the first browser version, so change them to
  magpiedx.birdtest.org.
- Tell people: the download page for the app, the web address for the
  browser, and where to report problems.
- Raise birdtest's minimum version now, if a job needs the new one.
- Thank the testers, tell those on the command line to download the
  release, and say in the beta repository's README that the beta is over
  and where the release is. Delete the `beta/…` and `gui-plan` branches
  here.
- Later fixes: web fixes through Deploy web at any time; app fixes through
  `scripts/release.py`, which existing installs are then offered.

---

## Worth doing later

None of these block the launch:

- **Retiring the first browser version** at magpie.birdtest.org. Say so
  there first, and point people at magpiedx.birdtest.org. Then add
  `magpie.birdtest.org` to the same Pages project as a second custom
  domain, and change its DNS record (now Birdtest's CloudFront) to a CNAME
  to `magpiedx.pages.dev`. Its old share links, such as
  `https://magpie.birdtest.org/wasmentry/?xsp=…` and
  `https://magpie.birdtest.org/releases/wasm-preview-v0.1.3/wasmentry/?xsp=…`,
  then open in MAGPIEdx: the web app already has the redirects
  (`gui/public/_redirects`). Check one of each. What people saved in the
  first version stays in their browser and doesn't move over.
- **A script for betas**, doing step 3's builds, downloads and publishing
  in one go.
- **A preview deploy of the web app** (Cloudflare Pages deploys a branch
  other than `main` to its own address), to check a web build at a real
  address before it replaces the live one.
- **Code signing** for Windows and macOS, which removes the "Run anyway"
  and "Open Anyway" steps (needs paid certificates).
- **One name for the app** in every system's menus: the Windows installer
  says "MAGPIE Dioxus", and macOS and Linux say "MAGPIE".
