#include "rerank.h"

#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/bonus_square.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/klv.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/move_undo.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/rerank_net.h"
#include "gameplay.h"
#include "move_gen.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum {
  RERANK_CONTEXT_INPUTS = 13,
  // The lane features as change and as value after the move, then the
  // change in the chances times the unseen tiles' power.
  RERANK_POWER_INPUT = 2 * RERANK_LANE_FEATURES,
  RERANK_WINDOW_INPUTS = RERANK_POWER_INPUT + 1,
  // A window with this many squares that do not admit every unseen tile, or
  // fewer, is checked for whether distinct unseen tiles can fill them.
  RERANK_MAX_CHECKED_SQUARES = 4,
  RERANK_SQUARES_PER_BOARD = BOARD_DIM * BOARD_DIM,
  // The lane features.
  RERANK_LANE_SEVENS = 0,
  RERANK_LANE_SEVENS_CHANCE = 1,
  RERANK_LANE_EIGHTS = 2,
  RERANK_LANE_EIGHTS_CHANCE = 3,
  RERANK_LANE_HAS_WINDOW = 4,
  RERANK_LANE_CHANCE_TIMES_WORD = 5,
  // The hook features.
  RERANK_HOOK_SQUARES = 0,
  RERANK_HOOK_UNSEEN_BEFORE = 1,
  RERANK_HOOK_UNSEEN_AFTER = 2,
  RERANK_HOOK_UNSEEN_TILE_POINTS = 3,
  RERANK_HOOK_UNSEEN_ON_LETTER_PREMIUM = 4,
  RERANK_HOOK_UNSEEN_ON_WORD_PREMIUM = 5,
  RERANK_HOOK_OPENED = 6,
  RERANK_HOOK_CLOSED = 7,
  RERANK_HOOK_LEAVE_AFTER = 8,
  RERANK_HOOK_LEAVE_ON_PREMIUM = 9,
  RERANK_HOOK_LEAVE_ONLY = 10,
  RERANK_HOOK_UNSEEN_ONLY = 11,
  RERANK_HOOK_UNSEEN_PREMIUM_POINTS = 12,
  RERANK_HOOK_BEST_UNSEEN_SUM = 13,
  RERANK_HOOK_UNSEEN_WORD_POINTS = 14,
  RERANK_HOOK_BEST_UNSEEN_MAX = 15,
  RERANK_HOOK_BEST_LEAVE_MAX = 16,
  RERANK_HOOK_LEAVE_WORD_POINTS = 17,
};

// A lane's tiles are kept as bits of a uint32_t, and the three groups of
// inputs make up the net's inputs.
static_assert(BOARD_DIM < 32 && RERANK_CONTEXT_INPUTS + RERANK_WINDOW_INPUTS +
                                        RERANK_HOOK_FEATURES ==
                                    RERANK_NUM_INPUTS,
              "a lane's squares must fit in 32 bits, and the inputs add up");

static inline int rerank_lowest_bit(uint64_t bits) {
#if defined(__has_builtin) && __has_builtin(__builtin_ctzll)
  return __builtin_ctzll(bits);
#else
  int bit_idx = 0;
  while (((bits >> bit_idx) & 1) == 0) {
    bit_idx++;
  }
  return bit_idx;
#endif
}

// How many of the unseen tiles cross_set admits. A blank fits any square
// that admits some letter.
static inline int rerank_admitted(const RerankPosition *position,
                                  uint64_t cross_set) {
  uint64_t letters = cross_set & position->letters_mask;
  if (letters == position->letters_mask) {
    return position->unseen_total;
  }
  if (letters == 0) {
    return 0;
  }
  int count = position->unseen[BLANK_MACHINE_LETTER];
  while (letters != 0) {
    count += position->unseen[rerank_lowest_bit(letters)];
    letters &= letters - 1;
  }
  return count;
}

// Whether distinct tiles of remaining can go on the squares with these cross
// sets, from square_idx on: each a letter the square admits, or a blank.
static bool rerank_fillable(const RerankPosition *position,
                            const uint64_t *cross_sets, int num_squares,
                            int square_idx, int *remaining) {
  if (square_idx == num_squares) {
    return true;
  }
  uint64_t letters = cross_sets[square_idx] & position->letters_mask;
  if (letters == 0) {
    return false;
  }
  if (remaining[BLANK_MACHINE_LETTER] > 0) {
    remaining[BLANK_MACHINE_LETTER]--;
    const bool filled = rerank_fillable(position, cross_sets, num_squares,
                                        square_idx + 1, remaining);
    remaining[BLANK_MACHINE_LETTER]++;
    if (filled) {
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
    const bool filled = rerank_fillable(position, cross_sets, num_squares,
                                        square_idx + 1, remaining);
    remaining[ml]++;
    if (filled) {
      return true;
    }
  }
  return false;
}

// The chance that a rack drawn from total unseen tiles holds at least one of
// count of them.
static double rerank_rack_holds_chance(int total, int count) {
  double miss = 1;
  for (int drawn = 0; drawn < (RACK_SIZE) && drawn < total; drawn++) {
    const int others = total - count - drawn;
    miss *= others > 0 ? (double)others / (double)(total - drawn) : 0;
  }
  return 1 - miss;
}

static inline double rerank_rack_holds(const RerankPosition *position,
                                       int count) {
  if (count < RERANK_RACK_HOLDS_TABLE_SIZE) {
    return position->rack_holds[count];
  }
  return rerank_rack_holds_chance(position->unseen_total, count);
}

// The features of one lane. squares are the lane's, in the board's squares
// for its direction; tiles has a bit for each square of the lane that holds
// a tile, and beside one for each that has a tile in a lane beside this one.
static void rerank_lane_features(const RerankPosition *position,
                                 const Square *squares, uint32_t tiles,
                                 uint32_t beside, double *features) {
  memset(features, 0, RERANK_LANE_FEATURES * sizeof(double));
  // The empty squares with a tile across the lane.
  const uint32_t touching = beside & ~tiles;
  const int total = position->unseen_total;
  // With fewer unseen tiles than a rack holds, no rack fills a window.
  if ((tiles == 0 && touching == 0) || total < (RACK_SIZE)) {
    return;
  }
  int admitted[BOARD_DIM];
  int word_multipliers[BOARD_DIM];
  // The empty squares whose two values above are computed.
  uint32_t known = 0;
  bool lane_has_window = false;
  for (int length = (RACK_SIZE); length <= (RACK_SIZE) + 1; length++) {
    const uint32_t span = ((uint32_t)1 << length) - 1;
    for (int start = 0; start + length <= BOARD_DIM; start++) {
      const uint32_t window_tiles = (tiles >> start) & span;
      if (length == (RACK_SIZE)) {
        // Seven empty squares, one of them beside a tile.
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
      double chance = 1;
      int word_multiplier = 1;
      // The cross sets of the squares that do not admit every unseen tile.
      uint64_t constrained[RACK_SIZE];
      int num_constrained = 0;
      bool every_square_admits_a_tile = true;
      for (int lane_pos = start; lane_pos < end; lane_pos++) {
        const uint32_t square_bit = (uint32_t)1 << lane_pos;
        if ((tiles & square_bit) != 0) {
          continue;
        }
        if ((known & square_bit) == 0) {
          known |= square_bit;
          admitted[lane_pos] =
              rerank_admitted(position, squares[lane_pos].cross_set);
          word_multipliers[lane_pos] =
              bonus_square_get_word_multiplier(squares[lane_pos].bonus_square);
        }
        if (admitted[lane_pos] == 0) {
          every_square_admits_a_tile = false;
          break;
        }
        word_multiplier *= word_multipliers[lane_pos];
        if (admitted[lane_pos] < total) {
          chance *= rerank_rack_holds(position, admitted[lane_pos]);
          constrained[num_constrained] = squares[lane_pos].cross_set;
          num_constrained++;
        }
      }
      if (!every_square_admits_a_tile) {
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
      lane_has_window = true;
      if (length == (RACK_SIZE)) {
        features[RERANK_LANE_SEVENS] += 1;
        features[RERANK_LANE_SEVENS_CHANCE] += chance;
      } else {
        features[RERANK_LANE_EIGHTS] += 1;
        features[RERANK_LANE_EIGHTS_CHANCE] += chance;
      }
      features[RERANK_LANE_CHANCE_TIMES_WORD] += chance * word_multiplier;
    }
  }
  features[RERANK_LANE_HAS_WINDOW] = lane_has_window ? 1 : 0;
}

// The tiles in the lanes beside lane.
static inline uint32_t rerank_beside(const uint32_t *lane_tiles, int lane) {
  return (lane > 0 ? lane_tiles[lane - 1] : 0) |
         (lane < BOARD_DIM - 1 ? lane_tiles[lane + 1] : 0);
}

// The board's squares for one direction: its lanes are rows for direction 0
// and columns for direction 1, whichever way the board is turned.
static inline const Square *rerank_direction_squares(const Board *board,
                                                     int direction) {
  return board->squares +
         (ptrdiff_t)(direction ^ board->transposed) * RERANK_SQUARES_PER_BOARD;
}

bool rerank_net_is_supported(const RerankNet *rerank_net) {
  return rerank_net_get_num_inputs(rerank_net) == RERANK_NUM_INPUTS;
}

void rerank_position_load(RerankPosition *position, const Game *game,
                          const RerankNet *rerank_net) {
  assert(rerank_net_is_supported(rerank_net));
  const LetterDistribution *ld = game_get_ld(game);
  const int ld_size = ld_get_size(ld);
  const int mover_index = game_get_player_on_turn_index(game);
  const Player *mover = game_get_player(game, mover_index);
  const Player *opponent = game_get_player(game, 1 - mover_index);
  const Bag *bag = game_get_bag(game);
  const Rack *opponent_rack = player_get_rack(opponent);
  const Board *board = game_get_board(game);
  int num_power_weights = 0;
  const float *power_weights =
      rerank_net_get_power_weights(rerank_net, &num_power_weights);
  position->ld = ld;
  position->unseen_total = 0;
  position->unseen_vowels = 0;
  position->letters_mask = 0;
  position->power = 0;
  for (int ml = 0; ml < ld_size; ml++) {
    const int held = bag_get_letter(bag, (MachineLetter)ml) +
                     rack_get_letter(opponent_rack, (MachineLetter)ml);
    position->unseen[ml] = held;
    position->unseen_total += held;
    if (ld_get_is_vowel(ld, (MachineLetter)ml)) {
      position->unseen_vowels += held;
    }
    if (ml < num_power_weights) {
      position->power += (double)held * (double)power_weights[ml];
    }
    position->tile_scores[ml] =
        (double)ld_get_score(ld, (MachineLetter)ml) / 1000.0;
    if (ml != BLANK_MACHINE_LETTER) {
      position->letters_mask |= (uint64_t)1 << ml;
    }
  }
  position->tile_scores[BLANK_MACHINE_LETTER] = 0;
  position->bag_tiles = bag_get_letters(bag);
  position->board_tiles = board_get_tiles_played(board);
  position->margin =
      (double)(player_get_score(mover) - player_get_score(opponent)) / 1000.0;
  const int total = position->unseen_total;
  for (int count = 0; count <= total && count < RERANK_RACK_HOLDS_TABLE_SIZE;
       count++) {
    position->rack_holds[count] = rerank_rack_holds_chance(total, count);
  }
  memset(position->features_before, 0, sizeof(position->features_before));
  memset(position->lane_tiles, 0, sizeof(position->lane_tiles));
  const Square *rows = rerank_direction_squares(board, 0);
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (rows[row * BOARD_DIM + col].letter != ALPHABET_EMPTY_SQUARE_MARKER) {
        position->lane_tiles[0][row] |= (uint32_t)1 << col;
        position->lane_tiles[1][col] |= (uint32_t)1 << row;
      }
    }
  }
  for (int direction = 0; direction < 2; direction++) {
    const Square *squares = rerank_direction_squares(board, direction);
    for (int lane = 0; lane < BOARD_DIM; lane++) {
      double *features = position->lane_features[direction][lane];
      rerank_lane_features(position, squares + (ptrdiff_t)lane * BOARD_DIM,
                           position->lane_tiles[direction][lane],
                           rerank_beside(position->lane_tiles[direction], lane),
                           features);
      for (int feature_idx = 0; feature_idx < RERANK_LANE_FEATURES;
           feature_idx++) {
        position->features_before[feature_idx] += features[feature_idx];
      }
    }
  }
}

// The hook features of the move whose tiles are on the board, from the
// squares its undo saved. leave has the mover's tiles after the move, by
// machine letter.
static void rerank_hook_features(const RerankPosition *position,
                                 const Board *board, const MoveUndo *undo,
                                 const int *leave, double *hook) {
  memset(hook, 0, RERANK_HOOK_FEATURES * sizeof(double));
  for (int change_idx = 0; change_idx < undo->num_square_changes;
       change_idx++) {
    const SquareChange *change = &undo->square_changes[change_idx];
    // Only the first cross index's squares, in either direction.
    if (change->index >= 2 * RERANK_SQUARES_PER_BOARD) {
      continue;
    }
    const Square *square = &board->squares[change->index];
    if (square->letter != ALPHABET_EMPTY_SQUARE_MARKER) {
      continue;
    }
    const uint64_t cross_set_before = change->old_value.cross_set;
    const uint64_t cross_set_after = square->cross_set;
    if (cross_set_before == cross_set_after) {
      continue;
    }
    const int letter_multiplier =
        bonus_square_get_letter_multiplier(square->bonus_square);
    const int word_multiplier =
        bonus_square_get_word_multiplier(square->bonus_square);
    const bool premium = letter_multiplier > 1 || word_multiplier > 1;
    const int unseen_before = rerank_admitted(position, cross_set_before);
    const double cross_score = (double)square->cross_score / 1000.0;
    int unseen_after = 0;
    int leave_after = 0;
    double unseen_tile_points = 0;
    // The most points a single unseen tile, or tile of the leave, scores
    // on the square; negative while none fits.
    double best_unseen = -1;
    double best_leave = -1;
    uint64_t letters = cross_set_after & position->letters_mask;
    if (letters != 0) {
      // A blank fits, and scores nothing itself.
      const double blank_word = cross_score * word_multiplier;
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
      hook[RERANK_HOOK_UNSEEN_WORD_POINTS] += unseen_blanks * blank_word;
      hook[RERANK_HOOK_LEAVE_WORD_POINTS] += leave_blanks * blank_word;
    }
    while (letters != 0) {
      const int ml = rerank_lowest_bit(letters);
      letters &= letters - 1;
      const int unseen_held = position->unseen[ml];
      const int leave_held = leave[ml];
      if (unseen_held == 0 && leave_held == 0) {
        continue;
      }
      const double tile_points = position->tile_scores[ml];
      const double word_points =
          (cross_score + tile_points * letter_multiplier) * word_multiplier;
      unseen_after += unseen_held;
      leave_after += leave_held;
      unseen_tile_points += unseen_held * tile_points;
      if (unseen_held > 0 && word_points > best_unseen) {
        best_unseen = word_points;
      }
      if (leave_held > 0 && word_points > best_leave) {
        best_leave = word_points;
      }
      hook[RERANK_HOOK_UNSEEN_WORD_POINTS] += unseen_held * word_points;
      hook[RERANK_HOOK_LEAVE_WORD_POINTS] += leave_held * word_points;
    }
    hook[RERANK_HOOK_SQUARES] += 1;
    hook[RERANK_HOOK_UNSEEN_BEFORE] += unseen_before;
    hook[RERANK_HOOK_UNSEEN_AFTER] += unseen_after;
    hook[RERANK_HOOK_UNSEEN_TILE_POINTS] += unseen_tile_points;
    hook[RERANK_HOOK_UNSEEN_ON_LETTER_PREMIUM] +=
        unseen_after * (letter_multiplier - 1);
    hook[RERANK_HOOK_UNSEEN_ON_WORD_PREMIUM] +=
        word_multiplier > 1 ? unseen_after : 0;
    hook[RERANK_HOOK_OPENED] += unseen_before == 0 && unseen_after > 0;
    hook[RERANK_HOOK_CLOSED] += unseen_before > 0 && unseen_after == 0;
    hook[RERANK_HOOK_LEAVE_AFTER] += leave_after;
    hook[RERANK_HOOK_LEAVE_ON_PREMIUM] += premium ? leave_after : 0;
    hook[RERANK_HOOK_LEAVE_ONLY] += leave_after > 0 && unseen_after == 0;
    hook[RERANK_HOOK_UNSEEN_ONLY] += unseen_after > 0 && leave_after == 0;
    hook[RERANK_HOOK_UNSEEN_PREMIUM_POINTS] +=
        premium ? unseen_tile_points * word_multiplier : 0;
    if (best_unseen >= 0) {
      hook[RERANK_HOOK_BEST_UNSEEN_SUM] += best_unseen;
      if (best_unseen > hook[RERANK_HOOK_BEST_UNSEEN_MAX]) {
        hook[RERANK_HOOK_BEST_UNSEEN_MAX] = best_unseen;
      }
    }
    if (best_leave >= 0 && best_leave > hook[RERANK_HOOK_BEST_LEAVE_MAX]) {
      hook[RERANK_HOOK_BEST_LEAVE_MAX] = best_leave;
    }
  }
}

// The change a tile placement makes to the board's summed lane features. The
// move's tiles are on the board, and undo has the squares it changed.
static void rerank_lane_feature_changes(const RerankPosition *position,
                                        const Board *board, const Move *move,
                                        const MoveUndo *undo, double *changes) {
  // The tiles by lane after the move.
  uint32_t lane_tiles[2][BOARD_DIM];
  memcpy(lane_tiles, position->lane_tiles, sizeof(lane_tiles));
  const bool move_is_vertical = board_is_dir_vertical(move_get_dir(move));
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    if (move_get_tile(move, tile_idx) == PLAYED_THROUGH_MARKER) {
      continue;
    }
    const int row =
        move_get_row_start(move) + (move_is_vertical ? tile_idx : 0);
    const int col =
        move_get_col_start(move) + (move_is_vertical ? 0 : tile_idx);
    lane_tiles[0][row] |= (uint32_t)1 << col;
    lane_tiles[1][col] |= (uint32_t)1 << row;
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
    const int direction =
        (change->index / RERANK_SQUARES_PER_BOARD) ^ board->transposed;
    const int lane = (change->index % RERANK_SQUARES_PER_BOARD) / BOARD_DIM;
    changed_lanes[direction] |= (uint32_t)1 << lane;
    if (change->old_value.letter != board->squares[change->index].letter) {
      if (lane > 0) {
        changed_lanes[direction] |= (uint32_t)1 << (lane - 1);
      }
      if (lane < BOARD_DIM - 1) {
        changed_lanes[direction] |= (uint32_t)1 << (lane + 1);
      }
    }
  }
  memset(changes, 0, RERANK_LANE_FEATURES * sizeof(double));
  for (int direction = 0; direction < 2; direction++) {
    const Square *squares = rerank_direction_squares(board, direction);
    uint32_t lanes = changed_lanes[direction];
    while (lanes != 0) {
      const int lane = rerank_lowest_bit(lanes);
      lanes &= lanes - 1;
      double features[RERANK_LANE_FEATURES];
      rerank_lane_features(position, squares + (ptrdiff_t)lane * BOARD_DIM,
                           lane_tiles[direction][lane],
                           rerank_beside(lane_tiles[direction], lane),
                           features);
      const double *features_before = position->lane_features[direction][lane];
      for (int feature_idx = 0; feature_idx < RERANK_LANE_FEATURES;
           feature_idx++) {
        changes[feature_idx] +=
            features[feature_idx] - features_before[feature_idx];
      }
    }
  }
}

void rerank_move_inputs(const RerankPosition *position, const Game *game,
                        const Move *move, MoveUndo *undo, float *inputs) {
  const Player *mover =
      game_get_player(game, game_get_player_on_turn_index(game));
  const game_event_t move_type = move_get_type(move);
  // The leave: the rack less the tiles played or exchanged.
  Rack leave_rack;
  rack_copy(&leave_rack, player_get_rack(mover));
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
  int leave_vowels = 0;
  for (int ml = 0; ml < ld_size; ml++) {
    leave[ml] = rack_get_letter(&leave_rack, (MachineLetter)ml);
    if (ld_get_is_vowel(position->ld, (MachineLetter)ml)) {
      leave_vowels += leave[ml];
    }
  }
  const double equity = (double)move_get_equity(move) / 1000.0;
  const double score = (double)move_get_score(move) / 1000.0;
  const double leave_value =
      (double)klv_get_leave_value(player_get_klv(mover), &leave_rack) / 1000.0;
  const int tiles_played = move_get_tiles_played(move);
  const double unseen_total = position->unseen_total;
  inputs[0] = (float)score;
  inputs[1] = (float)tiles_played;
  inputs[2] = (float)leave_value;
  inputs[3] = (float)(equity - score - leave_value);
  inputs[4] = (float)position->bag_tiles;
  inputs[5] = (float)(position->bag_tiles - tiles_played);
  inputs[6] = (float)(position->margin + score);
  inputs[7] = (float)(position->board_tiles + tiles_played);
  inputs[8] = (float)rack_get_total_letters(&leave_rack);
  inputs[9] = (float)leave_vowels;
  inputs[10] = (float)leave[BLANK_MACHINE_LETTER];
  inputs[11] = (float)unseen_total;
  inputs[12] = (float)((double)position->unseen_vowels /
                       (unseen_total > 1 ? unseen_total : 1));
  float *window_inputs = inputs + RERANK_CONTEXT_INPUTS;
  float *hook_inputs = window_inputs + RERANK_WINDOW_INPUTS;
  if (move_type != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    // The board does not change.
    for (int feature_idx = 0; feature_idx < RERANK_LANE_FEATURES;
         feature_idx++) {
      window_inputs[feature_idx] = 0;
      window_inputs[RERANK_LANE_FEATURES + feature_idx] =
          (float)position->features_before[feature_idx];
    }
    window_inputs[RERANK_POWER_INPUT] = 0;
    memset(hook_inputs, 0, sizeof(float) * RERANK_HOOK_FEATURES);
    return;
  }
  play_move_tiles_and_cross_sets(move, game, undo);
  const Board *board = game_get_board(game);
  double changes[RERANK_LANE_FEATURES];
  rerank_lane_feature_changes(position, board, move, undo, changes);
  for (int feature_idx = 0; feature_idx < RERANK_LANE_FEATURES; feature_idx++) {
    window_inputs[feature_idx] = (float)changes[feature_idx];
    window_inputs[RERANK_LANE_FEATURES + feature_idx] =
        (float)(position->features_before[feature_idx] + changes[feature_idx]);
  }
  window_inputs[RERANK_POWER_INPUT] =
      (float)((changes[RERANK_LANE_SEVENS_CHANCE] +
               changes[RERANK_LANE_EIGHTS_CHANCE]) *
              position->power);
  double hook[RERANK_HOOK_FEATURES];
  rerank_hook_features(position, board, undo, leave, hook);
  for (int hook_idx = 0; hook_idx < RERANK_HOOK_FEATURES; hook_idx++) {
    hook_inputs[hook_idx] =
        (float)log1p(hook[hook_idx] > 0 ? hook[hook_idx] : 0);
  }
  unplay_move_tiles_and_cross_sets(game, undo);
}

const Move *rerank_top_move(Game *game, const RerankNet *rerank_net,
                            Equity window, int max_moves, MoveList *candidates,
                            MoveUndo *undo) {
  assert(window > 0);
  assert(move_list_get_capacity(candidates) >= RERANK_CANDIDATES_CAPACITY);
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
  // Best by static equity first.
  move_list_sort_moves(candidates);
  const int num_candidates = move_list_get_count(candidates);
  const Move *static_best = move_list_get_move(candidates, 0);
  if (num_candidates <= 1 || max_moves <= 1) {
    return static_best;
  }
  RerankPosition position;
  rerank_position_load(&position, game, rerank_net);
  float inputs[RERANK_NUM_INPUTS];
  const Move *best_move = static_best;
  double best_value = 0;
  int num_scored = 0;
  bool exchange_scored = false;
  for (int move_idx = 0; move_idx < num_candidates && num_scored < max_moves;
       move_idx++) {
    const Move *move = move_list_get_move(candidates, move_idx);
    if (move_get_type(move) == GAME_EVENT_EXCHANGE) {
      // Of the exchanges, only the best.
      if (exchange_scored) {
        continue;
      }
      exchange_scored = true;
    }
    rerank_move_inputs(&position, game, move, undo, inputs);
    const double value = (double)move_get_equity(move) / 1000.0 +
                         (double)rerank_net_eval(rerank_net, inputs);
    if (num_scored == 0 || value > best_value) {
      best_value = value;
      best_move = move;
    }
    num_scored++;
  }
  return best_move;
}
