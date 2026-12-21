#ifndef RLAMC_ARGS_H
#define RLAMC_ARGS_H

#include <stdbool.h>
#include <stdint.h>

// Recursive rollouts (Phase 2 of docs/lamc-plan.md): at rollout plies 0 to
// -rlamcplies, the player on turn chooses its play by a small search of its own
// instead of taking the top play by static equity. By default the search is a
// LAMC search over the player's plays (RlamcSettings.lamc_search): it gives a
// few pools of plays short recursive rollouts, in which the other player's rack
// is drawn again from what the player on turn cannot see, fits a surrogate of
// their utility, and plays the best by the surrogate's mean (with the bag
// empty, by its own mean, which is then exact). The top-k search
// (-rlamcsearch topk) gives the best plays by static equity rollouts and plays
// the best by their mean utility.

enum {
  // Top-k (-rlamcsearch topk): the most plays a search considers.
  RLAMC_MAX_CANDIDATES = 64,
  // Top-k: the largest -rlamcmargin, in points.
  RLAMC_MAX_MARGIN = 1000,
  // The pre-endgame rule (peg) plays with 1 to this many tiles in the bag
  // (RLAMC.md rows 114-120), and only in sims whose bag holds at least
  // RLAMC_PEG_MIN_ROOT_BAG tiles when they start: where an exchange is
  // possible, and it cost about 1.15 times the time at bag 7-8 against 3.3
  // times at bag 4-6 (rows 118-119; Josh, 12-02).
  RLAMC_PEG_BAG = 2,
  RLAMC_PEG_MIN_ROOT_BAG = 7,
  // Any search: the most samples it takes and static plies a recursive
  // rollout plays after its play.
  RLAMC_MAX_SAMPLES = 4096,
  RLAMC_MAX_PLIES = 16,
  // The LAMC search's play list: every play in practice.
  RLAMC_MAX_UNIVERSE = 5000,
  // The LAMC search's bounds and defaults (RlamcSettings.lamc_search).
  RLAMC_MAX_POOL_SIZE = 64,
  RLAMC_MAX_ROUNDS = 32,
  RLAMC_MAX_EVALUATED = 256,
  RLAMC_MAX_COLUMNS = 64,
  RLAMC_DEFAULT_POOL_SIZE = 8,
  RLAMC_DEFAULT_ROUNDS = 3,
  // The LAMC search's plays kept from one round to the next, best by the
  // surrogate's mean, and the plays of its first pool taken by static equity
  // (the rest are spread over the play embedding). Set by hand when depth 1
  // was built, scaled down from depth 0; 8 static seeds made no difference
  // (RLAMC.md, "Still to tune").
  RLAMC_KEEP = 3,
  RLAMC_STATIC_SEEDS = 3,
  // At an empty bag the LAMC search takes 1 rollout a play a round, in place
  // of RlamcSettings.num_samples, and a pool of 16, in place of pool_size:
  // every rollout of a play is then the same game, so one is its exact
  // value, and the wider pool looks at more plays, 42 (16, then 13 new and 3
  // kept in each of two more rounds) for 48 rollouts, in place of 18 plays
  // for 96.
  // At exact values on 171 empty-bag positions it gained +2.5 win% (SE 0.9)
  // a decision, at about 2.1 times the time of a decision with -rlamcsamples
  // and -rlamcpool (docs/lamc-plan.md, "Sim defaults with RLAMC").
  RLAMC_EMPTY_BAG_SAMPLES = 1,
  RLAMC_EMPTY_BAG_POOL_SIZE = 16,
  // The highest last ply a level may search (-rlamcplies).
  RLAMC_MAX_PLY_INDEX = 31,
  // The most levels of recursive search (-rlamcdepth): a level's recursive
  // rollouts may choose plays by a search of the next level.
  RLAMC_MAX_DEPTH = 4,
  // The defaults: a LAMC search at rollout plies 0 and 1 (-rlamcplies 1), 4
  // rollouts a play, decisions cached; rollouts that reach an empty bag play
  // the game out (skip_finish off), and a recursive rollout plays 5 static
  // plies after its play. The best setting measured before the surrogate's
  // signal variance was fixed had -rlamchorizon 1 and the finish off;
  // -rlamchorizon 5 and the finish have not been gated since
  // (docs/lamc-plan.md, "Measurements behind the defaults"). Ply 2 joined in
  // the bag 4-7 head-to-head of 11-29/11-30;
  // Josh set the default back to plies 0 and 1 on 12-02 (RLAMC.md row 123).
  RLAMC_DEFAULT_LAST_PLY = 1,
  // A LAMC search with 1 to RlamcSettings.bingo_bag tiles in the bag puts
  // the plays after which the opponent's bingo probability is lowest in its
  // first pool (RlamcSettings.bingo_seeds): RLAMC_DEFAULT_BINGO_SEEDS of them,
  // at most RLAMC_MAX_BINGO_SEEDS. The probability (bingo_odds.h) lists the
  // opponent's possible racks: at most 8 with one tile in the bag and 36 with
  // two, so it is exact there; with more racks than BINGO_ODDS_MAX_RACKS, as
  // usual from three tiles on, a fixed sample of racks stands in, and the
  // probability is an estimate that also costs more to find. By default the
  // seeds apply with one tile in the bag only: with two they gained nothing
  // in a test of 40 positions (docs/lamc-plan.md, "Bingo seeds"). Larger
  // bags are for experiments; RLAMC_MAX_BINGO_BAG, like LAMC_MAX_BAG, allows
  // any bag.
  RLAMC_DEFAULT_BINGO_SEEDS = 2,
  RLAMC_MAX_BINGO_SEEDS = 8,
  RLAMC_DEFAULT_BINGO_BAG = 1,
  RLAMC_MAX_BINGO_BAG = 1000,
  // RlamcSettings.split_rollouts, on (1) or off (0) by default.
  RLAMC_DEFAULT_SPLIT_ROLLOUTS = 0,
  // RlamcSettings.infer_other, on (1) or off (0) by default.
  RLAMC_DEFAULT_INFER_OTHER = 0,
  // Once a rollout's bag holds this many tiles or fewer, the first level
  // searches every ply and the finish for both players, so that no searched
  // play is answered by a static one the search could aim at (RLAMC.md rows
  // 104-111; 1 to 4 and 7 measured the same). The pre-endgame rule, where it
  // plays, still chooses the reply to the candidate.
  RLAMC_LOW_BAG = 1,
  // The depth 0 search's own defaults while RLAMC is on, for the values the
  // user has not set (-lamcevaluated, -lamcrounds): a surrogate of 256 plays
  // and the rounds to fill it. docs/lamc-plan.md, "Sim defaults with RLAMC".
  RLAMC_DEFAULT_LAMC_MAX_EVALUATED = 256,
  RLAMC_DEFAULT_LAMC_MAX_ROUNDS = 24,
  // The most plays the depth 0 search hands on to the sim while RLAMC is on,
  // for a -lamcfinal the user has not set (LamcArgs.max_finalists). Handed
  // -numplays (100 to 300) plays, RLAMC's slow rollouts at bag 8-11 gave
  // each about 12 and BAI chose the best of 100 noisy means.
  // docs/lamc-plan.md, "Sim defaults with RLAMC".
  RLAMC_DEFAULT_LAMC_MAX_FINALISTS = 20,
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

// The weight of the standard deviation in the upper confidence bound by which
// the LAMC search adds plays to its pool. It does not touch the final choice,
// which is by the surrogate's mean. Never tuned at depth 1.
#define RLAMC_UCB_BETA 1.0

// The settings of one level of recursive search. Each is an option
// (-rlamcplies and so on; see config.c) that takes a value per level.
typedef struct RlamcSettings {
  // Rollout plies 0 to last_ply (0 is the reply to the candidate) choose by
  // a search of this level (-rlamcplies). For the first level these are the
  // sim's rollout plies; for a deeper level, the plies of the recursive
  // rollouts of the level above it.
  int last_ply;
  // Top-k (-rlamcsearch topk): the most plays a search considers, best by
  // static equity first (-rlamck). The LAMC search does not read it.
  int num_candidates;
  // Recursive rollouts per candidate: per play a round for a LAMC search,
  // rounds of one rollout per candidate for top-k (-rlamcsamples).
  int num_samples;
  // Static plies a recursive rollout plays after its candidate
  // (-rlamchorizon).
  int horizon_plies;
  // Top-k: candidates more than this many points of static equity below the
  // best are not considered (-rlamcmargin). The LAMC search does not read it.
  int margin;
  // Whether a search's decision is cached, by the board, the rack of the
  // player on turn, the spread and the scoreless turns, and the search's
  // recursive rollouts are seeded from that key, so that a decision is the same
  // whichever rollout makes it (-rlamccache). Late in the game, where few
  // racks are possible, decisions repeat often.
  bool decision_cache;
  // Whether a search is a LAMC search (-rlamcsearch lamc, as Phase 1's, at
  // the root): over every play (up to RLAMC_MAX_UNIVERSE); a first pool of
  // pool_size plays (-rlamcpool; a few best by static equity, the rest spread
  // over the play embedding), num_samples recursive rollouts each a round; a
  // Gaussian process with a prior mean linear in static equity; then rounds
  // (-rlamcrounds) that keep its best few plays and add the unevaluated plays
  // of highest upper confidence bound. The play is the best evaluated by the
  // surrogate's mean or, with the bag empty, by its own mean, which is then
  // its exact value. At an empty bag it takes 1 rollout a play and a pool of
  // 16 in place of num_samples and pool_size. Otherwise a top-k search.
  bool lamc_search;
  int pool_size;
  int rounds;
  // A LAMC search with 1 to bingo_bag tiles in the bag: the last
  // bingo_seeds places of its first pool go to the plays after which the
  // opponent's bingo probability (bingo_odds.h) is lowest, ties to the higher
  // static equity, in place of plays spread over the play embedding
  // (-rlamcbingo). Such plays, blocks and plays that open nothing, often
  // score little, so static equity and the embedding rank them low, yet with
  // the bag nearly empty they often decide the game. 0: none.
  int bingo_seeds;
  // The most tiles in the bag at which the bingo seeds apply (-rlamcbingobag;
  // 1 to RLAMC_MAX_BINGO_BAG).
  int bingo_bag;
  // A LAMC search with one tile in the bag plays each of its plays once for
  // every way the tiles the player on turn cannot see can lie between the bag
  // and the other rack, in place of num_samples rollouts drawn at random
  // (-rlamcsplits). Each split is equally likely and, once the bag is empty,
  // fixes the rest of a rollout whose plays are static, so a play's mean is
  // its exact value, as at an empty bag, and the search chooses by those
  // means.
  bool split_rollouts;
  // Whether this level's recursive rollouts skip the static finish that
  // -sfinish plays from an empty bag, and score the position after their
  // plies as rollouts without -sfinish do (-rlamcfinish false).
  bool skip_finish;
  // First level only: while the bag holds 1 to RLAMC_PEG_BAG tiles, the
  // reply to the sim's candidate (rollout ply 0) is chosen by a pre-endgame
  // rule (-rlamcpeg): of every play of the player on turn, the one whose
  // mean win% is highest over every way the tiles the player can't see could
  // lie between the bag and the other rack, each played out to the end by
  // static plays. With 2 tiles in the bag and more than RLAMC_PEG_FINAL
  // plays, every RLAMC_PEG_SCREEN-th way screens the plays first and only
  // the best RLAMC_PEG_FINAL are valued over every way. The
  // player never sees the other rack, so nothing can be aimed at it (see
  // rlamc_pre_endgame_play). On by default; a sim turns it off when its bag
  // holds fewer than RLAMC_PEG_MIN_ROOT_BAG tiles at the start.
  bool pre_endgame;
  // First level only (-rlamcinfer): when the sim's player on turn decides,
  // its recursive rollouts draw the sim's opponent's rack from the sim's
  // inference of the tiles that opponent kept (with -ibelief, the belief
  // networks'), less the tiles the opponent has played since, and fill it
  // from the unseen tiles, instead of drawing all of it from the unseen
  // tiles. Searches of the opponent, and every search of a deeper level,
  // draw as before. Off by default.
  bool infer_other;
} RlamcSettings;

typedef struct RlamcArgs {
  // Whether the sim's rollouts choose plays by RLAMC's search (-rlamc).
  bool enabled;
  // The levels of recursive search, 1 to RLAMC_MAX_DEPTH (-rlamcdepth). The
  // sim's rollouts choose by levels[0] at its plies; a recursive rollout of
  // level d chooses by levels[d + 1] at its plies, if there is such a level,
  // and by static equity otherwise.
  int depth;
  RlamcSettings levels[RLAMC_MAX_DEPTH];
} RlamcArgs;

static inline void rlamc_settings_set_defaults(RlamcSettings *settings) {
  settings->last_ply = RLAMC_DEFAULT_LAST_PLY;
  settings->num_candidates = RLAMC_DEFAULT_CANDIDATES;
  settings->num_samples = RLAMC_DEFAULT_SAMPLES;
  settings->horizon_plies = RLAMC_DEFAULT_PLIES;
  settings->margin = RLAMC_DEFAULT_MARGIN;
  settings->decision_cache = true;
  settings->lamc_search = true;
  settings->pool_size = RLAMC_DEFAULT_POOL_SIZE;
  settings->rounds = RLAMC_DEFAULT_ROUNDS;
  settings->bingo_seeds = RLAMC_DEFAULT_BINGO_SEEDS;
  settings->bingo_bag = RLAMC_DEFAULT_BINGO_BAG;
  settings->split_rollouts = RLAMC_DEFAULT_SPLIT_ROLLOUTS;
  settings->skip_finish = false;
  settings->pre_endgame = true;
  settings->infer_other = RLAMC_DEFAULT_INFER_OTHER;
}

static inline void rlamc_args_set_defaults(RlamcArgs *args) {
  args->enabled = false;
  args->depth = 1;
  for (int level_idx = 0; level_idx < RLAMC_MAX_DEPTH; level_idx++) {
    rlamc_settings_set_defaults(&args->levels[level_idx]);
  }
}

#endif
