#include "inference_steer.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/ctime.h"
#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/inference_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/rack_defs.h"
#include "../def/thread_control_defs.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/inference_loss_model.h"
#include "../ent/klv.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/thread_control.h"
#include "../util/io_util.h"
#include "gameplay.h"
#include "move_gen.h"
#include "move_gen_base.h"
#include "rack_draw.h"
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The most terms a rack's row of the regression has: the intercept, the
  // static loss, a count for each distinct tile kept, and each pair of them.
  STEER_MAX_ROW_TERMS = 2 + (RACK_SIZE) + ((RACK_SIZE) * (RACK_SIZE)),
};

// A sampled rack: the tiles it kept, and the play's loss against it by
// static equity and by simulation, in points.
typedef struct SteerRack {
  Rack leave;
  // Whether the rack's sampling ran to its end, and whether it then has a
  // loss by simulation to fit.
  bool was_sampled;
  bool is_usable;
  double static_loss;
  double sim_loss;
} SteerRack;

typedef struct SteerWorker {
  const InferenceSteerArgs *args;
  // Started when the fit was.
  const Timer *timer;
  // The position the racks are drawn in, shared and only read.
  const Game *base_game;
  // The tiles every sampled rack holds.
  const Rack *target_fixed_tiles;
  // The racks this worker samples, from first_rack_index up to but not
  // including end_rack_index, of the shared array.
  int first_rack_index;
  int end_rack_index;
  SteerRack *racks;
  MovegenBudget *movegen_budget;
  cpthread_t cpthread_id;
} SteerWorker;

// Finds the one tile a play of a single tile places, and its square.
static MachineLetter steer_get_single_tile(const Move *move, int *row,
                                           int *col) {
  const int tiles_length = move_get_tiles_length(move);
  const bool is_vertical = move_get_dir(move) == BOARD_VERTICAL_DIRECTION;
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    const MachineLetter ml = move_get_tile(move, tile_idx);
    if (ml != PLAYED_THROUGH_MARKER) {
      *row = move_get_row_start(move) + (is_vertical ? tile_idx : 0);
      *col = move_get_col_start(move) + (is_vertical ? 0 : tile_idx);
      return ml;
    }
  }
  *row = -1;
  *col = -1;
  return PLAYED_THROUGH_MARKER;
}

static bool steer_moves_are_equal(const Move *first_move,
                                  const Move *second_move) {
  if (move_get_type(first_move) != move_get_type(second_move) ||
      move_get_score(first_move) != move_get_score(second_move)) {
    return false;
  }
  // A play of one tile is the same play written across or down, and a game
  // record may have it either way.
  if (move_get_tiles_played(first_move) == 1 &&
      move_get_tiles_played(second_move) == 1) {
    int first_row;
    int first_col;
    int second_row;
    int second_col;
    const MachineLetter first_ml =
        steer_get_single_tile(first_move, &first_row, &first_col);
    const MachineLetter second_ml =
        steer_get_single_tile(second_move, &second_row, &second_col);
    return first_ml == second_ml && first_row == second_row &&
           first_col == second_col;
  }
  if (move_get_row_start(first_move) != move_get_row_start(second_move) ||
      move_get_col_start(first_move) != move_get_col_start(second_move) ||
      move_get_dir(first_move) != move_get_dir(second_move) ||
      move_get_tiles_length(first_move) != move_get_tiles_length(second_move)) {
    return false;
  }
  const int tiles_length = move_get_tiles_length(first_move);
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    if (move_get_tile(first_move, tile_idx) !=
        move_get_tile(second_move, tile_idx)) {
      return false;
    }
  }
  return true;
}

static bool steer_was_stopped(const InferenceSteerArgs *args) {
  return thread_control_get_status(args->thread_control) ==
             THREAD_CONTROL_STATUS_USER_INTERRUPT ||
         gen_movegen_budget_spent();
}

static bool steer_time_is_up(const SteerWorker *worker) {
  return worker->args->time_limit_seconds > 0 &&
         ctimer_elapsed_seconds(worker->timer) >=
             worker->args->time_limit_seconds;
}

// The result for the target of the game after a rollout: the spread, plus
// the difference in the values of the tiles held when the game is not over.
static double steer_get_rollout_value(const Game *game, int target_index) {
  const Player *target = game_get_player(game, target_index);
  const Player *nontarget = game_get_player(game, 1 - target_index);
  double value =
      equity_to_double(player_get_score(target) - player_get_score(nontarget));
  if (!game_over(game)) {
    value += equity_to_double(klv_get_leave_value(player_get_klv(target),
                                                  player_get_rack(target))) -
             equity_to_double(klv_get_leave_value(player_get_klv(nontarget),
                                                  player_get_rack(nontarget)));
  }
  return value;
}

// Samples the rack at rack_index: draws it, finds the play among its plays
// ranked by static equity, and rolls out its best plays and the play.
static void steer_sample_rack(const SteerWorker *worker, int rack_index,
                              Game *rack_game, Game *rollout_game,
                              MoveList *ranked_moves, MoveList *best_move,
                              Move *plays) {
  const InferenceSteerArgs *args = worker->args;
  const int target_index = args->target_index;
  SteerRack *rack = &worker->racks[rack_index];
  rack->was_sampled = false;
  rack->is_usable = false;
  game_copy(rack_game, worker->base_game);
  game_seed(rack_game, args->seed + ((uint64_t)rack_index * UINT64_C(1000003)));
  set_random_rack(rack_game, target_index, worker->target_fixed_tiles);
  rack_copy(&rack->leave,
            player_get_rack(game_get_player(rack_game, target_index)));
  rack_subtract_using_floor_zero(&rack->leave, args->target_played_tiles);
  const MoveGenArgs move_gen_args = {.game = rack_game,
                                     .move_list = ranked_moves,
                                     .move_record_type = MOVE_RECORD_ALL,
                                     .move_sort_type = MOVE_SORT_EQUITY,
                                     .target_equity = EQUITY_MAX_VALUE};
  generate_moves(&move_gen_args);
  move_list_sort_moves(ranked_moves);
  const int number_of_moves = move_list_get_count(ranked_moves);
  int target_move_rank = -1;
  for (int move_idx = 0; move_idx < number_of_moves && target_move_rank < 0;
       move_idx++) {
    if (steer_moves_are_equal(move_list_get_move(ranked_moves, move_idx),
                              args->target_move)) {
      target_move_rank = move_idx;
    }
  }
  if (target_move_rank < 0) {
    rack->was_sampled = true;
    return;
  }
  rack->static_loss =
      equity_to_double(move_get_equity(move_list_get_move(ranked_moves, 0))) -
      equity_to_double(
          move_get_equity(move_list_get_move(ranked_moves, target_move_rank)));
  if (rack->static_loss > INFERENCE_STEER_LOSS_CLIP) {
    // The fit leaves this rack out (see steer_set_columns), so it needs no
    // rollouts.
    rack->was_sampled = true;
    return;
  }
  int number_of_plays = 0;
  int target_play_index = -1;
  for (int move_idx = 0;
       move_idx < number_of_moves && move_idx < INFERENCE_STEER_TOP_PLAYS;
       move_idx++) {
    if (move_idx == target_move_rank) {
      target_play_index = number_of_plays;
    }
    move_copy(&plays[number_of_plays],
              move_list_get_move(ranked_moves, move_idx));
    number_of_plays++;
  }
  const int number_of_top_plays = number_of_plays;
  if (target_play_index < 0) {
    target_play_index = number_of_plays;
    move_copy(&plays[number_of_plays],
              move_list_get_move(ranked_moves, target_move_rank));
    number_of_plays++;
  }
  double total_values[INFERENCE_STEER_MAX_PLAYS] = {0};
  for (int rollout_idx = 0; rollout_idx < args->num_rollouts; rollout_idx++) {
    if (steer_was_stopped(args) || steer_time_is_up(worker)) {
      return;
    }
    for (int play_idx = 0; play_idx < number_of_plays; play_idx++) {
      game_copy(rollout_game, rack_game);
      // Every play gets the same draws. The target does not know the other
      // player's rack, so it is drawn again.
      game_seed(rollout_game,
                args->seed + ((uint64_t)rack_index * UINT64_C(7919)) +
                    ((uint64_t)rollout_idx * UINT64_C(104729)) + 1);
      set_random_rack(rollout_game, 1 - target_index, NULL);
      play_move(&plays[play_idx], rollout_game, NULL);
      for (int ply = 0; ply < INFERENCE_STEER_PLIES && !game_over(rollout_game);
           ply++) {
        play_move(get_top_equity_move(rollout_game, best_move), rollout_game,
                  NULL);
      }
      total_values[play_idx] +=
          steer_get_rollout_value(rollout_game, target_index);
    }
  }
  double top_total_value = total_values[0];
  for (int play_idx = 1; play_idx < number_of_top_plays; play_idx++) {
    if (total_values[play_idx] > top_total_value) {
      top_total_value = total_values[play_idx];
    }
  }
  rack->sim_loss =
      fmax(0.0, (top_total_value - total_values[target_play_index]) /
                    (double)args->num_rollouts);
  rack->was_sampled = true;
  rack->is_usable = true;
}

static void *steer_worker(void *uncasted_worker) {
  const SteerWorker *worker = (const SteerWorker *)uncasted_worker;
  (void)gen_set_movegen_budget(worker->movegen_budget);
  Game *rack_game = game_duplicate(worker->base_game);
  Game *rollout_game = game_duplicate(worker->base_game);
  MoveList *ranked_moves = move_list_create(INFERENCE_STEER_MOVE_LIST_CAPACITY);
  MoveList *best_move = move_list_create(1);
  Move *plays = malloc_or_die(sizeof(Move) * INFERENCE_STEER_MAX_PLAYS);
  for (int rack_idx = worker->first_rack_index;
       rack_idx < worker->end_rack_index; rack_idx++) {
    worker->racks[rack_idx].was_sampled = false;
    worker->racks[rack_idx].is_usable = false;
    if (!steer_was_stopped(worker->args) && !steer_time_is_up(worker)) {
      steer_sample_rack(worker, rack_idx, rack_game, rollout_game, ranked_moves,
                        best_move, plays);
    }
  }
  free(plays);
  move_list_destroy(best_move);
  move_list_destroy(ranked_moves);
  game_destroy(rollout_game);
  game_destroy(rack_game);
  (void)gen_set_movegen_budget(NULL);
  return NULL;
}

// Solves matrix * solution = values in place, leaving the solution in values,
// for a symmetric positive definite matrix of dimension rows and columns, by
// Cholesky decomposition. Returns false if the matrix is not positive
// definite.
static bool steer_solve(double *matrix, double *values, int dimension) {
  const size_t dim = (size_t)dimension;
  for (size_t col = 0; col < dim; col++) {
    double diagonal = matrix[(col * dim) + col];
    for (size_t prior_col = 0; prior_col < col; prior_col++) {
      const double entry = matrix[(col * dim) + prior_col];
      diagonal -= entry * entry;
    }
    // Written so that a diagonal that is not a number fails too.
    if (!(diagonal > 0.0)) {
      return false;
    }
    diagonal = sqrt(diagonal);
    matrix[(col * dim) + col] = diagonal;
    for (size_t row = col + 1; row < dim; row++) {
      double entry = matrix[(row * dim) + col];
      for (size_t prior_col = 0; prior_col < col; prior_col++) {
        entry -=
            matrix[(row * dim) + prior_col] * matrix[(col * dim) + prior_col];
      }
      matrix[(row * dim) + col] = entry / diagonal;
    }
  }
  for (size_t row = 0; row < dim; row++) {
    double value = values[row];
    for (size_t prior_row = 0; prior_row < row; prior_row++) {
      value -= matrix[(row * dim) + prior_row] * values[prior_row];
    }
    values[row] = value / matrix[(row * dim) + row];
  }
  for (size_t row = dim; row-- > 0;) {
    double value = values[row];
    for (size_t later_row = row + 1; later_row < dim; later_row++) {
      value -= matrix[(later_row * dim) + row] * values[later_row];
    }
    values[row] = value / matrix[(row * dim) + row];
  }
  return true;
}

// The terms of the regression's columns: column 0 is the intercept, column 1
// the static loss, then one column for each tile, then one for each pair of
// tiles that enough racks kept, at pair_columns[first][second], which is -1
// for the other pairs.
typedef struct SteerColumns {
  int ld_size;
  int number_of_columns;
  int pair_columns[MAX_ALPHABET_SIZE][MAX_ALPHABET_SIZE];
} SteerColumns;

// Writes the nonzero terms of a rack's row. Returns how many there are.
static int steer_get_row(const SteerColumns *columns, const SteerRack *rack,
                         int *row_columns, double *row_values) {
  int number_of_terms = 0;
  row_columns[number_of_terms] = 0;
  row_values[number_of_terms] = 1;
  number_of_terms++;
  row_columns[number_of_terms] = 1;
  row_values[number_of_terms] = rack->static_loss;
  number_of_terms++;
  for (int first_ml = 0; first_ml < columns->ld_size; first_ml++) {
    const int first_count = rack_get_letter(&rack->leave, first_ml);
    if (first_count == 0) {
      continue;
    }
    row_columns[number_of_terms] = 2 + first_ml;
    row_values[number_of_terms] = first_count;
    number_of_terms++;
    for (int second_ml = first_ml; second_ml < columns->ld_size; second_ml++) {
      const bool has_pair = second_ml == first_ml
                                ? first_count > 1
                                : rack_get_letter(&rack->leave, second_ml) > 0;
      if (has_pair && columns->pair_columns[first_ml][second_ml] >= 0) {
        row_columns[number_of_terms] =
            columns->pair_columns[first_ml][second_ml];
        row_values[number_of_terms] = 1;
        number_of_terms++;
      }
    }
  }
  return number_of_terms;
}

// Leaves out the racks whose static loss is not modeled, and gives a column
// to each pair of tiles that enough of the others kept. Returns the number
// of racks left.
static int steer_set_columns(SteerRack *racks, int num_racks, int ld_size,
                             SteerColumns *columns) {
  int pair_racks[MAX_ALPHABET_SIZE][MAX_ALPHABET_SIZE];
  memset(pair_racks, 0, sizeof(pair_racks));
  int number_of_usable_racks = 0;
  for (int rack_idx = 0; rack_idx < num_racks; rack_idx++) {
    SteerRack *rack = &racks[rack_idx];
    rack->is_usable =
        rack->is_usable && rack->static_loss <= INFERENCE_STEER_LOSS_CLIP;
    if (!rack->is_usable) {
      continue;
    }
    number_of_usable_racks++;
    for (int first_ml = 0; first_ml < ld_size; first_ml++) {
      const int first_count = rack_get_letter(&rack->leave, first_ml);
      if (first_count == 0) {
        continue;
      }
      if (first_count > 1) {
        pair_racks[first_ml][first_ml]++;
      }
      for (int second_ml = first_ml + 1; second_ml < ld_size; second_ml++) {
        if (rack_get_letter(&rack->leave, second_ml) > 0) {
          pair_racks[first_ml][second_ml]++;
        }
      }
    }
  }
  columns->ld_size = ld_size;
  columns->number_of_columns = 2 + ld_size;
  for (int first_ml = 0; first_ml < ld_size; first_ml++) {
    for (int second_ml = 0; second_ml < ld_size; second_ml++) {
      columns->pair_columns[first_ml][second_ml] = -1;
      if (second_ml >= first_ml &&
          pair_racks[first_ml][second_ml] >= INFERENCE_STEER_MIN_PAIR_RACKS) {
        columns->pair_columns[first_ml][second_ml] = columns->number_of_columns;
        columns->number_of_columns++;
      }
    }
  }
  return number_of_usable_racks;
}

static double steer_get_penalty(const SteerColumns *columns, int column) {
  if (column == 0) {
    return INFERENCE_STEER_INTERCEPT_PENALTY;
  }
  if (column == 1) {
    return INFERENCE_STEER_SLOPE_PENALTY;
  }
  if (column < 2 + columns->ld_size) {
    return INFERENCE_STEER_LETTER_PENALTY;
  }
  return INFERENCE_STEER_PAIR_PENALTY;
}

// The ridge regression of the usable racks' simulated loss on their rows.
// Returns whether it could be solved.
static bool steer_fit_model(const SteerRack *racks, int num_racks,
                            const SteerColumns *columns,
                            InferenceLossModel *model) {
  const size_t dim = (size_t)columns->number_of_columns;
  double *matrix = calloc_or_die(dim * dim, sizeof(double));
  double *values = calloc_or_die(dim, sizeof(double));
  int row_columns[STEER_MAX_ROW_TERMS];
  double row_values[STEER_MAX_ROW_TERMS];
  for (int rack_idx = 0; rack_idx < num_racks; rack_idx++) {
    const SteerRack *rack = &racks[rack_idx];
    if (!rack->is_usable) {
      continue;
    }
    const double sim_loss = fmin(rack->sim_loss, INFERENCE_STEER_LOSS_CLIP);
    const int number_of_terms =
        steer_get_row(columns, rack, row_columns, row_values);
    for (int left_idx = 0; left_idx < number_of_terms; left_idx++) {
      values[row_columns[left_idx]] += row_values[left_idx] * sim_loss;
      for (int right_idx = 0; right_idx < number_of_terms; right_idx++) {
        matrix[((size_t)row_columns[left_idx] * dim) +
               (size_t)row_columns[right_idx]] +=
            row_values[left_idx] * row_values[right_idx];
      }
    }
  }
  for (int column = 0; column < columns->number_of_columns; column++) {
    matrix[((size_t)column * dim) + (size_t)column] +=
        steer_get_penalty(columns, column);
  }
  const bool was_solved =
      steer_solve(matrix, values, columns->number_of_columns);
  if (was_solved) {
    memset(model, 0, sizeof(*model));
    model->intercept = values[0];
    model->slope = values[1];
    model->clip = INFERENCE_STEER_LOSS_CLIP;
    for (int first_ml = 0; first_ml < columns->ld_size; first_ml++) {
      model->letter[first_ml] = values[2 + first_ml];
      for (int second_ml = first_ml; second_ml < columns->ld_size;
           second_ml++) {
        const int pair_column = columns->pair_columns[first_ml][second_ml];
        if (pair_column >= 0) {
          model->pair[first_ml][second_ml] = values[pair_column];
        }
      }
    }
  }
  free(values);
  free(matrix);
  return was_solved;
}

int inference_steer_fit(const InferenceSteerArgs *args,
                        InferenceLossModel *model) {
  const int ld_size = ld_get_size(game_get_ld(args->game));
  const int num_racks = args->num_racks;
  if (num_racks < INFERENCE_STEER_MIN_RACKS || args->num_rollouts <= 0 ||
      move_get_type(args->target_move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return 0;
  }
  // The position with only the other player's known tiles held, so that the
  // target's racks are drawn from every tile they might hold. It is played
  // without the pool shift, as is the inference whose static losses the model
  // reads. The exact leave values would also make the fit more than twice as
  // slow.
  Game *base_game = game_duplicate(args->game);
  for (int player_index = 0; player_index < 2; player_index++) {
    player_set_pool_shift(game_get_player(base_game, player_index), NULL, 0);
  }
  return_rack_to_bag(base_game, 0);
  return_rack_to_bag(base_game, 1);
  Rack target_fixed_tiles;
  rack_set_dist_size_and_reset(&target_fixed_tiles, ld_size);
  rack_union(&target_fixed_tiles, args->target_played_tiles);
  rack_union(&target_fixed_tiles, args->target_known_rack);
  if (rack_get_total_letters(&target_fixed_tiles) > (RACK_SIZE) ||
      !draw_rack_from_bag(base_game, 1 - args->target_index,
                          args->nontarget_known_rack) ||
      !rack_is_drawable(base_game, args->target_index, &target_fixed_tiles)) {
    game_destroy(base_game);
    return 0;
  }
  Timer timer;
  ctimer_start(&timer);

  const int num_workers = args->num_threads < 1 ? 1 : args->num_threads;
  SteerRack *racks = malloc_or_die(sizeof(SteerRack) * (size_t)num_racks);
  SteerWorker *workers =
      malloc_or_die(sizeof(SteerWorker) * (size_t)num_workers);
  for (int worker_idx = 0; worker_idx < num_workers; worker_idx++) {
    workers[worker_idx] = (SteerWorker){
        .args = args,
        .timer = &timer,
        .base_game = base_game,
        .target_fixed_tiles = &target_fixed_tiles,
        .first_rack_index =
            (int)(((int64_t)num_racks * worker_idx) / num_workers),
        .end_rack_index =
            (int)(((int64_t)num_racks * (worker_idx + 1)) / num_workers),
        .racks = racks,
        .movegen_budget = gen_get_movegen_budget(),
    };
    cpthread_create(&workers[worker_idx].cpthread_id, steer_worker,
                    &workers[worker_idx]);
  }
  for (int worker_idx = 0; worker_idx < num_workers; worker_idx++) {
    cpthread_join(workers[worker_idx].cpthread_id);
  }
  free(workers);
  game_destroy(base_game);

  // A fit that ran out of time is made on the racks it sampled when they are
  // at least half of the racks asked for. They are as random a sample as the
  // whole, as each rack's draws depend only on its index.
  int number_of_sampled_racks = 0;
  for (int rack_idx = 0; rack_idx < num_racks; rack_idx++) {
    if (racks[rack_idx].was_sampled) {
      number_of_sampled_racks++;
    }
  }
  int number_of_fitted_racks = 0;
  if (!steer_was_stopped(args) && number_of_sampled_racks * 2 >= num_racks) {
    SteerColumns columns;
    const int number_of_usable_racks =
        steer_set_columns(racks, num_racks, ld_size, &columns);
    if (number_of_usable_racks >= INFERENCE_STEER_MIN_RACKS &&
        steer_fit_model(racks, num_racks, &columns, model)) {
      number_of_fitted_racks = number_of_usable_racks;
    }
  }
  free(racks);
  return number_of_fitted_racks;
}
