# MAGPIE settings in the GUI

Every MAGPIE setting (`./bin/magpie help options`), and where the GUI has it:

- **Settings**: the Settings window, which the Settings button in the top row opens. Its sections are this page's: Appearance, the GUI's own, then each of MAGPIE's sections that has a setting in the GUI (PAT, Analyze's command-line options, Autoplay and Display have none). Every setting the GUI has is there.
- **and the … tab**: the setting shows under the results of that tab of the Analysis panel (Moves, Sim, Infer, Threats, Endgame or PEG) as well, as one of the tab's most used; the tab's **More** opens the Settings window at its section. The Endgame tab shows when the bag is empty, the PEG tab otherwise. A tab runs its analysis when it is opened and the position allows it, once per turn; results kept for the turn show instead. Rerun in the Sim tab, and Run again in the other tabs, run it again. The Moves tab lists as many plays as Plays says, and has the move box and Add Move at its foot.
- **Set by the GUI**: not shown; the GUI or its engine sets it the same way for every analysis.
- **Not in the GUI**: the reason is given.

*MAGPIE default* is the command line's default; *GUI default* is the value the GUI starts with, where it has the setting. MAGPIE keeps settings from one command to the next, so the GUI sends each analysis's settings with every analysis of that kind, and MAGPIE's own moves in a game against it send the defaults. An analysis request can carry only the settings the Analysis tabs and Solver memory share send (`analysis_options` in `src/impl/engine_dispatch.c`).


## Appearance

The GUI's own: not MAGPIE settings.

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| Theme | — | Yes | Settings | Theme | Dark | Dark, light, or the system's. |
| Who played each tile | — | Yes | Settings | Who played each tile | Not shown | A strip along the foot or the top, a corner tab, a tile color, or a ring. |
| Premium square labels | — | Yes | Settings | Label premium squares (TW, DW, TL, DL) | on | |
| Hiding the moves to come | — | Yes | Settings ▸ Appearance | Hide upcoming moves | off | |
| Panel layout | — | Yes | Settings | Reset layout | — | Panels are moved and resized in place; Reset layout puts them back. |
| Text sizes | — | Yes | Settings | History text, Engine text, Analysis text | 100% | 70% to 160%; Ctrl+=, Ctrl+− and Ctrl+0 change the tab shown. |
| Unseen tiles | — | Yes | Settings | Unseen tiles | 100% | 70% to 200% of the unseen tiles' letters (20 px at 100%). |
| Unseen tiles' font | — | Yes | Settings ▸ Appearance | Unseen tiles' font, Unseen tiles in bold | Monospaced, off | Monospaced, sans serif, serif, or the tiles' own letters. |
| Column spacing | — | Yes | Settings | Column spacing | 12 px | 4 to 48 px between the columns of the Moves, Sim, Infer and PEG tables. |
| Tile style | — | Yes | Settings | Tiles | Raised | Raised or flat. |
| Tile colors | — | Yes | Settings ▸ Appearance ▸ Tiles | Tile, Tile letters, Tile border, Blank letters | the theme's; no border | Each with Default (the border's None). |
| Tile letters' size | — | Yes | Settings ▸ Appearance ▸ Tiles | Tile letters' size | 100% | 70% to 150%, on the board and the rack. |
| Rack size | — | Yes | Settings ▸ Appearance ▸ Tiles | Rack size | 100% | 50% to 100% of the rack's tiles, its typing field and the buttons beside it. |
| Blanks on the board | — | Yes | Settings ▸ Appearance ▸ Tiles | Blanks' letters, Blanks marked | Lower case, color only | Lower or upper case; color only, in a square, or in a circle. |
| Colors of your own | — | Yes | Settings | Accent, Player 1, Player 2 | the theme's; the players blue and green | Each with Default, and Default colors for all (the tiles' too); the text on the accent turns black or white to stay readable. A player's color colors their score box, with a wash while they are to move, fills their tiles in an endgame line or a threat (as a light tint) and marks Who played each tile. |
| Rack order | — | No | — | — | — | Set by dragging the rack's tiles, Alt+← and Alt+→, Shuffle (Ctrl+J) and Sort (Ctrl+K); kept from turn to turn. |
| Heat map on the board | — | Yes | The Sim tab, with its settings | Heat map (a switch), Ply, Bingos | off, 1, off | Tints the squares the selected play's rollouts put tiles on, at a ply after the play (1, the reply), counting all plays or only bingos. |
| A sim's iterations per play | — | Yes | Settings | Show each play's iterations | on | An It (iterations) column in the Sim tab's table. |
| A sim's statistics per ply | — | Yes | Settings, and Show plies under the Sim tab's statistics | Plies shown in the table | 2 | How many plies the table shows (0: none), two columns a ply, headed P1S, P1B, ... (the full name on hover): the mean score and bingo chance of whoever moves then. |
| Iterations a play when simming picked plays | — | Yes | The Sim tab's bar for picked plays | Sim to … iterations per play | 1000 | The picked plays are simmed in turn (`-sr rr`, with no stopping condition) until each has as many. |

## Annotation mode

The GUI's own, on desktop: WatchGCG's settings, for annotating a stream. While annotation mode is on, the game open in the app is written out each time it changes.

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| Annotation mode | — | Yes | Settings | Annotation mode (a switch) | off | On, the game open in the app is written to game.gcg in the output folder, with every file below, each time it changes; it stays on from run to run. |
| Definitions | — | Yes | Settings | Definitions | none | WatchGCG's CSV of words and definitions, for the last play's; its name gives the analysis's lexicon (NWL23defs.csv: NWL23). |
| Output folder | — | Yes | Settings | Output folder | the app's annotation folder | Where game.gcg and file names without a folder go. |
| Score layout | — | Yes | Settings | Score layout | Single file | Single file (123 - 045), or Two files, one for each player's score, named with p1_ and p2_ before the score file's name unless named. |
| Output files | — | Yes | Settings | Score, Unseen tiles, Unseen count, Last play, First and Second blank, Player 1's and 2's stats, Analysis | WatchGCG's names (score.txt, unseentiles.txt, unseencount.txt, lastplay.txt, …) | An empty name writes no such file. |
| Output formats | — | Yes | Settings | The box right of each file's name | WatchGCG's formats | Fields in braces ({p1}, {play}, …; each box's hover text lists its fields); {p1:03} pads with zeros, {p1:3} with spaces; \n is a new line. An empty box goes back to the default. |
| Board image | — | Yes | Settings | Picture folder, First tile's x and y, Tile spacing, Board scale, Tile scale | none, 50, 50, 50, 1, 1 | A JPEG of the board, made from the folder's board and tile pictures, when the folder is set. |
| Autosim | — | Yes | Settings | Autosim | off | WatchGCG's autosim: a sim, or an endgame with 7 or fewer tiles unseen, written to the analysis file. |

## Game setup options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-lex`, `-l1`, `-l2` | none (set by the game) | Yes | Settings | Lexicon for new games | CSW24 | Each game keeps its own lexicon. |
| `-leaves`, `-k1`, `-k2` | the lexicon's name | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-pegadjust`, `-pegadjust1`, `-pegadjust2` | auto (none in the browser) | Set by the GUI | — | — | auto | Always auto. |
| `-poolshift`, `-poolshift1`, `-poolshift2` | 0 | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-ld` | the lexicon's distribution | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-bdn` | standard15 | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-var` | classic | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-bb` | 50 | No | — | — | — | Comes with the lexicon or the board; the GUI offers no variants. |
| `-cb` | 5 | Yes | Settings | Challenge bonus | 5 | The chip on a play in Moves, Sim and the history (a stepper: any number of bonuses), and Move > Challenge last move. |
| Challenge rule | — | Yes | New game, Settings ▸ History | Challenge rule | Default for lexicon | Double challenge for NWL and TWL, the challenge bonus for the rest, until one is picked; the choices are void, challenge bonus and double challenge. Under double challenge the bonus is 0, and a turn lost to a challenge is a pass marked `#note #unsuccessful-challenge`. |
| Player 1, Player 2 | — (the GUI's own) | Yes | Settings | Player 1, Player 2 | Player 1, Player 2 | Names for new games; the players need different names. |

## Lookup table options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-wmp`, `-w1`, `-w2` | auto (false in the browser) | Yes | Settings | Use word maps | off (browser) | Shown in the browser only; on the desktop the engine's memory budget decides. |
| `-rit`, `-rit1`, `-rit2` | auto | Yes | Settings | Use rack info tables | off (desktop) | On sends auto. |
| `-ritmmap` | true | No | — | — | — | Managed by the engine. |
| `-obook` | none | Yes | Settings | Use opening books | off (desktop) | On loads the lexicon's book when there is one. The Lexicons window downloads a book, imports one from a file (`.obk` or `.obk.gz`), and removes one. |

## Move generation options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-numplays`, `-np1`, `-np2` | 300 | Yes | Settings, and the Moves and Sim tabs | Plays | 300 | How many plays, best by static equity, Moves lists and a sim simulates. Settings saved when the default was 15 and still at 15 move to 300. |
| — | — | Yes | Settings, and the Threats tab | Threats shown | 30 | How many of the opponent's highest-scoring plays the Threats tab lists; changing it under the tab lists them again. |
| `-s1`, `-s2` | equity | No | — | — | — | For the command line's move lists. |
| `-r1`, `-r2` | all | No | — | — | — | For the command line's move lists. |
| `-mmargin` | 5 | No | — | — | — | For the command line's move lists. |
| `-sp` | false | No | — | — | — | Used by the endgame solver itself. |
| `-numsmallplays` | 250000 | No | — | — | — | Used by the endgame solver itself. |

## Simulation options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-plies`, `-pl1`, `-pl2` | 5 | Yes | Settings, and the Sim tab | Sim plies | 2 | |
| `-iterations`, `-i1`, `-i2` | 10^12 (no limit) | Yes | Settings | Iterations | 0 (no limit) | |
| `-minplayiterations`, `-mi1`, `-mi2` | 500 (50 with rlamc) | Yes | Settings | Least iterations per play | 500 | With RLAMC on, RLAMC's own Least iterations per play (50) is sent instead. |
| `-scondition`, `-sc1`, `-sc2` | 99 | Yes | Settings | Stop at confidence (%) | 99 | 0 sends none. |
| `-tlim`, `-tl1`, `-tl2` | 60 (180 with rlamc) | Yes | Settings, and the Sim tab | Time limit | 0 (no limit) | The GUI's time limit counts the inference before the sim (-tliminfer true). |
| `-movebudget`, `-mb1`, `-mb2` | 0 | No | — | — | — | For MAGPIE's own play under a budget. |
| `-threshold`, `-th1`, `-th2` | gk16 | No | — | — | — | For development and tuning. |
| `-sr`, `-sa1`, `-sa2` | tt | Set by the GUI | — | — | tt | rr when simming picked plays to a number of iterations each. |
| `-sinfer`, `-si1`, `-si2` | true | Yes | Settings | Infer the opponent's rack first | true | |
| `-smargin`, `-sm1`, `-sm2` | false | No | — | — | — | For development and tuning. |
| `-sbagcycle`, `-sbc1`, `-sbc2` | true | No | — | — | — | For development and tuning. |
| `-tliminfer` | false | Set by the GUI | — | — | true | On for the sims the analysis tabs run. |
| `-lamc`, `-lamc1`, `-lamc2` | false | Yes | Settings | Pick the plays by LAMC | false | |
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
| `-uwin`, `-uwin1`, `-uwin2` | 1.0 | No | — | — | — | For development and tuning. |
| `-uspread`, `-uspread1`, `-uspread2` | 0.5 | No | — | — | — | For development and tuning. |
| `-uspreadscale`, `-uspreadscale1`, `-uspreadscale2` | 100 | No | — | — | — | For development and tuning. |
| `-cutoff` | 0.005 | Yes | Settings | Sure-result margin (%) | 0.005 | |
| `-winpct` | winpct_<distribution> | No | — | — | — | Comes with the letter distribution. |
| `-useheatmap` | false | Yes | Settings | Keep heat maps | true | Costs a sim about 2% of its speed; the board's heat map needs it. |
| `-scensus` | auto | Set by the GUI | — | — | auto | With census rollouts on, the engine builds a play's census tables only when they pay; building them for every candidate took seconds and gigabytes before the first iteration. |

## RLAMC options

Recursive LAMC: the plays in a sim's rollouts chosen by small searches of their own. The settings of each level of search show in a column of their own, as many as Levels of search.

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-rlamc`, `-rlamc1`, `-rlamc2` | false | Yes | Settings, and the Sim tab | RLAMC | false | |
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
| Least iterations per play (RLAMC) | — | Yes | Settings | Least iterations per play | 50 | Sent as `-minplayiterations` with RLAMC on: RLAMC's own default. |

## Inference options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-imargin`, `-im1`, `-im2` | 5 | Yes | Settings, and the Infer tab | Equity margin | 5 | A sim's inference uses it too. |
| `-inftemp`, `-inftemp1`, `-inftemp2` | 0 | No | — | — | — | -inftemps auto sets the temperatures by bag. |
| `-inftemps`, `-inftemps1`, `-inftemps2` | auto (none in the browser) | Set by the GUI | — | — | auto | Always auto. |
| `-icarry` | true | Yes | Settings | Carry over earlier plays | true | A sim's inference uses it too. |
| `-isteer` | true | Yes | Settings | Steer by a short sim | true | A sim's inference uses it too. |
| `-isteerracks` | 500 | Yes | Settings | Steered racks | 500 | A sim's inference uses it too. |
| `-isteerrollouts` | 60 | Yes | Settings | Steered rollouts per play | 60 | A sim's inference uses it too. |
| `-isteerbag` | 20 | Yes | Settings | Steer with the bag at most | 20 | A sim's inference uses it too. |

## Endgame options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-eplies`, `-eplies1`, `-eplies2` | 6 | Yes | Settings, and the Endgame tab | Depth (moves) | 8 | |
| `-etlim` | 0 (no limit) | Yes | Settings, and the Endgame tab | Time limit | 0 (no limit) | |
| `-etopk` | 1 | Yes | Settings, and the Endgame tab | Lines shown | 5 | |

## Solver options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-ebestreply` | true | No | — | — | — | For development and tuning. |
| `-ttfraction` | 0.25 (0.125 in the browser) | Yes | Settings | Solver memory share | 0.25 (0.125 in the browser) | At most 0.5. |

## PEG options

| Setting | MAGPIE default | In the GUI | Where | GUI label | GUI default | Notes |
|---|---|---|---|---|---|---|
| `-pegtlim` | 0 (no limit) | Yes | Settings, and the PEG tab | Time limit | 0 (no limit) | 0 solves completely. Settings saved when the default was 60 and still at 60 move to 0. Analyze game stops a solve with no limit after its seconds per sim. |
| `-pegplies` | 3 | Yes | Settings, and the PEG tab | Endgame depth | 3 | 0 sends end. |
| `-pegtopk`, `-pegtopk1`, `-pegtopk2` | 32,16,8,4,2 (timed solve) | No | — | — | — | For development and tuning. |
| `-pegstride`, `-pegstride1`, `-pegstride2` | 0 | No | — | — | — | For development and tuning. |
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
| `-apegmaxbag` | 1 | No | — | — | — | For the command line's analyze; Analyze game in the Analysis tab runs its own. |
| `-aegspread` | false | No | — | — | — | For the command line's analyze; Analyze game in the Analysis tab runs its own. |
| `-mistakes` | false | No | — | — | — | For the command line's analyze; Analyze game in the Analysis tab runs its own. |
| Going to a turn with no analysis | — (the GUI's own) | Yes | Settings | On going to a turn with no analysis | Do nothing | Or generate moves, or simulate or solve. |
| Analyze game's sims | — (the GUI's own) | Yes | Settings | Analyze game: seconds per sim | 10 | Analyze game is in the Analysis tab. |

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
| Pausing while hidden | — (the GUI's own) | Yes | Settings (browser) | Pause analysis while this tab is hidden | on for phones | |
| Update check | — (the GUI's own) | Yes | Settings (desktop) | Check for a new version at startup | on | |
