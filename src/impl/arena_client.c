#include "arena_client.h"

#include "../compat/chttp.h"
#include "../compat/ctime.h"
#include "../def/arena_defs.h"
#include "../def/game_history_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/thread_control.h"
#include "../util/http_client.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  HTTP_OK = 200,
  HTTP_NO_CONTENT = 204,
  HTTP_CONFLICT = 409,
  HTTP_UNPROCESSABLE = 422,
  // The most of what the arena says is wrong that is repeated.
  MAX_REASON_LENGTH = 300,
};

struct ArenaClient {
  ArenaSettings *settings;
  HttpClient *http;
  ThreadControl *thread_control;
  char *version;
  int board_dim;
  char *lexica_json;
  char *machine_json;
  // The key of the rules the data is loaded for, or NULL.
  char *prepared_key;
  // What the arena last sent, which the rules and the position point into.
  JsonValue *sent;
  const char *rules_key;
  ArenaRules rules;
  bool has_position;
  ArenaPosition position;
  // The seconds the last answer was on the way, there and back.
  double answer_seconds;
  int num_answers;
};

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

void arena_settings_destroy(ArenaSettings *settings) {
  if (!settings) {
    return;
  }
  free(settings->server_url);
  free(settings->api_key);
  free(settings->version);
  free(settings->worker);
  free(settings->lexica);
  free(settings->variants);
  free(settings);
}

static void set_text(char **setting, const char *value) {
  free(*setting);
  *setting = string_duplicate(value);
}

static bool set_switch(bool *setting, const char *value) {
  const bool is_true = strings_equal(value, "true");
  if (is_true || strings_equal(value, "false")) {
    *setting = is_true;
    return true;
  }
  return false;
}

// Whether the setting is one, with a value it can have.
static bool set_setting(ArenaSettings *settings, const char *name,
                        const char *value) {
  if (strings_equal(name, "server")) {
    set_text(&settings->server_url, value);
  } else if (strings_equal(name, "apikey")) {
    set_text(&settings->api_key, value);
  } else if (strings_equal(name, "version")) {
    set_text(&settings->version, value);
  } else if (strings_equal(name, "worker")) {
    set_text(&settings->worker, value);
  } else if (strings_equal(name, "lexica")) {
    set_text(&settings->lexica, value);
  } else if (strings_equal(name, "variants")) {
    set_text(&settings->variants, value);
  } else if (strings_equal(name, "thinking")) {
    return set_switch(&settings->shows_thinking, value);
  } else if (strings_equal(name, "machine")) {
    return set_switch(&settings->shows_machine, value);
  } else {
    return false;
  }
  return true;
}

// Whether an address is http://127.0.0.1 or http://localhost, with a port or
// not, and not merely the start of another host's name.
static bool is_on_this_computer(const char *url) {
  if (!url) {
    return false;
  }
  static const char *const hosts[] = {"http://127.0.0.1", "http://localhost"};
  for (size_t host_idx = 0; host_idx < sizeof(hosts) / sizeof(hosts[0]);
       host_idx++) {
    if (!has_prefix(hosts[host_idx], url)) {
      continue;
    }
    const char *rest = url + strlen(hosts[host_idx]);
    if (*rest == ':') {
      rest++;
      rest += strspn(rest, "0123456789");
    }
    if (*rest == '\0' || *rest == '/') {
      return true;
    }
  }
  return false;
}

ArenaSettings *arena_settings_parse(const char *text, const char *source,
                                    ErrorStack *error_stack) {
  ArenaSettings *settings =
      (ArenaSettings *)calloc_or_die(1, sizeof(ArenaSettings));
  settings->variants = string_duplicate("classic");
  settings->shows_thinking = true;
  settings->shows_machine = true;
  StringSplitter *lines = split_string_by_newline(text, false);
  const int num_lines = string_splitter_get_number_of_items(lines);
  for (int line_idx = 0;
       line_idx < num_lines && error_stack_is_empty(error_stack); line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    if (line[0] == '#' || is_string_empty_or_whitespace(line)) {
      continue;
    }
    StringSplitter *words = split_string_by_whitespace(line, true);
    // The value isn't repeated, as it could be a key on the wrong line.
    if (string_splitter_get_number_of_items(words) != 2 ||
        !set_setting(settings, string_splitter_get_item(words, 0),
                     string_splitter_get_item(words, 1))) {
      error_stack_push(
          error_stack, ERROR_STATUS_ARENA_SETTINGS,
          get_formatted_string("%s line %d isn't a setting and its value: "
                               "server, apikey, version, worker, lexica, "
                               "variants, thinking or machine",
                               source, line_idx + 1));
    }
    string_splitter_destroy(words);
  }
  string_splitter_destroy(lines);
  if (error_stack_is_empty(error_stack) &&
      (!settings->server_url || !settings->api_key)) {
    error_stack_push(
        error_stack, ERROR_STATUS_ARENA_SETTINGS,
        get_formatted_string("%s must have the arena's address and the bot's "
                             "key, as 'server https://...' and 'apikey ...'",
                             source));
  }
  if (!error_stack_is_empty(error_stack)) {
    arena_settings_destroy(settings);
    return NULL;
  }
  // The key goes with every request, so only an encrypted one, except to this
  // computer.
  if (!has_prefix("https://", settings->server_url) &&
      !is_on_this_computer(settings->server_url)) {
    error_stack_push(
        error_stack, ERROR_STATUS_ARENA_SETTINGS,
        get_formatted_string("%s: the server's address must start with "
                             "https://, since the key is sent to it",
                             source));
    arena_settings_destroy(settings);
    return NULL;
  }
  return settings;
}

ArenaSettings *arena_settings_load(const char *path, ErrorStack *error_stack) {
  const char *source = path ? path : ARENA_SETTINGS_DEFAULT_FILENAME;
  char *text = get_string_from_file(source, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(text);
    error_stack_push(
        error_stack, ERROR_STATUS_ARENA_SETTINGS,
        get_formatted_string("arena needs a settings file, %s, with lines "
                             "'server https://...' and 'apikey ...'",
                             source));
    return NULL;
  }
  ArenaSettings *settings = arena_settings_parse(text, source, error_stack);
  free(text);
  return settings;
}

// ---------------------------------------------------------------------------
// The game record
// ---------------------------------------------------------------------------

bool arena_is_plain_name(const char *name) {
  if (!name || name[0] == '\0' || name[0] == '.') {
    return false;
  }
  return strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                      "0123456789-_+.") == strlen(name);
}

// The bytes of the tile at `text`: a letter in UTF-8, or several in brackets.
static size_t get_tile_length(const char *text) {
  if (text[0] == '[') {
    const char *end = strchr(text, ']');
    return end ? (size_t)(end - text) + 1 : strlen(text);
  }
  size_t length = 1;
  while (((unsigned char)text[length] & 0xC0) == 0x80) {
    length++;
  }
  return length;
}

// How many tiles a play "S(CAT)TER" puts on the board. It goes to `written`, if
// that isn't NULL, as records have it: "S...TER".
static int read_play_tiles(const char *play, StringBuilder *written) {
  int num_tiles = 0;
  bool through = false;
  const char *at = play;
  while (*at != '\0') {
    if (*at == '(' || *at == ')') {
      through = *at == '(';
      at++;
      continue;
    }
    const size_t length = get_tile_length(at);
    if (!through) {
      num_tiles++;
    }
    if (written) {
      if (through) {
        string_builder_add_char(written, '.');
      } else {
        string_builder_add_formatted_string(written, "%.*s", (int)length, at);
      }
    }
    at += length;
  }
  return num_tiles;
}

// The part of a play after its square, or NULL for a pass or an exchange.
static const char *get_play_tiles(const char *move) {
  if (strings_equal(move, "pass") || has_prefix("ex.", move)) {
    return NULL;
  }
  const char *period = strchr(move, '.');
  return period ? period + 1 : NULL;
}

// The tiles of both players and in the bag as the record goes along, to tell
// how many of a rack nobody has seen.
typedef struct TileCounts {
  int in_bag;
  int on_rack[2];
} TileCounts;

static void count_play(TileCounts *counts, int seat, int num_tiles) {
  const int num_drawn = num_tiles < counts->in_bag ? num_tiles : counts->in_bag;
  counts->on_rack[seat] += num_drawn - num_tiles;
  counts->in_bag -= num_drawn;
}

static const char *get_event_type(const JsonValue *event) {
  const char *type = json_get_string_or_null(event, "type");
  return type ? type : "";
}

static TileCounts get_starting_counts(const JsonValue *view) {
  const JsonValue *events = json_object_get(view, "events");
  const JsonValue *tiles = json_object_get(view, "tiles");
  int num_tiles = json_get_int_or(view, "in_bag", 0) +
                  (int)json_array_get_int_or(tiles, 0, RACK_SIZE) +
                  (int)json_array_get_int_or(tiles, 1, RACK_SIZE);
  int num_last_played = 0;
  const int num_events = json_array_length(events);
  for (int event_idx = 0; event_idx < num_events; event_idx++) {
    const JsonValue *event = json_array_get(events, event_idx);
    if (strings_equal(get_event_type(event), "move")) {
      const char *move = json_get_string_or_null(event, "move");
      const char *play = move ? get_play_tiles(move) : NULL;
      num_last_played = play ? read_play_tiles(play, NULL) : 0;
      num_tiles += num_last_played;
    } else if (strings_equal(get_event_type(event), "challenge") &&
               json_get_bool_or(event, "success", false)) {
      num_tiles -= num_last_played;
    }
  }
  return (TileCounts){.in_bag = num_tiles - (2 * RACK_SIZE),
                      .on_rack = {RACK_SIZE, RACK_SIZE}};
}

// A rack of tiles that aren't known, as records have it.
static char *get_unknown_rack(int num_tiles) {
  StringBuilder *rack = string_builder_create();
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    string_builder_add_char(rack, GCG_UNKNOWN_TILE_CHAR);
  }
  return string_builder_dump_and_destroy(rack, NULL);
}

static void push_malformed(ErrorStack *error_stack, const char *what) {
  error_stack_push(error_stack, ERROR_STATUS_ARENA_SERVER_ERROR,
                   get_formatted_string(
                       "the arena sent a position without a good %s", what));
}

// Adds the line of a move, and returns the rack it gives, for the caller to
// free.
static char *add_move_line(StringBuilder *gcg, const JsonValue *event, int seat,
                           const TileCounts *counts, ErrorStack *error_stack) {
  const char *move = json_get_string(event, "move", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  const char *own_rack = json_get_string_or_null(event, "rack");
  const int score = json_get_int_or(event, "score", 0);
  const int total = json_get_int_or(event, "total", 0);
  const char *play = get_play_tiles(move);
  StringBuilder *written = string_builder_create();
  if (play) {
    string_builder_add_formatted_string(written, "%.*s ",
                                        (int)(play - move - 1), move);
    read_play_tiles(play, written);
  } else if (has_prefix("ex.", move)) {
    // The arena gives an opponent's exchange by its count, as records do.
    string_builder_add_formatted_string(written, "-%s", move + strlen("ex."));
  } else {
    string_builder_add_char(written, '-');
  }
  char *rack = own_rack ? string_duplicate(own_rack)
                        : get_unknown_rack(counts->on_rack[seat]);
  string_builder_add_formatted_string(gcg, ">p%d: %s %s +%d %d\n", seat + 1,
                                      rack, string_builder_peek(written), score,
                                      total);
  string_builder_destroy(written);
  return rack;
}

char *arena_write_gcg(const JsonValue *view, int num_events,
                      ErrorStack *error_stack) {
  const JsonValue *rules = json_object_get(view, "rules");
  const char *letters = json_get_string_or_null(rules, "letters");
  const char *layout = json_get_string_or_null(rules, "layout");
  const char *variant = json_get_string_or_null(rules, "variant");
  if (!arena_is_plain_name(letters) || !arena_is_plain_name(layout) ||
      !arena_is_plain_name(variant)) {
    push_malformed(error_stack, "set of rules");
    return NULL;
  }
  StringBuilder *gcg = string_builder_create();
  // Without the lexicon, a record is of a game with the one that is loaded,
  // whose name may be another: WordSmog's word graph has its own.
  string_builder_add_formatted_string(
      gcg,
      "#character-encoding UTF-8\n#player1 p1 p1\n#player2 p2 p2\n"
      "#game-type %s\n#board-layout %s\n#tile-distribution %s\n",
      variant, layout, letters);
  TileCounts counts = get_starting_counts(view);
  // Before the last play, for one that comes off.
  TileCounts counts_before = counts;
  char *last_rack = NULL;
  int last_score = 0;
  int totals[2] = {0, 0};
  const JsonValue *events = json_object_get(view, "events");
  for (int event_idx = 0;
       event_idx < num_events && error_stack_is_empty(error_stack);
       event_idx++) {
    const JsonValue *event = json_array_get(events, event_idx);
    const int seat = json_get_int_or(event, "seat", 0) == 1 ? 1 : 0;
    const char *type = get_event_type(event);
    const int total = json_get_int_or(event, "total", 0);
    if (strings_equal(type, "move")) {
      free(last_rack);
      last_rack = add_move_line(gcg, event, seat, &counts, error_stack);
      last_score = json_get_int_or(event, "score", 0);
      totals[seat] = total;
      const char *move = json_get_string_or_null(event, "move");
      const char *play = move ? get_play_tiles(move) : NULL;
      counts_before = counts;
      if (play) {
        count_play(&counts, seat, read_play_tiles(play, NULL));
      }
    } else if (strings_equal(type, "challenge")) {
      const int maker = 1 - seat;
      const int bonus = json_get_int_or(event, "bonus", 0);
      if (json_get_bool_or(event, "success", false)) {
        string_builder_add_formatted_string(
            gcg, ">p%d: %s -- -%d %d\n", maker + 1, last_rack ? last_rack : "",
            last_score, total);
        counts = counts_before;
        totals[maker] = total;
      } else if (bonus > 0) {
        char *rack = get_unknown_rack(counts.on_rack[maker]);
        string_builder_add_formatted_string(gcg,
                                            ">p%d: %s (challenge) +%d %d\n",
                                            maker + 1, rack, bonus, total);
        free(rack);
        totals[maker] = total;
      } else if (json_get_bool_or(event, "turn_lost", false)) {
        char *rack = get_unknown_rack(counts.on_rack[seat]);
        string_builder_add_formatted_string(gcg, ">p%d: %s - +0 %d\n", seat + 1,
                                            rack, totals[seat]);
        free(rack);
      }
    }
    // The rest is of the cube and of games that are over.
  }
  free(last_rack);
  char *text = string_builder_dump_and_destroy(gcg, NULL);
  if (!error_stack_is_empty(error_stack)) {
    free(text);
    return NULL;
  }
  return text;
}

// ---------------------------------------------------------------------------
// Asking and answering
// ---------------------------------------------------------------------------

static void position_reset(ArenaPosition *position) {
  free(position->gcg);
  free(position->gcg_before_play);
  free(position->challengeable_move);
  *position = (ArenaPosition){0};
}

static void forget_sent(ArenaClient *client) {
  position_reset(&client->position);
  client->has_position = false;
  client->rules = (ArenaRules){0};
  client->rules_key = NULL;
  json_destroy(client->sent);
  client->sent = NULL;
}

static bool interrupted_check(void *thread_control) {
  return thread_control &&
         thread_control_get_status((ThreadControl *)thread_control) ==
             THREAD_CONTROL_STATUS_USER_INTERRUPT;
}

static void tell_of_retry(void *thread_control, int retry_idx, int wait_seconds,
                          bool rate_limited) {
  (void)retry_idx;
  thread_control_print_formatted_err(
      (ThreadControl *)thread_control,
      rate_limited ? "the arena wants fewer requests; waiting %d s\n"
                   : "the arena doesn't answer; trying again in %d s\n",
      wait_seconds);
}

ArenaClient *arena_client_create(ArenaSettings *settings,
                                 const char *default_version, int board_dim,
                                 const char *lexica_json,
                                 const char *machine_json,
                                 ThreadControl *thread_control) {
  ArenaClient *client = (ArenaClient *)calloc_or_die(1, sizeof(ArenaClient));
  client->settings = settings;
  client->thread_control = thread_control;
  client->version =
      string_duplicate(settings->version ? settings->version : default_version);
  client->board_dim = board_dim;
  client->lexica_json = string_duplicate(lexica_json);
  client->machine_json = machine_json ? string_duplicate(machine_json) : NULL;
  client->http =
      http_client_create(settings->server_url, settings->api_key, NULL);
  http_client_set_abort_check(client->http, interrupted_check, thread_control);
  http_client_set_retry_listener(client->http, tell_of_retry, thread_control);
  return client;
}

void arena_client_destroy(ArenaClient *client) {
  if (!client) {
    return;
  }
  forget_sent(client);
  http_client_destroy(client->http);
  arena_settings_destroy(client->settings);
  free(client->version);
  free(client->lexica_json);
  free(client->machine_json);
  free(client->prepared_key);
  free(client);
}

const char *arena_client_get_version(const ArenaClient *client) {
  return client->version;
}

const ArenaRules *arena_client_get_rules(const ArenaClient *client) {
  return &client->rules;
}

const ArenaPosition *arena_client_get_position(const ArenaClient *client) {
  return client->has_position ? &client->position : NULL;
}

int arena_client_get_num_answers(const ArenaClient *client) {
  return client->num_answers;
}

void arena_client_set_prepared(ArenaClient *client) {
  free(client->prepared_key);
  client->prepared_key =
      client->rules_key ? string_duplicate(client->rules_key) : NULL;
}

static char *write_ask(const ArenaClient *client) {
  StringBuilder *body = string_builder_create();
  bool first = true;
  json_write_object_start(body);
  json_write_string_field(body, "version", client->version, &first);
  if (client->settings->worker) {
    json_write_string_field(body, "worker", client->settings->worker, &first);
  }
  json_write_array_start(body, "ready", &first);
  if (client->prepared_key) {
    json_write_quoted(body, client->prepared_key);
  }
  json_write_array_end(body);
  if (client->machine_json) {
    json_write_raw_key(body, "machine", &first);
    string_builder_add_string(body, client->machine_json);
  }
  json_write_raw_key(body, "plays", &first);
  bool first_play = true;
  json_write_object_start(body);
  json_write_array_start(body, "variants", &first_play);
  StringSplitter *variants =
      split_string(client->settings->variants, ',', true);
  const int num_variants = string_splitter_get_number_of_items(variants);
  for (int variant_idx = 0; variant_idx < num_variants; variant_idx++) {
    if (variant_idx > 0) {
      string_builder_add_char(body, ',');
    }
    json_write_quoted(body, string_splitter_get_item(variants, variant_idx));
  }
  string_splitter_destroy(variants);
  json_write_array_end(body);
  json_write_raw_key(body, "lexica", &first_play);
  string_builder_add_string(body, client->lexica_json);
  json_write_array_start(body, "layouts", &first_play);
  string_builder_add_formatted_string(body, "\"standard%d\"",
                                      client->board_dim);
  json_write_array_end(body);
  json_write_bool_field(body, "cube", false, &first_play);
  json_write_object_end(body);
  json_write_object_end(body);
  return string_builder_dump_and_destroy(body, NULL);
}

static bool read_rules(const JsonValue *rules, ArenaRules *out) {
  const JsonValue *time = json_object_get(rules, "time");
  const JsonValue *overtime = json_object_get(time, "overtime");
  *out = (ArenaRules){
      .variant = json_get_string_or_null(rules, "variant"),
      .lexicon = json_get_string_or_null(rules, "lexicon"),
      .lexicon_sha256 = json_get_string_or_null(rules, "lexicon_sha256"),
      .letters = json_get_string_or_null(rules, "letters"),
      .layout = json_get_string_or_null(rules, "layout"),
      .initial_seconds = json_get_double_or(time, "initial_ms", 0) / 1000,
      .increment_seconds = json_get_double_or(time, "increment_ms", 0) / 1000,
      .overtime_period_seconds =
          json_get_double_or(overtime, "period_ms", 0) / 1000,
  };
  return arena_is_plain_name(out->variant) &&
         arena_is_plain_name(out->lexicon) &&
         arena_is_plain_name(out->letters) &&
         arena_is_plain_name(out->layout) && out->initial_seconds > 0;
}

static bool has_action(const JsonValue *view, const char *action) {
  const JsonValue *actions = json_object_get(view, "actions");
  const int num_actions = json_array_length(actions);
  for (int action_idx = 0; action_idx < num_actions; action_idx++) {
    const char *name = json_array_get_string(actions, action_idx);
    if (name && strings_equal(name, action)) {
      return true;
    }
  }
  return false;
}

static void read_position(ArenaClient *client, const JsonValue *view,
                          int64_t received_ns, ErrorStack *error_stack) {
  ArenaPosition *position = &client->position;
  const JsonValue *rules = json_object_get(view, "rules");
  if (!read_rules(rules, &client->rules)) {
    push_malformed(error_stack, "set of rules");
    return;
  }
  position->rules = client->rules;
  position->game_id = json_get_string_or_null(view, "id");
  position->version = json_get_int(view, "version", error_stack);
  const int seat = json_get_int_or(view, "seat", 0) == 1 ? 1 : 0;
  position->rack = json_array_get_string(json_object_get(view, "racks"), seat);
  position->clock_seconds = (double)json_array_get_int_or(
                                json_object_get(view, "clocks_ms"), seat, 0) /
                            1000;
  position->received_ns = received_ns;
  position->tiles_in_bag = json_get_int_or(view, "in_bag", 0);
  position->notes =
      json_get_string_or_null(json_object_get(view, "notes"), "text");
  position->can_move = has_action(view, "move");
  if (!arena_is_plain_name(position->game_id) || !position->rack) {
    push_malformed(error_stack, "game or rack");
    return;
  }
  const JsonValue *events = json_object_get(view, "events");
  const int num_events = json_array_length(events);
  position->gcg = arena_write_gcg(view, num_events, error_stack);
  const char *challenge = json_get_string_or_null(rules, "challenge");
  const JsonValue *last_event = json_array_get(events, num_events - 1);
  const char *last_move = json_get_string_or_null(last_event, "move");
  const char *last_play = last_move ? get_play_tiles(last_move) : NULL;
  position->can_challenge = has_action(view, "challenge") && challenge &&
                            !strings_equal(challenge, "void") && last_play;
  if (position->can_challenge) {
    position->gcg_before_play =
        arena_write_gcg(view, num_events - 1, error_stack);
    StringBuilder *written = string_builder_create();
    string_builder_add_formatted_string(
        written, "%.*s ", (int)(last_play - last_move - 1), last_move);
    read_play_tiles(last_play, written);
    position->challengeable_move =
        string_builder_dump_and_destroy(written, NULL);
  }
  client->has_position = error_stack_is_empty(error_stack);
}

// What the arena said was wrong, for the caller to free.
static char *get_reason(const ChttpResponse *response) {
  ErrorStack *parse_errors = error_stack_create();
  JsonValue *body = json_parse(response->body, parse_errors);
  const char *reason = json_get_string_or_null(body, "error");
  char *text = get_formatted_string("%.*s", MAX_REASON_LENGTH,
                                    reason ? reason : response->body);
  for (char *at = text; *at != '\0'; at++) {
    if ((unsigned char)*at < ' ') {
      *at = ' ';
    }
  }
  json_destroy(body);
  error_stack_destroy(parse_errors);
  return text;
}

static void push_status(ErrorStack *error_stack,
                        const ChttpResponse *response) {
  char *reason = get_reason(response);
  error_stack_push(
      error_stack, ERROR_STATUS_ARENA_SERVER_ERROR,
      get_formatted_string("the arena answered with status %ld: %s",
                           response->status_code, reason));
  free(reason);
}

arena_ask_t arena_client_ask(ArenaClient *client, ErrorStack *error_stack) {
  forget_sent(client);
  char *path = get_formatted_string("/api/positions/next?wait=%d",
                                    ARENA_ASK_WAIT_SECONDS);
  char *body = write_ask(client);
  ChttpResponse response = {0};
  http_client_post_json_persistent(client->http, path, body, &response,
                                   error_stack);
  const int64_t received_ns = ctimer_monotonic_ns();
  free(path);
  free(body);
  if (!error_stack_is_empty(error_stack)) {
    if (interrupted_check(client->thread_control)) {
      error_stack_reset(error_stack);
      return ARENA_ASK_STOPPED;
    }
    return ARENA_ASK_FAILED;
  }
  arena_ask_t asked = ARENA_ASK_FAILED;
  if (response.status_code == HTTP_NO_CONTENT) {
    asked = ARENA_ASK_NOTHING;
  } else if (response.status_code != HTTP_OK) {
    push_status(error_stack, &response);
  } else {
    client->sent = json_parse(response.body, error_stack);
    const JsonValue *prepare = json_object_get(client->sent, "prepare");
    const JsonValue *view = json_object_get(client->sent, "position");
    if (error_stack_is_empty(error_stack) && prepare) {
      client->rules_key = json_get_string(prepare, "key", error_stack);
      if (error_stack_is_empty(error_stack) &&
          !read_rules(json_object_get(prepare, "rules"), &client->rules)) {
        push_malformed(error_stack, "set of rules");
      }
      asked = ARENA_ASK_PREPARE;
    } else if (error_stack_is_empty(error_stack) && view) {
      read_position(client, view, received_ns, error_stack);
      asked = ARENA_ASK_POSITION;
    } else if (error_stack_is_empty(error_stack)) {
      push_malformed(error_stack, "position in it");
    }
  }
  chttp_response_destroy(&response);
  if (!error_stack_is_empty(error_stack)) {
    return ARENA_ASK_FAILED;
  }
  return asked;
}

double arena_client_get_reserve_seconds(const ArenaClient *client) {
  const ArenaPosition *position = &client->position;
  const double elapsed =
      (double)(ctimer_monotonic_ns() - position->received_ns) / 1e9;
  // A turn takes four to five tiles from the bag, and the opponent's as many.
  const int turns_to_come = 2 + (position->tiles_in_bag / (RACK_SIZE + 2));
  return elapsed + ARENA_CLOCK_RESERVE_SECONDS +
         (client->answer_seconds * turns_to_come);
}

arena_answer_t arena_client_answer(ArenaClient *client, const char *action,
                                   const char *move, const char *thinking_json,
                                   const char *notes, ErrorStack *error_stack) {
  char *path =
      get_formatted_string("/api/games/%s/actions", client->position.game_id);
  StringBuilder *body = string_builder_create();
  bool first = true;
  json_write_object_start(body);
  json_write_int_field(body, "version", client->position.version, &first);
  json_write_string_field(body, "action", action, &first);
  if (move) {
    json_write_string_field(body, "move", move, &first);
  }
  if (thinking_json) {
    json_write_raw_key(body, "thinking", &first);
    string_builder_add_string(body, thinking_json);
  }
  if (notes) {
    json_write_string_field(body, "notes", notes, &first);
  }
  json_write_object_end(body);
  ChttpResponse response = {0};
  const int64_t sent_ns = ctimer_monotonic_ns();
  http_client_post_json(client->http, path, string_builder_peek(body),
                        &response, error_stack);
  free(path);
  string_builder_destroy(body);
  if (!error_stack_is_empty(error_stack)) {
    // It didn't get through. Asked again, the arena gives the same position if
    // it is still waiting for an answer.
    error_stack_reset(error_stack);
    return ARENA_ANSWER_LATE;
  }
  arena_answer_t answer = ARENA_ANSWER_FAILED;
  switch (response.status_code) {
  case HTTP_OK:
    answer = ARENA_ANSWER_TAKEN;
    client->answer_seconds = (double)(ctimer_monotonic_ns() - sent_ns) / 1e9;
    client->num_answers++;
    break;
  case HTTP_CONFLICT:
    answer = ARENA_ANSWER_LATE;
    break;
  case HTTP_UNPROCESSABLE: {
    answer = ARENA_ANSWER_REFUSED;
    char *reason = get_reason(&response);
    thread_control_print_formatted_err(
        client->thread_control, "game %s: %s%s%s was refused: %s\n",
        client->position.game_id, action, move ? " " : "", move ? move : "",
        reason);
    free(reason);
    break;
  }
  default:
    push_status(error_stack, &response);
    break;
  }
  chttp_response_destroy(&response);
  return answer;
}
