#ifndef SIM_RESULTS_H
#define SIM_RESULTS_H

#include "../compat/cpthread.h"
#include "../def/bai_defs.h"
#include "../def/game_defs.h"
#include "../def/sim_defs.h"
#include "bai_result.h"
#include "game.h"
#include "heat_map.h"
#include "move.h"
#include "stats.h"
#include "win_pct.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
  PLY_INFO_COUNT_PASS,
  PLY_INFO_COUNT_EXCHANGE,
  PLY_INFO_COUNT_TILE_PLACEMENT,
  PLY_INFO_COUNT_BINGO,
  NUM_PLY_INFO_COUNT_TYPES,
} ply_info_count_t;

typedef struct SimmedPlay SimmedPlay;

typedef struct SimmedPlayPlyRecord {
  Equity score;
  uint8_t count_type;
  bool is_bingo;
  // Filled in only when the play keeps a heat map for this ply.
  HeatMapPlacement placement;
} SimmedPlayPlyRecord;

// One sample's contributions to a SimmedPlay, heat map included, captured
// instead of applied so that they can be applied later, in a fixed order, or
// dropped. The BAI round scheduler applies each round's records when it folds
// the round, so the results hold exactly the folded samples.
typedef struct SimmedPlaySampleRecord {
  Equity equity_sample;
  Equity leftover;
  double win_pct;
  double utility;
  bool has_utility;
  // Rollouts the sample stands for: 1, or a bag-cycled sample's rotations.
  int num_rollouts;
  int num_plies;
  SimmedPlayPlyRecord plies[MAX_PLIES];
} SimmedPlaySampleRecord;

const Move *simmed_play_get_move(const SimmedPlay *simmed_play);
// How the play is simmed, apart from its move: score_bonus is added to the
// player's score after the play in each rollout (a challenge bonus, as if the
// play scored that much more), and a play challenged_off is rolled out as a
// pass that shows the play's tiles to the opponent (see the player's known
// rack from phonies). Both are cleared when the play is created or reset.
void simmed_play_set_adjustment(SimmedPlay *simmed_play, Equity score_bonus,
                                bool challenged_off);
Equity simmed_play_get_score_bonus(const SimmedPlay *simmed_play);
bool simmed_play_get_challenged_off(const SimmedPlay *simmed_play);
const Stat *simmed_play_get_score_stat(const SimmedPlay *simmed_play,
                                       int ply_index);
const Stat *simmed_play_get_bingo_stat(const SimmedPlay *simmed_play,
                                       int ply_index);
HeatMap *simmed_play_get_heat_map(SimmedPlay *simmed_play, int ply_index);
// Copies a ply's heat map while the sim may still add to it, with the moves
// the ply has counted (passes, exchanges and placements), which its counts
// are out of; false when the sim keeps none.
bool simmed_play_copy_heat_map(SimmedPlay *simmed_play, int ply_index,
                               HeatMap *heat_map, uint64_t *moves);
uint64_t simmed_play_get_ply_info_count(const SimmedPlay *simmed_play,
                                        int ply_index,
                                        ply_info_count_t count_type);
const Stat *simmed_play_get_equity_stat(const SimmedPlay *simmed_play);
const Stat *simmed_play_get_win_pct_stat(const SimmedPlay *simmed_play);
// The standard error of the mean win%, allowing near 0% and 100% for the
// result the samples have not shown yet.
double simmed_play_get_win_pct_sem(const SimmedPlay *simmed_play);
// Whether the sim found another of its plays to be worth at least as much
// whatever happens.
bool simmed_play_get_is_dominated(const SimmedPlay *simmed_play);
// Whether the sim stopped with this play ruled out for being similar to its
// best play, and shown to be no better by more than the margin for that.
bool simmed_play_get_is_close_to_best(const SimmedPlay *simmed_play);
// The rollouts behind the play's samples: a bag-cycled sample stands for its
// rotations' rollouts, so this can exceed the stats' sample counts.
uint64_t simmed_play_get_num_rollouts(const SimmedPlay *simmed_play);
const Stat *simmed_play_get_utility_stat(const SimmedPlay *simmed_play);
// The exactly order-independent means compare_simmed_plays ranks by. They are
// bit-reproducible for a given sample multiset, unlike the Stat means above.
double simmed_play_get_exact_equity_mean(const SimmedPlay *simmed_play);
double simmed_play_get_exact_win_pct_mean(const SimmedPlay *simmed_play);
double simmed_play_get_exact_utility_mean(const SimmedPlay *simmed_play);
bool simmed_play_get_utility_w_spread_is_set(const SimmedPlay *simmed_play);
int simmed_play_get_play_index_by_sort_type(const SimmedPlay *simmed_play);
uint64_t simmed_play_get_seed(SimmedPlay *simmed_play);
// The seed simmed_play_get_seed would return after `ahead` more calls,
// without advancing the stream.
uint64_t simmed_play_peek_seed(SimmedPlay *simmed_play, uint64_t ahead);
// Each simmed_play_add_* function applies its contribution to simmed_play,
// or, when record is non-NULL, writes it to record instead, to be applied by
// simmed_play_apply_sample_record. A record must be cleared with
// simmed_play_sample_record_clear before a sample starts filling it.
void simmed_play_sample_record_clear(SimmedPlaySampleRecord *record);
void simmed_play_add_stats_for_ply(SimmedPlay *simmed_play, int ply_index,
                                   const Move *move,
                                   SimmedPlaySampleRecord *record);
void simmed_play_add_equity_stat(SimmedPlay *simmed_play, Equity initial_spread,
                                 Equity spread, Equity leftover,
                                 SimmedPlaySampleRecord *record);
double simmed_play_add_win_pct_stat(const WinPct *wp, SimmedPlay *simmed_play,
                                    Equity spread, Equity leftover,
                                    game_end_reason_t game_end_reason,
                                    int bag_tiles, int on_turn_rack_tiles,
                                    int off_turn_rack_tiles, bool plies_are_odd,
                                    SimmedPlaySampleRecord *record);
void simmed_play_add_utility_stat(SimmedPlay *simmed_play, double utility,
                                  SimmedPlaySampleRecord *record);
void simmed_play_apply_sample_record(SimmedPlay *simmed_play,
                                     const SimmedPlaySampleRecord *record);

typedef struct SimResults SimResults;

SimResults *sim_results_create(const double cutoff);
// Allocate a new SimResults whose state mirrors sim_results. Every Stat,
// PRNG state, heat map, BAIResult, and SimmedPlay is independently owned by
// the duplicate; mutexes are fresh. The TUI saves one per game turn so the
// analysis can later be resumed onto the prior samples.
SimResults *sim_results_duplicate(SimResults *sim_results);
// Resets the results to simulate the plays of `move_list`, made from `rack`
// against `known_opp_rack` (NULL for none). A NULL `rack` keeps the racks the
// results have, as a resumed sim and LAMC's search do. The plays and the racks
// change together, under the display lock, so that a status shown while a sim
// starts never takes one sim's plays out of another's rack. The BAI result
// restarts with them, so that the status says the sim is running and times it
// from the reset, not from the last sim.
void sim_results_reset(const MoveList *move_list, SimResults *sim_results,
                       int num_plies, uint64_t seed, bool use_heat_map,
                       const Rack *rack, const Rack *known_opp_rack);
void sim_results_destroy(SimResults *sim_results);
// Empties the results (no plays, no iterations) and marks them invalid,
// keeping their allocations, so nothing reads the last sim's results as this
// one's before it starts.
void sim_results_clear(SimResults *sim_results);

int sim_results_get_number_of_plays(const SimResults *sim_results);
int sim_results_get_num_plies(const SimResults *sim_results);
uint64_t sim_results_get_node_count(const SimResults *sim_results);
void sim_results_increment_node_count(SimResults *sim_results);
uint64_t sim_results_get_iteration_count(const SimResults *sim_results);
void sim_results_increment_iteration_count(SimResults *sim_results);
void sim_results_add_iteration_count(SimResults *sim_results, uint64_t count);
SimmedPlay *sim_results_get_simmed_play(const SimResults *sim_results,
                                        int index);
// The play worth at least as much as this one, itself not dominated, or NULL if
// this one is not dominated.
const SimmedPlay *
sim_results_get_dominating_play(const SimResults *sim_results,
                                const SimmedPlay *simmed_play);
void sim_results_set_play_is_dominated(const SimResults *sim_results,
                                       int play_index,
                                       int dominating_play_index);
void sim_results_set_play_is_close_to_best(const SimResults *sim_results,
                                           int play_index,
                                           bool is_close_to_best);
const Rack *sim_results_get_rack(const SimResults *sim_results);
const Rack *sim_results_get_known_opp_rack(const SimResults *sim_results);
BAIResult *sim_results_get_bai_result(const SimResults *sim_results);

double sim_results_get_cutoff(const SimResults *sim_results);
void sim_results_set_cutoff(SimResults *sim_results, double cutoff);
// Record the utility-blend spread weight the sim ran with; see
// sim_results_get_best_move_index for how it affects best-move selection.
// Also stamped onto each SimmedPlay, since compare_simmed_plays sees only
// the plays.
void sim_results_set_utility_w_spread(SimResults *sim_results,
                                      double utility_w_spread);
double sim_results_get_utility_w_spread(const SimResults *sim_results);
uint64_t sim_results_get_num_infer_leaves(const SimResults *sim_results);
void sim_results_set_num_infer_leaves(SimResults *sim_results,
                                      uint64_t num_infer_leaves);
// Whether every rollout of a play is the same, as when the bag is empty, so
// that the results have no error.
bool sim_results_get_is_exact(const SimResults *sim_results);
void sim_results_set_is_exact(SimResults *sim_results, bool is_exact);
// Whether the census steered the last sim's rollouts (see -scensus).
bool sim_results_get_census_rollout(const SimResults *sim_results);
void sim_results_set_census_rollout(SimResults *sim_results,
                                    bool census_rollout);

void sim_results_lock_simmed_plays(SimResults *sim_results);
void sim_results_unlock_simmed_plays(SimResults *sim_results);
void sim_results_set_valid_for_current_game_state(SimResults *sim_results,
                                                  bool valid);
bool sim_results_get_valid_for_current_game_state(
    const SimResults *sim_results);
bool sim_results_lock_and_sort_display_simmed_plays(SimResults *sim_results);
void sim_results_unlock_display_infos(SimResults *sim_results);
SimmedPlay *sim_results_get_display_simmed_play(const SimResults *sim_results,
                                                int play_index);
bool sim_results_plays_are_similar(const SimResults *sim_results, int sp1_index,
                                   int sp2_index);
int sim_results_get_best_move_index(const SimResults *sim_results);
// Whether every play has a sample. A sim stopped before that has no best play
// to report: see the definition.
bool sim_results_all_plays_sampled(const SimResults *sim_results);
const Move *sim_results_get_best_move(const SimResults *sim_results);
// Mean utility (win%+spread blend in [0, 1]) of the sim's best play.
double sim_results_get_best_move_utility(const SimResults *sim_results);

#endif