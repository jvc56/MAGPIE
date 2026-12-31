#ifndef INFERENCE_ARGS_H
#define INFERENCE_ARGS_H

#include "../def/inference_defs.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/inference_carry.h"
#include "../ent/inference_cube.h"
#include "../ent/inference_results.h"
#include "../ent/inference_temperatures.h"
#include "../ent/move.h"
#include "../ent/rack.h"
#include "../ent/thread_control.h"
#include "../util/io_util.h"

typedef struct InferenceArgs {
  bool use_game_history;
  bool use_inference_cutoff_optimization;
  // Value the racks with the board's census play scores, built once, instead
  // of a move generation for each rack, where that gives the same values (see
  // inference_can_use_census in inference.c). The racks inferred are the same
  // either way.
  bool use_census_play_scores;
  GameHistory *game_history;
  int target_index;
  Equity target_score;
  int target_num_exch;
  int leave_list_capacity;
  Equity equity_margin;
  Equity temperature;
  // Each player's temperatures by bag, or NULL. When the inferring player
  // (the one that is not the target) has a table, inference uses the table's
  // temperature for the real bag before the target's play instead of
  // temperature, and an effectively unlimited margin instead of
  // equity_margin.
  const InferenceTemperatures *temperatures[2];
  // Carry-over between the target's turns (see inference_carry.h), or NULL
  // for none. Owned by the caller, and kept from one inference to the next.
  InferenceCarry *carry;
  // How far a softmax inference trusts what the target did with the doubling
  // cube on the turn of the play to say something of their rack, from 0 for
  // not at all to 1 for a target who follows MAGPIE's own cube strategy, and
  // what they did (see inference_cube.h). With a game history, the inference
  // reads what they did from it.
  double cube_trust;
  InferenceCubeAction cube_action;
  // Sim steering of a softmax inference of a tile placement (see
  // inference_steer.h): the number of racks sampled, or 0 for none, the
  // rollouts of each of a rack's plays, and the most tiles the bag can hold
  // before the play for its inference to be steered. It needs target_move.
  // steer_time_limit_seconds is the most time the steering of one play may
  // take, or 0 for no limit; with a limit the result depends on the machine.
  int steer_racks;
  int steer_rollouts;
  int steer_max_bag;
  double steer_time_limit_seconds;
  // The most of the move's movegen budget (gen_set_movegen_budget), if it has
  // one, that the steering of one play may spend, 0 for no such limit.
  uint64_t steer_movegen_limit;
  // The most time the inference may take, its steering included, or 0 for no
  // limit. One that runs out stops, and its results say it was interrupted.
  // Steering that runs past its own limit is never the reason: the rest still
  // gets the time that limit left it.
  double time_limit_seconds;
  const Move *target_move;
  Rack *target_played_tiles;
  Rack *target_known_rack;
  Rack *nontarget_known_rack;
  const Game *game;
  int num_threads;
  int parent_worker_thread_index;
  int print_interval;
  ThreadControl *thread_control;
} InferenceArgs;

static inline void
infer_args_fill(InferenceArgs *args, int leave_list_capacity, Equity eq_margin,
                GameHistory *game_history, const Game *game, int num_threads,
                int parent_worker_thread_index, int print_interval,
                ThreadControl *thread_control, bool use_game_history,
                bool use_inference_cutoff_optimization, int target_index,
                Equity target_score, int target_num_exch,
                Rack *target_played_tiles, Rack *target_known_rack,
                Rack *nontarget_known_rack) {
  args->target_index = target_index;
  args->target_score = target_score;
  args->target_num_exch = target_num_exch;
  args->leave_list_capacity = leave_list_capacity;
  args->equity_margin = eq_margin;
  args->temperature = 0;
  args->temperatures[0] = NULL;
  args->temperatures[1] = NULL;
  args->carry = NULL;
  args->cube_trust = 0;
  args->cube_action = (InferenceCubeAction){0};
  args->steer_racks = 0;
  args->steer_rollouts = 0;
  args->steer_max_bag = 0;
  args->steer_time_limit_seconds = 0;
  args->steer_movegen_limit = 0;
  args->time_limit_seconds = 0;
  args->target_move = NULL;
  args->target_played_tiles = target_played_tiles;
  args->target_known_rack = target_known_rack;
  args->nontarget_known_rack = nontarget_known_rack;
  args->use_game_history = use_game_history;
  args->use_inference_cutoff_optimization = use_inference_cutoff_optimization;
  args->use_census_play_scores = true;
  args->game_history = game_history;
  args->game = game;
  args->num_threads = num_threads;
  args->parent_worker_thread_index = parent_worker_thread_index;
  args->print_interval = print_interval;
  args->thread_control = thread_control;
}

#endif