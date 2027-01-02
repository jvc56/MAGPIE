# Using MAGPIEdx

MAGPIEdx is a crossword game analysis app built on the MAGPIE engine.
This guide has two parts:

- **Journeys** walk through the things people most often do, step by
  step.
- **Features** explain each tool in detail: what it does, how to read its
  results and which settings matter.

In the app, **Help ▸ Using MAGPIEdx** shows this guide. Its search box
lists the sections holding every word you type and marks them in the
text: Enter goes to the next, Shift+Enter to the one before.

<!--
The guide speaks of the keys and menus of the system it runs on. Write
keys as Windows does (Ctrl+S, Ctrl+Shift+S, Ctrl+click): on a Mac the app
shows them as the Mac does (⌘S, ⇧⌘S, ⌘-click, and ⌃M for the shortcuts a
Mac gives the Control key), and the window's Game ▸ items under
the Mac menu bar's File as such. Put a passage for one system
alone between the comments "mac" and "/mac", or "not-mac" and "/not-mac"
(Windows, Linux and the web), as below; the app leaves out the other's
(components/guide.rs).
-->

<!--mac-->
The menus are in the menu bar at the top of the screen. The **MAGPIEdx**
menu has About MAGPIE, Check for updates…, Settings… and Quit; **File** has
New game…, Open GCG…, Find a cross-tables game…, Follow Woogles game…, Save GCG, Share… and
Contribute…; **View** has Zen mode and Anagram Search…; **Analyze** has Analyze
game(s)…, Analyze all games in every tab…, Analyze current game and Reopen
summary; **Help** has Using MAGPIEdx and Keyboard shortcuts. **Settings ▸ Appearance** means MAGPIEdx ▸ Settings… and then
Appearance.
<!--/mac-->

---

## Journeys

### Getting set up

1. Open **Settings ▸ Lexicons** to see the lexica, grouped by language
   with the newest editions first.
2. Click a lexicon's download button to download it.
3. Click the round button beside a downloaded lexicon's name to make it
   your **default lexicon**. New games will use this lexicon by default, as do games and positions
   that don't name a lexicon of their own.
4. Leave **Build word maps automatically** on (Settings ▸ Lookup tables).
   The first time you open a game in a lexicon, MAGPIEdx builds its word
   map, which makes move generation and sims much faster.

When MAGPIE-DATA publishes a new edition or corrections, Lexicons
shows the new edition with a download button, or an amber
**↻ Update** on a lexicon you already have. Nothing downloads until you
click.

### Updating the layout

The window is made of panels: the scores, the History, the Engine, the
board and rack, the unseen tiles and the Notes. By default, MAGPIEdx picks the
arrangement of columns that gives the board the most room in your window.

- **Move a panel:** drag it by the grip (⠿) in its corner and drop it
  where you want it.
- **Resize:** drag the dividers between panels.
- **Combine or split tabs:** drag a tab (History or Engine) by its name.
  Drop it beside a panel to give it a box of its own, or in the middle of the other box to join them.
- **Text size:** click in a panel, then press Ctrl+= or Ctrl+− (Ctrl+0
  resets it). On the board this sizes the tiles' letters; on the rack, the
  whole row.
- **Narrow windows:** columns that don't fit fold into rails at the
  window's edges. Click a rail's name to slide it out, or **Keep open** to
  unfold it.
- **Hide panels:** Settings ▸ Appearance has Hide the notes and Hide the
  unseen tiles.
- **Reset layout:** Settings ▸ Appearance ▸ **Reset layout**.
- **See only the game:** zen mode (Ctrl+Shift+Z) hides everything but the
  board, the rack and the scores. See [Zen mode](#zen-mode).

### Starting or importing a game

**A new game.** Choose **Game ▸ New game…** (Ctrl+N), or New game in
new tab… (Ctrl+Shift+N). Pick the lexicon, the board (see
[Board layouts](#board-layouts)), the challenge rule, the opponent (another
player, or MAGPIE) and the players' names. If the game shown has moves you
haven't saved, it stays in its tab and the new game opens in another.

**A GCG file.** Drop GCG files anywhere on the window, or choose
**Game ▸ Open GCG…** (Ctrl+O) and drop files on its drop zone or
choose them. You can also paste GCG text, a CGP or a share link into the
box under it. Several files open in tabs of their own. Files dropped on
the window open as files from the Finder do (below).

On desktop, GCG files also open the way documents do: name them when you
start the app (`magpiedx game1.gcg game2.gcg`)<!--mac-->, or open them with
MAGPIEdx from the Finder (double-click, Open With, or drop them on its Dock
icon), whether or not it's running already<!--/mac-->. Each opens in a new tab beside
the one shown, and the games you had open stay, unless the tab shown holds
only a new game with nothing played yet, which the first file replaces. A file already open in a tab, unchanged, shows
that tab.

**From the Load box** in the top bar, type or paste any of these and press
Enter or click **Load** (Ctrl+Shift+Enter, or Ctrl+click on Load, opens it
in a new tab):

- a cross-tables game's id (its number, such as `62879`), or a link to it:
  - its page, `cross-tables.com/annotated/62879`, with or without `www.`
    and `http://` or `https://`. A link that ends in `#N`, as the page's
    does once you step through the game, opens at the same position: after
    the game's first N events, counted as cross-tables counts them (each
    play, exchange, pass, challenge and the end's rack points)
  - the old page, `cross-tables.com/annotated.php?u=62879`
  - its GCG, such as
    `us-central1-xt-firebase.cloudfunctions.net/annotatedGcg?id=62879`
- a Woogles game's id (such as `ebqzNXZoR5`) or its `woogles.io/game/…`
  link. A link with `?turn=N`, as Woogles' own are when you step through
  a game, opens where Woogles does: at the start of the game's Nth turn,
  counted as Woogles counts them (a play and its challenge bonus, or the
  last play and the points for going out, are one turn)
- the URL of any GCG file on the web. In the browser, this works only for
  sites that let other sites read their files; if one doesn't, download
  the file and open it with Open GCG….
- a CGP, which opens that one position
- a MAGPIE share link, which opens the position or game it shares
- on desktop, the path of a GCG or CGP file on your computer. A file of
  several CGPs, one a line, lists them so you can choose one.

A game the box downloads (a cross-tables or Woogles game, or a GCG's URL)
is looked up as you type or paste it, and shows under the box once it's
found: its players, and what the site says of where and when it was played
(a cross-tables game's event, round and date; a Woogles
game's players' ratings, its tournament or league and round, and the day
it was played), its lexicon and its score, with "so far" for a Woogles
game still being played.
That's the game Load opens: Enter, Load or clicking it (Ctrl+click: in a new
tab) opens it without downloading it again. If there's no such game, the
box says so there instead. Escape hides it until you change the text.

Paste a game's GCG text, or several CGPs, into Open GCG…'s box instead.

**From cross-tables' list.** Choose **Game ▸ Find a cross-tables game…**
(Ctrl+U), or the link under Open GCG…'s box, to search the games annotated
on cross-tables. They come newest upload first.

- **Player** and **Opponent** take part of a name, or a player picked from
  the names suggested as you type. **Word played** finds the games where a
  word of three letters or more was played, and **Lexicon** those under one
  word list.
- Click a game to open it (Ctrl+click: in a new tab).
- Select several, or **Select all**, to open each in a tab of its own, or to
  analyze them together as in [Analyzing many
  games](#analyzing-many-games-desktop). Games stay selected while you search
  for others.

**Tabs.** Each game has its own tab in the top bar. Ctrl+Tab and
Ctrl+Shift+Tab move between them, and Ctrl+W closes one, asking first if
the game has unsaved changes. In a browser, which keeps those keys for
itself, they are Alt+K, Alt+J and Alt+W. Your tabs come back when you restart.

### Annotating a game

Annotating is entering a game's moves, whether from a scoresheet
afterwards or as the game is played.

1. **Type the rack.** Click the pencil beside the rack (Ctrl+R) and
   type up to 7 tiles; use ? or . for a blank. Or press Ctrl+Shift+R (the crossing arrows)
   to draw a random rack from the unseen tiles.
   The rack is optional, but without it only the tiles played are
   recorded as the rack, and Analyze game can't judge the move fairly.
2. **Put the play down.** Click the starting square on the board and type
   the letters. Click the square again to go down instead of across; Space moves
   the arrow forward, leaving a square empty; Backspace takes back the last
   tile. Shift with a letter plays the blank as that letter. For letters
   your keyboard has no key for, see **Typing other languages' letters**
   under Features. Tiles can also be clicked on the rack and then on a
   square: click several and they are numbered, and each square clicked
   takes the next.
3. **Or exchange.** Click the rack tiles to throw back, then the ⇄ button
   that takes the pencil's place while tiles are picked (**Ctrl+X**).
   The exchange goes in the Moves list, selected; the button's tooltip
   says what it keeps. With fewer than 7 tiles in the bag, the button is
   dimmed and says so. From the keyboard,
   Ctrl+X with nothing picked goes to the rack; there, type the
   letters to throw back (or Space on each tile, Tab between them). A
   letter picks one more of its tiles each time, and once all are picked
   lets go of them, so pressing it again and again cycles through them.
   Backspace lets go of the last, Escape of all of them, and Enter or
   Ctrl+X exchanges them. Typing `ex IUV` or `-IUV` in the move box does the same.
4. **List or commit it.** Enter adds the play to the Moves list and
   selects it. When the Sim tab is open with a sim, Enter selects the play in
   the sim's list instead, or if it isn't there, adds it and starts the sim
   again. **Ctrl+Enter** commits it to the game. Enter on a play in
   the Moves or Sim list also commits it, and Ctrl+T commits the top play.
5. **Phonies.** A play that forms words not in the lexicon asks whether it
   was challenged off or stayed on. One that stayed is marked with `*`;
   one challenged off is recorded as the play and its withdrawal.
6. **Challenges.** Right-click a play in the History to give it a
   challenge bonus, or, under double challenge, to record the challenger's
   lost turn. Ctrl+Y does either for the play selected, or with none
   selected, for the last play made. Under a bonus rule, the **+5** button
   beside the rack adds the bonus to the play selected.
7. **Notes.** Type in the Notes panel to attach a note to the move you are
   about to commit, or, back at an earlier turn, to the move made there.
   Type `$3` and press Tab to write the 3rd play in the list (with its
   score too, if you turn on Scores with $3 in notes in Settings ▸
   Appearance). **Ctrl+;** goes to the notes, and Ctrl+Enter there commits the
   play. Notes are saved in the GCG.
8. **Undo and copy.** **Ctrl+Z** takes back the last change: a tile put on
   the board, a move, a challenge bonus, a note, a rack, or a game replaced
   by another. **Ctrl+C** copies the play selected, as `13C HAT`.
9. **Overtime.** Once the game is over, **Game ▸ Overtime penalties…**, or a
   right-click on a turn in the History, takes points off a player who went
   over their time.

Go back and forth through the game with the arrows on either side of the
rack, by clicking moves in the History, or with Ctrl+B and Ctrl+F
(Ctrl+Home and Ctrl+End for the first and last positions). Double-click a
move in the History to see its turn in the Engine.

### Analyzing a position

1. Go to the turn you want to study and make sure the rack is typed.
2. Open the Engine panel's tabs:
   - **Moves** (Ctrl+1) ranks every play by static equity. See
     [Move generation](#move-generation-moves).
   - **Sim** (Ctrl+2, or Ctrl+M) simulates the top plays. See
     [Simulation](#simulation-sim).
   - **Infer** (Ctrl+3, or Ctrl+L) infers what the opponent kept. See
     [Inference](#inference-infer).
   - **Threats** (Ctrl+4) shows the opponent's highest scoring possible
     plays. See [Threats](#threats).
   - **PEG** (Ctrl+5, or Ctrl+E) solves the pre-endgame when only a few
     tiles are left in the bag. See [Pre-endgame](#pre-endgame-peg).
   - **Endgame** (Ctrl+5, or Ctrl+E) solves the endgame once the bag is
     empty, and takes the Sim tab's place. See [Endgame](#endgame).
3. A tab starts its analysis by itself by default when you open it (this can be turned off in the settings), once a turn.
   Rerun runs it again, and the strip under the plays has Pause and Stop buttons.
   Ctrl+P pauses or resumes the analysis running.
4. **Change how it analyzes.** Each tab has settings of its own, the most
   common settings for that command are in the strip under its plays (a sim's plies, plays and
   time limit, for instance) and the rest are in its section of Settings:
   Move generation, Simulation, RLAMC, Inference, and Endgame and PEG.
   To keep a tab from starting by itself, turn off its setting **Sim when
   the Sim tab opens**, **Infer when the Infer tab opens**, **Solve when
   the PEG tab opens** or **Solve when the Endgame tab opens**; the tab
   then shows only its Sim, Infer or Solve button, to start it when you
   choose. Moves and Threats are
   instant, and always fill in at once.
5. **Analyze only some plays.** Select them (click, Ctrl+click,
   Shift+click or drag) in Moves or Sim, then use the bar that appears:
   - **Sim** runs a new sim of just those plays (in the Sim tab, **Sim
     to** adds iterations to each of them instead).
   - **PEG** solves the pre-endgame over just those plays, with 1 to 4
     tiles in the bag, or with 5 to 7 when each of them leaves 4 or fewer
     in the bag.
   - **Endgame** solves the endgame over just those plays, with the bag
     empty.
6. **Manually editing scores.** Click a score in the player's score box and type another to see how a sim,
   endgame ,or pre-endgame changes with different scores. ↺ puts the real
   score back. Edited scores never change the game itself.

See [Features](#features) for how to read each tab.

### Analyzing a game

1. Open or enter the game. A turn is analyzed only when the game records
   the rack the move was played from. MAGPIE analyzes the rack as
   recorded: if only the tiles played were recorded (as some GCG files do
   for an opponent's racks, and as MAGPIEdx does when you commit a move
   without typing the rack), it compares the move only with the plays
   those tiles make, so the grade isn't meaningful. Type the full rack for
   the turns you care about.
2. Choose **Analyze ▸ Analyze current game**, then both players or one.
   Ctrl+Shift+A analyzes it for whoever you chose last.
3. MAGPIEdx analyzes each turn in order: sims while the bag has tiles,
   pre-endgame solves near the end, and endgame solves once the bag is
   empty. You can look at other turns while it runs.
4. **Change how it analyzes.** Settings ▸ Analysis has Analyze game's own
   settings: how long it sims each turn, its sim method, how long it sims
   with RLAMC, up to how many tiles in the bag it solves the pre-endgame, how
   long it spends on a pre-endgame and an endgame, and how endgames are
   graded. The sims take the rest of their settings (plies, plays,
   inference) from Settings ▸ Simulation. See [Game analysis](#game-analysis).
5. As each turn finishes, its move gets a grade in the History (✓, ?!, ?,
   ??, ! or !!). Point at a grade to see the best move.
6. When it's done, the foot of the History shows each player's totals and
   a win % graph. **Open ›** on a player's Full analysis row opens their
   report in a Summary tab.

The analysis is saved as a report, `game.analysis.json`, beside the GCG,
so opening the game again shows its grades without rerunning anything.
See [Game analysis](#game-analysis) for how grades are decided.

### Analyzing many games (desktop)

1. Choose **Analyze ▸ Analyze game(s)…**. For the games you have open
   already, choose **Analyze ▸ Analyze all games in every tab…** and go on to
   step 3.
2. Drop GCG files or a folder on the drop zone, choose a folder, or type a
   path.
3. Choose **Both players of each game**, or tick one or more players'
   names to analyze only their moves.
4. The games open under a run's chip in the tab strip, with a **Σ Summary**
   tab that fills in as each game is analyzed.

The Summary is a player's report across all the games: their totals, a row
per game, every turn, their biggest mistakes, the bingos they missed and
their brilliancies. A game whose report was already made with the same
settings isn't analyzed again. The games are analyzed with the same
settings as Analyze game (Settings ▸ Analysis). See
[Reports and summaries](#reports-and-summaries).

### Playing against MAGPIE

1. Choose **New game…**, and set **Opponent** to **MAGPIE**.
2. Choose who goes first, and under **Clocks** whether to play **Timed**: the
   start time for both of you (or, by ticking **MAGPIE starts with a different
   time**, a different one for MAGPIE, to give one side an advantage), and an
   optional increment. See [Clocks](#clocks). **MAGPIE uses** says how long it
   searches for its moves in an untimed game: as long as your Analysis settings
   have it, or by custom settings, shown there.
3. MAGPIE deals your rack. Put your play down on the board and press
   Ctrl+Enter (or Enter, then Enter again). To exchange, pick the tiles
   and press the ⇄ button (Ctrl+X), then commit, as in
   [Annotating a game](#annotating-a-game).
4. MAGPIE's search shows in the Engine panel's MAGPIE tab, with its time.
   **Play now** makes it play the best move it has found so far.
5. To end the game early, click **Stop playing** at the foot of the
   History. The game then becomes an ordinary game you can analyze or
   edit, with MAGPIE's racks shown, but you won't be able to resume playing.

During the game, MAGPIE's racks stay hidden, and the Moves tab hides the
plays' ranks and equity. With **Allow user phonies**
on (the default), nothing tells you a play is a phony: MAGPIE decides
whether to challenge it. Its wait can, though: judging a phony takes it up
to 5 seconds, and a valid play goes in at once.

MAGPIE decides by itself how to search for each move. Untimed, it takes as
long as Analyze game takes over a turn. To give it times of its own, set
**MAGPIE uses** in New game to **Custom settings** (in Settings ▸
Analysis ▸ Playing against MAGPIE it is **MAGPIE searches its moves**). See
[Playing against MAGPIE](#playing-against-magpie-1) for how MAGPIE chooses
its moves.

### Streaming a game (desktop)

Streaming mode writes files for a stream overlay while you annotate a
game, entering its moves as they are played (see [Annotating a game](#annotating-a-game)).

1. Open **Settings ▸ Streaming**.
2. Choose an output folder, then turn the switch on. A **Streaming** chip
   appears at the left of the status bar.
3. Choose when to publish: **After each save** (the default), **After each
   commit**, and **After setting a rack**.
4. Annotate the game as usual. Each time it publishes, MAGPIEdx writes the
   scores, the unseen tiles, the last play with its definition, the
   blanks, the players' statistics and a picture of the board. Every few
   seconds it also writes what the engine is working on, as text and as a
   results image.

Settings ▸ Streaming also sets each file's name and format, the analysis
file's columns, and the look and size of the two pictures. See
[Streaming mode](#streaming-mode).

### Following a game on Woogles (desktop)

1. Choose **Game ▸ Follow Woogles game…**.
2. Paste a game's link or id and click **Follow**, or pick one from
   **Being played now**, which lists the strongest games first.
3. Or click **Follow the top game** to follow the game whose players'
   ratings add up to the most. **Top game in** can limit it to one
   lexicon.
4. Tick **Keep following the top game** to move straight on to the next
   top game whenever the one you're following ends.

The game opens in a tab of its own and updates as moves are played. A
**Live** chip at the left of the status bar shows the follow; if you go
back to an earlier turn, it offers the new turns, and × stops following.
You can analyze a followed game as it is played.

### Contributing to birdtest (desktop)

[Birdtest](https://birdtest.org) tries out changes to MAGPIE by having
many computers play games and analyze positions. Yours can help:

1. Choose **Game ▸ Contribute…**.
2. Paste your **API key**, if you have a birdtest account and want the work
   credited to you. Leave it empty to contribute anonymously.
3. Choose how many **Threads** to give it. All but one of the computer's are
   used unless you choose, as for MAGPIEdx's own analysis. Give it fewer to leave more
   for your own analysis and other programs.
4. Click **Start contributing**.

MAGPIE works through birdtest's tasks until you stop it or quit, downloading
what a task needs. You can go on using MAGPIEdx. A **Contributing** chip at
the left of the status bar shows that it is on; click it to see the task,
to stop, or to follow along. Stopping hands the unfinished task back.

**Follow on the board** shows the work in a tab of its own:

- **Games** play out turn by turn, no faster than **Seconds a turn when
  following**. When MAGPIE plays one long game at a time, you start with the
  game being played: the board catches up with it, then shows each move as it
  is made.
- **Game pairs** show the first game and then the second, which is played
  with the same tiles and the seats swapped. **Other game**, in the status
  bar, switches between them.
- **Opening racks** show the rack, then MAGPIE's best play, with its best
  five plays in the Notes.

When one is over, the next to start takes its place, so you see some of the
work rather than all of it. Go back to an earlier turn and the board stays with
that game until you return to its latest turn. × or closing the tab stops
following, and asks first whether contributing should go on. Games in a lexicon
you haven't installed can't be shown until you add it in **Settings ▸
Lexicons**.

Your key is kept on this computer in `contribute.txt`, in the app's own
folder, readable only by you. It isn't among the settings that **Export settings…**
writes. To remove it, empty the box and start contributing again.

### Saving and sharing

- **Save GCG** (Ctrl+S) saves over the game's file; **Save GCG as…**
  (Ctrl+Shift+S) asks for a new one. The window title shows \* while the
  game has unsaved changes.
- **Game ▸ Share…** makes a link to the position shown or to the whole
  game, copies the position as a CGP or the game as GCG, or saves the GCG.
  **Open a link…** opens a link someone shared with you.

### Customizing MAGPIEdx

- **Settings** (Ctrl+,) has every setting, a section at a time. The search
  box in its header finds any setting by name or description. **Export
  settings…** and **Import settings…** move your settings to another computer.
  The settings most people never need to change show once you click
  **Show Advanced**, under a section's settings; **Always show advanced
  settings**, at the top, keeps them shown. A search finds them either way.
- **Help ▸ Keyboard shortcuts** (Ctrl+/) lists every shortcut and lets you
  change them. See [Keyboard shortcuts](#keyboard-shortcuts).
- **Settings ▸ Appearance** sets the theme, tiles, colors, premium squares,
  board labels, rack order and fonts, and **Coordinates**: Standard (8D
  across, D8 down: rows numbered, columns lettered) or French (H4 across,
  4H down: rows lettered, columns numbered). Automatic, the default, is
  French for games in a French word list. Moves are shown, and typed in
  the Move box and the filter, in the coordinates shown; saved games
  (GCG), positions (CGP) and share links always use standard ones.
- **Settings ▸ Reset** puts back whichever of these you tick: the
  settings, the games and tabs, the analyses kept, and (on desktop) the
  downloaded lexica.

### Staying up to date (desktop)

MAGPIEdx checks for a new release at startup when Settings ▸ Session says
to, and **Game ▸ Check for updates…** checks now. The banner's
**Update now** downloads the installer and opens it, and **What's new**
shows the release notes.

---

## Features

### Move generation (Moves)

The **Moves** tab lists the best plays for the rack, ranked by static
equity: the play's score plus the value of the tiles it keeps (its leave),
adjusted by the lexicon's positional adjustment tables (PAT), which weigh
what the play opens or blocks on the board, and near the end of the game
by pre-endgame adjustments. PAT is on by default for the lexica that have
the tables, on the standard board. The columns are the rank (#), the
play, its score (Sc), its leave (Lv), the leave's value (Val, with its
pool shift, if any), the PAT adjustment (PAT), its raw equity (Raw: the
score and the leave's own value, without pool shift or PAT) and its equity
(Eq). The score, Val and PAT add up to Eq, but for any opening or
pre-endgame adjustment. Raw is hidden until it is ticked in
**Columns shown** (Settings ▸ Move generation). The Sim tab can show Val, PAT,
Raw and Eq too, which it hides at first; they are left out in a game against MAGPIE, which hides
the equities, and in the endgame, where the endgame adjustment takes their
place. Click a column heading to sort by it, high to low; click it again
to reverse the order.

**Arranging the columns.** Drag a column's heading to move the column: a
line shows where it will go, and Escape puts it back. Right-click a
heading to move its column left or right, or to hide it. With the focus on
a heading, ← and → move its column and Delete hides it. The Moves and Sim
lists share one order, but each shows columns of its own. The play's
column can move but always shows, and a sim's ply columns move and hide
together. **Columns shown**, in **Settings ▸ Move generation** for the Moves
list and in **Settings ▸ Simulation** for the Sim list, has a box for each
column, which shows a hidden one again where it was, and can hide the
plies' scores (PnS) and bingo chances (PnB) apart. **Reset columns**, there
once you change anything, puts back the first order and the columns that
list showed at first.

- **Plays** sets how many plays are listed. Settings ▸ Move generation
  can list a different number depending on how many tiles are in the bag.
- **Add Move** (or Enter in the Move box) adds a play you type, at its
  rank.
- **Clear list** empties the list until **Generate** (Ctrl+G).
- **Filter** (Ctrl+H) opens a box over the list that keeps only the plays
  you name, as the command line's `shmoves` does: a square (`8D`, or
  `H4` in French coordinates) for the plays starting there, a word's
  first letters (`ZO`, played-through letters included), both (`4K OY`),
  `-` for exchanges and passes (`- OO` for exchanges of tiles starting
  OO), or a number (`5`) for the first plays. It works in Moves, Sim, and the PEG and Endgame lists, and is
  hidden until you open it. A line under the box says what it keeps, and
  Escape or **Clear** empties and hides it.
- Select plays and use the bar that appears to **Sim** just those plays
  (or solve the **PEG** or **Endgame** over them, when the bag allows),
  **Commit** one, or **Remove** them.

Static equity is fast but doesn't look ahead. Use a sim to compare the top
plays properly.

### Simulation (Sim)

A **sim** plays each candidate out many times, a few turns deep, and
measures how each one performs. The opponent's racks are drawn from what the
inference says they kept (see [Inference first](#simulation-sim) below),
and from the unseen tiles at random when there is nothing to infer from
or when the inference is turned off.

The sim ranks plays by **blended utility**, a weighted mix of the chance
to win and the expected spread (by default, win % weighs twice as much as
spread). The spread is scaled so that each extra point counts less the
bigger the spread already is. Win % still decides most choices, while
spread separates plays that win % can't tell apart, as in a game that's
nearly won or lost. The table lists the plays in that order by default.

**Reading the table**

- **W%** and **SEq** are the play's win chance and average equity over its
  rollouts. **Show the ± margins** (Settings ▸ Simulation, off at first) puts
  each one's margin of error beside it, at the confidence level set there.
- **BU**, shown when it is ticked in **Columns shown** (Settings ▸
  Simulation), is the play's blended utility, as a percentage.
- **Eq** can be shown in the same way. It is the equity before the sim, as in
  the Moves tab: point at one to see how it adds up.
- **Remove** (or Delete) takes the plays selected out of the list.
- **Order the plays by** (Settings ▸ Simulation) lists them by win % or
  sim equity instead. Clicking a column heading sorts by that column.
- **#** counts the plays in the order shown.
- **Same as 13C OoN, 1 point less**, in place of a play's results: that other
  play has the same letters on the same squares and keeps the same leave, so
  this one can't be worth more. The sim drops such a play after a few
  iterations, and it stays last however the list is sorted. Click the note to
  go to the other play.
- **Blended utility: win % weight, spread weight and spread scale**
  (Settings ▸ Simulation) set the mix. A spread weight of 0 ranks by win %
  alone; the spread scale is the spread, in points, at which spread
  counts for about three quarters of its weight.
- **It** is the number of iterations the play has had.
- **Plies.** Each ply after the play (P1 is the opponent's reply, P2 your
  next move, and so on) has the average score and bingo chance of
  whoever moves then. The first two have columns; Settings ▸ Simulation
  sets how many do, or shows every ply under a play you click instead.
- A small dot marks the move actually played.

**Settings under the table**

- **Plies:** how many turns each rollout looks ahead.
- **Plays:** how many of the top plays are simmed.
- **Time limit:** in seconds, or none. With no limit, the sim stops on
  its own once it is confident which play is best, or when you stop it.
- **min:** the minimum number of iterations a play gets before the sim can
  rule it out.
- **Method:** how the sim works, MC, LAMC or RLAMC. Settings has the default
  and the method for a small bag. See
  [Sim methods](#sim-methods-mc-lamc-and-rlamc).

**More**

- **Inference first.** By default (**Infer the opponent's rack first**,
  Settings ▸ Simulation), a sim first infers the opponent's rack from
  their last play, and draws their racks from that inference. Until it has,
  the list shows the plays it will sim, at 0%. The Infer
  tab then shows the same inference. There is nothing to infer at the
  game's first move or after the opponent played all their tiles, and
  then the racks are random.
- **Sim to.** Select plays and click **Sim to** to sim each of them to the
  number of iterations set in Settings ▸ Simulation ▸ Sim selected plays
  to.
- **Heat map.** With a play selected, the board shows where its rollouts
  put tiles. **Ply** chooses which turn after the play, and **Bingos
  only** counts only bingos. **Percentages** writes each square's share on
  it. Its colors are in Settings ▸ Simulation.
- **Opening book** (desktop). For a game's first move, a sim shows results
  simulated ahead of time when the lexicon's opening book is downloaded
  (the **Book** badge in Lexicons). **Simulate** runs a fresh sim instead.

### Sim methods: MC, LAMC and RLAMC

**Method**, under the Sim tab's table, chooses how a sim works. You can change
it whenever you like:

- **MC** (Monte Carlo) is the standard sim, and the default. It sims the
  best plays by static equity, and in its rollouts each player simply makes
  the top play by static equity.
- **LAMC** (Locally Adaptive Monte Carlo) first searches every play for the
  ones worth simming, so it can find a good play that static equity ranks
  too low to be simmed. Its rollouts are MC's.
- **RLAMC** (Recursive Locally Adaptive Monte Carlo) chooses the plays to
  sim as LAMC does, and also makes each player's choice inside a rollout a
  small search of its own, done from that player's point of view, with only
  the tiles they could know about. Late in the game the top static play is
  often incorrect, so MC's rollouts can misjudge a candidate; RLAMC is
  slower, but its results are on average more reliable near the end of the
  game.

RLAMC is a new, experimental feature with many inputs, whose defaults are
tuned to try and give the best performance across a variety of positions.

- **Settings ▸ Simulation ▸ Sim method** sets the method for you: a
  **Default**, and the method to change to once the bag has a number of tiles
  or fewer (at first MC for both, and 11 tiles). RLAMC helps most with few
  tiles in the bag. A method you choose under the table stays until the
  settings call for a different one, as when the bag gets down to that size, or
  until you close MAGPIEdx.
- **Time:** RLAMC needs more time than the others to settle: in the Sim tab,
  give it a limit of a few minutes, or none. Analyze game has a longer time
  limit of its own for it.
- **Analyze game** has its own method (Settings ▸ Analysis): MC, then RLAMC late
  in the game, at first. **MAGPIE**, when you play against it, chooses between
  MC and LAMC by itself. See [Playing against
  MAGPIE](#playing-against-magpie-1).
- **Settings ▸ RLAMC** has the detailed settings, a column for each level
  of search. Most people never need to change them.

### Inference (Infer)

**Infer** works out what the opponent probably kept, from the play they
just made. It looks for every rack they could have held for which their
play was a reasonable choice.

- The heading gives the move inferred and how many racks could have
  produced it.
- **Letters kept** gives each letter's chance of being on their rack, its
  chance from a random draw, and the difference (±). Click a heading to
  sort.
- Infer needs a play before the turn to infer from.
- **Infer when the Infer tab opens** (Settings ▸ Inference, on by default)
  can be turned off, and the tab then shows only its Infer button.
- Sims use the inference to draw the opponent's racks, so inferring well
  makes sims more accurate.
- **Infer with the belief network** (Settings ▸ Inference, or the tab's **Belief
  network** switch; on at first) guesses with Zeroberry's belief network, a C
  port of int3/zeroberry's network by Jez Ng (weights MIT), instead of MAGPIE's
  own inference. Its weights, from NWL23, come with an English lexicon's data;
  in a game without them the box is greyed out and says why. A label beside the
  play says which made the guess, and why the network wasn't used when it was
  on.
- After a phony taken back, the tab names it and the tiles it showed that
  the opponent still holds, drawn as tiles; the racks list those tiles
  solid and the guessed ones as plain letters. Right after the phony,
  nothing is guessed about the rest of the rack: it is a random draw
  (MAGPIE's own inference, with the belief network off, infers from the
  phony as if it had stood, and says so). A phony left on the board is
  named, as MAGPIE's own inference treats it as a valid play.

### Threats

**Threats** lists the opponent's highest-scoring plays from the tiles you
can't see. Each threat shows on the board in the opponent's color. **Threats shown** sets how many are
listed.

With a move of yours on the board, put down or selected in another tab, the
threats are those after that move, and the board goes on showing it.

### Pre-endgame (PEG)

The **pre-endgame** is the last few turns before the bag empties. When
only a few tiles are left in the bag, the **PEG** tab appears beside Sim
and solves it: for each candidate play, it tries every possible draw and
solves each endgame that results. With a few more tiles in the bag, it
solves only the plays that leave few enough.

A solve isn't always exact. How far it goes depends on how many tiles
are left and on its settings (Settings ▸ Endgame and PEG), and where
computing the answer in full would take too long, it makes reasonable
approximations:

- **Endgame depth** (3 plies by default): each endgame after the bag
  empties is searched this many moves deep, and a line still going there
  is played out to the end with the best-scoring moves, so its result is
  an estimate. 0 searches every line to the end of the game, which is
  exact but much slower.
- **Time limit** (none by default): with none, every candidate is solved
  in full. With one, the solve works in stages, first judging every play
  quickly, then solving the best of them more and more deeply, and it
  always has an answer from the last stage it finished.
- **Pessimistic opponent** and **Nested lookahead** (both on by default)
  choose how the opponent is modeled: as if they could see your rack and
  the bag's order, so a win chance is a guaranteed lower bound; and
  solving the opponent's own pre-endgames too, for better decisions and
  slower solves.

For most pre-endgames with 1 or 2 tiles in the bag, and a full solve with
3-ply endgames is feasible in some situations.

**Reading the results**

- Plays are grouped by how deep they've been solved and ranked by win %.
  Each shows its wins, ties and losses across the draws.
- Click a play to see its draws, in the Endgame tab's columns: a filled W, T or
  L (win, tie or loss) when the draw's spread is exact or ≈ when it's an estimate, the tiles drawn, how
  many of the possible draws go that way (W), the opponent's reply and its
  score when the solve found the best line, the final spread (or the
  result), the value (how much spread the draw's endgame gains or loses)
  and the depth it was searched to.
- Click a draw to open the rest of its line, a move a row with the spread
  and value after each, as in the Endgame tab, and choose a move to see
  the board after it. A draw whose best line the solve didn't find is
  solved exactly when you open it, which takes a moment: its row then
  shows the exact spread, the reply and a filled W, T or L.
- While it runs, the **In progress** table shows what the solve is working
  on.

**Ignore spread** (on at first) makes the solve look only for wins, which
is much faster. It then proves only whether each draw wins, ties or loses,
so that is all a draw shows until you open it. Turn it off to solve every
draw for its spread, which helps in games that aren't close, where every
play wins or every play loses. With endgames only a few moves deep (the
**move endgames** chip), those spreads can differ from the exact ones,
which opening a draw finds.

### Endgame

With the bag empty, the **Endgame** tab takes Sim's place and solves the
endgame: the best sequence of plays for both players to the end of the
game.

- Each line gives its first move's score, the **spread** at the end of the
  line and the **value** (the spread the player to move gains).
- The letter before a play is its result for the player to move: W for a win,
  T for a tie, L for a loss. Filled in, the line is fully solved for that
  depth. In a ring, the search may still change it. A dotted ring means the
  solve is paused, and a dotted square that it stopped before solving the line.
- **Depth** shows how many moves deep the search has gone; it grows as the
  solve continues.
- Click a play to open its line, one row a move, with the tiles left on the
  rack of whoever didn't go out. Click a move to see it on the board.
- **Lines shown** sets how many lines are listed. Once the best line is
  found, the solver works through the others one by one.

### Game analysis

**Analyze game** analyzes every turn of a game and grades each move.

**How turns are analyzed** (Settings ▸ Analysis)

- With tiles in the bag, a turn is simmed for the time you set, using
  RLAMC late in the game by default.
- A pre-endgame is solved exactly when the bag has as few tiles as you set,
  and simmed with more.
- With the bag empty, the endgame is solved.
- A phony is analyzed as if it was challenged off.
- **Your own analyses count.** A turn you already simmed, or whose
  pre-endgame or endgame you solved, as you went through the game, is
  graded by your analysis rather than analyzed again, as long as it has
  the move played (spoilers hidden or not). Your sim must be at the plies
  Settings ▸ Simulation sets, and your pre-endgame solve, with Ignore
  spread off, must have run to its end.
  **Reuse my sims**, **Reuse my pre-endgame solves** and **Reuse my
  endgame solves** turn this off for each kind: Analyze game then
  analyzes those turns itself, and its analysis replaces yours.

**Grades** use Macondo's scale, by how much win % a move lost against the
best move found, from least to most:

| Grade | Meaning    |
| ----- | ---------- |
| ✓     | optimal    |
| ?!    | inaccuracy |
| ?     | mistake    |
| ??    | blunder    |

- **A game that's already decided.** When the bag still holds more than
  a rack of tiles and the best move's win % is all but 0% or 100%, every
  move has nearly the same win %, so win % lost can't tell a good move
  from a bad one. There, **equity lost** decides the grade instead: a move
  that keeps all but a fraction of a point of the best move's equity is
  optimal, and the more equity it gives up, the worse its grade. With a
  rack or fewer in the bag, win % (and in the endgame, spread) decides as
  usual.
- In an endgame, a move that changes the result is a blunder: it loses
  100% win for a win turned into a loss, 50% for a win into a tie or a
  tie into a loss. One that keeps the result is graded by the points it
  costs: the win % scale at 2.26 points a percent (under 1 optimal, up
  to 7 an inaccuracy, up to 16 a mistake, more a blunder), or always optimal with
  **Grade endgames on** set to Win or loss. The report shows both, the
  win % lost and the points lost as equity lost.
- An optimal move that was 10 points behind the best by plain static equity is
  **! great**, and one 20 points behind **!! brilliant**.
- A **missed bingo** is a turn where the best move was a bingo but no bingo was played.

**Totals.** The History's foot shows each player's **mistake index** (their
inaccuracies, mistakes and blunders counted together, a blunder counting
most), their win % and equity lost in all and per turn, and the bingos
they missed. **Hide** puts them away.

**Win % graph.** Under the totals, the graph tracks the first player's
win % after each turn, shaded in the leader's color, with a dot for each
mistake. Click a turn to go to it.

**Settings ▸ History ▸ Grade marks** shows the grades for the players
analyzed (the default), for both players, or for neither.

### Reports and summaries

Every analysis is saved as a report, `game.analysis.json`, beside the
game's GCG (a game never saved keeps its report in the app's data folder).
Opening a GCG that has a report shows its grades with nothing run again.

A **Summary tab** shows one player's report, for one game or a whole run:

- **Totals**: mistake index, win % and equity lost, and bingos missed, a
  game and a turn.
- **Games**: one row a game. Click a game to see its turns and win % graph;
  click a turn to see the board, the unseen tiles and the best plays,
  and **Open at this turn ›** to open the game there.
- **Biggest mistakes**, **bingos missed** and **brilliancies**, each
  linking to its turn.
- **Copy as text** and **Copy as CSV** copy the summary.
- **Analyze ▸ Reopen summary** (Ctrl+Shift+T) brings back a summary you
  closed.

### Playing against MAGPIE

MAGPIE opens from the lexicon's opening book, when it is downloaded. After
that it sims while the bag has more than 4 tiles (often inferring your rack
from your last play first), solves the pre-endgame with 1 to 4, and solves
the endgame once the bag is empty.

- **It decides how to search by itself,** from the bag, the score and the time
  it has: how many plays to sim and how deep, whether to infer your rack, and so
  on. Settings ▸ Simulation doesn't change how it plays, but for the blended
  utility's weights and spread scale, nor does Settings ▸ Inference, but for the
  margin.
- **What you can choose** (Settings ▸ Analysis ▸ Playing against MAGPIE) is
  whether it infers your rack, uses the belief network for that, plays from the
  opening book, and uses RLAMC in its sims. Each is **Automatic**, **On** or
  **Off**. The belief network also guesses your rack in the pre-endgame.
- **Untimed**, each search takes as long as Analyze game's (Settings ▸
  Analysis). **MAGPIE searches its moves ▸ Custom settings** gives it times of
  its own. Late in the game, MAGPIE's sims take longer: where Analyze game's
  method goes to RLAMC, or as the custom settings say. Those sims use RLAMC when
  it is Automatic. When it is On, every sim uses it and takes that long.
- **Timed**, MAGPIE budgets each move's time from its own clock and the
  increment. It moves on early when no other play can be better by enough
  to matter. It uses RLAMC only when that is On.
- **While it searches,** the Engine panel's MAGPIE tab also says how it
  chose its last move.
- **Phonies.** With **Allow user phonies** on, MAGPIE decides whether
  to challenge your phonies, judging from the tiles you played; it lets a
  phony stand when that is worth more to it. Turn the setting off and it
  challenges every phony.
- The Notes panel is for your own notes on the game; they aren't saved in
  the GCG.

### Board layouts

**Settings ▸ Board layouts** makes and changes the boards a game can be
played on. Your layouts are listed down the left, after the standard one.

- **Start one:** pick the standard board or one of yours to change, or
  **+ New blank board** for a board of plain squares.
- **Paint it:** pick a square (plain, double, triple or quadruple letter,
  double, triple or quadruple word, or a brick) and click or drag on the
  board. **Each click paints** paints a square's mirror images too. **Start
  square** moves the ★, which the first play must cover. Undo (Ctrl+Z)
  takes back a stroke, and Clear makes every square plain.
- **By keyboard:** on the board, the arrow keys move, Space paints, and 0
  to 8 pick what to paint.
- **Save it:** type a name (letters, digits, - and \_) and click **Save**.
  Under another name, **Save as new** keeps the old one too. The standard
  board can't be replaced: save your changes to it under a name of their
  own.
- **Play on it:** **New game on it…**, or pick it as the Board in New
  game…. New games stay on the board picked last.

No tile goes on a brick, and a word ends at one as it does at the edge of
the board.

MAGPIE can't play on a board where one play could multiply a tile by more
than 255, such as one with six triple words in a row. As you paint, the
editor says which rows and columns are over, and it won't save the layout
until none are. One saved by an earlier version is marked ⚠ in the list: take
some of its bonuses away and save it, or delete it.

A game's GCG names its layout but doesn't hold its squares. If you change a
layout, its saved games open on the board as it now is, their moves scored
by it; if you delete it, they won't open until a layout has that name
again. To open such a game on another computer, make the same layout there.
Share links are for the standard board only.

On desktop, layouts are text files in the `layouts` folder of the app's data,
and removing the downloaded lexica keeps them. In a browser, they are kept
with your settings.

### Clocks

Games against MAGPIE can be played on clocks (New game's **Clocks**, or
Settings ▸ Analysis ▸ Playing against MAGPIE ▸ Play on clocks).

- **Start time**: how long each player has, in minutes.
- **MAGPIE starts with a different time** (off by default): tick it and
  **MAGPIE's start time** appears, to give MAGPIE a time of its own.
  Changing one of the two times never changes the other.
- **Increment**: seconds added after each move.
- **Overtime**: a player over their time loses points for each minute (or
  part of one) over, taken at the game's end, and going far enough over
  loses the game. The penalty, and how far over loses, are settings of
  their own; set the latter to none to lose as soon as the clock runs
  out.

The clocks show under the scores and run on each player's turn.

### Challenge rules

Each lexicon has a default rule: **double challenge** for NWL and TWL, the
**challenge bonus** for the rest. **Void** (phonies are refused) is the
other choice. Set the rule in New game or Settings ▸ History.

- Under a **bonus** rule, right-click a play (or press Ctrl+Y) to add to
  its challenge bonus. Click the bonus of the play selected to take it off.
  The bonus's size is a setting.
- Under **double challenge**, right-click a play to record that the
  challenger lost their turn. Type the challenger's rack first, since the
  lost turn takes it.

### Lookup tables

These files make MAGPIE faster at the cost of more storage (except for definitions files, which just provide definitions). Their badges in **Lexicons**
are green when present, and clicking a missing one builds or downloads
it.

- **Word map**: makes move generation and sims much faster, for some disk
  space. Built automatically by default.
- **Opening book**: precomputed sims of first moves.
- **Definitions** (Defs): word definitions, used by Anagram Search,
  streaming mode, and the board (click a played tile to see the words
  through it). CSW24, NWL23 and WOW24 download theirs automatically on
  desktop.

The ⋯ at the end of a lexicon's row lists its files and their sizes, each
with **Delete**. **Import a word list…** builds a lexicon from a text file
of words.

### Anagram Search

**Game ▸ Anagram Search…** (Ctrl+D) lists the anagrams for the letters you
type, in the game's lexicon or another you pick. Use ? or . for a
blank.

- **Anagrams** use every letter; **Subanagrams** use two or more, grouped
  by length.
- Each word shows its front hooks on the left and its back hooks and
  definition on the right. Dots around a word show its inner hooks (it
  stays a word without its first or last letter).
- Click a word to look it up.

### Typing other languages' letters

German's Ä, Ö and Ü, Polish's Ą, Ć, Ę, Ł, Ń, Ó, Ś, Ź and Ż, and Catalan's
Ç type as themselves on a keyboard that has them, on the board, in the
rack and in the move box.

- **Catalan's tiles of several letters** have keys of their own, the
  same as on Woogles: **Q** types QU, **W** types L·L, **Y** types NY and
  **K** types Ç. Catalan has no Q, W, Y or K tile, so nothing is lost,
  and Shift with one plays the blank as that tile. In the rack and the
  move box you can also type the tile out (QU, NY, L·L) or put it in
  brackets ([NY]).
- **A letter your keyboard has no key for:** with the board's arrow on a
  square, click **Pick a letter…** under the move box (or under the rack,
  in zen mode) and choose it. It goes down as a typed letter does: the
  rack's tile, or its blank when it has none. Your system's own ways of
  typing accents also work<!--not-mac-->, such as the US-International
  keyboard's dead keys (" then U for Ü)<!--/not-mac--><!--mac-->, such as ⌥U
  then U for Ü, but not the press-and-hold accent menu on the board<!--/mac-->.

The line under the move box lists the keys for the game's lexicon.

### Zen mode

**Zen mode** (Settings ▸ Zen mode, or Ctrl+Shift+Z) shows only the board,
the rack and the scores, for playing or replaying a game with nothing else
in sight. **Leave zen** in the corner, or Ctrl+Shift+Z again, brings
everything back as it was.

- In zen, **Enter** plays the move you've put down at once.
- **Settings ▸ Zen mode** chooses what zen shows: the scores,
  the clocks, the tiles in the bag, and the last move (on at first), and
  the board's labels and the unseen tiles (off).
- **Zen in games against MAGPIE** starts each game against MAGPIE in zen.

### Streaming mode

Streaming mode (desktop) writes files to a folder for stream overlays,
while you annotate a game as it is played. Open
**Settings ▸ Streaming**, choose an output folder,
and turn its switch on. A **Streaming** chip at the left of the status
bar shows it is on; click it to open these settings. Clearing the folder
turns it off.

**When it publishes.** **After each save** (on by default), **After each
commit**, and **After setting a rack**, which publishes once you leave
the rack's box after typing the rack of the turn to play. Any of them can
be on together. Only the files below are written; the game itself is
saved only where you save it.

**Published:**

- the scores, the unseen tiles and their count
- the last play, with its definition (its coordinate as WatchGCG writes
  it, or French with French coordinates on)
- the blanks on the board
- each player's statistics
- a picture of the board (`board.png`, or `.jpg`), looking as it does in
  the app or with a look of its own (Board image settings)

**Every few seconds** (how often is a setting):

- the **analysis file**: the best plays of the sim, pre-endgame or
  endgame running (else of the one shown), with a heading and columns
  whose formats you set for each of the three
- the **results image** (`results.png`): the Engine tab shown, as a table
  of its best plays, in the board image's look; how many plays it shows,
  and whether it shows the plies and the endgame lines, are settings

**Settings ▸ Streaming** also sets each file's name and the format it is
written in, from fields in braces; a file whose name is empty isn't
written. The last play's definition comes from the lexicon's definitions
(its **Defs** badge in Lexicons).

### Keyboard shortcuts

**Help ▸ Keyboard shortcuts** (Ctrl+/) lists every shortcut, and is where
to change them.

- Click a shortcut's key, then press the key you want<!--not-mac-->, with Ctrl or
  Alt (or a function key alone). Backspace leaves the shortcut with no
  key<!--/not-mac--><!--mac-->, with ⌘, ⌃ or ⌥ (or a function key alone). Delete
  leaves the shortcut with no key<!--/mac-->, and Escape keeps the key it had.
- **Default** beside a shortcut puts its first key back, and **Default
  keys** puts every shortcut's back.
- The menus show each item's shortcut beside it.
