#ifndef RLAMC_ARGS_H
#define RLAMC_ARGS_H

#include <stdbool.h>
#include <stdint.h>

// Recursive rollouts (Phase 2 of docs/lamc-plan.md): at the rollout plies it
// names, the player on turn chooses its play by a small search of its own
// instead of taking the top play by static equity. By default the search is a
// LAMC search over the player's plays (RlamcLevel.lamc_search): it gives a few
// pools of plays short recursive rollouts, in which the other player's rack is
// drawn again from what the player on turn cannot see, fits a surrogate of
// their utility, and plays the best by the surrogate's mean (with the bag
// empty, by its own mean, which is then exact). The top-k search
// (lamc=0) gives the best plays by static equity rollouts and plays the best by
// their mean utility.

enum {
  // Top-k (lamc=0): the most plays a recursive search considers. Any
  // search: the most samples it takes and static plies a recursive rollout
  // plays after its play.
  RLAMC_MAX_CANDIDATES = 64,
  // The most plays the endgame's greedy rule considers (eg).
  RLAMC_MAX_ENDGAME_CANDIDATES = 64,
  // The pre-endgame rule (peg): the largest bag it plays at, the most plays
  // it considers, and its defaults for those plays and for the endgame rule
  // of its playouts.
  RLAMC_MAX_PEG_BAG = 3,
  RLAMC_MAX_PEG_CANDIDATES = 1024,
  RLAMC_MAX_PEG_SCREEN = 64,
  RLAMC_DEFAULT_PEG_CANDIDATES = 8,
  RLAMC_DEFAULT_PEG_ENDGAME_CANDIDATES = 4,
  RLAMC_MAX_SAMPLES = 4096,
  RLAMC_MAX_PLIES = 16,
  // The LAMC search's play list when RlamcLevel.universe is 0, and the
  // most universe may be.
  RLAMC_MAX_UNIVERSE = 5000,
  RLAMC_DEFAULT_STATIC_SEEDS = 3,
  // The LAMC search's bounds and defaults (RlamcLevel.lamc_search).
  RLAMC_MAX_POOL_SIZE = 64,
  RLAMC_MAX_ROUNDS = 32,
  RLAMC_MAX_EVALUATED = 256,
  RLAMC_MAX_COLUMNS = 64,
  RLAMC_DEFAULT_POOL_SIZE = 8,
  RLAMC_DEFAULT_KEEP = 3,
  RLAMC_DEFAULT_ROUNDS = 3,
  // Plies at or past this are never recursive.
  RLAMC_MAX_PLY_INDEX = 31,
  // The most levels of recursive search: a level's recursive rollouts may
  // choose plays by a search of the next level.
  RLAMC_MAX_DEPTH = 4,
  // The defaults: a LAMC search at rollout plies 0, 1 and 2 (bits 0 to 2), 4
  // rollouts a play, decisions cached; rollouts that reach an empty bag play
  // the game out (skip_finish off), and a recursive rollout plays 5 static
  // plies after its play. The best setting measured before the surrogate's
  // signal variance was fixed had h=1 and the finish off; h=5 and the finish
  // have not been gated since (docs/lamc-plan.md, "Measurements behind the
  // defaults"). Ply 2 joined in the bag 4-7 head-to-head of 11-29/11-30.
  RLAMC_DEFAULT_PLIES_MASK = 7,
  // At an empty bag a LAMC search takes 1 rollout a play a round and a pool
  // of 16 (see RlamcLevel.empty_bag_samples): about 42 plays for 96 rollouts
  // in place of about 18.
  RLAMC_DEFAULT_EMPTY_BAG_SAMPLES = 1,
  RLAMC_DEFAULT_EMPTY_BAG_POOL_SIZE = 16,
  // Once a rollout's bag holds 1 tile or none, the first level searches every
  // ply and the finish for both players, so that no searched play is answered
  // by a static one the search could aim at (RLAMC.md rows 104-109).
  RLAMC_DEFAULT_LOW_BAG = 1,
  // The depth 0 search's own defaults while RLAMC is on, for the values the
  // user has not set (-lamcevaluated, -lamcrounds): a surrogate of 256 plays
  // and the rounds to fill it. docs/lamc-plan.md, "Sim defaults with RLAMC".
  RLAMC_DEFAULT_LAMC_MAX_EVALUATED = 256,
  RLAMC_DEFAULT_LAMC_MAX_ROUNDS = 24,
  // The sim's own defaults while RLAMC is on, for the values the user has
  // not set: a per-play minimum of 50 rollouts (the standard sim's 500 would
  // take RLAMC's whole time in round robin) and a 180 s time limit (the
  // standard sim's 60). docs/lamc-plan.md, "Sim defaults with RLAMC".
  RLAMC_DEFAULT_SIM_MIN_PLAY_ITERATIONS = 50,
  RLAMC_DEFAULT_SIM_TIME_LIMIT_SECONDS = 180,
  RLAMC_DEFAULT_CANDIDATES = 6,
  RLAMC_DEFAULT_SAMPLES = 4,
  RLAMC_DEFAULT_PLIES = 5,
  // Points of static equity below the best a candidate may be.
  RLAMC_DEFAULT_MARGIN = 30,
};

typedef enum {
  // Every candidate gets the same number of recursive rollouts.
  RLAMC_ALLOC_UNIFORM,
  // Rollouts go to the candidates still in contention: after each round of
  // one rollout for every candidate, candidates more than a few standard
  // errors of their difference behind the best are dropped.
  RLAMC_ALLOC_RACE,
} rlamc_alloc_t;

// The settings of one level of recursive search.
typedef struct RlamcLevel {
  // Bit p: rollout ply p (0 is the reply to the candidate) chooses by a
  // search of this level. For the first level these are the sim's rollout
  // plies; for a deeper level, the plies of the recursive rollouts of the level
  // above it.
  uint32_t plies_mask;
  // Top-k (lamc=0): the most plays a recursive search considers, best by
  // static equity first. The LAMC search does not read it.
  int num_candidates;
  // Recursive rollouts per candidate.
  int num_samples;
  // Static plies a recursive rollout plays after its candidate.
  int horizon_plies;
  // Top-k (lamc=0): candidates more than this many points of static equity
  // below the best are not considered. The LAMC search does not read it.
  int margin;
  rlamc_alloc_t alloc;
  // With RLAMC_ALLOC_RACE, how many standard errors of the paired
  // difference behind the leader drop a candidate.
  double race_z;
  // A candidate other than the best by static equity must beat it by at
  // least this much recursive utility to be chosen.
  double switch_margin;
  // Whether recursive rollouts are shared between searches (see
  // rlamc.h): a candidate's value is its exact score and leave,
  // and the other player's best responses to the board it leaves, which are
  // cached by that board. On a top-k level it sets horizon_plies to 1 and
  // skip_finish, so that a candidate that empties the bag is also valued
  // after one reply; a LAMC search ignores it.
  bool share;
  // Whether a search's decision is cached, by the board, the rack of the
  // player on turn, the spread and the scoreless turns, and the search's
  // recursive rollouts are seeded from that key, so that a decision is the same
  // whichever rollout makes it. Late in the game, where few racks are
  // possible, decisions repeat often.
  bool decision_cache;
  // LAMC search only (lamc_search): the most plays searched, best by static
  // equity first (RLAMC_MAX_UNIVERSE when 0), and the plays of the first
  // pool taken by static equity (see below).
  int universe;
  int static_seeds;
  // Whether a recursive search is a LAMC search (as Phase 1's, at the root):
  // over every play, at most universe of them if universe is set; a first
  // pool of pool_size plays (static_seeds best by static equity, the rest
  // spread over the play embedding), num_samples recursive rollouts each a
  // round; a Gaussian process with a prior mean linear in static equity;
  // then rounds that keep its best keep plays and add the unevaluated plays
  // of highest upper confidence bound (ucb_beta standard deviations). The
  // play is the best evaluated by the surrogate's mean or, with the bag
  // empty, by its own mean, which is then its exact value.
  bool lamc_search;
  int pool_size;
  int keep;
  int rounds;
  double ucb_beta;
  // Whether this depth's rollouts skip the static finish that -sfinish plays
  // from an empty bag, and score the position after their plies as rollouts
  // without -sfinish do.
  bool skip_finish;
  // A LAMC search's rollouts a play a round and pool size at an empty bag,
  // in place of num_samples and pool_size; 0 keeps those. Every rollout of a
  // play is then the same game, so one is its exact value, and a wider pool
  // looks at more plays (RLAMC_DEFAULT_EMPTY_BAG_*). Against 4 and the
  // level's pool, an empty-bag decision takes about 2.1 times as long with
  // the default pool of 16, and about 6.8 times with a pool of 32 (about 90
  // plays).
  int empty_bag_samples;
  int empty_bag_pool_size;
  // First level only: the sim's rollouts choose by this level at its plies
  // only while the bag holds more than min_bag tiles (-1: at any bag), and at
  // every ply, and in the finish, once it holds low_bag or fewer (-1: never).
  // min_bag leaves the last few tiles static for both players; low_bag
  // searches them for both, so that no searched play is answered by a static
  // one once the bag is nearly out (see rlamc_applies_at).
  int min_bag;
  int low_bag;
  // With the bag empty, the static plays of this level's rollouts and
  // finishes, and for the first level those of the sim's rollouts too, are
  // chosen by a 2-ply greedy rule over the player's endgame_candidates best
  // plays by static equity (see rlamc_endgame_play); 0 keeps static equity.
  // In this level's rollouts, endgame_plies > 0 keeps the rule to the first
  // endgame_plies static plies after the searched play, and leaves the rest
  // and the finish static; 0 applies it to all of them.
  int endgame_candidates;
  int endgame_plies;
  // First level only: while the bag holds 1 to peg_bag tiles, the sim's
  // rollouts choose each play by a pre-endgame rule (0: never): among the
  // player's peg_candidates best plays by static equity, the one whose mean
  // utility is highest over every way the tiles the player can't see could
  // lie between the bag and the other rack, each played out to the end by
  // static plays, by the endgame rule over peg_endgame_candidates plays once
  // the bag is empty (0: static). The player never sees the other rack, so
  // nothing can be aimed at it (see rlamc_pre_endgame_play).
  int peg_bag;
  int peg_candidates;
  int peg_endgame_candidates;
  // Whether the pre-endgame rule ranks its plays by win% alone, as PEG does,
  // instead of by the sim's utility, which also weighs spread.
  bool peg_win_only;
  // peg_plies > 0 keeps the rule to the first peg_plies plies of the sim's
  // rollouts; 0 applies it at every ply.
  int peg_plies;
  // peg_lamc chooses the plays the rule evaluates by a LAMC search over
  // every play (in place of the peg_candidates best by static equity): a
  // pool of peg_pool plays, then peg_rounds - 1 more of the level's keep best
  // and the plays of highest upper confidence bound, as the level's own
  // LAMC search picks plays to roll out.
  bool peg_lamc;
  int peg_pool;
  int peg_rounds;
  // peg_screen > 1 first values each candidate on every peg_screen-th of its
  // scenarios, then values exactly the peg_final best by that.
  int peg_screen;
  int peg_final;
} RlamcLevel;

typedef struct RlamcArgs {
  bool enabled;
  // The levels of recursive search, at least 1 when enabled. The sim's rollouts
  // choose by levels[0] at its plies; a recursive rollout of level d chooses by
  // levels[d + 1] at its plies, if there is such a level, and by static
  // equity otherwise.
  int depth;
  RlamcLevel levels[RLAMC_MAX_DEPTH];
} RlamcArgs;

static inline void rlamc_level_set_defaults(RlamcLevel *args) {
  args->plies_mask = RLAMC_DEFAULT_PLIES_MASK;
  args->num_candidates = RLAMC_DEFAULT_CANDIDATES;
  args->num_samples = RLAMC_DEFAULT_SAMPLES;
  args->horizon_plies = RLAMC_DEFAULT_PLIES;
  args->margin = RLAMC_DEFAULT_MARGIN;
  args->alloc = RLAMC_ALLOC_UNIFORM;
  args->race_z = 2.0;
  args->switch_margin = 0.0;
  args->share = false;
  args->decision_cache = true;
  args->universe = 0;
  args->static_seeds = RLAMC_DEFAULT_STATIC_SEEDS;
  args->lamc_search = true;
  args->pool_size = RLAMC_DEFAULT_POOL_SIZE;
  args->keep = RLAMC_DEFAULT_KEEP;
  args->rounds = RLAMC_DEFAULT_ROUNDS;
  args->ucb_beta = 1.0;
  args->skip_finish = false;
  args->empty_bag_samples = RLAMC_DEFAULT_EMPTY_BAG_SAMPLES;
  args->empty_bag_pool_size = RLAMC_DEFAULT_EMPTY_BAG_POOL_SIZE;
  args->min_bag = -1;
  args->low_bag = RLAMC_DEFAULT_LOW_BAG;
  args->endgame_candidates = 0;
  args->endgame_plies = 0;
  args->peg_bag = 0;
  args->peg_candidates = RLAMC_DEFAULT_PEG_CANDIDATES;
  args->peg_endgame_candidates = RLAMC_DEFAULT_PEG_ENDGAME_CANDIDATES;
  args->peg_win_only = false;
  args->peg_plies = 0;
  args->peg_lamc = false;
  args->peg_pool = RLAMC_DEFAULT_POOL_SIZE;
  args->peg_rounds = RLAMC_DEFAULT_ROUNDS;
  args->peg_screen = 1;
  args->peg_final = RLAMC_DEFAULT_PEG_CANDIDATES;
}

static inline void rlamc_args_set_defaults(RlamcArgs *args) {
  args->enabled = false;
  args->depth = 1;
  for (int level_idx = 0; level_idx < RLAMC_MAX_DEPTH; level_idx++) {
    rlamc_level_set_defaults(&args->levels[level_idx]);
  }
}

#endif
