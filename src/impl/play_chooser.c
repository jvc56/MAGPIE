#include "play_chooser.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/ctime.h"
#include "../def/bai_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/inference_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/peg_defs.h"
#include "../def/play_chooser_setting_defs.h"
#include "../def/play_feature_defs.h"
#include "../def/rack_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/bag.h"
#include "../ent/bai_result.h"
#include "../ent/belief_net.h"
#include "../ent/cube.h"
#include "../ent/endgame_results.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/game_timer.h"
#include "../ent/inference_args.h"
#include "../ent/inference_carry.h"
#include "../ent/inference_cube.h"
#include "../ent/inference_results.h"
#include "../ent/inference_summary.h"
#include "../ent/lamc_args.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/play_chooser_settings.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/stats.h"
#include "../ent/thread_control.h"
#include "../ent/transposition_table.h"
#include "../ent/validated_move.h"
#include "../ent/win_pct.h"
#include "../ent/words.h"
#include "../str/move_string.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "belief_peg.h"
#include "belief_sim.h"
#include "book_play.h"
#include "cube_player.h"
#include "endgame.h"
#include "gameplay.h"
#include "inference.h"
#include "lamc.h"
#include "move_gen.h"
#include "move_gen_base.h"
#include "peg.h"
#include "play_feature_registry.h"
#include "rack_draw.h"
#include "simmer.h"
#include <limits.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // Rollouts each candidate gets before BAI samples adaptively: the chooser
  // compares the best one's mean with the other ways to pick a play.
  PLAY_CHOOSER_SIM_MIN_PLAY_ITERATIONS = 30,
  // Assume roughly four tiles per play across both players when splitting
  // the remaining clock into per-move budgets.
  PLAY_CHOOSER_TILES_PER_PLAY_PAIR = 8,
};

// How wide and how deep a sim looks when its strategy leaves that to the
// budget, by the search the budget pays for: its seconds times its threads. A
// level holds from its min_thread_seconds up to the next one's, with min_bag to
// max_bag tiles in the bag. Elsewhere the one before it goes on.
//
// The levels come from the on-demand test pcoracle on an i7-1250U (NWL23, bags
// of 5 to 86): each size chose at the same positions within the same time, and
// rollouts to the end of the game judged the choices. On a short budget many
// plays or plies cost far more than they find; from about ten thread-seconds
// four plies beat two, and with 13 to 30 tiles in the bag they already do from
// two. LAMC needs more plays than the static ones it always keeps
// (LAMC_DEFAULT_STATIC_FINALISTS), or it does not search.
typedef struct PlayChooserSimLevel {
  double min_thread_seconds;
  int max_candidates;
  int plies;
  int min_bag;
  int max_bag;
} PlayChooserSimLevel;

static const PlayChooserSimLevel PLAY_CHOOSER_SIM_LEVELS[] = {
    {0.0, 15, 2, 0, INT_MAX},   {2.0, 15, 4, 13, 30},
    {10.0, 30, 4, 0, INT_MAX},  {30.0, 60, 4, 0, INT_MAX},
    {60.0, 100, 5, 0, INT_MAX},
};

enum {
  PLAY_CHOOSER_NUM_SIM_LEVELS =
      sizeof(PLAY_CHOOSER_SIM_LEVELS) / sizeof(PLAY_CHOOSER_SIM_LEVELS[0]),
};

// The size of a sim with RLAMC, which was measured with this one.
enum {
  PLAY_CHOOSER_RLAMC_MAX_CANDIDATES = 15,
  PLAY_CHOOSER_RLAMC_PLIES = 4,
  PLAY_CHOOSER_RLAMC_MIN_PLAY_ITERATIONS = 15,
};

// The parts of a move's slice when it is a sim's: the inference and steering
// come first (PLAY_CHOOSER_DEFAULT_INFERENCE_SHARE), then LAMC's search, which
// takes its own share of what is left but leaves the rollouts and their census
// PLAY_CHOOSER_ROLLOUTS_LEAST_SHARE of the slice. A search cut to under
// PLAY_CHOOSER_LAMC_LEAST_SHARE of the slice is left out.
static const double PLAY_CHOOSER_ROLLOUTS_LEAST_SHARE = 0.4;
static const double PLAY_CHOOSER_LAMC_LEAST_SHARE = 0.1;

// Where LAMC was measured to help an ordinary sim
// (PlayChooserStrategy.sim_lamc_auto): with this many tiles in the bag, and
// from this many thread-seconds left after inferring.
enum {
  PLAY_CHOOSER_LAMC_MIN_BAG = 5,
  PLAY_CHOOSER_LAMC_MAX_BAG = 8,
};
static const double PLAY_CHOOSER_LAMC_MIN_THREAD_SECONDS = 2.0;

static const double PLAY_CHOOSER_DEFAULT_UNTIMED_MOVE_SECONDS = 5.0;
static const double PLAY_CHOOSER_DEFAULT_CHALLENGE_SECONDS = 5.0;
// On a clock, a challenge decision takes at most this share of the slice that
// the chooser's next play would have, so that a phony never costs them more
// than a part of one move, nor any of the time held back from overtime. Nor
// does it take more than the seconds below: of 18 phonies, one second on two
// threads gave the verdict of 20 for all but one, which was a toss-up.
static const double PLAY_CHOOSER_CHALLENGE_SLICE_SHARE = 0.25;
static const double PLAY_CHOOSER_MAX_CLOCK_CHALLENGE_SECONDS = 2.0;
// With less than this a phony is challenged at once: the fewest rollouts of
// the two sims take about as long.
static const double PLAY_CHOOSER_MIN_CLOCK_CHALLENGE_SECONDS = 0.2;
// Two simmed branches of a challenge decision are first compared in this share
// of its time, and it goes on only if they come out within this much of each
// other, in utility: for those phonies, the difference after a tenth of a
// second a branch was within 0.06 of that after ten. A decision with less time
// than the last of these takes it all, as its first look would be as long.
static const double PLAY_CHOOSER_CHALLENGE_FIRST_LOOK_SHARE = 0.2;
static const double PLAY_CHOOSER_CHALLENGE_CLEAR_MARGIN = 0.1;
static const double PLAY_CHOOSER_CHALLENGE_FIRST_LOOK_MIN_SECONDS = 1.0;
static const double PLAY_CHOOSER_MIN_MOVE_BUDGET_SECONDS = 0.05;

// The bags the figures below were measured at, on an i7-1250U with all 12 of
// its threads busy. Between two of them they are interpolated.
enum { PLAY_CHOOSER_NUM_RATE_BAGS = 8 };
static const int PLAY_CHOOSER_RATE_BAGS[PLAY_CHOOSER_NUM_RATE_BAGS] = {
    4, 12, 20, 30, 45, 60, 73, 86};
// The move generations a sim makes in a thread-second, by which a budget of
// generations takes its size from PLAY_CHOOSER_SIM_LEVELS. The census makes
// them quicker late in the game.
static const double
    PLAY_CHOOSER_SIM_MOVEGENS_PER_THREAD_SECOND[PLAY_CHOOSER_NUM_RATE_BAGS] = {
        16000, 12500, 9500, 8000, 7000, 6700, 6700, 6700};
// What a sim is left of its budget when its inference took the rest: the sim
// then stops at its minimum iterations.
static const double PLAY_CHOOSER_MIN_SIM_SECONDS_AFTER_INFERENCE = 0.001;
// The share of a sim's budget its inference and steering may take together.
static const double PLAY_CHOOSER_DEFAULT_INFERENCE_SHARE = 0.5;
// With PlayChooserStrategy.sim_inference_auto, a sim whose slice is from the
// first to under the second of these thread-seconds does not infer.
static const double PLAY_CHOOSER_NO_INFERENCE_MIN_SECONDS = 0.5;
static const double PLAY_CHOOSER_NO_INFERENCE_MAX_SECONDS = 2.0;
// The median thread-seconds an inference takes, by the tiles a play kept, for
// those that take longer than PLAY_CHOOSER_SMALL_INFERENCE_SECONDS, and of an
// exchange, whose cost hardly depends on the tiles kept. Measured with racks of
// DEFAULT_RACK_SIZE tiles; a play that kept more counts as the most measured.
static const double PLAY_CHOOSER_INFERENCE_SECONDS_BY_KEPT
    [DEFAULT_RACK_SIZE][PLAY_CHOOSER_NUM_RATE_BAGS] = {
        [2] = {0.007, 0.011, 0.016, 0.018, 0.022, 0.024, 0.024, 0.024},
        [3] = {0.011, 0.034, 0.060, 0.122, 0.147, 0.165, 0.165, 0.165},
        [4] = {0.015, 0.026, 0.057, 0.100, 0.146, 0.203, 0.274, 0.274},
        [5] = {0.015, 0.030, 0.086, 0.179, 0.275, 0.434, 0.647, 0.708},
        [6] = {0.016, 0.046, 0.120, 0.400, 0.865, 1.288, 1.500, 1.700}};
static const double
    PLAY_CHOOSER_EXCHANGE_INFERENCE_SECONDS[PLAY_CHOOSER_NUM_RATE_BAGS] = {
        0.09, 0.09, 0.23, 0.68, 3.4, 6.3, 13.5, 16.0};
static const double PLAY_CHOOSER_SMALL_INFERENCE_SECONDS = 0.01;
// The share of a sim's budget that the steering of its inference may take.
static const double PLAY_CHOOSER_STEER_BUDGET_FRACTION = 0.25;
// Steering with less time than this could value no racks.
static const double PLAY_CHOOSER_MIN_STEER_SECONDS = 0.001;
// The thread-seconds of one rollout of steering, on an i7-1250U with all its
// threads busy.
static const double PLAY_CHOOSER_STEER_ROLLOUT_SECONDS = 1.4e-4;
static const double PLAY_CHOOSER_MIN_ENDGAME_BUDGET_SECONDS = 0.25;
// With PlayChooserStrategy.peg_limit_tiles_left, the most tiles a play may
// leave in the bag, as for the peg command.
enum { PLAY_CHOOSER_PEG_MAX_TILES_LEFT = 1 };
// With PlayChooserStrategy.peg_nested_auto and peg_first_win_auto, the fewest
// thread-seconds for either: with up to PLAY_CHOOSER_NESTING_SMALL_BAG tiles in
// the bag, and with more.
enum { PLAY_CHOOSER_NESTING_SMALL_BAG = 2 };
static const double PLAY_CHOOSER_NESTING_SECONDS_SMALL_BAG = 2.0;
static const double PLAY_CHOOSER_NESTING_SECONDS_LARGE_BAG = 120.0;
// The movegens a pre-endgame solve makes in a thread-second.
static const double PLAY_CHOOSER_PEG_MOVEGENS_PER_THREAD_SECOND = 1.2e5;
// The share of an endgame's time that finds out whether it is won, with
// PlayChooserStrategy.endgame_win_first.
static const double PLAY_CHOOSER_WIN_FIRST_SHARE = 1.0 / 3.0;
// Hold back enough clock for static fallbacks and solver teardown. During
// overtime, also reserve one percent of the penalty period so normal timing
// jitter cannot start the next period.
static const double PLAY_CHOOSER_CLOCK_RESERVE_SECONDS = 0.05;
static const double PLAY_CHOOSER_OVERTIME_RESERVE_FRACTION = 0.01;
static const double PLAY_CHOOSER_RESERVE_PER_PLAY_SECONDS = 0.002;
// How a sim on a clock stops early, and when a sim is settled, by the most
// tiles in the bag: a mistake costs more in a late one.
static const double PLAY_CHOOSER_STOP_DELTA = 0.01;
static const double PLAY_CHOOSER_LATE_SIM_STOP_DELTA = 0.001;
// -pcstopmargin's default, as a fraction.
static const double PLAY_CHOOSER_DEFAULT_STOP_MARGIN = 0.0025;
// A game is decided if this many of the best static plays all win less often
// than this, or all lose less often.
enum { PLAY_CHOOSER_DECIDED_PLAYS = 15 };
static const double PLAY_CHOOSER_DECIDED_WIN_PCT = 0.01;
// The clock rules of -pcoverrun and -pcsave: the best of those tried in step 8
// of docs/play-chooser-plan.md. They gained nothing, so both are off by
// default.
static const double PLAY_CHOOSER_OVERRUN_SLICES = 3.0;
static const double PLAY_CHOOSER_SIM_HARD_Z = 1.0;
static const double PLAY_CHOOSER_LATE_SIM_WEIGHT = 1.5;
// The most a move that runs on may take of the time set aside for later ones.
static const double PLAY_CHOOSER_OVERRUN_MOST_OF_LATER = 0.25;
// No sim runs on past this many thread-seconds.
static const double PLAY_CHOOSER_OVERRUN_MOST_SIM_THREAD_SECONDS = 60.0;
// Minimum budget for the null-window solve that resolves a challenge
// decision after the sibling branch produced an exact value; the warm
// shared transposition table makes these solves cheap.
static const double PLAY_CHOOSER_MIN_RESOLVE_SECONDS = 0.25;
// Fraction of system memory for the chooser's single shared transposition
// table. All of the chooser's endgame solves — the concurrent keep and
// challenge branch evaluations of a challenge decision and the subsequent
// move-choosing solve — share this one table, so search done while
// deciding whether to challenge seeds the search for the move itself.
// Two choosers (one per player) stay within the 50% total cap.
static const double PLAY_CHOOSER_ENDGAME_TT_FRACTION = 0.2;

typedef struct PlayChooserBenchmarkAtomicStats {
  _Atomic uint64_t static_moves;
  _Atomic uint64_t fallback_moves;
  _Atomic uint64_t sim_calls;
  _Atomic uint64_t sim_iterations;
  _Atomic uint64_t sim_nodes;
  _Atomic uint64_t sim_inferences;
  _Atomic uint64_t sim_census_rollouts;
  _Atomic uint64_t peg_calls;
  _Atomic uint64_t peg_candidate_completions;
  _Atomic uint64_t peg_candidate_events_dropped;
  _Atomic uint64_t peg_completed_stages;
  _Atomic uint64_t peg_final_candidates;
  _Atomic uint64_t peg_final_scenarios;
  _Atomic uint64_t peg_partial_calls;
  _Atomic uint64_t endgame_calls;
  _Atomic uint64_t endgame_nodes;
  _Atomic uint64_t endgame_depth;
} PlayChooserBenchmarkAtomicStats;

static _Atomic bool play_chooser_benchmark_enabled;
static PlayChooserBenchmarkAtomicStats play_chooser_benchmark_stats;

enum { PLAY_CHOOSER_MAX_PEG_CANDIDATE_EVENTS = 65536 };

static PlayChooserPegCandidateEvent
    play_chooser_peg_candidate_events[PLAY_CHOOSER_MAX_PEG_CANDIDATE_EVENTS];
static _Atomic uint64_t play_chooser_peg_candidate_event_count;

static bool play_chooser_benchmark_is_enabled(void) {
  return atomic_load_explicit(&play_chooser_benchmark_enabled,
                              memory_order_relaxed);
}

static void play_chooser_benchmark_add(_Atomic uint64_t *counter,
                                       uint64_t value) {
  atomic_fetch_add_explicit(counter, value, memory_order_relaxed);
}

void play_chooser_benchmark_reset(void) {
  atomic_store_explicit(&play_chooser_benchmark_enabled, false,
                        memory_order_relaxed);
#define RESET_PLAY_CHOOSER_BENCHMARK_FIELD(field)                              \
  atomic_store_explicit(&play_chooser_benchmark_stats.field, 0,                \
                        memory_order_relaxed)
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(static_moves);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(fallback_moves);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_calls);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_iterations);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_nodes);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_inferences);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_census_rollouts);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_calls);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_candidate_completions);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_candidate_events_dropped);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_completed_stages);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_final_candidates);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_final_scenarios);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_partial_calls);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(endgame_calls);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(endgame_nodes);
  RESET_PLAY_CHOOSER_BENCHMARK_FIELD(endgame_depth);
#undef RESET_PLAY_CHOOSER_BENCHMARK_FIELD
  atomic_store_explicit(&play_chooser_peg_candidate_event_count, 0,
                        memory_order_relaxed);
  atomic_store_explicit(&play_chooser_benchmark_enabled, true,
                        memory_order_relaxed);
}

void play_chooser_benchmark_get(PlayChooserBenchmarkStats *stats) {
#define GET_PLAY_CHOOSER_BENCHMARK_FIELD(field)                                \
  stats->field = atomic_load_explicit(&play_chooser_benchmark_stats.field,     \
                                      memory_order_relaxed)
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(static_moves);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(fallback_moves);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_calls);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_iterations);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_nodes);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_inferences);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(sim_census_rollouts);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_calls);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_candidate_completions);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_candidate_events_dropped);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_completed_stages);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_final_candidates);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_final_scenarios);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(peg_partial_calls);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(endgame_calls);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(endgame_nodes);
  GET_PLAY_CHOOSER_BENCHMARK_FIELD(endgame_depth);
#undef GET_PLAY_CHOOSER_BENCHMARK_FIELD
}

size_t play_chooser_benchmark_get_peg_candidate_events(
    PlayChooserPegCandidateEvent *events, size_t capacity) {
  uint64_t retained = atomic_load_explicit(
      &play_chooser_peg_candidate_event_count, memory_order_relaxed);
  if (retained > PLAY_CHOOSER_MAX_PEG_CANDIDATE_EVENTS) {
    retained = PLAY_CHOOSER_MAX_PEG_CANDIDATE_EVENTS;
  }
  if (events == NULL || capacity == 0) {
    return (size_t)retained;
  }
  if (retained > capacity) {
    retained = capacity;
  }
  for (size_t i = 0; i < (size_t)retained; i++) {
    events[i] = play_chooser_peg_candidate_events[i];
  }
  return (size_t)retained;
}

void play_chooser_benchmark_stop(void) {
  atomic_store_explicit(&play_chooser_benchmark_enabled, false,
                        memory_order_relaxed);
}

static void play_chooser_benchmark_record_static(bool fallback) {
  if (!play_chooser_benchmark_is_enabled()) {
    return;
  }
  play_chooser_benchmark_add(&play_chooser_benchmark_stats.static_moves, 1);
  if (fallback) {
    play_chooser_benchmark_add(&play_chooser_benchmark_stats.fallback_moves, 1);
  }
}

typedef struct PlayChooserPegBenchmarkContext {
  uint64_t call_index;
  int64_t start_ns;
} PlayChooserPegBenchmarkContext;

static void play_chooser_benchmark_peg_candidate_done(
    int stage_idx, int cand_rank, const Move *cand, double win_pct,
    double mean_spread, int scen_done, int64_t completed_ns, bool reordered,
    void *user_data) {
  (void)cand;
  (void)win_pct;
  (void)mean_spread;
  (void)reordered;
  const PlayChooserPegBenchmarkContext *context = user_data;
  play_chooser_benchmark_add(
      &play_chooser_benchmark_stats.peg_candidate_completions, 1);
  const uint64_t event_index = atomic_fetch_add_explicit(
      &play_chooser_peg_candidate_event_count, 1, memory_order_relaxed);
  if (event_index >= PLAY_CHOOSER_MAX_PEG_CANDIDATE_EVENTS) {
    play_chooser_benchmark_add(
        &play_chooser_benchmark_stats.peg_candidate_events_dropped, 1);
    return;
  }
  PlayChooserPegCandidateEvent *event =
      &play_chooser_peg_candidate_events[event_index];
  event->call_index = context->call_index;
  event->elapsed_ns = (uint64_t)(completed_ns - context->start_ns);
  event->stage_index = stage_idx;
  event->candidate_rank = cand_rank;
  event->scenarios_completed = scen_done;
}

struct PlayChooser {
  PlayChooserStrategy strategy;
  PlayChooserReport report;
  MoveList *move_list;
  SimResults *sim_results;
  SimCtx *sim_ctx;
  EndgameResults *endgame_results;
  EndgameCtx *endgame_ctx;
  // With the strategy's keep_analysis, the result of the last pre-endgame solve
  // that chose a play; zeroed otherwise. Owned.
  PegResult peg_result;
  // Whether every play of the last sim that chose a play had a sample, so that
  // the sim chose it and not static equity.
  bool sim_chose_play;
  // Contexts and results for the keep/challenge branch evaluations of a
  // challenge decision, which run concurrently on separate threads. Each
  // branch needs its own, but all solves share endgame_tt.
  EndgameResults *keep_endgame_results;
  EndgameCtx *keep_endgame_ctx;
  EndgameResults *challenge_endgame_results;
  EndgameCtx *challenge_endgame_ctx;
  // Lazily created on the first endgame solve; owned.
  TranspositionTable *endgame_tt;
  // Inference for the sims (see the strategy's sim_use_inference). The
  // results, the context and the carry-over are created at the first
  // inference; owned.
  InferenceResults *inference_results;
  InferenceCtx *inference_ctx;
  InferenceCarry *inference_carry;
  // The opponent's play before the position of the next
  // play_chooser_choose_move call and the position it was made in, or NULL
  // when the chooser was not told; borrowed.
  const Game *game_before_previous_move;
  const Move *previous_move;
  // What the opponent did with the cube before that play; all zero when the
  // chooser was not told.
  InferenceCubeAction previous_cube_action;
  // The game history and carry-over of play_chooser_set_game_history, for
  // the next play_chooser_choose_move call, or NULL; borrowed.
  GameHistory *game_history;
  InferenceCarry *game_inference_carry;
  // The args of the inference of previous_move, and the racks they point at.
  InferenceArgs inference_args;
  Rack target_played_tiles;
  Rack target_known_rack;
  Rack nontarget_known_rack;
  // Plays the doubling cube; owned.
  CubePlayer *cube_player;
  // Whether the last inference of a move that is not a pass asked the
  // strategy's belief networks (sim_belief), and what they said.
  bool belief_tried;
  BeliefSimReport belief_report;
};

static int play_chooser_get_num_threads(const PlayChooserStrategy *strategy) {
  if (strategy->num_threads > 0) {
    return strategy->num_threads;
  }
  return 1;
}

// The figure for a bag, from those for each of PLAY_CHOOSER_RATE_BAGS.
static double play_chooser_interpolate_by_bag(const double *figures,
                                              int bag_letters) {
  if (bag_letters <= PLAY_CHOOSER_RATE_BAGS[0]) {
    return figures[0];
  }
  for (int bag_idx = 1; bag_idx < PLAY_CHOOSER_NUM_RATE_BAGS; bag_idx++) {
    const int bag_above = PLAY_CHOOSER_RATE_BAGS[bag_idx];
    if (bag_letters <= bag_above) {
      const int bag_below = PLAY_CHOOSER_RATE_BAGS[bag_idx - 1];
      const double share =
          (double)(bag_letters - bag_below) / (double)(bag_above - bag_below);
      return figures[bag_idx - 1] +
             share * (figures[bag_idx] - figures[bag_idx - 1]);
    }
  }
  return figures[PLAY_CHOOSER_NUM_RATE_BAGS - 1];
}

static double play_chooser_get_sim_movegen_rate(int bag_letters) {
  return play_chooser_interpolate_by_bag(
      PLAY_CHOOSER_SIM_MOVEGENS_PER_THREAD_SECOND, bag_letters);
}

double
play_chooser_get_sim_thread_seconds(const PlayChooserStrategy *strategy,
                                    int bag_letters, double budget_seconds,
                                    const MovegenBudget *movegen_budget) {
  double thread_seconds = INFINITY;
  if (budget_seconds > 0.0) {
    thread_seconds =
        budget_seconds * (double)play_chooser_get_num_threads(strategy);
  }
  const uint64_t movegens_left = movegen_budget_get_left(movegen_budget);
  if (movegens_left != UINT64_MAX) {
    thread_seconds = fmin(thread_seconds,
                          (double)movegens_left /
                              play_chooser_get_sim_movegen_rate(bag_letters));
  }
  return thread_seconds;
}

// The share of the thread_seconds_left that LAMC's search may take, 0 for no
// search (see play_chooser_plan_sim).
static double play_chooser_get_lamc_share(const PlayChooserStrategy *strategy,
                                          double slice_thread_seconds,
                                          double thread_seconds_left) {
  const double share = strategy->sim_lamc_args.explore_share;
  if (isinf(slice_thread_seconds) || isinf(thread_seconds_left)) {
    return share;
  }
  const double most_thread_seconds =
      thread_seconds_left -
      slice_thread_seconds * PLAY_CHOOSER_ROLLOUTS_LEAST_SHARE;
  if (share * thread_seconds_left <= most_thread_seconds) {
    return share;
  }
  if (most_thread_seconds <
      slice_thread_seconds * PLAY_CHOOSER_LAMC_LEAST_SHARE) {
    return 0.0;
  }
  return most_thread_seconds / thread_seconds_left;
}

bool play_chooser_lamc_helps(int bag_letters, double thread_seconds_left) {
  return bag_letters >= PLAY_CHOOSER_LAMC_MIN_BAG &&
         bag_letters <= PLAY_CHOOSER_LAMC_MAX_BAG &&
         thread_seconds_left >= PLAY_CHOOSER_LAMC_MIN_THREAD_SECONDS;
}

// Whether a sim of this many thread-seconds has the level's size. The branches
// of a challenge decision have different bags, so to compare they only take
// levels that hold for any.
static bool play_chooser_sim_level_holds(const PlayChooserSimLevel *level,
                                         int bag_letters,
                                         double sim_thread_seconds,
                                         bool choosing_play) {
  const bool any_bag = level->min_bag == 0 && level->max_bag == INT_MAX;
  return sim_thread_seconds >= level->min_thread_seconds &&
         (any_bag || (choosing_play && bag_letters >= level->min_bag &&
                      bag_letters <= level->max_bag));
}

PlayChooserSimPlan play_chooser_plan_sim(const PlayChooserStrategy *strategy,
                                         int bag_letters,
                                         double slice_thread_seconds,
                                         double thread_seconds_left,
                                         bool choosing_play) {
  PlayChooserSimPlan plan = {
      .min_play_iterations = PLAY_CHOOSER_SIM_MIN_PLAY_ITERATIONS,
      .lamc_share = 0.0,
      .use_rlamc = choosing_play && strategy->sim_rlamc_args.enabled,
  };
  const bool wants_lamc =
      strategy->sim_lamc_args.enabled ||
      (strategy->sim_lamc_auto &&
       play_chooser_lamc_helps(bag_letters, thread_seconds_left));
  if (choosing_play && wants_lamc && bag_letters > 0 &&
      bag_letters <= strategy->sim_lamc_args.max_bag) {
    plan.lamc_share = play_chooser_get_lamc_share(
        strategy, slice_thread_seconds, thread_seconds_left);
  }
  if (plan.use_rlamc) {
    // The levels were measured on ordinary rollouts. RLAMC's are so much
    // slower that the fewest rollouts of many plays could take the whole
    // budget, so its sims have a size of their own.
    plan.size = (PlayChooserSimSize){
        .max_candidates = PLAY_CHOOSER_RLAMC_MAX_CANDIDATES,
        .plies = PLAY_CHOOSER_RLAMC_PLIES,
    };
    plan.min_play_iterations = PLAY_CHOOSER_RLAMC_MIN_PLAY_ITERATIONS;
  } else {
    // The LAMC search takes its share before the sim starts.
    const double sim_thread_seconds =
        thread_seconds_left * (1.0 - plan.lamc_share);
    int level_idx = PLAY_CHOOSER_NUM_SIM_LEVELS - 1;
    while (level_idx > 0 &&
           !play_chooser_sim_level_holds(&PLAY_CHOOSER_SIM_LEVELS[level_idx],
                                         bag_letters, sim_thread_seconds,
                                         choosing_play)) {
      level_idx--;
    }
    plan.size = (PlayChooserSimSize){
        .max_candidates = PLAY_CHOOSER_SIM_LEVELS[level_idx].max_candidates,
        .plies = PLAY_CHOOSER_SIM_LEVELS[level_idx].plies,
    };
  }
  if (strategy->sim_max_candidates > 0) {
    plan.size.max_candidates = strategy->sim_max_candidates;
  }
  if (strategy->sim_plies > 0) {
    plan.size.plies = strategy->sim_plies;
  }
  if (strategy->sim_min_play_iterations > 0) {
    plan.min_play_iterations = strategy->sim_min_play_iterations;
  }
  return plan;
}

// The most candidates any of the strategy's sims takes.
static int
play_chooser_get_move_list_capacity(const PlayChooserStrategy *strategy) {
  if (strategy->sim_max_candidates > 0) {
    return strategy->sim_max_candidates;
  }
  int capacity = 0;
  for (int level_idx = 0; level_idx < PLAY_CHOOSER_NUM_SIM_LEVELS;
       level_idx++) {
    if (PLAY_CHOOSER_SIM_LEVELS[level_idx].max_candidates > capacity) {
      capacity = PLAY_CHOOSER_SIM_LEVELS[level_idx].max_candidates;
    }
  }
  return capacity;
}

// LAMC and RLAMC take their defaults, never the options of ordinary sims.
static void
play_chooser_apply_search_settings(PlayChooserStrategy *strategy,
                                   const PlayChooserSettings *settings) {
  const bool use_rlamc = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_RLAMC, /*auto_value=*/false);
  LamcArgs *lamc_args = &strategy->sim_lamc_args;
  lamc_args_set_defaults(lamc_args);
  lamc_args->share_movegen_budget = true;
  ErrorStack *error_stack = error_stack_create();
  play_feature_parse_set(PLAY_FEATURE_DEFAULT_SET, lamc_args->features,
                         error_stack);
  if (!error_stack_is_empty(error_stack)) {
    log_fatal("the default play feature set does not parse");
  }
  error_stack_destroy(error_stack);
  // RLAMC goes with LAMC, which it was measured with.
  lamc_args->enabled = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_LAMC, /*auto_value=*/use_rlamc);
  strategy->sim_lamc_auto =
      !use_rlamc &&
      play_chooser_settings_is_auto(settings, PLAY_CHOOSER_SETTING_PC_LAMC);
  if (!play_chooser_settings_is_auto(settings,
                                     PLAY_CHOOSER_SETTING_PC_LAMC_SHARE)) {
    lamc_args->explore_share =
        settings->values[PLAY_CHOOSER_SETTING_PC_LAMC_SHARE];
  }
  rlamc_args_set_defaults(&strategy->sim_rlamc_args);
  strategy->sim_rlamc_args.enabled = use_rlamc;
  if (use_rlamc) {
    lamc_args->max_evaluated = RLAMC_DEFAULT_LAMC_MAX_EVALUATED;
    lamc_args->max_rounds = RLAMC_DEFAULT_LAMC_MAX_ROUNDS;
    lamc_args->max_finalists = RLAMC_DEFAULT_LAMC_MAX_FINALISTS;
  }
}

static void
play_chooser_apply_inference_settings(PlayChooserStrategy *strategy,
                                      const PlayChooserSettings *settings) {
  strategy->sim_use_inference = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_INFER, /*auto_value=*/true);
  strategy->sim_inference_auto =
      play_chooser_settings_is_auto(settings, PLAY_CHOOSER_SETTING_PC_INFER);
  strategy->sim_inference_carry = true;
  const bool steer = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_STEER, /*auto_value=*/true);
  InferenceArgs *inference_args = &strategy->sim_inference_args;
  inference_args->steer_racks = steer ? INFERENCE_STEER_DEFAULT_RACKS : 0;
  inference_args->steer_rollouts = INFERENCE_STEER_DEFAULT_ROLLOUTS;
  // True steers wherever it can, auto only where it was measured to help.
  inference_args->steer_max_bag =
      play_chooser_settings_is_auto(settings, PLAY_CHOOSER_SETTING_PC_STEER)
          ? INFERENCE_STEER_DEFAULT_MAX_BAG
          : INFERENCE_STEER_MAX_MAX_BAG;
}

void play_chooser_strategy_apply_settings(PlayChooserStrategy *strategy,
                                          const PlayChooserSettings *settings) {
  strategy->pre_endgame_eval =
      play_chooser_settings_get_switch(settings, PLAY_CHOOSER_SETTING_PC_PEG,
                                       /*auto_value=*/true)
          ? PLAY_CHOOSER_EVAL_PEG
          : PLAY_CHOOSER_EVAL_SIM;
  strategy->endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME;
  strategy->endgame_plies = play_chooser_settings_get_int(
      settings, PLAY_CHOOSER_SETTING_PC_ENDGAME_PLIES);
  strategy->peg_scenario_stride = 0;
  strategy->peg_nested = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_PEG_NESTED, /*auto_value=*/false);
  strategy->peg_first_win = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_PEG_FIRST_WIN, /*auto_value=*/false);
  strategy->peg_nested_auto = play_chooser_settings_is_auto(
      settings, PLAY_CHOOSER_SETTING_PC_PEG_NESTED);
  strategy->peg_first_win_auto = play_chooser_settings_is_auto(
      settings, PLAY_CHOOSER_SETTING_PC_PEG_FIRST_WIN);
  strategy->peg_pessimistic = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_PEG_PESS, /*auto_value=*/false);
  strategy->peg_limit_tiles_left = !play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_PEG_ALL, /*auto_value=*/true);
  strategy->endgame_win_first = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_WIN_FIRST, /*auto_value=*/false);
  strategy->sim_max_candidates =
      play_chooser_settings_get_int(settings, PLAY_CHOOSER_SETTING_PC_PLAYS);
  strategy->sim_plies =
      play_chooser_settings_get_int(settings, PLAY_CHOOSER_SETTING_PC_PLIES);
  strategy->sim_min_play_iterations = play_chooser_settings_get_int(
      settings, PLAY_CHOOSER_SETTING_PC_MIN_ROLLOUTS);
  // The clock is split evenly. Early sims may stop before their slice ends, but
  // late ones only if asked to.
  PlayChooserClockRules *clock_rules = &strategy->clock_rules;
  *clock_rules = (PlayChooserClockRules){0};
  clock_rules->stop_early = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_STOP, /*auto_value=*/true);
  clock_rules->late_sims_stop = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_STOP, /*auto_value=*/false);
  clock_rules->stop_margin =
      play_chooser_settings_is_auto(settings,
                                    PLAY_CHOOSER_SETTING_PC_STOP_MARGIN)
          ? PLAY_CHOOSER_DEFAULT_STOP_MARGIN
          : settings->values[PLAY_CHOOSER_SETTING_PC_STOP_MARGIN] / 100.0;
  if (play_chooser_settings_get_switch(settings,
                                       PLAY_CHOOSER_SETTING_PC_OVERRUN,
                                       /*auto_value=*/false)) {
    clock_rules->overrun_slices = PLAY_CHOOSER_OVERRUN_SLICES;
    clock_rules->sim_hard_z = PLAY_CHOOSER_SIM_HARD_Z;
  }
  if (play_chooser_settings_get_switch(settings, PLAY_CHOOSER_SETTING_PC_SAVE,
                                       /*auto_value=*/false)) {
    clock_rules->late_sim_weight = PLAY_CHOOSER_LATE_SIM_WEIGHT;
  }
  strategy->use_book = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_BOOK, /*auto_value=*/true);
  strategy->sim_bag_cycle = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_BAG_CYCLE, /*auto_value=*/true);
  strategy->sim_finish_endgame = play_chooser_settings_get_switch(
      settings, PLAY_CHOOSER_SETTING_PC_FINISH, /*auto_value=*/true);
  // The census cannot steer rollouts with the exact PAT term.
  strategy->sim_use_census_rollout =
      (strategy->pat_rollout_disabled || !strategy->pat_rollout_exact) &&
      play_chooser_settings_get_switch(settings, PLAY_CHOOSER_SETTING_PC_CENSUS,
                                       /*auto_value=*/true);
  strategy->sim_census_rollout_auto =
      play_chooser_settings_is_auto(settings, PLAY_CHOOSER_SETTING_PC_CENSUS);
  play_chooser_apply_search_settings(strategy, settings);
  play_chooser_apply_inference_settings(strategy, settings);
}

PlayChooser *play_chooser_create(const PlayChooserStrategy *strategy) {
  if (strategy->pre_endgame_eval == PLAY_CHOOSER_EVAL_ENDGAME) {
    log_fatal("play chooser pre-endgame evaluation cannot be the endgame "
              "solver");
  }
  // The endgame (bag-empty) phase has no bag to draw from, so PEG and SIM do
  // not apply there: endgame_eval must be the exact solver or the static
  // fallback. (endgame_eval == PEG would silently degrade to STATIC, and SIM
  // would run a pointless rollout, contradicting the header contract.)
  if (strategy->endgame_eval != PLAY_CHOOSER_EVAL_STATIC &&
      strategy->endgame_eval != PLAY_CHOOSER_EVAL_ENDGAME) {
    log_fatal("play chooser endgame evaluation must be the endgame solver or "
              "the static fallback");
  }
  if ((strategy->pre_endgame_eval == PLAY_CHOOSER_EVAL_SIM ||
       strategy->endgame_eval == PLAY_CHOOSER_EVAL_SIM) &&
      strategy->win_pcts == NULL) {
    log_fatal("play chooser sim evaluation requires win percentages");
  }
  PlayChooser *play_chooser = (PlayChooser *)malloc_or_die(sizeof(PlayChooser));
  play_chooser->strategy = *strategy;
  play_chooser->report = (PlayChooserReport){0};
  play_chooser->move_list =
      move_list_create(play_chooser_get_move_list_capacity(strategy));
  play_chooser->sim_results = sim_results_create(0.0);
  play_chooser->sim_ctx = NULL;
  play_chooser->endgame_results = endgame_results_create();
  play_chooser->endgame_ctx = endgame_ctx_create();
  play_chooser->peg_result = (PegResult){0};
  play_chooser->sim_chose_play = false;
  play_chooser->keep_endgame_results = endgame_results_create();
  play_chooser->keep_endgame_ctx = endgame_ctx_create();
  play_chooser->challenge_endgame_results = endgame_results_create();
  play_chooser->challenge_endgame_ctx = endgame_ctx_create();
  play_chooser->endgame_tt = NULL;
  play_chooser->inference_results = NULL;
  play_chooser->inference_ctx = NULL;
  play_chooser->inference_carry = NULL;
  play_chooser->cube_player = cube_player_create(
      &strategy->cube_style, strategy->cube_match_strategy, strategy->seed);
  play_chooser->belief_tried = false;
  play_chooser->game_before_previous_move = NULL;
  play_chooser->previous_move = NULL;
  play_chooser->previous_cube_action = (InferenceCubeAction){0};
  play_chooser->game_history = NULL;
  play_chooser->game_inference_carry = NULL;
  return play_chooser;
}

const PlayChooserReport *
play_chooser_get_report(const PlayChooser *play_chooser) {
  return &play_chooser->report;
}

const SimResults *
play_chooser_get_sim_results(const PlayChooser *play_chooser) {
  return play_chooser->sim_results;
}

PlayChooserAnalysis play_chooser_get_analysis(const PlayChooser *play_chooser) {
  const PlayChooserReport *report = &play_chooser->report;
  PlayChooserAnalysis analysis = {0};
  if (report->used_book || report->fell_back) {
    return analysis;
  }
  switch (report->eval) {
  case PLAY_CHOOSER_EVAL_STATIC:
    break;
  case PLAY_CHOOSER_EVAL_SIM:
    if (play_chooser->sim_chose_play) {
      analysis.sim_results = play_chooser->sim_results;
      analysis.inference_results =
          report->inferred ? play_chooser->inference_results : NULL;
    }
    break;
  case PLAY_CHOOSER_EVAL_PEG:
    if (play_chooser->peg_result.n_top_cands > 0) {
      analysis.peg_result = &play_chooser->peg_result;
    }
    break;
  case PLAY_CHOOSER_EVAL_ENDGAME:
    analysis.endgame_results = play_chooser->endgame_results;
    analysis.endgame_ctx = play_chooser->endgame_ctx;
    break;
  }
  return analysis;
}

void play_chooser_destroy(PlayChooser *play_chooser) {
  if (play_chooser == NULL) {
    return;
  }
  move_list_destroy(play_chooser->move_list);
  sim_results_destroy(play_chooser->sim_results);
  sim_ctx_destroy(play_chooser->sim_ctx);
  endgame_results_destroy(play_chooser->endgame_results);
  endgame_ctx_destroy(play_chooser->endgame_ctx);
  peg_result_destroy(&play_chooser->peg_result);
  endgame_results_destroy(play_chooser->keep_endgame_results);
  endgame_ctx_destroy(play_chooser->keep_endgame_ctx);
  endgame_results_destroy(play_chooser->challenge_endgame_results);
  endgame_ctx_destroy(play_chooser->challenge_endgame_ctx);
  transposition_table_destroy(play_chooser->endgame_tt);
  inference_results_destroy(play_chooser->inference_results);
  inference_ctx_destroy(play_chooser->inference_ctx);
  inference_carry_destroy(play_chooser->inference_carry);
  cube_player_destroy(play_chooser->cube_player);
  free(play_chooser);
}

void play_chooser_start_new_game(PlayChooser *play_chooser) {
  if (play_chooser->inference_carry != NULL) {
    inference_carry_reset(play_chooser->inference_carry);
  }
  play_chooser->game_before_previous_move = NULL;
  play_chooser->previous_move = NULL;
  play_chooser->previous_cube_action = (InferenceCubeAction){0};
}

void play_chooser_set_previous_move(PlayChooser *play_chooser,
                                    const Game *game_before_move,
                                    const Move *move) {
  play_chooser->game_before_previous_move = game_before_move;
  play_chooser->previous_move = move;
}

void play_chooser_set_previous_cube_action(
    PlayChooser *play_chooser, const InferenceCubeAction *cube_action) {
  play_chooser->previous_cube_action = *cube_action;
}

void play_chooser_set_game_history(PlayChooser *play_chooser,
                                   GameHistory *game_history,
                                   InferenceCarry *carry) {
  play_chooser->game_history = game_history;
  play_chooser->game_inference_carry = carry;
}

// Whether the run the chooser plays in was asked to stop.
static bool play_chooser_run_was_stopped(const PlayChooserStrategy *strategy) {
  return strategy->run_thread_control != NULL &&
         thread_control_get_status(strategy->run_thread_control) ==
             THREAD_CONTROL_STATUS_USER_INTERRUPT;
}

// A search's own thread control, which the search sets and reads as it likes,
// linked to the strategy's, or without one the run's, so that a stop of
// either stops the search.
static ThreadControl *
play_chooser_thread_control_create(const PlayChooserStrategy *strategy) {
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  thread_control_set_parent(thread_control, strategy->thread_control != NULL
                                                ? strategy->thread_control
                                                : strategy->run_thread_control);
  return thread_control;
}

// Adds the letters a tile placement move takes from the player's rack
// (blanked tiles count as the blank).
static void play_chooser_add_played_letters_to_rack(const Move *move,
                                                    Rack *rack) {
  const int tiles_length = move_get_tiles_length(move);
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    MachineLetter ml = move_get_tile(move, tile_idx);
    if (ml == PLAYED_THROUGH_MARKER) {
      continue;
    }
    if (get_is_blanked(ml)) {
      ml = BLANK_MACHINE_LETTER;
    }
    rack_add_letter(rack, ml);
  }
}

// Whether the sim that chooses the play in game infers first: the chooser's
// sims infer, and it was told of a play of the opponent's that is not a pass.
static bool play_chooser_sim_infers(const PlayChooser *play_chooser) {
  return play_chooser->strategy.sim_use_inference &&
         play_chooser->game_before_previous_move != NULL &&
         play_chooser->previous_move != NULL &&
         move_get_type(play_chooser->previous_move) != GAME_EVENT_PASS;
}

double play_chooser_predict_inference_seconds(const Move *move, int bag_letters,
                                              int num_threads) {
  double thread_seconds = play_chooser_interpolate_by_bag(
      PLAY_CHOOSER_EXCHANGE_INFERENCE_SECONDS, bag_letters);
  if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    const int tiles_kept = RACK_SIZE - move_get_tiles_played(move);
    const int measured_tiles_kept =
        tiles_kept < DEFAULT_RACK_SIZE ? tiles_kept : DEFAULT_RACK_SIZE - 1;
    thread_seconds = tiles_kept >= 0 && tiles_kept < RACK_SIZE
                         ? fmax(play_chooser_interpolate_by_bag(
                                    PLAY_CHOOSER_INFERENCE_SECONDS_BY_KEPT
                                        [measured_tiles_kept],
                                    bag_letters),
                                PLAY_CHOOSER_SMALL_INFERENCE_SECONDS)
                         : PLAY_CHOOSER_SMALL_INFERENCE_SECONDS;
  }
  return thread_seconds / (double)(num_threads > 0 ? num_threads : 1);
}

// What the opponent did with the doubling cube while they held the rack of the
// play the chooser was told of, from the game's history when it has that.
static InferenceCubeAction
play_chooser_get_previous_cube_action(const PlayChooser *play_chooser) {
  if (play_chooser->game_history == NULL) {
    return play_chooser->previous_cube_action;
  }
  InferenceCubeAction cube_action;
  inference_get_cube_action(
      play_chooser->game_history,
      game_history_get_most_recent_move_event_index(play_chooser->game_history),
      &cube_action);
  return cube_action;
}

// The seconds that going by the opponent's accepting a double, if they did, is
// predicted to add to the inference from move. The racks are valued once more
// on the board of the double, always by the census, which takes as long as the
// smallest inference that uses it even for a few racks.
static double
play_chooser_predict_accept_seconds(const InferenceCubeAction *cube_action,
                                    const Move *move, int bag_letters,
                                    int num_threads) {
  if (!cube_action->accepted ||
      (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
       move_get_tiles_played(move) == RACK_SIZE)) {
    return 0.0;
  }
  const double census_seconds =
      play_chooser_interpolate_by_bag(PLAY_CHOOSER_INFERENCE_SECONDS_BY_KEPT
                                          [INFERENCE_CENSUS_MIN_TILES_TO_INFER],
                                      bag_letters) /
      (double)(num_threads > 0 ? num_threads : 1);
  return fmax(census_seconds, play_chooser_predict_inference_seconds(
                                  move, bag_letters, num_threads));
}

// The seconds the inference from the play the chooser was told of, which left
// bag_letters tiles in the bag, is expected to take without steering.
static double
play_chooser_predict_previous_move_seconds(const PlayChooser *play_chooser,
                                           int bag_letters, int num_threads) {
  const Move *move = play_chooser->previous_move;
  double seconds =
      play_chooser_predict_inference_seconds(move, bag_letters, num_threads);
  if (play_chooser->strategy.sim_inference_args.cube_trust > 0.0) {
    const InferenceCubeAction cube_action =
        play_chooser_get_previous_cube_action(play_chooser);
    seconds += play_chooser_predict_accept_seconds(&cube_action, move,
                                                   bag_letters, num_threads);
  }
  return seconds;
}

// The share of a sim's slice its inference and steering may take: INFINITY for
// no limit.
static double
play_chooser_get_inference_share(const PlayChooserStrategy *strategy) {
  return strategy->sim_inference_share > 0.0
             ? strategy->sim_inference_share
             : PLAY_CHOOSER_DEFAULT_INFERENCE_SHARE;
}

bool play_chooser_inference_helps(double slice_thread_seconds) {
  return slice_thread_seconds < PLAY_CHOOSER_NO_INFERENCE_MIN_SECONDS ||
         slice_thread_seconds >= PLAY_CHOOSER_NO_INFERENCE_MAX_SECONDS;
}

// Whether the inference from the play the chooser was told of is expected to
// fit in its share of a slice.
static bool play_chooser_inference_fits(const PlayChooser *play_chooser,
                                        int bag_letters,
                                        double slice_thread_seconds) {
  return play_chooser_predict_previous_move_seconds(play_chooser, bag_letters,
                                                    1) <=
         slice_thread_seconds *
             play_chooser_get_inference_share(&play_chooser->strategy);
}

// The most rollouts that steering makes.
static double play_chooser_get_most_steer_rollouts(const InferenceArgs *args) {
  return (double)args->steer_racks * (double)args->steer_rollouts *
         (double)INFERENCE_STEER_MAX_PLAYS;
}

// Limits the inference and the steering that args are for to their share of a
// slice of budget_seconds, zero for no time limit, and of what is left of the
// move's movegen budget. Steering is cut first: it gets what the inference is
// expected to leave, and does not run if that is too little for it. Out of
// time, steering still counts with half of its racks sampled. Out of
// generations it is thrown away (see inference_steer_fit), so it needs enough
// of them for every rack.
static void play_chooser_limit_inference(const PlayChooser *play_chooser,
                                         int bag_letters, double budget_seconds,
                                         uint64_t movegens_left,
                                         InferenceArgs *args) {
  const double share =
      play_chooser_get_inference_share(&play_chooser->strategy);
  const double predicted_seconds = play_chooser_predict_previous_move_seconds(
      play_chooser, bag_letters, args->num_threads);
  const double most_steer_rollouts = play_chooser_get_most_steer_rollouts(args);
  if (budget_seconds > 0.0) {
    args->steer_time_limit_seconds =
        budget_seconds * PLAY_CHOOSER_STEER_BUDGET_FRACTION;
    if (!isinf(share)) {
      args->time_limit_seconds = budget_seconds * share;
      args->steer_time_limit_seconds =
          fmin(args->steer_time_limit_seconds,
               args->time_limit_seconds - predicted_seconds);
      if (args->steer_time_limit_seconds <
          fmax(PLAY_CHOOSER_MIN_STEER_SECONDS,
               0.5 * most_steer_rollouts * PLAY_CHOOSER_STEER_ROLLOUT_SECONDS /
                   (double)args->num_threads)) {
        args->steer_racks = 0;
        args->steer_time_limit_seconds = 0.0;
      }
    }
  }
  if (movegens_left != UINT64_MAX) {
    double steer_movegens =
        (double)movegens_left * PLAY_CHOOSER_STEER_BUDGET_FRACTION;
    if (!isinf(share)) {
      steer_movegens =
          fmin(steer_movegens,
               (double)movegens_left * share -
                   predicted_seconds * (double)args->num_threads *
                       play_chooser_get_sim_movegen_rate(bag_letters));
    }
    // Each rack's plays are ranked once before their rollouts.
    const double most_steer_movegens =
        most_steer_rollouts * (double)INFERENCE_STEER_PLIES +
        (double)args->steer_racks;
    if (steer_movegens < 1.0 ||
        (!isinf(share) && steer_movegens < most_steer_movegens)) {
      args->steer_racks = 0;
    } else {
      args->steer_movegen_limit = (uint64_t)steer_movegens;
    }
  }
}

// Infers the tiles the opponent of the player on turn in game kept from the
// play the chooser was told of with the strategy's belief networks, into the
// chooser's inference results (belief_sim.h), conditioned on their keeping
// known_kept (tiles known from a phony; NULL or empty for none). Returns
// false, with the results untouched, when the strategy has none or they
// cannot infer this play: it is then inferred as it is without them.
static bool play_chooser_infer_previous_move_with_belief(
    PlayChooser *play_chooser, const Game *game, const Rack *known_kept,
    int num_threads) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  play_chooser->belief_tried = false;
  if (strategy->sim_belief == NULL) {
    return false;
  }
  if (play_chooser->inference_results == NULL) {
    play_chooser->inference_results = inference_results_create(NULL);
  }
  play_chooser->belief_tried = true;
  return belief_sim_infer(strategy->sim_belief, play_chooser->game_history,
                          game, known_kept, num_threads, strategy->seed,
                          strategy->sim_inference_args.leave_list_capacity,
                          play_chooser->inference_results,
                          &play_chooser->belief_report);
}

// The seconds that bringing the carry-over up to date with the opponent's
// earlier plays is predicted to add to an inference with args, whose game has
// bag_letters tiles in the bag after the play it infers.
static double play_chooser_predict_catch_up_seconds(const InferenceArgs *args,
                                                    int bag_letters) {
  if (!args->use_game_history || args->carry == NULL) {
    return 0.0;
  }
  const GameHistory *game_history = args->game_history;
  const int target_event_index =
      game_history_get_most_recent_move_event_index(game_history);
  int event_indexes[MAX_GAME_EVENTS];
  int events_left =
      inference_get_events_to_catch_up(args, target_event_index, event_indexes);
  double seconds = 0.0;
  // From the last event back, the bag gets back what each play drew from it.
  int bag_after = bag_letters;
  for (int event_idx = target_event_index; events_left > 0; event_idx--) {
    const GameEvent *event = game_history_get_event(game_history, event_idx);
    const bool is_missing = event_indexes[events_left - 1] == event_idx;
    const bool is_placement =
        game_event_get_type(event) == GAME_EVENT_TILE_PLACEMENT_MOVE;
    if (!is_missing && !is_placement) {
      continue;
    }
    const Move *move = validated_moves_get_move(game_event_get_vms(event), 0);
    if (is_missing) {
      seconds += play_chooser_predict_inference_seconds(move, bag_after,
                                                        args->num_threads);
      if (args->cube_trust > 0.0) {
        InferenceCubeAction cube_action;
        inference_get_cube_action(game_history, event_idx, &cube_action);
        seconds += play_chooser_predict_accept_seconds(
            &cube_action, move, bag_after, args->num_threads);
      }
      events_left--;
    }
    if (is_placement) {
      bag_after += move_get_tiles_played(move);
    }
  }
  return seconds;
}

// Infers the tiles the opponent of the player on turn in game kept from the
// play the chooser was told of, into the chooser's inference results. Returns
// false, with results that must not be used, if it ran out of time.
static bool play_chooser_infer_previous_move(PlayChooser *play_chooser,
                                             const Game *game, int num_threads,
                                             double budget_seconds,
                                             ThreadControl *thread_control,
                                             ErrorStack *error_stack) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  const Move *previous_move = play_chooser->previous_move;
  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const int ld_size = ld_get_size(game_get_ld(game));
  if (play_chooser->inference_results == NULL) {
    play_chooser->inference_results = inference_results_create(NULL);
  }
  // With the game's history, the inference keeps the carry-over it was
  // given up to date by itself; without, the chooser carries over from one
  // call to the next in its own.
  GameHistory *game_history = play_chooser->game_history;
  if (game_history == NULL && strategy->sim_inference_carry &&
      play_chooser->inference_carry == NULL) {
    play_chooser->inference_carry = inference_carry_create();
  }
  const bool is_tile_placement =
      move_get_type(previous_move) == GAME_EVENT_TILE_PLACEMENT_MOVE;
  rack_set_dist_size_and_reset(&play_chooser->target_played_tiles, ld_size);
  if (is_tile_placement) {
    play_chooser_add_played_letters_to_rack(previous_move,
                                            &play_chooser->target_played_tiles);
  }
  rack_set_dist_size_and_reset(&play_chooser->target_known_rack, ld_size);
  rack_copy(&play_chooser->nontarget_known_rack,
            player_get_rack(game_get_player(game, player_on_turn_index)));
  const InferenceArgs *settings = &strategy->sim_inference_args;
  InferenceArgs *args = &play_chooser->inference_args;
  infer_args_fill(
      args, settings->leave_list_capacity, settings->equity_margin,
      game_history, play_chooser->game_before_previous_move, num_threads,
      /*parent_worker_thread_index=*/0, /*print_interval=*/0, thread_control,
      /*use_game_history=*/game_history != NULL,
      settings->use_inference_cutoff_optimization, 1 - player_on_turn_index,
      move_get_score(previous_move),
      move_get_type(previous_move) == GAME_EVENT_EXCHANGE
          ? move_get_tiles_played(previous_move)
          : 0,
      &play_chooser->target_played_tiles, &play_chooser->target_known_rack,
      &play_chooser->nontarget_known_rack);
  args->temperature = settings->temperature;
  args->temperatures[0] = settings->temperatures[0];
  args->temperatures[1] = settings->temperatures[1];
  args->carry = game_history != NULL ? play_chooser->game_inference_carry
                                     : play_chooser->inference_carry;
  args->cube_trust = settings->cube_trust;
  args->cube_action = play_chooser->previous_cube_action;
  args->steer_racks = settings->steer_racks;
  args->steer_rollouts = settings->steer_rollouts;
  args->steer_max_bag = settings->steer_max_bag;
  const uint64_t movegens_left =
      movegen_budget_get_left(gen_get_movegen_budget());
  play_chooser_limit_inference(play_chooser, game_get_real_bag_size(game),
                               budget_seconds, movegens_left, args);
  if (is_tile_placement) {
    args->target_move = previous_move;
  }
  const double share = play_chooser_get_inference_share(strategy);
  // Earlier plays that were not inferred are inferred first. If there is no
  // time for that, this one is inferred without them.
  const int bag_letters = game_get_real_bag_size(game);
  if (!isinf(share) &&
      play_chooser_predict_catch_up_seconds(args, bag_letters) +
              play_chooser_predict_previous_move_seconds(
                  play_chooser, bag_letters, num_threads) >
          share *
              play_chooser_get_sim_thread_seconds(strategy, bag_letters,
                                                  budget_seconds,
                                                  gen_get_movegen_budget()) /
              (double)num_threads) {
    args->carry = NULL;
  }
  MovegenBudgetShare movegen_share;
  gen_start_movegen_budget_share(
      &movegen_share, movegens_left == UINT64_MAX || isinf(share)
                          ? 0
                          : (uint64_t)((double)movegens_left * share) + 1);
  infer(args, &play_chooser->inference_ctx, play_chooser->inference_results,
        error_stack);
  gen_end_movegen_budget_share(&movegen_share);
  return !inference_results_get_interrupted(play_chooser->inference_results);
}

// The chooser's shared transposition table, created on first use. Shared
// across the branch evaluations and the move-choosing solves so search
// results carry over between them.
static TranspositionTable *
play_chooser_get_endgame_tt(PlayChooser *play_chooser) {
  if (play_chooser->endgame_tt == NULL) {
    const double fraction = play_chooser->strategy.endgame_tt_fraction;
    play_chooser->endgame_tt = transposition_table_create(
        fraction > 0.0 ? fraction : PLAY_CHOOSER_ENDGAME_TT_FRACTION);
  }
  return play_chooser->endgame_tt;
}

static bool play_chooser_game_is_in_endgame(const Game *game) {
  return bag_get_letters(game_get_bag(game)) == 0;
}

// Whether the pre-endgame solver can solve game, by the tiles really in the
// bag: the game's bag also holds the opponent's when their rack is hidden.
static bool play_chooser_bag_suits_peg(const Game *game) {
  const int bag_letters = peg_compute_bag_size(game);
  return peg_supports_rack_size() && bag_letters >= PEG_MIN_BAG &&
         bag_letters <= PEG_MAX_BAG;
}

static play_chooser_eval_t
play_chooser_get_eval_for_phase(const PlayChooserStrategy *strategy,
                                const Game *game) {
  const bool in_endgame = play_chooser_game_is_in_endgame(game);
  const play_chooser_eval_t eval =
      in_endgame ? strategy->endgame_eval : strategy->pre_endgame_eval;
  // PEG only applies in the low-bag pre-endgame, and neither solver takes
  // racks too large for a small move. Where a solver cannot run, fall back to
  // SIM (when win_pcts are available) or STATIC.
  if ((eval == PLAY_CHOOSER_EVAL_PEG && !play_chooser_bag_suits_peg(game)) ||
      (eval == PLAY_CHOOSER_EVAL_ENDGAME && !endgame_supports_racks(game))) {
    return strategy->win_pcts != NULL ? PLAY_CHOOSER_EVAL_SIM
                                      : PLAY_CHOOSER_EVAL_STATIC;
  }
  return eval;
}

static int play_chooser_estimated_plays_remaining(const Game *game) {
  const int total_unplayed_tiles =
      bag_get_letters(game_get_bag(game)) +
      rack_get_total_letters(player_get_rack(game_get_player(game, 0))) +
      rack_get_total_letters(player_get_rack(game_get_player(game, 1)));
  int plays_remaining_for_player =
      (total_unplayed_tiles + PLAY_CHOOSER_TILES_PER_PLAY_PAIR - 1) /
      PLAY_CHOOSER_TILES_PER_PLAY_PAIR;
  if (plays_remaining_for_player < 1) {
    plays_remaining_for_player = 1;
  }
  return plays_remaining_for_player;
}

// Seconds already covered by the currently started overtime penalty period.
// At exact flag fall no period has started yet, so the first full period is
// available. At an exact later boundary, no time remains before the next
// penalty.
static double
play_chooser_get_overtime_window(const PlayChooserStrategy *strategy,
                                 const GameTimer *game_timer,
                                 int player_on_turn_index) {
  const double period_seconds = strategy->overtime_period_seconds;
  if (period_seconds <= 0.0) {
    return 0.0;
  }
  const double overtime_seconds =
      game_timer_get_overtime_seconds(game_timer, player_on_turn_index);
  if (overtime_seconds <= 0.0) {
    return period_seconds;
  }
  const double started_periods = ceil(overtime_seconds / period_seconds);
  const double window_seconds =
      started_periods * period_seconds - overtime_seconds;
  return window_seconds > 0.0 ? window_seconds : 0.0;
}

// The tiles left in the bag when the player on turn has made num_plays more
// plays, going by PLAY_CHOOSER_TILES_PER_PLAY_PAIR.
static int play_chooser_estimated_bag(int bag_letters, int num_plays) {
  const int letters_left =
      bag_letters - num_plays * PLAY_CHOOSER_TILES_PER_PLAY_PAIR;
  return letters_left > 0 ? letters_left : 0;
}

static bool play_chooser_bag_is_simmed(const PlayChooserStrategy *strategy,
                                       int bag_letters) {
  return bag_letters > (strategy->pre_endgame_eval == PLAY_CHOOSER_EVAL_PEG
                            ? PEG_MAX_BAG
                            : 0);
}

// How large the slice of a move with bag_letters in the bag is, next to 1 for
// most moves.
static double play_chooser_get_slice_weight(const PlayChooserStrategy *strategy,
                                            int bag_letters) {
  const double weight = strategy->clock_rules.late_sim_weight;
  if (weight <= 0.0 || bag_letters > PLAY_CHOOSER_LATE_SIM_MAX_BAG ||
      !play_chooser_bag_is_simmed(strategy, bag_letters)) {
    return 1.0;
  }
  return weight;
}

// Splits the seconds the player on turn can spend on their plays left, and
// notes what the current one may take of the later ones' if it is hard: a sim
// from other sims alone, so that it takes nothing from the solvers.
static PlayChooserMoveTime
play_chooser_split_clock(const PlayChooserStrategy *strategy, const Game *game,
                         double spendable_seconds, bool in_overtime) {
  const PlayChooserClockRules *clock_rules = &strategy->clock_rules;
  const int bag_letters = game_get_real_bag_size(game);
  const int num_plays = play_chooser_estimated_plays_remaining(game);
  const double weight = play_chooser_get_slice_weight(strategy, bag_letters);
  double total_weight = weight;
  double later_sims_weight = 0.0;
  for (int play_idx = 1; play_idx < num_plays; play_idx++) {
    const int later_bag = play_chooser_estimated_bag(bag_letters, play_idx);
    const double later_weight =
        play_chooser_get_slice_weight(strategy, later_bag);
    total_weight += later_weight;
    if (play_chooser_bag_is_simmed(strategy, later_bag)) {
      later_sims_weight += later_weight;
    }
  }
  // Every play left but the last also brings an increment, but no play may
  // spend one that is still to come.
  const double increment_seconds =
      in_overtime ? 0.0 : strategy->increment_seconds * (double)(num_plays - 1);
  PlayChooserMoveTime move_time = {.on_clock = true};
  move_time.seconds =
      fmin(spendable_seconds,
           (spendable_seconds + increment_seconds) * weight / total_weight);
  if (in_overtime || clock_rules->overrun_slices <= 1.0) {
    return move_time;
  }
  const bool is_sim = play_chooser_bag_is_simmed(strategy, bag_letters);
  const double later_seconds =
      is_sim ? spendable_seconds * later_sims_weight / total_weight
             : spendable_seconds;
  move_time.overrun_seconds =
      fmin((clock_rules->overrun_slices - 1.0) * move_time.seconds,
           PLAY_CHOOSER_OVERRUN_MOST_OF_LATER *
               fmin(later_seconds, spendable_seconds - move_time.seconds));
  if (is_sim) {
    const double most_seconds = PLAY_CHOOSER_OVERRUN_MOST_SIM_THREAD_SECONDS /
                                (double)play_chooser_get_num_threads(strategy);
    move_time.overrun_seconds = fmax(
        0.0, fmin(move_time.overrun_seconds, most_seconds - move_time.seconds));
  }
  return move_time;
}

// Budget for the on-turn player's current move: a flat budget when
// configured, otherwise the safely spendable part of the player's remaining
// clock (or current overtime period) split across their estimated plays.
PlayChooserMoveTime
play_chooser_get_move_time(const PlayChooserStrategy *strategy,
                           const Game *game) {
  PlayChooserMoveTime move_time = {0};
  if (strategy->fixed_seconds_per_move > 0.0) {
    move_time.seconds = strategy->fixed_seconds_per_move;
    const play_chooser_eval_t eval =
        play_chooser_get_eval_for_phase(strategy, game);
    if (eval == PLAY_CHOOSER_EVAL_PEG && strategy->fixed_peg_seconds > 0.0) {
      move_time.seconds = strategy->fixed_peg_seconds;
    } else if (eval == PLAY_CHOOSER_EVAL_ENDGAME &&
               strategy->fixed_endgame_seconds > 0.0) {
      move_time.seconds = strategy->fixed_endgame_seconds;
    }
    return move_time;
  }
  const GameTimer *game_timer = strategy->game_timer;
  const int player_on_turn_index = game_get_player_on_turn_index(game);
  if (game_timer == NULL ||
      game_timer_player_is_untimed(game_timer, player_on_turn_index)) {
    // A move generation budget is limit enough.
    move_time.seconds =
        movegen_budget_get_left(gen_get_movegen_budget()) == UINT64_MAX
            ? PLAY_CHOOSER_DEFAULT_UNTIMED_MOVE_SECONDS
            : INFINITY;
    return move_time;
  }
  const int plays_remaining_for_player =
      play_chooser_estimated_plays_remaining(game);
  const double seconds_remaining =
      game_timer_get_seconds_remaining(game_timer, player_on_turn_index);
  const bool in_overtime = seconds_remaining <= 0.0;
  const double spendable_window_seconds =
      in_overtime ? play_chooser_get_overtime_window(strategy, game_timer,
                                                     player_on_turn_index)
                  : seconds_remaining;
  double reserve_seconds = PLAY_CHOOSER_CLOCK_RESERVE_SECONDS;
  if (in_overtime) {
    reserve_seconds =
        fmax(reserve_seconds, strategy->overtime_period_seconds *
                                  PLAY_CHOOSER_OVERTIME_RESERVE_FRACTION);
  }
  reserve_seconds += (double)plays_remaining_for_player *
                     PLAY_CHOOSER_RESERVE_PER_PLAY_SECONDS;
  if (spendable_window_seconds > reserve_seconds) {
    const PlayChooserMoveTime slice = play_chooser_split_clock(
        strategy, game, spendable_window_seconds - reserve_seconds,
        in_overtime);
    if (slice.seconds >= PLAY_CHOOSER_MIN_MOVE_BUDGET_SECONDS) {
      return slice;
    }
  }
  move_time.on_clock = true;
  return move_time;
}

double play_chooser_get_seconds_for_move(const PlayChooserStrategy *strategy,
                                         const Game *game) {
  return play_chooser_get_move_time(strategy, game).seconds;
}

// The mover's chances once move is played, by the win% table: with the spread
// after it, and the leave that its equity counts, against a full rack.
static double play_chooser_get_static_win_pct(const WinPct *win_pcts,
                                              const Game *game,
                                              const Move *move) {
  const int player_index = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, player_index);
  const Player *opponent = game_get_player(game, 1 - player_index);
  const int bag_letters = game_get_real_bag_size(game);
  int kept_letters = rack_get_total_letters(player_get_rack(player));
  int bag_after = bag_letters;
  if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    const int tiles_played = move_get_tiles_played(move);
    const int tiles_drawn =
        tiles_played < bag_letters ? tiles_played : bag_letters;
    kept_letters += tiles_drawn - tiles_played;
    bag_after -= tiles_drawn;
  }
  const Equity opponent_lead = player_get_score(opponent) -
                               player_get_score(player) - move_get_equity(move);
  return 1.0 - (double)win_pct_get(win_pcts,
                                   (int)lround(equity_to_double(opponent_lead)),
                                   (unsigned int)bag_after, RACK_SIZE,
                                   (unsigned int)kept_letters);
}

bool play_chooser_game_is_decided(const PlayChooserStrategy *strategy,
                                  const Game *game, const MoveList *move_list) {
  if (strategy->win_pcts == NULL ||
      (unsigned int)game_get_real_bag_size(game) >
          win_pct_get_max_bag(strategy->win_pcts)) {
    return false;
  }
  int num_plays = move_list_get_count(move_list);
  if (num_plays > PLAY_CHOOSER_DECIDED_PLAYS) {
    num_plays = PLAY_CHOOSER_DECIDED_PLAYS;
  }
  int num_won = 0;
  int num_lost = 0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const double win_pct = play_chooser_get_static_win_pct(
        strategy->win_pcts, game, move_list_get_move(move_list, play_idx));
    num_won += win_pct > 1.0 - PLAY_CHOOSER_DECIDED_WIN_PCT ? 1 : 0;
    num_lost += win_pct < PLAY_CHOOSER_DECIDED_WIN_PCT ? 1 : 0;
  }
  return num_plays > 0 && (num_won == num_plays || num_lost == num_plays);
}

// The thread control a search for the chooser's own play runs under: the
// strategy's, which another thread may interrupt, or a new one of its own,
// which a stop of the run stops.
static ThreadControl *
play_chooser_search_thread_control(const PlayChooserStrategy *strategy) {
  if (strategy->thread_control != NULL) {
    return strategy->thread_control;
  }
  return play_chooser_thread_control_create(strategy);
}

// Destroys a thread control from play_chooser_search_thread_control, unless
// it is the strategy's.
static void
play_chooser_release_thread_control(const PlayChooserStrategy *strategy,
                                    ThreadControl *thread_control) {
  if (thread_control != strategy->thread_control) {
    thread_control_destroy(thread_control);
  }
}

static double play_chooser_get_min_budget_for_eval(play_chooser_eval_t eval) {
  if (eval == PLAY_CHOOSER_EVAL_ENDGAME) {
    return PLAY_CHOOSER_MIN_ENDGAME_BUDGET_SECONDS;
  }
  return PLAY_CHOOSER_MIN_MOVE_BUDGET_SECONDS;
}

static void play_chooser_choose_static_move(PlayChooser *play_chooser,
                                            Game *game, Move *out_move) {
  const Move *best_move = get_top_equity_move(game, play_chooser->move_list);
  move_copy(out_move, best_move);
}

// Generate the top static candidates and simulate them within the time
// budget. Returns false if no move could be produced.
static double play_chooser_util_w_winpct(const PlayChooserStrategy *strategy);
static double
play_chooser_util_spread_scale(const PlayChooserStrategy *strategy);

// Debug: what the play the chooser was told of is, for MAGPIE_CHOOSE_LOG.
static const char *
play_chooser_previous_move_kind(const PlayChooser *play_chooser) {
  if (play_chooser->previous_move == NULL) {
    return "none";
  }
  switch (move_get_type(play_chooser->previous_move)) {
  case GAME_EVENT_PASS:
    return "pass";
  case GAME_EVENT_EXCHANGE:
    return "exchange";
  default:
    return "play";
  }
}

// Debug: appends line to the file MAGPIE_CHOOSE_LOG names, when it is set.
// A log that cannot be written is skipped.
static void play_chooser_append_choose_log(const StringBuilder *line) {
  const char *choose_log = getenv("MAGPIE_CHOOSE_LOG");
  if (choose_log == NULL) {
    return;
  }
  ErrorStack *log_errors = error_stack_create();
  append_string_to_file(choose_log, string_builder_peek(line), log_errors);
  error_stack_destroy(log_errors);
}

// Debug: the chooser's sim as JSON, for MAGPIE_CHOOSE_LOG: each candidate's
// stats, best first, by ply.
static void play_chooser_write_sim_json(StringBuilder *log_sb, const Game *game,
                                        const SimResults *sim_results,
                                        bool inferred) {
  const int n = sim_results_get_number_of_plays(sim_results);
  const int plies = sim_results_get_num_plies(sim_results);
  string_builder_add_formatted_string(
      log_sb, "{\"inferred\":%s,\"iterations\":%llu,\"plies\":%d,\"plays\":[",
      inferred ? "true" : "false",
      (unsigned long long)sim_results_get_iteration_count(sim_results), plies);
  for (int i = 0; i < n; i++) {
    const SimmedPlay *disp =
        sim_results_get_display_simmed_play(sim_results, i);
    const SimmedPlay *sp = sim_results_get_simmed_play(
        sim_results, simmed_play_get_play_index_by_sort_type(disp));
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(game), simmed_play_get_move(sp),
                            game_get_ld(game), false);
    const Move *m = simmed_play_get_move(sp);
    string_builder_add_formatted_string(
        log_sb,
        "%s{\"move\":\"%s\",\"score\":%d,\"win\":%.4f,\"eq\":%.3f,"
        "\"n\":%llu,\"ply\":[",
        i ? "," : "", string_builder_peek(sb), equity_to_int(move_get_score(m)),
        100.0 * stat_get_mean(simmed_play_get_win_pct_stat(sp)),
        stat_get_mean(simmed_play_get_equity_stat(sp)),
        (unsigned long long)stat_get_num_samples(
            simmed_play_get_win_pct_stat(sp)));
    string_builder_destroy(sb);
    for (int ply = 0; ply < plies; ply++) {
      string_builder_add_formatted_string(
          log_sb,
          "%s{\"score\":%.3f,\"bingo\":%.5f,\"pass\":%llu,\"exch\":%llu,"
          "\"place\":%llu,\"bingos\":%llu",
          ply ? "," : "", stat_get_mean(simmed_play_get_score_stat(sp, ply)),
          stat_get_mean(simmed_play_get_bingo_stat(sp, ply)),
          (unsigned long long)simmed_play_get_ply_info_count(
              sp, ply, PLY_INFO_COUNT_PASS),
          (unsigned long long)simmed_play_get_ply_info_count(
              sp, ply, PLY_INFO_COUNT_EXCHANGE),
          (unsigned long long)simmed_play_get_ply_info_count(
              sp, ply, PLY_INFO_COUNT_TILE_PLACEMENT),
          (unsigned long long)simmed_play_get_ply_info_count(
              sp, ply, PLY_INFO_COUNT_BINGO));
      string_builder_add_formatted_string(log_sb, "}");
    }
    string_builder_add_formatted_string(log_sb, "]}");
  }
  string_builder_add_formatted_string(log_sb, "]}");
}

// Debug: the tiles a belief inference was conditioned on keeping, as
// "known", and how many of the worlds it drew lacked them, as
// "without_known" (none, when it was used). Nothing without known tiles.
static void play_chooser_write_belief_known(StringBuilder *log_sb,
                                            const Game *game,
                                            const BeliefSimReport *belief) {
  if (belief->num_known <= 0) {
    return;
  }
  const LetterDistribution *ld = game_get_ld(game);
  string_builder_add_formatted_string(log_sb, ",\"known\":\"");
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    for (int count = 0; count < belief->known[tile]; count++) {
      char *hl = ld_ml_to_hl(ld, (MachineLetter)tile);
      string_builder_add_formatted_string(log_sb, "%s", hl);
      free(hl);
    }
  }
  string_builder_add_formatted_string(log_sb, "\"");
  if (belief->status == BELIEF_SIM_STATUS_USED && belief->num_worlds > 0) {
    string_builder_add_formatted_string(log_sb, ",\"without_known\":%d",
                                        belief->worlds_without_known);
  }
}

// Debug: the inference a sim draws from, as a JSON object, for
// MAGPIE_CHOOSE_LOG.
static void play_chooser_write_inference_json(StringBuilder *log_sb,
                                              PlayChooser *play_chooser,
                                              const Game *game, bool tried,
                                              bool inferred, double seconds) {
  const Move *previous_move = play_chooser->previous_move;
  string_builder_add_formatted_string(
      log_sb, "{\"tried\":%s,\"inferred\":%s,\"seconds\":%.4f,\"of\":\"%s\"",
      tried ? "true" : "false", inferred ? "true" : "false", seconds,
      play_chooser_previous_move_kind(play_chooser));
  // The belief networks, when the strategy has them and the move is not a
  // pass: whether they inferred it, and how.
  const BeliefSimReport *belief =
      tried && play_chooser->belief_tried && previous_move != NULL &&
              move_get_type(previous_move) != GAME_EVENT_PASS
          ? &play_chooser->belief_report
          : NULL;
  const bool belief_used =
      belief != NULL && belief->status == BELIEF_SIM_STATUS_USED;
  if (belief != NULL) {
    string_builder_add_formatted_string(log_sb, ",\"belief\":{\"used\":%s",
                                        belief_used ? "true" : "false");
    play_chooser_write_belief_known(log_sb, game, belief);
    if (!belief_used) {
      string_builder_add_formatted_string(
          log_sb, ",\"reason\":\"%s\"",
          belief_sim_status_get_name(belief->status));
    } else {
      // The chance of each letter among the tiles kept, as the sim draws
      // them, and how far the furthest is from the exact chance below.
      const LetterDistribution *belief_ld = game_get_ld(game);
      double max_error = 0.0;
      for (int tile = 0; tile < BELIEF_TILES; tile++) {
        max_error = fmax(max_error, fabs(belief->sampled_present[tile] -
                                         belief->kept_present[tile]));
      }
      string_builder_add_formatted_string(
          log_sb,
          ",\"seconds\":%.4f,\"network_seconds\":%.4f,\"bag\":%d,"
          "\"kept\":%d,\"exchanged\":%d,\"worlds\":%d,\"unique\":%d,"
          "\"max_error\":%.5f,\"sampled\":{",
          belief->seconds, belief->network_seconds, belief->bag_after,
          belief->num_kept, belief->num_exchanged, belief->num_worlds,
          belief->num_unique_worlds, max_error);

      bool first_sampled = true;
      for (int tile = 0; tile < BELIEF_TILES; tile++) {
        if (belief->sampled_present[tile] <= 0.0 &&
            belief->kept_present[tile] <= 0.0) {
          continue;
        }
        char *hl = ld_ml_to_hl(belief_ld, (MachineLetter)tile);
        string_builder_add_formatted_string(log_sb, "%s\"%s\":%.4f",
                                            first_sampled ? "" : ",", hl,
                                            belief->sampled_present[tile]);
        free(hl);
        first_sampled = false;
      }
      string_builder_add_formatted_string(log_sb, "}");
    }
    string_builder_add_formatted_string(log_sb, "}");
  }
  if (inferred && play_chooser->inference_results != NULL) {
    const LetterDistribution *ld = game_get_ld(game);
    const int opponent_index = 1 - game_get_player_on_turn_index(game);
    InferenceSummary summary;
    inference_summary_fill(
        play_chooser->inference_results, ld,
        player_get_klv(game_get_player(game, opponent_index)), &summary);
    if (belief_used && summary.valid) {
      // The belief's distribution gives these exactly; the results hold
      // them as the worlds drawn from it have them.
      summary.telegraphed_bits = belief->bits;
      summary.kept.vowels = 0.0;
      summary.kept.face_value = 0.0;
      for (int tile = 0; tile < BELIEF_TILES; tile++) {
        summary.kept.letter_chance[tile] = belief->kept_present[tile];
        summary.kept.face_value +=
            belief->kept_mean[tile] *
            equity_to_double(ld_get_score(ld, (MachineLetter)tile));
        if (ld_get_is_vowel(ld, (MachineLetter)tile)) {
          summary.kept.vowels += belief->kept_mean[tile];
        }
      }
    }
    string_builder_add_formatted_string(
        log_sb, ",\"steered\":%s,\"racks\":%llu",
        !belief_used && inference_ctx_was_steered(play_chooser->inference_ctx)
            ? "true"
            : "false",
        (unsigned long long)stat_get_num_unique_samples(
            inference_results_get_equity_values(play_chooser->inference_results,
                                                INFERENCE_TYPE_LEAVE)));
    if (summary.valid) {
      string_builder_add_formatted_string(
          log_sb,
          ",\"temperature\":%.3f,\"bits\":%.4f,\"kept\":{\"count\":%d,"
          "\"vowels\":%.4f,\"vowels_random\":%.4f,\"face\":%.3f,"
          "\"face_random\":%.3f,\"leave\":%.3f,\"leave_random\":%.3f,"
          "\"letters\":{",
          summary.temperature, summary.telegraphed_bits, summary.kept.count,
          summary.kept.vowels, summary.kept.vowels_random,
          summary.kept.face_value, summary.kept.face_value_random,
          summary.kept.has_leave_value ? summary.kept.leave_value : 0.0,
          summary.kept.has_leave_value ? summary.kept.leave_value_random : 0.0);
      bool first = true;
      for (int ml = 0; ml < ld_get_size(ld); ml++) {
        if (summary.kept.letter_chance_random[ml] <= 0.0 &&
            summary.kept.letter_chance[ml] <= 0.0) {
          continue;
        }
        char *hl = ld_ml_to_hl(ld, (MachineLetter)ml);
        string_builder_add_formatted_string(
            log_sb, "%s\"%s\":[%.4f,%.4f]", first ? "" : ",", hl,
            summary.kept.letter_chance[ml],
            summary.kept.letter_chance_random[ml]);
        free(hl);
        first = false;
      }
      string_builder_add_formatted_string(log_sb, "}}");
    }
  }
  string_builder_add_formatted_string(log_sb, "}");
}

// Infers from the opponent's play as a sim with budget_seconds would before it
// starts, and reports it. Returns whether the inference is one to sim with.
static bool play_chooser_infer_for_sim(PlayChooser *play_chooser,
                                       const Game *game, double budget_seconds,
                                       double slice_thread_seconds,
                                       ThreadControl *thread_control,
                                       ErrorStack *error_stack) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  PlayChooserReport *report = &play_chooser->report;
  const int num_threads = play_chooser_get_num_threads(strategy);
  play_chooser->belief_tried = false;
  if (!play_chooser_sim_infers(play_chooser)) {
    return false;
  }
  // The belief networks go first. They condition their guess on the opponent's
  // keeping the tiles known from a phony, so that every rack the sim draws
  // holds them, and the sim is then not told of them.
  const Rack *known_opponent_rack = player_get_known_rack_from_phonies(
      game_get_player(game, 1 - game_get_player_on_turn_index(game)));
  Timer belief_timer;
  ctimer_start(&belief_timer);
  const bool believed = play_chooser_infer_previous_move_with_belief(
      play_chooser, game, known_opponent_rack, num_threads);
  report->used_belief = believed;
  report->inferred = believed;
  if (play_chooser->belief_tried) {
    report->inference_seconds = ctimer_elapsed_seconds(&belief_timer);
  }
  if (believed) {
    if (play_chooser_benchmark_is_enabled()) {
      play_chooser_benchmark_add(&play_chooser_benchmark_stats.sim_inferences,
                                 1);
    }
    return true;
  }
  // A sim that knows tiles of the opponent's rack does not draw from any other
  // inference (see rv_sim_reset), so none is made for it.
  if (known_opponent_rack != NULL && !rack_is_empty(known_opponent_rack)) {
    return false;
  }
  const int bag_letters = game_get_real_bag_size(game);
  report->predicted_inference_seconds =
      play_chooser_predict_previous_move_seconds(play_chooser, bag_letters,
                                                 num_threads);
  if ((strategy->sim_inference_auto &&
       !play_chooser_inference_helps(slice_thread_seconds)) ||
      !play_chooser_inference_fits(play_chooser, bag_letters,
                                   slice_thread_seconds)) {
    report->inference_skipped = true;
    return false;
  }
  Timer inference_timer;
  ctimer_start(&inference_timer);
  const bool inferred = play_chooser_infer_previous_move(
      play_chooser, game, num_threads, budget_seconds, thread_control,
      error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  report->inferred = inferred;
  report->inference_stopped = !inferred;
  report->inference_seconds += ctimer_elapsed_seconds(&inference_timer);
  report->steered = inference_ctx_was_steered(play_chooser->inference_ctx);
  if (inferred && play_chooser_benchmark_is_enabled()) {
    play_chooser_benchmark_add(&play_chooser_benchmark_stats.sim_inferences, 1);
  }
  return inferred;
}

// Sets how a sim that chooses a play on a clock may stop early or run on.
static void
play_chooser_set_sim_clock_rules(const PlayChooserClockRules *clock_rules,
                                 int bag_letters, double overrun_seconds,
                                 SimArgs *sim_args) {
  BAIOptions *bai_options = &sim_args->bai_options;
  const bool is_late = bag_letters <= PLAY_CHOOSER_LATE_SIM_MAX_BAG;
  const double delta =
      is_late ? PLAY_CHOOSER_LATE_SIM_STOP_DELTA : PLAY_CHOOSER_STOP_DELTA;
  const double margin = clock_rules->stop_margin;
  if (clock_rules->stop_early && (!is_late || clock_rules->late_sims_stop)) {
    bai_options->threshold = BAI_THRESHOLD_GK16;
    bai_options->delta = delta;
    if (margin > 0.0) {
      bai_options->prune_options.similar_margin = margin;
      bai_options->prune_options.margin_for_all = true;
    }
    // The census is only built for enough rollouts. As many as fit in the slice
    // are expected, since a choice that matters is one that does not stop.
    sim_args->expected_rollouts = UINT64_MAX;
  }
  bai_options->overrun = (BAIOverrunOptions){
      .seconds = overrun_seconds,
      .hard_z = clock_rules->sim_hard_z,
      .delta = delta,
      .margin = margin,
  };
}

// Chooses the on-turn player's best move by simulation, returning it in
// out_move. out_simulated (optional) reports whether a sim actually ran: a
// single-candidate position is short-circuited to that move WITHOUT simming, so
// sim_results is left untouched and callers that read it must not use it.
// A sim that is choosing_play may use LAMC and RLAMC and infers from the
// opponent's play first (see play_chooser_sim_infers), and out_inferred
// (optional) reports whether it did. A sim stopped before every candidate had a
// sample chooses nothing, and out_move is then the top static candidate.
static bool play_chooser_run_sim(PlayChooser *play_chooser, Game *game,
                                 PlayChooserMoveTime move_time,
                                 bool choosing_play, Move *out_move,
                                 bool *out_simulated, bool *out_inferred,
                                 ErrorStack *error_stack) {
  if (out_simulated != NULL) {
    *out_simulated = false;
  }
  if (out_inferred != NULL) {
    *out_inferred = false;
  }
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  MoveList *move_list = play_chooser->move_list;
  move_list_reset(move_list);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = move_list,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  generate_moves(&gen_args);
  // Recording every play leaves the list a min-heap, whose first play is the
  // worst one kept. The list is put best first: its first play is then the
  // top static candidate, which stands in below for a sim that could not
  // choose, and the sim gives its candidates their first samples from the
  // best static candidate down.
  move_list_sort_moves(move_list);
  const int num_plays = move_list_get_count(move_list);
  if (num_plays == 0) {
    return false;
  }
  if (num_plays == 1) {
    move_copy(out_move, move_list_get_move(move_list, 0));
    return true;
  }

  // A branch of a challenge decision chooses no play, and is not reported.
  PlayChooserReport branch_report = {0};
  PlayChooserReport *report =
      choosing_play ? &play_chooser->report : &branch_report;
  const bool on_clock = choosing_play && move_time.on_clock;
  if (on_clock && strategy->clock_rules.overrun_slices > 1.0 &&
      play_chooser_game_is_decided(strategy, game, move_list)) {
    report->sim_decided_game = true;
    // Nothing but spread is left to gain.
    move_time.overrun_seconds = 0.0;
  }
  const double budget_seconds = move_time.seconds;
  const int num_threads = play_chooser_get_num_threads(strategy);
  ThreadControl *thread_control = play_chooser_search_thread_control(strategy);

  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const Player *opponent = game_get_player(game, 1 - player_on_turn_index);
  Rack *known_opponent_rack = player_get_known_rack_from_phonies(opponent);

  const int bag_letters = game_get_real_bag_size(game);
  const double slice_thread_seconds = play_chooser_get_sim_thread_seconds(
      strategy, bag_letters, budget_seconds, gen_get_movegen_budget());
  // The inference is made here and handed to the sim, so that its time comes
  // out of the sim's budget.
  const bool sim_with_inference =
      choosing_play && play_chooser_infer_for_sim(
                           play_chooser, game, budget_seconds,
                           slice_thread_seconds, thread_control, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    play_chooser_release_thread_control(strategy, thread_control);
    return false;
  }
  if (out_inferred != NULL) {
    *out_inferred = sim_with_inference;
  }
  double sim_budget_seconds = budget_seconds;
  if (budget_seconds > 0.0 && report->inference_seconds > 0.0) {
    sim_budget_seconds = fmax(budget_seconds - report->inference_seconds,
                              PLAY_CHOOSER_MIN_SIM_SECONDS_AFTER_INFERENCE);
  }

  // The sim takes the best of the list, as many as its time pays for.
  report->sim_thread_seconds = play_chooser_get_sim_thread_seconds(
      strategy, bag_letters, sim_budget_seconds, gen_get_movegen_budget());
  const PlayChooserSimPlan sim_plan =
      play_chooser_plan_sim(strategy, bag_letters, slice_thread_seconds,
                            report->sim_thread_seconds, choosing_play);
  const PlayChooserSimSize sim_size = sim_plan.size;
  move_list_truncate(move_list, sim_size.max_candidates);
  const int num_candidates = move_list_get_count(move_list);
  // The utility weights are the chooser's own, so the sim ranks by (and
  // records) the same win%+spread blend used as the branch's value below.
  SimArgs sim_args = {0};
  sim_args_fill(
      sim_size.plies, move_list, num_candidates,
      // The networks' guess holds the known tiles.
      report->used_belief ? NULL : known_opponent_rack, strategy->win_pcts,
      play_chooser->inference_results, thread_control, game, sim_with_inference,
      /*use_heat_map=*/false, num_threads,
      /*print_interval=*/0,
      /*max_num_display_plays=*/num_candidates,
      /*max_num_display_plies=*/sim_size.plies, strategy->seed,
      /*max_iterations=*/(uint64_t)1e15, (uint64_t)sim_plan.min_play_iterations,
      /*scond=*/0.0, BAI_THRESHOLD_NONE,
      /*time_limit_seconds=*/sim_budget_seconds, BAI_SAMPLING_RULE_TOP_TWO_IDS,
      /*cutoff=*/0.0, play_chooser_util_w_winpct(strategy),
      strategy->utility_w_spread, play_chooser_util_spread_scale(strategy),
      /*use_margin_forecast=*/false, &play_chooser->inference_args, &sim_args);
  sim_args.use_precomputed_inference = sim_with_inference;
  sim_args.pat_rollout_disabled = strategy->pat_rollout_disabled;
  sim_args.pat_rollout_disabled_classes_mask =
      strategy->pat_rollout_disabled_classes_mask;
  sim_args.pat_rollout_exact = strategy->pat_rollout_exact;
  sim_args.bag_cycle = strategy->sim_bag_cycle;
  sim_args.use_census_rollout = strategy->sim_use_census_rollout;
  sim_args.census_rollout_auto = strategy->sim_census_rollout_auto;
  if (strategy->sim_census_rollout_sims_at_once > 0) {
    sim_args.census_rollout_sims_at_once =
        strategy->sim_census_rollout_sims_at_once;
  }
  sim_args.finish_endgame = strategy->sim_finish_endgame;
  if (sim_plan.lamc_share > 0.0) {
    sim_args.lamc_args = strategy->sim_lamc_args;
    sim_args.lamc_args.enabled = true;
    sim_args.lamc_args.explore_share = sim_plan.lamc_share;
  }
  if (sim_plan.use_rlamc) {
    sim_args.rlamc_args = strategy->sim_rlamc_args;
  }
  const bool is_recorded = choosing_play && strategy->sim_recorder != NULL;
  if (on_clock || is_recorded) {
    play_chooser_set_sim_clock_rules(&strategy->clock_rules,
                                     game_get_real_bag_size(game),
                                     move_time.overrun_seconds, &sim_args);
  }
  if (is_recorded) {
    sim_args.bai_options.overrun =
        (BAIOverrunOptions){.seconds = strategy->sim_recorder_extra_seconds,
                            .recorder = strategy->sim_recorder};
  }

  // The persistent SimCtx recycles the simmer's allocations across calls
  // (samples themselves are reset per simulation by the engine).
  simulate(&sim_args, &play_chooser->sim_ctx, play_chooser->sim_results,
           error_stack);
  if (error_stack_is_empty(error_stack) &&
      play_chooser_run_was_stopped(strategy)) {
    // A stop between the inference and the sim leaves the results of an earlier
    // sim, whose best play may not even be on this rack.
    play_chooser_release_thread_control(strategy, thread_control);
    return false;
  }
  // Debug: one JSON line for each sim the chooser runs (MAGPIE_CHOOSE_LOG):
  // its budget, the inference it drew from, and every candidate's results.
  if (getenv("MAGPIE_CHOOSE_LOG") != NULL) {
    StringBuilder *log_sb = string_builder_create();
    string_builder_add_formatted_string(
        log_sb,
        "{\"bag\":%d,\"budget\":%.3f,\"sim_budget\":%.3f,\"plies\":%d,"
        "\"candidates\":%d,\"inference\":",
        bag_letters, budget_seconds, sim_budget_seconds, sim_size.plies,
        num_candidates);
    play_chooser_write_inference_json(
        log_sb, play_chooser, game,
        /*tried=*/report->inferred || report->inference_stopped ||
            report->inference_seconds > 0.0,
        sim_with_inference, report->inference_seconds);
    string_builder_add_string(log_sb, ",\"sim\":");
    play_chooser_write_sim_json(log_sb, game, play_chooser->sim_results,
                                sim_with_inference);
    string_builder_add_string(log_sb, "}\n");
    play_chooser_append_choose_log(log_sb);
    string_builder_destroy(log_sb);
  }
  if (play_chooser_benchmark_is_enabled()) {
    play_chooser_benchmark_add(&play_chooser_benchmark_stats.sim_calls, 1);
    play_chooser_benchmark_add(
        &play_chooser_benchmark_stats.sim_iterations,
        sim_results_get_iteration_count(play_chooser->sim_results));
    play_chooser_benchmark_add(
        &play_chooser_benchmark_stats.sim_nodes,
        sim_results_get_node_count(play_chooser->sim_results));
    play_chooser_benchmark_add(
        &play_chooser_benchmark_stats.sim_census_rollouts,
        sim_results_get_census_rollout(play_chooser->sim_results) ? 1 : 0);
  }
  play_chooser_release_thread_control(strategy, thread_control);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  report->sim_plays =
      sim_results_get_number_of_plays(play_chooser->sim_results);
  report->sim_plies = sim_size.plies;
  report->sim_rollouts =
      sim_results_get_iteration_count(play_chooser->sim_results);
  // sim_results only lends its BAI results out unlocked, and the sim is over.
  BAIResult *bai_result = sim_results_get_bai_result(play_chooser->sim_results);
  report->sim_stopped_early =
      bai_result_get_status(bai_result) == BAI_RESULT_STATUS_THRESHOLD;
  report->ran_on = bai_result_get_ran_past_limit(bai_result);
  const LamcReport *lamc_report =
      sim_ctx_get_lamc_report(play_chooser->sim_ctx);
  if (lamc_report != NULL) {
    report->used_lamc = true;
    report->lamc_seconds = lamc_report->explore_seconds;
  }
  report->used_rlamc = sim_plan.use_rlamc;
  report->used_census =
      sim_results_get_census_rollout(play_chooser->sim_results);

  // A sim that its time budget or the move's movegen budget stopped before
  // every candidate had a sample has not chosen among them (see
  // sim_results_all_plays_sampled).
  const Move *best_move = NULL;
  if (sim_results_all_plays_sampled(play_chooser->sim_results)) {
    best_move = sim_results_get_best_move(play_chooser->sim_results);
  }
  if (choosing_play) {
    play_chooser->sim_chose_play = best_move != NULL;
  }
  if (best_move == NULL) {
    // The sim could not pick a winner; fall back to the top equity move
    // from the candidates already generated, which are best first.
    best_move = move_list_get_move(move_list, 0);
    report->eval = PLAY_CHOOSER_EVAL_STATIC;
    report->fell_back = true;
  }
  if (out_simulated != NULL) {
    *out_simulated = true;
  }
  move_copy(out_move, best_move);
  return true;
}

// Requested endgame solve depth in plies.
static int play_chooser_get_endgame_plies(const PlayChooserStrategy *strategy) {
  if (strategy->endgame_plies > 0) {
    return strategy->endgame_plies;
  }
  return MAX_VARIANT_LENGTH;
}

// Solve the endgame within the time budget using the given context and
// the chooser's shared transposition table. external_thread_control may
// be NULL, in which case one is created for the solve; a caller-provided
// one allows another thread to interrupt the solve. When use_window is
// true, the solve searches the fixed [window_alpha, window_beta] window
// (in final-spread units) and the reported value is a bound relative to
// that window rather than an exact value. Returns false if no move could
// be produced.
static bool play_chooser_run_endgame(
    const PlayChooserStrategy *strategy, EndgameCtx **endgame_ctx,
    EndgameResults *endgame_results, TranspositionTable *shared_tt,
    const Game *game, int num_threads, double budget_seconds,
    ThreadControl *external_thread_control, bool use_window,
    int32_t window_alpha, int32_t window_beta, Move *out_move,
    int32_t *out_value, ErrorStack *error_stack) {
  const int64_t deadline_ns =
      budget_seconds > 0.0
          ? ctimer_monotonic_ns() + (int64_t)(budget_seconds * 1.0e9)
          : 0;
  ThreadControl *thread_control = external_thread_control;
  if (thread_control == NULL) {
    thread_control = play_chooser_thread_control_create(strategy);
  }
  EndgameArgs endgame_args = {0};
  endgame_args_fill(
      thread_control, game, /*tt_fraction_of_mem=*/0.0,
      play_chooser_get_endgame_plies(strategy),
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, num_threads,
      /*use_heuristics=*/true, /*num_top_moves=*/1,
      /*per_ply_callback=*/NULL, /*per_ply_callback_data=*/NULL,
      /*before_search_callback=*/NULL, /*before_search_callback_data=*/NULL,
      /*per_root_move_callback=*/NULL, /*per_root_move_callback_data=*/NULL,
      DUAL_LEXICON_MODE_IGNORANT, /*forced_pass_bypass=*/true,
      /*incremental_movegen=*/true, /*disable_best_reply_shortcuts=*/false,
      /*enable_pv_display=*/false, /*soft_time_limit=*/budget_seconds * 0.9,
      /*hard_time_limit=*/budget_seconds, strategy->seed,
      /*skip_word_pruning=*/false, shared_tt, /*max_workers=*/0,
      /*first_win=*/false, /*first_win_fallback_moves=*/0, use_window,
      window_alpha, window_beta, deadline_ns,
      /*actual_move=*/NULL, &endgame_args);

  endgame_solve(endgame_ctx, &endgame_args, endgame_results, error_stack);
  if (play_chooser_benchmark_is_enabled()) {
    play_chooser_benchmark_add(&play_chooser_benchmark_stats.endgame_calls, 1);
    if (*endgame_ctx != NULL) {
      play_chooser_benchmark_add(&play_chooser_benchmark_stats.endgame_nodes,
                                 endgame_ctx_get_nodes_searched(*endgame_ctx));
    }
    const PVLine *const benchmark_pv =
        endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
    if (benchmark_pv->num_moves > 0 && benchmark_pv->negamax_depth > 0) {
      play_chooser_benchmark_add(&play_chooser_benchmark_stats.endgame_depth,
                                 (uint64_t)benchmark_pv->negamax_depth);
    }
  }
  if (external_thread_control == NULL) {
    thread_control_destroy(thread_control);
  }
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  const PVLine *pv_line =
      endgame_results_get_pvline(endgame_results, ENDGAME_RESULT_BEST);
  if (pv_line->num_moves == 0) {
    // Choosing a play needs the line's first move. A value needs only a
    // completed ply: a transposition table entry can settle the root with no
    // line at all, as when a null-window resolve or a later decision finds
    // the position already searched.
    if (out_move != NULL ||
        endgame_results_get_depth(endgame_results, ENDGAME_RESULT_BEST) < 1) {
      return false;
    }
  }
  if (out_move != NULL) {
    small_move_to_move(out_move, &pv_line->moves[0], game_get_board(game));
  }
  if (out_value != NULL) {
    *out_value =
        endgame_results_get_value(endgame_results, ENDGAME_RESULT_BEST);
  }
  return true;
}

static double play_chooser_get_spread(const Game *game);
static double play_chooser_get_final_spread(const Game *game);

// Whether the endgame solve that filled in the chooser's results proved its
// value, rather than stop at a depth.
static bool play_chooser_endgame_is_solved(const PlayChooser *play_chooser) {
  return endgame_results_get_depth(play_chooser->endgame_results,
                                   ENDGAME_RESULT_BEST) >= MAX_VARIANT_LENGTH;
}

static bool play_chooser_run_move_endgame(PlayChooser *play_chooser,
                                          const Game *game,
                                          double budget_seconds,
                                          bool only_winner, Move *out_move,
                                          int32_t *out_value,
                                          ErrorStack *error_stack) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  return play_chooser_run_endgame(
      strategy, &play_chooser->endgame_ctx, play_chooser->endgame_results,
      play_chooser_get_endgame_tt(play_chooser), game,
      play_chooser_get_num_threads(strategy), budget_seconds,
      /*external_thread_control=*/strategy->thread_control,
      /*use_window=*/only_winner,
      /*window_alpha=*/-1, /*window_beta=*/1, out_move, out_value, error_stack);
}

// Solves the endgame in game for the play with the most spread within
// budget_seconds, zero for no limit, and for overrun_seconds more if the last
// depth finished changed the best play or none was finished. The second solve
// takes what the first left in the table, and counts if it got as deep.
static bool play_chooser_choose_best_endgame_move(
    PlayChooser *play_chooser, const Game *game, double budget_seconds,
    double overrun_seconds, Move *out_move, ErrorStack *error_stack) {
  Timer timer;
  ctimer_start(&timer);
  const bool chose = play_chooser_run_move_endgame(
      play_chooser, game, budget_seconds, /*only_winner=*/false, out_move,
      /*out_value=*/NULL, error_stack);
  const EndgameResults *results = play_chooser->endgame_results;
  const int depth = endgame_results_get_depth(results, ENDGAME_RESULT_BEST);
  if (overrun_seconds <= 0.0 || !error_stack_is_empty(error_stack) ||
      play_chooser_endgame_is_solved(play_chooser) ||
      play_chooser_get_endgame_plies(&play_chooser->strategy) <= depth ||
      (chose && depth >= 1 &&
       !endgame_results_get_best_play_changed(results))) {
    return chose;
  }
  play_chooser->report.ran_on = true;
  const double seconds_left =
      fmax(budget_seconds - ctimer_elapsed_seconds(&timer), 0.0) +
      overrun_seconds;
  Move later_move;
  const bool chose_later = play_chooser_run_move_endgame(
      play_chooser, game, seconds_left, /*only_winner=*/false, &later_move,
      /*out_value=*/NULL, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  if (chose_later && (!chose || endgame_results_get_depth(
                                    results, ENDGAME_RESULT_BEST) >= depth)) {
    move_copy(out_move, &later_move);
    return true;
  }
  return chose;
}

// Chooses the endgame play in game within budget_seconds, zero for no limit,
// or overrun_seconds more if it is hard. With endgame_win_first, part of the
// time finds out whether the position is won. If it is, a solve for the most
// spread takes the rest, and the winning play stands unless that finishes:
// until then it might prefer a play that does not win. Otherwise the rest is an
// ordinary solve.
static bool
play_chooser_choose_endgame_move(PlayChooser *play_chooser, const Game *game,
                                 double budget_seconds, double overrun_seconds,
                                 Move *out_move, ErrorStack *error_stack) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  if (!strategy->endgame_win_first ||
      play_chooser_get_endgame_plies(strategy) < MAX_VARIANT_LENGTH) {
    return play_chooser_choose_best_endgame_move(
        play_chooser, game, budget_seconds, overrun_seconds, out_move,
        error_stack);
  }
  Timer timer;
  ctimer_start(&timer);
  const uint64_t movegens_left =
      movegen_budget_get_left(gen_get_movegen_budget());
  MovegenBudgetShare movegen_share;
  gen_start_movegen_budget_share(
      &movegen_share,
      movegens_left == UINT64_MAX
          ? 0
          : (uint64_t)((double)movegens_left * PLAY_CHOOSER_WIN_FIRST_SHARE) +
                1);
  Move winning_move;
  int32_t value = 0;
  const bool searched = play_chooser_run_move_endgame(
      play_chooser, game, budget_seconds * PLAY_CHOOSER_WIN_FIRST_SHARE,
      /*only_winner=*/true, &winning_move, &value, error_stack);
  gen_end_movegen_budget_share(&movegen_share);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  const bool won = searched && play_chooser_endgame_is_solved(play_chooser) &&
                   play_chooser_get_spread(game) + (double)value > 0.0;
  const double seconds_left =
      budget_seconds > 0.0
          ? fmax(budget_seconds - ctimer_elapsed_seconds(&timer),
                 PLAY_CHOOSER_MIN_MOVE_BUDGET_SECONDS)
          : 0.0;
  const bool chose = play_chooser_choose_best_endgame_move(
      play_chooser, game, seconds_left, overrun_seconds, out_move, error_stack);
  play_chooser->report.endgame_won_first = won;
  if (won && error_stack_is_empty(error_stack) &&
      !(chose && play_chooser_endgame_is_solved(play_chooser))) {
    move_copy(out_move, &winning_move);
    return true;
  }
  return chose;
}

// The value of one challenge branch. `valid` distinguishes a genuine
// evaluation from one that could not be produced (e.g. a PEG solve that
// finished no candidate before a severe deadline) -- an explicit signal
// rather than an in-band sentinel value, so a real 0.0 is never mistaken for
// "no result". `value` is meaningful only when valid.
typedef struct PlayChooserBranchValue {
  bool valid;
  double value;
} PlayChooserBranchValue;

static const PlayChooserBranchValue PLAY_CHOOSER_BRANCH_INVALID = {false, 0.0};

static PlayChooserBranchValue play_chooser_branch_value(double value) {
  return (PlayChooserBranchValue){true, value};
}

// A detected phony is challenged by default. The chooser keeps it only when it
// has two valid branch evaluations and keeping is strictly better; if either
// branch could not be evaluated (a severe budget, a failed solve) the chooser
// falls back to the default and takes the phony off rather than gift the
// opponent an unchallenged invalid play. Two valid ties also challenge --
// challenging a play already judged invalid always succeeds, so a tie has no
// downside.
static bool play_chooser_should_challenge(PlayChooserBranchValue keep,
                                          PlayChooserBranchValue challenge) {
  if (!keep.valid || !challenge.valid) {
    return true;
  }
  return challenge.value >= keep.value;
}

// Utility weights with the simmer's defaults filled in for the unset (zero)
// case, so a strategy left zero-initialized values a branch by pure win%
// exactly like the simmer's default (w_spread == 0 short-circuits the
// sigmoid). w_spread's 0.0 default needs no filling. A win% weight of zero
// beside a spread weight is not unset: that player values spread alone.
static double play_chooser_util_w_winpct(const PlayChooserStrategy *strategy) {
  return strategy->utility_w_winpct > 0.0 || strategy->utility_w_spread > 0.0
             ? strategy->utility_w_winpct
             : 1.0;
}
static double play_chooser_util_spread_scale(const PlayChooserStrategy *s) {
  return s->utility_spread_scale > 0.0 ? s->utility_spread_scale : 100.0;
}

// Score+win utility of a branch, on the simmer's [0, 1] scale (sim_args.h's
// sim_utility_blend): win% blended with a sigmoid of the mean spread so that
// margin matters and equal-win% branches are separated by score.
static double play_chooser_peg_utility(const PlayChooserStrategy *strategy,
                                       double win_pct, double mean_spread) {
  return sim_utility_blend(win_pct, double_to_equity(mean_spread),
                           play_chooser_util_w_winpct(strategy),
                           strategy->utility_w_spread,
                           play_chooser_util_spread_scale(strategy));
}

// Same utility for a decided (final) spread: the win% component is a hard
// win/loss/tie (the outcome is known), but the sigmoid-of-spread component
// still rewards the margin, so a big endgame or game-over win outranks a
// narrow one and stays comparable to a pre-endgame branch's utility.
static double play_chooser_peg_decided_utility(const PlayChooserStrategy *s,
                                               double final_spread) {
  double win_pct = 0.5; // tie
  if (final_spread > 0.0) {
    win_pct = 1.0;
  } else if (final_spread < 0.0) {
    win_pct = 0.0;
  }
  return play_chooser_peg_utility(s, win_pct, final_spread);
}

// What the belief networks (-ibelief) made of the opponent's last play for a
// pre-endgame solve the chooser chooses its play by: the solve weighs each
// way the bag could be by the chance of the opponent rack it leaves
// (belief_peg.h), when the networks can guess what the opponent kept.
typedef struct PlayChooserPegBelief {
  // The strategy has the networks (otherwise nothing below is set).
  bool tried;
  // Why the solve weighs every draw alike, when it does; NULL otherwise.
  const char *reason;
  BeliefSimReport report;
  // The racks' chances for the solve; NULL when there are none.
  BeliefPeg *belief_peg;
  // Whether the solve used them (PegResult.opp_rack_weighted).
  bool weighted;
} PlayChooserPegBelief;

// Guesses what the opponent kept from the play the chooser was told of, for
// play_chooser_run_peg. The gates are those of the sims' belief inference
// (belief_sim_infer); a pass, an exchange and a play that kept no tiles leave
// every draw alike.
static void play_chooser_peg_belief_prepare(PlayChooser *play_chooser,
                                            const Game *game, int num_threads,
                                            PlayChooserPegBelief *belief) {
  memset(belief, 0, sizeof(*belief));
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  if (strategy->sim_belief == NULL) {
    return;
  }
  belief->tried = true;
  const Move *previous_move = play_chooser->previous_move;
  if (previous_move == NULL) {
    belief->reason = "the opponent's last play is not known";
    return;
  }
  if (move_get_type(previous_move) == GAME_EVENT_PASS) {
    belief->reason = belief_sim_status_get_name(BELIEF_SIM_STATUS_PASS);
    return;
  }
  if (move_get_type(previous_move) == GAME_EVENT_EXCHANGE) {
    belief->reason = "the move is an exchange";
    return;
  }
  // Tiles the opponent is known to hold from a phony: the guess is
  // conditioned on their keeping them, and the bags that would leave the
  // opponent without them weigh nothing.
  const Rack *known_opponent_rack = player_get_known_rack_from_phonies(
      game_get_player(game, 1 - game_get_player_on_turn_index(game)));
  BeliefDist *kept = malloc_or_die(sizeof(BeliefDist));
  if (!belief_sim_infer_kept(strategy->sim_belief, play_chooser->game_history,
                             game, known_opponent_rack, num_threads, kept,
                             &belief->report)) {
    belief->reason = belief_sim_status_get_name(belief->report.status);
  } else if (kept->keep == 0) {
    belief->reason = "the move kept no tiles";
  } else {
    belief->belief_peg = belief_peg_create(kept);
  }
  free(kept);
}

// Debug: the chooser's pre-endgame solve as one JSON line for
// MAGPIE_CHOOSE_LOG, as the sims have theirs: its budget, the belief it
// weighed the bags by, and its result. The inference object is the sims'
// (a solve draws no inference of its own); the belief's is under "peg".
static void play_chooser_write_peg_log(const Game *game, double budget_seconds,
                                       double peg_budget_seconds,
                                       double peg_seconds,
                                       const PlayChooserPegBelief *belief,
                                       const PegResult *peg_result,
                                       const char *kind) {
  if (getenv("MAGPIE_CHOOSE_LOG") == NULL) {
    return;
  }
  StringBuilder *log_sb = string_builder_create();
  string_builder_add_formatted_string(
      log_sb,
      "{\"bag\":%d,\"budget\":%.3f,\"peg_budget\":%.3f,\"inference\":{"
      "\"tried\":false,\"inferred\":false,\"seconds\":0.0000,"
      "\"of\":\"%s\"},\"peg\":{\"seconds\":%.4f",
      peg_compute_bag_size(game), budget_seconds, peg_budget_seconds, kind,
      peg_seconds);
  if (belief->tried) {
    string_builder_add_formatted_string(log_sb, ",\"belief\":{\"used\":%s",
                                        belief->weighted ? "true" : "false");
    play_chooser_write_belief_known(log_sb, game, &belief->report);
    if (!belief->weighted) {
      string_builder_add_formatted_string(log_sb, ",\"reason\":\"%s\"",
                                          belief->reason != NULL
                                              ? belief->reason
                                              : "the solver could not use it");
    }
    string_builder_add_formatted_string(
        log_sb, ",\"seconds\":%.4f,\"network_seconds\":%.4f,\"kept\":%d",
        belief->report.seconds, belief->report.network_seconds,
        belief->report.num_kept);
    if (belief->belief_peg != NULL) {
      string_builder_add_formatted_string(
          log_sb, ",\"weights_seconds\":%.4f,\"racks\":%d,\"kept_sets\":%d",
          belief->belief_peg->seconds, belief->belief_peg->num_racks,
          belief->belief_peg->num_kept_sets);
    }
    string_builder_add_formatted_string(log_sb, "}");
  }
  string_builder_add_formatted_string(
      log_sb, ",\"stage\":%d,\"partial\":%s,\"candidates\":%d",
      peg_result->last_completed_stage,
      peg_result->last_stage_partial ? "true" : "false",
      peg_result->n_top_cands);
  if (peg_result->n_top_cands > 0) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(game), &peg_result->best_move,
                            game_get_ld(game), false);
    string_builder_add_formatted_string(
        log_sb, ",\"best\":\"%s\",\"win\":%.6f,\"spread\":%.3f",
        string_builder_peek(sb), peg_result->best_win, peg_result->best_spread);
    string_builder_destroy(sb);
  }
  string_builder_add_string(log_sb, "}}\n");
  play_chooser_append_choose_log(log_sb);
  string_builder_destroy(log_sb);
}

// A copy of game in which the opponent's rack holds only the tiles returned to
// it after a phony, with the rest of it back in the bag, or NULL if none are
// known. The solver may then be told it knows that rack.
static Game *play_chooser_copy_with_known_rack(const Game *game) {
  const int opponent_index = 1 - game_get_player_on_turn_index(game);
  const Rack *known_rack =
      player_get_known_rack_from_phonies(game_get_player(game, opponent_index));
  if (known_rack == NULL || rack_is_empty(known_rack)) {
    return NULL;
  }
  Game *known_game = game_duplicate(game);
  return_rack_to_bag(known_game, opponent_index);
  if (!draw_rack_from_bag(known_game, opponent_index, known_rack)) {
    game_destroy(known_game);
    return NULL;
  }
  return known_game;
}

// Whether more time could well change the play of a pre-endgame solve that ran
// out of it: the last stage it finished did, or it finished none. A solve cut
// short before it scored any play has nothing to resume, and starts over.
static bool play_chooser_peg_is_hard(const PegResult *peg_result) {
  if (peg_result->last_full_stage < 0) {
    return true;
  }
  return peg_result->can_resume && (peg_result->last_full_stage < 1 ||
                                    peg_result->last_full_stage_changed_best);
}

// Goes on for seconds with the solve that peg_result came from. It repeats the
// preparations but no candidate that was finished, and should even that not
// get it as far, the result stands.
static void play_chooser_resume_peg(PegArgs *peg_args, double seconds,
                                    PegResult *peg_result,
                                    ErrorStack *error_stack) {
  peg_args->resume = true;
  peg_args->time_budget_seconds = seconds;
  PegResult resumed_result = {0};
  peg_solve(peg_args, &resumed_result, error_stack);
  if (error_stack_is_empty(error_stack) &&
      resumed_result.last_completed_stage >= peg_result->last_completed_stage) {
    const PegResult first_result = *peg_result;
    *peg_result = resumed_result;
    resumed_result = first_result;
  }
  peg_result_destroy(&resumed_result);
}

bool play_chooser_nesting_helps(int bag_letters, double thread_seconds) {
  return thread_seconds >= (bag_letters <= PLAY_CHOOSER_NESTING_SMALL_BAG
                                ? PLAY_CHOOSER_NESTING_SECONDS_SMALL_BAG
                                : PLAY_CHOOSER_NESTING_SECONDS_LARGE_BAG);
}

// The thread-seconds a pre-endgame solve of budget_seconds, zero for no limit,
// may take within what is left of the move's movegen budget.
static double
play_chooser_get_peg_thread_seconds(const PlayChooserStrategy *strategy,
                                    double budget_seconds) {
  double thread_seconds = INFINITY;
  if (budget_seconds > 0.0) {
    thread_seconds =
        budget_seconds * (double)play_chooser_get_num_threads(strategy);
  }
  const uint64_t movegens_left =
      movegen_budget_get_left(gen_get_movegen_budget());
  if (movegens_left != UINT64_MAX) {
    thread_seconds =
        fmin(thread_seconds, (double)movegens_left /
                                 PLAY_CHOOSER_PEG_MOVEGENS_PER_THREAD_SECOND);
  }
  return thread_seconds;
}

// Solve the pre-endgame for the player on turn within the time budget,
// reporting their best move and the score+win utility of the resulting
// position. Requires the bag size to be in [PEG_MIN_BAG, PEG_MAX_BAG];
// returns false otherwise, or when the solve produced no usable evaluation
// (no candidate finished within the budget, leaving a negative-win% sentinel),
// so the caller can fall back. A solve that is still hard then runs on for
// overrun_seconds more. With use_belief, the solve weighs the bags by the
// strategy's belief networks where they apply
// (play_chooser_peg_belief_prepare), and their time comes out of its budget.
static bool play_chooser_run_peg(PlayChooser *play_chooser, const Game *game,
                                 double budget_seconds, double overrun_seconds,
                                 int num_threads, bool greedy_only,
                                 bool use_belief, Move *out_move,
                                 double *out_value, ErrorStack *error_stack) {
  if (!play_chooser_bag_suits_peg(game)) {
    return false;
  }
  Timer peg_timer;
  ctimer_start(&peg_timer);
  PlayChooserPegBelief belief;
  memset(&belief, 0, sizeof(belief));
  if (use_belief) {
    play_chooser_peg_belief_prepare(play_chooser, game,
                                    num_threads > 0 ? num_threads : 1, &belief);
  }
  double peg_budget_seconds = budget_seconds;
  if (belief.tried && budget_seconds > 0.0) {
    peg_budget_seconds = fmax(budget_seconds - belief.report.seconds,
                              PLAY_CHOOSER_MIN_SIM_SECONDS_AFTER_INFERENCE);
  }
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  const bool benchmarking = play_chooser_benchmark_is_enabled();
  PlayChooserPegBenchmarkContext benchmark_context = {0};
  if (benchmarking) {
    benchmark_context.call_index = atomic_fetch_add_explicit(
        &play_chooser_benchmark_stats.peg_calls, 1, memory_order_relaxed);
    benchmark_context.start_ns = ctimer_monotonic_ns();
  }
  // A challenge decision's quick valuations go without the known tiles: its
  // two branches would not know the same ones. The belief networks' guess
  // holds them already, and needs the whole rack open.
  Game *known_game = greedy_only || belief.belief_peg != NULL
                         ? NULL
                         : play_chooser_copy_with_known_rack(game);
  ThreadControl *thread_control = play_chooser_search_thread_control(strategy);
  const bool nesting_helps =
      !greedy_only &&
      play_chooser_nesting_helps(
          peg_compute_bag_size(game),
          play_chooser_get_peg_thread_seconds(strategy, peg_budget_seconds));
  const bool nested =
      !greedy_only &&
      (strategy->peg_nested || (strategy->peg_nested_auto && nesting_helps));
  const bool first_win =
      !greedy_only && (strategy->peg_first_win ||
                       (strategy->peg_first_win_auto && nesting_helps));
  const bool pessimistic = !greedy_only && strategy->peg_pessimistic;
  const PegOnCandDone on_cand_done =
      greedy_only ? NULL : strategy->peg_on_cand_done;
  int num_nested_cand_caps = 0;
  const int *nested_cand_caps =
      peg_get_default_nested_cand_caps(&num_nested_cand_caps);
  PegArgs peg_args = {0};
  peg_args_fill(
      known_game != NULL ? known_game : game, thread_control, /*num_threads=*/
      num_threads > 0 ? num_threads : 1,
      /*time_budget_seconds=*/peg_budget_seconds, /*max_stage=*/0, greedy_only,
      /*stage_top_k=*/NULL, /*num_stages=*/0,
      /*inner_top_k=*/0, pessimistic ? PEG_OPP_PESSIMISTIC : PEG_OPP_RATIONAL,
      strategy->peg_scenario_stride, /*nested_enabled=*/nested,
      /*nested_cand_cap=*/0, nested ? nested_cand_caps : NULL,
      nested ? num_nested_cand_caps : 0, /*nested_stride=*/0,
      /*nested_strides_by_bag=*/NULL,
      /*nested_n_strides_by_bag=*/0,
      /*nested_emptier_ply_cap=*/0, nested ? PEG_NESTED_DEFAULT_DEPTH : 0,
      /*nested_score_actual=*/nested,
      /*nested_pessimistic=*/nested && pessimistic,
      /*disable_best_reply_shortcuts=*/false, /*first_win=*/false,
      /*early_cutoff=*/false,
      /*opp_rack_known=*/known_game != NULL,
      /*first_win_intermediate=*/first_win,
      /*skip_noncutting_stages=*/false,
      /*final_stage_cutoff=*/false,
      /*eval_bag_order=*/NULL, /*eval_bag_order_len=*/0,
      /*limit_tiles_left=*/!greedy_only && strategy->peg_limit_tiles_left,
      PLAY_CHOOSER_PEG_MAX_TILES_LEFT,
      /*only_moves=*/NULL, /*n_only_moves=*/0,
      /*protect_moves=*/NULL, /*n_protect_moves=*/0,
      /*include_per_scenario=*/false, /*on_stage_start=*/NULL,
      /*on_cand_done=*/
      benchmarking ? play_chooser_benchmark_peg_candidate_done : on_cand_done,
      /*on_scenario_done=*/NULL,
      /*user_data=*/
      benchmarking ? (void *)&benchmark_context
                   : strategy->peg_on_cand_done_data,
      /*poll=*/NULL, /*shared_endgame_tt=*/NULL,
      /*checkpoint=*/overrun_seconds > 0.0 ? peg_checkpoint_create() : NULL,
      /*resume=*/false, &peg_args);
  peg_args.tt_fraction_of_mem = strategy->peg_tt_fraction;
  if (belief.belief_peg != NULL) {
    peg_args.opp_rack_chance = belief_peg_opp_rack_chance;
    peg_args.opp_rack_chance_data = belief.belief_peg;
  }
  PegResult peg_result = {0};
  peg_solve(&peg_args, &peg_result, error_stack);
  if (peg_args.limit_tiles_left &&
      error_stack_top(error_stack) == ERROR_STATUS_PEG_EMPTY_NO_MOVES) {
    // No play leaves that few tiles, which the solver finds out at once.
    error_stack_reset(error_stack);
    peg_result_destroy(&peg_result);
    peg_result = (PegResult){0};
    peg_args.limit_tiles_left = false;
    peg_solve(&peg_args, &peg_result, error_stack);
  }
  if (peg_args.checkpoint != NULL && error_stack_is_empty(error_stack) &&
      play_chooser_peg_is_hard(&peg_result) &&
      thread_control_get_status(thread_control) !=
          THREAD_CONTROL_STATUS_USER_INTERRUPT) {
    play_chooser->report.ran_on = true;
    play_chooser_resume_peg(&peg_args, overrun_seconds, &peg_result,
                            error_stack);
  }
  peg_checkpoint_destroy(peg_args.checkpoint);
  if (use_belief) {
    belief.weighted = peg_result.opp_rack_weighted;
    if (belief.belief_peg != NULL && !belief.weighted) {
      belief.reason = belief.belief_peg->mismatch
                          ? "the solver's unseen tiles are not the guess's"
                          : "the solver could not weigh the bags";
    }
    play_chooser_write_peg_log(game, budget_seconds, peg_budget_seconds,
                               ctimer_elapsed_seconds(&peg_timer), &belief,
                               &peg_result,
                               play_chooser_previous_move_kind(play_chooser));
    belief_peg_destroy(belief.belief_peg);
  }
  if (benchmarking) {
    uint64_t final_scenarios = 0;
    for (int cand_idx = 0; cand_idx < peg_result.n_top_cands; cand_idx++) {
      const int n_scenarios = peg_result.top_cands[cand_idx].n_scenarios;
      if (n_scenarios > 0) {
        final_scenarios += (uint64_t)n_scenarios;
      }
    }
    if (peg_result.last_completed_stage >= 0) {
      play_chooser_benchmark_add(
          &play_chooser_benchmark_stats.peg_completed_stages,
          (uint64_t)peg_result.last_completed_stage + 1);
    }
    if (peg_result.n_top_cands > 0) {
      play_chooser_benchmark_add(
          &play_chooser_benchmark_stats.peg_final_candidates,
          (uint64_t)peg_result.n_top_cands);
    }
    play_chooser_benchmark_add(
        &play_chooser_benchmark_stats.peg_final_scenarios, final_scenarios);
    if (peg_result.last_stage_partial) {
      play_chooser_benchmark_add(
          &play_chooser_benchmark_stats.peg_partial_calls, 1);
    }
  }
  play_chooser_release_thread_control(strategy, thread_control);
  if (!greedy_only) {
    PlayChooserReport *report = &play_chooser->report;
    report->peg_stages = peg_result.last_completed_stage;
    report->peg_partial =
        peg_result.last_full_stage < peg_result.last_completed_stage;
    report->peg_candidates = peg_result.n_top_cands;
    report->peg_win_pct = peg_result.best_win;
    report->peg_nested = nested;
    report->peg_first_win = first_win;
    report->peg_used_belief = belief.weighted;
  }
  bool chose = false;
  if (error_stack_is_empty(error_stack) && peg_result.n_top_cands > 0 &&
      peg_result.best_win >= 0.0) {
    if (out_move != NULL) {
      move_copy(out_move, &peg_result.best_move);
    }
    if (out_value != NULL) {
      *out_value = play_chooser_peg_utility(strategy, peg_result.best_win,
                                            peg_result.best_spread);
    }
    chose = true;
  }
  if (chose && !greedy_only && strategy->keep_analysis) {
    play_chooser->peg_result = peg_result;
    peg_result = (PegResult){0};
  }
  peg_result_destroy(&peg_result);
  game_destroy(known_game);
  return chose;
}

// Chooses the move, setting inferred to whether the opponent's play was
// inferred from on the way.
static void play_chooser_choose_move_for_game(PlayChooser *play_chooser,
                                              Game *game, Move *out_move,
                                              bool *out_inferred,
                                              ErrorStack *error_stack) {
  bool inferred = false;
  *out_inferred = false;
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  PlayChooserReport *report = &play_chooser->report;
  if (strategy->use_book && strategy->opening_book != NULL &&
      book_play_is_first_turn(game) &&
      book_play_get_best(strategy->opening_book, game, out_move)) {
    report->used_book = true;
    return;
  }
  if (play_chooser_run_was_stopped(strategy)) {
    // The run is being abandoned, so its games end on static plays, as an
    // ordinary simulating player's do.
    report->eval = PLAY_CHOOSER_EVAL_STATIC;
    report->fell_back = true;
    play_chooser_benchmark_record_static(/*fallback=*/true);
    play_chooser_choose_static_move(play_chooser, game, out_move);
    return;
  }
  const play_chooser_eval_t eval =
      play_chooser_get_eval_for_phase(strategy, game);
  PlayChooserMoveTime move_time = play_chooser_get_move_time(strategy, game);
  const double planned_seconds = move_time.seconds;
  report->eval = eval;
  report->planned_seconds = planned_seconds;
  report->overrun_seconds = move_time.overrun_seconds;
  // To the searches, zero seconds are no limit.
  const double budget_seconds = isinf(planned_seconds) ? 0.0 : planned_seconds;
  move_time.seconds = budget_seconds;
  // Clock-derived budgets reserve enough time for a static fallback. An
  // explicit fixed budget must still reach the requested evaluator.
  if (strategy->fixed_seconds_per_move <= 0.0 &&
      eval != PLAY_CHOOSER_EVAL_STATIC &&
      planned_seconds < play_chooser_get_min_budget_for_eval(eval)) {
    report->eval = PLAY_CHOOSER_EVAL_STATIC;
    report->fell_back = true;
    play_chooser_benchmark_record_static(/*fallback=*/true);
    play_chooser_choose_static_move(play_chooser, game, out_move);
    return;
  }
  bool chose_move = false;
  switch (eval) {
  case PLAY_CHOOSER_EVAL_STATIC:
    play_chooser_benchmark_record_static(/*fallback=*/false);
    break;
  case PLAY_CHOOSER_EVAL_SIM:
    chose_move = play_chooser_run_sim(
        play_chooser, game, move_time, /*choosing_play=*/true, out_move,
        /*out_simulated=*/NULL, &inferred, error_stack);
    break;
  case PLAY_CHOOSER_EVAL_ENDGAME:
    chose_move = play_chooser_choose_endgame_move(
        play_chooser, game, budget_seconds, move_time.overrun_seconds, out_move,
        error_stack);
    report->endgame_depth = endgame_results_get_depth(
        play_chooser->endgame_results, ENDGAME_RESULT_BEST);
    report->endgame_solved = play_chooser_endgame_is_solved(play_chooser);
    break;
  case PLAY_CHOOSER_EVAL_PEG:
    // Selecting the actual play: run the full cascade so the halving stages'
    // exact endgame refinement picks between the top candidates.
    chose_move = play_chooser_run_peg(
        play_chooser, game, budget_seconds, move_time.overrun_seconds,
        play_chooser_get_num_threads(strategy), /*greedy_only=*/false,
        /*use_belief=*/true, out_move, /*out_value=*/NULL, error_stack);
    break;
  }
  *out_inferred = inferred;
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (!chose_move || play_chooser_run_was_stopped(strategy)) {
    if (eval != PLAY_CHOOSER_EVAL_STATIC) {
      play_chooser_benchmark_record_static(/*fallback=*/true);
      report->fell_back = true;
    }
    report->eval = PLAY_CHOOSER_EVAL_STATIC;
    play_chooser_choose_static_move(play_chooser, game, out_move);
  }
}

// Forgets the opponent's play once its turn is dealt with.
static void play_chooser_finish_turn(PlayChooser *play_chooser,
                                     const Game *game, bool inferred) {
  // A play of the opponent's that went by without an inference leaves their
  // carried-over table a play behind, and so does one the chooser was not
  // told of, which might be any play. A pass leaves the table as it is.
  const Move *previous_move = play_chooser->previous_move;
  if (play_chooser->inference_carry != NULL && !inferred &&
      (previous_move == NULL ||
       move_get_type(previous_move) != GAME_EVENT_PASS)) {
    inference_carry_break(play_chooser->inference_carry,
                          1 - game_get_player_on_turn_index(game));
  }
  play_chooser->game_before_previous_move = NULL;
  play_chooser->previous_move = NULL;
  play_chooser->previous_cube_action = (InferenceCubeAction){0};
  play_chooser->game_history = NULL;
  play_chooser->game_inference_carry = NULL;
}

void play_chooser_choose_move(PlayChooser *play_chooser, Game *game,
                              Move *out_move, ErrorStack *error_stack) {
  bool inferred = false;
  Timer timer;
  ctimer_start(&timer);
  play_chooser->report = (PlayChooserReport){0};
  play_chooser->sim_chose_play = false;
  peg_result_destroy(&play_chooser->peg_result);
  play_chooser->peg_result = (PegResult){0};
  play_chooser_choose_move_for_game(play_chooser, game, out_move, &inferred,
                                    error_stack);
  play_chooser->report.used_seconds = ctimer_elapsed_seconds(&timer);
  play_chooser_finish_turn(play_chooser, game, inferred);
}

void play_chooser_infer_without_choosing(PlayChooser *play_chooser,
                                         const Game *game,
                                         ErrorStack *error_stack) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  play_chooser->report = (PlayChooserReport){0};
  bool inferred = false;
  if (play_chooser_get_eval_for_phase(strategy, game) ==
      PLAY_CHOOSER_EVAL_SIM) {
    const double planned_seconds =
        play_chooser_get_seconds_for_move(strategy, game);
    const double budget_seconds =
        isinf(planned_seconds) ? 0.0 : planned_seconds;
    ThreadControl *thread_control =
        play_chooser_search_thread_control(strategy);
    inferred = play_chooser_infer_for_sim(
        play_chooser, game, budget_seconds,
        play_chooser_get_sim_thread_seconds(
            strategy, game_get_real_bag_size(game), budget_seconds,
            gen_get_movegen_budget()),
        thread_control, error_stack);
    play_chooser_release_thread_control(strategy, thread_control);
  }
  play_chooser_finish_turn(play_chooser, game, inferred);
}

// Spread for the player on turn, in points.
static double play_chooser_get_spread(const Game *game) {
  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const Equity player_score =
      player_get_score(game_get_player(game, player_on_turn_index));
  const Equity opponent_score =
      player_get_score(game_get_player(game, 1 - player_on_turn_index));
  return equity_to_double(player_score) - equity_to_double(opponent_score);
}

// Final spread for the player on turn of a game that has already ended,
// applying the standard end-rack adjustments to whichever side still
// holds tiles.
static double play_chooser_get_final_spread(const Game *game) {
  const LetterDistribution *ld = game_get_ld(game);
  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const Rack *player_rack =
      player_get_rack(game_get_player(game, player_on_turn_index));
  const Rack *opponent_rack =
      player_get_rack(game_get_player(game, 1 - player_on_turn_index));
  double spread = play_chooser_get_spread(game);
  if (rack_is_empty(player_rack)) {
    spread += equity_to_double(calculate_end_rack_points(opponent_rack, ld));
  } else if (rack_is_empty(opponent_rack)) {
    spread -= equity_to_double(calculate_end_rack_points(player_rack, ld));
  } else {
    spread += equity_to_double(calculate_end_rack_penalty(player_rack, ld)) -
              equity_to_double(calculate_end_rack_penalty(opponent_rack, ld));
  }
  return spread;
}

// What a game that ended on scoreless turns is worth to the player on turn, who
// doesn't know all the opponent's tiles: the mean over every rack that the
// opponent can have, by its chance, of the utility of the final spread, or of
// the spread itself. The spread depends only on the rack's score, so the ways
// to draw the hidden tiles from the unseen ones are counted by score.
static double
play_chooser_get_scoreless_end_value(const PlayChooserStrategy *strategy,
                                     const Game *game, bool use_utility) {
  const LetterDistribution *ld = game_get_ld(game);
  const int ld_size = ld_get_size(ld);
  const int player_index = game_get_player_on_turn_index(game);
  const Player *opponent = game_get_player(game, 1 - player_index);
  const Rack *opponent_rack = player_get_rack(opponent);
  const Rack *shown_rack = player_get_known_rack_from_phonies(opponent);
  int num_hidden_tiles = rack_get_total_letters(opponent_rack) -
                         rack_get_total_letters(shown_rack);
  if (num_hidden_tiles < 0) {
    num_hidden_tiles = 0;
  }
  int max_tile_score = 0;
  for (int ml = 0; ml < ld_size; ml++) {
    const int tile_score = equity_to_int(ld_get_score(ld, ml));
    if (tile_score > max_tile_score) {
      max_tile_score = tile_score;
    }
  }
  // ways[num_drawn * num_scores + score]: how many draws of num_drawn of the
  // unseen tiles looked at so far have that score.
  const int num_scores = num_hidden_tiles * max_tile_score + 1;
  double *ways =
      calloc_or_die((size_t)(num_hidden_tiles + 1) * num_scores, sizeof(*ways));
  ways[0] = 1.0;
  for (int ml = 0; ml < ld_size; ml++) {
    const int num_unseen = bag_get_letter(game_get_bag(game), ml) +
                           rack_get_letter(opponent_rack, ml) -
                           rack_get_letter(shown_rack, ml);
    const int tile_score = equity_to_int(ld_get_score(ld, ml));
    for (int tile_idx = 0; tile_idx < num_unseen; tile_idx++) {
      for (int num_drawn = num_hidden_tiles; num_drawn > 0; num_drawn--) {
        for (int score = tile_score; score < num_scores; score++) {
          ways[num_drawn * num_scores + score] +=
              ways[(num_drawn - 1) * num_scores + score - tile_score];
        }
      }
    }
  }
  const double base_spread =
      play_chooser_get_spread(game) +
      equity_to_double(calculate_end_rack_penalty(
          player_get_rack(game_get_player(game, player_index)), ld)) -
      equity_to_double(calculate_end_rack_penalty(shown_rack, ld));
  double total_ways = 0.0;
  double total_value = 0.0;
  for (int score = 0; score < num_scores; score++) {
    const double num_ways = ways[num_hidden_tiles * num_scores + score];
    const double spread = base_spread + (double)score;
    total_ways += num_ways;
    total_value +=
        num_ways * (use_utility
                        ? play_chooser_peg_decided_utility(strategy, spread)
                        : spread);
  }
  free(ways);
  return total_value / total_ways;
}

// Value one branch of a challenge decision, evaluated with the method for THIS
// branch's game stage: an exact endgame for an empty bag, PEG for a low bag, or
// a sim for a full bag -- each projected onto the shared score+win utility in
// [0, 1] so keep and challenge stay comparable even in different stages.
// STATIC (the fallback when no win model is available) instead returns an
// estimated final spread in points: with no win% it cannot join the utility
// scale, but a STATIC decision uses it for both branches, so they stay
// comparable. The result is invalid when the branch could not be evaluated
// (e.g. a sim/PEG/endgame solve that produced nothing within the budget).
static PlayChooserBranchValue
play_chooser_evaluate_position(PlayChooser *play_chooser, Game *game,
                               play_chooser_eval_t eval, double budget_seconds,
                               ErrorStack *error_stack) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  if (game_over(game)) {
    // Match the sibling's currency: a STATIC decision compares raw spreads.
    if (game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS) {
      return play_chooser_branch_value(play_chooser_get_scoreless_end_value(
          strategy, game, eval != PLAY_CHOOSER_EVAL_STATIC));
    }
    const double final_spread = play_chooser_get_final_spread(game);
    if (eval == PLAY_CHOOSER_EVAL_STATIC) {
      return play_chooser_branch_value(final_spread);
    }
    return play_chooser_branch_value(
        play_chooser_peg_decided_utility(strategy, final_spread));
  }
  switch (eval) {
  case PLAY_CHOOSER_EVAL_STATIC: {
    const Move *best_move = get_top_equity_move(game, play_chooser->move_list);
    return play_chooser_branch_value(
        play_chooser_get_spread(game) +
        equity_to_double(move_get_equity(best_move)));
  }
  case PLAY_CHOOSER_EVAL_SIM: {
    Move best_move;
    bool simulated = false;
    if (!play_chooser_run_sim(play_chooser, game,
                              (PlayChooserMoveTime){.seconds = budget_seconds},
                              /*choosing_play=*/false, &best_move, &simulated,
                              /*out_inferred=*/NULL, error_stack)) {
      return PLAY_CHOOSER_BRANCH_INVALID;
    }
    if (!simulated) {
      // A single forced move was returned without a sim (sim_results is stale),
      // so this branch has no comparable win-utility: a static spread would be
      // on a different scale than a sibling's soft sim/PEG utility and could
      // flip the decision. Report it unevaluated; should_challenge then
      // conservatively defaults to challenging.
      return PLAY_CHOOSER_BRANCH_INVALID;
    }
    if (bai_result_get_num_samples(
            sim_results_get_bai_result(play_chooser->sim_results)) == 0) {
      // The budget ran out before any rollout finished. The best play's mean
      // utility would read 0, a certain loss, and rank this branch below
      // every evaluated sibling; report it unevaluated instead.
      return PLAY_CHOOSER_BRANCH_INVALID;
    }
    // The sim ranked by (and recorded per rollout) the win%+spread blend; read
    // the best play's mean utility back directly.
    return play_chooser_branch_value(
        sim_results_get_best_move_utility(play_chooser->sim_results));
  }
  case PLAY_CHOOSER_EVAL_ENDGAME: {
    int32_t endgame_value = 0;
    if (!play_chooser_run_endgame(
            strategy, &play_chooser->endgame_ctx, play_chooser->endgame_results,
            play_chooser_get_endgame_tt(play_chooser), game,
            play_chooser_get_num_threads(strategy), budget_seconds,
            /*external_thread_control=*/NULL, /*use_window=*/false, 0, 0,
            /*out_move=*/NULL, &endgame_value, error_stack)) {
      return PLAY_CHOOSER_BRANCH_INVALID;
    }
    return play_chooser_branch_value(play_chooser_peg_decided_utility(
        strategy, play_chooser_get_spread(game) + (double)endgame_value));
  }
  case PLAY_CHOOSER_EVAL_PEG: {
    // Greedy pre-endgame seed: a bounded, deterministic score+win utility over
    // the full scenario field.
    double branch_utility = 0.0;
    if (!play_chooser_run_peg(
            play_chooser, game, budget_seconds,
            /*overrun_seconds=*/0.0, play_chooser_get_num_threads(strategy),
            /*greedy_only=*/true, /*use_belief=*/false,
            /*out_move=*/NULL, &branch_utility, error_stack)) {
      return PLAY_CHOOSER_BRANCH_INVALID;
    }
    return play_chooser_branch_value(branch_utility);
  }
  }
  return PLAY_CHOOSER_BRANCH_INVALID;
}

// One side of an endgame challenge decision, solved on its own thread.
typedef struct PlayChooserEndgameBranch {
  PlayChooser *play_chooser;
  Game *game;
  double budget_seconds;
  EndgameCtx **endgame_ctx;
  EndgameResults *endgame_results;
  TranspositionTable *endgame_tt;
  int num_threads;
  ThreadControl *thread_control;
  // Interrupted when this branch solves exactly, so the decision can
  // switch the sibling to a cheaper does-it-beat-this search.
  ThreadControl *sibling_thread_control;
  ErrorStack *error_stack;
  double value;
  bool exact;
  // False when the solve produced no value at all (never completed even one
  // ply within the budget), so the decision can fall back to challenging.
  bool valid;
  // The move's budget, from the thread that started the branch.
  MovegenBudget *movegen_budget;
} PlayChooserEndgameBranch;

static void
play_chooser_solve_endgame_branch(PlayChooserEndgameBranch *branch) {
  branch->exact = false;
  int32_t endgame_value = 0;
  if (play_chooser_run_endgame(
          &branch->play_chooser->strategy, branch->endgame_ctx,
          branch->endgame_results, branch->endgame_tt, branch->game,
          branch->num_threads, branch->budget_seconds, branch->thread_control,
          /*use_window=*/false, 0, 0, NULL, &endgame_value,
          branch->error_stack)) {
    branch->value =
        play_chooser_get_spread(branch->game) + (double)endgame_value;
    branch->valid = true;
    // The value is exact once the solve has completed every requested
    // ply; a solve stopped by its time limit or an interrupt reports a
    // shallower completed depth.
    branch->exact =
        endgame_results_get_depth(branch->endgame_results,
                                  ENDGAME_RESULT_BEST) >=
        play_chooser_get_endgame_plies(&branch->play_chooser->strategy);
  }
  if (branch->exact) {
    thread_control_set_status(branch->sibling_thread_control,
                              THREAD_CONTROL_STATUS_USER_INTERRUPT);
  }
}

static void *play_chooser_endgame_branch_thread(void *arg) {
  PlayChooserEndgameBranch *branch = (PlayChooserEndgameBranch *)arg;
  (void)gen_set_movegen_budget(branch->movegen_budget);
  play_chooser_solve_endgame_branch(branch);
  (void)gen_set_movegen_budget(NULL);
  return NULL;
}

// Decide an endgame challenge by solving the keep and challenge branches
// concurrently against the shared transposition table. A branch whose
// game is already over (for example a kept phony that goes out) has an
// exact value immediately. When one branch reaches an exact value while
// the other is unresolved, the unresolved branch is interrupted and
// re-solved with a null window around the exact value: alpha-beta then
// only proves which side of the verdict the branch falls on, which is
// much cheaper than computing its exact value — and the re-solve starts
// from the transposition table the interrupted search already filled.
static void play_chooser_decide_challenge_endgame(PlayChooser *play_chooser,
                                                  Game *keep_game,
                                                  Game *challenge_game,
                                                  double decision_seconds,
                                                  ChallengeDecision *decision,
                                                  ErrorStack *error_stack) {
  Timer decision_timer;
  ctimer_start(&decision_timer);
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  const int total_threads = play_chooser_get_num_threads(strategy);
  TranspositionTable *endgame_tt = play_chooser_get_endgame_tt(play_chooser);

  bool keep_exact = game_over(keep_game);
  bool challenge_exact = game_over(challenge_game);
  // A game-over branch has an exact value immediately, hence is valid.
  bool keep_valid = keep_exact;
  bool challenge_valid = challenge_exact;
  double keep_value =
      keep_exact ? play_chooser_get_final_spread(keep_game) : 0.0;
  double challenge_value =
      challenge_exact ? play_chooser_get_final_spread(challenge_game) : 0.0;

  if (!keep_exact && !challenge_exact) {
    // With >1 thread, solve both branches concurrently: each gets the whole
    // decision window, neither benefits from going first or second, and the
    // first to finish exactly interrupts the other (its sibling control) so the
    // null-window resolve below can take over cheaply. With a single thread,
    // honor the budget rather than spawning a second solver thread: solve
    // sequentially, splitting the window in half, with no cross-branch
    // interrupt (each branch's sibling control points at itself). A set
    // order (for tests) also solves sequentially, with every thread.
    const play_chooser_challenge_order_t order = strategy->challenge_order;
    const bool run_concurrent =
        total_threads > 1 && order == PLAY_CHOOSER_CHALLENGE_ORDER_CONCURRENT;
    const int keep_threads =
        run_concurrent ? (total_threads + 1) / 2 : total_threads;
    int challenge_threads =
        run_concurrent ? total_threads - keep_threads : total_threads;
    if (challenge_threads < 1) {
      challenge_threads = 1;
    }
    const double branch_seconds =
        run_concurrent ? decision_seconds : decision_seconds / 2.0;
    ThreadControl *keep_thread_control =
        play_chooser_thread_control_create(strategy);
    ThreadControl *challenge_thread_control =
        play_chooser_thread_control_create(strategy);
    ErrorStack *keep_error_stack = error_stack_create();
    PlayChooserEndgameBranch keep_branch = {
        .play_chooser = play_chooser,
        .game = keep_game,
        .budget_seconds = branch_seconds,
        .endgame_ctx = &play_chooser->keep_endgame_ctx,
        .endgame_results = play_chooser->keep_endgame_results,
        .endgame_tt = endgame_tt,
        .num_threads = keep_threads,
        .thread_control = keep_thread_control,
        .sibling_thread_control =
            run_concurrent ? challenge_thread_control : keep_thread_control,
        .error_stack = keep_error_stack,
        .value = 0.0,
        .exact = false,
        .valid = false,
    };
    PlayChooserEndgameBranch challenge_branch = {
        .play_chooser = play_chooser,
        .game = challenge_game,
        .budget_seconds = branch_seconds,
        .endgame_ctx = &play_chooser->challenge_endgame_ctx,
        .endgame_results = play_chooser->challenge_endgame_results,
        .endgame_tt = endgame_tt,
        .num_threads = challenge_threads,
        .thread_control = challenge_thread_control,
        .sibling_thread_control =
            run_concurrent ? keep_thread_control : challenge_thread_control,
        .error_stack = error_stack,
        .value = 0.0,
        .exact = false,
        .valid = false,
    };
    if (run_concurrent) {
      cpthread_t keep_thread;
      keep_branch.movegen_budget = gen_get_movegen_budget();
      cpthread_create(&keep_thread, play_chooser_endgame_branch_thread,
                      &keep_branch);
      play_chooser_solve_endgame_branch(&challenge_branch);
      cpthread_join(keep_thread);
    } else if (order == PLAY_CHOOSER_CHALLENGE_ORDER_CONCURRENT) {
      play_chooser_solve_endgame_branch(&keep_branch);
      play_chooser_solve_endgame_branch(&challenge_branch);
    } else {
      PlayChooserEndgameBranch *first_branch =
          order == PLAY_CHOOSER_CHALLENGE_ORDER_KEEP_FIRST ? &keep_branch
                                                           : &challenge_branch;
      PlayChooserEndgameBranch *second_branch =
          first_branch == &keep_branch ? &challenge_branch : &keep_branch;
      play_chooser_solve_endgame_branch(first_branch);
      // As though the first branch finished first: an exact value would
      // interrupt the second before it began, leaving it to the null-window
      // resolve below.
      if (!first_branch->exact) {
        play_chooser_solve_endgame_branch(second_branch);
      }
    }
    thread_control_destroy(keep_thread_control);
    thread_control_destroy(challenge_thread_control);
    if (!error_stack_is_empty(keep_error_stack)) {
      // Preserve the keep branch's detailed message(s) rather than dropping
      // them for a generic string.
      const error_code_t keep_error_code = error_stack_top(keep_error_stack);
      char *keep_error_message =
          error_stack_get_string_and_reset(keep_error_stack);
      error_stack_push(
          error_stack, keep_error_code,
          get_formatted_string("keep branch challenge evaluation failed: %s",
                               keep_error_message));
      free(keep_error_message);
    }
    error_stack_destroy(keep_error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    keep_exact = keep_branch.exact;
    keep_value = keep_branch.value;
    keep_valid = keep_branch.valid;
    challenge_exact = challenge_branch.exact;
    challenge_value = challenge_branch.value;
    challenge_valid = challenge_branch.valid;
  }

  decision->keep_exact = keep_exact;
  decision->keep_valid = keep_valid;
  decision->challenge_exact = challenge_exact;
  decision->challenge_valid = challenge_valid;
  if (keep_exact == challenge_exact) {
    // Either both values are exact (the verdict is exact) or both solves
    // ran out of time (compare the best estimates). A branch that produced no
    // value at all is invalid, so the phony is challenged by default; two
    // valid values challenge on a tie.
    decision->keep_value = keep_value;
    decision->challenge_value = challenge_value;
    decision->should_challenge = play_chooser_should_challenge(
        keep_valid ? play_chooser_branch_value(keep_value)
                   : PLAY_CHOOSER_BRANCH_INVALID,
        challenge_valid ? play_chooser_branch_value(challenge_value)
                        : PLAY_CHOOSER_BRANCH_INVALID);
    return;
  }

  // Exactly one branch is exact. The other only has to prove which side
  // of the verdict it falls on: a null-window solve around the exact
  // value, on the already-warm shared transposition table. The chooser
  // keeps the phony only when the keep branch is strictly better, so a tie
  // challenges: when resolving the challenge branch the window sits just
  // below the exact keep value (challenge wins if it merely matches it),
  // and when resolving the keep branch it sits just above the exact
  // challenge value (keep must strictly exceed it to avoid the challenge).
  double remaining_seconds =
      decision_seconds - ctimer_elapsed_seconds(&decision_timer);
  if (remaining_seconds <= 0.0) {
    // The decision budget is already spent; skip the resolve rather than run a
    // minimum window past it. Without a completed proof, challenge by default.
    decision->should_challenge = true;
    decision->keep_value = keep_value;
    decision->challenge_value = challenge_value;
    return;
  }
  if (remaining_seconds < PLAY_CHOOSER_MIN_RESOLVE_SECONDS) {
    remaining_seconds = PLAY_CHOOSER_MIN_RESOLVE_SECONDS;
  }
  const bool resolving_challenge_branch = !challenge_exact;
  const Game *resolve_game =
      resolving_challenge_branch ? challenge_game : keep_game;
  EndgameCtx **resolve_ctx = resolving_challenge_branch
                                 ? &play_chooser->challenge_endgame_ctx
                                 : &play_chooser->keep_endgame_ctx;
  EndgameResults *resolve_results =
      resolving_challenge_branch ? play_chooser->challenge_endgame_results
                                 : play_chooser->keep_endgame_results;
  const int32_t exact_value = (int32_t)llround(
      resolving_challenge_branch ? keep_value : challenge_value);
  const int32_t window_alpha =
      resolving_challenge_branch ? exact_value - 1 : exact_value;
  const int32_t window_beta = window_alpha + 1;
  int32_t resolve_endgame_value = 0;
  const bool resolved = play_chooser_run_endgame(
      strategy, resolve_ctx, resolve_results, endgame_tt, resolve_game,
      total_threads, remaining_seconds, /*external_thread_control=*/NULL,
      /*use_window=*/true, window_alpha, window_beta, NULL,
      &resolve_endgame_value, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const double resolve_value = resolved
                                   ? play_chooser_get_spread(resolve_game) +
                                         (double)resolve_endgame_value
                                   : (double)window_alpha;
  if (resolving_challenge_branch) {
    challenge_value = resolve_value;
  } else {
    keep_value = resolve_value;
  }
  decision->resolve_completed = resolved;
  if (!resolved) {
    // The null-window proof did not complete, so there is no valid comparison
    // between the two branches: challenge the phony by default.
    decision->should_challenge = true;
  } else {
    const bool resolve_branch_beats_window =
        (int32_t)llround(resolve_value) >= window_beta;
    decision->should_challenge = resolving_challenge_branch
                                     ? resolve_branch_beats_window
                                     : !resolve_branch_beats_window;
  }
  decision->keep_value = keep_value;
  decision->challenge_value = challenge_value;
}

// The seconds the whole decision may take, with the chooser on turn in
// keep_game: those the strategy gives, or on a clock a share of their next
// play's slice, zero when that has no time to search or they are in overtime.
// Without either, the default.
static double
play_chooser_get_challenge_seconds(const PlayChooserStrategy *strategy,
                                   const Game *keep_game) {
  if (strategy->challenge_decision_seconds > 0.0) {
    return strategy->challenge_decision_seconds;
  }
  const GameTimer *game_timer = strategy->game_timer;
  const int chooser_index = game_get_player_on_turn_index(keep_game);
  if (game_timer == NULL ||
      game_timer_player_is_untimed(game_timer, chooser_index)) {
    return PLAY_CHOOSER_DEFAULT_CHALLENGE_SECONDS;
  }
  if (game_timer_get_seconds_remaining(game_timer, chooser_index) <= 0.0) {
    return 0.0;
  }
  const double share_seconds =
      PLAY_CHOOSER_CHALLENGE_SLICE_SHARE *
      play_chooser_get_seconds_for_move(strategy, keep_game);
  if (share_seconds < PLAY_CHOOSER_MIN_CLOCK_CHALLENGE_SECONDS) {
    return 0.0;
  }
  return fmin(share_seconds, PLAY_CHOOSER_MAX_CLOCK_CHALLENGE_SECONDS);
}

// Values the two branches one after the other, in half the seconds each, and
// gives the verdict. Returns whether both have a value.
static bool play_chooser_compare_challenge_branches(
    PlayChooser *play_chooser, Game *keep_game, play_chooser_eval_t keep_eval,
    Game *challenge_game, play_chooser_eval_t challenge_eval, double seconds,
    ChallengeDecision *decision, ErrorStack *error_stack) {
  const PlayChooserBranchValue keep_bv = play_chooser_evaluate_position(
      play_chooser, keep_game, keep_eval, seconds / 2.0, error_stack);
  decision->keep_value = keep_bv.value;
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  const PlayChooserBranchValue challenge_bv = play_chooser_evaluate_position(
      play_chooser, challenge_game, challenge_eval, seconds / 2.0, error_stack);
  decision->challenge_value = challenge_bv.value;
  decision->should_challenge =
      play_chooser_should_challenge(keep_bv, challenge_bv);
  return keep_bv.valid && challenge_bv.valid;
}

void play_chooser_decide_challenge(PlayChooser *play_chooser,
                                   const Game *game_before_move,
                                   const Move *opp_move,
                                   ChallengeDecision *decision,
                                   ErrorStack *error_stack) {
  decision->move_is_phony = false;
  decision->should_challenge = false;
  decision->keep_value = 0.0;
  decision->challenge_value = 0.0;
  decision->keep_exact = false;
  decision->keep_valid = false;
  decision->challenge_exact = false;
  decision->challenge_valid = false;
  decision->resolve_completed = false;
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  if (!strategy->enable_challenges ||
      move_get_type(opp_move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return;
  }
  const int opponent_index = game_get_player_on_turn_index(game_before_move);
  const int chooser_index = 1 - opponent_index;

  // Word validity is judged against the chooser's own lexicon; the
  // chooser never challenges a play it believes is valid.
  Game *keep_game = game_duplicate(game_before_move);
  FormedWords *formed_words =
      formed_words_create(game_get_board(keep_game), opp_move);
  formed_words_populate_validities(
      player_get_kwg(game_get_player(keep_game, chooser_index)), formed_words,
      game_get_variant(keep_game));
  const int num_words = formed_words_get_num_words(formed_words);
  bool any_word_invalid = false;
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    if (!formed_words_get_word_valid(formed_words, word_idx)) {
      any_word_invalid = true;
      break;
    }
  }
  formed_words_destroy(formed_words);
  if (!any_word_invalid) {
    game_destroy(keep_game);
    return;
  }
  decision->move_is_phony = true;

  Rack played_letters;
  rack_set_dist_size_and_reset(&played_letters,
                               ld_get_size(game_get_ld(game_before_move)));
  play_chooser_add_played_letters_to_rack(opp_move, &played_letters);

  // Keep branch: the phony stands. The opponent's played letters are no
  // longer on their rack, and they replenish from the bag.
  play_move_without_drawing_tiles(opp_move, keep_game);
  Rack *keep_known_rack = player_get_known_rack_from_phonies(
      game_get_player(keep_game, opponent_index));
  rack_subtract_using_floor_zero(keep_known_rack, &played_letters);
  if (!game_over(keep_game) && bag_get_letters(game_get_bag(keep_game)) > 0) {
    draw_to_full_rack(keep_game, opponent_index);
  }

  // Challenge branch: the phony comes off, the opponent loses the turn,
  // and the returned letters become known to the chooser (the full rack
  // becomes known when the bag is empty).
  Game *challenge_game = game_duplicate(game_before_move);
  game_set_player_on_turn_index(challenge_game, chooser_index);
  game_increment_consecutive_scoreless_turns(challenge_game);
  if (game_reached_max_scoreless_turns(challenge_game)) {
    game_set_game_end_reason(challenge_game, GAME_END_REASON_CONSECUTIVE_ZEROS);
  }
  Rack *challenge_known_rack = player_get_known_rack_from_phonies(
      game_get_player(challenge_game, opponent_index));
  if (bag_get_letters(game_get_bag(challenge_game)) == 0) {
    rack_copy(challenge_known_rack,
              player_get_rack(game_get_player(challenge_game, opponent_index)));
  } else {
    rack_union(challenge_known_rack, &played_letters);
  }

  const double decision_seconds =
      play_chooser_get_challenge_seconds(strategy, keep_game);
  if (decision_seconds <= 0.0) {
    // No time to weigh the phony, so it is challenged, as by default.
    decision->should_challenge = true;
    game_destroy(keep_game);
    game_destroy(challenge_game);
    return;
  }

  // Each branch is evaluated with the method for ITS OWN stage: the keep branch
  // draws to full and can fall to an endgame (or low-bag pre-endgame) while the
  // challenge branch (a lost turn, no draw) keeps its bag, so the two can be in
  // different stages. SIM/PEG/ENDGAME all project onto the same [0, 1] utility,
  // so branches in those stages stay comparable.
  play_chooser_eval_t keep_eval =
      play_chooser_get_eval_for_phase(strategy, keep_game);
  play_chooser_eval_t challenge_eval =
      play_chooser_get_eval_for_phase(strategy, challenge_game);

  // STATIC (a strategy's static-eval choice, or the fallback when a SIM/PEG
  // stage has no win model) reports spread points, not the [0, 1] utility, so a
  // STATIC value is not comparable to a sibling utility -- e.g. a +30 spread
  // would always dominate a 0.62 win-utility. If either branch is STATIC, value
  // BOTH with STATIC so the two spread-scale values are comparable.
  if (keep_eval == PLAY_CHOOSER_EVAL_STATIC ||
      challenge_eval == PLAY_CHOOSER_EVAL_STATIC) {
    keep_eval = PLAY_CHOOSER_EVAL_STATIC;
    challenge_eval = PLAY_CHOOSER_EVAL_STATIC;
  }

  if (keep_eval == PLAY_CHOOSER_EVAL_ENDGAME &&
      challenge_eval == PLAY_CHOOSER_EVAL_ENDGAME) {
    // Both branches are endgames: the concurrent shared-TT null-window decider
    // is exact, and for two decided positions its higher-spread verdict equals
    // the higher-utility verdict (utility is monotonic in spread).
    play_chooser_decide_challenge_endgame(play_chooser, keep_game,
                                          challenge_game, decision_seconds,
                                          decision, error_stack);
  } else {
    // Mixed / non-endgame stages. Sequential, half the budget each: the SIM
    // path uses the chooser's shared sim scratch, so two branches cannot be
    // valued concurrently when either is a sim. Most phonies are clearly
    // worth taking off, which a short look at two sims already tells.
    double seconds_left = decision_seconds;
    bool has_first_look = false;
    if (keep_eval == PLAY_CHOOSER_EVAL_SIM &&
        challenge_eval == PLAY_CHOOSER_EVAL_SIM &&
        decision_seconds >= PLAY_CHOOSER_CHALLENGE_FIRST_LOOK_MIN_SECONDS) {
      const double first_look_seconds =
          PLAY_CHOOSER_CHALLENGE_FIRST_LOOK_SHARE * decision_seconds;
      seconds_left -= first_look_seconds;
      has_first_look = play_chooser_compare_challenge_branches(
          play_chooser, keep_game, keep_eval, challenge_game, challenge_eval,
          first_look_seconds, decision, error_stack);
    }
    const bool is_clear =
        has_first_look &&
        fabs(decision->keep_value - decision->challenge_value) >=
            PLAY_CHOOSER_CHALLENGE_CLEAR_MARGIN;
    if (!is_clear && error_stack_is_empty(error_stack)) {
      const ChallengeDecision first_look = *decision;
      if (!play_chooser_compare_challenge_branches(
              play_chooser, keep_game, keep_eval, challenge_game,
              challenge_eval, seconds_left, decision, error_stack) &&
          has_first_look) {
        // Stopped, or out of time before a rollout was done: what the first
        // look found still stands.
        *decision = first_look;
      }
    }
  }
  game_destroy(keep_game);
  game_destroy(challenge_game);
}

// Finds the final score of the player on turn less the opponent's, for the cube
// decisions of a strategy that solves endgames, once the players know each
// other's racks. Returns false when the chooser, who is chooser_index, has no
// such strategy or not the time for a solve.
static bool play_chooser_solve_for_cube(PlayChooser *play_chooser,
                                        const Game *game,
                                        const int chooser_index,
                                        double *doubler_spread,
                                        ErrorStack *error_stack) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  if (strategy->endgame_eval != PLAY_CHOOSER_EVAL_ENDGAME ||
      !cube_player_knows_racks(game) ||
      play_chooser_run_was_stopped(strategy)) {
    return false;
  }
  Game *solved_game = game_duplicate(game);
  // A rack that isn't filled in is what is left of the tiles.
  if (bag_get_letters(game_get_bag(solved_game)) > 0) {
    draw_to_full_rack(solved_game, chooser_index);
    draw_to_full_rack(solved_game, 1 - chooser_index);
  }
  // The clock is the chooser's, whoever is on turn.
  game_set_player_on_turn_index(solved_game, chooser_index);
  const double seconds =
      play_chooser_get_challenge_seconds(strategy, solved_game);
  game_set_player_on_turn_index(solved_game,
                                game_get_player_on_turn_index(game));
  int32_t endgame_value = 0;
  const bool is_solved =
      seconds > 0.0 &&
      play_chooser_run_endgame(
          strategy, &play_chooser->endgame_ctx, play_chooser->endgame_results,
          play_chooser_get_endgame_tt(play_chooser), solved_game,
          play_chooser_get_num_threads(strategy), seconds,
          /*external_thread_control=*/NULL, /*use_window=*/false, 0, 0,
          /*out_move=*/NULL, &endgame_value, error_stack);
  *doubler_spread = play_chooser_get_spread(solved_game) + endgame_value;
  game_destroy(solved_game);
  return is_solved;
}

void play_chooser_decide_double(PlayChooser *play_chooser, Game *game,
                                const Cube *cube, CubeDecision *decision,
                                ErrorStack *error_stack) {
  double spread = 0.0;
  if (play_chooser_solve_for_cube(play_chooser, game,
                                  game_get_player_on_turn_index(game), &spread,
                                  error_stack)) {
    cube_player_decide_double_from_spread(play_chooser->cube_player, cube,
                                          game_get_player_on_turn_index(game),
                                          spread, decision);
    return;
  }
  cube_player_decide_double(play_chooser->cube_player, game, cube, decision);
}

void play_chooser_decide_accept(PlayChooser *play_chooser, Game *game,
                                const Cube *cube, CubeDecision *decision,
                                ErrorStack *error_stack) {
  double doubler_spread = 0.0;
  if (play_chooser_solve_for_cube(play_chooser, game,
                                  1 - game_get_player_on_turn_index(game),
                                  &doubler_spread, error_stack)) {
    cube_player_decide_accept_from_spread(doubler_spread, decision);
    return;
  }
  cube_player_decide_accept(play_chooser->cube_player, game, cube, decision);
}

void play_chooser_challenge_off(Game *game, const Move *challenged_move) {
  // After the challenged move was played, the turn passed to the
  // challenger; the offender is the player not on turn.
  const int offender_index = 1 - game_get_player_on_turn_index(game);
  return_phony_letters(game);
  Rack *known_rack =
      player_get_known_rack_from_phonies(game_get_player(game, offender_index));
  if (bag_get_letters(game_get_bag(game)) == 0) {
    rack_copy(known_rack,
              player_get_rack(game_get_player(game, offender_index)));
  } else {
    Rack played_letters;
    rack_set_dist_size_and_reset(&played_letters,
                                 ld_get_size(game_get_ld(game)));
    play_chooser_add_played_letters_to_rack(challenged_move, &played_letters);
    rack_union(known_rack, &played_letters);
  }
}
