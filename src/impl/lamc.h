#ifndef LAMC_H
#define LAMC_H

#include "../ent/lamc_args.h"
#include "../ent/move.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include "random_variable.h"
#include <stdbool.h>
#include <stdint.h>

// Locally Adaptive Monte Carlo: chooses the plays a sim simulates by searching
// all of the position's plays instead of taking the top ones by static
// equity. See docs/lamc-plan.md.
//
// Every play is embedded in a feature space (play_feature_registry.h). A
// first pool, the top -lamcseed plays by static equity and plays spread over
// that space by farthest-point sampling, gets a few rollouts each; a Gaussian
// process (gp.h) fit to their utilities (the sim's: win% blended with spread)
// predicts the rest; the best plays by its prediction are kept, and the
// others are replaced by plays the prediction favors. When the rounds end,
// refinement (-lamcrefine, on by default) spends the rest of the search's
// share on the plays nearest the cut for the candidates. The candidates are
// the top -lamcfinalstatic plays by static equity, then the best by
// prediction, simulated as usual with what is left of the budget.

typedef struct LamcCtx LamcCtx;

LamcCtx *lamc_ctx_create(void);
void lamc_ctx_destroy(LamcCtx *ctx);

// The steps lamc_choose_candidates takes, for tests that replay recorded
// samples instead of rolling out.

// Generates the plays of sim_args' position, at most -lamcuniverse, best by
// static equity first, and the pass, last, and embeds them. Returns how many
// there are.
int lamc_build(LamcCtx *ctx, const SimArgs *sim_args);
const MoveList *lamc_get_universe(const LamcCtx *ctx);

typedef struct LamcSearchLimits {
  // UINT64_MAX for none.
  uint64_t rollout_budget;
  // 0 for none.
  double time_budget_seconds;
  int num_threads;
  int parent_worker_thread_index;
  ThreadControl *thread_control;
  // The candidates the search will choose (see LamcArgs.refine); 0 for no
  // refinement.
  int num_finalists;
  // Whether the thread's movegen budget is the search's own share, which then
  // bounds it.
  bool has_movegen_share;
} LamcSearchLimits;

// Searches the built plays, sampling base_rvs, whose arm k is the built play
// k, a pool at a time. Returns the rounds it ran.
int lamc_search(LamcCtx *ctx, const LamcArgs *args, RandomVariables *base_rvs,
                const LamcSearchLimits *limits);
int lamc_get_num_evaluated(const LamcCtx *ctx);
// The built play (its index) at the rank-th best surrogate mean of the
// evaluated plays.
int lamc_get_ranked_play(const LamcCtx *ctx, int rank);
// Chooses up to count candidates after a search: the args' number of top
// plays by static equity, then the best by the surrogate's mean among all
// plays. Returns how many it chose.
int lamc_select_candidates(LamcCtx *ctx, const LamcArgs *args, int count);
// The cut refinement aims at: the selection score of the last of count
// candidates chosen by score, so the places reserved whatever their score
// are left out. False if there is none: the candidates take every play, or
// the reserved places take them all.
bool lamc_get_refine_cut(LamcCtx *ctx, const LamcArgs *args, int count,
                         double *cut);
// The slope of the surrogate's prior mean in standardized static equity.
double lamc_get_prior_slope(const LamcCtx *ctx);
// The surrogate's mean at the built play play_idx after a search.
double lamc_get_predicted_mean(LamcCtx *ctx, int play_idx);
// The surrogate's variance at the built play play_idx after a search.
double lamc_get_predicted_variance(LamcCtx *ctx, int play_idx);
// The mean of the samples the last search took of the built play play_idx,
// or 0 if it took none.
double lamc_get_play_mean(const LamcCtx *ctx, int play_idx);
// The built play (its index) of the rank-th candidate.
int lamc_get_candidate(const LamcCtx *ctx, int rank);
// The samples the last search took of the built play play_idx.
uint64_t lamc_get_play_samples(const LamcCtx *ctx, int play_idx);
// The rollouts the last search took.
uint64_t lamc_get_search_rollouts(const LamcCtx *ctx);

// What one search did.
typedef struct LamcReport {
  // The plays the search considered, and its rounds.
  int num_universe;
  int num_rounds;
  uint64_t explore_rollouts;
  double explore_seconds;
  // The candidates it chose that are not among the plays a sim without LAMC
  // would simulate.
  int finalists_outside_static;
} LamcReport;

// Searches the position of sim_args, whose inference (if any) has already
// run, and returns its candidates, or NULL when the search does not apply:
// the position has no more plays than the sim would simulate anyway, or the
// places reserved for the top static plays (LamcArgs.static_finalists) are
// all the places it would hand on, as many as the sim simulates, or the
// time limit stopped the search before its first round. The
// candidates are at most baseline_plays plays, unless the LAMC args ask for
// another number, and stay valid until the next search with the same ctx.
// The search's rollouts and time are in the report.
const MoveList *lamc_choose_candidates(const SimArgs *sim_args, LamcCtx **ctx,
                                       int baseline_plays, LamcReport *report);

// The plays a search hands on to a sim that would simulate baseline_plays
// plays without it: num_finalists if set, else baseline_plays capped by
// max_finalists where that cap exceeds static_finalists.
int lamc_num_handed_on(const LamcArgs *args, int baseline_plays);

// For tests: the built play (its index) that the last search evaluated
// eval_idx-th, in the order it first sampled them; the play embedding's
// columns, and a built play's row in it.
int lamc_get_evaluated_play(const LamcCtx *ctx, int eval_idx);
int lamc_get_num_columns(const LamcCtx *ctx);
const double *lamc_get_embedding_row(const LamcCtx *ctx, int play_idx);
// For tests: the results the last search's samples went to, whose play k
// is the built play k.
const SimResults *lamc_get_search_results(const LamcCtx *ctx);

// Totals over every search since the last reset, for experiments: the
// searches, their rollouts, and how often the sim then chose a play outside
// the top baseline plays by static equity.
typedef struct LamcTotals {
  uint64_t searches;
  uint64_t rounds;
  uint64_t evaluated;
  uint64_t explore_rollouts;
  uint64_t explore_microseconds;
  uint64_t finalists_outside_static;
  uint64_t chosen_outside_static;
} LamcTotals;

// Records the sim's choice after a search: whether it is outside the top
// baseline_plays of the search's plays by static equity.
void lamc_note_choice(const LamcCtx *ctx, const Move *chosen,
                      int baseline_plays);
void lamc_totals_reset(void);
LamcTotals lamc_get_totals(void);

#endif
