#include "analyze.h"

#include "../def/bai_defs.h"
#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/peg_defs.h"
#include "../def/rack_defs.h"
#include "../def/sim_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/endgame_results.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/if_only_event.h"
#include "../ent/if_only_play.h"
#include "../ent/inference_results.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/stats.h"
#include "../ent/thread_control.h"
#include "../ent/validated_move.h"
#include "../str/endgame_string.h"
#include "../str/game_string.h"
#include "../str/inference_string.h"
#include "../str/move_string.h"
#include "../str/peg_string.h"
#include "../str/rack_string.h"
#include "../str/sim_string.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "endgame.h"
#include "gameplay.h"
#include "inference.h"
#include "move_gen.h"
#include "peg.h"
#include "plain_static.h"
#include "simmer.h"
#include <assert.h>
#include <float.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  ANALYZE_NOTE_TRUNCATE_LEN = 40,
  ANALYZE_SUMMARY_COLS_BASE = 10,
  ANALYZE_SUMMARY_COL_PADDING = 2,
  // Endgame spread lost (points) up to which a mistake is small, and medium;
  // more is large (Macondo's gameanalysis thresholds).
  MISTAKE_SPREAD_SMALL_MAX = 7,
  MISTAKE_SPREAD_MEDIUM_MAX = 15,
  // A game decided before the pre-endgame: more than this many tiles in the
  // bag, with the best play's win% within MISTAKE_DECIDED_WIN_PCT of 0 or
  // 100 (Macondo's early/mid blowout).
  MISTAKE_DECIDED_MIN_BAG = 8,
  // The plays kept to find a turn's plain static ranking (see
  // analyze_plain_static_gap): well past the plays a sim takes.
  ANALYZE_PLAIN_STATIC_MOVES = 1000,
};

// Equity loss (EqL) is normally best.equity - actual.equity, but this can go
// negative when the actual play had lower Wp but higher Eq than best (best
// is chosen by Wp, not Eq). Only in that case, adjusted equity loss (AEqL)
// substitutes the Wp lost converted to an equivalent equity value, so the
// metric never reports a negative cost for a play that was actually worse by
// Wp. In every other case AEqL is just EqL. This conversion factor was
// derived by regressing Eq gap against Wp gap across many simulated
// candidate moves: 1 percentage point of Wp is worth about this many equity
// points in the well-behaved (non-extreme Wp, non-blowout) part of the
// curve.
#define WPL_TO_EQL_CONVERSION_FACTOR 2.26

typedef enum {
  ANALYSIS_TYPE_STATIC,
  ANALYSIS_TYPE_SIM,
  ANALYSIS_TYPE_ENDGAME,
} analysis_type_t;

// Discrete mistake-size grading, on Macondo's scale (its gameanalysis
// package): a turn is optimal (MISTAKE_NONE) or a small, medium or large
// mistake. Pre-endgame turns (sim or PEG, i.e. win% is available) are graded
// on win% lost (WPL), or in a game already decided before the pre-endgame on
// equity lost; endgame turns on the spread lost when it is known, and on the
// result alone when the turn was solved first-win: a win turned into a draw
// or a loss, or a draw into a loss, is large either way. Static-analysis
// turns (no win% available) are always MISTAKE_NONE, and are not graded.
typedef enum {
  MISTAKE_NONE,
  MISTAKE_SMALL,
  MISTAKE_MEDIUM,
  MISTAKE_LARGE,
} mistake_size_t;

// WPL below which a turn is optimal (within the sims' noise), and up to which
// a mistake is small, and medium; more is large.
#define MISTAKE_WPL_OPTIMAL_MAX 0.25
#define MISTAKE_WPL_SMALL_MAX 3.0
#define MISTAKE_WPL_MEDIUM_MAX 7.0
// In a decided game (see MISTAKE_DECIDED_MIN_BAG), the equity lost below
// which a turn is optimal, and up to which a mistake is small, and medium;
// more is large. Macondo doubles its spread thresholds here.
#define MISTAKE_DECIDED_EQUITY_OPTIMAL_MAX 1.0
#define MISTAKE_DECIDED_EQUITY_SMALL_MAX 15.0
#define MISTAKE_DECIDED_EQUITY_MEDIUM_MAX 30.0
#define MISTAKE_DECIDED_WIN_PCT 0.5

// An optimal sim turn (the sim's best play or not) whose play was far down the
// plain static ranking (score and leave, without PAT, the pool shift or
// pre-endgame adjustments): its
// plain static equity at least GREAT_PLAY_STATIC_GAP points behind the best
// play's is great (!), at least BRILLIANT_PLAY_STATIC_GAP brilliant (!!).
typedef enum {
  PLAY_MARK_NONE,
  PLAY_MARK_GREAT,
  PLAY_MARK_BRILLIANT,
} play_mark_t;

#define GREAT_PLAY_STATIC_GAP 10.0
#define BRILLIANT_PLAY_STATIC_GAP 20.0

// Per-move data for best or actual play, used to print them side by side.
// rank_idx is the 0-based rank in the final sorted move list; -1 when
// unavailable.
typedef struct TurnResultMove {
  Move move;
  double equity;
  double win_pct;
  int endgame_spread;
  int endgame_value;
  int rank_idx;
  char display_move[BOARD_DIM * MAX_LETTER_BYTE_LENGTH * 3];
  double ply_score[MAX_PLIES];
  double ply_bingo_pct[MAX_PLIES];
  int num_plies;
} TurnResultMove;

// TurnResult stores typed values (Rack, Move) rather than pre-formatted
// strings so that formatting decisions are deferred to output time. note_str
// is a non-owning pointer into the GameHistory and requires no allocation.
// best and actual are always valid; when actual was the best play, best is a
// copy of actual (rank_idx == 0 on both). equity_lost and win_pct_lost are
// computed at display time from best/actual fields via compute_equity_lost /
// compute_win_pct_lost.
typedef struct TurnResult {
  int turn_number;
  int player_index;
  int event_idx;
  Rack rack;
  TurnResultMove best;
  TurnResultMove actual;
  const char *note_str; // owned by GameHistory; no alloc needed
  bool was_endgame;
  bool was_peg;
  bool used_inference;
  // An endgame turn solved first-win: its endgame_spread fields hold only the
  // sign of the result (+1 win, 0 draw, -1 loss), not the spread.
  bool spread_unknown;
  // The tiles in the bag as the player on turn counts them: those unseen to
  // them less a rack.
  int bag_size;
  // An optimal sim turn's play from far down the plain static ranking (see
  // play_mark_t).
  play_mark_t play_mark;
  // A static turn whose play was a pass, or a phony taken off: static equity
  // has no value for keeping the whole rack, so the play's equity, and the
  // equity it lost, are unknown. It counts as losing none.
  bool equity_unmeasured;
} TurnResult;

// Result of analyze_gen_moves_with_actual: the effective actual move and its
// pre-sort heap index (or -1 if it was inserted rather than generated).
typedef struct GenMovesResult {
  int heap_idx;
  Move actual_move_or_pass_if_phony;
} GenMovesResult;

// Whether a static equity means anything for move: not for a pass, whose
// equity is the move generator's stand-in that ranks it last.
static bool move_has_static_equity(const Move *move) {
  return move_get_type(move) != GAME_EVENT_PASS;
}

static double move_equity_to_double(const Move *move) {
  if (move_get_type(move) == GAME_EVENT_PASS) {
    return EQUITY_PASS_DISPLAY_DOUBLE;
  }
  return equity_to_double(move_get_equity(move));
}

static double compute_win_pct_lost(const TurnResult *tr) {
  if (tr->was_endgame) {
    const int best_spread = tr->best.endgame_spread;
    const int actual_spread = tr->actual.endgame_spread;
    if (best_spread == actual_spread) {
      return 0.0;
    }
    if (best_spread > 0 && actual_spread < 0) {
      return 100.0;
    }
    if ((best_spread >= 0 && actual_spread < 0) ||
        (best_spread > 0 && actual_spread == 0)) {
      return 50.0;
    }
    return 0.0;
  }
  if (tr->actual.win_pct < 0.0) {
    return 0.0; // static analysis: no meaningful win% difference
  }
  return tr->best.win_pct - tr->actual.win_pct;
}

// Grades a turn into a discrete mistake size. Endgame turns are graded on the
// result alone: a play that turns the best play's win into a draw or a loss,
// or its draw into a loss, is large, and anything that keeps the result is no
// mistake, however many points it costs. Pre-endgame turns (sim/PEG) are
// graded on WPL. Static-analysis turns (no win% available) are always
// MISTAKE_NONE.
static mistake_size_t compute_mistake_size(const TurnResult *tr) {
  if (tr->was_endgame) {
    const int best_spread = tr->best.endgame_spread;
    const int actual_spread = tr->actual.endgame_spread;
    const int best_result = (best_spread > 0) - (best_spread < 0);
    const int actual_result = (actual_spread > 0) - (actual_spread < 0);
    if (actual_result < best_result) {
      return MISTAKE_LARGE;
    }
    const int spread_lost = best_spread - actual_spread;
    if (tr->spread_unknown || spread_lost <= 0) {
      return MISTAKE_NONE;
    }
    if (spread_lost <= MISTAKE_SPREAD_SMALL_MAX) {
      return MISTAKE_SMALL;
    }
    if (spread_lost <= MISTAKE_SPREAD_MEDIUM_MAX) {
      return MISTAKE_MEDIUM;
    }
    return MISTAKE_LARGE;
  }
  if (tr->actual.win_pct < 0.0) {
    return MISTAKE_NONE; // static analysis: no meaningful win% difference
  }
  const bool decided = tr->bag_size >= MISTAKE_DECIDED_MIN_BAG &&
                       (tr->best.win_pct < MISTAKE_DECIDED_WIN_PCT ||
                        tr->best.win_pct > 100.0 - MISTAKE_DECIDED_WIN_PCT);
  if (decided) {
    const double equity_lost = tr->best.equity - tr->actual.equity;
    if (equity_lost < MISTAKE_DECIDED_EQUITY_OPTIMAL_MAX) {
      return MISTAKE_NONE;
    }
    if (equity_lost <= MISTAKE_DECIDED_EQUITY_SMALL_MAX) {
      return MISTAKE_SMALL;
    }
    if (equity_lost <= MISTAKE_DECIDED_EQUITY_MEDIUM_MAX) {
      return MISTAKE_MEDIUM;
    }
    return MISTAKE_LARGE;
  }
  const double win_pct_lost = compute_win_pct_lost(tr);
  if (win_pct_lost < MISTAKE_WPL_OPTIMAL_MAX) {
    return MISTAKE_NONE;
  }
  if (win_pct_lost <= MISTAKE_WPL_SMALL_MAX) {
    return MISTAKE_SMALL;
  }
  if (win_pct_lost <= MISTAKE_WPL_MEDIUM_MAX) {
    return MISTAKE_MEDIUM;
  }
  return MISTAKE_LARGE;
}

// Whether a turn can be graded: static analysis has no win% to grade on.
static bool turn_is_graded(const TurnResult *tr) {
  return tr->was_endgame || tr->actual.win_pct >= 0.0;
}

static double mistake_size_to_index(mistake_size_t size) {
  switch (size) {
  case MISTAKE_SMALL:
    return 0.2;
  case MISTAKE_MEDIUM:
    return 0.5;
  case MISTAKE_LARGE:
    return 1.0;
  case MISTAKE_NONE:
  default:
    return 0.0;
  }
}

// The turn's grade as the report's Mist column writes it: !! or ! for a
// brilliant or great play, Opt for another optimal one, Sm, Med or Lg for a
// mistake, and - for a turn that isn't graded.
static const char *turn_grade_label(const TurnResult *tr, mistake_size_t size) {
  if (!turn_is_graded(tr)) {
    return "-";
  }
  switch (size) {
  case MISTAKE_SMALL:
    return "Sm";
  case MISTAKE_MEDIUM:
    return "Med";
  case MISTAKE_LARGE:
    return "Lg";
  case MISTAKE_NONE:
  default:
    break;
  }
  switch (tr->play_mark) {
  case PLAY_MARK_BRILLIANT:
    return "!!";
  case PLAY_MARK_GREAT:
    return "!";
  case PLAY_MARK_NONE:
  default:
    return "Opt";
  }
}

// The turn's grade as the CSV writes it: brilliant, great, optimal, small,
// medium or large, and none for a turn that isn't graded.
static const char *turn_grade_csv_label(const TurnResult *tr,
                                        mistake_size_t size) {
  if (!turn_is_graded(tr)) {
    return "none";
  }
  switch (size) {
  case MISTAKE_SMALL:
    return "small";
  case MISTAKE_MEDIUM:
    return "medium";
  case MISTAKE_LARGE:
    return "large";
  case MISTAKE_NONE:
  default:
    break;
  }
  switch (tr->play_mark) {
  case PLAY_MARK_BRILLIANT:
    return "brilliant";
  case PLAY_MARK_GREAT:
    return "great";
  case PLAY_MARK_NONE:
  default:
    return "optimal";
  }
}

// See the WPL_TO_EQL_CONVERSION_FACTOR comment above for what this adjusts
// and why. AEqL is only nonzero when the actual play differs from best
// (rank_idx == 0 means actual was best), same as WPL/EqL are both 0 then.
// A negative equity_lost means the actual play had higher equity than best,
// which only happens because best is chosen by Wp, not Eq -- so the actual
// play must have had lower Wp in that case, and AEqL substitutes the
// Wp-derived equity value. If equity_lost is negative but win_pct_lost is
// also negative, the actual play was better (or equal) in both dimensions
// tracked here; this can happen with near-tied Wp/Eq values where the actual
// play still ranked below best on the sim's own ordering, so it is not
// treated as a logic error -- AEqL is just 0, same as when actual was best.
// Only a sim's turn converts: an endgame's or a pre-endgame solve's equity is
// a spread, and a play that kept more of it lost no equity.
static double compute_adjusted_equity_lost(const TurnResult *tr,
                                           double equity_lost,
                                           double win_pct_lost) {
  if (tr->actual.rank_idx == 0 || (equity_lost < 0.0 && win_pct_lost < 0.0)) {
    return 0.0;
  }
  if (tr->was_endgame || tr->was_peg) {
    return equity_lost > 0.0 ? equity_lost : 0.0;
  }
  if (equity_lost < 0.0) {
    return win_pct_lost * WPL_TO_EQL_CONVERSION_FACTOR;
  }
  return equity_lost;
}

// Computes WPL/EqL/AEqL for a single turn result. compute_adjusted_equity_lost
// needs the raw (possibly negative) win_pct_lost/equity_lost to decide
// whether to substitute the Wp-derived value, so it must run before the
// clamp below. WPL and EqL are then clamped to >= 0 for reporting: a
// negative value (e.g. EqL when the actual play had lower Wp but higher Eq
// than best, since "best" is chosen by Wp, not Eq) doesn't represent a real
// cost, and clamping here keeps every consumer (the per-turn table, CSV
// output, and the report's completion trailer) and every aggregate
// (Total/Avg rows, tournament stats) consistent with each other. AEqL is
// already >= 0 by construction and needs no clamping.
static void compute_turn_losses(const TurnResult *tr, double *win_pct_lost_out,
                                double *equity_lost_out,
                                double *adjusted_equity_lost_out) {
  if (tr->equity_unmeasured) {
    *win_pct_lost_out = 0.0;
    *equity_lost_out = 0.0;
    *adjusted_equity_lost_out = 0.0;
    return;
  }
  const double win_pct_lost = compute_win_pct_lost(tr);
  const double equity_lost = tr->best.equity - tr->actual.equity;
  const double adjusted_equity_lost =
      compute_adjusted_equity_lost(tr, equity_lost, win_pct_lost);
  *win_pct_lost_out = win_pct_lost > 0.0 ? win_pct_lost : 0.0;
  *equity_lost_out = equity_lost > 0.0 ? equity_lost : 0.0;
  *adjusted_equity_lost_out = adjusted_equity_lost;
}

struct AnalyzeCtx {
  Game *game;
  MoveList *move_list;
  SimResults *sim_results;
  EndgameResults *endgame_results;
  EndgameCtx *endgame_ctx;
  // Reused across peg turns like sim_results/endgame_results; reset via
  // peg_result_destroy immediately before each peg_solve call.
  PegResult peg_result;
  InferenceResults *inference_results;
  SimCtx *sim_ctx; // NULL initially; persisted across sim calls
  // A copy of the game without PAT, the pool shift or pre-endgame
  // adjustments, and its plays, for the plain static ranking; NULL until a
  // sim turn needs them.
  Game *plain_game;
  MoveList *plain_move_list;
  TurnResult *turn_results;
  int turn_results_count;
  int turn_results_capacity;
  // The turns' objects of the .analysis.json report, comma-separated, when
  // AnalyzeArgs.json_path asks for one; NULL until the first such game.
  StringBuilder *json_turns;
};

AnalyzeCtx *analyze_ctx_create(void) {
  return calloc_or_die(1, sizeof(AnalyzeCtx));
}

void analyze_ctx_destroy(AnalyzeCtx *ctx) {
  if (!ctx) {
    return;
  }
  game_destroy(ctx->game);
  move_list_destroy(ctx->move_list);
  sim_results_destroy(ctx->sim_results);
  endgame_results_destroy(ctx->endgame_results);
  endgame_ctx_destroy(ctx->endgame_ctx);
  peg_result_destroy(&ctx->peg_result);
  inference_results_destroy(ctx->inference_results);
  sim_ctx_destroy(ctx->sim_ctx);
  game_destroy(ctx->plain_game);
  move_list_destroy(ctx->plain_move_list);
  free(ctx->turn_results);
  if (ctx->json_turns) {
    string_builder_destroy(ctx->json_turns);
  }
  free(ctx);
}

// Initializes or refreshes the context from the current AnalyzeArgs. On the
// first call (ctx->game == NULL), all resources are created by duplicating
// the game held in sim_args. On subsequent calls, the game is updated from
// sim_args in-place and the move list capacity is resized.
static void analyze_ctx_init(AnalyzeCtx *ctx, const AnalyzeArgs *args) {
  const int num_plays = args->sim_args.num_plays;
  if (!ctx->game) {
    ctx->game = game_duplicate(args->sim_args.game);
    ctx->move_list = move_list_create(num_plays);
    ctx->sim_results = sim_results_create(0.0);
    ctx->endgame_results = endgame_results_create();
    ctx->endgame_ctx = NULL;
    ctx->inference_results = inference_results_create(NULL);
    ctx->sim_ctx = NULL;
  } else {
    game_copy(ctx->game, args->sim_args.game);
    move_list_resize(ctx->move_list, num_plays);
  }
  ctx->turn_results_count = 0;
  if (ctx->json_turns) {
    string_builder_clear(ctx->json_turns);
  } else if (args->json_path) {
    ctx->json_turns = string_builder_create();
  }
}

// Appends a turn result to the context's array, expanding capacity as needed.
static void analyze_ctx_push_turn_result(AnalyzeCtx *ctx,
                                         const TurnResult *turn_result) {
  if (ctx->turn_results_count == ctx->turn_results_capacity) {
    ctx->turn_results_capacity =
        ctx->turn_results_capacity ? ctx->turn_results_capacity * 2 : 64;
    ctx->turn_results =
        realloc_or_die(ctx->turn_results,
                       sizeof(TurnResult) * (size_t)ctx->turn_results_capacity);
  }
  ctx->turn_results[ctx->turn_results_count++] = *turn_result;
}

// Builds a heap-allocated string for rack; caller must free.
static char *analyze_format_rack(const Rack *rack,
                                 const LetterDistribution *ld) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_rack(sb, rack, ld, false);
  char *result = string_builder_dump_and_destroy(sb, NULL);
  return result;
}

// Writes a move string into buf. If board is non-NULL, uses
// string_builder_add_move (shows played-through tiles from the board).
// If board is NULL, falls back to string_builder_add_move_description.
static void analyze_format_move(char *buf, size_t buf_size, const Move *move,
                                const Board *board,
                                const LetterDistribution *ld) {
  StringBuilder *sb = string_builder_create();
  if (board != NULL) {
    string_builder_add_move(sb, board, move, ld, false);
  } else {
    string_builder_add_move_description(sb, move, ld);
  }
  char *result = string_builder_dump_and_destroy(sb, NULL);
  snprintf_or_die(buf, buf_size, "%s", result);
  free(result);
}

// Populates best.display_move from best.move with board context.
// actual.display_move is pre-computed in the main loop before analysis starts.
static void populate_best_display_move(TurnResult *turn_result,
                                       const Board *board,
                                       const LetterDistribution *ld) {
  analyze_format_move(turn_result->best.display_move,
                      sizeof(turn_result->best.display_move),
                      &turn_result->best.move, board, ld);
}

// Fills one row of the move comparison grid. All char* parameters transfer
// ownership to the grid. spread_str may be NULL for non-endgame grids.
static void add_move_comparison_row(StringGrid *move_sg, int row,
                                    const char *label, char *rank_str,
                                    char *move_str, char *leave_str,
                                    char *score_str, char *spread_str,
                                    char *wp_str, char *eq_str, char *steq_str,
                                    char *mist_str, int wp_col, bool is_endgame,
                                    bool show_mistakes) {
  int curr_col = 0;
  string_grid_set_cell(move_sg, row, curr_col++, string_duplicate(label));
  string_grid_set_cell(move_sg, row, curr_col++, rank_str);
  string_grid_set_cell(move_sg, row, curr_col++, move_str);
  string_grid_set_cell(move_sg, row, curr_col++, leave_str);
  string_grid_set_cell(move_sg, row, curr_col++, score_str);
  if (is_endgame) {
    string_grid_set_cell(move_sg, row, curr_col, spread_str);
  } else {
    free(spread_str);
  }
  curr_col = wp_col;
  string_grid_set_cell(move_sg, row, curr_col++, wp_str);
  string_grid_set_cell(move_sg, row, curr_col++, eq_str);
  string_grid_set_cell(move_sg, row, curr_col, steq_str);
  if (show_mistakes) {
    string_grid_set_cell(move_sg, row, curr_col + 1, mist_str);
  } else {
    free(mist_str);
  }
}

// Fills rows 1 (Best), 2 (Actual), and 3 (Diff) of a 4-row move comparison
// grid. Row 0 (header) must be filled by the caller.
// "W", "D" or "L" for a first-win endgame result's sign.
static const char *analyze_result_label(int result) {
  if (result > 0) {
    return "W";
  }
  return result < 0 ? "L" : "D";
}

// The spread cell of an endgame turn's row (NULL for another turn): the
// spread, or for a first-win turn, which knows only results, W, D or L.
static char *analyze_endgame_spread_cell(const TurnResultMove *trm,
                                         bool is_endgame, bool show_results) {
  if (!is_endgame) {
    return NULL;
  }
  if (show_results) {
    return string_duplicate(analyze_result_label(trm->endgame_spread));
  }
  return get_formatted_string("%d", trm->endgame_spread);
}

// The diff row's spread cell: the spread lost, or "-" for a first-win turn.
static char *analyze_endgame_spread_diff_cell(const TurnResultMove *best,
                                              const TurnResultMove *actual,
                                              bool is_endgame,
                                              bool show_results) {
  if (!is_endgame) {
    return NULL;
  }
  if (show_results) {
    return string_duplicate("-");
  }
  return get_formatted_string("%d",
                              best->endgame_spread - actual->endgame_spread);
}

static void add_move_comparison_rows(StringGrid *move_sg, const TurnResult *tr,
                                     const Board *board,
                                     const LetterDistribution *ld,
                                     bool is_endgame, int num_display_plies,
                                     bool show_mistakes) {
  const TurnResultMove *best_trm = &tr->best;
  const TurnResultMove *actual_trm = &tr->actual;
  const Rack *rack = &tr->rack;
  const int wp_col = is_endgame ? 6 : 5;

  const double best_st_eq = move_equity_to_double(&best_trm->move);
  const double actual_st_eq = move_equity_to_double(&actual_trm->move);

  const bool best_has_st_eq = move_has_static_equity(&best_trm->move);
  const bool actual_has_st_eq = move_has_static_equity(&actual_trm->move);

  const double equity_lost = tr->best.equity - tr->actual.equity;
  const double win_pct_lost = compute_win_pct_lost(tr);
  const mistake_size_t mistake_size = compute_mistake_size(tr);

  StringBuilder *sb = string_builder_create();
  // A first-win endgame turn knows each play's result, not its spread.
  const bool show_results = is_endgame && tr->spread_unknown;

  // Best row (row 1): best is always rank 1.
  string_builder_add_move(sb, board, &best_trm->move, ld, false);
  char *best_move_str = string_builder_dump(sb, NULL);
  string_builder_clear(sb);
  string_builder_add_move_leave(sb, rack, &best_trm->move, ld);
  char *best_leave_str = string_builder_dump(sb, NULL);
  string_builder_clear(sb);
  add_move_comparison_row(
      move_sg, 1, "Best", string_duplicate("1"), best_move_str, best_leave_str,
      get_formatted_string("%d",
                           equity_to_int(move_get_score(&best_trm->move))),
      analyze_endgame_spread_cell(best_trm, is_endgame, show_results),
      best_trm->win_pct >= 0.0 ? get_formatted_string("%.2f", best_trm->win_pct)
                               : string_duplicate("-"),
      best_trm->win_pct >= 0.0 ? get_formatted_string("%.2f", best_trm->equity)
                               : string_duplicate("-"),
      is_endgame || !best_has_st_eq ? string_duplicate("-")
                                    : get_formatted_string("%.2f", best_st_eq),
      string_duplicate("-"), wp_col, is_endgame, show_mistakes);

  // Actual row (row 2).
  string_builder_add_move_leave(sb, rack, &actual_trm->move, ld);
  char *actual_leave_str = string_builder_dump(sb, NULL);
  string_builder_clear(sb);
  add_move_comparison_row(
      move_sg, 2, "Actual",
      actual_trm->rank_idx >= 0
          ? get_formatted_string("%d", actual_trm->rank_idx + 1)
          : string_duplicate("-"),
      string_duplicate(tr->actual.display_move), actual_leave_str,
      get_formatted_string("%d",
                           equity_to_int(move_get_score(&actual_trm->move))),
      analyze_endgame_spread_cell(actual_trm, is_endgame, show_results),
      actual_trm->win_pct >= 0.0
          ? get_formatted_string("%.2f", actual_trm->win_pct)
          : string_duplicate("-"),
      actual_trm->win_pct >= 0.0
          ? get_formatted_string("%.2f", actual_trm->equity)
          : string_duplicate("-"),
      is_endgame || !actual_has_st_eq
          ? string_duplicate("-")
          : get_formatted_string("%.2f", actual_st_eq),
      string_duplicate("-"), wp_col, is_endgame, show_mistakes);

  // Diff row (row 3): dashes for R/Mv/Lv; score diff for S[/Spr]; diffs for
  // Wp/Eq/StEq; mistake grade for Mist.
  const int score_diff = equity_to_int(move_get_score(&best_trm->move)) -
                         equity_to_int(move_get_score(&actual_trm->move));
  add_move_comparison_row(
      move_sg, 3, "Diff", string_duplicate("-"), string_duplicate("-"),
      string_duplicate("-"), get_formatted_string("%d", score_diff),
      analyze_endgame_spread_diff_cell(best_trm, actual_trm, is_endgame,
                                       show_results),
      get_formatted_string("%.2f", win_pct_lost),
      tr->equity_unmeasured ? string_duplicate("-")
                            : get_formatted_string("%.2f", equity_lost),
      is_endgame || !best_has_st_eq || !actual_has_st_eq
          ? string_duplicate("-")
          : get_formatted_string("%.2f", best_st_eq - actual_st_eq),
      get_formatted_string("%s (%.2f)", turn_grade_label(tr, mistake_size),
                           mistake_size_to_index(mistake_size)),
      wp_col, is_endgame, show_mistakes);

  // Ply columns: P1-S, P1-BP, P2-S, P2-BP, ...
  // After Wp, Eq, StEq, plus Mist when shown.
  const int ply_start_col = wp_col + (show_mistakes ? 4 : 3);
  for (int ply_idx = 0; ply_idx < num_display_plies; ply_idx++) {
    const int score_col = ply_start_col + ply_idx * 2;
    const int bingo_col = score_col + 1;
    string_grid_set_cell(
        move_sg, 1, score_col,
        get_formatted_string("%.2f", best_trm->ply_score[ply_idx]));
    string_grid_set_cell(
        move_sg, 1, bingo_col,
        get_formatted_string("%.2f", best_trm->ply_bingo_pct[ply_idx]));
    string_grid_set_cell(
        move_sg, 2, score_col,
        get_formatted_string("%.2f", actual_trm->ply_score[ply_idx]));
    string_grid_set_cell(
        move_sg, 2, bingo_col,
        get_formatted_string("%.2f", actual_trm->ply_bingo_pct[ply_idx]));
    string_grid_set_cell(
        move_sg, 3, score_col,
        get_formatted_string("%.2f", best_trm->ply_score[ply_idx] -
                                         actual_trm->ply_score[ply_idx]));
    string_grid_set_cell(
        move_sg, 3, bingo_col,
        get_formatted_string("%.2f", best_trm->ply_bingo_pct[ply_idx] -
                                         actual_trm->ply_bingo_pct[ply_idx]));
  }

  string_builder_destroy(sb);
}

static void write_per_turn_human_readable(
    const TurnResult *turn_result, const GameHistory *game_history,
    const LetterDistribution *ld, const char *report_path,
    const AnalyzeCtx *ctx, int max_num_display_plays, int max_num_display_plies,
    bool show_mistakes, ErrorStack *error_stack) {
  const char *player_name =
      game_history_player_get_nickname(game_history, turn_result->player_index);

  const Board *board = game_get_board(ctx->game);
  char *rack_str = analyze_format_rack(&turn_result->rack, ld);

  StringBuilder *sb = string_builder_create();

  // Header: "--- Event N: <play> <rack> (<player>) ---"
  string_builder_add_formatted_string(
      sb, "--- Event %d: %s %s (%s) ---\n\n", turn_result->turn_number,
      turn_result->actual.display_move, rack_str, player_name);
  free(rack_str);

  const bool is_endgame = turn_result->was_endgame;
  const bool is_peg = turn_result->was_peg;
  const bool is_sim =
      !is_endgame && !is_peg && turn_result->actual.win_pct >= 0.0;

  // Per-turn move grid: label, R, Mv, Lv, S, [Spr (endgame only),] Wp, Eq,
  // StEq, [Mist (when show_mistakes),] [P1-S, P1-BP, P2-S, P2-BP, ... (sim
  // only, up to max_num_display_plies)]. 4 rows: header + best + actual +
  // diff. For endgames: Spr at col 5 (final spread); StEq shows '-'; no ply
  // cols.
  const int num_plies = turn_result->best.num_plies;
  int num_display_plies = 0;
  if (is_sim) {
    num_display_plies =
        max_num_display_plies < num_plies ? max_num_display_plies : num_plies;
  }
  const int num_grid_cols =
      (is_endgame ? 9 : 8) + (show_mistakes ? 1 : 0) + num_display_plies * 2;
  StringGrid *move_sg = string_grid_create(4, num_grid_cols, 2);

  // Header row.
  int curr_row = 0;
  int curr_col = 0;
  string_grid_set_cell(move_sg, curr_row, curr_col++, string_duplicate(""));
  string_grid_set_cell(move_sg, curr_row, curr_col++, string_duplicate("R"));
  string_grid_set_cell(move_sg, curr_row, curr_col++, string_duplicate("Mv"));
  string_grid_set_cell(move_sg, curr_row, curr_col++, string_duplicate("Lv"));
  string_grid_set_cell(move_sg, curr_row, curr_col++, string_duplicate("S"));
  if (is_endgame) {
    string_grid_set_cell(move_sg, curr_row, curr_col++,
                         string_duplicate("Spr"));
  }
  string_grid_set_cell(move_sg, curr_row, curr_col++, string_duplicate("Wp"));
  string_grid_set_cell(move_sg, curr_row, curr_col++, string_duplicate("Eq"));
  string_grid_set_cell(move_sg, curr_row, curr_col++, string_duplicate("StEq"));
  if (show_mistakes) {
    string_grid_set_cell(move_sg, curr_row, curr_col++,
                         string_duplicate("Mist"));
  }
  for (int ply_idx = 0; ply_idx < num_display_plies; ply_idx++) {
    string_grid_set_cell(move_sg, curr_row, curr_col++,
                         get_formatted_string("P%d-S", ply_idx + 1));
    string_grid_set_cell(move_sg, curr_row, curr_col++,
                         get_formatted_string("P%d-BP", ply_idx + 1));
  }

  add_move_comparison_rows(move_sg, turn_result, board, ld, is_endgame,
                           num_display_plies, show_mistakes);

  string_builder_add_string_grid(sb, move_sg, false);
  string_builder_add_string(sb, "\n");
  string_grid_destroy(move_sg);

  // Board state before the actual play (plain text, no colors).
  string_builder_add_game(ctx->game, NULL, NULL, game_history, sb);

  // Sim results, peg results, endgame results, or static move list.
  if (is_sim) {
    char *sim_str = sim_results_get_string(
        ctx->game, ctx->sim_results, max_num_display_plays,
        max_num_display_plies, -1, -1, NULL, 0, false, false, false, NULL);
    string_builder_add_formatted_string(sb, "%s\n", sim_str);
    free(sim_str);
  } else if (is_peg) {
    char *peg_str =
        peg_result_get_string(&ctx->peg_result, ctx->game, false, NULL,
                              PEG_DISPLAY_ROWS, -1, 0, NULL, NULL);
    if (peg_str) {
      string_builder_add_formatted_string(sb, "%s\n", peg_str);
      free(peg_str);
    }
  } else if (is_endgame) {
    const size_t len_before = string_builder_length(sb);
    string_builder_endgame_single_pv(sb, ctx->endgame_results, ctx->game,
                                     game_history, 0);
    if (string_builder_length(sb) > len_before) {
      string_builder_add_string(sb, "\n");
    }
  } else {
    char *ml_str = move_list_get_string(
        ctx->move_list, game_get_board(ctx->game), ld, max_num_display_plays,
        -1, -1, NULL, 0, false, false, true, NULL);
    if (ml_str) {
      string_builder_add_formatted_string(sb, "%s\n", ml_str);
      free(ml_str);
    }
  }

  // Inference result, if available.
  if (turn_result->used_inference) {
    char *infer_str =
        inference_result_get_string(ctx->inference_results, ld, 20, false);
    if (infer_str) {
      string_builder_add_formatted_string(sb, "%s\n", infer_str);
      free(infer_str);
    }
  }

  char *section = string_builder_dump_and_destroy(sb, NULL);
  append_string_to_file(report_path, section, error_stack);
  free(section);
}

static void write_per_turn_csv(const TurnResult *turn_result,
                               const GameHistory *game_history,
                               const LetterDistribution *ld,
                               const char *report_path, bool is_first_turn,
                               bool show_mistakes, ErrorStack *error_stack) {
  StringBuilder *sb = string_builder_create();

  if (is_first_turn) {
    string_builder_add_string(sb, "turn,player,rack,actual,best,equity_lost,"
                                  "win_pct_lost,adjusted_equity_lost");
    if (show_mistakes) {
      string_builder_add_string(sb, ",mistake_size,mistake_index");
    }
    string_builder_add_string(sb, "\n");
  }

  const char *player_name =
      game_history_player_get_nickname(game_history, turn_result->player_index);

  char *rack_str = analyze_format_rack(&turn_result->rack, ld);

  double win_pct_lost;
  double equity_lost;
  double adjusted_equity_lost;
  compute_turn_losses(turn_result, &win_pct_lost, &equity_lost,
                      &adjusted_equity_lost);

  string_builder_add_formatted_string(
      sb, "%d,%s,%s,%s,%s,%.2f,%.2f,%.2f", turn_result->turn_number,
      player_name, rack_str, turn_result->actual.display_move,
      turn_result->actual.rank_idx != 0 ? turn_result->best.display_move : "-",
      equity_lost, win_pct_lost, adjusted_equity_lost);
  if (show_mistakes) {
    const mistake_size_t mistake_size = compute_mistake_size(turn_result);
    string_builder_add_formatted_string(
        sb, ",%s,%.2f", turn_grade_csv_label(turn_result, mistake_size),
        mistake_size_to_index(mistake_size));
  }
  string_builder_add_string(sb, "\n");

  free(rack_str);

  char *section = string_builder_dump_and_destroy(sb, NULL);
  append_string_to_file(report_path, section, error_stack);
  free(section);
}

// Writes the separator before an array's element: a comma after the first.
static void json_write_element_separator(StringBuilder *sb, bool *first) {
  if (!*first) {
    string_builder_add_string(sb, ",");
  }
  *first = false;
}

// Appends one play's object to a JSON array: the move as shown, its score,
// its rank among the plays (1 for the best), and its equity and win% where
// the analysis has them (has_equity false, or a negative win_pct, iterations
// or rank, leaves that field out).
static void json_write_play(StringBuilder *sb, bool *first_play,
                            const char *move_str, int score, bool has_equity,
                            double equity, double win_pct, int64_t iterations,
                            int rank) {
  json_write_element_separator(sb, first_play);
  bool first = true;
  json_write_object_start(sb);
  json_write_string_field(sb, "move", move_str, &first);
  json_write_int_field(sb, "score", score, &first);
  if (has_equity) {
    json_write_double_field(sb, "equity", equity, &first);
  }
  if (win_pct >= 0.0) {
    json_write_double_field(sb, "win", win_pct, &first);
  }
  if (iterations >= 0) {
    json_write_int_field(sb, "iterations", iterations, &first);
  }
  if (rank > 0) {
    json_write_int_field(sb, "rank", rank, &first);
  }
  json_write_object_end(sb);
}

// Writes the best or played move of a turn as an object under key: as
// json_write_play does (has_equity false leaving the equity out), plus, for an
// endgame turn, the final spread (or with spread_unknown, only its sign: 1 a
// win, 0 a draw, -1 a loss).
static void json_write_turn_move(StringBuilder *sb, const char *key,
                                 bool *first, const TurnResultMove *trm,
                                 bool has_equity, bool is_endgame,
                                 bool spread_unknown) {
  json_write_raw_key(sb, key, first);
  bool first_field = true;
  json_write_object_start(sb);
  json_write_string_field(sb, "move", trm->display_move, &first_field);
  json_write_int_field(sb, "score", equity_to_int(move_get_score(&trm->move)),
                       &first_field);
  if (has_equity) {
    json_write_double_field(sb, "equity", trm->equity, &first_field);
  }
  if (trm->win_pct >= 0.0) {
    json_write_double_field(sb, "win", trm->win_pct, &first_field);
  }
  if (trm->rank_idx >= 0) {
    json_write_int_field(sb, "rank", trm->rank_idx + 1, &first_field);
  }
  if (is_endgame) {
    json_write_int_field(sb, spread_unknown ? "result" : "spread",
                         trm->endgame_spread, &first_field);
  }
  json_write_object_end(sb);
}

// Lists a sim turn's simmed plays, best first, up to ANALYSIS_JSON_MAX_PLAYS
// and the play made after them when it ranks lower.
static void json_write_sim_plays(StringBuilder *sb, const AnalyzeCtx *ctx,
                                 const TurnResult *tr,
                                 const LetterDistribution *ld) {
  const Board *board = game_get_board(ctx->game);
  const int num_plays = sim_results_get_number_of_plays(ctx->sim_results);
  bool first_play = true;
  char move_str[sizeof(tr->actual.display_move)];
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    if (play_idx >= ANALYSIS_JSON_MAX_PLAYS &&
        play_idx != tr->actual.rank_idx) {
      continue;
    }
    const SimmedPlay *simmed_play =
        sim_results_get_display_simmed_play(ctx->sim_results, play_idx);
    const Move *move = simmed_play_get_move(simmed_play);
    analyze_format_move(move_str, sizeof(move_str), move, board, ld);
    json_write_play(
        sb, &first_play, move_str, equity_to_int(move_get_score(move)), true,
        stat_get_mean(simmed_play_get_equity_stat(simmed_play)),
        stat_get_mean(simmed_play_get_win_pct_stat(simmed_play)) * 100.0,
        (int64_t)simmed_play_get_num_rollouts(simmed_play), play_idx + 1);
  }
}

// Lists a static turn's plays by equity, as json_write_sim_plays does.
static void json_write_static_plays(StringBuilder *sb, const AnalyzeCtx *ctx,
                                    const TurnResult *tr,
                                    const LetterDistribution *ld) {
  const Board *board = game_get_board(ctx->game);
  const int num_plays = move_list_get_count(ctx->move_list);
  bool first_play = true;
  char move_str[sizeof(tr->actual.display_move)];
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    if (play_idx >= ANALYSIS_JSON_MAX_PLAYS &&
        play_idx != tr->actual.rank_idx) {
      continue;
    }
    const Move *move = move_list_get_move(ctx->move_list, play_idx);
    analyze_format_move(move_str, sizeof(move_str), move, board, ld);
    json_write_play(sb, &first_play, move_str,
                    equity_to_int(move_get_score(move)),
                    move_has_static_equity(move), move_equity_to_double(move),
                    -1.0, -1, play_idx + 1);
  }
}

// What analyzed a turn, as the .analysis.json report names it.
static const char *analysis_kind_name(analysis_type_t analysis_type,
                                      const TurnResult *tr) {
  if (tr->was_peg) {
    return "peg";
  }
  switch (analysis_type) {
  case ANALYSIS_TYPE_STATIC:
    return "static";
  case ANALYSIS_TYPE_ENDGAME:
    return "endgame";
  case ANALYSIS_TYPE_SIM:
  default:
    return "sim";
  }
}

// Appends the analyzed turn's object to ctx->json_turns while the turn's
// plays are still in ctx: its rack, grade and losses, the best and played
// moves, and for a sim or static turn its top plays.
static void analyze_add_turn_json(AnalyzeCtx *ctx, const TurnResult *tr,
                                  const LetterDistribution *ld,
                                  analysis_type_t analysis_type) {
  StringBuilder *sb = ctx->json_turns;
  if (string_builder_length(sb) > 0) {
    string_builder_add_string(sb, ",");
  }
  string_builder_add_string(sb, "\n    ");
  bool first = true;
  json_write_object_start(sb);
  json_write_int_field(sb, "turn", tr->turn_number, &first);
  json_write_int_field(sb, "event", tr->event_idx, &first);
  json_write_int_field(sb, "player", tr->player_index, &first);
  char *rack_str = analyze_format_rack(&tr->rack, ld);
  json_write_string_field(sb, "rack", rack_str, &first);
  free(rack_str);
  json_write_string_field(sb, "kind", analysis_kind_name(analysis_type, tr),
                          &first);
  json_write_int_field(sb, "bag", tr->bag_size, &first);
  double win_pct_lost;
  double equity_lost;
  double adjusted_equity_lost;
  compute_turn_losses(tr, &win_pct_lost, &equity_lost, &adjusted_equity_lost);
  const mistake_size_t mistake_size = compute_mistake_size(tr);
  json_write_string_field(sb, "grade", turn_grade_csv_label(tr, mistake_size),
                          &first);
  json_write_double_field(sb, "wpl", win_pct_lost, &first);
  json_write_double_field(sb, "eql", equity_lost, &first);
  json_write_double_field(sb, "aeql", adjusted_equity_lost, &first);
  json_write_double_field(sb, "mi", mistake_size_to_index(mistake_size),
                          &first);
  const bool is_static = analysis_type == ANALYSIS_TYPE_STATIC;
  json_write_turn_move(sb, "best", &first, &tr->best,
                       !is_static || move_has_static_equity(&tr->best.move),
                       tr->was_endgame, tr->spread_unknown);
  json_write_turn_move(sb, "played", &first, &tr->actual,
                       !is_static || !tr->equity_unmeasured, tr->was_endgame,
                       tr->spread_unknown);
  if (!tr->was_peg && analysis_type == ANALYSIS_TYPE_SIM) {
    json_write_array_start(sb, "plays", &first);
    json_write_sim_plays(sb, ctx, tr, ld);
    json_write_array_end(sb);
  } else if (analysis_type == ANALYSIS_TYPE_STATIC) {
    json_write_array_start(sb, "plays", &first);
    json_write_static_plays(sb, ctx, tr, ld);
    json_write_array_end(sb);
  }
  json_write_object_end(sb);
}

// Sums one player's turns of turn_results: losses, and mistakes by size.
static AnalyzePlayerTotals compute_player_totals(const TurnResult *turn_results,
                                                 int turn_results_count,
                                                 int player_idx) {
  AnalyzePlayerTotals totals = {0};
  for (int result_idx = 0; result_idx < turn_results_count; result_idx++) {
    const TurnResult *turn_result = &turn_results[result_idx];
    if (turn_result->player_index != player_idx) {
      continue;
    }
    totals.turn_count++;
    double win_pct_lost;
    double equity_lost;
    double adjusted_equity_lost;
    compute_turn_losses(turn_result, &win_pct_lost, &equity_lost,
                        &adjusted_equity_lost);
    totals.win_pct_lost += win_pct_lost;
    totals.equity_lost += equity_lost;
    totals.adjusted_equity_lost += adjusted_equity_lost;
    const mistake_size_t mistake_size = compute_mistake_size(turn_result);
    if (mistake_size == MISTAKE_SMALL) {
      totals.small_mistakes++;
    } else if (mistake_size == MISTAKE_MEDIUM) {
      totals.medium_mistakes++;
    } else if (mistake_size == MISTAKE_LARGE) {
      totals.large_mistakes++;
    }
    totals.mistake_index += mistake_size_to_index(mistake_size);
  }
  return totals;
}

// Writes the .analysis.json report of the game analyze_game just analyzed:
// what it was and with which settings, its turns (ctx->json_turns), each
// analyzed player's totals, and whether every turn was analyzed.
static void write_analysis_json(const AnalyzeArgs *args, const AnalyzeCtx *ctx,
                                bool complete, ErrorStack *error_stack) {
  const GameHistory *game_history = args->game_history;
  StringBuilder *sb = string_builder_create();
  bool first = true;
  json_write_object_start(sb);
  json_write_int_field(sb, "version", ANALYSIS_JSON_VERSION, &first);
  json_write_string_field(sb, "writer", "magpie", &first);
  const char *gcg_filename = game_history_get_gcg_filename(game_history);
  json_write_string_field(sb, "gcg", gcg_filename ? gcg_filename : "", &first);
  json_write_string_field(sb, "lexicon",
                          game_history_get_lexicon_name(game_history), &first);
  json_write_string_field(sb, "settings", args->settings_fingerprint, &first);
  json_write_array_start(sb, "players", &first);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (player_idx > 0) {
      string_builder_add_string(sb, ",");
    }
    json_write_quoted(
        sb, game_history_player_get_nickname(game_history, player_idx));
  }
  json_write_array_end(sb);
  json_write_array_start(sb, "analyzed", &first);
  string_builder_add_formatted_string(
      sb, "%s,%s", args->analyze_players[0] ? "true" : "false",
      args->analyze_players[1] ? "true" : "false");
  json_write_array_end(sb);
  json_write_array_start(sb, "turns", &first);
  string_builder_add_string(sb, string_builder_peek(ctx->json_turns));
  string_builder_add_string(sb, "\n");
  json_write_array_end(sb);
  json_write_array_start(sb, "totals", &first);
  bool first_totals = true;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (!args->analyze_players[player_idx]) {
      continue;
    }
    const AnalyzePlayerTotals totals = compute_player_totals(
        ctx->turn_results, ctx->turn_results_count, player_idx);
    json_write_element_separator(sb, &first_totals);
    string_builder_add_string(sb, "\n    ");
    bool first_field = true;
    json_write_object_start(sb);
    json_write_int_field(sb, "player", player_idx, &first_field);
    json_write_int_field(sb, "turns", totals.turn_count, &first_field);
    json_write_double_field(sb, "wpl", totals.win_pct_lost, &first_field);
    json_write_double_field(sb, "eql", totals.equity_lost, &first_field);
    json_write_double_field(sb, "aeql", totals.adjusted_equity_lost,
                            &first_field);
    json_write_int_field(sb, "small", totals.small_mistakes, &first_field);
    json_write_int_field(sb, "medium", totals.medium_mistakes, &first_field);
    json_write_int_field(sb, "large", totals.large_mistakes, &first_field);
    json_write_double_field(sb, "mi", totals.mistake_index, &first_field);
    json_write_object_end(sb);
  }
  string_builder_add_string(sb, "\n");
  json_write_array_end(sb);
  json_write_raw_key(sb, "complete", &first);
  string_builder_add_string(sb, complete ? "true" : "false");
  string_builder_add_string(sb, "}\n");
  char *json = string_builder_dump_and_destroy(sb, NULL);
  write_string_to_file(args->json_path, "wb", json, error_stack);
  free(json);
}

bool analysis_json_read_totals(const char *json_text,
                               const char *settings_fingerprint,
                               const bool analyze_players[2],
                               AnalyzePlayerTotals totals[2]) {
  ErrorStack *error_stack = error_stack_create();
  const JsonValue *root = json_parse(json_text, error_stack);
  const bool parsed = error_stack_is_empty(error_stack);
  error_stack_destroy(error_stack);
  if (!parsed) {
    json_destroy(root);
    return false;
  }
  const char *settings = json_get_string_or_null(root, "settings");
  const JsonValue *analyzed = json_object_get(root, "analyzed");
  bool reusable =
      json_get_int_or(root, "version", 0) == ANALYSIS_JSON_VERSION &&
      json_get_bool_or(root, "complete", false) && settings &&
      settings_fingerprint && strings_equal(settings, settings_fingerprint) &&
      json_array_length(analyzed) == 2;
  AnalyzePlayerTotals parsed_totals[2] = {{0}, {0}};
  bool has_totals[2] = {false, false};
  const JsonValue *totals_array = json_object_get(root, "totals");
  const int num_totals = json_array_length(totals_array);
  for (int totals_idx = 0; reusable && totals_idx < num_totals; totals_idx++) {
    const JsonValue *entry = json_array_get(totals_array, totals_idx);
    const int player_idx = json_get_int_or(entry, "player", -1);
    if (player_idx != 0 && player_idx != 1) {
      continue;
    }
    AnalyzePlayerTotals *player_totals = &parsed_totals[player_idx];
    player_totals->turn_count = json_get_int_or(entry, "turns", 0);
    player_totals->win_pct_lost = json_get_double_or(entry, "wpl", 0.0);
    player_totals->equity_lost = json_get_double_or(entry, "eql", 0.0);
    player_totals->adjusted_equity_lost =
        json_get_double_or(entry, "aeql", 0.0);
    player_totals->small_mistakes = json_get_int_or(entry, "small", 0);
    player_totals->medium_mistakes = json_get_int_or(entry, "medium", 0);
    player_totals->large_mistakes = json_get_int_or(entry, "large", 0);
    player_totals->mistake_index = json_get_double_or(entry, "mi", 0.0);
    has_totals[player_idx] = true;
  }
  for (int player_idx = 0; reusable && player_idx < 2; player_idx++) {
    if (analyze_players[player_idx] && !has_totals[player_idx]) {
      reusable = false;
    }
  }
  json_destroy(root);
  if (!reusable) {
    return false;
  }
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (analyze_players[player_idx]) {
      totals[player_idx] = parsed_totals[player_idx];
    }
  }
  return true;
}

// Fills one data row of the analysis summary grid for turn_result and updates
// running totals. Replays game state to event_idx so that board-resolved move
// strings are accurate.
static void add_summary_event_row(
    StringGrid *sg, int row, const TurnResult *tr, GameHistory *game_history,
    Game *game, const LetterDistribution *ld, int player_turn_number,
    double *total_equity_lost, double *total_win_pct_lost,
    double *total_adjusted_equity_lost, double *total_mistake_index,
    bool show_mistakes, ErrorStack *error_stack) {
  game_play_n_events(game_history, game, tr->event_idx, false, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    log_fatal("unexpected error replaying game history events for summary "
              "table: %d",
              (int)error_stack_top(error_stack));
  }
  game_history_goto(game_history, tr->event_idx, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    log_fatal("unexpected error updating game history current event for "
              "summary table: %d",
              (int)error_stack_top(error_stack));
  }

  const char *player_name =
      game_history_player_get_nickname(game_history, tr->player_index);

  double win_pct_lost;
  double equity_lost;
  double adjusted_equity_lost;
  compute_turn_losses(tr, &win_pct_lost, &equity_lost, &adjusted_equity_lost);
  const double mistake_index =
      show_mistakes ? mistake_size_to_index(compute_mistake_size(tr)) : 0.0;

  int curr_col = 0;
  string_grid_set_cell(sg, row, curr_col++,
                       get_formatted_string("%d", tr->turn_number));
  string_grid_set_cell(sg, row, curr_col++,
                       get_formatted_string("%d", player_turn_number));
  string_grid_set_cell(sg, row, curr_col++, string_duplicate(player_name));
  string_grid_set_cell(sg, row, curr_col++, analyze_format_rack(&tr->rack, ld));
  string_grid_set_cell(sg, row, curr_col++,
                       string_duplicate(tr->actual.display_move));
  string_grid_set_cell(sg, row, curr_col++,
                       tr->actual.rank_idx != 0
                           ? string_duplicate(tr->best.display_move)
                           : string_duplicate("-"));
  string_grid_set_cell(sg, row, curr_col++,
                       get_formatted_string("%.2f", win_pct_lost));
  string_grid_set_cell(sg, row, curr_col++,
                       tr->equity_unmeasured
                           ? string_duplicate("-")
                           : get_formatted_string("%.2f", equity_lost));
  string_grid_set_cell(
      sg, row, curr_col++,
      tr->equity_unmeasured
          ? string_duplicate("-")
          : get_formatted_string("%.2f", adjusted_equity_lost));
  if (show_mistakes) {
    string_grid_set_cell(sg, row, curr_col++,
                         get_formatted_string("%.2f", mistake_index));
  }

  if (tr->note_str) {
    char *trimmed_note = string_duplicate(tr->note_str);
    trim_whitespace(trimmed_note);
    const size_t note_len = string_length(trimmed_note);
    if ((int)note_len > ANALYZE_NOTE_TRUNCATE_LEN) {
      char *truncated =
          get_substring(trimmed_note, 0, ANALYZE_NOTE_TRUNCATE_LEN);
      char *with_ellipsis = get_formatted_string("%s...", truncated);
      free(truncated);
      free(trimmed_note);
      string_grid_set_cell(sg, row, curr_col, with_ellipsis);
    } else {
      string_grid_set_cell(sg, row, curr_col, trimmed_note);
    }
  } else {
    string_grid_set_cell(sg, row, curr_col, string_duplicate(""));
  }

  *total_equity_lost += equity_lost;
  *total_win_pct_lost += win_pct_lost;
  *total_adjusted_equity_lost += adjusted_equity_lost;
  *total_mistake_index += mistake_index;
}

// Writes a game summary table for turns matching player_filter.
// player_filter == -1 means include all players (combined summary).
// matching_count is pre-computed by the caller from per-game turn tracking.
static void
write_analysis_summary(GameHistory *game_history, const LetterDistribution *ld,
                       const TurnResult *turn_results, int num_turn_results,
                       const char *report_path, int player_filter,
                       int matching_count, Game *game, bool show_mistakes,
                       ErrorStack *error_stack) {
  if (matching_count == 0) {
    return;
  }

  StringBuilder *header_sb = string_builder_create();
  if (player_filter == -1) {
    string_builder_add_string(header_sb, "\n=== Combined Game Summary ===\n\n");
  } else {
    const char *player_name =
        game_history_player_get_nickname(game_history, player_filter);
    string_builder_add_formatted_string(
        header_sb, "\n=== Game Summary: %s ===\n\n", player_name);
  }
  char *header_str = string_builder_dump_and_destroy(header_sb, NULL);
  append_string_to_file(report_path, header_str, error_stack);
  free(header_str);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const int num_rows = matching_count + 3; // header + data rows + Total + Avg
  const int num_cols = ANALYZE_SUMMARY_COLS_BASE + (show_mistakes ? 1 : 0);
  StringGrid *sg =
      string_grid_create(num_rows, num_cols, ANALYZE_SUMMARY_COL_PADDING);

  int curr_row = 0;
  int curr_col = 0;
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("T"));
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("PT"));
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("P"));
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Rack"));
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Actual"));
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Best"));
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("WPL"));
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("EqL"));
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("AEqL"));
  if (show_mistakes) {
    string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("MI"));
  }
  string_grid_set_cell(sg, curr_row, curr_col, string_duplicate("Note"));

  double total_equity_lost = 0;
  double total_win_pct_lost = 0.0;
  double total_adjusted_equity_lost = 0.0;
  double total_mistake_index = 0.0;
  int mistake_counts[4] = {0, 0, 0, 0}; // indexed by mistake_size_t
  int play_mark_counts[3] = {0, 0, 0};  // indexed by play_mark_t
  int grid_row = 1;
  int player_turn_counts[2] = {0, 0};

  for (int result_idx = 0; result_idx < num_turn_results; result_idx++) {
    const TurnResult *tr = &turn_results[result_idx];
    player_turn_counts[tr->player_index]++;
    if (player_filter != -1 && tr->player_index != player_filter) {
      continue;
    }
    if (show_mistakes) {
      mistake_counts[compute_mistake_size(tr)]++;
      play_mark_counts[tr->play_mark]++;
    }
    add_summary_event_row(sg, grid_row, tr, game_history, game, ld,
                          player_turn_counts[tr->player_index],
                          &total_equity_lost, &total_win_pct_lost,
                          &total_adjusted_equity_lost, &total_mistake_index,
                          show_mistakes, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      log_fatal("unexpected error adding row to analysis summary grid: %d",
                (int)error_stack_top(error_stack));
    }
    grid_row++;
  }

  const double avg_equity = total_equity_lost / (double)matching_count;
  const double avg_win_pct = total_win_pct_lost / (double)matching_count;
  const double avg_adjusted_equity =
      total_adjusted_equity_lost / (double)matching_count;
  const double avg_mistake_index = total_mistake_index / (double)matching_count;

  // Total row: label in Best column, values in WPL, EqL, AEqL, and (when
  // shown) MI columns.
  curr_row = matching_count + 1;
  curr_col = 5;
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Total"));
  string_grid_set_cell(sg, curr_row, curr_col++,
                       get_formatted_string("%.2f", total_win_pct_lost));
  string_grid_set_cell(sg, curr_row, curr_col++,
                       get_formatted_string("%.2f", total_equity_lost));
  if (show_mistakes) {
    string_grid_set_cell(
        sg, curr_row, curr_col++,
        get_formatted_string("%.2f", total_adjusted_equity_lost));
    string_grid_set_cell(sg, curr_row, curr_col,
                         get_formatted_string("%.2f", total_mistake_index));
  } else {
    string_grid_set_cell(
        sg, curr_row, curr_col,
        get_formatted_string("%.2f", total_adjusted_equity_lost));
  }
  // Avg row: label in Best column, values in WPL, EqL, AEqL, and (when
  // shown) MI columns.
  curr_row++;
  curr_col = 5;
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Avg"));
  string_grid_set_cell(sg, curr_row, curr_col++,
                       get_formatted_string("%.2f", avg_win_pct));
  string_grid_set_cell(sg, curr_row, curr_col++,
                       get_formatted_string("%.2f", avg_equity));
  if (show_mistakes) {
    string_grid_set_cell(sg, curr_row, curr_col++,
                         get_formatted_string("%.2f", avg_adjusted_equity));
    string_grid_set_cell(sg, curr_row, curr_col,
                         get_formatted_string("%.2f", avg_mistake_index));
  } else {
    string_grid_set_cell(sg, curr_row, curr_col,
                         get_formatted_string("%.2f", avg_adjusted_equity));
  }

  StringBuilder *sb = string_builder_create();
  string_builder_add_string_grid(sb, sg, false);
  if (show_mistakes) {
    string_builder_add_formatted_string(
        sb,
        "\nMistakes: %d small, %d medium, %d large (MI %.2f); %d brilliant "
        "(!!), %d great (!)\n",
        mistake_counts[MISTAKE_SMALL], mistake_counts[MISTAKE_MEDIUM],
        mistake_counts[MISTAKE_LARGE], total_mistake_index,
        play_mark_counts[PLAY_MARK_BRILLIANT],
        play_mark_counts[PLAY_MARK_GREAT]);
  }
  char *section = string_builder_dump_and_destroy(sb, NULL);
  append_string_to_file(report_path, section, error_stack);
  free(section);

  string_grid_destroy(sg);
}

// An exchange's tiles come in the move generator's order, so that the move is
// found among the generated ones whatever order the record gives them in.
Move analyze_get_move_or_pass_if_phony(const ValidatedMoves *vms) {
  if (validated_moves_is_phony(vms, 0)) {
    Move pass_move;
    move_set_as_pass(&pass_move);
    if_only_keep_swap(validated_moves_get_if_only(vms), &pass_move);
    return pass_move;
  }
  Move move = *validated_moves_get_move(vms, 0);
  move_sort_exchange_tiles(&move);
  return move;
}

// Generates moves for the current game state, then ensures the actual move
// appears in the heap. If the move is a phony (opponent would challenge it
// off), the effective actual move is treated as a pass. On an opening move of
// a transposable board, replaces the movegen-generated horizontal equivalent
// with the actual vertical play while preserving the computed equity.
// Returns a GenMovesResult with the actual move pointer and its pre-sort heap
// index (heap_idx == -1 if the move was inserted rather than generated).
static GenMovesResult
analyze_gen_moves_with_actual(AnalyzeCtx *ctx, const ValidatedMoves *vms,
                              bool vertical_opening_is_transposable) {
  Move actual_move_or_pass_if_phony = analyze_get_move_or_pass_if_phony(vms);

  move_list_reset(ctx->move_list);
  const MoveGenArgs gen_args = {
      .game = ctx->game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = ctx->move_list,
  };
  generate_moves(&gen_args);

  // Check whether the actual move is already in the generated heap.
  // On the opening move of a transposable board, also accept the horizontal
  // equivalent of a vertical play: replace it in-place so the player's actual
  // move (with its position and direction) is used for display while keeping
  // the movegen-computed equity intact for accurate ranking.
  const int move_count = move_list_get_count(ctx->move_list);
  int actual_move_heap_idx = -1;
  for (int move_idx = 0; move_idx < move_count; move_idx++) {
    if (compare_moves_without_equity(
            move_list_get_move(ctx->move_list, move_idx),
            &actual_move_or_pass_if_phony, true) == -1) {
      actual_move_heap_idx = move_idx;
      break;
    }
    if (vertical_opening_is_transposable &&
        board_get_tiles_played(game_get_board(ctx->game)) == 0 &&
        moves_are_transposed(move_list_get_move(ctx->move_list, move_idx),
                             &actual_move_or_pass_if_phony)) {
      Move *gen_move = move_list_get_move(ctx->move_list, move_idx);
      const Equity gen_equity = move_get_equity(gen_move);
      move_copy(gen_move, &actual_move_or_pass_if_phony);
      move_set_equity(gen_move, gen_equity);
      actual_move_heap_idx = move_idx;
      break;
    }
  }
  if (actual_move_heap_idx >= 0) {
    return (GenMovesResult){.heap_idx = actual_move_heap_idx,
                            .actual_move_or_pass_if_phony =
                                actual_move_or_pass_if_phony};
  }
  if (move_list_get_count(ctx->move_list) ==
      move_list_get_capacity(ctx->move_list)) {
    move_list_pop_move(ctx->move_list);
  }
  move_list_add_move(ctx->move_list, &actual_move_or_pass_if_phony);
  return (GenMovesResult){.heap_idx = -1,
                          .actual_move_or_pass_if_phony =
                              actual_move_or_pass_if_phony};
}

// Analyzes a single turn statically (sim_plies == 0): generates moves, finds
// the best, and records equity lost against the actual play.
static void analyze_with_static(const GameEvent *event, TurnResult *turn_result,
                                const GameHistory *game_history,
                                const LetterDistribution *ld,
                                const char *report_path, AnalyzeCtx *ctx,
                                int max_num_display_plays, bool human_readable,
                                bool show_mistakes, bool is_first_analyzed_turn,
                                bool vertical_opening_is_transposable,
                                ErrorStack *error_stack) {
  const ValidatedMoves *vms = game_event_get_vms(event);
  const GenMovesResult gmr =
      analyze_gen_moves_with_actual(ctx, vms, vertical_opening_is_transposable);

  // Sort into descending equity order: index 0 is the best move.
  move_list_sort_moves(ctx->move_list);

  // Find the actual move in the sorted list to get its 0-based rank.
  const int sorted_count = move_list_get_count(ctx->move_list);
  int actual_move_rank_idx = -1;
  for (int rank_idx = 0; rank_idx < sorted_count; rank_idx++) {
    if (compare_moves_without_equity(
            move_list_get_move(ctx->move_list, rank_idx),
            &gmr.actual_move_or_pass_if_phony, true) == -1) {
      actual_move_rank_idx = rank_idx;
      break;
    }
  }
  if (actual_move_rank_idx < 0) {
    log_fatal(
        "failed to find actual move in heap after generation, insertion, and "
        "sorting");
  }

  const Move *actual_move =
      move_list_get_move(ctx->move_list, actual_move_rank_idx);
  turn_result->actual.move = gmr.actual_move_or_pass_if_phony;
  turn_result->actual.win_pct = -1.0;
  turn_result->actual.rank_idx = actual_move_rank_idx;
  turn_result->actual.equity = move_equity_to_double(actual_move);
  turn_result->equity_unmeasured = !move_has_static_equity(actual_move);

  const Move *best_move = move_list_get_move(ctx->move_list, 0);
  if (move_get_equity(best_move) == move_get_equity(actual_move)) {
    // Actual is the best move; best is a copy of actual.
    turn_result->best = turn_result->actual;
  } else {
    turn_result->best.move = *best_move;
    turn_result->best.win_pct = -1.0;
    turn_result->best.rank_idx = 0;
    turn_result->best.equity = move_equity_to_double(best_move);
    populate_best_display_move(turn_result, game_get_board(ctx->game), ld);
  }
  turn_result->was_endgame = false;
  turn_result->used_inference = false;

  if (human_readable) {
    write_per_turn_human_readable(turn_result, game_history, ld, report_path,
                                  ctx, max_num_display_plays, 0, show_mistakes,
                                  error_stack);
  } else {
    write_per_turn_csv(turn_result, game_history, ld, report_path,
                       is_first_analyzed_turn, show_mistakes, error_stack);
  }
}

// How far the actual play is behind the best by plain static equity (score
// and leave, without PAT, the pool shift or pre-endgame adjustments), in
// points.
static double analyze_plain_static_gap(AnalyzeCtx *ctx, const Move *actual,
                                       bool vertical_opening_is_transposable) {
  if (!ctx->plain_game) {
    ctx->plain_game = game_duplicate(ctx->game);
    ctx->plain_move_list = move_list_create(ANALYZE_PLAIN_STATIC_MOVES);
  }
  plain_static_generate(ctx->game, ctx->plain_game, ctx->plain_move_list);
  const bool opening = vertical_opening_is_transposable &&
                       board_get_tiles_played(game_get_board(ctx->game)) == 0;
  return plain_static_gap(ctx->plain_move_list, actual, opening);
}

// The highest mean equity among the plays a sim kept.
static double analyze_top_sim_equity(const SimResults *sim_results) {
  double top = -DBL_MAX;
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const double equity = stat_get_mean(simmed_play_get_equity_stat(
        sim_results_get_simmed_play(sim_results, play_idx)));
    if (equity > top) {
      top = equity;
    }
  }
  return top;
}

// Whether an optimal sim turn's play may be marked great or brilliant. With
// the result all but certain (the best play's win chance within
// MISTAKE_DECIDED_WIN_PCT of 0 or 100), every play wins or loses as surely,
// so only one within MISTAKE_DECIDED_EQUITY_OPTIMAL_MAX of the highest equity
// any simmed play had may be: otherwise a play losing 30 equity in a decided
// game, near the end, would be brilliant for being far down the plain
// static ranking.
static bool analyze_sim_play_markable(const TurnResult *tr,
                                      const SimResults *sim_results) {
  const bool certain = tr->best.win_pct < MISTAKE_DECIDED_WIN_PCT ||
                       tr->best.win_pct > 100.0 - MISTAKE_DECIDED_WIN_PCT;
  return !certain || analyze_top_sim_equity(sim_results) - tr->actual.equity <
                         MISTAKE_DECIDED_EQUITY_OPTIMAL_MAX;
}

// The mark a sim turn's play earns when the turn is optimal: great or
// brilliant when it was far enough down the plain static ranking.
static play_mark_t analyze_play_mark(AnalyzeCtx *ctx, const Move *actual,
                                     bool vertical_opening_is_transposable) {
  const double gap =
      analyze_plain_static_gap(ctx, actual, vertical_opening_is_transposable);
  if (gap >= BRILLIANT_PLAY_STATIC_GAP) {
    return PLAY_MARK_BRILLIANT;
  }
  if (gap >= GREAT_PLAY_STATIC_GAP) {
    return PLAY_MARK_GREAT;
  }
  return PLAY_MARK_NONE;
}

// Gives the sim the settings of a sim with RLAMC or without.
static void analyze_set_sim_settings(SimArgs *sim_args,
                                     const AnalyzeSimSettings *settings) {
  sim_args->rlamc_args = settings->rlamc_args;
  sim_args->lamc_args.max_evaluated = settings->lamc_max_evaluated;
  sim_args->lamc_args.max_rounds = settings->lamc_max_rounds;
  sim_args->bai_options.sample_minimum = settings->sample_minimum;
  sim_args->bai_options.time_limit_seconds = settings->time_limit_seconds;
}

// Analyzes a single turn using simulation. The sim_args in analyze_args must
// already be partially filled (thread_control, win_pcts, num_plays, etc.);
// this function sets the per-turn fields (game, move_list, known_opp_rack,
// inference_results) before calling simulate.
static void analyze_with_sim(const GameEvent *event, TurnResult *turn_result,
                             const GameHistory *game_history,
                             const LetterDistribution *ld,
                             const char *report_path, AnalyzeCtx *ctx,
                             AnalyzeArgs *args, bool is_first_analyzed_turn,
                             bool vertical_opening_is_transposable,
                             ErrorStack *error_stack) {
  const ValidatedMoves *vms = game_event_get_vms(event);
  const GenMovesResult gmr =
      analyze_gen_moves_with_actual(ctx, vms, vertical_opening_is_transposable);
  // The sim samples its plays in list order, and one stopped early has
  // sampled only the first of them, so they go in best static equity first.
  // (Generated moves come as a min-heap, whose first entry is the worst play
  // kept.)
  move_list_sort_moves(ctx->move_list);

  // The actual move's place in the sorted list, for BAI's arm_avoid_prune.
  const int move_count = move_list_get_count(ctx->move_list);
  int actual_move_idx = -1;
  for (int move_idx = 0; move_idx < move_count; move_idx++) {
    if (compare_moves_without_equity(
            move_list_get_move(ctx->move_list, move_idx),
            &gmr.actual_move_or_pass_if_phony, true) == -1) {
      actual_move_idx = move_idx;
      break;
    }
  }
  if (actual_move_idx < 0) {
    log_fatal(
        "failed to find actual move in list after generation and insertion");
  }

  const int player_on_turn_index = game_get_player_on_turn_index(ctx->game);
  Rack *known_opp_rack =
      player_get_rack(game_get_player(ctx->game, 1 - player_on_turn_index));

  // Suppress inference when the opponent's rack is already fully known, or
  // when the opponent just played a full rack (their leave was empty so there
  // is nothing to infer from). A pass doesn't need to be special-cased here:
  // infer() returns an empty, valid result for it (see inference.c).
  const bool opp_rack_fully_known =
      rack_get_total_letters(known_opp_rack) == RACK_SIZE;

  const int opponent_index = 1 - player_on_turn_index;
  bool opp_played_full_rack = false;
  for (int search_idx = turn_result->event_idx - 1; search_idx >= 0;
       search_idx--) {
    const GameEvent *opp_event =
        game_history_get_event(game_history, search_idx);
    const game_event_t opp_event_type = game_event_get_type(opp_event);
    if (opp_event_type != GAME_EVENT_TILE_PLACEMENT_MOVE &&
        opp_event_type != GAME_EVENT_EXCHANGE &&
        opp_event_type != GAME_EVENT_PASS) {
      continue;
    }
    if (game_event_get_player_index(opp_event) != opponent_index) {
      continue;
    }
    if (opp_event_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      const ValidatedMoves *opp_vms = game_event_get_vms(opp_event);
      const Move *opp_move = validated_moves_get_move(opp_vms, 0);
      opp_played_full_rack = (move_get_tiles_played(opp_move) == RACK_SIZE);
    }
    break;
  }

  // Set per-turn fields then simulate.
  args->sim_args.game = ctx->game;
  args->sim_args.move_list = ctx->move_list;
  args->sim_args.known_opp_rack = known_opp_rack;
  args->sim_args.inference_results = ctx->inference_results;
  const bool original_infer_arg = args->sim_args.use_inference;
  const bool use_inference_for_this_turn =
      inference_supports_variant(ctx->game) && original_infer_arg &&
      turn_result->event_idx > 0 && !opp_rack_fully_known &&
      !opp_played_full_rack;
  args->sim_args.use_inference = use_inference_for_this_turn;

  // When inference is enabled, pre-set nontarget_known_rack to the current
  // player's actual GCG rack before calling simulate. Without this,
  // populate_inference_args_with_game_history would copy the nontarget
  // player's rack from the replayed game state, which is empty (their tiles
  // are in the bag at that point). An empty nontarget rack lets inference
  // enumerate leaves that include tiles the current player actually holds,
  // causing set_random_rack to fatally fail when simulation tries to draw
  // those tiles from the bag. populate_inference_args_with_game_history only
  // overwrites nontarget_known_rack when it is empty, so pre-setting it here
  // prevents that override while leaving all other callers unaffected.
  if (use_inference_for_this_turn) {
    rack_copy(args->sim_args.inference_args.nontarget_known_rack,
              &turn_result->rack);
  }

  // RLAMC from -arlamcbag tiles in the bag down.
  analyze_set_sim_settings(&args->sim_args,
                           turn_result->bag_size <= args->rlamc_max_bag
                               ? &args->rlamc_sim
                               : &args->rlamc_off_sim);

  // Designate the player's actual move as not prunable so BAI always fully
  // simulates it.
  args->sim_args.bai_options.arm_avoid_prune = &actual_move_idx;
  args->sim_args.bai_options.num_arm_avoid_prune = 1;

  simulate(&args->sim_args, &ctx->sim_ctx, ctx->sim_results, error_stack);

  args->sim_args.bai_options.arm_avoid_prune = NULL;
  args->sim_args.bai_options.num_arm_avoid_prune = 0;
  args->sim_args.use_inference = original_infer_arg;
  analyze_set_sim_settings(&args->sim_args, &args->rlamc_off_sim);

  // Reset inference racks so they do not carry over to the next turn.
  if (use_inference_for_this_turn) {
    rack_reset(args->sim_args.inference_args.nontarget_known_rack);
    rack_reset(args->sim_args.inference_args.target_known_rack);
  }
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  sim_results_lock_and_sort_display_simmed_plays(ctx->sim_results);
  sim_results_unlock_display_infos(ctx->sim_results);

  const SimmedPlay *best_sp =
      sim_results_get_display_simmed_play(ctx->sim_results, 0);
  // To silence static warnings about best_sp potentially being NULL, even
  // though it should never be if simulation succeeded and returned no errors.
  assert(best_sp != NULL);
  const SimmedPlay *actual_sp = NULL;

  // The sim can hold more plays than the move list: with -lamc, the plays
  // the search hands on, and the actual play after them when the search left
  // it out.
  const int num_simmed_plays =
      sim_results_get_number_of_plays(ctx->sim_results);
  int actual_display_idx = -1;
  for (int sp_idx = 0; sp_idx < num_simmed_plays; sp_idx++) {
    const SimmedPlay *sp =
        sim_results_get_display_simmed_play(ctx->sim_results, sp_idx);
    const Move *sp_move = simmed_play_get_move(sp);
    if (compare_moves_without_equity(sp_move, &gmr.actual_move_or_pass_if_phony,
                                     true) == -1) {
      actual_sp = sp;
      actual_display_idx = sp_idx;
      break;
    }
  }

  if (actual_sp == NULL) {
    log_fatal("failed to find actual move in simmed plays after simulation");
  }
  // To silence static warnings about actual_sp potentially being NULL, even
  // though this is impossible due to the above check and fatal log.
  assert(actual_sp != NULL);

  turn_result->actual.move = gmr.actual_move_or_pass_if_phony;
  turn_result->actual.win_pct =
      stat_get_mean(simmed_play_get_win_pct_stat(actual_sp)) * 100.0;
  turn_result->actual.equity =
      stat_get_mean(simmed_play_get_equity_stat(actual_sp));
  turn_result->actual.rank_idx = actual_display_idx;

  const int num_plies = sim_results_get_num_plies(ctx->sim_results);
  turn_result->actual.num_plies = num_plies;
  for (int ply_idx = 0; ply_idx < num_plies; ply_idx++) {
    turn_result->actual.ply_score[ply_idx] =
        stat_get_mean(simmed_play_get_score_stat(actual_sp, ply_idx));
    turn_result->actual.ply_bingo_pct[ply_idx] =
        stat_get_mean(simmed_play_get_bingo_stat(actual_sp, ply_idx)) * 100.0;
  }

  turn_result->best.rank_idx = 0;
  if (best_sp == actual_sp) {
    // Actual is the best move; best is a copy of actual.
    turn_result->best = turn_result->actual;
  } else {
    turn_result->best.move = *simmed_play_get_move(best_sp);
    turn_result->best.win_pct =
        stat_get_mean(simmed_play_get_win_pct_stat(best_sp)) * 100.0;
    turn_result->best.equity =
        stat_get_mean(simmed_play_get_equity_stat(best_sp));
    turn_result->best.rank_idx = 0;
    turn_result->best.num_plies = num_plies;
    for (int ply_idx = 0; ply_idx < num_plies; ply_idx++) {
      turn_result->best.ply_score[ply_idx] =
          stat_get_mean(simmed_play_get_score_stat(best_sp, ply_idx));
      turn_result->best.ply_bingo_pct[ply_idx] =
          stat_get_mean(simmed_play_get_bingo_stat(best_sp, ply_idx)) * 100.0;
    }
    populate_best_display_move(turn_result, game_get_board(ctx->game), ld);
  }
  turn_result->was_endgame = false;
  turn_result->used_inference = use_inference_for_this_turn;
  turn_result->play_mark = PLAY_MARK_NONE;
  if (compute_mistake_size(turn_result) == MISTAKE_NONE &&
      analyze_sim_play_markable(turn_result, ctx->sim_results)) {
    turn_result->play_mark =
        analyze_play_mark(ctx, &gmr.actual_move_or_pass_if_phony,
                          vertical_opening_is_transposable);
  }

  if (args->human_readable) {
    write_per_turn_human_readable(turn_result, game_history, ld, report_path,
                                  ctx, args->max_num_display_plays,
                                  args->sim_args.max_num_display_plies,
                                  args->show_mistakes, error_stack);
  } else {
    write_per_turn_csv(turn_result, game_history, ld, report_path,
                       is_first_analyzed_turn, args->show_mistakes,
                       error_stack);
  }
}

static void set_turn_result_endgame_move(TurnResultMove *turn_result_move,
                                         const Move *move, const int value,
                                         const int spread, const int rank_idx) {

  turn_result_move->move = *move;
  turn_result_move->endgame_value = value;
  turn_result_move->endgame_spread = spread;
  if (spread > 0) {
    turn_result_move->win_pct = 100.0;
  } else if (spread < 0) {
    turn_result_move->win_pct = 0.0;
  } else {
    turn_result_move->win_pct = 50.0;
  }
  turn_result_move->equity = (double)turn_result_move->endgame_value;
  turn_result_move->rank_idx = rank_idx;
}

// Analyzes a single turn using the endgame solver. The endgame_args in
// analyze_args must already be partially filled; this function sets the
// per-turn game field before calling endgame_solve.
static void analyze_with_endgame(const GameEvent *event,
                                 TurnResult *turn_result,
                                 const GameHistory *game_history,
                                 const LetterDistribution *ld,
                                 const char *report_path, AnalyzeCtx *ctx,
                                 AnalyzeArgs *args, bool is_first_analyzed_turn,
                                 ErrorStack *error_stack) {
  const ValidatedMoves *vms = game_event_get_vms(event);
  Move actual_move_or_pass_if_phony = analyze_get_move_or_pass_if_phony(vms);

  // actual_move asks the solver to guarantee an exact (non-pruned) value for
  // the move actually played, in the same search that finds the best move,
  // so no second endgame_solve call is needed to evaluate it.
  args->endgame_args.game = ctx->game;
  args->endgame_args.actual_move = &actual_move_or_pass_if_phony;
  endgame_solve(&ctx->endgame_ctx, &args->endgame_args, ctx->endgame_results,
                error_stack);
  args->endgame_args.actual_move = NULL;
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const PVLine *best_pvline =
      endgame_results_get_pvline(ctx->endgame_results, ENDGAME_RESULT_BEST);
  // A first-win solve decided at the root by a stored bound keeps no line.
  // When the play made has the best result, it is as good a best play as
  // any; otherwise the turn is solved again with a full window for one.
  bool played_is_best = false;
  if (best_pvline->num_moves == 0 && args->endgame_args.first_win &&
      endgame_results_get_actual_move_found(ctx->endgame_results)) {
    const int best_spread = endgame_results_get_spread(
        ctx->endgame_results, ENDGAME_RESULT_BEST, ctx->game);
    const int actual_spread = endgame_results_get_spread(
        ctx->endgame_results, ENDGAME_RESULT_ACTUAL, ctx->game);
    played_is_best = (actual_spread > 0) - (actual_spread < 0) >=
                     (best_spread > 0) - (best_spread < 0);
    if (!played_is_best) {
      args->endgame_args.first_win = false;
      args->endgame_args.actual_move = &actual_move_or_pass_if_phony;
      endgame_solve(&ctx->endgame_ctx, &args->endgame_args,
                    ctx->endgame_results, error_stack);
      args->endgame_args.actual_move = NULL;
      args->endgame_args.first_win = true;
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
      best_pvline =
          endgame_results_get_pvline(ctx->endgame_results, ENDGAME_RESULT_BEST);
    }
  }
  if (best_pvline->num_moves == 0 && !played_is_best) {
    log_fatal("endgame solver failed to find any moves for the position");
  }
  if (!endgame_results_get_actual_move_found(ctx->endgame_results)) {
    log_fatal("endgame solver failed to find the actual move among root moves");
  }

  Move best_move;
  if (played_is_best) {
    best_move = actual_move_or_pass_if_phony;
  } else {
    small_move_to_move(&best_move, &best_pvline->moves[0],
                       game_get_board(ctx->game));
  }
  const bool actual_is_best =
      compare_moves_without_equity(&best_move, &actual_move_or_pass_if_phony,
                                   true) == -1;

  // A first-win solve proves each play's result but not its spread: keep
  // only the result's sign, and no equity.
  const bool spread_unknown = !args->endgame_spread;
  turn_result->spread_unknown = spread_unknown;
  int best_endgame_spread = endgame_results_get_spread(
      ctx->endgame_results, ENDGAME_RESULT_BEST, ctx->game);
  if (spread_unknown) {
    best_endgame_spread = (best_endgame_spread > 0) - (best_endgame_spread < 0);
  }
  set_turn_result_endgame_move(
      &turn_result->best, &best_move,
      spread_unknown ? 0
                     : endgame_results_get_value(ctx->endgame_results,
                                                 ENDGAME_RESULT_BEST),
      best_endgame_spread, 0);

  if (actual_is_best) {
    // Actual move is optimal; best is a copy of actual.
    turn_result->actual.move = turn_result->best.move;
    turn_result->actual.endgame_value = turn_result->best.endgame_value;
    turn_result->actual.endgame_spread = turn_result->best.endgame_spread;
    turn_result->actual.win_pct = turn_result->best.win_pct;
    turn_result->actual.equity = turn_result->best.equity;
    turn_result->actual.rank_idx = turn_result->best.rank_idx;
    memcpy(turn_result->best.display_move, turn_result->actual.display_move,
           sizeof(turn_result->best.display_move));
  } else {
    // The actual move's value comes from the same solve as best (see
    // EndgameArgs.actual_move above), so the two spreads are directly
    // comparable with no sign flip or off-by-one-ply caveat.
    int actual_endgame_spread = endgame_results_get_spread(
        ctx->endgame_results, ENDGAME_RESULT_ACTUAL, ctx->game);
    if (spread_unknown) {
      actual_endgame_spread =
          (actual_endgame_spread > 0) - (actual_endgame_spread < 0);
    }
    const int spread_diff =
        turn_result->best.endgame_spread - actual_endgame_spread;
    if (spread_diff == 0) {
      // Actual move achieves the same spread as the best; treat as optimal.
      turn_result->actual.endgame_value = turn_result->best.endgame_value;
      turn_result->actual.endgame_spread = turn_result->best.endgame_spread;
      turn_result->actual.win_pct = turn_result->best.win_pct;
      turn_result->actual.equity = turn_result->best.equity;
      turn_result->actual.rank_idx = turn_result->best.rank_idx;
      turn_result->actual.move = actual_move_or_pass_if_phony;
      turn_result->best.move = actual_move_or_pass_if_phony;
    } else {
      set_turn_result_endgame_move(
          &turn_result->actual, &actual_move_or_pass_if_phony,
          spread_unknown ? 0
                         : endgame_results_get_value(ctx->endgame_results,
                                                     ENDGAME_RESULT_ACTUAL),
          actual_endgame_spread, -1);
    }
    populate_best_display_move(turn_result, game_get_board(ctx->game), ld);
  }

  turn_result->was_endgame = true;
  turn_result->used_inference = false;

  if (args->human_readable) {
    write_per_turn_human_readable(turn_result, game_history, ld, report_path,
                                  ctx, 0, 0, args->show_mistakes, error_stack);
  } else {
    write_per_turn_csv(turn_result, game_history, ld, report_path,
                       is_first_analyzed_turn, args->show_mistakes,
                       error_stack);
  }
}

// Analyzes a single turn using the pre-endgame (PEG) solver, for positions
// with PEG_MIN_BAG..PEG_MAX_BAG tiles in the bag. The peg_args in analyze_args
// must already be partially filled; this function sets the per-turn game
// field and protects the actual move from pruning so it always survives to
// the deepest completed stage, then reads its ranked win%/spread directly out
// of peg_solve's top_cands.
static void analyze_with_peg(const GameEvent *event, TurnResult *turn_result,
                             const GameHistory *game_history,
                             const LetterDistribution *ld,
                             const char *report_path, AnalyzeCtx *ctx,
                             AnalyzeArgs *args, bool is_first_analyzed_turn,
                             ErrorStack *error_stack) {
  const ValidatedMoves *vms = game_event_get_vms(event);
  Move actual_move_or_pass_if_phony = analyze_get_move_or_pass_if_phony(vms);

  args->peg_args.game = ctx->game;
  const Move *protect_moves[1] = {&actual_move_or_pass_if_phony};
  args->peg_args.protect_moves = protect_moves;
  args->peg_args.n_protect_moves = 1;

  // Reused across turns like ctx->sim_results/ctx->endgame_results, and read
  // back by write_per_turn_human_readable, so it must outlive this call
  // instead of being destroyed before that write happens. Free the previous
  // turn's allocations before peg_solve overwrites it.
  peg_result_destroy(&ctx->peg_result);
  peg_solve(&args->peg_args, &ctx->peg_result, error_stack);

  args->peg_args.protect_moves = NULL;
  args->peg_args.n_protect_moves = 0;

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (ctx->peg_result.n_top_cands == 0) {
    log_fatal("peg solver failed to find any moves for the position");
  }

  const PegRankedCand *best_cand = &ctx->peg_result.top_cands[0];
  const PegRankedCand *actual_cand = NULL;
  int actual_rank_idx = -1;
  for (int cand_idx = 0; cand_idx < ctx->peg_result.n_top_cands; cand_idx++) {
    if (compare_moves_without_equity(&ctx->peg_result.top_cands[cand_idx].move,
                                     &actual_move_or_pass_if_phony,
                                     true) == -1) {
      actual_cand = &ctx->peg_result.top_cands[cand_idx];
      actual_rank_idx = cand_idx;
      break;
    }
  }
  if (!actual_cand) {
    log_fatal("failed to find actual move in peg top candidates after protect");
  }
  // To silence static warnings about actual_cand potentially being NULL, even
  // though this is impossible due to the above check and fatal log.
  assert(actual_cand != NULL);

  turn_result->actual.move = actual_move_or_pass_if_phony;
  turn_result->actual.win_pct = actual_cand->win_pct * 100.0;
  // A first-win solve knows each play's result but not its spread, so it
  // reports no equity, and no equity loss, for the turn.
  turn_result->actual.equity =
      actual_cand->spread_unknown ? 0.0 : actual_cand->mean_spread;
  turn_result->actual.rank_idx = actual_rank_idx;

  if (actual_rank_idx == 0) {
    // Actual move is optimal; best is a copy of actual.
    turn_result->best = turn_result->actual;
  } else {
    turn_result->best.move = best_cand->move;
    turn_result->best.win_pct = best_cand->win_pct * 100.0;
    turn_result->best.equity =
        best_cand->spread_unknown || actual_cand->spread_unknown
            ? 0.0
            : best_cand->mean_spread;
    turn_result->best.rank_idx = 0;
    populate_best_display_move(turn_result, game_get_board(ctx->game), ld);
  }

  turn_result->was_endgame = false;
  turn_result->was_peg = true;
  turn_result->used_inference = false;

  if (args->human_readable) {
    write_per_turn_human_readable(turn_result, game_history, ld, report_path,
                                  ctx, args->max_num_display_plays, 0,
                                  args->show_mistakes, error_stack);
  } else {
    write_per_turn_csv(turn_result, game_history, ld, report_path,
                       is_first_analyzed_turn, args->show_mistakes,
                       error_stack);
  }
}

// Analyzes all move events in game_history. Creates *analyze_ctx if NULL
// on entry; the caller is responsible for calling analyze_ctx_destroy after
// this returns.
void analyze_game(AnalyzeArgs *analyze_args, AnalyzeCtx **analyze_ctx,
                  ErrorStack *error_stack) {
  if (!*analyze_ctx) {
    *analyze_ctx = analyze_ctx_create();
  }
  AnalyzeCtx *ctx = *analyze_ctx;
  analyze_ctx_init(ctx, analyze_args);

  GameHistory *game_history = analyze_args->game_history;
  const char *report_path = analyze_args->report_path;

  // Write report header, creating/truncating the file.
  StringBuilder *header_sb = string_builder_create();
  const char *gcg_filename_header = game_history_get_gcg_filename(game_history);
  if (gcg_filename_header) {
    string_builder_add_formatted_string(header_sb, "%s\n", gcg_filename_header);
  }
  if (analyze_args->config_settings_str) {
    string_builder_add_formatted_string(header_sb, "%s\n\n",
                                        analyze_args->config_settings_str);
  }
  char *header_str = string_builder_dump_and_destroy(header_sb, NULL);
  write_string_to_file(report_path, "wb", header_str, error_stack);
  free(header_str);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const LetterDistribution *ld = game_get_ld(ctx->game);
  const int num_events = game_history_get_num_events(game_history);
  int turn_counter = 0;
  bool is_first_analyzed_turn = true;
  int player_turn_counts[2] = {0, 0};
  bool interrupted = false;
  const bool vertical_opening_is_transposable =
      board_is_vertical_opening_transposable(game_get_board(ctx->game));

  for (int event_idx = 0; event_idx < num_events; event_idx++) {
    const GameEvent *event = game_history_get_event(game_history, event_idx);
    const game_event_t event_type = game_event_get_type(event);

    if (event_type != GAME_EVENT_TILE_PLACEMENT_MOVE &&
        event_type != GAME_EVENT_EXCHANGE && event_type != GAME_EVENT_PASS) {
      continue;
    }

    turn_counter++;
    const int player_index = game_event_get_player_index(event);

    if (!analyze_args->analyze_players[player_index]) {
      continue;
    }

    // A turn whose rack the record doesn't fully know ('_' tiles) or an
    // exchange it gives by its count alone has no rack to analyze the turn
    // from, and is skipped as a turn of a player not analyzed is.
    if (game_event_get_num_unknown_rack_tiles(event) > 0 ||
        move_is_unknown_exchange(
            validated_moves_get_move(game_event_get_vms(event), 0))) {
      continue;
    }

    game_play_n_events(game_history, ctx->game, event_idx, false, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      break;
    }
    // Set num_played_events so inference can find the most recent move event
    // via game_history_get_most_recent_move_event_index.
    game_history_goto(game_history, event_idx, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      break;
    }

    const ValidatedMoves *vms = game_event_get_vms(event);
    const Move *actual_move = validated_moves_get_move(vms, 0);
    const Rack *event_rack = game_event_get_const_rack(event);

    TurnResult turn_result = {0};
    turn_result.turn_number = turn_counter;
    turn_result.player_index = player_index;
    turn_result.event_idx = event_idx;
    rack_copy(&turn_result.rack, event_rack);
    turn_result.note_str = game_event_get_note(event);

    analyze_format_move(turn_result.actual.display_move,
                        sizeof(turn_result.actual.display_move), actual_move,
                        game_get_board(ctx->game), ld);
    if (validated_moves_is_phony(vms, 0)) {
      const size_t actual_len = strlen(turn_result.actual.display_move);
      if (actual_len + 1 < sizeof(turn_result.actual.display_move)) {
        turn_result.actual.display_move[actual_len] = '*';
        turn_result.actual.display_move[actual_len + 1] = '\0';
      }
    }
    thread_control_print_formatted(analyze_args->sim_args.thread_control,
                                   "Event %d: %s\n", turn_counter,
                                   turn_result.actual.display_move);

    // game_play_n_events only eagerly deals the on-turn player's rack during
    // replay, leaving the off-turn player's rack undealt in the live game
    // until their own turn is reached; until then, any tiles that would be
    // theirs are still sitting in the live Bag object. That means bag_letters
    // (the live bag count) and off_turn_rack_in_live_game (whatever, if
    // anything, the off-turn player has already been dealt) always sum to
    // the true total of currently-unseen-to-the-mover tiles, with no need to
    // look ahead in game_history for the off-turn player's actual holdings.
    const int off_turn_player_index = 1 - player_index;
    const int off_turn_rack_in_live_game = rack_get_total_letters(
        player_get_rack(game_get_player(ctx->game, off_turn_player_index)));
    const int bag_letters = bag_get_letters(game_get_bag(ctx->game));
    // unseen_for_peg mirrors peg_solve's own bag_size formula (peg.c):
    // bag_size = unseen - RACK_SIZE, i.e. it assumes the mover's rack will
    // be topped back up to a full RACK_SIZE from this pool. PEG only applies
    // when bag_size lands in [PEG_MIN_BAG, PEG_MAX_BAG], equivalently
    // unseen_for_peg in [RACK_SIZE + PEG_MIN_BAG, RACK_SIZE + PEG_MAX_BAG],
    // and only when the mover currently has a full rack to draw back up to.
    const int unseen_for_peg = bag_letters + off_turn_rack_in_live_game;
    const int mover_rack_size = rack_get_total_letters(event_rack);
    turn_result.bag_size =
        unseen_for_peg > RACK_SIZE ? unseen_for_peg - RACK_SIZE : 0;
    analysis_type_t analysis_type = ANALYSIS_TYPE_SIM;
    if (analyze_args->sim_args.num_plies == 0) {
      analysis_type = ANALYSIS_TYPE_STATIC;
      analyze_with_static(event, &turn_result, game_history, ld, report_path,
                          ctx, analyze_args->max_num_display_plays,
                          analyze_args->human_readable,
                          analyze_args->show_mistakes, is_first_analyzed_turn,
                          vertical_opening_is_transposable, error_stack);
      // cppcheck-suppress knownConditionTrueFalse
    } else if (peg_supports_rack_size() && peg_supports_variant(ctx->game) &&
               mover_rack_size == RACK_SIZE &&
               unseen_for_peg >= RACK_SIZE + PEG_MIN_BAG &&
               unseen_for_peg <= RACK_SIZE + analyze_args->peg_max_bag) {
      analyze_with_peg(event, &turn_result, game_history, ld, report_path, ctx,
                       analyze_args, is_first_analyzed_turn, error_stack);
    } else if (bag_letters == 0 && endgame_supports_racks(ctx->game) &&
               endgame_supports_variant(ctx->game)) {
      analysis_type = ANALYSIS_TYPE_ENDGAME;
      analyze_with_endgame(event, &turn_result, game_history, ld, report_path,
                           ctx, analyze_args, is_first_analyzed_turn,
                           error_stack);
    } else {
      analyze_with_sim(event, &turn_result, game_history, ld, report_path, ctx,
                       analyze_args, is_first_analyzed_turn,
                       vertical_opening_is_transposable, error_stack);
    }

    is_first_analyzed_turn = false;

    if (!error_stack_is_empty(error_stack)) {
      break;
    }

    player_turn_counts[player_index]++;
    analyze_ctx_push_turn_result(ctx, &turn_result);
    if (analyze_args->json_path) {
      analyze_add_turn_json(ctx, &turn_result, ld, analysis_type);
    }

    if (thread_control_get_status(analyze_args->sim_args.thread_control) ==
        THREAD_CONTROL_STATUS_USER_INTERRUPT) {
      interrupted = true;
      break;
    }
  }

  if (error_stack_is_empty(error_stack) && analyze_args->human_readable) {
    // Determine which players appear in the results.
    bool player_has_turns[2] = {false, false};
    for (int result_idx = 0; result_idx < ctx->turn_results_count;
         result_idx++) {
      const int pidx = ctx->turn_results[result_idx].player_index;
      if (pidx == 0 || pidx == 1) {
        player_has_turns[pidx] = true;
      }
    }
    // Write a summary for each player that was analyzed.
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      if (player_has_turns[player_idx]) {
        write_analysis_summary(game_history, ld, ctx->turn_results,
                               ctx->turn_results_count, report_path, player_idx,
                               player_turn_counts[player_idx], ctx->game,
                               analyze_args->show_mistakes, error_stack);
        if (!error_stack_is_empty(error_stack)) {
          break;
        }
      }
    }
    // Write combined summary only when both players were analyzed.
    if (error_stack_is_empty(error_stack) && player_has_turns[0] &&
        player_has_turns[1]) {
      write_analysis_summary(
          game_history, ld, ctx->turn_results, ctx->turn_results_count,
          report_path, -1, player_turn_counts[0] + player_turn_counts[1],
          ctx->game, analyze_args->show_mistakes, error_stack);
    }
  }

  // Write a machine-parseable trailer marking this report as complete,
  // regardless of output format: one line per analyzed player, keyed by
  // player index, with that player's turn count and total losses, so a script
  // can read them back without reparsing the human-readable tables.
  // compute_turn_losses already clamps WPL/EqL (and therefore AEqL) to >= 0
  // per turn, so these sums need no further clamping. Every analyzed player
  // gets a line, even one with no turns. It is appended to CSV-mode reports
  // too, so downstream CSV consumers must tolerate these non-CSV footer
  // lines. Directory mode reads the .analysis.json report instead, which also
  // records the settings, to know whether a game's analysis can be reused.
  if (error_stack_is_empty(error_stack)) {
    StringBuilder *trailer_sb = string_builder_create();
    string_builder_add_string(trailer_sb, "\n");
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      if (!analyze_args->analyze_players[player_idx]) {
        continue;
      }
      const AnalyzePlayerTotals totals = compute_player_totals(
          ctx->turn_results, ctx->turn_results_count, player_idx);
      string_builder_add_formatted_string(
          trailer_sb,
          "=== Analysis Complete: player=%d turns=%d wpl=%.2f eql=%.2f "
          "aeql=%.2f",
          player_idx, totals.turn_count, totals.win_pct_lost,
          totals.equity_lost, totals.adjusted_equity_lost);
      if (analyze_args->show_mistakes) {
        string_builder_add_formatted_string(
            trailer_sb, " small=%d medium=%d large=%d mi=%.2f",
            totals.small_mistakes, totals.medium_mistakes,
            totals.large_mistakes, totals.mistake_index);
      }
      string_builder_add_string(trailer_sb, " ===\n");
    }
    char *trailer = string_builder_dump_and_destroy(trailer_sb, NULL);
    append_string_to_file(report_path, trailer, error_stack);
    free(trailer);
  }

  if (error_stack_is_empty(error_stack) && analyze_args->json_path) {
    write_analysis_json(analyze_args, ctx, !interrupted, error_stack);
  }
}
