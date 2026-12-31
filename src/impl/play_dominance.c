#include "play_dominance.h"

#include "../def/board_defs.h"
#include "../def/cross_set_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/board.h"
#include "../ent/game.h"
#include "../ent/if_only_move.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include <stdint.h>
#include <string.h>

enum {
  // In a line, an empty square and one that never takes a tile. Letters are
  // stored unblanked, so they are neither.
  LINE_EMPTY = 0,
  LINE_BLOCKED = 255,
};

// The board after either play, and the tiles left to play on it.
typedef struct PlayFuture {
  // Unblanked letters, LINE_EMPTY or LINE_BLOCKED.
  uint8_t letters[BOARD_DIM][BOARD_DIM];
  // The tiles of the distribution that are not on the board.
  int num_available[MAX_ALPHABET_SIZE];
  int dist_size;
  const KWG *kwgs[2];
  int num_kwgs;
} PlayFuture;

// A row or column of the board, and the tiles a word on it must cover.
typedef struct WordLine {
  uint8_t letters[BOARD_DIM];
  int first_pos;
  int last_pos;
} WordLine;

static bool line_has_letter(const WordLine *line, const int pos) {
  return pos >= 0 && pos < BOARD_DIM && line->letters[pos] != LINE_EMPTY &&
         line->letters[pos] != LINE_BLOCKED;
}

static bool line_is_open(const WordLine *line, const int pos) {
  return pos >= 0 && pos < BOARD_DIM && line->letters[pos] == LINE_EMPTY;
}

// Takes a tile that can be played as ml, a blank if there is no other, and
// returns the tile taken, or -1 if there is none.
static int future_take_tile(PlayFuture *future, const MachineLetter ml) {
  int tile = -1;
  if (future->num_available[ml] > 0) {
    tile = ml;
  } else if (future->num_available[BLANK_MACHINE_LETTER] > 0) {
    tile = BLANK_MACHINE_LETTER;
  }
  if (tile >= 0) {
    future->num_available[tile]--;
  }
  return tile;
}

// Whether the letters read so far, whose GADDAG node this is, go on to make a
// word from pos rightward. Squares with letters are read, and open ones take
// any available tile.
static bool word_continues_right(PlayFuture *future, const KWG *kwg,
                                 const WordLine *line, const int pos,
                                 const uint32_t node_index) {
  if (!line_is_open(line, pos) && !line_has_letter(line, pos)) {
    return false;
  }
  const bool is_read = line_has_letter(line, pos);
  const int first_ml = is_read ? line->letters[pos] : 1;
  const int last_ml = is_read ? line->letters[pos] : future->dist_size - 1;
  for (int ml = first_ml; ml <= last_ml; ml++) {
    const uint32_t next_node_index =
        kwg_get_next_node_index(kwg, node_index, (MachineLetter)ml);
    const bool is_word = kwg_in_letter_set(kwg, (MachineLetter)ml, node_index);
    if (next_node_index == 0 && !is_word) {
      continue;
    }
    const int tile = is_read ? 0 : future_take_tile(future, (MachineLetter)ml);
    if (tile < 0) {
      continue;
    }
    const bool is_found =
        (is_word && !line_has_letter(line, pos + 1)) ||
        (next_node_index != 0 &&
         word_continues_right(future, kwg, line, pos + 1, next_node_index));
    if (!is_read) {
      future->num_available[tile]++;
    }
    if (is_found) {
      return true;
    }
  }
  return false;
}

// As word_continues_right, reading leftward from the last square the word must
// cover. Past the first such square, the word may start at any square with no
// letter before it, and then goes on to the right.
static bool word_continues_left(PlayFuture *future, const KWG *kwg,
                                const WordLine *line, const int pos,
                                const uint32_t node_index) {
  if (!line_is_open(line, pos) && !line_has_letter(line, pos)) {
    return false;
  }
  const bool is_read = line_has_letter(line, pos);
  const int first_ml = is_read ? line->letters[pos] : 1;
  const int last_ml = is_read ? line->letters[pos] : future->dist_size - 1;
  const bool can_start =
      pos <= line->first_pos && !line_has_letter(line, pos - 1);
  for (int ml = first_ml; ml <= last_ml; ml++) {
    const uint32_t next_node_index =
        kwg_get_next_node_index(kwg, node_index, (MachineLetter)ml);
    const bool is_word = kwg_in_letter_set(kwg, (MachineLetter)ml, node_index);
    if (next_node_index == 0 && !is_word) {
      continue;
    }
    const int tile = is_read ? 0 : future_take_tile(future, (MachineLetter)ml);
    if (tile < 0) {
      continue;
    }
    // No letter follows the last square the word must cover.
    bool is_found = is_word && can_start;
    if (!is_found && next_node_index != 0) {
      const uint32_t right_node_index =
          can_start ? kwg_get_next_node_index(kwg, next_node_index,
                                              SEPARATION_MACHINE_LETTER)
                    : 0;
      is_found =
          (right_node_index != 0 &&
           word_continues_right(future, kwg, line, line->last_pos + 1,
                                right_node_index)) ||
          word_continues_left(future, kwg, line, pos - 1, next_node_index);
    }
    if (!is_read) {
      future->num_available[tile]++;
    }
    if (is_found) {
      return true;
    }
  }
  return false;
}

// Whether some word on the line through (row, col) covers that square with ml
// on it, and the letters it touches, with its other letters from the board or
// the available tiles. True if ml touches no letter on that line, since then
// it makes no word there.
static bool letter_fits_line(PlayFuture *future, const int row, const int col,
                             const int dir, const uint8_t ml) {
  const bool is_vertical = board_is_dir_vertical(dir);
  WordLine line;
  for (int pos = 0; pos < BOARD_DIM; pos++) {
    line.letters[pos] =
        is_vertical ? future->letters[pos][col] : future->letters[row][pos];
  }
  const int letter_pos = is_vertical ? row : col;
  line.letters[letter_pos] = ml;
  line.first_pos = letter_pos;
  while (line_has_letter(&line, line.first_pos - 1)) {
    line.first_pos--;
  }
  line.last_pos = letter_pos;
  while (line_has_letter(&line, line.last_pos + 1)) {
    line.last_pos++;
  }
  if (line.first_pos == line.last_pos) {
    return true;
  }
  for (int kwg_idx = 0; kwg_idx < future->num_kwgs; kwg_idx++) {
    const KWG *kwg = future->kwgs[kwg_idx];
    if (word_continues_left(future, kwg, &line, line.last_pos,
                            kwg_get_root_node_index(kwg))) {
      return true;
    }
  }
  return false;
}

// Whether a word across the play, which runs in play_dir, can ever cover the
// tile it put on (row, col). It would have to put a tile next to those that
// cross the play there, at one end or the other.
static bool square_can_be_crossed(PlayFuture *future, const int row,
                                  const int col, const int play_dir) {
  const int cross_dir = board_toggle_dir(play_dir);
  const int row_step = board_is_dir_vertical(cross_dir) ? 1 : 0;
  const int col_step = 1 - row_step;
  for (int sign = -1; sign <= 1; sign += 2) {
    int end_row = row;
    int end_col = col;
    while (board_is_position_in_bounds(end_row, end_col) &&
           future->letters[end_row][end_col] != LINE_EMPTY &&
           future->letters[end_row][end_col] != LINE_BLOCKED) {
      end_row += sign * row_step;
      end_col += sign * col_step;
    }
    if (!board_is_position_in_bounds(end_row, end_col) ||
        future->letters[end_row][end_col] == LINE_BLOCKED) {
      continue;
    }
    for (int ml = 1; ml < future->dist_size; ml++) {
      const int tile = future_take_tile(future, (MachineLetter)ml);
      if (tile < 0) {
        continue;
      }
      const bool fits =
          letter_fits_line(future, end_row, end_col, cross_dir, (uint8_t)ml) &&
          letter_fits_line(future, end_row, end_col, play_dir, (uint8_t)ml);
      future->num_available[tile]++;
      if (fits) {
        return true;
      }
    }
  }
  return false;
}

// Whether the plays put the same letters on the same squares with the same
// tiles, so that they differ at most in which tiles are blanks.
static bool plays_have_same_letters(const Move *play_1, const Move *play_2) {
  if (move_get_type(play_1) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      move_get_type(play_2) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      move_get_row_start(play_1) != move_get_row_start(play_2) ||
      move_get_col_start(play_1) != move_get_col_start(play_2) ||
      move_get_dir(play_1) != move_get_dir(play_2) ||
      move_get_tiles_length(play_1) != move_get_tiles_length(play_2)) {
    return false;
  }
  const int tiles_length = move_get_tiles_length(play_1);
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    if (get_unblanked_machine_letter(move_get_tile(play_1, tile_idx)) !=
        get_unblanked_machine_letter(move_get_tile(play_2, tile_idx))) {
      return false;
    }
  }
  // The same letters were made of the same tiles if as many of each letter
  // are blanks.
  int blank_balance[MAX_ALPHABET_SIZE] = {0};
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    const MachineLetter ml_1 = move_get_tile(play_1, tile_idx);
    const MachineLetter ml_2 = move_get_tile(play_2, tile_idx);
    blank_balance[get_unblanked_machine_letter(ml_1)] +=
        (get_is_blanked(ml_1) ? 1 : 0) - (get_is_blanked(ml_2) ? 1 : 0);
  }
  for (int ml = 0; ml < MAX_ALPHABET_SIZE; ml++) {
    if (blank_balance[ml] != 0) {
      return false;
    }
  }
  return true;
}

static void future_remove_tile(PlayFuture *future, const MachineLetter ml) {
  int *num_available =
      &future->num_available[get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml];
  if (*num_available > 0) {
    (*num_available)--;
  }
}

static void future_load(PlayFuture *future, const Game *game,
                        const Move *play) {
  const LetterDistribution *ld = game_get_ld(game);
  memset(future, 0, sizeof(*future));
  future->dist_size = ld_get_size(ld);
  for (int ml = 0; ml < future->dist_size; ml++) {
    future->num_available[ml] = ld_get_dist(ld, (MachineLetter)ml);
  }
  future->kwgs[0] = player_get_kwg(game_get_player(game, 0));
  future->num_kwgs = 1;
  const KWG *other_kwg = player_get_kwg(game_get_player(game, 1));
  if (other_kwg != future->kwgs[0]) {
    future->kwgs[1] = other_kwg;
    future->num_kwgs = 2;
  }
  const Board *board = game_get_board(game);
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (board_get_is_brick(board, row, col)) {
        future->letters[row][col] = LINE_BLOCKED;
      } else if (!board_is_empty(board, row, col)) {
        const MachineLetter ml = board_get_letter(board, row, col);
        future->letters[row][col] = get_unblanked_machine_letter(ml);
        future_remove_tile(future, ml);
      }
    }
  }
  const bool is_vertical = board_is_dir_vertical(move_get_dir(play));
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(play); tile_idx++) {
    const MachineLetter ml = move_get_tile(play, tile_idx);
    if (ml == PLAYED_THROUGH_MARKER) {
      continue;
    }
    const int row = move_get_row_start(play) + (is_vertical ? tile_idx : 0);
    const int col = move_get_col_start(play) + (is_vertical ? 0 : tile_idx);
    future->letters[row][col] = get_unblanked_machine_letter(ml);
    future_remove_tile(future, ml);
  }
}

// Whether both are passes, or exchanges of the same tiles, after the same If
// Only swap or none, which are the same play.
static bool plays_are_same_non_placement(const Move *play_1,
                                         const Move *play_2) {
  if (move_get_type(play_1) == GAME_EVENT_TILE_PLACEMENT_MOVE ||
      move_get_type(play_1) != move_get_type(play_2) ||
      move_get_tiles_played(play_1) != move_get_tiles_played(play_2) ||
      if_only_move_compare(move_get_if_only(play_1),
                           move_get_if_only(play_2)) != -1) {
    return false;
  }
  int balance[MAX_ALPHABET_SIZE] = {0};
  for (int tile_idx = 0; tile_idx < move_get_tiles_played(play_1); tile_idx++) {
    balance[move_get_tile(play_1, tile_idx)]++;
    balance[move_get_tile(play_2, tile_idx)]--;
  }
  for (int ml = 0; ml < MAX_ALPHABET_SIZE; ml++) {
    if (balance[ml] != 0) {
      return false;
    }
  }
  return true;
}

bool play_dominance_same_future(const Game *game, const Move *play_1,
                                const Move *play_2) {
  if (plays_are_same_non_placement(play_1, play_2)) {
    return true;
  }
  if (!plays_have_same_letters(play_1, play_2)) {
    return false;
  }
  // In WordSmog, words are read in any order, which this does not search.
  if (game_get_variant(game) != GAME_VARIANT_CLASSIC ||
      board_get_transposed(game_get_board(game))) {
    return false;
  }
  PlayFuture future;
  future_load(&future, game, play_1);
  const int play_dir = move_get_dir(play_1);
  const bool is_vertical = board_is_dir_vertical(play_dir);
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(play_1); tile_idx++) {
    if (move_get_tile(play_1, tile_idx) == move_get_tile(play_2, tile_idx)) {
      continue;
    }
    const int row = move_get_row_start(play_1) + (is_vertical ? tile_idx : 0);
    const int col = move_get_col_start(play_1) + (is_vertical ? 0 : tile_idx);
    if (square_can_be_crossed(&future, row, col, play_dir)) {
      return false;
    }
  }
  return true;
}
