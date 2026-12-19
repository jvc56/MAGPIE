# GUI plan: TODO.txt

Each item from [TODO.txt](TODO.txt), where the code stands today, and the
work to do. The items are grouped into phases, smallest and most settled
first. Open questions are listed at the end of each item that has them.

## Phase 1: defaults and small fixes

### 1.1 Sim: show 2 plies by default (TODO 15)

**Now.** Show plies (`Settings.show_plies`, off by default) adds two columns
per ply, mean score and bingo chance, for every ply the sim ran
(`choices.rs`, `ply_count = num_plies`). A 5-ply sim gets 10 columns.

**Plan.**
- Replace the on/off setting with a count of plies to show, `show_plies:
  u32`, default 2 and 0 for none. Show `min(show_plies, num_plies)` plies.
- Keep the "Show plies" control below the stats, as a small number field
  like Plies and Plays.
- A saved `true` or `false` becomes 2 or 0, in `Settings::upgraded`
  (version 3).

### 1.2 Challenge rule and bonus (TODO 13)

**Now.** `Settings.challenge_rule` (Single by default) applies to new
games, and `challenge_bonus` (5) is the +bonus beside Commit (`-cb`). The
bonus can't be turned off, and nothing handles a double challenge's lost
turn.

**Plan.**
- Allow a bonus of 0, which hides the +bonus button.
- Add Double to the challenge rule. It sets the bonus to 0, and the failed
  challenge becomes a "Lost turn" action. It is a pass in the game.
- Lexicon defaults: an NWL lexicon defaults to Double with no bonus, and
  CSW to Single with 5. A rule the user picked is kept.
- The engine gets no new event (decided). A lost turn is a pass to the
  engine. The GUI keeps a per-turn "lost turn" flag in its own record, and
  the history shows it as "Lost challenge" rather than "Pass".
- GCG: write a lost turn as Macondo does, a pass followed by
  `#note #unsuccessful-challenge`. On reading, a pass with that note sets
  the flag, which Macondo doesn't do. GCG has no pragma for the rule itself,
  so the rule is stored in the autosave only.
- A game followed from Woogles (5.3) brings its rule: `GameHistory`'s
  `challenge_rule` field, and `UNSUCCESSFUL_CHALLENGE_TURN_LOSS` events
  become flagged passes.

### 1.3 Save GCG rather than copy (TODO 10)

**Now.** Export GCG (Ctrl+S) opens a dialog with Copy and Save buttons
(`dialogs.rs`, `ExportGcgDialog`).

**Plan.**
- Desktop: Ctrl+S goes straight to the save dialog
  (`platform::save_text_file`), with a name taken from the players and the
  date. Remember the folder used last.
- Keep a "Copy GCG" item in the menu for pasting.
- Web: Save downloads the file. Copy stays available.

### 1.4 Default lexica: CSW24 and NWL23 (TODO 8)

**Done already.** Desktop packages ship CSW24 and NWL23
(`scripts/package_desktop.py`, `BUNDLED_LEXICA`), and the default lexicon is
CSW24. Nothing to do; remove it from TODO.txt.

## Phase 2: display options

### 2.1 Colour options (TODO 1)

**Now.** The only choice is the theme (Dark, Light, System). Colours are CSS
variables in `main.css`.

**Plan.**
- Add an Appearance section with colour pickers for the score box, the
  History + Analysis panel, the More button and the Commit button.
- Each picker sets a CSS variable on the root element. Saved values live in
  `Settings.colors` (a map from variable to colour), and a reset button
  sits beside each.
- Text on each colour is picked automatically for contrast.

### 2.2 Tile styles (TODO 17)

**Now.** Tiles get their depth from `--tile-relief` (a box shadow). How a
tile shows its owner is already a setting (`TileOwner`).

**Plan.**
- Add `Settings.tile_style` with these values:
  - Raised (today's look)
  - Flat (no relief)
  - Outlined (a 1px border, no fill shadow)
  - High contrast (dark tile, light letter)
- Each one is a class on `.board` and the rack, swapping the relief and
  colour variables. Show a preview row in settings.

### 2.3 Text size in History + Analysis (TODO 14)

**Now.** Font sizes are fixed pixel values (58 `font-size` rules in
`main.css`).

**Plan.**
- Change the panel's sizes to `em` under one `--panel-font-size` variable on
  the History + Analysis container.
- Add a size setting (small, medium, large, or a slider from 11 to 18px)
  and keyboard shortcuts (Ctrl+= and Ctrl+-) while the panel has focus.
- Table row heights and the history columns scale with it.

### 2.4 Inference: letters and racks side by side (TODO 2)

**Now.** `InferenceView` stacks the "Letters kept" table above "Likeliest
racks".

**Plan.**
- Use a two-column grid when the panel is wide enough, and stack them below
  a set width (a container query, as the board uses).
- Both tables scroll on their own, so neither pushes the other off screen.

### 2.5 Rearrange the rack by dragging (TODO 16)

**Now.** `assets/tile-drag.js` drags rack tiles onto the board and placed
tiles back to the rack. It has no rack-to-rack drop.

**Plan.**
- Add a rack-slot target: the caret appears between tiles, and dropping
  reorders the rack.
- Keep the order in the GUI's own rack view only. The engine's rack is a
  multiset, so this is a display order.
- Keep the order across moves: new tiles go at the end, and played tiles
  leave gaps that close up.
- Keyboard equivalent: the existing shuffle and sort shortcuts, plus moving
  a focused tile with Alt+Left and Alt+Right.

## Phase 3: endgame and PEG

### 3.1 Endgame: click to expand a line (TODO 3)

**Now.** Choosing an endgame row shows `EndgameLineView` below the table,
with one button per move, and each button shows the board through that
move. The table row shows only the first move.

**Plan.**
- Each endgame row gets a disclosure arrow. Expanding it shows the whole
  line inline under the row (move, score, running spread), so several lines
  can be compared.
- Clicking a move in an expanded line previews the board through it, as
  `line_preview` does now.
- The view below the table goes away, or stays only for the row that is
  selected.

### 3.2 Endgame: board colours by player (TODO 5)

**Now.** A line previewed through a step already colours its tiles by
player (`.square.tile.preview.line.owner-0/1`). Plain row selection
previews only the first move, with no owner colour.

**Plan.**
- Colour every preview of an endgame or PEG move by the player who makes
  it, not just a line previewed through a step.
- Number the tiles of each move in a line (a small step badge), so moves by
  the same player can be told apart.
- Check that the owner colours stay distinct from premium squares in both
  themes.

### 3.3 Endgame: live solves (TODO 4)

**Now.** `EndgameStatus` already carries the depth searched and, while the
solve runs, the best line so far. Only the final status has the top lines.
The GUI shows the snapshot's lines.

**Plan.**
- Show live progress: the depth reached, elapsed time, and the best line
  updating as depth grows. The best line's value is marked provisional
  until the solve finishes.
- Engine: have `write_endgame_lines` report the top k lines found so far
  at each completed depth, not just one. This needs the C solver to keep
  per-depth results for the root moves. Check its cost before adding it.
- Stop keeps the last completed depth's lines.

### 3.4 PEG: format the output (TODO 6)

**Now.** The PEG table ranks plays, and `PegOutcomesView` groups draw
orders into blocks with factored forms (`peg_outcomes.rs`).

**Target: `shpeg`, extended where the GUI can do more.** The CLI's final
table (`src/str/peg_string.c`, `peg_append_graded_table`) ranks every play
that reached a halving stage. It groups them into tiers by the endgame
depth they were solved to, deepest first, with a dashed rule between tiers
and the rank running on across them. Its columns are:
- depth, rank, move;
- wins, ties and losses over the draw scenarios, and win %;
- mean spread, when known;
- total time, and time per stage.

Each play can also list its outcomes, which draws win and which lose.

**Plan.**
- The same table: tiers by depth with a rule between them, and the
  columns rank, move, W, T, L, win %, spread and time. The tier header
  names the depth ("Solved 3 plies deep", "Quick pass").
- What the GUI adds:
  - **A W/T/L bar per row.** Green, grey and red segments, so a 21-of-28
    play reads at a glance.
  - **Expandable outcomes.** A row opens to its outcomes, grouped as
    `PegOutcomesView` already groups them (factored draw forms). Each
    group shows win/lose and margin, and clicking one previews that draw's
    line on the board.
  - **Sortable columns**, with the tiers kept when sorted by rank.
  - **A side-by-side compare** of two rows' outcomes, showing the draws
    where they differ.
- Copy as text gives `shpeg`'s plain layout, for pasting.

### 3.5 PEG: live solve (TODO 7)

**Now.** The engine reports PEG progress (`PegStatus`: stage, depth,
completed and ranked rows, up to 30), and `state.rs` reads `snapshot.peg`
while the solve runs.

**Plan.**
- Show the stage and depth as a progress line ("Stage 2 · depth 3 ·
  41/58 plays").
- Re-rank the rows as they come in, keeping the selected row selected.
- Mark plays not yet solved at the current depth.
- Pairs with 3.4: build both on the same table.

## Phase 4: heatmaps (TODO 19)

**Now.** The engine records heat maps during a sim when `useheatmap` is
on. It keeps two kinds, all tiles and bingos, per play and ply, and the CLI
shows them with `heatmap`. None of this is in the API or the GUI.

**Plan.**
1. Engine and API: add the heat map to the analysis snapshot for the
   selected play. The counts are `BOARD_DIM²` values per ply and type, sent
   only for the play asked for.
2. Measure the cost of `useheatmap` on sim speed before turning it on by
   default. If it is measurable, keep it on by default but let it be turned
   off.
3. Board: an overlay that tints each square by how often the replies cover
   it, with a ply selector (reply, next turn), an all/bingo toggle, and a
   legend. Turn the overlay on and off from the board's toolbar.

**Open.** Should the board show the heat map whenever a sim play is
selected, or only when asked for?

## Phase 5: modes

### 5.1 Game analysis: graded turns and an Analysis tab (TODO 12)

**Goal.** Clicking Analyze starts analyzing the game. While it runs, each
turn in the history shows a status: queued, a spinner while its turn is
analyzed, then a grade icon. The full results are in a new tab.

**Now.**
- Analyze game (the Settings sidebar's Analyze section) analyzes every
  turn that has no saved analysis.
- It moves the view to each turn as it goes (`review.rs`,
  `analyze_game`), and saves each turn's analysis.
- Review already ranks the played move and what it lost.
- The engine's `analyze` command grades a turn by win % lost:
  - under 0.5 is no mistake;
  - 0.5 to 3 is small;
  - 3 to 7 is medium;
  - 7 or more is large.
- An endgame turn counts as a large mistake when it changes the result
  (`analyze.c`, `compute_mistake_size`).

**Grades.** These are proposed: the thresholds are the engine's, with best,
strong and brilliant added.

| Grade | Icon | Rule (sim or PEG turns, by win % lost) |
|---|---|---|
| Brilliant | `!!` | The best play, at least 3% win ahead of the second, and not in the static top 3 |
| Best | ★ | The best play, or statistically tied with it |
| Strong | ✓ | Under 0.5% lost |
| Inaccuracy | `?!` | 0.5 to 3% |
| Mistake | `?` | 3 to 7% |
| Blunder | `??` | 7% or more |

- **When win % is decided.** If both the played and the best play are
  over 99% or under 1%, grade by equity lost instead: under 3 points is
  strong, 3 to 8 an inaccuracy, 8 to 15 a mistake, and 15 or more a
  blunder.
- **Endgame turns.** Grade by spread lost: 0 is best, 1 to 4 an
  inaccuracy, 5 to 14 a mistake, and 15 or more, or any change of result,
  a blunder.
- **Shared thresholds.** Keep them in one place, and match `analyze.c`'s
  constants so the CLI and the GUI agree.

**Running it.**
- The Analyze button sits in the Analysis tab and in the History toolbar.
  The Settings section keeps the time per sim.
- The view no longer moves. Each turn is analyzed at its own event, which
  the client's `analyze(at, …)` already takes, so you can keep browsing
  while it runs.
- History cells show a status for each turn:
  - **Queued:** a hollow dot.
  - **Running:** a spinner.
  - **Done:** the grade icon in its colour.
  - **Failed:** a warning mark.
- Hovering a grade shows "Mistake: lost 4.2% win. Best was 8D RETAINS
  (+31.5%)".
- Turns already analyzed are graded at once, from their saved analysis.
  Grades are kept with the analysis, so they come back after a restart.
- Stop keeps the grades done so far.

**The Analysis tab.**
- **Per player:** a count of each grade, total win % and equity lost, and
  an accuracy figure, the mean win % kept per turn.
- **Win % over the game:** a line chart. Clicking a point goes to that
  turn.
- **Turn list:** turn, player, the play made, its grade, the best play,
  and the loss. It can be filtered by player and by grade (for example,
  mistakes and worse). Clicking a row goes to that turn.
- **Export:** the report as text or CSV (as `analyze.c` writes it), or
  the grades written into the GCG as `#note` lines.

**Renaming.** The names below are proposed. Today the right-hand panel is
"History and analysis", and its per-turn tabs (Moves, Sim, Infer, Solve)
are what people mean by "analysis". A new tab called "Analysis" would
collide with that. So:

| Now | Proposed |
|---|---|
| Panel "History and analysis" | "History and engine" |
| The per-turn tabs (Moves, Sim, Infer, Solve) as a group | "Engine" (the tabs keep their names) |
| (new) | An "Analysis" tab beside "History", in the history half |
| Button "Analyze game" | "Analyze game", unchanged; its results go in the Analysis tab |
| Code: `AnalysisTab`, `PanelId::Analysis`, `review` | `EngineTab`, `PanelId::Engine`, `game_analysis` |

The saved layout keeps reading the old panel id through a serde alias.

**Open.** These grade names, icons and thresholds are a proposal; adjust
them before building.

### 5.2 Annotation mode: WatchGCG, matched exactly (TODO 11)

**Decided.** The outputs match WatchGCG's byte for byte, so existing OBS
scenes keep working. Player ratings and hometowns are left out for now.

**What WatchGCG writes** (`~/WatchGCG/watch_gcg.py`) each time the
watched GCG changes:

| Output (CLI flag) | Format |
|---|---|
| Score, std (`--score`) | `NNN - NNN`, each zero-padded to 3 digits |
| Score, au (`--p1score`, `--p2score`) | Two files, each score right-aligned in 3 spaces. By default they are `p1_<score name>` and `p2_<score name>` |
| Unseen tiles (`--unseen`) | Tiles grouped by letter in A–Z then `?` order, each group followed by a space, trailing space included |
| Count (`--count`) | `N tiles` (`tile` when 1), a newline, then `VV vowels \| CC consonants`, with each count right-aligned in 2 and singular forms when 1. Vowels are AEIOU only |
| Last play (`--lp`) | `     LAST PLAY: ` (5 leading spaces) then `{player} {pos} {word}{symbols} {score} {total} \| {definition}`. An exchange is `{player} exch {tiles} {score} {total}`, and a pass is `{player} pass {score} {total}`. In `{word}`, tiles played through are in parentheses. `_` in player names becomes a space |
| Blanks (`--blank1`, `--blank2`) | The word, with parentheses, containing the first or second blank played |
| Stats (`--stats1`, `--stats2`) | `Tiles: N`, a newline, then `Power: M`. Power tiles are S, J, Q, X, Z and `?` |
| Board image (`--saveboardimg`) | `img/board.jpg` with `img/<letter>` tile images pasted on, at the start x and y, spacing and scales given. Saved as JPEG named `<gcg name>_<WORD>.jpg` |
| Analysis (`--autosim`) | `analysis.txt` in the working folder. It holds the CLI's `shm` after `gs`, or `she` after `endgame` when 7 or fewer tiles are unseen, updated while the search runs. The engine is set with `set -lex <LEX> -ld english -printonf true -shwithmoves false -minp 200 -numplays 200 -eplies 25` |

Its quirks must be kept, to match:
- the unseen tiles are counted from a hard-coded English bag;
- each `#rack` line's tiles are taken out of the unseen tiles;
- a `--` line puts the previous play's tiles back.

The definitions file is a CSV of `WORD[symbols],"definition"`.

**Plan.**
- **Output formatting.** Port WatchGCG's parsing and formatting to a Rust
  module that reads the GCG text itself, not the GUI's game state, so its
  quirks carry over.
  - Golden tests compare its output with `watch_gcg.py`'s on the same
    GCGs. WatchGCG has test GCGs and `test_watch_gcg.py` to draw from.
- **Watching.** Desktop watches the file (the `notify` crate) and also
  loads each change into the GUI, so the board follows the game. The view
  stays at the latest turn unless the user has navigated away.
- **analysis.txt.** This needs the CLI's text. The GUI's engine API has no
  raw command today, so add a request that runs a command line and returns
  its output (in `engine_dispatch.c` and `wire.rs`).
  - It runs `gs` or `endgame` with WatchGCG's settings, then writes `shm`
    or `she` as it updates.
  - Its folder is the output folder, where WatchGCG used the working
    folder.
- **Board image.** It needs the user's `img/` folder (`board.jpg` and one
  image per tile) and the `image` crate to paste the tiles and write JPEG.
  Off unless an image folder is set.
- **Settings.** Annotation mode gets its own section:
  - the GCG to watch and the definitions CSV;
  - std or au;
  - which outputs to write, with a path for each (WatchGCG's names by
    default);
  - the board image's folder, start x and y, spacing and scales;
  - automatic analysis on or off.
- Desktop only.

### 5.3 Follow Woogles games live (TODO 18)

**Findings** (tested against woogles.io, 2026-12-11):
- **The plain API won't give a game in progress.** `GetGCG`,
  `GetGameHistory` and `GetGameDocument` all answer "please wait until the
  game is over to download GCG". `GetMetadata` works: players, ratings,
  lexicon and time control. All are POSTs of `{"gameId": …}` to
  `https://woogles.io/api/game_service.GameMetadataService/<Method>`.
- **The socket gives live games, anonymously.**
  - `POST https://woogles.io/api/user_service.AuthenticationService/GetSocketToken`
    with `{}` returns a token for an anonymous user (`anon-…`).
  - Connect to `wss://woogles.io/ws?token=<token>&path=/game/<id>`.
  - Each binary websocket message holds one or more frames. A frame is a
    2-byte big-endian length (covering the type and payload), a 1-byte
    `MessageType`, then a protobuf payload.
- **Message types**, from liwords `api/proto/ipc/ipc.proto` and
  `omgwords.proto`:
  - **On joining** (`GAME_HISTORY_REFRESHER`, 6): the whole
    `macondo.GameHistory`. That is the events, players, lexicon, variant,
    letter distribution, `challenge_rule` and `last_known_racks` (observers
    get both players' racks), plus the clocks.
  - **Each move** (`SERVER_GAMEPLAY_EVENT`, 4): a `macondo.GameEvent`, the
    new rack, the time left and the play state.
  - **A challenge's result** (`SERVER_CHALLENGE_RESULT_EVENT`, 9).
  - **Game over** (`GAME_ENDED_EVENT`, 5): includes the final history
    (field 9).
  - **Annotated games** (`OMGWORDS_GAMEDOCUMENT`, 45) come as a
    `GameDocument` instead.
- **A list of live games.** Joining `path=/` (the lobby) sends
  `ONGOING_GAMES` (14), a `GameInfoResponses` of the games being played.
  There were 73, each with its id, players, ratings and lexicon.
- **Desktop only.** The socket accepts any Origin, but the token endpoint
  has no CORS: a preflight `OPTIONS` gets 405. So a browser on another
  site can't get a token, and the web build can't follow games.

**Plan.**
- **Opening a game.** A "Follow Woogles game" dialog takes a game link or
  id, or picks from the lobby's live games (players, lexicon, ratings).
- **Connection.** Desktop opens the socket with `tungstenite` and decodes
  with `prost` from liwords' `.proto` files (`macondo.proto`,
  `omgwords.proto`, `ipc.proto`). The few messages used could be decoded
  by hand instead.
- **Applying moves.**
  - The refresher's `GameHistory` becomes a GCG, written the way Macondo's
    `gcgio` writes it, and is loaded.
  - Each later event adds its turn: as a GCG line through the same import
    path, or the whole game rebuilt from the updated history.
  - The view stays at the latest turn unless the user navigated away; then
    a "Live: N new turns" chip goes back.
  - A turn lost to a failed challenge becomes the flagged pass from 1.2,
    and the game's `challenge_rule` sets the rule.
- **Racks.** Observers get both racks. Show the rack of the player on
  turn, as review does, with a setting to show both.
- **Reconnecting.** On a dropped connection, get a new token and join
  again: the refresher brings everything back into sync.
- **Ending.** On `GAME_ENDED_EVENT`, load the final history and close the
  socket.
- **Load on Woogles.** Use one socket per followed game, and never poll
  the plain API.
- Shares the "game that grows while you watch it" path with 5.2.

The probe scripts are in the session scratchpad
(`/tmp/claude-1000/s/687755281257/scratchpad/wsprobe.py` and
`pbparse.py`), for reference while building this.

## Phase 6: opening book import (TODO 9)

**Now.** The Lexicons view downloads the CSW24 book from a MAGPIE-DATA
release (`lexicons.rs`, `OPENING_BOOKS`). There is no way to use a book
file from disk.

**Plan.**
- Add "Import opening book…" to the Lexicons view: choose an `.obk` file.
  Check its header for the lexicon, then copy it into the user data folder
  where the engine looks for books.
- Show the imported book in the lexicon's row, with Remove.
- Desktop only. The web build doesn't use books.

**Open.** Should import also accept the gzipped `.obk.gz` the releases
carry?

## Order of work

1. **Phase 1.** Small, settled, and each is its own change.
2. **2.3 and 2.4.** These are readability fixes.
3. **5.1, game analysis.** It is the largest user-facing gain. Its renames
   come first, as their own change.
4. **Phase 3.** The PEG items share one table. Do 3.3 after measuring the
   engine change.
5. **5.2, then 5.3.** They share the live-game path. 5.2's golden tests
   come first.
6. **2.1, 2.2 and 2.5.** These are polish.
7. **Phase 4.** It needs engine and API work first.
8. **Phase 6.**
