# Launching MAGPIEdx

How to take MAGPIEdx from this branch to its first public release, with a
beta round first so testers can try the real installers before everyone
else gets them.

Steps marked **⏸ Pause** are where you stop and check things by hand
before going on. The examples use **0.3.0** as the first beta's version;
use whatever comes next when you start.

---

## What goes live, and where

| Piece | Where people get it | Published by | When |
| --- | --- | --- | --- |
| Web app | https://magpiedx.birdtest.org | **Deploy web** workflow, run by hand from main with a new `web-vX.Y.Z` tag | Whenever you run it, independent of releases |
| Desktop app (installers) | The GitHub release `vX.Y.Z` | **Release GUI** workflow, started by pushing the tag | Hours after the tag is pushed |
| Download page | https://jvc56.github.io/MAGPIE/ (beta testers: https://jvc56.github.io/MAGPIE/?beta) | **Download page** workflow, on any push to main that changes the page | Reads the releases live: never needs redeploying for a release |
| Command line | The same GitHub release `vX.Y.Z` | **Release Windows/macOS/Linux** workflows, on the same tag | With the desktop app |

The download page is [gui/download/index.html](download/index.html). It
finds the newest release with MAGPIEdx's installers when it loads, picks
the right one for the visitor's computer, and has install steps for each
system. Below that it offers the MAGPIE command line from the newest
release that has it. With `?beta` in its address it offers the newest
pre-release instead. To see it before a release has installers, run
`python3 gui/download/preview.py --open`: it shows the page with sample
releases, and a bar for picking the visitor's system and the release
situation.

The first browser version of MAGPIE (`wasmentry/`) stays up at
https://magpie.birdtest.org, beside the new web app. The launch changes
nothing there; it is [retired later](#worth-doing-later).

## How the beta works

GitHub releases can be marked **pre-release**, and that is the beta:

- **Pushing a version tag yourself**, without `scripts/release.py`, makes
  the release workflows build everything and publish it as a pre-release
  with placeholder notes. The Release GUI workflow then adds the desktop
  installers to it, as it would to a real release.
- **Nobody is offered it by accident.** MAGPIEdx's update check skips
  pre-releases, GitHub keeps showing the previous release as **Latest**,
  and the download page only offers it at the `?beta` address. Nothing is
  hidden, though: anyone browsing the releases can see it.
- **Each beta uses up a version number.** A tag must match
  `MAGPIE_VERSION` in `src/impl/config.c`, versions are exactly three
  numbers (no `-beta.1`), and tags are never moved. So a fix after beta
  0.3.0 ships as beta 0.3.1, and so on.
- **Finishing.** When a beta is good, either promote that same pre-release
  to the real release, or release a new version through
  `scripts/release.py`. See [step 6](#6-the-real-release).

Testers who installed a beta are offered the real release by the app's
update check, as long as its version is newer than theirs.

---

## 0. Before you start (once)

- [ ] **CI is green on the launch PR** (#1090, `gui-plan` into main),
  including **Test GUI**, **Deploy web**'s pull-request run (it builds and
  tests the web app without deploying it) and **Release GUI**. They were
  failing when this guide was written.
- [ ] **Cloudflare is set up for the web app.** The Pages project exists
  (named by the repository variable `CLOUDFLARE_PAGES_PROJECT`, or
  `magpiedx`), and the
  repository has the secrets `CLOUDFLARE_API_TOKEN` and
  `CLOUDFLARE_ACCOUNT_ID` (Settings ▸ Secrets and variables ▸ Actions).
- [ ] **Whoever runs birdtest.org's DNS is ready** to add a record for
  magpiedx.birdtest.org in step 2. magpie.birdtest.org's record stays as
  it is.
- [ ] **GitHub Pages is on for the download page:** Settings ▸ Pages ▸
  Build and deployment ▸ Source: **GitHub Actions**.
- [ ] **Immutable releases are off** (Settings ▸ General ▸ Releases). The
  Release GUI workflow adds its installers to a release after it's
  published, which immutable releases forbid.
- [ ] **The data the app ships with is the release you want.**
  `data-release.txt` names a MAGPIE-DATA release, and
  `gui/data-manifest.json` must be that release's `manifest.json`. The
  desktop installers carry that data, and the web app uses MAGPIE-DATA's
  latest release.
- [ ] **Beta testers are lined up**, ideally covering Windows (x64, and
  ARM if anyone has one), macOS (Apple silicon and Intel) and Linux
  (Ubuntu or Debian), and they know where to report problems (GitHub
  issues, or wherever you prefer).

## 1. Merge the launch PR

Merge #1090 into main once CI passes. Two things follow by themselves:

- The **Download page** workflow publishes the page at
  https://jvc56.github.io/MAGPIE/. Until a release has installers, it says
  no version has been released yet. Its links to the web app work once
  step 2 is done.
- Nothing else goes live: the web app and the releases each wait for you.

## 2. Put the web app live

The web app deploys to its Cloudflare Pages project, where you check it at
the project's own address before giving it its own,
magpiedx.birdtest.org.

1. **Optionally, check the build before deploying.** Every **Deploy web**
   run on a pull request uploads the site it built as the `web-site`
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
- [ ] Reloading keeps the game and the settings.
- [ ] Help ▸ Using MAGPIEdx opens, and its links work.
- [ ] https://magpie.birdtest.org still opens the first browser version,
  and one of its share links still opens there.

A web fix doesn't wait for anything: merge it to main and run Deploy web
again with the next version (`web-v0.1.1`).

## 3. Tag the first beta

1. **Bump the version on main.** Open a PR that changes
   `#define MAGPIE_VERSION "0.2.0"` in `src/impl/config.c` to `"0.3.0"`,
   and merge it once CI passes.
2. **Tag that commit and push the tag:**

   ```bash
   git fetch origin main
   git show origin/main:src/impl/config.c | grep 'define MAGPIE_VERSION'   # must say 0.3.0
   git tag -a v0.3.0 -m "MAGPIE 0.3.0 (beta)" origin/main
   git push origin v0.3.0
   ```

3. **Wait for the builds.** The tag starts Release Windows, macOS and
   Linux (the command line), and Release GUI (the desktop app). Allow
   several hours. Follow them with
   `gh run list --branch v0.3.0` or in the Actions tab. The first command
   line workflow to finish creates the pre-release, and Release GUI adds
   the installers to it when its builds are done.
4. **Give the pre-release notes for testers.** It starts with placeholder
   notes. Replace them with what to try and where to report problems:

   ```bash
   gh release edit v0.3.0 --notes-file beta-notes.md
   ```

If a workflow fails, open its run, and rerun the failed jobs if the
failure looks like a fluke (a download timing out, say). A failure in the
code needs a fix on main and the next version: go to [step 5](#5-fix-and-tag-the-next-beta).

### ⏸ Pause: check the installers and the download page

**The download page:**

- [ ] https://jvc56.github.io/MAGPIE/ still says no version has been
  released (or offers the last real release, after the launch).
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
  downloads, a sim and an endgame run, Analyze game finishes, a game
  against MAGPIE plays, and Help ▸ Using MAGPIEdx opens.
- [ ] MAGPIEdx ▸ Check for updates… says it's the latest version (it
  ignores pre-releases).
- [ ] Uninstalling works: Windows' Installed apps, deleting MAGPIE from
  Applications, or `sudo apt remove magpiedx`.

When you're happy, **send the testers https://jvc56.github.io/MAGPIE/?beta**.

## 4. Run the beta

Collect reports, fix on main, and decide which fixes have to be in the
release. Small web fixes can go out at once (step 2's redeploy); the
installers wait for the next beta.

## 5. Fix and tag the next beta

Same as [step 3](#3-tag-the-first-beta), with the next version: bump
`MAGPIE_VERSION` to `0.3.1` in a PR, merge it, tag `v0.3.1` and push it.
The `?beta` page moves to the new beta by itself, so testers use the same
link. Repeat the pause after step 3
for what the fix touched, and repeat until a beta is good.

## 6. The real release

Pick one:

- **Promote the last beta** (quickest; the release is exactly what testers
  tried). Write the release notes, then:

  ```bash
  gh release edit v0.3.1 --prerelease=false --latest --notes-file release-notes.md
  ```

- **Release a new version with `scripts/release.py`**, when main has moved
  on since the last beta, or you want the script's own checks and its
  drafted notes. It asks for a version newer than every tag (0.3.2 here),
  and takes several hours. At its notes step, ask for a **MAGPIEdx**
  section that links to the download page: its standard notes list only
  the command line's files.

Either way, the release notes should point people at
https://jvc56.github.io/MAGPIE/ for the app and
https://magpiedx.birdtest.org for the web version.

### ⏸ Pause: check the launch

- [ ] https://jvc56.github.io/MAGPIE/ (no `?beta`) offers the new release,
  and `?beta` says there is no beta right now.
- [ ] GitHub shows the release as **Latest**, with all five installers and
  their `.sha256` files.
- [ ] A beta install's MAGPIEdx ▸ Check for updates… offers the new version
  (if you released a new version rather than promoting).

## 7. Announce

- Link the download page and the web app from the README: its
  **Browser** badge and "In the browser" section point at
  magpie.birdtest.org, the first browser version, so change them to
  magpiedx.birdtest.org.
- Tell people: the download page for the app, the web address for the
  browser, and where to report problems.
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
- **A `--prerelease` option for `scripts/release.py`**, so betas get the
  same checks, drafted notes and version bump as real releases, instead of
  steps 3 and 5 by hand.
- **A preview deploy of the web app** (Cloudflare Pages deploys a branch
  other than `main` to its own address), to check a web build at a real
  address before it replaces the live one.
- **Code signing** for Windows and macOS, which removes the "Run anyway"
  and "Open Anyway" steps (needs paid certificates).
- **One name for the app** in every system's menus: the Windows installer
  says "MAGPIE Dioxus", and macOS and Linux say "MAGPIE".
