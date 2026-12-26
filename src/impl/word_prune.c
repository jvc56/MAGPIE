#include "word_prune.h"

#include "../def/board_defs.h"
#include "../def/cross_set_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/dictionary_word.h"
#include "../ent/game.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../util/io_util.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int compare_board_rows(const void *a, const void *b) {
  const BoardRow *row_a = (const BoardRow *)a;
  const BoardRow *row_b = (const BoardRow *)b;
  for (int i = 0; i < BOARD_DIM; i++) {
    if (row_a->letters[i] < row_b->letters[i]) {
      return -1;
    }
    if (row_a->letters[i] > row_b->letters[i]) {
      return 1;
    }
  }
  return 0;
}

int unique_rows(BoardRows *board_rows) {
  int unique_rows = 0;
  for (int row = board_rows->num_rows - 1; row >= 0; row--) {
    if (row == 0 || compare_board_rows(&board_rows->rows[row],
                                       &board_rows->rows[row - 1]) != 0) {
      unique_rows++;
    } else {
      // copy rows to replace duplicate
      for (int row_to_move = row + 1; row_to_move < board_rows->num_rows;
           row_to_move++) {
        memcpy(&board_rows->rows[row_to_move - 1],
               &board_rows->rows[row_to_move], sizeof(BoardRow));
      }
    }
  }
  return unique_rows;
}

BoardRows *board_rows_create(const Game *game) {
  BoardRows *container = malloc_or_die(sizeof(BoardRows));
  BoardRow *rows = container->rows;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      MachineLetter letter = board_get_letter(game_get_board(game), row, col);
      MachineLetter unblanked = get_unblanked_machine_letter(letter);
      rows[row].letters[col] = unblanked;
    }
  }
  for (int col = 0; col < BOARD_DIM; col++) {
    for (int row = 0; row < BOARD_DIM; row++) {
      MachineLetter letter = board_get_letter(game_get_board(game), row, col);
      MachineLetter unblanked = get_unblanked_machine_letter(letter);
      rows[BOARD_DIM + col].letters[row] = unblanked;
    }
  }
  container->num_rows = BOARD_DIM * 2;
  qsort(rows, (size_t)(BOARD_DIM * 2), sizeof(BoardRow), compare_board_rows);
  container->num_rows = unique_rows(container);
  return container;
}

void board_rows_destroy(BoardRows *board_rows) { free(board_rows); }

// max consecutive empty spaces not touching a tile
int max_nonplaythrough_spaces_in_row(const BoardRow *board_row) {
  int max_empty_spaces = 0;
  int empty_spaces = 0;
  for (int i = 0; i < BOARD_DIM; i++) {
    if (board_row->letters[i] == 0) {
      empty_spaces++;
    } else {
      // the last empty space doesn't count: it's touching a tile
      empty_spaces--;
      if (empty_spaces > max_empty_spaces) {
        max_empty_spaces = empty_spaces;
      }
      // start at -1, the first empty space won't count: it's touching a tile
      empty_spaces = -1;
    }
  }
  // check the final streak of empty spaces. because it's up against the edge
  // of the board we don't need to decrement: that last square isn't touching
  // a tile.
  if (empty_spaces > max_empty_spaces) {
    max_empty_spaces = empty_spaces;
  }
  return max_empty_spaces;
}

// The tiles that words may be made from: every tile not on the board.
typedef struct TilePool {
  uint8_t counts[MAX_ALPHABET_SIZE];
  // A bit for each tile, blank included, that the pool holds.
  uint64_t tiles;
} TilePool;

static inline uint64_t letter_bit(MachineLetter ml) {
  return UINT64_C(1) << ml;
}

static void tile_pool_fill(TilePool *pool, const Game *game) {
  memset(pool, 0, sizeof(*pool));
  const Bag *bag = game_get_bag(game);
  const int ld_size = ld_get_size(game_get_ld(game));
  for (int ml = 0; ml < ld_size; ml++) {
    int count = bag_get_letter(bag, ml);
    for (int player_index = 0; player_index < 2; player_index++) {
      count += rack_get_letter(
          player_get_rack(game_get_player(game, player_index)), ml);
    }
    pool->counts[ml] = (uint8_t)count;
    if (count > 0) {
      pool->tiles |= letter_bit((MachineLetter)ml);
    }
  }
}

// The letters the pool can play, a bit each: all of them with a blank. Never
// the bit of the separator, which is also the blank's.
static inline uint64_t tile_pool_get_letters(const TilePool *pool) {
  const uint64_t blank_bit = letter_bit(BLANK_MACHINE_LETTER);
  return ((pool->tiles & blank_bit) != 0 ? ~UINT64_C(0) : pool->tiles) &
         ~blank_bit;
}

// Takes a tile to play ml with, a blank only without an ml, and returns it.
static inline MachineLetter tile_pool_take(TilePool *pool, MachineLetter ml) {
  const MachineLetter tile = pool->counts[ml] > 0 ? ml : BLANK_MACHINE_LETTER;
  pool->counts[tile]--;
  if (pool->counts[tile] == 0) {
    pool->tiles &= ~letter_bit(tile);
  }
  return tile;
}

static inline void tile_pool_return(TilePool *pool, MachineLetter tile) {
  pool->counts[tile]++;
  pool->tiles |= letter_bit(tile);
}

// Of the sibling nodes from node_index on, the one for ml, or 0.
static inline uint32_t find_sibling_node(const KWG *kwg, uint32_t node_index,
                                         MachineLetter ml) {
  const uint64_t siblings = kwg_get_sibling_tiles(kwg)[node_index];
  return (siblings & letter_bit(ml)) == 0
             ? 0
             : kwg_list_node(kwg, node_index, siblings, letter_bit(ml));
}

// Adds the words that start with the num_letters letters of word and go on
// with the letters of the nodes from node_index on, up to max_length long.
static void add_words_from_prefix(const KWG *kwg, uint32_t node_index,
                                  TilePool *pool, int max_length,
                                  MachineLetter *word, int num_letters,
                                  DictionaryWordList *word_list) {
  const uint64_t letters = tile_pool_get_letters(pool);
  const uint64_t siblings = kwg_get_sibling_tiles(kwg)[node_index];
  uint64_t next_letters = letters & siblings;
  for (uint32_t node_idx = node_index; next_letters != 0; node_idx++) {
    const uint32_t node = kwg_node(kwg, node_idx);
    const MachineLetter ml = kwg_node_tile(node);
    if ((next_letters & letter_bit(ml)) != 0) {
      next_letters &= ~letter_bit(ml);
      const uint32_t next_node_index = kwg_node_arc_index_prefetch(node, kwg);
      word[num_letters] = ml;
      if (kwg_node_accepts(node)) {
        dictionary_word_list_add_word(word_list, word, num_letters + 1);
      }
      if (next_node_index != 0 && num_letters + 1 < max_length) {
        const MachineLetter tile = tile_pool_take(pool, ml);
        add_words_from_prefix(kwg, next_node_index, pool, max_length, word,
                              num_letters + 1, word_list);
        tile_pool_return(pool, tile);
      }
    }
  }
}

// Adds the words of up to max_length letters playable in empty space, without
// a tile on the board. It reads only the GADDAG, so that it runs on any KWG,
// pruned ones without a DAWG included: a first letter's arc and then the
// separator's lead to the same nodes as that letter in a DAWG.
static void add_words_without_playthrough(const KWG *kwg, TilePool *pool,
                                          int max_length,
                                          DictionaryWordList *word_list) {
  if (max_length <= 0) {
    return;
  }
  const uint64_t letters = tile_pool_get_letters(pool);
  MachineLetter word[BOARD_DIM];
  for (uint32_t node_idx = kwg_get_root_node_index(kwg);; node_idx++) {
    const uint32_t node = kwg_node(kwg, node_idx);
    const MachineLetter ml = kwg_node_tile(node);
    const uint32_t next_node_index = kwg_node_arc_index_prefetch(node, kwg);
    if ((letters & letter_bit(ml)) != 0 && next_node_index != 0) {
      const uint32_t separator =
          find_sibling_node(kwg, next_node_index, SEPARATION_MACHINE_LETTER);
      const uint32_t suffix_node_index =
          kwg_node_arc_index_prefetch(separator, kwg);
      word[0] = ml;
      if (kwg_node_accepts(separator)) {
        dictionary_word_list_add_word(word_list, word, 1);
      }
      if (suffix_node_index != 0 && max_length > 1) {
        const MachineLetter tile = tile_pool_take(pool, ml);
        add_words_from_prefix(kwg, suffix_node_index, pool, max_length, word, 1,
                              word_list);
        tile_pool_return(pool, tile);
      }
    }
    if (kwg_node_is_end(node)) {
      return;
    }
  }
}

// A search of one lane, a row or a column, for words through its tiles. It
// starts at a run of tiles and goes left and then right, as the GADDAG does.
typedef struct LaneSearch {
  const KWG *kwg;
  const BoardRow *lane;
  TilePool *pool;
  // The letters a tile of the pool may be on each square, a bit each.
  uint64_t square_letters[BOARD_DIM];
  // The first square the search goes right to, after the tiles it started at.
  int right_col;
  // The last square to the left to go to.
  int leftmost_col;
  MachineLetter strip[BOARD_DIM];
  DictionaryWordList *word_list;
} LaneSearch;

static inline bool lane_has_tile(const BoardRow *lane, int col) {
  return col >= 0 && col < BOARD_DIM &&
         lane->letters[col] != ALPHABET_EMPTY_SQUARE_MARKER;
}

static void lane_add_words_right(LaneSearch *search, uint32_t node_index,
                                 int col, int left_col, bool played_tile);

// Takes the letter of node on col, right of the start of a word that began on
// left_col.
static inline void lane_add_words_right_of(LaneSearch *search, uint32_t node,
                                           int col, int left_col,
                                           bool played_tile) {
  search->strip[col] = kwg_node_tile(node);
  const uint32_t next_node_index =
      kwg_node_arc_index_prefetch(node, search->kwg);
  if (played_tile && kwg_node_accepts(node) &&
      !lane_has_tile(search->lane, col + 1)) {
    dictionary_word_list_add_word(search->word_list, search->strip + left_col,
                                  col - left_col + 1);
  }
  if (next_node_index != 0 && col + 1 < BOARD_DIM) {
    lane_add_words_right(search, next_node_index, col + 1, left_col,
                         played_tile);
  }
}

// Adds the words that take one of the nodes from node_index on for col.
static void lane_add_words_right(LaneSearch *search, uint32_t node_index,
                                 int col, int left_col, bool played_tile) {
  if (lane_has_tile(search->lane, col)) {
    const uint32_t node =
        find_sibling_node(search->kwg, node_index, search->lane->letters[col]);
    if (node != 0) {
      lane_add_words_right_of(search, node, col, left_col, played_tile);
    }
    return;
  }
  const uint64_t letters =
      tile_pool_get_letters(search->pool) & search->square_letters[col];
  const uint64_t siblings = kwg_get_sibling_tiles(search->kwg)[node_index];
  uint64_t next_letters = letters & siblings;
  for (uint32_t node_idx = node_index; next_letters != 0; node_idx++) {
    const uint32_t node = kwg_node(search->kwg, node_idx);
    const MachineLetter ml = kwg_node_tile(node);
    if ((next_letters & letter_bit(ml)) != 0) {
      next_letters &= ~letter_bit(ml);
      const MachineLetter tile = tile_pool_take(search->pool, ml);
      lane_add_words_right_of(search, node, col, left_col, true);
      tile_pool_return(search->pool, tile);
    }
  }
}

static void lane_add_words_left(LaneSearch *search, uint32_t node_index,
                                int col, bool played_tile);

// Takes the letter of node on col, the leftmost square of the word so far.
static inline void lane_add_words_left_of(LaneSearch *search, uint32_t node,
                                          int col, bool played_tile) {
  search->strip[col] = kwg_node_tile(node);
  const uint32_t next_node_index =
      kwg_node_arc_index_prefetch(node, search->kwg);
  const bool may_start_here = !lane_has_tile(search->lane, col - 1);
  if (played_tile && may_start_here && kwg_node_accepts(node)) {
    dictionary_word_list_add_word(search->word_list, search->strip + col,
                                  search->right_col - col);
  }
  if (next_node_index == 0) {
    return;
  }
  if (col > search->leftmost_col) {
    lane_add_words_left(search, next_node_index, col - 1, played_tile);
  }
  if (may_start_here && search->right_col < BOARD_DIM) {
    const uint32_t suffix_node_index = kwg_node_arc_index_prefetch(
        find_sibling_node(search->kwg, next_node_index,
                          SEPARATION_MACHINE_LETTER),
        search->kwg);
    if (suffix_node_index != 0) {
      lane_add_words_right(search, suffix_node_index, search->right_col, col,
                           played_tile);
    }
  }
}

// Adds the words that take one of the nodes from node_index on for col.
static void lane_add_words_left(LaneSearch *search, uint32_t node_index,
                                int col, bool played_tile) {
  if (lane_has_tile(search->lane, col)) {
    const uint32_t node =
        find_sibling_node(search->kwg, node_index, search->lane->letters[col]);
    if (node != 0) {
      lane_add_words_left_of(search, node, col, played_tile);
    }
    return;
  }
  const uint64_t letters =
      tile_pool_get_letters(search->pool) & search->square_letters[col];
  const uint64_t siblings = kwg_get_sibling_tiles(search->kwg)[node_index];
  uint64_t next_letters = letters & siblings;
  for (uint32_t node_idx = node_index; next_letters != 0; node_idx++) {
    const uint32_t node = kwg_node(search->kwg, node_idx);
    const MachineLetter ml = kwg_node_tile(node);
    if ((next_letters & letter_bit(ml)) != 0) {
      next_letters &= ~letter_bit(ml);
      const MachineLetter tile = tile_pool_take(search->pool, ml);
      lane_add_words_left_of(search, node, col, true);
      tile_pool_return(search->pool, tile);
    }
  }
}

// Adds the lane's words through one or more of its tiles. Each is found from
// the leftmost run of tiles it goes through.
static void lane_add_words(LaneSearch *search) {
  search->leftmost_col = 0;
  for (int col = 0; col < BOARD_DIM; col++) {
    if (!lane_has_tile(search->lane, col) ||
        lane_has_tile(search->lane, col + 1)) {
      continue;
    }
    search->right_col = col + 1;
    lane_add_words_left(search, kwg_get_root_node_index(search->kwg), col,
                        false);
    // A word that starts right after this run would go through it.
    search->leftmost_col = col + 2;
  }
}

static bool lane_has_word_right(LaneSearch *search, uint32_t node_index,
                                int col);

static inline bool lane_has_word_right_of(LaneSearch *search, uint32_t node,
                                          int col) {
  if (kwg_node_accepts(node) && !lane_has_tile(search->lane, col + 1)) {
    return true;
  }
  const uint32_t next_node_index =
      kwg_node_arc_index_prefetch(node, search->kwg);
  return next_node_index != 0 && col + 1 < BOARD_DIM &&
         lane_has_word_right(search, next_node_index, col + 1);
}

// Whether a word takes one of the nodes from node_index on for col.
static bool lane_has_word_right(LaneSearch *search, uint32_t node_index,
                                int col) {
  if (lane_has_tile(search->lane, col)) {
    const uint32_t node =
        find_sibling_node(search->kwg, node_index, search->lane->letters[col]);
    return node != 0 && lane_has_word_right_of(search, node, col);
  }
  const uint64_t letters = tile_pool_get_letters(search->pool);
  const uint64_t siblings = kwg_get_sibling_tiles(search->kwg)[node_index];
  uint64_t next_letters = letters & siblings;
  for (uint32_t node_idx = node_index; next_letters != 0; node_idx++) {
    const uint32_t node = kwg_node(search->kwg, node_idx);
    const MachineLetter ml = kwg_node_tile(node);
    if ((next_letters & letter_bit(ml)) != 0) {
      next_letters &= ~letter_bit(ml);
      const MachineLetter tile = tile_pool_take(search->pool, ml);
      const bool has_word = lane_has_word_right_of(search, node, col);
      tile_pool_return(search->pool, tile);
      if (has_word) {
        return true;
      }
    }
  }
  return false;
}

static bool lane_has_word_left(LaneSearch *search, uint32_t node_index,
                               int col);

// Whether a word takes the letter of node on col, the leftmost square so far.
static inline bool lane_has_word_left_of(LaneSearch *search, uint32_t node,
                                         int col) {
  const uint32_t next_node_index =
      kwg_node_arc_index_prefetch(node, search->kwg);
  if (!lane_has_tile(search->lane, col - 1)) {
    if (kwg_node_accepts(node)) {
      return true;
    }
    if (next_node_index != 0 && search->right_col < BOARD_DIM) {
      const uint32_t suffix_node_index = kwg_node_arc_index_prefetch(
          find_sibling_node(search->kwg, next_node_index,
                            SEPARATION_MACHINE_LETTER),
          search->kwg);
      if (suffix_node_index != 0 &&
          lane_has_word_right(search, suffix_node_index, search->right_col)) {
        return true;
      }
    }
  }
  return next_node_index != 0 && col > 0 &&
         lane_has_word_left(search, next_node_index, col - 1);
}

// Whether a word takes one of the nodes from node_index on for col.
static bool lane_has_word_left(LaneSearch *search, uint32_t node_index,
                               int col) {
  if (lane_has_tile(search->lane, col)) {
    const uint32_t node =
        find_sibling_node(search->kwg, node_index, search->lane->letters[col]);
    return node != 0 && lane_has_word_left_of(search, node, col);
  }
  const uint64_t letters = tile_pool_get_letters(search->pool);
  const uint64_t siblings = kwg_get_sibling_tiles(search->kwg)[node_index];
  uint64_t next_letters = letters & siblings;
  for (uint32_t node_idx = node_index; next_letters != 0; node_idx++) {
    const uint32_t node = kwg_node(search->kwg, node_idx);
    const MachineLetter ml = kwg_node_tile(node);
    if ((next_letters & letter_bit(ml)) != 0) {
      next_letters &= ~letter_bit(ml);
      const MachineLetter tile = tile_pool_take(search->pool, ml);
      const bool has_word = lane_has_word_left_of(search, node, col);
      tile_pool_return(search->pool, tile);
      if (has_word) {
        return true;
      }
    }
  }
  return false;
}

// The letters that some word of the lane puts on col, an empty square next to
// one of its tiles. One word for each letter is enough, and the tiles rule out
// most letters without a search: it starts with the run of tiles to the right
// of col, or with the letter and then the run to the left.
static uint64_t lane_get_square_letters(LaneSearch *search, int col) {
  uint32_t node_index = kwg_get_root_node_index(search->kwg);
  search->right_col = col + 1;
  while (lane_has_tile(search->lane, search->right_col)) {
    search->right_col++;
  }
  for (int tile_col = search->right_col - 1; tile_col > col; tile_col--) {
    const uint32_t node = find_sibling_node(search->kwg, node_index,
                                            search->lane->letters[tile_col]);
    node_index = kwg_node_arc_index_prefetch(node, search->kwg);
    if (node_index == 0) {
      return 0;
    }
  }
  const uint64_t letters = tile_pool_get_letters(search->pool);
  uint64_t square_letters = 0;
  const uint64_t siblings = kwg_get_sibling_tiles(search->kwg)[node_index];
  uint64_t next_letters = letters & siblings;
  for (uint32_t node_idx = node_index; next_letters != 0; node_idx++) {
    const uint32_t node = kwg_node(search->kwg, node_idx);
    const MachineLetter ml = kwg_node_tile(node);
    if ((next_letters & letter_bit(ml)) != 0) {
      next_letters &= ~letter_bit(ml);
      const MachineLetter tile = tile_pool_take(search->pool, ml);
      if (lane_has_word_left_of(search, node, col)) {
        square_letters |= letter_bit(ml);
      }
      tile_pool_return(search->pool, tile);
    }
  }
  return square_letters;
}

static int max_nonplaythrough_spaces_in_rows(const BoardRows *board_rows) {
  int max_spaces = 0;
  for (int row_idx = 0; row_idx < board_rows->num_rows; row_idx++) {
    const int spaces =
        max_nonplaythrough_spaces_in_row(&board_rows->rows[row_idx]);
    if (spaces > max_spaces) {
      max_spaces = spaces;
    }
  }
  return max_spaces;
}

static const KWG *word_prune_get_kwg(const Game *game,
                                     const KWG *override_kwg) {
  if (override_kwg != NULL) {
    return override_kwg;
  }
  return player_get_kwg(
      game_get_player(game, game_get_player_on_turn_index(game)));
}

// Adds the words found in empty space, which the search finds in order and
// once each, and those found through tiles, which it does not, to
// possible_word_list, and destroys both lists.
static void word_prune_add_words(DictionaryWordList *empty_space_words,
                                 DictionaryWordList *playthrough_words,
                                 DictionaryWordList *possible_word_list) {
  DictionaryWordList *unique_playthrough_words = dictionary_word_list_create();
  dictionary_word_list_add_sorted_unique(playthrough_words,
                                         unique_playthrough_words);
  dictionary_word_list_destroy(playthrough_words);
  dictionary_word_list_add_merged(empty_space_words, unique_playthrough_words,
                                  possible_word_list);
  dictionary_word_list_destroy(unique_playthrough_words);
  dictionary_word_list_destroy(empty_space_words);
}

void generate_possible_words(const Game *game, const KWG *override_kwg,
                             DictionaryWordList *possible_word_list) {
  const KWG *kwg = word_prune_get_kwg(game, override_kwg);
  TilePool pool;
  tile_pool_fill(&pool, game);
  // actually direction-agnostic: both rows and columns together
  BoardRows *board_rows = board_rows_create(game);
  DictionaryWordList *empty_space_words = dictionary_word_list_create();
  DictionaryWordList *playthrough_words = dictionary_word_list_create();
  add_words_without_playthrough(kwg, &pool,
                                max_nonplaythrough_spaces_in_rows(board_rows),
                                empty_space_words);
  LaneSearch search = {
      .kwg = kwg, .pool = &pool, .word_list = playthrough_words};
  memset(search.square_letters, 0xFF, sizeof(search.square_letters));
  for (int row_idx = 0; row_idx < board_rows->num_rows; row_idx++) {
    search.lane = &board_rows->rows[row_idx];
    lane_add_words(&search);
  }
  board_rows_destroy(board_rows);

  word_prune_add_words(empty_space_words, playthrough_words,
                       possible_word_list);
}

// ---------------------------------------------------------------------------
// Cross-check-aware pruning. See word_prune.h.
// ---------------------------------------------------------------------------

enum { WORD_PRUNE_NUM_LANES = BOARD_DIM * 2 };

// The rows, by column, and then the columns, by row.
static BoardRows *all_lanes_create(const Game *game) {
  BoardRows *container = malloc_or_die(sizeof(BoardRows));
  const Board *board = game_get_board(game);
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      const MachineLetter unblanked =
          get_unblanked_machine_letter(board_get_letter(board, row, col));
      container->rows[row].letters[col] = unblanked;
      container->rows[BOARD_DIM + col].letters[row] = unblanked;
    }
  }
  container->num_rows = WORD_PRUNE_NUM_LANES;
  return container;
}

// Adds the words found in empty space to empty_space_words, in order and once
// each, and then those found through tiles to playthrough_words, neither.
static void
find_words_with_cross_checks(const Game *game, const KWG *override_kwg,
                             DictionaryWordList *empty_space_words,
                             DictionaryWordList *playthrough_words) {
  const KWG *kwg = word_prune_get_kwg(game, override_kwg);
  TilePool pool;
  tile_pool_fill(&pool, game);
  BoardRows *lanes = all_lanes_create(game);
  add_words_without_playthrough(
      kwg, &pool, max_nonplaythrough_spaces_in_rows(lanes), empty_space_words);

  // First, the letters that can be on each square next to a tile, as the
  // words of the lane that joins the two allow; any letter can be on the
  // others. Only the crossing lane's words are held to them. Nearly all of the
  // reduction comes from finding these sets once, without holding their own
  // words to the sets of other lanes: going on to a fixed point removes about
  // two percent more.
  LaneSearch search = {
      .kwg = kwg, .pool = &pool, .word_list = playthrough_words};
  uint64_t crossing_letters[WORD_PRUNE_NUM_LANES][BOARD_DIM];
  for (int lane = 0; lane < WORD_PRUNE_NUM_LANES; lane++) {
    search.lane = &lanes->rows[lane];
    const int crossing_pos = lane % BOARD_DIM;
    for (int pos = 0; pos < BOARD_DIM; pos++) {
      const int crossing_lane = lane < BOARD_DIM ? BOARD_DIM + pos : pos;
      const bool is_next_to_tile = !lane_has_tile(search.lane, pos) &&
                                   (lane_has_tile(search.lane, pos - 1) ||
                                    lane_has_tile(search.lane, pos + 1));
      crossing_letters[crossing_lane][crossing_pos] =
          is_next_to_tile ? lane_get_square_letters(&search, pos)
                          : ~UINT64_C(0);
    }
  }

  for (int lane = 0; lane < WORD_PRUNE_NUM_LANES; lane++) {
    search.lane = &lanes->rows[lane];
    memcpy(search.square_letters, crossing_letters[lane],
           sizeof(search.square_letters));
    lane_add_words(&search);
  }
  board_rows_destroy(lanes);
}

void generate_possible_words_with_cross_checks(
    const Game *game, const KWG *override_kwg,
    DictionaryWordList *possible_word_list) {
  DictionaryWordList *empty_space_words = dictionary_word_list_create();
  DictionaryWordList *playthrough_words = dictionary_word_list_create();
  find_words_with_cross_checks(game, override_kwg, empty_space_words,
                               playthrough_words);
  word_prune_add_words(empty_space_words, playthrough_words,
                       possible_word_list);
}

void generate_unsorted_possible_words_with_cross_checks(
    const Game *game, const KWG *override_kwg,
    DictionaryWordList *possible_word_list) {
  find_words_with_cross_checks(game, override_kwg, possible_word_list,
                               possible_word_list);
}
