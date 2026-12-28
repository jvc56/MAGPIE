#include "belief_observer_features.h"

#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bag.h"
#include "../ent/belief_net.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/observer_net.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../util/io_util.h"
#include "belief_features.h"
#include "gameplay.h"
#include "move_gen.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static_assert((int)OBSERVER_SQUARES == (int)BELIEF_SQUARES &&
                  (int)OBSERVER_TILES == (int)BELIEF_TILES &&
                  (int)OBSERVER_MOVE_TILES == (int)BELIEF_BOARD_DIM,
              "the two networks read the same board and tiles");
static_assert((int)BELIEF_OBSERVER_CF <= (int)BELIEF_MAX_CF,
              "the observer network's features fit the belief network's input");

enum {
  // Board values kept for each square: one for a play across, one for a play
  // down.
  OBSERVER_DIRS = 2,

  // The observer network's scalar inputs.
  OBSERVER_SCALAR_MOVER_SCORE = 0,
  OBSERVER_SCALAR_OTHER_SCORE = 1,
  OBSERVER_SCALAR_BAG = 2,
  OBSERVER_SCALAR_OTHER_RACK_SIZE = 3,
  OBSERVER_SCALAR_SCORELESS = 4,
  OBSERVER_SCALAR_TURN = 5,

  OBSERVER_INITIAL_MOVE_LIST_CAPACITY = 4096,
  OBSERVER_MAX_MOVE_LIST_CAPACITY = 1 << 20,
  OBSERVER_INITIAL_MOVE_CAPACITY = 16384,
};

static_assert(OBSERVER_SCALAR_TURN + 1 == OBSERVER_SCALARS,
              "the turn is the last scalar input");

struct BeliefObserverFeatures {
  // A copy of the position before the move. Both racks go back in the bag,
  // the observer's is drawn again, and the mover's is replaced by each
  // counterfactual rack. Created on first use.
  Game *game;
  MoveList *move_list;

  int num_positions;
  int num_renamed;
  int tiles[BELIEF_TILES];
  int first_moves[BELIEF_TILES + 1];
  int played_moves[BELIEF_TILES];

  uint8_t board_tiles[BELIEF_TILES * BELIEF_SQUARES];
  uint8_t board_is_blank[BELIEF_TILES * BELIEF_SQUARES];
  int32_t cross_sets[BELIEF_TILES * BELIEF_SQUARES * OBSERVER_DIRS];
  int32_t cross_scores[BELIEF_TILES * BELIEF_SQUARES * OBSERVER_DIRS];
  uint8_t anchors[BELIEF_TILES * BELIEF_SQUARES * OBSERVER_DIRS];
  uint8_t my_rack[BELIEF_TILES * BELIEF_TILES];
  uint8_t unseen_counts[BELIEF_TILES * BELIEF_TILES];
  int32_t scalars[BELIEF_TILES * OBSERVER_SCALARS];

  // The moves of every position, grown as needed.
  int num_moves;
  int move_capacity;
  int32_t *move_position;
  uint8_t *move_type;
  uint8_t *move_row;
  uint8_t *move_col;
  uint8_t *move_dir;
  uint8_t *move_tiles_length;
  uint8_t *move_tiles_played;
  uint8_t *move_tiles;
  uint8_t *move_tile_is_blank;
  int32_t *move_score;
  uint8_t *move_leave_counts;
  uint8_t *move_is_bingo;

  ObserverPositions positions;
  ObserverMoves moves;
};

static void
belief_observer_features_reserve_moves(BeliefObserverFeatures *features,
                                       int capacity) {
  if (capacity <= features->move_capacity) {
    return;
  }
  int new_capacity = features->move_capacity > 0
                         ? features->move_capacity
                         : OBSERVER_INITIAL_MOVE_CAPACITY;
  while (new_capacity < capacity) {
    new_capacity *= 2;
  }
  const size_t count = (size_t)new_capacity;
  features->move_position =
      realloc_or_die(features->move_position, sizeof(int32_t) * count);
  features->move_type = realloc_or_die(features->move_type, count);
  features->move_row = realloc_or_die(features->move_row, count);
  features->move_col = realloc_or_die(features->move_col, count);
  features->move_dir = realloc_or_die(features->move_dir, count);
  features->move_tiles_length =
      realloc_or_die(features->move_tiles_length, count);
  features->move_tiles_played =
      realloc_or_die(features->move_tiles_played, count);
  features->move_tiles =
      realloc_or_die(features->move_tiles, count * OBSERVER_MOVE_TILES);
  features->move_tile_is_blank =
      realloc_or_die(features->move_tile_is_blank, count * OBSERVER_MOVE_TILES);
  features->move_score =
      realloc_or_die(features->move_score, sizeof(int32_t) * count);
  features->move_leave_counts =
      realloc_or_die(features->move_leave_counts, count * BELIEF_TILES);
  features->move_is_bingo = realloc_or_die(features->move_is_bingo, count);
  features->move_capacity = new_capacity;
}

// Points the structs the observer network reads at the arrays.
static void
belief_observer_features_set_views(BeliefObserverFeatures *features) {
  features->positions = (ObserverPositions){
      .count = features->num_positions,
      .board_tiles = features->board_tiles,
      .board_is_blank = features->board_is_blank,
      .cross_sets = features->cross_sets,
      .cross_scores = features->cross_scores,
      .anchors = features->anchors,
      .my_rack = features->my_rack,
      .unseen_counts = features->unseen_counts,
      .scalars = features->scalars,
  };
  features->moves = (ObserverMoves){
      .count = features->num_moves,
      .position = features->move_position,
      .move_type = features->move_type,
      .row = features->move_row,
      .col = features->move_col,
      .dir = features->move_dir,
      .tiles_length = features->move_tiles_length,
      .tiles_played = features->move_tiles_played,
      .tiles = features->move_tiles,
      .tile_is_blank = features->move_tile_is_blank,
      .score = features->move_score,
      .leave_counts = features->move_leave_counts,
      .is_bingo = features->move_is_bingo,
  };
}

BeliefObserverFeatures *belief_observer_features_create(void) {
  BeliefObserverFeatures *features =
      calloc_or_die(1, sizeof(BeliefObserverFeatures));
  features->move_list = move_list_create(OBSERVER_INITIAL_MOVE_LIST_CAPACITY);
  belief_observer_features_reserve_moves(features,
                                         OBSERVER_INITIAL_MOVE_CAPACITY);
  belief_observer_features_set_views(features);
  return features;
}

void belief_observer_features_destroy(BeliefObserverFeatures *features) {
  if (!features) {
    return;
  }
  if (features->game) {
    game_destroy(features->game);
  }
  move_list_destroy(features->move_list);
  free(features->move_position);
  free(features->move_type);
  free(features->move_row);
  free(features->move_col);
  free(features->move_dir);
  free(features->move_tiles_length);
  free(features->move_tiles_played);
  free(features->move_tiles);
  free(features->move_tile_is_blank);
  free(features->move_score);
  free(features->move_leave_counts);
  free(features->move_is_bingo);
  free(features);
}

// Draws `count` tiles of one type from the bag to a rack. False when the bag
// does not have them.
static bool belief_observer_draw(Bag *bag, Rack *rack, int draw_index, int tile,
                                 int count) {
  for (int draw_idx = 0; draw_idx < count; draw_idx++) {
    if (!bag_draw_letter(bag, (MachineLetter)tile, draw_index)) {
      return false;
    }
    rack_add_letter(rack, (MachineLetter)tile);
  }
  return true;
}

// The board of the first position: the same for every rack.
static void belief_observer_fill_board(BeliefObserverFeatures *features,
                                       const Game *game, int mover_index) {
  const Board *board = game_get_board(game);
  const int cross_index = board_get_cross_set_index(
      game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG), mover_index);
  const uint64_t cross_set_mask = ((uint64_t)1 << BELIEF_TILES) - 1;
  for (int row = 0; row < BELIEF_BOARD_DIM; row++) {
    for (int col = 0; col < BELIEF_BOARD_DIM; col++) {
      const int square_idx = row * BELIEF_BOARD_DIM + col;
      const MachineLetter ml = board_get_letter(board, row, col);
      const bool occupied = ml != ALPHABET_EMPTY_SQUARE_MARKER;
      features->board_tiles[square_idx] =
          occupied ? get_unblanked_machine_letter(ml) : 0;
      features->board_is_blank[square_idx] =
          (occupied && get_is_blanked(ml)) ? 1 : 0;
      for (int dir = 0; dir < OBSERVER_DIRS; dir++) {
        const int dir_idx = square_idx * OBSERVER_DIRS + dir;
        features->cross_sets[dir_idx] =
            occupied ? 0
                     : (int32_t)(board_get_cross_set(board, row, col, dir,
                                                     cross_index) &
                                 cross_set_mask);
        features->cross_scores[dir_idx] =
            occupied ? 0
                     : equity_to_int(board_get_cross_score(board, row, col, dir,
                                                           cross_index));
        features->anchors[dir_idx] =
            board_get_anchor(board, row, col, dir) ? 1 : 0;
      }
    }
  }
}

// Generates every move of the player on turn: no order is needed, and no
// equity is read. The list grows until it holds them all, since a full list
// drops moves.
static void belief_observer_generate(BeliefObserverFeatures *features) {
  const MoveGenArgs gen_args = {
      .game = features->game,
      .move_list = features->move_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_SCORE,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .disable_pat = true,
  };
  bool complete = false;
  while (!complete) {
    generate_moves(&gen_args);
    const int capacity = move_list_get_capacity(features->move_list);
    complete = move_list_get_count(features->move_list) < capacity ||
               capacity >= OBSERVER_MAX_MOVE_LIST_CAPACITY;
    if (!complete) {
      move_list_resize(features->move_list, capacity * 2);
    }
  }
}

// Appends the generated moves of a position, whose mover holds `rack`.
static void belief_observer_append_moves(BeliefObserverFeatures *features,
                                         int position_idx, const Rack *rack) {
  const int num_generated = move_list_get_count(features->move_list);
  belief_observer_features_reserve_moves(features,
                                         features->num_moves + num_generated);
  for (int generated_idx = 0; generated_idx < num_generated; generated_idx++) {
    const Move *move = move_list_get_move(features->move_list, generated_idx);
    const int move_idx = features->num_moves + generated_idx;
    const game_event_t move_type = move_get_type(move);
    const bool is_placement = move_type == GAME_EVENT_TILE_PLACEMENT_MOVE;
    const bool is_exchange = move_type == GAME_EVENT_EXCHANGE;
    const int tiles_length = move_get_tiles_length(move);
    const int tiles_played = move_get_tiles_played(move);
    uint8_t *tiles =
        features->move_tiles + (size_t)move_idx * OBSERVER_MOVE_TILES;
    uint8_t *tile_is_blank =
        features->move_tile_is_blank + (size_t)move_idx * OBSERVER_MOVE_TILES;
    uint8_t *leave_counts =
        features->move_leave_counts + (size_t)move_idx * BELIEF_TILES;
    memset(tiles, 0, OBSERVER_MOVE_TILES);
    memset(tile_is_blank, 0, OBSERVER_MOVE_TILES);
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      leave_counts[tile] = (uint8_t)rack_get_letter(rack, tile);
    }

    features->move_position[move_idx] = position_idx;
    uint8_t observer_move_type = OBSERVER_MOVE_PASS;
    if (is_placement) {
      observer_move_type = OBSERVER_MOVE_PLACEMENT;
    } else if (is_exchange) {
      observer_move_type = OBSERVER_MOVE_EXCHANGE;
    }
    features->move_type[move_idx] = observer_move_type;
    features->move_row[move_idx] =
        is_placement ? (uint8_t)move_get_row_start(move) : 0;
    features->move_col[move_idx] =
        is_placement ? (uint8_t)move_get_col_start(move) : 0;
    features->move_dir[move_idx] =
        (is_placement && move_get_dir(move) == BOARD_VERTICAL_DIRECTION) ? 1
                                                                         : 0;
    features->move_tiles_length[move_idx] = (uint8_t)tiles_length;
    features->move_tiles_played[move_idx] = (uint8_t)tiles_played;
    features->move_score[move_idx] = equity_to_int(move_get_score(move));
    features->move_is_bingo[move_idx] =
        (is_placement && tiles_played == RACK_SIZE) ? 1 : 0;

    const int num_tiles =
        tiles_length < OBSERVER_MOVE_TILES ? tiles_length : OBSERVER_MOVE_TILES;
    if (is_placement) {
      for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
        const MachineLetter ml = move_get_tile(move, tile_idx);
        if (ml == PLAYED_THROUGH_MARKER) {
          continue;
        }
        const bool is_blank = get_is_blanked(ml);
        tiles[tile_idx] = get_unblanked_machine_letter(ml);
        tile_is_blank[tile_idx] = is_blank ? 1 : 0;
        leave_counts[is_blank ? BLANK_MACHINE_LETTER : ml]--;
      }
    } else if (is_exchange) {
      for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
        const MachineLetter ml = move_get_tile(move, tile_idx);
        tiles[tile_idx] = ml;
        tile_is_blank[tile_idx] = ml == BLANK_MACHINE_LETTER ? 1 : 0;
        leave_counts[ml]--;
      }
    }
  }
  features->num_moves += num_generated;
}

// The square and letter of a play of one tile.
static void belief_observer_single_tile(int row, int col, int dir,
                                        int tiles_length, const uint8_t *tiles,
                                        const uint8_t *tile_is_blank,
                                        int *square_idx, int *tile,
                                        int *is_blank) {
  *square_idx = -1;
  *tile = 0;
  *is_blank = 0;
  for (int tile_idx = 0;
       tile_idx < tiles_length && tile_idx < OBSERVER_MOVE_TILES; tile_idx++) {
    if (tiles[tile_idx] == 0) {
      continue;
    }
    *square_idx = (row + (dir ? tile_idx : 0)) * BELIEF_BOARD_DIM + col +
                  (dir ? 0 : tile_idx);
    *tile = tiles[tile_idx];
    *is_blank = tile_is_blank[tile_idx];
  }
}

// The index, counted from first_move, of the move played among the moves
// [first_move, num_moves), or -1. The move is the one with the same first
// square, direction, length, letters and blanks. A play of one tile that
// makes a word each way has two names; when the record's is not the move
// generator's, the move is the one that puts the same tile on the same
// square, and *renamed is set.
static int belief_observer_find_played(const BeliefObserverFeatures *features,
                                       const BeliefMove *played, int first_move,
                                       bool *renamed) {
  *renamed = false;
  const int tiles_length = played->tiles_length;
  if (tiles_length < 0 || tiles_length > OBSERVER_MOVE_TILES) {
    return -1;
  }
  for (int move_idx = first_move; move_idx < features->num_moves; move_idx++) {
    if (features->move_type[move_idx] == OBSERVER_MOVE_PLACEMENT &&
        features->move_row[move_idx] == played->row &&
        features->move_col[move_idx] == played->col &&
        features->move_dir[move_idx] == played->dir &&
        features->move_tiles_length[move_idx] == tiles_length &&
        memcmp(features->move_tiles + (size_t)move_idx * OBSERVER_MOVE_TILES,
               played->tiles, (size_t)tiles_length) == 0 &&
        memcmp(features->move_tile_is_blank +
                   (size_t)move_idx * OBSERVER_MOVE_TILES,
               played->tile_is_blank, (size_t)tiles_length) == 0) {
      return move_idx - first_move;
    }
  }
  if (played->tiles_played != 1) {
    return -1;
  }
  int played_square;
  int played_tile;
  int played_is_blank;
  belief_observer_single_tile(
      played->row, played->col, played->dir, tiles_length, played->tiles,
      played->tile_is_blank, &played_square, &played_tile, &played_is_blank);
  for (int move_idx = first_move; move_idx < features->num_moves; move_idx++) {
    if (features->move_type[move_idx] != OBSERVER_MOVE_PLACEMENT ||
        features->move_tiles_played[move_idx] != 1) {
      continue;
    }
    int square_idx;
    int tile;
    int is_blank;
    belief_observer_single_tile(
        features->move_row[move_idx], features->move_col[move_idx],
        features->move_dir[move_idx], features->move_tiles_length[move_idx],
        features->move_tiles + (size_t)move_idx * OBSERVER_MOVE_TILES,
        features->move_tile_is_blank + (size_t)move_idx * OBSERVER_MOVE_TILES,
        &square_idx, &tile, &is_blank);
    if (square_idx == played_square && tile == played_tile &&
        is_blank == played_is_blank) {
      *renamed = true;
      return move_idx - first_move;
    }
  }
  return -1;
}

int belief_observer_features_build(BeliefObserverFeatures *features,
                                   const BeliefRecord *record,
                                   const Game *game_before,
                                   const BeliefNetInput *input) {
  features->num_positions = 0;
  features->num_moves = 0;
  features->num_renamed = 0;
  features->first_moves[0] = 0;
  belief_observer_features_set_views(features);
  const BeliefMove *last_move = &record->last_move;
  const int tiles_played = last_move->tiles_played;
  if (record->num_moves == 0 ||
      last_move->move_type != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      tiles_played <= 0 || tiles_played >= RACK_SIZE ||
      !belief_features_supports_game(game_before) ||
      game_get_player_on_turn_index(game_before) != last_move->player_index) {
    return 0;
  }
  if (features->game) {
    game_copy(features->game, game_before);
  } else {
    features->game = game_duplicate(game_before);
  }
  // cppcheck-suppress constVariablePointer ; the game is modified, its racks
  // and bag through getters that take a const Game
  Game *game = features->game;
  if (!board_get_cross_sets_valid(game_get_board(game))) {
    game_gen_all_cross_sets(game);
  }
  const int mover_index = last_move->player_index;
  const int observer_index = 1 - mover_index;
  const Player *mover = game_get_player(game, mover_index);
  const Player *observer = game_get_player(game, observer_index);
  Rack *mover_rack = player_get_rack(mover);
  Rack *observer_rack = player_get_rack(observer);
  Bag *bag = game_get_bag(game);
  const int mover_draw_index = game_get_player_draw_index(game, mover_index);
  const int observer_draw_index =
      game_get_player_draw_index(game, observer_index);

  // Whatever racks the game knows go back in the bag, which then holds every
  // tile that is not on the board. The observer's rack is drawn from it: the
  // observer has not moved since, so it is the rack of the input.
  return_rack_to_bag(game, mover_index);
  return_rack_to_bag(game, observer_index);
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    if (!belief_observer_draw(bag, observer_rack, observer_draw_index, tile,
                              input->my_rack[tile])) {
      return 0;
    }
  }

  belief_observer_fill_board(features, game, mover_index);
  const int mover_score = equity_to_int(player_get_score(mover));
  const int observer_score = equity_to_int(player_get_score(observer));
  const int observer_rack_size = (int)rack_get_total_letters(observer_rack);
  const int scoreless_turns = game_get_consecutive_scoreless_turns(game);
  // The moves made before this one.
  const int turn_number = record->num_moves - 1;

  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    if (input->unseen[tile] == 0) {
      continue;
    }
    const int position_idx = features->num_positions;
    return_rack_to_bag(game, mover_index);
    bool drawn =
        belief_observer_draw(bag, mover_rack, mover_draw_index, tile, 1);
    for (int placed_tile = 0; drawn && placed_tile < BELIEF_TILES;
         placed_tile++) {
      drawn = belief_observer_draw(bag, mover_rack, mover_draw_index,
                                   placed_tile, last_move->placed[placed_tile]);
    }
    if (!drawn) {
      features->num_positions = 0;
      features->num_moves = 0;
      features->num_renamed = 0;
      belief_observer_features_set_views(features);
      return 0;
    }

    if (position_idx > 0) {
      memcpy(features->board_tiles + (size_t)position_idx * BELIEF_SQUARES,
             features->board_tiles, BELIEF_SQUARES);
      memcpy(features->board_is_blank + (size_t)position_idx * BELIEF_SQUARES,
             features->board_is_blank, BELIEF_SQUARES);
      const size_t dir_count = (size_t)BELIEF_SQUARES * OBSERVER_DIRS;
      memcpy(features->cross_sets + position_idx * dir_count,
             features->cross_sets, sizeof(int32_t) * dir_count);
      memcpy(features->cross_scores + position_idx * dir_count,
             features->cross_scores, sizeof(int32_t) * dir_count);
      memcpy(features->anchors + position_idx * dir_count, features->anchors,
             dir_count);
    }
    uint8_t *my_rack = features->my_rack + (size_t)position_idx * BELIEF_TILES;
    uint8_t *unseen_counts =
        features->unseen_counts + (size_t)position_idx * BELIEF_TILES;
    for (int rack_tile = 0; rack_tile < BELIEF_TILES; rack_tile++) {
      my_rack[rack_tile] = (uint8_t)rack_get_letter(mover_rack, rack_tile);
      // What this mover cannot see: the bag and the observer's rack.
      unseen_counts[rack_tile] =
          (uint8_t)(bag_get_letter(bag, (MachineLetter)rack_tile) +
                    (int)rack_get_letter(observer_rack, rack_tile));
    }
    int32_t *scalars =
        features->scalars + (size_t)position_idx * OBSERVER_SCALARS;
    scalars[OBSERVER_SCALAR_MOVER_SCORE] = mover_score;
    scalars[OBSERVER_SCALAR_OTHER_SCORE] = observer_score;
    scalars[OBSERVER_SCALAR_BAG] = bag_get_letters(bag);
    scalars[OBSERVER_SCALAR_OTHER_RACK_SIZE] = observer_rack_size;
    scalars[OBSERVER_SCALAR_SCORELESS] = scoreless_turns;
    scalars[OBSERVER_SCALAR_TURN] = turn_number;

    belief_observer_generate(features);
    const int first_move = features->num_moves;
    belief_observer_append_moves(features, position_idx, mover_rack);
    bool renamed = false;
    features->tiles[position_idx] = tile;
    features->played_moves[position_idx] =
        belief_observer_find_played(features, last_move, first_move, &renamed);
    if (renamed) {
      features->num_renamed++;
    }
    features->num_positions++;
    features->first_moves[features->num_positions] = features->num_moves;
  }
  belief_observer_features_set_views(features);
  return features->num_positions;
}

const ObserverPositions *
belief_observer_features_get_positions(const BeliefObserverFeatures *features) {
  return &features->positions;
}

const ObserverMoves *
belief_observer_features_get_moves(const BeliefObserverFeatures *features) {
  return &features->moves;
}

int belief_observer_features_get_tile(const BeliefObserverFeatures *features,
                                      int position_idx) {
  return features->tiles[position_idx];
}

int belief_observer_features_get_first_move(
    const BeliefObserverFeatures *features, int position_idx) {
  return features->first_moves[position_idx];
}

int belief_observer_features_get_played_move(
    const BeliefObserverFeatures *features, int position_idx) {
  return features->played_moves[position_idx];
}

int belief_observer_features_get_num_renamed(
    const BeliefObserverFeatures *features) {
  return features->num_renamed;
}
