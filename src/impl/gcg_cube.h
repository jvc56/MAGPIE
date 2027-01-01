#ifndef GCG_CUBE_H
#define GCG_CUBE_H

#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../util/io_util.h"
#include "../util/string_util.h"

// The doubling cube in GCG files (see cube.h). GCG has no lines for it, and
// programs refuse lines they don't know, so it is written in lines that any of
// them can read: descriptions and notes that begin with "cube:".
//
//   #description cube: limit 64
//     The game has a cube. Without this line, nothing else is taken as one.
//   #description cube: limit 64, match to 10, score -3
//     It is also part of a match to 10 (see CubeMatch in cube.h), in which
//     player 1 was 3 points behind before it.
//   #note cube: doubled to 2, accepted
//     After a play, exchange or pass: that turn began with a double.
//   #note cube: josh doubled to 4, declined
//     After the last event: a double that no turn has followed, which was
//     "accepted" or "declined", or with neither has no answer yet. It is a
//     description in a game without events, where a note can't be.

// Adds the description lines.
void gcg_cube_add_header(StringBuilder *gcg_sb, const GameHistory *history);
// Adds the notes of the event, which goes before them.
void gcg_cube_add_notes(StringBuilder *gcg_sb, const GameHistory *history,
                        int event_index);

// Takes the lines out of the history's description and notes and sets its
// doubles from them. Leaves a history without a limit line as it is. Pushes an
// error if the rules don't allow a double, or a value doesn't follow from the
// ones before it. game has all of the history's events played.
void gcg_cube_read(GameHistory *history, const Game *game,
                   ErrorStack *error_stack);

#endif
