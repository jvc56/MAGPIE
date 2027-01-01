#include "browser_game.h"

#include "../def/board_defs.h"
#include "../def/config_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/board_layout.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/if_only_board.h"
#include "../ent/if_only_event.h"
#include "../ent/if_only_play.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/pool_shift.h"
#include "../ent/rack.h"
#include "../ent/validated_move.h"
#include "../ent/words.h"
#include "../impl/cgp.h"
#include "../impl/config.h"
#include "../impl/exec.h"
#include "../impl/gameplay.h"
#include "../impl/gcg.h"
#include "../impl/rack_draw.h"
#include "../str/rack_string.h"
#include "../str/validated_moves_string.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "board_layout_files.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static void run_game_command(Config *config, ErrorStack *error_stack,
                             const char *command, StringBuilder *warnings) {
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char *output = NULL;
  run_str_api_command(config, error_stack, command, &output);
  if (warnings && output) {
    string_builder_add_string(warnings, output);
  }
  free(output);
}

typedef struct SnapshotWriter {
  StringBuilder *result;
  const Game *live_game;
} SnapshotWriter;

static bool write_snapshot(const GameHistory *game_history, const Game *game,
                           int event_index, void *user_data) {
  SnapshotWriter *writer = user_data;
  StringBuilder *result = writer->result;
  const Game *live_game = writer->live_game;
  const int event_count = game_history_get_num_events(game_history);
  if (event_index) {
    string_builder_add_char(result, ',');
  }
  string_builder_add_string(result, "{\"cgp\":");
  const Game *snapshot_game =
      live_game && event_index == event_count ? live_game : game;
  char *cgp = game_get_cgp(snapshot_game, true);
  string_builder_add_json_string(result, cgp);
  free(cgp);
  string_builder_add_formatted_string(
      result, ",\"onTurn\":%d,\"owners\":[",
      game_get_player_on_turn_index(snapshot_game));
  const Board *board = game_get_board(game);
  for (int row = 0; row < BOARD_DIM; row++) {
    if (row) {
      string_builder_add_char(result, ',');
    }
    string_builder_add_char(result, '[');
    for (int col = 0; col < BOARD_DIM; col++) {
      if (col) {
        string_builder_add_char(result, ',');
      }
      string_builder_add_int(result, board_get_square_owner(board, row, col));
    }
    string_builder_add_char(result, ']');
  }
  // Each player's tiles known from phonies they had taken back and have not
  // played since (player_get_known_rack_from_phonies).
  string_builder_add_string(result, "],\"known\":[");
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (player_idx) {
      string_builder_add_char(result, ',');
    }
    StringBuilder *known = string_builder_create();
    string_builder_add_rack(
        known,
        player_get_known_rack_from_phonies(game_get_player(game, player_idx)),
        game_get_ld(game), false);
    string_builder_add_json_string(result, string_builder_peek(known));
    string_builder_destroy(known);
  }
  string_builder_add_string(result, "],\"note\":");
  string_builder_add_json_string(
      result, event_index ? game_event_get_note(game_history_get_event(
                                game_history, event_index - 1))
                          : "");
  // The phony words the event's play formed, comma-separated: empty for none
  // and for an event that isn't a play.
  string_builder_add_string(result, ",\"phonies\":");
  char *phonies = NULL;
  if (event_index) {
    const GameEvent *event =
        game_history_get_event(game_history, event_index - 1);
    const ValidatedMoves *vms = game_event_get_vms(event);
    if (vms && game_event_get_type(event) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
        validated_moves_get_number_of_moves(vms) > 0) {
      phonies = validated_move_get_phonies_formed(game_get_ld(game), vms, 0);
    }
  }
  string_builder_add_json_string(result, phonies ? phonies : "");
  free(phonies);
  // The board's score for the event's play, when the record has another:
  // the score and the totals are the recorded ones.
  if (event_index) {
    const GameEvent *event =
        game_history_get_event(game_history, event_index - 1);
    if (game_event_is_misscored(event)) {
      string_builder_add_formatted_string(
          result, ",\"boardScore\":%d",
          equity_to_int(game_event_get_calculated_move_score(event)));
    }
  }
  string_builder_add_char(result, '}');
  return true;
}

// A game context: the configuration game actions run on, kept while the
// lexicon stays the same. The wasm exports use one process-wide context,
// limited to the lexica and racks its page offers; the GUI's engine creates
// its own, with its own data paths, for every lexicon in the data.
struct BrowserGameContext {
  Config *config;
  char *lexicon;
  char *data_paths;
  bool restricted;
  // The pool shift its configuration takes, or NULL for MAGPIE's default
  // (browser_game_context_set_pool_shift).
  char *pool_shift;
};

static BrowserGameContext browser_game_default_context = {.config = NULL,
                                                          .lexicon = NULL,
                                                          .data_paths = NULL,
                                                          .restricted = true,
                                                          .pool_shift = NULL};

char *browser_game_pool_shift_fallback(void) {
  return get_formatted_string("%d.%03d",
                              POOL_SHIFT_EXACT_ROLLOUT_WEIGHT_MILLI / 1000,
                              POOL_SHIFT_EXACT_ROLLOUT_WEIGHT_MILLI % 1000);
}

void browser_game_run_set_with_pool_shift(Config *config,
                                          const char *set_command,
                                          const char *pool_shift,
                                          ErrorStack *error_stack) {
  char *command = pool_shift ? get_formatted_string("%s -poolshift %s",
                                                    set_command, pool_shift)
                             : string_duplicate(set_command);
  char *output = NULL;
  run_str_api_command(config, error_stack, command, &output);
  free(output);
  free(command);
  if (error_stack_is_empty(error_stack) || !pool_shift ||
      !strings_iequal(pool_shift, "exact")) {
    return;
  }
  // Whatever else failed fails again, and says so.
  error_stack_reset(error_stack);
  char *fallback = browser_game_pool_shift_fallback();
  command = get_formatted_string("%s -poolshift %s", set_command, fallback);
  run_str_api_command(config, error_stack, command, &output);
  free(output);
  free(command);
  free(fallback);
}

static void browser_game_context_reset(BrowserGameContext *context) {
  config_destroy(context->config);
  context->config = NULL;
  free(context->lexicon);
  context->lexicon = NULL;
}

void browser_game_cache_destroy(void) {
  browser_game_context_reset(&browser_game_default_context);
}

BrowserGameContext *browser_game_context_create(const char *data_paths) {
  BrowserGameContext *context = malloc_or_die(sizeof(BrowserGameContext));
  context->config = NULL;
  context->lexicon = NULL;
  context->data_paths = string_duplicate(data_paths);
  context->restricted = false;
  context->pool_shift = NULL;
  return context;
}

void browser_game_context_destroy(BrowserGameContext *context) {
  if (!context) {
    return;
  }
  browser_game_context_reset(context);
  free(context->data_paths);
  free(context->pool_shift);
  free(context);
}

void browser_game_context_set_pool_shift(BrowserGameContext *context,
                                         const char *pool_shift) {
  if ((pool_shift == NULL && context->pool_shift == NULL) ||
      (pool_shift != NULL && context->pool_shift != NULL &&
       strings_equal(pool_shift, context->pool_shift))) {
    return;
  }
  free(context->pool_shift);
  context->pool_shift = pool_shift ? string_duplicate(pool_shift) : NULL;
  if (!context->config) {
    return;
  }
  // MAGPIE keeps a setting until it is set again, so going back to its
  // default sets the default.
  ErrorStack *error_stack = error_stack_create();
  browser_game_run_set_with_pool_shift(
      context->config, "set", context->pool_shift ? context->pool_shift : "0",
      error_stack);
  if (!error_stack_is_empty(error_stack)) {
    // The next action loads the lexicon again, and says what fails.
    browser_game_context_reset(context);
  }
  error_stack_destroy(error_stack);
}

Config *browser_game_context_get_config(const BrowserGameContext *context) {
  return context->config;
}

const char *
browser_game_context_get_lexicon(const BrowserGameContext *context) {
  return context->lexicon;
}

static const char *
browser_game_context_data_paths(const BrowserGameContext *context) {
  return context->data_paths ? context->data_paths : DEFAULT_DATA_PATHS;
}

static bool valid_rack(const char *rack) {
  if (strlen(rack) > RACK_SIZE) {
    return false;
  }
  for (; *rack; rack++) {
    if (!((*rack >= 'A' && *rack <= 'Z') || *rack == '?')) {
      return false;
    }
  }
  return true;
}

static char *without_finished_marker(const char *text) {
  StringBuilder *clean = string_builder_create();
  StringSplitter *lines = split_string_by_newline(text, false);
  for (int line_idx = 0; line_idx < string_splitter_get_number_of_items(lines);
       line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    if (!has_prefix("#description Magpie finished:", line)) {
      string_builder_add_string(clean, line);
      string_builder_add_char(clean, '\n');
    }
  }
  string_splitter_destroy(lines);
  char *result = string_builder_dump(clean, NULL);
  string_builder_destroy(clean);
  return result;
}

static void write_game_result(const Config *config, Game *live_game,
                              BrowserGameAction action, int event_index,
                              StringBuilder *result,
                              const StringBuilder *warnings,
                              ErrorStack *error_stack) {
  GameHistory *game_history = config_get_game_history(config);
  Game *game = config_get_game(config);
  StringBuilder *gcg = string_builder_create();
  if (live_game) {
    game_history_player_reset_last_rack(game_history, 0);
    game_history_player_reset_last_rack(game_history, 1);
  }
  string_builder_add_gcg(gcg, config_get_ld(config), game_history, false);
  if (live_game &&
      game_get_game_end_reason(live_game) == GAME_END_REASON_NONE) {
    const int player_index = game_get_player_on_turn_index(live_game);
    const Rack *next_rack =
        player_get_rack(game_get_player(live_game, player_index));
    // An unknown rack in manual review is empty. A bare #rack pragma is
    // invalid GCG; omit it until the user supplies that player's tiles.
    if (rack_get_total_letters(next_rack) > 0) {
      string_builder_add_formatted_string(gcg, "\n#rack%d ", player_index + 1);
      string_builder_add_rack(gcg, next_rack, config_get_ld(config), true);
      string_builder_add_char(gcg, '\n');
    }
  }
  string_builder_add_formatted_string(
      result, "{\"index\":%d,\"warning\":",
      game_history_get_num_played_events(game_history));
  string_builder_add_json_string(result, string_builder_peek(warnings));
  const int score =
      (action == BROWSER_GAME_COMMIT || action == BROWSER_GAME_LIVE_MOVE) &&
              event_index < game_history_get_num_events(game_history)
          ? equity_to_int(game_event_get_move_score(
                game_history_get_event(game_history, event_index)))
          : 0;
  string_builder_add_formatted_string(result, ",\"score\":%d,\"gcg\":", score);
  string_builder_add_json_string(result, string_builder_peek(gcg));
  string_builder_destroy(gcg);
  // The board, when it isn't the standard one.
  const BoardLayout *layout = config_get_board_layout(config);
  if (!board_layout_is_name_default(board_layout_get_name(layout))) {
    string_builder_add_string(result, ",\"layout\":{");
    bool first = true;
    board_layout_write_json_fields(result, layout, &first);
    string_builder_add_char(result, '}');
  }
  string_builder_add_string(result, ",\"players\":[");
  string_builder_add_json_string(result,
                                 game_history_player_get_name(game_history, 0));
  string_builder_add_char(result, ',');
  string_builder_add_json_string(result,
                                 game_history_player_get_name(game_history, 1));
  const game_end_reason_t end_reason =
      game_get_game_end_reason(live_game ? live_game : game);
  bool final_points_recorded = false;
  bool any_tile_placement = false;
  for (int index = 0; index < game_history_get_num_events(game_history);
       index++) {
    const game_event_t type =
        game_event_get_type(game_history_get_event(game_history, index));
    if (type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      any_tile_placement = true;
    }
    if (type == GAME_EVENT_END_RACK_POINTS) {
      final_points_recorded = true;
    }
  }
  // Imports do not initialize Config's pending-final-pass flag. An outplay is
  // not finalized until the rack-points event is in the exported history.
  // A finished starting CGP has no recorded outplay awaiting those points.
  const bool ended = end_reason != GAME_END_REASON_NONE &&
                     (end_reason != GAME_END_REASON_STANDARD ||
                      final_points_recorded || !any_tile_placement);
  // The last play went out, its rack points not yet recorded: the game is
  // over unless the play is challenged off.
  const bool played_out = end_reason == GAME_END_REASON_STANDARD && !ended;
  string_builder_add_formatted_string(
      result, "],\"ended\":%s,\"playedOut\":%s,\"positions\":[",
      ended ? "true" : "false", played_out ? "true" : "false");
  SnapshotWriter writer = {.result = result, .live_game = live_game};
  game_replay_history(game_history, game, write_snapshot, &writer, error_stack);
  string_builder_add_string(result, "]}");
}

// A review edit may supply racks, but may not silently replace the position.
static void load_review_position(Game *game, const char *cgp, int on_turn,
                                 ErrorStack *errors) {
  Game *supplied = game_duplicate(game);
  game_load_cgp(supplied, cgp, errors);
  bool same = error_stack_is_empty(errors) &&
              game_get_player_on_turn_index(game) == on_turn &&
              game_get_consecutive_scoreless_turns(game) ==
                  game_get_consecutive_scoreless_turns(supplied);
  for (int row = 0; same && row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (board_get_letter(game_get_board(game), row, col) !=
          board_get_letter(game_get_board(supplied), row, col)) {
        same = false;
      }
      if (game_is_if_only(game) &&
          board_get_tile_letter(game_get_board(game), row, col) !=
              board_get_tile_letter(game_get_board(supplied), row, col)) {
        same = false;
      }
    }
  }
  for (int player_idx = 0; same && player_idx < 2; player_idx++) {
    const Player *known = game_get_player(game, player_idx);
    const Player *input = game_get_player(supplied, player_idx);
    same = player_get_score(known) == player_get_score(input);
    const Rack *known_rack = player_get_rack(known);
    const Rack *input_rack = player_get_rack(input);
    if (!rack_is_empty(known_rack) && !rack_is_empty(input_rack)) {
      if (bag_is_empty(game_get_bag(game)) ||
          rack_get_total_letters(known_rack) == RACK_SIZE) {
        same = same && racks_are_equal(known_rack, input_rack);
      } else {
        Rack remaining;
        rack_copy(&remaining, input_rack);
        same = same && rack_subtract(&remaining, known_rack);
      }
    }
  }
  if (error_stack_is_empty(errors) && !same) {
    error_stack_push(errors, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
                     string_duplicate("The position or racks conflict with the "
                                      "game record. Reload this turn before "
                                      "entering the move."));
  }
  if (error_stack_is_empty(errors)) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      const Rack *known = player_get_rack(game_get_player(game, player_idx));
      if (rack_is_empty(
              player_get_rack(game_get_player(supplied, player_idx))) &&
          !rack_is_empty(known)) {
        return_rack_to_bag(supplied, player_idx);
        if (!draw_rack_from_bag(supplied, player_idx, known)) {
          error_stack_push(
              errors, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
              string_duplicate("The racks conflict with the game record."));
        }
      }
    }
    if (error_stack_is_empty(errors)) {
      char *normalized = game_get_cgp(supplied, false);
      game_load_cgp(game, normalized, errors);
      free(normalized);
      game_set_player_on_turn_index(game, on_turn);
    }
  }
  game_destroy(supplied);
}

static char *normalize_note(const char *note) {
  StringSplitter *lines = split_string_by_newline(note, false);
  StringBuilder *result = string_builder_create();
  bool first = true;
  for (int line_idx = 0; line_idx < string_splitter_get_number_of_items(lines);
       line_idx++) {
    char *line = string_duplicate(string_splitter_get_item(lines, line_idx));
    trim_whitespace(line);
    if (*line) {
      if (!first) {
        string_builder_add_char(result, '\n');
      }
      string_builder_add_string(result, line);
      first = false;
    }
    free(line);
  }
  string_splitter_destroy(lines);
  char *text = string_builder_dump(result, NULL);
  string_builder_destroy(result);
  return text;
}

static Game *live_challenge(Config *config, const char *cgp, int on_turn,
                            int rule, ErrorStack *errors,
                            StringBuilder *warnings) {
  GameHistory *history = config_get_game_history(config);
  const int count = game_history_get_num_played_events(history);
  if (!count || count != game_history_get_num_events(history) ||
      rule == BROWSER_CHALLENGE_VOID || !*cgp) {
    error_stack_push(errors, ERROR_STATUS_CHALLENGE_NO_PREVIOUS_MOVE,
                     string_duplicate("No play is available to challenge."));
    return NULL;
  }
  const GameEvent *event = game_history_get_event(history, count - 1);
  if (game_event_get_type(event) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      game_event_get_player_index(event) == on_turn) {
    error_stack_push(
        errors, ERROR_STATUS_CHALLENGE_NO_PREVIOUS_MOVE,
        string_duplicate("Only the opponent's last play can be challenged."));
    return NULL;
  }
  const ValidatedMoves *moves = game_event_get_vms(event);
  const bool phony = validated_moves_is_phony(moves, 0);
  const int words =
      formed_words_get_num_words(validated_moves_get_formed_words(moves, 0));
  Game *game = config_get_game(config);
  game_load_cgp(game, cgp, errors);
  if (!error_stack_is_empty(errors)) {
    return NULL;
  }
  game_set_player_on_turn_index(game, on_turn);
  Game *live = game_duplicate(game);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const Rack *actual = player_get_rack(game_get_player(live, player_idx));
    rack_copy(game_history_player_get_last_rack(history, player_idx), actual);
    rack_copy(game_history_player_get_rack_to_draw_before_pass_out_game_end(
                  history, player_idx),
              actual);
  }
  int bonus = 0;
  if (rule == BROWSER_CHALLENGE_FIVE_PER_PLAY ||
      rule == BROWSER_CHALLENGE_FIVE_PER_WORD) {
    bonus = 5;
  } else if (rule == BROWSER_CHALLENGE_TEN_PER_PLAY ||
             rule == BROWSER_CHALLENGE_TEN_PER_WORD) {
    bonus = 10;
  }
  if (rule == BROWSER_CHALLENGE_FIVE_PER_WORD ||
      rule == BROWSER_CHALLENGE_TEN_PER_WORD) {
    bonus *= words;
  }
  char *command = get_formatted_string("challenge %d", bonus);
  run_game_command(config, errors, command, warnings);
  free(command);
  if (!phony && rule == BROWSER_CHALLENGE_DOUBLE &&
      error_stack_is_empty(errors)) {
    Move pass;
    move_set_as_pass(&pass);
    play_move(&pass, live, NULL);
    char *warning = config_commit_move(config, "pass", NULL, errors);
    free(warning);
    // The turn lost to the challenge is a pass, marked as Macondo marks it
    // in a GCG.
    if (error_stack_is_empty(errors)) {
      game_history_set_note_for_most_recent_event(
          config_get_game_history(config), "#unsuccessful-challenge");
    }
  }
  if (phony) {
    game_destroy(live);
    live = game_duplicate(config_get_game(config));
  } else {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      player_set_score(game_get_player(live, player_idx),
                       player_get_score(game_get_player(config_get_game(config),
                                                        player_idx)));
    }
  }
  return live;
}

// Each edit is transactional: adopt only after validation/confirmation.
// The challenge command, with `points` as its bonus when given: at most
// four digits. NULL, with an error pushed, for anything else.
static char *challenge_command(const char *points, ErrorStack *error_stack) {
  const size_t length = strlen(points);
  bool digits = length <= 4;
  for (size_t char_idx = 0; char_idx < length && digits; char_idx++) {
    digits = points[char_idx] >= '0' && points[char_idx] <= '9';
  }
  if (!digits) {
    error_stack_push(
        error_stack,
        ERROR_STATUS_CGP_PARSE_MALFORMED_CGP_OPCODE_CHALLENGE_BONUS,
        string_duplicate("The challenge bonus must be a number of points."));
    return NULL;
  }
  return length > 0 ? get_formatted_string("challenge %s", points)
                    : string_duplicate("challenge");
}

char *browser_game_context_action(
    BrowserGameContext *context, const char *text, const char *lexicon,
    const int event_index, const char *rack, const char *move, const char *note,
    const BrowserGameAction requested_action, const char *current_cgp,
    const unsigned int seed, const int current_player,
    const int challenge_rule) {
  // A live move whose phony stays on plays as any live move, but for the
  // phony's challenge.
  const bool phony_stays =
      requested_action == BROWSER_GAME_LIVE_MOVE_UNCHALLENGED;
  const BrowserGameAction action =
      phony_stays ? BROWSER_GAME_LIVE_MOVE : requested_action;
  int event_count = 0;
  for (const char *cursor = text; *cursor; cursor++) {
    if (*cursor == '>' && (cursor == text || cursor[-1] == '\n')) {
      event_count++;
    }
  }
  if (strlen(text) > 1024UL * 1024 || event_count > 1000 ||
      requested_action < BROWSER_GAME_IMPORT ||
      requested_action > BROWSER_GAME_LIVE_MOVE_UNCHALLENGED ||
      (action == BROWSER_GAME_LIVE_CHALLENGE &&
       (current_player < 0 || current_player > 1)) ||
      challenge_rule < BROWSER_CHALLENGE_VOID ||
      challenge_rule > BROWSER_CHALLENGE_TEN_PER_WORD ||
      (context->restricted &&
       !(strings_equal(lexicon, "CSW24") || strings_equal(lexicon, "NWL23") ||
         strings_equal(lexicon, "FRA24"))) ||
      !*lexicon ||
      ((action == BROWSER_GAME_COMMIT || action == BROWSER_GAME_LIVE_MOVE) &&
       (context->restricted ? !valid_rack(rack)
                            : strlen(rack) > 16UL * RACK_SIZE))) {
    return string_duplicate("{\"error\":\"Invalid game action or import "
                            "exceeds its size limit.\"}");
  }
  ErrorStack *error_stack = error_stack_create();
  const ConfigArgs args = {.data_paths =
                               browser_game_context_data_paths(context),
                           .settings_filename = NULL,
                           .use_wmp = false};
  if (context->config && !strings_equal(context->lexicon, lexicon)) {
    browser_game_context_reset(context);
  }
  const bool first_use = context->config == NULL;
  if (first_use) {
    context->config = config_create(&args, error_stack);
    context->lexicon = string_duplicate(lexicon);
    if (error_stack_is_empty(error_stack)) {
      // The record gives each move's score, never its equity, and every
      // action replays the game: a commit is to feel instant.
      game_history_set_ignores_pool_shift(
          config_get_game_history(context->config), true);
    }
  }
  Config *config = context->config;
  StringBuilder *result = string_builder_create();
  StringBuilder *warnings = string_builder_create();
  Game *live_game = NULL;
  if (first_use && error_stack_is_empty(error_stack)) {
    // The GUI's contexts rank moves with the same tables as the command line
    // (the pre-endgame adjustments and inference temperatures; PAT is on by
    // default); the wasm page's context keeps its old settings.
    char *command =
        context->restricted
            ? get_formatted_string("set -lex %s", lexicon)
            : get_formatted_string("set -lex %s -pegadjust auto -inftemps auto",
                                   lexicon);
    browser_game_run_set_with_pool_shift(config, command, context->pool_shift,
                                         error_stack);
    free(command);
  }
  if (error_stack_is_empty(error_stack)) {
    char *clean =
        (action == BROWSER_GAME_COMMIT || action >= BROWSER_GAME_CHALLENGE)
            ? without_finished_marker(text)
            : string_duplicate(text);
    config_parse_gcg_string(config, clean, config_get_game_history(config),
                            error_stack);
    free(clean);
  }
  if (action != BROWSER_GAME_IMPORT && error_stack_is_empty(error_stack)) {
    bool live_phony = false;
    bool review_known[2] = {false, false};
    // Parsing leaves the board at the end but the game_history cursor at zero.
    // Navigate via the end so Config initializes its commit/challenge writer.
    run_game_command(config, error_stack, "goto end", NULL);
    char *command = get_formatted_string("goto %d", event_index);
    run_game_command(config, error_stack, command, NULL);
    free(command);
    if ((action == BROWSER_GAME_DEAL || action == BROWSER_GAME_LIVE_MOVE ||
         (action == BROWSER_GAME_COMMIT && *current_cgp)) &&
        error_stack_is_empty(error_stack)) {
      Game *game = config_get_game(config);
      const int on_turn = current_player == 1 ? 1 : 0;
      if (*current_cgp) {
        if (action == BROWSER_GAME_COMMIT) {
          load_review_position(game, current_cgp, on_turn, error_stack);
        } else {
          game_load_cgp(game, current_cgp, error_stack);
        }
      }
      game_set_player_on_turn_index(game, on_turn);
      game_seed(game, seed);
      if (action == BROWSER_GAME_DEAL && error_stack_is_empty(error_stack)) {
        game_history_truncate_to_played_events(config_get_game_history(config));
        draw_to_full_rack(game, 1 - on_turn);
        draw_to_full_rack(game, on_turn);
        live_game = game_duplicate(game);
      } else if (error_stack_is_empty(error_stack)) {
        if (action == BROWSER_GAME_COMMIT) {
          const bool empty_bag = bag_is_empty(game_get_bag(game));
          for (int player_idx = 0; player_idx < 2; player_idx++) {
            const Rack *known =
                player_get_rack(game_get_player(game, player_idx));
            review_known[player_idx] =
                !rack_is_empty(known) &&
                (empty_bag || (player_idx != on_turn &&
                               rack_get_total_letters(known) == RACK_SIZE));
          }
        }
        live_game = game_duplicate(game);
        if (action == BROWSER_GAME_COMMIT) {
          // Validation must see the real bag size, excluding any unknown
          // opponent tiles. Sampled opponent tiles never enter the record.
          draw_to_full_rack(live_game, 1 - on_turn);
        }
        ValidatedMoves *moves = game_history_validate_move(
            config_get_game_history(config), live_game, on_turn, move,
            action == BROWSER_GAME_COMMIT ||
                challenge_rule != BROWSER_CHALLENGE_VOID,
            error_stack);
        if (error_stack_is_empty(error_stack)) {
          live_phony = validated_moves_is_phony(moves, 0);
          if (live_phony && action == BROWSER_GAME_LIVE_MOVE && !phony_stays) {
            Move pass;
            move_set_as_pass(&pass);
            if_only_keep_swap(validated_moves_get_if_only(moves), &pass);
            play_move(&pass, live_game, NULL);
          } else {
            play_move(validated_moves_get_move(moves, 0), live_game, NULL);
          }
        }
        validated_moves_destroy(moves);
      }
    }
    if (action == BROWSER_GAME_COMMIT || action == BROWSER_GAME_LIVE_MOVE) {
      if (action == BROWSER_GAME_COMMIT && error_stack_is_empty(error_stack) &&
          !game_history_get_waiting_for_final_pass_or_challenge(
              config_get_game_history(config))) {
        char *trimmed_move = string_duplicate(move);
        trim_whitespace(trimmed_move);
        const int on_turn =
            game_get_player_on_turn_index(config_get_game(config));
        const bool missing_rack =
            !*current_cgp ? !*rack
                          : rack_is_empty(player_get_rack(game_get_player(
                                config_get_game(config), on_turn)));
        if (missing_rack && strings_iequal(trimmed_move, "pass")) {
          error_stack_push(
              error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
              string_duplicate(
                  "Enter the player's rack before recording a pass."));
        }
        free(trimmed_move);
      }
      // With no rack given, the player keeps the rack the record holds,
      // and a move typed for an unknown rack draws its tiles.
      if (!*current_cgp && *rack) {
        command = get_formatted_string("rack %s", rack);
        run_game_command(config, error_stack, command, NULL);
        free(command);
      }
      if (error_stack_is_empty(error_stack)) {
        // Before the racks below are set: discarding turns clears their racks.
        game_history_truncate_to_played_events(config_get_game_history(config));
        if (action == BROWSER_GAME_COMMIT) {
          // Final racks belong to the discarded continuation, not this branch.
          // Re-seed only racks actually known at the turn being recorded.
          for (int player_index = 0; player_index < 2; player_index++) {
            game_history_player_reset_last_rack(config_get_game_history(config),
                                                player_index);
            // A zero distribution size marks this override as absent.
            memset(
                game_history_player_get_rack_to_draw_before_pass_out_game_end(
                    config_get_game_history(config), player_index),
                0, sizeof(Rack));
          }
        }
        // Replay must use the actual ending racks, not a random draw from
        // tiles whose owner was omitted from the public game record.
        if (live_game) {
          for (int player_index = 0; player_index < 2; player_index++) {
            const Rack *actual =
                player_get_rack(game_get_player(live_game, player_index));
            // Review CGPs may omit a rack or provide only some of its tiles.
            // Do not turn incomplete information into a known pass-out rack.
            if (action == BROWSER_GAME_COMMIT &&
                (!review_known[player_index] || rack_is_empty(actual))) {
              continue;
            }
            rack_copy(game_history_player_get_last_rack(
                          config_get_game_history(config), player_index),
                      actual);
            rack_copy(
                game_history_player_get_rack_to_draw_before_pass_out_game_end(
                    config_get_game_history(config), player_index),
                actual);
          }
        }
        const Rack *exchange_rack =
            live_game && action == BROWSER_GAME_LIVE_MOVE
                ? player_get_rack(
                      game_get_player(live_game, current_player == 1 ? 1 : 0))
                : NULL;
        char *warning =
            config_commit_move(config, move, exchange_rack, error_stack);
        string_builder_add_string(warnings, warning);
        free(warning);
      }
      if (action == BROWSER_GAME_LIVE_MOVE && live_phony && !phony_stays) {
        run_game_command(config, error_stack, "challenge", NULL);
      }
      if (action == BROWSER_GAME_LIVE_MOVE && (!live_phony || phony_stays) &&
          error_stack_is_empty(error_stack) &&
          game_history_get_waiting_for_final_pass_or_challenge(
              config_get_game_history(config))) {
        run_game_command(config, error_stack, "commit pass", NULL);
      }
    } else if (action == BROWSER_GAME_CHALLENGE) {
      // The move field carries the bonus points, when given: a valid play
      // challenged earns them instead of the configured bonus.
      char *challenge = challenge_command(move, error_stack);
      if (challenge) {
        run_game_command(config, error_stack, challenge, warnings);
        free(challenge);
      }
    } else if (action == BROWSER_GAME_LIVE_CHALLENGE &&
               error_stack_is_empty(error_stack)) {
      live_game = live_challenge(config, current_cgp, current_player,
                                 challenge_rule, error_stack, warnings);
    }
    if ((action == BROWSER_GAME_COMMIT || action == BROWSER_GAME_NOTE) &&
        error_stack_is_empty(error_stack) &&
        (action == BROWSER_GAME_NOTE || *note)) {
      // A commit's note goes on the move just made, and any other on the event
      // asked for. Going to a play also plays its challenge bonus or its
      // withdrawal, so the most recent event isn't always that one.
      const int note_event_index = action == BROWSER_GAME_NOTE
                                       ? event_index - 1
                                       : game_history_get_num_played_events(
                                             config_get_game_history(config)) -
                                             1;
      if (note_event_index >= 0) {
        char *normalized_note = normalize_note(note);
        game_event_set_note(
            game_history_get_event(config_get_game_history(config),
                                   note_event_index),
            normalized_note);
        // Accept a note only if the exported record remains importable. Keep
        // validation isolated from the live configuration and history cursor.
        StringBuilder *record = string_builder_create();
        string_builder_add_gcg(record, config_get_ld(config),
                               config_get_game_history(config), false);
        Config *check = config_create(&args, error_stack);
        if (error_stack_is_empty(error_stack)) {
          config_parse_gcg_string(check, string_builder_peek(record),
                                  config_get_game_history(check), error_stack);
        }
        if (error_stack_is_empty(error_stack)) {
          const GameHistory *original = config_get_game_history(config);
          const GameHistory *roundtrip = config_get_game_history(check);
          const int count = game_history_get_num_events(original);
          char *expected = string_duplicate(normalized_note);
          trim_whitespace(expected);
          const char *roundtrip_note =
              note_event_index < game_history_get_num_events(roundtrip)
                  ? game_event_get_note(
                        game_history_get_event(roundtrip, note_event_index))
                  : NULL;
          char *actual = string_duplicate(roundtrip_note ? roundtrip_note : "");
          trim_whitespace(actual);
          const bool same = count == game_history_get_num_events(roundtrip) &&
                            strings_equal(expected, actual);
          free(actual);
          free(expected);
          if (!same) {
            error_stack_push(
                error_stack, ERROR_STATUS_NOTE_NO_GAME_EVENTS,
                string_duplicate("This note cannot be saved without changing "
                                 "the game record. Remove lines beginning with "
                                 "GCG commands or moves."));
          }
        }
        config_destroy(check);
        string_builder_destroy(record);
        free(normalized_note);
      } else {
        error_stack_push(
            error_stack, ERROR_STATUS_NOTE_NO_GAME_EVENTS,
            string_duplicate("Select an event before adding a note."));
      }
    }
  }
  if (error_stack_is_empty(error_stack)) {
    write_game_result(config, action == BROWSER_GAME_COMMIT ? NULL : live_game,
                      action, event_index, result, warnings, error_stack);
  }
  const bool failed = !error_stack_is_empty(error_stack);
  if (failed) {
    string_builder_clear(result);
    string_builder_add_string(result, "{\"error\":");
    char *error = error_stack_get_string_and_reset(error_stack);
    string_builder_add_json_string(result, error);
    free(error);
    string_builder_add_char(result, '}');
  }
  char *json = string_builder_dump(result, NULL);
  string_builder_destroy(result);
  string_builder_destroy(warnings);
  game_destroy(live_game);
  if (failed && first_use) {
    browser_game_context_reset(context);
  }
  error_stack_destroy(error_stack);
  return json;
}

char *browser_game_action(const char *text, const char *lexicon,
                          const int event_index, const char *rack,
                          const char *move, const char *note,
                          const BrowserGameAction action,
                          const char *current_cgp, const unsigned int seed,
                          const int current_player, const int challenge_rule) {
  return browser_game_context_action(
      &browser_game_default_context, text, lexicon, event_index, rack, move,
      note, action, current_cgp, seed, current_player, challenge_rule);
}

char *browser_game_import_gcg(const char *text, const char *lexicon) {
  return browser_game_action(text, lexicon, 0, "", "", "", BROWSER_GAME_IMPORT,
                             "", 0, 0, 0);
}
