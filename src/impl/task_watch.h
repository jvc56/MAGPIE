#ifndef TASK_WATCH_H
#define TASK_WATCH_H

// What a contribute run is doing, for someone watching it: the task it is on,
// and one game (or both games of a pair), or one opening rack, at a time.
//
// The run's threads write to it and the viewer's reads it, each under its
// lock. A task may play thousands of games a second, so nothing is recorded
// until the viewer asks (task_watch_want_next), and then only the next game or
// rack to start, whole, for the viewer to show at its own pace. A run no one
// watches has no TaskWatch, and autoplay calls nothing; one whose viewer has
// not asked for anything reads two flags a move.
//
// A task whose searching players play one game at a time can take minutes over
// each. The game such a task is on is always recorded, so that a viewer who
// asks partway through it gets it at once, from its first move, rather than
// waiting for the next.
//
// Watching changes nothing the task computes: a followed game's moves are
// replayed on a copy.

#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/rack.h"
#include "../util/string_util.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct TaskWatch TaskWatch;

TaskWatch *task_watch_create(void);
void task_watch_destroy(TaskWatch *watch);

// Viewer: done with `seen`, the id of what was followed last (0 for nothing
// yet), it wants another game or rack in its place: the game being played, in
// a task that plays one at a time, else the next to start. Nothing changes
// while that one is still being played, or if another has been followed since:
// asking again until the next one's id appears misses nothing.
void task_watch_want_next(TaskWatch *watch, int64_t seen);

// Adds the watch's state to an open JSON object:
//   "task": {"number", "name", "type", "oneAtATime"}, absent between tasks
//   "completed": the tasks submitted and accepted
//   "follow": what is followed, absent until the first:
//     "id": bumped with each game, pair or rack followed
//     "task": the number of its task
//     "over": whether it has ended
//     "games": [{"gcg", "over"}], one, or a pair's two
//     or "rack", "gcg" (the game before it), "index" (from 0), "count", and,
//     once over, "moves" (as an opening-rack result reports them, best first)
void task_watch_add_json(TaskWatch *watch, StringBuilder *sb, bool *first);

// The run: a task claimed, and one let go of, submitted or not.
void task_watch_start_task(TaskWatch *watch, int number, const char *name,
                           const char *type);
void task_watch_end_task(TaskWatch *watch, int completed);

// What the task's games are played with, for their GCGs, and what each player
// is ("static"), by player index; and whether searching players play its games
// (or pairs) one at a time. Before the first game or rack, and before the
// threads that play them start.
void task_watch_set_rules(TaskWatch *watch, const char *lexicon,
                          const char *board_layout, const char *distribution,
                          const char *variant, const char *player1,
                          const char *player2, bool one_at_a_time);

// An autoplay_move_observer_t, with a TaskWatch as its data.
void task_watch_observe_move(void *data, int worker_index, const Game *game,
                             const Move *move, const Rack *leave,
                             uint64_t game_number, int pair_game_number,
                             int turn_number);

// An opening rack about to be analyzed, the index-th (from 0) of count, and
// whether it is followed; if it is, its ranked plays when it is done, as the
// "moves" field an opening-rack result gives them.
bool task_watch_start_rack(TaskWatch *watch, const char *rack, int index,
                           int count);
void task_watch_finish_rack(TaskWatch *watch, const char *moves_field);

#endif
