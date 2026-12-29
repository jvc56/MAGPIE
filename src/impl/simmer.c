#include "simmer.h"

#include "../compat/ctime.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/inference_defs.h"
#include "../def/move_defs.h"
#include "../def/sim_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/bag.h"
#include "../ent/game.h"
#include "../ent/inference_args.h"
#include "../ent/inference_results.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/stats.h"
#include "../ent/thread_control.h"
#include "../str/rack_string.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "bai.h"
#include "belief_sim.h"
#include "census_rollout.h"
#include "inference.h"
#include "lamc.h"
#include "move_gen.h"
#include "rack_draw.h"
#include "random_variable.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

// After a LAMC search, the sim of its candidates draws from seeds this far
// from the search's, so that the plays the search favored for lucky draws do
// not get the same draws again.
#define SIM_LAMC_SEED_SALT 0x9E3779B97F4A7C15ULL
// The least time a sim of LAMC's candidates gets, in seconds.
#define SIM_LAMC_MIN_TIME_LEFT 0.01
// The least time a sim gets when what it builds first has taken the rest of its
// time limit, in seconds: it then stops at its minimum iterations.
#define SIM_MIN_TIME_LEFT_AFTER_BUILDS 0.001

// The sim context allows zero-alloc autoplay sims by maintaining the
// dynamically allocated sim structs in between sim calls. The following
// options are allowed to change in between sim calls:
// - move list
// - player on turn
// - spread
// - known opp rack
// - use inference
// - num plies
struct SimCtx {
  RandomVariables *rvs;
  InferenceCtx *inference_ctx;
  LamcCtx *lamc_ctx;
  // The plays simulated after the sim replaced its move list, with the plays
  // it protects from pruning, their indices in the sim's move list and their
  // indices there (see sim_protect_plays).
  MoveList *protected_plays;
  int *protected_sources;
  int *protected_indices;
  int protected_capacity;
  // The last sim's LAMC search, if it had one.
  bool searched;
  LamcReport lamc_report;
};

void sim_ctx_destroy(SimCtx *sim_ctx) {
  if (!sim_ctx) {
    return;
  }
  rvs_destroy(sim_ctx->rvs);
  inference_ctx_destroy(sim_ctx->inference_ctx);
  lamc_ctx_destroy(sim_ctx->lamc_ctx);
  move_list_destroy(sim_ctx->protected_plays);
  free(sim_ctx->protected_sources);
  free(sim_ctx->protected_indices);
  free(sim_ctx);
}

uint64_t sim_ctx_census_rollout_held_bytes(const SimCtx *sim_ctx) {
  if (sim_ctx == NULL || sim_ctx->rvs == NULL) {
    return 0;
  }
  return rv_sim_census_rollout_held_bytes(sim_ctx->rvs);
}

bool sim_ctx_has_rollout_wmp_view(const SimCtx *sim_ctx) {
  return sim_ctx != NULL && sim_ctx->rvs != NULL &&
         rv_sim_has_rollout_wmp_view(sim_ctx->rvs);
}

// A bag-cycled sample is a whole cycle of rollouts, but the sample limit
// (-iterations) and minimum (-minplayiterations) count rollouts. Converts them
// to this position's cycles, rounding up, so that every play gets at least one.
// Also tells BAI how many rollouts a cycle averages, so that its rounds hold
// about as many rollouts as a plain sim's.
static void sim_args_set_bag_cycle_bai_options(SimArgs *sim_args) {
  const uint64_t rotations =
      (uint64_t)rv_sim_bag_cycle_rotations(sim_args->game);
  const uint64_t limit = sim_args->bai_options.sample_limit;
  const uint64_t minimum = sim_args->bai_options.sample_minimum;
  uint64_t minimum_cycles =
      minimum / rotations + (minimum % rotations != 0 ? 1 : 0);
  if (minimum_cycles == 0) {
    minimum_cycles = 1;
  }
  sim_args->bai_options.sample_limit =
      limit / rotations + (limit % rotations != 0 ? 1 : 0);
  sim_args->bai_options.sample_minimum = minimum_cycles;
  sim_args->bai_options.draws_per_sample = rotations;
}

// Whether the sim's rollouts use PAT: on unless the rollout PAT settings
// leave it out, for either player that has PAT weights.
static bool sim_rollout_pat_is_on(const SimArgs *sim_args) {
  if (sim_args->pat_rollout_disabled) {
    return false;
  }
  for (int player_index = 0; player_index < 2; player_index++) {
    if (player_get_pat(game_get_player(sim_args->game, player_index)) != NULL) {
      return true;
    }
  }
  return false;
}

// Whether the sim's rollouts use a PAT the census cannot steer: the term
// static evaluation uses. Board-only PAT bounds each anchor's term for it
// (see MoveGenArgs.anchor_equity_caps).
static bool sim_rollout_pat_excludes_census(const SimArgs *sim_args) {
  return sim_args->pat_rollout_exact && sim_rollout_pat_is_on(sim_args);
}

// When the sim simulates plays other than original, its move list, as after
// a LAMC search: returns plays with every play of original that the sim
// protects, adding those plays lacks, and points bai_options' protection from
// pruning at their indices in the result. The protected plays are those
// bai_options protects from pruning (its arm_avoid_prune, indices into
// original) and those the user added (SimArgs.added_play_indices). Returns
// plays itself when nothing is protected.
static const MoveList *sim_protect_plays(SimArgs *sim_args, SimCtx *sim_ctx,
                                         const MoveList *original,
                                         const MoveList *plays) {
  const int max_protected =
      sim_args->bai_options.num_arm_avoid_prune + sim_args->num_added_plays;
  if (max_protected == 0) {
    return plays;
  }
  const int num_plays = move_list_get_count(plays);
  const int capacity = num_plays + max_protected;
  if (sim_ctx->protected_capacity < capacity) {
    move_list_destroy(sim_ctx->protected_plays);
    free(sim_ctx->protected_sources);
    free(sim_ctx->protected_indices);
    sim_ctx->protected_plays = move_list_create(capacity);
    sim_ctx->protected_sources = malloc_or_die(sizeof(int) * capacity);
    sim_ctx->protected_indices = malloc_or_die(sizeof(int) * capacity);
    sim_ctx->protected_capacity = capacity;
  }
  // Each protected play once: a play may be both added and protected.
  int *sources = sim_ctx->protected_sources;
  int num_protected = 0;
  for (int avoid_idx = 0; avoid_idx < sim_args->bai_options.num_arm_avoid_prune;
       avoid_idx++) {
    sources[num_protected++] = sim_args->bai_options.arm_avoid_prune[avoid_idx];
  }
  for (int added_idx = 0; added_idx < sim_args->num_added_plays; added_idx++) {
    const int source = sim_args->added_play_indices[added_idx];
    bool repeated = false;
    for (int source_idx = 0; source_idx < num_protected && !repeated;
         source_idx++) {
      repeated = sources[source_idx] == source;
    }
    if (!repeated) {
      sources[num_protected++] = source;
    }
  }
  MoveList *protected_plays = sim_ctx->protected_plays;
  move_list_reset(protected_plays);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    move_list_add_move(protected_plays, move_list_get_move(plays, play_idx));
  }
  for (int protected_idx = 0; protected_idx < num_protected; protected_idx++) {
    const Move *protected_play =
        move_list_get_move(original, sources[protected_idx]);
    bool present = false;
    for (int play_idx = 0; play_idx < num_plays && !present; play_idx++) {
      present =
          compare_moves_without_equity(
              protected_play, move_list_get_move(plays, play_idx), true) == -1;
    }
    if (!present) {
      move_list_add_move(protected_plays, protected_play);
    }
  }
  move_list_sort_moves(protected_plays);
  move_list_set_rack(protected_plays, move_list_get_rack(plays));
  const int num_result = move_list_get_count(protected_plays);
  for (int protected_idx = 0; protected_idx < num_protected; protected_idx++) {
    const Move *protected_play =
        move_list_get_move(original, sources[protected_idx]);
    for (int play_idx = 0; play_idx < num_result; play_idx++) {
      if (compare_moves_without_equity(
              protected_play, move_list_get_move(protected_plays, play_idx),
              true) == -1) {
        sim_ctx->protected_indices[protected_idx] = play_idx;
        break;
      }
    }
  }
  sim_args->bai_options.arm_avoid_prune = sim_ctx->protected_indices;
  sim_args->bai_options.num_arm_avoid_prune = num_protected;
  return protected_plays;
}

// Marks the simmed plays sim_args adjusts (a challenge bonus, or challenged
// off), each found by its move; a play the sim doesn't hold is left out.
static void sim_apply_candidate_adjustments(const SimArgs *sim_args,
                                            const SimResults *sim_results) {
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  for (int adjustment_idx = 0;
       adjustment_idx < sim_args->num_candidate_adjustments; adjustment_idx++) {
    const SimCandidateAdjustment *adjustment =
        &sim_args->candidate_adjustments[adjustment_idx];
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      SimmedPlay *simmed_play =
          sim_results_get_simmed_play(sim_results, play_idx);
      if (compare_moves_without_equity(&adjustment->move,
                                       simmed_play_get_move(simmed_play),
                                       true) == -1) {
        simmed_play_set_adjustment(simmed_play, adjustment->score_bonus,
                                   adjustment->challenged_off);
        break;
      }
    }
  }
}

// Whether rack is empty or NULL, or holds no more of any tile than within.
static bool simmer_rack_is_within(const Rack *rack, const Rack *within) {
  if (rack == NULL) {
    return true;
  }
  const int dist_size = rack_get_dist_size(rack);
  for (int ml = 0; ml < dist_size; ml++) {
    if (rack_get_letter(rack, ml) > rack_get_letter(within, ml)) {
      return false;
    }
  }
  return true;
}

void simulate(SimArgs *sim_args, SimCtx **sim_ctx, SimResults *sim_results,
              ErrorStack *error_stack) {
  if (!sim_args->move_list || move_list_get_count(sim_args->move_list) == 0) {
    error_stack_push(error_stack, ERROR_STATUS_SIM_NO_MOVES,
                     string_duplicate("cannot simulate without moves, use the "
                                      "'generate' command to generate moves"));
    return;
  }
  if (game_get_game_end_reason(sim_args->game) != GAME_END_REASON_NONE) {
    error_stack_push(
        error_stack, ERROR_STATUS_SIM_GAME_OVER,
        string_duplicate("cannot simulate when the game is already over"));
    return;
  }

  const Rack *known_opp_rack = sim_args->known_opp_rack;
  if (known_opp_rack && !rack_is_empty(known_opp_rack)) {
    const int player_off_turn_index =
        1 - game_get_player_on_turn_index(sim_args->game);
    if (!rack_is_drawable(sim_args->game, player_off_turn_index,
                          known_opp_rack)) {
      const LetterDistribution *ld = game_get_ld(sim_args->game);
      StringBuilder *sb = string_builder_create();
      string_builder_add_string(sb, "opponent rack '");
      string_builder_add_rack(sb, known_opp_rack, ld, false);
      string_builder_add_string(sb, "' is not available in the bag");
      char *err_msg = string_builder_dump_and_destroy(sb, NULL);
      error_stack_push(error_stack, ERROR_STATUS_SIM_OPP_RACK_NOT_IN_BAG,
                       err_msg);
      return;
    }
  }

  // The census rollout's equities leave out PAT's term, so the two do not
  // mix: a sim steered by the census plays its rollouts without PAT. Auto
  // considers the census only for a sim whose rollouts go without PAT or
  // with board-only PAT, from a
  // bag with tiles (the census serves no generation from an empty bag), when
  // it fits in memory; the simmer then builds it if the sim's rollouts pay
  // for it (see census_rollout_prepare_if_it_pays).
  if (sim_args->census_rollout_auto) {
    const uint64_t held_bytes = sim_ctx_census_rollout_held_bytes(*sim_ctx);
    sim_args->use_census_rollout =
        !sim_rollout_pat_excludes_census(sim_args) &&
        !bag_is_empty(game_get_bag(sim_args->game)) &&
        census_rollout_auto_fits(sim_args->game, sim_args->num_threads,
                                 move_list_get_count(sim_args->move_list),
                                 held_bytes,
                                 sim_args->census_rollout_sims_at_once);
  } else if (sim_args->use_census_rollout &&
             !census_rollout_supports(sim_args->game)) {
    // The census reads the first player's words and leaves, so steering a game
    // whose players do not share them would change its moves.
    sim_args->use_census_rollout = false;
  }
  if (sim_args->use_census_rollout &&
      sim_rollout_pat_excludes_census(sim_args)) {
    error_stack_push(
        error_stack, ERROR_STATUS_SIM_CENSUS_WITH_PAT,
        string_duplicate("cannot steer rollouts with the census while their "
                         "PAT is not board-only: set patrolloutfast to true, "
                         "patrollout to false, or scensus to false"));
    return;
  }

  if (*sim_ctx == NULL) {
    *sim_ctx = malloc_or_die(sizeof(SimCtx));
    (*sim_ctx)->rvs = NULL;
    (*sim_ctx)->inference_ctx = NULL;
    (*sim_ctx)->lamc_ctx = NULL;
    (*sim_ctx)->protected_plays = NULL;
    (*sim_ctx)->protected_sources = NULL;
    (*sim_ctx)->protected_indices = NULL;
    (*sim_ctx)->protected_capacity = 0;
  }
  (*sim_ctx)->searched = false;

  // With -tliminfer, the inference spends the time limit first; the sim
  // gets what is left, and at least a moment (D47).
  const double limit_before_inference =
      sim_args->bai_options.time_limit_seconds;
  uint64_t num_infer_leaves = 0;
  if (sim_args->use_inference) {
    // A stop during or just after inference (or before a sim drawing from one
    // inferred earlier starts) returns before the sim resets its results,
    // which must not then still hold the last sim's. A resumed sim keeps the
    // results it resumes.
    if (!sim_args->resume_results) {
      sim_results_clear(sim_results);
      if (sim_args->list_plays_during_inference &&
          !sim_args->use_precomputed_inference) {
        sim_results_reset(sim_args->move_list, sim_results, sim_args->num_plies,
                          sim_args->seed, sim_args->use_heat_map,
                          move_list_get_rack(sim_args->move_list),
                          sim_args->known_opp_rack);
      }
    }
    if (!sim_args->use_precomputed_inference) {
      Timer inference_timer;
      ctimer_start(&inference_timer);
      // The belief networks infer the move where they can: a tile placement
      // or an exchange, in a game whose moves the inference has.
      // Tiles the opponent holds from a phony taken off: when the sim's
      // known opponent tiles are among them, the belief is conditioned on
      // their keeping them, and the sim draws its racks from it.
      const InferenceArgs *inference_args = &sim_args->inference_args;
      const Rack *phony_tiles = player_get_known_rack_from_phonies(
          game_get_player(sim_args->game,
                          1 - game_get_player_on_turn_index(sim_args->game)));
      const Rack *known_kept =
          phony_tiles != NULL && !rack_is_empty(phony_tiles) &&
                  simmer_rack_is_within(sim_args->known_opp_rack, phony_tiles)
              ? phony_tiles
              : NULL;
      sim_args->inference_holds_known_opp_rack = false;
      bool belief_used = false;
      if (sim_args->belief_sim != NULL && inference_args->use_game_history &&
          rack_is_empty(inference_args->target_known_rack)) {
        belief_used = belief_sim_infer(
            sim_args->belief_sim, inference_args->game_history, sim_args->game,
            known_kept, sim_args->num_threads, sim_args->seed,
            inference_args->leave_list_capacity, sim_args->inference_results,
            sim_args->belief_report);
        sim_args->inference_holds_known_opp_rack =
            belief_used && known_kept != NULL;
      } else if (sim_args->belief_sim != NULL &&
                 sim_args->belief_record != NULL) {
        belief_used = belief_sim_infer_record(
            sim_args->belief_sim, sim_args->belief_record, inference_args->game,
            sim_args->game, sim_args->num_threads, sim_args->seed,
            inference_args->leave_list_capacity, sim_args->inference_results,
            sim_args->belief_report);
      }
      if (!belief_used) {
        // With no tiles left in the bag the opponent holds every unseen one,
        // whichever of them they kept, so the rollouts are the same however
        // well that is inferred, and steering, most of a late inference's
        // work, is left out.
        InferenceArgs unsteered_args = *inference_args;
        if (game_get_real_bag_size(sim_args->game) == 0) {
          unsteered_args.steer_racks = 0;
        }
        infer(&unsteered_args, &((*sim_ctx)->inference_ctx),
              sim_args->inference_results, error_stack);
      }
      inference_results_set_elapsed_seconds(
          sim_args->inference_results,
          ctimer_elapsed_seconds(&inference_timer));
    }
    if (!error_stack_is_empty(error_stack) ||
        thread_control_get_status(sim_args->thread_control) !=
            THREAD_CONTROL_STATUS_STARTED) {
      return;
    }
    num_infer_leaves =
        stat_get_num_unique_samples(inference_results_get_equity_values(
            sim_args->inference_results, INFERENCE_TYPE_LEAVE));
    if (sim_args->time_limit_includes_inference && limit_before_inference > 0 &&
        !sim_args->use_precomputed_inference) {
      const double time_left =
          limit_before_inference -
          inference_results_get_elapsed_seconds(sim_args->inference_results);
      sim_args->bai_options.time_limit_seconds =
          time_left > SIM_LAMC_MIN_TIME_LEFT ? time_left
                                             : SIM_LAMC_MIN_TIME_LEFT;
    }
  }

  // The LAMC gate counts the real bag: the bag object also holds the
  // opponent's rack when it is unknown, as at the command line.
  const int root_bag = game_get_real_bag_size(sim_args->game);

  // A LAMC search picks the plays to simulate, from every play in the
  // position, and leaves the sim what is left of its rollouts and time.
  const MoveList *original_move_list = sim_args->move_list;
  const uint64_t original_seed = sim_args->seed;
  const uint64_t original_lamc_sample_limit =
      sim_args->bai_options.sample_limit;
  const double original_time_limit = sim_args->bai_options.time_limit_seconds;
  int *original_arm_avoid_prune = sim_args->bai_options.arm_avoid_prune;
  const int original_num_arm_avoid_prune =
      sim_args->bai_options.num_arm_avoid_prune;
  const int baseline_plays =
      move_list_get_count(original_move_list) - sim_args->num_new_added_plays;
  bool searched = false;
  if (sim_args->lamc_args.enabled && root_bag > 0 &&
      root_bag <= sim_args->lamc_args.max_bag) {
    LamcReport lamc_report;
    // The search hands on as many plays as the sim would simulate, besides
    // the plays the user added, which come on top (sim_protect_plays).
    const MoveList *candidates = lamc_choose_candidates(
        sim_args, &(*sim_ctx)->lamc_ctx, baseline_plays, &lamc_report);
    if (candidates != NULL) {
      searched = true;
      (*sim_ctx)->searched = true;
      (*sim_ctx)->lamc_report = lamc_report;
      sim_args->move_list =
          sim_protect_plays(sim_args, *sim_ctx, original_move_list, candidates);
      sim_args->seed = original_seed ^ SIM_LAMC_SEED_SALT;
      const uint64_t minimum_left =
          (uint64_t)move_list_get_count(sim_args->move_list) *
          sim_args->bai_options.sample_minimum;
      sim_args->bai_options.sample_limit =
          original_lamc_sample_limit >
                  lamc_report.explore_rollouts + minimum_left
              ? original_lamc_sample_limit - lamc_report.explore_rollouts
              : minimum_left;
      if (original_time_limit > 0) {
        const double time_left =
            original_time_limit - lamc_report.explore_seconds;
        sim_args->bai_options.time_limit_seconds =
            time_left > SIM_LAMC_MIN_TIME_LEFT ? time_left
                                               : SIM_LAMC_MIN_TIME_LEFT;
      }
    }
  }

  // If the bag is empty, set sample_limit to the number of moves and
  // sample_minimum to 1 for endgame simulations. These are set after inference,
  // which can return early, so that the reset below always undoes them.
  const uint64_t original_sample_limit = sim_args->bai_options.sample_limit;
  const uint64_t original_sample_minimum = sim_args->bai_options.sample_minimum;
  const uint64_t original_draws_per_sample =
      sim_args->bai_options.draws_per_sample;
  const int original_num_plies = sim_args->num_plies;
  if (bag_is_empty(game_get_bag(sim_args->game))) {
    sim_args->bai_options.sample_limit =
        move_list_get_count(sim_args->move_list);
    sim_args->bai_options.sample_minimum = 1;
    sim_args->num_plies = MAX_PLIES;
  } else if (sim_args->bag_cycle) {
    sim_args_set_bag_cycle_bai_options(sim_args);
  }

  // On resume the existing results already carry the rack / known
  // opponent rack they were built with: they keep them, not the (possibly
  // reconstructed) move list's view. The random variables' reset sets them
  // before it resets the plays and builds any census, so that the leaves of
  // the plays shown while it does are this rack's; the inference's leaves
  // go in before it for the same reason.
  if (!sim_args->resume_results) {
    sim_results_set_num_infer_leaves(sim_results, num_infer_leaves);
  }
  RandomVariablesArgs rv_sim_args = {
      .type = RANDOM_VARIABLES_SIMMED_PLAYS,
      .sim_args = sim_args,
      .sim_results = sim_results,
      .results_rack = sim_args->resume_results
                          ? NULL
                          : move_list_get_rack(sim_args->move_list),
      .results_known_opp_rack = sim_args->known_opp_rack,
  };

  // What the simmer builds before its first rollout, the census most of all,
  // comes out of the sim's time limit.
  Timer build_timer;
  ctimer_start(&build_timer);
  if ((*sim_ctx)->rvs) {
    rvs_reset((*sim_ctx)->rvs, &rv_sim_args);
  } else {
    (*sim_ctx)->rvs = rvs_create(&rv_sim_args);
  }
  if (original_time_limit > 0) {
    const double time_left = sim_args->bai_options.time_limit_seconds -
                             ctimer_elapsed_seconds(&build_timer);
    sim_args->bai_options.time_limit_seconds =
        time_left > SIM_MIN_TIME_LEFT_AFTER_BUILDS
            ? time_left
            : SIM_MIN_TIME_LEFT_AFTER_BUILDS;
  }
  sim_apply_candidate_adjustments(sim_args, sim_results);

  sim_results_set_is_exact(sim_results,
                           bag_is_empty(game_get_bag(sim_args->game)));
  sim_results_set_cutoff(sim_results, sim_args->bai_options.cutoff);
  sim_results_set_utility_w_spread(sim_results, sim_args->utility_w_spread);

  bai(&sim_args->bai_options, (*sim_ctx)->rvs, sim_args->thread_control, NULL,
      sim_results_get_bai_result(sim_results));

  // The results may rank another play first than the one the sim stopped with:
  // plays that all but surely win are ranked by equity, and plays protected
  // from pruning were sampled since.
  sim_results_set_play_is_close_to_best(
      sim_results, sim_results_get_best_move_index(sim_results), false);

  // Reset the sim args to their original values in case they were modified for
  // endgame or bag-cycled sims
  sim_args->bai_options.sample_limit = original_sample_limit;
  sim_args->bai_options.sample_minimum = original_sample_minimum;
  sim_args->bai_options.draws_per_sample = original_draws_per_sample;
  sim_args->num_plies = original_num_plies;
  sim_args->bai_options.time_limit_seconds = original_time_limit;
  if (searched) {
    lamc_note_choice((*sim_ctx)->lamc_ctx,
                     sim_results_get_best_move(sim_results), baseline_plays);
    sim_args->move_list = original_move_list;
    sim_args->bai_options.arm_avoid_prune = original_arm_avoid_prune;
    sim_args->bai_options.num_arm_avoid_prune = original_num_arm_avoid_prune;
    sim_args->seed = original_seed;
    sim_args->bai_options.sample_limit = original_lamc_sample_limit;
  }
  sim_args->bai_options.time_limit_seconds = limit_before_inference;
}

void simulate_without_ctx(SimArgs *sim_args, SimResults *sim_results,
                          ErrorStack *error_stack) {
  SimCtx *ctx = NULL;
  simulate(sim_args, &ctx, sim_results, error_stack);
  sim_ctx_destroy(ctx);
}

// The move_list and sim_args->move_list are expected to be the same pointer,
// but they are passed in separately because this function needs to generate
// moves on a nonconst MoveList pointer but the SimArgs MoveList pointer is
// const.
//
// Sets *simulated to whether a simulation ran. A position with one legal play
// (a forced pass) is not simulated, and sim_results then still holds whatever
// the last simulation left in it, which describes another position.
//
// Leaves move_list best first by the player's sort type. Its first play, the
// top static play, is the play returned when no simulation ran, and when one
// was stopped before every play had a sample.
const LamcReport *sim_ctx_get_lamc_report(const SimCtx *sim_ctx) {
  return sim_ctx != NULL && sim_ctx->searched ? &sim_ctx->lamc_report : NULL;
}

const Move *get_top_simming_move(Game *game, MoveList *move_list,
                                 SimArgs *sim_args, SimCtx **sim_ctx,
                                 SimResults *sim_results, bool *simulated,
                                 ErrorStack *error_stack) {
  *simulated = false;
  // The candidates are the player's best plays by its own sort type, as a
  // static player's move is: a player sorted by score simulates the top plays
  // by score. Equity unless a player asks otherwise.
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = player_get_move_sort_type(
          game_get_player(game, game_get_player_on_turn_index(game))),
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  // Recording every play leaves the list a min-heap, whose first play is the
  // worst one kept. The list is put best first: its first play is then the
  // top static play, which stands in below for a simulation that could not
  // choose, and the simulation gives its plays their first samples from the
  // best static play down.
  move_list_sort_moves(move_list);

  if (move_list_get_count(move_list) == 1) {
    return move_list_get_move(move_list, 0);
  }

  simulate(sim_args, sim_ctx, sim_results, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  // A stop request cuts the simulation short, and one that lands during the
  // inference that precedes it returns before the simulation starts: the
  // results are then still the last simulation's, of another position, and
  // their best play may not even be on this rack. Playing it corrupted the
  // game (rack counts below zero); the caller is abandoning the run anyway,
  // so the top static play stands in, as for a turn with nothing to simulate.
  // The list is already best first, and no longer the heap a sort expects.
  if (thread_control_get_status(sim_args->thread_control) ==
      THREAD_CONTROL_STATUS_USER_INTERRUPT) {
    return move_list_get_move(move_list, 0);
  }
  *simulated = true;

  // A simulation that its time limit or the player's movegen budget stopped
  // before every play had a sample has not chosen among its plays (see
  // sim_results_all_plays_sampled), so the top static play stands in for it
  // too.
  if (!sim_results_all_plays_sampled(sim_results)) {
    return move_list_get_move(move_list, 0);
  }
  return sim_results_get_best_move(sim_results);
}
