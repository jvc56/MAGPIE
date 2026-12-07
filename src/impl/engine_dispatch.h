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
//   hello      -> protocol, version
//   configure  wmp, rit ("auto", "true" or "false"), threads, inference,
//              census, book (sims at the first move answer from the opening
//              book, when the lexicon has one)
//   lexica     -> lexica: [{name, distribution, hasWordmap, wordmapSupported,
//              hasRackInfoTable, hasOpeningBook}]
//   loadedLexica -> lexica: those the game context and the analysis handle
//              both hold, KWG and KLV for both players; neither reads those
//              files again until it loads another lexicon
//   distribution lexicon -> name, letters: [{letter, blank, count, score,
//              vowel}], the blank first
//   game       action (import, commit, note, challenge, deal, liveMove,
//              liveChallenge), gcg, lexicon, eventIndex, rack, move, note,
//              cgp, seed, player, challengeRule -> result (the game's record,
//              positions and players, as the wasm page's game actions return)
//   gcgHeader  gcg, fallbackLexicon -> lexicon, lexiconFromHeader, players
//   generate   gcg, lexicon, eventIndex, rack, count -> moves, rack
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
//              true), resume (carry on from the last solve's checkpoint);
//              kind "infer": gcg, lexicon, eventIndex (infers the play
//              before it; needs no rack);
//              a sim, endgame or peg also takes played ("8D RETAINS", "ex
//              ABC" or "pass", played-through tiles written as letters): the
//              move played there, kept a candidate to the end
//              A sim's "timeLimitIncludesInference": true makes "seconds"
//              count the inference before it (-tliminfer); its snapshots
//              give "inferenceSeconds".
//              -> started, or queued when an
//              analysis is running: that one is stopped, and this one starts
//              once it finishes (replacing any request already queued)
//   stop       -> stopping (also cancels a queued analyze)
//   pegOutcomes move (as a play's "move" field) -> outcomes: that move's
//              draw outcomes in the last pre-endgame solve, {depth, rows:
//              [drawn, remaining, weight, margin, pv]}, or null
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
//   buildWordmap lexicon, table? -> started: builds the lexicon's word map
//              from its KWG on its own thread and saves it in the first data
//              path's lexica/, where -wmp auto finds it. With table "rit",
//              the rack info table "<lexicon>.<lexicon>" instead, from the
//              leaves and the word map, with no progress and no cancel, after
//              a free-space check. One at a time.
//   wordmapStatus -> lexicon, table, stage, completed, total, finished,
//              buildError? (nothing when there has been no build)
//   cancelWordmap -> {}
//   checkReleases url -> started: fetches the release list at url (GitHub's
//              API) on its own thread, for the app's update check (D37)
//   releaseCheckStatus -> finished, releases? (the list as it came),
//              checkError? (nothing when there has been no check)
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
//   winPctError, simEquity, simEquityError, rollouts]. An endgame's: depth,
//   seconds, status, lines: [{value, exact, moves: [move fields, player,
//   opponentRack and rackPoints on the move that ends the game]}], its best
//   line so far while it runs, its best lines once done, and played: the
//   played move's line, once the solve has valued it. A pre-endgame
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
