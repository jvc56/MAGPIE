# MAGPIE settings in the GUI

Every MAGPIE setting (`./bin/magpie help options`), and where the GUI has it:

- **Settings**: the Settings window, which the Settings button in the top row opens (on macOS, MAGPIEdx ▸ Settings… in the menu bar, or ⌘,). Its sections are this page's: Appearance, the GUI's own, then each of MAGPIE's sections that has a setting in the GUI (PAT, Analyze's command-line options, Autoplay and Display have none). Every setting the GUI has is there.
- **Advanced settings** show in their section with **Show Advanced**, under its settings, or always with **Always show advanced settings** (off at first), beside the search at the top of the window; a search finds them either way. They are:
  - Game: Pool shift.
  - Lookup tables: Use word maps, Build word maps automatically.
  - Simulation: Iterations, Sim selected plays to, Stop at confidence, Minimum iterations per play, Cycle the bag, Sure-result margin, Blended utility's weights and scale, Count the inference in the time limit, Keep heat maps and their colors, Play out the game from an empty bag, Show the ± margins, Confidence of the ± margins, the order of the plays, Plies shown in the table, Plies' statistics.
  - RLAMC: all of it.
  - Inference: Infer with the belief network, Equity margin, Carry over earlier plays, and the steering settings.
  - Endgame and PEG: Line column; PEG's Pessimistic opponent and Nested lookahead; Solver memory share.
  - Analysis: Solve pre-endgames up to, how endgames are graded, the three Reuse settings, the mistakes summary and the win % graphs; whether MAGPIE infers your rack and uses its belief network, its opening book and RLAMC.
  - Session: Game tabs whose analyses stay in memory, Redraw a running analysis, Compatible graphics.
- **and the … tab**: the setting shows under the results of that tab of the Analysis panel (Moves, Sim, Infer, Threats, Endgame or PEG) as well, as one of the tab's most used; the tab's **More** opens the Settings window at its section. The Endgame tab shows when the bag is empty, the PEG tab otherwise. A tab runs its analysis when it is opened and the position allows it, once per turn; results kept for the turn show instead. Rerun in the Sim tab, and Run again in the other tabs, run it again. The Moves tab lists as many plays as Plays says, and has the move box and Add Move at its foot.
- **Set by the GUI**: not shown; the GUI or its engine sets it the same way for every analysis.
- **Not in the GUI**: the reason is given.

*MAGPIE default* is the command line's default; *GUI default* is the value the GUI starts with, where it has the setting. MAGPIE keeps settings from one command to the next, so the GUI sends each analysis's settings with every analysis of that kind, and MAGPIE's own moves in a game against it send the win % and spread blend, the inference margin and its play chooser's settings (`-pc...`). An analysis request can carry only the settings the Engine tabs, Analyze game and Solver memory share send (`analysis_options` in `src/impl/engine_dispatch.c`).


## Appearance

The GUI's own: not MAGPIE settings.

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| Theme | — | Yes | Settings | Theme | Dark | Dark, light, or the system's. |
| Who played each tile | — | Yes | Settings | Who played each tile | Not shown | A strip along the foot or the top, a corner tab, a tile color, or a ring. |
| Premium square labels | — | Yes | Settings | Label premium squares (TW, DW, TL, DL) | on | The start square's star always shows. Premium squares plain while the heat map shows hide the labels then. |
| Score on the board | — | Yes | Settings ▸ Appearance | Show a play's score on the board | on | The bubble with the score of the play on the board: picked in a list, or put down (scored by the engine when no list has it). |
| Letter scores | — | Yes | Settings ▸ Appearance ▸ Tiles | Letter scores (subscripts) on the tiles | on | The number in a tile's corner, on the board and the rack. |
| Coordinates | — | Yes | Settings ▸ Appearance | Coordinates | Automatic (by the game's word list) | Standard (GCG's) numbers the rows 1–15 and letters the columns A–O, a play across row first (8D) and one down column first (D8); French (FISF, Best Word Club, Elbbarcs) letters the rows and numbers the columns, in the same order (H4 across, 4H down). Automatic is French for a game in a French word list (FRA20…) and Standard for the others. It sets how the board's edges, squares and moves are shown (the history, the Engine tab's lists, game analysis, reports and summaries, notes, tooltips, the move filter's line, messages, and the streaming outputs: the last play file, the analysis file and the images) and how the Move box and the move filter read a square typed. GCG and CGP text, saved and copied games and positions, share links and the engine's notation stay standard. |
| Board labels | — | Yes | Settings ▸ Appearance | Label rows with letters and columns with numbers | off | Off, rows are numbered 1, 2, 3… and columns lettered A, B, C…; on, the other way round, on the board, in its squares' spoken names and in the board picture. With French coordinates they are labeled that way anyway. Moves keep the coordinates Coordinates sets. |
| Premium squares | — | Yes | Settings ▸ Appearance | Premium squares | Filled with their colors | Always filled with their bonuses' colors; filled, but plain (the other squares' fill) and unlabelled while the heat map shows; or always plain, the labels muted. A heated square blends over its fill either way. The board image (no heat map) is filled or plain. |
| Grade marks | — | Yes | Settings ▸ History | Grade marks | analyzed | Analyzed shows a move's grade (!!, ?, ...) only for the players Analyze game last analyzed in the game (those it ran for here, else those its report graded); all, for both players on every play graded; off, for neither. |
| Hiding the moves to come | — | Yes | Settings ▸ History | Hide upcoming moves | off | |
| History scores | — | Yes | Settings ▸ History | Scores and running totals | Off | Each play's score and its player's total after it. |
| Panel layout | — | Yes | Settings | Reset layout, Hide the notes | Scores over the History and Engine tabs; Board over Rack; Unseen tiles over Notes; at every window size | Panels are moved and resized in place (the rack's panel is as tall as the rack and its arrows, whatever its divider is dragged to); Hide the notes hides the Notes panel (shown again, it goes back under the unseen tiles; dragged by its title, it goes anywhere); and the History and Engine tabs dragged into boxes of their own or together; Reset layout puts them back, the two tabs in one box. Settings saved when the window's size picked among layouts with the tabs apart, and still following the window, take the default. A layout saved with the Analysis tab, now part of History, loses it; one saved before the unseen tiles and the note had panels of their own is replaced by the default. Which columns fold into rails on a narrow window isn't kept. |
| Play scores in notes | — | Yes | Settings ▸ Appearance | Scores with $3 in notes | false | GUI's own: whether `$3` and Tab in a note write the play's score after it (13C HAT 24) or the play alone (13C HAT). |
| History racks | — | Yes | Settings ▸ History | Racks under the plays | Off | Off, a play's rack shows on pointing at it. |
| MAGPIE's racks | — | Yes | Settings ▸ History | MAGPIE's racks, while playing it | Off | Off, a game against MAGPIE shows none of its racks in the history, on a line or on pointing. |
| Text sizes | — | Yes | Settings ▸ History, Settings ▸ Appearance | History text, Engine text, Score boxes' text, Note text | 100% | 70% to 160%; Ctrl+=, Ctrl+− and Ctrl+0 change the panel clicked last (on the board or the rack, the tiles' letters; on the unseen tiles, their head's). |
| Unseen tiles' counts | — | Yes | Settings | Unseen vowel/consonant text | 100% | 70% to 200% of the unseen tiles' head, the "15 unseen, 8 in bag" lines (13 px at 100%). The tiles themselves are as large as fits the panel, within the next row's sizes. |
| Unseen tiles' sizes | — | Yes | Settings ▸ Appearance | Unseen tiles' minimum size (px), Unseen tiles' maximum size (px) | 12, 28 | 8 to 64 pixels each; the tiles fit the panel within them, scrolling below the minimum. Raising one past the other moves the other with it. |
| Unseen tiles' font | — | Yes | Settings ▸ Appearance | Unseen tiles' font, Unseen tiles in bold | Sans serif, off | The tiles' own letters, monospaced, sans serif or serif. |
| Unseen blanks first | — | Yes | Settings ▸ Appearance | Blanks first in the unseen tiles | Off | Off, the blanks come after the letters. |
| Hidden unseen tiles | — | Yes | Settings ▸ Appearance | Hide the unseen tiles | off | On, the unseen tiles' panel is out of the window (and a column that held nothing else), staying in the layout to come back where it was. |
| Unseen tiles' view | — | Yes | Settings ▸ Appearance | Unseen tiles show as | Letters | Letters written out (EEEEEEE), each letter with its count (E 7), or the whole tile set with the tiles seen greyed out. |
| Column spacing | — | Yes | Settings | Column spacing | 8 px | 4 to 48 px between the columns of the Moves, Sim, Infer and PEG tables. |
| Tile style | — | Yes | Settings | Tiles | Flat | Flat or raised; settings from before flat was the default become flat. |
| Tile colors | — | Yes | Settings ▸ Appearance ▸ Tiles | Tile, Tile letters, Tile border, Blank letters, Blank mark | the theme's; no border | Each with Default (the border's None). The blank letters' and the blank mark's colors are apart; with an inset square or a tinted tile, the blank letters are the tiles' letters' color until one is chosen. |
| Tiles' font | — | Yes | Settings ▸ Appearance ▸ Tiles | Tiles' font | Inter | Inter (the app's own), serif, monospaced or the system's, for the letters and values on the board and the rack, and in the board image. |
| Tile letters' size | — | Yes | Settings ▸ Appearance ▸ Tiles | Tile letters' size | 100% | 70% to 150%, on the board and the rack. |
| Rack size | — | Yes | Settings ▸ Appearance ▸ Tiles | Rack size | 100% | 50% to 200% of the rack's tiles, its typing field and the buttons beside it; Ctrl+= and Ctrl+− on the rack step it. Above 100% the largest a tile may be grows. |
| Rack order | — | Yes | Settings ▸ Appearance ▸ Tiles | Rack order | Alphabetical | Or vowels, then consonants; or consonants, then vowels; each alphabetical. A new rack shows in this order, and Sort (Ctrl+K) puts the tiles in it. |
| Blanks on the rack | — | Yes | Settings ▸ Appearance ▸ Tiles | Blanks on the rack | Last | Or first. |
| Blanks on the board | — | Yes | Settings ▸ Appearance ▸ Tiles | Blanks' letters, Blanks marked, Blank mark | Lower case, inset square, #b41a1a | Lower or upper case; an inset square, a thin circle, color only, a tinted disc or a tinted tile, in the Blank mark color; a thin circle saved before the inset square was the default becomes an inset square. |
| Colors of your own | — | Yes | Settings | Accent, Player 1, Player 2, Heat map low and high | the theme's; the players blue and green; the heat map olive yellow (#aaaa00) and red (#ff0000) | Each with Default, and Default colors for all (the tiles' too); the text on the accent turns black or white to stay readable. A player's color colors their score box, with a wash while they are to move, fills their tiles in an endgame line or a threat and those of a play not yet made while they are to move (as a light tint), and marks Who played each tile. The heat map's colors are its ramp's ends, and are in Settings ▸ Simulation. |
| Keyboard shortcuts | — | Yes | Help ▸ Keyboard shortcuts | each action's key | Quackle's where it has one; the rest on Ctrl (⌘ on a Mac, but the Control key for Ctrl+M, Ctrl+Shift+M and Ctrl+H, as ⌘M minimizes and ⌘H hides): Ctrl+M sim, Ctrl+E endgame or PEG, Ctrl+L infer (each pausing or resuming its analysis while it runs; with Shift, starting it anew), Ctrl+Y and Ctrl+Shift+Y the challenge bonus of the play selected, or else of the last one made, up and down, Ctrl+Z undo the last change, Ctrl+C copy the play selected, Ctrl+Shift+A Analyze game, Ctrl+Shift+T reopen the Summary tab closed last, Ctrl+1 to 5 the engine tabs | A key needs Ctrl or Alt, or is an F key; Enter, Ctrl+Enter, the arrows and Escape stay fixed. |
| Rack order | — | No | — | — | — | Set by dragging the rack's tiles, Ctrl+← and Ctrl+→, Shuffle (Ctrl+J) and Sort (Ctrl+K); kept from turn to turn. |
| Heat map on the board | — | Yes | The Sim tab, with its settings | Heat map (a switch), Ply, Bingos, Percentages | on, 1, off, off | Colors the squares the selected play's rollouts put tiles on, from the low color to the high (Settings ▸ Simulation) by how often against the hottest square, at a ply after the play (1, the reply), counting all plays or only bingos. Percentages writes each colored square's share of the rollouts on it, in place of its label. The heat is laid over the square's own color at 75%, so premium squares that stay filled under it stay a shade apart (unless set to go plain and unlabelled under it), and the TW, DW, TL and DL labels keep their size and place, in black or white to stay readable. |
| A sim's iterations per play | — | Yes | Settings ▸ Simulation | Columns shown: It | on | An It (iterations) column in the Sim tab's table. |
| A sim's statistics per ply | — | Yes | Settings, and Show plies under the Sim tab's statistics | Plies shown in the table | 2 | How many plies the table shows (0: none), two columns a ply, headed P1S, P1B, ... (the full name on hover): the mean score and bingo chance of whoever moves then. |
| Where a sim's plies show | — | Yes | Settings ▸ Simulation | Plies' statistics | In their own columns | Or under the play clicked. Under the play clicked: a row under the play shown with every ply's mean score and bingo chance (to a tenth of a percent); several plays' rows can be open at once. |
| Iterations a play when simming selected plays | — | Yes | Settings ▸ Simulation | Sim selected plays to | 10,000 | The Sim tab's Sim to button, in the bar for selected plays, sims them in turn (`-sr rr`, with no stopping condition) until each has as many; once one has that many already, the least multiple of it past the most any has. Settings saved when the default was 1000 and still at 1000 move to 10,000. |

## Streaming mode

The GUI's own, on desktop: WatchGCG's settings, for a stream. While streaming mode is on, the game is written out each time a move is committed, or each time it is saved.

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| Streaming mode | — | Yes | Settings | Streaming mode (a switch) | off | On, every file below is written in the output folder each time the game changes (the game itself is saved only where you save it); it stays on from run to run. |
| Publish on | — | Yes | Settings | Publish on | Each save | Each commit: the game in the app, as each move is committed. Each save: the game as last saved (Save GCG), or as opened. |
| Definitions | — | Yes | Lexicons ▸ a lexicon's Defs badge, + Defs, or ⋯ | — | The current CSW edition's, downloaded once (desktop); none for others | The current CSW edition's crowdsourced definitions download by themselves the first time MAGPIE finds the lexicon, and not again once deleted; a CSW lexicon without them has + Defs: download them, or use your own file. The last play's definition comes from the game's lexicon's definitions, a TSV of WORD, tab, definition. |
| Output folder | — | Yes | Settings | Output folder | none | Where file names without a folder go. Streaming mode turns on only with one named. |
| Score layout | — | Yes | Settings | Score layout | Single file | Single file (123 - 045), or Two files, one for each player's score, named with p1_ and p2_ before the score file's name unless named. |
| Output files | — | Yes | Settings | Score, Unseen tiles, Unseen count, Last play, First and Second blank, Player 1's and 2's stats, Analysis | WatchGCG's names (score.txt, unseentiles.txt, unseencount.txt, lastplay.txt, …) | An empty name writes no such file. |
| Output formats | — | Yes | Settings | The box right of each file's name | WatchGCG's formats | Fields in braces ({p1}, {play}, …; each box's hover text lists its fields); {p1:03} pads with zeros, {p1:3} with spaces; \n is a new line. An empty box goes back to the default. |
| Analysis | — | Yes | Settings | Analysis: Write it every (seconds) | 2 | The analysis file gets the best plays (10) of the sim, pre-endgame or endgame running in the app, else of the Sim or Solve tab shown, with their win %, equity, record and spread, or an endgame's value and best line; empty with none. Written only when it changes. |
| Analysis columns | — | Yes | Settings | Analysis: a table for Sim, PEG and Endgame | a heading, rank, play and score, then win % and equity (Sim), win %, record and spread (PEG), or value and the line (Endgame) | Each column's format, in fields in braces; an empty format leaves the column out, and Default puts one back. Columns are joined by spaces, and the play column is padded to its widest play. |
| Board image | — | Yes | Settings | Board image: File, Width (pixels) | board.png, 1000 | A picture of the board after the published game's last move, in the output folder: a PNG, or a JPEG for a name ending .jpg or .jpeg. An empty name saves none. |
| Board image's look | — | Yes | Settings | Look: Same as the app, Its own | Same as the app | Its own starts from the app's and has the theme, premium squares and their labels, row numbers and column letters (and which of them are letters), tile style, font and letter size, who played each tile, blank letters and marks, and the players' and tiles' colors. |

## Game options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-lex`, `-l1`, `-l2` | none (set by the game) | Yes | Lexicons | The round button by a lexicon's name (Settings ▸ Game names the default, with Change in Lexicons…) | CSW24 | One choice among the lexicons downloaded. New games use it, and so do games and positions opened without a lexicon; each game keeps its own. |
| `-leaves`, `-k1`, `-k2` | the lexicon's name | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. A word list imported as a lexicon (Lexicons ▸ Import a word list…) gets a copy of the leaves of a lexicon of its language. |
| Showing definitions | — | Yes | Settings ▸ Game | Show definitions | Once the game is over | GUI's own: clicking a tile, played or of the play selected, outlines the words through it and shows their definitions in a popover at the square, for a lexicon with definitions: CSW's download from the latest crowdsourced edition (Lexicons ▸ Defs badge, desktop); others' are imported from a TSV of WORD, tab, definition. During the game, once it is over, or never. |
| `-pegadjust`, `-pegadjust1`, `-pegadjust2` | auto (none in the browser) | Set by the GUI | — | — | auto | Always auto. |
| `-poolshift`, `-poolshift1`, `-poolshift2` | 0 (auto, the exact shift where it can be loaded, at the command line) | Yes | Settings ▸ Game | Pool shift | Exact | How a leave is valued for the tiles unseen now (the bag and the opponent's rack), for Moves, every analysis and MAGPIE's own moves; both players get it (`-poolshift`), sent with the engine's configuration rather than with each analysis. Exact: a leave is worth the mean value of the full racks it becomes over every draw from the unseen tiles, read from the rack value table of the lexicon's leaves (`lexica/<lexicon>.rvt`), for static equity and a sim's candidates; a sim from a bag of at least a rack builds the exact leaves of its pool once and its rollouts shift those linearly (weight 1), and other sims' rollouts take the linear shift at 1.2. Linear: the first-order correction at weight 1.2. Off: the leave values as they are. Leaves without a rack value table that fits them (a lexicon without one, such as OSPS49, or one imported with leaves that have none) get Linear in place of Exact rather than an error; a word list imported as a lexicon gets a copy of its leaves' table. Inference plays without it, as on the command line. It applies to plays from a full rack while the bag holds at least a rack. Settings saved before it was in the GUI get Exact. |
| `-ld` | the lexicon's distribution | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-bdn` | standard15 | Yes | New game | Board | Standard | The board layout new games are on: the standard one, or one made in Settings ▸ Board layouts. Each game keeps its own, named in its GCG (`#board-layout`); one with none is on the standard board. A layout that is gone gives way to the standard one. |
| `-var` | classic | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-bb` | 50 | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-cb` | 5 | Yes | Settings | Challenge bonus | 5 | The step of a play's challenge bonus, set from its right-click menu in Moves and in the history (any number of bonuses), and the points a sim adds for each. |
| Challenge rule | — | Yes | New game, Settings ▸ History | Challenge rule | Default for lexicon | Double challenge for NWL and TWL, the challenge bonus for the rest, until one is picked; the choices are void, challenge bonus and double challenge. Only the rule's own challenge cost is offered: under double challenge the bonus is 0, and a turn lost to a challenge is a pass marked `#note #unsuccessful-challenge`, recorded after the play is made. |
| Player 1, Player 2 | — (the GUI's own) | Yes | New game | Player 1, Player 2 | Player 1, Player 2 | Names for new games; the players need different names. |

## Lookup table options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-wmp`, `-w1`, `-w2` | auto (false in the browser) | Yes | Settings | Use word maps | on (off on a phone or tablet) | On the desktop, on sends true: a lexicon's word map is used whenever it is built, whatever the memory, and the engine builds none on the fly. In the browser, on sends auto, for English lexica. Off sends false. Browser settings saved before it was on by default turn it on, but on a phone or tablet. |
| Build word maps automatically | — (the GUI's own) | Yes | Settings | Build word maps automatically | on (off on a phone or tablet) | While word maps are used, a game started, opened or switched to in a lexicon whose word map is missing (deleted too) or out of date builds it, with a note giving its size (measured per lexicon: 50 to 520 MB, CSW24 about 180) and the speedup (about 3 times as fast), and a bar with the build's progress, its time so far and Stop. Every game that begins in such a lexicon (new, opened, shared, followed, restored, a tab switched to) tries, after a build stopped or failed too; one that begins while another build runs waits for it to end. Downloading a lexicon builds none. Import keeps this device's own. |
| `-obook` | none | Yes | Settings | Use opening books | on (desktop) | On loads the lexicon's book when there is one: a sim of a position the book has (a game's first move) shows the book's results, when the book was made for the game's lexicon, board and rules. The Lexicons window's Book badge downloads a book, and a row's ⋯ menu removes one. Settings saved before it was on by default turn it on. |
| `-sbook` | true | Yes | The Sim tab's status strip | Simulate instead | on | Off, a sim doesn't use the book even when the position is in it. The GUI sends it off for Simulate instead, for a sim of selected plays, and for Sim to. |

## Move generation options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-numplays`, `-np1`, `-np2` | 300 | Yes | Settings ▸ Move generation, and the Moves and Sim tabs | Plays | 100 while the bag holds 50 tiles or more, 300 after | How many plays, best by static equity, Moves lists and a sim simulates, by stage of the bag: Settings ▸ Move generation has a row per stage (plays, and the least tiles in the bag it starts from), Add a stage, and Default; the last stage runs to an empty bag. The Plays chip under Moves and Sim sets the stage of the position shown. Analyze game uses each turn's stage. Settings with a count of their own from before stages keep it at every stage; those saved when the default was 15 move to the stages, and those saved with the old stages (300 from 43 tiles, then 100) move to these, as do those with 300 then 100, or 100 at both, from 50 tiles. |
| — | — | Yes | Settings, and the Threats tab | Threats shown | 30 | How many of the opponent's highest-scoring plays the Threats tab lists, after the move on the board if there is one; changing it under the tab lists them again. |
| — | — | Yes | Settings ▸ Move generation, and a heading's right-click menu to hide one | Columns shown | All but Raw: #, Sc, Lv, Val, PAT and Eq | The Moves list's columns, each with a box; the play always shows. |
| — | — | Yes | Settings ▸ Simulation, and a heading's right-click menu to hide one | Columns shown | All but Val, PAT, Raw, Eq and BU | The Sim list's columns: the Moves list's, SEq (the sim's equity; Eq is the equity before the sim), W%, BU, It, and the plies' PnS and PnB, each with a box; the play always shows. How many plies have columns is Plies shown in the table. |
| — | — | Yes | The headings of the Moves and Sim lists | Drag a heading, or Move left and Move right in its right-click menu | #, Play, Sc, Lv, Val, PAT, Raw, Eq, SEq, W%, BU, It, plies | The columns' order, one for both lists. Reset columns, beside either list's Columns shown, puts back the order and the columns that list shows at first. |
| `-s1`, `-s2` | equity | No | — | — | — | For the command line's move lists. |
| `-r1`, `-r2` | all | No | — | — | — | For the command line's move lists. |
| `-mmargin` | 5 | No | — | — | — | For the command line's move lists. |
| `-sp` | false | No | — | — | — | Used by the endgame solver itself. |
| `-numsmallplays` | 250000 | No | — | — | — | Used by the endgame solver itself. |

## Simulation options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-plies`, `-pl1`, `-pl2` | 5 | Yes | Settings, and the Sim tab | Sim plies | 5 | |
| `-iterations`, `-i1`, `-i2` | 10^12 (no limit) | Yes | Settings | Iterations | 0 (no limit) | |
| `-minplayiterations`, `-mi1`, `-mi2` | 1 | Yes | Settings, and the Sim tab (min) | Minimum iterations per play | 1 | With RLAMC on, RLAMC's own Minimum iterations per play is sent instead. |
| `-scondition`, `-sc1`, `-sc2` | 99 | Yes | Settings | Stop at confidence (%) | 99 | 0 sends none. |
| Show the ± margins | — (the GUI's own) | Yes | Settings ▸ Simulation | Show the ± margins | off | Whether a sim's margins of error show beside its figures. |
| ± margins | — (the GUI's own) | Yes | Settings | Confidence of the ± margins | 95 | The confidence of the interval whose half-width shows beside a sim's win %, equity and each ply's score and bingo %, from each figure's standard error; 0 hides them, as does Show the ± margins off. |
| `-tlim`, `-tl1`, `-tl2` | 60 (180 with rlamc) | Yes | Settings, and the Sim tab | Time limit | 0 (no limit) | The GUI's time limit starts after the inference before the sim, unless Settings ▸ Simulation ▸ Count the inference in the time limit is on (-tliminfer). |
| `-movebudget`, `-mb1`, `-mb2` | 0 | No | — | — | — | For MAGPIE's own play under a budget. |
| `-threshold`, `-th1`, `-th2` | gk16 | No | — | — | — | For development and tuning. |
| `-sr`, `-sa1`, `-sa2` | tt | Set by the GUI | — | — | tt | rr when simming selected plays to a number of iterations each. |
| `-sinfer`, `-si1`, `-si2` | true | Yes | Settings | Infer the opponent's rack first | true | Not with the bag empty, when the opponent's rack is the tiles unseen. |
| `-smargin`, `-sm1`, `-sm2` | false | No | — | — | — | For development and tuning. |
| `-sbagcycle`, `-sbc1`, `-sbc2` | true | Yes | Settings ▸ Simulation | Cycle the bag | true | Each sample plays every rotation of its shuffled bag, and counts their mean. Every sim the GUI runs, Analyze game's included; MAGPIE's own moves are up to its play chooser. |
| `-tliminfer` | false | Yes | Settings ▸ Simulation | Count the inference in the time limit | false | Every sim the GUI runs, Analyze game's included; MAGPIE's own sims always count it. |
| `-lamc`, `-lamc1`, `-lamc2` | false | Yes | Settings ▸ Simulation, and the Sim tab | Sim method | MC | On for LAMC and RLAMC, off for MC. Off too when simming selected plays or carrying a sim on, which have their plays. It was a switch of its own, Select the plays by LAMC: settings saved with it on take LAMC where they had no RLAMC. |
| `-lamcpool` | 16 | No | — | — | — | For development and tuning. |
| `-lamckeep` | 4 | No | — | — | — | For development and tuning. |
| `-lamcseed` | 12 | No | — | — | — | For development and tuning. |
| `-lamcshallow` | 4 | No | — | — | — | For development and tuning. |
| `-lamcrounds` | 12 (24 with rlamc) | No | — | — | — | For development and tuning. |
| `-lamcstable` | 3 | No | — | — | — | For development and tuning. |
| `-lamcexplore` | 0.3 | No | — | — | — | For development and tuning. |
| `-lamcuniverse` | 100000 | No | — | — | — | For development and tuning. |
| `-lamcevaluated` | 128 (256 with rlamc) | No | — | — | — | For development and tuning. |
| `-lamcfinal` | 0 | No | — | — | — | For development and tuning. |
| `-lamcfeatures` | score,leave,tiles,type,bagafter,leaveshape,location,direction,premium,perimeter | No | — | — | — | For development and tuning. |
| `-lamclength` | 1.5 | No | — | — | — | For development and tuning. |
| `-lamcbeta` | 1.0 | No | — | — | — | For development and tuning. |
| `-lamcmaxbag` | 1000 | No | — | — | — | For development and tuning. |
| `-lamcfinalstatic` | 10 | No | — | — | — | For development and tuning. |
| `-lamcrefine` | true | No | — | — | — | For development and tuning. |
| `-lamctwins` | true | No | — | — | — | For development and tuning. |
| `-sfinish`, `-sfinish1`, `-sfinish2` | true | Yes | Settings | Play out the game from an empty bag | true | |
| `-uwin`, `-uwin1`, `-uwin2` | 1.0 | Yes | Settings | Blended utility: win % weight | 1.0 | The sim ranks its plays by blended utility, its weighted mix of win % and spread; the Sim table orders by it unless Order the plays by says otherwise, and shows it as BU with Show each play's blended utility. |
| `-uspread`, `-uspread1`, `-uspread2` | 0.5 | Yes | Settings | Blended utility: spread weight | 0.5 | 0 ranks by win % alone. With both weights 0 the GUI sends win % alone. |
| `-uspreadscale`, `-uspreadscale1`, `-uspreadscale2` | 100 | Yes | Settings | Blended utility: spread scale (points) | 100 | The spread at which the spread's part is about three quarters of its weight. |
| `-cutoff` | 0.005 | Yes | Settings | Sure-result margin (%) | 0.005 | |
| `-certainmargin` (and 1, 2), `-prunemargin` (and 1, 2), `-prunesamples` (and 1, 2) | 0.5, 0.1, 100 | No | — | — | — | When a sim stops for a result all but certain, and when it rules out a play too like the best one: the GUI's sims use the defaults. |
| `-winpct` | winpct_<distribution> | No | — | — | — | Comes with the letter distribution. |
| `-useheatmap` | false | Yes | Settings | Keep heat maps | true | Costs a sim about 2% of its speed; the board's heat map needs it. Analyze game's sims keep them too (MAGPIE's search for its move doesn't), and the heat maps of the 10 best plays of each of its last 48 sim turns stay to step back to. |
| `-scensus` | auto | Set by the GUI | — | — | auto | With census rollouts on, the engine builds a play's census tables only when they pay; building them for every candidate took seconds and gigabytes before the first iteration. |

## RLAMC options

Recursive LAMC: the plays in a sim's rollouts chosen by small searches of their own. The settings of each level of search show in a column of their own, as many as Levels of search.

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-rlamc`, `-rlamc1`, `-rlamc2` | false | Yes | Settings ▸ Simulation, and the Sim tab | Sim method: Default, and the method with a number of tiles or fewer in the bag | MC, MC, 11 | MC, LAMC or RLAMC: the default, and the one sims change to with that many tiles or fewer in the bag; sent on or off for each sim. The Sim tab's Method picks another, not saved, until the settings give a different one. RLAMC sends `-lamc` on too (docs/RLAMC.md). Settings saved when this was off, the late game or always take MC, MC then RLAMC, or RLAMC for both. Analyze game has its own (Settings ▸ Analysis); MAGPIE's play goes by `-pcrlamc`. |
| `-rlamcdepth` | 1 | Yes | Settings | Levels of search | 1 |  |
| `-rlamcplies` | 1 | Yes | Settings | Last ply searched (each level) | 1 | Each of these takes a value per level, sent comma-separated. |
| `-rlamcpeg` | true | Yes | Settings | Reply by the pre-endgame rule | true | The first level's only. |
| `-rlamccache` | true | Yes | Settings | Cache decisions (each level) | true |  |
| `-rlamcsamples` | 4 | Yes | Settings | Rollouts per play a round (each level) | 4 |  |
| `-rlamchorizon` | 5 | Yes | Settings | Static plies after a play (each level) | 5 |  |
| `-rlamcfinish` | true | Yes | Settings | Play the game out (each level) | true |  |
| `-rlamcpool` | 8 | Yes | Settings | LAMC plays a round (each level) | 8 |  |
| `-rlamcrounds` | 3 | Yes | Settings | LAMC rounds (each level) | 3 |  |
| `-rlamcsearch` | lamc | Yes | Settings | Search (each level) | lamc | LAMC or Top k. |
| `-rlamck` | 6 | Yes | Settings | Top-k plays (each level) | 6 |  |
| `-rlamcmargin` | 30 | Yes | Settings | Top-k margin (points) (each level) | 30 |  |
| Minimum iterations per play (RLAMC) | — | Yes | Settings | Minimum iterations per play | 1 | Sent as `-minplayiterations` with RLAMC on, where MAGPIE's default is 1. |

## Inference options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-imargin`, `-im1`, `-im2` | 5 | Yes | Settings ▸ Infer | Equity margin | 5 | A sim's inference uses it too. A lexicon with an inference temperature table (CSW, NWL, TWL, OSW, FRA20) weighs every rack by its table instead, and the margin goes unused. |
| `-inftemp`, `-inftemp1`, `-inftemp2` | 0 | No | — | — | — | -inftemps auto sets the temperatures by bag. |
| `-inftemps`, `-inftemps1`, `-inftemps2` | auto (none in the browser) | Set by the GUI | — | — | auto | Always auto. |
| `-icarry` | true | Yes | Settings | Carry over earlier plays | true | A sim's inference uses it too. |
| `-isteer` | true | Yes | Settings | Steer by a short sim | true | A sim's inference uses it too. |
| `-isteerracks` | 500 | Yes | Settings | Steered racks | 500 | A sim's inference uses it too. |
| `-isteerrollouts` | 60 | Yes | Settings | Steered rollouts per play | 60 | A sim's inference uses it too. |
| `-isteerbag` | 20 | Yes | Settings | Steer with the bag at most | 20 | A sim's inference uses it too. |
| `-ibelief` | auto (false in the browser) | Yes | Settings ▸ Inference, and the Infer tab | Infer with the belief network (the tab's Belief network) | auto | Zeroberry's belief network (a C port of int3/zeroberry's, weights MIT, Jez Ng) in place of MAGPIE's own inference, for Infer and a sim's inference; MAGPIE's own moves go by `-pcbelief`. Only lexica whose MAGPIE-DATA files include `lexica/<lexicon>.belief` and `.beliefobs` have it: every English one, since data-20261226; in another the box is greyed out and says why, and MAGPIE's own inference is used. On sends auto, off false. Infer sends the rack shown, which the network needs and the record lacks at its last turn. |

## Endgame options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-eplies`, `-eplies1`, `-eplies2` | 6 | Yes | Settings, and the Endgame tab | Depth (moves) | 8 | |
| `-etlim` | 0 (no limit) | Yes | Settings, and the Endgame tab | Time limit | 0 (no limit) | |
| `-etopk` | 1 | Yes | Settings, and the Endgame tab | Lines shown | 5 | |
| Endgame Line column | — | Yes | Settings ▸ Endgame | Line column | off | Each line's moves in columns of the Endgame table; off, choosing a play shows its line under it either way. |

## Solver options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-ebestreply` | true | No | — | — | — | For development and tuning. |
| `-ttfraction` | 0.25 (0.125 in the browser) | Yes | Settings | Solver memory share | 0.25 (0.125 in the browser) | At most 0.5. |

## PEG options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-pegtlim` | 0 (no limit) | Yes | Settings, and the PEG tab | Time limit | 0 (no limit) | 0 solves completely. Settings saved when the default was 60 and still at 60 move to 0. Analyze game has its own time for a pre-endgame (Settings ▸ Analysis). |
| `-pegplies` | 3 | Yes | Settings, and the PEG tab | Endgame depth | 3 | 0 sends end. |
| `-pegtopk`, `-pegtopk1`, `-pegtopk2` | 32,16,8,4,2 (timed solve) | No | — | — | — | For development and tuning. |
| `-pegstride`, `-pegstride1`, `-pegstride2` | 0 | No | — | — | — | For development and tuning. |
| `-pegspread` | false | Yes | Settings, and the PEG tab | Ignore spread (the PEG tab's chip), the opposite of `-pegspread` | on (`-pegspread false`) | Off ranks by mean spread instead of win %, for a game far from close; it solves every draw out in full, without the win % cutoffs. Its results are kept apart from a win % solve's. |
| `-pegpess`, `-pegpess1`, `-pegpess2` | true | Yes | Settings | Pessimistic opponent | true | |
| `-pegnested`, `-pegnested1`, `-pegnested2` | true | Yes | Settings | Nested lookahead | true | |
| `-pegncaps` | 8,4,2 (timed solve) | No | — | — | — | For development and tuning. |
| `-pegndepth` | 1 (timed), 24 (complete) | No | — | — | — | For development and tuning. |
| `-pegnstrides` | 1,1,5,7 (timed), 1 (complete) | No | — | — | — | For development and tuning. |
| `-pegbag1`, `-pegbag2` | 0 | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-pegoutcomes` | true | Set by the GUI | — | — | true | Off for MAGPIE's own moves in a game against it. |
| `-pegjson` | false | Set by the GUI | — | — | true | The GUI reads the solver's progress from it. |
| `-pegoutlines` | 1 | No | — | — | — | For the command line's text table. |
| `-pegoutwidth` | 200 | No | — | — | — | For the command line's text table. |
| `-pnoprune` | none (removed) | No | — | — | — | Removed from MAGPIE. |

## PAT options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-pat`, `-pat1`, `-pat2` | auto | No | — | — | — | The lexicon's PAT weights apply as they come. |
| `-patclasses`, `-patclasses1`, `-patclasses2` | all | No | — | — | — | The lexicon's PAT weights apply as they come. |
| `-patcand`, `-patcand1`, `-patcand2` | true | No | — | — | — | The lexicon's PAT weights apply as they come. |
| `-patrollout`, `-patrollout1`, `-patrollout2` | true | No | — | — | — | The lexicon's PAT weights apply as they come. |
| `-patrolloutclasses`, `-patrolloutclasses1`, `-patrolloutclasses2` | tws,windows | No | — | — | — | The lexicon's PAT weights apply as they come. |
| `-patrolloutfast`, `-patrolloutfast1`, `-patrolloutfast2` | true | No | — | — | — | The lexicon's PAT weights apply as they come. |
| `-patplies` | 1 | No | — | — | — | The lexicon's PAT weights apply as they come. |

## Analyze options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-apegmaxbag` | 1 | Yes, as the GUI's own | Settings ▸ Analysis | Solve pre-endgames up to (tiles in the bag) | 2 | Analyze game (in the History tab) sends each turn as its own sim, PEG or endgame request rather than running `analyze`, so it keeps this setting itself: 0 to 4. Settings saved when the default was 1 and still at 1 move to 2. |
| `-aegspread` | false | Yes, as the GUI's own | Settings ▸ Analysis | Grade endgames on | Win or loss | Exact spread sizes a mistake that keeps the result by the spread it costs. The GUI's endgame solve always finds the spread, so this changes the grading only, not the time. |
| `-mistakes` | false | Yes, as the GUI's own | Settings ▸ Analysis | Size each mistake: small, medium, large | on | Macondo's scale: optimal, small, medium and large, and the mistake index. Off, each mistake is just a mistake. |
| `-arlamcbag` | 14 | Yes, as the GUI's own | Settings ▸ Analysis | Sim method: Default, and the method with a number of tiles or fewer in the bag | MC, RLAMC, 11 | The largest bag at which analyze simulates a turn with RLAMC, which the GUI turns on in its sim of such a turn. The other methods are the GUI's own. RLAMC's own settings are Settings ▸ RLAMC's. |
| Stepping to a turn not yet analyzed | — (the GUI's own) | Yes | Settings ▸ Analysis ▸ Going through a game | On stepping to a turn not yet analyzed | Nothing: analyze it yourself | Or list its moves, or simulate it (or solve its endgame or pre-endgame), by itself on each turn you step to that has no analysis yet. |
| Analyze game's players | — (the GUI's own) | Yes | Analyze ▸ Analyze current game | Both players, or a player's moves | — | Asked each time it starts. |
| Analyze folder's players | — (the GUI's own) | Yes | Analyze ▸ Analyze game(s)…, Analyze the game in each tab… | Both, or a player's name | Both | Asked each time it starts. A game is skipped when its report beside the GCG was made with the same settings. |
| MAGPIE's phonies | — (the GUI's own) | Yes | Settings ▸ Analysis ▸ Playing against MAGPIE, and New game | Allow user phonies: MAGPIE decides whether to challenge | on | MAGPIE's play chooser decides (decidechallenge), knowing only the tiles played, in up to 5 seconds, or 2 of its own clock; off, it challenges every phony and the Moves tab marks them. The void rule refuses phonies either way. |
| MAGPIE's clocks | — (the GUI's own) | Yes | Settings ▸ Analysis ▸ Playing against MAGPIE, and New game's Clocks | Play on clocks; Minutes a side; Increment (seconds added after each move); Overtime penalty (points); Overtime penalty for each; Minutes over that lose the game | off; 25; 0; 10; minute, or part of one; 10 | Minutes a side are 0.5 at the least; the increment comes after each move but the game's last; the penalty is for each minute, or part of one, or each second; 0 minutes over loses at 0:00. On clocks MAGPIE's play chooser budgets each move from its time left (choose with a clock); untimed it takes the search settings' seconds. Overtime penalties go in the GCG as time penalties at the game's end. |
| MAGPIE's hidden scores | — (the GUI's own) | Yes | Settings ▸ Analysis ▸ Playing against MAGPIE | Hide the plays' scores in the Moves tab | off | In a game against MAGPIE, the Moves tab has no Score column. |
| MAGPIE's search | — (the GUI's own) | Yes | Settings ▸ Analysis ▸ Playing against MAGPIE, and New game | MAGPIE searches its moves (New game: MAGPIE uses) | Same as Analysis settings | The seconds each of the play chooser's searches takes in an untimed game; on clocks MAGPIE budgets its time itself. Custom settings instead: seconds a sim, longer sims late in the game, the tiles in the bag those begin at, seconds a late sim, seconds a pre-endgame, seconds an endgame (10, off, 11, 60, 30, 30 at first). The play chooser solves the pre-endgame with 4 tiles or fewer in the bag whatever Analyze game's pre-endgame setting says. Of Analyze game's sim method only the one for a small bag counts: where it goes to RLAMC, MAGPIE's sims take the seconds with RLAMC, whether or not they use it. With RLAMC on (`-pcrlamc`), every sim takes them. MAGPIE chooses the rest: its sims no longer take the Simulation settings, but for the win % and spread blend and the inference margin. |
| `-pcrlamc` | auto | Yes | Settings ▸ Analysis ▸ Playing against MAGPIE | RLAMC in MAGPIE's sims | Automatic | Automatic sends true for an untimed sim where the search's method has RLAMC, and auto otherwise, with which the play chooser never uses it. |
| `-pcinfer` | auto | Yes | Settings ▸ Analysis ▸ Playing against MAGPIE | MAGPIE infers your rack | Automatic | |
| `-pcbelief` | auto | Yes | Settings ▸ Analysis ▸ Playing against MAGPIE | MAGPIE's belief network | Automatic | In sims and in the pre-endgame. auto is on where the lexicon has a network and the game is one it fits. |
| `-pcbook` | auto | Yes | Settings ▸ Analysis ▸ Playing against MAGPIE | MAGPIE's opening book | Automatic | The lexicon's book, when it is installed. Automatic follows Use opening books; On uses the book even so. |
| `-pccensus` | auto | No | — | — | — | Off when the app's memory budget leaves the census out. |
| The play chooser's other settings (`-pclamc`, `-pcplays`, ...) | auto | No | — | — | — | MAGPIE's own choices. |
| Settings file | — (the GUI's own) | Yes | The Settings window's Import settings… and Export settings… | — | — | Export saves every setting as JSON; Import takes them, but for this computer's own (definitions fetched, browser word maps, Build word maps automatically, compatible graphics) and a default lexicon it doesn't have. |
| Following Analyze game | — (the GUI's own) | Yes | Settings ▸ Analysis | Show each turn as it is analyzed | on | With the History and Engine tabs apart, the board goes to each turn as it is analyzed, and the Engine panel to its tab. |
| Analyze game's times | — (the GUI's own) | Yes | Settings ▸ Analysis | Seconds a simulated turn without RLAMC, a simulated turn with RLAMC, a pre-endgame, an endgame | 10, 180, 600, 300 | An endgame's 0 is no limit. Settings from before these defaults keep their times but a pre-endgame's 60 and an endgame's 30, which become 600 and 300, and a simulated turn with RLAMC's 300 or 120, which becomes 180. |

## Autoplay options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-gp` | false | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-mtmode` | pgp | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-pc1`, `-pc2` | -1 (off) | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-book`, `-book1`, `-book2` | false | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-otpenalty` | 10 | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-otperiod` | 60000 | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-wb` | 1024 | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-apstaticbag` | 0 | No | — | — | — | For autoplay, which the GUI doesn't run. |
| `-printboards` | false | No | — | — | — | For autoplay, which the GUI doesn't run. |

## Display options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-maxnumdplays` | 15 | No | — | — | — | For the command line's text display. |
| `-shplies` | 2 | No | — | — | — | For the command line's text display. |
| `-showbu` | false | No | — | — | — | For the command line's text display. |
| `-shwithmoves` | true | No | — | — | — | For the command line's text display. |
| `-hr` | true | No | — | — | — | For the command line's text display. |
| `-pretty` | false | No | — | — | — | For the command line's text display. |
| `-boardcolor` | truecolor | No | — | — | — | For the command line's text display. |
| `-boardtiles` | alt | No | — | — | — | For the command line's text display. |
| `-boardborder` | box | No | — | — | — | For the command line's text display. |
| `-boardcolumns` | fullwidth | No | — | — | — | For the command line's text display. |
| `-onturnmarker` | arrowhead | No | — | — | — | For the command line's text display. |
| `-onturncolor` | green | No | — | — | — | For the command line's text display. |
| `-onturnscore` | bold | No | — | — | — | For the command line's text display. |

## Session options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-threads` | all CPU cores | Yes | Settings | Threads | Automatic: every core but one (desktop), the device's budget (web) | |
| Analysis redraw | — | Yes | Settings ▸ Session | Redraw a running analysis | Every 500 ms | GUI's own: how often a running sim, endgame, PEG or inference redraws its plays and status, 200 ms to 2 s; the engine reports every 200 ms. |
| Compatible graphics | — | Yes | Settings ▸ Session (Linux) | Compatible graphics | off | GUI's own: draws the window in software (WebKit's DMA-BUF renderer off, through XWayland), for a graphics card that shows it wrongly; off draws with the card, natively on Wayland. Takes effect at the next start; always on with NVIDIA's own driver. |
| `-seed` | the time | Set by the GUI | — | — | random per sim | |
| `-movegenlimit` | 0 | No | — | — | — | For the command line. |
| `-path` | ./data | Set by the GUI | — | — | the app's data folders | |
| `-pfrequency` | 0 | No | — | — | — | For the command line. |
| `-printonfinish` | false | No | — | — | — | For the command line. |
| `-mode` | async | Set by the GUI | — | — | async | |
| `-shprompt` | true | No | — | — | — | For the command line. |
| `-autosavegcg` | true | No | — | — | — | For the command line. |
| `-fgrequired` | true | No | — | — | — | For the command line. |
| `-savesettings` | true | No | — | — | — | For the command line. |
| `-fileversion` | 3 | No | — | — | — | For the command line. |
| Game tabs in memory | — (the GUI's own) | Yes | Settings (desktop) | Game tabs whose analyses stay in memory | 3 | The game tabs shown last keep their turns' analyses in memory; the others' are read from disk as their turns are shown. |
| Pausing while hidden | — (the GUI's own) | Yes | Settings (browser) | Pause analysis while this tab is hidden | on for phones | |
| Update check | — (the GUI's own) | Yes | Settings (desktop) | Check for a new version at startup | on | Game ▸ Check for updates… looks at once; Update now downloads the installer to Downloads and opens it. |
| Following a contribution | — (the GUI's own) | Yes | Game ▸ Contribute… (desktop) | Seconds a turn when following | 1 | The least time each turn stays on the board, 0.2 to 30 s. |
| `contribute`'s `apikey` and `threads` | none; all but one | Yes | Game ▸ Contribute… (desktop) | API key, Threads | none; Automatic | Automatic is as many threads as the app's own analysis uses: all but one, or Settings ▸ Session's number. The number chosen is kept with the settings, and written to `contribute.txt` in the app's folder when a contribution starts. The key is kept only there: neither Export… nor Reset… touches it. The file's other lines (`server`, `uuid`, `diskreserve` and so on) are the command line's, and stay as they are. |
| Reset | — (the GUI's own) | Yes | Settings ▸ Reset | Settings, Games and tabs, Analyses, Downloaded lexica | — | Puts back as they came those ticked, after asking again; Settings resets every setting here. |
