#include "autoplay_results.h"

#include "../compat/cfile.h"
#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../def/board_defs.h"
#include "../def/contribute_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/inference_defs.h"
#include "../def/klv_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../impl/cgp.h"
#include "../str/move_string.h"
#include "../str/rack_string.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/math_util.h"
#include "../util/string_util.h"
#include "bag.h"
#include "cube.h"
#include "cube_replay.h"
#include "cube_style.h"
#include "data_filepaths.h"
#include "encoded_rack.h"
#include "equity.h"
#include "game.h"
#include "inference_results.h"
#include "klv.h"
#include "klv_csv.h"
#include "leave_rack.h"
#include "letter_distribution.h"
#include "move.h"
#include "player.h"
#include "players_data.h"
#include "rack.h"
#include "sim_results.h"
#include "stats.h"
#include "win_pct_counts.h"
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DEFAULT_WRITE_BUFFER_SIZE = 1024 };

typedef struct RecorderArgs {
  const Game *game;
  const Move *move;
  // The move played on the previous turn of this same game, or NULL on the
  // first turn. Distinct from `move`, which is this turn's chosen move.
  const Move *previous_move;
  // The ranked candidates this turn, not just the one chosen. Reused across
  // turns by the caller, so a recorder must copy rather than retain it.
  const MoveList *move_list;
  // The simulation behind this turn, when the player simmed. Carries the
  // per-play win percentage and per-ply statistics the move list does not.
  SimResults *sim_results;
  // The inference behind that simulation, when the player inferred the
  // opponent's leave from their previous move before simming; NULL otherwise.
  InferenceResults *inference_results;
  // The solve behind this turn, when an endgame or PEG solve chose the move.
  // Takes precedence over move_list and sim_results, which then describe an
  // earlier turn.
  const SolverAnalysis *solver_analysis;
  int game_number;
  int pair_game_number;
  int turn_number;
  const Rack *leave;
  int number_of_turns;
  uint64_t seed;
  bool divergent;
  bool human_readable;
  const AutoplayGameTiming *timing;
  // How many ranked plays the positions recorder should keep per captured
  // position. Unused by every other recorder.
  int play_cap;
  // The opening move's tile count and the static equity it was chosen
  // with (whole points, the opener's view), for the opening-length
  // statistic; opening_tiles < 0 when the game had no tile-placement
  // opening (or the caller does not track it).
  int opening_tiles;
  double opening_equity;
  // The first game of a mirrored pair when this is its second game, else
  // NULL: the pair's combined spread is the paired unit for comparing two
  // players, the tile luck the mirror cancels being most of a single
  // game's variance.
  const Game *pair_game;
  // The doubling cubes of game and pair_game, or NULL when not tracked.
  const AutoplayCubeGame *cube_game;
  const AutoplayCubeGame *pair_cube_game;
} RecorderArgs;

// Read-only data shared across all recorder types
typedef struct RecorderContext {
  size_t write_buffer_size;
  char *data_paths;
  const LetterDistribution *ld;
  KLV *klv;
  const PlayersData *players_data;
  bool play_chooser_active[2];
  double time_control_seconds[2];
  int overtime_penalty_points;
  double overtime_period_seconds;
  int cube_limit;
  int replay_cube_limit;
  CubeMatch cube_match;
  CubeStyleList replay_cube_styles;
  // The positions recorder keeps only each game pair's first divergence: the
  // two positions, one per game, at the first turn the pair's games play
  // different moves. Set by the "divergentpositions" option. Until the pair's
  // play says whether a turn is that one, its positions are held uncommitted
  // (autoplay_results_commit_positions, autoplay_results_discard_positions).
  bool positions_at_first_divergence;
} RecorderContext;

typedef struct Recorder Recorder;

typedef void (*recorder_reset_func_t)(Recorder *);
typedef void (*recorder_create_data_func_t)(Recorder *);
typedef void (*recorder_destroy_data_func_t)(Recorder *);
typedef void (*recorder_add_move_func_t)(Recorder *, const RecorderArgs *);
typedef void (*recorder_add_game_func_t)(Recorder *, const RecorderArgs *);
typedef void (*recorder_consolidate_func_t)(Recorder **, int, Recorder *);
typedef char *(*recorder_str_func_t)(Recorder *, const RecorderArgs *);
typedef char *(*recorder_json_func_t)(Recorder *, const RecorderArgs *);

struct Recorder {
  void *data;
  void *thread_shared_data;
  bool owns_thread_shared_data;
  const RecorderContext *recorder_context;
  recorder_reset_func_t reset_func;
  recorder_destroy_data_func_t destroy_data_func;
  recorder_add_move_func_t add_move_func;
  recorder_add_game_func_t add_game_func;
  recorder_consolidate_func_t consolidate_func;
  recorder_str_func_t str_func;
  recorder_json_func_t json_func;
};

struct AutoplayResults {
  uint64_t options;
  bool owns_recorder_context;
  RecorderContext *recorder_context;
  Recorder *recorders[NUMBER_OF_AUTOPLAY_RECORDERS];
  // Autoplay results for the worker threads to query the status midjob
  AutoplayResults **results_list;
  int results_list_size;
  bool finished;
  bool human_readable;
  bool show_divergent;
  cpthread_mutex_t mutex;
  // Owned by this AutoplayResults; set by autoplay_results_get_json, freed
  // here rather than handed off to the caller.
  char *cached_json;
  // Leave generation only: the "{"racks":[...]}" rendering of the run's
  // RackList, stashed by postgen_prebroadcast_func (autoplay.c) at the one
  // point RackList is both populated and still alive -- it is destroyed
  // inside autoplay() before returning, so this is the only way a caller
  // (config_contribute_leave_gen) can read it afterward. NULL outside
  // leavegen mode.
  char *leave_results_json;
};

// Generic recorders

void add_move_noop(Recorder __attribute__((unused)) * recorder,
                   const RecorderArgs __attribute__((unused)) * args) {}

void add_game_noop(Recorder __attribute__((unused)) * recorder,
                   const RecorderArgs __attribute__((unused)) * args) {}

char *get_str_noop(Recorder __attribute__((unused)) * recorder,
                   const RecorderArgs __attribute__((unused)) * args) {
  return NULL;
}

char *get_json_noop(Recorder __attribute__((unused)) * recorder,
                    const RecorderArgs __attribute__((unused)) * args) {
  return NULL;
}

// Game Recorder

// The powers of two up to CUBE_MAX_LIMIT.
enum { CUBE_DATA_NUM_STAKES = 21 };

// How games with a doubling cube went.
typedef struct CubeData {
  // Player 0's points a game, and those summed over both games of a mirrored
  // pair, one sample per completed pair.
  Stat *p0_points;
  Stat *pair_points;
  // The doubles each player made, and had accepted.
  uint64_t num_doubles[2];
  uint64_t num_accepted[2];
  uint64_t games_declined;
  // Games by the logarithm of their final stake.
  uint64_t games_by_stake[CUBE_DATA_NUM_STAKES];
  // The matches each player won.
  uint64_t matches_won[2];
} CubeData;

typedef struct GameData {
  uint64_t total_games;
  uint64_t total_turns;
  uint64_t p0_wins;
  uint64_t p0_losses;
  uint64_t p0_ties;
  uint64_t p0_firsts;
  Stat *p0_score;
  Stat *p1_score;
  Stat *turns;
  // Player 0's spread summed over both games of a mirrored pair, one
  // sample per completed pair (see RecorderArgs.pair_game).
  Stat *pair_spread;
  // Opening-length diagnostic, one Stat per opening tile count: the
  // opener's final spread less the static equity the opening move was
  // chosen with. What static evaluation misses about opening length, if
  // anything, is the difference between these means.
  Stat *opening_residual[RACK_SIZE + 1];
  double total_seconds_used[2];
  double total_overtime_seconds[2];
  uint64_t overtime_games[2];
  uint64_t penalty_points[2];
  int game_end_reasons[NUMBER_OF_GAME_END_REASONS];
  CubeData cube_data;
  cpthread_mutex_t mutex;
} GameData;

static void cube_data_reset(CubeData *cube_data) {
  stat_reset(cube_data->p0_points);
  stat_reset(cube_data->pair_points);
  for (int player_index = 0; player_index < 2; player_index++) {
    cube_data->num_doubles[player_index] = 0;
    cube_data->num_accepted[player_index] = 0;
  }
  cube_data->games_declined = 0;
  cube_data->matches_won[0] = 0;
  cube_data->matches_won[1] = 0;
  for (int stake_idx = 0; stake_idx < CUBE_DATA_NUM_STAKES; stake_idx++) {
    cube_data->games_by_stake[stake_idx] = 0;
  }
}

// Player 0's points in a finished game: the cube's if it has one, and otherwise
// 1 for a win, 0 for a tie and -1 for a loss.
static int game_get_p0_points(const Game *game,
                              const AutoplayCubeGame *cube_game) {
  const int spread = equity_to_int(player_get_score(game_get_player(game, 0))) -
                     equity_to_int(player_get_score(game_get_player(game, 1)));
  if (cube_game != NULL && cube_is_used(&cube_game->cube)) {
    return cube_get_points(&cube_game->cube, 0, int_to_equity(spread));
  }
  if (spread == 0) {
    return 0;
  }
  return spread > 0 ? 1 : -1;
}

static void cube_data_add_game(CubeData *cube_data, const RecorderArgs *args) {
  const AutoplayCubeGame *cube_game = args->cube_game;
  if (cube_game == NULL || !cube_is_used(&cube_game->cube)) {
    return;
  }
  const int p0_points = game_get_p0_points(args->game, cube_game);
  stat_push(cube_data->p0_points, p0_points, 1);
  if (args->pair_game != NULL) {
    stat_push(cube_data->pair_points,
              p0_points +
                  game_get_p0_points(args->pair_game, args->pair_cube_game),
              1);
  }
  for (int player_index = 0; player_index < 2; player_index++) {
    cube_data->num_doubles[player_index] +=
        (uint64_t)cube_game->num_doubles[player_index];
    cube_data->num_accepted[player_index] +=
        (uint64_t)cube_game->num_accepted[player_index];
  }
  if (cube_game->cube.offer == CUBE_OFFER_DECLINED) {
    cube_data->games_declined++;
  }
  int stake_idx = 0;
  while ((1 << stake_idx) < cube_game->cube.value) {
    stake_idx++;
  }
  cube_data->games_by_stake[stake_idx]++;
  CubeMatch match = cube_game->cube.match;
  cube_match_add_points(&match, p0_points);
  const int match_winner_index = cube_match_get_winner(&match);
  if (match_winner_index != CUBE_NO_PLAYER) {
    cube_data->matches_won[match_winner_index]++;
  }
}

// Adds what other counted, but not its points.
static void cube_data_add_counts(CubeData *cube_data, const CubeData *other) {
  for (int player_index = 0; player_index < 2; player_index++) {
    cube_data->num_doubles[player_index] += other->num_doubles[player_index];
    cube_data->num_accepted[player_index] += other->num_accepted[player_index];
    cube_data->matches_won[player_index] += other->matches_won[player_index];
  }
  cube_data->games_declined += other->games_declined;
  for (int stake_idx = 0; stake_idx < CUBE_DATA_NUM_STAKES; stake_idx++) {
    cube_data->games_by_stake[stake_idx] += other->games_by_stake[stake_idx];
  }
}

void game_data_reset(GameData *gd) {
  gd->total_games = 0;
  gd->total_turns = 0;
  gd->p0_wins = 0;
  gd->p0_losses = 0;
  gd->p0_ties = 0;
  gd->p0_firsts = 0;
  stat_reset(gd->p0_score);
  stat_reset(gd->p1_score);
  stat_reset(gd->turns);
  stat_reset(gd->pair_spread);
  for (int i = 0; i <= RACK_SIZE; i++) {
    stat_reset(gd->opening_residual[i]);
  }
  cube_data_reset(&gd->cube_data);
  for (int i = 0; i < 2; i++) {
    gd->total_seconds_used[i] = 0.0;
    gd->total_overtime_seconds[i] = 0.0;
    gd->overtime_games[i] = 0;
    gd->penalty_points[i] = 0;
  }
  for (int i = 0; i < NUMBER_OF_GAME_END_REASONS; i++) {
    gd->game_end_reasons[i] = 0;
  }
}

GameData *game_data_create(void) {
  GameData *game_data = malloc_or_die(sizeof(GameData));
  game_data->p0_score = stat_create(true);
  game_data->p1_score = stat_create(true);
  game_data->turns = stat_create(true);
  game_data->pair_spread = stat_create(true);
  for (int i = 0; i <= RACK_SIZE; i++) {
    game_data->opening_residual[i] = stat_create(true);
  }
  game_data->cube_data.p0_points = stat_create(true);
  game_data->cube_data.pair_points = stat_create(true);
  game_data_reset(game_data);
  cpthread_mutex_init(&game_data->mutex);
  return game_data;
}

void game_data_destroy(GameData *gd) {
  if (!gd) {
    return;
  }
  stat_destroy(gd->p0_score);
  stat_destroy(gd->p1_score);
  stat_destroy(gd->turns);
  stat_destroy(gd->pair_spread);
  for (int i = 0; i <= RACK_SIZE; i++) {
    stat_destroy(gd->opening_residual[i]);
  }
  stat_destroy(gd->cube_data.p0_points);
  stat_destroy(gd->cube_data.pair_points);
  free(gd);
}

void game_data_add_game(GameData *gd, const RecorderArgs *args) {
  const Game *game = args->game;
  const int turns = args->number_of_turns;
  const int p0_game_score =
      equity_to_int(player_get_score(game_get_player(game, 0)));
  const int p1_game_score =
      equity_to_int(player_get_score(game_get_player(game, 1)));
  const int p0_points = game_get_p0_points(game, args->cube_game);
  cpthread_mutex_lock(&gd->mutex);
  gd->total_games++;
  if (p0_points > 0) {
    gd->p0_wins++;
  } else if (p0_points < 0) {
    gd->p0_losses++;
  } else {
    gd->p0_ties++;
  }
  if (game_get_starting_player_index(game) == 0) {
    gd->p0_firsts++;
  }
  stat_push(gd->p0_score, (double)p0_game_score, 1);
  stat_push(gd->p1_score, (double)p1_game_score, 1);
  stat_push(gd->turns, (double)turns, 1);
  if (args->pair_game != NULL) {
    const int pair_p0_score =
        equity_to_int(player_get_score(game_get_player(args->pair_game, 0)));
    const int pair_p1_score =
        equity_to_int(player_get_score(game_get_player(args->pair_game, 1)));
    stat_push(gd->pair_spread,
              (double)((p0_game_score - p1_game_score) +
                       (pair_p0_score - pair_p1_score)),
              1);
  }
  if (args->opening_tiles >= 0 && args->opening_tiles <= RACK_SIZE) {
    const int opener = game_get_starting_player_index(game);
    const int opener_spread = (opener == 0) ? (p0_game_score - p1_game_score)
                                            : (p1_game_score - p0_game_score);
    stat_push(gd->opening_residual[args->opening_tiles],
              (double)opener_spread - args->opening_equity, 1);
  }
  gd->total_turns += turns;
  if (args->timing != NULL) {
    for (int player_index = 0; player_index < 2; player_index++) {
      if (!args->timing->active[player_index]) {
        continue;
      }
      gd->total_seconds_used[player_index] +=
          args->timing->seconds_used[player_index];
      gd->total_overtime_seconds[player_index] +=
          args->timing->overtime_seconds[player_index];
      if (args->timing->overtime_seconds[player_index] > 0.0) {
        gd->overtime_games[player_index]++;
      }
      gd->penalty_points[player_index] +=
          (uint64_t)args->timing->penalty_points[player_index];
    }
  }
  gd->game_end_reasons[game_get_game_end_reason(game)]++;
  cube_data_add_game(&gd->cube_data, args);
  cpthread_mutex_unlock(&gd->mutex);
}

void string_builder_add_game_end_reasons(StringBuilder *sb,
                                         const GameData *gd) {
  for (int i = 0; i < NUMBER_OF_GAME_END_REASONS; i++) {
    string_builder_add_formatted_string(sb, "%d ", gd->game_end_reasons[i]);
  }
}

static bool
recorder_context_uses_play_chooser(const RecorderContext *recorder_context) {
  return recorder_context->play_chooser_active[0] ||
         recorder_context->play_chooser_active[1];
}

char *game_data_ucgi_str(const GameData *gd, bool divergent,
                         const RecorderContext *recorder_context) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb,
      "autoplay games %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64
      " %f %f %f %f ",
      gd->total_games, gd->p0_wins, gd->p0_losses, gd->p0_ties, gd->p0_firsts,
      stat_get_mean(gd->p0_score), stat_get_stdev(gd->p0_score),
      stat_get_mean(gd->p1_score), stat_get_stdev(gd->p1_score));
  string_builder_add_game_end_reasons(sb, gd);
  if (recorder_context_uses_play_chooser(recorder_context)) {
    string_builder_add_formatted_string(
        sb,
        "playchooser %d %d %.0f %.0f %.3f %.3f %.3f %.3f %" PRIu64 " %" PRIu64
        " ",
        recorder_context->play_chooser_active[0],
        recorder_context->play_chooser_active[1],
        recorder_context->time_control_seconds[0] * 1000.0,
        recorder_context->time_control_seconds[1] * 1000.0,
        gd->total_seconds_used[0] * 1000.0, gd->total_seconds_used[1] * 1000.0,
        gd->total_overtime_seconds[0] * 1000.0,
        gd->total_overtime_seconds[1] * 1000.0, gd->penalty_points[0],
        gd->penalty_points[1]);
  }
  if (recorder_context->cube_limit != CUBE_LIMIT_OFF) {
    const CubeData *cube_data = &gd->cube_data;
    string_builder_add_formatted_string(
        sb,
        "cube %d %f %f %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64
        " ",
        recorder_context->cube_limit, stat_get_mean(cube_data->p0_points),
        stat_get_stdev(cube_data->p0_points), cube_data->num_doubles[0],
        cube_data->num_doubles[1], cube_data->num_accepted[0],
        cube_data->num_accepted[1], cube_data->games_declined);
    // The divergent games aren't whole matches.
    if (!divergent && recorder_context->cube_match.target != CUBE_MATCH_OFF) {
      string_builder_add_formatted_string(
          sb, "match %d %d %" PRIu64 " %" PRIu64 " ",
          recorder_context->cube_match.target,
          recorder_context->cube_match.p0_score, cube_data->matches_won[0],
          cube_data->matches_won[1]);
    }
  }
  string_builder_add_string(sb, "\n");
  char *res = string_builder_dump_and_destroy(sb, NULL);
  return res;
}

char *get_total_int_and_percentage_string(uint64_t total, double pct) {
  return get_formatted_string("%" PRIu64 " (%2.2f%%)", total, pct * 100.0);
}

char *get_total_float_and_percentage_string(double total, double pct) {
  return get_formatted_string("%2.1f (%2.2f%%)", total, pct * 100.0);
}

char *get_score_and_dev_string(double score, double stdev) {
  return get_formatted_string("%2.2f %2.2f", score, stdev);
}

void string_builder_add_winning_player_confidence(StringBuilder *sb,
                                                  double p0_total,
                                                  double p1_total,
                                                  uint64_t total_games) {
  // Apply a continuity correction from binomial to normal distribution
  // See
  // https://library.virginia.edu/data/articles/continuity-corrections-imperfect-responses-to-slight-problems#fn1
  // for more details.
  double p0_total_corrected_pct = (p0_total - 0.5) / (double)total_games;
  double p1_total_corrected_pct = (p1_total - 0.5) / (double)total_games;

  int winning_player_num = 0;
  double winning_player_total_corrected_pct;
  if (p0_total_corrected_pct >= 0.5) {
    winning_player_num = 1;
    winning_player_total_corrected_pct = p0_total_corrected_pct;
  } else if (p1_total_corrected_pct >= 0.5) {
    winning_player_num = 2;
    winning_player_total_corrected_pct = p1_total_corrected_pct;
  }

  if (winning_player_num > 0) {
    string_builder_add_formatted_string(
        sb, "Player %d is better with confidence: %f%%\n", winning_player_num,
        odds_that_player_is_better(winning_player_total_corrected_pct,
                                   total_games));
  } else {
    string_builder_add_string(
        sb, "Results too close to determine which player is better\n");
  }
}

static char *get_timing_value_string(bool active, double value) {
  return active ? get_formatted_string("%.3f", value) : string_duplicate("-");
}

static char *get_time_control_string(bool active, double seconds) {
  if (!active) {
    return string_duplicate("-");
  }
  if (seconds <= 0.0) {
    return string_duplicate("untimed");
  }
  return get_formatted_string("%.0f", seconds * 1000.0);
}

static void
string_builder_add_play_chooser_timing(StringBuilder *sb, const GameData *gd,
                                       const RecorderContext *recorder_context,
                                       int col_width) {
  if (!recorder_context_uses_play_chooser(recorder_context)) {
    return;
  }

  string_builder_add_string(sb, "PlayChooser Timing\n\n");
  string_builder_add_table_row(sb, col_width, "", "Player 1", "Player 2");

  char *values[2];
  for (int i = 0; i < 2; i++) {
    values[i] =
        get_time_control_string(recorder_context->play_chooser_active[i],
                                recorder_context->time_control_seconds[i]);
  }
  string_builder_add_table_row(sb, col_width, "Time control (ms):", values[0],
                               values[1]);
  free(values[0]);
  free(values[1]);

  for (int i = 0; i < 2; i++) {
    const double mean_ms =
        gd->total_games > 0
            ? gd->total_seconds_used[i] * 1000.0 / (double)gd->total_games
            : 0.0;
    values[i] = get_timing_value_string(
        recorder_context->play_chooser_active[i], mean_ms);
  }
  string_builder_add_table_row(sb, col_width, "Mean time used (ms):", values[0],
                               values[1]);
  free(values[0]);
  free(values[1]);

  for (int i = 0; i < 2; i++) {
    values[i] =
        get_timing_value_string(recorder_context->play_chooser_active[i],
                                gd->total_overtime_seconds[i] * 1000.0);
  }
  string_builder_add_table_row(sb, col_width, "Total overtime (ms):", values[0],
                               values[1]);
  free(values[0]);
  free(values[1]);

  for (int i = 0; i < 2; i++) {
    values[i] = recorder_context->play_chooser_active[i]
                    ? get_formatted_string("%" PRIu64, gd->overtime_games[i])
                    : string_duplicate("-");
  }
  string_builder_add_table_row(sb, col_width, "Overtime games:", values[0],
                               values[1]);
  free(values[0]);
  free(values[1]);

  for (int i = 0; i < 2; i++) {
    values[i] = recorder_context->play_chooser_active[i]
                    ? get_formatted_string("%" PRIu64, gd->penalty_points[i])
                    : string_duplicate("-");
  }
  string_builder_add_table_row(sb, col_width, "Penalty points:", values[0],
                               values[1]);
  free(values[0]);
  free(values[1]);

  string_builder_add_formatted_string(
      sb, "Rate: %d point%s per started %.0f ms\n\n",
      recorder_context->overtime_penalty_points,
      recorder_context->overtime_penalty_points == 1 ? "" : "s",
      recorder_context->overtime_period_seconds * 1000.0);
}

// Says where the match's Crawford game is, if it has one.
static void string_builder_add_crawford(StringBuilder *sb,
                                        const CubeMatch *cube_match) {
  if (cube_match->crawford == CUBE_CRAWFORD_PLAYED) {
    string_builder_add_string(sb, " after the Crawford game");
  } else if (cube_match_is_crawford_game(cube_match)) {
    string_builder_add_string(sb, " in the Crawford game");
  } else if (cube_match->crawford == CUBE_CRAWFORD_AHEAD) {
    string_builder_add_string(sb, " before the Crawford game");
  }
}

// The games' points and doubles. Player 0 is Player 1 to the reader.
static void string_builder_add_cube_matches(StringBuilder *sb,
                                            const CubeData *cube_data,
                                            const CubeMatch *cube_match) {
  const uint64_t num_matches =
      cube_data->matches_won[0] + cube_data->matches_won[1];
  string_builder_add_formatted_string(sb, "Matches to %d", cube_match->target);
  if (cube_match->p0_score != 0) {
    string_builder_add_formatted_string(sb, " from %+d", cube_match->p0_score);
  }
  if (cube_match->crawford == CUBE_CRAWFORD_AHEAD) {
    string_builder_add_string(sb, " with a Crawford game");
  } else {
    string_builder_add_crawford(sb, cube_match);
  }
  string_builder_add_formatted_string(sb, ": %" PRIu64 " finished",
                                      num_matches);
  if (num_matches > 0) {
    const double share =
        (double)cube_data->matches_won[0] / (double)num_matches;
    string_builder_add_formatted_string(
        sb, ", player 1 won %" PRIu64 " (%.2f%%, SE %.2f)",
        cube_data->matches_won[0], 100.0 * share,
        100.0 * sqrt(share * (1.0 - share) / (double)num_matches));
  }
  string_builder_add_string(sb, "\n");
}

// cube_match is NULL for only some of the games, which aren't whole matches.
static void string_builder_add_cube_data(StringBuilder *sb,
                                         const CubeData *cube_data,
                                         const CubeMatch *cube_match,
                                         const uint64_t total_games,
                                         const int col_width) {
  string_builder_add_string(sb, "Doubling cube\n");
  string_builder_add_table_row(sb, col_width, "", "Player 1", "Player 2");
  const double mean = stat_get_mean(cube_data->p0_points);
  char *points_strs[2] = {get_formatted_string("%+.4f", mean),
                          get_formatted_string("%+.4f", -mean)};
  string_builder_add_table_row(
      sb, col_width, "Points per game:", points_strs[0], points_strs[1]);
  char *doubles_strs[2];
  char *accepted_strs[2];
  for (int player_index = 0; player_index < 2; player_index++) {
    const uint64_t num_doubles = cube_data->num_doubles[player_index];
    const uint64_t num_accepted = cube_data->num_accepted[player_index];
    doubles_strs[player_index] =
        get_formatted_string("%" PRIu64 " (%.2f a game)", num_doubles,
                             (double)num_doubles / (double)total_games);
    accepted_strs[player_index] = get_total_int_and_percentage_string(
        num_accepted,
        num_doubles == 0 ? 0.0 : (double)num_accepted / (double)num_doubles);
  }
  string_builder_add_table_row(sb, col_width, "Doubles:", doubles_strs[0],
                               doubles_strs[1]);
  string_builder_add_table_row(sb, col_width,
                               "Accepted by the other:", accepted_strs[0],
                               accepted_strs[1]);
  for (int player_index = 0; player_index < 2; player_index++) {
    free(points_strs[player_index]);
    free(doubles_strs[player_index]);
    free(accepted_strs[player_index]);
  }
  string_builder_add_string(sb, "Final stakes:");
  for (int stake_idx = 0; stake_idx < CUBE_DATA_NUM_STAKES; stake_idx++) {
    const uint64_t num_games = cube_data->games_by_stake[stake_idx];
    if (num_games > 0) {
      string_builder_add_formatted_string(sb, "  %d: %.2f%%", 1 << stake_idx,
                                          100.0 * (double)num_games /
                                              (double)total_games);
    }
  }
  string_builder_add_string(sb, "\n");
  // The games of a mirrored pair share their tiles, so the pair is the sample.
  const uint64_t num_pairs = stat_get_num_samples(cube_data->pair_points);
  if (num_pairs > 1) {
    const double pair_mean = stat_get_mean(cube_data->pair_points) / 2.0;
    const double pair_se =
        stat_get_stdev(cube_data->pair_points) / 2.0 / sqrt((double)num_pairs);
    string_builder_add_formatted_string(
        sb,
        "Player 1 points per game over mirrored pairs: mean %+.4f, SE %.4f "
        "(%" PRIu64 " pairs)\n",
        pair_mean, pair_se, num_pairs);
  } else if (total_games > 1) {
    string_builder_add_formatted_string(
        sb, "Player 1 points per game: SE %.4f\n",
        stat_get_stdev(cube_data->p0_points) / sqrt((double)total_games));
  }
  if (cube_match != NULL && cube_match->target != CUBE_MATCH_OFF) {
    string_builder_add_cube_matches(sb, cube_data, cube_match);
  }
  string_builder_add_string(sb, "\n");
}

char *game_data_human_readable_str(const GameData *gd, bool divergent,
                                   const RecorderContext *recorder_context) {
  const int col_width = 25;
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, "\n");

  if (divergent) {
    string_builder_add_string(sb, "Divergent Games\n\n");
  } else {
    string_builder_add_string(sb, "All Games\n\n");
  }

  string_builder_add_formatted_string(sb, "Games Played: %" PRIu64 "\n",
                                      gd->total_games);
  string_builder_add_formatted_string(sb, "Turns Played: %" PRIu64 "\n",
                                      gd->total_turns);

  if (gd->total_games == 0) {
    string_builder_add_string(sb, "\n");
    string_builder_add_play_chooser_timing(sb, gd, recorder_context, col_width);
    char *no_games_ret_str = string_builder_dump_and_destroy(sb, NULL);
    return no_games_ret_str;
  }

  uint64_t p0_wins = gd->p0_wins;
  double p0_win_pct = (double)p0_wins / (double)gd->total_games;
  uint64_t p0_losses = gd->p0_losses;
  double p0_loss_pct = (double)p0_losses / (double)gd->total_games;
  uint64_t p0_ties = gd->p0_ties;
  double p0_tie_pct = (double)p0_ties / (double)gd->total_games;

  double p0_total = (double)gd->p0_wins + (double)gd->p0_ties / (double)2;
  double p0_total_pct = p0_total / (double)(gd->total_games);

  double p1_total = (double)(gd->total_games) - p0_total;
  double p1_total_pct = p1_total / (double)(gd->total_games);

  string_builder_add_formatted_string(sb, "Turns per Game: %0.2f %0.2f\n\n",
                                      stat_get_mean(gd->turns),
                                      stat_get_stdev(gd->turns));

  // Only a declined double ends a game that could be played on.
  const bool has_cube = recorder_context->cube_limit != CUBE_LIMIT_OFF;
  const char *game_end_reason_strs[NUMBER_OF_GAME_END_REASONS] = {
      has_cube ? "Declined:" : "None:", "Standard:", "Pass:"};

  for (int i = 0; i < NUMBER_OF_GAME_END_REASONS; i++) {
    string_builder_add_formatted_string(
        sb, "Game End Reason %-*s %d (%2.2f%%)\n", 10, game_end_reason_strs[i],
        gd->game_end_reasons[i],
        100 * ((double)gd->game_end_reasons[i] / (double)gd->total_games));
  }

  string_builder_add_string(sb, "\n");
  string_builder_add_table_row(sb, col_width, "", "Player 1", "Player 2");

  char *p0_total_str =
      get_total_float_and_percentage_string(p0_total, p0_total_pct);
  char *p1_total_str =
      get_total_float_and_percentage_string(p1_total, p1_total_pct);
  string_builder_add_table_row(sb, col_width, "Total:", p0_total_str,
                               p1_total_str);

  free(p1_total_str);
  free(p0_total_str);

  char *p0_win_str = get_total_int_and_percentage_string(p0_wins, p0_win_pct);
  char *p0_loss_str =
      get_total_int_and_percentage_string(p0_losses, p0_loss_pct);
  string_builder_add_table_row(sb, col_width, "Wins:", p0_win_str, p0_loss_str);
  string_builder_add_table_row(sb, col_width, "Losses:", p0_loss_str,
                               p0_win_str);
  free(p0_win_str);
  free(p0_loss_str);

  char *p0_ties_str = get_total_int_and_percentage_string(p0_ties, p0_tie_pct);
  string_builder_add_table_row(sb, col_width, "Ties:", p0_ties_str,
                               p0_ties_str);
  free(p0_ties_str);

  char *p0_score_str = get_score_and_dev_string(stat_get_mean(gd->p0_score),
                                                stat_get_stdev(gd->p0_score));
  char *p1_score_str = get_score_and_dev_string(stat_get_mean(gd->p1_score),
                                                stat_get_stdev(gd->p1_score));
  string_builder_add_table_row(sb, col_width, "Score:", p0_score_str,
                               p1_score_str);
  free(p1_score_str);
  free(p0_score_str);

  string_builder_add_string(sb, "\n");

  string_builder_add_winning_player_confidence(sb, p0_total, p1_total,
                                               gd->total_games);
  const uint64_t num_pairs = stat_get_num_samples(gd->pair_spread);
  if (num_pairs > 1) {
    // Mirrored pairs are the analysis unit: the mean of Player 1's
    // per-pair spread, its standard error, and a normal 95% interval.
    const double mean = stat_get_mean(gd->pair_spread);
    const double se = stat_get_stdev(gd->pair_spread) / sqrt((double)num_pairs);
    string_builder_add_formatted_string(
        sb,
        "Player 1 spread per mirrored pair: mean %.4f, SE %.4f, 95%% CI "
        "[%.4f, %.4f] (%llu pairs)\n",
        mean, se, mean - 1.96 * se, mean + 1.96 * se,
        (unsigned long long)num_pairs);
  }
  uint64_t opening_samples = 0;
  for (int tiles = 0; tiles <= RACK_SIZE; tiles++) {
    opening_samples += stat_get_num_samples(gd->opening_residual[tiles]);
  }
  if (opening_samples > 0) {
    string_builder_add_string(
        sb, "Opener's final spread less opening static equity, by tiles "
            "played on the opening move:\n");
    for (int tiles = 0; tiles <= RACK_SIZE; tiles++) {
      const uint64_t n = stat_get_num_samples(gd->opening_residual[tiles]);
      if (n == 0) {
        continue;
      }
      const double mean = stat_get_mean(gd->opening_residual[tiles]);
      const double se = (n > 1) ? stat_get_stdev(gd->opening_residual[tiles]) /
                                      sqrt((double)n)
                                : 0.0;
      string_builder_add_formatted_string(
          sb, "  %d tiles: mean %.3f, SE %.3f (%llu games, %.1f%%)\n", tiles,
          mean, se, (unsigned long long)n,
          100.0 * (double)n / (double)opening_samples);
    }
  }
  string_builder_add_string(sb, "\n");

  if (has_cube) {
    string_builder_add_cube_data(
        sb, &gd->cube_data, divergent ? NULL : &recorder_context->cube_match,
        gd->total_games, col_width);
  }
  string_builder_add_play_chooser_timing(sb, gd, recorder_context, col_width);

  char *ret_str = string_builder_dump_and_destroy(sb, NULL);
  return ret_str;
}

char *game_data_str(const GameData *gd, bool human_readable, bool divergent,
                    const RecorderContext *recorder_context) {
  if (human_readable) {
    return game_data_human_readable_str(gd, divergent, recorder_context);
  }
  return game_data_ucgi_str(gd, divergent, recorder_context);
}

// Buckets of the pentanomial distribution over completed pairs, indexed by
// player 0's score across the pair in half-points: 0 = lost both, 1 = lost one
// and drew one, 2 = split (which is where every identically-played pair
// lands), 3 = won one and drew one, 4 = won both.
enum { NUMBER_OF_PENTANOMIAL_BUCKETS = 5 };

typedef struct GameDataSets {
  GameData *all_games;
  GameData *divergent_games;
  // Pair-level, so it lives here rather than on either GameData: a pair is one
  // observation spanning two games. Populated only in paired mode.
  uint64_t pentanomial[NUMBER_OF_PENTANOMIAL_BUCKETS];
  cpthread_mutex_t pentanomial_mutex;
} GameDataSets;

void game_data_sets_reset(Recorder *recorder) {
  GameDataSets *sets = (GameDataSets *)recorder->data;
  game_data_reset(sets->all_games);
  game_data_reset(sets->divergent_games);
  cpthread_mutex_lock(&sets->pentanomial_mutex);
  for (int i = 0; i < NUMBER_OF_PENTANOMIAL_BUCKETS; i++) {
    sets->pentanomial[i] = 0;
  }
  cpthread_mutex_unlock(&sets->pentanomial_mutex);
}

void game_data_sets_create(Recorder *recorder) {
  GameDataSets *sets = malloc_or_die(sizeof(GameDataSets));
  sets->all_games = game_data_create();
  sets->divergent_games = game_data_create();
  cpthread_mutex_init(&sets->pentanomial_mutex);
  for (int i = 0; i < NUMBER_OF_PENTANOMIAL_BUCKETS; i++) {
    sets->pentanomial[i] = 0;
  }
  recorder->data = sets;
  recorder->thread_shared_data = NULL;
}

void game_data_sets_destroy(Recorder *recorder) {
  GameDataSets *sets = (GameDataSets *)recorder->data;
  game_data_destroy(sets->all_games);
  game_data_destroy(sets->divergent_games);
  free(sets);
}

// Player 0's score in a finished game, in half-points: 2 for a win, 1 for a
// tie, 0 for a loss. It reads the points that game_data_add_game's own
// win/loss/tie test does, so the two can never disagree about what a tie is.
static int game_p0_half_points(const Game *game,
                               const AutoplayCubeGame *cube_game) {
  const int p0_points = game_get_p0_points(game, cube_game);
  if (p0_points == 0) {
    return 1;
  }
  return p0_points > 0 ? 2 : 0;
}

void game_data_sets_add_game_pair(Recorder *recorder, const Game *game1,
                                  const AutoplayCubeGame *cube_game1,
                                  const Game *game2,
                                  const AutoplayCubeGame *cube_game2) {
  GameDataSets *sets = (GameDataSets *)recorder->data;
  const int bucket = game_p0_half_points(game1, cube_game1) +
                     game_p0_half_points(game2, cube_game2);
  cpthread_mutex_lock(&sets->pentanomial_mutex);
  sets->pentanomial[bucket]++;
  cpthread_mutex_unlock(&sets->pentanomial_mutex);
}

void game_data_sets_add_game(Recorder *recorder, const RecorderArgs *args) {
  GameDataSets *sets = (GameDataSets *)recorder->data;
  game_data_add_game(sets->all_games, args);
  if (args->divergent) {
    game_data_add_game(sets->divergent_games, args);
  }
}

void game_data_sets_consolidate_subset(Recorder **recorder_list,
                                       int recorder_list_size,
                                       Recorder *primary_recorder,
                                       bool divergent) {
  Stat **p0_score_stats =
      malloc_or_die((sizeof(Stat *)) * (recorder_list_size));
  Stat **p1_score_stats =
      malloc_or_die((sizeof(Stat *)) * (recorder_list_size));
  Stat **turns_stats = malloc_or_die((sizeof(Stat *)) * (recorder_list_size));
  Stat **pair_spread_stats =
      malloc_or_die((sizeof(Stat *)) * (recorder_list_size));
  Stat **cube_points_stats =
      malloc_or_die((sizeof(Stat *)) * (recorder_list_size));
  Stat **cube_pair_points_stats =
      malloc_or_die((sizeof(Stat *)) * (recorder_list_size));
  Stat **opening_stats = malloc_or_die((sizeof(Stat *)) * (recorder_list_size));

  GameDataSets *sets = (GameDataSets *)primary_recorder->data;
  GameData *gd_primary = sets->all_games;
  if (divergent) {
    gd_primary = sets->divergent_games;
  }

  for (int i = 0; i < recorder_list_size; i++) {
    GameDataSets *sets_i = (GameDataSets *)recorder_list[i]->data;
    GameData *gd_i = sets_i->all_games;
    if (divergent) {
      gd_i = sets_i->divergent_games;
    }
    cpthread_mutex_lock(&gd_i->mutex);
    gd_primary->total_games += gd_i->total_games;
    gd_primary->p0_wins += gd_i->p0_wins;
    gd_primary->p0_losses += gd_i->p0_losses;
    gd_primary->p0_ties += gd_i->p0_ties;
    gd_primary->p0_firsts += gd_i->p0_firsts;
    p0_score_stats[i] = gd_i->p0_score;
    p1_score_stats[i] = gd_i->p1_score;
    turns_stats[i] = gd_i->turns;
    pair_spread_stats[i] = gd_i->pair_spread;
    cube_points_stats[i] = gd_i->cube_data.p0_points;
    cube_pair_points_stats[i] = gd_i->cube_data.pair_points;
    cube_data_add_counts(&gd_primary->cube_data, &gd_i->cube_data);
    gd_primary->total_turns += gd_i->total_turns;
    for (int player_index = 0; player_index < 2; player_index++) {
      gd_primary->total_seconds_used[player_index] +=
          gd_i->total_seconds_used[player_index];
      gd_primary->total_overtime_seconds[player_index] +=
          gd_i->total_overtime_seconds[player_index];
      gd_primary->overtime_games[player_index] +=
          gd_i->overtime_games[player_index];
      gd_primary->penalty_points[player_index] +=
          gd_i->penalty_points[player_index];
    }
    for (int j = 0; j < NUMBER_OF_GAME_END_REASONS; j++) {
      gd_primary->game_end_reasons[j] += gd_i->game_end_reasons[j];
    }
    cpthread_mutex_unlock(&gd_i->mutex);
  }

  stats_combine(p0_score_stats, recorder_list_size, gd_primary->p0_score);
  stats_combine(p1_score_stats, recorder_list_size, gd_primary->p1_score);
  stats_combine(turns_stats, recorder_list_size, gd_primary->turns);
  stats_combine(pair_spread_stats, recorder_list_size, gd_primary->pair_spread);
  stats_combine(cube_points_stats, recorder_list_size,
                gd_primary->cube_data.p0_points);
  stats_combine(cube_pair_points_stats, recorder_list_size,
                gd_primary->cube_data.pair_points);
  for (int tiles = 0; tiles <= RACK_SIZE; tiles++) {
    for (int i = 0; i < recorder_list_size; i++) {
      GameDataSets *sets_i = (GameDataSets *)recorder_list[i]->data;
      GameData *gd_i = divergent ? sets_i->divergent_games : sets_i->all_games;
      opening_stats[i] = gd_i->opening_residual[tiles];
    }
    stats_combine(opening_stats, recorder_list_size,
                  gd_primary->opening_residual[tiles]);
  }
  free(opening_stats);
  free(pair_spread_stats);
  free(cube_points_stats);
  free(cube_pair_points_stats);
  free(p0_score_stats);
  free(p1_score_stats);
  free(turns_stats);
}

void game_data_sets_consolidate(Recorder **recorder_list,
                                int recorder_list_size,
                                Recorder *primary_recorder) {
  game_data_sets_consolidate_subset(recorder_list, recorder_list_size,
                                    primary_recorder, false);
  game_data_sets_consolidate_subset(recorder_list, recorder_list_size,
                                    primary_recorder, true);

  // Outside consolidate_subset because the pentanomial is neither the "all"
  // nor the "divergent" set: it is one array per recorder, and running this
  // in the subset helper would double it.
  GameDataSets *sets_primary = (GameDataSets *)primary_recorder->data;
  for (int i = 0; i < recorder_list_size; i++) {
    GameDataSets *sets_i = (GameDataSets *)recorder_list[i]->data;
    cpthread_mutex_lock(&sets_i->pentanomial_mutex);
    for (int j = 0; j < NUMBER_OF_PENTANOMIAL_BUCKETS; j++) {
      sets_primary->pentanomial[j] += sets_i->pentanomial[j];
    }
    cpthread_mutex_unlock(&sets_i->pentanomial_mutex);
  }
}

char *game_data_sets_str(Recorder *recorder, const RecorderArgs *args) {
  const GameDataSets *sets = (GameDataSets *)recorder->data;
  StringBuilder *sb = string_builder_create();

  char *all_game_str = game_data_str(sets->all_games, args->human_readable,
                                     false, recorder->recorder_context);
  string_builder_add_string(sb, all_game_str);
  free(all_game_str);

  if (args->divergent) {
    char *divergent_games_str =
        game_data_str(sets->divergent_games, args->human_readable, true,
                      recorder->recorder_context);
    string_builder_add_string(sb, divergent_games_str);
    free(divergent_games_str);
  }

  char *str = string_builder_dump_and_destroy(sb, NULL);
  return str;
}

static void write_game_data_json(StringBuilder *sb, const GameData *gd) {
  bool first = true;
  json_write_object_start(sb);
  json_write_int_field(sb, CONTRIBUTE_KEY_GAMES, (int64_t)gd->total_games,
                       &first);
  json_write_int_field(sb, CONTRIBUTE_KEY_WINS, (int64_t)gd->p0_wins, &first);
  json_write_int_field(sb, CONTRIBUTE_KEY_LOSSES, (int64_t)gd->p0_losses,
                       &first);
  json_write_int_field(sb, CONTRIBUTE_KEY_TIES, (int64_t)gd->p0_ties, &first);
  json_write_double_field(sb, CONTRIBUTE_KEY_P1_SCORE_MEAN,
                          stat_get_mean(gd->p0_score), &first);
  json_write_double_field(sb, CONTRIBUTE_KEY_P1_SCORE_SD,
                          stat_get_stdev(gd->p0_score), &first);
  json_write_double_field(sb, CONTRIBUTE_KEY_P2_SCORE_MEAN,
                          stat_get_mean(gd->p1_score), &first);
  json_write_double_field(sb, CONTRIBUTE_KEY_P2_SCORE_SD,
                          stat_get_stdev(gd->p1_score), &first);
  json_write_object_end(sb);
}

// "all_games" and, for a paired run, "pentanomial" plus "divergent_games".
//
// The pentanomial is the one a test should consume: five counts over every
// completed pair, which keeps the pair as the unit of observation and keeps
// identically-played pairs (guaranteed 1-1 ties) in the sample. The divergent
// set is reported alongside it as a diagnostic -- how often the two players
// actually diverge -- and not as a sample, because selecting on divergence
// conditions on the outcome and inflates the apparent difference.
char *game_data_sets_json(Recorder *recorder, const RecorderArgs *args) {
  const GameDataSets *sets = (const GameDataSets *)recorder->data;
  StringBuilder *sb = string_builder_create();
  bool first = true;

  json_write_raw_key(sb, CONTRIBUTE_KEY_ALL_GAMES, &first);
  write_game_data_json(sb, sets->all_games);

  if (args->divergent) {
    json_write_array_start(sb, CONTRIBUTE_KEY_PENTANOMIAL, &first);
    for (int i = 0; i < NUMBER_OF_PENTANOMIAL_BUCKETS; i++) {
      if (i > 0) {
        string_builder_add_string(sb, ",");
      }
      string_builder_add_formatted_string(
          sb, "%llu", (unsigned long long)sets->pentanomial[i]);
    }
    json_write_array_end(sb);

    json_write_raw_key(sb, CONTRIBUTE_KEY_DIVERGENT_GAMES, &first);
    write_game_data_json(sb, sets->divergent_games);
  }

  char *json = string_builder_dump_and_destroy(sb, NULL);
  return json;
}

// FJ recorders
enum { MAX_NUMBER_OF_MOVES = 100, MAX_NUMBER_OF_TILES = 100 };
#define FJ_FILENAME "fj_log.csv"

typedef struct FJMove {
  int unseen_counts[MAX_ALPHABET_SIZE];
  Rack leave;
  int move_score;
  int score_diff;
  int unseen_total;
  int player_index;
} FJMove;

typedef struct FJData {
  StringBuilder *sbs[MAX_NUMBER_OF_TILES];
  FJMove moves[MAX_NUMBER_OF_MOVES];
  int move_count;
} FJData;

typedef struct FJSharedData {
  cpthread_mutex_t fh_mutexes[MAX_NUMBER_OF_TILES];
  FILE *fhs[MAX_NUMBER_OF_TILES];
} FJSharedData;

void fj_data_reset_fh(FJSharedData *shared_data) {
  for (int i = 0; i < MAX_NUMBER_OF_TILES; i++) {
    char *filename_num_remaining =
        get_formatted_string("autoplay_record_fj_%d", i);
    if (shared_data->fhs[i]) {
      fclose_or_die(shared_data->fhs[i]);
      shared_data->fhs[i] = NULL;
    }
    shared_data->fhs[i] = fopen_or_die(filename_num_remaining, "wb");
    if (!shared_data->fhs[i]) {
      log_fatal("error opening fj file for writing: %s",
                filename_num_remaining);
    }
    free(filename_num_remaining);
  }
}

void fj_data_reset(Recorder *recorder) {
  FJData *fj_data = (FJData *)recorder->data;
  for (int i = 0; i < MAX_NUMBER_OF_TILES; i++) {
    string_builder_clear(fj_data->sbs[i]);
  }
  if (recorder->owns_thread_shared_data) {
    fj_data_reset_fh(recorder->thread_shared_data);
  }
  for (int i = 0; i < MAX_NUMBER_OF_MOVES; i++) {
    for (int j = 0; j < MAX_ALPHABET_SIZE; j++) {
      fj_data->moves[i].unseen_counts[j] = 0;
    }
  }
  fj_data->move_count = 0;
}

void fj_data_create(Recorder *recorder) {
  FJData *data = malloc_or_die(sizeof(FJData));
  for (int i = 0; i < MAX_NUMBER_OF_TILES; i++) {
    data->sbs[i] = string_builder_create();
  }
  FJSharedData *shared_data = NULL;
  // If this recorder is not the owner, the thread shared data will be
  // assigned in the recorder_create function.
  if (recorder->owns_thread_shared_data) {
    shared_data = malloc_or_die(sizeof(FJSharedData));
    for (int i = 0; i < MAX_NUMBER_OF_TILES; i++) {
      cpthread_mutex_init(&shared_data->fh_mutexes[i]);
      shared_data->fhs[i] = NULL;
    }
  }
  recorder->data = data;
  recorder->thread_shared_data = shared_data;
  fj_data_reset(recorder);
}

void fj_data_destroy(Recorder *recorder) {
  FJData *fj_data = (FJData *)recorder->data;
  for (int i = 0; i < MAX_NUMBER_OF_TILES; i++) {
    string_builder_destroy(fj_data->sbs[i]);
  }
  if (recorder->owns_thread_shared_data) {
    FJSharedData *shared_data = (FJSharedData *)recorder->thread_shared_data;
    for (int i = 0; i < MAX_NUMBER_OF_TILES; i++) {
      fclose_or_die(shared_data->fhs[i]);
    }
    free(shared_data);
  }
  free(fj_data);
}

void fj_data_add_move(Recorder *recorder, const RecorderArgs *args) {
  FJData *fj_data = (FJData *)recorder->data;
  const Game *game = args->game;
  const Bag *bag = game_get_bag(game);
  if (fj_data->move_count >= MAX_NUMBER_OF_MOVES || bag_get_letters(bag) == 0) {
    return;
  }
  FJMove *fj_move = &fj_data->moves[fj_data->move_count];
  const Rack *leave = args->leave;
  rack_copy(&fj_move->leave, leave);
  fj_move->move_score = move_get_score(args->move);
  fj_move->player_index = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, fj_move->player_index);
  const Player *opponent = game_get_player(game, 1 - fj_move->player_index);
  fj_move->score_diff =
      equity_to_int(player_get_score(player) - player_get_score(opponent));
  fj_move->unseen_total = bag_get_letters(bag) + (RACK_SIZE);
  bag_increment_unseen_count(bag, fj_move->unseen_counts);
  rack_increment_unseen_count(player_get_rack(opponent),
                              fj_move->unseen_counts);
  fj_data->move_count++;
}

void fj_write_buffer_to_output(Recorder *recorder, int remaining_tiles,
                               bool always_flush) {
  FJData *fj_data = (FJData *)recorder->data;
  FJSharedData *shared_data = (FJSharedData *)recorder->thread_shared_data;
  const RecorderContext *recorder_context = recorder->recorder_context;
  StringBuilder *sb = fj_data->sbs[remaining_tiles];
  size_t str_len = string_builder_length(sb);
  if (str_len > 0 &&
      (always_flush || str_len >= recorder_context->write_buffer_size)) {
    cpthread_mutex_lock(&shared_data->fh_mutexes[remaining_tiles]);
    if (fputs(string_builder_peek(sb), shared_data->fhs[remaining_tiles]) ==
        EOF) {
      fclose_or_die(shared_data->fhs[remaining_tiles]);
      log_fatal("error writing to fj file of remaining tiles: %d",
                remaining_tiles);
    }
    fflush_or_die(shared_data->fhs[remaining_tiles]);
    cpthread_mutex_unlock(&shared_data->fh_mutexes[remaining_tiles]);
    string_builder_clear(sb);
  }
}

void fj_data_add_game(Recorder *recorder, const RecorderArgs *args) {
  FJData *fj_data = (FJData *)recorder->data;
  const Game *game = args->game;
  const LetterDistribution *ld = game_get_ld(game);
  double player_one_result = 0.5;
  int player_one_score =
      equity_to_int(player_get_score(game_get_player(game, 0)));
  int player_two_score =
      equity_to_int(player_get_score(game_get_player(game, 1)));
  if (player_one_score < player_two_score) {
    player_one_result = 0;
  } else if (player_one_score > player_two_score) {
    player_one_result = 1;
  }
  const uint16_t dist_size =
      rack_get_dist_size(player_get_rack(game_get_player(game, 0)));
  for (int i = 0; i < fj_data->move_count; i++) {
    FJMove *fj_move = &fj_data->moves[i];
    const double player_result =
        fj_move->player_index * (1 - player_one_result) +
        (1 - fj_move->player_index) * player_one_result;
    StringBuilder *sb = fj_data->sbs[fj_move->unseen_total];
    string_builder_add_formatted_string(sb, "%d,", fj_move->move_score);
    string_builder_add_rack(sb, &fj_move->leave, ld, false);
    string_builder_add_formatted_string(sb, ",%.1f,%d", player_result,
                                        fj_move->score_diff);
    for (int ml = 0; ml < dist_size; ml++) {
      string_builder_add_formatted_string(sb, ",%d",
                                          fj_move->unseen_counts[ml]);
      fj_move->unseen_counts[ml] = 0;
    }
    string_builder_add_char(sb, '\n');
    fj_write_buffer_to_output(recorder, fj_move->unseen_total, false);
  }
  fj_data->move_count = 0;
}

void fj_data_consolidate(Recorder **recorders, int num_recorders,
                         Recorder __attribute__((unused)) * primary_recorder) {
  for (int i = 0; i < num_recorders; i++) {
    Recorder *recorder = recorders[i];
    FJData *fj_data = (FJData *)recorder->data;
    fj_data->move_count = 0;
    for (int j = 0; j < MAX_NUMBER_OF_TILES; j++) {
      fj_write_buffer_to_output(recorder, j, true);
    }
  }
}

// Win percentage recorder functions
enum {
  // The widest future swing the win percentage recorder tracks. On 15x15 no
  // swing from any position exceeded 500 in 10M self-play games; 21x21
  // (super) games run about twice as long and swing up to 0.56% past 500
  // but none past 1000 in 20K games, so their tables are wider.
  WIN_PCT_MAX_SPREAD = BOARD_DIM >= 21 ? 1000 : 500,
  WIN_PCT_MAX_NUM_TURNS = BOARD_DIM >= 21 ? 300 : 100,
};

typedef struct WinPctTurnSnapshot {
  int score_diff;
  int cell;
  int player_index;
} WinPctTurnSnapshot;

typedef struct WinPctData {
  WinPctCounts *counts;
  int turn_snapshot_index;
  WinPctTurnSnapshot turn_snapshots[WIN_PCT_MAX_NUM_TURNS];
} WinPctData;

void win_pct_data_reset(Recorder *recorder) {
  WinPctData *win_pct_data = (WinPctData *)recorder->data;
  win_pct_data->turn_snapshot_index = 0;
  win_pct_counts_reset(win_pct_data->counts);
}

void win_pct_data_create(Recorder *recorder) {
  WinPctData *win_pct_data = malloc_or_die(sizeof(WinPctData));
  const int ld_total_tiles = ld_get_total_tiles(recorder->recorder_context->ld);
  const int max_bag = ld_total_tiles - 2 * RACK_SIZE;
  if (max_bag < 1) {
    log_fatal("cannot record winning percentages when two racks (%d tiles) "
              "use up the bag (%d tiles)",
              2 * RACK_SIZE, ld_total_tiles);
  }
  win_pct_data->counts = win_pct_counts_create(max_bag, WIN_PCT_MAX_SPREAD);
  win_pct_data->turn_snapshot_index = 0;
  recorder->data = win_pct_data;
}

void win_pct_data_destroy(Recorder *recorder) {
  WinPctData *win_pct_data = (WinPctData *)recorder->data;
  win_pct_counts_destroy(win_pct_data->counts);
  free(win_pct_data);
}

// When the game is passed to this function it is *before* the move has been
// played.
void win_pct_data_add_move(Recorder *recorder, const RecorderArgs *args) {
  WinPctData *win_pct_data = (WinPctData *)recorder->data;
  if (win_pct_data->turn_snapshot_index >= WIN_PCT_MAX_NUM_TURNS) {
    return;
  }
  const Game *game = args->game;
  const int player_index = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, player_index);
  const Player *opponent = game_get_player(game, 1 - player_index);
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  if (bag_tiles > win_pct_counts_get_max_bag(win_pct_data->counts)) {
    log_fatal("invalid number of tiles in the bag in win percentage "
              "recorder: %d",
              bag_tiles);
  }
  WinPctTurnSnapshot *turn_snapshot =
      &win_pct_data->turn_snapshots[win_pct_data->turn_snapshot_index];
  turn_snapshot->score_diff =
      equity_to_int(player_get_score(player) - player_get_score(opponent));
  turn_snapshot->cell = win_pct_get_cell_index(
      bag_tiles, rack_get_total_letters(player_get_rack(player)),
      rack_get_total_letters(player_get_rack(opponent)));
  turn_snapshot->player_index = player_index;
  win_pct_data->turn_snapshot_index++;
}

void win_pct_data_add_game(Recorder *recorder, const RecorderArgs *args) {
  WinPctData *win_pct_data = (WinPctData *)recorder->data;
  const Game *game = args->game;
  const int final_game_spread =
      equity_to_int(player_get_score(game_get_player(game, 0)) -
                    player_get_score(game_get_player(game, 1)));
  // Each game has its own random seed, so this splits games into independent
  // samples.
  const int sample = (int)(args->seed % WIN_PCT_NUM_SAMPLES);
  for (int snapshot_idx = 0; snapshot_idx < win_pct_data->turn_snapshot_index;
       snapshot_idx++) {
    const WinPctTurnSnapshot *turn_snapshot =
        &win_pct_data->turn_snapshots[snapshot_idx];
    // final_game_spread is from player 0's perspective and the snapshot's
    // score difference from the on-turn player's.
    const int on_turn_final_game_spread = turn_snapshot->player_index == 0
                                              ? final_game_spread
                                              : -final_game_spread;
    win_pct_counts_add_swing(win_pct_data->counts, sample, turn_snapshot->cell,
                             on_turn_final_game_spread -
                                 turn_snapshot->score_diff);
  }
  win_pct_data->turn_snapshot_index = 0;
}

void win_pct_data_consolidate(Recorder **recorder_list, int list_size,
                              Recorder *primary_recorder) {
  WinPctData *primary_win_pct_data = (WinPctData *)primary_recorder->data;
  WinPctCounts *primary_counts = primary_win_pct_data->counts;
  win_pct_counts_reset(primary_counts);

  char *win_pct_name = get_formatted_string(
      "%s_winpct_record", players_data_get_data_name(
                              primary_recorder->recorder_context->players_data,
                              PLAYERS_DATA_TYPE_KWG, 0));

  ErrorStack *error_stack = error_stack_create();

  char *win_pct_filename = data_filepaths_get_writable_filename(
      primary_recorder->recorder_context->data_paths, win_pct_name,
      DATA_FILEPATH_TYPE_WIN_PCT, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("error creating win percentage filename: %s", win_pct_filename);
  }

  if (cfile_access(win_pct_filename, CFILE_ACCESS_EXISTS)) {
    char *win_pct_file_string =
        get_string_from_file(win_pct_filename, error_stack);
    WinPctCounts *existing_counts = NULL;
    if (error_stack_is_empty(error_stack)) {
      existing_counts = win_pct_counts_create_from_string(
          win_pct_file_string, win_pct_filename, error_stack);
    }
    if (!error_stack_is_empty(error_stack)) {
      error_stack_print_and_reset(error_stack);
      log_fatal("error reading win percentage file: %s", win_pct_filename);
    }
    if (!win_pct_counts_have_same_shape(existing_counts, primary_counts)) {
      log_fatal("win percentage file '%s' has maximum bag %d and maximum "
                "spread %d, but this recorder uses %d and %d",
                win_pct_filename, win_pct_counts_get_max_bag(existing_counts),
                win_pct_counts_get_max_spread(existing_counts),
                win_pct_counts_get_max_bag(primary_counts),
                win_pct_counts_get_max_spread(primary_counts));
    }
    win_pct_counts_add(primary_counts, existing_counts);
    win_pct_counts_destroy(existing_counts);
    free(win_pct_file_string);
  }

  for (int recorder_idx = 0; recorder_idx < list_size; recorder_idx++) {
    const WinPctData *win_pct_data =
        (WinPctData *)recorder_list[recorder_idx]->data;
    win_pct_counts_add(primary_counts, win_pct_data->counts);
  }

  char *win_pct_string = win_pct_counts_get_string(primary_counts);
  write_string_to_file(win_pct_filename, "wb", win_pct_string, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("error writing win percentage file '%s':", win_pct_filename);
  }

  error_stack_destroy(error_stack);
  free(win_pct_string);
  free(win_pct_filename);
  free(win_pct_name);
}

// Leave recorder functions

typedef struct LeavesData {
  uint32_t num_leaves;
  uint64_t *leave_counts;
} LeavesData;

void leaves_data_reset(Recorder *recorder) {
  LeavesData *leaves_data = (LeavesData *)recorder->data;
  memset(leaves_data->leave_counts, 0,
         sizeof(uint64_t) * leaves_data->num_leaves);
}

void leaves_data_create(Recorder *recorder) {
  LeavesData *leaves_data = malloc_or_die(sizeof(LeavesData));
  leaves_data->num_leaves =
      klv_get_number_of_leaves(recorder->recorder_context->klv);
  leaves_data->leave_counts =
      calloc_or_die(leaves_data->num_leaves, sizeof(uint64_t));
  recorder->data = leaves_data;
}

void leaves_data_destroy(Recorder *recorder) {
  LeavesData *leaves_data = (LeavesData *)recorder->data;
  free(leaves_data->leave_counts);
  free(leaves_data);
}

void leaves_data_add_move(Recorder *recorder, const RecorderArgs *args) {
  // Don't record the empty or full rack
  const int num_tiles = rack_get_total_letters(args->leave);
  if (num_tiles == 0 || num_tiles == (RACK_SIZE)) {
    return;
  }
  LeavesData *leaves_data = (LeavesData *)recorder->data;
  uint32_t leave_index =
      klv_get_word_index(recorder->recorder_context->klv, args->leave);
  if (leave_index == KLV_UNFOUND_INDEX ||
      leave_index >= leaves_data->num_leaves) {
    StringBuilder *sb = string_builder_create();
    string_builder_add_rack(sb, args->leave, recorder->recorder_context->ld,
                            false);
    log_fatal("invalid leave index '%d' for leave '%s' which has %d tiles",
              leave_index, string_builder_peek(sb), num_tiles);
    string_builder_destroy(sb);
  }
  leaves_data->leave_counts[leave_index]++;
}

void leaves_data_consolidate(Recorder **recorder_list, int list_size,
                             Recorder *primary_recorder) {
  LeavesData *primary_leaves_data = (LeavesData *)primary_recorder->data;

  char *leaves_count_name = get_formatted_string(
      "%s_leaves_count", players_data_get_data_name(
                             primary_recorder->recorder_context->players_data,
                             PLAYERS_DATA_TYPE_KLV, 0));

  ErrorStack *error_stack = error_stack_create();

  char *leaves_count_filename = data_filepaths_get_writable_filename(
      primary_recorder->recorder_context->data_paths, leaves_count_name,
      DATA_FILEPATH_TYPE_LEAVES, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("error creating leaves count filename: %s",
              leaves_count_filename);
  }

  Rack leave_rack;
  rack_set_dist_size(&leave_rack,
                     ld_get_size(primary_recorder->recorder_context->ld));
  if (cfile_access(leaves_count_filename, CFILE_ACCESS_EXISTS)) {
    FILE *leaves_file = fopen_or_die(leaves_count_filename, "rb");
    char *line = NULL;
    size_t line_capacity = 0;
    while (getline_ignore_carriage_return(&line, &line_capacity, leaves_file) !=
           -1) {
      char *leave_str = strtok(line, ",");
      const char *count_str = strtok(NULL, "\n");
      if (!leave_str || !count_str) {
        log_fatal("invalid row in existing autoplay leaves count file '%s': %s",
                  leaves_count_filename, line);
      }
      const int num_mls = rack_set_to_string(
          primary_recorder->recorder_context->ld, &leave_rack, leave_str);
      if (num_mls < 0) {
        log_fatal("failed to parse leave in existing autoplay leaves count "
                  "file '%s': %s",
                  leaves_count_filename, line);
      }
      const uint32_t leave_index = klv_get_word_index(
          primary_recorder->recorder_context->klv, &leave_rack);
      if (leave_index == KLV_UNFOUND_INDEX) {
        log_fatal("klv does not contain leave from file '%s': %s ",
                  leaves_count_filename, leave_str);
      }
      uint64_t count = string_to_uint64(count_str, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        log_fatal(
            "invalid count in existing autoplay leaves count file '%s': %s",
            leaves_count_filename, line);
      }
      primary_leaves_data->leave_counts[leave_index] = count;
    }
    free(line);
    fclose_or_die(leaves_file);
  }

  for (int i = 0; i < list_size; i++) {
    LeavesData *leaves_data = (LeavesData *)recorder_list[i]->data;
    for (uint32_t j = 0; j < leaves_data->num_leaves; j++) {
      primary_leaves_data->leave_counts[j] += leaves_data->leave_counts[j];
    }
  }

  klv_write_to_csv(primary_recorder->recorder_context->klv,
                   primary_recorder->recorder_context->ld,
                   primary_recorder->recorder_context->data_paths,
                   leaves_count_name, primary_leaves_data->leave_counts,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("encountered a fatal error writing leave counts to file '%s'",
              leaves_count_filename);
  }
  error_stack_destroy(error_stack);
  free(leaves_count_filename);
  free(leaves_count_name);
}

// Cube styles recorder
//
// Compares ways to play the doubling cube over games played without one (see
// cube_replay.h). Each pair of styles plays every game from both seats, and
// half the difference is one sample of what one wins from the other, without
// the luck of the seats. In a match that is its chance of winning the match,
// over both sides of the score, and otherwise points.

enum { CUBE_STYLES_COLUMN_WIDTH = 18 };

typedef struct CubeStylesTotals {
  uint64_t num_games;
  // By the pair of styles: the sums of what the first one wins a game and of
  // their squares. Only pairs whose first style comes first in the list.
  double gains[CUBE_STYLE_LIST_CAPACITY][CUBE_STYLE_LIST_CAPACITY];
  double squared_gains[CUBE_STYLE_LIST_CAPACITY][CUBE_STYLE_LIST_CAPACITY];
  // By style, the sums of what is expected when it plays itself, over both
  // players.
  double num_doubles[CUBE_STYLE_LIST_CAPACITY];
  double num_accepted[CUBE_STYLE_LIST_CAPACITY];
  double declined[CUBE_STYLE_LIST_CAPACITY];
  double stakes[CUBE_STYLE_LIST_CAPACITY][CUBE_REPLAY_NUM_STAKES];
} CubeStylesTotals;

typedef struct CubeStylesData {
  CubeStylesTotals totals;
  cpthread_mutex_t mutex;
} CubeStylesData;

static void cube_styles_data_reset(Recorder *recorder) {
  CubeStylesData *data = (CubeStylesData *)recorder->data;
  memset(&data->totals, 0, sizeof(CubeStylesTotals));
}

static void cube_styles_data_create(Recorder *recorder) {
  CubeStylesData *data = malloc_or_die(sizeof(CubeStylesData));
  cpthread_mutex_init(&data->mutex);
  recorder->data = data;
  recorder->thread_shared_data = NULL;
  cube_styles_data_reset(recorder);
}

static void cube_styles_data_destroy(Recorder *recorder) {
  free(recorder->data);
}

static void cube_styles_data_add_game(Recorder *recorder,
                                      const RecorderArgs *args) {
  if (args->cube_game == NULL || args->cube_game->replay == NULL) {
    return;
  }
  const CubeReplay *replay = args->cube_game->replay;
  const int cube_limit = recorder->recorder_context->replay_cube_limit;
  const int num_styles =
      recorder->recorder_context->replay_cube_styles.num_styles;
  const bool is_match =
      recorder->recorder_context->cube_match.target != CUBE_MATCH_OFF;
  const double p0_spread =
      equity_to_double(player_get_score(game_get_player(args->game, 0)) -
                       player_get_score(game_get_player(args->game, 1)));
  CubeStylesData *data = (CubeStylesData *)recorder->data;
  CubeStylesTotals *totals = &data->totals;
  cpthread_mutex_lock(&data->mutex);
  totals->num_games++;
  for (int style_idx = 0; style_idx < num_styles; style_idx++) {
    CubeReplayOutcome outcome;
    cube_replay_get_outcome(replay, cube_limit, (int[2]){style_idx, style_idx},
                            p0_spread, &outcome);
    totals->num_doubles[style_idx] +=
        outcome.num_doubles[0] + outcome.num_doubles[1];
    totals->num_accepted[style_idx] +=
        outcome.num_accepted[0] + outcome.num_accepted[1];
    totals->declined[style_idx] += outcome.declined;
    for (int stake_idx = 0; stake_idx < CUBE_REPLAY_NUM_STAKES; stake_idx++) {
      totals->stakes[style_idx][stake_idx] += outcome.stakes[stake_idx];
    }
    for (int other_idx = style_idx + 1; other_idx < num_styles; other_idx++) {
      CubeReplayOutcome other_outcome;
      cube_replay_get_outcome(replay, cube_limit,
                              (int[2]){style_idx, other_idx}, p0_spread,
                              &outcome);
      cube_replay_get_outcome(replay, cube_limit,
                              (int[2]){other_idx, style_idx}, p0_spread,
                              &other_outcome);
      const double gain =
          is_match ? (outcome.p0_match_win_chance -
                      other_outcome.p0_match_win_chance) /
                         2.0
                   : (outcome.p0_points - other_outcome.p0_points) / 2.0;
      totals->gains[style_idx][other_idx] += gain;
      totals->squared_gains[style_idx][other_idx] += gain * gain;
    }
  }
  cpthread_mutex_unlock(&data->mutex);
}

static void cube_styles_data_consolidate(Recorder **recorder_list,
                                         const int list_size,
                                         Recorder *primary_recorder) {
  // The status of a run in progress may be asked for more than once.
  cube_styles_data_reset(primary_recorder);
  CubeStylesTotals *totals =
      &((CubeStylesData *)primary_recorder->data)->totals;
  for (int recorder_idx = 0; recorder_idx < list_size; recorder_idx++) {
    CubeStylesData *data = (CubeStylesData *)recorder_list[recorder_idx]->data;
    cpthread_mutex_lock(&data->mutex);
    const CubeStylesTotals other = data->totals;
    cpthread_mutex_unlock(&data->mutex);
    totals->num_games += other.num_games;
    for (int style_idx = 0; style_idx < CUBE_STYLE_LIST_CAPACITY; style_idx++) {
      totals->num_doubles[style_idx] += other.num_doubles[style_idx];
      totals->num_accepted[style_idx] += other.num_accepted[style_idx];
      totals->declined[style_idx] += other.declined[style_idx];
      for (int stake_idx = 0; stake_idx < CUBE_REPLAY_NUM_STAKES; stake_idx++) {
        totals->stakes[style_idx][stake_idx] +=
            other.stakes[style_idx][stake_idx];
      }
      for (int other_idx = 0; other_idx < CUBE_STYLE_LIST_CAPACITY;
           other_idx++) {
        totals->gains[style_idx][other_idx] +=
            other.gains[style_idx][other_idx];
        totals->squared_gains[style_idx][other_idx] +=
            other.squared_gains[style_idx][other_idx];
      }
    }
  }
}

// What the style at style_idx wins from the one at other_idx, a game.
static double cube_styles_get_gain(const CubeStylesTotals *totals,
                                   const int style_idx, const int other_idx,
                                   double *standard_error) {
  const bool is_reversed = style_idx > other_idx;
  const int first_idx = is_reversed ? other_idx : style_idx;
  const int second_idx = is_reversed ? style_idx : other_idx;
  const double num_games = (double)totals->num_games;
  const double mean = totals->gains[first_idx][second_idx] / num_games;
  const double variance =
      totals->squared_gains[first_idx][second_idx] / num_games - mean * mean;
  *standard_error = totals->num_games > 1
                        ? sqrt(fmax(variance, 0.0) / (num_games - 1.0))
                        : 0.0;
  return is_reversed ? -mean : mean;
}

static void string_builder_add_cube_styles_cell(StringBuilder *sb,
                                                const char *cell) {
  string_builder_add_formatted_string(sb, "%-*s", CUBE_STYLES_COLUMN_WIDTH,
                                      cell);
}

static void string_builder_add_cube_styles_table(
    StringBuilder *sb, const CubeStylesTotals *totals,
    char *const style_strs[CUBE_STYLE_LIST_CAPACITY], const int num_styles,
    const bool is_match) {
  string_builder_add_string(
      sb, is_match
              ? "What the player on the left adds to its chance of "
                "winning the match by a game, in percent, and the standard "
                "error\n"
              : "Points a game for the player on the left, and their "
                "standard error\n");
  string_builder_add_cube_styles_cell(sb, "");
  for (int style_idx = 0; style_idx < num_styles; style_idx++) {
    string_builder_add_cube_styles_cell(sb, style_strs[style_idx]);
  }
  string_builder_add_string(sb, "\n");
  for (int style_idx = 0; style_idx < num_styles; style_idx++) {
    string_builder_add_cube_styles_cell(sb, style_strs[style_idx]);
    for (int other_idx = 0; other_idx < num_styles; other_idx++) {
      char *gain_str = NULL;
      if (style_idx == other_idx) {
        gain_str = string_duplicate("-");
      } else {
        double standard_error;
        const double gain =
            cube_styles_get_gain(totals, style_idx, other_idx, &standard_error);
        const double unit = is_match ? 100.0 : 1.0;
        gain_str = get_formatted_string("%+.4f (%.4f)", unit * gain,
                                        unit * standard_error);
      }
      string_builder_add_cube_styles_cell(sb, gain_str);
      free(gain_str);
    }
    string_builder_add_string(sb, "\n");
  }
}

static void string_builder_add_cube_styles_alone(StringBuilder *sb,
                                                 const CubeStylesTotals *totals,
                                                 const char *style_str,
                                                 const int style_idx) {
  const double num_games = (double)totals->num_games;
  const double num_doubles = totals->num_doubles[style_idx];
  string_builder_add_cube_styles_cell(sb, style_str);
  string_builder_add_formatted_string(
      sb, "%.2f doubles a game, %.1f%% accepted. Final stakes:",
      num_doubles / num_games,
      num_doubles > 0.0 ? 100.0 * totals->num_accepted[style_idx] / num_doubles
                        : 0.0);
  for (int stake_idx = 0; stake_idx < CUBE_REPLAY_NUM_STAKES; stake_idx++) {
    const double stakes = totals->stakes[style_idx][stake_idx];
    if (stakes > 0.0) {
      string_builder_add_formatted_string(sb, "  %d: %.2f%%", 1 << stake_idx,
                                          100.0 * stakes / num_games);
    }
  }
  string_builder_add_string(sb, "\n");
}

// For programs: a line for the run, with the limit and the games, and in a
// match its target and score; one per pair of styles, with what the first one
// wins a game, in points or in a match as a chance from 0 to 1, and its
// standard error; and one per style playing itself, with its doubles a game,
// those accepted, the games declined and the share of each final stake.
static void string_builder_add_cube_styles_lines(
    StringBuilder *sb, const CubeStylesTotals *totals,
    char *const style_strs[CUBE_STYLE_LIST_CAPACITY], const int num_styles,
    const int cube_limit, const CubeMatch *cube_match) {
  const double num_games = (double)totals->num_games;
  string_builder_add_formatted_string(sb, "cubestyles %d %" PRIu64, cube_limit,
                                      totals->num_games);
  if (cube_match->target != CUBE_MATCH_OFF) {
    string_builder_add_formatted_string(sb, " match %d %d", cube_match->target,
                                        cube_match->p0_score);
  }
  string_builder_add_string(sb, "\n");
  for (int style_idx = 0; style_idx < num_styles; style_idx++) {
    for (int other_idx = style_idx + 1; other_idx < num_styles; other_idx++) {
      double standard_error;
      const double gain =
          cube_styles_get_gain(totals, style_idx, other_idx, &standard_error);
      string_builder_add_formatted_string(
          sb, "cubepair %s %s %f %f\n", style_strs[style_idx],
          style_strs[other_idx], gain, standard_error);
    }
  }
  for (int style_idx = 0; style_idx < num_styles; style_idx++) {
    string_builder_add_formatted_string(
        sb, "cubeself %s %f %f %f", style_strs[style_idx],
        totals->num_doubles[style_idx] / num_games,
        totals->num_accepted[style_idx] / num_games,
        totals->declined[style_idx] / num_games);
    for (int stake_idx = 0; (1 << stake_idx) <= cube_limit; stake_idx++) {
      string_builder_add_formatted_string(
          sb, " %f", totals->stakes[style_idx][stake_idx] / num_games);
    }
    string_builder_add_string(sb, "\n");
  }
}

static char *cube_styles_data_str(Recorder *recorder,
                                  const RecorderArgs *args) {
  const CubeStylesTotals *totals = &((CubeStylesData *)recorder->data)->totals;
  if (totals->num_games == 0) {
    return NULL;
  }
  const RecorderContext *recorder_context = recorder->recorder_context;
  const CubeStyleList *style_list = &recorder_context->replay_cube_styles;
  char *style_strs[CUBE_STYLE_LIST_CAPACITY] = {NULL};
  for (int style_idx = 0; style_idx < style_list->num_styles; style_idx++) {
    StringBuilder *style_sb = string_builder_create();
    string_builder_add_cube_style(style_sb, &style_list->styles[style_idx]);
    style_strs[style_idx] = string_builder_dump_and_destroy(style_sb, NULL);
  }
  const CubeMatch *cube_match = &recorder_context->cube_match;
  StringBuilder *sb = string_builder_create();
  if (args->human_readable) {
    string_builder_add_formatted_string(
        sb, "\nDoubling cube players over %" PRIu64 " games, limit %d",
        totals->num_games, recorder_context->replay_cube_limit);
    if (cube_match->target != CUBE_MATCH_OFF) {
      string_builder_add_formatted_string(sb, ", in a match to %d at %+d",
                                          cube_match->target,
                                          cube_match->p0_score);
      string_builder_add_crawford(sb, cube_match);
    }
    string_builder_add_string(sb, "\n\n");
    if (style_list->num_styles > 1) {
      string_builder_add_cube_styles_table(
          sb, totals, style_strs, style_list->num_styles,
          cube_match->target != CUBE_MATCH_OFF);
      string_builder_add_string(sb, "\n");
    }
    string_builder_add_string(sb, "Each against itself\n");
    for (int style_idx = 0; style_idx < style_list->num_styles; style_idx++) {
      string_builder_add_cube_styles_alone(sb, totals, style_strs[style_idx],
                                           style_idx);
    }
    string_builder_add_string(sb, "\n");
  } else {
    string_builder_add_cube_styles_lines(
        sb, totals, style_strs, style_list->num_styles,
        recorder_context->replay_cube_limit, cube_match);
  }
  for (int style_idx = 0; style_idx < style_list->num_styles; style_idx++) {
    free(style_strs[style_idx]);
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

// Generic recorder and autoplay results functions

Recorder *recorder_create(const Recorder *primary_recorder,
                          recorder_reset_func_t reset_func,
                          recorder_create_data_func_t create_data_func,
                          recorder_destroy_data_func_t destroy_data_func,
                          recorder_add_move_func_t add_move_func,
                          recorder_add_game_func_t add_game_func,
                          recorder_consolidate_func_t consolidate_func,
                          recorder_str_func_t str_func,
                          recorder_json_func_t json_func,
                          const RecorderContext *recorder_context) {
  Recorder *recorder = malloc_or_die(sizeof(Recorder));
  recorder->recorder_context = recorder_context;
  recorder->reset_func = reset_func;
  recorder->destroy_data_func = destroy_data_func;
  recorder->add_move_func = add_move_func;
  recorder->add_game_func = add_game_func;
  recorder->consolidate_func = consolidate_func;
  recorder->str_func = str_func;
  recorder->json_func = json_func;
  recorder->owns_thread_shared_data = !primary_recorder;
  create_data_func(recorder);
  // If this recorder owns the shared data, then it was already created
  // in the create_data_func call above. If not, we need to copy the pointer
  // to the shared data from the primary recorder.
  if (primary_recorder) {
    recorder->thread_shared_data = primary_recorder->thread_shared_data;
  }

  return recorder;
}

void recorder_destroy(Recorder *recorder) {
  if (!recorder) {
    return;
  }
  recorder->destroy_data_func(recorder);
  free(recorder);
}

void recorder_reset(Recorder *recorder) { recorder->reset_func(recorder); }

void recorder_add_move(Recorder *recorder, const RecorderArgs *args) {
  recorder->add_move_func(recorder, args);
}

void recorder_add_game(Recorder *recorder, const RecorderArgs *args) {
  recorder->add_game_func(recorder, args);
}

void recorder_consolidate(Recorder **recorder_list, int list_size,
                          Recorder *primary_recorder) {
  primary_recorder->consolidate_func(recorder_list, list_size,
                                     primary_recorder);
}

char *recorder_str(Recorder *recorder, bool human_readable,
                   bool show_divergent) {
  RecorderArgs args = {0};
  args.human_readable = human_readable;
  args.divergent = show_divergent;
  return recorder->str_func(recorder, &args);
}

char *recorder_json(Recorder *recorder, bool show_divergent) {
  RecorderArgs args = {0};
  args.divergent = show_divergent;
  return recorder->json_func(recorder, &args);
}

uint64_t autoplay_results_build_option(autoplay_recorder_t recorder_type) {
  return (uint64_t)1 << recorder_type;
}

uint64_t autoplay_results_get_options(const AutoplayResults *autoplay_results) {
  uint64_t options = 0;
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    if (autoplay_results->recorders[i]) {
      options |= autoplay_results_build_option(i);
    }
  }
  return options;
}

void autoplay_results_set_recorder(
    AutoplayResults *autoplay_results, uint64_t options,
    const AutoplayResults *primary_autoplay_results,
    autoplay_recorder_t recorder_type, recorder_reset_func_t reset_func,
    recorder_create_data_func_t create_data_func,
    recorder_destroy_data_func_t destroy_data_func,
    recorder_add_move_func_t add_move_func,
    recorder_add_game_func_t add_game_func,
    recorder_consolidate_func_t consolidate_func, recorder_str_func_t str_func,
    recorder_json_func_t json_func) {
  if (options & autoplay_results_build_option(recorder_type)) {
    if (!autoplay_results->recorders[recorder_type]) {
      const Recorder *primary_recorder = NULL;
      if (primary_autoplay_results) {
        primary_recorder = primary_autoplay_results->recorders[recorder_type];
      }
      autoplay_results->recorders[recorder_type] = recorder_create(
          primary_recorder, reset_func, create_data_func, destroy_data_func,
          add_move_func, add_game_func, consolidate_func, str_func, json_func,
          autoplay_results->recorder_context);
    }
  } else {
    recorder_destroy(autoplay_results->recorders[recorder_type]);
    autoplay_results->recorders[recorder_type] = NULL;
  }
}

// --- positions recorder ------------------------------------------------------
//
// A player analyses a position on every turn regardless; this keeps that
// analysis instead of discarding it. Enabled with the `positions` autoplay
// option.
//
// Each worker thread accumulates its own captures in a plain growing array --
// a rack and a move never need more than a few dozen bytes, so both live in
// fixed-size fields. The plays kept per position can't be bounded the same
// way, though: a position can legally have hundreds of ranked plays, so that
// list is its own growing allocation, starting small and doubling as needed.
// Once every worker thread is done, consolidation walks all of their arrays
// once and renders the whole run's captures into one JSON string, owned by
// the primary recorder's shared data.

enum {
  POSITIONS_INITIAL_CAPACITY = 256,
  CAPTURED_POSITION_PLAYS_INITIAL_CAPACITY = 30,
  CAPTURED_RACK_STRING_SIZE = (RACK_SIZE)*MAX_SHIPPED_LETTER_BYTE_LENGTH + 1,
  // A move's notation is a position spec (a couple of characters) plus one
  // human-readable letter per board square the play could possibly cover,
  // plus a little padding for the space and played-through-tile grouping
  // parens.
  CAPTURED_MOVE_STRING_SIZE =
      (BOARD_DIM) * (MAX_SHIPPED_LETTER_BYTE_LENGTH + 2) + 16,
  // A full CGP: every board square as a distinct letter (worst case) plus a
  // '/' between each of the BOARD_DIM rows, both racks, both scores and the
  // consecutive-scoreless-turns count, with generous padding for the
  // separators and digits.
  CAPTURED_CGP_STRING_SIZE =
      (BOARD_DIM) * (BOARD_DIM) * (MAX_SHIPPED_LETTER_BYTE_LENGTH) +
      (BOARD_DIM) + 2 * (CAPTURED_RACK_STRING_SIZE) + 64,
  // How many per-ply stats a play keeps; a report never needs more detail
  // than this even when the sim ran deeper.
  CAPTURED_PLAY_MAX_PLIES = 10,
};

typedef struct CapturedPly {
  double bingo_percentage;
  double average_score;
} CapturedPly;

typedef struct CapturedPlay {
  char move[CAPTURED_MOVE_STRING_SIZE];
  int score;
  double equity;
  uint64_t iterations;
  // A static player's move was never simmed, so it has no win percentage,
  // blended utility, or per-ply statistics.
  bool has_win_percentage;
  double win_percentage;
  // Mean win%+spread blend in [0, 1] (see sim_utility_blend in
  // src/ent/sim_args.h), parameterized by the player config's
  // utility_w_winpct/utility_w_spread/utility_spread_scale. Sometimes used
  // to rank moves instead of equity or raw win percentage.
  bool has_blended_utility;
  double blended_utility;
  // An endgame or PEG play's projected final spread, where the solve found
  // one, and ranking depth.
  bool has_solver_stats;
  bool spread_unknown;
  double mean_spread;
  int fidelity_plies;
  int num_plies;
  CapturedPly plies[CAPTURED_PLAY_MAX_PLIES];
} CapturedPlay;

typedef struct CapturedLeave {
  char leave[CAPTURED_RACK_STRING_SIZE];
  uint64_t draws;
  double equity;
  // Its part of the likelihood of every leave together, 0 to 1. Only for a
  // weighted inference.
  double share;
} CapturedLeave;

// What the opponent's leave was inferred to be before the position was
// simmed: how many distinct leaves, how many drawn in all, their mean
// equity, and the most drawn, most drawn first, or the likeliest, likeliest
// first, for an inference that weights its leaves.
typedef struct CapturedInference {
  uint64_t num_leaves;
  uint64_t total_draws;
  double average_equity;
  bool has_shares;
  int num_top_leaves;
  CapturedLeave top_leaves[AUTOPLAY_CAPTURED_INFERENCE_LEAVES];
} CapturedInference;

typedef struct CapturedPosition {
  char rack[CAPTURED_RACK_STRING_SIZE];
  // CGP of the position as it stood before the move was played.
  char cgp[CAPTURED_CGP_STRING_SIZE];
  // The move played on the previous turn of this game, and its score.
  // Absent on the first turn of a game.
  bool has_previous_move;
  char previous_move[CAPTURED_MOVE_STRING_SIZE];
  int previous_move_score;
  // The move played from this position, and its score: the one chosen this
  // turn, which need not be the top of the ranked plays below.
  bool has_played_move;
  char played_move[CAPTURED_MOVE_STRING_SIZE];
  int played_move_score;
  int game_number;
  int pair_game_number;
  int turn_number;
  // The seat that moved from this position: 0 for player 1's config, 1 for
  // player 2's, whichever of them started the game.
  int player_index;
  position_analysis_t analysis;
  // How many plays were ranked, before the report cap.
  int num_moves;
  CapturedPlay *plays;
  int num_stored_plays;
  int plays_capacity;
  bool has_inference;
  CapturedInference inference;
} CapturedPosition;

// Per worker thread: a plain growing array, no synchronization needed since
// only the owning thread ever touches it.
typedef struct PositionsData {
  CapturedPosition *positions;
  int count;
  int capacity;
  // positions[0, committed) are kept; positions[committed, count) are held
  // until the caller commits or discards them. Every position is committed as
  // it is recorded unless the run keeps only first divergences.
  int committed;
} PositionsData;

// Shared across every worker thread's recorder, owned by the one created
// without a primary. Filled in once, by positions_data_consolidate, after
// every worker is done.
typedef struct PositionsSharedData {
  char *json;
} PositionsSharedData;

static void positions_data_free_contents(PositionsData *data) {
  for (int i = 0; i < data->count; i++) {
    free(data->positions[i].plays);
  }
  data->count = 0;
  data->committed = 0;
}

static void positions_data_discard_uncommitted(PositionsData *data) {
  for (int i = data->committed; i < data->count; i++) {
    free(data->positions[i].plays);
  }
  data->count = data->committed;
}

void positions_data_reset(Recorder *recorder) {
  positions_data_free_contents((PositionsData *)recorder->data);
  if (recorder->owns_thread_shared_data) {
    PositionsSharedData *shared_data =
        (PositionsSharedData *)recorder->thread_shared_data;
    free(shared_data->json);
    shared_data->json = NULL;
  }
}

void positions_data_create(Recorder *recorder) {
  PositionsData *data = malloc_or_die(sizeof(PositionsData));
  data->capacity = POSITIONS_INITIAL_CAPACITY;
  data->positions =
      malloc_or_die(sizeof(CapturedPosition) * (size_t)data->capacity);
  data->count = 0;
  data->committed = 0;
  recorder->data = data;

  PositionsSharedData *shared_data = NULL;
  // If this recorder is not the owner, the thread shared data will be
  // assigned in the recorder_create function.
  if (recorder->owns_thread_shared_data) {
    shared_data = malloc_or_die(sizeof(PositionsSharedData));
    shared_data->json = NULL;
  }
  recorder->thread_shared_data = shared_data;
}

void positions_data_destroy(Recorder *recorder) {
  PositionsData *data = (PositionsData *)recorder->data;
  positions_data_free_contents(data);
  free(data->positions);
  free(data);
  if (recorder->owns_thread_shared_data) {
    PositionsSharedData *shared_data =
        (PositionsSharedData *)recorder->thread_shared_data;
    free(shared_data->json);
    free(shared_data);
  }
}

static void captured_play_fill_common(CapturedPlay *play, const Move *move,
                                      const Game *game,
                                      const LetterDistribution *ld) {
  play->has_solver_stats = false;
  play->spread_unknown = false;
  play->mean_spread = 0.0;
  play->fidelity_plies = 0;
  move_get_string(move, game_get_board(game), ld, false, play->move,
                  sizeof(play->move));
  play->score = equity_to_int(move_get_score(move));
  // A pass carries a sentinel equity that can't go through equity_to_double,
  // but its display value is well defined, so it doesn't need to be excluded.
  play->equity = move_get_type(move) == GAME_EVENT_PASS
                     ? EQUITY_PASS_DISPLAY_DOUBLE
                     : equity_to_double(move_get_equity(move));
}

static void captured_play_fill_from_simmed_play(CapturedPlay *play,
                                                const SimmedPlay *simmed_play,
                                                const Game *game,
                                                const LetterDistribution *ld,
                                                int num_plies);

// The i-th play in the simulation's ranking. SimResults keeps its plays in
// move-list (equity) order; the ranking lives in the sorted display copies,
// which carry the same statistics. *sorted says whether the display lock is
// held and must be released with sim_results_unlock_display_infos.
static const SimmedPlay *ranked_simmed_play(const SimResults *sim_results,
                                            int i, bool sorted) {
  return sorted ? sim_results_get_display_simmed_play(sim_results, i)
                : sim_results_get_simmed_play(sim_results, i);
}

static void captured_play_fill_from_simmed_play(CapturedPlay *play,
                                                const SimmedPlay *simmed_play,
                                                const Game *game,
                                                const LetterDistribution *ld,
                                                int num_plies) {
  captured_play_fill_common(play, simmed_play_get_move(simmed_play), game, ld);
  // Rollouts, as the sim table counts iterations: a bag-cycled sample is
  // several.
  play->iterations = simmed_play_get_num_rollouts(simmed_play);
  play->has_win_percentage = true;
  play->win_percentage =
      stat_get_mean(simmed_play_get_win_pct_stat(simmed_play)) * 100.0;
  play->has_blended_utility = true;
  play->blended_utility =
      stat_get_mean(simmed_play_get_utility_stat(simmed_play));
  play->num_plies =
      num_plies < CAPTURED_PLAY_MAX_PLIES ? num_plies : CAPTURED_PLAY_MAX_PLIES;
  for (int ply = 0; ply < play->num_plies; ply++) {
    play->plies[ply].bingo_percentage =
        stat_get_mean(simmed_play_get_bingo_stat(simmed_play, ply)) * 100.0;
    play->plies[ply].average_score =
        stat_get_mean(simmed_play_get_score_stat(simmed_play, ply));
  }
}

static void captured_play_fill_from_move(CapturedPlay *play, const Move *move,
                                         const Game *game,
                                         const LetterDistribution *ld) {
  captured_play_fill_common(play, move, game, ld);
  play->iterations = 0;
  play->has_win_percentage = false;
  play->win_percentage = 0.0;
  play->has_blended_utility = false;
  play->blended_utility = 0.0;
  play->num_plies = 0;
}

static void captured_play_fill_from_solver(CapturedPlay *play,
                                           const SolverRankedPlay *ranked,
                                           const Game *game,
                                           const LetterDistribution *ld) {
  captured_play_fill_from_move(play, &ranked->move, game, ld);
  play->has_win_percentage = ranked->has_win_percentage;
  play->win_percentage = ranked->win_percentage;
  play->has_solver_stats = true;
  play->spread_unknown = ranked->spread_unknown;
  play->mean_spread = ranked->mean_spread;
  play->fidelity_plies = ranked->fidelity_plies;
}

// Allocates a plays array big enough for `needed` entries, starting from
// CAPTURED_POSITION_PLAYS_INITIAL_CAPACITY and doubling -- a position can
// legally have hundreds of ranked plays, far more than makes sense as a
// fixed default, so this can't be a fixed-size field the way rack and move
// are.
static CapturedPlay *captured_plays_create(int needed, int *out_capacity) {
  int capacity = CAPTURED_POSITION_PLAYS_INITIAL_CAPACITY;
  while (capacity < needed) {
    capacity *= 2;
  }
  *out_capacity = capacity;
  return malloc_or_die(sizeof(CapturedPlay) * (size_t)capacity);
}

// A position is kept as soon as it is recorded, unless the run keeps only
// first divergences: then it waits for the pair's play to say whether its turn
// is the one.
static void positions_data_commit_unless_held(Recorder *recorder) {
  PositionsData *data = (PositionsData *)recorder->data;
  if (!recorder->recorder_context->positions_at_first_divergence) {
    data->committed = data->count;
  }
}

// The leaves of an inferred exchange, each once, with all the draws and the
// likelihood of the racks it was kept from.
static void captured_inference_fill_exchange_leaves(
    CapturedInference *captured, const InferenceResults *results,
    const LetterDistribution *ld, const KLV *target_klv) {
  InferredExchangeLeave leaves[AUTOPLAY_CAPTURED_INFERENCE_LEAVES];
  captured->num_top_leaves = inference_results_get_exchange_leaves(
      results, AUTOPLAY_CAPTURED_INFERENCE_LEAVES, leaves,
      &captured->num_leaves);
  Rack leave;
  rack_set_dist_size(&leave, ld_get_size(ld));
  for (int i = 0; i < captured->num_top_leaves; i++) {
    CapturedLeave *top = &captured->top_leaves[i];
    rack_decode(&leaves[i].leave, &leave);
    rack_get_string(&leave, ld, false, top->leave, sizeof(top->leave));
    top->draws = leaves[i].draws;
    top->equity = equity_to_double(klv_get_leave_value(target_klv, &leave));
    top->share = captured->has_shares ? leaves[i].probability : 0.0;
  }
}

// The leave-type figures, as the inference printer reports them, but that a
// previous move that was an exchange has each leave once: the printer lists
// the tiles thrown back beside each. Its draws total whole racks, since each
// listed leave stands for the racks it was kept from. target_klv has the leave
// values of the player whose leave was inferred.
static void captured_inference_fill(CapturedInference *captured,
                                    InferenceResults *results,
                                    const LetterDistribution *ld,
                                    const KLV *target_klv) {
  const Stat *leaves =
      inference_results_get_equity_values(results, INFERENCE_TYPE_LEAVE);
  captured->num_leaves = stat_get_num_unique_samples(leaves);
  captured->average_equity = stat_get_mean(leaves);
  const bool is_exchange =
      inference_results_get_target_number_of_tiles_exchanged(results) > 0;
  captured->total_draws =
      stat_get_num_samples(inference_results_get_equity_values(
          results, is_exchange ? INFERENCE_TYPE_RACK : INFERENCE_TYPE_LEAVE));
  captured->num_top_leaves = 0;
  const double total_weight = stat_get_total_weight(leaves);
  captured->has_shares = stat_has_weights(leaves) && total_weight > 0.0;
  if (is_exchange) {
    captured_inference_fill_exchange_leaves(captured, results, ld, target_klv);
    return;
  }
  const LeaveRackList *list = inference_results_get_leave_rack_list(results);
  if (!list) {
    return;
  }
  int count = leave_rack_list_get_count(list);
  if (count > AUTOPLAY_CAPTURED_INFERENCE_LEAVES) {
    count = AUTOPLAY_CAPTURED_INFERENCE_LEAVES;
  }
  Rack leave;
  rack_set_dist_size(&leave, ld_get_size(ld));
  for (int i = 0; i < count; i++) {
    const LeaveRack *leave_rack = leave_rack_list_get_rack(list, i);
    CapturedLeave *top = &captured->top_leaves[i];
    leave_rack_get_leave(leave_rack, &leave);
    rack_get_string(&leave, ld, false, top->leave, sizeof(top->leave));
    top->draws = (uint64_t)leave_rack_get_draws(leave_rack);
    top->equity = equity_to_double(leave_rack_get_equity(leave_rack));
    top->share = captured->has_shares
                     ? leave_rack_get_weight(leave_rack) / total_weight
                     : 0.0;
  }
  captured->num_top_leaves = count;
}

void positions_data_add_move(Recorder *recorder, const RecorderArgs *args) {
  PositionsData *data = (PositionsData *)recorder->data;
  if (!args->move_list) {
    return;
  }

  const Game *game = args->game;
  const LetterDistribution *ld = game_get_ld(game);
  const int player_on_turn = game_get_player_on_turn_index(game);
  const Rack *rack = player_get_rack(game_get_player(game, player_on_turn));

  if (data->count == data->capacity) {
    data->capacity *= 2;
    data->positions = realloc_or_die(
        data->positions, sizeof(CapturedPosition) * (size_t)data->capacity);
  }
  CapturedPosition *position = &data->positions[data->count++];
  rack_get_string(rack, ld, false, position->rack, sizeof(position->rack));
  // The board as it stands before this turn's move is played -- args->move
  // has been chosen but not yet applied to args->game at this call site.
  game_get_cgp_string(game, false, position->cgp, sizeof(position->cgp));
  position->has_previous_move = args->previous_move != NULL;
  if (position->has_previous_move) {
    move_get_string(args->previous_move, game_get_board(game), ld, false,
                    position->previous_move, sizeof(position->previous_move));
    position->previous_move_score =
        equity_to_int(move_get_score(args->previous_move));
  } else {
    position->previous_move[0] = '\0';
    position->previous_move_score = 0;
  }
  // Written against the board it is about to be played on, as the ranked
  // plays are, so a tile it plays through reads as one already there.
  position->has_played_move = args->move != NULL;
  if (position->has_played_move) {
    move_get_string(args->move, game_get_board(game), ld, false,
                    position->played_move, sizeof(position->played_move));
    position->played_move_score = equity_to_int(move_get_score(args->move));
  } else {
    position->played_move[0] = '\0';
    position->played_move_score = 0;
  }
  position->game_number = args->game_number;
  position->pair_game_number = args->pair_game_number;
  position->turn_number = args->turn_number;
  position->player_index = game_get_player_on_turn_index(game);
  position->has_inference = false;

  const int play_cap = args->play_cap > 0 ? args->play_cap : 0;
  const SolverAnalysis *solver = args->solver_analysis;
  if (solver) {
    position->analysis = solver->type;
    position->num_moves = solver->num_moves;
    position->num_stored_plays =
        solver->num_plays < play_cap ? solver->num_plays : play_cap;
    position->plays = captured_plays_create(position->num_stored_plays,
                                            &position->plays_capacity);
    for (int i = 0; i < position->num_stored_plays; i++) {
      captured_play_fill_from_solver(&position->plays[i], &solver->plays[i],
                                     game, ld);
    }
    positions_data_commit_unless_held(recorder);
    return;
  }

  const bool simmed = args->sim_results &&
                      sim_results_get_number_of_plays(args->sim_results) > 0;
  position->analysis =
      simmed ? POSITION_ANALYSIS_SIM : POSITION_ANALYSIS_STATIC;
  position->num_moves = simmed
                            ? sim_results_get_number_of_plays(args->sim_results)
                            : move_list_get_count(args->move_list);
  position->num_stored_plays =
      position->num_moves < play_cap ? position->num_moves : play_cap;
  position->plays = captured_plays_create(position->num_stored_plays,
                                          &position->plays_capacity);

  if (simmed) {
    const int num_plies = sim_results_get_num_plies(args->sim_results);
    // Stored in the simulation's ranking, not move-list order: the first play
    // recorded is the one the simulation rated best.
    const bool sorted =
        sim_results_lock_and_sort_display_simmed_plays(args->sim_results);
    for (int i = 0; i < position->num_stored_plays; i++) {
      captured_play_fill_from_simmed_play(
          &position->plays[i], ranked_simmed_play(args->sim_results, i, sorted),
          game, ld, num_plies);
    }
    if (sorted) {
      sim_results_unlock_display_infos(args->sim_results);
    }
    if (args->inference_results) {
      position->has_inference = true;
      captured_inference_fill(
          &position->inference, args->inference_results, ld,
          player_get_klv(game_get_player(game, 1 - player_on_turn)));
    }
  } else {
    for (int i = 0; i < position->num_stored_plays; i++) {
      const Move *move = move_list_get_move(args->move_list, i);
      captured_play_fill_from_move(&position->plays[i], move, game, ld);
    }
  }
  positions_data_commit_unless_held(recorder);
}

static void write_captured_play(StringBuilder *sb, const CapturedPlay *play) {
  bool first = true;
  json_write_object_start(sb);
  json_write_string_field(sb, CONTRIBUTE_KEY_MOVE, play->move, &first);
  json_write_int_field(sb, CONTRIBUTE_KEY_SCORE, play->score, &first);
  json_write_double_field(sb, CONTRIBUTE_KEY_EQUITY, play->equity, &first);
  json_write_int_field(sb, CONTRIBUTE_KEY_ITERATIONS, (int64_t)play->iterations,
                       &first);
  if (play->has_win_percentage) {
    json_write_double_field(sb, CONTRIBUTE_KEY_WIN_PERCENTAGE,
                            play->win_percentage, &first);
  }
  if (play->has_blended_utility) {
    json_write_double_field(sb, CONTRIBUTE_KEY_BLENDED_UTILITY,
                            play->blended_utility, &first);
  }
  if (play->has_solver_stats) {
    if (!play->spread_unknown) {
      json_write_double_field(sb, CONTRIBUTE_KEY_MEAN_SPREAD, play->mean_spread,
                              &first);
    }
    json_write_int_field(sb, CONTRIBUTE_KEY_FIDELITY_PLIES,
                         play->fidelity_plies, &first);
  }
  if (play->num_plies > 0) {
    json_write_array_start(sb, CONTRIBUTE_KEY_PLIES, &first);
    for (int ply = 0; ply < play->num_plies; ply++) {
      if (ply > 0) {
        string_builder_add_string(sb, ",");
      }
      bool ply_first = true;
      json_write_object_start(sb);
      json_write_int_field(sb, CONTRIBUTE_KEY_PLY, ply, &ply_first);
      json_write_double_field(sb, CONTRIBUTE_KEY_BINGO_PERCENTAGE,
                              play->plies[ply].bingo_percentage, &ply_first);
      json_write_double_field(sb, CONTRIBUTE_KEY_AVERAGE_SCORE,
                              play->plies[ply].average_score, &ply_first);
      json_write_object_end(sb);
    }
    json_write_array_end(sb);
  }
  json_write_object_end(sb);
}

int autoplay_results_write_ranked_plays_json(StringBuilder *sb, bool *first,
                                             const Game *game,
                                             const MoveList *move_list,
                                             SimResults *sim_results,
                                             int play_cap, int max_plies) {
  const LetterDistribution *ld = game_get_ld(game);
  const bool simmed =
      sim_results && sim_results_get_number_of_plays(sim_results) > 0;
  const int num_moves = simmed ? sim_results_get_number_of_plays(sim_results)
                               : move_list_get_count(move_list);
  const int count = play_cap > 0 && play_cap < num_moves ? play_cap : num_moves;
  int num_plies = 0;
  bool sorted = false;
  if (simmed) {
    num_plies = sim_results_get_num_plies(sim_results);
    if (max_plies < num_plies) {
      num_plies = max_plies < 0 ? 0 : max_plies;
    }
    sorted = sim_results_lock_and_sort_display_simmed_plays(sim_results);
  }

  json_write_array_start(sb, CONTRIBUTE_KEY_MOVES, first);
  CapturedPlay play;
  for (int i = 0; i < count; i++) {
    if (i > 0) {
      string_builder_add_string(sb, ",");
    }
    if (simmed) {
      captured_play_fill_from_simmed_play(
          &play, ranked_simmed_play(sim_results, i, sorted), game, ld,
          num_plies);
    } else {
      captured_play_fill_from_move(&play, move_list_get_move(move_list, i),
                                   game, ld);
    }
    write_captured_play(sb, &play);
  }
  json_write_array_end(sb);

  if (sorted) {
    sim_results_unlock_display_infos(sim_results);
  }
  return num_moves;
}

static const char *position_analysis_name(position_analysis_t analysis) {
  switch (analysis) {
  case POSITION_ANALYSIS_STATIC:
    return CONTRIBUTE_ANALYSIS_STATIC;
  case POSITION_ANALYSIS_SIM:
    return CONTRIBUTE_ANALYSIS_SIM;
  case POSITION_ANALYSIS_PEG:
    return CONTRIBUTE_ANALYSIS_PEG;
  case POSITION_ANALYSIS_ENDGAME:
    return CONTRIBUTE_ANALYSIS_ENDGAME;
  }
  return CONTRIBUTE_ANALYSIS_STATIC;
}

static void write_captured_position(StringBuilder *sb,
                                    const CapturedPosition *position) {
  bool position_first = true;
  json_write_object_start(sb);
  // pair_game_number is 0 for an unpaired game and 1 or 2 within a pair, so
  // the batch-wide index is derived rather than assumed.
  const int game_index =
      position->pair_game_number > 0
          ? position->game_number * 2 + (position->pair_game_number - 1)
          : position->game_number;
  json_write_int_field(sb, CONTRIBUTE_KEY_GAME_INDEX, game_index,
                       &position_first);
  json_write_int_field(sb, CONTRIBUTE_KEY_TURN_NUMBER, position->turn_number,
                       &position_first);
  json_write_int_field(sb, CONTRIBUTE_KEY_POSITION_PLAYER,
                       position->player_index + 1, &position_first);
  json_write_string_field(sb, CONTRIBUTE_KEY_RACK, position->rack,
                          &position_first);
  json_write_string_field(sb, CONTRIBUTE_KEY_POSITION, position->cgp,
                          &position_first);
  json_write_string_field(sb, CONTRIBUTE_KEY_ANALYSIS,
                          position_analysis_name(position->analysis),
                          &position_first);
  if (position->has_previous_move) {
    json_write_string_field(sb, CONTRIBUTE_KEY_PREVIOUS_MOVE,
                            position->previous_move, &position_first);
    json_write_int_field(sb, CONTRIBUTE_KEY_PREVIOUS_MOVE_SCORE,
                         position->previous_move_score, &position_first);
  }
  if (position->has_played_move) {
    json_write_string_field(sb, CONTRIBUTE_KEY_PLAYED_MOVE,
                            position->played_move, &position_first);
    json_write_int_field(sb, CONTRIBUTE_KEY_PLAYED_MOVE_SCORE,
                         position->played_move_score, &position_first);
  }
  json_write_int_field(sb, CONTRIBUTE_KEY_NUM_MOVES, position->num_moves,
                       &position_first);
  if (position->has_inference) {
    const CapturedInference *inference = &position->inference;
    json_write_raw_key(sb, CONTRIBUTE_KEY_INFERENCE, &position_first);
    bool inference_first = true;
    json_write_object_start(sb);
    json_write_int_field(sb, CONTRIBUTE_KEY_NUM_LEAVES,
                         (int64_t)inference->num_leaves, &inference_first);
    json_write_int_field(sb, CONTRIBUTE_KEY_TOTAL_DRAWS,
                         (int64_t)inference->total_draws, &inference_first);
    json_write_double_field(sb, CONTRIBUTE_KEY_AVERAGE_EQUITY,
                            inference->average_equity, &inference_first);
    json_write_array_start(sb, CONTRIBUTE_KEY_LEAVES, &inference_first);
    for (int i = 0; i < inference->num_top_leaves; i++) {
      if (i > 0) {
        string_builder_add_string(sb, ",");
      }
      bool leave_first = true;
      json_write_object_start(sb);
      json_write_string_field(sb, CONTRIBUTE_KEY_LEAVE,
                              inference->top_leaves[i].leave, &leave_first);
      json_write_int_field(sb, CONTRIBUTE_KEY_DRAWS,
                           (int64_t)inference->top_leaves[i].draws,
                           &leave_first);
      json_write_double_field(sb, CONTRIBUTE_KEY_EQUITY,
                              inference->top_leaves[i].equity, &leave_first);
      if (inference->has_shares) {
        json_write_double_field(sb, CONTRIBUTE_KEY_SHARE,
                                inference->top_leaves[i].share, &leave_first);
      }
      json_write_object_end(sb);
    }
    json_write_array_end(sb);
    json_write_object_end(sb);
  }
  json_write_array_start(sb, CONTRIBUTE_KEY_MOVES, &position_first);

  for (int p = 0; p < position->num_stored_plays; p++) {
    if (p > 0) {
      string_builder_add_string(sb, ",");
    }
    write_captured_play(sb, &position->plays[p]);
  }

  json_write_array_end(sb);
  json_write_object_end(sb);
}

// Renders every worker thread's captures into one JSON string, owned by the
// primary recorder's shared data. Positions are visited thread by thread, so
// they are *not* in game or turn order -- each carries its own game and turn
// number.
void positions_data_consolidate(Recorder **recorder_list,
                                int recorder_list_size,
                                Recorder *primary_recorder) {
  PositionsSharedData *shared_data =
      (PositionsSharedData *)primary_recorder->thread_shared_data;
  StringBuilder *sb = string_builder_create();
  bool first = true;
  json_write_array_start(sb, CONTRIBUTE_KEY_POSITIONS, &first);
  bool any_written = false;
  for (int i = 0; i < recorder_list_size; i++) {
    const PositionsData *data = (const PositionsData *)recorder_list[i]->data;
    // Only what was kept: a pair still being played has nothing uncommitted
    // by the time its results are consolidated, but held positions are never
    // the run's.
    for (int j = 0; j < data->committed; j++) {
      if (any_written) {
        string_builder_add_string(sb, ",");
      }
      any_written = true;
      write_captured_position(sb, &data->positions[j]);
    }
  }
  json_write_array_end(sb);
  free(shared_data->json);
  shared_data->json = string_builder_dump_and_destroy(sb, NULL);
}

// The heavy lifting already happened in positions_data_consolidate; this just
// hands back a copy of what it built; consolidate itself may run again later
// (e.g. reused across leavegen generations), so json_func callers own the
// copy they get rather than the shared original.
char *positions_data_json(Recorder *recorder,
                          const RecorderArgs __attribute__((unused)) * args) {
  const PositionsSharedData *shared_data =
      (const PositionsSharedData *)recorder->thread_shared_data;
  if (!shared_data->json) {
    return string_duplicate("\"" CONTRIBUTE_KEY_POSITIONS "\":[]");
  }
  return string_duplicate(shared_data->json);
}

void autoplay_results_set_options_int(AutoplayResults *autoplay_results,
                                      uint64_t options,
                                      const AutoplayResults *primary) {
  autoplay_results_set_recorder(
      autoplay_results, options, primary, AUTOPLAY_RECORDER_TYPE_GAME,
      game_data_sets_reset, game_data_sets_create, game_data_sets_destroy,
      add_move_noop, game_data_sets_add_game, game_data_sets_consolidate,
      game_data_sets_str, game_data_sets_json);
  autoplay_results_set_recorder(
      autoplay_results, options, primary, AUTOPLAY_RECORDER_TYPE_FJ,
      fj_data_reset, fj_data_create, fj_data_destroy, fj_data_add_move,
      fj_data_add_game, fj_data_consolidate, get_str_noop, get_json_noop);
  autoplay_results_set_recorder(
      autoplay_results, options, primary, AUTOPLAY_RECORDER_TYPE_WIN_PCT,
      win_pct_data_reset, win_pct_data_create, win_pct_data_destroy,
      win_pct_data_add_move, win_pct_data_add_game, win_pct_data_consolidate,
      get_str_noop, get_json_noop);
  autoplay_results_set_recorder(
      autoplay_results, options, primary, AUTOPLAY_RECORDER_TYPE_LEAVES,
      leaves_data_reset, leaves_data_create, leaves_data_destroy,
      leaves_data_add_move, add_game_noop, leaves_data_consolidate,
      get_str_noop, get_json_noop);
  autoplay_results_set_recorder(
      autoplay_results, options, primary, AUTOPLAY_RECORDER_TYPE_POSITION,
      positions_data_reset, positions_data_create, positions_data_destroy,
      positions_data_add_move, add_game_noop, positions_data_consolidate,
      get_str_noop, positions_data_json);
  autoplay_results_set_recorder(
      autoplay_results, options, primary, AUTOPLAY_RECORDER_TYPE_CUBE_STYLES,
      cube_styles_data_reset, cube_styles_data_create, cube_styles_data_destroy,
      add_move_noop, cube_styles_data_add_game, cube_styles_data_consolidate,
      cube_styles_data_str, get_json_noop);
  autoplay_results->options = options;
}

void autoplay_results_set_options_with_splitter(
    AutoplayResults *autoplay_results, const StringSplitter *split_options,
    ErrorStack *error_stack) {
  int number_of_options = string_splitter_get_number_of_items(split_options);

  if (number_of_options == 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_AUTOPLAY_EMPTY_OPTIONS,
        string_duplicate("expected autoplay options to be nonempty"));
    return;
  }

  uint64_t options = 0;
  bool all_positions = false;
  bool divergent_positions = false;
  for (int i = 0; i < number_of_options; i++) {
    const char *option_str = string_splitter_get_item(split_options, i);
    if (has_iprefix(option_str, "games")) {
      options |= autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_GAME);
    } else if (has_iprefix(option_str, "fj")) {
      options |= autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_FJ);
    } else if (has_iprefix(option_str, "winpct")) {
      options |= autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_WIN_PCT);
    } else if (has_iprefix(option_str, "leaves")) {
      options |= autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_LEAVES);
    } else if (has_iprefix(option_str, "positions")) {
      options |= autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_POSITION);
      all_positions = true;
    } else if (has_iprefix(option_str, "cubestyles")) {
      options |=
          autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_CUBE_STYLES);
    } else if (has_iprefix(option_str, "divergentpositions")) {
      // The positions recorder, keeping only each pair's first divergence.
      options |= autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_POSITION);
      divergent_positions = true;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS,
          get_formatted_string("invalid autoplay option: %s", option_str));
      break;
    }
  }

  if (error_stack_is_empty(error_stack) && all_positions &&
      divergent_positions) {
    error_stack_push(
        error_stack, ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS,
        string_duplicate("positions and divergentpositions are two ways to "
                         "run the same recorder; choose one"));
  }

  if (error_stack_is_empty(error_stack)) {
    // Stated by every options string, so one run's choice never carries into
    // the next run's.
    autoplay_results->recorder_context->positions_at_first_divergence =
        divergent_positions;
    autoplay_results_set_options_int(autoplay_results, options, NULL);
  }
}

void autoplay_results_set_options(AutoplayResults *autoplay_results,
                                  const char *options_str,
                                  ErrorStack *error_stack) {
  if (is_string_empty_or_null(options_str)) {
    error_stack_push(
        error_stack, ERROR_STATUS_AUTOPLAY_EMPTY_OPTIONS,
        string_duplicate("expected autoplay options to be nonempty"));
    return;
  }
  StringSplitter *split_options = split_string(options_str, ',', true);
  autoplay_results_set_options_with_splitter(autoplay_results, split_options,
                                             error_stack);
  string_splitter_destroy(split_options);
}

RecorderContext *create_recorder_context(void) {
  RecorderContext *recorder_context = malloc_or_die(sizeof(RecorderContext));
  recorder_context->write_buffer_size = DEFAULT_WRITE_BUFFER_SIZE;
  recorder_context->data_paths = NULL;
  recorder_context->ld = NULL;
  recorder_context->klv = NULL;
  recorder_context->players_data = NULL;
  recorder_context->play_chooser_active[0] = false;
  recorder_context->play_chooser_active[1] = false;
  recorder_context->cube_limit = CUBE_LIMIT_OFF;
  recorder_context->replay_cube_limit = CUBE_LIMIT_OFF;
  recorder_context->cube_match = (CubeMatch){.target = CUBE_MATCH_OFF};
  recorder_context->replay_cube_styles = (CubeStyleList){.num_styles = 0};
  recorder_context->time_control_seconds[0] = 0.0;
  recorder_context->time_control_seconds[1] = 0.0;
  recorder_context->overtime_penalty_points = 10;
  recorder_context->overtime_period_seconds = 60.0;
  recorder_context->positions_at_first_divergence = false;
  return recorder_context;
}

void destroy_recorder_context(RecorderContext *recorder_context) {
  free(recorder_context->data_paths);
  free(recorder_context);
}

void autoplay_results_add_recorder_context(AutoplayResults *autoplay_results) {
  autoplay_results->recorder_context = create_recorder_context();
  autoplay_results->owns_recorder_context = true;
}

AutoplayResults *autoplay_results_create_internal(void) {
  AutoplayResults *autoplay_results = malloc_or_die(sizeof(AutoplayResults));
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    autoplay_results->recorders[i] = NULL;
  }
  autoplay_results->results_list = NULL;
  autoplay_results->results_list_size = 0;
  autoplay_results->finished = false;
  autoplay_results->human_readable = false;
  autoplay_results->show_divergent = false;
  autoplay_results->cached_json = NULL;
  autoplay_results->leave_results_json = NULL;
  cpthread_mutex_init(&autoplay_results->mutex);
  return autoplay_results;
}

AutoplayResults *autoplay_results_create_without_recorder_context(void) {
  return autoplay_results_create_internal();
}

AutoplayResults *autoplay_results_create(void) {
  AutoplayResults *autoplay_results = autoplay_results_create_internal();
  autoplay_results_add_recorder_context(autoplay_results);
  return autoplay_results;
}

AutoplayResults *
autoplay_results_create_empty_copy(const AutoplayResults *orig) {
  AutoplayResults *autoplay_results =
      autoplay_results_create_without_recorder_context();
  autoplay_results->recorder_context = orig->recorder_context;
  autoplay_results->owns_recorder_context = false;
  autoplay_results_set_options_int(autoplay_results, orig->options, orig);
  return autoplay_results;
}

void autoplay_results_destroy(AutoplayResults *autoplay_results) {
  if (!autoplay_results) {
    return;
  }
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    recorder_destroy(autoplay_results->recorders[i]);
  }
  if (autoplay_results->owns_recorder_context) {
    destroy_recorder_context(autoplay_results->recorder_context);
  }
  free(autoplay_results->cached_json);
  free(autoplay_results->leave_results_json);
  free(autoplay_results);
}

// Called from postgen_prebroadcast_func (autoplay.c), the one point a
// leavegen run's RackList is both fully populated for this generation and
// still alive. Replaces any previous value: leavegen_max_games (see
// AutoplayArgs) bounds a contribute task to a single generation, so this is
// set at most once per run in practice, but a multi-generation CLI run
// would otherwise leak every earlier generation's string.
void autoplay_results_set_leave_results_json(AutoplayResults *autoplay_results,
                                             char *leave_results_json) {
  free(autoplay_results->leave_results_json);
  autoplay_results->leave_results_json = leave_results_json;
}

// Borrowed; valid until autoplay_results is destroyed or another leavegen
// run reuses it. NULL outside leavegen mode, or if the run's target was
// never reached (see leavegen_max_games).
const char *autoplay_results_get_leave_results_json(
    const AutoplayResults *autoplay_results) {
  return autoplay_results->leave_results_json;
}

void autoplay_results_set_status_data(AutoplayResults *autoplay_results,
                                      AutoplayResults **results_list,
                                      int results_list_size, bool finished,
                                      bool human_readable,
                                      bool show_divergent) {
  cpthread_mutex_lock(&autoplay_results->mutex);
  autoplay_results->results_list = results_list;
  autoplay_results->results_list_size = results_list_size;
  autoplay_results->finished = finished;
  autoplay_results->human_readable = human_readable;
  autoplay_results->show_divergent = show_divergent;
  cpthread_mutex_unlock(&autoplay_results->mutex);
}

void autoplay_results_reset(AutoplayResults *autoplay_results) {
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    if (autoplay_results->recorders[i]) {
      recorder_reset(autoplay_results->recorders[i]);
    }
  }
}

void autoplay_results_add_move(
    AutoplayResults *autoplay_results, const Game *game, const Move *move,
    const Move *previous_move, const Rack *leave, const MoveList *move_list,
    SimResults *sim_results, InferenceResults *inference_results,
    const SolverAnalysis *solver_analysis, int game_number,
    int pair_game_number, int turn_number, int play_cap) {
  RecorderArgs args = {0};
  args.game = game;
  args.move = move;
  args.previous_move = previous_move;
  args.leave = leave;
  args.move_list = move_list;
  args.sim_results = sim_results;
  args.inference_results = inference_results;
  args.solver_analysis = solver_analysis;
  args.game_number = game_number;
  args.pair_game_number = pair_game_number;
  args.turn_number = turn_number;
  args.play_cap = play_cap;
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    if (autoplay_results->recorders[i]) {
      recorder_add_move(autoplay_results->recorders[i], &args);
    }
  }
}

void autoplay_results_add_game(AutoplayResults *autoplay_results,
                               const Game *game, int turns, bool divergent,
                               uint64_t seed) {
  autoplay_results_add_game_with_timing(autoplay_results, game, turns,
                                        divergent, seed, NULL);
}

void autoplay_results_add_game_with_timing(AutoplayResults *autoplay_results,
                                           const Game *game, int turns,
                                           bool divergent, uint64_t seed,
                                           const AutoplayGameTiming *timing) {
  autoplay_results_add_game_with_pair(autoplay_results, game, turns, divergent,
                                      seed, timing, /*cube_game=*/NULL,
                                      /*pair_game=*/NULL,
                                      /*pair_cube_game=*/NULL, -1, 0.0);
}

void autoplay_results_add_game_with_pair(
    AutoplayResults *autoplay_results, const Game *game, int turns,
    bool divergent, uint64_t seed, const AutoplayGameTiming *timing,
    const AutoplayCubeGame *cube_game, const Game *pair_game,
    const AutoplayCubeGame *pair_cube_game, int opening_tiles,
    double opening_equity) {
  RecorderArgs args = {0};
  args.game = game;
  args.number_of_turns = turns;
  args.divergent = divergent;
  args.seed = seed;
  args.timing = timing;
  args.cube_game = cube_game;
  args.pair_game = pair_game;
  args.pair_cube_game = pair_cube_game;
  args.opening_tiles = opening_tiles;
  args.opening_equity = opening_equity;
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    if (autoplay_results->recorders[i]) {
      recorder_add_game(autoplay_results->recorders[i], &args);
    }
  }
}

bool autoplay_results_keeps_first_divergences(
    const AutoplayResults *autoplay_results) {
  return autoplay_results->recorders[AUTOPLAY_RECORDER_TYPE_POSITION] &&
         autoplay_results->recorder_context->positions_at_first_divergence;
}

void autoplay_results_commit_positions(AutoplayResults *autoplay_results) {
  Recorder *recorder =
      autoplay_results->recorders[AUTOPLAY_RECORDER_TYPE_POSITION];
  if (recorder) {
    PositionsData *data = (PositionsData *)recorder->data;
    data->committed = data->count;
  }
}

void autoplay_results_discard_positions(AutoplayResults *autoplay_results) {
  Recorder *recorder =
      autoplay_results->recorders[AUTOPLAY_RECORDER_TYPE_POSITION];
  if (recorder) {
    positions_data_discard_uncommitted((PositionsData *)recorder->data);
  }
}

// Unlike add_game, this goes straight to the game recorder rather than
// fanning out to every recorder: a pair is a game-recorder concept, and the
// pairable options are exactly the ones that ignore it.
void autoplay_results_add_game_pair(AutoplayResults *autoplay_results,
                                    const Game *game1,
                                    const AutoplayCubeGame *cube_game1,
                                    const Game *game2,
                                    const AutoplayCubeGame *cube_game2) {
  Recorder *game_recorder =
      autoplay_results->recorders[AUTOPLAY_RECORDER_TYPE_GAME];
  if (!game_recorder) {
    return;
  }
  game_data_sets_add_game_pair(game_recorder, game1, cube_game1, game2,
                               cube_game2);
}

void autoplay_results_consolidate(AutoplayResults **autoplay_results_list,
                                  int list_size, AutoplayResults *primary) {
  cpthread_mutex_lock(&primary->mutex);
  Recorder **recorder_list = malloc_or_die(sizeof(Recorder *) * list_size);
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    if (!autoplay_results_list[0]->recorders[i]) {
      continue;
    }
    recorder_reset(primary->recorders[i]);
    for (int j = 0; j < list_size; j++) {
      recorder_list[j] = autoplay_results_list[j]->recorders[i];
    }
    recorder_consolidate(recorder_list, list_size, primary->recorders[i]);
  }
  free(recorder_list);
  cpthread_mutex_unlock(&primary->mutex);
}

const char *autoplay_results_get_json(AutoplayResults *autoplay_results,
                                      bool show_divergent) {
  StringBuilder *ar_sb = string_builder_create();
  bool first = true;
  json_write_object_start(ar_sb);
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    if (!autoplay_results->recorders[i]) {
      continue;
    }
    char *rec_json =
        recorder_json(autoplay_results->recorders[i], show_divergent);
    if (rec_json) {
      if (!first) {
        string_builder_add_string(ar_sb, ",");
      }
      first = false;
      string_builder_add_string(ar_sb, rec_json);
      free(rec_json);
    }
  }
  json_write_object_end(ar_sb);
  free(autoplay_results->cached_json);
  autoplay_results->cached_json = string_builder_dump_and_destroy(ar_sb, NULL);
  return autoplay_results->cached_json;
}

char *autoplay_results_to_string(AutoplayResults *autoplay_results,
                                 bool human_readable, bool show_divergent) {
  StringBuilder *ar_sb = string_builder_create();
  for (int i = 0; i < NUMBER_OF_AUTOPLAY_RECORDERS; i++) {
    if (!autoplay_results->recorders[i]) {
      continue;
    }
    char *rec_str = recorder_str(autoplay_results->recorders[i], human_readable,
                                 show_divergent);
    if (rec_str) {
      string_builder_add_string(ar_sb, rec_str);
      free(rec_str);
    }
  }
  char *ar_str = string_builder_dump_and_destroy(ar_sb, NULL);
  return ar_str;
}

// Equivalent to the to_string function for an autoplay that is currently in
// progress
char *autoplay_results_get_status(AutoplayResults *autoplay_results) {
  AutoplayResults **results_list;
  int results_list_size;
  bool is_finished = false;
  bool human_readable;
  bool show_divergent;
  cpthread_mutex_lock(&autoplay_results->mutex);
  results_list = autoplay_results->results_list;
  results_list_size = autoplay_results->results_list_size;
  is_finished = autoplay_results->finished;
  human_readable = autoplay_results->human_readable;
  show_divergent = autoplay_results->show_divergent;
  cpthread_mutex_unlock(&autoplay_results->mutex);
  if (is_finished) {
    return autoplay_results_to_string(autoplay_results, human_readable,
                                      show_divergent);
  }
  if (!results_list) {
    return string_duplicate("autoplay results not ready");
  }
  autoplay_results_consolidate(results_list, results_list_size,
                               autoplay_results);
  return autoplay_results_to_string(autoplay_results, human_readable,
                                    show_divergent);
}

void autoplay_results_set_write_buffer_size(AutoplayResults *autoplay_results,
                                            size_t write_buffer_size) {
  autoplay_results->recorder_context->write_buffer_size = write_buffer_size;
}

size_t
autoplay_results_get_write_buffer_size(AutoplayResults *autoplay_results) {
  return autoplay_results->recorder_context->write_buffer_size;
}

void autoplay_results_set_data_paths(AutoplayResults *autoplay_results,
                                     const char *data_paths) {
  free(autoplay_results->recorder_context->data_paths);
  autoplay_results->recorder_context->data_paths = string_duplicate(data_paths);
}

void autoplay_results_set_ld(AutoplayResults *autoplay_results,
                             const LetterDistribution *ld) {
  autoplay_results->recorder_context->ld = ld;
}

void autoplay_results_set_klv(AutoplayResults *autoplay_results, KLV *klv) {
  autoplay_results->recorder_context->klv = klv;
}

void autoplay_results_set_players_data(AutoplayResults *autoplay_results,
                                       const PlayersData *players_data) {
  autoplay_results->recorder_context->players_data = players_data;
}

void autoplay_results_set_cube_limit(AutoplayResults *autoplay_results,
                                     int cube_limit) {
  autoplay_results->recorder_context->cube_limit = cube_limit;
}

void autoplay_results_set_cube_match(AutoplayResults *autoplay_results,
                                     const CubeMatch *cube_match) {
  autoplay_results->recorder_context->cube_match = *cube_match;
}

void autoplay_results_set_replay_cube(AutoplayResults *autoplay_results,
                                      const int cube_limit,
                                      const CubeStyleList *style_list) {
  RecorderContext *recorder_context = autoplay_results->recorder_context;
  recorder_context->replay_cube_limit = cube_limit;
  recorder_context->replay_cube_styles = *style_list;
}

void autoplay_results_set_play_chooser_config(
    AutoplayResults *autoplay_results, const bool active[2],
    const double time_control_seconds[2], int overtime_penalty_points,
    double overtime_period_seconds) {
  RecorderContext *context = autoplay_results->recorder_context;
  for (int i = 0; i < 2; i++) {
    context->play_chooser_active[i] = active[i];
    context->time_control_seconds[i] = time_control_seconds[i];
  }
  context->overtime_penalty_points = overtime_penalty_points;
  context->overtime_period_seconds = overtime_period_seconds;
}
