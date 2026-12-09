#include "eqnet_rerank.h"

#include "../def/board_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/bonus_square.h"
#include "../ent/eqnet.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/klv.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/move_undo.h"
#include "../ent/player.h"
#include "../ent/pool_shift.h"
#include "../ent/rack_value_table.h"
#include "../ent/rack.h"
#include "bingo_split.h"
#include "gameplay.h"
#include "move_gen.h"
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  RERANK_CONTEXT_INPUTS = 13,
  RERANK_WINDOW_INPUTS = 2 * EQNET_RERANK_BINGO_FEATURES + 1,
  // The second window set: nine columns as change and after, then two
  // playability-times-power terms.
  RERANK_WINDOW2_COLUMNS = 9,
  RERANK_WINDOW2_INPUTS = 2 * RERANK_WINDOW2_COLUMNS + 2,
  RERANK_MAX_CHECKED_SQUARES = 4,
  RERANK_SQUARES_PER_BOARD = BOARD_DIM * BOARD_DIM,
  // CSW24 machine letters.
  RERANK_LETTER_S = 19,
};

// The lane features the second window set reads, in its order.
static const int rerank_window2_columns[RERANK_WINDOW2_COLUMNS] = {
    6, 1, 9, 7, 3, 10, 8, 5, 11};
// The lane features a net with the first set's inputs reads, by window set.
static const int rerank_window_set_columns[3][EQNET_RERANK_BINGO_FEATURES] = {
    {0, 1, 2, 3, 4, 5}, {6, 1, 7, 3, 8, 5}, {6, 9, 7, 10, 8, 11}};

static inline int rerank_lowest_bit(uint64_t bits) {
#if defined(__has_builtin) && __has_builtin(__builtin_ctzll)
  return __builtin_ctzll(bits);
#else
  int index = 0;
  while (((bits >> index) & 1) == 0) {
    index++;
  }
  return index;
#endif
}

// How many of counts' tiles cross_set admits (a blank fits any square that
// admits some letter).
static inline int rerank_admitted(const EqRerankPosition *position,
                                  uint64_t cross_set, const int *counts,
                                  int total) {
  uint64_t letters = cross_set & position->letters_mask;
  if (letters == position->letters_mask) {
    return total;
  }
  if (letters == 0) {
    return 0;
  }
  int count = counts[BLANK_MACHINE_LETTER];
  while (letters != 0) {
    count += counts[rerank_lowest_bit(letters)];
    letters &= letters - 1;
  }
  return count;
}

// Whether distinct tiles of remaining can go on the squares with these
// cross sets, from square_idx on: each a letter the square admits, or a
// blank.
static bool rerank_fillable(const EqRerankPosition *position,
                            const uint64_t *cross_sets, int count,
                            int square_idx, int *remaining) {
  if (square_idx == count) {
    return true;
  }
  uint64_t letters = cross_sets[square_idx] & position->letters_mask;
  if (letters == 0) {
    return false;
  }
  if (remaining[BLANK_MACHINE_LETTER] > 0) {
    remaining[BLANK_MACHINE_LETTER]--;
    const bool ok = rerank_fillable(position, cross_sets, count,
                                    square_idx + 1, remaining);
    remaining[BLANK_MACHINE_LETTER]++;
    if (ok) {
      return true;
    }
  }
  while (letters != 0) {
    const int ml = rerank_lowest_bit(letters);
    letters &= letters - 1;
    if (remaining[ml] == 0) {
      continue;
    }
    remaining[ml]--;
    const bool ok = rerank_fillable(position, cross_sets, count,
                                    square_idx + 1, remaining);
    remaining[ml]++;
    if (ok) {
      return true;
    }
  }
  return false;
}

// The bingo-window features of one lane (see eqnet_bingo_features and
// eqnet_bingo_features2 in test/eqnet_features.c). squares are the lane's,
// in the board's squares for its direction; tiles has a bit for each square
// of the lane that holds a tile, and beside one for each that has a tile in
// a lane beside this one. The second six are filled only for a net that
// reads them.
static void rerank_lane_features(const EqRerankPosition *position,
                                 const Square *squares, uint32_t tiles,
                                 uint32_t beside, double *features) {
  memset(features, 0, EQNET_RERANK_LANE_FEATURES * sizeof(double));
  // An empty square with a tile across the lane.
  const uint32_t touching = beside & ~tiles;
  if (tiles == 0 && touching == 0) {
    return;
  }
  const bool window2 = position->window2;
  const int total = position->unseen_total;
  double shares[BOARD_DIM];
  int counts[BOARD_DIM];
  int word_mults[BOARD_DIM];
  // The empty squares whose share and multiplier are computed.
  uint32_t known = 0;
  bool lane_has_window = false;
  bool lane_has_fillable = false;
  for (int length = RACK_SIZE; length <= RACK_SIZE + 1; length++) {
    const uint32_t span = ((uint32_t)1 << length) - 1;
    for (int start = 0; start + length <= BOARD_DIM; start++) {
      const uint32_t window_tiles = (tiles >> start) & span;
      if (length == RACK_SIZE) {
        if (window_tiles != 0 || ((touching >> start) & span) == 0) {
          continue;
        }
      } else if (window_tiles == 0 ||
                 (window_tiles & (window_tiles - 1)) != 0) {
        // Not exactly one tile.
        continue;
      }
      if (start > 0 && ((tiles >> (start - 1)) & 1) != 0) {
        continue;
      }
      const int end = start + length;
      if (end < BOARD_DIM && ((tiles >> end) & 1) != 0) {
        continue;
      }
      double playability = 1;
      double by_rack = 1;
      int word_mult = 1;
      uint64_t constrained[RACK_SIZE];
      int num_constrained = 0;
      for (int pos = start; pos < end; pos++) {
        const uint32_t bit = (uint32_t)1 << pos;
        if ((tiles & bit) != 0) {
          continue;
        }
        if ((known & bit) == 0) {
          known |= bit;
          counts[pos] =
              total == 0 ? 0
                         : rerank_admitted(position, squares[pos].cross_set,
                                           position->unseen, total);
          shares[pos] = counts[pos] == total && total > 0
                            ? 1.0
                            : (total == 0 ? 0
                                          : (double)counts[pos] / (double)total);
          word_mults[pos] =
              bonus_square_get_word_multiplier(squares[pos].bonus_square);
        }
        playability *= shares[pos];
        word_mult *= word_mults[pos];
        if (window2 && shares[pos] < 1) {
          by_rack *= position->rack_holds[counts[pos]];
          constrained[num_constrained++] = squares[pos].cross_set;
        }
      }
      lane_has_window = true;
      if (length == RACK_SIZE) {
        features[0] += 1;
        features[1] += playability;
      } else {
        features[2] += 1;
        features[3] += playability;
      }
      features[5] += playability * word_mult;
      if (!window2 || total < RACK_SIZE || playability <= 0) {
        continue;
      }
      if (num_constrained >= 2 &&
          num_constrained <= RERANK_MAX_CHECKED_SQUARES) {
        int remaining[MAX_ALPHABET_SIZE];
        memcpy(remaining, position->unseen,
               sizeof(int) * (size_t)ld_get_size(position->ld));
        if (!rerank_fillable(position, constrained, num_constrained, 0,
                             remaining)) {
          continue;
        }
      }
      lane_has_fillable = true;
      features[length == RACK_SIZE ? 6 : 7] += 1;
      features[length == RACK_SIZE ? 9 : 10] += by_rack;
      features[11] += by_rack * word_mult;
    }
  }
  features[4] = lane_has_window ? 1 : 0;
  features[8] = lane_has_fillable ? 1 : 0;
}

// The tiles in the lanes beside lane.
static inline uint32_t rerank_beside(const uint16_t *lane_tiles, int lane) {
  return (uint32_t)(lane > 0 ? lane_tiles[lane - 1] : 0) |
         (uint32_t)(lane < BOARD_DIM - 1 ? lane_tiles[lane + 1] : 0);
}

static inline const Square *rerank_sub_board(const Board *board, int dir) {
  return board->squares +
         (ptrdiff_t)(dir ^ board->transposed) * RERANK_SQUARES_PER_BOARD;
}

void eqnet_rerank_position_load(EqRerankPosition *position, const Game *game,
                                bool hook_inputs) {
  eqnet_rerank_position_load_for(
      position, game,
      hook_inputs ? EQNET_RERANK_HOOK_INPUTS : EQNET_RERANK_WINDOW_INPUTS);
}

void eqnet_rerank_position_load_for(EqRerankPosition *position,
                                    const Game *game, int num_inputs) {
  eqnet_rerank_position_load_set(position, game, num_inputs,
                                 EQNET_RERANK_DEFAULT_WINDOW_SET);
}

void eqnet_rerank_position_set_power(EqRerankPosition *position,
                                     const float *weights, int count) {
  const int ld_size = ld_get_size(position->ld);
  double power = 0;
  for (int ml = 0; ml < ld_size && ml < count; ml++) {
    power += (double)position->unseen[ml] * (double)weights[ml];
  }
  position->power = power;
}

int eqnet_rerank_window_set(const EqNet *eqnet) {
  const char *path = eqnet_get_path(eqnet);
  const char *count_all = getenv("MAGPIE_RERANK_COUNT_ALL");
  if (count_all != NULL && count_all[0] != '\0' &&
      strstr(path, count_all) != NULL) {
    return 0;
  }
  const char *live = getenv("MAGPIE_RERANK_LIVE");
  if (live != NULL && live[0] != '\0' && strstr(path, live) != NULL) {
    return 1;
  }
  return EQNET_RERANK_DEFAULT_WINDOW_SET;
}

void eqnet_rerank_position_load_set(EqRerankPosition *position,
                                    const Game *game, int num_inputs,
                                    int window_set) {
  const bool hook_inputs = num_inputs != EQNET_RERANK_WINDOW_INPUTS;
  const LetterDistribution *ld = game_get_ld(game);
  const int ld_size = ld_get_size(ld);
  const int mover = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, mover);
  const Player *opponent = game_get_player(game, 1 - mover);
  const Bag *bag = game_get_bag(game);
  const Rack *opp_rack = player_get_rack(opponent);
  const Board *board = game_get_board(game);
  position->ld = ld;
  position->hook_inputs = hook_inputs;
  position->layout2 = num_inputs == EQNET_RERANK_HOOK2_INPUTS;
  position->power_input = num_inputs != EQNET_RERANK_SHIP_INPUTS;
  position->window2 = position->layout2 || window_set != 0;
  memcpy(position->columns, rerank_window_set_columns[window_set],
         sizeof(position->columns));
  position->unseen_total = 0;
  position->letters_mask = 0;
  for (int ml = 0; ml < ld_size; ml++) {
    const int held = bag_get_letter(bag, (MachineLetter)ml) +
                     rack_get_letter(opp_rack, (MachineLetter)ml);
    position->unseen[ml] = held;
    position->unseen_total += held;
    position->tile_scores[ml] =
        (double)ld_get_score(ld, (MachineLetter)ml) / 1000.0;
    if (ml != BLANK_MACHINE_LETTER) {
      position->letters_mask |= (uint64_t)1 << ml;
    }
  }
  position->tile_scores[BLANK_MACHINE_LETTER] = 0;
  position->unseen_vowels = 0;
  for (int ml = 0; ml < ld_size; ml++) {
    if (ld_get_is_vowel(ld, (MachineLetter)ml)) {
      position->unseen_vowels += position->unseen[ml];
    }
  }
  position->power = position->unseen[BLANK_MACHINE_LETTER] +
                    position->unseen[RERANK_LETTER_S];
  position->bag_tiles = bag_get_letters(bag);
  position->board_tiles = board_get_tiles_played(board);
  position->margin =
      (double)(player_get_score(player) - player_get_score(opponent)) / 1000.0;
  if (position->window2) {
    // The chance that a rack drawn from the unseen tiles holds at least one
    // of count of them.
    const int total = position->unseen_total;
    for (int count = 0; count <= total && count < EQNET_RERANK_MAX_UNSEEN;
         count++) {
      double miss = 1;
      for (int drawn = 0; drawn < RACK_SIZE && drawn < total; drawn++) {
        const int others = total - count - drawn;
        miss *= others > 0 ? (double)others / (double)(total - drawn) : 0;
      }
      position->rack_holds[count] = 1 - miss;
    }
  }
  memset(position->before, 0, sizeof(position->before));
  memset(position->lane_tiles, 0, sizeof(position->lane_tiles));
  const Square *rows = rerank_sub_board(board, 0);
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (rows[row * BOARD_DIM + col].letter != ALPHABET_EMPTY_SQUARE_MARKER) {
        position->lane_tiles[0][row] |= (uint16_t)(1 << col);
        position->lane_tiles[1][col] |= (uint16_t)(1 << row);
      }
    }
  }
  for (int dir = 0; dir < 2; dir++) {
    const Square *sub_board = rerank_sub_board(board, dir);
    for (int lane = 0; lane < BOARD_DIM; lane++) {
      double *features = position->lane_features[dir][lane];
      rerank_lane_features(position, sub_board + (ptrdiff_t)lane * BOARD_DIM,
                           position->lane_tiles[dir][lane],
                           rerank_beside(position->lane_tiles[dir], lane),
                           features);
      for (int idx = 0; idx < EQNET_RERANK_LANE_FEATURES; idx++) {
        position->before[idx] += features[idx];
      }
    }
  }
}

// The hook features of the move just played, from the squares its undo
// saved (see eqnet_hook_features in test/eqnet_features.c).
static void rerank_hook_features(const EqRerankPosition *position,
                                 const Board *board, const MoveUndo *undo,
                                 const int *leave, int leave_total,
                                 double *hook) {
  memset(hook, 0, EQNET_RERANK_HOOK_FEATURES * sizeof(double));
  for (int change_idx = 0; change_idx < undo->num_square_changes;
       change_idx++) {
    const SquareChange *change = &undo->square_changes[change_idx];
    // The first cross index's squares, in either direction.
    if (change->index >= 2 * RERANK_SQUARES_PER_BOARD) {
      continue;
    }
    const Square *square = &board->squares[change->index];
    if (square->letter != ALPHABET_EMPTY_SQUARE_MARKER) {
      continue;
    }
    const uint64_t before = change->old_value.cross_set;
    const uint64_t after = square->cross_set;
    if (before == after) {
      continue;
    }
    const int letter_mult =
        bonus_square_get_letter_multiplier(square->bonus_square);
    const int word_mult = bonus_square_get_word_multiplier(square->bonus_square);
    const bool premium = letter_mult > 1 || word_mult > 1;
    const int unseen_before = rerank_admitted(
        position, before, position->unseen, position->unseen_total);
    const double cross_score = (double)square->cross_score / 1000.0;
    int unseen_after = 0;
    int leave_after = 0;
    double unseen_score = 0;
    double best_unseen = -1;
    double best_leave = -1;
    uint64_t letters = after & position->letters_mask;
    if (letters != 0) {
      // A blank fits, and scores nothing.
      const double blank_word = cross_score * word_mult;
      const int unseen_blanks = position->unseen[BLANK_MACHINE_LETTER];
      const int leave_blanks = leave[BLANK_MACHINE_LETTER];
      unseen_after = unseen_blanks;
      leave_after = leave_blanks;
      if (unseen_blanks > 0) {
        best_unseen = blank_word;
      }
      if (leave_blanks > 0) {
        best_leave = blank_word;
      }
      hook[14] += unseen_blanks * blank_word;
      hook[17] += leave_blanks * blank_word;
    }
    while (letters != 0) {
      const int ml = rerank_lowest_bit(letters);
      letters &= letters - 1;
      const int unseen_held = position->unseen[ml];
      const int leave_held = leave[ml];
      if (unseen_held == 0 && leave_held == 0) {
        continue;
      }
      const double tile = position->tile_scores[ml];
      const double word = (cross_score + tile * letter_mult) * word_mult;
      unseen_after += unseen_held;
      leave_after += leave_held;
      unseen_score += unseen_held * tile;
      if (unseen_held > 0 && word > best_unseen) {
        best_unseen = word;
      }
      if (leave_held > 0 && word > best_leave) {
        best_leave = word;
      }
      hook[14] += unseen_held * word;
      hook[17] += leave_held * word;
    }
    hook[0] += 1;
    hook[1] += unseen_before;
    hook[2] += unseen_after;
    hook[3] += unseen_score;
    hook[4] += unseen_after * (letter_mult - 1);
    hook[5] += word_mult > 1 ? unseen_after : 0;
    hook[6] += unseen_before == 0 && unseen_after > 0;
    hook[7] += unseen_before > 0 && unseen_after == 0;
    hook[8] += leave_after;
    hook[9] += premium ? leave_after : 0;
    hook[10] += leave_after > 0 && unseen_after == 0;
    hook[11] += unseen_after > 0 && leave_after == 0;
    hook[12] += premium ? unseen_score * word_mult : 0;
    if (best_unseen >= 0) {
      hook[13] += best_unseen;
      hook[15] = best_unseen > hook[15] ? best_unseen : hook[15];
    }
    if (best_leave >= 0) {
      hook[16] = best_leave > hook[16] ? best_leave : hook[16];
    }
  }
  (void)leave_total;
}

void eqnet_rerank_move_inputs(const EqRerankPosition *position, Game *game,
                              const Move *move, MoveUndo *undo, float *inputs) {
  const int mover = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, mover);
  const int move_type = move_get_type(move);
  // The leave: the rack less the tiles played or exchanged.
  Rack leave_rack;
  rack_copy(&leave_rack, player_get_rack(player));
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    const MachineLetter ml = move_get_tile(move, tile_idx);
    if (move_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      if (ml != PLAYED_THROUGH_MARKER) {
        rack_take_letter(&leave_rack,
                         get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml);
      }
    } else if (move_type == GAME_EVENT_EXCHANGE) {
      rack_take_letter(&leave_rack, ml);
    }
  }
  const int ld_size = ld_get_size(position->ld);
  int leave[MAX_ALPHABET_SIZE];
  for (int ml = 0; ml < ld_size; ml++) {
    leave[ml] = rack_get_letter(&leave_rack, (MachineLetter)ml);
  }
  int leave_vowels = 0;
  for (int ml = 0; ml < ld_size; ml++) {
    if (ld_get_is_vowel(position->ld, (MachineLetter)ml)) {
      leave_vowels += leave[ml];
    }
  }
  const int leave_total = rack_get_total_letters(&leave_rack);
  const double equity = (double)move_get_equity(move) / 1000.0;
  const double score = (double)move_get_score(move) / 1000.0;
  const double leave_value =
      (double)klv_get_leave_value(player_get_klv(player), &leave_rack) / 1000.0;
  const int tiles = move_get_tiles_played(move);
  const double unseen_total = position->unseen_total;
  inputs[0] = (float)score;
  inputs[1] = (float)tiles;
  inputs[2] = (float)leave_value;
  inputs[3] = (float)(equity - score - leave_value);
  inputs[4] = (float)position->bag_tiles;
  inputs[5] = (float)(position->bag_tiles - tiles);
  inputs[6] = (float)(position->margin + score);
  inputs[7] = (float)(position->board_tiles + tiles);
  inputs[8] = (float)leave_total;
  inputs[9] = (float)leave_vowels;
  inputs[10] = (float)leave[BLANK_MACHINE_LETTER];
  inputs[11] = (float)unseen_total;
  inputs[12] = (float)((double)position->unseen_vowels /
                       (unseen_total > 1 ? unseen_total : 1));
  float *window_inputs = inputs + RERANK_CONTEXT_INPUTS;
  float *hook_inputs =
      window_inputs +
      (position->layout2
           ? RERANK_WINDOW2_INPUTS
           : RERANK_WINDOW_INPUTS - (position->power_input ? 0 : 1));
  if (move_type != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    // The board does not change.
    if (position->layout2) {
      for (int idx = 0; idx < RERANK_WINDOW2_COLUMNS; idx++) {
        window_inputs[idx] = 0;
        window_inputs[RERANK_WINDOW2_COLUMNS + idx] =
            (float)position->before[rerank_window2_columns[idx]];
      }
      window_inputs[2 * RERANK_WINDOW2_COLUMNS] = 0;
      window_inputs[2 * RERANK_WINDOW2_COLUMNS + 1] = 0;
    } else {
      for (int idx = 0; idx < EQNET_RERANK_BINGO_FEATURES; idx++) {
        window_inputs[idx] = 0;
        window_inputs[EQNET_RERANK_BINGO_FEATURES + idx] =
            (float)position->before[position->columns[idx]];
      }
      if (position->power_input) {
        window_inputs[2 * EQNET_RERANK_BINGO_FEATURES] = 0;
      }
    }
    if (position->hook_inputs) {
      memset(hook_inputs, 0, sizeof(float) * EQNET_RERANK_HOOK_FEATURES);
    }
    return;
  }
  play_move_tiles_and_cross_sets(move, game, undo);
  const Board *board = game_get_board(game);
  // The tiles by lane after the move.
  uint16_t lane_tiles[2][BOARD_DIM];
  memcpy(lane_tiles, position->lane_tiles, sizeof(lane_tiles));
  const int move_dir = move_get_dir(move);
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    if (move_get_tile(move, tile_idx) == PLAYED_THROUGH_MARKER) {
      continue;
    }
    const int row =
        move_get_row_start(move) + (board_is_dir_vertical(move_dir) ? tile_idx : 0);
    const int col =
        move_get_col_start(move) + (board_is_dir_vertical(move_dir) ? 0 : tile_idx);
    lane_tiles[0][row] |= (uint16_t)(1 << col);
    lane_tiles[1][col] |= (uint16_t)(1 << row);
  }
  // The lanes whose features may have changed: those holding a square the
  // move changed, and those beside a square it put a tile on.
  uint32_t changed_lanes[2] = {0, 0};
  for (int change_idx = 0; change_idx < undo->num_square_changes;
       change_idx++) {
    const SquareChange *change = &undo->square_changes[change_idx];
    if (change->index >= 2 * RERANK_SQUARES_PER_BOARD) {
      continue;
    }
    const int dir = (change->index / RERANK_SQUARES_PER_BOARD) ^ board->transposed;
    const int lane = (change->index % RERANK_SQUARES_PER_BOARD) / BOARD_DIM;
    changed_lanes[dir] |= (uint32_t)1 << lane;
    if (change->old_value.letter != board->squares[change->index].letter) {
      if (lane > 0) {
        changed_lanes[dir] |= (uint32_t)1 << (lane - 1);
      }
      if (lane < BOARD_DIM - 1) {
        changed_lanes[dir] |= (uint32_t)1 << (lane + 1);
      }
    }
  }
  double change[EQNET_RERANK_LANE_FEATURES] = {0};
  for (int dir = 0; dir < 2; dir++) {
    const Square *sub_board = rerank_sub_board(board, dir);
    uint32_t lanes = changed_lanes[dir];
    while (lanes != 0) {
      const int lane = rerank_lowest_bit(lanes);
      lanes &= lanes - 1;
      double features[EQNET_RERANK_LANE_FEATURES];
      rerank_lane_features(position, sub_board + (ptrdiff_t)lane * BOARD_DIM,
                           lane_tiles[dir][lane],
                           rerank_beside(lane_tiles[dir], lane), features);
      const double *before = position->lane_features[dir][lane];
      for (int idx = 0; idx < EQNET_RERANK_LANE_FEATURES; idx++) {
        change[idx] += features[idx] - before[idx];
      }
    }
  }
  if (position->layout2) {
    for (int idx = 0; idx < RERANK_WINDOW2_COLUMNS; idx++) {
      const int column = rerank_window2_columns[idx];
      window_inputs[idx] = (float)change[column];
      window_inputs[RERANK_WINDOW2_COLUMNS + idx] =
          (float)(position->before[column] + change[column]);
    }
    window_inputs[2 * RERANK_WINDOW2_COLUMNS] =
        (float)((change[1] + change[3]) * position->power);
    window_inputs[2 * RERANK_WINDOW2_COLUMNS + 1] =
        (float)((change[9] + change[10]) * position->power);
  } else {
    for (int idx = 0; idx < EQNET_RERANK_BINGO_FEATURES; idx++) {
      const int column = position->columns[idx];
      window_inputs[idx] = (float)change[column];
      window_inputs[EQNET_RERANK_BINGO_FEATURES + idx] =
          (float)(position->before[column] + change[column]);
    }
    if (position->power_input) {
      window_inputs[2 * EQNET_RERANK_BINGO_FEATURES] =
          (float)((change[position->columns[1]] +
                   change[position->columns[3]]) *
                  position->power);
    }
  }
  if (position->hook_inputs) {
    double hook[EQNET_RERANK_HOOK_FEATURES];
    rerank_hook_features(position, board, undo, leave, leave_total, hook);
    for (int idx = 0; idx < EQNET_RERANK_HOOK_FEATURES; idx++) {
      hook_inputs[idx] = (float)log1p(hook[idx] > 0 ? hook[idx] : 0);
    }
  }
  unplay_move_tiles_and_cross_sets(game, undo);
}

// Scores the count moves of candidates and returns the index of the best
// by static equity plus the net's correction, the first of equals.
static int rerank_best_index(Game *game, const EqNet *eqnet,
                             const MoveList *candidates, int count,
                             MoveUndo *undo) {
  EqRerankPosition position;
  eqnet_rerank_position_load_set(&position, game, eqnet_get_num_inputs(eqnet),
                                 eqnet_rerank_window_set(eqnet));
  int num_power_weights;
  const float *power_weights =
      eqnet_get_power_weights(eqnet, &num_power_weights);
  if (power_weights != NULL) {
    eqnet_rerank_position_set_power(&position, power_weights,
                                    num_power_weights);
  }
  float inputs[EQNET_RERANK_MAX_INPUTS];
  int best_idx = 0;
  double best_value = 0;
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const Move *move = move_list_get_move(candidates, move_idx);
    eqnet_rerank_move_inputs(&position, game, move, undo, inputs);
    float win;
    const float spread = eqnet_rerank_eval_heads(eqnet, inputs, &win);
    const double value = eqnet_rerank_value(
        eqnet, (double)move_get_equity(move) / 1000.0, spread, win);
    if (move_idx == 0 || value > best_value) {
      best_value = value;
      best_idx = move_idx;
    }
  }
  return best_idx;
}

// The slower collection: a generation that records every move, or every
// move within window of the best (MAGPIE_RERANK_COLLECT=within, and whenever
// there is no window).
static const Move *rerank_top_move_recorded(Game *game, const EqNet *eqnet,
                                            Equity window, MoveList *move_list,
                                            MoveList *candidates,
                                            MoveUndo *undo) {
  const MoveGenArgs args = {
      .game = game,
      .move_list = candidates,
      .move_record_type = window > 0 ? MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST
                                     : MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = window,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&args);
  const int count = move_list_get_count(candidates);
  int static_idx = 0;
  for (int move_idx = 1; move_idx < count; move_idx++) {
    if (move_get_equity(move_list_get_move(candidates, move_idx)) >
        move_get_equity(move_list_get_move(candidates, static_idx))) {
      static_idx = move_idx;
    }
  }
  const int best_idx =
      count <= 1 ? 0 : rerank_best_index(game, eqnet, candidates, count, undo);
  if (best_idx != static_idx) {
    return move_list_get_move(candidates, best_idx);
  }
  // The net agrees with static: play the move a best-move generation
  // returns.
  return get_top_equity_move(game, move_list);
}

// Debugging (MAGPIE_RERANK_VERIFY): the tightened generation must collect
// the same best moves within window as the plain one.
static void rerank_verify(Game *game, const MoveGenArgs *args, Equity window) {
  const int capacity = move_list_get_capacity(args->rerank_move_list);
  MoveList *plain = move_list_create(capacity);
  MoveList *best = move_list_create(1);
  MoveGenArgs plain_args = *args;
  plain_args.rerank_move_list = plain;
  plain_args.move_list = best;
  plain_args.rerank_tighten = false;
  generate_moves(&plain_args);
  generate_moves(args);
  const Equity cutoff =
      move_get_equity(move_list_get_move(best, 0)) - window;
  for (int plain_idx = 0; plain_idx < move_list_get_count(plain);
       plain_idx++) {
    const Move *wanted = move_list_get_move(plain, plain_idx);
    if (move_get_equity(wanted) < cutoff) {
      continue;
    }
    bool found = false;
    for (int idx = 0; idx < move_list_get_count(args->rerank_move_list);
         idx++) {
      found = found || compare_moves(wanted,
                                     move_list_get_move(args->rerank_move_list,
                                                        idx),
                                     true) == -1;
    }
    if (!found) {
      printf("RERANKVERIFY missing equity %d score %d type %d tiles %d; plain "
             "has %d, tightened %d; best %d; tightened holds",
             (int)move_get_equity(wanted), (int)move_get_score(wanted),
             (int)move_get_type(wanted), move_get_tiles_played(wanted),
             move_list_get_count(plain),
             move_list_get_count(args->rerank_move_list),
             (int)move_get_equity(move_list_get_move(best, 0)));
      for (int idx = 0; idx < move_list_get_count(args->rerank_move_list);
           idx++) {
        const Move *held = move_list_get_move(args->rerank_move_list, idx);
        printf(" %d/%d/%d", (int)move_get_equity(held),
               (int)move_get_score(held), (int)move_get_type(held));
      }
      printf("; plain holds");
      for (int idx = 0; idx < move_list_get_count(plain); idx++) {
        const Move *held = move_list_get_move(plain, idx);
        printf(" %d/%d/%d", (int)move_get_equity(held),
               (int)move_get_score(held), (int)move_get_type(held));
      }
      printf("\n");
    }
  }
  move_list_destroy(plain);
  move_list_destroy(best);
}

const Move *eqnet_rerank_top_move(Game *game, const EqNet *eqnet,
                                  Equity window, MoveList *move_list,
                                  MoveList *candidates, MoveUndo *undo) {
  const char *collect = getenv("MAGPIE_RERANK_COLLECT");
  if (window <= 0 || (collect != NULL && strcmp(collect, "within") == 0)) {
    return rerank_top_move_recorded(game, eqnet, window, move_list, candidates,
                                    undo);
  }
  // A best-move generation whose prunes leave every move within window of
  // the best: it puts those it meets in candidates (see
  // MoveGenArgs.rerank_move_list).
  const MoveGenArgs args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_BEST,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .use_eqnet = true,
      .rerank_move_list = candidates,
      .rerank_tighten = getenv("MAGPIE_RERANK_NO_TIGHTEN") == NULL,
  };
  if (getenv("MAGPIE_RERANK_VERIFY") != NULL) {
    rerank_verify(game, &args, window);
  }
  generate_moves(&args);
  const Move *static_best = move_list_get_move(move_list, 0);
  // Keep the candidates within window of the final best; earlier ones were
  // taken against a lower best.
  const Equity cutoff = move_get_equity(static_best) - window;
  int count = move_list_get_count(candidates);
  int static_idx = -1;
  for (int move_idx = 0; move_idx < count;) {
    Move *move = move_list_get_move(candidates, move_idx);
    if (move_get_equity(move) < cutoff) {
      count--;
      move_copy(move, move_list_get_move(candidates, count));
      continue;
    }
    if (static_idx < 0 && compare_moves(move, static_best, true) == -1) {
      static_idx = move_idx;
    }
    move_idx++;
  }
  if (count <= 1 || static_idx < 0 ||
      getenv("MAGPIE_RERANK_SKIP_SCORE") != NULL) {
    return static_best;
  }
  const int best_idx = rerank_best_index(game, eqnet, candidates, count, undo);
  if (best_idx == static_idx) {
    return static_best;
  }
  return move_list_get_move(candidates, best_idx);
}

// Research (lab/bingo_window): when not negative, what eqnet_rerank_min_bag
// returns for both players.
static _Atomic int rerank_min_bag_override = -1;

void eqnet_rerank_set_min_bag_override(int min_bag) {
  atomic_store(&rerank_min_bag_override, min_bag);
}

int eqnet_rerank_min_bag(int player_index) {
  const int override_min_bag =
      atomic_load_explicit(&rerank_min_bag_override, memory_order_relaxed);
  if (override_min_bag >= 0) {
    return override_min_bag;
  }
  const char *text = getenv(player_index == 0 ? "MAGPIE_RERANK_MIN_BAG1"
                                              : "MAGPIE_RERANK_MIN_BAG2");
  return text == NULL || text[0] == '\0' ? (RACK_SIZE)
                                         : (int)strtol(text, NULL, 10);
}

const EqNet *eqnet_rerank_acting_net(const Game *game) {
  const Player *player =
      game_get_player(game, game_get_player_on_turn_index(game));
  const EqNet *eqnet = player_get_eqnet(player);
  if (eqnet == NULL || !eqnet_is_rerank_net(eqnet)) {
    return NULL;
  }
  const int bag = bag_get_letters(game_get_bag(game));
  if (bag <= eqnet_rerank_min_bag(player_get_index(player)) ||
      bag > player_get_eqnet_max_bag(player)) {
    return NULL;
  }
  return eqnet;
}

void eqnet_rerank_correction_load(EqRerankPosition *position, const Game *game,
                                  const EqNet *eqnet) {
  // As rerank_best_index loads it.
  eqnet_rerank_position_load_set(position, game, eqnet_get_num_inputs(eqnet),
                                 eqnet_rerank_window_set(eqnet));
  int num_power_weights;
  const float *power_weights =
      eqnet_get_power_weights(eqnet, &num_power_weights);
  if (power_weights != NULL) {
    eqnet_rerank_position_set_power(position, power_weights,
                                    num_power_weights);
  }
}

double eqnet_rerank_position_move_correction(const EqRerankPosition *position,
                                             Game *game, const EqNet *eqnet,
                                             const Move *move, MoveUndo *undo) {
  if (move_get_type(move) == GAME_EVENT_PASS) {
    return 0.0;
  }
  float inputs[EQNET_RERANK_MAX_INPUTS];
  eqnet_rerank_move_inputs(position, game, move, undo, inputs);
  float win;
  return (double)eqnet_rerank_eval_heads(eqnet, inputs, &win);
}

double eqnet_rerank_move_correction(Game *game, const EqNet *eqnet,
                                    const Move *move, MoveUndo *undo) {
  if (eqnet == NULL || eqnet_rerank_acting_net(game) != eqnet) {
    return 0.0;
  }
  EqRerankPosition position;
  eqnet_rerank_correction_load(&position, game, eqnet);
  return eqnet_rerank_position_move_correction(&position, game, eqnet, move,
                                               undo);
}

// Research (lab/eqnet): the bingo split (bingo_split.h).

double eqnet_rerank_split_board_weight(const Game *game) {
  EqRerankPosition position;
  eqnet_rerank_position_load_set(&position, game, EQNET_RERANK_SHIP_INPUTS, 0);
  return bingo_split_weight(position.before);
}

double eqnet_rerank_split_board_openness(const Game *game) {
  EqRerankPosition position;
  eqnet_rerank_position_load_set(&position, game, EQNET_RERANK_SHIP_INPUTS, 0);
  return bingo_split_openness_of(position.before[1], position.before[3],
                                 position.before[5], position.bag_tiles);
}

// Leave's exact value by table's full racks for the player on turn.
static double rerank_split_table_value(const Game *game,
                                       const PoolShiftTable *table,
                                       const Rack *leave) {
  const int mover = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, mover);
  const Bag *bag = game_get_bag(game);
  const Equity shift = pool_shift_get_leave_shift(
      table, player_get_klv(player), POOL_SHIFT_EXACT_WEIGHT_MILLI,
      game_get_ld(game), bag, player_get_rack(game_get_player(game, 1 - mover)),
      leave, rack_get_total_letters(player_get_rack(player)),
      bag_get_letters(bag));
  return (double)(shift + klv_get_leave_value(player_get_klv(player), leave)) /
         1000.0;
}

// The sensitivity form's addition to leave's value at an openness.
static double rerank_split_slope_term(const Game *game,
                                      const PoolShiftTable *table,
                                      double openness, const Rack *leave,
                                      const Rack *none) {
  PoolShiftTable slope_table = *table;
  slope_table.exact_values = bingo_split_get_slopes(openness > 0.0);
  return bingo_split_get_lambda() * openness *
         (rerank_split_table_value(game, &slope_table, leave) -
          rerank_split_table_value(game, &slope_table, none));
}

// What bingos add to leave's exact value for the player on turn.
static double rerank_split_added(const Game *game, const PoolShiftTable *table,
                                 const PoolShiftTable *no_bingo_table,
                                 const Rack *leave) {
  const int mover = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, mover);
  const Rack *opp_rack = player_get_rack(game_get_player(game, 1 - mover));
  const Bag *bag = game_get_bag(game);
  const int tiles_on_rack = rack_get_total_letters(player_get_rack(player));
  const Equity all = pool_shift_get_leave_shift(
      table, player_get_klv(player), POOL_SHIFT_EXACT_WEIGHT_MILLI,
      game_get_ld(game), bag, opp_rack, leave, tiles_on_rack,
      bag_get_letters(bag));
  const Equity no_bingo = pool_shift_get_leave_shift(
      no_bingo_table, player_get_klv(player), POOL_SHIFT_EXACT_WEIGHT_MILLI,
      game_get_ld(game), bag, opp_rack, leave, tiles_on_rack,
      bag_get_letters(bag));
  return (double)(all - no_bingo) / 1000.0;
}

const Move *eqnet_rerank_split_top_move(Game *game, Equity window,
                                        MoveList *move_list,
                                        MoveList *candidates, MoveUndo *undo) {
  const int mover = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, mover);
  const PoolShiftTable *table = player_get_pool_shift_table(player);
  const RackValueTable *no_bingo_values = bingo_split_get_no_bingo_values();
  const bool slopes = bingo_split_get_slopes(false) != NULL;
  if (table == NULL || (no_bingo_values == NULL && !slopes) ||
      player_get_pool_shift_weight(player) != POOL_SHIFT_EXACT_WEIGHT_MILLI) {
    return get_top_equity_move(game, move_list);
  }
  const MoveGenArgs args = {
      .game = game,
      .move_list = candidates,
      .move_record_type = MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = window,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&args);
  const int count = move_list_get_count(candidates);
  int static_idx = 0;
  for (int move_idx = 1; move_idx < count; move_idx++) {
    if (move_get_equity(move_list_get_move(candidates, move_idx)) >
        move_get_equity(move_list_get_move(candidates, static_idx))) {
      static_idx = move_idx;
    }
  }
  if (count <= 1) {
    return get_top_equity_move(game, move_list);
  }
  PoolShiftTable no_bingo_table = *table;
  no_bingo_table.exact_values = no_bingo_values;
  EqRerankPosition position;
  eqnet_rerank_position_load_set(&position, game, EQNET_RERANK_SHIP_INPUTS, 0);
  // The weight the generation valued the leaves with.
  const double base_weight =
      bingo_split_player_lags(mover) ? bingo_split_weight(position.before)
                                     : 1.0;
  Rack leave_rack;
  rack_set_dist_size_and_reset(&leave_rack, ld_get_size(position.ld));
  Rack none;
  rack_set_dist_size_and_reset(&none, ld_get_size(position.ld));
  const double base_openness = bingo_split_openness_of(
      position.before[1], position.before[3], position.before[5],
      position.bag_tiles);
  const double empty_added =
      slopes ? 0.0
             : rerank_split_added(game, table, &no_bingo_table, &leave_rack);
  float inputs[EQNET_RERANK_MAX_INPUTS];
  int best_idx = 0;
  double best_value = 0;
  const float *after = inputs + RERANK_CONTEXT_INPUTS +
                       EQNET_RERANK_BINGO_FEATURES;
  for (int move_idx = 0; move_idx < count; move_idx++) {
    const Move *move = move_list_get_move(candidates, move_idx);
    const int move_type = move_get_type(move);
    rack_copy(&leave_rack, player_get_rack(player));
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(move);
         tile_idx++) {
      const MachineLetter ml = move_get_tile(move, tile_idx);
      if (move_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
        if (ml != PLAYED_THROUGH_MARKER) {
          rack_take_letter(&leave_rack,
                           get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml);
        }
      } else if (move_type == GAME_EVENT_EXCHANGE) {
        rack_take_letter(&leave_rack, ml);
      }
    }
    eqnet_rerank_move_inputs(&position, game, move, undo, inputs);
    double value = (double)move_get_equity(move) / 1000.0;
    if (slopes) {
      // The bag as the generation saw it: the openness's trend is the
      // position's.
      const double openness = bingo_split_openness_of(
          after[1], after[3], after[5], position.bag_tiles);
      value += rerank_split_slope_term(game, table, openness, &leave_rack,
                                       &none);
      if (bingo_split_player_lags(mover)) {
        value -= rerank_split_slope_term(game, table, base_openness,
                                         &leave_rack, &none);
      }
    } else {
      const double weight =
          bingo_split_weight_of(after[1], after[3], after[5]);
      const double added =
          rerank_split_added(game, table, &no_bingo_table, &leave_rack);
      value += (weight - base_weight) * (added - empty_added);
    }
    if (move_idx == 0 || value > best_value) {
      best_value = value;
      best_idx = move_idx;
    }
  }
  if (best_idx != static_idx) {
    return move_list_get_move(candidates, best_idx);
  }
  return get_top_equity_move(game, move_list);
}
