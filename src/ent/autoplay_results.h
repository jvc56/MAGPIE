#ifndef AUTOPLAY_RESULTS_H
#define AUTOPLAY_RESULTS_H

#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "cube.h"
#include "cube_replay.h"
#include "cube_style.h"
#include "game.h"
#include "inference_results.h"
#include "klv.h"
#include "move.h"
#include "sim_results.h"
#include <stdbool.h>

typedef enum {
  AUTOPLAY_RECORDER_TYPE_GAME,
  AUTOPLAY_RECORDER_TYPE_FJ,
  AUTOPLAY_RECORDER_TYPE_WIN_PCT,
  AUTOPLAY_RECORDER_TYPE_LEAVES,
  AUTOPLAY_RECORDER_TYPE_POSITION,
  AUTOPLAY_RECORDER_TYPE_CUBE_STYLES,
  NUMBER_OF_AUTOPLAY_RECORDERS,
} autoplay_recorder_t;

typedef struct AutoplayResults AutoplayResults;

// How a turn's move was chosen, as the positions recorder reports it.
typedef enum {
  POSITION_ANALYSIS_STATIC,
  POSITION_ANALYSIS_SIM,
  POSITION_ANALYSIS_PEG,
  POSITION_ANALYSIS_ENDGAME,
} position_analysis_t;

// One play an endgame or PEG solve ranked. `move` carries its static equity.
typedef struct SolverRankedPlay {
  Move move;
  // PEG only: the play's win probability over the bag's draws, as a
  // percentage (the same scale as a simulation's win_percentage).
  bool has_win_percentage;
  double win_percentage;
  // The mover's projected final spread, in points. Unknown, and left out of
  // what is recorded, for a PEG play ranked only on who wins (see
  // PegRankedCand.spread_unknown).
  double mean_spread;
  bool spread_unknown;
  // The endgame depth the play was ranked at (a PEG play's deepest tier; 0 is
  // PEG's greedy seed).
  int fidelity_plies;
} SolverRankedPlay;

// The analysis behind a turn a solver decided, best play first. NULL for a
// static or simulated turn, which the recorder reads from the move list and
// simulation results instead.
typedef struct SolverAnalysis {
  position_analysis_t type;
  // How many plays the solver ranked, before any cap.
  int num_moves;
  const SolverRankedPlay *plays;
  int num_plays;
} SolverAnalysis;

typedef struct AutoplayGameTiming {
  bool active[2];
  double seconds_used[2];
  double overtime_seconds[2];
  int penalty_points[2];
} AutoplayGameTiming;

// A game's doubling cube as the game left it, and the doubles each player made
// and had accepted. Zeroed for a game without a cube.
typedef struct AutoplayCubeGame {
  Cube cube;
  int num_doubles[2];
  int num_accepted[2];
  // The game's turns for the cubestyles recorder, or NULL without it.
  const CubeReplay *replay;
} AutoplayCubeGame;

AutoplayResults *autoplay_results_create(void);
AutoplayResults *
autoplay_results_create_empty_copy(const AutoplayResults *orig);
void autoplay_results_set_options(AutoplayResults *autoplay_results,
                                  const char *options_str,
                                  ErrorStack *error_stack);
void autoplay_results_destroy(AutoplayResults *autoplay_results);
void autoplay_results_reset(AutoplayResults *autoplay_results);

// The most inferred leaves a captured position keeps: inference for a
// position that is captured keeps a list of at least this many.
enum { AUTOPLAY_CAPTURED_INFERENCE_LEAVES = 10 };

// inference_results is the inference behind this turn's simulation, when the
// player inferred the opponent's leave before simming; NULL otherwise.
void autoplay_results_add_move(
    AutoplayResults *autoplay_results, const Game *game, const Move *move,
    const Move *previous_move, const Rack *leave, const MoveList *move_list,
    SimResults *sim_results, InferenceResults *inference_results,
    const SolverAnalysis *solver_analysis, int game_number,
    int pair_game_number, int turn_number, int play_cap);
// Appends a "moves" array field -- the ranked plays of one analysed position --
// to the JSON object being written to sb. With sim_results (a simming player)
// the plays come in the simulation's ranking, each with its win percentage,
// blended utility and up to max_plies per-ply statistics; without it they come
// in move-list order with score and equity only. play_cap > 0 limits how many
// plays are written. Shared by captured in-game positions and the contribute
// opening-rack executor, so both report the same fields the same way. Returns
// how many plays were ranked before the cap.
int autoplay_results_write_ranked_plays_json(StringBuilder *sb, bool *first,
                                             const Game *game,
                                             const MoveList *move_list,
                                             SimResults *sim_results,
                                             int play_cap, int max_plies);
void autoplay_results_add_game(AutoplayResults *autoplay_results,
                               const Game *game, int turns, bool divergent,
                               uint64_t seed);
// pair_game is the first game of a mirrored pair when game is its second,
// else NULL (see the pair spread statistic in the results), and
// pair_cube_game its cube. cube_game is NULL when not tracked. opening_tiles
// and opening_equity describe the game's opening move for the
// opening-length statistic (tiles played and the static equity it was
// chosen with, in points); pass -1 and 0.0 when not tracked.
void autoplay_results_add_game_with_pair(
    AutoplayResults *autoplay_results, const Game *game, int turns,
    bool divergent, uint64_t seed, const AutoplayGameTiming *timing,
    const AutoplayCubeGame *cube_game, const Game *pair_game,
    const AutoplayCubeGame *pair_cube_game, int opening_tiles,
    double opening_equity);
void autoplay_results_add_game_with_timing(AutoplayResults *autoplay_results,
                                           const Game *game, int turns,
                                           bool divergent, uint64_t seed,
                                           const AutoplayGameTiming *timing);

// Records one completed game pair as a single pentanomial observation.
// `game1` and `game2` are the two games of the pair, which share a seed and
// differ only in which player moved first; player index 0 is the same player
// in both. The pair lands in the bucket given by player 0's score across the
// two games in half-points (0 = lost both, 2 = split, 4 = won both).
//
// Called once per pair, in addition to the two per-game
// autoplay_results_add_game calls, and only in paired mode. The pair -- not
// the game -- is the independent unit of a paired run, which is why the
// counts this builds are what a statistical test should consume: the two
// games of a pair share a seed and are not independent observations.
void autoplay_results_add_game_pair(AutoplayResults *autoplay_results,
                                    const Game *game1,
                                    const AutoplayCubeGame *cube_game1,
                                    const Game *game2,
                                    const AutoplayCubeGame *cube_game2);

// The positions recorder's "divergentpositions" mode, which keeps only each
// game pair's first divergence: both games' positions at the first turn the
// two games play different moves, or none for a pair played identically.
//
// The recorder cannot tell which turn that is when it records a position --
// the second game's move is not chosen yet -- so in this mode it holds what it
// records until the pair's play commits it (the first divergence) or discards
// it (any other turn). Outside the mode, both are no-ops on a recorder that
// keeps every position as it records it.
bool autoplay_results_keeps_first_divergences(
    const AutoplayResults *autoplay_results);
void autoplay_results_commit_positions(AutoplayResults *autoplay_results);
void autoplay_results_discard_positions(AutoplayResults *autoplay_results);
void autoplay_results_consolidate(AutoplayResults **autoplay_results_list,
                                  int list_size, AutoplayResults *primary);

// Returns a finished autoplay run's results as a JSON object, one key per
// active recorder -- the same "each recorder decides how it writes itself"
// design as autoplay_results_to_string, just producing JSON instead of
// human/status text. This is what the contribution client submits.
//
// The returned string is owned by autoplay_results, not the caller: it is
// cached and freed on the next call (or when autoplay_results is destroyed),
// so callers that need to keep it past that point must copy it themselves.
//
// The game recorder (when active) writes "all_games" (game counts and score
// moments, read straight out of the recorder rather than parsed back out of
// formatted output) and, when `show_divergent` is true, two more entries
// describing the paired run:
//
//   "pentanomial"     five counts over *every* completed pair, indexed by
//                     player 1's half-point score across the pair. This is
//                     the statistically meaningful summary of a paired run:
//                     the pair is the independent unit, and pairs that played
//                     identically are 1-1 ties that belong in the sample.
//   "divergent_games" the subset whose two games did not play identically.
//                     A diagnostic -- it says how often the two players
//                     actually differ -- and NOT a sample to run a test on,
//                     since selecting it conditions on the outcome.
//
// The positions recorder (when active) writes "positions" -- every position,
// or with "divergentpositions" only each pair's first divergence: each worker
// thread accumulates its own captures, and consolidation renders all of them
// into this recorder's share of the JSON, so they are *not* in game or turn
// order -- each carries its own game and turn number.
const char *autoplay_results_get_json(AutoplayResults *autoplay_results,
                                      bool show_divergent);

// Leave generation only. Set by postgen_prebroadcast_func once a
// generation's RackList target is reached (or leavegen_max_games ends the
// run first); NULL otherwise. See the struct comment in autoplay_results.c.
void autoplay_results_set_leave_results_json(AutoplayResults *autoplay_results,
                                             char *leave_results_json);
const char *autoplay_results_get_leave_results_json(
    const AutoplayResults *autoplay_results);

// The doubling cube's limit in the games to come (see cube.h), or
// CUBE_LIMIT_OFF.
void autoplay_results_set_cube_limit(AutoplayResults *autoplay_results,
                                     int cube_limit);
// The match of the games, and for the cubestyles recorder the one every game is
// taken as part of (see AutoplayArgs).
void autoplay_results_set_cube_match(AutoplayResults *autoplay_results,
                                     const CubeMatch *cube_match);
// The cubestyles recorder's limit in the games to come, and the cube players it
// compares.
void autoplay_results_set_replay_cube(AutoplayResults *autoplay_results,
                                      int cube_limit,
                                      const CubeStyleList *style_list);
char *autoplay_results_to_string(AutoplayResults *autoplay_results,
                                 bool human_readable, bool show_divergent);
char *autoplay_results_get_status(AutoplayResults *autoplay_results);
void string_builder_add_winning_player_confidence(StringBuilder *sb,
                                                  double p0_total,
                                                  double p1_total,
                                                  uint64_t total_games);
void autoplay_results_set_write_buffer_size(AutoplayResults *autoplay_results,
                                            size_t write_buffer_size);
size_t
autoplay_results_get_write_buffer_size(AutoplayResults *autoplay_results);
void autoplay_results_set_data_paths(AutoplayResults *autoplay_results,
                                     const char *data_paths);
void autoplay_results_set_ld(AutoplayResults *autoplay_results,
                             const LetterDistribution *ld);
void autoplay_results_set_klv(AutoplayResults *autoplay_results, KLV *klv);
uint64_t autoplay_results_build_option(autoplay_recorder_t recorder_type);
uint64_t autoplay_results_get_options(const AutoplayResults *autoplay_results);
void autoplay_results_set_players_data(AutoplayResults *autoplay_results,
                                       const PlayersData *players_data);
void autoplay_results_set_play_chooser_config(
    AutoplayResults *autoplay_results, const bool active[2],
    const double time_control_seconds[2], int overtime_penalty_points,
    double overtime_period_seconds);
void autoplay_results_set_status_data(AutoplayResults *autoplay_results,
                                      AutoplayResults **results_list,
                                      int results_list_size, bool finished,
                                      bool human_readable, bool show_divergent);
#endif
