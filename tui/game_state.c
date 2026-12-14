#include "game_state.h"

#include "../src/def/board_defs.h"
#include "../src/def/config_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/peg_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/board_layout.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/inference_results.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/pat.h"
#include "../src/ent/pat_lexicon.h"
#include "../src/ent/pat_utility.h"
#include "../src/ent/player.h"
#include "../src/ent/players_data.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/win_pct.h"
#include "../src/ent/words.h"
#include "../src/impl/cgp.h"
#include "../src/impl/endgame.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/peg.h"
#include "../src/str/letter_distribution_string.h"
#include "../src/str/move_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "config.h"
#include "console.h"
#include "console_data.h"
#include "glyph_cache.h"
#include "tile_input.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum {
  DATA_PATH_CANDIDATES = 3,
};

static const char *find_data_paths(const char *lexicon) {
  static const char *candidates[DATA_PATH_CANDIDATES] = {
      "data",
      "../data",
      "./data",
  };
  for (int idx = 0; idx < DATA_PATH_CANDIDATES; idx++) {
    char path[512];
    const int written = snprintf(path, sizeof(path), "%s/lexica/%s.kwg",
                                 candidates[idx], lexicon);
    if (written <= 0 || (size_t)written >= sizeof(path)) {
      continue;
    }
    if (access(path, R_OK) == 0) {
      return candidates[idx];
    }
  }
  return NULL;
}

static void copy_error(ErrorStack *err, char *buf, size_t buf_size) {
  if (buf == NULL || buf_size == 0) {
    return;
  }
  buf[0] = '\0';
  char *msg = error_stack_get_string_and_reset(err);
  if (msg != NULL) {
    (void)snprintf(buf, buf_size, "%s", msg);
    free(msg);
  }
}

// Releases what tui_game_state_init has set up so far after a load
// failure. Always returns false, for `return init_failed(...)`.
static bool init_failed(ErrorStack *err, TuiGameState *state) {
  error_stack_destroy(err);
  tui_game_state_destroy(state);
  return false;
}

// Loads the lexicon's own PAT weights by the command line program's default
// rule (-pat auto): the weights named after the lexicon, on the standard
// board only, prepared with the lexicon's tables and, for their utility
// correction, the letter distribution's win percentage table. Static
// equities then carry PAT, in the kibitz list, in a sim's candidates and in
// the computer's static moves. The zero-initialized SimArgs in bot_worker.c
// use board-only PAT with every class in rollouts. If the lexicon has no
// weights or they cannot be prepared, the TUI plays without PAT.
static void load_lexicon_pat(PlayersData *players_data, const char *data_paths,
                             const char *lexicon, const LetterDistribution *ld,
                             ErrorStack *err) {
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM != DEFAULT_BOARD_DIM) {
    return;
  }
  players_data_set(players_data, PLAYERS_DATA_TYPE_PAT, data_paths, lexicon,
                   lexicon, false, err);
  if (!error_stack_is_empty(err)) {
    error_stack_reset(err);
    return;
  }
  PATWeights *pat = players_data_get_pat(players_data, 0);
  pat_prepare_hook_flex(pat, players_data_get_kwg(players_data, 0), ld);
  pat_prepare_utility(pat, data_paths, ld, err);
  if (!error_stack_is_empty(err)) {
    error_stack_reset(err);
    players_data_evict(players_data, PLAYERS_DATA_TYPE_PAT);
  }
}

bool tui_game_state_init(const char *lexicon, uint64_t seed, bool load_rit,
                         TuiGameState *out_state, char *error_message,
                         size_t error_message_size) {
  memset(out_state, 0, sizeof(*out_state));
  // Annotation edit state defaults to "not editing." All other
  // edit_* fields are already zeroed by the memset above; the
  // -1 sentinel just disambiguates "idle" from "editing entry 0."
  out_state->edit_history_idx = -1;
  // -2 = engine not yet positioned for any edit turn; forces the
  // first parse to seek.
  out_state->engine_positioned_for_turn = -2;
  // Snapshot of the settings we're locking in for this session. The
  // pending-change line above the status bar compares these to the
  // live config to decide what "(restart to apply)" should surface.
  (void)snprintf(out_state->active_lexicon, sizeof(out_state->active_lexicon),
                 "%s", lexicon);
  out_state->active_load_rit = load_rit;
  (void)snprintf(out_state->pending_lexicon, sizeof(out_state->pending_lexicon),
                 "%s", lexicon);
  out_state->pending_load_rit = load_rit;
  if (error_message != NULL && error_message_size > 0) {
    error_message[0] = '\0';
  }

  const char *data_paths = find_data_paths(lexicon);
  if (data_paths == NULL) {
    (void)snprintf(error_message, error_message_size,
                   "lexicon '%s' not found under data/lexica (run "
                   "./download_data.sh from the repo root)",
                   lexicon);
    return false;
  }
  out_state->data_paths = data_paths;

  ErrorStack *err = error_stack_create();

  char *ld_name = ld_get_default_name_from_lexicon_name(lexicon, err);
  if (!error_stack_is_empty(err)) {
    copy_error(err, error_message, error_message_size);
    return init_failed(err, out_state);
  }
  out_state->ld = ld_create(data_paths, ld_name, err);
  free(ld_name);
  if (!error_stack_is_empty(err)) {
    copy_error(err, error_message, error_message_size);
    return init_failed(err, out_state);
  }

  out_state->players_data = players_data_create(false);
  players_data_set(out_state->players_data, PLAYERS_DATA_TYPE_KWG, data_paths,
                   lexicon, lexicon, false, err);
  if (!error_stack_is_empty(err)) {
    copy_error(err, error_message, error_message_size);
    return init_failed(err, out_state);
  }
  // Load KLV for static-eval leave valuation. Same name as the lexicon.
  players_data_set(out_state->players_data, PLAYERS_DATA_TYPE_KLV, data_paths,
                   lexicon, lexicon, false, err);
  if (!error_stack_is_empty(err)) {
    copy_error(err, error_message, error_message_size);
    return init_failed(err, out_state);
  }
  // Load WMP for the faster wordmap-backed movegen. Best-effort: if
  // the bundled lexicon doesn't ship a .wmp the engine still runs on
  // the KWG alone, so we reset the error stack and continue.
  players_data_set(out_state->players_data, PLAYERS_DATA_TYPE_WMP, data_paths,
                   lexicon, lexicon, false, err);
  if (!error_stack_is_empty(err)) {
    error_stack_reset(err);
  }
  // RIT (rack info table) is large and only useful for inference /
  // advanced rack-aware analysis. Opt-in via load_rit; best-effort
  // even when requested so a missing file doesn't kill startup.
  if (load_rit) {
    players_data_set(out_state->players_data, PLAYERS_DATA_TYPE_RIT, data_paths,
                     lexicon, lexicon, false, err);
    if (!error_stack_is_empty(err)) {
      error_stack_reset(err);
    }
  }
  // The lexicon's own pre-endgame adjustments, the table the command line
  // program plays with by default (-pegadjust auto): static equities late
  // in a game carry it, in the kibitz list, in a sim's candidates and
  // rollouts and in the computer's static moves. Best-effort like the
  // wordmap: a lexicon without a table is played without one.
  char *peg_adjust_name =
      get_formatted_string("%s%s", lexicon, LEXICON_PEG_ADJUST_SUFFIX);
  players_data_set(out_state->players_data, PLAYERS_DATA_TYPE_PEG_ADJUST,
                   data_paths, peg_adjust_name, peg_adjust_name, false, err);
  free(peg_adjust_name);
  if (!error_stack_is_empty(err)) {
    error_stack_reset(err);
  }
  // The leaves' own inference temperatures by bag, the table the command
  // line program infers with by default (-inftemps auto): an inference of
  // the opponent's leave then weighs every rack by how much its best play
  // beats the play made, at the bag's temperature, instead of keeping the
  // racks within a fixed margin. The leaves have the lexicon's name.
  // Best-effort like the wordmap: leaves without a table are inferred with
  // the margin.
  char *temperatures_name = get_formatted_string(
      "%s%s", lexicon, LEAVES_INFERENCE_TEMPERATURES_SUFFIX);
  players_data_set(out_state->players_data,
                   PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES, data_paths,
                   temperatures_name, temperatures_name, false, err);
  free(temperatures_name);
  if (!error_stack_is_empty(err)) {
    error_stack_reset(err);
  }
  load_lexicon_pat(out_state->players_data, data_paths, lexicon, out_state->ld,
                   err);
  // Both players: pick the best move by static-eval equity.
  players_data_set_move_sort_type(out_state->players_data, 0, MOVE_SORT_EQUITY);
  players_data_set_move_sort_type(out_state->players_data, 1, MOVE_SORT_EQUITY);
  players_data_set_move_record_type(out_state->players_data, 0,
                                    MOVE_RECORD_BEST);
  players_data_set_move_record_type(out_state->players_data, 1,
                                    MOVE_RECORD_BEST);

  out_state->board_layout = board_layout_create_default(data_paths, err);
  if (!error_stack_is_empty(err)) {
    copy_error(err, error_message, error_message_size);
    return init_failed(err, out_state);
  }

  // Win-percentage table for the simulator: the engine's default for the
  // letter distribution (e.g. winpct_english). Failure to load is
  // non-fatal: the computer players fall back to equity-best moves, and
  // analysis can't simulate; both say why (tui_game_state_win_pct_missing).
  (void)snprintf(out_state->win_pct_name, sizeof(out_state->win_pct_name),
                 "%s%s", DEFAULT_WIN_PCT_PREFIX, ld_get_name(out_state->ld));
  out_state->win_pcts =
      win_pct_create(data_paths, out_state->win_pct_name, err);
  if (!error_stack_is_empty(err)) {
    error_stack_reset(err);
    out_state->win_pcts = NULL;
  }

  // SimResults is allocated once and reused for every sim turn so the
  // analysis panel can read it. cutoff matches the bot worker's BAI
  // options (sim_results_set_cutoff inside the sim overrides this
  // when the sim starts).
  out_state->sim_results = sim_results_create(0.005);
  atomic_store(&out_state->sim_results_active, false);
  atomic_store(&out_state->sim_results_turn_idx, -1);

  out_state->endgame_results = endgame_results_create();
  atomic_store(&out_state->endgame_results_active, false);
  atomic_store(&out_state->endgame_results_turn_idx, -1);
  atomic_store(&out_state->endgame_initial_spread, 0);

  // The PEG poll is created lazily by the bot worker on the first
  // pre-endgame turn (many games never enter PEG range).
  out_state->peg_poll = NULL;
  atomic_store(&out_state->peg_results_active, false);
  atomic_store(&out_state->peg_results_turn_idx, -1);

  const GameArgs args = {
      .players_data = out_state->players_data,
      .board_layout = out_state->board_layout,
      .ld = out_state->ld,
      .game_variant = GAME_VARIANT_CLASSIC,
      .bingo_bonus = 50,
      .seed = seed,
  };
  out_state->game = game_create(&args);
  if (out_state->game == NULL) {
    (void)snprintf(error_message, error_message_size,
                   "game_create returned NULL");
    return init_failed(err, out_state);
  }

  // Racks intentionally start empty so the startup menu sees the
  // widgets in an "idle" state (Bag full, Racks empty, Board empty).
  // The first game starts via tui_game_state_reset_game, which
  // draws fresh starting racks at that point.

  strncpy(out_state->lexicon, lexicon, sizeof(out_state->lexicon) - 1);
  out_state->lexicon[sizeof(out_state->lexicon) - 1] = '\0';

  pthread_mutex_init(&out_state->mutex, NULL);
  atomic_store(&out_state->bot_stop, false);
  out_state->bot_started = false;
  out_state->history_count = 0;
  // -1 = cursor sits on the [4>] label. The cursor persists across
  // panel-focus changes (so the user keeps their place when they
  // click away and come back), so it's important to start at the
  // label rather than at memset's 0 (entry 0).
  out_state->history_cursor = -1;
  out_state->analysis_cursor = -1;
  out_state->phony_confirm_idx = -1;
  out_state->phony_confirmed_idx = -1;
  out_state->analysis_cursor_column = 0; // TUI_ANALYSIS_COLUMN_RANK
  out_state->analysis_anchored_move[0] = '\0';
  out_state->last_rendered_analysis_row_count = 0;
  out_state->analysis_scroll_offset = 0;
  out_state->analysis_scrollbar_dragging = false;
  atomic_store(&out_state->analysis_scrollbar_top, 0);
  atomic_store(&out_state->analysis_scrollbar_bottom, 0);
  atomic_store(&out_state->analysis_scrollbar_col, 0);
  atomic_store(&out_state->analysis_scrollbar_total, 0);
  atomic_store(&out_state->analysis_scrollbar_view, 0);
  out_state->sim_plies = 4;
  out_state->sim_candidates = 100;
  atomic_store(&out_state->analysis_visible_rows, 0);
  out_state->time_per_side_seconds = 0;
  out_state->seconds_used[0] = 0.0;
  out_state->seconds_used[1] = 0.0;
  out_state->overtime_rule = UI_OVERTIME_MAX;
  out_state->overtime_cap_minutes = 5;
  out_state->time_penalty_rate = UI_TIME_PENALTY_10_PER_MIN;
  out_state->time_forfeit_player_idx = -1;
  out_state->time_penalties_applied = false;
  out_state->challenge_rule = UI_CHALLENGE_VOID;
  out_state->challenge_penalty = UI_CHALLENGE_PENALTY_5_PER_PLAY;
  out_state->analysis_started = false;
  atomic_store(&out_state->analysis_stop, false);
  atomic_store(&out_state->analysis_running, false);
  out_state->analysis_resume_turn_idx = -1;
  out_state->analysis_game = NULL;
  out_state->border_thickness = 2; // default; overridden by config
  out_state->blank_uppercase = true;
  out_state->premium_labels = TUI_PREMIUM_LABELS_UPPERCASE;
  out_state->board_scale = 1;
  out_state->antialias = true;
  out_state->sound = true;
  out_state->score_subscripts = TUI_SCORE_SUBSCRIPTS_OFF;
  out_state->rack_sort = TUI_RACK_SORT_ALPHA;
  atomic_store(&out_state->render_version, (uint64_t)1);
  // Load the bundled TTF for 2x mode. Failure here just leaves
  // glyph_cache NULL — the renderer treats that as "scale=2 unavailable"
  // and silently falls back to 1x. The secondary cache holds digit
  // glyphs at the smaller pixel size used for score subscripts.
  char font_path[512];
  if (tui_glyph_cache_resolve_font_path(font_path, sizeof(font_path))) {
    out_state->glyph_cache = tui_glyph_cache_create(font_path);
    out_state->glyph_cache_sub = tui_glyph_cache_create(font_path);
    // Separate cache for the edit-arrow overlay so its pixel size doesn't
    // thrash the board / rack caches.
    out_state->pixel_glyph_cache = tui_glyph_cache_create(font_path);
  } else {
    out_state->glyph_cache = NULL;
    out_state->glyph_cache_sub = NULL;
    out_state->pixel_glyph_cache = NULL;
  }
  clock_gettime(CLOCK_MONOTONIC, &out_state->turn_started);

  // Preview Move for the annotation editor — caller allocates
  // once; the parser fills it in on each valid keystroke and
  // the board renderer ghosts it as the user types.
  out_state->edit_preview_move = move_create();
  out_state->edit_preview_move_valid = false;

  tui_console_clear(&out_state->console);
  tui_console_add_data_report(
      &out_state->console, out_state->players_data, out_state->data_paths,
      out_state->lexicon, out_state->ld,
      out_state->win_pcts != NULL ? out_state->win_pct_name : NULL);

  error_stack_destroy(err);
  return true;
}

void tui_game_state_set_time_per_side(TuiGameState *state, int seconds) {
  if (state == NULL) {
    return;
  }
  state->time_per_side_seconds = seconds;
  state->seconds_used[0] = 0.0;
  state->seconds_used[1] = 0.0;
  clock_gettime(CLOCK_MONOTONIC, &state->turn_started);
}

bool tui_game_state_play_over(const TuiGameState *state) {
  if (state == NULL) {
    return false;
  }
  if (state->time_forfeit_player_idx >= 0) {
    return true;
  }
  return state->game != NULL && game_over(state->game);
}

// Copies placement notation from `src` into `out`, turning engine
// display notation's parenthesized playthrough tiles ("IS(O)TOPES")
// into one ASCII_PLAYED_THROUGH '.' per tile ("IS.TOPES"): the form both
// the engine's move parser and the history-cell editor accept. Returns
// the length written.
static int playthrough_parens_to_dots(const char *src, char *out,
                                      size_t out_cap) {
  if (out_cap == 0) {
    return 0;
  }
  int len = 0;
  bool in_parens = false;
  for (const char *ch = src; *ch != '\0' && (size_t)len + 1 < out_cap; ch++) {
    if (*ch == '(') {
      in_parens = true;
    } else if (*ch == ')') {
      in_parens = false;
    } else {
      out[len++] = (char)(in_parens ? ASCII_PLAYED_THROUGH : *ch);
    }
  }
  out[len] = '\0';
  return len;
}

// True if `s` (length `n`) is well-formed coord notation and the
// row/column are inside BOARD_DIM. Accepts either order:
//   <digits><letter>  e.g. "8H"   (row 8, col H)
//   <letter><digits>  e.g. "H8"   (col H, row 8)
// Reject "AA9" (two letters), "17B" (row 17 > BOARD_DIM), "0H"
// (rows are 1-indexed), and any 1- or 4+-char string.
static bool parse_coord_token(const char *s, int n) {
  if (n < 2 || n > 3) {
    return false;
  }
  const int max_col_letter = 'A' + BOARD_DIM - 1;
  // Walk forward separating letters from digits exactly once.
  // The token is valid only as <digits><letter> or <letter><digits>.
  int digit_value = 0;
  int digit_count = 0;
  char letter = '\0';
  int letter_count = 0;
  // Track ordering so we reject interleaved patterns like "8H8".
  bool seen_letter_after_digit = false;
  bool seen_digit_after_letter = false;
  for (int i = 0; i < n; i++) {
    const char c = s[i];
    if (c >= '0' && c <= '9') {
      if (letter_count > 0) {
        seen_digit_after_letter = true;
      }
      digit_value = digit_value * 10 + (c - '0');
      digit_count++;
    } else if (c >= 'A' && c <= 'Z') {
      if (digit_count > 0) {
        seen_letter_after_digit = true;
      }
      letter = c;
      letter_count++;
    } else {
      return false;
    }
  }
  if (letter_count != 1 || digit_count < 1 || digit_count > 2) {
    return false;
  }
  if (seen_letter_after_digit && seen_digit_after_letter) {
    return false; // both transitions present → 3 segments → invalid
  }
  if (digit_value < 1 || digit_value > BOARD_DIM) {
    return false;
  }
  if (letter < 'A' || letter > max_col_letter) {
    return false;
  }
  return true;
}

// Returns true if `s` is a non-empty case-insensitive prefix of
// "exchange" — "e", "ex", "exc", ..., "exchange". Used to detect
// the user's exchange shortcut so the canonical "ex <tiles>" form
// can be forwarded to the engine validator.
static bool is_prefix_of_exchange(const char *s, int n) {
  static const char *full = "exchange";
  const int full_len = 8;
  if (n <= 0 || n > full_len) {
    return false;
  }
  for (int i = 0; i < n; i++) {
    const char c = s[i];
    const char lower = (char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
    if (lower != full[i]) {
      return false;
    }
  }
  return true;
}

bool tui_game_state_edit_move_is_exchange(const TuiGameState *state) {
  const char *buf = state->edit_move_buf;
  while (*buf == ' ' || *buf == '\t') {
    buf++;
  }
  if (*buf == '-') {
    return true;
  }
  const char *space = strpbrk(buf, " \t");
  return space != NULL && is_prefix_of_exchange(buf, (int)(space - buf));
}

// "pass" prefix detector — same shape as exchange's but
// short-circuits when the buffer is exactly "pass".
static bool is_iequal(const char *s, int n, const char *target) {
  const int t = (int)strlen(target);
  if (n != t) {
    return false;
  }
  for (int i = 0; i < n; i++) {
    const char c = s[i];
    const char lower = (char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
    if (lower != target[i]) {
      return false;
    }
  }
  return true;
}

// Derive the rack-tile string a validated Move would consume,
// EXCLUDING played-through tiles (which come from the board, not
// the rack). Blank-designated tiles map back to '?'. Sorted so '?'
// leads. This is more accurate than inferring from the raw word
// string, which can't tell a played-through letter from a freshly
// laid one — e.g. "1H QUIPPIER" played through PERSON's P needs
// only one P from the rack, not two.
static void infer_rack_from_move(const Move *m, const LetterDistribution *ld,
                                 char *out, size_t out_cap) {
  char tiles[TUI_RACK_TEXT_MAX];
  size_t used = 0;
  tiles[0] = '\0';
  const int n = move_get_tiles_length(m);
  for (int i = 0; i < n; i++) {
    const MachineLetter ml = move_get_tile(m, i);
    if (ml == PLAYED_THROUGH_MARKER) {
      continue;
    }
    char token[TUI_TILE_TEXT_MAX + 2] = "?";
    if (!get_is_blanked(ml)) {
      tui_tile_token(ld, ml, false, token, sizeof(token));
    }
    const size_t len = strlen(token);
    if (used + len + 1 > sizeof(tiles)) {
      break;
    }
    memcpy(tiles + used, token, len);
    used += len;
    tiles[used] = '\0';
  }
  tui_tiles_sort(ld, tiles, out, out_cap);
}

// True if every char in [s, s+n) is A-Z (no digits, no dots,
// no blanks). Used to detect a bare-word entry like "JUNKY"
// that should trigger the placement enumeration flow.
static bool tok_is_all_uppercase(const char *s, int n) {
  if (n <= 0) {
    return false;
  }
  for (int i = 0; i < n; i++) {
    if (s[i] < 'A' || s[i] > 'Z') {
      return false;
    }
  }
  return true;
}

size_t tui_game_state_effective_editor_rack(const TuiGameState *state,
                                            char *out, size_t out_size,
                                            bool *out_from_buffer) {
  if (out == NULL || out_size == 0) {
    if (out_from_buffer != NULL) {
      *out_from_buffer = false;
    }
    return 0;
  }
  out[0] = '\0';
  bool from_buffer = false;
  // Selection order (must match the engine-rack assignment in
  // sync_player_rack_to_editor):
  //   1. carryover-leave + the move's inferred played tiles (freshly-seeded
  //      turn, user hasn't typed into RACK), alphagrammed;
  //   2. the rack buffer, but ONLY when user-typed AND currently valid;
  //   3. the move's inferred rack;
  //   4. the rack buffer as a last resort, again only when valid.
  if (!state->edit_rack_user_modified &&
      state->edit_rack_carryover[0] != '\0') {
    char combined[TUI_RACK_TEXT_MAX * 2];
    (void)snprintf(combined, sizeof(combined), "%s%s",
                   state->edit_rack_carryover, state->edit_move_inferred_rack);
    tui_tiles_sort(state->ld, combined, out, out_size);
  } else if (state->edit_rack_len > 0 && state->edit_rack_valid &&
             (state->edit_rack_user_modified ||
              state->edit_move_inferred_rack[0] == '\0')) {
    // Steps 2 and 4: a valid buffer wins when user-typed, or when
    // there's no inferred rack to fall back on.
    (void)snprintf(out, out_size, "%.*s", state->edit_rack_len,
                   state->edit_rack_buf);
    from_buffer = true;
  } else if (state->edit_move_inferred_rack[0] != '\0') {
    (void)snprintf(out, out_size, "%s", state->edit_move_inferred_rack);
  }
  if (out_from_buffer != NULL) {
    *out_from_buffer = from_buffer;
  }
  return strlen(out);
}

// Set the on-turn player's rack to mirror the live editor, using the shared
// tui_game_state_effective_editor_rack selection so the pill and the history
// cell's rack row never disagree.
// Caller must hold state->mutex.
static void sync_player_rack_to_editor(TuiGameState *state) {
  // Play-vs-computer: the human's rack is the real bag-drawn rack, not
  // something inferred from the typed move. Mirroring the editor rack into
  // it here would erase the actual tiles (and empty it entirely once the
  // typed word uses them all, surfacing the "(no rack)" placeholder). The
  // board-entry preview never needs to touch the engine rack.
  if (state->app_mode == TUI_APP_MODE_PLAY_VS_COMPUTER) {
    return;
  }
  if (state->game == NULL || state->edit_history_idx < 0 ||
      state->edit_history_idx >= state->history_count) {
    return;
  }
  const int player_idx = state->history[state->edit_history_idx].player_idx;
  const Player *player = game_get_player(state->game, player_idx);
  if (player == NULL) {
    return;
  }
  Rack *rack = player_get_rack(player);
  if (rack == NULL) {
    return;
  }
  // On a freshly-seeded turn (carryover-leave set, user hasn't typed into
  // RACK), mirror the carryover leave PLUS the move's played tiles into
  // edit_rack_buf so the RACK field shows the combined rack live (typing
  // "KAM" on a turn carrying "ERST" forward gives "AEKMRST"; the leave then
  // recomputes back to "ERST"). The effective-rack helper below computes the
  // identical combination for the engine rack.
  if (!state->edit_rack_user_modified &&
      state->edit_rack_carryover[0] != '\0') {
    char carryover_combined[TUI_RACK_TEXT_MAX * 2];
    (void)snprintf(carryover_combined, sizeof(carryover_combined), "%s%s",
                   state->edit_rack_carryover, state->edit_move_inferred_rack);
    tui_tiles_sort(state->ld, carryover_combined, state->edit_rack_buf,
                   sizeof(state->edit_rack_buf));
    state->edit_rack_len = (int)strlen(state->edit_rack_buf);
    state->edit_rack_cursor = state->edit_rack_len;
  }
  // Single source of truth for which rack the pill shows — shared with the
  // renderer's history-cell rack row so the two can't drift.
  char source[TUI_RACK_TEXT_MAX];
  const size_t source_len =
      tui_game_state_effective_editor_rack(state, source, sizeof(source), NULL);
  if (source_len > 0) {
    rack_set_to_string(state->ld, rack, source);
  } else {
    // Empty editor buffer + no inferred rack: only clobber the
    // engine rack on a *fresh* pending entry whose previous-turn
    // commit hasn't drawn tiles into it yet. For entries that
    // followed a play_move (where draw_to_full_rack just filled
    // the rack from the bag), wiping it would erase those drawn
    // tiles and leave the pill empty until the user retypes the
    // rack by hand. Heuristic: leave a non-empty live rack alone;
    // only reset when the rack was already empty.
    if (rack_get_total_letters(rack) == 0) {
      rack->dist_size = ld_get_size(state->ld);
      rack_reset(rack);
    }
  }
}

// Try to score `canonical` (a notation string in engine form, e.g.
// "8H JUNKY" or "ex AB") against the live board with the player's
// rack already set. Returns score (>=0) on success, -1 if the
// engine rejected the move. We pass allow_phonies=true so words
// not in the lexicon still produce a score — the renderer keeps
// the in-flight buffer green and lets the user commit; phony
// gating is a future refinement.
// Manually build a TILE_PLACEMENT Move from the parsed coord +
// word tokens. Used when the engine rejects the move (off-board,
// doesn't cross center, etc.) but the user still wants to see
// the in-flight tiles ghosted on the board.
//
// `coord_token` is a 2- or 3-char coord like "8H" or "H8";
// `word_token` is the played word with `word_len` bytes (may
// contain lowercase letters for played blanks). Returns true if
// the build succeeded.
static bool build_partial_preview_move(const TuiGameState *state,
                                       const char *coord_token, int coord_len,
                                       const char *word_token, int word_len,
                                       Move *out) {
  if (out == NULL || state->ld == NULL || coord_len < 2 || coord_len > 3 ||
      word_len <= 0) {
    return false;
  }
  // First char digit → digits-then-letter → HORIZONTAL.
  // First char letter → letter-then-digits → VERTICAL.
  int dir = -1;
  int row = -1;
  int col = -1;
  const char c0 = coord_token[0];
  if (c0 >= '0' && c0 <= '9') {
    dir = BOARD_HORIZONTAL_DIRECTION;
    int r = 0;
    int i = 0;
    while (i < coord_len && coord_token[i] >= '0' && coord_token[i] <= '9') {
      r = r * 10 + (coord_token[i] - '0');
      i++;
    }
    if (i >= coord_len || coord_token[i] < 'A' || coord_token[i] > 'Z') {
      return false;
    }
    col = coord_token[i] - 'A';
    row = r - 1;
  } else if (c0 >= 'A' && c0 <= 'Z') {
    dir = BOARD_VERTICAL_DIRECTION;
    col = c0 - 'A';
    int r = 0;
    int i = 1;
    while (i < coord_len && coord_token[i] >= '0' && coord_token[i] <= '9') {
      r = r * 10 + (coord_token[i] - '0');
      i++;
    }
    row = r - 1;
  } else {
    return false;
  }
  if (row < 0 || row >= BOARD_DIM || col < 0 || col >= BOARD_DIM) {
    return false;
  }
  // Convert the word to MachineLetters. `.` (playthrough) is
  // accepted so partial mid-play strings still render.
  char word_buf[80];
  if (word_len >= (int)sizeof(word_buf)) {
    word_len = (int)sizeof(word_buf) - 1;
  }
  memcpy(word_buf, word_token, (size_t)word_len);
  word_buf[word_len] = '\0';
  MachineLetter mls[80];
  const int n_mls =
      ld_str_to_mls(state->ld, word_buf, /*allow_played_through_marker=*/true,
                    mls, sizeof(mls) / sizeof(mls[0]));
  if (n_mls <= 0) {
    return false;
  }
  move_set_type(out, GAME_EVENT_TILE_PLACEMENT_MOVE);
  move_set_row_start(out, row);
  move_set_col_start(out, col);
  move_set_dir(out, dir);
  move_set_score(out, int_to_equity(0));
  move_set_tiles_played(out, n_mls);
  move_set_tiles_length(out, n_mls);
  for (int i = 0; i < n_mls; i++) {
    move_set_tile(out, mls[i], i);
  }
  return true;
}

// Score `canonical` against the live board. When `capture_move` is
// non-NULL and validation succeeds, ALSO deep-copy the resulting
// Move into `*capture_move` so the renderer can ghost it on the
// board as the user types. Returns score on success, -1 if the
// engine rejected the move (off-board, doesn't connect, etc.).
static int score_canonical_move(const TuiGameState *state,
                                const char *canonical, int player_idx,
                                Move *capture_move) {
  if (state->game == NULL || canonical[0] == '\0') {
    return -1;
  }
  ErrorStack *err = error_stack_create();
  ValidatedMoves *vms = validated_moves_create(
      state->game, player_idx, canonical, /*allow_phonies=*/true,
      /*allow_playthrough=*/true, err);
  int score = -1;
  if (error_stack_is_empty(err) && vms != NULL &&
      validated_moves_get_number_of_moves(vms) > 0) {
    const Move *m = validated_moves_get_move(vms, 0);
    if (m != NULL) {
      score = equity_to_int(move_get_score(m));
      if (capture_move != NULL) {
        move_copy(capture_move, m);
      }
    }
  }
  if (vms != NULL) {
    validated_moves_destroy(vms);
  }
  error_stack_destroy(err);
  return score;
}

void tui_game_state_seed_edit_move(TuiGameState *state, const char *move_str) {
  const int cap = (int)sizeof(state->edit_move_buf) - 1;
  int len = 0;
  for (const char *ch = move_str; *ch != '\0' && len < cap; ch++) {
    if (*ch != '(' && *ch != ')') {
      state->edit_move_buf[len++] = *ch;
    }
  }
  state->edit_move_buf[len] = '\0';
  state->edit_move_len = len;
  state->edit_move_cursor = len;
}

void tui_game_state_edit_move_display(const TuiGameState *state, char *out,
                                      size_t out_size) {
  if (strncmp(state->edit_move_canonical, "ex ", 3) == 0) {
    (void)snprintf(out, out_size, "-%s", state->edit_move_canonical + 3);
    return;
  }
  if (state->edit_move_kind == TUI_EDIT_MOVE_KIND_PLACEMENT &&
      state->edit_preview_move_valid && state->edit_move_score >= 0 &&
      state->game != NULL) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(state->game),
                            state->edit_preview_move, state->ld, false);
    (void)snprintf(out, out_size, "%s", string_builder_peek(sb));
    string_builder_destroy(sb);
    return;
  }
  (void)snprintf(out, out_size, "%s", state->edit_move_canonical);
}

// Parses the MOVE edit buffer into edit_move_kind / canonical / score /
// inferred rack / preview, syncing the player's rack to the editor.
static void parse_edit_move_buffer(TuiGameState *state) {
  // ── Move buffer ──────────────────────────────────────────────
  // Reset derived fields up front so an early-return leaves
  // consistent state.
  state->edit_move_kind = TUI_EDIT_MOVE_KIND_EMPTY;
  state->edit_move_score = -1;
  state->edit_move_canonical[0] = '\0';
  state->edit_move_inferred_rack[0] = '\0';
  state->edit_move_leave[0] = '\0';
  state->edit_move_valid = true;
  // Drop any stale preview from the prior parse. We only re-enable
  // it below when the engine accepts a move (and for placements
  // still being shaped) — bare words / partial / invalid don't get
  // ghosted. An exchange's preview ghosts its tiles on the rack and
  // a pass's ghosts nothing; play-vs-computer commits either one.
  state->edit_preview_move_valid = false;

  const char *buf = state->edit_move_buf;
  const int n = state->edit_move_len;
  // Tokenize into up to two whitespace-delimited fields.
  int i = 0;
  while (i < n && (buf[i] == ' ' || buf[i] == '\t')) {
    i++;
  }
  const int t1_s = i;
  while (i < n && buf[i] != ' ' && buf[i] != '\t') {
    i++;
  }
  const int t1_len = i - t1_s;
  while (i < n && (buf[i] == ' ' || buf[i] == '\t')) {
    i++;
  }
  const int t2_s = i;
  while (i < n && buf[i] != ' ' && buf[i] != '\t') {
    i++;
  }
  const int t2_len = i - t2_s;
  const bool has_trailing_space =
      t1_len > 0 && t2_len == 0 && i > t1_s + t1_len;

  if (t1_len == 0) {
    // Empty buffer or pure whitespace.
    sync_player_rack_to_editor(state);
    return;
  }

  const char *t1 = buf + t1_s;
  const char *t2 = buf + t2_s;

  // ── Exchange shortcut: leading '-' ────────────────────────
  if (t1[0] == '-') {
    // "-" alone is PARTIAL; "-X..." is EXCHANGE if the tiles
    // are well-formed rack chars (A-Z or '?'), capped at 7.
    if (t1_len == 1 && t2_len == 0) {
      state->edit_move_kind = TUI_EDIT_MOVE_KIND_PARTIAL;
      return;
    }
    const char *tiles = t1 + 1;
    int tiles_len = t1_len - 1;
    // Allow "- ABC" form too: if user typed a space after -,
    // pick up the second token.
    if (t1_len == 1 && t2_len > 0) {
      tiles = t2;
      tiles_len = t2_len;
    }
    if (tui_tile_count(tiles, tiles_len) > RACK_SIZE ||
        !tui_tiles_valid(state->ld, tiles, tiles_len, TUI_TILES_RACK)) {
      state->edit_move_kind = TUI_EDIT_MOVE_KIND_INVALID;
      state->edit_move_valid = false;
      return;
    }
    state->edit_move_kind = TUI_EDIT_MOVE_KIND_EXCHANGE;
    // Canonical form for the engine: "ex <tiles>".
    (void)snprintf(state->edit_move_canonical,
                   sizeof(state->edit_move_canonical), "ex %.*s", tiles_len,
                   tiles);
    (void)snprintf(state->edit_move_inferred_rack,
                   sizeof(state->edit_move_inferred_rack), "%.*s", tiles_len,
                   tiles);
    sync_player_rack_to_editor(state);
    state->edit_move_score =
        score_canonical_move(state, state->edit_move_canonical,
                             state->history[state->edit_history_idx].player_idx,
                             state->edit_preview_move);
    if (state->edit_move_score < 0) {
      // Engine rejected (e.g., bag too small for an exchange).
      // Treat that as invalid so the row colors red.
      state->edit_move_valid = false;
    } else {
      state->edit_preview_move_valid = true;
    }
    return;
  }

  // ── Pass ──────────────────────────────────────────────────
  if (is_iequal(t1, t1_len, "pass") && t2_len == 0) {
    state->edit_move_kind = TUI_EDIT_MOVE_KIND_PASS;
    (void)snprintf(state->edit_move_canonical,
                   sizeof(state->edit_move_canonical), "pass");
    state->edit_move_score = 0;
    move_set_as_pass(state->edit_preview_move);
    state->edit_preview_move_valid = true;
    sync_player_rack_to_editor(state);
    return;
  }

  // ── Exchange word: any prefix of "exchange" ──────────────
  // Examples: "e Q", "ex AB", "exch ABC", "exchange QU".
  // The space between the keyword and the tiles is required
  // so a bare "e" doesn't get hijacked from word-only mode.
  if (is_prefix_of_exchange(t1, t1_len)) {
    if (t2_len == 0) {
      // "e", "ex" — the user might mean the word "EX" or might
      // be typing toward "ex ABC". Wait for the space.
      // Without a trailing space this is WORD_ONLY (the letters
      // might be a real word). With a trailing space it's a
      // partial exchange.
      if (has_trailing_space) {
        state->edit_move_kind = TUI_EDIT_MOVE_KIND_PARTIAL;
        return;
      }
      // Fall through to the word-only / coord branches below.
    } else {
      if (tui_tile_count(t2, t2_len) > RACK_SIZE ||
          !tui_tiles_valid(state->ld, t2, t2_len, TUI_TILES_RACK)) {
        state->edit_move_kind = TUI_EDIT_MOVE_KIND_INVALID;
        state->edit_move_valid = false;
        return;
      }
      state->edit_move_kind = TUI_EDIT_MOVE_KIND_EXCHANGE;
      (void)snprintf(state->edit_move_canonical,
                     sizeof(state->edit_move_canonical), "ex %.*s", t2_len, t2);
      (void)snprintf(state->edit_move_inferred_rack,
                     sizeof(state->edit_move_inferred_rack), "%.*s", t2_len,
                     t2);
      sync_player_rack_to_editor(state);
      state->edit_move_score = score_canonical_move(
          state, state->edit_move_canonical,
          state->history[state->edit_history_idx].player_idx,
          state->edit_preview_move);
      if (state->edit_move_score < 0) {
        state->edit_move_valid = false;
      } else {
        state->edit_preview_move_valid = true;
      }
      return;
    }
  }

  // ── Coord-led placement: "8H JUNKY" or "8H" (partial) ────
  if (parse_coord_token(t1, t1_len)) {
    if (t2_len == 0) {
      state->edit_move_kind = TUI_EDIT_MOVE_KIND_PARTIAL;
      // Even with no word yet, build a zero-tile preview Move so
      // the directional cursor can anchor at the typed coord.
      // The arrow's "next square" position is start_row/start_col
      // when tiles_length == 0 — exactly the cell the user is
      // about to type into. build_partial_preview_move requires
      // a word so we do the coord parse inline here.
      {
        Move *m = state->edit_preview_move;
        int pdir = -1;
        int prow = -1;
        int pcol = -1;
        const char c0 = t1[0];
        if (c0 >= '0' && c0 <= '9') {
          pdir = BOARD_HORIZONTAL_DIRECTION;
          int r = 0;
          int k = 0;
          while (k < t1_len && t1[k] >= '0' && t1[k] <= '9') {
            r = r * 10 + (t1[k] - '0');
            k++;
          }
          if (k < t1_len && t1[k] >= 'A' && t1[k] <= 'Z') {
            pcol = t1[k] - 'A';
            prow = r - 1;
          }
        } else if (c0 >= 'A' && c0 <= 'Z') {
          pdir = BOARD_VERTICAL_DIRECTION;
          pcol = c0 - 'A';
          int r = 0;
          int k = 1;
          while (k < t1_len && t1[k] >= '0' && t1[k] <= '9') {
            r = r * 10 + (t1[k] - '0');
            k++;
          }
          prow = r - 1;
        }
        if (pdir >= 0 && prow >= 0 && prow < BOARD_DIM && pcol >= 0 &&
            pcol < BOARD_DIM) {
          move_set_type(m, GAME_EVENT_TILE_PLACEMENT_MOVE);
          move_set_row_start(m, prow);
          move_set_col_start(m, pcol);
          move_set_dir(m, pdir);
          move_set_score(m, int_to_equity(0));
          move_set_tiles_played(m, 0);
          move_set_tiles_length(m, 0);
          state->edit_preview_move_valid = true;
        }
      }
      return;
    }
    // Word token must be all tiles (or "." playthrough).
    if (!tui_tiles_valid(state->ld, t2, t2_len, TUI_TILES_WORD)) {
      state->edit_move_kind = TUI_EDIT_MOVE_KIND_INVALID;
      state->edit_move_valid = false;
      return;
    }
    state->edit_move_kind = TUI_EDIT_MOVE_KIND_PLACEMENT;
    (void)snprintf(state->edit_move_canonical,
                   sizeof(state->edit_move_canonical), "%.*s %.*s", t1_len, t1,
                   t2_len, t2);
    tui_tiles_from_word(state->ld, t2, t2_len, state->edit_move_inferred_rack,
                        sizeof(state->edit_move_inferred_rack));
    sync_player_rack_to_editor(state);
    // Capture the validated Move into edit_preview_move so the
    // board can ghost it as the user types. Only mark
    // edit_preview_move_valid true when the engine actually
    // accepted the play (score >= 0) — partial / off-board /
    // doesn't-cross-center cases still get scored as -1 and
    // shouldn't ghost.
    state->edit_move_score =
        score_canonical_move(state, state->edit_move_canonical,
                             state->history[state->edit_history_idx].player_idx,
                             state->edit_preview_move);
    // Validity now reflects engine acceptance: an opening play
    // that doesn't cross the center, a placement that hangs off
    // the board, or a play that doesn't touch any existing tile
    // all come back as score < 0. Render red until the user
    // grows the play into something legal — but still ghost
    // the typed tiles on the board so the user can see what
    // they've shaped so far.
    if (state->edit_move_score < 0) {
      state->edit_move_valid = false;
      if (build_partial_preview_move(state, t1, t1_len, t2, t2_len,
                                     state->edit_preview_move)) {
        state->edit_preview_move_valid = true;
      }
    } else {
      state->edit_preview_move_valid = true;
      // Re-derive the inferred rack from the VALIDATED move so
      // played-through tiles (already on the board) aren't counted
      // as rack tiles. tui_tiles_from_word above over-counts them;
      // the engine's Move marks them PLAYED_THROUGH_MARKER. Re-sync
      // so the rack panel and bag accounting see the correct tiles.
      infer_rack_from_move(state->edit_preview_move, state->ld,
                           state->edit_move_inferred_rack,
                           sizeof(state->edit_move_inferred_rack));
      sync_player_rack_to_editor(state);
    }
    return;
  }

  // ── Bare word (no coord): "JUNKY" ────────────────────────
  // No mixed digits, no dots, no blanks — case-sensitive
  // uppercase only. The placement-enumeration flow will fan
  // this out across the board on focus-away.
  if (t2_len == 0 && tok_is_all_uppercase(t1, t1_len)) {
    state->edit_move_kind = TUI_EDIT_MOVE_KIND_WORD_ONLY;
    tui_tiles_from_word(state->ld, t1, t1_len, state->edit_move_inferred_rack,
                        sizeof(state->edit_move_inferred_rack));
    sync_player_rack_to_editor(state);
    return;
  }

  // Anything else is malformed.
  state->edit_move_kind = TUI_EDIT_MOVE_KIND_INVALID;
  state->edit_move_valid = false;
  sync_player_rack_to_editor(state);
}

void tui_game_state_parse_edit_buf(TuiGameState *state) {
  if (state == NULL) {
    return;
  }
  // Entering a new move on a turn whose last play the VOID rule
  // refused drops the note about it, and its status-bar notice.
  if (state->edit_history_idx >= 0 &&
      state->edit_history_idx < state->history_count &&
      state->edit_move_len > 0) {
    TuiHistoryEntry *e = &state->history[state->edit_history_idx];
    if (e->void_refused[0] != '\0') {
      e->void_refused[0] = '\0';
      if (strncmp(state->notice_buf, "not valid: ", 11) == 0) {
        state->notice_buf[0] = '\0';
      }
    }
  }
  // Position the engine board at the START of the turn being
  // edited, so score_canonical_move validates against the board
  // the player faced — NOT the post-game board (which already has
  // this turn's tiles, causing self-collisions and red text on a
  // perfectly legal committed move). Cached by turn index so we
  // only replay when switching turns, not on every keystroke.
  // Play-vs-computer edits the live current turn only, and the engine
  // is already positioned there with the real bag-drawn racks. Seeking
  // (which replays committed history and rebuilds racks from text, with
  // no bag draws) would desync the human's rack and the bag — so skip
  // it entirely in that mode. Annotation still seeks so validation sees
  // the board the edited player faced rather than the post-game board.
  if (state->app_mode != TUI_APP_MODE_PLAY_VS_COMPUTER && state->game != NULL &&
      state->edit_history_idx >= 0 &&
      state->engine_positioned_for_turn != state->edit_history_idx) {
    tui_game_state_seek_engine_to_turn(state, state->edit_history_idx);
  }
  parse_edit_move_buffer(state);

  // ── Rack buffer: 1..7 chars of A-Z or ? ──────────────────
  {
    state->edit_rack_valid =
        tui_tile_count(state->edit_rack_buf, state->edit_rack_len) <=
            RACK_SIZE &&
        tui_tiles_valid(state->ld, state->edit_rack_buf, state->edit_rack_len,
                        TUI_TILES_RACK);
  }
  // Live leave preview. The leave is the rack buffer minus the
  // played tiles. We only compute it when both sides are valid
  // and the rack is a superset of the played letters — otherwise
  // the row 1 leave zone keeps its "·" placeholder.
  //
  // When the user hasn't authored the rack (edit_rack_user_modified
  // is false), the rack is logically just the move's inferred
  // letters — so leave is empty by definition. Skip tui_tiles_subtract
  // entirely; otherwise it'd diff the move against a stale
  // edit_rack_buf (still holding the prior move's auto-seed) and
  // surface phantom leave letters in row 1.
  if (!state->edit_rack_user_modified) {
    state->edit_move_leave[0] = '\0';
  } else if ((state->edit_move_kind == TUI_EDIT_MOVE_KIND_PLACEMENT ||
              state->edit_move_kind == TUI_EDIT_MOVE_KIND_EXCHANGE) &&
             state->edit_rack_valid && state->edit_rack_len > 0 &&
             state->edit_move_inferred_rack[0] != '\0') {
    char rack_buf[TUI_RACK_TEXT_MAX];
    (void)snprintf(rack_buf, sizeof(rack_buf), "%.*s", state->edit_rack_len,
                   state->edit_rack_buf);
    char leave_buf[TUI_RACK_TEXT_MAX];
    if (tui_tiles_subtract(state->ld, rack_buf, state->edit_move_inferred_rack,
                           leave_buf, sizeof(leave_buf))) {
      (void)snprintf(state->edit_move_leave, sizeof(state->edit_move_leave),
                     "%s", leave_buf);
    }
  }
  // Re-sync the rack panel: the rack buffer might override the
  // move buffer's inferred letters, so the final state of the
  // player's rack only settles after both have parsed.
  sync_player_rack_to_editor(state);
}

void tui_game_state_reset_game_for_annotation(TuiGameState *state) {
  if (state == NULL || state->game == NULL) {
    return;
  }
  // No seed, no rack draw — the engine lands at the "before
  // move 1" position with an empty board, racks empty, and the
  // full bag intact. The annotator fills each turn's rack in
  // by hand as the live game plays.
  game_reset(state->game);
  // Same per-entry / clock / atomic teardown the normal
  // reset_game does; duplicated here rather than refactored to
  // keep this change scoped.
  for (int idx = 0; idx < state->history_count; idx++) {
    TuiHistoryEntry *entry = &state->history[idx];
    tui_history_entry_release(entry);
  }
  state->history_count = 0;
  state->history_cursor = -1;
  state->seconds_used[0] = 0.0;
  state->seconds_used[1] = 0.0;
  state->time_forfeit_player_idx = -1;
  state->time_penalties_applied = false;
  clock_gettime(CLOCK_MONOTONIC, &state->turn_started);
  atomic_store(&state->sim_results_active, false);
  atomic_store(&state->sim_results_turn_idx, -1);
  atomic_store(&state->endgame_results_active, false);
  atomic_store(&state->endgame_results_turn_idx, -1);
  atomic_store(&state->endgame_initial_spread, 0);
  atomic_store(&state->peg_results_active, false);
  atomic_store(&state->peg_results_turn_idx, -1);
  state->peg_live_meta.valid = false;
  tui_endgame_snapshot_clear(&state->endgame_snapshot);
  if (state->endgame_ctx != NULL) {
    endgame_ctx_clear_transposition_table(state->endgame_ctx);
  }
  // Drop any in-progress board move-entry so a stale anchor doesn't
  // leak into the next game.
  state->board_entry_active = false;
  state->edit_history_idx = -1;
  atomic_fetch_add(&state->render_version, 1);
}

// Build an engine-format move notation from an entry's display
// move_str. Handles:
//   "8H POND"      → "8H POND"          (placement, pass-through)
//   "-ABCD"        → "ex ABCD"          (TUI compact exchange)
//   "ex ABCD"      → "ex ABCD"          (already canonical)
//   "(exch ABCD)"  → "ex ABCD"          (bot-finalized exchange)
//   "pass"         → "pass"
// `out` must be at least `out_cap` bytes; `out_cap` ≥ 8 for "ex"
// to fit even with empty tiles.
static void canonicalize_history_move(const char *display, char *out,
                                      size_t out_cap) {
  if (display == NULL || out_cap == 0) {
    return;
  }
  out[0] = '\0';
  if (display[0] == '\0') {
    return;
  }
  if (strcmp(display, "pass") == 0) {
    (void)snprintf(out, out_cap, "pass");
    return;
  }
  if (display[0] == '-') {
    (void)snprintf(out, out_cap, "ex %s", display + 1);
    return;
  }
  if (strncmp(display, "ex ", 3) == 0) {
    (void)snprintf(out, out_cap, "%s", display);
    return;
  }
  if (strncmp(display, "(exch ", 6) == 0) {
    (void)snprintf(out, out_cap, "ex %s", display + 6);
    char *paren = strchr(out, ')');
    if (paren != NULL) {
      *paren = '\0';
    }
    return;
  }
  // Default: placement notation. Stored moves use the engine's display
  // form, whose parenthesized playthrough tiles its parser rejects, so
  // hand it over with '.' per playthrough tile instead.
  playthrough_parens_to_dots(display, out, out_cap);
}

void tui_history_move_to_engine(const char *display, char *out,
                                size_t out_size) {
  canonicalize_history_move(display, out, out_size);
}

// Drops `entry`'s saved analysis, which was of a position it no longer
// has.
static void clear_entry_analysis(TuiHistoryEntry *entry) {
  memset(&entry->analysis_snapshot, 0, sizeof(entry->analysis_snapshot));
  if (entry->sim_results_saved != NULL) {
    sim_results_destroy(entry->sim_results_saved);
    entry->sim_results_saved = NULL;
  }
  free(entry->endgame_moves_saved);
  entry->endgame_moves_saved = NULL;
  entry->endgame_moves_saved_count = 0;
  free(entry->static_moves_saved);
  entry->static_moves_saved = NULL;
  entry->static_moves_saved_count = 0;
}

// Sets `entry`'s saved position (board, on-turn rack, CGP and bag size)
// to the engine's, the position its turn is played from, and drops its
// analysis if that changes the position. The replay sets racks without
// drawing them, so the engine's bag is too full; the bag size comes from
// loading the CGP into `scratch`, which derives the bag from the board
// and racks.
static void refresh_entry_position(const TuiGameState *state,
                                   TuiHistoryEntry *entry, Game *scratch) {
  char *cgp = game_get_cgp(state->game, true);
  if (cgp == NULL) {
    return;
  }
  if (strcmp(entry->cgp_before, cgp) != 0) {
    clear_entry_analysis(entry);
  }
  (void)snprintf(entry->cgp_before, sizeof(entry->cgp_before), "%s", cgp);
  free(cgp);
  if (entry->board_before != NULL) {
    board_destroy(entry->board_before);
  }
  entry->board_before = board_duplicate(game_get_board(state->game));
  if (entry->rack_before != NULL) {
    rack_destroy(entry->rack_before);
    entry->rack_before = NULL;
  }
  const Rack *rack =
      player_get_rack(game_get_player(state->game, entry->player_idx));
  if (rack_get_total_letters(rack) > 0) {
    entry->rack_before = rack_duplicate(rack);
  }
  ErrorStack *err = error_stack_create();
  game_load_cgp(scratch, entry->cgp_before, err);
  entry->bag_before_known = error_stack_is_empty(err);
  if (entry->bag_before_known) {
    entry->bag_before = tui_position_effective_bag(scratch);
  }
  error_stack_destroy(err);
}

// refresh_entry_position for a turn not played yet, with the rack
// entered so far. On the last turn the engine keeps that rack, so the
// Rack panel, pills and Bag show it, as they do while it is typed.
// Before a later turn, the engine gets the player's leave back, which
// that turn's replay carries on from.
static void refresh_pending_entry_position(const TuiGameState *state,
                                           TuiHistoryEntry *entry,
                                           Game *scratch, bool last_turn) {
  Rack *rack = player_get_rack(game_get_player(state->game, entry->player_idx));
  Rack *leave = rack_duplicate(rack);
  const bool rack_set =
      rack_set_to_string(state->ld, rack, entry->rack_str) > 0;
  if (rack_set) {
    refresh_entry_position(state, entry, scratch);
  }
  if (!rack_set || !last_turn) {
    rack_copy(rack, leave);
  }
  rack_destroy(leave);
}

// Shared replay core. Resets the engine and applies committed
// turns in [0, up_to) (up_to < 0 means "all of history"). When
// record_errors is true, clears every entry's error_str first and
// writes a message onto the first turn that fails to validate,
// then stops; total_after is refreshed on each applied turn. When
// false (the editor "seek" path), no error_str is touched and the
// replay simply stops at the first failure, leaving the engine at
// the position after the last successfully-applied turn — i.e. the
// pre-move board for turn `up_to`.
static void replay_history_prefix(TuiGameState *state, int up_to,
                                  bool record_errors) {
  const int limit = (up_to < 0 || up_to > state->history_count)
                        ? state->history_count
                        : up_to;
  if (record_errors) {
    for (int idx = 0; idx < state->history_count; idx++) {
      state->history[idx].error_str[0] = '\0';
      state->history[idx].phony_main = false;
      state->history[idx].phony_words[0] = '\0';
      state->history[idx].phony_hooks[0] = '\0';
    }
  }
  game_reset(state->game);
  // Cumulative tiles "drawn from the bag" per letter across all
  // turns. Each turn introduces (this turn's rack − the player's
  // previous leave) new tiles; summed, no letter may exceed the
  // distribution count. Catches impossible racks like "ZZZ" when
  // the bag holds a single Z — something validated_moves_create
  // can't see, since we set the rack artificially.
  const int ld_size = ld_get_size(state->ld);
  int drawn[MACHINE_LETTER_MAX_VALUE];
  memset(drawn, 0, sizeof(drawn));
  // An annotated turn's position is saved when the turn opens, before
  // its rack is entered, and an edit to an earlier turn changes it, so
  // each replayed turn refreshes it, including a turn still being
  // entered once it has a rack, so it can be analyzed before its play
  // is. Elsewhere it was saved with both racks as dealt, which the
  // replay doesn't know.
  Game *scratch = record_errors && state->app_mode == TUI_APP_MODE_ANNOTATE
                      ? game_duplicate(state->game)
                      : NULL;
  for (int idx = 0; idx < limit; idx++) {
    TuiHistoryEntry *e = &state->history[idx];
    if (e->pending) {
      if (scratch != NULL && e->rack_str[0] != '\0' &&
          game_get_player_on_turn_index(state->game) == e->player_idx) {
        refresh_pending_entry_position(state, e, scratch,
                                       idx == state->history_count - 1);
      }
      continue;
    }
    // Seed the on-turn player's rack from the entry's rack_str.
    // Empty rack_str leaves the rack empty; the engine will then
    // reject moves whose tiles aren't held, surfacing as
    // "rack missing X" — exactly the validation the annotator
    // wants.
    const Player *player = game_get_player(state->game, e->player_idx);
    if (player == NULL) {
      if (record_errors) {
        (void)snprintf(e->error_str, sizeof(e->error_str),
                       "internal: player_idx %d out of range", e->player_idx);
      }
      break;
    }
    Rack *rack = player_get_rack(player);
    if (rack == NULL) {
      if (record_errors) {
        (void)snprintf(e->error_str, sizeof(e->error_str),
                       "internal: player has no rack");
      }
      break;
    }
    // Snapshot the player's leave (engine rack carried over from
    // their previous turn) BEFORE overwriting with this turn's
    // rack. The newly-drawn tiles this turn = this rack − that
    // leave, per letter.
    int prev_leave[MACHINE_LETTER_MAX_VALUE];
    memset(prev_leave, 0, sizeof(prev_leave));
    for (int ml = 0; ml < ld_size && ml < MAX_ALPHABET_SIZE; ml++) {
      prev_leave[ml] = (int)rack_get_letter(rack, (MachineLetter)ml);
    }
    if (e->rack_str[0] != '\0') {
      rack_set_to_string(state->ld, rack, e->rack_str);
      // The player still holds their previous leave. Some GCGs record
      // only the tiles played, so a rack missing part of the leave is
      // topped up with it; otherwise those tiles would count as drawn
      // again and trip the bag check below. A rack that can't hold the
      // leave as well is left as recorded.
      int missing_total = 0;
      for (int ml = 0; ml < ld_size && ml < MAX_ALPHABET_SIZE; ml++) {
        const int have = (int)rack_get_letter(rack, (MachineLetter)ml);
        if (prev_leave[ml] > have) {
          missing_total += prev_leave[ml] - have;
        }
      }
      if (missing_total > 0 &&
          rack_get_total_letters(rack) + missing_total <= RACK_SIZE) {
        for (int ml = 0; ml < ld_size && ml < MAX_ALPHABET_SIZE; ml++) {
          for (int have = (int)rack_get_letter(rack, (MachineLetter)ml);
               have < prev_leave[ml]; have++) {
            rack_add_letter(rack, (MachineLetter)ml);
          }
        }
      }
    } else {
      rack->dist_size = ld_get_size(state->ld);
      rack_reset(rack);
    }
    // Bag-availability check: add (this rack − prev leave) to the
    // cumulative draw counts and reject if any letter overruns
    // its distribution. Runs before move validation so an
    // impossible rack is reported even if the move notation is
    // otherwise well-formed.
    bool bag_overrun = false;
    char overrun_msg[192];
    int omi = 0;
    for (int ml = 0; ml < ld_size && ml < MAX_ALPHABET_SIZE; ml++) {
      const int have = (int)rack_get_letter(rack, (MachineLetter)ml);
      int newly = have - prev_leave[ml];
      if (newly < 0) {
        newly = 0;
      }
      drawn[ml] += newly;
      if (drawn[ml] > ld_get_dist(state->ld, (MachineLetter)ml)) {
        bag_overrun = true;
        // Accumulate EVERY overrun letter into one message rather
        // than stopping at the first — a single play can exhaust
        // more than one tile (e.g. needs a 2nd Q and a 3rd P).
        if (record_errors && omi < (int)sizeof(overrun_msg) - 1) {
          const char *hl = state->ld->ld_ml_to_hl[ml];
          const char *label =
              (ml == 0 || hl == NULL || hl[0] == '\0') ? "?" : hl;
          const int dist = ld_get_dist(state->ld, (MachineLetter)ml);
          const int w =
              snprintf(overrun_msg + omi, sizeof(overrun_msg) - (size_t)omi,
                       omi == 0 ? "not enough %s's (need %d, have %d)"
                                : "; %s's (need %d, have %d)",
                       label, drawn[ml], dist);
          if (w > 0) {
            omi += w;
            if (omi >= (int)sizeof(overrun_msg)) {
              omi = (int)sizeof(overrun_msg) - 1;
            }
          }
        }
      }
    }
    if (bag_overrun) {
      if (record_errors) {
        (void)snprintf(e->error_str, sizeof(e->error_str), "%s", overrun_msg);
      }
      break;
    }
    if (scratch != NULL &&
        game_get_player_on_turn_index(state->game) == e->player_idx) {
      refresh_entry_position(state, e, scratch);
    }
    // Normalize display notation → engine canonical, validate. A play
    // that was challenged off cost its player the turn and left the
    // board and rack as they were, which is a pass.
    char canonical[64];
    if (e->challenged_off) {
      (void)snprintf(canonical, sizeof(canonical), "pass");
    } else {
      canonicalize_history_move(e->move_str, canonical, sizeof(canonical));
    }
    if (canonical[0] == '\0') {
      if (record_errors) {
        (void)snprintf(e->error_str, sizeof(e->error_str), "no move specified");
      }
      break;
    }
    ErrorStack *err = error_stack_create();
    ValidatedMoves *vms = validated_moves_create(
        state->game, e->player_idx, canonical,
        /*allow_phonies=*/true, /*allow_playthrough=*/true, err);
    bool ok = false;
    const Move *applied_move = NULL;
    if (error_stack_is_empty(err) && vms != NULL &&
        validated_moves_get_number_of_moves(vms) > 0) {
      const Move *mv = validated_moves_get_move(vms, 0);
      if (mv != NULL && equity_to_int(move_get_score(mv)) >= 0) {
        applied_move = mv;
        ok = true;
      }
    }
    if (!ok) {
      if (record_errors) {
        char *err_msg = error_stack_get_string_and_reset(err);
        if (err_msg != NULL && err_msg[0] != '\0') {
          // Trim trailing newline if the engine appended one.
          const size_t L = strlen(err_msg);
          if (L > 0 && err_msg[L - 1] == '\n') {
            err_msg[L - 1] = '\0';
          }
          (void)snprintf(e->error_str, sizeof(e->error_str), "%s", err_msg);
        } else {
          (void)snprintf(e->error_str, sizeof(e->error_str), "invalid move: %s",
                         canonical);
        }
        if (err_msg != NULL) {
          free(err_msg);
        }
      }
      if (vms != NULL) {
        validated_moves_destroy(vms);
      }
      error_stack_destroy(err);
      // Leave the engine state at the position BEFORE this turn —
      // that's the "we got this far successfully" snapshot the
      // annotator wants to see.
      break;
    }
    if (record_errors) {
      (void)tui_game_state_phony_words(
          state, e->player_idx, applied_move, &e->phony_main, e->phony_words,
          sizeof(e->phony_words), e->phony_hooks, sizeof(e->phony_hooks));
    }
    // Move validated successfully. Apply on the engine and tag
    // tile owners for placement moves so the board renderer paints
    // each placed tile in its player's color.
    // An exchange refills the rack from the bag, but the record's next
    // rack for this player says what they actually drew. Keep only the
    // tiles they held on to (this rack minus the exchanged tiles) and
    // return the refill, so the next turn sees the true leave, and
    // count the exchanged tiles as back in the bag.
    int exchange_leave[MAX_ALPHABET_SIZE];
    const bool is_exchange = move_get_type(applied_move) == GAME_EVENT_EXCHANGE;
    if (is_exchange) {
      for (int ml = 0; ml < MAX_ALPHABET_SIZE; ml++) {
        exchange_leave[ml] =
            ml < ld_size ? (int)rack_get_letter(rack, (MachineLetter)ml) : 0;
      }
      for (int tile_idx = 0; tile_idx < move_get_tiles_played(applied_move);
           tile_idx++) {
        const MachineLetter ml = move_get_tile(applied_move, tile_idx);
        if (ml < MAX_ALPHABET_SIZE && exchange_leave[ml] > 0) {
          exchange_leave[ml]--;
        }
        // Exchanged tiles go back in the bag, so they can be drawn again.
        if (ml < MACHINE_LETTER_MAX_VALUE && drawn[ml] > 0) {
          drawn[ml]--;
        }
      }
    }
    play_move_without_drawing_tiles(applied_move, state->game);
    if (is_exchange) {
      Bag *bag = game_get_bag(state->game);
      const int draw_idx =
          game_get_player_draw_index(state->game, e->player_idx);
      // The engine also put the exchanged tiles in the bag. The replay
      // sets racks without drawing them, so the bag never gave those
      // tiles out and has no room for them: take them out again, before
      // the refill goes back in.
      for (int tile_idx = 0; tile_idx < move_get_tiles_played(applied_move);
           tile_idx++) {
        (void)bag_draw_letter(bag, move_get_tile(applied_move, tile_idx),
                              draw_idx);
      }
      for (int ml = 0; ml < ld_size && ml < MAX_ALPHABET_SIZE; ml++) {
        while ((int)rack_get_letter(rack, (MachineLetter)ml) >
               exchange_leave[ml]) {
          rack_take_letter(rack, (MachineLetter)ml);
          bag_add_letter(bag, (MachineLetter)ml, draw_idx);
        }
      }
    }
    if (move_get_type(applied_move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      const int dir = move_get_dir(applied_move);
      int r = move_get_row_start(applied_move);
      int c = move_get_col_start(applied_move);
      const int n_tiles = move_get_tiles_length(applied_move);
      for (int t = 0; t < n_tiles; t++) {
        if (move_get_tile(applied_move, t) != PLAYED_THROUGH_MARKER) {
          board_set_square_owner(game_get_board(state->game), r, c,
                                 e->player_idx);
        }
        if (board_is_dir_vertical(dir)) {
          r++;
        } else {
          c++;
        }
      }
    }
    if (e->challenge_bonus != 0) {
      player_add_to_score(game_get_player(state->game, e->player_idx),
                          int_to_equity(e->challenge_bonus));
    }
    // Refresh total_after with the engine's running score. A
    // challenged-off entry records the total as if the play had stood
    // (score included); its history rows show that and then the
    // corrected total, total_after - score.
    e->total_after = equity_to_int(
        player_get_score(game_get_player(state->game, e->player_idx)));
    if (e->challenged_off) {
      e->total_after += e->score;
    }
    if (vms != NULL) {
      validated_moves_destroy(vms);
    }
    error_stack_destroy(err);
  }
  if (scratch != NULL) {
    game_destroy(scratch);
  }
}

// Appends word `word_idx` of `fw` to `sb` with "*", after ", " when the
// builder isn't empty.
static void add_phony_word(StringBuilder *sb, const LetterDistribution *ld,
                           const FormedWords *fw, int word_idx) {
  if (string_builder_length(sb) > 0) {
    string_builder_add_string(sb, ", ");
  }
  const int word_len = formed_words_get_word_length(fw, word_idx);
  for (int letter_idx = 0; letter_idx < word_len; letter_idx++) {
    string_builder_add_user_visible_letter(
        sb, ld,
        (MachineLetter)formed_words_get_word_letter(fw, word_idx, letter_idx));
  }
  string_builder_add_string(sb, "*");
}

bool tui_game_state_phony_words(const TuiGameState *state, int player_idx,
                                const Move *move, bool *out_main,
                                char *out_words, size_t words_size,
                                char *out_hooks, size_t hooks_size) {
  *out_main = false;
  out_words[0] = '\0';
  out_hooks[0] = '\0';
  if (state->game == NULL || move == NULL ||
      move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return false;
  }
  const Player *player = game_get_player(state->game, player_idx);
  FormedWords *fw = formed_words_create(game_get_board(state->game), move);
  formed_words_populate_validities(player_get_kwg(player), fw,
                                   game_get_variant(state->game) ==
                                       GAME_VARIANT_WORDSMOG);
  const int num_words = formed_words_get_num_words(fw);
  // The main word comes last; a one-tile play's is a single letter, and
  // its real word is the (only) cross-word, first.
  int main_idx = num_words - 1;
  if (main_idx >= 0 && formed_words_get_word_length(fw, main_idx) < 2) {
    main_idx = num_words > 1 ? 0 : -1;
  }
  StringBuilder *all = string_builder_create();
  StringBuilder *hooks = string_builder_create();
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    if (formed_words_get_word_length(fw, word_idx) < 2 ||
        formed_words_get_word_valid(fw, word_idx)) {
      continue;
    }
    add_phony_word(all, state->ld, fw, word_idx);
    if (word_idx == main_idx) {
      *out_main = true;
    } else {
      add_phony_word(hooks, state->ld, fw, word_idx);
    }
  }
  (void)snprintf(out_words, words_size, "%s", string_builder_peek(all));
  (void)snprintf(out_hooks, hooks_size, "%s", string_builder_peek(hooks));
  const bool any = string_builder_length(all) > 0;
  string_builder_destroy(all);
  string_builder_destroy(hooks);
  formed_words_destroy(fw);
  return any;
}

TuiSpoiler tui_history_spoiler(const TuiGameState *state, int idx) {
  const int cursor = state->history_cursor;
  if (!state->hide_spoilers || state->app_mode == TUI_APP_MODE_ANNOTATE ||
      cursor < 0 || cursor >= state->history_count || idx < cursor) {
    return TUI_SPOILER_NONE;
  }
  if (idx > cursor) {
    return TUI_SPOILER_ALL;
  }
  return state->history[idx].pending ? TUI_SPOILER_NONE : TUI_SPOILER_MOVE;
}

int tui_history_visible_count(const TuiGameState *state) {
  const int cursor = state->history_cursor;
  if (tui_history_spoiler(state, cursor + 1) == TUI_SPOILER_ALL) {
    return cursor + 1;
  }
  return state->history_count;
}

const char *tui_game_state_win_pct_missing(const TuiGameState *state) {
  static char message[128];
  if (state->win_pcts != NULL) {
    return NULL;
  }
  (void)snprintf(message, sizeof(message),
                 "no %s win%% table - run ./download_data.sh",
                 state->win_pct_name);
  return message;
}

void tui_game_state_notice(TuiGameState *state, const char *message) {
  (void)snprintf(state->notice_buf, sizeof(state->notice_buf), "%s", message);
  clock_gettime(CLOCK_MONOTONIC, &state->notice_expires_at);
  state->notice_expires_at.tv_sec += 3;
  atomic_fetch_add(&state->render_version, 1);
}

void tui_game_state_revalidate_history(TuiGameState *state) {
  if (state == NULL || state->game == NULL) {
    return;
  }
  replay_history_prefix(state, -1, /*record_errors=*/true);
  // Full replay leaves the engine at the post-last-turn position;
  // mark the editor-seek cache stale so the next parse re-seeks to
  // whatever turn is being edited.
  state->engine_positioned_for_turn = -2;
  atomic_fetch_add(&state->render_version, 1);
}

void tui_game_state_seek_engine_to_turn(TuiGameState *state, int idx) {
  if (state == NULL || state->game == NULL) {
    return;
  }
  // Replay [0, idx) so the engine board reflects the position the
  // player faced at the START of turn idx. Used by the editor so
  // re-validating a committed turn's move doesn't collide with the
  // turn's own tiles (which are otherwise still on the board from
  // the full replay).
  replay_history_prefix(state, idx, /*record_errors=*/false);
  state->engine_positioned_for_turn = idx;
}

void tui_game_state_reset_game(TuiGameState *state, uint64_t seed) {
  if (state == NULL || state->game == NULL) {
    return;
  }
  state->game_review_started = false;
  game_reset(state->game);
  game_seed(state->game, seed);
  draw_starting_racks(state->game);
  // Free per-entry owned state before zeroing the count.
  for (int idx = 0; idx < state->history_count; idx++) {
    TuiHistoryEntry *entry = &state->history[idx];
    tui_history_entry_release(entry);
  }
  state->history_count = 0;
  state->history_cursor = -1;
  state->seconds_used[0] = 0.0;
  state->seconds_used[1] = 0.0;
  state->time_forfeit_player_idx = -1;
  state->time_penalties_applied = false;
  clock_gettime(CLOCK_MONOTONIC, &state->turn_started);
  atomic_store(&state->sim_results_active, false);
  atomic_store(&state->sim_results_turn_idx, -1);
  atomic_store(&state->endgame_results_active, false);
  atomic_store(&state->endgame_results_turn_idx, -1);
  atomic_store(&state->endgame_initial_spread, 0);
  atomic_store(&state->peg_results_active, false);
  atomic_store(&state->peg_results_turn_idx, -1);
  state->peg_live_meta.valid = false;
  tui_endgame_snapshot_clear(&state->endgame_snapshot);
  if (state->endgame_ctx != NULL) {
    endgame_ctx_clear_transposition_table(state->endgame_ctx);
  }
  // Drop any in-progress board move-entry so a stale anchor doesn't
  // leak into the next game.
  state->board_entry_active = false;
  state->edit_history_idx = -1;
  atomic_fetch_add(&state->render_version, 1);
}

void tui_game_state_destroy(TuiGameState *state) {
  if (state == NULL) {
    return;
  }
  if (state->edit_preview_move != NULL) {
    move_destroy(state->edit_preview_move);
    state->edit_preview_move = NULL;
    state->edit_preview_move_valid = false;
  }
  if (state->bot_started) {
    atomic_store(&state->bot_stop, true);
    pthread_join(state->bot_thread, NULL);
    state->bot_started = false;
  }
  // Tear down the analysis-resume worker before its entry-owned
  // sim results / the endgame ctx are freed below.
  if (state->analysis_started) {
    atomic_store(&state->analysis_stop, true);
    pthread_join(state->analysis_thread, NULL);
    state->analysis_started = false;
  }
  if (state->pixel_glyph_cache != NULL) {
    tui_glyph_cache_destroy(state->pixel_glyph_cache);
    state->pixel_glyph_cache = NULL;
  }
  // Free per-entry owned state stashed during gameplay.
  for (int idx = 0; idx < state->history_count; idx++) {
    TuiHistoryEntry *entry = &state->history[idx];
    tui_history_entry_release(entry);
  }
  state->history_count = 0;
  if (state->game != NULL) {
    game_destroy(state->game);
  }
  if (state->board_layout != NULL) {
    board_layout_destroy(state->board_layout);
  }
  if (state->players_data != NULL) {
    players_data_destroy(state->players_data);
  }
  if (state->ld != NULL) {
    ld_destroy(state->ld);
  }
  if (state->glyph_cache != NULL) {
    tui_glyph_cache_destroy(state->glyph_cache);
  }
  if (state->glyph_cache_sub != NULL) {
    tui_glyph_cache_destroy(state->glyph_cache_sub);
  }
  if (state->win_pcts != NULL) {
    win_pct_destroy(state->win_pcts);
  }
  if (state->sim_results != NULL) {
    sim_results_destroy(state->sim_results);
  }
  if (state->endgame_results != NULL) {
    endgame_results_destroy(state->endgame_results);
  }
  if (state->endgame_ctx != NULL) {
    endgame_ctx_destroy(state->endgame_ctx);
  }
  if (state->peg_poll != NULL) {
    peg_poll_destroy(state->peg_poll);
  }
  tui_endgame_snapshot_clear(&state->endgame_snapshot);
  memset(state, 0, sizeof(*state));
}

int tui_position_effective_bag(const struct Game *game) {
  // Mirror peg_solve's own range check: the raw bag holds the real
  // remaining tiles plus the opponent's unknown holdings, so subtract
  // (RACK_SIZE - opp rack tiles) to get the effective bag size.
  const int raw_bag = bag_get_letters(game_get_bag(game));
  const int mover_idx = game_get_player_on_turn_index(game);
  const Rack *opp_rack = player_get_rack(game_get_player(game, 1 - mover_idx));
  const int opp_unknown = RACK_SIZE - (int)rack_get_total_letters(opp_rack);
  return raw_bag - opp_unknown;
}

bool tui_position_in_peg_range(const struct Game *game) {
  if (game == NULL) {
    return false;
  }
  const int effective_bag = tui_position_effective_bag(game);
  return effective_bag >= PEG_MIN_BAG && effective_bag <= PEG_MAX_BAG;
}

void tui_endgame_snapshot_clear(TuiEndgameSnapshot *snap) {
  if (snap == NULL) {
    return;
  }
  if (snap->board != NULL) {
    board_destroy(snap->board);
    snap->board = NULL;
  }
  if (snap->solve_rack != NULL) {
    rack_destroy(snap->solve_rack);
    snap->solve_rack = NULL;
  }
  if (snap->moves != NULL) {
    for (int i = 0; i < snap->num_entries; i++) {
      if (snap->moves[i] != NULL) {
        move_destroy(snap->moves[i]);
      }
    }
    free(snap->moves);
    snap->moves = NULL;
  }
  if (snap->values != NULL) {
    free(snap->values);
    snap->values = NULL;
  }
  snap->num_entries = 0;
  snap->initial_spread = 0;
  snap->depth = 0;
  snap->solving_player = 0;
  snap->valid = false;
}

const char *tui_game_state_branch_reason(const TuiGameState *state, int idx) {
  if (idx < 0 || idx >= state->history_count) {
    return "Select a turn in History to carry on from.";
  }
  const TuiHistoryEntry *entry = &state->history[idx];
  if (entry->pending || entry->kind != TUI_HISTORY_ENTRY_MOVE) {
    return "Select a played turn in History to carry on from.";
  }
  if (entry->cgp_before[0] == '\0') {
    return "This turn has no saved position to carry on from.";
  }
  return NULL;
}

// Writes `cgp` (on-turn player's rack and score first) into `out` with
// the racks and scores in player order: swapped when player 2 is on
// turn. Returns false when it doesn't have the fields to swap.
static bool cgp_in_player_order(const char *cgp, int on_turn_idx, char *out,
                                size_t out_size) {
  if (on_turn_idx == 0) {
    (void)snprintf(out, out_size, "%s", cgp);
    return true;
  }
  // Fields: board, racks "A/B", scores "a/b", then the rest.
  const char *racks = strchr(cgp, ' ');
  const char *scores = racks != NULL ? strchr(racks + 1, ' ') : NULL;
  const char *rest = scores != NULL ? strchr(scores + 1, ' ') : NULL;
  if (racks == NULL || scores == NULL) {
    return false;
  }
  const char *rest_or_end = rest != NULL ? rest : cgp + strlen(cgp);
  const char *rack_slash = memchr(racks + 1, '/', (size_t)(scores - racks - 1));
  const char *score_slash =
      memchr(scores + 1, '/', (size_t)(rest_or_end - scores - 1));
  if (rack_slash == NULL || score_slash == NULL) {
    return false;
  }
  (void)snprintf(out, out_size, "%.*s %.*s/%.*s %.*s/%.*s%s",
                 (int)(racks - cgp), cgp, (int)(scores - rack_slash - 1),
                 rack_slash + 1, (int)(rack_slash - racks - 1), racks + 1,
                 (int)(rest_or_end - score_slash - 1), score_slash + 1,
                 (int)(score_slash - scores - 1), scores + 1, rest_or_end);
  return true;
}

bool tui_game_state_branch_at(TuiGameState *state, int idx) {
  if (tui_game_state_branch_reason(state, idx) != NULL) {
    return false;
  }
  const TuiHistoryEntry *entry = &state->history[idx];
  const int on_turn_idx = entry->player_idx;
  char cgp[sizeof(entry->cgp_before) + 8];
  if (!cgp_in_player_order(entry->cgp_before, on_turn_idx, cgp, sizeof(cgp))) {
    return false;
  }
  Game *game = game_duplicate(state->game);
  ErrorStack *err = error_stack_create();
  game_load_cgp(game, cgp, err);
  const bool loaded = error_stack_is_empty(err);
  error_stack_destroy(err);
  if (!loaded) {
    game_destroy(game);
    return false;
  }
  game_set_player_on_turn_index(game, on_turn_idx);
  // A record may give only the on-turn rack (a loaded GCG has no
  // opponent racks); deal the rest from the bag.
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    draw_to_full_rack(game, player_idx);
  }
  // Keep each placed tile's player color.
  if (entry->board_before != NULL) {
    Board *board = game_get_board(game);
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        board_set_square_owner(
            board, row, col,
            board_get_square_owner(entry->board_before, row, col));
      }
    }
  }
  game_destroy(state->game);
  state->game = game;
  // Clocks as they stood when the turn began; a record without them
  // starts both players on a full clock.
  const int per_side = state->time_per_side_seconds;
  const bool has_clocks = per_side > 0 && entry->clock_at_start > 0;
  state->seconds_used[on_turn_idx] =
      has_clocks ? per_side - entry->clock_at_start : 0.0;
  state->seconds_used[1 - on_turn_idx] =
      has_clocks ? per_side - entry->opp_clock_at_start : 0.0;
  clock_gettime(CLOCK_MONOTONIC, &state->turn_started);
  for (int drop_idx = idx; drop_idx < state->history_count; drop_idx++) {
    tui_history_entry_release(&state->history[drop_idx]);
  }
  state->history_count = idx;
  state->history_cursor = -1;
  state->time_forfeit_player_idx = -1;
  state->time_penalties_applied = false;
  atomic_store(&state->sim_results_active, false);
  atomic_store(&state->sim_results_turn_idx, -1);
  atomic_store(&state->endgame_results_active, false);
  atomic_store(&state->endgame_results_turn_idx, -1);
  atomic_store(&state->endgame_initial_spread, 0);
  atomic_store(&state->peg_results_active, false);
  atomic_store(&state->peg_results_turn_idx, -1);
  state->peg_live_meta.valid = false;
  tui_endgame_snapshot_clear(&state->endgame_snapshot);
  if (state->endgame_ctx != NULL) {
    endgame_ctx_clear_transposition_table(state->endgame_ctx);
  }
  state->board_entry_active = false;
  state->edit_history_idx = -1;
  state->game_review_started = false;
  atomic_fetch_add(&state->render_version, 1);
  return true;
}

void tui_history_entry_release(TuiHistoryEntry *entry) {
  if (entry->board_before != NULL) {
    board_destroy(entry->board_before);
    entry->board_before = NULL;
  }
  if (entry->rack_before != NULL) {
    rack_destroy(entry->rack_before);
    entry->rack_before = NULL;
  }
  if (entry->opp_rack_before != NULL) {
    rack_destroy(entry->opp_rack_before);
    entry->opp_rack_before = NULL;
  }
  if (entry->sim_results_saved != NULL) {
    sim_results_destroy(entry->sim_results_saved);
    entry->sim_results_saved = NULL;
  }
  if (entry->endgame_moves_saved != NULL) {
    free(entry->endgame_moves_saved);
    entry->endgame_moves_saved = NULL;
    entry->endgame_moves_saved_count = 0;
  }
  if (entry->loaded_move != NULL) {
    free(entry->loaded_move);
    entry->loaded_move = NULL;
  }
  if (entry->static_moves_saved != NULL) {
    free(entry->static_moves_saved);
    entry->static_moves_saved = NULL;
    entry->static_moves_saved_count = 0;
  }
  if (entry->inference != NULL) {
    inference_results_destroy(entry->inference);
    entry->inference = NULL;
  }
  entry->inference_summary.valid = false;
  if (entry->other_analysis_snapshot != NULL) {
    free(entry->other_analysis_snapshot);
    entry->other_analysis_snapshot = NULL;
  }
  if (entry->other_sim_results_saved != NULL) {
    sim_results_destroy(entry->other_sim_results_saved);
    entry->other_sim_results_saved = NULL;
  }
  entry->analysis_inferred = false;
}

bool tui_sim_inference_on(const TuiGameState *state) {
  return state->infer && state->sim_inference;
}

// Swaps two snapshots through a small buffer: each is too large to copy
// through the stack whole.
static void swap_analysis_snapshots(TuiAnalysisSnapshot *first,
                                    TuiAnalysisSnapshot *second) {
  unsigned char buffer[4096];
  unsigned char *first_bytes = (unsigned char *)first;
  unsigned char *second_bytes = (unsigned char *)second;
  size_t offset = 0;
  while (offset < sizeof(TuiAnalysisSnapshot)) {
    const size_t remaining = sizeof(TuiAnalysisSnapshot) - offset;
    const size_t chunk =
        remaining < sizeof(buffer) ? remaining : sizeof(buffer);
    memcpy(buffer, first_bytes + offset, chunk);
    memcpy(first_bytes + offset, second_bytes + offset, chunk);
    memcpy(second_bytes + offset, buffer, chunk);
    offset += chunk;
  }
}

void tui_history_entry_show_inference_variant(TuiHistoryEntry *entry,
                                              bool inferred) {
  if (entry->inference == NULL || entry->analysis_inferred == inferred) {
    return;
  }
  entry->analysis_inferred = inferred;
  const bool shown_is_sim =
      entry->analysis_snapshot.valid && entry->analysis_snapshot.is_sim;
  const bool other_is_sim = entry->other_analysis_snapshot != NULL &&
                            entry->other_analysis_snapshot->valid &&
                            entry->other_analysis_snapshot->is_sim;
  // Only sims come in the two variants; anything else on show (a
  // kibitz ranking, say) stays put unless a sim of the other variant
  // is waiting to take its place.
  if (!shown_is_sim && !other_is_sim) {
    return;
  }
  if (entry->other_analysis_snapshot == NULL) {
    entry->other_analysis_snapshot =
        calloc(1, sizeof(*entry->other_analysis_snapshot));
    if (entry->other_analysis_snapshot == NULL) {
      return;
    }
  }
  swap_analysis_snapshots(&entry->analysis_snapshot,
                          entry->other_analysis_snapshot);
  SimResults *shown_results = entry->sim_results_saved;
  entry->sim_results_saved = entry->other_sim_results_saved;
  entry->other_sim_results_saved = shown_results;
}

void tui_game_state_show_inference_variants(TuiGameState *state, int skip_idx) {
  const bool inferred = tui_sim_inference_on(state);
  for (int entry_idx = 0; entry_idx < state->history_count; entry_idx++) {
    if (entry_idx == skip_idx || state->history[entry_idx].pending) {
      continue;
    }
    tui_history_entry_show_inference_variant(&state->history[entry_idx],
                                             inferred);
  }
}

void tui_history_entry_attach_inference(const TuiGameState *state,
                                        TuiHistoryEntry *entry,
                                        InferenceResults *inference,
                                        const TuiInferenceSummary *summary) {
  if (entry->inference != NULL) {
    inference_results_destroy(entry->inference);
  }
  entry->inference = inference;
  entry->inference_summary = *summary;
  // Whatever the turn already shows was simmed without it.
  entry->analysis_inferred = false;
  if (!entry->pending) {
    tui_history_entry_show_inference_variant(entry,
                                             tui_sim_inference_on(state));
  }
}
