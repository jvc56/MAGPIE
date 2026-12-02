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
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "census_rollout.h"
#include "gameplay.h"
#include "gp.h"
#include "lamc_common.h"
#include "move_gen.h"
#include "play_feature_registry.h"
#include "rack_draw.h"
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // Rounds every candidate gets before a race may drop any.
  RLAMC_RACE_MIN_ROUNDS = 2,
  // The shared cache's entries, a power of 2, and the most probes a lookup
  // makes before it gives up and computes the entry again.
  RLAMC_CACHE_BITS = 14,
  RLAMC_CACHE_PROBES = 8,
  // The most tiles a pool holds.
  RLAMC_MAX_POOL = 1024,
  // The most static plies a recursive rollout plays to finish a game, and the
  // ply it tells the census they are (past any the census serves).
  RLAMC_FINISH_MAX_PLIES = 40,
  RLAMC_FINISH_PLY = 1000,
  // The finish cache's and the rollout cache's entries, powers of 2.
  RLAMC_FINISH_CACHE_BITS = 16,
  RLAMC_ROLLOUT_CACHE_BITS = 16,
  // The pre-endgame rule's cache of chosen plays: entries, a power of 2.
  RLAMC_PEG_CACHE_BITS = 14,
};

// The LAMC search's length scale, in standard deviations of each column.
#define RLAMC_LENGTH_SCALE 1.5
// The relative slack on the LAMC search's bound on upper confidence bounds.
#define RLAMC_BOUND_SLACK 1e-9

// One cached reply: the replying player's best play to a board, from one
// sample's racks.
typedef struct RlamcReply {
  // The reply's score plus the value of the leave it keeps.
  Equity equity;
  // After the reply: tiles in the bag, and on the replier's rack.
  uint8_t bag_after;
  uint8_t replier_rack_after;
} RlamcReply;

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
  const RlamcArgs *spec;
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
  // RlamcLevel.endgame_candidates: the game the greedy rule plays its
  // candidates and replies on, its candidates, the reply and the play it
  // chose. Made at the first endgame play.
  Game *endgame_game;
  MoveList *endgame_list;
  MoveList *endgame_reply_list;
  Move endgame_chosen;
  // RlamcLevel.peg_bag: the game a candidate of the pre-endgame rule is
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
  // While the rule's LAMC search runs (RlamcLevel.peg_lamc), the spec whose
  // rule values the search's plays in place of rollouts; NULL otherwise.
  const RlamcArgs *peg_values_spec;
  // Per candidate: whether it is still in the race, and its utility sums.
  bool alive[RLAMC_MAX_CANDIDATES];
  double sums[RLAMC_MAX_CANDIDATES];
  int counts[RLAMC_MAX_CANDIDATES];
  // Per candidate and round: the utilities, for paired differences.
  double *values;
  int values_capacity;
  Move chosen;
  // The shared cache: keys, and num_samples replies per entry.
  uint64_t sim_seed;
  uint64_t *cache_keys;
  RlamcReply *cache_replies;
  int cache_samples;
  // Whether the worker's game holds the search's position.
  bool game_is_current;
  // The census that steers the sim's rollouts, if one does, the thread's
  // worker of it, and the rollout ply of the replies the search plays.
  CensusRolloutWorker *census_worker;
  const CensusRollout *census;
  int reply_ply;
  // The decision cache (RlamcLevel.decision_cache): keys, and the play each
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
  // scratch: the LAMC search's (RlamcLevel.lamc_search).
  bool features[NUMBER_OF_PLAY_FEATURES];
  bool features_ready;
  PlayFeatureCtx feature_ctx;
  double *embedding;
  int embedding_capacity;
  // The capacity of the per-play arrays of the LAMC search below.
  int play_capacity;
  double *min_distance;
  bool *picked;
  // For the LAMC search (RlamcLevel.lamc_search), per generated play: its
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
};

static _Atomic uint64_t rlamc_total_searches;
static _Atomic uint64_t rlamc_total_inner_searches;
static _Atomic uint64_t rlamc_total_samples;
static _Atomic uint64_t rlamc_total_candidates;
static _Atomic uint64_t rlamc_total_switched;
static _Atomic uint64_t rlamc_total_cache_hits;
static _Atomic uint64_t rlamc_total_cache_misses;
static _Atomic uint64_t rlamc_total_decision_hits;
static _Atomic uint64_t rlamc_total_finishes;
static _Atomic uint64_t rlamc_total_finish_hits;
static _Atomic uint64_t rlamc_total_static_rollouts;
static _Atomic uint64_t rlamc_total_rollout_hits;

void rlamc_totals_reset(void) {
  atomic_store(&rlamc_total_searches, 0);
  atomic_store(&rlamc_total_inner_searches, 0);
  atomic_store(&rlamc_total_samples, 0);
  atomic_store(&rlamc_total_candidates, 0);
  atomic_store(&rlamc_total_switched, 0);
  atomic_store(&rlamc_total_cache_hits, 0);
  atomic_store(&rlamc_total_cache_misses, 0);
  atomic_store(&rlamc_total_decision_hits, 0);
  atomic_store(&rlamc_total_finishes, 0);
  atomic_store(&rlamc_total_finish_hits, 0);
  atomic_store(&rlamc_total_static_rollouts, 0);
  atomic_store(&rlamc_total_rollout_hits, 0);
}

RlamcTotals rlamc_get_totals(void) {
  RlamcTotals totals = {
      .searches = atomic_load(&rlamc_total_searches),
      .inner_searches = atomic_load(&rlamc_total_inner_searches),
      .samples = atomic_load(&rlamc_total_samples),
      .candidates = atomic_load(&rlamc_total_candidates),
      .switched = atomic_load(&rlamc_total_switched),
      .cache_hits = atomic_load(&rlamc_total_cache_hits),
      .cache_misses = atomic_load(&rlamc_total_cache_misses),
      .decision_hits = atomic_load(&rlamc_total_decision_hits),
      .finishes = atomic_load(&rlamc_total_finishes),
      .finish_hits = atomic_load(&rlamc_total_finish_hits),
      .static_rollouts = atomic_load(&rlamc_total_static_rollouts),
      .rollout_hits = atomic_load(&rlamc_total_rollout_hits),
  };
  return totals;
}

static RlamcWorker *rlamc_worker_create_level(const Game *game,
                                              CrossSetCache *cross_set_cache,
                                              const int level) {
  RlamcWorker *worker = malloc_or_die(sizeof(RlamcWorker));
  worker->level = level;
  worker->spec = NULL;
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
  worker->endgame_game = NULL;
  worker->endgame_list = NULL;
  worker->endgame_reply_list = NULL;
  worker->peg_template = NULL;
  worker->peg_game = NULL;
  worker->peg_list = NULL;
  worker->peg_reply_list = NULL;
  worker->peg_keys = NULL;
  worker->peg_moves = NULL;
  worker->peg_values_spec = NULL;
  worker->values = NULL;
  worker->values_capacity = 0;
  worker->sim_seed = 0;
  worker->cache_keys = NULL;
  worker->cache_replies = NULL;
  worker->cache_samples = 0;
  worker->game_is_current = false;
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

// With the bag empty, the play of the player on turn in game among its
// candidates best by static equity after which, once the opponent has
// answered with its own best play by static equity, the player's spread is
// highest; an answer that goes out ends the game, and its rack bonus counts.
// Ties go to the better play by static equity. Both racks are known with the
// bag empty, so the choice is a function of the position, as a static play
// is. The play stays valid until the worker's next endgame play.
static const Move *rlamc_endgame_greedy(RlamcWorker *worker, Game *game,
                                        const int candidates) {
  if (worker->endgame_game == NULL) {
    worker->endgame_game = game_duplicate(game);
    worker->endgame_list = move_list_create(RLAMC_MAX_ENDGAME_CANDIDATES);
    worker->endgame_reply_list = move_list_create(1);
  }
  // A list over its capacity drops its worst play, so it keeps the best.
  move_list_reset(worker->endgame_list);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = worker->endgame_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(worker->endgame_list);
  const int mover = game_get_player_on_turn_index(game);
  int count = move_list_get_count(worker->endgame_list);
  if (count > candidates) {
    count = candidates;
  }
  int best_idx = 0;
  Equity best_spread = EQUITY_MIN_VALUE;
  for (int cand_idx = 0; cand_idx < count; cand_idx++) {
    const Move *candidate = move_list_get_move(worker->endgame_list, cand_idx);
    game_copy(worker->endgame_game, game);
    game_set_backup_mode(worker->endgame_game, BACKUP_MODE_OFF);
    play_move(candidate, worker->endgame_game, NULL);
    if (!game_over(worker->endgame_game)) {
      play_move(
          get_top_equity_move(worker->endgame_game, worker->endgame_reply_list),
          worker->endgame_game, NULL);
    }
    const Equity spread =
        player_get_score(game_get_player(worker->endgame_game, mover)) -
        player_get_score(game_get_player(worker->endgame_game, 1 - mover));
    if (spread > best_spread) {
      best_spread = spread;
      best_idx = cand_idx;
    }
  }
  move_copy(&worker->endgame_chosen,
            move_list_get_move(worker->endgame_list, best_idx));
  return &worker->endgame_chosen;
}

const Move *rlamc_endgame_play(RlamcWorker *worker, const RlamcArgs *args,
                               Game *game) {
  const int candidates = args->levels[0].endgame_candidates;
  if (candidates <= 0 || bag_get_letters(game_get_bag(game)) != 0) {
    return NULL;
  }
  return rlamc_endgame_greedy(worker, game, candidates);
}

// The top static play of the player on turn in game, steered by the census
// when the sim has one: the same play, found faster. With the bag empty and
// the level's endgame_candidates, the 2-ply greedy play instead, within the
// level's endgame_plies of a rollout: rollout_ply is the play's index among
// a rollout's static plies after the searched play, -1 in a finish.
static const Move *rlamc_top_play(RlamcWorker *worker, Game *game,
                                  const int ply, const int rollout_ply,
                                  BestMoveCarry *carry) {
  const RlamcLevel *level = &worker->spec->levels[worker->level];
  const int candidates = level->endgame_candidates;
  if (candidates > 0 && bag_get_letters(game_get_bag(game)) == 0 &&
      (level->endgame_plies == 0 ||
       (rollout_ply >= 0 && rollout_ply < level->endgame_plies))) {
    return rlamc_endgame_greedy(worker, game, candidates);
  }
  if (worker->census != NULL) {
    return census_rollout_get_best_move(worker->census_worker, worker->census,
                                        game, worker->reply_list, ply);
  }
  return get_top_equity_move_with_carry(game, worker->reply_list, carry);
}

void rlamc_worker_reset(RlamcWorker *worker, const uint64_t sim_seed) {
  worker->sim_seed = sim_seed;
  if (worker->inner != NULL) {
    rlamc_worker_reset(worker->inner, sim_seed);
  }
  if (worker->cache_keys != NULL) {
    memset(worker->cache_keys, 0,
           sizeof(uint64_t) * ((size_t)1 << RLAMC_CACHE_BITS));
  }
  if (worker->decision_keys != NULL) {
    memset(worker->decision_keys, 0,
           sizeof(uint64_t) * ((size_t)1 << RLAMC_CACHE_BITS));
  }
  // A finish's plays and a rollout's utility depend on the players' settings
  // and the sim's, which another sim may change.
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
  move_list_destroy(worker->candidate_list);
  move_list_destroy(worker->reply_list);
  game_destroy(worker->endgame_game);
  move_list_destroy(worker->endgame_list);
  move_list_destroy(worker->endgame_reply_list);
  game_destroy(worker->peg_template);
  game_destroy(worker->peg_game);
  move_list_destroy(worker->peg_list);
  move_list_destroy(worker->peg_reply_list);
  free(worker->peg_keys);
  free(worker->peg_moves);
  free(worker->values);
  free(worker->cache_keys);
  free(worker->cache_replies);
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
// (lamc_search), every play up to universe, or RLAMC_MAX_UNIVERSE when it is
// 0, left in candidate_list for rlamc_choose_lamc. For top-k, up to
// num_candidates plays by static equity, within margin points of the best.
static void rlamc_generate_candidates(RlamcWorker *worker,
                                      const RlamcLevel *args,
                                      const Game *game) {
  int capacity = args->num_candidates;
  if (args->lamc_search) {
    capacity = args->universe > 0 ? args->universe : RLAMC_MAX_UNIVERSE;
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
  const Equity floor = best - int_to_equity(args->margin);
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
  const RlamcArgs *spec = worker->spec;
  const int inner_level = worker->level + 1;
  if (inner_level < spec->depth &&
      rlamc_level_applies(&spec->levels[inner_level], ply)) {
    if (worker->inner == NULL) {
      worker->inner =
          rlamc_worker_create_level(game, worker->cross_set_cache, inner_level);
      worker->inner->sim_seed = worker->sim_seed;
    }
    RlamcWorker *inner = worker->inner;
    inner->spec = spec;
    inner->census_worker = worker->census_worker;
    inner->census = worker->census;
    inner->reply_ply = worker->reply_ply + ply + 1;
    return rlamc_choose_level(
        inner, eval, game,
        rlamc_mix(sample_seed ^ ((uint64_t)(ply + 1) * 0xA24BAED4963EE407ULL)),
        carry);
  }
  return rlamc_top_play(worker, game, worker->reply_ply + ply, ply, carry);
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

// The hash of the board move leaves, from the hash of the board it is
// played on. Exchanges and passes leave the board as it is.
static uint64_t rlamc_board_hash_after(const uint64_t board_hash,
                                       const Move *move) {
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return board_hash;
  }
  uint64_t hash = board_hash;
  const int row_start = move_get_row_start(move);
  const int col_start = move_get_col_start(move);
  const bool vertical = move_get_dir(move) == BOARD_VERTICAL_DIRECTION;
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    const MachineLetter letter = move_get_tile(move, tile_idx);
    if (letter == PLAYED_THROUGH_MARKER) {
      continue;
    }
    const int row = vertical ? row_start + tile_idx : row_start;
    const int col = vertical ? col_start : col_start + tile_idx;
    hash ^= rlamc_square_hash(row, col, letter);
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
    play_move(rlamc_top_play(worker, game, RLAMC_FINISH_PLY, -1, carry), game,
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
  MachineLetter drawn[RLAMC_MAX_PEG_BAG];
  MachineLetter remaining[RLAMC_MAX_PEG_BAG];
  double weight_sum;
  double utility_sum;
  // Only every stride-th scenario, in the order dealt, is played out;
  // dealt counts them.
  int stride;
  int dealt;
} RlamcPegScenarios;

// Plays out one scenario of the candidate in worker->peg_template: the
// candidate's draw and the bag are scenarios's, and the other player holds
// the rest of the unseen tiles. Each play is the top static play, or the
// endgame rule's once the bag is empty, as far as the end of the game.
// Returns the utility for the mover.
static double rlamc_peg_playout(RlamcWorker *worker, const RlamcEval *eval,
                                const RlamcPegScenarios *scenarios,
                                const int endgame_candidates) {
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
    const Move *play;
    if (endgame_candidates > 0 && bag_get_letters(game_get_bag(game)) == 0) {
      play = rlamc_endgame_greedy(worker, game, endgame_candidates);
    } else {
      play = get_top_equity_move(game, worker->peg_reply_list);
    }
    play_move(play, game, NULL);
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
                                     const int endgame_candidates,
                                     const int tile_idx, const double weight) {
  if (tile_idx >= scenarios->remaining_count || tile_idx >= RLAMC_MAX_PEG_BAG) {
    if (scenarios->dealt++ % scenarios->stride != 0) {
      return;
    }
    scenarios->utility_sum +=
        weight * rlamc_peg_playout(worker, eval, scenarios, endgame_candidates);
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
    rlamc_peg_deal_remaining(worker, eval, scenarios, endgame_candidates,
                             tile_idx + 1, weight * count);
    scenarios->unseen[ml]++;
  }
}

// Deals the tiles the candidate draws, whose order does not matter, as
// letters in increasing order from first_ml, from position tile_idx on: the
// weight of a draw is the number of ways its tiles can be taken from the
// unseen ones. Then deals the bag.
static void rlamc_peg_deal_drawn(RlamcWorker *worker, const RlamcEval *eval,
                                 RlamcPegScenarios *scenarios,
                                 const int endgame_candidates,
                                 const int tile_idx, const int first_ml,
                                 const double weight) {
  if (tile_idx >= scenarios->drawn_count || tile_idx >= RLAMC_MAX_PEG_BAG) {
    rlamc_peg_deal_remaining(worker, eval, scenarios, endgame_candidates, 0,
                             weight);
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
    rlamc_peg_deal_drawn(worker, eval, scenarios, endgame_candidates,
                         tile_idx + 1, ml, weight * count / copies);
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
  worker->peg_list = move_list_create(RLAMC_MAX_PEG_CANDIDATES);
  worker->peg_reply_list = move_list_create(1);
  worker->peg_keys =
      calloc_or_die((size_t)1 << RLAMC_PEG_CACHE_BITS, sizeof(uint64_t));
  worker->peg_moves =
      malloc_or_die(sizeof(Move) * ((size_t)1 << RLAMC_PEG_CACHE_BITS));
}

static const Move *rlamc_choose_lamc(RlamcWorker *worker,
                                     const RlamcLevel *level,
                                     const RlamcEval *eval, const Game *game,
                                     uint64_t seed, BestMoveCarry *carry);

// The pre-endgame rule's value of candidate from every stride-th of its
// scenarios (see rlamc_pre_endgame_value, which takes them all).
static double rlamc_peg_value(RlamcWorker *worker, const RlamcArgs *args,
                              const RlamcEval *eval, const Game *game,
                              const Move *candidate, const int stride) {
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  if (bag_tiles < 1 || bag_tiles > RLAMC_MAX_PEG_BAG) {
    log_fatal("the pre-endgame rule needs 1 to %d tiles in the bag, not %d",
              RLAMC_MAX_PEG_BAG, bag_tiles);
  }
  rlamc_peg_prepare(worker, game);
  // The tiles the player on turn can't see: the bag and the other rack.
  RlamcPegScenarios scenarios;
  const int mover = game_get_player_on_turn_index(game);
  scenarios.mover = mover;
  scenarios.ld_size = ld_get_size(game_get_ld(game));
  memset(scenarios.unseen, 0, sizeof(scenarios.unseen));
  MachineLetter bag_letters[RLAMC_MAX_PEG_BAG];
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
  // With peg_win_only, each playout's utility is its win% alone.
  RlamcEval win_eval = *eval;
  if (args->levels[0].peg_win_only) {
    win_eval.utility_w_winpct = 1.0;
    win_eval.utility_w_spread = 0.0;
  }
  rlamc_peg_deal_drawn(worker, &win_eval, &scenarios,
                       args->levels[0].peg_endgame_candidates, 0, 0, 1.0);
  return scenarios.utility_sum / scenarios.weight_sum;
}

double rlamc_pre_endgame_value(RlamcWorker *worker, const RlamcArgs *args,
                               const RlamcEval *eval, const Game *game,
                               const Move *candidate) {
  return rlamc_peg_value(worker, args, eval, game, candidate, 1);
}

const Move *rlamc_pre_endgame_play(RlamcWorker *worker, const RlamcArgs *args,
                                   const RlamcEval *eval, Game *game,
                                   const int ply) {
  const RlamcLevel *level = &args->levels[0];
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  if (bag_tiles < 1 || bag_tiles > level->peg_bag ||
      (level->peg_plies > 0 && ply >= level->peg_plies)) {
    return NULL;
  }
  rlamc_peg_prepare(worker, game);
  const uint64_t key = rlamc_peg_key(game);
  const uint64_t slot = key & (((uint64_t)1 << RLAMC_PEG_CACHE_BITS) - 1);
  if (worker->peg_keys[slot] == key) {
    move_copy(&worker->peg_chosen, &worker->peg_moves[slot]);
    return &worker->peg_chosen;
  }

  // A list over its capacity drops its worst play, so it keeps the best.
  if (level->peg_lamc) {
    RlamcLevel search = *level;
    search.lamc_search = true;
    search.universe = 0;
    search.pool_size = level->peg_pool;
    search.rounds = level->peg_rounds;
    search.switch_margin = 0.0;
    search.empty_bag_samples = 0;
    search.empty_bag_pool_size = 0;
    rlamc_generate_candidates(worker, &search, game);
    worker->peg_values_spec = args;
    move_copy(&worker->peg_chosen,
              rlamc_choose_lamc(worker, &search, eval, game, 0, NULL));
    worker->peg_values_spec = NULL;
    worker->peg_keys[slot] = key;
    move_copy(&worker->peg_moves[slot], &worker->peg_chosen);
    return &worker->peg_chosen;
  }
  move_list_reset(worker->peg_list);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = worker->peg_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(worker->peg_list);
  int count = move_list_get_count(worker->peg_list);
  if (count > level->peg_candidates) {
    count = level->peg_candidates;
  }
  // With peg_screen, the candidates by their value on a sample of their
  // scenarios, best first; only the first peg_final are valued exactly.
  int order[RLAMC_MAX_PEG_CANDIDATES];
  for (int cand_idx = 0; cand_idx < count; cand_idx++) {
    order[cand_idx] = cand_idx;
  }
  int finalists = count;
  if (level->peg_screen > 1 && count > level->peg_final) {
    double screened[RLAMC_MAX_PEG_CANDIDATES];
    for (int cand_idx = 0; cand_idx < count; cand_idx++) {
      screened[cand_idx] = rlamc_peg_value(
          worker, args, eval, game,
          move_list_get_move(worker->peg_list, cand_idx), level->peg_screen);
    }
    // A partial selection sort: the peg_final best to the front, ties to the
    // better play by static equity.
    finalists = level->peg_final;
    for (int rank = 0; rank < finalists; rank++) {
      int best_at = rank;
      for (int at = rank + 1; at < count; at++) {
        if (screened[order[at]] > screened[order[best_at]]) {
          best_at = at;
        }
      }
      const int swap = order[rank];
      order[rank] = order[best_at];
      order[best_at] = swap;
    }
  }
  int best_idx = order[0];
  double best_utility = -INFINITY;
  for (int rank = 0; rank < finalists; rank++) {
    const int cand_idx = order[rank];
    const double utility =
        rlamc_pre_endgame_value(worker, args, eval, game,
                                move_list_get_move(worker->peg_list, cand_idx));
    if (utility > best_utility) {
      best_utility = utility;
      best_idx = cand_idx;
    }
  }
  move_copy(&worker->peg_chosen,
            move_list_get_move(worker->peg_list, best_idx));
  worker->peg_keys[slot] = key;
  move_copy(&worker->peg_moves[slot], &worker->peg_chosen);
  return &worker->peg_chosen;
}

// Whether, with an empty bag, every ply of a rollout of worker's search is
// the top static play: no deeper level names any of them.
static bool rlamc_horizon_is_static(const RlamcWorker *worker,
                                    const RlamcLevel *args) {
  const RlamcArgs *spec = worker->spec;
  const int inner_level = worker->level + 1;
  if (inner_level >= spec->depth) {
    return true;
  }
  for (int ply = 0; ply < args->horizon_plies; ply++) {
    if (rlamc_level_applies(&spec->levels[inner_level], ply)) {
      return false;
    }
  }
  return true;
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

// One recursive rollout of candidate from worker's game, whose other player's
// rack is drawn again from sample_seed's shuffle. Returns its utility for the
// player on turn, and leaves the game as it found it, apart from the other
// player's rack and the order of the bag.
static double rlamc_rollout(RlamcWorker *worker, const RlamcLevel *args,
                            const RlamcEval *eval, const Move *candidate,
                            const uint64_t sample_seed, BestMoveCarry *carry) {
  Game *game = worker->game;
  const bool finish = eval->finish_endgame && !args->skip_finish;
  const int mover = game_get_player_on_turn_index(game);
  const int other = 1 - mover;
  return_rack_to_bag(game, other);
  game_seed(game, sample_seed);
  draw_to_full_rack(game, other);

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

// Whether candidate cand_idx trails the leader by more than race_z standard
// errors of their paired difference over the rounds played.
static bool rlamc_trails(const RlamcWorker *worker, const int cand_idx,
                         const int leader_idx, const int rounds,
                         const double race_z) {
  const double *values = worker->values;
  double sum = 0.0;
  double sum_sq = 0.0;
  for (int round = 0; round < rounds; round++) {
    const double diff = values[round * RLAMC_MAX_CANDIDATES + cand_idx] -
                        values[round * RLAMC_MAX_CANDIDATES + leader_idx];
    sum += diff;
    sum_sq += diff * diff;
  }
  const double mean = sum / rounds;
  double variance = (sum_sq - sum * mean) / (rounds - 1);
  if (variance < 0.0) {
    variance = 0.0;
  }
  const double se = sqrt(variance / rounds);
  return mean + race_z * se < 0.0;
}

// Chooses among the worker's candidates by plain recursive rollouts, from the
// position in the worker's game.
static const Move *rlamc_choose_plain(RlamcWorker *worker,
                                      const RlamcLevel *args,
                                      const RlamcEval *eval,
                                      const uint64_t seed,
                                      BestMoveCarry *carry) {
  const int num_candidates = worker->num_candidates;
  const int rounds_capacity = args->num_samples * RLAMC_MAX_CANDIDATES;
  if (worker->values_capacity < rounds_capacity) {
    free(worker->values);
    worker->values = malloc_or_die(sizeof(double) * (size_t)rounds_capacity);
    worker->values_capacity = rounds_capacity;
  }
  for (int cand_idx = 0; cand_idx < num_candidates; cand_idx++) {
    worker->alive[cand_idx] = true;
    worker->sums[cand_idx] = 0.0;
    worker->counts[cand_idx] = 0;
  }
  int num_alive = num_candidates;
  uint64_t samples = 0;
  for (int round = 0; round < args->num_samples && num_alive > 1; round++) {
    const uint64_t sample_seed = rlamc_mix(seed + (uint64_t)round);
    for (int cand_idx = 0; cand_idx < num_candidates; cand_idx++) {
      if (!worker->alive[cand_idx]) {
        continue;
      }
      const double value =
          rlamc_rollout(worker, args, eval, &worker->candidates[cand_idx],
                        sample_seed, carry);
      worker->values[round * RLAMC_MAX_CANDIDATES + cand_idx] = value;
      worker->sums[cand_idx] += value;
      worker->counts[cand_idx]++;
      samples++;
    }
    if (args->alloc == RLAMC_ALLOC_RACE && round + 1 >= RLAMC_RACE_MIN_ROUNDS) {
      int leader = -1;
      for (int cand_idx = 0; cand_idx < num_candidates; cand_idx++) {
        if (worker->alive[cand_idx] &&
            (leader < 0 || worker->sums[cand_idx] > worker->sums[leader])) {
          leader = cand_idx;
        }
      }
      for (int cand_idx = 0; cand_idx < num_candidates; cand_idx++) {
        if (cand_idx != leader && worker->alive[cand_idx] &&
            rlamc_trails(worker, cand_idx, leader, round + 1, args->race_z)) {
          worker->alive[cand_idx] = false;
          num_alive--;
        }
      }
    }
  }
  atomic_fetch_add_explicit(&rlamc_total_samples, samples,
                            memory_order_relaxed);
  // Every candidate alive at the end has the same count; the others dropped
  // out behind one of them.
  int best = -1;
  double best_value = 0.0;
  for (int cand_idx = 0; cand_idx < num_candidates; cand_idx++) {
    if (!worker->alive[cand_idx]) {
      continue;
    }
    double value = worker->sums[cand_idx] / worker->counts[cand_idx];
    if (cand_idx != 0) {
      value -= args->switch_margin;
    }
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

// The tiles a placement takes from the bag's count: the tiles it places. An
// exchange or a pass leaves the bag's count as it is.
static int rlamc_tiles_drawn(const Move *move) {
  return move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE
             ? move_get_tiles_played(move)
             : 0;
}

typedef struct RlamcTilePriority {
  uint64_t priority;
  MachineLetter letter;
} RlamcTilePriority;

static int rlamc_compare_priorities(const void *a, const void *b) {
  const uint64_t first_priority = ((const RlamcTilePriority *)a)->priority;
  const uint64_t second_priority = ((const RlamcTilePriority *)b)->priority;
  if (first_priority < second_priority) {
    return -1;
  }
  return first_priority > second_priority ? 1 : 0;
}

// Fills the replies of the board in the worker's game, whose player on turn
// is the replier and whose bag and racks hold every tile not on the board:
// for each sample, the replier's rack and the other player's are the tiles of
// lowest priority for that sample, and the replier plays its best play.
static void rlamc_fill_replies(RlamcWorker *worker, const RlamcLevel *args,
                               RlamcReply *replies, BestMoveCarry *carry) {
  Game *game = worker->game;
  const int replier = game_get_player_on_turn_index(game);
  const int other = 1 - replier;
  return_rack_to_bag(game, replier);
  return_rack_to_bag(game, other);
  const Bag *bag = game_get_bag(game);
  const LetterDistribution *ld = game_get_ld(game);
  const int dist_size = ld_get_size(ld);
  RlamcTilePriority pool[RLAMC_MAX_POOL];
  const Player *replier_player = game_get_player(game, replier);
  for (int sample = 0; sample < args->num_samples; sample++) {
    int pool_size = 0;
    for (int letter = 0; letter < dist_size; letter++) {
      const int count = bag_get_letter(bag, (MachineLetter)letter);
      for (int copy = 0; copy < count && pool_size < RLAMC_MAX_POOL; copy++) {
        pool[pool_size].priority =
            rlamc_mix(worker->sim_seed ^ ((uint64_t)sample << 32) ^
                      ((uint64_t)letter << 12) ^ (uint64_t)copy);
        pool[pool_size].letter = (MachineLetter)letter;
        pool_size++;
      }
    }
    qsort(pool, (size_t)pool_size, sizeof(RlamcTilePriority),
          rlamc_compare_priorities);
    Rack replier_rack;
    Rack other_rack;
    rack_set_dist_size_and_reset(&replier_rack, dist_size);
    rack_set_dist_size_and_reset(&other_rack, dist_size);
    int taken = 0;
    for (; taken < pool_size && taken < RACK_SIZE; taken++) {
      rack_add_letter(&replier_rack, pool[taken].letter);
    }
    for (; taken < pool_size && taken < 2 * RACK_SIZE; taken++) {
      rack_add_letter(&other_rack, pool[taken].letter);
    }
    draw_rack_from_bag(game, replier, &replier_rack);
    draw_rack_from_bag(game, other, &other_rack);
    const Move *reply =
        rlamc_top_play(worker, game, worker->reply_ply, 0, carry);
    const Equity leave = get_leftover_value_for_move(game, replier, reply);
    const int leave_tiles =
        (int)rack_get_total_letters(player_get_rack(replier_player)) -
        move_get_tiles_played(reply);
    const int bag_tiles = bag_get_letters(bag);
    int drawn = rlamc_tiles_drawn(reply);
    if (drawn > bag_tiles) {
      drawn = bag_tiles;
    }
    replies[sample].equity = move_get_score(reply) + leave;
    replies[sample].bag_after = (uint8_t)(bag_tiles - drawn);
    replies[sample].replier_rack_after = (uint8_t)(leave_tiles + drawn);
    return_rack_to_bag(game, replier);
    return_rack_to_bag(game, other);
  }
}

// The cached replies to the board key names, which the worker's candidate
// leaves, computed and cached if they are not there yet.
static const RlamcReply *
rlamc_get_replies(RlamcWorker *worker, const RlamcLevel *args, const Game *game,
                  const Move *candidate, const uint64_t key,
                  BestMoveCarry *carry) {
  const uint64_t mask = ((uint64_t)1 << RLAMC_CACHE_BITS) - 1;
  uint64_t slot = key & mask;
  uint64_t free_slot = UINT64_MAX;
  for (int probe = 0; probe < RLAMC_CACHE_PROBES; probe++) {
    const uint64_t probe_slot = (slot + (uint64_t)probe) & mask;
    if (worker->cache_keys[probe_slot] == key) {
      atomic_fetch_add_explicit(&rlamc_total_cache_hits, 1,
                                memory_order_relaxed);
      return &worker->cache_replies[probe_slot * (uint64_t)args->num_samples];
    }
    if (worker->cache_keys[probe_slot] == 0 && free_slot == UINT64_MAX) {
      free_slot = probe_slot;
    }
  }
  atomic_fetch_add_explicit(&rlamc_total_cache_misses, 1, memory_order_relaxed);
  // A full neighborhood overwrites its first slot.
  slot = free_slot != UINT64_MAX ? free_slot : slot;
  if (!worker->game_is_current) {
    game_copy(worker->game, game);
    worker->game_is_current = true;
  }
  Game *worker_game = worker->game;
  game_set_backup_mode(worker_game, BACKUP_MODE_SIMULATION);
  play_move(candidate, worker_game, NULL);
  game_set_backup_mode(worker_game, BACKUP_MODE_OFF);
  RlamcReply *replies =
      &worker->cache_replies[slot * (uint64_t)args->num_samples];
  rlamc_fill_replies(worker, args, replies, carry);
  game_unplay_last_move(worker_game);
  worker->cache_keys[slot] = key;
  return replies;
}

// The value for the player on turn of candidate, which scores score and keeps
// leave, against the cached replies to the board it leaves. spread is the
// player's spread before it.
static double
rlamc_value_from_replies(const RlamcLevel *args, const RlamcEval *eval,
                         const RlamcReply *replies, const Equity spread_after,
                         const Equity leave, const int mover_rack_after) {
  double sum = 0.0;
  for (int sample = 0; sample < args->num_samples; sample++) {
    const RlamcReply *reply = &replies[sample];
    const Equity spread_plus_leftover = spread_after + leave - reply->equity;
    // After the reply, the player is on turn again.
    const double win_pct = (double)win_pct_get(
        eval->win_pcts, (int)lround(equity_to_double(spread_plus_leftover)),
        (unsigned int)reply->bag_after, (unsigned int)mover_rack_after,
        (unsigned int)reply->replier_rack_after);
    sum +=
        sim_utility_blend(win_pct, spread_plus_leftover, eval->utility_w_winpct,
                          eval->utility_w_spread, eval->utility_spread_scale);
  }
  return sum / args->num_samples;
}

// Chooses among the worker's candidates, of the position in game, by shared
// recursive rollouts; a candidate that would empty the bag gets plain ones.
static const Move *rlamc_choose_shared(RlamcWorker *worker,
                                       const RlamcLevel *args,
                                       const RlamcEval *eval, const Game *game,
                                       const uint64_t seed,
                                       BestMoveCarry *carry) {
  if (worker->cache_keys == NULL ||
      worker->cache_samples != args->num_samples) {
    free(worker->cache_keys);
    free(worker->cache_replies);
    const size_t entries = (size_t)1 << RLAMC_CACHE_BITS;
    worker->cache_keys = calloc_or_die(entries, sizeof(uint64_t));
    worker->cache_replies =
        malloc_or_die(sizeof(RlamcReply) * entries * (size_t)args->num_samples);
    worker->cache_samples = args->num_samples;
  }
  const int mover = game_get_player_on_turn_index(game);
  const Player *mover_player = game_get_player(game, mover);
  const Equity spread = player_get_score(mover_player) -
                        player_get_score(game_get_player(game, 1 - mover));
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  const uint64_t board_hash =
      rlamc_board_hash(game_get_board(game)) ^
      rlamc_mix(0x5851F42D4C957F2DULL + (uint64_t)(1 - mover));
  int best = 0;
  double best_value = 0.0;
  uint64_t samples = 0;
  for (int cand_idx = 0; cand_idx < worker->num_candidates; cand_idx++) {
    const Move *candidate = &worker->candidates[cand_idx];
    int drawn = rlamc_tiles_drawn(candidate);
    double value;
    if (bag_tiles - drawn < 1) {
      // The bag empties: the other player's rack is no longer hidden.
      if (!worker->game_is_current) {
        game_copy(worker->game, game);
        worker->game_is_current = true;
      }
      double sum = 0.0;
      for (int sample = 0; sample < args->num_samples; sample++) {
        sum += rlamc_rollout(worker, args, eval, candidate,
                             rlamc_mix(seed + (uint64_t)sample), carry);
      }
      value = sum / args->num_samples;
      samples += (uint64_t)args->num_samples;
    } else {
      const uint64_t key = rlamc_board_hash_after(board_hash, candidate) | 1ULL;
      const RlamcReply *replies =
          rlamc_get_replies(worker, args, game, candidate, key, carry);
      const Equity leave = get_leftover_value_for_move(game, mover, candidate);
      const int leave_tiles =
          (int)rack_get_total_letters(player_get_rack(mover_player)) -
          move_get_tiles_played(candidate);
      // An exchange draws as many tiles as it returns.
      if (move_get_type(candidate) == GAME_EVENT_EXCHANGE) {
        drawn = move_get_tiles_played(candidate);
      }
      const int mover_rack_after = leave_tiles + drawn;
      value = rlamc_value_from_replies(
          args, eval, replies, spread + move_get_score(candidate), leave,
          mover_rack_after > RACK_SIZE ? RACK_SIZE : mover_rack_after);
    }
    if (cand_idx != 0) {
      value -= args->switch_margin;
    }
    if (cand_idx == 0 || value > best_value) {
      best = cand_idx;
      best_value = value;
    }
  }
  atomic_fetch_add_explicit(&rlamc_total_samples, samples,
                            memory_order_relaxed);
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

// The LAMC search's surrogate of the evaluated plays (RlamcLevel.lamc_search),
// as Phase 1's (lamc_fit): a prior mean linear in static equity with a slope of
// at least 0, fit by least squares weighted by each mean's precision, and a
// Gaussian process of the residuals whose length scale and signal variance are
// chosen by marginal likelihood. Returns whether a fit succeeded.
static bool rlamc_fit(RlamcWorker *worker, const int num_columns) {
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
  return gp_fit_by_likelihood(
      worker->gp, GP_KERNEL_MATERN52, worker->inverse_length_scales,
      rlamc_length_multiples,
      (int)(sizeof(rlamc_length_multiples) / sizeof(rlamc_length_multiples[0])),
      worker->gp_points, worker->gp_values, worker->gp_noise, num_evaluated);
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
static uint64_t rlamc_sample_pool(RlamcWorker *worker, const RlamcLevel *args,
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
    if (worker->peg_values_spec != NULL) {
      // The pre-endgame rule's value is exact: one is all a play needs.
      if (worker->play_counts[play_idx] == 0) {
        const double value = rlamc_pre_endgame_value(
            worker, worker->peg_values_spec, eval, worker->game,
            move_list_get_move(worker->candidate_list, play_idx));
        worker->play_sums[play_idx] = value;
        worker->play_squares[play_idx] = value * value;
        worker->play_counts[play_idx] = 1;
        samples++;
      }
      continue;
    }
    for (int sample = 0; sample < samples_each; sample++) {
      const double value = rlamc_rollout(
          worker, args, eval,
          move_list_get_move(worker->candidate_list, play_idx),
          rlamc_mix(seed + (uint64_t)worker->play_counts[play_idx]), carry);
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
static void rlamc_set_upper_bounds(RlamcWorker *worker, const RlamcLevel *args,
                                   const int num_columns, const int count,
                                   const int wanted) {
  for (int play_idx = 0; play_idx < count; play_idx++) {
    worker->upper_bounds[play_idx] = -INFINITY;
  }
  if (wanted <= 0) {
    return;
  }
  double mean_bound = 0.0;
  double variance_bound = 0.0;
  gp_get_bounds(worker->gp, &mean_bound, &variance_bound);
  double excess = mean_bound;
  if (args->ucb_beta > 0.0) {
    excess +=
        args->ucb_beta * sqrt(variance_bound > 0.0 ? variance_bound : 0.0);
  }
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
        mean + args->ucb_beta * sqrt(variance > 0.0 ? variance : 0.0);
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

// Chooses by a LAMC search over every generated play of the position in
// game (RlamcLevel.lamc_search): a first pool of the best static plays and
// plays spread over the play embedding, then rounds in which the surrogate's
// best plays are kept and the rest of the pool is the unevaluated plays with
// the highest upper confidence bounds.
static const Move *rlamc_choose_lamc(RlamcWorker *worker,
                                     const RlamcLevel *level,
                                     const RlamcEval *eval, const Game *game,
                                     const uint64_t seed,
                                     BestMoveCarry *carry) {
  // At an empty bag, the level's empty-bag settings, if it has any, take the
  // place of its rollouts a play and pool size.
  const RlamcLevel *args = level;
  RlamcLevel empty_bag_level;
  if ((level->empty_bag_samples > 0 || level->empty_bag_pool_size > 0) &&
      bag_get_letters(game_get_bag(game)) == 0) {
    empty_bag_level = *level;
    if (level->empty_bag_samples > 0) {
      empty_bag_level.num_samples = level->empty_bag_samples;
    }
    if (level->empty_bag_pool_size > 0) {
      empty_bag_level.pool_size = level->empty_bag_pool_size;
    }
    args = &empty_bag_level;
  }
  const MoveList *plays = worker->candidate_list;
  const int count = move_list_get_count(plays);
  if (count <= 1) {
    move_copy(&worker->chosen, move_list_get_move(plays, 0));
    return &worker->chosen;
  }
  game_copy(worker->game, game);
  worker->game_is_current = true;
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
  worker->num_evaluated = 0;
  for (int play_idx = 0; play_idx < count; play_idx++) {
    worker->equity_order[play_idx].equity = worker->static_equity[play_idx];
    worker->equity_order[play_idx].play_idx = play_idx;
  }
  qsort(worker->equity_order, (size_t)count, sizeof(RlamcEquityRank),
        rlamc_equity_rank_compare);
  // The first pool: the best static_seeds plays by static equity, then each
  // time the play farthest from those already picked.
  int pool[RLAMC_MAX_POOL_SIZE];
  int pool_count = lamc_farthest_points(
      worker->embedding, count, num_columns, NULL,
      args->pool_size < count ? args->pool_size : count, args->static_seeds,
      worker->min_distance, worker->picked, pool);
  uint64_t samples = 0;
  bool fitted = false;
  for (int round = 0; round < args->rounds; round++) {
    samples += rlamc_sample_pool(worker, args, eval, pool, pool_count,
                                 args->num_samples, seed, carry);
    fitted = rlamc_fit(worker, num_columns);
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
    for (int kept = 0; kept < args->keep && kept < worker->num_evaluated;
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
      worker->picked[best] = true;
      pool[pool_count++] = best;
    }
    // The rest: the unevaluated plays of highest upper confidence bound.
    int wanted = 0;
    while (pool_count + wanted < args->pool_size &&
           worker->num_evaluated + pool_count + wanted - args->keep <
               RLAMC_MAX_EVALUATED) {
      wanted++;
    }
    rlamc_set_upper_bounds(worker, args, num_columns, count, wanted);
    while (pool_count < args->pool_size &&
           worker->num_evaluated + pool_count - args->keep <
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
  const bool exact_means = bag_get_letters(game_get_bag(worker->game)) == 0 ||
                           worker->peg_values_spec != NULL;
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
    if (play_idx != 0) {
      value -= args->switch_margin;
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
// tiles it draws other racks from follow from the board and its rack.
static uint64_t rlamc_decision_key(const Game *game) {
  const int mover = game_get_player_on_turn_index(game);
  uint64_t key = rlamc_board_hash(game_get_board(game));
  const Rack *rack = player_get_rack(game_get_player(game, mover));
  for (int letter = 0; letter < rack_get_dist_size(rack); letter++) {
    key = rlamc_mix(key ^ ((uint64_t)letter << 8) ^
                    (uint64_t)rack_get_letter(rack, (MachineLetter)letter));
  }
  const Equity spread = player_get_score(game_get_player(game, mover)) -
                        player_get_score(game_get_player(game, 1 - mover));
  key = rlamc_mix(key ^ (uint64_t)(int64_t)spread);
  key = rlamc_mix(key ^ ((uint64_t)mover << 40) ^
                  ((uint64_t)game_get_consecutive_scoreless_turns(game) << 48));
  return key | 1ULL;
}

static const Move *rlamc_choose_move_uncached(RlamcWorker *worker,
                                              const RlamcLevel *args,
                                              const RlamcEval *eval,
                                              const Game *game, uint64_t seed,
                                              BestMoveCarry *carry);

const Move *rlamc_choose_move(RlamcWorker *worker, const RlamcArgs *args,
                              const RlamcEval *eval, const Game *game,
                              const uint64_t seed, BestMoveCarry *carry) {
  worker->spec = args;
  return rlamc_choose_level(worker, eval, game, seed, carry);
}

// The play of a search of the worker's level, from game.
static const Move *rlamc_choose_level(RlamcWorker *worker,
                                      const RlamcEval *eval, const Game *game,
                                      const uint64_t seed,
                                      BestMoveCarry *carry) {
  const RlamcLevel *args = &worker->spec->levels[worker->level];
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
  const uint64_t key = rlamc_decision_key(game);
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
rlamc_choose_move_uncached(RlamcWorker *worker, const RlamcLevel *args,
                           const RlamcEval *eval, const Game *game,
                           const uint64_t seed, BestMoveCarry *carry) {
  worker->game_is_current = false;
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
  if (args->share) {
    return rlamc_choose_shared(worker, args, eval, game, seed, carry);
  }
  game_copy(worker->game, game);
  worker->game_is_current = true;
  return rlamc_choose_plain(worker, args, eval, seed, carry);
}

static bool rlamc_parse_int(const char *value, const int min, const int max,
                            int *out) {
  ErrorStack *error_stack = error_stack_create();
  const int parsed = string_to_int(value, error_stack);
  const bool ok =
      error_stack_is_empty(error_stack) && parsed >= min && parsed <= max;
  error_stack_destroy(error_stack);
  if (ok) {
    *out = parsed;
  }
  return ok;
}

static bool rlamc_parse_double(const char *value, double *out) {
  ErrorStack *error_stack = error_stack_create();
  const double parsed = string_to_double(value, error_stack);
  const bool ok = error_stack_is_empty(error_stack);
  error_stack_destroy(error_stack);
  if (ok) {
    *out = parsed;
  }
  return ok;
}

static bool rlamc_parse_plies(const char *value, uint32_t *mask) {
  StringSplitter *plies = split_string(value, '+', true);
  const int count = string_splitter_get_number_of_items(plies);
  uint32_t parsed_mask = 0;
  bool ok = count > 0;
  for (int item_idx = 0; ok && item_idx < count; item_idx++) {
    int ply = 0;
    ok = rlamc_parse_int(string_splitter_get_item(plies, item_idx), 0,
                         RLAMC_MAX_PLY_INDEX, &ply);
    if (ok) {
      parsed_mask |= 1U << ply;
    }
  }
  string_splitter_destroy(plies);
  if (ok) {
    *mask = parsed_mask;
  }
  return ok;
}

static bool rlamc_parse_setting(const char *key, const char *value,
                                RlamcLevel *args) {
  if (strings_iequal(key, "plies")) {
    return rlamc_parse_plies(value, &args->plies_mask);
  }
  if (strings_iequal(key, "k")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_CANDIDATES,
                           &args->num_candidates);
  }
  if (strings_iequal(key, "m")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_SAMPLES, &args->num_samples);
  }
  if (strings_iequal(key, "h")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_PLIES, &args->horizon_plies);
  }
  if (strings_iequal(key, "margin")) {
    return rlamc_parse_int(value, 0, 1000, &args->margin);
  }
  if (strings_iequal(key, "alloc")) {
    if (strings_iequal(value, "uniform")) {
      args->alloc = RLAMC_ALLOC_UNIFORM;
      return true;
    }
    if (strings_iequal(value, "race")) {
      args->alloc = RLAMC_ALLOC_RACE;
      return true;
    }
    return false;
  }
  if (strings_iequal(key, "z")) {
    return rlamc_parse_double(value, &args->race_z);
  }
  if (strings_iequal(key, "switch")) {
    return rlamc_parse_double(value, &args->switch_margin);
  }
  if (strings_iequal(key, "lamc")) {
    int lamc = 0;
    if (!rlamc_parse_int(value, 0, 1, &lamc)) {
      return false;
    }
    args->lamc_search = lamc == 1;
    return true;
  }
  if (strings_iequal(key, "pool")) {
    return rlamc_parse_int(value, 2, RLAMC_MAX_POOL_SIZE, &args->pool_size);
  }
  if (strings_iequal(key, "keep")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_POOL_SIZE, &args->keep);
  }
  if (strings_iequal(key, "rounds")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_ROUNDS, &args->rounds);
  }
  if (strings_iequal(key, "beta")) {
    return rlamc_parse_double(value, &args->ucb_beta);
  }
  if (strings_iequal(key, "fin")) {
    int finish = 1;
    if (!rlamc_parse_int(value, 0, 1, &finish)) {
      return false;
    }
    args->skip_finish = finish == 0;
    return true;
  }
  if (strings_iequal(key, "minbag")) {
    return rlamc_parse_int(value, -1, RACK_SIZE, &args->min_bag);
  }
  if (strings_iequal(key, "lowbag")) {
    return rlamc_parse_int(value, -1, RACK_SIZE, &args->low_bag);
  }
  if (strings_iequal(key, "eg")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_ENDGAME_CANDIDATES,
                           &args->endgame_candidates);
  }
  if (strings_iequal(key, "egply")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_PLIES, &args->endgame_plies);
  }
  if (strings_iequal(key, "peg")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_PEG_BAG, &args->peg_bag);
  }
  if (strings_iequal(key, "pegk")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_PEG_CANDIDATES,
                           &args->peg_candidates);
  }
  if (strings_iequal(key, "pegscreen")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_PEG_SCREEN, &args->peg_screen);
  }
  if (strings_iequal(key, "pegfinal")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_PEG_CANDIDATES,
                           &args->peg_final);
  }
  if (strings_iequal(key, "peglamc")) {
    int on = 0;
    if (!rlamc_parse_int(value, 0, 1, &on)) {
      return false;
    }
    args->peg_lamc = on == 1;
    return true;
  }
  if (strings_iequal(key, "pegpool")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_POOL_SIZE, &args->peg_pool);
  }
  if (strings_iequal(key, "pegrounds")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_ROUNDS, &args->peg_rounds);
  }
  if (strings_iequal(key, "pegply")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_PLIES, &args->peg_plies);
  }
  if (strings_iequal(key, "pegwin")) {
    int win_only = 0;
    if (!rlamc_parse_int(value, 0, 1, &win_only)) {
      return false;
    }
    args->peg_win_only = win_only == 1;
    return true;
  }
  if (strings_iequal(key, "pegeg")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_ENDGAME_CANDIDATES,
                           &args->peg_endgame_candidates);
  }
  if (strings_iequal(key, "ebm")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_SAMPLES,
                           &args->empty_bag_samples);
  }
  if (strings_iequal(key, "ebpool")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_POOL_SIZE,
                           &args->empty_bag_pool_size) &&
           args->empty_bag_pool_size != 1;
  }
  if (strings_iequal(key, "universe")) {
    return rlamc_parse_int(value, 0, RLAMC_MAX_UNIVERSE, &args->universe);
  }
  if (strings_iequal(key, "seeds")) {
    return rlamc_parse_int(value, 1, RLAMC_MAX_CANDIDATES, &args->static_seeds);
  }
  if (strings_iequal(key, "dcache")) {
    int cache = 0;
    if (!rlamc_parse_int(value, 0, 1, &cache)) {
      return false;
    }
    args->decision_cache = cache == 1;
    return true;
  }
  if (strings_iequal(key, "share")) {
    int share = 0;
    if (!rlamc_parse_int(value, 0, 1, &share)) {
      return false;
    }
    args->share = share == 1;
    return true;
  }
  return false;
}

// Parses one level's comma-separated settings into level. Returns false,
// with an error on error_stack, for a bad one.
static bool rlamc_parse_level(const char *settings_spec, RlamcLevel *level,
                              ErrorStack *error_stack) {
  StringSplitter *settings = split_string(settings_spec, ',', true);
  const int count = string_splitter_get_number_of_items(settings);
  bool ok = true;
  for (int item_idx = 0; ok && item_idx < count; item_idx++) {
    const char *setting = string_splitter_get_item(settings, item_idx);
    StringSplitter *key_value = split_string(setting, '=', false);
    ok = string_splitter_get_number_of_items(key_value) == 2 &&
         rlamc_parse_setting(string_splitter_get_item(key_value, 0),
                             string_splitter_get_item(key_value, 1), level);
    string_splitter_destroy(key_value);
    if (!ok) {
      error_stack_push(
          error_stack, ERROR_STATUS_RLAMC_BAD_SPEC,
          get_formatted_string("invalid RLAMC setting '%s'", setting));
    }
  }
  string_splitter_destroy(settings);
  return ok;
}

void rlamc_args_parse(const char *spec, RlamcArgs *args,
                      ErrorStack *error_stack) {
  RlamcArgs parsed;
  rlamc_args_set_defaults(&parsed);
  if (strings_iequal(spec, "off") || strings_iequal(spec, "false")) {
    *args = parsed;
    return;
  }
  parsed.enabled = true;
  if (strings_iequal(spec, "on") || strings_iequal(spec, "true")) {
    *args = parsed;
    return;
  }
  StringSplitter *levels = split_string(spec, '/', false);
  const int count = string_splitter_get_number_of_items(levels);
  if (count > RLAMC_MAX_DEPTH) {
    error_stack_push(error_stack, ERROR_STATUS_RLAMC_BAD_SPEC,
                     get_formatted_string("RLAMC has at most %d levels, not %d",
                                          RLAMC_MAX_DEPTH, count));
    string_splitter_destroy(levels);
    return;
  }
  parsed.depth = count;
  for (int level_idx = 0; level_idx < count; level_idx++) {
    if (level_idx > 0) {
      parsed.levels[level_idx] = parsed.levels[level_idx - 1];
    }
    if (!rlamc_parse_level(string_splitter_get_item(levels, level_idx),
                           &parsed.levels[level_idx], error_stack)) {
      string_splitter_destroy(levels);
      return;
    }
    // A shared search values a candidate after the other player's reply
    // alone, so its rollouts of a candidate that empties the bag must stop
    // there too, unfinished, for the two values to be compared. A LAMC
    // search ignores share, so its rollouts keep their horizon and finish.
    if (parsed.levels[level_idx].share &&
        !parsed.levels[level_idx].lamc_search) {
      parsed.levels[level_idx].horizon_plies = 1;
      parsed.levels[level_idx].skip_finish = true;
    }
    // A shared search's recursive rollouts play only static replies.
    if (level_idx > 0 && parsed.levels[level_idx - 1].share) {
      error_stack_push(error_stack, ERROR_STATUS_RLAMC_BAD_SPEC,
                       string_duplicate("only the deepest RLAMC level may "
                                        "share its rollouts"));
      string_splitter_destroy(levels);
      return;
    }
  }
  string_splitter_destroy(levels);
  *args = parsed;
}
