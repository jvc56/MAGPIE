#ifndef ARENA_CLIENT_H
#define ARENA_CLIENT_H

// Playing in an arena: a server that keeps a queue of positions for bots to
// solve. The arena command asks it for one over HTTP, answers with a play, and
// asks again, so the bot runs here, on this computer's processors and data,
// and nothing connects to it.
//
// This module owns the HTTP, the JSON and the settings file. As with
// contribute.h, it knows nothing of Config: config.c owns the loop
// (impl_arena) and does the thinking.
//
// The clock of a position runs from when it is handed out until the answer
// arrives, so what a bot must load first is announced apart, as rules to
// prepare for, while no clock runs.

#include "../ent/thread_control.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct ArenaSettings {
  char *server_url;
  char *api_key;
  // What this way of playing is called. Ratings belong to a bot's name and
  // version together. NULL for MAGPIE's own version.
  char *version;
  // Tells this process from others that play as the same bot and version.
  char *worker;
  // Comma-separated. NULL lexica for the one that is loaded.
  char *lexica;
  char *variants;
  // Whether to show what the search behind each play found, and what computer
  // it ran on.
  bool shows_thinking;
  bool shows_machine;
} ArenaSettings;

// Reads a settings file: a setting and its value on each line, and comments
// from a '#' at the start of a line. NULL path for arena.txt in the working
// directory. The key is in a file because a command line ends up in the shell's
// history and in the list of processes.
ArenaSettings *arena_settings_load(const char *path, ErrorStack *error_stack);
ArenaSettings *arena_settings_parse(const char *text, const char *source,
                                    ErrorStack *error_stack);
void arena_settings_destroy(ArenaSettings *settings);

// The rules a position is played under. The names are safe to use in a file
// name and in a command (see arena_is_plain_name).
typedef struct ArenaRules {
  const char *variant;
  const char *lexicon;
  // The SHA-256 of the arena's own file of it, or NULL.
  const char *lexicon_sha256;
  const char *letters;
  const char *layout;
  double initial_seconds;
  double increment_seconds;
  // The length of an overtime penalty period. 0 for no overtime.
  double overtime_period_seconds;
} ArenaRules;

typedef struct ArenaPosition {
  const char *game_id;
  int64_t version;
  ArenaRules rules;
  // The player's rack.
  const char *rack;
  // What is left on the player's clock, below zero in overtime, when the arena
  // sent the position, and when that arrived here.
  double clock_seconds;
  int64_t received_ns;
  int tiles_in_bag;
  // What was noted with the last answer in this game, by this process or
  // another, or NULL.
  const char *notes;
  // The game so far. Tiles of the opponent's that nobody has seen are unknown
  // ones in it.
  char *gcg;
  // Whether a play may be made. If not the opponent has played out, and there
  // is only passing, to accept that, or a challenge.
  bool can_move;
  bool can_challenge;
  // If the opponent's last play may be challenged: the game before it, and the
  // play as records have it ("8G S...TER").
  char *gcg_before_play;
  char *challengeable_move;
} ArenaPosition;

typedef struct ArenaClient ArenaClient;

// Takes the settings over. `lexica_json` is the array of the lexica it has, as
// "name:sha256" strings, and `machine_json` what computer this is or NULL;
// both are copied.
ArenaClient *arena_client_create(ArenaSettings *settings,
                                 const char *default_version, int board_dim,
                                 const char *lexica_json,
                                 const char *machine_json,
                                 ThreadControl *thread_control);
void arena_client_destroy(ArenaClient *client);
const char *arena_client_get_version(const ArenaClient *client);

typedef enum {
  // Nothing to do in the time the arena had the request wait.
  ARENA_ASK_NOTHING,
  // arena_client_get_rules has rules to load the data for.
  ARENA_ASK_PREPARE,
  // arena_client_get_position has a position, and its clock is running.
  ARENA_ASK_POSITION,
  // The user stopped the command.
  ARENA_ASK_STOPPED,
  // The error stack says why.
  ARENA_ASK_FAILED,
} arena_ask_t;

// Asks for something to do. An arena that doesn't answer is asked again until
// it does.
arena_ask_t arena_client_ask(ArenaClient *client, ErrorStack *error_stack);
// Both hold until the next arena_client_ask.
const ArenaRules *arena_client_get_rules(const ArenaClient *client);
const ArenaPosition *arena_client_get_position(const ArenaClient *client);
// Says from now on that the data for arena_client_get_rules is loaded, and no
// other: MAGPIE holds one set of it at a time.
void arena_client_set_prepared(ArenaClient *client);

typedef enum {
  ARENA_ANSWER_TAKEN,
  // The position is no longer the player's to answer, as when its time ran out
  // or an answer whose reply was lost had arrived.
  ARENA_ANSWER_LATE,
  // It is against the rules. The clock is still running.
  ARENA_ANSWER_REFUSED,
  // The error stack says why.
  ARENA_ANSWER_FAILED,
} arena_answer_t;

// Answers the position: `action` is "move", with `move` in the arena's
// notation, or "challenge". `thinking_json` may be NULL, and so may `notes`,
// which leaves the game's last ones as they were.
arena_answer_t arena_client_answer(ArenaClient *client, const char *action,
                                   const char *move, const char *thinking_json,
                                   const char *notes, ErrorStack *error_stack);

// The seconds of the clock to leave out of what is planned for the position
// now: those gone by since it arrived, those answers were seen to take on the
// way for this turn and the ones to come, and a reserve.
double arena_client_get_reserve_seconds(const ArenaClient *client);

// The games answered so far, for the lines the command prints.
int arena_client_get_num_answers(const ArenaClient *client);

// Whether a name from the arena is only letters, digits, '-', '_', '+' and
// '.', and doesn't start with a '.', so that it can go in a path or command.
bool arena_is_plain_name(const char *name);

// The game record of the first num_events events of a position's JSON, for
// MAGPIE to load. Exposed for tests.
char *arena_write_gcg(const JsonValue *view, int num_events,
                      ErrorStack *error_stack);

#endif
