#include "belief_features.h"

#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bag.h"
#include "../ent/belief_net.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/if_only_board.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../util/io_util.h"
#include "move_gen.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static_assert(BELIEF_SQUARES == BELIEF_BOARD_DIM * BELIEF_BOARD_DIM,
              "the belief network's board is square");

enum {
  // The network's move types, in the order of its one-hot inputs.
  BELIEF_MOVE_TYPE_PLACEMENT = 0,
  BELIEF_MOVE_TYPE_EXCHANGE = 1,
  BELIEF_MOVE_TYPE_PASS = 2,
  BELIEF_NUM_MOVE_TYPES = 3,

  // The scalar inputs.
  BELIEF_SCALAR_BAG = 0,
  BELIEF_SCALAR_RACK_SIZE = 1,
  BELIEF_SCALAR_KEPT = 2,
  BELIEF_SCALAR_EXCHANGED = 3,
  BELIEF_SCALAR_SPREAD = 4,
  BELIEF_SCALAR_TURN = 5,
  BELIEF_SCALAR_SCORELESS = 6,
  BELIEF_SCALAR_MOVE_TYPE = 7,
  BELIEF_SCALAR_SCORE = 10,
  BELIEF_SCALAR_BAG_STAGE = 11,

  // The inputs of one move of a player's history.
  BELIEF_HIST_MOVE_TYPE = 0,
  BELIEF_HIST_TILES_PLAYED = 3,
  BELIEF_HIST_KEPT = 4,
  BELIEF_HIST_SCORE = 5,
  BELIEF_HIST_BAG = 6,
  BELIEF_HIST_SPREAD = 7,
  BELIEF_HIST_VALID = 8,
  BELIEF_HIST_PLACED = 9,

  // The counterfactual features.
  BELIEF_CF_SCORE_GAIN = 0,
  BELIEF_CF_EXTRA_TILES = 1,
  BELIEF_CF_HIGHER_PLAYS = 2,
  BELIEF_CF_MISSED_BINGO = 3,

  // The scales the network was trained with.
  BELIEF_RACK_SCALE = 7,
  BELIEF_BAG_SCALE = 86,
  BELIEF_SCORE_SCALE = 50,
  BELIEF_SPREAD_SCALE = 100,
  BELIEF_TURN_SCALE = 40,
  BELIEF_SCORELESS_SCALE = 6,
  BELIEF_HIGHER_PLAYS_SCALE = 5,
  BELIEF_LATE_BAG = 7,
  BELIEF_MIDDLE_BAG = 20,

  BELIEF_INITIAL_MOVE_LIST_CAPACITY = 4096,
};

static_assert(BELIEF_HIST_PLACED + BELIEF_TILES == BELIEF_HIST_FEATS,
              "a history row ends with the tiles placed");
static_assert(BELIEF_SCALAR_BAG_STAGE + 1 == BELIEF_SCALARS,
              "the bag stage is the last scalar input");
static_assert((int)BELIEF_MOVEGEN_CF <= (int)BELIEF_MAX_CF,
              "the move generation features fit the network's input");

struct BeliefFeatures {
  // A copy of the position before the move, whose mover's rack is replaced by
  // each counterfactual rack. Created on first use.
  Game *game;
  MoveList *move_list;
};

BeliefFeatures *belief_features_create(void) {
  BeliefFeatures *features = malloc_or_die(sizeof(BeliefFeatures));
  features->game = NULL;
  features->move_list =
      move_list_create_small(BELIEF_INITIAL_MOVE_LIST_CAPACITY);
  return features;
}

void belief_features_destroy(BeliefFeatures *features) {
  if (!features) {
    return;
  }
  if (features->game) {
    game_destroy(features->game);
  }
  small_move_list_destroy(features->move_list);
  free(features);
}

bool belief_features_supports_game(const Game *game) {
  return BOARD_DIM == BELIEF_BOARD_DIM && RACK_SIZE == BELIEF_MAX_KEEP &&
         ld_get_size(game_get_ld(game)) == BELIEF_TILES;
}

// The network's inputs are single precision values of double precision
// arithmetic, as the Python that trained it computed them.
static float belief_ratio(int value, int scale) {
  return (float)((double)value / (double)scale);
}

static float belief_clipped_ratio(int value, int scale, double low,
                                  double high) {
  double ratio = (double)value / (double)scale;
  if (ratio < low) {
    ratio = low;
  }
  if (ratio > high) {
    ratio = high;
  }
  return (float)ratio;
}

static float belief_score_input(int score) {
  return belief_clipped_ratio(score, BELIEF_SCORE_SCALE, -1.0, 4.0);
}

static float belief_spread_input(int spread) {
  return belief_clipped_ratio(spread, BELIEF_SPREAD_SCALE, -3.0, 3.0);
}

// Returns -1 for an event that is not a move.
static int belief_move_type_index(game_event_t move_type) {
  switch (move_type) {
  case GAME_EVENT_TILE_PLACEMENT_MOVE:
    return BELIEF_MOVE_TYPE_PLACEMENT;
  case GAME_EVENT_EXCHANGE:
    return BELIEF_MOVE_TYPE_EXCHANGE;
  case GAME_EVENT_PASS:
    return BELIEF_MOVE_TYPE_PASS;
  default:
    return -1;
  }
}

static int belief_player_spread(const Game *game, int player_index) {
  return equity_to_int(player_get_score(game_get_player(game, player_index))) -
         equity_to_int(
             player_get_score(game_get_player(game, 1 - player_index)));
}

void belief_record_reset(BeliefRecord *record, const Game *game) {
  memset(record, 0, sizeof(*record));
  int rack_sizes[2];
  int tiles_off_board = bag_get_letters(game_get_bag(game));
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    rack_sizes[player_idx] = (int)rack_get_total_letters(
        player_get_rack(game_get_player(game, player_idx)));
    tiles_off_board += rack_sizes[player_idx];
  }
  if (tiles_off_board >= 2 * RACK_SIZE) {
    // The game's bag also holds the tiles of a rack it does not know.
    rack_sizes[0] = RACK_SIZE;
    rack_sizes[1] = RACK_SIZE;
  }
  record->rack_sizes[0] = rack_sizes[0];
  record->rack_sizes[1] = rack_sizes[1];
  record->bag_size = tiles_off_board - rack_sizes[0] - rack_sizes[1];
}

static void belief_record_push_history(BeliefRecord *record,
                                       const BeliefMove *belief_move,
                                       int move_type_idx, int spread_before) {
  float (*rows)[BELIEF_HIST_FEATS] = record->history[belief_move->player_index];
  for (int row_idx = BELIEF_MAX_HIST - 1; row_idx > 0; row_idx--) {
    memcpy(rows[row_idx], rows[row_idx - 1], sizeof(rows[row_idx]));
  }
  float *row = rows[0];
  memset(row, 0, sizeof(rows[0]));
  row[BELIEF_HIST_MOVE_TYPE + move_type_idx] = 1.0F;
  row[BELIEF_HIST_TILES_PLAYED] =
      belief_ratio(belief_move->tiles_played, BELIEF_RACK_SCALE);
  row[BELIEF_HIST_KEPT] =
      belief_ratio(belief_move->num_kept, BELIEF_RACK_SCALE);
  row[BELIEF_HIST_SCORE] = belief_score_input(belief_move->score);
  row[BELIEF_HIST_BAG] =
      belief_ratio(belief_move->bag_before, BELIEF_BAG_SCALE);
  row[BELIEF_HIST_SPREAD] = belief_spread_input(spread_before);
  row[BELIEF_HIST_VALID] = 1.0F;
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    row[BELIEF_HIST_PLACED + tile] =
        belief_ratio(belief_move->placed[tile], BELIEF_RACK_SCALE);
  }
}

void belief_record_add_move(BeliefRecord *record, const Game *game,
                            const Move *move) {
  const int move_type_idx = belief_move_type_index(move_get_type(move));
  if (move_type_idx < 0) {
    return;
  }
  const int player_index = game_get_player_on_turn_index(game);
  const int rack_size = record->rack_sizes[player_index];
  BeliefMove *belief_move = &record->last_move;
  memset(belief_move, 0, sizeof(*belief_move));
  belief_move->player_index = player_index;
  belief_move->move_type = move_get_type(move);
  belief_move->score = equity_to_int(move_get_score(move));
  belief_move->bag_before = record->bag_size;
  belief_move->num_kept = rack_size;
  if (move_type_idx == BELIEF_MOVE_TYPE_PLACEMENT) {
    const bool vertical = move_get_dir(move) == BOARD_VERTICAL_DIRECTION;
    const int tiles_length = move_get_tiles_length(move);
    belief_move->row = move_get_row_start(move);
    belief_move->col = move_get_col_start(move);
    belief_move->dir = vertical ? 1 : 0;
    belief_move->tiles_length = tiles_length;
    for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
      const MachineLetter ml = move_get_tile(move, tile_idx);
      if (ml == PLAYED_THROUGH_MARKER) {
        continue;
      }
      if (tile_idx < BELIEF_BOARD_DIM) {
        belief_move->tiles[tile_idx] = get_unblanked_machine_letter(ml);
        belief_move->tile_is_blank[tile_idx] = get_is_blanked(ml) ? 1 : 0;
      }
      belief_move->tiles_played++;
      const MachineLetter rack_ml = move_unflip_tile(move, tile_idx, ml);
      const int tile = get_is_blanked(rack_ml) ? BLANK_MACHINE_LETTER : rack_ml;
      if (tile < BELIEF_TILES) {
        belief_move->placed[tile]++;
      }
      const int row = move_get_row_start(move) + (vertical ? tile_idx : 0);
      const int col = move_get_col_start(move) + (vertical ? 0 : tile_idx);
      if (row < BELIEF_BOARD_DIM && col < BELIEF_BOARD_DIM) {
        belief_move->squares[row * BELIEF_BOARD_DIM + col] = 1;
      }
    }
    belief_move->num_kept = rack_size - belief_move->tiles_played;
    const int tiles_drawn = belief_move->tiles_played < record->bag_size
                                ? belief_move->tiles_played
                                : record->bag_size;
    record->bag_size -= tiles_drawn;
    record->rack_sizes[player_index] =
        rack_size - belief_move->tiles_played + tiles_drawn;
  } else if (move_type_idx == BELIEF_MOVE_TYPE_EXCHANGE) {
    // As many tiles are drawn as are thrown in, so nothing else changes.
    belief_move->tiles_played = move_get_tiles_played(move);
    belief_move->num_exchanged = belief_move->tiles_played;
    belief_move->num_kept = rack_size - belief_move->tiles_played;
  }
  if (belief_move->num_kept < 0) {
    belief_move->num_kept = 0;
  }
  belief_record_push_history(record, belief_move, move_type_idx,
                             belief_player_spread(game, player_index));
  record->num_moves++;
}

bool belief_features_fill_position(const BeliefRecord *record,
                                   const Game *game_after, int hist_len,
                                   BeliefNetInput *input) {
  memset(input, 0, sizeof(*input));
  if (record->num_moves == 0 || !belief_features_supports_game(game_after)) {
    return false;
  }
  const BeliefMove *last_move = &record->last_move;
  const int mover_index = last_move->player_index;
  const int observer_index = game_get_player_on_turn_index(game_after);
  if (observer_index == mover_index) {
    return false;
  }

  const LetterDistribution *ld = game_get_ld(game_after);
  const Board *board = game_get_board(game_after);
  const Rack *observer_rack =
      player_get_rack(game_get_player(game_after, observer_index));
  int unseen[BELIEF_TILES];
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    const int on_rack = (int)rack_get_letter(observer_rack, tile);
    input->my_rack[tile] = (uint8_t)on_rack;
    unseen[tile] = ld_get_dist(ld, tile) - on_rack;
  }
  for (int row = 0; row < BELIEF_BOARD_DIM; row++) {
    for (int col = 0; col < BELIEF_BOARD_DIM; col++) {
      const MachineLetter ml = board_get_letter(board, row, col);
      if (ml == ALPHABET_EMPTY_SQUARE_MARKER) {
        continue;
      }
      const MachineLetter tile_ml = board_get_tile_letter(board, row, col);
      const int square_idx = row * BELIEF_BOARD_DIM + col;
      const bool is_blank = get_is_blanked(ml);
      input->board_tiles[square_idx] = get_unblanked_machine_letter(ml);
      input->board_is_blank[square_idx] = is_blank ? 1 : 0;
      unseen[get_is_blanked(tile_ml) ? BLANK_MACHINE_LETTER
                                     : get_unblanked_machine_letter(tile_ml)]--;
    }
  }
  memcpy(input->last_placed, last_move->squares, sizeof(input->last_placed));

  // The unseen tiles are the bag and the mover's rack.
  const int bag_size = record->bag_size;
  const int mover_rack_size = record->rack_sizes[mover_index];
  int num_unseen = 0;
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    if (unseen[tile] < 0) {
      return false;
    }
    input->unseen[tile] = (uint8_t)unseen[tile];
    num_unseen += unseen[tile];
  }
  if (num_unseen != bag_size + mover_rack_size) {
    return false;
  }

  float *scalars = input->scalars;
  scalars[BELIEF_SCALAR_BAG] = belief_ratio(bag_size, BELIEF_BAG_SCALE);
  scalars[BELIEF_SCALAR_RACK_SIZE] =
      belief_ratio(mover_rack_size, BELIEF_RACK_SCALE);
  scalars[BELIEF_SCALAR_KEPT] =
      belief_ratio(last_move->num_kept, BELIEF_RACK_SCALE);
  scalars[BELIEF_SCALAR_EXCHANGED] =
      belief_ratio(last_move->num_exchanged, BELIEF_RACK_SCALE);
  scalars[BELIEF_SCALAR_SPREAD] =
      belief_spread_input(belief_player_spread(game_after, mover_index));
  scalars[BELIEF_SCALAR_TURN] =
      belief_ratio(record->num_moves < BELIEF_TURN_SCALE ? record->num_moves
                                                         : BELIEF_TURN_SCALE,
                   BELIEF_TURN_SCALE);
  scalars[BELIEF_SCALAR_SCORELESS] = belief_ratio(
      game_get_consecutive_scoreless_turns(game_after), BELIEF_SCORELESS_SCALE);
  scalars[BELIEF_SCALAR_MOVE_TYPE +
          belief_move_type_index(last_move->move_type)] = 1.0F;
  scalars[BELIEF_SCALAR_SCORE] = belief_score_input(last_move->score);
  if (bag_size <= BELIEF_LATE_BAG) {
    scalars[BELIEF_SCALAR_BAG_STAGE] = 1.0F;
  } else if (bag_size <= BELIEF_MIDDLE_BAG) {
    scalars[BELIEF_SCALAR_BAG_STAGE] = 0.5F;
  }

  if (hist_len > BELIEF_MAX_HIST) {
    hist_len = BELIEF_MAX_HIST;
  }
  if (hist_len > 0) {
    memcpy(input->hist, record->history[mover_index],
           sizeof(float) * (size_t)hist_len * BELIEF_HIST_FEATS);
  }

  const int num_hidden = last_move->num_kept + last_move->num_exchanged;
  return num_hidden > 0 && num_unseen >= num_hidden;
}

void belief_features_fill_counterfactuals(BeliefFeatures *features,
                                          const BeliefRecord *record,
                                          const Game *game_before, int cf_dim,
                                          BeliefNetInput *input) {
  memset(input->cf, 0, sizeof(input->cf));
  const BeliefMove *last_move = &record->last_move;
  const int tiles_played = last_move->tiles_played;
  if (record->num_moves == 0 || cf_dim <= 0 || cf_dim > BELIEF_MAX_CF ||
      last_move->move_type != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      tiles_played <= 0 || tiles_played >= RACK_SIZE ||
      !belief_features_supports_game(game_before) ||
      game_get_player_on_turn_index(game_before) != last_move->player_index) {
    return;
  }
  if (features->game) {
    game_copy(features->game, game_before);
  } else {
    features->game = game_duplicate(game_before);
  }
  Rack *rack =
      player_get_rack(game_get_player(features->game, last_move->player_index));
  // Every placement, in no order and without equities: only scores and
  // lengths are read.
  const MoveGenArgs gen_args = {
      .game = features->game,
      .move_list = features->move_list,
      .move_record_type = MOVE_RECORD_ALL_SMALL,
      .move_sort_type = MOVE_SORT_SCORE,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    if (input->unseen[tile] == 0) {
      continue;
    }
    rack_reset(rack);
    for (int placed_tile = 0; placed_tile < BELIEF_TILES; placed_tile++) {
      rack_add_letters(rack, placed_tile, last_move->placed[placed_tile]);
    }
    rack_add_letter(rack, tile);
    generate_moves(&gen_args);

    const int num_moves = move_list_get_count(features->move_list);
    int num_placements = 0;
    int max_score = 0;
    int max_tiles_played = 0;
    int num_higher = 0;
    for (int move_idx = 0; move_idx < num_moves; move_idx++) {
      const SmallMove *small_move = features->move_list->small_moves[move_idx];
      if (small_move_is_pass(small_move)) {
        continue;
      }
      const int score = small_move_get_score(small_move);
      const int play_tiles = small_move_get_tiles_played(small_move);
      if (num_placements == 0 || score > max_score) {
        max_score = score;
      }
      if (play_tiles > max_tiles_played) {
        max_tiles_played = play_tiles;
      }
      if (score > last_move->score) {
        num_higher++;
      }
      num_placements++;
    }
    if (num_placements == 0) {
      continue;
    }
    float tile_features[BELIEF_MOVEGEN_CF];
    tile_features[BELIEF_CF_SCORE_GAIN] = belief_clipped_ratio(
        max_score - last_move->score, BELIEF_SCORE_SCALE, -1.0, 3.0);
    tile_features[BELIEF_CF_EXTRA_TILES] = belief_clipped_ratio(
        max_tiles_played - tiles_played, BELIEF_RACK_SCALE, 0.0, 1.0);
    tile_features[BELIEF_CF_HIGHER_PLAYS] =
        (float)(log1p((double)num_higher) / (double)BELIEF_HIGHER_PLAYS_SCALE);
    tile_features[BELIEF_CF_MISSED_BINGO] =
        (tiles_played == RACK_SIZE - 1 && max_tiles_played == RACK_SIZE) ? 1.0F
                                                                         : 0.0F;
    for (int feature_idx = 0;
         feature_idx < BELIEF_MOVEGEN_CF && feature_idx < cf_dim;
         feature_idx++) {
      input->cf[tile * cf_dim + feature_idx] = tile_features[feature_idx];
    }
  }
}

bool belief_features_fill(BeliefFeatures *features, const BeliefRecord *record,
                          const Game *game_before, const Game *game_after,
                          int hist_len, int cf_dim, BeliefNetInput *input) {
  if (!belief_features_fill_position(record, game_after, hist_len, input)) {
    return false;
  }
  belief_features_fill_counterfactuals(features, record, game_before, cf_dim,
                                       input);
  return true;
}
