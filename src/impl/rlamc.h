#ifndef RLAMC_H
#define RLAMC_H

#include "../ent/best_move_carry.h"
#include "../ent/cross_set_cache.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/rlamc_args.h"
#include "../ent/win_pct.h"
#include "../util/io_util.h"
#include "census_rollout.h"
#include <stdbool.h>
#include <stdint.h>

// Recursive rollouts: a rollout policy that chooses a ply's play by a small
// search instead of by static equity alone (see rlamc_args.h and
// docs/lamc-plan.md, Phase 2).
//
// A search works on a copy of the rollout's game, so the rollout's own
// backups and board-undo record are never touched. Each recursive rollout:
//   1. draws the other player's rack again, from the tiles the player on turn
//      cannot see (the bag and that rack), with the bag shuffled by the
//      sample's seed. Every candidate's j-th rollout uses the same seed, so
//      candidates are compared on common random numbers;
//   2. plays the candidate, then horizon_plies plies: top static equity
//      plays, or, at the plies a deeper level searches (RlamcArgs.levels,
//      -rlamcdepth), plays chosen by a search of that level, on its own
//      worker and its own copy of the game;
//   3. with -sfinish and -rlamcfinish and the bag empty, plays on to the end
//      of the game by static equity;
//   4. scores the result for the player on turn: an ended game by its result
//      and final spread, as the sim does; otherwise the win percentage table
//      at the spread plus the last two plays' leaves, blended with the
//      spread alone by the sim's utility weights, as the sim scores its own
//      rollouts (without -smarginforecast, which depth 1 does not apply).

typedef struct RlamcWorker RlamcWorker;

// A worker for one thread's rollouts of games like game. The worker's copy
// shares cross_set_cache, which must be the thread's own.
RlamcWorker *rlamc_worker_create(const Game *game,
                                 CrossSetCache *cross_set_cache);
void rlamc_worker_destroy(RlamcWorker *worker);
// Starts a sim with seed sim_seed: empties the worker's cache.
void rlamc_worker_reset(RlamcWorker *worker, uint64_t sim_seed);
// The census that steers the sim's rollouts, or NULL, and the rollout ply of
// the replies the next search plays: its recursive rollouts' plays are then
// found with the census's help.
void rlamc_worker_set_census(RlamcWorker *worker,
                             CensusRolloutWorker *census_worker,
                             const CensusRollout *census, int reply_ply);

// How a recursive rollout is scored: the sim's own settings.
typedef struct RlamcEval {
  const WinPct *win_pcts;
  double utility_w_winpct;
  double utility_w_spread;
  double utility_spread_scale;
  // SimArgs.finish_endgame: recursive rollouts finish games as the sim's
  // rollouts do.
  bool finish_endgame;
} RlamcEval;

// Whether a search of level chooses the play at ply (of the rollout of the
// level above it).
static inline bool rlamc_level_applies(const RlamcSettings *level,
                                       const int ply) {
  return ply >= 0 && ply <= level->last_ply;
}

// Whether the sim's rollout chooses its play at ply by a recursive search.
static inline bool rlamc_applies(const RlamcArgs *args, const int ply) {
  return args->enabled && rlamc_level_applies(&args->levels[0], ply);
}

// Whether the sim's rollout chooses its play at ply, with bag tiles in the
// bag, by a recursive search: at the first level's plies (-rlamcplies), and at
// every ply once the bag holds RLAMC_LOW_BAG tiles or fewer.
static inline bool rlamc_applies_at(const RlamcArgs *args, const int ply,
                                    const int bag) {
  if (bag <= RLAMC_LOW_BAG) {
    return args->enabled;
  }
  return rlamc_applies(args, ply);
}

// The play the player on turn in game makes by a recursive search. game is left
// unchanged. The play stays valid until the worker's next search.
const Move *rlamc_choose_move(RlamcWorker *worker, const RlamcArgs *args,
                              const RlamcEval *eval, const Game *game,
                              uint64_t seed, BestMoveCarry *carry);

// With the first level's pre_endgame and 1 to RLAMC_PEG_BAG tiles in the bag,
// the play of the player on turn in game by the pre-endgame rule (see
// RlamcSettings), which the sim's rollouts play in place of their searched or
// static play at ply 0, the reply to the candidate; otherwise NULL. ply is the
// rollout's ply, -1 outside a rollout, where the rule always applies. game is
// left unchanged. The play stays valid until the worker's next pre-endgame
// play.
const Move *rlamc_pre_endgame_play(RlamcWorker *worker, const RlamcArgs *args,
                                   const RlamcEval *eval, const Game *game,
                                   int ply);

// The pre-endgame rule's value of candidate, a play of the player on turn in
// game with 1 to RLAMC_PEG_BAG tiles in the bag: its mean win% for that
// player over every way the tiles it can't see could lie, each played out
// (see RlamcSettings.pre_endgame). game is left unchanged.
double rlamc_pre_endgame_value(RlamcWorker *worker, const RlamcEval *eval,
                               const Game *game, const Move *candidate);

// Totals over every recursive search since the last reset, for experiments.
typedef struct RlamcTotals {
  uint64_t searches;
  // The searches of a level below the first.
  uint64_t inner_searches;
  uint64_t samples;
  uint64_t candidates;
  // Searches whose play was not the top play by static equity.
  uint64_t switched;
  // Searches answered by the decision cache.
  uint64_t decision_hits;
  // Finishes from an empty bag (see SimArgs.finish_endgame), and those found
  // in a worker's finish cache.
  uint64_t finishes;
  uint64_t finish_hits;
  // Rollouts whose bag is empty after the candidate and whose plays left are
  // all static, and those found in a worker's rollout cache.
  uint64_t static_rollouts;
  uint64_t rollout_hits;
} RlamcTotals;

void rlamc_totals_reset(void);
RlamcTotals rlamc_get_totals(void);

// Research (lab/eqnet), SimArgs.rerank_prior: whether the worker's LAMC
// searches (and those of its deeper levels) read, for a play's static equity,
// static equity plus the correction of the rerank net of the player on turn
// (eqnet_rerank.h), wherever that player has a rerank net and the rerank
// would act (more than RACK_SIZE tiles in the bag): in the surrogate's prior
// mean, in the order plays are visited for upper confidence bounds, and for
// the first pool's best plays. Every play of the search but a pass is
// corrected, or, with the environment variable MAGPIE_RLAMC_PRIOR_TOP set to
// a number above 0, only that many of the best by static equity. Off for a
// new worker. The top-k search (-rlamcsearch topk) does not read it.
void rlamc_worker_set_rerank_prior(RlamcWorker *worker, bool rerank_prior);

// Totals over every LAMC search with rerank_prior on since the process
// started (rlamc_totals_reset leaves them).
typedef struct RlamcPriorTotals {
  // Searches with the switch on, and of those: the ones whose plays were
  // corrected, the ones whose player on turn had no rerank net on the
  // worker's copy of the game, and the ones the rerank's bag gate left
  // static.
  uint64_t searches;
  uint64_t corrected_searches;
  uint64_t no_net_searches;
  uint64_t gated_searches;
  // Plays corrected and the sum of their corrections' absolute values in
  // points; the same over the plays the searches evaluated.
  uint64_t plays;
  double abs_sum;
  uint64_t evaluated_plays;
  double evaluated_abs_sum;
  // Corrected searches whose best play by corrected equity is not static's
  // best, and whose first pool's best plays are not static's best.
  uint64_t top_changed;
  uint64_t seeds_changed;
  // Corrected searches that chose by the surrogate, and those of them whose
  // choice differs from the surrogate's with the static prior refit to the
  // same rollouts of the same plays (so not counting what the correction
  // changed in which plays were evaluated).
  uint64_t choices_compared;
  uint64_t choices_changed;
} RlamcPriorTotals;

RlamcPriorTotals rlamc_get_prior_totals(void);

// For tests: the state of the worker's last LAMC search, after its
// last fit. Its plays, numbered as the search numbers them, best by static
// equity first; the plays it evaluated, in the order it first sampled them;
// a play's rollouts (their count, sum and sum of squares); an evaluated
// play's noise variance in the fit; the surrogate's posterior mean and
// variance at a play (variance may be NULL); the play embedding the search
// used, with its number of columns; and the prior mean of the surrogate, a
// line in the search's static equity (standardized over its plays), with a
// play's static equity on that scale.
const MoveList *rlamc_get_plays(const RlamcWorker *worker);
// For tests, after a top-k search (-rlamcsearch topk): the mean utility of its
// candidate cand_idx, the candidates best by static equity first.
double rlamc_get_candidate_mean(const RlamcWorker *worker, int cand_idx);
int rlamc_get_num_evaluated(const RlamcWorker *worker);
int rlamc_get_evaluated(const RlamcWorker *worker, int eval_idx);
void rlamc_get_play_samples(const RlamcWorker *worker, int play_idx, int *count,
                            double *sum, double *squares);
double rlamc_get_noise(const RlamcWorker *worker, int eval_idx);
void rlamc_get_posterior(RlamcWorker *worker, int play_idx, double *mean,
                         double *variance);
int rlamc_get_num_columns(const RlamcWorker *worker);
const double *rlamc_get_embedding_row(const RlamcWorker *worker, int play_idx);
void rlamc_get_prior_line(const RlamcWorker *worker, double *intercept,
                          double *slope);
double rlamc_get_static_equity(const RlamcWorker *worker, int play_idx);

#endif
