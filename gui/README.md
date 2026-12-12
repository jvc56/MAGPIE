# MAGPIE Dioxus

The desktop and web app (MAGPIE_GUI_PLAN.md). The engine-side crates it uses
are in `api/`.

## Desktop

The app starts a copy of itself as the engine process. On Linux, the
toolchain image has WebKitGTK and `dx`:

```bash
./gui/docker/run.sh sh -c 'cd gui && dx build --platform desktop'
./gui/docker/ui-check.sh          # scripted run under Xvfb, with screenshots
```

The app finds data in `MAGPIE_DATA`, the user data directory, or the
repository's `data/`.

To build natively and launch, `python3 gui/launch.py` does what is needed:
it downloads `data/`, installs the pinned Rust and `dx`, and runs
`dx build --release` when a source changed since its last build, then
starts the app. `--help` lists its options.

The panels can be dragged by the grip in their corner (⠿) to another place
and resized by the dividers between them; Settings ▸ Appearance ▸ Reset
layout puts them back. The History, Engine and Analysis tabs each have a
text size of their own (Settings ▸ Appearance, or Ctrl+=, Ctrl+− and Ctrl+0
for the tab shown). Settings ▸ Appearance ▸ Column spacing sets the space
between the columns of the Moves, Sim, Infer and PEG tables, and Unseen
tiles the size of the unseen tiles' letters. The rack and its buttons grow
to fill their panel, and the score boxes fill theirs once it is resized,
their names and scores growing and shrinking with it. Help ▸ Keyboard shortcuts lists the
shortcuts, Quackle's where it has one, and Help ▸ About gives the version,
with links to MAGPIE on GitHub and to this README.

The History and engine panel has three tabs: History, the game's moves;
Engine, the analyses of the turn shown; and Analysis, the whole game's.
Analyze game (in the Analysis tab) analyzes each
turn that has a recorded rack and no analysis kept, a sim (or the PEG or
endgame solve, as the bag calls for) of Settings ▸ Analyze game's seconds a
turn, each at its own position: the turn shown stays, and the turns can be
visited meanwhile. Beside each move in the history a hollow dot marks it
waiting, a spinner while it is analyzed, then its grade (a turn's grade
shows once an analysis of it has run since the app started: Analyze game
or the turn's own), against the best
move found: !! brilliant (the best by 3% win or more, and not among static
equity's top 3), ★ best, ✓ strong (under 0.5% win lost), ?! inaccuracy
(0.5 to 3%), ? mistake (3 to 7%) and ?? blunder (7% or more), the
command line's `analyze` thresholds. When both moves are past 99% or under
1% to win, equity lost grades instead (3, 8 and 15 points), and in an
endgame spread lost does (1, 5 and 15 points; changing the result is a
blunder). Pointing at a grade says what was lost and the best move. The
Analysis tab counts each player's grades, with the win % and equity they
lost and their accuracy (the mean win % kept a turn); charts the first
player's win chance over the game; and lists every graded turn, filtered
by player and grade, each going to its turn. Copy report, Save CSV and
Write grades to notes (as `[Mistake: …]` at the start of each turn's note)
keep it.

The Engine tab has a tab for each analysis (Moves, Sim, Infer, Threats,
and Endgame or PEG), each with its own results and its most used settings;
More opens the Settings window (the Settings button in the top row), which
has every setting, a section at a time. A tab runs its analysis when it is
opened and the position allows it, once a turn: results kept for the turn
show instead, and Rerun (in Sim) or Run again runs it again. An analysis
keeps running when another tab is shown. Moves lists the best plays, as
many as Plays says, ranked in the # column, with the Move box and Add Move
at its foot: Add Move, or Enter in the Move box or after putting a play on
the board, puts the move in the list (at its rank, if the list didn't have
it) and selects it; only Ctrl+Enter commits it. A phony can be added
too: a note names the phonies it forms, and the list marks it with `*`
after the move, but it is otherwise a move like any other. Enter on a play in either
list commits it. A candidate's score shows on the first square of its word.
Moves' and Sim's settings are small fields under the results
(Plies, Plays, and the time limit in seconds, 0 for none), each kept on
Enter or when left, with Escape putting it back; RLAMC is a switch, green
when on. Clear list empties the move list until Generate (Ctrl+G) lists it
again. In Moves, Sim, Endgame and PEG, a click picks a play, Ctrl+click
picks more, and Shift+click or a drag picks a run. A bar above the status
then offers what can be done with them, as a right-click does: with one
play picked, Commit; in Moves, Endgame and PEG, Sim (a new sim of just
those plays) and Clear, and in Moves Remove (or Delete); only the move
list removes plays, and only it marks a play with a challenge bonus. With
the bag empty, Endgame takes Sim's place and solves the endgame over just
the plays picked; with 1 to 4 tiles in the bag, PEG beside Sim solves the
pre-endgame over just them.
The Sim tab's plays are the move list's, simmed: its bar sims the picked
plays on to the iterations a play its field says (1000), taking them in
turn. A sim's table shows each play's iterations (Settings ▸ Simulation
can hide them), and two columns for each of its first plies (Show plies,
under the statistics: 2 at first, 0 for none): the mean score and bingo
chance of whoever moves then. The columns' headings are short (Sc, Lv, Eq,
W%, It, P1S, P1B, ...); pointing at one gives its full name, as Ply 1
average score. A small dot before a play marks the move played. In the move
list, the faint +5 beside a play, as it is pointed at, marks it to be committed with the
challenge bonus, and becomes a stepper: − and + (or the − and + keys) set
how many bonuses, and its score and equity count them. Clicking a move in
the History tab goes to the position it was played from, with its rack and
every analysis kept for it (each tab's, kept by position and rack, so a
rack typed at the turn to play is kept too). In the history, ↓ or → goes
to the next move and ↑ or ← to the one before; in the box the rack is
typed in, ← and → do the same. The box takes at most 7 tiles (a bracketed
tile counts as one), and a blank on the rack is an empty tile. The same chip beside a play's
word sets its challenge bonus there. The challenge rule is the default for
the lexicon unless one is picked (New game, or Settings ▸ History): double
challenge for NWL and TWL, the challenge bonus for the rest; void is the
other choice. A bonus of 0 turns the chip
off. Under double challenge there is no bonus: the chip beside a play
(✗ turn) marks the turn after it as lost to challenging it, a pass with
Macondo's `#note #unsuccessful-challenge` in the GCG, shown in the history
as "lost turn", and Move ▸ Challenge last move records one when the play
stands. Stop analysis (while Analyze game runs) and Swap names are under
the history, below the Note box, which keeps a note on the
move at the cursor (or the last move) in the game's GCG, saved as it is
typed. With no moves, as for a position opened from a CGP, the History tab
says so instead. Settings ▸ Appearance ▸ Hide upcoming moves hides the moves
after the position shown. A move with a note has a bubble beside it that shows the note when
pointed at, and the two players can't share a name; the
dice beside the rack (Ctrl+R) draws a random rack from the tiles not on the
board. The Import box in the top row, right of Help, loads a game as the
command line's `load` does, from a cross-tables or Woogles game's id or
link, a GCG's link, or a GCG or CGP file's path (desktop only); a CGP pasted there opens that position. A file or paste of several CGPs, one a line (in the Import box as a file's path, or in Game ▸ Open GCG…), lists them to choose one. Errors show as cards in the lower right corner until closed;
warnings and notes go by themselves. The Settings window's RLAMC section has
every RLAMC setting, a column per level of search, and the Sim tab turns it
on. [SETTINGS.md](SETTINGS.md) lists every MAGPIE setting and where the GUI
has it.

The Endgame tab lists as many lines as Lines shown asks for, while the
solver runs as well as once it is done. Before each play a turning ring
marks a line the search may still change (still while the solve is
paused), a check a solved one, and a hollow ring one the solve stopped
before solving; a dot between it and the play marks the move played. Each
line gives its first move's score, the spread at the end of the line and
the value (the spread the player to move gains), both for the player to
move; the depth of the search that valued it, which grows as the search
goes deeper; then the line's moves a column each, and the rack points of
whoever goes out. Choosing a play opens its line under it, a row a move
with its score, the spread after it and the value through it, and a row
for the tiles left on the rack of whoever didn't go out, with the points
they give and the line's final spread and value; several can be open at
once, choosing the play again closes it, and choosing a move shows the
board through it, its tiles in its players' colors and each move's score
on the first square of its word. A value the running search may still change is muted; once the
best line is found, the solver solves the others one by one, and the
status line counts them. Its time leaves out the time paused. The PEG tab
groups its plays by how deep each is solved, with a heading for each
depth; its columns sort when their names are chosen, and each play shows
its wins, ties and losses (and its mean spread, once the solve has one).
The status line gives the stage, the depth and the plays solved. Choosing
a PEG play opens its draws under it, and choosing it again closes them.
Each draw has the tiles drawn (/ between draws, letters together drawn in
any order), the final spread, how many of the possible draws go that way
of how many (and the share), and its line, a move a column, lined up
across the draws; the best 8 show first, and Show all shows the rest.
Results kept from an earlier solve have no draws until it runs again, and
a play cut short has none.

A sim keeps its plays' heat maps (Settings ▸ Simulation ▸ Keep heat maps,
about 2% of its speed). The Heat map switch, under the Sim tab's plays
with its other settings, tints the board where the selected play's
rollouts put tiles: Ply says which turn after the play (1, the reply), and
Bingos counts only bingos. The scale gives the hottest square's share of
the rollouts. The Infer tab's Letters kept table has a Diff column, the chance kept less a
random draw's, and its headings sort it by their column; choosing the
column sorted by turns its order around. The Threats tab lists the
opponent's highest-scoring plays from the tiles the player to move can't
see, as many as Threats shown says (30 at first, under the tab or in
Settings ▸ Move generation), each shown on the board in the opponent's
color. Once the game is over (a player went out with the bag
empty), the Engine tabs say so, and who went out, instead of analyzing
the last position. Settings ▸
Session ▸ Threads sets how many threads the engine uses. The rack's tiles can be dragged into another order,
or moved with Alt+← and Alt+→. Ctrl+J shuffles them and Ctrl+K sorts them,
and the order lasts from turn to turn, with new tiles at the end. Settings ▸
Appearance sets how tiles look (raised or flat), their color, letters'
color, border (none at first) and letter size, the rack's size, and how a
blank on the board shows (its letter's case and color, and a box or
circle around it). Colors of your own: the accent, blue at first, of every
outline, tab, button and link; and each player's color, blue and green at
first, which fills their tiles in an endgame line or a threat (as a light
tint), marks who played each tile, and tints the score box of the player
to move. Each has Default, and Default colors puts them all back. The
unseen tiles list the letters in order, then the blanks, in a font of
your choice. The note under
the history grows upward: drag the grip along its top edge.

On desktop, Game ▸ Follow Woogles game… follows a woogles.io game, from its
link or from the lobby's list, turn by turn. The Live chip in the top row
shows it, offers the new turns when you have gone back, and × stops it.
Game ▸ Annotation mode… (Settings ▸ Annotation) has a switch that turns
it on, for streams. While it is on, each change to the game on the board
is saved as game.gcg in the output folder, with the scores, unseen tiles
and their count, the last play with its definition, the blanks, the
players' statistics and, if asked, a picture of the board. It can also
analyse each new position into the analysis file. The Lexicons window's Import opening
book… copies a book file (`.obk`, or the releases' `.obk.gz`) into the
user data folder, for a lexicon MAGPIE has, and Remove book takes a book
away again.

## Web

The engine runs in a Web Worker (`api/web-worker/engine-worker.js`) as
Emscripten-compiled C. `dx` serves `gui/public/` at the site root, so the
engine and its data go there:

```bash
# The engine: gui/public/engine/
docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp \
  -e EM_CACHE=/src/.gui-docker-cache/emcache -v $PWD:/src -w /src \
  emscripten/emsdk:6.0.12 make -f Makefile-wasm -j magpie_gui_worker
# The lexica: gui/public/data/, every one data-manifest.json pins (about
# 180 MB), from data/ where it matches and otherwise downloaded
python3 gui/scripts/package_web_data.py
# The app
./gui/docker/run.sh sh -c 'cd gui && dx build --platform web'
```

The engine's threads need a cross-origin isolated page. Serve the build
(`gui/target-docker/dx/magpie-dioxus/debug/web/public/`) with
`Cross-Origin-Opener-Policy: same-origin` and
`Cross-Origin-Embedder-Policy: require-corp`, as `public/_headers` asks of
hosts that read it, or with `dx serve --platform web --cross-origin-policy`.
On a host that sends neither, `public/isolation.js` adds them with a service
worker, at the cost of one reload.

`--features mock` swaps the engine for a canned one, on either platform.

## Tests

```bash
./gui/docker/run.sh sh -c 'cd gui && cargo test --features desktop'   # unit tests
cd api && cargo test --release --workspace        # API and the contract suite
```

Each contract test starts its own engine process, so where memory is short,
limit how many run at once: `cargo test ... -- --test-threads 1`.

The same suite runs against the web engine in a browser, through
wasm-bindgen-test-runner (the version `api/Cargo.lock` pins for
`wasm-bindgen`) and a WebDriver. It needs the engine worker and the packaged
data in `public/`, as for the web build, and `testdata/`:

```bash
cd api && CARGO_TARGET_WASM32_UNKNOWN_UNKNOWN_RUNNER=$PWD/contract-tests/web-runner.sh \
  CHROMEDRIVER=$(command -v chromedriver) \
  cargo test --target wasm32-unknown-unknown -p contract-tests --test web
```

`GECKODRIVER` in place of `CHROMEDRIVER` runs it in Firefox.

The engine's speed through the app (D23) is checked against the command
line's by timing the same seeded sim both ways. The `sim_bench` example's
doc comment gives the command line's commands:

```bash
cd api && cargo run --release -p contract-tests --example sim_bench -- 4 5   # threads, rounds
```

`build.rs` makes the app's release link on Linux optimize the engine with
gcc's LTO, as the command line's link does. Without it, the engine was about
3% slower, and with it the two measured within 1%. The engine process the
example starts has no LTO unless it is built with
`RUSTFLAGS="-C link-arg=-fuse-ld=bfd -C link-arg=-flto=2"`.

`e2e/` runs Playwright and axe-core on a web build: every view checked
against WCAG 2.1 AA, and keyboard-only flows, in Chromium and WebKit at
desktop size and in Galaxy S21 and iPhone profiles. Build the app as above,
then:

```bash
cd gui/e2e && npm ci && npx playwright install chromium webkit
npx playwright test                       # serves the debug build itself
MAGPIE_GUI_WEB_DIR=$PWD/../target-docker/dx/magpie-dioxus/release/web/public npx playwright test
MAGPIE_GUI_BROWSERS=chromium npx playwright test   # one browser
```

`MAGPIE_GUI_CHROMIUM` runs a Chromium already installed instead of
Playwright's own. `.github/workflows/test-gui.yml` runs all of it in CI.

## Packages

`.github/workflows/release-gui.yml` builds them on the command line's
release tags, and `.github/workflows/deploy-web.yml` deploys the site by
hand. Locally:

```bash
# The data every package ships: CSW24, NWL23 and the share links' files
python3 gui/scripts/package_desktop.py stage-data /tmp/stage
# Linux: a .deb from a release build, in the toolchain image (Ubuntu 22.04)
./gui/docker/run.sh sh -c 'cd gui && dx build --platform linux --release'
./gui/docker/run.sh python3 gui/scripts/package_desktop.py deb --version 0.1.5 \
  --arch x86_64 --binary gui/target-docker/dx/magpie-dioxus/release/linux/app/magpie-dioxus \
  --data /tmp/stage --out gui/target-docker/packages
# Windows: cross-built with llvm-mingw's bin/ on PATH; prints the app folder
# (exe, assets, WebView2Loader.dll) that windows/magpie-dioxus.iss packages
gui/scripts/build_windows.sh x86_64
```

On macOS, `package_desktop.py macos` joins an arm64 and an x86_64 build into
a universal, ad-hoc signed `MAGPIE.app` in a `.dmg`, as the workflow does.
Run in the toolchain image, `/tmp/stage` is the container's, so stage the
data there in the same command, or under the repository.
