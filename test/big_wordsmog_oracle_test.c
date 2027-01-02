#include "big_wordsmog_oracle_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/best_move_carry.h"
#include "../src/ent/board.h"
#include "../src/ent/bonus_square.h"
#include "../src/ent/dictionary_word.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/kwg.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/kwg_maker.h"
#include "../src/impl/move_gen.h"
#include "../src/str/move_string.h"
#include "../src/str/rack_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef MAGPIE_BIG

// A brute-force WordSmog move generator. It reads the words of a spelled word
// graph into a set of sorted-letter keys, and for a position it takes every
// placement (start square, direction and number of tiles), every choice of
// rack tiles and every designation of the blanks, looks up the sorted letters
// of the main word, and arranges the tiles in the best legal order.
//
// It calls none of the engine's word, cross set, scoring or evaluation code:
// from the engine come only the board's letters and bonus squares, the letter
// scores, the leave values and the counts of tiles.

enum {
  RACKS_PER_POSITION = 8,
  KEY_WORDS = 3,
  KEY_LETTERS = KEY_WORDS * 8,
  NUM_TILE_SETS = 1 << RACK_SIZE,
  // Shorter words cannot be played.
  MIN_WORD_LENGTH = 2,
  BLANKED_BIT = 0x80,
  // The largest list of plays asked of the generator under test. A rack with
  // more is only checked for its best play.
  MAX_LISTED_PLAYS = 1500000,
  // Room for exchanges, the pass, and plays that should not be there.
  EXTRA_LIST_CAPACITY = 5000,
  MAX_PRINTED_FAILURES = 10,
  MAX_CHECKED_ARRANGEMENT_TILES = 5,
  MAX_SMALL_RACK_TILES = 5,
  MAX_BLANKS = 4,
  MAX_TURNS = 200,
  // Longer lists are left out of the checks of the other ways to record plays.
  MAX_OTHER_RECORD_PLAYS = 50000,
  NUM_CARRY_BOARDS = 6,
  CARRY_BUCKETS = 256,
  // How many plays a game of dense boards takes the densest of.
  DENSE_PLAY_PICKS = 40,
  NUM_SPEC_FIELDS = 6,
};

static_assert(BOARD_DIM <= KEY_LETTERS, "a word must fit in a key");
static_assert(RACK_SIZE <= 8, "a play's tiles must fit in 64 bits");

#define INFEASIBLE INT64_MIN
// The best total is by equity, then by score.
#define EQUITY_UNIT (INT64_C(1) << 32)
#define OPENING_PENALTY_PER_MULTIPLE (-350)
#define NOT_GOING_OUT_PENALTY 10000

typedef struct SmogKey {
  uint64_t words[KEY_WORDS];
} SmogKey;

// A set of keys, open addressed. No key is all zero.
typedef struct SmogWordSet {
  SmogKey *keys;
  uint64_t slot_mask;
} SmogWordSet;

typedef struct OracleSquare {
  // ALPHABET_EMPTY_SQUARE_MARKER for an empty square.
  MachineLetter letter;
  bool is_brick;
  int letter_multiplier;
  int word_multiplier;
  // By the direction of the main word: the letters the perpendicular word
  // allows, whether there is one, and the score of its tiles on the board.
  uint64_t allowed_letters[2];
  bool has_cross_word[2];
  Equity cross_tiles_score[2];
} OracleSquare;

typedef struct OraclePlacement {
  uint8_t dir;
  // The main word's first square, and its length.
  uint8_t row;
  uint8_t col;
  uint8_t length;
  uint8_t num_tiles;
  uint8_t num_playthrough;
  // The empty squares, as offsets into the word.
  uint8_t offsets[RACK_SIZE];
  // The letters on the board, sorted.
  MachineLetter playthrough[BOARD_DIM];
  uint64_t allowed_letters[RACK_SIZE];
  // What a tile's score is multiplied by, in the main and the cross word.
  int multipliers[RACK_SIZE];
  // What a vowel costs here on an empty board.
  Equity vowel_penalties[RACK_SIZE];
  // What the play scores apart from its tiles.
  Equity fixed_score;
} OraclePlacement;

// A choice of rack tiles, with its blanks designated, whose letters make a
// word with some playthrough letters.
typedef struct OracleCandidate {
  // Sorted. A blank has BLANKED_BIT.
  MachineLetter tiles[RACK_SIZE];
  // Candidates of one choice of rack tiles, which differ only in what their
  // blanks are, share a number and are next to each other.
  int choice;
  // The part of the equity that comes from the tiles left.
  Equity leave_equity;
} OracleCandidate;

typedef struct OraclePlay {
  // Where the tiles go and which they are, blanks with their letters.
  uint32_t placement_key;
  uint64_t tiles_key;
  int placement_idx;
  Equity equity;
  Equity score;
  // In board order.
  MachineLetter tiles[RACK_SIZE];
} OraclePlay;

typedef struct OraclePlayList {
  OraclePlay *plays;
  int count;
  int capacity;
} OraclePlayList;

typedef struct Oracle {
  // Each player's words, and those of the player on turn.
  SmogWordSet word_sets[2];
  const SmogWordSet *word_set;
  int bits_in_tile_set[NUM_TILE_SETS];
  bool check_arrangements;

  // The position.
  const Game *game;
  const LetterDistribution *ld;
  int ld_size;
  const KLV *klv;
  bool sorts_by_equity;
  bool board_is_empty;
  int bag_count;
  int opp_rack_count;
  Equity opp_rack_score;
  Equity bingo_bonus;
  int rack_counts[MACHINE_LETTER_MAX_VALUE];
  int rack_total;
  OracleSquare squares[BOARD_DIM][BOARD_DIM];

  OraclePlacement *placements;
  int num_placements;
  OracleCandidate *candidates;
  int num_candidates;
  int candidates_capacity;
  int num_choices;

  // One play for each placement and set of tiles, blanks designated.
  OraclePlayList designated_plays;
  // One play for each placement and choice of rack tiles, best designation.
  OraclePlayList rack_plays;
  bool keep_designated_plays;
  // Every legal play, counting each arrangement.
  uint64_t num_arrangements;
  // The best move of any kind, by compare_moves.
  Move best_move;
} Oracle;

typedef struct OracleStats {
  int num_positions;
  int num_lists;
  int num_best;
  int num_best_exchanges;
  int num_lists_skipped;
  uint64_t num_plays_compared;
  uint64_t num_arrangements_compared;
  int num_other_records;
  int num_carried;
  int num_failures;
  int num_tie_break_failures;
} OracleStats;

static int min_int(int a, int b) { return a < b ? a : b; }

// The word set.

static uint64_t smog_key_hash(const SmogKey *key) {
  uint64_t hash = 0;
  for (int word_idx = 0; word_idx < KEY_WORDS; word_idx++) {
    hash = (hash ^ key->words[word_idx]) * UINT64_C(0x9E3779B97F4A7C15);
    hash ^= hash >> 32;
  }
  return hash;
}

static bool smog_keys_are_equal(const SmogKey *key_1, const SmogKey *key_2) {
  return key_1->words[0] == key_2->words[0] &&
         key_1->words[1] == key_2->words[1] &&
         key_1->words[2] == key_2->words[2];
}

static SmogKey smog_key_from_sorted_letters(const MachineLetter *letters,
                                            int length) {
  assert(length <= KEY_LETTERS);
  uint8_t bytes[KEY_LETTERS] = {0};
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    bytes[letter_idx] = letters[letter_idx];
  }
  SmogKey key;
  memcpy(key.words, bytes, sizeof(bytes));
  return key;
}

// The key's slot, or the empty slot where it would go.
static uint64_t word_set_find_slot(const SmogWordSet *word_set,
                                   const SmogKey *key) {
  uint64_t slot = smog_key_hash(key) & word_set->slot_mask;
  while (word_set->keys[slot].words[0] != 0 &&
         !smog_keys_are_equal(&word_set->keys[slot], key)) {
    slot = (slot + 1) & word_set->slot_mask;
  }
  return slot;
}

static void insert_sorted_letter(MachineLetter *letters, int length,
                                 MachineLetter ml) {
  int letter_idx = length;
  while (letter_idx > 0 && letters[letter_idx - 1] > ml) {
    letters[letter_idx] = letters[letter_idx - 1];
    letter_idx--;
  }
  letters[letter_idx] = ml;
}

static void word_set_load(SmogWordSet *word_set, const char *data_paths,
                          const char *lexicon) {
  ErrorStack *error_stack = error_stack_create();
  KWG *kwg = kwg_create(data_paths, lexicon, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("the oracle has no words: cannot load %s", lexicon);
  }
  error_stack_destroy(error_stack);
  DictionaryWordList *words = dictionary_word_list_create();
  kwg_write_words(kwg, kwg_get_dawg_root_node_index(kwg), words, NULL);
  const int num_words = dictionary_word_list_get_count(words);
  assert(num_words > 0);

  uint64_t num_slots = 1;
  while (num_slots < (uint64_t)num_words * 2) {
    num_slots *= 2;
  }
  word_set->keys = calloc_or_die(num_slots, sizeof(SmogKey));
  word_set->slot_mask = num_slots - 1;
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    const DictionaryWord *word = dictionary_word_list_get_word(words, word_idx);
    const int length = dictionary_word_get_length(word);
    if (length > BOARD_DIM) {
      continue;
    }
    MachineLetter letters[KEY_LETTERS];
    for (int letter_idx = 0; letter_idx < length; letter_idx++) {
      insert_sorted_letter(letters, letter_idx,
                           dictionary_word_get_word(word)[letter_idx]);
    }
    const SmogKey key = smog_key_from_sorted_letters(letters, length);
    word_set->keys[word_set_find_slot(word_set, &key)] = key;
  }
  dictionary_word_list_destroy(words);
  kwg_destroy(kwg);
}

// Whether two sorted runs of letters together make an anagram of a word.
static bool word_set_has_union(const SmogWordSet *word_set,
                               const MachineLetter *run_1, int length_1,
                               const MachineLetter *run_2, int length_2) {
  MachineLetter letters[KEY_LETTERS];
  const int length = length_1 + length_2;
  int idx_1 = 0;
  int idx_2 = 0;
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    if (idx_2 == length_2 ||
        (idx_1 < length_1 && run_1[idx_1] <= run_2[idx_2])) {
      letters[letter_idx] = run_1[idx_1++];
    } else {
      letters[letter_idx] = run_2[idx_2++];
    }
  }
  const SmogKey key = smog_key_from_sorted_letters(letters, length);
  return word_set->keys[word_set_find_slot(word_set, &key)].words[0] != 0;
}

// The position.

static bool square_is_open(const Oracle *oracle, int row, int col) {
  return !oracle->squares[row][col].is_brick;
}

static bool square_is_on_board(int row, int col) {
  return row >= 0 && row < BOARD_DIM && col >= 0 && col < BOARD_DIM;
}

static bool square_has_letter(const Oracle *oracle, int row, int col) {
  return square_is_on_board(row, col) && square_is_open(oracle, row, col) &&
         oracle->squares[row][col].letter != ALPHABET_EMPTY_SQUARE_MARKER;
}

static Equity oracle_tile_score(const Oracle *oracle, MachineLetter ml) {
  return ld_get_score(oracle->ld,
                      (ml & BLANKED_BIT) ? BLANK_MACHINE_LETTER : ml);
}

// Collects the letters from (row, col), not included, one way along the board.
static int oracle_collect_letters(const Oracle *oracle, int row, int col,
                                  int row_step, int col_step,
                                  MachineLetter *sorted_letters, int length,
                                  Equity *score) {
  int next_row = row + row_step;
  int next_col = col + col_step;
  while (square_has_letter(oracle, next_row, next_col)) {
    const MachineLetter ml = oracle->squares[next_row][next_col].letter;
    insert_sorted_letter(sorted_letters, length,
                         (MachineLetter)(ml & ~BLANKED_BIT));
    length++;
    *score += oracle_tile_score(oracle, ml);
    next_row += row_step;
    next_col += col_step;
  }
  return length;
}

static void oracle_load_cross_words(Oracle *oracle, int row, int col,
                                    int main_dir) {
  OracleSquare *square = &oracle->squares[row][col];
  const bool main_is_vertical = main_dir == BOARD_VERTICAL_DIRECTION;
  const int row_step = main_is_vertical ? 0 : 1;
  const int col_step = main_is_vertical ? 1 : 0;
  MachineLetter letters[KEY_LETTERS];
  Equity score = 0;
  int length = oracle_collect_letters(oracle, row, col, -row_step, -col_step,
                                      letters, 0, &score);
  length = oracle_collect_letters(oracle, row, col, row_step, col_step, letters,
                                  length, &score);
  square->has_cross_word[main_dir] = length > 0;
  square->cross_tiles_score[main_dir] = score;
  square->allowed_letters[main_dir] = 0;
  for (int ml = 1; ml < oracle->ld_size; ml++) {
    const MachineLetter letter = (MachineLetter)ml;
    if (length == 0 ||
        word_set_has_union(oracle->word_set, letters, length, &letter, 1)) {
      square->allowed_letters[main_dir] |= UINT64_C(1) << ml;
    }
  }
}

static void oracle_load_position(Oracle *oracle, const Game *game,
                                 move_sort_t sort_type) {
  const Board *board = game_get_board(game);
  assert(!board_get_transposed(board));
  const int player_idx = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, player_idx);
  const Rack *rack = player_get_rack(player);
  const Rack *opp_rack = player_get_rack(game_get_player(game, 1 - player_idx));
  // Each would add a term that the oracle does not have.
  assert(player_get_pat(player) == NULL);
  assert(player_get_peg_adjust(player) == NULL);
  assert(player_get_pool_shift_table(player) == NULL);
  oracle->game = game;
  oracle->word_set = &oracle->word_sets[player_idx];
  oracle->ld = game_get_ld(game);
  oracle->ld_size = ld_get_size(oracle->ld);
  oracle->klv = player_get_klv(player);
  oracle->sorts_by_equity = sort_type == MOVE_SORT_EQUITY;
  oracle->bag_count = bag_get_letters(game_get_bag(game));
  oracle->bingo_bonus = game_get_bingo_bonus(game);
  oracle->rack_total = 0;
  oracle->opp_rack_count = 0;
  oracle->opp_rack_score = 0;
  for (int ml = 0; ml < oracle->ld_size; ml++) {
    oracle->rack_counts[ml] = rack_get_letter(rack, (MachineLetter)ml);
    oracle->rack_total += oracle->rack_counts[ml];
    const int opp_count = rack_get_letter(opp_rack, (MachineLetter)ml);
    oracle->opp_rack_count += opp_count;
    oracle->opp_rack_score +=
        opp_count * ld_get_score(oracle->ld, (MachineLetter)ml);
  }
  assert(oracle->rack_total <= RACK_SIZE);

  oracle->board_is_empty = true;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      OracleSquare *square = &oracle->squares[row][col];
      const BonusSquare bonus_square = board_get_bonus_square(board, row, col);
      square->is_brick = bonus_square_is_brick(bonus_square);
      square->letter = board_get_letter(board, row, col);
      square->letter_multiplier =
          bonus_square_get_letter_multiplier(bonus_square);
      square->word_multiplier = bonus_square_get_word_multiplier(bonus_square);
      if (square_has_letter(oracle, row, col)) {
        oracle->board_is_empty = false;
      }
    }
  }
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      for (int dir = 0; dir < 2; dir++) {
        oracle_load_cross_words(oracle, row, col, dir);
      }
    }
  }
}

// The placements.

// Whether a vertical opening play is a horizontal one with the board turned
// over, in which case the generator leaves it out.
static bool oracle_opening_is_symmetric(const Oracle *oracle, int start_row,
                                        int start_col) {
  if (start_row != start_col) {
    return false;
  }
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      const OracleSquare *square = &oracle->squares[row][col];
      const OracleSquare *mirror = &oracle->squares[col][row];
      if (square->is_brick != mirror->is_brick ||
          square->letter_multiplier != mirror->letter_multiplier ||
          square->word_multiplier != mirror->word_multiplier) {
        return false;
      }
    }
  }
  return true;
}

// The first move's equity loses 0.35 points for each vowel next to a bonus
// square, for each multiple over one, on both sides of the word's lane.
static Equity oracle_vowel_penalty(const Oracle *oracle, int row, int col,
                                   int dir) {
  if (!oracle->board_is_empty || !oracle->sorts_by_equity) {
    return 0;
  }
  Equity penalty = 0;
  for (int side = -1; side <= 1; side += 2) {
    const int side_row = dir == BOARD_VERTICAL_DIRECTION ? row : row + side;
    const int side_col = dir == BOARD_VERTICAL_DIRECTION ? col + side : col;
    if (!square_is_on_board(side_row, side_col) ||
        !square_is_open(oracle, side_row, side_col)) {
      continue;
    }
    const OracleSquare *square = &oracle->squares[side_row][side_col];
    penalty += OPENING_PENALTY_PER_MULTIPLE *
               (square->letter_multiplier + square->word_multiplier - 2);
  }
  return penalty;
}

// Adds the placements whose main word starts at (row, col).
static void oracle_add_placements_from(Oracle *oracle, int row, int col,
                                       int dir, int start_row, int start_col) {
  const int row_step = dir == BOARD_VERTICAL_DIRECTION ? 1 : 0;
  const int col_step = 1 - row_step;
  if (!square_is_open(oracle, row, col) ||
      square_has_letter(oracle, row - row_step, col - col_step)) {
    return;
  }
  OraclePlacement placement = {
      .dir = (uint8_t)dir, .row = (uint8_t)row, .col = (uint8_t)col};
  Equity playthrough_score = 0;
  Equity cross_scores = 0;
  int word_multiplier = 1;
  bool is_connected = false;
  int letter_multipliers[RACK_SIZE] = {0};
  int cross_word_multipliers[RACK_SIZE] = {0};
  for (int offset = 0;; offset++) {
    const int next_row = row + offset * row_step;
    const int next_col = col + offset * col_step;
    if (!square_is_on_board(next_row, next_col) ||
        !square_is_open(oracle, next_row, next_col)) {
      break;
    }
    const OracleSquare *square = &oracle->squares[next_row][next_col];
    placement.length++;
    if (square_has_letter(oracle, next_row, next_col)) {
      insert_sorted_letter(placement.playthrough, placement.num_playthrough,
                           (MachineLetter)(square->letter & ~BLANKED_BIT));
      placement.num_playthrough++;
      playthrough_score += oracle_tile_score(oracle, square->letter);
      is_connected = true;
    } else {
      if (placement.num_tiles == oracle->rack_total) {
        break;
      }
      const int tile_idx = placement.num_tiles++;
      placement.offsets[tile_idx] = (uint8_t)offset;
      placement.allowed_letters[tile_idx] = square->allowed_letters[dir];
      placement.vowel_penalties[tile_idx] =
          oracle_vowel_penalty(oracle, next_row, next_col, dir);
      letter_multipliers[tile_idx] = square->letter_multiplier;
      cross_word_multipliers[tile_idx] =
          square->has_cross_word[dir] ? square->word_multiplier : 0;
      word_multiplier *= square->word_multiplier;
      cross_scores += square->cross_tiles_score[dir] * square->word_multiplier;
      if (square->has_cross_word[dir] ||
          (oracle->board_is_empty && next_row == start_row &&
           next_col == start_col)) {
        is_connected = true;
      }
    }
    if (square_has_letter(oracle, next_row + row_step, next_col + col_step) ||
        placement.num_tiles == 0 || placement.length < MIN_WORD_LENGTH ||
        !is_connected) {
      continue;
    }
    // A single tile that makes a word both ways is one play, not two.
    if (dir == BOARD_VERTICAL_DIRECTION && placement.num_tiles == 1 &&
        cross_word_multipliers[0] > 0) {
      continue;
    }
    placement.fixed_score = playthrough_score * word_multiplier + cross_scores;
    if (placement.num_tiles == RACK_SIZE) {
      placement.fixed_score += oracle->bingo_bonus;
    }
    for (int tile_idx = 0; tile_idx < placement.num_tiles; tile_idx++) {
      placement.multipliers[tile_idx] =
          letter_multipliers[tile_idx] *
          (word_multiplier + cross_word_multipliers[tile_idx]);
    }
    assert(oracle->num_placements < 2 * BOARD_DIM * BOARD_DIM * RACK_SIZE);
    oracle->placements[oracle->num_placements++] = placement;
  }
}

static int compare_placement_playthroughs(const OraclePlacement *placement_1,
                                          const OraclePlacement *placement_2) {
  if (placement_1->num_tiles != placement_2->num_tiles) {
    return placement_1->num_tiles - placement_2->num_tiles;
  }
  if (placement_1->num_playthrough != placement_2->num_playthrough) {
    return placement_1->num_playthrough - placement_2->num_playthrough;
  }
  return memcmp(placement_1->playthrough, placement_2->playthrough,
                placement_1->num_playthrough * sizeof(MachineLetter));
}

static int compare_placements_for_sort(const void *left, const void *right) {
  return compare_placement_playthroughs((const OraclePlacement *)left,
                                        (const OraclePlacement *)right);
}

static void oracle_load_placements(Oracle *oracle) {
  oracle->num_placements = 0;
  const Board *board = game_get_board(oracle->game);
  const int start_row = board_get_start_coord(board, 0);
  const int start_col = board_get_start_coord(board, 1);
  const bool only_horizontal =
      oracle->board_is_empty &&
      oracle_opening_is_symmetric(oracle, start_row, start_col);
  for (int dir = 0; dir < (only_horizontal ? 1 : 2); dir++) {
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        oracle_add_placements_from(oracle, row, col, dir, start_row, start_col);
      }
    }
  }
  qsort(oracle->placements, oracle->num_placements, sizeof(OraclePlacement),
        compare_placements_for_sort);
}

// The candidates.

typedef struct ChoiceBuilder {
  const OraclePlacement *placement;
  // The tiles chosen that are not blanks, sorted.
  MachineLetter naturals[RACK_SIZE];
  int num_naturals;
  // Those with the playthrough letters, sorted.
  MachineLetter known_letters[KEY_LETTERS];
  int num_known_letters;
  MachineLetter blank_letters[RACK_SIZE];
  int num_blanks;
  Equity leave_equity;
} ChoiceBuilder;

static void oracle_designate_blanks(Oracle *oracle, ChoiceBuilder *builder,
                                    int blank_idx, int min_ml) {
  if (blank_idx < builder->num_blanks) {
    for (int ml = min_ml; ml < oracle->ld_size; ml++) {
      builder->blank_letters[blank_idx] = (MachineLetter)ml;
      oracle_designate_blanks(oracle, builder, blank_idx + 1, ml);
    }
    return;
  }
  if (!word_set_has_union(oracle->word_set, builder->known_letters,
                          builder->num_known_letters, builder->blank_letters,
                          builder->num_blanks)) {
    return;
  }
  if (oracle->num_candidates == oracle->candidates_capacity) {
    oracle->candidates_capacity = oracle->candidates_capacity * 2 + 1024;
    oracle->candidates =
        realloc_or_die(oracle->candidates,
                       oracle->candidates_capacity * sizeof(OracleCandidate));
  }
  OracleCandidate *candidate = &oracle->candidates[oracle->num_candidates++];
  *candidate = (OracleCandidate){.choice = oracle->num_choices,
                                 .leave_equity = builder->leave_equity};
  memcpy(candidate->tiles, builder->naturals, sizeof(builder->naturals));
  for (int tile_idx = 0; tile_idx < builder->num_blanks; tile_idx++) {
    candidate->tiles[builder->num_naturals + tile_idx] =
        (MachineLetter)(builder->blank_letters[tile_idx] | BLANKED_BIT);
  }
}

// What the tiles left on the rack add to a play's equity.
static Equity oracle_get_leave_equity(const Oracle *oracle,
                                      const ChoiceBuilder *builder) {
  if (!oracle->sorts_by_equity) {
    return 0;
  }
  Rack leave;
  rack_set_dist_size_and_reset(&leave, oracle->ld_size);
  Equity leave_score = 0;
  int leave_total = 0;
  for (int ml = 0; ml < oracle->ld_size; ml++) {
    int count = oracle->rack_counts[ml];
    if (ml == BLANK_MACHINE_LETTER) {
      count -= builder->num_blanks;
    }
    for (int tile_idx = 0; tile_idx < builder->num_naturals; tile_idx++) {
      if (builder->naturals[tile_idx] == ml) {
        count--;
      }
    }
    assert(count >= 0);
    rack_add_letters(&leave, (MachineLetter)ml, count);
    leave_score += count * ld_get_score(oracle->ld, (MachineLetter)ml);
    leave_total += count;
  }
  if (oracle->bag_count > 0) {
    return leave_total == 0 ? 0 : klv_get_leave_value(oracle->klv, &leave);
  }
  if (leave_total == 0) {
    return 2 * oracle->opp_rack_score;
  }
  return -2 * leave_score - NOT_GOING_OUT_PENALTY;
}

// Takes each number of each letter from ml on, then blanks for the rest.
static void oracle_choose_tiles(Oracle *oracle, ChoiceBuilder *builder,
                                int ml) {
  const int num_tiles = builder->placement->num_tiles;
  if (ml == oracle->ld_size) {
    builder->num_blanks = num_tiles - builder->num_naturals;
    if (builder->num_blanks > oracle->rack_counts[BLANK_MACHINE_LETTER]) {
      return;
    }
    builder->num_known_letters = builder->placement->num_playthrough;
    memcpy(builder->known_letters, builder->placement->playthrough,
           sizeof(builder->placement->playthrough));
    for (int tile_idx = 0; tile_idx < builder->num_naturals; tile_idx++) {
      insert_sorted_letter(builder->known_letters, builder->num_known_letters,
                           builder->naturals[tile_idx]);
      builder->num_known_letters++;
    }
    builder->leave_equity = oracle_get_leave_equity(oracle, builder);
    oracle_designate_blanks(oracle, builder, 0, 1);
    oracle->num_choices++;
    return;
  }
  const int num_naturals = builder->num_naturals;
  oracle_choose_tiles(oracle, builder, ml + 1);
  for (int count = 1; count <= oracle->rack_counts[ml]; count++) {
    if (num_naturals + count > num_tiles) {
      break;
    }
    builder->naturals[num_naturals + count - 1] = (MachineLetter)ml;
    builder->num_naturals = num_naturals + count;
    oracle_choose_tiles(oracle, builder, ml + 1);
  }
  builder->num_naturals = num_naturals;
}

static void oracle_load_candidates(Oracle *oracle,
                                   const OraclePlacement *placement) {
  oracle->num_candidates = 0;
  oracle->num_choices = 0;
  ChoiceBuilder builder = {.placement = placement};
  oracle_choose_tiles(oracle, &builder, 1);
}

// The arrangements.

typedef struct OracleArrangement {
  // Equity times EQUITY_UNIT plus score, or INFEASIBLE.
  int64_t value;
  MachineLetter tiles[RACK_SIZE];
  uint64_t num_arrangements;
} OracleArrangement;

static int64_t oracle_tile_value(const Oracle *oracle,
                                 const OraclePlacement *placement,
                                 int square_idx, MachineLetter tile) {
  const MachineLetter letter = (MachineLetter)(tile & ~BLANKED_BIT);
  if ((placement->allowed_letters[square_idx] & (UINT64_C(1) << letter)) == 0) {
    return INFEASIBLE;
  }
  const Equity score =
      oracle_tile_score(oracle, tile) * placement->multipliers[square_idx];
  Equity equity = score;
  if (ld_get_is_vowel(oracle->ld, letter)) {
    equity += placement->vowel_penalties[square_idx];
  }
  return (int64_t)equity * EQUITY_UNIT + score;
}

// Tries every order, to check oracle_arrange on small plays.
static void oracle_arrange_by_permuting(
    const Oracle *oracle, const OraclePlacement *placement,
    const MachineLetter *tiles, int square_idx, int used_tiles, int64_t value,
    MachineLetter *arranged_tiles, OracleArrangement *best) {
  const int num_tiles = placement->num_tiles;
  if (square_idx == num_tiles) {
    best->num_arrangements++;
    // Orders come smallest first, so the first of equals is the smallest.
    if (best->value == INFEASIBLE || value > best->value) {
      best->value = value;
      memcpy(best->tiles, arranged_tiles, num_tiles * sizeof(MachineLetter));
    }
    return;
  }
  int last_tile = -1;
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    if ((used_tiles & (1 << tile_idx)) != 0 || tiles[tile_idx] == last_tile) {
      continue;
    }
    last_tile = tiles[tile_idx];
    const int64_t tile_value =
        oracle_tile_value(oracle, placement, square_idx, tiles[tile_idx]);
    if (tile_value == INFEASIBLE) {
      continue;
    }
    arranged_tiles[square_idx] = tiles[tile_idx];
    oracle_arrange_by_permuting(oracle, placement, tiles, square_idx + 1,
                                used_tiles | (1 << tile_idx),
                                value + tile_value, arranged_tiles, best);
  }
}

// The best legal order of the tiles, the smallest of equals, and how many
// legal orders there are. For each set of tiles, finds the best way to fill
// the last squares with it.
static void oracle_arrange(const Oracle *oracle,
                           const OraclePlacement *placement,
                           const MachineLetter *tiles,
                           OracleArrangement *arrangement) {
  const int num_tiles = placement->num_tiles;
  int64_t values[NUM_TILE_SETS];
  uint64_t counts[NUM_TILE_SETS];
  int first_tiles[NUM_TILE_SETS];
  int64_t tile_values[RACK_SIZE][RACK_SIZE];
  for (int square_idx = 0; square_idx < num_tiles; square_idx++) {
    for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
      tile_values[square_idx][tile_idx] =
          oracle_tile_value(oracle, placement, square_idx, tiles[tile_idx]);
    }
  }
  values[0] = 0;
  counts[0] = 1;
  first_tiles[0] = 0;
  const int all_tiles = (1 << num_tiles) - 1;
  for (int tile_set = 1; tile_set <= all_tiles; tile_set++) {
    values[tile_set] = INFEASIBLE;
    counts[tile_set] = 0;
    first_tiles[tile_set] = 0;
    const int square_idx = num_tiles - oracle->bits_in_tile_set[tile_set];
    for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
      if ((tile_set & (1 << tile_idx)) == 0 ||
          tile_values[square_idx][tile_idx] == INFEASIBLE) {
        continue;
      }
      // Of equal tiles, take the first.
      if (tile_idx > 0 && tiles[tile_idx - 1] == tiles[tile_idx] &&
          (tile_set & (1 << (tile_idx - 1))) != 0) {
        continue;
      }
      const int rest = tile_set & ~(1 << tile_idx);
      if (values[rest] == INFEASIBLE) {
        continue;
      }
      counts[tile_set] += counts[rest];
      const int64_t value = values[rest] + tile_values[square_idx][tile_idx];
      if (values[tile_set] == INFEASIBLE || value > values[tile_set]) {
        values[tile_set] = value;
        first_tiles[tile_set] = tile_idx;
      }
    }
  }
  arrangement->value = values[all_tiles];
  arrangement->num_arrangements = counts[all_tiles];
  if (arrangement->value != INFEASIBLE) {
    int tile_set = all_tiles;
    for (int square_idx = 0; square_idx < num_tiles; square_idx++) {
      const int tile_idx = first_tiles[tile_set];
      arrangement->tiles[square_idx] = tiles[tile_idx];
      tile_set &= ~(1 << tile_idx);
    }
  }
  if (oracle->check_arrangements &&
      num_tiles <= MAX_CHECKED_ARRANGEMENT_TILES) {
    OracleArrangement permuted = {.value = INFEASIBLE};
    MachineLetter arranged_tiles[RACK_SIZE];
    oracle_arrange_by_permuting(oracle, placement, tiles, 0, 0, 0,
                                arranged_tiles, &permuted);
    assert(permuted.value == arrangement->value);
    assert(permuted.num_arrangements == arrangement->num_arrangements);
    if (arrangement->value != INFEASIBLE) {
      assert(memcmp(permuted.tiles, arrangement->tiles,
                    num_tiles * sizeof(MachineLetter)) == 0);
    }
  }
}

// The plays.

static uint32_t make_placement_key(int dir, int row, int col, int num_tiles) {
  // A single tile is one play whichever way its word is read.
  const int key_dir = num_tiles == 1 ? 0 : dir;
  return ((uint32_t)key_dir << 24) | ((uint32_t)row << 16) |
         ((uint32_t)col << 8) | (uint32_t)num_tiles;
}

static uint64_t make_tiles_key(const MachineLetter *tiles, int num_tiles,
                               bool with_blank_letters) {
  MachineLetter sorted_tiles[RACK_SIZE];
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    MachineLetter tile = tiles[tile_idx];
    if (!with_blank_letters && (tile & BLANKED_BIT)) {
      tile = BLANKED_BIT;
    }
    insert_sorted_letter(sorted_tiles, tile_idx, tile);
  }
  uint64_t key = 0;
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    key = (key << 8) | sorted_tiles[tile_idx];
  }
  return key;
}

static uint32_t oracle_placement_key(const OraclePlacement *placement) {
  const int offset = placement->offsets[0];
  const bool is_vertical = placement->dir == BOARD_VERTICAL_DIRECTION;
  return make_placement_key(
      placement->dir, placement->row + (is_vertical ? offset : 0),
      placement->col + (is_vertical ? 0 : offset), placement->num_tiles);
}

static OraclePlay *play_list_add(OraclePlayList *list) {
  if (list->count == list->capacity) {
    list->capacity = list->capacity * 2 + 1024;
    list->plays =
        realloc_or_die(list->plays, list->capacity * sizeof(OraclePlay));
  }
  return &list->plays[list->count++];
}

static int compare_plays_by_key(const void *left, const void *right) {
  const OraclePlay *play_1 = (const OraclePlay *)left;
  const OraclePlay *play_2 = (const OraclePlay *)right;
  if (play_1->placement_key != play_2->placement_key) {
    return play_1->placement_key < play_2->placement_key ? -1 : 1;
  }
  if (play_1->tiles_key != play_2->tiles_key) {
    return play_1->tiles_key < play_2->tiles_key ? -1 : 1;
  }
  return 0;
}

static void play_list_sort(OraclePlayList *list) {
  if (list->count == 0) {
    return;
  }
  qsort(list->plays, list->count, sizeof(OraclePlay), compare_plays_by_key);
  for (int play_idx = 1; play_idx < list->count; play_idx++) {
    assert(compare_plays_by_key(&list->plays[play_idx - 1],
                                &list->plays[play_idx]) < 0);
  }
}

// Whether play_1 is better than play_2 with the same placement.
static bool play_is_better(const OraclePlay *play_1, const OraclePlay *play_2,
                           int num_tiles) {
  if (play_1->equity != play_2->equity) {
    return play_1->equity > play_2->equity;
  }
  if (play_1->score != play_2->score) {
    return play_1->score > play_2->score;
  }
  return memcmp(play_1->tiles, play_2->tiles,
                num_tiles * sizeof(MachineLetter)) < 0;
}

static void oracle_play_to_move(const Oracle *oracle, const OraclePlay *play,
                                Move *move) {
  const OraclePlacement *placement = &oracle->placements[play->placement_idx];
  move_set_type(move, GAME_EVENT_TILE_PLACEMENT_MOVE);
  move_set_equity(move, play->equity);
  move_set_score(move, play->score);
  move_set_row_start(move, placement->row);
  move_set_col_start(move, placement->col);
  move_set_dir(move, placement->dir);
  move_set_tiles_played(move, placement->num_tiles);
  move_set_tiles_length(move, placement->length);
  for (int offset = 0; offset < placement->length; offset++) {
    move_set_tile(move, PLAYED_THROUGH_MARKER, offset);
  }
  for (int tile_idx = 0; tile_idx < placement->num_tiles; tile_idx++) {
    move_set_tile(move, play->tiles[tile_idx], placement->offsets[tile_idx]);
  }
}

static void oracle_offer_best_move(Oracle *oracle, const Move *move) {
  if (compare_moves(move, &oracle->best_move, true) == 1) {
    oracle->best_move = *move;
  }
}

static void oracle_add_plays_at_placement(Oracle *oracle, int placement_idx) {
  const OraclePlacement *placement = &oracle->placements[placement_idx];
  const int num_tiles = placement->num_tiles;
  int last_choice = -1;
  for (int candidate_idx = 0; candidate_idx < oracle->num_candidates;
       candidate_idx++) {
    const OracleCandidate *candidate = &oracle->candidates[candidate_idx];
    OracleArrangement arrangement;
    oracle_arrange(oracle, placement, candidate->tiles, &arrangement);
    if (arrangement.value == INFEASIBLE) {
      continue;
    }
    oracle->num_arrangements += arrangement.num_arrangements;
    const Equity tiles_score = (Equity)(arrangement.value & UINT32_MAX);
    const Equity tiles_equity =
        (Equity)((arrangement.value - tiles_score) / EQUITY_UNIT);
    OraclePlay play = {
        .placement_key = oracle_placement_key(placement),
        .tiles_key = make_tiles_key(arrangement.tiles, num_tiles, true),
        .placement_idx = placement_idx,
        .equity =
            tiles_equity + placement->fixed_score + candidate->leave_equity,
        .score = tiles_score + placement->fixed_score,
    };
    memcpy(play.tiles, arrangement.tiles, num_tiles * sizeof(MachineLetter));
    if (oracle->keep_designated_plays) {
      *play_list_add(&oracle->designated_plays) = play;
    }
    play.tiles_key = make_tiles_key(arrangement.tiles, num_tiles, false);
    if (candidate->choice != last_choice) {
      *play_list_add(&oracle->rack_plays) = play;
      last_choice = candidate->choice;
    } else {
      OraclePlay *best_play =
          &oracle->rack_plays.plays[oracle->rack_plays.count - 1];
      if (play_is_better(&play, best_play, num_tiles)) {
        *best_play = play;
      }
    }
  }
}

// Offers every exchange as the best move.
static void oracle_add_exchanges(Oracle *oracle, Move *move, Rack *leave,
                                 int ml) {
  if (ml == oracle->ld_size) {
    const int num_tiles = move_get_tiles_played(move);
    if (num_tiles == 0) {
      return;
    }
    Equity equity = 0;
    if (oracle->sorts_by_equity && !rack_is_empty(leave)) {
      equity = klv_get_leave_value(oracle->klv, leave);
    }
    move_set_equity(move, equity);
    oracle_offer_best_move(oracle, move);
    return;
  }
  const int num_tiles = move_get_tiles_played(move);
  for (int count = 0; count <= oracle->rack_counts[ml]; count++) {
    if (count > 0) {
      move_set_tile(move, (MachineLetter)ml, num_tiles + count - 1);
    }
    move_set_tiles_played(move, num_tiles + count);
    move_set_tiles_length(move, num_tiles + count);
    rack_add_letters(leave, (MachineLetter)ml, oracle->rack_counts[ml] - count);
    oracle_add_exchanges(oracle, move, leave, ml + 1);
    rack_take_letters(leave, (MachineLetter)ml,
                      oracle->rack_counts[ml] - count);
  }
  move_set_tiles_played(move, num_tiles);
  move_set_tiles_length(move, num_tiles);
}

static void oracle_generate(Oracle *oracle, const Game *game,
                            move_sort_t sort_type, bool keep_designated_plays) {
  oracle_load_position(oracle, game, sort_type);
  oracle_load_placements(oracle);
  oracle->keep_designated_plays = keep_designated_plays;
  oracle->designated_plays.count = 0;
  oracle->rack_plays.count = 0;
  oracle->num_arrangements = 0;
  for (int placement_idx = 0; placement_idx < oracle->num_placements;
       placement_idx++) {
    if (placement_idx == 0 || compare_placement_playthroughs(
                                  &oracle->placements[placement_idx - 1],
                                  &oracle->placements[placement_idx]) != 0) {
      oracle_load_candidates(oracle, &oracle->placements[placement_idx]);
    }
    oracle_add_plays_at_placement(oracle, placement_idx);
  }
  play_list_sort(&oracle->designated_plays);
  play_list_sort(&oracle->rack_plays);

  move_set_as_pass(&oracle->best_move);
  move_set_equity(&oracle->best_move, EQUITY_PASS_VALUE);
  Move move;
  for (int play_idx = 0; play_idx < oracle->rack_plays.count; play_idx++) {
    oracle_play_to_move(oracle, &oracle->rack_plays.plays[play_idx], &move);
    oracle_offer_best_move(oracle, &move);
  }
  // An exchange needs a full rack's worth of tiles in the bag, counting any
  // the opponent has yet to draw.
  if (oracle->bag_count + oracle->opp_rack_count >= 2 * RACK_SIZE) {
    move_set_type(&move, GAME_EVENT_EXCHANGE);
    move_set_score(&move, 0);
    move_set_row_start(&move, 0);
    move_set_col_start(&move, 0);
    move_set_dir(&move, BOARD_HORIZONTAL_DIRECTION);
    move_set_tiles_played(&move, 0);
    move_set_tiles_length(&move, 0);
    Rack leave;
    rack_set_dist_size_and_reset(&leave, oracle->ld_size);
    oracle_add_exchanges(oracle, &move, &leave, 0);
  }
}

static Oracle *oracle_create(const char *data_paths, const char *lexicon) {
  Oracle *oracle = calloc_or_die(1, sizeof(Oracle));
  // Two lexica, one for each player, are joined by a plus sign.
  StringSplitter *lexica = split_string(lexicon, '+', true);
  const int num_lexica = string_splitter_get_number_of_items(lexica);
  assert(num_lexica == 1 || num_lexica == 2);
  for (int player_idx = 0; player_idx < num_lexica; player_idx++) {
    word_set_load(&oracle->word_sets[player_idx], data_paths,
                  string_splitter_get_item(lexica, player_idx));
  }
  if (num_lexica == 1) {
    oracle->word_sets[1] = oracle->word_sets[0];
  }
  string_splitter_destroy(lexica);
  for (int tile_set = 1; tile_set < NUM_TILE_SETS; tile_set++) {
    oracle->bits_in_tile_set[tile_set] =
        oracle->bits_in_tile_set[tile_set / 2] + tile_set % 2;
  }
  oracle->placements = malloc_or_die(sizeof(OraclePlacement) * 2 * BOARD_DIM *
                                     BOARD_DIM * RACK_SIZE);
  return oracle;
}

static void oracle_destroy(Oracle *oracle) {
  if (oracle->word_sets[1].keys != oracle->word_sets[0].keys) {
    free(oracle->word_sets[1].keys);
  }
  free(oracle->word_sets[0].keys);
  free(oracle->placements);
  free(oracle->candidates);
  free(oracle->designated_plays.plays);
  free(oracle->rack_plays.plays);
  free(oracle);
}

// The comparison with generate_moves.

static void print_failure(OracleStats *stats, const Oracle *oracle,
                          const char *message, const Move *generated,
                          const Move *expected) {
  if (stats->num_failures + stats->num_tie_break_failures >
      MAX_PRINTED_FAILURES) {
    return;
  }
  const Board *board = game_get_board(oracle->game);
  StringBuilder *sb = string_builder_create();
  char *cgp = game_get_cgp(oracle->game, true);
  string_builder_add_formatted_string(sb, "%s\n  %s\n  rack ", message, cgp);
  string_builder_add_rack(
      sb,
      player_get_rack(game_get_player(
          oracle->game, game_get_player_on_turn_index(oracle->game))),
      oracle->ld, false);
  string_builder_add_formatted_string(
      sb, ", %d in bag, by %s", oracle->bag_count,
      oracle->sorts_by_equity ? "equity" : "score");
  const Move *moves[] = {generated, expected};
  const char *names[] = {"generated", "expected"};
  for (int move_idx = 0; move_idx < 2; move_idx++) {
    const Move *move = moves[move_idx];
    if (move == NULL) {
      continue;
    }
    string_builder_add_formatted_string(sb, "\n  %s: ", names[move_idx]);
    string_builder_add_move(sb, board, move, oracle->ld, true);
    string_builder_add_formatted_string(
        sb, " (score %d, equity %d, direction %d)", move_get_score(move),
        move_get_equity(move), move_get_dir(move));
  }
  printf("%s\n", string_builder_peek(sb));
  string_builder_destroy(sb);
  free(cgp);
}

static void add_failure(OracleStats *stats, const Oracle *oracle,
                        const char *message, const Move *generated,
                        const Move *expected) {
  stats->num_failures++;
  print_failure(stats, oracle, message, generated, expected);
}

static void add_tie_break_failure(OracleStats *stats, const Oracle *oracle,
                                  const char *message, const Move *generated,
                                  const Move *expected) {
  stats->num_tie_break_failures++;
  print_failure(stats, oracle, message, generated, expected);
}

static bool moves_are_same(const Move *move_1, const Move *move_2) {
  return compare_moves(move_1, move_2, true) == -1;
}

static void generate_with_engine(const Game *game, MoveList *move_list,
                                 move_record_t record_type,
                                 move_sort_t sort_type) {
  const MoveGenArgs args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = record_type,
      .move_sort_type = sort_type,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&args);
}

// Checks the generator's best move. The oracle must have been run on the same
// position and sort type.
static void compare_best_move(const Oracle *oracle, move_sort_t sort_type,
                              OracleStats *stats) {
  MoveList *move_list = move_list_create(1);
  generate_with_engine(oracle->game, move_list, MOVE_RECORD_BEST, sort_type);
  assert(move_list_get_count(move_list) == 1);
  const Move *generated = move_list_get_move(move_list, 0);
  const Move *expected = &oracle->best_move;
  stats->num_best++;
  if (move_get_type(expected) == GAME_EVENT_EXCHANGE) {
    stats->num_best_exchanges++;
  }
  if (move_get_equity(generated) != move_get_equity(expected) ||
      move_get_score(generated) != move_get_score(expected)) {
    add_failure(stats, oracle, "wrong best move", generated, expected);
  } else if (!moves_are_same(generated, expected)) {
    add_tie_break_failure(stats, oracle, "best move breaks a tie differently",
                          generated, expected);
  }
  move_list_destroy(move_list);
}

// The placement and tiles of a generated move, with its place in the list.
typedef struct ListedPlay {
  OraclePlay play;
  int list_idx;
} ListedPlay;

static int compare_listed_plays(const void *left, const void *right) {
  const ListedPlay *listed_1 = (const ListedPlay *)left;
  const ListedPlay *listed_2 = (const ListedPlay *)right;
  return compare_plays_by_key(&listed_1->play, &listed_2->play);
}

static ListedPlay listed_play_from_move(const Move *move, int list_idx,
                                        bool with_blank_letters) {
  ListedPlay listed = {.list_idx = list_idx};
  const bool is_vertical = move_get_dir(move) == BOARD_VERTICAL_DIRECTION;
  int num_tiles = 0;
  int first_offset = 0;
  for (int offset = 0; offset < move_get_tiles_length(move); offset++) {
    const MachineLetter tile = move_get_tile(move, offset);
    if (tile == PLAYED_THROUGH_MARKER) {
      continue;
    }
    if (num_tiles == 0) {
      first_offset = offset;
    }
    assert(num_tiles < RACK_SIZE);
    listed.play.tiles[num_tiles++] = tile;
  }
  assert(num_tiles == move_get_tiles_played(move));
  listed.play.placement_key = make_placement_key(
      move_get_dir(move),
      move_get_row_start(move) + (is_vertical ? first_offset : 0),
      move_get_col_start(move) + (is_vertical ? 0 : first_offset), num_tiles);
  listed.play.tiles_key =
      make_tiles_key(listed.play.tiles, num_tiles, with_blank_letters);
  listed.play.equity = move_get_equity(move);
  listed.play.score = move_get_score(move);
  return listed;
}

// Checks the generator's list of every play. A generator that lists every
// arrangement must list as many plays as the oracle counts. Any other must
// list one play for each placement and set of tiles, which must be its best;
// blanks with different letters may or may not make different sets.
static void compare_listed_moves(const Oracle *oracle, move_sort_t sort_type,
                                 bool lists_every_arrangement,
                                 OracleStats *stats) {
  assert(oracle->keep_designated_plays);
  const uint64_t num_expected_moves =
      lists_every_arrangement ? oracle->num_arrangements
                              : (uint64_t)oracle->designated_plays.count;
  if (num_expected_moves > MAX_LISTED_PLAYS) {
    stats->num_lists_skipped++;
    return;
  }
  stats->num_lists++;
  MoveList *move_list =
      move_list_create((int)num_expected_moves + EXTRA_LIST_CAPACITY);
  generate_with_engine(oracle->game, move_list, MOVE_RECORD_ALL, sort_type);
  const int num_moves = move_list_get_count(move_list);
  int num_listed = 0;
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    if (move_get_type(move_list_get_move(move_list, move_idx)) ==
        GAME_EVENT_TILE_PLACEMENT_MOVE) {
      num_listed++;
    }
  }
  const OraclePlayList *expected_plays = &oracle->designated_plays;
  bool with_blank_letters = true;
  if (!lists_every_arrangement && num_listed == oracle->rack_plays.count) {
    expected_plays = &oracle->rack_plays;
    with_blank_letters = false;
  }
  const uint64_t num_expected_listed = lists_every_arrangement
                                           ? oracle->num_arrangements
                                           : (uint64_t)expected_plays->count;
  if ((uint64_t)num_listed != num_expected_listed) {
    char *message = get_formatted_string(
        "%d plays listed, not %d for each set of tiles, %d for each choice of "
        "rack tiles or %llu arrangements",
        num_listed, oracle->designated_plays.count, oracle->rack_plays.count,
        (unsigned long long)oracle->num_arrangements);
    add_failure(stats, oracle, message, NULL, NULL);
    free(message);
  }

  ListedPlay *listed_plays =
      malloc_or_die(sizeof(ListedPlay) * ((size_t)num_listed + 1));
  int listed_idx = 0;
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      listed_plays[listed_idx++] =
          listed_play_from_move(move, move_idx, with_blank_letters);
    }
  }
  qsort(listed_plays, num_listed, sizeof(ListedPlay), compare_listed_plays);

  // Both lists are in order of placement and tiles, so walk them together.
  int expected_idx = 0;
  int group_start = 0;
  Move expected;
  while (group_start < num_listed) {
    const ListedPlay *first = &listed_plays[group_start];
    const Move *best = move_list_get_move(move_list, first->list_idx);
    int group_end = group_start + 1;
    while (group_end < num_listed &&
           compare_listed_plays(first, &listed_plays[group_end]) == 0) {
      const Move *move =
          move_list_get_move(move_list, listed_plays[group_end].list_idx);
      if (!lists_every_arrangement) {
        add_failure(stats, oracle, "two plays of the same tiles", move, best);
      }
      if (compare_moves(move, best, true) == 1) {
        best = move;
      }
      group_end++;
    }
    stats->num_arrangements_compared += group_end - group_start;
    group_start = group_end;

    while (expected_idx < expected_plays->count &&
           compare_plays_by_key(&expected_plays->plays[expected_idx],
                                &first->play) < 0) {
      oracle_play_to_move(oracle, &expected_plays->plays[expected_idx],
                          &expected);
      add_failure(stats, oracle, "missing play", NULL, &expected);
      expected_idx++;
    }
    if (expected_idx == expected_plays->count ||
        compare_plays_by_key(&expected_plays->plays[expected_idx],
                             &first->play) != 0) {
      add_failure(stats, oracle, "illegal play", best, NULL);
      continue;
    }
    oracle_play_to_move(oracle, &expected_plays->plays[expected_idx],
                        &expected);
    expected_idx++;
    stats->num_plays_compared++;
    if (move_get_equity(best) != move_get_equity(&expected) ||
        move_get_score(best) != move_get_score(&expected)) {
      add_failure(stats, oracle, "wrong score or equity", best, &expected);
    } else if (!moves_are_same(best, &expected)) {
      add_tie_break_failure(stats, oracle, "play breaks a tie differently",
                            best, &expected);
    }
  }
  for (; expected_idx < expected_plays->count; expected_idx++) {
    oracle_play_to_move(oracle, &expected_plays->plays[expected_idx],
                        &expected);
    add_failure(stats, oracle, "missing play", NULL, &expected);
  }
  free(listed_plays);
  move_list_destroy(move_list);
}

static int compare_equities_descending(const void *left, const void *right) {
  const Equity equity_1 = *(const Equity *)left;
  const Equity equity_2 = *(const Equity *)right;
  return (equity_1 < equity_2) - (equity_1 > equity_2);
}

// The equities of the plays and exchanges in a list, highest first.
static int get_sorted_equities(const MoveList *move_list, Equity *equities) {
  int count = 0;
  for (int move_idx = 0; move_idx < move_list_get_count(move_list);
       move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    if (move_get_type(move) != GAME_EVENT_PASS) {
      equities[count++] = move_get_equity(move);
    }
  }
  qsort(equities, count, sizeof(Equity), compare_equities_descending);
  return count;
}

static void compare_equity_lists(const Oracle *oracle, OracleStats *stats,
                                 const char *name, int parameter,
                                 const Equity *generated, int num_generated,
                                 const Equity *expected, int num_expected) {
  stats->num_other_records++;
  if (num_generated == num_expected &&
      memcmp(generated, expected, (size_t)num_expected * sizeof(Equity)) == 0) {
    return;
  }
  char *message = get_formatted_string("wrong %s (%d): %d moves, not %d", name,
                                       parameter, num_generated, num_expected);
  add_failure(stats, oracle, message, NULL, NULL);
  free(message);
}

// Checks the ways to record plays that prune: a short list of the best, those
// within some equity of the best, and the best up to a target. The oracle's
// best move and the list of every play, checked before, say what is right.
static void compare_other_record_types(const Oracle *oracle,
                                       move_sort_t sort_type,
                                       OracleStats *stats) {
  static const int capacities[] = {1, 15, 100};
  static const int margins[] = {0, 2000, 15000};
  const int num_capacities = (int)(sizeof(capacities) / sizeof(capacities[0]));
  const int num_margins = (int)(sizeof(margins) / sizeof(margins[0]));
  if (oracle->rack_plays.count > MAX_OTHER_RECORD_PLAYS ||
      move_get_type(&oracle->best_move) == GAME_EVENT_PASS) {
    return;
  }
  const int capacity = oracle->rack_plays.count + EXTRA_LIST_CAPACITY;
  MoveList *move_list = move_list_create(capacity);
  generate_with_engine(oracle->game, move_list, MOVE_RECORD_ALL, sort_type);
  Equity *expected = malloc_or_die(sizeof(Equity) * (size_t)capacity);
  Equity *generated = malloc_or_die(sizeof(Equity) * (size_t)capacity);
  const int num_expected = get_sorted_equities(move_list, expected);
  assert(num_expected > 0 && num_expected < capacity);
  for (int capacity_idx = 0; capacity_idx < num_capacities; capacity_idx++) {
    MoveList *short_list = move_list_create(capacities[capacity_idx]);
    generate_with_engine(oracle->game, short_list, MOVE_RECORD_ALL, sort_type);
    compare_equity_lists(oracle, stats, "short list", capacities[capacity_idx],
                         generated, get_sorted_equities(short_list, generated),
                         expected,
                         min_int(num_expected, capacities[capacity_idx]));
    move_list_destroy(short_list);
  }
  for (int margin_idx = 0; margin_idx < num_margins; margin_idx++) {
    const MoveGenArgs args = {
        .game = oracle->game,
        .move_list = move_list,
        .move_record_type = MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST,
        .move_sort_type = sort_type,
        .eq_margin_movegen = margins[margin_idx],
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&args);
    int num_within = 0;
    while (num_within < num_expected &&
           expected[num_within] >= expected[0] - margins[margin_idx]) {
      num_within++;
    }
    compare_equity_lists(
        oracle, stats, "list within a margin", margins[margin_idx], generated,
        get_sorted_equities(move_list, generated), expected, num_within);
  }
  if (sort_type == MOVE_SORT_EQUITY) {
    const Equity targets[] = {expected[0], expected[0] - 1,
                              expected[num_expected / 20],
                              expected[num_expected / 2]};
    const int num_targets = (int)(sizeof(targets) / sizeof(targets[0]));
    for (int target_idx = 0; target_idx < num_targets; target_idx++) {
      const Equity target = targets[target_idx];
      const MoveGenArgs args = {
          .game = oracle->game,
          .move_list = move_list,
          .move_record_type = MOVE_RECORD_BEST,
          .move_sort_type = sort_type,
          .target_equity = target,
      };
      generate_moves(&args);
      const Move *move = move_list_get_move(move_list, 0);
      const bool is_above = move_get_equity(move) > target;
      stats->num_other_records++;
      if (is_above != (expected[0] > target) ||
          move_get_equity(move) > expected[0]) {
        add_failure(stats, oracle, "wrong side of a target", move,
                    &oracle->best_move);
      }
    }
  }
  free(expected);
  free(generated);
  move_list_destroy(move_list);
}

// Checks the best move and, if asked, the list of every play for the player on
// turn.
static void compare_position(Oracle *oracle, const Game *game,
                             move_sort_t sort_type, bool compare_list,
                             bool lists_every_arrangement, OracleStats *stats) {
  oracle_generate(oracle, game, sort_type, compare_list);
  stats->num_positions++;
  compare_best_move(oracle, sort_type, stats);
  if (compare_list) {
    compare_listed_moves(oracle, sort_type, lists_every_arrangement, stats);
    if (!lists_every_arrangement) {
      compare_other_record_types(oracle, sort_type, stats);
    }
  }
}

// The positions.

typedef struct HandMadePosition {
  // A 15x15 board and what follows it.
  const char *cgp;
  const char *racks[RACKS_PER_POSITION];
} HandMadePosition;

typedef struct OracleSetup {
  const char *name;
  const char *set_command;
  // The spelled lexicon whose words are valid.
  const char *words_lexicon;
  bool lists_every_arrangement;
  // The most blanks given to a random rack. With more than two, the alpha
  // generator is slow and most of its lists are too long to compare.
  int max_blanks;
  const HandMadePosition *hand_made_positions;
  int num_hand_made_positions;
  // A rack with no play on an empty board.
  const char *unplayable_rack;
  int num_games;
  // One turn in this many also gets a full rack with blanks.
  int turns_per_full_blank_rack;
  // Games play the densest of some legal plays each turn.
  bool plays_densely;
  // Games stop after one turn.
  bool plays_openings;
} OracleSetup;

static Rack *get_rack_on_turn(const Game *game) {
  return player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
}

static void set_random_rack_with_blanks(const Game *game, XoshiroPRNG *prng,
                                        int num_tiles, int num_blanks) {
  const LetterDistribution *ld = game_get_ld(game);
  Rack *rack = get_rack_on_turn(game);
  rack_reset(rack);
  rack_add_letters(rack, BLANK_MACHINE_LETTER, num_blanks);
  const int num_naturals =
      ld_get_total_tiles(ld) - ld_get_dist(ld, BLANK_MACHINE_LETTER);
  for (int tile_idx = num_blanks; tile_idx < num_tiles; tile_idx++) {
    int pick = (int)prng_get_random_number(prng, num_naturals);
    MachineLetter ml = 1;
    while (pick >= ld_get_dist(ld, ml)) {
      pick -= ld_get_dist(ld, ml);
      ml++;
    }
    rack_add_letter(rack, ml);
  }
}

// Leaves at most num_tiles tiles in the bag.
static void cut_bag(const Game *game, int num_tiles) {
  Bag *bag = game_get_bag(game);
  const int num_in_bag = bag_get_letters(bag);
  MachineLetter *tiles =
      malloc_or_die(sizeof(MachineLetter) * ((size_t)num_in_bag + 1));
  bag_peek_tiles(bag, tiles);
  bag_set_to_tiles(bag, tiles, min_int(num_in_bag, num_tiles));
  free(tiles);
}

// Checks a rack of one to five tiles, zero to four of them blanks, sometimes
// with few tiles in the bag or none.
static void compare_small_random_rack(Oracle *oracle, const Game *game,
                                      const OracleSetup *setup,
                                      XoshiroPRNG *prng, OracleStats *stats) {
  Game *small_game = game_duplicate(game);
  const int num_tiles =
      1 + (int)prng_get_random_number(prng, MAX_SMALL_RACK_TILES);
  const int max_blanks =
      min_int(setup->max_blanks, min_int(MAX_BLANKS, num_tiles));
  const int num_blanks = (int)prng_get_random_number(prng, max_blanks + 1);
  set_random_rack_with_blanks(small_game, prng, num_tiles, num_blanks);
  switch (prng_get_random_number(prng, 3)) {
  case 0:
    cut_bag(small_game, 0);
    break;
  case 1:
    cut_bag(small_game,
            1 + (int)prng_get_random_number(prng, (uint64_t)2 * RACK_SIZE));
    break;
  default:
    break;
  }
  const move_sort_t sort_type =
      prng_get_random_number(prng, 3) == 0 ? MOVE_SORT_SCORE : MOVE_SORT_EQUITY;
  compare_position(oracle, small_game, sort_type, true,
                   setup->lists_every_arrangement, stats);
  game_destroy(small_game);
}

static void compare_full_blank_rack(Oracle *oracle, const Game *game,
                                    const OracleSetup *setup, XoshiroPRNG *prng,
                                    OracleStats *stats) {
  if (setup->max_blanks == 0) {
    return;
  }
  Game *full_game = game_duplicate(game);
  const int num_blanks = 1 + (int)prng_get_random_number(
                                 prng, min_int(setup->max_blanks, MAX_BLANKS));
  set_random_rack_with_blanks(full_game, prng, RACK_SIZE, num_blanks);
  compare_position(oracle, full_game, MOVE_SORT_EQUITY, false,
                   setup->lists_every_arrangement, stats);
  game_destroy(full_game);
}

// Checks the best move found with a carry (see best_move_carry.h) against the
// one found without.
static void compare_carried_move(const Oracle *oracle, const Game *game,
                                 BestMoveCarry *carry, OracleStats *stats) {
  MoveList *plain_list = move_list_create(1);
  MoveList *carried_list = move_list_create(1);
  generate_with_engine(game, plain_list, MOVE_RECORD_BEST, MOVE_SORT_EQUITY);
  const Move *plain = move_list_get_move(plain_list, 0);
  // The second time the carry already knows the board.
  for (int repeat_idx = 0; repeat_idx < 2; repeat_idx++) {
    const MoveGenArgs args = {
        .game = game,
        .move_list = carried_list,
        .move_record_type = MOVE_RECORD_BEST,
        .move_sort_type = MOVE_SORT_EQUITY,
        .target_equity = EQUITY_MAX_VALUE,
        .best_move_carry = carry,
    };
    generate_moves(&args);
    const Move *carried = move_list_get_move(carried_list, 0);
    stats->num_carried++;
    if (move_get_equity(plain) != move_get_equity(carried) ||
        !moves_are_same(plain, carried)) {
      add_failure(stats, oracle, "carried best move differs", carried, plain);
    }
  }
  move_list_destroy(plain_list);
  move_list_destroy(carried_list);
}

// Checks best moves found with a carry as in the playouts of a simulation: one
// rack on the boards that several plays of the position give.
static void compare_carried_moves(const Oracle *oracle, const Game *game,
                                  const OracleSetup *setup,
                                  BestMoveCarry *carry, XoshiroPRNG *prng,
                                  OracleStats *stats) {
  if (oracle->rack_plays.count == 0) {
    return;
  }
  best_move_carry_reset(carry);
  Rack rack;
  rack_set_dist_size_and_reset(&rack, oracle->ld_size);
  for (int board_idx = 0; board_idx < NUM_CARRY_BOARDS; board_idx++) {
    Game *playout = game_duplicate(game);
    const int play_idx =
        (int)prng_get_random_number(prng, oracle->rack_plays.count);
    Move move;
    oracle_play_to_move(oracle, &oracle->rack_plays.plays[play_idx], &move);
    play_move(&move, playout, NULL);
    if (!game_over(playout) && bag_get_letters(game_get_bag(playout)) > 0) {
      if (rack_is_empty(&rack)) {
        const int max_blanks = min_int(setup->max_blanks, 2);
        set_random_rack_with_blanks(
            playout, prng, RACK_SIZE,
            (int)prng_get_random_number(prng, max_blanks + 1));
        rack_copy(&rack, get_rack_on_turn(playout));
      }
      rack_copy(get_rack_on_turn(playout), &rack);
      compare_carried_move(oracle, playout, carry, stats);
    }
    game_destroy(playout);
  }
}

// How many of the words a play makes or goes through, for choosing plays that
// fill the board closely.
static int oracle_get_play_density(const Oracle *oracle,
                                   const OraclePlay *play) {
  const OraclePlacement *placement = &oracle->placements[play->placement_idx];
  int density = placement->num_playthrough;
  for (int tile_idx = 0; tile_idx < placement->num_tiles; tile_idx++) {
    const int offset = placement->offsets[tile_idx];
    const bool is_vertical = placement->dir == BOARD_VERTICAL_DIRECTION;
    const OracleSquare *square =
        &oracle->squares[placement->row + (is_vertical ? offset : 0)]
                        [placement->col + (is_vertical ? 0 : offset)];
    density += square->has_cross_word[placement->dir] ? 3 : 0;
  }
  return density;
}

static void oracle_choose_dense_play(const Oracle *oracle, XoshiroPRNG *prng,
                                     Move *move) {
  int best_density = -1;
  for (int pick_idx = 0; pick_idx < DENSE_PLAY_PICKS; pick_idx++) {
    const int play_idx =
        (int)prng_get_random_number(prng, oracle->rack_plays.count);
    const OraclePlay *play = &oracle->rack_plays.plays[play_idx];
    const int density = oracle_get_play_density(oracle, play);
    if (density > best_density) {
      best_density = density;
      oracle_play_to_move(oracle, play, move);
    }
  }
}

// Plays games with the oracle's own moves, so that the positions do not depend
// on the generator under test. One turn in four plays some legal play instead
// of the best move, for boards that good play does not reach.
static void compare_random_games(Oracle *oracle, Game *game,
                                 const OracleSetup *setup, uint64_t seed,
                                 OracleStats *stats) {
  XoshiroPRNG *prng = prng_create(seed);
  BestMoveCarry *carry = best_move_carry_create(CARRY_BUCKETS, true);
  int turn_number = 0;
  for (int game_idx = 0; game_idx < setup->num_games; game_idx++) {
    game_reset(game);
    game_seed(game, seed + game_idx);
    draw_starting_racks(game);
    const int max_turns = setup->plays_openings ? 1 : MAX_TURNS;
    for (int turn_idx = 0; turn_idx < max_turns && !game_over(game);
         turn_idx++) {
      turn_number++;
      compare_small_random_rack(oracle, game, setup, prng, stats);
      if (turn_number % setup->turns_per_full_blank_rack == 0) {
        compare_full_blank_rack(oracle, game, setup, prng, stats);
      }
      const bool has_blank =
          rack_get_letter(get_rack_on_turn(game), BLANK_MACHINE_LETTER) > 0;
      compare_position(oracle, game, MOVE_SORT_EQUITY, !has_blank,
                       setup->lists_every_arrangement, stats);
      if (!setup->lists_every_arrangement) {
        compare_carried_moves(oracle, game, setup, carry, prng, stats);
      }
      Move move = oracle->best_move;
      if (setup->plays_densely && oracle->rack_plays.count > 0) {
        oracle_choose_dense_play(oracle, prng, &move);
      } else if (oracle->rack_plays.count > 0 &&
                 prng_get_random_number(prng, 4) == 0) {
        const int play_idx =
            (int)prng_get_random_number(prng, oracle->rack_plays.count);
        oracle_play_to_move(oracle, &oracle->rack_plays.plays[play_idx], &move);
      }
      play_move(&move, game, NULL);
    }
  }
  best_move_carry_destroy(carry);
  prng_destroy(prng);
}

// Writes a 15x15 CGP's board for this board's size, with the squares added on
// the right and at the bottom.
static char *cgp_for_board(const char *cgp) {
  StringBuilder *sb = string_builder_create();
  // NOLINTNEXTLINE(misc-redundant-expression)
  const int extra = BOARD_DIM - DEFAULT_BOARD_DIM;
  int trailing_number = 0;
  const char *next = cgp;
  for (; *next != ' '; next++) {
    if (*next >= '0' && *next <= '9') {
      trailing_number = trailing_number * 10 + (*next - '0');
      continue;
    }
    if (*next == '/') {
      trailing_number += extra;
    }
    if (trailing_number > 0) {
      string_builder_add_int(sb, trailing_number);
      trailing_number = 0;
    }
    string_builder_add_char(sb, *next);
  }
  if (trailing_number + extra > 0) {
    string_builder_add_int(sb, trailing_number + extra);
  }
  for (int row = 0; row < extra; row++) {
    string_builder_add_formatted_string(sb, "/%d", BOARD_DIM);
  }
  string_builder_add_string(sb, next);
  char *result = string_builder_dump(sb, NULL);
  string_builder_destroy(sb);
  return result;
}

static const char *const empty_board_cgp =
    "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0";

static const HandMadePosition english_positions[] = {
    // The opening, where vowels next to bonus squares lose equity.
    {"15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0",
     {"QI", "AE", "?", "??", "AEIOU", "Z?", "AEINRST", "EEEFEZE"}},
    // One word with a blank in it.
    {"15/15/15/15/15/15/15/6QuIZ5/15/15/15/15/15/15/15 / 0/0 0",
     {"S", "?", "SE", "A?", "EEN", "AEIST", "QUIZZED", "AEINRST"}},
    // Words along the edges and in the corners.
    {"CATS10E/14A/14R/14N/14E/14D/15/6RATED4/15/15/D14/O14/G14/S11QAT/15 / "
     "0/0 0",
     {"S", "ES", "?", "AB?", "OILY", "EIRST", "AEGILNT", "HOTDOGS"}},
    // Stacked words, where most plays make several.
    {"15/15/15/15/15/5TOE7/4PHONE6/3BEAT8/2RELIC8/4SOD8/15/15/15/15/15 / 0/0 "
     "0",
     {"A", "E?", "SY", "AIO", "NOTE", "AEIOS", "EINORST", "AADEEGL"}},
    // Gaps of one and two squares between words of one row and of one column.
    {"7A7/7X7/15/7E7/7R7/15/15/AT1RE2DO1IT3/15/7O7/7N7/15/15/7H7/7I7 / 0/0 0",
     {"E", "?", "ST", "ENS", "ERST", "EINS?", "AEINRST", "CEIORST"}},
};

static const HandMadePosition polish_positions[] = {
    {"15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0",
     {"ŹLE", "ĆMA", "?", "???", "A???", "ŻÓŁW", "AEINRST", "ĄĘŁO?SZ"}},
    {"15/15/15/15/15/15/15/6ŻóŁW5/15/15/15/15/15/15/15 / 0/0 0",
     {"A", "??", "IE", "Ń?", "ĆIA", "ACEZ", "????", "ACEINOZ"}},
};

#define NUM_ENGLISH_POSITIONS                                                  \
  ((int)(sizeof(english_positions) / sizeof(english_positions[0])))
#define NUM_POLISH_POSITIONS                                                   \
  ((int)(sizeof(polish_positions) / sizeof(polish_positions[0])))

static void compare_hand_made_positions(Oracle *oracle, Game *game,
                                        const OracleSetup *setup,
                                        OracleStats *stats) {
  for (int position_idx = 0; position_idx < setup->num_hand_made_positions;
       position_idx++) {
    const HandMadePosition *position =
        &setup->hand_made_positions[position_idx];
    char *cgp = cgp_for_board(position->cgp);
    load_cgp_or_die(game, cgp);
    free(cgp);
    for (int rack_idx = 0; rack_idx < RACKS_PER_POSITION; rack_idx++) {
      Rack *rack = get_rack_on_turn(game);
      const int num_tiles = rack_set_to_string(game_get_ld(game), rack,
                                               position->racks[rack_idx]);
      assert(num_tiles > 0);
      if (rack_get_letter(rack, BLANK_MACHINE_LETTER) > setup->max_blanks) {
        continue;
      }
      compare_position(oracle, game, MOVE_SORT_EQUITY, true,
                       setup->lists_every_arrangement, stats);
      compare_position(oracle, game, MOVE_SORT_SCORE, false,
                       setup->lists_every_arrangement, stats);
    }
  }
}

// Checks that a rack with no play is exchanged when the bag has just enough
// tiles, and passed when it has one fewer.
static void compare_unplayable_rack(Oracle *oracle, Game *game,
                                    const OracleSetup *setup,
                                    OracleStats *stats) {
  char *cgp = cgp_for_board(empty_board_cgp);
  for (int num_missing = 0; num_missing < 2; num_missing++) {
    load_cgp_or_die(game, cgp);
    rack_set_to_string(game_get_ld(game), get_rack_on_turn(game),
                       setup->unplayable_rack);
    cut_bag(game, 2 * RACK_SIZE - num_missing);
    compare_position(oracle, game, MOVE_SORT_EQUITY, true,
                     setup->lists_every_arrangement, stats);
    assert(move_get_type(&oracle->best_move) ==
           (num_missing == 0 ? GAME_EVENT_EXCHANGE : GAME_EVENT_PASS));
  }
  free(cgp);
}

static void run_setup(const OracleSetup *setup, uint64_t seed) {
  Config *config = config_create_or_die(setup->set_command);
  Game *game = config_game_create(config);
  Oracle *oracle =
      oracle_create(config_get_data_paths(config), setup->words_lexicon);
  OracleStats stats = {0};
  oracle->check_arrangements = true;
  if (setup->unplayable_rack != NULL) {
    compare_unplayable_rack(oracle, game, setup, &stats);
  }
  compare_hand_made_positions(oracle, game, setup, &stats);
  oracle->check_arrangements = false;
  compare_random_games(oracle, game, setup, seed, &stats);
  printf("%s, %dx%d: %d positions, %d best moves (%d exchanges), %d lists "
         "with %llu plays (%llu moves), %d lists too long, %d other "
         "records, %d carried moves, %d failures, %d tie break failures\n",
         setup->name, BOARD_DIM, BOARD_DIM, stats.num_positions, stats.num_best,
         stats.num_best_exchanges, stats.num_lists,
         (unsigned long long)stats.num_plays_compared,
         (unsigned long long)stats.num_arrangements_compared,
         stats.num_lists_skipped, stats.num_other_records, stats.num_carried,
         stats.num_failures, stats.num_tie_break_failures);
  assert(stats.num_failures == 0);
  assert(stats.num_tie_break_failures == 0);
  oracle_destroy(oracle);
  game_destroy(game);
  config_destroy(config);
}

// Checks the oracle alone, on positions whose plays were found by hand.
static void test_oracle_by_hand(void) {
  Config *config =
      config_create_or_die("set -lex CSW21_alpha -wmp false -var wordsmog");
  Game *game = config_game_create(config);
  Oracle *oracle = oracle_create(config_get_data_paths(config), "CSW21");
  char *cgp = cgp_for_board(empty_board_cgp);
  load_cgp_or_die(game, cgp);
  free(cgp);
  const int start_col = board_get_start_coord(game_get_board(game), 1);

  // QI and IQ each cover the start square from two places, for double the 11
  // points.
  rack_set_to_string(game_get_ld(game), get_rack_on_turn(game), "QI");
  oracle_generate(oracle, game, MOVE_SORT_SCORE, true);
  assert(oracle->rack_plays.count == 2);
  assert(oracle->designated_plays.count == 2);
  assert(oracle->num_arrangements == 4);
  assert(move_get_score(&oracle->best_move) == int_to_equity(22));
  assert(move_get_col_start(&oracle->best_move) == start_col - 1);
  // IQ comes before QI.
  assert(move_get_tile(&oracle->best_move, 0) <
         move_get_tile(&oracle->best_move, 1));

  // QI is the only word of a Q and one more letter.
  rack_set_to_string(game_get_ld(game), get_rack_on_turn(game), "Q?");
  oracle_generate(oracle, game, MOVE_SORT_SCORE, true);
  assert(oracle->rack_plays.count == 2);
  assert(oracle->num_arrangements == 4);
  assert(move_get_score(&oracle->best_move) == int_to_equity(20));

  // No word has only the letters of VV.
  rack_set_to_string(game_get_ld(game), get_rack_on_turn(game), "VV");
  oracle_generate(oracle, game, MOVE_SORT_SCORE, true);
  assert(oracle->rack_plays.count == 0);

  oracle_destroy(oracle);
  game_destroy(game);
  config_destroy(config);
}

// The alpha generator checks the oracle.
static void run_alpha_setup(int num_games, uint64_t seed) {
  test_oracle_by_hand();
  const OracleSetup setup = {
      .name = "CSW21, alpha generator",
      .set_command = "set -lex CSW21_alpha -wmp false -var wordsmog",
      .words_lexicon = "CSW21",
      .lists_every_arrangement = true,
      .max_blanks = 2,
      .hand_made_positions = english_positions,
      .num_hand_made_positions = NUM_ENGLISH_POSITIONS,
      .unplayable_rack = "VV",
      .num_games = num_games,
      .turns_per_full_blank_rack = 8};
  run_setup(&setup, seed);
}

// The oracle checks the wordmap generator.
static void run_wordmap_setups(int num_games, uint64_t seed) {
  const OracleSetup setups[] = {
      {.name = "CSW21, wordmap",
       .set_command = "set -lex CSW21 -wmp true -var wordsmog",
       .words_lexicon = "CSW21",
       .max_blanks = MAX_BLANKS,
       .hand_made_positions = english_positions,
       .num_hand_made_positions = NUM_ENGLISH_POSITIONS,
       .unplayable_rack = "VV",
       .num_games = num_games,
       .turns_per_full_blank_rack = 8},
      {.name = "OSPS49, wordmap",
       .set_command = "set -lex OSPS49 -wmp true -var wordsmog",
       .words_lexicon = "OSPS49",
       .max_blanks = MAX_BLANKS,
       .hand_made_positions = polish_positions,
       .num_hand_made_positions = NUM_POLISH_POSITIONS,
       .unplayable_rack = "ŹŹ",
       .num_games = num_games,
       .turns_per_full_blank_rack = 8},
  };
  const int num_setups = (int)(sizeof(setups) / sizeof(setups[0]));
  for (int setup_idx = 0; setup_idx < num_setups; setup_idx++) {
    run_setup(&setups[setup_idx], seed);
  }
}

// Runs a setup from fields separated by colons.
static void run_spec(const char *spec) {
  StringSplitter *fields = split_string(spec, ':', false);
  assert(string_splitter_get_number_of_items(fields) == NUM_SPEC_FIELDS);
  const char *lexicon = string_splitter_get_item(fields, 0);
  const char *plus = strchr(lexicon, '+');
  char *set_command =
      plus == NULL
          ? get_formatted_string("set -lex %s -wmp true -var wordsmog %s",
                                 lexicon, string_splitter_get_item(fields, 5))
          : get_formatted_string("set -l1 %.*s -l2 %s -wmp true -var wordsmog "
                                 "%s",
                                 (int)(plus - lexicon), lexicon, plus + 1,
                                 string_splitter_get_item(fields, 5));
  const OracleSetup setup = {
      .name = spec,
      .set_command = set_command,
      .words_lexicon = lexicon,
      .max_blanks = MAX_BLANKS,
      .num_games = (int)strtol(string_splitter_get_item(fields, 1), NULL, 10),
      .turns_per_full_blank_rack =
          (int)strtol(string_splitter_get_item(fields, 3), NULL, 10),
      .plays_densely =
          strings_equal(string_splitter_get_item(fields, 4), "dense"),
      .plays_openings =
          strings_equal(string_splitter_get_item(fields, 4), "openings")};
  run_setup(&setup, strtoull(string_splitter_get_item(fields, 2), NULL, 10));
  free(set_command);
  string_splitter_destroy(fields);
}

#endif // MAGPIE_BIG

void test_big_wordsmog_oracle(void) {
#ifdef MAGPIE_BIG
  run_alpha_setup(1, 1);
  run_wordmap_setups(1, 1);
#endif
}

void test_big_wordsmog_oracle_alpha(void) {
#ifdef MAGPIE_BIG
  run_alpha_setup(10, 1000);
#endif
}

void test_big_wordsmog_oracle_long(void) {
#ifdef MAGPIE_BIG
  run_wordmap_setups(10, 1000);
#endif
}

void test_big_wordsmog_oracle_spec(const char *spec) {
#ifdef MAGPIE_BIG
  run_spec(spec);
#else
  (void)spec;
#endif
}
