#include "gcg_cube.h"

#include "../def/game_defs.h"
#include "../ent/cube.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define GCG_CUBE_PREFIX "cube: "
#define GCG_CUBE_LIMIT "limit "
#define GCG_CUBE_MATCH ", match to "
#define GCG_CUBE_CRAWFORD_AHEAD ", Crawford game ahead"
#define GCG_CUBE_CRAWFORD_GAME ", Crawford game"
#define GCG_CUBE_CRAWFORD_PLAYED ", Crawford game played"
#define GCG_CUBE_SCORE ", score "
#define GCG_CUBE_DOUBLED "doubled to "
#define GCG_CUBE_ACCEPTED ", accepted"
#define GCG_CUBE_DECLINED ", declined"

typedef enum {
  // Not a cube line.
  GCG_CUBE_LINE_NONE,
  GCG_CUBE_LINE_LIMIT,
  // The turn before the line began with an accepted double.
  GCG_CUBE_LINE_TURN,
  // A double at the end of the game.
  GCG_CUBE_LINE_LAST_OFFER,
} gcg_cube_line_t;

typedef struct GCGCubeLine {
  gcg_cube_line_t type;
  int value;
  CubeMatch match;
  cube_offer_t offer;
  int doubler_index;
} GCGCubeLine;

static void add_last_offer(StringBuilder *gcg_sb, const GameHistory *history,
                           const char *pragma, const int value) {
  string_builder_add_formatted_string(
      gcg_sb, "#%s %s%s %s%d", pragma, GCG_CUBE_PREFIX,
      game_history_player_get_nickname(history,
                                       game_history_get_last_doubler(history)),
      GCG_CUBE_DOUBLED, value);
  const cube_offer_t offer = game_history_get_last_offer(history);
  if (offer == CUBE_OFFER_ACCEPTED) {
    string_builder_add_string(gcg_sb, GCG_CUBE_ACCEPTED);
  } else if (offer == CUBE_OFFER_DECLINED) {
    string_builder_add_string(gcg_sb, GCG_CUBE_DECLINED);
  }
  string_builder_add_string(gcg_sb, "\n");
}

// For a match that has a Crawford game.
static const char *get_crawford_suffix(const CubeMatch *match) {
  if (match->crawford == CUBE_CRAWFORD_PLAYED) {
    return GCG_CUBE_CRAWFORD_PLAYED;
  }
  return cube_match_is_crawford_game(match) ? GCG_CUBE_CRAWFORD_GAME
                                            : GCG_CUBE_CRAWFORD_AHEAD;
}

void gcg_cube_add_header(StringBuilder *gcg_sb, const GameHistory *history) {
  const int limit = game_history_get_cube_limit(history);
  if (limit == CUBE_LIMIT_OFF) {
    return;
  }
  string_builder_add_formatted_string(gcg_sb, "#description %s%s%d",
                                      GCG_CUBE_PREFIX, GCG_CUBE_LIMIT, limit);
  const CubeMatch *match = game_history_get_cube_match(history);
  if (match->target != CUBE_MATCH_OFF) {
    string_builder_add_formatted_string(gcg_sb, "%s%d%s%d", GCG_CUBE_MATCH,
                                        match->target, GCG_CUBE_SCORE,
                                        match->p0_score);
    if (match->crawford != CUBE_CRAWFORD_OFF) {
      string_builder_add_string(gcg_sb, get_crawford_suffix(match));
    }
  }
  string_builder_add_string(gcg_sb, "\n");
  if (game_history_get_num_events(history) == 0 &&
      game_history_get_last_offer(history) != CUBE_OFFER_NONE) {
    add_last_offer(gcg_sb, history, "description", CUBE_MIN_LIMIT);
  }
}

void gcg_cube_add_notes(StringBuilder *gcg_sb, const GameHistory *history,
                        const int event_index) {
  if (game_history_get_cube_limit(history) == CUBE_LIMIT_OFF) {
    return;
  }
  // The value after the doubles up to this event.
  int value = 1;
  for (int prev_event_index = 0; prev_event_index <= event_index;
       prev_event_index++) {
    if (game_event_get_began_with_double(
            game_history_get_event(history, prev_event_index))) {
      value *= 2;
    }
  }
  if (game_event_get_began_with_double(
          game_history_get_event(history, event_index))) {
    string_builder_add_formatted_string(gcg_sb, "#note %s%s%d%s\n",
                                        GCG_CUBE_PREFIX, GCG_CUBE_DOUBLED,
                                        value, GCG_CUBE_ACCEPTED);
  }
  if (event_index == game_history_get_num_events(history) - 1 &&
      game_history_get_last_offer(history) != CUBE_OFFER_NONE) {
    add_last_offer(gcg_sb, history, "note", value * 2);
  }
}

// Reads the number that text begins with, up to CUBE_MAX_LIMIT, and moves text
// past it.
static bool read_value(const char **text, int *value) {
  const char *digit = *text;
  int number = 0;
  while (*digit >= '0' && *digit <= '9') {
    number = number * 10 + (*digit - '0');
    if (number > CUBE_MAX_LIMIT) {
      return false;
    }
    digit++;
  }
  if (digit == *text) {
    return false;
  }
  *text = digit;
  *value = number;
  return true;
}

// Moves text past prefix, if it begins with it.
static bool skip_prefix(const char **text, const char *prefix) {
  if (!has_prefix(prefix, *text)) {
    return false;
  }
  *text += string_length(prefix);
  return true;
}

// Reads the match that a limit line may end with.
static bool read_match(const char *text, CubeMatch *match) {
  if (*text == '\0') {
    return true;
  }
  if (!skip_prefix(&text, GCG_CUBE_MATCH) ||
      !read_value(&text, &match->target) ||
      !skip_prefix(&text, GCG_CUBE_SCORE)) {
    return false;
  }
  const bool is_negative = skip_prefix(&text, "-");
  if (!read_value(&text, &match->p0_score)) {
    return false;
  }
  if (is_negative) {
    match->p0_score = -match->p0_score;
  }
  if (*text == '\0') {
    return true;
  }
  match->crawford = strings_equal(text, GCG_CUBE_CRAWFORD_PLAYED)
                        ? CUBE_CRAWFORD_PLAYED
                        : CUBE_CRAWFORD_AHEAD;
  // The score says whether this is the Crawford game.
  return strings_equal(text, get_crawford_suffix(match));
}

static GCGCubeLine parse_cube_line(const GameHistory *history,
                                   const char *line) {
  GCGCubeLine cube_line = {.type = GCG_CUBE_LINE_NONE,
                           .value = 0,
                           .match = {.target = CUBE_MATCH_OFF},
                           .offer = CUBE_OFFER_NONE,
                           .doubler_index = CUBE_NO_PLAYER};
  const GCGCubeLine no_cube_line = cube_line;
  if (!skip_prefix(&line, GCG_CUBE_PREFIX)) {
    return no_cube_line;
  }
  if (skip_prefix(&line, GCG_CUBE_LIMIT)) {
    cube_line.type = GCG_CUBE_LINE_LIMIT;
    return read_value(&line, &cube_line.value) &&
                   read_match(line, &cube_line.match)
               ? cube_line
               : no_cube_line;
  }
  if (skip_prefix(&line, GCG_CUBE_DOUBLED)) {
    cube_line.type = GCG_CUBE_LINE_TURN;
    return read_value(&line, &cube_line.value) &&
                   strings_equal(line, GCG_CUBE_ACCEPTED)
               ? cube_line
               : no_cube_line;
  }
  for (int player_index = 0; player_index < 2; player_index++) {
    const char *rest = line;
    if (!skip_prefix(&rest,
                     game_history_player_get_nickname(history, player_index)) ||
        !skip_prefix(&rest, " " GCG_CUBE_DOUBLED) ||
        !read_value(&rest, &cube_line.value)) {
      continue;
    }
    if (*rest == '\0') {
      cube_line.offer = CUBE_OFFER_PENDING;
    } else if (strings_equal(rest, GCG_CUBE_ACCEPTED)) {
      cube_line.offer = CUBE_OFFER_ACCEPTED;
    } else if (strings_equal(rest, GCG_CUBE_DECLINED)) {
      cube_line.offer = CUBE_OFFER_DECLINED;
    } else {
      continue;
    }
    cube_line.type = GCG_CUBE_LINE_LAST_OFFER;
    cube_line.doubler_index = player_index;
    return cube_line;
  }
  return no_cube_line;
}

// Finds the line of the given type in text. Returns text without it, which the
// caller owns, or NULL if there is none. found gets the last of several.
static char *take_cube_line(const GameHistory *history, const char *text,
                            const gcg_cube_line_t type, GCGCubeLine *found) {
  found->type = GCG_CUBE_LINE_NONE;
  if (!text) {
    return NULL;
  }
  StringBuilder *kept = string_builder_create();
  const char *start = text;
  while (*start) {
    const char *end = strchr(start, '\n');
    const size_t length = end ? (size_t)(end - start) : string_length(start);
    char *line = get_substring(start, 0, (int)length);
    const GCGCubeLine cube_line = parse_cube_line(history, line);
    if (cube_line.type == type) {
      *found = cube_line;
    } else {
      string_builder_add_string(kept, line);
      if (end) {
        string_builder_add_char(kept, '\n');
      }
    }
    free(line);
    start = end ? end + 1 : start + length;
  }
  if (found->type == GCG_CUBE_LINE_NONE) {
    string_builder_destroy(kept);
    return NULL;
  }
  return string_builder_dump_and_destroy(kept, NULL);
}

static void take_description_line(GameHistory *history,
                                  const gcg_cube_line_t type,
                                  GCGCubeLine *found) {
  char *description = take_cube_line(
      history, game_history_get_description(history), type, found);
  if (!description) {
    return;
  }
  // The line after the one taken may have been the last.
  const size_t length = string_length(description);
  if (length > 0 && description[length - 1] == '\n') {
    description[length - 1] = '\0';
  }
  game_history_set_description(history, description);
  free(description);
}

static void take_note_line(const GameHistory *history, GameEvent *event,
                           const gcg_cube_line_t type, GCGCubeLine *found) {
  char *note = take_cube_line(history, game_event_get_note(event), type, found);
  if (note) {
    game_event_set_note(event, note);
    free(note);
  }
}

static void push_invalid_double(ErrorStack *error_stack,
                                const GCGCubeLine *cube_line,
                                const int num_events_before) {
  error_stack_push(
      error_stack, ERROR_STATUS_GCG_PARSE_INVALID_DOUBLE,
      get_formatted_string("the double to %d after event %d is not allowed",
                           cube_line->value, num_events_before));
}

// Doubles cube as the line says, or returns false if that isn't allowed.
static bool double_as_recorded(Cube *cube, const GCGCubeLine *cube_line,
                               const int player_index) {
  if (cube_get_double_status(cube, player_index) != CUBE_DOUBLE_ALLOWED ||
      cube_get_offered_value(cube) != cube_line->value) {
    return false;
  }
  cube_double(cube, player_index);
  return true;
}

void gcg_cube_read(GameHistory *history, const Game *game,
                   ErrorStack *error_stack) {
  GCGCubeLine cube_line;
  take_description_line(history, GCG_CUBE_LINE_LIMIT, &cube_line);
  if (cube_line.type == GCG_CUBE_LINE_NONE) {
    return;
  }
  if (cube_line.value == CUBE_LIMIT_OFF ||
      !cube_limit_is_valid(cube_line.value)) {
    error_stack_push(error_stack, ERROR_STATUS_INVALID_CUBE_LIMIT,
                     get_formatted_string("invalid doubling cube limit: %d",
                                          cube_line.value));
    return;
  }
  if (!cube_match_is_valid(&cube_line.match)) {
    error_stack_push(
        error_stack, ERROR_STATUS_INVALID_CUBE_MATCH,
        get_formatted_string("invalid doubling cube match: to %d, score %d",
                             cube_line.match.target, cube_line.match.p0_score));
    return;
  }
  game_history_set_cube_limit(history, cube_line.value);
  game_history_set_cube_match(history, &cube_line.match);

  Cube cube;
  cube_reset(&cube, cube_line.value);
  cube.match = cube_line.match;
  const int num_events = game_history_get_num_events(history);
  GCGCubeLine last_offer = {.type = GCG_CUBE_LINE_NONE};
  if (num_events == 0) {
    take_description_line(history, GCG_CUBE_LINE_LAST_OFFER, &last_offer);
  }
  for (int event_index = 0; event_index < num_events; event_index++) {
    GameEvent *event = game_history_get_event(history, event_index);
    if (event_index == num_events - 1) {
      take_note_line(history, event, GCG_CUBE_LINE_LAST_OFFER, &last_offer);
    }
    take_note_line(history, event, GCG_CUBE_LINE_TURN, &cube_line);
    if (cube_line.type == GCG_CUBE_LINE_NONE) {
      continue;
    }
    if (!game_event_is_move_type(event) ||
        !double_as_recorded(&cube, &cube_line,
                            game_event_get_player_index(event))) {
      push_invalid_double(error_stack, &cube_line, event_index);
      return;
    }
    cube_accept(&cube);
    cube_finish_turn(&cube);
    game_event_set_began_with_double(event, true);
  }
  if (last_offer.type == GCG_CUBE_LINE_NONE) {
    return;
  }
  if (game_get_game_end_reason(game) != GAME_END_REASON_NONE ||
      last_offer.doubler_index != game_get_player_on_turn_index(game) ||
      !double_as_recorded(&cube, &last_offer, last_offer.doubler_index)) {
    push_invalid_double(error_stack, &last_offer, num_events);
    return;
  }
  game_history_set_last_offer(history, last_offer.offer,
                              last_offer.doubler_index);
}
