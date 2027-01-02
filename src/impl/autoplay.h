#ifndef AUTOPLAY_H
#define AUTOPLAY_H

#include "../def/autoplay_defs.h"
#include "../ent/autoplay_results.h"
#include "../ent/autoplay_solver_settings.h"
#include "../ent/cube.h"
#include "../ent/cube_match_strategy.h"
#include "../ent/cube_style.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include "../ent/rack.h"
#include "../ent/sim_args.h"
#include "../ent/thread_control.h"
#include "../util/io_util.h"
#include "cube_player.h"
#include "play_chooser.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct GameStringOptions GameStringOptions;

// Told of every move autoplay plays, just before it plays it: game is the
// position the move is made from (the mover's whole rack on it), leave the
// tiles the mover keeps, worker_index the autoplay worker playing the game
// (from 0 to the run's num_threads - 1; each worker calls from its own
// thread). game_number, pair_game_number and turn_number say where the move
// was played.
typedef void (*autoplay_move_observer_t)(void *data, int worker_index,
                                         const Game *game, const Move *move,
                                         const Rack *leave,
                                         uint64_t game_number,
                                         int pair_game_number, int turn_number);

typedef struct AutoplayArgs {
  const char *num_games_or_min_rack_targets;
  int games_before_force_draw_start;
  // Optional: racks that restrict which racks leavegen's RackList ever
  // selects as rare (see rack_list_create). Only meaningful with
  // AUTOPLAY_TYPE_LEAVE_GEN. num_forced_racks 0 means every rack is
  // eligible, as leavegen normally expects.
  const char *const *forced_racks;
  int num_forced_racks;
  // How many ranked plays the positions recorder reports per captured
  // position, when active. Sizes each static player's move list up front
  // (see autoplay_worker_create) and is threaded through to
  // positions_data_add_move via RecorderArgs.play_cap.
  // How many ranked plays the positions recorder keeps per captured
  // position, by seat: each player's own num_plays_recorded.
  int position_play_caps[2];
  // AUTOPLAY_TYPE_LEAVE_GEN only: a hard cap on games played across the whole
  // run, independent of whether the generations' rack targets are ever
  // reached. Leavegen otherwise stops only on its targets -- there is no
  // per-generation game count anywhere in num_games_or_min_rack_targets,
  // which carries the targets themselves -- so without this a run is
  // unbounded, which is what 0 means and what the CLI leavegen command does.
  // A contribute leave_generation task, whose single generation's target
  // belongs to the server rather than to the task, sets this so the task
  // cannot run indefinitely when its own forced-rack subset never reaches
  // that target.
  uint64_t leavegen_max_games;
  // AUTOPLAY_TYPE_LEAVE_GEN only: whether each generation's KLV, leaves CSV
  // and report are written into the data directory. The CLI leavegen command
  // writes them. A contribute leave_generation task does not: its results go
  // back in the task response, and a contributor's data directory need not be
  // writable. A run that does not write them leaves each generation's rack
  // equities as JSON in the results instead
  // (autoplay_results_get_leave_results_json).
  bool leavegen_write_files;
  // Output name for the PAT weights trained by
  // AUTOPLAY_TYPE_PAT_GEN; per-generation snapshots are written as
  // <name>_gen_<N>.pat. Only meaningful for that autoplay type.
  const char *pat_gen_output_name;
  // Plies of net result a PAT training label spans; see
  // PATPendingObservation.
  int pat_label_plies;
  bool use_game_pairs;
  // Whether the players' inferences carry over between an opponent's turns
  // (see inference_carry.h).
  bool inference_carry;
  // Sim steering of each player's own inferences (see inference_steer.h): the
  // racks sampled, or 0 for none, the rollouts of each play, and the most tiles
  // in the bag before a play that is steered. PlayChooser decides for itself.
  int inference_steer_racks[2];
  int inference_steer_rollouts[2];
  int inference_steer_max_bag[2];
  // How far each player's own inferences trust what the opponent did with the
  // doubling cube (see inference_cube.h). PlayChooser's is in its strategy.
  double inference_cube_trust[2];
  bool human_readable;
  bool print_boards;
  // Whether the run ends by printing its results. Off for a contribute task,
  // whose results go back to the server rather than to the terminal.
  bool print_results;
  autoplay_t type;
  const char *data_paths;
  GameArgs *game_args;
  int num_threads;
  int print_interval;
  uint64_t seed;
  ThreadControl *thread_control;
  const GameStringOptions *game_string_options;
  multi_threading_mode_t multi_threading_mode;
  double cutoff;
  SimArgs p1_sim_args;
  SimArgs p2_sim_args;
  bool use_play_chooser[2];
  // Total clock for each PlayChooser player. Zero means untimed.
  double time_control_seconds[2];
  int overtime_penalty_points;
  double overtime_period_seconds;
  // Templates copied into each game runner, which supplies the per-game
  // timer and seed before constructing its choosers.
  PlayChooserStrategy play_chooser_strategies[2];
  // Each player's endgame and pre-endgame solving (see
  // AutoplaySolverSettings). Only AUTOPLAY_TYPE_DEFAULT reads them: a leavegen
  // game ends before the bag is small enough for either solver.
  AutoplaySolverSettings solver_settings[2];
  // Each player's movegen budget for one move (-mb1, -mb2); 0 is none.
  uint64_t movegen_budget[2];
  // The doubling cube's limit (see cube.h), or CUBE_LIMIT_OFF for games without
  // one, and how each player plays the cube.
  int cube_limit;
  CubeStyle cube_styles[2];
  // For the cubestyles recorder, which compares these cube players over games
  // played without a cube: the limit of the cube they would have.
  int replay_cube_limit;
  // The match the games with a cube are part of, and its score at the start of
  // each match; or for the cubestyles recorder before each game. Its strategy
  // is NULL without a match.
  CubeMatch cube_match;
  cube_match_start_t cube_match_start;
  const CubeMatchStrategy *cube_match_strategy;
  CubeStyleList replay_cube_styles;
  // Whether each player plays the opening book's best play on turn 0 (-book1,
  // -book2), and the book they play it from (-obook), which the caller owns;
  // NULL when none is loaded.
  bool use_book[2];
  const OpeningBook *opening_book;
  // While the bag holds more than this many tiles, both players play their
  // top static equity play instead of their own choice, so that a game pair
  // reaches the same late position before its players' choices differ. 0
  // for never.
  int static_until_bag;
  // The run's whole thread count. num_threads above is how many autoplay
  // workers it runs, a game at a time each: all of them under pgp, or one
  // simulating on every thread under igp. Autoplay divides this between the
  // games it plays at once for their endgame and PEG solves (see
  // autoplay_solver_num_threads).
  int total_num_threads;
  // Fraction of memory the run's one endgame transposition table takes,
  // shared by every worker's endgame and PEG leaf solves.
  double solver_tt_fraction_of_mem;
  // Optional: told of every move (see autoplay_move_observer_t), with
  // move_observer_data. NULL for none.
  autoplay_move_observer_t move_observer;
  void *move_observer_data;
} AutoplayArgs;

void autoplay(const AutoplayArgs *args, AutoplayResults *autoplay_results,
              ErrorStack *error_stack);

// The threads each endgame or PEG solve gets in a run of `total_num_threads`
// threads that plays `num_concurrent_games` games at once: an even share, at
// least one. A solve takes its threads on top of the game's own, and each of
// its threads holds a move generator from the pool of MAX_THREADS while it
// lives, so giving every one of N concurrent games' solves all N threads
// (N + N^2 at once) exhausts the pool from N = 22; shared, they take at most
// N more.
int autoplay_solver_num_threads(int total_num_threads,
                                int num_concurrent_games);

// Benchmark instrumentation: returns accumulated sim iteration count across
// all autoplay sims since process start (or last reset). Used by simbench.
uint64_t autoplay_get_total_sim_iterations(void);
void autoplay_reset_total_sim_iterations(void);

// Benchmark mode: when enabled, the sim still runs at every turn (for timing
// and iteration counts) but autoplay plays the top-equity static move
// instead of the sim's selection. This produces a deterministic game
// trajectory so RIT/BAI variants can be compared over identical positions.
void autoplay_set_bench_static_move(bool enabled);
bool autoplay_get_bench_static_move(void);

int autoplay_overtime_penalty_points(double overtime_seconds,
                                     int points_per_period,
                                     double period_seconds);

#endif
