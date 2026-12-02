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
//      plays, or, at the plies a deeper level names (RlamcArgs.levels),
//      plays chosen by a search of that level, on its own worker and its own
//      copy of the game;
//   3. with fin=1 and the bag empty, plays on to the end of the game by
//      static equity;
//   4. scores the result for the player on turn: an ended game by its result
//      and final spread, as the sim does; otherwise the win percentage table
//      at the spread plus the last two plays' leaves, blended with the
//      spread alone by the sim's utility weights, as the sim scores its own
//      rollouts (without -smarginforecast, which depth 1 does not apply).

// With RlamcLevel.share, a recursive rollout plays only the other player's
// reply (horizon_plies is 1, with no finish), and the search shares those
// replies between its candidates and between searches. A candidate's value
// splits into what depends on the rollout (its score, and the leave it keeps
// from the player's rack) and what depends only on the board it leaves: the
// other player's best replies to that board, from racks drawn from the tiles
// not on it. The replies are cached by the board, so every rollout whose player
// can make the same play shares them, however its rack differs. Each cached
// sample j draws its racks by priorities fixed for each tile and j, so that the
// boards of two candidates, whose unseen tiles differ by the few each one
// plays, get nearly the same racks: their comparison is on common random
// numbers. A cache entry is a function of its board and the sim's seed alone,
// so results do not depend on which thread fills it. A candidate that would
// empty the bag is valued by plain recursive rollouts instead: then the other
// player's rack is known to the player on turn.
//
// The racks drawn for a cached board come from every tile not on it, so the
// player on turn's own leave can appear in the other player's rack: an
// approximation that sharing between racks requires.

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
static inline bool rlamc_level_applies(const RlamcLevel *level, const int ply) {
  return ply <= RLAMC_MAX_PLY_INDEX && ((level->plies_mask >> ply) & 1U) != 0;
}

// Whether the sim's rollout chooses its play at ply by a recursive search.
static inline bool rlamc_applies(const RlamcArgs *args, const int ply) {
  return args->enabled && rlamc_level_applies(&args->levels[0], ply);
}

// Whether the sim's rollout chooses its play at ply, with bag tiles in the
// bag, by a recursive search: at the first level's plies while the bag holds
// more than its min_bag, and at every ply once it holds its low_bag or fewer.
static inline bool rlamc_applies_at(const RlamcArgs *args, const int ply,
                                    const int bag) {
  const RlamcLevel *level = &args->levels[0];
  if (bag <= level->low_bag) {
    return args->enabled;
  }
  return rlamc_applies(args, ply) && bag > level->min_bag;
}

// The play the player on turn in game makes by a recursive search. game is left
// unchanged. The play stays valid until the worker's next search.
const Move *rlamc_choose_move(RlamcWorker *worker, const RlamcArgs *args,
                              const RlamcEval *eval, const Game *game,
                              uint64_t seed, BestMoveCarry *carry);

// With the bag empty and the first level's endgame_candidates, the 2-ply
// greedy play of the player on turn in game (see RlamcLevel), which the sim's
// rollouts play in place of their static plays; otherwise NULL. The play
// stays valid until the worker's next endgame play.
const Move *rlamc_endgame_play(RlamcWorker *worker, const RlamcArgs *args,
                               Game *game);

// While the bag holds 1 to the first level's peg_bag tiles, the play of the
// player on turn in game by the pre-endgame rule (see RlamcLevel), which the
// sim's rollouts play in place of their searched and static plays at their
// ply ply (any ply below peg_plies; -1 outside a rollout); otherwise NULL.
// game is left unchanged. The play stays valid until the worker's next
// pre-endgame play.
const Move *rlamc_pre_endgame_play(RlamcWorker *worker, const RlamcArgs *args,
                                   const RlamcEval *eval, Game *game, int ply);

// The pre-endgame rule's value of candidate, a play of the player on turn in
// game with 1 to RLAMC_MAX_PEG_BAG tiles in the bag: its mean utility for
// that player over the ways the tiles it can't see could lie, each played
// out (see RlamcLevel.peg_bag). game is left unchanged.
double rlamc_pre_endgame_value(RlamcWorker *worker, const RlamcArgs *args,
                               const RlamcEval *eval, const Game *game,
                               const Move *candidate);

// Parses a recursive search spec into args: "off"; "on", which turns recursive
// rollouts on with the defaults (plies=0+1+2,lowbag=1,lamc=1,dcache=1,m=4,h=5,
// fin=1,ebm=1,ebpool=16; see RlamcArgs for where they come from); or levels
// separated by '/', each
// comma-separated key=value settings that change the defaults, which also turn
// recursive rollouts on. A level starts from the settings of the level before
// it. Keys:
//   plies   the recursive plies, joined by '+', for example 0 or 0+1
//   k       candidates            m       samples per candidate
//   h       static plies after the candidate in a recursive rollout
//   margin  points of static equity below the best a candidate may be
//   alloc   uniform or race       z       race_z
//   switch  switch_margin
//   share   1 to share recursive rollouts (see above), 0 not to; only for the
//           deepest level, and only a top-k search (lamc=0) reads it
//   dcache  1 to cache decisions (RlamcLevel.decision_cache), 0 not to
//   universe, seeds  RlamcLevel.universe and static_seeds (lamc=1 only):
//           the most plays searched (5,000 when 0) and the first pool's
//           plays taken by static equity
//   lamc    1 for a LAMC search over every play (RlamcLevel.lamc_search),
//           with pool, keep, rounds and beta, seeds and universe; 0 for the
//           top k plays by static equity (k, margin, alloc, z, share)
//   fin     0 for rollouts that skip the static finish from an empty bag,
//           1 (the default) for rollouts that play it (RlamcLevel.skip_finish)
//   ebm, ebpool  for a LAMC search, rollouts a play a round and pool size
//           at an empty bag, in place of m and pool (1 and 16 by default;
//           ebpool=32 looks wider at a higher cost); 0 keeps m and pool
//           (RlamcLevel.empty_bag_samples and empty_bag_pool_size)
// For example "plies=0+1/plies=0,lamc=0,k=3,m=2" runs a LAMC search at the
// sim's first two rollout plies, and a search of the top 3 static plays, of 2
// samples each, at the reply of each of its recursive rollouts.
// Settings not named keep their defaults.
void rlamc_args_parse(const char *spec, RlamcArgs *args,
                      ErrorStack *error_stack);

// Totals over every recursive search since the last reset, for experiments.
typedef struct RlamcTotals {
  uint64_t searches;
  // The searches of a level below the first.
  uint64_t inner_searches;
  uint64_t samples;
  uint64_t candidates;
  // Searches whose play was not the top play by static equity.
  uint64_t switched;
  // Shared searches' candidates found in the cache, and computed.
  uint64_t cache_hits;
  uint64_t cache_misses;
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

// For tests: the state of the worker's last LAMC search (lamc=1), after its
// last fit. Its plays, numbered as the search numbers them, best by static
// equity first; the plays it evaluated, in the order it first sampled them;
// a play's rollouts (their count, sum and sum of squares); an evaluated
// play's noise variance in the fit; the surrogate's posterior mean and
// variance at a play (variance may be NULL); the play embedding the search
// used, with its number of columns; and the prior mean of the surrogate, a
// line in the search's static equity (standardized over its plays), with a
// play's static equity on that scale.
const MoveList *rlamc_get_plays(const RlamcWorker *worker);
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
