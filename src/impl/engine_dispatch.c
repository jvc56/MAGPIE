#include "engine_dispatch.h"

#include "../compat/cfile.h"
#include "../compat/chttp.h"
#include "../compat/cpath.h"
#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/cterm.h"
#include "../compat/ctime.h"
#include "../compat/memory_info.h"
#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/inference_defs.h"
#include "../def/kwg_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../def/wmp_defs.h"
#include "../ent/bag.h"
#include "../ent/bit_rack.h"
#include "../ent/board.h"
#include "../ent/board_layout.h"
#include "../ent/conversion_results.h"
#include "../ent/data_filepaths.h"
#include "../ent/endgame_results.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/heat_map.h"
#include "../ent/inference_results.h"
#include "../ent/inference_summary.h"
#include "../ent/klv.h"
#include "../ent/kwg.h"
#include "../ent/leave_rack.h"
#include "../ent/letter_distribution.h"
#include "../ent/lexicon_languages.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include "../ent/pat_eval.h"
#include "../ent/player.h"
#include "../ent/players_data.h"
#include "../ent/pool_shift.h"
#include "../ent/rack.h"
#include "../ent/rack_value_table.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/stats.h"
#include "../ent/validated_move.h"
#include "../ent/win_pct.h"
#include "../ent/wmp.h"
#include "../ent/words.h"
#include "../str/game_string.h"
#include "../str/letter_distribution_string.h"
#include "../str/move_string.h"
#include "../str/peg_string.h"
#include "../str/rack_string.h"
#include "../util/fileproxy.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "belief_sim.h"
#include "board_layout_files.h"
#include "browser_game.h"
#include "cmd_api.h"
#include "cmd_api_internal.h"
#include "config.h"
#include "convert.h"
#include "data_fetch.h"
#include "endgame.h"
#include "exec.h"
#include "gameplay.h"
#include "gcg.h"
#include "gcg_tokenizer.h"
#include "get_gcg.h"
#include "move_gen_threats.h"
#include "peg.h"
#include "plain_static.h"
#include "play_chooser.h"
#include "rack_draw.h"
#include "task_watch.h"
#include "wmp_maker.h"
#include "word_lookup.h"
#include "xs_game.h"
#include "xs_position.h"
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  MAGPIE_ENGINE_PROTOCOL = 1,
  // Snapshots of a running analysis come no closer together than this, however
  // often the relay polls.
  MAGPIE_ENGINE_SNAPSHOT_INTERVAL_NS = 200000000,
  // Enough for every move a rack has, which is how a client finds the rank
  // of a move its list doesn't show.
  MAGPIE_ENGINE_MAX_GENERATE_COUNT = 100000,
  MAGPIE_ENGINE_MAX_THREADS = 512,
  MAGPIE_ENGINE_MAX_PLIES = 50,
  MAGPIE_ENGINE_MAX_NUM_PLAYS = 1000,
  // The plays ranked by plain static equity for the plainStaticGap of a
  // finished sim's, pre-endgame solve's or endgame's plays: well past the
  // plays a sim takes.
  MAGPIE_ENGINE_PLAIN_STATIC_MOVES = 1000,
  // The most challenge bonus points a sim's play may be simmed with.
  MAGPIE_ENGINE_MAX_SIM_BONUS = 1000,
  // The largest score, either way, a request may set a player's to.
  MAGPIE_ENGINE_MAX_EDITED_SCORE = 100000,
  MAGPIE_ENGINE_MAX_RACK_LENGTH = 128,
  // The longest CGP a solveLine request takes, and its longest time limit.
  MAGPIE_ENGINE_MAX_CGP_LENGTH = 1024,
  MAGPIE_ENGINE_MAX_LINE_SECONDS = 60,
  // The most words a words request lists, and the longest letters it takes.
  MAGPIE_ENGINE_MAX_LOOKUP_WORDS = 2000,
  MAGPIE_ENGINE_MAX_LOOKUP_TEXT = 128,
  MAGPIE_ENGINE_DEFAULT_ENDGAME_LINES = 5,
  // An analysis option's value is a plain word or number, no longer than this.
  MAGPIE_ENGINE_MAX_OPTION_VALUE_LENGTH = 32,
  // An inference lists no more leaves than this.
  MAGPIE_ENGINE_MAX_INFERRED_LEAVES = 50,
  // How many inferences are kept, besides the last, for sims run again.
  MAGPIE_ENGINE_KEPT_INFERENCES = 7,
  // Searches with no more tiles in the bag than this are the late game's,
  // which a phone runs without the word map (D3), as wasmentry's
  // searchWordMapSource does.
  MAGPIE_ENGINE_LATE_GAME_BAG_TILES = 4,
  // How long a position link's encoder searches for its shortest form, as
  // wasmentry's does.
  XS_POSITION_SEARCH_MS = 20,
};

// A sim with no iteration limit runs until stopped or out of time; the engine
// needs some limit, so it gets one no sim reaches.
static const int64_t unlimited_sim_iterations = 1000000000000LL;

typedef enum {
  ANALYSIS_KIND_NONE,
  ANALYSIS_KIND_SIM,
  ANALYSIS_KIND_ENDGAME,
  ANALYSIS_KIND_PEG,
  ANALYSIS_KIND_INFER,
  // The play chooser's play for the player on turn (the choose command), and
  // its verdict on a play the player on turn announces (decidechallenge).
  ANALYSIS_KIND_CHOOSE,
  ANALYSIS_KIND_CHALLENGE,
  NUMBER_OF_ANALYSIS_KINDS,
} analysis_kind_t;

static const char *analysis_kind_name(analysis_kind_t kind) {
  switch (kind) {
  case ANALYSIS_KIND_ENDGAME:
    return "endgame";
  case ANALYSIS_KIND_PEG:
    return "peg";
  case ANALYSIS_KIND_INFER:
    return "infer";
  case ANALYSIS_KIND_CHOOSE:
    return "choose";
  case ANALYSIS_KIND_CHALLENGE:
    return "challenge";
  default:
    return "sim";
  }
}

static analysis_kind_t analysis_kind_from_name(const char *name) {
  if (strings_equal(name, "sim")) {
    return ANALYSIS_KIND_SIM;
  }
  if (strings_equal(name, "endgame")) {
    return ANALYSIS_KIND_ENDGAME;
  }
  if (strings_equal(name, "peg")) {
    return ANALYSIS_KIND_PEG;
  }
  if (strings_equal(name, "infer")) {
    return ANALYSIS_KIND_INFER;
  }
  if (strings_equal(name, "choose")) {
    return ANALYSIS_KIND_CHOOSE;
  }
  if (strings_equal(name, "challenge")) {
    return ANALYSIS_KIND_CHALLENGE;
  }
  return ANALYSIS_KIND_NONE;
}

// A download of data files into the first data path, on its own thread.
typedef struct DataDownload {
  cpthread_t thread;
  // An opening book (NULL url for data files): one gzipped file, unpacked
  // to books/<lexicon>.obk.
  char *book_url;
  char *book_gz_sha256;
  char *book_sha256;
  char *book_lexicon;
  char *base_url;
  char *data_dir;
  DataFetchFile *files;
  int count;
  int64_t total_bytes;
  // The rest under the mutex.
  cpthread_mutex_t mutex;
  int files_done;
  int64_t bytes_done;
  bool cancel;
  bool finished;
  char *error;
} DataDownload;

// A check for newer releases (D37), on its own thread: what the GitHub API's
// list of releases answered, checked to be JSON.
// A JSON document fetched on its own thread: the release list (D37) or
// MAGPIE-DATA's data manifest.
typedef struct ReleaseCheck {
  cpthread_t thread;
  char *url;
  // The Accept header to send, and what the document is, for its errors.
  const char *accept;
  const char *what;
  // The rest under the mutex.
  cpthread_mutex_t mutex;
  bool finished;
  char *body;
  char *error;
} ReleaseCheck;

// A word map built from a lexicon's KWG into the first data path, on its own
// thread.
typedef struct WordmapBuild {
  cpthread_t thread;
  char *lexicon;
  char *data_paths;
  char *data_dir;
  int threads;
  WMPBuildProgress *progress;
  // The rest under the mutex.
  cpthread_mutex_t mutex;
  bool finished;
  char *error;
} WordmapBuild;

// An inference set aside for a sim of its turn run again, with what it was
// inferred from (sim_inference_key): NULL when there is none.
typedef struct EngineKeptInference {
  char *key;
  KeptInference inference;
  // Greater the later it was set aside; 0 when there is none.
  uint64_t last_used;
} EngineKeptInference;

struct MagpieEngine {
  char *data_paths;
  // Long commands run on this handle's thread.
  Magpie *analysis;
  // Game actions and static move generation, which reply at once, run here,
  // beside any analysis.
  BrowserGameContext *game;
  // Configure's settings, applied when an analysis starts.
  char *wmp;
  int threads;
  bool inference;
  bool census;
  // Whether a sim at a game's first move shows the opening book's results
  // when there is a book for the lexicon (D20).
  bool book;
  // Whether late-game searches keep the word map. A phone releases it for
  // the endgame's memory (D3).
  bool late_game_wordmap;
  // The pool shift (-poolshift) of analyses and of the game context's
  // moves: "exact", or a weight. Leaves without a rack value table that fits
  // them take browser_game_pool_shift_fallback's in place of "exact".
  char *pool_shift;
  // What the inference in the analysis handle's results was inferred from:
  // the position, and the settings of the inference itself
  // (sim_inference_key), when the last analysis was a sim whose inference
  // finished, or an explicit one; NULL otherwise. A sim of the same position
  // with the same inference settings, whatever its own, draws from that
  // inference rather than inferring again. The running sim's, kept once it
  // finishes.
  char *sim_inference_key;
  char *running_sim_inference_key;
  // Earlier inferences, for sims of their turns run again.
  EngineKeptInference kept_inferences[MAGPIE_ENGINE_KEPT_INFERENCES];
  uint64_t kept_inference_uses;
  // The running analysis's inference summary as JSON (see
  // write_inference_summary), made the first time an event writes it, and
  // empty when the inference weighed no racks; NULL until then. Summing
  // over the random leaves takes a good part of a second for a short play,
  // and a sim that inferred first writes its inference with every snapshot.
  char *inference_summary;
  // The running analysis, if any.
  analysis_kind_t analysis_kind;
  int64_t analysis_id;
  bool stop_requested;
  // A pause that was accepted, whether poll has reported it (once every
  // worker stopped), and a resume of a reported pause that poll has yet to
  // report.
  bool pause_requested;
  bool pause_reported;
  bool resume_unreported;
  int64_t last_snapshot_ns;
  int64_t started_ns;
  // The time spent paused, which the analysis's elapsed time leaves out:
  // the pauses ended, and when the current one began (0 when none).
  int64_t paused_ns;
  int64_t pause_started_ns;
  // An analyze request that came while an analysis ran: the running one is
  // stopped, and poll starts this one when it finishes.
  char *pending_analyze;
  int64_t pending_id;
  analysis_kind_t pending_kind;
  // Events produced outside poll (a pending request replaced or cancelled),
  // comma-separated, for the next poll.
  StringBuilder *queued_events;
  // The last data download, running or finished, if any.
  DataDownload *download;
  // The last word map build, running or finished, if any.
  WordmapBuild *wordmap;
  // The last release check, running or finished, if any.
  ReleaseCheck *release_check;
  // The last fetch of MAGPIE-DATA's data manifest, running or finished, if
  // any.
  ReleaseCheck *manifest_fetch;
  // Command lines run as the command line program runs them (the command
  // request), on a handle of their own, made on first use, so that they never
  // touch the game or analysis the GUI shows.
  Magpie *command;
  // The rest of a line solved exactly (the solveLine request), on a handle of
  // its own, made on first use, so that the analysis keeps its results.
  Magpie *line_solver;
  // A contribute run (the contributeStart request), on a handle of its own,
  // what it is doing, and the path of its settings file.
  Magpie *contribute;
  TaskWatch *task_watch;
  char *contribute_settings;
  // The lexicon a words request looked up last, when the game context
  // didn't hold it: its word graph and letter distribution, loaded once.
  char *words_lexicon;
  KWG *words_kwg;
  LetterDistribution *words_ld;
  // A board layout was saved or deleted since the analysis handle last
  // started: it drops the one it holds before the next analysis.
  bool layouts_changed;
};

void magpie_engine_process_setup(void) {
  io_set_stream_out(stderr);
  cterm_disable_error_dialogs();
}

MagpieEngine *magpie_engine_create(const char *data_paths) {
  MagpieEngine *engine = malloc_or_die(sizeof(MagpieEngine));
  engine->data_paths = string_duplicate(data_paths);
  engine->analysis = magpie_create(data_paths);
  config_set_sim_lists_plays_during_inference(
      cmd_api_get_config(engine->analysis), true);
  engine->game = browser_game_context_create(data_paths);
  engine->wmp = string_duplicate("auto");
  engine->threads = 1;
  engine->inference = true;
  engine->census = false;
  engine->book = false;
  engine->late_game_wordmap = true;
  // MAGPIE's own default: off.
  engine->pool_shift = string_duplicate("0");
  engine->analysis_kind = ANALYSIS_KIND_NONE;
  engine->analysis_id = 0;
  engine->stop_requested = false;
  engine->pause_requested = false;
  engine->pause_reported = false;
  engine->resume_unreported = false;
  engine->last_snapshot_ns = 0;
  engine->started_ns = 0;
  engine->paused_ns = 0;
  engine->pause_started_ns = 0;
  engine->pending_analyze = NULL;
  engine->pending_id = 0;
  engine->queued_events = string_builder_create();
  engine->download = NULL;
  engine->wordmap = NULL;
  engine->release_check = NULL;
  engine->manifest_fetch = NULL;
  engine->command = NULL;
  engine->line_solver = NULL;
  engine->contribute = NULL;
  engine->task_watch = NULL;
  engine->contribute_settings = NULL;
  engine->words_lexicon = NULL;
  engine->words_kwg = NULL;
  engine->words_ld = NULL;
  engine->layouts_changed = false;
  engine->sim_inference_key = NULL;
  engine->running_sim_inference_key = NULL;
  memset(engine->kept_inferences, 0, sizeof(engine->kept_inferences));
  engine->kept_inference_uses = 0;
  engine->inference_summary = NULL;
  return engine;
}

static void data_download_destroy(DataDownload *download) {
  if (!download) {
    return;
  }
  cpthread_mutex_lock(&download->mutex);
  download->cancel = true;
  cpthread_mutex_unlock(&download->mutex);
  cpthread_join(download->thread);
  for (int file_idx = 0; file_idx < download->count; file_idx++) {
    free((char *)download->files[file_idx].path);
    free((char *)download->files[file_idx].source);
    free((char *)download->files[file_idx].sha256);
  }
  free(download->files);
  free(download->book_url);
  free(download->book_gz_sha256);
  free(download->book_sha256);
  free(download->book_lexicon);
  free(download->base_url);
  free(download->data_dir);
  free(download->error);
  free(download);
}

static void wordmap_build_destroy(WordmapBuild *build) {
  if (!build) {
    return;
  }
  wmp_build_progress_cancel(build->progress);
  cpthread_join(build->thread);
  wmp_build_progress_destroy(build->progress);
  free(build->lexicon);
  free(build->data_paths);
  free(build->data_dir);
  free(build->error);
  free(build);
}

// Waits for the check: a request that makes no progress fails within its
// timeout.
static void release_check_destroy(ReleaseCheck *check) {
  if (!check) {
    return;
  }
  cpthread_join(check->thread);
  free(check->url);
  free(check->body);
  free(check->error);
  free(check);
}

void magpie_engine_destroy(MagpieEngine *engine) {
  if (!engine) {
    return;
  }
  data_download_destroy(engine->download);
  release_check_destroy(engine->release_check);
  release_check_destroy(engine->manifest_fetch);
  wordmap_build_destroy(engine->wordmap);
  if (engine->command) {
    magpie_stop_current_command(engine->command);
    magpie_await(engine->command);
    magpie_destroy(engine->command);
  }
  if (engine->contribute) {
    // The task under way is handed back to the server first.
    magpie_stop_current_command(engine->contribute);
    magpie_await(engine->contribute);
    magpie_destroy(engine->contribute);
  }
  task_watch_destroy(engine->task_watch);
  free(engine->contribute_settings);
  magpie_destroy(engine->line_solver);
  free(engine->words_lexicon);
  kwg_destroy(engine->words_kwg);
  ld_destroy(engine->words_ld);
  magpie_destroy(engine->analysis);
  browser_game_context_destroy(engine->game);
  free(engine->data_paths);
  free(engine->wmp);
  free(engine->pool_shift);
  free(engine->pending_analyze);
  free(engine->sim_inference_key);
  free(engine->running_sim_inference_key);
  for (int kept_idx = 0; kept_idx < MAGPIE_ENGINE_KEPT_INFERENCES; kept_idx++) {
    free(engine->kept_inferences[kept_idx].key);
    inference_results_destroy(
        engine->kept_inferences[kept_idx].inference.results);
  }
  free(engine->inference_summary);
  string_builder_destroy(engine->queued_events);
  free(engine);
}

// --- Writing ---------------------------------------------------------------

static void write_error_reply(StringBuilder *reply, int64_t id,
                              const char *message) {
  string_builder_clear(reply);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_string_field(reply, "error", message, &first);
  json_write_object_end(reply);
}

// Values the moves of the player on turn in a game as move generation does,
// for the GUI to show two parts of their static equity apart: the value of
// each play's leave, with its pool shift, if any ("leaveValue"), and its PAT
// adjustment ("pat"). The rest of an equity is the score and any opening or
// pre-endgame adjustment. Also the plain equity a leave table alone gives,
// the score and the leave's own value ("rawEquity"). The exact leave values
// take long enough that each leave's is kept: the plays of one rack keep at
// most 2^RACK_SIZE leaves.
enum { MOVE_VALUER_MAX_LEAVES = 1 << RACK_SIZE };

typedef struct MoveValuer {
  const Game *game;
  int player_index;
  int tiles_on_rack;
  PATEvalContext pat;
  int count;
  Rack leaves[MOVE_VALUER_MAX_LEAVES];
  Equity values[MOVE_VALUER_MAX_LEAVES];
} MoveValuer;

// A valuer of the moves from rack of the player on turn in game, or NULL
// where their equity has no leave or PAT part: an empty bag, where the
// endgame adjustment takes their place, or a player who ranks by score.
static MoveValuer *move_valuer_create(const Game *game, const Rack *rack) {
  if (!game || !rack || game_get_real_bag_size(game) <= 0) {
    return NULL;
  }
  const int player_index = game_get_player_on_turn_index(game);
  if (player_get_move_sort_type(game_get_player(game, player_index)) !=
      MOVE_SORT_EQUITY) {
    return NULL;
  }
  MoveValuer *valuer = malloc_or_die(sizeof(MoveValuer));
  valuer->game = game;
  valuer->player_index = player_index;
  valuer->tiles_on_rack = rack_get_total_letters(rack);
  valuer->count = 0;
  pat_eval_context_load_for_mover(&valuer->pat, game, player_index);
  return valuer;
}

static void move_valuer_destroy(MoveValuer *valuer) { free(valuer); }

// The value of keeping leave, with its pool shift, if any.
static Equity move_valuer_leave_value(MoveValuer *valuer, const Rack *leave) {
  for (int leave_idx = 0; leave_idx < valuer->count; leave_idx++) {
    if (racks_are_equal(&valuer->leaves[leave_idx], leave)) {
      return valuer->values[leave_idx];
    }
  }
  const Equity value = get_shifted_leave_value(
      valuer->game, valuer->player_index, leave, valuer->tiles_on_rack);
  if (valuer->count < MOVE_VALUER_MAX_LEAVES) {
    rack_copy(&valuer->leaves[valuer->count], leave);
    valuer->values[valuer->count] = value;
    valuer->count++;
  }
  return value;
}

// Writes the move's "leaveValue" and "pat", in points, and its "rawEquity":
// its score and its leave's own value, without pool shift or PAT. From rack,
// the tiles it was played from.
static void write_move_value_parts(StringBuilder *sb, MoveValuer *valuer,
                                   const Move *move, const Rack *rack,
                                   bool *first) {
  Rack leave;
  rack_copy(&leave, rack);
  const int length = move_get_tiles_length(move);
  for (int tile_idx = 0; tile_idx < length; tile_idx++) {
    const MachineLetter ml = move_get_tile(move, tile_idx);
    if (ml == PLAYED_THROUGH_MARKER) {
      continue;
    }
    const MachineLetter taken = get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml;
    if (rack_get_letter(&leave, taken) == 0) {
      // Not a move from this rack: it has no parts to show.
      return;
    }
    rack_take_letter(&leave, taken);
  }
  json_write_double_field(
      sb, "leaveValue",
      equity_to_double(move_valuer_leave_value(valuer, &leave)), first);
  json_write_double_field(
      sb, "pat",
      equity_to_double(pat_eval_move_penalty(&valuer->pat, move, &leave)),
      first);
  const KLV *klv =
      player_get_klv(game_get_player(valuer->game, valuer->player_index));
  json_write_double_field(
      sb, "rawEquity",
      equity_to_double(move_get_score(move) + klv_get_leave_value(klv, &leave)),
      first);
}

// Writes a move. With a valuer (move_valuer_create), the parts of its static
// equity too.
static void write_move_fields(StringBuilder *sb, const Move *move,
                              const Board *board, const Rack *rack,
                              const LetterDistribution *ld, MoveValuer *valuer,
                              bool *first) {
  StringBuilder *text = string_builder_create();
  string_builder_add_move(text, board, move, ld, false);
  json_write_string_field(sb, "move", string_builder_peek(text), first);
  string_builder_clear(text);
  string_builder_add_ucgi_move(text, move, board, ld);
  json_write_string_field(sb, "ucgi", string_builder_peek(text), first);
  string_builder_clear(text);
  const game_event_t type = move_get_type(move);
  const char *type_name = "pass";
  if (type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    type_name = "place";
  } else if (type == GAME_EVENT_EXCHANGE) {
    type_name = "exchange";
  }
  json_write_string_field(sb, "type", type_name, first);
  json_write_int_field(sb, "score", equity_to_int(move_get_score(move)), first);
  json_write_double_field(sb, "equity",
                          type == GAME_EVENT_PASS
                              ? EQUITY_PASS_DISPLAY_DOUBLE
                              : equity_to_double(move_get_equity(move)),
                          first);
  if (rack && rack_get_dist_size(rack) > 0) {
    string_builder_add_move_leave(text, rack, move, ld);
  }
  json_write_string_field(sb, "leave", string_builder_peek(text), first);
  if (valuer && type != GAME_EVENT_PASS && rack) {
    write_move_value_parts(sb, valuer, move, rack, first);
  }
  if (type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    json_write_int_field(sb, "row", move_get_row_start(move), first);
    json_write_int_field(sb, "col", move_get_col_start(move), first);
    json_write_string_field(
        sb, "dir", move_get_dir(move) == BOARD_HORIZONTAL_DIRECTION ? "h" : "v",
        first);
  }
  // A placement's tiles in order along its word, "" where it plays through a
  // tile on the board; an exchange's tiles thrown in.
  json_write_array_start(sb, "tiles", first);
  const int length = type == GAME_EVENT_PASS ? 0 : move_get_tiles_length(move);
  for (int tile_idx = 0; tile_idx < length; tile_idx++) {
    if (tile_idx > 0) {
      string_builder_add_char(sb, ',');
    }
    const MachineLetter ml = move_get_tile(move, tile_idx);
    string_builder_clear(text);
    if (ml != PLAYED_THROUGH_MARKER || type == GAME_EVENT_EXCHANGE) {
      string_builder_add_user_visible_letter(text, ld, ml);
    }
    json_write_quoted(sb, string_builder_peek(text));
  }
  json_write_array_end(sb);
  string_builder_destroy(text);
}

// Writes, under `key`, each letter's chance of being among `tiles`, and a
// random draw's, in percent, in the letter distribution's order.
static void write_summary_letters(StringBuilder *sb, const char *key,
                                  const InferenceTilesSummary *tiles,
                                  const LetterDistribution *ld, bool *first) {
  StringBuilder *text = string_builder_create();
  json_write_array_start(sb, key, first);
  const int ld_size = ld_get_size(ld);
  for (int ml = 0; ml < ld_size; ml++) {
    if (ml > 0) {
      string_builder_add_char(sb, ',');
    }
    bool letter_first = true;
    json_write_object_start(sb);
    string_builder_clear(text);
    string_builder_add_user_visible_letter(text, ld, (MachineLetter)ml);
    json_write_string_field(sb, "letter", string_builder_peek(text),
                            &letter_first);
    json_write_double_field(sb, "pct", 100.0 * tiles->letter_chance[ml],
                            &letter_first);
    json_write_double_field(sb, "randomPct",
                            100.0 * tiles->letter_chance_random[ml],
                            &letter_first);
    json_write_object_end(sb);
  }
  json_write_array_end(sb);
  string_builder_destroy(text);
}

// Writes, under `key`, what an inference's summary says of a group of the
// player's tiles, the ones kept or the ones an exchange threw back: how many,
// each letter's chance of being among them, and how their
// value as a leave (when they have one), face value and vowels measure
// against as many tiles drawn at random.
static void write_summary_tiles(StringBuilder *sb, const char *key,
                                const InferenceTilesSummary *tiles,
                                const LetterDistribution *ld, bool *first) {
  json_write_raw_key(sb, key, first);
  bool inner = true;
  json_write_object_start(sb);
  json_write_int_field(sb, "count", tiles->count, &inner);
  write_summary_letters(sb, "letters", tiles, ld, &inner);
  if (tiles->has_leave_value) {
    json_write_double_field(sb, "leaveValue", tiles->leave_value, &inner);
    json_write_double_field(sb, "leaveValueRandom", tiles->leave_value_random,
                            &inner);
  }
  json_write_double_field(sb, "faceValue", tiles->face_value, &inner);
  json_write_double_field(sb, "faceValueRandom", tiles->face_value_random,
                          &inner);
  json_write_double_field(sb, "vowels", tiles->vowels, &inner);
  json_write_double_field(sb, "vowelsRandom", tiles->vowels_random, &inner);
  json_write_object_end(sb);
}

// Writes, under `key`, a bag's tiles by the tile: how many, the mean value of
// one as a leave, its mean face value, and the share that are vowels, in
// percent.
static void write_summary_bag(StringBuilder *sb, const char *key,
                              const BagSummary *bag, bool *first) {
  json_write_raw_key(sb, key, first);
  bool inner = true;
  json_write_object_start(sb);
  json_write_int_field(sb, "tiles", bag->tiles, &inner);
  json_write_double_field(sb, "tileValue", bag->tile_value, &inner);
  json_write_double_field(sb, "faceValue", bag->tile_face_value, &inner);
  json_write_double_field(sb, "vowelPct", 100.0 * bag->vowel_share, &inner);
  json_write_object_end(sb);
}

// Writes to `sb` the summary of what the inference says of the player's tiles
// and of the bag it leaves the player on turn (see inference_summary.h), as
// the TUI shows it: how it weighed the racks, how much the play told it, the
// tiles kept and those an exchange threw back, and the bag beside a full one.
// Writes nothing when the inference weighed no racks.
static void write_inference_summary_object(StringBuilder *sb,
                                           const Config *config,
                                           InferenceResults *results) {
  const LetterDistribution *ld = config_get_ld(config);
  // The leaves are valued as the player whose play was inferred values them.
  const Game *game = config_get_game(config);
  const KLV *klv = player_get_klv(
      game_get_player(game, 1 - game_get_player_on_turn_index(game)));
  InferenceSummary summary;
  inference_summary_fill(results, ld, klv, &summary);
  if (!summary.valid) {
    return;
  }
  BagSummary full_bag;
  bag_summary_fill_full(ld, klv, &full_bag);
  bool inner = true;
  json_write_object_start(sb);
  json_write_double_field(sb, "temperature", summary.temperature, &inner);
  json_write_double_field(sb, "margin", summary.equity_margin, &inner);
  if (summary.telegraphed_bits >= 0.0) {
    json_write_double_field(sb, "telegraphedBits", summary.telegraphed_bits,
                            &inner);
  }
  if (summary.kept.count > 0) {
    write_summary_tiles(sb, "kept", &summary.kept, ld, &inner);
  }
  if (summary.thrown.count > 0) {
    write_summary_tiles(sb, "thrown", &summary.thrown, ld, &inner);
  }
  if (summary.bag.tiles > 0) {
    write_summary_bag(sb, "bag", &summary.bag, &inner);
  }
  write_summary_bag(sb, "fullBag", &full_bag, &inner);
  json_write_object_end(sb);
}

// Writes "summary" (see write_inference_summary_object) from
// `*summary_cache`, making it first when it is NULL. Writes nothing when the
// inference weighed no racks.
static void write_inference_summary(StringBuilder *sb, const Config *config,
                                    InferenceResults *results,
                                    char **summary_cache, bool *first) {
  if (!*summary_cache) {
    StringBuilder *summary = string_builder_create();
    write_inference_summary_object(summary, config, results);
    *summary_cache = string_builder_dump_and_destroy(summary, NULL);
  }
  if ((*summary_cache)[0] == '\0') {
    return;
  }
  json_write_raw_key(sb, "summary", first);
  string_builder_add_string(sb, *summary_cache);
}

// Writes where the inference came from: "source", "belief" when ZeroBerry's
// belief networks (-ibelief) inferred it and "magpie" otherwise;
// "fallback", only when -ibelief is on and they did not, why not; and
// "known", the tiles the inference took as known to be on the player's rack
// ("" for none), as from a phony taken off: every rack it weighed holds
// them. They are among the leaves' tiles, which right after a phony taken
// off are the player's whole rack.
static void write_inference_source(StringBuilder *sb, const Config *config,
                                   const InferenceResults *results,
                                   const LetterDistribution *ld, bool *first) {
  const BeliefSimReport *report = NULL;
  const char *unavailable = NULL;
  const bool belief_on =
      config_get_belief_report(config, &report, &unavailable);
  const bool from_belief =
      belief_on && report != NULL && report->status == BELIEF_SIM_STATUS_USED;
  json_write_string_field(sb, "source", from_belief ? "belief" : "magpie",
                          first);
  if (belief_on && !from_belief) {
    const char *fallback = unavailable;
    if (fallback == NULL && report != NULL) {
      fallback = belief_sim_status_get_name(report->status);
    }
    if (fallback != NULL) {
      json_write_string_field(sb, "fallback", fallback, first);
    }
  }
  StringBuilder *known = string_builder_create();
  string_builder_add_rack(
      known, inference_results_get_target_known_unplayed_tiles(results), ld,
      false);
  json_write_string_field(sb, "known", string_builder_peek(known), first);
  string_builder_destroy(known);
}

// Writes "inference": what the opponent played (their tiles and score, or how
// many they exchanged), the leaves they most likely kept, best first (with
// what they exchanged, for an exchange), and each letter's chance to be among
// them against its chance in a random draw.
static void write_inference_results(StringBuilder *sb, const Config *config,
                                    char **summary_cache, bool *first) {
  InferenceResults *results = config_get_inference_results(config);
  const LetterDistribution *ld = config_get_ld(config);
  const int ld_size = ld_get_size(ld);
  const int exchanged =
      inference_results_get_target_number_of_tiles_exchanged(results);
  const Rack *played = inference_results_get_target_played_tiles(results);
  const Rack *known =
      inference_results_get_target_known_unplayed_tiles(results);
  const Rack *bag = inference_results_get_bag_as_rack(results);
  const inference_stat_t type =
      exchanged > 0 ? INFERENCE_TYPE_RACK : INFERENCE_TYPE_LEAVE;
  const Stat *equity_values =
      inference_results_get_equity_values(results, type);
  const double total_weight = stat_get_total_weight(equity_values);
  StringBuilder *text = string_builder_create();
  json_write_raw_key(sb, "inference", first);
  bool inner = true;
  json_write_object_start(sb);
  string_builder_add_rack(text, played, ld, false);
  json_write_string_field(sb, "played", string_builder_peek(text), &inner);
  string_builder_clear(text);
  json_write_int_field(sb, "exchanged", exchanged, &inner);
  json_write_int_field(
      sb, "score", equity_to_int(inference_results_get_target_score(results)),
      &inner);
  json_write_int_field(sb, "racks",
                       (int64_t)stat_get_num_samples(equity_values), &inner);
  write_inference_source(sb, config, results, ld, &inner);
  json_write_array_start(sb, "leaves", &inner);
  const LeaveRackList *leaves = inference_results_get_leave_rack_list(results);
  const int leave_count = leaves ? leave_rack_list_get_count(leaves) : 0;
  Rack rack;
  rack_set_dist_size(&rack, ld_size);
  for (int leave_idx = 0;
       leave_idx < leave_count && leave_idx < MAGPIE_ENGINE_MAX_INFERRED_LEAVES;
       leave_idx++) {
    const LeaveRack *leave = leave_rack_list_get_rack(leaves, leave_idx);
    if (leave_idx > 0) {
      string_builder_add_char(sb, ',');
    }
    bool leave_first = true;
    json_write_object_start(sb);
    leave_rack_get_leave(leave, &rack);
    string_builder_add_rack(text, &rack, ld, false);
    json_write_string_field(sb, "leave", string_builder_peek(text),
                            &leave_first);
    string_builder_clear(text);
    if (exchanged > 0) {
      leave_rack_get_exchanged(leave, &rack);
      string_builder_add_rack(text, &rack, ld, false);
      json_write_string_field(sb, "exchanged", string_builder_peek(text),
                              &leave_first);
      string_builder_clear(text);
    }
    json_write_double_field(
        sb, "pct",
        total_weight > 0 ? 100.0 * leave_rack_get_weight(leave) / total_weight
                         : 0.0,
        &leave_first);
    json_write_int_field(sb, "draws", leave_rack_get_draws(leave),
                         &leave_first);
    json_write_double_field(sb, "equity",
                            equity_to_double(leave_rack_get_equity(leave)),
                            &leave_first);
    json_write_object_end(sb);
  }
  json_write_array_end(sb);
  json_write_array_start(sb, "letters", &inner);
  const int tiles_played =
      exchanged > 0 ? exchanged : rack_get_total_letters(played);
  bool letter_written = false;
  for (MachineLetter ml = 0; ml < ld_size; ml++) {
    if (rack_get_letter(bag, ml) + rack_get_letter(known, ml) == 0) {
      continue;
    }
    if (letter_written) {
      string_builder_add_char(sb, ',');
    }
    letter_written = true;
    bool letter_first = true;
    json_write_object_start(sb);
    string_builder_add_user_visible_letter(text, ld, ml);
    json_write_string_field(sb, "letter", string_builder_peek(text),
                            &letter_first);
    string_builder_clear(text);
    const double weight =
        inference_results_get_weight_subtotal_sum_with_minimum(results, type,
                                                               ml, 1);
    json_write_double_field(
        sb, "pct", total_weight > 0 ? 100.0 * weight / total_weight : 0.0,
        &letter_first);
    json_write_double_field(sb, "randomPct",
                            100.0 * get_probability_for_random_minimum_draw(
                                        bag, known, ml, 1, tiles_played),
                            &letter_first);
    json_write_object_end(sb);
  }
  json_write_array_end(sb);
  write_inference_summary(sb, config, results, summary_cache, &inner);
  json_write_object_end(sb);
  string_builder_destroy(text);
}

// Writes "seconds" and, once the inference has finished, "inference".
static void write_inference(StringBuilder *sb, const Config *config,
                            double seconds, bool done, char **summary_cache,
                            bool *first) {
  json_write_double_field(sb, "seconds", seconds, first);
  const InferenceResults *results = config_get_inference_results(config);
  if (!done || !inference_results_get_valid_for_current_game_state(results)) {
    return;
  }
  write_inference_results(sb, config, summary_cache, first);
}

// Writes "plays":[...] from the sim's display copy, sorted best first.
// The opening book's plays for the rack, in its order, as a sim's (D20).
static void write_book_plays(StringBuilder *sb, const Config *config,
                             const OpeningBookRecord *record, bool *first) {
  json_write_int_field(sb, "iterations", 0, first);
  json_write_double_field(sb, "seconds", 0, first);
  json_write_raw_key(sb, "fromBook", first);
  string_builder_add_string(sb, "true");
  json_write_array_start(sb, "plays", first);
  const Game *game = config_get_game(config);
  const Board *board = game_get_board(game);
  const LetterDistribution *ld = config_get_ld(config);
  const Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  const MoveList *move_list = config_get_move_list(config);
  MoveValuer *valuer = move_valuer_create(game, rack);
  const int num_moves = opening_book_record_get_num_moves(record);
  int count = 0;
  if (move_list) {
    count = move_list_get_count(move_list);
    if (count > num_moves) {
      count = num_moves;
    }
  }
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const OpeningBookMove *book_move =
        opening_book_record_get_move(record, move_idx);
    if (move_idx > 0) {
      string_builder_add_char(sb, ',');
    }
    bool play_first = true;
    json_write_object_start(sb);
    write_move_fields(sb, move_list_get_move(move_list, move_idx), board, rack,
                      ld, valuer, &play_first);
    json_write_double_field(
        sb, "winPct", opening_book_move_get_win_pct(book_move), &play_first);
    json_write_double_field(sb, "winPctError", 0, &play_first);
    json_write_double_field(
        sb, "simEquity",
        equity_to_double(opening_book_move_get_equity(book_move)), &play_first);
    json_write_double_field(sb, "simEquityError", 0, &play_first);
    json_write_int_field(sb, "rollouts",
                         (int64_t)opening_book_move_get_iterations(book_move),
                         &play_first);
    json_write_object_end(sb);
  }
  move_valuer_destroy(valuer);
  json_write_array_end(sb);
}

// Writes "plies": for each ply of a simmed play's rollouts, from the reply to
// it on, the mean score and the share of bingos (in percent).
static void write_sim_play_plies(StringBuilder *sb, const SimmedPlay *play,
                                 int num_plies, bool *first) {
  json_write_array_start(sb, "plies", first);
  for (int ply_idx = 0; ply_idx < num_plies; ply_idx++) {
    if (ply_idx > 0) {
      string_builder_add_char(sb, ',');
    }
    bool ply_first = true;
    json_write_object_start(sb);
    json_write_double_field(
        sb, "score", stat_get_mean(simmed_play_get_score_stat(play, ply_idx)),
        &ply_first);
    json_write_double_field(
        sb, "bingo",
        stat_get_mean(simmed_play_get_bingo_stat(play, ply_idx)) * 100,
        &ply_first);
    json_write_double_field(
        sb, "scoreError",
        stat_get_sem(simmed_play_get_score_stat(play, ply_idx)), &ply_first);
    json_write_double_field(
        sb, "bingoError",
        stat_get_sem(simmed_play_get_bingo_stat(play, ply_idx)) * 100,
        &ply_first);
    json_write_object_end(sb);
  }
  json_write_array_end(sb);
}

// Writes a sim's plays, with "seconds" the time since the request: the sim's
// own clock starts only once it samples, after it sets up. A finished sim's
// plays also give "plainStaticGap": how far each is behind the best play by
// plain static equity (score and leave, without PAT, the pool shift or
// pre-endgame adjustments), in points, which grades a play that sims best
// though it looked worse.
static void write_sim_plays(StringBuilder *sb, const Config *config,
                            double seconds, bool finished, char **summary_cache,
                            bool *first) {
  const OpeningBookRecord *record = config_get_opening_book_record(config);
  if (record) {
    write_book_plays(sb, config, record, first);
    return;
  }
  SimResults *sim_results = config_get_sim_results(config);
  json_write_int_field(sb, "iterations",
                       (int64_t)sim_results_get_iteration_count(sim_results),
                       first);
  json_write_double_field(sb, "seconds", seconds, first);
  // How long the inference before the sim took, which a time limit that
  // counts it (-tliminfer) spends first.
  const InferenceResults *inference = config_get_inference_results(config);
  if (sim_results_get_num_infer_leaves(sim_results) > 0) {
    json_write_double_field(sb, "inferenceSeconds",
                            inference_results_get_elapsed_seconds(inference),
                            first);
    // The inference the sim drew the opponent's racks from, so the Infer
    // tab shows it rather than inferring again. Its own valid flag is left
    // as an explicit infer set it (config.c), so what says it is this sim's
    // is the sim having drawn from it, which it does only once it finished.
    if (!inference_results_get_interrupted(inference)) {
      write_inference_results(sb, config, summary_cache, first);
    }
  }
  json_write_array_start(sb, "plays", first);
  if (sim_results_lock_and_sort_display_simmed_plays(sim_results)) {
    const Game *game = config_get_game(config);
    const Board *board = game_get_board(game);
    const LetterDistribution *ld = config_get_ld(config);
    const Rack *rack = sim_results_get_rack(sim_results);
    const int count = sim_results_get_number_of_plays(sim_results);
    const int num_plies = sim_results_get_num_plies(sim_results);
    Game *plain_game = NULL;
    MoveList *plain_moves = NULL;
    if (finished) {
      plain_game = game_duplicate(game);
      plain_moves = move_list_create(MAGPIE_ENGINE_PLAIN_STATIC_MOVES);
      plain_static_generate(game, plain_game, plain_moves);
    }
    const bool opening = board_is_vertical_opening_transposable(board) &&
                         board_get_tiles_played(board) == 0;
    MoveValuer *valuer = move_valuer_create(game, rack);
    for (int play_idx = 0; play_idx < count; play_idx++) {
      const SimmedPlay *play =
          sim_results_get_display_simmed_play(sim_results, play_idx);
      if (play_idx > 0) {
        string_builder_add_char(sb, ',');
      }
      bool play_first = true;
      json_write_object_start(sb);
      write_move_fields(sb, simmed_play_get_move(play), board, rack, ld, valuer,
                        &play_first);
      const Stat *win_pct = simmed_play_get_win_pct_stat(play);
      const Stat *equity = simmed_play_get_equity_stat(play);
      json_write_double_field(sb, "winPct", stat_get_mean(win_pct) * 100,
                              &play_first);
      json_write_double_field(sb, "winPctError", stat_get_sem(win_pct) * 100,
                              &play_first);
      json_write_double_field(sb, "simEquity", stat_get_mean(equity),
                              &play_first);
      json_write_double_field(sb, "simEquityError", stat_get_sem(equity),
                              &play_first);
      // The blended utility the sim ranks by, on the scale of win%
      // (0 to 100), when its spread weight makes it differ from win%.
      if (simmed_play_get_utility_w_spread_is_set(play)) {
        const Stat *utility = simmed_play_get_utility_stat(play);
        json_write_double_field(sb, "utility", stat_get_mean(utility) * 100,
                                &play_first);
        json_write_double_field(sb, "utilityError", stat_get_sem(utility) * 100,
                                &play_first);
      }
      json_write_int_field(sb, "rollouts",
                           (int64_t)simmed_play_get_num_rollouts(play),
                           &play_first);
      const SimmedPlay *dominating_play =
          sim_results_get_dominating_play(sim_results, play);
      if (dominating_play) {
        StringBuilder *ucgi = string_builder_create();
        string_builder_add_ucgi_move(
            ucgi, simmed_play_get_move(dominating_play), board, ld);
        json_write_string_field(sb, "dominatedBy", string_builder_peek(ucgi),
                                &play_first);
        string_builder_destroy(ucgi);
      }
      if (plain_moves) {
        json_write_double_field(
            sb, "plainStaticGap",
            plain_static_gap(plain_moves, simmed_play_get_move(play), opening),
            &play_first);
      }
      write_sim_play_plies(sb, play, num_plies, &play_first);
      json_write_object_end(sb);
    }
    sim_results_unlock_display_infos(sim_results);
    move_valuer_destroy(valuer);
    move_list_destroy(plain_moves);
    game_destroy(plain_game);
  }
  json_write_array_end(sb);
}

// Writes one line of an endgame: its value for the player to move, the moves
// the exact search found ("exact" of them) and the greedy rest, each with its
// player and score, and "provisional" when the running search may still
// change it. With plain_moves (plain_static_generate's, at start), the line
// gives "plainStaticGap": how far its first move is behind the best play by
// plain static equity, in points.
static void write_endgame_line(StringBuilder *sb, const PVLine *line,
                               const Game *start, int value, int depth,
                               bool provisional, const MoveList *plain_moves) {
  bool first = true;
  json_write_object_start(sb);
  json_write_int_field(sb, "value", value, &first);
  json_write_int_field(sb, "exact", line->negamax_depth, &first);
  json_write_int_field(sb, "depth", depth, &first);
  if (provisional) {
    json_write_raw_key(sb, "provisional", &first);
    string_builder_add_string(sb, "true");
  }
  if (plain_moves && line->num_moves > 0) {
    Move root;
    small_move_to_move(&root, &line->moves[0], game_get_board(start));
    json_write_double_field(sb, "plainStaticGap",
                            plain_static_gap(plain_moves, &root, false),
                            &first);
  }
  json_write_array_start(sb, "moves", &first);
  Game *game = game_duplicate(start);
  const LetterDistribution *ld = game_get_ld(game);
  for (int move_idx = 0; move_idx < line->num_moves; move_idx++) {
    Move move;
    small_move_to_move(&move, &line->moves[move_idx], game_get_board(game));
    const int player = game_get_player_on_turn_index(game);
    if (move_idx > 0) {
      string_builder_add_char(sb, ',');
    }
    bool move_first = true;
    json_write_object_start(sb);
    json_write_int_field(sb, "player", player, &move_first);
    write_move_fields(sb, &move, game_get_board(game),
                      player_get_rack(game_get_player(game, player)), ld, NULL,
                      &move_first);
    play_move(&move, game, NULL);
    if (game_get_game_end_reason(game) == GAME_END_REASON_STANDARD) {
      const Rack *left = player_get_rack(
          game_get_player(game, game_get_player_on_turn_index(game)));
      StringBuilder *rack_text = string_builder_create();
      string_builder_add_rack(rack_text, left, ld, false);
      json_write_string_field(sb, "opponentRack",
                              string_builder_peek(rack_text), &move_first);
      json_write_int_field(sb, "rackPoints",
                           equity_to_int(calculate_end_rack_points(left, ld)),
                           &move_first);
      string_builder_destroy(rack_text);
    }
    json_write_object_end(sb);
  }
  game_destroy(game);
  json_write_array_end(sb);
  json_write_object_end(sb);
}

// The first move of a line, or INVALID_TINY_MOVE for an empty line.
static uint64_t endgame_line_root(const PVLine *line) {
  return line->num_moves > 0 ? line->moves[0].tiny_move : INVALID_TINY_MOVE;
}

// Whether a line starting with `root` is among the first `count` of `roots`.
static bool endgame_root_listed(const uint64_t *roots, int count,
                                uint64_t root) {
  for (int root_idx = 0; root_idx < count; root_idx++) {
    if (roots[root_idx] == root) {
      return true;
    }
  }
  return false;
}

// Writes "depth", "seconds" (the search's), "elapsed" (the analysis's, which
// goes on while the lines after the best are solved), "status" and "lines":
// while the search runs, its best line so far, extended from the
// transposition table, then the rest of the ranking at the last depth
// completed; once it is done, its best lines, best first, each as it is
// solved, with the ranking's provisional lines after them until the analysis
// ends (`final`). The final lines give "plainStaticGap" (write_endgame_line).
static void write_endgame_lines(StringBuilder *sb, const Config *config,
                                double elapsed, bool final, bool *first) {
  EndgameResults *results = config_get_endgame_results(config);
  endgame_results_lock(results, ENDGAME_RESULT_DISPLAY);
  endgame_results_lock(results, ENDGAME_RESULT_BEST);
  endgame_results_update_display_data(results);
  endgame_results_unlock(results, ENDGAME_RESULT_BEST);
  const int depth = endgame_results_get_depth(results, ENDGAME_RESULT_DISPLAY);
  json_write_int_field(sb, "depth", depth, first);
  json_write_double_field(sb, "seconds",
                          endgame_results_get_seconds_elapsed(results), first);
  json_write_double_field(sb, "elapsed", elapsed, first);
  const endgame_result_status_t status = endgame_results_get_status(results);
  const char *status_name = "running";
  if (status == ENDGAME_RESULT_STATUS_FINISHED) {
    status_name = "finished";
  } else if (status == ENDGAME_RESULT_STATUS_INTERRUPTED) {
    status_name = "interrupted";
  }
  json_write_string_field(sb, "status", status_name, first);
  const Game *start = endgame_results_get_start_game(results);
  Game *plain_game = NULL;
  MoveList *plain_moves = NULL;
  if (final && start) {
    plain_game = game_duplicate(start);
    plain_moves = move_list_create(MAGPIE_ENGINE_PLAIN_STATIC_MOVES);
    plain_static_generate(start, plain_game, plain_moves);
  }
  // The played move's own line, from the same solve, once it is done.
  if (start && endgame_results_get_actual_move_found(results)) {
    endgame_results_lock(results, ENDGAME_RESULT_ACTUAL);
    const PVLine actual =
        *endgame_results_get_pvline(results, ENDGAME_RESULT_ACTUAL);
    const int actual_value =
        endgame_results_get_value(results, ENDGAME_RESULT_ACTUAL);
    endgame_results_unlock(results, ENDGAME_RESULT_ACTUAL);
    json_write_raw_key(sb, "played", first);
    write_endgame_line(sb, &actual, start, actual_value, depth, false,
                       plain_moves);
  }
  json_write_array_start(sb, "lines", first);
  if (depth >= 0 && start) {
    int wanted = config_get_endgame_top_k(config);
    if (wanted < 1) {
      wanted = 1;
    }
    if (wanted > MAX_ENDGAME_DISPLAY_PVS) {
      wanted = MAX_ENDGAME_DISPLAY_PVS;
    }
    uint64_t roots[MAX_ENDGAME_DISPLAY_PVS];
    int written = 0;
    const int line_count = endgame_results_get_num_pvs(results);
    if (line_count == 0) {
      PVLine line =
          *endgame_results_get_pvline(results, ENDGAME_RESULT_DISPLAY);
      Game *extension = endgame_results_prepare_ext_game(results, start);
      pvline_extend_from_tt(&line, extension, endgame_results_get_tt(results),
                            endgame_results_get_solving_player(results),
                            endgame_results_get_max_depth(results));
      write_endgame_line(
          sb, &line, start,
          endgame_results_get_value(results, ENDGAME_RESULT_DISPLAY), depth,
          true, NULL);
      roots[written++] = endgame_line_root(&line);
    }
    for (int line_idx = 0; line_idx < line_count && written < wanted;
         line_idx++) {
      if (written > 0) {
        string_builder_add_char(sb, ',');
      }
      const PVLine *line = endgame_results_get_multi_pvline(results, line_idx);
      write_endgame_line(sb, line, start, line->score, depth, false,
                         plain_moves);
      roots[written++] = endgame_line_root(line);
    }
    if (!final) {
      endgame_results_lock(results, ENDGAME_RESULT_BEST);
      const int ranked_count = endgame_results_get_num_ranked_pvs(results);
      const int ranked_depth = endgame_results_get_ranked_depth(results);
      for (int line_idx = 0; line_idx < ranked_count && written < wanted;
           line_idx++) {
        const PVLine *line =
            endgame_results_get_ranked_pvline(results, line_idx);
        const uint64_t root = endgame_line_root(line);
        if (root == INVALID_TINY_MOVE ||
            endgame_root_listed(roots, written, root)) {
          continue;
        }
        if (written > 0) {
          string_builder_add_char(sb, ',');
        }
        write_endgame_line(sb, line, start, line->score, ranked_depth, true,
                           NULL);
        roots[written++] = root;
      }
      endgame_results_unlock(results, ENDGAME_RESULT_BEST);
    }
  }
  endgame_results_unlock(results, ENDGAME_RESULT_DISPLAY);
  json_write_array_end(sb);
  move_list_destroy(plain_moves);
  game_destroy(plain_game);
}

static const Rack *rack_on_turn(const Config *config) {
  const Game *game = config_get_game(config);
  return player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
}

// Writes one ranked pre-endgame play: its move, then its win chance and mean
// spread (null when unknown) over the bag orderings, how many it won, tied and
// lost (null when it was cut short), and the depth it was solved to.
// A play whose solve found no spread (one that looks only for wins) has
// "spreadEstimate": the mean of the spreads its draws' lines end with, from
// `outcomes` (null without them). With plain_moves (plain_static_generate's),
// it gives "plainStaticGap", as a sim's play does.
static void write_peg_row(StringBuilder *sb, const PegRankedCand *row,
                          int depth, const Board *board, const Rack *rack,
                          const LetterDistribution *ld,
                          const PegCandOutcomes *outcomes, int outcome_count,
                          const MoveList *plain_moves) {
  bool first = true;
  json_write_object_start(sb);
  write_move_fields(sb, &row->move, board, rack, ld, NULL, &first);
  if (plain_moves) {
    json_write_double_field(sb, "plainStaticGap",
                            plain_static_gap(plain_moves, &row->move, false),
                            &first);
  }
  json_write_raw_key(sb, "winPct", &first);
  if (row->weight_sum > 0 && isfinite(row->win_pct) && row->win_pct >= 0) {
    string_builder_add_formatted_string(sb, "%.4f", 100.0 * row->win_pct);
  } else {
    string_builder_add_string(sb, "null");
  }
  json_write_raw_key(sb, "spread", &first);
  if (row->spread_unknown || !isfinite(row->mean_spread)) {
    string_builder_add_string(sb, "null");
    double estimate = 0.0;
    if (row->weight_sum > 0 &&
        peg_outcomes_line_spread_mean(outcomes, outcome_count, &row->move,
                                      &estimate)) {
      json_write_double_field(sb, "spreadEstimate", estimate, &first);
    }
  } else {
    string_builder_add_formatted_string(sb, "%.4f", row->mean_spread);
  }
  if (row->cut) {
    json_write_raw_key(sb, "wins", &first);
    string_builder_add_string(sb, "null");
  } else {
    json_write_int_field(sb, "wins", row->win_count, &first);
    json_write_int_field(sb, "ties", row->tie_count, &first);
    json_write_int_field(sb, "losses",
                         row->weight_sum - row->win_count - row->tie_count,
                         &first);
  }
  json_write_int_field(sb, "depth", depth, &first);
  json_write_raw_key(sb, "cut", &first);
  string_builder_add_string(sb, row->cut ? "true" : "false");
  json_write_object_end(sb);
}

// Writes `count` ranked plays, all solved to `depth`, as elements of an array:
// each a write_peg_row, after a comma unless it is the array's first
// (*first_row).
static void write_peg_rows(StringBuilder *sb, const PegRankedCand *rows,
                           int count, int depth, const Config *config,
                           const PegCandOutcomes *outcomes, int outcome_count,
                           const MoveList *plain_moves, bool *first_row) {
  for (int row_idx = 0; row_idx < count; row_idx++) {
    if (!*first_row) {
      string_builder_add_char(sb, ',');
    }
    *first_row = false;
    write_peg_row(sb, &rows[row_idx], depth,
                  game_get_board(config_get_game(config)), rack_on_turn(config),
                  config_get_ld(config), outcomes, outcome_count, plain_moves);
  }
}

// Whether any of `count` candidates was solved without finding its spread.
static bool peg_any_spread_unknown(const PegRankedCand *rows, int count) {
  for (int row_idx = 0; row_idx < count; row_idx++) {
    if (rows[row_idx].spread_unknown) {
      return true;
    }
  }
  return false;
}

// Writes the pre-endgame solve's progress ("stage", "depth", "completed" and
// "total" of the stage's plays, "done") and "plays", its ranking so far: the
// current stage's, or the last stage's until the current one ranks any.
// Once the solve finished (`finished`), its plays give "plainStaticGap".
static void write_peg_plays(StringBuilder *sb, Config *config, double seconds,
                            bool finished, bool *first) {
  PegPollSnapshot *snapshot = calloc_or_die(1, sizeof(*snapshot));
  const bool armed = config_read_peg_poll(config, snapshot);
  json_write_double_field(sb, "seconds", seconds, first);
  json_write_int_field(sb, "stage", armed ? snapshot->stage : -1, first);
  json_write_int_field(sb, "depth", armed ? snapshot->fidelity_plies : 0,
                       first);
  int completed = 0;
  int total = 0;
  if (armed && snapshot->n_stage_history > 0) {
    const PegStageSnapshot *stage =
        &snapshot->stage_history[snapshot->n_stage_history - 1];
    completed = stage->cands_done;
    total = stage->field_size;
  }
  json_write_int_field(sb, "completed", completed, first);
  json_write_int_field(sb, "total", total, first);
  json_write_raw_key(sb, "done", first);
  string_builder_add_string(sb, armed && snapshot->done ? "true" : "false");
  json_write_array_start(sb, "plays", first);
  if (armed) {
    // The current stage's top plays, then those of the last stage's that it
    // has solved but that rank below them, then those it has not reached or
    // dropped, at the last stage's depth.
    const Game *game = config_get_game(config);
    // The draws' lines, for the estimates of plays solved with no spreads.
    const bool any_unknown =
        peg_any_spread_unknown(snapshot->entries, snapshot->n_entries) ||
        peg_any_spread_unknown(snapshot->lower_entries,
                               snapshot->n_lower_entries) ||
        peg_any_spread_unknown(snapshot->baseline_entries,
                               snapshot->n_baseline_entries);
    PegCandOutcomes *outcomes = NULL;
    int outcome_count = 0;
    if (any_unknown) {
      config_copy_peg_outcomes(config, &outcomes, &outcome_count);
    }
    Game *plain_game = NULL;
    MoveList *plain_moves = NULL;
    if (finished) {
      plain_game = game_duplicate(game);
      plain_moves = move_list_create(MAGPIE_ENGINE_PLAIN_STATIC_MOVES);
      plain_static_generate(game, plain_game, plain_moves);
    }
    bool first_row = true;
    write_peg_rows(sb, snapshot->entries, snapshot->n_entries,
                   snapshot->fidelity_plies, config, outcomes, outcome_count,
                   plain_moves, &first_row);
    write_peg_rows(sb, snapshot->lower_entries, snapshot->n_lower_entries,
                   snapshot->fidelity_plies, config, outcomes, outcome_count,
                   plain_moves, &first_row);
    write_peg_rows(sb, snapshot->baseline_entries, snapshot->n_baseline_entries,
                   snapshot->baseline_fidelity, config, outcomes, outcome_count,
                   plain_moves, &first_row);
    peg_cand_outcomes_destroy_array(outcomes, outcome_count);
    move_list_destroy(plain_moves);
    game_destroy(plain_game);
  }
  json_write_array_end(sb);
  // The play or plays being solved, and their draws (the PEG tab's In
  // progress table).
  json_write_raw_key(sb, "working", first);
  if (armed) {
    string_builder_add_peg_working_json(sb, snapshot, config_get_game(config));
  } else {
    string_builder_add_string(sb, "null");
  }
  free(snapshot);
}

// --- Validation ------------------------------------------------------------

// A rack goes into a command line, so it may hold letters, blanks and the
// brackets of multi-character letters, and nothing a parser could read as
// another argument.
static bool rack_text_is_safe(const char *rack) {
  if (strlen(rack) > MAGPIE_ENGINE_MAX_RACK_LENGTH) {
    return false;
  }
  for (const char *cursor = rack; *cursor; cursor++) {
    const unsigned char letter = (unsigned char)*cursor;
    if (letter <= ' ' || letter == '-' || letter == '"' || letter == '\'' ||
        letter == '\\' || letter == ';') {
      return false;
    }
  }
  return true;
}

// A played move: "8D RETAINS", "ex ABC" or "pass". Nothing that could end
// the command it goes into or start another move: no control characters,
// quotes, backslashes, semicolons or commas.
static bool played_move_is_safe(const char *played) {
  if (strlen(played) > MAGPIE_ENGINE_MAX_RACK_LENGTH) {
    return false;
  }
  for (const char *cursor = played; *cursor; cursor++) {
    const unsigned char letter = (unsigned char)*cursor;
    if ((letter < ' ' || letter == 127) || letter == '"' || letter == '\'' ||
        letter == '\\' || letter == ';' || letter == ',') {
      return false;
    }
  }
  return true;
}

// A position's CGP: printable, and nothing that could end the command it goes
// into or start another: no quotes, backslashes or semicolons.
static bool cgp_text_is_safe(const char *cgp) {
  if (*cgp == '\0' || strlen(cgp) > MAGPIE_ENGINE_MAX_CGP_LENGTH) {
    return false;
  }
  for (const char *cursor = cgp; *cursor; cursor++) {
    const unsigned char letter = (unsigned char)*cursor;
    if ((letter < ' ' || letter == 127) || letter == '"' || letter == '\'' ||
        letter == '\\' || letter == ';') {
      return false;
    }
  }
  return true;
}

static bool lexicon_name_is_safe(const char *lexicon) {
  return lexicon && *lexicon && data_filepaths_is_safe_name(lexicon) &&
         strchr(lexicon, '.') == NULL;
}

static bool table_setting_is_valid(const char *setting) {
  return strings_equal(setting, "auto") || strings_equal(setting, "true") ||
         strings_equal(setting, "false");
}

// --- Requests --------------------------------------------------------------

// Whether analyses of the kind run on games of the variant, at this build's
// sizes. No kind refuses a variant yet. One that does is asked here, by the
// function that it refuses by, so that hello can't say otherwise.
//
// What an analysis only does without, such as the opening book or the belief
// networks, is no refusal. One refusal is left out, as it depends on the
// letters too: endgames with racks of 8 and a large alphabet
// (endgame_supports_racks).
static bool analysis_supports_variant(analysis_kind_t kind,
                                      game_variant_t variant) {
  (void)variant;
  switch (kind) {
  case ANALYSIS_KIND_PEG:
    return peg_supports_rack_size();
  default:
    return true;
  }
}

// Writes an item of an array of strings.
static void write_list_item(StringBuilder *reply, const char *item,
                            bool *first) {
  if (!*first) {
    string_builder_add_char(reply, ',');
  }
  *first = false;
  json_write_quoted(reply, item);
}

// What a lexicon needs, besides its words, for games of the variant, or NULL
// for nothing. The engine reads WordSmog's words from a word graph of
// alphagrams, such as CSW21_alpha's. It takes another lexicon without
// complaint, and then finds few of its words.
static const char *variant_lexicon_needs(game_variant_t variant) {
  return variant == GAME_VARIANT_WORDSMOG ? "alphagrams" : NULL;
}

// hello's "variants": what this engine plays, for the app to choose an engine
// for a game, and which tabs to show for it. Every variant of game_variant_t
// is listed.
static void write_variants(StringBuilder *reply, bool *first) {
  json_write_array_start(reply, "variants", first);
  for (game_variant_t variant = GAME_VARIANT_UNKNOWN + 1;
       variant < NUMBER_OF_GAME_VARIANTS; variant++) {
    if (variant > GAME_VARIANT_UNKNOWN + 1) {
      string_builder_add_char(reply, ',');
    }
    bool variant_first = true;
    json_write_object_start(reply);
    StringBuilder *name = string_builder_create();
    string_builder_add_game_variant(name, variant);
    json_write_string_field(reply, "name", string_builder_peek(name),
                            &variant_first);
    string_builder_destroy(name);
    const char *needs = variant_lexicon_needs(variant);
    if (needs) {
      json_write_string_field(reply, "needs", needs, &variant_first);
    }
    json_write_array_start(reply, "analyses", &variant_first);
    bool analysis_first = true;
    for (analysis_kind_t kind = ANALYSIS_KIND_NONE + 1;
         kind < NUMBER_OF_ANALYSIS_KINDS; kind++) {
      if (analysis_supports_variant(kind, variant)) {
        write_list_item(reply, analysis_kind_name(kind), &analysis_first);
      }
    }
    if (threats_support_variant(variant)) {
      write_list_item(reply, "threats", &analysis_first);
    }
    json_write_array_end(reply);
    json_write_object_end(reply);
  }
  json_write_array_end(reply);
}

static void request_hello(StringBuilder *reply, int64_t id) {
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_int_field(reply, "protocol", MAGPIE_ENGINE_PROTOCOL, &first);
  json_write_string_field(reply, "version", config_get_magpie_version(),
                          &first);
  json_write_int_field(reply, "boardDim", BOARD_DIM, &first);
  json_write_int_field(reply, "rackSize", RACK_SIZE, &first);
  write_variants(reply, &first);
  json_write_object_end(reply);
}

// Whether a configure request's "poolShift" is one MAGPIE takes: "exact",
// or a weight from 0 to POOL_SHIFT_MAX_WEIGHT_MILLI thousandths in plain
// digits.
static bool pool_shift_setting_is_valid(const char *pool_shift) {
  if (strings_equal(pool_shift, "exact")) {
    return true;
  }
  const size_t length = strlen(pool_shift);
  if (length == 0 || length > MAGPIE_ENGINE_MAX_OPTION_VALUE_LENGTH) {
    return false;
  }
  int dots = 0;
  int digits = 0;
  for (size_t char_idx = 0; char_idx < length; char_idx++) {
    const char character = pool_shift[char_idx];
    if (character == '.') {
      dots++;
    } else if (character >= '0' && character <= '9') {
      digits++;
    } else {
      return false;
    }
  }
  return dots <= 1 && digits > 0 &&
         strtod(pool_shift, NULL) * 1000.0 <=
             (double)POOL_SHIFT_MAX_WEIGHT_MILLI;
}

static void request_configure(MagpieEngine *engine, const JsonValue *request,
                              StringBuilder *reply, int64_t id) {
  const char *wmp = json_get_string_or_null(request, "wmp");
  const char *pool_shift = json_get_string_or_null(request, "poolShift");
  const int threads = json_get_int_or(request, "threads", engine->threads);
  if ((wmp && !table_setting_is_valid(wmp)) ||
      (pool_shift && !pool_shift_setting_is_valid(pool_shift)) || threads < 1 ||
      threads > MAGPIE_ENGINE_MAX_THREADS) {
    write_error_reply(reply, id, "Invalid engine settings.");
    return;
  }
  if (pool_shift) {
    free(engine->pool_shift);
    engine->pool_shift = string_duplicate(pool_shift);
    browser_game_context_set_pool_shift(engine->game, pool_shift);
  }
  if (wmp) {
    free(engine->wmp);
    engine->wmp = string_duplicate(wmp);
  }
  engine->threads = threads;
  engine->inference = json_get_bool_or(request, "inference", engine->inference);
  engine->census = json_get_bool_or(request, "census", engine->census);
  engine->book = json_get_bool_or(request, "book", engine->book);
  engine->late_game_wordmap =
      json_get_bool_or(request, "lateGameWordmap", engine->late_game_wordmap);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_object_end(reply);
}

// The lexicon name of a .kwg path: its file name without directory or
// extension.
static char *lexicon_name_from_path(const char *path) {
  const char *name = path;
  for (const char *cursor = path; *cursor; cursor++) {
    if (*cursor == '/' || *cursor == '\\') {
      name = cursor + 1;
    }
  }
  char *result = string_duplicate(name);
  char *dot = strrchr(result, '.');
  if (dot) {
    *dot = '\0';
  }
  return result;
}

// Registers the language of each lexicon imported from a word list, from
// the <lexicon>.language files in the data folders (lexicon_languages.h).
static void load_lexicon_languages(const char *data_paths) {
  ErrorStack *errors = error_stack_create();
  StringList *paths = data_filepaths_get_all_data_path_names(
      data_paths, DATA_FILEPATH_TYPE_LEXICON_LANGUAGE, errors);
  error_stack_reset(errors);
  const int count = paths ? string_list_get_count(paths) : 0;
  for (int path_idx = 0; path_idx < count; path_idx++) {
    const char *path = string_list_get_string(paths, path_idx);
    char *name = lexicon_name_from_path(path);
    char *text = get_string_from_file(path, errors);
    if (error_stack_is_empty(errors) && text) {
      trim_whitespace(text);
      const ld_t ld_type = ld_get_type_from_ld_name(text, errors);
      if (error_stack_is_empty(errors)) {
        lexicon_languages_set(name, ld_type);
      }
    }
    error_stack_reset(errors);
    free(text);
    free(name);
  }
  string_list_destroy(paths);
  error_stack_destroy(errors);
}

static void request_lexica(const MagpieEngine *engine, StringBuilder *reply,
                           int64_t id) {
  load_lexicon_languages(engine->data_paths);
  ErrorStack *errors = error_stack_create();
  StringList *paths = data_filepaths_get_all_data_path_names(
      engine->data_paths, DATA_FILEPATH_TYPE_KWG, errors);
  // No lexica at all is an empty list, not an error: the GUI offers the
  // download.
  error_stack_reset(errors);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_array_start(reply, "lexica", &first);
  const int count = paths ? string_list_get_count(paths) : 0;
  int written = 0;
  for (int path_idx = 0; path_idx < count; path_idx++) {
    char *name =
        lexicon_name_from_path(string_list_get_string(paths, path_idx));
    char *distribution = ld_get_default_name_from_lexicon_name(name, errors);
    if (!error_stack_is_empty(errors)) {
      // A word list of no known language can't be played.
      error_stack_reset(errors);
      free(distribution);
      free(name);
      continue;
    }
    char *wordmap = data_filepaths_get_readable_filename(
        engine->data_paths, name, DATA_FILEPATH_TYPE_WORDMAP, errors);
    const bool has_wordmap = wordmap != NULL && error_stack_is_empty(errors);
    error_stack_reset(errors);
    free(wordmap);
    char *book = data_filepaths_get_readable_filename(
        engine->data_paths, name, DATA_FILEPATH_TYPE_OPENING_BOOK, errors);
    const bool has_opening_book = book != NULL && error_stack_is_empty(errors);
    error_stack_reset(errors);
    free(book);
    if (written > 0) {
      string_builder_add_char(reply, ',');
    }
    written++;
    bool lexicon_first = true;
    json_write_object_start(reply);
    json_write_string_field(reply, "name", name, &lexicon_first);
    json_write_string_field(reply, "distribution", distribution,
                            &lexicon_first);
    json_write_raw_key(reply, "hasWordmap", &lexicon_first);
    string_builder_add_string(reply, has_wordmap ? "true" : "false");
    json_write_raw_key(reply, "wordmapSupported", &lexicon_first);
    string_builder_add_string(
        reply, config_lexicon_supports_wordmap(name) ? "true" : "false");
    json_write_raw_key(reply, "hasOpeningBook", &lexicon_first);
    string_builder_add_string(reply, has_opening_book ? "true" : "false");
    json_write_object_end(reply);
    free(distribution);
    free(name);
  }
  json_write_array_end(reply);
  json_write_object_end(reply);
  string_list_destroy(paths);
  error_stack_destroy(errors);
}

// "layouts" -> {layouts}: the board layouts in the data folders.
static void request_layouts(const MagpieEngine *engine, StringBuilder *reply,
                            int64_t id) {
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "layouts", &first);
  board_layout_write_json_list(reply, engine->data_paths);
  json_write_object_end(reply);
}

// Drops the board layout a configuration holds, if any but the default.
static void forget_board_layout(Config *config) {
  if (!config) {
    return;
  }
  ErrorStack *errors = error_stack_create();
  config_forget_board_layout(config, errors);
  // Left as it was, the next game says what is wrong with the data.
  error_stack_destroy(errors);
}

// "saveLayout" {name, text}, "deleteLayout" {name} -> {}: writes or removes a
// layout of the user's. The games on it take it as it now is from their next
// request, and the analyses from the next one started.
static void request_change_layout(MagpieEngine *engine,
                                  const JsonValue *request, bool deletes,
                                  StringBuilder *reply, int64_t id) {
  const char *name = json_get_string_or_null(request, "name");
  const char *text = json_get_string_or_null(request, "text");
  ErrorStack *errors = error_stack_create();
  if (deletes) {
    board_layout_delete(engine->data_paths, name ? name : "", errors);
  } else {
    board_layout_save(engine->data_paths, name ? name : "", text ? text : "",
                      errors);
  }
  if (!error_stack_is_empty(errors)) {
    char *message = error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
    error_stack_destroy(errors);
    return;
  }
  error_stack_destroy(errors);
  forget_board_layout(browser_game_context_get_config(engine->game));
  if (engine->line_solver) {
    forget_board_layout(cmd_api_get_config(engine->line_solver));
  }
  engine->layouts_changed = true;
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_object_end(reply);
}

// Whether the config holds `name`'s KWG and KLV for both players, so it
// needs neither file again until it loads another lexicon.
static bool config_holds_lexicon(const Config *config, const char *name) {
  const PlayersData *players_data = config_get_players_data(config);
  const players_data_t types[] = {PLAYERS_DATA_TYPE_KWG, PLAYERS_DATA_TYPE_KLV};
  for (int type_idx = 0; type_idx < 2; type_idx++) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      if (!strings_equal(players_data_get_data_name(
                             players_data, types[type_idx], player_idx),
                         name)) {
        return false;
      }
    }
  }
  return true;
}

// "loadedLexica" -> lexica: the lexica both the game context and the
// analysis handle hold, whose KWG and KLV files neither reads again until
// it loads another lexicon. The web worker drops those files' bytes.
static void request_loaded_lexica(const MagpieEngine *engine,
                                  StringBuilder *reply, int64_t id) {
  const Config *game_config = browser_game_context_get_config(engine->game);
  const Config *analysis_config = cmd_api_get_config(engine->analysis);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_array_start(reply, "lexica", &first);
  const char *name =
      game_config
          ? players_data_get_data_name(config_get_players_data(game_config),
                                       PLAYERS_DATA_TYPE_KWG, 0)
          : NULL;
  if (name && analysis_config && config_holds_lexicon(game_config, name) &&
      config_holds_lexicon(analysis_config, name)) {
    string_builder_add_json_string(reply, name);
  }
  json_write_array_end(reply);
  json_write_object_end(reply);
}

// The letter distribution of a lexicon: each letter in the distribution's own
// order, the blank first, with its blank-designated form, count, score and
// whether it is a vowel. Multi-character letters are bracketed, as in CGP.
static void request_distribution(const MagpieEngine *engine,
                                 const JsonValue *request, StringBuilder *reply,
                                 int64_t id) {
  const char *lexicon = json_get_string_or_null(request, "lexicon");
  if (!lexicon_name_is_safe(lexicon)) {
    write_error_reply(reply, id, "Invalid lexicon.");
    return;
  }
  ErrorStack *errors = error_stack_create();
  char *ld_name = ld_get_default_name_from_lexicon_name(lexicon, errors);
  LetterDistribution *ld = error_stack_is_empty(errors)
                               ? ld_create(engine->data_paths, ld_name, errors)
                               : NULL;
  if (!ld || !error_stack_is_empty(errors)) {
    char *message = error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
  } else {
    bool first = true;
    json_write_object_start(reply);
    json_write_int_field(reply, "id", id, &first);
    json_write_string_field(reply, "name", ld_name, &first);
    json_write_array_start(reply, "letters", &first);
    StringBuilder *letter = string_builder_create();
    for (int ml = 0; ml < ld_get_size(ld); ml++) {
      if (ml > 0) {
        string_builder_add_char(reply, ',');
      }
      bool letter_first = true;
      json_write_object_start(reply);
      string_builder_clear(letter);
      string_builder_add_user_visible_letter(letter, ld, (MachineLetter)ml);
      json_write_string_field(reply, "letter", string_builder_peek(letter),
                              &letter_first);
      string_builder_clear(letter);
      if (ml != BLANK_MACHINE_LETTER) {
        string_builder_add_user_visible_letter(
            letter, ld, get_blanked_machine_letter((MachineLetter)ml));
      }
      json_write_string_field(reply, "blank", string_builder_peek(letter),
                              &letter_first);
      json_write_int_field(reply, "count", ld_get_dist(ld, (MachineLetter)ml),
                           &letter_first);
      json_write_int_field(reply, "score",
                           equity_to_int(ld_get_score(ld, (MachineLetter)ml)),
                           &letter_first);
      json_write_raw_key(reply, "vowel", &letter_first);
      string_builder_add_string(
          reply, ld_get_is_vowel(ld, (MachineLetter)ml) ? "true" : "false");
      json_write_object_end(reply);
    }
    string_builder_destroy(letter);
    json_write_array_end(reply);
    json_write_object_end(reply);
  }
  ld_destroy(ld);
  free(ld_name);
  error_stack_destroy(errors);
}

// The on-turn player's chance of winning, in percent, by the win percentage
// table of the lexicon's letter distribution (winpct_<distribution>, as a sim
// plays with by default): ahead by spread, with bag tiles in the bag and
// onTurnRack and offTurnRack on the racks, and with their spread changed by
// change points (a challenge bonus the other player got, say).
static void request_win_pct(const MagpieEngine *engine,
                            const JsonValue *request, StringBuilder *reply,
                            int64_t id) {
  const char *lexicon = json_get_string_or_null(request, "lexicon");
  const int spread = json_get_int_or(request, "spread", 0);
  const int change = json_get_int_or(request, "change", 0);
  const int bag_tiles = json_get_int_or(request, "bag", -1);
  const int on_turn_rack = json_get_int_or(request, "onTurnRack", -1);
  const int off_turn_rack = json_get_int_or(request, "offTurnRack", -1);
  if (!lexicon_name_is_safe(lexicon) || bag_tiles < 0 || on_turn_rack < 0 ||
      on_turn_rack > RACK_SIZE || off_turn_rack < 0 ||
      off_turn_rack > RACK_SIZE) {
    write_error_reply(reply, id, "Invalid lexicon or tile counts.");
    return;
  }
  ErrorStack *errors = error_stack_create();
  char *ld_name = ld_get_default_name_from_lexicon_name(lexicon, errors);
  char *table_name =
      error_stack_is_empty(errors) ? win_pct_get_default_name(ld_name) : NULL;
  WinPct *win_pct = table_name
                        ? win_pct_create(engine->data_paths, table_name, errors)
                        : NULL;
  if (!win_pct || !error_stack_is_empty(errors)) {
    char *message = error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
  } else if ((unsigned int)bag_tiles > win_pct_get_max_bag(win_pct)) {
    write_error_reply(reply, id,
                      "The win percentage table doesn't cover that many "
                      "tiles in the bag.");
  } else {
    const float before =
        win_pct_get(win_pct, spread, (unsigned int)bag_tiles,
                    (unsigned int)on_turn_rack, (unsigned int)off_turn_rack);
    const float after =
        win_pct_get(win_pct, spread + change, (unsigned int)bag_tiles,
                    (unsigned int)on_turn_rack, (unsigned int)off_turn_rack);
    bool first = true;
    json_write_object_start(reply);
    json_write_int_field(reply, "id", id, &first);
    json_write_double_field(reply, "winPct", 100.0 * before, &first);
    json_write_double_field(reply, "changedWinPct", 100.0 * after, &first);
    json_write_object_end(reply);
  }
  win_pct_destroy(win_pct);
  free(table_name);
  free(ld_name);
  error_stack_destroy(errors);
}

typedef struct GameActionName {
  const char *name;
  BrowserGameAction action;
} GameActionName;

static const GameActionName game_action_names[] = {
    {"import", BROWSER_GAME_IMPORT},
    {"commit", BROWSER_GAME_COMMIT},
    {"note", BROWSER_GAME_NOTE},
    {"challenge", BROWSER_GAME_CHALLENGE},
    {"deal", BROWSER_GAME_DEAL},
    {"liveMove", BROWSER_GAME_LIVE_MOVE},
    {"liveChallenge", BROWSER_GAME_LIVE_CHALLENGE},
    {"liveMoveUnchallenged", BROWSER_GAME_LIVE_MOVE_UNCHALLENGED},
};

static const char *string_or_empty(const JsonValue *request, const char *key) {
  const char *value = json_get_string_or_null(request, key);
  return value ? value : "";
}

static void request_game(MagpieEngine *engine, const JsonValue *request,
                         StringBuilder *reply, int64_t id) {
  const char *action_name = string_or_empty(request, "action");
  int action = -1;
  for (size_t action_idx = 0;
       action_idx < sizeof(game_action_names) / sizeof(game_action_names[0]);
       action_idx++) {
    if (strings_equal(action_name, game_action_names[action_idx].name)) {
      action = (int)game_action_names[action_idx].action;
    }
  }
  const char *lexicon = string_or_empty(request, "lexicon");
  if (action < 0 || !lexicon_name_is_safe(lexicon)) {
    write_error_reply(reply, id, "Invalid game action or lexicon.");
    return;
  }
  char *result = browser_game_context_action(
      engine->game, string_or_empty(request, "gcg"), lexicon,
      json_get_int_or(request, "eventIndex", 0),
      string_or_empty(request, "rack"), string_or_empty(request, "move"),
      string_or_empty(request, "note"), (BrowserGameAction)action,
      string_or_empty(request, "cgp"),
      (unsigned int)json_get_int64_or(request, "seed", 0),
      json_get_int_or(request, "player", 0),
      json_get_int_or(request, "challengeRule", 0));
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "result", &first);
  string_builder_add_string(reply, result);
  json_write_object_end(reply);
  free(result);
}

// The value of a GCG pragma line "#<pragma> <value>", trimmed, or NULL.
static char *gcg_pragma_value(const char *line, size_t line_length,
                              const char *pragma) {
  const size_t pragma_length = strlen(pragma);
  if (line_length <= pragma_length + 1 || line[0] != '#' ||
      strncmp(line + 1, pragma, pragma_length) != 0 ||
      (line[pragma_length + 1] != ' ' && line[pragma_length + 1] != '\t')) {
    return NULL;
  }
  const size_t value_length = line_length - pragma_length - 1;
  char *value = malloc_or_die(value_length + 1);
  memcpy(value, line + pragma_length + 1, value_length);
  value[value_length] = '\0';
  trim_whitespace(value);
  return value;
}

// Whether the line is one of a game's events, which end a GCG's settings.
static bool gcg_token_is_event(gcg_token_t token) {
  switch (token) {
  case GCG_MOVE_TOKEN:
  case GCG_PHONY_TILES_RETURNED_TOKEN:
  case GCG_PASS_TOKEN:
  case GCG_CHALLENGE_BONUS_TOKEN:
  case GCG_EXCHANGE_TOKEN:
  case GCG_END_RACK_POINTS_TOKEN:
  case GCG_TIME_PENALTY_TOKEN:
  case GCG_END_RACK_PENALTY_TOKEN:
    return true;
  default:
    return false;
  }
}

// The value of the first `token` line, trimmed, among the GCG's settings, or
// NULL with none. Lines are matched as the GCG parser matches them.
static char *gcg_setting_value(const StringSplitter *lines, gcg_token_t token) {
  const int num_lines = string_splitter_get_number_of_items(lines);
  for (int line_idx = 0; line_idx < num_lines; line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    GCGCapture captures[GCG_MAX_CAPTURES];
    const gcg_token_t line_token = gcg_tokenize_line(line, captures);
    if (gcg_token_is_event(line_token)) {
      return NULL;
    }
    if (line_token == token) {
      char *value = get_substring(line, captures[1].start, captures[1].end);
      trim_whitespace(value);
      return value;
    }
  }
  return NULL;
}

// A GCG header's "variant" and "board". They are what the file says, the same
// from every engine, so that one engine's reply can choose another to open the
// game: a variant or a size that this engine doesn't play is no error here.
static void write_gcg_rules(const MagpieEngine *engine, const char *gcg,
                            StringBuilder *reply, bool *first) {
  StringSplitter *lines = split_string_by_newline(gcg, true);
  char *named_variant = gcg_setting_value(lines, GCG_GAME_TYPE_TOKEN);
  // In lower case, as hello's names are.
  char *variant =
      to_lower_case(named_variant ? named_variant : GAME_VARIANT_CLASSIC_NAME);
  json_write_string_field(reply, "variant", variant, first);
  free(variant);
  free(named_variant);

  char *named_layout = gcg_setting_value(lines, GCG_BOARD_LAYOUT_TOKEN);
  string_splitter_destroy(lines);
  if (!named_layout) {
    return;
  }
  char *layout = get_internal_board_layout_name(named_layout);
  free(named_layout);
  if (!board_layout_is_name_standard(layout)) {
    json_write_raw_key(reply, "board", first);
    bool board_first = true;
    json_write_object_start(reply);
    json_write_string_field(reply, "name", layout, &board_first);
    const int board_dim =
        data_filepaths_is_safe_name(layout)
            ? board_layout_read_board_dim(engine->data_paths, layout)
            : 0;
    if (board_dim > 0) {
      json_write_int_field(reply, "dim", board_dim, &board_first);
    }
    json_write_object_end(reply);
  }
  free(layout);
}

// Reads a GCG's header without parsing its moves, which need its lexicon:
// the GUI asks what lexicon a file names before importing it (D52).
static void request_gcg_header(const MagpieEngine *engine,
                               const JsonValue *request, StringBuilder *reply,
                               int64_t id) {
  const char *gcg = string_or_empty(request, "gcg");
  char *lexicon = NULL;
  char *players[2] = {NULL, NULL};
  const char *line = gcg;
  while (*line) {
    const char *end = strchr(line, '\n');
    const size_t length = end ? (size_t)(end - line) : strlen(line);
    if (!lexicon) {
      lexicon = gcg_pragma_value(line, length, "lexicon");
    }
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      if (!players[player_idx]) {
        players[player_idx] = gcg_pragma_value(
            line, length, player_idx == 0 ? "player1" : "player2");
      }
    }
    if (!end) {
      break;
    }
    line = end + 1;
  }
  const bool from_header = lexicon != NULL && *lexicon;
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_string_field(
      reply, "lexicon",
      from_header ? lexicon : string_or_empty(request, "fallbackLexicon"),
      &first);
  json_write_raw_key(reply, "lexiconFromHeader", &first);
  string_builder_add_string(reply, from_header ? "true" : "false");
  json_write_array_start(reply, "players", &first);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (player_idx > 0) {
      string_builder_add_char(reply, ',');
    }
    // "#player1 <nickname> <full name>"
    const char *nickname = players[player_idx] ? players[player_idx] : "";
    const char *space = strchr(nickname, ' ');
    bool player_first = true;
    json_write_object_start(reply);
    if (space) {
      char *nick = string_duplicate(nickname);
      nick[space - nickname] = '\0';
      json_write_string_field(reply, "nickname", nick, &player_first);
      char *full = string_duplicate(space + 1);
      trim_whitespace(full);
      json_write_string_field(reply, "name", full, &player_first);
      free(full);
      free(nick);
    } else {
      json_write_string_field(reply, "nickname", nickname, &player_first);
      json_write_string_field(reply, "name", nickname, &player_first);
    }
    json_write_object_end(reply);
  }
  json_write_array_end(reply);
  write_gcg_rules(engine, gcg, reply, &first);
  json_write_object_end(reply);
  free(players[0]);
  free(players[1]);
  free(lexicon);
}

// "fetchGcg" {source} -> {gcg}: a game's GCG from where the command line's
// `load` takes one: a cross-tables or woogles.io game id or URL, a GCG's URL,
// or a file. It waits for the download, which wasm builds cannot make.
static void request_fetch_gcg(const JsonValue *request, StringBuilder *reply,
                              int64_t id) {
  const char *source = string_or_empty(request, "source");
  if (!*source) {
    write_error_reply(reply, id, "Fetching a GCG needs a source.");
    return;
  }
  ErrorStack *errors = error_stack_create();
  GetGCGArgs args = {.source_identifier = source};
  GetGCGResult result = {0};
  get_gcg(&args, &result, errors);
  if (!error_stack_is_empty(errors)) {
    char *message = error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
  } else {
    bool first = true;
    json_write_object_start(reply);
    json_write_int_field(reply, "id", id, &first);
    json_write_string_field(reply, "gcg",
                            result.gcg_string ? result.gcg_string : "", &first);
    json_write_object_end(reply);
  }
  get_gcg_reset_result(&result);
  error_stack_destroy(errors);
}

// Moves the configuration, whose game history holds a parsed GCG, to the
// position before event `event_index`, with `rack` on turn when one is given.
static void position_at_event(Config *config, int event_index, const char *rack,
                              ErrorStack *errors) {
  const char *commands[3] = {"goto end", NULL, NULL};
  char *goto_command = get_formatted_string("goto %d", event_index);
  char *rack_command = *rack ? get_formatted_string("rack %s", rack) : NULL;
  commands[1] = goto_command;
  commands[2] = rack_command;
  for (int command_idx = 0; command_idx < 3; command_idx++) {
    if (!commands[command_idx] || !error_stack_is_empty(errors)) {
      continue;
    }
    char *output = NULL;
    run_str_api_command(config, errors, commands[command_idx], &output);
    free(output);
  }
  free(rack_command);
  free(goto_command);
}

// The move a generate request typed ("move"), as the GUI lists it: its
// fields and the phonies it forms ("typed":{...,"phonies":[...]}), or
// "typedError" when it isn't a move here. A phony is allowed, as a play
// committed with one is.
static void write_typed_move(StringBuilder *reply, const Config *config,
                             const char *typed, const Board *board,
                             const Rack *rack, const LetterDistribution *ld,
                             bool *first) {
  const Game *game = config_get_game(config);
  ErrorStack *errors = error_stack_create();
  ValidatedMoves *vms = validated_moves_create(
      game, game_get_player_on_turn_index(game), typed, true, true, errors);
  if (!error_stack_is_empty(errors) ||
      validated_moves_get_number_of_moves(vms) != 1) {
    char *message = error_stack_is_empty(errors)
                        ? string_duplicate("Type one move.")
                        : error_stack_get_string_and_reset(errors);
    json_write_string_field(reply, "typedError", message, first);
    free(message);
  } else {
    const Move *move = validated_moves_get_move(vms, 0);
    json_write_raw_key(reply, "typed", first);
    bool typed_first = true;
    json_write_object_start(reply);
    MoveValuer *valuer = move_valuer_create(game, rack);
    write_move_fields(reply, move, board, rack, ld, valuer, &typed_first);
    move_valuer_destroy(valuer);
    json_write_array_start(reply, "phonies", &typed_first);
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      const FormedWords *words = validated_moves_get_formed_words(vms, 0);
      StringBuilder *word = string_builder_create();
      bool any = false;
      for (int word_idx = 0; word_idx < formed_words_get_num_words(words);
           word_idx++) {
        if (formed_words_get_word_valid(words, word_idx)) {
          continue;
        }
        if (any) {
          string_builder_add_char(reply, ',');
        }
        any = true;
        string_builder_clear(word);
        for (int letter_idx = 0;
             letter_idx < formed_words_get_word_length(words, word_idx);
             letter_idx++) {
          string_builder_add_user_visible_letter(
              word, ld,
              formed_words_get_word_letter(words, word_idx, letter_idx));
        }
        json_write_quoted(reply, string_builder_peek(word));
      }
      string_builder_destroy(word);
    }
    json_write_array_end(reply);
    json_write_object_end(reply);
  }
  validated_moves_destroy(vms);
  error_stack_destroy(errors);
}

static void request_generate(MagpieEngine *engine, const JsonValue *request,
                             StringBuilder *reply, int64_t id) {
  const char *lexicon = string_or_empty(request, "lexicon");
  const char *rack = string_or_empty(request, "rack");
  const int count = json_get_int_or(request, "count", 15);
  if (!lexicon_name_is_safe(lexicon) || !rack_text_is_safe(rack) || count < 1 ||
      count > MAGPIE_ENGINE_MAX_GENERATE_COUNT) {
    write_error_reply(reply, id, "Invalid lexicon, rack or move count.");
    return;
  }
  // Importing loads the record onto the game context's configuration.
  char *imported = browser_game_context_action(
      engine->game, string_or_empty(request, "gcg"), lexicon, 0, "", "", "",
      BROWSER_GAME_IMPORT, "", 0, 0, 0);
  const bool import_failed = has_prefix("{\"error\":", imported);
  if (import_failed) {
    string_builder_add_formatted_string(reply, "{\"id\":%lld,\"result\":%s}",
                                        (long long)id, imported);
    free(imported);
    return;
  }
  free(imported);
  Config *config = browser_game_context_get_config(engine->game);
  ErrorStack *errors = error_stack_create();
  position_at_event(config, json_get_int_or(request, "eventIndex", 0), rack,
                    errors);
  if (error_stack_is_empty(errors) && rack_is_empty(rack_on_turn(config))) {
    error_stack_push(errors, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
                     string_duplicate("Enter a rack to generate moves for."));
  }
  if (error_stack_is_empty(errors)) {
    char *command = get_formatted_string("generate -numplays %d", count);
    char *output = NULL;
    run_str_api_command(config, errors, command, &output);
    free(output);
    free(command);
  }
  if (!error_stack_is_empty(errors)) {
    char *message = error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
    error_stack_destroy(errors);
    return;
  }
  error_stack_destroy(errors);
  const MoveList *move_list = config_get_move_list(config);
  const Board *board = game_get_board(config_get_game(config));
  const LetterDistribution *ld = config_get_ld(config);
  const Rack *rack_in_play = rack_on_turn(config);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  StringBuilder *rack_text = string_builder_create();
  string_builder_add_rack(rack_text, rack_in_play, ld, false);
  json_write_string_field(reply, "rack", string_builder_peek(rack_text),
                          &first);
  string_builder_destroy(rack_text);
  json_write_array_start(reply, "moves", &first);
  MoveValuer *valuer =
      move_valuer_create(config_get_game(config), rack_in_play);
  const int move_count = move_list ? move_list_get_count(move_list) : 0;
  for (int move_idx = 0; move_idx < move_count; move_idx++) {
    if (move_idx > 0) {
      string_builder_add_char(reply, ',');
    }
    bool move_first = true;
    json_write_object_start(reply);
    write_move_fields(reply, move_list_get_move(move_list, move_idx), board,
                      rack_in_play, ld, valuer, &move_first);
    json_write_object_end(reply);
  }
  move_valuer_destroy(valuer);
  json_write_array_end(reply);
  const char *typed = string_or_empty(request, "move");
  if (*typed) {
    write_typed_move(reply, config, typed, board, rack_in_play, ld, &first);
  }
  json_write_object_end(reply);
}

// The opponent's highest-scoring plays on the board at eventIndex, from the
// tiles the player on turn can't see (their rack is the rack given, else the
// one the record holds), as many as count: the command line's threats. With a
// move, a play of the player on turn's (phony or not), the threats are those
// on the board once it is played, which the reply has as "after".
static void request_threats(MagpieEngine *engine, const JsonValue *request,
                            StringBuilder *reply, int64_t id) {
  const char *lexicon = string_or_empty(request, "lexicon");
  const char *rack = string_or_empty(request, "rack");
  const int count = json_get_int_or(request, "count", 15);
  if (!lexicon_name_is_safe(lexicon) || !rack_text_is_safe(rack) || count < 1 ||
      count > MAGPIE_ENGINE_MAX_GENERATE_COUNT) {
    write_error_reply(reply, id, "Invalid lexicon, rack or move count.");
    return;
  }
  char *imported = browser_game_context_action(
      engine->game, string_or_empty(request, "gcg"), lexicon, 0, "", "", "",
      BROWSER_GAME_IMPORT, "", 0, 0, 0);
  if (has_prefix("{\"error\":", imported)) {
    string_builder_add_formatted_string(reply, "{\"id\":%lld,\"result\":%s}",
                                        (long long)id, imported);
    free(imported);
    return;
  }
  free(imported);
  Config *config = browser_game_context_get_config(engine->game);
  ErrorStack *errors = error_stack_create();
  position_at_event(config, json_get_int_or(request, "eventIndex", 0), rack,
                    errors);
  const Game *game = config_get_game(config);
  if (error_stack_is_empty(errors) &&
      !threats_support_variant(game_get_variant(game))) {
    error_stack_push(errors, ERROR_STATUS_THREATS_UNSUPPORTED_GAME,
                     string_duplicate("Threats are found only for the classic "
                                      "game."));
  }
  // The move the threats come after, if any.
  const char *typed = string_or_empty(request, "move");
  ValidatedMoves *vms = NULL;
  if (error_stack_is_empty(errors) && *typed) {
    vms = validated_moves_create(game, game_get_player_on_turn_index(game),
                                 typed, true, true, errors);
    if (error_stack_is_empty(errors) &&
        validated_moves_get_number_of_moves(vms) != 1) {
      error_stack_push(errors, ERROR_STATUS_MOVE_VALIDATION_EXCESS_FIELDS,
                       string_duplicate("Type one move."));
    }
  }
  if (!error_stack_is_empty(errors)) {
    char *message = error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
    validated_moves_destroy(vms);
    error_stack_destroy(errors);
    return;
  }
  error_stack_destroy(errors);
  // The tiles the player on turn can't see are the same after their move, as
  // the tiles it draws are still unseen.
  Rack unseen;
  threats_get_unseen_tiles(game, &unseen);
  // The opponent's rack as the record knows it: the tiles of it that are
  // known, which every threat leaves room for.
  Rack known;
  rack_copy(&known, player_get_rack(game_get_player(
                        game, 1 - game_get_player_on_turn_index(game))));
  const LetterDistribution *ld = config_get_ld(config);
  // The move is played in a copy of the game, with the turn then given back
  // to its player, so that the threats are still their opponent's.
  const Move *after = vms ? validated_moves_get_move(vms, 0) : NULL;
  Game *played = NULL;
  bool goes_out = false;
  if (after && move_get_type(after) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    played = game_duplicate(game);
    play_move_without_drawing_tiles(after, played);
    // A play that goes out ends the game: the opponent has no turn after it.
    goes_out = game_get_game_end_reason(played) != GAME_END_REASON_NONE;
    game_start_next_player_turn(played);
  }
  const Game *threatened = played ? played : game;
  MoveList *threats = move_list_create(count);
  if (!goes_out) {
    generate_threats(threatened, &unseen, &known, threats);
  }
  const Board *board = game_get_board(threatened);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_array_start(reply, "moves", &first);
  const int move_count = move_list_get_count(threats);
  for (int move_idx = 0; move_idx < move_count; move_idx++) {
    if (move_idx > 0) {
      string_builder_add_char(reply, ',');
    }
    bool move_first = true;
    json_write_object_start(reply);
    write_move_fields(reply, move_list_get_move(threats, move_idx), board, NULL,
                      ld, NULL, &move_first);
    json_write_object_end(reply);
  }
  json_write_array_end(reply);
  if (after) {
    json_write_raw_key(reply, "after", &first);
    bool after_first = true;
    json_write_object_start(reply);
    write_move_fields(reply, after, game_get_board(game), rack_on_turn(config),
                      ld, NULL, &after_first);
    json_write_object_end(reply);
  }
  json_write_object_end(reply);
  move_list_destroy(threats);
  game_destroy(played);
  validated_moves_destroy(vms);
}

static bool analysis_is_running(const MagpieEngine *engine) {
  return engine->analysis_kind != ANALYSIS_KIND_NONE;
}

static void reply_with_handle_error(MagpieEngine *engine, StringBuilder *reply,
                                    int64_t id, const char *fallback) {
  char *message = magpie_get_and_clear_error(engine->analysis);
  write_error_reply(reply, id, *message ? message : fallback);
  free(message);
}

// An analysis that ends without running: a pending request that was replaced
// or stopped (error NULL), or one that could not start.
static void queue_unstarted_event(MagpieEngine *engine, int64_t id,
                                  analysis_kind_t kind, const char *error) {
  if (string_builder_length(engine->queued_events) > 0) {
    string_builder_add_char(engine->queued_events, ',');
  }
  bool first = true;
  StringBuilder *sb = engine->queued_events;
  json_write_object_start(sb);
  json_write_string_field(sb, "event", "finished", &first);
  json_write_int_field(sb, "id", id, &first);
  json_write_string_field(sb, "kind", analysis_kind_name(kind), &first);
  json_write_raw_key(sb, "stopped", &first);
  string_builder_add_string(sb, error ? "false" : "true");
  json_write_raw_key(sb, "valid", &first);
  string_builder_add_string(sb, "false");
  if (error) {
    json_write_string_field(sb, "error", error, &first);
  }
  json_write_array_start(sb, kind == ANALYSIS_KIND_ENDGAME ? "lines" : "plays",
                         &first);
  json_write_array_end(sb);
  json_write_object_end(sb);
}

// The moves, "8D WORD,11J MEH", as the endgame and PEG commands take them:
// each move's coordinate and tiles with a period between them.
static char *moves_in_period_form(const char *moves) {
  char *period_form = string_duplicate(moves);
  for (char *cursor = period_form; *cursor; cursor++) {
    if (*cursor == ' ') {
      *cursor = '.';
    }
  }
  return period_form;
}

// "peg leaves1 8D.RETAINS": the default candidate set, with the played move
// added and kept through every stage.
static char *peg_command_protecting(const char *played) {
  char *period_form = moves_in_period_form(played);
  char *command = get_formatted_string("peg leaves1 %s", period_form);
  free(period_form);
  return command;
}

// The moves in the request's array `key`, then `extra` when given, joined
// with commas as addmoves and snoprune take them. Clears *valid when the
// field isn't an array of safe moves.
static char *joined_moves(const JsonValue *request, const char *key,
                          const char *extra, bool *valid) {
  StringBuilder *sb = string_builder_create();
  const JsonValue *array = json_object_get(request, key);
  if (array && !json_is_null(array)) {
    const int count = json_is_array(array) ? json_array_length(array) : -1;
    if (count < 0 || count > MAGPIE_ENGINE_MAX_NUM_PLAYS) {
      *valid = false;
    }
    for (int move_idx = 0; move_idx < count && *valid; move_idx++) {
      const char *move = json_array_get_string(array, move_idx);
      if (!move || !*move || !played_move_is_safe(move)) {
        *valid = false;
        break;
      }
      if (string_builder_length(sb) > 0) {
        string_builder_add_char(sb, ',');
      }
      string_builder_add_string(sb, move);
    }
  }
  if (extra && *extra) {
    if (string_builder_length(sb) > 0) {
      string_builder_add_char(sb, ',');
    }
    string_builder_add_string(sb, extra);
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

// Whether the request's "adjustments" are well formed, or absent: an array of
// {"move": "8D WORD", "bonus": 5, "challengedOff": false}, how the sim treats
// those of its plays besides playing them (set_sim_adjustments).
static bool sim_adjustments_are_safe(const JsonValue *request) {
  const JsonValue *array = json_object_get(request, "adjustments");
  if (!array || json_is_null(array)) {
    return true;
  }
  if (!json_is_array(array) ||
      json_array_length(array) > MAGPIE_ENGINE_MAX_NUM_PLAYS) {
    return false;
  }
  for (int adjustment_idx = 0; adjustment_idx < json_array_length(array);
       adjustment_idx++) {
    const JsonValue *item = json_array_get(array, adjustment_idx);
    if (!item || !json_is_object(item)) {
      return false;
    }
    const char *move = json_get_string_or_null(item, "move");
    const int bonus = json_get_int_or(item, "bonus", 0);
    if (!move || !*move || !played_move_is_safe(move) || bonus < 0 ||
        bonus > MAGPIE_ENGINE_MAX_SIM_BONUS) {
      return false;
    }
  }
  return true;
}

// Sets the request's "adjustments" on config for the sim it is set up for: a
// play's challenge bonus, added to its score in each rollout, and whether it
// is simmed as challenged off, a pass that shows its tiles to the opponent.
// False, setting none, when a move isn't a play here.
static bool set_sim_adjustments(Config *config, const JsonValue *request) {
  const JsonValue *array = json_object_get(request, "adjustments");
  const int count =
      array && json_is_array(array) ? json_array_length(array) : 0;
  config_set_sim_candidate_adjustments(config, NULL, 0);
  if (count == 0) {
    return true;
  }
  const Game *game = config_get_game(config);
  const int on_turn = game_get_player_on_turn_index(game);
  SimCandidateAdjustment *adjustments =
      malloc_or_die(sizeof(SimCandidateAdjustment) * (size_t)count);
  bool valid = true;
  for (int adjustment_idx = 0; adjustment_idx < count && valid;
       adjustment_idx++) {
    const JsonValue *item = json_array_get(array, adjustment_idx);
    ErrorStack *errors = error_stack_create();
    ValidatedMoves *vms = validated_moves_create(
        game, on_turn, json_get_string_or_null(item, "move"), true, true,
        errors);
    valid = error_stack_is_empty(errors) &&
            validated_moves_get_number_of_moves(vms) == 1;
    if (valid) {
      SimCandidateAdjustment *adjustment = &adjustments[adjustment_idx];
      move_copy(&adjustment->move, validated_moves_get_move(vms, 0));
      adjustment->score_bonus =
          int_to_equity(json_get_int_or(item, "bonus", 0));
      adjustment->challenged_off =
          json_get_bool_or(item, "challengedOff", false);
    }
    validated_moves_destroy(vms);
    error_stack_destroy(errors);
  }
  if (valid) {
    config_set_sim_candidate_adjustments(config, adjustments, count);
  }
  free(adjustments);
  return valid;
}

// A sim's command. Over `moves` when given, else the generated candidates,
// with `keep`'s moves added and never pruned (snoprune); a plain generate and
// sim when both are empty. NULL when a move isn't valid here.
static char *sim_command(MagpieEngine *engine, Config *config,
                         const JsonValue *request, const char *moves,
                         const char *keep, int plies, int num_plays,
                         long long iterations, int64_t seconds, int64_t seed) {
  if (!*moves && !*keep) {
    config_set_sim_candidate_adjustments(config, NULL, 0);
    return get_formatted_string(
        "gsimulate -plies %d -numplays %d -iterations %lld -tlim %lld "
        "-seed %lld",
        plies, num_plays, iterations, (long long)seconds, (long long)seed);
  }
  bool ready = true;
  if (*moves) {
    config_reset_move_list_and_invalidate_sim_results(config);
    char *add = get_formatted_string("addmoves %s", moves);
    ready = magpie_run_sync(engine->analysis, add) == MAGPIE_SUCCESS;
    free(add);
  } else {
    char *generate = get_formatted_string("generate -numplays %d", num_plays);
    ready = magpie_run_sync(engine->analysis, generate) == MAGPIE_SUCCESS;
    free(generate);
  }
  if (ready && *keep) {
    char *add = get_formatted_string("addmoves %s", keep);
    ready = magpie_run_sync(engine->analysis, add) == MAGPIE_SUCCESS;
    free(add);
  }
  char *settings = get_formatted_string(
      "set -plies %d -iterations %lld -tlim %lld -seed %lld", plies, iterations,
      (long long)seconds, (long long)seed);
  ready =
      ready && magpie_run_sync(engine->analysis, settings) == MAGPIE_SUCCESS;
  free(settings);
  // Set once the move list holds the plays, which resetting it clears.
  ready = ready && set_sim_adjustments(config, request);
  if (!ready) {
    return NULL;
  }
  return *keep ? get_formatted_string("snoprune ,%s", keep)
               : string_duplicate("simulate");
}

static void drop_pending_analyze(MagpieEngine *engine) {
  if (!engine->pending_analyze) {
    return;
  }
  queue_unstarted_event(engine, engine->pending_id, engine->pending_kind, NULL);
  free(engine->pending_analyze);
  engine->pending_analyze = NULL;
  engine->pending_id = 0;
}

// The -wmp setting for an analysis in `lexicon`. In the browser (bounded
// search memory) auto budgets tables against a fixed 256 MiB, which no word
// map fits, so a word map that is there is named outright: the web worker
// puts one there only when the user turned word maps on and the device can
// hold it (D3).
//
// The desktop GUI's word maps on (configure's "true") uses a word map
// whenever one is there, whatever memory auto would weigh, and plays without
// one that isn't: a lexicon with none (Polish, or one whose word map the
// user deleted) is no error, and none is built here; the GUI builds them.
static const char *analysis_wordmap_setting(const MagpieEngine *engine,
                                            const char *lexicon) {
  const bool on = strings_equal(engine->wmp, "true");
  if (!on &&
      // cppcheck-suppress knownConditionTrueFalse
      (!search_memory_is_bounded() || !strings_equal(engine->wmp, "auto"))) {
    return engine->wmp;
  }
  ErrorStack *errors = error_stack_create();
  char *path = data_filepaths_get_readable_filename(
      engine->data_paths, lexicon, DATA_FILEPATH_TYPE_WORDMAP, errors);
  const bool has_wordmap = path != NULL && error_stack_is_empty(errors);
  free(path);
  error_stack_destroy(errors);
  if (has_wordmap) {
    return "true";
  }
  return on ? "false" : engine->wmp;
}

// Loads the request's game onto the configuration, at the position before
// its event, with `rack` on turn when one is given. Every analysis but
// inference, which reads the opponent's last play, needs a rack.
static void load_analysis_position(Config *config, const JsonValue *request,
                                   const char *rack, bool infer,
                                   ErrorStack *errors) {
  // No analysis reads the equity of a move already played, and valuing each
  // one anew would hold up the start of every analysis.
  game_history_set_ignores_pool_shift(config_get_game_history(config), true);
  config_parse_gcg_string(config, string_or_empty(request, "gcg"),
                          config_get_game_history(config), errors);
  if (error_stack_is_empty(errors)) {
    position_at_event(config, json_get_int_or(request, "eventIndex", 0), rack,
                      errors);
  }
  if (!infer && error_stack_is_empty(errors) &&
      rack_is_empty(rack_on_turn(config))) {
    error_stack_push(errors, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
                     string_duplicate("Enter a rack to analyze."));
  }
}

// The tiles a sim's, pre-endgame solve's or challenge decision's request says
// are on the opponent's rack ("opponentRack"), seen there, in place of the ones
// the record knows from the opponent's phonies: they are dealt the opponent in
// every rollout or scenario, and an empty string deals none. Without it, the
// record's known tiles stay, as the rack command left them.
static void set_opponent_rack(const Config *config, const JsonValue *request,
                              ErrorStack *errors) {
  const char *opponent = json_get_string_or_null(request, "opponentRack");
  if (!opponent) {
    return;
  }
  const Game *game = config_get_game(config);
  const LetterDistribution *ld = game_get_ld(game);
  const int opponent_idx = 1 - game_get_player_on_turn_index(game);
  Rack known;
  rack_set_dist_size_and_reset(&known, ld_get_size(ld));
  const int tile_count =
      *opponent ? rack_set_to_string(ld, &known, opponent) : 0;
  if (tile_count < 0) {
    error_stack_push(
        errors, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
        get_formatted_string("'%s' isn't tiles of this game.", opponent));
    return;
  }
  // draw_rack_from_bag only asserts the rack fits.
  if (tile_count > RACK_SIZE) {
    error_stack_push(errors, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
                     get_formatted_string(
                         "The opponent can't have %d tiles: a rack holds %d.",
                         tile_count, RACK_SIZE));
    return;
  }
  return_rack_to_bag(game, opponent_idx);
  if (!rack_is_drawable(game, opponent_idx, &known) ||
      !draw_rack_from_bag(game, opponent_idx, &known)) {
    error_stack_push(
        errors, ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG,
        get_formatted_string(
            "The opponent can't have %s: those tiles aren't all unseen.",
            opponent));
    return;
  }
  // The bag now holds the real bag and the opponent's unknown tiles. Only
  // when those and the known ones fit on one rack is the real bag empty and
  // every unseen tile the opponent's; otherwise the rest stay unknown, for
  // the sim or solve to deal, not drawn here at random.
  const Rack *opponent_rack =
      player_get_rack(game_get_player(game, opponent_idx));
  if (bag_get_letters(game_get_bag(game)) +
          rack_get_total_letters(opponent_rack) <=
      RACK_SIZE) {
    draw_to_full_rack(game, opponent_idx);
  }
}

// Whether the request's "scores", when it has them, are two whole numbers
// within MAGPIE_ENGINE_MAX_EDITED_SCORE either way.
static bool edited_scores_are_safe(const JsonValue *request) {
  const JsonValue *scores = json_object_get(request, "scores");
  if (!scores || json_is_null(scores)) {
    return true;
  }
  if (!json_is_array(scores) || json_array_length(scores) != 2) {
    return false;
  }
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    double score = 0;
    if (!json_number(json_array_get(scores, player_idx), &score) ||
        score != floor(score) || fabs(score) > MAGPIE_ENGINE_MAX_EDITED_SCORE) {
      return false;
    }
  }
  return true;
}

// Sets each player's score to the request's "scores" (the first player's
// first, as the record lists them), in place of the position's: what an
// analysis says for other scores. Without "scores" the position's stay.
static void set_edited_scores(const Config *config, const JsonValue *request) {
  const JsonValue *scores = json_object_get(request, "scores");
  if (!scores || json_is_null(scores)) {
    return;
  }
  const Game *game = config_get_game(config);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const int64_t score = json_array_get_int_or(scores, player_idx, 0);
    player_set_score(game_get_player(game, player_idx),
                     int_to_equity((int)score));
  }
}

// Whether the loaded position is a late-game one that runs without the word
// map it was set up with (`wordmap`, the -wmp setting).
static bool releases_late_game_wordmap(const MagpieEngine *engine,
                                       const Config *config,
                                       const char *wordmap) {
  return !engine->late_game_wordmap && !strings_equal(wordmap, "false") &&
         bag_get_letters(game_get_bag(config_get_game(config))) <=
             MAGPIE_ENGINE_LATE_GAME_BAG_TILES;
}

// The MAGPIE settings an analysis request may carry in "options"
// (EngineOptions in api/magpie-types), and the kinds of analysis that take
// each: the ones the GUI shows (gui/SETTINGS.md). The settings this file sets
// itself are not among them.
typedef struct AnalysisOption {
  const char *name;
  bool sim;
  bool endgame;
  bool peg;
  bool infer;
} AnalysisOption;

static const AnalysisOption analysis_options[] = {
    {"sr", true, false, false, false},
    {"scondition", true, false, false, false},
    {"minplayiterations", true, false, false, false},
    {"sbagcycle", true, false, false, false},
    {"sfinish", true, false, false, false},
    {"lamc", true, false, false, false},
    {"rlamc", true, false, false, false},
    {"rlamcdepth", true, false, false, false},
    {"rlamcplies", true, false, false, false},
    {"rlamcpeg", true, false, false, false},
    {"rlamccache", true, false, false, false},
    {"rlamcsamples", true, false, false, false},
    {"rlamchorizon", true, false, false, false},
    {"rlamcfinish", true, false, false, false},
    {"rlamcpool", true, false, false, false},
    {"rlamcrounds", true, false, false, false},
    {"rlamcsearch", true, false, false, false},
    {"rlamck", true, false, false, false},
    {"rlamcmargin", true, false, false, false},
    {"cutoff", true, false, false, false},
    // The blend of win % and spread the sim ranks its plays by.
    {"uwin", true, false, false, false},
    {"uspread", true, false, false, false},
    {"uspreadscale", true, false, false, false},
    // false: a game's first move is simulated though the opening book has
    // it (the GUI's Simulate instead).
    {"sbook", true, false, false, false},
    {"imargin", true, false, false, true},
    {"icarry", true, false, false, true},
    {"isteer", true, false, false, true},
    {"isteerracks", true, false, false, true},
    {"isteerrollouts", true, false, false, true},
    {"isteerbag", true, false, false, true},
    // ZeroBerry's belief networks infer in place of MAGPIE's inference
    // (belief_sim.h), for a sim's inference, the chooser's and Infer.
    {"ibelief", true, false, false, true},
    // The play chooser's own settings, for choose; a sim ignores them.
    {"pcrlamc", true, false, false, false},
    {"pcinfer", true, false, false, false},
    {"pcbelief", true, false, false, false},
    {"pcbook", true, false, false, false},
    {"ttfraction", false, true, true, false},
    {"pegplies", false, false, true, false},
    {"pegpess", false, false, true, false},
    {"pegnested", false, false, true, false},
};

static bool analysis_option_is_allowed(const char *name, analysis_kind_t kind) {
  for (size_t option_idx = 0;
       option_idx < sizeof(analysis_options) / sizeof(analysis_options[0]);
       option_idx++) {
    const AnalysisOption *option = &analysis_options[option_idx];
    if (strings_equal(name, option->name)) {
      switch (kind) {
      case ANALYSIS_KIND_SIM:
      case ANALYSIS_KIND_CHOOSE:
      case ANALYSIS_KIND_CHALLENGE:
        // The chooser's sims take a sim's settings.
        return option->sim;
      case ANALYSIS_KIND_ENDGAME:
        return option->endgame;
      case ANALYSIS_KIND_PEG:
        return option->peg;
      case ANALYSIS_KIND_INFER:
        return option->infer;
      default:
        return false;
      }
    }
  }
  return false;
}

// Whether `value` is a plain word or number, or a comma-separated list of
// them (RLAMC's settings take a value per level): letters, digits, '.', '-'
// and ','.
static bool option_value_is_plain(const char *value) {
  const size_t length = strlen(value);
  if (length == 0 || length > MAGPIE_ENGINE_MAX_OPTION_VALUE_LENGTH) {
    return false;
  }
  for (size_t char_idx = 0; char_idx < length; char_idx++) {
    const char character = value[char_idx];
    const bool plain = (character >= 'a' && character <= 'z') ||
                       (character >= 'A' && character <= 'Z') ||
                       (character >= '0' && character <= '9') ||
                       character == '.' || character == '-' || character == ',';
    if (!plain) {
      return false;
    }
  }
  return true;
}

// Whether the play chooser may open from the book: as its own option for it
// says, or, without one or on "auto", as the engine's setting for books.
static bool chooser_wants_book(const MagpieEngine *engine,
                               const JsonValue *request) {
  const JsonValue *options = json_object_get(request, "options");
  const char *value = options && json_is_object(options)
                          ? json_get_string_or_null(options, "pcbook")
                          : NULL;
  if (value && strings_equal(value, "true")) {
    return true;
  }
  return engine->book && !(value && strings_equal(value, "false"));
}

// The request's "options" as `set` arguments (" -name value" each), or NULL
// when one isn't allowed for `kind` or its value isn't plain. An absent or
// null "options" gives an empty string.
static char *analysis_option_arguments(const JsonValue *request,
                                       analysis_kind_t kind) {
  const JsonValue *options = json_object_get(request, "options");
  StringBuilder *sb = string_builder_create();
  if (!options || json_is_null(options)) {
    return string_builder_dump_and_destroy(sb, NULL);
  }
  if (!json_is_object(options)) {
    string_builder_destroy(sb);
    return NULL;
  }
  const int count = json_object_size(options);
  for (int option_idx = 0; option_idx < count; option_idx++) {
    const char *name = json_object_key_at(options, option_idx);
    const char *value = name ? json_get_string_or_null(options, name) : NULL;
    if (!name || !value || !analysis_option_is_allowed(name, kind) ||
        !option_value_is_plain(value)) {
      string_builder_destroy(sb);
      return NULL;
    }
    string_builder_add_formatted_string(sb, " -%s %s", name, value);
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

// Adds to `sb` what an inference at event `num_events` reads of a game: its
// lines but for its notes and the events from that one on, so that a note
// typed, or a move made at the turn, leaves the inference as it was.
static void add_gcg_before_event(StringBuilder *sb, const char *gcg,
                                 const int num_events) {
  StringSplitter *lines = split_string_by_newline(gcg, true);
  const int num_lines = string_splitter_get_number_of_items(lines);
  int event_idx = 0;
  for (int line_idx = 0; line_idx < num_lines; line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    if (has_prefix("#note", line)) {
      continue;
    }
    if (line[0] == '>' && event_idx++ >= num_events) {
      continue;
    }
    string_builder_add_formatted_string(sb, "%s\n", line);
  }
  string_splitter_destroy(lines);
}

// What a sim's inference, or an explicit one, is inferred from, as text: the
// lexicon, the game up to the turn, the racks, the scores, and the request's
// settings of the inference itself (in analysis_options' order). The sim's own
// settings (plies, plays, limits, RLAMC and the rest) are left out, since they
// don't change its inference.
static char *sim_inference_key(const JsonValue *request, const char *lexicon,
                               const char *rack) {
  StringBuilder *sb = string_builder_create();
  const int event_index = json_get_int_or(request, "eventIndex", 0);
  string_builder_add_formatted_string(sb, "%s\n%d\n%s\n", lexicon, event_index,
                                      rack);
  add_gcg_before_event(sb, string_or_empty(request, "gcg"), event_index);
  const JsonValue *opponent_rack = json_object_get(request, "opponentRack");
  if (opponent_rack && !json_is_null(opponent_rack)) {
    string_builder_add_formatted_string(
        sb, "opponent %s\n", string_or_empty(request, "opponentRack"));
  }
  const JsonValue *scores = json_object_get(request, "scores");
  if (scores && !json_is_null(scores)) {
    string_builder_add_formatted_string(
        sb, "scores %lld %lld\n",
        (long long)json_array_get_int_or(scores, 0, 0),
        (long long)json_array_get_int_or(scores, 1, 0));
  }
  const JsonValue *options = json_object_get(request, "options");
  if (options && json_is_object(options)) {
    for (size_t option_idx = 0;
         option_idx < sizeof(analysis_options) / sizeof(analysis_options[0]);
         option_idx++) {
      const AnalysisOption *option = &analysis_options[option_idx];
      const char *value = json_get_string_or_null(options, option->name);
      if (option->infer && value) {
        string_builder_add_formatted_string(sb, "-%s %s\n", option->name,
                                            value);
      }
    }
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

// Before an analysis starts: whether a sim draws from an inference made
// already, which it does when one the engine holds was inferred from the same
// thing. Any other analysis, or a sim that infers from something else, may
// replace the analysis handle's inference, so that one is set aside first, in
// place of the one used longest ago.
static void reuse_sim_inference_if_same(MagpieEngine *engine, Config *config,
                                        const JsonValue *request,
                                        analysis_kind_t kind,
                                        const char *lexicon, const char *rack) {
  const bool sim_infers =
      kind == ANALYSIS_KIND_SIM &&
      json_get_bool_or(request, "inference", engine->inference);
  char *key = sim_infers || kind == ANALYSIS_KIND_INFER
                  ? sim_inference_key(request, lexicon, rack)
                  : NULL;
  bool reuse = sim_infers && engine->sim_inference_key &&
               strings_equal(key, engine->sim_inference_key);
  if (!reuse) {
    int oldest_idx = 0;
    int same_idx = -1;
    for (int kept_idx = 0; kept_idx < MAGPIE_ENGINE_KEPT_INFERENCES;
         kept_idx++) {
      const EngineKeptInference *kept = &engine->kept_inferences[kept_idx];
      if (sim_infers && kept->key && strings_equal(key, kept->key)) {
        same_idx = kept_idx;
      }
      if (kept->last_used < engine->kept_inferences[oldest_idx].last_used) {
        oldest_idx = kept_idx;
      }
    }
    reuse = same_idx >= 0;
    if (reuse || engine->sim_inference_key) {
      EngineKeptInference *kept =
          &engine->kept_inferences[reuse ? same_idx : oldest_idx];
      config_swap_inference(config, &kept->inference);
      free(kept->key);
      kept->key = engine->sim_inference_key;
      kept->last_used = kept->key ? ++engine->kept_inference_uses : 0;
      engine->sim_inference_key = NULL;
    }
  }
  config_set_sim_reuse_inference(config, reuse);
  free(engine->running_sim_inference_key);
  engine->running_sim_inference_key = key;
}

// Whether the inference an analysis of `kind` just left in the analysis
// handle's results is one a sim of the position would make: finished, not
// interrupted (a sim at a game's first move, or one the opening book answered,
// inferred nothing). An explicit infer right after a phony comes off guesses a
// rack from the tiles seen, which a sim doesn't.
static bool finished_inference_serves_sims(const Config *config,
                                           analysis_kind_t kind) {
  const InferenceResults *results = config_get_inference_results(config);
  if (inference_results_get_interrupted(results)) {
    return false;
  }
  if (kind == ANALYSIS_KIND_SIM) {
    return !config_get_opening_book_record(config) &&
           config_get_sim_used_valid_inference(config);
  }
  const BeliefSimReport *report = NULL;
  const char *unavailable = NULL;
  config_get_belief_report(config, &report, &unavailable);
  return inference_results_get_valid_for_current_game_state(results) &&
         (!report || report->status != BELIEF_SIM_STATUS_PHONY_KNOWN);
}

// Once an analysis of `kind` finished: its inference is kept for the next sim
// of the position.
static void keep_finished_sim_inference(MagpieEngine *engine,
                                        const Config *config,
                                        analysis_kind_t kind,
                                        cmd_exit_code result) {
  char *key = engine->running_sim_inference_key;
  engine->running_sim_inference_key = NULL;
  free(engine->sim_inference_key);
  engine->sim_inference_key = NULL;
  if (key && result == MAGPIE_SUCCESS &&
      finished_inference_serves_sims(config, kind)) {
    engine->sim_inference_key = key;
  } else {
    free(key);
  }
}

// Runs `settings`, a "set" command, on the analysis handle with the
// engine's pool shift. With "exact" for leaves that have no rack value table
// that fits them, it fails as it would without one, and runs again with the
// linear shift in their place (browser_game_pool_shift_fallback): an
// analysis never fails for want of one.
static cmd_exit_code run_with_pool_shift(MagpieEngine *engine,
                                         const char *settings) {
  char *command =
      get_formatted_string("%s -poolshift %s", settings, engine->pool_shift);
  cmd_exit_code result = magpie_run_sync(engine->analysis, command);
  free(command);
  if (result != MAGPIE_SUCCESS && strings_equal(engine->pool_shift, "exact")) {
    // Whatever else failed fails again, and says so.
    free(magpie_get_and_clear_error(engine->analysis));
    char *fallback = browser_game_pool_shift_fallback();
    command = get_formatted_string("%s -poolshift %s", settings, fallback);
    result = magpie_run_sync(engine->analysis, command);
    free(command);
    free(fallback);
  }
  return result;
}

static void request_analyze(MagpieEngine *engine, const JsonValue *request,
                            const char *request_json, StringBuilder *reply,
                            int64_t id) {
  if (analysis_is_running(engine)) {
    // Stop the running analysis; poll starts this one once it has finished.
    drop_pending_analyze(engine);
    engine->pending_analyze = string_duplicate(request_json);
    engine->pending_id = id;
    engine->pending_kind =
        analysis_kind_from_name(string_or_empty(request, "kind"));
    engine->stop_requested = true;
    magpie_stop_current_command(engine->analysis);
    bool first = true;
    json_write_object_start(reply);
    json_write_int_field(reply, "id", id, &first);
    json_write_raw_key(reply, "queued", &first);
    string_builder_add_string(reply, "true");
    json_write_object_end(reply);
    return;
  }
  Config *config = cmd_api_get_config(engine->analysis);
  if (!config) {
    reply_with_handle_error(engine, reply, id, "The engine failed to start.");
    return;
  }
  if (engine->layouts_changed) {
    forget_board_layout(config);
    engine->layouts_changed = false;
  }
  const analysis_kind_t kind =
      analysis_kind_from_name(string_or_empty(request, "kind"));
  const bool endgame = kind == ANALYSIS_KIND_ENDGAME;
  const bool peg = kind == ANALYSIS_KIND_PEG;
  const bool is_infer = kind == ANALYSIS_KIND_INFER;
  const bool challenge = kind == ANALYSIS_KIND_CHALLENGE;
  const char *lexicon = string_or_empty(request, "lexicon");
  const char *rack = string_or_empty(request, "rack");
  const int max_plies = endgame ? MAX_VARIANT_LENGTH : MAGPIE_ENGINE_MAX_PLIES;
  const int plies =
      json_get_int_or(request, "plies", endgame ? MAX_VARIANT_LENGTH : 2);
  const int num_plays = json_get_int_or(request, "numPlays", 15);
  const int lines =
      json_get_int_or(request, "lines", MAGPIE_ENGINE_DEFAULT_ENDGAME_LINES);
  const int64_t iterations = json_get_int64_or(request, "iterations", 0);
  const int64_t seconds = json_get_int64_or(request, "seconds", 0);
  const int64_t seed = json_get_int64_or(request, "seed", 0);
  // The move played here, in review: it stays a candidate to the end.
  const char *played = string_or_empty(request, "played");
  // A sim's own candidates, and the moves it keeps to the end, checked
  // here and joined once the sim is set up.
  bool moves_valid = played_move_is_safe(played);
  // The play a challenge decision is about, as a play's "ucgi" field gives
  // it, and the clock of the chooser, of a play or of whether to challenge:
  // the seconds it has used of its total.
  const char *announced = string_or_empty(request, "move");
  const double clock_used = json_get_double_or(request, "clockUsed", -1.0);
  const double clock_total = json_get_double_or(request, "clockTotal", -1.0);
  const int64_t clock_increment =
      json_get_int64_or(request, "clockIncrement", 0);
  const int64_t peg_seconds = json_get_int64_or(request, "pegSeconds", seconds);
  const int64_t endgame_seconds =
      json_get_int64_or(request, "endgameSeconds", seconds);
  moves_valid = moves_valid && played_move_is_safe(announced) &&
                (!challenge || *announced);
  free(joined_moves(request, "moves", NULL, &moves_valid));
  free(joined_moves(request, "keep", NULL, &moves_valid));
  moves_valid = moves_valid && sim_adjustments_are_safe(request) &&
                edited_scores_are_safe(request);
  char *option_arguments = analysis_option_arguments(request, kind);
  if (!option_arguments) {
    write_error_reply(reply, id, "An analysis setting isn't allowed.");
    return;
  }
  if (kind == ANALYSIS_KIND_NONE || !lexicon_name_is_safe(lexicon) ||
      !rack_text_is_safe(rack) ||
      !rack_text_is_safe(string_or_empty(request, "opponentRack")) ||
      !moves_valid || plies < 1 || plies > max_plies || num_plays < 1 ||
      num_plays > MAGPIE_ENGINE_MAX_NUM_PLAYS || lines < 1 ||
      lines > MAX_ENDGAME_DISPLAY_PVS || iterations < 0 || seconds < 0 ||
      seed < 0 || clock_increment < 0 || peg_seconds < 0 ||
      endgame_seconds < 0) {
    free(option_arguments);
    write_error_reply(reply, id, "Invalid analysis request.");
    return;
  }
  free(magpie_get_and_clear_error(engine->analysis));
  const char *wordmap = analysis_wordmap_setting(engine, lexicon);
  // The census steers a sim only when the sim's rollouts pay for its
  // tables (auto): built for every candidate, they can take longer than a
  // short sim itself, before it samples at all.
  char *settings = get_formatted_string(
      "set -lex %s -wmp %s -pegadjust auto -inftemps auto -threads %d "
      "-sinfer %s -scensus %s -tliminfer %s -useheatmap %s",
      lexicon, wordmap, engine->threads,
      json_get_bool_or(request, "inference", engine->inference) ? "true"
                                                                : "false",
      engine->census ? "auto" : "false",
      json_get_bool_or(request, "timeLimitIncludesInference", false) ? "true"
                                                                     : "false",
      kind == ANALYSIS_KIND_SIM && json_get_bool_or(request, "heatMap", false)
          ? "true"
          : "false");
  if (peg) {
    // Outcomes kept (the default) give each move's draw outcomes and the
    // checkpoint a resumed solve carries on from. "spread" solves every
    // endgame for its exact spread, which breaks the plays' ties in win%.
    char *with_peg = get_formatted_string(
        "%s -pegjson true -pegoutcomes %s -pegspread %s -pegtlim %lld",
        settings,
        json_get_bool_or(request, "outcomes", true) ? "true" : "false",
        json_get_bool_or(request, "spread", false) ? "true" : "false",
        (long long)seconds);
    free(settings);
    settings = with_peg;
  }
  if (endgame) {
    char *with_endgame =
        get_formatted_string("%s -eplies %d -etopk %d -etlim %lld", settings,
                             plies, lines, (long long)seconds);
    free(settings);
    settings = with_endgame;
  }
  if (kind == ANALYSIS_KIND_CHOOSE || kind == ANALYSIS_KIND_CHALLENGE) {
    char *with_census = get_formatted_string("%s -pccensus %s", settings,
                                             engine->census ? "auto" : "false");
    free(settings);
    settings = with_census;
  }
  // The settings with no book, should the chooser's not load.
  char *settings_without_book = NULL;
  if (kind == ANALYSIS_KIND_SIM ||
      (kind == ANALYSIS_KIND_CHOOSE &&
       json_get_int_or(request, "eventIndex", -1) == 0)) {
    // The book, cached by name, when there is one for this lexicon. The play
    // chooser only opens a game from it.
    ErrorStack *book_errors = error_stack_create();
    const bool wants_book = kind == ANALYSIS_KIND_CHOOSE
                                ? chooser_wants_book(engine, request)
                                : engine->book;
    char *book_path = wants_book
                          ? data_filepaths_get_readable_filename(
                                engine->data_paths, lexicon,
                                DATA_FILEPATH_TYPE_OPENING_BOOK, book_errors)
                          : NULL;
    // A book's results are for the game's scores, so a sim with edited ones
    // runs without it.
    const JsonValue *scores = json_object_get(request, "scores");
    const bool has_book = book_path && error_stack_is_empty(book_errors) &&
                          (!scores || json_is_null(scores));
    free(book_path);
    error_stack_destroy(book_errors);
    char *with_book = get_formatted_string("%s -obook %s", settings,
                                           has_book ? lexicon : "false");
    if (has_book && kind == ANALYSIS_KIND_CHOOSE) {
      settings_without_book = get_formatted_string("%s -obook false", settings);
    }
    free(settings);
    settings = with_book;
  }
  cmd_exit_code set_result = run_with_pool_shift(engine, settings);
  free(settings);
  if (set_result != MAGPIE_SUCCESS && settings_without_book) {
    // A play is due, so a book that won't load is done without.
    free(magpie_get_and_clear_error(engine->analysis));
    set_result = run_with_pool_shift(engine, settings_without_book);
  }
  free(settings_without_book);
  if (set_result != MAGPIE_SUCCESS) {
    free(option_arguments);
    reply_with_handle_error(engine, reply, id, "Could not load the lexicon.");
    return;
  }
  // The request's own settings, set apart so a bad value says so.
  if (*option_arguments) {
    char *set_options = get_formatted_string("set%s", option_arguments);
    const cmd_exit_code options_result =
        magpie_run_sync(engine->analysis, set_options);
    free(set_options);
    if (options_result != MAGPIE_SUCCESS) {
      free(option_arguments);
      reply_with_handle_error(engine, reply, id,
                              "An analysis setting isn't valid.");
      return;
    }
  }
  free(option_arguments);
  ErrorStack *errors = error_stack_create();
  load_analysis_position(config, request, rack, is_infer, errors);
  if (error_stack_is_empty(errors) &&
      releases_late_game_wordmap(engine, config, wordmap)) {
    // Setting the word map aside reloads the players' data, so the position
    // is loaded again after it.
    if (magpie_run_sync(engine->analysis, "set -wmp false") != MAGPIE_SUCCESS) {
      error_stack_destroy(errors);
      reply_with_handle_error(engine, reply, id,
                              "Could not set the word map aside.");
      return;
    }
    load_analysis_position(config, request, rack, is_infer, errors);
  }
  if (error_stack_is_empty(errors) &&
      (kind == ANALYSIS_KIND_SIM || kind == ANALYSIS_KIND_PEG ||
       kind == ANALYSIS_KIND_CHALLENGE)) {
    set_opponent_rack(config, request, errors);
  }
  if (error_stack_is_empty(errors) && !is_infer) {
    set_edited_scores(config, request);
  }
  if (!error_stack_is_empty(errors)) {
    char *message = error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
    error_stack_destroy(errors);
    return;
  }
  error_stack_destroy(errors);
  char *command = NULL;
  const long long sim_iterations =
      (long long)(iterations > 0 ? iterations : unlimited_sim_iterations);
  switch (kind) {
  case ANALYSIS_KIND_ENDGAME:
  case ANALYSIS_KIND_PEG: {
    // Over `moves` when given: the solve ranks only those.
    char *moves = joined_moves(request, "moves", NULL, &moves_valid);
    if (kind == ANALYSIS_KIND_PEG &&
        json_get_bool_or(request, "resume", false)) {
      // A resumed solve carries on from the last one's checkpoint, with its
      // candidates; it needs that solve's position.
      command = string_duplicate("peg resume");
    } else if (*moves) {
      char *period_form = moves_in_period_form(moves);
      command = get_formatted_string(
          "%s only %s", kind == ANALYSIS_KIND_PEG ? "peg" : "endgame",
          period_form);
      free(period_form);
    } else if (kind == ANALYSIS_KIND_PEG) {
      command =
          *played ? peg_command_protecting(played) : string_duplicate("peg");
    } else {
      command = *played ? get_formatted_string("endgame %s", played)
                        : string_duplicate("endgame");
    }
    free(moves);
    break;
  }
  case ANALYSIS_KIND_INFER:
    command = string_duplicate("infer");
    break;
  case ANALYSIS_KIND_CHOOSE:
    command =
        clock_used >= 0 && clock_total >= 0
            ? get_formatted_string("choose 0 %.3f %.3f %lld", clock_used,
                                   clock_total, (long long)clock_increment)
            : get_formatted_string("choose %lld,%lld,%lld", (long long)seconds,
                                   (long long)peg_seconds,
                                   (long long)endgame_seconds);
    break;
  case ANALYSIS_KIND_CHALLENGE: {
    char *period_form = moves_in_period_form(announced);
    command = clock_used >= 0 && clock_total >= 0
                  ? get_formatted_string("decidechallenge %s 0 %.3f %.3f %lld",
                                         period_form, clock_used, clock_total,
                                         (long long)clock_increment)
                  : get_formatted_string("decidechallenge %s %lld", period_form,
                                         (long long)seconds);
    free(period_form);
    break;
  }
  default: {
    char *moves = joined_moves(request, "moves", NULL, &moves_valid);
    char *keep = joined_moves(request, "keep", played, &moves_valid);
    command = sim_command(engine, config, request, moves, keep, plies,
                          num_plays, sim_iterations, seconds, seed);
    free(moves);
    free(keep);
    if (!command) {
      reply_with_handle_error(engine, reply, id,
                              "A move to simulate isn't valid here.");
      return;
    }
    break;
  }
  }
  reuse_sim_inference_if_same(engine, config, request, kind, lexicon, rack);
  const cmd_exit_code started = magpie_run_async(engine->analysis, command);
  free(command);
  if (started != MAGPIE_SUCCESS) {
    keep_finished_sim_inference(engine, config, kind, started);
    reply_with_handle_error(engine, reply, id, "The analysis could not start.");
    return;
  }
  engine->analysis_kind = kind;
  engine->analysis_id = id;
  free(engine->inference_summary);
  engine->inference_summary = NULL;
  engine->stop_requested = false;
  engine->pause_requested = false;
  engine->pause_reported = false;
  engine->resume_unreported = false;
  engine->last_snapshot_ns = ctimer_monotonic_ns();
  engine->started_ns = engine->last_snapshot_ns;
  engine->paused_ns = 0;
  engine->pause_started_ns = 0;
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "started", &first);
  string_builder_add_string(reply, "true");
  json_write_object_end(reply);
}

static void request_stop(MagpieEngine *engine, StringBuilder *reply,
                         int64_t id) {
  drop_pending_analyze(engine);
  const bool running = analysis_is_running(engine);
  if (running) {
    engine->stop_requested = true;
    magpie_stop_current_command(engine->analysis);
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "stopping", &first);
  string_builder_add_string(reply, running ? "true" : "false");
  json_write_object_end(reply);
}

// One move's draw outcomes from the last pre-endgame solve (kept unless it
// ran with outcomes off): {depth, rows: [drawn, remaining, weight, margin,
// pv]}, or null.
// Writes one heat map's counts of a type, row by row.
static void write_heat_map_counts(StringBuilder *sb, const char *name,
                                  const HeatMap *heat_map, heat_map_t type,
                                  bool *first) {
  json_write_array_start(sb, name, first);
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (row > 0 || col > 0) {
        string_builder_add_char(sb, ',');
      }
      string_builder_add_formatted_string(
          sb, "%" PRIu64, heat_map_get_count(heat_map, row, col, type));
    }
  }
  json_write_array_end(sb);
}

// A sim play's heat maps: for each ply of its rollouts, how often a move
// put a tile on each square ("all") and how often a bingo did ("bingo"),
// BOARD_DIM * BOARD_DIM counts row by row. Null when the sim kept none
// (useheatmap off), or for a move the sim has no play for. It reads the sim
// as the poll does, while it runs.
static void request_heat_map(const MagpieEngine *engine,
                             const JsonValue *request, StringBuilder *reply,
                             int64_t id) {
  const char *ucgi = string_or_empty(request, "move");
  const Config *config = cmd_api_get_config(engine->analysis);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "heatMap", &first);
  SimResults *sim_results = config ? config_get_sim_results(config) : NULL;
  if (!sim_results || config_get_opening_book_record(config) ||
      !sim_results_lock_and_sort_display_simmed_plays(sim_results)) {
    string_builder_add_string(reply, "null");
    json_write_object_end(reply);
    return;
  }
  const Board *board = game_get_board(config_get_game(config));
  const LetterDistribution *ld = config_get_ld(config);
  const int count = sim_results_get_number_of_plays(sim_results);
  const int num_plies = sim_results_get_num_plies(sim_results);
  StringBuilder *text = string_builder_create();
  SimmedPlay *found = NULL;
  for (int play_idx = 0; play_idx < count && !found; play_idx++) {
    const SimmedPlay *display =
        sim_results_get_display_simmed_play(sim_results, play_idx);
    string_builder_clear(text);
    string_builder_add_ucgi_move(text, simmed_play_get_move(display), board,
                                 ld);
    if (strings_equal(string_builder_peek(text), ucgi)) {
      // The display copies keep no heat maps; the sim's own play does.
      found = sim_results_get_simmed_play(
          sim_results, simmed_play_get_play_index_by_sort_type(display));
    }
  }
  string_builder_destroy(text);
  HeatMap *heat_map = heat_map_create();
  bool written = false;
  for (int ply_idx = 0; found && ply_idx < num_plies; ply_idx++) {
    uint64_t moves = 0;
    if (!simmed_play_copy_heat_map(found, ply_idx, heat_map, &moves)) {
      break;
    }
    if (!written) {
      bool map_first = true;
      json_write_object_start(reply);
      json_write_int_field(reply, "dim", BOARD_DIM, &map_first);
      json_write_int_field(reply, "rollouts",
                           (int64_t)simmed_play_get_num_rollouts(found),
                           &map_first);
      json_write_raw_key(reply, "plies", &map_first);
      string_builder_add_char(reply, '[');
      written = true;
    } else {
      string_builder_add_char(reply, ',');
    }
    bool ply_first = true;
    json_write_object_start(reply);
    json_write_int_field(reply, "moves", (int64_t)moves, &ply_first);
    write_heat_map_counts(reply, "all", heat_map, HEAT_MAP_TYPE_ALL,
                          &ply_first);
    write_heat_map_counts(reply, "bingo", heat_map, HEAT_MAP_TYPE_BINGO,
                          &ply_first);
    json_write_object_end(reply);
  }
  sim_results_unlock_display_infos(sim_results);
  heat_map_destroy(heat_map);
  if (written) {
    string_builder_add_string(reply, "]}");
  } else {
    string_builder_add_string(reply, "null");
  }
  json_write_object_end(reply);
}

static void request_peg_outcomes(MagpieEngine *engine, const JsonValue *request,
                                 StringBuilder *reply, int64_t id) {
  char *outcomes = magpie_get_peg_outcomes(engine->analysis,
                                           string_or_empty(request, "move"));
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "outcomes", &first);
  string_builder_add_string(reply, outcomes ? outcomes : "null");
  json_write_object_end(reply);
  free(outcomes);
}

// Share links (XS): a position's CGP or a game's GCG to a link token, and
// back. The codecs read only their frozen files under xs/english-v1, so they
// don't touch either context; they do generate moves, so they wait for an
// analysis to end.
static void request_xs(const MagpieEngine *engine, const JsonValue *request,
                       StringBuilder *reply, int64_t id) {
  if (analysis_is_running(engine)) {
    write_error_reply(reply, id, "Stop the analysis before sharing a link.");
    return;
  }
  const char *operation = string_or_empty(request, "operation");
  const char *text = string_or_empty(request, "text");
  const int profile = json_get_int_or(request, "profile", 1);
  if (profile < 0 || profile > 2) {
    write_error_reply(reply, id, "Unknown share link profile.");
    return;
  }
  ErrorStack *errors = error_stack_create();
  char *value = NULL;
  if (strings_equal(operation, "encodePosition")) {
    value = xs_position_encode(text, engine->data_paths, (unsigned)profile,
                               XS_POSITION_SEARCH_MS, errors);
  } else if (strings_equal(operation, "decodePosition")) {
    value = xs_position_decode(text, engine->data_paths, errors);
  } else if (strings_equal(operation, "encodeGame")) {
    value = xs_game_encode(text, engine->data_paths, (unsigned)profile, NULL,
                           errors);
  } else if (strings_equal(operation, "decodeGame")) {
    value = xs_game_decode(text, engine->data_paths, errors);
  } else {
    write_error_reply(reply, id, "Unknown share link operation.");
    error_stack_destroy(errors);
    return;
  }
  if (value && error_stack_is_empty(errors)) {
    bool first = true;
    json_write_object_start(reply);
    json_write_int_field(reply, "id", id, &first);
    json_write_string_field(reply, "value", value, &first);
    json_write_object_end(reply);
  } else {
    char *message = error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
  }
  free(value);
  error_stack_destroy(errors);
}

static bool data_download_progress(void *context, int files_done,
                                   int64_t bytes_done) {
  DataDownload *download = context;
  cpthread_mutex_lock(&download->mutex);
  download->files_done = files_done;
  download->bytes_done = bytes_done;
  const bool go_on = !download->cancel;
  cpthread_mutex_unlock(&download->mutex);
  return go_on;
}

static void *data_download_main(void *context) {
  DataDownload *download = context;
  ErrorStack *errors = error_stack_create();
  if (download->book_url) {
    char *destination = get_formatted_string(
        "%s/books/%s.obk", download->data_dir, download->book_lexicon);
    data_fetch_gzipped_file(download->book_url, download->book_gz_sha256,
                            destination, download->book_sha256,
                            data_download_progress, download, errors);
    free(destination);
  } else {
    data_fetch_files(download->base_url, download->data_dir, download->files,
                     download->count, data_download_progress, download, errors);
  }
  char *error = error_stack_is_empty(errors)
                    ? NULL
                    : error_stack_get_string_and_reset(errors);
  error_stack_destroy(errors);
  cpthread_mutex_lock(&download->mutex);
  download->error = error;
  download->finished = true;
  cpthread_mutex_unlock(&download->mutex);
  return NULL;
}

static bool data_download_is_running(DataDownload *download) {
  if (!download) {
    return false;
  }
  cpthread_mutex_lock(&download->mutex);
  const bool running = !download->finished;
  cpthread_mutex_unlock(&download->mutex);
  return running;
}

enum {
  // How long a release check may make no progress before it fails.
  RELEASE_CHECK_TIMEOUT_SECONDS = 20,
};

static void *release_check_run(void *argument) {
  ReleaseCheck *check = argument;
  ErrorStack *errors = error_stack_create();
  char *body = NULL;
  char *error = NULL;
  if (!chttp_is_available()) {
    error = string_duplicate("This build can't reach the internet.");
  } else {
    char *accept = get_formatted_string("Accept: %s", check->accept);
    const char *const headers[] = {accept, "User-Agent: MAGPIE"};
    const ChttpRequest request = {
        .method = CHTTP_GET,
        .url = check->url,
        .headers = headers,
        .num_headers = 2,
        .timeout_seconds = RELEASE_CHECK_TIMEOUT_SECONDS,
    };
    ChttpResponse response = {0};
    chttp_request(&request, &response, errors);
    if (!error_stack_is_empty(errors)) {
      error = error_stack_get_string_and_reset(errors);
    } else if (response.status_code != 200) {
      error = get_formatted_string("%s answered HTTP %ld.", check->what,
                                   response.status_code);
    } else {
      const JsonValue *parsed = json_parse(response.body, errors);
      if (parsed) {
        // On one line, as every reply is: JSON strings hold no raw line
        // breaks, so each one here is whitespace.
        body = string_duplicate(response.body);
        for (char *cursor = body; *cursor; cursor++) {
          if (*cursor == '\n' || *cursor == '\r') {
            *cursor = ' ';
          }
        }
        json_destroy(parsed);
      } else {
        error = get_formatted_string("%s isn't JSON.", check->what);
      }
      error_stack_reset(errors);
    }
    chttp_response_destroy(&response);
    free(accept);
  }
  error_stack_destroy(errors);
  cpthread_mutex_lock(&check->mutex);
  check->body = body;
  check->error = error;
  check->finished = true;
  cpthread_mutex_unlock(&check->mutex);
  return NULL;
}

// Starts fetching the JSON at `url` into `*slot`, on its own thread, unless a
// fetch there is still running; replies started, or the error.
static void start_json_fetch(ReleaseCheck **slot, const char *url,
                             const char *accept, const char *what,
                             StringBuilder *reply, int64_t id) {
  if (!url || (!has_prefix("https://", url) && !has_prefix("http://", url))) {
    char *message = get_formatted_string("%s needs an http(s) url.", what);
    write_error_reply(reply, id, message);
    free(message);
    return;
  }
  if (*slot) {
    cpthread_mutex_lock(&(*slot)->mutex);
    const bool running = !(*slot)->finished;
    cpthread_mutex_unlock(&(*slot)->mutex);
    if (running) {
      char *message =
          get_formatted_string("%s is already being fetched.", what);
      write_error_reply(reply, id, message);
      free(message);
      return;
    }
  }
  release_check_destroy(*slot);
  ReleaseCheck *check = calloc_or_die(1, sizeof(ReleaseCheck));
  check->url = string_duplicate(url);
  check->accept = accept;
  check->what = what;
  cpthread_mutex_init(&check->mutex);
  *slot = check;
  cpthread_create(&check->thread, release_check_run, check);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "started", &first);
  string_builder_add_string(reply, "true");
  json_write_object_end(reply);
}

// Replies finished, the document as it came under `key`, and the error under
// `error_key`; nothing when there has been no fetch.
static void write_json_fetch_status(ReleaseCheck *check, const char *key,
                                    const char *error_key, StringBuilder *reply,
                                    int64_t id) {
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  if (check) {
    cpthread_mutex_lock(&check->mutex);
    json_write_raw_key(reply, "finished", &first);
    string_builder_add_string(reply, check->finished ? "true" : "false");
    if (check->body) {
      json_write_raw_key(reply, key, &first);
      string_builder_add_string(reply, check->body);
    }
    if (check->error) {
      json_write_string_field(reply, error_key, check->error, &first);
    }
    cpthread_mutex_unlock(&check->mutex);
  }
  json_write_object_end(reply);
}

// "checkReleases" url -> started: fetches the release list at url (GitHub's
// API) on its own thread, for the app to look for a newer release (D37).
static void request_check_releases(MagpieEngine *engine,
                                   const JsonValue *request,
                                   StringBuilder *reply, int64_t id) {
  start_json_fetch(
      &engine->release_check, json_get_string_or_null(request, "url"),
      "application/vnd.github+json", "The release list", reply, id);
}

// "releaseCheckStatus" -> finished, releases? (the list as it came),
// checkError?; nothing when there has been no check.
static void request_release_check_status(const MagpieEngine *engine,
                                         StringBuilder *reply, int64_t id) {
  write_json_fetch_status(engine->release_check, "releases", "checkError",
                          reply, id);
}

// "fetchManifest" url -> started: fetches MAGPIE-DATA's data manifest at url
// (the latest release's) on its own thread, for the app to learn of new
// editions of lexica and changed files with no new MAGPIE.
static void request_fetch_manifest(MagpieEngine *engine,
                                   const JsonValue *request,
                                   StringBuilder *reply, int64_t id) {
  start_json_fetch(&engine->manifest_fetch,
                   json_get_string_or_null(request, "url"), "application/json",
                   "The data manifest", reply, id);
}

// "manifestStatus" -> finished, manifest? (as it came), fetchError?; nothing
// when there has been no fetch.
static void request_manifest_status(const MagpieEngine *engine,
                                    StringBuilder *reply, int64_t id) {
  write_json_fetch_status(engine->manifest_fetch, "manifest", "fetchError",
                          reply, id);
}

// "download": baseUrl, files: [{path, source, sha256, bytes}] -> started,
// into the first data path; or with book: {url, gzSha256, sha256, lexicon,
// bytes}, an opening book. One at a time.
static void request_download(MagpieEngine *engine, const JsonValue *request,
                             StringBuilder *reply, int64_t id) {
  if (data_download_is_running(engine->download)) {
    write_error_reply(reply, id, "A download is already running.");
    return;
  }
  const char *base_url = json_get_string_or_null(request, "baseUrl");
  const JsonValue *files = json_object_get(request, "files");
  const JsonValue *book = json_object_get(request, "book");
  const char *book_url = book ? json_get_string_or_null(book, "url") : NULL;
  const char *book_gz_sha256 =
      book ? json_get_string_or_null(book, "gzSha256") : NULL;
  const char *book_sha256 =
      book ? json_get_string_or_null(book, "sha256") : NULL;
  const char *book_lexicon =
      book ? json_get_string_or_null(book, "lexicon") : NULL;
  if (book && (!book_url || !book_gz_sha256 || !book_sha256 || !book_lexicon ||
               !lexicon_name_is_safe(book_lexicon))) {
    write_error_reply(reply, id,
                      "A book download needs its url, lexicon "
                      "and checksums.");
    return;
  }
  if (!book && (!base_url || !files || !json_is_array(files))) {
    write_error_reply(reply, id, "A download needs baseUrl and files.");
    return;
  }
  char **data_paths = NULL;
  const int data_path_count = cpath_split_list(engine->data_paths, &data_paths);
  if (data_path_count < 1) {
    cpath_list_destroy(data_paths, data_path_count);
    write_error_reply(reply, id, "There is no data folder to download into.");
    return;
  }
  data_download_destroy(engine->download);
  DataDownload *download = calloc_or_die(1, sizeof(DataDownload));
  download->base_url = string_duplicate(base_url ? base_url : "");
  download->data_dir = string_duplicate(data_paths[0]);
  cpath_list_destroy(data_paths, data_path_count);
  if (book) {
    download->book_url = string_duplicate(book_url);
    download->book_gz_sha256 = string_duplicate(book_gz_sha256);
    download->book_sha256 = string_duplicate(book_sha256);
    download->book_lexicon = string_duplicate(book_lexicon);
    download->total_bytes = json_get_int64_or(book, "bytes", 0);
  }
  download->count = book ? 0 : json_array_length(files);
  download->files =
      calloc_or_die((size_t)(download->count > 0 ? download->count : 1),
                    sizeof(DataFetchFile));
  for (int file_idx = 0; file_idx < download->count; file_idx++) {
    const JsonValue *file = json_array_get(files, file_idx);
    const char *path = json_get_string_or_null(file, "path");
    const char *source = json_get_string_or_null(file, "source");
    const char *sha256 = json_get_string_or_null(file, "sha256");
    if (!path) {
      path = "";
    }
    download->files[file_idx].path = string_duplicate(path);
    download->files[file_idx].source = string_duplicate(source ? source : path);
    download->files[file_idx].sha256 = string_duplicate(sha256 ? sha256 : "");
    download->files[file_idx].bytes = json_get_int64_or(file, "bytes", 0);
    download->total_bytes += download->files[file_idx].bytes;
  }
  cpthread_mutex_init(&download->mutex);
  engine->download = download;
  cpthread_create(&download->thread, data_download_main, download);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "started", &first);
  string_builder_add_string(reply, "true");
  json_write_object_end(reply);
}

// "downloadStatus" -> filesDone, files, bytesDone, bytes, finished, error;
// null fields when there has been no download.
static void request_download_status(const MagpieEngine *engine,
                                    StringBuilder *reply, int64_t id) {
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  DataDownload *download = engine->download;
  if (download) {
    cpthread_mutex_lock(&download->mutex);
    json_write_int_field(reply, "filesDone", download->files_done, &first);
    json_write_int_field(reply, "files", download->count, &first);
    json_write_int_field(reply, "bytesDone", download->bytes_done, &first);
    json_write_int_field(reply, "bytes", download->total_bytes, &first);
    json_write_raw_key(reply, "finished", &first);
    string_builder_add_string(reply, download->finished ? "true" : "false");
    if (download->error) {
      json_write_string_field(reply, "downloadError", download->error, &first);
    }
    cpthread_mutex_unlock(&download->mutex);
  }
  json_write_object_end(reply);
}

static void request_cancel_download(const MagpieEngine *engine,
                                    StringBuilder *reply, int64_t id) {
  DataDownload *download = engine->download;
  if (download) {
    cpthread_mutex_lock(&download->mutex);
    download->cancel = true;
    cpthread_mutex_unlock(&download->mutex);
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_object_end(reply);
}

// Builds the word map and writes it to <data dir>/lexica/<lexicon>.wmp.
// Returns an error message, or NULL.
static char *wordmap_build_run(const WordmapBuild *build) {
  ErrorStack *errors = error_stack_create();
  char *message = NULL;
  char *ld_name = ld_get_default_name_from_lexicon_name(build->lexicon, errors);
  LetterDistribution *ld = error_stack_is_empty(errors)
                               ? ld_create(build->data_paths, ld_name, errors)
                               : NULL;
  KWG *kwg = error_stack_is_empty(errors)
                 ? kwg_create(build->data_paths, build->lexicon, errors)
                 : NULL;
  // ld and kwg are NULL only when errors says why.
  const bool loaded = ld && kwg;
  if (loaded && error_stack_is_empty(errors) &&
      !bit_rack_is_compatible_with_ld(ld)) {
    message = get_formatted_string("%s can't have a word map: its alphabet is "
                                   "too large.",
                                   build->lexicon);
  }
  WMP *wmp = NULL;
  if (loaded && error_stack_is_empty(errors) && !message) {
    wmp = make_wmp_from_kwg_or_error(kwg, ld, build->threads, build->progress,
                                     errors);
    if (!wmp && error_stack_is_empty(errors)) {
      message = string_duplicate("The word map build was cancelled.");
    }
  }
  if (wmp) {
    char *folder = get_formatted_string("%s/lexica", build->data_dir);
    if (!data_fetch_make_directories(folder)) {
      message = get_formatted_string("Couldn't create %s.", folder);
    }
    free(folder);
    char *filename = message ? NULL
                             : data_filepaths_get_writable_filename(
                                   build->data_dir, build->lexicon,
                                   DATA_FILEPATH_TYPE_WORDMAP, errors);
    if (filename && error_stack_is_empty(errors)) {
      wmp_write_to_file(wmp, filename, errors);
    }
    free(filename);
    wmp_destroy(wmp);
  }
  if (!message && !error_stack_is_empty(errors)) {
    message = error_stack_get_string_and_reset(errors);
  }
  kwg_destroy(kwg);
  ld_destroy(ld);
  free(ld_name);
  error_stack_destroy(errors);
  return message;
}

static void *wordmap_build_main(void *context) {
  WordmapBuild *build = context;
  char *error = wordmap_build_run(build);
  cpthread_mutex_lock(&build->mutex);
  build->error = error;
  build->finished = true;
  cpthread_mutex_unlock(&build->mutex);
  return NULL;
}

static bool wordmap_build_is_running(WordmapBuild *build) {
  if (!build) {
    return false;
  }
  cpthread_mutex_lock(&build->mutex);
  const bool running = !build->finished;
  cpthread_mutex_unlock(&build->mutex);
  return running;
}

// "buildWordmap": lexicon -> started. One at a time.
static void request_build_wordmap(MagpieEngine *engine,
                                  const JsonValue *request,
                                  StringBuilder *reply, int64_t id) {
  if (wordmap_build_is_running(engine->wordmap)) {
    write_error_reply(reply, id, "A word map is already being built.");
    return;
  }
  const char *lexicon = json_get_string_or_null(request, "lexicon");
  if (!lexicon || !lexicon_name_is_safe(lexicon)) {
    write_error_reply(reply, id, "A word map build needs a lexicon.");
    return;
  }
  char **data_paths = NULL;
  const int data_path_count = cpath_split_list(engine->data_paths, &data_paths);
  if (data_path_count < 1) {
    cpath_list_destroy(data_paths, data_path_count);
    write_error_reply(reply, id, "There is no data folder to build into.");
    return;
  }
  wordmap_build_destroy(engine->wordmap);
  WordmapBuild *build = calloc_or_die(1, sizeof(WordmapBuild));
  build->lexicon = string_duplicate(lexicon);
  build->data_paths = string_duplicate(engine->data_paths);
  build->data_dir = string_duplicate(data_paths[0]);
  cpath_list_destroy(data_paths, data_path_count);
  build->threads = engine->threads;
  build->progress = wmp_build_progress_create();
  cpthread_mutex_init(&build->mutex);
  engine->wordmap = build;
  cpthread_create(&build->thread, wordmap_build_main, build);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "started", &first);
  string_builder_add_string(reply, "true");
  json_write_object_end(reply);
}

// "wordmapStatus" -> lexicon, stage, completed, total, finished,
// buildError?; nothing when there has been no build.
static void request_wordmap_status(const MagpieEngine *engine,
                                   StringBuilder *reply, int64_t id) {
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  WordmapBuild *build = engine->wordmap;
  if (build) {
    wmp_build_stage_t stage = WMP_BUILD_WORD_LIST;
    int completed = 0;
    int total = 0;
    wmp_build_progress_snapshot(build->progress, &stage, &completed, &total);
    json_write_string_field(reply, "lexicon", build->lexicon, &first);
    json_write_int_field(reply, "stage", (int64_t)stage, &first);
    json_write_int_field(reply, "completed", completed, &first);
    json_write_int_field(reply, "total", total, &first);
    cpthread_mutex_lock(&build->mutex);
    json_write_raw_key(reply, "finished", &first);
    string_builder_add_string(reply, build->finished ? "true" : "false");
    if (build->error) {
      json_write_string_field(reply, "buildError", build->error, &first);
    }
    cpthread_mutex_unlock(&build->mutex);
  }
  json_write_object_end(reply);
}

// Has the analysis let go of its lexicon's tables (word map and opening
// book), so the GUI can delete their files and get the space back: a file still
// mapped keeps its space after it is unlinked, and can't be deleted at all on
// Windows. The next analysis loads what is still there.
static void request_release_tables(MagpieEngine *engine, StringBuilder *reply,
                                   int64_t id) {
  if (analysis_is_running(engine)) {
    write_error_reply(reply, id,
                      "An analysis is running: stop it to delete files.");
    return;
  }
  if (magpie_run_sync(engine->analysis, "set -wmp false -obook false") !=
      MAGPIE_SUCCESS) {
    reply_with_handle_error(engine, reply, id,
                            "Could not set the tables aside.");
    return;
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_object_end(reply);
}

static void request_cancel_wordmap(const MagpieEngine *engine,
                                   StringBuilder *reply, int64_t id) {
  if (engine->wordmap) {
    wmp_build_progress_cancel(engine->wordmap->progress);
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_object_end(reply);
}

// Copies the word list at `source` to `target` for the converter: a word a
// line, the first of each line's words (so a list with a definition after
// each word gives its words), in upper case, without blank lines or lines
// starting with '#'. Returns how many words, or -1 with `errors` set.
static int import_lexicon_copy_words(const char *source, const char *target,
                                     ErrorStack *errors) {
  FILE *input = stream_from_filename(source, errors);
  if (!error_stack_is_empty(errors)) {
    return -1;
  }
  FILE *output = fopen_safe(target, "w", errors);
  if (!error_stack_is_empty(errors)) {
    fclose_or_die(input);
    return -1;
  }
  int words = 0;
  char *line = NULL;
  size_t capacity = 0;
  while (getline_ignore_carriage_return(&line, &capacity, input) != -1) {
    char *word = line;
    while (*word == ' ' || *word == '\t') {
      word++;
    }
    if (*word == '\0' || *word == '\n' || *word == '#') {
      continue;
    }
    // A UTF-8 byte order mark, at the start of the file.
    if (words == 0 && (unsigned char)word[0] == 0xEF &&
        (unsigned char)word[1] == 0xBB && (unsigned char)word[2] == 0xBF) {
      word += 3;
    }
    size_t length = 0;
    while (word[length] != '\0' && word[length] != '\n' &&
           word[length] != ' ' && word[length] != '\t' && word[length] != ',' &&
           word[length] != ';') {
      if (word[length] >= 'a' && word[length] <= 'z') {
        word[length] = (char)(word[length] - 'a' + 'A');
      }
      length++;
    }
    if (length == 0) {
      continue;
    }
    word[length] = '\0';
    fprintf_or_die(output, "%s\n", word);
    words++;
  }
  free(line);
  fclose_or_die(input);
  fclose_or_die(output);
  return words;
}

// The message for a failed import, from `errors`, which it resets.
static char *import_lexicon_failure(const char *name, ErrorStack *errors) {
  char *detail = error_stack_get_string_and_reset(errors);
  char *message = get_formatted_string("Couldn't import %s: %s", name,
                                       detail ? detail : "unknown error");
  free(detail);
  return message;
}

// "importLexicon": name, distribution ("english"...), source (the word
// list's path), leaves (a lexicon in that language, whose leaves it plays
// with) -> words. Builds <data dir>/lexica/<name>.kwg from the list, copies
// the leaves as <name>.klv2, and writes <name>.language, which registers
// its letter distribution (lexicon_languages.h). Runs to the end: a word
// list of a few hundred thousand words takes a few seconds.
static void request_import_lexicon(const MagpieEngine *engine,
                                   const JsonValue *request,
                                   StringBuilder *reply, int64_t id) {
  const char *name = json_get_string_or_null(request, "name");
  const char *distribution = json_get_string_or_null(request, "distribution");
  const char *source = json_get_string_or_null(request, "source");
  const char *leaves = json_get_string_or_null(request, "leaves");
  if (!name || !data_filepaths_is_safe_name(name) || strchr(name, '.') ||
      strlen(name) > 40) {
    write_error_reply(reply, id,
                      "A lexicon's name is letters, digits, - and _, at most "
                      "40 of them.");
    return;
  }
  if (!distribution || !source || !*source || !leaves ||
      !data_filepaths_is_safe_name(leaves)) {
    write_error_reply(reply, id,
                      "Importing a lexicon needs its language, its word list "
                      "and the leaves it plays with.");
    return;
  }
  ErrorStack *errors = error_stack_create();
  char *existing = data_filepaths_get_readable_filename(
      engine->data_paths, name, DATA_FILEPATH_TYPE_KWG, errors);
  const bool exists = existing != NULL && error_stack_is_empty(errors);
  free(existing);
  error_stack_reset(errors);
  if (exists) {
    char *message =
        get_formatted_string("There is already a lexicon named %s.", name);
    write_error_reply(reply, id, message);
    free(message);
    error_stack_destroy(errors);
    return;
  }
  const ld_t ld_type = ld_get_type_from_ld_name(distribution, errors);
  const ld_t leaves_type = error_stack_is_empty(errors)
                               ? ld_get_type_from_lex_name(leaves, errors)
                               : LD_TYPE_UNKNOWN;
  char *ld_name = error_stack_is_empty(errors)
                      ? ld_get_default_name_from_type(ld_type, errors)
                      : NULL;
  char *message = NULL;
  if (!error_stack_is_empty(errors)) {
    message = import_lexicon_failure(name, errors);
  } else if (leaves_type != ld_type) {
    message = get_formatted_string(
        "Couldn't import %s: %s's leaves are for another language.", name,
        leaves);
  }
  char *data_dir = cpath_list_first(engine->data_paths);
  if (!message) {
    char *folder = get_formatted_string("%s/lexica", data_dir);
    if (!data_fetch_make_directories(folder)) {
      message = get_formatted_string("Couldn't create %s.", folder);
    }
    free(folder);
  }
  // The words, as the converter reads them: <name>.txt in the data folder.
  char *word_file =
      message ? NULL
              : data_filepaths_get_writable_filename(
                    data_dir, name, DATA_FILEPATH_TYPE_LEXICON, errors);
  int words = 0;
  if (!message && error_stack_is_empty(errors)) {
    words = import_lexicon_copy_words(source, word_file, errors);
  }
  if (!message && !error_stack_is_empty(errors)) {
    message = import_lexicon_failure(name, errors);
  } else if (!message && words == 0) {
    message = get_formatted_string("Couldn't import %s: the file has no words.",
                                   name);
  }
  if (!message) {
    // The converter finds the letter distribution in the app's data, and
    // writes the word graph to the first data folder, the user's.
    ConversionArgs args = {
        .conversion_type_string = "text2kwg",
        .data_paths = engine->data_paths,
        .input_and_output_name = name,
        .ld_name = ld_name,
        .klv_name = NULL,
        .wmp_name = NULL,
        .num_threads = engine->threads,
    };
    ConversionResults *results = conversion_results_create();
    convert(&args, results, errors);
    conversion_results_destroy(results);
    if (!error_stack_is_empty(errors)) {
      message = import_lexicon_failure(name, errors);
    }
  }
  if (word_file) {
    (void)remove(word_file);
  }
  free(word_file);
  if (!message) {
    KLV *klv = klv_create(engine->data_paths, leaves, errors);
    if (error_stack_is_empty(errors)) {
      klv_write(klv, data_dir, name, errors);
    }
    klv_destroy(klv);
    if (!error_stack_is_empty(errors)) {
      message = import_lexicon_failure(name, errors);
    }
  }
  if (!message) {
    // The full racks' values of those leaves, when they have them, for the
    // exact leave values (-poolshift exact): without them the lexicon plays
    // with the linear pool shift in their place.
    ErrorStack *rvt_errors = error_stack_create();
    RackValueTable *rvt =
        rack_value_table_create(engine->data_paths, leaves, false, rvt_errors);
    if (rvt && error_stack_is_empty(rvt_errors)) {
      rack_value_table_write(rvt, data_dir, name, rvt_errors);
    }
    rack_value_table_destroy(rvt);
    error_stack_destroy(rvt_errors);
    char *language_file = data_filepaths_get_writable_filename(
        data_dir, name, DATA_FILEPATH_TYPE_LEXICON_LANGUAGE, errors);
    if (error_stack_is_empty(errors)) {
      char *text = get_formatted_string("%s\n", distribution);
      write_string_to_file(language_file, "w", text, errors);
      free(text);
    }
    free(language_file);
    if (!error_stack_is_empty(errors)) {
      message = import_lexicon_failure(name, errors);
    } else {
      lexicon_languages_set(name, ld_type);
    }
  }
  if (message) {
    // What was written goes: a word graph alone would list as a lexicon.
    const data_filepath_t written[] = {DATA_FILEPATH_TYPE_KWG,
                                       DATA_FILEPATH_TYPE_KLV,
                                       DATA_FILEPATH_TYPE_RACK_VALUE_TABLE};
    for (int type_idx = 0; type_idx < 3; type_idx++) {
      char *path = get_filepath(data_dir, name, written[type_idx]);
      (void)remove(path);
      free(path);
    }
    write_error_reply(reply, id, message);
  } else {
    bool first = true;
    json_write_object_start(reply);
    json_write_int_field(reply, "id", id, &first);
    json_write_int_field(reply, "words", words, &first);
    json_write_object_end(reply);
  }
  free(message);
  free(data_dir);
  free(ld_name);
  error_stack_destroy(errors);
}

// How long the running analysis has run, its pauses left out.
static double analysis_seconds(const MagpieEngine *engine) {
  const int64_t now_ns = ctimer_monotonic_ns();
  int64_t paused_ns = engine->paused_ns;
  if (engine->pause_started_ns != 0) {
    paused_ns += now_ns - engine->pause_started_ns;
  }
  return (double)(now_ns - engine->started_ns - paused_ns) / 1e9;
}

static void request_pause(MagpieEngine *engine, const JsonValue *request,
                          StringBuilder *reply, int64_t id) {
  const bool pause = json_get_bool_or(request, "paused", true);
  const bool paused = analysis_is_running(engine) &&
                      magpie_set_search_paused(engine->analysis, pause);
  if (paused) {
    const int64_t now_ns = ctimer_monotonic_ns();
    if (pause) {
      engine->pause_requested = true;
      if (engine->pause_started_ns == 0) {
        engine->pause_started_ns = now_ns;
      }
    } else {
      if (engine->pause_started_ns != 0) {
        engine->paused_ns += now_ns - engine->pause_started_ns;
        engine->pause_started_ns = 0;
      }
      // A resume before the pause was reported cancels it unseen.
      engine->resume_unreported = engine->pause_reported;
      engine->pause_requested = false;
      engine->pause_reported = false;
    }
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_raw_key(reply, "paused", &first);
  string_builder_add_string(reply, paused ? "true" : "false");
  json_write_object_end(reply);
}

// --- Command lines -------------------------------------------------------

static bool command_is_running(const MagpieEngine *engine) {
  return engine->command && magpie_get_thread_status(engine->command) ==
                                MAGPIE_THREAD_STATUS_STARTED;
}

// Writes a finished command's output, as the command line prints it, and its
// error, if any.
static void write_command_result(MagpieEngine *engine, StringBuilder *reply,
                                 cmd_exit_code code, bool *first) {
  char *output = magpie_get_last_command_output(engine->command);
  json_write_string_field(reply, "output", output ? output : "", first);
  free(output);
  char *error = magpie_get_and_clear_error(engine->command);
  if (code != MAGPIE_SUCCESS || (error && error[0] != '\0')) {
    json_write_string_field(
        reply, "error",
        error && error[0] != '\0' ? error : "The command did not run.", first);
  }
  free(error);
}

static void request_command(MagpieEngine *engine, const JsonValue *request,
                            StringBuilder *reply, int64_t id) {
  if (command_is_running(engine)) {
    write_error_reply(reply, id, "A command is running.");
    return;
  }
  if (!engine->command) {
    // Without the word map, which the analysis handle may hold already. A
    // command can still turn it on.
    engine->command =
        magpie_create_with_options(engine->data_paths, NULL, false);
  }
  magpie_await(engine->command);
  const char *line = string_or_empty(request, "line");
  const bool background = json_get_bool_or(request, "background", false);
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  if (background) {
    const cmd_exit_code code =
        magpie_run_async_human_readable(engine->command, line);
    json_write_raw_key(reply, "started", &first);
    string_builder_add_string(reply, code == MAGPIE_SUCCESS ? "true" : "false");
    if (code != MAGPIE_SUCCESS) {
      char *error = magpie_get_and_clear_error(engine->command);
      json_write_string_field(
          reply, "error",
          error && error[0] != '\0' ? error : "The command did not start.",
          &first);
      free(error);
    }
  } else {
    const cmd_exit_code code =
        magpie_run_sync_human_readable(engine->command, line);
    write_command_result(engine, reply, code, &first);
  }
  json_write_object_end(reply);
}

// Solves the endgame at `cgp` exactly, within `seconds`, and replies with its
// line as an endgame analysis's lines are written: a pre-endgame draw's own
// endgame (its startCgp), which the solve may have searched only for a win or
// only a few moves deep, or where a draw's line's search stopped (stopCgp),
// for the rest of the line. It runs on a handle of its own, without the word
// map, with a small transposition table: the analysis
// keeps its results and its tables.
static void request_solve_line(MagpieEngine *engine, const JsonValue *request,
                               StringBuilder *reply, int64_t id) {
  const char *lexicon = string_or_empty(request, "lexicon");
  const char *cgp = string_or_empty(request, "cgp");
  // The board's layout, when it isn't the standard one.
  const char *layout = json_get_string_or_null(request, "layout");
  const int64_t seconds = json_get_int64_or(request, "seconds", 10);
  if (!lexicon_name_is_safe(lexicon) || !cgp_text_is_safe(cgp) || seconds < 1 ||
      seconds > MAGPIE_ENGINE_MAX_LINE_SECONDS ||
      (layout && !data_filepaths_is_safe_name(layout))) {
    write_error_reply(reply, id, "Invalid line to solve.");
    return;
  }
  if (!engine->line_solver) {
    engine->line_solver =
        magpie_create_with_options(engine->data_paths, NULL, false);
  }
  char *default_layout = board_layout_get_default_name();
  char *settings = get_formatted_string(
      "set -lex %s -bdn %s -wmp false -threads %d -ttfraction 0.02 "
      "-eplies %d -etopk 1 -etlim %lld",
      lexicon, layout ? layout : default_layout, engine->threads,
      MAX_SEARCH_DEPTH, (long long)seconds);
  free(default_layout);
  char *load = get_formatted_string("cgp %s", cgp);
  const char *commands[] = {settings, load, "endgame"};
  cmd_exit_code code = MAGPIE_SUCCESS;
  for (size_t command_idx = 0;
       command_idx < sizeof(commands) / sizeof(commands[0]) &&
       code == MAGPIE_SUCCESS;
       command_idx++) {
    code = magpie_run_sync_human_readable(engine->line_solver,
                                          commands[command_idx]);
  }
  free(settings);
  free(load);
  if (code != MAGPIE_SUCCESS) {
    char *error = magpie_get_and_clear_error(engine->line_solver);
    write_error_reply(
        reply, id,
        error && error[0] != '\0' ? error : "The line could not be solved.");
    free(error);
    return;
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  write_endgame_lines(reply, cmd_api_get_config(engine->line_solver),
                      (double)seconds, true, &first);
  json_write_object_end(reply);
}

// Lets go of the lexicon the words request loaded for itself.
static void release_words_tables(MagpieEngine *engine) {
  free(engine->words_lexicon);
  kwg_destroy(engine->words_kwg);
  ld_destroy(engine->words_ld);
  engine->words_lexicon = NULL;
  engine->words_kwg = NULL;
  engine->words_ld = NULL;
}

// The word graph and letter distribution of `lexicon` for a words request:
// the game context's when it holds the lexicon (the web worker drops the
// files of the lexicon in play), else a copy loaded once and kept until
// another lexicon is looked up. False, with an error pushed, when it can't
// be loaded.
static bool words_tables(MagpieEngine *engine, const char *lexicon,
                         const KWG **kwg, const LetterDistribution **ld,
                         ErrorStack *errors) {
  const Config *game_config = browser_game_context_get_config(engine->game);
  if (game_config && config_holds_lexicon(game_config, lexicon)) {
    release_words_tables(engine);
    *kwg = players_data_get_kwg(config_get_players_data(game_config), 0);
    *ld = config_get_ld(game_config);
    return *kwg != NULL && *ld != NULL;
  }
  if (!engine->words_lexicon ||
      !strings_equal(engine->words_lexicon, lexicon)) {
    release_words_tables(engine);
    KWG *loaded_kwg = kwg_create(engine->data_paths, lexicon, errors);
    char *ld_name = error_stack_is_empty(errors)
                        ? ld_get_default_name_from_lexicon_name(lexicon, errors)
                        : NULL;
    LetterDistribution *loaded_ld =
        error_stack_is_empty(errors)
            ? ld_create(engine->data_paths, ld_name, errors)
            : NULL;
    free(ld_name);
    if (!error_stack_is_empty(errors)) {
      kwg_destroy(loaded_kwg);
      ld_destroy(loaded_ld);
      return false;
    }
    engine->words_lexicon = string_duplicate(lexicon);
    engine->words_kwg = loaded_kwg;
    engine->words_ld = loaded_ld;
  }
  *kwg = engine->words_kwg;
  *ld = engine->words_ld;
  return true;
}

// The letters of a hook set as an array of strings, in machine letter order.
static void write_hook_letters(StringBuilder *sb, const char *key,
                               uint64_t hooks, const LetterDistribution *ld,
                               bool *first) {
  json_write_array_start(sb, key, first);
  StringBuilder *letter = string_builder_create();
  bool any = false;
  for (int ml = 1; ml < ld_get_size(ld); ml++) {
    if ((hooks & ((uint64_t)1 << ml)) == 0) {
      continue;
    }
    if (any) {
      string_builder_add_char(sb, ',');
    }
    any = true;
    string_builder_clear(letter);
    string_builder_add_user_visible_letter(letter, ld, (MachineLetter)ml);
    json_write_quoted(sb, string_builder_peek(letter));
  }
  string_builder_destroy(letter);
  json_write_array_end(sb);
}

// A looked-up word's fields: the word (a blank's letter in lower case), its
// length in letters, its hooks and its inner hooks.
static void write_lookup_entry_fields(StringBuilder *sb,
                                      const WordLookupEntry *entry,
                                      const LetterDistribution *ld,
                                      bool *first) {
  StringBuilder *word = string_builder_create();
  for (int letter_idx = 0; letter_idx < entry->length; letter_idx++) {
    string_builder_add_user_visible_letter(word, ld,
                                           entry->letters[letter_idx]);
  }
  json_write_string_field(sb, "word", string_builder_peek(word), first);
  string_builder_destroy(word);
  json_write_int_field(sb, "length", entry->length, first);
  write_hook_letters(sb, "frontHooks", entry->front_hooks, ld, first);
  write_hook_letters(sb, "backHooks", entry->back_hooks, ld, first);
  json_write_raw_key(sb, "innerFront", first);
  string_builder_add_string(sb, entry->inner_front ? "true" : "false");
  json_write_raw_key(sb, "innerBack", first);
  string_builder_add_string(sb, entry->inner_back ? "true" : "false");
}

// "words" {lexicon, letters, mode} -> the words the letters spell
// ("words"), with their hooks: with all of them ("anagrams"), or with two
// or more ("subanagrams"). A blank is "?".
static void request_words(MagpieEngine *engine, const JsonValue *request,
                          StringBuilder *reply, int64_t id) {
  const char *lexicon = string_or_empty(request, "lexicon");
  const char *text = string_or_empty(request, "letters");
  const char *mode = string_or_empty(request, "mode");
  const bool subanagrams = strings_equal(mode, "subanagrams");
  if (!lexicon_name_is_safe(lexicon) ||
      strlen(text) > MAGPIE_ENGINE_MAX_LOOKUP_TEXT ||
      !(subanagrams || strings_equal(mode, "anagrams"))) {
    write_error_reply(reply, id, "Invalid lexicon, letters or mode.");
    return;
  }
  ErrorStack *errors = error_stack_create();
  const KWG *kwg = NULL;
  const LetterDistribution *ld = NULL;
  if (!words_tables(engine, lexicon, &kwg, &ld, errors)) {
    char *message = error_stack_is_empty(errors)
                        ? string_duplicate("The lexicon could not be loaded.")
                        : error_stack_get_string_and_reset(errors);
    write_error_reply(reply, id, message);
    free(message);
    error_stack_destroy(errors);
    return;
  }
  error_stack_destroy(errors);
  MachineLetter letters[MAGPIE_ENGINE_MAX_LOOKUP_TEXT];
  const int letter_count =
      ld_str_to_mls(ld, text, false, letters, MAGPIE_ENGINE_MAX_LOOKUP_TEXT);
  if (letter_count < 0) {
    char *message =
        get_formatted_string("Those aren't letters of %s.", lexicon);
    write_error_reply(reply, id, message);
    free(message);
    return;
  }
  int blanks = 0;
  for (int letter_idx = 0; letter_idx < letter_count; letter_idx++) {
    if (letters[letter_idx] == BLANK_MACHINE_LETTER) {
      blanks++;
    }
  }
  if (letter_count >= MAX_KWG_STRING_LENGTH) {
    char *message = get_formatted_string("Type no more than %d letters.",
                                         MAX_KWG_STRING_LENGTH - 1);
    write_error_reply(reply, id, message);
    free(message);
    return;
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_string_field(reply, "lexicon", lexicon, &first);
  WordLookupEntry *entries =
      malloc_or_die(sizeof(WordLookupEntry) * MAGPIE_ENGINE_MAX_LOOKUP_WORDS);
  bool truncated = false;
  const int found =
      word_lookup_anagrams(kwg, letters, letter_count, blanks, subanagrams,
                           entries, MAGPIE_ENGINE_MAX_LOOKUP_WORDS, &truncated);
  json_write_array_start(reply, "words", &first);
  for (int entry_idx = 0; entry_idx < found; entry_idx++) {
    if (entry_idx > 0) {
      string_builder_add_char(reply, ',');
    }
    bool entry_first = true;
    json_write_object_start(reply);
    write_lookup_entry_fields(reply, &entries[entry_idx], ld, &entry_first);
    json_write_object_end(reply);
  }
  json_write_array_end(reply);
  free(entries);
  json_write_raw_key(reply, "truncated", &first);
  string_builder_add_string(reply, truncated ? "true" : "false");
  json_write_object_end(reply);
}

static void request_command_status(MagpieEngine *engine, StringBuilder *reply,
                                   int64_t id) {
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  const bool running = command_is_running(engine);
  json_write_raw_key(reply, "running", &first);
  string_builder_add_string(reply, running ? "true" : "false");
  if (engine->command) {
    char *status = magpie_get_last_command_status_message(engine->command);
    json_write_string_field(reply, "status", status ? status : "", &first);
    free(status);
    if (!running) {
      const cmd_exit_code code = magpie_await(engine->command);
      write_command_result(engine, reply, code, &first);
    }
  }
  json_write_object_end(reply);
}

// --- Contributing to birdtest ---------------------------------------------

static bool contribute_is_running(const MagpieEngine *engine) {
  return engine->contribute && magpie_get_thread_status(engine->contribute) ==
                                   MAGPIE_THREAD_STATUS_STARTED;
}

static void request_contribute_start(MagpieEngine *engine,
                                     const JsonValue *request,
                                     StringBuilder *reply, int64_t id) {
  if (contribute_is_running(engine)) {
    write_error_reply(reply, id, "MAGPIE is contributing already.");
    return;
  }
  const char *settings = json_get_string_or_null(request, "settings");
  if (!settings || settings[0] == '\0') {
    write_error_reply(reply, id, "No settings file was named.");
    return;
  }
  if (engine->contribute) {
    // A run's messages and results aren't the next one's.
    magpie_await(engine->contribute);
    magpie_destroy(engine->contribute);
  }
  engine->contribute =
      magpie_create_with_options(engine->data_paths, NULL, false);
  task_watch_destroy(engine->task_watch);
  engine->task_watch = task_watch_create();
  free(engine->contribute_settings);
  engine->contribute_settings = string_duplicate(settings);
  Config *config = cmd_api_get_config(engine->contribute);
  if (config) {
    config_set_contribute_run(config, engine->task_watch,
                              engine->contribute_settings);
  }
  if (magpie_run_async_human_readable(engine->contribute, "contribute") !=
      MAGPIE_SUCCESS) {
    char *error = magpie_get_and_clear_error(engine->contribute);
    write_error_reply(reply, id,
                      error && error[0] != '\0' ? error
                                                : "The run did not start.");
    free(error);
    return;
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_object_end(reply);
}

static void request_contribute_status(MagpieEngine *engine,
                                      const JsonValue *request,
                                      StringBuilder *reply, int64_t id) {
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  const bool running = contribute_is_running(engine);
  json_write_raw_key(reply, "running", &first);
  string_builder_add_string(reply, running ? "true" : "false");
  if (engine->contribute && !running) {
    const cmd_exit_code code = magpie_await(engine->contribute);
    if (code != MAGPIE_SUCCESS && magpie_has_error(engine->contribute)) {
      char *error = magpie_get_and_clear_error(engine->contribute);
      json_write_string_field(reply, "error", error, &first);
      free(error);
    }
  }
  if (engine->task_watch) {
    const int64_t seen = json_get_int64_or(request, "seen", -1);
    if (seen >= 0) {
      task_watch_want_next(engine->task_watch, seen);
    }
    task_watch_add_json(engine->task_watch, reply, &first);
  }
  json_write_object_end(reply);
}

static void request_contribute_stop(const MagpieEngine *engine,
                                    StringBuilder *reply, int64_t id) {
  if (contribute_is_running(engine)) {
    magpie_stop_current_command(engine->contribute);
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_object_end(reply);
}

static void request_command_stop(const MagpieEngine *engine,
                                 StringBuilder *reply, int64_t id) {
  if (command_is_running(engine)) {
    magpie_stop_current_command(engine->command);
  }
  bool first = true;
  json_write_object_start(reply);
  json_write_int_field(reply, "id", id, &first);
  json_write_object_end(reply);
}

char *magpie_engine_request(MagpieEngine *engine, const char *request_json) {
  StringBuilder *reply = string_builder_create();
  ErrorStack *errors = error_stack_create();
  const JsonValue *request = json_parse(request_json, errors);
  int64_t id = 0;
  if (request && json_is_object(request)) {
    id = json_get_int64_or(request, "id", 0);
  }
  if (!request || !json_is_object(request) || !error_stack_is_empty(errors)) {
    write_error_reply(reply, id, "The request is not a JSON object.");
  } else {
    const char *type = string_or_empty(request, "type");
    if (strings_equal(type, "hello")) {
      request_hello(reply, id);
    } else if (strings_equal(type, "configure")) {
      request_configure(engine, request, reply, id);
    } else if (strings_equal(type, "lexica")) {
      request_lexica(engine, reply, id);
    } else if (strings_equal(type, "layouts")) {
      request_layouts(engine, reply, id);
    } else if (strings_equal(type, "saveLayout")) {
      request_change_layout(engine, request, false, reply, id);
    } else if (strings_equal(type, "deleteLayout")) {
      request_change_layout(engine, request, true, reply, id);
    } else if (strings_equal(type, "loadedLexica")) {
      request_loaded_lexica(engine, reply, id);
    } else if (strings_equal(type, "checkReleases")) {
      request_check_releases(engine, request, reply, id);
    } else if (strings_equal(type, "releaseCheckStatus")) {
      request_release_check_status(engine, reply, id);
    } else if (strings_equal(type, "fetchManifest")) {
      request_fetch_manifest(engine, request, reply, id);
    } else if (strings_equal(type, "manifestStatus")) {
      request_manifest_status(engine, reply, id);
    } else if (strings_equal(type, "distribution")) {
      request_distribution(engine, request, reply, id);
    } else if (strings_equal(type, "winPct")) {
      request_win_pct(engine, request, reply, id);
    } else if (strings_equal(type, "game")) {
      request_game(engine, request, reply, id);
    } else if (strings_equal(type, "gcgHeader")) {
      request_gcg_header(engine, request, reply, id);
    } else if (strings_equal(type, "fetchGcg")) {
      request_fetch_gcg(request, reply, id);
    } else if (strings_equal(type, "generate")) {
      request_generate(engine, request, reply, id);
    } else if (strings_equal(type, "threats")) {
      request_threats(engine, request, reply, id);
    } else if (strings_equal(type, "analyze")) {
      request_analyze(engine, request, request_json, reply, id);
    } else if (strings_equal(type, "stop")) {
      request_stop(engine, reply, id);
    } else if (strings_equal(type, "pause")) {
      request_pause(engine, request, reply, id);
    } else if (strings_equal(type, "heatMap")) {
      request_heat_map(engine, request, reply, id);
    } else if (strings_equal(type, "pegOutcomes")) {
      request_peg_outcomes(engine, request, reply, id);
    } else if (strings_equal(type, "xs")) {
      request_xs(engine, request, reply, id);
    } else if (strings_equal(type, "download")) {
      request_download(engine, request, reply, id);
    } else if (strings_equal(type, "downloadStatus")) {
      request_download_status(engine, reply, id);
    } else if (strings_equal(type, "cancelDownload")) {
      request_cancel_download(engine, reply, id);
    } else if (strings_equal(type, "buildWordmap")) {
      request_build_wordmap(engine, request, reply, id);
    } else if (strings_equal(type, "wordmapStatus")) {
      request_wordmap_status(engine, reply, id);
    } else if (strings_equal(type, "releaseTables")) {
      request_release_tables(engine, reply, id);
    } else if (strings_equal(type, "cancelWordmap")) {
      request_cancel_wordmap(engine, reply, id);
    } else if (strings_equal(type, "importLexicon")) {
      request_import_lexicon(engine, request, reply, id);
    } else if (strings_equal(type, "command")) {
      request_command(engine, request, reply, id);
    } else if (strings_equal(type, "solveLine")) {
      request_solve_line(engine, request, reply, id);
    } else if (strings_equal(type, "words")) {
      request_words(engine, request, reply, id);
    } else if (strings_equal(type, "commandStatus")) {
      request_command_status(engine, reply, id);
    } else if (strings_equal(type, "commandStop")) {
      request_command_stop(engine, reply, id);
    } else if (strings_equal(type, "contributeStart")) {
      request_contribute_start(engine, request, reply, id);
    } else if (strings_equal(type, "contributeStatus")) {
      request_contribute_status(engine, request, reply, id);
    } else if (strings_equal(type, "contributeStop")) {
      request_contribute_stop(engine, reply, id);
    } else {
      write_error_reply(reply, id, "Unknown request type.");
    }
  }
  json_destroy(request);
  error_stack_destroy(errors);
  return string_builder_dump_and_destroy(reply, NULL);
}

// Writes "report": how the play chooser chose its play, by its own account.
static void write_choose_report(StringBuilder *sb,
                                const PlayChooserReport *report, bool *first) {
  json_write_raw_key(sb, "report", first);
  bool inner = true;
  json_write_object_start(sb);
  const char *search = "static";
  if (report->used_book) {
    search = "book";
  } else if (report->eval == PLAY_CHOOSER_EVAL_SIM) {
    search = "sim";
  } else if (report->eval == PLAY_CHOOSER_EVAL_PEG) {
    search = "peg";
  } else if (report->eval == PLAY_CHOOSER_EVAL_ENDGAME) {
    search = "endgame";
  }
  json_write_string_field(sb, "search", search, &inner);
  json_write_double_field(sb, "seconds", report->used_seconds, &inner);
  json_write_bool_field(sb, "inferred", report->inferred, &inner);
  json_write_bool_field(sb, "belief",
                        report->used_belief || report->peg_used_belief, &inner);
  json_write_int_field(sb, "plays", report->sim_plays, &inner);
  json_write_int_field(sb, "plies", report->sim_plies, &inner);
  json_write_int_field(sb, "rollouts", (int64_t)report->sim_rollouts, &inner);
  json_write_bool_field(sb, "lamc", report->used_lamc, &inner);
  json_write_bool_field(sb, "rlamc", report->used_rlamc, &inner);
  json_write_bool_field(sb, "census", report->used_census, &inner);
  json_write_bool_field(sb, "stoppedEarly", report->sim_stopped_early, &inner);
  json_write_bool_field(sb, "nested", report->peg_nested, &inner);
  json_write_int_field(sb, "depth", report->endgame_depth, &inner);
  json_write_bool_field(sb, "solved", report->endgame_solved, &inner);
  json_write_object_end(sb);
}

// The play chooser's play, once it has chosen: "chosen", the play's fields,
// "budget", the seconds it gave its search, and "report", how it chose.
static void write_chosen_move(StringBuilder *sb, const Config *config,
                              double seconds, bool finished, bool *first) {
  json_write_double_field(sb, "seconds", seconds, first);
  const Move *move = finished ? config_get_chosen_move(config) : NULL;
  if (move == NULL) {
    return;
  }
  const Game *game = config_get_game(config);
  json_write_raw_key(sb, "chosen", first);
  bool move_first = true;
  json_write_object_start(sb);
  write_move_fields(sb, move, game_get_board(game),
                    player_get_rack(game_get_player(
                        game, game_get_player_on_turn_index(game))),
                    game_get_ld(game), NULL, &move_first);
  json_write_object_end(sb);
  json_write_double_field(sb, "budget", config_get_chosen_move_seconds(config),
                          first);
  write_choose_report(sb, config_get_choose_report(config), first);
}

// The play chooser's verdict on the announced play, once it has decided:
// "phony", whether it is one, and "challenge", whether it is challenged off.
static void write_challenge_decision(StringBuilder *sb, const Config *config,
                                     double seconds, bool finished,
                                     bool *first) {
  json_write_double_field(sb, "seconds", seconds, first);
  if (!finished) {
    return;
  }
  bool should_challenge = false;
  const bool phony = config_get_challenge_decision(config, &should_challenge);
  json_write_raw_key(sb, "phony", first);
  string_builder_add_string(sb, phony ? "true" : "false");
  json_write_raw_key(sb, "challenge", first);
  string_builder_add_string(sb, should_challenge ? "true" : "false");
}

// --- Events ----------------------------------------------------------------

static void write_snapshot_event(MagpieEngine *engine, StringBuilder *sb,
                                 const char *event, bool *first_event) {
  if (!*first_event) {
    string_builder_add_char(sb, ',');
  }
  *first_event = false;
  bool first = true;
  json_write_object_start(sb);
  json_write_string_field(sb, "event", event, &first);
  json_write_int_field(sb, "id", engine->analysis_id, &first);
  json_write_string_field(sb, "kind", analysis_kind_name(engine->analysis_kind),
                          &first);
  Config *config = cmd_api_get_config(engine->analysis);
  switch (engine->analysis_kind) {
  case ANALYSIS_KIND_ENDGAME:
    write_endgame_lines(sb, config, analysis_seconds(engine),
                        strings_equal(event, "finished"), &first);
    break;
  case ANALYSIS_KIND_INFER:
    write_inference(sb, config, analysis_seconds(engine),
                    strings_equal(event, "finished"),
                    &engine->inference_summary, &first);
    break;
  case ANALYSIS_KIND_PEG:
    write_peg_plays(sb, config, analysis_seconds(engine),
                    strings_equal(event, "finished"), &first);
    break;
  case ANALYSIS_KIND_CHOOSE:
    write_chosen_move(sb, config, analysis_seconds(engine),
                      strings_equal(event, "finished"), &first);
    break;
  case ANALYSIS_KIND_CHALLENGE:
    write_challenge_decision(sb, config, analysis_seconds(engine),
                             strings_equal(event, "finished"), &first);
    break;
  default:
    write_sim_plays(sb, config, analysis_seconds(engine),
                    strings_equal(event, "finished"),
                    &engine->inference_summary, &first);
    break;
  }
}

// Whether the finished analysis's results belong to the position it was
// given.
static bool analysis_results_are_valid(const MagpieEngine *engine,
                                       const Config *config) {
  if (engine->analysis_kind == ANALYSIS_KIND_ENDGAME) {
    return endgame_results_get_valid_for_current_game_state(
        config_get_endgame_results(config));
  }
  if (engine->analysis_kind == ANALYSIS_KIND_INFER) {
    const InferenceResults *results = config_get_inference_results(config);
    return inference_results_get_valid_for_current_game_state(results) &&
           !inference_results_get_interrupted(results);
  }
  if (engine->analysis_kind == ANALYSIS_KIND_PEG ||
      engine->analysis_kind == ANALYSIS_KIND_CHOOSE ||
      engine->analysis_kind == ANALYSIS_KIND_CHALLENGE) {
    // The solve or the chooser reads the position it was given and nothing
    // changes it.
    return true;
  }
  // A book's results are for the position as given.
  return config_get_opening_book_record(config) != NULL ||
         sim_results_get_valid_for_current_game_state(
             config_get_sim_results(config));
}

// Starts the analyze request that waited for the last analysis to finish.
static void start_pending_analyze(MagpieEngine *engine) {
  if (!engine->pending_analyze) {
    return;
  }
  char *request_json = engine->pending_analyze;
  const int64_t id = engine->pending_id;
  const analysis_kind_t kind = engine->pending_kind;
  engine->pending_analyze = NULL;
  engine->pending_id = 0;
  ErrorStack *errors = error_stack_create();
  const JsonValue *request = json_parse(request_json, errors);
  StringBuilder *reply = string_builder_create();
  request_analyze(engine, request, request_json, reply, id);
  if (!analysis_is_running(engine)) {
    const JsonValue *parsed = json_parse(string_builder_peek(reply), errors);
    const char *message =
        parsed ? json_get_string_or_null(parsed, "error") : NULL;
    queue_unstarted_event(engine, id, kind,
                          message ? message : "The analysis could not start.");
    json_destroy(parsed);
  }
  string_builder_destroy(reply);
  json_destroy(request);
  error_stack_destroy(errors);
  free(request_json);
}

char *magpie_engine_poll(MagpieEngine *engine) {
  StringBuilder *events = string_builder_create();
  string_builder_add_char(events, '[');
  bool first_event = true;
  if (string_builder_length(engine->queued_events) > 0) {
    string_builder_add_string(events,
                              string_builder_peek(engine->queued_events));
    string_builder_clear(engine->queued_events);
    first_event = false;
  }
  if (analysis_is_running(engine)) {
    const magpie_thread_status status =
        magpie_get_thread_status(engine->analysis);
    if (status == MAGPIE_THREAD_STATUS_FINISHED) {
      // The command's thread has finished its work, so this returns at once.
      const cmd_exit_code result = magpie_await(engine->analysis);
      const Config *config = cmd_api_get_config(engine->analysis);
      keep_finished_sim_inference(engine, config, engine->analysis_kind,
                                  result);
      write_snapshot_event(engine, events, "finished", &first_event);
      bool first = false;
      json_write_raw_key(events, "stopped", &first);
      string_builder_add_string(events,
                                engine->stop_requested ? "true" : "false");
      json_write_raw_key(events, "valid", &first);
      string_builder_add_string(
          events,
          analysis_results_are_valid(engine, config) ? "true" : "false");
      if (result != MAGPIE_SUCCESS) {
        char *message = magpie_get_and_clear_error(engine->analysis);
        json_write_string_field(events, "error", message, &first);
        free(message);
      }
      json_write_object_end(events);
      engine->analysis_kind = ANALYSIS_KIND_NONE;
      engine->analysis_id = 0;
      start_pending_analyze(engine);
    } else if (engine->resume_unreported) {
      engine->resume_unreported = false;
      write_snapshot_event(engine, events, "resumed", &first_event);
      json_write_object_end(events);
    } else if (engine->pause_requested && !engine->pause_reported &&
               magpie_search_pause_is_complete(engine->analysis)) {
      engine->pause_reported = true;
      write_snapshot_event(engine, events, "paused", &first_event);
      json_write_object_end(events);
    } else {
      const int64_t now = ctimer_monotonic_ns();
      if (now - engine->last_snapshot_ns >=
          MAGPIE_ENGINE_SNAPSHOT_INTERVAL_NS) {
        engine->last_snapshot_ns = now;
        write_snapshot_event(engine, events, "snapshot", &first_event);
        json_write_object_end(events);
      }
    }
  }
  string_builder_add_char(events, ']');
  return string_builder_dump_and_destroy(events, NULL);
}
