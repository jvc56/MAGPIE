#include "rlamc.h"

#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/lamc_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/play_feature_defs.h"
#include "../def/rack_defs.h"
#include "../ent/alias_method.h"
#include "../ent/bag.h"
#include "../ent/best_move_carry.h"
#include "../ent/board.h"
#include "../ent/cross_set_cache.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/play_feature.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_args.h"
#include "../ent/win_pct.h"
#include "../ent/xoshiro.h"
#include "../util/io_util.h"
#include "bingo_odds.h"
#include "census_rollout.h"
#include "gameplay.h"
#include "gp.h"
#include "lamc_common.h"
#include "play_feature_registry.h"
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The decision cache's entries, a power of 2.
  RLAMC_CACHE_BITS = 14,
  // The most static plies a recursive rollout plays to finish a game, and the
  // ply it tells the census they are (past any the census serves).
  RLAMC_FINISH_MAX_PLIES = 40,
  RLAMC_FINISH_PLY = 1000,
  // The finish cache's and the rollout cache's entries, powers of 2.
  RLAMC_FINISH_CACHE_BITS = 16,
  RLAMC_ROLLOUT_CACHE_BITS = 16,
  // The pre-endgame rule's cache of chosen plays: entries, a power of 2.
  RLAMC_PEG_CACHE_BITS = 14,
  // The pre-endgame rule's move list: every play of a position, as far as
  // this many.
  RLAMC_PEG_MAX_CANDIDATES = 1024,
  // With 2 tiles in the bag, rank plays on every RLAMC_PEG_SCREEN-th
  // scenario and consider the RLAMC_PEG_FINAL best for full evaluation
  // (see rlamc_peg_best_play for early exits). A play sees only 4 to 6 of
  // its scenarios, so many tie: with 16 finalists the rule chose below its
  // own exact best in 15 of 100 greedy-game positions (2.0 win% a decision),
  // with 48 in 3 (0.08 win%), for about 1.35 times the rule's work
  // (RLAMC_REVIEW.md L2.2.1; on AEELLNT 16 was already as close to the PEG
  // judge as every play exact, RLAMC.md row 117).
  // With 1 tile in the bag a play has at most one scenario per unseen
  // letter, 8 at most, so the screen would see one. Skip the screen
  // there (about 6 times the screen's time, and rare: only after a
  // candidate that plays 6 or 7 tiles from a bag of 7 or 8).
  RLAMC_PEG_SCREEN = 8,
  RLAMC_PEG_FINAL = 48,
  // RlamcSettings.infer_other: the draws of the kept tiles one recursive
  // rollout makes before it draws the other rack from the unseen tiles alone.
  // A draw fails when the unseen tiles cannot hold its tiles: some of them
  // were drawn by the player on turn, or played by them, since the sim's
  // position.
  RLAMC_INFER_TRIES = 16,
};

// Salts a recursive rollout's seed for its draw of the kept tiles
// (RlamcSettings.infer_other), so that draw is independent of the bag's
// shuffle by the same seed.
#define RLAMC_INFER_SEED_SALT 0x94D049BB133111EBULL

// The LAMC search's length scale, in standard deviations of each column.
#define RLAMC_LENGTH_SCALE 1.5
// The relative slack on the LAMC search's bound on upper confidence bounds.
#define RLAMC_BOUND_SLACK 1e-9

// A play and its standardized static equity, for ordering plays by the LAMC
// search's prior mean.
typedef struct RlamcEquityRank {
  double equity;
  int play_idx;
} RlamcEquityRank;

// Higher equity first; ties by play.
static int rlamc_equity_rank_compare(const void *a, const void *b) {
  const RlamcEquityRank *first = (const RlamcEquityRank *)a;
  const RlamcEquityRank *second = (const RlamcEquityRank *)b;
  if (first->equity != second->equity) {
    return first->equity > second->equity ? -1 : 1;
  }
  return first->play_idx - second->play_idx;
}

// The multiples of RLAMC_LENGTH_SCALE each fit of the LAMC search chooses
// among.
static const double rlamc_length_multiples[] = {0.5, 1.0, 2.0};

struct RlamcWorker {
  // The level of search the worker makes (an index into RlamcArgs.levels),
  // the settings of its current search, and the worker of the level below
  // it, made when first needed.
  int level;
  const RlamcArgs *rlamc_args;
  RlamcWorker *inner;
  CrossSetCache *cross_set_cache;
  // The copy of the rollout's game the recursive rollouts play on.
  Game *game;
  // The candidates of the current search, best by static equity first.
  MoveList *candidate_list;
  int candidate_capacity;
  int num_candidates;
  Move candidates[RLAMC_MAX_CANDIDATES];
  // For the static plies of recursive rollouts.
  MoveList *reply_list;
  // RlamcSettings.pre_endgame: the game a candidate of the pre-endgame rule is
  // played on without its draw, the game each scenario is played out on, the
  // candidates, the playouts' static plays, the chosen play, and the cache of
  // the play chosen at each position. Made at the first pre-endgame play.
  Game *peg_template;
  Game *peg_game;
  MoveList *peg_list;
  MoveList *peg_reply_list;
  Move peg_chosen;
  uint64_t *peg_keys;
  Move *peg_moves;
  // RlamcSettings.bingo_seeds: the opponent's bingo odds at the search's
  // position, and the game each play is tried on. Made at the first use.
  BingoOdds *bingo_odds;
  Game *bingo_game;
  // The number of ways the tiles the decider cannot see can lie between the
  // bag and the other rack, when the current search plays each of them once
  // (one tile in the bag); 0 when its rollouts draw the other rack at random.
  int num_splits;
  // Per candidate of a top-k search: its utility sum, then its mean.
  double means[RLAMC_MAX_CANDIDATES];
  Move chosen;
  // The sim's seed, which seeds the decision cache's searches.
  uint64_t sim_seed;
  // The census that steers the sim's rollouts, if one does, the thread's
  // worker of it, and the rollout ply of the replies the search plays.
  CensusRolloutWorker *census_worker;
  const CensusRollout *census;
  int reply_ply;
  // RlamcSettings.infer_other, first level only: the sim's inference of the
  // tiles its opponent kept at the sim's position, that opponent, and the
  // tiles they have played in the current rollout since
  // (rlamc_worker_set_inference). infer_kept is NULL when the rollout's
  // searches draw the other rack from the unseen tiles alone. infer_prng
  // draws the kept tiles, made at its first use.
  AliasMethod *infer_kept;
  int infer_player;
  Rack infer_played;
  XoshiroPRNG *infer_prng;
  // The decision cache (RlamcSettings.decision_cache): keys, and the play each
  // decision chose.
  uint64_t *decision_keys;
  Move *decision_moves;
  // The finish cache: keys of positions with an empty bag that a rollout
  // played to the end by static plays, and each player's points from there
  // to the end (see rlamc_finish).
  uint64_t *finish_keys;
  Equity *finish_points;
  // The rollout cache: keys of the positions after a candidate that leave
  // the bag empty, from which the rest of a rollout is static plays, and the
  // rollout's utility (see rlamc_rollout_key).
  uint64_t *rollout_keys;
  double *rollout_values;
  // The play features, and the embedding of the generated plays with its
  // scratch: the LAMC search's (RlamcSettings.lamc_search).
  bool features[NUMBER_OF_PLAY_FEATURES];
  bool features_ready;
  PlayFeatureCtx feature_ctx;
  double *embedding;
  int embedding_capacity;
  // The capacity of the per-play arrays of the LAMC search below.
  int play_capacity;
  double *min_distance;
  bool *picked;
  // For the LAMC search (RlamcSettings.lamc_search), per generated play: its
  // standardized static equity, its recursive rollouts' sums and count, and
  // its upper confidence bound; the evaluated plays, and the surrogate.
  double *static_equity;
  double *play_sums;
  double *play_squares;
  int *play_counts;
  double *upper_bounds;
  // The plays by standardized static equity, highest first.
  RlamcEquityRank *equity_order;
  // Each play's index among the evaluated plays, or -1, which every LAMC
  // search sets and reads (rlamc_posterior adds an evaluated play's twin
  // offset).
  int *eval_index;
  int evaluated[RLAMC_MAX_EVALUATED];
  int num_evaluated;
  double gp_points[RLAMC_MAX_EVALUATED * RLAMC_MAX_COLUMNS];
  double gp_values[RLAMC_MAX_EVALUATED];
  double gp_noise[RLAMC_MAX_EVALUATED];
  // The base length scales of each fit, the same in every column.
  double inverse_length_scales[RLAMC_MAX_COLUMNS];
  double mean_intercept;
  double mean_slope;
  // Per evaluated play, how far its own value lies from the precision-
  // weighted value of the evaluated plays sharing its embedding row (0 for a
  // play alone at its row, and for every play with tiles in the bag; see
  // rlamc_set_twin_offsets).
  double twin_offsets[RLAMC_MAX_EVALUATED];
  GaussianProcess *gp;
  int gp_num_dims;
  bool final_fit_pending;
};

static _Atomic uint64_t rlamc_total_searches;
static _Atomic uint64_t rlamc_total_inner_searches;
static _Atomic uint64_t rlamc_total_samples;
static _Atomic uint64_t rlamc_total_candidates;
static _Atomic uint64_t rlamc_total_switched;
static _Atomic uint64_t rlamc_total_decision_hits;
static _Atomic uint64_t rlamc_total_finishes;
static _Atomic uint64_t rlamc_total_finish_hits;
static _Atomic uint64_t rlamc_total_static_rollouts;
static _Atomic uint64_t rlamc_total_rollout_hits;
static _Atomic uint64_t rlamc_total_inferred_draws;
static _Atomic uint64_t rlamc_total_inferred_fallbacks;

void rlamc_totals_reset(void) {
  atomic_store(&rlamc_total_searches, 0);
  atomic_store(&rlamc_total_inner_searches, 0);
  atomic_store(&rlamc_total_samples, 0);
  atomic_store(&rlamc_total_candidates, 0);
  atomic_store(&rlamc_total_switched, 0);
  atomic_store(&rlamc_total_decision_hits, 0);
  atomic_store(&rlamc_total_finishes, 0);
  atomic_store(&rlamc_total_finish_hits, 0);
  atomic_store(&rlamc_total_static_rollouts, 0);
  atomic_store(&rlamc_total_rollout_hits, 0);
  atomic_store(&rlamc_total_inferred_draws, 0);
  atomic_store(&rlamc_total_inferred_fallbacks, 0);
}

RlamcTotals rlamc_get_totals(void) {
  RlamcTotals totals = {
      .searches = atomic_load(&rlamc_total_searches),
      .inner_searches = atomic_load(&rlamc_total_inner_searches),
      .samples = atomic_load(&rlamc_total_samples),
      .candidates = atomic_load(&rlamc_total_candidates),
      .switched = atomic_load(&rlamc_total_switched),
      .decision_hits = atomic_load(&rlamc_total_decision_hits),
      .finishes = atomic_load(&rlamc_total_finishes),
      .finish_hits = atomic_load(&rlamc_total_finish_hits),
      .static_rollouts = atomic_load(&rlamc_total_static_rollouts),
      .rollout_hits = atomic_load(&rlamc_total_rollout_hits),
      .inferred_draws = atomic_load(&rlamc_total_inferred_draws),
      .inferred_fallbacks = atomic_load(&rlamc_total_inferred_fallbacks),
  };
  return totals;
}

static RlamcWorker *rlamc_worker_create_level(const Game *game,
                                              CrossSetCache *cross_set_cache,
                                              const int level) {
  RlamcWorker *worker = malloc_or_die(sizeof(RlamcWorker));
  worker->level = level;
  worker->rlamc_args = NULL;
  worker->inner = NULL;
  worker->cross_set_cache = cross_set_cache;
  worker->game = game_duplicate(game);
  game_set_backup_mode(worker->game, BACKUP_MODE_SIMULATION);
  game_enable_rollout_board_undo(worker->game);
  game_set_cross_set_cache(worker->game, cross_set_cache);
  worker->candidate_list = NULL;
  worker->candidate_capacity = 0;
  worker->num_candidates = 0;
  worker->reply_list = move_list_create(1);
  worker->peg_template = NULL;
  worker->peg_game = NULL;
  worker->bingo_odds = NULL;
  worker->bingo_game = NULL;
  worker->num_splits = 0;
  worker->infer_kept = NULL;
  worker->infer_player = -1;
  rack_set_dist_size_and_reset(&worker->infer_played, 0);
  worker->infer_prng = NULL;
  worker->peg_list = NULL;
  worker->peg_reply_list = NULL;
  worker->peg_keys = NULL;
  worker->peg_moves = NULL;
  worker->sim_seed = 0;
  worker->census_worker = NULL;
  worker->census = NULL;
  worker->reply_ply = 0;
  worker->decision_keys = NULL;
  worker->decision_moves = NULL;
  worker->features_ready = false;
  worker->embedding = NULL;
  worker->embedding_capacity = 0;
  worker->min_distance = NULL;
  worker->picked = NULL;
  worker->play_capacity = 0;
  worker->static_equity = NULL;
  worker->play_sums = NULL;
  worker->play_squares = NULL;
  worker->play_counts = NULL;
  worker->upper_bounds = NULL;
  worker->equity_order = NULL;
  worker->eval_index = NULL;
  worker->finish_keys = NULL;
  worker->finish_points = NULL;
  worker->rollout_keys = NULL;
  worker->rollout_values = NULL;
  worker->num_evaluated = 0;
  worker->gp = NULL;
  worker->gp_num_dims = 0;
  worker->final_fit_pending = false;
  return worker;
}

RlamcWorker *rlamc_worker_create(const Game *game,
                                 CrossSetCache *cross_set_cache) {
  return rlamc_worker_create_level(game, cross_set_cache, 0);
}

void rlamc_worker_set_census(RlamcWorker *worker,
                             CensusRolloutWorker *census_worker,
                             const CensusRollout *census, const int reply_ply) {
  worker->census_worker = census_worker;
  worker->census = census;
  worker->reply_ply = reply_ply;
}

void rlamc_worker_set_inference(RlamcWorker *worker, AliasMethod *kept,
                                const int opponent_index, const Rack *played) {
  worker->infer_kept = kept;
  if (kept == NULL) {
    return;
  }
  worker->infer_player = opponent_index;
  rack_copy(&worker->infer_played, played);
}

// Whether the recursive rollouts of the player on turn in game draw the other
// player's rack from the sim's inference (RlamcSettings.infer_other): in a
// rollout that can (rlamc_worker_set_inference), when the other player is the
// sim's opponent and the bag is not empty. Only the first level's worker is
// ever given the inference.
static bool rlamc_infers_other(const RlamcWorker *worker, const Game *game) {
  return worker->infer_kept != NULL &&
         1 - game_get_player_on_turn_index(game) == worker->infer_player &&
         bag_get_letters(game_get_bag(game)) > 0;
}

// Draws the other player's rack for a recursive rollout from the sim's
// inference (rlamc_infers_other): the tiles the inference says they kept,
// less the tiles they have played since, with known_held (their tiles known
// from a phony, NULL for none) among them, then the rest from the bag, which
// holds every tile the player on turn cannot see. The kept tiles are drawn by
// sample_seed, so every candidate's rollout of that seed deals the same
// rack. Returns false, drawing nothing, when none of RLAMC_INFER_TRIES draws
// of the kept tiles fits in the unseen tiles.
static bool rlamc_draw_inferred(RlamcWorker *worker, const Game *game,
                                const int other, const uint64_t sample_seed,
                                const Rack *known_held) {
  if (worker->infer_prng == NULL) {
    worker->infer_prng = prng_create(0);
  }
  prng_seed(worker->infer_prng, sample_seed ^ RLAMC_INFER_SEED_SALT);
  const Bag *bag = game_get_bag(game);
  const int dist_size = rack_get_dist_size(&worker->infer_played);
  const bool exchange = alias_method_has_exchanged_racks(worker->infer_kept);
  Rack kept;
  Rack thrown_back;
  rack_set_dist_size_and_reset(&kept, dist_size);
  rack_set_dist_size_and_reset(&thrown_back, dist_size);
  for (int try_idx = 0; try_idx < RLAMC_INFER_TRIES; try_idx++) {
    // An exchange's thrown back tiles are among the unseen tiles, which the
    // rest of the rack is drawn from.
    const bool sampled = exchange
                             ? alias_method_sample_exchange(worker->infer_kept,
                                                            worker->infer_prng,
                                                            &kept, &thrown_back)
                             : alias_method_sample(worker->infer_kept,
                                                   worker->infer_prng, &kept);
    if (!sampled) {
      break;
    }
    // A played tile the draw did not keep was drawn after the sim's position.
    rack_subtract_using_floor_zero(&kept, &worker->infer_played);
    if (known_held != NULL) {
      rack_union(&kept, known_held);
    }
    bool fits = rack_get_total_letters(&kept) <= RACK_SIZE;
    for (int ml = 0; fits && ml < dist_size; ml++) {
      fits = rack_get_letter(&kept, (MachineLetter)ml) <=
             bag_get_letter(bag, (MachineLetter)ml);
    }
    if (fits) {
      set_random_rack(game, other, &kept);
      atomic_fetch_add_explicit(&rlamc_total_inferred_draws, 1,
                                memory_order_relaxed);
      return true;
    }
  }
  atomic_fetch_add_explicit(&rlamc_total_inferred_fallbacks, 1,
                            memory_order_relaxed);
  return false;
}

// The top static play of the player on turn in game, steered by the census
// when the sim has one: the same play, found faster.
static const Move *rlamc_top_play(RlamcWorker *worker, Game *game,
                                  const int ply, BestMoveCarry *carry) {
  if (worker->census != NULL) {
    return census_rollout_get_best_move(worker->census_worker, worker->census,
                                        game, worker->reply_list, ply);
  }
  return get_top_equity_move_with_carry(game, worker->reply_list, carry);
}

void rlamc_worker_reset(RlamcWorker *worker, const uint64_t sim_seed) {
  worker->sim_seed = sim_seed;
  worker->final_fit_pending = false;
  worker->num_evaluated = 0;
  if (worker->inner != NULL) {
    rlamc_worker_reset(worker->inner, sim_seed);
  }
  if (worker->decision_keys != NULL) {
    memset(worker->decision_keys, 0,
           sizeof(uint64_t) * ((size_t)1 << RLAMC_CACHE_BITS));
  }
  // A finish's plays, a rollout's utility and a pre-endgame choice depend on
  // the players' settings and the sim's, which another sim may change.
  if (worker->peg_keys != NULL) {
    memset(worker->peg_keys, 0,
           sizeof(uint64_t) * ((size_t)1 << RLAMC_PEG_CACHE_BITS));
  }
  if (worker->finish_keys != NULL) {
    memset(worker->finish_keys, 0,
           sizeof(uint64_t) * ((size_t)1 << RLAMC_FINISH_CACHE_BITS));
  }
  if (worker->rollout_keys != NULL) {
    memset(worker->rollout_keys, 0,
           sizeof(uint64_t) * ((size_t)1 << RLAMC_ROLLOUT_CACHE_BITS));
  }
}

void rlamc_worker_destroy(RlamcWorker *worker) {
  if (!worker) {
    return;
  }
  rlamc_worker_destroy(worker->inner);
  game_destroy(worker->game);
  prng_destroy(worker->infer_prng);
  move_list_destroy(worker->candidate_list);
  move_list_destroy(worker->reply_list);
  game_destroy(worker->peg_template);
  game_destroy(worker->peg_game);
  move_list_destroy(worker->peg_list);
  move_list_destroy(worker->peg_reply_list);
  free(worker->peg_keys);
  free(worker->peg_moves);
  bingo_odds_destroy(worker->bingo_odds);
  game_destroy(worker->bingo_game);
  free(worker->decision_keys);
  free(worker->decision_moves);
  free(worker->finish_keys);
  free(worker->finish_points);
  free(worker->rollout_keys);
  free(worker->rollout_values);
  free(worker->embedding);
  free(worker->min_distance);
  free(worker->picked);
  free(worker->static_equity);
  free(worker->play_sums);
  free(worker->play_squares);
  free(worker->play_counts);
  free(worker->upper_bounds);
  free(worker->equity_order);
  free(worker->eval_index);
  gp_destroy(worker->gp);
  free(worker);
}

static uint64_t rlamc_mix(uint64_t value) {
  value += 0x9E3779B97F4A7C15ULL;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31);
}

// Embeds the worker's generated plays (worker->candidate_list) in the
// Phase 1 play embedding (see play_feature_registry.h), every continuous
// column standardized across them, and their static equity, standardized,
// in worker->static_equity. Returns the number of columns.
static int rlamc_embed(RlamcWorker *worker, const Game *game) {
  const MoveList *plays = worker->candidate_list;
  const int count = move_list_get_count(plays);
  if (!worker->features_ready) {
    ErrorStack *error_stack = error_stack_create();
    play_feature_parse_set(PLAY_FEATURE_DEFAULT_SET, worker->features,
                           error_stack);
    if (!error_stack_is_empty(error_stack)) {
      log_fatal("the default play feature set does not parse");
    }
    error_stack_destroy(error_stack);
    worker->features_ready = true;
  }
  const int num_columns = lamc_embedding_num_columns(worker->features);
  if (worker->embedding_capacity < count * num_columns ||
      worker->play_capacity < count) {
    free(worker->embedding);
    free(worker->min_distance);
    free(worker->picked);
    free(worker->static_equity);
    free(worker->play_sums);
    free(worker->play_squares);
    free(worker->play_counts);
    free(worker->upper_bounds);
    free(worker->equity_order);
    free(worker->eval_index);
    worker->embedding_capacity = count * num_columns;
    worker->play_capacity = count;
    worker->embedding =
        malloc_or_die(sizeof(double) * (size_t)worker->embedding_capacity);
    worker->min_distance = malloc_or_die(sizeof(double) * (size_t)count);
    worker->picked = malloc_or_die(sizeof(bool) * (size_t)count);
    worker->static_equity = malloc_or_die(sizeof(double) * (size_t)count);
    worker->play_sums = malloc_or_die(sizeof(double) * (size_t)count);
    worker->play_squares = malloc_or_die(sizeof(double) * (size_t)count);
    worker->play_counts = malloc_or_die(sizeof(int) * (size_t)count);
    worker->upper_bounds = malloc_or_die(sizeof(double) * (size_t)count);
    worker->equity_order =
        malloc_or_die(sizeof(RlamcEquityRank) * (size_t)count);
    worker->eval_index = malloc_or_die(sizeof(int) * (size_t)count);
  }
  play_feature_ctx_init(&worker->feature_ctx, game);
  lamc_embed_plays(&worker->feature_ctx, plays, worker->features, num_columns,
                   LAMC_STANDARDIZE_ONE_PASS, worker->embedding);
  lamc_static_equity(&worker->feature_ctx, plays, LAMC_STANDARDIZE_ONE_PASS,
                     worker->static_equity);
  return num_columns;
}

// Generates the candidates of the player on turn in game. For a LAMC search
// (lamc_search), every play up to RLAMC_MAX_UNIVERSE, left in candidate_list
// for rlamc_choose_lamc. For top-k, up to num_candidates plays by static
// equity, within margin points of the best.
static void rlamc_generate_candidates(RlamcWorker *worker,
                                      const RlamcSettings *args,
                                      const Game *game) {
  int capacity = args->num_candidates;
  if (args->lamc_search) {
    capacity = RLAMC_MAX_UNIVERSE;
  }
  if (worker->candidate_capacity != capacity) {
    move_list_destroy(worker->candidate_list);
    worker->candidate_list = move_list_create(capacity);
    worker->candidate_capacity = capacity;
  }
  const int count =
      lamc_generate_plays(game, worker->candidate_list, MOVE_SORT_EQUITY);
  worker->num_candidates = 0;
  if (count == 0) {
    return;
  }
  if (args->lamc_search) {
    // rlamc_choose_lamc searches the plays as generated, the pass among them.
    lamc_keep_pass(worker->candidate_list);
    return;
  }
  const Equity best =
      move_get_equity(move_list_get_move(worker->candidate_list, 0));
  // A pass alone has the sentinel EQUITY_PASS_VALUE, which the margin would
  // overflow; it is then the only play.
  const Equity margin = int_to_equity(args->margin);
  const Equity floor =
      best < EQUITY_MIN_VALUE + margin ? EQUITY_INITIAL_VALUE : best - margin;
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const Move *move = move_list_get_move(worker->candidate_list, move_idx);
    if (move_idx > 0 && move_get_equity(move) < floor) {
      break;
    }
    move_copy(&worker->candidates[worker->num_candidates++], move);
  }
}

// The utility of a game that has ended with spread for the mover: its result
// and final spread, with no leftover, as the sim scores an ended game,
// wherever it ended.
static double rlamc_ended_score(const RlamcEval *eval, const Equity spread) {
  double win_pct;
  if (spread == 0) {
    win_pct = 0.5;
  } else {
    win_pct = spread > 0 ? 1.0 : 0.0;
  }
  return sim_utility_blend(win_pct, spread, eval->utility_w_winpct,
                           eval->utility_w_spread, eval->utility_spread_scale);
}

// The utility for player mover of the recursive rollout's last state. An
// ended game is scored by rlamc_ended_score. Otherwise the win% table is
// looked up at the spread plus the last two leaves and blended with the
// spread alone, as the sim's rollout (sim_rollout) is scored without
// -smarginforecast.
static double rlamc_score(const RlamcEval *eval, const Game *game,
                          const int mover, const Equity leftover) {
  const Equity spread = player_get_score(game_get_player(game, mover)) -
                        player_get_score(game_get_player(game, 1 - mover));
  if (game_get_game_end_reason(game) != GAME_END_REASON_NONE) {
    return rlamc_ended_score(eval, spread);
  }
  const int on_turn = game_get_player_on_turn_index(game);
  int spread_plus_leftover = (int)lround(equity_to_double(spread + leftover));
  if (on_turn != mover) {
    spread_plus_leftover = -spread_plus_leftover;
  }
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  const int on_turn_rack =
      rack_get_total_letters(player_get_rack(game_get_player(game, on_turn)));
  const int off_turn_rack = rack_get_total_letters(
      player_get_rack(game_get_player(game, 1 - on_turn)));
  double win_pct = (double)win_pct_get(
      eval->win_pcts, spread_plus_leftover, (unsigned int)bag_tiles,
      (unsigned int)on_turn_rack, (unsigned int)off_turn_rack);
  if (on_turn != mover) {
    win_pct = 1.0 - win_pct;
  }
  return sim_utility_blend(win_pct, spread, eval->utility_w_winpct,
                           eval->utility_w_spread, eval->utility_spread_scale);
}

static const Move *rlamc_choose_level(RlamcWorker *worker,
                                      const RlamcEval *eval, const Game *game,
                                      uint64_t seed, BestMoveCarry *carry);

// The play at ply of a recursive rollout of worker's search: a search of the
// next level if there is one and it names ply, else the top static play.
static const Move *rlamc_ply_play(RlamcWorker *worker, const RlamcEval *eval,
                                  Game *game, const int ply,
                                  const uint64_t sample_seed,
                                  BestMoveCarry *carry) {
  const RlamcArgs *rlamc_args = worker->rlamc_args;
  const int inner_level = worker->level + 1;
  if (inner_level < rlamc_args->depth &&
      rlamc_level_applies(&rlamc_args->levels[inner_level], ply)) {
    if (worker->inner == NULL) {
      worker->inner =
          rlamc_worker_create_level(game, worker->cross_set_cache, inner_level);
      worker->inner->sim_seed = worker->sim_seed;
    }
    RlamcWorker *inner = worker->inner;
    inner->rlamc_args = rlamc_args;
    inner->census_worker = worker->census_worker;
    inner->census = worker->census;
    inner->reply_ply = worker->reply_ply + ply + 1;
    return rlamc_choose_level(
        inner, eval, game,
        rlamc_mix(sample_seed ^ ((uint64_t)(ply + 1) * 0xA24BAED4963EE407ULL)),
        carry);
  }
  return rlamc_top_play(worker, game, worker->reply_ply + ply, carry);
}

// A hash of a square holding a letter.
static uint64_t rlamc_square_hash(const int row, const int col,
                                  const MachineLetter letter) {
  return rlamc_mix(0xC2B2AE3D27D4EB4FULL ^
                   ((uint64_t)((row * BOARD_DIM + col) * 256 + letter)));
}

static uint64_t rlamc_board_hash(const Board *board) {
  uint64_t hash = 0;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      const MachineLetter letter = board_get_letter(board, row, col);
      if (letter != ALPHABET_EMPTY_SQUARE_MARKER) {
        hash ^= rlamc_square_hash(row, col, letter);
      }
    }
  }
  return hash;
}

// The key of a finish from game, whose bag is empty and whose board hashes
// to board_hash (see rlamc_board_hash): its board, the rack of
// the player on turn, which player that is and the scoreless turns. The other
// rack is the tiles unseen by the player on turn. The static plays to the end
// depend on nothing else, and a finish's points are kept apart from the
// scores, so the spread is no part of the key.
static uint64_t rlamc_finish_key(const Game *game, const uint64_t board_hash) {
  const int on_turn = game_get_player_on_turn_index(game);
  uint64_t key = rlamc_mix(board_hash ^ 0x94D049BB133111EBULL);
  const Rack *rack = player_get_rack(game_get_player(game, on_turn));
  for (int letter = 0; letter < rack_get_dist_size(rack); letter++) {
    key = rlamc_mix(key ^ ((uint64_t)letter << 8) ^
                    (uint64_t)rack_get_letter(rack, (MachineLetter)letter));
  }
  key = rlamc_mix(key ^ ((uint64_t)on_turn << 40) ^
                  ((uint64_t)game_get_consecutive_scoreless_turns(game) << 48));
  return key | 1ULL;
}

// Plays game on by static plays to its end, or for at most
// RLAMC_FINISH_MAX_PLIES plies, as the sim's rollouts do (see
// SimArgs.finish_endgame). Returns whether the game ended and, if it did,
// sets *spread to the mover's final spread. A finish from an empty bag is a
// function of rlamc_finish_key, so the points each player scored in one
// that ended are kept in the worker's finish cache, and a finish found there
// is not played: game is then left where the finish began. (Keeping the
// positions a finish passes through as well finds no more.)
static bool rlamc_finish(RlamcWorker *worker, Game *game, const int mover,
                         BestMoveCarry *carry, Equity *spread) {
  const int on_turn = game_get_player_on_turn_index(game);
  const Equity on_turn_score = player_get_score(game_get_player(game, on_turn));
  const Equity off_turn_score =
      player_get_score(game_get_player(game, 1 - on_turn));
  const bool cacheable = bag_get_letters(game_get_bag(game)) == 0;
  uint64_t key = 0;
  uint64_t slot = 0;
  if (cacheable) {
    if (worker->finish_keys == NULL) {
      worker->finish_keys =
          calloc_or_die((size_t)1 << RLAMC_FINISH_CACHE_BITS, sizeof(uint64_t));
      worker->finish_points = malloc_or_die(
          sizeof(Equity) * 2 * ((size_t)1 << RLAMC_FINISH_CACHE_BITS));
    }
    atomic_fetch_add_explicit(&rlamc_total_finishes, 1, memory_order_relaxed);
    key = rlamc_finish_key(game, rlamc_board_hash(game_get_board(game)));
    slot = key & (((uint64_t)1 << RLAMC_FINISH_CACHE_BITS) - 1);
    if (worker->finish_keys[slot] == key) {
      atomic_fetch_add_explicit(&rlamc_total_finish_hits, 1,
                                memory_order_relaxed);
      const Equity on_turn_points = worker->finish_points[2 * slot];
      const Equity off_turn_points = worker->finish_points[2 * slot + 1];
      const Equity on_turn_spread =
          on_turn_score + on_turn_points - off_turn_score - off_turn_points;
      *spread = on_turn == mover ? on_turn_spread : -on_turn_spread;
      return true;
    }
  }
  for (int extra = 0; extra < RLAMC_FINISH_MAX_PLIES && !game_over(game);
       extra++) {
    play_move(rlamc_top_play(worker, game, RLAMC_FINISH_PLY, carry), game,
              NULL);
  }
  if (!game_over(game)) {
    return false;
  }
  if (cacheable) {
    worker->finish_keys[slot] = key;
    worker->finish_points[2 * slot] =
        player_get_score(game_get_player(game, on_turn)) - on_turn_score;
    worker->finish_points[2 * slot + 1] =
        player_get_score(game_get_player(game, 1 - on_turn)) - off_turn_score;
  }
  *spread = player_get_score(game_get_player(game, mover)) -
            player_get_score(game_get_player(game, 1 - mover));
  return true;
}

// One candidate's scenarios for the pre-endgame rule: the tiles the player
// on turn can't see, by letter, less those a scenario has dealt so far; the
// tiles the candidate draws and those left in the bag after it, in the
// bag's order; and the weighted sum of the scenarios' utilities.
typedef struct RlamcPegScenarios {
  uint8_t unseen[MAX_ALPHABET_SIZE];
  int ld_size;
  int mover;
  int drawn_count;
  int remaining_count;
  MachineLetter drawn[RLAMC_PEG_BAG];
  MachineLetter remaining[RLAMC_PEG_BAG];
  double weight_sum;
  double utility_sum;
  // Only every stride-th scenario, in the order dealt, is played out;
  // dealt counts them.
  int stride;
  int dealt;
} RlamcPegScenarios;

// Plays out one scenario of the candidate in worker->peg_template: the
// candidate's draw and the bag are scenarios's, and the other player holds
// the rest of the unseen tiles. Each play is the top static play, as far as
// the end of the game. Returns the utility for the mover.
static double rlamc_peg_playout(RlamcWorker *worker, const RlamcEval *eval,
                                const RlamcPegScenarios *scenarios) {
  Game *game = worker->peg_game;
  game_copy(game, worker->peg_template);
  game_set_backup_mode(game, BACKUP_MODE_OFF);
  const int mover = scenarios->mover;
  Rack *other_rack = player_get_rack(game_get_player(game, 1 - mover));
  Rack *mover_rack = player_get_rack(game_get_player(game, mover));
  rack_reset(other_rack);
  for (int ml = 0; ml < scenarios->ld_size; ml++) {
    for (int count = 0; count < scenarios->unseen[ml]; count++) {
      rack_add_letter(other_rack, (MachineLetter)ml);
    }
  }
  bag_set_to_tiles(game_get_bag(game), scenarios->remaining,
                   scenarios->remaining_count);
  for (int tile_idx = 0; tile_idx < scenarios->drawn_count; tile_idx++) {
    rack_add_letter(mover_rack, scenarios->drawn[tile_idx]);
  }
  // The candidate was played without its draw, which may have ended the
  // game: a rack emptied before the draw refills it, and a scoreless ending
  // costs each player the tiles this scenario left it (as in peg.c).
  if (game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS) {
    const LetterDistribution *ld = game_get_ld(game);
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      Player *player = game_get_player(game, player_idx);
      player_add_to_score(
          player, calculate_end_rack_penalty(player_get_rack(player), ld));
    }
  } else if (!rack_is_empty(mover_rack)) {
    game_set_game_end_reason(game, GAME_END_REASON_NONE);
  }
  for (int ply = 0; ply < RLAMC_FINISH_MAX_PLIES && !game_over(game); ply++) {
    play_move(get_top_equity_move(game, worker->peg_reply_list), game, NULL);
  }
  if (game_get_game_end_reason(game) != GAME_END_REASON_NONE) {
    const Equity spread = player_get_score(game_get_player(game, mover)) -
                          player_get_score(game_get_player(game, 1 - mover));
    return rlamc_ended_score(eval, spread);
  }
  return rlamc_score(eval, game, mover, 0);
}

// Deals the tiles left in the bag after the candidate's draw, in the bag's
// order from position tile_idx on, each scenario weighted by the ways its
// tiles can be taken from the unseen ones, and plays each out.
static void rlamc_peg_deal_remaining(RlamcWorker *worker, const RlamcEval *eval,
                                     RlamcPegScenarios *scenarios,
                                     const int tile_idx, const double weight) {
  if (tile_idx >= scenarios->remaining_count || tile_idx >= RLAMC_PEG_BAG) {
    if (scenarios->dealt++ % scenarios->stride != 0) {
      return;
    }
    scenarios->utility_sum +=
        weight * rlamc_peg_playout(worker, eval, scenarios);
    scenarios->weight_sum += weight;
    return;
  }
  for (int ml = 0; ml < scenarios->ld_size; ml++) {
    const int count = scenarios->unseen[ml];
    if (count == 0) {
      continue;
    }
    scenarios->unseen[ml]--;
    scenarios->remaining[tile_idx] = (MachineLetter)ml;
    rlamc_peg_deal_remaining(worker, eval, scenarios, tile_idx + 1,
                             weight * count);
    scenarios->unseen[ml]++;
  }
}

// Deals the tiles the candidate draws, whose order does not matter, as
// letters in increasing order from first_ml, from position tile_idx on: the
// weight of a draw is the number of ways its tiles can be taken from the
// unseen ones. Then deals the bag.
static void rlamc_peg_deal_drawn(RlamcWorker *worker, const RlamcEval *eval,
                                 RlamcPegScenarios *scenarios,
                                 const int tile_idx, const int first_ml,
                                 const double weight) {
  if (tile_idx >= scenarios->drawn_count || tile_idx >= RLAMC_PEG_BAG) {
    rlamc_peg_deal_remaining(worker, eval, scenarios, 0, weight);
    return;
  }
  for (int ml = first_ml; ml < scenarios->ld_size; ml++) {
    const int count = scenarios->unseen[ml];
    if (count == 0) {
      continue;
    }
    // The copies of ml drawn so far are the last ones dealt, so this makes
    // the weight of drawing d copies count * (count - 1) ... / d!.
    int copies = 1;
    while (copies <= tile_idx &&
           scenarios->drawn[tile_idx - copies] == (MachineLetter)ml) {
      copies++;
    }
    scenarios->unseen[ml]--;
    scenarios->drawn[tile_idx] = (MachineLetter)ml;
    rlamc_peg_deal_drawn(worker, eval, scenarios, tile_idx + 1, ml,
                         weight * count / copies);
    scenarios->unseen[ml]++;
  }
}

// The key of a pre-endgame decision in game: the finish's key (the board,
// the rack of the player on turn, which player that is and the scoreless
// turns; the tiles that player can't see follow from them), the bag's size
// and the spread, which with them fix the play the rule chooses.
static uint64_t rlamc_peg_key(const Game *game) {
  const int on_turn = game_get_player_on_turn_index(game);
  const Equity spread = player_get_score(game_get_player(game, on_turn)) -
                        player_get_score(game_get_player(game, 1 - on_turn));
  uint64_t key =
      rlamc_mix(rlamc_finish_key(game, rlamc_board_hash(game_get_board(game))) ^
                0xD6E8FEB86659FD93ULL);
  key = rlamc_mix(key ^ (uint64_t)bag_get_letters(game_get_bag(game)));
  key = rlamc_mix(key ^ (uint64_t)(int64_t)spread);
  return key | 1ULL;
}

// Makes the worker's pre-endgame games, lists and cache, if not yet made.
static void rlamc_peg_prepare(RlamcWorker *worker, const Game *game) {
  if (worker->peg_template != NULL) {
    return;
  }
  worker->peg_template = game_duplicate(game);
  worker->peg_game = game_duplicate(game);
  worker->peg_list = move_list_create(RLAMC_PEG_MAX_CANDIDATES);
  worker->peg_reply_list = move_list_create(1);
  worker->peg_keys =
      calloc_or_die((size_t)1 << RLAMC_PEG_CACHE_BITS, sizeof(uint64_t));
  worker->peg_moves =
      malloc_or_die(sizeof(Move) * ((size_t)1 << RLAMC_PEG_CACHE_BITS));
}

// The pre-endgame rule's value of candidate from every stride-th of its
// scenarios (see rlamc_pre_endgame_value, which takes them all).
static double rlamc_peg_value(RlamcWorker *worker, const RlamcEval *eval,
                              const Game *game, const Move *candidate,
                              const int stride) {
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  if (bag_tiles < 1 || bag_tiles > RLAMC_PEG_BAG) {
    log_fatal("the pre-endgame rule needs 1 to %d tiles in the bag, not %d",
              RLAMC_PEG_BAG, bag_tiles);
  }
  rlamc_peg_prepare(worker, game);
  // The tiles the player on turn can't see: the bag and the other rack.
  RlamcPegScenarios scenarios;
  const int mover = game_get_player_on_turn_index(game);
  scenarios.mover = mover;
  scenarios.ld_size = ld_get_size(game_get_ld(game));
  memset(scenarios.unseen, 0, sizeof(scenarios.unseen));
  MachineLetter bag_letters[RLAMC_PEG_BAG];
  const int bag_count = bag_peek_tiles(game_get_bag(game), bag_letters);
  for (int tile_idx = 0; tile_idx < bag_count; tile_idx++) {
    scenarios.unseen[bag_letters[tile_idx]]++;
  }
  const Rack *other_rack = player_get_rack(game_get_player(game, 1 - mover));
  for (int ml = 0; ml < scenarios.ld_size; ml++) {
    scenarios.unseen[ml] += (uint8_t)rack_get_letter(other_rack, ml);
  }
  game_copy(worker->peg_template, game);
  game_set_backup_mode(worker->peg_template, BACKUP_MODE_OFF);
  play_move_without_drawing_tiles(candidate, worker->peg_template);
  int drawn = 0;
  if (move_get_type(candidate) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    drawn = move_get_tiles_played(candidate);
  }
  if (drawn > bag_tiles) {
    drawn = bag_tiles;
  }
  scenarios.drawn_count = drawn;
  scenarios.remaining_count = bag_tiles - drawn;
  scenarios.weight_sum = 0.0;
  scenarios.utility_sum = 0.0;
  scenarios.stride = stride;
  scenarios.dealt = 0;
  // As PEG does, each playout's utility is its win% alone (RLAMC.md row 116:
  // the sim's utility chose the same).
  RlamcEval win_eval = *eval;
  win_eval.utility_w_winpct = 1.0;
  win_eval.utility_w_spread = 0.0;
  rlamc_peg_deal_drawn(worker, &win_eval, &scenarios, 0, 0, 1.0);
  return scenarios.utility_sum / scenarios.weight_sum;
}

double rlamc_pre_endgame_value(RlamcWorker *worker, const RlamcEval *eval,
                               const Game *game, const Move *candidate) {
  return rlamc_peg_value(worker, eval, game, candidate, 1);
}

// A screen score of 1 cannot be beaten. Such plays are already in
// finalist order as we visit them (ties go to the earlier play). Score
// them exactly now and rank only the remaining plays after the screen.
static int rlamc_peg_best_play(RlamcWorker *worker, const RlamcEval *eval,
                               const Game *game, const int count,
                               const int bag_tiles) {
  const bool screen = bag_tiles > 1 && count > RLAMC_PEG_FINAL;
  const int num_finalists = screen ? RLAMC_PEG_FINAL : count;
  double screened[RLAMC_PEG_MAX_CANDIDATES];
  int order[RLAMC_PEG_MAX_CANDIDATES];
  int pending_count = 0;
  int num_evaluated = 0;
  int best_idx = 0;
  double best_utility = -INFINITY;
  for (int cand_idx = 0; cand_idx < count; cand_idx++) {
    const Move *candidate = move_list_get_move(worker->peg_list, cand_idx);
    if (screen) {
      screened[cand_idx] =
          rlamc_peg_value(worker, eval, game, candidate, RLAMC_PEG_SCREEN);
      if (screened[cand_idx] < 1.0) {
        order[pending_count++] = cand_idx;
        continue;
      }
    }
    const double utility =
        rlamc_pre_endgame_value(worker, eval, game, candidate);
    if (utility > best_utility) {
      best_utility = utility;
      best_idx = cand_idx;
    }
    num_evaluated++;
    // Only an exact win in every scenario can end the search early.
    if (best_utility == 1.0 || num_evaluated == num_finalists) {
      return best_idx;
    }
  }
  // Fill the remaining slots by screen score, breaking ties by candidate
  // index. Only the unselected suffix of order is read on the next pass.
  for (int slot_idx = 0; slot_idx < num_finalists - num_evaluated; slot_idx++) {
    int best_pending_idx = slot_idx;
    for (int pending_idx = slot_idx + 1; pending_idx < pending_count;
         pending_idx++) {
      const double value = screened[order[pending_idx]];
      const double best = screened[order[best_pending_idx]];
      if (value > best ||
          (value == best && order[pending_idx] < order[best_pending_idx])) {
        best_pending_idx = pending_idx;
      }
    }
    const int cand_idx = order[best_pending_idx];
    order[best_pending_idx] = order[slot_idx];
    const double utility = rlamc_pre_endgame_value(
        worker, eval, game, move_list_get_move(worker->peg_list, cand_idx));
    if (utility > best_utility) {
      best_utility = utility;
      best_idx = cand_idx;
    }
  }
  return best_idx;
}

const Move *rlamc_pre_endgame_play(RlamcWorker *worker, const RlamcArgs *args,
                                   const RlamcEval *eval, const Game *game,
                                   const int ply) {
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  // Only the reply to the candidate: the rule at later plies too was further
  // from the PEG judge (RLAMC.md rows 117 and 120).
  if (!args->levels[0].pre_endgame || bag_tiles < 1 ||
      bag_tiles > RLAMC_PEG_BAG || ply > 0) {
    return NULL;
  }
  rlamc_peg_prepare(worker, game);
  const uint64_t key = rlamc_peg_key(game);
  const uint64_t slot = key & (((uint64_t)1 << RLAMC_PEG_CACHE_BITS) - 1);
  if (worker->peg_keys[slot] == key) {
    move_copy(&worker->peg_chosen, &worker->peg_moves[slot]);
    return &worker->peg_chosen;
  }

  // A list over its capacity drops its worst play, so it keeps the best by
  // static equity, and the pass, whose static equity says nothing here.
  move_list_reset(worker->peg_list);
  const int count =
      lamc_generate_plays(game, worker->peg_list, MOVE_SORT_EQUITY);
  lamc_keep_pass(worker->peg_list);
  const int best_idx =
      rlamc_peg_best_play(worker, eval, game, count, bag_tiles);
  move_copy(&worker->peg_chosen,
            move_list_get_move(worker->peg_list, best_idx));
  worker->peg_keys[slot] = key;
  move_copy(&worker->peg_moves[slot], &worker->peg_chosen);
  return &worker->peg_chosen;
}

// Whether, with an empty bag, every ply of a rollout of worker's search is
// the top static play: no deeper level names any of them.
static bool rlamc_horizon_is_static(const RlamcWorker *worker,
                                    const RlamcSettings *args) {
  const RlamcArgs *rlamc_args = worker->rlamc_args;
  const int inner_level = worker->level + 1;
  if (inner_level >= rlamc_args->depth) {
    return true;
  }
  for (int ply = 0; ply < args->horizon_plies; ply++) {
    if (rlamc_level_applies(&rlamc_args->levels[inner_level], ply)) {
      return false;
    }
  }
  return true;
}

// Draws the rack of player_index, whose tiles are in the bag, so that the
// bag keeps only its split-th tile in letter order and the rack takes the
// rest: split 0 to bag size - 1 lists every way one tile can stay in the bag.
static void rlamc_draw_split(const Game *game, const int player_index,
                             const int split) {
  Bag *bag = game_get_bag(game);
  Rack *rack = player_get_rack(game_get_player(game, player_index));
  const int draw_index = game_get_player_draw_index(game, player_index);
  // One tile in the bag and the rack returned to it.
  MachineLetter tiles[RACK_SIZE + 1];
  const int num_tiles = bag_peek_tiles(bag, tiles);
  int counts[MAX_ALPHABET_SIZE];
  memset(counts, 0, sizeof(counts));
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    counts[tiles[tile_idx]]++;
  }
  int position = 0;
  for (int ml = 0; ml < MAX_ALPHABET_SIZE; ml++) {
    for (int copy = 0; copy < counts[ml]; copy++) {
      if (position != split) {
        bag_draw_letter(bag, (MachineLetter)ml, draw_index);
        rack_add_letter(rack, (MachineLetter)ml);
      }
      position++;
    }
  }
}

// The key of the rest of a rollout from game, just after its candidate, when
// the bag is empty and every play left is static (with -sfinish, to the end):
// the finish's key (see rlamc_finish_key), which fixes the plays, with the
// mover's spread, which with them fixes the rollout's utility: such a
// rollout always ends the game, and an ended game is scored without
// leaves.
static uint64_t rlamc_rollout_key(const Game *game, const int mover) {
  const Equity spread = player_get_score(game_get_player(game, mover)) -
                        player_get_score(game_get_player(game, 1 - mover));
  uint64_t key =
      rlamc_mix(rlamc_finish_key(game, rlamc_board_hash(game_get_board(game))) ^
                0xBF58476D1CE4E5B9ULL);
  key = rlamc_mix(key ^ (uint64_t)(int64_t)spread);
  return key | 1ULL;
}

// The tiles of player_index's known rack from phonies that they still hold,
// in known_held; false, leaving it unset, when they have none known. Their
// later plays may have spent some of the known tiles.
static bool rlamc_known_held(const Game *game, const int player_index,
                             Rack *known_held) {
  const Player *player = game_get_player(game, player_index);
  const Rack *known = player_get_known_rack_from_phonies(player);
  if (rack_is_empty(known)) {
    return false;
  }
  const Rack *rack = player_get_rack(player);
  const int dist_size = rack_get_dist_size(known);
  rack_set_dist_size_and_reset(known_held, dist_size);
  for (int ml = 0; ml < dist_size; ml++) {
    const int known_count = rack_get_letter(known, (MachineLetter)ml);
    const int held_count = rack_get_letter(rack, (MachineLetter)ml);
    const int count = known_count < held_count ? known_count : held_count;
    if (count > 0) {
      rack_add_letters(known_held, (MachineLetter)ml, count);
    }
  }
  return !rack_is_empty(known_held);
}

// One recursive rollout of candidate from worker's game, whose other player's
// rack is drawn again from sample_seed's shuffle. Returns its utility for the
// player on turn, and leaves the game as it found it, apart from the other
// player's rack and the order of the bag.
static double rlamc_rollout(RlamcWorker *worker, const RlamcSettings *args,
                            const RlamcEval *eval, const Move *candidate,
                            const uint64_t sample_seed, const int split,
                            BestMoveCarry *carry) {
  Game *game = worker->game;
  const bool finish = eval->finish_endgame && !args->skip_finish;
  const int mover = game_get_player_on_turn_index(game);
  const int other = 1 - mover;
  // The tiles the mover knows the other player holds (a phony's, taken
  // back) are dealt them in every rollout, as many as they still hold.
  Rack known_held;
  const bool deals_known = rlamc_known_held(game, other, &known_held);
  const bool infers = rlamc_infers_other(worker, game);
  return_rack_to_bag(game, other);
  game_seed(game, sample_seed);
  if (split >= 0) {
    rlamc_draw_split(game, other, split);
  } else if (infers && rlamc_draw_inferred(worker, game, other, sample_seed,
                                           deals_known ? &known_held : NULL)) {
    // Drawn from the sim's inference.
  } else if (deals_known) {
    set_random_rack(game, other, &known_held);
  } else {
    draw_to_full_rack(game, other);
  }

  // The plays of the rollout, and the leave each one kept, for the leftover
  // of the last two.
  Equity leaves[RLAMC_MAX_PLIES + 1];
  int players[RLAMC_MAX_PLIES + 1];
  int num_plays = 0;

  // Each leave is valued with its pool shift, as the sim values the leaves
  // of its rollouts.
  leaves[num_plays] = get_leftover_value_for_move(game, mover, candidate);
  players[num_plays++] = mover;
  game_set_backup_mode(game, BACKUP_MODE_SIMULATION);
  play_move(candidate, game, NULL);
  game_set_backup_mode(game, BACKUP_MODE_OFF);

  // From an empty bag, the rest of a rollout whose plays are all static is a
  // function of rlamc_rollout_key, and its utility is kept in the rollout
  // cache.
  const bool cacheable = finish && !game_over(game) &&
                         bag_get_letters(game_get_bag(game)) == 0 &&
                         rlamc_horizon_is_static(worker, args);
  uint64_t rollout_key = 0;
  uint64_t rollout_slot = 0;
  if (cacheable) {
    if (worker->rollout_keys == NULL) {
      worker->rollout_keys = calloc_or_die(
          (size_t)1 << RLAMC_ROLLOUT_CACHE_BITS, sizeof(uint64_t));
      worker->rollout_values = malloc_or_die(
          sizeof(double) * ((size_t)1 << RLAMC_ROLLOUT_CACHE_BITS));
    }
    atomic_fetch_add_explicit(&rlamc_total_static_rollouts, 1,
                              memory_order_relaxed);
    rollout_key = rlamc_rollout_key(game, mover);
    rollout_slot =
        rollout_key & (((uint64_t)1 << RLAMC_ROLLOUT_CACHE_BITS) - 1);
    if (worker->rollout_keys[rollout_slot] == rollout_key) {
      atomic_fetch_add_explicit(&rlamc_total_rollout_hits, 1,
                                memory_order_relaxed);
      const double cached = worker->rollout_values[rollout_slot];
      game_unplay_last_move(game);
      return cached;
    }
  }

  for (int ply = 0; ply < args->horizon_plies; ply++) {
    if (game_over(game)) {
      break;
    }
    const int on_turn = game_get_player_on_turn_index(game);
    const Move *play =
        rlamc_ply_play(worker, eval, game, ply, sample_seed, carry);
    leaves[num_plays] = get_leftover_value_for_move(game, on_turn, play);
    players[num_plays++] = on_turn;
    // As in the sim's rollouts: the last ply's cross-sets are read only by a
    // finish, which runs only when this play's draw empties the bag.
    if (ply == args->horizon_plies - 1 &&
        !(finish && bag_letters_after_play(game_get_bag(game), play) == 0)) {
      play_move_no_cross_set_update(play, game, NULL);
    } else {
      play_move(play, game, NULL);
    }
  }
  Equity leftover = 0;
  for (int play_idx = num_plays >= 2 ? num_plays - 2 : 0; play_idx < num_plays;
       play_idx++) {
    leftover +=
        players[play_idx] == mover ? leaves[play_idx] : -leaves[play_idx];
  }
  // As the sim's rollouts do (see SimArgs.finish_endgame): play on to the
  // end when the bag is empty, and score the result.
  double utility = 0.0;
  Equity final_spread = 0;
  if (finish && !game_over(game) && bag_get_letters(game_get_bag(game)) == 0 &&
      rlamc_finish(worker, game, mover, carry, &final_spread)) {
    utility = rlamc_ended_score(eval, final_spread);
  } else {
    utility = rlamc_score(eval, game, mover, leftover);
  }
  if (cacheable) {
    worker->rollout_keys[rollout_slot] = rollout_key;
    worker->rollout_values[rollout_slot] = utility;
  }
  game_unplay_last_move(game);
  return utility;
}

// Chooses among the worker's candidates by plain recursive rollouts, from the
// position in the worker's game.
static const Move *rlamc_choose_plain(RlamcWorker *worker,
                                      const RlamcSettings *args,
                                      const RlamcEval *eval,
                                      const uint64_t seed,
                                      BestMoveCarry *carry) {
  const int num_candidates = worker->num_candidates;
  for (int cand_idx = 0; cand_idx < num_candidates; cand_idx++) {
    worker->means[cand_idx] = 0.0;
  }
  uint64_t samples = 0;
  for (int round = 0; round < args->num_samples; round++) {
    const uint64_t sample_seed = rlamc_mix(seed + (uint64_t)round);
    for (int cand_idx = 0; cand_idx < num_candidates; cand_idx++) {
      worker->means[cand_idx] +=
          rlamc_rollout(worker, args, eval, &worker->candidates[cand_idx],
                        sample_seed, -1, carry);
      samples++;
    }
  }
  atomic_fetch_add_explicit(&rlamc_total_samples, samples,
                            memory_order_relaxed);
  int best = -1;
  double best_value = 0.0;
  for (int cand_idx = 0; cand_idx < num_candidates; cand_idx++) {
    worker->means[cand_idx] /= args->num_samples;
    const double value = worker->means[cand_idx];
    if (best < 0 || value > best_value) {
      best = cand_idx;
      best_value = value;
    }
  }
  if (best != 0) {
    atomic_fetch_add_explicit(&rlamc_total_switched, 1, memory_order_relaxed);
  }
  move_copy(&worker->chosen, &worker->candidates[best]);
  return &worker->chosen;
}

// Plays with the same embedding row, such as anagrams or blank designations
// on the same squares, are one point to the Gaussian process, which predicts
// the same residual for each whatever its own rollouts say. So that the
// search chooses between them by their own rollouts, each such play's
// posterior is moved by how far its own value (gp_values, before the prior
// line is taken off) lies from the precision-weighted value of the plays
// sharing its row: the value the process sees at that row. A play alone at
// its row is not moved.
//
// Only when the bag is empty: the other rack is then known and every
// rollout of a play gives its exact value. With tiles in the bag a twin's
// mean is a few noisy rollouts, often on seeds its twin did not draw, and
// the offset, which nothing shrinks as the process shrinks every other
// play's own deviation, mostly rewards the twin with the luckier rollouts:
// measured at two real positions, it chose worse plays at every bag from 1
// to 7 (at 55430, by 2.17 win%, SE 0.15), and better ones only at an empty
// bag.
static void rlamc_set_twin_offsets(RlamcWorker *worker, const int num_columns) {
  const int num_evaluated = worker->num_evaluated;
  if (bag_get_letters(game_get_bag(worker->game)) > 0) {
    for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
      worker->twin_offsets[eval_idx] = 0.0;
    }
    return;
  }
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    const double *row = worker->gp_points + (ptrdiff_t)eval_idx * num_columns;
    double weight_sum = 0.0;
    double value_sum = 0.0;
    int num_twins = 0;
    for (int other_idx = 0; other_idx < num_evaluated; other_idx++) {
      if (memcmp(row, worker->gp_points + (ptrdiff_t)other_idx * num_columns,
                 sizeof(double) * (size_t)num_columns) != 0) {
        continue;
      }
      const double weight = 1.0 / worker->gp_noise[other_idx];
      weight_sum += weight;
      value_sum += weight * worker->gp_values[other_idx];
      num_twins++;
    }
    worker->twin_offsets[eval_idx] =
        num_twins > 1 ? worker->gp_values[eval_idx] - value_sum / weight_sum
                      : 0.0;
  }
}

// The LAMC search's surrogate of the evaluated plays
// (RlamcSettings.lamc_search), as Phase 1's (lamc_fit): a prior mean linear in
// static equity with a slope of at least 0, fit by least squares weighted by
// each mean's precision, and a Gaussian process of the residuals whose length
// scale and signal variance are chosen by marginal likelihood.
static void rlamc_prepare_fit(RlamcWorker *worker, const int num_columns) {
  const int num_evaluated = worker->num_evaluated;
  double pooled_squares = 0.0;
  double pooled_dof = 0.0;
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    const int play_idx = worker->evaluated[eval_idx];
    worker->gp_values[eval_idx] = lamc_pool_samples(
        worker->play_counts[play_idx], worker->play_sums[play_idx],
        worker->play_squares[play_idx], &pooled_squares, &pooled_dof);
    memcpy(worker->gp_points + (ptrdiff_t)eval_idx * num_columns,
           worker->embedding + (ptrdiff_t)play_idx * num_columns,
           sizeof(double) * num_columns);
  }
  const double rollout_variance =
      lamc_pooled_rollout_variance(pooled_squares, pooled_dof);
  for (int eval_idx = 0; eval_idx < num_evaluated; eval_idx++) {
    worker->gp_noise[eval_idx] =
        rollout_variance /
        (double)worker->play_counts[worker->evaluated[eval_idx]];
  }
  // The twin offsets read the plays' own values, before the line is taken
  // off them.
  rlamc_set_twin_offsets(worker, num_columns);
  lamc_fit_prior_line(worker->static_equity, worker->evaluated,
                      worker->gp_noise, num_evaluated, worker->gp_values,
                      &worker->mean_intercept, &worker->mean_slope);
  if (worker->gp_num_dims != num_columns) {
    gp_destroy(worker->gp);
    worker->gp = gp_create(RLAMC_MAX_EVALUATED, num_columns);
    worker->gp_num_dims = num_columns;
  }
  for (int column = 0; column < num_columns; column++) {
    worker->inverse_length_scales[column] = 1.0 / RLAMC_LENGTH_SCALE;
  }
}

static bool rlamc_fit(RlamcWorker *worker) {
  worker->final_fit_pending = false;
  return gp_fit_by_likelihood(
      worker->gp, GP_KERNEL_MATERN52, worker->inverse_length_scales,
      rlamc_length_multiples,
      (int)(sizeof(rlamc_length_multiples) / sizeof(rlamc_length_multiples[0])),
      worker->gp_points, worker->gp_values, worker->gp_noise,
      worker->num_evaluated);
}

// The surrogate's posterior mean and variance at play play_idx, an evaluated
// play's mean moved by its twin offset (rlamc_set_twin_offsets).
static void rlamc_posterior(RlamcWorker *worker, const int num_columns,
                            const int play_idx, double *mean,
                            double *variance) {
  double residual = 0.0;
  gp_predict(worker->gp, worker->embedding + (ptrdiff_t)play_idx * num_columns,
             &residual, variance);
  const int eval_idx = worker->eval_index[play_idx];
  *mean = worker->mean_intercept +
          worker->mean_slope * worker->static_equity[play_idx] + residual +
          (eval_idx >= 0 ? worker->twin_offsets[eval_idx] : 0.0);
}

// Gives each play in pool samples_each more recursive rollouts. A play's n-th
// rollout uses the n-th seed, the same for every play: common random numbers.
static uint64_t rlamc_sample_pool(RlamcWorker *worker,
                                  const RlamcSettings *args,
                                  const RlamcEval *eval, const int *pool,
                                  const int pool_count, const int samples_each,
                                  const uint64_t seed, BestMoveCarry *carry) {
  uint64_t samples = 0;
  for (int pool_idx = 0; pool_idx < pool_count; pool_idx++) {
    const int play_idx = pool[pool_idx];
    if (worker->play_counts[play_idx] == 0 &&
        worker->num_evaluated < RLAMC_MAX_EVALUATED) {
      worker->eval_index[play_idx] = worker->num_evaluated;
      worker->evaluated[worker->num_evaluated++] = play_idx;
    }
    // With every split to play, a play takes each once, and no more.
    const int wanted = worker->num_splits > 0
                           ? worker->num_splits - worker->play_counts[play_idx]
                           : samples_each;
    for (int sample = 0; sample < wanted; sample++) {
      const int split =
          worker->num_splits > 0 ? worker->play_counts[play_idx] : -1;
      const double value = rlamc_rollout(
          worker, args, eval,
          move_list_get_move(worker->candidate_list, play_idx),
          rlamc_mix(seed + (uint64_t)worker->play_counts[play_idx]), split,
          carry);
      worker->play_sums[play_idx] += value;
      worker->play_squares[play_idx] += value * value;
      worker->play_counts[play_idx]++;
      samples++;
    }
  }
  return samples;
}

// Sets worker->upper_bounds to each unevaluated play's upper confidence
// bound, for the wanted plays of highest bound to be picked from: plays that
// cannot be among them are left at -INFINITY without being predicted. A
// play's bound is at most its prior mean plus the process's bounds on the
// residual mean and variance, so plays are visited by prior mean, highest
// first, until even that is below the wanted-th highest bound found.
static void rlamc_set_upper_bounds(RlamcWorker *worker, const int num_columns,
                                   const int count, const int wanted) {
  for (int play_idx = 0; play_idx < count; play_idx++) {
    worker->upper_bounds[play_idx] = -INFINITY;
  }
  if (wanted <= 0) {
    return;
  }
  double mean_bound = 0.0;
  double variance_bound = 0.0;
  gp_get_bounds(worker->gp, &mean_bound, &variance_bound);
  double excess =
      mean_bound +
      RLAMC_UCB_BETA * sqrt(variance_bound > 0.0 ? variance_bound : 0.0);
  // Room for rounding in sums taken in another order.
  excess += RLAMC_BOUND_SLACK * (1.0 + fabs(excess));
  // The wanted highest bounds so far, highest first.
  double top[RLAMC_MAX_POOL_SIZE];
  int num_top = 0;
  const int kept_top =
      wanted < RLAMC_MAX_POOL_SIZE ? wanted : RLAMC_MAX_POOL_SIZE;
  for (int rank = 0; rank < count; rank++) {
    const int play_idx = worker->equity_order[rank].play_idx;
    if (worker->play_counts[play_idx] > 0) {
      continue;
    }
    const double prior = worker->mean_intercept +
                         worker->mean_slope * worker->static_equity[play_idx];
    if (num_top == kept_top && prior + excess < top[kept_top - 1]) {
      break;
    }
    double mean = 0.0;
    double variance = 0.0;
    rlamc_posterior(worker, num_columns, play_idx, &mean, &variance);
    const double bound =
        mean + RLAMC_UCB_BETA * sqrt(variance > 0.0 ? variance : 0.0);
    worker->upper_bounds[play_idx] = bound;
    if (num_top < kept_top || bound > top[num_top - 1]) {
      int insert_at = num_top < kept_top ? num_top : kept_top - 1;
      while (insert_at > 0 && top[insert_at - 1] < bound) {
        top[insert_at] = top[insert_at - 1];
        insert_at--;
      }
      top[insert_at] = bound;
      if (num_top < kept_top) {
        num_top++;
      }
    }
  }
}

// RlamcSettings.bingo_seeds: puts in the last num_seeds places of the first
// pool, pool[0..pool_count - 1], the plays not already in it after which the
// opponent's bingo probability is lowest, ties to the higher static equity.
// The plays are visited in static equity order, and a play whose lower bound
// (the bingos of the lanes it leaves alone) cannot beat the num_seeds best so
// far is not searched; the plays chosen are those a search of every play
// would choose. Places of the static seeds are never taken. Needs
// worker->equity_order.
static void rlamc_seed_bingo_blocks(RlamcWorker *worker, const Game *game,
                                    const int num_seeds, int *pool,
                                    const int pool_count) {
  int wanted = num_seeds;
  if (wanted > pool_count - RLAMC_STATIC_SEEDS) {
    wanted = pool_count - RLAMC_STATIC_SEEDS;
  }
  if (wanted <= 0) {
    return;
  }
  if (worker->bingo_odds == NULL) {
    worker->bingo_odds = bingo_odds_create();
    worker->bingo_game = game_duplicate(game);
  }
  BingoOdds *odds = worker->bingo_odds;
  if (!bingo_odds_prepare(odds, game)) {
    return;
  }
  const MoveList *plays = worker->candidate_list;
  const int count = move_list_get_count(plays);
  const Board *board = game_get_board(game);
  int best_plays[RLAMC_MAX_BINGO_SEEDS];
  double best_odds[RLAMC_MAX_BINGO_SEEDS];
  int num_best = 0;
  for (int order_idx = 0; order_idx < count; order_idx++) {
    const int play_idx = worker->equity_order[order_idx].play_idx;
    if (worker->picked[play_idx]) {
      continue;
    }
    const Move *play = move_list_get_move(plays, play_idx);
    const uint64_t changed = bingo_odds_changed_lanes(board, play);
    // Only a play that beats the worst kept one joins: equals came earlier
    // in static equity order.
    const double to_beat = num_best == wanted ? best_odds[num_best - 1] : 2.0;
    if (bingo_odds_lower_bound(odds, changed) >= to_beat) {
      continue;
    }
    double play_odds = bingo_odds_base(odds);
    if (changed != 0) {
      game_copy(worker->bingo_game, game);
      game_set_backup_mode(worker->bingo_game, BACKUP_MODE_OFF);
      play_move_without_drawing_tiles(play, worker->bingo_game);
      play_odds = bingo_odds_after_play(odds, worker->bingo_game, changed);
    }
    if (play_odds >= to_beat) {
      continue;
    }
    int insert_idx = num_best < wanted ? num_best : wanted - 1;
    while (insert_idx > 0 && play_odds < best_odds[insert_idx - 1]) {
      best_plays[insert_idx] = best_plays[insert_idx - 1];
      best_odds[insert_idx] = best_odds[insert_idx - 1];
      insert_idx--;
    }
    best_plays[insert_idx] = play_idx;
    best_odds[insert_idx] = play_odds;
    if (num_best < wanted) {
      num_best++;
    }
  }
  for (int seed_idx = 0; seed_idx < num_best; seed_idx++) {
    const int slot = pool_count - 1 - seed_idx;
    worker->picked[pool[slot]] = false;
    pool[slot] = best_plays[seed_idx];
    worker->picked[best_plays[seed_idx]] = true;
  }
}

// Chooses by a LAMC search over every generated play of the position in
// game (RlamcSettings.lamc_search): a first pool of the best static plays,
// plays spread over the play embedding and, with 1 to
// RlamcSettings.bingo_bag tiles in the bag, the bingo seeds, then rounds in
// which the surrogate's best plays are kept and the rest of the pool is the
// unevaluated plays with the highest upper confidence bounds.
static const Move *rlamc_choose_lamc(RlamcWorker *worker,
                                     const RlamcSettings *level,
                                     const RlamcEval *eval, const Game *game,
                                     const uint64_t seed,
                                     BestMoveCarry *carry) {
  worker->final_fit_pending = false;
  worker->num_evaluated = 0;
  // At an empty bag, RLAMC_EMPTY_BAG_SAMPLES and RLAMC_EMPTY_BAG_POOL_SIZE
  // take the place of the level's rollouts a play and pool size.
  const RlamcSettings *args = level;
  RlamcSettings empty_bag_level;
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  const bool empty_bag = bag_tiles == 0;
  worker->num_splits = 0;
  // Splits list every tile the bag could keep, so the other player's known
  // tiles (a phony's, taken back), which only some of them deal, rule them
  // out: those rollouts deal the known tiles at random instead.
  const int other = 1 - game_get_player_on_turn_index(game);
  Rack known_held;
  // Splits are equally likely, so they also give way to the sim's inference
  // (RlamcSettings.infer_other), which weighs the other rack.
  if (bag_tiles == 1 && level->split_rollouts &&
      !rlamc_known_held(game, other, &known_held) &&
      !rlamc_infers_other(worker, game)) {
    worker->num_splits =
        bag_tiles +
        rack_get_total_letters(player_get_rack(game_get_player(game, other)));
  }
  const bool exact_means = empty_bag || worker->num_splits > 0;
  if (empty_bag) {
    empty_bag_level = *level;
    empty_bag_level.num_samples = RLAMC_EMPTY_BAG_SAMPLES;
    empty_bag_level.pool_size = RLAMC_EMPTY_BAG_POOL_SIZE;
    args = &empty_bag_level;
  }
  const MoveList *plays = worker->candidate_list;
  const int count = move_list_get_count(plays);
  if (count <= 1) {
    move_copy(&worker->chosen, move_list_get_move(plays, 0));
    return &worker->chosen;
  }
  game_copy(worker->game, game);
  const int num_columns = rlamc_embed(worker, game);
  if (num_columns > RLAMC_MAX_COLUMNS) {
    log_fatal("the play embedding has more columns than RLAMC search holds");
  }
  for (int play_idx = 0; play_idx < count; play_idx++) {
    worker->play_sums[play_idx] = 0.0;
    worker->play_squares[play_idx] = 0.0;
    worker->play_counts[play_idx] = 0;
    worker->eval_index[play_idx] = -1;
  }
  for (int play_idx = 0; play_idx < count; play_idx++) {
    worker->equity_order[play_idx].equity = worker->static_equity[play_idx];
    worker->equity_order[play_idx].play_idx = play_idx;
  }
  qsort(worker->equity_order, (size_t)count, sizeof(RlamcEquityRank),
        rlamc_equity_rank_compare);
  // The first pool: the best RLAMC_STATIC_SEEDS plays by static equity, then
  // each time the play farthest from those already picked.
  int pool[RLAMC_MAX_POOL_SIZE];
  int pool_count = lamc_farthest_points(
      worker->embedding, count, num_columns, NULL,
      args->pool_size < count ? args->pool_size : count, RLAMC_STATIC_SEEDS,
      worker->min_distance, worker->picked, pool);
  const int bag = bag_get_letters(game_get_bag(game));
  if (args->bingo_seeds > 0 && bag >= 1 && bag <= args->bingo_bag) {
    rlamc_seed_bingo_blocks(worker, game, args->bingo_seeds, pool, pool_count);
  }
  uint64_t samples = 0;
  bool fitted = false;
  for (int round = 0; round < args->rounds; round++) {
    samples += rlamc_sample_pool(worker, args, eval, pool, pool_count,
                                 args->num_samples, seed, carry);
    rlamc_prepare_fit(worker, num_columns);
    // Earlier rounds use the posterior to propose the next pool. With an
    // empty bag the final choice uses exact means, so defer the last fit
    // until a caller requests the posterior.
    if (exact_means && round == args->rounds - 1) {
      worker->final_fit_pending = true;
      break;
    }
    fitted = rlamc_fit(worker);
    if (round == args->rounds - 1 || !fitted) {
      break;
    }
    // Keep the best by the surrogate's mean.
    for (int play_idx = 0; play_idx < count; play_idx++) {
      worker->picked[play_idx] = false;
    }
    pool_count = 0;
    double eval_means[RLAMC_MAX_EVALUATED];
    for (int eval_idx = 0; eval_idx < worker->num_evaluated; eval_idx++) {
      rlamc_posterior(worker, num_columns, worker->evaluated[eval_idx],
                      &eval_means[eval_idx], NULL);
    }
    for (int kept = 0; kept < RLAMC_KEEP && kept < worker->num_evaluated;
         kept++) {
      int best = -1;
      double best_mean = -INFINITY;
      for (int eval_idx = 0; eval_idx < worker->num_evaluated; eval_idx++) {
        const int play_idx = worker->evaluated[eval_idx];
        if (worker->picked[play_idx]) {
          continue;
        }
        const double mean = eval_means[eval_idx];
        if (mean > best_mean) {
          best_mean = mean;
          best = play_idx;
        }
      }
      // No mean above -infinity (a fit predicting only NaN or -infinity):
      // the rest of the pool comes from the upper bounds below.
      if (best < 0) {
        break;
      }
      worker->picked[best] = true;
      pool[pool_count++] = best;
    }
    // The rest: the unevaluated plays of highest upper confidence bound.
    int wanted = 0;
    while (pool_count + wanted < args->pool_size &&
           worker->num_evaluated + pool_count + wanted - RLAMC_KEEP <
               RLAMC_MAX_EVALUATED) {
      wanted++;
    }
    rlamc_set_upper_bounds(worker, num_columns, count, wanted);
    while (pool_count < args->pool_size &&
           worker->num_evaluated + pool_count - RLAMC_KEEP <
               RLAMC_MAX_EVALUATED) {
      int best = -1;
      double best_bound = -INFINITY;
      for (int play_idx = 0; play_idx < count; play_idx++) {
        if (!worker->picked[play_idx] &&
            worker->upper_bounds[play_idx] > best_bound) {
          best_bound = worker->upper_bounds[play_idx];
          best = play_idx;
        }
      }
      if (best < 0) {
        break;
      }
      worker->picked[best] = true;
      pool[pool_count++] = best;
    }
  }
  atomic_fetch_add_explicit(&rlamc_total_samples, samples,
                            memory_order_relaxed);
  atomic_fetch_add_explicit(&rlamc_total_candidates,
                            (uint64_t)worker->num_evaluated,
                            memory_order_relaxed);
  // The best evaluated play by the surrogate's mean, or by its own mean
  // without a fit. With the bag empty, a play's own mean is its exact value
  // (every rollout of it is the same game; see rlamc_set_twin_offsets), and
  // the surrogate, whose rollout variance floor counts the small differences
  // between such values as noise, would pull them toward the static line.
  int best = worker->evaluated[0];
  double best_value = -INFINITY;
  for (int eval_idx = 0; eval_idx < worker->num_evaluated; eval_idx++) {
    const int play_idx = worker->evaluated[eval_idx];
    double value = 0.0;
    if (fitted && !exact_means) {
      rlamc_posterior(worker, num_columns, play_idx, &value, NULL);
    } else {
      value = worker->play_sums[play_idx] / worker->play_counts[play_idx];
    }
    if (value > best_value) {
      best_value = value;
      best = play_idx;
    }
  }
  if (best != 0) {
    atomic_fetch_add_explicit(&rlamc_total_switched, 1, memory_order_relaxed);
  }
  move_copy(&worker->chosen, move_list_get_move(plays, best));
  return &worker->chosen;
}

double rlamc_get_candidate_mean(const RlamcWorker *worker, const int cand_idx) {
  return worker->means[cand_idx];
}

const MoveList *rlamc_get_plays(const RlamcWorker *worker) {
  return worker->candidate_list;
}

int rlamc_get_num_evaluated(const RlamcWorker *worker) {
  return worker->num_evaluated;
}

int rlamc_get_evaluated(const RlamcWorker *worker, const int eval_idx) {
  return worker->evaluated[eval_idx];
}

void rlamc_get_play_samples(const RlamcWorker *worker, const int play_idx,
                            int *count, double *sum, double *squares) {
  *count = worker->play_counts[play_idx];
  *sum = worker->play_sums[play_idx];
  *squares = worker->play_squares[play_idx];
}

double rlamc_get_noise(const RlamcWorker *worker, const int eval_idx) {
  return worker->gp_noise[eval_idx];
}

void rlamc_get_posterior(RlamcWorker *worker, const int play_idx, double *mean,
                         double *variance) {
  if (worker->final_fit_pending) {
    rlamc_fit(worker);
  }
  rlamc_posterior(worker, worker->gp_num_dims, play_idx, mean, variance);
}

int rlamc_get_num_columns(const RlamcWorker *worker) {
  return worker->gp_num_dims;
}

const double *rlamc_get_embedding_row(const RlamcWorker *worker,
                                      const int play_idx) {
  return worker->embedding + (ptrdiff_t)play_idx * worker->gp_num_dims;
}

void rlamc_get_prior_line(const RlamcWorker *worker, double *intercept,
                          double *slope) {
  *intercept = worker->mean_intercept;
  *slope = worker->mean_slope;
}

double rlamc_get_static_equity(const RlamcWorker *worker, const int play_idx) {
  return worker->static_equity[play_idx];
}

// The key of the decision the player on turn in game makes: its board, its
// rack, which player it is, the spread and the scoreless turns. The unseen
// tiles it draws other racks from follow from the board and its rack. When
// its rollouts draw the other rack from the sim's inference
// (rlamc_infers_other), the tiles the other player has played since the sim's
// position too: the board alone does not say which player played them.
static uint64_t rlamc_decision_key(const RlamcWorker *worker,
                                   const Game *game) {
  const int mover = game_get_player_on_turn_index(game);
  uint64_t key = rlamc_board_hash(game_get_board(game));
  const Rack *rack = player_get_rack(game_get_player(game, mover));
  for (int letter = 0; letter < rack_get_dist_size(rack); letter++) {
    key = rlamc_mix(key ^ ((uint64_t)letter << 8) ^
                    (uint64_t)rack_get_letter(rack, (MachineLetter)letter));
  }
  // The other player's known tiles, which its rollouts deal them.
  Rack known_held;
  if (rlamc_known_held(game, 1 - mover, &known_held)) {
    for (int letter = 0; letter < rack_get_dist_size(&known_held); letter++) {
      key = rlamc_mix(
          key ^ ((uint64_t)letter << 16) ^
          ((uint64_t)rack_get_letter(&known_held, (MachineLetter)letter)
           << 24));
    }
  }
  if (rlamc_infers_other(worker, game)) {
    const Rack *played = &worker->infer_played;
    for (int letter = 0; letter < rack_get_dist_size(played); letter++) {
      key = rlamc_mix(
          key ^ ((uint64_t)letter << 28) ^
          ((uint64_t)rack_get_letter(played, (MachineLetter)letter) << 34) ^
          0x5851F42D4C957F2DULL);
    }
  }
  const Equity spread = player_get_score(game_get_player(game, mover)) -
                        player_get_score(game_get_player(game, 1 - mover));
  key = rlamc_mix(key ^ (uint64_t)(int64_t)spread);
  key = rlamc_mix(key ^ ((uint64_t)mover << 40) ^
                  ((uint64_t)game_get_consecutive_scoreless_turns(game) << 48));
  return key | 1ULL;
}

static const Move *rlamc_choose_move_uncached(RlamcWorker *worker,
                                              const RlamcSettings *args,
                                              const RlamcEval *eval,
                                              const Game *game, uint64_t seed,
                                              BestMoveCarry *carry);

const Move *rlamc_choose_move(RlamcWorker *worker, const RlamcArgs *args,
                              const RlamcEval *eval, const Game *game,
                              const uint64_t seed, BestMoveCarry *carry) {
  worker->rlamc_args = args;
  return rlamc_choose_level(worker, eval, game, seed, carry);
}

// The play of a search of the worker's level, from game.
static const Move *rlamc_choose_level(RlamcWorker *worker,
                                      const RlamcEval *eval, const Game *game,
                                      const uint64_t seed,
                                      BestMoveCarry *carry) {
  const RlamcSettings *args = &worker->rlamc_args->levels[worker->level];
  if (!args->decision_cache) {
    return rlamc_choose_move_uncached(worker, args, eval, game, seed, carry);
  }
  if (worker->decision_keys == NULL) {
    worker->decision_keys =
        calloc_or_die((size_t)1 << RLAMC_CACHE_BITS, sizeof(uint64_t));
    worker->decision_moves =
        malloc_or_die(sizeof(Move) * ((size_t)1 << RLAMC_CACHE_BITS));
  }
  // The decision is a function of its key alone, its recursive rollouts' seeds
  // included, so a cached one is the one the search would make again.
  const uint64_t key = rlamc_decision_key(worker, game);
  const uint64_t slot = key & (((uint64_t)1 << RLAMC_CACHE_BITS) - 1);
  if (worker->decision_keys[slot] == key) {
    atomic_fetch_add_explicit(&rlamc_total_decision_hits, 1,
                              memory_order_relaxed);
    move_copy(&worker->chosen, &worker->decision_moves[slot]);
    return &worker->chosen;
  }
  const Move *chosen = rlamc_choose_move_uncached(
      worker, args, eval, game, rlamc_mix(key ^ worker->sim_seed), carry);
  worker->decision_keys[slot] = key;
  move_copy(&worker->decision_moves[slot], chosen);
  return chosen;
}

static const Move *
rlamc_choose_move_uncached(RlamcWorker *worker, const RlamcSettings *args,
                           const RlamcEval *eval, const Game *game,
                           const uint64_t seed, BestMoveCarry *carry) {
  rlamc_generate_candidates(worker, args, game);
  atomic_fetch_add_explicit(&rlamc_total_searches, 1, memory_order_relaxed);
  if (worker->level > 0) {
    atomic_fetch_add_explicit(&rlamc_total_inner_searches, 1,
                              memory_order_relaxed);
  }
  if (args->lamc_search) {
    return rlamc_choose_lamc(worker, args, eval, game, seed, carry);
  }
  atomic_fetch_add_explicit(&rlamc_total_candidates,
                            (uint64_t)worker->num_candidates,
                            memory_order_relaxed);
  if (worker->num_candidates <= 1) {
    move_copy(&worker->chosen, &worker->candidates[0]);
    return &worker->chosen;
  }
  game_copy(worker->game, game);
  return rlamc_choose_plain(worker, args, eval, seed, carry);
}
