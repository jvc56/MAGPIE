#include "play_chooser.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/ctime.h"
#include "../compat/memory_info.h"
#include "../def/bai_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/peg_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/bag.h"
#include "../ent/bai_result.h"
#include "../ent/belief_net.h"
#include "../ent/endgame_results.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_timer.h"
#include "../ent/inference_args.h"
#include "../ent/inference_carry.h"
#include "../ent/inference_results.h"
#include "../ent/inference_summary.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/rack_value_table.h"
#include "../ent/klv.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include "../ent/transposition_table.h"
#include "../ent/words.h"
#include "../util/io_util.h"
#include "../str/rack_string.h"
#include "../str/sim_string.h"
#include "../str/move_string.h"
#include "../ent/heat_map.h"
#include "../ent/stats.h"
#include "../util/string_util.h"
#include "belief_peg.h"
#include "belief_sim.h"
#include "endgame.h"
#include "gameplay.h"
#include "inference.h"
#include "move_gen.h"
#include "move_gen_base.h"
#include "pass_inference.h"
#include "peg.h"
#include "simmer.h"
#include <math.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  PLAY_CHOOSER_DEFAULT_SIM_PLIES = 2,
  PLAY_CHOOSER_DEFAULT_SIM_MAX_CANDIDATES = 15,
  // Rollouts each candidate gets before BAI samples adaptively. One leaves
  // the candidate's empirical variance at zero, so top-two treats that single
  // rollout as its exact mean and may never sample it again.
  PLAY_CHOOSER_SIM_MIN_PLAY_ITERATIONS = 30,
  // Assume roughly four tiles per play across both players when splitting
  // the remaining clock into per-move budgets.
  PLAY_CHOOSER_TILES_PER_PLAY_PAIR = 8,
};

static const double PLAY_CHOOSER_DEFAULT_UNTIMED_MOVE_SECONDS = 5.0;
static const double PLAY_CHOOSER_DEFAULT_CHALLENGE_SECONDS = 5.0;
static const double PLAY_CHOOSER_MIN_MOVE_BUDGET_SECONDS = 0.05;
// What a sim is left of its budget when its inference took the rest: the sim
// then stops at its minimum iterations.
static const double PLAY_CHOOSER_MIN_SIM_SECONDS_AFTER_INFERENCE = 0.001;
// The share of a sim's budget that the steering of its inference may take.
static const double PLAY_CHOOSER_STEER_BUDGET_FRACTION = 0.25;
static const double PLAY_CHOOSER_MIN_ENDGAME_BUDGET_SECONDS = 0.25;
// Hold back enough clock for static fallbacks and solver teardown. During
// overtime, also reserve one percent of the penalty period so normal timing
// jitter cannot start the next period.
static const double PLAY_CHOOSER_CLOCK_RESERVE_SECONDS = 0.05;
static const double PLAY_CHOOSER_OVERTIME_RESERVE_FRACTION = 0.01;
static const double PLAY_CHOOSER_RESERVE_PER_PLAY_SECONDS = 0.002;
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

// Debug: what the pass inference found, for MAGPIE_CHOOSE_LOG. Set by
// play_chooser_infer_previous_pass when the log is on; one chooser at a time.
static char *play_chooser_pass_log = NULL;

struct PlayChooser {
  PlayChooserStrategy strategy;
  MoveList *move_list;
  SimResults *sim_results;
  SimCtx *sim_ctx;
  EndgameResults *endgame_results;
  EndgameCtx *endgame_ctx;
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
  // The game history and carry-over of play_chooser_set_game_history, for
  // the next play_chooser_choose_move call, or NULL; borrowed.
  GameHistory *game_history;
  InferenceCarry *game_inference_carry;
  // The args of the inference of previous_move, and the racks they point at.
  InferenceArgs inference_args;
  Rack target_played_tiles;
  Rack target_known_rack;
  Rack nontarget_known_rack;
  // The full racks' values of the passer's leaves, for the inference of a
  // pass (see the strategy's sim_pass_inference), loaded at the first; owned.
  RackValueTable *pass_rack_values;
  // Whether the last inference of a move that is not a pass asked the
  // strategy's belief networks (sim_belief), and what they said.
  bool belief_tried;
  BeliefSimReport belief_report;
};

static int
play_chooser_get_sim_max_candidates(const PlayChooserStrategy *strategy) {
  if (strategy->sim_max_candidates > 0) {
    return strategy->sim_max_candidates;
  }
  return PLAY_CHOOSER_DEFAULT_SIM_MAX_CANDIDATES;
}

static int play_chooser_get_num_threads(const PlayChooserStrategy *strategy) {
  if (strategy->num_threads > 0) {
    return strategy->num_threads;
  }
  return 1;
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
  play_chooser->move_list =
      move_list_create(play_chooser_get_sim_max_candidates(strategy));
  play_chooser->sim_results = sim_results_create(0.0);
  play_chooser->sim_ctx = NULL;
  play_chooser->endgame_results = endgame_results_create();
  play_chooser->endgame_ctx = endgame_ctx_create();
  play_chooser->keep_endgame_results = endgame_results_create();
  play_chooser->keep_endgame_ctx = endgame_ctx_create();
  play_chooser->challenge_endgame_results = endgame_results_create();
  play_chooser->challenge_endgame_ctx = endgame_ctx_create();
  play_chooser->endgame_tt = NULL;
  play_chooser->inference_results = NULL;
  play_chooser->inference_ctx = NULL;
  play_chooser->inference_carry = NULL;
  play_chooser->pass_rack_values = NULL;
  play_chooser->belief_tried = false;
  play_chooser->game_before_previous_move = NULL;
  play_chooser->previous_move = NULL;
  play_chooser->game_history = NULL;
  play_chooser->game_inference_carry = NULL;
  return play_chooser;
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
  endgame_results_destroy(play_chooser->keep_endgame_results);
  endgame_ctx_destroy(play_chooser->keep_endgame_ctx);
  endgame_results_destroy(play_chooser->challenge_endgame_results);
  endgame_ctx_destroy(play_chooser->challenge_endgame_ctx);
  transposition_table_destroy(play_chooser->endgame_tt);
  inference_results_destroy(play_chooser->inference_results);
  inference_ctx_destroy(play_chooser->inference_ctx);
  inference_carry_destroy(play_chooser->inference_carry);
  rack_value_table_destroy(play_chooser->pass_rack_values);
  free(play_chooser);
}

void play_chooser_start_new_game(PlayChooser *play_chooser) {
  if (play_chooser->inference_carry != NULL) {
    inference_carry_reset(play_chooser->inference_carry);
  }
  play_chooser->game_before_previous_move = NULL;
  play_chooser->previous_move = NULL;
}

void play_chooser_set_previous_move(PlayChooser *play_chooser,
                                    const Game *game_before_move,
                                    const Move *move) {
  play_chooser->game_before_previous_move = game_before_move;
  play_chooser->previous_move = move;
}

void play_chooser_set_game_history(PlayChooser *play_chooser,
                                   GameHistory *game_history,
                                   InferenceCarry *carry) {
  play_chooser->game_history = game_history;
  play_chooser->game_inference_carry = carry;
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
// sims infer, and it was told of a play of the opponent's that is not a pass,
// or of a pass with sim_pass_inference.
static bool play_chooser_sim_infers(const PlayChooser *play_chooser) {
  return play_chooser->strategy.sim_use_inference &&
         play_chooser->game_before_previous_move != NULL &&
         play_chooser->previous_move != NULL &&
         (move_get_type(play_chooser->previous_move) != GAME_EVENT_PASS ||
          play_chooser->strategy.sim_pass_inference);
}

// Infers the rack the opponent of the player on turn passed with, into the
// chooser's inference results: each rack they could hold, weighed by its
// posterior probability (pass_inference.h). Returns false, with nothing on
// error_stack, when the pass cannot be inferred from, and the sim then draws
// the opponent's rack at random; false with an error when the rack value
// table cannot be loaded.
static bool play_chooser_infer_previous_pass(PlayChooser *play_chooser,
                                             const Game *game, int num_threads,
                                             ErrorStack *error_stack) {
  const PlayChooserStrategy *strategy = &play_chooser->strategy;
  const Game *before = play_chooser->game_before_previous_move;
  const Player *passer =
      game_get_player(before, game_get_player_on_turn_index(before));
  const char *leaves_name = klv_get_name(player_get_klv(passer));
  if (play_chooser->pass_rack_values == NULL ||
      !strings_equal(rack_value_table_get_name(play_chooser->pass_rack_values),
                     leaves_name)) {
    rack_value_table_destroy(play_chooser->pass_rack_values);
    play_chooser->pass_rack_values = rack_value_table_create(
        strategy->data_paths, leaves_name, false, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      play_chooser->pass_rack_values = NULL;
      return false;
    }
  }
  // The pass changed nothing on the board, so the passer's position is the
  // one now with them on turn. Its unseen tiles are those of the player on
  // turn now: the bag and the passer's rack, not the tiles the player on turn
  // drew since the passer's last turn, which the position before the pass
  // may still count as unseen.
  Game *passer_view = game_duplicate(game);
  game_set_player_on_turn_index(passer_view,
                                1 - game_get_player_on_turn_index(game));
  const PassInferenceArgs args = {
      .game = passer_view,
      .rack_value_table = play_chooser->pass_rack_values,
      .temperature = strategy->sim_pass_inference_temperature > 0.0
                         ? strategy->sim_pass_inference_temperature
                         : PASS_INFERENCE_DEFAULT_TEMPERATURE,
      .bonus = PASS_INFERENCE_DEFAULT_BONUS,
      .num_threads = num_threads,
      .allow_empty_board = true,
  };
  ErrorStack *unsupported = error_stack_create();
  PassInference *pass_inference = pass_inference_create(&args, unsupported);
  game_destroy(passer_view);
  const bool debug = getenv("MAGPIE_PASSINF_DEBUG") != NULL;
  if (debug && pass_inference == NULL) {
    fprintf(stderr, "passinfer: no inference\n");
    error_stack_print_and_reset(unsupported);
  }
  error_stack_destroy(unsupported);
  if (pass_inference == NULL) {
    return false;
  }
  const char *pjson = getenv("MAGPIE_PASSINF_JSON");
  if (pjson != NULL) {
    FILE *f = fopen(pjson, "w");
    if (f != NULL) {
      const LetterDistribution *ld = game_get_ld(game);
      const uint32_t n = pass_inference_get_number_of_racks(pass_inference);
      const double total_prior = pass_inference_get_total_prior(pass_inference);
      fprintf(f, "{\"num_racks\":%u,\"temperature\":%.3f,\"p_pass\":%.8f,"
                 "\"racks\":[",
              n, args.temperature,
              pass_inference_get_total_mass(pass_inference) / total_prior);
      Rack r;
      rack_set_dist_size_and_reset(&r, ld_get_size(ld));
      bool first = true;
      for (uint32_t i = 0; i < n; i++) {
        const double post = pass_inference_get_probability(pass_inference, i);
        const double prior = pass_inference_get_prior(pass_inference, i) /
                             total_prior;
        if (post < 1e-6 && prior < 1e-4 && n > 100000) {
          continue;
        }
        pass_inference_get_rack(pass_inference, i, &r);
        StringBuilder *sb = string_builder_create();
        string_builder_add_rack(sb, &r, ld, false);
        fprintf(f, "%s[\"%s\",%.8g,%.8g,%.2f,%.2f]", first ? "" : ",",
                string_builder_peek(sb), post, prior,
                equity_to_double(pass_inference_get_value(pass_inference, i)),
                equity_to_double(
                    pass_inference_get_best_equity(pass_inference, i)));
        first = false;
        string_builder_destroy(sb);
      }
      fprintf(f, "]}\n");
      fclose(f);
    }
  }
  if (getenv("MAGPIE_CHOOSE_LOG") != NULL) {
    const LetterDistribution *log_ld = game_get_ld(game);
    const uint32_t n = pass_inference_get_number_of_racks(pass_inference);
    StringBuilder *sb = string_builder_create();
    string_builder_add_formatted_string(
        sb, "{\"racks\":%u,\"p_pass\":%.8f,\"top\":[", n,
        pass_inference_get_total_mass(pass_inference) /
            pass_inference_get_total_prior(pass_inference));
    uint32_t top[12];
    int ntop = 0;
    for (uint32_t i = 0; i < n; i++) {
      const double p = pass_inference_get_probability(pass_inference, i);
      int pos = ntop < 12 ? ntop++ : 12;
      while (pos > 0 &&
             pass_inference_get_probability(pass_inference, top[pos - 1]) < p) {
        if (pos < 12) {
          top[pos] = top[pos - 1];
        }
        pos--;
      }
      if (pos < 12) {
        top[pos] = i;
      }
    }
    Rack log_rack;
    rack_set_dist_size_and_reset(&log_rack, ld_get_size(log_ld));
    for (int k = 0; k < ntop; k++) {
      pass_inference_get_rack(pass_inference, top[k], &log_rack);
      string_builder_add_formatted_string(sb, "%s[\"", k ? "," : "");
      string_builder_add_rack(sb, &log_rack, log_ld, false);
      string_builder_add_formatted_string(
          sb, "\",%.6f]", pass_inference_get_probability(pass_inference, top[k]));
    }
    string_builder_add_formatted_string(sb, "],\"mean\":{");
    double mean[64] = {0};
    for (uint32_t i = 0; i < n; i++) {
      const double p = pass_inference_get_probability(pass_inference, i);
      if (p < 1e-9) {
        continue;
      }
      pass_inference_get_rack(pass_inference, i, &log_rack);
      for (int ml = 0; ml < ld_get_size(log_ld); ml++) {
        mean[ml] += p * rack_get_letter(&log_rack, (MachineLetter)ml);
      }
    }
    bool first_letter = true;
    for (int ml = 0; ml < ld_get_size(log_ld); ml++) {
      if (mean[ml] < 0.00005) {
        continue;
      }
      char *hl = ld_ml_to_hl(log_ld, (MachineLetter)ml);
      string_builder_add_formatted_string(sb, "%s\"%s\":%.4f",
                                          first_letter ? "" : ",", hl, mean[ml]);
      free(hl);
      first_letter = false;
    }
    string_builder_add_formatted_string(sb, "}}");
    free(play_chooser_pass_log);
    play_chooser_pass_log = string_builder_dump_and_destroy(sb, NULL);
  }
  if (debug) {
    const uint32_t n = pass_inference_get_number_of_racks(pass_inference);
    fprintf(stderr, "passinfer: %u racks, P(pass | random rack) = %.6f\n", n,
            pass_inference_get_total_mass(pass_inference) /
                pass_inference_get_total_prior(pass_inference));
    // The 15 likeliest racks.
    uint32_t top[15];
    int ntop = 0;
    for (uint32_t i = 0; i < n; i++) {
      const double p = pass_inference_get_probability(pass_inference, i);
      int pos = ntop < 15 ? ntop++ : 15;
      while (pos > 0 &&
             pass_inference_get_probability(pass_inference, top[pos - 1]) < p) {
        if (pos < 15) {
          top[pos] = top[pos - 1];
        }
        pos--;
      }
      if (pos < 15) {
        top[pos] = i;
      }
    }
    const LetterDistribution *ld = game_get_ld(before);
    Rack r;
    rack_set_dist_size_and_reset(&r, ld_get_size(ld));
    for (int k = 0; k < ntop; k++) {
      pass_inference_get_rack(pass_inference, top[k], &r);
      StringBuilder *sb = string_builder_create();
      string_builder_add_rack(sb, &r, ld, false);
      fprintf(stderr, "  %-8s p=%.4f value=%.2f best=%.2f\n",
              string_builder_peek(sb),
              pass_inference_get_probability(pass_inference, top[k]),
              equity_to_double(pass_inference_get_value(pass_inference, top[k])),
              equity_to_double(
                  pass_inference_get_best_equity(pass_inference, top[k])));
      string_builder_destroy(sb);
    }
    // The posterior's mean count of each letter.
    double mean[64] = {0};
    for (uint32_t i = 0; i < n; i++) {
      const double p = pass_inference_get_probability(pass_inference, i);
      pass_inference_get_rack(pass_inference, i, &r);
      for (int ml = 0; ml < ld_get_size(ld); ml++) {
        mean[ml] += p * rack_get_letter(&r, (MachineLetter)ml);
      }
    }
    fprintf(stderr, "  mean tiles:");
    for (int ml = 0; ml < ld_get_size(ld); ml++) {
      char *h = ld_ml_to_hl(ld, (MachineLetter)ml);
      fprintf(stderr, " %s%.2f", h, mean[ml]);
      free(h);
    }
    fprintf(stderr, "\n");
  }
  const int ld_size = ld_get_size(game_get_ld(game));
  if (play_chooser->inference_results == NULL) {
    play_chooser->inference_results = inference_results_create(NULL);
  }
  InferenceResults *results = play_chooser->inference_results;
  inference_results_reset(results, 0, ld_size);
  AliasMethod *alias_method = inference_results_get_alias_method(results);
  Rack rack;
  rack_set_dist_size_and_reset(&rack, ld_size);
  const uint32_t number_of_racks =
      pass_inference_get_number_of_racks(pass_inference);
  for (uint32_t rack_idx = 0; rack_idx < number_of_racks; rack_idx++) {
    const double mass = pass_inference_get_mass(pass_inference, rack_idx);
    if (mass <= 0.0) {
      continue;
    }
    pass_inference_get_rack(pass_inference, rack_idx, &rack);
    alias_method_add_weighted_rack(alias_method, &rack, 1, mass);
  }
  pass_inference_destroy(pass_inference);
  Rack empty;
  rack_set_dist_size_and_reset(&empty, ld_size);
  inference_results_finalize(&empty, &empty, &empty, results, 0, 0, 0, false);
  return true;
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

// Infers the tiles the opponent of the player on turn in game kept from the
// play the chooser was told of, into the chooser's inference results.
static void play_chooser_infer_previous_move(PlayChooser *play_chooser,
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
  args->steer_racks = settings->steer_racks;
  args->steer_rollouts = settings->steer_rollouts;
  args->steer_max_bag = settings->steer_max_bag;
  if (budget_seconds > 0.0) {
    args->steer_time_limit_seconds =
        budget_seconds * PLAY_CHOOSER_STEER_BUDGET_FRACTION;
  }
  if (is_tile_placement) {
    args->target_move = previous_move;
  }
  infer(args, &play_chooser->inference_ctx, play_chooser->inference_results,
        error_stack);
}

// The chooser's shared transposition table, created on first use. Shared
// across the branch evaluations and the move-choosing solves so search
// results carry over between them. It is created before any solve starts, so
// it is zeroed on as many threads as the solve will have.
static TranspositionTable *
play_chooser_get_endgame_tt(PlayChooser *play_chooser, int num_threads) {
  if (play_chooser->endgame_tt == NULL) {
    play_chooser->endgame_tt = transposition_table_create_with_threads(
        PLAY_CHOOSER_ENDGAME_TT_FRACTION, TT_MIN_SIZE_POWER, num_threads);
  }
  return play_chooser->endgame_tt;
}

static bool play_chooser_game_is_in_endgame(const Game *game) {
  return bag_get_letters(game_get_bag(game)) == 0;
}

static play_chooser_eval_t
play_chooser_get_eval_for_phase(const PlayChooserStrategy *strategy,
                                const Game *game) {
  if (play_chooser_game_is_in_endgame(game)) {
    return strategy->endgame_eval;
  }
  // PEG only applies in the low-bag pre-endgame; outside PEG_MIN_BAG to
  // PEG_MAX_BAG it cannot run, so fall back to SIM (when win_pcts are
  // available) or STATIC. The bag is the one PEG solves: the game's bag less
  // the opponent's tiles it holds while their rack is not known
  // (peg_compute_bag_size), as when a game is loaded or a rack set for the
  // player on turn.
  const int peg_bag = peg_compute_bag_size(game);
  if (strategy->pre_endgame_eval == PLAY_CHOOSER_EVAL_PEG &&
      (peg_bag < PEG_MIN_BAG || peg_bag > PEG_MAX_BAG)) {
    return strategy->win_pcts != NULL ? PLAY_CHOOSER_EVAL_SIM
                                      : PLAY_CHOOSER_EVAL_STATIC;
  }
  return strategy->pre_endgame_eval;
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

// Budget for the on-turn player's current move: a flat budget when
// configured, otherwise the safely spendable part of the player's remaining
// clock (or current overtime period) split across their estimated plays.
double play_chooser_get_seconds_for_move(const PlayChooserStrategy *strategy,
                                         const Game *game) {
  if (strategy->fixed_seconds_per_move > 0.0) {
    return strategy->fixed_seconds_per_move;
  }
  const GameTimer *game_timer = strategy->game_timer;
  const int player_on_turn_index = game_get_player_on_turn_index(game);
  if (game_timer == NULL ||
      game_timer_player_is_untimed(game_timer, player_on_turn_index)) {
    return PLAY_CHOOSER_DEFAULT_UNTIMED_MOVE_SECONDS;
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
  if (spendable_window_seconds <= reserve_seconds) {
    return 0.0;
  }
  const double budget_seconds = (spendable_window_seconds - reserve_seconds) /
                                (double)plays_remaining_for_player;
  if (budget_seconds < PLAY_CHOOSER_MIN_MOVE_BUDGET_SECONDS) {
    return 0.0;
  }
  return budget_seconds;
}

// The thread control a search for the chooser's own play runs under: the
// strategy's, which another thread may interrupt, or a new one, started.
static ThreadControl *
play_chooser_search_thread_control(const PlayChooserStrategy *strategy) {
  if (strategy->thread_control != NULL) {
    return strategy->thread_control;
  }
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  return thread_control;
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

// Debug: the chooser's sim as JSON (MAGPIE_SIM_JSON): each candidate's
// stats, best first, with its plies' heat maps.
static void play_chooser_write_sim_json(FILE *f, const Game *game,
                                        SimResults *sim_results, bool inferred,
                                        bool with_heat_maps) {
  const int n = sim_results_get_number_of_plays(sim_results);
  const int plies = sim_results_get_num_plies(sim_results);
  fprintf(f, "{\"inferred\":%s,\"iterations\":%llu,\"plies\":%d,\"plays\":[",
          inferred ? "true" : "false",
          (unsigned long long)sim_results_get_iteration_count(sim_results),
          plies);
  for (int i = 0; i < n; i++) {
    const SimmedPlay *disp = sim_results_get_display_simmed_play(sim_results, i);
    SimmedPlay *sp = sim_results_get_simmed_play(
        sim_results, simmed_play_get_play_index_by_sort_type(disp));
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(game), simmed_play_get_move(sp),
                            game_get_ld(game), false);
    const Move *m = simmed_play_get_move(sp);
    fprintf(f,
            "%s{\"move\":\"%s\",\"score\":%d,\"win\":%.4f,\"eq\":%.3f,"
            "\"n\":%llu,\"ply\":[",
            i ? "," : "", string_builder_peek(sb),
            equity_to_int(move_get_score(m)),
            100.0 * stat_get_mean(simmed_play_get_win_pct_stat(sp)),
            stat_get_mean(simmed_play_get_equity_stat(sp)),
            (unsigned long long)stat_get_num_samples(
                simmed_play_get_win_pct_stat(sp)));
    string_builder_destroy(sb);
    for (int ply = 0; ply < plies; ply++) {
      fprintf(f,
              "%s{\"score\":%.3f,\"bingo\":%.5f,\"pass\":%llu,\"exch\":%llu,"
              "\"place\":%llu,\"bingos\":%llu",
              ply ? "," : "",
              stat_get_mean(simmed_play_get_score_stat(sp, ply)),
              stat_get_mean(simmed_play_get_bingo_stat(sp, ply)),
              (unsigned long long)simmed_play_get_ply_info_count(
                  sp, ply, PLY_INFO_COUNT_PASS),
              (unsigned long long)simmed_play_get_ply_info_count(
                  sp, ply, PLY_INFO_COUNT_EXCHANGE),
              (unsigned long long)simmed_play_get_ply_info_count(
                  sp, ply, PLY_INFO_COUNT_TILE_PLACEMENT),
              (unsigned long long)simmed_play_get_ply_info_count(
                  sp, ply, PLY_INFO_COUNT_BINGO));
      const HeatMap *hm =
          with_heat_maps ? simmed_play_get_heat_map(sp, ply) : NULL;
      if (hm != NULL) {
        for (int t = 0; t < NUM_HEAT_MAP_TYPES; t++) {
          fprintf(f, ",\"%s\":[", t == HEAT_MAP_TYPE_ALL ? "hm" : "hmb");
          for (int r = 0; r < BOARD_DIM; r++) {
            for (int c = 0; c < BOARD_DIM; c++) {
              fprintf(f, "%s%llu", r || c ? "," : "",
                      (unsigned long long)heat_map_get_count(hm, r, c,
                                                             (heat_map_t)t));
            }
          }
          fprintf(f, "]");
        }
      }
      fprintf(f, "}");
    }
    fprintf(f, "]}");
  }
  fprintf(f, "]}");
}

// Debug: the inference a sim draws from, as a JSON object, for
// MAGPIE_CHOOSE_LOG.
// Debug: the tiles a belief inference was conditioned on keeping, as
// "known", and how many of the worlds it drew lacked them, as
// "without_known" (none, when it was used). Nothing without known tiles.
static void play_chooser_write_belief_known(FILE *f, const Game *game,
                                            const BeliefSimReport *belief) {
  if (belief->num_known <= 0) {
    return;
  }
  const LetterDistribution *ld = game_get_ld(game);
  fprintf(f, ",\"known\":\"");
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    for (int count = 0; count < belief->known[tile]; count++) {
      char *hl = ld_ml_to_hl(ld, (MachineLetter)tile);
      fprintf(f, "%s", hl);
      free(hl);
    }
  }
  fprintf(f, "\"");
  if (belief->status == BELIEF_SIM_STATUS_USED && belief->num_worlds > 0) {
    fprintf(f, ",\"without_known\":%d", belief->worlds_without_known);
  }
}

static void play_chooser_write_inference_json(FILE *f, PlayChooser *play_chooser,
                                              const Game *game, bool tried,
                                              bool inferred, double seconds) {
  const Move *previous_move = play_chooser->previous_move;
  const char *kind = "none";
  if (previous_move != NULL) {
    const game_event_t type = move_get_type(previous_move);
    kind = type == GAME_EVENT_PASS
               ? "pass"
               : (type == GAME_EVENT_EXCHANGE ? "exchange" : "play");
  }
  fprintf(f, "{\"tried\":%s,\"inferred\":%s,\"seconds\":%.4f,\"of\":\"%s\"",
          tried ? "true" : "false", inferred ? "true" : "false", seconds, kind);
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
    fprintf(f, ",\"belief\":{\"used\":%s", belief_used ? "true" : "false");
    play_chooser_write_belief_known(f, game, belief);
    if (!belief_used) {
      fprintf(f, ",\"reason\":\"%s\"",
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
      fprintf(f,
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
        fprintf(f, "%s\"%s\":%.4f", first_sampled ? "" : ",", hl,
                belief->sampled_present[tile]);
        free(hl);
        first_sampled = false;
      }
      fprintf(f, "}");
    }
    fprintf(f, "}");
  }
  if (inferred && previous_move != NULL &&
      move_get_type(previous_move) == GAME_EVENT_PASS) {
    if (play_chooser_pass_log != NULL) {
      fprintf(f, ",\"pass\":%s", play_chooser_pass_log);
    }
  } else if (inferred && play_chooser->inference_results != NULL) {
    const LetterDistribution *ld = game_get_ld(game);
    const int opponent_index = 1 - game_get_player_on_turn_index(game);
    InferenceSummary summary;
    inference_summary_fill(play_chooser->inference_results, ld,
                           player_get_klv(game_get_player(game, opponent_index)),
                           &summary);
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
    fprintf(
        f, ",\"steered\":%s,\"racks\":%llu",
        !belief_used && inference_ctx_was_steered(play_chooser->inference_ctx)
            ? "true"
            : "false",
        (unsigned long long)stat_get_num_unique_samples(
            inference_results_get_equity_values(play_chooser->inference_results,
                                                INFERENCE_TYPE_LEAVE)));
    if (summary.valid) {
      fprintf(f,
              ",\"temperature\":%.3f,\"bits\":%.4f,\"kept\":{\"count\":%d,"
              "\"vowels\":%.4f,\"vowels_random\":%.4f,\"face\":%.3f,"
              "\"face_random\":%.3f,\"leave\":%.3f,\"leave_random\":%.3f,"
              "\"letters\":{",
              summary.temperature, summary.telegraphed_bits, summary.kept.count,
              summary.kept.vowels, summary.kept.vowels_random,
              summary.kept.face_value, summary.kept.face_value_random,
              summary.kept.has_leave_value ? summary.kept.leave_value : 0.0,
              summary.kept.has_leave_value ? summary.kept.leave_value_random
                                           : 0.0);
      bool first = true;
      for (int ml = 0; ml < ld_get_size(ld); ml++) {
        if (summary.kept.letter_chance_random[ml] <= 0.0 &&
            summary.kept.letter_chance[ml] <= 0.0) {
          continue;
        }
        char *hl = ld_ml_to_hl(ld, (MachineLetter)ml);
        fprintf(f, "%s\"%s\":[%.4f,%.4f]", first ? "" : ",", hl,
                summary.kept.letter_chance[ml],
                summary.kept.letter_chance_random[ml]);
        free(hl);
        first = false;
      }
      fprintf(f, "}}");
    }
  }
  fprintf(f, "}");
}

// Chooses the on-turn player's best move by simulation, returning it in
// out_move. out_simulated (optional) reports whether a sim actually ran: a
// single-candidate position is short-circuited to that move WITHOUT simming, so
// sim_results is left untouched and callers that read it must not use it.
// With infer_previous_move, the sim infers from the opponent's play first
// (see play_chooser_sim_infers), and out_inferred (optional) reports whether
// it did. A sim stopped before every candidate had a sample chooses nothing,
// and out_move is then the top static candidate.
static bool play_chooser_run_sim(PlayChooser *play_chooser, Game *game,
                                 double budget_seconds,
                                 bool infer_previous_move, Move *out_move,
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
  const int num_candidates = move_list_get_count(move_list);
  if (num_candidates == 0) {
    return false;
  }
  if (num_candidates == 1) {
    move_copy(out_move, move_list_get_move(move_list, 0));
    return true;
  }

  const int num_threads = play_chooser_get_num_threads(strategy);
  const int sim_plies = strategy->sim_plies > 0
                            ? strategy->sim_plies
                            : PLAY_CHOOSER_DEFAULT_SIM_PLIES;
  ThreadControl *thread_control = play_chooser_search_thread_control(strategy);

  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const Player *opponent = game_get_player(game, 1 - player_on_turn_index);

  // The inference is made here and handed to the sim, so that its time comes
  // out of the sim's budget.
  // A sim that knows tiles of the opponent's rack does not draw from an
  // inference (see rv_sim_reset), so none is made for it, except by the
  // belief networks (-ibelief) for a play that is not a pass: they condition
  // their guess on the opponent's keeping the known tiles, so that every
  // rack the sim draws holds them, and the sim is then not told of them.
  Rack *known_opponent_rack = player_get_known_rack_from_phonies(opponent);
  const bool knows_opponent_tiles =
      known_opponent_rack != NULL && !rack_is_empty(known_opponent_rack);
  const bool infers =
      infer_previous_move && play_chooser_sim_infers(play_chooser);
  bool sim_with_inference = infers && !knows_opponent_tiles;
  const bool belief_with_known_tiles =
      infers && knows_opponent_tiles && strategy->sim_belief != NULL &&
      move_get_type(play_chooser->previous_move) != GAME_EVENT_PASS;
  double sim_budget_seconds = budget_seconds;
  const int bag_before_sim = game_get_real_bag_size(game);
  double inference_seconds = 0.0;
  const bool tried_inference = sim_with_inference || belief_with_known_tiles;
  if (belief_with_known_tiles) {
    Timer inference_timer;
    ctimer_start(&inference_timer);
    // Without the belief, the sim draws the known tiles and the rest at
    // random, as it does without -ibelief.
    sim_with_inference = play_chooser_infer_previous_move_with_belief(
        play_chooser, game, known_opponent_rack, num_threads);
    if (out_inferred != NULL) {
      *out_inferred = sim_with_inference;
    }
    if (sim_with_inference && play_chooser_benchmark_is_enabled()) {
      play_chooser_benchmark_add(&play_chooser_benchmark_stats.sim_inferences,
                                 1);
    }
    inference_seconds = ctimer_elapsed_seconds(&inference_timer);
    if (budget_seconds > 0.0) {
      sim_budget_seconds = fmax(budget_seconds - inference_seconds,
                                PLAY_CHOOSER_MIN_SIM_SECONDS_AFTER_INFERENCE);
    }
  } else if (sim_with_inference) {
    Timer inference_timer;
    ctimer_start(&inference_timer);
    if (move_get_type(play_chooser->previous_move) == GAME_EVENT_PASS) {
      sim_with_inference = play_chooser_infer_previous_pass(
          play_chooser, game, num_threads, error_stack);
    } else if (!play_chooser_infer_previous_move_with_belief(
                   play_chooser, game, /*known_kept=*/NULL, num_threads)) {
      play_chooser_infer_previous_move(play_chooser, game, num_threads,
                                       budget_seconds, thread_control,
                                       error_stack);
    }
    if (!error_stack_is_empty(error_stack)) {
      play_chooser_release_thread_control(strategy, thread_control);
      return false;
    }
    if (out_inferred != NULL) {
      *out_inferred = sim_with_inference;
    }
    if (play_chooser_benchmark_is_enabled()) {
      play_chooser_benchmark_add(&play_chooser_benchmark_stats.sim_inferences,
                                 1);
    }
    inference_seconds = ctimer_elapsed_seconds(&inference_timer);
    if (budget_seconds > 0.0) {
      sim_budget_seconds =
          fmax(budget_seconds - inference_seconds,
               PLAY_CHOOSER_MIN_SIM_SECONDS_AFTER_INFERENCE);
    }
  }

  // The utility weights are the chooser's own, so the sim ranks by (and
  // records) the same win%+spread blend used as the branch's value below.
  SimArgs sim_args = {0};
  sim_args_fill(
      sim_plies, move_list, num_candidates,
      belief_with_known_tiles && sim_with_inference ? NULL
                                                    : known_opponent_rack,
      strategy->win_pcts, play_chooser->inference_results, thread_control, game,
      sim_with_inference,
      /*use_heat_map=*/getenv("MAGPIE_SIM_JSON") != NULL, num_threads,
      /*print_interval=*/0,
      /*max_num_display_plays=*/num_candidates,
      /*max_num_display_plies=*/sim_plies, strategy->seed,
      /*max_iterations=*/(uint64_t)1e15,
      /*min_play_iterations=*/PLAY_CHOOSER_SIM_MIN_PLAY_ITERATIONS,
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
  sim_args.finish_endgame = strategy->sim_finish_endgame;
  if (strategy->sim_lamc_args.enabled) {
    sim_args.lamc_args = strategy->sim_lamc_args;
  }
  if (strategy->sim_rlamc_args.enabled) {
    sim_args.rlamc_args = strategy->sim_rlamc_args;
  }

  // The persistent SimCtx recycles the simmer's allocations across calls
  // (samples themselves are reset per simulation by the engine).
  simulate(&sim_args, &play_chooser->sim_ctx, play_chooser->sim_results,
           error_stack);
  if (getenv("MAGPIE_PASSINF_DEBUG") != NULL) {
    char *str = sim_results_get_string(game, play_chooser->sim_results, 10, 2,
                                       -1, -1, NULL, 0, false, false, false,
                                       NULL);
    fprintf(stderr, "sim (inferred: %s):\n%s\n",
            sim_with_inference ? "yes" : "no", str);
    free(str);
  }
  // Debug: one JSON line for each sim the chooser runs (MAGPIE_CHOOSE_LOG):
  // its budget, the inference it drew from, and every candidate's results.
  const char *choose_log = getenv("MAGPIE_CHOOSE_LOG");
  if (choose_log != NULL) {
    FILE *log_file = fopen(choose_log, "a");
    if (log_file != NULL) {
      fprintf(log_file,
              "{\"bag\":%d,\"budget\":%.3f,\"sim_budget\":%.3f,\"plies\":%d,"
              "\"candidates\":%d,\"inference\":",
              bag_before_sim, budget_seconds, sim_budget_seconds, sim_plies,
              num_candidates);
      play_chooser_write_inference_json(log_file, play_chooser, game,
                                        tried_inference, sim_with_inference,
                                        inference_seconds);
      fprintf(log_file, ",\"sim\":");
      play_chooser_write_sim_json(log_file, game, play_chooser->sim_results,
                                  sim_with_inference, false);
      fprintf(log_file, "}\n");
      fclose(log_file);
    }
  }
  const char *json_path = getenv("MAGPIE_SIM_JSON");
  if (json_path != NULL) {
    FILE *json_file = fopen(json_path, "w");
    if (json_file != NULL) {
      play_chooser_write_sim_json(json_file, game, play_chooser->sim_results,
                                  sim_with_inference, true);
      fprintf(json_file, "\n");
      fclose(json_file);
    }
  }
  if (play_chooser_benchmark_is_enabled()) {
    play_chooser_benchmark_add(&play_chooser_benchmark_stats.sim_calls, 1);
    play_chooser_benchmark_add(
        &play_chooser_benchmark_stats.sim_iterations,
        sim_results_get_iteration_count(play_chooser->sim_results));
    play_chooser_benchmark_add(
        &play_chooser_benchmark_stats.sim_nodes,
        sim_results_get_node_count(play_chooser->sim_results));
  }
  play_chooser_release_thread_control(strategy, thread_control);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }

  // A sim that its time budget or the move's movegen budget stopped before
  // every candidate had a sample has not chosen among them (see
  // sim_results_all_plays_sampled).
  const Move *best_move = NULL;
  if (sim_results_all_plays_sampled(play_chooser->sim_results)) {
    best_move = sim_results_get_best_move(play_chooser->sim_results);
  }
  if (best_move == NULL) {
    // The sim could not pick a winner; fall back to the top equity move
    // from the candidates already generated, which are best first.
    best_move = move_list_get_move(move_list, 0);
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
    thread_control = thread_control_create();
    thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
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
// sigmoid). w_spread's 0.0 default needs no filling.
static double play_chooser_util_w_winpct(const PlayChooserStrategy *strategy) {
  return strategy->utility_w_winpct > 0.0 ? strategy->utility_w_winpct : 1.0;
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
  const char *choose_log = getenv("MAGPIE_CHOOSE_LOG");
  if (choose_log == NULL) {
    return;
  }
  FILE *log_file = fopen(choose_log, "a");
  if (log_file == NULL) {
    return;
  }
  fprintf(log_file,
          "{\"bag\":%d,\"budget\":%.3f,\"peg_budget\":%.3f,\"inference\":{"
          "\"tried\":false,\"inferred\":false,\"seconds\":0.0000,"
          "\"of\":\"%s\"},\"peg\":{\"seconds\":%.4f",
          peg_compute_bag_size(game), budget_seconds, peg_budget_seconds, kind,
          peg_seconds);
  if (belief->tried) {
    fprintf(log_file, ",\"belief\":{\"used\":%s",
            belief->weighted ? "true" : "false");
    play_chooser_write_belief_known(log_file, game, &belief->report);
    if (!belief->weighted) {
      fprintf(log_file, ",\"reason\":\"%s\"",
              belief->reason != NULL ? belief->reason
                                     : "the solver could not use it");
    }
    fprintf(log_file, ",\"seconds\":%.4f,\"network_seconds\":%.4f,\"kept\":%d",
            belief->report.seconds, belief->report.network_seconds,
            belief->report.num_kept);
    if (belief->belief_peg != NULL) {
      fprintf(log_file,
              ",\"weights_seconds\":%.4f,\"racks\":%d,\"kept_sets\":%d",
              belief->belief_peg->seconds, belief->belief_peg->num_racks,
              belief->belief_peg->num_kept_sets);
    }
    fprintf(log_file, "}");
  }
  fprintf(log_file, ",\"stage\":%d,\"partial\":%s,\"candidates\":%d",
          peg_result->last_completed_stage,
          peg_result->last_stage_partial ? "true" : "false",
          peg_result->n_top_cands);
  if (peg_result->n_top_cands > 0) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_move(sb, game_get_board(game), &peg_result->best_move,
                            game_get_ld(game), false);
    fprintf(log_file, ",\"best\":\"%s\",\"win\":%.6f,\"spread\":%.3f",
            string_builder_peek(sb), peg_result->best_win,
            peg_result->best_spread);
    string_builder_destroy(sb);
  }
  fprintf(log_file, "}}\n");
  fclose(log_file);
}

// Solve the pre-endgame for the player on turn within the time budget,
// reporting their best move and the score+win utility of the resulting
// position. Requires the bag size to be in [PEG_MIN_BAG, PEG_MAX_BAG];
// returns false otherwise, or when the solve produced no usable evaluation
// (no candidate finished within the budget, leaving a negative-win% sentinel),
// so the caller can fall back. With use_belief, the solve weighs the bags by
// the strategy's belief networks where they apply
// (play_chooser_peg_belief_prepare), and their time comes out of its budget.
static bool play_chooser_run_peg(PlayChooser *play_chooser, const Game *game,
                                 double budget_seconds, int num_threads,
                                 bool greedy_only, bool use_belief,
                                 Move *out_move, double *out_value,
                                 ErrorStack *error_stack) {
  // The bag the solve sees: without the opponent's unknown tiles.
  const int bag_letters = peg_compute_bag_size(game);
  if (bag_letters < PEG_MIN_BAG || bag_letters > PEG_MAX_BAG) {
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
  ThreadControl *thread_control = play_chooser_search_thread_control(strategy);
  PegArgs peg_args = {0};
  peg_args_fill(game, thread_control, /*num_threads=*/
                num_threads > 0 ? num_threads : 1,
                /*time_budget_seconds=*/peg_budget_seconds, /*max_stage=*/0,
                greedy_only, /*stage_top_k=*/NULL, /*num_stages=*/0,
                /*inner_top_k=*/0, PEG_OPP_RATIONAL,
                strategy->peg_scenario_stride, /*nested_enabled=*/false,
                /*nested_cand_cap=*/0, /*nested_cand_caps=*/NULL,
                /*nested_n_cand_caps=*/0, /*nested_stride=*/0,
                /*nested_strides_by_bag=*/NULL,
                /*nested_n_strides_by_bag=*/0,
                /*nested_emptier_ply_cap=*/0, /*nested_max_depth=*/0,
                /*nested_score_actual=*/false,
                /*nested_pessimistic=*/false,
                /*disable_best_reply_shortcuts=*/false, /*first_win=*/false,
                /*early_cutoff=*/false,
                /*opp_rack_known=*/false,
                /*first_win_intermediate=*/false,
                /*skip_noncutting_stages=*/false,
                /*final_stage_cutoff=*/false,
                /*eval_bag_order=*/NULL, /*eval_bag_order_len=*/0,
                /*limit_tiles_left=*/false, /*max_tiles_left=*/0,
                /*only_moves=*/NULL, /*n_only_moves=*/0,
                /*protect_moves=*/NULL, /*n_protect_moves=*/0,
                /*include_per_scenario=*/false, /*on_stage_start=*/NULL,
                /*on_cand_done=*/
                benchmarking ? play_chooser_benchmark_peg_candidate_done : NULL,
                /*on_scenario_done=*/NULL,
                /*user_data=*/benchmarking ? &benchmark_context : NULL,
                /*poll=*/NULL, /*shared_endgame_tt=*/NULL, /*checkpoint=*/NULL,
                /*resume=*/false, &peg_args);
  if (belief.belief_peg != NULL) {
    peg_args.opp_rack_chance = belief_peg_opp_rack_chance;
    peg_args.opp_rack_chance_data = belief.belief_peg;
  }
  PegResult peg_result = {0};
  peg_solve(&peg_args, &peg_result, error_stack);
  if (use_belief) {
    belief.weighted = peg_result.opp_rack_weighted;
    if (belief.belief_peg != NULL && !belief.weighted) {
      belief.reason = belief.belief_peg->mismatch
                          ? "the solver's unseen tiles are not the guess's"
                          : "the solver could not weigh the bags";
    }
    play_chooser_write_peg_log(
        game, budget_seconds, peg_budget_seconds,
        ctimer_elapsed_seconds(&peg_timer), &belief, &peg_result,
        play_chooser->previous_move == NULL
            ? "none"
            : (move_get_type(play_chooser->previous_move) == GAME_EVENT_PASS
                   ? "pass"
                   : (move_get_type(play_chooser->previous_move) ==
                              GAME_EVENT_EXCHANGE
                          ? "exchange"
                          : "play")));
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
  peg_result_destroy(&peg_result);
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
  const play_chooser_eval_t eval =
      play_chooser_get_eval_for_phase(strategy, game);
  const double budget_seconds =
      play_chooser_get_seconds_for_move(strategy, game);
  // Clock-derived budgets reserve enough time for a static fallback. An
  // explicit fixed budget must still reach the requested evaluator.
  if (strategy->fixed_seconds_per_move <= 0.0 &&
      eval != PLAY_CHOOSER_EVAL_STATIC &&
      budget_seconds < play_chooser_get_min_budget_for_eval(eval)) {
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
        play_chooser, game, budget_seconds, /*infer_previous_move=*/true,
        out_move, /*out_simulated=*/NULL, &inferred, error_stack);
    break;
  case PLAY_CHOOSER_EVAL_ENDGAME:
    chose_move = play_chooser_run_endgame(
        strategy, &play_chooser->endgame_ctx, play_chooser->endgame_results,
        play_chooser_get_endgame_tt(play_chooser,
                                    play_chooser_get_num_threads(strategy)),
        game, play_chooser_get_num_threads(strategy), budget_seconds,
        /*external_thread_control=*/strategy->thread_control,
        /*use_window=*/false, 0, 0, out_move, NULL, error_stack);
    break;
  case PLAY_CHOOSER_EVAL_PEG:
    // Selecting the actual play: run the full cascade so the halving stages'
    // exact endgame refinement picks between the top candidates.
    chose_move = play_chooser_run_peg(play_chooser, game, budget_seconds,
                                      play_chooser_get_num_threads(strategy),
                                      /*greedy_only=*/false,
                                      /*use_belief=*/true, out_move,
                                      /*out_value=*/NULL, error_stack);
    break;
  }
  *out_inferred = inferred;
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (!chose_move) {
    if (eval != PLAY_CHOOSER_EVAL_STATIC) {
      play_chooser_benchmark_record_static(/*fallback=*/true);
    }
    play_chooser_choose_static_move(play_chooser, game, out_move);
  }
}

void play_chooser_choose_move(PlayChooser *play_chooser, Game *game,
                              Move *out_move, ErrorStack *error_stack) {
  bool inferred = false;
  play_chooser_choose_move_for_game(play_chooser, game, out_move, &inferred,
                                    error_stack);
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
  play_chooser->game_history = NULL;
  play_chooser->game_inference_carry = NULL;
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
    const double final_spread = play_chooser_get_final_spread(game);
    // Match the sibling's currency: a STATIC decision compares raw spreads.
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
    if (!play_chooser_run_sim(play_chooser, game, budget_seconds,
                              /*infer_previous_move=*/false, &best_move,
                              &simulated, /*out_inferred=*/NULL, error_stack)) {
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
            play_chooser_get_endgame_tt(play_chooser,
                                        play_chooser_get_num_threads(strategy)),
            game, play_chooser_get_num_threads(strategy), budget_seconds,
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
    if (!play_chooser_run_peg(play_chooser, game, budget_seconds,
                              play_chooser_get_num_threads(strategy),
                              /*greedy_only=*/true, /*use_belief=*/false,
                              /*out_move=*/NULL, &branch_utility,
                              error_stack)) {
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
  TranspositionTable *endgame_tt =
      play_chooser_get_endgame_tt(play_chooser, total_threads);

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
    ThreadControl *keep_thread_control = thread_control_create();
    thread_control_set_status(keep_thread_control,
                              THREAD_CONTROL_STATUS_STARTED);
    ThreadControl *challenge_thread_control = thread_control_create();
    thread_control_set_status(challenge_thread_control,
                              THREAD_CONTROL_STATUS_STARTED);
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
  Rack *challenge_known_rack = player_get_known_rack_from_phonies(
      game_get_player(challenge_game, opponent_index));
  if (bag_get_letters(game_get_bag(challenge_game)) == 0) {
    rack_copy(challenge_known_rack,
              player_get_rack(game_get_player(challenge_game, opponent_index)));
  } else {
    rack_union(challenge_known_rack, &played_letters);
  }

  double decision_seconds = strategy->challenge_decision_seconds;
  if (decision_seconds <= 0.0) {
    decision_seconds = PLAY_CHOOSER_DEFAULT_CHALLENGE_SECONDS;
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
    // valued concurrently when either is a sim.
    const double per_branch_seconds = decision_seconds / 2.0;
    const PlayChooserBranchValue keep_bv = play_chooser_evaluate_position(
        play_chooser, keep_game, keep_eval, per_branch_seconds, error_stack);
    decision->keep_value = keep_bv.value;
    if (error_stack_is_empty(error_stack)) {
      const PlayChooserBranchValue challenge_bv =
          play_chooser_evaluate_position(play_chooser, challenge_game,
                                         challenge_eval, per_branch_seconds,
                                         error_stack);
      decision->challenge_value = challenge_bv.value;
      decision->should_challenge =
          play_chooser_should_challenge(keep_bv, challenge_bv);
    }
  }
  game_destroy(keep_game);
  game_destroy(challenge_game);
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
