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
starts the app. `--help` lists its options. On Linux, WebKit's smooth scrolling is off, and the
app scrolls by the wheel itself (`assets/wheel.js`), applying each frame's
wheel turns at once: wheel turns faster than WebKit's animation piled up,
and a fast scroll went on crawling after the wheel stopped.
`e2e/tests/wheel.spec.js` checks that a fast scroll stops with the wheel.

The window opens maximized (restored, 1440 by 960), its title the game's
file and players, with * while it has changes not saved; on Linux under
Wayland the title bar GTK draws is kept in step too.

The panels start in three columns, whatever the window's size: from the
left the scores over one box with the History and Engine tabs, the board
over the rack, and the unseen tiles over the note. The panels
can be dragged by the grip in their corner (⠿) to another place and resized
by the dividers between them (the rack's panel stays as tall as the rack
and its arrows, whatever its divider is dragged to); Settings ▸ Appearance ▸
Reset layout puts them back, and Settings ▸ Appearance ▸ Hide the notes
hides the Notes panel (shown again, it goes back under the unseen tiles;
dragged by its title, it goes anywhere). Until a divider between columns is dragged, the
columns follow the window: the engine's column first gets the width its
tables need (from its text size, Column spacing, and which sim columns are
shown), then the board's column is as wide as the board is tall, so the
board is as big as the window's height lets it be, and the other columns
share the rest, the history and the unseen tiles up to a comfortable
width, and any more to the engine. A tab (History or Engine) is dragged
by its name: dropped beside a panel it becomes a box of its own there (at a
panel's left or right edge, a new column), and dropped on a box's tabs it
joins them, where the line shows; a box dragged by its grip onto another
box's tabs, or onto the middle of a box of one tab, joins them too. A box
of one tab shows no tab, only its grip. Each box shows the one of its tabs
selected last.
When the window is too narrow for every column
beside the board (about 400
pixels of squares, and for each other column the least its panels need:
360 for the engine, 260 for the history, 200 for the note), the columns
farthest from the board fold into rails at the window's
edges, their panels' names written down them; a name slides its column out
over the board (Escape or a click elsewhere puts it back), and Keep open
unfolds it, making the board smaller, until Fold, or a window wide enough for
it. Each panel has a text size of its own (Settings ▸ History, and
Settings ▸ Appearance for the engine, the score boxes, the note and the
unseen tiles' head), and Ctrl+=, Ctrl+− and Ctrl+0 change the size of the panel
clicked last: on the board, the tiles' letters; on the rack, the whole row (its tiles, their letters and the buttons beside them), up to twice its fitted size. Settings ▸ Appearance ▸ Column spacing sets the space
between the columns of the Moves, Sim, Infer and PEG tables, and Unseen
tiles the size of the unseen tiles' head. The unseen tiles have a panel
of their own, with their total, how many are in the bag, and the vowels,
consonants and blanks among them: in a narrow panel three short lines,
"15 unseen", "8 in bag" and "5 V · 9 C · 1 ?" (the words in full on hover),
and in a panel 420 pixels wide or more, the words in one line. Under it the
tiles run in groups, a letter's tiles close together and the next letter's
a little apart, wrapping as words do, at the largest size that fits the
panel, from 12 to 28 pixels (Settings ▸ Appearance ▸ Unseen tiles' minimum
and maximum size): they grow as the bag empties, and with the panel, and
scroll when even the minimum size doesn't fit. Unseen tiles show as says how: the letters written
out (EEEEEEE), each letter with its count (E 7), or the whole tile set,
the tiles seen greyed out. Hide the unseen tiles (Settings ▸ Appearance,
off at first) takes their panel out of the window, for tracking them
yourself (and a column that held nothing else). The rack has four buttons either side: Start,
Back, Shuffle and Return tiles (which takes back the tiles put down, or
an entered play's, and puts the rack in order, so it
is there with no tiles on the board too), then Type the rack, Random rack, Forward
and End. In a game against MAGPIE the rack is the one dealt, and neither
types nor draws another. With its panel right over or under the board, the rack is
centered on the board's squares, not their row numbers, sliding off their
middle only when the panel has no room to
center it; anywhere else it is centered in its panel. The rack and its
buttons grow to fill the room they have, going to two rows (Start, Back,
Forward and End under the rack) when it is under 700 px wide. The two
score boxes stay side by side however narrow their panel, and fill it once it is resized,
their names and scores growing and shrinking with it. The round ⇄ button
between them swaps the players' names, the moves staying where they are
(not in a game against MAGPIE, which keeps its seats).

Clicking a score sets it to another for a what-if: type a number and press
Enter (Esc keeps the score). A sim, endgame or pre-endgame solve of that
turn then runs for the edited scores, which the box shows with how far it
is from the game's in an amber badge (380 +68), and the game's score
under it (was 312) with a ↺ that puts it back. The
analysis's status strip has a chip with the scores it was made with
(Scores 380 – 355). An edit belongs to its turn, coming back with it, and
lasts while the app runs. It carries on to the player's later turns: each
of them, to the game's end, has their score moved by as much, as do the
history's totals after it (in amber, the game's total in their title),
until another edit of that player's score, which ↺ on a later turn is
too. It changes nothing else: not the game, Analyze
game, the report, the turn's grade or streaming mode's files, and its
results are kept apart from the real ones and not saved to disk, so
putting the score back shows the turn's real analysis again. The Moves
tab's #, Sc and Eq headers and the Sim tab's #, Sc, SEq, W% and BU headers sort
its plays by that column (a second click turns the order round; plays with
no value for it go last), and shift-click and dragging select the plays as
shown. In a game against MAGPIE the plays' rank and equity are hidden. The Moves tab
and inferences don't depend on the score. A sim with edited scores doesn't
use the opening book, whose results are for the game's. Scores can't be
edited in a game against MAGPIE or once the game is over (where an earlier
edit still shows).

Help ▸ Using MAGPIEdx shows the user guide, [USING_MAGPIEDX.md](USING_MAGPIEDX.md),
built into the app: its parts and sections listed on the left, each a
button that goes to it, and its links within it going to their sections
(pulldown-cmark renders it). Help ▸ Keyboard shortcuts lists the
shortcuts, Quackle's where it has one, and sets them: a key's button takes
the next key pressed (with Ctrl or Alt, or an F key; Backspace for none),
a key two shortcuts share is flagged, and Default puts one or all back.
Every default key is a Ctrl key (⌘ on a Mac, but for Ctrl+M,
Ctrl+Shift+M and Ctrl+H, which there are the Control key's, ⌃M, ⌃⇧M and
⌃H, since ⌘M minimizes and ⌘H hides, as in Macondo), keeping Quackle's: Ctrl+M
runs a sim, Ctrl+E an endgame or, with 1 to 7 tiles in the bag, a PEG
solve (with 5 to 7, over the plays that leave at most 1 tile in the bag, as
the command line's peg does), and Ctrl+L an inference, each going to its tab as clicking it does
(↓ then goes to the first play); while that analysis runs, its key pauses
or resumes it, and with Shift (Ctrl+Shift+M, Ctrl+Shift+E, Ctrl+Shift+L)
starts it anew. Ctrl+Y adds +5 to the challenge bonus of the play selected
(the history's play at the cursor when the History was clicked last, else the
play selected in Moves, Sim or Endgame), or with none selected, of the last
play made before the turn shown, and Ctrl+Shift+Y takes 5 off, or under double
challenge, marks and unmarks the lost turn of the
challenger of the last play made. Under a bonus rule, the +5 button beside
the rack (the bonus's points) adds the bonus to the play selected, as Ctrl+Y
does, but with none selected it is greyed out. Ctrl+Z takes back the last change
(undo.rs): the last tile put on the board, else a move committed, a challenge
bonus, a note, a rack typed, a score edited, or a game opened or started in
place of another; up to 50 of them for each tab, but not in a game against
MAGPIE while it is played, nor in one followed on Woogles. Ctrl+C copies the
play selected as the app writes it (13C HAT), or with text selected, the
text. The rack's box, which takes the keyboard after each move, and the move
box leave Ctrl+Y to the game, Ctrl+Z when empty and Ctrl+C with none of
their text selected; Ctrl+Shift+A
analyzes the game shown, as Analyze ▸ Analyze current game does, for the
players it was last asked for; Ctrl+1 to Ctrl+5 show the Moves, Sim,
Infer, Threats and Endgame or PEG tabs; Ctrl+D opens Anagram Search, Ctrl+U
Find a cross-tables game, Ctrl+Shift+Z
turns zen mode on and off, Ctrl+,
Settings and Ctrl+/ the shortcuts; Ctrl+Shift+B and Ctrl+Shift+F go to the first and last
position as Ctrl+Home and Ctrl+End do, and Ctrl+Shift+Enter in the load box
loads the game in a new tab. The top row's menus are Game (New game, then
Save and share, then MAGPIE: Anagram Search…, and on desktop Contribute…, Check for
updates… and Quit), Analyze (Analyze game(s)… on desktop, Analyze all
games in every tab…, Analyze current game, which lists whose moves, Reopen summary for
the last closed and Older summaries for the others), Settings, which opens at
once, and Help. On macOS the menus are in the
menu bar at the top of the screen instead, and the top row starts at Load
(src/menus.rs, src/platform/native_menu.rs): the MAGPIEdx menu has About
MAGPIE, Check for updates…, Settings… (⌘,), the system's
Services, Hide and Show All, and Quit MAGPIEdx; File has the Game menu's
other items; Edit the system's Undo, Redo, Cut, Copy, Paste and
Select All, for text boxes; View Zen mode (checked while on) and Anagram Search…;
Analyze what the top row's has; Window Minimize, Zoom and
Bring All to Front; and Help Using MAGPIEdx
and Keyboard shortcuts. Each item shows its shortcut, but for a key one of
the system's items has (Zen mode's Ctrl+Shift+Z is Redo's ⇧⌘Z), and a
shortcut acts once: the page takes a shortcut's key before the menu bar
sees it, and in a dialog keeps the menu items' keys from it. Settings ▸ Reset puts back as they came whichever of these
are ticked: the settings, the games and tabs (leaving a new game; games
saved to files stay), the analyses kept (reports beside GCG files stay) and,
on desktop, the downloaded lexica; it asks again before it does. Game ▸
Check for updates… (desktop) looks for a newer release, as the app does at
start when Settings ▸ Session says to; its banner's Update now downloads
the installer for this system to Downloads with its progress shown, then
opens it (on Windows, MAGPIE quits so it can install), and What's new
opens the release's notes. Help ▸ About gives the version,
with a link to MAGPIE on GitHub.

There are two tabs, each in a box of its own until dragged together:
History, the game's moves and its analysis; and Engine, the analyses of the
turn shown. Analyze ▸ Analyze current game asks whose moves to
analyze, both players' or one's, and analyzes each of their turns that has
a recorded rack and no analysis kept, each at its own position, and the turns can be
visited meanwhile. A turn's own sim, pre-endgame solve or endgame solve
(one run at the turn, spoilers hidden or not, of the kind and slot Analyze
game would run: a sim at the plies set, a pre-endgame solve by win %)
counts as its analysis if it has the move played, unless Settings ▸
Analysis's Reuse my sims, Reuse my pre-endgame solves or Reuse my endgame
solves is off for its kind; then Analyze game runs its own, which
replaces the turn's. Analyses kept before they were marked as the turn's
own or Analyze game's count as Analyze game's. A game whose every turn has its analysis kept says it
was already fully analyzed. A phony is analyzed as challenged off, whether it was
or stayed on the board, so a phony that stayed on is never graded great
or brilliant: simulated as a pass that showed its tiles, which the opponent's RLAMC searches then deal
the player, or solved as a pass in a pre-endgame or endgame. A sim's
inference is kept with it, so the Infer tab shows it at that turn rather
than inferring again. A turn with tiles in the bag is simulated, with RLAMC
late in the game (at first 15 seconds a sim, and RLAMC with 11 or fewer
tiles in the bag), and one with the bag empty solved; a pre-endgame is
solved exactly with up to 2 tiles in the bag, and simulated with more, as
Settings ▸ Analysis sets (Analysis settings, in the bar, opens it, and
History settings opens Settings ▸ History). While the turn shown is
the one being analyzed, its sim, PEG or endgame runs in the Engine panel as
any analysis does (with a dot on its tab), and Stop there ends that turn's
search: what it found is the turn's analysis, and Analyze game goes on with
the next turn. The other tabs say they wait for it, with Show and Stop
analysis, which stops Analyze game. A turn's challenge bonus and its note
can be changed while Analyze game runs, and it goes on with the game as
changed; a live game's new turns (one followed on Woogles, or played on)
are analyzed as they come, without stopping it.
The board goes to each turn as its analysis starts and the Engine panel
to its tab (behind History, with the two in one box showing History),
for as long as the turn shown is left on the turn analyzed last, or comes
back to the turn being analyzed; with Settings ▸ Analysis ▸ Show each
turn as it is analyzed off, the turn shown stays. Beside
each move in the history a hollow dot marks it waiting, a filled blue dot
while it is analyzed (still, as nothing in the window moves on its own),
then its mark (a turn's grade shows once an analysis of it
has run since the app started: Analyze game or the turn's own, or a report
of the game's analysis, below, beside its file). Moves are
graded on Macondo's scale, against the best move found, as the command
line's `analyze -mistakes true` grades them: optimal under 0.25% win lost
(✓), ?! an inaccuracy (up to 3%), ? a mistake (up to 7%) and
?? a blunder (more). With more than 7 tiles in the bag and the best move
under 0.5% or over 99.5% to win, equity lost grades instead (under 1 point
optimal, then up to 15 and 30 points). In an endgame a move that loses the
result is a blunder; one that keeps it is sized by the points it costs,
on the win % scale converted at 2.26 points a percent to the nearest
point (under 1 optimal, then up to 7 and 16 points, as 0.25%, 3% and 7%;
a report read that sized one otherwise is graded again), so its grade
and its mistake index match its equity lost, or
with Grade endgames on Win or loss is optimal
however many points it costs. An endgame turn's spread lost is its
equity lost (whichever way it is graded), and the result it loses its win
% lost: a win counts 100% and a tie 50%, so a move that turns a win into a
loss loses 100%, and one that keeps the result none. A pre-endgame turn's solve looks only for wins, so its plays have no
equity: it adds only win % lost. A move graded optimal (the best or not) that was 10 or more points behind the
best by plain static equity (score and leave, without PAT or dynamic
leaves; in an endgame, score and going out's bonus) is ! great, and 20 or
more !! brilliant, whether a sim, a pre-endgame solve or an endgame solve
graded it. An endgame move earns a mark only if it loses no spread, and a
pre-endgame move whose solve's best play wins (or loses) all but certainly
only if it loses no spread its solve found. With Size each mistake off,
every mistake is just ? a mistake. Settings ▸ History ▸ Grade marks shows
the marks only for the players Analyze game last analyzed in the game
(analyzed, at first: those it ran for here, else those its report
graded), for both players on every play graded (all), or for neither
(off). A turn whose best move was a bingo
when the move played was no bingo at all is a missed bingo, which its
mark says when pointed at. Pointing at a mark says what was lost
and the best move. Once Analyze game has graded the game (or a report of
it was read), the history's foot has a table across both columns, a
label column and the players side by side (a greyed name and dashes
for one Analyze game skipped): their mistake index (0.2 an inaccuracy,
0.5 a mistake, 1 a blunder), and what their moves lost, in all and a
turn, as the command line's `analyze` reports it: W% lost and Eq lost
(the command line's adjusted equity lost: equity lost, an endgame's
spread lost, or where a sim's move kept more equity than the best but less
win %, the win % it lost at 2.26 points a percent; a pre-endgame's or an
endgame's move never converts win %), and the bingos they missed (turns whose best play was a
bingo, with none played); pointing at a row
says what it is. Under each player's column, the Full analysis row's Open › opens that
player's report on the game in a Summary tab of its own (below).

Under that table, the win % graph tracks the first player's win % after
each turn, from 100% (their name at the top) to 0% (the second player's
name at the bottom), with a dashed line at 50% and the area between the
line and 50% shaded in the colour of whoever leads. The line starts at the
first turn's win % (the first turn analyzed, when it wasn't), joins across
a turn not analyzed (an endgame's, or the other player's when only one was
analyzed), and in a game over ends at its result. A mistake has a dot in its grade's colour, and a hollow dot
marks the best play's win % where it differs. Pointing at a turn lights
its history cell up and says on the graph's Win % line its number, the
move and the win % (the first player's, with their colour's dot after the
second player's move), with its grade for a mistake; a click (or the arrow
keys and Enter, with the graph focused) goes to the turn. With spoilers
hidden, it stops at the turn shown. The Hide at the right of its Win %
heading hides it, leaving the heading with Show, which shows it again;
Settings ▸ Analysis ▸ Win % graph under the history's summary (on) does
the same. A report's graph is shown or hidden apart from it, in its own
place or by Settings ▸ Analysis ▸ Win % graph in reports (on). The
mistakes summary itself is hidden and shown the same way, by its
heading's Hide and Show or Settings ▸ Analysis ▸ Mistakes summary under
the history (on).

Analyze game also writes a report of its analysis: one JSON file per game,
`game.analysis.json` beside `game.gcg` (a game never saved goes to the
app's data folder instead), with each turn analyzed (its rack, kind,
grade, what it lost, whether it missed a bingo, and the best 30 plays
found and the move played) and each player's totals. A report without the
missed-bingo fields, as the command line's are, has them worked out from
its moves. The command line's `analyze` of a directory writes
the same file. Opening a GCG with a report beside it grades its history
from the report, with nothing run. A report names the settings it was made
with; the GUI's and the command line's differ, so each analyzes a game the
other reported on again rather than mixing the two.

Each game is in a tab of its own in the top bar, as a browser's pages are,
named for its players (pointing at it gives the file, the lexicon and the
turn). Game ▸ New game in new tab… (Ctrl+Shift+N) and Open GCG in new tab…
(Ctrl+Shift+O) open one, as do Ctrl+click on Load and the + at the strip's
end, and as New game… does when the game shown has moves not saved, which
stays in its tab; Ctrl+W closes the tab shown (asking first when its game has changes not
saved), and Ctrl+Tab and Ctrl+Shift+Tab go through them (a browser keeps some of these keys
for itself, so on the web New game is Alt+N, in a new tab Alt+Shift+N, closing a tab Alt+W,
the tab before and the next Alt+J and Alt+K, committing the top play Alt+T and reopening a
Summary Alt+Shift+T; the app installed from the browser takes the others too). Two tabs of the same players
are told apart by their files' names, or failing that by a number. Tabs shrink as
there are more of them, then the strip's ⌄ lists the tabs with no room. Going to
another tab pauses a running sim, which Continue carries on on return; any
other analysis stops, keeping what it found. Analyze game goes on in its
own tab. The tabs come back when the app starts again, each game imported
again when its tab is first shown. The tabs shown last (3, Settings ▸
Game tabs whose analyses stay in memory) keep their analyses in memory;
the others' are read back from disk as their turns are shown, a sim's best
30 plays and the move played.

Analyze ▸ Analyze game(s)… (desktop) analyzes GCG files, or every GCG in a folder, one
game at a time, as Analyze game does. Its dialog takes GCG files or a
folder dropped on its drop zone or chosen from it, a path typed (Enter)
or chosen with Choose a folder…, and lists the players the games name, with
how many games each is in: Both players of each game analyzes both; ticking
names analyzes those players' moves only, one or several (both players of a
game between two of them), skipping the games none of them is in. Analyze
all games in every tab… asks the same of the games open in tabs, each as it is
there, saved or not (a game against MAGPIE still being played, and a game with
no moves, are left out). One
game opens in a tab of its own; several open in a run's chip in the tab
strip: its Σ Summary tab, a menu of its games (each with the win % it lost, or
how it stands), and the one of its games shown, inside the chip. Each game's report goes beside its GCG, and a game whose
report was made with the same settings isn't analyzed again. The game being
analyzed is shown as its turn comes, unless you have gone to a tab outside
the run, and the history's bar says which turn and game it is at, with Stop
all games, which ends the whole run; Stop in the Engine panel ends only the
turn's search.
The Summary tab follows the run, as one player's report: the run's
player, or with several players or both of each game analyzed, the one
selected in its Player menu (the one with the most games at first). First their
totals, in a grid under a blue heading band: the mistake index, win % and
equity lost (adjusted, as in the history) and bingos missed, a row for
their average a game (with the count of games) and one for a turn (with
the count of turns; bingos missed as a share of turns), and a Total row
over all the games. Then a row per game, oldest file first (#), with its file, lexicon,
opponent, turns, mistake index, W% and Eq lost in all and per turn, and
bingos missed; a click on any column's heading sorts by it, and a second
click reverses it. A click on a game opens it to its turns, each
with its bag, rack, play, best play (blank when the play was the best),
grade and what it lost, its columns sortable too, and under them the
game's win % graph, as the history has it, taller, both players' turns
(read from the game, or from the report alone while it can't be): pointing
at a turn says beside it whose move it was, the move and its score, the
win % and the grade, and lights its row up, and a click opens a turn of
the player's; its Hide and Show hide and show the graph in every report;
a turn clicked opens to
the board before it with the play made in amber, under it the tiles the
player couldn't see then (those not on the board or their rack, as the
unseen tiles' panel shows them, with how many, how many in the bag, and
their vowels, consonants and blanks), what was lost, and the
analysis's best 10 plays (and the one made): their score (0 for an
exchange or a pass), win % to a hundredth and equity, each
column left-aligned beside the one before it; the play made and the best
have their scores and win % right after them. A play
clicked there shows on the board in green instead (clicked again, the play
made is back) and opens its plies (the sim's average score and bingo
percentage at each), which stay open while other plays are clicked, until
it is clicked again once shown, with Open at this turn ›, which opens the game there,
at its analysis and that turn's rack (reading it from its file again if
its tab was closed, as the board is then). By game and One list choose between a row a game and
every game's turns in one table, with a Game column, so a heading's sort
orders the turns of all of them; All turns and Mistakes only (which opens
every game with a mistake) select the turns listed, and Collapse all
closes every row. Under the table, their biggest mistakes by equity lost,
worst first (its W% lost heading orders them by win % lost instead, and
Eq lost back), then every bingo they missed, in that order, with the
bingo and what it lost, and under those their brilliancies: the 10 optimal plays
that score and leave alone had furthest behind, by static equity, the
most first, marked ! or !! where they were 10 or 20 equity behind, the
rest the plays that came close (a report from before the gap was kept
lists only its brilliancies); the ? by the Brilliancies heading says how
they are found. Each opens its turn in the table. Every play the report
lists has its score after it, but an exchange or a pass none, and a phony
challenged off has its word in amber with a raised amber *, as the
history marks it, and scores 0.
The summary is as wide as Settings ▸ Appearance ▸ Report width (960
pixels at first), centred, and every part of a player's report as wide as
the rest; a table that needs more to show all it holds widens it, and a
window narrower than that scrolls sideways. A table's headings stay at the
top as it scrolls. Copy as text and Copy as CSV copy the
summary (its text with the biggest mistakes, then the bingos missed),
each saying Copied ✓ a moment once it has (as every copy button
does, with no note); Stop stops the run,
and the game being analyzed with it. Names are as the GCGs write them. One
analysis runs at a time, so analyzing in another tab meanwhile interrupts
the turn the run is analyzing. Closing a Summary tab stops its run, and its
games become tabs of their own; Close the summary and its games, in the
run's menu or a right-click on any of its tabs, closes them all at once
(a game with changes not saved stays open, and says so); Analyze ▸
Reopen summary (Ctrl+Shift+T for the one closed last) opens it again, with
its games' tabs still open grouped under it, for the last 8 closed. A
Summary tab isn't kept when the app closes; its games' tabs are.

The Engine tab has a tab for each analysis (Moves, Sim, Infer, Threats,
and Endgame or PEG), each with its own results and its most used settings;
More opens the Settings window (the Settings button in the top row; MAGPIEdx ▸ Settings… in the menu bar on macOS), which
has every setting, a section at a time. The settings most people never need
to change are advanced (`advanced` in src/components/settings.rs;
SETTINGS.md lists them): a section shows them below the Show Advanced button under
its other settings, which stay where they are, for as long as the window is open, or always with Always show
advanced settings, beside the search in the window's head. A search box in its head
shows every setting, of every section, advanced or not, whose name or description has the
words typed (Esc clears it); its Export settings… saves them all to a
file, and Import settings… takes them from one (on another computer, say), keeping
this computer's own: the definitions fetched, the browser's word maps,
Build word maps automatically and the window's graphics. A tab runs its analysis when it is
opened and the position allows it, once a turn: results kept for the turn
show instead, and Rerun (in Sim) or Run again runs it again. For Sim, PEG
Infer and Endgame that is a setting (Sim when the Sim tab opens, Solve when the
PEG tab opens, Infer when the Infer tab opens, Solve when the Endgame tab opens, in their sections of
Settings, all on at first); off, the tab shows only a Sim, Infer or Solve button that
starts it. With the bag empty there is no Sim tab: the endgame solver
takes its place, and Sim's shortcuts solve the endgame. An analysis
keeps running when another tab is shown. A sim that infers first keeps its
inference for the Infer tab, which shows it rather than inferring again,
and a sim run again at the same turn, with other plies, plays or limits,
draws from that inference without inferring (its time limit all the sim's),
also a sim stopped and started again, one after an Infer of the same turn, or
one back at a turn whose sim inferred before (the last 8 inferences are kept);
other inference settings, or an edited rack or score, infer again.
Clicking a tab's title leaves the keyboard on the titles: ← and → show
the tab beside it and ↓ goes to the first play in its list (the tabs'
shortcuts go straight to the plays). One analysis runs at a time: a tab
with nothing in it says why, such as another tab's analysis running (with
Show and Stop it; the tab's own starts once that ends), no rack yet, or
no play before the turn to infer from. Nothing is analyzed once the game
is over. Moves lists the best plays, as
many as Plays says for the tiles in the bag (Settings ▸ Move generation
has a stage for each bag size, 100 plays while the bag holds 50 tiles or
more and 300 after, at first; settings saved with the old default, 300
then 100 from 43 tiles, or with 300 then 100 (or 100 at both) from 50
tiles, move to it; Add a stage adds one), ranked in the # column, with the Move box and Add Move
at its foot: Add Move, or Enter in the Move box or after putting a play on
the board, puts the move in the list (at its rank, if the list didn't have
it) and selects it; only Ctrl+Enter commits it. With the Sim tab shown and a sim
running or its results there, Enter selects the play in the sim's list instead,
or starts the sim again with the play added to its plays, never pruned (or among
the plays selected, in a sim of those alone). A play forming words not
in the lexicon can be added too: a dialog names those words and asks, once for the play and
turn, whether it was challenged off or stayed. One that stayed is a move
like any other, marked `*`; one challenged off is listed below the pass,
tagged "off", with no score and the pass's equity, and sims as a pass whose
tiles the opponent saw (which RLAMC's searches deal them); committed, it is
the play and its withdrawal, one row in the history. Enter on a play in either
list commits it; a play that goes out ends the game, with the other rack
counted, and Ctrl+T commits the top play: the endgame or PEG solve's, else
the sim's, else the move list's. A candidate's score shows on the first square of its word.
Moves' and Sim's settings are small fields under the results
(Plies, Plays, and the time limit in seconds, 0 for none), each kept on
Enter or when left, with Escape putting it back; Method chooses how a
sim works: MC, LAMC or RLAMC. Clear list empties the move list until Generate (Ctrl+G) lists it
again. Filter, beside More in Moves, Sim and Endgame or PEG, or Ctrl+H
(⌃H on a Mac, where ⌘H hides the app),
opens a box over the list, hidden until then, that keeps the plays its
text names, in the grammar of the command line's `shmoves`: a square, 8D
(or D8), the plays that start there, either way; a word, ZO, the plays
whose letters, those played through included and a blank as its letter,
start with it; a square and a word, 4K OY, both; a minus, -, the
exchanges and passes, and - OO the exchanges whose tiles start OO; a
number, 5, the first plays of the list as shown. Under the box a line says what it keeps
("Plays starting on 4K, whose letters start OY"), or why the text can't be
read (the box red and the list whole), and beside it how many plays it
keeps of how many; a filter that keeps none says so. It filters the tab
shown, and its key from Infer or Threats goes to Moves; ↓ or Enter goes to
the first play kept, and Escape, or Clear, empties the box and hides it.
In Moves, Sim, Endgame and PEG, a click selects a play, Ctrl+click
selects more, and Shift+click or a drag selects a run; a click on a play
whose plies, line or draws are open closes them and unselects it at once,
whichever play was selected before. A bar above the status
then says how many are selected ("2 selected") and offers what can be done with them, as a right-click does: with one
play selected, Commit; in Moves, Endgame and PEG, Sim (a new sim of just
those plays) and Clear, and in Moves and Sim Remove (or Delete; a play
removed from a running sim stays out of its results); only the move
list gives a play a challenge bonus: under a
bonus rule, the play selected has a faint +5 beside it, as in the history,
which a click adds; and with one play selected, right-clicking it opens a menu headed
by Challenge bonus, − +5 +; it stays open while it changes, and it sets
the bonus the play is committed with (the − and + keys step it too). A
turn lost to a double challenge is recorded after the play is made, in the
history. With
the bag empty, Endgame takes Sim's place and solves the endgame over just
the plays selected; with 1 to 4 tiles in the bag, PEG beside Sim solves the
pre-endgame over just them, and with 5 to 7, over just them when each
leaves 4 or fewer in the bag.
The Sim tab's plays are the move list's, simmed, in the order of the sim's
own ranking, blended utility: a weighted mix of a play's win % and its
spread, the spread passed through a sigmoid (Settings ▸ Simulation ▸
Blended utility: win % weight, spread weight and spread scale; 1, 0.5 and
100 points at first, as the command line's -uwin, -uspread and
-uspreadscale; a spread weight of 0 ranks by win % alone). Settings ▸
Simulation ▸ Order the plays by orders them by win % or sim equity instead,
and BU in Settings ▸ Simulation ▸ Columns shown (off at first) adds
it as a column, a percentage. Columns shown has every
column of the Sim list but the play's: It, and each ply's score (PnS)
and bingo chance (PnB), which it hides apart, among them; Val, PAT, Raw and
Eq are hidden at first. Eq is the same in both lists: the equity before any
sim, raw equity (Raw: the score and the leave's own value) with PAT and pool
shift, and pointing at one shows how it adds up. SEq, in the Sim list, is the
sim's own, empty until the play has results. The Moves list has a Columns shown
of its own, in Settings ▸ Move generation, with all but Raw shown. A heading
dragged (assets/column-drag.js) or its right-click menu moves a column of
the Moves and Sim lists, which share one order, or hides it; Columns shown
shows it again (src/play_columns.rs). A sim's figures show their ± margins
of error with Settings ▸ Simulation ▸ Show the ± margins, off at first.
Under the Sim tab, the plays picked have a bar whose Sim to button
sims the plays selected on to the iterations a play Settings ▸ Simulation
▸ Sim selected plays to says (10,000), taking them in turn; when one of
them has that many already, the button offers the least multiple of it past
the most any has (Sim to 20k, Sim to 30k, …). Settings saved when the
default was 1000 and still at 1000 move to 10,000. Clicking the Moves, Sim, Endgame or PEG tab puts the keyboard in
its list: ↓ goes to the first play, then ↑ and ↓ move through the list.
On desktop, a sim of a position the lexicon's opening book has (a game's
first move) shows the results simulated ahead of time when the book is
downloaded (Book, in Lexicons) and was made for the game's lexicon, board
and rules (Settings ▸ Lookup tables ▸ Use opening books, on at first). Its
status strip then has Simulate instead, which runs a sim of the position as
any other (the command line's `-sbook false`); a sim of selected plays never
uses the book.
A sim's table shows each play's iterations (Settings ▸ Simulation
can hide them), and two columns for each of its first plies (Plies shown,
under the table: 2 at first, 0 for none): the mean score and bingo
chance of whoever moves then (the bingo chance to a tenth of a percent). Settings ▸ Simulation ▸
Plies' statistics shows every ply under the play clicked instead, on a darker band across the table, in a grid of a column a ply, each as wide, so
the plies line up from play to play, with their decimal points in a
column; several plays' plies can be open at once, and choosing the play
shown again closes its own. A ply's heading, P1, P2, …, is in the color of
the player who moves then, in the grid and in the table's headings. The columns' headings are short (Sc, Lv, Val, PAT, Eq, SEq,
W%, It, P1S, P1B, ...); pointing at one gives its full name, as Ply 1
average score. A small dot before a play marks the move played. A play
with bonuses has a green +5 badge beside it, and its score and equity count
them; a sim plays it as if it scored that much more, and a sim run before
its bonuses changed runs again when the Sim tab is opened (or its Sim
pressed). Clicking a move in
the History tab goes to the position it was played from, with its rack and
every analysis kept for it (each tab's, kept by position and rack, so a
rack typed at the turn to play is kept too). A play's rack shows on
pointing at it, or on a line under it with Settings ▸ Appearance ▸ Racks
under the plays in the history. In the history, ↓ or → goes
to the next move and ↑ or ← to the one before; in the box the rack is
typed in, ← and → do the same. The box takes at most 7 tiles (a bracketed
tile counts as one; more typed are left off, with a note that a rack
cannot hold more), only the lexicon's letters and ? or . for a blank,
and a blank on the rack is an empty tile. ↓ in the box goes to the first
play of the Engine tab shown, as from the tab's name. A tile with none left unseen
isn't taken: the rack stays as it was, and a note says which letter ran
out. After a new game or a move the
keyboard goes to the box, when the rack is still to be typed. Clicking a
square on the board and typing puts a play down from there, a letter
taking its own tile, or the blank when the rack has none of it; Shift
with a letter takes the blank as that letter, when the rack has a blank,
and its own tile otherwise; Space moves
the arrow on a square, leaving it empty; Backspace takes
back the last tile, and with none put down moves the start back a square,
over any tiles already played. The New game
dialog starts in the first player's name, with the last game's players
swapped, so the one who went second goes first; the new game comes to the
front, from a Summary tab too. Zen mode (Settings ▸ Zen mode, or Ctrl+Shift+Z) shows only the board, the rack and the
scores, in one column, with no menus, tabs, analysis or other panels; Leave zen in
its corner, or Ctrl+Shift+Z again, brings them all back as they were. There
Enter on the board plays the move put down at once, as Ctrl+Enter does,
since no Moves list shows. Settings ▸ Zen mode has what zen shows:
the scores, the clocks, the tiles in the bag and the last move lit (on at first),
and the board's labels and the unseen tiles (off), and Zen in games against
MAGPIE (off), which starts each game against MAGPIE in zen.
In a game against MAGPIE (Opponent: MAGPIE),
MAGPIE's play chooser makes its moves, as MAGPIE's autoplay does: the
opening book's play, a sim, the pre-endgame solved with 4 tiles or fewer in
the bag, and the endgame. It decides how each searches by itself, but for
what Settings ▸ Analysis ▸ Playing against MAGPIE sets on or off (inferring
your rack, the belief network, the opening book, RLAMC). Untimed, each search takes as long as Analyze game searches a
turn (Settings ▸ Analysis), or as MAGPIE's own search settings say
(Settings ▸ Analysis ▸ Playing against MAGPIE). Timed (New game's
Clocks, or Settings ▸ Analysis ▸ Playing against MAGPIE ▸ Play on clocks,
off at first) each player has 25 minutes (Start time, half a minute at
the least), or MAGPIE a time of its own with MAGPIE starts with a
different time ticked (off at first; MAGPIE's start time starts as yours,
and after that neither changes the other), and any
Increment, seconds added after each of their moves, shown under their
score and running on their turn, and MAGPIE budgets each move's time
from its own; a player over their time loses 10 points for each minute,
or part of one, over (or for each second), as a time penalty at the
game's end, shown on their last turn in the history as a chip (−30 time)
counted in its score (Game ▸ Overtime penalties…, or a right-click on a turn
in the history, sets the points for any other finished game); and 10 minutes over loses the game there (with 0,
a clock that reaches 0:00 loses). New game sets these, as Settings does.
A game lost on time ends with a row across the history (Ann lost on
time, −10:00 on the clock), and its score cards say Winner and Lost on
time whatever the scores; a finished game's cards keep its clocks as
they stopped. With Allow user phonies (on at first; not under the
void rule, which refuses phonies) nothing says a play of yours is a
phony, not the Moves tab either: MAGPIE decides whether to challenge it,
as its play chooser judges, knowing only the tiles you played, and lets
it stand when that is worth more to it (up to 5 seconds, or 2 on its clock, less when the answer is clear,
a wait that can give a phony away: a valid play goes in at once);
off, it challenges every phony. Its
sim's time limit covers inferring your rack too. The Engine panel's MAGPIE
tab shows its search and its clock ("4.2s of up to 10s"), and how it chose
its last move, and its Play now stops it early: MAGPIE plays the best play it
has found so far. Stop playing, in the bar at the history's foot,
ends the game against MAGPIE where it stands, once you agree: it is then
a game like any other, to analyze, edit or carry on yourself, with
MAGPIE's racks shown, and MAGPIE doesn't play in it again. Game ▸ Save GCG (Ctrl+S)
writes over the file the game was saved to, and Save GCG as… (Ctrl+Shift+S)
asks for a new one. The window's title names the game's file and the players, "club.gcg - Ann
vs. Bob" ("Ann vs. Bob" before it is saved to a file), with a * after it
while the game has moves not yet saved. In the History
tab, right-clicking a play opens what its challenge cost under the
game's rule: Challenge bonus for the player, − +5 +, under a bonus rule, and under
double challenge an action that records the other player's lost turn,
or takes it back, on any play of tiles: the lost turn is a pass right after the play, so on a play with
moves after it (and no pass answering it) it asks first, and those moves
are deleted. The pass takes the challenger's rack for that turn, as
recorded or typed there. It stays open while they change; a click
elsewhere or Esc closes it. Pointing at the turn shown (a play already
selected, so that a click meant to go to a turn adds nothing) shows the
rule's chip: +5 under a bonus rule, which adds one bonus, and under double
challenge ✗ turn, on a turn after the other player's play of tiles, which
marks that turn lost to challenging the play: a pass in place of the move
made there, which with the moves after it is deleted once you agree (a
pass is just marked), and on the turn to play after the last play made,
the turn that is lost; + on the turn shown marks it lost, and − on a lost
turn takes it back. In the history a chip or a play's +5 badge never changes
its row's height (the play is cut short instead, when the row is too
narrow); in the plays' tables the badge stays beside the play, the
column widening. The challenge rule is the default for
the lexicon unless one is selected (New game, or Settings ▸ History): double
challenge for NWL and TWL, the challenge bonus for the rest; void is the
other choice. It is the rule of new games, and the only one whose
challenge costs are offered; a game against MAGPIE keeps its rule, which MAGPIE plays by,
and has neither. The bonus's size is a setting of its own; a bonus of 0
leaves plays without one. A turn lost to challenging a play is a pass with
Macondo's `#note #unsuccessful-challenge` in the GCG (after the play's
`(challenge)` line when it has a bonus too), shown in the history
in the challenger's column as a red ✗ turn, a mark only (a click on it
goes to the turn); the play's right-click takes it back: a lost
turn the game ends on so far goes whole, its pass with it (its rack kept
for the turn to play), while one with moves after it stays a pass.
Recording it takes the rack typed for that turn (or the one recorded
there), so type the rack before recording the lost turn. A play that
goes out ends the game, so challenging it costs no turn: no pass is
recorded, and its chip isn't offered. The
Notes panel, under the unseen tiles, keeps a note on
the move made from the position shown in the game's GCG, saved as it is
typed. At the end of a game not over, that move is yet to be made: the note
waits for it, kept with the tab, and is recorded as it is committed. Once
the game is over the note is the last move's. In a note (and in the notes
of a game against MAGPIE), `$3` and Tab write the play numbered 3 in the list on
screen (13C HAT; with its score, 13C HAT 24, when
Settings ▸ Appearance ▸ Scores with $3 in notes is on, off at first). A play and its withdrawal or challenge bonus, two lines in the GCG,
share one note: the play's, or the next line's when the play has none.
In a game against MAGPIE the panel's Notes are for the game instead, for
anything you want to keep track of; they stay with the game (and its
tab) but not in its GCG. Its + adds the play on the board, with its
score, on a line of its own (tiles played through in parentheses, 7H
Q(I)), or the rack when no play is on the board. Hide the plays'
scores in the Moves tab (Settings ▸ Analysis ▸ Playing against MAGPIE,
off at first) leaves the plays you list there without their scores; the
bubble on the board has its own setting. Pointing at a
history move with a note shows the note, not the move's rack. With no moves, as for a position opened from a CGP, the History tab
says so instead. Settings ▸ History has what the history shows: each play's
score and the running totals (on at first), the racks under the plays
(off), Show MAGPIE's racks in games against it (off: in a game against
MAGPIE its racks stay hidden, as across a board), and Hide upcoming moves, which hides the moves after the position
shown. The score, the total and a challenge bonus's chips go beside the
play, or, in a history too narrow for both (a panel under about 460px
wide, at its text size), on a line under the play and its rack. A move's grade from Analyze game (!!, ?, ...) goes before it; a
play that formed a phony has its word in amber with a raised amber *, whether it
stayed on or was challenged off (its title names the phony words); a phony
challenged off is also followed by a red ✕, with — for its score. A pass is a
filled grey "pass" badge. A move with a note has a bubble beside it that shows the note when
pointed at, and the two players can't share a name; the
crossing arrows beside the rack (Ctrl+Shift+R) draw a random rack from the tiles not on the
board (and with Settings ▸ Game ▸ Draw a random rack after each
commit on, each commit draws the next player's, when the record has none:
what they kept from their last move, when the record has the rack they
played it from, and random tiles for the rest; neither draw takes the tiles
the opponent is known to hold from a phony they took back),
and the pencil (Ctrl+R) opens the box to type the rack in,
its letters selected. Load, in the top row right of Help (first in it on macOS), loads the game in the box beside it (or Enter there) as the
command line's `load` does, from a cross-tables or Woogles game's id or
link (a cross-tables game page's link, cross-tables.com/annotated/N, opens at
its #N: after the game's first N events, as the page counts them), the URL of any GCG file (in the browser, from a site that lets other
sites read its files), or a GCG or CGP file's path (desktop only); a CGP pasted there opens that position, and a MAGPIE share link the position or game it shares. A game it downloads is looked up as it is typed or pasted, 400 ms after the typing pauses (game_preview.rs): the box downloads its GCG as Load would, and for a cross-tables game its details from cross-tables' API (api.cross-tables.com/annotated.php, which any site may read), or for a Woogles game Woogles' GetMetadata (platform/woogles.rs: the players' ratings, the tournament or league and round, the day, and whether it's still being played), and shows under the box the players, the event, round and date when they're known, the lexicon and the score. Enter, Load or a click on it opens that download, or waits for it when it hasn't finished, rather than downloading the game again; a lookup the text has moved on from is dropped, and no game found says so quietly there. A Woogles link's ?turn=N opens at the start of the game's Nth turn as liwords counts turns (gameEventsToTurns: a player's events in a row, but a time or end-rack penalty its own), as a cross-tables page's #N opens after its first N events. cross-tables lets any site's pages read its games and Woogles lets none, so in the browser Woogles' two calls (GetGCG and GetMetadata) go to MAGPIEdx's own address, whose CloudFront passes them on to woogles.io (birdtest's infra/magpiedx). Where nothing passes them on, as with a local build's server, the error says to download the game's GCG from Woogles instead. A file or paste of several CGPs, one a line (in the Load box as a file's path, or in Game ▸ Open GCG…), lists them to choose one. Errors, warnings and notes show in a box in the middle
of the window, one at a time, until closed (OK, Enter or Escape), and the
keyboard then goes back where it was. The Settings window's RLAMC section has
every RLAMC setting, a column per level of search; Settings ▸ Simulation ▸
Sim method has the default, MC, LAMC or RLAMC, and the method sims change to with
a number of tiles or fewer in the bag (11 at first). The Sim tab's Method shows the
one for the turn and picks another in its place, not saved, until the settings
give a different one (Settings::sim_method_at). RLAMC turns on both the engine's `-lamc` and `-rlamc`. Analyze game
has its own (Settings ▸ Analysis), and MAGPIE's play chooses between MC and
LAMC by itself. [SETTINGS.md](SETTINGS.md) lists every MAGPIE setting and where the GUI
has it.

The Endgame tab lists as many lines as Lines shown asks for, while the
solver runs as well as once it is done. Before each play is
its result for the player to move, W, T or L in the color of a win, tie or
loss: in a part-lit ring while the search may still change it, in a dotted
ring while the solve is paused, in a dotted square when the solve stopped
before solving it, and filled in once solved (to the end of the game or to
the depth limit); a dot between it and the play marks the move played. Each
line gives its first move's score, the spread at the end of the line and
the value (the spread the player to move gains), both for the player to
move; the depth of the search that valued it, which grows as the search
goes deeper; with Settings ▸ Endgame and PEG ▸ Line column on (off at first), then
the line's moves a column each, and the rack points of whoever goes out. Choosing a play opens its line under it, a row a move
with its score, the spread after it and the value through it, and a row
for the tiles left on the rack of whoever didn't go out, with the points
they give and the line's final spread and value; several can be open at
once, choosing the play again closes it, and choosing a move shows the
board through it, its tiles in its players' colors and each move's score
on the first square of its word. A value the running search may still change is muted; once the
best line is found, the solver solves the others one by one, and the
status line counts them. Its time leaves out the time paused. In Sim,
Endgame, PEG and Infer the status line is a strip under the plays (and
under the selected plays' bar, when plays are selected) whose dot says
what the analysis is doing by its color alone, the words on pointing at
it: blue while it starts or infers first, green running, amber paused,
grey finished, a grey ring stopped, red failed. While it has nothing to
list yet (a sim inferring the opponent's rack first, an endgame or PEG
starting), the panel says what it is doing where its results go. The
strip is its own progress
meter: it fills toward the time limit (for a sim, from the end of its
inference, or from its start with nothing to infer, as at the game's first
move, which the limit doesn't count unless Settings ▸ Simulation ▸
Count the inference in the time limit is on), or a sim's iteration limit, a step
at each redraw, stays plain with an accent edge at its left while an
analysis with no limit runs, and turns green once it ends, with Pause and
Stop, or Rerun, at its right. A sim's win %, equity, and each ply's score
and bingo % have a ± margin beside them, muted: the half-width of a
confidence interval from the play's rollouts, at 95% unless Settings ▸
Simulation ▸ Confidence of the ± margins says another; Show the ± margins
off leaves them out. Its figures are chips, the number bright and
the unit muted: a sim's plies, its iterations shortened (163k; the exact
count on pointing at it), its time and its speed (iterations a second); in
a narrow Engine panel the units are shortened (5 pl). Nothing in
the window moves on its own while an analysis runs (no sweeps or
spinners): on Linux every frame of an animation repaints the whole window,
which made the window slow to answer. The PEG tab
groups its plays by how deep each is solved, with a heading for each
depth; its columns sort when their names are chosen, and each play shows
its wins, ties and losses (and its mean spread, once the solve has one).
It lists every play the solve has scored, ranked by win %. While the
status line's Ignore spread chip (Settings ▸ Pre-endgame ▸ Ignore spread)
is on, as at first, the solve looks only for wins; off, it solves every
draw out in full for its exact spread, and the plays' mean spreads break
their ties in win %: in a game far from close, where every play wins or
loses, that finds the play that keeps the spread best.
The status line gives the stage with the plays it has solved, of its
plays ("stage 2: 5 of 16 plays"), and the depth. The first stage ranks
every play, and each after it solves the best of the stage before a ply
deeper, so the count starts again at each stage, often with fewer plays. While a
solve runs, an In progress table above the ranking shows what it is
working on (its heading folds it, and it stays folded until opened). A
play solved alone, as the first play is, and every play is with Ignore
spread off, has a row for each of its draws: the tiles drawn (-/W for a
pass's or an exchange's draw, which leaves W in the bag), won, tied or
lost (or how many of each) once solved, solving or waiting, the draw's own
time, its mean spread, and for the draw being solved, the endgame's depth
and the first plays searched at it of all (nested for a draw that leaves
tiles in the bag). Its heading has the play, how long it has been solved
for and its draws done. Plays solved at once have a row each, longest
first: the draws done, the time, and the draw being solved with its depth
and first plays searched. Choosing
a PEG play opens its draws under it, and choosing it again closes them,
in the Endgame tab's columns: a filled W, T or L where the draw's spread is exact (its
endgame solved to the game's end) and ≈ where it is not (searched only a
few moves deep, or solved out of time), the tiles drawn (/ between draws,
letters together drawn in any order), W, how many of the possible draws
go that way of how many (and the share), the other player's reply and its
score where the line is the draw's best (L1 JA(D)E 40), the spread the
line ends with (or the result, win, tie or loss), its value (the spread
less the spread the draw's endgame starts at) and the depth that valued
it (end for the game's end). A solve that looked only for wins (Ignore
spread) proves each draw's result and nothing more: its endgames search
a window around a tie, so the number they end on is only a bound, and
their line isn't play (every move of the losing side fails low, so the
one kept is any, and the winning side's is the first that proves the
win, not the best). Its draws show only their result, with no line, and
its plays no mean spread. A solve for spreads whose endgames stop short
of the game's end (Pre-endgame depth, 3 moves at first) values the
positions where they stop by playing them out: its draws show its
spreads (≈), which can differ from the exact ones, and no line. Opening
such a draw solves its endgame exactly, from the position after the play
and the draw (the engine gives it with each draw), apart from the solve,
whose results stay, for up to 10 seconds: Solving… while it runs, then
the draw's row takes the line's reply, score, spread (dotted underline),
value and depth, with ✓ once it
finished. A solve out of time says its line isn't proven, and one that
fails says why, with Try again. Each draw is solved once: the app keeps
what it found, by lexicon and position, until it quits. A draw that
leaves tiles in the bag has no endgame of its own, and shows only its
result or spread. With Ignore spread off and the depth at the game's
end, the solve's own lines are the draws' best, and show as they are,
unless the search's line stopped short of the game's end, when the draw
is solved when opened too. The board shows a line's moves with their
scores in bubbles, as it does an endgame line's. Clicking a draw opens
the rest of its line under it (any number open at once), a move a row as
an endgame line's: who makes it, its number in the line and the move,
its score, and the spread and value after it, then a row for the tiles
left on a rack at the end and what they count; a move shows the board
through it when chosen. The best 8 draws
show first, and Show all shows the rest. The engine keeps only its last
solve's draws, so the app keeps the draws of the best 40 plays of each
solve as it finishes (Analyze game's and the tab's own, the last 48 solves,
until the app quits), and a turn solved before shows them from there.
Results kept from an earlier run of the app have no draws until the solve
runs again, and a play cut short has none. A line that ends with both
players passing says the game ends there: the position would only repeat,
so the solver scores it as six scoreless turns end a game, each player
losing their rack's value.

A sim keeps its plays' heat maps (Settings ▸ Simulation ▸ Keep heat maps,
about 2% of its speed), Analyze game's too: the heat maps of the 10 best
plays of each of its last 48 sim turns stay, to step back to (the engine
keeps only its last sim's). The Heat map switch, on at first, under the Sim tab's plays
with its other settings, colors the board where the selected play's
rollouts put tiles, on a ramp from a low color (olive yellow at first) for the
squares they seldom did to a high one (red) for the one they did most,
laid over the square's own color at 75% (premium squares stay filled
under it at first, a shade apart, unless set to go plain and unlabelled
under it), and a shown bonus label stays as it is, in black or white to
read on it. Ply says which turn after the
play (1, the reply), and Bingos only counts only the bingos played at
that ply, not every move, and Percentages (off at first) writes each colored
square's share of the rollouts on it, in place of its bonus label. Settings ▸ Simulation has the
ramp's two colors, and the heat map's settings give
the hottest square's share of the rollouts at that ply. The Infer tab heads its inference with the move inferred as the history
writes it, "13C FEE · 26" (exch 3 for an exchange), and how many racks
were found that it could have come from, "14,950 racks found". Its Letters kept table gives each letter the chance it was kept, the chance for a random draw, and a Diff column, the chance kept less a
random draw's, and its headings sort it by their column; choosing the
column sorted by turns its order around. The Threats tab lists the
opponent's highest-scoring plays from the tiles the player to move can't
see, as many as Threats shown says (30 at first, under the tab or in
Settings ▸ Move generation), each shown on the board in the opponent's
color. Once the game is over (a player went out with the bag
empty), the Engine tabs say so, and who went out, instead of analyzing
the last position. Settings ▸
Session ▸ Threads sets how many threads the engine uses, and Redraw a
running analysis how often a running analysis redraws its plays and status
(every 500 ms at first; the engine reports every 200 ms). On Linux the
window draws with the graphics card, natively on Wayland; Settings ▸
Session ▸ Compatible graphics draws it in software instead, as through
XWayland, for a card that shows it wrongly (on from the next start, and
always with NVIDIA's own driver). The rack's tiles can be dragged into another order (a tile
takes the place of the tile whose middle it is dragged past, as a tile
dragged just left of its neighbour swaps with it),
or moved with Ctrl+← and Ctrl+→ (⌘ on a Mac). Ctrl+J shuffles them and Ctrl+K sorts them,
in the order Settings ▸ Appearance ▸ Rack order gives (alphabetical at
first; or vowels, or consonants, first, each alphabetical), with blanks
last or first as Blanks on the rack says. A new rack shows in that order;
one shuffled, sorted or dragged keeps its order until the rack changes.
Clicking rack tiles picks them, in the order clicked: each
square clicked then takes the next, and the ⇄ button that takes Type the
rack's place while tiles are picked (Ctrl+X) puts their exchange in
the Moves list; its tooltip says what the exchange keeps, and with fewer
than 7 tiles in the bag it is dimmed and says why. The move box takes an
exchange as ex IUV or -IUV. On a focused rack tile, a letter picks a tile of it, one
more each time until all are picked, and then none (I, I, I on two Is
picks one, both, then neither); Space the tile itself, Backspace lets go of the last picked, Escape of all, and
Enter exchanges them; Ctrl+X with none picked focuses the rack. Settings ▸
Appearance sets how empty premium squares look (filled with their bonuses'
colors at first; filled but plain, as the other squares, and unlabelled
while the heat map shows; or always plain) and whether they
say TW, DW, TL and DL, whether the board's rows are labeled with letters and
its columns with numbers (Label rows with letters and columns with numbers;
off, rows are numbered and columns lettered, and either way moves keep
their usual coordinates, 8D across and D8 down), how tiles look (flat at first, or raised), their color, letters'
color, border (none at first) and letter size, the rack's size, and how a
blank on the board shows: its letter's case and color, and its mark, a
inset square at first, or a thin circle, none (the color only), a tinted
disc or a tinted tile, in the Blank mark color (dark red at first), apart from the Blank letters'
color (with the square or a tinted tile, the tiles' letters' until chosen), and for the square or circle, how thick its line is. Colors of your own: the accent, blue at first, of every
outline, tab, button and link; and each player's color, blue and green at
first, which fills their tiles in an endgame line or a threat (as a light
tint), and the tiles of a play not yet made, selected or being placed, for
the player to move; marks who played each tile; and tints the score box of the player
to move. Each has Default, and Default colors puts them all back. The
unseen tiles list the letters in order, then the blanks (or the blanks
first, with Blanks first in the unseen tiles), in a font of your choice. A finished game lights the winner's score box, with Winner
on a tab hanging from its top band, and leaves the loser's unlit, with Lost by and
the spread there (a tie lights both).

On desktop, Game ▸ Follow Woogles game… follows a woogles.io game, from its
link or from the lobby's list (the highest combined rating first), turn by turn. The Live chip at the left of the status bar
shows it, offers the new turns when you have gone back, and × stops it.
Follow the top game follows the game being played whose players' ratings
add up to the most, in the lexicon Top game in names (any lexicon at
first), and with Keep following the top game ticked (off at first) a game
that ends gives way at once to the top game being played then, and so on,
"· top game" in the Live chip ("· then top game" while the game followed is
one you picked, not the top game); a game that can't be followed (one in a
lexicon not installed, say) is passed over for the next, and with no other
game being played the lobby is read again every 30 seconds. A game
followed is shown in a tab of its own, brought to the front from any other
tab or Summary tab's report: the tab of the game followed before, or an
empty one, else a new one, so a game of your own, one against MAGPIE or one
Analyze game is going through keeps its tab.
Settings ▸ Streaming has a switch that turns
it on, for streams, once an output folder is named (clearing the folder
turns it off); a Streaming chip at the left of the status bar says
so, and opens these settings. While it is on, the files below are written in the
output folder each time the game is saved (where you save it; no other
GCG is written), as its Publish switches say, any of them on together:
After each save (on at first), After each commit, and After setting a
rack: typing the rack of the turn to play (once the rack's box is left)
publishes the game in the app, with the rack after it as a #rack line, so the unseen tiles leave
the rack out (the rack is in the files whenever the game they show ends
at that turn). The files:
the scores, unseen tiles and their
count, the last play with its definition (from the game's lexicon's
definitions, from its Defs badge in Lexicons), the blanks, the players'
statistics and a picture of the board (board.png at first; a name ending
.jpg saves a JPEG). The picture looks as the board does in the app, or has
a look of its own, set under Board image. Every few seconds (2 at first)
the analysis file gets what the engine is working on: the best plays of
the sim, pre-endgame or endgame running, else of the one shown, in
columns whose formats Settings ▸ Streaming ▸ Analysis sets for each of
the three: a heading, rank, play, score, win %, equity, iterations, record,
spread, value and the endgame's line, each written from fields in braces,
and left out when its format is empty. As often, the results image
(results.png at first, in the board image's theme) pictures the Engine
tab shown, Moves, Threats, Sim or Solve: its best plays as a table, as
many as Settings ▸ Streaming ▸ Results image says (5 at first), with a
sim's mean score, or score and bingo %, at each ply under each play if
asked, and the endgame plays' lines and the pre-endgame's best play's
draws unless turned off; with nothing to show (or the scores edited) it
is a blank strip. Settings ▸ Board layouts (`src/board_layouts.rs`) makes
and changes the boards games are played on: each square plain, a double,
triple or quadruple letter or word, or a brick, and which is the start.
The engine keeps them as layout files (`layouts` in the first data folder,
which the command line's `-bdn` reads too), and in a browser the app keeps
them and hands them to the engine as it starts. New game… picks one. A
game's GCG names its layout, and the engine sends that board with the game,
which the board, its picture and the kept analyses go by. The Lexicons window
lists the lexica by language, the newest editions first and the older ones
after them. The round button by a downloaded lexicon's name chooses the
default lexicon, the one new games use, and games and positions
opened without a lexicon of their own; the default's row says Default, and
Settings ▸ Game names it, with Change in Lexicons…. A lexicon not yet downloaded has its download
button and size; a downloaded one has three badges: Word map, Book and
Defs. A badge is green when its file is there, a dashed button
that builds, downloads or imports it when not, amber when out of date,
and filled as it builds or downloads, with × to stop that. The lexica,
which edition of each list is the newest, their files and their books are
those of MAGPIE-DATA's latest data release (github.com/jvc56/MAGPIE-DATA
releases), whose manifest the desktop app reads at startup at most once a
day and when Settings ▸ Lexicons opens at most once an hour, keeping the last one in
its data folder (until then it goes by the one it was built with). A new
edition shows as soon as a release lists it, with its download button. A
downloaded lexicon whose files a later release changed has an amber
↻ Update, which downloads only the files that changed, nothing being
downloaded before you click; a game already open in it uses the new files
once MAGPIEdx restarts. A changed opening book has ↻ Book, which downloads
the new one in its place. The web app reads the manifest of the data its
site serves, so it has a new release's lexica once the site is deployed
again. The ⋯ at a
row's end lists the lexicon's files in your data folder with their sizes,
each with Delete and the space it frees: word map, opening book,
definitions; what came with MAGPIE isn't listed, since it
stays. The engine lets go of a file before it is deleted, so its space
comes back at once. Under them, Delete all of these (and with them the
lexicon itself, when you downloaded it) takes a second click to confirm,
and is off for a downloaded lexicon the game shown is in. On the web only
definitions can be deleted. On desktop, Settings ▸ Lookup tables ▸ Use
word maps (on at first) uses a lexicon's word map whenever it is built.
Build word maps automatically (on at first, but off on a phone or tablet)
builds a lexicon's word map when a game is started, opened or switched to
in it and it has none or one out of date, with a note saying so: move generation and sims run about
3 times as fast, for about 50 to 520 MB of disk per lexicon (180 MB for
CSW24), and how to delete a word map (the ⋯ menu at the end of its row in
Lexicons). The note shows in the bottom corner, over nothing, so the app
is used as before while it builds, and ✕ closes it (the build goes on);
its bar shows how far the build has come and how long it has taken, with
Stop, then how long it took. Other messages open a box over the app until
OK. Until it's built, analysis
runs without it (on the web, it waits).
Downloading a lexicon builds none. A word map deleted is built again the
next time a game in its lexicon starts or opens; turn the setting off to
keep it deleted. A build stopped with Stop, or that failed, is tried again
the next time a game begins in its lexicon; a game that begins while
another build runs has its lexicon's built after it. In a browser, Use word maps is on at first but on
a phone or tablet, and builds and uses them for English lexica. Import a word list… builds a lexicon from a text file of a
word a line (anything after a line's first word is left out): it is given
a name, a language, and the lexicon of that language whose leaves it plays
with, and then has a row like any lexicon's, to build its word map. On
desktop CSW24, NWL23 and WOW24 come with
definitions: MAGPIE-DATA's (its defs folder, github.com/jvc56/MAGPIE-DATA;
about 18, 11 and 10 MB) download by themselves, once, when MAGPIE first
finds the lexicon (tried again at the next start if it couldn't). An older
CSW edition takes CSW24's, and an older NWL or a TWL takes NWL23's, from
+ Defs. Deleted, they stay deleted, and such a lexicon without definitions
has + Defs, which offers to download them or use a file of your own; the
row's ⋯ has Download the latest definitions to take corrections, and Use
your own definitions file…. A word's lexical symbols in a file (ZAX#,
ABOx) aren't part of it. For any other lexicon the Defs badge imports a TSV of a word and its
definition a line, a tab between them, as a lexicon's definitions; then
clicking a tile, played or of the play selected, outlines the words through it, across and down, and
shows their definitions in a popover at that square, once the game is
over, or during it too, as Settings ▸ Game ▸ Show definitions says
(or never). Escape or a click elsewhere closes it; the row's ⋯ forgets
the definitions.

On desktop, Game ▸ Contribute… runs the command line's
`contribute` in an engine process of its own (contribute.rs), so the app's
engine, its analysis and a crash in either stay apart. It is given a
contribute.txt in the app's folder, which holds the API key and the threads
(as many as the app's engine uses, unless its dialog says another number);
the key goes nowhere else. The engine records a game, a pair or an opening
rack only when the board asks for the next (`contributeStatus` with `seen`,
src/impl/task_watch.h), whole, so the board can show it at a pace to watch
while the run goes on. A task whose players search and play one game at a
time, which can take minutes over each, always has its current game recorded,
so following shows that game at once, from its first move. Following uses the Live chip and its tab, as a
woogles.io game does.

Game ▸ Find a cross-tables game… (Ctrl+U, or the link under Open GCG…'s box;
src/find_games.rs) searches the games annotated on cross-tables, through its
API (api.cross-tables.com/recentanno.php and players.php), which any site may
read: by player and opponent (part of a name, or a player picked from the ones
suggested), a word played (three letters or more) and lexicon, newest upload
first, 50 at a time. To be gentle with the site it asks only when the typing
pauses for half a second, and keeps each answer for 10 minutes. A click opens a
game in the tab shown, Ctrl+click in a new one; selected games, which stay
selected through other searches (Select all takes those listed), open in tabs of
their own, or go to Analyze game(s) there. Their GCGs come from where the Load box gets them.

Game ▸ Anagram Search… (Ctrl+D) lists the words the letters typed (?
or . a blank) spell in the game's lexicon, or another picked beside the
box, in alphabetical order: Anagrams with every letter, or Subanagrams with
two or more (a group a length, longest first); No words found when there
are none. The words, in the tiles' font, run down the middle, each between
dots that show when it stays a word without its first or last letter
(inner hooks), its front hooks to its left and its back hooks and
definition to its right. A blank's letter is in upper case and green, and
clicking a word looks it up. Ctrl+=, Ctrl+− and Ctrl+0 size its text,
wherever the focus is in the window, as Settings ▸ Appearance ▸ Search
text does. Escape closes the window, and it opens again on the same
search.

Game ▸ Open GCG… takes GCG files dropped on its drop zone or chosen
from it, which open at once (the first as the dialog says, each of the
others in a new tab), or GCG text, a CGP or a share link pasted
into the box under it (Enter opens it). GCG, CGP and text files dropped
anywhere on the window (app.rs) open as the files the system sends do
(`AppState::open_dropped_files`), unless a game is loading or MAGPIE is
choosing its move, which a message says; the dialogs' drop zones keep
their own drops. On desktop, GCG files named on the
command line (`magpiedx game1.gcg game2.gcg`), and on macOS those the
system sends (Open With, a double-click on a .gcg, a file dropped on the
Dock icon, `open -a`, at launch or while the app runs: Info.plist declares
the type), open the same way once the last run's game and tabs are back:
the first in the tab shown when that holds a new game with nothing played,
else in a new tab, the rest each in a new tab; a file a tab has open, with
no changes, shows that tab; what doesn't open is listed in an error
(platform/opened_files.rs, `AppState::open_waiting_files`). Game ▸ Share… makes a link to the
position shown, or to the whole game, with Copy link beside it, then
copies the position as a CGP or the game as GCG, or saves the GCG; Open a
link… takes a link someone shared.

## Web

The engine runs in a Web Worker (`api/web-worker/engine-worker.js`) as
Emscripten-compiled C. `dx` serves `gui/public/` at the site root, so the
engine and its data go there:

```bash
# The engine: gui/public/engine/
docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp \
  -e EM_CACHE=/src/.gui-docker-cache/emcache -v $PWD:/src -w /src \
  emscripten/emsdk:6.0.12 make -f Makefile-wasm -j magpie_gui_worker
# The lexica: gui/public/data/, every one of MAGPIE-DATA's latest data
# release (about 180 MB; --release <tag>, or pinned for data-release.txt's),
# from data/ where it matches and otherwise downloaded
python3 gui/scripts/package_web_data.py
# The app
./gui/docker/run.sh sh -c 'cd gui && dx build --platform web'
```

The engine's threads need a cross-origin isolated page. Serve the build
(`gui/target-docker/dx/magpiedx/debug/web/public/`) with
`Cross-Origin-Opener-Policy: same-origin` and
`Cross-Origin-Embedder-Policy: require-corp`, as `public/_headers` asks of
hosts that read it, or with `dx serve --platform web --cross-origin-policy`.
On a host that sends neither, `public/isolation.js` adds them with a service
worker, at the cost of one reload.

`--features mock` swaps the engine for a canned one, on either platform.

## Translations

The app speaks English, French, German, Dutch, Catalan and Polish: the
first of the system's languages it speaks, or the one chosen in Settings ▸
Appearance ▸ Language (`src/i18n.rs`). Text is written in English in the
code, through `tr!("Save")`, `tr!("{count} games", count = n)`,
`trc!("verb", "Play")` for a word with more than one sense, `trn!("{n}
tile", "{n} tiles", count)` for a count, and `n!` for text a table holds;
a `// i18n: …` comment above it is a note for translators. Numbers shown
go through `i18n::decimal`, `percent` and `count`.

After changing the text, gather it into the catalogs:

```bash
python3 gui/scripts/i18n.py           # updates locales/messages.pot and locales/<code>.po
python3 gui/scripts/i18n.py --stats   # how much each language has translated
```

Translators fill in `locales/<code>.po` (with Poedit, or any editor);
text not yet translated shows in English, and a test checks each
translation keeps its `{values}`. Each catalog's `# glossary:` lines,
after its header, are the Scrabble terms it settled on. Translations write
keys in English (Ctrl+S): the app writes them as each platform and
language does (⌘S, Strg+S). The guide has a translation of its own per
language, `USING_MAGPIEDX.<code>.md`, with the English's parts, sections
and per-platform passages; its menu paths use the catalog's words.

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
MAGPIE_GUI_WEB_DIR=$PWD/../target-docker/dx/magpiedx/release/web/public npx playwright test
MAGPIE_GUI_BROWSERS=chromium npx playwright test   # one browser
```

`MAGPIE_GUI_CHROMIUM` runs a Chromium already installed instead of
Playwright's own. `.github/workflows/test-gui.yml` runs all of it in CI.

## Packages

`.github/workflows/release-gui.yml` builds them on the command line's
release tags, and `.github/workflows/deploy-web.yml` deploys the site by
hand. Locally:

```bash
# The data every package ships: CSW24, NWL23 and the share links' files, of
# the data release data-release.txt names, whose manifest.json
# gui/data-manifest.json must be (the manifest built into the app)
python3 gui/scripts/package_desktop.py stage-data /tmp/stage
# Linux: a .deb from a release build, in the toolchain image (Ubuntu 22.04)
./gui/docker/run.sh sh -c 'cd gui && dx build --platform linux --release'
./gui/docker/run.sh python3 gui/scripts/package_desktop.py deb --version 0.1.5 \
  --arch x86_64 --binary gui/target-docker/dx/magpiedx/release/linux/app/magpiedx \
  --data /tmp/stage --out gui/target-docker/packages
# Windows: cross-built with llvm-mingw's bin/ on PATH; prints the app folder
# (exe, assets, WebView2Loader.dll) that windows/magpiedx.iss packages
gui/scripts/build_windows.sh x86_64
```

On macOS, `package_desktop.py macos` joins an arm64 and an x86_64 build into
a universal, ad-hoc signed `MAGPIE.app` in a `.dmg`, as the workflow does.
Run in the toolchain image, `/tmp/stage` is the container's, so stage the
data there in the same command, or under the repository.

### Desktop icons

Edit the paths in `gui/icons/generate.mjs` and run `node gui/icons/generate.mjs`
with librsvg's `rsvg-convert` on PATH. Commit the generated assets with the
source. Normal builds use the checked-in files.

- Windows uses `windows/magpiedx.ico` for the installer and executable.
- Linux installs the scalable SVG and PNGs in hicolor. The GTK window
  uses `gui/assets/icon.png`.
- The macOS package step requires Xcode 26 or newer. It compiles
  `gui/icons/MAGPIE.icon` for macOS 11 and later. Edit its appearance
  settings in Icon Composer. The generator replaces the two SVG layers.
