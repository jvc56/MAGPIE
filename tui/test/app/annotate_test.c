// Tests for entering a game in annotation mode: an exchange or a pass
// committed with Enter is played into the game, and the editor moves on to
// the next player's turn, as after a placement. Drives the History cell
// editor the way the keyboard does.
//
// Also tests that the game state plays with the lexicon's pre-endgame
// adjustments and PAT weights: a kibitz of a late position has the table's
// amounts in its equities, and a kibitz of a mid-game position has PAT's.
// A kibitz's rows say what each of the two put into a play's equity.
//
// Also tests the inference of the opponent's tiles from their last move.
// On a turn of a loaded game it is made with the leaves' temperature table
// where the data has one, and its summary has how much the move told it and
// each letter's chance of having been kept. The opening play is inferred
// like any other. After an exchange the summary
// also has the tiles thrown back. Its account of the bag the player on turn
// draws from is the bag a simulation's rollouts are dealt. A turn without an
// inference has the bag's row all the same, from the tiles unseen.
// A new game state opens the Console with the data files it loaded, and
// "/infer" writes a turn's inference to it.
//
// Run from the repository root (reads data/ and testdata/).
// Build and run: make magpie_tui_app_test && ./bin/magpie_tui_app_test

#include "../../../src/def/equity_defs.h"
#include "../../../src/def/game_history_defs.h"
#include "../../../src/def/letter_distribution_defs.h"
#include "../../../src/def/move_defs.h"
#include "../../../src/def/rack_defs.h"
#include "../../../src/def/thread_control_defs.h"
#include "../../../src/ent/alias_method.h"
#include "../../../src/ent/bag.h"
#include "../../../src/ent/data_filepaths.h"
#include "../../../src/ent/equity.h"
#include "../../../src/ent/game.h"
#include "../../../src/ent/inference_args.h"
#include "../../../src/ent/inference_results.h"
#include "../../../src/ent/inference_temperatures.h"
#include "../../../src/ent/klv.h"
#include "../../../src/ent/letter_distribution.h"
#include "../../../src/ent/move.h"
#include "../../../src/ent/pat.h"
#include "../../../src/ent/peg_adjust.h"
#include "../../../src/ent/player.h"
#include "../../../src/ent/players_data.h"
#include "../../../src/ent/rack.h"
#include "../../../src/ent/thread_control.h"
#include "../../../src/ent/xoshiro.h"
#include "../../../src/impl/cgp.h"
#include "../../../src/impl/gameplay.h"
#include "../../../src/impl/inference.h"
#include "../../../src/impl/move_gen.h"
#include "../../../src/util/io_util.h"
#include "../../analysis_rows.h"
#include "../../bot_worker.h"
#include "../../console.h"
#include "../../console_infer.h"
#include "../../game_state.h"
#include "../../input_cell_editor.h"
#include "../../input_game.h"
#include "../../input_load.h"
#include "../../tui_ui_state.h"
#include "../../tui_ui_types.h"
#include "../../turn_inference.h"
#include <math.h>
#include <notcurses/notcurses.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
  TEST_SEED = 7,
  // The tiles in the bag of LATE_POSITION_CGP.
  LATE_POSITION_BAG = 2,
  // More than the plays of any position here: a list this long holds them
  // all.
  ALL_PLAYS_CAPACITY = 4096,
  // An inference is waited for in polls this many milliseconds apart, up to
  // this many of them.
  INFERENCE_POLL_MS = 20,
  INFERENCE_MAX_POLLS = 6000,
  // More letters than an inference summary lists on either side.
  SUMMARY_LETTERS_CAPACITY = 8,
  // The tiles in the bag of LATE_EXCHANGE_POSITION_CGP, and the tiles its
  // player on turn exchanged.
  LATE_EXCHANGE_BAG = 7,
  LATE_EXCHANGE_TILES = 3,
  // Racks dealt to compare a summary's bag with the bags they leave.
  DEALT_RACKS = 40000,
  // The English distribution: its tiles, how many are vowels, and their
  // total face value. FIRST_RACK_POINTS is the face value of the rack
  // test_bag_summaries takes from them, two Es, two Ss and the Z beside
  // the blanks.
  ENGLISH_TILES = 100,
  ENGLISH_VOWELS = 42,
  ENGLISH_POINTS = 187,
  FIRST_RACK_POINTS = 14,
  // An inference with a temperature admits every rack: a margin in points
  // that no play's equity exceeds.
  UNLIMITED_MARGIN = 10000,
  // The temperature in points of the inferences made here directly.
  DIRECT_INFERENCE_TEMPERATURE = 3,
};

// The letters of the tiles test_inference_tiles_letters makes up, named for
// what its inference does to each one's chance of being among them.
enum {
  SUMMARY_LETTER_MUCH_MORE = 1,
  SUMMARY_LETTER_MORE,
  SUMMARY_LETTER_HARDLY_MORE,
  SUMMARY_LETTER_RARE_TRIPLED,
  SUMMARY_LETTER_RULED_OUT,
  SUMMARY_LETTER_LESS,
  SUMMARY_LETTER_UNMOVED,
  SUMMARY_LETTERS_END,
};

// A CSW24 game, from the repository root.
static const char *const SAMPLE_GAME_PATH =
    "testdata/gcgs/success_long_game.gcg";

// A game, from the repository root, that opens with 8F YGOE for 16 from
// EEGORSY: an opening play that keeps tiles, from a rack recorded whole.
static const char *const OPENING_PLAY_GAME_PATH =
    "testdata/gcgs/exchange_with_seven_in_bag.gcg";

// A CSW24 position with two tiles in the bag, given as a turn of an
// annotated or loaded game is saved: with the rack of the player on turn
// and nothing of the opponent's, whose seven tiles the engine then counts
// in its bag.
static const char *const LATE_POSITION_CGP =
    "15/13T1/12DEW/FE5NARGHILE/OR11E1/OK11s1/T4NU5BA1/R5HM1ROPILY/"
    "AIYEE2EWE2ZE1/1FUNDING1Q5/9U5/2OVERLADE1GOV1/7MASTIX2/1BOrICUA1T5/"
    "7SISSOO2 AIJNNPT/ 476/394 0";

// A CSW24 position from the middle of a game, given the same way.
static const char *const MID_POSITION_CGP =
    "15/15/10T4/10AD3/10MO3/5ZEK2EW3/6MITT1N3/7DOWLY3/8POI4/3ALBUGoS5/15/15/"
    "15/15/15 CGILLRS/ 98/167 0";

// A CSW24 position with eight tiles in the bag, given the same way: the
// table has an amount for some of its tile placements and none for others.
static const char *const BAG_OF_EIGHT_POSITION_CGP =
    "FOAM11/1PRICK6V2/5E6I2/3GUY6C1J/2QAT7A1A/3BEVY1DENARII/6EGO3A1L/"
    "5WHUPS2T1O/9T2E1R/G2WOX3E5/A3DINNLES4/ZATI5L5/I1INTHRONE5/E8D5/R14 "
    "EEOOTUU/ 377/405 0";

// A CSW24 position with an empty bag, given the same way: the six tiles
// not seen are the opponent's rack.
static const char *const EMPTY_BAG_POSITION_CGP =
    "7F3QINS/7E3E2H/6ORBITED1O/3JAMBU2OM2R/1ROATE1L2FAV1T/GI5ED1T1OPE/"
    "OD6R3WEN/EL5RUNTY2S/1E6N2U3/1Y5AKA1C3/ES1VAgUIsH1C3/X2I7A3/I2G11/"
    "LOOING9/E2A11 ADLRSTZ/ 451/296 0";

// A CSW24 position with seven tiles in the bag, from a game between two
// static players, with both racks: the player on turn then exchanged three
// tiles (G, M and Q).
static const char *const LATE_EXCHANGE_POSITION_CGP =
    "15/15/15/11V1R1/10XU1I1/6C2VUGHS1/1C3JO1U2H1OP/ZA3ALONELY1TO/"
    "AB3NY1E1O2T1/Pi3N2D1U2O1/1N2SI2I1I4/1E1AWE1ST1EF3/1TABID1WE2EA2/"
    "2F1L2AD2GI2/ARTEL2N4ARK DGIMMQ?/EEEIORS 367/368 0";

// How far a row's shown equity may be from the equity it shows.
static const double SHOWN_TOLERANCE = 1e-9;

// How far a letter's expected count in a summary's bag may be from its mean
// count in the bags DEALT_RACKS racks leave: several standard errors of that
// mean.
static const double BAG_COUNT_TOLERANCE = 0.03;

static int failures = 0;

static void check(bool ok, const char *what) {
  if (!ok) {
    (void)fprintf(stderr, "FAIL: %s\n", what);
    failures++;
  }
}

static void check_int(int got, int want, const char *what) {
  if (got != want) {
    (void)fprintf(stderr, "FAIL: %s: got %d, want %d\n", what, got, want);
    failures++;
  }
}

static void check_str(const char *got, const char *want, const char *what) {
  if (strcmp(got, want) != 0) {
    (void)fprintf(stderr, "FAIL: %s: got \"%s\", want \"%s\"\n", what, got,
                  want);
    failures++;
  }
}

// The engine's bag holds no more tiles than the distribution has.
static void check_bag_fits(const TuiGameState *state, const char *what) {
  const int in_bag = bag_get_letters(game_get_bag(state->game));
  const int total = ld_get_total_tiles(state->ld);
  if (in_bag > total) {
    (void)fprintf(stderr, "FAIL: %s: %d tiles in a bag of %d\n", what, in_bag,
                  total);
    failures++;
  }
}

static void press(TuiGameState *state, uint32_t key) {
  ncinput input;
  memset(&input, 0, sizeof(input));
  input.id = key;
  if (key < 0x80) {
    input.utf8[0] = (char)key;
  }
  (void)tui_input_cell_editor(state, key, input);
}

static void type_text(TuiGameState *state, const char *text) {
  for (const char *ch = text; *ch != '\0'; ch++) {
    press(state, (uint32_t)(unsigned char)*ch);
  }
}

// Starts annotating a new game the way Play setup does: one pending turn
// for the first player, with the editor open on its move.
static void start_annotation(TuiGameState *state) {
  state->app_mode = TUI_APP_MODE_ANNOTATE;
  tui_game_state_reset_game_for_annotation(state);
  tui_bot_worker_append_pending_history(state, 0, NULL,
                                        state->time_per_side_seconds);
  state->edit_history_idx = 0;
  state->edit_field = TUI_EDIT_FIELD_MOVE;
  state->edit_move_buf[0] = '\0';
  state->edit_move_len = 0;
  state->edit_move_cursor = 0;
  state->edit_rack_buf[0] = '\0';
  state->edit_rack_len = 0;
  state->edit_rack_cursor = 0;
  state->edit_rack_user_modified = false;
  tui_game_state_parse_edit_buf(state);
  state->focused_panel = TUI_FOCUS_HISTORY;
  state->history_cursor = 0;
}

static void test_exchange_then_pass(TuiGameState *state) {
  start_annotation(state);

  // Turn 1: the first player exchanges CCDLV from ECCDLSV, keeping ES.
  type_text(state, "-CCDLV");
  press(state, NCKEY_ENTER);
  type_text(state, "ES");
  press(state, NCKEY_ENTER);
  check_int(state->history_count, 2, "exchange appends turn 2");
  check(!state->history[0].pending, "exchange turn is committed");
  check_str(state->history[0].error_str, "", "exchange turn error");
  check(state->history[0].cgp_before[0] != '\0',
        "exchange turn has a position to analyze");
  check_int(state->history[1].player_idx, 1, "turn 2 player");
  check(state->history[1].pending, "turn 2 waits for entry");
  check_int(state->edit_history_idx, 1, "editor moves to turn 2");
  check_int(state->history_cursor, 1, "History cursor moves to turn 2");
  const Rack *exchanger_rack = player_get_rack(game_get_player(state->game, 0));
  check_int(rack_get_total_letters(exchanger_rack), 2,
            "exchanger keeps only the leave");
  const char *reason =
      tui_analysis_unavailable_reason(state, 0, TUI_ANALYSIS_SIM);
  check(reason == NULL ||
            strcmp(reason, "this turn has no position to analyze") != 0,
        "exchange turn can be simmed");
  check_bag_fits(state, "bag after the first player's exchange");

  // Turn 2: the second player, whose rack wasn't entered, passes.
  type_text(state, "pass");
  press(state, NCKEY_ENTER);
  press(state, NCKEY_ENTER);
  check_int(state->history_count, 3, "pass appends turn 3");
  check(!state->history[1].pending, "pass turn is committed");
  check_str(state->history[1].error_str, "", "pass turn error");
  check_int(state->history[2].player_idx, 0, "turn 3 player");
  check_int(state->edit_history_idx, 2, "editor moves to turn 3");
  check_str(state->edit_rack_buf, "ES",
            "turn 3 starts from the exchanger's leave");
}

// The second player draws from the other end of the bag, and exchanged
// tiles go back in at the exchanger's end.
static void test_second_player_exchange(TuiGameState *state) {
  start_annotation(state);
  type_text(state, "pass");
  press(state, NCKEY_ENTER);
  press(state, NCKEY_ENTER);
  type_text(state, "-CCDLV");
  press(state, NCKEY_ENTER);
  type_text(state, "ES");
  press(state, NCKEY_ENTER);
  check_int(state->history_count, 3, "second player's exchange appends turn 3");
  check_int(state->history[1].player_idx, 1, "the exchanger is player 2");
  check(!state->history[1].pending, "second player's exchange is committed");
  check_str(state->history[1].error_str, "", "second player's exchange error");
  check_bag_fits(state, "bag after the second player's exchange");
}

// A placed turn's saved position, which /sim starts from, holds the rack
// entered after the turn opened.
static void test_placement_position_has_rack(TuiGameState *state) {
  start_annotation(state);
  type_text(state, "8D GRAZE");
  press(state, NCKEY_ENTER);
  // The rack starts with the tiles played; add the leave.
  check_str(state->edit_rack_buf, "AEGRZ", "rack starts with the tiles played");
  type_text(state, "OT");
  press(state, NCKEY_ENTER);
  check_int(state->history_count, 2, "placement appends turn 2");
  const TuiHistoryEntry *entry = &state->history[0];
  check(strstr(entry->cgp_before, " AEGORTZ/") != NULL,
        "placement turn's position has its rack");
  check(entry->rack_before != NULL &&
            rack_get_total_letters(entry->rack_before) == 7,
        "placement turn shows its rack");
  check(entry->bag_before_known, "placement turn's bag is known");
  check_int(entry->bag_before, 86, "placement turn's bag");
}

// A turn with only its rack entered can be kibitzed and simmed before
// its play is entered.
static void test_rack_only_turn_can_be_analyzed(TuiGameState *state) {
  start_annotation(state);
  check_str(tui_analysis_unavailable_reason(state, 0, TUI_ANALYSIS_KIBITZ),
            "enter this turn's rack first", "kibitz before the rack");
  press(state, NCKEY_ENTER);
  type_text(state, "AEOGRTZ");
  press(state, NCKEY_ENTER);
  const TuiHistoryEntry *entry = &state->history[0];
  check(entry->pending, "rack-only turn stays open");
  check(strstr(entry->cgp_before, " AEGORTZ/") != NULL,
        "rack-only turn's position has its rack");
  check_int(
      rack_get_total_letters(player_get_rack(game_get_player(state->game, 0))),
      7, "Rack panel shows the rack entered");
  const char *sim_reason =
      tui_analysis_unavailable_reason(state, 0, TUI_ANALYSIS_SIM);
  check(sim_reason == NULL, "rack-only turn can be simmed");
  check(tui_analysis_kibitz(state, 0), "rack-only turn is kibitzed");
  check(entry->analysis_snapshot.num_rows > 1, "kibitz ranks several plays");

  state->history_cursor = 0;
  populate_frame_analysis_rows(state);
  check(state->last_rendered_analysis_row_count > 1,
        "the Plays panel shows the kibitz");

  // Choosing the top play enters it as the turn's play.
  char top_play[sizeof(state->last_rendered_analysis_rows[0].move)];
  (void)snprintf(top_play, sizeof(top_play), "%s",
                 state->last_rendered_analysis_rows[0].move);
  check(tui_cell_editor_enter_play(state, 0, top_play),
        "the chosen play is entered");
  check(!entry->pending, "the turn is committed");
  check_str(entry->error_str, "", "the chosen play's error");
  check_int(state->history_count, 2, "the chosen play appends turn 2");
  check_int(state->edit_history_idx, 1, "editor moves to turn 2");
  check(entry->analysis_snapshot.num_rows > 1, "the turn keeps its kibitz");
}

// An exchange chosen from the analysis, which shows it as "(exch ...)",
// is entered as typed exchanges are.
static void test_chosen_exchange_is_entered(TuiGameState *state) {
  start_annotation(state);
  press(state, NCKEY_ENTER);
  type_text(state, "ECCDLSV");
  press(state, NCKEY_ENTER);
  check(tui_cell_editor_enter_play(state, 0, "(exch CCDLV)"),
        "the chosen exchange is entered");
  check_str(state->history[0].move_str, "-CCDLV", "the chosen exchange");
  check_str(state->history[0].error_str, "", "the chosen exchange's error");
  check_int(state->history_count, 2, "the chosen exchange appends turn 2");
}

// Whether the game state's data has the pre-endgame adjustments named
// `table_name`, by the lookup the engine loads a table with. Data fetched
// before the tables were added to it has none.
static bool data_has_peg_adjust(const TuiGameState *state,
                                const char *table_name) {
  ErrorStack *error_stack = error_stack_create();
  char *file_name = data_filepaths_get_readable_filename(
      state->data_paths, table_name, DATA_FILEPATH_TYPE_PEG_ADJUST,
      error_stack);
  const bool has_table = file_name != NULL;
  free(file_name);
  error_stack_destroy(error_stack);
  return has_table;
}

// The game state plays with its lexicon's own pre-endgame adjustments,
// named `table_name`: the table the command line program plays with by
// default. A lexicon whose data has no such table is played without one.
static void test_lexicon_peg_adjust_is_loaded(const TuiGameState *state,
                                              const char *table_name) {
  if (!data_has_peg_adjust(state, table_name)) {
    (void)printf("annotate: the data has no %s: checking that the game is "
                 "played without a table\n",
                 table_name);
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      check(players_data_get_peg_adjust(state->players_data, player_idx) ==
                NULL,
            "data without the table gives no player one");
      check(player_get_peg_adjust(game_get_player(state->game, player_idx)) ==
                NULL,
            "the game's players play without a table");
    }
    return;
  }
  const PegAdjust *table = players_data_get_peg_adjust(state->players_data, 0);
  check(table != NULL, "the lexicon's pre-endgame adjustments are loaded");
  if (table == NULL) {
    return;
  }
  check_str(peg_adjust_get_name(table), table_name, "the table's name");
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    check(players_data_get_peg_adjust(state->players_data, player_idx) == table,
          "both players have the one table");
    check(player_get_peg_adjust(game_get_player(state->game, player_idx)) ==
              table,
          "the game's players play with the table");
  }
}

// The game state plays with its lexicon's own PAT weights, named
// `pat_name`: the weights the command line program plays with by default.
static void test_lexicon_pat_is_loaded(const TuiGameState *state,
                                       const char *pat_name) {
  const PATWeights *pat = players_data_get_pat(state->players_data, 0);
  check(pat != NULL, "the lexicon's PAT weights are loaded");
  if (pat == NULL) {
    return;
  }
  check_str(pat_get_name(pat), pat_name, "the PAT weights' name");
  // Weights with a utility correction need its tables, which are built
  // when the weights are prepared.
  check(pat->utility_adjust <= 0.0 || pat->utility_table != NULL,
        "the PAT weights' utility correction is prepared");
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    check(players_data_get_pat(state->players_data, player_idx) == pat,
          "both players have the one PAT weights");
    check(player_get_pat(game_get_player(state->game, player_idx)) == pat,
          "the game's players play with the PAT weights");
  }
}

// A game state of another lexicon, as a change of lexicon starts one, plays
// with that lexicon's table and PAT weights.
static void test_other_lexicon_has_its_data(void) {
  TuiGameState *state = calloc(1, sizeof(*state));
  if (state == NULL) {
    check(false, "memory for a second game state");
    return;
  }
  char error_message[256];
  if (tui_game_state_init("NWL23", TEST_SEED, false, state, error_message,
                          sizeof(error_message))) {
    test_lexicon_peg_adjust_is_loaded(state, "NWL23_pegadjust");
    test_lexicon_pat_is_loaded(state, "NWL23");
    tui_game_state_destroy(state);
  } else {
    (void)fprintf(stderr, "FAIL: could not start an NWL23 game: %s\n",
                  error_message);
    failures++;
  }
  free(state);
}

// Opens `cgp` the way Load position does, in annotation mode, where the
// turn a position opens with can be analyzed before its play is entered.
static void load_position(TuiGameState *state, const char *cgp) {
  TuiUiState *ui = calloc(1, sizeof(*ui));
  if (ui == NULL) {
    check(false, "memory for the Load position text");
    return;
  }
  state->app_mode = TUI_APP_MODE_ANNOTATE;
  ui->modal = TUI_MODAL_LOAD_POSITION;
  (void)snprintf(ui->load_position_buf, sizeof(ui->load_position_buf), "%s",
                 cgp);
  ui->load_position_len = (int)strlen(ui->load_position_buf);
  ui->load_position_dirty = true;
  tui_load_position_live_parse(state, ui);
  check(ui->load_position_parse_ok, "the position loads");
  free(ui);
}

// Finds `move` in `plays`, every play of its position, and sets `*equity`
// to the equity it has there.
static bool find_play_equity(const MoveList *plays, const Move *move,
                             Equity *equity) {
  const int number_of_plays = move_list_get_count(plays);
  for (int play_idx = 0; play_idx < number_of_plays; play_idx++) {
    const Move *play = move_list_get_move(plays, play_idx);
    if (compare_moves_without_equity(play, move, true) == -1) {
      *equity = move_get_equity(play);
      return true;
    }
  }
  return false;
}

// Opens `cgp` and kibitzes its turn. Returns the turn, or NULL when it has
// no kibitz with a move for each row, which is then reported.
static const TuiHistoryEntry *kibitz_position(TuiGameState *state,
                                              const char *cgp) {
  load_position(state, cgp);
  check_int(state->history_count, 1, "the position opens one turn");
  if (state->history_count != 1) {
    return NULL;
  }
  const TuiHistoryEntry *entry = &state->history[0];
  check(tui_analysis_kibitz(state, 0), "the position is kibitzed");
  const TuiAnalysisSnapshot *snap = &entry->analysis_snapshot;
  check(snap->valid && snap->is_static, "the turn has its kibitz");
  check(snap->num_rows > 1, "the kibitz ranks several plays");
  check_int(entry->static_moves_saved_count, snap->num_rows,
            "the kibitz keeps a move for each row");
  if (!snap->valid || entry->static_moves_saved_count != snap->num_rows) {
    return NULL;
  }
  return entry;
}

// The position of `entry`'s turn on a game of its own, whose players the
// caller may change, and which the caller destroys.
static Game *duplicate_turn_position(const TuiGameState *state,
                                     const TuiHistoryEntry *entry) {
  Game *position = game_duplicate(state->game);
  ErrorStack *error_stack = error_stack_create();
  game_load_cgp(position, entry->cgp_before, error_stack);
  check(error_stack_is_empty(error_stack), "the turn's position loads");
  error_stack_destroy(error_stack);
  return position;
}

// Every play of `position` with the equity its player on turn gives it, in
// a list the caller destroys.
static MoveList *generate_all_plays(const Game *position) {
  MoveList *plays = move_list_create(ALL_PLAYS_CAPACITY);
  const MoveGenArgs args = {
      .game = position,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = plays,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  generate_moves(&args);
  check(move_list_get_count(plays) < ALL_PLAYS_CAPACITY,
        "the list holds every play of the position");
  return plays;
}

// A kibitz of a late position has the table's amounts in its equities:
// each tile placement shown has the equity it gets without a table plus
// the table's amount for the tiles it plays. The amount is read by the
// tiles really in the bag, which the opponent's unknown rack is not part
// of.
static void test_kibitz_has_peg_adjust(TuiGameState *state) {
  const PegAdjust *table = players_data_get_peg_adjust(state->players_data, 0);
  if (table == NULL) {
    // The data has no table, or test_lexicon_peg_adjust_is_loaded has
    // reported that it is not loaded.
    return;
  }
  const TuiHistoryEntry *entry = kibitz_position(state, LATE_POSITION_CGP);
  if (entry == NULL) {
    return;
  }
  check(strstr(entry->cgp_before, " AIJNNPT/ ") != NULL,
        "the turn's position has the rack on turn only");
  const TuiAnalysisSnapshot *snap = &entry->analysis_snapshot;

  // The same position played without a table, and every play's equity
  // there.
  Game *plain_position = duplicate_turn_position(state, entry);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    player_set_peg_adjust(game_get_player(plain_position, player_idx), NULL);
  }
  const int tiles_in_bag = game_get_real_bag_size(plain_position);
  check_int(tiles_in_bag, LATE_POSITION_BAG, "tiles in the bag");
  check_int(bag_get_letters(game_get_bag(plain_position)),
            LATE_POSITION_BAG + RACK_SIZE,
            "the engine's bag also holds the unknown rack");
  MoveList *plain_plays = generate_all_plays(plain_position);

  int adjusted_rows = 0;
  for (int row_idx = 0; row_idx < snap->num_rows; row_idx++) {
    const Move *move = &entry->static_moves_saved[row_idx];
    const AnalysisRow *row = &snap->rows[row_idx];
    if (move_get_type(move) == GAME_EVENT_PASS) {
      // The pass has a fixed value in place of an equity.
      continue;
    }
    Equity want = 0;
    if (!find_play_equity(plain_plays, move, &want)) {
      (void)fprintf(stderr, "FAIL: %s is not a play without a table\n",
                    row->move);
      failures++;
      continue;
    }
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      const Equity amount = peg_adjust_get_placement_value(
          table, tiles_in_bag, move_get_tiles_played(move));
      want += amount;
      if (amount != 0) {
        adjusted_rows++;
      }
    }
    const double shown_difference =
        row->secondary_value - equity_to_double(want);
    if (move_get_equity(move) != want || shown_difference > SHOWN_TOLERANCE ||
        shown_difference < -SHOWN_TOLERANCE) {
      (void)fprintf(stderr,
                    "FAIL: equity of %s: got %.3f, shown as %.3f, want %.3f\n",
                    row->move, equity_to_double(move_get_equity(move)),
                    row->secondary_value, equity_to_double(want));
      failures++;
    }
  }
  check(adjusted_rows > 0, "the table changes equities the kibitz shows");
  move_list_destroy(plain_plays);
  game_destroy(plain_position);
}

// A kibitz of a mid-game position has PAT in its equities: they are the
// equities the engine gives the plays with the PAT weights, and not those
// of players without the weights.
static void test_kibitz_has_pat(TuiGameState *state) {
  if (players_data_get_pat(state->players_data, 0) == NULL) {
    // test_lexicon_pat_is_loaded has reported it.
    return;
  }
  const TuiHistoryEntry *entry = kibitz_position(state, MID_POSITION_CGP);
  if (entry == NULL) {
    return;
  }
  const TuiAnalysisSnapshot *snap = &entry->analysis_snapshot;

  // The same position, and every play's equity there: with the weights,
  // then for players without them.
  Game *position = duplicate_turn_position(state, entry);
  MoveList *pat_plays = generate_all_plays(position);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    player_set_pat(game_get_player(position, player_idx), NULL);
  }
  MoveList *plain_plays = generate_all_plays(position);

  int pat_rows = 0;
  for (int row_idx = 0; row_idx < snap->num_rows; row_idx++) {
    const Move *move = &entry->static_moves_saved[row_idx];
    if (move_get_type(move) == GAME_EVENT_PASS) {
      // The pass has a fixed value in place of an equity.
      continue;
    }
    Equity pat_equity = 0;
    Equity plain_equity = 0;
    if (!find_play_equity(pat_plays, move, &pat_equity) ||
        !find_play_equity(plain_plays, move, &plain_equity)) {
      (void)fprintf(stderr, "FAIL: %s is not a play of the position\n",
                    snap->rows[row_idx].move);
      failures++;
      continue;
    }
    if (move_get_equity(move) != pat_equity) {
      (void)fprintf(stderr, "FAIL: equity of %s: got %.3f, want %.3f\n",
                    snap->rows[row_idx].move,
                    equity_to_double(move_get_equity(move)),
                    equity_to_double(pat_equity));
      failures++;
    }
    if (pat_equity != plain_equity) {
      pat_rows++;
    }
  }
  check(pat_rows > 0, "PAT changes equities the kibitz shows");
  move_list_destroy(plain_plays);
  move_list_destroy(pat_plays);
  game_destroy(position);
}

// How many rows of a kibitz have a cell in each adjustment column.
typedef struct KibitzCells {
  int rows;
  int pat_cells;
  int peg_cells;
} KibitzCells;

// The text of a kibitz row's adjustment cell for `amount`: one decimal
// with its sign, and nothing where that would read 0.0.
static void adjustment_text(Equity amount, char *out, size_t out_size) {
  (void)snprintf(out, out_size, "%+.1f", equity_to_double(amount));
  if (strcmp(out, "+0.0") == 0 || strcmp(out, "-0.0") == 0) {
    out[0] = '\0';
  }
}

static void check_cell(const AnalysisRow *row, const char *column,
                       const char *got, const char *want) {
  if (strcmp(got, want) != 0) {
    (void)fprintf(stderr, "FAIL: %s cell of %s: got \"%s\", want \"%s\"\n",
                  column, row->move, got, want);
    failures++;
  }
}

// Kibitzes `cgp` and checks every row's adjustment cells against the
// engine's equities for the position. The pat cell has the play's equity
// less the equity players without PAT weights give it. The peg cell has
// what the pre-endgame adjustments add to that: the equity without PAT
// weights less the equity without the table either. Returns how many rows
// have each cell.
static KibitzCells check_kibitz_cells(TuiGameState *state, const char *cgp) {
  KibitzCells cells = {0};
  const TuiHistoryEntry *entry = kibitz_position(state, cgp);
  if (entry == NULL) {
    return cells;
  }
  const TuiAnalysisSnapshot *snap = &entry->analysis_snapshot;
  Game *position = duplicate_turn_position(state, entry);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    player_set_pat(game_get_player(position, player_idx), NULL);
  }
  MoveList *table_plays = generate_all_plays(position);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    player_set_peg_adjust(game_get_player(position, player_idx), NULL);
  }
  MoveList *plain_plays = generate_all_plays(position);

  cells.rows = snap->num_rows;
  for (int row_idx = 0; row_idx < snap->num_rows; row_idx++) {
    const Move *move = &entry->static_moves_saved[row_idx];
    const AnalysisRow *row = &snap->rows[row_idx];
    char want_pat[sizeof(row->pat)] = "";
    char want_peg[sizeof(row->peg)] = "";
    // The pass has a fixed value in place of an equity, and no cell.
    if (move_get_type(move) != GAME_EVENT_PASS) {
      Equity table_equity = 0;
      Equity plain_equity = 0;
      if (find_play_equity(table_plays, move, &table_equity) &&
          find_play_equity(plain_plays, move, &plain_equity)) {
        adjustment_text(move_get_equity(move) - table_equity, want_pat,
                        sizeof(want_pat));
        adjustment_text(table_equity - plain_equity, want_peg,
                        sizeof(want_peg));
      } else {
        (void)fprintf(stderr, "FAIL: %s is not a play of the position\n",
                      row->move);
        failures++;
      }
    }
    check_cell(row, "pat", row->pat, want_pat);
    check_cell(row, "peg", row->peg, want_peg);
    if (row->pat[0] != '\0') {
      cells.pat_cells++;
    }
    if (row->peg[0] != '\0') {
      cells.peg_cells++;
    }
  }
  move_list_destroy(plain_plays);
  move_list_destroy(table_plays);
  game_destroy(position);
  return cells;
}

// A kibitz's rows say what PAT and the pre-endgame adjustments put into
// each play's equity, and leave a cell empty where the amount would read
// 0.0. In the middle of a game no row has a peg cell, late in a game some
// rows have one, and with an empty bag no row has either cell. A game
// played without a table (data that has none) has no peg cell anywhere.
static void test_kibitz_adjustment_cells(TuiGameState *state) {
  if (players_data_get_pat(state->players_data, 0) == NULL) {
    // test_lexicon_pat_is_loaded has reported it.
    return;
  }
  const bool has_table =
      players_data_get_peg_adjust(state->players_data, 0) != NULL;
  KibitzCells cells = check_kibitz_cells(state, MID_POSITION_CGP);
  check(cells.pat_cells > 0, "a mid-game kibitz has pat cells");
  check_int(cells.peg_cells, 0, "a mid-game kibitz's peg cells");

  cells = check_kibitz_cells(state, LATE_POSITION_CGP);
  check(cells.pat_cells > 0, "a late kibitz has pat cells");
  check((cells.peg_cells > 0) == has_table,
        "a late kibitz has peg cells when there is a table, and only then");

  cells = check_kibitz_cells(state, BAG_OF_EIGHT_POSITION_CGP);
  check(cells.pat_cells > 0, "a kibitz with eight in the bag has pat cells");
  check((cells.peg_cells > 0) == has_table,
        "a kibitz with eight in the bag has peg cells when there is a "
        "table, and only then");
  check(cells.peg_cells < cells.rows,
        "a kibitz with eight in the bag has empty peg cells");

  cells = check_kibitz_cells(state, EMPTY_BAG_POSITION_CGP);
  check(cells.rows > 0, "an empty bag's position is kibitzed");
  check_int(cells.pat_cells, 0, "an empty bag's pat cells");
  check_int(cells.peg_cells, 0, "an empty bag's peg cells");
}

// Whether `letter` is among the first `number_of_letters` of `letters`.
static bool letters_include(const MachineLetter *letters, int number_of_letters,
                            MachineLetter letter) {
  for (int letter_idx = 0; letter_idx < number_of_letters; letter_idx++) {
    if (letters[letter_idx] == letter) {
      return true;
    }
  }
  return false;
}

// The letters listed for a group of tiles are those whose chance of being
// among them the inference moves the furthest, in bits, on each side. A
// letter all but ruled out counts for more than a rare letter made three
// times as likely.
static void test_inference_tiles_letters(void) {
  TuiInferenceTiles tiles;
  memset(&tiles, 0, sizeof(tiles));
  tiles.letter_chance[SUMMARY_LETTER_MUCH_MORE] = 0.78;
  tiles.letter_chance_random[SUMMARY_LETTER_MUCH_MORE] = 0.34;
  tiles.letter_chance[SUMMARY_LETTER_MORE] = 0.43;
  tiles.letter_chance_random[SUMMARY_LETTER_MORE] = 0.29;
  tiles.letter_chance[SUMMARY_LETTER_HARDLY_MORE] = 0.149;
  tiles.letter_chance_random[SUMMARY_LETTER_HARDLY_MORE] = 0.127;
  tiles.letter_chance[SUMMARY_LETTER_RARE_TRIPLED] = 0.024;
  tiles.letter_chance_random[SUMMARY_LETTER_RARE_TRIPLED] = 0.008;
  tiles.letter_chance[SUMMARY_LETTER_RULED_OUT] = 0.0;
  tiles.letter_chance_random[SUMMARY_LETTER_RULED_OUT] = 0.065;
  tiles.letter_chance[SUMMARY_LETTER_LESS] = 0.036;
  tiles.letter_chance_random[SUMMARY_LETTER_LESS] = 0.127;
  tiles.letter_chance[SUMMARY_LETTER_UNMOVED] = 0.2;
  tiles.letter_chance_random[SUMMARY_LETTER_UNMOVED] = 0.2;

  MachineLetter letters[SUMMARY_LETTERS_CAPACITY];
  int number_of_letters = tui_inference_tiles_letters(
      &tiles, SUMMARY_LETTERS_END, 1, SUMMARY_LETTERS_CAPACITY, letters);
  check_int(number_of_letters, 2, "letters made more likely");
  if (number_of_letters == 2) {
    check_int(letters[0], SUMMARY_LETTER_MUCH_MORE,
              "the letter made most likely is first");
    check_int(letters[1], SUMMARY_LETTER_MORE,
              "the second letter made more likely");
  }
  number_of_letters = tui_inference_tiles_letters(
      &tiles, SUMMARY_LETTERS_END, -1, SUMMARY_LETTERS_CAPACITY, letters);
  check_int(number_of_letters, 2, "letters made less likely");
  if (number_of_letters == 2) {
    check_int(letters[0], SUMMARY_LETTER_RULED_OUT,
              "the letter ruled out is first");
    check_int(letters[1], SUMMARY_LETTER_LESS,
              "the second letter made less likely");
  }
  number_of_letters =
      tui_inference_tiles_letters(&tiles, SUMMARY_LETTERS_END, 1, 1, letters);
  check_int(number_of_letters, 1, "no more letters than asked for");
}

// How many of `shown`'s rows are shown, which is what
// tui_inference_summary_rows returned for them when `number_of_rows` says
// so, and whether `row` is one of them.
static void check_rows(const bool *shown, int number_of_rows, int want_rows,
                       tui_inference_row_t row, bool want_row,
                       const char *what) {
  int rows_shown = 0;
  for (int row_idx = 0; row_idx < TUI_NUMBER_OF_INFERENCE_ROWS; row_idx++) {
    rows_shown += shown[row_idx] ? 1 : 0;
  }
  check_int(rows_shown, want_rows, what);
  check_int(number_of_rows, want_rows, what);
  check(shown[row] == want_row, what);
}

// A summary is shown in a row for each thing it has to say: three for a
// tile placement's kept tiles, two more for an exchange's thrown tiles, and
// one for the bag. A panel short of room for them loses the thrown tiles'
// measures first, then the bag's row, then the thrown tiles' letters, and
// below what is then left shows no summary. An exchange of the whole rack
// has no kept tiles, and keeps its thrown tiles' letters to the last. A
// turn without an inference has the bag's row alone.
static void test_inference_summary_rows(void) {
  TuiInferenceSummary summary;
  memset(&summary, 0, sizeof(summary));
  summary.kept.count = 5;
  bool shown[TUI_NUMBER_OF_INFERENCE_ROWS];
  int number_of_rows = tui_inference_summary_rows(&summary, true, 10, shown);
  check_rows(shown, number_of_rows, 4, TUI_INFERENCE_ROW_BAG, true,
             "a placement's rows with room");
  number_of_rows = tui_inference_summary_rows(&summary, false, 10, shown);
  check_rows(shown, number_of_rows, 3, TUI_INFERENCE_ROW_BAG, false,
             "a placement's rows without a bag");
  number_of_rows = tui_inference_summary_rows(&summary, true, 3, shown);
  check_rows(shown, number_of_rows, 3, TUI_INFERENCE_ROW_BAG, false,
             "a placement's rows without room for the bag's");
  number_of_rows = tui_inference_summary_rows(&summary, true, 2, shown);
  check_rows(shown, number_of_rows, 0, TUI_INFERENCE_ROW_HEADER, false,
             "a placement's rows without room for the kept tiles'");

  summary.kept.count = 4;
  summary.thrown.count = 3;
  number_of_rows = tui_inference_summary_rows(&summary, true, 6, shown);
  check_rows(shown, number_of_rows, 6, TUI_INFERENCE_ROW_THROWN_MEASURES, true,
             "an exchange's rows with room");
  number_of_rows = tui_inference_summary_rows(&summary, true, 5, shown);
  check_rows(shown, number_of_rows, 5, TUI_INFERENCE_ROW_THROWN_MEASURES, false,
             "an exchange's rows less one");
  check(shown[TUI_INFERENCE_ROW_BAG], "the bag's row outlasts the measures");
  number_of_rows = tui_inference_summary_rows(&summary, true, 4, shown);
  check_rows(shown, number_of_rows, 4, TUI_INFERENCE_ROW_BAG, false,
             "an exchange's rows less two");
  check(shown[TUI_INFERENCE_ROW_THROWN_LETTERS],
        "the thrown tiles' letters outlast the bag's row");
  number_of_rows = tui_inference_summary_rows(&summary, true, 3, shown);
  check_rows(shown, number_of_rows, 3, TUI_INFERENCE_ROW_THROWN_LETTERS, false,
             "an exchange's rows less three");
  check(shown[TUI_INFERENCE_ROW_KEPT_MEASURES],
        "the kept tiles' rows are the last to go");

  summary.kept.count = 0;
  summary.thrown.count = RACK_SIZE;
  number_of_rows = tui_inference_summary_rows(&summary, true, 6, shown);
  check_rows(shown, number_of_rows, 4, TUI_INFERENCE_ROW_KEPT_LETTERS, false,
             "the rows of an exchange of the whole rack");
  number_of_rows = tui_inference_summary_rows(&summary, true, 2, shown);
  check_rows(shown, number_of_rows, 2, TUI_INFERENCE_ROW_THROWN_LETTERS, true,
             "the rows of an exchange of the whole rack, short of room");
  number_of_rows = tui_inference_summary_rows(&summary, true, 1, shown);
  check_rows(shown, number_of_rows, 0, TUI_INFERENCE_ROW_HEADER, false,
             "no rows without room for the thrown tiles' letters");

  number_of_rows = tui_inference_summary_rows(NULL, true, 10, shown);
  check_rows(shown, number_of_rows, 1, TUI_INFERENCE_ROW_BAG, true,
             "the row of a turn without an inference");
  check(!shown[TUI_INFERENCE_ROW_HEADER],
        "a turn without an inference has no header");
  number_of_rows = tui_inference_summary_rows(NULL, true, 0, shown);
  check_rows(shown, number_of_rows, 0, TUI_INFERENCE_ROW_BAG, false,
             "no row without room for the bag's");
  number_of_rows = tui_inference_summary_rows(NULL, false, 10, shown);
  check_rows(shown, number_of_rows, 0, TUI_INFERENCE_ROW_BAG, false,
             "no row without an inference or a bag");
}

// Whether `bag`'s letter shares add up to all of it.
static bool bag_shares_add_up(const TuiBagSummary *bag, int ld_size) {
  double share_sum = 0.0;
  for (int ml = 0; ml < ld_size; ml++) {
    share_sum += bag->letter_share[ml];
  }
  return fabs(share_sum - 1.0) < 1e-9;
}

// A full bag is every tile of the distribution: for English, 100 tiles, 42
// of them vowels, worth 187 points. On the first turn the player on turn
// sees all of them but their own rack, and the bag they draw from is a
// random part of the rest: with both blanks, both a pair of Ss and of Es,
// and the Z on that rack, it has fewer vowels and points to the tile than a
// full bag, and its tiles are worth less.
static void test_bag_summaries(const TuiGameState *state) {
  const LetterDistribution *ld = state->ld;
  const int ld_size = ld_get_size(ld);
  const KLV *klv = player_get_klv(game_get_player(state->game, 0));
  TuiBagSummary full_bag;
  tui_bag_summary_fill_full(ld, klv, &full_bag);
  check_int(full_bag.tiles, ENGLISH_TILES, "the tiles of a full bag");
  check(bag_shares_add_up(&full_bag, ld_size), "a full bag's letter shares");
  check(fabs(full_bag.vowel_share -
             (double)ENGLISH_VOWELS / (double)ENGLISH_TILES) < 1e-12,
        "a full bag's vowels");
  check(fabs(full_bag.tile_face_value -
             (double)ENGLISH_POINTS / (double)ENGLISH_TILES) < 1e-12,
        "a full bag's points");

  Rack unseen;
  rack_set_dist_size_and_reset(&unseen, ld_size);
  for (int ml = 0; ml < ld_size; ml++) {
    rack_add_letters(&unseen, (MachineLetter)ml,
                     ld_get_dist(ld, (MachineLetter)ml));
  }
  Rack first_rack;
  rack_set_dist_size_and_reset(&first_rack, ld_size);
  const int first_rack_tiles = rack_set_to_string(ld, &first_rack, "??EESSZ");
  check_int(first_rack_tiles, RACK_SIZE, "the first rack");
  rack_subtract_using_floor_zero(&unseen, &first_rack);
  const int unseen_tiles = ENGLISH_TILES - RACK_SIZE;
  check_int(rack_get_total_letters(&unseen), unseen_tiles,
            "the tiles unseen on the first turn");
  TuiBagSummary first_bag;
  tui_bag_summary_fill_from_pool(&unseen, unseen_tiles - RACK_SIZE, ld, klv,
                                 &first_bag);
  check_int(first_bag.tiles, unseen_tiles - RACK_SIZE,
            "the bag on the first turn");
  check(bag_shares_add_up(&first_bag, ld_size), "the first bag's shares");
  check(first_bag.letter_share[BLANK_MACHINE_LETTER] == 0.0,
        "a bag without the blanks");
  check(fabs(first_bag.vowel_share -
             (double)(ENGLISH_VOWELS - 2) / (double)unseen_tiles) < 1e-12,
        "the first bag's vowels");
  check(fabs(first_bag.tile_face_value -
             (double)(ENGLISH_POINTS - FIRST_RACK_POINTS) /
                 (double)unseen_tiles) < 1e-12,
        "the first bag's points");
  check(first_bag.tile_value < full_bag.tile_value,
        "a bag without the blanks, two Ss and the Z is worth less");

  TuiBagSummary no_bag;
  tui_bag_summary_fill_from_pool(&unseen, unseen_tiles + 1, ld, klv, &no_bag);
  check_int(no_bag.tiles, 0, "no bag of more tiles than are unseen");
  tui_bag_summary_fill_from_pool(&unseen, 0, ld, klv, &no_bag);
  check_int(no_bag.tiles, 0, "no bag of no tiles");
}

// The bag a summary describes is the one a simulation's rollouts are dealt:
// each rollout samples the opponent's tiles from the inference and fills
// their rack from the rest (see sim_rollout), and what that leaves in the
// bag is what the player on turn draws from. `game` has the rack of the
// player on turn, and `target_idx` is the opponent, whose `inference` and
// `summary` these are. Deals DEALT_RACKS racks and compares each letter's
// mean count in the bags left with the summary's.
static void check_bag_is_the_bag_dealt(Game *game, int target_idx,
                                       const InferenceResults *inference,
                                       const TuiInferenceSummary *summary) {
  AliasMethod *alias_method = inference_results_get_alias_method(inference);
  const int ld_size = ld_get_size(game_get_ld(game));
  Rack kept;
  rack_set_dist_size_and_reset(&kept, ld_size);
  Rack thrown;
  rack_set_dist_size_and_reset(&thrown, ld_size);
  XoshiroPRNG *prng = prng_create(TEST_SEED);
  game_seed(game, TEST_SEED);
  int bag_counts[MAX_ALPHABET_SIZE] = {0};
  bool dealt = true;
  bool bag_has_its_tiles = true;
  for (int rack_idx = 0; dealt && rack_idx < DEALT_RACKS; rack_idx++) {
    if (alias_method_has_exchanged_racks(alias_method)) {
      dealt = alias_method_sample_exchange(alias_method, prng, &kept, &thrown);
      if (dealt) {
        set_random_rack_after_exchange(game, target_idx, &kept, &thrown);
      }
    } else {
      dealt = alias_method_sample(alias_method, prng, &kept);
      if (dealt) {
        set_random_rack(game, target_idx, &kept);
      }
    }
    const Bag *bag = game_get_bag(game);
    bag_has_its_tiles =
        bag_has_its_tiles && bag_get_letters(bag) == summary->bag.tiles;
    bag_increment_unseen_count(bag, bag_counts);
  }
  prng_destroy(prng);
  check(dealt, "the inference has racks to deal");
  check(bag_has_its_tiles, "a dealt rack leaves the summary's bag tiles");
  if (!dealt) {
    return;
  }
  bool counts_match = true;
  for (int ml = 0; ml < ld_size; ml++) {
    const double dealt_mean = (double)bag_counts[ml] / (double)DEALT_RACKS;
    const double summary_mean =
        summary->bag.letter_share[ml] * (double)summary->bag.tiles;
    if (fabs(dealt_mean - summary_mean) > BAG_COUNT_TOLERANCE) {
      (void)fprintf(stderr,
                    "letter %d: %.4f in the bags dealt, %.4f in the summary\n",
                    ml, dealt_mean, summary_mean);
      counts_match = false;
    }
  }
  check(counts_match, "the summary's bag has the letters of the bags dealt");
  check(bag_shares_add_up(&summary->bag, ld_size),
        "the bag's letter shares add up");
}

// Loads the game at `path` as the Load game modal does. Returns whether it
// loaded.
static bool load_game(TuiGameState *state, const char *path) {
  TuiUiState *ui = calloc(1, sizeof(*ui));
  if (ui == NULL) {
    return false;
  }
  ui->modal = TUI_MODAL_LOAD_GAME;
  ui->load_game_len =
      snprintf(ui->load_game_buf, sizeof(ui->load_game_buf), "%s", path);
  ui->load_game_cursor = ui->load_game_len;
  ui->load_game_dirty = true;
  tui_load_game_live_parse(state, ui);
  const bool loaded = ui->load_game_parse_ok;
  free(ui);
  return loaded;
}

// Sims the turn of the loaded game after the last move History shows as
// `move_str`, as "/sim" does, which first infers the opponent's tiles from
// that move, and waits for the inference. Returns the turn's index, or -1
// when the game has no such turn or the turn got no inference.
static int infer_turn_after(TuiGameState *state, const char *move_str) {
  int turn_idx = -1;
  for (int entry_idx = 1; entry_idx < state->history_count; entry_idx++) {
    if (strcmp(state->history[entry_idx - 1].move_str, move_str) == 0) {
      turn_idx = entry_idx;
    }
  }
  if (turn_idx <= 0) {
    return -1;
  }
  state->infer = true;
  pthread_mutex_lock(&state->mutex);
  const bool started =
      tui_analysis_worker_start(state, turn_idx, TUI_ANALYSIS_SIM);
  pthread_mutex_unlock(&state->mutex);
  bool inferred = false;
  for (int poll = 0; started && !inferred && poll < INFERENCE_MAX_POLLS;
       poll++) {
    const struct timespec pause = {
        .tv_sec = 0, .tv_nsec = (long)INFERENCE_POLL_MS * 1000000L};
    (void)nanosleep(&pause, NULL);
    pthread_mutex_lock(&state->mutex);
    inferred = state->history[turn_idx].inference_summary.valid;
    pthread_mutex_unlock(&state->mutex);
  }
  tui_analysis_worker_stop_and_join(state);
  return inferred ? turn_idx : -1;
}

// The bag of the turn's inference is the one dealt in the position the
// turn was saved with: the rack of the player on turn, and the opponent's
// tiles in the bag. It holds as many tiles as the turn's bag.
static void check_turn_bag(const TuiGameState *state, int turn_idx) {
  const TuiHistoryEntry *entry = &state->history[turn_idx];
  const TuiInferenceSummary *summary = &entry->inference_summary;
  check(entry->bag_before_known, "the turn's bag is known");
  check_int(summary->bag.tiles, entry->bag_before, "the turn's bag");
  Game *position = game_duplicate(state->game);
  ErrorStack *err = error_stack_create();
  game_load_cgp(position, entry->cgp_before, err);
  check(error_stack_is_empty(err), "the turn's position loads");
  if (error_stack_is_empty(err)) {
    check_bag_is_the_bag_dealt(position,
                               1 - game_get_player_on_turn_index(position),
                               entry->inference, summary);
  }
  error_stack_destroy(err);
  game_destroy(position);
}

// Whether a line that "/infer" wrote to the Console, from line
// `first_line_idx` on, has `text` in it.
static bool console_has(const TuiGameState *state, int first_line_idx,
                        const char *text) {
  for (int line_idx = first_line_idx; line_idx < state->console.count;
       line_idx++) {
    const TuiConsoleLine *line = tui_console_line(&state->console, line_idx);
    if (line != NULL && strstr(line->text, text) != NULL) {
      return true;
    }
  }
  return false;
}

// A new game state opens the Console with its lexicon's word count and
// the data files it loaded, each with its size: the lexicon's, and the PAT
// weights, pre-endgame adjustments and inference temperatures when the data
// has them.
static void test_console_lists_data(const TuiGameState *state) {
  check(console_has(state, 0, "CSW24 \xc2\xb7 "),
        "the Console opens with the lexicon and its word count");
  check(console_has(state, 0, "CSW24.kwg \xc2\xb7 "),
        "the Console lists the lexicon's KWG with its size");
  check(console_has(state, 0, "CSW24.klv2 \xc2\xb7 "),
        "the Console lists the leaves");
  check((players_data_get_pat(state->players_data, 0) != NULL) ==
            console_has(state, 0, ".pat"),
        "the Console lists the PAT weights when they are loaded");
  check((players_data_get_peg_adjust(state->players_data, 0) != NULL) ==
            console_has(state, 0, "CSW24_pegadjust"),
        "the Console lists the pre-endgame adjustments when they are loaded");
  check((players_data_get_inference_temperatures(state->players_data, 0) !=
         NULL) == console_has(state, 0, "CSW24_inftemp"),
        "the Console lists the inference temperatures when they are loaded");
}

// "/infer" writes turn `turn_idx`'s inference after 13C OI to the Console:
// the tiles kept and how they compare with random ones, the letters made
// more likely, and the most likely leaves. A turn with no inference gets a
// line saying so.
static void check_console_inference(TuiGameState *state, int turn_idx) {
  pthread_mutex_lock(&state->mutex);
  tui_console_clear(&state->console);
  tui_console_add_inference(state, turn_idx);
  check(console_has(state, 0, "/infer"), "the Console's heading for /infer");
  check(console_has(state, 0, "kept 5 after 13C OI"),
        "the Console says how many tiles were kept, after which move");
  check(console_has(state, 0, "telegraphed"),
        "the Console says how much the move told");
  check(console_has(state, 0, "leave value"),
        "the Console compares the leave kept with a random one");
  check(console_has(state, 0, "more likely kept: I "),
        "the Console lists I first of the letters made more likely");
  check(console_has(state, 0, "less likely kept: "),
        "the Console lists the letters made less likely");
  check(!console_has(state, 0, "thrown"),
        "a tile placement has no tiles thrown back");
  check(console_has(state, 0, "Most likely leaves:"),
        "the Console lists the most likely leaves");
  check(console_has(state, 0, "  1. ") && !console_has(state, 0, "   0.0%"),
        "each of the most likely leaves has a share of the racks weighed");

  tui_console_clear(&state->console);
  tui_console_add_inference(state, 0);
  check(console_has(state, 0, "No inference"),
        "the Console says the first turn has no inference");
  tui_console_clear(&state->console);
  pthread_mutex_unlock(&state->mutex);
}

// Simming a turn of a loaded game first infers the leave the opponent kept
// on the play before it, here Josh's 13C OI for 20 from ADIINOO. The
// inference is made with the leaves' temperature table where the data has
// one, at the temperature for the bag before that play, and with the hard
// margin otherwise. Either way I, which a rack without one would more
// often have played off, is the letter made most likely, and B, which
// makes better plays elsewhere, is made less likely.
static void test_loaded_game_inference(TuiGameState *state) {
  check(load_game(state, SAMPLE_GAME_PATH), "the sample game loads");
  const int turn_idx = infer_turn_after(state, "13C OI");
  check(turn_idx > 0, "the turn after 13C OI has an inference");
  if (turn_idx <= 0) {
    return;
  }

  const TuiHistoryEntry *entry = &state->history[turn_idx];
  const TuiInferenceSummary *summary = &entry->inference_summary;
  check_int(summary->kept.count, 5, "tiles kept after 13C OI");
  check_int(summary->thrown.count, 0, "tiles thrown back by 13C OI");
  check(summary->kept.has_leave_value, "five tiles kept have a leave value");
  const InferenceTemperatures *temperatures =
      players_data_get_inference_temperatures(state->players_data, 0);
  if (temperatures == NULL) {
    (void)printf("annotate: the data has no CSW24_inftemp: checking that the "
                 "inference uses the hard margin\n");
    check(summary->temperature == 0.0, "an inference without a table");
    check(summary->equity_margin == 5.0, "the hard margin");
  } else {
    const TuiHistoryEntry *played = &state->history[turn_idx - 1];
    check(played->bag_before_known, "the bag before 13C OI is known");
    // The temperature is kept in thousandths of a point.
    check(fabs(summary->temperature -
               inference_temperatures_get_points(
                   temperatures, played->bag_before, false)) < 0.001,
          "the inference uses the table's temperature for the bag");
  }
  check(summary->telegraphed_bits > 0.0,
        "the move tells the inference something about the tiles kept");

  const int ld_size = ld_get_size(state->ld);
  for (int ml = 0; ml < ld_size; ml++) {
    check(summary->kept.letter_chance[ml] >= 0.0 &&
              summary->kept.letter_chance[ml] <= 1.0,
          "a letter's chance of having been kept");
  }
  MachineLetter more[SUMMARY_LETTERS_CAPACITY];
  const int number_more = tui_inference_tiles_letters(
      &summary->kept, ld_size, 1, SUMMARY_LETTERS_CAPACITY, more);
  MachineLetter less[SUMMARY_LETTERS_CAPACITY];
  const int number_less = tui_inference_tiles_letters(
      &summary->kept, ld_size, -1, SUMMARY_LETTERS_CAPACITY, less);
  check(number_more > 0 && more[0] == ld_hl_to_ml(state->ld, "I"),
        "I is the letter made most likely");
  check(letters_include(less, number_less, ld_hl_to_ml(state->ld, "B")),
        "B is made less likely");
  for (int letter_idx = 0; letter_idx < number_more; letter_idx++) {
    check(!letters_include(less, number_less, more[letter_idx]),
          "no letter is made both more and less likely");
  }

  check_turn_bag(state, turn_idx);
  check_console_inference(state, turn_idx);
}

// The opening play is inferred like any other. Josh opened with 8F YGOE
// from EEGORSY, keeping three tiles.
static void test_opening_play_inference(TuiGameState *state) {
  check(load_game(state, OPENING_PLAY_GAME_PATH),
        "the game with an opening play loads");
  const int turn_idx = infer_turn_after(state, "8F YGOE");
  check(turn_idx == 1, "the turn after the opening play has an inference");
  if (turn_idx != 1) {
    return;
  }
  const TuiInferenceSummary *summary =
      &state->history[turn_idx].inference_summary;
  check_int(summary->kept.count, 3, "tiles kept after the opening play");
  check_int(summary->thrown.count, 0, "tiles thrown back by an opening play");
  check(summary->telegraphed_bits > 0.0,
        "the opening play tells the inference something");
  check_turn_bag(state, turn_idx);
}

// Infers what the player on turn in LATE_EXCHANGE_POSITION_CGP held from an
// exchange of `exchanged` tiles, as the other player sees it, and checks the
// summary: the tiles kept and thrown back, and the bag, which now holds the
// tiles thrown back and so is worth less than a random one.
static void check_late_exchange_summary(const TuiGameState *state,
                                        int exchanged) {
  Game *position = game_duplicate(state->game);
  ErrorStack *err = error_stack_create();
  game_load_cgp(position, LATE_EXCHANGE_POSITION_CGP, err);
  check(error_stack_is_empty(err), "the late exchange position loads");
  if (!error_stack_is_empty(err)) {
    error_stack_destroy(err);
    game_destroy(position);
    return;
  }
  const int target_idx = game_get_player_on_turn_index(position);
  const LetterDistribution *ld = game_get_ld(position);
  const int ld_size = ld_get_size(ld);
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  Rack nontarget_known_rack;
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);
  rack_copy(&nontarget_known_rack,
            player_get_rack(game_get_player(position, 1 - target_idx)));
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  InferenceArgs args;
  infer_args_fill(&args, 0, int_to_equity(UNLIMITED_MARGIN), NULL, position, 1,
                  0, 0, thread_control, /*use_game_history=*/false,
                  /*use_inference_cutoff_optimization=*/true, target_idx, 0,
                  exchanged, &target_played_tiles, &target_known_rack,
                  &nontarget_known_rack);
  args.temperature = int_to_equity(DIRECT_INFERENCE_TEMPERATURE);
  InferenceResults *results = inference_results_create(NULL);
  infer_without_ctx(&args, results, err);
  const bool inferred =
      error_stack_is_empty(err) && !inference_results_get_interrupted(results);
  check(inferred, "the late exchange is inferred");
  TuiInferenceSummary summary;
  memset(&summary, 0, sizeof(summary));
  if (inferred) {
    tui_inference_summary_fill(
        results, ld, player_get_klv(game_get_player(position, target_idx)),
        target_idx, "exchange", &summary);
  }
  check(summary.valid, "the late exchange has a summary");
  if (summary.valid) {
    check_int(summary.thrown.count, exchanged, "tiles thrown back");
    check_int(summary.kept.count, RACK_SIZE - exchanged, "tiles kept");
    check(summary.thrown.has_leave_value == (exchanged < RACK_SIZE),
          "the tiles thrown back have a leave value unless a whole rack");
    check(summary.telegraphed_bits > 0.0,
          "the exchange tells the inference something about the rack");
    double thrown_tiles = 0.0;
    for (int ml = 0; ml < ld_size; ml++) {
      check(summary.thrown.letter_chance[ml] >= 0.0 &&
                summary.thrown.letter_chance[ml] <= 1.0,
            "a letter's chance of having been thrown back");
      // A tile is at least as likely to be in the bag as to have been
      // thrown back into it.
      thrown_tiles += summary.thrown.letter_chance[ml];
    }
    check(thrown_tiles > 1.0 - 1e-9, "some letter was thrown back");
    // Q, which the rack really threw back, is the tile a rack that has it
    // most wants rid of; the blank is the one it least does.
    MachineLetter more[SUMMARY_LETTERS_CAPACITY];
    const int number_more = tui_inference_tiles_letters(
        &summary.thrown, ld_size, 1, SUMMARY_LETTERS_CAPACITY, more);
    MachineLetter less[SUMMARY_LETTERS_CAPACITY];
    const int number_less = tui_inference_tiles_letters(
        &summary.thrown, ld_size, -1, SUMMARY_LETTERS_CAPACITY, less);
    check(letters_include(more, number_more, ld_hl_to_ml(ld, "Q")),
          "Q is made more likely to have been thrown back");
    check(letters_include(less, number_less, BLANK_MACHINE_LETTER),
          "the blank is made less likely to have been thrown back");
    check_int(summary.bag.tiles, LATE_EXCHANGE_BAG, "the bag after exchanging");
    // A random part of the unseen tiles, as the bag is without an inference.
    TuiBagSummary random_bag;
    tui_bag_summary_fill_from_pool(
        inference_results_get_bag_as_rack(results), summary.bag.tiles, ld,
        player_get_klv(game_get_player(position, target_idx)), &random_bag);
    check(summary.bag.tile_value < random_bag.tile_value,
          "a bag with the tiles thrown back is worth less than a random one");
    check_bag_is_the_bag_dealt(position, target_idx, results, &summary);
  }
  inference_results_destroy(results);
  thread_control_destroy(thread_control);
  error_stack_destroy(err);
  game_destroy(position);
}

// A summary of an exchange has the tiles thrown back and the bag they are
// in, for the exchange the position's player made and for one of the whole
// rack, which keeps nothing.
static void test_exchange_inference_summary(const TuiGameState *state) {
  check_late_exchange_summary(state, LATE_EXCHANGE_TILES);
  check_late_exchange_summary(state, RACK_SIZE);
}

// After a game against the computer, the review lists the human's
// mistakes in the Console, each linking to its turn.
static void test_review_lists_mistakes(TuiGameState *state) {
  start_annotation(state);
  // Turn 1: TA for 4 from AEGORTZ, where GRAZE scores 34.
  type_text(state, "8G TA");
  press(state, NCKEY_ENTER);
  type_text(state, "EGORZ");
  press(state, NCKEY_ENTER);
  // Turn 2: the computer passes, and then forfeits on time.
  type_text(state, "pass");
  press(state, NCKEY_ENTER);
  press(state, NCKEY_ENTER);
  check_int(state->history_count, 3, "two turns played");
  state->app_mode = TUI_APP_MODE_PLAY_VS_COMPUTER;
  state->human_player_idx = 0;
  state->time_per_side_seconds = 600;
  state->seconds_used[1] = 1.0;
  state->time_forfeit_player_idx = 1;
  const int lines_before = state->console.count;
  check(tui_analysis_worker_start(state, -1, TUI_ANALYSIS_REVIEW),
        "the review starts");
  for (int tick = 0; tick < 600 && atomic_load(&state->analysis_running);
       tick++) {
    const struct timespec wait = {0, 100000000};
    nanosleep(&wait, NULL);
  }
  check(!atomic_load(&state->analysis_running), "the review finishes");
  bool listed = false;
  for (int line_idx = lines_before; line_idx < state->console.count;
       line_idx++) {
    const TuiConsoleLine *line = tui_console_line(&state->console, line_idx);
    if (line->turn_idx == 0) {
      listed = true;
      check(strstr(line->text, "Turn 1") != NULL, "the mistake's turn");
      check(strstr(line->text, "large") != NULL, "TA is a large mistake");
    }
  }
  check(listed, "turn 1 is listed, linking to its turn");
  const TuiConsoleLine *last =
      tui_console_line(&state->console, state->console.count - 1);
  check_str(last->text, "1 large \xc2\xb7 0 medium \xc2\xb7 0 small",
            "the review's tally");
  check(state->history[0].analysis_snapshot.valid,
        "the reviewed turn keeps its sim");

  // In the Console, Up selects the mistake and Enter goes to its turn.
  TuiUiState ui;
  memset(&ui, 0, sizeof(ui));
  TuiSession session;
  memset(&session, 0, sizeof(session));
  ncinput input;
  memset(&input, 0, sizeof(input));
  state->focused_panel = TUI_FOCUS_CONSOLE;
  state->history_cursor = 1;
  (void)tui_input_game(state, &ui, &session, NCKEY_UP, input);
  check_int(tui_console_selected_turn(&state->console), 0,
            "Up selects the mistake");
  (void)tui_input_game(state, &ui, &session, NCKEY_ENTER, input);
  check_int(state->history_cursor, 0, "Enter goes to the mistake's turn");
  check(ui.modal == TUI_MODAL_NONE, "Enter on a turn opens no menu");
  state->time_forfeit_player_idx = -1;
  state->app_mode = TUI_APP_MODE_ANNOTATE;
}

int main(void) {
  TuiGameState *state = calloc(1, sizeof(*state));
  if (state == NULL) {
    return 1;
  }
  char error_message[256];
  if (!tui_game_state_init("CSW24", TEST_SEED, false, state, error_message,
                           sizeof(error_message))) {
    (void)fprintf(stderr, "could not start a game: %s\n", error_message);
    free(state);
    return 1;
  }
  test_console_lists_data(state);
  test_exchange_then_pass(state);
  test_second_player_exchange(state);
  test_placement_position_has_rack(state);
  test_rack_only_turn_can_be_analyzed(state);
  test_chosen_exchange_is_entered(state);
  test_review_lists_mistakes(state);
  test_lexicon_peg_adjust_is_loaded(state, "CSW24_pegadjust");
  test_lexicon_pat_is_loaded(state, "CSW24");
  test_kibitz_has_peg_adjust(state);
  test_kibitz_has_pat(state);
  test_kibitz_adjustment_cells(state);
  test_inference_tiles_letters();
  test_inference_summary_rows();
  test_bag_summaries(state);
  test_loaded_game_inference(state);
  test_opening_play_inference(state);
  test_exchange_inference_summary(state);
  tui_game_state_destroy(state);
  free(state);
  test_other_lexicon_has_its_data();
  if (failures > 0) {
    (void)fprintf(stderr, "%d failure(s)\n", failures);
    return 1;
  }
  (void)printf("annotate: all tests passed\n");
  return 0;
}
