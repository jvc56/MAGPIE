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
//   configure  wmp, rit ("auto", "true" or "false"), threads, inference, census
//   lexica     -> lexica: [{name, distribution, hasWordmap, wordmapSupported}]
//   distribution lexicon -> name, letters: [{letter, blank, count, score,
//              vowel}], the blank first
//   game       action (import, commit, note, challenge, deal, liveMove,
//              liveChallenge), gcg, lexicon, eventIndex, rack, move, note,
//              cgp, seed, player, challengeRule -> result (the game's record,
//              positions and players, as the wasm page's game actions return)
//   gcgHeader  gcg, fallbackLexicon -> lexicon, lexiconFromHeader, players
//   generate   gcg, lexicon, eventIndex, rack, count -> moves, rack
//   analyze    kind "sim", gcg, lexicon, eventIndex, rack, plies, iterations,
//              numPlays, seconds, seed (0 iterations or seconds: no limit)
//              -> started, or queued when an
//              analysis is running: that one is stopped, and this one starts
//              once it finishes (replacing any request already queued)
//   stop       -> stopping (also cancels a queued analyze)
//   pause      paused -> paused
// Events:
//   {event: "snapshot", id, kind, iterations, seconds, plays: [...]}
//   {event: "finished", id, kind, stopped, valid, error?, plays: [...]}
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
