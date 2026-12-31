#ifndef ARENA_DEFS_H
#define ARENA_DEFS_H

// The settings file of the arena command, when its command names none.
#define ARENA_SETTINGS_DEFAULT_FILENAME "arena.txt"
// The word graph of CSW24 for WordSmog is CSW24_alpha.
#define ARENA_WORDSMOG_LEXICON_SUFFIX "_alpha"

enum {
  // How long the arena holds a request for a position when there is none. A
  // stop waits for it to be over.
  ARENA_ASK_WAIT_SECONDS = 5,
  // The games whose inferences are kept at once. A worker is given two.
  ARENA_NUM_KEPT_GAMES = 4,
  // The play chosen, the best static one if that is refused, and then a pass.
  ARENA_NUM_ATTEMPTS = 3,
  // The plays and inferred leaves shown with a play.
  ARENA_MAX_SHOWN_PLAYS = 15,
  ARENA_MAX_SHOWN_LEAVES = 15,
};

// Clock time never planned for: what a position takes to load and a play to
// send, beyond what the last ones were seen to take.
#define ARENA_CLOCK_RESERVE_SECONDS 0.15
// With less than this on the clock nothing is noted for the next turn, which
// takes some hundredths of a second.
#define ARENA_MIN_SECONDS_FOR_NOTES 2.0

#endif
