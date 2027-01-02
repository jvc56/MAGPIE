#ifndef ENGINE_DISPATCH_H
#define ENGINE_DISPATCH_H

// The JSON protocol the GUI speaks to the engine (MAGPIE_GUI_PLAN.md, D8).
// Desktop runs it in a child process over stdin and stdout, the web in a
// worker; both relays call these three functions and nothing else.
//
// A request is one JSON object with an integer "id" and a string "type", and
// gets one reply object carrying the same id: its fields on success, or
// "error" with a message. A request replies at once, though it may first load
// data, as a game action loading a lexicon does. Long work (analysis) only
// starts in its request, and reports through magpie_engine_poll, which returns
// a JSON array of the events since the last poll and never blocks.
//
// Requests:
//   hello      -> protocol, version, boardDim and rackSize (the one board size
//              and rack size this engine plays, 15 and 7 in the normal build),
//              variants: [{name, needs?, analyses}]: every variant it plays
//              ("classic", "wordsmog", "woadwage"), with the analyses that run
//              on its games: analyze's kinds, and "threats". The others fail
//              with an error. needs is there when a lexicon's own words don't
//              do for the variant: "alphagrams", for WordSmog, a lexicon with
//              each word's letters in alphabetical order, such as CSW21_alpha.
//              A reader that doesn't know a variant's needs can't offer it.
//              Whether word maps can be made for a lexicon is lexica's
//              wordmapSupported
//   configure  wmp ("auto", "true" or "false"), threads, inference, census,
//              book (sims at the first move answer from the opening
//              book, when the lexicon has one)
//   lexica     -> lexica: [{name, distribution, hasWordmap, wordmapSupported,
//              hasOpeningBook}]
//   layouts    -> layouts: [{name, start: [row, column], rows: a string of
//              squares for each (the characters of bonus_square.h), builtIn}]
//   saveLayout name, text (a layout file's): writes it to the first data
//              path's layouts/, in place of any of that name
//   deleteLayout name: deletes it from there
//   loadedLexica -> lexica: those the game context and the analysis handle
//              both hold, KWG and KLV for both players; neither reads those
//              files again until it loads another lexicon
//   distribution lexicon -> name, letters: [{letter, blank, count, score,
//              vowel}], the blank first
//   winPct     lexicon, spread, bag, onTurnRack, offTurnRack, change ->
//              winPct, changedWinPct: the on-turn player's chance of winning,
//              in percent, by the win percentage table of the lexicon's
//              distribution, ahead by spread with those tiles in the bag and
//              on the racks, and ahead by spread + change
//   game       action (import, commit, note, challenge, deal, liveMove,
//              liveChallenge, liveMoveUnchallenged: a live move whose phony
//              stays on the board), gcg, lexicon, eventIndex, rack, move, note,
//              cgp, seed, player, challengeRule -> result (the game's record,
//              positions and players, as the wasm page's game actions return,
//              and its layout's fields when it isn't the standard 15x15
//              board's, as a 21x21 game's never is)
//   gcgHeader  gcg, fallbackLexicon -> lexicon, lexiconFromHeader, players,
//              variant ("classic" when the file names none), board?: {name,
//              dim?}. Both are what the file says, whether or not this engine
//              plays it: a variant it doesn't know is given by the file's name
//              for it, in lower case as hello's are, and is not among hello's
//              variants. board is left out for the standard 15x15 board, and
//              for a file that names none; its dim is left out when no layout
//              of that name is in the data. Opening the game on an engine that
//              doesn't play its variant or board fails, as it always has
//   fetchGcg   source (as `load` takes: a cross-tables or woogles.io id or
//              URL, a GCG's URL, or a file) -> gcg
//   generate   gcg, lexicon, eventIndex, rack, count, move (optional: a typed
//              move, phony or not) -> moves, rack, and with move: typed
//              (the move's fields and the phonies it forms) or typedError
//   threats    gcg, lexicon, eventIndex, rack, count, move (optional: a play
//              of the player on turn's, phony or not) -> moves: the
//              opponent's highest-scoring plays from the tiles the player on
//              turn can't see, as the command line's threats finds them; with
//              move, those on the board once it is played (none when it goes
//              out), and after (the move's fields)
//   analyze    kind "sim": gcg, lexicon, eventIndex, rack, plies, iterations,
//              numPlays, seconds, seed (0 iterations or seconds: no limit),
//              inference (whether to infer first; configure's setting when
//              absent), moves (the candidates, instead of the best numPlays
//              by equity), keep (moves added to them and never pruned);
//              kind "endgame": gcg, lexicon, eventIndex, rack, plies (search
//              depth, at most 25), lines (how many best lines), seconds;
//              kind "peg" (1 to 4 tiles in the bag): gcg, lexicon,
//              eventIndex, rack, seconds (0: a complete solve), outcomes
//              (keep each move's draw outcomes and a checkpoint; default
//              true), resume (carry on from the last solve's checkpoint),
//              spread (exact spreads breaking ties in win%; default
//              false: wins only);
//              kind "infer": gcg, lexicon, eventIndex (infers the play
//              before it; needs no rack);
//              kind "choose": gcg, lexicon, eventIndex, rack, seconds, or
//              clockUsed and clockTotal (seconds, fractions too) and
//              clockIncrement (whole seconds), pegSeconds and
//              endgameSeconds (without a clock, for the solves instead of
//              seconds): the play the play chooser makes,
//              as the choose command does; finished, it gives "chosen" (the
//              play's fields), "budget" (the seconds it budgeted) and
//              "report", how it chose: "search" (sim, peg, endgame, static or
//              book), "seconds", and what the search ran with;
//              kind "challenge": gcg, lexicon, eventIndex, rack, move (the
//              play announced from that rack, as a play's "ucgi" gives it),
//              seconds, or clockUsed, clockTotal and clockIncrement, the
//              challenger's clock, of which it takes a part of the time
//              for their next play, opponentRack (the
//              challenger's own rack: without it a phony is challenged
//              unjudged): whether the player not on turn challenges it, as
//              decidechallenge decides; finished, it gives "phony" and
//              "challenge";
//              a sim, endgame or peg also takes played ("8D RETAINS", "ex
//              ABC" or "pass", played-through tiles written as letters): the
//              move played there, kept a candidate to the end; an endgame
//              or peg also takes moves (the only root moves it ranks,
//              instead of every move; played is then ignored)
//              A sim's "timeLimitIncludesInference": true makes "seconds"
//              count the inference before it (-tliminfer); its snapshots
//              give "inferenceSeconds". A sim's "heatMap": true keeps
//              its plays' heat maps (-useheatmap), which heatMap reads.
//              -> started, or queued when an
//              analysis is running: that one is stopped, and this one starts
//              once it finishes (replacing any request already queued)
//   stop       -> stopping (also cancels a queued analyze)
//   pegOutcomes move (as a play's "move" field) -> outcomes: that move's
//              draw outcomes in the last pre-endgame solve, {depth, rows:
//              [drawn, remaining, weight, margin, pv]}, or null
//   heatMap    move (as a play's "ucgi" field) -> heatMap: the sim's heat
//              maps for that play, {dim, rollouts, plies: [{moves, all,
//              bingo}]}: the moves the ply counted (fewer than the
//              rollouts), and dim * dim counts row by row of the squares
//              those moves (all, or bingos) put tiles on; null when the sim
//              kept none. Reads a running sim, as poll does.
//   xs         operation (encodePosition, decodePosition, encodeGame or
//              decodeGame), text (a CGP, GCG or link token), profile (1 ranks
//              by CSW24, 2 by NWL23, 0 needs no files but makes longer
//              links; encoding only) -> value: the token, CGP or
//              GCG. Share links need data/xs/english-v1, and no analysis
//              running.
//   download   baseUrl, files: [{path, source, sha256, bytes}] -> started:
//              downloads each file from baseUrl/source into path under the
//              first data path, checked against its SHA-256, on its own
//              thread; a file already there with that SHA-256 is kept. One at
//              a time. Or book: {url, gzSha256, sha256, lexicon, bytes}: a
//              gzipped opening book, checked before and after unpacking to
//              books/<lexicon>.obk.
//   downloadStatus -> filesDone, files, bytesDone, bytes, finished,
//              downloadError? (nothing when there has been no download)
//   cancelDownload -> {}: the download stops before its next file
//   buildWordmap lexicon -> started: builds the lexicon's word map
//              from its KWG on its own thread and saves it in the first data
//              path's lexica/, where -wmp auto finds it. One at a time.
//   wordmapStatus -> lexicon, stage, completed, total, finished,
//              buildError? (nothing when there has been no build)
//   cancelWordmap -> {}
//   checkReleases url -> started: fetches the release list at url (GitHub's
//              API) on its own thread, for the app's update check (D37)
//   releaseCheckStatus -> finished, releases? (the list as it came),
//              checkError? (nothing when there has been no check)
//   fetchManifest url -> started: fetches MAGPIE-DATA's data manifest at url
//              (the latest release's) on its own thread, for the app to learn
//              of new editions and changed files with no new MAGPIE
//   manifestStatus -> finished, manifest? (as it came), fetchError? (nothing
//              when there has been no fetch)
//   command    line, background -> output, error?: runs a command line as
//              the command line program runs it, its output formatted for
//              display, on a handle of its own (made on first use) that never
//              touches the game or analysis above. With background true, it
//              starts the command and replies started, and commandStatus
//              follows it. One at a time.
//   commandStatus -> running, status (its status message, as the command
//              line's status prints it), and once it is done, output and
//              error?
//   commandStop -> {}: the command running stops
//   contributeStart settings (the path of a contribute settings file) -> {}:
//              claims and runs birdtest's tasks (contribute.h) in the
//              background, on a handle of its own, until it is stopped or the
//              server ends the run. What it says goes to the process's error
//              stream, as the command line's does to the terminal.
//   contributeStatus seen? -> running, error? (why the run ended), and once
//              one has started, task {number, name, type, oneAtATime (its
//              games are played one at a time, by players that search)}?,
//              completed and
//              follow?: the game, pair of games or opening rack followed
//              (task_watch_add_json). With seen, the id of what was followed
//              last (0 for nothing yet), another is followed: the game being
//              played, in a task that plays one at a time, else the next to
//              start.
//   contributeStop -> {}: the run stops, handing its task back
//   pause      paused -> paused (false when nothing runs). A sim, endgame,
//              pre-endgame solve or inference pauses in place: its workers
//              stop at their next checkpoint and keep their results; a stop or
//              a new analyze still ends it.
// Events:
//   {event: "snapshot", id, kind, ...results}
//   {event: "paused", id, kind, ...results}: once every worker of a paused
//   analysis has stopped (a sim's LAMC search or table build first ends)
//   {event: "resumed", id, kind, ...results}: after a reported pause ends
//   {event: "finished", id, kind, stopped, valid, error?, ...results}
//   A sim's results: iterations, seconds, plays: [move fields, winPct,
//   winPctError, simEquity, simEquityError, rollouts, dominatedBy (the ucgi
//   of another play that is worth at least as much whatever happens, so that
//   this one was hardly simmed)]. An endgame's: depth,
//   seconds (the search's), elapsed (the analysis's, which goes on while the
//   lines after the best are solved), status, lines: [{value, exact, depth
//   (the search depth that valued it), provisional (true while the search
//   may change it), moves: [move fields,
//   player, opponentRack and rackPoints on the move that ends the game]}]:
//   while it runs, its best line so far and, with -etopk above 1, the rest
//   of the ranking at the last depth it completed; once searched, its best
//   lines, each as it is solved, then the ranking's provisional rest until
//   the finished event; and played: the played move's line, once the solve
//   has valued it. A pre-endgame
//   solve's: seconds, stage, depth, completed, total, done, plays: [move
//   fields, winPct, spread (null when unknown), wins, ties, losses (wins null
//   when cut short), depth, cut], the current stage's then the last stage's.
//   An inference's: seconds and, once finished, inference: {played,
//   exchanged, score, racks, leaves: [leave, exchanged (for an exchange),
//   pct, draws, equity], letters: [letter, pct, randomPct]}.
//   A queued analyze that never started finishes with no plays: stopped when
//   replaced or cancelled, or with an error when it could not start.

#include "../def/cmd_api_defs.h"

#ifdef __cplusplus
extern "C" {
#endif

// Never NULL. data_paths is ':'-separated, as for magpie_create.
MagpieEngine *magpie_engine_create(const char *data_paths);
// Stops and waits for any analysis first.
void magpie_engine_destroy(MagpieEngine *engine);
// The caller frees the reply.
char *magpie_engine_request(MagpieEngine *engine, const char *request_json);
// The caller frees the array.
char *magpie_engine_poll(MagpieEngine *engine);

// For a process that runs the engine and relays the protocol over its
// standard output (the desktop app's engine child process, D24), before
// creating an engine: the engine's own output, such as notices of the tables
// it loads, goes to standard error instead, leaving standard output to the
// relay; and on Windows a crash ends the process without an error dialog, so
// the app can restart it.
void magpie_engine_process_setup(void);

#ifdef __cplusplus
}
#endif

#endif
