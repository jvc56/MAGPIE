#ifndef SIM_ARGS_H
#define SIM_ARGS_H

#include "../def/bai_defs.h"
#include "../def/belief_defs.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/inference_args.h"
#include "../ent/inference_results.h"
#include "../ent/lamc_args.h"
#include "../ent/move.h"
#include "../ent/rack.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

// How the sim treats one of its plays besides playing it (see
// simmed_play_set_adjustment): a challenge bonus added to the player's score
// after it, or the play challenged off, a pass that shows its tiles.
typedef struct SimCandidateAdjustment {
  Move move;
  Equity score_bonus;
  bool challenged_off;
} SimCandidateAdjustment;

typedef struct SimArgs {
  int num_plies;
  // The position. Its player on turn is the simming player, whose
  // pre-endgame adjustments both players' plies in the rollouts use,
  // whichever table the opponent has.
  const Game *game;
  const MoveList *move_list;
  int num_plays;
  Rack *known_opp_rack;
  WinPct *win_pcts;
  bool use_inference;
  // Whether, with use_inference, inference_results already holds the
  // inference of the opponent's previous move in this position, so the sim
  // samples the opponent's racks from it as given instead of running
  // inference_args first. Lets a caller show an inference and then sim with
  // it, or resume a sim, without inferring again. sim_args_fill clears it.
  bool use_precomputed_inference;
  // Whether the results list the plays to be simulated, with no samples yet,
  // while inference_args runs, for a caller that shows them. Off, they list
  // none until the sim starts, so that a sim stopped before then has none.
  // sim_args_fill clears it.
  bool list_plays_during_inference;
  bool use_heat_map;
  InferenceResults *inference_results;
  InferenceArgs inference_args;
  // With use_inference, the belief networks that infer the opponent's
  // previous move where they can, in place of inference_args (see
  // belief_sim.h and the ibelief option), or NULL. sim_args_fill clears it.
  BeliefSim *belief_sim;
  // Optional (NULL from sim_args_fill): the public record of the game's moves
  // (belief_features.h) for belief_sim, from a caller that has no game history.
  // The position the last move was made from is then inference_args.game.
  const struct BeliefRecord *belief_record;
  // Optional (NULL from sim_args_fill): where the sim's inference says what
  // the belief networks made of the move, when it asks them.
  struct BeliefSimReport *belief_report;
  // Whether every rack of the inference holds known_opp_rack, so the sim
  // draws the opponent's racks from it although known_opp_rack is not empty:
  // the belief networks conditioned it on the tiles known from a phony.
  // simulate sets it; sim_args_fill clears it.
  bool inference_holds_known_opp_rack;
  int num_threads;
  int print_interval;
  int max_num_display_plays;
  int max_num_display_plies;
  uint64_t seed;
  ThreadControl *thread_control;
  BAIOptions bai_options;
  // When true and the provided SimResults already holds simmed plays
  // matching the move list (same play count and ply count), the sim
  // skips the results reset and keeps accumulating samples onto the
  // existing per-play stats — resuming a previously stopped (or
  // saved-and-restored) simulation instead of starting from zero.
  // The move list must contain the same plays the SimResults was
  // built from; sampling reads moves from the SimmedPlays themselves.
  bool resume_results;
  // Utility weights for the BAI sample blend. Defaults (1.0, 0.0, 100.0)
  // are pure win%, backward compatible. See sim_utility_blend below for
  // the formula and the role of utility_spread_scale.
  double utility_w_winpct;
  double utility_w_spread;
  double utility_spread_scale;
  // The simming player's rollout PAT settings (see the patrollout and
  // patrolloutclasses options): whether every rollout ply leaves PAT out,
  // and which classes it suppresses otherwise. They apply to both players'
  // plies in the rollouts, each with its own weights; the candidates the sim
  // is handed come from the candidate-selection settings instead.
  // sim_args_fill clears them (PAT on, every class); callers set them after.
  bool pat_rollout_disabled;
  uint32_t pat_rollout_disabled_classes_mask;
  // Whether the rollouts' PAT is the term static evaluation uses, with the
  // mover's rack and the utility correction. Otherwise it is board-only PAT
  // (see the patrolloutfast option and pat_board_cache.h), which the census
  // can steer. sim_args_fill clears it.
  bool pat_rollout_exact;
  // Whether a nonterminal sim horizon's spread is projected to the end of the
  // game with the win percentage table's expected swing for that state (see
  // rv_sim_sample).
  bool use_margin_forecast;
  // Whether each sample plays every rotation of its shuffled bag by RACK_SIZE
  // letters until the rotations wrap around, and counts their mean as the
  // sample (see rv_sim_sample). The sample limit and minimum still count
  // rollouts; simulate converts them to cycles, with at least one per play
  // (see sim_args_set_bag_cycle_bai_options). sim_args_fill clears it; the
  // config turns it on by default.
  bool bag_cycle;
  // Whether the time limit counts the inference before the sim, which then
  // gets what is left of it, and at least a moment. sim_args_fill clears it.
  bool time_limit_includes_inference;
  // Whether a census of the position steers the rollouts' move generation
  // (see census_rollout.h): the same moves, found faster. sim_args_fill
  // clears it.
  bool use_census_rollout;
  // Whether and how Locally Adaptive Monte Carlo chooses the plays the sim
  // simulates (see lamc.h). sim_args_fill turns it off; callers set it after.
  LamcArgs lamc_args;
  // Whether and how the rollouts choose some plies' plays by recursive search
  // (see rlamc.h). sim_args_fill turns it off; callers set it after.
  RlamcArgs rlamc_args;
  // Whether a rollout whose bag is empty at its horizon plays on to the end
  // of the game by static equity, and is scored by the result instead of the
  // win percentage table. With it, any rollout whose game has ended, in the
  // finish or within its plies, is scored without leftover leaves.
  // sim_args_fill clears it.
  bool finish_endgame;
  // Whether use_census_rollout is auto (-scensus auto): simulate sets it for
  // each sim, to whether the census supports the game and fits in this
  // machine's memory while rollout PAT is off (census_rollout_auto_fits), and
  // the census then steers the sim only if its likely rollouts pay for the
  // build (census_rollout_prepare_if_it_pays). sim_args_fill clears it.
  bool census_rollout_auto;
  // How many sims like this one may run at once, each with a census of its own,
  // which share the memory census_rollout_auto allows. sim_args_fill sets 1.
  int census_rollout_sims_at_once;
  // Indices into move_list of the plays the user added to it (addmoves).
  // After a LAMC search they are simulated with its candidates and never
  // pruned, as bai_options.arm_avoid_prune's plays are; without one they are
  // plays like any other. sim_args_fill clears them.
  const int *added_play_indices;
  int num_added_plays;
  // How many of those addmoves put in move_list, which did not hold them:
  // the sim would simulate the rest of the list without them, so a LAMC
  // search hands on that many plays. sim_args_fill clears it.
  int num_new_added_plays;
  // How some of the plays are simmed besides being played (a challenge bonus,
  // or challenged off), matched to the simmed plays by their moves. Plays
  // with none are simmed as they are. sim_args_fill clears them.
  const SimCandidateAdjustment *candidate_adjustments;
  int num_candidate_adjustments;
  // The rollouts the caller expects the sim to play before a stopping
  // threshold ends it, for what is prepared only if enough rollouts use it, as
  // the census is. 0, as sim_args_fill sets it: the sim's own estimate.
  uint64_t expected_rollouts;
} SimArgs;

// Unlike endgame_args_fill and peg_args_fill, this does NOT take a parameter
// for every SimArgs field: bai_options.arm_avoid_prune and
// parent_worker_thread_index are defaulted here and overwritten by the callers
// that care. Adding a SimArgs field therefore does not break the call sites the
// way it does for those two, so audit them by hand until this follows suit.
static inline void
sim_args_fill(const int num_plies, const MoveList *move_list,
              const int num_plays, Rack *known_opp_rack, WinPct *win_pcts,
              InferenceResults *inference_results,
              ThreadControl *thread_control, const Game *game,
              const bool sim_with_inference, const bool use_heat_map,
              const int num_threads, const int print_interval,
              const int max_num_display_plays, const int max_num_display_plies,
              const uint64_t seed, const uint64_t max_iterations,
              const uint64_t min_play_iterations, const double scond,
              const bai_threshold_t threshold, const double time_limit_seconds,
              const bai_sampling_rule_t sampling_rule, const double cutoff,
              const double utility_w_winpct, const double utility_w_spread,
              const double utility_spread_scale, const bool use_margin_forecast,
              const InferenceArgs *inference_args, SimArgs *sim_args) {
  sim_args->num_plies = num_plies;
  sim_args->move_list = move_list;
  sim_args->num_plays = num_plays;
  sim_args->known_opp_rack = known_opp_rack;
  sim_args->win_pcts = win_pcts;
  sim_args->inference_results = inference_results;
  sim_args->thread_control = thread_control;
  sim_args->game = game;
  sim_args->use_inference = sim_with_inference;
  sim_args->use_precomputed_inference = false;
  sim_args->list_plays_during_inference = false;
  sim_args->use_heat_map = use_heat_map;
  sim_args->num_threads = num_threads;
  sim_args->print_interval = print_interval;
  sim_args->max_num_display_plays = max_num_display_plays;
  sim_args->max_num_display_plies = max_num_display_plies;
  sim_args->seed = seed;
  if (sim_args->use_inference) {
    sim_args->inference_args = *inference_args;
  }
  sim_args->bai_options.sample_limit = max_iterations;
  sim_args->bai_options.sample_minimum = min_play_iterations;
  if (scond > 100 || threshold == BAI_THRESHOLD_NONE) {
    sim_args->bai_options.threshold = BAI_THRESHOLD_NONE;
    // Unread while the threshold is NONE (see BAI_DEFAULT_DELTA), but set
    // so no field is left to whatever the caller's storage happened to hold.
    sim_args->bai_options.delta = 1.0;
  } else {
    sim_args->bai_options.delta = 1.0 - (scond / 100.0);
    sim_args->bai_options.threshold = threshold;
  }
  sim_args->bai_options.time_limit_seconds = time_limit_seconds;
  // Callers whose sims may run past the limit set it after.
  sim_args->bai_options.overrun = (BAIOverrunOptions){0};
  sim_args->bai_options.sampling_rule = sampling_rule;
  sim_args->bai_options.num_threads = num_threads;
  sim_args->bai_options.cutoff = cutoff;
  // The defaults; callers with settings of their own set them after.
  sim_args->bai_options.prune_options = bai_prune_options_default();
  // This will be overwritten in autoplay
  sim_args->bai_options.parent_worker_thread_index = 0;
  sim_args->bai_options.arm_avoid_prune = NULL;
  sim_args->bai_options.num_arm_avoid_prune = 0;
  sim_args->bai_options.draws_per_sample = 1;
  // Pure win% (no spread contribution) is (1.0, 0.0, 100.0).
  sim_args->utility_w_winpct = utility_w_winpct;
  sim_args->utility_w_spread = utility_w_spread;
  sim_args->utility_spread_scale = utility_spread_scale;
  sim_args->use_margin_forecast = use_margin_forecast;
  sim_args->bag_cycle = false;
  sim_args->belief_sim = NULL;
  sim_args->belief_record = NULL;
  sim_args->belief_report = NULL;
  sim_args->inference_holds_known_opp_rack = false;
  sim_args->time_limit_includes_inference = false;
  sim_args->use_census_rollout = false;
  lamc_args_set_defaults(&sim_args->lamc_args);
  rlamc_args_set_defaults(&sim_args->rlamc_args);
  sim_args->finish_endgame = false;
  sim_args->census_rollout_auto = false;
  sim_args->census_rollout_sims_at_once = 1;
  sim_args->added_play_indices = NULL;
  sim_args->num_added_plays = 0;
  sim_args->num_new_added_plays = 0;
  sim_args->candidate_adjustments = NULL;
  sim_args->num_candidate_adjustments = 0;
  sim_args->expected_rollouts = 0;
  // Start fresh, not resuming a prior SimResults. Only the TUI's analysis-
  // resume path sets this true; every other caller fills SimArgs through
  // here, so leaving it uninitialized let stack garbage spuriously trigger
  // a resume — skipping sim_results_reset and accumulating samples, which
  // made multi-threaded sims non-reproducible vs single-threaded.
  sim_args->resume_results = false;
  sim_args->pat_rollout_disabled = false;
  sim_args->pat_rollout_disabled_classes_mask = 0;
  sim_args->pat_rollout_exact = false;
}

// Blend rollout win% and (sigmoid-normalized) spread into a single BAI
// sample value:
//
//   spread_sigmoid = 1 / (1 + exp(-spread_pts / spread_scale))   in (0, 1)
//   utility = (w_winpct * wpct + w_spread * spread_sigmoid)
//             / (w_winpct + w_spread)                            in [0, 1]
//
// spread_scale is the logistic's scale parameter: slope at spread=0 is
// 1/(4*spread_scale), and at spread = +/-scale the sigmoid is ~0.731/~0.269.
// The blend stays bounded in [0, 1] so BAI's sub-Gaussian threshold
// assumptions remain valid regardless of weight magnitudes.
//
// When w_spread == 0 the function returns wpct exactly with no FP
// arithmetic, so the default configuration is bit-identical to the
// pre-change behavior.
static inline double sim_utility_blend(double wpct, Equity spread,
                                       double w_winpct, double w_spread,
                                       double spread_scale) {
  if (w_spread == 0.0) {
    return wpct;
  }
  // Sign-branched sigmoid so exp() always takes a non-positive argument
  // and can underflow harmlessly to 0 instead of overflowing to +inf.
  const double scaled_spread = equity_to_double(spread) / spread_scale;
  double spread_sigmoid;
  if (scaled_spread >= 0.0) {
    spread_sigmoid = 1.0 / (1.0 + exp(-scaled_spread));
  } else {
    const double exp_scaled_spread = exp(scaled_spread);
    spread_sigmoid = exp_scaled_spread / (1.0 + exp_scaled_spread);
  }
  // Normalize weights before multiplying so the individual products
  // can't underflow before the division would otherwise cancel them.
  const double total_weight = w_winpct + w_spread;
  const double norm_winpct = w_winpct / total_weight;
  const double norm_spread = w_spread / total_weight;
  return norm_winpct * wpct + norm_spread * spread_sigmoid;
}

#endif