#include "task_watch.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../str/move_string.h"
#include "../str/rack_string.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "gameplay.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

enum {
  // The games of a pair.
  TASK_WATCH_MAX_GAMES = 2,
};

typedef enum {
  // Nothing is recorded: the viewer has what it asked for.
  TASK_WATCH_IDLE,
  // The next game or rack to start is followed.
  TASK_WATCH_WANTS_NEXT,
  TASK_WATCH_FOLLOWS_GAME,
  TASK_WATCH_FOLLOWS_RACK,
} task_watch_state_t;

typedef struct WatchedGame {
  // The GCG up to the last move; NULL for no game.
  StringBuilder *gcg;
  // The player index #player1 is, the one who started.
  int first_player_index;
  // The rack of the player on turn, as the GCG's #rack line.
  char *rack_line;
  bool over;
} WatchedGame;

// A game, or a pair's two, and where it is played.
typedef struct WatchedGames {
  int task_number;
  int worker_index;
  uint64_t game_number;
  WatchedGame games[TASK_WATCH_MAX_GAMES];
} WatchedGames;

struct TaskWatch {
  // Guards everything but `state`.
  cpthread_mutex_t mutex;
  // A task_watch_state_t. Written under the mutex, and read without it to pass
  // over the moves of games that aren't followed.
  atomic_int state;
  int completed;
  // The task the run is on; a NULL name between tasks.
  int task_number;
  char *task_name;
  char *task_type;
  // Its rules, as GCG header lines, and its players.
  char *rules;
  char *player_descriptions[2];
  // Searching players play the task's games one at a time. Written under the
  // mutex while no worker runs, so the workers read it without.
  bool one_at_a_time;
  // What is followed, or was last: 0 for nothing yet.
  int64_t follow_id;
  WatchedGames followed;
  // The game being played, when it isn't the one followed and the task plays
  // one at a time: the next to follow. Its first game has no GCG for none.
  WatchedGames unasked;
  // A rack, NULL for games.
  char *rack;
  int rack_index;
  int rack_count;
  char *rack_moves;
};

TaskWatch *task_watch_create(void) {
  TaskWatch *watch = calloc_or_die(1, sizeof(TaskWatch));
  cpthread_mutex_init(&watch->mutex);
  atomic_init(&watch->state, TASK_WATCH_IDLE);
  return watch;
}

static void clear_games(WatchedGames *watched_games) {
  for (int game_idx = 0; game_idx < TASK_WATCH_MAX_GAMES; game_idx++) {
    string_builder_destroy(watched_games->games[game_idx].gcg);
    free(watched_games->games[game_idx].rack_line);
  }
  *watched_games = (WatchedGames){0};
}

// Forgets what was followed. Under the lock.
static void clear_follow(TaskWatch *watch) {
  clear_games(&watch->followed);
  free(watch->rack);
  watch->rack = NULL;
  free(watch->rack_moves);
  watch->rack_moves = NULL;
}

static void clear_task(TaskWatch *watch) {
  clear_games(&watch->unasked);
  watch->one_at_a_time = false;
  free(watch->task_name);
  watch->task_name = NULL;
  free(watch->task_type);
  watch->task_type = NULL;
  free(watch->rules);
  watch->rules = NULL;
  for (int player_index = 0; player_index < 2; player_index++) {
    free(watch->player_descriptions[player_index]);
    watch->player_descriptions[player_index] = NULL;
  }
}

void task_watch_destroy(TaskWatch *watch) {
  if (!watch) {
    return;
  }
  clear_follow(watch);
  clear_task(watch);
  free(watch);
}

static task_watch_state_t get_state(TaskWatch *watch) {
  return (task_watch_state_t)atomic_load_explicit(&watch->state,
                                                  memory_order_acquire);
}

static void set_state(TaskWatch *watch, task_watch_state_t state) {
  atomic_store_explicit(&watch->state, state, memory_order_release);
}

void task_watch_want_next(TaskWatch *watch, int64_t seen) {
  cpthread_mutex_lock(&watch->mutex);
  if (get_state(watch) == TASK_WATCH_IDLE && watch->follow_id == seen) {
    if (watch->unasked.games[0].gcg) {
      clear_follow(watch);
      watch->follow_id++;
      watch->followed = watch->unasked;
      watch->unasked = (WatchedGames){0};
      set_state(watch, TASK_WATCH_FOLLOWS_GAME);
    } else {
      set_state(watch, TASK_WATCH_WANTS_NEXT);
    }
  }
  cpthread_mutex_unlock(&watch->mutex);
}

// Ends the game or rack followed, if one is, however far it got.
static void end_follow(TaskWatch *watch) {
  const task_watch_state_t state = get_state(watch);
  if (state != TASK_WATCH_FOLLOWS_GAME && state != TASK_WATCH_FOLLOWS_RACK) {
    return;
  }
  for (int game_idx = 0; game_idx < TASK_WATCH_MAX_GAMES; game_idx++) {
    watch->followed.games[game_idx].over = true;
  }
  set_state(watch, TASK_WATCH_IDLE);
}

void task_watch_start_task(TaskWatch *watch, int number, const char *name,
                           const char *type) {
  cpthread_mutex_lock(&watch->mutex);
  end_follow(watch);
  clear_task(watch);
  watch->task_number = number;
  watch->task_name = string_duplicate(name ? name : "");
  watch->task_type = string_duplicate(type ? type : "");
  cpthread_mutex_unlock(&watch->mutex);
}

void task_watch_end_task(TaskWatch *watch, int completed) {
  cpthread_mutex_lock(&watch->mutex);
  end_follow(watch);
  clear_task(watch);
  watch->completed = completed;
  cpthread_mutex_unlock(&watch->mutex);
}

void task_watch_set_rules(TaskWatch *watch, const char *lexicon,
                          const char *board_layout, const char *distribution,
                          const char *variant, const char *player1,
                          const char *player2, bool one_at_a_time) {
  cpthread_mutex_lock(&watch->mutex);
  watch->one_at_a_time = one_at_a_time;
  free(watch->rules);
  watch->rules =
      get_formatted_string("#character-encoding UTF-8\n"
                           "#lexicon %s\n"
                           "#game-type %s\n"
                           "#board-layout %s\n"
                           "#tile-distribution %s\n",
                           lexicon, variant, board_layout, distribution);
  const char *players[2] = {player1, player2};
  for (int player_index = 0; player_index < 2; player_index++) {
    free(watch->player_descriptions[player_index]);
    watch->player_descriptions[player_index] =
        string_duplicate(players[player_index]);
  }
  cpthread_mutex_unlock(&watch->mutex);
}

// The GCG's header: the player who starts is #player1, under the name of
// their own player index, which a pair's two games swap.
static void add_header(const TaskWatch *watch, StringBuilder *gcg,
                       int first_player_index) {
  string_builder_add_string(gcg, watch->rules ? watch->rules : "");
  for (int seat = 0; seat < 2; seat++) {
    const int player_index =
        seat == 0 ? first_player_index : 1 - first_player_index;
    const char *description = watch->player_descriptions[player_index];
    string_builder_add_formatted_string(gcg, "#player%d p%d P%d %s\n", seat + 1,
                                        player_index + 1, player_index + 1,
                                        description ? description : "MAGPIE");
  }
}

static int player_score(const Game *game, int player_index) {
  return equity_to_int(player_get_score(game_get_player(game, player_index)));
}

static const Rack *player_rack(const Game *game, int player_index) {
  return player_get_rack(game_get_player(game, player_index));
}

// The lines a finished game's GCG ends with: the other player's tiles for the
// one who went out, or each player's own after too many scoreless turns.
static void add_end(StringBuilder *gcg, const Game *finished,
                    const int scores_before[2]) {
  const LetterDistribution *ld = game_get_ld(finished);
  for (int player_index = 0; player_index < 2; player_index++) {
    const int score = player_score(finished, player_index);
    const int change = score - scores_before[player_index];
    if (change > 0) {
      string_builder_add_formatted_string(gcg, ">p%d: (", player_index + 1);
      string_builder_add_rack(gcg, player_rack(finished, 1 - player_index), ld,
                              true);
      string_builder_add_formatted_string(gcg, ") +%d %d\n", change, score);
    } else if (change < 0) {
      string_builder_add_formatted_string(gcg, ">p%d: ", player_index + 1);
      string_builder_add_rack(gcg, player_rack(finished, player_index), ld,
                              true);
      string_builder_add_string(gcg, " (");
      string_builder_add_rack(gcg, player_rack(finished, player_index), ld,
                              true);
      string_builder_add_formatted_string(gcg, ") %d %d\n", change, score);
    }
  }
}

// The rack of the player on turn, as the GCG's #rack line.
static char *rack_line(const WatchedGame *watched, const Game *game) {
  const int player_index = game_get_player_on_turn_index(game);
  const int seat = player_index == watched->first_player_index ? 1 : 2;
  StringBuilder *line = string_builder_create();
  string_builder_add_formatted_string(line, "#rack%d ", seat);
  string_builder_add_rack(line, player_rack(game, player_index),
                          game_get_ld(game), true);
  string_builder_add_char(line, '\n');
  return string_builder_dump_and_destroy(line, NULL);
}

// Adds a move to the followed game's GCG, and what it led to: the other
// player's rack, or the end of the game.
static void add_move(WatchedGame *watched, const Game *game, const Move *move) {
  const LetterDistribution *ld = game_get_ld(game);
  const int player_index = game_get_player_on_turn_index(game);
  string_builder_add_formatted_string(watched->gcg, ">p%d: ", player_index + 1);
  string_builder_add_rack(watched->gcg, player_rack(game, player_index), ld,
                          true);
  string_builder_add_char(watched->gcg, ' ');
  string_builder_add_gcg_move(watched->gcg, move, ld, move_get_score(move));
  int scores[2] = {player_score(game, 0), player_score(game, 1)};
  scores[player_index] += equity_to_int(move_get_score(move));
  string_builder_add_formatted_string(watched->gcg, " %d\n",
                                      scores[player_index]);
  // The game itself is played on after this returns: a copy, drawing the same
  // tiles, says what comes next.
  Game *after = game_duplicate(game);
  play_move(move, after, NULL);
  free(watched->rack_line);
  watched->rack_line = NULL;
  if (game_over(after)) {
    add_end(watched->gcg, after, scores);
    watched->over = true;
  } else {
    watched->rack_line = rack_line(watched, after);
  }
  game_destroy(after);
}

static void start_games(const TaskWatch *watch, WatchedGames *watched_games,
                        int worker_index, uint64_t game_number,
                        int pair_game_number) {
  clear_games(watched_games);
  watched_games->task_number = watch->task_number;
  watched_games->worker_index = worker_index;
  watched_games->game_number = game_number;
  // An unpaired game has no second one to wait for.
  watched_games->games[1].over = pair_game_number == 0;
}

// The record a move of this game goes in, started with the game's first move;
// NULL for a game that isn't recorded. Under the lock.
static WatchedGames *games_to_record(TaskWatch *watch, int worker_index,
                                     uint64_t game_number, int pair_game_number,
                                     bool is_first_move) {
  if (get_state(watch) == TASK_WATCH_FOLLOWS_GAME) {
    if (watch->followed.worker_index != worker_index) {
      return NULL;
    }
    if (watch->followed.game_number == game_number) {
      return &watch->followed;
    }
    // The worker has gone on to another game: this one was cut short, as a
    // leave generation's are before the bag is empty.
    end_follow(watch);
  }
  if (is_first_move && get_state(watch) == TASK_WATCH_WANTS_NEXT) {
    clear_follow(watch);
    watch->follow_id++;
    start_games(watch, &watch->followed, worker_index, game_number,
                pair_game_number);
    set_state(watch, TASK_WATCH_FOLLOWS_GAME);
    return &watch->followed;
  }
  if (!watch->one_at_a_time) {
    return NULL;
  }
  if (is_first_move) {
    start_games(watch, &watch->unasked, worker_index, game_number,
                pair_game_number);
    return &watch->unasked;
  }
  return watch->unasked.games[0].gcg &&
                 watch->unasked.game_number == game_number
             ? &watch->unasked
             : NULL;
}

void task_watch_observe_move(void *data, int worker_index, const Game *game,
                             const Move *move,
                             const Rack *leave __attribute__((unused)),
                             uint64_t game_number, int pair_game_number,
                             int turn_number) {
  TaskWatch *watch = (TaskWatch *)data;
  const task_watch_state_t seen = get_state(watch);
  const bool is_first_move = turn_number == 0 && pair_game_number <= 1;
  if (!watch->one_at_a_time && seen != TASK_WATCH_FOLLOWS_GAME &&
      (seen != TASK_WATCH_WANTS_NEXT || !is_first_move)) {
    return;
  }
  cpthread_mutex_lock(&watch->mutex);
  WatchedGames *watched_games = games_to_record(
      watch, worker_index, game_number, pair_game_number, is_first_move);
  if (!watched_games) {
    cpthread_mutex_unlock(&watch->mutex);
    return;
  }
  WatchedGame *watched = &watched_games->games[pair_game_number == 2 ? 1 : 0];
  if (!watched->gcg) {
    watched->gcg = string_builder_create();
    watched->first_player_index = game_get_player_on_turn_index(game);
    add_header(watch, watched->gcg, watched->first_player_index);
  }
  if (!watched->over) {
    add_move(watched, game, move);
  }
  if (watched_games->games[0].over && watched_games->games[1].over) {
    if (watched_games == &watch->followed) {
      set_state(watch, TASK_WATCH_IDLE);
    } else {
      // No one asked for it while it was played: the next is on its way.
      clear_games(watched_games);
    }
  }
  cpthread_mutex_unlock(&watch->mutex);
}

bool task_watch_start_rack(TaskWatch *watch, const char *rack, int index,
                           int count) {
  if (get_state(watch) != TASK_WATCH_WANTS_NEXT) {
    return false;
  }
  cpthread_mutex_lock(&watch->mutex);
  clear_follow(watch);
  watch->follow_id++;
  watch->followed.task_number = watch->task_number;
  watch->rack = string_duplicate(rack);
  watch->rack_index = index;
  watch->rack_count = count;
  WatchedGame *watched = &watch->followed.games[0];
  watched->gcg = string_builder_create();
  add_header(watch, watched->gcg, 0);
  watched->rack_line = get_formatted_string("#rack1 %s\n", rack);
  set_state(watch, TASK_WATCH_FOLLOWS_RACK);
  cpthread_mutex_unlock(&watch->mutex);
  return true;
}

void task_watch_finish_rack(TaskWatch *watch, const char *moves_field) {
  cpthread_mutex_lock(&watch->mutex);
  if (get_state(watch) == TASK_WATCH_FOLLOWS_RACK) {
    watch->rack_moves = string_duplicate(moves_field);
    end_follow(watch);
  }
  cpthread_mutex_unlock(&watch->mutex);
}

static void add_bool_field(StringBuilder *sb, const char *key, bool value,
                           bool *first) {
  json_write_raw_key(sb, key, first);
  string_builder_add_string(sb, value ? "true" : "false");
}

static void add_gcg_field(StringBuilder *sb, const WatchedGame *watched,
                          bool *first) {
  char *gcg =
      get_formatted_string("%s%s", string_builder_peek(watched->gcg),
                           watched->rack_line ? watched->rack_line : "");
  json_write_string_field(sb, "gcg", gcg, first);
  free(gcg);
}

static void add_follow_json(TaskWatch *watch, StringBuilder *sb, bool *first) {
  const task_watch_state_t state = get_state(watch);
  bool follow_first = true;
  json_write_raw_key(sb, "follow", first);
  json_write_object_start(sb);
  json_write_int_field(sb, "id", watch->follow_id, &follow_first);
  json_write_int_field(sb, "task", watch->followed.task_number, &follow_first);
  add_bool_field(sb, "over",
                 state != TASK_WATCH_FOLLOWS_GAME &&
                     state != TASK_WATCH_FOLLOWS_RACK,
                 &follow_first);
  if (watch->rack) {
    json_write_string_field(sb, "rack", watch->rack, &follow_first);
    add_gcg_field(sb, &watch->followed.games[0], &follow_first);
    json_write_int_field(sb, "index", watch->rack_index, &follow_first);
    json_write_int_field(sb, "count", watch->rack_count, &follow_first);
    if (watch->rack_moves) {
      string_builder_add_char(sb, ',');
      string_builder_add_string(sb, watch->rack_moves);
    }
  } else {
    json_write_array_start(sb, "games", &follow_first);
    bool any = false;
    for (int game_idx = 0; game_idx < TASK_WATCH_MAX_GAMES; game_idx++) {
      const WatchedGame *watched = &watch->followed.games[game_idx];
      if (!watched->gcg) {
        continue;
      }
      if (any) {
        string_builder_add_char(sb, ',');
      }
      any = true;
      bool game_first = true;
      json_write_object_start(sb);
      add_gcg_field(sb, watched, &game_first);
      add_bool_field(sb, "over", watched->over, &game_first);
      json_write_object_end(sb);
    }
    json_write_array_end(sb);
  }
  json_write_object_end(sb);
}

void task_watch_add_json(TaskWatch *watch, StringBuilder *sb, bool *first) {
  cpthread_mutex_lock(&watch->mutex);
  if (watch->task_name) {
    bool task_first = true;
    json_write_raw_key(sb, "task", first);
    json_write_object_start(sb);
    json_write_int_field(sb, "number", watch->task_number, &task_first);
    json_write_string_field(sb, "name", watch->task_name, &task_first);
    json_write_string_field(sb, "type", watch->task_type, &task_first);
    add_bool_field(sb, "oneAtATime", watch->one_at_a_time, &task_first);
    json_write_object_end(sb);
  }
  json_write_int_field(sb, "completed", watch->completed, first);
  if (watch->follow_id > 0) {
    add_follow_json(watch, sb, first);
  }
  cpthread_mutex_unlock(&watch->mutex);
}
