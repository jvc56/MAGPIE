# Launching MAGPIEdx

How to take MAGPIEdx from this branch to its first public release, with a
beta round first so testers can try the real installers before everyone
else gets them.

Steps marked **⏸ Pause** are where you stop and check things by hand
before going on. The examples use **0.3.0** for the first beta, which is
the version `main` has now, and **0.3.1** for the last one, the one that
becomes the release.

---

## What goes live, and where

| Piece | Where people get it | Published by | When |
| --- | --- | --- | --- |
| Web app | https://magpiedx.birdtest.org | **Deploy web** workflow, run by hand from main with a new `web-vX.Y.Z` tag | Whenever you run it, independent of releases |
| Desktop app (installers) | The GitHub release `vX.Y.Z` | **Release GUI** workflow, started by the version tag | About half an hour after the tag |
| Command line | The same GitHub release `vX.Y.Z` | **Release Windows/macOS/Linux** workflows, started by the same tag | Usually under an hour after the tag |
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

A beta is a GitHub **pre-release** in this repository, and the last beta
becomes the real release:

- **Pushing a version tag yourself**, without `scripts/release.py`, makes
  the release workflows build and test everything and publish it as a
  pre-release with placeholder notes.
- **It's out of the way, not hidden.** GitHub keeps showing v0.2.0 as
  **Latest**, MAGPIEdx's update check skips pre-releases, and the download
  page only offers one at its `?beta` address. But it's the first entry on
  the Releases page, and people watching the repository's releases can be
  notified of it.
- **Each beta has its own version number**, exactly three numbers (no
  `-beta.1`). The tag must match `MAGPIE_VERSION` in `src/impl/config.c`,
  and tags never move, so a fix after beta 0.3.0 ships as beta 0.3.1. A
  tester's bug report then says which build they have.
- **Finishing is promoting.** When a beta is good, that same pre-release
  becomes the real release: the files are exactly what testers tried, and
  nothing is built again. Testers on it already have the release, and
  testers on an older beta are offered it by the app's update check.
- **The real release gets notes of its own**, covering everything since
  v0.2.0, which replace the beta's. **Don't use `scripts/release.py` for
  this release:** it counts from the newest version tag, betas included, so
  its notes would leave out everything that was in a beta. Once the beta is
  promoted it's the newest real release, and the script counts from it
  correctly again.

---

## 0. Before you start (once)

- [ ] **`gui-plan` has everything**: #1162 (merged on 27 December), the
  commits not pushed yet, and this version of this guide.
- [ ] **CI is green on the launch PR** (#1090, `gui-plan` into main),
  including **Test GUI** and **Deploy web**'s pull-request run (it builds
  and tests the web app without deploying it). On 26 December it failed on
  C and Rust formatting, clang-tidy, cppcheck, and `belief_features.c` not
  compiling under GCC's sanitizer build. main's own CI was failing too, on
  formatting, clang-tidy and cppcheck. Betas are tagged on main, so clear
  both.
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
- [ ] **The README sends people to the latest release**, not to the list of
  all releases, where the beta comes first. Change the six "Releases" links
  under Installing MAGPIE from
  `https://github.com/jvc56/MAGPIE/releases` to
  `https://github.com/jvc56/MAGPIE/releases/latest`, which skips
  pre-releases.
- [ ] **The web app's hosting exists.** It's on your AWS account, beside
  magpie.birdtest.org and apart from birdtest itself: an S3 bucket behind
  CloudFront, the certificate, and magpiedx.birdtest.org's DNS records, all in
  birdtest's `infra/magpiedx`.
  1. Merge birdtest's `magpiedx-hosting` branch.
  2. Make the GitHub environment that may deploy, limited to main. Do this
     first: AWS trusts whatever runs in it.

     ```bash
     echo '{"deployment_branch_policy": {"protected_branches": false, "custom_branch_policies": true}}' \
       | gh api -X PUT repos/jvc56/MAGPIE/environments/web --input -
     gh api -X POST repos/jvc56/MAGPIE/environments/web/deployment-branch-policies \
       -f name=main -f type=branch
     ```

  3. Create the hosting, following
     [its README](https://github.com/jvc56/birdtest/blob/main/infra/magpiedx/README.md),
     which ends by setting this repository's three variables: `WEB_BUCKET`,
     `WEB_DEPLOY_ROLE` and `WEB_KEY_VALUE_STORE`.

  Then https://magpiedx.birdtest.org answers "MAGPIEdx is not published yet."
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

The web app goes live at https://magpiedx.birdtest.org as soon as it's
deployed. Anyone with the address can use it from then on, but nothing points
people there until [step 7](#7-announce). It comes before the beta because
the desktop app's share links open there.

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
   browser tests, uploads the site, makes it live, checks that
   magpiedx.birdtest.org serves it, and tags the commit.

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
again with the next version (`web-v0.1.1`).

### Rolling the web app back

Every deploy stays in the bucket, in a folder of its own, so an earlier one
can be live again in a minute or so. With birdtest's AWS login:

```bash
bucket=$(gh variable get WEB_BUCKET)
store=$(gh variable get WEB_KEY_VALUE_STORE)
aws s3 ls "s3://$bucket/"                # the deploys
aws cloudfront-keyvaluestore get-key --kvs-arn "$store" --key release   # the live one
etag=$(aws cloudfront-keyvaluestore describe-key-value-store \
  --kvs-arn "$store" --query ETag --output text)
aws cloudfront-keyvaluestore put-key --kvs-arn "$store" --if-match "$etag" \
  --key release --value <folder>         # such as web-v0.1.0-52041928255-1
```

## 3. Tag the first beta

main is already at 0.3.0, so the first beta needs no version bump. Start
once main's `ci` has passed. Run everything from your MAGPIE checkout.

1. **Tag main and push the tag:**

   ```bash
   git fetch origin main
   git show origin/main:src/impl/config.c | grep 'define MAGPIE_VERSION'   # must say 0.3.0
   git tag -a v0.3.0 -m "MAGPIE 0.3.0 (beta)" origin/main
   git push origin v0.3.0
   ```

2. **Give the pre-release its notes as soon as it appears.** The first
   command-line workflow to finish creates it, with placeholder notes. Put
   the testers' in `beta-notes.md`: start with a line saying it's a test
   version and that everyone else wants
   https://github.com/jvc56/MAGPIE/releases/latest, then what to try, and
   where to report problems.

   ```bash
   gh release edit v0.3.0 --title "v0.3.0 (beta)" --notes-file beta-notes.md
   ```

3. **Wait for all four workflows to pass**, usually under an hour:

   ```bash
   gh run list --branch v0.3.0
   gh release view v0.3.0 --json assets --jq '.assets[].name'
   ```

   The second command must list **17 files** at the end: the app's five
   installers, each with its `.sha256`, and the command line's seven.

If a workflow fails, open its run:

- If it looks like a fluke (a download timing out, say), rerun it:
  `gh run rerun <run id> --failed`.
- For "Failed to restore cache entry", run
  `gh workflow run run-tests.yml --ref main`, wait for its `windows-data`
  job, and then rerun.
- If it failed while uploading, delete the files it did add
  (`gh release delete-asset v0.3.0 <file>`), and then rerun.
- If the code is at fault, it needs a fix on main and the next version:
  [take this beta away](#taking-a-beta-away), and go to
  [step 5](#5-fix-and-tag-the-next-beta).

### Taking a beta away

For a beta that didn't build, or that nobody should install. Stop its
workflows first: one still running would publish the pre-release again.

```bash
gh run list --branch v0.3.0 --json databaseId,status \
  --jq '.[] | select(.status != "completed") | .databaseId' \
  | xargs -r -n 1 gh run cancel
gh run list --branch v0.3.0      # repeat until every run is completed
gh release delete v0.3.0 --yes   # "not found" is fine if none was published
```

Leave its tag, and don't use its version again. Promote a newer beta than
this one in the end: `scripts/release.py` counts later notes from the newest
tag, even one with no release.

### ⏸ Pause: check the installers and the download page

**The releases:**

- [ ] https://github.com/jvc56/MAGPIE/releases shows v0.3.0 as
  **Pre-release**, and v0.2.0 is still **Latest**.
- [ ] https://github.com/jvc56/MAGPIE/releases/latest opens v0.2.0.

**The download page:**

- [ ] https://jvc56.github.io/MAGPIE/ still says no version of MAGPIEdx has
  been released, and offers the command line's v0.2.0.
- [ ] https://jvc56.github.io/MAGPIE/?beta shows **Beta: version 0.3.0**,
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
  starts, and Follow on the board shows the game being played.
- [ ] MAGPIEdx ▸ Check for updates… says it's the latest version (it skips
  pre-releases).
- [ ] Uninstalling works: Windows' Installed apps, deleting MAGPIE from
  Applications, or `sudo apt remove magpiedx`.
- [ ] **The command line** runs on each system you can try, and offers to
  download its data on first run.

When you're happy, **send the testers
https://jvc56.github.io/MAGPIE/?beta**. Tell them:

- report problems in this repository's issues, with the version from
  About MAGPIE (in the Help menu, or the MAGPIEdx menu on a Mac);
- MAGPIEdx won't tell them about a new beta, so you will. It will offer
  them the real release if it's newer than their beta. The command line has
  no such check;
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
version that isn't the latest release yet. Raise it after step 6.

## 5. Fix and tag the next beta

1. **Bump the version on main.** In the pull request with the last fix, or
   one of its own, change `#define MAGPIE_VERSION "0.3.0"` in
   `src/impl/config.c` to `"0.3.1"`, and merge it once CI passes.
2. **Repeat [step 3](#3-tag-the-first-beta)** with 0.3.1, and its pause for
   what the fixes touched.
3. **Tell the testers.** The `?beta` page moves to the new beta by itself,
   so the link stays the same.

Repeat until a beta is good. That beta is the release, so anything else you
want in the release needs another beta.

## 6. The real release

This turns the last beta, v0.3.1 here, into the release. Whatever has landed
on main since then isn't in it.

1. **List everything since v0.2.0**, to check the notes against:

   ```bash
   git fetch origin --tags
   gh api repos/jvc56/MAGPIE/releases/generate-notes --jq .body \
     -f tag_name=v0.3.1 -f previous_tag_name=v0.2.0
   git log --first-parent --no-merges --format='%h %s' v0.2.0..origin/gui-plan \
     | grep -v '(#'
   ```

   The first command lists the pull requests, from every beta. It publishes
   nothing. The second lists what was committed to `gui-plan` without a pull
   request, which the first only knows as #1090. Some of it matters to
   people who only use the command line, so pick out what the notes should
   say.
2. **Draft the notes from v0.2.0**, with the drafting part of
   `scripts/release.py`. The two versions are the release's and the last
   real release's. This only writes `release-notes.md`:

   ```bash
   PYTHONPATH=scripts python3 -c "import release; notes = release.draft_notes('0.3.1', '0.2.0', 'v0.3.1', True); open('release-notes.md', 'w').write(notes)"
   ```

   It shows a draft and asks what to change. Claude only sees the draft, not
   your two lists, so spell out what to add, on one line at a time, or press
   `e` to edit the notes yourself. They need:

   - a **MAGPIEdx** section first, above What's new, that says what it is
     and links to https://jvc56.github.io/MAGPIE/ for the app and
     https://magpiedx.birdtest.org for the web version. The Downloads
     section lists only the command line's files;
   - whatever the two lists have that the draft leaves out, above all what
     changed for the command line and the engine;
   - nothing about betas: most readers never saw one.

   The Full Changelog link at the end of What's new must read
   `v0.2.0...v0.3.1`. The download page shows these notes up to the
   **Downloads** heading.
3. **Promote the beta:**

   ```bash
   gh release edit v0.3.1 --prerelease=false --latest \
     --title v0.3.1 --notes-file release-notes.md
   ```

   It's public as soon as this returns.

### If the release turns out broken

Turn it back into a pre-release. The download page and the app's update
check then stop offering it, and v0.2.0 is Latest again:

```bash
gh release edit v0.3.1 --prerelease --title "v0.3.1 (withdrawn)"
gh release edit v0.2.0 --latest
```

Testers with the `?beta` link are still offered it, as a beta. If nobody
should install it at all, [take it away](#taking-a-beta-away) instead.

Then fix main, make the next beta (step 5), and promote that. Draft its
notes from v0.2.0 again, or change the version in `release-notes.md` and add
the fix. Anyone who installed 0.3.1 is offered 0.3.2.

### ⏸ Pause: check the launch

- [ ] GitHub shows v0.3.1 as **Latest**, with all five installers and their
  `.sha256` files, and the command line's seven files.
- [ ] Its notes cover everything since v0.2.0, with MAGPIEdx first.
- [ ] https://jvc56.github.io/MAGPIE/ (no `?beta`) offers the new release
  and shows its notes, and `?beta` says there is no beta right now.
- [ ] An older beta's MAGPIEdx ▸ Check for updates… offers v0.3.1 and
  updating to it works, and v0.3.1's own says it's the latest version.
- [ ] A fresh install from the download page works on at least one
  computer.

If something here is broken, go back to
[withdrawing it](#if-the-release-turns-out-broken) before announcing it.

## 7. Announce

- Link the download page and the web app from the README: its
  **Browser** badge and "In the browser" section point at
  magpie.birdtest.org, the first browser version, so change them to
  magpiedx.birdtest.org.
- Tell people: the download page for the app, the web address for the
  browser, and where to report problems.
- Raise birdtest's minimum version now, if a job needs the new one.
- Thank the testers, and tell those on an older beta's command line to
  download the release. Older betas can stay on the Releases page, below
  it. Delete the `gui-plan` branch.
- Later fixes: web fixes through Deploy web at any time; app fixes through
  `scripts/release.py`, which existing installs are then offered.

---

## Worth doing later

None of these block the launch:

- **Retiring the first browser version** at magpie.birdtest.org. Say so
  there first, and point people at magpiedx.birdtest.org. Then move the
  address from birdtest's `infra/magpie` to `infra/magpiedx`, whose
  certificate needs it too. Its old share links, such as
  `https://magpie.birdtest.org/wasmentry/?xsp=…` and
  `https://magpie.birdtest.org/releases/wasm-preview-v0.1.3/wasmentry/?xsp=…`,
  then open in MAGPIEdx: the hosting already sends them there
  (`infra/magpiedx/route.js`). Check one of each. What people saved in the
  first version stays in their browser and doesn't move over.
- **Teaching `scripts/release.py` about betas**: a `--prerelease` option for
  making one, and notes that always count from the last real release. Until
  then, after any later round of betas, promote the last one as in step 6
  rather than running the script.
- **A preview of the web app at a real address**, to check a web build before
  it replaces the live one. The hosting has one address and one live deploy
  now.
- **Code signing** for Windows and macOS, which removes the "Run anyway"
  and "Open Anyway" steps (needs paid certificates).
- **One name for the app** in every system's menus: the Windows installer
  says "MAGPIE Dioxus", and macOS and Linux say "MAGPIE".
